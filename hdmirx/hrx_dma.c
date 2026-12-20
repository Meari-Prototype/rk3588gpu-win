// hrx_dma.c：帧写入与缓冲（HRX-CAP-FDMA）——DMA 适配器、4 GB 以下物理连续可缓存缓冲与缓存维护，
// 帧 DMA 的配置、开始、停止、中止与 dma 中断的 ISR、DPC。
// 文档：HRX-CAP-FDMA-BUF、HRX-CAP-FDMA-CACHE、HRX-CAP-FDMA-DMA。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 当 HRX0 的 _CCA 为 0 时，AllocateCommonBufferEx 在 ARM64 上会强制返回不可缓存的 Device Memory，
// CPU 整帧读取不可缓存内存耗时长达数十毫秒。因此，每块缓冲使用 MmAllocateContiguousNodeMemory
// （PAGE_READWRITE，可缓存、NX）在 4 GB 以下分配物理连续非分页内存，清零后经 IoAllocateMdl 与
// MmBuildMdlForNonPagedPool 建立 MDL，在交给 DMA 前以及 DMA 完成后 CPU 读取前各调用
// KeFlushIoBuffers(Mdl, TRUE, TRUE) 执行整块缓存维护（wdm.h）。帧 DMA 仅接受 32 位物理地址，
// 分配后经 MmGetPhysicalAddress 核对高 32 位为 0、起点加长度不超过 4 GB，不合格则释放后按失败处理。
//
// 并发（[HRX-CAP-FDMA] 的"并发与加锁"）：
// - "开始""停止""中止"在 PASSIVE_LEVEL 持单飞闸（诊断操作与信号线程共用，hrx.h 的
//   HrxDiagPowerInFlight）；接收控制器的寄存器只在持闸、控制状态为 IDLE、"能否访问"通过时写。
// - ISR 不取锁，只在"已武装"时读写接收控制器的寄存器（中断在 Start 就连接，
//   接收控制器可能未上电，读下电控制器的寄存器整机停止响应）。"已武装"在打开 DMA_CONFIG4
//   之前置位、在关闭之后清除，都在中断同步下（KeSynchronizeExecution），与 ISR 互斥。
// - DPC 与"取帧""归还"持 RingLock，持锁期间只改缓冲环/活动计数、操作完成事件与写
//   DMA_CONFIG2/3，不复制、不睡眠。生产取帧统一经 HrxDmaRingTake/Return 记录 COPYING。
// - HrxDmaStart、缓冲重分与适配器释放持 DmaBufferMutex，锁序为 DmaBufferMutex → RingLock。
//   释放先在 RingLock 内关闭新取帧，再在锁外等待 DmaCopyDone；最后一次归还置事件后才调用
//   IoFreeMdl 与 MmFreeContiguousMemory 释放可缓存连续帧缓冲。读取完成仅取 RingLock，不反取
//   DmaBufferMutex，整帧转换不持 RingLock。
// - "停止""中止"与 DPC 的错误停止均经 KeSynchronizeExecution 关 DMA；KeFlushQueuedDpcs 仅等待
//   排队的 DPC，不等待 PASSIVE_LEVEL 的 Process，可缓存连续帧缓冲的释放由活动复制等待保证。
// 本文件的缓冲池函数都在 PASSIVE_LEVEL 调用；ISR 在 DIRQL、DPC 在 DISPATCH_LEVEL。

#include "hrx.h"

// 最大一块缓冲：4096×2160 的 BGR24（一行 3 × 4096 = 12 288 字节）与 NV24 取整后都是
// 26 542 080 字节 = 405 × 64 KB（[HRX-CAP-FDMA] 的"大小"表）；也是 DEVICE_DESCRIPTION
// 的 MaximumLength。
#define HRX_DMA_MAX_BLOCK_BYTES 26542080u

// 可缓存连续帧缓冲物理地址的上限：帧 DMA 的两个地址寄存器（DMA_CONFIG2、DMA_CONFIG3）是 32 位。
#define HRX_DMA_LOGICAL_MAX 0x00000000FFFFFFFFull
#define HRX_DMA_LOGICAL_END 0x0000000100000000ull

// 失败位置的英文说明（日志用；拒绝路径按对象、字段与取值写出，同一原因仅写第一次）。
static PCSTR HrxDmaAllocFailText(NTSTATUS Status)
{
    switch (Status) {
    case STATUS_NO_MEMORY:
        return "IoAllocateMdl returned NULL";
    case STATUS_INVALID_PARAMETER:
        return "physical address is above 4 GB";
    default:
        return "MmAllocateContiguousNodeMemory returned NULL";
    }
}

// 缓冲资源操作的锁序：DmaBufferMutex → RingLock。取互斥体与等活动复制都在 PASSIVE_LEVEL，
// 调用方不得持 RingLock 进入；复制完成路径只取 RingLock，不反取 DmaBufferMutex。
static VOID HrxDmaBufferLock(PHRX_DEVICE Ctx)
{
    (VOID)KeWaitForSingleObject(&Ctx->DmaBufferMutex, Executive, KernelMode, FALSE, NULL);
}

static VOID HrxDmaBufferUnlock(PHRX_DEVICE Ctx)
{
    KeReleaseMutex(&Ctx->DmaBufferMutex, FALSE);
}

// 关闭新取帧后等待活动复制归零。事件为手动复位：等待前完成的置位不会丢失，多个释放等待者
// 可同时唤醒；仅成功的新取帧清事件。当超时后仍释放可缓存连续帧缓冲及其 MDL 时，正在读取的线程
// 会发生释放后访问，因此此处无限等待。
static uint32_t HrxDmaCopyQuiesce(PHRX_DEVICE Ctx)
{
    KIRQL oldIrql;
    uint32_t active;

    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    active = HrxCopyGateClose(&Ctx->CopyGate);
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
    if (active != 0u) {
        HrxLogLine(HRX_LOG_INFO,
                   "dma: buffer release waits for %u active copying block(s), pool blocks %u",
                   active, Ctx->BufCount);
        (VOID)KeWaitForSingleObject(&Ctx->DmaCopyDone, Executive, KernelMode, FALSE, NULL);
    }
    return active;
}

// 调用方已持 RingLock。所有生产路径都经这里取帧，释放方才不必区分引脚与诊断的 COPYING。
int HrxDmaRingTake(PHRX_DEVICE Ctx, HRX_RING_TAKEN *Taken)
{
    int block = HrxRingTakeTracked(&Ctx->Ring, &Ctx->CopyGate, Taken);

    if (block >= 0) {
        KeClearEvent(&Ctx->DmaCopyDone);
    }
    return block;
}

// 调用方已持 RingLock。缓存维护与像素读取均已完成才调用；最后一次归还先改计数再置事件，释放方唤醒
// 后不会再有读者访问可缓存连续帧缓冲，也无需持 RingLock 等待读取。
VOID HrxDmaRingReturn(PHRX_DEVICE Ctx, uint32_t Block)
{
    if (HrxRingReturnTracked(&Ctx->Ring, &Ctx->CopyGate, Block) != 0u) {
        KeSetEvent(&Ctx->DmaCopyDone, IO_NO_INCREMENT, FALSE);
    }
}

