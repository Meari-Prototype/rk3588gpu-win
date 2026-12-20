// fusb302.c：FUSB302 的寄存器读写——经 SPB 先写 1 字节寄存器地址、再读 N 字节取快照，以及单个寄存器的写入。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-CONN
//
// 本文件对应设计文档 DPA-TC-CONN-MAP 中的寄存器访问。快照只读：读 22 个寄存器不写任何寄存器。单个寄存器的
// 写入与 FIFO 的写入由端口控制器接口的映射（usbc/tcpci.c）与告警处理（usbc/alert.c）调用。
// 一次寄存器读用 IOCTL_SPB_EXECUTE_SEQUENCE 送两个转移：先写地址，再读数据；两个转移之间是重复起始，
// 不是停止后重新起始。这样对芯片只发一次寻址，读出的就是刚写的那个地址起的内容。写入用一个转移发两个字节：
// 地址与值。
// 寄存器与位的定义见 docs/external/fusb302/README.md 的"寄存器"一节。
#include <ntddk.h>
#include <wdf.h>
#include <spb.h>

#include "usbc.h"

// 一次读写请求的缓冲大小：首字节是寄存器地址，其后是数据。最长的一次是 PD 发送：39 字节令牌序列。
#define USBC_FUSB_XFER_MAX 48u
// 同步 I2C 请求的超时（毫秒）。I2C 规范不规定超时；取值与微软 UcmTcpciCx 客户端示例相同
// （UcmTcpciCxClientSample 的 I2C.h，I2C_SYNCHRONOUS_TIMEOUT）。超时后框架取消请求，返回 STATUS_IO_TIMEOUT。
#define USBC_FUSB_XFER_TIMEOUT_MS 300u

// 发送选项：带超时。调用方持 SpbLock，I2C 控制器不应答时不能让 SpbLock 无限期地被占住。
static void
UsbcFusbSendOptions (WDF_REQUEST_SEND_OPTIONS *Options)
{
  WDF_REQUEST_SEND_OPTIONS_INIT(Options, WDF_REQUEST_SEND_OPTION_TIMEOUT);
  WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(Options, WDF_REL_TIMEOUT_IN_MS(USBC_FUSB_XFER_TIMEOUT_MS));
}

// 核对传输的字节数。IOCTL_SPB_EXECUTE_SEQUENCE 中途出错（例如对方 NACK）时，控制器驱动可以按成功完成请求，
// 只把出错之前传完的字节数写进 Information（WDK 文档 SPB I/O 控制码一节）；字节数不足即按失败处理，不使用缓冲里
// 没有读到的内容。读的字节数含 1 字节寄存器地址。
static NTSTATUS
UsbcFusbCheckTransferred (USBC_DEVICE *Ctx, uint8_t Reg, ULONG_PTR Transferred, uint32_t Expected)
{
  if (Transferred == Expected) {
    return STATUS_SUCCESS;
  }
  UsbcLog(Ctx, "W spb: short transfer (reg 0x%02X, %u of %u bytes)", Reg, (uint32_t)Transferred, Expected);
  return STATUS_INFO_LENGTH_MISMATCH;
}

// 读 1 个或几个连续寄存器。调用方须已持有 SpbLock，且 I2C 目标已打开；本函数不取其他锁。
NTSTATUS
UsbcFusbReadRegisters (USBC_DEVICE *Ctx, uint8_t Reg, uint8_t *Data, uint32_t Length)
{
  SPB_TRANSFER_LIST_AND_ENTRIES(2) transfers;
  WDF_MEMORY_DESCRIPTOR input;
  WDF_REQUEST_SEND_OPTIONS options;
  uint8_t buffer[USBC_FUSB_XFER_MAX];
  ULONG_PTR transferred = 0;
  NTSTATUS status;

  if (Length == 0 || Length + 1 > USBC_FUSB_XFER_MAX) {
    return STATUS_INVALID_PARAMETER;
  }

  buffer[0] = Reg;
  SPB_TRANSFER_LIST_INIT(&transfers.List, 2);
  transfers.List.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
      SpbTransferDirectionToDevice, 0, &buffer[0], 1);
  transfers.List.Transfers[1] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
      SpbTransferDirectionFromDevice, 0, &buffer[1], Length);
  WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&input, &transfers, sizeof(transfers));
  UsbcFusbSendOptions(&options);

  status = WdfIoTargetSendIoctlSynchronously(Ctx->SpbTarget, NULL, IOCTL_SPB_EXECUTE_SEQUENCE,
                                             &input, NULL, &options, &transferred);
  if (NT_SUCCESS(status)) {
    status = UsbcFusbCheckTransferred(Ctx, Reg, transferred, 1u + Length);
  }
  if (NT_SUCCESS(status)) {
    RtlCopyMemory(Data, &buffer[1], Length);
  }
  return status;
}

