// dispout_dpaux.c：DP AUX 系统接口——实现 GUID_DXGK_DP_INTERFACE 的五个 DDI，把系统对 DP0 的 DPCD 读写与
// AUX 上的 I2C 读写交给 DP 控制器。
// 文档：DPA-OUT-AUXI
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 所属模块 DPA-OUT-AUXI，文档见 docs/usbc-dp/output/aux-interface/。入参结构、返回码与限制取自 SDK 头与
// Microsoft Learn 的页面（依据见 design.md）：
//   * 一个根端口（DP0）。DPCD 只放行读、一笔最多 16 字节；I2C 的写只放行 MCCS 的 0x6E。
//   * 边带消息一律返回 STATUS_NOT_SUPPORTED：本芯片的 DP0 只支持单流，没有下行端口。
//   * 两处缓存：CanUseCachedData 为 1 时，DPCD 0x000～0x00F 用读能力时读进的那 16 字节，E-DDC 的读用读 EDID
//     时的缓存；缓存里没有时仍然发 AUX。
// 锁与 IRQL：全部 PASSIVE。入口只在 Disp->Lock 内取一次连接态，之后不持它调 RkgDp*（一次 AUX 最长 10 ms）。
// 就绪判定与传输整段持 Dp->OpLock，与驱动自己的接上、训练、守护、换模式与断电串行；单笔传输再持 Dp->AuxLock。
// 计数在 RKG_DP（AuxiCalls、AuxiReasonSeen、AuxiReasonCount），位置与含义见 reference.md。
// 拒绝与失败按"写出对象、字段与取值"写日志，同一原因只写第一次，之后只计数。
#include "ddilevel.h"   // 接口版本宏：GUID_DXGK_DP_INTERFACE 只在 WDDM 2.7 及以上提供。必须在 dispout.h 之前
#include "dispout.h"

#define RKG_DPAUX_LOG "disp.dp.aux:"

// 一段 I2C 写最多 128 个数据字节，前面最多 4 个偏移字节（RkgDpCalcI2cIoCheck 的上限）。
#define RKG_DPAUX_WRITE_MAX (128u + 4u)
// E-DDC 一段的字节数：段指针 7 位，一段 256 字节。
#define RKG_DPAUX_SEGMENT_BYTES 256u

// 拒绝与失败的原因：同一原因只写第一次日志，之后只计数。位图与计数都用 Interlocked 改：系统可能从多个线程
// 调这些 DDI。返回 1 表示这是这个原因的第一次。
static int
RkgDpAuxiFirstReason (_In_ RKG_DP *Dp, _In_ uint32_t Reason)
{
  LONG bit;
  LONG old;

  if (Reason >= RKG_DP_AUXI_REASON_COUNT) {
    return 0;
  }
  bit = (LONG)(1u << Reason);
  old = InterlockedOr(&Dp->AuxiReasonSeen, bit);
  (VOID)InterlockedIncrement(&Dp->AuxiReasonCount[Reason]);
  return ((old & bit) == 0) ? 1 : 0;
}

// 入口的共同核对：适配器与显示上下文、IRQL、开关有没有把目标 2 报出来（PortMask 的 bit2）。通过时交出适配器，
// 并给这个入口的计数加 1（被拒绝的调用也计）。没有适配器或显示上下文时没有地方记原因，每次调用都写一行。
static NTSTATUS
RkgDpAuxiEnter (_In_ HANDLE Context, _In_ ULONG Call, _In_ const char *Name, _Out_ PGPU_DEVICE *Dev)
{
  PGPU_DEVICE adapter = (PGPU_DEVICE)Context;
  RKG_DP *dp;

  *Dev = NULL;
  if (adapter == NULL || adapter->Disp == NULL) {
    GpuLog('E', RKG_DPAUX_LOG " %s: adapter %p display %p, nothing done -> 0x%08x", Name, adapter,
           (adapter != NULL) ? adapter->Disp : NULL, STATUS_INVALID_PARAMETER);
    return STATUS_INVALID_PARAMETER;
  }
  dp = &adapter->Disp->DpTgt.Dp;
  (VOID)InterlockedIncrement(&dp->AuxiCalls[Call]);
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    if (RkgDpAuxiFirstReason(dp, RKG_DP_AUXI_IRQL)) {
      GpuLog('E', RKG_DPAUX_LOG " %s: irql %lu is not PASSIVE, nothing done -> 0x%08x; further calls of this kind "
             "are only counted", Name, (ULONG)KeGetCurrentIrql(), STATUS_INVALID_PARAMETER);
    }
    return STATUS_INVALID_PARAMETER;
  }
  if ((adapter->Disp->PortMask & RKG_DISP_TGT_BIT_DP) == 0) {
    if (RkgDpAuxiFirstReason(dp, RKG_DP_AUXI_PORT_OFF)) {
      GpuLog('E', RKG_DPAUX_LOG " %s: the dp target is not reported (port mask 0x%lx), nothing done -> 0x%08x; "
             "further calls of this kind are only counted", Name, adapter->Disp->PortMask, STATUS_NOT_SUPPORTED);
    }
    return STATUS_NOT_SUPPORTED;
  }
  *Dev = adapter;
  return STATUS_SUCCESS;
}

