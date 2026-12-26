// wddmif.h：GPU 内核驱动 WDDM 部分各源文件之间的内部声明头，不进用户态。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-ENTRY、KMD-DIAG-FINJ、KMD-MEM-PT、KMD-MEM-ALLOC、KMD-SCH-FENCE、KMD-PWR-RTPM
//
// 本文件的几组内容：
//   * 上报给系统的节点 0 fence 号的判定（`RkgFenceReportCompleted` / `RkgFenceReportFaulted`），抢占请求按节点序分派，
//     运行时电源 DDI 的入参与完成协议。这几项是纯判定：report.c、ddi.c 与 submit.c 用同一份，主机自测也编这一份。
//     页错误上报与完成上报共用一个"最后上报值"。
//   * DDI 入口 RkgDxgk* 的声明与 RKG_DDI_* 计数枚举——实现分布：ddi.c（A/B 类桩）、qai.c（QAI）、escape.c（Escape）、
//     paging.c（分页五个；DestroyProcess 的编排在 ddi.c）；DriverEntry 在 ddi.c 挂表。
//   * 诊断计数 RkgDiagCountQai/RkgDiagCountDdi/RkgDiagSnapshot——内联实现（存储在 GPU_DEVICE.Diag），
//     ISR/DPC/NotifyInterrupt/Escape 的分段计数点在各实现文件。
//   * RkgDxgkSynchronize（替代 WdfInterruptAcquireLock，实现在 hw.c）。
//   * vm.c 的三个 AS 助手原型（paging.c 的 FLUSH_TLB 经这里调）。
//   * RKG_PAGING_REC 与 RkgPagingExecute（paging.c 实现，提交路径的 Paging 提交调）。
//   * 分页记录的遍历宏与头字节数宏、RkgDiagNoteUnknownQai、RkgTdrAbandon、GpuFwLoadFromImageCopy、诊断日志的
//     RkgQaiTypeName（qai.c）与 RkgDiagLogCounters（ddi.c）。
//   * 分页计数写入口 RkgDiagCountPgOp/RkgDiagCountPg/RkgDiagAddPg/RkgDiagReadPg 与下标枚举 RKG_PGC_*；分配查询
//     RkgAllocQuery 与 NOTIFY_RESIDENCY 簿记 RkgAllocNoteResidency（alloc.c 实现）；日志"不打开文件"开关
//     GpuLogSetNoOpen（log.c 实现）。
//   * 普通上下文（WDDM 组）、普通提交、节点 fence 退役表、完成/抢占/页错误上报的声明与全程锁序。
//   * 内核声明从 DDI 入口一节起，只在 `_KERNEL_MODE` 下编，`render.h` 也跟着它走。
#pragma once

#if defined(_KERNEL_MODE)
#include "render.h"
#endif
#include "rk3588gpu_wddm.h"

// =====================================================================================================================
// 0. 上报给系统的 fence 号（DMA_COMPLETED 与 DMA_PAGE_FAULTED 共用一个"最后上报值"）
// =====================================================================================================================

// 反汇编到的一处校验在页错误分支上：dxgmms2!VidSchDdiNotifyInterruptWorker 处理 DMA_PAGE_FAULTED 时先按
// FaultedFenceId 调 dxgmms2!VidSchiVerifyDriverReportedFenceId，通过后调 VidSchiProcessIsrCompletedPacket。
// 校验本身：报出的号与节点记下的两个 fence 值分别比相等，相等就通过；否则再与节点记下的
// 上限比大小，比节点的完成值小、或比上限大就返回失败并记 0x119（VIDEO_SCHEDULER_INTERNAL_ERROR）
// 子类型 1，报出的号与它记下的值进 Arg2、Arg3（开发板实测 1874774、1874775）。因此驱动侧必须把页错误上报的号
// 也算进"最后上报值"（RKG_DEVICE.LastCompletedFenceId）——页错误上报不得低于它（低了就改报它），完成上报不大于
// 它就不报。完成上报那条路径是否也过这个校验未反汇编到 [推断]。
// 依据：载荷定义 [SDK: shared/d3dkmddi.h 的 DXGKARGCB_NOTIFY_INTERRUPT_DATA（DmaCompleted / DmaPageFaulted）]。
#define RKG_FENCE_REPORT_SKIP    0u   // 完成上报：不大于最后上报值，不报
#define RKG_FENCE_REPORT_SEND    1u   // 完成上报：报
#define RKG_FENCE_REPORT_AS_IS   0u   // 页错误上报：按肇事 fence 报
#define RKG_FENCE_REPORT_RAISED  1u   // 页错误上报：肇事 fence 低于最后上报值，改报最后上报值

// 完成上报（DMA_COMPLETED）：返回 RKG_FENCE_REPORT_SEND 时报 FenceId，*LastReported 前进到它；返回 RKG_FENCE_REPORT_SKIP
// 时不报，*LastReported 不变。LastReportedId 为 0 表示还没报过任何 fence。出参可以给 NULL。
static __inline uint32_t
RkgFenceReportCompleted (uint32_t FenceId, uint32_t LastReportedId, uint32_t *LastReported)
{
  if (LastReportedId != 0u && (int32_t)(FenceId - LastReportedId) <= 0) {
    if (LastReported != NULL) {
      *LastReported = LastReportedId;
    }
    return RKG_FENCE_REPORT_SKIP;
  }
  if (LastReported != NULL) {
    *LastReported = FenceId;
  }
  return RKG_FENCE_REPORT_SEND;
}

// 页错误上报（DMA_PAGE_FAULTED）：*ReportId 是报给系统的号，*LastReported 是报完之后的最后上报值。肇事 fence 比
// 最后上报值小时改报最后上报值并返回 RKG_FENCE_REPORT_RAISED——系统已经把它之前的都当完成，再报小的就是倒退。
// 节点 0 的页错误只由退役表在故障项到达表头时报（submit.c 的 RkgRetireAdvanceLocked），那时它之前的提交都已报完成；
// 调用前 pfplan.h 的 RkgPfPlan 已查过"最后完成值 < 号 ≤ 最后提交值"，不满足的不调，所以节点 0 不会走到改报。
// 改报的号等于最后完成值，系统收到后什么也不做（docs/external/dxgkrnl/scheduling.md 的"页错误上报"一节），只是不蓝屏。
// 出参可以给 NULL。
static __inline uint32_t
RkgFenceReportFaulted (uint32_t FaultedFenceId, uint32_t LastReportedId, uint32_t *ReportId, uint32_t *LastReported)
{
  uint32_t Id = FaultedFenceId;
  uint32_t Raised = RKG_FENCE_REPORT_AS_IS;

  if (LastReportedId != 0u && (int32_t)(FaultedFenceId - LastReportedId) < 0) {
    Id = LastReportedId;
    Raised = RKG_FENCE_REPORT_RAISED;
  }
  if (ReportId != NULL) {
    *ReportId = Id;
  }
  if (LastReported != NULL) {
    *LastReported = Id;
  }
  return Raised;
}

// 抢占请求按节点序分派（ddi.c 的 RkgDxgkPreemptCommand）：节点 0 交 3D 的调度线程；报给系统的节点里的视频节点
// （节点 1～11：在运行的 vdec0、AV1、编码核 0、VDPU121、rkjpegd、VEPU121 四核、RGA3 核 0 与 IEP2 按这个次序编号，跳过的
// 单元不占号）交 vid_mcore.c 的 RkgVidPreempt，由它按节点表取引擎；其余节点序（不小于报给系统的节点数，或超过视频节点
// 的上限）拒绝。
// 抢占应答的载荷属于请求所在的节点 [SDK: shared/d3dkmddi.h 的 DXGKARGCB_NOTIFY_INTERRUPT_DATA：
// DmaCompleted 与 DmaPreempted]，交错了节点就会带着别的节点的完成值应答。
// NodeCount 是报给系统的节点数（GPU_VIDEO.NodeCount；0 = 还没算过，按只有节点 0 处理）。
#define RKG_PREEMPT_ROUTE_3D        0u
#define RKG_PREEMPT_ROUTE_VIDEO     1u
#define RKG_PREEMPT_ROUTE_INVALID   2u
// 视频节点的最大节点序，等于视频主引擎数（video_calc.h 的 RKG_VID_ENGINE_MASTER_COUNT）。本头不包含 video_calc.h（主机单测与
//   各内核源文件各自包含本头），因此写字面量；report.c 的编译期断言要求两者相等，主引擎数加 1 时这里同改。
//   第二引擎（vdec1、编码核 1 与 RGA3 核 1）不产生自己的节点，加它们的描述不改这里
#define RKG_PREEMPT_VIDEO_NODE_MAX  11u

static __inline uint32_t
RkgPreemptRoute (uint32_t NodeOrdinal, uint32_t NodeCount)
{
  if (NodeOrdinal == 0u) {
    return RKG_PREEMPT_ROUTE_3D;
  }
  if (NodeOrdinal < NodeCount && NodeOrdinal <= RKG_PREEMPT_VIDEO_NODE_MAX) {
    return RKG_PREEMPT_ROUTE_VIDEO;
  }
  return RKG_PREEMPT_ROUTE_INVALID;
}

// =====================================================================================================================
// 0.5 运行时电源的 DDI 入参与完成协议（纯判定；rtpm_hub.c 与主机单测用同一份）
//     F 状态切换的入参：组件序不小于报告的组件数、或 F 状态不小于该组件的状态数时返回 STATUS_INVALID_PARAMETER，
//     不调完成回调；组件 0 只有 F0，收到 F0 时收下但不动作、也不调完成回调。
// =====================================================================================================================
#define RKG_FSTATE_REQ_SWITCH    0u   // 采纳：要切换（视频组件的 F0 或 F1）
#define RKG_FSTATE_REQ_NOACT     1u   // 采纳：组件 0 的 F0，不动作、不调完成回调
#define RKG_FSTATE_REQ_BAD_COMP  2u   // 拒绝：组件序不小于报告的组件数
#define RKG_FSTATE_REQ_BAD_F     3u   // 拒绝：F 状态不小于该组件的状态数

