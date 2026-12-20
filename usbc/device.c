// device.c：连接器驱动的入口、设备对象的建立、ACPI 资源的分类、I2C 目标的打开、中断对象的建立与电源回调。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-CONN
//
// 本文件对应设计文档的 DPA-TC-CONN-DEV：
//   DriverEntry、EvtDriverDeviceAdd：向 UcmTcpciCx 登记，建设备、诊断队列与诊断设备接口、给 GPU 内核驱动的
//     设备接口、退到轮询用的定时器。
//   EvtDevicePrepareHardware：分类资源并记下中断描述符与两条 GPIO 连接，映射组合 PHY0 的块，打开 SPB 目标，
//     建中断对象（建不了时退到定时轮询）。
//   EvtDeviceD0Entry：关 5V，初始化 FUSB302，探测并接管组合 PHY0 的现状，把端口控制器交给 UcmTcpciCx 运行，
//     启用给 GPU 内核驱动的设备接口。
//   EvtDeviceD0Exit：按相反的顺序停下；5V 关、HPD 与 SBU 偏置写低、FUSB302 软复位。
//   EvtDeviceReleaseHardware：删掉端口控制器对象，关闭目标，撤掉 PHY 的映射。
#include <ntddk.h>
#include <wdf.h>
#include <ntstrsafe.h>

// reshub.h 的正文按 RESHUB_USE_HELPER_ROUTINES 分成两套；不定义时连路径的拼法都不声明，定义后才启用 helper 例程拼路径。
#define RESHUB_USE_HELPER_ROUTINES
#include <reshub.h>

// 生成驱动包的脚本写的版本头。本文件在 init 行里报告版本，必须取它（usbc.h 的 usbc_ioctl.h 用它的值），
// 所以放在 usbc.h 之前。
#include "usbcversion.h"
#include "usbc.h"

// usbc_calc.h 与 usbc_ioctl.h 里的分类常量按 WDK 的取值写死，供主机单测使用；这里核对两者一致。
C_ASSERT(USBC_CM_TYPE_INTERRUPT == CmResourceTypeInterrupt);
C_ASSERT(USBC_CM_TYPE_MEMORY == CmResourceTypeMemory);
C_ASSERT(USBC_CM_TYPE_MEMORY_LARGE == CmResourceTypeMemoryLarge);
C_ASSERT(USBC_CM_TYPE_CONNECTION == CmResourceTypeConnection);
C_ASSERT(USBC_CM_CLASS_GPIO == CM_RESOURCE_CONNECTION_CLASS_GPIO);
C_ASSERT(USBC_CM_CLASS_SERIAL == CM_RESOURCE_CONNECTION_CLASS_SERIAL);
C_ASSERT(USBC_CM_TYPE_GPIO_IO == CM_RESOURCE_CONNECTION_TYPE_GPIO_IO);
C_ASSERT(USBC_CM_TYPE_SERIAL_I2C == CM_RESOURCE_CONNECTION_TYPE_SERIAL_I2C);
C_ASSERT(USBC_LOG_LINE_MAX == sizeof(((USBC_LOG_LINE *)0)->Text));

