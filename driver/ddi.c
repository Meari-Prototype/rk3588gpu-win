// ddi.c：WDDM 显示微端口驱动的入口与 DDI 表。DriverEntry 读开关，按编译级别（ddilevel.h）与变体（WDDM 或 MCDM）填
//   DRIVER_INITIALIZATION_DATA 并调 DxgkInitialize。本文件只留入口一层：观察日志限频的计数数组（闸门 RkgObs 在 ddi_priv.h）、
//   各 DDI 的诊断包装（RkgLog*）与停设备时的计数表、2.9/3.0/3.2 新槽位的记录桩与 DriverEntry 读的开关、DriverEntry 本身。
//   各 DDI 的本体按族分在 ddi_ctx.c（设备与上下文的建毁）、ddi_submit.c（提交与抢占）、ddi_tdr.c（TDR、调试信息、引擎
//   状态与单引擎复位）、ddi_misc.c（节点元数据起的其余可选 DDI 与进程销毁的编排）、ddi_disp.c（Display 变体的三个桩与周期
//   帧通知开关）；几份共用的声明在 ddi_priv.h。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-ENTRY、KMD-LC-UPG、KMD-DIAG
//
// 函数签名与 IRQL 以 WDK 头为准，各函数前注明头文件名与 DDI 名。
//
// 本文件与 ddi_*.c 只挂表、不实现的 DDI：AddDevice/StartDevice/StopDevice/RemoveDevice/Unload/ResetDevice/SetPowerState
// （device.c）、InterruptRoutine/DpcRoutine（hw.c）、QueryAdapterInfo（qai.c）、Escape（escape.c）、分页五个（paging.c；
// DestroyProcess 的编排在 ddi_misc.c）、分配六个（alloc.c）、硬件调度一族（hwq.c；提交与执行在 hwq_exec.c）。空上下文提交
// 里的 GDI 呈现记录交 hwq_exec.c 的执行端（RkgHwqExecGdiRecord）。
//
// 各节（原 ddi.c 的节号不变）：
//   0. 句柄 → 上下文与观察日志限频（RkgContextFromHandle、RkgObs 在 ddi_priv.h，计数数组 RkgObsCount 在本文件）
//   1. 设备簿记与管理员位（ddi_ctx.c）
//   2. 上下文：普通、系统、空、视频四种，构造与销毁各一份（ddi_ctx.c）
//   3. 完成上报：已移到 report.c（SynchronizeExecution → NotifyInterrupt → QueueDpc 与每节点的上报器）
//   4. 提交与抢占（ddi_submit.c）
//   5. 分配：本体在 alloc.c，本文件只挂表与 RkgLog* 包装
//   6. TDR：ResetFromTimeout 与 RestartFromTimeout 按 WDK 的两阶段分工（ddi_tdr.c）
//   7. 其余 DDI：调试信息、引擎状态、单引擎复位的入口（ddi_tdr.c）；节点元数据、子设备查询、调频校准、虚拟机数据、
//      QueryInterface、I2C 与取消命令（ddi_misc.c）
//   8. 诊断：DDI 名表、停设备时的计数表、RkgLog* 包装（本文件）
//   9. Display 变体专有的三个桩（ddi_disp.c）
//   10. 2.9、3.0 与 3.2 新槽位的记录桩（本文件）
//   之后是 DriverEntry 读的开关（NewDdiStubs、DisplayEngineReset 在本文件，PeriodicFrame 在 ddi_disp.c；HwSch、HwFlipQueue、
//   Vrr 三个在 feature.c）与 DriverEntry 本身。
//
// 主要函数：
//   DriverEntry                     先 GpuLogInit(DriverObject, RegistryPath) 记下驱动对象与服务键路径并读 LiveLog；
//                                    读 HwSch、NewDdiStubs、FeatureProbe；
//                                    接口版本由 RkgDdiLevel 选（27、29、30、31、32，缺省 30），C_ASSERT 核每档的表大小与
//                                    新增槽位起点；MCDM 变体不挂显示 DDI
//   RkgDdiNames / RkgDiagLogCounters / RkgDdiRet / RkgLog*  诊断：DDI 名表、StopDevice 开头打计数表、返回值包装
//   RkgNewDdi*                      2.9、3.0 与 3.2 新槽位的记录桩（NewDdiStubs = 1 时挂）
#include "gpuversion.h"         // GPU_DRIVER_VERSION：驱动版本串（取自 MSBuild 属性 Rk3588GpuVersion，见 gpuversion.h），本文件报告它
#include "ddi_priv.h"         // 本组几份共用的内部声明（句柄 → 上下文、观察日志限频、互调的原型）
#include "video.h"            // GPU_VIDEO 的定义与视频域入口（RkgVidEncResDetach 等提交、复位、上下文的视频一半；
                              //   DestroyProcess 清视频作业的 RkgVidJobPurge）