static __inline uint32_t
RkgFStateRequestPlan (uint32_t Reported, uint32_t Component, uint32_t StateCount, uint32_t FState)
{
  if (Component >= Reported) {
    return RKG_FSTATE_REQ_BAD_COMP;
  }
  if (FState >= StateCount) {
    return RKG_FSTATE_REQ_BAD_F;
  }
  return (StateCount < 2u) ? RKG_FSTATE_REQ_NOACT : RKG_FSTATE_REQ_SWITCH;
}

// 控制请求的 GUID：dxgkrnl 的三个电源管理 GUID 各对应一个状态（1 准备启动、2 已启动、3 已停止），其余 GUID 返回 0
//   （不支持）。字节序是 GUID 在内存里的布局（前三段小端），取值 [SDK: shared/d3dkmddi.h 的
//   GUID_DXGKDDI_POWER_MANAGEMENT_PREPARE_TO_START、STARTED 与 STOPPED]。
#define RKG_RTPM_CTL_NONE      0u
#define RKG_RTPM_CTL_PREPARE   1u
#define RKG_RTPM_CTL_STARTED   2u
#define RKG_RTPM_CTL_STOPPED   3u

static __inline uint32_t
RkgRtpmCtlState (const uint8_t *Guid)
{
  static const uint8_t Prepare[16] = { 0xd4, 0x49, 0xa5, 0xcb, 0x3a, 0xcf, 0x5c, 0x44,
                                       0x94, 0x68, 0x23, 0x83, 0xfd, 0x52, 0x31, 0x16 };
  static const uint8_t Started[16] = { 0x1d, 0x9c, 0x92, 0x6c, 0x76, 0x7d, 0x38, 0x45,
                                       0x93, 0xad, 0x44, 0x9d, 0xc9, 0xfd, 0xc2, 0x39 };
  static const uint8_t Stopped[16] = { 0x21, 0x96, 0x9d, 0x0a, 0x21, 0xbc, 0xd4, 0x4d,
                                       0xa0, 0xfc, 0xd9, 0x76, 0xe4, 0x28, 0xf7, 0x38 };
  uint32_t             I;

  if (Guid == NULL) {
    return RKG_RTPM_CTL_NONE;
  }
  for (I = 0u; I < 16u; I++) {
    if (Guid[I] != Prepare[I]) {
      break;
    }
  }
  if (I == 16u) {
    return RKG_RTPM_CTL_PREPARE;
  }
  for (I = 0u; I < 16u; I++) {
    if (Guid[I] != Started[I]) {
      break;
    }
  }
  if (I == 16u) {
    return RKG_RTPM_CTL_STARTED;
  }
  for (I = 0u; I < 16u; I++) {
    if (Guid[I] != Stopped[I]) {
      break;
    }
  }
  return (I == 16u) ? RKG_RTPM_CTL_STOPPED : RKG_RTPM_CTL_NONE;
}

// 系统请求的完成：只有"整卡复位推迟"与"设备正在停止"两种情形不在这里调完成回调——前者留着请求等
//   RestartFromTimeout 之后再做，后者由停止设备一侧补调。其余动作（含拒绝与已在目标状态）都完成一次。
static __inline uint32_t
RkgRtpmSysCompletes (uint32_t Deferred, uint32_t Stopping)
{
  return ((Deferred != 0u) || (Stopping != 0u)) ? 0u : 1u;
}

// 停止设备时的补调：有未完成的请求时，电源管理状态不是"已停止"（3）就调一次完成回调；已停止时只清标记，
//   不调运行时电源的函数（说明页：STOPPED 之后驱动不应再调任何电源运行时函数）。
#define RKG_RTPM_STOP_NONE   0u   // 没有未完成的请求
#define RKG_RTPM_STOP_CALL   1u   // 调一次完成回调
#define RKG_RTPM_STOP_DROP   2u   // 已停止：只清标记

static __inline uint32_t
RkgRtpmStopPlan (uint32_t Pending, uint32_t PmState)
{
  if (Pending == 0u) {
    return RKG_RTPM_STOP_NONE;
  }
  return (PmState == 3u) ? RKG_RTPM_STOP_DROP : RKG_RTPM_STOP_CALL;
}

#if defined(_KERNEL_MODE)

// =====================================================================================================================
// 1. DDI 入口声明（A 类 34 + B 类 13；签名以 WDK 头的 DXGKDDI_* 宏为准）
// =====================================================================================================================

// ---- ddi.c（A 类里 qai/escape/paging 之外的桩 + B 类全部） ----
DXGKDDI_ADD_DEVICE                       RkgDxgkAddDevice;                 // dispmprt.h
DXGKDDI_START_DEVICE                     RkgDxgkStartDevice;               // dispmprt.h
DXGKDDI_STOP_DEVICE                      RkgDxgkStopDevice;                // dispmprt.h
DXGKDDI_REMOVE_DEVICE                    RkgDxgkRemoveDevice;              // dispmprt.h
DXGKDDI_UNLOAD                           RkgDxgkUnload;                    // dispmprt.h（VOID）
DXGKDDI_RESET_DEVICE                     RkgDxgkResetDevice;               // dispmprt.h（VOID，没有返回值可填 SUCCESS）
DXGKDDI_SET_POWER_STATE                  RkgDxgkSetPowerState;             // dispmprt.h
DXGKDDI_INTERRUPT_ROUTINE                RkgDxgkInterruptRoutine;          // dispmprt.h（HIGH_LEVEL 近似）
DXGKDDI_DPC_ROUTINE                      RkgDxgkDpcRoutine;                // dispmprt.h
DXGKDDI_CREATEDEVICE                     RkgDxgkCreateDevice;              // d3dkmddi.h
DXGKDDI_DESTROYDEVICE                    RkgDxgkDestroyDevice;             // d3dkmddi.h（单参 hDevice）
DXGKDDI_CREATECONTEXT                    RkgDxgkCreateContext;             // d3dkmddi.h
DXGKDDI_DESTROYCONTEXT                   RkgDxgkDestroyContext;            // d3dkmddi.h（单参 hContext）
DXGKDDI_SUBMITCOMMANDVIRTUAL             RkgDxgkSubmitCommandVirtual;      // d3dkmddi.h
DXGKDDI_PREEMPTCOMMAND                   RkgDxgkPreemptCommand;            // d3dkmddi.h
DXGKDDI_CREATEALLOCATION                 RkgDxgkCreateAllocation;          // d3dkmddi.h
DXGKDDI_DESTROYALLOCATION                RkgDxgkDestroyAllocation;         // d3dkmddi.h
DXGKDDI_DESCRIBEALLOCATION               RkgDxgkDescribeAllocation;        // d3dkmddi.h
DXGKDDI_OPENALLOCATIONINFO               RkgDxgkOpenAllocation;            // d3dkmddi.h（首参 hDevice）
DXGKDDI_CLOSEALLOCATION                  RkgDxgkCloseAllocation;           // d3dkmddi.h（首参 hDevice）
DXGKDDI_RESETFROMTIMEOUT                 RkgDxgkResetFromTimeout;          // d3dkmddi.h（APIENTRY CALLBACK）
DXGKDDI_RESTARTFROMTIMEOUT               RkgDxgkRestartFromTimeout;        // d3dkmddi.h（同上）
DXGKDDI_COLLECTDBGINFO                   RkgDxgkCollectDbgInfo;            // d3dkmddi.h
DXGKDDI_QUERYDEPENDENTENGINEGROUP        RkgDxgkQueryDependentEngineGroup; // d3dkmddi.h
DXGKDDI_QUERYENGINESTATUS                RkgDxgkQueryEngineStatus;         // d3dkmddi.h
DXGKDDI_RESETENGINE                      RkgDxgkResetEngine;               // d3dkmddi.h
DXGKDDI_GETNODEMETADATA                  RkgDxgkGetNodeMetadata;            // d3dkmddi.h（第二参 = NodeOrdinalAndAdapterIndex）
// B 类（13）
DXGKDDI_QUERY_CHILD_RELATIONS            RkgDxgkQueryChildRelations;       // dispmprt.h
DXGKDDI_QUERY_CHILD_STATUS               RkgDxgkQueryChildStatus;          // dispmprt.h
DXGKDDI_QUERY_DEVICE_DESCRIPTOR          RkgDxgkQueryDeviceDescriptor;     // dispmprt.h
DXGKDDI_GETSTANDARDALLOCATIONDRIVERDATA  RkgDxgkGetStandardAllocationDriverData; // d3dkmddi.h
DXGKDDI_CALIBRATEGPUCLOCK                RkgDxgkCalibrateGpuClock;         // d3dkmddi.h（最高 DISPATCH）
DXGKDDI_FORMATHISTORYBUFFER              RkgDxgkFormatHistoryBuffer;       // d3dkmddi.h（DISPATCH）
DXGKDDI_SETSTABLEPOWERSTATE              RkgDxgkSetStablePowerState;      // d3dkmddi.h（VOID）
DXGKDDI_SETVIRTUALMACHINEDATA            RkgDxgkSetVirtualMachineData;    // d3dkmddi.h
DXGKDDI_DISPATCH_IO_REQUEST              RkgDxgkDispatchIoRequest;         // dispmprt.h
DXGKDDI_CONTROL_ETW_LOGGING              RkgDxgkControlEtwLogging;         // dispmprt.h（VOID）
DXGKDDI_QUERY_INTERFACE                  RkgDxgkQueryInterface;            // dispmprt.h
DXGKDDI_CANCELCOMMAND                    RkgDxgkCancelCommand;             // d3dkmddi.h（PASSIVE）
DXGKDDI_NOTIFY_ACPI_EVENT                RkgDxgkNotifyAcpiEvent;           // dispmprt.h

// ---- rtpm_hub.c（运行时电源的两个 DDI：无条件登记，能力位为假时系统不会调，见 d3dkmddi.h 的说明页） ----
DXGKDDISETPOWERCOMPONENTFSTATE           RkgDxgkSetPowerComponentFState;   // d3dkmddi.h（不高于 DISPATCH）
DXGKDDIPOWERRUNTIMECONTROLREQUEST        RkgDxgkPowerRuntimeControlRequest; // d3dkmddi.h（不高于 DISPATCH）