// 按资源类型逐个描述符计数，记下 I2C 连接资源的 ConnectionId、两条 GPIO 输出连接的 ConnectionId（按 _CRS 里的
// 顺序：第一条是 5V 开关，第二条是 SBU 偏置）、中断描述符（建中断对象用），以及组合 PHY0 的窗口。原始表与
// 译过的表逐项一一对应，第 index 项对第 index 项。
static void
UsbcCollectResources (USBC_DEVICE *Ctx, WDFCMRESLIST ResourcesRaw, WDFCMRESLIST ResourcesTranslated)
{
  ULONG count = WdfCmResourceListGetCount(ResourcesTranslated);
  ULONG index;

  RtlZeroMemory(&Ctx->Counts, sizeof(Ctx->Counts));
  Ctx->I2cConnectionId.QuadPart = 0;
  Ctx->GpioVbus.ConnectionId.QuadPart = 0;
  Ctx->GpioSbu.ConnectionId.QuadPart = 0;
  Ctx->AlertInterruptRaw = NULL;
  Ctx->AlertInterruptTranslated = NULL;
  Ctx->PhyPhysical.QuadPart = 0;
  Ctx->PhyLength = 0;

  for (index = 0; index < count; index++) {
    PCM_PARTIAL_RESOURCE_DESCRIPTOR descriptor = WdfCmResourceListGetDescriptor(ResourcesTranslated, index);
    PCM_PARTIAL_RESOURCE_DESCRIPTOR raw = WdfCmResourceListGetDescriptor(ResourcesRaw, index);
    USBC_RES_KIND kind;

    if (descriptor == NULL || raw == NULL) {
      break;
    }
    if (descriptor->Type == CmResourceTypeConnection) {
      kind = UsbcCountResource(&Ctx->Counts, descriptor->Type,
                               descriptor->u.Connection.Class, descriptor->u.Connection.Type);
      if (kind == UsbcResI2c && Ctx->I2cConnectionId.QuadPart == 0) {
        Ctx->I2cConnectionId.LowPart = descriptor->u.Connection.IdLowPart;
        Ctx->I2cConnectionId.HighPart = (LONG)descriptor->u.Connection.IdHighPart;
      }
      if (kind == UsbcResGpioOutput) {
        USBC_GPIO *gpio = (Ctx->GpioVbus.ConnectionId.QuadPart == 0) ? &Ctx->GpioVbus : &Ctx->GpioSbu;

        if (gpio->ConnectionId.QuadPart == 0) {
          gpio->ConnectionId.LowPart = descriptor->u.Connection.IdLowPart;
          gpio->ConnectionId.HighPart = (LONG)descriptor->u.Connection.IdHighPart;
        }
      }
    } else {
      UsbcCountResource(&Ctx->Counts, descriptor->Type, 0, 0);
      // 只取第一条中断：PrepareHardware 期间建中断对象时两条都要传（见 alert.c 的 UsbcAlertCreate）。
      if (descriptor->Type == CmResourceTypeInterrupt && Ctx->AlertInterruptTranslated == NULL) {
        Ctx->AlertInterruptRaw = raw;
        Ctx->AlertInterruptTranslated = descriptor;
      }
      // 只取第一块普通内存：ACPI 的 Memory32Fixed 译成 CmResourceTypeMemory，PHY0 的窗口就从这里来。
      // MemoryLarge 本设备的表里没有，不处理。
      if (descriptor->Type == CmResourceTypeMemory && Ctx->PhyLength == 0) {
        Ctx->PhyPhysical = descriptor->u.Memory.Start;
        Ctx->PhyLength = descriptor->u.Memory.Length;
      }
    }
  }
}

