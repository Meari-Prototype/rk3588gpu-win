// altmode.c：插头方向、DP 交替模式的通知与 DP 状态——设 SBU 偏置、调组合 PHY、记状态、向 GPU 内核驱动发事件。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-CONN
//
// 本文件对应设计文档的 DPA-TC-CONN-ALT。UcmTcpciCx 完成 PD 协商并进入 DP 交替模式之后，把结果以通知的形式
// 发给本驱动（usbc/tcpci.c 转到这里）：进入、配置（引脚分配）、HPD 变化、输出开关、退出。
// 状态在 Alt 里，持 StateLock 读写；调组合 PHY 与写 GPIO 不持 StateLock。事件回调在持 EventLock 时调用，
// 注销回调因此能等到正在运行的回调返回；回调里不能调接口表的函数。
#include <ntddk.h>
#include <wdf.h>
#include <ntstrsafe.h>

#include "usbc.h"

// DisplayPort 的 SVID。其余 SVID 的进入与退出只写日志。
#define USBC_SVID_DISPLAYPORT 0xFF01u

// 向已登记的回调发一次事件。回调不带内容，收到后取状态快照。
void
UsbcAltNotify (USBC_DEVICE *Ctx)
{
  uint32_t index;

  WdfWaitLockAcquire(Ctx->EventLock, NULL);
  Ctx->Alt.Events++;
  for (index = 0; index < USBC_ALT_SUBSCRIBERS; index++) {
    if (Ctx->Alt.Subscribers[index].Callback != NULL) {
      Ctx->Alt.Subscribers[index].Callback(Ctx->Alt.Subscribers[index].Context);
    }
  }
  WdfWaitLockRelease(Ctx->EventLock);
}

// 收回 DP 授权。PhyLock 与 StateLock 同时持有（只允许这个嵌套方向）：先清 Phy.DpAllowed，再清
// Alt.DpConfigured；接口表的 DP 操作必须取 PhyLock，因此不会夹在两个清除之间继续使用旧授权。
static uint32_t
UsbcAltDpRevoke (USBC_DEVICE *Ctx)
{
  uint32_t generation;

  WdfWaitLockAcquire(Ctx->PhyLock, NULL);
  Ctx->Phy.DpAllowed = 0;
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  Ctx->Alt.DpConfigured = 0;
  Ctx->Alt.PinAssignment = USBC_PIN_ASSIGNMENT_NONE;
  Ctx->Alt.DpLanes = 0;
  Ctx->Alt.DpConfigGeneration++;
  generation = Ctx->Alt.DpConfigGeneration;
  WdfWaitLockRelease(Ctx->StateLock);
  WdfWaitLockRelease(Ctx->PhyLock);
  return generation;
}

// 提交配置并授予 DP 授权。状态更新与许可在同一个 PhyLock→StateLock 临界区完成；若拔出、退出或换方向的
// 收回已先完成，Attached 或 DpEntered 已为 0，这次迟到的配置不会重新置位，更不会重新放行。返回 1 表示
// 当前代已配置且许可为 1。
static uint32_t
UsbcAltDpCommitAuthorize (USBC_DEVICE *Ctx, uint32_t Generation, uint32_t PinAssignment, uint32_t Lanes,
                          uint32_t PhyOk)
{
  uint32_t committed = 0;

  WdfWaitLockAcquire(Ctx->PhyLock, NULL);
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  if (Ctx->Alt.DpConfigGeneration == Generation && Ctx->Alt.Attached != 0 && Ctx->Alt.DpEntered != 0) {
    Ctx->Alt.DpConfigured = (PhyOk != 0) ? 1u : 0u;
    Ctx->Alt.PinAssignment = PinAssignment;
    Ctx->Alt.DpLanes = (PhyOk != 0) ? Lanes : 0u;
    committed = PhyOk;
  } else {
    Ctx->Alt.DpConfigured = 0;
    Ctx->Alt.PinAssignment = USBC_PIN_ASSIGNMENT_NONE;
    Ctx->Alt.DpLanes = 0;
  }
  Ctx->Phy.DpAllowed = committed;
  WdfWaitLockRelease(Ctx->StateLock);
  WdfWaitLockRelease(Ctx->PhyLock);
  return committed;
}

