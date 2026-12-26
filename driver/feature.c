// feature.c：WDDM 3.2 的特性接口与系统侧的退回链，以及 DriverEntry 读的四个开关。四件事：
//   1. DriverEntry 读 Parameters\FeatureProbe，以及 HwSch、HwFlipQueue（30 档起）、Vrr（只计算变体恒 0）三个开关并存下取值，
//      DriverEntry 的挂表、device.c 的特性握手、qai.c 的能力位、显示侧的 VRR 判定与本文件的特性表都经取值函数取。
//      系统在 StartDevice 之前就问特性，开关必须先定下来。
//   2. 回答 DxgkDdiQueryInterface(GUID_WDDM_INTERFACE_FEATURE)：只给 1 版（48 字节）。2 版与其它版本返回不支持并写原因。
//   3. 实现接口里的 QueryFeatureSupport 与 QueryFeatureInterface，回答由 feature_calc.c 的纯函数定。
//   4. StartDevice 取系统的 DXGK_FEATURE_INTERFACE；取不到时按编译级别退回 DxgkCbQueryFeatureSupport（2.9 起）
//      或 DxgkCbIsFeatureEnabled（2.7）。查询的日志格式 `feature: … via <iface|qfs|ife>` 由这里写。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-UPG
//
// 握手规则：系统在驱动加载时查询特性；开发板实测先要 2 版、再要 1 版，都在 StartDevice 之前。
// 结构 [SDK: km/dispmprt.h DXGKDDI_FEATURE_INTERFACE]，字段与 IRQL [SDK: shared/d3dkmddi.h 的
// DXGKARG_QUERYFEATURESUPPORT、DXGKDDI_QUERYFEATUREINTERFACE]，接口版本号 [SDK: km/dispmprt.h DXGK_FEATURE_INTERFACE_VERSION_1]。
// 读者文档见 docs/kmd/lifecycle/ddi-upgrade/reference.md。
#include "ddilevel.h"
#if RKG_DDI_LEVEL >= 32
#include <initguid.h>           // 让下面 dispmprt.h 里的 GUID_WDDM_INTERFACE_FEATURE 在本文件里定义成对象
#endif
#include "wddmif.h"
#include "hwq.h"
#include "feature.h"
#include "dispout_hwfq.h"       // RKG_HWFQ_READY 与开关归一（RkgHwfqCalcSwitch）：特性表第 1 号的报支持条件与 HwFlipQueue 的读取
#include "dispout_vrr.h"        // 开关归一 RkgVrrCalcSwitch 与 RkgDispVrrSwitchValue 的原型（定义在本文件，按原型核对）

#if RKG_DDI_LEVEL >= 32

// ---- 编译期核对：本文件的数值与头文件对得上（3.2 的结构只在 32 档可见） ----------------------------------------------
C_ASSERT(RKG_FEATURE_INTERFACE_VERSION_1 == DXGK_FEATURE_INTERFACE_VERSION_1);
C_ASSERT(RKG_FEATURE_INTERFACE_SIZE_V1 == sizeof(DXGKDDI_FEATURE_INTERFACE));
C_ASSERT(FIELD_OFFSET(DXGKDDI_FEATURE_INTERFACE, QueryFeatureSupport) == 32);      // Context 之后是四个函数指针
C_ASSERT(FIELD_OFFSET(DXGKDDI_FEATURE_INTERFACE, QueryFeatureInterface) == 40);
C_ASSERT(FIELD_OFFSET(DXGK_FEATURE_INTERFACE, IsFeatureEnabled) == 32);            // 驱动取系统接口时的同一套布局
C_ASSERT(FIELD_OFFSET(DXGK_FEATURE_INTERFACE, QueryFeatureInterface) == 40);
C_ASSERT((uint32_t)RKG_FEATURE_ID_HWSCH == (uint32_t)DXGK_FEATURE_HWSCH);
C_ASSERT((uint32_t)RKG_FEATURE_ID_NATIVE_FENCE == (uint32_t)DXGK_FEATURE_NATIVE_FENCE);
C_ASSERT(RKG_FEATURE_ID_OS_FIRST == (uint32_t)DXGK_FEATURE_QUERYSTATISTICS_EXTENSIONS);  // 系统类的号在高 4 位

#endif /* RKG_DDI_LEVEL >= 32：下面的开关与退回链各档都要编 */

// ---- 开关 Parameters\FeatureProbe ------------------------------------------------------------------------------------
// 与 HwSch 同一个做法：DriverEntry 在 DxgkInitialize 之前读，之后不再读。缺省 0：特性表只按 HwSch 报 HWSCH。
// 写 1：再多报 NATIVE_FENCE 支持，只影响特性表与查询日志，不置能力位、不挂 DDI。其它数值按 0 处理并写原因。
// 特性表是无条件静态表（feature_calc.c 的 RkgFeatureTable），低档也经它查询；这个开关仍决定 StartDevice 要不要问一次原生栅栏。
#define RKG_FEATURE_PROBE_REG_NAME L"FeatureProbe"

static BOOLEAN RkgFeatureProbePresent;
static ULONG   RkgFeatureProbeValue;

