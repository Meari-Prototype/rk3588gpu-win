// tcpci.c：UcmTcpciCx 的端口控制器——注册、硬件请求队列，以及每个硬件请求在 FUSB302、5V 开关与组合 PHY 上的实现。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-CONN
//
// 本文件对应设计文档的 DPA-TC-CONN-MAP（映射表与请求的处理）与 DPA-TC-CONN-VBUS（开关 5V 的规则）。
// UcmTcpciCx 运行 Type-C 状态机、PD 协议层与策略，按端口控制器接口（TCPCI）的寄存器语义发硬件请求；FUSB302
// 不是 TCPCI 芯片，这里把每个请求译成它的寄存器读写。取值的换算是纯函数，在 usbc/tcpci_calc.h。
// 请求的处理：队列回调不做 I/O，把请求交给工作项后返回；工作项在 PASSIVE_LEVEL 持 SpbLock 用同步 I2C 完成读写，
// 再完成请求。UcmTcpciCx 同一时刻只发一个请求（队列是顺序的），一个工作项即可。
// 有没有对端由硬件轮询的结果决定（usbc/alert.c 处理 TOGDONE）；系统把角色写回开路或重新开始找对端时清掉。
// 调组合 PHY 与发事件都在释放 SpbLock 之后进行。
#include <ntddk.h>
#include <wdf.h>

#include "usbc.h"

// tcpci_calc.h 里按 UcmTcpciSpec.h 写死的取值，这里核对两者一致。
C_ASSERT(USBC_TCPC_CC_RA == UcmTcpciPortControllerRoleControlCCRa);
C_ASSERT(USBC_TCPC_CC_RP == UcmTcpciPortControllerRoleControlCCRp);
C_ASSERT(USBC_TCPC_CC_RD == UcmTcpciPortControllerRoleControlCCRd);
C_ASSERT(USBC_TCPC_CC_OPEN == UcmTcpciPortControllerRoleControlCCOpen);
C_ASSERT(USBC_TCPC_RP_DEFAULT == UcmTcpciPortControllerRoleControlRpDefault);
C_ASSERT(USBC_TCPC_RP_1500MA == UcmTcpciPortControllerRoleControlRp1500mA);
C_ASSERT(USBC_TCPC_RP_3000MA == UcmTcpciPortControllerRoleControlRp3000mA);
C_ASSERT(USBC_TCPC_STATE_OPEN == UcmTcpciPortControllerCCStateSrcOpen);
C_ASSERT(USBC_TCPC_STATE_SRC_RA == UcmTcpciPortControllerCCStateSrcRa);
C_ASSERT(USBC_TCPC_STATE_SRC_RD == UcmTcpciPortControllerCCStateSrcRd);
C_ASSERT(USBC_TCPC_TX_SOP == UcmTcpciPortControllerTransmitSOP);
C_ASSERT(USBC_TCPC_TX_SOP_PRIME == UcmTcpciPortControllerTransmitSOPPrime);
C_ASSERT(USBC_TCPC_TX_SOP_DPRIME == UcmTcpciPortControllerTransmitSOPDoublePrime);
C_ASSERT(USBC_TCPC_TX_HARD_RESET == UcmTcpciPortControllerTransmitHardReset);
C_ASSERT(USBC_TCPC_TX_CABLE_RESET == UcmTcpciPortControllerTransmitCableReset);
C_ASSERT(USBC_TCPC_TX_BIST == UcmTcpciPortControllerTransmitBISTCarrierMode);
C_ASSERT(USBC_TCPC_RX_SOP == UcmTcpciPortControllerReceivedSOP);
C_ASSERT(USBC_TCPC_RX_SOP_PRIME == UcmTcpciPortControllerReceivedSOPPrime);
C_ASSERT(USBC_TCPC_RX_SOP_DPRIME == UcmTcpciPortControllerReceivedSOPDoublePrime);
C_ASSERT(USBC_TCPC_TX_DATA_MAX == sizeof(((UCMTCPCI_PORT_CONTROLLER_TRANSMIT_BUFFER *)0)->DataObjects));
C_ASSERT(USBC_PIN_ASSIGNMENT_C == UcmTcpciPortControllerDFPDPinAssignmentC);
C_ASSERT(USBC_PIN_ASSIGNMENT_D == UcmTcpciPortControllerDFPDPinAssignmentD);
C_ASSERT(USBC_PIN_ASSIGNMENT_E == UcmTcpciPortControllerDFPDPinAssignmentE);

// 两次比较之间、切换比较器输入之后的等待。芯片手册与 Linux 驱动的取值范围是 50～100 µs。
#define USBC_TCPC_COMPARE_STALL_US  100u
// 软复位之后寄存器回到缺省值的等待。
#define USBC_TCPC_RESET_STALL_US    1000u
// DisplayPort 的 SVID。
#define USBC_SVID_DISPLAYPORT       0xFF01u

// 请求完成之后要做的事，一位一项。告警在完成请求之后发：UcmTcpciCx 先看到请求的结果，再看到状态变化。
#define USBC_POST_CC_ALERT     0x01u
#define USBC_POST_POWER_ALERT  0x02u
#define USBC_POST_TX_SUCCESS   0x04u
#define USBC_POST_DETACH       0x08u
#define USBC_POST_HELD_ALERTS  0x10u   // 开始轮询之前读清中断寄存器时留下了位，交告警处理

// ---- FUSB302 的访问（调用方持 SpbLock） -----------------------------------------------------------------------------
// 失败写出寄存器地址、方向与状态码；同一组合只写第一次，之后由日志环计数，总次数在 USBC_STATE.CcFailures。
NTSTATUS
UsbcTcpcWrite (USBC_DEVICE *Ctx, uint8_t Reg, uint8_t Value)
{
  NTSTATUS status;

  if (Ctx->SpbOpen == 0) {
    return STATUS_DEVICE_NOT_READY;
  }
  status = UsbcFusbWriteRegister(Ctx, Reg, Value);
  if (!NT_SUCCESS(status)) {
    Ctx->Tcpc.Failures++;
    Ctx->Tcpc.LastFailReg = Reg;
    Ctx->Tcpc.LastFailStatus = (uint32_t)status;
    UsbcLog(Ctx, "W tcpc: reg 0x%02X write failed (status 0x%08X)", Reg, (uint32_t)status);
  }
  return status;
}

NTSTATUS
UsbcTcpcRead (USBC_DEVICE *Ctx, uint8_t Reg, uint8_t *Value)
{
  NTSTATUS status;

  if (Ctx->SpbOpen == 0) {
    return STATUS_DEVICE_NOT_READY;
  }
  status = UsbcFusbReadRegisters(Ctx, Reg, Value, 1);
  if (!NT_SUCCESS(status)) {
    Ctx->Tcpc.Failures++;
    Ctx->Tcpc.LastFailReg = Reg;
    Ctx->Tcpc.LastFailStatus = (uint32_t)status;
    UsbcLog(Ctx, "W tcpc: reg 0x%02X read failed (status 0x%08X)", Reg, (uint32_t)status);
  }
  return status;
}

// 按当前状态写三个中断屏蔽寄存器。
NTSTATUS
UsbcTcpcApplyMasks (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  USBC_TCPC_MASKS masks = UsbcTcpcMasks(tcpc->Toggling, tcpc->Attached, tcpc->PresentRp, tcpc->ReceiveDetect,
                                        tcpc->VbusDetect, tcpc->CcRecheckPending);
  NTSTATUS status;

  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MASK, masks.Mask);
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MASKA, masks.MaskA);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MASKB, masks.MaskB);
  }
  return status;
}

// 关 PD 投递（TCPCI 4.4.13）：关自动回复 GoodCRC，RECEIVE_DETECT 清 0，丢掉还没有发出或还没有报结果的发送，
// 清收发 FIFO，屏蔽 PD 的中断。写法照 Linux 的 tcpm_set_pd_rx(false)：RX_FLUSH、TX_FLUSH、清 AUTO_GCRC、屏蔽
// PD 的中断。四处共用：系统把 RECEIVE_DETECT 写成 0；硬复位收到或发完（ResetPd 为 1，先置 RESET.PD_RESET）；
// 本端出 Rp 时检测到断开；回到轮询之前。调用方持 SpbLock。
NTSTATUS
UsbcTcpcPdDeliveryOffLocked (USBC_DEVICE *Ctx, uint32_t ResetPd)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  NTSTATUS status = STATUS_SUCCESS;

  tcpc->ReceiveDetect = 0;
  tcpc->TxPending = 0;
  tcpc->TxValid = 0;
  if (ResetPd != 0) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_RESET, USBC_FUSB_RESET_PD_RESET);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL1, (uint8_t)(UsbcTcpcControl1(0) | USBC_FUSB_CONTROL1_RX_FLUSH));
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL0,
                           (uint8_t)(UsbcTcpcHostCur(UsbcTcpcRoleRp(tcpc->RoleControl)) | USBC_FUSB_CONTROL0_TX_FLUSH));
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_SWITCHES1,
                           UsbcTcpcSwitches1(tcpc->MessageHeaderInfo, 0, tcpc->Attached, tcpc->ActiveCc));
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcApplyMasks(Ctx);
  }
  return status;
}

// 断开的处理，判定见 tcpci_calc.h 的 UsbcTcpcDetachActions：一次断开只计一次；本端出 Rp 时通信用的 CC 开路即
// 关 PD 投递。返回判定的位或；含 USBC_DETACH_ALT 时调用方在释放 SpbLock 之后调 UsbcAltDetach。告警处理（CC
// 开路）与两个硬件请求（ROLE_CONTROL、Look4Connection）共用。调用方持 SpbLock。
uint32_t
UsbcTcpcDetachLocked (USBC_DEVICE *Ctx, uint8_t CcBefore, uint32_t WasAttached)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t actions = UsbcTcpcDetachActions(CcBefore, tcpc->CcStatus, WasAttached, tcpc->Attached,
                                           tcpc->ReceiveDetect, tcpc->DetachCounted);

  if ((actions & USBC_DETACH_COUNT) != 0) {
    tcpc->DetachCount++;
    tcpc->DetachCounted = 1;
  }
  if ((actions & USBC_DETACH_PD_OFF) != 0) {
    (void)UsbcTcpcPdDeliveryOffLocked(Ctx, 0);
    UsbcLog(Ctx, "I cc: peer gone (cc open), pd delivery off");
  } else if ((actions & USBC_DETACH_GONE) != 0) {
    UsbcLog(Ctx, "I cc: peer gone (cc open)");
  }
  return actions;
}