// ---- qai.c ----
DXGKDDI_QUERYADAPTERINFO                 RkgDxgkQueryAdapterInfo;          // d3dkmddi.h

// ---- escape.c（实现 Escape；ddi.c 只声明挂表） ----
DXGKDDI_ESCAPE                           RkgDxgkEscape;                    // d3dkmddi.h（PASSIVE）

// ---- diagrep.c（诊断报告的两个 DDI，WDDM 2.4 段；Display 变体各档都挂，只计算变体不挂；报 0 种类型） ----
DXGKDDI_QUERYDIAGNOSTICTYPESSUPPORT      RkgDxgkQueryDiagnosticTypesSupport;  // dispmprt.h（PASSIVE）
DXGKDDI_CONTROLDIAGNOSTICREPORTING       RkgDxgkControlDiagnosticReporting;   // dispmprt.h（PASSIVE）

// ---- paging.c（分页五个；DDI 本体在 paging.c（DestroyProcess 的编排在 ddi.c），挂表在 ddi.c） ----
DXGKDDI_CREATEPROCESS                    RkgDxgkCreateProcess;             // d3dkmddi.h
DXGKDDI_DESTROYPROCESS                   RkgDxgkDestroyProcess;            // d3dkmddi.h
DXGKDDI_SETROOTPAGETABLE                 RkgDxgkSetRootPageTable;          // d3dkmddi.h（VOID）
DXGKDDI_GETROOTPAGETABLESIZE             RkgDxgkGetRootPageTableSize;      // d3dkmddi.h（SIZE_T）
DXGKDDI_BUILDPAGINGBUFFER                RkgDxgkBuildPagingBuffer;         // d3dkmddi.h（PASSIVE）

// =====================================================================================================================
// 2. DDI 计数枚举（Diag.Ddi[] 的下标；顺序 = A 类 34 项、B 类 13 项，显示 16 项在其后）
//    2.9、3.0、3.2 新增的十个槽位的记录桩不在这张表里，计数在 Diag.NewDdi[]（RkgDiagCountNewDdi），
//    因为这张表的长度是 0xE01 对用户态的接口，加项会改 ABI。
// =====================================================================================================================

typedef enum _RKG_DDI {
  RKG_DDI_ADD_DEVICE = 0,
  RKG_DDI_START_DEVICE,
  RKG_DDI_STOP_DEVICE,
  RKG_DDI_REMOVE_DEVICE,
  RKG_DDI_UNLOAD,
  RKG_DDI_RESET_DEVICE,
  RKG_DDI_SET_POWER_STATE,
  RKG_DDI_INTERRUPT_ROUTINE,
  RKG_DDI_DPC_ROUTINE,
  RKG_DDI_CREATEDEVICE,
  RKG_DDI_DESTROYDEVICE,
  RKG_DDI_CREATECONTEXT,
  RKG_DDI_DESTROYCONTEXT,
  RKG_DDI_SUBMITCOMMANDVIRTUAL,
  RKG_DDI_PREEMPTCOMMAND,
  RKG_DDI_CREATEALLOCATION,
  RKG_DDI_DESTROYALLOCATION,
  RKG_DDI_DESCRIBEALLOCATION,
  RKG_DDI_OPENALLOCATION,
  RKG_DDI_CLOSEALLOCATION,
  RKG_DDI_RESETFROMTIMEOUT,
  RKG_DDI_RESTARTFROMTIMEOUT,
  RKG_DDI_COLLECTDBGINFO,
  RKG_DDI_QUERYDEPENDENTENGINEGROUP,
  RKG_DDI_QUERYENGINESTATUS,
  RKG_DDI_RESETENGINE,
  RKG_DDI_GETNODEMETADATA,
  RKG_DDI_QUERY_CHILD_RELATIONS,
  RKG_DDI_QUERY_CHILD_STATUS,
  RKG_DDI_QUERY_DEVICE_DESCRIPTOR,
  RKG_DDI_GETSTANDARDALLOCATIONDRIVERDATA,
  RKG_DDI_CALIBRATEGPUCLOCK,
  RKG_DDI_FORMATHISTORYBUFFER,
  RKG_DDI_SETSTABLEPOWERSTATE,
  RKG_DDI_SETVIRTUALMACHINEDATA,
  RKG_DDI_DISPATCH_IO_REQUEST,
  RKG_DDI_CONTROL_ETW_LOGGING,
  RKG_DDI_QUERY_INTERFACE,
  RKG_DDI_CANCELCOMMAND,
  RKG_DDI_NOTIFY_ACPI_EVENT,
  RKG_DDI_QUERYADAPTERINFO,
  RKG_DDI_ESCAPE,
  RKG_DDI_CREATEPROCESS,
  RKG_DDI_DESTROYPROCESS,
  RKG_DDI_SETROOTPAGETABLE,
  RKG_DDI_GETROOTPAGETABLESIZE,
  RKG_DDI_BUILDPAGINGBUFFER,
  // 显示 DDI（GpuDisplay = 1 时由 DriverEntry 挂；只追加在尾部，下标 47～62）
  RKG_DDI_IS_SUPPORTED_VIDPN,
  RKG_DDI_ENUMVIDPNCOFUNCMODALITY,
  RKG_DDI_RECOMMENDFUNCTIONALVIDPN,
  RKG_DDI_SETVIDPNSOURCEVISIBILITY,
  RKG_DDI_COMMITVIDPN,
  RKG_DDI_UPDATEACTIVEVIDPNPRESENTPATH,
  RKG_DDI_QUERYVIDPNHWCAPABILITY,
  RKG_DDI_RECOMMENDMONITORMODES,
  RKG_DDI_SETVIDPNSOURCEADDRESS,
  RKG_DDI_GETSCANLINE,
  RKG_DDI_SETPOINTERPOSITION,
  RKG_DDI_SETPOINTERSHAPE,
  RKG_DDI_SYSTEMDISPLAYENABLE,
  RKG_DDI_SYSTEMDISPLAYWRITE,
  RKG_DDI_STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP,
  RKG_DDI_GETCHILDCONTAINERID,
  RKG_DDI_COUNT,                           // 63：0xE01 的 ddi_count，长度锁在 64（加项会改对用户态的接口）
  // 运行时电源的两个 DDI 跟在 RKG_DDI_COUNT 之后，取值不复用前面任何一项。0xE01 的 ddi[] 是 64 项、原有 63 项，
  //   只剩一个空位：SETPOWERCOMPONENTFSTATE 占最后一个（下标 63），POWERRUNTIMECONTROLREQUEST 的下标 64 超出
  //   那张表，计数记在 GPU_VIDEO 的 RtpmDdi（与 NewDdi、HwDdi 同法，只进 StopDevice 的 "ddi counts" 日志行）。
  //   RKG_DDI_COUNT 因此保持 63：escape.c 对 0xE01 的 ddi_slots 与 ddi_count 两个断言都用它。
  RKG_DDI_SETPOWERCOMPONENTFSTATE = RKG_DDI_COUNT,
  RKG_DDI_POWERRUNTIMECONTROLREQUEST,
  RKG_DDI_NAME_COUNT                       // 65：名字表的下标上限（RkgDdiNames）
} RKG_DDI;

C_ASSERT(RKG_DDI_COUNT == 63);            // A 类 34 + B 类 13 + 显示 16
C_ASSERT(RKG_DDI_COUNT <= RKG_DIAG_DDI_SLOTS);
C_ASSERT(RKG_DDI_NAME_COUNT == RKG_DDI_COUNT + 2);

// =====================================================================================================================
// 3. 诊断计数（内联实现；存储在 GPU_DEVICE.Diag，0xE01 的输出）
// =====================================================================================================================

// 未知 QAI 类型表的记账（RkgDiagCountQai 与 RkgDiagNoteUnknownQai 共用）：合计加一，按类型找已有槽或占一个空槽
// 计次数；表满只计合计。任意 IRQL（只做原子操作）。
FORCEINLINE VOID
RkgDiagUnknownQaiAdd (_Inout_ PGPU_DEVICE Dev, _In_ ULONG QaiType)
{
  InterlockedIncrement(&Dev->Diag.UnknownQaiTotal);
  for (ULONG i = 0; i < RKG_DIAG_UNKNOWN_QAI; i++) {
    LONG Old = InterlockedCompareExchange(&Dev->Diag.UnknownQai[i].Type, (LONG)QaiType, -1);
    if (Old == -1 || Old == (LONG)QaiType) {   // 空位占位成功 或 已有同类型槽
      InterlockedIncrement(&Dev->Diag.UnknownQai[i].Count);
      return;
    }
  }
}

// 每个 QAI 类型被问一次计一次；类型 >= 64 进未知表（Type+次数；表满只计合计）
FORCEINLINE VOID
RkgDiagCountQai (_Inout_ PGPU_DEVICE Dev, _In_ ULONG QaiType)
{
  if (QaiType < RKG_DIAG_QAI_SLOTS) {
    InterlockedIncrement(&Dev->Diag.Qai[QaiType]);
    return;
  }
  RkgDiagUnknownQaiAdd(Dev, QaiType);
}

FORCEINLINE VOID
RkgDiagCountDdi (_Inout_ PGPU_DEVICE Dev, _In_ ULONG DdiIndex)
{
  if (DdiIndex < RKG_DIAG_DDI_SLOTS) {
    InterlockedIncrement(&Dev->Diag.Ddi[DdiIndex]);
    return;
  }
  // 运行时电源的第二个 DDI：0xE01 的 ddi[] 已满（64 项），超出的下标记在 GPU_DEVICE 的 RtpmHub.Ddi，只进 StopDevice 的
  //   "ddi counts" 日志行（与 NewDdi、HwDdi 同法）。vid 不参与时没有调用者，这段不执行。
  if ((DdiIndex - RKG_DIAG_DDI_SLOTS) < (ULONG)RKG_RTPM_DDI_SLOTS) {
    InterlockedIncrement(&Dev->RtpmHub.Ddi[DdiIndex - RKG_DIAG_DDI_SLOTS]);
  }
}