// 目标 2 的连接态与控制器、组合 PHY 的上电状态各取一次：连接态在 Disp->Lock 内读，上电状态在 Dp->Lock 内读。
// 两把锁都不留到发 AUX 的时候。
static NTSTATUS
RkgDpAuxiReady (_In_ PRKG_DISP Disp, _In_ const char *Name)
{
  ULONG connected;
  BOOLEAN powered;
  BOOLEAN phyOn;

  RkgLockAcquire(&Disp->Lock);
  connected = Disp->Tgt[RKG_DISP_TGT_DP].Connected;
  RkgLockRelease(&Disp->Lock);
  if (connected == 0) {
    if (RkgDpAuxiFirstReason(&Disp->DpTgt.Dp, RKG_DP_AUXI_NOT_CONNECTED)) {
      GpuLog('W', RKG_DPAUX_LOG " %s: target %u is not connected (connected %lu), nothing done -> 0x%08x; further "
             "calls of this kind are only counted", Name, RKG_DISP_TGT_DP, connected, STATUS_DEVICE_NOT_CONNECTED);
    }
    return STATUS_DEVICE_NOT_CONNECTED;
  }
  ExAcquireFastMutex(&Disp->DpTgt.Dp.Lock);
  powered = Disp->DpTgt.Dp.Powered;
  phyOn = Disp->DpTgt.Dp.PhyOn;
  ExReleaseFastMutex(&Disp->DpTgt.Dp.Lock);
  if (!powered || !phyOn) {
    if (RkgDpAuxiFirstReason(&Disp->DpTgt.Dp, RKG_DP_AUXI_POWERED_OFF)) {
      GpuLog('W', RKG_DPAUX_LOG " %s: the controller is not ready (powered %u, phy %u), nothing done -> 0x%08x; "
             "further calls of this kind are only counted", Name, powered, phyOn, STATUS_DEVICE_POWERED_OFF);
    }
    return STATUS_DEVICE_POWERED_OFF;
  }
  return STATUS_SUCCESS;
}

// 入参结构为空：每个入口都判一次，原因只写第一次。
static NTSTATUS
RkgDpAuxiArgsNull (_In_ PRKG_DISP Disp, _In_ const char *Name)
{
  if (RkgDpAuxiFirstReason(&Disp->DpTgt.Dp, RKG_DP_AUXI_ARGS)) {
    GpuLog('W', RKG_DPAUX_LOG " %s: the argument structure is null, nothing done -> 0x%08x; further calls of this "
           "kind are only counted", Name, STATUS_INVALID_PARAMETER);
  }
  return STATUS_INVALID_PARAMETER;
}

// 根端口数与 DP 协议版本。本板的 DP0 是 DP 1.4 控制器 [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:48-54]，
// 一个根端口（DP0 接 USB-C 口 J11，见 controller/platform.md）。
_Function_class_(DXGKDDI_QUERYDPCAPS)
NTSTATUS
RkgDpAuxiQueryDPCaps (_In_ HANDLE Context, _Out_ PDXGKARG_QUERYDPCAPS pArgs)
{
  PGPU_DEVICE Dev;
  NTSTATUS status = RkgDpAuxiEnter(Context, RKG_DP_AUXI_CALL_CAPS, "QueryDPCaps", &Dev);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  if (pArgs == NULL) {
    return RkgDpAuxiArgsNull(Dev->Disp, "QueryDPCaps");
  }
  pArgs->NumRootPorts = 1;
  pArgs->DPVersionMajor = 1;
  pArgs->DPVersionMinor = 4;
  return STATUS_SUCCESS;
}

