// dispout_pwr.c：显示控制器电源组件的执行层——活跃引用的取与放、STARTED/STOPPED 的配对、F 状态入口、停设备的配对与计数。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：DSP-TOP-PWR
//
// 组件本身的取值、合表与电源域的写入值都由纯函数给出（video_rtpm_calc.h 的 RkgRtpmCompBuildAll、dispout_calc.c 的
// RkgDispPwrAllOff、RkgDispCalcPwrPdOffPlan 与 RkgDispCalcPwrPdOnWrites）；本文件只做锁、回调与寄存器的读写：
//   * 每一条会写 VOP2 寄存器的点亮路径在第一笔之前调 RkgDispPwrEnsure 取一次活跃引用；关停完成、拔线处置完成、提交收尾
//     调 RkgDispPwrRelease，只有两个口与目标 2 都不需要硬件时才真的放掉。
//   * 每次 DxgkCbSetPowerComponentActive 配一次 DxgkCbSetPowerComponentIdle，PwrHeld 记着这一次引用有没有放掉。
//     组件登记时的初始引用数说明页没有写，所以收到 STARTED 时先取一次、全部输出都关时立刻放掉：先取后放的配对在两种
//     初始状态下都成立。
//   * STOPPED 之后不再调任何运行时电源回调：Control(STOPPED) 当场配对，此后的 Ensure 与 Release 直接返回。
//   * STARTED 之前不调任何运行时电源回调（平台页的规则），Ensure 在 STARTED 之前直接返回；此时系统没有登记组件，也不会
//     下发 F1。
//
// 锁与 IRQL：
//   * PwrLock 是 KMUTEX（PASSIVE）。PwrHeld 的改与 Active / Idle 的调用都在它里面，Ensure、Release 与 Control 的 PASSIVE
//     支拿到它的次序就是取、放引用的次序。持它时不拿 Disp->Lock，也不等事件，只会再取叶级自旋锁 PwrWorkLock（Ensure
//     取样 PwrAdapterDown、置清 PwrUpInActive）；Disp->Lock 的取样在它之前做。
//   * Ensure 取到引用之后在锁外等"在 F0"事件（最长 2 s），要睡，所以调用点都在 Disp->Lock 之外。
//   * Control 的 IRQL 可以不高于 DISPATCH（docs/video/platform/runtime-power/platform.md）。PASSIVE 上的 STARTED 在
//     PwrLock 里取一次引用、全部输出都关时立刻配对；PASSIVE 上的 STOPPED 在 PwrLock 里配对之后再置 PwrStopped。高于
//     PASSIVE 时拿不了 KMUTEX，Active 也只允许在 PASSIVE 调：STARTED 只记状态、引用留给下一次 Ensure；STOPPED 只置
//     PwrStopped 并写一行 W，不配对、不调回调。这两支各写一行说明原因。
//   * PwrWorkLock 是叶级自旋锁（任意 IRQL）。F 状态请求的"排队还是再排"、工作项收尾的清"已排队"与停设备时的等与取
//     指针都在它里面；完成回调在锁外调。它不套 PwrLock 与 Disp->Lock，后两者也不在持它时取。
#include "wddmif.h"          // RKG_RTPM_CTL_STARTED / _STOPPED：电源管理的三个控制状态
#include "dispout.h"

// 等"显示组件在 F0"的上限。取 2 s：一次完整的唤醒（第一个口换模式六步加第二个口点亮）在开发板上的上限约 1.2 s，
// 留一次余量。超时后点亮继续，由窗口绑定的电源域核对拒绝真正写进关着的域。
#define RKG_DISP_PWR_F0_WAIT_MS 2000u

// 停设备时等 F 状态工作项退出的上限（每轮 1 ms）。一次切换的轮询最多五位 × 1 ms 加 5 µs，留足余量。
#define RKG_DISP_PWR_WAIT_ROUNDS 200u

// 停设备与适配器 D3 等回 D0 推迟的点亮退出时写一行 W 的时刻（之后继续等）；也是适配器 D3 对停在 Active 里的例程的放行
// 上限（RkgDispPwrAdapterDown）。取等 F0 的上限 2 s 加一次完整唤醒约 1.2 s 的余量。
#define RKG_DISP_PWR_UP_WAIT_MS 4000u

static PIO_WORKITEM RkgDispPwrWorkEnsure(_Inout_ PRKG_DISP Disp);
static VOID RkgDispPwrLightUpOn(_In_opt_ PRKG_DISP Disp, _In_ PCSTR Why);

// 本口"本驱动点亮着"的判据，与热插拔线程的 RkgDispHpdPortLit 同一口径。第一个口归固件（FirstPortModeset = 0）时按接管
// 快照的像素时钟判：它的 VP 记录不属本层（VpEntry 的 Stage 为 0），用 RkgDispVpLit 会把固件正在扫的第一个口当成没点亮。
static ULONG
RkgDispPwrPortLit (PRKG_DISP Disp, ULONG Port)
{
  if (Port == RKG_DISP_PORT1) {
    return Disp->Port1.Port1AppliedValid;
  }
  if (Disp->FirstPortModeset != 0u) {
    return Disp->Port0.Port0AppliedValid;
  }
  return (Disp->Port0.Port0SnapClockKhz != 0u) ? 1u : 0u;
}

// 从 Disp 的现有状态取 RkgDispPwrAllOff 的入参：两个口的连接态、点亮记录与 PortPowerOff，目标 2 的已应用模式，
// 以及"复位中"标志。借一次 Disp->Lock：这几个字段由提交、点亮与复位在锁里改。调用方不得持 Disp->Lock。
static VOID
RkgDispPwrOffIn (PRKG_DISP Disp, RKG_DISP_PD_OFF_IN *In)
{
  ULONG K;

  RtlZeroMemory(In, sizeof(*In));
  RkgLockAcquire(&Disp->Lock);
  for (K = 0u; K < RKG_DISP_PORT_COUNT; K++) {
    In->Port[K].Connected = (Disp->Tgt[K].Connected != 0u) ? 1u : 0u;
    In->Port[K].Lit = RkgDispPwrPortLit(Disp, K);
    In->Port[K].Off = (Disp->Mon.PortPowerOff[K] != 0u) ? 1u : 0u;
  }
  In->Tgt2Lit = (Disp->DpTgt.DpAppliedValid != FALSE) ? 1u : 0u;
  In->ResetHold = (InterlockedCompareExchange(&Disp->Reset.ResetHold, 0, 0) != 0) ? 1u : 0u;
  RkgLockRelease(&Disp->Lock);
}

// 一个口的状态（idle 行的字段）：关停、接着显示器且在点亮、接着但没点亮、没接显示器。
static PCSTR
RkgDispPwrPortText (const RKG_DISP_PD_PORT *Port)
{
  if (Port->Off != 0u) {
    return "off";
  }
  if (Port->Connected == 0u) {
    return "no monitor";
  }
  return (Port->Lit != 0u) ? "lit" : "connected, not lit";
}

// 调一次 Idle 并计数。调用方在 PwrLock 里调它，参数先核对过。
static VOID
RkgDispPwrCallIdle (PGPU_DEVICE Dev, PRKG_DISP Disp, PCSTR Why, PCSTR State)
{
  if (Dev->Iface.DxgkCbSetPowerComponentIdle != NULL && Dev->DxgkDeviceHandle != NULL) {
    Dev->Iface.DxgkCbSetPowerComponentIdle(Dev->DxgkDeviceHandle, (UINT)Disp->Pwr.PwrComp);
    InterlockedIncrement(&Disp->Pwr.PwrIdleCount);
    GpuLog('I', "disp.pwr: display controller idle (%s; %s, component 0x%lx): the active reference is released", State, Why,
           Disp->Pwr.PwrComp);
  } else {
    // 系统没有给这个回调（不应发生）：引用只记在软件里，写一行说明，免得下次配对找不到出口
    GpuLog('E', "disp.pwr: display controller idle (%s; %s): the DxgkCbSetPowerComponentIdle callback is %s (device handle "
           "%p), component 0x%lx: the reference is cleared in software only", State, Why,
           (Dev->Iface.DxgkCbSetPowerComponentIdle != NULL) ? "present" : "not present", Dev->DxgkDeviceHandle,
           Disp->Pwr.PwrComp);
  }
}

// 调一次 Active 并计数。由调用方在 PwrLock 里调用，参数先核对过；PASSIVE（Active 的 IRQL 上限是 PASSIVE）。
static VOID
RkgDispPwrCallActive (PGPU_DEVICE Dev, PRKG_DISP Disp, PCSTR Why)
{
  if (Dev->Iface.DxgkCbSetPowerComponentActive != NULL && Dev->DxgkDeviceHandle != NULL) {
    Dev->Iface.DxgkCbSetPowerComponentActive(Dev->DxgkDeviceHandle, (UINT)Disp->Pwr.PwrComp);
    InterlockedIncrement(&Disp->Pwr.PwrActiveCount);
  } else {
    GpuLog('E', "disp.pwr: active (%s): the DxgkCbSetPowerComponentActive callback is %s (device handle %p), component "
           "0x%lx: the reference is recorded without the callback", Why,
           (Dev->Iface.DxgkCbSetPowerComponentActive != NULL) ? "present" : "not present", Dev->DxgkDeviceHandle,
           Disp->Pwr.PwrComp);
  }
}

// 已经取到引用之后等"在 F0"。调用方已放过 PwrLock：等事件要睡，不能持锁。
static VOID
RkgDispPwrWaitF0 (PRKG_DISP Disp, PCSTR Why)
{
  LARGE_INTEGER Wait;
  NTSTATUS      St;
  uint64_t      T0;

  T0 = KeQueryInterruptTime();
  Wait.QuadPart = -(LONGLONG)(RKG_DISP_PWR_F0_WAIT_MS * 10000u);
  St = KeWaitForSingleObject(&Disp->Pwr.PwrF0Event, Executive, KernelMode, FALSE, &Wait);
  // 只有 STATUS_SUCCESS 算等到：STATUS_TIMEOUT 的 NT_SUCCESS() 为真（同 RkgLockAcquireTimeout 的注释）
  if (St != STATUS_SUCCESS) {
    InterlockedIncrement(&Disp->Pwr.PwrWaitTimeouts);
    GpuLog('E', "disp.pwr: active (%s): the display component is not in F0 after %lu ms (PwrFApplied F%ld, component 0x%lx): "
           "the light-up continues and the window bind refuses while the window power domains are off", Why,
           (ULONG)RKG_DISP_PWR_F0_WAIT_MS, InterlockedCompareExchange(&Disp->Pwr.PwrFApplied, 0, 0), Disp->Pwr.PwrComp);
    return;
  }
  GpuLog('I', "disp.pwr: active (%s) waited %lu ms", Why, (ULONG)RkgDispCalcQpcAgeMs(T0, KeQueryInterruptTime()));
}