// 2.9 与 3.0 新槽位的记录桩计数（下标 = ddilevel.h 的 RKG_DDI_NEWSLOT）。与 RkgDiagCountDdi 分开，
// 因为 Ddi[] 的下标与长度是对用户态 0xE01 的接口，不能再加项。任意 IRQL：只做一次原子加，返回加完的值。
FORCEINLINE LONG
RkgDiagCountNewDdi (_Inout_ PGPU_DEVICE Dev, _In_ ULONG Slot)
{
  if (Slot >= RKG_DIAG_NEWDDI_SLOTS) {
    return 0;
  }
  return InterlockedIncrement(&Dev->Diag.NewDdi[Slot]);
}

// 给 escape 0xE01：快照指针 + 字节数（escape.c 读；格式定义在 rk3588gpu_wddm.h）
FORCEINLINE CONST VOID *
RkgDiagSnapshot (_In_ PGPU_DEVICE Dev, _Out_ PULONG Size)
{
  *Size = (ULONG)sizeof(Dev->Diag);
  return &Dev->Diag;
}

// =====================================================================================================================
// 4. 同步执行（替代 WdfInterruptAcquireLock；hw.c、escape.c、ddi.c 的调用点统一走这里；实现在 hw.c）。
// =====================================================================================================================

typedef _IRQL_requires_same_ BOOLEAN (*RKG_SYNC_PROC)(_In_ PVOID Ctx);
BOOLEAN RkgDxgkSynchronize(_In_ PGPU_DEVICE Dev, _In_ RKG_SYNC_PROC Proc, _In_ PVOID Ctx);

// =====================================================================================================================
// 5. engine.c 的 4 个数据/控制函数给 escape.c 调（签名沿用第 1 段的 (PRKG_REQ, Args*)，原型在 render.h 不动）
//    RkgIo_PANTHOR_DEV_QUERY / RkgIo_VERSION / RkgIo_DEVICE_INFO / RkgIo_ENGINE_CTL
// =====================================================================================================================

// =====================================================================================================================
// 6. vm.c 的 AS 助手（对外导出，签名照 vm.c 里这三个函数的定义）。
//    paging.c 的 FLUSH_TLB 经这三个函数做 AS 命令；RkgAsUnlockRegion 内部已含 RkgFlushCaches。
// =====================================================================================================================

// 三个函数的失败码：STATUS_DEVICE_HARDWARE_ERROR = 这一次等 AS_ACTIVE 超时（或清缓存超时），已写原因、已请求复位；
// RKG_ST_MMU_SKIPPED = MMU 早先已标记为无响应，这条命令没有等待、没有写寄存器（mmuwait.h）。不用 STATUS_DEVICE_BUSY：
// 绑槽把它视为"AS 用完、下轮再试"。
#define RKG_ST_MMU_SKIPPED  STATUS_IO_DEVICE_ERROR
NTSTATUS RkgAsSendCmd     (_In_ PRKG_ENGINE Eng, _In_ ULONG As, _In_ ULONG Cmd);
NTSTATUS RkgAsLockRegion  (_In_ PRKG_ENGINE Eng, _In_ ULONG As, _In_ ULONG64 Va, _In_ ULONG64 Size);
NTSTATUS RkgAsUnlockRegion(_In_ PRKG_ENGINE Eng, _In_ ULONG As);

// =====================================================================================================================
// 7. 分页记录与执行接口
//    RKG_PAGING_REC 是 BuildPagingBuffer 写进 pDmaBufferPrivateData 的驱动内部记录（不进用户态契约）；
//    RkgPagingExecute 由 paging.c 实现，提交路径的 Paging 提交（SubmitCommandVirtual 的 Flags.Paging=1）调。
// =====================================================================================================================

// Op：DXGK_BUILDPAGINGBUFFER_OPERATION 子集 + NOP（值直接取 WDK 枚举，避免魔法数）
#define RKG_POP_NOP                       0xFFFFFFFFu   // 记录尾/占位（DXGK_OPERATION_* 值域之外）
#define RKG_POP_MAP_APERTURE_SEGMENT      ((UINT32)DXGK_OPERATION_MAP_APERTURE_SEGMENT)
#define RKG_POP_UNMAP_APERTURE_SEGMENT    ((UINT32)DXGK_OPERATION_UNMAP_APERTURE_SEGMENT)
#define RKG_POP_VIRTUAL_TRANSFER          ((UINT32)DXGK_OPERATION_VIRTUAL_TRANSFER)
#define RKG_POP_VIRTUAL_FILL              ((UINT32)DXGK_OPERATION_VIRTUAL_FILL)
#define RKG_POP_INIT_CONTEXT_RESOURCE     ((UINT32)DXGK_OPERATION_INIT_CONTEXT_RESOURCE)
#define RKG_POP_UPDATE_PAGE_TABLE         ((UINT32)DXGK_OPERATION_UPDATE_PAGE_TABLE)
#define RKG_POP_FLUSH_TLB                 ((UINT32)DXGK_OPERATION_FLUSH_TLB)
#define RKG_POP_UPDATE_CONTEXT_ALLOCATION ((UINT32)DXGK_OPERATION_UPDATE_CONTEXT_ALLOCATION)
#define RKG_POP_COPY_PAGE_TABLE_ENTRIES   ((UINT32)DXGK_OPERATION_COPY_PAGE_TABLE_ENTRIES)
#define RKG_POP_NOTIFY_RESIDENCY          ((UINT32)DXGK_OPERATION_NOTIFY_RESIDENCY)
#define RKG_POP_SIGNAL_MONITORED_FENCE    ((UINT32)DXGK_OPERATION_SIGNAL_MONITORED_FENCE)

// RKG_PAGING_REC.Flags
#define RKG_PRF_NEED_AS_FLUSH     0x00000001u   // 该进程 RootPa 已绑 AS：写完 PTE 要 LOCK/FLUSH_TLB/UNLOCK
#define RKG_PRF_REPEAT            0x00000002u   // 源 PTE 只有 1 项，复制 Num 项（PTE 地址步进 0）
#define RKG_PRF_INITIAL_UPDATE    0x00000004u   // UpdatePageTable.Flags.InitialUpdate（只记日志）
// 记录位分公共与私有：这里登记 paging.c 私有的记录位，免得以后在这里加 RKG_PRF_* 时撞位。
// 公共位（上面三个及今后新增的 RKG_PRF_*）只在低 16 位里分配；高 16 位（RKG_PRF_PAGING_PRIVATE_MASK）留给 paging.c 私用，
// 只由 paging.c 生产与消费（ddi.c 的遍历不看 Flags）。paging.c 里有同名同值的 #define（替换列表逐字相同的重复定义合法，不报 C4005）。
#define RKG_PRF_PAGING_PRIVATE_MASK 0xFFFF0000u
#define RKG_PG_RF_NOTIFY_EVICTION 0x00010000u      // paging.c 私有：UpdatePageTable.Flags.NotifyEviction（执行时清"已链接"位、不再置位）
#define RKG_PG_RF_PT_PA           0x00020000u      // paging.c 私有：附加数据末尾是记录尾（页表物理地址 + 锁令牌，见下）
C_ASSERT(((RKG_PRF_NEED_AS_FLUSH | RKG_PRF_REPEAT | RKG_PRF_INITIAL_UPDATE) & RKG_PRF_PAGING_PRIVATE_MASK) == 0);
C_ASSERT(((RKG_PG_RF_NOTIFY_EVICTION | RKG_PG_RF_PT_PA) & ~RKG_PRF_PAGING_PRIVATE_MASK) == 0);

// 记录尾（附加数据末尾，计入 DataBytes；由 RKG_PG_RF_PT_PA 标明）：
//   UPDATE 16 B = {目标表物理地址, 锁令牌}
//   COPY   32 B = {目的表物理地址, 源表物理地址, 目的锁令牌, 源锁令牌}
// PA 只用来在执行时核对保存的 CPU 地址仍映射这一页；令牌是驱动内的 64 位序号（单调递增、永不复用，0 = 没锁上），
// 生成记录时（DDI 内）锁住的页表页在 Dev 的旁表里按令牌查（paging.c 第 2 节）——记录里不放指针：私有数据会被系统
// 复制或重提交，字节里放指针会在副本上重复解锁。
#define RKG_PG_TAIL_UPDATE_BYTES  ((ULONG)(2u * sizeof(ULONG64)))
#define RKG_PG_TAIL_COPY_BYTES    ((ULONG)(4u * sizeof(ULONG64)))

typedef struct _RKG_PAGING_REC {
  UINT32          Op;                     // RKG_POP_*（= DXGK_BUILDPAGINGBUFFER_OPERATION 子集 + NOP）
  UINT32          Flags;                  // RKG_PRF_*
  HANDLE          hProcess;               // DXGKARG_BUILDPAGINGBUFFER.hProcess 原样（分页进程簿记 = 系统进程）
  PVOID           CpuVirtual;             // 目标页表 CPU 地址（UpdatePageTable.PageTableAddress.CpuVirtual）；只在生成它的 DDI 期间
                                          // 可信，记录执行时只用来核对表是否已被撤掉，读写经记录尾里锁住的那一页（paging.c 第 2 节）
  UINT64          StartIndex;             // 起始 PTE 序号（写往目标页表的第 StartIndex 项）
  UINT64          Num;                    // PTE 项数（REPEAT 置位时源只有 1 项）
  UINT64          FirstPteVirtualAddress; // 该批 PTE 覆盖的首 GPU VA（AS LOCKADDR 区间用）
  // DriverProtection 与 AllocSeq 各 32 位，合占 8 字节，记录头为 64 字节（hwq.h 的 RKG_HWQ_FENCE_HDR_BYTES 按 64
  // 核对）。DriverProtection 只用 RKG_PROT_* 的低 3 位（rk3588gpu_wddm.h 的 RKG_PROT_*）；另两种操作复用它放源起始号与根表段号，
  // 两者都是 32 位的 UINT，放得下。
  UINT32          DriverProtection;       // RKG_PROT_*（仅叶级有效）
  UINT32          AllocSeq;               // 叶级 UPDATE：生成时 RkgAllocQuery 取到的分配序号（RKG_ALLOC_INFO.Seq）；没有分配或
                                          // 不是本驱动的分配为 0。执行时记进该进程 VM 的映射变更表，执行时不再访问 hAllocation
  UINT32          Level;                  // = UpdatePageTable.PageTableLevel（0 = 叶表写页描述符；>=1 写表描述符）
  UINT32          DataBytes;              // 紧随其后的附加数据字节数：DXGK_PTE 数组 Num × 16（REPEAT 时 16）+ 记录尾
                                          // （RKG_PG_TAIL_UPDATE_BYTES / RKG_PG_TAIL_COPY_BYTES）
  DXGK_PTE        Pte[1];                 // 附加数据（变长，跟在记录头后面；整条字节数见 RKG_PAGING_REC_BYTES）
} RKG_PAGING_REC;

