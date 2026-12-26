// reset.c：12 s ping 看门狗、复位请求、慢复位流程（调度线程）、ENGINE_CTL RESET；失败进 LOST（硬件判死时第 0 段 BROKEN）。
// 原因 1～6 只置 Eng->Faulted 并等 VidSch TDR；7（MANUAL）走本文件的慢复位；8（TDR）由 ddi.c 的两个 TDR DDI 使用。
// 文档：KMD-RCV-ENG、KMD-HW-RST
// SPDX-License-Identifier: MIT
// Copyright 2023 Collabora ltd.
// Copyright (c) 2026 Meari
//
// 来源（GPL-2.0 or MIT，按 MIT 使用；保留版权行）：Linux drivers/gpu/drm/panthor/
//   * panthor_device.c panthor_device_reset_work()（:125）的步骤顺序：sched_pre_reset → fw_pre_reset(on_hang) →
//     mmu_pre_reset → hw_soft_reset → hw_l2_power_on → mmu_post_reset → fw_post_reset → reset.pending = 0 →
//     sched_post_reset(ret != 0)，失败 = 设备不可用；
//   * panthor_device.h panthor_device_schedule_reset()（:383）：reset.pending 0→1 才排；
//   * panthor_fw.c panthor_fw_ping_work()（:1459）：复位待处理时不 ping；ping 100 ms 无 ack → 排复位，否则 PING_INTERVAL_MS 后再来。
// 第 0 段的硬件步骤在 fw.c / iface.c 的助手里（reset.h），这里只编排。
//
// 线程与锁：
//  - RkgWatchdogDpc（DISPATCH）只唤醒；RkgWatchdogRun / RkgResetRun 在调度线程（PASSIVE，不持 SchedLock）。
//  - RkgResetRun 持 CtlLock（L1，带超时循环、每轮查 StopEvent——引擎停止持 CtlLock 等调度线程退出）+ HwGate 独占（L2）。
//    状态切换 READY → RESETTING → READY/LOST 都在 CtlLock 与 HwGate 独占之内（整卡 TDR 与硬件调度的引擎复位不取
//    CtlLock，与它们的互斥靠 HwGate）。各入口的门槛（RkgEscEngineEnter、RkgEngineQueryInfo）在 RESETTING 时直接拒绝。
//  - 复位的硬件步骤 ②～⑦ 只有 RkgResetSteps 一份，慢复位与整卡 TDR 的 ResetFromTimeout（ddi.c）共用。
//  - RkgResetRequest 可在 DISPATCH 及以下任何地方调（DPC、持任何锁）：只做原子操作 + RkgEngineWake。
//  - RkgResetManual 由 ENGINE_CTL 在不持 CtlLock 时调，轮询等结果。
#include "reset.h"
#include "core_hooks.h"       // RKG_CORE_HOOKS：整卡复位的视频慢复位（VidSlowReset，vid_reset.c 的 RkgVidSlowReset）
#include "etw.h"                                       // 复位请求事件（RkgEtwResetRequest）

#define RKG_RESET_CTL_POLL_MS    20u        // RkgResetRun 拿 CtlLock 的每轮超时
#define RKG_RESET_MANUAL_POLL_MS 10u        // RkgResetManual 查结果的间隔

static PCSTR
RkgResetReasonName (ULONG Reason)
{
  static const PCSTR Names[] = { "none", "ping timeout", "CSG ack timeout", "flush timeout", "AS timeout",
                                 "CS unrecoverable", "MCU fault", "manual", "TDR" };
  return (Reason < RTL_NUMBER_OF(Names)) ? Names[Reason] : "?";
}

// ---- 看门狗（panthor_fw_ping_work） -------------------------------------------------------------------------------------

VOID
RkgWatchdogDpc (PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2)
{
  UNREFERENCED_PARAMETER(Dpc);
  UNREFERENCED_PARAMETER(Arg1);
  UNREFERENCED_PARAMETER(Arg2);
  RkgEngineWake((PRKG_ENGINE)Context, RKG_WAKE_WATCHDOG);
}