// 对指定块执行整块缓存维护（IRQL <= DISPATCH_LEVEL；生产路径均在 PASSIVE_LEVEL、RingLock 外调用）。
// ReadOperation = TRUE、DmaOperation = TRUE 在 ARM64 上清刷并失效全核缓存，清除初始化留下的脏行
// 以及 DMA 期间投机预取的旧缓存行（wdm.h KeFlushIoBuffers）。
static void HrxDmaFlushIoCallback(void *Context, uint32_t Block, uint32_t Bytes, uint32_t Op)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Context;

    UNREFERENCED_PARAMETER(Bytes);
    UNREFERENCED_PARAMETER(Op);
    if (Block < ctx->BufCount && ctx->Bufs[Block].Mdl != NULL) {
        KeFlushIoBuffers(ctx->Bufs[Block].Mdl, TRUE, TRUE);
    }
}

VOID HrxDmaCacheSyncForCpu(PHRX_DEVICE Ctx, uint32_t Block)
{
    HrxDmaCacheBeforeCpuRead(&Ctx->DmaCache, Block, HrxDmaFlushIoCallback, Ctx);
}

// 释放一块可缓存连续帧缓冲及其 MDL。
static VOID HrxDmaFreeBlock(const HRX_DMA_BUFFER *Buf)
{
    if (Buf->Mdl != NULL) {
        IoFreeMdl(Buf->Mdl);
    }
    if (Buf->Virtual != NULL) {
        MmFreeContiguousMemory(Buf->Virtual);
    }
}

