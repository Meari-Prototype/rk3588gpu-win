// aud_i2s.c：I2S7 从模式接收与 DMAC2 的循环传输。
// 文档：HRX-CAP-AUD-I2S（docs/hdmi-rx/capture/audio/design.md 的"输入音频驱动"一节）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 寄存器偏移、位与门限的事实见 [HRX-CAP-AUD] 的"I2S7 与 DMAC2"表；序列照厂商
// rockchip_i2s_tdm.c（set_fmt、hw_params、trigger、xfer_stop 与 clear）：
//   - 从模式 = I2S_CKR bit27（MSS）置 1。接收的数据路径由外来的位时钟驱动（TRM 第 22 章：
//     Slave mode, sclk input；厂商的 MDIV 分频只在主模式用），本端的 MCLK 不参与接收，
//     只要求门开着（清 FIFO 的自清位要有内部时钟才能清掉，见 AudI2sClearRxFifo）。
//   - I2S_RXCR 写标准 I2S、2 声道、有效位 16；I2S_DMACR 写接收 DMA 请求 RDE 与门限
//     RDL = 8 字（字段 7，等于 pl330dma 一次突发 32 字节；厂商不写 RDL，运行值为缺省
//     水线 16 字，取 8 字对从模式更保守，出处见 [HRX-CAP-AUD] 的"I2S7 与 DMAC2"表）。
//   - trigger 次序：先 DMA 请求（RDE 与门限）再开始接收（I2S_XFER bit1），开始后等厂商设备树
//     rockchip,i2s-rx-wait-time-ms 的 50 ms 参考值。
// CRU 只整字直写 CLKGATE_CON(60)（0x8F0）与 SOFTRST_CON(60)（0xAF0）的 bit0、bit3（高 16 位
// 写使能，不读改写）；PMU1 与 CLKGATE_CON(59) 只读，用于访问前提的判定（PD_VO1 已上电、
// HCLK_VO1 已打开；判定照采集驱动 hdmirx/hrx_calc.h 的 HrxCheckPdVo1 与 HrxCheckParents 中
// 对应两项另写，不共用源文件）。停止接收前另读 CLKGATE_CON(60) 与 SOFTRST_CON(60)，判定 I2S7
// 自己的 HCLK 门与 HCLK 域复位（AudI2sStopAccessCheck）。判定不通过时写出寄存器、位与读数，
// 不访问 I2S7。
// DMA 经社区 pl330dma 的接口（接口声明在 aud.h，GUID 同值常量在下方；打开目标与取接口的
// 写法照 csaudiork3x 的 connectDMA）：\DosDevices\<rockchip,dma> 开 WDF 目标、
// WdfIoTargetQueryForInterface 取 GUID_PL330DMA_INTERFACE_STANDARD 后关闭目标（接口按值
// 拷走继续可用）。GetChannel(请求号)（补丁版 pl330dma：请求号不小于通道数时取第一个空闲
// 通道）、循环缓冲用 MmAllocateContiguousNodeMemory（4 GB 以下、PAGE_READWRITE|PAGE_NOCACHE，
// PL330 的传输程序用 32 位地址）、SubmitAudioDMA(fromDevice=TRUE, src = 窗口 + 0x28,
// dst = 缓冲物理地址, len, periodLen) 一次提交永远循环（每包一个事件）、
// RegisterNotificationCallback 收周期通知（在 pl330dma 的 DPC 上调用，DISPATCH_LEVEL，
// 只计数并转发录音端点安装的回调）。提供给录音端点的接口：AudI2sStartOwned
// （用录音流自有的 DMA 循环缓冲开始接收：流从它把数据复制进另行分配的包缓冲，停止时不释放）、AudI2sStop、
// AudI2sWritePosition（GetThreadRegisters 的 da 换算成环内偏移，越出环时不报位置）与 AudI2sSetNotify
// （周期回调的安装点）。
// 本文件的所有启动/停止函数都不可重入：录音流一侧按 ACX 的调用次序串行到达。

#include "aud.h"

// pl330dma 的接口 GUID（值取自 audio\Rockchip-Windows-Drivers\drivers\include\pl330dma.h 的
// GUID_PL330DMA_INTERFACE_STANDARD；本工程不含那个头，这里给同值常量）
static const GUID AudDmaInterfaceGuid =
    { 0xdb4b9e2c, 0x7fc6, 0x11ee, { 0x95, 0x37, 0x00, 0x15, 0x5d, 0x45, 0x35, 0x74 } };

// MmGetPhysicalAddress 在 ntddk.h 里声明（本驱动只包含 wdm.h，这里补一个同样的声明，写法照
// aud_log.c 对 ZwFlushBuffersFile 的处理）
NTKERNELAPI PHYSICAL_ADDRESS MmGetPhysicalAddress(_In_ PVOID VirtualAddress);

// =====================================================================================================================
// 寄存器访问与映射
// =====================================================================================================================

// 读 I2S7 窗口的一个寄存器（已映射后调用）
static ULONG AudI2sRead32(PAUD_DEVICE_CONTEXT Ctx, ULONG Offset)
{
    return *(volatile ULONG *)((PUCHAR)Ctx->I2sVirtual + Offset);
}

// 写 I2S7 窗口的一个寄存器
static VOID AudI2sWrite32(PAUD_DEVICE_CONTEXT Ctx, ULONG Offset, ULONG Value)
{
    *(volatile ULONG *)((PUCHAR)Ctx->I2sVirtual + Offset) = Value;
}

// 读 PMU1 的一个寄存器（只读判定用）
static ULONG AudPmu1Read32(PAUD_DEVICE_CONTEXT Ctx, ULONG Offset)
{
    return *(volatile ULONG *)((PUCHAR)Ctx->Pmu1Virtual + Offset);
}