// 一次性定时器：固定 12 s（WatchdogMs 没有注册表读取路径，恒为 RKG_WATCHDOG_MS）后 DPC 唤醒调度线程
// （mod_delayed_work(ping_work, PING_INTERVAL_MS)）。由 START、每次 ping 成功、复位⑧重新布置；重复布置只是改到期时间。
_Use_decl_annotations_
VOID
RkgWatchdogStart (PRKG_ENGINE Eng)
{
  LARGE_INTEGER Due;
  ULONG         Ms = Eng->WatchdogMs ? Eng->WatchdogMs : RKG_WATCHDOG_MS;

  Due.QuadPart = -10000LL * Ms;
  (VOID)KeSetTimer(&Eng->Watchdog, Due, &Eng->WatchdogDpc);
}

// cancel_delayed_work：已排队的 DPC 仍可能运行一次，它只唤醒；RkgWatchdogRun 看状态决定做不做
_Use_decl_annotations_
VOID
RkgWatchdogStop (PRKG_ENGINE Eng)
{
  (VOID)KeCancelTimer(&Eng->Watchdog);
}

// 调度线程收到 RKG_WAKE_WATCHDOG 时调（不持 SchedLock）
_Use_decl_annotations_
VOID
RkgWatchdogRun (PRKG_ENGINE Eng)
{
  PGPU_DEVICE Dev = Eng->Dev;
  NTSTATUS    St = STATUS_SUCCESS;
  BOOLEAN     Pinged = FALSE;

  // panthor_device_reset_is_pending → return（复位⑧会重新布置）；引擎不在 READY 也不 ping。
  // 已 Faulted 的引擎不 ping 也不重新布置：固件判死后 ping 只会在每 12 s 超时一次，日志被 'E' 行占满。
  // TDR 的 Restart ⑧ 与引擎停止会清 Faulted 并重新布置看门狗
  if (Eng->State != RKGPU_ENGINE_READY || Eng->ResetPending != 0 || Eng->Faulted != 0) {
    return;
  }
  RkgHwGateShared(Eng);                              // 与复位、引擎停止互斥（它们持独占）
  if (Eng->State == RKGPU_ENGINE_READY && Dev->HwOn && Dev->HwState == RK3588GPU_HW_FW_RUNNING) {
    St = GpuIfacePing(Dev, GPU_TIMEOUT_PING_MS);
    Pinged = TRUE;
  }
  RkgHwGateRelease(Eng);
  if (!Pinged) {
    return;
  }
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "watchdog: FW ping timeout (0x%08x), scheduling a reset", St);
    RkgResetRequest(Eng, RKGPU_RESET_PING_TIMEOUT);
  } else if (Eng->State == RKGPU_ENGINE_READY) {
    RkgWatchdogStart(Eng);                           // 引擎停止已取消过定时器时不再布置（剩下的竞态只多一次空唤醒）
  }
}

// ---- 复位请求（panthor_device_schedule_reset） ---------------------------------------------------------------------------