// 状态快照。组合 PHY 的失败记录取自 Phy：这几个字段只在 PhyLock 之内改写，这里不加锁读，读到的是某一次
// 完整写入前后的值，用于诊断。
void
UsbcAltQueryState (USBC_DEVICE *Ctx, RK3588USBC_DP_STATE *State)
{
  RtlZeroMemory(State, sizeof(*State));
  State->Size = (uint32_t)sizeof(*State);
  State->Version = RK3588USBC_DP_STATE_VERSION;

  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  State->Available = (Ctx->Alt.Available != 0 && Ctx->PhyMapped != 0) ? 1u : 0u;
  State->Attached = Ctx->Alt.Attached;
  State->Orientation = Ctx->Alt.Orientation;
  State->DpEntered = Ctx->Alt.DpEntered;
  State->DpConfigured = Ctx->Alt.DpConfigured;
  State->PinAssignment = Ctx->Alt.PinAssignment;
  State->DpLanes = Ctx->Alt.DpLanes;
  State->HpdHigh = Ctx->Alt.HpdHigh;
  State->HpdSeq = Ctx->Alt.HpdSeq;
  State->IrqHpdSeq = Ctx->Alt.IrqHpdSeq;
  State->DisplayOut = Ctx->Alt.DisplayOut;
  WdfWaitLockRelease(Ctx->StateLock);

  // Phy 的三个失败字段按它自己的锁复制：先放 StateLock 再取 PhyLock，不与授权的 PhyLock → StateLock 方向
  // 形成嵌套。诊断快照可能是状态与失败记录前后相邻的两代，但每一代内部不会读到半改的一组字段。
  WdfWaitLockAcquire(Ctx->PhyLock, NULL);
  State->PhyFailed = Ctx->Phy.Failed;
  State->PhyLastStep = Ctx->Phy.FailStep;
  State->PhyLastValue = Ctx->Phy.FailValue;
  WdfWaitLockRelease(Ctx->PhyLock);
}

// 进入 D0：状态从头开始，接口可用。
void
UsbcAltStart (USBC_DEVICE *Ctx)
{
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  Ctx->Alt.Available = 1;
  Ctx->Alt.Attached = 0;
  Ctx->Alt.Orientation = USBC_ORIENTATION_NONE;
  Ctx->Alt.OrientationApplied = 0;
  Ctx->Alt.DpEntered = 0;
  Ctx->Alt.DpConfigured = 0;
  Ctx->Alt.PinAssignment = USBC_PIN_ASSIGNMENT_NONE;
  Ctx->Alt.DpLanes = 0;
  Ctx->Alt.HpdHigh = 0;
  Ctx->Alt.DisplayOut = 0;
  WdfWaitLockRelease(Ctx->StateLock);
  UsbcAltNotify(Ctx);
}

// 清掉 DP 的状态：HPD 写低，写低之前为高时序号加 1。返回 1 表示状态有变化。调用方持 StateLock。
static uint32_t
UsbcAltClearDpLocked (USBC_DEVICE *Ctx)
{
  USBC_ALT *alt = &Ctx->Alt;
  uint32_t changed = (alt->DpEntered | alt->DpConfigured | alt->HpdHigh | alt->DisplayOut) != 0 ? 1u : 0u;

  if (alt->HpdHigh != 0) {
    alt->HpdSeq++;
  }
  alt->DpEntered = 0;
  alt->DpConfigured = 0;
  alt->PinAssignment = USBC_PIN_ASSIGNMENT_NONE;
  alt->DpLanes = 0;
  alt->HpdHigh = 0;
  alt->DisplayOut = 0;
  return changed;
}

// 离开 D0：HPD 模拟位写低、两个 SBU 偏置写低，告诉 GPU 内核驱动连接器不可用。
void
UsbcAltStop (USBC_DEVICE *Ctx)
{
  // 设备停止时不再写结论：这一次接入由下一次启动重新检测。
  UsbcConnectStop(Ctx);
  UsbcAltDpRevoke(Ctx);
  UsbcPhySetHpd(Ctx, 0);
  (void)UsbcPhyLeaveDp(Ctx);
  (void)UsbcSbuSet(Ctx, 0, 0);

  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  Ctx->Alt.Available = 0;
  Ctx->Alt.Attached = 0;
  Ctx->Alt.Orientation = USBC_ORIENTATION_NONE;
  Ctx->Alt.OrientationApplied = 0;
  (void)UsbcAltClearDpLocked(Ctx);
  WdfWaitLockRelease(Ctx->StateLock);
  UsbcAltNotify(Ctx);
}

