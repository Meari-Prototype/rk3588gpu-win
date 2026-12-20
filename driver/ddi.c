// ddi.c：WDDM 显示微端口驱动的入口与 DDI 表。DriverEntry 读开关，按编译级别（ddilevel.h）与变体（WDDM 或 MCDM）填
//   DRIVER_INITIALIZATION_DATA 并调 DxgkInitialize。本文件实现设备与上下文的建毁、提交与完成上报、抢占、TDR 的两个 DDI、
//   单引擎复位、调试信息与引擎状态查询、其余可选 DDI，以及各 DDI 的诊断包装。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-ENTRY、KMD-SCH-CTX、KMD-SCH-FENCE、KMD-RCV-TDR、KMD-RCV-ENG、KMD-RCV-DIAG、VID-ENG-NODE、KMD-DIAG
//
// 函数签名与 IRQL 以 WDK 头为准，各函数前注明头文件名与 DDI 名。
//
// 本文件只挂表、不实现的 DDI：AddDevice/StartDevice/StopDevice/RemoveDevice/Unload/ResetDevice/SetPowerState（device.c）、
// InterruptRoutine/DpcRoutine（hw.c）、QueryAdapterInfo（qai.c）、Escape（escape.c）、分页五个（paging.c）、分配六个
// （alloc.c）、硬件调度一族（hwq.c）。
//
// 各节：
//   0. 句柄 → 上下文
//   1. 设备簿记与管理员位
//   2. 上下文：普通、系统、空、视频四种，构造与销毁各一份
//   3. 完成上报：SynchronizeExecution → NotifyInterrupt → QueueDpc；每节点的上报器
//   4. 提交与抢占
//   5. 分配：本体在 alloc.c
//   6. TDR：ResetFromTimeout 与 RestartFromTimeout 按 WDK 的两阶段分工
//   7. 其余 DDI：调试信息、引擎状态、单引擎复位、节点元数据、子设备查询、调频校准、虚拟机数据、QueryInterface、I2C
//   8. 诊断：DDI 名表、停设备时的计数表、RkgLog* 包装
//   9. Display 变体专有的三个桩
//   10. 2.9、3.0 与 3.2 新槽位的记录桩
//   之后是 DriverEntry 读的两个开关（HwSch、NewDdiStubs）与 DriverEntry 本身。
//
// 主要函数：
//   DriverEntry                     先 GpuLogInit(DriverObject, RegistryPath) 记下驱动对象与服务键路径并读 LiveLog；
//                                    读 HwSch、NewDdiStubs、FeatureProbe；
//                                    接口版本由 RkgDdiLevel 选（27、29、30、31、32，缺省 30），C_ASSERT 核每档的表大小与
//                                    新增槽位起点；MCDM 变体不挂显示 DDI
//   RkgCallerIsElevatedAdmin        CreateDevice 时查一次调用进程的令牌（elevated 才算管理员）；显示状态查询在 Escape 现场也调
//   RkgDeviceLookup                 Escape 用：在本适配器的设备表里认 hDevice；认不出返返回 NULL
//   RkgDxgkCreateDevice/DestroyDevice   设备簿记；虚拟机进程的设备一律不给管理员位（vmpolicy.h 的 RkgPvAdminGranted）；
//                                    DestroyDevice 代为销毁还挂着的上下文与硬件上下文
//   RkgDxgkCreateContext/DestroyContext 四种上下文按类型建毁（RkgContextNew / RkgContextDestroy）；普通上下文核 RKG_CTX_PRIV、
//                                    建组；虚拟机进程跳过按映像名的优先级映射（RkgPvSkipImagePrioMap）；拒绝 Flags.TestContext；
//                                    硬件调度的拒绝写出开关与系统的状态
//   RkgNotifyInterruptSync / RkgNotifyInterrupt  唯一的上报路径：SynchronizeExecution → NotifyInterrupt → QueueDpc
//   RkgDxgkSubmitCommandVirtual     分页包同步执行；普通提交转 RkgSubmitUser（Flags.Resubmission 认领被抢占保留的原提交）；
//                                    系统与空上下文的空包按空操作完成；带 Flags.VirtualMachineData 的提交计数（RkgPvNoteSubmit）
//   RkgDxgkPreemptCommand           转 submit.c 的抢占：切下退役表里没完成的项，对仍在执行被切下包的组发 SUSPEND，
//                                    组离槽后才报 DMA_PREEMPTED
//   RkgDxgkResetFromTimeout/RestartFromTimeout  Reset 在本 DDI 内持 HwGate 独占做完 ①～⑦（reset.c 的 RkgResetSteps），
//                                    Restart 只做 ⑧（屏蔽恢复、READY、看门狗）与补报；失败只置 Tdr.Failed 走 LOST，
//                                    仍返返回 SUCCESS（返回失败 = 蓝屏）
//   RkgTdrAbandon                   TDR 未 Restart 就 Stop/Remove 时把 RESETTING 收回成 LOST、清 Tdr.Active
//   RkgDxgkResetEngine              开关关时返回失败并记日志；开关开时做单引擎复位
//   RkgDxgkCollectDbgInfo           环形日志尾 + BucketingKey
//   RkgDxgkQueryDependentEngineGroup / QueryEngineStatus / GetNodeMetadata  节点元数据按 HwSch 的判定报调度属性
//   RkgDxgkCalibrateGpuClock        GPU 时钟与 CPU 时钟的对照
//   RkgDdiNames / RkgDiagLogCounters / RkgDdiRet / RkgLog*  诊断：DDI 名表、StopDevice 开头打计数表、返返回值包装
//   RkgDxgkSubmitCommandStub / RkgDxgkPresentStub / RkgDxgkControlInterruptStub  Display 变体的三个桩；Present 按
//                                    DXGK_PRESENTFLAGS 分四类计数
//   RkgNewDdi*                      2.9、3.0 与 3.2 新槽位的记录桩（NewDdiStubs = 1 时挂）
#include "gpuversion.h"         // GPU_DRIVER_VERSION：驱动版本串（取自 MSBuild 属性 Rk3588GpuVersion，见 gpuversion.h），本文件报告它
#include <ntifs.h>              // SeTokenIsAdmin / SeQueryInformationToken / PsReferencePrimaryToken（令牌查询）
#include "ddilevel.h"           // 级别 → 接口版本、WDDMVersion、名字；没有全局宏时按 RKG_DDI_LEVEL 回退。
                                // 必须在 wddmif.h 之前：d3dkmddi.h / dispmprt.h 用 DXGKDDI_INTERFACE_VERSION 选布局
#include "wddmif.h"
#include "reset.h"            // GpuFwResetHalt / GpuFwReloadAndStart（TDR 的固件复位与重载）
#include "dispout.h"          // RkgDispIrqInit / RkgDispControlInterrupt（显示中断与 ControlInterrupt）
#include "dispout_audio.h"    // RkgDispAudioDriverEntry：音频状态通知工作项的驱动对象
#include "dispout_hwfq.h"     // 硬件翻转队列开关的归一（RkgHwfqCalcSwitch；声明与到时的判定也在这一头）
#include "dispout_vrr.h"      // 可变刷新率开关的归一（RkgVrrCalcSwitch）与 RkgDispVrrSwitchValue 的定义
#include "dispout_hwfq_k.h"   // 硬件翻转队列的三个实体 DDI（设日志缓冲、更新日志、设中断目标）
#include "etw.h"              // 自己的 ETW provider（注册注销、复位与 MMU 故障事件）
#include "engreset.h"         // 单引擎复位的纯判定（RkgErPlan、快照上限、LastAbortedFenceId）
#include "hwq.h"              // 硬件调度开关 HwSch 的取值归一、特性握手判定与节点元数据的三个位
#include "hwq_calc.h"         // 引擎复位窗口的上报门控（RkgHwqWinGateSync / RkgHwqWinGateLog，实体在 hwq.c）
#include "jobseq.h"           // JsStreamRangeOk：提交核对里命令流范围的 48 位上限
#include "feature.h"          // 3.2 特性接口（读 FeatureProbe、回答 GUID_WDDM_INTERFACE_FEATURE，实体在 feature.c）
#include "histbuf.h"          // 历史缓冲头的镜像结构与格式化拷贝的纯函数（与主机单测同一份）
#include "qiname.h"           // QueryInterface 的接口名表（GUID → 名字、原因、类别）
#include "dispout_ddcci.h"    // I2C 接口的两个 DDI 转到 DDC/CI 传输（实体在 dispout_ddcci.c）
/* 一次性探针（定因后删）：系统 TDR 到达时的逐队列进展快照，规则见 jtdiag.h。 */
#include "jtdiag.h"

// 版本宏必须解析成当前级别声明的接口版本（d3dukmdt.h）；否则结构布局随版本漂移。
// 级别由 RKG_DDI_LEVEL 定，只认五档；每档锁自己的初始化表大小，2.8 不提供。
// 2.6 = 1224、2.7 = 1232、2.9 = 1264、3.0 = 1296、3.1 = 1376、3.2 = 1544 字节。后四档只在表尾追加槽位：
// 2.9 加 4 项（起点 1232）、3.0 加 4 项（起点 1264）、3.1 加 10 项（起点 1296）、3.2 加 21 项（起点 1376）。
// 已有的项一个偏移都不动，下面三条对五档都成立；头文件改了这几条就编不过，正好拦下布局漂移。
#if RKG_DDI_LEVEL == 27
C_ASSERT(DXGKDDI_INTERFACE_VERSION == 0xC004);
C_ASSERT(sizeof(DRIVER_INITIALIZATION_DATA) == 1232);
C_ASSERT(FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiControlInterrupt3) == 1224);       // = 2.6 的 sizeof，2.7 的最后一项
#elif RKG_DDI_LEVEL == 29
C_ASSERT(DXGKDDI_INTERFACE_VERSION == 0xE003);
C_ASSERT(sizeof(DRIVER_INITIALIZATION_DATA) == 1264);
C_ASSERT(FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetFlipQueueLogBuffer) == 1232);    // 2.9 的第一项，接在 2.7 表尾
#elif RKG_DDI_LEVEL == 30
C_ASSERT(DXGKDDI_INTERFACE_VERSION == 0xF003);
C_ASSERT(sizeof(DRIVER_INITIALIZATION_DATA) == 1296);
C_ASSERT(FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetAllocationBackingStore) == 1264); // 3.0 的第一项，接在 2.9 表尾
#elif RKG_DDI_LEVEL == 31
C_ASSERT(DXGKDDI_INTERFACE_VERSION == 0x10004);
C_ASSERT(sizeof(DRIVER_INITIALIZATION_DATA) == 1376);
C_ASSERT(FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCreateNativeFence) == 1296);         // 3.1 的第一项，接在 3.0 表尾
#elif RKG_DDI_LEVEL == 32
C_ASSERT(DXGKDDI_INTERFACE_VERSION == 0x11007);
C_ASSERT(sizeof(DRIVER_INITIALIZATION_DATA) == 1544);
C_ASSERT(FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCreateMemoryBasis) == 1376);         // 3.2 的第一项，接在 3.1 表尾
#endif
C_ASSERT(FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSubmitCommand) == 208);            // 2.6 起五档相同
C_ASSERT(FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCollectDiagnosticInfo) == 1208);   // 2.6 起五档相同
// 新槽位计数表与 ddilevel.h 的槽位下标一一对应（Diag.NewDdi[] 的长度）
C_ASSERT(RKG_DIAG_NEWDDI_SLOTS == RKG_DDI_NEWSLOT_COUNT);


// 系统/分页上下文的 ContextInfo：DmaBufferPrivateDataSize 按分页记录定（64 KiB，
// 与 qai.c 的 QUERYSEGMENT4.PagingBufferPrivateDataSize 同值）
#define RKG_SYSCTX_DMA_BUFFER_SIZE       (64u * 1024)
// 三类上下文的 DMA 缓冲段集合一律是光圈段：段集合的位号是段 Id − 1，光圈段 Id 见 vopmmu.h 的 RKG_SEG_APERTURE。
// VidMmInitDmaPool 要求该段带 Aperture 标志（qai.c 的 QUERYSEGMENT 只把光圈段报成 Aperture）。
#define RKG_CTX_DMA_SEGMENT_SET          (1u << (RKG_SEG_APERTURE - 1u))
#define RKG_SYSCTX_DMA_SEGMENT_SET       RKG_CTX_DMA_SEGMENT_SET
#define RKG_PAGING_PRIVATE_DATA_SIZE     (64u * 1024)         // ≥ 8256 = 64 + 512×16（一张满表的 UPDATE 记录）
C_ASSERT(RKG_PAGING_PRIVATE_DATA_SIZE >= FIELD_OFFSET(RKG_PAGING_REC, Pte) + 512u * sizeof(DXGK_PTE));

#if defined(RKG_MCDM) && RKG_MCDM
#define RKG_VARIANT_NOTE  ", MCDM variant"
#else
#define RKG_VARIANT_NOTE  ""
#endif

// =====================================================================================================================
// 0. 句柄 → 上下文（hContext 是本驱动建的簿记对象，校验 magic 后取）；设备句柄的核对是 render.h 的 RkgDeviceFromHandle
// =====================================================================================================================

static PRKG_CONTEXT
RkgContextFromHandle (HANDLE hContext)
{
  PRKG_CONTEXT C = (PRKG_CONTEXT)hContext;

  return (C != NULL && C->Magic == RKG_CONTEXT_MAGIC) ? C : NULL;
}

// 观察日志限频：每槽前 16 次逐条，之后每 256 次一条（行里的 #N = 累计次数）。模块级计数，只进日志
enum { RKG_OBS_NULLSUBMIT, RKG_OBS_PRESENT, RKG_OBS_SUBMIT, RKG_OBS_CTLINT, RKG_OBS_DESCRIBE, RKG_OBS_GETSTD, RKG_OBS_CREATE, RKG_OBS_OPEN,
       RKG_OBS_DESCRIBE_FAIL, RKG_OBS_FLIP, RKG_OBS_PRESENT_FLAGS, RKG_OBS_BLT_REC_SKIP, RKG_OBS_SUB_FENCE,
       RKG_OBS_SLOTS };      // 后三项：Describe 失败 / Flip 类 Present 成功 / 提交上的 Present 标志；末项：空提交里 DBLT 记录未执行的原因
static volatile LONG RkgObsCount[RKG_OBS_SLOTS];

static BOOLEAN
RkgObs (_In_ ULONG Slot, _Out_ LONG *Nth)
{
  *Nth = InterlockedIncrement(&RkgObsCount[Slot]);
  return (BOOLEAN)(*Nth <= 16 || (*Nth % 256) == 0);
}

// =====================================================================================================================
// 1. 设备簿记与管理员位（CreateDevice 时按调用进程的令牌定一次，虚拟机进程一律不给）
// =====================================================================================================================

// 两处虚拟机进程的日志各记一次，之后只计数（同一个原因只写第一次）。计数只进
// 日志，不进 RKG_DIAG——0xE01 的布局与用户态共用，加字段要升 ABI。位 0 用 vmpolicy.h 的 RkgPvSeenBit(0)。
static volatile LONG RkgVmAdminSeen;         // 位 0：已记过 "admin rights not granted"
static volatile LONG RkgVmAdminTimes;        // 带虚拟机进程标志的建设备次数（含记过的那一次）
static volatile LONG RkgVmPrioMapSeen;       // 位 0：已记过"虚拟机进程跳过按映像名映射"
static volatile LONG RkgVmPrioMapTimes;      // 虚拟机进程的普通上下文个数（含记过的那一个）

// 虚拟机数据（vm-data）：SetVirtualMachineData 的拒绝分类（vmpolicy.h 的 RkgPvSvmdReject，1..4）各记第一次，
// 之后只计数。计数只进日志，不进 RKG_DIAG——0xE01 的布局与用户态共用，加字段要升 ABI。槽号 = 原因号（1..4），
// 位图与计数都用 RkgPvSeenBit / RkgPvFirstLog 的口径。
static volatile LONG RkgSvmdRejSeen;                   // 位 1..4：该原因已记过一行
static volatile LONG RkgSvmdRejCount[5];               // [1..4]：各原因的拒绝次数（含记过的那一次）
static volatile LONG RkgSvmdDiffTimes;                 // 已有记录的工作者进程再收到不同记录的次数（只写第一次）

// 一个令牌是否为 elevated 管理员：SeTokenIsAdmin（Administrators 组且启用——UAC 过滤 token 里该组是 deny-only，
// 返返回 FALSE）且 TokenElevation.TokenIsElevated。SeQueryInformationToken 的 TokenElevation 查询分配一块缓冲，由这里释放；
// 查询失败按非管理员。调用者持令牌的引用（或持主令牌 / 主体上下文的锁）。PASSIVE。
static BOOLEAN
RkgTokenIsElevatedAdmin (_In_ PACCESS_TOKEN Tok)
{
  PTOKEN_ELEVATION Elev = NULL;
  BOOLEAN          Admin;

  Admin = SeTokenIsAdmin(Tok);
  if (Admin) {
    if (NT_SUCCESS(SeQueryInformationToken(Tok, TokenElevation, (PVOID *)&Elev)) && Elev != NULL) {
      Admin = (BOOLEAN)(Elev->TokenIsElevated != 0);
      ExFreePool(Elev);
    } else {
      Admin = FALSE;
    }
  }
  return Admin;
}

// 当前进程的主令牌是否为 elevated 管理员。CreateDevice 在创建者进程的上下文里被调 [推断]。
// 显示状态查询（escape.c 的 RkgEscDispState）不要求带设备，它在 Escape 现场调本函数判调用进程；原型在 wddmif.h。
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN
RkgCallerIsElevatedAdmin (VOID)
{
  PACCESS_TOKEN Tok;
  BOOLEAN       Admin;

  Tok = PsReferencePrimaryToken(PsGetCurrentProcess());
  if (Tok == NULL) {
    return FALSE;
  }
  Admin = RkgTokenIsElevatedAdmin(Tok);
  PsDereferencePrimaryToken(Tok);
  return Admin;
}

// 调用线程的有效令牌是否为 elevated 管理员：有客户端令牌（模拟）时取它，否则取本进程的主令牌，判定同上。
// Escape 分发层在管理级码上用它复核调用方——模拟成普通用户的线程即使建设备时是管理员，也在这里被拒。
// 主体上下文由 SeCaptureSubjectContext 取、SeLockSubjectContext 锁住，判完 SeUnlockSubjectContext 再
// SeReleaseSubjectContext，令牌用 SeQuerySubjectContextToken 这个宏取（[SDK: km/ntifs.h] 的这四个）：
// 解锁之后令牌不再由上下文引用，本函数不再访问它。Escape 在 PASSIVE、调用者进程的上下文里
// 执行（docs/kmd/diagnostics/diag-escapes/design.md 的“权限”一节）。原型在 wddmif.h。
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN
RkgCallerThreadIsElevatedAdmin (VOID)
{
  SECURITY_SUBJECT_CONTEXT Ctx;
  PACCESS_TOKEN            Tok;
  BOOLEAN                  Admin;

  SeCaptureSubjectContext(&Ctx);
  SeLockSubjectContext(&Ctx);
  Tok = SeQuerySubjectContextToken(&Ctx);            // 宏：有 ClientToken 取它，否则取 PrimaryToken
  Admin = (Tok != NULL) ? RkgTokenIsElevatedAdmin(Tok) : FALSE;
  SeUnlockSubjectContext(&Ctx);
  SeReleaseSubjectContext(&Ctx);
  return Admin;
}

// 设备查找（render.h 的声明写了调用约束）：hDevice 是 CreateDevice 交回 dxgkrnl 的驱动句柄（RKG_DEVICE*），dxgkrnl 在
// DDI 入参（DXGKARG_ESCAPE.hDevice 等）里原样交回。只在本适配器的 DevList 里按指针比对，不解引用调用方给的值：
// 不是本适配器的设备、已销毁的设备与随意的值都返返回 NULL。
_Use_decl_annotations_
PRKG_DEVICE
RkgDeviceLookup (PGPU_DEVICE Dev, HANDLE hDevice)
{
  PLIST_ENTRY E;
  KIRQL       Irql;
  PRKG_DEVICE Found = NULL;

  if (Dev == NULL || hDevice == NULL) {
    return NULL;
  }
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  for (E = Dev->DevList.Flink; E != &Dev->DevList; E = E->Flink) {
    PRKG_DEVICE D = CONTAINING_RECORD(E, RKG_DEVICE, Link);
    if ((HANDLE)D == hDevice) {
      Found = D;
      break;
    }
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  return Found;
}

/* d3dkmddi.h 的 DXGKDDI_CREATEDEVICE（PASSIVE）。簿记设备：收下系统给的 Flags（记入设备对象，日志里标出系统设备位），
 * 并按调用进程的令牌定管理员位。
 * 半虚拟化：hKmdProcess 指向的进程对象带虚拟机进程标志时 IsAdmin 一律为假。来宾进程的调用在宿主的 vmmem
 * 上下文里执行，主令牌是宿主的，令牌判定会把来宾进程当成管理员，而诊断 Escape 就按这一位放行。判定本身在
 * vmpolicy.h 的 RkgPvAdminGranted（纯函数）；取不到进程对象时按非虚拟机处理。
 * "admin rights not granted" 只记第一次，之后只计数。 */
NTSTATUS APIENTRY RkgDxgkCreateDevice(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CREATEDEVICE pCreateDevice)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    PRKG_DEVICE D;
    PRKG_PROCESS P;
    ULONG       VmClass;
    BOOLEAN     TokenAdmin;
    KIRQL       Irql;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_CREATEDEVICE);                 /* 每个入口先计数 */
    if (pCreateDevice == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    D = (PRKG_DEVICE)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*D), RKG_POOL_TAG);
    if (D == NULL) {
        return STATUS_NO_MEMORY;
    }
    D->Magic = RKG_DEVICE_MAGIC;
    D->Dev = Dev;
    D->hRtDevice = pCreateDevice->hDevice;           /* in：运行时句柄 */
    D->CreateFlags = pCreateDevice->Flags.Value;
    D->hKmdProcess = pCreateDevice->hKmdProcess;
    D->Pid = PsGetCurrentProcessId();
    P = RkgProcessFromHandle(D->hKmdProcess);        /* 不认识的句柄返返回 NULL，按非虚拟机处理 */
    VmClass = (P != NULL) ? (ULONG)RkgPvProcessClass(P->VmProcess, P->VmWorkerProcess) : 0ul;
    TokenAdmin = RkgCallerIsElevatedAdmin();         /* 令牌判定照旧做，虚拟机进程的做法是把它按成假 */
    D->IsAdmin = (BOOLEAN)RkgPvAdminGranted(VmClass, (ULONG)TokenAdmin);
    if (VmClass != 0ul) {
        UNICODE_STRING N;
        LONG           Old;
        LONG           Nth;

        RkgProcessVmName(P, &N);
        Old = InterlockedOr(&RkgVmAdminSeen, RkgPvSeenBit(0));
        Nth = InterlockedIncrement(&RkgVmAdminTimes);
        if (RkgPvFirstLog((int32_t)Old, 0)) {
            GpuLog('I', "ddi: create device %p: VM process, admin rights not granted (process %p, class %u, name %wZ, token "
                   "admin %u, pid %p); later VM devices are only counted #%ld", D, P, VmClass, &N, TokenAdmin, D->Pid, Nth);
        }
    }
    InitializeListHead(&D->CtxList);                 /* 本设备的普通上下文链 */
    InitializeListHead(&D->HwCtxList);               /* 本设备的硬件上下文链（DestroyDevice 代为销毁） */
    KeAcquireSpinLock(&Dev->DevListLock, &Irql);
    InsertTailList(&Dev->DevList, &D->Link);
    KeReleaseSpinLock(&Dev->DevListLock, Irql);
    pCreateDevice->hDevice = (HANDLE)D;              /* out：驱动句柄（Escape 的 hDevice 就是它） */
    GpuLog('I', "ddi: create device %p (rt %p, flags 0x%x%s, pid %p, admin %u, kmd process %p)", D, D->hRtDevice,
           D->CreateFlags, pCreateDevice->Flags.SystemDevice ? " system" : "", D->Pid, D->IsAdmin, D->hKmdProcess);
    return STATUS_SUCCESS;
}

static VOID RkgContextDestroy(_In_ PRKG_CONTEXT C, _In_z_ PCSTR Why);    /* 前置声明 */
static PCSTR RkgContextKindName(_In_ ULONG Kind);                         /* 前置声明 */

/* d3dkmddi.h 的 DXGKDDI_DESTROYDEVICE（单参 hDevice）。簿记销毁。
   还挂着的普通上下文（dxgkrnl 正常会先 DestroyContext）代为销毁——组 TERMINATE + 解绑后再放，'W' */
NTSTATUS APIENTRY RkgDxgkDestroyDevice(IN_CONST_HANDLE hDevice)
{
    PRKG_DEVICE D = RkgDeviceFromHandle(hDevice);
    PGPU_DEVICE Dev;
    KIRQL       Irql;

    if (D == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Dev = D->Dev;
    RkgDiagCountDdi(Dev, RKG_DDI_DESTROYDEVICE);
    for (;;) {
        PRKG_CONTEXT C = NULL;

        KeAcquireSpinLock(&Dev->DevListLock, &Irql);
        if (!IsListEmpty(&D->CtxList)) {
            C = CONTAINING_RECORD(D->CtxList.Flink, RKG_CONTEXT, DevLink);
        }
        KeReleaseSpinLock(&Dev->DevListLock, Irql);
        if (C == NULL) {
            break;
        }
        GpuLog('W', "ddi: destroy device %p: %scontext %p still open, destroying it first", D, RkgContextKindName(C->Kind), C);
        RkgContextDestroy(C, "(by DestroyDevice)");
    }
    RkgHwCtxCleanupDevice(D);                        /* 硬件上下文同款最后处理（hwq.c） */
    KeAcquireSpinLock(&Dev->DevListLock, &Irql);
    RemoveEntryList(&D->Link);
    KeReleaseSpinLock(&Dev->DevListLock, Irql);
    GpuLog(D->Contexts ? 'W' : 'I', "ddi: destroy device %p (%ld context(s) still open)", D, D->Contexts);
    D->Magic = 0;
    ExFreePoolWithTag(D, RKG_POOL_TAG);
    return STATUS_SUCCESS;
}

// =====================================================================================================================
// 2. 上下文（普通、系统、空、视频四种；构造 RkgContextNew 与销毁 RkgContextDestroy 各一份）
// =====================================================================================================================

// 普通（GpuMmu 虚拟）上下文的 ContextInfo——COS GPUVA 模式（DriverManagesResidency），
// DmaBufferSize 取非 0 的 64 KiB（dxgkrnl 是否拿它限 CommandLength 未查到，0 有挡掉全部提交的风险），私有数据 = sizeof(RKG_SUB_PRIV)
// （D3D 用户态驱动的私有数据上限）。
// 段集合不能是 0，开发板转储为证：应用的 Blt 类呈现在 DXGCONTEXT::Present 里首次给普通上下文建 DMA 池，dxgkrnl 给 GDI 上下文
// 建特权 DMA 池（DXGCONTEXT::EnsurePriviledgedDmaPool → dxgmms2!VidMmInitDmaPool）；段集合 0 时 AddDmaBufferToPool 走连续内存
// 分支、不建 VidMm 分配，随后拿空分配映射 GPU VA 而 0x3B。池只在第一次需要 DMA 缓冲时才建，不走旧式 Present 的上下文不受影响。
#define RKG_USRCTX_DMA_BUFFER_SIZE       (64u * 1024)
#define RKG_USRCTX_DMA_SEGMENT_SET       RKG_CTX_DMA_SEGMENT_SET
#define RKG_USRCTX_PRIVATE_DATA_SIZE     ((UINT)sizeof(RKG_SUB_PRIV))      // 336
#define RKG_NULLCTX_DMA_SEGMENT_SET      RKG_CTX_DMA_SEGMENT_SET
C_ASSERT(RKG_SYSCTX_DMA_SEGMENT_SET == (1u << (RKG_SEG_APERTURE - 1u)));
C_ASSERT(RKG_USRCTX_DMA_SEGMENT_SET == (1u << (RKG_SEG_APERTURE - 1u)));
C_ASSERT(RKG_NULLCTX_DMA_SEGMENT_SET == (1u << (RKG_SEG_APERTURE - 1u)));

// ---- 上下文的构造与销毁（四种类型共用一份；类型见 render.h 的 RKG_CTX_KIND_*） ----------------------------------------

// 分配并填公共字段：Magic、类型与三个类型布尔量、所属设备、运行时句柄、节点序、引擎亲和、建立标志，初始化硬件队列链、
// 设备链节点与呈现登记锁（其余字段由 ExAllocatePool2 清零）。不挂链、不计数：建法里可能失败的步骤都在 RkgContextPublish 之前。
static PRKG_CONTEXT
RkgContextNew (_In_ PRKG_DEVICE D, _In_ const DXGKARG_CREATECONTEXT *A, _In_ ULONG Kind)
{
  PRKG_CONTEXT C = (PRKG_CONTEXT)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*C), RKG_POOL_TAG);

  if (C == NULL) {
    GpuLog('W', "ddi: create context on device %p: cannot allocate RKG_CONTEXT (%u bytes, kind %lu) -> STATUS_NO_MEMORY", D,
           (ULONG)sizeof(*C), Kind);
    return NULL;
  }
  C->Magic = RKG_CONTEXT_MAGIC;
  C->Kind = Kind;
  C->System = (BOOLEAN)(Kind == RKG_CTX_KIND_SYSTEM);
  C->Null = (BOOLEAN)(Kind == RKG_CTX_KIND_NULL);
  C->Video = (BOOLEAN)(Kind == RKG_CTX_KIND_VIDEO);
  C->Dev = D->Dev;
  C->Device = D;
  C->hRtContext = A->hContext;
  C->NodeOrdinal = A->NodeOrdinal;
  C->EngineAffinity = A->EngineAffinity;
  C->CreateFlags = A->Flags.Value;
  InitializeListHead(&C->HwQList);
  InitializeListHead(&C->DevLink);
  KeInitializeSpinLock(&C->PBltLock);
  return C;
}

// 建成：填 ContextInfo、计数、挂 Device->CtxList、写回驱动句柄。ContextInfo 的公共部分（段集合一律光圈段、不打补丁）在这里，
// 各类型只给 DMA 缓冲大小、私有数据大小、分配表长度与"驻留由驱动管理"四项。
static VOID
RkgContextPublish (_In_ PRKG_CONTEXT C, _Inout_ DXGKARG_CREATECONTEXT *A, _In_ UINT DmaSize, _In_ UINT PrivSize,
                   _In_ UINT AllocList, _In_ BOOLEAN DriverResidency)
{
  PGPU_DEVICE Dev = C->Dev;
  KIRQL       Irql;

  RtlZeroMemory(&A->ContextInfo, sizeof(A->ContextInfo));
  A->ContextInfo.DmaBufferSize = DmaSize;
  A->ContextInfo.DmaBufferSegmentSet = RKG_CTX_DMA_SEGMENT_SET;
  A->ContextInfo.DmaBufferPrivateDataSize = PrivSize;
  A->ContextInfo.AllocationListSize = AllocList;
  A->ContextInfo.PatchLocationListSize = 0;
  A->ContextInfo.Caps.NoPatchingRequired = 1;
  A->ContextInfo.Caps.DriverManagesResidency = DriverResidency ? 1 : 0;
  A->ContextInfo.PagingCompanionNodeId = 0;
  InterlockedIncrement(&C->Device->Contexts);
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  InsertTailList(&C->Device->CtxList, &C->DevLink);
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  A->hContext = (HANDLE)C;
}

static PCSTR
RkgContextKindName (_In_ ULONG Kind)
{
  switch (Kind) {
  case RKG_CTX_KIND_USER:   return "";
  case RKG_CTX_KIND_NULL:   return "null ";
  case RKG_CTX_KIND_VIDEO:  return "video ";
  case RKG_CTX_KIND_SYSTEM: return "system ";
  default:                  return "? ";
  }
}

// CreateContext 的准入门上限：槽满时绑槽排队、空闲组 SUSPEND/RESUME 换进换出，因此准入只留一条宽松护栏挡失控泄漏。
// 数值 RKG_WDDM_GROUP_LIMIT 在 render.h；建硬件上下文共用同一条护栏。

// 映像名 → 优先级映射。取当前进程映像全路径（ntifs.h 的 SeLocateProcessImageName，PASSIVE；
// CreateContext 在创建者进程的上下文里被调 [推断]），比文件名部分（不分大小写）：内建 dwm.exe 或
// Parameters\PriorityProcesses（REG_MULTI_SZ，StartDevice 读一次，device.c）。命中 → 打一行 + prio_map、返返回 TRUE（GPU 内核驱动
// 自己提 HIGH，不过特权门；不用截 15 字符的 PsGetProcessImageFileName，也不用要再开句柄的 ZwQueryInformationProcess）。
static BOOLEAN
RkgImagePrioMap (_In_ PRKG_ENGINE Eng)
{
  static const UNICODE_STRING Dwm = RTL_CONSTANT_STRING(L"dwm.exe");   // 内建项（白名单读不到也总有它）
  PUNICODE_STRING Path = NULL;
  UNICODE_STRING  Base, E;
  PCWSTR          P, End;
  ULONG           i;

  if (!NT_SUCCESS(SeLocateProcessImageName(PsGetCurrentProcess(), &Path)) || Path == NULL) {
    return FALSE;
  }
  for (i = Path->Length / sizeof(WCHAR); i > 0 && Path->Buffer[i - 1] != L'\\'; i--) {   // 文件名部分 = 最后一个 '\' 之后
  }
  Base.Buffer = Path->Buffer + i;
  Base.Length = Path->Length - (USHORT)(i * sizeof(WCHAR));
  End = (PCWSTR)((PUCHAR)Eng->PrioProcs + Eng->PrioProcsBytes);
  for (P = Eng->PrioProcs; P < End && *P != L'\0'; P += E.Length / sizeof(WCHAR) + 1) {   // device.c 已强制双 NUL 收尾
    RtlInitUnicodeString(&E, P);
    if (RtlEqualUnicodeString(&Base, &E, TRUE)) {
      goto Hit;
    }
  }
  if (!RtlEqualUnicodeString(&Base, &Dwm, TRUE)) {
    ExFreePool(Path);
    return FALSE;
  }
Hit:
  InterlockedIncrement(&Eng->WStat.PrioMap);
  GpuLog('I', "prio map: process %p image %wZ -> HIGH", PsGetCurrentProcess(), &Base);
  ExFreePool(Path);
  return TRUE;
}

// 普通上下文 = 一个 WDDM 组的簿记。私有数据 RKG_CTX_PRIV 拷到栈上核
// （QueueCount 只核非 0 且 ≤ RKG_MAX_CS_PER_CSG，多队列放开——PanVK 首个 CreateContextVirtual 即 3 队列；> CsSlotCount 与
// 每队列 RingSize/Prio 由 group.c RkgGroupCheckParams 核）→ hDevice → RKG_DEVICE.hKmdProcess → RKG_PROCESS → VM → group.c 建组簿记
// 与内核对象（不绑槽、不 START；绑槽在调度线程）→ RKG_CONTEXT（Group）→ ContextInfo。失败一律记 'W'/'E' + ctx_rejected。
static NTSTATUS
RkgCreateUserContext (_In_ PRKG_DEVICE D, _Inout_ DXGKARG_CREATECONTEXT *A)
{
  PGPU_DEVICE  Dev = D->Dev;
  PRKG_ENGINE  Eng = RkgEng(Dev);
  RKG_CTX_PRIV Priv;
  PRKG_PROCESS P;
  PRKG_CONTEXT C;
  RKG_GROUP   *G = NULL;
  PLIST_ENTRY  E;
  ULONG        Groups = 0;
  ULONG        VmClass;
  BOOLEAN      VmPrio;
  BOOLEAN      HwQueue = FALSE;                      // 这个上下文可以挂硬件队列
  NTSTATUS     St = STATUS_SUCCESS;

  RtlZeroMemory(&Priv, sizeof(Priv));
  if (A->pPrivateDriverData == NULL || A->PrivateDriverDataSize < sizeof(RKG_CTX_PRIV)) {
    St = STATUS_INVALID_PARAMETER;
    GpuLog('W', "ddi: create context on device %p: private data %p / %u bytes (need %u = RKG_CTX_PRIV)", D, A->pPrivateDriverData,
           A->PrivateDriverDataSize, (ULONG)sizeof(RKG_CTX_PRIV));
    goto Reject;
  }
  __try {
    RtlCopyMemory(&Priv, A->pPrivateDriverData, sizeof(Priv));
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    St = STATUS_INVALID_PARAMETER;
    GpuLog('W', "ddi: create context on device %p: private data %p not readable (0x%08x)", D, A->pPrivateDriverData,
           GetExceptionCode());
    goto Reject;
  }
  if (Priv.Magic != RKG_CTX_PRIV_MAGIC || Priv.Version != RKG_CTX_PRIV_VERSION || Priv.Flags != 0) {
    St = STATUS_INVALID_PARAMETER;
    GpuLog('W', "ddi: create context on device %p: RKG_CTX_PRIV magic %08x version %u flags %x (want %08x / %u / 0)", D, Priv.Magic,
           Priv.Version, Priv.Flags, RKG_CTX_PRIV_MAGIC, RKG_CTX_PRIV_VERSION);
    goto Reject;
  }
  if (Priv.QueueCount == 0 || Priv.QueueCount > RKG_MAX_CS_PER_CSG) {
    St = STATUS_INVALID_PARAMETER;                   // 多队列放开；> CsSlotCount 的拒绝留在 group.c（不重复）
    GpuLog('W', "ddi: create context on device %p: QueueCount %u (1..%u) -> STATUS_INVALID_PARAMETER", D, Priv.QueueCount,
           (ULONG)RKG_MAX_CS_PER_CSG);
    goto Reject;
  }
  if (A->NodeOrdinal != 0) {
    St = STATUS_INVALID_PARAMETER;                   // 单节点
    GpuLog('W', "ddi: create context on device %p: node %u (single node 0)", D, A->NodeOrdinal);
    goto Reject;
  }
  if (A->Flags.HwQueueSupported) {
    /* 硬件调度真正生效（开关 1、系统允许、DDI 已挂表）时接受，并记下这个上下文可以挂硬件队列。
       其余情况返返回 STATUS_NOT_SUPPORTED，拒绝行写出开关与系统的状态。 */
    if (RkgHwqAcceptHwQueueSupported(Eng->HwSchActive, (Eng->HwSch == RKG_HWSCH_ON) ? 1u : 0u) == RKG_HWQ_ACCEPT_YES) {
      HwQueue = TRUE;                                /* 建成后再写 accepted 行（见本函数末尾），免得先"接受"再拒绝 */
    } else {
      St = STATUS_NOT_SUPPORTED;                     // 不支持 HW 队列（没挂 CreateHwContext/HwQueue）
      /* 原因写明开关与系统的状态——系统代建的硬件队列也走这一条，看日志就知道要开哪个开关。 */
      GpuLog('W', "ddi: create context on device %p: flags 0x%x ask for HW queues -> STATUS_NOT_SUPPORTED (no hardware queue DDI "
             "is hooked yet; HwSch %lu, os allows %lu, declared %lu)", D, A->Flags.Value, Eng->HwSch, Eng->HwSchOsAllows,
             Eng->HwSchActive);
      goto Reject;
    }
  }
  if (!A->Flags.VirtualAddressing) {
    GpuLog('W', "ddi: create context on device %p: flags 0x%x without VirtualAddressing (accepted; the driver only takes GPU VA submission)",
           D, A->Flags.Value);
  }
  // GPU_INFO / CSIF 只在引擎 START 后可用（组参数检查要用）。运行时电源断电期间（RtpmOff 为 1、引擎 SUSPENDED）缓存仍
  //   有效，建组只改内存，同样放行、不唤醒（gpu_rtpm_calc.h 的 RkgGpuRtpmCtxCreateOk）：用户态驱动建设备之后空闲 50 ms
  //   就断电，随后建上下文被拒时应用收到设备移除
  if (RkgGpuRtpmCtxCreateOk((uint32_t)Eng->State, (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) ? 1u : 0u) == 0u) {
    St = STATUS_DEVICE_NOT_READY;
    GpuLog('W', "ddi: create context on device %p: engine state %ld (not READY or RESETTING, and not SUSPENDED by the runtime "
           "power off; RtpmOff %ld) -> STATUS_DEVICE_NOT_READY", D, Eng->State, Eng->RtpmOff);
    goto Reject;
  }
  // 准入用宽松护栏（宏在 RkgCreateUserContext 上方）；绑不上槽的组在调度线程排队 / 换进换出，不是错误
  RkgLockAcquire(&Eng->SchedLock);
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    Groups++;
  }
  RkgLockRelease(&Eng->SchedLock);
  if (Groups >= RKG_WDDM_GROUP_LIMIT) {
    St = STATUS_DEVICE_BUSY;
    GpuLog('W', "ddi: create context on device %p: %lu WDDM groups already exist (admission limit %u) -> STATUS_DEVICE_BUSY", D,
           Groups, RKG_WDDM_GROUP_LIMIT);
    goto Reject;
  }
  P = RkgProcessFromHandle(D->hKmdProcess);
  if (P == NULL || P->Vm == NULL || P->LeafCount != RKG_RESV_LEAVES) {
    St = STATUS_INSUFFICIENT_RESOURCES;              // 无预留区或叶表时，环与同步对象没有地方放
    GpuLog('E', "ddi: create context on device %p: process %p has no reservation / KMD leaf tables (leaves %u, resv status "
           "0x%08x) -> STATUS_INSUFFICIENT_RESOURCES", D, P, (P != NULL) ? P->LeafCount : 0, (P != NULL) ? P->ResvStatus : 0);
    goto Reject;
  }
  RkgVmGet(P->Vm);                                   // 转给组（RkgGroupCreateWddm 成功持有、失败放）
  // 虚拟机进程不按映像名给高优先级。来宾里的 dwm 在宿主看是 vmmem，映像名对不上内建项与
  // Parameters\PriorityProcesses，映射本来就不会命中；第一个虚拟机进程上下文记一行，之后只计数。
  VmClass = (ULONG)RkgPvProcessClass(P->VmProcess, P->VmWorkerProcess);
  VmPrio = FALSE;
  if (RkgPvSkipImagePrioMap(VmClass)) {
    UNICODE_STRING N;
    LONG           Old;
    LONG           Nth;

    RkgProcessVmName(P, &N);
    Old = InterlockedOr(&RkgVmPrioMapSeen, RkgPvSeenBit(0));
    Nth = InterlockedIncrement(&RkgVmPrioMapTimes);
    if (RkgPvFirstLog((int32_t)Old, 0)) {
      GpuLog('I', "ddi: create context on device %p: VM process, image-name priority map skipped (process %p, class %u, "
             "name %wZ); later VM contexts are only counted #%ld", D, P, VmClass, &N, Nth);
    }
  } else {
    VmPrio = RkgImagePrioMap(Eng);                   // 映像名命中时已打 prio map 行；映射不过特权门
  }
  St = RkgGroupCreateWddmEx(Eng, P->Vm, &Priv, VmPrio, &G);
  if (!NT_SUCCESS(St)) {
    goto Reject;                                     // group.c 已记 'W'/'E'
  }
  C = RkgContextNew(D, A, RKG_CTX_KIND_USER);
  if (C == NULL) {
    RkgGroupDestroyWddm(Eng, G);
    St = STATUS_NO_MEMORY;
    goto Reject;
  }
  C->HwQueueSupported = HwQueue;
  C->Group = G;
  G->SchedLogContext = (HANDLE)C;                    // 调度日志的 hKmdContext 用返回给系统的驱动句柄
  RkgContextPublish(C, A, RKG_USRCTX_DMA_BUFFER_SIZE, RKG_USRCTX_PRIVATE_DATA_SIZE, 0, TRUE);
  InterlockedIncrement(&Eng->WStat.CtxCreated);
  // 日志分两行（GpuLog 单行上限 512 字节）；逐队列 "i:p优先级/r环长" 串照 RkgDiagLineAdd 的拼法
  {
    CHAR  Qs[RKG_MAX_CS_PER_CSG * 16 + 1];
    ULONG Qi, Qn = 0;

    Qs[0] = '\0';
    for (Qi = 0; Qi < Priv.QueueCount; Qi++) {
      CHAR   Item[24];
      size_t N = 0;

      (VOID)RtlStringCbPrintfA(Item, sizeof(Item), "%s%u:p%u/r%u", (Qi != 0) ? ";" : "", Qi, Priv.Queues[Qi].Priority,
                               Priv.Queues[Qi].RingSize);
      (VOID)RtlStringCbLengthA(Item, sizeof(Item), &N);
      if (Qn + N >= sizeof(Qs)) {
        break;                                       // 护栏：8 项 × 16 字符必在缓冲内
      }
      RtlCopyMemory(Qs + Qn, Item, N + 1);
      Qn += (ULONG)N;
    }
    GpuLog('I', "ddi: create context %p (wddm group %u) on device %p: rt %p flags 0x%x affinity 0x%x pid %p; priv prio %u max %u/%u/%u "
           "masks c %llx f %llx t %llx queues %u qs %s", C, G->Handle, D, C->hRtContext, C->CreateFlags, C->EngineAffinity,
           PsGetCurrentProcessId(), Priv.GroupPriority, Priv.MaxCompute, Priv.MaxFragment, Priv.MaxTiler, Priv.ComputeMask,
           Priv.FragmentMask, Priv.TilerMask, Priv.QueueCount, Qs);
  }
  GpuLog('I', "ddi: context %p: process %p vm %u reservation linked %u root %llx (%s); ContextInfo dma %u segset 0x%x priv %u "
         "alloclist %u patch %u caps 0x%x (nopatch %u residency %u) companion %u", C, P, P->Vm->Id, RkgProcessResvLinked(D->hKmdProcess),
         P->Vm->RootPa, P->Vm->RootFromDdi ? "SetRootPageTable" : "lvl-3 UPDATE / none yet", A->ContextInfo.DmaBufferSize,
         A->ContextInfo.DmaBufferSegmentSet, A->ContextInfo.DmaBufferPrivateDataSize, A->ContextInfo.AllocationListSize,
         A->ContextInfo.PatchLocationListSize, A->ContextInfo.Caps.Value, (ULONG)A->ContextInfo.Caps.NoPatchingRequired,
         (ULONG)A->ContextInfo.Caps.DriverManagesResidency, A->ContextInfo.PagingCompanionNodeId);
  if (HwQueue) {
    GpuLog('I', "ddi: context %p: HwQueueSupported accepted (HwSch %lu, os allows %lu, declared %lu): it can host hardware "
           "queues on its own WDDM group %u", C, Eng->HwSch, Eng->HwSchOsAllows, Eng->HwSchActive, G->Handle);
  }
  return STATUS_SUCCESS;

Reject:
  InterlockedIncrement(&Eng->WStat.CtxRejected);
  return St;
}

// 空上下文——dxgkrnl / dwm 给 IDD 渲染适配器建的 GDI 上下文（GDI 设备上 flags 0x6 = GdiContext | VirtualAddressing，
// 无 D3D 用户态驱动的私有数据）。不建组、不占 CSG 槽、不访问 GPU；挂 Device->CtxList（销毁走 RkgContextDestroy，组 NULL 只拆簿记）。ContextInfo：
// AllocationListSize = 256（GDI 上下文必须，d3dkmddi.h 的 DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT）；DMA 段集合 0x1
// （见 RKG_NULLCTX_DMA_SEGMENT_SET）；其余同普通上下文，但驻留不归驱动管（没有 D3D 用户态驱动调 MakeResident）。只持 DevListLock
// 硬件调度生效时还接受 HwQueueSupported（开发板实测 dwm 的 GDI 上下文 flags 为 0x16）。系统在建上下文成功后
// 立即为它建硬件队列，随后经它提交 GDI 的 Present；本驱动为这种上下文建无组队列，提交只执行 blt/fill 记录。
static LONG RkgNullCtxRejNode;      // 节点不是 0
static LONG RkgNullCtxRejHwQueue;   // 带 HwQueueSupported，但硬件调度没生效

// 两个拒绝原因各一个计数器：第一次写全对象、字段与取值，之后只计数，每 64 次重报一行。
static BOOLEAN
RkgNullCtxRejectGate (volatile LONG *Seen, PRKG_DEVICE D, _In_z_ PCSTR Short)
{
  LONG     N = InterlockedIncrement(Seen);
  uint32_t Action = RkgHwqRejectAction((uint32_t)N);

  if (Action == RKG_HWQ_REJECT_PERIODIC) {
    GpuLog('W', "ddi: null context on device %p: same rejection, total %ld: %s", D, N, Short);
  }
  return (Action == RKG_HWQ_REJECT_FIRST) ? TRUE : FALSE;
}

static NTSTATUS
RkgCreateNullContext (_In_ PRKG_DEVICE D, _Inout_ DXGKARG_CREATECONTEXT *A)
{
  PGPU_DEVICE  Dev = D->Dev;
  PRKG_ENGINE  Eng = RkgEng(Dev);
  PRKG_CONTEXT C;
  uint32_t     Plan;
  BOOLEAN      HwQueue;

  if (A->NodeOrdinal != 0) {
    /* 单节点。这一条与 HwQueueSupported 分开判，日志才能看出是哪一条拒绝的。 */
    if (RkgNullCtxRejectGate(&RkgNullCtxRejNode, D, "node is not 0 (single node)")) {
      GpuLog('W', "ddi: null context on device %p: node %u (single node 0) -> STATUS_INVALID_PARAMETER", D, A->NodeOrdinal);
    }
    return STATUS_INVALID_PARAMETER;
  }
  Plan = RkgHwqNullCtxPlan(A->Flags.Value, (Eng != NULL) ? Eng->HwSchActive : 0u,
                           (Eng != NULL && Eng->HwSch == RKG_HWSCH_ON) ? 1u : 0u);
  if (Plan == RKG_HWQ_NULLCTX_REJECT) {
    /* 写出对象、字段 flags 与取值，以及开关与系统的状态——看日志就知道要开哪个开关。 */
    if (RkgNullCtxRejectGate(&RkgNullCtxRejHwQueue, D, "HwQueueSupported without hardware scheduling")) {
      GpuLog('W', "ddi: null context on device %p: flags 0x%x ask for HW queues (GdiContext %u, HwQueueSupported 1) -> "
             "STATUS_NOT_SUPPORTED (HwSch %lu, os allows %lu, declared %lu)", D, A->Flags.Value, A->Flags.GdiContext,
             (Eng != NULL) ? Eng->HwSch : 0u, (Eng != NULL) ? Eng->HwSchOsAllows : 0u,
             (Eng != NULL) ? Eng->HwSchActive : 0u);
    }
    return STATUS_NOT_SUPPORTED;
  }
  HwQueue = (Plan == RKG_HWQ_NULLCTX_ACCEPT) ? TRUE : FALSE;
  C = RkgContextNew(D, A, RKG_CTX_KIND_NULL);        // 节点 0（上面已判），Group = NULL
  if (C == NULL) {
    return STATUS_NO_MEMORY;
  }
  C->HwQueueSupported = HwQueue;                     // 硬件调度生效时接受，可挂无组硬件队列
  RkgContextPublish(C, A, RKG_USRCTX_DMA_BUFFER_SIZE, RKG_USRCTX_PRIVATE_DATA_SIZE, DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT,
                    FALSE);
  InterlockedIncrement(&RkgEng(Dev)->WStat.NullCtxCreated);
  GpuLog('I', "ddi: null context %p created on device %p (device flags 0x%x, pid %p): rt %p flags 0x%x affinity 0x%x; ContextInfo dma %u "
         "segset 0x%x priv %u alloclist %u patch %u caps 0x%x", C, D, D->CreateFlags, D->Pid, C->hRtContext, C->CreateFlags,
         C->EngineAffinity, A->ContextInfo.DmaBufferSize, A->ContextInfo.DmaBufferSegmentSet, A->ContextInfo.DmaBufferPrivateDataSize,
         A->ContextInfo.AllocationListSize, A->ContextInfo.PatchLocationListSize, A->ContextInfo.Caps.Value);
  if (HwQueue) {
    GpuLog('I', "ddi: null context %p (gdi, no group): HwQueueSupported accepted (HwSch %lu, os allows %lu, declared %lu): it can "
           "host a hardware queue that executes blt/fill records on the CPU and never the paging command table", C,
           (Eng != NULL) ? Eng->HwSch : 0u, (Eng != NULL) ? Eng->HwSchOsAllows : 0u,
           (Eng != NULL) ? Eng->HwSchActive : 0u);
  }
  return STATUS_SUCCESS;
}

// 唯一的销毁：摘 Device->CtxList、减计数 → 放呈现登记 → 拆本上下文上的硬件队列 → 按类型收尾（普通上下文：组 TERMINATE +
// 解绑、作业带错完成、放组引用；视频上下文：减视频上下文数，影子页表归进程，只在 RkgDxgkDestroyProcess 释放）→ 还池。
// DestroyContext 与 DestroyDevice（最后处理）共用。
static VOID
RkgContextDestroy (_In_ PRKG_CONTEXT C, _In_z_ PCSTR Why)
{
  PGPU_DEVICE Dev = C->Dev;
  PRKG_ENGINE Eng = RkgEng(Dev);
  PRKG_DEVICE D = C->Device;
  RKG_GROUP  *G = C->Group;
  ULONG       Handle = (G != NULL) ? G->Handle : 0;
  ULONG       Kind = C->Kind;
  KIRQL       Irql;

  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  if (!IsListEmpty(&C->DevLink)) {
    RemoveEntryList(&C->DevLink);
    InitializeListHead(&C->DevLink);
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  InterlockedDecrement(&D->Contexts);
  // 登记副本就在 RKG_CONTEXT 里，随还池一起释放；这里先取出写一行，板上据此确认登记的生命周期结束（登记行与这一行的
  // context 指针相同）。锁只护整块拷贝，日志在锁外。
  if (C->PBltValid) {
    RKG_PRESENT_BLT_REG Gone;

    KeAcquireSpinLock(&C->PBltLock, &Irql);
    Gone = C->PBltReg;
    RtlZeroMemory(&C->PBltReg, sizeof(C->PBltReg));
    C->PBltValid = FALSE;
    KeReleaseSpinLock(&C->PBltLock, Irql);
    GpuLog('I', "ddi: context %p released its present blt registration (template %llx/%u swap %llx/%u, queue %u) %s", C,
           Gone.TemplateVa, Gone.TemplateSize, Gone.SwapVa, Gone.SwapSize, Gone.QueueIndex, Why);
  }
  RkgHwqTeardownContextQueues(C, Why);               // 先拆这个上下文上的硬件队列，再拆组
  if (C->Video) {
    RkgVidEncResDetach(Dev, C);                      // 视频上下文的结果环随上下文释放（未挂环时为空操作）
  }
  C->Magic = 0;

  C->Group = NULL;
  switch (Kind) {
  case RKG_CTX_KIND_USER:
    if (G != NULL) {
      RkgGroupDestroyWddm(Eng, G);
    }
    InterlockedIncrement(&Eng->WStat.CtxDestroyed);
    break;
  case RKG_CTX_KIND_NULL:
    InterlockedIncrement(&Eng->WStat.NullCtxDestroyed);
    break;
  case RKG_CTX_KIND_VIDEO:
    GpuLog('I', "ddi: video context %p: node %u, process %p, shadow %p (the shadow is released only with the process); "
           "%ld video context(s) left", C, C->NodeOrdinal, RkgProcessFromHandle(D->hKmdProcess), C->VidShadow,
           InterlockedDecrement(&Dev->Vid.VidCtxCount));
    break;
  default:
    break;
  }
  GpuLog('I', "ddi: destroy %scontext %p on device %p (wddm group %u, %ld submission(s)) %s", RkgContextKindName(Kind), C, D,
         Handle, C->Submits, Why);
  ExFreePoolWithTag(C, RKG_POOL_TAG);
}

// ---- 视频节点与视频上下文（docs/video/engine/nodes） --------------------------------------------------------------------

// 节点序超出报出的节点数时的拒绝。五个入口（建上下文与四个按节点的查询接口）共用。按（入口，节点序）各一个计数：每一格
// 第一次写对象（设备）、入口名、节点序与报出的节点数，之后只计数。入口按名字归格（表外的名字共用最后一格），节点序 3 以上
// 共用一格。Dev->Vid.NodeRefused 是合计。
#define RKG_VNR_APIS             6u
#define RKG_VNR_NODES            4u
static volatile LONG RkgVnrSeen[RKG_VNR_APIS][RKG_VNR_NODES];

static NTSTATUS
RkgVidNodeRefuse (_In_ PGPU_DEVICE Dev, _In_ ULONG Nodes, _In_ UINT NodeOrdinal, _In_z_ PCSTR Api)
{
    static const PCSTR Names[RKG_VNR_APIS - 1u] = {
        "create context", "QueryDependentEngineGroup", "QueryEngineStatus", "GetNodeMetadata", "CalibrateGpuClock"
    };
    ULONG Ai = RKG_VNR_APIS - 1u;
    ULONG Ni = (NodeOrdinal < RKG_VNR_NODES) ? NodeOrdinal : (RKG_VNR_NODES - 1u);
    ULONG i;
    LONG  N;

    for (i = 0; i < RKG_VNR_APIS - 1u; i++) {
        if (strcmp(Api, Names[i]) == 0) {
            Ai = i;
            break;
        }
    }
    (VOID)InterlockedIncrement(&Dev->Vid.NodeRefused);
    N = InterlockedIncrement(&RkgVnrSeen[Ai][Ni]);
    if (N == 1) {
        /* 单元按 vdec0、AV1、编码核的次序编成节点（跳过的单元不占号），节点 2 可能是 AV1，也可能是编码核：三个开关的
           生效值与两套链的状态都写出来 */
        GpuLog('W', "ddi: %s on device %p: node %u refused: the adapter reports %lu node(s), so only the nodes below that "
               "exist; the units are numbered in the order vdec0, AV1, encoder as they come up: vdec0 needs the video "
               "power-on chain (Parameters\\VideoEnable=%lu), AV1 its own chain (VideoAv1; Av1Enable=%lu, Av1State=%lu), "
               "the encoder its own chain (VideoEnc; EncEnable=%lu, EncState=%lu), HwSch=%lu. The same entry and node "
               "are only counted after this", Api, Dev, NodeOrdinal, Nodes, Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable,
               Dev->Vid.Unit[RKG_VID_UNIT_AV1].Enable, Dev->Vid.Unit[RKG_VID_UNIT_AV1].State,
               Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Enable, Dev->Vid.Unit[RKG_VID_UNIT_VENC0].State,
               (Dev->Eng != NULL) ? Dev->Eng->HwSch : 0ul);
    }
    return STATUS_INVALID_PARAMETER;
}


/* 视频上下文（节点 1 与节点 2）。视频单元没有命令处理器，也没有硬件队列：不建组、不占 CSG 槽，挂 Device->CtxList，
   销毁走 RkgContextDestroy（Group 为 NULL，不拆组）。顺序见
   docs/video/engine/nodes/design.md 的"建上下文的分流"：
     1 节点序没有视频节点（节点 0、超出节点数上限、以及这次没有报出的单元）→ 拒绝：每个视频单元各要自己的上电链
       完成（vdec0 要 VideoEnable，AV1 另要自己的链，编码核要 VideoEnc）
     2 私有数据不合格（长度、指针、magic、版本、单元号）→ 拒绝，写下对象、字段与取值；单元号必须等于节点表给这个
       节点序的单元号（节点 1 收 1 = VDPU381，节点 2 收 2 = VDPU981 或编码核在节点 2 时的 3）
     3 进程的影子页表：AV1 建 VSI 的，其余（vdec0 与编码节点）建第 2 版的、两份共用。只在进程的第一个该节点的视频
       上下文建立时真正建，判重由 RkgVidShadCreate / RkgVidShadCreateVsi 自己做（已建过直接返回成功），这里不判；
       PASSIVE、持 CtlLock；失败按建上下文失败回报
   视频节点的三个调度标志位在 GetNodeMetadata 里报 0，系统因此不为它们建硬件队列。 */
static NTSTATUS
RkgCreateVideoContext (_In_ PRKG_DEVICE D, _Inout_ DXGKARG_CREATECONTEXT *A)
{
    PGPU_DEVICE              Dev = D->Dev;
    const RKG_VID_NODE_TABLE *T;
    ULONG                    Nodes;
    UINT                     Unit;
    RKG_VID_CTX_PRIV         Priv;
    RKG_VID_CTX_RES          Res;
    PRKG_PROCESS             P;
    PRKG_CONTEXT             C;
    uint32_t                 Have;
    uint32_t                 Reason;
    uint32_t                 Pick;
    NTSTATUS                 St;
    LONG                     Nth;

    /* 节点序没有视频节点（节点 0、超出节点序上限、超出报出的节点数、这次没有报出的单元）一律经 RkgVidNodeRefuse 拒绝：
       单元按 vdec0、AV1、编码核的次序编号，节点 2 可能是 AV1，也可能是编码核，原因行把三个开关与两套链的状态都写出 */
    Nodes = RkgVidNodes(Dev);
    T = RkgVidNodeTableGet(Dev);
    Unit = (UINT)RkgVidNodeUnit(T, A->NodeOrdinal);
    if (A->NodeOrdinal == RKG_VID_NODE_3D || A->NodeOrdinal > RKG_VID_NODE_MAX ||
        RkgVidNodeExists(A->NodeOrdinal, Nodes) == 0u || Unit == RKG_VID_NODE_UNIT_NONE) {
        return RkgVidNodeRefuse(Dev, Nodes, A->NodeOrdinal, "create context");
    }
    /* 混合调度下节点 0 走硬件队列，视频节点在 GetNodeMetadata 里报 ContextSchedulingSupported = 0，只走软件调度。
       正常情况下系统在调用驱动前已按节点元数据拒绝带 HwQueueSupported 的建上下文；这里作入口护栏，遇到时返回
       STATUS_NOT_SUPPORTED，同一原因只在第一次写 W 行，之后只计数。 */
    if (A->Flags.HwQueueSupported) {
        Nth = InterlockedIncrement(&Dev->Vid.CtxHwQueue);
        if (Nth == 1) {
            GpuLog('W', "ddi: create context on device %p: node %u flags 0x%x ask for HW queues -> STATUS_NOT_SUPPORTED: "
                   "video node reports ContextSchedulingSupported = 0 (software-scheduled only); the same reason is only "
                   "counted after this (n=%ld)", D, A->NodeOrdinal, A->Flags.Value, Nth);
        }
        return STATUS_NOT_SUPPORTED;
    }

    /* 私有数据先拷到栈上再判：长度够才读调用者的缓冲，读不通（分页内存被换出以外的访问错误）也按参数无效拒绝 */
    RtlZeroMemory(&Priv, sizeof(Priv));
    Have = 0u;
    if (A->pPrivateDriverData != NULL && A->PrivateDriverDataSize >= (UINT)sizeof(Priv)) {
        __try {
            RtlCopyMemory(&Priv, A->pPrivateDriverData, sizeof(Priv));
            Have = 1u;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            /* 读不通调用者的缓冲（访问违例）按参数无效拒绝。原因行只写第一次，之后只计数 */
            Nth = InterlockedIncrement(&Dev->Vid.CtxUnreadable);
            if (Nth == 1) {
                GpuLog('W', "ddi: create context on device %p: node %u refused: private data %p (%u bytes) not readable "
                       "(0x%08x); the same reason is only counted after this (n=%ld)", D, A->NodeOrdinal,
                       A->pPrivateDriverData, A->PrivateDriverDataSize, GetExceptionCode(), Nth);
            }
            return STATUS_INVALID_PARAMETER;
        }
    }
    Reason = RkgVidCtxAccept(A->PrivateDriverDataSize, (Have != 0u) ? &Priv : NULL, T, A->NodeOrdinal, &Res);
    if (Reason != RKG_VID_CTX_R_OK) {
        Nth = InterlockedIncrement(&Dev->Vid.CtxRefused[Reason]);
        if (Nth == 1) {
            switch (Reason) {
            case RKG_VID_CTX_R_SIZE:
                GpuLog('W', "ddi: create context on device %p: node %u refused: private data size %u < %u "
                       "(RKG_VID_CTX_PRIV) (n=%ld)", D, A->NodeOrdinal, Res.Size, (ULONG)sizeof(Priv), Nth);
                break;
            case RKG_VID_CTX_R_NULL:
                GpuLog('W', "ddi: create context on device %p: node %u refused: no private data (RKG_VID_CTX_PRIV, "
                       "%u bytes) (n=%ld)", D, A->NodeOrdinal, (ULONG)sizeof(Priv), Nth);
                break;
            case RKG_VID_CTX_R_MAGIC:
                GpuLog('W', "ddi: create context on device %p: node %u refused: magic 0x%08x != 'VKGR' (n=%ld)", D,
                       A->NodeOrdinal, Res.Magic, Nth);
                break;
            case RKG_VID_CTX_R_VERSION:
                GpuLog('W', "ddi: create context on device %p: node %u refused: version %u != %u (n=%ld)", D,
                       A->NodeOrdinal, Res.Version, (ULONG)RKG_VID_CTX_PRIV_VERSION, Nth);
                break;
            default:
                /* 期望的单元号取节点表：同一个节点序在不同配置下可能是别的单元（编码核可用时节点 2 就是它） */
                GpuLog('W', "ddi: create context on device %p: node %u refused: unit %u != %u (%s) (n=%ld)", D,
                       A->NodeOrdinal, Res.Unit, (ULONG)Unit, RkgVidJobUnitName(Unit), Nth);
                break;
            }
        }
        return STATUS_INVALID_PARAMETER;
    }
    if (Res.Flags != RKG_VID_CTX_FLAGS_NONE) {
        /* 本批没有定义位，非 0 时受理：后续批次在这里加位，此时拒绝会使旧用户态驱动建不出上下文 */
        GpuLog('D', "ddi: create context on device %p: node %u private data flags 0x%x (no bit is defined yet, accepted)",
               D, A->NodeOrdinal, Res.Flags);
    }

    P = RkgProcessFromHandle(D->hKmdProcess);
    if (P == NULL || P->Vm == NULL) {
        /* 没有进程对象或进程没有 VM：分配影子页表没有意义，也没有别处可放。原因行只写第一次，之后只计数 */
        Nth = InterlockedIncrement(&Dev->Vid.CtxNoVm);
        if (Nth == 1) {
            GpuLog('E', "ddi: create context on device %p: node %u refused: process %p (hKmdProcess %p) has no VM (vm %p) "
                   "-> STATUS_INSUFFICIENT_RESOURCES; the same reason is only counted after this (n=%ld)", D,
                   A->NodeOrdinal, P, D->hKmdProcess, (P != NULL) ? P->Vm : NULL, Nth);
        }
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    /* 影子页表在进程的第一个该节点的视频上下文建立时建：AV1 建 VSI 的，vdec0 与编码节点建第 2 版的（两者共用每进程
       那一份：编码核也是第 2 版的 IOMMU）。入口在 vmmu.c，挂在进程的 VidShad / VidShadVsi 上，只在进程销毁时才释放
       （paging.c 的 RkgDxgkDestroyProcess，持 PagingLock）。已建过的进程由它们直接返回成功。 */
    Pick = RkgVidNodeShadowSet(T, A->NodeOrdinal);
    RkgLockAcquire(&Dev->CtlLock);
    St = (Pick == RKG_VID_SHAD_PICK_VSI) ? RkgVidShadCreateVsi(Dev, P) : RkgVidShadCreate(Dev, P);
    RkgLockRelease(&Dev->CtlLock);
    if (!NT_SUCCESS(St)) {
        /* 建立失败时 vmmu.c 直接返回失败码、自己不写日志：进程或设备对象为空时返返回 STATUS_INVALID_PARAMETER，分配失败时
           返返回 STATUS_INSUFFICIENT_RESOURCES（影子表记录、PTA 页或目录页都可能没分配到），原因行在这里写 */
        Nth = InterlockedIncrement(&Dev->Vid.ShadFail);
        if (Nth == 1) {
            if (Pick == RKG_VID_SHAD_PICK_VSI) {     /* 失败行按建的是哪一种影子表写 */
                if (St == STATUS_INVALID_PARAMETER) {
                    GpuLog('E', "ddi: create context on device %p: node %u refused: the VSI shadow page table of process %p "
                           "(pid %p) could not be created, status 0x%08x -> STATUS_INVALID_PARAMETER (the device or "
                           "process object is null); the same reason is only counted after this (n=%ld)", D,
                           A->NodeOrdinal, P, P->Pid, St, Nth);
                } else {
                    GpuLog('E', "ddi: create context on device %p: node %u refused: the VSI shadow page table of process %p "
                           "(pid %p) could not be created, status 0x%08x -> STATUS_INSUFFICIENT_RESOURCES (allocation of "
                           "the shadow table record, the PTA page or the directory page failed); the same reason is only "
                           "counted after this (n=%ld)", D, A->NodeOrdinal, P, P->Pid, St, Nth);
                }
            } else {
                GpuLog('E', "ddi: create context on device %p: node %u refused: the shadow page table of process %p (pid %p) "
                       "could not be created, status 0x%08x -> STATUS_INSUFFICIENT_RESOURCES (directory page allocation "
                       "failed); the same reason is only counted after this (n=%ld)", D, A->NodeOrdinal, P, P->Pid, St, Nth);
            }
        }
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    C = RkgContextNew(D, A, RKG_CTX_KIND_VIDEO);       /* 视频单元没有命令处理器：不建组；没有硬件队列 */
    if (C == NULL) {
        return STATUS_NO_MEMORY;
    }
    RkgVidJobInit(Dev);                               /* 作业队列与它的锁（只第一次生效；PASSIVE，CAS 保证一个赢家） */
    /* 编码、解码与 IEP2 上下文的结果环（Escape 0xE0A / 0xE0B / 0xE0C 按用户序号查询）：随上下文分配，
       RkgContextDestroy 释放。分配失败时拒绝创建该上下文，否则用户态无法按用户序号读取作业结果。结果环按本节点的
       单元号选类别（编码、解码、IEP2 三类各一种项），在 RkgContextPublish 之前挂载。 */
    if (RkgVidEngHasResultRing(RkgVidJobEngineOfNode(T, A->NodeOrdinal))) {
        NTSTATUS RingSt = RkgVidEncResAttach(Dev, C, RkgVidResKindOfUnit((uint32_t)Unit));

        if (!NT_SUCCESS(RingSt)) {
            GpuLog('E', "ddi: create context on device %p: node %u refused: the video result ring (%u items, %u bytes) "
                   "could not be allocated -> 0x%08x", D, A->NodeOrdinal, (ULONG)RKGPU_VENC_RESULT_RING,
                   (ULONG)sizeof(RKG_VID_ENC_RES_RING), RingSt);
            C->Magic = 0;
            ExFreePoolWithTag(C, RKG_POOL_TAG);
            return RingSt;
        }
    }
    /* 副本：AV1 记 VSI 的影子，vdec0 与编码节点记第 2 版的那份；释放只在 RkgDxgkDestroyProcess 里做 */
    C->VidShadow = (Pick == RKG_VID_SHAD_PICK_VSI) ? P->VidShadVsi : P->VidShad;
    /* DmaBufferPrivateDataSize 按本节点的单元取提交私有数据上限（RkgVidCtxPrivDataSize）：解码节点为 3096 =
       3088 + 8（兼容 3088 字节的旧调用方，并容纳可选 8 字节用户序号），编码节点为 16408 = 16400 + 8。系统按该值限制每次
       提交的私有数据长度，报小会导致写表或用户序号被截断。 */
    RkgContextPublish(C, A, RKG_USRCTX_DMA_BUFFER_SIZE, RkgVidCtxPrivDataSize(T, A->NodeOrdinal), 0, FALSE);
    InterlockedIncrement(&Dev->Vid.VidCtxCount);
    GpuLog('I', "ddi: create video context %p on device %p: node %u, rt %p, flags 0x%x, affinity 0x%x, process %p "
           "(pid %p) shadow %p; ContextInfo dma %u segset 0x%x privdata %u (%u video context(s) open)", C, D,
           A->NodeOrdinal, C->hRtContext, C->CreateFlags, C->EngineAffinity, P, P->Pid, C->VidShadow,
           A->ContextInfo.DmaBufferSize, A->ContextInfo.DmaBufferSegmentSet, A->ContextInfo.DmaBufferPrivateDataSize,
           (ULONG)Dev->Vid.VidCtxCount);
    /* 按需上电：打开这个节点的视频设备就是"用到它"的第一个事件之一（另一个是第一笔提交）。启动设备时一个单元都没上电，
       这里按节点排一次上电，工作项在 PASSIVE 持 CtlLock 调用单元的链；上电失败只影响这个节点（作业按失败上报、其余单元
       与别的节点仍然），原因与读数在单元的上电结论行里。不持 CtlLock、任何 IRQL 都行：WantOn 只在本模块的自旋锁下
       记一次请求并排工作项 */
    (VOID)RkgVidRtpmWantOnOpen(Dev, A->NodeOrdinal);
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_CREATECONTEXT（PASSIVE）。先判 Flags.SystemContext，跳过私有数据校验，只建簿记。
   普通上下文走 RkgCreateUserContext。系统上下文不建组、不占 CSG 槽 */
NTSTATUS APIENTRY RkgDxgkCreateContext(IN_CONST_HANDLE hDevice, INOUT_PDXGKARG_CREATECONTEXT pCreateContext)
{
    PRKG_DEVICE  D = RkgDeviceFromHandle(hDevice);
    PRKG_CONTEXT C;
    PGPU_DEVICE  Dev;

    if (D == NULL || pCreateContext == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Dev = D->Dev;
    RkgDiagCountDdi(Dev, RKG_DDI_CREATECONTEXT);
    /* 受保护系统上下文（改写视频保护区用的上下文）不接。本驱动不要求保护区分页上下文
       （qai.c 的 VPRPagingContextRequired = 0），系统不应送来这个标志；送来时写对象（设备）、字段（Flags）
       与取值，同一原因只记第一次，之后只计数（与下面 TestContext 的记法相同）。 */
    if (pCreateContext->Flags.SystemProtectedContext) {
        static LONG SystemProtectedSeen;

        if (InterlockedIncrement(&SystemProtectedSeen) == 1) {
            GpuLog('W', "ddi: create context on device %p: flags 0x%x ask for a system protected context -> "
                   "STATUS_NOT_SUPPORTED: no video protected region (VPRPagingContextRequired = 0)",
                   D, pCreateContext->Flags.Value);
        }
        return STATUS_NOT_SUPPORTED;
    }
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_2)
    /* 内核建上下文标志 DXGK_CREATECONTEXTFLAGS.TestContext（0x20）表示内核态测试上下文（KERNEL_MODE_TESTING），
       本驱动没有声明这个特性。d3dkmddi.h 只在接口 3.2 起定义这个位，低于 3.2 时同一位是 Reserved，
       因此条件与头文件相同。用户态的 D3DDDI_CREATECONTEXTFLAGS.TestContext（0x40，d3dukmdt.h）由系统放进
       本结构的 0x20 位交给驱动（开发板实测：内核日志里建上下文的标志为 0x24）。接口低于 3.2 时该位属 Reserved，
       驱动不检查，按普通上下文建成；3.2 起遇到时拒绝，第一次写清对象（设备、实时上下文）、字段
       （Flags.TestContext）与取值。 */
    if (pCreateContext->Flags.TestContext) {
        static LONG TestContextSeen;

        if (InterlockedIncrement(&TestContextSeen) == 1) {
            GpuLog('W', "ddi: CreateContext refused: device %p rt context %p Flags 0x%x has TestContext=1: the kernel-mode "
                   "testing feature KERNEL_MODE_TESTING is not declared", D, pCreateContext->hContext,
                   pCreateContext->Flags.Value);
        }
        return STATUS_NOT_SUPPORTED;
    }
#endif
    if (pCreateContext->NodeOrdinal != 0) {
        /* 节点 1 起都是视频节点（视频单元没有命令处理器，走另一条建法）；这次没有报出的节点序由
           RkgCreateVideoContext 按节点表拒绝。系统上下文只认节点 0（原因行只写第一次，之后只计数） */
        if (pCreateContext->Flags.SystemContext) {
            LONG Nth = InterlockedIncrement(&Dev->Vid.CtxSysNode);

            if (Nth == 1) {
                GpuLog('W', "ddi: create context on device %p: node %u with SystemContext refused: a system context "
                       "exists only on node 0 (flags 0x%x) -> STATUS_INVALID_PARAMETER; the same reason is only counted "
                       "after this (n=%ld)", D, pCreateContext->NodeOrdinal, pCreateContext->Flags.Value, Nth);
            }
            return STATUS_INVALID_PARAMETER;         /* 系统上下文只认节点 0 */
        }
        return RkgCreateVideoContext(D, pCreateContext);
    }
    if (!pCreateContext->Flags.SystemContext) {
        /* 无私有数据的 GDI 上下文 → 空上下文；SystemContext 有无私有数据都走下面的系统上下文分支 */
        if (pCreateContext->Flags.GdiContext && (pCreateContext->pPrivateDriverData == NULL || pCreateContext->PrivateDriverDataSize == 0)) {
            return RkgCreateNullContext(D, pCreateContext);
        }
        return RkgCreateUserContext(D, pCreateContext);
    }
    C = RkgContextNew(D, pCreateContext, RKG_CTX_KIND_SYSTEM);
    if (C == NULL) {
        return STATUS_NO_MEMORY;
    }
    /* 分页进程的系统上下文带 HwQueueSupported 建出。硬件调度生效时记下它可以挂硬件队列；没有组的上下文只能执行
       CPU 分页表（CreateHwQueue 走系统上下文那条路）。不生效时只建簿记。 */
    C->HwQueueSupported = (BOOLEAN)(pCreateContext->Flags.HwQueueSupported &&
        RkgHwqAcceptHwQueueSupported(RkgEng(Dev)->HwSchActive,
                                     (RkgEng(Dev)->HwSch == RKG_HWSCH_ON) ? 1u : 0u) == RKG_HWQ_ACCEPT_YES);
    /* DmaBufferPrivateDataSize 按分页记录的大小定（64 KiB，与 qai.c 的 QUERYSEGMENT4.PagingBufferPrivateDataSize 同值） */
    RkgContextPublish(C, pCreateContext, RKG_SYSCTX_DMA_BUFFER_SIZE, RKG_PAGING_PRIVATE_DATA_SIZE, 0, FALSE);
    GpuLog('I', "ddi: create system context %p on device %p (rt %p, flags 0x%x, affinity 0x%x); ContextInfo dma %u segset 0x%x "
           "priv %u", C, D, C->hRtContext, C->CreateFlags, C->EngineAffinity, pCreateContext->ContextInfo.DmaBufferSize,
           pCreateContext->ContextInfo.DmaBufferSegmentSet, pCreateContext->ContextInfo.DmaBufferPrivateDataSize);
    if (C->HwQueueSupported) {
        GpuLog('I', "ddi: system context %p: HwQueueSupported accepted (HwSch %lu, os allows %lu): it can host a hardware queue "
               "whose submissions run the paging command table on the CPU", C, RkgEng(Dev)->HwSch, RkgEng(Dev)->HwSchOsAllows);
    }
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_DESTROYCONTEXT（单参 hContext）。四种上下文都经 RkgContextDestroy 销毁。 */
NTSTATUS APIENTRY RkgDxgkDestroyContext(IN_CONST_HANDLE hContext)
{
    PRKG_CONTEXT C = RkgContextFromHandle(hContext);

    if (C == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(C->Dev, RKG_DDI_DESTROYCONTEXT);
    RkgContextDestroy(C, "(DestroyContext)");
    return STATUS_SUCCESS;
}

// =====================================================================================================================
// 3. 完成上报（唯一的上报路径：SynchronizeExecution → NotifyInterrupt → QueueDpc；DPC 里的 NotifyDpc 在 hw.c）
// =====================================================================================================================

typedef struct _RKG_NOTIFY_CTX {
  PGPU_DEVICE                      Dev;
  DXGKARGCB_NOTIFY_INTERRUPT_DATA  Data;
  ULONG64                          Value;   // 复位窗口门控用的值（见 hwq_calc.h 的 RkgNotifyInterruptValue）
  RKG_HWQ_WIN_NOTE                 Note;    // 门控的结论（同步例程里填，放锁之后写日志）
} RKG_NOTIFY_CTX;

// 同步例程（DIRQL，与 ISR 互斥）。DxgkCbNotifyInterrupt 只能在 ISR 或这里调，之后必须调 DxgkCbQueueDpc
// （d3dkmddi.h 的 DXGKCB_NOTIFY_INTERRUPT、dispmprt.h 的 DXGKCB_QUEUE_DPC）。
// 先过引擎复位窗口的门控（hwq.c 的 RkgHwqWinGateSync）：窗口表也只在同步例程里改，判定与上报在同一次持中断锁里做完，
// 不会与 ResetHwEngine / ResumeHwEngine 的开关窗口交错。门控截下的上报不调 NotifyInterrupt、不排 DPC。
static BOOLEAN
RkgNotifyInterruptSync (_In_ PVOID Ctx)
{
  RKG_NOTIFY_CTX *C = (RKG_NOTIFY_CTX *)Ctx;

  if (RkgHwqWinGateSync(&C->Data, C->Value, &C->Note) != RKG_HWQ_WIN_REPORT) {
    return TRUE;
  }
  C->Dev->Iface.DxgkCbNotifyInterrupt(C->Dev->DxgkDeviceHandle, &C->Data);
  InterlockedIncrement(&C->Dev->Diag.NotifyInterrupt);
  (VOID)C->Dev->Iface.DxgkCbQueueDpc(C->Dev->DxgkDeviceHandle);
  return TRUE;
}

// 经同步例程报一次中断事件；没送出去（同步回调失败）返返回 FALSE 并记 'E'（≤ DISPATCH）。不是 static：wddmif.h 声明，
// submit.c 的退役表、抢占与页错误上报也调用
BOOLEAN
RkgNotifyInterrupt (_In_ PGPU_DEVICE Dev, _In_ const DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data)
{
  return RkgNotifyInterruptValue(Dev, Data, 0ull);
}

// 带值版本（hwq_calc.h）：Value 只交给复位窗口的门控。被门控截下时返返回 FALSE，原因由 hwq.c 的 RkgHwqWinGateLog 写（同一原因
// 只写第一次），调用方按"没送出"处理：每节点上报器不写回最后上报值，补报时按压住过的最大值再走一遍单调判定。
BOOLEAN
RkgNotifyInterruptValue (_In_ PGPU_DEVICE Dev, _In_ const DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data, _In_ ULONG64 Value)
{
  RKG_NOTIFY_CTX C;

  if (Dev->Iface.DxgkCbNotifyInterrupt == NULL || Dev->Iface.DxgkCbQueueDpc == NULL) {
    GpuLog('E', "ddi: notify interrupt type %d before StartDevice: dropped", (int)Data->InterruptType);
    return FALSE;
  }
  RtlZeroMemory(&C, sizeof(C));
  C.Dev = Dev;
  C.Data = *Data;
  C.Value = Value;
  if (!RkgDxgkSynchronize(Dev, RkgNotifyInterruptSync, &C)) {
    GpuLog('E', "ddi: DxgkCbSynchronizeExecution failed: interrupt type %d not reported", (int)Data->InterruptType);
    return FALSE;
  }
  if (C.Note.Action != RKG_HWQ_WIN_REPORT) {
    RkgHwqWinGateLog(&C.Note);
    return FALSE;
  }
  return TRUE;
}

// ---- 每节点的中断上报器 ---------------------------------------------------------------------------------------------
// 三种节点完成通知（DMA_COMPLETED、DMA_PREEMPTED、DMA_PAGE_FAULTED）只经下面三个入口送出。载荷的字段属于同一个节点
// [SDK: shared/d3dkmddi.h 的 DXGKARGCB_NOTIFY_INTERRUPT_DATA]：栅栏号、节点序与"最后完成的栅栏号"都按入参的节点取，不跨节点混用。
// 每个节点一把最低层自旋锁（GPU_DEVICE.ReportLock[节点序]），锁内依次读该节点的最后上报值、判单调、经同步例程上报、
// 写回，四步不被同一节点的另一条上报插入。不加锁时两条路径会各自读到同一个旧值、都判为超前，后报的那一条编号可能
// 更小，系统判 0x119 子类型 1。持锁时只调 RkgNotifyInterrupt（同步例程在 DIRQL 调 DxgkCbNotifyInterrupt 与
// DxgkCbQueueDpc），不拿别的锁；锁序见 wddmif.h。≤ DISPATCH。
// 最后上报值的存放处：节点 0 是 Dev->LastCompletedFenceId（TDR、单引擎复位与诊断都读它），节点 1～3 是节点表给该节点的视频引擎的
// GPU_VIDEO.Eng[引擎号].VidLastFence。节点 0 的值另有一处写：单引擎复位（submit.c 的 RkgRetireEngineReset）在 RetireLock
// 下把它置为 LastAbortedFenceId；节点 0 的三种上报都在 RetireLock 下调用，不会与这次写交错。
// 三个上限都跟随主引擎数（video_calc.h 的 RKG_VID_ENGINE_MASTER_COUNT）：有中断上报器的节点数（rk3588gpu.h）、
// 可抢占的视频节点上限（wddmif.h 不能包含 video_calc.h，保留字面量）与节点序上限。第二引擎（vdec1 与编码核 1）
// 不产生自己的节点，加它们的描述不改这些上限。它们是上限，报给系统的节点数仍是节点表的 Count。节点数不能超过
// 系统的节点上限 DXGK_MAX_ASYMETRICAL_PROCESSING_NODES（64）[SDK: shared/d3dkmddi.h]，节点表按引擎号的上界
// 定长，同样在内
C_ASSERT(RKG_REPORT_NODES == 1u + RKG_VID_ENGINE_MASTER_COUNT);
C_ASSERT(RKG_PREEMPT_VIDEO_NODE_MAX == RKG_VID_ENGINE_MASTER_COUNT);
C_ASSERT(RKG_PREEMPT_VIDEO_NODE_MAX == RKG_VID_NODE_MAX);
C_ASSERT(RKG_REPORT_NODES == RKG_VID_NODE_COUNT_MAX);
C_ASSERT(1u + RKG_VID_ENGINE_SLOTS <= DXGK_MAX_ASYMETRICAL_PROCESSING_NODES);

static volatile LONG *
RkgReportLastOf (_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal)
{
  UINT EngIx;

  if (NodeOrdinal == 0u) {
    return &Dev->LastCompletedFenceId;
  }
  EngIx = (UINT)RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), NodeOrdinal);   // 节点序 → 引擎号按节点表
  return (EngIx < (UINT)RKG_VID_ENGINE_COUNT) ? &Dev->Vid.Eng[EngIx].VidLastFence : NULL;
}

// 节点序没有上报器（不是 0，也不是节点表里的视频节点）：调用点漏判，载荷不送出。原因行只写第一次，之后计数
static volatile LONG RkgReportBadNode;

static VOID
RkgReportBadNodeLog (_In_z_ PCSTR What, _In_ UINT NodeOrdinal, _In_ UINT FenceId)
{
  if (InterlockedIncrement(&RkgReportBadNode) == 1) {
    GpuLog('W', "ddi: %s fence %u not reported: field NodeOrdinal %u has no reporter (nodes 0..%u); later occurrences "
           "of this reason are only counted", What, FenceId, NodeOrdinal, (UINT)RKG_REPORT_NODES - 1u);
  }
}

BOOLEAN
RkgReportCompleted (_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal, _In_ UINT FenceId)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;
  volatile LONG                  *Last = RkgReportLastOf(Dev, NodeOrdinal);
  LONG                            Was;
  uint32_t                        LastReported = 0;
  BOOLEAN                         Sent = FALSE;
  KIRQL                           Irql;

  if (Last == NULL) {
    RkgReportBadNodeLog("DMA_COMPLETED", NodeOrdinal, FenceId);
    return FALSE;
  }
  KeAcquireSpinLock(&Dev->ReportLock[NodeOrdinal], &Irql);
  Was = *Last;
  if (RkgFenceReportCompleted((uint32_t)FenceId, (uint32_t)Was, &LastReported) == RKG_FENCE_REPORT_SKIP) {
    KeReleaseSpinLock(&Dev->ReportLock[NodeOrdinal], Irql);
    GpuLog('W', "ddi: node %u DMA_COMPLETED fence %u is not after the last reported %ld: not reported", NodeOrdinal,
           FenceId, Was);
    return FALSE;
  }
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_DMA_COMPLETED;
  D.DmaCompleted.SubmissionFenceId = FenceId;
  D.DmaCompleted.NodeOrdinal = NodeOrdinal;
  D.DmaCompleted.EngineOrdinal = 0;
  if (RkgNotifyInterrupt(Dev, &D)) {
    InterlockedExchange(Last, (LONG)LastReported);
    Sent = TRUE;
    if (NodeOrdinal == 0u) {
      InterlockedExchange64(&Dev->Node0ProgressAt, (LONG64)GpuNow100ns());   // 抢占的回报期限按它算（render.h）
    }
  }
  KeReleaseSpinLock(&Dev->ReportLock[NodeOrdinal], Irql);
  return Sent;
}

BOOLEAN
RkgReportPreempted (_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal, _In_ UINT PreemptionFenceId,
                    _Out_opt_ PUINT LastCompleted)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;
  volatile LONG                  *Last = RkgReportLastOf(Dev, NodeOrdinal);
  BOOLEAN                         Sent;
  KIRQL                           Irql;

  if (LastCompleted != NULL) {
    *LastCompleted = 0;
  }
  if (Last == NULL) {
    RkgReportBadNodeLog("DMA_PREEMPTED", NodeOrdinal, PreemptionFenceId);
    return FALSE;
  }
  KeAcquireSpinLock(&Dev->ReportLock[NodeOrdinal], &Irql);
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_DMA_PREEMPTED;
  D.DmaPreempted.PreemptionFenceId = PreemptionFenceId;
  // 抢占前最后完成的提交 [SDK: shared/d3dkmddi.h 的 DXGKARGCB_NOTIFY_INTERRUPT_DATA.DmaPreempted] = 该节点已报出的最后完成值
  D.DmaPreempted.LastCompletedFenceId = (UINT)*Last;
  D.DmaPreempted.NodeOrdinal = NodeOrdinal;
  D.DmaPreempted.EngineOrdinal = 0;
  Sent = RkgNotifyInterrupt(Dev, &D);
  if (Sent && NodeOrdinal == 0u) {
    InterlockedExchange64(&Dev->Node0ProgressAt, (LONG64)GpuNow100ns());     // 抢占完成也算进展（render.h）
  }
  KeReleaseSpinLock(&Dev->ReportLock[NodeOrdinal], Irql);
  if (LastCompleted != NULL) {
    *LastCompleted = D.DmaPreempted.LastCompletedFenceId;
  }
  return Sent;
}

BOOLEAN
RkgReportPageFaulted (_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal, _In_ const RKG_PF_REPORT *P, _Out_opt_ PUINT Reported,
                      _Out_opt_ PBOOLEAN Raised)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;
  volatile LONG                  *Last = RkgReportLastOf(Dev, NodeOrdinal);
  LONG                            Was;
  uint32_t                        Report = 0;
  uint32_t                        LastReported = 0;
  uint32_t                        Kind;
  BOOLEAN                         Sent;
  KIRQL                           Irql;

  if (Reported != NULL) {
    *Reported = 0;
  }
  if (Raised != NULL) {
    *Raised = FALSE;
  }
  if (Last == NULL) {
    RkgReportBadNodeLog("DMA_PAGE_FAULTED", NodeOrdinal, P->FenceId);
    return FALSE;
  }
  KeAcquireSpinLock(&Dev->ReportLock[NodeOrdinal], &Irql);
  Was = *Last;
  Kind = RkgFenceReportFaulted((uint32_t)P->FenceId, (uint32_t)Was, &Report, &LastReported);
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_DMA_PAGE_FAULTED;
  D.DmaPageFaulted.FaultedFenceId = (UINT)Report;
  D.DmaPageFaulted.FaultedPrimitiveAPISequenceNumber = ~0ull;   // DXGK_PRIMITIVE_API_SEQUENCE_NUMBER_UNKNOWN（d3dkmdt.h）
  D.DmaPageFaulted.FaultedPipelineStage = DXGK_RENDER_PIPELINE_STAGE_UNKNOWN;
  D.DmaPageFaulted.FaultedBindTableEntry = ~0u;                 // DXGK_BIND_TABLE_ENTRY_UNKNOWN（d3dkmdt.h）
  D.DmaPageFaulted.PageFaultFlags = P->Flags;
  D.DmaPageFaulted.FaultedVirtualAddress = P->Va;
  D.DmaPageFaulted.NodeOrdinal = NodeOrdinal;
  D.DmaPageFaulted.EngineOrdinal = 0;
  D.DmaPageFaulted.PageTableLevel = P->PageTableLevel;
  D.DmaPageFaulted.FaultErrorCode = P->ErrorCode;
  D.DmaPageFaulted.FaultedProcessHandle = P->Process;
  Sent = RkgNotifyInterrupt(Dev, &D);
  if (Sent) {
    InterlockedExchange(Last, (LONG)LastReported);
  }
  KeReleaseSpinLock(&Dev->ReportLock[NodeOrdinal], Irql);
  if (Kind == RKG_FENCE_REPORT_RAISED && InterlockedIncrement(&Dev->ReportFaultRaised[NodeOrdinal]) == 1) {
    GpuLog('W', "ddi: node %u page fault fence %u is below the last reported %ld: reported %u instead (the system takes "
           "the faulted fence as the node's completed fence, a lower number is an invalid fence ID: 0x119 subtype 1); "
           "later occurrences of this reason are only counted", NodeOrdinal, P->FenceId, Was, (UINT)Report);
  }
  if (Reported != NULL) {
    *Reported = (UINT)Report;
  }
  if (Raised != NULL) {
    *Raised = (Kind == RKG_FENCE_REPORT_RAISED) ? TRUE : FALSE;
  }
  return Sent;
}

// 节点 0 的 DMA_COMPLETED："连续完成的最大 fence"由 submit.c 的退役表算好再交来，调用者持 Eng->RetireLock。
VOID
RkgReportDmaCompleted (_In_ PGPU_DEVICE Dev, _In_ UINT FenceId)
{
  (VOID)RkgReportCompleted(Dev, 0u, FenceId);
}

// =====================================================================================================================
// 4. 提交与抢占（SubmitCommandVirtual 按上下文类型分派：分页包在提交线程同步执行，普通提交交 submit.c 的调度，
//    空上下文按序报完成；PreemptCommand 转 submit.c）
// =====================================================================================================================

// 系统上下文空包（ContextSwitch / DmaBufferSize = 0）按空操作完成的次数：计数并入 Dev->Diag.NullSubmits（rk3588gpu.h），
// 不进 0xE01，随每条 'I' 日志与 RkgDiagLogCounters 打出

// 普通上下文的提交。D3D 用户态驱动的 RKG_SUB_PRIV 在 pDmaBufferPrivateData **开头**、长度 = DmaBufferUmdPrivateDataSize
// （dxgkrnl 按 ContextInfo.DmaBufferPrivateDataSize 分好缓冲、把用户态驱动的私有数据拷进来）。拷到栈上核（不留指针）：Magic/Version/Flags、
// QueueCount 1..8 且私有数据装得下、每个子队列项（QueueIndex < 组的队列数、LatestFlush bit24..30 = 0、StreamAddr 64 B 对齐与
// StreamSize 8 B 倍数且同为 0 或同非 0、命令流整个落在 48 位 GPU 地址空间里、空流要 F_EMPTY_SYNC）。对不上 → 'W' + STATUS_INVALID_PARAMETER。
// 合格 → submit.c RkgWddmSubmit（建作业与退役表项、HwGate 共享 → SchedLock、入队 / 就地推入、唤醒）。
// FenceGpuVa/FenceValue 忽略（监控栅栏由 GPU 内核驱动写，不由队列写），非 0 记 'W'。上下文上的空包（ContextSwitch / 无 DMA 又无
// 私有数据）按空操作按序完成；带 Present 类标志且无 DMA 或无用户态驱动私有数据的包（dxgkrnl 在 Flip 类 Present 返回成功后提交的）同样按空包完成。
// 分包由 dispout_calc.c 的纯函数 RkgDispCalcSubmitClass 判（四类：空包、用户态普通提交、内核写的呈现记录、分类即拒绝），
// 本函数只按分类结果走。呈现记录是 DxgkDdiPresent 的 GPU 拷贝路线写的 RKG_SUB_PRIV：带 RKG_SUB_F_PRESENT_BLT、
// 用户态段为 0、头就在私有数据缓冲开头；它照同一套校验（长度取内核段）后交 RkgWddmSubmit。
// 计数进停设备的 "present blt submit counts" 行（RKG_DISP.PBltSubmits / PBltNullPkts / PBltBadPkts / PBltPktRejects）。
static NTSTATUS
RkgSubmitUser (_In_ PGPU_DEVICE Dev, _In_ PRKG_CONTEXT C, _In_ const DXGKARG_SUBMITCOMMANDVIRTUAL *A)
{
  PRKG_ENGINE  Eng = RkgEng(Dev);
  RKG_GROUP   *G = C->Group;
  const UCHAR *Pd = (const UCHAR *)A->pDmaBufferPrivateData;
  ULONG        Umd = A->DmaBufferUmdPrivateDataSize;
  ULONG        Kmd = A->DmaBufferPrivateDataSize;
  ULONG64      Head = 0;
  RKG_DISP_SUB_PACKET Pkt;
  RKG_SUB_PRIV S;
  LONG         Nth = InterlockedIncrement(&C->Submits);
  ULONG        Need;
  ULONG        SubLen;
  ULONG        Allowed;
  ULONG        i;
  NTSTATUS     St;
  uint32_t     Class;
  uint32_t     Reason = RKG_DISP_SUB_R_OK;
  PCSTR        Why = NULL;
  BOOLEAN      Pres = (BOOLEAN)(A->Flags.Present || A->Flags.RedirectedPresent || A->Flags.Flip || A->Flags.FlipWithNoWait);

  if (Pd != NULL && Umd >= sizeof(ULONG64) && Kmd >= sizeof(ULONG64)) {
    RtlCopyMemory(&Head, Pd, sizeof(Head));
  }
  GpuLog(Nth <= 32 ? 'I' : 'D', "ddi: submit fence %u context %p (group %u, #%ld) flags 0x%x dma va %llx size %u; private %p kmd %u umd %u "
         "head %016llx; pid %p", A->SubmissionFenceId, C, (G != NULL) ? G->Handle : 0, Nth, A->Flags.Value, A->DmaBufferVirtualAddress,
         A->DmaBufferSize, Pd, Kmd, Umd, Head, PsGetCurrentProcessId());
  // 把纯函数要用的原值摆好。头的三个字段只在整块放得下固定头时才读，免得越界读私有数据缓冲。
  RtlZeroMemory(&Pkt, sizeof(Pkt));
  Pkt.ContextSwitch = (ULONG)A->Flags.ContextSwitch;
  Pkt.PresentLike   = (ULONG)(Pres ? 1 : 0);
  Pkt.DmaSize       = A->DmaBufferSize;
  Pkt.KmdSize       = Kmd;
  Pkt.UmdSize       = Umd;
  if (Pd != NULL && Kmd >= (ULONG)FIELD_OFFSET(RKG_SUB_PRIV, Queues)) {
    const RKG_SUB_PRIV *H = (const RKG_SUB_PRIV *)Pd;

    Pkt.PrivMagic   = H->Magic;
    Pkt.PrivVersion = H->Version;
    Pkt.PrivFlags   = H->Flags;
  }
  Class = RkgDispCalcSubmitClass(&Pkt, &Reason);
  if (Pres) {
    LONG PNth;                                       // Flip 类 Present 返回成功后每帧一条，限频（前 16 + 每 256）

    if (RkgObs(RKG_OBS_PRESENT_FLAGS, &PNth)) {
      GpuLog('W', "ddi: submit #%ld fence %u context %p: present/flip flags 0x%x on a render-only adapter (handled as %s)",
             PNth, A->SubmissionFenceId, C, A->Flags.Value, RkgDispCalcSubmitClassName(Class));
    }
  }

  // 带 Present 类标志、又没有可执行的呈现记录（或没有 DMA）的包只能来自 dxgkrnl 的 Present 路——本 GPU 内核驱动的
  // DxgkDdiPresent 只在 GPU 拷贝路线写 DMA 与私有数据（那时头是 RKG_SUB_PRIV 且带新标志），其余情况一字节都不写
  // （RkgDxgkPresentStub）。dxgkrnl 对 0 字节 Present DMA 只记 triage、仍然提交（反汇编 DXGCONTEXT::SubmitPresentWithDmaBuffer）。
  // 这类包没进私有数据校验，一律按空包按序完成；落进 RKG_SUB_PRIV 校验会返返回 INVALID_PARAMETER、fence 不退役 → TDR。
  // D3D 用户态驱动自己的提交不带这些标志。
  if (Class == RKG_DISP_SUB_NULL) {
    if (Pres && Dev->Disp != NULL) {
      InterlockedIncrement(&Dev->Disp->PBltNullPkts);
      // Present 包带了 DMA 却没有可认的记录：写了 DMA 却没认出记录，要么头不是 RKG_SUB_PRIV，要么没有新标志。
      // 这类包不进环（按空包完成），前 4 次逐条写原因，之后每 256 次一条，计数一直在。
      if (A->DmaBufferSize != 0 && Umd == 0) {
        LONG Bad = InterlockedIncrement(&Dev->Disp->PBltBadPkts);

        if (Bad <= 4 || (Bad % 256) == 0) {
          GpuLog('W', "ddi: submit fence %u context %p: present package has dma %u but no present blt record "
                 "(magic %08x version %u flags %x kmd %u umd %u): completed as a null package",
                 A->SubmissionFenceId, C, A->DmaBufferSize, Pkt.PrivMagic, Pkt.PrivVersion, Pkt.PrivFlags, Kmd, Umd);
        }
      }
    }
    // 空包：没有要执行的东西，按序完成（与分页包同一条退役表）。旧组在可恢复冷路径里丢了上下文时，
    // 这一项改报冷丢失故障——不执行、仍按序登记，提交照旧返回成功。
    RkgLockAcquire(&Dev->PagingLock);
    if (G != NULL && G->ColdLost) {
      RkgRetireColdLostNow(Dev, A->SubmissionFenceId, G, "null(user)");
    } else {
      RkgRetireCompleteNow(Dev, A->SubmissionFenceId, "null(user)");
    }
    RkgLockRelease(&Dev->PagingLock);
    InterlockedIncrement(&Eng->WStat.NullUser);
    GpuLog(Nth <= 32 ? 'I' : 'D', "ddi: submit fence %u context %p: null submission (context switch %u, dma %u, umd %u): %s",
           A->SubmissionFenceId, C, (ULONG)A->Flags.ContextSwitch, A->DmaBufferSize, Umd,
           (G != NULL && G->ColdLost) ? "context lost in the cold power cycle, reported as a fault"
                                      : "no-op, retired in order");   /* 级别按前 32 次 I、之后 D（Flip 空包每帧一条） */
    return STATUS_SUCCESS;
  }
  if (Class == RKG_DISP_SUB_REJECT) {
    // 记录自身的标志或版本自相矛盾：拒绝并写原因（对象是这次提交，字段是头里的三个值与两个长度）。
    // 每次帧都会被拒时按前 4 次逐条、之后每 256 次一条，计数一直在。
    LONG Rej = 0;

    if (Dev->Disp != NULL) {
      Rej = InterlockedIncrement(&Dev->Disp->PBltPktRejects);
    }
    InterlockedIncrement(&Eng->WStat.SubmitRejected);
    if (Dev->Disp == NULL || Rej <= 4 || (Rej % 256) == 0) {
      GpuLog('W', "ddi: submit fence %u context %p: present blt record refused: %s (magic %08x version %u flags %x; "
             "dma %u kmd %u umd %u) -> STATUS_INVALID_PARAMETER", A->SubmissionFenceId, C, RkgDispCalcSubmitReasonName(Reason),
             Pkt.PrivMagic, Pkt.PrivVersion, Pkt.PrivFlags, A->DmaBufferSize, Kmd, Umd);
    }
    return STATUS_INVALID_PARAMETER;
  }
  // 呈现记录在内核段（Present 时由内核写在缓冲开头），其余提交的 RKG_SUB_PRIV 在用户态段。
  if (Class == RKG_DISP_SUB_PBLT) {
    SubLen  = Kmd;
    Allowed = RKG_SUB_F_EMPTY_SYNC | RKG_SUB_F_PRESENT_BLT;   // 记录带 bit1；空流同步位由下面按项核
  } else {
    SubLen  = Umd;
    Allowed = RKG_SUB_F_EMPTY_SYNC;
  }
  RtlZeroMemory(&S, sizeof(S));
  if (G == NULL) {
    Why = "context has no group";
  } else if (Pd == NULL || SubLen < (ULONG)FIELD_OFFSET(RKG_SUB_PRIV, Queues) || SubLen > Kmd) {
    Why = "private data missing / shorter than the RKG_SUB_PRIV header / UMD size above the buffer size";
  } else {
    RtlCopyMemory(&S, Pd, min(SubLen, (ULONG)sizeof(S)));
    Need = (ULONG)FIELD_OFFSET(RKG_SUB_PRIV, Queues) + S.QueueCount * (ULONG)sizeof(RKG_SUB_QUEUE);
    if (S.Magic != RKG_SUB_PRIV_MAGIC || S.Version != RKG_SUB_PRIV_VERSION || (S.Flags & ~Allowed) != 0) {
      Why = "bad magic / version / flags";
    } else if (S.QueueCount == 0 || S.QueueCount > RKG_MAX_CS_PER_CSG || SubLen < Need) {
      Why = "QueueCount out of range or UMD private data too short for it";
    } else {
      for (i = 0; i < S.QueueCount && Why == NULL; i++) {
        const RKG_SUB_QUEUE *Q = &S.Queues[i];

        if (Q->QueueIndex >= G->QueueCount) {
          Why = "QueueIndex >= the context's QueueCount";
        } else if (Q->LatestFlush & 0x7F000000u) {
          Why = "LatestFlush bits 24..30 set";
        } else if ((Q->StreamSize == 0) != (Q->StreamAddr == 0)) {
          Why = "StreamAddr / StreamSize: one is 0, the other is not";
        } else if ((Q->StreamAddr & 63) || (Q->StreamSize & 7)) {
          Why = "StreamAddr not 64-byte aligned or StreamSize not a multiple of 8";
        } else if (!JsStreamRangeOk(Q->StreamAddr, Q->StreamSize)) {
          Why = "StreamAddr / StreamSize: the stream does not fit in the 48-bit GPU address space";
        } else if (Q->StreamSize == 0 && (S.Flags & RKG_SUB_F_EMPTY_SYNC) == 0) {
          Why = "empty stream without RKG_SUB_F_EMPTY_SYNC";
        } else if (Q->FenceGpuVa != 0 || Q->FenceValue != 0) {
          LONG FNth;

          if (RkgObs(RKG_OBS_SUB_FENCE, &FNth)) {    // 每个提交都可能带：限频，行里 #N = 累计次数
            GpuLog('W', "ddi: submit fence %u queue %u: FenceGpuVa %llx / FenceValue %llu ignored (monitored fences are "
                   "signalled by the kernel, not by the queue) #%ld", A->SubmissionFenceId, i, Q->FenceGpuVa, Q->FenceValue,
                   FNth);
          }
        }
      }
    }
  }
  if (Why != NULL) {
    InterlockedIncrement(&Eng->WStat.SubmitRejected);
    GpuLog('W', "ddi: submit fence %u context %p: %s (magic %08x version %u flags %x queues %u; kmd %u umd %u) -> "
           "STATUS_INVALID_PARAMETER", A->SubmissionFenceId, C, Why, S.Magic, S.Version, S.Flags, S.QueueCount, Kmd, Umd);
    return STATUS_INVALID_PARAMETER;
  }
  GpuLog(Nth <= 32 ? 'I' : 'D', "ddi: submit fence %u: %u queue submission(s), q[0] index %u stream %llx+%u flush %x%s",
         A->SubmissionFenceId, S.QueueCount, S.Queues[0].QueueIndex, S.Queues[0].StreamAddr, S.Queues[0].StreamSize,
         S.Queues[0].LatestFlush, (Class == RKG_DISP_SUB_PBLT) ? " (present blt)" :
                                 ((S.Flags & RKG_SUB_F_EMPTY_SYNC) ? " (empty sync)" : ""));
  St = RkgWddmSubmit(Dev, G, &S, A->SubmissionFenceId, (BOOLEAN)A->Flags.Resubmission);   // 重提交先认领保留的原提交
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "ddi: submit fence %u context %p: queueing failed 0x%08x (nothing registered)", A->SubmissionFenceId, C, St);
  } else if (Class == RKG_DISP_SUB_PBLT && Dev->Disp != NULL) {
    InterlockedIncrement(&Dev->Disp->PBltSubmits);   // 呈现记录成功入队的次数
  }
  return St;
}

// 空上下文上的提交——不上 GPU；与分页包 / 空包同一条路（PagingLock → RkgRetireCompleteNow → RetireLock：表空当场报，
// 否则登记"已完成"项压在更早的未完成提交后面、只报连续完成段）。私有数据前 32 字节先拷出（完成后 dxgkrnl 可能回收），日志按 RkgObs 限频。
// 私有数据里的 'DBLT' 记录与随后的写栅栏记录交 GDI 队列同一个执行端（RkgHwqExecGdiRecord）：执行条件只看私有数据，
// 不看 DmaBufferSize（Present 不写 DMA 时系统的空提交 DmaBufferSize = 0）。
static NTSTATUS
RkgSubmitNull (_In_ PGPU_DEVICE Dev, _In_ PRKG_CONTEXT C, _In_ const DXGKARG_SUBMITCOMMANDVIRTUAL *A)
{
  ULONG64  Head[4] = { 0 };                          // 4 个小端 u64，同 RkgSubmitUser 的 head 打法
  LONG     Mine = InterlockedIncrement(&C->Submits);
  LONG     Nth;
  uint32_t Plan = RKG_HWQ_GDI_NOP;
  ULONG    Executed;

  if (A->pDmaBufferPrivateData != NULL) {
    RtlCopyMemory(Head, A->pDmaBufferPrivateData, min(A->DmaBufferPrivateDataSize, (UINT)sizeof(Head)));
  }
  RkgLockAcquire(&Dev->PagingLock);
  /* 这个空上下文此前提交的呈现都已按序处理完（同一个 PagingLock + 退役表顺序），此刻用 CPU 做拷贝/填充不会盖掉更早的
     目的写入；先执行，再登记 DMA_COMPLETED（RkgRetireCompleteNow）。执行失败不改提交结果（DMA 已提交，返回失败会让
     VidSch 卡住），执行端只计 PresentReject 并记日志。 */
  Executed = RkgHwqExecGdiRecord(Dev, C, "null context", A->pDmaBufferPrivateData, A->DmaBufferPrivateDataSize,
                                 A->SubmissionFenceId, &Plan);
  RkgRetireCompleteNow(Dev, A->SubmissionFenceId, "null(gdi)");
  RkgLockRelease(&Dev->PagingLock);
  InterlockedIncrement(&RkgEng(Dev)->WStat.NullCtxSubmits);
  if (RkgObs(RKG_OBS_NULLSUBMIT, &Nth)) {
    GpuLog('I', "ddi: null submit #%ld fence %u context %p (#%ld) flags 0x%x dma va %llx size %u; private %u (umd %u) head %016llx "
           "%016llx %016llx %016llx; vidpn %u pid %p: %s, retired in order", Nth, A->SubmissionFenceId, C, Mine, A->Flags.Value,
           A->DmaBufferVirtualAddress, A->DmaBufferSize, A->DmaBufferPrivateDataSize, A->DmaBufferUmdPrivateDataSize, Head[0], Head[1],
           Head[2], Head[3], A->VidPnSourceId, PsGetCurrentProcessId(),
           (Executed != 0) ? "blt/fill record executed" : (Plan == RKG_HWQ_GDI_NOP) ? "no-op" : "blt/fill record not executed");
  }
  return STATUS_SUCCESS;
}

C_ASSERT(RKG_HWQ_GDI_REC_MAGIC == RKG_DISP_BLT_MAGIC);
C_ASSERT(RKG_HWQ_GDI_REC_BYTES == sizeof(RKG_DISP_BLT_REC));

// GDI 呈现记录与写栅栏记录的执行端（原型处有说明）。GDI 空上下文在硬件调度下挂硬件队列，没有硬件调度时走 RkgSubmitNull，
// 两条路都调这里。调用方持 PagingLock：同一上下文的呈现按序执行，不会盖掉更早的目的写入。执行后清 magic：私有数据会被
// 下一次提交复用，执行过就不能再放一次。判定的纯函数部分在 hwq_calc.c 的 RkgHwqGdiRecordPlan。
// 读写私有数据套 __try：SubmitCommandToHwQueue 的私有数据是不是内核副本，头文件与文档都没有写明
// [SDK: shared/d3dkmddi.h 的 DXGKARG_SUBMITCOMMANDTOHWQUEUE.DmaBufferPrivateDataSize]，不能确定是否为内核副本。
static ULONG RkgHwqExecGdiFences(PGPU_DEVICE Dev, const VOID *Src, PCSTR SrcKind, PVOID PrivData, ULONG PrivBytes, ULONG Off,
                                  ULONG Fence);

// 没有登记的 'DBLT' 记录：第一次写全对象、字段与取值，之后只计数，每 64 次重报一行（规则同 hwq.c 的 RkgHwqRejectGate）。
static LONG RkgHwqRejGdiForge;

static BOOLEAN
RkgHwqRejGdiForgeGate (VOID)
{
  LONG     N = InterlockedIncrement(&RkgHwqRejGdiForge);
  uint32_t Action = RkgHwqRejectAction((uint32_t)N);

  if (Action == RKG_HWQ_REJECT_PERIODIC) {
    GpuLog('W', "gdi submit: same rejection, total %ld: 'DBLT' record not registered by DxgkDdiPresent", N);
  }
  return (Action == RKG_HWQ_REJECT_FIRST) ? TRUE : FALSE;
}

_Use_decl_annotations_
ULONG
RkgHwqExecGdiRecord (PGPU_DEVICE Dev, const VOID *Src, PCSTR SrcKind, PVOID PrivData, ULONG PrivBytes, ULONG Fence,
                     uint32_t *PlanOut)
{
  PRKG_DISP_BLT_REC Rec;
  RKG_DISP_BLT_REC  Local;
  uint32_t          Magic = 0;
  uint32_t          Size = 0;
  uint32_t          Plan;
  NTSTATUS          St;
  LONG              Nth;

  if (PlanOut != NULL) {
    *PlanOut = RKG_HWQ_GDI_NOP;
  }
  if (PrivData != NULL && PrivBytes >= sizeof(ULONG)) {
    __try {
      RtlCopyMemory(&Magic, PrivData, sizeof(Magic));
      if (PrivBytes >= (ULONG)sizeof(*Rec)) {
        RtlCopyMemory(&Size, (PUCHAR)PrivData + FIELD_OFFSET(RKG_DISP_BLT_REC, Size), sizeof(Size));
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Magic = 0;                                     // 读不到的私有数据按无操作处理：它没有可执行的记录
    }
  }
  Plan = RkgHwqGdiRecordPlan(PrivBytes, Magic, Size, (uint32_t)sizeof(*Rec));
  if (PlanOut != NULL) {
    *PlanOut = Plan;
  }
  if (Plan == RKG_HWQ_GDI_SKIP_SHORT || Plan == RKG_HWQ_GDI_SKIP_SIZE) {
    if (RkgObs(RKG_OBS_BLT_REC_SKIP, &Nth)) {
      GpuLog('W', "gdi submit #%ld fence %u: private data head is 'DBLT' but %s (field PrivBytes %u, field Size %u, record "
             "%u bytes); blt/fill record not executed", Nth, Fence, RkgHwqGdiPlanName(Plan), PrivBytes, Size,
             (ULONG)sizeof(*Rec));
    }
    return 0;                                        // 记录不完整：后面放了什么也认不出来
  }
  if (Plan == RKG_HWQ_GDI_NOP) {
    (VOID)RkgHwqExecGdiFences(Dev, Src, SrcKind, PrivData, PrivBytes, 0u, Fence);
    return 0;
  }
  /* 记录先整条拷进栈上，只认与 DxgkDdiPresent 登记的某一条逐字节相同的拷贝，执行的也是这份拷贝：记录里有内核对象
     指针与 GPU VA，执行端按它们映射物理页再写，不能执行驱动没有写过的记录，也不能在核对之后再读私有数据。 */
  Rec = (PRKG_DISP_BLT_REC)PrivData;
  St = STATUS_SUCCESS;
  __try {
    RtlCopyMemory(&Local, Rec, sizeof(Local));
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    St = GetExceptionCode();                         // 读不到：按执行失败处理
  }
  if (NT_SUCCESS(St) && !RkgHwqGdiRecClaim(Dev, &Local)) {
    St = STATUS_INVALID_PARAMETER;
    if (RkgHwqRejGdiForgeGate()) {
      GpuLog('W', "gdi submit from %s %p fence %u: the 'DBLT' record was not written by DxgkDdiPresent or was changed "
             "afterwards (field Kind %u OpCount %u SrcVa %llx DstVa %llx DstPa %llx hKmdProcess %llx, %ux%u pitch %u) -> "
             "blt/fill record not executed", SrcKind, Src, Fence, Local.Kind, Local.OpCount, Local.SrcVa, Local.DstVa,
             Local.DstPa, Local.hKmdProcess, Local.DstWidth, Local.DstHeight, Local.DstPitch);
    }
  }
  if (NT_SUCCESS(St)) {
    __try {
      St = RkgDispBltExecute(Dev, Fence, &Local);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      St = GetExceptionCode();                       // 套 __try：执行中的异常按执行失败处理
    }
  }
  __try {
    Rec->Magic = 0;                                  // 执行过或被拒：都不能让同一条私有数据再来一次
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    /* 私有数据只读：清不了；登记已放掉，同一条记录再来时按未登记拒绝。 */
  }
  (VOID)RkgHwqExecGdiFences(Dev, Src, SrcKind, PrivData, PrivBytes, (ULONG)sizeof(*Rec), Fence);   // blt 失败也按原样写：栅栏不推进就是 TDR
  if (!NT_SUCCESS(St)) {
    /* 执行失败不改提交结果（DMA 已提交，返回失败会让 VidSch 卡住）。 */
    if (Dev->Disp != NULL) {
      InterlockedIncrement(&Dev->Disp->PresentReject);
    }
    GpuLog('W', "gdi submit fence %u: blt/fill execution failed 0x%08x (present counted as rejected)", Fence, St);
    return 0;
  }
  return 1;
}

// 从 Off 起执行 SignalMonitoredFence 写下的写栅栏记录（RKG_PAGING_REC 头 + 载荷，Op = RKG_POP_SIGNAL_MONITORED_FENCE），
// 交分页包同一个写栅栏执行端 RkgHwqFenceRecExecute：载荷只用来查 SignalMonitoredFence 的登记表，写的地址与值取登记的
// 那一份。记录先拷进栈上的缓冲再执行：私有数据可能随时失效。执行后把 Op 清成 NOP，私有数据复用时不再执行一次。
// 遇到别的内容就停。返回执行的条数（查表拒绝的不算）。PASSIVE，调用方持 PagingLock。
static ULONG
RkgHwqExecGdiFences (PGPU_DEVICE Dev, const VOID *Src, PCSTR SrcKind, PVOID PrivData, ULONG PrivBytes, ULONG Off, ULONG Fence)
{
  union {
    RKG_PAGING_REC Rec;
    UCHAR          Bytes[RKG_HWQ_FENCE_HDR_BYTES + RKG_HWQ_FENCE_REC_BYTES];
  } Buf;
  ULONG    N = 0;
  NTSTATUS St;

  RtlZeroMemory(&Buf, sizeof(Buf));
  while (PrivData != NULL && Off <= PrivBytes && PrivBytes - Off >= (ULONG)sizeof(Buf)) {
    PUCHAR At = (PUCHAR)PrivData + Off;
    ULONG  RecBytes;
    BOOLEAN Ok = FALSE;

    __try {
      RtlCopyMemory(&Buf, At, sizeof(Buf));
      Ok = TRUE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Ok = FALSE;
    }
    if (!Ok || Buf.Rec.Op != RKG_POP_SIGNAL_MONITORED_FENCE || Buf.Rec.DataBytes != RKG_HWQ_FENCE_REC_BYTES) {
      break;
    }
    RecBytes = RKG_PAGING_REC_BYTES(&Buf.Rec);
    St = RkgHwqFenceRecExecute(Dev, SrcKind, Src, Fence, Buf.Rec.Pte, Buf.Rec.DataBytes);
    __try {
      ((RKG_PAGING_REC *)At)->Op = RKG_POP_NOP;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      /* 只读私有数据清不了：同一条记录再来时登记表按重放处理，不再写。 */
    }
    if (NT_SUCCESS(St)) {
      N++;
    }
    Off += RecBytes;
  }
  if (N != 0) {
    GpuLog('D', "gdi submit fence %u: %lu signal_monitored_fence record(s) executed after the blt/fill record", Fence, N);
  }
  return N;
}

/* 半虚拟化提交的观测——带 Flags.VirtualMachineData 的提交计入 Eng->Pv.SubmitCount，第一次另记一行（上下文与
 * DMA 长度），之后只计数（同一个原因只写第一次）。开关关时系统不会带这一位（它不把本适配器
 * 当可半虚拟化的适配器），所以缺省路径上这一行不出现。判定用整 Flags.Value 的形式
 * （vmpolicy.h 的 RkgPvSubmitFlagsVirtual，位 0x100 [SDK: shared/d3dkmddi.h 的 DXGK_SUBMITCOMMANDFLAGS]）。 */
static VOID
RkgPvNoteSubmit (PGPU_DEVICE Dev, IN_CONST_PDXGKARG_SUBMITCOMMANDVIRTUAL A)
{
  PRKG_ENGINE  Eng = RkgEng(Dev);
  RKG_PV_OBS  *O;
  ULONG        Old;
  LONG         Nth;

  if (Eng == NULL || A == NULL || !RkgPvSubmitFlagsVirtual(A->Flags.Value)) {
    return;
  }
  O = &Eng->Pv;
  Old = (ULONG)InterlockedOr(&O->SubmitSeen, 1L);
  Nth = InterlockedIncrement(&O->SubmitCount);
  if (RkgPvFirstLog((int32_t)Old, 0)) {
    GpuLog('I', "ddi: virtual machine submission #%ld fence %u context %p flags 0x%x dma %u bytes (private %u, umd %u); "
           "later submissions with VirtualMachineData are only counted", Nth, A->SubmissionFenceId, A->hContext,
           A->Flags.Value, A->DmaBufferSize, A->DmaBufferPrivateDataSize, A->DmaBufferUmdPrivateDataSize);
  }
}

/* 分页提交（Flags.Paging）到达非系统上下文时记一行：上下文、种类（普通 / 空 / 视频）、建上下文的标志与这次提交的标志、
   栅栏号与长度。只记录、不拒绝，供上板确认"分页提交只发给系统上下文"之后再定是否拒绝。 */
static VOID
RkgPagingNoteContext (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_SUBMITCOMMANDVIRTUAL *A)
{
  static volatile LONG Unknown;                      // 句柄不是本适配器上下文的次数
  PRKG_CONTEXT         C = RkgContextFromHandle(A->hContext);
  LONG                 Nth;

  if (C != NULL && C->Dev == Dev) {
    if (C->System || InterlockedCompareExchange(&C->PagingNoted, 1, 0) != 0) {
      return;
    }
    GpuLog('W', "ddi: paging submission fence %u on a non-system context %p (kind %s, create flags 0x%x, group %u, rt "
           "context %p): submit flags 0x%x dma %u private %u; executed as paging, not refused (written once per context)",
           A->SubmissionFenceId, C, C->Null ? "null" : (C->Video ? "video" : "user"), C->CreateFlags,
           (C->Group != NULL) ? C->Group->Handle : 0u, C->hRtContext, A->Flags.Value, A->DmaBufferSize,
           A->DmaBufferPrivateDataSize);
    return;
  }
  Nth = InterlockedIncrement(&Unknown);
  if (Nth == 1) {
    GpuLog('W', "ddi: paging submission fence %u on context handle %p that is not a context of this adapter: submit flags 0x%x "
           "dma %u private %u; executed as paging, not refused (later ones only counted)", A->SubmissionFenceId, A->hContext,
           A->Flags.Value, A->DmaBufferSize, A->DmaBufferPrivateDataSize);
  }
}

/* d3dkmddi.h 的 DXGKDDI_SUBMITCOMMANDVIRTUAL（PASSIVE）。普通上下文的提交走 RkgSubmitUser；分页包 / 系统上下文空包在 PagingLock 下同步执行，
   但不当场直报 DMA_COMPLETED——执行完登记退役表、按"连续完成的最大 fence"报（RkgRetireCompleteNow；没有未完成的普通提交时与逐包直报等价） */
NTSTATUS APIENTRY RkgDxgkSubmitCommandVirtual(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SUBMITCOMMANDVIRTUAL pSubmitCommand)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    PUCHAR      P;
    ULONG       Left;
    ULONG       N;
    ULONG       i;
    ULONG       Done = 0;
    ULONG       Rejected = 0;
    ULONG       Stale = 0;                                              /* TLB 失效没做成的记录数（RKG_PG_ST_WAIT_RESET） */
    NTSTATUS    St;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_SUBMITCOMMANDVIRTUAL);                 /* 每个入口先计数 */
    if (pSubmitCommand == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgPvNoteSubmit(Dev, pSubmitCommand);                               /* 虚拟机提交只记第一次，之后只计数 */
    /* 视频上下文（节点 1）的提交走 vdec.c 的 RkgVidSubmit——校验、入队、启动。视频单元没有命令处理器、
       不建组（C->Group 为 NULL），所以不能落到下面的 3D 路径上。判据是上下文的 Video 字段，分页包也一并交给它拒绝
       （视频上下文从来没有分页记录）。 */
    {
        PRKG_CONTEXT VC = RkgContextFromHandle(pSubmitCommand->hContext);

        if (VC != NULL && VC->Dev == Dev && VC->Video) {
            return RkgVidSubmit(Dev, VC, pSubmitCommand);
        }
    }
    if (!pSubmitCommand->Flags.Paging) {
        /* 系统上下文上的空包（ContextSwitch = 1 或 DmaBufferSize = 0：VidSch 切到空上下文等）按空操作：
           没有要执行的东西，在 PagingLock 下按分页包同一序列登记退役表并按序上报 DMA_COMPLETED、返返回 SUCCESS、计数 + 'I' 日志。
           返返回 NOT_SUPPORTED 对 VidSch 可能是致命的（TDR/0x119）。 */
        PRKG_CONTEXT C = RkgContextFromHandle(pSubmitCommand->hContext);

        if (C != NULL && C->Dev == Dev && C->System &&
            (pSubmitCommand->Flags.ContextSwitch || pSubmitCommand->DmaBufferSize == 0)) {
            LONG Nth;

            RkgLockAcquire(&Dev->PagingLock);
            RkgRetireCompleteNow(Dev, pSubmitCommand->SubmissionFenceId, "null(system)");   /* 登记退役表、按序报 */
            RkgLockRelease(&Dev->PagingLock);
            Nth = InterlockedIncrement(&Dev->Diag.NullSubmits);   /* 并入 RKG_DIAG 的计数 */
            GpuLog('I', "ddi: submit fence %u context %p flags 0x%x dma %u bytes: null submission #%ld on the system context "
                   "(context switch %u): no-op, retired in order", pSubmitCommand->SubmissionFenceId,
                   pSubmitCommand->hContext, pSubmitCommand->Flags.Value, pSubmitCommand->DmaBufferSize, Nth,
                   (ULONG)pSubmitCommand->Flags.ContextSwitch);
            return STATUS_SUCCESS;
        }
        if (C != NULL && C->Dev == Dev && !C->System) {               /* 普通上下文；空上下文 */
            return C->Null ? RkgSubmitNull(Dev, C, pSubmitCommand) : RkgSubmitUser(Dev, C, pSubmitCommand);
        }
        /* 其余非分页提交（系统上下文上的非空包、不认识的上下文）仍 NOT_SUPPORTED；'W' 日志带 Flags.Value 与 DmaBufferSize */
        GpuLog('W', "ddi: submit fence %u context %p%s flags 0x%x dma %u bytes: non-paging submission on the system / an unknown "
               "context, STATUS_NOT_SUPPORTED", pSubmitCommand->SubmissionFenceId, pSubmitCommand->hContext,
               (C != NULL) ? "" : " (unknown context)", pSubmitCommand->Flags.Value, pSubmitCommand->DmaBufferSize);
        return STATUS_NOT_SUPPORTED;
    }

    /* 分页提交按约定只发给系统上下文，但 SDK 与文档都没有写明（未查明）；先记下实际到达的上下文，不拒绝：贸然拒绝会
       停住分页。每个上下文只写一行（上下文对象上的标志）；句柄不是本适配器的上下文时按全局计数只写第一次。 */
    RkgPagingNoteContext(Dev, pSubmitCommand);
    /* 记录条数 = DmaBufferSize / 8；记录在私有数据里首尾相接，步进 = FIELD_OFFSET(Pte) + DataBytes；
       累计步进不超过 DmaBufferPrivateDataSize；RkgPagingExecute 的返返回值只记日志、继续执行并仍然按序完成。
       例外：有记录返返回 RKG_PG_ST_WAIT_RESET（页表已写、TLB 失效没做成）时，整个分页包压到 GPU 复位之后再报完成
       （RkgRetireHoldForReset；理由见 wddmif.h 该码的说明） */
    RkgLockAcquire(&Dev->PagingLock);
    /* 中途抢占的切点之后已同步执行过的分页包，VidSch 带 Resubmission 重提交时不再执行（重放会盖掉之后的包已写的结果） */
    if (RkgRetirePagingResubmit(Dev, pSubmitCommand->SubmissionFenceId, (BOOLEAN)pSubmitCommand->Flags.Resubmission)) {
        /* 不执行这一包，此后也不再执行（栅栏随认领登记为已完成）：按令牌结束它的记录锁住的页表页。认领的是首次提交时
           已逐条执行过的包，令牌都已结束，通常是无操作（判据与各调用点的结论见 paging.c 第 2.9 节节首） */
        (VOID)RkgPagingDropRecords(Dev, pSubmitCommand->pDmaBufferPrivateData, pSubmitCommand->DmaBufferPrivateDataSize,
                                   pSubmitCommand->DmaBufferSize);
        RkgLockRelease(&Dev->PagingLock);
        return STATUS_SUCCESS;
    }
    N = pSubmitCommand->DmaBufferSize / RKG_PAGING_DMA_TOKEN_BYTES;
    P = (PUCHAR)pSubmitCommand->pDmaBufferPrivateData;
    Left = (P != NULL) ? pSubmitCommand->DmaBufferPrivateDataSize : 0;
    for (i = 0; i < N; i++) {
        const RKG_PAGING_REC *Rec = (const RKG_PAGING_REC *)P;
        ULONG                 Bytes;

        /* 记录头字节数与步进都取 wddmif.h 的宏，与 paging.c 生产端同一份定义 */
        if (Left < RKG_PAGING_REC_HDR_BYTES || Rec->DataBytes > Left - RKG_PAGING_REC_HDR_BYTES) {
            GpuLog('E', "ddi: paging fence %u: record %u/%u runs past the private data (%u bytes left): rest skipped",
                   pSubmitCommand->SubmissionFenceId, i, N, Left);
            /* 剩下的记录定位不到：RkgPagingDropRecords 会停在同一条检查上、一把锁也结束不了，所以不调；它们的令牌由设备
               停止时的 RkgPagingPtLocksDrain 收回（paging.c 第 2.9 节节首） */
            break;
        }
        Bytes = RKG_PAGING_REC_BYTES(Rec);
        St = RkgPagingExecute(Dev, Rec);
        if (St == RKG_PG_ST_WAIT_RESET) {
            Stale++;
        } else if (!NT_SUCCESS(St)) {
            Rejected++;
            GpuLog('W', "ddi: paging fence %u: record %u op %u rejected 0x%08x (continuing)", pSubmitCommand->SubmissionFenceId,
                   i, Rec->Op, St);
        }
        Done++;
        P += Bytes;
        Left -= Bytes;
    }
    if (Stale != 0) {
        RkgRetireHoldForReset(Dev, pSubmitCommand->SubmissionFenceId, Stale);   /* 不报完成，等复位清表 */
    } else {
        RkgRetireCompleteNow(Dev, pSubmitCommand->SubmissionFenceId, "paging"); /* 登记退役表、按序报 */
    }
    RkgLockRelease(&Dev->PagingLock);
    GpuLog('D', "ddi: paging fence %u: %u/%u record(s) executed, %u rejected, %u left the TLB stale%s",
           pSubmitCommand->SubmissionFenceId, Done, N, Rejected, Stale,
           pSubmitCommand->Flags.Resubmission ? " (resubmission)" : "");
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_PREEMPTCOMMAND（头注 DISPATCH_LEVEL；LowIrqlPreemptCommand=1 时系统在低 IRQL 调）。≤ DISPATCH。
   按节点序分派（wddmif.h 的 RkgPreemptRoute），应答一律经该节点的上报器（RkgReportPreempted），载荷属于请求所在的节点：
   - 节点 0：调度线程在运行时只做原子操作（记 PreemptionFenceId、置请求位、唤醒调度线程）。调度线程切下没完成的包扣在
     所属组上，对仍在执行被切下包的组发 CSG SUSPEND，这些组都离槽后报 DMA_PREEMPTED（submit.c 的 RkgSchedPreemptRequest /
     RkgSchedPreemptTake / RkgRetireAdvanceLocked）。没有调度线程（引擎 OFF）时节点上不可能有未完成包，在 RetireLock 下当场应答。
   - 节点 1～3（视频）：交 vdec.c 的 RkgVidPreempt，按节点表取该节点的视频引擎。
   - 其余节点序：不是报给系统的节点，返返回 STATUS_INVALID_PARAMETER，第一次写出节点序与节点数，之后计数。 */
static volatile LONG RkgPreemptBadNode;

NTSTATUS APIENTRY RkgDxgkPreemptCommand(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_PREEMPTCOMMAND pPreemptCommand)
{
    PGPU_DEVICE                     Dev = (PGPU_DEVICE)hAdapter;
    PRKG_ENGINE                     Eng;
    UINT                            Node;
    UINT                            Nodes;
    UINT                            Last = 0;
    KIRQL                           Irql = PASSIVE_LEVEL;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_PREEMPTCOMMAND);                 /* 每个入口先计数 */
    if (pPreemptCommand == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Node = pPreemptCommand->NodeOrdinal;
    Nodes = (UINT)Dev->Vid.NodeCount;
    switch (RkgPreemptRoute(Node, Nodes)) {
    case RKG_PREEMPT_ROUTE_VIDEO:
        return RkgVidPreempt(Dev, Node, pPreemptCommand->PreemptionFenceId, pPreemptCommand->EngineOrdinal);
    case RKG_PREEMPT_ROUTE_3D:
        break;
    default:
        if (InterlockedIncrement(&RkgPreemptBadNode) == 1) {
            GpuLog('W', "ddi: preempt fence %u refused: field NodeOrdinal %u is not a reported node (node count %u) -> "
                   "STATUS_INVALID_PARAMETER; later occurrences of this reason are only counted",
                   pPreemptCommand->PreemptionFenceId, Node, Nodes);
        }
        return STATUS_INVALID_PARAMETER;
    }
    Eng = Dev->Eng;
    if (Eng != NULL && Eng->SchedThread != NULL && Eng->State != RKGPU_ENGINE_OFF) {
        // 记 fence、计数、请求位与唤醒收在 submit.c 一处做，连带记下当前 PreemptGen。
        // 单引擎复位会让 PreemptGen 加一；直接写这三个字段的请求在取请求处会被当成过期的丢掉。
        RkgSchedPreemptRequest(Eng, pPreemptCommand->PreemptionFenceId);
        GpuLog('I', "ddi: preempt fence %u node 0: request handed to the scheduler", pPreemptCommand->PreemptionFenceId);
        return STATUS_SUCCESS;
    }
    if (Eng != NULL) {
        KeAcquireSpinLock(&Eng->RetireLock, &Irql);
        if (Eng->SuspendResetPending) {
            KeReleaseSpinLock(&Eng->RetireLock, Irql);
            return STATUS_SUCCESS;                   /* 引擎切换状态不解除挂起超时留下的复位等待 */
        }
    }
    (VOID)RkgReportPreempted(Dev, 0u, pPreemptCommand->PreemptionFenceId, &Last);
    if (Eng != NULL) {
        KeReleaseSpinLock(&Eng->RetireLock, Irql);
    }
    GpuLog('I', "ddi: preempt fence %u node 0: engine not running, nothing in flight; DMA_PREEMPTED now (last completed %u)",
           pPreemptCommand->PreemptionFenceId, Last);
    return STATUS_SUCCESS;                           /* 没有未完成包，当场应答成功 */
}

// =====================================================================================================================
// 5. 分配：CreateAllocation、DestroyAllocation、OpenAllocation、CloseAllocation、DescribeAllocation 与
//    GetStandardAllocationDriverData 的本体在 alloc.c（RKG_ALLOC 簿记在那里私有）；本文件只有挂表（DriverEntry）与
//    RkgLog* 诊断包装。
// =====================================================================================================================

// =====================================================================================================================
// 6. TDR：两个 DDI 按 WDK 的分工 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:19-38]
//    ResetFromTimeout 复位 GPU，返回之后驱动的大部分函数可以再被调用、系统开始清理（驱动在清理期间尽量不访问 GPU）；
//    清理结束之后系统才调 RestartFromTimeout，通知驱动恢复渲染。硬件步骤照 panthor 在一个工作项里做完复位前、固件
//    复位与复位后三步 [参考: ref/linux/panthor/panthor_device.c:125-147]，步骤本身在 reset.c 的 RkgResetSteps。
// =====================================================================================================================

/* d3dkmddi.h 的 DXGKDDI_RESETFROMTIMEOUT（APIENTRY CALLBACK；PASSIVE，与其它 DDI 互斥）。做完全部硬件工作：
   ① 落盘、停看门狗、HwGate 独占（只在本 DDI 内持有，返回前放）、RESETTING、JOB/MMU 屏蔽 0；
   ②～⑦ RkgResetSteps：组尽力 TERMINATE 并带错完成作业、MCU 停 + 软复位（失败补一次 CRU 硬复位）、用户 AS 收回、
   固件重载与接口重映射、槽最后处理清空。返回时引擎已复位、State 仍是 RESETTING：调度线程不调度 GPU 作业，系统清理期
   送来的分页记录仍然在 CPU 上执行。中断屏蔽、READY 与看门狗留给 RestartFromTimeout。
   SavedState ≠ READY（引擎已 OFF/LOST）时 ②～⑦ 整段跳过，Restart/Abandon 看 SavedState 也不做 ⑧。
   一律返返回 STATUS_SUCCESS（返回失败 = 蓝屏）；硬件步骤失败只记 Tdr.Failed，Restart 走 LOST。
   耗时：TERMINATE 一批 ack 上限 100 ms + 软复位约 400 ms + MCU 启动上限 1 s，在 TdrDdiDelay 5 s 之内。 */
NTSTATUS APIENTRY CALLBACK RkgDxgkResetFromTimeout(IN_CONST_HANDLE hAdapter)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    PRKG_ENGINE Eng;
    BOOLEAN     Failed = FALSE;

    if (Dev == NULL) {
        return STATUS_SUCCESS;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_RESETFROMTIMEOUT);
    if (Dev->Eng == NULL) {
        return STATUS_SUCCESS;                       /* 返回失败 = 蓝屏 */
    }
    Eng = RkgEng(Dev);
    GpuLog('E', "tdr: ResetFromTimeout: engine %ld, HwState %s, fence submitted %ld completed %ld", Eng->State,
           GpuStateName(Dev->HwState), Dev->LastSubmittedFenceId, Dev->LastCompletedFenceId);
    GpuLogPersist();                                 /* ① 现场先落盘 */
    if (InterlockedCompareExchange(&Eng->Tdr.Active, 1, 0) != 0) {
        GpuLog('W', "tdr: ResetFromTimeout while a TDR is already active (stage %u): nothing more done", Eng->Tdr.Stage);
        return STATUS_SUCCESS;
    }
    /* 显示一段的次序：先清硬件翻转队列，再关叠加窗口，再关扫描光圈的窗口，再清帧长引擎，最后放显示组件的引用。
       硬件翻转队列：硬件调度打开时，帧开始中断按目标时刻回放队列里的项，回放写窗口表、扫描地址与 CFG_DONE，可以重开
       已关的窗口，也可以在关窗读完窗口状态之后把窗口换到光圈地址。所以第一步就在中断同步里把队列清空：清空之后中断
       没有可回放的项；本 DDI 与其它 DDI 互斥（第三级同步），系统在它执行期间不会再交新的翻页入队 [参考: ext-src/
       windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:21]。后面两步读到的窗口
       状态就是本 DDI 返回时的状态。超时恢复之后系统按只有主平面重新开始，队列里的项不会再有系统认得的目标时刻，
       丢弃、不写日志，日志环指针一并清空（系统随后重建自己的翻页状态）。
       清队列、关叠加窗口与关扫描光圈的窗口整段持 Disp->Lock：第三级同步是系统对它自己发起的调用的保证 [参考: ext-src/
       windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:13-30]，系统不调度
       驱动自己建的线程与工作项，它们仍然运行 [推断]。
       热插拔线程的链路重建持这把锁关第二个口（它是最后一个出帧的口时随帧关 Cluster 域），再点亮、重开桌面窗口；持锁使
       关窗的"先核电源域、再读写窗口块"不被它插进来。取锁之后置"复位期间"标记（TdrDisplayHold），链路重建持锁复核时见到
       它就延后，直到 RestartFromTimeout 清标记。无限等待成立的前提：持这把锁的驱动线程、工作项在持锁期间都不等系统
       回调、GPU 或另一个 DDI（逐个核对见 docs/kmd/recovery/tdr/design.md）。 */
    RkgDispTdrLockEnter(Dev, RKG_DISP_TDR_PHASE_RESET);
    RkgDispHwfqFlush(Dev->Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESET);
    /* 显示：关掉两个口上还开着的叠加窗口、清掉多平面记录（dispout_mpo.c）。超时恢复之后系统按只有主平面重新开始，
       只列层 0 的翻页不动没列的平面，复位前开着的叠加窗口会一直盖在桌面上。 */
    RkgDispMpoPlanesReset(Dev, "tdr reset");
    /* 显示：本 DDI 返回时 GPU 不得再读写任何内存，系统在返回之后立即撤下光圈段的映射 [参考: ext-src/windows-driver-docs-ddi/
       wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resetfromtimeout.md "-description"]。扫描地址在光圈之内的窗口
       （桌面与叠加，含色度与 AFBC 头地址）在这里关掉，并在出帧的口上等关窗锁存（dispout_core.c）；不能放到
       RestartFromTimeout，撤映射发生在两次调用之间。经恒等窗口的固件画面与驱动自管区的光标继续扫描。等不到锁存只写
       日志，不改回值。持 Disp->Lock（上面取的）：F 状态的工作项（DxgkDdiSetPowerComponentFState 排的，F0 打开
       Cluster 域）与链路重建都持这把锁，与关窗串行；写组经中断同步与 ISR 串行。 */
    RkgDispTdrScanStop(Dev, "tdr reset");
    /* 可变刷新率的帧长引擎：超时恢复不改显示时序，下一帧开始把拉长的帧长写回名义值（清空点不写寄存器；经中断同步，
       不取 Disp->Lock，在锁内调用） */
    RkgDispVrrReset(Dev->Disp, RKG_DISP_VRR_TARGETS, TRUE, RKG_DISP_VRR_RESET_TDR);
    RkgDispTdrLockLeave(Dev, RKG_DISP_TDR_PHASE_RESET);
    /* 超时恢复之后的显示组件引用：窗口已经清掉，关着的口不再需要硬件，全部输出都关时配对。在放锁之后：它取 PwrLock 并调
       DxgkCbSetPowerComponentIdle，持 Disp->Lock 时不调系统回调（dispout_pwr.c）。 */
    RkgDispPwrRelease(Dev, "tdr reset");
    Eng->Tdr.Stage = 0;
    Eng->Tdr.Failed = FALSE;
    Eng->Tdr.HardReset = 0;
    RtlZeroMemory(&Eng->Tdr.Vm, sizeof(Eng->Tdr.Vm));   /* 上一轮（或内部复位）抓的肇事归属不带进这一轮 */
    /* 引擎 Faulted 时 ②③ 用 FaultReason 当原因——group.c RkgSchedPreReset 据此对 PING 超时与 MCU 页错误把全部槽跳过
       TERMINATE（固件无响应，发了也白等 100 ms），对 CSG ack 超时只跳过记了账的那几个槽；没有判死过的 TDR（纯 VidSch
       超时）用 RKGPU_RESET_TDR（尽力 TERMINATE） */
    Eng->Tdr.Reason = (Eng->Faulted != 0) ? Eng->FaultReason : RKGPU_RESET_TDR;
    Eng->Tdr.T0 = GpuNowUs();
    /* 从这里起算的事件（Begin = 1，Stage 0、耗时 0）。重复进入（上面已有 TDR 在跑）不打事件。 */
    RkgEtwResetFromTimeout(0, TRUE, STATUS_SUCCESS, 0);
    /* 整个 GPU 的运行时电源：上面已以互锁操作置 Tdr.Active，这里在取 HwGate 独占之前等组件 0 正在进行的切换做完
       （切换工作项先写"切换中"、后读 Tdr.Active）。温断电的第 2～4 步与温重启不持 HwGate，不等的话复位会与它们同时
       访问硬件。上限 RKG_GPU_RTPM_TDR_WAIT_MS 取 TdrDdiDelay 减去复位自身步骤的余量（gpu_rtpm_calc.h），等满写 'E' 并继续：
       下面取 HwGate 独占时与切换中持 HwGate 独占的步骤串行，引擎不是 READY 时不访问硬件 */
    RkgGpuRtpmTdrWait(Dev);
    if (Eng->State != RKGPU_ENGINE_OFF) {
        RkgWatchdogStop(Eng);                        /* ① 停看门狗 */
    }
    /* ① HwGate 独占：调度线程的内部复位、看门狗、页错误与提交路径的共享获取都在这里排队，本 DDI 返回前放 */
    RkgHwGateExclusive(Eng);
    Eng->Tdr.Stage = 1;
    /* ①' 独占到手时调度线程的内部复位（RkgResetRun）若在途，必然已走完 ⑧：State 是它的终态 */
    Eng->Tdr.SavedState = InterlockedCompareExchange(&Eng->State, RKGPU_ENGINE_RESETTING, RKGPU_ENGINE_READY);
    if (Eng->Tdr.SavedState == RKGPU_ENGINE_READY) {
        if (Dev->HwOn && Dev->HwState == RK3588GPU_HW_FW_RUNNING) {
            GpuSetMask(Dev, RK3588GPU_IRQ_JOB, 0);
            GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0);
        } else {
            Failed = TRUE;                           /* 不该发生：不访问硬件，只做簿记步骤，Restart ⑧ 走 LOST */
            GpuLog('W', "tdr: engine READY but HwState %s: interrupt masks left alone, reset will take the LOST path",
                   GpuStateName(Dev->HwState));
        }
        Eng->Tdr.Stage = 2;
        /* ②～⑦：硬件步骤一次做完（reset.c，与内部慢复位同一份）；软复位失败补一次 CRU 硬复位再重试 */
        Failed = RkgResetSteps(Eng, Eng->Tdr.Reason, Failed, TRUE, &Eng->Tdr.Stage, &Eng->Tdr.HardReset, &Eng->Tdr.Failed);
        /* 肇事进程是虚拟机进程时，本行加所属虚拟机的 GUID 与来宾进程名（PreReset 抓的第一个肇事组；判不出写
           vm unknown）。宿主进程的行不带后缀。 */
        {
            CHAR VmText[RKG_PV_ATTR_TEXT_MAX];

            GpuLog('W', "tdr: ResetFromTimeout done in %llu us (stage %u, failed %u, hard reset %u): groups terminated, in-flight "
                   "work failed, GPU reset and firmware reloaded, scheduling waits for RestartFromTimeout%s",
                   GpuNowUs() - Eng->Tdr.T0, Eng->Tdr.Stage, Eng->Tdr.Failed, Eng->Tdr.HardReset,
                   RkgProcessVmAttrFormat(&Eng->Tdr.Vm, NULL, VmText, sizeof(VmText)));
        }
    } else if (Eng->Tdr.SavedState == RKGPU_ENGINE_SUSPENDED && InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) {
        /* 落在运行时电源 F1 期间（GPU 已断电、HwOn 为 0）：同样不访问硬件；挂起保留的组不终止，F1 期间到达的作业（组的
           待发链与硬件队列的待发表）带错退役（F0 之后不得再执行）。组件仍在 F1，下一次需要硬件时仍然温重启 */
        RkgGpuRtpmTdrInF1(Dev);
    } else {
        GpuLog('W', "tdr: ResetFromTimeout: engine %ld (not READY): nothing to reset, hardware steps skipped", Eng->Tdr.SavedState);
    }
    /* VID-ENG-RST：整卡复位的第一条入口。放在硬件步骤之外：引擎停在 OFF/LOST 时上面整段都不做，但视频队列里的作业
       已经没有可能完成，计时器也必须停——否则 RestartFromTimeout 推队列时节点 1 永久卡住。函数自己判"视频是否在
       运行"。不取 CtlLock：HwGate 独占在本函数手里，取 CtlLock 会与慢复位的次序反序。 */
    RkgVidTdrReset(Dev);
    RkgHwGateRelease(Eng);
    /* 硬件调度：ResetHwEngine 成功返回之后系统若不调 ResumeHwEngine、改走整卡复位，节点的复位窗口还开着，完成类上报会
       一直被压住，清理期的分页栅栏中断送不出去，系统等不到它就不调 RestartFromTimeout。返回之前关掉全部窗口，压住的
       上报丢弃（RestartFromTimeout 补报各节点的最后提交值；栅栏的内存值已写），每个开着的窗口写一行（hwq.c 的
       RkgHwqWinAbandonAll）。放在返回之前而不在入口：本 DDI 执行期间系统对节点复位状态的处理没有文档，窗口照旧压住。
       硬件调度关时不会开窗口，不调。 */
    if (Eng->HwSchActive != 0) {
        RkgHwqWinAbandonAll(Dev, "ResetFromTimeout");
        /* 等作废结果的暂扣进度栅栏（hwq.c）全表丢弃：系统调本 DDI 之前已了结全部硬件上下文、替已交出的包写了进度栅栏
           （docs/external/dxgkrnl/tdr.md 的"升级前系统了结在途工作"），之后再补写只会多报一次完成。放掉 HwGate 之后取
           SchedLock。 */
        RkgHwqHoldAbandonAll(Eng, "ResetFromTimeout");
    }
    /* 叫醒调度线程：引擎判死期间它不执行无组队列（系统 / GDI 上下文）上暂存的提交，每轮按 RKG_SCHED_IDLE_WAKE_MS 睡；
       判死期间到达的提交留在待发表上，它们各自的唤醒已经用掉。清理期（Tdr.Active 为 1）这些提交仍然执行或按
       RkgHwqSysStalePlan 丢弃，系统在清理期等它们的进度栅栏。不叫醒时要等到下一笔提交到达或睡满才处理。
       放在窗口关掉之后：这些提交执行完的栅栏上报不被已作废的窗口压住。 */
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);
    GpuLogPersist();
    /* 出 DDI（Begin = 0）。Stage 是停在哪一步（2～7 是 ②～⑦，引擎不是 READY 时停在 1）；耗时从 Tdr.T0 算。 */
    RkgEtwResetFromTimeout(Eng->Tdr.Stage, FALSE, STATUS_SUCCESS, GpuNowUs() - Eng->Tdr.T0);
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_RESTARTFROMTIMEOUT（APIENTRY CALLBACK）。系统清理结束、恢复使用适配器渲染时调。只恢复调度：
   ⑧ 成功 = 屏蔽恢复（GPU 0x20103、MMU 只开 AS0、JOB 全开）+ ResetCount++ + READY + 看门狗；失败 = JOB/MMU 屏蔽 0 + LOST。
   State 只从 RESETTING 换出（CAS）——清理期间被 gpudiag engine stop 置成 OFF 的保持 OFF。SavedState ≠ READY 时
   ResetFromTimeout 没访问硬件，这里不做 ⑧。末尾补报节点 0 的 last completed 到 last submitted、清退役表（RkgRetireTdrRestart），
   与硬件是否复位无关，无条件做。 */
NTSTATUS APIENTRY CALLBACK RkgDxgkRestartFromTimeout(IN_CONST_HANDLE hAdapter)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    PRKG_ENGINE Eng;
    LONG        Submitted;
    BOOLEAN     Failed;
    BOOLEAN     TdrActive;

    if (Dev == NULL) {
        return STATUS_SUCCESS;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_RESTARTFROMTIMEOUT);
    if (Dev->Eng == NULL) {
        return STATUS_SUCCESS;                       /* 返回失败 = 蓝屏 */
    }
    Eng = RkgEng(Dev);
    /* 整轮从 ResetFromTimeout 的 T0 起算；没有 TDR 在跑时 T0 是上一轮的，耗时按 0 报。 */
    RkgErNothingStreakReset();                       // 整卡复位完成、设备重新起来：连续计数不再沿用（规则见 engreset.h）
    TdrActive = (Eng->Tdr.Active != 0);
    RkgEtwRestartFromTimeout(Eng->Tdr.Stage, TRUE, Eng->Tdr.Failed, STATUS_SUCCESS, 0);
    if (!TdrActive) {
        GpuLog('W', "tdr: RestartFromTimeout without an active ResetFromTimeout");
    } else {
        Failed = Eng->Tdr.Failed;
        GpuLog('W', "tdr: RestartFromTimeout: stage %u, failed %u, hard reset %u, HwState %s", Eng->Tdr.Stage, Eng->Tdr.Failed,
               Eng->Tdr.HardReset, GpuStateName(Dev->HwState));
        /* 显示一段的次序同 ResetFromTimeout：先清硬件翻转队列，再关叠加窗口。
           硬件翻转队列：第二阶段再清一遍，丢弃、不写日志，日志环指针一并清空。两个阶段之间没有第三级同步的保证：
           ResetFromTimeout 返回之后驱动的多数函数可以再被调用 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/
           display/thread-synchronization-and-tdr.md:26]，WDK 只列了清理期的逐出与撤映射，没有写系统不交翻页，所以这段
           间隙里入队的项不能排除；本 DDI 自己属第三级同步、与其它 DDI 互斥 [参考: ext-src/windows-driver-docs/
           windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:30]，清空之后到返回之前不再有新项。先清队列再关叠加窗口：
           清空之后中断不再回放，关掉的叠加窗口不会被回放重开。
           这一段同样持 Disp->Lock，与驱动自己的线程（热插拔线程的链路重建等）串行；放锁之前清"复位期间"标记，此后链路
           重建按原规则判。 */
        RkgDispTdrLockEnter(Dev, RKG_DISP_TDR_PHASE_RESTART);
        RkgDispHwfqFlush(Dev->Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESTART);
        /* 显示：第二阶段再关一遍叠加窗口、清一遍多平面记录（两个阶段之间不该有叠加翻页，有的话这里收掉），
           系统随后的模式切换与单平面翻页面对的是只有桌面窗口在扫的状态。 */
        RkgDispMpoPlanesReset(Dev, "tdr restart");
        /* 可变刷新率的帧长引擎：第二阶段与第一阶段同一口径，不改时序，下一帧开始写回名义值 */
        RkgDispVrrReset(Dev->Disp, RKG_DISP_VRR_TARGETS, TRUE, RKG_DISP_VRR_RESET_TDR);
        RkgDispTdrLockLeave(Dev, RKG_DISP_TDR_PHASE_RESTART);
        if (Eng->Tdr.SavedState == RKGPU_ENGINE_READY) {
            if (!Failed) {
                GpuSetMasks(Dev, GPU_INTERRUPTS_MASK, 0x1u, JOB_INT_ALL);
                InterlockedIncrement64(&Eng->ResetCount);
            } else if (Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN) {
                GpuSetMask(Dev, RK3588GPU_IRQ_JOB, 0);
                GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0);
            }
            /* 下一次 TDR 的分桶（CollectDbgInfo 的 BucketingKey）：判死引发的 TDR 用 FaultReason，否则 RKGPU_RESET_TDR */
            Eng->LastResetReason = Eng->Tdr.Reason;
            if (InterlockedCompareExchange(&Eng->State, Failed ? RKGPU_ENGINE_LOST : RKGPU_ENGINE_READY,
                                           RKGPU_ENGINE_RESETTING) == RKGPU_ENGINE_RESETTING) {
                if (!Failed) {
                    RkgWatchdogStart(Eng);           /* ⑧ */
                }
            } else {
                GpuLog('W', "tdr: engine state became %ld during the TDR cleanup: left as-is (no watchdog restart)", Eng->State);
            }
        } else {
            GpuLog('W', "tdr: RestartFromTimeout: ResetFromTimeout skipped the hardware steps (entry state %ld): nothing to "
                   "restart", Eng->Tdr.SavedState);
        }
        Eng->Tdr.Stage = 8;
        /* TDR 已消费掉判死状态（成功 = 引擎全新；失败 = LOST，调度线程按 State 跳过加锁段）——两条分支都在这里清 */
        if (InterlockedExchange(&Eng->Faulted, 0) != 0) {
            GpuLog('I', "tdr: engine fault flag cleared by RestartFromTimeout");
        }
        /* 清理期（本 DDI 之前那一段 Tdr.Active 为 1）的系统上下文提交与上报的合计：一行是判据 A（本轮一笔都没交到驱动
           → 系统那条清段命令根本没来），有提交而没送出去那一档是判据 B（原因在上面每笔的行里）。放在清 Tdr.Active 之前：
           合计按 Tdr.T0 认轮次。 */
        RkgHwqTdrRoundSummary(Dev, "RestartFromTimeout");
        InterlockedExchange(&Eng->Tdr.Active, 0);
    }
    /* 补报：节点 0 的 last completed 推进到 last submitted（各节点补报 DMA_COMPLETED）。在 RetireLock 下补报并清空
       退役表、撤掉等待中的抢占（submit.c RkgRetireTdrRestart）；没完成的作业之后再完成也不会再报 */
    Submitted = Dev->LastSubmittedFenceId;
    RkgRetireTdrRestart(Dev);
    /* VID-ENG-RST：整卡复位的第二条入口。窗口期间登记的延迟完成按序报掉并推队列；不再复位一次（ResetFromTimeout
       已经复位过视频单元），也不重新上电。整卡复位失败（引擎 LOST）时把视频标为失效。不取 CtlLock。 */
    RkgVidTdrRestart(Dev, (BOOLEAN)(Eng->Tdr.Failed));
    /* 整个 GPU 的运行时电源：复位做完，清"等系统复位"（GPU_ENGINE_TIMEOUT 之后单引擎复位失败、改走整卡复位的情形）；
       复位期间推迟的 F0（系统请求或"要打开"）在 Tdr.Active 清掉之后再排一次工作项 */
    RkgGpuRtpmHwResetDone(Dev);
    RkgGpuRtpmKick(Dev);
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);             /* 调度线程回到常态：绑槽、推入 */
    GpuLog('W', "tdr: RestartFromTimeout done (%llu us since reset): fence submitted %ld completed %ld", GpuNowUs() - Eng->Tdr.T0,
           Submitted, Dev->LastCompletedFenceId);
    GpuLogPersist();
    /* 出 DDI（Begin = 0）。Failed = 1 表示引擎已走 LOST 分支。 */
    RkgEtwRestartFromTimeout(Eng->Tdr.Stage, FALSE, Eng->Tdr.Failed, STATUS_SUCCESS,
                             TdrActive ? (GpuNowUs() - Eng->Tdr.T0) : 0);
    return STATUS_SUCCESS;
}

// ResetFromTimeout 成功后 dxgkrnl 不调 RestartFromTimeout、直接停用适配器（StopDevice / RemoveDevice；关机 D3 共用
// StopDevice 的拆除入口）时，TDR 状态在这里收回：引擎还停在 RESETTING（中断屏蔽着、没有看门狗），换成 LOST，让随后的
// 拆除按 LOST 收；只从 RESETTING 换（清理期间被 gpudiag stop 置成 OFF 的保持 OFF）。Faulted 一并清，Active 清 0、记 'W'。
// Active 为 0 什么都不做（幂等，Stop 与 Remove 都调）。dxgkrnl 不与 TDR 两 DDI 并发调 Stop/Remove。HwGate 只在
// ResetFromTimeout 内持有，这里不访问它。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL)
VOID
RkgTdrAbandon (_In_ PGPU_DEVICE Dev, _In_ PCSTR Why)
{
    PRKG_ENGINE Eng;

    if (Dev == NULL || Dev->Eng == NULL) {
        return;
    }
    Eng = RkgEng(Dev);
    if (Eng->Tdr.Active == 0) {
        return;
    }
    if (Eng->Tdr.SavedState == RKGPU_ENGINE_READY) {
        if (InterlockedCompareExchange(&Eng->State, RKGPU_ENGINE_LOST, RKGPU_ENGINE_RESETTING) == RKGPU_ENGINE_RESETTING) {
            Eng->LastResetReason = Eng->Tdr.Reason;    /* 判死引发的 TDR 用 FaultReason，同 RestartFromTimeout ⑧ */
            GpuLog('W', "tdr: engine marked LOST (was reset by ResetFromTimeout, never restarted)");
        }
    }
    /* 与 RestartFromTimeout 同口径——TDR 状态收回时一并清判死（引擎已 LOST / 被 Stop 收走） */
    if (InterlockedExchange(&Eng->Faulted, 0) != 0) {
        GpuLog('I', "tdr: engine fault flag cleared by RkgTdrAbandon (%s)", Why);
    }
    /* 清理期没有等到 RestartFromTimeout 也要把这一轮的系统上下文提交与上报收口：0 笔那一档说明系统那条命令没交到驱动，
       有提交而没送出去那一档说明完成被压住了。放清 Tdr.Active 之前（合计按 Tdr.T0 认轮次）。 */
    RkgHwqTdrRoundSummary(Dev, Why);
    InterlockedExchange(&Eng->Tdr.Active, 0);
    /* TDR 没有 RestartFromTimeout，退役表里的项（含 TDR 期间扣住的分页包）不会由 Restart 的 RkgRetireTdrRestart
       清掉；系统在停用/拆除时已把全部 fence 当成完成，这里不补报、只释放（submit.c RkgRetireTdrAbandon）。 */
    RkgRetireTdrAbandon(Dev);
    GpuLog('W', "tdr: %s while a TDR is still active (stage %u, %llu us since ResetFromTimeout, no RestartFromTimeout): "
           "engine %ld, TDR state cleared before teardown", Why, Eng->Tdr.Stage, GpuNowUs() - Eng->Tdr.T0, Eng->State);
    GpuLogPersistIfOpen();
}

// =====================================================================================================================
// 7. 其余 DDI：调试信息、引擎状态、单引擎复位、节点元数据、子设备查询、调频校准、历史缓冲、稳定电源状态、虚拟机数据、
//    QueryInterface、I2C 与取消命令
// =====================================================================================================================

/* d3dkmddi.h 的 DXGKDDI_COLLECTDBGINFO。环形日志尾 min(BufferSize, 16 KiB) + BucketingKey；不分配。
   本 DDI 可能在 DISPATCH 调用（一次蓝屏的现象如此判断，两次开发板实测都在 PASSIVE，未证实）。因此按最坏情况处理：
   pBuffer 是分页内存，日志环读要拿自旋锁（log.c mLock，IRQL 提到 DISPATCH），锁下写分页 pBuffer 就是 0xD1。
   只有 PASSIVE 才拷日志：锁下先拷进非分页暂存区 Dev->DbgInfoStage（16 KiB，device.c StartDevice 分配），
   放锁后 RtlCopyMemory 到 pBuffer；> PASSIVE 只填扩展、不访问 pBuffer，打一条 'I'。
   暂存区加忙标志（Eng->DbgInfoBusy）——零级 DDI 可并发进入，忙的那一次跳过拷贝。
   本体在 RkgCollectDbgInfoBody，两版入口（第一版与 3.2 的第二版）共用；第二版另读 TDR 载荷记日志。 */
static NTSTATUS
RkgCollectDbgInfoBody (PGPU_DEVICE Dev, DXGKARG_COLLECTDBGINFO_EXT *Ext, VOID *Buf, SIZE_T BufSize)
{
    ULONG64     Total;
    ULONG64     From;
    ULONG64     Dropped;
    ULONG       Want;
    ULONG       Copied = 0;
    KIRQL       Irql;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Ext != NULL) {
        Ext->BucketingKey = (Dev->Eng != NULL) ? RkgEng(Dev)->LastResetReason : 0;
        Ext->CurrentDmaBufferOffset = 0;              /* 无线性 DMA 缓冲执行概念 */
    }
    Irql = KeGetCurrentIrql();
    if (Irql > PASSIVE_LEVEL) {
        GpuLog('I', "ddi: CollectDbgInfo at irql %u: log not copied (paged pBuffer)", (ULONG)Irql);
        return STATUS_SUCCESS;
    }
    if (Buf == NULL || BufSize == 0 || Dev->DbgInfoStage == NULL) {
        return STATUS_SUCCESS;
    }
    /* 报了 SupportPerEngineTDR 就要支持零级同步，本 DDI 可与其他零级调用同时进入。暂存区只有一份，忙时不拷——
       两次拷贝交错会让系统拿到半新半旧的日志。忙标志用 Interlocked 维护：不拿锁、不分配、任意 IRQL 都安全。 */
    if (Dev->Eng != NULL && InterlockedCompareExchange(&Dev->Eng->DbgInfoBusy, 1, 0) != 0) {
        GpuLog('I', "ddi: CollectDbgInfo re-entered: staging buffer busy, log not copied");
        return STATUS_SUCCESS;
    }
    Want = (ULONG)min(BufSize, (SIZE_T)(16u * 1024));
    Total = GpuLogTotal();
    From = (Total > Want) ? Total - Want : 0;
    GpuLogRead(&From, Dev->DbgInfoStage, Want, &Copied, &Dropped);       /* 锁下只写非分页暂存区 */
    RtlCopyMemory(Buf, Dev->DbgInfoStage, Copied);                       /* 已回到 PASSIVE：写分页 pBuffer 合法 */
    if (Dev->Eng != NULL) {
        InterlockedExchange(&Dev->Eng->DbgInfoBusy, 0);
    }
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_COLLECTDBGINFO（PASSIVE）。第一版入口：计数后交给 RkgCollectDbgInfoBody。 */
NTSTATUS APIENTRY RkgDxgkCollectDbgInfo(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_COLLECTDBGINFO pCollectDbgInfo)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_COLLECTDBGINFO);                 /* 每个入口先计数 */
    if (pCollectDbgInfo == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    return RkgCollectDbgInfoBody(Dev, pCollectDbgInfo->pExtension, pCollectDbgInfo->pBuffer, pCollectDbgInfo->BufferSize);
}

#if RKG_DDI_LEVEL >= 32
/* 3.2 的第二版入口 [SDK: shared/d3dkmddi.h 的 DXGKARG_COLLECTDBGINFO2 与 DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT；
   槽位见 km/dispmprt.h 的 DRIVER_INITIALIZATION_DATA]。载荷里的 NodeOrdinal、
   EngineOrdinal、两个 fence 与两个计数都是 [in]：系统填，驱动只读；只有 hContext 是 [out]。本入口按 TdrPayloadSize 校验后
   读出系统给的值记日志，不写这些 [in] 字段；hContext 置 NULL（硬件调度下由系统按进度栅栏判哪个上下文超时，驱动不能可靠判断）。
   2.9 与 3.0 级别没有这一版入口与载荷，也不会有这条日志。 */
NTSTATUS APIENTRY RkgDxgkCollectDbgInfo2(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_COLLECTDBGINFO2 pCollectDbgInfo2)
{
    PGPU_DEVICE                       Dev = (PGPU_DEVICE)hAdapter;
    PRKG_ENGINE                       Eng;
    RKG_HWQ_TDR_PLAN                  Plan;
    DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT  *P;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_COLLECTDBGINFO);                 /* 与第一版同一个计数（同一族 DDI 的两版入口） */
    if (pCollectDbgInfo2 == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Eng = RkgEng(Dev);
    /* 只在引擎声明了硬件调度、TDR 类型是引擎超时、系统给了载荷时读；其余情形与第一版相同，不访问载荷。 */
    if (Eng == NULL || Eng->HwSchActive == 0 || pCollectDbgInfo2->TdrType != DXGK_TDR_TYPE_ENGINE_TIMEOUT ||
        pCollectDbgInfo2->TdrPayload == NULL) {
        return RkgCollectDbgInfoBody(Dev, pCollectDbgInfo2->pExtension, pCollectDbgInfo2->pBuffer, pCollectDbgInfo2->BufferSize);
    }
    if (pCollectDbgInfo2->TdrPayloadSize < (UINT)sizeof(DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT)) {
        GpuLog('W', "ddi: CollectDbgInfo2 TDR payload: size %u < %u, not read (TdrType %u)",
               pCollectDbgInfo2->TdrPayloadSize, (UINT)sizeof(DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT),
               (UINT)pCollectDbgInfo2->TdrType);
        return RkgCollectDbgInfoBody(Dev, pCollectDbgInfo2->pExtension, pCollectDbgInfo2->pBuffer, pCollectDbgInfo2->BufferSize);
    }
    P = (DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT *)pCollectDbgInfo2->TdrPayload;
    RtlZeroMemory(&Plan, sizeof(Plan));
    (VOID)RkgHwqTdrPlan(1u, (uint32_t)pCollectDbgInfo2->TdrType, pCollectDbgInfo2->TdrPayloadSize,
                        (uint32_t)sizeof(DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT), P->NumberOfPendingSuspendRequests,
                        P->NumberOfReadyInteractiveHwQueues, &Plan);
    if (Plan.Action == RKG_HWQ_TDR_FILL) {
        P->hContext = NULL;                            /* [out] 唯一由驱动写的字段：判不出是哪个上下文 */
        GpuLog('I', "ddi: CollectDbgInfo2 TDR payload: OS reported %u pending suspend request(s), %u ready interactive hw "
               "queue(s), node %u engine %u, completed fence %llu, submitted fence %llu; hContext left NULL (%s)",
               Plan.PendingSuspends, Plan.ReadyQueues, P->NodeOrdinal, P->EngineOrdinal,
               P->LastHwCompletedFenceId, P->LastHwSubmittedFenceId,
               (P->NodeOrdinal == 0u) ? "hardware scheduling"
                                      : "software-scheduled video node under mixed scheduling");
    }
    return RkgCollectDbgInfoBody(Dev, pCollectDbgInfo2->pExtension, pCollectDbgInfo2->pBuffer, pCollectDbgInfo2->BufferSize);
}
#endif

/* d3dkmddi.h 的 DXGKDDI_QUERYDEPENDENTENGINEGROUP。一行；单节点，复位节点 0 只影响自己。
   掩码按节点序回答——节点 0 为 0x1、节点 n 为 1 << n（video_calc.h 的 RkgVidDepGroupMask）。
   节点各成一组，一个视频节点的复位不牵动 3D 与别的视频节点，见 docs/video/engine/engine-reset/design.md */
NTSTATUS APIENTRY RkgDxgkQueryDependentEngineGroup(IN_CONST_HANDLE hAdapter, INOUT_DXGKARG_QUERYDEPENDENTENGINEGROUP pQueryDependentEngineGroup)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    ULONG       Nodes;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_QUERYDEPENDENTENGINEGROUP);                 /* 每个入口先计数 */
    if (pQueryDependentEngineGroup == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Nodes = RkgVidNodes(Dev);
    if (RkgVidNodeExists(pQueryDependentEngineGroup->NodeOrdinal, Nodes) == 0u) {
        return RkgVidNodeRefuse(Dev, Nodes, pQueryDependentEngineGroup->NodeOrdinal, "QueryDependentEngineGroup");
    }
    pQueryDependentEngineGroup->DependentNodeOrdinalMask =
        RkgVidDepGroupMask(RkgVidNodeTableGet(Dev), pQueryDependentEngineGroup->NodeOrdinal);
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_QUERYENGINESTATUS。引擎不在跑或没有未完成作业时恒返返回 Responsive = 1；
   在槽队列有未完成作业、最老的进展距今超过 JobTimeoutMs 时返回 0（'W'），依据 RKG_QUEUE.LastProgress。
   引擎 Faulted（内部触发已判死）时恒返回 0——VidSch 拿到"无进展"才会把 TDR 走到底。
   视频节点（解码与编码）的回答见 RkgVidEngineStatus（不查 GPU 固件）。单元的"在运行"标志、引擎号与
   复位状态都按节点表取：节点序 2 可能是 AV1，也可能是编码核 */
NTSTATUS APIENTRY RkgDxgkQueryEngineStatus(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_QUERYENGINESTATUS pQueryEngineStatus)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    BOOLEAN     Responsive = TRUE;
    ULONG       StallMs = 0;
    ULONG       Nodes;
    RKG_VID_ENG Vid;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_QUERYENGINESTATUS);                 /* 每个入口先计数 */
    if (pQueryEngineStatus == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Nodes = RkgVidNodes(Dev);
    if (RkgVidNodeExists(pQueryEngineStatus->NodeOrdinal, Nodes) == 0u) {
        return RkgVidNodeRefuse(Dev, Nodes, pQueryEngineStatus->NodeOrdinal, "QueryEngineStatus");
    }
    {
        const RKG_VID_NODE_TABLE *T = RkgVidNodeTableGet(Dev);
        UINT                      Unit = (UINT)RkgVidNodeUnit(T, pQueryEngineStatus->NodeOrdinal);
        UINT                      EngIx = (UINT)RkgVidJobEngineOfNode(T, pQueryEngineStatus->NodeOrdinal);
        const RKG_VID_ENG_SYS    *Sys = RkgVidEngSysOr(RkgVidEngSys((ULONG)EngIx));

        if (Unit != RKG_VID_NODE_UNIT_NONE) {
            /* 视频节点：视频单元没有运行固件，无法 ping，因此不按 ping 判，按两件事判（docs\video\engine\engine-reset\
               reference.md 第 3 节）：复位进行中报不响应（只在复位的这一小段时间里成立），其余时候报响应——长期报不响应
               会让系统做整卡恢复，而视频是可选功能。StallMs 只在"该引擎在运行且队首有作业在执行"时非 0，取那个作业
               已执行的毫秒数。编码节点取它的队首作业已执行的毫秒数。
               两引擎节点的回答按节点（系统只看节点的一个引擎序 0）：节点的任一引擎复位进行中时报不响应，StallMs 取
               两个引擎执行中作业的较大者；单引擎节点与起点同一取值（RkgVidMcNodeQuery，video_calc.h） */
            BOOLEAN  Running = FALSE;
            uint32_t Stall = 0u;
            uint32_t Active;
            uint32_t Eng[2];
            uint32_t EngN = 0u;
            uint32_t R[2] = { 0u, 0u };
            uint32_t S[2] = { 0u, 0u };
            uint32_t I;
            uint32_t Reset;

            if (EngIx < (UINT)RKG_VID_ENGINE_COUNT) {
                EngN = RkgVidMcNodeResetEngines(RkgVidNodeEngines(T, pQueryEngineStatus->NodeOrdinal),
                                                (uint32_t)EngIx, Eng);
                for (I = 0u; I < EngN; I++) {
                    if (Eng[I] < (uint32_t)RKG_VID_ENGINE_COUNT) {
                        S[I] = (uint32_t)RkgVidJobElapsedMsOf(Dev, (ULONG)Eng[I]);
                        R[I] = RkgVidResettingOf(Dev, (ULONG)Eng[I]) ? 1u : 0u;
                    }
                }
            }
            Reset = RkgVidMcNodeQuery(R, S, &Stall);
            Active = (Stall != 0u) ? 1u : 0u;
            /* "在运行"取本引擎单元的标志，行里的编解码字样与单元段取引擎描述（vdec.c），不按单元号分支。节点由运行时
               电源关着（RtpmOff）时节点仍受理提交、作业排队等 F0：状态按"在运行"回答，StallMs 不会非 0（作业没有启动） */
            Running = (RkgVidEngRunning(Dev, (ULONG)EngIx) != FALSE ||
                       (EngIx < (UINT)RKG_VID_ENGINE_COUNT &&
                        InterlockedCompareExchange(&Dev->Vid.Eng[EngIx].RtpmOff, 0, 0) != 0)) ? TRUE : FALSE;
            (VOID)RkgVidEngineStatus((Running != FALSE) ? 1u : 0u, Active, Stall, Reset, &Vid);
            pQueryEngineStatus->EngineStatus.Value = 0;
            pQueryEngineStatus->EngineStatus.Responsive = (UINT)Vid.Responsive;
            GpuLog('I', "ddi: QueryEngineStatus node %u engine %u (video %s, node %u%s%s): responsive %u, stall %u ms; "
                   "the video unit runs no firmware (no ping), the job queue reports the running job",
                   pQueryEngineStatus->NodeOrdinal, pQueryEngineStatus->EngineOrdinal, Sys->Kind,
                   pQueryEngineStatus->NodeOrdinal, RkgVidEngStatusUnitSep(Sys), RkgVidEngStatusUnitText(Sys, Unit),
                   Vid.Responsive, Vid.StallMs);
            return STATUS_SUCCESS;
        }
    }
    if (Dev->Eng != NULL && Dev->Eng->State != RKGPU_ENGINE_OFF) {
        Responsive = RkgSchedEngineResponsive(Dev->Eng, &StallMs);
        if (Dev->Eng->Faulted != 0) {
            Responsive = FALSE;                       /* 判死的引擎不响应（StallMs 保持启发式的值，只进日志） */
        }
    }
    pQueryEngineStatus->EngineStatus.Value = 0;
    pQueryEngineStatus->EngineStatus.Responsive = Responsive ? 1 : 0;
    GpuLog(Responsive ? 'I' : 'W', "ddi: QueryEngineStatus node %u engine %u: responsive %u (oldest in-flight queue idle %lu ms, job "
           "timeout %u ms%s)", pQueryEngineStatus->NodeOrdinal, pQueryEngineStatus->EngineOrdinal, (ULONG)Responsive, StallMs,
           (Dev->Eng != NULL) ? Dev->Eng->JobTimeoutMs : 0,
           (Dev->Eng != NULL && Dev->Eng->Faulted != 0) ? ", engine faulted" : "");
    return STATUS_SUCCESS;
}

/* 单引擎复位。开关 Parameters\EngineReset 为 0（或没有引擎）时只记一行日志、返返回 STATUS_UNSUCCESSFUL。
   开关开时按 docs/kmd/recovery/engine-reset/design.md 第 2 节的 1～11 步做：
   不拿 CtlLock、不置 RESETTING、不跨 DDI 持锁；锁序 HwGate 独占 → SchedLock → RetireLock。
   判定用 RkgErPlan（快照数组有界，超了返回失败），受害组用本文件的助手，清表用 RkgRetireEngineReset。 */
#define RKG_ER_ENTRY_CAP     64u     // 退役表项 + 保留项的容量（系统给节点最多排 14 个包，64 留足余量）
#define RKG_ER_LIVE_CAP      128u    // Eng->WddmGroups 在册组编号的容量
#define RKG_ER_FAIL_SNAPSHOT 8u      // 本文件的条件：快照超过容量
#define RKG_ER_FAIL_ACK      9u      // 本文件的条件：受害组 TERMINATE 不 ack（group.c 已置判死）
#define RKG_ER_FAIL_HW       10u     // 本文件的条件：HwGate 之后硬件不可用
#define RKG_ER_FAIL_PING     11u     // 本文件的条件：PING 100 ms 不应答
#define RKG_ER_FAIL_KINDS    12u
// 本文件的条件接在 engreset.h 的 RKG_ER_RESULT 之后，两者共用 RkgErFailSeen 的下标，不能重号
C_ASSERT(RKG_ER_FAIL_SNAPSHOT == RKG_ER_FAIL_TOO_MANY + 1u);

static LONG RkgErFailSeen[RKG_ER_FAIL_KINDS];    // 每种失败是否已写过 'W'；之后只计数
static LONG RkgErFailTimes[RKG_ER_FAIL_KINDS];

// 失败的逐条日志。同一条件只写第一次，之后写 'D' 并带次数；条件与取值一起写，便于上板对账。
static VOID
RkgErFailLog (ULONG Node, ULONG Engine, ULONG Cond, PCSTR Fmt, ...)
{
    CHAR    Why[192];
    va_list Args;
    LONG    Nth;

    va_start(Args, Fmt);
    (VOID)RtlStringCchVPrintfA(Why, RTL_NUMBER_OF(Why), Fmt, Args);
    va_end(Args);
    if (Cond < RKG_ER_FAIL_KINDS && InterlockedCompareExchange(&RkgErFailSeen[Cond], 1, 0) == 0) {
        GpuLog('W', "tdr: ResetEngine node %u engine %u -> STATUS_UNSUCCESSFUL (%s): escalate to adapter reset", Node, Engine, Why);
        return;
    }
    if (Cond < RKG_ER_FAIL_KINDS) {
        Nth = InterlockedIncrement(&RkgErFailTimes[Cond]) + 1;
        GpuLog('D', "tdr: ResetEngine node %u engine %u -> STATUS_UNSUCCESSFUL (%s): same condition, occurrence #%ld", Node, Engine, Why,
               Nth);
        return;
    }
    GpuLog('W', "tdr: ResetEngine node %u engine %u -> STATUS_UNSUCCESSFUL (%s): escalate to adapter reset", Node, Engine, Why);
}

// 与 RkgErPlan 同一口径数受害组：在册、有渲染项、同组只算一次。RkgErPlan 遇到超容量会把 VictimCount 清 0，
// 失败日志用这里另算的数写出实际值（项数有上限，O(n²) 最多 64×64）。
static ULONG
RkgErCountVictimCandidates (const RKG_ER_INPUT *In)
{
    ULONG i, j, Count = 0;

    for (i = 0; i < In->EntryCount; i++) {
        uint32_t Group = In->Entries[i].Group;
        BOOLEAN  Live = FALSE;
        BOOLEAN  Seen = FALSE;

        if (In->Entries[i].Type != RKG_ER_ENTRY_RENDER || Group == 0) {
            continue;
        }
        for (j = 0; j < In->LiveCount; j++) {
            if (In->LiveGroups[j] == Group) {
                Live = TRUE;
                break;
            }
        }
        if (!Live) {
            continue;
        }
        for (j = 0; j < i; j++) {
            if (In->Entries[j].Type == RKG_ER_ENTRY_RENDER && In->Entries[j].Group == Group) {
                Seen = TRUE;
                break;
            }
        }
        if (!Seen) {
            Count++;
        }
    }
    return Count;
}

/* "没有未完成包"连续答过几次（规则见 engreset.h 的 RKG_ER_NOTHING_STREAK_MAX）。模块级：驱动只管一块 GPU，
   一个引擎一个节点；收到新作业、或这次复位真的终止了组时清 0。 */
static volatile LONG RkgErNothingStreak;

_Use_decl_annotations_
VOID
RkgErNothingStreakReset (VOID)
{
    InterlockedExchange(&RkgErNothingStreak, 0);
}

/* d3dkmddi.h 的 DXGKDDI_RESETENGINE。PASSIVE：系统保证本 DDI 不与 SubmitCommand / PreemptCommand / BuildPagingBuffer 并发。
   1～11 步在本函数，ResetEngine 与硬件调度的 ResetHwEngine 共用同一段（CSG 请求、锁序与
   超时只有一套）。调用方先计数、再核句柄；LastAborted / Vic / VicCount 都可空。
   按 RkgErPlan 结果写日志的两个 switch 不写 default：本函数内 C4062 按错误处理，RKG_ER_RESULT 增删一项而这里漏写分支时
   编译不过。 */
#pragma warning(push)
#pragma warning(error: 4062)
_Use_decl_annotations_
NTSTATUS
RkgErRunReset (PGPU_DEVICE Dev, ULONG Node, ULONG Engine, PULONG LastAborted, RKG_ER_VICTIM_OUT *Vic, ULONG VicCap,
               PULONG VicCount)
{
    PRKG_ENGINE  Eng;
    RKG_ER_INPUT In;
    RKG_ER_PLAN  Plan;
    RKG_ER_ENTRY Entries[RKG_ER_ENTRY_CAP];
    ULONG        LiveGroups[RKG_ER_LIVE_CAP];
    PLIST_ENTRY  E;
    ULONG        EntryCount = 0;
    ULONG        HeldEntries = 0;
    ULONG        PagingEntries = 0;
    ULONG        LiveCount = 0;
    ULONG        VictimCandidates = 0;
    ULONG        Done = 0;
    ULONG        HeldPaging;
    ULONG        HwInFlight = 0;                 /* 补进快照的硬件调度未完成组数 */
    ULONG        PendGroups = 0;                 /* 带 PendInvalidate 的驱动已杀主因组数 */
    ULONG        q;
    ULONG64      T0;
    LONG         AckFailSlot = -1;
    KIRQL        Irql;
    BOOLEAN      SnapshotFull = FALSE;
    BOOLEAN      PendCulprit = FALSE;
    BOOLEAN      OtherBad = FALSE;

    if (VicCount != NULL) {
        *VicCount = 0;
    }
    if (Dev == NULL) {
        return STATUS_UNSUCCESSFUL;
    }
    /* 视频节点（节点表里有单元的节点）的系统复位按节点表取主引擎，走 vdec.c 的
       RkgVidRecoverEngine——单引擎节点只清这个引擎的队列、复位这个单元；两引擎节点（vdec1 在运行）复位节点的全部
       引擎（引擎号小的先，不在运行的那个只清队列），3D 节点与别的视频节点的作业、组、状态与排队不受影响。
       恒返返回 STATUS_SUCCESS（返回失败会让系统做整卡恢复），复位失败时它把那个单元标为失效。LastAbortedFenceId 取各引擎
       最后中止的栅栏号与节点最后上报完成值的最大（不小于最后完成值、不大于最后提交值，避免 0x119）。 */
    if (RkgVidNodeUnit(RkgVidNodeTableGet(Dev), (UINT32)Node) != RKG_VID_NODE_UNIT_NONE) {
        const RKG_VID_NODE_TABLE *T = RkgVidNodeTableGet(Dev);
        ULONG    VidAborted = 0;
        uint32_t VidEng = RkgVidJobEngineOfNode(T, (uint32_t)Node);
        uint32_t VidUnit = RkgVidNodeUnit(T, (UINT32)Node);
        uint32_t Engs[2];
        uint32_t N;
        uint32_t I;
        LONG     JobsAborted = 0;
        LONG     Resets = 0;

        (VOID)RkgVidRecoverEngine(Dev, (ULONG)VidEng, RKG_VID_RST_WHY_SYSTEM, &VidAborted);
        if (LastAborted != NULL) {
            *LastAborted = VidAborted;
        }
        /* 两引擎节点的这两次复位对节点的每个引擎各做一次：计数按节点表里的引擎集合求和，与这次实际动的引擎一致
           （RkgVidMcNodeResetEngines 给出按引擎号排序的集合，单引擎节点只有主引擎） */
        N = RkgVidMcNodeResetEngines(RkgVidNodeEngines(T, (uint32_t)Node), VidEng, Engs);
        for (I = 0; I < N; I++) {
            if (Engs[I] < RKG_VID_ENGINE_COUNT) {
                JobsAborted += InterlockedCompareExchange(&Dev->Vid.Eng[Engs[I]].VidJobAborted, 0, 0);
                Resets += InterlockedCompareExchange(&Dev->Vid.Eng[Engs[I]].VidRecover, 0, 0);
            }
        }
        GpuLog('W', "tdr: ResetEngine node %u (video %s, %s): last aborted fence %u, %ld job(s) aborted so far, "
               "%ld video engine reset(s)", Node, RkgVidEngSysOr(RkgVidEngSys((ULONG)VidEng))->Kind,
               RkgVidJobUnitName(VidUnit), VidAborted, JobsAborted, Resets);
        RkgEtwResetEngine(Node, STATUS_SUCCESS);
        return STATUS_SUCCESS;
    }

    Eng = Dev->Eng;
    /* 开关关（或引擎还没有上下文）：只记一行日志、返回失败。 */
    if (Eng == NULL || Eng->EngineReset == 0) {
        GpuLog('W', "tdr: ResetEngine node %u engine %u -> STATUS_UNSUCCESSFUL (escalate to adapter reset)", Node, Engine);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    T0 = GpuNowUs();

    /* 第 2 步：不拿锁先查开关、READY、判死、整卡 TDR。用同一个判定函数，输入只留这四项的取值与两个 fence；距上次
       成功的复位多久不查（单引擎复位不设最小间隔）。快照此时为空，分页与受害组超容两种结果到不了这里，分支按原样写。 */
    RtlZeroMemory(&In, sizeof(In));
    In.Enabled = Eng->EngineReset;
    In.Ready = (Eng->State == RKGPU_ENGINE_READY) ? 1u : 0u;
    In.TdrActive = (Eng->Tdr.Active != 0) ? 1u : 0u;
    In.Faulted = (Eng->Faulted != 0) ? 1u : 0u;
    In.FaultReason = Eng->FaultReason;
    In.Completed = (uint32_t)InterlockedCompareExchange(&Dev->LastCompletedFenceId, 0, 0);
    In.Submitted = (uint32_t)InterlockedCompareExchange(&Dev->LastSubmittedFenceId, 0, 0);
    In.NothingStreak = (uint32_t)InterlockedCompareExchange(&RkgErNothingStreak, 0, 0);
    (VOID)RkgErPlan(&In, &Plan);
    switch ((RKG_ER_RESULT)Plan.Result) {
    case RKG_ER_OK:
    case RKG_ER_OK_NOTHING:
        break;
    case RKG_ER_FAIL_OFF:
        RkgErFailLog(Node, Engine, Plan.Result, "field EngineReset is %u", In.Enabled);
        break;
    case RKG_ER_FAIL_STATE:
        RkgErFailLog(Node, Engine, Plan.Result, "engine state %ld, HwState %s", Eng->State, GpuStateName(Dev->HwState));
        break;
    case RKG_ER_FAIL_FAULTED:
        RkgErFailLog(Node, Engine, Plan.Result, "engine faulted (reason %u)", Plan.FaultReason);
        break;
    case RKG_ER_FAIL_TDR:
        RkgErFailLog(Node, Engine, Plan.Result, "field Tdr.Active is %ld", Eng->Tdr.Active);
        break;
    case RKG_ER_FAIL_PAGING:
        RkgErFailLog(Node, Engine, Plan.Result, "paging outstanding (held or untracked %u)", In.HeldPaging);
        break;
    case RKG_ER_FAIL_TOO_MANY:
        RkgErFailLog(Node, Engine, Plan.Result, "victim groups over capacity (cap %u)", RKG_ER_MAX_VICTIMS);
        break;
    case RKG_ER_FAIL_STUCK:
        RkgErFailLog(Node, Engine, Plan.Result, "nothing outstanding answered %u time(s) in a row with no new submission "
                     "and no group terminated (cap %u); the OS still times this node out, so the work it waits for is not "
                     "in the driver's tables", In.NothingStreak, RKG_ER_NOTHING_STREAK_MAX);
        break;
    }
    if (!RkgErSucceeded(Plan.Result)) {
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }

    /* 第 3 步：HwGate 独占。调度线程的硬件段、绑槽与中途抢占都拿共享，此后都停在门外。 */
    RkgHwGateExclusive(Eng);

    /* 第 4 步：拿锁后再查一次，然后 PING 固件一次（100 ms）。 */
    if (Eng->State != RKGPU_ENGINE_READY) {
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_STATE, "engine state %ld after HwGate, HwState %s", Eng->State,
                     GpuStateName(Dev->HwState));
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    if (!RkgSchedHwOk(Eng)) {
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_HW, "hardware not usable after HwGate (HwOn %u, HwState %s, IfaceReady %u)",
                     Dev->HwOn, GpuStateName(Dev->HwState), Dev->Fw.IfaceReady);
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    if (Eng->Faulted != 0) {
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_FAULTED, "engine faulted after HwGate (reason %u)", Eng->FaultReason);
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    if (Eng->Tdr.Active != 0) {
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_TDR, "field Tdr.Active is %ld after HwGate", Eng->Tdr.Active);
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    {
        NTSTATUS Ping = GpuIfacePing(Dev, GPU_TIMEOUT_PING_MS);

        if (!NT_SUCCESS(Ping)) {
            RkgErFailLog(Node, Engine, RKG_ER_FAIL_PING, "firmware PING failed (0x%08x, timeout %u ms)", Ping, GPU_TIMEOUT_PING_MS);
            RkgHwGateRelease(Eng);
            RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
            return STATUS_UNSUCCESSFUL;
        }
    }

    /* 第 5 步：SchedLock → RetireLock 取快照。退役表项在前、各组的保留项在后；在册组编号单列一张表。
       快照越界时宁可返回失败：少终止一个组比多返回一次失败代价大。 */
    RkgLockAcquire(&Eng->SchedLock);
    KeAcquireSpinLock(&Eng->RetireLock, &Irql);
    In.Completed = (uint32_t)InterlockedCompareExchange(&Dev->LastCompletedFenceId, 0, 0);
    In.Submitted = (uint32_t)InterlockedCompareExchange(&Dev->LastSubmittedFenceId, 0, 0);
    HeldPaging = Eng->HeldPagingCount + (Eng->SuspendResetUntrackedPaging ? 1u : 0u);
    for (E = Eng->RetireList.Flink; E != &Eng->RetireList; E = E->Flink) {
        PRKG_FENCE_TRACK T = CONTAINING_RECORD(E, RKG_FENCE_TRACK, Link);

        if (EntryCount == RKG_ER_ENTRY_CAP) {
            SnapshotFull = TRUE;
            break;
        }
        Entries[EntryCount].Fence = T->FenceId;
        Entries[EntryCount].Type = T->PagingPkt ? RKG_ER_ENTRY_PAGING : (T->Paging ? RKG_ER_ENTRY_NULL : RKG_ER_ENTRY_RENDER);
        Entries[EntryCount].Group = T->Paging ? 0u : T->GroupHandle;
        if (Entries[EntryCount].Type == RKG_ER_ENTRY_PAGING) {
            PagingEntries++;
        }
        EntryCount++;
    }
    for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups && !SnapshotFull; E = E->Flink) {
        RKG_GROUP  *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
        PLIST_ENTRY H;

        if (LiveCount == RKG_ER_LIVE_CAP) {
            SnapshotFull = TRUE;
            break;
        }
        LiveGroups[LiveCount++] = G->Handle;
        /* 入口时已有驱动先杀、带 PendInvalidate 等本次作废的主因组，或其余组里有 Timedout/Fatal/FatalQueues。
           前者且其余组都健康、硬件固件也健康（已过第 4 步 PING）时只作废待作废主因组，正常排队组不连坐。 */
        if (G->State != RKG_GROUP_DEAD) {
            if (G->PendInvalidate != 0) {
                PendCulprit = TRUE;
                PendGroups++;
            } else if (RkgErCulpritMark(G->Timedout ? 1u : 0u, G->Fatal ? 1u : 0u, G->FatalQueues, 0u) != 0) {
                OtherBad = TRUE;
            }
        }
        for (H = G->HeldList.Flink; H != &G->HeldList; H = H->Flink) {
            PRKG_FENCE_TRACK T = CONTAINING_RECORD(H, RKG_FENCE_TRACK, Link);

            if (EntryCount == RKG_ER_ENTRY_CAP) {
                SnapshotFull = TRUE;
                break;
            }
            Entries[EntryCount].Fence = T->FenceId;
            Entries[EntryCount].Type = RKG_ER_ENTRY_RENDER;      // HeldList 只收普通提交；保留的分页包在 Eng->HeldPaging
            Entries[EntryCount].Group = G->Handle;
            EntryCount++;
            HeldEntries++;
        }
        /* 硬件调度下硬件队列的作业不在退役表里，按组把"有未完成作业"补成一项，供受害组判定。
           只有 HwSch = 1 才补：软件调度的未完成作业已经在退役表或保留表里。 */
        if (Eng->HwSchActive != 0) {
            BOOLEAN InFlight = FALSE;

            for (q = 0; q < G->QueueCount; q++) {
                if (G->Queues[q] != NULL && !IsListEmpty(&G->Queues[q]->InFlight)) {
                    InFlight = TRUE;
                    break;
                }
            }
            if (InFlight) {
                if (EntryCount == RKG_ER_ENTRY_CAP) {
                    SnapshotFull = TRUE;
                    break;
                }
                Entries[EntryCount].Fence = 0;                 /* 硬件队列的作业没有 SubmissionFenceId */
                Entries[EntryCount].Type = RKG_ER_ENTRY_RENDER;
                Entries[EntryCount].Group = G->Handle;
                EntryCount++;
                HwInFlight++;
            }
        }
    }
    KeReleaseSpinLock(&Eng->RetireLock, Irql);
    /* 一次性探针（定因后删）：受害组还没被终止，把每条在飞队列的进展年龄、在途 seqno、环的取出/写入点与
       CS 阻塞原因写进内核日志。系统 TDR 比驱动的作业超时早到 20～56 ms（上板读数），submit.c 的 job
       timeout diag 一次都来不及写，卡在哪一片在驱动侧没有任何记录。持 SchedLock 调，只读不写、不发请求。 */
    RkgJtDiagDumpLocked(Eng, "ResetEngine (OS TDR)");
    In.EntryCount = EntryCount;
    In.HwInFlight = HwInFlight;
    In.Entries = Entries;
    In.LiveCount = LiveCount;
    In.LiveGroups = (const uint32_t *)LiveGroups;
    In.HeldPaging = HeldPaging;

    if (SnapshotFull) {
        RkgLockRelease(&Eng->SchedLock);
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_SNAPSHOT,
                     "snapshot over capacity (entries %u + held %u of %u, live groups %u of %u)", EntryCount, HeldEntries,
                     RKG_ER_ENTRY_CAP, LiveCount, RKG_ER_LIVE_CAP);
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }

    (VOID)RkgErPlan(&In, &Plan);
    if (!RkgErSucceeded(Plan.Result)) {
        RkgLockRelease(&Eng->SchedLock);
        VictimCandidates = (Plan.Result == RKG_ER_FAIL_TOO_MANY) ? RkgErCountVictimCandidates(&In) : 0;
        switch ((RKG_ER_RESULT)Plan.Result) {
        case RKG_ER_OK:
        case RKG_ER_OK_NOTHING:
            break;                                   // 返回成功的两种结果不进这个分支；列出是为了让编译器核对漏项
        case RKG_ER_FAIL_OFF:
            RkgErFailLog(Node, Engine, Plan.Result, "field EngineReset is %u with the snapshot held", In.Enabled);
            break;
        case RKG_ER_FAIL_STATE:
            RkgErFailLog(Node, Engine, Plan.Result, "engine state %ld with the snapshot held, HwState %s", Eng->State,
                         GpuStateName(Dev->HwState));
            break;
        case RKG_ER_FAIL_FAULTED:
            RkgErFailLog(Node, Engine, Plan.Result, "engine faulted with the snapshot held (reason %u)", Plan.FaultReason);
            break;
        case RKG_ER_FAIL_TDR:
            RkgErFailLog(Node, Engine, Plan.Result, "field Tdr.Active is %ld with the snapshot held", Eng->Tdr.Active);
            break;
        case RKG_ER_FAIL_PAGING:
            RkgErFailLog(Node, Engine, Plan.Result,
                         "paging outstanding with the snapshot held (retire table %u paging entr%s, held or untracked %u)",
                         PagingEntries, (PagingEntries == 1) ? "y" : "ies", HeldPaging);
            break;
        case RKG_ER_FAIL_TOO_MANY:
            RkgErFailLog(Node, Engine, Plan.Result,
                         "victim groups over capacity (distinct live groups with render entries %u, cap %u; field VictimCount "
                         "cleared to 0)", VictimCandidates, RKG_ER_MAX_VICTIMS);
            break;
        case RKG_ER_FAIL_STUCK:
            RkgErFailLog(Node, Engine, Plan.Result, "nothing outstanding answered %u time(s) in a row with the snapshot held "
                         "and no group to terminate (cap %u)", In.NothingStreak, RKG_ER_NOTHING_STREAK_MAX);
            break;
        }
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }

    /* ResetHwEngine 入口时已有带 PendInvalidate 的驱动已杀主因组，其余非待作废组都没有 Timedout/Fatal/
       FatalQueues，且硬件/固件健康（第 4 步已核 READY、HwOn、未判死、非 TDR、PING 通过；本段只在非自行复位分支）：
       正常排队组不送入终止与作废，只把 PendInvalidate 主因组留给 hwq.c 补齐作废，完成 GPU_ENGINE_TIMEOUT 闭环。
       复位核心照常返回成功、清退役表；VictimCount 清 0 让第 6 步不动任何组。 */
    if (Plan.Result == RKG_ER_OK && Vic != NULL &&
        RkgErPendOnly(PendCulprit ? 1u : 0u, OtherBad ? 1u : 0u, 1u) != 0) {
        GpuLog('W', "tdr: ResetEngine node %u: %lu PendInvalidate culprit group(s) killed earlier by the driver, firmware healthy "
               "and every other group healthy: %u normal in-flight victim(s) are kept running, only the killed group(s) are "
               "invalidated as culprits (collateral 0)", Node, PendGroups, Plan.VictimCount);
        Plan.VictimCount = 0;
    }

    /* 第 6 步或第 8 步：没有未完成包就不访问组；否则终止受害组（group.c 逐组打 W 行）。 */
    if (Plan.Result == RKG_ER_OK) {
        Done = RkgSchedTerminateVictimsLocked(Eng, (const ULONG *)Plan.Victims, Plan.VictimCount, &AckFailSlot, Vic, VicCap);
        if (AckFailSlot >= 0) {
            RkgLockRelease(&Eng->SchedLock);
            RkgErFailLog(Node, Engine, RKG_ER_FAIL_ACK,
                         "CSG %ld TERMINATE not acknowledged (field Ack, timeout 100 ms); engine faulted (reason %u)", AckFailSlot,
                         Eng->FaultReason);
            RkgHwGateRelease(Eng);
            RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
            return STATUS_UNSUCCESSFUL;
        }
    }

    /* 第 9 步：RetireLock 下清表、把最后完成置为最后提交、撤抢占并让代数加一。它自己取放 RetireLock。 */
    if (Plan.Result == RKG_ER_OK) {
        RkgRetireEngineReset(Dev, Plan.LastAborted);
    }

    /* 第 10 步：记原因 9、计数；放 SchedLock、放 HwGate，再唤醒调度线程。 */
    Eng->LastResetReason = RKGPU_RESET_ENGINE;
    if (RkgErCountsReset(Plan.Result, Done)) {
        /* 计数只算"成功并终止了受害组"的复位：走 OK_NOTHING 的第二次复位返回成功但不加，
           收了 0 组的复位同样不加（Done == 0）。 */
        InterlockedIncrement64(&Eng->EngineResetCount);
    }
    RkgLockRelease(&Eng->SchedLock);
    if (LastAborted != NULL) {
        *LastAborted = Plan.LastAborted;
    }
    if (VicCount != NULL) {
        *VicCount = Done;
    }

    /* 返回成功之前把快照的最后完成、最后提交写进日志，供 0x119 对账；计数写明不加的两种情形。 */
    GpuLog('I', "tdr: ResetEngine node %u: fences last completed %u, last submitted %u, last aborted %u, engine reset count %lld%s",
           Node, Plan.Completed, Plan.Submitted, Plan.LastAborted, Eng->EngineResetCount,
           (Plan.Result == RKG_ER_OK_NOTHING) ? " (unchanged, nothing outstanding)" :
           ((Done == 0) ? " (unchanged, no group terminated)" : ""));
    if (Plan.Result == RKG_ER_OK_NOTHING) {
        GpuLog('W', "tdr: ResetEngine node %u: nothing outstanding (fence %u): last aborted = last completed, no group touched", Node,
               Plan.LastAborted);
    } else {
        GpuLog('W', "tdr: ResetEngine node %u: done in %llu us: %lu group(s) terminated, last aborted fence %u (completed %u), "
               "firmware kept running", Node, GpuNowUs() - T0, Done, Plan.LastAborted, Plan.Completed);
    }
    /* 连续计数：这一笔答"没有未完成包"就加一，终止了组或答了别的就清 0。新提交到来时由提交类 DDI 清 0
       （RkgErNothingStreakReset）。只在这里加一次：上面的早查与这里的判定是同一次 DDI 调用。 */
    if (Plan.Result == RKG_ER_OK_NOTHING) {
        (VOID)InterlockedIncrement(&RkgErNothingStreak);
    } else {
        InterlockedExchange(&RkgErNothingStreak, 0);
    }
    RkgHwGateRelease(Eng);
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);
    RkgEtwResetEngine(Node, STATUS_SUCCESS);
    return STATUS_SUCCESS;
}
#pragma warning(pop)

/* d3dkmddi.h 的 DXGKDDI_RESETENGINE（PASSIVE）。单引擎复位的 DDI 入口：计数后交给 RkgErRunReset；
   硬件上下文与硬件队列在 HwSch = 1 时另由 ResetHwEngine 走同一段。 */
NTSTATUS APIENTRY RkgDxgkResetEngine(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_RESETENGINE pResetEngine)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    ULONG       LastAborted;
    NTSTATUS    St;

    if (Dev == NULL) {
        return STATUS_UNSUCCESSFUL;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_RESETENGINE);
    LastAborted = (pResetEngine != NULL) ? (ULONG)pResetEngine->LastAbortedFenceId : 0u;
    St = RkgErRunReset(Dev, (pResetEngine != NULL) ? pResetEngine->NodeOrdinal : 0,
                       (pResetEngine != NULL) ? pResetEngine->EngineOrdinal : 0, &LastAborted, NULL, 0, NULL);
    if (NT_SUCCESS(St) && pResetEngine != NULL) {
        pResetEngine->LastAbortedFenceId = (UINT)LastAborted;
    }
    return St;
}

/* 查询指定节点的引擎类型、显示名与调度属性（d3dkmddi.h 的 DXGKDDI_GETNODEMETADATA）；PASSIVE_LEVEL、无锁；
   成功返返回 STATUS_SUCCESS，入参为空、物理适配器序非 0 或节点序不在已报告节点内时返返回 STATUS_INVALID_PARAMETER。
   FriendlyName 对节点 0 与所有视频节点统一由 RkgVidNodeFriendlyNameWrite 按节点表填充，与启动日志共用同一份名字表；
   视频节点的三个调度标志位固定报告 0，避免系统为无硬件队列的视频节点创建硬件队列。 */
NTSTATUS APIENTRY RkgDxgkGetNodeMetadata(IN_CONST_HANDLE hAdapter, UINT NodeOrdinalAndAdapterIndex, OUT_PDXGKARG_GETNODEMETADATA pGetNodeMetadata)
{
    PGPU_DEVICE              Dev = (PGPU_DEVICE)hAdapter;
    const RKG_VID_NODE_TABLE *T;
    RKG_VID_NODE_META        M;
    ULONG                    NodeOrdinal;
    ULONG                    Nodes;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_GETNODEMETADATA);
    if (pGetNodeMetadata == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    NodeOrdinal = NodeOrdinalAndAdapterIndex & 0xFFFFu;
    if ((NodeOrdinalAndAdapterIndex >> 16) != 0) {
        return STATUS_INVALID_PARAMETER;
    }
    /* 节点序不在已报告的节点内时经同一处拒绝：首次出现写出对象、字段与取值，此后仅计数 */
    Nodes = RkgVidNodes(Dev);
    if (RkgVidNodeExists(NodeOrdinal, Nodes) == 0u) {
        return RkgVidNodeRefuse(Dev, Nodes, (UINT)NodeOrdinal, "GetNodeMetadata");
    }
    RtlZeroMemory(pGetNodeMetadata, sizeof(*pGetNodeMetadata));
    T = RkgVidNodeTableGet(Dev);
    (VOID)RkgVidNodeFriendlyNameWrite(T, (uint32_t)NodeOrdinal, pGetNodeMetadata->FriendlyName,
                                      (uint32_t)ARRAYSIZE(pGetNodeMetadata->FriendlyName));
    if (RkgVidNodeMetaVideo(T, (uint32_t)NodeOrdinal, &M) != 0u) {
        /* 引擎类型按节点表的三种类型常量映射（SDK 的 DXGK_ENGINE_TYPE 枚举（d3dkmdt.h：VIDEO_DECODE 2、
           VIDEO_ENCODE 3、VIDEO_PROCESSING 4）。PROC 是 RGA3 的视频处理节点，映射只在元数据这一处 */
        pGetNodeMetadata->EngineType = (M.Type == RKG_VID_NODE_TYPE_ENCODE) ? DXGK_ENGINE_TYPE_VIDEO_ENCODE
                                      : ((M.Type == RKG_VID_NODE_TYPE_PROC) ? DXGK_ENGINE_TYPE_VIDEO_PROCESSING
                                                                            : DXGK_ENGINE_TYPE_VIDEO_DECODE);
        /* GpuMmuSupported 报告 TRUE：视频单元访问本进程的 GPU 虚拟地址，由瑞芯微或 VSI IOMMU 按驱动维护的影子页表翻译。
           IoMmuSupported 报告 FALSE：不使用系统提供的 IOMMU 域，与节点 0 相同。 */
        pGetNodeMetadata->GpuMmuSupported = (M.GpuMmu != 0u) ? TRUE : FALSE;
        pGetNodeMetadata->IoMmuSupported = (M.IoMmu != 0u) ? TRUE : FALSE;
        pGetNodeMetadata->Flags.ContextSchedulingSupported =
            ((M.SchedFlags & RKG_VID_NODE_META_SCHED_CONTEXT) != 0u) ? 1 : 0;
        pGetNodeMetadata->Flags.RingBufferFenceRelease =
            ((M.SchedFlags & RKG_VID_NODE_META_SCHED_RING) != 0u) ? 1 : 0;
        pGetNodeMetadata->Flags.MaxInFlightHwQueueBuffers =
            ((M.SchedFlags & RKG_VID_NODE_META_SCHED_INFLIGHT) != 0u) ? 1 : 0;
        return STATUS_SUCCESS;
    }
#if defined(RKG_MCDM) && RKG_MCDM
    pGetNodeMetadata->EngineType = DXGK_ENGINE_TYPE_OTHER;
#else
    pGetNodeMetadata->EngineType = DXGK_ENGINE_TYPE_3D;
#endif
    pGetNodeMetadata->GpuMmuSupported = TRUE;
    pGetNodeMetadata->IoMmuSupported = FALSE;
    /* 当开关启用且系统允许时声明硬件调度；三个标志位由纯函数 RkgHwSchNodeFlags 给出，未启用时全为 0 */
    {
        RKG_HWSCH_NODE Node;
        PRKG_ENGINE    Eng = RkgEng(Dev);

        RkgHwSchNodeFlags((Eng != NULL && Eng->HwSchActive != 0) ? 1u : 0u, &Node);
        pGetNodeMetadata->Flags.ContextSchedulingSupported = Node.ContextSchedulingSupported;
        pGetNodeMetadata->Flags.RingBufferFenceRelease     = Node.RingBufferFenceRelease;
        pGetNodeMetadata->Flags.MaxInFlightHwQueueBuffers  = Node.MaxInFlightHwQueueBuffers;
    }
    return STATUS_SUCCESS;
}

/* qai.c / escape.c / paging.c / device.c / hw.c 的入口已在 wddmif.h 声明，本文件只在下文挂表 */

/* ---- 子设备查询、调频校准、历史缓冲、稳定电源状态、虚拟机数据、QueryInterface、I2C 与取消命令 ---- */

/* dispmprt.h 的 DXGKDDI_QUERY_CHILD_RELATIONS */
NTSTATUS RkgDxgkQueryChildRelations(IN_CONST_PVOID MiniportDeviceContext,
                                    _Inout_updates_bytes_(ChildRelationsSize) PDXGK_CHILD_DESCRIPTOR ChildRelations,
                                    _In_ ULONG ChildRelationsSize)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(ChildRelations);
    UNREFERENCED_PARAMETER(ChildRelationsSize);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_QUERY_CHILD_RELATIONS);
    }
    return STATUS_SUCCESS;           /* 0 子设备，不写条目（StartDevice 返返回 NumberOfChildren = 0） */
}

/* dispmprt.h 的 DXGKDDI_QUERY_CHILD_STATUS */
NTSTATUS RkgDxgkQueryChildStatus(IN_CONST_PVOID MiniportDeviceContext, INOUT_PDXGK_CHILD_STATUS ChildStatus,
                                 IN_BOOLEAN NonDestructiveOnly)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(ChildStatus);
    UNREFERENCED_PARAMETER(NonDestructiveOnly);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_QUERY_CHILD_STATUS);
    }
    return STATUS_INVALID_PARAMETER; /* 无子设备 */
}

/* dispmprt.h 的 DXGKDDI_QUERY_DEVICE_DESCRIPTOR */
NTSTATUS RkgDxgkQueryDeviceDescriptor(IN_CONST_PVOID MiniportDeviceContext, IN_ULONG ChildUid,
                                      INOUT_PDXGK_DEVICE_DESCRIPTOR DeviceDescriptor)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(ChildUid);
    UNREFERENCED_PARAMETER(DeviceDescriptor);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_QUERY_DEVICE_DESCRIPTOR);
    }
    return STATUS_INVALID_PARAMETER; /* 无子设备 */
}

/* d3dkmddi.h 的 DXGKDDI_GETSTANDARDALLOCATIONDRIVERDATA：本体在 alloc.c 实做 */

/* 读取 GPU 时钟与 CPU 时钟的标定读数（d3dkmddi.h DXGKDDI_CALIBRATEGPUCLOCK）。
   调用条件：IRQL 不高于 DISPATCH_LEVEL，不等待互斥锁，经 Dev->HwRundown 与 HwOn 保护寄存器读取。
   节点 0 与所有已报告的视频节点在 EngineOrdinal 为 0 时均返回节点 0 的 GPU_TIMESTAMP 计数、GPU 一侧的时基（GpuCntFrq）与 QPC 计数，
   成功返返回 STATUS_SUCCESS；
   入参无效返返回 STATUS_INVALID_PARAMETER，GPU 未就绪返返回 STATUS_DEVICE_NOT_READY。 */
NTSTATUS APIENTRY RkgDxgkCalibrateGpuClock(IN_CONST_HANDLE hAdapter, IN UINT32 NodeOrdinal, IN UINT32 EngineOrdinal,
                                           OUT_PDXGKARG_CALIBRATEGPUCLOCK pClockCalibration)
{
    static volatile LONG RkgCalNullAdapter;
    static volatile LONG RkgCalNullOut;
    static volatile LONG RkgCalNotReady;
    PGPU_DEVICE          Dev = (PGPU_DEVICE)hAdapter;
    ULONG64              Gpu = 0;
    ULONGLONG            Cpu;
    ULONG                Nodes = 0;
    uint32_t             Reason = RKG_VID_CAL_R_OK;
    NTSTATUS             St;
    LONG                 Nth;

    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_CALIBRATEGPUCLOCK);
        Nodes = RkgVidNodes(Dev);
    }
    if (RkgVidCalibrateSupported((Dev != NULL) ? 1u : 0u, (pClockCalibration != NULL) ? 1u : 0u,
                                 NodeOrdinal, Nodes, EngineOrdinal, &Reason) == 0u) {
        switch (Reason) {
        case RKG_VID_CAL_R_ADAPTER:
            Nth = InterlockedIncrement(&RkgCalNullAdapter);
            if (Nth == 1) {
                GpuLog('W', "ddi: CalibrateGpuClock: hAdapter is NULL (node %u, engine %u, out %p) -> 0x%08x "
                       "(STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                       NodeOrdinal, EngineOrdinal, pClockCalibration, STATUS_INVALID_PARAMETER, Nth);
            }
            return STATUS_INVALID_PARAMETER;
        case RKG_VID_CAL_R_OUT:
            Nth = InterlockedIncrement(&RkgCalNullOut);
            if (Nth == 1) {
                GpuLog('W', "ddi: CalibrateGpuClock on device %p: pClockCalibration is NULL (node %u, engine %u) -> "
                       "0x%08x (STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                       Dev, NodeOrdinal, EngineOrdinal, STATUS_INVALID_PARAMETER, Nth);
            }
            return STATUS_INVALID_PARAMETER;
        case RKG_VID_CAL_R_NODE:
            return RkgVidNodeRefuse(Dev, Nodes, NodeOrdinal, "CalibrateGpuClock");
        default:
            Nth = InterlockedIncrement(&Dev->Vid.ClockRefused);
            if (Nth == 1) {
                GpuLog('W', "ddi: CalibrateGpuClock on device %p: node %u engine %u refused: each node reports only "
                       "engine 0 (non-LDA adapter, %lu node(s)) -> 0x%08x (STATUS_INVALID_PARAMETER); the same "
                       "reason is only counted after this (n=%ld)", Dev, NodeOrdinal, EngineOrdinal, Nodes,
                       STATUS_INVALID_PARAMETER, Nth);
            }
            return STATUS_INVALID_PARAMETER;
        }
    }
    St = (Dev->Eng != NULL) ? RkgEngineReadTimestamp(RkgEng(Dev), &Gpu) : STATUS_DEVICE_NOT_READY;
    Cpu = (ULONGLONG)KeQueryPerformanceCounter(NULL).QuadPart;
    if (!NT_SUCCESS(St) && Dev->Eng != NULL && InterlockedCompareExchange(&RkgEng(Dev)->RtpmOff, 0, 0) != 0) {
        /* 运行时电源断电期间：GPU 时间戳计数器不可读（HwOn 为 0，RkgEngineReadTimestamp 已按 HwRundown 拒绝）。本 DDI
           不高于 DISPATCH、不能等上电：置一次"要打开"，按同一返返回值拒绝并写原因（同一原因只写第一次） */
        RkgGpuRtpmWantOn(Dev, "CalibrateGpuClock");
        RkgGpuRtpmEntryRefuse(Dev, RKG_GPU_RTPM_ENTRY_CALIBRATE, "CalibrateGpuClock", St);
        return St;
    }
    if (!NT_SUCCESS(St)) {
        Nth = InterlockedIncrement(&RkgCalNotReady);
        if (Nth == 1) {
            GpuLog('W', "ddi: CalibrateGpuClock on device %p: node %u engine %u -> 0x%08x: GPU timestamp counter "
                   "not readable (Eng %p, HwOn %u, HwState %s); the same reason is only counted after this (n=%ld)",
                   Dev, NodeOrdinal, EngineOrdinal, St, Dev->Eng, (ULONG)Dev->HwOn, GpuStateName(Dev->HwState), Nth);
        }
        return St;
    }
    RtlZeroMemory(pClockCalibration, sizeof(*pClockCalibration));
    // 两侧的时基不同：GPU 一侧是 GPU_TIMESTAMP 计数，按 GpuCntFrq（系统计数器的频率）折算；CPU 一侧是 QPC 计数，
    // 由系统按 QPC 频率折算。两者不要求同频：虚拟机监控程序下 QPC 是 10 MHz、GPU 时间戳计数器是 24 MHz（开发板实测）。
    pClockCalibration->GpuFrequency = Dev->GpuCntFrq;
    pClockCalibration->GpuClockCounter = Gpu;
    pClockCalibration->CpuClockCounter = Cpu;
    return STATUS_SUCCESS;
}

/* d3dkmddi.h（头注 DISPATCH_LEVEL）。系统只在有节点报精度 0、且 ETW 会话打开 DxgKrnl 的 HistoryBuffer
   关键字时才调本 DDI；报 64 之后只作最后处理。头镜像与系统结构逐字段对齐，histbuf.h 不引 WDK 头。 */
C_ASSERT(sizeof(RKG_HIST_HEADER) == sizeof(DXGK_HISTORY_BUFFER_HEADER));
C_ASSERT(FIELD_OFFSET(RKG_HIST_HEADER, RenderCbSequence) == FIELD_OFFSET(DXGK_HISTORY_BUFFER_HEADER, RenderCbSequence));
C_ASSERT(FIELD_OFFSET(RKG_HIST_HEADER, NumTimestamps) == FIELD_OFFSET(DXGK_HISTORY_BUFFER_HEADER, NumTimestamps));
C_ASSERT(FIELD_OFFSET(RKG_HIST_HEADER, PrivateDataSize) == FIELD_OFFSET(DXGK_HISTORY_BUFFER_HEADER, PrivateDataSize));
C_ASSERT(FIELD_OFFSET(RKG_HIST_HEADER, Reserved) == FIELD_OFFSET(DXGK_HISTORY_BUFFER_HEADER, Reserved));
C_ASSERT(RKG_HIST_HEADER_BYTES == 16 && RKG_HIST_TS_BYTES == 8 && RKG_HIST_PRECISION_BITS == 64);

// 拒绝只写第一次，之后只计数：两个入参各一个计数，纯函数的五种原因按回码分槽。
static volatile LONG RkgHistNullContext;
static volatile LONG RkgHistNullArgs;
static volatile LONG RkgHistRefused[6];

NTSTATUS APIENTRY RkgDxgkFormatHistoryBuffer(IN_CONST_HANDLE hContext, IN DXGKARG_FORMATHISTORYBUFFER* pFormatData)
{
    PRKG_CONTEXT C = RkgContextFromHandle(hContext);
    uint32_t     Priv = 0u;
    uint32_t     Num = 0u;
    uint32_t     NumWritten = 0u;
    uint32_t     OutOffset = 0u;
    uint32_t     Why;
    const VOID  *HistBuf = NULL;
    const VOID  *FmtBuf = NULL;
    uint32_t     HistSize = 0u;
    uint32_t     OutSize = 0u;
    uint32_t     FmtOffset = 0u;
    LONG         Nth;

    if (C != NULL) {
        RkgDiagCountDdi(C->Dev, RKG_DDI_FORMATHISTORYBUFFER);
    }
    if (C == NULL) {
        Nth = InterlockedIncrement(&RkgHistNullContext);
        if (Nth == 1) {
            GpuLog('W', "ddi: FormatHistoryBuffer: hContext %p is not a context of this driver -> 0x%08x "
                   "(STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                   hContext, STATUS_INVALID_PARAMETER, Nth);
        }
        return STATUS_INVALID_PARAMETER;
    }
    if (pFormatData == NULL) {
        Nth = InterlockedIncrement(&RkgHistNullArgs);
        if (Nth == 1) {
            GpuLog('W', "ddi: FormatHistoryBuffer on device %p: pFormatData is NULL -> 0x%08x "
                   "(STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                   C->Dev, STATUS_INVALID_PARAMETER, Nth);
        }
        return STATUS_INVALID_PARAMETER;
    }
    // 拒绝行里要写的两个头字段：缓冲与长度都够时读出来（读取的分配由系统持有，本 DDI 不改它的头）
    if (pFormatData->pHistoryBuffer != NULL && pFormatData->HistoryBufferSize >= RKG_HIST_HEADER_BYTES) {
        Priv = pFormatData->pHistoryBuffer->Header.PrivateDataSize;
        Num = pFormatData->pHistoryBuffer->Header.NumTimestamps;
    }
    Why = RkgHistFormat(pFormatData->pHistoryBuffer, pFormatData->HistoryBufferSize,
                        pFormatData->pFormattedBuffer, pFormatData->FormattedBufferSize,
                        pFormatData->Offset, &NumWritten, &OutOffset);
    if (Why != RKG_HIST_OK) {
        // 拒绝行要能看出是哪一个指针为空：两个缓冲的地址各写一个，两个缓冲长度与头的两个字段一并给出。
        // pFormatData 已在上面核过非空，取值仍用条件表达式给出 0，避免调整判定次序后解引用空指针
        HistBuf = (pFormatData != NULL) ? (const VOID *)pFormatData->pHistoryBuffer : NULL;
        FmtBuf = (pFormatData != NULL) ? (const VOID *)pFormatData->pFormattedBuffer : NULL;
        HistSize = (pFormatData != NULL) ? pFormatData->HistoryBufferSize : 0u;
        OutSize = (pFormatData != NULL) ? pFormatData->FormattedBufferSize : 0u;
        FmtOffset = (pFormatData != NULL) ? pFormatData->Offset : 0u;
        Nth = InterlockedIncrement(&RkgHistRefused[Why]);
        if (Nth == 1) {
            GpuLog('W', "ddi: FormatHistoryBuffer on device %p: refused: %s (pHistoryBuffer %p, pFormattedBuffer %p, "
                   "HistoryBufferSize %u, FormattedBufferSize %u, PrivateDataSize %u, NumTimestamps %u, Offset %u) "
                   "-> 0x%08x (STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                   C->Dev, RkgHistReason(Why), HistBuf, FmtBuf, HistSize, OutSize, Priv, Num, FmtOffset,
                   STATUS_INVALID_PARAMETER, Nth);
        }
        return STATUS_INVALID_PARAMETER;
    }
    // 写回本次拷出的个数、精度与下一次的偏移：偏移为 0 时系统不再调，非 0 时从那里接着拷
    pFormatData->NumTimestamps = NumWritten;
    pFormatData->Precision.PrecisionBits = RKG_HIST_PRECISION_BITS;
    pFormatData->Offset = OutOffset;
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_SETSTABLEPOWERSTATE（VOID 返回）。IRQL PASSIVE。
 * Enabled 非 0 时把 GPU 时钟固定在注册表 GpuClockMHz 指定的档（上限档），不按负载调档；温控上限档仍然
 * 生效（温控接入后由选档纯函数一并夹取）。选档线程每 50 ms 读这个标志，因此不需要在这里等它。Enabled = 0 时回到
 * 按负载选档。日志只写状态变化，同一状态重复设置不写。 */
VOID APIENTRY RkgDxgkSetStablePowerState(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETSTABLEPOWERSTATE pArgs)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

    if (Dev == NULL) {
        return;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_SETSTABLEPOWERSTATE);
    if (pArgs == NULL) {
        GpuLog('W', "ddi: SetStablePowerState: pArgs is NULL, ignored (Enabled unknown)");
        return;
    }
    if ((Dev->StablePower ? 1u : 0u) != (pArgs->Enabled ? 1u : 0u)) {
        Dev->StablePower = (pArgs->Enabled != 0) ? TRUE : FALSE;
        GpuLog('I', "ddi: SetStablePowerState: %s (fixed at %lu MHz, GpuDvfs %lu)", Dev->StablePower ? "enabled" : "disabled",
               Dev->GpuClockLimitMhz, Dev->GpuDvfs);
    }
}

/* d3dkmddi.h 的 DXGKDDI_SETVIRTUALMACHINEDATA（PASSIVE）
 * 虚拟机数据（vm-data）：收下虚拟机。按 hKmdVmWorkerProcess 找到工作者进程对象（本驱动建的、带
 * VirtualMachineWorkerProcess 的进程，句柄就是建进程时交回的 hKmdProcess），把虚拟机 GUID 与安全、Linux 两个
 * 标志记进对象，返返回 STATUS_SUCCESS。参数不合格（vmpolicy.h 的 RkgPvSvmdReject，原因 1..4）返回
 * STATUS_INVALID_PARAMETER，每个原因记第一次、带对象与取值，之后只计数。
 * 同一工作者进程只收下第一次的记录：头文件与微软文档都没写重设的语义 [SDK: shared/d3dkmddi.h 的 DXGKARG_SETVIRTUALMACHINEDATA]，"只收紧"
 * 的原则下保留首次记录，读方无锁读到的三个字段因此不会被改写一半。再设一次且记录相同时不写日志；记录不同时写一行
 * 原因（对象、旧值与新值的 GUID 与两个标志），保留首次记录，仍返返回 STATUS_SUCCESS（系统据返返回值决定虚拟机能否
 * 启动，拒绝的代价大于保留首次记录）。发布：在工作者对象的 ProcessLock 内写三个字段，再以 InterlockedExchange
 * 置 VmRecorded（render.h RKG_PROCESS 段的发布规则）。记录供 Escape 限制、故障归属与退出清理经 paging.c 的
 * RkgProcessVmRecord 读取。 */
NTSTATUS APIENTRY RkgDxgkSetVirtualMachineData(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETVIRTUALMACHINEDATA Args)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  PRKG_PROCESS W;
  uint32_t     HaveWorker;
  uint32_t     WorkerKnown;
  uint32_t     WorkerClass;
  uint32_t     HaveGuid;
  uint32_t     Reason;
  ULONG        Slot;
  ULONG        Old;
  LONG         Nth;
  BOOLEAN      First;
  BOOLEAN      Differs;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_SETVIRTUALMACHINEDATA);
  }
  if (Args == NULL) {
    GpuLog('W', "ddi: SetVirtualMachineData: args NULL -> STATUS_INVALID_PARAMETER");
    return STATUS_INVALID_PARAMETER;
  }

  // 取数与判定：句柄就是建进程时交回的进程对象指针，RkgProcessFromHandle 核 magic（已销毁的返返回 NULL）
  HaveWorker = (Args->hKmdVmWorkerProcess != NULL) ? 1u : 0u;
  W = (Args->hKmdVmWorkerProcess != NULL) ? RkgProcessFromHandle(Args->hKmdVmWorkerProcess) : NULL;
  WorkerKnown = (W != NULL) ? 1u : 0u;
  WorkerClass = (W != NULL) ? RkgPvProcessClass(W->VmProcess, W->VmWorkerProcess) : 0u;
  HaveGuid = (Args->pVmGuid != NULL) ? 1u : 0u;
  Reason = RkgPvSvmdReject(HaveWorker, WorkerKnown, WorkerClass, HaveGuid);
  if (Reason != 0u) {
    static const char *const kWhat[5] = {
      NULL,
      "hKmdVmWorkerProcess NULL",
      "hKmdVmWorkerProcess not a process of this driver",
      "process is not a VM worker process",
      "pVmGuid NULL",
    };
    Slot = Reason;
    Nth = InterlockedIncrement(&RkgSvmdRejCount[Slot]);
    Old = (ULONG)InterlockedOr(&RkgSvmdRejSeen, (LONG)RkgPvSeenBit(Slot));
    if (RkgPvFirstLog((int32_t)Old, Slot)) {
      GpuLog('W', "ddi: SetVirtualMachineData: reject %u/4: %s (args %p, worker %p, class %u, guid %p); "
             "later rejections of this reason are only counted #%ld", Reason, kWhat[Reason], Args,
             Args->hKmdVmWorkerProcess, WorkerClass, Args->pVmGuid, Nth);
    }
    return STATUS_INVALID_PARAMETER;
  }

  // 收下：第一次在锁内写三个字段再发布；已有记录时只比对，不改写（每台虚拟机一行 'I'，记录不同时一行 'W'）
  RkgLockAcquire(&W->ProcessLock);
  First = (BOOLEAN)(W->VmRecorded == 0);
  if (First) {
    W->VmGuid = *Args->pVmGuid;
    W->VmSecure = Args->Flags.SecureVirtualMachine;
    W->VmLinux = Args->Flags.LinuxVirtualMachine;
    (VOID)InterlockedExchange(&W->VmRecorded, 1);
    Differs = FALSE;
  } else {
    Differs = (BOOLEAN)(RtlCompareMemory(&W->VmGuid, Args->pVmGuid, sizeof(GUID)) != sizeof(GUID) ||
                        W->VmSecure != (ULONG)Args->Flags.SecureVirtualMachine ||
                        W->VmLinux != (ULONG)Args->Flags.LinuxVirtualMachine);
  }
  RkgLockRelease(&W->ProcessLock);
  if (First) {
    GUID *G = Args->pVmGuid;

    GpuLog('I', "ddi: SetVirtualMachineData worker %p: vm " RKG_GUID_FMT " "
           "secure %u linux %u (flags 0x%x)", W, RKG_GUID_ARGS(*G),
           W->VmSecure, W->VmLinux, Args->Flags.Value);
  } else if (Differs && InterlockedIncrement(&RkgSvmdDiffTimes) == 1) {
    GUID *G = Args->pVmGuid;
    GUID *O = &W->VmGuid;

    GpuLog('W', "ddi: SetVirtualMachineData worker %p: a different record is ignored, the first one is kept "
           "(kept vm " RKG_GUID_FMT " secure %u linux %u; new vm " RKG_GUID_FMT " secure %u linux %u, flags 0x%x); "
           "later different records are only counted", W, RKG_GUID_ARGS(*O), W->VmSecure, W->VmLinux, RKG_GUID_ARGS(*G),
           (ULONG)Args->Flags.SecureVirtualMachine,
           (ULONG)Args->Flags.LinuxVirtualMachine, Args->Flags.Value);
  }
  return STATUS_SUCCESS;
}

/* dispmprt.h 的 DXGKDDI_DISPATCH_IO_REQUEST */
NTSTATUS RkgDxgkDispatchIoRequest(IN_CONST_PVOID MiniportDeviceContext, IN_ULONG VidPnSourceId,
                                  IN_PVIDEO_REQUEST_PACKET VideoRequestPacket)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(VidPnSourceId);
    UNREFERENCED_PARAMETER(VideoRequestPacket);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_DISPATCH_IO_REQUEST);
    }
    return STATUS_NOT_SUPPORTED;     /* 无 VidPn 源，IOCTL_VIDEO_* 不会来 */
}

/* dispmprt.h 的 DXGKDDI_CONTROL_ETW_LOGGING（VOID 返回） */
VOID RkgDxgkControlEtwLogging(IN_BOOLEAN Enable, IN_ULONG Flags, IN_UCHAR Level)
{
    /* 按驱动调、没有适配器上下文、PASSIVE，只在 DxgKrnl 的 DriverEvents（0x400）翻转时来。三步都在
       etw.c 的 RkgEtwControlLogging 里：存 Enable/Level、写一行日志、打自己的事件。Flags 对本驱动恒为 0，
       只抄进日志与事件，不参与判断。 */
    RkgEtwControlLogging(Enable, Flags, Level);
}

/* I2C 接口的两个 GUID。dispmprt.h 的 DEFINE_GUID 只给 extern 声明，定义在别的编译单元；
   这里按 dispmprt.h 的 GUID_DEVINTERFACE_I2C 与 GUID_DEVINTERFACE_I2C_VERSION_2 的原值各放一份
   （同 qiname.h 的 OPM 第 1 版写法），不为两个 GUID 打开 INITGUID。 */
static const GUID RkgI2cGuidV1 = { 0x2564AA4Fu, 0xDDDBu, 0x4495u,
                                   { 0xB4, 0x97, 0x6A, 0xD4, 0xA8, 0x41, 0x63, 0xD7 } };
static const GUID RkgI2cGuidV2 = { 0x15CCA904u, 0x0671u, 0x4876u,
                                   { 0x94, 0x13, 0xE3, 0x02, 0xD8, 0x7D, 0x88, 0x7A } };
// 本地常量避免依赖 GUID 定义单元，取值与名表相同 [SDK: wdmguid.h 的 GUID_THERMAL_COOLING_INTERFACE]。
static const GUID RkgThermalCoolingGuid = { 0xECBE47A8u, 0xC498u, 0x4BB9u,
                                          { 0xBD, 0x70, 0xE8, 0x67, 0xE0, 0x94, 0x0D, 0x22 } };
// 显示诊断接口（GUID_DXGK_DISPLAY_DIAGNOSTICS_INTERFACE）：版本 1、结构 48 字节 [SDK: km/dispmprt.h]。
static const GUID RkgDispDiagGuid = { 0x962639F3u, 0xE9DCu, 0x42ABu,
                                     { 0x94, 0xEB, 0x06, 0x51, 0x6D, 0xEC, 0xA1, 0x26 } };

/* I2C 接口的版本不符与缓冲不够各只写第一次 W 行，之后仅计数（同特性接口）。
   只计算变体不提供这个接口，只用 [0]：记拒绝的次数，第一次写一行 W。 */
static LONG RkgI2cQuerySeen[2];   /* [0] = 版本不符，[1] = 缓冲不够 */

/* GUID_DXGK_DP_INTERFACE [SDK: km/dispmprt.h 的 DEFINE_GUID]。dispmprt.h 只给 extern 声明，这里按头文件的
   原值放一份（同 I2C 两个 GUID 的写法）。五个 DDI 在 driver/dispout_dpaux.c，入参核对、连接与上电判定都在那一层。
   只在 WDDM 2.7 及以上的接口版本里有这个接口 [网页:
   ext-src/windows-driver-docs-ddi-dispmprt/wdk-ddi-src/content/dispmprt/ns-dispmprt-dxgk_dp_interface.md 的 Remarks]。 */
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_7)
static const GUID RkgDpInterfaceGuid = { 0x2D09818Eu, 0xDFEBu, 0x4173u,
                                         { 0xB5, 0xE9, 0xAE, 0xFD, 0x66, 0xB2, 0x02, 0xF3 } };
/* [0] = 版本不符，[1] = 缓冲不够，[2] = 没有显示上下文，[3] = 开关没把 DP 目标报出来；各只写第一次 W 行。 */
static LONG RkgDpQuerySeen[4];

/* 引用与解除引用都是空操作：接口本身是驱动里的静态函数表，没有要分配或释放的东西（同 I2C 接口）。 */
static VOID
RkgDpInterfaceReference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static VOID
RkgDpInterfaceDereference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}
#endif

#if !(defined(RKG_MCDM) && RKG_MCDM)
/* I2C 接口的两个 DDI。目标号就是本驱动的端口号（0 = 第一个口、1 = 第二个口），原样转到 DDC/CI 的
   传输入口 RkgDispDdcciTransmit 与 RkgDispDdcciReceive（driver/dispout_ddcci.c）；目标号越界、
   目标未接显示器、地址不是 MCCS 的 0x6E、0x6F、0x37 之一等拒绝由那一层按
   docs/display/monitors/ddc-ci/design.md 的错误码表处理。
   适配器上下文由 RkgDxgkQueryInterface 填成 MiniportDeviceContext，所以这里直接取 Dev->Disp。
   只计算变体没有显示输出，不提供这个接口，这四个函数不编入。 */
static NTSTATUS
RkgI2cTransmitDataToDisplay (PVOID MiniportDeviceContext, D3DDDI_VIDEO_PRESENT_TARGET_ID VidPnTargetId,
                             ULONG SevenBitI2CAddress, ULONG DataLength, CONST VOID *Data)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    if (Dev == NULL || Dev->Disp == NULL) {
        GpuLog('E', "ddi: I2C transmit: adapter %p display %p, target %u, address 0x%02x, length %u -> 0x%08x",
               Dev, (Dev != NULL) ? Dev->Disp : NULL, (ULONG)VidPnTargetId, SevenBitI2CAddress, DataLength,
               STATUS_GRAPHICS_I2C_NOT_SUPPORTED);
        return STATUS_GRAPHICS_I2C_NOT_SUPPORTED;
    }
    return RkgDispDdcciTransmit(Dev->Disp, (ULONG)VidPnTargetId, SevenBitI2CAddress, DataLength, (const UCHAR *)Data);
}

static NTSTATUS
RkgI2cReceiveDataFromDisplay (PVOID MiniportDeviceContext, D3DDDI_VIDEO_PRESENT_TARGET_ID VidPnTargetId,
                              ULONG SevenBitI2CAddress, ULONG Flags, ULONG DataLength, PVOID Data)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    if (Dev == NULL || Dev->Disp == NULL) {
        GpuLog('E', "ddi: I2C receive: adapter %p display %p, target %u, address 0x%02x, flags 0x%x, length %u -> 0x%08x",
               Dev, (Dev != NULL) ? Dev->Disp : NULL, (ULONG)VidPnTargetId, SevenBitI2CAddress, Flags, DataLength,
               STATUS_GRAPHICS_I2C_NOT_SUPPORTED);
        return STATUS_GRAPHICS_I2C_NOT_SUPPORTED;
    }
    return RkgDispDdcciReceive(Dev->Disp, (ULONG)VidPnTargetId, SevenBitI2CAddress, Flags, DataLength, (UCHAR *)Data);
}

/* 引用与解除引用都是空操作：接口本身是驱动里的静态函数表，没有要分配或释放的东西（同特性接口）。 */
static VOID
RkgI2cInterfaceReference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static VOID
RkgI2cInterfaceDereference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}
#endif /* !RKG_MCDM */

/* dispmprt.h 的 DXGKDDI_QUERY_INTERFACE */
NTSTATUS RkgDxgkQueryInterface(IN_CONST_PVOID MiniportDeviceContext, IN_PQUERY_INTERFACE QueryInterface)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    if (Dev == NULL) {
        /* 下面的接口分支都按非空用适配器：特性表取 MiniportDeviceContext，I2C、DP、热控与显示诊断取 Dev。
           系统不会交 NULL，这里按参数无效拒绝，不往下走到解引用。 */
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_QUERY_INTERFACE);
#if RKG_DDI_LEVEL >= 32
    /* 3.2 起系统经这个 GUID 取特性接口，而且在 StartDevice 之前就来要。上下文是 AddDevice 交出的适配器，
       那时已经有效；只读 DriverEntry 记下的开关，不访问引擎。其它 GUID 与 2.7～3.1 档返回不支持。 */
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        IsEqualGUID(QueryInterface->InterfaceType, &GUID_WDDM_INTERFACE_FEATURE)) {
        return RkgFeatureProvideInterface(MiniportDeviceContext, QueryInterface);
    }
#endif
    /* 系统经 GUID_DEVINTERFACE_I2C 取第 1 版、经 GUID_DEVINTERFACE_I2C_VERSION_2 取第 2 版
       [SDK: km/dispmprt.h 的 DXGK_I2C_INTERFACE 与 DXGK_I2C_INTERFACE_2]。核对 Size 与 Version 后交出接口：Context 取适配器，
       引用与解除引用是空操作，两个收发 DDI 转到 DDC/CI 传输。第 2 版只填第 1 版的两个函数，
       合并收发 DDI 留空（它不是必需项，系统仍可经两个 DDI 完成查询）。 */
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        (IsEqualGUID(QueryInterface->InterfaceType, &RkgI2cGuidV1) ||
         IsEqualGUID(QueryInterface->InterfaceType, &RkgI2cGuidV2))) {
#if defined(RKG_MCDM) && RKG_MCDM
        /* 只计算变体没有显示输出（显示开关恒为 0，不建显示上下文），不提供显示器的 I2C 接口。接口名表（qiname.h）
           把这两项记成已提供，日志包装不替它们写原因，这里写第一次，之后只计数。 */
        const GUID *G = QueryInterface->InterfaceType;

        if (InterlockedIncrement(&RkgI2cQuerySeen[0]) == 1) {
            GpuLog('W', "ddi: QueryInterface I2C {" RKG_GUID_FMT "}: version %u size %u requested, the compute-only "
                   "variant has no display output and does not provide this interface -> 0x%08x; further queries "
                   "are only counted", RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                   STATUS_NOT_SUPPORTED);
        }
        return STATUS_NOT_SUPPORTED;
#else
        BOOLEAN V2 = IsEqualGUID(QueryInterface->InterfaceType, &RkgI2cGuidV2);
        const GUID *G = QueryInterface->InterfaceType;
        USHORT  WantVersion = V2 ? (USHORT)DXGK_I2C_INTERFACE_VERSION_2 : (USHORT)DXGK_I2C_INTERFACE_VERSION_1;
        USHORT  WantSize = V2 ? (USHORT)sizeof(DXGK_I2C_INTERFACE_2) : (USHORT)sizeof(DXGK_I2C_INTERFACE);

        if (QueryInterface->Version != WantVersion) {
            if (InterlockedIncrement(&RkgI2cQuerySeen[0]) == 1) {
                GpuLog('W', "ddi: QueryInterface I2C {" RKG_GUID_FMT "}: version %u size %u "
                       "requested, this driver answers version %u (%u bytes) -> 0x%08x",
                       RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                       (ULONG)WantVersion, (ULONG)WantSize, STATUS_NOT_SUPPORTED);
            }
            return STATUS_NOT_SUPPORTED;
        }
        if (QueryInterface->Interface == NULL || QueryInterface->Size < WantSize) {
            if (InterlockedIncrement(&RkgI2cQuerySeen[1]) == 1) {
                GpuLog('W', "ddi: QueryInterface I2C {" RKG_GUID_FMT "}: version %u size %u "
                       "requested, this driver answers version %u (%u bytes); buffer %p is null or smaller than %u -> "
                       "0x%08x",
                       RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                       (ULONG)WantVersion, (ULONG)WantSize, QueryInterface->Interface, (ULONG)WantSize,
                       STATUS_BUFFER_TOO_SMALL);
            }
            return STATUS_BUFFER_TOO_SMALL;
        }
        if (V2) {
            PDXGK_I2C_INTERFACE_2 F = (PDXGK_I2C_INTERFACE_2)QueryInterface->Interface;

            RtlZeroMemory(F, sizeof(*F));
            F->Size = (USHORT)sizeof(*F);
            F->Version = (USHORT)DXGK_I2C_INTERFACE_VERSION_2;
            F->Context = MiniportDeviceContext;
            F->InterfaceReference = RkgI2cInterfaceReference;
            F->InterfaceDereference = RkgI2cInterfaceDereference;
            F->DxgkDdiI2CTransmitDataToDisplay = RkgI2cTransmitDataToDisplay;
            F->DxgkDdiI2CReceiveDataFromDisplay = RkgI2cReceiveDataFromDisplay;
            F->DxgkDdiI2CTransmitAndReceiveDataFromDisplay = NULL;   /* 不是必需项 */
        } else {
            PDXGK_I2C_INTERFACE F = (PDXGK_I2C_INTERFACE)QueryInterface->Interface;

            RtlZeroMemory(F, sizeof(*F));
            F->Size = (USHORT)sizeof(*F);
            F->Version = (USHORT)DXGK_I2C_INTERFACE_VERSION_1;
            F->Context = MiniportDeviceContext;
            F->InterfaceReference = RkgI2cInterfaceReference;
            F->InterfaceDereference = RkgI2cInterfaceDereference;
            F->DxgkDdiI2CTransmitDataToDisplay = RkgI2cTransmitDataToDisplay;
            F->DxgkDdiI2CReceiveDataFromDisplay = RkgI2cReceiveDataFromDisplay;
        }
        return STATUS_SUCCESS;
#endif
    }
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_7)
    /* GUID_DXGK_DP_INTERFACE（一个 DP 根端口 = DP0）。写法同 I2C 一支：核对版本、大小与空指针后
       填表，引用与解除引用是空操作。开关没把目标 2 报出来（PortMask 不含 bit2）时不提供：DpPort = 0 时没有 DP
       目标，报 0 个根端口比提供一张空表更清楚。 */
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        IsEqualGUID(QueryInterface->InterfaceType, &RkgDpInterfaceGuid)) {
        const GUID *G = QueryInterface->InterfaceType;
        USHORT   WantVersion = (USHORT)DXGK_DP_INTERFACE_VERSION_1;
        USHORT   WantSize = (USHORT)sizeof(DXGK_DP_INTERFACE);
        PDXGK_DP_INTERFACE F;

        if (Dev == NULL || Dev->Disp == NULL) {
            if (InterlockedIncrement(&RkgDpQuerySeen[2]) == 1) {
                GpuLog('W', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: adapter %p display %p, the interface "
                       "is not provided -> 0x%08x; further queries of this reason are only counted", RKG_GUID_ARGS(*G),
                       Dev, (Dev != NULL) ? Dev->Disp : NULL, STATUS_NOT_SUPPORTED);
            }
            return STATUS_NOT_SUPPORTED;
        }
        if ((Dev->Disp->PortMask & RKG_DISP_TGT_BIT_DP) == 0) {
            if (InterlockedIncrement(&RkgDpQuerySeen[3]) == 1) {
                GpuLog('W', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: the dp target is not reported "
                       "(port mask 0x%x) -> 0x%08x; further queries of this reason are only counted", RKG_GUID_ARGS(*G),
                       Dev->Disp->PortMask, STATUS_NOT_SUPPORTED);
            }
            return STATUS_NOT_SUPPORTED;
        }
        if (QueryInterface->Version != WantVersion) {
            if (InterlockedIncrement(&RkgDpQuerySeen[0]) == 1) {
                GpuLog('W', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: version %u size %u "
                       "requested, this driver answers version %u (%u bytes) -> 0x%08x",
                       RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                       (ULONG)WantVersion, (ULONG)WantSize, STATUS_NOT_SUPPORTED);
            }
            return STATUS_NOT_SUPPORTED;
        }
        if (QueryInterface->Interface == NULL || QueryInterface->Size < WantSize) {
            if (InterlockedIncrement(&RkgDpQuerySeen[1]) == 1) {
                GpuLog('W', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: version %u size %u "
                       "requested, this driver answers version %u (%u bytes); buffer %p is null or smaller than %u -> "
                       "0x%08x",
                       RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                       (ULONG)WantVersion, (ULONG)WantSize, QueryInterface->Interface, (ULONG)WantSize,
                       STATUS_BUFFER_TOO_SMALL);
            }
            return STATUS_BUFFER_TOO_SMALL;
        }
        F = (PDXGK_DP_INTERFACE)QueryInterface->Interface;
        RtlZeroMemory(F, sizeof(*F));
        F->Size = (USHORT)sizeof(*F);
        F->Version = (USHORT)DXGK_DP_INTERFACE_VERSION_1;
        F->Context = MiniportDeviceContext;
        F->InterfaceReference = RkgDpInterfaceReference;
        F->InterfaceDereference = RkgDpInterfaceDereference;
        F->DxgkDdiQueryDPCaps = RkgDpAuxiQueryDPCaps;
        F->DxgkDdiGetDPAddress = RkgDpAuxiGetDPAddress;
        F->DxgkDdiDPAuxIoTransmission = RkgDpAuxiAuxIoTransmission;
        F->DxgkDdiDPI2CIoTransmission = RkgDpAuxiI2cIoTransmission;
        F->DxgkDdiDPSBMTransmission = RkgDpAuxiSbmTransmission;
        GpuLog('I', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: version %u (%u bytes) handed out, one root "
               "port (dp0)", RKG_GUID_ARGS(*G), (ULONG)F->Version, (ULONG)F->Size);
        return STATUS_SUCCESS;
    }
#endif
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        IsEqualGUID(QueryInterface->InterfaceType, &RkgThermalCoolingGuid)) {
        return GpuThermalProvideInterface(Dev, QueryInterface);
    }
    /* 显示诊断接口 [SDK: km/dispmprt.h]：2.7～3.1 档与 32 档都交，32 档排在特性接口的判断之后。
       版本与大小的判定、拒绝时写的原因、两个读法的实现都在 RkgDispDiagProvideInterface（driver/dispout_diag.c）。 */
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        IsEqualGUID(QueryInterface->InterfaceType, &RkgDispDiagGuid)) {
        return RkgDispDiagProvideInterface(Dev, QueryInterface);
    }
    /* 微软规定：显示微型端口驱动不支持 OPM 接口时，DxgkDdiQueryInterface 必须返返回 STATUS_NOT_SUPPORTED。
       返返回值不改；依据与"为什么不改"的完整说明在 docs/display/protected/opm/README.md。 */
    return STATUS_NOT_SUPPORTED;     /* OPM 等接口一律不提供（日志包装在 I 行写接口名与原因） */
}

/* d3dkmddi.h 的 DXGKDDI_CANCELCOMMAND（头注 PASSIVE_LEVEL） */
NTSTATUS APIENTRY RkgDxgkCancelCommand(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_CANCELCOMMAND pCancelCommand)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

    UNREFERENCED_PARAMETER(pCancelCommand);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_CANCELCOMMAND);
    }
    return STATUS_NOT_SUPPORTED;     /* CancelCommandAware=0 */
}

/* dispmprt.h 的 DXGKDDI_NOTIFY_ACPI_EVENT */
NTSTATUS RkgDxgkNotifyAcpiEvent(IN_CONST_PVOID MiniportDeviceContext, IN_DXGK_EVENT_TYPE EventType,
                                IN_ULONG Event, IN_PVOID Argument, OUT_PULONG AcpiFlags)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(Argument);
    if (AcpiFlags != NULL) {
        *AcpiFlags = 0;                              /* 不要求 dxgkrnl 做任何后续动作 */
    }
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_NOTIFY_ACPI_EVENT);
        GpuLog('I', "ddi: ACPI event type %d event 0x%x (ignored)", (int)EventType, Event);
    }
    return STATUS_SUCCESS;           /* 无 ACPI 事件需要 */
}

// =====================================================================================================================
// 8. 诊断：只记日志，不改行为。
//    * RkgDiagLogCounters：StopDevice 开头把 Diag 的 DDI 计数表、QAI 类型计数表、未知 QAI 表打成 'I' 行。
//    * RkgLog*：DriverEntry 表里返返回 NTSTATUS 的入口都挂这一层（QueryAdapterInfo 除外，qai.c 自己记）。它原样调本体
//      （ddi.c/device.c/paging.c/escape.c 的 RkgDxgk*）、原样返回本体的返返回值，只在本体返回之后记日志：
//        - StartDevice 之后 dxgkrnl 可能调的几个，无论成败记一行 'I'"ddi: <DDI 名> <关键参数> -> 0x<status>"；
//        - status != STATUS_SUCCESS 再记 'W'"ddi: <DDI 名> -> 0x<status>"（RkgDdiRet）。
//      VOID/SIZE_T/BOOLEAN 返回的 Unload/ResetDevice/InterruptRoutine/DpcRoutine/SetRootPageTable/GetRootPageTableSize/
//      SetStablePowerState/ControlEtwLogging 不包；QueryCurrentFence 没挂；Display 变体的 ControlInterrupt/SubmitCommand/
//      Present 桩自己记。
//      包装不计数（计数仍在本体入口）、不加锁、不分配；GpuLog 在 > DISPATCH 时自己丢弃（CollectDbgInfo 可能在高 IRQL 来）。
//      要在调用前取的入参（本体会改写的 hDevice/hContext、与出参共用 union 的 CreateDevice.Flags）先存局部变量。
// =====================================================================================================================

// RKG_DDI_* → DDI 名（Diag.Ddi[] 的下标；指定初始化，漏项为 NULL 时打 "?(下标)"）。长度到名字表的最后一项：
//   运行时电源的两个 DDI 排在 RKG_DDI_COUNT 之后（0xE01 的 ddi_count 仍是 63）
static const PCSTR RkgDdiNames[RKG_DDI_NAME_COUNT] = {
  [RKG_DDI_ADD_DEVICE]                      = "AddDevice",
  [RKG_DDI_START_DEVICE]                    = "StartDevice",
  [RKG_DDI_STOP_DEVICE]                     = "StopDevice",
  [RKG_DDI_REMOVE_DEVICE]                   = "RemoveDevice",
  [RKG_DDI_UNLOAD]                          = "Unload",
  [RKG_DDI_RESET_DEVICE]                    = "ResetDevice",
  [RKG_DDI_SET_POWER_STATE]                 = "SetPowerState",
  [RKG_DDI_INTERRUPT_ROUTINE]               = "InterruptRoutine",
  [RKG_DDI_DPC_ROUTINE]                     = "DpcRoutine",
  [RKG_DDI_CREATEDEVICE]                    = "CreateDevice",
  [RKG_DDI_DESTROYDEVICE]                   = "DestroyDevice",
  [RKG_DDI_CREATECONTEXT]                   = "CreateContext",
  [RKG_DDI_DESTROYCONTEXT]                  = "DestroyContext",
  [RKG_DDI_SUBMITCOMMANDVIRTUAL]            = "SubmitCommandVirtual",
  [RKG_DDI_PREEMPTCOMMAND]                  = "PreemptCommand",
  [RKG_DDI_CREATEALLOCATION]                = "CreateAllocation",
  [RKG_DDI_DESTROYALLOCATION]               = "DestroyAllocation",
  [RKG_DDI_DESCRIBEALLOCATION]              = "DescribeAllocation",
  [RKG_DDI_OPENALLOCATION]                  = "OpenAllocation",
  [RKG_DDI_CLOSEALLOCATION]                 = "CloseAllocation",
  [RKG_DDI_RESETFROMTIMEOUT]                = "ResetFromTimeout",
  [RKG_DDI_RESTARTFROMTIMEOUT]              = "RestartFromTimeout",
  [RKG_DDI_COLLECTDBGINFO]                  = "CollectDbgInfo",
  [RKG_DDI_QUERYDEPENDENTENGINEGROUP]       = "QueryDependentEngineGroup",
  [RKG_DDI_QUERYENGINESTATUS]               = "QueryEngineStatus",
  [RKG_DDI_RESETENGINE]                     = "ResetEngine",
  [RKG_DDI_GETNODEMETADATA]                 = "GetNodeMetadata",
  [RKG_DDI_QUERY_CHILD_RELATIONS]           = "QueryChildRelations",
  [RKG_DDI_QUERY_CHILD_STATUS]              = "QueryChildStatus",
  [RKG_DDI_QUERY_DEVICE_DESCRIPTOR]         = "QueryDeviceDescriptor",
  [RKG_DDI_GETSTANDARDALLOCATIONDRIVERDATA] = "GetStandardAllocationDriverData",
  [RKG_DDI_CALIBRATEGPUCLOCK]               = "CalibrateGpuClock",
  [RKG_DDI_FORMATHISTORYBUFFER]             = "FormatHistoryBuffer",
  [RKG_DDI_SETSTABLEPOWERSTATE]             = "SetStablePowerState",
  [RKG_DDI_SETVIRTUALMACHINEDATA]           = "SetVirtualMachineData",
  [RKG_DDI_DISPATCH_IO_REQUEST]             = "DispatchIoRequest",
  [RKG_DDI_CONTROL_ETW_LOGGING]             = "ControlEtwLogging",
  [RKG_DDI_QUERY_INTERFACE]                 = "QueryInterface",
  [RKG_DDI_CANCELCOMMAND]                   = "CancelCommand",
  [RKG_DDI_NOTIFY_ACPI_EVENT]               = "NotifyAcpiEvent",
  [RKG_DDI_QUERYADAPTERINFO]                = "QueryAdapterInfo",
  [RKG_DDI_ESCAPE]                          = "Escape",
  [RKG_DDI_CREATEPROCESS]                   = "CreateProcess",
  [RKG_DDI_DESTROYPROCESS]                  = "DestroyProcess",
  [RKG_DDI_SETROOTPAGETABLE]                = "SetRootPageTable",
  [RKG_DDI_GETROOTPAGETABLESIZE]            = "GetRootPageTableSize",
  [RKG_DDI_BUILDPAGINGBUFFER]               = "BuildPagingBuffer",
  // 显示 DDI（下标 47～62，顺序与 wddmif.h 的 RKG_DDI_* 一致）
  [RKG_DDI_IS_SUPPORTED_VIDPN]              = "IsSupportedVidPn",
  [RKG_DDI_ENUMVIDPNCOFUNCMODALITY]         = "EnumVidPnCofuncModality",
  [RKG_DDI_RECOMMENDFUNCTIONALVIDPN]        = "RecommendFunctionalVidPn",
  [RKG_DDI_SETVIDPNSOURCEVISIBILITY]        = "SetVidPnSourceVisibility",
  [RKG_DDI_COMMITVIDPN]                     = "CommitVidPn",
  [RKG_DDI_UPDATEACTIVEVIDPNPRESENTPATH]    = "UpdateActiveVidPnPresentPath",
  [RKG_DDI_QUERYVIDPNHWCAPABILITY]          = "QueryVidPnHWCapability",
  [RKG_DDI_RECOMMENDMONITORMODES]           = "RecommendMonitorModes",
  [RKG_DDI_SETVIDPNSOURCEADDRESS]           = "SetVidPnSourceAddress",
  [RKG_DDI_GETSCANLINE]                     = "GetScanLine",
  [RKG_DDI_SETPOINTERPOSITION]              = "SetPointerPosition",
  [RKG_DDI_SETPOINTERSHAPE]                 = "SetPointerShape",
  [RKG_DDI_SYSTEMDISPLAYENABLE]             = "SystemDisplayEnable",
  [RKG_DDI_SYSTEMDISPLAYWRITE]              = "SystemDisplayWrite",
  [RKG_DDI_STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP] = "StopDeviceAndReleasePostDisplayOwnership",
  [RKG_DDI_GETCHILDCONTAINERID]             = "GetChildContainerId",
  // 运行时电源的两个 DDI（下标 63、64）。64 超出 0xE01 的 ddi[]，计数在 GPU_VIDEO 的 RtpmDdi（见下面的打印）
  [RKG_DDI_SETPOWERCOMPONENTFSTATE]         = "SetPowerComponentFState",
  [RKG_DDI_POWERRUNTIMECONTROLREQUEST]      = "PowerRuntimeControlRequest",
};

// 超出 0xE01 的 ddi[] 的 DDI 计数名（下标 = GPU_VIDEO 的 RtpmDdi）：0xE01 的 ddi[] 已满，这一组只进 "ddi counts" 日志
static const PCSTR RkgRtpmDdiNames[RKG_VID_RTPM_DDI_SLOTS] = { "PowerRuntimeControlRequest", NULL };

// 一行多项的拼行缓冲：GpuLog 单行上限 512（log.c GPU_LOG_LINE_MAX）= 时间前缀 ~17 + "diag: <Why>: <What> (cont.):" ~60 +
// Buf 384，放不下就先打出去再续行
typedef struct _RKG_DIAG_LINE {
  PCSTR   Why;                  // RkgDiagLogCounters 的调用点（"stop device"）
  PCSTR   What;                 // "ddi counts" / "qai counts" / "qai unknown types (total N)"
  ULONG   Lines;                // 已打行数（第 2 行起标 "(cont.)"）
  size_t  Len;                  // Buf 已用字节（不含 NUL）
  CHAR    Buf[384];
} RKG_DIAG_LINE;

static VOID
RkgDiagLineFlush (_Inout_ RKG_DIAG_LINE *L)
{
  if (L->Len == 0 && L->Lines != 0) {
    return;                                          // 收尾：上一行刚好打完，没有剩余
  }
  GpuLog('I', "diag: %s: %s%s:%s", L->Why, L->What, (L->Lines != 0) ? " (cont.)" : "", (L->Len != 0) ? L->Buf : " (none)");
  L->Lines++;
  L->Len = 0;
  L->Buf[0] = '\0';
}

// 追加一项 " name=count"（HasIndex 时 " name(index)=count"）
static VOID
RkgDiagLineAdd (_Inout_ RKG_DIAG_LINE *L, _In_z_ PCSTR Name, _In_ BOOLEAN HasIndex, _In_ ULONG Index, _In_ LONG Count)
{
  CHAR   Item[80];
  size_t N = 0;

  if (HasIndex) {
    (VOID)RtlStringCbPrintfA(Item, sizeof(Item), " %s(%u)=%ld", Name, Index, Count);
  } else {
    (VOID)RtlStringCbPrintfA(Item, sizeof(Item), " %s=%ld", Name, Count);
  }
  (VOID)RtlStringCbLengthA(Item, sizeof(Item), &N);
  if (L->Len != 0 && L->Len + N >= sizeof(L->Buf)) {
    RkgDiagLineFlush(L);
  }
  RtlCopyMemory(L->Buf + L->Len, Item, N + 1);       // N < sizeof(Item) <= sizeof(Buf)：空缓冲一定放得下
  L->Len += N;
}

static VOID
RkgDiagLineBegin (_Out_ RKG_DIAG_LINE *L, _In_z_ PCSTR Why, _In_z_ PCSTR What)
{
  L->Why = Why;
  L->What = What;
  L->Lines = 0;
  L->Len = 0;
  L->Buf[0] = '\0';
}

// 诊断报告的两个类别（DiagRep.Enabled[] 的下标），供停止设备时的计数行。
static const PCSTR RkgDiagRepCatNames[RKG_DIAGREP_CAT_COUNT] = { "enabled_notifications", "enabled_progressions" };

// 显示诊断接口的拒绝与逐项失败原因（DispDiag.CauseCount[] 的下标），供停止设备时的计数行。
static const PCSTR RkgDispDiagCauseNames[RKG_DISP_DIAG_C_COUNT] = {
  "qi_no_display", "qi_version", "qi_buffer", "args", "size", "power", "no_display", "item_null", "item_fail"
};

// RKG_PGC_* → 日志 key（Diag.Pg[] 的下标；前 14 个与 0xE01 rkgpu_diag_paging 字段同名）
static const PCSTR RkgPgcNames[RKG_PGC_COUNT] = {
  [RKG_PGC_IMMEDIATE]         = "immediate",
  [RKG_PGC_RECORDS]           = "records",
  [RKG_PGC_EXECUTED]          = "executed",
  [RKG_PGC_INSUFFICIENT]      = "insufficient",
  [RKG_PGC_PTE_WRITTEN]       = "pte_written",
  [RKG_PGC_BAD]               = "bad",
  [RKG_PGC_RESERVED_HITS]     = "reserved_hits",
  [RKG_PGC_EVICT_NOTIFY]      = "evict_notify",
  [RKG_PGC_PROCESS_CREATED]   = "process_created",
  [RKG_PGC_PROCESS_DESTROYED] = "process_destroyed",
  [RKG_PGC_RESV_OK]           = "resv_ok",
  [RKG_PGC_RESV_FAIL]         = "resv_fail",
  [RKG_PGC_SET_ROOT]          = "set_root",
  [RKG_PGC_DC_CLEAN]          = "dc_clean",
  [RKG_PGC_RESV_REWRITE]      = "resv_rewrite",
  [RKG_PGC_RESV_UNLINK]       = "resv_unlink",
  [RKG_PGC_RESV_LEAF_WRITE]   = "resv_leaf_write",
  [RKG_PGC_LEAF_ALLOC]        = "leaf_alloc",
  [RKG_PGC_LEAF_FREE]         = "leaf_free",
  [RKG_PGC_LEAF_FAIL]         = "leaf_fail",
  [RKG_PGC_EXCL_MISMATCH]     = "excl_mismatch",
  [RKG_PGC_HALLOC_OURS]       = "halloc_ours",
  [RKG_PGC_HALLOC_FOREIGN]    = "halloc_foreign",
  [RKG_PGC_HALLOC_NULL]       = "halloc_null",
  [RKG_PGC_AS_FLUSH]          = "as_flush",
  [RKG_PGC_AS_FLUSH_FAIL]     = "as_flush_fail",
  [RKG_PGC_ROOT_AS_UPDATE]    = "root_as_update",
  [RKG_PGC_PROC_GONE]         = "proc_gone",
  [RKG_PGC_KOBJ_MAP]          = "kobj_map",
  [RKG_PGC_KOBJ_UNMAP]        = "kobj_unmap",
  [RKG_PGC_KOBJ_FAIL]         = "kobj_fail",
  [RKG_PGC_RESV_RELINK_L2]    = "resv_relink_l2",   // Level 2 项改写指向 GPU 内核驱动的 level-1 表
};

// wddmif.h：DDI 计数表 / QAI 类型计数表 / 未知 QAI 表各打 'I' 行（只打非零项；只读，不清零）。≤ DISPATCH
// 另打三组——分页操作计数 Diag.PgOp[]（"op(N)"）、分页标量计数
// Diag.Pg[]（RkgPgcNames）、分配与空包计数（Diag.Alloc* / NullSubmits）。新计数只进 RKG_DIAG 与日志。
_Use_decl_annotations_
VOID
RkgDiagLogCounters (PGPU_DEVICE Dev, PCSTR Why)
{
  RKG_DIAG_LINE L;
  CHAR          What[48];
  ULONG         i;
  LONG          C;

  if (Dev == NULL) {
    return;
  }
  RkgDiagLineBegin(&L, Why, "ddi counts");
  for (i = 0; i < RKG_DIAG_DDI_SLOTS; i++) {
    C = Dev->Diag.Ddi[i];
    if (C == 0) {
      continue;
    }
    if (i < RKG_DDI_NAME_COUNT && RkgDdiNames[i] != NULL) {
      RkgDiagLineAdd(&L, RkgDdiNames[i], FALSE, 0, C);
    } else {
      RkgDiagLineAdd(&L, "?", TRUE, i, C);
    }
  }
  /* 运行时电源的第二个 DDI：下标 64 起超出 0xE01 的 ddi[]，计数在 GPU_VIDEO 的 RtpmDdi（与 NewDdi、HwDdi 同法）。 */
  for (i = 0; i < RKG_VID_RTPM_DDI_SLOTS; i++) {
    C = Dev->Vid.RtpmDdi[i];
    if (C == 0) {
      continue;
    }
    if (RkgRtpmDdiNames[i] != NULL) {
      RkgDiagLineAdd(&L, RkgRtpmDdiNames[i], FALSE, 0, C);
    } else {
      RkgDiagLineAdd(&L, "?", TRUE, i, C);
    }
  }
  /* 2.9 / 3.0 / 3.2 新槽位的记录桩计数接在同一行，名字取自 ddilevel.h（不可达的下标打 "?(下标)"）。 */
  for (i = 0; i < RKG_DIAG_NEWDDI_SLOTS; i++) {
    const RKG_DDI_NEWSLOT_INFO *Slot = RkgDdiNewSlotInfo(i);

    C = Dev->Diag.NewDdi[i];
    if (C == 0) {
      continue;
    }
    RkgDiagLineAdd(&L, (Slot != NULL) ? Slot->Name : "?", (Slot == NULL), i, C);
  }
  /* 硬件调度一族的 DDI 计数接在同一行，名字取自 hwq_calc.c（每个新 DDI 一个计数器，
     供上板判断系统调了哪些 DDI）。 */
  for (i = 0; i < RKG_HWDDI_COUNT; i++) {
    C = Dev->Diag.HwDdi[i];
    if (C == 0) {
      continue;
    }
    RkgDiagLineAdd(&L, RkgHwDdiName(i), FALSE, 0, C);
  }
  RkgDiagLineFlush(&L);

  /* 诊断报告两个 DDI 的调用次数、已打开的集合与拒绝次数。它们不进 Diag.Ddi[]（那张表是 0xE01 的接口，已满
     64 项），计数存在 DiagRep；被调过才打这一行。 */
  if (Dev->DiagRep.QueryCalls != 0 || Dev->DiagRep.ControlCalls != 0) {
    RkgDiagLineBegin(&L, Why, "diag report counts");
    RkgDiagLineAdd(&L, "query", FALSE, 0, Dev->DiagRep.QueryCalls);
    RkgDiagLineAdd(&L, "control", FALSE, 0, Dev->DiagRep.ControlCalls);
    for (i = 0; i < RKG_DIAGREP_CAT_COUNT; i++) {
      RkgDiagLineAdd(&L, RkgDiagRepCatNames[i], FALSE, 0, Dev->DiagRep.Enabled[i]);
    }
    for (i = 0; i < RKG_DIAGREP_R_COUNT; i++) {
      RkgDiagLineAdd(&L, RkgDiagRepReasonName(i), FALSE, 0, Dev->DiagRep.RejectCount[i]);
    }
    RkgDiagLineFlush(&L);
  }

  /* 显示诊断接口的调用与引用计数、拒绝与逐项失败次数。它们不进 Diag.Ddi[]（那张表是 0xE01 的接口，已满 64 项），
     存在 DispDiag；本 GUID 被查询过、读法被调过或接口还被引用着时打这一行。 */
  if (Dev->DispDiag.QueryCalls != 0 || Dev->DispDiag.Refs != 0 || Dev->DispDiag.NonIntrCalls != 0 ||
      Dev->DispDiag.IntrCalls != 0) {
    RkgDiagLineBegin(&L, Why, "display diagnostics counts");
    RkgDiagLineAdd(&L, "query", FALSE, 0, Dev->DispDiag.QueryCalls);
    RkgDiagLineAdd(&L, "refs", FALSE, 0, Dev->DispDiag.Refs);
    RkgDiagLineAdd(&L, "nonintrusive", FALSE, 0, Dev->DispDiag.NonIntrCalls);
    RkgDiagLineAdd(&L, "intrusive", FALSE, 0, Dev->DispDiag.IntrCalls);
    for (i = 0; i < RKG_DISP_DIAG_C_COUNT; i++) {
      RkgDiagLineAdd(&L, RkgDispDiagCauseNames[i], FALSE, 0, Dev->DispDiag.CauseCount[i]);
    }
    RkgDiagLineFlush(&L);
  }

  RkgDiagLineBegin(&L, Why, "qai counts");
  for (i = 0; i < RKG_DIAG_QAI_SLOTS; i++) {
    C = Dev->Diag.Qai[i];
    if (C != 0) {
      RkgDiagLineAdd(&L, RkgQaiTypeName(i), TRUE, i, C);
    }
  }
  RkgDiagLineFlush(&L);

  (VOID)RtlStringCbPrintfA(What, sizeof(What), "qai unknown types (total %ld)", Dev->Diag.UnknownQaiTotal);
  RkgDiagLineBegin(&L, Why, What);
  for (i = 0; i < RKG_DIAG_UNKNOWN_QAI; i++) {
    LONG T = Dev->Diag.UnknownQai[i].Type;

    C = Dev->Diag.UnknownQai[i].Count;
    if (T != -1 && C != 0) {
      RkgDiagLineAdd(&L, RkgQaiTypeName((ULONG)T), TRUE, (ULONG)T, C);
    }
  }
  RkgDiagLineFlush(&L);

  // ---- 分页计数（原在 paging.c 模块级）与分配/空包计数 ----
  RkgDiagLineBegin(&L, Why, "paging op counts");
  for (i = 0; i < RKG_DIAG_PG_OPS; i++) {
    C = Dev->Diag.PgOp[i];
    if (C != 0) {
      RkgDiagLineAdd(&L, "op", TRUE, i, C);
    }
  }
  RkgDiagLineFlush(&L);

  RkgDiagLineBegin(&L, Why, "paging counts");
  for (i = 0; i < RKG_DIAG_PG_SLOTS; i++) {
    C = Dev->Diag.Pg[i];
    if (C == 0) {
      continue;
    }
    if (i < RKG_PGC_COUNT && RkgPgcNames[i] != NULL) {
      RkgDiagLineAdd(&L, RkgPgcNames[i], FALSE, 0, C);
    } else {
      RkgDiagLineAdd(&L, "?", TRUE, i, C);
    }
  }
  RkgDiagLineFlush(&L);

  RkgDiagLineBegin(&L, Why, "alloc counts");
  RkgDiagLineAdd(&L, "created", FALSE, 0, Dev->Diag.AllocCreated);
  RkgDiagLineAdd(&L, "destroyed", FALSE, 0, Dev->Diag.AllocDestroyed);
  RkgDiagLineAdd(&L, "freed", FALSE, 0, Dev->Diag.AllocFreed);
  RkgDiagLineAdd(&L, "opened", FALSE, 0, Dev->Diag.AllocOpened);
  RkgDiagLineAdd(&L, "closed", FALSE, 0, Dev->Diag.AllocClosed);
  RkgDiagLineAdd(&L, "rejected", FALSE, 0, Dev->Diag.AllocRejected);
  RkgDiagLineAdd(&L, "bad_handle", FALSE, 0, Dev->Diag.AllocBadHandle);
  RkgDiagLineAdd(&L, "resident_on", FALSE, 0, Dev->Diag.AllocResidentOn);
  RkgDiagLineAdd(&L, "resident_off", FALSE, 0, Dev->Diag.AllocResidentOff);
  RkgDiagLineAdd(&L, "residency_foreign", FALSE, 0, Dev->Diag.AllocResidencyForeign);
  RkgDiagLineAdd(&L, "null_submits", FALSE, 0, Dev->Diag.NullSubmits);
  RkgDiagLineFlush(&L);

  // 呈现计数。0xE03 的布局不含这一组，所以只在这里和每次 Present
  // 的日志行里出现；有显示上下文（GpuDisplay = 1 或 Vop2Irq = 1）且调用过才打这一行。rotate 一格只在 GpuDisplay = 1 时打；
  // blt_app_ctx 一格总是打，普通上下文的 Blt 在两个开关下都会被拒。
  if (Dev->Disp != NULL && Dev->Disp->PresentCalls != 0) {
    RkgDiagLineBegin(&L, Why, "disp present counts");
    RkgDiagLineAdd(&L, "calls", FALSE, 0, Dev->Disp->PresentCalls);
    RkgDiagLineAdd(&L, "flip", FALSE, 0, Dev->Disp->PresentKinds[RKG_DISP_PRESENT_FLIP]);
    RkgDiagLineAdd(&L, "blt", FALSE, 0, Dev->Disp->PresentKinds[RKG_DISP_PRESENT_BLT]);
    RkgDiagLineAdd(&L, "fill", FALSE, 0, Dev->Disp->PresentKinds[RKG_DISP_PRESENT_FILL]);
    RkgDiagLineAdd(&L, "other", FALSE, 0, Dev->Disp->PresentKinds[RKG_DISP_PRESENT_OTHER]);
    RkgDiagLineAdd(&L, "rejected", FALSE, 0, Dev->Disp->PresentReject);
    if (Dev->Disp->GpuDisplay != 0) { RkgDiagLineAdd(&L, "rotate", FALSE, 0, Dev->Disp->RotateReject); }
    RkgDiagLineAdd(&L, "blt_app_ctx", FALSE, 0, Dev->Disp->BltAppReject);   // 含只计数、没记详情行的
    // 翻页按分配的分类、独立翻转独占标志、降级与降级原因。每种降级原因各一格（downgrade_<key>）。
    RkgDiagLineAdd(&L, "flip_dwm_primary", FALSE, 0, Dev->Disp->FlipMain);
    RkgDiagLineAdd(&L, "flip_displayable", FALSE, 0, Dev->Disp->FlipDisplayable);
    RkgDiagLineAdd(&L, "flip_other", FALSE, 0, Dev->Disp->FlipOther);
    RkgDiagLineAdd(&L, "flip_ifex", FALSE, 0, Dev->Disp->FlipIfex);
    RkgDiagLineAdd(&L, "flip_downgraded", FALSE, 0, Dev->Disp->FlipDowngrade);
    RkgDiagLineAdd(&L, "flip_no_record", FALSE, 0, Dev->Disp->FlipNoRecord);
    {
      CHAR Key[40];

      for (i = RKG_DISP_DFLIP_R_WIDTH; i < RKG_DISP_DFLIP_R_COUNT; i++) {
        (VOID)RtlStringCbPrintfA(Key, sizeof(Key), "downgrade_%s", RkgDispCalcFlipDownKey((uint32_t)i));
        RkgDiagLineAdd(&L, Key, FALSE, 0, Dev->Disp->FlipDownReasons[i]);
      }
    }
    RkgDiagLineFlush(&L);
  }

  // 翻页诊断的转储（Parameters\FlipTrace 打开时才有内容；开关关时是空操作）。计数的口径提醒：
  // flip/blt 按 Present DDI 的标志分类（翻页模型的 Present 不走 Present DDI），flip_* 按翻页 DDI 收到的
  // 分配分类（模式切换与多平面叠加也计入）——两边的差值是模式切换一类，不是归类错误。逐条分辨看这里的
  // 转储与类别转变表。
  // 翻页分类计数按层另起一行 "disp flip counts"：层 0 三格取上面 flip_* 的同一组计数，层 1、层 2 取叠加层的分类计数。
  // 只在翻页诊断开着时写（叠加层只在开着时才分类），不看 PresentCalls——dwm 的帧走第 3 版多平面翻页时没有
  // Present 调用，上面那一行不出现。
  if (Dev->Disp != NULL) {
    uint32_t L0[RKG_DISP_FLIP_COUNT_CLASSES];
    uint32_t Ov[RKG_DISP_FLIP_TRACE_LAYERS - 1u][RKG_DISP_FLIP_COUNT_CLASSES];
    uint32_t Cells[RKG_DISP_FLIP_COUNT_CELLS];
    ULONG    Lay;
    ULONG    Cls;

    L0[RKG_DISP_FLIP_CLASS_MAIN] = (uint32_t)Dev->Disp->FlipMain;
    L0[RKG_DISP_FLIP_CLASS_DISPLAYABLE] = (uint32_t)Dev->Disp->FlipDisplayable;
    L0[RKG_DISP_FLIP_CLASS_OTHER] = (uint32_t)Dev->Disp->FlipOther;
    for (Lay = 0; Lay < RKG_DISP_FLIP_TRACE_LAYERS - 1u; Lay++) {
      for (Cls = 0; Cls < RKG_DISP_FLIP_COUNT_CLASSES; Cls++) {
        Ov[Lay][Cls] = (uint32_t)Dev->Disp->FlipOvClass[Lay][Cls];
      }
    }
    if (RkgDispCalcFlipCountsLine((Dev->Disp->FlipTrace != NULL) ? 1u : 0u, L0, Ov, Cells) != 0u) {
      RkgDiagLineBegin(&L, Why, "disp flip counts");
      for (Cls = 0; Cls < RKG_DISP_FLIP_COUNT_CELLS; Cls++) {
        RkgDiagLineAdd(&L, RkgDispCalcFlipCountKey((uint32_t)Cls), FALSE, 0, (LONG)Cells[Cls]);
      }
      RkgDiagLineFlush(&L);
    }
    RkgDispFlipTraceDump(Dev->Disp);
  }

  // 呈现 GPU 拷贝路线的计数（普通上下文的 Blt）。走过（写出过帧或拒绝过）才打一行。
  // 前四个数是总量；后面九格是拒绝原因的分类，每种原因只在第一次有详情行，这里给条数。
  if (Dev->Disp != NULL && (Dev->Disp->PBltFrames != 0 || Dev->Disp->PBltRejects != 0)) {
    RkgDiagLineBegin(&L, Why, "present blt gpu counts");
    RkgDiagLineAdd(&L, "frames", FALSE, 0, Dev->Disp->PBltFrames);
    RkgDiagLineAdd(&L, "ops", FALSE, 0, Dev->Disp->PBltOps);
    RkgDiagLineAdd(&L, "bytes", FALSE, 0, Dev->Disp->PBltBytes);
    RkgDiagLineAdd(&L, "rejected", FALSE, 0, Dev->Disp->PBltRejects);
    RkgDiagLineAdd(&L, "shape", TRUE, RKG_DISP_PBLT_I_SHAPE, Dev->Disp->PBltReasons[RKG_DISP_PBLT_I_SHAPE]);
    RkgDiagLineAdd(&L, "layout", TRUE, RKG_DISP_PBLT_I_LAYOUT, Dev->Disp->PBltReasons[RKG_DISP_PBLT_I_LAYOUT]);
    RkgDiagLineAdd(&L, "record", TRUE, RKG_DISP_PBLT_I_RECORD, Dev->Disp->PBltReasons[RKG_DISP_PBLT_I_RECORD]);
    RkgDiagLineAdd(&L, "fill", TRUE, RKG_DISP_PBLT_I_FILL, Dev->Disp->PBltReasons[RKG_DISP_PBLT_I_FILL]);
    RkgDiagLineAdd(&L, "dma", TRUE, RKG_DISP_PBLT_I_DMA, Dev->Disp->PBltReasons[RKG_DISP_PBLT_I_DMA]);
    RkgDiagLineAdd(&L, "private", TRUE, RKG_DISP_PBLT_I_PRIV, Dev->Disp->PBltReasons[RKG_DISP_PBLT_I_PRIV]);
    RkgDiagLineAdd(&L, "regs", TRUE, RKG_DISP_PBLT_I_REGS, Dev->Disp->PBltReasons[RKG_DISP_PBLT_I_REGS]);
    RkgDiagLineAdd(&L, "flags", TRUE, RKG_DISP_PBLT_I_FLAGS, Dev->Disp->PBltReasons[RKG_DISP_PBLT_I_FLAGS]);
    RkgDiagLineAdd(&L, "multipass", TRUE, RKG_DISP_PBLT_I_MULTIPASS,
                   Dev->Disp->PBltReasons[RKG_DISP_PBLT_I_MULTIPASS]);
    RkgDiagLineFlush(&L);
  }

  // 提交路径对呈现记录的分类计数。只计 Present 类包；bad 一格是"有 DMA 却没有可认的记录"（按空包完成），
  // reject 一格是记录自己的标志或版本自相矛盾（返返回 STATUS_INVALID_PARAMETER）。
  if (Dev->Disp != NULL && (Dev->Disp->PBltSubmits != 0 || Dev->Disp->PBltNullPkts != 0 ||
                            Dev->Disp->PBltBadPkts != 0 || Dev->Disp->PBltPktRejects != 0)) {
    RkgDiagLineBegin(&L, Why, "present blt submit counts");
    RkgDiagLineAdd(&L, "record", FALSE, 0, Dev->Disp->PBltSubmits);
    RkgDiagLineAdd(&L, "null", FALSE, 0, Dev->Disp->PBltNullPkts);
    RkgDiagLineAdd(&L, "bad", FALSE, 0, Dev->Disp->PBltBadPkts);
    RkgDiagLineAdd(&L, "reject", FALSE, 0, Dev->Disp->PBltPktRejects);
    RkgDiagLineFlush(&L);
  }

  // 呈现 GPU 拷贝的登记计数。只在有过登记 / 清除 / 拒绝时打一行，紧接在 0xE01 的计数行之前（这些计数不进 0xE01）。
  if (Dev->Eng != NULL) {
    RKG_WSTAT *W = &Dev->Eng->WStat;

    if (W->PBltRegs != 0 || W->PBltClears != 0 || W->PBltRejects != 0) {
      RkgDiagLineBegin(&L, Why, "present blt reg counts");
      RkgDiagLineAdd(&L, "regs", FALSE, 0, W->PBltRegs);
      RkgDiagLineAdd(&L, "overwrite", FALSE, 0, W->PBltOverwrites);
      RkgDiagLineAdd(&L, "clear", FALSE, 0, W->PBltClears);
      RkgDiagLineAdd(&L, "reject", FALSE, 0, W->PBltRejects);
      RkgDiagLineAdd(&L, "ctx", TRUE, RKG_PBLT_REG_R_CTX, W->PBltReasons[RKG_PBLT_REG_R_CTX]);
      RkgDiagLineAdd(&L, "system", TRUE, RKG_PBLT_REG_R_SYSTEM, W->PBltReasons[RKG_PBLT_REG_R_SYSTEM]);
      RkgDiagLineAdd(&L, "null", TRUE, RKG_PBLT_REG_R_NULL, W->PBltReasons[RKG_PBLT_REG_R_NULL]);
      RkgDiagLineAdd(&L, "fields", TRUE, RKG_PBLT_REG_R_FIELDS, W->PBltReasons[RKG_PBLT_REG_R_FIELDS]);
      RkgDiagLineFlush(&L);
    }
  }

  RkgWStatLog(Dev, Why);                             // 新路径计数（只进日志）
}

// status != STATUS_SUCCESS 记 'W'"ddi: <DDI 名> -> 0x<status>"，原样返回
static NTSTATUS
RkgDdiRet (_In_z_ PCSTR Name, _In_ NTSTATUS St)
{
  if (St != STATUS_SUCCESS) {
    GpuLog('W', "ddi: %s -> 0x%08x", Name, St);
  }
  return St;
}

/* ---- device.c 的生命周期 DDI ---- */

static NTSTATUS
RkgLogAddDevice (IN_CONST_PDEVICE_OBJECT PhysicalDeviceObject, OUT_PPVOID MiniportDeviceContext)
{
  return RkgDdiRet("AddDevice", RkgDxgkAddDevice(PhysicalDeviceObject, MiniportDeviceContext));
}

static NTSTATUS
RkgLogStartDevice (IN_CONST_PVOID MiniportDeviceContext, IN_PDXGK_START_INFO DxgkStartInfo, IN_PDXGKRNL_INTERFACE DxgkInterface,
                   OUT_PULONG NumberOfVideoPresentSources, OUT_PULONG NumberOfChildren)
{
  NTSTATUS St;

  // 引擎复位窗口表（hwq.c）按模块存，设备停了再启动时不会自己清：上一次启动里开着的窗口在这里关掉，写一行原因。
  // 此时中断还没连上，直接改。
  RkgHwqWinAbandonAll((PGPU_DEVICE)MiniportDeviceContext, "StartDevice");
  // 进度栅栏的暂扣表（hwq.c）同样按模块存：上一次启动留下的格在这里丢弃（组号按引擎从头编，留着会对上新组）。引擎与
  // 调度线程还没建，不取锁。
  RkgHwqHoldAbandonAll(NULL, "StartDevice");
  St = RkgDxgkStartDevice(MiniportDeviceContext, DxgkStartInfo, DxgkInterface, NumberOfVideoPresentSources, NumberOfChildren);

  // 显示上下文在 StartDevice 体内建立（RkgDispCreate）；本体成功返回后再屏蔽/清 pending/使能 VOP2
  // 中断。Disp == NULL（两个开关都为 0）时 RkgDispIrqInit 立即返回，不读写寄存器、不记日志。写不写由
  // RkgDispCalcIrqSetup 判定（有显示上下文且 VOP2 已映射），恢复接管时的 RkgDispIrqRearm 用同一个判定。
  // 失败只降级并记 'W'，不让 StartDevice 失败。
  if (NT_SUCCESS(St)) {
    (VOID)RkgDispIrqInit((PGPU_DEVICE)MiniportDeviceContext);
  }
  return RkgDdiRet("StartDevice", St);
}

static NTSTATUS
RkgLogStopDevice (IN_CONST_PVOID MiniportDeviceContext)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

  // 设备停止之后系统不会再调 ResumeHwEngine：开着的引擎复位窗口在入口关掉（hwq.c，中断还连着，经同步例程），写一行原因。
  RkgHwqWinAbandonAll(Dev, "StopDevice");
  // 拆除显示上下文前先关 VOP2 的 FS_FIELD，免得 RkgDispDestroy 解映射后还有 ISR 读 VOP2。
  // 只有显示上下文存在时才访问寄存器；StopDevice 体内还会做 GpuShutdownTeardown。
  if (Dev != NULL && Dev->Disp != NULL) {
    (VOID)RkgDispControlInterrupt(MiniportDeviceContext, DXGK_INTERRUPT_CRTC_VSYNC, FALSE);
  }
  return RkgDdiRet("StopDevice", RkgDxgkStopDevice(MiniportDeviceContext));
}

/* 本体成功返回时 GPU_DEVICE 已释放、日志文件已关：这里不访问 Dev，'W' 行只进环 */
static NTSTATUS
RkgLogRemoveDevice (IN_CONST_PVOID MiniportDeviceContext)
{
  return RkgDdiRet("RemoveDevice", RkgDxgkRemoveDevice(MiniportDeviceContext));
}

static NTSTATUS
RkgLogSetPowerState (IN_CONST_PVOID MiniportDeviceContext, IN_ULONG DeviceUid, IN_DEVICE_POWER_STATE DevicePowerState,
                     IN_POWER_ACTION ActionType)
{
  NTSTATUS St = RkgDxgkSetPowerState(MiniportDeviceContext, DeviceUid, DevicePowerState, ActionType);

  GpuLog('I', "ddi: SetPowerState uid 0x%x power state %d (D%d) action %d -> 0x%08x", DeviceUid, (int)DevicePowerState,
         (int)DevicePowerState - 1, (int)ActionType, St);
  return RkgDdiRet("SetPowerState", St);
}

/* ---- 运行时电源的两个 DDI（本体在 video_rtpm.c） ----
   本体自己写原因行（入参拒绝、同步完成的 W 行与已知 GUID 的状态行），这里不再经 RkgDdiRet 另记一条 W，与
   QueryAdapterInfo 的做法相同。计数也由本体在入口记（RKG_DDI_SETPOWERCOMPONENTFSTATE / _POWERRUNTIMECONTROLREQUEST）。 */
static NTSTATUS
RkgLogSetPowerComponentFState (IN_CONST_HANDLE DriverContext, UINT ComponentIndex, UINT FState)
{
  return RkgDxgkSetPowerComponentFState(DriverContext, ComponentIndex, FState);
}

static NTSTATUS
RkgLogPowerRuntimeControlRequest (IN_CONST_HANDLE DriverContext, IN LPCGUID PowerControlCode, IN OPTIONAL PVOID InBuffer,
                                  IN SIZE_T InBufferSize, OUT OPTIONAL PVOID OutBuffer, IN SIZE_T OutBufferSize,
                                  OUT OPTIONAL PSIZE_T BytesReturned)
{
  return RkgDxgkPowerRuntimeControlRequest(DriverContext, PowerControlCode, InBuffer, InBufferSize, OutBuffer,
                                           OutBufferSize, BytesReturned);
}

/* ---- paging.c 的进程与分页 DDI ---- */

static NTSTATUS APIENTRY
RkgLogCreateProcess (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CREATEPROCESS pArgs)
{
  HANDLE   hDxgk = NULL;
  UINT     Flags = 0;
  NTSTATUS St;

  if (pArgs != NULL) {
    hDxgk = pArgs->hDxgkProcess;
    Flags = pArgs->Flags.Value;
  }
  St = RkgDxgkCreateProcess(hAdapter, pArgs);
  GpuLog('I', "ddi: CreateProcess dxgk process %p flags 0x%x -> 0x%08x (kmd process %p)", hDxgk, Flags, St,
         (St == STATUS_SUCCESS && pArgs != NULL) ? pArgs->hKmdProcess : NULL);
  return RkgDdiRet("CreateProcess", St);
}

static NTSTATUS APIENTRY
RkgLogDestroyProcess (IN_CONST_HANDLE hAdapter, IN_CONST_HANDLE hKmdProcess)
{
  return RkgDdiRet("DestroyProcess", RkgDxgkDestroyProcess(hAdapter, hKmdProcess));
}

static NTSTATUS APIENTRY
RkgLogBuildPagingBuffer (IN_CONST_HANDLE hAdapter, IN_PDXGKARG_BUILDPAGINGBUFFER pBuildPagingBuffer)
{
  // 0xC01E0001（STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER）是分页缓冲放不下时的
  // 正常往返：系统接受这个码并换更大的缓冲重调（driver/paging.c 按 MultipassOffset 出下一
  // 块记录，计数器 insufficient 在数），每轮十几行的 'W' 是噪声，这一码不记日志；
  // 其它非成功返回码记 'W'（不经 RkgDdiRet，本入口自己写同一格式）。
  NTSTATUS St = RkgDxgkBuildPagingBuffer(hAdapter, pBuildPagingBuffer);

  if (St != STATUS_SUCCESS && St != STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER) {
    GpuLog('W', "ddi: BuildPagingBuffer -> 0x%08x", St);
  }
  return St;
}

/* ---- 本文件的设备、上下文与提交；分配本体在 alloc.c ---- */

static NTSTATUS APIENTRY
RkgLogCreateDevice (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CREATEDEVICE pCreateDevice)
{
  HANDLE   hRt = NULL;
  HANDLE   hKmd = NULL;
  UINT     Flags = 0;
  NTSTATUS St;

  if (pCreateDevice != NULL) {                       /* hDevice 进出复用、Flags 与出参 pInfo 同一 union：调用前取 */
    hRt = pCreateDevice->hDevice;
    Flags = pCreateDevice->Flags.Value;
    hKmd = pCreateDevice->hKmdProcess;
  }
  St = RkgDxgkCreateDevice(hAdapter, pCreateDevice);
  GpuLog('I', "ddi: CreateDevice rt %p flags 0x%x kmd process %p -> 0x%08x (device %p)", hRt, Flags, hKmd, St,
         (St == STATUS_SUCCESS && pCreateDevice != NULL) ? pCreateDevice->hDevice : NULL);
  return RkgDdiRet("CreateDevice", St);
}

static NTSTATUS APIENTRY
RkgLogDestroyDevice (IN_CONST_HANDLE hDevice)
{
  return RkgDdiRet("DestroyDevice", RkgDxgkDestroyDevice(hDevice));
}

static NTSTATUS APIENTRY
RkgLogCreateContext (IN_CONST_HANDLE hDevice, INOUT_PDXGKARG_CREATECONTEXT pCreateContext)
{
  HANDLE   hRt = NULL;
  UINT     Flags = 0;
  UINT     Node = 0;
  UINT     Affinity = 0;
  UINT     PrivSize = 0;
  NTSTATUS St;

  if (pCreateContext != NULL) {                      /* hContext 进出复用：调用前取 */
    hRt = pCreateContext->hContext;
    Flags = pCreateContext->Flags.Value;
    Node = pCreateContext->NodeOrdinal;
    Affinity = pCreateContext->EngineAffinity;
    PrivSize = pCreateContext->PrivateDriverDataSize;
  }
  St = RkgDxgkCreateContext(hDevice, pCreateContext);
  GpuLog('I', "ddi: CreateContext device %p rt %p flags 0x%x node %u affinity 0x%x private %u bytes -> 0x%08x (context %p)",
         hDevice, hRt, Flags, Node, Affinity, PrivSize, St,
         (St == STATUS_SUCCESS && pCreateContext != NULL) ? pCreateContext->hContext : NULL);
  return RkgDdiRet("CreateContext", St);
}

static NTSTATUS APIENTRY
RkgLogDestroyContext (IN_CONST_HANDLE hContext)
{
  return RkgDdiRet("DestroyContext", RkgDxgkDestroyContext(hContext));
}

static NTSTATUS APIENTRY
RkgLogSubmitCommandVirtual (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SUBMITCOMMANDVIRTUAL pSubmitCommand)
{
  return RkgDdiRet("SubmitCommandVirtual", RkgDxgkSubmitCommandVirtual(hAdapter, pSubmitCommand));
}

_IRQL_requires_(DISPATCH_LEVEL)
static NTSTATUS APIENTRY
RkgLogPreemptCommand (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_PREEMPTCOMMAND pPreemptCommand)
{
  return RkgDdiRet("PreemptCommand", RkgDxgkPreemptCommand(hAdapter, pPreemptCommand));
}

static NTSTATUS APIENTRY
RkgLogCreateAllocation (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CREATEALLOCATION pCreateAllocation)
{
  NTSTATUS St = RkgDxgkCreateAllocation(hAdapter, pCreateAllocation);
  LONG     Nth;                                      // 只记失败的（RkgDdiRet 只有一行状态码，这里带分配参数细节）

  if (St != STATUS_SUCCESS && pCreateAllocation != NULL && RkgObs(RKG_OBS_CREATE, &Nth)) {
    static const DXGK_ALLOCATIONUSAGEHINT Zero = { 0 };
    const DXGK_ALLOCATIONINFO            *I = (pCreateAllocation->NumAllocations != 0) ? pCreateAllocation->pAllocationInfo : NULL;
    const DXGK_ALLOCATIONUSAGEHINT       *H = (I != NULL && I->pAllocationUsageHint != NULL) ? I->pAllocationUsageHint : &Zero;

    GpuLog('W', "ddi: CreateAllocation #%ld -> 0x%08x: %u allocation(s) flags 0x%x resource priv %u; [0] priv %u hint v%u fmt %u %ux%u "
           "pitch %u; pid %p", Nth, St, pCreateAllocation->NumAllocations, pCreateAllocation->Flags.Value,
           pCreateAllocation->PrivateDriverDataSize, (I != NULL) ? I->PrivateDriverDataSize : 0, H->Version, (UINT)H->v1.Format,
           H->v1.Width, H->v1.Height, H->v1.Pitch, PsGetCurrentProcessId());
  }
  return RkgDdiRet("CreateAllocation", St);
}

static NTSTATUS APIENTRY
RkgLogDestroyAllocation (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_DESTROYALLOCATION pDestroyAllocation)
{
  return RkgDdiRet("DestroyAllocation", RkgDxgkDestroyAllocation(hAdapter, pDestroyAllocation));
}

static NTSTATUS APIENTRY
RkgLogDescribeAllocation (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_DESCRIBEALLOCATION pDescribeAllocation)
{
  NTSTATUS St = RkgDxgkDescribeAllocation(hAdapter, pDescribeAllocation);
  LONG     Nth;

  /* 标准分配返返回表面描述，共享表面也返回；成功 / 失败各用一个限频槽（失败不挤掉前 16 条成功），行里带描述来源，
     #N = 本类（成功 / 失败）累计次数 */
  if (pDescribeAllocation != NULL && NT_SUCCESS(St) && RkgObs(RKG_OBS_DESCRIBE, &Nth)) {
    GpuLog('I', "ddi: DescribeAllocation #%ld allocation %p flags 0x%x -> 0x%08x (%s): %ux%u fmt %u refresh %u/%u", Nth,
           pDescribeAllocation->hAllocation, pDescribeAllocation->Flags.Value, St,
           RkgAllocDescSource((PGPU_DEVICE)hAdapter, pDescribeAllocation->hAllocation), pDescribeAllocation->Width,
           pDescribeAllocation->Height, (UINT)pDescribeAllocation->Format, pDescribeAllocation->RefreshRate.Numerator,
           pDescribeAllocation->RefreshRate.Denominator);
  } else if (pDescribeAllocation != NULL && !NT_SUCCESS(St) && RkgObs(RKG_OBS_DESCRIBE_FAIL, &Nth)) {
    GpuLog('W', "ddi: DescribeAllocation #%ld allocation %p flags 0x%x -> 0x%08x (%s): 0x0 fmt 0", Nth, pDescribeAllocation->hAllocation,
           pDescribeAllocation->Flags.Value, St, RkgAllocDescSource((PGPU_DEVICE)hAdapter, pDescribeAllocation->hAllocation));
  }
  return St;      /* 不走 RkgDdiRet：它对每次失败记一条不限频的 W，上面的失败行已带状态码与来源 */
}

static NTSTATUS APIENTRY
RkgLogOpenAllocation (IN_CONST_HANDLE hDevice, IN_CONST_PDXGKARG_OPENALLOCATION pOpenAllocation)
{
  PRKG_DEVICE            D = RkgDeviceFromHandle(hDevice);
  DXGK_CREATEDEVICEFLAGS F;                          // GDI 设备上的或失败的才记
  NTSTATUS               St = RkgDxgkOpenAllocation(hDevice, pOpenAllocation);
  LONG                   Nth;

  F.Value = (D != NULL) ? D->CreateFlags : 0;
  if (pOpenAllocation != NULL && (St != STATUS_SUCCESS || F.GdiDevice) && RkgObs(RKG_OBS_OPEN, &Nth)) {
    const DXGK_OPENALLOCATIONINFO *I = (pOpenAllocation->NumAllocations != 0) ? pOpenAllocation->pOpenAllocation : NULL;

    GpuLog(St != STATUS_SUCCESS ? 'W' : 'I', "ddi: OpenAllocation #%ld device %p (flags 0x%x, pid %p) -> 0x%08x: %u allocation(s) "
           "flags 0x%x; [0] dxg 0x%x priv %u", Nth, hDevice, F.Value, (D != NULL) ? D->Pid : NULL, St, pOpenAllocation->NumAllocations,
           pOpenAllocation->Flags.Value, (I != NULL) ? (ULONG)I->hAllocation : 0, (I != NULL) ? I->PrivateDriverDataSize : 0);
  }
  return RkgDdiRet("OpenAllocation", St);
}

static NTSTATUS APIENTRY
RkgLogCloseAllocation (IN_CONST_HANDLE hDevice, IN_CONST_PDXGKARG_CLOSEALLOCATION pCloseAllocation)
{
  return RkgDdiRet("CloseAllocation", RkgDxgkCloseAllocation(hDevice, pCloseAllocation));
}

/* ---- TDR 与引擎 ---- */

static NTSTATUS APIENTRY CALLBACK
RkgLogResetFromTimeout (IN_CONST_HANDLE hAdapter)
{
  NTSTATUS St = RkgDxgkResetFromTimeout(hAdapter);

  GpuLog('I', "ddi: ResetFromTimeout -> 0x%08x", St);
  return RkgDdiRet("ResetFromTimeout", St);
}

static NTSTATUS APIENTRY CALLBACK
RkgLogRestartFromTimeout (IN_CONST_HANDLE hAdapter)
{
  NTSTATUS St = RkgDxgkRestartFromTimeout(hAdapter);

  GpuLog('I', "ddi: RestartFromTimeout -> 0x%08x", St);
  return RkgDdiRet("RestartFromTimeout", St);
}

static NTSTATUS APIENTRY
RkgLogCollectDbgInfo (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_COLLECTDBGINFO pCollectDbgInfo)
{
  NTSTATUS St = RkgDxgkCollectDbgInfo(hAdapter, pCollectDbgInfo);

  GpuLog('I', "ddi: CollectDbgInfo reason 0x%x buffer %llu bytes -> 0x%08x",
         (pCollectDbgInfo != NULL) ? pCollectDbgInfo->Reason : 0,
         (pCollectDbgInfo != NULL) ? (ULONG64)pCollectDbgInfo->BufferSize : 0ull, St);
  return RkgDdiRet("CollectDbgInfo", St);
}


static NTSTATUS APIENTRY
RkgLogCollectDiagnosticInfo (IN_CONST_PDEVICE_OBJECT PhysicalDeviceObject,
                             INOUT_PDXGKARG_COLLECTDIAGNOSTICINFO pCollectDiagnosticInfo)
{
  return RkgDdiRet("CollectDiagnosticInfo", RkgDxgkCollectDiagnosticInfo(PhysicalDeviceObject, pCollectDiagnosticInfo));
}

static NTSTATUS APIENTRY
RkgLogQueryDependentEngineGroup (IN_CONST_HANDLE hAdapter, INOUT_DXGKARG_QUERYDEPENDENTENGINEGROUP pQueryDependentEngineGroup)
{
  NTSTATUS St = RkgDxgkQueryDependentEngineGroup(hAdapter, pQueryDependentEngineGroup);

  GpuLog('I', "ddi: QueryDependentEngineGroup node %u engine %u -> 0x%08x (mask 0x%llx)",
         (pQueryDependentEngineGroup != NULL) ? pQueryDependentEngineGroup->NodeOrdinal : 0,
         (pQueryDependentEngineGroup != NULL) ? pQueryDependentEngineGroup->EngineOrdinal : 0, St,
         (St == STATUS_SUCCESS && pQueryDependentEngineGroup != NULL) ? pQueryDependentEngineGroup->DependentNodeOrdinalMask : 0ull);
  return RkgDdiRet("QueryDependentEngineGroup", St);
}

static NTSTATUS APIENTRY
RkgLogQueryEngineStatus (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_QUERYENGINESTATUS pQueryEngineStatus)
{
  NTSTATUS St = RkgDxgkQueryEngineStatus(hAdapter, pQueryEngineStatus);

  GpuLog('I', "ddi: QueryEngineStatus node %u engine %u -> 0x%08x (status 0x%x)",
         (pQueryEngineStatus != NULL) ? pQueryEngineStatus->NodeOrdinal : 0,
         (pQueryEngineStatus != NULL) ? pQueryEngineStatus->EngineOrdinal : 0, St,
         (St == STATUS_SUCCESS && pQueryEngineStatus != NULL) ? pQueryEngineStatus->EngineStatus.Value : 0);
  return RkgDdiRet("QueryEngineStatus", St);
}

static NTSTATUS APIENTRY
RkgLogResetEngine (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_RESETENGINE pResetEngine)
{
  return RkgDdiRet("ResetEngine", RkgDxgkResetEngine(hAdapter, pResetEngine));
}

static NTSTATUS APIENTRY
RkgLogEscape (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_ESCAPE pEscape)
{
  return RkgDdiRet("Escape", RkgDxgkEscape(hAdapter, pEscape));
}

static NTSTATUS APIENTRY
RkgLogGetNodeMetadata (IN_CONST_HANDLE hAdapter, UINT NodeOrdinalAndAdapterIndex, OUT_PDXGKARG_GETNODEMETADATA pGetNodeMetadata)
{
  NTSTATUS St = RkgDxgkGetNodeMetadata(hAdapter, NodeOrdinalAndAdapterIndex, pGetNodeMetadata);
  CHAR     Name[DXGK_MAX_METADATA_NAME_LENGTH];
  UINT     CtxSch = 0u;
  UINT     RingRel = 0u;
  UINT     MaxInFl = 0u;

  Name[0] = '\0';
  if (St == STATUS_SUCCESS && pGetNodeMetadata != NULL) {
    (VOID)RkgVidNodeFriendlyNameRead(pGetNodeMetadata->FriendlyName,
                                     (uint32_t)ARRAYSIZE(pGetNodeMetadata->FriendlyName), Name,
                                     (uint32_t)sizeof(Name));
    CtxSch = pGetNodeMetadata->Flags.ContextSchedulingSupported;
    RingRel = pGetNodeMetadata->Flags.RingBufferFenceRelease;
    MaxInFl = pGetNodeMetadata->Flags.MaxInFlightHwQueueBuffers;
  }
  GpuLog('I', "ddi: GetNodeMetadata node %u adapter %u -> 0x%08x (engine type %d, name \"%s\", sched %u/%u/%u)",
         NodeOrdinalAndAdapterIndex & 0xFFFFu, NodeOrdinalAndAdapterIndex >> 16, St,
         (St == STATUS_SUCCESS && pGetNodeMetadata != NULL) ? (int)pGetNodeMetadata->EngineType : -1, Name,
         CtxSch, RingRel, MaxInFl);
  return RkgDdiRet("GetNodeMetadata", St);
}

/* ---- 其余 DDI ---- */

static NTSTATUS
RkgLogQueryChildRelations (IN_CONST_PVOID MiniportDeviceContext,
                           _Inout_updates_bytes_(ChildRelationsSize) PDXGK_CHILD_DESCRIPTOR ChildRelations,
                           _In_ ULONG ChildRelationsSize)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  // GpuDisplay = 1 时路由到显示侧（两口表）；开关为 0 时走原本体。
  NTSTATUS St = (Dev != NULL && Dev->Disp != NULL && Dev->Disp->GpuDisplay != 0)
                    ? RkgDispQueryChildRelations(MiniportDeviceContext, ChildRelations, ChildRelationsSize)
                    : RkgDxgkQueryChildRelations(MiniportDeviceContext, ChildRelations, ChildRelationsSize);

  GpuLog('I', "ddi: QueryChildRelations size %u (%u descriptor(s)) -> 0x%08x", ChildRelationsSize,
         ChildRelationsSize / (ULONG)sizeof(DXGK_CHILD_DESCRIPTOR), St);
  return RkgDdiRet("QueryChildRelations", St);
}

static NTSTATUS
RkgLogQueryChildStatus (IN_CONST_PVOID MiniportDeviceContext, INOUT_PDXGK_CHILD_STATUS ChildStatus, IN_BOOLEAN NonDestructiveOnly)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  ULONG    Uid = 0;
  int      Type = -1;
  NTSTATUS St;

  if (ChildStatus != NULL) {
    Uid = ChildStatus->ChildUid;
    Type = (int)ChildStatus->Type;
  }
  St = (Dev != NULL && Dev->Disp != NULL && Dev->Disp->GpuDisplay != 0)
           ? RkgDispQueryChildStatus(MiniportDeviceContext, ChildStatus, NonDestructiveOnly)
           : RkgDxgkQueryChildStatus(MiniportDeviceContext, ChildStatus, NonDestructiveOnly);
  GpuLog('I', "ddi: QueryChildStatus uid %u type %d non-destructive %u -> 0x%08x", Uid, Type, (ULONG)NonDestructiveOnly, St);
  return RkgDdiRet("QueryChildStatus", St);
}

static NTSTATUS
RkgLogQueryDeviceDescriptor (IN_CONST_PVOID MiniportDeviceContext, IN_ULONG ChildUid, INOUT_PDXGK_DEVICE_DESCRIPTOR DeviceDescriptor)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  ULONG    Offset = 0;
  ULONG    Length = 0;
  NTSTATUS St;

  if (DeviceDescriptor != NULL) {
    Offset = DeviceDescriptor->DescriptorOffset;
    Length = DeviceDescriptor->DescriptorLength;
  }
  St = (Dev != NULL && Dev->Disp != NULL && Dev->Disp->GpuDisplay != 0)
           ? RkgDispQueryDeviceDescriptor(MiniportDeviceContext, ChildUid, DeviceDescriptor)
           : RkgDxgkQueryDeviceDescriptor(MiniportDeviceContext, ChildUid, DeviceDescriptor);
  GpuLog('I', "ddi: QueryDeviceDescriptor uid %u offset %u length %u -> 0x%08x", ChildUid, Offset, Length, St);
  return RkgDdiRet("QueryDeviceDescriptor", St);
}

static NTSTATUS APIENTRY
RkgLogGetStandardAllocationDriverData (IN_CONST_HANDLE hAdapter,
                                       INOUT_PDXGKARG_GETSTANDARDALLOCATIONDRIVERDATA pGetStandardAllocationDriverData)
{
  DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA *A = pGetStandardAllocationDriverData;
  NTSTATUS St = RkgDxgkGetStandardAllocationDriverData(hAdapter, A);
  UINT     Type = (A != NULL) ? (UINT)A->StandardAllocationType : 0, W = 0, H = 0, Fmt = 0, Gdi = 0, Pitch = 0;
  LONG     Nth;

  /* 类型 1～4 的表面数据都以 Width、Height 开头，1/2/4 第三项是 Format（3 暂存没有），GDI 另有 Type；Pitch 出参在
     2 影子 +12、3 暂存 +8、4 GDI +20（1 主表面没有）（d3dkmdt.h 的 D3DKMDT_SHAREDPRIMARYSURFACEDATA 等四个结构）。本体在 alloc.c 实做 */
  if (Type >= D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE && Type <= D3DKMDT_STANDARDALLOCATION_GDISURFACE &&
      A->pCreateStagingSurfaceData != NULL) {
    W = A->pCreateStagingSurfaceData->Width;
    H = A->pCreateStagingSurfaceData->Height;
    Fmt = (Type != D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE) ? (UINT)A->pCreateShadowSurfaceData->Format : 0;
    Gdi = (Type == D3DKMDT_STANDARDALLOCATION_GDISURFACE) ? (UINT)A->pCreateGdiSurfaceData->Type : 0;
    Pitch = (Type == D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE)  ? A->pCreateShadowSurfaceData->Pitch :
            (Type == D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE) ? A->pCreateStagingSurfaceData->Pitch :
            (Type == D3DKMDT_STANDARDALLOCATION_GDISURFACE)     ? A->pCreateGdiSurfaceData->Pitch : 0;
  }
  if (RkgObs(RKG_OBS_GETSTD, &Nth)) {
    GpuLog(NT_SUCCESS(St) ? 'I' : 'W', "ddi: GetStandardAllocationDriverData #%ld type %u %ux%u fmt %u gdi type %u -> 0x%08x: pitch %u "
           "alloc priv %u (buffer %p) resource priv %u", Nth, Type, W, H, Fmt, Gdi, St, Pitch,
           (A != NULL) ? A->AllocationPrivateDriverDataSize : 0, (A != NULL) ? A->pAllocationPrivateDriverData : NULL,
           (A != NULL) ? A->ResourcePrivateDriverDataSize : 0);
  }
  return RkgDdiRet("GetStandardAllocationDriverData", St);
}

/* 本体 max DISPATCH；GpuLog 在 DISPATCH 可用 */
static NTSTATUS APIENTRY
RkgLogCalibrateGpuClock (IN_CONST_HANDLE hAdapter, IN UINT32 NodeOrdinal, IN UINT32 EngineOrdinal,
                         OUT_PDXGKARG_CALIBRATEGPUCLOCK pClockCalibration)
{
  NTSTATUS St = RkgDxgkCalibrateGpuClock(hAdapter, NodeOrdinal, EngineOrdinal, pClockCalibration);

  GpuLog('I', "ddi: CalibrateGpuClock node %u engine %u -> 0x%08x (frequency %llu)", NodeOrdinal, EngineOrdinal, St,
         (St == STATUS_SUCCESS && pClockCalibration != NULL) ? (ULONG64)pClockCalibration->GpuFrequency : 0ull);
  return RkgDdiRet("CalibrateGpuClock", St);
}

_IRQL_requires_(DISPATCH_LEVEL)
static NTSTATUS APIENTRY
RkgLogFormatHistoryBuffer (IN_CONST_HANDLE hContext, IN DXGKARG_FORMATHISTORYBUFFER* pFormatData)
{
  return RkgDdiRet("FormatHistoryBuffer", RkgDxgkFormatHistoryBuffer(hContext, pFormatData));
}

static NTSTATUS APIENTRY
RkgLogSetVirtualMachineData (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETVIRTUALMACHINEDATA Args)
{
  NTSTATUS St = RkgDxgkSetVirtualMachineData(hAdapter, Args);

  GpuLog('I', "ddi: SetVirtualMachineData worker %p flags 0x%x -> 0x%08x", (Args != NULL) ? Args->hKmdVmWorkerProcess : NULL,
         (Args != NULL) ? Args->Flags.Value : 0, St);
  return RkgDdiRet("SetVirtualMachineData", St);
}

static NTSTATUS
RkgLogDispatchIoRequest (IN_CONST_PVOID MiniportDeviceContext, IN_ULONG VidPnSourceId, IN_PVIDEO_REQUEST_PACKET VideoRequestPacket)
{
  return RkgDdiRet("DispatchIoRequest", RkgDxgkDispatchIoRequest(MiniportDeviceContext, VidPnSourceId, VideoRequestPacket));
}

static NTSTATUS
RkgLogQueryInterface (IN_CONST_PVOID MiniportDeviceContext, IN_PQUERY_INTERFACE Qi)
{
  NTSTATUS           St = RkgDxgkQueryInterface(MiniportDeviceContext, Qi);
  const GUID        *G = (Qi != NULL) ? Qi->InterfaceType : NULL;
  const RKG_QI_DESC *Named = (G != NULL) ? RkgQiLookup(G) : NULL;

  if (G != NULL) {
    /* GUID 后写接口名；返返回 STATUS_NOT_SUPPORTED 时在末尾写原因。名表外的只写 GUID。 */
    if (Named != NULL) {
      const char *Why = (St == STATUS_NOT_SUPPORTED) ? Named->Why : NULL;

      /* 已提供的接口在核对失败时另写首次 W 与累计次数，I 行不追加会误导的 provided。 */
      if (Why != NULL && strcmp(Why, RKG_QI_WHY_PROVIDED) == 0) {
        Why = NULL;
      }

      GpuLog('I', "ddi: QueryInterface {" RKG_GUID_FMT "} (%s) version %u size %u "
             "uid 0x%x -> 0x%08x%s%s",
             RKG_GUID_ARGS(*G), Named->Name, (ULONG)Qi->Version, (ULONG)Qi->Size, Qi->DeviceUid, St,
             (Why != NULL) ? ": " : "", (Why != NULL) ? Why : "");
      if (Why != NULL && RkgQiIsOpmV1(G)) {
        /* OPM 第 1 版每次添加设备只被系统问一次：紧接它写一行受保护内容能力汇总 */
        GpuLog('I', "protected content: OPM not provided (no OPM certificate), HDCP not implemented, protected session "
               "DDIs not provided, no VPR and no hardware-protected allocations");
      }
    } else {
      GpuLog('I', "ddi: QueryInterface {" RKG_GUID_FMT "} version %u size %u uid 0x%x -> 0x%08x",
             RKG_GUID_ARGS(*G), (ULONG)Qi->Version, (ULONG)Qi->Size, Qi->DeviceUid, St);
    }
  } else {
    GpuLog('I', "ddi: QueryInterface (no interface GUID, args %p) -> 0x%08x", Qi, St);
  }
  if (Named != NULL && St == STATUS_NOT_SUPPORTED) {
    return St;                    /* 名表内的接口：原因已写在 I 行末尾，不再经 RkgDdiRet 记 W 行；名表外的照旧记 */
  }
  // 散热接口已按原因写首次 W 并计数，缓冲不足不再追加重复的通用 W。
  if (G != NULL && IsEqualGUID(G, &RkgThermalCoolingGuid) && St == STATUS_BUFFER_TOO_SMALL) {
    return St;
  }
  return RkgDdiRet("QueryInterface", St);
}

static NTSTATUS APIENTRY
RkgLogCancelCommand (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_CANCELCOMMAND pCancelCommand)
{
  return RkgDdiRet("CancelCommand", RkgDxgkCancelCommand(hAdapter, pCancelCommand));
}

static NTSTATUS
RkgLogNotifyAcpiEvent (IN_CONST_PVOID MiniportDeviceContext, IN_DXGK_EVENT_TYPE EventType, IN_ULONG Event, IN_PVOID Argument,
                       OUT_PULONG AcpiFlags)
{
  return RkgDdiRet("NotifyAcpiEvent", RkgDxgkNotifyAcpiEvent(MiniportDeviceContext, EventType, Event, Argument, AcpiFlags));
}

// =====================================================================================================================
// 9. Display 变体专有的桩。只在 !RKG_MCDM 编入、只在 DriverEntry 挂。
//    dxgkrnl!ADAPTER_RENDER::CreateRenderCore 对非 ComputeOnly 适配器要求 SubmitCommand / ControlInterrupt / Present 非 NULL
//    （缺则 triage 0x21A "Not all the render relevant DDIs are NULL." → STATUS_REVISION_MISMATCH，设备报 Code 43）。
//    MCDM 变体由 dxgkrnl CheckMcdmDdiOverall 自填 DefaultDdiSubmitCommand / DefaultDdiPresent（返返回 STATUS_NOT_SUPPORTED）并豁免
//    ControlInterrupt，所以 MCDM 不挂。行为照 dxgkrnl 的默认桩：记日志、返返回 NOT_SUPPORTED；ControlInterrupt 返返回 NOT_IMPLEMENTED
//    （桩没有 VSync 的实现；有显示上下文时 CRTC_VSYNC 转给显示一侧）。不计数（RKG_DDI_* 不含这三项）、不加锁、不分配；SubmitCommand 在 DISPATCH 级来，GpuLog 可记。
//    Present 对 Flip 类呈现返返回 STATUS_SUCCESS、不写 DMA；Blt / ColorFill 见 RkgDxgkPresentStub。MCDM 变体的
//    DefaultDdiPresent 一律 NOT_SUPPORTED，Flip 类呈现在 MCDM 上到不了这里。
// =====================================================================================================================
#if !(defined(RKG_MCDM) && RKG_MCDM)

static NTSTATUS APIENTRY
RkgDxgkSubmitCommandStub (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SUBMITCOMMAND pSubmitCommand)
{
  static const DXGKARG_SUBMITCOMMAND Zero = { 0 };
  const DXGKARG_SUBMITCOMMAND       *S = (pSubmitCommand != NULL) ? pSubmitCommand : &Zero;
  LONG                               Nth;

  UNREFERENCED_PARAMETER(hAdapter);
  if (RkgObs(RKG_OBS_SUBMIT, &Nth)) {
    GpuLog('E', "ddi: SubmitCommand #%ld context %p fence %u flags 0x%x dma [%u, %u) -> STATUS_NOT_SUPPORTED (only "
           "SubmitCommandVirtual)", Nth, S->hContext, S->SubmissionFenceId, S->Flags.Value, S->DmaBufferSubmissionStartOffset,
           S->DmaBufferSubmissionEndOffset);
  }
  return STATUS_NOT_SUPPORTED;
}

/* 普通（应用）上下文上的 Blt / ColorFill 被拒时另记一行，回答改由 GPU
   拷贝之前要确认的事：用户态的私有数据能否到这里（大小与头 16 字节）、系统给的 DMA 缓冲在哪、源与目的是哪两个分配、
   三者在应用进程的 GPU 页表里有没有映射。只读、不改回码。前 RKG_DISP_BLT_APP_LOG_FIRST 条逐条记，之后只计数。 */
static VOID
RkgLogBltOnAppContext (_In_ PRKG_CONTEXT C, _In_ const DXGKARG_PRESENT *P, _In_ BOOLEAN Known,
                       _In_ const RKG_DISP_BLT_PROBE *Probe, _In_ NTSTATUS St)
{
  static const CHAR  Hex[] = "0123456789abcdef";
  static const PCSTR MapName[3] = { "n/a", "yes", "no" };    // 下标 = RKG_DISP_BLT_MAP_*
  UCHAR              Head[16];
  CHAR               HeadText[48];
  ULONG              HeadLen = 0;
  NTSTATUS           ReadSt = STATUS_SUCCESS;
  PCSTR              Where = "null";
  HANDLE             SrcHandle = NULL;
  HANDLE             DstHandle = NULL;
  ULONG64            Va[3] = { 0, 0, 0 };                   // 源、目的、DMA 缓冲
  ULONG              Map[3];
  ULONG64            Pa[3];
  PCSTR              WalkWhy = "ok";
  NTSTATUS           WalkSt;
  LONG               Nth;
  ULONG              i;
  size_t             n = 0;

  Nth = InterlockedIncrement(&C->Dev->Disp->BltAppReject);
  if (Nth > (LONG)RKG_DISP_BLT_APP_LOG_FIRST) {
    return;
  }

  // 运行时转来的指针可能在用户空间，按 CreateContext 读私有数据的口径在 __try 里拷
  RtlZeroMemory(Head, sizeof(Head));
  if (P->pPrivateDriverData != NULL) {
    Where = ((ULONG_PTR)P->pPrivateDriverData >= (ULONG_PTR)MM_SYSTEM_RANGE_START) ? "kernel" : "user";
    HeadLen = (P->PrivateDriverDataSize < (UINT)sizeof(Head)) ? P->PrivateDriverDataSize : (ULONG)sizeof(Head);
    __try {
      RtlCopyMemory(Head, P->pPrivateDriverData, HeadLen);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      ReadSt = GetExceptionCode();
      HeadLen = 0;
    }
  }
  if (!NT_SUCCESS(ReadSt)) {
    (VOID)RtlStringCbPrintfA(HeadText, sizeof(HeadText), "unreadable 0x%08x", (ULONG)ReadSt);
  } else {
    for (i = 0; i < HeadLen; i++) {                          // 按内存顺序逐字节，4 字节一组
      if (i != 0 && (i % 4u) == 0) {
        HeadText[n++] = ' ';
      }
      HeadText[n++] = Hex[Head[i] >> 4];
      HeadText[n++] = Hex[Head[i] & 0xFu];
    }
    HeadText[n] = '\0';
  }

  // 句柄与 VA 只取布局探测的结果（RkgDispBltProbe 是 pAllocationInfo 唯一的读者）：认不出时探测仍按项数填了句柄的原值，
  // VA 只在认出时才有
  SrcHandle = Probe->SrcHandle;
  DstHandle = Probe->DstHandle;
  if (Known) {
    Va[0] = Probe->SrcVa;
    Va[1] = Probe->DstVa;
  }
  Va[2] = P->DmaBufferGpuVirtualAddress;
  WalkSt = RkgDispBltQueryMapped(C->Device->hKmdProcess, 3u, Va, Map, Pa, &WalkWhy);
  for (i = 0; i < 3u; i++) {
    if (Map[i] > RKG_DISP_BLT_MAP_NO) {
      Map[i] = RKG_DISP_BLT_MAP_NA;
    }
  }

  GpuLog('W', "ddi: app-context blt #%ld/%u context %p flags 0x%x src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u "
         "dma %u va %llx priv %u @%s [%s] allocs src %u dst %u layout %u src [%p seg %u va %llx] dst [%p seg %u va %llx] "
         "mapped src %s dst %s dma %s%s%s%s -> 0x%08x", Nth, RKG_DISP_BLT_APP_LOG_FIRST, C, P->Flags.Value,
         P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top,
         P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, P->DmaSize, P->DmaBufferGpuVirtualAddress,
         P->PrivateDriverDataSize, Where, HeadText, P->NumSrcAllocations, P->NumDstAllocations,
         Known ? Probe->Layout : RKG_DISP_BLT_LAYOUT_NONE, SrcHandle, Known ? Probe->SrcSeg : 0, Va[0], DstHandle,
         Known ? Probe->DstSeg : 0, Va[1], MapName[Map[0]], MapName[Map[1]], MapName[Map[2]],
         NT_SUCCESS(WalkSt) ? "" : " (", NT_SUCCESS(WalkSt) ? "" : WalkWhy, NT_SUCCESS(WalkSt) ? "" : ")", (ULONG)St);
}

/* 把上下文里的呈现 GPU 拷贝登记（RKG_PRESENT_BLT_REG，48 B）拷到调用方的栈上。锁只护这次复制，
   临界区里不输出日志（Escape 与 Present 都在 PASSIVE，冲突只有另一条线程在登记或清除）。返返回 TRUE = 这个上下文
   登记过（此后每帧走 GPU 拷贝），FALSE = 没登记（照旧按"普通上下文上的 Blt"拒绝）。 */
static BOOLEAN
RkgPbltRegCopy (_In_ PRKG_CONTEXT C, _Out_ RKG_PRESENT_BLT_REG *Reg)
{
  KIRQL   Irql;
  BOOLEAN Has;

  KeAcquireSpinLock(&C->PBltLock, &Irql);
  Has = C->PBltValid;
  if (Has) {
    *Reg = C->PBltReg;
  }
  KeReleaseSpinLock(&C->PBltLock, Irql);
  return Has;
}

/* 呈现入参的首见表：按"上下文种类 + DXGK_PRESENTFLAGS 原值"分组，每组第一次写一整行，之后只计数，每满
   RKG_PRESENT_COMBO_EVERY 次写一行累计数。用途：截屏、独立翻转与输出复制时系统交来哪几种 Present 要从日志里
   读出来，而 RkgObs 的限频是所有种类共用一个计数，前 16 次之后只剩每 256 次一条，少见的组合（例如独立翻转时
   dxgkrnl 不带上下文调来的 RedirectedFlip，或输出复制的位块拷贝）会被淹没。表满时多出来的组合只计一个总数，
   第一次写一行。只加日志，不改回码与分路。
   表项的键：高 32 位 = 种类 + 1（0 表示空槽），低 32 位 = Flags.Value。种类：0 不带上下文（hContext 为空，
   SupportContextlessPresent 的调用），1 空上下文，2 普通上下文，3 句柄认不出。 */
#define RKG_PRESENT_COMBO_SLOTS 16u
#define RKG_PRESENT_COMBO_EVERY 4096
static volatile LONG64 RkgPresentComboKey[RKG_PRESENT_COMBO_SLOTS];
static volatile LONG   RkgPresentComboCount[RKG_PRESENT_COMBO_SLOTS];
static volatile LONG   RkgPresentComboOverflow;

static VOID
RkgPresentComboNote (_In_opt_ HANDLE hContext, _In_opt_ PRKG_CONTEXT C, _In_ const DXGKARG_PRESENT *P)
{
  static const PCSTR KindName[4] = { "no context", "null context", "app context", "unknown handle" };
  const ULONG        Kind = (hContext == NULL) ? 0u : (C == NULL) ? 3u : C->Null ? 1u : 2u;
  const LONG64       Key = ((LONG64)(Kind + 1u) << 32) | (LONG64)P->Flags.Value;
  ULONG              i;
  LONG               Nth = 0;

  for (i = 0; i < RKG_PRESENT_COMBO_SLOTS; i++) {
    LONG64 Cur = RkgPresentComboKey[i];

    if (Cur == 0) {
      Cur = InterlockedCompareExchange64(&RkgPresentComboKey[i], Key, 0);
      if (Cur == 0) {
        Cur = Key;                                   // 本次占下这一槽
      }
    }
    if (Cur == Key) {
      Nth = InterlockedIncrement(&RkgPresentComboCount[i]);
      break;
    }
  }
  if (i == RKG_PRESENT_COMBO_SLOTS) {
    if (InterlockedIncrement(&RkgPresentComboOverflow) == 1) {
      GpuLog('W', "ddi: Present combo table full (%u slots): %s flags 0x%x and later new combinations are only counted",
             RKG_PRESENT_COMBO_SLOTS, KindName[Kind], P->Flags.Value);
    }
    return;
  }
  if (Nth == 1) {
    /* 不带上下文、带 RedirectedFlip、不带 FlipWithMultiPlaneOverlay 时（独立翻转令牌的通知，另可带立体声
       三位 0x100、0x200、0x400），pAllocationInfo 是 DXGK_PRESENTALLOCATIONINFO 数组，写出第一项。令牌通知
       也可能另带 FlipWithMultiPlaneOverlay（0x1000）：按头文件这个联合此时可能是
       DXGK_PRESENTMULTIPLANEOVERLAYINFO，不读，只写标志与计数。其它组合的这个联合按别的类型解释（位块由
       dispout_blt.c 按布局探测），这里同样不读。 */
    if (Kind == 0u && P->Flags.RedirectedFlip && !P->Flags.FlipWithMultiPlaneOverlay && P->NumSrcAllocations != 0 &&
        P->pAllocationInfo != NULL) {
      const DXGK_PRESENTALLOCATIONINFO *A = P->pAllocationInfo;

      GpuLog('I', "ddi: Present combo #%lu first seen: %s flags 0x%x interval %d dma %u priv %u allocs src %u dst %u "
             "src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u; src[0] alloc %p va %llx seg %u", i, KindName[Kind],
             P->Flags.Value, (int)P->FlipInterval, P->DmaSize, P->PrivateDriverDataSize, P->NumSrcAllocations,
             P->NumDstAllocations, P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left,
             P->DstRect.top, P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, A[0].hDeviceSpecificAllocation,
             A[0].AllocationVirtualAddress, (ULONG)A[0].SegmentId);
    } else {
      GpuLog('I', "ddi: Present combo #%lu first seen: %s %p flags 0x%x interval %d dma %u priv %u allocs src %u dst %u "
             "src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u color 0x%x", i, KindName[Kind], hContext, P->Flags.Value,
             (int)P->FlipInterval, P->DmaSize, P->PrivateDriverDataSize, P->NumSrcAllocations, P->NumDstAllocations,
             P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top,
             P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, P->Color);
    }
  } else if ((Nth % RKG_PRESENT_COMBO_EVERY) == 0) {
    GpuLog('I', "ddi: Present combo #%lu: %s flags 0x%x seen %ld times", i, KindName[Kind], P->Flags.Value, Nth);
  }
}

static NTSTATUS APIENTRY
RkgDxgkPresentStub (IN_CONST_HANDLE hContext, INOUT_PDXGKARG_PRESENT pPresent)
{
  static const DXGKARG_PRESENT Zero = { 0 };
  const DXGKARG_PRESENT       *P = (pPresent != NULL) ? pPresent : &Zero;
  PRKG_CONTEXT                 C = RkgContextFromHandle(hContext);
  PRKG_DISP                    Disp = (C != NULL && C->Dev != NULL) ? C->Dev->Disp : NULL;
  uint32_t                     Kind = RkgDispCalcPresentClass(P->Flags.Value);
  LONG                         Nth;

  /* 有显示上下文时按四类计数；返返回 NOT_SUPPORTED 的另计一个总数。开关不设（Disp == NULL）时
     不访问任何状态，日志与返回码与没有显示上下文时相同。 */
  if (Disp != NULL) {
    InterlockedIncrement(&Disp->PresentCalls);
    InterlockedIncrement(&Disp->PresentKinds[Kind]);
  }
  RkgPresentComboNote(hContext, C, P);              // 只记日志：每种上下文 + 标志组合第一次写全，之后计数

  /* Present 带 DXGK_PRESENTFLAGS.Rotate（0x80）时，系统要求驱动在拷贝里把内容转到屏幕的方向
     [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_presentflags]。
     本驱动的旋转由系统合成时完成（路径支持只报 Offset0，见 dispout_vidpn.c 的 EnumVidPnCofuncModality），
     不写扫描地址、不做逐帧旋转，所以按"不支持的标志位"返返回 STATUS_NOT_SUPPORTED 并单独计数。
     dxgkrnl 对非 0 返回只记一条"非法 NTSTATUS" triage，然后按成功继续，不会让适配器失败
     [参考: docs/external/dxgkrnl/flip-vsync.md]。
     只在 GpuDisplay = 1 的显示路径上判：Vop2Irq 单独打开或两个开关都不设时不判。 */
  if (Disp != NULL && Disp->GpuDisplay != 0 && P->Flags.Rotate) {
    InterlockedIncrement(&Disp->RotateReject);
    if (RkgObs(RKG_OBS_PRESENT, &Nth)) {
      GpuLog('W', "ddi: Present #%ld rotate flags 0x%x context %p -> STATUS_NOT_SUPPORTED (no driver-side rotation, "
             "composed by the system)", Nth, P->Flags.Value, hContext);
    }
    return STATUS_NOT_SUPPORTED;
  }

  /* Flip 类 Present（dwm 的 Flip 帧经 pfnPresentCb 进来）返回成功、不写 DMA——一字节不写、输出字段原样
     （pDmaBuffer / DmaSize / pDmaBufferPrivateData 不动），之后 dxgkrnl 的提交是空包，RkgSubmitUser 按空包按序完成。没有可翻的显示：
     帧由 IDD 经 D3D 用户态驱动读回取走，这里只是让 dxgkrnl 放行。Blt / ColorFill 仍下面的 NOT_SUPPORTED（不做 CPU blt） */
  if (!P->Flags.Blt && !P->Flags.ColorFill &&
      (P->Flags.Flip || P->Flags.FlipWithNoWait || P->Flags.RedirectedFlip || P->Flags.FlipWithMultiPlaneOverlay)) {
    if (RkgObs(RKG_OBS_FLIP, &Nth)) {
      GpuLog('I', "ddi: Present #%ld (flip) context %p%s flags 0x%x interval %d dma %p size %u allocs src %u dst %u src %ld,%ld-%ld,%ld -> "
             "STATUS_SUCCESS (no DMA written; no display to flip)", Nth, hContext,
             (C == NULL) ? " (unknown)" : C->Null ? " (null)" : "", P->Flags.Value, (int)P->FlipInterval, P->pDmaBuffer, P->DmaSize,
             P->NumSrcAllocations, P->NumDstAllocations, P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom);
    }
    return STATUS_SUCCESS;
  }

  /* 真显示路径（GpuDisplay / Vop2Irq 任一为 1，Disp 非空）上的 Blt / ColorFill 交给 dispout_blt.c：
     校验标志、分配布局、格式、段与矩形，把拷贝/填充记进 pDmaBufferPrivateData，像素由这个 Present 之后的空上下文提交
     （RkgSubmitNull）按序用 CPU 完成。失败时返返回 NOT_SUPPORTED（能力不支持）或 INVALID_PARAMETER（参数不合格），
     并把实际布局与原因记进日志 [SDK: shared/d3dkmddi.h 的 DXGK_PRESENTFLAGS、DXGK_PRESENTALLOCATIONINFO 与 DXGKARG_PRESENT]。 */
  if (Disp != NULL && (P->Flags.Blt || P->Flags.ColorFill)) {
    RKG_DISP_BLT_PROBE   Probe;
    RKG_DISP_PBLT_DONE   Done;
    NTSTATUS             St;
    PCSTR                Why = "?";
    BOOLEAN              Known = RkgDispBltProbe((C != NULL) ? C->Dev : NULL, P, &Probe);
    BOOLEAN              Gpu = FALSE;

    RtlZeroMemory(&Done, sizeof(Done));
    if (C != NULL && C->Dev != NULL && C->Device != NULL) {
      RKG_PRESENT_BLT_REG Reg;

      if (C->Null == FALSE && C->Group != NULL && RkgPbltRegCopy(C, &Reg)) {
        /* 登记过拷贝模板的普通上下文走 GPU 拷贝——模板流跑在应用自己的队列上，参数块（在前）与每块四条
           指令写进这次 Present 的 DMA 缓冲。没有登记、或上下文没有组时拒绝（诊断行照旧打）。 */
        St = RkgDispPBltPresent(C->Dev, &Reg, &Probe, Known, pPresent, &Done, &Why);
        Gpu = NT_SUCCESS(St) ? TRUE : FALSE;
      } else if (C->Null == FALSE) {
        St = STATUS_NOT_SUPPORTED;                 // 只有空上下文的提交会执行记录（RkgSubmitNull）；普通上下文不能假装成功
        Why = (C->Group != NULL) ? "blt/fill on a non-null context without a present blt registration"
                                 : "blt/fill on a non-null context";
      } else {
        /* 成功时 'DBLT' 记录已写进私有数据开头并当场登记：GDI 执行端只执行与登记逐字节相同的记录（RkgHwqExecGdiRecord）。 */
        St = RkgDispBltPresent(C->Dev, C->Device->hKmdProcess, C, pPresent, &Why);
      }
    } else {
      St = STATUS_INVALID_PARAMETER;
      Why = "no context / device";
    }
    if (NT_SUCCESS(St)) {
      if (RkgObs(RKG_OBS_PRESENT, &Nth)) {
        if (Gpu) {
          GpuLog('I', "ddi: Present #%ld (blt/fill gpu copy) context %p flags 0x%x src %ld,%ld-%ld,%ld "
                 "dst %ld,%ld-%ld,%ld subrects %u kind %u layout %u ops %u bytes %u stream %llx template %u%s -> "
                 "STATUS_SUCCESS (copy runs on the app queue)", Nth, hContext, P->Flags.Value, P->SrcRect.left,
                 P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top,
                 P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, (ULONG)Kind,
                 Known ? Probe.Layout : RKG_DISP_BLT_LAYOUT_NONE, Done.Ops, Done.Bytes, Done.StreamVa,
                 Done.TemplateSize, Done.Rb ? " (red-blue swap)" : "");
        } else {
          GpuLog('I', "ddi: Present #%ld (blt/fill) context %p%s flags 0x%x src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u "
                 "kind %u layout %u src [%p seg %u va %llx] dst [%p seg %u va %llx pa %llx] -> STATUS_SUCCESS (copy in the null submission)",
                 Nth, hContext, C->Null ? " (null)" : "", P->Flags.Value, P->SrcRect.left, P->SrcRect.top, P->SrcRect.right,
                 P->SrcRect.bottom, P->DstRect.left, P->DstRect.top, P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, (ULONG)Kind,
                 Known ? Probe.Layout : RKG_DISP_BLT_LAYOUT_NONE, Probe.SrcHandle, Known ? Probe.SrcSeg : 0,
                 Known ? Probe.SrcVa : 0, Probe.DstHandle, Known ? Probe.DstSeg : 0, Known ? Probe.DstVa : 0,
                 Known ? Probe.DstPa : 0);
        }
      }
      return St;
    }
    if (St != STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER) {
      InterlockedIncrement(&Disp->PresentReject);    // DMA 空间不足是 DDI 约定的重试，不算拒绝
    }
    if (RkgObs(RKG_OBS_PRESENT, &Nth)) {
      GpuLog('W', "ddi: Present #%ld (blt/fill) context %p%s flags 0x%x src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u "
             "kind %u layout %u src [%p seg %u va %llx] dst [%p seg %u va %llx pa %llx] -> 0x%08x (%s)",
             Nth, hContext, C->Null ? " (null)" : "", P->Flags.Value, P->SrcRect.left, P->SrcRect.top, P->SrcRect.right,
             P->SrcRect.bottom, P->DstRect.left, P->DstRect.top, P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, (ULONG)Kind,
             Known ? Probe.Layout : RKG_DISP_BLT_LAYOUT_NONE, Probe.SrcHandle, Known ? Probe.SrcSeg : 0,
             Known ? Probe.SrcVa : 0, Probe.DstHandle, Known ? Probe.DstSeg : 0, Known ? Probe.DstVa : 0,
             Known ? Probe.DstPa : 0, (ULONG)St, Why);
    }
    if (C != NULL && C->Dev != NULL && C->Device != NULL && C->Null == FALSE) {
      RkgLogBltOnAppContext(C, P, Known, &Probe, St);   // 只加日志，返回码不变
    }
    return St;
  }

  if (Disp != NULL) {
    InterlockedIncrement(&Disp->PresentReject);
  }
  /* 既不是 flip 也不是 blt / fill 的 Present（以及开关没开时的 blt / fill）只记诊断；
     这里不读 pAllocationList，只记入参的计数。 */
  if (RkgObs(RKG_OBS_PRESENT, &Nth)) {
    GpuLog('W', "ddi: Present #%ld context %p%s flags 0x%x dma %u src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u allocs src %u dst %u "
           "color 0x%x kind %u -> STATUS_NOT_SUPPORTED (not blt/fill on the display path)",
           Nth, hContext, (C == NULL) ? " (unknown)" : C->Null ? " (null)" : "", P->Flags.Value, P->DmaSize, P->SrcRect.left,
           P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top, P->DstRect.right, P->DstRect.bottom,
           P->SubRectCnt, P->NumSrcAllocations, P->NumDstAllocations, P->Color, (ULONG)Kind);
  }
  return STATUS_NOT_SUPPORTED;
}

static NTSTATUS APIENTRY
RkgDxgkControlInterruptStub (IN_CONST_HANDLE hAdapter, IN_CONST_DXGK_INTERRUPT_TYPE InterruptType, IN_BOOLEAN EnableInterrupt)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  LONG        Nth;

  // 有显示上下文时 CRTC_VSYNC 走实做（只动 VOP2 的 FS_FIELD 使能位）；其余类型和 Disp == NULL
  // 走下面的桩（记日志、返返回 NOT_IMPLEMENTED）。
  if (InterruptType == DXGK_INTERRUPT_CRTC_VSYNC && Dev != NULL && Dev->Disp != NULL) {
    return RkgDispControlInterrupt(hAdapter, InterruptType, EnableInterrupt);
  }
  if (RkgObs(RKG_OBS_CTLINT, &Nth)) {
    GpuLog('W', "ddi: ControlInterrupt #%ld type %d enable %u -> STATUS_NOT_IMPLEMENTED (render-only has no VSync)", Nth,
           (int)InterruptType, (ULONG)EnableInterrupt);
  }
  return STATUS_NOT_IMPLEMENTED;
}

#endif /* !RKG_MCDM */

// =====================================================================================================================
// 10. 2.9、3.0 与 3.2 新槽位的记录桩。这十个槽位由头文件按编译级别追加在初始化表末尾
//    （dispmprt.h 的 DRIVER_INITIALIZATION_DATA）。三个已实现的槽位（3.0 的 SetAllocationBackingStore、CreateCpuEvent、
//    DestroyCpuEvent，实体在 bstor.c 与 cpuev.c）级别够就恒挂；其余七个缺省保持 NULL（= 不支持），开关
//    Parameters\NewDdiStubs = 1 时挂上下面这些桩。
//    2.9 的四项与 3.0 的 CancelFlips 属于硬件翻转队列：开关 HwFlipQueue = 1 时挂实体（dispout_hwfq.c，在同一段
//    之后覆盖这些槽位），否则返返回 STATUS_NOT_SUPPORTED（本驱动没有声明这个特性）。3.2 的两项见各自函数。
//  * PASSIVE 的桩第一次被调时写一行，写出对象与字段取值；之后只计数，同一原因不刷屏。
//  * 设备中断级的桩只做一次原子加：不写日志、不拿锁、不访问分页内存（d3dkmddi.h 的
//    DXGKDDI_UPDATEFLIPQUEUELOG、DXGKDDI_CANCELQUEUEDFLIPS、DXGKDDI_CANCELFLIPS 与 DXGKDDI_SETINTERRUPTTARGETPRESENTID
//    都标 _IRQL_requires_max_）。
//  * 计数进 Dev->Diag.NewDdi[]（wddmif.h 的 RkgDiagCountNewDdi），StopDevice 的 "ddi counts" 行按名字打出来。
//    不进 RKG_DDI_*：那张表的长度是对用户态 0xE01 的接口。
// =====================================================================================================================
#if RKG_DDI_LEVEL >= 29

/* 2.9：翻转队列的日志缓冲（PASSIVE）。HwFlipQueue 没有打开时不接缓冲：本驱动没有声明硬件翻转队列。 */
static NTSTATUS APIENTRY
RkgNewDdiSetFlipQueueLogBuffer (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETFLIPQUEUELOGBUFFER pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  LONG        Nth;

  if (Dev != NULL) {
    Nth = RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_SETFLIPQUEUELOGBUFFER);
    if (Nth == 1) {
      GpuLog('W', "ddi: SetFlipQueueLogBuffer source %lu layer %u entries %u buffer %p -> STATUS_NOT_SUPPORTED (no hardware "
             "flip queue: the HWFLIPQUEUE feature is not declared; NewDdiStubs=1 only records the call)",
             (pArgs != NULL) ? (ULONG)pArgs->VidPnSourceId : 0u, (pArgs != NULL) ? pArgs->LayerIndex : 0u,
             (pArgs != NULL) ? pArgs->NumberOfEntries : 0u, (pArgs != NULL) ? pArgs->LogBufferAddress : NULL);
    }
  }
  return STATUS_NOT_SUPPORTED;
}

/* 2.9：翻转队列的日志写指针（设备中断级）。只计数。 */
static NTSTATUS APIENTRY
RkgNewDdiUpdateFlipQueueLog (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_UPDATEFLIPQUEUELOG pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

  UNREFERENCED_PARAMETER(pArgs);
  if (Dev != NULL) {
    (VOID)RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_UPDATEFLIPQUEUELOG);
  }
  return STATUS_NOT_SUPPORTED;
}

/* 2.9：取消还没提交的翻转（设备中断级）。只计数。 */
static NTSTATUS APIENTRY
RkgNewDdiCancelQueuedFlips (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CANCELQUEUEDFLIPS pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

  UNREFERENCED_PARAMETER(pArgs);
  if (Dev != NULL) {
    (VOID)RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_CANCELQUEUEDFLIPS);
  }
  return STATUS_NOT_SUPPORTED;
}

/* 2.9：系统要的 VSync 中断目标 PresentId（设备中断级）。只计数。 */
static NTSTATUS APIENTRY
RkgNewDdiSetInterruptTargetPresentId (IN_CONST_HANDLE hAdapter,
                                      IN_CONST_PDXGKARG_SETINTERRUPTTARGETPRESENTID pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

  UNREFERENCED_PARAMETER(pArgs);
  if (Dev != NULL) {
    (VOID)RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_SETINTERRUPTTARGETPRESENTID);
  }
  return STATUS_NOT_SUPPORTED;
}

#endif /* RKG_DDI_LEVEL >= 29 */

#if RKG_DDI_LEVEL >= 30

/* 3.0：共享后备存储的实体在 bstor.c（RkgDxgkSetAllocationBackingStore），不在这里挂记录桩：级别够就恒挂，
   见 ddilevel.h 的 RkgDdiNewSlotHooked 与下面的初始化表。 */

/* 3.0：内核态 CPU 事件的两个槽位同样不在这里挂记录桩：实体在 cpuev.c（RkgDxgkCreateCpuEvent、
   RkgDxgkDestroyCpuEvent），级别够就恒挂，不看开关 NewDdiStubs。 */

/* 3.0：按平面取消排队中的翻转（设备中断级）。只计数。 */
static NTSTATUS APIENTRY
RkgNewDdiCancelFlips (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CANCELFLIPS pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

  UNREFERENCED_PARAMETER(pArgs);
  if (Dev != NULL) {
    (VOID)RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_CANCELFLIPS);
  }
  return STATUS_NOT_SUPPORTED;
}

#endif /* RKG_DDI_LEVEL >= 30 */

#if RKG_DDI_LEVEL >= 32

// 3.2 在表尾追加的两个 PASSIVE 槽位（dispmprt.h 的 DRIVER_INITIALIZATION_DATA：DxgkDdiNotifyContextPriorityChange
// 与 DxgkDdiResetDisplayEngine）。与上面八个一样，只在
// Parameters\NewDdiStubs = 1 时挂。NotifyContextPriorityChange 是系统通知非硬件调度上下文的优先级变了；
// 本驱动的软件调度不用这个值，只记下来。ResetDisplayEngine 本驱动没有实现，返回不支持并写原因。

/* 3.2：非硬件调度上下文的优先级变化（PASSIVE）。记上下文与两个优先级，返回成功。 */
static NTSTATUS APIENTRY
RkgNewDdiNotifyContextPriorityChange (IN_CONST_HANDLE hAdapter,
                                      IN_CONST_PDXGKARG_NOTIFYCONTEXTPRIORITYCHANGE pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  LONG        Nth;

  if (Dev != NULL) {
    Nth = RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_NOTIFYCONTEXTPRIORITYCHANGE);
    if (Nth == 1) {
      GpuLog('I', "ddi: NotifyContextPriorityChange context %p scheduling priority %ld in-process priority %ld -> "
             "STATUS_SUCCESS (recorded only: the software scheduler does not use the values)",
             (pArgs != NULL) ? pArgs->hContext : NULL, (pArgs != NULL) ? pArgs->SchedulingPriority : -1,
             (pArgs != NULL) ? pArgs->InProcessPriority : -1);
    }
  }
  return STATUS_SUCCESS;
}

/* 3.2：复位显示引擎（PASSIVE）。本驱动不做，写出原因与入参。 */
static NTSTATUS APIENTRY
RkgNewDdiResetDisplayEngine (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_RESETDISPLAYENGINE pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  LONG        Nth;

  if (Dev != NULL) {
    Nth = RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_RESETDISPLAYENGINE);
    if (Nth == 1) {
      GpuLog('W', "ddi: ResetDisplayEngine input flags 0x%llx -> STATUS_NOT_SUPPORTED (display engine reset is not "
             "implemented by this driver; no output flags are returned)",
             (pArgs != NULL) ? (ULONG64)pArgs->InputFlags : 0ull);
    }
  }
  return STATUS_NOT_SUPPORTED;
}

/* 3.2：复位显示引擎的实体。判定、返返回值与步骤表在 dispout_calc.c 的纯函数与 dispout_resume.c 的本体里；这里只判空、
   把 OutputFlags 写 0，并把 InputFlags 交给本体记日志。 */
static NTSTATUS APIENTRY
RkgDispResetDisplayEngine (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_RESETDISPLAYENGINE pArgs)
{
  PGPU_DEVICE         Dev = (PGPU_DEVICE)hAdapter;
  RKG_DISP_RST_RESULT Res;

  if (pArgs == NULL) {
    GpuLog('W', "ddi: ResetDisplayEngine refused: pArgs NULL -> STATUS_INVALID_PARAMETER");
    return STATUS_INVALID_PARAMETER;
  }
  pArgs->OutputFlags = 0;                      /* dispmprt.h 的两个 UINT64 都是 Reserved for future use，恒写 0 */
  if (Dev != NULL) {
    (VOID)RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_RESETDISPLAYENGINE);
  }
  (VOID)RkgDispEngineReset(Dev, RKG_DISP_RST_SRC_DDI, (ULONG64)pArgs->InputFlags, &Res);
  return (NTSTATUS)Res.Status;
}

#endif /* RKG_DDI_LEVEL >= 32 */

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

/* ================= 新级别槽位的记录桩开关（DriverEntry 读） =================
   同 HwSch：DDI 表在 DriverEntry 定，改开关要重载驱动。缺省 0（3.0 档已实现的槽位不受开关、其余槽位不挂）；
   写 1 时按编译级别挂 2.9、3.0 与 3.2 的记录桩。其它数值按 0 处理并写原因。 */
#define RKG_NEWDDI_REG_NAME   L"NewDdiStubs"

static BOOLEAN RkgNewDdiStubsOn;      /* Parameters\NewDdiStubs 读到的 1 */

// 按编译级别与开关算挂上几个（0..10），日志用
static ULONG
RkgNewDdiHookedCount (VOID)
{
    ULONG Slot;
    ULONG Count = 0;

    for (Slot = 0; Slot < (ULONG)RKG_DDI_NEWSLOT_COUNT; Slot++) {
        if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, Slot) != 0u) {
            Count++;
        }
    }
    return Count;
}

VOID
RkgNewDdiStubsReadSwitch (PCUNICODE_STRING RegistryPath)
{
    HANDLE   Key = NULL;
    ULONG    Value = 0;
    NTSTATUS St;

    UNREFERENCED_PARAMETER(RegistryPath);   /* GpuLogInit 已记下驱动对象；这里的开关只读参数键（GpuRegOpenParameters 按驱动对象打开），不用 RegistryPath */
    RkgNewDdiStubsOn = FALSE;
    St = GpuRegOpenParameters(KEY_READ, &Key);
    if (NT_SUCCESS(St) && Key != NULL) {
        St = GpuRegQueryULong(Key, RKG_NEWDDI_REG_NAME, &Value);
        ZwClose(Key);
        if (NT_SUCCESS(St)) {
            if (Value == 1) {
                RkgNewDdiStubsOn = TRUE;
            } else if (Value != 0) {
                GpuLog('W', "ddi: switch %lu from Parameters\\NewDdiStubs is not 0 or 1 -> treated as 0 (the new level "
                       "slots stay NULL; reload the driver after changing it)", Value);
            }
        }
    }
    if (RkgNewDdiStubsOn) {
        GpuLog('I', "ddi: switch 1 from Parameters\\NewDdiStubs: the remaining new slots are hooked as recording stubs; the "
               "implemented slots are not affected by this switch (WDDM %s, %lu of %u; NotifyContextPriorityChange records and "
               "answers success, the others answer STATUS_NOT_SUPPORTED; reload the driver after changing it)",
               RkgDdiLevelName(RKG_DDI_LEVEL), RkgNewDdiHookedCount(),
               (ULONG)RKG_DDI_NEWSLOT_COUNT);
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
uint32_t
RkgDispVrrSwitchValue (VOID)
{
    return (uint32_t)RkgVrrSwitchValue;
}

/* ================= 周期帧通知的开关（DriverEntry 读） =================
   与 Vrr 同一个做法：两个 DDI 的挂表在 DriverEntry 定，改开关要重载驱动。缺省不设或写 1：显示变体挂
   DxgkDdiCreatePeriodicFrameNotification 与 DxgkDdiDestroyPeriodicFrameNotification。写 0：两个槽位保持 NULL，
   中断镜像、LINE_FLAG 的写组、ISR 与 DPC 的读写与没有这个功能时逐字相同。其它数值按 0 处理并写一行 W。
   只计算变体不挂（mcdm-implementation-guidelines 的 Prohibited functions 列出这两个），这一段不编。 */
#define RKG_PFN_REG_NAME   L"PeriodicFrame"

static ULONG RkgPfnSwitchValue = 1;  /* Parameters\PeriodicFrame 归一到 0 或 1 之后的取值（缺省 1） */

_Use_decl_annotations_
VOID
RkgPfnReadSwitch (PCUNICODE_STRING RegistryPath)
{
    HANDLE   Key = NULL;
    ULONG    Value = 0;
    NTSTATUS St;
    uint32_t Invalid = 0u;

    UNREFERENCED_PARAMETER(RegistryPath);   /* GpuLogInit 已记下驱动对象；这里的开关只读参数键（GpuRegOpenParameters 按驱动对象打开），不用 RegistryPath */
    RkgPfnSwitchValue = 1;
    St = GpuRegOpenParameters(KEY_READ, &Key);
    if (!NT_SUCCESS(St) || Key == NULL) {
        return;
    }
    St = GpuRegQueryULong(Key, RKG_PFN_REG_NAME, &Value);
    ZwClose(Key);
    if (!NT_SUCCESS(St)) {
        if (St != STATUS_OBJECT_NAME_NOT_FOUND) {
            GpuLog('W', "ddi: Parameters\\PeriodicFrame read failed (0x%08x) -> treated as 1 (the periodic frame "
                   "notification DDIs stay hooked; reload the driver after changing it)", St);
        }
        return;
    }
    RkgPfnSwitchValue = (ULONG)RkgVrrCalcSwitch(1u, (uint32_t)Value, &Invalid);
    if (Invalid != 0u) {
        GpuLog('W', "ddi: switch %lu from Parameters\\PeriodicFrame is not 0 or 1 -> treated as 0 (the periodic frame "
               "notification DDIs are not hooked; reload the driver after changing it)", Value);
    } else if (RkgPfnSwitchValue == 0u) {
        GpuLog('I', "ddi: switch 0 from Parameters\\PeriodicFrame: the periodic frame notification DDIs are not "
               "hooked (reload the driver after changing it)");
    }
}

// Parameters\PeriodicFrame 的缓存值（0 或 1）。
ULONG
RkgDispPfnSwitchValue (VOID)
{
    return RkgPfnSwitchValue;
}

// 挂不挂两个周期帧通知的 DDI：只计算变体恒 FALSE。
static BOOLEAN
RkgPfnSwitchOn (VOID)
{
    return (RkgPfnSwitchValue == 1u) ? TRUE : FALSE;
}
#else  /* 只计算变体：没有显示目标，两个周期帧通知的 DDI 不挂，开关恒 0（不读注册表，不记日志） */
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

VOID
RkgPfnReadSwitch (PCUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);
}

ULONG
RkgDispPfnSwitchValue (VOID)
{
    return 0u;
}

static BOOLEAN
RkgPfnSwitchOn (VOID)
{
    return FALSE;
}
#endif /* !RKG_MCDM */

#if RKG_DDI_LEVEL >= 32
/* ================= 显示引擎复位的开关（DriverEntry 读） =================
   与 NewDdiStubs 同一个做法：DDI 表在这里定，改开关要重载驱动。缺省 1（挂复位实体）；写 0 时退回 NewDdiStubs 控制的记录桩；
   其它数值按 1 处理并写一行 W（对象与取值）。取值只决定挂哪个槽位，不改复位本体：测试入口（诊断类 Escape）不分级别、
   不看这个开关。 */
#define RKG_DISP_RESET_REG_NAME   L"DisplayEngineReset"

static BOOLEAN RkgDispResetSwitchOn = TRUE;      /* Parameters\DisplayEngineReset 读到的 1 */

static VOID
RkgDispResetReadSwitch (PCUNICODE_STRING RegistryPath)
{
    HANDLE   Key = NULL;
    ULONG    Value = 0;
    NTSTATUS St;

    UNREFERENCED_PARAMETER(RegistryPath);   /* GpuLogInit 已记下驱动对象；这里的开关只读参数键（GpuRegOpenParameters 按驱动对象打开），不用 RegistryPath */
    RkgDispResetSwitchOn = TRUE;
    St = GpuRegOpenParameters(KEY_READ, &Key);
    if (NT_SUCCESS(St) && Key != NULL) {
        St = GpuRegQueryULong(Key, RKG_DISP_RESET_REG_NAME, &Value);
        ZwClose(Key);
        if (NT_SUCCESS(St)) {
            if (Value == 0) {
                RkgDispResetSwitchOn = FALSE;
            } else if (Value != 1) {
                GpuLog('W', "ddi: switch %lu from Parameters\\DisplayEngineReset is not 0 or 1 -> treated as 1 (the reset "
                       "entity stays hooked; reload the driver after changing it)", Value);
            }
        }
    }
}
#endif /* RKG_DDI_LEVEL >= 32 */

/* ================= DriverEntry：读开关、按级别与变体挂表、调 DxgkInitialize ================= */
DRIVER_INITIALIZE DriverEntry;

_Use_decl_annotations_
NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    DRIVER_INITIALIZATION_DATA Init;
    BOOLEAN DisplayDdi;
    BOOLEAN SetTimingsDdi;
    ULONG SetTimingsValue;
    ULONG SetTimingsFromRegistry;
    BOOLEAN ConnChangeDdi;
    ULONG ConnChangeValue;
    ULONG ConnChangeFromRegistry;
    NTSTATUS Status;

    /* 记下驱动对象（参数键与持久状态键的位置按它取）、存服务键路径并读 LiveLog——在 DxgkInitialize 之前 */
    GpuLogInit(DriverObject, RegistryPath);

    /* HDMI 音频的状态通知工作项以驱动对象为 IoObject，系统在例程返回之前保持映像加载 */
    RkgDispAudioDriverEntry(DriverObject);

    /* 目标 2 的 PnP 通知与各延迟工作项以本驱动的驱动对象为归属（RkgDriverObject 取用）：
       RkgDispStart 把它交给 RkgDpConnStart，不能拿 ACPI 的物理设备对象的驱动对象 */
    RkgSetDriverObject(DriverObject);

    /* 自己的 ETW provider 在 DxgkInitialize 之前注册（注册要 PASSIVE，也要先有日志才能记失败）。
       失败只写一行 'W'，驱动仍然加载：事件是可选的，未注册的句柄上写事件是空操作。 */
    Status = RkgEtwInit();
    if (!NT_SUCCESS(Status)) {
        GpuLog('W', "etw: provider registration failed 0x%08x: no events from this driver instance", Status);
    }

    /* GpuDisplay 必须在 DxgkInitialize 前决定挂不挂显示 DDI。读服务键 Parameters；没有该值
       缺省 1（长期 GPU 显示），写 0 关掉显示功能（排查用）。改这个开关后要重载驱动（StartDevice 不再改表）。
       本次开机的 SystemStartOptions 带启动标记 RKGPUDISPLAY 时也挂（只管这一次开机）；
       StartDevice 沿用这里记下的值。 */
    DisplayDdi = RkgDispWantedAtLoad(RegistryPath);

    /* 时序提交新接口的开关 SetTimings 与 DisplayDdi 同处读（DDI 表在 DxgkInitialize 前定）。没写时取缺省 1，
       在显示段内挂 DxgkDdiSetTimingsFromVidPn；注册表写 0 时槽位保持 NULL，时序提交走 DxgkDdiCommitVidPn。
       取值由 RkgDispSetTimingsWantedAtLoad 记下，模式表与能力应答之后取同一个值，不再读注册表。 */
    SetTimingsValue = RkgDispSetTimingsWantedAtLoad(RegistryPath, &SetTimingsFromRegistry);
    SetTimingsDdi = (RkgDispCalcSetTimingHook(SetTimingsValue) != 0u) ? TRUE : FALSE;

    /* 连接变化模型的两个接口 ConnChange 与 SetTimings 同处读（DDI 表同样在 DxgkInitialize 之前定）：取值由
       RkgDispConnChangeWantedAtLoad 记下，挂接条件是取值非 0 且 SetTimings 挂着（本项目的约束：没有 SetTimings
       就没有链路配置类那一路；系统本身只要求两个槽位都非空）。挂接结论写回 RkgDispConnChangeSetHooked，
       RkgDispCreate 抄进上下文的 CchgHooked，上报汇口按它决定走队列还是走 DxgkCbIndicateChildStatus。 */
    ConnChangeValue = RkgDispConnChangeWantedAtLoad(RegistryPath, &ConnChangeFromRegistry);
    ConnChangeDdi = (RkgDispCalcConnChangeHook(ConnChangeValue, (SetTimingsDdi != FALSE) ? 1u : 0u) != 0u) ? TRUE : FALSE;

    /* 硬件调度开关 HwSch 同样必须在 DxgkInitialize 之前读：DDI 表在这里定，StartDevice 取同一份值。
       没有这个值或写 0 时不记日志。 */
    RkgHwSchReadSwitch(RegistryPath);

    /* 新级别槽位的记录桩开关 NewDdiStubs 也是同一个做法（表在这里定）。缺省 0 时不记日志。 */
    RkgNewDdiStubsReadSwitch(RegistryPath);

#if RKG_DDI_LEVEL >= 30
    /* 硬件翻转队列的开关 HwFlipQueue：同样在表建立之前读（特性表与五个 DDI 按它定）。缺省 0 时不记日志。 */
    RkgHwfqReadSwitch(RegistryPath);
#endif

#if !(defined(RKG_MCDM) && RKG_MCDM)
    /* 可变刷新率的开关 Vrr：能力上报与 DP 链路配置按它走，同样在 DxgkInitialize 之前读（缺省 1，写 0 关闭）。 */
    RkgVrrReadSwitch(RegistryPath);

    /* 周期帧通知的开关 PeriodicFrame：两个 DDI 的挂表按它定，同样在 DxgkInitialize 之前读（缺省 1，写 0 关闭）。 */
    RkgPfnReadSwitch(RegistryPath);
#endif

#if RKG_DDI_LEVEL >= 32
    /* 显示引擎复位：开关 DisplayEngineReset 与表同处读（缺省 1）。3.2 档的实体与记录桩在下面的挂表段选一个。 */
    RkgDispResetReadSwitch(RegistryPath);
#endif

    /* 3.2 的特性接口。系统在 StartDevice 之前就问特性，所以开关也必须在 DxgkInitialize 之前读；
       缺省 0 时不记日志，特性表只按 HwSch 报 HWSCH。2.7～3.1 档同样读，用来决定 StartDevice 要不要
       问一次原生栅栏。 */
    RkgFeatureReadSwitch(RegistryPath);

    RtlZeroMemory(&Init, sizeof Init);
    Init.Version = DXGKDDI_INTERFACE_VERSION;   /* 当前级别的接口版本：由 rk3588gpu.vcxproj 的 RkgDdiLevel 经 ddilevel.h
                                                   选宏（27 = 0xC004 … 32 = 0x11007），运行期不协商 */

    /* A 类（34 项）。返返回 NTSTATUS 的挂 RkgLog*（原样调本体 RkgDxgk*、原样返回，只在返回后记日志）；
       VOID/SIZE_T/BOOLEAN 返回的与 QueryAdapterInfo（qai.c 自己记）照旧直挂本体 */
    Init.DxgkDdiAddDevice = RkgLogAddDevice;                          /* device.c */
    Init.DxgkDdiStartDevice = RkgLogStartDevice;                      /* device.c */
    Init.DxgkDdiStopDevice = RkgLogStopDevice;                        /* device.c */
    Init.DxgkDdiRemoveDevice = RkgLogRemoveDevice;                    /* device.c */
    Init.DxgkDdiUnload = RkgDxgkUnload;                               /* device.c */
    Init.DxgkDdiResetDevice = RkgDxgkResetDevice;                     /* device.c */
    Init.DxgkDdiSetPowerState = RkgLogSetPowerState;                  /* device.c */
    Init.DxgkDdiInterruptRoutine = RkgDxgkInterruptRoutine;           /* hw.c */
    Init.DxgkDdiDpcRoutine = RkgDxgkDpcRoutine;                       /* hw.c */
    Init.DxgkDdiQueryAdapterInfo = RkgDxgkQueryAdapterInfo;           /* qai.c */
    Init.DxgkDdiCreateProcess = RkgLogCreateProcess;                  /* paging.c */
    Init.DxgkDdiDestroyProcess = RkgLogDestroyProcess;                /* paging.c */
    Init.DxgkDdiCreateDevice = RkgLogCreateDevice;
    Init.DxgkDdiDestroyDevice = RkgLogDestroyDevice;
    Init.DxgkDdiCreateContext = RkgLogCreateContext;
    Init.DxgkDdiDestroyContext = RkgLogDestroyContext;
    Init.DxgkDdiSubmitCommandVirtual = RkgLogSubmitCommandVirtual;
    Init.DxgkDdiPreemptCommand = RkgLogPreemptCommand;
    Init.DxgkDdiCreateAllocation = RkgLogCreateAllocation;
    Init.DxgkDdiDestroyAllocation = RkgLogDestroyAllocation;
    Init.DxgkDdiDescribeAllocation = RkgLogDescribeAllocation;
    Init.DxgkDdiOpenAllocation = RkgLogOpenAllocation;
    Init.DxgkDdiCloseAllocation = RkgLogCloseAllocation;
    Init.DxgkDdiBuildPagingBuffer = RkgLogBuildPagingBuffer;          /* paging.c */
    Init.DxgkDdiSetRootPageTable = RkgDxgkSetRootPageTable;           /* paging.c */
    Init.DxgkDdiGetRootPageTableSize = RkgDxgkGetRootPageTableSize;   /* paging.c */
    Init.DxgkDdiResetFromTimeout = RkgLogResetFromTimeout;
    Init.DxgkDdiRestartFromTimeout = RkgLogRestartFromTimeout;
    Init.DxgkDdiCollectDbgInfo = RkgLogCollectDbgInfo;
    Init.DxgkDdiCollectDiagnosticInfo = RkgLogCollectDiagnosticInfo;  /* device.c（WDDM2_6 段，槽位已有） */
#if !(defined(RKG_MCDM) && RKG_MCDM)
    /* 诊断报告两个 DDI 在 WDDM2_4 段 [SDK: km/dispmprt.h]，2.7 起的各档都有；Display 变体各档都挂，不随开关变。
       两者自己写每次调用的日志行，挂本体，不套 RkgLog*。本驱动报 0 种类型，见 driver/diagrep.c。
       只计算变体两个都不挂：mcdm-implementation-guidelines 的 Prohibited functions 列有
       DxgkDdiControlDiagnosticReporting，DxgkDdiQueryDiagnosticTypesSupport 列在只给 WDDM 1.x 驱动用的一组里。
       两个槽位必须同挂或同不挂：只挂一个时系统的适配器初始化失败；都不挂时系统填自带的缺省项，两个都不调
       （docs/external/dxgkrnl/other.md 的"诊断与性能数据"一节）。 */
    Init.DxgkDdiQueryDiagnosticTypesSupport = RkgDxgkQueryDiagnosticTypesSupport;   /* diagrep.c */
    Init.DxgkDdiControlDiagnosticReporting = RkgDxgkControlDiagnosticReporting;     /* diagrep.c */
#endif
    Init.DxgkDdiQueryDependentEngineGroup = RkgLogQueryDependentEngineGroup;
    Init.DxgkDdiQueryEngineStatus = RkgLogQueryEngineStatus;
    Init.DxgkDdiResetEngine = RkgLogResetEngine;
    Init.DxgkDdiEscape = RkgLogEscape;                                /* escape.c（路 2） */
    Init.DxgkDdiGetNodeMetadata = RkgLogGetNodeMetadata;
    /* 运行时电源的两个 DDI：无条件登记（能力位为假时系统不会调；两个变体都登记）。开关 VideoRtpm 在读组件时
       才决定能力位，DDI 表在 DriverEntry 定，因此不能按开关挂 */
    Init.DxgkDdiSetPowerComponentFState = RkgLogSetPowerComponentFState;      /* video_rtpm.c */
    Init.DxgkDdiPowerRuntimeControlRequest = RkgLogPowerRuntimeControlRequest; /* video_rtpm.c */

    /* B 类（13 项）。同上 */
    Init.DxgkDdiQueryChildRelations = RkgLogQueryChildRelations;
    Init.DxgkDdiQueryChildStatus = RkgLogQueryChildStatus;
    Init.DxgkDdiQueryDeviceDescriptor = RkgLogQueryDeviceDescriptor;
    Init.DxgkDdiGetStandardAllocationDriverData = RkgLogGetStandardAllocationDriverData;
    Init.DxgkDdiCalibrateGpuClock = RkgLogCalibrateGpuClock;
    Init.DxgkDdiFormatHistoryBuffer = RkgLogFormatHistoryBuffer;
    Init.DxgkDdiSetStablePowerState = RkgDxgkSetStablePowerState;
    Init.DxgkDdiSetVirtualMachineData = RkgLogSetVirtualMachineData;
    Init.DxgkDdiDispatchIoRequest = RkgLogDispatchIoRequest;
    Init.DxgkDdiControlEtwLogging = RkgDxgkControlEtwLogging;
    Init.DxgkDdiQueryInterface = RkgLogQueryInterface;
    Init.DxgkDdiCancelCommand = RkgLogCancelCommand;
#if !(defined(RKG_MCDM) && RKG_MCDM)
    /* 只计算变体不挂：mcdm-implementation-guidelines 的 Prohibited functions 列有 DxgkDdiNotifyAcpiEvent */
    Init.DxgkDdiNotifyAcpiEvent = RkgLogNotifyAcpiEvent;
#endif

    /* 显示 DDI（24 项，条件项另计）。只在 GpuDisplay = 1 时挂；= 0 时上面所有赋值照旧。
       本体在 dispout_*.c。第 17 个是 UpdateMonitorLinkInfo。 */
    if (DisplayDdi) {
        ULONG DisplayEntries = 24u;                  /* 下面无条件挂的项数；两个条件项按实际挂上的再加 */

        Init.DxgkDdiIsSupportedVidPn = RkgDispIsSupportedVidPn;
        Init.DxgkDdiEnumVidPnCofuncModality = RkgDispEnumVidPnCofuncModality;
        Init.DxgkDdiRecommendFunctionalVidPn = RkgDispRecommendFunctionalVidPn;
        Init.DxgkDdiSetVidPnSourceVisibility = RkgDispSetVidPnSourceVisibility;
        Init.DxgkDdiCommitVidPn = RkgDispCommitVidPn;
        Init.DxgkDdiUpdateActiveVidPnPresentPath = RkgDispUpdateActiveVidPnPresentPath;
        Init.DxgkDdiQueryVidPnHWCapability = RkgDispQueryVidPnHWCapability;
        Init.DxgkDdiRecommendMonitorModes = RkgDispRecommendMonitorModes;
        Init.DxgkDdiSetVidPnSourceAddress = RkgDispSetVidPnSourceAddress;
        /* 第 18 个。系统在 dwm 退出与改拓扑时经这一项发一次关平面翻页；dxgkrnl 的包装不判空，
           没挂时跳到地址 0 蓝屏 0xD1。只接源 0、一个平面。 */
        Init.DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay = RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay;
        /* 第 19 个。销毁一块在平面配置里的分配时，系统走第 3 版（DisableMPOPlanes）；包装同样不判空，
           没挂时跳到地址 0 蓝屏 0x3B。行为与第 1 版一致。 */
        Init.DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3 = RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay3;
        Init.DxgkDdiGetScanLine = RkgDispGetScanLine;
        Init.DxgkDdiSetPointerPosition = RkgDispSetPointerPosition;
        Init.DxgkDdiSetPointerShape = RkgDispSetPointerShape;
        Init.DxgkDdiSystemDisplayEnable = RkgDispSystemDisplayEnable;
        Init.DxgkDdiSystemDisplayWrite = RkgDispSystemDisplayWrite;
        Init.DxgkDdiStopDeviceAndReleasePostDisplayOwnership = RkgDispStopDeviceAndReleasePostDisplayOwnership;
        Init.DxgkDdiGetChildContainerId = RkgDispGetChildContainerId;
        /* 第 17 个。dxgkrnl 的缺省桩返返回 STATUS_NOT_SUPPORTED，_UpdateLinkInfo 不再容忍，
           没挂时适配器启动失败。不进 DDI 计数。 */
        Init.DxgkDdiUpdateMonitorLinkInfo = RkgDispUpdateMonitorLinkInfo;
        /* 模式行为请求。系统在适配器启动与翻页历史回调各调一次，缺省桩返回 0xC00000BB，两处都容忍
           （docs/external/dxgkrnl/other.md）。槽位在 DRIVER_INITIALIZATION_DATA 的 WDDM 2.1 块，两级构建
           （RkgDdiLevel 30 = 0xF003、32 = 0x11007）都登记，不加条件编译。只按开关如实回答，不进 DDI 计数。 */
        Init.DxgkDdiControlModeBehavior = RkgDispControlModeBehavior;
        /* 第 24 个。缺省挂，不经开关：系统在视频参数请求时给出内容类型，驱动按目标记录写 AVI 的
           IT 内容位与 CN 字段。显示 DDI 没挂时这一项也不挂。 */
        Init.DxgkDdiSetTargetContentType = RkgDispSetTargetContentType;
        /* 第 20 个。系统经它装 RGB256x3x16 / DXGI_1 斜坡；能力位由 qai.c 的 DRIVERCAPS 报。 */
        Init.DxgkDdiSetTargetGamma = RkgDispSetTargetGamma;
        /* 第 21、22 个。能力查询（2.2 起做多平面叠加必须）与第 3 版核对（2.1 起必须）；
           两者都由开关 Mpo 管：0 时能力位不报、核对只放行单平面。 */
        Init.DxgkDdiGetMultiPlaneOverlayCaps = RkgDispGetMultiPlaneOverlayCaps;
        Init.DxgkDdiCheckMultiPlaneOverlaySupport3 = RkgDispCheckMultiPlaneOverlaySupport3;
        /* 合成后能力查询。只在开关 PostComp 的有效值为 1 时安装，与类型 16 应答的 VirtualModeSupport 位取同一份
           判定结果；没安装时槽位保持 NULL，系统替驱动返回放大与缩小倍率 1.0/1.0。取值、来源与装没装的启动日志
           由 RkgDispPostCompWantedAtLoad 写。不进 DDI 计数。 */
        if (RkgDispPostCompWantedAtLoad(RegistryPath)->InstallDdi != 0u) {
            Init.DxgkDdiGetPostCompositionCaps = RkgDispGetPostCompositionCaps;
            DisplayEntries++;
        }
        /* 第 23 个。开关 SetTimings 的取值非 0（缺省）时挂；系统经它提交时序，同一次提交不再调 CommitVidPn，
           驱动内部复用 CommitVidPn 的拓扑校验与换模式。注册表写 0 时这一项保持 NULL。挂与不挂各写一行，
           写出取值与来源。 */
        if (SetTimingsDdi) {
            Init.DxgkDdiSetTimingsFromVidPn = RkgDispSetTimingsFromVidPn;
            DisplayEntries++;
            GpuLog('I', "disp: Parameters\\SetTimings %lu (%s): DxgkDdiSetTimingsFromVidPn is hooked (timing commits "
                   "reuse the CommitVidPn topology check and mode changes)", SetTimingsValue,
                   (SetTimingsFromRegistry != 0) ? "registry" : "default");
        } else {
            GpuLog('I', "disp: Parameters\\SetTimings %lu (%s): DxgkDdiSetTimingsFromVidPn is not hooked, timing commits "
                   "use DxgkDdiCommitVidPn", SetTimingsValue, (SetTimingsFromRegistry != 0) ? "registry" : "default");
        }
        /* 第 25、26 个。连接变化模型的两个接口：两个槽位一起挂、或一起留空。系统按这两个槽位都非空选驱动实现
           （只挂一个等于两个都走系统自己的队列），所以挂接判定取纯函数 RkgDispCalcConnChangeHook 的一个结论。
           挂与不挂各写一行，写出取值、来源与挂没挂；ConnChange 写了非 0 而 SetTimings 不挂时另写一行原因。 */
        RkgDispConnChangeSetHooked((ConnChangeDdi != FALSE) ? 1u : 0u);
        if (ConnChangeDdi) {
            Init.DxgkDdiQueryConnectionChange = RkgDispQueryConnectionChange;
            Init.DxgkDdiDisplayDetectControl = RkgDispDisplayDetectControl;
            DisplayEntries += 2u;
            GpuLog('I', "disp: Parameters\\ConnChange %lu (%s): DxgkDdiQueryConnectionChange and DxgkDdiDisplayDetectControl "
                   "are hooked (plug reports go through the driver's connection change queue, DxgkCbIndicateChildStatus is "
                   "no longer used)", ConnChangeValue, (ConnChangeFromRegistry != 0) ? "registry" : "default");
        } else {
            GpuLog('I', "disp: Parameters\\ConnChange %lu (%s): DxgkDdiQueryConnectionChange and DxgkDdiDisplayDetectControl "
                   "are not hooked, plug reports go through DxgkCbIndicateChildStatus", ConnChangeValue,
                   (ConnChangeFromRegistry != 0) ? "registry" : "default");
            if (ConnChangeValue != 0u && !SetTimingsDdi) {
                GpuLog('I', "disp: Parameters\\ConnChange %lu is treated as 0: Parameters\\SetTimings %lu (%s) did not hook "
                       "DxgkDdiSetTimingsFromVidPn and the two connection change slots follow it", ConnChangeValue,
                       SetTimingsValue, (SetTimingsFromRegistry != 0) ? "registry" : "default");
            }
        }
        /* 周期帧通知的两个 DDI（本体在 dispout_pfn.c）：只在开关 PeriodicFrame = 1 时挂，只计算变体不挂
           （mcdm-implementation-guidelines 的 Prohibited functions 列有这两个）。DDI 表在 DriverEntry 决定，
           改开关要重载驱动。 */
        if (RkgPfnSwitchOn() != FALSE) {
            Init.DxgkDdiCreatePeriodicFrameNotification = RkgDispCreatePeriodicFrameNotification;
            Init.DxgkDdiDestroyPeriodicFrameNotification = RkgDispDestroyPeriodicFrameNotification;
            DisplayEntries += 2u;
            GpuLog('I', "ddi: periodic frame notification DDIs hooked (PeriodicFrame=1; reload the driver after "
                   "changing the switch)");
        }
        GpuLog('I', "ddi: display DDIs hooked (GpuDisplay=1, %lu entries; reload the driver after changing the switch)",
               DisplayEntries);
    }

    /* C 类一律不挂：RtlZeroMemory 之后保持 NULL。QueryCurrentFence 置 NULL（KMT 版本 >= 2000 时 dxgkrnl
       豁免）。ControlInterrupt / SubmitCommand / Present：MCDM 变体置 NULL（dxgkrnl 对 ComputeOnly 自填默认桩
       并豁免 ControlInterrupt）；Display 变体必须非 NULL（用下面的桩），否则 CreateRenderCore 返返回 REVISION_MISMATCH */
#if !(defined(RKG_MCDM) && RKG_MCDM)
    Init.DxgkDdiSubmitCommand = RkgDxgkSubmitCommandStub;
    Init.DxgkDdiControlInterrupt = RkgDxgkControlInterruptStub;
    Init.DxgkDdiPresent = RkgDxgkPresentStub;
#endif

    /* 硬件调度一族的建毁 DDI（本体在 hwq.c），在 HwSch = 1 时挂：没有这个值按缺省 1 处理，所以缺省也挂。1 与 2 的区别在表：
       DDI 表在 DriverEntry 决定，取值 3 只询问不声明，槽位保持 NULL。开关 0 时槽位也是
       NULL，整张表、节点元数据与 CreateContext 与没有这个模块时相同。改开关要重载驱动。
       这一族含 SubmitCommandToHwQueue（不高于 DISPATCH 的提交入口）、优先级带的三个
       DDI（SetupPriorityBands、NotifyFocusPresent、SetContextSchedulingProperties）与 SuspendContext、
       ResumeContext（PASSIVE，完成中断由调度线程报）。 */
    {
        BOOLEAN Present = FALSE;
        ULONG   Value = 0;

        RkgHwSchLoadValue(&Present, &Value);
        if (RkgHwSchNormalize(Present ? 1u : 0u, Value) == RKG_HWSCH_ON) {
            Init.DxgkDdiCreateHwContext = RkgDxgkCreateHwContext;
            Init.DxgkDdiDestroyHwContext = RkgDxgkDestroyHwContext;
            Init.DxgkDdiCreateHwQueue = RkgDxgkCreateHwQueue;
            Init.DxgkDdiDestroyHwQueue = RkgDxgkDestroyHwQueue;
            Init.DxgkDdiSubmitCommandToHwQueue = RkgDxgkSubmitCommandToHwQueue;
            Init.DxgkDdiSetupPriorityBands = RkgDxgkSetupPriorityBands;
#if !(defined(RKG_MCDM) && RKG_MCDM)
            /* 只计算变体不挂：mcdm-implementation-guidelines 的 Prohibited functions 列有 DxgkDdiNotifyFocusPresent */
            Init.DxgkDdiNotifyFocusPresent = RkgDxgkNotifyFocusPresent;
#endif
            Init.DxgkDdiSetContextSchedulingProperties = RkgDxgkSetContextSchedulingProperties;
            Init.DxgkDdiSuspendContext = RkgDxgkSuspendContext;
            Init.DxgkDdiResumeContext = RkgDxgkResumeContext;
            /* 引擎复位与恢复。ResetHwEngine 在 2.2 接口块 [SDK: km/dispmprt.h 的 DRIVER_INITIALIZATION_DATA]，
               ResumeHwEngine 在 2.4 接口块，2.7 起的表里两个槽位都在。 */
            Init.DxgkDdiResetHwEngine = RkgDxgkResetHwEngine;
            Init.DxgkDdiResumeHwEngine = RkgDxgkResumeHwEngine;
            /* 内核提交的栅栏。SignalMonitoredFence 在 2.5 接口块 [SDK: km/dispmprt.h 的 DRIVER_INITIALIZATION_DATA]，
               2.7 起的表里都有这个槽位；分页与没有组队列的内核提交由 CPU 执行写栅栏记录，有组队列的呈现由 GPU 在
               命令流末尾写值，两种写法都在 hwq.c。 */
            Init.DxgkDdiSignalMonitoredFence = RkgDxgkSignalMonitoredFence;
            /* 调度日志。SetSchedulingLogBuffer 在 2.4 接口块 [SDK: km/dispmprt.h 的 DRIVER_INITIALIZATION_DATA]。 */
            Init.DxgkDdiSetSchedulingLogBuffer = RkgDxgkSetSchedulingLogBuffer;
            GpuLog('I', "ddi: hardware scheduling DDIs hooked (HwSch=1: create/destroy hw context, create/destroy hw "
                   "queue, submit command to hw queue, setup priority bands, notify focus present, set context scheduling "
                   "properties, suspend/resume context, reset/resume hw engine, signal monitored fence, set scheduling log "
                   "buffer; reload the driver after changing the switch)");
#if RKG_DDI_LEVEL >= 32
            Init.DxgkDdiCollectDbgInfo2 = RkgDxgkCollectDbgInfo2;
            GpuLog('I', "ddi: CollectDbgInfo2 hooked (interface 3.2: reads the OS TDR payload for the engine-timeout log)");
#endif
        }
    }

    /* 2.9 与 3.0 追加的槽位。三个已实现的槽位（SetAllocationBackingStore、CreateCpuEvent、DestroyCpuEvent）
       级别够就恒挂；其余缺省保持 NULL，Parameters\NewDdiStubs = 1 时挂记录桩。挂哪几个由
       ddilevel.h 的 RkgDdiNewSlotHooked 判。2.9 的字段只在 >= 2.9 的表里存在，3.0 的只在
       >= 3.0 的表里存在，所以两段各包一层 #if。ControlInterrupt3 仍不挂：没有它时 IndependentVidPnVSyncControl
       必须是 0（qai.c 显式置 0）。 */
#if RKG_DDI_LEVEL >= 29
    if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_SETFLIPQUEUELOGBUFFER) != 0u) {
        Init.DxgkDdiSetFlipQueueLogBuffer = RkgNewDdiSetFlipQueueLogBuffer;
    }
    if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_UPDATEFLIPQUEUELOG) != 0u) {
        Init.DxgkDdiUpdateFlipQueueLog = RkgNewDdiUpdateFlipQueueLog;
    }
    if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_CANCELQUEUEDFLIPS) != 0u) {
        Init.DxgkDdiCancelQueuedFlips = RkgNewDdiCancelQueuedFlips;
    }
    if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_SETINTERRUPTTARGETPRESENTID) != 0u) {
        Init.DxgkDdiSetInterruptTargetPresentId = RkgNewDdiSetInterruptTargetPresentId;
    }
#endif
#if RKG_DDI_LEVEL >= 30
    if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_SETALLOCATIONBACKINGSTORE) != 0u) {
        Init.DxgkDdiSetAllocationBackingStore = RkgDxgkSetAllocationBackingStore;   /* 已实现（bstor.c），恒挂 */
    }
    if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_CREATECPUEVENT) != 0u) {
        Init.DxgkDdiCreateCpuEvent = RkgDxgkCreateCpuEvent;                        /* 已实现（cpuev.c），恒挂 */
    }
    if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_DESTROYCPUEVENT) != 0u) {
        Init.DxgkDdiDestroyCpuEvent = RkgDxgkDestroyCpuEvent;                      /* 已实现（cpuev.c），恒挂 */
    }
    if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_CANCELFLIPS) != 0u) {
        Init.DxgkDdiCancelFlips = RkgNewDdiCancelFlips;
    }

    /* 硬件翻转队列：开关 HwFlipQueue = 1 时把 2.9 的四项与 3.0 的 CancelFlips 换成实体。实体只在 3.0 档编入，
       所以这一段包在 #if 里；它写在上面的记录桩之后，覆盖同一批槽位——CancelFlips 的记录桩就在上一段，所以这段
       必须放在它之后。系统在 MaxHwQueuedFlips 为 0 时不发带目标时刻的翻页，也就不调这几个槽位。 */
    if (RkgHwfqCalcHook(RKG_DDI_LEVEL, RkgHwfqSwitchValue) != 0u) {
        Init.DxgkDdiSetFlipQueueLogBuffer = RkgDispHwfqSetFlipQueueLogBuffer;
        Init.DxgkDdiUpdateFlipQueueLog = RkgDispHwfqUpdateFlipQueueLog;
        Init.DxgkDdiCancelQueuedFlips = RkgDispHwfqCancelQueuedFlips;
        Init.DxgkDdiSetInterruptTargetPresentId = RkgDispHwfqSetInterruptTargetPresentId;
        Init.DxgkDdiCancelFlips = RkgDispHwfqCancelFlips;
        GpuLog('I', "ddi: hardware flip queue DDIs hooked (HwFlipQueue=1: set flip queue log buffer, update flip queue "
               "log, cancel queued flips, set interrupt target present id, cancel flips; reload the driver after "
               "changing the switch)");
    }
#endif
#if RKG_DDI_LEVEL >= 32
    /* 3.2 的两个记录桩。缺省保持 NULL；NewDdiStubs = 1 时挂。 */
    if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_NOTIFYCONTEXTPRIORITYCHANGE) != 0u) {
        Init.DxgkDdiNotifyContextPriorityChange = RkgNewDdiNotifyContextPriorityChange;
    }
    /* 显示引擎复位：开关 DisplayEngineReset = 1 且挂了显示 DDI 时挂实体；否则退回 NewDdiStubs 控制的记录桩。
       启动行写挂的是实体还是记录桩，以及两个开关的取值。 */
    if (RkgDispResetSwitchOn && DisplayDdi) {
        Init.DxgkDdiResetDisplayEngine = RkgDispResetDisplayEngine;
        GpuLog('I', "ddi: ResetDisplayEngine hooked (DisplayEngineReset=1: resets the VOP2 AXI master and relights the outputs)");
    } else {
        if (RkgDdiNewSlotHooked(RKG_DDI_LEVEL, RkgNewDdiStubsOn ? 1u : 0u, RKG_DDI_NEWSLOT_RESETDISPLAYENGINE) != 0u) {
            Init.DxgkDdiResetDisplayEngine = RkgNewDdiResetDisplayEngine;
        }
        GpuLog('I', "ddi: ResetDisplayEngine not hooked (DisplayEngineReset=%lu, %s): %s", RkgDispResetSwitchOn ? 1ul : 0ul,
               DisplayDdi ? "the display ddi is hooked" : "render-only, no display ddi",
               (Init.DxgkDdiResetDisplayEngine != NULL) ? "the recording stub answers STATUS_NOT_SUPPORTED"
                                                        : "the slot stays NULL");
    }
#endif

    Status = DxgkInitialize(DriverObject, RegistryPath, &Init);   /* dispmprt.h 的 DxgkInitialize，displib.lib 解出 */
    /* 级别由 RkgDdiLevel 定，名字、接口版本与构建标识一起打出来，上板日志与快速通道读回核对一眼能看出装的是哪一次构建。
       括号里第三项写这次挂没挂显示 DDI：挂了写 display（适配器报显示源，系统按完整图形驱动对待），没挂写 render-only。 */
    GpuLog(NT_SUCCESS(Status) ? 'I' : 'E',
           "rk3588gpu %s loaded (WDDM %s interface 0x%lx %s%s, ABI %u, build %s): DxgkInitialize 0x%08x",
           GPU_DRIVER_VERSION, RkgDdiLevelName(RKG_DDI_LEVEL), (ULONG)DXGKDDI_INTERFACE_VERSION,
           DisplayDdi ? "display" : "render-only", RKG_VARIANT_NOTE, RKGPU_WDDM_ABI_VERSION,
           GPU_DRIVER_BUILD_ID, Status);
    GpuLogPersist();                                 /* LiveLog=1 时首次落盘（打不开只告警一次，之后每次再试） */
    if (!NT_SUCCESS(Status)) {
        /* DxgkInitialize 失败出口：分发表没建立，系统不调 RkgDxgkUnload。上面的落盘可能已打开日志文件，这里关掉
           （落盘线程此时还没建，GpuLogClose 照样先停线程再关文件），再注销 ETW。 */
        GpuLogClose(TRUE);
        RkgEtwUninit();
    }
    return Status;   /* 成功即由 dxgkrnl 接管分发表 */
}