// 关停完成、拔线处置完成、提交收尾时的放引用。两个口与目标 2 都不需要硬件时才放：一个口还接着显示器且在点亮时，
// 组件必须在 F0。
VOID
RkgDispPwrRelease (_In_opt_ PGPU_DEVICE Dev, _In_ PCSTR Why)
{
  PRKG_DISP          Disp = (Dev != NULL) ? Dev->Disp : NULL;
  RKG_DISP_PD_OFF_IN In;
  CHAR               State[160];
  BOOLEAN            Put = FALSE;

  if (Disp == NULL || Disp->Pwr.PwrComp == (ULONG)RKG_RTPM_INDEX_NONE) {
    return;                                   // 没有报告显示组件（DisplayRtpm 不是 1）：一条回调都不调
  }
  RkgDispPwrOffIn(Disp, &In);
  if (RkgDispPwrAllOff(&In) == 0u) {
    return;                                   // 还有输出需要硬件：引用留着，下一次关停完成再判
  }
  (VOID)RtlStringCbPrintfA(State, sizeof(State), "port 0 %s, port 1 %s, target 2 %s",
                           RkgDispPwrPortText(&In.Port[RKG_DISP_PORT0]),
                           RkgDispPwrPortText(&In.Port[RKG_DISP_PORT1]),
                           (In.Tgt2Lit != 0u) ? "lit" : "off");
  RkgLockAcquire(&Disp->Pwr.PwrLock);
  if (InterlockedCompareExchange(&Disp->Pwr.PwrStarted, 0, 0) == 0 ||
      InterlockedCompareExchange(&Disp->Pwr.PwrStopped, 0, 0) != 0) {
    RkgLockRelease(&Disp->Pwr.PwrLock);
    return;                                   // 还没 STARTED 或已 STOPPED：不调任何运行时电源回调
  }
  if (InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 1) == 1) {
    Put = TRUE;                               // 这一次配对：此后 PwrHeld 为 0，别的线程看到的是已放
  }
  if (!Put) {
    RkgLockRelease(&Disp->Pwr.PwrLock);
    return;                                   // 没有持有引用：已经配对过，不重复调 Idle
  }
  // Idle 在 PwrLock 里调：与 Ensure 的 Active、Control 的 STOPPED 按同一把锁配对
  RkgDispPwrCallIdle(Dev, Disp, (Why != NULL) ? Why : "release", State);
  RkgLockRelease(&Disp->Pwr.PwrLock);
}

// 点亮之前取引用并等"在 F0"。组件没报告、还没 STARTED、已 STOPPED 或已经持有引用时直接返回（后者组件已在 F0）；
// 在适配器的电源 IRP 里不取（见 RkgDispCalcPwrEnsureDecide），回 DEFER 交调用方推迟点亮。
// STARTED / STOPPED 的检查与 Active 的调用都在 PwrLock 里：PASSIVE 的 STOPPED 与它按同一把锁配对，不会在同一把锁的
// 次序上多取一次引用。高于 PASSIVE 的 STOPPED 拿不了这把锁，只置 PwrStopped（见 RkgDispPwrControl）：已经进入锁的
// 那一次取引用可能落在它之后，这一支此后不再有配对机会，Control 的 W 行记下当时的 PwrHeld 与 IRQL。
// 判定由 RkgDispCalcPwrEnsureDecide 给出（次序见该函数），状态在 PwrLock 里取样：取样与 Active 的调用在同一段临界区里，
// 判 HELD 之后不会有别的线程在这把锁的次序上插进一次 Idle。Ctx 为电源 IRP 或 F 状态 DDI 时判 DEFER，一条回调都不调；
// Ctx 为推迟的点亮且适配器已离开 D0 时判 DROP，同样一条回调都不调。推迟的点亮判 TAKE 时在调 Active 之前置
// PwrUpInActive、返回之后清掉（适配器 D3 按它决定能不能不等例程退出，见 RkgDispPwrAdapterDown）；返回时适配器已离开
// D0 就改判 DROP，不等 F0、不写寄存器，引用留给下一次 D0。
// 电源 IRP 里 PwrLock 只试取、不等：持这把锁的线程可能正在 Active 里等组件激活，而激活要等本 IRP 让设备回到 D0
// （例如推迟的点亮在适配器进 D3 的同时调了 Active）；等它就与本 IRP 互相等待。试取不到时按 DEFER 处置：推迟的点亮
// 在 IRP 之外取样，那时持锁的一方已经做完。
ULONG
RkgDispPwrEnsureCtx (_In_opt_ PGPU_DEVICE Dev, _In_ PCSTR Why, _In_ ULONG Ctx)
{
  PRKG_DISP     Disp = (Dev != NULL) ? Dev->Disp : NULL;
  LARGE_INTEGER NoWait;
  ULONG         Decide;
  BOOLEAN       DownAfterActive = FALSE;
  KIRQL         Irql;

  Why = (Why != NULL) ? Why : "ensure";
  if (Disp == NULL || Disp->Pwr.PwrComp == (ULONG)RKG_RTPM_INDEX_NONE) {
    // 没有报告显示组件（DisplayRtpm 不是 1）：一条回调都不调，也不动电源域（关停时不关域，PwrPdOff 恒为 0）
    return RkgDispCalcPwrEnsureDecide(0u, 0u, 0u, 0u, Ctx, 0u);
  }
  (VOID)RkgDispPwrWorkEnsure(Disp);           // PASSIVE：系统下发 F1 之前先把工作项分配好
  if (Ctx == RKG_DISP_PWR_CTX_POWER_IRP) {
    NoWait.QuadPart = 0;
    if (!RkgLockAcquireTimeout(&Disp->Pwr.PwrLock, &NoWait)) {
      GpuLog('I', "disp.pwr: active (%s): PwrLock is held by another thread in the adapter power irp (it may be waiting "
             "in DxgkCbSetPowerComponentActive for this D0): the light-up is queued to the work item without sampling "
             "PwrHeld (component 0x%lx)", Why, Disp->Pwr.PwrComp);
      return RKG_DISP_PWR_ENSURE_DEFER;
    }
  } else {
    RkgLockAcquire(&Disp->Pwr.PwrLock);
  }
  // PwrAdapterDown 的取样与 PwrUpInActive 的置位在 PwrWorkLock 的同一段里：适配器 D3 在这把锁里置 PwrAdapterDown，
  // 此后再读 PwrUpInActive，读到的 0 就表示例程此后不会再进 Active（它会读到 PwrAdapterDown 为 1、判 DROP）。
  KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
  Decide = RkgDispCalcPwrEnsureDecide(1u, (InterlockedCompareExchange(&Disp->Pwr.PwrStarted, 0, 0) != 0) ? 1u : 0u,
                                      (InterlockedCompareExchange(&Disp->Pwr.PwrStopped, 0, 0) != 0) ? 1u : 0u,
                                      (InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 0) != 0) ? 1u : 0u, Ctx,
                                      (InterlockedCompareExchange(&Disp->Pwr.PwrAdapterDown, 0, 0) != 0) ? 1u : 0u);
  if (Decide == RKG_DISP_PWR_ENSURE_TAKE && Ctx == RKG_DISP_PWR_CTX_UP_WORK) {
    InterlockedExchange(&Disp->Pwr.PwrUpInActive, 1);
  }
  KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
  if (Decide == RKG_DISP_PWR_ENSURE_TAKE) {
    InterlockedExchange(&Disp->Pwr.PwrHeld, 1);   // 先记再调：回调可能同步引发系统的 F 状态请求，配对以这里为准
    // Active 在 PwrLock 里调：只允许 PASSIVE，且与 Release 的 Idle、Control 的 STOPPED 按同一把锁配对
    RkgDispPwrCallActive(Dev, Disp, Why);
    if (Ctx == RKG_DISP_PWR_CTX_UP_WORK) {
      // Active 返回时适配器可能已进 D3（D3 在例程停在 Active 里时按上限放行，见 RkgDispPwrAdapterDown）：清位与再读
      // PwrAdapterDown 在同一段里，为 1 时判 DROP，不等 F0、不写寄存器。引用留着（PwrHeld 1），下一次回 D0 的电源 IRP
      // 判 HELD、在 IRP 里直接点亮。
      KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
      InterlockedExchange(&Disp->Pwr.PwrUpInActive, 0);
      DownAfterActive = (InterlockedCompareExchange(&Disp->Pwr.PwrAdapterDown, 0, 0) != 0) ? TRUE : FALSE;
      KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
      if (DownAfterActive) {
        Decide = RKG_DISP_PWR_ENSURE_DROP;
      }
    }
  }
  RkgLockRelease(&Disp->Pwr.PwrLock);
  if (Decide == RKG_DISP_PWR_ENSURE_TAKE) {
    RkgDispPwrWaitF0(Disp, Why);
  } else if (Decide == RKG_DISP_PWR_ENSURE_DEFER) {
    // 设备回到 D0 之前组件激活不了，而 dxgkrnl 的回调阻塞等激活完成：在这里调就与本 IRP 互相等待
    GpuLog('I', "disp.pwr: active (%s): not called in the %s (PwrHeld 0, PwrPdOff %ld, component 0x%lx): the light-up "
           "that needs F0 is queued to a work item that takes the reference after the irp returns", Why,
           (Ctx == RKG_DISP_PWR_CTX_FSTATE) ? "F state ddi" : "adapter power irp",
           InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0), Disp->Pwr.PwrComp);
  } else if (Decide == RKG_DISP_PWR_ENSURE_DROP && DownAfterActive) {
    GpuLog('I', "disp.pwr: active (%s) returned after the adapter left D0 (PwrAdapterDown 1, PwrHeld 1, component 0x%lx): "
           "nothing is written, the reference is kept and the next power D0 lights up in the irp", Why, Disp->Pwr.PwrComp);
  } else if (Decide == RKG_DISP_PWR_ENSURE_DROP) {
    GpuLog('I', "disp.pwr: active (%s): not called, the adapter left D0 before the deferred light-up ran "
           "(PwrAdapterDown 1, PwrHeld %ld, component 0x%lx): nothing is written, the next D0 queues the light-up again",
           Why, InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 0), Disp->Pwr.PwrComp);
  }
  if (Decide == RKG_DISP_PWR_ENSURE_SKIP || Decide == RKG_DISP_PWR_ENSURE_HELD || Decide == RKG_DISP_PWR_ENSURE_TAKE) {
    // 本线程接着点亮：F0 已经把域打开时这里只读一个标志；没等到 F0（超时）或组件根本没进 F1 时在这里打开
    RkgDispPwrLightUpOn(Disp, Why);
  }
  return Decide;
}

VOID
RkgDispPwrEnsure (_In_opt_ PGPU_DEVICE Dev, _In_ PCSTR Why)
{
  (VOID)RkgDispPwrEnsureCtx(Dev, Why, RKG_DISP_PWR_CTX_NORMAL);
}