// 有对端、插头方向确定：写 SBU 偏置（正插 SBU1 低、SBU2 高，反插相反），组合 PHY 按方向切到"USB3 加 DP
// 2 通道"的缺省映射。系统在设方向与开 5V 两处都会走到这里。
// 跳过要三个条件都成立（UsbcAltOrientationMaySkip）：有对端、记下的方向就是这一次的方向、组合 PHY 已按这个
// 方向设成功。方向记下了而 PHY 失败时照样重做一遍——纯 USB3 设备没有 DP 配置这一步顺带重试，开 5V 之前这一次
// 是它唯一的恢复机会。
void
UsbcAltSetOrientation (USBC_DEVICE *Ctx, uint32_t ActiveCc)
{
  uint32_t orientation = (ActiveCc == USBC_CC_CC2) ? USBC_ORIENTATION_FLIP : USBC_ORIENTATION_NORMAL;
  uint32_t flip = (ActiveCc == USBC_CC_CC2) ? USBC_PHY_FLIP_FLIP : USBC_PHY_FLIP_NORMAL;
  uint32_t skip;
  NTSTATUS status;

  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  skip = (uint32_t)UsbcAltOrientationMaySkip(Ctx->Alt.Attached, Ctx->Alt.Orientation, orientation,
                                             Ctx->Alt.OrientationApplied);
  WdfWaitLockRelease(Ctx->StateLock);
  if (skip != 0) {
    return;
  }

  (void)UsbcSbuSet(Ctx, (flip == USBC_PHY_FLIP_FLIP) ? 1u : 0u, (flip == USBC_PHY_FLIP_FLIP) ? 0u : 1u);
  // 换方向属于新的连接阶段：旧配置的授权不能在 PHY 重排通道之后继续存在。初次接上时这里本来就是 0。
  UsbcAltDpRevoke(Ctx);
  // 失败的原因由组合 PHY 写进日志；SuperSpeed 口保持关闭，USB2 仍可用，下一次设方向时再试。
  status = UsbcPhySetOrientation(Ctx, flip);

  // 方向与 PHY 的结果一起写：对端在、方向已知（供 GPU 内核驱动与诊断读），OrientationApplied 说明 PHY 是否
  // 已按这个方向初始化成功，它决定下一次调用跳过还是重设。
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  Ctx->Alt.Attached = 1;
  Ctx->Alt.Orientation = orientation;
  Ctx->Alt.OrientationApplied = NT_SUCCESS(status) ? 1u : 0u;
  WdfWaitLockRelease(Ctx->StateLock);
  UsbcLog(Ctx, "I alt: orientation %s (phy %s)", (flip == USBC_PHY_FLIP_FLIP) ? "flip" : "normal",
          NT_SUCCESS(status) ? "ok" : "failed");
  {
    uint32_t failStep = USBC_PHY_STEP_NONE;
    uint32_t failValue = 0;

    // 失败时把组合 PHY 记下的步号与读数一并交给接入结论；成功时不读，避免多取一次锁。
    if (!NT_SUCCESS(status)) {
      WdfWaitLockAcquire(Ctx->PhyLock, NULL);
      failStep = Ctx->Phy.FailStep;
      failValue = Ctx->Phy.FailValue;
      WdfWaitLockRelease(Ctx->PhyLock);
    }
    UsbcConnectOrientation(Ctx, NT_SUCCESS(status) ? 1u : 0u, failStep, failValue);
  }
  UsbcAltNotify(Ctx);
}

