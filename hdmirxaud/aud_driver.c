// aud_driver.c：输入音频驱动 rk3588hdmirxaud.sys 的入口、设备分派、资源与 _DSD 解析、
// 驱动间回调的登记与状态接收。
// 文档：HRX-CAP-AUD（docs/hdmi-rx/capture/audio/design.md 的"输入音频驱动"一节）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 框架：KMDF + ACX（[HRX-CAP-AUD] 的"设计选择"；开发板的系统带 Acx01000.sys）。入口照 ACX 样例
// AudioCodec（ext-src\windows-driver-samples-stream\audio\Acx\Samples\AudioCodec\Driver 的
// Driver.cpp 与 Device.cpp）：DriverEntry 建 WDF 驱动对象后 AcxDriverInitialize；EvtDeviceAdd
// 先 ACX_DEVICEINIT_CONFIG_INIT 与 AcxDeviceInitInitialize（核对返回值）、建 WDF 设备、再
// AcxDeviceInitialize。录音电路与实时流在
// aud_circuit.c / aud_stream.c：PrepareHardware 在登记驱动间回调之后建
// 端点工作项与录音电路；I2S7 与 DMA 在 aud_i2s.c：自映射 PMU1/CRU/I2S7
// 窗口、取 pl330dma 的接口，RxSelfTest 为 1 时接收 2 秒做自测；ReleaseHardware 依次收端点
// 工作项、移除电路、停接收与 DMA 并解除映射、注销回调，没有建成的对象跳过。
//
// 资源与 _DSD（EvtDevicePrepareHardware；HRXA 节点见 acpi/gpu0-ssdt.asl）：
//   _CRS 恰一块内存（0xFDDF8000 长 0x1000，I2S7 的寄存器窗口）与恰一个中断；_DSD 的
//   rockchip,dma 必须是 "DMA2"（I2S7 接在 DMAC2 上），rockchip,rx 必须是 0..31 的整数
//   （PL330 的外设请求上限；ACPI 交来 4 或 8 字节，8 字节的取值超出 32 位时拒绝）。不合格时
//   写出字段与取值并使设备启动失败（STATUS_DEVICE_CONFIGURATION_ERROR）。读 _DSD 的写法照社区
//   rk3xi2sbus（audio\Rockchip-Windows-Drivers\drivers\audio\rk3xi2sbus 的 rk-tplg.cpp）：
//   WdfIoTargetSendInternalIoctlSynchronously 发 IOCTL_ACPI_EVAL_METHOD_EX（方法名 "_DSD"），
//   第一次带只够装头部的输出缓冲取 STATUS_BUFFER_OVERFLOW 与要求的长度，再按该长度分配重发；
//   缓冲的判定在 aud_calc.h 的纯函数 AudCalcParseDsd（判定次序照社区 acpiutil.cpp）。这一步
//   只解析不映射：窗口与请求号记进设备上下文，I2S7 的映射与 DMA 在 aud_i2s.c。
//
// 驱动间接口（HRX-CAP-AUD-IF，hrx_audio_if.h；约定见 [HRX-CAP-AUD] 的"HRX-CAP-AUD-IF 驱动间接口"）：
//   本驱动以 Create = TRUE、AllowMultipleCallbacks = TRUE、OBJ_PERMANENT | OBJ_OPENIF 建/开
//   \Callback\RkHdmiRxAudio（与采集驱动同一组参数，加载先后不影响接口），登记回调后启动时发
//   一次类型 2 的"请求状态"。收到类型 1 的状态消息核对 Size 与 Version 后存进设备上下文并写
//   一行日志；本驱动自己发出的类型 2 与类型 3（电平报告，AudAudioIfSendLevel 经端点工作项发出）
//   经同一对象回到自己，忽略。回调里只复制消息，不访问硬件、
//   不等待。EvtDeviceReleaseHardware 注销并释放对象引用；注销之后收不到状态，最近一次状态
//   留在上下文里（插孔状态随它报告）。
//
// 关机通知（[HRX-CAP-AUD] 的日志一条）：派发表由框架填写，本驱动不改 DriverObject->MajorFunction，
// 因此 WdfDeviceCreate 之前给 IRP_MJ_SHUTDOWN 登记 WDM 预处理回调；PrepareHardware 末尾
// IoRegisterShutdownNotification 登记一次，ReleaseHardware 撤销。系统关机或重启时，I/O 管理器在
// 文件系统关闭与各设备进入 D3 之前发出这个请求：回调写一行、把环里的行同步落盘并关文件
// （AudLogStopFile(1)），自己完成请求（STATUS_SUCCESS）。此后离开 D0 的回调（AudEvtD0Exit）
// 写出的行只进内存环，因此日志文件里上一次开机的最后一行是关机通知那一行。

#include "aud.h"

// 版本四段由 vcxproj 由 Rk3588HdmiRxAudVersion 生成给 C 与 .rc（aud_driver.c 的 driver entry 行带版本，
// 便于下一次开机核对上一次的现装版本）；不用 msbuild 单独编译时缺省 0。
#ifndef AUD_VER_A
#define AUD_VER_A 0
#endif
#ifndef AUD_VER_B
#define AUD_VER_B 0
#endif
#ifndef AUD_VER_C
#define AUD_VER_C 0
#endif
#ifndef AUD_VER_D
#define AUD_VER_D 0
#endif

