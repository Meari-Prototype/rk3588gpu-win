// alert.c：FUSB302 的中断（GPIO3_B4，低有效、电平、PassiveHandling）与告警——把中断位译成端口控制器接口的
// 告警交给 UcmTcpciCx：硬件轮询的结果、对端拔出、VBUS 变化、PD 消息的收发结果、硬复位与故障。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-CONN
//
// 本文件对应设计文档的 DPA-TC-CONN-ALERT。
// 中断在 PASSIVE_LEVEL 运行（PassiveHandling），因此可以在回调里持 SpbLock 做同步的 I2C 读写。INT_N 是电平触发：
// 三个中断寄存器读完后芯片把它们清零、INT_N 回到高电平，回调不会重入。三个寄存器读不出来时 INT_N 一直是低，
// 回调只排一次工作项，由工作项请框架重启设备。中断对象的连接、打开、关闭与断开全部由框架在进入、离开 D0 时做，
// 驱动不调 WdfInterruptDisable、WdfInterruptEnable。
// 中断对象建不起来时退到定时轮询：一个 PASSIVE_LEVEL 的一次性定时器定时读三个中断寄存器，走同一个告警处理；
// 定时回调读完自己把定时器再装起来，D0 之外停。
// 告警在释放 SpbLock 之后一次上报：UcmTcpciCx 收到告警后会立刻发新的硬件请求，请求的处理要取 SpbLock。
// 寄存器与位见 docs/external/fusb302/README.md；位到告警的对应见 docs/usbc-dp/typec/connector/design.md 的
// "中断与告警"一节。
#include <ntddk.h>
#include <wdf.h>

#include "usbc.h"

// 一次处理从接收 FIFO 取出的消息条数上限。接收 FIFO 共 80 字节（FUSB302B 数据手册第 11 页），最短的一包是
// 不带数据对象的控制消息：1 字节令牌、2 字节消息头、4 字节 CRC，共 7 字节，FIFO 最多装 80 / 7 = 11 包。
// 读中断寄存器时已在 FIFO 里的包因此一次都能取完；读的过程中新到的包另有一次 GCRCSENT 中断。
#define USBC_ALERT_RX_MAX   11u
// 一次上报的告警条数上限：CC、电源、硬复位、发送结果、故障、溢出各一条，加接收的消息，另留两条余量。
#define USBC_ALERT_MAX      (USBC_ALERT_RX_MAX + 8u)
// 本端出 Rd 时 BC_LVL 变化之后的复核等待：PD 报文期间 BC_LVL 会跳动，等 1 ms 读两次，相同才采用。
#define USBC_ALERT_BC_LVL_STALL_US  1000u

// 中断回调、它的工作项与定时轮询的回调在本文件中定义在后面，先声明。
static BOOLEAN UsbcEvtInterruptIsr (WDFINTERRUPT Interrupt, ULONG MessageId);
static VOID UsbcEvtInterruptWorkItem (WDFINTERRUPT Interrupt, WDFOBJECT AssociatedObject);
static VOID UsbcCcPollTimerEvt (WDFTIMER Timer);

// ---- 告警数组 -------------------------------------------------------------------------------------------------------
typedef struct _USBC_ALERT_BATCH {
  UCMTCPCI_PORT_CONTROLLER_ALERT_DATA Alerts[USBC_ALERT_MAX];
  UCMTCPCI_PORT_CONTROLLER_RECEIVE_BUFFER Receive[USBC_ALERT_RX_MAX];
  uint32_t Count;
  uint32_t ReceiveCount;
} USBC_ALERT_BATCH;

static UCMTCPCI_PORT_CONTROLLER_ALERT_DATA *
UsbcAlertAdd (USBC_ALERT_BATCH *Batch, UCMTCPCI_PORT_CONTROLLER_ALERT_TYPE Type)
{
  UCMTCPCI_PORT_CONTROLLER_ALERT_DATA *alert;

  if (Batch->Count >= USBC_ALERT_MAX) {
    return NULL;
  }
  alert = &Batch->Alerts[Batch->Count++];
  UCMTCPCI_PORT_CONTROLLER_ALERT_DATA_INIT(alert);
  alert->AlertType = Type;
  return alert;
}

// 上报。端口控制器没有交给 UcmTcpciCx 运行时（离开 D0 之后、芯片没有就绪）不报。调用方不持锁。
// UcmTcpciCx 要求依次上报、不得在几个线程上同时调 UcmTcpciPortControllerAlert，也不得在停止端口控制器之后调
// （WDK 文档 UcmTcpciPortControllerAlert、UcmTcpciPortControllerStop 的 Remarks）：本驱动有三路上报（中断回调或
// 定时轮询、硬件请求的工作项、诊断请求），因此持 AlertLock 检查 Started 并上报，停止时在同一把锁内清 Started。
// UcmTcpciCx 可能在这个调用里发硬件请求；队列回调不取任何锁、只交给工作项，持 AlertLock 调用不会死锁。
static void
UsbcAlertSend (USBC_DEVICE *Ctx, USBC_ALERT_BATCH *Batch)
{
  if (Batch->Count == 0) {
    return;
  }
  WdfWaitLockAcquire(Ctx->AlertLock, NULL);
  if (Ctx->Tcpc.Started != 0) {
    Ctx->Tcpc.Alerts += Batch->Count;
    UcmTcpciPortControllerAlert(Ctx->Tcpc.PortController, Batch->Alerts, Batch->Count);
  }
  WdfWaitLockRelease(Ctx->AlertLock);
}