// 一个目标接在哪个 DP 根端口的哪个相对地址。目标 2 直连根端口 0（本板没有转接头以外的中间设备），
// 相对地址全 0，NumLinks 为 0 [网页: ns-dispmprt-dxgkarg_getdpaddress.md 的 Remarks]。
_Function_class_(DXGKDDI_GETDPADDRESS)
NTSTATUS
RkgDpAuxiGetDPAddress (_In_ HANDLE Context, _Inout_ PDXGKARG_GETDPADDRESS pArgs)
{
  PGPU_DEVICE Dev;
  NTSTATUS status = RkgDpAuxiEnter(Context, RKG_DP_AUXI_CALL_ADDR, "GetDPAddress", &Dev);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  if (pArgs == NULL) {
    return RkgDpAuxiArgsNull(Dev->Disp, "GetDPAddress");
  }
  if (pArgs->TargetId != RKG_DISP_TGT_DP) {
    if (RkgDpAuxiFirstReason(&Dev->Disp->DpTgt.Dp, RKG_DP_AUXI_NO_TARGET)) {
      GpuLog('W', RKG_DPAUX_LOG " GetDPAddress: target %u is not the dp target (%u), nothing filled -> 0x%08x; "
             "further calls of this kind are only counted", (ULONG)pArgs->TargetId, RKG_DISP_TGT_DP,
             STATUS_INVALID_PARAMETER);
    }
    return STATUS_INVALID_PARAMETER;
  }
  pArgs->DPNativeError = 0;
  pArgs->RootPortIndex = 0;
  pArgs->NumLinks = 0;
  RtlZeroMemory(pArgs->RelAddress, MAX_DP_ADDRESS_SIZE);
  return STATUS_SUCCESS;
}

// 读 DPCD。写一律拒绝（Windows 10 2004 起系统侧也不发写 [网页:
// nc-dispmprt-dxgkddi_dpauxiotransmission.md 的 Remarks]），链路的设置由驱动自己的训练维护。
// 失败时 DPNativeError 写 AUX 的结果码与应答四位，NumBytesDone 写已经读到的字节数。
_Function_class_(DXGKDDI_DPAUXIOTRANSMISSION)
NTSTATUS
RkgDpAuxiAuxIoTransmission (_In_ HANDLE Context, _Inout_ PDXGKARG_DPAUXIOTRANSMISSION pArgs)
{
  PGPU_DEVICE Dev;
  PRKG_DISP Disp;
  ULONG write;
  ULONG size;
  ULONG reason;
  ULONG done = 0;
  ULONG native = 0;
  NTSTATUS status;

  status = RkgDpAuxiEnter(Context, RKG_DP_AUXI_CALL_AUX, "DPAuxIoTransmission", &Dev);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  Disp = Dev->Disp;
  if (pArgs == NULL) {
    return RkgDpAuxiArgsNull(Disp, "DPAuxIoTransmission");
  }
  pArgs->DPNativeError = 0;
  pArgs->NumBytesDone = 0;
  write = (ULONG)pArgs->Write;
  size = (ULONG)pArgs->NumBytesRequested;
  reason = RkgDpCalcAuxIoCheck(write, pArgs->RootPortIndex, (ULONG)pArgs->DPCDAddress, size);
  if (reason != RKG_DP_AUXI_OK) {
    status = (reason == RKG_DP_AUXI_WRITE) ? STATUS_ACCESS_DENIED : STATUS_INVALID_PARAMETER;
    if (RkgDpAuxiFirstReason(&Disp->DpTgt.Dp, reason)) {
      GpuLog('W', RKG_DPAUX_LOG " aux io rejected: %s (root port %lu, dpcd address 0x%05lx, %lu byte(s), write %lu) "
             "-> 0x%08x; further rejections of this reason are only counted", RkgDpCalcAuxiReasonName(reason),
             (ULONG)pArgs->RootPortIndex, (ULONG)pArgs->DPCDAddress, size, write, status);
    }
    return status;
  }
  // 缓存：读能力时读进的 0x000～0x00F 原样回答，不发 AUX。能力区还没读到时不答，仍然发 AUX。命中判定与
  // 复制同在 Dp->Lock 内；写缓存的一方也在这把锁内整代发布。
  if (pArgs->CanUseCachedData != 0) {
    ExAcquireFastMutex(&Disp->DpTgt.Dp.Lock);
    if (RkgDpCalcDpcdCacheHit((Disp->DpTgt.Dp.CapsValid != FALSE) ? 1u : 0u, (uint32_t)pArgs->DPCDAddress,
                              (uint32_t)size) != 0u) {
      RtlCopyMemory(pArgs->Data, Disp->DpTgt.Dp.Dpcd + pArgs->DPCDAddress, size);
      pArgs->NumBytesDone = (BYTE)size;
    }
    ExReleaseFastMutex(&Disp->DpTgt.Dp.Lock);
    if ((ULONG)pArgs->NumBytesDone == size) {
      return STATUS_SUCCESS;
    }
  }
  // 就绪判定与传输必须同属一次目标 2 慢操作：否则断开/停止可能在判定之后、第一笔 AUX 之前把控制器或
  // 组合 PHY 关掉。OpLock 是 PASSIVE 的 KMUTEX；本入口不持它调回任何目标 2 入口，锁序与驱动自己的训练相同。
  RkgLockAcquire(&Disp->DpTgt.Dp.OpLock);
  status = RkgDpAuxiReady(Disp, "DPAuxIoTransmission");
  if (NT_SUCCESS(status)) {
    status = RkgDpAuxRead(&Disp->DpTgt.Dp, (ULONG)pArgs->DPCDAddress, pArgs->Data, size, &done, &native);
  }
  RkgLockRelease(&Disp->DpTgt.Dp.OpLock);
  if (!NT_SUCCESS(status) && done == 0 &&
      (status == STATUS_DEVICE_NOT_CONNECTED || status == STATUS_DEVICE_POWERED_OFF)) {
    return status;
  }
  pArgs->NumBytesDone = (BYTE)done;
  if (!NT_SUCCESS(status)) {
    pArgs->DPNativeError = native;
    if (RkgDpAuxiFirstReason(&Disp->DpTgt.Dp, RKG_DP_AUXI_XFER)) {
      GpuLog('W', RKG_DPAUX_LOG " aux io failed: dpcd address 0x%05lx, %lu byte(s), %lu done, native 0x%08lx, "
             "status 0x%08lx; further failures of this kind are only counted", (ULONG)pArgs->DPCDAddress, size, done,
             native, status);
    }
    return (status == STATUS_DEVICE_NOT_READY) ? STATUS_DEVICE_POWERED_OFF : STATUS_DEVICE_PROTOCOL_ERROR;
  }
  return STATUS_SUCCESS;
}