#include "dispout.h"          // RkgDispIrqInit / RkgDispControlInterrupt（显示中断与 ControlInterrupt）
#include "dispout_audio.h"    // RkgDispAudioDriverEntry：音频状态通知工作项的驱动对象
#include "dispout_hwfq.h"     // RkgHwfqCalcHook：DriverEntry 按开关 HwFlipQueue 挂硬件翻转队列的实体（开关在 feature.c）
#include "dispout_hwfq_k.h"   // 硬件翻转队列的三个实体 DDI（设日志缓冲、更新日志、设中断目标）
#include "etw.h"              // 自己的 ETW provider（注册注销、复位与 MMU 故障事件）
#include "hwq.h"              // 硬件调度开关 HwSch 的取值归一、特性握手判定与节点元数据的三个位
#include "hwq_calc.h"         // RkgHwqWinAbandonAll / RkgHwqTdrRoundSummary：TDR 与启停时收回复位窗口、写本轮汇总（实体在 hwq.c）
#include "feature.h"          // 3.2 特性接口（读 FeatureProbe、回答 GUID_WDDM_INTERFACE_FEATURE，实体在 feature.c）
#include "qiname.h"           // QueryInterface 的接口名表（GUID → 名字、原因、类别）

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


#if defined(RKG_MCDM) && RKG_MCDM
#define RKG_VARIANT_NOTE  ", MCDM variant"
#else
#define RKG_VARIANT_NOTE  ""
#endif

// =====================================================================================================================
// 0. 句柄 → 上下文（hContext 是本驱动建的簿记对象，校验 magic 后取）；设备句柄的核对是 render.h 的 RkgDeviceFromHandle
// =====================================================================================================================

volatile LONG RkgObsCount[RKG_OBS_SLOTS];

// =====================================================================================================================
// 5. 分配：CreateAllocation、DestroyAllocation、OpenAllocation、CloseAllocation、DescribeAllocation 与
//    GetStandardAllocationDriverData 的本体在 alloc.c（RKG_ALLOC 簿记在那里私有）；本文件只有挂表（DriverEntry）与
//    RkgLog* 诊断包装。
// =====================================================================================================================

/* qai.c / escape.c / paging.c / device.c / hw.c 的入口已在 wddmif.h 声明，本文件只在下文挂表 */

// =====================================================================================================================
// 8. 诊断：只记日志，不改行为。
//    * RkgDiagLogCounters：StopDevice 开头把 Diag 的 DDI 计数表、QAI 类型计数表、未知 QAI 表打成 'I' 行。
//    * RkgLog*：DriverEntry 表里返回 NTSTATUS 的入口都挂这一层（QueryAdapterInfo 除外，qai.c 自己记）。它原样调本体
//      （ddi_*.c/device.c/paging.c/escape.c 的 RkgDxgk*）、原样返回本体的返回值，只在本体返回之后记日志：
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