// 分配一块 4 GB 以下物理连续可缓存（PAGE_READWRITE、NX）帧缓冲，清零并建立非分页 MDL。
// 返回 STATUS_SUCCESS 时 Out 已填写。
static NTSTATUS HrxDmaAllocBlock(ULONG Bytes, HRX_DMA_BUFFER *Out)
{
    PHYSICAL_ADDRESS lowest;
    PHYSICAL_ADDRESS highest;
    PHYSICAL_ADDRESS boundary;
    PHYSICAL_ADDRESS phys;
    PVOID base;
    PMDL mdl;

    lowest.QuadPart = 0;
    highest.QuadPart = (LONGLONG)HRX_DMA_LOGICAL_MAX;
    boundary.QuadPart = 0;
    base = MmAllocateContiguousNodeMemory(Bytes, lowest, highest, boundary,
                                          PAGE_READWRITE, MM_ANY_NODE_OK);
    if (base == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    phys = MmGetPhysicalAddress(base);
    if (phys.HighPart != 0 || (uint64_t)phys.QuadPart + (uint64_t)Bytes > HRX_DMA_LOGICAL_END) {
        MmFreeContiguousMemory(base);
        return STATUS_INVALID_PARAMETER;
    }
    RtlZeroMemory(base, Bytes);
    mdl = IoAllocateMdl(base, Bytes, FALSE, FALSE, NULL);
    if (mdl == NULL) {
        MmFreeContiguousMemory(base);
        return STATUS_NO_MEMORY;
    }
    MmBuildMdlForNonPagedPool(mdl);

    Out->Logical = phys.LowPart;
    Out->Virtual = base;
    Out->Mdl = mdl;
    Out->Bytes = Bytes;
    return STATUS_SUCCESS;
}

// HrxBufPoolEnsure（hrx.h）：已分配块的字节数与 Layout 相同则复用；否则全部释放后按
// 4、3、2 块重分。CopyGate 从核对现有池起保持关闭，调用方 HrxDmaStart 复位环后才打开。
// KMUTEX 允许同一线程递归取得，因此 HrxDmaStart 已持锁时这里与 HrxBufPoolFree 仍可共用同一入口。
NTSTATUS HrxBufPoolEnsure(PHRX_DEVICE Ctx, const HRX_FRAME_LAYOUT *Layout)
{
    ULONG want = Layout->BufferBytes;
    ULONG count;
    ULONG i;
    NTSTATUS status;
    NTSTATUS failStatus = STATUS_INSUFFICIENT_RESOURCES;
    ULONG failBlock = 0;

    PAGED_CODE();
    if (Ctx->DmaAdapter == NULL) {
        return STATUS_DEVICE_NOT_READY;   // 适配器未取得（Start 时已写原因）
    }
    HrxDmaBufferLock(Ctx);
    if (Ctx->DmaAdapter == NULL) {
        HrxDmaBufferUnlock(Ctx);
        return STATUS_DEVICE_NOT_READY;
    }
    HrxDmaCopyQuiesce(Ctx);
    if (Ctx->BufCount != 0 && Ctx->BufBytes == want) {
        // 复用池也写毒值（DMA 还没打开，块不在被应用读取）：导出取到块后数残留，才知道整帧是否写满。
        for (i = 0; i < Ctx->BufCount; i++) {
            (VOID)HrxFramePoisonFill((uint8_t *)Ctx->Bufs[i].Virtual, Ctx->Bufs[i].Bytes, Layout);
            HrxDmaFlushIoCallback(Ctx, i, Ctx->Bufs[i].Bytes, HRX_CACHE_SYNC_FOR_DEVICE);
        }
        HrxDmaBufferUnlock(Ctx);
        return STATUS_SUCCESS;            // 大小与现有缓冲相同：复用（引脚停止后缓冲保留）
    }
    HrxBufPoolFree(Ctx);
    for (count = HRX_DMA_BUF_MAX; count >= 2; count--) {
        for (i = 0; i < count; i++) {
            status = HrxDmaAllocBlock(want, &Ctx->Bufs[i]);
            if (!NT_SUCCESS(status)) {
                failStatus = status;
                failBlock = i;
                break;
            }
        }
        if (i == count) {
            Ctx->BufCount = count;
            Ctx->BufBytes = want;
            for (i = 0; i < count; i++) {
                (VOID)HrxFramePoisonFill((uint8_t *)Ctx->Bufs[i].Virtual, Ctx->Bufs[i].Bytes, Layout);
            }
            HrxDmaCacheInit(&Ctx->DmaCache, count, want);
            HrxDmaCachePreparePool(&Ctx->DmaCache, HrxDmaFlushIoCallback, Ctx);
            HrxLogLine(HRX_LOG_INFO, "dma: buffers: %u x %u bytes cached below 4 GB, first at 0x%08X",
                       count, want, Ctx->Bufs[0].Logical);
            HrxDmaBufferUnlock(Ctx);
            return STATUS_SUCCESS;
        }
        Ctx->BufCount = i;                // 本档已分出的块数先记入计数，HrxBufPoolFree 才会释放它们
        HrxBufPoolFree(Ctx);              // 本档失败：释放已分出的块，降一档重试
    }
    // 2 块仍失败：返回 STATUS_INSUFFICIENT_RESOURCES，原因写一行（同一原因仅写第一次）：
    // 每块大小、已分配块数、失败位置，信号的宽、高与色彩格式（字段随布局传入）。
    HrxLogRejectOnce(HRX_LOG_WARNING, "dma: buffers",
                     "dma: buffers: allocation failed (%u bytes per block, %u of %u allocated,"
                     " block %u: %s; signal %ux%u color format %u)",
                     want, failBlock, (ULONG)HRX_DMA_BUF_MAX, failBlock,
                     HrxDmaAllocFailText(failStatus), Layout->Width, Layout->Height,
                     Layout->ColorFormat);
    HrxDmaBufferUnlock(Ctx);
    return STATUS_INSUFFICIENT_RESOURCES;
}

// HrxBufPoolFree（hrx.h）：等待活动复制归零后释放全部块及 MDL，计数清零。CopyGate 不在此处重新
// 打开：空池或尚未复位环时，旧 DONE 块不能再被取走；下一次成功 HrxDmaStart 才打开。
VOID HrxBufPoolFree(PHRX_DEVICE Ctx)
{
    ULONG i;
    ULONG freed = 0;

    PAGED_CODE();
    HrxDmaBufferLock(Ctx);
    HrxDmaCopyQuiesce(Ctx);
    if (Ctx->BufCount == 0) {
        Ctx->BufBytes = 0;
        HrxDmaCacheInit(&Ctx->DmaCache, 0u, 0u);
        HrxDmaBufferUnlock(Ctx);
        return;
    }
    for (i = 0; i < Ctx->BufCount; i++) {
        if (Ctx->Bufs[i].Virtual != NULL || Ctx->Bufs[i].Mdl != NULL) {
            HrxDmaFreeBlock(&Ctx->Bufs[i]);
            Ctx->Bufs[i].Virtual = NULL;
            Ctx->Bufs[i].Mdl = NULL;
            Ctx->Bufs[i].Logical = 0;
            Ctx->Bufs[i].Bytes = 0;
            freed++;
        }
    }
    Ctx->BufCount = 0;
    Ctx->BufBytes = 0;
    HrxDmaCacheInit(&Ctx->DmaCache, 0u, 0u);
    HrxDmaBufferUnlock(Ctx);
    if (freed != 0) {
        HrxLogLine(HRX_LOG_INFO, "dma: buffers: %u block(s) released", freed);
    }
}

// HrxDmaAdapterInit（hrx.h）：IoGetDmaAdapter 取适配器，只取得、不分配缓冲。已取得时
// 直接成功（资源重评估的再次启动不重取）。
NTSTATUS HrxDmaAdapterInit(PHRX_DEVICE Ctx, PDEVICE_OBJECT PhysicalDeviceObject)
{
    DEVICE_DESCRIPTION desc;
    ULONG mapRegisters = 0;
    PDMA_ADAPTER adapter;

    PAGED_CODE();
    // 不能在释放路径临时初始化等待原语。设备 Start 首次取得适配器前、任何缓冲或引脚处理
    // 尚不存在时一次初始化；设备停止后重新开始保留同一组对象，不在等待者可能仍存在时重置。
    if (Ctx->DmaCopySyncReady == 0u) {
        KeInitializeEvent(&Ctx->DmaCopyDone, NotificationEvent, TRUE);
        KeInitializeMutex(&Ctx->DmaBufferMutex, 0);
        Ctx->DmaCopySyncReady = 1u;
    }
    if (Ctx->DmaAdapter != NULL) {
        return STATUS_SUCCESS;
    }

    // 版本 3 的描述：总线主、不散布聚集（每帧一块物理连续缓冲）、地址宽 32 位；MaximumLength
    // 取最大一块（[HRX-CAP-FDMA] 的"数量与分配时机"）。InterfaceType 取 ACPIBus：
    // HRX0 是 ACPI 枚举的设备（与 csaudiork3x 的 GetDeviceDescription 相同的写法）。
    RtlZeroMemory(&desc, sizeof(desc));
    desc.Version = DEVICE_DESCRIPTION_VERSION3;
    desc.Master = TRUE;
    desc.ScatterGather = FALSE;
    desc.Dma32BitAddresses = TRUE;
    desc.DmaAddressWidth = 32;
    desc.MaximumLength = HRX_DMA_MAX_BLOCK_BYTES;
    desc.InterfaceType = ACPIBus;
    adapter = IoGetDmaAdapter(PhysicalDeviceObject, &desc, &mapRegisters);
    if (adapter == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: adapter",
                         "dma: IoGetDmaAdapter failed (version 3, master, address width 32,"
                         " maximum %u bytes), frame DMA stays unavailable",
                         HRX_DMA_MAX_BLOCK_BYTES);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Ctx->DmaAdapter = adapter;
    HrxLogLine(HRX_LOG_INFO, "dma: adapter ready (map registers %lu, maximum block %u bytes)",
               mapRegisters, HRX_DMA_MAX_BLOCK_BYTES);
    return STATUS_SUCCESS;
}

// HrxDmaAdapterRelease（hrx.h）：与 HrxDmaStart 共用 DmaBufferMutex。DMA 还开着时保留全部
// 资源；可以释放时先清 RunningPin 阻止新的处理，再关闭取帧、等活动复制、释放池与适配器。
// 整数占用到最后才清除，因此等待期间的新 ACQUIRE 仍被拒，旧引脚也不能进入新一轮。
VOID HrxDmaAdapterRelease(PHRX_DEVICE Ctx)
{
    KIRQL oldIrql;

    PAGED_CODE();
    if (Ctx->DmaAdapter == NULL) {
        return;
    }
    HrxDmaBufferLock(Ctx);
    if (Ctx->DmaAdapter == NULL) {
        HrxDmaBufferUnlock(Ctx);
        return;
    }
    if (InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0) != 0) {
        HrxLogLine(HRX_LOG_ERROR,
                   "dma: adapter release skipped, the frame DMA is still open;"
                   " the buffers and adapter are kept with the device context");
        HrxDmaBufferUnlock(Ctx);
        return;
    }
    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    Ctx->DmaResourceRelease = 1u;
    Ctx->RunningPin = NULL;
    HrxPinKickUnregister(&Ctx->KickState, 0ull);
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
    HrxBufPoolFree(Ctx);
    Ctx->DmaAdapter->DmaOperations->PutDmaAdapter(Ctx->DmaAdapter);
    Ctx->DmaAdapter = NULL;
    // 停止失败保留的整数占用到这里才解除；序列号与关闭的 CopyGate 保留。下一次成功开始
    // 复位环后才打开取帧，旧引脚的迟到 STOP 不能误停新轮次。
    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    Ctx->DmaOwnerToken = 0ull;
    Ctx->RunningPin = NULL;
    HrxPinKickUnregister(&Ctx->KickState, 0ull);
    Ctx->DmaResourceRelease = 0u;
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
    HrxDmaBufferUnlock(Ctx);
    HrxLogLine(HRX_LOG_INFO, "dma: adapter released");
}

// =====================================================================================================================
// 帧 DMA 与 dma 中断（HRX-CAP-FDMA-DMA）：配置与开始、ISR 与 DPC、停止与中止。
// 写序列与主线 hdmirx_dma_config 加 hdmirx_start_streaming 逐项对照（registers.md 的"帧 DMA"
// 一节）；同步规则见文件头注释与 [HRX-CAP-FDMA] 的"中断与 DPC"。
// =====================================================================================================================