// 经 AUX 读写 I2C。写只放行 MCCS 的 0x6E。E-DDC 的读在缓存够用时直接回答（段指针 × 256 加 WordOffset）；
// 其余按 RkgDpCalcI2cIoPlan 排出的请求序列发 AUX，同一从机地址的一段写与一段读各调一次 RkgDpI2cTransfer
// （E-DDC 的段指针写向 0x30、数据读向 0x50/0x52，因此是两次事务，每次整段持 AuxLock，两步之间放锁）。对端的
// 段指针寄存器是粘滞的；整串计划在 Dp->OpLock 内执行，本驱动的 EDID 重读也在同一把锁里，两步之间不会插入。
// 失败时 BytesWritten、BytesRead 报已经完成的
// 字节数 [网页: nc-dispmprt-dxgkddi_dpi2ciotransmission.md 的 Remarks]。
_Function_class_(PDXGKDDI_DPI2CIOTRANSMISSION)
NTSTATUS
RkgDpAuxiI2cIoTransmission (_In_ HANDLE Context, _Inout_ PDXGKARG_DPI2CIOTRANSMISSION pArgs)
{
  PGPU_DEVICE Dev;
  PRKG_DISP Disp;
  RKG_DP_AUXI_STEP plan[RKG_DP_AUXI_PLAN_MAX];
  UCHAR write[RKG_DPAUX_WRITE_MAX];
  uint32_t flags;
  uint32_t steps;
  uint32_t reason;
  uint32_t index;
  uint32_t bytes;
  uint32_t prefix;
  ULONG address;
  ULONG writeLen;
  ULONG readLen;
  ULONG readOffset;
  ULONG written = 0;
  ULONG read = 0;
  ULONG native = 0;
  ULONG partWritten;
  ULONG partRead;
  NTSTATUS status;

  status = RkgDpAuxiEnter(Context, RKG_DP_AUXI_CALL_I2C, "DPI2CIoTransmission", &Dev);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  Disp = Dev->Disp;
  if (pArgs == NULL) {
    return RkgDpAuxiArgsNull(Disp, "DPI2CIoTransmission");
  }
  pArgs->DPNativeError = 0;
  pArgs->BytesWritten = 0;
  pArgs->BytesRead = 0;
  flags = ((pArgs->Read != 0) ? RKG_DP_I2C_READ : 0u) | ((pArgs->Write != 0) ? RKG_DP_I2C_WRITE : 0u) |
          ((pArgs->EDDCMode != 0) ? RKG_DP_I2C_EDDC : 0u) |
          (((uint32_t)pArgs->OffsetSizeInBytes & RKG_DP_I2C_OFFSET_MASK) << RKG_DP_I2C_OFFSET_SHIFT);
  reason = RkgDpCalcI2cIoCheck(flags, pArgs->RootPortIndex, pArgs->I2CAddress, pArgs->BufferSizeSupplied,
                               pArgs->BytesToWrite, pArgs->BytesToRead);
  if (reason != RKG_DP_AUXI_OK) {
    status = (reason == RKG_DP_AUXI_MCCS) ? STATUS_ACCESS_DENIED : STATUS_INVALID_PARAMETER;
    if (RkgDpAuxiFirstReason(&Disp->DpTgt.Dp, reason)) {
      GpuLog('W', RKG_DPAUX_LOG " i2c io rejected: %s (root port %lu, i2c address 0x%02lx, buffer %lu byte(s), write "
             "%lu, read %lu, offset size %lu, offset 0x%04lx, flags 0x%02x) -> 0x%08x; further rejections of this "
             "reason are only counted", RkgDpCalcAuxiReasonName(reason), (ULONG)pArgs->RootPortIndex,
             (ULONG)pArgs->I2CAddress, (ULONG)pArgs->BufferSizeSupplied, (ULONG)pArgs->BytesToWrite,
             (ULONG)pArgs->BytesToRead, (ULONG)pArgs->OffsetSizeInBytes, (ULONG)pArgs->Offset, flags, status);
    }
    return status;
  }
  // 缓存：E-DDC 的只读请求整段落在读 EDID 的缓存里时直接回答。
  if (pArgs->CanUseCachedData != 0 && pArgs->EDDCMode != 0 && pArgs->I2CAddress == RKG_DP_I2C_EDDC_A0 &&
      pArgs->Read != 0 && pArgs->Write == 0) {
    ULONG base = (ULONG)pArgs->SegmentPointer * RKG_DPAUX_SEGMENT_BYTES + (ULONG)pArgs->WordOffset;

    ExAcquireFastMutex(&Disp->DpTgt.Dp.Lock);
    if (RkgDpCalcEdidCacheHit((uint32_t)Disp->DpTgt.Dp.EdidLen, (uint32_t)base, (uint32_t)pArgs->BytesToRead) != 0u) {
      RtlCopyMemory(pArgs->Data, Disp->DpTgt.Dp.Edid + base, pArgs->BytesToRead);
      pArgs->BytesRead = (ULONG)pArgs->BytesToRead;
    }
    ExReleaseFastMutex(&Disp->DpTgt.Dp.Lock);
    if (pArgs->BytesRead != 0) {
      return STATUS_SUCCESS;
    }
  }
  steps = RkgDpCalcI2cIoPlan(flags, pArgs->I2CAddress, pArgs->Offset, pArgs->BytesToWrite, pArgs->BytesToRead, plan,
                             RKG_DP_AUXI_PLAN_MAX);
  if (steps == 0) {
    // 核对通过之后不会发生：18 步覆盖最长的一串（偏移 4 加写 128 按 16 字节拆 9 笔、读 8 笔、结束 1 笔）。
    if (RkgDpAuxiFirstReason(&Disp->DpTgt.Dp, RKG_DP_AUXI_LENGTH)) {
      GpuLog('W', RKG_DPAUX_LOG " i2c io rejected: the request does not fit the plan (%lu byte(s) to write, %lu to "
             "read, offset size %lu) -> 0x%08x; further rejections of this reason are only counted",
             (ULONG)pArgs->BytesToWrite, (ULONG)pArgs->BytesToRead, (ULONG)pArgs->OffsetSizeInBytes,
             STATUS_INVALID_PARAMETER);
    }
    return STATUS_INVALID_PARAMETER;
  }
  // 就绪判定与整串计划同属一次目标 2 慢操作。它不仅挡住断电，也挡住驱动自己的 EDID 重读：E-DDC 的段指针
  // 是粘滞状态，整串在 OpLock 内时不会在两笔事务之间被另一个 EDID 读改写。最长阻塞与一次训练/EDID 读同级，
  // 但入口都在 PASSIVE，且不存在反向拿锁路径。
  RkgLockAcquire(&Disp->DpTgt.Dp.OpLock);
  status = RkgDpAuxiReady(Disp, "DPI2CIoTransmission");
  if (!NT_SUCCESS(status)) {
    RkgLockRelease(&Disp->DpTgt.Dp.OpLock);
    return status;
  }
  // 按从机地址分组：同一地址的写段（偏移字节加数据）与读段各拼成一段，调一次 RkgDpI2cTransfer。
  for (index = 0; index < steps && NT_SUCCESS(status); ) {
    address = plan[index].Address;
    writeLen = 0;
    readLen = 0;
    readOffset = 0;
    while (index < steps && plan[index].Address == address) {
      if (plan[index].Size == 0) {
        index++;                     // 结束请求由 RkgDpI2cTransfer 自己发
        break;
      }
      if ((plan[index].Request & RKG_DP_AUX_I2C_READ) != 0) {
        if (readLen == 0) {
          readOffset = plan[index].Offset;
        }
        readLen += plan[index].Size;
      } else {
        for (prefix = plan[index].Prefix; prefix > 0; prefix--) {
          write[writeLen++] = (UCHAR)(plan[index].PrefixValue >> (8u * (prefix - 1u)));
        }
        bytes = plan[index].Size - plan[index].Prefix;
        RtlCopyMemory(write + writeLen, pArgs->Data + plan[index].Offset, bytes);
        writeLen += bytes;
      }
      index++;
    }
    status = RkgDpI2cTransfer(&Disp->DpTgt.Dp, address, (writeLen > 0) ? write : NULL, writeLen,
                              (readLen > 0) ? pArgs->Data + readOffset : NULL, readLen, &partWritten, &partRead,
                              &native);
    written += partWritten;
    read += partRead;
  }
  RkgLockRelease(&Disp->DpTgt.Dp.OpLock);
  pArgs->BytesWritten = written;
  pArgs->BytesRead = read;
  if (!NT_SUCCESS(status)) {
    pArgs->DPNativeError = native;
    if (RkgDpAuxiFirstReason(&Disp->DpTgt.Dp, RKG_DP_AUXI_XFER)) {
      GpuLog('W', RKG_DPAUX_LOG " i2c io failed: i2c address 0x%02lx, %lu byte(s) written, %lu byte(s) read, native "
             "0x%08lx, status 0x%08lx; further failures of this kind are only counted", (ULONG)pArgs->I2CAddress,
             written, read, native, status);
    }
    return (status == STATUS_DEVICE_NOT_READY) ? STATUS_DEVICE_POWERED_OFF : STATUS_DEVICE_PROTOCOL_ERROR;
  }
  return STATUS_SUCCESS;
}