_Use_decl_annotations_
VOID
RkgFeatureReadSwitch (PCUNICODE_STRING RegistryPath)
{
    HANDLE   Key = NULL;
    ULONG    Value = 0;
    NTSTATUS St;

    UNREFERENCED_PARAMETER(RegistryPath);   /* GpuLogInit 已按同一个 RegistryPath 记好 Parameters 路径 */
    RkgFeatureProbePresent = FALSE;
    RkgFeatureProbeValue = 0;
    St = GpuRegOpenParameters(KEY_READ, &Key);
    if (NT_SUCCESS(St) && Key != NULL) {
        St = GpuRegQueryULong(Key, RKG_FEATURE_PROBE_REG_NAME, &Value);
        ZwClose(Key);
        if (NT_SUCCESS(St)) {
            RkgFeatureProbePresent = TRUE;
            RkgFeatureProbeValue = RkgFeatureProbeNormalize(1u, Value);
            if (Value == 1) {
                GpuLog('I', "feature: switch 1 from Parameters\\FeatureProbe: NATIVE_FENCE is declared as supported and start "
                       "device asks the OS for it (HWSCH follows Parameters\\HwSch); no capability bit is set and no DDI is "
                       "hooked (reload the driver after changing it)");
            } else if (Value != 0) {
                GpuLog('W', "feature: switch %lu from Parameters\\FeatureProbe is not 0 or 1 -> treated as 0 (no feature is "
                       "declared on its account; reload the driver after changing it)", Value);
            }
        }
    }
}

/* ================= 硬件调度开关（DriverEntry 读，StartDevice 用） =================
   与 GpuDisplay 同一个做法：DDI 表在 DriverEntry 定，StartDevice 不再读注册表，两边取同一份值，免得改了开关
   出现"表按旧值、握手按新值"。改这个开关后要重载驱动。没有这个值或写 1 时按缺省报告支持（询问系统，系统允许时声明），写 0 时一句日志都不记（同 device.c 的
   "开关都没设时不记"）。取值与判定见 hwq.h、hwq_calc.c。 */
static BOOLEAN RkgHwSchSwitchSet;      /* Parameters\HwSch 有没有取到 */
static ULONG   RkgHwSchSwitchValue;    /* 换算后的内部开关值（RkgHwSchRegMap）；没取到时按缺省 1 */

/* 一次性开关：把 HwSch 的值写回持久状态键里的 0 并立即刷盘。写入成功即返回 TRUE；刷盘失败只记进 *FlushSt——值已在
   内存的注册表里，系统的延迟写会在几秒内落盘，开机早期刷盘可能失败。*SetSt、*FlushSt 进日志。
   参数键按系统规定只读，写回落在持久状态键；参数键仍是 2 时读开关先读到它（GpuRegQueryULongSwitchEx），下次加载
   读到 0。参数键不是 2 时这个 0 已过期，由 GpuRegQueryULongSwitchEx 删掉，之后再写 2 又是一次性打开。 */
static BOOLEAN
RkgHwSchWriteBackZero (NTSTATUS *OpenSt, NTSTATUS *SetSt, NTSTATUS *FlushSt)
{
    return GpuRegWriteStateULong(RKG_HWSCH_REG_NAME, 0, OpenSt, SetSt, FlushSt);
}