// 对端拔出：两个 SBU 偏置写低，HPD 模拟位写低，DP 状态清掉。组合 PHY 的映射保持：下一次以相同方向接上时
// 不必再关一次 SuperSpeed 口；只有停在 DP 4 通道时回到带 USB 的映射，否则下一个 USB3 设备没有通道。
void
UsbcAltDetach (USBC_DEVICE *Ctx)
{
  uint32_t wasAttached;

  // 结论先写：下面要清掉 DpConfigured 与 DisplayOut，清完之后就判不出这一次接入走到了哪一步。
  UsbcConnectDetach(Ctx);
  // 收回许可与清 DpConfigured 在同一段 PhyLock→StateLock 里完成：接口表的 DP 操作必须取 PhyLock，
  // 不会利用两个状态清理之间的窗口继续写 PHY，也不能被迟到的配置通知重新放行。
  UsbcAltDpRevoke(Ctx);
  (void)UsbcSbuSet(Ctx, 0, 0);
  UsbcPhySetHpd(Ctx, 0);
  (void)UsbcPhyLeaveDp(Ctx);

  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  wasAttached = Ctx->Alt.Attached;
  Ctx->Alt.Attached = 0;
  Ctx->Alt.Orientation = USBC_ORIENTATION_NONE;
  Ctx->Alt.OrientationApplied = 0;
  (void)UsbcAltClearDpLocked(Ctx);
  WdfWaitLockRelease(Ctx->StateLock);
  if (wasAttached != 0) {
    UsbcLog(Ctx, "I alt: detached");
  }
  UsbcAltNotify(Ctx);
}

// 已进入某个交替模式。DP：记下并发事件，组合 PHY 不动（等配置给出引脚分配）。
void
UsbcAltModeEntered (USBC_DEVICE *Ctx, uint32_t Svid, uint32_t Mode)
{
  if (Svid != USBC_SVID_DISPLAYPORT) {
    UsbcLog(Ctx, "I alt: mode entered (svid 0x%04X mode 0x%08X), not handled", Svid, Mode);
    return;
  }
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  Ctx->Alt.DpEntered = 1;
  WdfWaitLockRelease(Ctx->StateLock);
  UsbcLog(Ctx, "I alt: dp mode entered (mode 0x%08X)", Mode);
  UsbcAltNotify(Ctx);
}

// 已退出某个交替模式。DP：HPD 写低，组合 PHY 回到"USB3 加 DP 2 通道"，DP 状态清掉。
void
UsbcAltModeExited (USBC_DEVICE *Ctx, uint32_t Svid, uint32_t Mode)
{
  if (Svid != USBC_SVID_DISPLAYPORT) {
    UsbcLog(Ctx, "I alt: mode exited (svid 0x%04X mode 0x%08X), not handled", Svid, Mode);
    return;
  }
  UsbcAltDpRevoke(Ctx);
  UsbcPhySetHpd(Ctx, 0);
  (void)UsbcPhyLeaveDp(Ctx);

  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  (void)UsbcAltClearDpLocked(Ctx);
  WdfWaitLockRelease(Ctx->StateLock);
  UsbcLog(Ctx, "I alt: dp mode exited");
  UsbcAltNotify(Ctx);
}

// DP 已按某个引脚分配完成配置：C、E 切到 DP 4 通道（USB3 的 SuperSpeed 关闭，USB2 保留），D 保持 USB3 加
// DP 2 通道。引脚分配不支持时返回 STATUS_NOT_SUPPORTED；组合 PHY 切换失败时返回它的状态码，DP 记为未配置，
// GPU 内核驱动按断开处理。
NTSTATUS
UsbcAltDpConfigured (USBC_DEVICE *Ctx, uint32_t PinAssignment)
{
  uint32_t mode = UsbcPhyModeFromPinAssignment(PinAssignment);
  uint32_t lanes = (mode == USBC_PHY_MODE_DP4) ? 4u : 2u;
  uint32_t generation;
  NTSTATUS status;

  if (mode == USBC_PHY_MODE_NONE) {
    UsbcLog(Ctx, "E alt: dp configure rejected (pin assignment %u, the board supports C, D and E as dfp_d)",
            PinAssignment);
    return STATUS_NOT_SUPPORTED;
  }

  // 每次配置通知都是新的一代，包括 C 与 E 这类通道数相同的变化：先收回旧授权并清旧配置，
  // 切完 PHY 后在 StateLock 里置新配置，再按 PhyLock→StateLock 复核放行。没有"同通道数直接补许可"
  // 的快路径，拔出清理已经先收回许可时，迟到的通知不能把它重新置 1。C 与 E 在 PHY 上映射相同，
  // 因此状态变化仍发事件，硬件模式不必要时不会重新初始化（UsbcPhySetMode 自己判断）。
  generation = UsbcAltDpRevoke(Ctx);
  status = UsbcPhySetMode(Ctx, mode);

  (void)UsbcAltDpCommitAuthorize(Ctx, generation, PinAssignment, lanes, NT_SUCCESS(status) ? 1u : 0u);
  UsbcLog(Ctx, "I alt: dp configured (pin assignment %c, %u lanes, phy %s)", (char)('A' + PinAssignment - 1u),
          lanes, NT_SUCCESS(status) ? "ok" : "failed");
  UsbcAltNotify(Ctx);
  return status;
}