// 电源管理的 STARTED 与 STOPPED。规则：STARTED 之后才允许调运行时电源回调，STOPPED 之后不再调。
// STARTED：先取一次引用（组件登记时的初始引用数没有文档），全部输出都关时立刻放掉。PASSIVE 上取引用与配对都在 PwrLock 里做；
//   高于 PASSIVE 只记状态（Active 只允许在 PASSIVE 调），引用留给下一次 Ensure。
// STOPPED：PASSIVE 上仍持有引用时在 PwrLock 里当场配对，再记"已停"；高于 PASSIVE 拿不了 KMUTEX，只记"已停"并写一行 W，
//   不配对、不调回调。此后的 Ensure/Release 直接返回。
VOID
RkgDispPwrControl (_In_opt_ PGPU_DEVICE Dev, _In_ ULONG Which)
{
  PRKG_DISP          Disp = (Dev != NULL) ? Dev->Disp : NULL;
  RKG_DISP_PD_OFF_IN In;
  CHAR               State[160];
  BOOLEAN            Put = FALSE;
  KIRQL              Irql;

  if (Disp == NULL) {
    GpuLog('W', "disp.pwr: control %s on device %p, but there is no display context: ignored",
           (Which == RKG_RTPM_CTL_STARTED) ? "started" : "stopped", Dev);
    return;
  }
  if (Disp->Pwr.PwrComp == (ULONG)RKG_RTPM_INDEX_NONE) {
    // 没有报告显示组件：只记状态，不调任何回调（系统不会为一个没报告的组件下发 F 状态）
    InterlockedExchange(&Disp->Pwr.PwrStarted, (Which == RKG_RTPM_CTL_STARTED) ? 1 : 0);
    InterlockedExchange(&Disp->Pwr.PwrStopped, (Which == RKG_RTPM_CTL_STARTED) ? 0 : 1);
    GpuLog('I', "disp.pwr: control %s (DisplayRtpm %lu, display component index 0x%lx: not reported, no power runtime "
           "callback is called)", (Which == RKG_RTPM_CTL_STARTED) ? "started" : "stopped", Disp->Pwr.Rtpm, Disp->Pwr.PwrComp);
    return;
  }
  Irql = KeGetCurrentIrql();
  if (Which == RKG_RTPM_CTL_STARTED) {
    BOOLEAN Take = FALSE;

    if (Irql != PASSIVE_LEVEL) {
      // Active 的 IRQL 上限是 PASSIVE，这里拿不了 PwrLock 也调不了 Active：只记状态，引用由下一次点亮路径取
      InterlockedExchange(&Disp->Pwr.PwrStopping, 0);
      InterlockedExchange(&Disp->Pwr.PwrStopped, 0);
      InterlockedExchange(&Disp->Pwr.PwrStarted, 1);
      GpuLog('W', "disp.pwr: control started at IRQL %u (object display controller, PwrStarted 1, PwrStopped 0, PwrHeld %ld, "
             "component 0x%lx): the active reference is taken by the next light-up path (DxgkCbSetPowerComponentActive needs "
             "PASSIVE_LEVEL)", (ULONG)Irql, InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 0), Disp->Pwr.PwrComp);
      return;
    }
    RkgDispPwrOffIn(Disp, &In);             // 借一次 Disp->Lock：PwrLock 之前取样
    (VOID)RtlStringCbPrintfA(State, sizeof(State), "port 0 %s, port 1 %s, target 2 %s",
                             RkgDispPwrPortText(&In.Port[RKG_DISP_PORT0]),
                             RkgDispPwrPortText(&In.Port[RKG_DISP_PORT1]),
                             (In.Tgt2Lit != 0u) ? "lit" : "off");
    // F 状态切换的工作项在这里预先分配（PASSIVE，系统下发第一条 F 状态请求之前）
    (VOID)RkgDispPwrWorkEnsure(Disp);
    RkgLockAcquire(&Disp->Pwr.PwrLock);
    InterlockedExchange(&Disp->Pwr.PwrStopped, 0);
    InterlockedExchange(&Disp->Pwr.PwrStarted, 1);
    // "停止中"在排队那把锁里放开：请求侧的"排工作项还是当场完成"看的就是它，两边在同一段临界区里，清 0 之后到达的
    // 请求才排得进工作项。不在这里清"已排队"与"再排"：停设备没等到的那一份工作项可能仍在队列里或仍在执行，清了会让
    // 请求给同一个工作项再排一次；这两个标志由例程收尾负责清。
    KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
    InterlockedExchange(&Disp->Pwr.PwrStopping, 0);
    KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
    if (InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 0) == 0) {
      // 先取后放：组件登记时的初始引用数没有文档，两种初始状态下都成立
      InterlockedExchange(&Disp->Pwr.PwrHeld, 1);
      Take = TRUE;
      RkgDispPwrCallActive(Dev, Disp, "power management started");
    }
    if (RkgDispPwrAllOff(&In) != 0u && InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 1) == 1) {
      // 全部输出都关：在同一把锁里放掉，组件回到系统一侧的空闲引用数
      Put = TRUE;
      RkgDispPwrCallIdle(Dev, Disp, "power management started, every output is off", State);
    }
    RkgLockRelease(&Disp->Pwr.PwrLock);
    GpuLog('I', "disp.pwr: control started (DisplayRtpm %lu, display component index 0x%lx, active reference %s, idle %s)",
           Disp->Pwr.Rtpm, Disp->Pwr.PwrComp, Take ? "taken" : "already held", Put ? "paired in the same call" : "not called");
    return;
  }

  // STOPPED：此后不再调任何运行时电源回调，所以 PASSIVE 上在这一支里当场配对
  if (Irql != PASSIVE_LEVEL) {
    // 拿不了 KMUTEX：只记"已停"，不配对也不调回调。PwrHeld 若仍为 1 就留在那里，下一次 STARTED 按它决定取不取引用
    InterlockedExchange(&Disp->Pwr.PwrStopping, 1);
    InterlockedExchange(&Disp->Pwr.PwrStopped, 1);
    InterlockedExchange(&Disp->Pwr.PwrStarted, 0);
    GpuLog('W', "disp.pwr: control stopped at IRQL %u (object display controller, PwrStopped 1, PwrStarted 0, PwrHeld %ld, "
           "component 0x%lx): a KMUTEX cannot be taken above PASSIVE_LEVEL, so the active reference is not paired and no "
           "runtime power callback is called after this", (ULONG)Irql, InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 0),
           Disp->Pwr.PwrComp);
    return;
  }
  RkgDispPwrOffIn(Disp, &In);               // 借一次 Disp->Lock：PwrLock 之前取样
  (VOID)RtlStringCbPrintfA(State, sizeof(State), "port 0 %s, port 1 %s, target 2 %s",
                           RkgDispPwrPortText(&In.Port[RKG_DISP_PORT0]),
                           RkgDispPwrPortText(&In.Port[RKG_DISP_PORT1]),
                           (In.Tgt2Lit != 0u) ? "lit" : "off");
  RkgLockAcquire(&Disp->Pwr.PwrLock);
  Put = (InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 1) == 1) ? TRUE : FALSE;
  if (Put) {
    RkgDispPwrCallIdle(Dev, Disp, "power management stopped", State);
  }
  InterlockedExchange(&Disp->Pwr.PwrStopping, 1);
  InterlockedExchange(&Disp->Pwr.PwrStopped, 1);
  InterlockedExchange(&Disp->Pwr.PwrStarted, 0);
  RkgLockRelease(&Disp->Pwr.PwrLock);
  GpuLog('I', "disp.pwr: control stopped (display component index 0x%lx, the active reference %s): no runtime power callback "
         "is called after this", Disp->Pwr.PwrComp, Put ? "is paired here" : "was not held");
}

// ---- 适配器回 D0 时推迟的点亮（工作项，PASSIVE） ----------------------------------------------------------------
// 回 D0 的电源 IRP 里组件激活不了（设备还不在 D0），dxgkrnl 的 DxgkCbSetPowerComponentActive 却阻塞等激活完成，在 IRP
// 里调它就与 D0 互相等待到看门狗超时（0x9F）。所以 IRP 里只记隐藏，点亮排给这里：例程在 IRP 之外调
// RkgDispAdapterPowerUpLate（取引用、等 F0、走恢复、放引用）。每次推迟分配一份工作项，例程收尾时释放，不与 F 状态的
// PwrWork 共用：两者的排队与收尾各自独立，互不等待。

// 例程：走一遍推迟的恢复；收尾在 PwrWorkLock 里定"再走一遍"还是结束。结束时清 PwrUpQueued 是锁内最后一步，放锁之后
// 只访问局部变量（反初始化并释放自己的工作项）：停设备在同一把锁里读到 0 之后就可能拆掉 Disp。
_Function_class_(IO_WORKITEM_ROUTINE_EX)
static VOID
RkgDispPwrUpRoutine (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  PGPU_DEVICE  Dev = (PGPU_DEVICE)Context;
  PRKG_DISP    Disp = (Dev != NULL) ? Dev->Disp : NULL;
  PIO_WORKITEM Work = NULL;
  BOOLEAN      Again;
  KIRQL        Irql;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(IoWorkItem);
  if (Disp == NULL) {
    return;                                       // 排队时已核对过 Disp；这里不应发生，没有可释放的记录
  }
  for (;;) {
    RkgDispAdapterPowerUpLate(Dev);
    KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
    Again = (InterlockedExchange(&Disp->Pwr.PwrUpAgain, 0) != 0 &&
             InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0) == 0) ? TRUE : FALSE;
    if (!Again) {
      Work = Disp->Pwr.PwrUpWork;
      Disp->Pwr.PwrUpWork = NULL;
      InterlockedExchange(&Disp->Pwr.PwrUpQueued, 0);  // 最后一步：此后不再访问 Disp
    }
    KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
    if (!Again) {
      break;
    }
  }
  if (Work != NULL) {
    IoUninitializeWorkItem(Work);
    ExFreePoolWithTag(Work, RKG_DISP_POOL_TAG);
  }
}

BOOLEAN
RkgDispPwrUpQueue (_In_ PGPU_DEVICE Dev)
{
  PRKG_DISP      Disp = Dev->Disp;
  PIO_WORKITEM   Work = NULL;
  PDRIVER_OBJECT Drv;
  BOOLEAN        NoDrv = FALSE;
  BOOLEAN        Queue = FALSE;
  BOOLEAN        Merged = FALSE;
  BOOLEAN        Stopping = FALSE;
  KIRQL          Irql;

  if (Disp == NULL) {
    return FALSE;
  }
  // 分配在锁外（可能要睡）。工作项以本驱动的驱动对象作 IoObject：工作项在排队或正在执行时系统为这个对象保持一份引用，
  // 因此在例程返回之前本驱动映像不会被卸载。交给 IoQueueWorkItem 的工作项必须绑设备对象，交给 IoQueueWorkItemEx 的可以
  // 绑驱动对象，本模块用后者。ACPI 的物理设备对象不能作 IoObject：引用保住的是 ACPI。DriverEntry 无条件登记驱动对象，
  // 没有登记时不排工作项（只在主机单测里走到）。排着的那一份已经在时这一份当场释放。
  Drv = RkgDriverObject();
  if (Drv != NULL) {
    Work = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_DISP_POOL_TAG);
    if (Work != NULL) {
      IoInitializeWorkItem(Drv, Work);
    }
  } else {
    NoDrv = TRUE;
  }
  KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
  if (InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0) != 0) {
    Stopping = TRUE;
  } else if (InterlockedCompareExchange(&Disp->Pwr.PwrUpQueued, 0, 0) != 0) {
    InterlockedExchange(&Disp->Pwr.PwrUpAgain, 1);   // 例程收尾时再走一遍
    Merged = TRUE;
  } else if (Work != NULL) {
    Disp->Pwr.PwrUpWork = Work;
    InterlockedExchange(&Disp->Pwr.PwrUpQueued, 1);  // 先记再排：例程收尾不会在记之前把它清成 0
    Queue = TRUE;
  }
  KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
  if (Queue) {
    IoQueueWorkItemEx(Work, RkgDispPwrUpRoutine, DelayedWorkQueue, Dev);
    return TRUE;
  }
  if (Work != NULL) {
    IoUninitializeWorkItem(Work);                 // 没用上：停设备进行中，或合并进了已排着的那一份
    ExFreePoolWithTag(Work, RKG_DISP_POOL_TAG);
  }
  if (Merged) {
    GpuLog('I', "disp.pwr: power D0: the deferred light-up is already queued (PwrUpQueued 1): it runs once more when "
           "it finishes");
    return TRUE;
  }
  if (Stopping) {
    GpuLog('W', "disp.pwr: power D0: the deferred light-up is not queued, the device is stopping (PwrStopping 1): "
           "the display stays as it is until the next start device");
  } else if (NoDrv) {
    GpuLog('W', "disp.pwr: power D0: no driver object registered by DriverEntry (RkgDriverObject() = NULL): the "
           "deferred light-up has no work item, the display is not re-taken over at this D0; the next child D0 or "
           "commit lights the ports");
  } else {
    GpuLog('E', "disp.pwr: power D0: the deferred light-up work item could not be allocated (driver object %p): the "
           "display is not re-taken over at this D0; the next child D0 or commit lights the ports", (PVOID)Drv);
  }
  return FALSE;
}