// ---- 硬件轮询的结果 -------------------------------------------------------------------------------------------------
// 轮询有结果（TOGDONE）：停轮询，按 TOGSS 指的那根 CC 复核。复核通过记"有对端"并切到有对端的开关设置；
// 不通过（开路、只有线缆的 Ra、音频附件、未定义的取值）重新开始轮询，不报告。调用方持 SpbLock。
static NTSTATUS
UsbcAlertToggleDone (USBC_DEVICE *Ctx, uint32_t TogSs)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t active = UsbcCcDirectionFromTogSs(TogSs);
  uint32_t other = UsbcCcOtherDirection(active);
  uint32_t activeState = USBC_TCPC_STATE_OPEN;
  uint32_t otherState = USBC_TCPC_STATE_OPEN;
  uint8_t before = tcpc->CcStatus;
  uint32_t swap;
  NTSTATUS status;

  if (tcpc->Toggling == 0) {
    // 轮询已被系统的请求停掉，这是之前留下的一位。
    return STATUS_SUCCESS;
  }
  status = UsbcTcpcStopToggle(Ctx);
  if (!NT_SUCCESS(status)) {
    return status;
  }

  if (UsbcCcTogSsIsSource(TogSs) != 0) {
    // 本端出 Rp 发现对端：两根 CC 各按两个阈值比较。
    status = UsbcTcpcMeasureSource(Ctx, active, &activeState);
    if (NT_SUCCESS(status)) {
      status = UsbcTcpcMeasureSource(Ctx, other, &otherState);
    }
    if (!NT_SUCCESS(status)) {
      return status;
    }
    // 有源线缆把 Ra 挂在一根 CC 上、受电设备的 Rd 在另一根上：通信用的是有 Rd 的那根。
    if (activeState != USBC_TCPC_STATE_SRC_RD && otherState == USBC_TCPC_STATE_SRC_RD) {
      swap = active; active = other; other = swap;
      swap = activeState; activeState = otherState; otherState = swap;
    }
    if (activeState != USBC_TCPC_STATE_SRC_RD) {
      if (activeState == USBC_TCPC_STATE_SRC_RA && otherState == USBC_TCPC_STATE_SRC_RA) {
        tcpc->AudioAccessories++;
        UsbcLog(Ctx, "W cc: audio accessory (ra on both cc), not supported, polling resumed");
      }
      tcpc->ToggleRestarts++;
      return UsbcTcpcStartToggle(Ctx);
    }
    tcpc->PresentRp = 1;
  } else if (TogSs == 5u || TogSs == 6u) {
    // 本端出 Rd 发现对端：读两根 CC 上对端 Rp 的档位。
    status = UsbcTcpcMeasureSink(Ctx, active, &activeState);
    if (NT_SUCCESS(status) && activeState != USBC_TCPC_STATE_OPEN) {
      status = UsbcTcpcMeasureSink(Ctx, other, &otherState);
    }
    if (!NT_SUCCESS(status)) {
      return status;
    }
    if (activeState == USBC_TCPC_STATE_OPEN) {
      tcpc->ToggleRestarts++;
      return UsbcTcpcStartToggle(Ctx);
    }
    tcpc->PresentRp = 0;
  } else {
    if (TogSs == 7u) {
      tcpc->AudioAccessories++;
      UsbcLog(Ctx, "W cc: audio accessory (togss 7), not supported, polling resumed");
    } else {
      // 0 是仍在轮询，3、4 未定义：都不该随 TOGDONE 出现。取值在 USBC_STATE.CcLastTogSs。
      UsbcLog(Ctx, "W cc: unexpected togss with togdone, polling resumed (see CcLastTogSs)");
    }
    tcpc->ToggleRestarts++;
    return UsbcTcpcStartToggle(Ctx);
  }

  tcpc->Attached = 1;
  tcpc->ActiveCc = active;
  tcpc->AttachCount++;
  tcpc->DetachCounted = 0;
  tcpc->CcRecheckPending = 0;
  tcpc->CcRecheckBasePresentRd = 0;
  tcpc->CcStatus = UsbcTcpcCcStatus((active == USBC_CC_CC1) ? activeState : otherState,
                                    (active == USBC_CC_CC1) ? otherState : activeState,
                                    (tcpc->PresentRp != 0) ? 0u : 1u, 0);
  UsbcTraceCc(Ctx, before, tcpc->CcStatus);
  status = UsbcTcpcApplyAttached(Ctx);
  if (NT_SUCCESS(status)) {
    UsbcLog(Ctx, "I cc: attach (%s, %s)", (tcpc->PresentRp != 0) ? "source" : "sink", UsbcCcDirectionName(active));
    // 开始记这一次接入的结论：方向与 PD 合约由 altmode.c 补齐，输出打开、拔出或期限到时写出。
    UsbcConnectStart(Ctx, active, tcpc->PresentRp);
  }
  return status;
}

// 有对端期间通信用的 CC 上的变化。判定见 tcpci_calc.h 的 UsbcTcpcCcChangeAction：
//   本端出 Rp、COMP 为 1：通信用的 CC 开路，记为开路（产生一次 CCStatus）；
//   本端出 Rp、COMP 为 0：什么也不做，不读写任何寄存器（重测阈值会重置比较器，形成自激，并清掉 VCONN 位）；
//   本端出 Rd：BC_LVL 变了，等 1 ms 读两次，相同才采用；CC 线上正在收发 PD 时不采用。这一支只读寄存器。
// 调用方持 SpbLock。
static NTSTATUS
UsbcAlertCcChange (USBC_DEVICE *Ctx, uint32_t Events, uint32_t Status0)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t cc1 = tcpc->CcStatus & 0x3u;
  uint32_t cc2 = (tcpc->CcStatus >> 2) & 0x3u;
  uint32_t action = UsbcTcpcCcChangeAction(tcpc->PresentRp, Events, Status0);
  uint8_t before = tcpc->CcStatus;
  uint32_t state = USBC_TCPC_STATE_OPEN;
  uint8_t first = 0;
  uint8_t second = 0;
  NTSTATUS status = STATUS_SUCCESS;

  if (action == USBC_CC_CHANGE_NONE) {
    return STATUS_SUCCESS;
  }
  if (action == USBC_CC_CHANGE_RECHECK) {
    KeStallExecutionProcessor(USBC_ALERT_BC_LVL_STALL_US);
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &first);
    if (NT_SUCCESS(status)) {
      status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &second);
    }
    if (!NT_SUCCESS(status)) {
      return status;
    }
    if (((first ^ second) & USBC_FUSB_STATUS0_BC_LVL_MASK) != 0 ||
        ((first | second) & USBC_FUSB_STATUS0_ACTIVITY) != 0) {
      return STATUS_SUCCESS;
    }
    state = (uint32_t)(first & USBC_FUSB_STATUS0_BC_LVL_MASK);
  }

  if (tcpc->ActiveCc == USBC_CC_CC1) {
    cc1 = state;
  } else {
    cc2 = state;
  }
  tcpc->CcStatus = UsbcTcpcCcStatus(cc1, cc2, (tcpc->PresentRp != 0) ? 0u : 1u, 0);
  UsbcTraceCc(Ctx, before, tcpc->CcStatus);
  return STATUS_SUCCESS;
}