// 停止时等最后一次中断的上限（毫秒）：与主线 hdmirx_stop_streaming 的 500 ms 相同
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1579-1584]。
#define HRX_DMA_STOP_WAIT_MS 500u
// "开始""停止"取单飞闸的重试：每 1 ms 一次，最多 200 ms。
#define HRX_DMA_GATE_WAIT_MS 200u

// 接收控制器寄存器的三个基础访问函数（HrxHwCtrlRead / HrxHwCtrlWrite / HrxHwCtrlUpdateBits）
// 定义在 hrx.h（守卫由调用方保证：ISR 与 DPC 只在已武装时访问；"开始""停止""中止"持单飞闸）。

// 在中断同步下关闭 DMA（"停止""中止"与 DPC 的错误停止共用；KeSynchronizeExecution 的同步
// 例程，DIRQL 运行，不取锁、不写日志）：DMA_CONFIG4 写 0、DMA_CONFIG5 写 0xFFFFFFFF、清
// HDMIRX_DMA_EN，然后清"已武装"——次序："已武装"在关闭之后清除
// （[HRX-CAP-FDMA] 的"停止"）。写清除后电平中断撤销，不会中断风暴。
static BOOLEAN HrxDmaSyncClose(PVOID Context)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Context;

    HrxHwCtrlWrite(ctx, HRX_CTRL_DMA_CONFIG4, 0u);
    HrxHwCtrlWrite(ctx, HRX_CTRL_DMA_CONFIG5, 0xFFFFFFFFu);
    HrxHwCtrlUpdateBits(ctx, HRX_CTRL_DMA_CONFIG6, HRX_CTRL_DMA_EN_MASK, 0u);
    InterlockedExchange(&ctx->DmaArmed, 0);
    return TRUE;
}

// HrxDmaForceClose（hrx.h）：收尾路径的强制关闭（仅 hrx_driver.c 的 HrxDmaDisconnect 在
// "DMA 还开着且控制器仍上电"时调用）：中断同步下关 DMA（同"停止"的寄存器写；不持单飞闸，
// 调用方的日志写明原因），清 DmaOpen。不 flush 排队的 DPC，由调用方随后 KeFlushQueuedDpcs。
VOID HrxDmaForceClose(PHRX_DEVICE Ctx)
{
    PAGED_CODE();
    if (Ctx->DmaConnected) {
        KeSynchronizeExecution(Ctx->DmaInterrupt, HrxDmaSyncClose, Ctx);
    } else {
        (VOID)HrxDmaSyncClose(Ctx);
    }
    InterlockedExchange(&Ctx->DmaOpen, 0);
}

// "开始"的中断同步段（KeSynchronizeExecution 的同步例程，DIRQL 运行）：写当前块的两个地址
// 寄存器、置"已武装"、打开 DMA_CONFIG4 的七个中断位、置 HDMIRX_DMA_EN。缓冲环的复位不在这
// 里：它在 HrxDmaStart 里持 RingLock 进行（[HRX-CAP] 的"锁"），中断同步段只做寄存器
// 写与置武装。次序："已武装"在打开 DMA_CONFIG4 之前置位；地址寄存器在
// 行标志中断里写入、DMA 空闲中断时生效（registers.md"帧 DMA"），这里先写地址再开中断，
// 硬件从块 0 写起。
typedef struct {
    PHRX_DEVICE Ctx;
    ULONG YAddr;   // 当前块（块 0）的 Y 地址（缓冲的逻辑地址）
    ULONG UvAddr;  // 当前块的 UV 地址；RGB 时 UV 偏移为 0，与 Y 相同
} HRX_DMA_SYNC_OPEN;

static BOOLEAN HrxDmaSyncOpen(PVOID Context)
{
    HRX_DMA_SYNC_OPEN *open = (HRX_DMA_SYNC_OPEN *)Context;
    PHRX_DEVICE ctx = open->Ctx;

    HrxHwCtrlWrite(ctx, HRX_CTRL_DMA_CONFIG2, open->YAddr);
    HrxHwCtrlWrite(ctx, HRX_CTRL_DMA_CONFIG3, open->UvAddr);
    InterlockedExchange(&ctx->DmaArmed, 1);
    HrxHwCtrlWrite(ctx, HRX_CTRL_DMA_CONFIG4, HRX_CTRL_DMA_INT_OPEN_MASK);
    HrxHwCtrlUpdateBits(ctx, HRX_CTRL_DMA_CONFIG6, HRX_CTRL_DMA_EN_MASK, HRX_CTRL_DMA_EN_MASK);
    return TRUE;
}

// 取单飞闸：try-lock 每 1 ms 重试，最多 HRX_DMA_GATE_WAIT_MS 毫秒。
// 返回 1 = 取到，0 = 超时（调用方返回 STATUS_DEVICE_BUSY 并写一次原因）。等待经
// KeDelayExecutionThread（PASSIVE_LEVEL）。
static int HrxDmaGateTake(uint32_t *WaitedMs)
{
    uint32_t waited;

    for (waited = 0u; waited < HRX_DMA_GATE_WAIT_MS; waited++) {
        if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) == 0) {
            *WaitedMs = waited;
            return 1;
        }
        {
            LARGE_INTEGER slice;

            slice.QuadPart = -10000LL;   // 1 ms
            (VOID)KeDelayExecutionThread(KernelMode, FALSE, &slice);
        }
    }
    *WaitedMs = waited;
    return 0;
}

// HrxDmaFenceStart（hrx.h）：置设备级挡标志，收尾路径在调"停止"之前调用。原值为 0 时置 1 并写
// 一行（同一原因只写这一次）；已是 1 或 2 时只保留原值，不重复写。挡标志只经 Interlocked*
// 读写，不加锁：与"开始"的判定在单飞闸下交错，置位之后"开始"不再打开 DMA。
VOID HrxDmaFenceStart(PHRX_DEVICE Ctx, PCSTR Path)
{
    PAGED_CODE();
    if (InterlockedCompareExchange(&Ctx->DmaStartFenced, 1, 0) == 0) {
        HrxLogLine(HRX_LOG_INFO,
                   "dma: start fenced (%s): the frame DMA is not opened again until the device"
                   " starts or returns to D0", Path);
    }
}

// HrxDmaFenceClear（hrx.h）：清除设备级挡标志，启动设备与没有收到关机通知时回到 D0 调用。
// 原值不为 0 时写一行；原值为 0 时（没有挡过）不写。
VOID HrxDmaFenceClear(PHRX_DEVICE Ctx, PCSTR Path)
{
    PAGED_CODE();
    if (InterlockedExchange(&Ctx->DmaStartFenced, 0) != 0) {
        HrxLogLine(HRX_LOG_INFO, "dma: start fence cleared (%s)", Path);
    }
}

// "开始"被挡（挡标志已置位，"停止"与下电之间不再打开 DMA）：同一原因只写第一次——把标志从 1
// 升到 2 的原值为 1 时写，原值为 2 时不写。返回成功而不返回错误：与开关为 0、控制状态不是
// IDLE 两支相同，引脚的 HrxPinStartNeedsRetry 据此保留"开始"重试（返回错误会让引脚停在黑帧，
// 直到下一次代号变化）。不占 HrxLogRejectOnce 的去重键。
static NTSTATUS HrxDmaStartFenced(PHRX_DEVICE Ctx)
{
    if (InterlockedCompareExchange(&Ctx->DmaStartFenced, 2, 1) == 1) {
        HrxLogLine(HRX_LOG_INFO,
                   "dma: start: the device is stopping or leaving D0 (start fenced),"
                   " the frame DMA stays off (the caller shows black frames)");
    }
    return STATUS_SUCCESS;
}