// ≤ DISPATCH、可持任何锁（只做原子写 + 日志）。按原因分两半：
//  - 原因 1..6（ping / CSG ack / flush / AS 超时、CS 不可恢复、MCU 页错误）：WDDM 下不自己复位——置 Eng->Faulted、记
//    FaultReason，调度线程从此不推作业 / 不报 DMA_COMPLETED / 不读写寄存器、不绑槽（submit.c 主循环的 Faulted 门），
//    VidSch 看不到进展 → TdrDelay 后 TDR 接手（QueryEngineStatus 恒返回 Responsive=0；ResetFromTimeout ②③ 用 FaultReason
//    当原因）。已 Faulted 时是空操作，FaultReason 保持判死那一次的原因（调度线程的门挡掉了它自己的后续超时，分页线程的
//    AS 命令超时与清缓存超时仍会到达）。唯一的例外是 AS0 页错误：页错误处理仍关掉 MMU 中断屏蔽的 AS0 位，否则固件
//    继续访问出错的地址会反复进中断。
//  - 原因 7 MANUAL：仍排 RkgResetRun 慢复位（诊断 / 验收用；引擎 faulted 后的 operator 逃生口，复位 ⑧ 会清 Faulted）。
// ResetPending 0→1 才排（排着或正在做时再请求是空操作）；引擎 OFF / LOST 时没有可复位的，忽略。
_Use_decl_annotations_
VOID
RkgResetRequest (PRKG_ENGINE Eng, ULONG Reason)
{
  LONG S = Eng->State;

  if (S != RKGPU_ENGINE_READY && S != RKGPU_ENGINE_RESETTING) {
    return;
  }
  if (Reason >= RKGPU_RESET_PING_TIMEOUT && Reason <= RKGPU_RESET_MCU_FAULT) {
    // FaultReason 记把引擎判死的那一次的原因，已判死之后再来的请求不写它。分页线程的 AS 命令超时、清缓存超时不经
    // 调度线程的 Faulted 门，会在判死之后到达；TDR ②③ 与硬件调度的引擎复位按 FaultReason 分流，后到的原因写进来
    // 会让它们走错分支（例如判死原因是固件 ping 超时、后到的是 AS 超时：②③ 会向无响应的固件发 TERMINATE 并等满
    // ack 时限）。
    if (InterlockedCompareExchange(&Eng->Faulted, 0, 0) != 0) {
      return;
    }
    Eng->FaultReason = Reason;                         // 先写原因再置位：读侧（TDR ②③）看到 Faulted 时原因已就绪
    if (InterlockedCompareExchange(&Eng->Faulted, 1, 0) == 0) {
      Eng->FaultReason = Reason;                       // 两个请求同时到达时以置位的这一次为准：盖掉对方在置位之前写的原因
      GpuLog('E', "reset: %s: engine faulted, completions stopped, waiting for the VidSch TDR", RkgResetReasonName(Reason));
      /* 只在 0→1 的跳变上写事件（与上面的日志同一个条件），节点恒 0——单节点。 */
      RkgEtwResetRequest(Reason, 0, (UINT)InterlockedCompareExchange(&Eng->Dev->LastCompletedFenceId, 0, 0));
      // CPU 事件：引擎判死也算一次复位事件（目标 = 全部设备）；只在 Faulted 0→1 时置位，已判死后又来的请求不重复排。
      RkgCpuEvPost(Eng->Dev, NULL, RKG_CPUEV_KIND_RESET, 0);
    }
    return;
  }
  if (InterlockedCompareExchange(&Eng->ResetPending, 1, 0) == 0) {
    Eng->ResetReason = Reason;
    GpuLog('W', "reset: requested (%s)", RkgResetReasonName(Reason));
    RkgEtwResetRequest(Reason, 0, (UINT)InterlockedCompareExchange(&Eng->Dev->LastCompletedFenceId, 0, 0));
    RkgEngineWake(Eng, RKG_WAKE_RESET);
  }
}

// ---- 复位流程（panthor_device_reset_work） ----------------------------------------------------------------------------------

// 拿 CtlLock：带超时循环，每轮先看 StopEvent（引擎停止持 CtlLock 等调度线程退出，死等会互锁）。拿到 → TRUE。
static BOOLEAN
RkgResetLockCtl (PRKG_ENGINE Eng)
{
  LARGE_INTEGER Timeout;                             // 相对 100 ns（KeWaitForSingleObject 的超时）

  Timeout.QuadPart = -10000LL * RKG_RESET_CTL_POLL_MS;
  for (;;) {
    if (KeReadStateEvent(&Eng->StopEvent) != 0) {
      return FALSE;
    }
    // RkgLockAcquireTimeout 返回 BOOLEAN；超时后继续下一轮，唯一退出条件 = StopEvent 置位
    if (RkgLockAcquireTimeout(&Eng->Dev->CtlLock, &Timeout)) {
      return TRUE;
    }
  }
}

// TDR 软复位失败注入开关（Dev->TdrSoftResetFail，device.c 的 GpuReadTdrSoftResetFailSwitch 在 StartDevice 读一次）。
// 只在测试开关打开（Parameters\TdrSoftResetFail 为 1 或 2）时返 TRUE；RkgResetSteps 的 HardRetry 用它把软复位判为超时，
// 从而走已有的 CRU 硬复位与电源域一段。停设备路径的复现注入也可以调用它，判定只有这一处。开关为 2 时另加 CSG 挂起确认
// 永远不来（group.c 的 RkgSuspAckDropArmed），挂起到上限后升级成终止，再进这里；值 1 只有这一条。
// 缺省不变：开关为 0 时软复位超时不自动硬复位（那条路径不经过 HardRetry）。
_Use_decl_annotations_
BOOLEAN
RkgTdrSoftResetFailArmed (PGPU_DEVICE Dev)
{
  return (Dev != NULL && Dev->TdrSoftResetFail != 0) ? TRUE : FALSE;
}