// 逐条执行一条分页记录（CPU 页表写 + DC 清理 + AS 命令；幂等可重放）。实现在 paging.c。
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgPagingExecute(_In_ PGPU_DEVICE Dev, _In_ const RKG_PAGING_REC *Rec);

// RkgPagingExecute 的一个成功码：页表已写，但该 VM 占着 AS 而 TLB 失效没做成（AS 命令超时、MMU 已标记为无响应而跳过、
// 或清缓存超时；mmuwait.h）。调用者仍然执行后续记录，但这个分页包在 GPU 复位之前不报完成：VidMm 收到完成就可能回收
// 旧映射指向的物理页，GPU 的 TLB 里却可能还留着旧映射。取 STATUS_PENDING，NT_SUCCESS 为真，不算"被拒"。
#define RKG_PG_ST_WAIT_RESET  STATUS_PENDING

// 结束一段分页记录里还没执行的那些记录所占的页表锁（幂等：执行过的记录查不到令牌，什么都不做）。PrivData/PrivBytes 是
// 记录的字节范围，DmaBytes 是同一范围的 DMA 令牌字节数（条数 = DmaBytes / RKG_PAGING_DMA_TOKEN_BYTES）；步进与执行端
// 同一规则。返回扫过的记录条数。只给"这些记录以后不会再执行"的路径用（系统队列作业释放、ddi.c 的 Resubmission 跳过）；
// 会被照常提交的记录（生成时写不下之前已写进缓冲的那些）不能调——判据与各调用点的结论见 paging.c 第 2.9 节节首。
// 实现在 paging.c。≤ DISPATCH。
_IRQL_requires_max_(DISPATCH_LEVEL)
ULONG RkgPagingDropRecords(_In_ PGPU_DEVICE Dev, _In_opt_ PVOID PrivData, _In_ ULONG PrivBytes, _In_ ULONG DmaBytes);

// 设备停止/卸载：在途（Dev->PgPtInFlight）不为零说明有记录没走到结束路径 —— 写一行 'E'（带三个计数）并把旁表里剩下的
// 逐项解锁、释放。为零时什么都不做。实现在 paging.c。≤ DISPATCH。
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID RkgPagingPtLocksDrain(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);

// ---- 驱动自留内存区（paging.c 第 2.9 节） ----------------------------------------------------------------------------
// 驱动自己的页与它的一份系统映射：页由 MmAllocatePagesForMdlEx 给出（页已锁、由 MmFreePagesFromMdl 归还），映射只建一次、
// 活到设备停止。目的页落在这块里时呈现按块内映射写（不自建 MDL、不借 MDL_PAGES_LOCKED），CohFlushOnMap 也在这块页上做
// 真正的缓存清理。建立失败时 PgOwn 保持 NULL，调用方一律走回退，行为与没有这块时相同。
// Open 只在 PASSIVE（等池、建映射）；Bytes 夹在 [1 MiB, 32 MiB] 内取整到页。Close 在设备停止/移除时调一次。
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgPgOwnOpen(_In_ PGPU_DEVICE Dev, _In_ ULONG64 Bytes);
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgPgOwnClose(_In_ PGPU_DEVICE Dev);
// [Pa, Pa+Bytes) 整段落在自留区的一页里时回块内的内核可写地址，否则回 NULL。不建 MDL、不分配、不加锁（PgOwn 只在 PASSIVE
// 建立一次、停止时释放一次）。≤ DISPATCH。
_IRQL_requires_max_(DISPATCH_LEVEL)
PVOID RkgPgOwnMap(_In_ const PGPU_DEVICE Dev, _In_ ULONG64 Pa, _In_ ULONG Bytes);
// 块长（0 = 没建）。只进日志与主机单测。≤ DISPATCH。
_IRQL_requires_max_(DISPATCH_LEVEL)
ULONG64 RkgPgOwnBytes(_In_ const PGPU_DEVICE Dev);
// 块内第 Index 页的物理地址（0 = 没建或越界）。只给主机单测与诊断：测试靠它把一张页表的叶项指到块里。≤ DISPATCH。
_IRQL_requires_max_(DISPATCH_LEVEL)
ULONG64 RkgPgOwnPagePa(_In_ const PGPU_DEVICE Dev, _In_ ULONG Index);

// =====================================================================================================================
// 8. 分页记录的遍历约定、未知 QAI 登记、TDR 收尾、固件重装与诊断日志的声明
// =====================================================================================================================

// ---- 8.1 分页记录遍历约定（paging.c 的 BuildPagingBuffer 写、SubmitCommandVirtual(Flags.Paging=1) 读） ---------------
//   记录条数 N = DmaBufferSize / RKG_PAGING_DMA_TOKEN_BYTES（每条记录在 DMA 缓冲写一个 8 B 令牌 {Op, RecBytes}）；
//   第 i 条紧跟第 i−1 条，步进 = RKG_PAGING_REC_BYTES(前一条)；累计步进不得超过 DmaBufferPrivateDataSize（防御）。
//   生产端（paging.c 的 RkgPgEmit 与余量计算）与消费端（ddi.c 的遍历）都只用这里的三个宏，不各自定义；
//   记录头字节数单列 RKG_PAGING_REC_HDR_BYTES，RKG_PAGING_REC_BYTES 由它推出（数值不变：头 64 B + DataBytes）。
#define RKG_PAGING_DMA_TOKEN_BYTES  8u
#define RKG_PAGING_REC_HDR_BYTES    ((ULONG)FIELD_OFFSET(RKG_PAGING_REC, Pte))
#define RKG_PAGING_REC_BYTES(r)     (RKG_PAGING_REC_HDR_BYTES + (ULONG)(r)->DataBytes)
C_ASSERT(RKG_PAGING_REC_HDR_BYTES == 64u);   // 分页侧、hwq.c 的写栅栏记录与 ddi.c 的满表上限都按 64 字节的头算

// ---- 8.2 Escape 权限：管理员位缓存在 CreateDevice 簿记的 RKG_DEVICE.IsAdmin（创建它的进程是否 elevated 管理员：
// SeTokenIsAdmin 且 TokenElevation.TokenIsElevated，CreateDevice 时查一次）。Escape 分发层经 render.h 的
// RkgDeviceLookup 认出设备后直接读这一位，认不出按非管理员处理。
// 管理级码另在 Escape 现场复核一次：分发层取调用线程的有效令牌（有模拟时是模拟令牌），与设备上的管理员位都成立才放行。
// 判定次序与每一格的拒绝原因见 driver/escape_calc.h 的 RkgEscAdmit。
// 显示状态查询不要求带设备：没有带管理员设备的调用方，由它在 Escape 现场用下面的函数判调用进程的主令牌
// （同一套判定；实现在 ddi.c，ntifs.h 只在那里包含）。
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN RkgCallerIsElevatedAdmin(VOID);
// 调用线程的有效令牌是否为 elevated 管理员（判定同上：SeTokenIsAdmin 且 TokenElevation.TokenIsElevated）。
// 分发层只对管理级码、且设备上的管理员位成立时调它（其余情况用不到，省一次令牌捕获）。
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN RkgCallerThreadIsElevatedAdmin(VOID);

// ---- 8.3 未支持 QAI 类型进未知表（其余返回 STATUS_NOT_SUPPORTED，并把类型号记进 Diag 未知表） -------------------------
// RkgDiagCountQai 对类型 >= 64 已进未知表；qai.c 对 < 64 但不应答的类型再调本函数（不重复计 Qai[]）。
FORCEINLINE VOID
RkgDiagNoteUnknownQai (_Inout_ PGPU_DEVICE Dev, _In_ ULONG QaiType)
{
  if (QaiType >= RKG_DIAG_QAI_SLOTS) {
    return;                                          // RkgDiagCountQai 已记
  }
  RkgDiagUnknownQaiAdd(Dev, QaiType);
}

// ---- 8.4 CollectDiagnosticInfo（device.c 实现，ddi.c 挂表；签名照 dispmprt.h 的 DXGKDDI_COLLECTDIAGNOSTICINFO） ----------
DXGKDDI_COLLECTDIAGNOSTICINFO RkgDxgkCollectDiagnosticInfo;

// ---- 8.5 TDR 未收尾就停用适配器 ------------------------------------------------------------------------------------------
// ResetFromTimeout 之后 dxgkrnl 不调 RestartFromTimeout、直接 StopDevice/RemoveDevice 时：Eng->Tdr.Active 为 1 就把
// 停在 RESETTING 的引擎收回成 LOST、Active 清 0、记 'W'；不为 1 什么都不做。HwGate 只在 ResetFromTimeout 内持有，
// 这里不访问。实现在 ddi.c（与两个 FromTimeout 同一 TU）；device.c 的 StopDevice/关机共用拆除入口与 RemoveDevice 入口调。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgTdrAbandon(_In_ PGPU_DEVICE Dev, _In_ PCSTR Why);

// ---- 8.6 固件从主机侧镜像副本重装 ----------------------------------------------------------------------------------------
// D3（睡眠/休眠/关机）拆除保留 StartDevice 读入的 Fw.Image（Fw.Loaded = FALSE），D0 的 bringup 用本函数从内存重装（交给
// GpuOpFwLoad 的内存内流程，不做文件 I/O）；没有镜像 → STATUS_INVALID_DEVICE_STATE。前提同 GpuOpFwLoad：HwState ON、
// 调用者持 CtlLock。实现在 fw.c（与 GpuFwLoadFromFile 并列；原型放这里，fw.c 包含本头核对签名）。
_IRQL_requires_(PASSIVE_LEVEL)
VOID GpuFwLoadFromImageCopy(_In_ PGPU_DEVICE Dev, _Out_ RK3588GPU_FW_LOAD_OUT *Out);