// ---- 告警的轨迹与发送结果 -------------------------------------------------------------------------------------------
// 往轨迹环里记一条上报的告警：A 是告警类型的枚举值，B 是告警附带的寄存器值（CC_STATUS、POWER_STATUS、FAULT_STATUS
// 之一），C、D 用于接收的消息。调用方持 SpbLock；写轨迹在 Log.Lock 之内完成，先 SpbLock 后 Log.Lock。
static void
UsbcAlertTrace (USBC_DEVICE *Ctx, uint32_t Type, uint32_t Value, uint32_t Frame, uint32_t Header)
{
  UsbcTrace(Ctx, USBC_TRACE_KIND_ALERT, Type, Value, Frame, Header);
}

// 一次发送的结果：按起始序列分计成功、失败，失败时每个 (起始序列, 消息类型) 只写一行日志，结果写进轨迹。
// 调用方持 SpbLock，且只在 TxPending 为 1 时调用。
static void
UsbcAlertTxResult (USBC_DEVICE *Ctx, uint32_t Result)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  uint32_t txClass = tcpc->TxSeq;
  uint32_t message = tcpc->TxHeader & 0x1Fu;

  tcpc->TxPending = 0;
  (void)UsbcTcpcTxCount(tcpc->TxSeqSuccess, tcpc->TxSeqFailed, txClass, Result);
  if (Result == USBC_TCPC_TX_RESULT_SUCCESS) {
    tcpc->TxSuccess++;
  } else if (Result == USBC_TCPC_TX_RESULT_FAILED) {
    tcpc->TxFailed++;
    if (txClass < USBC_TCPC_TX_CLASS_COUNT &&
        UsbcTcpcMarkOnce(&tcpc->TxFailLogged[txClass], message) != 0) {
      UsbcLog(Ctx, "W pd: transmit failed (sop %s, message %u, header 0x%04X, retries %u)",
              UsbcTcpcTxClassName(txClass), message, tcpc->TxHeader, tcpc->TxRetries);
    }
  } else {
    tcpc->TxDiscarded++;
  }
  UsbcTrace(Ctx, USBC_TRACE_KIND_TX_RESULT, Result, txClass, tcpc->TxHeader, tcpc->TxRetries);
}

// ---- 接收 FIFO ------------------------------------------------------------------------------------------------------
// 把接收 FIFO 里的包读完。GoodCRC 是本端发出的消息的应答，按它报发送成功（同一次发送只报一次）；其余每包一条
// 接收告警。调用方持 SpbLock。
static NTSTATUS
UsbcAlertReadFifo (USBC_DEVICE *Ctx, USBC_ALERT_BATCH *Batch)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  UCMTCPCI_PORT_CONTROLLER_ALERT_DATA *alert;
  UCMTCPCI_PORT_CONTROLLER_RECEIVE_BUFFER *receive;
  uint8_t status1 = 0;
  uint8_t head[3];
  uint8_t body[USBC_TCPC_TX_DATA_MAX + 4u];
  uint32_t frame;
  uint32_t remaining;
  uint32_t packets;
  NTSTATUS status = STATUS_SUCCESS;

  for (packets = 0; packets < 2u * USBC_ALERT_RX_MAX; packets++) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS1, &status1);
    if (!NT_SUCCESS(status) || (status1 & USBC_FUSB_STATUS1_RX_EMPTY) != 0) {
      break;
    }
    // 上限在读之前判：读 FIFOS 就把这一包从芯片里取走了，到了上限再读只能丢掉它。
    if (Batch->ReceiveCount >= USBC_ALERT_RX_MAX) {
      UsbcLog(Ctx, "W pd: more than %u messages in one pass, the rest stay in the fifo", USBC_ALERT_RX_MAX);
      break;
    }
    // 一包的开头：1 字节起始序列的令牌、2 字节消息头。
    status = UsbcFusbReadRegisters(Ctx, USBC_FUSB_REG_FIFOS, head, sizeof(head));
    if (!NT_SUCCESS(status)) {
      break;
    }
    frame = UsbcTcpcRxFrameType(head[0]);
    if (frame == USBC_TCPC_RX_INVALID) {
      // 读到的不是一包的开头：FIFO 里的内容已经对不上，清掉。令牌的取值写进日志，同一取值只写一次。
      UsbcLog(Ctx, "W pd: rx fifo out of step (token 0x%02X), flushed", head[0]);
      status = UsbcTcpcWrite(Ctx, USBC_FUSB_REG_CONTROL1,
                             (uint8_t)(UsbcTcpcControl1(tcpc->ReceiveDetect) | USBC_FUSB_CONTROL1_RX_FLUSH));
      break;
    }
    // 之后是数据对象与 4 字节 CRC。
    remaining = UsbcTcpcRxRemaining(&head[1]);
    status = UsbcFusbReadRegisters(Ctx, USBC_FUSB_REG_FIFOS, body, remaining);
    if (!NT_SUCCESS(status)) {
      break;
    }
    if (UsbcPdIsGoodCrc(&head[1]) != 0) {
      if (tcpc->TxPending != 0) {
        UsbcAlertTxResult(Ctx, USBC_TCPC_TX_RESULT_SUCCESS);
        (void)UsbcAlertAdd(Batch, UcmTcpciPortControllerAlertTransmitSOPMessageSuccessful);
        UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertTransmitSOPMessageSuccessful, 0, 0, 0);
      }
      continue;
    }
    receive = &Batch->Receive[Batch->ReceiveCount];
    RtlZeroMemory(receive, sizeof(*receive));
    receive->ReceiveByteCount = UsbcTcpcRxByteCount(&head[1]);
    receive->ReceivedFrameType = (UINT8)frame;
    receive->Header[0] = head[1];
    receive->Header[1] = head[2];
    RtlCopyMemory(receive->DataObjects, body, remaining - 4u);
    alert = UsbcAlertAdd(Batch, UcmTcpciPortControllerAlertReceiveSOPMessageStatus);
    if (alert == NULL) {
      break;
    }
    alert->ReceiveBuffer = receive;
    Batch->ReceiveCount++;
    tcpc->RxMessages++;
    // 旁听这一包解 PD 合约（源能力与请求）：结论要用电压与电流。只算 SOP，GoodCRC 已在上面的分支继续。
    if (frame == USBC_TCPC_RX_SOP) {
      UsbcConnectPdMessage(Ctx, receive->Header, receive->DataObjects, remaining - 4u);
    }
    UsbcTrace(Ctx, USBC_TRACE_KIND_RX, frame,
              (uint32_t)head[1] | ((uint32_t)head[2] << 8), receive->ReceiveByteCount, 0);
    UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertReceiveSOPMessageStatus, 0, frame,
                   (uint32_t)head[1] | ((uint32_t)head[2] << 8));
  }
  if (!NT_SUCCESS(status)) {
    tcpc->Failures++;
    tcpc->LastFailReg = USBC_FUSB_REG_FIFOS;
    tcpc->LastFailStatus = (uint32_t)status;
    UsbcLog(Ctx, "W pd: rx fifo read failed (status 0x%08X)", (uint32_t)status);
  }
  return status;
}