// 复位的硬件步骤 ②～⑦（panthor_device_reset_work 的同一顺序 [参考: ref/linux/panthor/panthor_device.c:125-147]）：
// ②③ panthor_sched_pre_reset：在槽组 TERMINATE（只有 ping 超时与 MCU 页错误才全都不发；CSG 应答超时只跳过记了账的槽）、
//     标记 TIMEDOUT/INNOCENT、未完成与待发作业
//     带错完成；
// ④ panthor_fw_pre_reset(on_hang) + panthor_mmu_pre_reset + panthor_hw_soft_reset + panthor_hw_l2_power_on。HardRetry 时
//     软复位失败先从常开域脉冲一次 CRU SRST_GPU 硬复位（GpuCruHardReset）再重试一次，随后以总线空闲握手为闸门把电源域
//     断一次再上电（GpuHardResetPowerCycle），*HardReset 置 1；
// ⑤ panthor_mmu_post_reset：所有用户 AS 视为释放（只改账，硬件已复位）；
// ⑥ panthor_fw_post_reset（慢复位）：AS0 → 全部段重拷 → MCU 启动 → 全局初始化 + CFG ack；重读 CSG/CS 接口；
// ⑦ panthor_sched_post_reset：原在槽组的槽清空（DEAD）；失败时所有组 TERMINATED。
// 调用者持 HwGate 独占，引擎已是 RESETTING，JOB/MMU 中断已屏蔽；Failed 为 TRUE 表示调用者判定硬件不可用（只做 ②③⑤⑦）。
// *Stage 每做完一步写一次步骤号（2..7）；*FailedOut 在失败一确定时就写 TRUE，之后的步骤与别处的判定（vmgate.h 的
// RkgVmHwDecide、RkgVmReleaseAllAs 是否放延迟链）读到的就是当时的结果，不必等本函数返回。三个出参都可以给 NULL。
// 返回 TRUE = 复位失败（引擎应进 LOST）。
_Use_decl_annotations_
BOOLEAN
RkgResetSteps (PRKG_ENGINE Eng, ULONG Reason, BOOLEAN Failed, BOOLEAN HardRetry, PULONG Stage, PULONG HardReset,
               PBOOLEAN FailedOut)
{
  PGPU_DEVICE Dev = Eng->Dev;
  NTSTATUS    St = STATUS_SUCCESS;
  ULONG       Dummy;
  BOOLEAN     DummyFailed;

  if (Stage == NULL) {
    Stage = &Dummy;
  }
  if (HardReset == NULL) {
    HardReset = &Dummy;
  }
  if (FailedOut == NULL) {
    FailedOut = &DummyFailed;
  }
  *FailedOut = Failed;
  *Stage = 2;
  *HardReset = 0;                                    // 没走 CRU 硬复位也写 0：_Out_opt_ 出参在每条返回路径上都有定义
  // CPU 事件：引擎复位（目标 = 全部设备）。这里是对全部复位路径唯一的硬件步骤入口（MANUAL 经 RkgResetRun、整卡 TDR 的
  // ResetFromTimeout、硬件调度的引擎复位都调它），一次复位只置位一次；判死那一半已在 RkgResetRequest 里置过。
  RkgCpuEvPost(Eng->Dev, NULL, RKG_CPUEV_KIND_RESET, 0);
  RkgSchedPreReset(Eng, Reason);
  *Stage = 3;
  if (!Failed) {
    St = GpuFwResetHalt(Dev);                        // 软复位超时 → 第 0 段 BROKEN
    if (HardRetry && NT_SUCCESS(St) && Eng->Tdr.Active != 0 && RkgTdrSoftResetFailArmed(Dev)) {
      // 测试注入：只对整卡 TDR 生效（ResetFromTimeout 在调本函数之前置 Tdr.Active）。硬件调度的 ResetHwEngine 也传
      // HardRetry = TRUE，但它不置 Tdr.Active，所以注入不给它额外加硬复位与电源域一段。硬件已经按真实序列停下
      // （GpuFwResetHalt 内部没有进 BROKEN，HwOn 仍为 TRUE），只把结论判为超时，下面走已有的 HardRetry 分支。
      // 开关缺省 0，正式包里不生效。
      GpuLog('W', "reset: fault injection TdrSoftResetFail 1 (Parameters\\TdrSoftResetFail): the soft reset completed, reported "
             "as timed out on purpose so the TDR takes the CRU hard reset and the power-domain path");
      St = STATUS_IO_TIMEOUT;
    }
    if (!NT_SUCCESS(St) && HardRetry) {
      GpuLog('E', "reset: MCU halt + soft reset failed 0x%08x (HwState %s): pulsing a CRU SRST_GPU hard reset and retrying "
             "once", St, GpuStateName(Dev->HwState));
      *HardReset = 1;
      St = NT_SUCCESS(GpuCruHardReset(Dev)) ? GpuFwResetHalt(Dev) : STATUS_DEVICE_NOT_READY;
      // 复位线只复位 GPU 核：核停下之后再以总线空闲握手为闸门把电源域断一次再上电（hw.c GpuHardResetPowerCycle）。
      // 闸门不过或循环失败就不启动固件（⑥ 跳过），免得 MCU 的第一笔取指把刚复位好的 GPU 再卡死；非驱动侧电源路径
      // 没有这一段，照旧往下启动。
      if (NT_SUCCESS(St)) {
        St = GpuHardResetPowerCycle(Dev, "reset");
        if (St == STATUS_NOT_SUPPORTED) {
          St = STATUS_SUCCESS;
        } else if (!NT_SUCCESS(St)) {
          GpuEnterBroken(Dev, "engine reset: the power-domain cycle after the CRU hard reset did not complete (see the "
                         "line above); the firmware is not started");
        }
      }
    }
    if (!NT_SUCCESS(St)) {
      Failed = TRUE;
      *FailedOut = TRUE;
      GpuLog('E', "reset: MCU halt + soft reset failed 0x%08x (HwState %s): the engine goes LOST", St,
             GpuStateName(Dev->HwState));
    }
  }
  *Stage = 4;
  RkgVmReleaseAllAs(Eng, FALSE);
  *Stage = 5;
  if (!Failed) {
    St = GpuFwReloadAndStart(Dev, GPU_TIMEOUT_MCU_BOOT_MS);
    if (NT_SUCCESS(St)) {
      St = RkgEngineMapIfaces(Eng);
    }
    if (!NT_SUCCESS(St)) {
      Failed = TRUE;
      *FailedOut = TRUE;
      GpuLog('E', "reset: firmware reload failed 0x%08x (HwState %s): the engine goes LOST", St, GpuStateName(Dev->HwState));
    }
  }
  *Stage = 6;
  RkgSchedPostReset(Eng, Failed);
  *Stage = 7;
  return Failed;
}