// 适配器离开 D0：先在 PwrWorkLock 里置 PwrAdapterDown 并清"再走一遍"，此后推迟的点亮在 PwrLock 里取样时判 DROP，
// 不调 Active、不写显示寄存器（RkgDispCalcPwrEnsureDecide）。再每 1 ms 在同一把锁里读 PwrUpQueued 与 PwrUpInActive，
// 等已经越过取样的那一次退出：它可能在等 F0、等 Disp->Lock、收重写回线程或写显示寄存器，适配器下电之后不能再写。
//   * PwrUpInActive 为 1（例程停在 Active 里，还没有写寄存器）的时间累计到 RKG_DISP_PWR_UP_WAIT_MS 时写一行 W 后放行：
//     例程在本 D3 置位之前调了 Active，激活可能要等下一次 D0，在这里无限等就与系统的 D3 互相等待。Active 返回时例程
//     再读 PwrAdapterDown，为 1 就判 DROP、不写寄存器（RkgDispPwrEnsureCtx）：放行之后它不会在 D3 里写。
//   * PwrUpInActive 为 0 时不放行，等到 PwrUpQueued 为 0：置位之后例程不会再进 Active，余下的每一段等待都有上限（等 F0
//     2 s、收重写回线程 5 s；Disp->Lock 由其他线程短暂持有，DxgkDdiSetPowerState 期间系统不发其他 DDI；放引用的
//     DxgkCbSetPowerComponentIdle 可在 DISPATCH_LEVEL 调，不阻塞 [推断，依据其说明页的 IRQL 一节]）。不设上限：例程
//     正在写显示寄存器时下电可能挂住总线，宁可等。累计到 RKG_DISP_PWR_UP_WAIT_MS 时写一行 W（只写一次），退出时再写
//     一行 I 带总耗时，例程若真的挂住，日志停在这一行 W 上。
// 计时用 KeQueryInterruptTime，不按轮数：1 ms 的睡眠按系统时钟精度可能睡到约 15.6 ms。
// 这里不取 PwrLock：持锁的一方可能就停在 Active 里。
VOID
RkgDispPwrAdapterDown (_In_opt_ PGPU_DEVICE Dev)
{
  PRKG_DISP Disp = (Dev != NULL) ? Dev->Disp : NULL;
  uint64_t  T0;
  uint64_t  Last;
  uint64_t  Now;
  uint64_t  InActive100ns = 0;               // PwrUpInActive 为 1 的累计时长（100 ns 单位，不按毫秒截断再累加）
  ULONG     Ms;
  BOOLEAN   Warned = FALSE;
  LONG      Up;
  LONG      InActive;
  KIRQL     Irql;

  // 画面回读的取帧缓冲在进休眠时放掉：D3 之后 VOP2 的页表与写合并映射不保证还在，下一次取帧重新取。没有报告显示
  // 组件时也要放（缓冲与组件无关）。
  RkgDispWbRelease(Disp);
  if (Disp == NULL || Disp->Pwr.PwrComp == (ULONG)RKG_RTPM_INDEX_NONE) {
    return;                                   // 没有报告显示组件：不会有推迟的点亮
  }
  KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
  InterlockedExchange(&Disp->Pwr.PwrAdapterDown, 1);
  InterlockedExchange(&Disp->Pwr.PwrUpAgain, 0);  // 排着的"再走一遍"作废：下一次 D0 重新排
  KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
  T0 = KeQueryInterruptTime();
  Last = T0;
  for (;;) {
    KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
    Up = InterlockedCompareExchange(&Disp->Pwr.PwrUpQueued, 0, 0);
    InActive = InterlockedCompareExchange(&Disp->Pwr.PwrUpInActive, 0, 0);
    KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
    Now = KeQueryInterruptTime();
    Ms = (ULONG)RkgDispCalcQpcAgeMs(T0, Now);
    if (Up == 0) {
      if (Warned) {
        GpuLog('I', "disp.pwr: power D3: the deferred power D0 light-up exited after %lu ms, the D3 continues", Ms);
      }
      return;
    }
    if (InActive != 0) {
      InActive100ns += (Now > Last) ? (Now - Last) : 0u;
      if (InActive100ns >= (uint64_t)RKG_DISP_PWR_UP_WAIT_MS * 10000u) {
        GpuLog('W', "disp.pwr: power D3: the deferred power D0 light-up has been in DxgkCbSetPowerComponentActive for "
               "%lu ms (PwrUpQueued 1, PwrUpInActive 1, PwrHeld %ld, waited %lu ms in total): nothing is written yet, "
               "the D3 continues without it; when active returns it finds PwrAdapterDown 1 and writes nothing",
               (ULONG)(InActive100ns / 10000u), InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 0), Ms);
        return;
      }
    } else if (!Warned && Ms >= RKG_DISP_PWR_UP_WAIT_MS) {
      Warned = TRUE;
      GpuLog('W', "disp.pwr: power D3: the deferred power D0 light-up is still running outside "
             "DxgkCbSetPowerComponentActive after %lu ms (PwrUpQueued 1, PwrUpInActive 0, PwrHeld %ld, PwrPdOff %ld): it "
             "may be writing display registers, the D3 waits until it exits", Ms,
             InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 0), InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0));
    }
    Last = Now;
    GpuSleepMs(1);
  }
}

VOID
RkgDispPwrAdapterUp (_In_opt_ PGPU_DEVICE Dev)
{
  PRKG_DISP Disp = (Dev != NULL) ? Dev->Disp : NULL;

  if (Disp != NULL) {
    InterlockedExchange(&Disp->Pwr.PwrAdapterDown, 0);
  }
}

// 停设备：置"停止中"（此后不再排工作项，F 状态请求同步完成）、等 F 状态工作项退出并释放它，再在没有收到 STOPPED
// 而仍持有引用时配对一次（超时恢复之后的 F 状态由系统重建，不复用这里的引用），最后写一行计数。可重复调：
// PwrHeld 已经是 0 时只写计数行。
VOID
RkgDispPwrStopDevice (_In_opt_ PGPU_DEVICE Dev)
{
  PRKG_DISP          Disp = (Dev != NULL) ? Dev->Disp : NULL;
  RKG_DISP_PD_OFF_IN In;
  PIO_WORKITEM       Work;
  CHAR               State[160];
  ULONG              Round;
  BOOLEAN            Kept;
  KIRQL              Irql;

  if (Disp == NULL) {
    return;
  }
  if (Disp->Pwr.PwrComp == (ULONG)RKG_RTPM_INDEX_NONE) {
    return;                                   // 没有报告显示组件（DisplayRtpm 不是 1）：不动回调，也不写计数行
  }
  // 先停 F 状态的工作项：在排队那把锁里置"停止中"并清"再排"，此后请求侧排不进新项（请求在锁内看到"停止中"就当场
  // 完成）。再每 1 ms 读一次"已排队"等例程退出。
  KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
  InterlockedExchange(&Disp->Pwr.PwrStopping, 1);
  InterlockedExchange(&Disp->Pwr.PwrRequeue, 0);
  InterlockedExchange(&Disp->Pwr.PwrUpAgain, 0);
  KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
  // 回 D0 推迟的点亮先等完：它要写显示寄存器、取放引用，拆除之后不能再跑。此后不再排新的（排队一侧在锁内看"停止中"）。
  // 它可能正在等 F0（停止中的 F 状态请求当场完成，等待以 2 s 为限），所以不设上限：在锁内读到 0 才继续，过了
  // RKG_DISP_PWR_UP_WAIT_MS 仍没退出时写一行 W 再接着等，不在例程仍可能使用 Disp 时拆除。
  for (Round = 0ul;; Round++) {
    LONG Up;

    KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
    Up = InterlockedCompareExchange(&Disp->Pwr.PwrUpQueued, 0, 0);
    KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
    if (Up == 0) {
      break;
    }
    if (Round == RKG_DISP_PWR_UP_WAIT_MS) {
      GpuLog('W', "disp.pwr: stop device: the deferred power D0 light-up is still running after %lu ms (PwrUpQueued 1, "
             "PwrHeld %ld): the stop waits until it exits", (ULONG)RKG_DISP_PWR_UP_WAIT_MS,
             InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 0));
    }
    GpuSleepMs(1);
  }
  for (Round = 0ul; Round < RKG_DISP_PWR_WAIT_ROUNDS; Round++) {
    if (InterlockedCompareExchange(&Disp->Pwr.PwrQueued, 0, 0) == 0) {
      break;
    }
    GpuSleepMs(1);
  }
  // 例程把清"已排队"放在最后一步，因此在同一把锁里读到 0 时它已经不再使用工作项：锁内取走指针，锁外反初始化并释放。
  // 读到非 0 时不释放：例程可能仍在队列里或仍在执行，不释放一个还可能被使用的
  // 对象；这一支写一行 W。显示上下文随停设备释放，没有"下一次启动"可复用：拆除时由 RkgDispPwrWorkRelease 再核对
  // 一次，例程仍没退出就保留整个上下文（RkgDispDestroy）。
  Work = NULL;
  Kept = FALSE;
  KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
  if (InterlockedCompareExchange(&Disp->Pwr.PwrQueued, 0, 0) == 0) {
    Work = Disp->Pwr.PwrWork;
    Disp->Pwr.PwrWork = NULL;
  } else {
    Kept = (Disp->Pwr.PwrWork != NULL) ? TRUE : FALSE;
  }
  KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
  if (Work != NULL) {
    IoUninitializeWorkItem(Work);             // 例程已经退出，此后没有执行体再用它
    ExFreePoolWithTag(Work, RKG_DISP_POOL_TAG);
  } else if (Kept) {
    GpuLog('W', "disp.pwr: the F state work item is still queued after %lu ms; it is not freed, the context teardown "
           "checks it again (PwrQueued %ld, PwrStopping 1)", (ULONG)RKG_DISP_PWR_WAIT_ROUNDS,
           InterlockedCompareExchange(&Disp->Pwr.PwrQueued, 0, 0));
  }
  // 设备停止时 Cluster 域关着（最后一个口关停时随帧关掉的）：停止路径随后要写回窗口块，先打开。全部状态位归零才清
  // PwrPdOff（RkgDispPwrDomainsOn）；某一位超时则 PwrPdOff 置 1，停止路径里查它的窗口路径（叠加窗口、光标、颜色表）
  // 继续跳过。理由：域没开起来时放行，后面的写回会落在关着的域上。
  if (InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0) != 0) {
    RkgLockAcquire(&Disp->Lock);
    (VOID)RkgDispPwrDomainsOn(Disp, "stop device");
    RkgLockRelease(&Disp->Lock);
  }
  // 组件停在 F1 时（系统先发 STOPPED，再走停止路径）把记录改回 F0、置事件：系统已不再等切换，不调完成回调；下一次
  // 启动不从 F1 的记录开始。F1 不写寄存器，这一步也不写。
  if (InterlockedCompareExchange(&Disp->Pwr.PwrFApplied, 0, 0) == (LONG)RKG_RTPM_F1) {
    InterlockedExchange(&Disp->Pwr.PwrFApplied, (LONG)RKG_RTPM_F0);
    KeSetEvent(&Disp->Pwr.PwrF0Event, IO_NO_INCREMENT, FALSE);
    GpuLog('I', "disp.pwr: the device stops while the display component is in F1: the F state record is set back to F0 "
           "(PwrPdOff %ld, SYS_PD_CTRL 0x%08lx, SYS_STATUS0 0x%08lx)", InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0),
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL),
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0));
  }
  if (InterlockedCompareExchange(&Disp->Pwr.PwrStopped, 0, 0) == 0) {
    RkgDispPwrOffIn(Disp, &In);               // 借一次 Disp->Lock：PwrLock 之前取样
    (VOID)RtlStringCbPrintfA(State, sizeof(State), "port 0 %s, port 1 %s, target 2 %s",
                             RkgDispPwrPortText(&In.Port[RKG_DISP_PORT0]),
                             RkgDispPwrPortText(&In.Port[RKG_DISP_PORT1]),
                             (In.Tgt2Lit != 0u) ? "lit" : "off");
    RkgLockAcquire(&Disp->Pwr.PwrLock);
    // Idle 在 PwrLock 里调：与 Ensure 的 Active 按同一把锁配对，放锁之后不会插进一次新的取引用
    if (InterlockedCompareExchange(&Disp->Pwr.PwrStarted, 0, 0) != 0 &&
        InterlockedCompareExchange(&Disp->Pwr.PwrStopped, 0, 0) == 0 &&
        InterlockedCompareExchange(&Disp->Pwr.PwrHeld, 0, 1) == 1) {
      RkgDispPwrCallIdle(Dev, Disp, "stop device", State);
    }
    RkgLockRelease(&Disp->Pwr.PwrLock);
  }
  GpuLog('I', "disp pwr counts: active %ld, idle %ld, f1 %ld, f0 %ld, wait timeouts %ld, poll timeouts %ld",
         InterlockedCompareExchange(&Disp->Pwr.PwrActiveCount, 0, 0), InterlockedCompareExchange(&Disp->Pwr.PwrIdleCount, 0, 0),
         InterlockedCompareExchange(&Disp->Pwr.PwrF1Count, 0, 0), InterlockedCompareExchange(&Disp->Pwr.PwrF0Count, 0, 0),
         InterlockedCompareExchange(&Disp->Pwr.PwrWaitTimeouts, 0, 0), InterlockedCompareExchange(&Disp->Pwr.PwrPollTimeouts, 0, 0));
}