// HrxDmaStart（hrx.h）：配置并打开帧 DMA。条件判定、帧布局、缓冲池在前（都不持闸、不写
// 寄存器），取闸之后的寄存器序列见函数内注释。
NTSTATUS HrxDmaStart(PHRX_DEVICE Ctx)
{
    HRX_SIGNAL sig;
    HRX_SIGNAL sigNow;
    HRX_FRAME_LAYOUT layout;
    HRX_SNAPSHOT snap;
    HRX_GATE_CHECK access;
    HRX_DMA_SYNC_OPEN open;
    KIRQL oldIrql;
    uint32_t unsupported;
    uint32_t gate;
    uint32_t waited = 0u;
    NTSTATUS status;

    PAGED_CODE();
    // 设备在收尾或离开 D0：不取闸、不分配缓冲，直接按"被挡"处理。挡标志在"停止"取闸之前
    // 置位，"停止"与"开始"都持单飞闸，因此"开始"要么在"停止"之前打开、被"停止"关掉，要么在
    // 之后看到标志。
    if (InterlockedCompareExchange(&Ctx->DmaStartFenced, 0, 0) != 0) {
        return HrxDmaStartFenced(Ctx);
    }
    if (Ctx->DmaAdapter == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: start adapter",
                         "dma: start: the DMA adapter is not available (IoGetDmaAdapter failed at"
                         " start device) -> STATUS_DEVICE_NOT_READY");
        return STATUS_DEVICE_NOT_READY;
    }
    // 从条件核对到 DMA 打开都与适配器释放互斥；否则释放可能落在缓冲重分与环复位之间。
    HrxDmaBufferLock(Ctx);
    if (Ctx->DmaAdapter == NULL) {
        HrxDmaBufferUnlock(Ctx);
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: start adapter",
                         "dma: start: the DMA adapter was released before the buffer lock"
                         " -> STATUS_DEVICE_NOT_READY");
        return STATUS_DEVICE_NOT_READY;
    }
    if (Ctx->DmaConnected == 0) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: start interrupt",
                         "dma: start: the dma interrupt is not connected (IoConnectInterruptEx failed"
                         " at start device) -> STATUS_DEVICE_NOT_READY");
        HrxDmaBufferUnlock(Ctx);
        return STATUS_DEVICE_NOT_READY;
    }
    if (InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0) != 0) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: start open",
                         "dma: start: the frame DMA is already open -> STATUS_DEVICE_BUSY");
        HrxDmaBufferUnlock(Ctx);
        return STATUS_DEVICE_BUSY;
    }
    // 信号描述的拷贝持 SigLock（[HRX-CAP] 的"锁"：读者复制一份后释放）。
    KeAcquireSpinLock(&Ctx->SigLock, &oldIrql);
    sig = Ctx->Signal;
    KeReleaseSpinLock(&Ctx->SigLock, oldIrql);

    // 条件判定：不满足时成功返回但不打开 DMA，调用方输出无信号帧。
    // 开关为 0 时不打开：没有线程维护信号描述，也没有人在信号变化时停 DMA。
    if (Ctx->HdmiRxEnable == 0u) {
        HrxLogLine(HRX_LOG_INFO,
                   "dma: start: HdmiRxEnable is 0, the frame DMA stays off (the caller shows black frames)");
        HrxDmaBufferUnlock(Ctx);
        return STATUS_SUCCESS;
    }
    if (sig.Locked == 0u) {
        HrxLogLine(HRX_LOG_INFO,
                   "dma: start: the signal is not locked, the frame DMA stays off (the caller shows black frames)");
        HrxDmaBufferUnlock(Ctx);
        return STATUS_SUCCESS;
    }
    unsupported = HrxSignalUnsupported(&sig);
    if (unsupported != HRX_UNSUPPORTED_NONE) {
        HrxLogLine(HRX_LOG_INFO,
                   "dma: start: the signal is unsupported (reason %u %s %llu), the frame DMA stays off (the caller"
                   " shows black frames)",
                   unsupported, HrxUnsupportedName(unsupported), (ULONG64)HrxUnsupportedValue(&sig, unsupported));
        HrxDmaBufferUnlock(Ctx);
        return STATUS_SUCCESS;
    }
    if (Ctx->CtrlState != HRX_CTRL_STATE_IDLE) {
        HrxLogLine(HRX_LOG_INFO,
                   "dma: start: control state %u is not IDLE, the frame DMA stays off (the caller shows black frames)",
                   Ctx->CtrlState);
        HrxDmaBufferUnlock(Ctx);
        return STATUS_SUCCESS;
    }
    status = HrxFrameLayoutCompute(&sig, &layout);
    if (status != HRX_UNSUPPORTED_NONE) {
        // HrxSignalUnsupported 已包含布局的各项，受支持的已锁定信号一定算得出布局；不一致时按拒绝处理：
        // 返回状态码并写一次原因（对象、字段与取值）。
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: start layout",
                         "dma: start: frame layout rejected (reason %u %s; signal %ux%u color format %u,"
                         " bit depth %u) -> STATUS_NOT_SUPPORTED",
                         status, HrxUnsupportedName(status), sig.Width, sig.Height, sig.ColorFormat, sig.BitDepth);
        HrxDmaBufferUnlock(Ctx);
        return STATUS_NOT_SUPPORTED;
    }
    status = HrxBufPoolEnsure(Ctx, &layout);
    if (!NT_SUCCESS(status)) {
        HrxDmaBufferUnlock(Ctx);
        return status;   // 原因已在 HrxBufPoolEnsure 写出（每块大小、已分配块数、失败位置）
    }
    if (!HrxDmaGateTake(&waited)) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: start gate",
                         "dma: start: the single-flight gate stayed busy for %u ms -> STATUS_DEVICE_BUSY",
                         waited);
        HrxDmaBufferUnlock(Ctx);
        return STATUS_DEVICE_BUSY;
    }
    // 取闸最长 200 ms，期间收尾序列可能已把控制器下电、资源重评估可能改开关：打开条件要在
    // 写寄存器的时刻成立，取闸之后重判挡标志、开关与控制状态（次序见
    // hrx_calc.h 的 HrxDmaStartGate）。持闸期间这三项不再变化（上电与下电都要取闸，挡标志
    // 只在收尾序列里、"停止"之前置位）。
    gate = HrxDmaStartGate((uint32_t)InterlockedCompareExchange(&Ctx->DmaStartFenced, 0, 0),
                           Ctx->HdmiRxEnable, Ctx->CtrlState);
    if (gate == HRX_DMA_START_FENCED) {
        InterlockedExchange(&HrxDiagPowerInFlight, 0);   // 放闸
        HrxDmaBufferUnlock(Ctx);
        return HrxDmaStartFenced(Ctx);
    }
    if (gate != HRX_DMA_START_OPEN) {
        InterlockedExchange(&HrxDiagPowerInFlight, 0);   // 放闸
        HrxLogLine(HRX_LOG_INFO,
                   "dma: start: the condition changed while waiting for the gate (HdmiRxEnable %u,"
                   " control state %u), the frame DMA stays off (the caller shows black frames)",
                   Ctx->HdmiRxEnable, Ctx->CtrlState);
        HrxDmaBufferUnlock(Ctx);
        return STATUS_SUCCESS;
    }
    // 重拷信号描述，与取闸前的拷贝比较驱动布局的字段：等待期间信号线程可能完成一轮（信号源
    // 改了分辨率或色彩格式），旧布局开着新时序会让硬件写越出缓冲块。变化则放闸、不打开
    // （调用方下次以新信号重试）。
    KeAcquireSpinLock(&Ctx->SigLock, &oldIrql);
    sigNow = Ctx->Signal;
    KeReleaseSpinLock(&Ctx->SigLock, oldIrql);
    if (sigNow.Width != sig.Width || sigNow.Height != sig.Height ||
        sigNow.ColorFormat != sig.ColorFormat || sigNow.BitDepth != sig.BitDepth ||
        sigNow.Interlaced != sig.Interlaced) {
        InterlockedExchange(&HrxDiagPowerInFlight, 0);   // 放闸
        HrxLogLine(HRX_LOG_INFO,
                   "dma: start: the signal changed while waiting for the gate (%ux%u -> %ux%u,"
                   " color format %u -> %u), the frame DMA stays off (the caller retries with the new signal)",
                   sig.Width, sig.Height, sigNow.Width, sigNow.Height,
                   sig.ColorFormat, sigNow.ColorFormat);
        HrxDmaBufferUnlock(Ctx);
        return STATUS_SUCCESS;
    }
    // "能否访问"（上电后读写接收控制器之前重读快照核对）：电源域、门控与复位。
    HrxHwSnapshot(Ctx, &snap);
    access = HrxCheckAccessReady(&snap);
    if (access.Item != 0u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: start access",
                         "dma: start: access check failed (item %u, snapshot register %u, bit %u,"
                         " value 0x%08X) -> STATUS_DEVICE_NOT_READY",
                         access.Item, access.Reg, access.Bit, access.Value);
        InterlockedExchange(&HrxDiagPowerInFlight, 0);
        HrxDmaBufferUnlock(Ctx);
        return STATUS_DEVICE_NOT_READY;
    }
    // 清掉上一轮残留的事件位，等已排队的 DPC 执行完，再持 RingLock 复位缓冲环：DPC 的错误
    // 停止（在 DPC 里关 DMA）之后可能有已排队未运行的 DPC，带着残留事件在"开始"之后运行，
    // 会改刚复位的缓冲环或误触发错误停止。复位持 RingLock（[HRX-CAP] 的"锁"）；中断
    // 同步段（HrxDmaSyncOpen）只做寄存器写与置"已武装"。
    InterlockedExchange(&Ctx->DmaEvents, 0);
    KeFlushQueuedDpcs();
    // 仅对尚未清脏（UNSYNCED）的块做整块维护；已由 HrxBufPoolEnsure 清脏的块跳过，消除冷启动双刷。
    HrxDmaCachePreparePool(&Ctx->DmaCache, HrxDmaFlushIoCallback, Ctx);
    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    HrxRingReset(&Ctx->Ring, Ctx->BufCount);
    Ctx->DmaRunEpoch++;
    Ctx->DmaLayout = layout;   // 布局与环同锁存入：DPC 与 FRAME 诊断（模式 0）都持 RingLock 读它
    HrxCopyGateOpen(&Ctx->CopyGate);  // 新环已无旧 DONE，且缓冲容量与布局已固定，才允许取帧
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
    // 写接收控制器之前先把日志落盘（[HRX-CAP] 的"日志与拒绝原因"）。
    HrxLogPersist();
    // "配置与开始"第 1、4 步（与主线 hdmirx_dma_config 加 hdmirx_start_streaming 相同）：
    // DMA_CONFIG1 的存储格式与 UV_WID/Y_WID/ABANDON_EN、DMA_CONFIG6 的 uv_swap_en（4:2:2
    // 清 0，其余置 1）、DMA_CONFIG7 的行标志行号与锁定帧数、DMA_CONFIG5 写清除、CED_DYN_CONTROL
    // 写 1。寄存器偏移与位见 hrx_regs.h 的"帧 DMA 的配置、开始与中断"一节。
    HrxHwCtrlWrite(Ctx, HRX_CTRL_DMA_CONFIG1, HrxDmaConfig1Word(layout.StoreFormat));
    HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_DMA_CONFIG6, HRX_CTRL_DMA_UV_SWAP_MASK,
                        HrxDmaConfig6Update(HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_CONFIG6), layout.UvSwapEn));
    HrxHwCtrlWrite(Ctx, HRX_CTRL_DMA_CONFIG7, HrxDmaConfig7Word(layout.LineFlag));
    HrxHwCtrlWrite(Ctx, HRX_CTRL_DMA_CONFIG5, 0xFFFFFFFFu);
    HrxHwCtrlWrite(Ctx, HRX_CTRL_CED_DYN_CONTROL, 1u);
    // "配置与开始"的最后一步在中断同步下进行（HrxDmaSyncOpen）：写当前块的两个地址、
    // 置"已武装"、打开 DMA_CONFIG4 的七个中断位、置 HDMIRX_DMA_EN（缓冲环已在上面的
    // RingLock 段复位）。
    open.Ctx = Ctx;
    open.YAddr = Ctx->Bufs[0].Logical;
    open.UvAddr = Ctx->Bufs[0].Logical + layout.UvOffset;
    KeSynchronizeExecution(Ctx->DmaInterrupt, HrxDmaSyncOpen, &open);
    Ctx->DmaInterlaced = sig.Interlaced;
    InterlockedExchange(&Ctx->DmaOpen, 1);
    InterlockedExchange(&HrxDiagPowerInFlight, 0);   // 放闸
    HrxLogLine(HRX_LOG_INFO, "dma: start %ux%u store %u, %u buffers, line flag %u",
               sig.Width, sig.Height, layout.StoreFormat, Ctx->BufCount, layout.LineFlag);
    HrxDmaBufferUnlock(Ctx);
    return STATUS_SUCCESS;
}