// 读 CRU 的一个寄存器（判定用；写只走下面的整字直写）
static ULONG AudCruRead32(PAUD_DEVICE_CONTEXT Ctx, ULONG Offset)
{
    return *(volatile ULONG *)((PUCHAR)Ctx->CruVirtual + Offset);
}

// 写 CRU 的一个寄存器（带写使能的整字直写，不读改写）
static VOID AudCruWrite32(PAUD_DEVICE_CONTEXT Ctx, ULONG Offset, ULONG Value)
{
    *(volatile ULONG *)((PUCHAR)Ctx->CruVirtual + Offset) = Value;
}

// 读注册表 Parameters\RxSelfTest（REG_DWORD，缺省 0）。PASSIVE。
static BOOLEAN AudSelfTestFromRegistry(VOID)
{
    WDFKEY      key = NULL;
    UNICODE_STRING name;
    ULONG       value = 0;
    NTSTATUS    st;

    st = WdfDriverOpenParametersRegistryKey(WdfGetDriver(), KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, &key);
    if (NT_SUCCESS(st)) {
        RtlInitUnicodeString(&name, L"RxSelfTest");
        // 值不存在或类型不符时按缺省 0 处理（这是可选开关，不使设备启动失败）
        (VOID)WdfRegistryQueryULong(key, &name, &value);
        WdfRegistryClose(key);
    }
    return value != 0;
}

// =====================================================================================================================
// 访问前提（PD_VO1 已上电、HCLK_VO1 已打开）：不满足时不访问 I2S7
// =====================================================================================================================

// 逐项判定，第一处不满足就写出寄存器、位与读数（同一原因只写第一次）并回 FALSE。
// 判定次序照采集驱动 HrxCheckAccessReady 的对应两项：先 PD_VO1（请求位与完成位），后 HCLK_VO1
// （根门与本门）。
static BOOLEAN AudAccessCheck(PAUD_DEVICE_CONTEXT Ctx)
{
    ULONG v;

    v = AudPmu1Read32(Ctx, AUD_PMU1_PD_VO1_REQ_OFF);
    if ((v >> AUD_PMU1_PD_VO1_REQ_BIT) & 1u) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: access pd vo1 request",
                         "i2s: access check failed: PMU1 0x150 bit%u = 1 (value 0x%08X, PD_VO1 is powered down);"
                         " I2S7 is not accessed", AUD_PMU1_PD_VO1_REQ_BIT, v);
        return FALSE;
    }
    v = AudPmu1Read32(Ctx, AUD_PMU1_PD_VO1_DONE_OFF);
    if (((v >> AUD_PMU1_PD_VO1_DONE_BIT) & 1u) == 0u) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: access pd vo1 done",
                         "i2s: access check failed: PMU1 0x290 bit%u = 0 (value 0x%08X, PD_VO1 not powered);"
                         " I2S7 is not accessed", AUD_PMU1_PD_VO1_DONE_BIT, v);
        return FALSE;
    }
    v = AudCruRead32(Ctx, AUD_CRU_CLKGATE_59_OFF);
    if ((v >> AUD_GATE_HCLK_VO1_ROOT_BIT) & 1u) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: access hclk vo1 root",
                         "i2s: access check failed: CLKGATE_CON(59) bit%u = 1 (value 0x%08X, HCLK_VO1 root gated);"
                         " I2S7 is not accessed", AUD_GATE_HCLK_VO1_ROOT_BIT, v);
        return FALSE;
    }
    if ((v >> AUD_GATE_HCLK_VO1_BIT) & 1u) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: access hclk vo1",
                         "i2s: access check failed: CLKGATE_CON(59) bit%u = 1 (value 0x%08X, HCLK_VO1 gated);"
                         " I2S7 is not accessed", AUD_GATE_HCLK_VO1_BIT, v);
        return FALSE;
    }
    return TRUE;
}

// 停止接收前的判定：三处映射都在，AudAccessCheck 的四项（PD_VO1 与 HCLK_VO1）通过，再加 I2S7
// 自己的 HCLK 门（CLKGATE_CON(60) bit0 = 0）与 HCLK 域复位（SOFTRST_CON(60) bit0 = 0）。I2S7 的
// 寄存器经 hclk_i2s7_8ch 访问，它的父时钟是 hclk_vo1（ext-src/linux-mainline-video/drivers/clk/
// rockchip/clk-rk3588.c 的 HCLK_I2S7_8CH 与 HCLK_VO1）；门关着或复位未撤销时读写它的寄存器，
// 总线会停住。做法照只读寄存器驱动对 I2S 窗口的核对（regpeek/regpeek_calc.h：VO1 的公共项加
// 本控制器自己的 HCLK 门与 HCLK 复位）。第一处不满足就写出寄存器、位与读数（同一原因只写
// 第一次）并回 FALSE。
static BOOLEAN AudI2sStopAccessCheck(PAUD_DEVICE_CONTEXT Ctx)
{
    ULONG v;

    if (Ctx->Pmu1Virtual == NULL || Ctx->CruVirtual == NULL || Ctx->I2sVirtual == NULL) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: stop unmapped",
                         "i2s: stop: a mapping is missing (PMU1 %p, CRU %p, I2S7 window %p);"
                         " I2S7 is not accessed", Ctx->Pmu1Virtual, Ctx->CruVirtual, Ctx->I2sVirtual);
        return FALSE;
    }
    if (!AudAccessCheck(Ctx)) {
        return FALSE;
    }
    v = AudCruRead32(Ctx, AUD_CRU_CLKGATE_60_OFF);
    if ((v >> AUD_GATE_HCLK_I2S7_BIT) & 1u) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: access hclk i2s7",
                         "i2s: access check failed: CLKGATE_CON(60) bit%u = 1 (value 0x%08X, HCLK_I2S7_8CH gated);"
                         " I2S7 is not accessed", AUD_GATE_HCLK_I2S7_BIT, v);
        return FALSE;
    }
    v = AudCruRead32(Ctx, AUD_CRU_SOFTRST_60_OFF);
    if ((v >> AUD_RST_H_I2S7_BIT) & 1u) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: access reset i2s7",
                         "i2s: access check failed: SOFTRST_CON(60) bit%u = 1 (value 0x%08X, SRST_H_I2S7_8CH asserted);"
                         " I2S7 is not accessed", AUD_RST_H_I2S7_BIT, v);
        return FALSE;
    }
    return TRUE;
}

