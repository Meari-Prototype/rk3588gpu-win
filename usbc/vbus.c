// vbus.c：两条 GPIO 输出连接——5V 开关（GPIO2_B6，高有效）与 SBU 直流偏置（GPIO0_C4、GPIO0_C5）的打开与写入。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-CONN
//
// 本文件对应设计文档的 DPA-TC-CONN-VBUS（开关本身；何时开关的规则在 usbc/tcpci.c 的命令处理里）与
// DPA-TC-CONN-ALT 的 SBU 偏置。GPIO 由 GPIO 控制器的驱动管理，本驱动按 _CRS 里 GpioIo 资源的 ConnectionId
// 打开连接，用 IOCTL_GPIO_WRITE_PINS 写电平：缓冲是位图，bit0 对应该条资源里的第一个引脚。
// 打开失败（GPIO 控制器的驱动还没有启动）只记日志与计数，在下一次进入 D0 与下一次写入时重试。
// 写不进 5V 开关时返回失败，由调用方使开 5V 的请求失败；不能把没有写成的状态报给系统。
#include <ntddk.h>
#include <wdf.h>

#define RESHUB_USE_HELPER_ROUTINES
#include <reshub.h>
#include <gpio.h>

#include "usbc.h"

static NTSTATUS
UsbcGpioOpenOne (USBC_DEVICE *Ctx, USBC_GPIO *Gpio, const char *Name)
{
  WDF_OBJECT_ATTRIBUTES attributes;
  WDF_IO_TARGET_OPEN_PARAMS openParams;
  UNICODE_STRING deviceName;
  WCHAR nameBuffer[RESOURCE_HUB_PATH_SIZE];
  NTSTATUS status = STATUS_SUCCESS;

  if (Gpio->Open != 0) {
    return STATUS_SUCCESS;
  }
  if (Gpio->ConnectionId.QuadPart == 0) {
    // 资源里没有这条连接：资源分类已经失败并写过日志。
    return STATUS_DEVICE_CONFIGURATION_ERROR;
  }
  if (Gpio->Target == NULL) {
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ParentObject = Ctx->Device;
    status = WdfIoTargetCreate(Ctx->Device, &attributes, &Gpio->Target);
  }
  if (NT_SUCCESS(status)) {
    RtlInitEmptyUnicodeString(&deviceName, nameBuffer, sizeof(nameBuffer));
    status = RESOURCE_HUB_CREATE_PATH_FROM_ID(&deviceName, Gpio->ConnectionId.LowPart,
                                              Gpio->ConnectionId.HighPart);
  }
  if (NT_SUCCESS(status)) {
    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&openParams, &deviceName, GENERIC_READ | GENERIC_WRITE);
    openParams.ShareAccess = 0;
    openParams.CreateDisposition = FILE_OPEN;
    openParams.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    status = WdfIoTargetOpen(Gpio->Target, &openParams);
  }
  if (NT_SUCCESS(status)) {
    Gpio->Open = 1;
    UsbcLog(Ctx, "I gpio: %s open ok", Name);
  } else {
    Ctx->GpioFailures++;
    Ctx->GpioLastStatus = (uint32_t)status;
    UsbcLog(Ctx, "W gpio: %s open failed (status 0x%08X)", Name, (uint32_t)status);
  }
  return status;
}

// 打开两条连接。进入 D0 时调用；已打开的不再打开。
void
UsbcGpioEnsureOpen (USBC_DEVICE *Ctx)
{
  (void)UsbcGpioOpenOne(Ctx, &Ctx->GpioVbus, "vbus-5v");
  (void)UsbcGpioOpenOne(Ctx, &Ctx->GpioSbu, "sbu-bias");
}

void
UsbcGpioClose (USBC_DEVICE *Ctx)
{
  if (Ctx->GpioVbus.Target != NULL && Ctx->GpioVbus.Open != 0) {
    WdfIoTargetClose(Ctx->GpioVbus.Target);
    Ctx->GpioVbus.Open = 0;
  }
  if (Ctx->GpioSbu.Target != NULL && Ctx->GpioSbu.Open != 0) {
    WdfIoTargetClose(Ctx->GpioSbu.Target);
    Ctx->GpioSbu.Open = 0;
  }
}

// 写一条连接的引脚电平。Bits 的 bit0 是该条资源里的第一个引脚。
static NTSTATUS
UsbcGpioWrite (USBC_DEVICE *Ctx, USBC_GPIO *Gpio, const char *Name, uint8_t Bits)
{
  WDF_MEMORY_DESCRIPTOR input;
  UCHAR data = Bits;
  NTSTATUS status;

  status = UsbcGpioOpenOne(Ctx, Gpio, Name);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&input, &data, sizeof(data));
  status = WdfIoTargetSendIoctlSynchronously(Gpio->Target, NULL, IOCTL_GPIO_WRITE_PINS, &input, NULL, NULL, NULL);
  if (!NT_SUCCESS(status)) {
    Ctx->GpioFailures++;
    Ctx->GpioLastStatus = (uint32_t)status;
    UsbcLog(Ctx, "E gpio: %s write 0x%02X failed (status 0x%08X)", Name, Bits, (uint32_t)status);
  }
  return status;
}

// 开或关 5V 开关。写成功才更新记录的状态。
NTSTATUS
UsbcVbusSet (USBC_DEVICE *Ctx, uint32_t On)
{
  uint32_t before = Ctx->VbusOn;
  NTSTATUS status = UsbcGpioWrite(Ctx, &Ctx->GpioVbus, "vbus-5v", (uint8_t)((On != 0) ? 1u : 0u));

  if (NT_SUCCESS(status)) {
    if (Ctx->VbusOn != ((On != 0) ? 1u : 0u)) {
      UsbcLog(Ctx, "I vbus: 5v switch %s", (On != 0) ? "on" : "off");
    }
    Ctx->VbusOn = (On != 0) ? 1u : 0u;
    UsbcTrace(Ctx, USBC_TRACE_KIND_SWITCH, USBC_TRACE_SWITCH_VBUS5V, before, Ctx->VbusOn, 0);
  }
  return status;
}

// 写两个 SBU 偏置脚。正插时 SBU1 低、SBU2 高，反插时相反，没有对端时都为低。
NTSTATUS
UsbcSbuSet (USBC_DEVICE *Ctx, uint32_t Sbu1, uint32_t Sbu2)
{
  uint8_t bits = (uint8_t)(((Sbu1 != 0) ? 1u : 0u) | ((Sbu2 != 0) ? 2u : 0u));
  NTSTATUS status = UsbcGpioWrite(Ctx, &Ctx->GpioSbu, "sbu-bias", bits);

  if (NT_SUCCESS(status)) {
    Ctx->Sbu1 = (Sbu1 != 0) ? 1u : 0u;
    Ctx->Sbu2 = (Sbu2 != 0) ? 1u : 0u;
  }
  return status;
}