// ---- 8.7 诊断日志（用于查明 dxgkrnl 问了哪些 QAI 与 DDI：StartDevice 之后很快 StopDevice、RemoveDevice（Code 43）时，
//      看不出系统问了什么、拒了哪个） ---------------------------------------------------------------------------------------
// DXGKQAITYPE_* 值 → 名字（不带 DXGKQAITYPE_ 前缀；表按 WDK 26100 d3dkmddi.h 的数值 0..48 写，不认识的回 "?"）。实现在 qai.c。
// 任意 IRQL。
PCSTR RkgQaiTypeName(_In_ ULONG QaiType);
// 把 Dev->Diag 的 DDI 计数表（RkgDiagCountDdi 的 Ddi[]）、QAI 类型计数表（Qai[]）、未知 QAI 表（UnknownQai[] + 合计）各打成
// 'I' 行：只打非零项，一行多项 "name=count" 空格分隔，一行放不下就续行（"(cont.)"）；全零打 "(none)"。只读计数（快照语义，
// 不清零）。实现在 ddi.c（DDI 名字表在那里）；device.c 的 StopDevice 开头调。≤ DISPATCH（GpuLog 的限制）。
VOID RkgDiagLogCounters(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);

// =====================================================================================================================
// 9. 分页计数、分配查询与日志开关的声明（交界接口只追加，上文声明不删改）
//    9.1 分页计数写入口（paging.c 的模块级计数并入 GPU_DEVICE.Diag；写法同 RkgDiagCountDdi）
//    9.2 分配查询与 NOTIFY_RESIDENCY 簿记（RKG_ALLOC 本体是 alloc.c 私有，其他文件只经这里的函数访问）
// =====================================================================================================================

// ---- 9.1 分页计数 ---------------------------------------------------------------------------------------------------
// Diag.Pg[] 的下标。[0, 14) 与共享头 rkgpu_diag_paging 的 14 个标量逐项同义（escape.c 按名逐项拷进 0xE01，
// 0xE01 布局不变）；下标 14 起是新增计数，只进 RKG_DIAG 与日志（ddi.c RkgDiagLogCounters
// 在 StopDevice 时打出），0xE01 的 ABI 升到 3 时再进 0xE01。新计数只追加在表的末尾（RKG_PGC_COUNT 之前），已有下标不改。
// 计数口径：PgOp[] = BuildPagingBuffer 调用次数（含 multipass 重调）；UPDATE 相关的
// RESERVED_HITS / EVICT_NOTIFY 与下面新增的 UPDATE 类计数按"操作数"记（MultipassOffset == 0 且本次至少写出一条记录后记一次）；
// 例外：RESV_REWRITE 在执行时按"改写了预留项的记录数"记。
// 同样在执行时按记录数计的（以 paging.c 计数点为准）：PROC_GONE（RkgPgExecUpdate 与 RkgPgExecFlush 各一处，
// 含 UPDATE 与 FLUSH_TLB 两种记录）、AS_FLUSH / AS_FLUSH_FAIL（RkgPgAsFlush，同由这两种记录的执行调到，真发了 AS 命令才计）——
// 记录路径每执行一条记录计一次，切块（一个 UPDATE 拆成多条记录）与 Resubmission 重放会重复计；当场执行的路径（pDmaBuffer == NULL
// 的立即执行，及没有私有数据区时的最后处理执行）每个操作计一次。
typedef enum _RKG_PGC {
  // ---- 进 0xE01 paging 块（= rkgpu_diag_paging 同名字段） ----
  RKG_PGC_IMMEDIATE = 0,        // immediate         pDmaBuffer == NULL 当场执行的次数
  RKG_PGC_RECORDS,              // records           写进 pDmaBufferPrivateData 的记录条数
  RKG_PGC_EXECUTED,             // executed          RkgPagingExecute 执行的记录条数
  RKG_PGC_INSUFFICIENT,         // insufficient      返回 STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER 的次数
  RKG_PGC_PTE_WRITTEN,          // pte_written       写出的页表项数（UPDATE + COPY；用 RkgDiagAddPg）
  RKG_PGC_BAD,                  // bad               参数不合法、记日志按空操作处理的次数
  RKG_PGC_RESERVED_HITS,        // reserved_hits     Level 1 更新与本进程预留区重叠（操作数）
  RKG_PGC_EVICT_NOTIFY,         // evict_notify      UpdatePageTable.Flags.NotifyEviction（操作数）
  RKG_PGC_PROCESS_CREATED,      // process_created   CreateProcess
  RKG_PGC_PROCESS_DESTROYED,    // process_destroyed DestroyProcess
  RKG_PGC_RESV_OK,              // resv_ok           预留成功
  RKG_PGC_RESV_FAIL,            // resv_fail         预留失败（不致命）
  RKG_PGC_SET_ROOT,             // set_root          SetRootPageTable
  RKG_PGC_DC_CLEAN,             // dc_clean          RkgDcCleanRange(Mdl) 调用次数
  RKG_PGC_E01_COUNT,            // = 14：以上进 0xE01；以下只进 RKG_DIAG 与日志
  // ---- 新增计数（paging.c 写；注释首词是 RkgDiagLogCounters 输出日志用的 key） ----
  RKG_PGC_RESV_REWRITE = RKG_PGC_E01_COUNT, // resv_rewrite  执行时改写了预留项的记录数（无切块与重放时 = 操作数；对照 reserved_hits）
  RKG_PGC_RESV_UNLINK,          // resv_unlink      NotifyEviction 涉及装预留项的上级表（"已链接"位清位）的操作数
  RKG_PGC_RESV_LEAF_WRITE,      // resv_leaf_write  Level 0 覆盖区与本进程预留区重叠（'E'；应为 0）
  RKG_PGC_LEAF_ALLOC,           // leaf_alloc       叶表页分配张数（每进程 32）
  RKG_PGC_LEAF_FREE,            // leaf_free        叶表页释放张数（进程全退后 = leaf_alloc）
  RKG_PGC_LEAF_FAIL,            // leaf_fail        叶表分配失败的进程数（进程照建、标"不可建内核对象"）
  RKG_PGC_EXCL_MISMATCH,        // excl_mismatch    独占分配映进别的进程（只记 'E' 并按原样写）
  RKG_PGC_HALLOC_OURS,          // halloc_ours      UPDATE_PAGE_TABLE.hAllocation 是本驱动 RKG_ALLOC（操作数；仅 Level 0 的 UPDATE）
  RKG_PGC_HALLOC_FOREIGN,       // halloc_foreign   hAllocation 非空但不是本驱动 RKG_ALLOC（操作数；仅 Level 0 的 UPDATE）
  RKG_PGC_HALLOC_NULL,          // halloc_null      hAllocation == NULL（操作数；仅 Level 0 的 UPDATE）
  RKG_PGC_AS_FLUSH,             // as_flush         写完 PTE / FLUSH_TLB 时 VM 占 AS → LOCK/UNLOCK 成功（执行时按记录数，见上）
  RKG_PGC_AS_FLUSH_FAIL,        // as_flush_fail    同上 AS 命令失败（执行时按记录数）
  RKG_PGC_ROOT_AS_UPDATE,       // root_as_update   SetRootPageTable 时 VM 已占 AS → TRANSTAB + UPDATE
  RKG_PGC_PROC_GONE,            // proc_gone        执行时 hProcess 已不是本驱动进程（magic 复核失败，跳过预留项的改写与清位，
                                //                  并记日志；按记录数，UPDATE 与 FLUSH_TLB 记录都计，见上）
  RKG_PGC_KOBJ_MAP,             // kobj_map         内核对象映进本进程预留区（RkgVmMapKernel 成功）
  RKG_PGC_KOBJ_UNMAP,           // kobj_unmap       解除（RkgVmUnmapKernel；进程全退后 = kobj_map）
  RKG_PGC_KOBJ_FAIL,            // kobj_fail        映射失败（无预留 / 叶表缺 / 区内 VA 不足）
  RKG_PGC_RESV_RELINK_L2,       // resv_relink_l2   Level 2 记录把预留区所在项置无效 → 改写指向本进程的 L1
                                //                  （按记录数，记录重放按原值判重不计）；0xE01 paging_ext 尾部追加
  RKG_PGC_COUNT
} RKG_PGC;

C_ASSERT(RKG_DIAG_PG_OPS == RKGPU_DIAG_PAGING_OPS);
C_ASSERT(RKG_PGC_E01_COUNT == 14);                      // = rkgpu_diag_paging 的标量个数（op[] 与 reserved[2] 之外）
C_ASSERT(RKG_PGC_COUNT <= RKG_DIAG_PG_SLOTS);

// BuildPagingBuffer 入口按 Operation 计一次（Diag.PgOp[Op]）；返回计数后的值
// （paging.c 用它决定前 N 次 'W'），Op 越界不计、返回 0。任意 IRQL。
FORCEINLINE LONG
RkgDiagCountPgOp (_Inout_ PGPU_DEVICE Dev, _In_ ULONG Op)
{
  return (Op < RKG_DIAG_PG_OPS) ? InterlockedIncrement(&Dev->Diag.PgOp[Op]) : 0;
}

// 分页标量计数 +1；返回计数后的值（下标越界不计、返回 0）。任意 IRQL。
FORCEINLINE LONG
RkgDiagCountPg (_Inout_ PGPU_DEVICE Dev, _In_ RKG_PGC Idx)
{
  return ((ULONG)Idx < RKG_DIAG_PG_SLOTS) ? InterlockedIncrement(&Dev->Diag.Pg[Idx]) : 0;
}