// 硬复位（收到或发完）之后：复位芯片的 PD 逻辑，并按端口控制器接口的规定关掉接收，等系统重新打开。
static void
UsbcAlertAfterHardReset (USBC_DEVICE *Ctx)
{
  // 与拔出时关 PD 投递共用一份实现（tcpci.c 的 UsbcTcpcPdDeliveryOffLocked）：复位 PD 逻辑、清收发 FIFO、
  // 关 AUTO_GCRC 并屏蔽 PD 的中断，避免两份写法再次分叉。
  (void)UsbcTcpcPdDeliveryOffLocked(Ctx, 1);
}

// ---- 告警处理 -------------------------------------------------------------------------------------------------------
// 一次告警处理分两段，两段之间必须放掉 SpbLock：持锁段读寄存器、改状态、装批次；放锁段做拔出清理与上报告警。
// 放锁之后才上报：UcmTcpciCx 收到告警会立刻发新的硬件请求，请求的处理要取 SpbLock。
typedef struct _USBC_ALERT_WORK {
  USBC_ALERT_BATCH Batch;
  uint32_t DetachActions;   // USBC_DETACH_* 的位或：放锁段按它决定要不要做拔出清理
} USBC_ALERT_WORK;

// 持锁段：读三个状态寄存器、按当前的屏蔽值算事件、改 USBC_TCPC、把要上报的告警装进 Work->Batch。
// 调用方持 SpbLock，这一段不调 UcmTcpciPortControllerAlert（上报在放锁段里做）。
// 返回 1 表示处理完，调用方放锁后要走放锁段；返回 0 表示芯片没有就绪或三个状态寄存器读不出来，这一次没有
// 要上报的告警，调用方只放锁。
static uint32_t
UsbcAlertDispatchLocked (USBC_DEVICE *Ctx, uint32_t InterruptA, uint32_t InterruptB, uint32_t Interrupt,
                         USBC_ALERT_WORK *Work)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  USBC_ALERT_BATCH *batch = &Work->Batch;
  UCMTCPCI_PORT_CONTROLLER_ALERT_DATA *alert;
  USBC_TCPC_MASKS masks;
  uint32_t events;
  uint8_t status0 = 0;
  uint8_t status1 = 0;
  uint8_t status1a = 0;
  uint8_t before;
  uint32_t wasAttached;
  NTSTATUS status;

  tcpc->LastInterruptA = InterruptA;
  tcpc->LastInterruptB = InterruptB;
  tcpc->LastInterrupt = Interrupt;
  if (tcpc->ChipReady == 0) {
    return 0;
  }
  status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &status0);
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS1, &status1);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS1A, &status1a);
  }
  if (!NT_SUCCESS(status)) {
    return 0;
  }
  tcpc->LastStatus0 = status0;
  tcpc->LastStatus1 = status1;
  tcpc->LastTogSs = (uint32_t)((status1a >> 3) & 0x7u);

  // 与当前屏蔽值的反码取交，得到"已打开的位"；其余位既不处理，也不计进 CcUnhandled。
  masks = UsbcTcpcMasks(tcpc->Toggling, tcpc->Attached, tcpc->PresentRp, tcpc->ReceiveDetect, tcpc->VbusDetect,
                        tcpc->CcRecheckPending);
  events = UsbcTcpcAlertsFromInterrupts(UsbcTcpcOpenBits(InterruptA, masks.MaskA),
                                        UsbcTcpcOpenBits(InterruptB, masks.MaskB),
                                        UsbcTcpcOpenBits(Interrupt, masks.Mask));

  // 本驱动不打开、也不处理的位：软复位相关的两位与 CRC_CHK、ALERT、WAKE。ACTIVITY 在待重测时打开，由本函数
  // 触发补测，不算未处理。只在这些位"已打开"时才算一次未处理。取值在 USBC_STATE 的 CcLastInterruptA、
  // CcLastInterrupt 里：写进日志行会让每一行都不同，
  // 去重命不中。
  if (UsbcTcpcUnhandledOpenBits(InterruptA, Interrupt, &masks) != 0) {
    tcpc->Unhandled++;
    UsbcLog(Ctx, "W cc: interrupt bits not handled (see CcLastInterruptA, CcLastInterrupt)");
  }

  // CC：轮询的结果，或有对端期间通信用的 CC 上的变化。
  before = tcpc->CcStatus;
  wasAttached = tcpc->Attached;
  if ((events & USBC_ALERT_TOGDONE) != 0) {
    (void)UsbcAlertToggleDone(Ctx, tcpc->LastTogSs);
  } else if (tcpc->Attached != 0 && tcpc->Toggling == 0) {
    (void)UsbcAlertCcChange(Ctx, events, status0);
  }
  // 角色改变时 ACTIVITY 为 1 会留下待重测；ACTIVITY 停止产生的中断（或任何下一次告警）到这里补测。
  if (tcpc->CcRecheckPending != 0 && tcpc->Attached != 0 && tcpc->Toggling == 0) {
    (void)UsbcTcpcRefreshAttached(Ctx);
  }
  if (before != tcpc->CcStatus) {
    // 计数、关 PD 投递与是否清连接状态都由同一份纯函数判定： CC 开路这一次与随后系统
    // 重新开始找对端属于同一次拔出，不能各计一次。
    Work->DetachActions = UsbcTcpcDetachLocked(Ctx, before, wasAttached);
    alert = UsbcAlertAdd(batch, UcmTcpciPortControllerAlertCCStatus);
    if (alert != NULL) {
      alert->CCStatus.AsUInt8 = tcpc->CcStatus;
      UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertCCStatus, alert->CCStatus.AsUInt8, 0, 0);
    }
  }

  if ((events & USBC_ALERT_VBUSOK) != 0) {
    alert = UsbcAlertAdd(batch, UcmTcpciPortControllerAlertPowerStatus);
    if (alert != NULL) {
      alert->PowerStatus.AsUInt8 = UsbcTcpcPowerStatus(status0, tcpc->VbusDetect, tcpc->SourcingVbus,
                                                       tcpc->SinkingVbus, tcpc->Vconn & tcpc->Attached);
      UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertPowerStatus, alert->PowerStatus.AsUInt8, 0, 0);
    }
  }

  if ((events & USBC_ALERT_HARD_RESET) != 0) {
    tcpc->HardResetsReceived++;
    UsbcAlertAfterHardReset(Ctx);
    (void)UsbcAlertAdd(batch, UcmTcpciPortControllerAlertReceivedHardReset);
    UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertReceivedHardReset, 0, 0, 0);
  }
  if ((events & USBC_ALERT_HARD_SENT) != 0) {
    // 先记这一笔发送成功，再复位芯片：复位把 TxPending 清 0，之后再判就判不出来。
    if (tcpc->TxPending != 0) {
      UsbcAlertTxResult(Ctx, USBC_TCPC_TX_RESULT_SUCCESS);
    }
    UsbcAlertAfterHardReset(Ctx);
    (void)UsbcAlertAdd(batch, UcmTcpciPortControllerAlertTransmitSOPMessageSuccessful);
    UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertTransmitSOPMessageSuccessful, 0, 0, 0);
  }
  if ((events & USBC_ALERT_TX_FAILED) != 0 && tcpc->TxPending != 0) {
    UsbcAlertTxResult(Ctx, USBC_TCPC_TX_RESULT_FAILED);
    (void)UsbcAlertAdd(batch, UcmTcpciPortControllerAlertTransmitSOPMessageFailed);
    UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertTransmitSOPMessageFailed, 0, 0, 0);
  }
  if ((events & USBC_ALERT_TX_DISCARDED) != 0 && tcpc->TxPending != 0) {
    UsbcAlertTxResult(Ctx, USBC_TCPC_TX_RESULT_DISCARDED);
    (void)UsbcAlertAdd(batch, UcmTcpciPortControllerAlertTransmitSOPMessageDiscarded);
    UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertTransmitSOPMessageDiscarded, 0, 0, 0);
  }
  if ((events & USBC_ALERT_RX_FIFO) != 0) {
    (void)UsbcAlertReadFifo(Ctx, batch);
  }
  // 发送成功的中断到了、FIFO 里却没有读到 GoodCRC（两者的先后偶尔颠倒，GoodCRC 已在上一次被读走）：
  // 这一次发送还没有报过结果时报成功。
  if ((events & USBC_ALERT_TX_SUCCESS) != 0 && tcpc->TxPending != 0) {
    UsbcAlertTxResult(Ctx, USBC_TCPC_TX_RESULT_SUCCESS);
    (void)UsbcAlertAdd(batch, UcmTcpciPortControllerAlertTransmitSOPMessageSuccessful);
    UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertTransmitSOPMessageSuccessful, 0, 0, 0);
  }
  if ((status1 & USBC_FUSB_STATUS1_RX_FULL) != 0) {
    (void)UsbcAlertAdd(batch, UcmTcpciPortControllerAlertRxBufferOverflow);
    UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertRxBufferOverflow, 0, 0, 0);
  }
  if ((events & USBC_ALERT_FAULT) != 0) {
    tcpc->Faults++;
    UsbcLog(Ctx, "W vconn: over-current or over-temperature reported by the fusb302");
    alert = UsbcAlertAdd(batch, UcmTcpciPortControllerAlertFault);
    if (alert != NULL) {
      alert->FaultStatus.AsUInt8 = USBC_TCPC_FAULT_VCONN_OVERCURRENT;
      UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertFault, alert->FaultStatus.AsUInt8, 0, 0);
    }
  }
  return 1;
}

