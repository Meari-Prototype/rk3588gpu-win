// rtpm_hub.c：运行时电源三类组件（整个 GPU 的组件 0、视频节点、显示控制器）的汇总与分派——两个运行时电源 DDI
//   （SetPowerComponentFState、PowerRuntimeControlRequest）的入参判定与计数、组件表的建立与启动日志，以及整卡复位等
//   "切换中"的静默期（RkgRtpmHubTdrQuiesce）。状态在 GPU_DEVICE 的 RtpmHub（rk3588gpu.h 的 RKG_RTPM_HUB）。
//   执行在三个域：组件 0 → gpu_rtpm.c，显示组件 → dispout_pwr.c，视频组件 → video_rtpm.c。本文件只调 log.c（GpuLog）
//   与头文件内联；三个域经 Dev->RtpmHub.Sinks（device.c 的 AddDevice 登记的函数指针表）分派，不点名调用它们，三个域
//   也不调本文件——本文件因此不进驱动的调用大环。调任何 sink 都不持锁（三个域的完成回调都在放掉全部驱动锁之后调）。
//   判定的纯函数在 wddmif.h（RkgFStateRequestPlan、RkgRtpmCtlState）、gpu_rtpm_calc.h（RkgGpuRtpmRequestPlan、
//   RkgGpuRtpmCompMerge）与 video_rtpm_calc.h（RkgRtpmCompBuildAll），主机单测直接包含它们。
// 文档：KMD-PWR-RTPM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"            // 视频组件表与运行时电源模式（RkgRtpmCompBuildAll、RkgVidRtpmModeEffective、RkgVidRtpmCompText）
#include "wddmif.h"          // 两个 DDI 的声明、RkgDiagCountDdi / RKG_DDI_*（调用计数）与入参判定的纯函数

// ---- 生命期 ---------------------------------------------------------------------------------------------------------

// AddDevice 调一次（池已清零）：登记三个域的执行端表，初始化去重表的自旋锁与两个静默事件（初始有信号 = 没有切换在
//   进行），显示组件序置"没有报"。此后在设备的生命期内一直有效
_Use_decl_annotations_
VOID
RkgRtpmHubInit (PGPU_DEVICE Dev, const RKG_RTPM_SINKS *Sinks)
{
  ULONG D;

  Dev->RtpmHub.Sinks = Sinks;
  KeInitializeSpinLock(&Dev->RtpmHub.Lock);
  for (D = 0ul; D < (ULONG)RKG_RTPM_DOM_COUNT; D++) {
    KeInitializeEvent(&Dev->RtpmHub.Quiet[D], NotificationEvent, TRUE);
  }
  Dev->RtpmHub.DispComp = RKG_RTPM_INDEX_NONE;
}

// ---- 组件表 ---------------------------------------------------------------------------------------------------------