// dma 中断的 ISR（hrx.h；hrx_driver.c 的 HrxDmaConnect 经 IoConnectInterruptEx 连接）。
// 只在"已武装"时读寄存器——未武装时返回"不是本设备"，不读 DMA_STATUS1
// （中断连接时接收控制器可能未上电）。已武装时：读 DMA_STATUS1，为 0 返回 FALSE（不是本
// 设备或没有事件）；否则写 DMA_CONFIG5 清除（电平中断随即撤销，不会风暴），DMA 空闲位
// （bit7）置位时用 KeQueryInterruptTimePrecise 记下时刻（完成帧的时间戳），事件位按位或进
// DmaEvents（DPC 取走处理），排 DPC，返回 TRUE。
BOOLEAN HrxDmaIsr(PKINTERRUPT Interrupt, PVOID ServiceContext)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)ServiceContext;
    ULONGLONG now;
    uint32_t status1;

    UNREFERENCED_PARAMETER(Interrupt);
    if (ctx->DmaArmed == 0) {
        return FALSE;
    }
    status1 = HrxHwCtrlRead(ctx, HRX_CTRL_DMA_STATUS1);
    if (status1 == 0u) {
        return FALSE;
    }
    HrxHwCtrlWrite(ctx, HRX_CTRL_DMA_CONFIG5, 0xFFFFFFFFu);
    if ((status1 & HRX_DMA_EVT_DMA_IDLE) != 0u) {
        ctx->DmaIdleTime = KeQueryInterruptTimePrecise(&now);
    }
    InterlockedOr(&ctx->DmaEvents, (LONG)status1);
    KeInsertQueueDpc(&ctx->DmaDpc, NULL, NULL);
    return TRUE;
}

