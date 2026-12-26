// etw.c：GPU 内核驱动自己的 ETW provider（TraceLogging）——注册注销、复位、MMU 故障、固件、抢占、分页、翻页、视频事件。
// 文档：KMD-DIAG-ETW
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// provider 名 RK3588Gpu.Kmd，GUID 由名字按 TraceLoggingProvider.h 的算法派生（名字转大写后 SHA1，同名得同值），
// 板上可以按名字开会话。事件、字段与关键字见 docs/kmd/diagnostics/etw/reference.md。
//
// 为什么只有本文件包含 TraceLoggingProvider.h：那个头文件按模块生成事件元数据与写函数，provider 句柄不能跨模块；
// 其它 .c 只调本文件的函数。事件元数据随本目标文件进 .rdata，驱动的 .rdata 不在 PAGE 段里，是非分页的。
//
// IRQL：RkgEtwInit/RkgEtwUninit 是 PASSIVE；ResetRequest/MmuFault/Preempt/VideoJobFail/VideoMmuFault ≤ DISPATCH，
// FlipDone 在 DISPATCH，其余 PASSIVE。每次只写一次事件，不分配、不拿锁。provider 没开时 TraceLoggingWrite 先判级别
// 与关键字，不求参数、不写。
#include "gpuversion.h"   // GPU_DRIVER_VERSION：驱动版本串（取自 MSBuild 属性 Rk3588GpuVersion，见 gpuversion.h），本文件报告它
#include "rk3588gpu.h"
#include <TraceLoggingProvider.h>
#include "etw.h"

TRACELOGGING_DEFINE_PROVIDER(g_RkgEtwProvider, "RK3588Gpu.Kmd",
                             (0x396706f7, 0x045a, 0x57af, 0xac, 0x75, 0x04, 0xce, 0x12, 0xeb, 0xcd, 0x0e));

static volatile LONG mRkgEtwRegistered;    // 1 = EtwRegister 成功；注销只做一次，写事件不判它（未注册的句柄是空操作）
static volatile LONG mRkgEtwEnable;        // 最近一次 ControlEtwLogging 的 Enable：0 或 1
static volatile LONG mRkgEtwLevel;         // 最近一次 ControlEtwLogging 的 Level

// ---- 注册与注销（ddi.c DriverEntry、device.c RkgDxgkUnload） -----------------------------------------------------------