// 打开 FUSB302 所在的 I2C 目标。失败时只记录与计数，不使设备启动失败：I2C 控制器可能晚于本设备启动，
// 之后由 EvtDeviceD0Entry 与每个诊断请求重试（见 docs/usbc-dp/typec/connector/design.md 的"ACPI 节点"一节）。
NTSTATUS
UsbcSpbEnsureOpen (USBC_DEVICE *Ctx)
{
  WDF_OBJECT_ATTRIBUTES attributes;
  WDF_IO_TARGET_OPEN_PARAMS openParams;
  UNICODE_STRING deviceName;
  WCHAR nameBuffer[RESOURCE_HUB_PATH_SIZE];
  NTSTATUS status;

  if (Ctx->I2cConnectionId.QuadPart == 0) {
    // 资源里没有 I2C 连接，没有可打开的路径；缺项已在 PrepareHardware 里写过。
    return STATUS_DEVICE_CONFIGURATION_ERROR;
  }

  WdfWaitLockAcquire(Ctx->SpbLock, NULL);

  // 是否已打开要在锁内判断：进入 D0 与诊断请求这两个 PASSIVE 入口可能同时到这里，锁外判断会让第二个再打开一次，
  // WdfIoTargetOpen 返回错误，状态里多一次假失败，日志多一行假的失败。
  if (Ctx->SpbOpen != 0) {
    WdfWaitLockRelease(Ctx->SpbLock);
    return STATUS_SUCCESS;
  }

  Ctx->SpbOpenAttempts++;
  status = STATUS_SUCCESS;
  if (Ctx->SpbTarget == NULL) {
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ParentObject = Ctx->Device;
    status = WdfIoTargetCreate(Ctx->Device, &attributes, &Ctx->SpbTarget);
  }

  if (NT_SUCCESS(status)) {
    RtlInitEmptyUnicodeString(&deviceName, nameBuffer, sizeof(nameBuffer));
    status = RESOURCE_HUB_CREATE_PATH_FROM_ID(&deviceName,
                                              Ctx->I2cConnectionId.LowPart,
                                              Ctx->I2cConnectionId.HighPart);
  }

  if (NT_SUCCESS(status)) {
    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&openParams, &deviceName, GENERIC_READ | GENERIC_WRITE);
    openParams.ShareAccess = 0;
    openParams.CreateDisposition = FILE_OPEN;
    openParams.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    status = WdfIoTargetOpen(Ctx->SpbTarget, &openParams);
  }

  WdfWaitLockRelease(Ctx->SpbLock);

  // 文本里不写第几次尝试：那样的数每次重试都不同，日志环的去重（UsbcLogAppend）就永远命中不了同一行。
  // 尝试次数与失败次数在 USBC_STATE 的 SpbOpenAttempts、SpbOpenFailures 里。
  if (NT_SUCCESS(status)) {
    Ctx->SpbOpen = 1;
    UsbcLog(Ctx, "I spb: open ok (i2c id 0x%08X%08X)",
            Ctx->I2cConnectionId.HighPart, Ctx->I2cConnectionId.LowPart);
  } else {
    Ctx->SpbOpenFailures++;
    Ctx->SpbLastStatus = (uint32_t)status;
    UsbcLog(Ctx, "W spb: open failed (status 0x%08X, i2c id 0x%08X%08X)",
            Ctx->SpbLastStatus, Ctx->I2cConnectionId.HighPart, Ctx->I2cConnectionId.LowPart);
  }
  return status;
}

static NTSTATUS
UsbcEvtDevicePrepareHardware (WDFDEVICE Device, WDFCMRESLIST ResourcesRaw, WDFCMRESLIST ResourcesTranslated)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(Device);
  USBC_RES_KIND kind;

  UsbcCollectResources(ctx, ResourcesRaw, ResourcesTranslated);
  ctx->Missing = UsbcMissingResources(&ctx->Counts);
  ctx->ResourcesOk = (ctx->Missing == 0) ? 1 : 0;

  if (ctx->ResourcesOk == 0) {
    for (kind = UsbcResI2c; kind <= UsbcResMemory; kind = (USBC_RES_KIND)(kind + 1)) {
      uint32_t have = UsbcResourceCount(&ctx->Counts, kind);
      uint32_t need = UsbcResourceRequired(kind);
      if (have < need) {
        UsbcLog(ctx, "E res: missing %s (have %u, need %u)", UsbcResourceName(kind), have, need);
      }
    }
    UsbcLog(ctx, "E res: classify failed (i2c=%u int=%u gpioio=%u memory=%u other=%u, missing 0x%X)",
            ctx->Counts.I2c, ctx->Counts.GpioInterrupt, ctx->Counts.GpioOutput, ctx->Counts.Memory,
            ctx->Counts.Other, ctx->Missing);
    ctx->DeviceState = USBC_DEVICE_STOPPED;
    return STATUS_DEVICE_CONFIGURATION_ERROR;
  }

  UsbcLog(ctx, "I res: ok (i2c=%u int=%u gpioio=%u memory=%u other=%u, i2c id 0x%08X%08X)",
          ctx->Counts.I2c, ctx->Counts.GpioInterrupt, ctx->Counts.GpioOutput, ctx->Counts.Memory,
          ctx->Counts.Other, ctx->I2cConnectionId.HighPart, ctx->I2cConnectionId.LowPart);
  ctx->DeviceState = USBC_DEVICE_STARTED;

  // 组合 PHY0 的块在这里映射：此时资源已分类，映射失败只记日志与计数，探测时再试一次。
  (void)UsbcPhyMap(ctx);

  // 失败已在 UsbcSpbEnsureOpen 里写日志与计数，设备仍然启动。
  (void)UsbcSpbEnsureOpen(ctx);

  // 中断对象在 PrepareHardware 期间建一次。建失败同样不影响设备启动：告警退到定时轮询（进入 D0 时启动），
  // 取状态与取快照仍然可用。
  if (ctx->AlertInterrupt == NULL) {
    (void)UsbcAlertCreate(ctx);
  }
  ctx->CcFallbackPolling = (uint32_t)UsbcCcNeedsFallbackPolling(ctx->AlertCreated);
  if (ctx->CcFallbackPolling != 0) {
    UsbcLog(ctx, "W cc: no interrupt object, alerts are polled from the fusb interrupt registers on a timer (%u ms per read)",
            USBC_CC_POLL_TICK_MS);
  }
  return STATUS_SUCCESS;
}