// 分页标量计数 +N（pte_written 这类按项数加的计数）。任意 IRQL。
FORCEINLINE VOID
RkgDiagAddPg (_Inout_ PGPU_DEVICE Dev, _In_ RKG_PGC Idx, _In_ LONG N)
{
  if ((ULONG)Idx < RKG_DIAG_PG_SLOTS) {
    InterlockedExchangeAdd(&Dev->Diag.Pg[Idx], N);
  }
}

// 读一个分页标量计数（快照语义，日志用）。任意 IRQL。
FORCEINLINE LONG
RkgDiagReadPg (_In_ PGPU_DEVICE Dev, _In_ RKG_PGC Idx)
{
  return ((ULONG)Idx < RKG_DIAG_PG_SLOTS) ? InterlockedCompareExchange(&Dev->Diag.Pg[Idx], 0, 0) : 0;
}

// ---- 9.2 分配查询与驻留簿记（实现在 alloc.c；RKG_ALLOC 布局 alloc.c 私有） ----------------------------------------------
// hAllocation 的口径：本驱动 CreateAllocation 返回给 dxgkrnl 的 DXGK_ALLOCATIONINFO.hAllocation（= alloc.c 的 RKG_ALLOC*），
// 即 BuildPagingBuffer 各操作结构里的 hAllocation 字段（UPDATE_PAGE_TABLE / NOTIFY_RESIDENCY / FILL / TRANSFER …）。
// OpenAllocation 里由 dxg 句柄（DXGK_OPENALLOCATIONINFO.hAllocation）取回同一个 hAllocation，走的是
// DxgkCbAcquireHandleData + DxgkCbReleaseHandleData（alloc.c RkgDxgkOpenAllocation：取回 → RkgAllocFromHandle 识别 →
// 先加设备侧引用 → 当场 Release；Acquire 持有 dxgkrnl 的 rundown，不得跨 DDI）。DxgkCbGetHandleData 对 WDDM ≥ 2.0
// 适配器恒返回 NULL（dxgkrnl 26100.9444 的 DxgGetHandleDataCB），不要用。
// 识别规则（两个函数相同）：NULL、低于 MmSystemRangeStart、未 8 对齐 → "不是本驱动分配"、不解引用；否则读 magic 并核对所属
// 适配器。UPDATE_PAGE_TABLE 里能否取得本驱动句柄由 RKG_PGC_HALLOC_* 三个计数回答。
// 开发板实测：Level 0 的 UPDATE 能取得（ours 136 / foreign 0 / null 25，null 全是 rep 1 的填充与解映射）；
// Level ≥ 1 的 hAllocation 恒为 NULL。
// 生命周期 [推断]：BuildPagingBuffer 被调时该分配一定活着（VidMm 持有）；记录延后到 SubmitCommandVirtual 执行时是否仍活着
// 没查到文档。因此 paging.c 在**生成记录时**查询并把结果并进记录（如把 F_UNCACHED 并成记录 DriverProtection 的
// RKG_PROT_UNCACHED），执行时不再访问 hAllocation。
typedef struct _RKG_ALLOC_INFO {
  ULONG64         Size;             // CreateAllocation 回的 Size（4 KiB 取整）
  ULONG64         ExclusiveVmSeq;   // RKG_ALLOC_PRIV.ExclusiveVmSeq：F_EXCLUSIVE 时 = 用户态驱动给的进程 VM 代号；0 = 不独占
  ULONG           BoFlags;          // RKG_ALLOC_PRIV.BoFlags（第 1 段 RKGPU_PANTHOR_BO_* 原样，只读诊断）
  USHORT          PrivFlags;        // RKG_ALLOC_PRIV.Flags（RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE / F_EXCLUSIVE / F_UNCACHED）
  BOOLEAN         Resident;         // 最近一次 NOTIFY_RESIDENCY 记下的 Resident（没收到过 = FALSE）
  BOOLEAN         Reserved;
  ULONG           SegSet;           // CreateAllocation 报给 VidMm 的段集合（位号 = 段号 − 1）
  LONG            Seq;              // RKG_ALLOC.Seq：第几个建成的分配（分配日志的序号）；不是本驱动分配时 0
} RKG_ALLOC_INFO;

// hAllocation 是本适配器 CreateAllocation 建的 RKG_ALLOC → TRUE 并填 *Info；否则 FALSE、*Info 清零。不拿锁、不记日志、不计数
// （命中率由调用者按操作数记 RKG_PGC_HALLOC_*，仅 Level 0）。
// PASSIVE：会解引用非本驱动的内核指针（RkgAllocFromHandle 读 Magic；外来句柄可能指向分页
// 池），只许在 BuildPagingBuffer 生成记录时调用；执行时不再访问 hAllocation（生命周期规则见上）。
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN RkgAllocQuery(_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hAllocation, _Out_ RKG_ALLOC_INFO *Info);

// NOTIFY_RESIDENCY 簿记（RKG_ALLOC.Resident = Resident；驻留时 ResSeg = 系统给的 SegmentId、ResAddr = SegmentOffset；无硬件动作）。
// SegmentId 取自 DXGK_BUILDPAGINGBUFFER_NOTIFYRESIDENCY.PhysicalAddress（D3DGPU_PHYSICAL_ADDRESS）
// [SDK: shared/d3dkmddi.h 的 DXGK_BUILDPAGINGBUFFER_NOTIFYRESIDENCY]。
// 本驱动分配 → 记 Resident、计 Diag.AllocResidentOn/Off、前若干次 'I' 日志（之后 'D'），返回 TRUE；不是本驱动分配 →
// 计 Diag.AllocResidencyForeign、前若干次 'W' 日志（之后 'D'），返回 FALSE。只做簿记，调用者仍返回 SUCCESS。
// PASSIVE：同 RkgAllocQuery，会解引用非本驱动的内核指针（RkgAllocFromHandle
// 读 Magic），只许在 BuildPagingBuffer 内调用（NOTIFY_RESIDENCY 不生成记录，当场簿记）；执行时不再访问 hAllocation。
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN RkgAllocNoteResidency(_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hAllocation, _In_ BOOLEAN Resident, _In_ ULONG SegmentId,
                              _In_ ULONG64 PhysicalAddress);

// DescribeAllocation 的表面描述从哪来——"standard"（标准分配）/ "shared surface"（用户态驱动建的共享表面，RKG_SURF_PRIV）/
// "plain UMD allocation"（无描述，DescribeAllocation 返回 NOT_SUPPORTED）/ "handle not ours"。静态串，只给 ddi.c 的日志包装用。PASSIVE（同上）。
_IRQL_requires_(PASSIVE_LEVEL)
PCSTR RkgAllocDescSource(_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hAllocation);

// ---- 9.3 日志"不打开文件"开关 -------------------------------------------------------------------------------------------
// On = TRUE：之后的 GpuLogPersist 等同 GpuLogPersistIfOpen（日志文件已开就追加，没开不试 ZwCreateFile）；FALSE 恢复。
// device.c 的 SetPowerState(D0) 在 bringup 前置位、后清位并补落一次（恢复时存储栈可能还没返回 D0）。实现在 log.c
// （原型放在这里，与固件重装的原型同法）。任意 IRQL（只写原子量）。
VOID GpuLogSetNoOpen(_In_ BOOLEAN On);


// =====================================================================================================================
// 10. 普通上下文（WDDM 组）、普通提交、节点 fence 退役表、
//     完成/抢占/页错误上报。组的建簿记与销毁在 group.c；作业、退役表、抢占、调度线程侧上报在 submit.c；
//     中断上报原语在 report.c。
//     锁序：CtlLock(L1) → Dev->PagingLock(L1.5) → HwGate(L2) → ProcessLock(L4) / Eng->McuWinLock(L4，两者不同时持有)
//     → SchedLock(L5) → AsLock(L6) → Dev->FlushLock(L7，清缓存与 GPU 软复位共用，持有时不拿别的锁) → EvtLock(L8)
//     → Dev->ReqLock(L9，自旋锁，全局接口 req 的读改写) …；Eng->RetireLock 是自旋锁（谁都可以在持锁时拿，
//     持它时只拿下面的上报锁）。持 HwGate / SchedLock / AsLock / ProcessLock 时不得拿 PagingLock。PagingLock 只护分页包的同步执行；
//     节点 0 的退役表与三种中断上报（DMA_COMPLETED / DMA_PREEMPTED / DMA_PAGE_FAULTED）在 RetireLock 下做。
//     每节点的上报锁 Dev->ReportLock[节点序]（report.c 的三个上报入口内部取）在 RetireLock 之下：谁都可以在持锁时拿它，
//     持它时只调 RkgNotifyInterrupt；RkgNotifyInterrupt 失败时写日志，取日志环的锁。
//     Dev->SysRunLock（PASSIVE，系统上下文硬件队列的执行与拆除串行化）在 PagingLock 之上：持 SysRunLock 可以再取
//     PagingLock（hwq_exec.c 无组队列的执行），反过来不行。有组队列的拆除（hwq.c RkgHwqDestroyOne）持 SysRunLock 再取
//     HwGate 共享与 SchedLock（SysRunLock → HwGate → SchedLock）。SysRunLock 下还取 DevListLock 摘 SysHwQList，
//     DevListLock 下取队列的 SubLock（SysRunLock → DevListLock → RKG_HWQ.SubLock）。
//     叶子锁（持有时不拿别的锁，任意锁下可取）：日志环的锁、Dev->Vid->VidShadHeldLock。
//     虚拟机工作者进程对象的 ProcessLock 另护来宾登记链（VmGuestList）与 SetVirtualMachineData 的记录写入（paging.c、
//     ddi.c）。这两处持它时不再取别的锁：虚拟机退出清理在放开它之后才取 HwGate 共享 → SchedLock 终止组；杀组路径在
//     SchedLock 下只以 Interlocked 写工作者对象的计数，不取 ProcessLock。
// =====================================================================================================================