// 停硬件轮询，轮询方式保留。
NTSTATUS
UsbcTcpcStopToggle (USBC_DEVICE *Ctx)
{
  NTSTATUS status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL2, (uint8_t)Ctx->Tcpc.ToggleMode);

  if (NT_SUCCESS(status)) {
    Ctx->Tcpc.Toggling = 0;
  }
  return status;
}

// 读清三个中断寄存器：开始轮询之前（FUSB302B 手册第 7 页："The processor should also read the interrupt register
// to clear them prior to setting the TOGGLE bit."）。VBUSOK 与 OCP_TEMP 两位留给下一次告警处理（tcpci_calc.h 的
// USBC_TCPC_HOLD_A_BITS、USBC_TCPC_HOLD_BITS），其余位属于刚结束的连接或上一轮轮询，丢掉。读到非零时把三个读数记进
// LastInterruptA、LastInterruptB、LastInterrupt（诊断的 CcLastInterruptA、TcpcLastInterruptB、CcLastInterrupt），
// 写一行固定文本的日志。调用方持 SpbLock。
static NTSTATUS
UsbcTcpcClearInterruptsLocked (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint8_t interruptA = 0;
  uint8_t interruptB = 0;
  uint8_t interrupt = 0;
  NTSTATUS status;

  status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_INTERRUPTA, &interruptA);
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_INTERRUPTB, &interruptB);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_INTERRUPT, &interrupt);
  }
  if (!NT_SUCCESS(status)) {
    return status;
  }
  {
    uint32_t heldA = 0;
    uint32_t held = 0;

    UsbcTcpcSplitHeldInterrupts(interruptA, interruptB, interrupt, &heldA, &held);
    tcpc->HeldInterruptA |= heldA;
    tcpc->HeldInterrupt |= held;
  }
  if ((interruptA | interruptB | interrupt) != 0) {
    tcpc->LastInterruptA = interruptA;
    tcpc->LastInterruptB = interruptB;
    tcpc->LastInterrupt = interrupt;
    UsbcLog(Ctx, "I cc: interrupt bits cleared before polling (see CcLastInterruptA, TcpcLastInterruptB, CcLastInterrupt)");
  }
  return STATUS_SUCCESS;
}

// 取出开始轮询之前留下的中断位并清零。调用方不能持 SpbLock；取出的位在释放锁之后交 UsbcAlertDispatch。
void
UsbcTcpcTakeHeldInterrupts (USBC_DEVICE *Ctx, uint32_t *InterruptA, uint32_t *Interrupt)
{
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  *InterruptA = Ctx->Tcpc.HeldInterruptA;
  *Interrupt = Ctx->Tcpc.HeldInterrupt;
  Ctx->Tcpc.HeldInterruptA = 0;
  Ctx->Tcpc.HeldInterrupt = 0;
  WdfWaitLockRelease(Ctx->SpbLock);
}

// 没有对端：按 ROLE_CONTROL 开始找对端，寄存器写成与开机空闲相同，并清掉"有对端"的状态。调用方持 SpbLock。
//   1. PD 投递还开着时先关：没有对端就没有 PD 可收发。Linux 回到轮询之前同样先关 PD 接收（tcpm_reset_port 调
//      set_pd_rx(false)）。
//   2. 按 tcpci_calc.h 的 UsbcTcpcIdleWrites 依次写：停轮询、开关、阈值与重发设置的复位值、三个屏蔽寄存器，
//      最后置 TOGGLE；置 TOGGLE 之前读清中断寄存器。
//   有可用的硬件轮询（双角色、仅出 Rp、仅出 Rd）：两根 CC 上的上下拉、比较器输入与 VCONN 全部断开（芯片要求
//   轮询期间由它自己控制 CC），只等 TOGDONE。没有（开路、Ra、两根不同）：CC 按取值固定，不检测对端。
NTSTATUS
UsbcTcpcStartToggle (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t role = tcpc->RoleControl;
  uint8_t mode = UsbcTcpcToggleMode(role);
  USBC_FUSB_WRITE writes[USBC_TCPC_IDLE_WRITES_MAX];
  uint32_t count;
  uint32_t index;
  uint32_t presentRd;
  uint8_t before = tcpc->CcStatus;
  NTSTATUS status = STATUS_SUCCESS;

  tcpc->Attached = 0;
  tcpc->ActiveCc = USBC_CC_NONE;
  tcpc->CcRecheckPending = 0;
  tcpc->CcRecheckBasePresentRd = 0;
  tcpc->TxPending = 0;
  tcpc->Toggling = 0;
  tcpc->ToggleMode = mode;
  // 回到轮询的 SWITCHES0 不含 VCONN 位（芯片要求轮询期间 VCONN 关闭）。无论系统有没有先把
  // POWER_CONTROL.bit0 写回 0，硬件通路到这里都已断开；缓存与 POWER_CONTROL 的缓存同步清掉，
  // 不把上一次连接的 VCONN 带进下一次。
  if (tcpc->Vconn != 0 || (tcpc->PowerControl & 0x01u) != 0) {
    uint32_t vconnBefore = tcpc->Vconn;

    tcpc->Vconn = 0;
    tcpc->PowerControl = (uint8_t)(tcpc->PowerControl & ~0x01u);
    UsbcTrace(Ctx, USBC_TRACE_KIND_SWITCH, USBC_TRACE_SWITCH_VCONN, vconnBefore, 0, 0);
  }

  if (tcpc->ReceiveDetect != 0) {
    status = UsbcTcpcPdDeliveryOffLocked(Ctx, 0);
  }
  count = UsbcTcpcIdleWrites(role, tcpc->VbusDetect, writes);
  for (index = 0; index < count && NT_SUCCESS(status); index++) {
    if (UsbcTcpcWriteStartsToggle(&writes[index]) != 0) {
      status = UsbcTcpcClearInterruptsLocked(Ctx);
      if (!NT_SUCCESS(status)) {
        break;
      }
    }
    status = UsbcTcpcWrite(Ctx, writes[index].Reg, writes[index].Value);
  }

  if (mode == 0) {
    presentRd = (UsbcTcpcRoleCc1(role) == USBC_TCPC_CC_RD || UsbcTcpcRoleCc2(role) == USBC_TCPC_CC_RD) ? 1u : 0u;
    tcpc->CcStatus = UsbcTcpcCcStatus(USBC_TCPC_STATE_OPEN, USBC_TCPC_STATE_OPEN, presentRd, 0);
    UsbcTraceCc(Ctx, before, tcpc->CcStatus);
    return status;
  }
  if (!NT_SUCCESS(status)) {
    return status;
  }
  // 轮询中 CC_STATUS 的两根 CC 都报开路；轮询期间（DRP、仅出 Rp、仅出 Rd）Looking4Connection 为 1，
  // 发现对端（TOGDONE）之后由复核的结果清为 0。
  tcpc->Toggling = 1;
  tcpc->CcStatus = UsbcTcpcCcStatus(USBC_TCPC_STATE_OPEN, USBC_TCPC_STATE_OPEN, 0, 1);
  UsbcTraceCc(Ctx, before, tcpc->CcStatus);
  return STATUS_SUCCESS;
}

// 比较器已接在被测的 CC 上、该 CC 已出 Rp：按两个阈值比较，得出这根 CC 的状态，最后把阈值留在 Rd 判别值上
// （有对端期间靠它发现拔出）。
static NTSTATUS
UsbcTcpcCompare (USBC_DEVICE *Ctx, uint32_t *State)
{
  uint32_t rp = UsbcTcpcRoleRp(Ctx->Tcpc.RoleControl);
  uint8_t status0 = 0;
  uint32_t compAtRd = 0;
  uint32_t compAtRa = 0;
  NTSTATUS status;

  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MEASURE, UsbcFusbMeasureMdac(UsbcTcpcRdMdac(rp)));
  if (NT_SUCCESS(status)) {
    KeStallExecutionProcessor(USBC_TCPC_COMPARE_STALL_US);
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &status0);
  }
  if (!NT_SUCCESS(status)) {
    return status;
  }
  compAtRd = ((status0 & USBC_FUSB_STATUS0_COMP) != 0) ? 1u : 0u;
  // 开路已经判出时不再比第二次：阈值改小以后开路仍然是开路。
  if (compAtRd == 0) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MEASURE, UsbcFusbMeasureMdac(UsbcTcpcRaMdac(rp)));
    if (NT_SUCCESS(status)) {
      KeStallExecutionProcessor(USBC_TCPC_COMPARE_STALL_US);
      status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &status0);
    }
    if (NT_SUCCESS(status)) {
      compAtRa = ((status0 & USBC_FUSB_STATUS0_COMP) != 0) ? 1u : 0u;
      status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MEASURE, UsbcFusbMeasureMdac(UsbcTcpcRdMdac(rp)));
    }
    if (!NT_SUCCESS(status)) {
      return status;
    }
  }
  *State = UsbcTcpcSourceCcState(compAtRd, compAtRa);
  return STATUS_SUCCESS;
}