// HPD 变化：记电平，写 HPD 模拟位，序号加 1。HPD 为高期间又收到一次"高"时按一次 IRQ_HPD 计：系统的通知里
// 没有 IRQ_HPD 字段，重复的"高"是它唯一可能的表现。
void
UsbcAltHpd (USBC_DEVICE *Ctx, uint32_t HpdHigh)
{
  uint32_t high = (HpdHigh != 0) ? 1u : 0u;
  uint32_t irq = 0;

  UsbcPhySetHpd(Ctx, high);

  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  if (Ctx->Alt.HpdHigh != high) {
    Ctx->Alt.HpdHigh = high;
    Ctx->Alt.HpdSeq++;
  } else if (high != 0) {
    Ctx->Alt.IrqHpdSeq++;
    irq = 1;
  }
  WdfWaitLockRelease(Ctx->StateLock);
  // 次数在状态里，文本固定：同样的变化只占一行。
  if (irq != 0) {
    UsbcLog(Ctx, "I alt: hpd high repeated, counted as irq_hpd");
  } else {
    UsbcLog(Ctx, "I alt: hpd %s", (high != 0) ? "high" : "low");
  }
  UsbcAltNotify(Ctx);
}

// DP 输出开或关：只记录并发事件。
void
UsbcAltDisplayOut (USBC_DEVICE *Ctx, uint32_t On, uint32_t PinAssignment)
{
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  Ctx->Alt.DisplayOut = (On != 0) ? 1u : 0u;
  WdfWaitLockRelease(Ctx->StateLock);
  UsbcLog(Ctx, "I alt: display out %s (pin assignment %u)", (On != 0) ? "on" : "off", PinAssignment);
  UsbcConnectDisplayOut(Ctx, On);
  UsbcAltNotify(Ctx);
}

// ---- 接入结论 -------------------------------------------------------------------------------------------------------
// 每次接上写一行结论：CC 与方向、PD 合约、是否进入 DP 交替模式、从检测到结论的用时。判定在 usbc_calc.h 的
// UsbcConnectOutcome、UsbcConnectStep（主机单测用开发板读数核对），这里只取状态、记最近一次结论并写日志。
// 结论的时机：输出打开（ready）、拔出、期限到（期限常量见 usbc_calc.h）。之前不写，避免同一结论反复改写。
// 字段持 StateLock 读写与日志锁的顺序：先 StateLock，后 Log.Lock（与其余写日志的路径相同）。

static void UsbcConnectConclude (USBC_DEVICE *Ctx, uint32_t Detached);


// 一条结论的期限定时器：接上时装一次，写出结论时停。回调在 PASSIVE_LEVEL（要取 StateLock），
// 与退到轮询的定时器同一套配置。
static VOID
UsbcConnectTimerEvt (WDFTIMER Timer)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(WdfTimerGetParentObject(Timer));

  UsbcConnectConclude(ctx, 0);
}

NTSTATUS
UsbcConnectTimerCreate (WDFDEVICE Device, USBC_DEVICE *Ctx)
{
  WDF_TIMER_CONFIG config;
  WDF_OBJECT_ATTRIBUTES attributes;

  WDF_TIMER_CONFIG_INIT(&config, UsbcConnectTimerEvt);
  config.AutomaticSerialization = FALSE;
  WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
  attributes.ParentObject = Device;
  attributes.ExecutionLevel = WdfExecutionLevelPassive;
  return WdfTimerCreate(&config, &attributes, &Ctx->ConnectTimer);
}