// aud_calc.h 的 _DSD 解析不含内核头，自带 acpiioct.h 的布局常量；这里核对它们与 SDK 一致
C_ASSERT(AUD_ACPI_OUTPUT_SIGNATURE == (ULONG)ACPI_EVAL_OUTPUT_BUFFER_SIGNATURE);
C_ASSERT(AUD_ACPI_OUTPUT_HEADER_BYTES == FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument));
C_ASSERT(AUD_ACPI_ARG_HEADER_BYTES == FIELD_OFFSET(ACPI_METHOD_ARGUMENT, Data));
C_ASSERT(AUD_ACPI_ARG_INTEGER == ACPI_METHOD_ARGUMENT_INTEGER);
C_ASSERT(AUD_ACPI_ARG_STRING == ACPI_METHOD_ARGUMENT_STRING);
C_ASSERT(AUD_ACPI_ARG_BUFFER == ACPI_METHOD_ARGUMENT_BUFFER);
C_ASSERT(AUD_ACPI_ARG_PACKAGE == ACPI_METHOD_ARGUMENT_PACKAGE);
C_ASSERT(RTL_FIELD_SIZE(AUD_DEVICE_CONTEXT, DmaName) == RTL_FIELD_SIZE(AUD_DSD_RESULT, DmaName));

static NTSTATUS AudEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit);
static NTSTATUS AudEvtPrepareHardware(WDFDEVICE Device, WDFCMRESLIST ResourceList, WDFCMRESLIST ResourceListTranslated);
static NTSTATUS AudEvtReleaseHardware(WDFDEVICE Device, WDFCMRESLIST ResourceListTranslated);
static NTSTATUS AudEvtD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE TargetState);
static NTSTATUS AudEvtWdmIrpPreprocessShutdown(WDFDEVICE Device, PIRP Irp);
static VOID     AudEvtContextCleanup(WDFOBJECT Device);
static NTSTATUS AudAudioIfStart(PAUD_DEVICE_CONTEXT Ctx);
static VOID     AudAudioIfCallback(PVOID Context, PVOID Argument1, PVOID Argument2);
static VOID     AudAudioIfStop(PAUD_DEVICE_CONTEXT Ctx);
// aud_i2s.c
NTSTATUS AudI2sHardwarePrepare(PAUD_DEVICE_CONTEXT Ctx);
VOID     AudI2sHardwareRelease(PAUD_DEVICE_CONTEXT Ctx);
VOID     AudI2sSelfTest(PAUD_DEVICE_CONTEXT Ctx);
// aud_stream.c 与 aud_circuit.c
VOID     AudStreamDriverEntry(PDRIVER_OBJECT DriverObject);
NTSTATUS AudStreamPrepareDevice(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx);
VOID     AudStreamReleaseDevice(PAUD_DEVICE_CONTEXT Ctx);
VOID     AudStreamReleaseI2s(PAUD_DEVICE_CONTEXT Ctx);
NTSTATUS AudCircuitPrepareHardware(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx);
VOID     AudCircuitReleaseHardware(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx);

// =====================================================================================================================
// 入口与设备分派
// =====================================================================================================================

// 入口（PASSIVE）：初始化日志，建 WDF 驱动对象（EvtDeviceAdd 交上来），再向 ACX 登记。
// AcxDriverInitialize 失败时设备无法创建（ACX 设备初始化依赖它），驱动加载失败。
NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    NTSTATUS            st;
    WDF_DRIVER_CONFIG   cfg;
    ACX_DRIVER_CONFIG   acxCfg;
    WDFDRIVER           driver;

    AudLogInit();
    AudLogLine(AUD_LOG_INFO, "driver entry: version %u.%u.%u.%u", AUD_VER_A, AUD_VER_B, AUD_VER_C, AUD_VER_D);
    // 端点工作项的 IoObject（状态变化后的插孔、格式与模式应用）
    AudStreamDriverEntry(DriverObject);
    WDF_DRIVER_CONFIG_INIT(&cfg, AudEvtDeviceAdd);
    st = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, &driver);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "driver entry: WdfDriverCreate -> 0x%08X", st);
        return st;
    }
    ACX_DRIVER_CONFIG_INIT(&acxCfg);
    st = AcxDriverInitialize(driver, &acxCfg);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "driver entry: AcxDriverInitialize -> 0x%08X", st);
        return st;
    }
    return st;
}

