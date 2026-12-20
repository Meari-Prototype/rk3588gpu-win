// dpif.c：给 GPU 内核驱动的 DP 接口——设备接口、IRP_MN_QUERY_INTERFACE 的接口表、事件登记、状态查询，
// 以及组合 PHY 的 DP 侧操作的入口。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-CONN
//
// 本文件对应设计文档的 DPA-TC-CONN-IF。接口的契约（GUID、接口表、状态快照、取得接口的步骤）在
// usbc/usbc_dpif.h。接口表的函数都在 PASSIVE_LEVEL 被调用；Context 是本设备的上下文。
// 引用计数：接口表随设备对象存在，引用与释放不计数（WdfDeviceInterfaceReferenceNoOp）；调用方打开本设备
// 得到的文件对象使设备在它关闭之前不会被移除，调用方在收到移除通知时注销事件并关闭设备。
// 组合 PHY 的上电、设速率、设摆幅三个 DP 函数在 DP 没有配置时返回 STATUS_DEVICE_NOT_READY，日志写出调用名；
// 下电是例外，拔出之后仍要能完成。
#include <ntddk.h>
#include <wdf.h>

#include "usbc.h"

// 设备接口类与接口类型共用的 GUID，数值与 usbc_dpif.h 的 RK3588USBC_DP_INTERFACE_GUID_TEXT 相同。
static const GUID UsbcDpInterfaceGuid = RK3588USBC_DP_INTERFACE_GUID_INIT;

static NTSTATUS
UsbcDpRegisterEvent (PVOID Context, RK3588USBC_DP_EVENT_CALLBACK *Callback, PVOID CallbackContext)
{
  USBC_DEVICE *ctx = (USBC_DEVICE *)Context;
  uint32_t index;
  uint32_t slot = USBC_ALT_SUBSCRIBERS;
  NTSTATUS status = STATUS_SUCCESS;

  if (Callback == NULL) {
    UsbcLog(ctx, "E dpif: register-event rejected (callback is null)");
    return STATUS_INVALID_PARAMETER;
  }
  WdfWaitLockAcquire(ctx->EventLock, NULL);
  for (index = 0; index < USBC_ALT_SUBSCRIBERS; index++) {
    if (ctx->Alt.Subscribers[index].Callback != NULL && ctx->Alt.Subscribers[index].Context == CallbackContext) {
      slot = index;   // 同一个订阅者重复登记：替换
      break;
    }
    if (ctx->Alt.Subscribers[index].Callback == NULL && slot == USBC_ALT_SUBSCRIBERS) {
      slot = index;
    }
  }
  if (slot == USBC_ALT_SUBSCRIBERS) {
    status = STATUS_INSUFFICIENT_RESOURCES;
  } else {
    ctx->Alt.Subscribers[slot].Callback = Callback;
    ctx->Alt.Subscribers[slot].Context = CallbackContext;
  }
  WdfWaitLockRelease(ctx->EventLock);

  if (NT_SUCCESS(status)) {
    UsbcLog(ctx, "I dpif: event callback registered");
  } else {
    UsbcLog(ctx, "E dpif: register-event rejected (all %u subscriber slots in use)", USBC_ALT_SUBSCRIBERS);
  }
  return status;
}

// 注销。取 EventLock：发事件期间持有这把锁，返回时没有正在运行的回调。
static VOID
UsbcDpUnregisterEvent (PVOID Context, PVOID CallbackContext)
{
  USBC_DEVICE *ctx = (USBC_DEVICE *)Context;
  uint32_t index;

  WdfWaitLockAcquire(ctx->EventLock, NULL);
  for (index = 0; index < USBC_ALT_SUBSCRIBERS; index++) {
    if (ctx->Alt.Subscribers[index].Callback != NULL && ctx->Alt.Subscribers[index].Context == CallbackContext) {
      ctx->Alt.Subscribers[index].Callback = NULL;
      ctx->Alt.Subscribers[index].Context = NULL;
    }
  }
  WdfWaitLockRelease(ctx->EventLock);
  UsbcLog(ctx, "I dpif: event callback unregistered");
}