// =====================================================================================================================
// 准备与收尾（映射、DMA 接口）
// =====================================================================================================================

// 打开 \DosDevices\<rockchip,dma> 取 pl330dma 的接口（写法照 csaudiork3x 的 connectDMA）：
// WDF 目标按名字打开、WdfIoTargetQueryForInterface 取接口后关闭目标（接口按值拷进设备上下文，
// 函数指针与 Context 继续可用）。失败时写出名字与状态。
static NTSTATUS AudDmaConnect(PAUD_DEVICE_CONTEXT Ctx)
{
    WDF_OBJECT_ATTRIBUTES  attr;
    WDFIOTARGET            ioTarget = NULL;
    DECLARE_UNICODE_STRING_SIZE(dosName, 25);
    WDF_IO_TARGET_OPEN_PARAMS open;
    PL330DMA_INTERFACE_STANDARD itf;
    NTSTATUS               st;

    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ParentObject = Ctx->Device;
    st = WdfIoTargetCreate(Ctx->Device, &attr, &ioTarget);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "i2s: prepare: WdfIoTargetCreate for \\DosDevices\\%hs failed (status 0x%08X)"
                   " -> device start fails", Ctx->DmaName, st);
        return st;
    }
    st = RtlUnicodeStringPrintf(&dosName, L"\\DosDevices\\%hs", Ctx->DmaName);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "i2s: prepare: DMA symbolic link name for %hs cannot be built (status 0x%08X)"
                   " -> device start fails", Ctx->DmaName, st);
        WdfObjectDelete(ioTarget);
        return st;
    }
    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&open, &dosName, GENERIC_READ | GENERIC_WRITE);
    open.ShareAccess = FILE_SHARE_READ | FILE_SHARE_WRITE;
    open.CreateDisposition = FILE_OPEN;
    open.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    st = WdfIoTargetOpen(ioTarget, &open);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "i2s: prepare: \\DosDevices\\%hs cannot be opened (status 0x%08X,"
                   " the pl330dma driver may not be running) -> device start fails", Ctx->DmaName, st);
        WdfObjectDelete(ioTarget);
        return st;
    }
    RtlZeroMemory(&itf, sizeof(itf));
    st = WdfIoTargetQueryForInterface(ioTarget, &AudDmaInterfaceGuid, (PINTERFACE)&itf,
                                      (USHORT)sizeof(itf), 1, NULL);
    // 目标用完即关（csaudiork3x 同一做法）；接口已经按值拷出，关闭不影响函数指针。
    WdfIoTargetClose(ioTarget);
    WdfObjectDelete(ioTarget);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "i2s: prepare: the pl330dma interface on \\DosDevices\\%hs cannot be"
                   " queried (status 0x%08X, GUID %08X-%04X-%04X) -> device start fails",
                   Ctx->DmaName, st, AudDmaInterfaceGuid.Data1, AudDmaInterfaceGuid.Data2, AudDmaInterfaceGuid.Data3);
        return st;
    }
    Ctx->DmaInterface = itf;
    Ctx->DmaInterfaceValid = TRUE;
    AudLogLine(AUD_LOG_INFO, "i2s: prepare: pl330dma interface ready on \\DosDevices\\%hs (request %u)",
               Ctx->DmaName, Ctx->RxRequest);
    return STATUS_SUCCESS;
}