// Add（PASSIVE）：按 ACX 的次序初始化设备——ACX_DEVICEINIT_CONFIG_INIT 后 AcxDeviceInitInitialize
// （ACX 为将要建立的设备加缺省设置；配置结构必须先由 INIT 宏填 Size 与缺省值，返回值带
// _Must_inspect_result_，失败即设备添加失败）、设 PnP 电源回调、建 WDF 设备（上下文随框架分配并
// 清零）、设备状态置为可停用（见下面的注释）、AcxDeviceInitialize（ACX 的后置设置）。录音电路在
// PrepareHardware 里建立并加入设备（AcxDeviceAddCircuit 只能在 EvtDevicePrepareHardware 中调用，
// DDI 页），Add 里只做这几步。
static NTSTATUS AudEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    NTSTATUS                       st;
    WDF_PNPPOWER_EVENT_CALLBACKS   pnp;
    ACX_DEVICEINIT_CONFIG          devInitCfg;
    ACX_DEVICE_CONFIG              devCfg;
    WDF_DEVICE_STATE               devState;
    WDF_OBJECT_ATTRIBUTES          attr;
    WDFDEVICE                      device;
    PAUD_DEVICE_CONTEXT            ctx;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Driver);
    AudLogLine(AUD_LOG_INFO, "add device");

    ACX_DEVICEINIT_CONFIG_INIT(&devInitCfg);
    st = AcxDeviceInitInitialize(DeviceInit, &devInitCfg);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "add device: AcxDeviceInitInitialize -> 0x%08X", st);
        return st;
    }
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = AudEvtPrepareHardware;
    pnp.EvtDeviceReleaseHardware = AudEvtReleaseHardware;
    pnp.EvtDeviceD0Exit = AudEvtD0Exit;                // 系统关机时作为最后的处理停文件 I/O（落盘在关机通知里做）
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, AUD_DEVICE_CONTEXT);
    attr.EvtCleanupCallback = AudEvtContextCleanup;
    // 关机通知的入口：框架填写派发表（本驱动不改 DriverObject->MajorFunction），关机通知走 WDM
    // 预处理。必须在 WdfDeviceCreate 之前登记。登记失败只写原因，设备正常添加：关机时仍由离开 D0
    // 的回调停文件 I/O，那一行只留在内存环里，日志文件里上一次开机的最后一行停在此之前。
    st = WdfDeviceInitAssignWdmIrpPreprocessCallback(DeviceInit, AudEvtWdmIrpPreprocessShutdown,
                                                     IRP_MJ_SHUTDOWN, NULL, 0);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_WARNING,
                   "add device: WdfDeviceInitAssignWdmIrpPreprocessCallback for IRP_MJ_SHUTDOWN"
                   " -> 0x%08X; the shutdown line stays in the memory ring", st);
    }
    st = WdfDeviceCreate(&DeviceInit, &attr, &device);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "add device: WdfDeviceCreate -> 0x%08X", st);
        return st;
    }
    ctx = AudGetContext(device);
    ctx->Device = device;
    KeInitializeSpinLock(&ctx->AudIfLock);

    // 设备状态：NotDisableable 显式置为 WdfFalse，设备可停用。WDF_DEVICE_STATE 的取值里
    // WdfUseDefault 表示采用栈里下层驱动给的值（WDF_DEVICE_STATE 文档 Remarks 的原文与例子），
    // 而下层（ACPI 的 PDO）对本设备报 PNP_DEVICE_NOT_DISABLEABLE：开发板实测本设备的
    // DevNodeStatus = 0x0180000A 没有 DN_DISABLEABLE 0x2000，pnputil /disable-device 报
    // "Cannot disable critical system device"；同一 SSDT 的采集设备 RKCP3008 一样，采集驱动在
    // IRP_MN_QUERY_PNP_DEVICE_STATE 里清掉这一位后 devnode = 0x0180200A、disableable True，
    // 停用与启用正常（见 hdmirx/hrx_driver.c 的同名处理）。WdfFalse 显式改写为
    // 可停用，框架在处理该 IRP 时应用；本驱动的停止与移除都走 ReleaseHardware 的收尾序列。
    WDF_DEVICE_STATE_INIT(&devState);
    devState.NotDisableable = WdfFalse;
    WdfDeviceSetDeviceState(device, &devState);
    AudLogLine(AUD_LOG_INFO, "add device: device state NotDisableable = WdfFalse (disable allowed)");
    ACX_DEVICE_CONFIG_INIT(&devCfg);
    st = AcxDeviceInitialize(device, &devCfg);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "add device: AcxDeviceInitialize -> 0x%08X", st);
        return st;
    }
    AudLogLine(AUD_LOG_INFO, "add device done");
    return STATUS_SUCCESS;
}

// =====================================================================================================================
// 资源与 _DSD 解析（EvtDevicePrepareHardware；这一步不映射、不访问 I2S7）
// =====================================================================================================================