// 距驱动加载的毫秒数，与日志行的 Ms 同一基准。
static uint32_t
UsbcConnectNowMs (USBC_DEVICE *Ctx)
{
  LONGLONG now = (LONGLONG)KeQueryInterruptTime();

  return (now > Ctx->Log.StartTime) ? (uint32_t)((now - Ctx->Log.StartTime) / 10000) : 0u;
}

static const char *
UsbcConnectOrientationName (uint32_t Orientation)
{
  if (Orientation == USBC_ORIENTATION_NORMAL) {
    return "normal";
  }
  if (Orientation == USBC_ORIENTATION_FLIP) {
    return "flip";
  }
  return "none";
}

static const char *
UsbcConnectStepName (uint32_t Step)
{
  switch (Step) {
  case USBC_CONNECT_STEP_ORIENTATION:
    return "phy orientation failed";
  case USBC_CONNECT_STEP_DP_CONFIGURE:
    return "dp configure failed";
  case USBC_CONNECT_STEP_DP_ENTER:
    return "dp alt mode not entered";
  case USBC_CONNECT_STEP_DETACHED:
    return "detached before the conclusion";
  default:
    return "none";
  }
}

static const char *
UsbcConnectPhyStepName (uint32_t Step)
{
  switch (Step) {
  case USBC_PHY_STEP_MAP:
    return "map";
  case USBC_PHY_STEP_CLOCK:
    return "clock-gate";
  case USBC_PHY_STEP_LCPLL:
    return "lcpll";
  case USBC_PHY_STEP_ROPLL:
    return "ropll";
  case USBC_PHY_STEP_VO0:
    return "vo0-grf";
  case USBC_PHY_STEP_PIN:
    return "pin-assignment";
  default:
    return "none";
  }
}

// 引脚分配的字母；不是 C、D、E 时为 none。
static void
UsbcConnectPinText (uint32_t PinAssignment, char *Text, size_t Size)
{
  if (PinAssignment == USBC_PIN_ASSIGNMENT_NONE) {
    (void)RtlStringCchCopyA(Text, Size, "none");
  } else {
    Text[0] = (char)('A' + PinAssignment - 1u);
    Text[1] = 0;
  }
}