// 启动设备时随节点表一次建组件表（qai.c 的 RkgVidNodesSet 在发布节点数之前调用）：组件 0 是节点 0（只有 F0），其后每个
//   视频节点一个组件（F0、F1）。开关为 0 或 2 时表照建、不报告（0 由 RkgVidRtpmModeEffective 映射为驱动自管）；没有视频
//   节点时一个组件都不建，GpuRtpm 为 1 时另补组件 0。显示控制器组件（开关 Parameters\DisplayRtpm = 1 时）接在视频的组件
//   之后，由 RkgRtpmCompBuildAll 合表；只有 1 生效，其它取值按 0 并写一行 W。之后写三行启动日志（视频的组件清单、整个
//   GPU 一行、显示组件一行）。返回显示组件序；显示上下文的 PwrComp 由调用者写（本文件不包含 dispout.h）。PASSIVE
_Use_decl_annotations_
ULONG
RkgRtpmHubBuild (PGPU_DEVICE Dev, const struct _RKG_VID_NODE_TABLE *Tab, uint32_t DispMode)
{
  RKG_RTPM_TAB *R = &Dev->RtpmHub.Tab;
  char          RtList[RKG_RTPM_COMP_MAX * 40u + 1u];   // 每项不超过 32 字节（", 15 = node 5 RKJPEGD (F0/F1)"）
  uint32_t      Reported;
  uint32_t      DispIndex;
  uint32_t      Invalid;
  uint32_t      K;

  Reported = 0u;
  DispIndex = RKG_RTPM_INDEX_NONE;
  Invalid = 0u;
  R->Count = RkgRtpmCompBuildAll(RkgVidRtpmModeEffective(Dev->Vid->RtpmMode), DispMode, Tab, &Reported, &DispIndex,
                                 &Invalid, R->Comp);
  // GpuRtpm = 1 时组件 0 要向系统报两个 F 状态：合表的报告数为 0 时置 1（组件数至少为 1，表为空时补建组件 0 的表项）。
  //   组件 0 的表项不改（StateCount 1、Flags 0），对系统的应答由 RkgQaiPowerComponentInfo 按 RkgGpuRtpmComp0 另行给出
  {
    uint32_t Count = R->Count;

    RkgGpuRtpmCompMerge(Dev->GpuRtpm.Mode, &Count, &Reported, R->Comp);
    R->Count = Count;
  }
  R->Reported = Reported;
  Dev->RtpmHub.DispComp = DispIndex;
  if (Invalid != 0u) {
    GpuLog('W', "disp.pwr: device %p: Parameters\\DisplayRtpm value %lu is not 0 or 1: treated as 0, no display "
           "controller component is reported (VideoRtpm %lu, %lu component(s))", Dev, (ULONG)DispMode,
           (ULONG)Dev->Vid->RtpmMode, (ULONG)R->Count);
  }
  // 一次启动设备写一行模式与组件清单：开关为 0 时不写（与没有运行时电源时的启动日志相同）
  if (R->Count != 0u) {
    RtList[0] = '\0';
    for (K = 0u; K < R->Count; K++) {
      const RKG_RTPM_COMP *C = &R->Comp[K];
      char                 Part[48];

      if (C->Kind == RKG_RTPM_KIND_DISPLAY) {
        (VOID)RtlStringCchPrintfA(Part, ARRAYSIZE(Part), "%s%lu = display %s (F0%s)", (K == 0u) ? "" : ", ", (ULONG)K,
                                  RkgVidRtpmCompText(C->Name), (C->StateCount > 1u) ? "/F1" : "");
      } else {
        (VOID)RtlStringCchPrintfA(Part, ARRAYSIZE(Part), "%s%lu = node %lu %s (F0%s)", (K == 0u) ? "" : ", ",
                                  (ULONG)K, (ULONG)C->Node, RkgVidRtpmCompText(C->Name),
                                  (C->StateCount > 1u) ? "/F1" : "");
      }
      (VOID)RtlStringCchCatA(RtList, ARRAYSIZE(RtList), Part);
    }
    GpuLog('I', "video: rtpm: mode %lu (Parameters\\VideoRtpm), %lu component(s): %s; reported %lu",
           (ULONG)Dev->Vid->RtpmMode, (ULONG)R->Count, RtList, (ULONG)R->Reported);
  }
  // 整个 GPU 的运行时电源一行：开关为 0 时不写（与没有本模块时的启动日志相同）
  if (Dev->GpuRtpm.Mode != RKG_GPU_RTPM_MODE_OFF) {
    GpuLog('I', "gpu rtpm: start: mode %lu (GpuRtpm %lu), component 0 %s, idle %lu ms", (ULONG)Dev->GpuRtpm.Mode,
           (ULONG)Dev->GpuRtpm.RawValue,
           (Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_WDDM) ? "reported with 2 F states" : "reports F0 only",
           (Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_DRIVER) ? (ULONG)RKG_GPU_RTPM_IDLE_MS : 0ul);
  }
  // 显示控制器组件一行：报在第几个组件，或没有报；带显示开关与视频开关的取值和表里的组件数
  if (DispIndex != RKG_RTPM_INDEX_NONE) {
    GpuLog('I', "disp.pwr: display power component reported as component %lu (DisplayRtpm %lu, VideoRtpm %lu, "
           "components %lu)", (ULONG)DispIndex, (ULONG)DispMode, (ULONG)Dev->Vid->RtpmMode,
           (ULONG)R->Count);
  } else {
    GpuLog('I', "disp.pwr: display power component not reported (DisplayRtpm %lu, VideoRtpm %lu, components %lu)",
           (ULONG)DispMode, (ULONG)Dev->Vid->RtpmMode, (ULONG)R->Count);
  }
  return DispIndex;
}