// 放锁段：拔出时先收回 DP 授权，再上报告警，最后把留存的中断位按一次新的告警输入处理。调用方不持 SpbLock。
static void
UsbcAlertDispatchUnlocked (USBC_DEVICE *Ctx, USBC_ALERT_WORK *Work)
{
  if ((Work->DetachActions & USBC_DETACH_ALT) != 0) {
    UsbcAltDetach(Ctx);
  }
  UsbcAlertSend(Ctx, &Work->Batch);

  // 复核不通过而重新开始轮询时，开始轮询之前读清中断寄存器可能留下 VBUSOK 或 OCP_TEMP。
  // 这两位与刚结束的连接无关，不能随其余位丢掉；取出后按一次新的告警输入处理。
  {
    uint32_t heldA = 0;
    uint32_t held = 0;

    UsbcTcpcTakeHeldInterrupts(Ctx, &heldA, &held);
    if ((heldA | held) != 0) {
      UsbcAlertDispatch(Ctx, heldA, 0, held);
    }
  }
}

// 处理一次读到的三个中断寄存器：取锁、持锁段、放锁、放锁段。中断回调、定时轮询与留存位都走这里。
void
UsbcAlertDispatch (USBC_DEVICE *Ctx, uint32_t InterruptA, uint32_t InterruptB, uint32_t Interrupt)
{
  USBC_ALERT_WORK work;
  uint32_t handled;

  RtlZeroMemory(&work, sizeof(work));
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  handled = UsbcAlertDispatchLocked(Ctx, InterruptA, InterruptB, Interrupt, &work);
  WdfWaitLockRelease(Ctx->SpbLock);
  if (handled == 0) {
    return;
  }
  UsbcAlertDispatchUnlocked(Ctx, &work);
}

