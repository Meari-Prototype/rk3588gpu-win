// diag.c：诊断设备接口、日志环、轨迹环与五个诊断请求（取状态、取日志、取轨迹、取 FUSB302 快照、取组合 PHY0 读数）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-CONN
//
// 本文件对应设计文档的 DPA-TC-CONN-DIAG。日志环 32 行，每行带序号与距驱动加载的毫秒数；同一原因的重复行只写
// 第一次，之后只把该行的重复计数加 1（去重按格式化后的整行文本与环里每一行比较，见 usbc_calc.h 的 UsbcLogAppend）。
// 轨迹环 256 项，不去重，每项带序号、毫秒时间与类别，回绕覆盖最旧的一项；它与日志环共用日志锁，但分开记账。
// 诊断请求经设备接口进入，访问控制由设备对象的安全描述符完成（INF 的 Security 项：仅 SYSTEM 与 Administrators）。
#include <ntddk.h>
#include <wdf.h>
#include <ntstrsafe.h>

// 生成驱动包的脚本写的版本头。USBC_STATE.DriverVersion 报的是它（usbc.h 的 usbc_ioctl.h 用它的值），所以放在 usbc.h 之前。
#include "usbcversion.h"
#include "usbc.h"

// 诊断设备接口类。数值与 usbc_ioctl.h 的 USBC_DIAG_INTERFACE_GUID_TEXT 相同，工具按该文本枚举。
static const GUID UsbcDiagInterfaceGuid = {
  0x5d0d4a3c, 0x3f1e, 0x4b2a, { 0x9c, 0x7d, 0x6e, 0x1a, 0x2b, 0x3c, 0x4d, 0x5e }
};

NTSTATUS
UsbcDiagInit (WDFDEVICE Device, USBC_DEVICE *Ctx)
{
  WDF_OBJECT_ATTRIBUTES attributes;
  NTSTATUS status;

  WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
  attributes.ParentObject = Device;

  status = WdfWaitLockCreate(&attributes, &Ctx->SpbLock);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  status = WdfWaitLockCreate(&attributes, &Ctx->Log.Lock);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  status = WdfWaitLockCreate(&attributes, &Ctx->PhyLock);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  status = WdfWaitLockCreate(&attributes, &Ctx->StateLock);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  status = WdfWaitLockCreate(&attributes, &Ctx->EventLock);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  status = WdfWaitLockCreate(&attributes, &Ctx->AlertLock);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  Ctx->Log.StartTime = (LONGLONG)KeQueryInterruptTime();
  return STATUS_SUCCESS;
}

NTSTATUS
UsbcDiagCreateInterface (WDFDEVICE Device)
{
  return WdfDeviceCreateDeviceInterface(Device, &UsbcDiagInterfaceGuid, NULL);
}

// 写一行日志。环里已有同一文本的行时不写新行，只把那一行的重复计数加 1（不论中间隔了多少别的行）。
void
UsbcLog (USBC_DEVICE *Ctx, const char *Format, ...)
{
  char text[USBC_LOG_LINE_MAX];
  LONGLONG now;
  uint32_t ms;
  va_list args;
  NTSTATUS status;

  if (Ctx->Log.Lock == NULL) {
    return;
  }

  va_start(args, Format);
  status = RtlStringCchVPrintfA(text, USBC_LOG_LINE_MAX, Format, args);
  va_end(args);
  if (!NT_SUCCESS(status)) {
    RtlStringCchCopyA(text, USBC_LOG_LINE_MAX, "E log: line truncated");
  }

  WdfWaitLockAcquire(Ctx->Log.Lock, NULL);
  Ctx->Log.Events++;
  now = (LONGLONG)KeQueryInterruptTime();
  ms = (now > Ctx->Log.StartTime) ? (uint32_t)((now - Ctx->Log.StartTime) / 10000) : 0;
  if (UsbcLogAppend(Ctx->Log.Lines, USBC_LOG_RING_LINES, &Ctx->Log.Head, ms, text) == USBC_LOG_REPEATED) {
    Ctx->Log.RepeatSkipped++;
  }
  WdfWaitLockRelease(Ctx->Log.Lock);
}