// 写一个寄存器：一次转移发两个字节（地址、值）。调用方须已持有 SpbLock，且 I2C 目标已打开。
// 只有一个转移，因此直接用 SPB_TRANSFER_LIST：SPB_TRANSFER_LIST_AND_ENTRIES(1) 会定义一个零长度的数组，
// 在 /W4 /WX 下报 C4200。
NTSTATUS
UsbcFusbWriteRegister (USBC_DEVICE *Ctx, uint8_t Reg, uint8_t Value)
{
  SPB_TRANSFER_LIST list;
  WDF_MEMORY_DESCRIPTOR input;
  WDF_REQUEST_SEND_OPTIONS options;
  uint8_t buffer[2];
  ULONG_PTR transferred = 0;
  NTSTATUS status;

  buffer[0] = Reg;
  buffer[1] = Value;
  SPB_TRANSFER_LIST_INIT(&list, 1);
  list.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
      SpbTransferDirectionToDevice, 0, buffer, sizeof(buffer));
  WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&input, &list, sizeof(list));
  UsbcFusbSendOptions(&options);

  status = WdfIoTargetSendIoctlSynchronously(Ctx->SpbTarget, NULL, IOCTL_SPB_EXECUTE_SEQUENCE,
                                             &input, NULL, &options, &transferred);
  if (NT_SUCCESS(status)) {
    status = UsbcFusbCheckTransferred(Ctx, Reg, transferred, (uint32_t)sizeof(buffer));
  }
  return status;
}

// 往收发共用的 FIFO 口连续写若干字节（PD 发送的令牌序列）：一次转移，首字节是 FIFOS 的地址。
// 调用方须已持有 SpbLock，且 I2C 目标已打开。
NTSTATUS
UsbcFusbWriteFifo (USBC_DEVICE *Ctx, const uint8_t *Data, uint32_t Length)
{
  SPB_TRANSFER_LIST list;
  WDF_MEMORY_DESCRIPTOR input;
  WDF_REQUEST_SEND_OPTIONS options;
  uint8_t buffer[USBC_FUSB_XFER_MAX];
  ULONG_PTR transferred = 0;
  NTSTATUS status;

  if (Length == 0 || Length + 1 > USBC_FUSB_XFER_MAX) {
    return STATUS_INVALID_PARAMETER;
  }
  buffer[0] = USBC_FUSB_REG_FIFOS;
  RtlCopyMemory(&buffer[1], Data, Length);
  SPB_TRANSFER_LIST_INIT(&list, 1);
  list.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
      SpbTransferDirectionToDevice, 0, buffer, Length + 1);
  WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&input, &list, sizeof(list));
  UsbcFusbSendOptions(&options);

  status = WdfIoTargetSendIoctlSynchronously(Ctx->SpbTarget, NULL, IOCTL_SPB_EXECUTE_SEQUENCE,
                                             &input, NULL, &options, &transferred);
  if (NT_SUCCESS(status)) {
    status = UsbcFusbCheckTransferred(Ctx, USBC_FUSB_REG_FIFOS, transferred, 1u + Length);
  }
  return status;
}

// 快照的初始化段：清零整份快照，写好头部的三项（Size、Version、RegCount）。不碰硬件、不取锁，
// 因此可以在打开 I2C 目标之前做。这一段必须由入口在打开之前调：I2C 控制器可能晚启动，
// UsbcSpbEnsureOpen 失败时只读段根本走不到，快照仍要是一份可交给用户态的空快照（头部是契约的一部分），
// 不能把调用方的栈内存原样交出去。
void
UsbcFusbSnapshotInit (USBC_FUSB_SNAPSHOT *Snapshot)
{
  RtlZeroMemory(Snapshot, sizeof(*Snapshot));
  Snapshot->Size = (uint32_t)sizeof(*Snapshot);
  Snapshot->Version = USBC_FUSB_VERSION;
  Snapshot->RegCount = USBC_FUSB_REG_COUNT;
}