// 解析 _CRS（翻译后）：恰一块内存（基址 AUD_I2S_BASE、长度 AUD_I2S_LEN）与恰一个中断，
// 判定用 aud_calc.h 的 AudCalcCheckResources（主机单测以开发板上收到的资源核对它）。
// 不符时写出描述符数与第一个描述符的取值并回 STATUS_DEVICE_CONFIGURATION_ERROR。
static NTSTATUS AudResourceParse(WDFCMRESLIST Translated, PAUD_DEVICE_CONTEXT Ctx)
{
    ULONG   count;
    ULONG   i;
    ULONG   memCount = 0;
    ULONG   irqCount = 0;
    ULONG64 memBase = 0;
    ULONG   memLen = 0;
    ULONG   irqVector = 0;
    ULONG   why;

    count = WdfCmResourceListGetCount(Translated);
    for (i = 0; i < count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = WdfCmResourceListGetDescriptor(Translated, i);
        if (d->Type == CmResourceTypeMemory) {
            if (memCount == 0) {
                memBase = (ULONG64)d->u.Memory.Start.QuadPart;
                memLen = d->u.Memory.Length;
            }
            memCount++;
        } else if (d->Type == CmResourceTypeInterrupt) {
            if (irqCount == 0) {
                irqVector = d->u.Interrupt.Vector;
            }
            irqCount++;
        }
    }
    why = AudCalcCheckResources(memCount, irqCount, memBase, memLen);
    if (why == AUD_RES_BAD_COUNT) {
        AudLogLine(AUD_LOG_ERROR,
                   "prepare: resource descriptor counts are not qualified (memory %u, interrupt %u, want 1 and 1;"
                   " first memory 0x%I64X+0x%X) -> STATUS_DEVICE_CONFIGURATION_ERROR",
                   memCount, irqCount, memBase, memLen);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    if (why != AUD_RES_OK) {
        AudLogLine(AUD_LOG_ERROR,
                   "prepare: memory window is 0x%I64X+0x%X, want 0x%I64X+0x%X (the HRXA _CRS window)"
                   " -> STATUS_DEVICE_CONFIGURATION_ERROR",
                   memBase, memLen, AUD_I2S_BASE, (ULONG64)AUD_I2S_LEN);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    Ctx->I2sBase = memBase;
    Ctx->I2sLength = memLen;
    Ctx->IrqVector = irqVector;
    AudLogLine(AUD_LOG_INFO, "prepare: memory 0x%I64X+0x%X (I2S7 window), interrupt vector %u",
               memBase, memLen, irqVector);
    return STATUS_SUCCESS;
}

// 评估 ACPI 方法 "_DSD"（写法照 rk3xi2sbus 的 rk-tplg.cpp）：经设备自己的 IoTarget（下一层是
// ACPI 的 PDO）发 IOCTL_ACPI_EVAL_METHOD_EX。第一次带只够装头部的输出缓冲，_DSD 有内容时
// ACPI 回 STATUS_BUFFER_OVERFLOW，头的 Length 是要求的完整缓冲大小（含 12 字节的头）；按它分配
// 重发一次。成功回缓冲与分配的字节数（调用方用 ExFreePoolWithTag(AUD_POOL_TAG) 释放），失败回
// 状态。缓冲内容（签名、长度与参数）的判定在 AudCalcParseDsd。
static NTSTATUS AudQueryDsd(WDFDEVICE Device, PUCHAR *Out, PULONG OutBytes)
{
    ACPI_EVAL_INPUT_BUFFER_EX    input;
    ACPI_EVAL_OUTPUT_BUFFER      probe;
    WDF_MEMORY_DESCRIPTOR        inDesc;
    WDF_MEMORY_DESCRIPTOR        outDesc;
    PACPI_EVAL_OUTPUT_BUFFER     out;
    ULONG                        size;
    NTSTATUS                     st;

    *Out = NULL;
    *OutBytes = 0;
    RtlZeroMemory(&input, sizeof(input));
    input.Signature = ACPI_EVAL_INPUT_BUFFER_SIGNATURE_EX;
    st = RtlStringCchPrintfA(input.MethodName, sizeof(input.MethodName), "%s", "_DSD");
    if (!NT_SUCCESS(st)) {
        return st;
    }
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inDesc, &input, (ULONG)sizeof(input));
    RtlZeroMemory(&probe, sizeof(probe));
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outDesc, &probe, (ULONG)sizeof(probe));
    st = WdfIoTargetSendInternalIoctlSynchronously(WdfDeviceGetIoTarget(Device), NULL,
                                                   IOCTL_ACPI_EVAL_METHOD_EX, &inDesc, &outDesc, NULL, NULL);
    if (st != STATUS_BUFFER_OVERFLOW) {
        // _DSD 不存在、评估失败，或评估成功但没有参数（输出只有头部）：同样拿不到属性，回失败
        return NT_SUCCESS(st) ? STATUS_ACPI_INVALID_DATA : st;
    }
    size = probe.Length;
    if (size < sizeof(ACPI_EVAL_OUTPUT_BUFFER)) {
        return STATUS_ACPI_INVALID_DATA;
    }
    out = (PACPI_EVAL_OUTPUT_BUFFER)ExAllocatePool2(POOL_FLAG_NON_PAGED, size, AUD_POOL_TAG);
    if (out == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(out, size);
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outDesc, out, size);
    st = WdfIoTargetSendInternalIoctlSynchronously(WdfDeviceGetIoTarget(Device), NULL,
                                                   IOCTL_ACPI_EVAL_METHOD_EX, &inDesc, &outDesc, NULL, NULL);
    if (!NT_SUCCESS(st)) {
        ExFreePoolWithTag(out, AUD_POOL_TAG);
        return st;
    }
    *Out = (PUCHAR)out;
    *OutBytes = size;
    return STATUS_SUCCESS;
}

// 从 _DSD 输出缓冲读 rockchip,dma 与 rockchip,rx 进设备上下文。判定在 aud_calc.h 的纯函数
// AudCalcParseDsd（主机单测以开发板上收到的缓冲核对它）；这里按结果写出出问题的参数的偏移、
// 类型、长度与取值，不合格回 STATUS_DEVICE_CONFIGURATION_ERROR。
static NTSTATUS AudDsdParse(const UCHAR *Dsd, ULONG DsdBytes, PAUD_DEVICE_CONTEXT Ctx)
{
    AUD_DSD_RESULT r;

    switch (AudCalcParseDsd(Dsd, DsdBytes, &r)) {
    case AUD_DSD_OK:
        break;
    case AUD_DSD_BAD_HEADER:
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD output header is not qualified (signature 0x%08X, length %u,"
                   " buffer %u bytes; want signature 0x%08X and a length of 12..buffer bytes)"
                   " -> STATUS_DEVICE_CONFIGURATION_ERROR",
                   r.Type, r.Length, DsdBytes, AUD_ACPI_OUTPUT_SIGNATURE);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    case AUD_DSD_BAD_COUNT:
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD has %u argument(s), want 2 (UUID + package)"
                   " -> STATUS_DEVICE_CONFIGURATION_ERROR", r.Length);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    case AUD_DSD_BAD_UUID:
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD first argument at offset %u is not the device-properties UUID"
                   " daffd814-6eba-4d8c-8a91-bc9bbf4aa301 (type %u, length %u; want buffer type 2, length 16)"
                   " -> STATUS_DEVICE_CONFIGURATION_ERROR", r.Offset, r.Type, r.Length);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    case AUD_DSD_BAD_PACKAGE:
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD second argument at offset %u is not a package inside the"
                   " %u-byte buffer (type %u, length %u; want package type 3) -> STATUS_DEVICE_CONFIGURATION_ERROR",
                   r.Offset, DsdBytes, r.Type, r.Length);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    case AUD_DSD_BAD_ENTRY:
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD property argument at offset %u is malformed (type %u, length %u;"
                   " want Package (2) { 0-terminated string key, value } inside the property package)"
                   " -> STATUS_DEVICE_CONFIGURATION_ERROR", r.Offset, r.Type, r.Length);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    case AUD_DSD_BAD_DMA:
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD rockchip,dma = \"%s\" (type %u, length %u), want the string"
                   " \"%s\" (type 1, length 5) -> STATUS_DEVICE_CONFIGURATION_ERROR",
                   r.DmaName, r.Type, r.Length, AUD_DSD_DMA_NAME);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    case AUD_DSD_RX_NOT_INTEGER:
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD rockchip,rx is not an integer (type %u, length %u; want type 0"
                   " with length 4 or 8) -> STATUS_DEVICE_CONFIGURATION_ERROR", r.Type, r.Length);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    case AUD_DSD_RX_TOO_WIDE:
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD rockchip,rx = 0x%I64X (%u-byte integer) does not fit in 32 bits"
                   " -> STATUS_DEVICE_CONFIGURATION_ERROR", r.Raw, r.RxBytes);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    case AUD_DSD_RX_OUT_OF_RANGE:
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD rockchip,rx = %I64u (%u-byte integer), want an integer below %u"
                   " (the PL330 peripheral request limit) -> STATUS_DEVICE_CONFIGURATION_ERROR",
                   r.Raw, r.RxBytes, AUD_DSD_RX_REQUEST_MAX);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    default:   // AUD_DSD_KEY_MISSING
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD key missing (rockchip,dma %s, rockchip,rx %s)"
                   " -> STATUS_DEVICE_CONFIGURATION_ERROR",
                   r.HaveDma ? "present" : "missing", r.HaveRx ? "present" : "missing");
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    RtlCopyMemory(Ctx->DmaName, r.DmaName, sizeof(Ctx->DmaName));
    Ctx->RxRequest = r.RxRequest;
    AudLogLine(AUD_LOG_INFO, "prepare: _DSD rockchip,dma = \"%s\", rockchip,rx = %u (%u-byte integer)",
               Ctx->DmaName, Ctx->RxRequest, r.RxBytes);
    return STATUS_SUCCESS;
}