static NTSTATUS
UsbcEvtDeviceReleaseHardware (WDFDEVICE Device, WDFCMRESLIST ResourcesTranslated)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(Device);

  UNREFERENCED_PARAMETER(ResourcesTranslated);

  // 端口控制器对象先删：删之前它已停下，不会再有硬件请求用到下面要关的目标。
  UsbcTcpcDelete(ctx);
  UsbcGpioClose(ctx);
  if (ctx->SpbTarget != NULL && ctx->SpbOpen != 0) {
    WdfIoTargetClose(ctx->SpbTarget);
    ctx->SpbOpen = 0;
    UsbcLog(ctx, "I spb: closed");
  }
  // 框架在释放硬件时删掉 PrepareHardware 期间建的中断对象（见 WDF 的 pnpstatemachine.cpp，PnpReleaseHardware
  // 的"Delete all interrupt objects that were created in the prepare hardware callback"）：句柄留在上下文里会指向
  // 已删除的对象，清掉，下一次 PrepareHardware 重新建。
  ctx->AlertInterrupt = NULL;
  ctx->AlertCreated = 0;
  // 中断对象已由框架删掉，这里没有并发的回调；用 Interlocked 只为与标志的其余读写一致。
  InterlockedExchange(&ctx->AlertRestartRequested, 0);
  ctx->CcPollTimerRun = 0;
  // PHY 的映射在释放资源时撤掉：下一次 PrepareHardware 重新映射。GPU 内核驱动经接口表的调用不经过框架的电源
  // 管理，这时可能正持 PhyLock 访问 PHY：持同一把锁先置 STOPPED（之后的映射请求被拒绝），再撤映射。
  WdfWaitLockAcquire(ctx->PhyLock, NULL);
  ctx->DeviceState = USBC_DEVICE_STOPPED;
  UsbcPhyUnmap(ctx);
  WdfWaitLockRelease(ctx->PhyLock);
  return STATUS_SUCCESS;
}

static NTSTATUS
UsbcEvtDeviceD0Entry (WDFDEVICE Device, WDF_POWER_DEVICE_STATE PreviousState)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(Device);
  USBC_PHY_SNAPSHOT phy;

  UNREFERENCED_PARAMETER(PreviousState);

  if (ctx->ResourcesOk == 0) {
    return STATUS_SUCCESS;
  }
  // 先把 5V 开关写低，再初始化 FUSB302：驱动没有在监视的这段时间里，接着的设备可能已经换成供电端。
  // 之后由系统重新检测对端，按规则决定开不开 5V。
  UsbcGpioEnsureOpen(ctx);
  (void)UsbcVbusSet(ctx, 0);
  ctx->Tcpc.SourcingVbus = 0;

  // 资源齐、目标还没打开时重试一次；已打开时什么也不做。
  (void)UsbcSpbEnsureOpen(ctx);
  // 失败只记日志：读不到 FUSB302 时端口控制器不交给系统，设备仍然启动，诊断请求可用。
  (void)UsbcTcpcChipInit(ctx);
  // 中断对象不在这里打开：框架在本回调返回之后连接并打开它，离开 D0 时关闭并断开。
  // 中断对象建不起来时在这里启动定时轮询：D0 期间每 200 ms 读一次 FUSB302 的中断寄存器。
  UsbcCcPollStart(ctx);

  // 组合 PHY0：读前逐项核对时钟门、APB 复位与 PD_VO0，再按读数接管现状（能沿用就不重新初始化）。
  (void)UsbcPhyProbe(ctx, &phy);
  UsbcPhyAdopt(ctx, &phy);

  UsbcAltStart(ctx);
  // 交给 UcmTcpciCx 运行。之后它随时会发硬件请求。
  (void)UsbcTcpcStart(ctx);
  UsbcDpInterfaceEnable(ctx, TRUE);
  return STATUS_SUCCESS;
}