// PrepareHardware 末尾：读调试开关、自映射 PMU1（只读）/CRU（读写）/I2S7 窗口、取 DMA 接口。
// PASSIVE。任一步失败设备启动失败（已写的行先落盘交由调用方路径统一处理）。
NTSTATUS AudI2sHardwarePrepare(PAUD_DEVICE_CONTEXT Ctx)
{
    PHYSICAL_ADDRESS phys;
    NTSTATUS         st;

    PAGED_CODE();
    KeInitializeSpinLock(&Ctx->I2sLock);
    Ctx->RxSelfTest = AudSelfTestFromRegistry();

    // PMU1 只读（判定用），CRU 读写（两个门控与复位位），I2S7 窗口读写；寄存器一律不可缓存
    phys.QuadPart = (LONGLONG)AUD_PMU1_PHYS;
    Ctx->Pmu1Virtual = MmMapIoSpaceEx(phys, AUD_PMU1_MAP_LEN, PAGE_READONLY | PAGE_NOCACHE);
    phys.QuadPart = (LONGLONG)AUD_CRU_PHYS;
    Ctx->CruVirtual = MmMapIoSpaceEx(phys, AUD_CRU_MAP_LEN, PAGE_READWRITE | PAGE_NOCACHE);
    phys.QuadPart = (LONGLONG)Ctx->I2sBase;
    Ctx->I2sVirtual = MmMapIoSpaceEx(phys, Ctx->I2sLength, PAGE_READWRITE | PAGE_NOCACHE);
    if (Ctx->Pmu1Virtual == NULL || Ctx->CruVirtual == NULL || Ctx->I2sVirtual == NULL) {
        AudLogLine(AUD_LOG_ERROR, "i2s: prepare: mapping failed (PMU1 0x%I64X %p, CRU 0x%I64X %p,"
                   " I2S7 window 0x%I64X+0x%X %p) -> device start fails",
                   AUD_PMU1_PHYS, Ctx->Pmu1Virtual, AUD_CRU_PHYS, Ctx->CruVirtual,
                   Ctx->I2sBase, Ctx->I2sLength, Ctx->I2sVirtual);
        AudI2sHardwareRelease(Ctx);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    AudLogLine(AUD_LOG_INFO, "i2s: prepare: PMU1 0x%I64X and CRU 0x%I64X mapped (PMU1 read-only),"
               " I2S7 window 0x%I64X+0x%X mapped%s",
               AUD_PMU1_PHYS, AUD_CRU_PHYS, Ctx->I2sBase, Ctx->I2sLength,
               Ctx->RxSelfTest ? ", RxSelfTest = 1" : "");

    st = AudDmaConnect(Ctx);
    if (!NT_SUCCESS(st)) {
        AudI2sHardwareRelease(Ctx);
        return st;
    }
    return STATUS_SUCCESS;
}

// ReleaseHardware：停止接收与 DMA（正在运行时）、解除三处映射、接口标记失效。PASSIVE、可重复调用
// （PrepareHardware 失败后框架仍调 ReleaseHardware，容忍半初始化：NULL 的映射直接跳过；
// I2sLock 在设备上下文里由框架清零，清零的自旋锁即未持有状态，AudI2sStop 在 I2sRunning 为
// FALSE 时只读这一个标志就返回）。
VOID AudI2sHardwareRelease(PAUD_DEVICE_CONTEXT Ctx)
{
    ULONG unmapped = 0;

    // 正在运行的接收先停（AudI2sStop 内部可重复调用；有映射才动硬件）
    if (Ctx->I2sVirtual != NULL && Ctx->CruVirtual != NULL) {
        (VOID)AudI2sStop(Ctx);
    }
    if (Ctx->Pmu1Virtual != NULL) {
        MmUnmapIoSpace(Ctx->Pmu1Virtual, AUD_PMU1_MAP_LEN);
        Ctx->Pmu1Virtual = NULL;
        unmapped++;
    }
    if (Ctx->CruVirtual != NULL) {
        MmUnmapIoSpace(Ctx->CruVirtual, AUD_CRU_MAP_LEN);
        Ctx->CruVirtual = NULL;
        unmapped++;
    }
    if (Ctx->I2sVirtual != NULL) {
        MmUnmapIoSpace(Ctx->I2sVirtual, Ctx->I2sLength);
        Ctx->I2sVirtual = NULL;
        unmapped++;
    }
    Ctx->DmaInterfaceValid = FALSE;
    if (unmapped != 0u) {
        AudLogLine(AUD_LOG_INFO, "i2s: release: %u mapping(s) of PMU1, CRU and the I2S7 window removed", unmapped);
    }
}

// =====================================================================================================================
// I2S7 的从模式接收
// =====================================================================================================================

// 清接收 FIFO（I2S_CLR bit1，自清位：清完硬件回 0）。从模式下没有位时钟时自清位清不掉，
// 照厂商 rockchip_i2s_tdm_clear 的方案 B：临时把 MSS 切主模式（I2S_CKR bit27 = 0）再清一次，
// 完成后切回从模式——只动 I2S 自己的寄存器，不涉及 CRU 的选源与分频。清不掉时写出寄存器与
// 读数并回 FALSE（调用方放弃本次启动）。
static BOOLEAN AudI2sClearRxFifo(PAUD_DEVICE_CONTEXT Ctx)
{
    ULONG  v;
    int    round;
    int    i;

    for (round = 0; round < 2; round++) {
        // 第 0 次循环按当前（从）模式清；第 1 次在主模式下清（进入前切 MSS）
        if (round == 1) {
            v = AudI2sRead32(Ctx, AUD_I2S_CKR_OFF);
            AudI2sWrite32(Ctx, AUD_I2S_CKR_OFF, v & ~(1u << AUD_I2S_CKR_MSS_BIT));
        }
        AudI2sWrite32(Ctx, AUD_I2S_CLR_OFF, 1u << AUD_I2S_CLR_RXC_BIT);
        // 厂商等待自清位回 0：10 µs 间隔，至多 100 次（约 1 ms）
        for (i = 0; i < 100; i++) {
            KeStallExecutionProcessor(10);
            if ((AudI2sRead32(Ctx, AUD_I2S_CLR_OFF) & (1u << AUD_I2S_CLR_RXC_BIT)) == 0u) {
                break;
            }
        }
        if (round == 1) {
            v = AudI2sRead32(Ctx, AUD_I2S_CKR_OFF);
            AudI2sWrite32(Ctx, AUD_I2S_CKR_OFF, v | (1u << AUD_I2S_CKR_MSS_BIT));
        }
        if (i < 100) {
            return TRUE;
        }
    }
    AudLogLine(AUD_LOG_ERROR, "i2s: start: receive FIFO clear failed (I2S_CLR bit%u stayed set,"
               " also in the master-mode workaround) -> start fails", AUD_I2S_CLR_RXC_BIT);
    return FALSE;
}

// 停并释放 DMA 通道（StopDMA 后 FreeChannel，csaudiork3x 的 rk3x_stop 同一次序）。pl330dma 的
// FreeChannel 在通道的请求仍标记为运行时回 FALSE 且不释放（threads.c 的 FreeHandle 看 ReqRunning；
// dmacontroller.c 的 _stop 在线程已是 STOPPED 等状态时直接返回、不清这个标记），此时写出调用位置
// 与通道（同一原因只写第一次），通道留在 pl330dma 一侧。
static VOID AudDmaReleaseChannel(PAUD_DEVICE_CONTEXT Ctx, HANDLE Channel, PCSTR Where)
{
    Ctx->DmaInterface.StopDMA(Ctx->DmaInterface.InterfaceHeader.Context, Channel);
    if (!Ctx->DmaInterface.FreeChannel(Ctx->DmaInterface.InterfaceHeader.Context, Channel)) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: dma channel not freed",
                         "i2s: %s: pl330dma FreeChannel(%p) returned FALSE (the request of the channel is still"
                         " marked running); the channel stays allocated", Where, (PVOID)Channel);
    }
}