// PrepareHardware（PASSIVE）：解析 _CRS、读 _DSD，然后建/开回调对象并登记、发一次"请求状态"，
// 最后做 I2S7 的准备（aud_i2s.c：映射与 DMA 接口；RxSelfTest 为 1 时接收 2 秒做自测）。
// 任一步失败设备启动失败。重复启动（资源重评估）时全部重做：资源重新解析覆盖上下文，回调先注销
// 再登记（AudAudioIfStart 按登记句柄判重）。日志的落盘工作项也在这里建。
static NTSTATUS AudEvtPrepareHardware(WDFDEVICE Device, WDFCMRESLIST ResourceList, WDFCMRESLIST ResourceListTranslated)
{
    NTSTATUS            st;
    PAUD_DEVICE_CONTEXT ctx = AudGetContext(Device);
    PUCHAR              dsd = NULL;
    ULONG               dsdBytes = 0;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(ResourceList);
    AudLogLine(AUD_LOG_INFO, "prepare hardware");

    // 落盘工作项（日志从此落盘；Add 里的行先在环里，第一条新线触发时一并写出）
    st = AudLogAttachDevice(WdfDeviceWdmGetDeviceObject(Device));
    if (!NT_SUCCESS(st)) {
        return st;
    }

    st = AudResourceParse(ResourceListTranslated, ctx);
    if (!NT_SUCCESS(st)) {
        return st;
    }

    st = AudQueryDsd(Device, &dsd, &dsdBytes);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "prepare: _DSD not evaluated (status 0x%08X, method \"_DSD\")"
                   " -> STATUS_DEVICE_CONFIGURATION_ERROR", st);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    st = AudDsdParse(dsd, dsdBytes, ctx);
    ExFreePoolWithTag(dsd, AUD_POOL_TAG);
    if (!NT_SUCCESS(st)) {
        return st;
    }

    // 录音端点的工作项（先建：登记回调之后收到的状态变化要经它应用）
    st = AudStreamPrepareDevice(Device, ctx);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    // 驱动间接口：建/开回调对象、登记、发一次"请求状态"（AudAudioIfStart）
    st = AudAudioIfStart(ctx);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    // I2S7 与 DMA 的准备（映射、pl330dma 接口），随后按调试开关自测 2 秒
    st = AudI2sHardwarePrepare(ctx);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    // 录音电路：电路、引脚、插孔与格式表，设备进 D0 后端点可见
    st = AudCircuitPrepareHardware(Device, ctx);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    // 调试开关的自测持模式应用的互斥体进行：端点工作项的短时接收自检同样要开 I2S7
    AudStreamSelfTest(ctx);
    // 电路建成之前到达的状态（回调在电路之前登记）此时才能应用到格式列表：再排一次端点工作项
    AudStreamNotifyStatus(ctx);
    // 关机通知：系统关机或重启时，在文件系统关闭与各设备进入 D3 之前收到 IRP_MJ_SHUTDOWN，由
    // AudEvtWdmIrpPreprocessShutdown 写一行、同步落盘并停文件 I/O（与采集驱动的登记方式相同）。
    // 登记只做一次（资源重评估后的再次启动不重复登记），失败只写原因、设备正常启动：关机时仍由
    // 离开 D0 的回调停文件 I/O，那一行只留在内存环里。
    if (ctx->ShutdownRegistered == FALSE) {
        st = IoRegisterShutdownNotification(WdfDeviceWdmGetDeviceObject(Device));
        if (NT_SUCCESS(st)) {
            ctx->ShutdownRegistered = TRUE;
        } else {
            AudLogLine(AUD_LOG_WARNING,
                       "prepare: IoRegisterShutdownNotification for IRP_MJ_SHUTDOWN -> 0x%08X;"
                       " the shutdown line stays in the memory ring", st);
        }
    }
    AudLogLine(AUD_LOG_INFO, "prepare hardware done");
    return STATUS_SUCCESS;
}