// 边带消息。系统的请求只用于转接头与转接头后面的设备，本板的 DP0 是单流直连，没有要转的边带通道：一律返回
// STATUS_NOT_SUPPORTED，第一次调用写一行原因（含请求长度）。
_Function_class_(DXGKDDI_DPSBMTRANSMISSION)
NTSTATUS
RkgDpAuxiSbmTransmission (_In_ HANDLE Context, _Inout_ PDXGKARG_DPSBMTRANSMISSION pArgs)
{
  PGPU_DEVICE Dev;
  NTSTATUS status = RkgDpAuxiEnter(Context, RKG_DP_AUXI_CALL_SBM, "DPSBMTransmission", &Dev);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  if (pArgs != NULL) {
    pArgs->DPNativeError = 0;
    pArgs->ActualReplyLength = 0;
  }
  if (RkgDpAuxiFirstReason(&Dev->Disp->DpTgt.Dp, RKG_DP_AUXI_SIDEBAND)) {
    GpuLog('W', RKG_DPAUX_LOG " DPSBMTransmission: DP0 is single-stream only, sideband messages are not sent (root "
           "port %lu, request length %lu byte(s), reply length at most %lu) -> 0x%08x; further calls are only counted",
           (pArgs != NULL) ? (ULONG)pArgs->RootPortIndex : 0u, (pArgs != NULL) ? (ULONG)pArgs->RequestLength : 0u,
           (pArgs != NULL) ? (ULONG)pArgs->MaxReplyLength : 0u, STATUS_NOT_SUPPORTED);
  }
  return STATUS_NOT_SUPPORTED;
}