// DMA 的 DPC（hrx.h；DISPATCH_LEVEL）。取出 ISR 累积的事件（InterlockedExchange）与 ISR 记下
// 的时刻，持 RingLock 调 HrxRingOnEvents 推进缓冲状态机，然后按输出动作：
// - 要写地址（行标志取到下一块）且已武装：写 DMA_CONFIG2/3（持锁期间只做这两个寄存器写）；
// - 有完成帧：置帧就绪事件（FRAME 诊断模式 1 等它），引脚在运行时另调 KsPinAttemptProcessing
//   通知引脚处理函数（运行引脚指针在 RingLock 下读，函数调用在放锁之后）；
// - 要求停止（总线错误 bit0、末帧总线写未完成 bit5）：先读出错误现场（已武装，控制器仍可
//   访问；DMA_STATUS6 是总线错误前最后一笔 AXI 写的地址、DMA_STATUS7 是它的属性，TRM
//   25.4.3，PDF 第 3077 页），在中断同步下关 DMA（同"中止"的寄存器写），写一行 E 级
//   （事件位、最后一笔写的地址与属性、当前块的逻辑地址）；
// - 锁定丢失（bit6）：置诊断请求事件，信号线程醒来重新判定（不改信号状态机）；
// - "停止中"（HrxDmaStop 置位）：置停止完成事件，HrxDmaStop 醒来关 DMA。
VOID HrxDmaDpcRoutine(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)DeferredContext;
    HRX_RING_EVENTS ev;
    PKSPIN runningPin = NULL;
    uint32_t events;
    uint64_t isrTime;
    uint32_t interlaced;
    uint32_t frameReady;
    uint32_t stopping;
    uint32_t wake;
    uint32_t stopReq;
    int cur = -1;
    KIRQL oldIrql;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);
    events = (uint32_t)InterlockedExchange(&ctx->DmaEvents, 0);
    isrTime = ctx->DmaIdleTime;
    if (events == 0u) {
        return;
    }
    interlaced = ctx->DmaInterlaced;
    KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
    HrxRingOnEvents(&ctx->Ring, events, isrTime, interlaced, &ev);
    if (ev.WriteBlock >= 0 && ctx->DmaArmed != 0) {
        // 下一块的地址写进 DMA_CONFIG2/3，DMA 空闲中断时生效（registers.md"帧 DMA"）。
        // UV 平面紧跟 Y 平面，UV 偏移在 DmaLayout 里（RGB 为 0，两址相同）。
        HrxHwCtrlWrite(ctx, HRX_CTRL_DMA_CONFIG2, ctx->Bufs[ev.WriteBlock].Logical);
        HrxHwCtrlWrite(ctx, HRX_CTRL_DMA_CONFIG3,
                       ctx->Bufs[ev.WriteBlock].Logical + ctx->DmaLayout.UvOffset);
    }
    if (ev.StopDma != 0u) {
        cur = HrxRingFindState(&ctx->Ring, HRX_RING_CURRENT);
    }
    frameReady = (ev.DoneBlock >= 0) ? 1u : 0u;
    // 引脚进入 STOP 时先清 RunningPin（同锁）再停 DMA 再 flush，此后这里读到 NULL，不再
    // 通知引脚（[HRX-CAP-AVS] 的"引脚与帧交付"）。
    runningPin = (frameReady != 0u) ? ctx->RunningPin : NULL;
    wake = (ev.WakeSignal != 0u) ? 1u : 0u;
    stopReq = (ev.StopDma != 0u) ? 1u : 0u;
    stopping = (ctx->Ring.Stopping != 0u) ? 1u : 0u;
    KeReleaseSpinLock(&ctx->RingLock, oldIrql);

    if (frameReady != 0u) {
        // FRAME 诊断模式 1 等这个事件；引脚在运行时另置 PinKickEvent 唤醒专用高优先级线程同步推进。
        KeSetEvent(&ctx->DmaFrameReady, IO_NO_INCREMENT, FALSE);
        if (runningPin != NULL) {
            HrxPinRequestProcess(ctx, runningPin);
        }
    }
    if (stopReq != 0u) {
        // 前一个 DPC 可能已错误停止（"已武装"已清、寄存器已关，ISR 在它关 DMA 之前又排入了
        // 一个带停止位的 DPC）：只在已武装时读错误现场并关 DMA，未武装时跳过——ISR 与 DPC
        // 只在已武装时读写接收控制器的寄存器（[HRX-CAP-FDMA] 的"中断与 DPC"）。
        if (ctx->DmaArmed != 0) {
            uint32_t lastAddr;
            uint32_t lastCmd;
            ULONG curAddr;

            lastAddr = HrxHwCtrlRead(ctx, HRX_CTRL_DMA_STATUS6);
            lastCmd = HrxHwCtrlRead(ctx, HRX_CTRL_DMA_STATUS7);
            curAddr = (cur >= 0) ? ctx->Bufs[cur].Logical : 0u;
            if (ctx->DmaConnected) {
                KeSynchronizeExecution(ctx->DmaInterrupt, HrxDmaSyncClose, ctx);
            } else {
                (VOID)HrxDmaSyncClose(ctx);
            }
            InterlockedExchange(&ctx->DmaOpen, 0);
            HrxLogLine(HRX_LOG_ERROR,
                       "dma: error stop: status1 0x%08X, last axi write addr 0x%08X, last axi cmd 0x%08X,"
                       " current block %d at 0x%08X; dma closed",
                       events, lastAddr, lastCmd, cur, curAddr);
        }
    }
    if (wake != 0u) {
        KeSetEvent(&ctx->SigRequestEvent, IO_NO_INCREMENT, FALSE);
    }
    if (stopping != 0u) {
        KeSetEvent(&ctx->DmaStopDone, IO_NO_INCREMENT, FALSE);
    }
}