// 把环里的内容按写入顺序（最老的在前）抄到应答里。
void
UsbcLogSnapshot (USBC_DEVICE *Ctx, USBC_LOG_REPLY *Reply)
{
  uint32_t index;
  uint32_t oldest;

  RtlZeroMemory(Reply, sizeof(*Reply));
  Reply->Size = (uint32_t)sizeof(*Reply);

  if (Ctx->Log.Lock == NULL) {
    return;
  }

  WdfWaitLockAcquire(Ctx->Log.Lock, NULL);
  Reply->Count = Ctx->Log.Head.Count;
  Reply->Dropped = Ctx->Log.Head.Dropped;
  oldest = (Ctx->Log.Head.Next + USBC_LOG_RING_LINES - Ctx->Log.Head.Count) % USBC_LOG_RING_LINES;
  for (index = 0; index < Ctx->Log.Head.Count; index++) {
    Reply->Lines[index] = Ctx->Log.Lines[(oldest + index) % USBC_LOG_RING_LINES];
  }
  WdfWaitLockRelease(Ctx->Log.Lock);
}

// 停止行落盘。日志环随设备对象重建，设备停用后再启用读到的是新实例的环，旧实例写的停止行读不到。
// 这两行在停用时追加到 C:\rock5t\usbc\logs\usbc-kernel.log，判据在设备重启之后从文件读。
// 目录不存在时先建；每行带距驱动加载的秒与微秒，正文与日志环相同。只在 D0 退出（非系统关机）的
// PASSIVE_LEVEL 调用：系统关机时文件系统已关闭，驱动不发起文件 I/O。
#define USBC_STOP_LOG_DIR    L"\\??\\C:\\rock5t\\usbc"
#define USBC_STOP_LOG_SUBDIR L"\\??\\C:\\rock5t\\usbc\\logs"
#define USBC_STOP_LOG_FILE   L"\\??\\C:\\rock5t\\usbc\\logs\\usbc-kernel.log"

static BOOLEAN  mStopLogWarned;              // 写文件失败的原因只写第一次
static NTSTATUS mStopLogStatus;