_Use_decl_annotations_
NTSTATUS
RkgEtwInit (VOID)
{
  NTSTATUS St = TraceLoggingRegister(g_RkgEtwProvider);

  if (!NT_SUCCESS(St)) {
    return St;                                     // 调用方只写一行日志：没有会话时事件本来就没有，驱动仍然加载
  }
  InterlockedExchange(&mRkgEtwRegistered, 1);
  GpuLog('I', "etw: provider RK3588Gpu.Kmd {396706f7-045a-57af-ac75-04ce12ebcd0e} registered (driver %s, keywords 0x%x)",
         GPU_DRIVER_VERSION, RKG_ETW_KW_ALL);
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
VOID
RkgEtwUninit (VOID)
{
  if (InterlockedExchange(&mRkgEtwRegistered, 0) != 0) {
    TraceLoggingUnregister(g_RkgEtwProvider);
    GpuLog('I', "etw: provider unregistered");
  }
}

// ---- 复位请求（reset.c RkgResetRequest，≤ DISPATCH） ------------------------------------------------------------------

// 原因、节点、最后完成的 fence 三个都是数字：名字由读者按 reference.md 的表解，事件里不放字符串。
_Use_decl_annotations_
VOID
RkgEtwResetRequest (ULONG Reason, ULONG Node, UINT LastCompletedFenceId)
{
  TraceLoggingWrite(g_RkgEtwProvider, "ResetRequest",
                    TraceLoggingLevel(RKG_ETW_LEVEL_WARNING),
                    TraceLoggingKeyword(RKG_ETW_KW_RESET),
                    TraceLoggingUInt32(Reason, "Reason"),
                    TraceLoggingUInt32(Node, "Node"),
                    TraceLoggingUInt32(LastCompletedFenceId, "LastCompletedFenceId"));
}

// ---- 整卡复位的两个 DDI（ddi.c） --------------------------------------------------------------------------------------

// Begin = 1 是进 DDI（Stage 0、耗时 0），Begin = 0 是出 DDI：Stage 是停在哪一步，耗时从 Tdr.T0 算。
_Use_decl_annotations_
VOID
RkgEtwResetFromTimeout (ULONG Stage, BOOLEAN Begin, NTSTATUS Status, ULONG64 ElapsedUs)
{
  TraceLoggingWrite(g_RkgEtwProvider, "ResetFromTimeout",
                    TraceLoggingLevel(RKG_ETW_LEVEL_WARNING),
                    TraceLoggingKeyword(RKG_ETW_KW_RESET),
                    TraceLoggingUInt32(Stage, "Stage"),
                    TraceLoggingBoolean(Begin, "Begin"),
                    TraceLoggingNTStatus(Status, "Status"),
                    TraceLoggingUInt64(ElapsedUs, "ElapsedUs"));
}

// Failed = 1 表示 ①～④ 有一步失败，Restart 走 LOST 分支（没有 TDR 在跑时两者都是 0）。
_Use_decl_annotations_
VOID
RkgEtwRestartFromTimeout (ULONG Stage, BOOLEAN Begin, BOOLEAN Failed, NTSTATUS Status, ULONG64 ElapsedUs)
{
  TraceLoggingWrite(g_RkgEtwProvider, "RestartFromTimeout",
                    TraceLoggingLevel(RKG_ETW_LEVEL_INFORMATIONAL),
                    TraceLoggingKeyword(RKG_ETW_KW_RESET),
                    TraceLoggingUInt32(Stage, "Stage"),
                    TraceLoggingBoolean(Begin, "Begin"),
                    TraceLoggingBoolean(Failed, "Failed"),
                    TraceLoggingNTStatus(Status, "Status"),
                    TraceLoggingUInt64(ElapsedUs, "ElapsedUs"));
}

// 单引擎复位：节点与返回码。RkgDxgkResetEngine 在每条出口调用：成功写 STATUS_SUCCESS，
// 失败写真实返回码（开关关时同样写）。
_Use_decl_annotations_
VOID
RkgEtwResetEngine (ULONG Node, NTSTATUS Status)
{
  TraceLoggingWrite(g_RkgEtwProvider, "ResetEngine",
                    TraceLoggingLevel(RKG_ETW_LEVEL_WARNING),
                    TraceLoggingKeyword(RKG_ETW_KW_RESET),
                    TraceLoggingUInt32(Node, "Node"),
                    TraceLoggingNTStatus(Status, "Status"));
}

// ---- MMU 页错误（hw.c GpuLogAsFaults，DPC 里调） -----------------------------------------------------------------------

// FAULTSTATUS 的位：[7:0] 异常码，[9:8] 访问类型，bit10 decoder/slave，[31:16] source id（panthor_mmu.c 的同一约定）。
// 这里只拆前两个进独立字段，其余按原值进 FaultStatus，读者要看时不用自己移位。
_Use_decl_annotations_
VOID
RkgEtwMmuFault (ULONG As, ULONG FaultStatus, ULONG64 Address, ULONG64 Extra)
{
  TraceLoggingWrite(g_RkgEtwProvider, "MmuFault",
                    TraceLoggingLevel(RKG_ETW_LEVEL_ERROR),
                    TraceLoggingKeyword(RKG_ETW_KW_FAULT),
                    TraceLoggingUInt32(As, "As"),
                    TraceLoggingHexUInt32(FaultStatus, "FaultStatus"),
                    TraceLoggingUInt32(FaultStatus & 0xFFu, "Exception"),
                    TraceLoggingUInt32((FaultStatus >> 8) & 3u, "Access"),
                    TraceLoggingHexUInt64(Address, "Address"),
                    TraceLoggingHexUInt64(Extra, "FaultExtra"));
}

// ---- 固件停、启动（fw.c，PASSIVE） ------------------------------------------------------------------------------------

// 停：GpuMcuHaltAndDisable 覆盖 FW_STOP、FW_START 的失败回退、引擎复位的前置停止与 GpuQuiesce 的关机/睡眠，四条路径都打。
// McuStatus 是停下之后的 MCU_STATUS 原值；ElapsedUs 从函数入口算。
_Use_decl_annotations_
VOID
RkgEtwFirmwareHalt (NTSTATUS Status, ULONG McuStatus, ULONG64 ElapsedUs)
{
  TraceLoggingWrite(g_RkgEtwProvider, "FirmwareHalt",
                    TraceLoggingLevel(RKG_ETW_LEVEL_INFORMATIONAL),
                    TraceLoggingKeyword(RKG_ETW_KW_FW),
                    TraceLoggingNTStatus(Status, "Status"),
                    TraceLoggingUInt32(McuStatus, "McuStatus"),
                    TraceLoggingUInt64(ElapsedUs, "ElapsedUs"));
}

// 启：GpuFwReloadAndStart 只在引擎复位的重新启动路径上，调一次 GpuOpFwStart。Out.McuStatus 在成功时也有效。
_Use_decl_annotations_
VOID
RkgEtwFirmwareReload (NTSTATUS Status, ULONG McuStatus, ULONG64 ElapsedUs)
{
  TraceLoggingWrite(g_RkgEtwProvider, "FirmwareReload",
                    TraceLoggingLevel(RKG_ETW_LEVEL_INFORMATIONAL),
                    TraceLoggingKeyword(RKG_ETW_KW_FW),
                    TraceLoggingNTStatus(Status, "Status"),
                    TraceLoggingUInt32(McuStatus, "McuStatus"),
                    TraceLoggingUInt64(ElapsedUs, "ElapsedUs"));
}

// ---- 抢占（submit.c，≤ DISPATCH） --------------------------------------------------------------------------------------

// 一条事件说明抢占走到哪一步：Result 是 RKG_ETW_PREEMPT_*，Removed 的含义随 Result 变（见 reference.md）。
// LastCompletedFenceId 取同一时刻 Dev->LastCompletedFenceId，便于和日志、DMA_PREEMPTED 通知对齐。
_Use_decl_annotations_
VOID
RkgEtwPreempt (UINT FenceId, ULONG Result, ULONG Removed, UINT LastCompletedFenceId)
{
  TraceLoggingWrite(g_RkgEtwProvider, "Preempt",
                    TraceLoggingLevel(RKG_ETW_LEVEL_INFORMATIONAL),
                    TraceLoggingKeyword(RKG_ETW_KW_PREEMPT),
                    TraceLoggingUInt32(FenceId, "FenceId"),
                    TraceLoggingUInt32(Result, "Result"),
                    TraceLoggingUInt32(Removed, "Removed"),
                    TraceLoggingUInt32(LastCompletedFenceId, "LastCompletedFenceId"));
}

// ---- 分页操作（paging.c RkgDxgkBuildPagingBuffer，PASSIVE） ------------------------------------------------------------

// 每次 BuildPagingBuffer 一条，字段直接取入参：Operation 是 DXGK_OPERATION_*，Segment 与 Bytes 按操作类型取，
// Fence 只有 SIGNAL_MONITORED_FENCE 有值。高频事件：级别 5（详细），只在会话选到详细级别时写。
_Use_decl_annotations_
VOID
RkgEtwPagingOp (ULONG Operation, ULONG Segment, ULONG64 Bytes, ULONG64 Fence, NTSTATUS Status)
{
  TraceLoggingWrite(g_RkgEtwProvider, "PagingOp",
                    TraceLoggingLevel(RKG_ETW_LEVEL_VERBOSE),
                    TraceLoggingKeyword(RKG_ETW_KW_PAGING),
                    TraceLoggingUInt32(Operation, "Operation"),
                    TraceLoggingUInt32(Segment, "Segment"),
                    TraceLoggingUInt64(Bytes, "Bytes"),
                    TraceLoggingUInt64(Fence, "Fence"),
                    TraceLoggingNTStatus(Status, "Status"));
}

// ---- 翻页完成（dispout_irq.c 的 DPC，DISPATCH） ------------------------------------------------------------------------

// 一个源的一次垂直同步报完 CRTC_VSYNC 后打一条。VsyncCount 是 RKG_DISP.Irq.VsyncCount（FS_FIELD 计数，只有量帧的口在加）。
// DPC 里只做一次写事件，不分配、不拿锁；四个字段都是数字。
_Use_decl_annotations_
VOID
RkgEtwFlipDone (ULONG Source, ULONG Targets, ULONG64 ScanPa, ULONG64 VsyncCount)
{
  TraceLoggingWrite(g_RkgEtwProvider, "FlipDone",
                    TraceLoggingLevel(RKG_ETW_LEVEL_VERBOSE),
                    TraceLoggingKeyword(RKG_ETW_KW_FLIP),
                    TraceLoggingUInt32(Source, "Source"),
                    TraceLoggingUInt32(Targets, "Targets"),
                    TraceLoggingHexUInt64(ScanPa, "ScanPa"),
                    TraceLoggingUInt64(VsyncCount, "VsyncCount"));
}

// ---- 视频事件（vdec.c 的三个挂点，各自在对应日志行的同一位置、同一 IRQL 输出一次） --------------------------------------

// 字段由 etw.h 纯函数段的结构给出：挂点先用与日志行同一组的输入填结构，再把结构原样写进事件。事件是日志行的
// 结构化副本，用途、归属与日志行的对应见 docs/video/platform/diagnostics/design.md。

// 视频作业失败（vdec.c RkgVidJobDpc 的错误位与硬件超时分支，DPC，DISPATCH）。作业失败行每个失败的作业写一行，
// 事件随它一条：失败跟着一次复位，频率受复位限制，不限次。
_Use_decl_annotations_
VOID
RkgEtwVideoJobFail (const RKG_ETW_VID_JOB_FAIL *Fields)
{
  TraceLoggingWrite(g_RkgEtwProvider, "VideoJobFailed",
                    TraceLoggingLevel(RKG_ETW_LEVEL_ERROR),
                    TraceLoggingKeyword(RKG_ETW_KW_VIDEO),
                    TraceLoggingUInt32(Fields->Node, "Node"),
                    TraceLoggingUInt32(Fields->Fence, "Fence"),
                    TraceLoggingUInt32(Fields->Reason, "Reason"),
                    TraceLoggingHexUInt32(Fields->Vdec0, "Vdec0"));
}

// 视频引擎复位完成（vid_reset.c vidRecoverRun，复位工作项，PASSIVE）。复位完成行只在复位成功时写，事件随它一条；
// 失败的复位只有一行 E，不打事件（它的字段没有"完成"的取值可填）。
_Use_decl_annotations_
VOID
RkgEtwVideoEngineReset (const RKG_ETW_VID_RST *Fields)
{
  TraceLoggingWrite(g_RkgEtwProvider, "VideoEngineReset",
                    TraceLoggingLevel(RKG_ETW_LEVEL_INFORMATIONAL),
                    TraceLoggingKeyword(RKG_ETW_KW_VIDEO),
                    TraceLoggingUInt32(Fields->Node, "Node"),
                    TraceLoggingUInt32(Fields->Soft, "Soft"),
                    TraceLoggingUInt32(Fields->Hard, "Hard"),
                    TraceLoggingHexUInt32(Fields->Status0, "Status0"),
                    TraceLoggingHexUInt32(Fields->Status1, "Status1"));
}

// 视频 IOMMU 页错误（vid_reset.c 的 vidPfScene，由 vdec.c RkgVidJobDpc 的页错误分支调用，DPC，DISPATCH）。页错误行在每一次上报前写一条，
// 事件随它一条；复位期间到达、被忽略的故障只计数，日志与事件都不写。
_Use_decl_annotations_
VOID
RkgEtwVideoMmuFault (const RKG_ETW_VID_MMU_FLT *Fields)
{
  TraceLoggingWrite(g_RkgEtwProvider, "VideoMmuFault",
                    TraceLoggingLevel(RKG_ETW_LEVEL_ERROR),
                    TraceLoggingKeyword(RKG_ETW_KW_VIDEO),
                    TraceLoggingUInt32(Fields->Group, "Group"),
                    TraceLoggingHexUInt32(Fields->Iova, "Iova"),
                    TraceLoggingUInt32(Fields->Write, "Write"),
                    TraceLoggingHexUInt32(Fields->Status, "Status"),
                    TraceLoggingUInt32(Fields->Pid, "Pid"),
                    TraceLoggingUInt32(Fields->Fence, "Fence"));
}

// ---- DxgkDdiControlEtwLogging 的状态（ddi.c） -------------------------------------------------------------------------

// 三步：存状态、写一行日志、打一个事件。它只在 DxgKrnl 的 DriverEvents（0x400）翻转时来，按驱动调、没有适配器
// 上下文、PASSIVE，频率极低。自己的 provider 由 ETW 直接通知开关，这里不拿它开关任何事件。
_Use_decl_annotations_
VOID
RkgEtwControlLogging (BOOLEAN Enable, ULONG Flags, UCHAR Level)
{
  InterlockedExchange(&mRkgEtwEnable, Enable ? 1 : 0);
  InterlockedExchange(&mRkgEtwLevel, Level);
  GpuLog('I', "ddi: ControlEtwLogging enable=%u flags=0x%x level=%u", (ULONG)(Enable ? 1 : 0), Flags, (ULONG)Level);
  TraceLoggingWrite(g_RkgEtwProvider, "DxgkDriverEvents",
                    TraceLoggingLevel(RKG_ETW_LEVEL_INFORMATIONAL),
                    TraceLoggingKeyword(RKG_ETW_KW_CONTROL),
                    TraceLoggingBoolean(Enable, "Enable"),
                    TraceLoggingHexUInt32(Flags, "Flags"),
                    TraceLoggingUInt32(Level, "Level"));
}