// 本端出 Rp 时测一根 CC：只在这根 CC 上出 Rp 并让比较器测它。有对端期间保留当前的 VCONN 位（重测不能把靠
// VCONN 供电的线缆断电）；发现对端（TOGDONE）时 Attached 仍为 0，按不带 VCONN 的值写。调用方之后要重写 SWITCHES0。
NTSTATUS
UsbcTcpcMeasureSource (USBC_DEVICE *Ctx, uint32_t Cc, uint32_t *State)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint8_t value = UsbcCcSourceSwitches0(Cc);
  NTSTATUS status;

  if (tcpc->Attached != 0) {
    value = UsbcTcpcMeasureSourceSwitches0(Cc,
                                           UsbcTcpcAttachedSwitches0(tcpc->PresentRp, tcpc->ActiveCc, tcpc->Vconn));
  }
  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_SWITCHES0, value);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  return UsbcTcpcCompare(Ctx, State);
}

// 本端出 Rd 时测一根 CC：两根都出 Rd，比较器接被测的 CC，读 BC_LVL。调用方之后要重写 SWITCHES0。
NTSTATUS
UsbcTcpcMeasureSink (USBC_DEVICE *Ctx, uint32_t Cc, uint32_t *State)
{
  uint8_t status0 = 0;
  NTSTATUS status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_SWITCHES0, UsbcTcpcSinkSwitches0(Cc));

  if (NT_SUCCESS(status)) {
    KeStallExecutionProcessor(USBC_TCPC_COMPARE_STALL_US);
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &status0);
  }
  if (NT_SUCCESS(status)) {
    *State = (uint32_t)(status0 & USBC_FUSB_STATUS0_BC_LVL_MASK);
  }
  return status;
}

// 有对端时按当前状态写 CC 开关、BMC 的收发通道、比较器阈值与中断屏蔽。
NTSTATUS
UsbcTcpcApplyAttached (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  NTSTATUS status;

  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_SWITCHES0,
                         UsbcTcpcAttachedSwitches0(tcpc->PresentRp, tcpc->ActiveCc, tcpc->Vconn));
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_SWITCHES1,
                           UsbcTcpcSwitches1(tcpc->MessageHeaderInfo, tcpc->ReceiveDetect, tcpc->Attached,
                                             tcpc->ActiveCc));
  }
  if (NT_SUCCESS(status) && tcpc->PresentRp != 0) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MEASURE,
                           UsbcFusbMeasureMdac(UsbcTcpcRdMdac(UsbcTcpcRoleRp(tcpc->RoleControl))));
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcApplyMasks(Ctx);
  }
  return status;
}

// 有对端期间角色或 Rp 档改了：重写开关，再测一次通信用的 CC，更新 CC_STATUS。CC 线上正在收发 PD 时不测
// （切比较器的阈值会干扰接收）：两根 CC 沿用上一次有效值，只更新 ConnectResult，并标记待重测。
// 待重测期间打开 ACTIVITY 中断；活动停止后的告警处理与中断都会再走这里。调用方持 SpbLock。
NTSTATUS
UsbcTcpcRefreshAttached (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t pendingBefore = tcpc->CcRecheckPending;
  uint32_t basePresentRd = (pendingBefore != 0) ? tcpc->CcRecheckBasePresentRd : ((tcpc->CcStatus >> 4) & 0x1u);
  uint32_t pending = pendingBefore;
  uint8_t before = tcpc->CcStatus;
  uint32_t state = 0;
  uint8_t status0 = 0;
  NTSTATUS status;

  status = UsbcTcpcApplyAttached(Ctx);
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &status0);
  }
  if (!NT_SUCCESS(status)) {
    return status;
  }
  if ((status0 & USBC_FUSB_STATUS0_ACTIVITY) == 0) {
    if (tcpc->PresentRp != 0) {
      status = UsbcTcpcCompare(Ctx, &state);
    } else {
      KeStallExecutionProcessor(USBC_TCPC_COMPARE_STALL_US);
      status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &status0);
      state = (uint32_t)(status0 & USBC_FUSB_STATUS0_BC_LVL_MASK);
    }
    if (!NT_SUCCESS(status)) {
      return status;
    }
  }
  tcpc->CcStatus = UsbcTcpcRefreshCcStatus(before, tcpc->ActiveCc, tcpc->PresentRp, basePresentRd,
                                           (uint32_t)(status0 & USBC_FUSB_STATUS0_ACTIVITY), state, &pending);
  if (pending != 0 && pendingBefore == 0) {
    tcpc->CcRecheckBasePresentRd = (uint32_t)((before >> 4) & 0x1u);
  }
  tcpc->CcRecheckPending = pending;
  if (pendingBefore != pending) {
    status = UsbcTcpcApplyMasks(Ctx);
  }
  UsbcTraceCc(Ctx, before, tcpc->CcStatus);
  return status;
}

// ---- 芯片的初始化与停止 ---------------------------------------------------------------------------------------------
// 进入 D0：软复位、开电源、核对型号、屏蔽并清掉全部中断，CC 先断开，等系统写 ROLE_CONTROL。
// 读不到芯片或型号不对时返回失败，端口控制器不交给 UcmTcpciCx；设备仍然启动，诊断请求可用。
NTSTATUS
UsbcTcpcChipInit (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint8_t id = 0;
  uint8_t discard = 0;
  NTSTATUS status;

  tcpc->ChipReady = 0;
  if (Ctx->SpbOpen == 0) {
    // 没有 I2C 目标：一个寄存器也写不了。打开失败的原因已由 UsbcSpbEnsureOpen 写过。
    UsbcLog(Ctx, "W tcpc: chip init skipped (spb not open)");
    return STATUS_DEVICE_NOT_READY;
  }

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_RESET, USBC_FUSB_RESET_SW_RESET);
  WdfWaitLockRelease(Ctx->SpbLock);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  // 软复位之后 1 ms 之内寄存器回到缺省值。忙等：延迟执行线程的最小分辨率超过 1 ms。
  KeStallExecutionProcessor(USBC_TCPC_RESET_STALL_US);

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_POWER, USBC_FUSB_POWER_ALL);
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_DEVICE_ID, &id);
  }
  if (NT_SUCCESS(status)) {
    Ctx->FusbDeviceId = id;
    Ctx->FusbDeviceIdOk = ((id >> 4) == 8u) ? 1u : 0u;
    if (Ctx->FusbDeviceIdOk == 0) {
      UsbcLog(Ctx, "E tcpc: device id 0x%02X, high nibble is not 8, port controller not started", id);
      status = STATUS_DEVICE_CONFIGURATION_ERROR;
    }
  }
  // 软复位后的缺省是两根 CC 都出 Rd。系统接管之前把 CC 断开：角色由系统写 ROLE_CONTROL 决定。
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_SWITCHES0, 0);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MASK, USBC_FUSB_MASK_ALL);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MASKA, USBC_FUSB_MASK_ALL);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MASKB, USBC_FUSB_MASK_ALL);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL0, USBC_FUSB_CONTROL0_HOST_CUR_DEFAULT);
  }
  // 三个中断寄存器读后清零：读掉复位前留下的位。
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_INTERRUPTA, &discard);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_INTERRUPTB, &discard);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_INTERRUPT, &discard);
  }
  if (NT_SUCCESS(status)) {
    tcpc->TcpcControl = 0;
    tcpc->RoleControl = (uint8_t)(USBC_TCPC_CC_OPEN | (USBC_TCPC_CC_OPEN << 2));
    tcpc->FaultControl = 0;
    tcpc->PowerControl = 0;
    tcpc->MessageHeaderInfo = 0;
    tcpc->ReceiveDetect = 0;
    tcpc->ConfigStandardOutput = 0;
    tcpc->CcStatus = 0;
    tcpc->Toggling = 0;
    tcpc->ToggleMode = 0;
    tcpc->Attached = 0;
    tcpc->PresentRp = 0;
    tcpc->ActiveCc = USBC_CC_NONE;
    tcpc->CcRecheckPending = 0;
    tcpc->CcRecheckBasePresentRd = 0;
    tcpc->VbusDetect = 0;
    tcpc->SinkingVbus = 0;
    tcpc->Vconn = 0;
    tcpc->TxValid = 0;
    tcpc->TxPending = 0;
    tcpc->DetachCounted = 0;
    tcpc->HeldInterruptA = 0;
    tcpc->HeldInterrupt = 0;
    tcpc->ChipReady = 1;
  }
  WdfWaitLockRelease(Ctx->SpbLock);

  if (NT_SUCCESS(status)) {
    UsbcLog(Ctx, "I tcpc: chip ready (device id 0x%02X, cc open, interrupts masked)", id);
  }
  return status;
}

// 离开 D0：屏蔽全部中断、停轮询、软复位。软复位后芯片回到缺省（两根 CC 出 Rd）。
NTSTATUS
UsbcTcpcChipQuiesce (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  NTSTATUS status;

  if (Ctx->SpbOpen == 0) {
    tcpc->ChipReady = 0;
    return STATUS_DEVICE_NOT_READY;
  }
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MASK, USBC_FUSB_MASK_ALL);
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MASKA, USBC_FUSB_MASK_ALL);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_MASKB, USBC_FUSB_MASK_ALL);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL2, 0);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_RESET, USBC_FUSB_RESET_SW_RESET);
  }
  tcpc->ChipReady = 0;
  tcpc->Toggling = 0;
  tcpc->Attached = 0;
  tcpc->ActiveCc = USBC_CC_NONE;
  tcpc->CcRecheckPending = 0;
  tcpc->CcRecheckBasePresentRd = 0;
  tcpc->CcStatus = 0;
  tcpc->Vconn = 0;
  tcpc->PowerControl = 0;
  tcpc->TxPending = 0;
  tcpc->DetachCounted = 0;
  tcpc->HeldInterruptA = 0;
  tcpc->HeldInterrupt = 0;
  WdfWaitLockRelease(Ctx->SpbLock);

  if (NT_SUCCESS(status)) {
    UsbcLog(Ctx, "I tcpc: chip stopped (d0 exit)");
    UsbcStopLog(Ctx, "I tcpc: chip stopped (d0 exit)");
  }
  return status;
}