// 超出 0xE01 的 ddi[] 的 DDI 计数名（下标 = GPU_DEVICE 的 RtpmHub.Ddi）：0xE01 的 ddi[] 已满，这一组只进 "ddi counts" 日志
static const PCSTR RkgRtpmDdiNames[RKG_RTPM_DDI_SLOTS] = { "PowerRuntimeControlRequest", NULL };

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
  /* 运行时电源的第二个 DDI：下标 64 起超出 0xE01 的 ddi[]，计数在 GPU_DEVICE 的 RtpmHub.Ddi（与 NewDdi、HwDdi 同法）。 */
  for (i = 0; i < RKG_RTPM_DDI_SLOTS; i++) {
    C = Dev->RtpmHub.Ddi[i];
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
  if (Dev->Disp != NULL && Dev->Disp->Present.PresentCalls != 0) {
    RkgDiagLineBegin(&L, Why, "disp present counts");
    RkgDiagLineAdd(&L, "calls", FALSE, 0, Dev->Disp->Present.PresentCalls);
    RkgDiagLineAdd(&L, "flip", FALSE, 0, Dev->Disp->Present.PresentKinds[RKG_DISP_PRESENT_FLIP]);
    RkgDiagLineAdd(&L, "blt", FALSE, 0, Dev->Disp->Present.PresentKinds[RKG_DISP_PRESENT_BLT]);
    RkgDiagLineAdd(&L, "fill", FALSE, 0, Dev->Disp->Present.PresentKinds[RKG_DISP_PRESENT_FILL]);
    RkgDiagLineAdd(&L, "other", FALSE, 0, Dev->Disp->Present.PresentKinds[RKG_DISP_PRESENT_OTHER]);
    RkgDiagLineAdd(&L, "rejected", FALSE, 0, Dev->Disp->Present.PresentReject);
    if (Dev->Disp->GpuDisplay != 0) { RkgDiagLineAdd(&L, "rotate", FALSE, 0, Dev->Disp->Present.RotateReject); }
    RkgDiagLineAdd(&L, "blt_app_ctx", FALSE, 0, Dev->Disp->Present.BltAppReject);   // 含只计数、没记详情行的
    // 翻页按分配的分类、独立翻转独占标志、降级与降级原因。每种降级原因各一格（downgrade_<key>）。
    RkgDiagLineAdd(&L, "flip_dwm_primary", FALSE, 0, Dev->Disp->Flip.FlipMain);
    RkgDiagLineAdd(&L, "flip_displayable", FALSE, 0, Dev->Disp->Flip.FlipDisplayable);
    RkgDiagLineAdd(&L, "flip_other", FALSE, 0, Dev->Disp->Flip.FlipOther);
    RkgDiagLineAdd(&L, "flip_ifex", FALSE, 0, Dev->Disp->Flip.FlipIfex);
    RkgDiagLineAdd(&L, "flip_downgraded", FALSE, 0, Dev->Disp->Flip.FlipDowngrade);
    RkgDiagLineAdd(&L, "flip_no_record", FALSE, 0, Dev->Disp->Flip.FlipNoRecord);
    {
      CHAR Key[40];

      for (i = RKG_DISP_DFLIP_R_WIDTH; i < RKG_DISP_DFLIP_R_COUNT; i++) {
        (VOID)RtlStringCbPrintfA(Key, sizeof(Key), "downgrade_%s", RkgDispCalcFlipDownKey((uint32_t)i));
        RkgDiagLineAdd(&L, Key, FALSE, 0, Dev->Disp->Flip.FlipDownReasons[i]);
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

    L0[RKG_DISP_FLIP_CLASS_MAIN] = (uint32_t)Dev->Disp->Flip.FlipMain;
    L0[RKG_DISP_FLIP_CLASS_DISPLAYABLE] = (uint32_t)Dev->Disp->Flip.FlipDisplayable;
    L0[RKG_DISP_FLIP_CLASS_OTHER] = (uint32_t)Dev->Disp->Flip.FlipOther;
    for (Lay = 0; Lay < RKG_DISP_FLIP_TRACE_LAYERS - 1u; Lay++) {
      for (Cls = 0; Cls < RKG_DISP_FLIP_COUNT_CLASSES; Cls++) {
        Ov[Lay][Cls] = (uint32_t)Dev->Disp->Flip.FlipOvClass[Lay][Cls];
      }
    }
    if (RkgDispCalcFlipCountsLine((Dev->Disp->Flip.FlipTrace != NULL) ? 1u : 0u, L0, Ov, Cells) != 0u) {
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
  if (Dev->Disp != NULL && (Dev->Disp->Present.PBltFrames != 0 || Dev->Disp->Present.PBltRejects != 0)) {
    RkgDiagLineBegin(&L, Why, "present blt gpu counts");
    RkgDiagLineAdd(&L, "frames", FALSE, 0, Dev->Disp->Present.PBltFrames);
    RkgDiagLineAdd(&L, "ops", FALSE, 0, Dev->Disp->Present.PBltOps);
    RkgDiagLineAdd(&L, "bytes", FALSE, 0, Dev->Disp->Present.PBltBytes);
    RkgDiagLineAdd(&L, "rejected", FALSE, 0, Dev->Disp->Present.PBltRejects);
    RkgDiagLineAdd(&L, "shape", TRUE, RKG_DISP_PBLT_I_SHAPE, Dev->Disp->Present.PBltReasons[RKG_DISP_PBLT_I_SHAPE]);
    RkgDiagLineAdd(&L, "layout", TRUE, RKG_DISP_PBLT_I_LAYOUT, Dev->Disp->Present.PBltReasons[RKG_DISP_PBLT_I_LAYOUT]);
    RkgDiagLineAdd(&L, "record", TRUE, RKG_DISP_PBLT_I_RECORD, Dev->Disp->Present.PBltReasons[RKG_DISP_PBLT_I_RECORD]);
    RkgDiagLineAdd(&L, "fill", TRUE, RKG_DISP_PBLT_I_FILL, Dev->Disp->Present.PBltReasons[RKG_DISP_PBLT_I_FILL]);
    RkgDiagLineAdd(&L, "dma", TRUE, RKG_DISP_PBLT_I_DMA, Dev->Disp->Present.PBltReasons[RKG_DISP_PBLT_I_DMA]);
    RkgDiagLineAdd(&L, "private", TRUE, RKG_DISP_PBLT_I_PRIV, Dev->Disp->Present.PBltReasons[RKG_DISP_PBLT_I_PRIV]);
    RkgDiagLineAdd(&L, "regs", TRUE, RKG_DISP_PBLT_I_REGS, Dev->Disp->Present.PBltReasons[RKG_DISP_PBLT_I_REGS]);
    RkgDiagLineAdd(&L, "flags", TRUE, RKG_DISP_PBLT_I_FLAGS, Dev->Disp->Present.PBltReasons[RKG_DISP_PBLT_I_FLAGS]);
    RkgDiagLineAdd(&L, "multipass", TRUE, RKG_DISP_PBLT_I_MULTIPASS,
                   Dev->Disp->Present.PBltReasons[RKG_DISP_PBLT_I_MULTIPASS]);
    RkgDiagLineFlush(&L);
  }

  // 提交路径对呈现记录的分类计数。只计 Present 类包；bad 一格是"有 DMA 却没有可认的记录"（按空包完成），
  // reject 一格是记录自己的标志或版本自相矛盾（返回 STATUS_INVALID_PARAMETER）。
  if (Dev->Disp != NULL && (Dev->Disp->Present.PBltSubmits != 0 || Dev->Disp->Present.PBltNullPkts != 0 ||
                            Dev->Disp->Present.PBltBadPkts != 0 || Dev->Disp->Present.PBltPktRejects != 0)) {
    RkgDiagLineBegin(&L, Why, "present blt submit counts");
    RkgDiagLineAdd(&L, "record", FALSE, 0, Dev->Disp->Present.PBltSubmits);
    RkgDiagLineAdd(&L, "null", FALSE, 0, Dev->Disp->Present.PBltNullPkts);
    RkgDiagLineAdd(&L, "bad", FALSE, 0, Dev->Disp->Present.PBltBadPkts);
    RkgDiagLineAdd(&L, "reject", FALSE, 0, Dev->Disp->Present.PBltPktRejects);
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

/* ---- 运行时电源的两个 DDI（本体在 rtpm_hub.c） ----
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

/* ---- 进程与分页 DDI（DestroyProcess 的编排在 ddi_misc.c，其余本体在 paging.c） ---- */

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

/* ---- 设备、上下文（ddi_ctx.c）与提交（ddi_submit.c）；分配本体在 alloc.c ---- */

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

  /* 标准分配返回表面描述，共享表面也返回；成功 / 失败各用一个限频槽（失败不挤掉前 16 条成功），行里带描述来源，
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
    /* GUID 后写接口名；返回 STATUS_NOT_SUPPORTED 时在末尾写原因。名表外的只写 GUID。 */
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
// 10. 2.9、3.0 与 3.2 新槽位的记录桩。这十个槽位由头文件按编译级别追加在初始化表末尾
//    （dispmprt.h 的 DRIVER_INITIALIZATION_DATA）。三个已实现的槽位（3.0 的 SetAllocationBackingStore、CreateCpuEvent、
//    DestroyCpuEvent，实体在 bstor.c 与 cpuev.c）级别够就恒挂；其余七个缺省保持 NULL（= 不支持），开关
//    Parameters\NewDdiStubs = 1 时挂上下面这些桩。
//    2.9 的四项与 3.0 的 CancelFlips 属于硬件翻转队列：开关 HwFlipQueue = 1 时挂实体（dispout_hwfq.c，在同一段
//    之后覆盖这些槽位），否则返回 STATUS_NOT_SUPPORTED（本驱动没有声明这个特性）。3.2 的两项见各自函数。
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

/* 3.2：复位显示引擎的实体。判定、返回值与步骤表在 dispout_calc.c 的纯函数与 dispout_resume.c 的本体里；这里只判空、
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

    /* A 类（34 项）。返回 NTSTATUS 的挂 RkgLog*（原样调本体 RkgDxgk*、原样返回，只在返回后记日志）；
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
    Init.DxgkDdiDestroyProcess = RkgLogDestroyProcess;                /* ddi_misc.c（前半在 paging.c） */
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
    Init.DxgkDdiSetPowerComponentFState = RkgLogSetPowerComponentFState;      /* rtpm_hub.c */
    Init.DxgkDdiPowerRuntimeControlRequest = RkgLogPowerRuntimeControlRequest; /* rtpm_hub.c */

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
        /* 第 17 个。dxgkrnl 的缺省桩返回 STATUS_NOT_SUPPORTED，_UpdateLinkInfo 不再容忍，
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
       并豁免 ControlInterrupt）；Display 变体必须非 NULL（用下面的桩），否则 CreateRenderCore 返回 REVISION_MISMATCH */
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
       必须放在它之后。系统在 MaxHwQueuedFlips 为 0 时不发带目标时刻的翻页，也就不调这几个槽位。
       开关取值经 feature.c 的 RkgHwfqLoadValue 取（读开关与状态都在那里）。 */
    {
        ULONG HwfqValue = 0;

        RkgHwfqLoadValue(NULL, &HwfqValue);
        if (RkgHwfqCalcHook(RKG_DDI_LEVEL, HwfqValue) != 0u) {
            Init.DxgkDdiSetFlipQueueLogBuffer = RkgDispHwfqSetFlipQueueLogBuffer;
            Init.DxgkDdiUpdateFlipQueueLog = RkgDispHwfqUpdateFlipQueueLog;
            Init.DxgkDdiCancelQueuedFlips = RkgDispHwfqCancelQueuedFlips;
            Init.DxgkDdiSetInterruptTargetPresentId = RkgDispHwfqSetInterruptTargetPresentId;
            Init.DxgkDdiCancelFlips = RkgDispHwfqCancelFlips;
            GpuLog('I', "ddi: hardware flip queue DDIs hooked (HwFlipQueue=1: set flip queue log buffer, update flip queue "
                   "log, cancel queued flips, set interrupt target present id, cancel flips; reload the driver after "
                   "changing the switch)");
        }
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