// ReleaseHardware（PASSIVE）：先收端点工作项（置停止标志并等它空闲，最多 AUD_EP_IDLE_WAIT_MS：
// 工作项例程读插孔与主机引脚后调 ACX 的通知 API，须先空闲再删电路；其后到达的状态经停止
// 标志静默丢弃），再移除录音电路、停 I2S7 与 DMA（aud_i2s.c，正在运行时）并解除映射、注销回调并
// 释放对象引用、撤销关机通知的登记，停日志的落盘并关文件。停 I2S7 与解除映射持模式应用的互斥体进行
// （AudStreamReleaseI2s）：工作项等待超时后仍在执行时，它此后不会再启动接收、访问已解除的映射。
// EvtDevicePrepareHardware 返回错误时框架仍会调用本回调（[网页: https://learn.microsoft.com/windows-hardware/
// drivers/ddi/wdfdevice/nc-wdfdevice-evt_wdf_device_release_hardware]），此时 PrepareHardware 可能
// 停在任何一步。各收尾按自己的"已建成"标记或句柄判空，
// 没有建成的对象不等待、不释放、不解引用：端点工作项看 EpReady，电路看 Circuit，I2S7 看三处
// 映射与 I2sRunning，回调看登记句柄，关机通知看 ShutdownRegistered，日志看落盘工作项。各收尾都可
// 重复调用。
static NTSTATUS AudEvtReleaseHardware(WDFDEVICE Device, WDFCMRESLIST ResourceListTranslated)
{
    PAUD_DEVICE_CONTEXT ctx = AudGetContext(Device);

    PAGED_CODE();
    UNREFERENCED_PARAMETER(ResourceListTranslated);
    AudLogLine(AUD_LOG_INFO, "release hardware");
    AudStreamReleaseDevice(ctx);
    AudCircuitReleaseHardware(Device, ctx);
    AudStreamReleaseI2s(ctx);
    AudAudioIfStop(ctx);
    // 关机通知的登记在这里撤销：设备对象仍在（撤销要在上下文清理之前），此后不会再收到
    // IRP_MJ_SHUTDOWN。登记由 PrepareHardware 末尾做，启动失败的路径没有登记，标志为 FALSE。
    if (ctx->ShutdownRegistered) {
        IoUnregisterShutdownNotification(WdfDeviceWdmGetDeviceObject(Device));
        ctx->ShutdownRegistered = FALSE;
    }
    AudLogLine(AUD_LOG_INFO, "release hardware done");
    AudLogDetachDevice();
    return STATUS_SUCCESS;
}

// 关机通知的预处理回调（IRP_MJ_SHUTDOWN；关机线程上 PASSIVE_LEVEL，只有 PrepareHardware 末尾登记过的
// 设备对象才收到）。系统关机或重启时，I/O 管理器在文件系统关闭与各设备进入 D3 之前发出它——比离开
// D0 早，此时文件系统还在：写一行，把环里还没落盘的行同步写进文件并关文件（AudLogStopFile(1)），
// 此后不再打开、写入文件，也不再排落盘工作项，行只进内存环与内核调试输出。日志文件跨开机追加，
// 下一次开机后文件里上一次开机的最后一行就是这一行（[HRX-CAP-AUD] 的日志一条）。
// 请求自己完成：框架对 IRP_MJ_SHUTDOWN 没有要做的收尾，不交给框架。设备添加时登记预处理失败时本
// 回调不会被调用，此时由离开 D0 的回调停文件 I/O（那一行只留在内存环里）。
static NTSTATUS AudEvtWdmIrpPreprocessShutdown(WDFDEVICE Device, PIRP Irp)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Device);
    AudLogLine(AUD_LOG_WARNING,
               "shutdown notification: the log file is flushed and closed;"
               " later lines stay in the memory ring");
    AudLogStopFile(1);
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

// D0Exit（PASSIVE；登记与取系统电源动作的写法照 ACX 样例 AudioCodec 的 Driver\Device.cpp 中
// Codec_EvtDeviceD0Exit）：只处理系统关机。WdfDeviceGetSystemPowerAction 为
// PowerActionShutdown、PowerActionShutdownReset 或 PowerActionShutdownOff 时停日志的文件 I/O：写一行，
// 此后的行只进内存环与内核调试输出，不再打开、写入日志文件，也不再排落盘工作项。做法照采集驱动在
// 系统关机的进入 D3 时停文件 I/O（hdmirx/hrx_driver.c 的 HrxSetPowerDevice）：这一刻文件系统可能
// 已经关闭 [推断]，因此不先落盘——落盘与关文件由上面的关机通知做（它先到），本回调留作最后的处理，
// 只写内存环。其余的离开 D0（停用、移除、睡眠、资源重新分配）不做任何事。
static NTSTATUS AudEvtD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE TargetState)
{
    POWER_ACTION action;

    PAGED_CODE();
    action = WdfDeviceGetSystemPowerAction(Device);
    if (action == PowerActionShutdown || action == PowerActionShutdownReset || action == PowerActionShutdownOff) {
        AudLogLine(AUD_LOG_WARNING, "d0 exit: target state %d for a system shutdown (power action %d);"
                   " the log file is no longer written", (int)TargetState, (int)action);
        AudLogStopFile(0);
    }
    return STATUS_SUCCESS;
}