// ---- 硬件请求 -------------------------------------------------------------------------------------------------------
// 拒绝写出请求名、字段与取值；同一组合只写第一次，之后由日志环计数，总次数在 USBC_STATE.TcpcRejected。

static NTSTATUS
UsbcTcpcGetStatus (USBC_DEVICE *Ctx, WDFREQUEST Request, ULONG_PTR *Information)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  PUCMTCPCI_PORT_CONTROLLER_GET_STATUS_OUT_PARAMS out;
  uint8_t status0 = 0;
  NTSTATUS status;

  status = WdfRequestRetrieveOutputBuffer(Request, sizeof(*out), (PVOID *)&out, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: get-status output buffer too small (need %u)", (uint32_t)sizeof(*out));
    return status;
  }
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &status0);
  if (NT_SUCCESS(status)) {
    tcpc->LastStatus0 = status0;
    out->CCStatus.AsUInt8 = tcpc->CcStatus;
    out->PowerStatus.AsUInt8 = UsbcTcpcPowerStatus(status0, tcpc->VbusDetect, tcpc->SourcingVbus,
                                                   tcpc->SinkingVbus, tcpc->Vconn & tcpc->Attached);
    out->FaultStatus.AsUInt8 = 0;
  }
  WdfWaitLockRelease(Ctx->SpbLock);
  if (NT_SUCCESS(status)) {
    *Information = sizeof(*out);
  }
  return status;
}

static NTSTATUS
UsbcTcpcGetControl (USBC_DEVICE *Ctx, WDFREQUEST Request, ULONG_PTR *Information)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  PUCMTCPCI_PORT_CONTROLLER_GET_CONTROL_OUT_PARAMS out;
  NTSTATUS status;

  status = WdfRequestRetrieveOutputBuffer(Request, sizeof(*out), (PVOID *)&out, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: get-control output buffer too small (need %u)", (uint32_t)sizeof(*out));
    return status;
  }
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  out->TCPCControl.AsUInt8 = tcpc->TcpcControl;
  out->RoleControl.AsUInt8 = tcpc->RoleControl;
  out->FaultControl.AsUInt8 = tcpc->FaultControl;
  out->PowerControl.AsUInt8 = tcpc->PowerControl;
  WdfWaitLockRelease(Ctx->SpbLock);
  *Information = sizeof(*out);
  return STATUS_SUCCESS;
}

// TCPC_CONTROL：bit0 是插头方向（0 = CC1 用于通信）。有对端时把收发与比较器切到这根 CC，再让组合 PHY 与
// SBU 偏置跟上；没有对端时只记下取值。
static NTSTATUS
UsbcTcpcSetTcpcControl (USBC_DEVICE *Ctx, uint8_t Value)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t cc = ((Value & 0x01u) != 0) ? USBC_CC_CC2 : USBC_CC_CC1;
  uint32_t attached;
  uint32_t active;
  NTSTATUS status = STATUS_SUCCESS;

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  tcpc->TcpcControl = Value;
  if (tcpc->Attached != 0 && tcpc->ActiveCc != USBC_CC_NONE && tcpc->ActiveCc != cc) {
    tcpc->ActiveCc = cc;
    status = UsbcTcpcApplyAttached(Ctx);
  }
  attached = tcpc->Attached;
  active = tcpc->ActiveCc;
  WdfWaitLockRelease(Ctx->SpbLock);

  if (NT_SUCCESS(status) && attached != 0 && active != USBC_CC_NONE) {
    UsbcAltSetOrientation(Ctx, active);
  }
  return status;
}

// ROLE_CONTROL：Rp 档写 HOST_CUR；没有对端时按取值开始找对端，有对端时按取值换上下拉并重测。
static NTSTATUS
UsbcTcpcSetRoleControl (USBC_DEVICE *Ctx, uint8_t Value, uint32_t *Post)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t cc1 = UsbcTcpcRoleCc1(Value);
  uint32_t cc2 = UsbcTcpcRoleCc2(Value);
  uint32_t anyPull = (cc1 == USBC_TCPC_CC_RP || cc2 == USBC_TCPC_CC_RP ||
                      cc1 == USBC_TCPC_CC_RD || cc2 == USBC_TCPC_CC_RD) ? 1u : 0u;
  uint8_t before;
  uint32_t wasAttached;
  uint32_t vconnBefore;
  uint32_t actions;
  NTSTATUS status;

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  before = tcpc->CcStatus;
  wasAttached = tcpc->Attached;
  vconnBefore = tcpc->Vconn;
  tcpc->RoleControl = Value;
  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL0, UsbcTcpcHostCur(UsbcTcpcRoleRp(Value)));
  if (NT_SUCCESS(status)) {
    // 固定角色且仍测得有对端：这一次写入是换上下拉（或功率角色），重测后保持连接。CC_STATUS 已经开路时
    // 不能再按有对端处理：固定角色的这次写入同样是回到未发现状态，走与重新开始找对端相同的断开清理。
    if (UsbcTcpcRoleDrp(Value) == 0 && tcpc->Attached != 0 && anyPull != 0 &&
        UsbcTcpcCcStatusAttached(tcpc->CcStatus) != 0) {
      tcpc->PresentRp = (cc1 == USBC_TCPC_CC_RP || cc2 == USBC_TCPC_CC_RP) ? 1u : 0u;
      status = UsbcTcpcRefreshAttached(Ctx);
    } else {
      status = UsbcTcpcStartToggle(Ctx);
    }
  }
  actions = UsbcTcpcDetachLocked(Ctx, before, wasAttached);
  if ((actions & USBC_DETACH_ALT) != 0) {
    *Post |= USBC_POST_DETACH;
  }
  if (vconnBefore != 0 && tcpc->Vconn == 0) {
    *Post |= USBC_POST_POWER_ALERT;
  }
  if ((tcpc->HeldInterruptA | tcpc->HeldInterrupt) != 0) {
    *Post |= USBC_POST_HELD_ALERTS;
  }
  // 两根 CC 的状态或 ConnectResult 变了、且不在找对端时报告 CC_STATUS。
  if (((before ^ tcpc->CcStatus) & 0x1Fu) != 0 && (tcpc->CcStatus & 0x20u) == 0) {
    *Post |= USBC_POST_CC_ALERT;
  }
  WdfWaitLockRelease(Ctx->SpbLock);
  return status;
}

// POWER_CONTROL：bit0 是 VCONN。bit6（关闭 VBUS 电压监测）与 bit5（关闭电压报警）是芯片的缺省取值，本板没有
// 电压测量与报警，不写警告。bit2 强制放电、bit3 泄放放电、bit4 断开时自动放电本板没有：置位时按成功完成，
// 写一次警告并写出置位的位名。
static NTSTATUS
UsbcTcpcSetPowerControl (USBC_DEVICE *Ctx, uint8_t Value, uint32_t *Post)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t vconn = Value & 0x01u;
  uint32_t unsupported = UsbcTcpcPowerControlUnsupported(Value);
  NTSTATUS status = STATUS_SUCCESS;

  if (unsupported != 0) {
    char names[64];
    uint32_t size = (uint32_t)sizeof(names);
    uint32_t index = 0;
    uint32_t bit;

    names[0] = 0;
    for (bit = 0x04u; bit <= 0x10u; bit <<= 1) {
      if ((unsupported & bit) != 0) {
        const char *name = UsbcTcpcPowerControlBitName(bit);

        if (index != 0 && index + 2 < size) {
          names[index++] = ',';
          names[index++] = ' ';
        }
        while (*name != 0 && index + 1 < size) {
          names[index++] = *name++;
        }
      }
    }
    names[index] = 0;
    UsbcLog(Ctx, "W tcpc: power-control bits 0x%02X not supported (%s), ignored", unsupported, names);
  }
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  tcpc->PowerControl = Value;
  if (tcpc->Vconn != vconn) {
    uint32_t before = tcpc->Vconn;

    tcpc->Vconn = vconn;
    if (tcpc->Attached != 0) {
      status = UsbcTcpcApplyAttached(Ctx);
    }
    *Post |= USBC_POST_POWER_ALERT;
    UsbcTrace(Ctx, USBC_TRACE_KIND_SWITCH, USBC_TRACE_SWITCH_VCONN, before, tcpc->Vconn, 0);
  }
  WdfWaitLockRelease(Ctx->SpbLock);
  return status;
}

static NTSTATUS
UsbcTcpcSetControl (USBC_DEVICE *Ctx, WDFREQUEST Request, uint32_t *Post)
{
  PUCMTCPCI_PORT_CONTROLLER_SET_CONTROL_IN_PARAMS in;
  NTSTATUS status;

  status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: set-control input buffer too small (need %u)", (uint32_t)sizeof(*in));
    return status;
  }
  switch (in->ControlType) {
  case UcmTcpciPortControllerTcpcControl:
    return UsbcTcpcSetTcpcControl(Ctx, in->TCPCControl.AsUInt8);
  case UcmTcpciPortControllerRoleControl:
    return UsbcTcpcSetRoleControl(Ctx, in->RoleControl.AsUInt8, Post);
  case UcmTcpciPortControllerFaultControl:
    // 故障的屏蔽位：本板只有 VCONN 过流或过温一种故障，一直上报；取值只记下，供 GET_CONTROL 返回。
    WdfWaitLockAcquire(Ctx->SpbLock, NULL);
    Ctx->Tcpc.FaultControl = in->FaultControl.AsUInt8;
    WdfWaitLockRelease(Ctx->SpbLock);
    return STATUS_SUCCESS;
  case UcmTcpciPortControllerPowerControl:
    return UsbcTcpcSetPowerControl(Ctx, in->PowerControl.AsUInt8, Post);
  default:
    UsbcLog(Ctx, "E tcpc: set-control rejected (control type %d not known)", (int)in->ControlType);
    return STATUS_INVALID_PARAMETER;
  }
}