// pl330dma 的周期通知（DPC，DISPATCH_LEVEL）：只计数并转发录音端点安装的回调，
// 不访问硬件、不等待。
static VOID AudDmaNotification(PVOID Context)
{
    PAUD_DEVICE_CONTEXT  ctx = (PAUD_DEVICE_CONTEXT)Context;
    AUD_DMA_NOTIFY_USER  user;
    PVOID                userCtx;
    KIRQL                old;

    if (ctx == NULL) {
        return;
    }
    InterlockedIncrement(&ctx->DmaNotifyCount);
    KeAcquireSpinLock(&ctx->I2sLock, &old);
    user = ctx->DmaNotify;
    userCtx = ctx->DmaNotifyContext;
    KeReleaseSpinLock(&ctx->I2sLock, old);
    if (user != NULL) {
        user(userCtx);
    }
}

// 共用的启动路径（定义在本文件下方 AudI2sStartOwned 之后）：Owned = 1 时循环缓冲归调用方
// （录音流的 DMA 环，流在生命期内复用它，停止不释放），自分配的缓冲传 FALSE（停止时释放）。
static NTSTATUS AudI2sStartCommon(PAUD_DEVICE_CONTEXT Ctx, PVOID Buffer, ULONG BufferPhysLow,
                                  ULONG BufferBytes, ULONG PeriodBytes, BOOLEAN Owned);