// 上下文清理（设备对象删除时；ReleaseHardware 之后正常路径已收完，这里作为最后的处理）：日志还没收尾时
// 尽力收一次。
// IRQL 约定（aud_calc.h 的 AudCalcCleanupMayTearDown）：本回调登记为设备对象的 EvtCleanupCallback
// （EvtDeviceAdd 里 WDF_OBJECT_ATTRIBUTES.EvtCleanupCallback），框架在对象被删除时调用它，对象内存随后
// 随最后一份引用释放才销毁（那是 EvtDestroyCallback 的位置 [SDK: wdf/kmdf/1.31/wdfobject.h 的
// WDF_OBJECT_ATTRIBUTES 两个回调字段]）。
// 设备对象只由框架在 PnP 移除与驱动卸载两条路径上删除，两条都在 PASSIVE 线程上；本驱动不对设备对象调
// WdfObjectDelete（电路等其余对象各有自己的清理）。样例在设备清理回调里直接做 ACX 的收尾、不按 IRQL
// 分支 [参考: ext-src/windows-driver-samples-stream/audio/Acx/Samples/AudioCodec/Driver/Device.cpp 的
// Codec_EvtDeviceContextCleanup]。
// 日志收尾要等落盘工作项出队并做文件 I/O，只能在 PASSIVE 做：这里没有 IRQL 分支，用断言钉住上面的
// 约定——框架若按更高的 IRQL 调它，说明对象登记写错了，要在 checked 构建里当场看见，而不是静默跳过
// 收尾。旧写法按"等于 PASSIVE 才收尾、更高 IRQL 整段跳过"处理，把工作项留到下一次清理，那不是一条
// 可达的路径，已删除。
static VOID AudEvtContextCleanup(WDFOBJECT Device)
{
    NT_ASSERT(AudCalcCleanupMayTearDown((unsigned int)KeGetCurrentIrql()) != 0u);
    UNREFERENCED_PARAMETER(Device);
    // 先写一行再收尾：AudLogDetachDevice 之后文件已关，这一行只留在内存环里。正常路径上
    // ReleaseHardware 已经把工作项释放、文件关上，这里的 DetachDevice 直接返回、StopFile 只置位。
    if (AudLogAttached()) {
        AudLogLine(AUD_LOG_WARNING,
                   "context cleanup: the flush work item was still attached (release hardware did not detach"
                   " the log); the log teardown runs here");
    } else {
        AudLogLine(AUD_LOG_INFO, "context cleanup: the log was already detached by release hardware");
    }
    AudLogDetachDevice();
    AudLogStopFile(0);
}

// =====================================================================================================================
// 驱动间接口（HRX-CAP-AUD-IF）：登记、状态接收与"请求状态"
// =====================================================================================================================

// 本驱动登记的回调（ExNotifyCallback 的调用者 IRQL 上运行，采集驱动一侧在工作项里于 PASSIVE
// 发出）：类型 1 的状态消息核对 Size 与 Version（HrxAudioMsgCheck，hrx_audio_if.h）后存进设备
// 上下文并写一行日志；本驱动自己发出的类型 2 与 3 经同一对象回到自己，忽略；不认识的类型记一次原因。
// 回调里只复制消息，不访问硬件、不等待。
static VOID AudAudioIfCallback(PVOID Context, PVOID Argument1, PVOID Argument2)
{
    PAUD_DEVICE_CONTEXT ctx = (PAUD_DEVICE_CONTEXT)Context;
    PHRX_AUDIO_MSG      msg = (PHRX_AUDIO_MSG)Argument1;
    unsigned int        why;
    ULONG               count;
    KIRQL               old;

    UNREFERENCED_PARAMETER(Argument2);
    if (ctx == NULL || msg == NULL) {
        AudLogRejectOnce(AUD_LOG_WARNING, "audif: refuse null",
                         "audif: callback refuse: message pointer is NULL; nothing stored");
        return;
    }
    why = HrxAudioMsgCheck(msg);
    if (why == 1u) {
        AudLogRejectOnce(AUD_LOG_WARNING, "audif: refuse small",
                         "audif: callback refuse: message size %u is smaller than %u (version %u, type %u);"
                         " nothing stored", msg->Size, HRX_AUDIO_MSG_BYTES, msg->Version, msg->Type);
        return;
    }
    if (why == 2u) {
        AudLogRejectOnce(AUD_LOG_WARNING, "audif: refuse version",
                         "audif: callback refuse: message version %u is not %u (size %u, type %u);"
                         " nothing stored", msg->Version, HRX_AUDIO_MSG_VERSION, msg->Size, msg->Type);
        return;
    }
    if (msg->Type != HRX_AUDIO_MSG_TYPE_STATUS) {
        if (msg->Type == HRX_AUDIO_MSG_TYPE_QUERY || msg->Type == HRX_AUDIO_MSG_TYPE_LEVEL) {
            return;                            // 本驱动自己发出的查询与电平报告回到自己
        }
        AudLogRejectOnce(AUD_LOG_WARNING, "audif: refuse type",
                         "audif: callback refuse: message type %u is not %u, %u or %u;"
                         " nothing stored", msg->Type, HRX_AUDIO_MSG_TYPE_STATUS, HRX_AUDIO_MSG_TYPE_QUERY,
                         HRX_AUDIO_MSG_TYPE_LEVEL);
        return;
    }
    KeAcquireSpinLock(&ctx->AudIfLock, &old);
    ctx->AudIfLast = *msg;
    count = ++ctx->AudIfStatusCount;
    KeReleaseSpinLock(&ctx->AudIfLock, old);
    AudLogLine(AUD_LOG_INFO, "audif: status: generation %u, valid %u, fs %u, channels %u (messages %u)",
               msg->Generation, msg->Valid, msg->SampleRate, msg->Channels, count);
    // 状态有变化：排端点工作项（格式列表跟随、格式变化通知、在收流的模式应用与短时接收自检）
    AudStreamNotifyStatus(ctx);
}