// 开 5V 之前把组合 PHY 的方向与 SBU 偏置设好：受电设备一得电就枚举 USB3，通道要已经在正确的一侧。
static void
UsbcTcpcOrientBeforePower (USBC_DEVICE *Ctx)
{
  uint32_t attached;
  uint32_t active;

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  attached = Ctx->Tcpc.Attached;
  active = Ctx->Tcpc.ActiveCc;
  WdfWaitLockRelease(Ctx->SpbLock);
  if (attached != 0 && active != USBC_CC_NONE) {
    UsbcAltSetOrientation(Ctx, active);
  }
}

// 开 5V：VBUS 上已有电压（对端在供电或残余电压）时不开，请求失败。
static NTSTATUS
UsbcTcpcSourceVbus (USBC_DEVICE *Ctx, uint32_t *Post)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint8_t status0 = 0;
  NTSTATUS status;

  if (tcpc->SourcingVbus != 0) {
    return STATUS_SUCCESS;
  }
  UsbcTcpcOrientBeforePower(Ctx);

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &status0);
  WdfWaitLockRelease(Ctx->SpbLock);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  tcpc->LastStatus0 = status0;
  if (UsbcVbusMaySource(status0) == 0) {
    // STATUS0 的取值在 USBC_STATE.CcLastStatus0 里：写进日志行会让每一行都不同，去重命不中。
    tcpc->VbusRefused++;
    UsbcLog(Ctx, "W vbus: 5v not switched on (vbusok is 1: the peer sources vbus or it has not discharged)");
    return STATUS_DEVICE_BUSY;
  }
  status = UsbcVbusSet(Ctx, 1);
  if (NT_SUCCESS(status)) {
    tcpc->SourcingVbus = 1;
    *Post |= USBC_POST_POWER_ALERT;
  }
  return status;
}

static NTSTATUS
UsbcTcpcSetCommand (USBC_DEVICE *Ctx, WDFREQUEST Request, uint32_t *Post)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  PUCMTCPCI_PORT_CONTROLLER_SET_COMMAND_IN_PARAMS in;
  uint32_t wasAttached;
  NTSTATUS status;

  status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: set-command input buffer too small (need %u)", (uint32_t)sizeof(*in));
    return status;
  }
  switch (in->Command) {
  case UcmTcpciPortControllerCommandEnableVbusDetect:
  case UcmTcpciPortControllerCommandDisableVbusDetect:
    WdfWaitLockAcquire(Ctx->SpbLock, NULL);
    if (tcpc->VbusDetect != ((in->Command == UcmTcpciPortControllerCommandEnableVbusDetect) ? 1u : 0u)) {
      uint32_t before = tcpc->VbusDetect;

      tcpc->VbusDetect = (in->Command == UcmTcpciPortControllerCommandEnableVbusDetect) ? 1u : 0u;
      UsbcTrace(Ctx, USBC_TRACE_KIND_SWITCH, USBC_TRACE_SWITCH_VBUS_DETECT, before, tcpc->VbusDetect, 0);
    }
    status = UsbcTcpcApplyMasks(Ctx);
    WdfWaitLockRelease(Ctx->SpbLock);
    *Post |= USBC_POST_POWER_ALERT;
    return status;

  case UcmTcpciPortControllerCommandSourceVbusDefaultVoltage:
    return UsbcTcpcSourceVbus(Ctx, Post);

  case UcmTcpciPortControllerCommandDisableSourceVbus:
    status = UsbcVbusSet(Ctx, 0);
    if (NT_SUCCESS(status) && tcpc->SourcingVbus != 0) {
      tcpc->SourcingVbus = 0;
      *Post |= USBC_POST_POWER_ALERT;
    }
    return status;

  case UcmTcpciPortControllerCommandSourceVbusHighVoltage:
    UsbcLog(Ctx, "E tcpc: set-command rejected (command 0x%02X source-vbus-high-voltage: the board sources 5 V only)",
            (uint32_t)in->Command);
    return STATUS_NOT_SUPPORTED;

  case UcmTcpciPortControllerCommandEnableSinkVbus:
    // 本板不从这个口取电，受电只是状态。方向在这里设好：对端供电时 USB3 的通道同样要在正确的一侧。
    UsbcTcpcOrientBeforePower(Ctx);
    if (tcpc->SinkingVbus == 0) {
      tcpc->SinkingVbus = 1;
      *Post |= USBC_POST_POWER_ALERT;
      UsbcTrace(Ctx, USBC_TRACE_KIND_SWITCH, USBC_TRACE_SWITCH_SINK, 0, 1, 0);
    }
    return STATUS_SUCCESS;

  case UcmTcpciPortControllerCommandDisableSinkVbus:
    if (tcpc->SinkingVbus != 0) {
      tcpc->SinkingVbus = 0;
      *Post |= USBC_POST_POWER_ALERT;
      UsbcTrace(Ctx, USBC_TRACE_KIND_SWITCH, USBC_TRACE_SWITCH_SINK, 1, 0, 0);
    }
    return STATUS_SUCCESS;

  case UcmTcpciPortControllerCommandLook4Connection: {
    uint8_t before;
    uint32_t vconnBefore;
    uint32_t actions;

    status = STATUS_SUCCESS;
    WdfWaitLockAcquire(Ctx->SpbLock, NULL);
    before = tcpc->CcStatus;
    wasAttached = tcpc->Attached;
    vconnBefore = tcpc->Vconn;
    // 已经在轮询且本来就没有对端时不重新开始：重写 TOGGLE 会丢掉正要报告的结果。仍记着有对端时，
    // 固定角色下这条命令就是 TCPCI 4.4.8 的重新开始连接检测，ROLE_CONTROL 不变也同样做断开清理。
    if (tcpc->Toggling == 0 || wasAttached != 0) {
      status = UsbcTcpcStartToggle(Ctx);
    }
    actions = UsbcTcpcDetachLocked(Ctx, before, wasAttached);
    if ((actions & USBC_DETACH_ALT) != 0) {
      *Post |= USBC_POST_DETACH;
    }
    if (vconnBefore != 0 && tcpc->Vconn == 0) {
      *Post |= USBC_POST_POWER_ALERT;
    }
    if ((tcpc->HeldInterruptA | tcpc->HeldInterrupt) != 0) {
      *Post |= USBC_POST_HELD_ALERTS;
    }
    WdfWaitLockRelease(Ctx->SpbLock);
    return status;
  }

  case UcmTcpciPortControllerCommandRxOneMore:
    // 接收 FIFO 可以存多包，不需要逐包放行。
  case UcmTcpciPortControllerCommandEnterLowPower:
  case UcmTcpciPortControllerCommandExitLowPower:
    // 本驱动不支持运行时空闲断电：Type-C 口要随时检测插入。
    return STATUS_SUCCESS;

  default:
    UsbcLog(Ctx, "E tcpc: set-command rejected (command 0x%02X not known)", (uint32_t)in->Command);
    return STATUS_NOT_SUPPORTED;
  }
}

static NTSTATUS
UsbcTcpcSetMessageHeaderInfo (USBC_DEVICE *Ctx, WDFREQUEST Request)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  PUCMTCPCI_PORT_CONTROLLER_SET_MESSAGE_HEADER_INFO_IN_PARAMS in;
  NTSTATUS status;

  status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: set-message-header-info input buffer too small (need %u)", (uint32_t)sizeof(*in));
    return status;
  }
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  tcpc->MessageHeaderInfo = in->MessageHeaderInfo.AsUInt8;
  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_SWITCHES1,
                         UsbcTcpcSwitches1(tcpc->MessageHeaderInfo, tcpc->ReceiveDetect, tcpc->Attached,
                                           tcpc->ActiveCc));
  WdfWaitLockRelease(Ctx->SpbLock);
  return status;
}

// RECEIVE_DETECT：打开时清收发 FIFO、置 AUTO_GCRC、打开 PD 的中断；全部关闭时清 AUTO_GCRC 与接收 FIFO。
static NTSTATUS
UsbcTcpcSetReceiveDetect (USBC_DEVICE *Ctx, WDFREQUEST Request)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  PUCMTCPCI_PORT_CONTROLLER_SET_RECEIVE_DETECT_IN_PARAMS in;
  uint8_t value;
  NTSTATUS status;

  status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: set-receive-detect input buffer too small (need %u)", (uint32_t)sizeof(*in));
    return status;
  }
  value = in->ReceiveDetect.AsUInt8;
  // bit3、bit4 是两种调试用的起始序列，bit6 是线缆复位：能力里报告不支持，置位时只写一次日志。
  if ((value & 0x58u) != 0) {
    UsbcLog(Ctx, "W tcpc: receive-detect bits 0x%02X not supported (debug sop, cable reset), ignored",
            value & 0x58u);
  }
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  {
    USBC_TCPC_RX_EFFECT effect = UsbcTcpcReceiveDetectEffect(value, tcpc->TxValid, tcpc->TxPending);

    if (effect.DeliveryOff != 0) {
      // 全部位为 0 就是关闭 PD 投递：与检测到断开、硬复位后的关闭共用同一份实现，不再另写一套。
      status = UsbcTcpcPdDeliveryOffLocked(Ctx, 0);
    } else {
      tcpc->ReceiveDetect = value;
      tcpc->TxValid = effect.TxValid;
      tcpc->TxPending = effect.TxPending;
      status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL1,
                             (uint8_t)(UsbcTcpcControl1(value) | USBC_FUSB_CONTROL1_RX_FLUSH));
      if (NT_SUCCESS(status) && effect.TxFlush != 0) {
        status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL0,
                               (uint8_t)(UsbcTcpcHostCur(UsbcTcpcRoleRp(tcpc->RoleControl)) |
                                         USBC_FUSB_CONTROL0_TX_FLUSH));
      }
      if (NT_SUCCESS(status)) {
        status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_SWITCHES1,
                               UsbcTcpcSwitches1(tcpc->MessageHeaderInfo, value, tcpc->Attached, tcpc->ActiveCc));
      }
      if (NT_SUCCESS(status)) {
        status = UsbcTcpcApplyMasks(Ctx);
      }
    }
  }
  WdfWaitLockRelease(Ctx->SpbLock);
  return status;
}

