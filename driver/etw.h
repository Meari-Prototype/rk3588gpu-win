// etw.h：GPU 内核驱动自己的 ETW provider（TraceLogging）——注册注销与事件入口。
// 文档：KMD-DIAG-ETW
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 只有 etw.c 包含 TraceLoggingProvider.h：那个头文件在包含它的每个目标文件里各生成一份事件元数据与写函数，
// provider 句柄也只能在与定义同一个模块里用。其它 .c 调本文件的函数，元数据只留一份。
// 事件、关键字与字段见 docs/kmd/diagnostics/etw/reference.md。
//
// 本文件分两段，写法与 wddmif.h 相同：
//   纯函数段：三个视频事件（VideoJobFailed、VideoEngineReset、VideoMmuFault）的字段结构与填写函数。事件与
//     对应的日志行是同一件事的两份记录，字段取值必须一致，因此换算只在这三个纯函数里做一次，内核调用点与
//     主机单测（hosttest_core 的 VID-PLAT-DIAG etw 组，run-core.ps1 只链接固定的几份 .c）共用同一份。
//   内核段（_KERNEL_MODE 之下）：声明与 IRQL 标注，要用 ntddk.h 的类型。
//
// IRQL：RkgEtwInit/RkgEtwUninit 是 PASSIVE（EtwRegister/EtwUnregister 的要求）；ResetRequest、MmuFault、Preempt、
// 三个视频事件里的 VideoJobFailed 与 VideoMmuFault ≤ DISPATCH（作业判定的 DPC），FlipDone 在 DISPATCH（翻页完成的
// DPC），VideoEngineReset 与其余 PASSIVE。每次只写一次事件，不分配、不拿锁。
// provider 没开时 TraceLoggingWrite 先判级别与关键字，不求参数、不写。
#pragma once

#include "rk3588gpu_wddm.h"   // 定宽整数 uint32_t：纯函数段在主机自测与内核都要编（该头两种模式双通）

// 关键字位：与会话的关键字相与，非 0 才写。高频事件单独一位，缺省采集不带它们。
#define RKG_ETW_KW_RESET      0x00000001u   // 复位请求、复位 DDI、单引擎复位
#define RKG_ETW_KW_FAULT      0x00000002u   // MMU 页错误
#define RKG_ETW_KW_FW         0x00000004u   // 固件停、重载
#define RKG_ETW_KW_PREEMPT    0x00000008u   // 抢占
#define RKG_ETW_KW_PAGING     0x00000010u   // 分页操作（高频）
#define RKG_ETW_KW_FLIP       0x00000020u   // 翻页完成（高频）
#define RKG_ETW_KW_CONTROL    0x00000040u   // ControlEtwLogging 的状态
#define RKG_ETW_KW_VIDEO      0x00000080u   // 视频作业失败、视频引擎复位完成、视频 IOMMU 页错误
#define RKG_ETW_KW_ALL        0x000000ffu

// 事件级别（evntrace.h 的 TRACE_LEVEL_*；内核态不引那个用户态头文件，值按原样写）。
#define RKG_ETW_LEVEL_ERROR          2u
#define RKG_ETW_LEVEL_WARNING        3u
#define RKG_ETW_LEVEL_INFORMATIONAL  4u
#define RKG_ETW_LEVEL_VERBOSE        5u   // 分页、翻页完成这类高频事件：会话选 5 才开，缺省档不带

// ---- 视频事件的字段填写（纯函数段，主机单测与内核共用同一份） ----------------------------------------------------------

// 失败原因的取值：判定值 0～4 原样进事件，名字与 video_calc.h 的 RkgVidJobVerdictName 一一对应
//   （0 none、1 done、2 fail、3 timeout、4 page fault）。越界的判定值在日志里输出 "?"，事件里折叠成 5。
#define RKG_ETW_VID_RSN_OUT_OF_RANGE  5u

// VideoJobFailed 的字段：作业失败行（E vdec: job <N> failed (<原因>): …）的结构化副本。视频作业以提交栅栏号
//   标识，日志行 "job <N>" 的 N 就是栅栏号，因此事件里是一份字段 Fence。
typedef struct _RKG_ETW_VID_JOB_FAIL {
  uint32_t Node;     // 节点号：视频作业在节点 1（video_calc.h 的 RKG_VID_NODE_DECODE），调用点传它
  uint32_t Fence;    // 作业号 = 提交栅栏号，与日志行的 job <N> 相同
  uint32_t Reason;   // 失败原因：0～4 见上，越界折叠成 RKG_ETW_VID_RSN_OUT_OF_RANGE
  uint32_t Vdec0;    // 解码核状态寄存器 0x380 的读数，与日志行的 "0x380 = 0x%08x" 相同
} RKG_ETW_VID_JOB_FAIL;