// 建一层目录，已存在时什么也不做。
static NTSTATUS
UsbcMakeDirectory (PCWSTR Path)
{
  UNICODE_STRING name;
  OBJECT_ATTRIBUTES oa;
  IO_STATUS_BLOCK iosb;
  HANDLE handle = NULL;
  NTSTATUS status;

  RtlInitUnicodeString(&name, Path);
  InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  status = ZwCreateFile(&handle, FILE_LIST_DIRECTORY | SYNCHRONIZE, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN_IF,
                        FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
  if (NT_SUCCESS(status)) {
    ZwClose(handle);
  }
  return status;
}

// 把一条停止行追加到盘上的日志文件。打开或写入失败时在内存日志环里写一行原因（同一状态只写第一次），
// 停止行本身仍留在环里。
void
UsbcStopLog (USBC_DEVICE *Ctx, const char *Text)
{
  UNICODE_STRING name;
  OBJECT_ATTRIBUTES oa;
  IO_STATUS_BLOCK iosb;
  HANDLE file = NULL;
  LARGE_INTEGER offset;
  LONGLONG now;
  char line[USBC_LOG_LINE_MAX + 48];
  size_t length = 0;
  NTSTATUS status;

  if (Ctx->StopLogToFile == 0 || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return;
  }

  status = UsbcMakeDirectory(USBC_STOP_LOG_DIR);
  if (NT_SUCCESS(status)) {
    status = UsbcMakeDirectory(USBC_STOP_LOG_SUBDIR);
  }
  if (NT_SUCCESS(status)) {
    RtlInitUnicodeString(&name, USBC_STOP_LOG_FILE);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwCreateFile(&file, FILE_APPEND_DATA | SYNCHRONIZE, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN_IF,
                          FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH | FILE_NON_DIRECTORY_FILE, NULL, 0);
  }
  if (NT_SUCCESS(status)) {
    // 与日志环同一时间基准（距驱动加载），判据按这两行判断停止的先后与耗时；早于 StartTime 时按 0。
    now = (LONGLONG)KeQueryInterruptTime() - Ctx->Log.StartTime;
    if (now < 0) {
      now = 0;
    }
    status = RtlStringCbPrintfA(line, sizeof(line), "[%6llu.%06llu] %s\r\n",
                                (ULONG64)(now / 10000000), (ULONG64)((now % 10000000) / 10), Text);
    if (NT_SUCCESS(status)) {
      (VOID)RtlStringCbLengthA(line, sizeof(line), &length);
      offset.QuadPart = -1;                  // -1 即文件末尾（FILE_WRITE_TO_END_OF_FILE）
      status = ZwWriteFile(file, NULL, NULL, NULL, &iosb, line, (ULONG)length, &offset, NULL);
    }
    ZwClose(file);
  }
  if (!NT_SUCCESS(status) && (!mStopLogWarned || status != mStopLogStatus)) {
    mStopLogWarned = TRUE;
    mStopLogStatus = status;
    UsbcLog(Ctx, "W log: stop line not written to C:\\rock5t\\usbc\\logs\\usbc-kernel.log (status 0x%08X), "
            "the line stays in the memory ring", (uint32_t)status);
  }
}

// 往轨迹环里写一项。与日志相同，Ms 是距驱动加载的毫秒数；不去重，环满时覆盖最旧的一项。
void
UsbcTrace (USBC_DEVICE *Ctx, uint32_t Kind, uint32_t A, uint32_t B, uint32_t C, uint32_t D)
{
  LONGLONG now;
  uint32_t ms;

  if (Ctx->Log.Lock == NULL) {
    return;
  }
  WdfWaitLockAcquire(Ctx->Log.Lock, NULL);
  now = (LONGLONG)KeQueryInterruptTime();
  ms = (now > Ctx->Log.StartTime) ? (uint32_t)((now - Ctx->Log.StartTime) / 10000) : 0;
  (void)UsbcTraceAppend(Ctx->Trace.Entries, USBC_TRACE_RING_ENTRIES, &Ctx->Trace.Head, ms, Kind, A, B, C, D);
  WdfWaitLockRelease(Ctx->Log.Lock);
}

// CC 状态变了之后记一项：改动前后的 CC_STATUS，以及当时的有对端、电源角色与通信用的 CC。
// 调用方持 SpbLock，取值在调用时已经更新。
void
UsbcTraceCc (USBC_DEVICE *Ctx, uint32_t Before, uint32_t After)
{
  if (Before == After) {
    return;
  }
  UsbcTrace(Ctx, USBC_TRACE_KIND_CC, Before, After,
            ((Ctx->Tcpc.Attached != 0) ? 1u : 0u) | ((Ctx->Tcpc.PresentRp != 0) ? 2u : 0u) |
            ((Ctx->Tcpc.ActiveCc & 0x3u) << 2), 0);
}

// 把轨迹环里的内容按写入顺序（最老的在前）抄到应答里。
void
UsbcTraceSnapshot (USBC_DEVICE *Ctx, USBC_TRACE_REPLY *Reply){
  uint32_t index;
  uint32_t oldest;

  RtlZeroMemory(Reply, sizeof(*Reply));
  Reply->Size = (uint32_t)sizeof(*Reply);
  Reply->Version = USBC_TRACE_VERSION;

  if (Ctx->Log.Lock == NULL) {
    return;
  }

  WdfWaitLockAcquire(Ctx->Log.Lock, NULL);
  Reply->Count = Ctx->Trace.Head.Count;
  Reply->Dropped = Ctx->Trace.Head.Dropped;
  oldest = (Ctx->Trace.Head.Next + USBC_TRACE_RING_ENTRIES - Ctx->Trace.Head.Count) % USBC_TRACE_RING_ENTRIES;
  for (index = 0; index < Ctx->Trace.Head.Count; index++) {
    Reply->Entries[index] = Ctx->Trace.Entries[(oldest + index) % USBC_TRACE_RING_ENTRIES];
  }
  WdfWaitLockRelease(Ctx->Log.Lock);
}

void
UsbcDiagFillState (USBC_DEVICE *Ctx, USBC_STATE *State)
{
  RtlZeroMemory(State, sizeof(*State));
  State->Size = (uint32_t)sizeof(*State);
  State->Version = USBC_STATE_VERSION;
  State->DriverVersion = USBC_DRIVER_VERSION;
  State->DeviceState = Ctx->DeviceState;
  State->ResourcesOk = Ctx->ResourcesOk;
  State->Missing = Ctx->Missing;
  State->Counts = Ctx->Counts;
  State->SpbOpen = Ctx->SpbOpen;
  State->SpbOpenAttempts = Ctx->SpbOpenAttempts;
  State->SpbOpenFailures = Ctx->SpbOpenFailures;
  State->SpbLastStatus = Ctx->SpbLastStatus;
  State->DiagRequests = Ctx->DiagRequests;
  State->LogLines = Ctx->Log.Events;
  State->LogRepeatSkipped = Ctx->Log.RepeatSkipped;
  State->LogDropped = Ctx->Log.Head.Dropped;
  State->LogRingCount = Ctx->Log.Head.Count;
  State->FusbDeviceId = Ctx->FusbDeviceId;
  State->FusbDeviceIdOk = Ctx->FusbDeviceIdOk;
  State->FusbSnapshots = Ctx->FusbSnapshots;
  State->FusbReadFailures = Ctx->FusbReadFailures;
  State->FusbAlertsSwallowed = Ctx->FusbAlertsSwallowed;
  // Cc 开头的字段按端口控制器接口映射取对应的状态；不再使用的几个保持 0。
  State->CcPolling = Ctx->Tcpc.Toggling;
  State->CcAttached = Ctx->Tcpc.Attached;
  State->CcDirection = Ctx->Tcpc.ActiveCc;
  State->CcAttachCount = Ctx->Tcpc.AttachCount;
  State->CcDetachCount = Ctx->Tcpc.DetachCount;
  State->CcInterrupts = Ctx->Tcpc.Interrupts;
  State->CcUnhandled = Ctx->Tcpc.Unhandled;
  State->CcFailures = Ctx->Tcpc.Failures;
  State->CcPollRestarts = Ctx->Tcpc.ToggleRestarts;
  State->CcAudioAccessories = Ctx->Tcpc.AudioAccessories;
  State->CcLastStatus = Ctx->Tcpc.LastFailStatus;
  State->CcLastReg = Ctx->Tcpc.LastFailReg;
  State->CcLastTogSs = Ctx->Tcpc.LastTogSs;
  State->CcLastInterruptA = Ctx->Tcpc.LastInterruptA;
  State->CcLastInterrupt = Ctx->Tcpc.LastInterrupt;
  State->CcLastStatus0 = Ctx->Tcpc.LastStatus0;
  State->PhyMapped = Ctx->PhyMapped;
  State->PhyProbes = Ctx->PhyProbes;
  State->PhyMapFailures = Ctx->PhyMapFailures;
  State->PhySkippedPma = Ctx->PhySkippedPma;
  State->PhySkippedVo0 = Ctx->PhySkippedVo0;
  State->PhyReuseFirmware = Ctx->PhyReuseFirmware;
  State->PhyMode = Ctx->PhyMode;
  State->PhyDirection = Ctx->PhyDirection;
  State->PhyDpLanes = Ctx->PhyDpLanes;
  State->PhyLcpllLocked = Ctx->PhyLcpllLocked;
  State->PhyRopllLocked = Ctx->PhyRopllLocked;
  State->PhySuperSpeedPort = Ctx->PhySuperSpeedPort;

  State->TcpcCreated = Ctx->Tcpc.Created;
  State->TcpcStarted = Ctx->Tcpc.Started;
  State->TcpcChipReady = Ctx->Tcpc.ChipReady;
  State->TcpcRoleControl = Ctx->Tcpc.RoleControl;
  State->TcpcTcpcControl = Ctx->Tcpc.TcpcControl;
  State->TcpcPowerControl = Ctx->Tcpc.PowerControl;
  State->TcpcMessageHeaderInfo = Ctx->Tcpc.MessageHeaderInfo;
  State->TcpcReceiveDetect = Ctx->Tcpc.ReceiveDetect;
  State->TcpcConfigStandardOutput = Ctx->Tcpc.ConfigStandardOutput;
  State->TcpcCcStatus = Ctx->Tcpc.CcStatus;
  State->TcpcPresentRp = Ctx->Tcpc.PresentRp;
  State->TcpcVbusDetect = Ctx->Tcpc.VbusDetect;
  State->TcpcSourcingVbus = Ctx->Tcpc.SourcingVbus;
  State->TcpcSinkingVbus = Ctx->Tcpc.SinkingVbus;
  State->TcpcVconn = Ctx->Tcpc.Vconn;
  State->TcpcRequests = Ctx->Tcpc.Requests;
  State->TcpcRejected = Ctx->Tcpc.Rejected;
  State->TcpcAlerts = Ctx->Tcpc.Alerts;
  State->TcpcRxMessages = Ctx->Tcpc.RxMessages;
  State->TcpcTxSuccess = Ctx->Tcpc.TxSuccess;
  State->TcpcTxFailed = Ctx->Tcpc.TxFailed;
  State->TcpcTxDiscarded = Ctx->Tcpc.TxDiscarded;
  State->TcpcHardResetsReceived = Ctx->Tcpc.HardResetsReceived;
  State->TcpcHardResetsSent = Ctx->Tcpc.HardResetsSent;
  State->TcpcVbusRefused = Ctx->Tcpc.VbusRefused;
  State->TcpcFaults = Ctx->Tcpc.Faults;
  State->TcpcLastIoctl = Ctx->Tcpc.LastIoctl;
  State->TcpcLastInterruptB = Ctx->Tcpc.LastInterruptB;
  State->TcpcLastStatus1 = Ctx->Tcpc.LastStatus1;

  State->GpioVbusOpen = Ctx->GpioVbus.Open;
  State->GpioSbuOpen = Ctx->GpioSbu.Open;
  State->GpioFailures = Ctx->GpioFailures;
  State->GpioLastStatus = Ctx->GpioLastStatus;
  State->VbusOn = Ctx->VbusOn;
  State->Sbu1 = Ctx->Sbu1;
  State->Sbu2 = Ctx->Sbu2;

  State->PhyCurMode = Ctx->Phy.Mode;
  State->PhyCurFlip = Ctx->Phy.Flip;
  State->PhyCurDpLanes = (Ctx->Phy.Mode != USBC_PHY_MODE_NONE) ? Ctx->Phy.Layout.DpLanes : 0;
  State->PhyReinits = Ctx->Phy.Reinits;
  State->PhyReinitRetries = Ctx->Phy.ReinitRetries;
  State->PhyReinitFailures = Ctx->Phy.ReinitFailures;
  State->PhyU3Disabled = Ctx->Phy.U3Disabled;
  State->PhyCdrLocked = Ctx->Phy.CdrLocked;
  State->PhyDpPowered = Ctx->Phy.DpPowered;
  State->PhyDpRate = (Ctx->Phy.RateIndex != USBC_PHY_RATE_INVALID) ? Ctx->Phy.RateIndex : 0;
  State->PhyDpActiveLanes = Ctx->Phy.ActiveLanes;
  State->PhyHpdHigh = Ctx->Phy.HpdHigh;
  State->PhyVoGrfPending = Ctx->Phy.VoGrfPending;
  State->PhyFailed = Ctx->Phy.Failed;
  State->PhyFailStep = Ctx->Phy.FailStep;
  State->PhyFailValue = Ctx->Phy.FailValue;

  State->AltAttached = Ctx->Alt.Attached;
  State->AltOrientation = Ctx->Alt.Orientation;
  State->AltDpEntered = Ctx->Alt.DpEntered;
  State->AltDpConfigured = Ctx->Alt.DpConfigured;
  State->AltPinAssignment = Ctx->Alt.PinAssignment;
  State->AltDpLanes = Ctx->Alt.DpLanes;
  State->AltHpdHigh = Ctx->Alt.HpdHigh;
  State->AltHpdSeq = Ctx->Alt.HpdSeq;
  State->AltIrqHpdSeq = Ctx->Alt.IrqHpdSeq;
  State->AltDisplayOut = Ctx->Alt.DisplayOut;
  State->AltSubscribers = ((Ctx->Alt.Subscribers[0].Callback != NULL) ? 1u : 0u) +
                          ((Ctx->Alt.Subscribers[1].Callback != NULL) ? 1u : 0u);
  State->AltEvents = Ctx->Alt.Events;

  State->TcpcTxSopSuccess = Ctx->Tcpc.TxSeqSuccess[USBC_TCPC_TX_CLASS_SOP];
  State->TcpcTxSopFailed = Ctx->Tcpc.TxSeqFailed[USBC_TCPC_TX_CLASS_SOP];
  State->TcpcTxSopPrimeSuccess = Ctx->Tcpc.TxSeqSuccess[USBC_TCPC_TX_CLASS_SOP_PRIME];
  State->TcpcTxSopPrimeFailed = Ctx->Tcpc.TxSeqFailed[USBC_TCPC_TX_CLASS_SOP_PRIME];
  State->TcpcTxSopDoublePrimeSuccess = Ctx->Tcpc.TxSeqSuccess[USBC_TCPC_TX_CLASS_SOP_DPRIME];
  State->TcpcTxSopDoublePrimeFailed = Ctx->Tcpc.TxSeqFailed[USBC_TCPC_TX_CLASS_SOP_DPRIME];
  State->TcpcTxHardResetSuccess = Ctx->Tcpc.TxSeqSuccess[USBC_TCPC_TX_CLASS_HARD_RESET];
  State->TcpcTxHardResetFailed = Ctx->Tcpc.TxSeqFailed[USBC_TCPC_TX_CLASS_HARD_RESET];
  State->TcpcTxCableResetSuccess = Ctx->Tcpc.TxSeqSuccess[USBC_TCPC_TX_CLASS_CABLE_RESET];
  State->TcpcTxCableResetFailed = Ctx->Tcpc.TxSeqFailed[USBC_TCPC_TX_CLASS_CABLE_RESET];
  State->TcpcTraceCount = Ctx->Trace.Head.Seq;
  State->TcpcTraceDropped = Ctx->Trace.Head.Dropped;

  // 最近一次接入的结论。与日志里的结论行同一组字段；跟踪中的接入还没有结论，这里读出的是上一次的。
  State->ConnectOutcome = Ctx->Connect.LastOutcome;
  State->ConnectStep = Ctx->Connect.LastStep;
  State->ConnectCc = Ctx->Connect.LastCc;
  State->ConnectOrientation = Ctx->Connect.LastOrientation;
  State->ConnectPresentRp = Ctx->Connect.LastPresentRp;
  State->ConnectElapsedMs = Ctx->Connect.LastElapsedMs;
  State->ConnectVoltageMv = Ctx->Connect.LastVoltageMv;
  State->ConnectCurrentMa = Ctx->Connect.LastCurrentMa;
  State->ConnectPdValid = Ctx->Connect.LastPdValid;
  State->ConnectDpEntered = Ctx->Connect.LastDpEntered;
  State->ConnectPinAssignment = Ctx->Connect.LastPinAssignment;
  State->ConnectLanes = Ctx->Connect.LastLanes;
  State->ConnectPhyFailStep = Ctx->Connect.LastPhyFailStep;
  State->ConnectPhyFailValue = Ctx->Connect.LastPhyFailValue;
  State->ConnectTimeMs = Ctx->Connect.LastTimeMs;
  State->ConnectCount = Ctx->Connect.LastCount;
}

static void
UsbcHandleGetState (USBC_DEVICE *Ctx, WDFREQUEST Request, size_t OutputBufferLength)
{
  USBC_STATE state;
  PVOID buffer;
  size_t size;
  NTSTATUS status;

  // 每次取状态时重试打开 I2C 目标：打开失败不影响设备启动，之后靠这里与 D0 重试。
  if (Ctx->ResourcesOk != 0) {
    (void)UsbcSpbEnsureOpen(Ctx);
  }

  UsbcDiagFillState(Ctx, &state);
  status = WdfRequestRetrieveOutputBuffer(Request, sizeof(state), &buffer, &size);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E ioctl: get-state output buffer too small (have %Iu, need %u)",
            OutputBufferLength, (uint32_t)sizeof(state));
    WdfRequestComplete(Request, STATUS_BUFFER_TOO_SMALL);
    return;
  }
  RtlCopyMemory(buffer, &state, sizeof(state));
  WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(state));
}