// HrxDmaStop（hrx.h）：同步关闭帧 DMA（[HRX-CAP-FDMA] 的"停止"）。
NTSTATUS HrxDmaStop(PHRX_DEVICE Ctx)
{
    HRX_SNAPSHOT snap;
    HRX_GATE_CHECK access;
    LARGE_INTEGER timeout;
    ULONGLONG begin;
    ULONGLONG end;
    KIRQL oldIrql;
    uint32_t waited = 0u;
    NTSTATUS status;

    PAGED_CODE();
    if (InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0) == 0) {
        return STATUS_SUCCESS;   // 没有打开过 DMA（或错误停止已关闭）：直接返回
    }
    if (!HrxDmaGateTake(&waited)) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: stop gate",
                         "dma: stop: the single-flight gate stayed busy for %u ms -> STATUS_DEVICE_BUSY;"
                         " the frame DMA is still open",
                         waited);
        return STATUS_DEVICE_BUSY;
    }
    // 接收控制器的寄存器只在持闸、控制状态为 IDLE、"能否访问"通过时写：意外移除或诊断可能已把控制
    // 器下电而 DmaOpen 残留 1——此时不再写寄存器（写下电控制器的寄存器整机停止响应），只清
    // 软件状态（"已武装"、"停止中"、DmaOpen）并写一行，跳过寄存器写与等待。
    HrxHwSnapshot(Ctx, &snap);
    access = HrxCheckAccessReady(&snap);
    if (access.Item != 0u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: stop access",
                         "dma: stop: access check failed (item %u, snapshot register %u, bit %u,"
                         " value 0x%08X); registers not written, only the software state is cleared",
                         access.Item, access.Reg, access.Bit, access.Value);
        InterlockedExchange(&Ctx->DmaArmed, 0);
        InterlockedExchange(&Ctx->DmaOpen, 0);
        KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
        Ctx->Ring.Stopping = 0u;
        KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
        InterlockedExchange(&HrxDiagPowerInFlight, 0);   // 放闸
        return STATUS_SUCCESS;
    }
    // 置"停止中"，等最后一次中断（最多 500 ms）：中断里的 DPC 推进完缓冲状态机（最后一帧
    // 在这一次里完成）后置停止完成事件。超时写一行并照样关闭（与主线相同）。
    KeClearEvent(&Ctx->DmaStopDone);
    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    Ctx->Ring.Stopping = 1u;
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
    HrxLogPersist();
    begin = KeQueryInterruptTime();
    timeout.QuadPart = -(LONGLONG)HRX_DMA_STOP_WAIT_MS * 10000LL;
    status = KeWaitForSingleObject(&Ctx->DmaStopDone, Executive, KernelMode, FALSE, &timeout);
    end = KeQueryInterruptTime();
    if (status != STATUS_SUCCESS) {
        HrxLogLine(HRX_LOG_WARNING,
                   "dma: stop: no interrupt within %u ms (pending events 0x%08X); closing anyway",
                   HRX_DMA_STOP_WAIT_MS, (ULONG)Ctx->DmaEvents);
    }
    // 中断同步下清"已武装"、关 DMA_CONFIG4、清 DMA_CONFIG5、清 HDMIRX_DMA_EN；排队的 DPC
    // 执行完之后才放闸——停止之后调用方才释放缓冲、断开中断或下电。
    if (Ctx->DmaConnected) {
        KeSynchronizeExecution(Ctx->DmaInterrupt, HrxDmaSyncClose, Ctx);
    } else {
        (VOID)HrxDmaSyncClose(Ctx);
    }
    InterlockedExchange(&Ctx->DmaOpen, 0);
    KeFlushQueuedDpcs();
    InterlockedExchange(&HrxDiagPowerInFlight, 0);   // 放闸
    HrxLogLine(HRX_LOG_INFO, "dma: stop done (last wait %llu ms, completed frames %llu)",
               (ULONG64)((end - begin) / 10000ull), (ULONG64)Ctx->Ring.CompletedFrames);
    return STATUS_SUCCESS;
}

// HrxDmaDiagRegsRead（hrx.h）：FRAME 诊断读回"开始"后的六个寄存器（DMA_CONFIG1、DMA_CONFIG4、
// DMA_CONFIG6、DMA_CONFIG7、DMA_STATUS1、DMA_STATUS10，按这个顺序写 Out）。只读，不写寄存器。
// 守卫与"开始"相同：持单飞闸（try-lock 每 1 ms 重试最多 200 ms，取不到返回 STATUS_DEVICE_BUSY
// 并写一次原因），取到后重读快照核对"能否访问"——不通过时不读寄存器（写下电控制器的寄存器
// 整机停止响应），返回 STATUS_DEVICE_NOT_READY；通过后逐个读，放闸。PASSIVE_LEVEL。
NTSTATUS HrxDmaDiagRegsRead(PHRX_DEVICE Ctx, uint32_t *Out)
{
    HRX_SNAPSHOT snap;
    HRX_GATE_CHECK access;
    uint32_t waited = 0u;

    PAGED_CODE();
    if (!HrxDmaGateTake(&waited)) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: diag regs gate",
                         "dma: diag regs: the single-flight gate stayed busy for %u ms -> STATUS_DEVICE_BUSY",
                         waited);
        return STATUS_DEVICE_BUSY;
    }
    HrxHwSnapshot(Ctx, &snap);
    access = HrxCheckAccessReady(&snap);
    if (access.Item != 0u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "dma: diag regs access",
                         "dma: diag regs: access check failed (item %u, snapshot register %u, bit %u,"
                         " value 0x%08X) -> STATUS_DEVICE_NOT_READY, registers not read",
                         access.Item, access.Reg, access.Bit, access.Value);
        InterlockedExchange(&HrxDiagPowerInFlight, 0);   // 放闸
        return STATUS_DEVICE_NOT_READY;
    }
    Out[0] = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_CONFIG1);
    Out[1] = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_CONFIG4);
    Out[2] = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_CONFIG6);
    Out[3] = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_CONFIG7);
    Out[4] = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_STATUS1);
    Out[5] = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_STATUS10);
    InterlockedExchange(&HrxDiagPowerInFlight, 0);       // 放闸
    return STATUS_SUCCESS;
}

// HrxDmaAbort（hrx.h）：信号线程"停止 DMA"动作调用的同步关闭，调用方已持单飞闸（hrx_signal.c
// 的一轮动作持闸，本函数不取闸、不放闸）。不等中断：中断同步下关 DMA
// （同"停止"的寄存器写），KeFlushQueuedDpcs，缓冲环全部回空闲（"复制中"的块在归还时回空闲）
// 并置"已中止"（HrxRingAbort）；随后信号线程复位 axi，与主线信号变化时先清 HDMIRX_DMA_EN
// 再复位的次序相同（registers.md"信号变化与拔出"）。
VOID HrxDmaAbort(PHRX_DEVICE Ctx)
{
    KIRQL oldIrql;

    PAGED_CODE();
    if (InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0) == 0) {
        return;   // 没有打开过 DMA：无事可做（信号变化与拔出在采集未开始时也走这里）
    }
    HrxLogPersist();
    if (Ctx->DmaConnected) {
        KeSynchronizeExecution(Ctx->DmaInterrupt, HrxDmaSyncClose, Ctx);
    } else {
        (VOID)HrxDmaSyncClose(Ctx);
    }
    InterlockedExchange(&Ctx->DmaOpen, 0);
    KeFlushQueuedDpcs();
    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    HrxRingAbort(&Ctx->Ring);
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
    HrxLogLine(HRX_LOG_INFO, "dma: abort: dma closed, the ring is aborted (completed frames %llu)",
               (ULONG64)Ctx->Ring.CompletedFrames);
}