_Use_decl_annotations_
VOID
RkgHwSchReadSwitch (PCUNICODE_STRING RegistryPath)
{
    ULONG    Value = 0;
    BOOLEAN  Present = FALSE;
    NTSTATUS St;
    NTSTATUS OpenSt = STATUS_SUCCESS;
    NTSTATUS SetSt = STATUS_SUCCESS;
    NTSTATUS FlushSt = STATUS_SUCCESS;
    BOOLEAN  WriteOk = TRUE;
    ULONG    Src = GPU_REG_SRC_NONE;
    RKG_HWSCH_MAP  Map;
    RKG_HWSCH_PLAN Plan;

    UNREFERENCED_PARAMETER(RegistryPath);   /* GpuLogInit 已记下驱动对象；开关经 GpuRegQueryULongSwitchEx 读持久状态键与参数键，不用 RegistryPath */
    RkgHwSchSwitchSet = FALSE;
    RkgHwSchSwitchValue = 0;
    St = GpuRegQueryULongSwitchEx(RKG_HWSCH_REG_NAME, &Value, &Src);
    if (NT_SUCCESS(St)) {
        Present = TRUE;
    } else if (St != STATUS_OBJECT_NAME_NOT_FOUND) {
        /* 值读不出来（例如类型不是 REG_DWORD）时按没有这个值处理，即缺省报告支持；写一行，免得开关"没生效"无从查起。 */
        GpuLog('W', "hwsch: Parameters\\HwSch could not be read (0x%08x) -> treated as the default (start device asks the OS "
               "and declares hardware scheduling if the OS allows it; reload the driver after writing 0 to turn it off)", St);
    }
    /* 持久状态里一次性开关写回的值压着参数键：参数键仍是 2，这一次按写回的值走。写一行，免得开关"没生效"无从查起。 */
    if (Present && Src == GPU_REG_SRC_STATE) {
        GpuLog('I', "hwsch: Parameters\\HwSch 2 is held at %lu by the persistent state: an earlier driver load used the "
               "one-shot (write another value to Parameters\\HwSch and reload the driver once, then 2 arms it again)", Value);
    }
    /* 一次性开关（注册表写 2）：先把注册值写回 0，再按 1 处理。打开硬件调度后整机复位时，下次开机读到的是 0。
       写回失败时按 0 处理（RkgHwSchRegMap），不冒复位后反复复位的风险。其余取值不写注册表，与没有这个开关时相同。 */
    (VOID)RkgHwSchRegMap(Present ? 1u : 0u, Value, 1u, &Map);
    if (Map.WriteBack != 0u) {
        WriteOk = RkgHwSchWriteBackZero(&OpenSt, &SetSt, &FlushSt);
        (VOID)RkgHwSchRegMap(Present ? 1u : 0u, Value, WriteOk ? 1u : 0u, &Map);
        if (WriteOk) {
            GpuLog(NT_SUCCESS(FlushSt) ? 'I' : 'W', "hwsch: switch 2 from Parameters\\HwSch: %s (set 0x%08x, flush 0x%08x%s)",
                   RkgHwSchMapName(Map.Reason), SetSt, FlushSt,
                   NT_SUCCESS(FlushSt) ? "" : "; the value reaches the disk with the registry lazy flush, a reset within the "
                                             "next seconds can still find 2");
        } else {
            GpuLog('W', "hwsch: switch 2 from Parameters\\HwSch: %s (open 0x%08x, set 0x%08x); hardware scheduling stays off "
                   "so that a reset cannot repeat on the next boot", RkgHwSchMapName(Map.Reason), OpenSt, SetSt);
        }
    }
    RkgHwSchSwitchSet = (BOOLEAN)(Map.Present != 0u);
    /* 没有这个值按缺省报告支持（同 1）：交给 StartDevice 的取值也写 1，日志里的 "switch <v>" 才与声明一致。 */
    RkgHwSchSwitchValue = (Map.Present != 0u) ? Map.Value : RKG_HWSCH_ON;
    /* 这里只判开关本身；问系统要等 StartDevice（那时才有 DeviceHandle），所以 OsAllows 与 CallbackOk 传占位值。 */
    (VOID)RkgHwSchPlan(RkgHwSchSwitchSet ? 1u : 0u, RkgHwSchSwitchValue, 0u, 1u, &Plan);
    switch (Plan.Mode) {
    case RKG_HWSCH_OFF:
        if (Plan.Reason == RKG_HWSCH_R_BAD_SWITCH) {
            GpuLog('W', "hwsch: switch %lu from Parameters\\HwSch is not 0, 1, 2 or 3 -> treated as 0 (the DDI table is built as "
                   "without it; reload the driver after changing it)", RkgHwSchSwitchValue);
        }
        break;                              /* 没有这个值、写 0、一次性开关写回失败：这里不再记日志 */
    case RKG_HWSCH_QUERY_ONLY:
        GpuLog('I', "hwsch: switch 3 from Parameters\\HwSch: start device asks the OS and logs the answer, but hardware "
               "scheduling is not declared (write 1 or 2 to declare it; reload the driver after changing it)");
        break;
    case RKG_HWSCH_ON:
        if (RkgHwSchSwitchSet == FALSE) {
            GpuLog('I', "hwsch: no Parameters\\HwSch (default): start device asks the OS and declares hardware scheduling if "
                   "the OS allows it; write 0 to turn it off (reload the driver after changing it)");
        } else {
            GpuLog('I', "hwsch: switch %lu from Parameters\\HwSch: start device asks the OS and declares hardware scheduling if the "
                   "OS allows it (reload the driver after changing it)", Value);
        }
        break;
    default:                                /* 不会到这里：Mode 只有三档 */
        break;
    }
}

_Use_decl_annotations_
VOID
RkgHwSchLoadValue (BOOLEAN *Present, ULONG *Value)
{
    if (Present != NULL) {
        *Present = RkgHwSchSwitchSet;
    }
    if (Value != NULL) {
        *Value = RkgHwSchSwitchValue;
    }
}

#if RKG_DDI_LEVEL >= 30
/* ================= 硬件翻转队列的开关（DriverEntry 读） =================
   同 HwSch、NewDdiStubs：DDI 表与特性表都在 DriverEntry 定，改开关要重载驱动。缺省不设或写 0：五个 DDI 不挂、
   不查询系统、MaxHwQueuedFlips 报 0，一句日志都不记，行为与没有这个模块时相同。写 1：StartDevice 在硬件调度
   生效后用特性入口问系统允不允许 DXGK_FEATURE_HWFLIPQUEUE，DRIVERCAPS 报排队深度。其它数值按 0 处理并写一行 W。 */
#define RKG_HWFQ_REG_NAME   L"HwFlipQueue"

static BOOLEAN RkgHwfqSwitchSet;      /* Parameters\HwFlipQueue 有这个值（写成 0 也算有） */
static ULONG   RkgHwfqSwitchValue;    /* 归一到 0 或 1 之后的取值 */

VOID
RkgHwfqReadSwitch (PCUNICODE_STRING RegistryPath)
{
    HANDLE   Key = NULL;
    ULONG    Value = 0;
    NTSTATUS St;
    uint32_t Invalid = 0u;

    UNREFERENCED_PARAMETER(RegistryPath);   /* GpuLogInit 已记下驱动对象；这里的开关只读参数键（GpuRegOpenParameters 按驱动对象打开），不用 RegistryPath */
    RkgHwfqSwitchSet = FALSE;
    RkgHwfqSwitchValue = 0;
    St = GpuRegOpenParameters(KEY_READ, &Key);
    if (!NT_SUCCESS(St) || Key == NULL) {
        return;
    }
    St = GpuRegQueryULong(Key, RKG_HWFQ_REG_NAME, &Value);
    ZwClose(Key);
    if (!NT_SUCCESS(St)) {
        return;                            /* 没有这个值：缺省 0，不记日志 */
    }
    RkgHwfqSwitchSet = TRUE;
    RkgHwfqSwitchValue = (ULONG)RkgHwfqCalcSwitch(1u, Value, &Invalid);
    if (Invalid != 0u) {
        GpuLog('W', "disp.hwfq: switch %lu from Parameters\\HwFlipQueue is not 0 or 1 -> treated as 0 (no queue DDI is "
               "hooked and no flip is queued; reload the driver after changing it)", Value);
    } else if (RkgHwfqSwitchValue == 1u) {
        GpuLog('I', "disp.hwfq: switch 1 from Parameters\\HwFlipQueue: the queue is declared only when hardware scheduling "
               "is active and the OS allows HWFLIPQUEUE (set Parameters\\HwSch = 1; reload the driver after changing either "
               "switch)");
    }
}