// 诊断请求用的入口：读一份 FUSB302 快照，并把快照读掉的中断位交给告警处理的持锁段。
// 次序：锁外先清零快照并写好头部（UsbcFusbSnapshotInit，不碰硬件）；锁外打开 I2C 目标（UsbcSpbEnsureOpen
// 自己取锁）；取锁；读快照的只读段；有待处理的中断位时在同一把锁里调持锁段；放锁；处理了中断位时走放锁段；
// 最后写快照的解码与日志（写日志要取日志锁，放在锁外）。
// 读快照与处理中断位必须在同一段锁里：三个中断寄存器读后清零，两次持锁之间中断回调与系统的 SET_TRANSMIT 都能
// 插进来，而 TX_SUCCESS 只按 TxPending 判，旧位会记到下一笔发送上。
// 初始化必须在打开之前：打开失败时本函数直接返回，只读段走不到，而调用方交出去的是它自己的栈变量
// （usbc/diag.c 的 UsbcHandleGetFusb），没有初始化就会把未初始化的内核栈内存交给用户态。
NTSTATUS
UsbcAlertFusbSnapshot (USBC_DEVICE *Ctx, USBC_FUSB_SNAPSHOT *Snapshot)
{
  USBC_FUSB_READ_FAILS fails;
  USBC_ALERT_WORK work;
  uint32_t handled = 0;
  NTSTATUS status;

  RtlZeroMemory(&work, sizeof(work));
  RtlZeroMemory(&fails, sizeof(fails));

  // 失败路径也要交出一份空的快照：失败只计数，快照留空。
  UsbcFusbSnapshotInit(Snapshot);

  // 没有可打开的目标时一个寄存器也读不到；已读到的次数与失败次数都在 USBC_STATE 里。
  status = UsbcSpbEnsureOpen(Ctx);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "W fusb: snapshot skipped (spb not open, status 0x%08X)", (uint32_t)status);
    return status;
  }

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  status = UsbcFusbSnapshotReadLocked(Ctx, Snapshot, &fails);
  if (UsbcFusbPendingAlerts(Snapshot->ValidMask, Snapshot->Raw) != 0) {
    handled = UsbcAlertDispatchLocked(Ctx, Snapshot->Raw[USBC_FUSB_IDX_INTERRUPTA],
                                      Snapshot->Raw[USBC_FUSB_IDX_INTERRUPTB],
                                      Snapshot->Raw[USBC_FUSB_IDX_INTERRUPT], &work);
  }
  WdfWaitLockRelease(Ctx->SpbLock);

  if (handled != 0) {
    UsbcAlertDispatchUnlocked(Ctx, &work);
  }
  UsbcFusbSnapshotReport(Ctx, Snapshot, &fails);
  return status;
}

// 硬件请求改了 CC 的状态之后报告一次 CC_STATUS。
void
UsbcAlertSendCcStatus (USBC_DEVICE *Ctx)
{
  USBC_ALERT_BATCH batch;
  UCMTCPCI_PORT_CONTROLLER_ALERT_DATA *alert;

  batch.Count = 0;
  batch.ReceiveCount = 0;
  alert = UsbcAlertAdd(&batch, UcmTcpciPortControllerAlertCCStatus);
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  alert->CCStatus.AsUInt8 = Ctx->Tcpc.CcStatus;
  UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertCCStatus, alert->CCStatus.AsUInt8, 0, 0);
  WdfWaitLockRelease(Ctx->SpbLock);
  UsbcAlertSend(Ctx, &batch);
}