static NTSTATUS
UsbcTcpcSetTransmitBuffer (USBC_DEVICE *Ctx, WDFREQUEST Request)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  PUCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_BUFFER_IN_PARAMS in;
  uint32_t length;
  NTSTATUS status;

  // 请求只带用到的字节：最短是字节数加消息头，三个字节。
  status = WdfRequestRetrieveInputBuffer(Request,
                                         FIELD_OFFSET(UCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_BUFFER_IN_PARAMS,
                                                      TransmitBuffer.DataObjects),
                                         (PVOID *)&in, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: set-transmit-buffer input buffer too small");
    return status;
  }
  length = UsbcTcpcTxLength(in->TransmitBuffer.TransmitByteCount, in->TransmitBuffer.Header);
  if (length == 0) {
    UsbcLog(Ctx, "E tcpc: set-transmit-buffer rejected (byte count %u does not match header 0x%02X%02X)",
            in->TransmitBuffer.TransmitByteCount, in->TransmitBuffer.Header[1], in->TransmitBuffer.Header[0]);
    return STATUS_INVALID_PARAMETER;
  }
  // 数据对象要整个在输入缓冲里。
  status = WdfRequestRetrieveInputBuffer(Request,
                                         FIELD_OFFSET(UCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_BUFFER_IN_PARAMS,
                                                      TransmitBuffer.Header) + length,
                                         (PVOID *)&in, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: set-transmit-buffer rejected (input shorter than the %u message bytes)", length);
    return status;
  }
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  RtlCopyMemory(tcpc->TxMessage, in->TransmitBuffer.Header, length);
  tcpc->TxLength = length;
  tcpc->TxValid = 1;
  WdfWaitLockRelease(Ctx->SpbLock);
  return STATUS_SUCCESS;
}

// TRANSMIT：SOP、SOP'、SOP'' 与线缆复位按令牌序列写 FIFOS；硬复位写 CONTROL3.SEND_HARDRESET。
// 发送的结果由中断报告（usbc/alert.c）。线缆复位没有 GoodCRC，芯片不报结果，写完即报发送成功。
static NTSTATUS
UsbcTcpcSetTransmit (USBC_DEVICE *Ctx, WDFREQUEST Request, uint32_t *Post)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  PUCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_IN_PARAMS in;
  uint8_t fifo[USBC_TCPC_TX_FIFO_MAX];
  uint32_t type;
  uint32_t retries;
  uint32_t count;
  NTSTATUS status;

  status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: set-transmit input buffer too small (need %u)", (uint32_t)sizeof(*in));
    return status;
  }
  type = in->Transmit.TransmitSOPMessage;
  retries = in->Transmit.RetryCounter;

  if (type == USBC_TCPC_TX_HARD_RESET) {
    WdfWaitLockAcquire(Ctx->SpbLock, NULL);
    status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL3,
                           (uint8_t)(UsbcTcpcControl3(retries) | USBC_FUSB_CONTROL3_SEND_HARDRESET));
    if (NT_SUCCESS(status)) {
      tcpc->TxPending = 1;
      tcpc->TxValid = 0;
      tcpc->TxSeq = USBC_TCPC_TX_CLASS_HARD_RESET;
      tcpc->TxRetries = retries;
      tcpc->TxHeader = 0;
      tcpc->HardResetsSent++;
      UsbcTrace(Ctx, USBC_TRACE_KIND_TX, USBC_TCPC_TX_CLASS_HARD_RESET, 0, retries, 0);
    }
    WdfWaitLockRelease(Ctx->SpbLock);
    return status;
  }

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  if (type != USBC_TCPC_TX_CABLE_RESET && tcpc->TxValid == 0) {
    WdfWaitLockRelease(Ctx->SpbLock);
    UsbcLog(Ctx, "E tcpc: set-transmit rejected (type %u without a transmit buffer)", type);
    return STATUS_INVALID_DEVICE_STATE;
  }
  count = UsbcTcpcBuildTxFifo(type, tcpc->TxMessage, tcpc->TxLength, fifo);
  if (count == 0) {
    WdfWaitLockRelease(Ctx->SpbLock);
    // 两种调试用的起始序列与 BIST 载波模式：能力里报告不支持。
    UsbcLog(Ctx, "E tcpc: set-transmit rejected (type %u not supported: debug sop or bist carrier)", type);
    return STATUS_NOT_SUPPORTED;
  }
  // 线缆复位没有应答，不能让芯片等 GoodCRC 重发。
  status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL3,
                         UsbcTcpcControl3((type == USBC_TCPC_TX_CABLE_RESET) ? 0u : retries));
  if (NT_SUCCESS(status)) {
    status = UsbcFusbWriteFifo(Ctx, fifo, count);
    if (!NT_SUCCESS(status)) {
      tcpc->Failures++;
      tcpc->LastFailReg = USBC_FUSB_REG_FIFOS;
      tcpc->LastFailStatus = (uint32_t)status;
      UsbcLog(Ctx, "W tcpc: fifo write failed (status 0x%08X)", (uint32_t)status);
    }
  }
  if (NT_SUCCESS(status)) {
    tcpc->TxValid = 0;
    if (type == USBC_TCPC_TX_CABLE_RESET) {
      tcpc->TxSeqSuccess[USBC_TCPC_TX_CLASS_CABLE_RESET]++;
      *Post |= USBC_POST_TX_SUCCESS;
      UsbcTrace(Ctx, USBC_TRACE_KIND_TX, USBC_TCPC_TX_CLASS_CABLE_RESET, 0, retries, 0);
      UsbcTrace(Ctx, USBC_TRACE_KIND_TX_RESULT, USBC_TRACE_TX_SUCCESS, USBC_TCPC_TX_CLASS_CABLE_RESET, 0, 0);
    } else {
      tcpc->TxSeq = UsbcTcpcTxClass(type);
      tcpc->TxRetries = retries;
      tcpc->TxHeader = (uint32_t)tcpc->TxMessage[0] | ((uint32_t)tcpc->TxMessage[1] << 8);
      tcpc->TxPending = 1;
      UsbcTrace(Ctx, USBC_TRACE_KIND_TX, tcpc->TxSeq, tcpc->TxHeader, retries, tcpc->TxLength);
      // 旁听本端发出的 PD 消息：作为供电端时这里是源能力，作为受电端时这里是请求。
      if (type == USBC_TCPC_TX_SOP) {
        UsbcConnectPdMessage(Ctx, tcpc->TxMessage, &tcpc->TxMessage[2], tcpc->TxLength - 2u);
      }
    }
  } else if (type == USBC_TCPC_TX_CABLE_RESET) {
    tcpc->TxSeqFailed[USBC_TCPC_TX_CLASS_CABLE_RESET]++;
    UsbcTrace(Ctx, USBC_TRACE_KIND_TX_RESULT, USBC_TRACE_TX_FAILED, USBC_TCPC_TX_CLASS_CABLE_RESET, 0, 0);
  }
  WdfWaitLockRelease(Ctx->SpbLock);
  return status;
}

// CONFIG_STANDARD_OUTPUT：bit0 方向、bit1 有对端、bit3:2 复用器（0 不接、1 USB3、2 DP 4 通道、3 USB3 加 DP
// 2 通道）。方向以 TCPC_CONTROL 为准；复用器的取值在已进入 DP 模式、还没有收到 DP 配置通知时用来切组合 PHY：
// 这个请求不带引脚分配，4 通道按 C、2 通道按 D 处理（C 与 E 在组合 PHY 上相同）。
static NTSTATUS
UsbcTcpcSetConfigStandardOutput (USBC_DEVICE *Ctx, WDFREQUEST Request)
{
  PUCMTCPCI_PORT_CONTROLLER_SET_CONFIG_STANDARD_OUTPUT_IN_PARAMS in;
  RK3588USBC_DP_STATE state;
  uint32_t mux;
  NTSTATUS status;

  status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: set-config-standard-output input buffer too small (need %u)", (uint32_t)sizeof(*in));
    return status;
  }
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  Ctx->Tcpc.ConfigStandardOutput = in->ConfigStandardOutput.AsUInt8;
  WdfWaitLockRelease(Ctx->SpbLock);

  mux = in->ConfigStandardOutput.MUXControl;
  UsbcAltQueryState(Ctx, &state);
  if (state.DpEntered != 0 && state.DpConfigured == 0) {
    if (mux == UcmTcpciPortControllerMuxDP4Lanes) {
      (void)UsbcAltDpConfigured(Ctx, USBC_PIN_ASSIGNMENT_C);
    } else if (mux == UcmTcpciPortControllerMuxUSB31AndDP2Lanes) {
      (void)UsbcAltDpConfigured(Ctx, USBC_PIN_ASSIGNMENT_D);
    }
  }
  return STATUS_SUCCESS;
}