// =====================================================================================================================
// 两个运行时电源 DDI（无条件登记；能力位为假时系统不会调用它们）。判定与计数在这里，执行在三个域（经 Sinks 分派）。
//   不高于 DISPATCH：本文件只判定、计数与写日志，不碰硬件、不取 CtlLock；三个域只在自旋锁下记请求、排工作项，完成回调在
//   放掉全部驱动锁之后调（同步完成的那一支也一样）。见 d3dkmddi 的 nc-d3dkmddi-dxgkddisetpowercomponentfstate.md 与
//   nc-d3dkmddi-dxgkcb_completefstatetransition.md
// =====================================================================================================================

// GUID 的内存布局 → 文本（三段小端）。控制请求的状态行与拒绝行要写 GUID 原文
static VOID
hubGuidText (const uint8_t *B, char *Out, size_t Cap)
{
  (VOID)RtlStringCchPrintfA(Out, Cap, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                            (unsigned)((uint32_t)B[0] | ((uint32_t)B[1] << 8) | ((uint32_t)B[2] << 16) |
                                       ((uint32_t)B[3] << 24)),
                            (unsigned)((uint32_t)B[4] | ((uint32_t)B[5] << 8)),
                            (unsigned)((uint32_t)B[6] | ((uint32_t)B[7] << 8)),
                            B[8], B[9], B[10], B[11], B[12], B[13], B[14], B[15]);
}

// 记一个不支持的控制请求 GUID：同一个 GUID 只在第一次写 W 行，表满之后只计数。返回 TRUE = 第一次见到。
//   不高于 DISPATCH：只在 hub 的叶级自旋锁下比较与拷贝 16 字节，不写日志
static BOOLEAN
hubCtlNote (PGPU_DEVICE Dev, const uint8_t *Guid)
{
  KIRQL   Irql;
  ULONG   I;
  ULONG   N;
  BOOLEAN First = FALSE;

  KeAcquireSpinLock(&Dev->RtpmHub.Lock, &Irql);
  N = (ULONG)Dev->RtpmHub.CtlShownCount;
  if (N > (ULONG)RKG_RTPM_CTL_SHOWN_MAX) {
    N = (ULONG)RKG_RTPM_CTL_SHOWN_MAX;
  }
  for (I = 0ul; I < N; I++) {
    if (RtlCompareMemory(Dev->RtpmHub.CtlShown[I], Guid, 16u) == 16u) {
      break;
    }
  }
  if (I == N && N < (ULONG)RKG_RTPM_CTL_SHOWN_MAX) {
    RtlCopyMemory(Dev->RtpmHub.CtlShown[N], Guid, 16u);
    InterlockedExchange(&Dev->RtpmHub.CtlShownCount, (LONG)(N + 1u));
    First = TRUE;
  }
  KeReleaseSpinLock(&Dev->RtpmHub.Lock, Irql);
  return First;
}