// 开始接收（自分配缓冲，RxSelfTest 的调试自测用；录音流走 AudI2sStartOwned）。PASSIVE。
// 次序与 AudI2sStartCommon 相同：访问判定 → 日志落盘 → CRU 开门控与撤复位 → 停接收
// （安全）→ 从模式与格式 → 清接收 FIFO → 分配循环缓冲 → 取通道 → 登记通知 → 提交循环
// DMA → DMA 请求与门限 → 开始接收 → 等 50 ms。中途失败回滚已分配的 DMA 资源与缓冲
// （I2S7 的配置寄存器随下一次启动重写）。
NTSTATUS AudI2sStart(PAUD_DEVICE_CONTEXT Ctx, ULONG BufferBytes, ULONG PeriodBytes)
{
    PVOID            buffer = NULL;
    PHYSICAL_ADDRESS bufferPhys;
    PHYSICAL_ADDRESS highest;
    PHYSICAL_ADDRESS zero = { 0 };
    NTSTATUS         st;

    PAGED_CODE();
    // 循环缓冲：4 GB 以下（PL330 的传输程序用 32 位地址）、不可缓存（自测要读缓冲内容）
    highest.QuadPart = 0xFFFFFFFFULL;
    buffer = MmAllocateContiguousNodeMemory(BufferBytes, zero, highest, zero,
                                            PAGE_READWRITE | PAGE_NOCACHE, MM_ANY_NODE_OK);
    if (buffer == NULL) {
        AudLogLine(AUD_LOG_ERROR, "i2s: start: contiguous buffer of %u bytes cannot be allocated"
                   " (below 4 GB, non-cached) -> start fails", BufferBytes);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(buffer, BufferBytes);
    bufferPhys = MmGetPhysicalAddress(buffer);
    st = AudI2sStartCommon(Ctx, buffer, bufferPhys.LowPart, BufferBytes, PeriodBytes, FALSE);
    if (!NT_SUCCESS(st)) {
        MmFreeContiguousMemory(buffer);        // 自分配的缓冲在这里回收；自有缓冲归调用方
    }
    return st;
}

// 共用的启动路径：循环缓冲由调用方给（AudI2sStart 自分配，AudI2sStartOwned 用录音流自有
// 的缓冲）。DmaBufferOwned = 1 时停止不释放缓冲（流在生命期内复用它，由流销毁时释放）；
// 两个入口进入时 I2sRunning 都为 FALSE（单飞锁已核对）。
static NTSTATUS AudI2sStartCommon(PAUD_DEVICE_CONTEXT Ctx, PVOID Buffer, ULONG BufferPhysLow,
                                  ULONG BufferBytes, ULONG PeriodBytes, BOOLEAN Owned)
{
    KIRQL            old;
    HANDLE           channel = NULL;
    ULONG            v;
    NTSTATUS         st;
    LARGE_INTEGER    wait;

    PAGED_CODE();
    if (PeriodBytes == 0u || BufferBytes % PeriodBytes != 0u || (PeriodBytes & 0x1Fu) != 0u) {
        AudLogLine(AUD_LOG_ERROR, "i2s: start: buffer %u / period %u bytes is not qualified"
                   " (period must divide the buffer and be 32-byte aligned) -> start fails",
                   BufferBytes, PeriodBytes);
        return STATUS_INVALID_PARAMETER;
    }
    KeAcquireSpinLock(&Ctx->I2sLock, &old);
    v = Ctx->I2sRunning ? 1u : 0u;
    KeReleaseSpinLock(&Ctx->I2sLock, old);
    if (v != 0u) {
        AudLogLine(AUD_LOG_WARNING, "i2s: start: receive is already running, the new request is ignored"
                   " (buffer %u bytes, period %u bytes)", BufferBytes, PeriodBytes);
        return STATUS_DEVICE_BUSY;
    }

    // 三处映射都在才访问：释放硬件解除映射之后（持模式应用的互斥体，见 aud_stream.c 的
    // AudStreamReleaseI2s），进入模式应用的一方在这里停下，不经 NULL 的映射读写寄存器
    if (Ctx->Pmu1Virtual == NULL || Ctx->CruVirtual == NULL || Ctx->I2sVirtual == NULL) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: start unmapped",
                         "i2s: start: PMU1 %p, CRU %p or the I2S7 window %p is not mapped (hardware"
                         " released) -> STATUS_DEVICE_NOT_READY, no register is accessed",
                         Ctx->Pmu1Virtual, Ctx->CruVirtual, Ctx->I2sVirtual);
        return STATUS_DEVICE_NOT_READY;
    }
    // 访问前提：PD_VO1 已上电、HCLK_VO1 已打开（不通过时判定函数已写出寄存器、位与读数）
    if (!AudAccessCheck(Ctx)) {
        return STATUS_INVALID_DEVICE_STATE;
    }
    // 写前日志落盘：之后的访问出错时整机可能停止响应，文件最后一行就是出错前的步骤。落盘要求
    // PASSIVE（非 PASSIVE 时直接返回、不写文件）：录音流持 EpApplyMutex 调用，它是 KMUTEX，
    // 持有期间 IRQL 仍为 PASSIVE；调用方不得持 FAST_MUTEX 或自旋锁调用本函数
    AudLogPersist();

    // CRU：开 HCLK_I2S7_8CH 与 MCLK_I2S7_8CH_RX 的门、撤销两个复位（整字直写，不读改写）
    AudCruWrite32(Ctx, AUD_CRU_CLKGATE_60_OFF, AUD_CRU_I2S_WRITE);
    AudCruWrite32(Ctx, AUD_CRU_SOFTRST_60_OFF, AUD_CRU_I2S_WRITE);
    KeStallExecutionProcessor(10);      // 厂商撤销复位后 udelay(10)
    AudLogLine(AUD_LOG_INFO, "i2s: cru: CLKGATE_CON(60) and SOFTRST_CON(60) wrote 0x%08X"
               " (gate bits %u and %u open, reset bits %u and %u released)",
               AUD_CRU_I2S_WRITE, AUD_GATE_HCLK_I2S7_BIT, AUD_GATE_MCLK_I2S7_RX_BIT,
               AUD_RST_H_I2S7_BIT, AUD_RST_M_I2S7_RX_BIT);

    // 停接收（安全停止，保证 MSS 与 RXCR 可写；I2S_CKR 的说明：XFER 的位为 0 时才可写）
    v = AudI2sRead32(Ctx, AUD_I2S_XFER_OFF);
    AudI2sWrite32(Ctx, AUD_I2S_XFER_OFF, v & ~(1u << AUD_I2S_XFER_RXS_BIT));
    KeStallExecutionProcessor(150);     // 厂商停止接收后 udelay(150)

    // 从模式（MSS = 1）；标准 I2S、2 声道、有效位 16（RXCR）
    v = AudI2sRead32(Ctx, AUD_I2S_CKR_OFF);
    AudI2sWrite32(Ctx, AUD_I2S_CKR_OFF, v | (1u << AUD_I2S_CKR_MSS_BIT));
    v = AudI2sRead32(Ctx, AUD_I2S_RXCR_OFF);
    AudI2sWrite32(Ctx, AUD_I2S_RXCR_OFF, (v & ~AUD_I2S_RXCR_CFG_MASK) | AUD_I2S_RXCR_CFG_VAL);

    // 清接收 FIFO（从模式清不掉时按厂商方案 B 临时切主模式）
    if (!AudI2sClearRxFifo(Ctx)) {
        return STATUS_DEVICE_HARDWARE_ERROR;
    }

    // 取通道（补丁版 pl330dma：请求号不小于通道数时取第一个空闲通道）、登记周期通知、提交循环 DMA
    channel = Ctx->DmaInterface.GetChannel(Ctx->DmaInterface.InterfaceHeader.Context, (int)Ctx->RxRequest);
    if (channel == NULL) {
        AudLogLine(AUD_LOG_ERROR, "i2s: start: GetChannel(request %u) returned NULL"
                   " (pl330dma has no free channel) -> start fails", Ctx->RxRequest);
        return STATUS_DEVICE_BUSY;
    }
    st = Ctx->DmaInterface.RegisterNotificationCallback(Ctx->DmaInterface.InterfaceHeader.Context,
                                                        channel, WdfDeviceWdmGetDeviceObject(Ctx->Device),
                                                        AudDmaNotification, Ctx);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "i2s: start: RegisterNotificationCallback failed (status 0x%08X)"
                   " -> start fails", st);
        AudDmaReleaseChannel(Ctx, channel, "start rollback");
        return st;
    }
    st = Ctx->DmaInterface.SubmitAudioDMA(Ctx->DmaInterface.InterfaceHeader.Context, channel, TRUE,
                                          (ULONG)(Ctx->I2sBase + AUD_I2S_RXDR_OFF), BufferPhysLow,
                                          BufferBytes, PeriodBytes);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "i2s: start: SubmitAudioDMA failed (status 0x%08X, src 0x%X, dst 0x%X,"
                   " len %u, period %u) -> start fails", st, (ULONG)(Ctx->I2sBase + AUD_I2S_RXDR_OFF),
                   BufferPhysLow, BufferBytes, PeriodBytes);
        Ctx->DmaInterface.UnregisterNotificationCallback(Ctx->DmaInterface.InterfaceHeader.Context,
                                                         channel, AudDmaNotification, Ctx);
        AudDmaReleaseChannel(Ctx, channel, "start rollback");
        return st;
    }

    // DMA 请求与门限（I2S_DMACR：RDL = 8 字、RDE = 1），再开始接收（厂商 trigger 的次序）
    v = AudI2sRead32(Ctx, AUD_I2S_DMACR_OFF);
    AudI2sWrite32(Ctx, AUD_I2S_DMACR_OFF,
                  (v & ~AUD_I2S_DMACR_RDL_MASK) | AUD_I2S_DMACR_RDL_VAL | (1u << AUD_I2S_DMACR_RDE_BIT));
    v = AudI2sRead32(Ctx, AUD_I2S_XFER_OFF);
    AudI2sWrite32(Ctx, AUD_I2S_XFER_OFF, v | (1u << AUD_I2S_XFER_RXS_BIT));

    // 接收已开始；DMA 在 I2S7 发出请求后进数据。等 50 ms 让首批数据就位（厂商设备树的
    // rockchip,i2s-rx-wait-time-ms）
    wait.QuadPart = -(LONGLONG)AUD_I2S_RX_WAIT_MS * 10 * 1000;
    KeDelayExecutionThread(KernelMode, FALSE, &wait);

    KeAcquireSpinLock(&Ctx->I2sLock, &old);
    Ctx->DmaChannel = channel;
    Ctx->DmaBuffer = Buffer;
    Ctx->DmaBufferPhysLow = BufferPhysLow;
    Ctx->DmaBufferBytes = BufferBytes;
    Ctx->DmaPeriodBytes = PeriodBytes;
    Ctx->DmaNotifyCount = 0;
    Ctx->DmaBufferOwned = Owned;
    Ctx->I2sRunning = TRUE;
    KeReleaseSpinLock(&Ctx->I2sLock, old);
    AudLogLine(AUD_LOG_INFO, "i2s: start: buffer %u bytes, period %u bytes, request %u,"
               " receive on (I2S_XFER bit%u = 1)", BufferBytes, PeriodBytes, Ctx->RxRequest,
               AUD_I2S_XFER_RXS_BIT);
    return STATUS_SUCCESS;
}