BOOLEAN
RkgDispPwrWorkRelease (_Inout_ PRKG_DISP Disp)
{
  PIO_WORKITEM Work = NULL;
  BOOLEAN      Idle;
  KIRQL        Irql;

  // 与停设备同一个判据：例程把清"已排队"放在最后一步，锁内读到 0 时它已经不再使用 Disp 与工作项。
  KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
  Idle = (InterlockedCompareExchange(&Disp->Pwr.PwrQueued, 0, 0) == 0) ? TRUE : FALSE;
  if (Idle) {
    Work = Disp->Pwr.PwrWork;
    Disp->Pwr.PwrWork = NULL;
  }
  KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
  if (Work != NULL) {
    IoUninitializeWorkItem(Work);                 // 停设备等不到而留下的那一份：例程此刻已经退出
    ExFreePoolWithTag(Work, RKG_DISP_POOL_TAG);
  }
  return Idle;
}

// =====================================================================================================================
// 窗口电源域的关与开；F1 与 F0 的执行（工作项，PASSIVE）
//
// Cluster 域的关电位要随 regdone（CFG_DONE）在下一个帧起点才生效，生效靠的是该域窗口所挂的视频端口的帧起点；开电立即
// 生效。CLUSTER1～3 的父域是 CLUSTER0（dispout_calc.h 的窗口电源域一节，依据 TRM 与瑞芯微内核）。因此：
//   * 关：只在报告了显示组件时、关停最后一个仍在出帧的口时，于关窗之后、写待机之前做（RkgDispPwrPdOffBeforeStandby，
//     显示器电源的关停步骤调它）。逐域判定（RkgDispCalcPwrPdOffPlan）：只关窗口挂在本口视频端口上的域，父域 CLUSTER0
//     另要求三个子域都已关或同在这一笔里关。要关的位一笔写进 SYS_PD_CTRL，与本口 CFG_DONE 经中断同步同一段发出，再轮询
//     这些位的状态为 1，最多 RKG_DISP_PD_POLL_US。不写的域各写一行 I（带归属的视频端口，同一域同一原因只写第一次）。
//     超时写一行 W（同一原因只写第一次），关电请求留着，待机仍然写；下一次开电先等它落定。PD_ESMART 不关。
//   * 开：点亮之前（RkgDispPwrEnsure、显示器电源的开启步骤，只在 PwrPdOff 为 1 时）、F0、停设备与 AXI 复位之后：先等
//     本驱动写过的关电落定（最多 RKG_DISP_PD_POLL_US），再按 CLUSTER0、1、2、3、ESMART 的次序逐位写 0（不看读回），
//     每位轮询状态位为 0，再等 5 µs（ESMART 上电的延迟）。
//   * F1：只核对、只记录。读回四个状态位，已关就记 F1；没关时写一行 I（同一原因只写第一次），不写寄存器：此时全部
//     端口已在待机，没有帧起点，写了也不生效。
//   * F0：做一遍"开"，再记 F0、置"在 F0"事件。
// Disp->Pwr.PwrPdOff = 1 期间（写关电位之前置，开电全部完成后清）窗口块的读写路径都跳过（RkgDispPwrWindowBlocked）。
// Disp->Pwr.PwrPdReq 是本驱动写过关电位、还没有重新打开的域（SYS_PD_CTRL 的位），开电之前按它等关电落定。
// 工作项持 Disp->Lock 执行（翻页、光标、颜色表与诊断读窗口都在这把锁下或经中断同步），不取 PwrLock：
// Active 只允许在 PASSIVE 调，持 PwrLock 的线程可能在回调里同步等到一次 F 状态请求，工作项再取它就会互相等待。
// 轮询超时时切换仍完成（不完成会让系统等一个永远不来的回调）。
// =====================================================================================================================

// PwrPdOffSeen 里整次结论以外的三类原因的位号（整次结论占 0～RKG_DISP_PDOFF_COUNT - 1）。
#define RKG_DISP_PWR_SEEN_OFF_TIMEOUT  (RKG_DISP_PDOFF_COUNT + 0u)   // 关电轮询超时
#define RKG_DISP_PWR_SEEN_SETTLE_FAIL  (RKG_DISP_PDOFF_COUNT + 1u)   // 关电位与 CFG_DONE 没能发出
#define RKG_DISP_PWR_SEEN_WAIT_OFF     (RKG_DISP_PDOFF_COUNT + 2u)   // 开电之前等关电落定超时

// 电源域的英文名（日志用）。
static PCSTR
RkgDispPwrDomainName (ULONG Domain)
{
  switch (Domain) {
    case RKG_DISP_PD_DOMAIN_CLUSTER0:
      return "cluster 0";
    case RKG_DISP_PD_DOMAIN_CLUSTER1:
      return "cluster 1";
    case RKG_DISP_PD_DOMAIN_CLUSTER2:
      return "cluster 2";
    case RKG_DISP_PD_DOMAIN_CLUSTER3:
      return "cluster 3";
    case RKG_DISP_PD_DOMAIN_ESMART:
      return "esmart";
    default:
      return "unknown domain";
  }
}

// 等 SYS_STATUS0 & Mask 全为 1（Want = 1，已关）或全为 0（Want = 0，已上电），最多 RKG_DISP_PD_POLL_US 微秒。*Polls 回
// 轮询次数，*Last 回最后一次读回。只读 SYS_STATUS0（系统寄存器块，不在窗口电源域里）。头 1 ms 每 10 µs 读一次（上电
// 通常在这段里完成）；之后 PASSIVE 上每 1 ms 睡一次（关电要等一个帧起点，十几毫秒），高于 PASSIVE 时继续忙等。
static BOOLEAN
RkgDispPwrPdPoll (_In_ PRKG_DISP Disp, _In_ uint32_t Mask, _In_ uint32_t Want, _Out_ ULONG *Polls, _Out_ ULONG *Last)
{
  ULONG64 Start = KeQueryInterruptTime();
  ULONG64 Age;
  ULONG   V = 0;
  ULONG   Count = 0;

  for (;;) {
    V = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0);
    Count++;
    if ((V & Mask) == ((Want != 0u) ? Mask : 0u)) {
      *Polls = Count;
      *Last = V;
      return TRUE;
    }
    Age = KeQueryInterruptTime() - Start;
    if (Age >= (ULONG64)RKG_DISP_PD_POLL_US * 10u) {
      *Polls = Count;
      *Last = V;
      return FALSE;
    }
    if (Age >= 10000u && KeGetCurrentIrql() == PASSIVE_LEVEL) {
      GpuSleepMs(1);
    } else {
      KeStallExecutionProcessor(10);
    }
  }
}

// 开电。先等 PwrPdReq 里的域关电落定（状态位为 1，最多 RKG_DISP_PD_POLL_US；超时写一行 W，同一原因只写第一次，仍继续），
// 与瑞芯微内核 vop2_power_domain_on 先 vop2_wait_power_domain_off 相同；再按 RkgDispCalcPwrPdOnWrites 的五笔逐位写 0、
// 每位轮询状态位为 0，最后等 PD_ESMART 的上电延迟。不看读回、不跳过。全部到位时清 PwrPdOff；有一位超时则把 PwrPdOff
// 置 1（AXI 复位之后进门时可能是 0）：之后的窗口块路径按它跳过，下一次点亮之前再开一遍。每一位只在第一次超时写一行 E，
// 此后只计数。PwrPdReq 清 0：五笔都写过 0，不再有本驱动写出、待落定的关电请求。回超时的位数。
// 调用方持 Disp->Lock，PASSIVE。
static ULONG
RkgDispPwrPdOn (_Inout_ PRKG_DISP Disp)
{
  RKG_DISP_PD_WRITE W[RKG_DISP_PD_ON_WRITES];
  uint32_t          N;
  uint32_t          I;
  uint32_t          Req;
  ULONG             Polls = 0ul;
  ULONG             Last = 0ul;
  ULONG             Timeouts = 0ul;

  Req = (uint32_t)InterlockedCompareExchange(&Disp->Pwr.PwrPdReq, 0, 0) & RKG_DISP_PD_CLUSTER_MASK;
  if (Req != 0u && !RkgDispPwrPdPoll(Disp, Req << RKG_DISP_PD_STATUS_BASE, 1u, &Polls, &Last) &&
      !InterlockedBitTestAndSet(&Disp->Pwr.PwrPdOffSeen, (LONG)RKG_DISP_PWR_SEEN_WAIT_OFF)) {
    GpuLog('W', "disp.pwr: power on: the power down written for domains 0x%02lx did not take effect within %lu us "
           "(SYS_PD_CTRL 0x%08lx, SYS_STATUS0 0x%08lx, %lu poll(s)): the domains are written on anyway (this reason is "
           "logged once)", (ULONG)Req, (ULONG)RKG_DISP_PD_POLL_US,
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL), Last, Polls);
  }
  N = RkgDispCalcPwrPdOnWrites((uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL), W);
  for (I = 0u; I < N; I++) {
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL, W[I].Value);
    if (!RkgDispPwrPdPoll(Disp, W[I].StatusBit, 0u, &Polls, &Last)) {
      InterlockedIncrement(&Disp->Pwr.PwrPollTimeouts);
      Timeouts++;
      if (!InterlockedBitTestAndSet(&Disp->Pwr.PwrOnTimeoutSeen, (LONG)W[I].Domain)) {
        GpuLog('E', "disp.pwr: %s: SYS_STATUS0 bit 0x%08lx did not become 0 after %lu poll(s) (SYS_PD_CTRL 0x%08lx, "
               "SYS_STATUS0 0x%08lx, written 0x%08lx): the next domain is written anyway (logged once per domain, "
               "later timeouts are counted)", RkgDispPwrDomainName(W[I].Domain), W[I].StatusBit, Polls,
               (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL), Last, W[I].Value);
      }
    }
  }
  KeStallExecutionProcessor(RKG_DISP_PD_ON_DELAY_US);   // PD_ESMART 上电的延迟
  InterlockedExchange(&Disp->Pwr.PwrPdReq, 0);
  InterlockedExchange(&Disp->Pwr.PwrPdOff, (Timeouts == 0ul) ? 0 : 1);
  return Timeouts;
}