// 调度线程收到 RKG_WAKE_RESET 时调（不持 SchedLock）。慢复位（panthor 的复位工作项永远走慢复位）；所有在槽组失效。
_Use_decl_annotations_
VOID
RkgResetRun (PRKG_ENGINE Eng)
{
  PGPU_DEVICE Dev = Eng->Dev;
  ULONG       Reason;
  ULONG64     T0;
  LONG        TdrActive;
  BOOLEAN     Failed = FALSE;

  if (Eng->ResetPending == 0) {
    return;
  }
  // 整卡复位（TDR）开始之后到 RestartFromTimeout 之前排着或到达的请求：硬件步骤与引擎终态都由整卡复位做，这里在取
  // CtlLock 之前就放弃，并把 ResetPending 清回 0——不清的话此后手动复位的 0→1 不再成立，看门狗也因它非 0 不再 ping。
  // 不在 CtlLock 上等的原因：清理期调度线程要继续执行无组队列的提交，而这把锁的持有方可能是最多占 2 s 的诊断 Escape，
  // 等它会拖住系统送来的分页记录。Tdr.Active 可能在这一步判过之后才置位，取到 HwGate 独占之后的那一次判定保留。
  // 读法与 ddi.c 的 TDR DDI 相同（Interlocked 读，任意 IRQL 可读）。
  TdrActive = InterlockedCompareExchange(&Eng->Tdr.Active, 0, 0);
  if (TdrActive != 0) {
    GpuLog('W', "reset: manual reset dropped before taking CtlLock: an adapter reset (TDR) is in progress (field Tdr.Active %ld, "
           "ResetPending 1 -> 0); the adapter reset decides the engine state", TdrActive);
    InterlockedExchange(&Eng->ResetPending, 0);
    return;
  }
  // 落盘时机（A7.5）：写穿的目的（开发板卡死时文件里有最后一段日志）保留，但不放在 CtlLock 之内——一次写穿要等
  // mFileMutex 再 ZwWriteFile 加刷盘，在开发板上没有上界（实测一行约 5 ms，A7.5 那次调度线程停的 3.3 s 就停在落盘这一步），
  // 持着 CtlLock 做它会把等这把锁的调度线程与 ENGINE_CTL 一起拖住。所以：取锁之前写穿一次（这一段之前的行都进文件），
  // 锁内只叫醒落盘线程，放锁之后、复位结果已定时再写穿一次。
  GpuLogPersist();
  if (!RkgResetLockCtl(Eng)) {
    GpuLog('W', "reset: engine is stopping, reset dropped");
    return;                                          // ResetPending 留着：引擎停了，下次 START 清零
  }
  if (Eng->State != RKGPU_ENGINE_READY) {
    // 等 CtlLock 期间引擎被停（OFF）或已 LOST：不再复位
    GpuLog('W', "reset: engine %ld, reset dropped", Eng->State);
    InterlockedExchange(&Eng->ResetPending, 0);
    RkgLockRelease(&Dev->CtlLock);
    return;
  }
  Reason = Eng->ResetReason;
  T0 = GpuNowUs();
  GpuLog('W', "reset: begin (%s), HwState %s, %ld CSG slots used", RkgResetReasonName(Reason), GpuStateName(Dev->HwState),
         Eng->CsgSlotsUsed);
  // 锁内只叫醒落盘线程：写穿没有上界，不在持 CtlLock 时做（见上）。落盘线程不在（驱动加载后前 10 s、建线程失败、
  // GpuLogClose 之后）时返回 FALSE、这一段不会被叫醒，由放锁之后那一次同步 GpuLogPersist() 补上。
  (VOID)GpuLogPersistAsync();

  // ① 独占 HwGate（等在途的寄存器访问者离开）；RESETTING；停看门狗；JOB/MMU 屏蔽 0。
  // State 的判定与切换都在 HwGate 独占之内。整卡 TDR 的 ResetFromTimeout 与硬件调度的引擎复位只取 HwGate、不取
  // CtlLock，取到独占时按 State 判断引擎是不是 READY：在独占之外先写 RESETTING，先取到独占的整卡复位会把"还没有
  // 开始的慢复位"读成"引擎不在 READY"而跳过硬件步骤，随后本函数把引擎置回 READY，落在系统的清理期之内。
  // 整卡复位已经开始（Tdr.Active 非 0，它在取独占之前置位）或引擎已不是 READY 时放弃这一次：硬件步骤由整卡复位
  // 做，引擎的终态由它定；RkgResetManual 等的 ResetCount 也由它的第二阶段加一。放弃时不动看门狗：看门狗的 DPC 只
  // 唤醒本线程，停它不必赶在取独占之前。
  RkgHwGateExclusive(Eng);
  if (Eng->Tdr.Active != 0 ||
      InterlockedCompareExchange(&Eng->State, RKGPU_ENGINE_RESETTING, RKGPU_ENGINE_READY) != RKGPU_ENGINE_READY) {
    GpuLog('W', "reset: dropped after taking HwGate: engine %ld, field Tdr.Active %ld (an adapter reset has started or the "
           "engine is no longer READY; that reset decides the engine state)", Eng->State, Eng->Tdr.Active);
    InterlockedExchange(&Eng->ResetPending, 0);
    RkgHwGateRelease(Eng);
    RkgLockRelease(&Dev->CtlLock);
    return;
  }
  RkgWatchdogStop(Eng);
  if (Dev->HwOn && Dev->HwState == RK3588GPU_HW_FW_RUNNING) {
    GpuSetMask(Dev, RK3588GPU_IRQ_JOB, 0);
    GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0);
  } else {
    Failed = TRUE;                                   // 不该发生（引擎运行时第 0 段操作被拦着）；不访问硬件，直接 LOST
  }

  // ②～⑦（与整卡 TDR 的 ResetFromTimeout 共用一份）
  Failed = RkgResetSteps(Eng, Reason, Failed, FALSE, NULL, NULL, NULL);
  InterlockedExchange(&Eng->ResetPending, 0);        // atomic_set(&ptdev->reset.pending, 0)：之后的请求重新排

  // ⑧ 屏蔽恢复（同 START：GPU 0x20103、MMU 只开 AS0、JOB 全开）、计数、看门狗、READY；失败 → LOST
  if (!Failed) {
    GpuSetMasks(Dev, GPU_INTERRUPTS_MASK, 0x1u, JOB_INT_ALL);
    InterlockedIncrement64(&Eng->ResetCount);
  } else if (Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN) {
    GpuSetMask(Dev, RK3588GPU_IRQ_JOB, 0);           // LOST：引擎不再处理固件事件；STOP 时还原第 0 段的屏蔽
    GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0);
  }
  Eng->LastResetReason = Reason;
  // 复位（不论成败）取代 fault 状态——成功 = 引擎全新；失败 = LOST（调度线程按 State 跳过加锁段）。
  // 引擎 faulted 后的 MANUAL 复位是操作员的逃生口（诊断注入用不上时）
  if (InterlockedExchange(&Eng->Faulted, 0) != 0) {
    GpuLog('I', "reset: engine fault flag cleared by the reset (%s)", RkgResetReasonName(Reason));
  }
  // 终态在放 HwGate 之前写：之后取到独占的整卡复位与引擎复位读到的是终态，不是中途的 RESETTING
  InterlockedExchange(&Eng->State, Failed ? RKGPU_ENGINE_LOST : RKGPU_ENGINE_READY);
  RkgHwGateRelease(Eng);
  if (!Failed) {
    RkgWatchdogStart(Eng);
  }
  if (Failed) {
    GpuLog('E', "reset: FAILED after %llu us: engine LOST, HwState %s; close all render programs, then "
           "gpudiag engine stop and bring the GPU up again", GpuNowUs() - T0, GpuStateName(Dev->HwState));
  } else {
    GpuLog('W', "reset: done in %llu us (%s), engine READY, reset_count %lld", GpuNowUs() - T0, RkgResetReasonName(Reason),
           Eng->ResetCount);
  }
  // 同"reset: begin"：锁内的结论先交给落盘线程；它不在时（加载后前 10 s、建线程失败、GpuLogClose 之后）返回 FALSE，
  // 这几行由放锁之后那一次同步 GpuLogPersist() 补上。
  (VOID)GpuLogPersistAsync();
  // VID-ENG-RST：⑧ 之后清视频队列并复位视频单元。视频队列里的作业此刻已经没有可能完成（整个 GPU 被复位、所有在槽组
  //   失效），不清的话下一次提交会往一个停在中间状态的单元写寄存器；视频没有作业时只停计时器。调用者持 CtlLock，因此
  //   那一条入口不取它（经 RKG_CORE_HOOKS.VidSlowReset，vid_reset.c 的 RkgVidSlowReset）。
  Dev->CoreHooks->VidSlowReset(Dev);
  RkgLockRelease(&Dev->CtlLock);
  // 放锁之后的写穿：复位结果已定，卡死时文件末尾就是这一段的结论；此时不再持 CtlLock，写文件挡不住调度线程。
  GpuLogPersist();
}