VOID
RkgHwfqLoadValue (BOOLEAN *Present, ULONG *Value)
{
    if (Present != NULL) {
        *Present = RkgHwfqSwitchSet;
    }
    if (Value != NULL) {
        *Value = RkgHwfqSwitchValue;
    }
}
#endif /* RKG_DDI_LEVEL >= 30 */

#if !(defined(RKG_MCDM) && RKG_MCDM)
/* ================= 可变刷新率的开关（DriverEntry 读） =================
   同 HwSch、NewDdiStubs：能力上报与 DP 链路配置都按这一份值走，改开关要重载驱动。缺省不设或写 1：
   按目标的链路能力报 VariableRefresh（RkgVrrCalcCaps 的 Capable），DP 链路配置在能力成立时置 DPCD 0x107 的
   bit7；写 0：UpdateMonitorLinkInfo 不报 VariableRefresh、DP 链路配置不置 bit7。其它数值按 0 处理并写一行 W。
   只计算变体没有显示目标，不编这一段。 */
#define RKG_VRR_REG_NAME   L"Vrr"

static ULONG RkgVrrSwitchValue = 1;  /* Parameters\Vrr 归一到 0 或 1 之后的取值（缺省 1） */

_Use_decl_annotations_
VOID
RkgVrrReadSwitch (PCUNICODE_STRING RegistryPath)
{
    HANDLE   Key = NULL;
    ULONG    Value = 0;
    NTSTATUS St;
    uint32_t Invalid = 0u;

    UNREFERENCED_PARAMETER(RegistryPath);   /* GpuLogInit 已记下驱动对象；这里的开关只读参数键（GpuRegOpenParameters 按驱动对象打开），不用 RegistryPath */
    RkgVrrSwitchValue = 1;
    St = GpuRegOpenParameters(KEY_READ, &Key);
    if (!NT_SUCCESS(St) || Key == NULL) {
        GpuLog('I', "disp.vrr: switch 1 (default; Parameters key not readable 0x%08x): VariableRefresh is reported for "
               "capable targets and DP links enable MSA timing parameter ignore (reload the driver after changing it)",
               St);
        return;
    }
    St = GpuRegQueryULong(Key, RKG_VRR_REG_NAME, &Value);
    ZwClose(Key);
    if (!NT_SUCCESS(St)) {
        if (St == STATUS_OBJECT_NAME_NOT_FOUND) {
            GpuLog('I', "disp.vrr: switch 1 (default): VariableRefresh is reported for capable targets and DP links "
                   "enable MSA timing parameter ignore (reload the driver after changing it)");
        } else {
            GpuLog('W', "disp.vrr: Parameters\\Vrr read failed (0x%08x) -> treated as 1 (VariableRefresh is reported "
                   "for capable targets and DP links enable MSA timing parameter ignore; reload the driver after "
                   "changing it)", St);
        }
        return;
    }
    RkgVrrSwitchValue = (ULONG)RkgVrrCalcSwitch(1u, (uint32_t)Value, &Invalid);
    if (Invalid != 0u) {
        GpuLog('W', "disp.vrr: switch %lu from Parameters\\Vrr is not 0 or 1 -> treated as 0 (VariableRefresh is not "
               "reported and DPCD 0x107 bit7 stays 0; reload the driver after changing it)", Value);
    } else if (RkgVrrSwitchValue == 1u) {
        GpuLog('I', "disp.vrr: switch 1 from Parameters\\Vrr: VariableRefresh is reported for capable targets and DP "
               "links enable MSA timing parameter ignore (reload the driver after changing it)");
    } else {
        GpuLog('I', "disp.vrr: switch 0 from Parameters\\Vrr: VariableRefresh is not reported and DPCD 0x107 bit7 "
               "stays 0 (reload the driver after changing it)");
    }
}

// Parameters\Vrr 的缓存值：显示模块的能力判定与 DP 链路配置取它（声明在 dispout_vrr.h）。
// 本文件只调 log.c、feature_calc.c、hwq_calc.c、dispout_hwfq_calc.c、dispout_vrr_calc.c 与头文件内联函数，不调回 ddi.c、
// device.c 或别的环内文件：显示侧（dispout_dp.c、dispout_vidpn.c）经下面这个取值函数到这里，一调回去 dp/dpconn 就回到大环。
uint32_t
RkgDispVrrSwitchValue (VOID)
{
    return (uint32_t)RkgVrrSwitchValue;
}
#else  /* 只计算变体：没有显示目标，Vrr 开关恒 0（不读注册表，不记日志） */
VOID
RkgVrrReadSwitch (PCUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);
}

uint32_t
RkgDispVrrSwitchValue (VOID)
{
    return 0u;
}
#endif /* !RKG_MCDM */

// ---- 查询的快照 ------------------------------------------------------------------------------------------------------
// 只读 DriverEntry 记下的开关：系统在 StartDevice 之前就调这两个查询，引擎与硬件那时还没起来。

static uint32_t
RkgFeatureHwSchOn (VOID)
{
    BOOLEAN Present = FALSE;
    ULONG   Value = 0;

    RkgHwSchLoadValue(&Present, &Value);
    return (RkgHwSchNormalize(Present ? 1u : 0u, Value) == RKG_HWSCH_ON) ? 1u : 0u;
}