// VideoEngineReset 的字段：复位完成行（I vdec: engine reset (<原因>) done: … soft <n> hard <n>, …）的结构化副本。
typedef struct _RKG_ETW_VID_RST {
  uint32_t Node;     // 节点号：被复位的视频节点 1
  uint32_t Soft;     // 软复位累计次数（GPU_VIDEO 的 VidRecoverSoft），与完成行的 "soft %ld" 相同
  uint32_t Hard;     // 硬复位累计次数（GPU_VIDEO 的 VidRecoverHard），与完成行的 "hard %ld" 相同
  uint32_t Status0;  // 复位之后组 0 的 STATUS 读数，与完成行 "after: iommu status" 的第一个数相同
  uint32_t Status1;  // 组 1 的 STATUS 读数；0xFFFFFFFF 是"视频不在运行或窗口没有映射、未读到"的标记，原样进事件
} RKG_ETW_VID_RST;

// VideoMmuFault 的字段：视频页错误行（E vdec: page fault group <g> addr <a> <rw> (STATUS …): …）的结构化副本。
typedef struct _RKG_ETW_VID_MMU_FLT {
  uint32_t Group;    // 组号：0 是窗口 0x700 起的一组，1 是 0x740 起的一组；原样进事件（调用点只产生 0 与 1）
  uint32_t Iova;     // 故障地址：PAGE_FAULT_ADDR 的读数，与日志行相同
  uint32_t Write;    // 读写：1 写、0 读，与日志行 " write"/" read" 的选择一致（非 0 的输入归一成 1）
  uint32_t Status;   // 该组 STATUS 的读数，与日志行括号里的值相同
  uint32_t Pid;      // 肇事作业的进程号，与日志行的 pid 相同
  uint32_t Fence;    // 肇事作业的提交栅栏号，与日志行的 fence 相同
} RKG_ETW_VID_MMU_FLT;

// 三个填写函数：输入是日志行取用的同一组值，输出事件字段。只换算、不访问硬件、不分配，任何 IRQL 都可以调。

static __inline void
RkgEtwVidJobFailFill (uint32_t Node, uint32_t Verdict, uint32_t Fence, uint32_t Vdec0,
                      RKG_ETW_VID_JOB_FAIL *Out)
{
  Out->Node = Node;
  Out->Fence = Fence;
  Out->Reason = (Verdict <= 4u) ? Verdict : RKG_ETW_VID_RSN_OUT_OF_RANGE;
  Out->Vdec0 = Vdec0;
}

static __inline void
RkgEtwVidEngineResetFill (uint32_t Node, uint32_t Soft, uint32_t Hard, uint32_t Status0, uint32_t Status1,
                          RKG_ETW_VID_RST *Out)
{
  Out->Node = Node;
  Out->Soft = Soft;
  Out->Hard = Hard;
  Out->Status0 = Status0;
  Out->Status1 = Status1;
}

static __inline void
RkgEtwVidMmuFaultFill (uint32_t Group, uint32_t Iova, uint32_t Write, uint32_t Status, uint32_t Pid,
                       uint32_t Fence, RKG_ETW_VID_MMU_FLT *Out)
{
  Out->Group = Group;
  Out->Iova = Iova;
  Out->Write = (Write != 0u) ? 1u : 0u;
  Out->Status = Status;
  Out->Pid = Pid;
  Out->Fence = Fence;
}

// ---- 内核段：注册注销与事件入口 ----------------------------------------------------------------------------------------

#if defined(_KERNEL_MODE)
#include <ntddk.h>

// 注册与注销。注册失败不阻止驱动加载：事件是可选的，写事件在未注册的句柄上是空操作。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgEtwInit(VOID);
_IRQL_requires_(PASSIVE_LEVEL) VOID     RkgEtwUninit(VOID);

// 复位请求（reset.c RkgResetRequest）。原因码 = RKGPU_RESET_*（8 = 整卡 TDR），节点恒 0（单节点）。
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID RkgEtwResetRequest(_In_ ULONG Reason, _In_ ULONG Node, _In_ UINT LastCompletedFenceId);