// ---- ENGINE_CTL RESET -----------------------------------------------------------------------------------------------------

// 排一次手动复位并等它做完（不持 CtlLock：复位线程要拿它）。成功 → SUCCESS（引擎 READY、ResetCount 变了）；
// 复位失败 → EIO（引擎 LOST）；等待中引擎被停 → ENODEV；TimeoutMs 内没做完 → ETIME（复位仍会做完，engine_state 报 RESETTING）。
// 已有复位排着或正在做时并进那一次。
_Use_decl_annotations_
NTSTATUS
RkgResetManual (PRKG_ENGINE Eng, ULONG TimeoutMs)
{
  LONG64  Before = Eng->ResetCount;
  ULONG64 Deadline = GpuNowUs() + (ULONG64)TimeoutMs * 1000;
  LONG    S;

  if (Eng->State != RKGPU_ENGINE_READY) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  RkgResetRequest(Eng, RKGPU_RESET_MANUAL);
  for (;;) {
    S = Eng->State;
    if (S == RKGPU_ENGINE_READY && Eng->ResetCount != Before) {
      return STATUS_SUCCESS;
    }
    if (S == RKGPU_ENGINE_LOST) {
      return STATUS_DEVICE_HARDWARE_ERROR;
    }
    if (S == RKGPU_ENGINE_OFF) {
      return STATUS_INVALID_DEVICE_STATE;
    }
    if (GpuNowUs() >= Deadline) {
      GpuLog('W', "reset: manual reset not finished within %u ms (engine %ld, pending %ld)", TimeoutMs, S, Eng->ResetPending);
      return STATUS_TIMEOUT;
    }
    GpuSleepMs(RKG_RESET_MANUAL_POLL_MS);
  }
}