static uint32_t
RkgFeatureProbeBits (VOID)
{
    return RkgFeatureProbePresent ? RkgFeatureProbeValue : 0u;
}

// 硬件翻转队列的开关（Parameters\HwFlipQueue）。读法与 HwSch 相同：DriverEntry 记下的取值经同一个纯函数归一，
// 只有 1 算打开。级别 30 以下不读这个开关（本文件的读取函数在那里整段不编），恒报 0。
static uint32_t
RkgFeatureHwFlipQueueOn (VOID)
{
#if RKG_DDI_LEVEL >= 30
    BOOLEAN  Present = FALSE;
    ULONG    Value = 0;
    uint32_t Invalid = 0u;

    RkgHwfqLoadValue(&Present, &Value);
    return RkgHwfqCalcSwitch(Present ? 1u : 0u, Value, &Invalid);
#else
    return 0u;
#endif
}

// ---- 日志去重 --------------------------------------------------------------------------------------------------------
// 同一原因只写第一次，之后只计数。特性号 0～37 各一格，其它号共用最后一格；接口查询再按版本 0、1、2 分格。
#define RKG_FEATURE_LOG_SLOTS 39u

static LONG RkgFeatureSupportSeen[RKG_FEATURE_LOG_SLOTS];
static LONG RkgFeatureIfaceSeen[RKG_FEATURE_LOG_SLOTS][3];
static LONG RkgFeatureRequestSeen[5];       // QueryInterface 的版本 0、1、2、其它版本、缓冲太小
static LONG RkgFeatureHandoutSeen;

// 特性号 → 日志格。
static ULONG
RkgFeatureLogSlot (uint32_t FeatureId)
{
    return (FeatureId < (RKG_FEATURE_LOG_SLOTS - 1u)) ? (ULONG)FeatureId : (RKG_FEATURE_LOG_SLOTS - 1u);
}

// 不报支持的原因，写进第一次的日志。与特性表的 Enable 列一一对应。
static PCSTR
RkgFeatureNotSupportedReason (uint32_t FeatureId, uint32_t AllowExperimental)
{
    const RKG_FEATURE_ENTRY *E = RkgFeatureEntry(FeatureId);

    if (E == NULL) {
        return "the feature id is not in the table";
    }
    if (E->Experimental != 0u && AllowExperimental == 0u) {
        return "experimental feature and AllowExperimental is 0";
    }
    switch (E->Enable) {
    case RKG_FEATURE_ENABLE_HWSCH:
        return "switch Parameters\\HwSch is not 1";
    case RKG_FEATURE_ENABLE_PROBE:
        return "switch Parameters\\FeatureProbe is not 1 (bit 0 is 0)";
    case RKG_FEATURE_ENABLE_HWFLIPQUEUE:
        return "switch Parameters\\HwFlipQueue is not 1 or the hardware flip queue is not ready";
    default:
        return "this driver does not implement the feature";
    }
}

// ---- 接口里的两个函数（PASSIVE，都在系统问的时候调） ------------------------------------------------------------------
#if RKG_DDI_LEVEL >= 32