// 交替模式的五个通知。组合 PHY 的切换失败不使请求失败：UcmTcpciCx 不应因此重试，DP 状态记为失败，
// GPU 内核驱动按断开处理。
static NTSTATUS
UsbcTcpcAlternateMode (USBC_DEVICE *Ctx, WDFREQUEST Request, ULONG IoControlCode)
{
  NTSTATUS status;

  switch (IoControlCode) {
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_ENTERED: {
    PUCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_ENTERED_IN_PARAMS in;
    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
    if (NT_SUCCESS(status)) {
      UsbcAltModeEntered(Ctx, in->SVID, in->Mode);
      UsbcTrace(Ctx, USBC_TRACE_KIND_ALT, USBC_TRACE_ALT_ENTERED, in->SVID, in->Mode, 0);
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_EXITED: {
    PUCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_EXITED_IN_PARAMS in;
    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
    if (NT_SUCCESS(status)) {
      UsbcAltModeExited(Ctx, in->SVID, in->Mode);
      UsbcTrace(Ctx, USBC_TRACE_KIND_ALT, USBC_TRACE_ALT_EXITED, in->SVID, in->Mode, 0);
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_CONFIGURED: {
    PUCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_CONFIGURED_IN_PARAMS in;
    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
    if (NT_SUCCESS(status)) {
      // 引脚分配不支持时返回失败（原因由 UsbcAltDpConfigured 写进日志）；组合 PHY 切换失败仍按成功完成。
      status = UsbcAltDpConfigured(Ctx, (uint32_t)in->PinAssignment);
      UsbcTrace(Ctx, USBC_TRACE_KIND_ALT, USBC_TRACE_ALT_CONFIGURED, (uint32_t)in->PinAssignment, 0, 0);
      if (status != STATUS_NOT_SUPPORTED) {
        status = STATUS_SUCCESS;
      }
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_HPD_STATUS_CHANGED: {
    PUCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_HPD_STATUS_CHANGED_IN_PARAMS in;
    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
    if (NT_SUCCESS(status)) {
      uint32_t hpd = (in->HPDStatus == UcmTcpciPortControllerHPDStatusHigh) ? 1u : 0u;

      UsbcAltHpd(Ctx, hpd);
      UsbcTrace(Ctx, USBC_TRACE_KIND_ALT, USBC_TRACE_ALT_HPD, hpd, 0, 0);
    }
    break;
  }
  default: {
    PUCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_DISPLAY_OUT_STATUS_CHANGED_IN_PARAMS in;
    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), (PVOID *)&in, NULL);
    if (NT_SUCCESS(status)) {
      uint32_t on = (in->DisplayOutStatus == UcmTcpciPortControllerDisplayOutStatusOn) ? 1u : 0u;

      UsbcAltDisplayOut(Ctx, on, (uint32_t)in->PinAssignment);
      UsbcTrace(Ctx, USBC_TRACE_KIND_ALT, USBC_TRACE_ALT_DISPLAY_OUT, on, (uint32_t)in->PinAssignment, 0);
    }
    break;
  }
  }
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: alternate-mode request 0x%08X failed (status 0x%08X)", IoControlCode, (uint32_t)status);
  }
  return status;
}

// 从硬件请求的输入缓冲里取出轨迹要记的两个取值：控制类型、命令或发送类型，以及该请求的主要取值。
// 只读输入，不改变任何状态；缓冲不足或没有输入时两项都为 0（对应的拒绝由请求的处理写日志）。
static void
UsbcTcpcTraceRequestInput (WDFREQUEST Request, ULONG Code, uint32_t *Detail, uint32_t *Value)
{
  PVOID buffer;
  NTSTATUS status;

  *Detail = 0;
  *Value = 0;
  switch (Code) {
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_CONTROL: {
    PUCMTCPCI_PORT_CONTROLLER_SET_CONTROL_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (!NT_SUCCESS(status)) {
      return;
    }
    in = (PUCMTCPCI_PORT_CONTROLLER_SET_CONTROL_IN_PARAMS)buffer;
    *Detail = (uint32_t)in->ControlType;
    switch (in->ControlType) {
    case UcmTcpciPortControllerTcpcControl:
      *Value = in->TCPCControl.AsUInt8;
      break;
    case UcmTcpciPortControllerRoleControl:
      *Value = in->RoleControl.AsUInt8;
      break;
    case UcmTcpciPortControllerFaultControl:
      *Value = in->FaultControl.AsUInt8;
      break;
    case UcmTcpciPortControllerPowerControl:
      *Value = in->PowerControl.AsUInt8;
      break;
    default:
      break;
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_COMMAND: {
    PUCMTCPCI_PORT_CONTROLLER_SET_COMMAND_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_SET_COMMAND_IN_PARAMS)buffer;
      *Value = (uint32_t)in->Command;
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT: {
    PUCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_IN_PARAMS)buffer;
      *Detail = (uint32_t)in->Transmit.TransmitSOPMessage;
      *Value = (uint32_t)in->Transmit.RetryCounter;
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_BUFFER: {
    PUCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_BUFFER_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_BUFFER_IN_PARAMS)buffer;
      *Detail = in->TransmitBuffer.TransmitByteCount;
      *Value = (uint32_t)in->TransmitBuffer.Header[0] | ((uint32_t)in->TransmitBuffer.Header[1] << 8);
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_RECEIVE_DETECT: {
    PUCMTCPCI_PORT_CONTROLLER_SET_RECEIVE_DETECT_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_SET_RECEIVE_DETECT_IN_PARAMS)buffer;
      *Value = in->ReceiveDetect.AsUInt8;
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_CONFIG_STANDARD_OUTPUT: {
    PUCMTCPCI_PORT_CONTROLLER_SET_CONFIG_STANDARD_OUTPUT_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_SET_CONFIG_STANDARD_OUTPUT_IN_PARAMS)buffer;
      *Value = in->ConfigStandardOutput.AsUInt8;
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_MESSAGE_HEADER_INFO: {
    PUCMTCPCI_PORT_CONTROLLER_SET_MESSAGE_HEADER_INFO_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_SET_MESSAGE_HEADER_INFO_IN_PARAMS)buffer;
      *Value = in->MessageHeaderInfo.AsUInt8;
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_ENTERED:
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_EXITED: {
    PUCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_ENTERED_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_ENTERED_IN_PARAMS)buffer;
      *Detail = in->SVID;
      *Value = in->Mode;
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_CONFIGURED: {
    PUCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_CONFIGURED_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_CONFIGURED_IN_PARAMS)buffer;
      *Value = (uint32_t)in->PinAssignment;
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_HPD_STATUS_CHANGED: {
    PUCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_HPD_STATUS_CHANGED_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_HPD_STATUS_CHANGED_IN_PARAMS)buffer;
      *Value = (uint32_t)in->HPDStatus;
    }
    break;
  }
  case IOCTL_UCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_DISPLAY_OUT_STATUS_CHANGED: {
    PUCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_DISPLAY_OUT_STATUS_CHANGED_IN_PARAMS in;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*in), &buffer, NULL);
    if (NT_SUCCESS(status)) {
      in = (PUCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_DISPLAY_OUT_STATUS_CHANGED_IN_PARAMS)buffer;
      *Detail = (uint32_t)in->DisplayOutStatus;
      *Value = (uint32_t)in->PinAssignment;
    }
    break;
  }
  default:
    break;
  }
}

// 处理一个硬件请求并完成它，再发请求引起的告警。
static void
UsbcTcpcProcess (USBC_DEVICE *Ctx, WDFREQUEST Request)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  WDF_REQUEST_PARAMETERS parameters;
  ULONG code;
  ULONG_PTR information = 0;
  uint32_t post = 0;
  uint32_t detail = 0;
  uint32_t value = 0;
  NTSTATUS status;

  WDF_REQUEST_PARAMETERS_INIT(&parameters);
  WdfRequestGetParameters(Request, &parameters);
  code = parameters.Parameters.DeviceIoControl.IoControlCode;
  tcpc->Requests++;
  tcpc->LastIoctl = code;
  UsbcTcpcTraceRequestInput(Request, code, &detail, &value);

  if (tcpc->ChipReady == 0) {
    UsbcLog(Ctx, "E tcpc: request 0x%08X rejected (fusb302 not ready)", code);
    status = STATUS_DEVICE_NOT_READY;
  } else {
    switch (code) {
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_GET_STATUS:
      status = UsbcTcpcGetStatus(Ctx, Request, &information);
      break;
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_GET_CONTROL:
      status = UsbcTcpcGetControl(Ctx, Request, &information);
      break;
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_CONTROL:
      status = UsbcTcpcSetControl(Ctx, Request, &post);
      break;
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT:
      status = UsbcTcpcSetTransmit(Ctx, Request, &post);
      break;
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_TRANSMIT_BUFFER:
      status = UsbcTcpcSetTransmitBuffer(Ctx, Request);
      break;
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_RECEIVE_DETECT:
      status = UsbcTcpcSetReceiveDetect(Ctx, Request);
      break;
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_CONFIG_STANDARD_OUTPUT:
      status = UsbcTcpcSetConfigStandardOutput(Ctx, Request);
      break;
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_COMMAND:
      status = UsbcTcpcSetCommand(Ctx, Request, &post);
      break;
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_SET_MESSAGE_HEADER_INFO:
      status = UsbcTcpcSetMessageHeaderInfo(Ctx, Request);
      break;
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_ENTERED:
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_ALTERNATE_MODE_EXITED:
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_CONFIGURED:
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_HPD_STATUS_CHANGED:
    case IOCTL_UCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_DISPLAY_OUT_STATUS_CHANGED:
      status = UsbcTcpcAlternateMode(Ctx, Request, code);
      break;
    default:
      UsbcLog(Ctx, "E tcpc: request rejected (ioctl 0x%08X not known)", code);
      status = STATUS_NOT_SUPPORTED;
      break;
    }
  }
  if (!NT_SUCCESS(status)) {
    tcpc->Rejected++;
  }
  UsbcTrace(Ctx, USBC_TRACE_KIND_REQUEST, code, detail, value, (uint32_t)status);
  WdfRequestCompleteWithInformation(Request, status, information);

  if ((post & USBC_POST_DETACH) != 0) {
    UsbcAltDetach(Ctx);
  }
  if ((post & USBC_POST_HELD_ALERTS) != 0) {
    uint32_t heldA = 0;
    uint32_t held = 0;

    UsbcTcpcTakeHeldInterrupts(Ctx, &heldA, &held);
    if ((heldA | held) != 0) {
      UsbcAlertDispatch(Ctx, heldA, 0, held);
    }
  }
  if ((post & USBC_POST_CC_ALERT) != 0) {
    UsbcAlertSendCcStatus(Ctx);
  }
  if ((post & USBC_POST_POWER_ALERT) != 0) {
    UsbcAlertSendPowerStatus(Ctx);
  }
  if ((post & USBC_POST_TX_SUCCESS) != 0) {
    UsbcAlertSendTransmitSuccess(Ctx);
  }
}