// 硬件请求改了电源状态（开关 5V、VCONN、VBUS 检测、受电）之后报告一次 POWER_STATUS。
void
UsbcAlertSendPowerStatus (USBC_DEVICE *Ctx)
{
  USBC_TCPC *tcpc = &Ctx->Tcpc;
  USBC_ALERT_BATCH batch;
  UCMTCPCI_PORT_CONTROLLER_ALERT_DATA *alert;
  uint8_t status0 = 0;
  NTSTATUS status;

  batch.Count = 0;
  batch.ReceiveCount = 0;
  alert = UsbcAlertAdd(&batch, UcmTcpciPortControllerAlertPowerStatus);
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_STATUS0, &status0);
  if (NT_SUCCESS(status)) {
    tcpc->LastStatus0 = status0;
    alert->PowerStatus.AsUInt8 = UsbcTcpcPowerStatus(status0, tcpc->VbusDetect, tcpc->SourcingVbus,
                                                     tcpc->SinkingVbus, tcpc->Vconn & tcpc->Attached);
    UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertPowerStatus, alert->PowerStatus.AsUInt8, 0, 0);
  }
  WdfWaitLockRelease(Ctx->SpbLock);
  if (NT_SUCCESS(status)) {
    UsbcAlertSend(Ctx, &batch);
  }
}

// 线缆复位写进 FIFO 之后报发送成功：它没有应答，芯片不给结果。
void
UsbcAlertSendTransmitSuccess (USBC_DEVICE *Ctx)
{
  USBC_ALERT_BATCH batch;

  batch.Count = 0;
  batch.ReceiveCount = 0;
  (void)UsbcAlertAdd(&batch, UcmTcpciPortControllerAlertTransmitSOPMessageSuccessful);
  // 计数与中断回调里的发送结果同属 SpbLock 保护的状态。
  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  Ctx->Tcpc.TxSuccess++;
  WdfWaitLockRelease(Ctx->SpbLock);
  UsbcAlertTrace(Ctx, UcmTcpciPortControllerAlertTransmitSOPMessageSuccessful, 0, 0, 0);
  UsbcAlertSend(Ctx, &batch);
}

// ---- 读中断寄存器 ---------------------------------------------------------------------------------------------------
// 读三个中断寄存器（读后清零）。读完 INT_N 回到高电平，电平触发的中断不会重入。
static NTSTATUS
UsbcAlertReadInterrupts (USBC_DEVICE *Ctx, uint8_t *InterruptA, uint8_t *InterruptB, uint8_t *Interrupt)
{
  NTSTATUS status;

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);
  status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_INTERRUPTA, InterruptA);
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_INTERRUPTB, InterruptB);
  }
  if (NT_SUCCESS(status)) {
    status = UsbcTcpcRead(Ctx, USBC_FUSB_REG_INTERRUPT, Interrupt);
  }
  WdfWaitLockRelease(Ctx->SpbLock);
  return status;
}

// ---- 中断对象 -------------------------------------------------------------------------------------------------------
// 中断对象由框架管：进入 D0 时连接并打开，离开 D0 时关闭并断开，驱动不调 WdfInterruptDisable、WdfInterruptEnable。
// 中断回调读不出三个中断寄存器时只排一次工作项，由它请框架重启设备，原因见下面的注释。
static VOID
UsbcEvtInterruptWorkItem (WDFINTERRUPT Interrupt, WDFOBJECT AssociatedObject)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(WdfInterruptGetDevice(Interrupt));

  UNREFERENCED_PARAMETER(AssociatedObject);

  // 先写日志再报失败：报失败之后框架随时可能开始拆除设备，日志环随设备对象重建。
  UsbcLog(ctx, "W cc: the fusb interrupt registers could not be read and INT_N stays low (i2c target closed or a transfer failed); reporting the device failed so that the framework restarts it (WdfDeviceSetFailed, WdfDeviceFailedAttemptRestart)");
  // 不在这个工作项里关中断对象：WdfInterruptDisable 断开中断时冲刷中断对象的工作项（WDF 的 interruptobject.cpp，
  // Disconnect 调 FlushQueuedWorkitem），冲刷调 fxsystemworkitem.cpp 的 WaitForExit，而它等的那个事件在回调返回
  // 之后、运行计数回到 0 且没有再排队时才置位（同文件的 WorkItemHandler）。工作项在自己的回调里等它，永远等不到，
  // 于是中断对象关不掉、离开 D0 的电源请求也完不成。
  // 请框架重启设备：WdfDeviceSetFailed 的上限是 DISPATCH_LEVEL，它把设备记为失败，拆除与重新枚举由框架另起请求
  // 进行，不在这里等，本工作项随即返回。这是微软 UcmTcpciCx 客户端示例在 I2C 无响应时的第二条路（I2C.cpp 的
  // I2CPerformDeviceReset：平台级复位不可用或失败时调 WdfDeviceSetFailed）。
  WdfDeviceSetFailed(WdfInterruptGetDevice(Interrupt), WdfDeviceFailedAttemptRestart);
}

NTSTATUS
UsbcAlertCreate (USBC_DEVICE *Ctx)
{
  WDF_INTERRUPT_CONFIG config;
  NTSTATUS status;

  if (Ctx->AlertInterruptRaw == NULL || Ctx->AlertInterruptTranslated == NULL) {
    // 资源分类通过后两条描述符都在；走到这里说明分类与建中断的先后出了内部错误，建不了。
    UsbcLog(Ctx, "E cc: interrupt create skipped (no interrupt descriptor)");
    return STATUS_INVALID_PARAMETER;
  }

  WDF_INTERRUPT_CONFIG_INIT(&config, UsbcEvtInterruptIsr, NULL);
  config.PassiveHandling = TRUE;
  config.EvtInterruptWorkItem = UsbcEvtInterruptWorkItem;
  // 在 EvtDevicePrepareHardware 里建中断时，WDF_INTERRUPT_CONFIG 的 InterruptRaw 与 InterruptTranslated
  // 必须取 _CRS 的中断描述符：两者为 NULL 时 WdfInterruptCreate 回 STATUS_INVALID_DEVICE_STATE
  // （0xC0000184）。要求见 WDK 的 wdfinterrupt.h 对这两个成员的注释（"only used when interrupt is created in
  // EvtDevicePrepareHardware callback"）与 WdfInterruptCreate 的文档（learn.microsoft.com，
  // STATUS_INVALID_DEVICE_STATE 一条）。
  config.InterruptRaw = Ctx->AlertInterruptRaw;
  config.InterruptTranslated = Ctx->AlertInterruptTranslated;

  status = WdfInterruptCreate(Ctx->Device, &config, WDF_NO_OBJECT_ATTRIBUTES, &Ctx->AlertInterrupt);
  if (!NT_SUCCESS(status)) {
    Ctx->AlertInterrupt = NULL;
    UsbcLog(Ctx, "E cc: interrupt create failed (status 0x%08X)", (uint32_t)status);
    return status;
  }
  Ctx->AlertCreated = 1;
  UsbcLog(Ctx, "I cc: interrupt created (gpio-int, passive)");
  return STATUS_SUCCESS;
}