// 录音流的开始接收：循环缓冲是录音流自有的 DMA 环（流在每个 DMA 周期通知里从它复制进另行
// 分配的包缓冲，引擎只读包缓冲；停止时只停接收，不释放缓冲，由流销毁时释放）。PASSIVE。
NTSTATUS AudI2sStartOwned(PAUD_DEVICE_CONTEXT Ctx, PVOID Buffer, ULONG BufferPhysLow,
                          ULONG BufferBytes, ULONG PeriodBytes)
{
    PAGED_CODE();
    return AudI2sStartCommon(Ctx, Buffer, BufferPhysLow, BufferBytes, PeriodBytes, TRUE);
}

// 停止接收：停接收、关 DMA 请求、注销通知、停并释放通道、清接收 FIFO、释放自分配的缓冲
// （自有缓冲归录音流，不在这里释放）。门控与复位保持已开（寄存器写是幂等的，重开时原样
// 重写）。读写 I2S7 之前按 AudI2sStopAccessCheck 判定；不通过时跳过 I2S7 的寄存器（关 DMA
// 请求、停接收、清 FIFO），通知、通道、缓冲与软件状态照样收回：通道停了之后 I2S7 的 DMA 请求
// 没有接收方，下一次开始接收重写这些寄存器并清 FIFO。PASSIVE、可重复调用。
NTSTATUS AudI2sStop(PAUD_DEVICE_CONTEXT Ctx)
{
    KIRQL   old;
    PVOID   buffer;
    HANDLE  channel;
    BOOLEAN owned;
    BOOLEAN access;
    ULONG   v;

    PAGED_CODE();
    KeAcquireSpinLock(&Ctx->I2sLock, &old);
    v = Ctx->I2sRunning ? 1u : 0u;
    KeReleaseSpinLock(&Ctx->I2sLock, old);
    if (v == 0u) {
        return STATUS_SUCCESS;
    }
    // 写前日志落盘（PASSIVE 要求同 AudI2sStartCommon：调用方不得持 FAST_MUTEX 或自旋锁）
    AudLogPersist();
    channel = Ctx->DmaChannel;
    buffer = Ctx->DmaBuffer;
    owned = Ctx->DmaBufferOwned;
    access = AudI2sStopAccessCheck(Ctx);

    if (access) {
        // 关 DMA 请求、停接收（厂商 stop 的次序：RDE 先于 RXS）、等 LRCK 建立时间
        v = AudI2sRead32(Ctx, AUD_I2S_DMACR_OFF);
        AudI2sWrite32(Ctx, AUD_I2S_DMACR_OFF, v & ~(1u << AUD_I2S_DMACR_RDE_BIT));
        v = AudI2sRead32(Ctx, AUD_I2S_XFER_OFF);
        AudI2sWrite32(Ctx, AUD_I2S_XFER_OFF, v & ~(1u << AUD_I2S_XFER_RXS_BIT));
        KeStallExecutionProcessor(150);
    }

    // 先注销通知再停通道与释放（注销后 pl330dma 的 DPC 不再调本驱动的回调）
    Ctx->DmaInterface.UnregisterNotificationCallback(Ctx->DmaInterface.InterfaceHeader.Context,
                                                     channel, AudDmaNotification, Ctx);
    AudDmaReleaseChannel(Ctx, channel, "stop");
    if (access) {
        (VOID)AudI2sClearRxFifo(Ctx);
    }

    KeAcquireSpinLock(&Ctx->I2sLock, &old);
    Ctx->DmaChannel = NULL;
    Ctx->DmaBuffer = NULL;
    Ctx->DmaBufferPhysLow = 0;
    Ctx->DmaBufferBytes = 0;
    Ctx->DmaPeriodBytes = 0;
    Ctx->DmaBufferOwned = FALSE;
    Ctx->I2sRunning = FALSE;
    KeReleaseSpinLock(&Ctx->I2sLock, old);
    if (buffer != NULL && !owned) {
        MmFreeContiguousMemory(buffer);
    }
    AudLogLine(AUD_LOG_INFO, "i2s: stop: %s, channel freed%s",
               access ? "receive off" : "I2S7 registers not accessed (access check failed)",
               owned ? ", the stream-owned buffer is kept" : ", buffer released");
    return STATUS_SUCCESS;
}