static NTSTATUS
UsbcDpQueryState (PVOID Context, RK3588USBC_DP_STATE *State)
{
  USBC_DEVICE *ctx = (USBC_DEVICE *)Context;

  if (State == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  UsbcAltQueryState(ctx, State);
  return STATUS_SUCCESS;
}

// DP 是否已配置。没有配置时写出调用名与当时的状态。这里只是放锁前快照；组合 PHY 一侧取到 PhyLock 之后
// 还要再查 Phy.DpAllowed，拔出与退出 DP 模式不能利用两次检查之间的窗口。
static NTSTATUS
UsbcDpRequireConfigured (USBC_DEVICE *Ctx, const char *Call)
{
  RK3588USBC_DP_STATE state;

  UsbcAltQueryState(Ctx, &state);
  if (state.Available == 0 || state.DpConfigured == 0) {
    UsbcLog(Ctx, "E dpif: %s rejected (available %u, dp configured %u)", Call, state.Available, state.DpConfigured);
    return STATUS_DEVICE_NOT_READY;
  }
  return STATUS_SUCCESS;
}

static NTSTATUS
UsbcDpPhyPowerOn (PVOID Context)
{
  USBC_DEVICE *ctx = (USBC_DEVICE *)Context;
  NTSTATUS status = UsbcDpRequireConfigured(ctx, "dp-phy-power-on");

  return NT_SUCCESS(status) ? UsbcPhyDpPowerOn(ctx) : status;
}

// 下电不要求 DP 已配置：拔出之后 GPU 内核驱动关输出时配置已经清掉，下电仍要能做完。
static NTSTATUS
UsbcDpPhyPowerOff (PVOID Context)
{
  return UsbcPhyDpPowerOff((USBC_DEVICE *)Context);
}

static NTSTATUS
UsbcDpPhySetRate (PVOID Context, ULONG LinkRateMbps, ULONG Lanes, ULONG Ssc)
{
  USBC_DEVICE *ctx = (USBC_DEVICE *)Context;
  NTSTATUS status = UsbcDpRequireConfigured(ctx, "dp-phy-set-rate");

  return NT_SUCCESS(status) ? UsbcPhyDpSetRate(ctx, LinkRateMbps, Lanes, Ssc) : status;
}

static NTSTATUS
UsbcDpPhySetVoltages (PVOID Context, ULONG Lanes, const UCHAR *Swing, const UCHAR *PreEmphasis)
{
  USBC_DEVICE *ctx = (USBC_DEVICE *)Context;
  NTSTATUS status = UsbcDpRequireConfigured(ctx, "dp-phy-set-voltages");

  if (NT_SUCCESS(status) && (Swing == NULL || PreEmphasis == NULL)) {
    UsbcLog(ctx, "E dpif: dp-phy-set-voltages rejected (null array)");
    status = STATUS_INVALID_PARAMETER;
  }
  return NT_SUCCESS(status) ? UsbcPhyDpSetVoltages(ctx, Lanes, Swing, PreEmphasis) : status;
}

// 建设备接口并登记接口表。EvtDriverDeviceAdd 里调用。
NTSTATUS
UsbcDpInterfaceCreate (WDFDEVICE Device, USBC_DEVICE *Ctx)
{
  RK3588USBC_DP_INTERFACE dpInterface;
  WDF_QUERY_INTERFACE_CONFIG config;
  NTSTATUS status;

  status = WdfDeviceCreateDeviceInterface(Device, &UsbcDpInterfaceGuid, NULL);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  // 框架在设备启动时会自动启用设备接口，可能早于进入 D0 的回调做完。这不要紧：接口表的 QueryState 在
  // 进入 D0 的回调把状态置为可用之前报告 Available 为 0，调用方按连接器不可用处理。

  RtlZeroMemory(&dpInterface, sizeof(dpInterface));
  dpInterface.Header.Size = (USHORT)sizeof(dpInterface);
  dpInterface.Header.Version = (USHORT)RK3588USBC_DP_INTERFACE_VERSION;
  dpInterface.Header.Context = Ctx;
  dpInterface.Header.InterfaceReference = WdfDeviceInterfaceReferenceNoOp;
  dpInterface.Header.InterfaceDereference = WdfDeviceInterfaceDereferenceNoOp;
  dpInterface.RegisterEvent = UsbcDpRegisterEvent;
  dpInterface.UnregisterEvent = UsbcDpUnregisterEvent;
  dpInterface.QueryState = UsbcDpQueryState;
  dpInterface.DpPhyPowerOn = UsbcDpPhyPowerOn;
  dpInterface.DpPhyPowerOff = UsbcDpPhyPowerOff;
  dpInterface.DpPhySetRate = UsbcDpPhySetRate;
  dpInterface.DpPhySetVoltages = UsbcDpPhySetVoltages;

  WDF_QUERY_INTERFACE_CONFIG_INIT(&config, (PINTERFACE)&dpInterface, &UsbcDpInterfaceGuid, NULL);
  status = WdfDeviceAddQueryInterface(Device, &config);
  if (NT_SUCCESS(status)) {
    Ctx->DpInterfaceCreated = 1;
  }
  return status;
}

// 进入 D0 时启用设备接口，离开 D0 时关闭。
void
UsbcDpInterfaceEnable (USBC_DEVICE *Ctx, BOOLEAN Enable)
{
  if (Ctx->DpInterfaceCreated != 0) {
    WdfDeviceSetDeviceInterfaceState(Ctx->Device, &UsbcDpInterfaceGuid, NULL, Enable);
  }
}