static NTSTATUS
UsbcEvtDeviceD0Exit (WDFDEVICE Device, WDF_POWER_DEVICE_STATE TargetState)
{
  USBC_DEVICE *ctx = UsbcDeviceGet(Device);
  POWER_ACTION action;

  UNREFERENCED_PARAMETER(TargetState);

  if (ctx->ResourcesOk == 0) {
    return STATUS_SUCCESS;
  }
  // 停止行落盘的时机：只有系统关机（电源动作为 PowerActionShutdown、PowerActionShutdownReset 或
  // PowerActionShutdownOff）时不写，那时文件系统已关闭，驱动不发起文件 I/O。设备停用、重启与移除同样以
  // WdfPowerDeviceD3Final 离开 D0，这时要写，因此按系统电源动作判断而不是按目标状态判断。回调末尾清回 0，
  // 释放硬件资源时的停止路径不再写文件。
  action = WdfDeviceGetSystemPowerAction(Device);
  ctx->StopLogToFile = (action == PowerActionShutdown || action == PowerActionShutdownReset ||
                        action == PowerActionShutdownOff) ? 0u : 1u;
  // 中断对象在本回调之前已由框架关闭并断开，正在运行的中断回调与它的工作项也已返回，这里不碰它。
  // 顺序：先收起给 GPU 内核驱动的设备接口，让系统停止发硬件请求；再停定时轮询（等正在运行的一次读完，
  // 它可能正持 SpbLock），告警不再进来；然后关 5V、HPD 与 SBU 偏置写低、通知 GPU 内核驱动连接器不可用；
  // 最后屏蔽芯片的中断并软复位。
  UsbcDpInterfaceEnable(ctx, FALSE);
  UsbcTcpcStop(ctx);
  UsbcCcPollStop(ctx);
  (void)UsbcVbusSet(ctx, 0);
  ctx->Tcpc.SourcingVbus = 0;
  UsbcAltStop(ctx);
  (void)UsbcTcpcChipQuiesce(ctx);
  ctx->StopLogToFile = 0;
  return STATUS_SUCCESS;
}