// 快照的只读段：读 22 个寄存器，填 Raw、ValidMask、ClearedMask、失败计数与失败组合。不解码、不写日志，
// 因此调用方持着 SpbLock 也不违反"持 SpbLock 时不取日志锁"。
// 调用方须已持有 SpbLock，且 I2C 目标已打开（打开由调用方在锁外做，见 usbc/alert.c 的 UsbcAlertFusbSnapshot）；
// 整份快照已由 UsbcFusbSnapshotInit 清零并写好头部（这一步不在本段重复做，失败路径也要用同一份初始化）。
// 每个不同的地址与状态码组合记进 Fails，由放锁后的解码与日志段各写一行。
NTSTATUS
UsbcFusbSnapshotReadLocked (USBC_DEVICE *Ctx, USBC_FUSB_SNAPSHOT *Snapshot, USBC_FUSB_READ_FAILS *Fails)
{
  uint32_t index;
  uint32_t kind;
  NTSTATUS status;

  RtlZeroMemory(Fails, sizeof(*Fails));

  // 22 次读之间不插入别的请求：读出的寄存器是同一时刻附近的状态。
  for (index = 0; index < USBC_FUSB_REG_COUNT; index++) {
    uint8_t reg = UsbcFusbRegisterAt(index);
    uint8_t value = 0;

    if (UsbcFusbRegClearedByRead(reg) != 0) {
      Snapshot->ClearedMask |= (1u << index);
    }
    status = UsbcFusbReadRegisters(Ctx, reg, &value, 1);
    if (!NT_SUCCESS(status)) {
      if (Snapshot->FailCount == 0) {
        Snapshot->LastReg = reg;
        Snapshot->LastStatus = (uint32_t)status;
      }
      // 地址与状态码都相同的失败只记一次。
      for (kind = 0; kind < Fails->Count; kind++) {
        if (Fails->Reg[kind] == reg && Fails->Status[kind] == (uint32_t)status) {
          break;
        }
      }
      if (kind == Fails->Count && Fails->Count < USBC_FUSB_REG_COUNT) {
        Fails->Reg[Fails->Count] = reg;
        Fails->Status[Fails->Count] = (uint32_t)status;
        Fails->Count++;
      }
      Snapshot->FailCount++;
      continue;
    }
    Snapshot->Raw[index] = value;
    Snapshot->ValidMask |= (1u << index);
    Snapshot->ReadCount++;
  }

  // 失败已由 FailCount、日志与状态表达，返回值仅备用：只有全部读到才返回成功。
  return (Snapshot->FailCount == 0) ? STATUS_SUCCESS : STATUS_DEVICE_DATA_ERROR;
}

// 快照的解码与日志段：解码已读到的项、按失败组合各写一行、有待处理的中断位时计数并写一行，最后更新总计数。
// 调用方不持 SpbLock：写日志要取日志锁。三个中断寄存器读后清零，读到的位由诊断入口在同一段锁里交给了告警处理，
// 这里的计数与固定文本行因此写在告警处理之后。
void
UsbcFusbSnapshotReport (USBC_DEVICE *Ctx, USBC_FUSB_SNAPSHOT *Snapshot, const USBC_FUSB_READ_FAILS *Fails)
{
  uint32_t index;

  // 解码只读已读到的项：读失败的寄存器在 ValidMask 里没有位，Decoded 里对应的字段保持 0，由 DecodedMask 区分。
  for (index = 0; index < USBC_FUSB_REG_COUNT; index++) {
    if ((Snapshot->ValidMask & (1u << index)) == 0) {
      continue;
    }
    Snapshot->DecodedMask |= UsbcFusbDecodeReg(UsbcFusbRegisterAt(index), Snapshot->Raw[index],
                                               &Snapshot->Decoded);
  }

  // 日志在锁外写：持 SpbLock 时不取日志锁。每个不同的地址与状态码各一行。
  for (index = 0; index < Fails->Count; index++) {
    UsbcLog(Ctx, "W fusb: read reg 0x%02X failed (status 0x%08X)", Fails->Reg[index], Fails->Status[index]);
  }
  // 三个中断寄存器读后清零：这次快照读到了尚未处理的中断位，中断回调看不到这一次。把位交给告警处理的是诊断入口
  // （usbc/alert.c 的 UsbcAlertFusbSnapshot）：它在同一段 SpbLock 里读快照、分发这些位，之后才到这里，这次告警
  // 不会丢。这里只计数并写一行固定文本（原值写进日志行会让每一行都不同，去重命不中）。
  if (UsbcFusbPendingAlerts(Snapshot->ValidMask, Snapshot->Raw) != 0) {
    Ctx->FusbAlertsSwallowed++;
    UsbcLog(Ctx, "I fusb: snapshot read pending interrupt bits, handed to the alert handler");
  }
  if ((Snapshot->DecodedMask & USBC_FUSB_DECODE_DEVICE_ID) != 0) {
    Ctx->FusbDeviceId = Snapshot->Decoded.Id;
    Ctx->FusbDeviceIdOk = Snapshot->Decoded.IdOk;
    if (Snapshot->Decoded.IdOk == 0) {
      UsbcLog(Ctx, "W fusb: device id 0x%02X, high nibble is not 8", Snapshot->Decoded.Id);
    } else if (Snapshot->FailCount == 0) {
      UsbcLog(Ctx, "I fusb: snapshot ok (%u regs read, device id 0x%02X)",
              Snapshot->RegCount, Snapshot->Decoded.Id);
    }
  }

  Ctx->FusbSnapshots++;
  Ctx->FusbReadFailures += Snapshot->FailCount;
}