// 中断回调：读三个中断寄存器，交给告警处理。
static BOOLEAN
UsbcEvtInterruptIsr (WDFINTERRUPT Interrupt, ULONG MessageId)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(WdfInterruptGetDevice(Interrupt));
  uint8_t interruptA = 0;
  uint8_t interruptB = 0;
  uint8_t interrupt = 0;

  UNREFERENCED_PARAMETER(MessageId);

  ctx->Tcpc.Interrupts++;
  if (!NT_SUCCESS(UsbcAlertReadInterrupts(ctx, &interruptA, &interruptB, &interrupt))) {
    // 读失败的原因由读函数写在前面。读不出中断寄存器就清不掉它们：INT_N 一直是低，框架离开 D0、断开中断对象
    // 之前电平中断仍会重入，每次照样读一次。只有第一次读失败排工作项去请框架重启设备，之后不再排。
    if (InterlockedCompareExchange(&ctx->AlertRestartRequested, 1, 0) == 0) {
      (void)WdfInterruptQueueWorkItemForIsr(Interrupt);
    }
    return TRUE;
  }
  UsbcAlertDispatch(ctx, interruptA, interruptB, interrupt);
  return TRUE;
}

// ---- 退到轮询的定时器 -----------------------------------------------------------------------------------------------
// 中断对象建不起来时用：定时读 FUSB302 的中断寄存器并交给告警处理。定时器是一次性的，回调读完自己把下一轮
// 装上；这样一次处理全部做完之后才开始下一轮，回调不会重入。

NTSTATUS
UsbcCcPollTimerCreate (WDFDEVICE Device, USBC_DEVICE *Ctx)
{
  WDF_TIMER_CONFIG config;
  WDF_OBJECT_ATTRIBUTES attributes;

  WDF_TIMER_CONFIG_INIT(&config, UsbcCcPollTimerEvt);
  // 回调要持 SpbLock 做同步 I2C，必须运行在 PASSIVE_LEVEL：ExecutionLevel 为 Passive 时 AutomaticSerialization
  // 必须为 FALSE，否则 WdfTimerCreate 回 STATUS_WDF_INCOMPATIBLE_EXECUTION_LEVEL。
  config.AutomaticSerialization = FALSE;
  WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
  attributes.ParentObject = Device;
  attributes.ExecutionLevel = WdfExecutionLevelPassive;
  return WdfTimerCreate(&config, &attributes, &Ctx->CcPollTimer);
}

// 进入 D0 时把定时器装上。中断对象可用时不装：告警由中断驱动，定时器不需要运行。
void
UsbcCcPollStart (USBC_DEVICE *Ctx)
{
  if (Ctx->CcFallbackPolling == 0 || Ctx->CcPollTimer == NULL) {
    return;
  }
  Ctx->CcPollTimerRun = 1;
  // 到期时间用负数表示相对当前时刻，单位 100 ns。
  WdfTimerStart(Ctx->CcPollTimer, -(LONGLONG)(USBC_CC_POLL_TICK_MS * 10000u));
  UsbcLog(Ctx, "I cc: timer polling started (%u ms per read of the fusb interrupt registers)",
          USBC_CC_POLL_TICK_MS);
}

// 离开 D0 时停。先清 Run 再停：正在运行的回调读完就不再自装；等它返回，随后的停止才能安全拿 SpbLock。
void
UsbcCcPollStop (USBC_DEVICE *Ctx)
{
  if (Ctx->CcPollTimer == NULL || Ctx->CcFallbackPolling == 0) {
    return;
  }
  Ctx->CcPollTimerRun = 0;
  WdfTimerStop(Ctx->CcPollTimer, TRUE);
  UsbcLog(Ctx, "I cc: timer polling stopped (d0 exit)");
}

static VOID
UsbcCcPollTimerEvt (WDFTIMER Timer)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(WdfTimerGetParentObject(Timer));
  uint8_t interruptA = 0;
  uint8_t interruptB = 0;
  uint8_t interrupt = 0;

  if (UsbcCcPollRearm(ctx->CcFallbackPolling, ctx->CcPollTimerRun) == 0) {
    // 中断对象已可用或已离开 D0：不再自装，定时器就此停。
    return;
  }
  if (UsbcCcPollTickRuns(ctx->CcFallbackPolling, ctx->SpbOpen, ctx->CcPollTimerRun) != 0) {
    ctx->CcPollTicks++;
    // 读失败只记日志（读函数里写），下一轮再试；三个寄存器都是 0 时没有要处理的事。
    if (NT_SUCCESS(UsbcAlertReadInterrupts(ctx, &interruptA, &interruptB, &interrupt)) &&
        (interruptA | interruptB | interrupt) != 0) {
      UsbcAlertDispatch(ctx, interruptA, interruptB, interrupt);
    }
  }
  // 到期时间用负数表示相对当前时刻，单位 100 ns。
  WdfTimerStart(ctx->CcPollTimer, -(LONGLONG)(USBC_CC_POLL_TICK_MS * 10000u));
}