static void
UsbcHandleGetLog (USBC_DEVICE *Ctx, WDFREQUEST Request, size_t OutputBufferLength)
{
  USBC_LOG_REPLY *reply;
  PVOID buffer;
  size_t size;
  NTSTATUS status;

  status = WdfRequestRetrieveOutputBuffer(Request, sizeof(USBC_LOG_REPLY), &buffer, &size);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E ioctl: get-log output buffer too small (have %Iu, need %u)",
            OutputBufferLength, (uint32_t)sizeof(USBC_LOG_REPLY));
    WdfRequestComplete(Request, STATUS_BUFFER_TOO_SMALL);
    return;
  }
  reply = (USBC_LOG_REPLY *)buffer;
  UsbcLogSnapshot(Ctx, reply);
  WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(USBC_LOG_REPLY));
}

static void
UsbcHandleGetFusb (USBC_DEVICE *Ctx, WDFREQUEST Request, size_t OutputBufferLength)
{
  USBC_FUSB_SNAPSHOT snapshot;
  PVOID buffer;
  size_t size;
  NTSTATUS status;

  status = WdfRequestRetrieveOutputBuffer(Request, sizeof(snapshot), &buffer, &size);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E ioctl: get-fusb output buffer too small (have %Iu, need %u)",
            OutputBufferLength, (uint32_t)sizeof(snapshot));
    WdfRequestComplete(Request, STATUS_BUFFER_TOO_SMALL);
    return;
  }

  // 快照每次请求都重新读。个别寄存器读失败不影响本请求：ReadCount、FailCount、LastReg、LastStatus 说明哪一项没读到，
  // 失败的原因与取值另外写在日志里。snapshot 在这里故意不初始化：入口 UsbcAlertFusbSnapshot 在打开 I2C 目标之前
  // 调 UsbcFusbSnapshotInit 清零并写好头部，打不开时交回的也是一份空快照，不会把本函数的栈内存交出去。
  // 读快照与把读掉的中断位交给告警处理在同一个入口、同一段 SpbLock 里（usbc/alert.c 的 UsbcAlertFusbSnapshot）：
  // 两次持锁之间中断回调与系统的 SET_TRANSMIT 能插进来，读掉的中断位会记到下一笔发送上。快照本身不改。
  (void)UsbcAlertFusbSnapshot(Ctx, &snapshot);
  RtlCopyMemory(buffer, &snapshot, sizeof(snapshot));
  WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(snapshot));
}

