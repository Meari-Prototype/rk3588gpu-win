// feature.c：WDDM 3.2 的特性接口与系统侧的退回链。四件事：
//   1. DriverEntry 读 Parameters\FeatureProbe。系统在 StartDevice 之前就问特性，开关必须先定下来。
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
#include "dispout_hwfq.h"       // RKG_HWFQ_READY 与开关归一（RkgHwfqCalcSwitch）：特性表第 1 号的报支持条件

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
// 只有 1 算打开。级别 30 以下不读这个开关（ddi.c 的读取函数在那里整段不编），恒报 0。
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

// 先把出参清成不支持，再按特性表回答。特性号不在表里返返回 STATUS_INVALID_PARAMETER，写一行原因。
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

// 不支持的特性与越界的版本都返返回 STATUS_UNSUCCESSFUL（头文件把这两种情况定成同一个返回码），日志分行写原因。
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