// 写出最近一次接入的结论。Tracking 为 0 时什么也不做：这一次接入已经写过，或根本没有接入。
// Detached 为 1 表示在写结论之前拔下了。
static void
UsbcConnectConclude (USBC_DEVICE *Ctx, uint32_t Detached)
{
  USBC_CONNECT *connect = &Ctx->Connect;
  USBC_CONNECT_INPUT input;
  char pd[48];
  char pin[8];
  uint32_t now;
  uint32_t elapsed;
  uint32_t outcome;
  uint32_t step;

  now = UsbcConnectNowMs(Ctx);

  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  if (connect->Tracking == 0) {
    WdfWaitLockRelease(Ctx->StateLock);
    return;
  }

  input.OrientationFailed = (connect->OrientationTried != 0 && connect->OrientationFailed != 0) ? 1u : 0u;
  input.DpEntered = Ctx->Alt.DpEntered;
  input.DpConfigured = Ctx->Alt.DpConfigured;
  input.Detached = (Detached != 0) ? 1u : 0u;
  outcome = UsbcConnectOutcome(&input);
  step = UsbcConnectStep(&input);
  elapsed = UsbcConnectElapsedMs(connect->StartMs, now);

  // 结论只写一次：先收掉跟踪与定时器，再记字段与写日志。
  connect->Tracking = 0;
  if (connect->TimerArmed != 0) {
    connect->TimerArmed = 0;
    if (Ctx->ConnectTimer != NULL) {
      (void)WdfTimerStop(Ctx->ConnectTimer, FALSE);
    }
  }
  connect->LastOutcome = outcome;
  connect->LastStep = step;
  connect->LastCc = connect->Cc;
  connect->LastOrientation = Ctx->Alt.Orientation;
  connect->LastPresentRp = connect->PresentRp;
  connect->LastElapsedMs = elapsed;
  connect->LastVoltageMv = connect->PdVoltageMv;
  connect->LastCurrentMa = connect->PdCurrentMa;
  connect->LastPdValid = connect->PdValid;
  connect->LastDpEntered = Ctx->Alt.DpEntered;
  connect->LastPinAssignment = Ctx->Alt.PinAssignment;
  connect->LastLanes = Ctx->Alt.DpLanes;
  connect->LastPhyFailStep = connect->PhyFailStep;
  connect->LastPhyFailValue = connect->PhyFailValue;
  connect->LastTimeMs = now;
  connect->LastCount++;

  if (connect->LastPdValid != 0) {
    (void)RtlStringCchPrintfA(pd, sizeof(pd), "pd %u mV %u mA", connect->LastVoltageMv, connect->LastCurrentMa);
  } else {
    (void)RtlStringCchCopyA(pd, sizeof(pd), "pd none");
  }
  UsbcConnectPinText(connect->LastPinAssignment, pin, sizeof(pin));

  if (outcome == USBC_CONNECT_READY) {
    // ready 一行依次给出用时、CC、方向、PD 合约、引脚分配与通道数。
    UsbcLog(Ctx, "I connector 1: ready in %u ms (%s, orientation %s, %s, dp pin assignment %s, %u lanes)",
            elapsed, UsbcCcDirectionName(connect->LastCc),
            UsbcConnectOrientationName(connect->LastOrientation), pd, pin, connect->LastLanes);
  } else if (step == USBC_CONNECT_STEP_ORIENTATION) {
    // 方向失败：写出组合 PHY 停在哪一步与当时读到的寄存器值。
    UsbcLog(Ctx, "W connector 1: not ready: %s (%s, orientation %s, %s, dp %s, step %s, value 0x%08X, %u ms)",
            UsbcConnectStepName(step), UsbcCcDirectionName(connect->LastCc),
            UsbcConnectOrientationName(connect->LastOrientation), pd,
            (connect->LastDpEntered != 0) ? "entered" : "not entered",
            UsbcConnectPhyStepName(connect->LastPhyFailStep), connect->LastPhyFailValue, elapsed);
  } else if (step == USBC_CONNECT_STEP_DP_CONFIGURE) {
    UsbcLog(Ctx, "W connector 1: not ready: %s (%s, orientation %s, %s, dp entered, pin assignment %s, %u lanes, %u ms)",
            UsbcConnectStepName(step), UsbcCcDirectionName(connect->LastCc),
            UsbcConnectOrientationName(connect->LastOrientation), pd, pin, connect->LastLanes, elapsed);
  } else {
    UsbcLog(Ctx, "W connector 1: not ready: %s (%s, orientation %s, %s, dp not entered, %u ms)",
            UsbcConnectStepName(step), UsbcCcDirectionName(connect->LastCc),
            UsbcConnectOrientationName(connect->LastOrientation), pd, elapsed);
  }
  WdfWaitLockRelease(Ctx->StateLock);
}

// 检测到对端：开始跟踪这一次接入，装上期限定时器。由 alert.c 在持 SpbLock 时调用，
// 这里取 StateLock（顺序 SpbLock → StateLock）。
void
UsbcConnectStart (USBC_DEVICE *Ctx, uint32_t ActiveCc, uint32_t PresentRp)
{
  USBC_CONNECT *connect = &Ctx->Connect;

  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  connect->Tracking = 1;
  connect->StartMs = UsbcConnectNowMs(Ctx);
  connect->Cc = ActiveCc;
  connect->PresentRp = (PresentRp != 0) ? 1u : 0u;
  connect->OrientationTried = 0;
  connect->OrientationFailed = 0;
  connect->PhyFailStep = USBC_PHY_STEP_NONE;
  connect->PhyFailValue = 0;
  connect->PdSourceCount = 0;
  RtlZeroMemory(connect->PdSourcePdo, sizeof(connect->PdSourcePdo));
  connect->PdValid = 0;
  connect->PdVoltageMv = 0;
  connect->PdCurrentMa = 0;
  if (Ctx->ConnectTimer != NULL) {
    connect->TimerArmed = 1;
    // 到期时间用负数表示相对当前时刻，单位 100 ns。
    WdfTimerStart(Ctx->ConnectTimer, -(LONGLONG)(USBC_CONNECT_DEADLINE_MS * 10000u));
  } else {
    connect->TimerArmed = 0;
  }
  WdfWaitLockRelease(Ctx->StateLock);
}