// 整卡复位的两个 DDI（ddi.c）。每个走过的开始、结束路径各打一次：Begin = 1 进 DDI，Begin = 0 出 DDI。
// 已有 TDR 在跑时重入的 ResetFromTimeout 不打，那一轮属于先前那次。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgEtwResetFromTimeout(_In_ ULONG Stage, _In_ BOOLEAN Begin, _In_ NTSTATUS Status, _In_ ULONG64 ElapsedUs);

_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgEtwRestartFromTimeout(_In_ ULONG Stage, _In_ BOOLEAN Begin, _In_ BOOLEAN Failed, _In_ NTSTATUS Status, _In_ ULONG64 ElapsedUs);

// 单引擎复位 DDI（ddi.c）。成功与失败的理由都写 Status。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgEtwResetEngine(_In_ ULONG Node, _In_ NTSTATUS Status);

// MMU 页错误（hw.c GpuLogAsFaults，DPC 里调）。FaultStatus 原样传，异常码与访问类型在这里拆。
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID RkgEtwMmuFault(_In_ ULONG As, _In_ ULONG FaultStatus, _In_ ULONG64 Address, _In_ ULONG64 Extra);

// DxgkDdiControlEtwLogging 的状态（ddi.c）：存全局、写一行日志、打一个事件。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgEtwControlLogging(_In_ BOOLEAN Enable, _In_ ULONG Flags, _In_ UCHAR Level);

// 固件停（fw.c GpuMcuHaltAndDisable）与重载启动（fw.c GpuFwReloadAndStart）：返回码、MCU 状态、耗时 µs。
// 两者都只在固件装载/启动/停止的路径上，PASSIVE；失败时 Status 是失败码，成功时是 STATUS_SUCCESS。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgEtwFirmwareHalt(_In_ NTSTATUS Status, _In_ ULONG McuStatus, _In_ ULONG64 ElapsedUs);

_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgEtwFirmwareReload(_In_ NTSTATUS Status, _In_ ULONG McuStatus, _In_ ULONG64 ElapsedUs);

// 抢占（submit.c 的请求、取请求、中途、报 DMA_PREEMPTED、丢弃五处）：每次只打一条，Result 说明是哪一步。
// Removed 的含义随 Result 变，见 docs/kmd/diagnostics/etw/reference.md。≤ DISPATCH：PreemptCommand 在 DDI 里调。
#define RKG_ETW_PREEMPT_REQUEST   1u   // DDI 记下请求
#define RKG_ETW_PREEMPT_TAKEN     2u   // 保留的取值：驱动不再发（只撤未上环项的旧路径已删），解码工具按它认旧记录
#define RKG_ETW_PREEMPT_EMPTY     3u   // 保留的取值：同上
#define RKG_ETW_PREEMPT_MID       4u   // 调度线程取走请求、切表，对仍在执行被切下包的组发了挂起请求
#define RKG_ETW_PREEMPT_REPORTED  5u   // 已报 DMA_PREEMPTED
#define RKG_ETW_PREEMPT_DROPPED   6u   // 抢占代数变了，请求被丢弃

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID RkgEtwPreempt(_In_ UINT FenceId, _In_ ULONG Result, _In_ ULONG Removed, _In_ UINT LastCompletedFenceId);

// 分页操作（paging.c RkgDxgkBuildPagingBuffer）：操作类型、段、字节数、fence、返回码。高频，只在会话开到详细级别时才有。
// Fence 只有 SIGNAL_MONITORED_FENCE 有值，其余操作填 0。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgEtwPagingOp(_In_ ULONG Operation, _In_ ULONG Segment, _In_ ULONG64 Bytes, _In_ ULONG64 Fence, _In_ NTSTATUS Status);

// 翻页完成（dispout_irq.c 的垂直同步 DPC 里报 CRTC_VSYNC 处）：源、目标数、扫描地址、垂直同步计数。
// DPC 在 DISPATCH，只做一次写事件，不分配、不拿锁。
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID RkgEtwFlipDone(_In_ ULONG Source, _In_ ULONG Targets, _In_ ULONG64 ScanPa, _In_ ULONG64 VsyncCount);

// 三个视频事件（vdec.c 的三个挂点，各自在对应日志行的同一位置、同一 IRQL 输出一次；字段由纯函数段的结构给出，
// 用途、归属与日志行的对应见 docs/video/platform/diagnostics/design.md）。
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID RkgEtwVideoJobFail(_In_ const RKG_ETW_VID_JOB_FAIL *Fields);

_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgEtwVideoEngineReset(_In_ const RKG_ETW_VID_RST *Fields);

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID RkgEtwVideoMmuFault(_In_ const RKG_ETW_VID_MMU_FLT *Fields);

#endif // _KERNEL_MODE