static VOID
UsbcTcpcEvtWorkItem (WDFWORKITEM WorkItem)
{
  USBC_DEVICE *ctx = UsbcDeviceGet((WDFDEVICE)WdfWorkItemGetParentObject(WorkItem));
  WDFREQUEST request = (WDFREQUEST)InterlockedExchangePointer((PVOID *)&ctx->Tcpc.Request, NULL);

  if (request != NULL) {
    UsbcTcpcProcess(ctx, request);
  }
}

// 队列回调：不做 I/O，交给工作项。队列是顺序的，上一个请求完成之前不会再进来，Request 一个位置够用。
static VOID
UsbcTcpcEvtIoDeviceControl (WDFQUEUE Queue, WDFREQUEST Request, size_t OutputBufferLength,
                            size_t InputBufferLength, ULONG IoControlCode)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(WdfIoQueueGetDevice(Queue));

  UNREFERENCED_PARAMETER(OutputBufferLength);
  UNREFERENCED_PARAMETER(InputBufferLength);
  UNREFERENCED_PARAMETER(IoControlCode);

  InterlockedExchangePointer((PVOID *)&ctx->Tcpc.Request, (PVOID)Request);
  WdfWorkItemEnqueue(ctx->Tcpc.WorkItem);
}

// 离开 D0 时框架对还在驱动里的请求调这个回调。请求在工作项里，几次 I2C 传输之后就完成，这里不确认停止，
// 框架等它完成。
static VOID
UsbcTcpcEvtIoStop (WDFQUEUE Queue, WDFREQUEST Request, ULONG ActionFlags)
{
  UNREFERENCED_PARAMETER(Queue);
  UNREFERENCED_PARAMETER(Request);
  UNREFERENCED_PARAMETER(ActionFlags);
}

// ---- 注册与启停 -----------------------------------------------------------------------------------------------------
// EvtDriverDeviceAdd 里、建设备对象之前调用。
NTSTATUS
UsbcTcpcDeviceInit (PWDFDEVICE_INIT DeviceInit)
{
  return UcmTcpciDeviceInitInitialize(DeviceInit);
}

// 建设备对象之后调用：向 UcmTcpciCx 登记设备，建处理硬件请求的工作项。
NTSTATUS
UsbcTcpcDeviceCreated (WDFDEVICE Device, USBC_DEVICE *Ctx)
{
  UCMTCPCI_DEVICE_CONFIG config;
  WDF_WORKITEM_CONFIG workConfig;
  WDF_OBJECT_ATTRIBUTES attributes;
  NTSTATUS status;

  UCMTCPCI_DEVICE_CONFIG_INIT(&config);
  status = UcmTcpciDeviceInitialize(Device, &config);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: UcmTcpciDeviceInitialize failed (status 0x%08X)", (uint32_t)status);
    return status;
  }
  WDF_WORKITEM_CONFIG_INIT(&workConfig, UsbcTcpcEvtWorkItem);
  // 工作项里取的是等待锁，不要框架再加同步。
  workConfig.AutomaticSerialization = FALSE;
  WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
  attributes.ParentObject = Device;
  status = WdfWorkItemCreate(&workConfig, &attributes, &Ctx->Tcpc.WorkItem);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: work item create failed (status 0x%08X)", (uint32_t)status);
  }
  return status;
}

// 建端口控制器对象与硬件请求队列（各一次），交给 UcmTcpciCx 运行。进入 D0、芯片初始化成功之后调用。
// 调用之后 UcmTcpciCx 随时会往队列里放请求。
NTSTATUS
UsbcTcpcStart (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  UCMTCPCI_PORT_CONTROLLER_IDENTIFICATION identification;
  UCMTCPCI_PORT_CONTROLLER_CAPABILITIES capabilities;
  UCMTCPCI_PORT_CONTROLLER_CONFIG config;
  WDF_IO_QUEUE_CONFIG queueConfig;
  NTSTATUS status;

  if (tcpc->ChipReady == 0) {
    UsbcLog(Ctx, "W tcpc: port controller not started (fusb302 not ready)");
    return STATUS_DEVICE_NOT_READY;
  }

  if (tcpc->Created == 0) {
    // 身份：FUSB302 没有 TCPCI 的身份寄存器。厂商与产品号填 0，设备号填芯片的 DEVICE_ID；三个版本号按
    // 本驱动实现的语义填：Type-C 1.2、PD 2.0 版本 1.1、端口控制器接口 1.0 版本 1.0。
    UCMTCPCI_PORT_CONTROLLER_IDENTIFICATION_INIT(&identification);
    identification.VendorId = 0;
    identification.ProductId = 0;
    identification.DeviceId = (UINT16)Ctx->FusbDeviceId;
    identification.TypeCRevisionInBcd = 0x0012;
    identification.PDRevisionAndVersionInBcd = 0x2011;
    identification.PDInterfaceRevisionAndVersionInBcd = 0x1010;

    // 能力：供 5 V 的 VBUS、受电、供 VCONN、双角色、三档 Rp；高电压、VBUS 电压测量与报警、放电都没有。
    // 标准输出报告方向、有无对端与复用器三项：组合 PHY 就是这个口的复用器。
    UCMTCPCI_PORT_CONTROLLER_CAPABILITIES_INIT(&capabilities);
    capabilities.IsPowerDeliveryCapable = TRUE;
    capabilities.DeviceCapabilities1.SourceVbus = 1;
    capabilities.DeviceCapabilities1.SinkVbus = 1;
    capabilities.DeviceCapabilities1.SourceVconn = 1;
    capabilities.DeviceCapabilities1.RolesSupported = UcmTcpciPortControllerRoleSourceSinkDRP;
    capabilities.DeviceCapabilities1.SourceResistorSupported = UcmTcpciPortControllerRpDefault1500mA3000mA;
    capabilities.DeviceCapabilities2.VconnOvercurrentFaultCapable = 1;
    capabilities.DeviceCapabilities2.VconnPowerSupported = UcmTcpciPortControllerVconnPower1000mW;
    capabilities.StandardOutputCapabilities.ConnectorOrientation = 1;
    capabilities.StandardOutputCapabilities.ConnectionPresent = 1;
    capabilities.StandardOutputCapabilities.MUXConfigurationControl = 1;

    UCMTCPCI_PORT_CONTROLLER_CONFIG_INIT(&config, &identification, &capabilities);
    status = UcmTcpciPortControllerCreate(Ctx->Device, &config, WDF_NO_OBJECT_ATTRIBUTES, &tcpc->PortController);
    if (!NT_SUCCESS(status)) {
      tcpc->PortController = NULL;
      UsbcLog(Ctx, "E tcpc: UcmTcpciPortControllerCreate failed (status 0x%08X)", (uint32_t)status);
      return status;
    }
    if (tcpc->Queue == NULL) {
      WDF_IO_QUEUE_CONFIG_INIT(&queueConfig, WdfIoQueueDispatchSequential);
      queueConfig.EvtIoDeviceControl = UsbcTcpcEvtIoDeviceControl;
      queueConfig.EvtIoStop = UsbcTcpcEvtIoStop;
      status = WdfIoQueueCreate(Ctx->Device, &queueConfig, WDF_NO_OBJECT_ATTRIBUTES, &tcpc->Queue);
      if (!NT_SUCCESS(status)) {
        tcpc->Queue = NULL;
        UsbcLog(Ctx, "E tcpc: hardware request queue create failed (status 0x%08X)", (uint32_t)status);
        WdfObjectDelete(tcpc->PortController);
        tcpc->PortController = NULL;
        return status;
      }
    }
    UcmTcpciPortControllerSetHardwareRequestQueue(tcpc->PortController, tcpc->Queue);
    tcpc->Created = 1;
  }

  status = UcmTcpciPortControllerStart(tcpc->PortController);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E tcpc: UcmTcpciPortControllerStart failed (status 0x%08X)", (uint32_t)status);
    return status;
  }
  // Started 由 AlertLock 保护，见 alert.c 的 UsbcAlertSend。
  WdfWaitLockAcquire(Ctx->AlertLock, NULL);
  tcpc->Started = 1;
  WdfWaitLockRelease(Ctx->AlertLock);
  UsbcLog(Ctx, "I tcpc: port controller started (drp, pd, 5 V source, vconn)");
  return STATUS_SUCCESS;
}

// 离开 D0：让 UcmTcpciCx 停下，再等工作项里的请求做完。先在 AlertLock 内清 Started：正在上报的一路报完才清得到，
// 之后各路都不再上报，UcmTcpciPortControllerStop 之后不会再有 UcmTcpciPortControllerAlert。
void
UsbcTcpcStop (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t started;

  WdfWaitLockAcquire(Ctx->AlertLock, NULL);
  started = tcpc->Started;
  tcpc->Started = 0;
  WdfWaitLockRelease(Ctx->AlertLock);
  if (started != 0) {
    UcmTcpciPortControllerStop(tcpc->PortController);
    UsbcLog(Ctx, "I tcpc: port controller stopped");
    UsbcStopLog(Ctx, "I tcpc: port controller stopped");
  }
  if (tcpc->WorkItem != NULL) {
    WdfWorkItemFlush(tcpc->WorkItem);
  }
}

// 释放硬件资源：删掉端口控制器对象，下一次进入 D0 重新建。队列随设备对象保留。
void
UsbcTcpcDelete (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;

  UsbcTcpcStop(Ctx);
  if (tcpc->Created != 0) {
    WdfObjectDelete(tcpc->PortController);
    tcpc->PortController = NULL;
    tcpc->Created = 0;
  }
}