// ---- 10.1 report.c：中断上报原语（唯一合法路径：SynchronizeExecution → NotifyInterrupt → QueueDpc） -------------------------
// 经同步例程报一次中断事件；没送出去返回 FALSE 并记 'E'。≤ DISPATCH。
BOOLEAN RkgNotifyInterrupt(_In_ PGPU_DEVICE Dev, _In_ const DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data);
// 每节点的上报器：三种节点完成通知只经这三个入口送出（节点 0、1、2；别的节点序写一次原因行、不送）。每个入口在该节点的
// 上报锁内读最后上报值、判单调、经 RkgNotifyInterrupt 上报、送出后写回，返回 TRUE = 已送出。≤ DISPATCH。
//   RkgReportCompleted：DMA_COMPLETED。不超前于最后上报值（(int32)(FenceId − Last) ≤ 0，Last ≠ 0）的不报、记 'W'
//     （重复或倒退的编号会被 VidSch 判 0x119）。
//   RkgReportPreempted：DMA_PREEMPTED。LastCompletedFenceId 取该节点的最后上报值（抢占前最后完成的提交），经
//     *LastCompleted 交回调用者写日志。
//   RkgReportPageFaulted：DMA_PAGE_FAULTED。肇事 fence 低于最后上报值时改报后者（RkgFenceReportFaulted）并写一次原因行，
//     *Reported 是送出的编号，*Raised 表示改报过；未知的 API 序号、流水线阶段与绑定表项按 SDK 的"未知"值填。
//     节点 0 的调用者（submit.c 的 RkgReportTrackFaultLocked）只在退役表头、号满足"最后完成值 < 号 ≤ 最后提交值"时调。
// 节点 0 的最后上报值是 Dev->LastCompletedFenceId，节点 1、2 是 GPU_VIDEO.Eng[引擎号].VidLastFence。
typedef struct _RKG_PF_REPORT {
  UINT                   FenceId;         // 肇事提交的栅栏号
  D3DGPU_VIRTUAL_ADDRESS Va;              // 故障地址；0 = 不是地址错误（看 ErrorCode）
  DXGK_PAGE_FAULT_FLAGS  Flags;
  UINT                   PageTableLevel;
  DXGK_FAULT_ERROR_CODE  ErrorCode;
  HANDLE                 Process;         // DXGK 进程句柄；NULL = 判不出进程
} RKG_PF_REPORT;
BOOLEAN RkgReportCompleted(_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal, _In_ UINT FenceId);
BOOLEAN RkgReportPreempted(_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal, _In_ UINT PreemptionFenceId,
                           _Out_opt_ PUINT LastCompleted);
BOOLEAN RkgReportPageFaulted(_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal, _In_ const RKG_PF_REPORT *P,
                             _Out_opt_ PUINT Reported, _Out_opt_ PBOOLEAN Raised);
// 节点 0 的 DMA_COMPLETED{FenceId}：RkgReportCompleted(Dev, 0, FenceId) 的包装。"连续完成的最大 fence"由 submit.c 的
// 退役表算好再交来，调用者持 Eng->RetireLock（或在没有引擎时串行）。≤ DISPATCH
VOID RkgReportDmaCompleted(_In_ PGPU_DEVICE Dev, _In_ UINT FenceId);

// ---- 10.2 group.c：普通上下文 = 一个 WDDM 组（建簿记与绑槽启动拆开） ------------------------------------------------------
// CreateContext 调 RkgGroupCreateWddmEx（带映像名映射参数，原型在 render.h）：按 RKG_CTX_PRIV（调用者已核
// Magic/Version/QueueCount）做第 1 段 panthor_group_create 的参数检查 → 建组簿记（Slot = -1、State = CREATED）→
// 内核对象（挂起缓冲 ×2 + 每队列接口页走 MCU 窗口；syncobjs + 每队列环走本进程预留区 + 驱动叶表）→
// 挂 Eng->WddmGroups。Vm 的引用由调用者给（成功转给组，失败函数放）。*Out 带一个引用（归上下文）。不绑槽、不 START。
// DestroyContext / DestroyDevice 调：HwGate 共享 + SchedLock 下摘 Eng->WddmGroups、Destroyed = TRUE、RkgGroupKillLocked（在槽：TERMINATE
// → 等 ack → 解绑；正在执行与待发的作业带错完成，其 fence 仍按序退役）→ 放上下文持有的组引用 → 收释放链 → 推进退役表。不持锁调用。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgGroupDestroyWddm(_In_ PRKG_ENGINE Eng, _In_ RKG_GROUP *G);

// ---- 10.3 submit.c：普通提交、退役表、引擎进展 ------------------------------------------------------------------------------
// SubmitCommandVirtual（普通上下文）调：S 已由调用者校验（Magic/Version/QueueCount/各子队列项）。建退役表项（N 个作业）与
// N 个 RKG_JOB → HwGate 共享 → SchedLock：表尾追加（RetireLock）+ LastSubmittedFenceId；组还能收（CREATED 等绑槽 / ACTIVE 能跑）就挂各
// 队列 Pending，已绑槽且没有待处理的抢占时就地推入；组已不能运行则作业当场带错完成 → 推进退役表 → 放锁 → 唤醒调度线程。
// 只入队，不等 GPU。只在内存不足时返回失败（此时什么都没登记）。
_IRQL_requires_(PASSIVE_LEVEL)
// Resubmission = DXGKARG_SUBMITCOMMANDVIRTUAL.Flags.Resubmission。为真时先按序认领组里被抢占保留的原提交
// （内容散列对上 → 原作业继续，不建新作业、不写环），认领不到才按新提交入队。
NTSTATUS RkgWddmSubmit(_In_ PGPU_DEVICE Dev, _In_ RKG_GROUP *G, _In_ const RKG_SUB_PRIV *S, _In_ UINT FenceId, _In_ BOOLEAN Resubmission);
// 分页包 / 空包（同步完成）登记（执行完登记退役表，再推进；无未完成的普通提交时当场报）。表里还有没完成的
// 普通提交 → 登记一项"已完成"压在后面、记 'W' + paging_while_inflight，等前面的完成后一起报。也写 LastSubmittedFenceId。What = 日志用
VOID RkgRetireCompleteNow(_In_ PGPU_DEVICE Dev, _In_ UINT FenceId, _In_z_ PCSTR What);
// 分页包已同步执行，但有 Records 条记录的 TLB 失效没做成（RkgPagingExecute 返回 RKG_PG_ST_WAIT_RESET）：登记一项"未完成"
// 压在退役表尾，不报完成。它挡住其后的完成上报，系统看不到进展，按超时检测做整卡复位；RestartFromTimeout 的
// RkgRetireTdrRestart 补报最后提交值并清表，这一项随之完成。也写 LastSubmittedFenceId。调用者持 PagingLock。
VOID RkgRetireHoldForReset(_In_ PGPU_DEVICE Dev, _In_ UINT FenceId, _In_ ULONG Records);
// 冷丢失的旧组上的空包 / 空提交。与上面同一条退役表、同样的"连续最大"上报，区别是这一项在上报时报冷丢失故障
// （DXGK_INTERRUPT_DMA_PAGE_FAULTED + 厂商码），不报普通 DMA_COMPLETED。G 只用来取进程句柄，不持引用。
VOID RkgRetireColdLostNow(_In_ PGPU_DEVICE Dev, _In_ UINT FenceId, _In_ RKG_GROUP *G, _In_z_ PCSTR What);
// 分页包执行前调（调用者持 PagingLock）。带 Resubmission 且有中途抢占保留的分页包 → 按序认领头一项：不再执行、以新 fence
// 登记"已完成"，返回 TRUE（调用者直接返回 SUCCESS）。不带 Resubmission 的新分页包来时还有保留的 → 放弃它们（'W'），返回 FALSE。
BOOLEAN RkgRetirePagingResubmit(_In_ PGPU_DEVICE Dev, _In_ UINT FenceId, _In_ BOOLEAN Resubmission);
// 从表头起弹出连续已完成的项，报其中最大的 fence；表空且有等待中的抢占时报 DMA_PREEMPTED。提交 DDI、分页 DDI、调度线程都调。≤ DISPATCH
VOID RkgRetireAdvance(_In_ PGPU_DEVICE Dev);
// RestartFromTimeout 调：节点 0 的 last completed 补到 last submitted，然后清空退役表（VidSch 已把全部 fence 当完成）、
// 撤掉等待中的抢占。表项由仍未完成的作业持有的引用兜住，作业之后完成也不会再报。≤ DISPATCH
VOID RkgRetireTdrRestart(_In_ PGPU_DEVICE Dev);
// 设备拆除时的收尾：只回收挂起超时留下的退役状态，不上报完成。
VOID RkgRetireSuspendAbandon(_In_ PGPU_DEVICE Dev);
// TDR 没等到 RestartFromTimeout 就停用适配器（RkgTdrAbandon 调）：系统已把全部 fence 当完成并撤下队列，清空退役表与
// 中途抢占保留的分页包，不上报完成。≤ DISPATCH
VOID RkgRetireTdrAbandon(_In_ PGPU_DEVICE Dev);
// QueryEngineStatus 调：有未完成作业的队列里，最老的 LastProgress 距今超过 JobTimeoutMs → FALSE（不再前进）。
// *StallMs = 停滞最久的队列停了多少毫秒（没有未完成作业 = 0）。只拿 SchedLock（不访问 HwGate：ResetFromTimeout 持独占期间系统也会查引擎状态）。PASSIVE
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN RkgSchedEngineResponsive(_In_ PRKG_ENGINE Eng, _Out_ PULONG StallMs);
// 新路径计数打一行 'I'（RKG_WSTAT + 退役表长度 + 节点 fence）；调度线程 persist 点（有变化、限速 1 s）与 StopDevice 调。≤ DISPATCH
VOID RkgWStatLog(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);

// =====================================================================================================================
// 10. 画面回读的 Escape 处理函数（dispout_wb.c 实现，escape.c 的 WDDM 段分发调）
//     0xE10 DISP_WB 的入出参见 rk3588gpu_wddm.h 的 DISP_WB 布局。信封 level 恒成功（出参缓冲不够时除外），每一笔的成败在出参的
//     Status 与 Reason；权限（管理级 + Level 2、hDevice、管理员位、DiagPhysAccess）由分发层核过。PASSIVE。
// =====================================================================================================================
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgEscDispWb(_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes);


#endif // _KERNEL_MODE