// 打开五个窗口电源域并写一行结论；不改 F 状态的记录（PwrFState、F0 事件与计数）。点亮之前、停设备与 AXI 复位之后用：
// 复位把 SYS_PD_CTRL 恢复为缺省的关。回轮询超时的位数（0 = 全部上电）。调用方持 Disp->Lock，PASSIVE。
ULONG
RkgDispPwrDomainsOn (_Inout_ PRKG_DISP Disp, _In_ PCSTR Why)
{
  ULONG   Before;
  ULONG   Timeouts;
  ULONG64 Start = KeQueryInterruptTime();

  Why = (Why != NULL) ? Why : "power on";
  Before = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL);
  Timeouts = RkgDispPwrPdOn(Disp);
  GpuLog((Timeouts == 0ul) ? 'I' : 'W', "disp.pwr: %s: window power domains on in %lu us (the F state record is not "
         "changed): SYS_PD_CTRL 0x%08lx -> 0x%08lx, SYS_STATUS0 0x%08lx, %lu poll timeout(s)", Why,
         (ULONG)((KeQueryInterruptTime() - Start) / 10u), Before,
         (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL),
         (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0), Timeouts);
  return Timeouts;
}

// 点亮之前：PwrPdOff 为 1（关停时随帧关掉了 Cluster 域，或开电没有全部到位）时借一次 Disp->Lock 打开；为 0 时一笔不写。
// 调用方不持 Disp->Lock，PASSIVE。
static VOID
RkgDispPwrLightUpOn (_In_opt_ PRKG_DISP Disp, _In_ PCSTR Why)
{
  if (Disp == NULL || Disp->Vop2 == NULL || InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0) == 0) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  if (InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0) != 0) {
    (VOID)RkgDispPwrDomainsOn(Disp, Why);
  }
  RkgLockRelease(&Disp->Lock);
}

// 点亮之前（显示器电源的开启步骤，调用方已持 Disp->Lock）：同 RkgDispPwrLightUpOn。
VOID
RkgDispPwrPortOnLocked (_Inout_ PRKG_DISP Disp, _In_ PCSTR Why)
{
  RkgLockAssertHeldUnless(Disp == NULL, &Disp->Lock);
  if (Disp != NULL && Disp->Vop2 != NULL && InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0) != 0) {
    (VOID)RkgDispPwrDomainsOn(Disp, Why);
  }
}

// 读回 WIN_EN 为 1 的 Cluster 窗口（bit0～3 = Cluster0～3）。只读状态位为 0 的域里的窗口（读关着的 Cluster 块会使
// 整机停止响应）；父域 Cluster0 关着时一个都不读。
static uint32_t
RkgDispPwrClusterWinOn (_In_ PRKG_DISP Disp, _In_ ULONG Status)
{
  static const ULONG Win[RKG_DISP_PD_CLUSTERS] = { RKG_DISP_WIN_CLUSTER0, RKG_DISP_WIN_CLUSTER1, RKG_DISP_WIN_CLUSTER2,
                                                   RKG_DISP_WIN_CLUSTER3 };
  uint32_t           On = 0u;
  uint32_t           MstOff;
  uint32_t           CtrlOff;
  ULONG              C;
  ULONG              K;

  if ((Status & (1ul << RKG_DISP_PD_STATUS_BASE)) != 0u) {
    return 0u;
  }
  for (C = 0ul; C < RKG_DISP_PD_CLUSTERS; C++) {
    if ((Status & (1ul << (RKG_DISP_PD_STATUS_BASE + C))) != 0u) {
      continue;
    }
    for (K = 0ul; K < RKG_DISP_LAYER_WIN_COUNT; K++) {
      if (RkgDispLayerWin[K].Id != Win[C] || RkgDispCalcMpoWinRegs(RkgDispLayerWin[K].Id, &MstOff, &CtrlOff) == 0u) {
        continue;
      }
      if ((RkgDispVop2ReadReg(Disp, RkgDispLayerWin[K].Offset + CtrlOff) & RKG_DISP_LAYER_WIN_EN) != 0u) {
        On |= 1u << C;
      }
    }
  }
  return On;
}

// 关停一个口时，在关窗之后、写待机之前关 Cluster 域（只在报告了显示组件、它是最后一个仍在出帧的口时，且只关窗口挂在
// 本口视频端口上的域）。Frames = 调用方判定本口此刻在出帧（第一个口另核像素时钟）。判定与次序由
// RkgDispCalcPwrPdOffPlan 给出。没有报告组件时一笔不写、一行不写（与没有本功能时相同）；其余不写的原因：整次的各只写
// 第一次一行 I，逐域的按（域、原因）各只写第一次一行 I。关电位与 CFG_DONE 没能发出时写一行原因、不轮询，PwrPdOff 与
// PwrPdReq 还原为进门时的值。轮询超时写一行 W（同一原因只写第一次，之后只计数），关电请求留着，不影响调用方随后写待机。
// 调用方持 Disp->Lock，PASSIVE。
VOID
RkgDispPwrPdOffBeforeStandby (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Frames)
{
  RKG_DISP_PD_OFF_STATE In;
  RKG_DISP_PD_OFF_PLAN  Plan;
  RKG_DISP_WIN_WRITE    W;
  RKG_DISP_VOP2_SETTLE  S;
  ULONG                 Vp;
  ULONG                 K;
  ULONG                 Polls = 0ul;
  ULONG                 Last = 0ul;
  ULONG64               Start;
  uint32_t              I;
  LONG                  PrevOff;
  LONG                  PrevReq;
  BOOLEAN               Off = TRUE;
  BOOLEAN               Sent = TRUE;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(&S, sizeof(S));
  In.Reported = (Disp->Pwr.PwrComp != (ULONG)RKG_RTPM_INDEX_NONE) ? 1u : 0u;
  if (In.Reported == 0u) {
    return;                                   // DisplayRtpm 不是 1：不读也不写电源域，与没有本功能时相同
  }
  Vp = RkgDispPortHw[Port].Vp;
  In.Vp = (uint32_t)Vp;
  In.PdCtrl = (uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL);
  In.Status = (uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0);
  In.PortSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  In.PortLive = (Frames && (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)) & RKG_DISP_VOP2_VP_STANDBY) == 0u)
                    ? 1u : 0u;
  // 其余报告了的视频端口（另一个口；目标 2 的 VP0）：读回不在待机就算在出帧
  for (K = 0ul; K < RKG_DISP_PORT_COUNT; K++) {
    if (K != Port && (Disp->PortMask & RKG_DISP_PORT_BIT(K)) != 0 &&
        (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[K].Vp)) & RKG_DISP_VOP2_VP_STANDBY) == 0u) {
      In.OtherLive = 1u;
    }
  }
  if ((Disp->PortMask & RKG_DISP_TGT_BIT_DP) != 0 && Vp != RKG_DISP_VP0 &&
      (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0)) & RKG_DISP_VOP2_VP_STANDBY) == 0u) {
    In.OtherLive = 1u;
  }
  In.ClusterWinOn = RkgDispPwrClusterWinOn(Disp, In.Status);
  (VOID)RkgDispCalcPwrPdOffPlan(&In, &Plan);
  if (Plan.Action == RKG_DISP_PDOFF_NO_FRAME || Plan.Action == RKG_DISP_PDOFF_OTHER_LIVE) {
    if (!InterlockedBitTestAndSet(&Disp->Pwr.PwrPdOffSeen, (LONG)Plan.Action)) {
      GpuLog('I', "disp.pwr: port %lu power off: no cluster power domain is switched off before the standby: %s "
             "(SYS_PD_CTRL 0x%08lx, SYS_STATUS0 0x%08lx, vp%lu outputting %lu, another port outputting %lu; this reason "
             "is logged once)", Port, RkgDispCalcPwrPdOffName(Plan.Action), (ULONG)In.PdCtrl, (ULONG)In.Status, Vp,
             (ULONG)In.PortLive, (ULONG)In.OtherLive);
    }
    return;
  }
  // 逐域：留着的域按（域、原因）各写第一次一行 I，带归属的视频端口
  for (K = 0ul; K < RKG_DISP_PD_CLUSTERS; K++) {
    if (Plan.Why[K] == RKG_DISP_PDOFF_WRITE || Plan.Why[K] == RKG_DISP_PDOFF_ALREADY) {
      continue;
    }
    if (Plan.Why[K] < 8u && !InterlockedBitTestAndSet(&Disp->Pwr.PwrPdDomSeen, (LONG)(Plan.Why[K] * 4u + K))) {
      GpuLog('I', "disp.pwr: port %lu power off: %s is left on: %s (window attached to vp%lu, this port is vp%lu; "
             "SYS_PD_CTRL 0x%08lx, SYS_STATUS0 0x%08lx, OVL_PORT_SEL last written 0x%08lx, cluster windows enabled "
             "0x%lx; this reason is logged once for this domain)", Port, RkgDispPwrDomainName(K),
             RkgDispCalcPwrPdOffName(Plan.Why[K]), (ULONG)Plan.Owner[K], Vp, (ULONG)In.PdCtrl, (ULONG)In.Status,
             (ULONG)In.PortSel, (ULONG)In.ClusterWinOn);
    }
  }
  if (Plan.Action != RKG_DISP_PDOFF_WRITE) {
    if (Plan.Action == RKG_DISP_PDOFF_ALREADY) {
      InterlockedExchange(&Disp->Pwr.PwrPdOff, 1);
    } else if ((In.Status & RKG_DISP_PD_CLUSTER_STAT) != 0u) {
      InterlockedExchange(&Disp->Pwr.PwrPdOff, 1);   // 已有域关着（以前留下的）：窗口块照样不读写
    }
    return;
  }
  PrevOff = InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0);
  PrevReq = InterlockedCompareExchange(&Disp->Pwr.PwrPdReq, 0, 0);
  Start = KeQueryInterruptTime();
  W.Off = RKG_DISP_VOP2_SYS_PD_CTRL;
  W.Mask = RKG_DISP_LAYER_ANY;
  W.Val = Plan.Value;
  for (I = 0u; I < Plan.N && Sent; I++) {
    switch (Plan.Steps[I]) {
      case RKG_DISP_PDOFF_STEP_WRITE:
        // 从这一刻起窗口块不读写：关电在本口下一个帧起点生效
        InterlockedExchange(&Disp->Pwr.PwrPdOff, 1);
        InterlockedOr(&Disp->Pwr.PwrPdReq, (LONG)Plan.OffMask);
        break;
      case RKG_DISP_PDOFF_STEP_CFGDONE:
        // 写 SYS_PD_CTRL 与本口 CFG_DONE 经中断同步同一段发出（与翻页串行）；生效由下一步的状态位判
        Sent = RkgDispVop2Settle(Disp, Port, &W, 1u, RKG_DISP_SETTLE_NOWAIT, 0u, NULL, NULL, &S);
        break;
      case RKG_DISP_PDOFF_STEP_POLL:
        Off = RkgDispPwrPdPoll(Disp, Plan.StatusMask, 1u, &Polls, &Last);
        break;
      default:
        break;                                    // 待机由调用方随后写
    }
  }
  if (!Sent) {
    InterlockedExchange(&Disp->Pwr.PwrPdOff, PrevOff);
    InterlockedExchange(&Disp->Pwr.PwrPdReq, PrevReq);
    if (!InterlockedBitTestAndSet(&Disp->Pwr.PwrPdOffSeen, (LONG)RKG_DISP_PWR_SEEN_SETTLE_FAIL)) {
      GpuLog('W', "disp.pwr: port %lu power off: the power down 0x%08lx (domains 0x%02lx) with the port cfg_done could not "
             "be sent (vop2 mapped %lu, bad writes %lu): not polled, the domains are treated as on (PwrPdOff %ld; this "
             "reason is logged once)", Port, Plan.Value, (ULONG)Plan.OffMask, (Disp->Vop2 != NULL) ? 1ul : 0ul,
             (ULONG)S.Bad, PrevOff);
    }
    return;
  }
  if (Off) {
    GpuLog('I', "disp.pwr: port %lu power off: cluster power domains 0x%02lx off before the standby in %lu us "
           "(SYS_PD_CTRL 0x%08lx -> 0x%08lx with the port cfg_done of vp%lu, SYS_STATUS0 0x%08lx, %lu poll(s))", Port,
           (ULONG)Plan.OffMask, (ULONG)((KeQueryInterruptTime() - Start) / 10u), (ULONG)In.PdCtrl,
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL), Vp, Last, Polls);
    return;
  }
  InterlockedIncrement(&Disp->Pwr.PwrPollTimeouts);
  if (!InterlockedBitTestAndSet(&Disp->Pwr.PwrPdOffSeen, (LONG)RKG_DISP_PWR_SEEN_OFF_TIMEOUT)) {
    GpuLog('W', "disp.pwr: port %lu power off: cluster power domains 0x%02lx did not switch off within %lu us after the "
           "port cfg_done of vp%lu (SYS_PD_CTRL 0x%08lx, written 0x%08lx, SYS_STATUS0 0x%08lx, want 0x%04lx, %lu poll(s), "
           "OVL_PORT_SEL last written 0x%08lx): the request is left as written and the standby is written; the next "
           "power on waits for it first (this reason is logged once, later timeouts are counted)", Port,
           (ULONG)Plan.OffMask, (ULONG)RKG_DISP_PD_POLL_US, Vp,
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL), Plan.Value, Last, (ULONG)Plan.StatusMask, Polls,
           (ULONG)In.PortSel);
  }
}