// 先把出参清成不支持，再按特性表回答。特性号不在表里返回 STATUS_INVALID_PARAMETER，写一行原因。
static NTSTATUS APIENTRY
RkgFeatureQuerySupport (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_QUERYFEATURESUPPORT pArgs)
{
    RKG_FEATURE_SUPPORT S;
    ULONG               FeatureId;
    ULONG               Slot;
    LONG                Nth;
    uint32_t            Known;

    UNREFERENCED_PARAMETER(hAdapter);       // 查询结果只取决于开关，与适配器状态无关
    if (pArgs == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    pArgs->MinSupportedVersion = 0;
    pArgs->MaxSupportedVersion = 0;
    pArgs->SupportedByDriver = FALSE;
    pArgs->SupportedOnCurrentConfig = FALSE;

    FeatureId = (ULONG)pArgs->FeatureId;
    Slot = RkgFeatureLogSlot((uint32_t)FeatureId);
    Known = RkgFeatureSupport((uint32_t)FeatureId, pArgs->AllowExperimental ? 1u : 0u, RkgFeatureHwSchOn(),
                              RkgFeatureProbeBits(), RkgFeatureHwFlipQueueOn(), (uint32_t)RKG_HWFQ_READY, &S);
    if (Known == RKG_FEATURE_QUERY_UNKNOWN) {
        Nth = InterlockedIncrement(&RkgFeatureSupportSeen[Slot]);
        if (Nth == 1) {
            GpuLog('W', "feature: QueryFeatureSupport id 0x%08lx -> STATUS_INVALID_PARAMETER (not a driver feature: the "
                   "table has 0-5 and 31-37; system features are in the high 4 bits)", FeatureId);
        }
        return STATUS_INVALID_PARAMETER;
    }

    pArgs->MinSupportedVersion = (DXGK_FEATURE_VERSION)S.MinVersion;
    pArgs->MaxSupportedVersion = (DXGK_FEATURE_VERSION)S.MaxVersion;
    pArgs->SupportedByDriver = (BOOLEAN)(S.SupportedByDriver != 0u);
    pArgs->SupportedOnCurrentConfig = (BOOLEAN)(S.SupportedOnCurrentConfig != 0u);
    Nth = InterlockedIncrement(&RkgFeatureSupportSeen[Slot]);
    if (Nth == 1) {
        if (S.SupportedByDriver != 0u) {
            GpuLog('I', "feature: QueryFeatureSupport %s (id %lu) allow experimental %u -> supported, versions %u..%u, "
                   "current config 1", RkgFeatureName((uint32_t)FeatureId), FeatureId, (ULONG)pArgs->AllowExperimental,
                   S.MinVersion, S.MaxVersion);
        } else {
            GpuLog('I', "feature: QueryFeatureSupport %s (id %lu) allow experimental %u -> not supported (%s), versions 0..0",
                   RkgFeatureName((uint32_t)FeatureId), FeatureId, (ULONG)pArgs->AllowExperimental,
                   RkgFeatureNotSupportedReason((uint32_t)FeatureId, pArgs->AllowExperimental ? 1u : 0u));
        }
    }
    return STATUS_SUCCESS;
}

// 不支持的特性与越界的版本都返回 STATUS_UNSUCCESSFUL（头文件把这两种情况定成同一个返回码），日志分行写原因。
// 特性报支持但没有接口时返回成功并报 InterfaceSize = 0。本驱动现在没有给任何特性提供接口。
static NTSTATUS APIENTRY
RkgFeatureQueryInterface (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_QUERYFEATUREINTERFACE pArgs)
{
    ULONG    FeatureId;
    ULONG    Slot;
    ULONG    VersionSlot;
    uint32_t InterfaceSize = 0u;
    uint32_t Result;
    LONG     Nth;

    UNREFERENCED_PARAMETER(hAdapter);
    if (pArgs == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    FeatureId = (ULONG)pArgs->FeatureId;
    Slot = RkgFeatureLogSlot((uint32_t)FeatureId);
    VersionSlot = ((ULONG)pArgs->Version < 3u) ? (ULONG)pArgs->Version : 2u;
    /* 入参没有 AllowExperimental：系统来要接口时按允许处理（表里也没有实验特性）。 */
    Result = RkgFeatureInterfaceQuery((uint32_t)FeatureId, (uint32_t)pArgs->Version, 1u, RkgFeatureHwSchOn(),
                                      RkgFeatureProbeBits(), RkgFeatureHwFlipQueueOn(), (uint32_t)RKG_HWFQ_READY,
                                      &InterfaceSize);
    pArgs->InterfaceSize = (UINT16)InterfaceSize;

    if (Result == RKG_FEATURE_IFACE_UNSUPPORTED) {
        Nth = InterlockedIncrement(&RkgFeatureIfaceSeen[Slot][VersionSlot]);
        if (Nth == 1) {
            GpuLog('W', "feature: QueryFeatureInterface %s (id %lu) version %u -> STATUS_UNSUCCESSFUL (%s)",
                   RkgFeatureName((uint32_t)FeatureId), FeatureId, (ULONG)pArgs->Version,
                   RkgFeatureNotSupportedReason((uint32_t)FeatureId, 1u));
        }
        return STATUS_UNSUCCESSFUL;
    }
    if (Result == RKG_FEATURE_IFACE_BAD_VERSION) {
        Nth = InterlockedIncrement(&RkgFeatureIfaceSeen[Slot][VersionSlot]);
        if (Nth == 1) {
            GpuLog('W', "feature: QueryFeatureInterface %s (id %lu) version %u -> STATUS_UNSUCCESSFUL (supported versions "
                   "are %u..%u)", RkgFeatureName((uint32_t)FeatureId), FeatureId, (ULONG)pArgs->Version,
                   RKG_FEATURE_VERSION_MIN, RKG_FEATURE_VERSION_MAX);
        }
        return STATUS_UNSUCCESSFUL;
    }

    Nth = InterlockedIncrement(&RkgFeatureIfaceSeen[Slot][VersionSlot]);
    if (Nth == 1) {
        GpuLog('I', "feature: QueryFeatureInterface %s (id %lu) version %u -> success, no interface (InterfaceSize 0)",
               RkgFeatureName((uint32_t)FeatureId), FeatureId, (ULONG)pArgs->Version);
    }
    return STATUS_SUCCESS;
}

// 接口的引用计数是空操作：接口本身是驱动里的静态函数表，没有要分配或释放的东西。
static VOID
RkgFeatureInterfaceReference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static VOID
RkgFeatureInterfaceDereference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

// ---- DxgkDdiQueryInterface(GUID_WDDM_INTERFACE_FEATURE) --------------------------------------------------------------
// 系统在 StartDevice 之前就会来要（开发板实测先要 2 版 56 字节、再要 1 版 48 字节）。适配器上下文从 AddDevice 起就有效，
// 这里只把它填进 Context 并交出函数表，不访问引擎、不分配内存。
NTSTATUS
RkgFeatureProvideInterface (PVOID AdapterContext, PQUERY_INTERFACE QueryInterface)
{
    PDXGKDDI_FEATURE_INTERFACE F;
    ULONG                      Slot;
    LONG                       Nth;

    if (QueryInterface == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Slot = ((ULONG)QueryInterface->Version < 3u) ? (ULONG)QueryInterface->Version : 3u;
    if (QueryInterface->Version != (USHORT)RKG_FEATURE_INTERFACE_VERSION_1) {
        Nth = InterlockedIncrement(&RkgFeatureRequestSeen[Slot]);
        if (Nth == 1) {
            GpuLog('W', "ddi: QueryInterface feature interface: version %u size %u requested -> STATUS_NOT_SUPPORTED (this "
                   "driver answers version 1, %u bytes only; the WDK headers define no version %u interface)",
                   (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size, RKG_FEATURE_INTERFACE_SIZE_V1,
                   (ULONG)QueryInterface->Version);
        }
        return STATUS_NOT_SUPPORTED;
    }
    if (QueryInterface->Interface == NULL || QueryInterface->Size < (USHORT)RKG_FEATURE_INTERFACE_SIZE_V1) {
        Nth = InterlockedIncrement(&RkgFeatureRequestSeen[4]);
        if (Nth == 1) {
            GpuLog('W', "ddi: QueryInterface feature interface version 1: buffer %p size %u is smaller than %u -> "
                   "STATUS_BUFFER_TOO_SMALL", QueryInterface->Interface, (ULONG)QueryInterface->Size,
                   RKG_FEATURE_INTERFACE_SIZE_V1);
        }
        return STATUS_BUFFER_TOO_SMALL;
    }

    F = (PDXGKDDI_FEATURE_INTERFACE)QueryInterface->Interface;
    RtlZeroMemory(F, sizeof(*F));
    F->Size = (USHORT)sizeof(*F);
    F->Version = (USHORT)RKG_FEATURE_INTERFACE_VERSION_1;
    F->Context = AdapterContext;
    F->InterfaceReference = RkgFeatureInterfaceReference;
    F->InterfaceDereference = RkgFeatureInterfaceDereference;
    F->QueryFeatureSupport = RkgFeatureQuerySupport;
    F->QueryFeatureInterface = RkgFeatureQueryInterface;

    Nth = InterlockedIncrement(&RkgFeatureHandoutSeen);
    if (Nth == 1) {
        GpuLog('I', "ddi: QueryInterface feature interface version 1 (%u bytes) handed out: context %p, HwSch %u, "
               "FeatureProbe 0x%lx", RKG_FEATURE_INTERFACE_SIZE_V1, AdapterContext, RkgFeatureHwSchOn(),
               (ULONG)RkgFeatureProbeBits());
    }
    return STATUS_SUCCESS;
}

#endif /* RKG_DDI_LEVEL >= 32 */

// =====================================================================================================================
// 系统侧的查询
// =====================================================================================================================

ULONG
RkgFeatureProbeBitsGet (VOID)
{
    return (ULONG)RkgFeatureProbeBits();
}

#if RKG_DDI_LEVEL >= 32
// 系统一侧的特性接口存在适配器上下文里（GPU_DEVICE.FeatureIfaceStore / FeatureIfaceOk）：StartDevice 取一次，之后每次
// 查询都用它，StopDevice 清掉。接口是否计引用没有查到依据，本驱动不调 InterfaceDereference（见 docs/kmd/lifecycle/ddi-upgrade/reference.md）。
C_ASSERT(sizeof(DXGK_FEATURE_INTERFACE) <= sizeof(((PGPU_DEVICE)0)->FeatureIfaceStore));
#define RkgFeatureOsInterface    (*(DXGK_FEATURE_INTERFACE *)Dev->FeatureIfaceStore)
#define RkgFeatureOsInterfaceOk  (Dev->FeatureIfaceOk)
static LONG                  RkgFeatureOsInterfaceSeen;

// StartDevice 在拿到回调表之后调。取不到时只写一次原因，查询按编译级别退回 qfs。
_Use_decl_annotations_
VOID
RkgFeatureGetSystemInterface (PGPU_DEVICE Dev)
{
    NTSTATUS St;

    if (Dev == NULL) {
        return;
    }
    RkgFeatureOsInterfaceOk = FALSE;
    RtlZeroMemory(&RkgFeatureOsInterface, sizeof(RkgFeatureOsInterface));
    if (Dev->Iface.DxgkCbQueryServices == NULL) {
        if (InterlockedIncrement(&RkgFeatureOsInterfaceSeen) == 1) {
            GpuLog('W', "feature: DxgkCbQueryServices is NULL -> no system feature interface; queries use qfs at WDDM %s",
                   RkgDdiLevelName(RKG_DDI_LEVEL));
        }
        return;
    }
    RkgFeatureOsInterface.Size = (USHORT)sizeof(RkgFeatureOsInterface);
    RkgFeatureOsInterface.Version = (USHORT)DXGK_FEATURE_INTERFACE_VERSION_1;
    St = Dev->Iface.DxgkCbQueryServices(Dev->DxgkDeviceHandle, DxgkServicesFeature, (PINTERFACE)&RkgFeatureOsInterface);
    if (NT_SUCCESS(St) && RkgFeatureOsInterface.IsFeatureEnabled != NULL) {
        RkgFeatureOsInterfaceOk = TRUE;
        if (InterlockedIncrement(&RkgFeatureOsInterfaceSeen) == 1) {
            GpuLog('I', "feature: system feature interface version %u size %u obtained -> queries use iface",
                   (ULONG)RkgFeatureOsInterface.Version, (ULONG)RkgFeatureOsInterface.Size);
        }
        return;
    }
    if (InterlockedIncrement(&RkgFeatureOsInterfaceSeen) == 1) {
        GpuLog('W', "feature: DxgkCbQueryServices(DxgkServicesFeature) -> 0x%08x (requested version %u size %u): no system "
               "feature interface; queries fall back to qfs at WDDM %s", St, (ULONG)DXGK_FEATURE_INTERFACE_VERSION_1,
               (ULONG)sizeof(RkgFeatureOsInterface), RkgDdiLevelName(RKG_DDI_LEVEL));
    }
}
#else
// 2.7～3.1 档的头文件里没有 DXGK_FEATURE_INTERFACE，按编译级别退回 qfs 或 ife，不向系统要接口。
_Use_decl_annotations_
VOID
RkgFeatureGetSystemInterface (PGPU_DEVICE Dev)
{
    UNREFERENCED_PARAMETER(Dev);
}
#endif

// 不允许或查询失败的原因只写第一次：按（特性号，原因）分格，特性号 0～37 各两格，其它号共用最后一对。
#define RKG_FEATURE_RESULT_SLOTS 39u

static LONG RkgFeatureResultSeen[RKG_FEATURE_RESULT_SLOTS][2];

// 查询一个特性系统允不允许打开。三条路的原始答复在这里取，整理与日志按 feature.h 的纯函数。
// 硬件调度（HWSCH）与原生栅栏的探查（NATIVE_FENCE）都走这一个入口。
_Use_decl_annotations_
ULONG
RkgFeatureQueryOsEnabled (PGPU_DEVICE Dev, ULONG FeatureId, PULONG CallOk)
{
    RKG_FEATURE_ANSWER  Raw;
    RKG_FEATURE_PROBE   Probe;
    RKG_FEATURE_SUPPORT Table;
    uint32_t            Via;
    uint32_t            DriverSupports;
    NTSTATUS            St = STATUS_NOT_SUPPORTED;
    ULONG               Slot;
    LONG                Nth;

    if (CallOk != NULL) {
        *CallOk = 0;
    }
    if (Dev == NULL) {
        return 0;
    }
    RtlZeroMemory(&Raw, sizeof(Raw));
    RtlZeroMemory(&Table, sizeof(Table));
    (VOID)RkgFeatureSupport((uint32_t)FeatureId, 1u, RkgFeatureHwSchOn(), RkgFeatureProbeBits(), RkgFeatureHwFlipQueueOn(),
                            (uint32_t)RKG_HWFQ_READY, &Table);
    DriverSupports = Table.SupportedByDriver;

#if RKG_DDI_LEVEL >= 32
    Via = RkgFeatureRoute((RkgFeatureOsInterfaceOk && RkgFeatureOsInterface.IsFeatureEnabled != NULL) ? 1u : 0u,
                          (uint32_t)RKG_DDI_LEVEL);
#else
    Via = RkgFeatureRoute(0u, (uint32_t)RKG_DDI_LEVEL);
#endif

    switch (Via) {
    case RKG_FEATURE_VIA_IFACE:
#if RKG_DDI_LEVEL >= 32
        {
            DXGKARGCB_ISFEATUREENABLED2 In;

            RtlZeroMemory(&In, sizeof(In));
            In.FeatureId = (DXGK_FEATURE_ID)FeatureId;
            /* 系统接口的第一参数是 StartDevice 拿到的 DeviceHandle，不是接口里的 Context（板上样例写法同此）。 */
            St = RkgFeatureOsInterface.IsFeatureEnabled(Dev->DxgkDeviceHandle, &In);
            Raw.Enabled = In.Result.Enabled;
            Raw.Known = In.Result.KnownFeature;
            Raw.Driver = In.Result.SupportedByDriver;
            Raw.Config = In.Result.SupportedOnCurrentConfig;
            Raw.Version = In.Result.Version;
        }
#endif
        break;
    case RKG_FEATURE_VIA_QFS:
#if RKG_DDI_LEVEL >= 29
        {
            DXGKARGCB_QUERYFEATURESUPPORT In;

            RtlZeroMemory(&In, sizeof(In));
            In.DeviceHandle = Dev->DxgkDeviceHandle;
            In.FeatureId = (DXGK_FEATURE_ID)FeatureId;
            In.DriverSupportState = 2u;     /* DXGK_FEATURE_SUPPORT_STABLE */
            St = Dev->Iface.DxgkCbQueryFeatureSupport(&In);
            Raw.Enabled = In.Enabled;
        }
#endif
        break;
    case RKG_FEATURE_VIA_IFE:
        {
            DXGKARGCB_ISFEATUREENABLED In;

            RtlZeroMemory(&In, sizeof(In));
            In.DeviceHandle = Dev->DxgkDeviceHandle;
            In.FeatureId = (DXGK_FEATURE_ID)FeatureId;
            St = Dev->Iface.DxgkCbIsFeatureEnabled(&In);
            Raw.Enabled = In.Enabled;
        }
        break;
    default:
        break;
    }

    (VOID)RkgFeatureProbe(Via, DriverSupports, NT_SUCCESS(St) ? 1u : 0u, &Raw, &Probe);
    if (CallOk != NULL) {
        *CallOk = Probe.CallOk;
    }
    GpuLog('I', "feature: %s os enabled %u ver %u known %u drv %u cfg %u via %s", RkgFeatureName((uint32_t)FeatureId),
           Probe.OsEnabled, Probe.Version, Probe.Known, Probe.Driver, Probe.Config, RkgFeatureViaName(Probe.Via));

    if (Probe.CallOk == 0u || Probe.OsEnabled == 0u) {
        Slot = RkgFeatureLogSlot((uint32_t)FeatureId);
        Nth = InterlockedIncrement(&RkgFeatureResultSeen[Slot][Probe.CallOk == 0u ? 0u : 1u]);
        if (Nth == 1) {
            if (Probe.CallOk == 0u) {
                GpuLog('W', "feature: %s not enabled: the %s query failed (status 0x%08x), no feature state is known",
                       RkgFeatureName((uint32_t)FeatureId), RkgFeatureViaName(Probe.Via), St);
            } else {
                GpuLog('I', "feature: %s not enabled: the OS answer is 0 (known %u drv %u cfg %u via %s)",
                       RkgFeatureName((uint32_t)FeatureId), Probe.Known, Probe.Driver, Probe.Config,
                       RkgFeatureViaName(Probe.Via));
            }
        }
    }
    return Probe.OsEnabled;
}