// 建/开回调对象并登记，然后发一次"请求状态"（类型 2）。PASSIVE（PrepareHardware）。
// 对象建立或登记失败时写出状态并回失败：收不到状态的本驱动没有意义，设备启动失败比无声运行好。
// 重复启动（资源重评估）时先注销旧登记再重做。
static NTSTATUS AudAudioIfStart(PAUD_DEVICE_CONTEXT Ctx)
{
    NTSTATUS          st;
    UNICODE_STRING    name;
    OBJECT_ATTRIBUTES attr;
    HRX_AUDIO_MSG     q;

    if (Ctx->AudIfReg != NULL) {
        AudAudioIfStop(Ctx);                       // 再次启动：注销旧登记，重建
    }
    RtlInitUnicodeString(&name, HRX_AUDIO_CALLBACK_NAME);
    InitializeObjectAttributes(&attr, &name,
                               OBJ_KERNEL_HANDLE | OBJ_OPENIF | OBJ_CASE_INSENSITIVE | OBJ_PERMANENT,
                               NULL, NULL);
    st = ExCreateCallback(&Ctx->AudIfObject, &attr, TRUE, TRUE);
    if (!NT_SUCCESS(st)) {
        Ctx->AudIfObject = NULL;
        AudLogLine(AUD_LOG_ERROR, "audif: callback object \\Callback\\RkHdmiRxAudio cannot be created"
                   " (status 0x%08X) -> device start fails", st);
        return st;
    }
    Ctx->AudIfReg = ExRegisterCallback(Ctx->AudIfObject, AudAudioIfCallback, Ctx);
    if (Ctx->AudIfReg == NULL) {
        ObDereferenceObject(Ctx->AudIfObject);
        Ctx->AudIfObject = NULL;
        AudLogLine(AUD_LOG_ERROR, "audif: callback \\Callback\\RkHdmiRxAudio cannot be registered"
                   " (ExRegisterCallback returned NULL) -> device start fails");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    AudLogLine(AUD_LOG_INFO, "audif: callback \\Callback\\RkHdmiRxAudio registered (create + register)");
    // "请求状态"：采集驱动已在场的把当前状态广播回来（本回调收到并存进上下文）；不在场的没有
    // 答复，状态保持未收到，等采集驱动的设备启动时它强制发的那一次到达。ExNotifyCallback 也会
    // 把这条查询递给本驱动自己的回调，类型 2 在回调里被忽略。
    RtlZeroMemory(&q, sizeof(q));
    q.Size = HRX_AUDIO_MSG_BYTES;
    q.Version = HRX_AUDIO_MSG_VERSION;
    q.Type = HRX_AUDIO_MSG_TYPE_QUERY;
    ExNotifyCallback(Ctx->AudIfObject, &q, NULL);
    AudLogLine(AUD_LOG_INFO, "audif: query sent (type %u), waiting for the capture driver's status broadcast",
               (unsigned)HRX_AUDIO_MSG_TYPE_QUERY);
    return STATUS_SUCCESS;
}

// 发一份电平报告（端点工作项，PASSIVE）：在 AudIfLock 内取对象指针并加一份引用，锁外
// ExNotifyCallback，发完释放引用——收尾的 AudAudioIfStop 在锁内摘下指针后才释放它持有的引用，
// 发送途中对象不会被删除。对方（采集驱动）的回调与本驱动自己的回调都在本线程上同步执行；自己的
// 回调见到类型 3 直接返回。对象未登记时不发（设备在启动前或收尾后，报告没有接收方）。
VOID AudAudioIfSendLevel(PAUD_DEVICE_CONTEXT Ctx, const HRX_AUDIO_LEVEL_MSG *Msg)
{
    PCALLBACK_OBJECT    obj;
    HRX_AUDIO_LEVEL_MSG copy;
    KIRQL               old;

    PAGED_CODE();
    KeAcquireSpinLock(&Ctx->AudIfLock, &old);
    obj = (Ctx->AudIfReg != NULL) ? Ctx->AudIfObject : NULL;
    if (obj != NULL) {
        ObReferenceObject(obj);
    }
    KeReleaseSpinLock(&Ctx->AudIfLock, old);
    if (obj == NULL) {
        return;
    }
    copy = *Msg;                               // 对方拿到的是本函数栈上的一份，调用方的报告不被改写
    ExNotifyCallback(obj, &copy, NULL);
    ObDereferenceObject(obj);
}

// 注销回调并释放对象引用（ReleaseHardware 与再次启动的准备）。注销之后不再收到状态；
// 最近一次收到的状态留在上下文里。可重复调用。
static VOID AudAudioIfStop(PAUD_DEVICE_CONTEXT Ctx)
{
    PVOID            reg;
    PCALLBACK_OBJECT obj;
    KIRQL            old;

    KeAcquireSpinLock(&Ctx->AudIfLock, &old);
    reg = Ctx->AudIfReg;
    Ctx->AudIfReg = NULL;
    obj = Ctx->AudIfObject;
    Ctx->AudIfObject = NULL;
    KeReleaseSpinLock(&Ctx->AudIfLock, old);
    if (reg != NULL) {
        ExUnregisterCallback(reg);
        ObDereferenceObject(obj);
        AudLogLine(AUD_LOG_INFO, "audif: callback \\Callback\\RkHdmiRxAudio unregistered (release hardware)");
    }
}