// 按系统请求的 F 状态做一次切换。调用方持 Disp->Lock、已收到 STARTED、未 STOPPED；Disp->Pwr.PwrFState 是这次的目标。
static VOID
RkgDispPwrSwitch (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _In_ ULONG FState)
{
  LONG     Old = InterlockedCompareExchange(&Disp->Pwr.PwrFApplied, 0, 0);
  ULONG64  Start = KeQueryInterruptTime();
  ULONG    Ctrl;
  ULONG    Status;
  ULONG    Timeouts;
  uint32_t Verdict;

  UNREFERENCED_PARAMETER(Dev);
  if (FState == RKG_RTPM_F1) {
    // 只核对、只记录：全部端口已在待机，没有帧起点，写关电位也不会生效。事件保持清：下一次点亮取引用之后等 F0 的完成。
    Ctrl = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL);
    Status = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0);
    Verdict = RkgDispCalcPwrF1Verdict((uint32_t)Status);
    KeClearEvent(&Disp->Pwr.PwrF0Event);
    InterlockedExchange(&Disp->Pwr.PwrFState, (LONG)RKG_RTPM_F1);
    InterlockedExchange(&Disp->Pwr.PwrFApplied, (LONG)RKG_RTPM_F1);
    InterlockedIncrement(&Disp->Pwr.PwrF1Count);
    if (Verdict == RKG_DISP_PWRF1_OFF) {
      GpuLog('I', "disp.pwr: F%ld -> F%lu done: %s (switched off with the last port before its standby; SYS_PD_CTRL "
             "0x%08lx, SYS_STATUS0 0x%08lx), nothing is written", Old, FState, RkgDispCalcPwrF1VerdictName(Verdict),
             Ctrl, Status);
    } else if (Verdict < 32u && !InterlockedBitTestAndSet(&Disp->Pwr.PwrF1OnSeen, (LONG)Verdict)) {
      GpuLog('I', "disp.pwr: F%ld -> F%lu done: %s (SYS_PD_CTRL 0x%08lx, SYS_STATUS0 0x%08lx, PwrPdOff %ld): nothing is "
             "written, a power down only takes effect on a frame start of an outputting video port and every port is "
             "in standby (this reason is logged once)", Old, FState, RkgDispCalcPwrF1VerdictName(Verdict), Ctrl,
             Status, InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0));
    }
    return;
  }
  // F0：不看读回，五个域一律写 0 再记 F0。没有到位的位已各写一行 E，PwrPdOff 置 1，点亮之前再开一次。
  Timeouts = RkgDispPwrPdOn(Disp);
  InterlockedExchange(&Disp->Pwr.PwrFState, (LONG)RKG_RTPM_F0);
  InterlockedExchange(&Disp->Pwr.PwrFApplied, (LONG)RKG_RTPM_F0);
  InterlockedIncrement(&Disp->Pwr.PwrF0Count);
  KeSetEvent(&Disp->Pwr.PwrF0Event, IO_NO_INCREMENT, FALSE);
  GpuLog('I', "disp.pwr: F%ld -> F%lu done in %lu us (SYS_PD_CTRL 0x%08lx, SYS_STATUS0 0x%08lx, %lu poll timeout(s))",
         Old, FState, (ULONG)((KeQueryInterruptTime() - Start) / 10u),
         (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL),
         (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0), Timeouts);
}

// 调一次完成回调（不持任何驱动锁）。
static VOID
RkgDispPwrComplete (_In_ PGPU_DEVICE Dev, _In_ ULONG K)
{
  if (Dev != NULL && K != (ULONG)RKG_RTPM_INDEX_NONE && Dev->Iface.DxgkCbCompleteFStateTransition != NULL &&
      Dev->DxgkDeviceHandle != NULL) {
    Dev->Iface.DxgkCbCompleteFStateTransition(Dev->DxgkDeviceHandle, (UINT)K);
  }
}

// 取走一笔还没调完成回调的请求并完成它：计数与完成用比较交换配对，工作项与停设备的收尾同时取时同一笔只被一方取走，
// 请求数与完成回调数因此相等（刚排进来的那一笔由排队的一方再判一次"停止中"，见 RkgDispPwrFState）。没有待完成的请求
// 时返回 FALSE。PASSIVE 与 DISPATCH 都可调（只读原子量）。
static BOOLEAN
RkgDispPwrCompleteOne (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp)
{
  LONG N;

  for (;;) {
    N = InterlockedCompareExchange(&Disp->Pwr.PwrPending, 0, 0);
    if (N <= 0) {
      return FALSE;
    }
    if (InterlockedCompareExchange(&Disp->Pwr.PwrPending, N - 1, N) == N) {
      break;
    }
  }
  RkgDispPwrComplete(Dev, Disp->Pwr.PwrComp);
  return TRUE;
}

// 工作项（PASSIVE）：第一句核对"停止中"；之后持 Disp->Lock 按目标 F 状态切换，放锁再调完成回调。收尾在 PwrWorkLock
// 里做：停止中就把余下的请求补完成、清"已排队"（最后一步）；不在停止中则收尾时又排进来的请求再排一次。每一笔请求恰好
// 一次完成回调：停设备把工作项打断时也补一次，排队期间合并进来的请求由收尾各补一次，都不写寄存器。
_Function_class_(IO_WORKITEM_ROUTINE_EX)
static VOID
RkgDispPwrWorkRoutine (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_DISP  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  PIO_WORKITEM Work = NULL;
  ULONG      Target = (ULONG)RKG_RTPM_F0;
  BOOLEAN    Queue = FALSE;
  BOOLEAN    Ran = FALSE;
  KIRQL      Irql;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(IoWorkItem);
  if (Disp == NULL || Disp->Pwr.PwrComp == (ULONG)RKG_RTPM_INDEX_NONE) {
    return;                                       // 没有报告组件：没有请求可完成
  }
  if (InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0) == 0) {
    Target = (ULONG)InterlockedCompareExchange(&Disp->Pwr.PwrFState, 0, 0);
    RkgLockAcquire(&Disp->Lock);
    if (InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0) == 0) {
      RkgDispPwrSwitch(Dev, Disp, (Target == RKG_RTPM_F1) ? RKG_RTPM_F1 : RKG_RTPM_F0);
      Ran = TRUE;
    }
    RkgLockRelease(&Disp->Lock);
  }
  if (!Ran) {
    GpuLog('W', "disp.pwr: F%lu: the device is stopping, the transition completes without touching the hardware "
           "(PwrStopping %ld, SYS_PD_CTRL 0x%08lx)", Target,
           InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0),
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL));
  }
  (VOID)RkgDispPwrCompleteOne(Dev, Disp);         // 这一笔（或别的哪一笔，计数相同）恰好一次完成回调
  // 收尾：清"已排队"是例程的最后一步。停下时先把余下的请求补完成（完成回调不得在自旋锁里），再回锁内定收尾；
  // 停止中到达的请求看到"停止中"自己完成，不靠这里。例程退出后不再访问 Disp，停设备的一方因此在锁内读到 0 之后可以释放。
  for (;;) {
    Queue = FALSE;
    Work = NULL;
    KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
    if (InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0) != 0) {
      InterlockedExchange(&Disp->Pwr.PwrRequeue, 0);
      if (InterlockedCompareExchange(&Disp->Pwr.PwrPending, 0, 0) != 0) {
        KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
        // 排队期间合并进来的请求不会再排一次：余下的每一笔在这里各补一次完成回调，系统不会等一个不来的回调。
        for (;;) {
          if (!RkgDispPwrCompleteOne(Dev, Disp)) {
            break;
          }
        }
        continue;                               // 余下的都完成了：回锁内再判一次
      }
      // 余下的请求为 0，且此后到达的请求看到"停止中"会自己完成：清"已排队"之后例程不再使用工作项。
      InterlockedExchange(&Disp->Pwr.PwrQueued, 0);
      KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
      break;
    }
    // 不在停止中：收尾时又排进来的请求就再排一次，没有就清"已排队"。两件事与判断在同一段临界区里。
    if (Disp->Pwr.PwrWork != NULL && InterlockedCompareExchange(&Disp->Pwr.PwrRequeue, 0, 0) != 0) {
      InterlockedExchange(&Disp->Pwr.PwrRequeue, 0);
      InterlockedExchange(&Disp->Pwr.PwrQueued, 1);   // 保持 1：下面在锁外排给同一个工作项
      Work = Disp->Pwr.PwrWork;
      Queue = TRUE;
    } else {
      InterlockedExchange(&Disp->Pwr.PwrQueued, 0);
    }
    KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
    break;
  }
  if (Queue) {
    IoQueueWorkItemEx(Work, RkgDispPwrWorkRoutine, DelayedWorkQueue, Dev);
  }
}

// 工作项按需分配。已经有时直接返回。分配在锁外做（可能要睡），装指针在
// PwrWorkLock 里判空：两个调用方各分配一份时先装上的那一份留下，后到的一方释放自己那一份，不会泄漏，也不会
// 返回一个已被停设备释放的指针。分配失败或驱动对象没有登记时写一行 W（同一原因只写第一次），之后的 F 状态请求同步
// 完成、不写寄存器。分配走 ExAllocatePool2 加 IoInitializeWorkItem（两者都不高于 DISPATCH），IoObject 是本驱动的驱动
// 对象：工作项在排队或正在执行时系统为它保持一份引用，例程返回之前本驱动映像不会被卸载；ACPI 的物理设备对象不行。
// 不阻塞，任何 IRQL 都能走到返回已分配的那一支。
static PIO_WORKITEM
RkgDispPwrWorkEnsure (_Inout_ PRKG_DISP Disp)
{
  PIO_WORKITEM   Work;
  PDRIVER_OBJECT Drv;
  PVOID          Prev;
  KIRQL          Irql;

  KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
  Work = Disp->Pwr.PwrWork;
  KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
  if (Work != NULL) {
    return Work;
  }
  Drv = RkgDriverObject();
  if (Drv == NULL) {
    if (InterlockedIncrement(&Disp->Pwr.PwrWorkFail) == 1) {
      GpuLog('W', "disp.pwr: no driver object registered by DriverEntry (RkgDriverObject() = NULL): no F state work "
             "item, the system requests complete without touching the hardware (the same reason is only counted after "
             "this)");
    }
    return NULL;
  }
  Work = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_DISP_POOL_TAG);
  if (Work != NULL) {
    IoInitializeWorkItem(Drv, Work);
    KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
    Prev = Disp->Pwr.PwrWork;
    if (Prev == NULL) {
      Disp->Pwr.PwrWork = Work;
      Prev = Work;
    }
    KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
    if (Prev != Work) {
      IoUninitializeWorkItem(Work);             // 另一次调用先装上了：这一份没有人用，当场释放
      ExFreePoolWithTag(Work, RKG_DISP_POOL_TAG);
    }
    return (PIO_WORKITEM)Prev;
  }
  if (InterlockedIncrement(&Disp->Pwr.PwrWorkFail) == 1) {
    GpuLog('W', "disp.pwr: the F state work item could not be allocated (driver object %p): the system requests complete "
           "without touching the hardware (the same reason is only counted after this)", (PVOID)Drv);
  }
  return NULL;
}