static void
UsbcHandleGetPhy (USBC_DEVICE *Ctx, WDFREQUEST Request, size_t OutputBufferLength)
{
  USBC_PHY_SNAPSHOT snapshot;
  PVOID buffer;
  size_t size;
  NTSTATUS status;

  status = WdfRequestRetrieveOutputBuffer(Request, sizeof(snapshot), &buffer, &size);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E ioctl: get-phy output buffer too small (have %Iu, need %u)",
            OutputBufferLength, (uint32_t)sizeof(snapshot));
    WdfRequestComplete(Request, STATUS_BUFFER_TOO_SMALL);
    return;
  }

  // 每次请求都重新读一遍。映射没建立时先试一次映射；没有读的块在 SkippedMask 里标出，原因另写在日志里。
  (void)UsbcPhyProbe(Ctx, &snapshot);
  RtlCopyMemory(buffer, &snapshot, sizeof(snapshot));
  WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(snapshot));
}

static void
UsbcHandleGetTrace (USBC_DEVICE *Ctx, WDFREQUEST Request, size_t OutputBufferLength)
{
  USBC_TRACE_REPLY *reply;
  PVOID buffer;
  size_t size;
  NTSTATUS status;

  status = WdfRequestRetrieveOutputBuffer(Request, sizeof(USBC_TRACE_REPLY), &buffer, &size);
  if (!NT_SUCCESS(status)) {
    UsbcLog(Ctx, "E ioctl: get-trace output buffer too small (have %Iu, need %u)",
            OutputBufferLength, (uint32_t)sizeof(USBC_TRACE_REPLY));
    WdfRequestComplete(Request, STATUS_BUFFER_TOO_SMALL);
    return;
  }
  reply = (USBC_TRACE_REPLY *)buffer;
  UsbcTraceSnapshot(Ctx, reply);
  WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(USBC_TRACE_REPLY));
}