static NTSTATUS
UsbcEvtDeviceAdd (WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
  WDF_PNPPOWER_EVENT_CALLBACKS pnpPower;
  WDF_IO_QUEUE_CONFIG queueConfig;
  WDF_OBJECT_ATTRIBUTES attributes;
  WDFDEVICE device;
  WDFQUEUE diagQueue;
  USBC_DEVICE *ctx;
  NTSTATUS status;

  UNREFERENCED_PARAMETER(Driver);

  // 诊断请求的缓冲由 I/O 管理器换到系统空间，驱动只碰系统缓冲。
  WdfDeviceInitSetIoType(DeviceInit, WdfDeviceIoBuffered);

  WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpPower);
  pnpPower.EvtDevicePrepareHardware = UsbcEvtDevicePrepareHardware;
  pnpPower.EvtDeviceReleaseHardware = UsbcEvtDeviceReleaseHardware;
  pnpPower.EvtDeviceD0Entry = UsbcEvtDeviceD0Entry;
  pnpPower.EvtDeviceD0Exit = UsbcEvtDeviceD0Exit;
  WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpPower);

  // 向 UcmTcpciCx 登记要在建设备对象之前做。失败时还没有设备上下文，日志环不可用。
  status = UsbcTcpcDeviceInit(DeviceInit);
  if (!NT_SUCCESS(status)) {
    return status;
  }

  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, USBC_DEVICE);
  status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
  if (!NT_SUCCESS(status)) {
    return status;
  }

  ctx = UsbcDeviceGet(device);
  RtlZeroMemory(ctx, sizeof(*ctx));
  ctx->Device = device;
  ctx->DeviceState = USBC_DEVICE_STOPPED;
  status = UsbcDiagInit(device, ctx);
  if (!NT_SUCCESS(status)) {
    return status;   // 此处还没有可写的日志环
  }
  status = UsbcTcpcDeviceCreated(device, ctx);
  if (!NT_SUCCESS(status)) {
    return status;   // 原因已写进日志
  }
  // 退到轮询用的定时器现在建好：PrepareHardware 里建不起中断时，D0 期间靠它定时读 FUSB302。
  // 定时器随设备对象销毁；建失败时设备启动失败——退到轮询这条路的前提是有一个定时器。
  status = UsbcCcPollTimerCreate(device, ctx);
  if (!NT_SUCCESS(status)) {
    UsbcLog(ctx, "E cc: timer create failed (status 0x%08X)", (uint32_t)status);
    return status;
  }
  // 接入结论的期限定时器：接上时装一次，期限到时写出这一次接入的结论（见 altmode.c）。没有它，
  // 没有进入 DP 交替模式的设备（例如 U 盘）就永远不会写下结论。同样随设备对象销毁。
  status = UsbcConnectTimerCreate(device, ctx);
  if (!NT_SUCCESS(status)) {
    UsbcLog(ctx, "E connect: timer create failed (status 0x%08X)", (uint32_t)status);
    return status;
  }
  // 版本串的四段取自 usbcversion.h（tools\build-usbc.ps1 每次生成驱动包写它）：日志的 init 行、USBC_STATE.DriverVersion、
  // .rc 的版本资源与包里 INF 的 DriverVer 是同一个值。
  UsbcLog(ctx, "I init: rk3588usbc %u.%u.%u.%u (device %p)",
          USBC_VER_MAJOR, USBC_VER_MINOR, USBC_VER_REVISION, USBC_VER_BUILD, (PVOID)device);

  // 诊断请求的顺序队列：串行处理，一次只有一个请求在驱动里。先按缺省队列建；类扩展已经占用缺省队列时，
  // 改建普通队列并把设备控制请求分派给它。两种都建不起来时没有诊断接口，设备仍然启动：连接器的功能
  // 不依赖诊断。
  WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueConfig, WdfIoQueueDispatchSequential);
  queueConfig.EvtIoDeviceControl = UsbcEvtIoDeviceControl;
  queueConfig.EvtIoDefault = UsbcEvtIoDefault;
  status = WdfIoQueueCreate(device, &queueConfig, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
  if (!NT_SUCCESS(status)) {
    UsbcLog(ctx, "W init: default queue create failed (status 0x%08X), trying a dispatched queue", (uint32_t)status);
    WDF_IO_QUEUE_CONFIG_INIT(&queueConfig, WdfIoQueueDispatchSequential);
    queueConfig.EvtIoDeviceControl = UsbcEvtIoDeviceControl;
    status = WdfIoQueueCreate(device, &queueConfig, WDF_NO_OBJECT_ATTRIBUTES, &diagQueue);
    if (NT_SUCCESS(status)) {
      status = WdfDeviceConfigureRequestDispatching(device, diagQueue, WdfRequestTypeDeviceControl);
    }
    if (!NT_SUCCESS(status)) {
      UsbcLog(ctx, "E init: diag queue not available (status 0x%08X), diagnostics disabled", (uint32_t)status);
    }
  }

  status = UsbcDiagCreateInterface(device);
  if (!NT_SUCCESS(status)) {
    UsbcLog(ctx, "E init: diag interface create failed (status 0x%08X)", (uint32_t)status);
    return status;
  }
  UsbcLog(ctx, "I init: diag interface %s", USBC_DIAG_INTERFACE_GUID_TEXT);

  status = UsbcDpInterfaceCreate(device, ctx);
  if (!NT_SUCCESS(status)) {
    UsbcLog(ctx, "E init: dp interface create failed (status 0x%08X)", (uint32_t)status);
    return status;
  }
  UsbcLog(ctx, "I init: dp interface %s", RK3588USBC_DP_INTERFACE_GUID_TEXT);
  return STATUS_SUCCESS;
}

NTSTATUS
DriverEntry (PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
  WDF_DRIVER_CONFIG config;

  WDF_DRIVER_CONFIG_INIT(&config, UsbcEvtDeviceAdd);
  config.DriverPoolTag = USBC_POOL_TAG;
  return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}