// 读当前写位置（GetThreadRegisters 的 da 换算成环内的字节偏移，换算与判定次序见 aud_calc.h 的
// AudCalcDmaWritePos：目的地址等于"基址 + 环长"的环尾按 0 算）。未运行、通道不在时回 FALSE，
// 目的地址不在 [基址, 基址 + 环长] 内时同样回 FALSE：这时读到的不是本环的位置，按 0 报会让调用方
// 把越出环当环尾，多交一整个环的旧样本。每个原因只写第一次。周期通知里也会调（DISPATCH_LEVEL）。
BOOLEAN AudI2sWritePosition(PAUD_DEVICE_CONTEXT Ctx, ULONG *Position)
{
    KIRQL   old;
    PVOID   buffer;
    HANDLE  channel;
    ULONG   phys;
    ULONG   bytes;
    unsigned int pos;               // 与 aud_calc.h 的纯函数同类型，避免指针类型不符的告警
    BOOLEAN running;
    UINT32  sa;
    UINT32  da;

    if (Position == NULL) {
        return FALSE;
    }
    KeAcquireSpinLock(&Ctx->I2sLock, &old);
    running = Ctx->I2sRunning;
    channel = Ctx->DmaChannel;
    buffer = Ctx->DmaBuffer;
    phys = Ctx->DmaBufferPhysLow;
    bytes = Ctx->DmaBufferBytes;
    KeReleaseSpinLock(&Ctx->I2sLock, old);
    if (!running || channel == NULL || buffer == NULL) {
        return FALSE;
    }
    sa = 0;
    da = 0;
    Ctx->DmaInterface.GetThreadRegisters(Ctx->DmaInterface.InterfaceHeader.Context, channel, NULL, &sa, &da);
    if (!AudCalcDmaWritePos(da, phys, bytes, &pos)) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: write position",
                         "i2s: write position: DMA destination 0x%08X is outside the ring (base 0x%08X, %u bytes) -> no position this time",
                         da, phys, bytes);
        return FALSE;
    }
    *Position = pos;
    return TRUE;
}

// 安装 DMA 周期回调（开始接收之前调；回调在 pl330dma 的 DPC 上运行，不得等待）。
VOID AudI2sSetNotify(PAUD_DEVICE_CONTEXT Ctx, AUD_DMA_NOTIFY_USER Callback, PVOID CallbackContext)
{
    KIRQL old;

    KeAcquireSpinLock(&Ctx->I2sLock, &old);
    Ctx->DmaNotify = Callback;
    Ctx->DmaNotifyContext = CallbackContext;
    KeReleaseSpinLock(&Ctx->I2sLock, old);
}

// 按所有者摘除 DMA 周期回调：核对与摘除在同一个 I2sLock 临界区内，与 AudI2sSetNotify 和
// pl330dma 的 DPC 读取（AudDmaNotification）互斥。
BOOLEAN AudI2sClearNotifyIfOwner(PAUD_DEVICE_CONTEXT Ctx, PVOID CallbackContext)
{
    KIRQL   old;
    BOOLEAN cleared = FALSE;

    KeAcquireSpinLock(&Ctx->I2sLock, &old);
    if (Ctx->DmaNotifyContext == CallbackContext) {
        Ctx->DmaNotify = NULL;
        Ctx->DmaNotifyContext = NULL;
        cleared = TRUE;
    }
    KeReleaseSpinLock(&Ctx->I2sLock, old);
    return cleared;
}

// =====================================================================================================================
// RxSelfTest 的调试自测
// =====================================================================================================================

// RxSelfTest 为 1 时 PrepareHardware 调：接收 2 秒，日志写位置前进的字节数、周期通知数与
// 非零样本数，然后停止。缓冲按 48 kHz 立体声 16 位的 2 秒固定给（此时流的采样率还没有）。
// 自测失败只写日志，设备启动仍然成功。
VOID AudI2sSelfTest(PAUD_DEVICE_CONTEXT Ctx)
{
    ULONG            pos0 = 0;
    ULONG            pos1 = 0;
    ULONG            advance = 0;
    LONG             notify;
    ULONG            nonzero = 0;
    ULONG            i;
    const USHORT    *p;
    LARGE_INTEGER    wait;
    NTSTATUS         st;

    PAGED_CODE();
    if (!Ctx->RxSelfTest) {
        return;
    }
    AudLogLine(AUD_LOG_INFO, "i2s: self-test: RxSelfTest = 1, receiving %u ms (buffer %u bytes, period %u bytes)",
               AUD_SELFTEST_RUN_MS, AUD_SELFTEST_BUFFER_BYTES, AUD_SELFTEST_PERIOD_BYTES);
    st = AudI2sStart(Ctx, AUD_SELFTEST_BUFFER_BYTES, AUD_SELFTEST_PERIOD_BYTES);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "i2s: self-test: start failed (status 0x%08X), nothing measured", st);
        return;
    }
    (VOID)AudI2sWritePosition(Ctx, &pos0);
    wait.QuadPart = -(LONGLONG)AUD_SELFTEST_RUN_MS * 10 * 1000;
    KeDelayExecutionThread(KernelMode, FALSE, &wait);
    (VOID)AudI2sWritePosition(Ctx, &pos1);
    advance = (pos1 >= pos0) ? pos1 - pos0 : pos1 + AUD_SELFTEST_BUFFER_BYTES - pos0;

    // 数缓冲里的非零 16 位样本（有信号且 DMA 在搬时样本有内容；无位时钟时缓冲保持全 0）
    p = (const USHORT *)Ctx->DmaBuffer;
    for (i = 0; i < AUD_SELFTEST_BUFFER_BYTES / sizeof(USHORT); i++) {
        if (p[i] != 0) {
            nonzero++;
        }
    }
    notify = InterlockedCompareExchange(&Ctx->DmaNotifyCount, 0, 0);
    AudLogLine(AUD_LOG_INFO, "i2s: self-test: %u ms: dma position advanced %u bytes (%ld period notification(s)),"
               " %u nonzero samples of %u", AUD_SELFTEST_RUN_MS, advance, notify, nonzero,
               AUD_SELFTEST_BUFFER_BYTES / sizeof(USHORT));
    (VOID)AudI2sStop(Ctx);
}