// 记下这一次设置方向的结果。成功清掉失败标记：系统在设方向与开 5V 两处都会调用设方向，后一次成功要能推翻
// 前一次的失败。
void
UsbcConnectOrientation (USBC_DEVICE *Ctx, uint32_t Ok, uint32_t FailStep, uint32_t FailValue)
{
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  if (Ctx->Connect.Tracking != 0) {
    Ctx->Connect.OrientationTried = 1;
    Ctx->Connect.OrientationFailed = (Ok != 0) ? 0u : 1u;
    if (Ok == 0) {
      Ctx->Connect.PhyFailStep = FailStep;
      Ctx->Connect.PhyFailValue = FailValue;
    }
  }
  WdfWaitLockRelease(Ctx->StateLock);
}

// 系统通知 DP 输出打开：配置已完成时立即写结论。没有配置就通知打开是异常次序，留到期限再判。
void
UsbcConnectDisplayOut (USBC_DEVICE *Ctx, uint32_t On)
{
  uint32_t configured;

  if (On == 0) {
    return;
  }
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  configured = Ctx->Alt.DpConfigured;
  WdfWaitLockRelease(Ctx->StateLock);
  if (configured != 0) {
    UsbcConnectConclude(Ctx, 0);
  }
}

// 拔出：这一次接入还没有写结论时写一条，说明结论之前就拔下了。
void
UsbcConnectDetach (USBC_DEVICE *Ctx)
{
  UsbcConnectConclude(Ctx, 1);
}

// 旁听一包 PD 消息，解出合约的电压与电流。Header 是 2 字节消息头，Data 是数据对象（低字节在前），
// DataLength 是数据对象的字节数。由 tcpci.c 的发送路径与 alert.c 的接收路径在持 SpbLock 时调用。
void
UsbcConnectPdMessage (USBC_DEVICE *Ctx, const uint8_t *Header, const uint8_t *Data, uint32_t DataLength)
{
  USBC_CONNECT *connect = &Ctx->Connect;
  uint32_t type = UsbcPdMessageType(Header);
  uint32_t count = UsbcPdHeaderObjects(Header);
  uint32_t index;

  if (count == 0 || DataLength < count * 4u) {
    return;
  }
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  if (connect->Tracking == 0) {
    WdfWaitLockRelease(Ctx->StateLock);
    return;
  }
  if (type == USBC_PD_MSG_SOURCE_CAP) {
    uint32_t store = (count > USBC_PD_PDO_MAX) ? USBC_PD_PDO_MAX : count;

    for (index = 0; index < store; index++) {
      connect->PdSourcePdo[index] = UsbcPdDataObject(&Data[index * 4u]);
    }
    connect->PdSourceCount = store;
  } else if (type == USBC_PD_MSG_REQUEST) {
    uint32_t voltageMv = 0;
    uint32_t currentMa = 0;

    if (UsbcPdContract(connect->PdSourcePdo, connect->PdSourceCount, UsbcPdDataObject(Data),
                       &voltageMv, &currentMa) != 0) {
      connect->PdValid = 1;
      connect->PdVoltageMv = voltageMv;
      connect->PdCurrentMa = currentMa;
    }
  }
  WdfWaitLockRelease(Ctx->StateLock);
}

// 设备停止：收掉跟踪与定时器，不写结论。
void
UsbcConnectStop (USBC_DEVICE *Ctx)
{
  WdfWaitLockAcquire(Ctx->StateLock, NULL);
  Ctx->Connect.Tracking = 0;
  if (Ctx->Connect.TimerArmed != 0) {
    Ctx->Connect.TimerArmed = 0;
    if (Ctx->ConnectTimer != NULL) {
      (void)WdfTimerStop(Ctx->ConnectTimer, FALSE);
    }
  }
  WdfWaitLockRelease(Ctx->StateLock);
}