void
UsbcEvtIoDeviceControl (WDFQUEUE Queue, WDFREQUEST Request, size_t OutputBufferLength,
                        size_t InputBufferLength, ULONG IoControlCode)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(WdfIoQueueGetDevice(Queue));

  ctx->DiagRequests++;
  switch (IoControlCode) {
  case USBC_IOCTL_GET_STATE:
    UsbcHandleGetState(ctx, Request, OutputBufferLength);
    break;
  case USBC_IOCTL_GET_LOG:
    UsbcHandleGetLog(ctx, Request, OutputBufferLength);
    break;
  case USBC_IOCTL_GET_FUSB:
    UsbcHandleGetFusb(ctx, Request, OutputBufferLength);
    break;
  case USBC_IOCTL_GET_PHY:
    UsbcHandleGetPhy(ctx, Request, OutputBufferLength);
    break;
  case USBC_IOCTL_GET_TRACE:
    UsbcHandleGetTrace(ctx, Request, OutputBufferLength);
    break;
  default:
    UsbcLog(ctx, "E ioctl: unsupported code 0x%08X (input %Iu, output %Iu)",
            IoControlCode, InputBufferLength, OutputBufferLength);
    WdfRequestComplete(Request, STATUS_INVALID_DEVICE_REQUEST);
    break;
  }
}

void
UsbcEvtIoDefault (WDFQUEUE Queue, WDFREQUEST Request)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(WdfIoQueueGetDevice(Queue));
  WDF_REQUEST_PARAMETERS parameters;

  WDF_REQUEST_PARAMETERS_INIT(&parameters);
  WdfRequestGetParameters(Request, &parameters);
  UsbcLog(ctx, "E io: unsupported request (type %d, minor 0x%02X)",
          (int)parameters.Type, parameters.MinorFunction);
  WdfRequestComplete(Request, STATUS_INVALID_DEVICE_REQUEST);
}