// 系统要某个组件进某个 F 状态：入参越界返回 STATUS_INVALID_PARAMETER（不调完成回调）；组件 0 在 GpuRtpm = 1 时交整个
//   GPU 一侧，其余模式下组件 0 的 F0 收下、不动作；显示组件交显示一侧；视频组件交视频一侧（记目标与"未完成"、排工作项，
//   不能排时同步完成并写一行 W）。三个域各自调完成回调，这里返回 STATUS_SUCCESS
NTSTATUS
RkgDxgkSetPowerComponentFState (IN_CONST_HANDLE DriverContext, UINT ComponentIndex, UINT FState)
{
  PGPU_DEVICE           Dev = (PGPU_DEVICE)DriverContext;
  const RKG_RTPM_SINKS *Sinks;
  const RKG_RTPM_TAB   *R;
  ULONG                 K = (ULONG)ComponentIndex;
  uint32_t              StateCount;
  uint32_t              Plan;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_SETPOWERCOMPONENTFSTATE);
  R = &Dev->RtpmHub.Tab;
  Sinks = Dev->RtpmHub.Sinks;
  // 组件 0 在 GpuRtpm = 1 时报两个 F 状态，请求交整个 GPU 的运行时电源（gpu_rtpm.c）：组件表里它的 StateCount 仍是 1，
  //   因此在 RkgFStateRequestPlan 之前分派，不进视频的工作项。模式 0 与 2 回 PASS，照旧走下面的判定
  if (K == 0ul && R->Reported != 0u) {
    Plan = RkgGpuRtpmRequestPlan(Dev->GpuRtpm.Mode, (uint32_t)FState);
    if (Plan == RKG_GPU_RTPM_REQ_BAD_F) {
      if (InterlockedIncrement(&Dev->GpuRtpm.DdiBadF) == 1) {
        GpuLog('W', "gpu rtpm: SetPowerComponentFState: component 0: F state %u is not below the state count %u "
               "(GpuRtpm mode %u) -> STATUS_INVALID_PARAMETER (the same reason is only written once)", (ULONG)FState,
               RKG_GPU_RTPM_STATE_COUNT, Dev->GpuRtpm.Mode);
      }
      return STATUS_INVALID_PARAMETER;
    }
    if (Plan == RKG_GPU_RTPM_REQ_OK) {
      if (Sinks != NULL) {
        Sinks->GpuFState(Dev, (ULONG)FState);
      }
      return STATUS_SUCCESS;
    }
  }
  StateCount = (K < (ULONG)RKG_RTPM_COMP_MAX) ? R->Comp[K].StateCount : 0u;
  Plan = RkgFStateRequestPlan(R->Reported, K, StateCount, (uint32_t)FState);
  if (Plan == RKG_FSTATE_REQ_BAD_COMP) {
    if (InterlockedIncrement(&Dev->RtpmHub.DdiBadComp) == 1) {
      GpuLog('W', "video: rtpm: SetPowerComponentFState: component %u is not below the reported component count %u "
             "(F state %u) -> STATUS_INVALID_PARAMETER (the same reason is only written once)",
             (ULONG)ComponentIndex, R->Reported, (ULONG)FState);
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (Plan == RKG_FSTATE_REQ_BAD_F) {
    if (InterlockedIncrement(&Dev->RtpmHub.DdiBadF) == 1) {
      GpuLog('W', "video: rtpm: SetPowerComponentFState: component %u: F state %u is not below the state count %u "
             "-> STATUS_INVALID_PARAMETER (the same reason is only written once)",
             (ULONG)ComponentIndex, (ULONG)FState, StateCount);
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (Plan == RKG_FSTATE_REQ_NOACT || Sinks == NULL) {
    return STATUS_SUCCESS;                         // 组件 0 只有 F0：收下、不动作、不调完成回调
  }
  // 显示控制器的组件：组件序与状态号已经按组件表核对过，交显示一侧执行。显示一侧自己记目标状态并调完成回调，
  //   这里不记视频的 SysPending、不排视频的工作项（显示组件的切换不经视频单元的链）。
  if (Dev->RtpmHub.DispComp != (ULONG)RKG_RTPM_INDEX_NONE && K == Dev->RtpmHub.DispComp) {
    Sinks->DispFState(Dev, (ULONG)FState);
    return STATUS_SUCCESS;
  }
  Sinks->VidFState(Dev, K, (ULONG)FState);
  return STATUS_SUCCESS;
}

// PEP 与 dxgkrnl 的控制请求：三个电源管理 GUID 各记一个状态（1 准备启动、2 已启动、3 已停止，整个 GPU 与视频的停止
//   补调、组件 0 的活跃引用与诊断出参读它），返回成功并把 BytesReturned 写 0；STARTED 与 STOPPED 另转给显示一侧。其余
//   GUID 返回 STATUS_NOT_SUPPORTED，写一行 W 带 GUID 原文与两段缓冲长度（同一 GUID 只写第一次）；空指针返回
//   STATUS_INVALID_PARAMETER。不高于 DISPATCH：只在 hub 的自旋锁下比较与拷贝 GUID
NTSTATUS
RkgDxgkPowerRuntimeControlRequest (IN_CONST_HANDLE DriverContext, IN LPCGUID PowerControlCode, IN OPTIONAL PVOID InBuffer,
                                   IN SIZE_T InBufferSize, OUT OPTIONAL PVOID OutBuffer, IN SIZE_T OutBufferSize,
                                   OUT OPTIONAL PSIZE_T BytesReturned)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)DriverContext;
  uint32_t    State;
  CHAR        Text[40];
  LONG        Nth;

  UNREFERENCED_PARAMETER(InBuffer);
  UNREFERENCED_PARAMETER(OutBuffer);
  if (Dev == NULL) {
    return STATUS_NOT_SUPPORTED;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_POWERRUNTIMECONTROLREQUEST);
  InterlockedIncrement(&Dev->RtpmHub.CtlCount);
  if (PowerControlCode == NULL) {
    if (InterlockedIncrement(&Dev->RtpmHub.CtlInvalid) == 1) {
      GpuLog('W', "video: rtpm: PowerRuntimeControlRequest: the power control code is NULL -> STATUS_INVALID_PARAMETER "
             "(the same reason is only written once)");
    }
    return STATUS_INVALID_PARAMETER;
  }
  State = RkgRtpmCtlState((const uint8_t *)PowerControlCode);
  if (State != RKG_RTPM_CTL_NONE) {
    InterlockedExchange(&Dev->RtpmHub.PmState, (LONG)State);
    if (BytesReturned != NULL) {
      *BytesReturned = 0;
    }
    Nth = InterlockedIncrement(&Dev->RtpmHub.CtlKnown);
    if (Nth <= 8) {
      hubGuidText((const uint8_t *)PowerControlCode, Text, sizeof(Text));
      GpuLog('I', "video: rtpm: power management state %u from guid %s (1 prepared, 2 started, 3 stopped)",
             State, Text);
    }
    // 显示控制器组件也听这两个状态：STARTED 之后由点亮路径取活跃引用，STOPPED 之后不再调任何运行时电源回调。
    //   记录与日志已在上面做过，这一步只把状态转给显示一侧（这里只记状态，不动硬件）。
    if ((State == RKG_RTPM_CTL_STARTED || State == RKG_RTPM_CTL_STOPPED) && Dev->RtpmHub.Sinks != NULL) {
      Dev->RtpmHub.Sinks->DispControl(Dev, State);
    }
    return STATUS_SUCCESS;
  }
  InterlockedIncrement(&Dev->RtpmHub.CtlUnknown);
  if (hubCtlNote(Dev, (const uint8_t *)PowerControlCode) != FALSE) {
    hubGuidText((const uint8_t *)PowerControlCode, Text, sizeof(Text));
    GpuLog('W', "video: rtpm: PowerRuntimeControlRequest: guid %s is not supported (input %llu byte(s), output %llu "
           "byte(s)) -> STATUS_NOT_SUPPORTED (the same GUID is only written once)",
           Text, (unsigned long long)InBufferSize, (unsigned long long)OutBufferSize);
  }
  return STATUS_NOT_SUPPORTED;
}

// ---- 整卡复位的静默期 -----------------------------------------------------------------------------------------------

// ResetFromTimeout 已以互锁操作置 Tdr.Active、还没取 HwGate 独占时调用（PASSIVE）：先等组件 0 的切换（GpuTdrWait），再等
//   视频节点的切换（VidTdrWait），两段共用同一个截止时刻 DeadlineUs（GpuNowUs 口径），各按本域的静默事件
//   RtpmHub.Quiet[] 醒、各写自己的 W / E 行。组件 0 一段等满之后视频一段一进去就到了截止时刻，只写 E、不再等，两段
//   合计不超过预算。Tdr.Active 置起之后再开始的切换都会被两个域拒掉（先写"切换中"、后读 Tdr.Active），因此两段先后等
//   不会漏等
_Use_decl_annotations_
VOID
RkgRtpmHubTdrQuiesce (PGPU_DEVICE Dev, ULONG64 DeadlineUs)
{
  const RKG_RTPM_SINKS *Sinks = Dev->RtpmHub.Sinks;

  if (Sinks == NULL) {
    return;
  }
  Sinks->GpuTdrWait(Dev, DeadlineUs);
  Sinks->VidTdrWait(Dev, DeadlineUs);
}