// 系统请求显示组件进某个 F 状态：记下目标状态并排工作项（不在调用方线程里写寄存器）；完成回调由工作项在放锁之后调，
// 每次请求恰好一次。不能排时（组件没报告、设备停止中、工作项分配失败）同步完成并写原因，不写寄存器。不高于 DISPATCH。
VOID
RkgDispPwrFState (_In_opt_ PGPU_DEVICE Dev, _In_ ULONG FState)
{
  PRKG_DISP    Disp = (Dev != NULL) ? Dev->Disp : NULL;
  PIO_WORKITEM Work = NULL;
  ULONG        K = (Dev != NULL) ? Dev->RtpmHub.DispComp : (ULONG)RKG_RTPM_INDEX_NONE;
  BOOLEAN      Queue = FALSE;
  KIRQL        Irql;

  if (Disp == NULL || K == (ULONG)RKG_RTPM_INDEX_NONE || Disp->Pwr.PwrComp == RKG_RTPM_INDEX_NONE) {
    // 系统不应请求一个没报告的组件；真到了这里仍完成一次，免得电源框架等一个永远不来的回调
    GpuLog('W', "disp.pwr: F%lu requested on device %p, but the display component is not reported (index 0x%lx): "
           "the request completes without touching the hardware", FState, Dev, K);
    RkgDispPwrComplete(Dev, K);
    return;
  }
  if (FState != RKG_RTPM_F1 && FState != RKG_RTPM_F0) {
    GpuLog('W', "disp.pwr: F%lu requested on component 0x%lx, but the display component has only F0 and F1: the request "
           "completes without touching the hardware", FState, Disp->Pwr.PwrComp);
    RkgDispPwrComplete(Dev, K);
    return;
  }
  InterlockedExchange(&Disp->Pwr.PwrFState, (LONG)FState);
  if (InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0) != 0) {
    GpuLog('W', "disp.pwr: F%lu requested while the device is stopping (PwrStopping %ld): the request completes without "
           "touching the hardware", FState, InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0));
    RkgDispPwrComplete(Dev, K);
    return;
  }
  KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
  Work = Disp->Pwr.PwrWork;
  KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
  if (Work == NULL) {
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
      // 工作项还没分配而这次请求不在 PASSIVE：启动与 STARTED 两条路径在 PASSIVE 预分配工作项，请求路径上不分配池块，
      // 这一笔同步完成、不写寄存器
      GpuLog('W', "disp.pwr: F%lu requested at IRQL %u before the work item was allocated: the request completes without "
             "touching the hardware (the work item is allocated on the PASSIVE start path and at STARTED)", FState,
             (ULONG)KeGetCurrentIrql());
      RkgDispPwrComplete(Dev, K);
      return;
    }
    if (RkgDispPwrWorkEnsure(Disp) == NULL) {
      RkgDispPwrComplete(Dev, K);
      return;
    }
  }
  // 这一笔从现在起等一次完成回调。计数与"排队还是再排"在同一段临界区里定下：收尾同时发生时它已经被算进去，不会出现
  // 请求读到"已排队"、例程随即清 0 又读到"再排"为 0 就返回，留下这一笔无人排、无人完成。排放在锁外，指针在锁内取。
  KeAcquireSpinLock(&Disp->Pwr.PwrWorkLock, &Irql);
  InterlockedIncrement(&Disp->Pwr.PwrPending);
  if (InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0) != 0) {
    // "停止中"已经置起：不再排工作项，取走自己这一笔当场完成（不写寄存器）。余下的由工作项的收尾各补一次。
    KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
    (VOID)RkgDispPwrCompleteOne(Dev, Disp);
    GpuLog('W', "disp.pwr: F%lu requested while the device is stopping (PwrStopping %ld): the request completes without "
           "touching the hardware", FState, InterlockedCompareExchange(&Disp->Pwr.PwrStopping, 0, 0));
    return;
  }
  if (InterlockedCompareExchange(&Disp->Pwr.PwrQueued, 0, 0) == 0) {
    InterlockedExchange(&Disp->Pwr.PwrQueued, 1);     // 先记再排：收尾不会在记之前把它清成 0
    Work = Disp->Pwr.PwrWork;
    Queue = TRUE;
  } else {
    InterlockedExchange(&Disp->Pwr.PwrRequeue, 1);    // 正在排队或执行的那一次收尾时再排
  }
  KeReleaseSpinLock(&Disp->Pwr.PwrWorkLock, Irql);
  if (Queue) {
    IoQueueWorkItemEx(Work, RkgDispPwrWorkRoutine, DelayedWorkQueue, Dev);
  }
}

// 窗口块此刻能不能读写：Cluster 域关着或正在关开（PwrPdOff 为 1）时不能。What 是调用路径（RKG_DISP_PWR_SKIP_*）：
// 不能时返回 TRUE，同一类只在第一次写一行原因，之后只计数（拒绝要写原因，重复的只计数）。任意 IRQL（只读一个原子量；
// 写日志的那一步在 DIRQL 被丢弃）。
// PwrWinSkipSeen 的位号取类别掩码的最低位的序号：类别常量按掩码写（1、2、4…），位图只有 64 位，不能直接拿掩码当位号
// （0x40 会落到相邻字段上）。
static ULONG
RkgDispPwrSkipBit (_In_ ULONG What)
{
  ULONG Bit = 0;
  ULONG V = (What != 0ul) ? What : 1ul;

  while ((V & 1ul) == 0u) {
    V >>= 1;
    Bit++;
  }
  return Bit;
}

BOOLEAN
RkgDispPwrWindowBlocked (_In_ PRKG_DISP Disp, _In_ ULONG What)
{
  ULONG Bit;

  if (Disp == NULL || InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0) == 0) {
    return FALSE;
  }
  InterlockedIncrement(&Disp->Pwr.PwrWinSkips);
  Bit = RkgDispPwrSkipBit(What);
  // 只在 PASSIVE 写原因行并把这一类记成已写过：DIRQL 的 GpuLog 会被丢弃，那一次不占位，下一次 PASSIVE 的跳过再写。
  if (KeGetCurrentIrql() == PASSIVE_LEVEL && !InterlockedBitTestAndSet64(&Disp->Pwr.PwrWinSkipSeen, (LONG64)Bit)) {
    GpuLog('I', "disp.pwr: window block access skipped (%s): the cluster power domains are off or switching "
           "(SYS_PD_CTRL 0x%08lx, PwrPdOff 1); the caller keeps its records only (reason logged once per path, "
           "later skips counted)",
           (What == RKG_DISP_PWR_SKIP_CURSOR) ? "cursor" : (What == RKG_DISP_PWR_SKIP_COLOR) ? "color table" :
                                                   (What == RKG_DISP_PWR_SKIP_DIAG) ? "display state read" :
                                                   (What == RKG_DISP_PWR_SKIP_IRQ) ? "interrupt read-back" : "multi-plane",
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL));
  }
  return TRUE;
}

// 停机路径与 IOMMU 交还访问一个 Esmart 窗口块之前调。PwrPdOff 为 1 的两种来由同
// RkgDispPwrClusterDown：随最后一个口关停关了 Cluster 域（停设备随后开域），或开域轮询超时。后者里 PD_ESMART 可能没开
// 起来，而 SYS_STATUS0 的 bit15 由硬件给出、虚拟或真实硬件都不会因为写 SYS_PD_CTRL 立刻改（上电有延迟）：读块会使整机
// 停止响应，写也不做。只认 ESMART1～3：ESMART0 没有电源域，不受 bit15 管。
BOOLEAN
RkgDispPwrEsmartDown (_In_ PRKG_DISP Disp, _In_ ULONG Window, _In_z_ PCSTR Where)
{
  uint32_t Status;

  if (Disp == NULL || Disp->Vop2 == NULL || InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0) == 0) {
    return FALSE;
  }
  if (Window != RKG_DISP_WIN_ESMART1 && Window != RKG_DISP_WIN_ESMART2 && Window != RKG_DISP_WIN_ESMART3) {
    return FALSE;                             // ESMART0 没有电源域；其余窗口归 Cluster 那一份判
  }
  Status = RkgDispReadSysStatus0(Disp);
  if ((Status & (1ul << RKG_DISP_VOP2_ESMART_PD_STATUS_BIT)) == 0u) {
    return FALSE;                             // bit15 = 0：这个域已上电，仍然访问
  }
  InterlockedIncrement(&Disp->Pwr.PwrWinSkips);
  if (KeGetCurrentIrql() == PASSIVE_LEVEL &&
      !InterlockedBitTestAndSet64(&Disp->Pwr.PwrWinSkipSeen, (LONG64)RkgDispPwrSkipBit(RKG_DISP_PWR_SKIP_ESMART))) {
    GpuLog('E', "disp.pwr: window block access skipped (%s): window %lu (%s) is in PD_ESMART, which is off "
           "(SYS_STATUS0 0x%08lx bit15, SYS_PD_CTRL 0x%08lx, PwrPdOff 1); the ESMART1-3 registers are neither read nor "
           "written (reason logged once, later skips counted)", (Where != NULL) ? Where : "unknown", Window,
           RkgDispCalcMpoWinLabel((uint32_t)Window), (ULONG)Status,
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL));
  }
  return TRUE;
}

// 停机路径与快照写回访问一个 Cluster 窗口块之前调。PwrPdOff 为 1 的两种来由：显示组件
// 报告了、两个口都关停之后关了 Cluster 域（停设备随后开域）；或开域轮询超时（停设备开域超时之后 PwrPdOff 仍为 1）。
// 后者只有没开起来的那几个域关着，所以按 SYS_STATUS0 逐窗口判，开着的域仍然写回、交回。域关着的窗口不出画面：关域
// 之前已核 WIN_EN 为 0，开域超时时那个域本来就没开过。读关着的 Cluster 块会使整机停止响应，写也不做。
BOOLEAN
RkgDispPwrClusterDown (_In_ PRKG_DISP Disp, _In_ ULONG Window, _In_z_ PCSTR Where)
{
  uint32_t Status;
  uint32_t Power;

  if (Disp == NULL || Disp->Vop2 == NULL || InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0) == 0) {
    return FALSE;
  }
  if (RkgDispCalcMpoWinIsCluster((uint32_t)Window) == 0u) {
    return FALSE;
  }
  Status = RkgDispReadSysStatus0(Disp);
  Power = RkgDispCalcMpoClusterPower((uint32_t)Window, Status);
  if (Power == RKG_DISP_MPO_CL_PD_OK) {
    return FALSE;
  }
  InterlockedIncrement(&Disp->Pwr.PwrWinSkips);
  if (KeGetCurrentIrql() == PASSIVE_LEVEL &&
      !InterlockedBitTestAndSet64(&Disp->Pwr.PwrWinSkipSeen, (LONG64)RkgDispPwrSkipBit(RKG_DISP_PWR_SKIP_STOP))) {
    GpuLog('I', "disp.pwr: window block access skipped (stop and write back, %s): window %lu (%s) is in a power domain "
           "that is off (%s; SYS_STATUS0 0x%08lx, SYS_PD_CTRL 0x%08lx, PwrPdOff 1); the window does not scan, its "
           "registers are neither read nor written and it counts as closed (reason logged once, later skips counted)",
           (Where != NULL) ? Where : "unknown", Window, RkgDispCalcMpoWinLabel((uint32_t)Window),
           RkgDispCalcMpoClPowerName(Power), (ULONG)Status,
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL));
  }
  return TRUE;
}
