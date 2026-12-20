// aud_stream.c：ACX 实时流与静音时钟（HRX-CAP-AUD-EP）。
// 文档：HRX-CAP-AUD-EP（docs/hdmi-rx/capture/audio/design.md 的"录音端点"一节）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 写法照 ACX 样例 AudioCodec 的流引擎（Samples\Common\StreamEngine.cpp 与 CaptureCircuit.cpp
// 的建流回调），数据来源换成 I2S7 + DMAC2 的循环缓冲（aud_i2s.c），并加静音时钟。要点：
//   - 包缓冲：引擎在 EvtAcxStreamAllocateRtPackets 给出包数（1 或 2）与包大小。每包分配一块
//     整页的非分页内存（样例 StreamEngine.cpp 的 AllocateRtPackets；DDI 要求 RtPacketBuffer
//     页对齐、字节数为整页），几何见 aud_calc.h 的 AudCalcPacketAlloc。
//   - DMA 缓冲：PrepareHardware 分配固定 AUD_DMA_RING_BYTES 字节的循环缓冲（4 GB 以下、物理
//     连续、不可缓存），周期 AUD_DMA_PERIOD_BYTES，与包大小无关（pl330dma 要求 32 字节对齐，
//     引擎的包常常不满足）。流的生命期内复用，流销毁时释放。
//   - 数据：每个 DMA 周期通知读写位置，把环上从上次位置到当前位置的字节复制进包缓冲（分段见
//     aud_calc.h 的 AudCalcPacketRingPlan），MBytes 加上这段字节数。流的第 x 个字节落在包槽
//     (x / 包大小) mod 包数；MBytes 跨过 (k + 1) × 包大小时包 k 写满，发完成通知。
//   - 静音时钟：Valid 为 0 或采样率与流不符时停 I2S 接收与 DMA，按 QPC 计算应有的位置
//     （AudCalcSilenceTargetBytes），向包缓冲写零并发完成通知，流不报错；动态格式变化的通知在
//     端点工作项中发出（PASSIVE_LEVEL），插孔存在状态不随 Valid 翻转（见 aud_circuit.c）。计时器用
//     高分辨率的 EX_TIMER（参照 sysvad 样例 minwavertstream.cpp 的通知计时器）：缺省分辨率的 KTIMER
//     约 15.6 ms 触发一次，两包 10 ms 的流每次推进超过一包，旧包在通知前被覆盖。建流时 ExAllocateTimer
//     （PASSIVE_LEVEL），模式应用中调用 ExSetTimer 与 ExCancelTimer，回调在 DISPATCH_LEVEL；流销毁时在
//     PASSIVE_LEVEL 调用 ExDeleteTimer(Cancel = TRUE, Wait = TRUE)，返回时回调已全部结束。
//   - 位置连续：模式切换不改 MBytes；进入 DMA 时从当时的写位置起算，进入静音时从当时的
//     MBytes 起算。ReleaseHardware（Pause → Stop）把位置与包计数清 0（GetCapturePacket 的
//     DDI 页：停止后包序号从 0 重新开始）。
//   - IRQL：AcxRtStreamNotifyPacketComplete <= DISPATCH_LEVEL（DDI 页），两个 DPC（
//     pl330dma 的周期通知与静音时钟）都可以直接调；流的回调都是 PASSIVE_LEVEL（DDI 页）。
//     包缓冲的发布与摘除、计数与 Mode 都在 CountersLock 内；DPC 在同一把锁内核对后才写包
//     缓冲，摘除之后不再有 DPC 访问它。模式应用、包的释放与流销毁共用设备上下文的
//     EpApplyMutex（KMUTEX，持有期间仍为 PASSIVE，I2S 启停写寄存器前的日志落盘才能执行）
//     串行化；KeFlushQueuedDpcs 与 ExDeleteTimer 的等待在放开互斥体之后调用。
//     工作项按流序号核对，销毁后到达的旧状态不再访问已释放的流。
//   - 输入电平（hrx_audio_if.h 的 HRX_AUDIO_LEVEL_MSG）：DMA 模式下每次复制时，对 DMA 环上被复制的
//     几段（原始样本）与写进包缓冲的几段（交给 ACX 的样本）各统计一次，累加进流的统计窗口；静音时钟
//     只累加流前进的字节。窗口满 1 秒在 DPC 里结算，报告交给端点工作项写判读（只在判读变化时写行）
//     并经回调对象发给采集驱动，采集驱动据此在连接结论里写明哪一侧为零。
//   - 短时接收自检：没有录音流在收时，端点工作项在每一代有效状态后开 I2S7 接收约 100 ms、统计、
//     停止，发一份自检的电平报告；录音流要开 DMA 时自检让路（AudStreamProbe）。

#include "aud.h"

// 每轮至多补发的包完成数（静音时钟一个周期只完成一个包；DMA 追账时一批补发）
#define AUD_STREAM_MAX_NOTIFY_BATCH 8u

// DriverEntry 交来的驱动对象（端点工作项的 IoObject；系统在例程返回前保持本驱动映像加载）
static PDRIVER_OBJECT AudStreamIoObject;

// MmGetPhysicalAddress 在 ntddk.h 里声明（本驱动只包含 wdm.h，照 aud_i2s.c 补同样的声明）
NTKERNELAPI PHYSICAL_ADDRESS MmGetPhysicalAddress(_In_ PVOID VirtualAddress);

// 电平报告是 48 字节的 HRX_AUDIO_LEVEL_MSG（hrx_audio_if.h 的约定，采集驱动按 Size 核对）
C_ASSERT(sizeof(HRX_AUDIO_LEVEL_MSG) == HRX_AUDIO_LEVEL_BYTES);

static IO_WORKITEM_ROUTINE_EX AudStreamWorker;
static VOID AudStreamProbe(PAUD_DEVICE_CONTEXT Ctx, const HRX_AUDIO_MSG *Last);
static VOID AudStreamLevelReport(PAUD_DEVICE_CONTEXT Ctx, const HRX_AUDIO_LEVEL_MSG *Msg, BOOLEAN Silence,
                                 ULONG Serial);
static VOID AudStreamDmaTick(PVOID Context);
static EXT_CALLBACK AudStreamSilenceTick;
static VOID AudStreamApplyMode(PAUD_STREAM_CONTEXT S);
static VOID AudEpApplyLock(PAUD_DEVICE_CONTEXT Ctx);
static VOID AudEpApplyUnlock(PAUD_DEVICE_CONTEXT Ctx);
static VOID AudStreamDestroyTeardown(PAUD_DEVICE_CONTEXT Ctx, PAUD_STREAM_CONTEXT S);
static VOID AudStreamFreePacketMemory(PAUD_STREAM_CONTEXT S);
static NTSTATUS AudStreamEvtPrepareHardware(ACXSTREAM Stream);
static NTSTATUS AudStreamEvtReleaseHardware(ACXSTREAM Stream);
static NTSTATUS AudStreamEvtRun(ACXSTREAM Stream);
static NTSTATUS AudStreamEvtPause(ACXSTREAM Stream);
static NTSTATUS AudStreamEvtGetHwLatency(ACXSTREAM Stream, ULONG *FifoSize, ULONG *Delay);
static NTSTATUS AudStreamEvtAllocateRtPackets(ACXSTREAM Stream, ULONG PacketCount, ULONG PacketSize,
                                              PACX_RTPACKET *Packets);
static VOID    AudStreamEvtFreeRtPackets(ACXSTREAM Stream, PACX_RTPACKET Packets, ULONG PacketCount);
static NTSTATUS AudStreamEvtGetCurrentPacket(ACXSTREAM Stream, PULONG CurrentPacket);
static NTSTATUS AudStreamEvtGetCapturePacket(ACXSTREAM Stream, ULONG *LastCapturePacket,
                                             ULONGLONG *QPCPacketStart, BOOLEAN *MoreData);
static NTSTATUS AudStreamEvtGetPresentationPosition(ACXSTREAM Stream, ULONGLONG *PositionInBlocks,
                                                    ULONGLONG *QPCPosition);
static VOID    AudStreamEvtDestroy(WDFOBJECT Object);

// 取与放 EpApplyMutex（PASSIVE 调用；KMUTEX 不提升 IRQL，持有期间可以等待与做文件 I/O）。
static VOID AudEpApplyLock(PAUD_DEVICE_CONTEXT Ctx)
{
    (VOID)KeWaitForSingleObject(&Ctx->EpApplyMutex, Executive, KernelMode, FALSE, NULL);
}

static VOID AudEpApplyUnlock(PAUD_DEVICE_CONTEXT Ctx)
{
    (VOID)KeReleaseMutex(&Ctx->EpApplyMutex, FALSE);
}

// =====================================================================================================================
// 入口与端点工作项的建立、收尾
// =====================================================================================================================

// DriverEntry：记下驱动对象（端点工作项的 IoObject）。
VOID AudStreamDriverEntry(PDRIVER_OBJECT DriverObject)
{
    AudStreamIoObject = DriverObject;
}

// PrepareHardware：初始化模式应用的互斥体、锁与空闲事件，建端点的工作项（状态变化后的
// 应用与 ACX 通知的载体；分配失败设备启动失败）。重复启动时先收上一轮再重建；上一轮的
// 工作项仍在执行时（收尾等待超时后保留），它还在用这里的锁与事件，不能重新初始化，本次
// 启动失败并写出工作项。PASSIVE。
NTSTATUS AudStreamPrepareDevice(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Device);
    if (Ctx->EpReady) {
        AudStreamReleaseDevice(Ctx);           // 重复启动：上一轮先收尾再重建（可重复调用）
        if (Ctx->EpWorkItem != NULL) {
            AudLogLine(AUD_LOG_ERROR, "endpoint: the endpoint work item %p of the previous start is still"
                       " running (waited %u ms), its lock and event cannot be set up again"
                       " -> STATUS_DEVICE_BUSY, device start fails", (PVOID)Ctx->EpWorkItem,
                       AUD_EP_IDLE_WAIT_MS);
            return STATUS_DEVICE_BUSY;
        }
    }
    KeInitializeMutex(&Ctx->EpApplyMutex, 0);
    KeInitializeSpinLock(&Ctx->EpLock);
    KeInitializeEvent(&Ctx->EpIdleEvent, NotificationEvent, TRUE);
    Ctx->EpPending = 0;
    Ctx->EpStopped = 0;
    Ctx->EpDirty = 0;
    // 电平报告与短时接收自检从头起算：新一轮启动后第一份报告写出判读，第一条有效状态做一次自检
    Ctx->EpLevelDirty = 0;
    Ctx->LevelLastVerdict = AUD_LEVEL_NONE;
    Ctx->LevelLastSerial = 0;
    Ctx->ProbeActive = FALSE;
    Ctx->ProbeHaveGeneration = FALSE;
    Ctx->ProbeGeneration = 0;
    // 清空上一会话留下的驱动间状态与格式通知去重标记：若本设备停用期间采集驱动已停用并消失，
    // 重新启动时 AudAudioIfStart 发出的查询不会收到应答，清零可避免沿用旧会话的 Valid = 1
    {
        KIRQL old;
        KeAcquireSpinLock(&Ctx->AudIfLock, &old);
        RtlZeroMemory(&Ctx->AudIfLast, sizeof(Ctx->AudIfLast));
        KeReleaseSpinLock(&Ctx->AudIfLock, old);
    }
    Ctx->EpFormatFs = 0;
    // 锁与事件已可用：此后的收尾都可以等待（工作项分配失败时事件保持置位，收尾不阻塞）
    Ctx->EpReady = TRUE;
    if (AudStreamIoObject == NULL) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: no driver object for the endpoint work item -> device start fails");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Ctx->EpWorkItem = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), AUD_STREAM_POOL_TAG);
    if (Ctx->EpWorkItem == NULL) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: the endpoint work item cannot be allocated (%u bytes)"
                   " -> device start fails", (ULONG)IoSizeofWorkItem());
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    IoInitializeWorkItem(AudStreamIoObject, Ctx->EpWorkItem);
    return STATUS_SUCCESS;
}

// ReleaseHardware：
// 1. 互斥体、锁与空闲事件没有初始化过（EpReady 为 FALSE：PrepareHardware 在这一步之前已失败，
//    框架照样调释放硬件）时直接返回：没有工作项，也没有可等的事件。设备上下文由框架清零，
//    清零的事件不是可等待的对象（等待会沿 NULL 的等待链表指针访问地址 0）；
// 2. 置停止标志：此后到达的状态不再排队；
// 3. 等工作项空闲，最多 AUD_EP_IDLE_WAIT_MS（例程只做短的应用与通知）。空闲时反初始化并释放
//    工作项；到时限仍在执行时写一行原因，工作项保留（例程返回前还会用它；它持有设备对象的
//    引用，设备上下文留到例程结束），下一次收尾或设备启动再收。
// 可重复调用。PASSIVE。
VOID AudStreamReleaseDevice(PAUD_DEVICE_CONTEXT Ctx)
{
    PIO_WORKITEM  item;
    LARGE_INTEGER timeout;
    NTSTATUS      st;
    KIRQL         old;

    PAGED_CODE();
    if (!Ctx->EpReady) {
        AudLogLine(AUD_LOG_INFO, "endpoint: release: the endpoint work item was not set up"
                   " (the device start failed before it), nothing to wait for or free");
        return;
    }
    KeAcquireSpinLock(&Ctx->EpLock, &old);
    Ctx->EpStopped = 1;
    KeReleaseSpinLock(&Ctx->EpLock, old);
    timeout.QuadPart = -(LONGLONG)AUD_EP_IDLE_WAIT_MS * 10000LL;
    st = KeWaitForSingleObject(&Ctx->EpIdleEvent, Executive, KernelMode, FALSE, &timeout);
    if (st != STATUS_SUCCESS) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: release: the endpoint work item %p is still running %u ms after"
                   " the stop (wait status 0x%08X); the work item is kept and the device context stays"
                   " until it ends", (PVOID)Ctx->EpWorkItem, AUD_EP_IDLE_WAIT_MS, st);
        return;
    }
    item = Ctx->EpWorkItem;
    Ctx->EpWorkItem = NULL;
    if (item != NULL) {
        IoUninitializeWorkItem(item);
        ExFreePoolWithTag(item, AUD_STREAM_POOL_TAG);
        AudLogLine(AUD_LOG_INFO, "endpoint: release: the endpoint work item is idle and freed");
    }
}

// ReleaseHardware 中停 I2S7 并解除三处映射（AudI2sHardwareRelease）的入口：持 EpApplyMutex 调用，
// 与模式应用（引擎回调与端点工作项都持同一个互斥体启停接收）互斥。原因：AudStreamReleaseDevice
// 等工作项超时后工作项仍可能正在运行，它此后进入模式应用会启动接收并访问寄存器；持互斥体解映射之后，
// 进入模式应用的一方先看到停止标志（工作项）或已解除的映射（AudI2sStartCommon 的检查），不访问
// 寄存器。
// 1. EpReady 为 FALSE（互斥体没有初始化过）时直接调用 AudI2sHardwareRelease：此时没有工作项与流；
// 2. 否则等互斥体，最多 AUD_EP_IDLE_WAIT_MS。取到后释放 I2S7 再放开；到时限仍被占用时写一行原因，
//    三处映射保留（不解除，占用方此后仍可访问），本次释放跳过 I2S7。
// PASSIVE。
VOID AudStreamReleaseI2s(PAUD_DEVICE_CONTEXT Ctx)
{
    LARGE_INTEGER timeout;
    NTSTATUS      st;

    PAGED_CODE();
    if (!Ctx->EpReady) {
        AudI2sHardwareRelease(Ctx);
        return;
    }
    timeout.QuadPart = -(LONGLONG)AUD_EP_IDLE_WAIT_MS * 10000LL;
    st = KeWaitForSingleObject(&Ctx->EpApplyMutex, Executive, KernelMode, FALSE, &timeout);
    if (st == STATUS_TIMEOUT) {
        AudLogLine(AUD_LOG_ERROR, "i2s: release: the stream mode lock is still held %u ms after the stop;"
                   " PMU1, CRU and the I2S7 window stay mapped (kept, not removed) so that the holder"
                   " does not access a removed mapping", AUD_EP_IDLE_WAIT_MS);
        return;
    }
    AudI2sHardwareRelease(Ctx);
    AudEpApplyUnlock(Ctx);
}

// =====================================================================================================================
// 端点工作项：状态变化后的格式变化通知与流模式切换
// =====================================================================================================================

// 排端点工作项的共用一步（持 EpLock 调用）：置 Flag 指向的待处理标志（EpDirty 或 EpLevelDirty）。
// 同一时刻至多一份在排队或执行，执行期间新置的标志由同一份继续处理（hrx_audio.c 的同一写法）。
// 回 0 = 本次要排队（调用方在锁外调 AudStreamQueueWorker）；1 = 已有一份在排队或执行，由它带完；
// 2 = 收尾已开始，不再排队、不置标志；3 = 没有工作项（PrepareHardware 失败），不置标志。
static int AudStreamMarkLocked(PAUD_DEVICE_CONTEXT Ctx, LONG *Flag)
{
    if (Ctx->EpStopped != 0) {
        return 2;
    }
    if (Ctx->EpWorkItem == NULL) {
        return 3;
    }
    *Flag = 1;
    if (Ctx->EpPending != 0) {
        return 1;
    }
    Ctx->EpPending = 1;
    KeClearEvent(&Ctx->EpIdleEvent);
    return 0;
}

// 排队（AudStreamMarkLocked 回 0 之后、锁外调用；<= DISPATCH_LEVEL）。排队前取设备对象的一份引用，
// 例程空闲时释放：收尾等待超时后设备随即被删除时，设备上下文仍留到例程结束（框架在最后一份引用
// 释放时才销毁对象的内存，见 wdfobject.h 中 WdfObjectReference 一组的说明）。
static VOID AudStreamQueueWorker(PAUD_DEVICE_CONTEXT Ctx)
{
    WdfObjectReference(Ctx->Device);           // 例程空闲时释放（AudStreamWorker 的最后一步）
    IoQueueWorkItemEx(Ctx->EpWorkItem, AudStreamWorker, DelayedWorkQueue, Ctx);
}

// 标状态待处理并排队工作项（驱动间状态有变化，AudAudioIfCallback 存完消息后调用；PrepareHardware
// 建成电路后再调一次）。ExNotifyCallback 的调用者 IRQL 上可调（采集驱动在 PASSIVE 的工作项里发出）。
// 回调在 AudStreamPrepareDevice 之后才登记，到达时 EpLock 已初始化。
VOID AudStreamNotifyStatus(PAUD_DEVICE_CONTEXT Ctx)
{
    KIRQL old;
    int   queue;

    KeAcquireSpinLock(&Ctx->EpLock, &old);
    queue = AudStreamMarkLocked(Ctx, &Ctx->EpDirty);
    KeReleaseSpinLock(&Ctx->EpLock, old);
    if (queue == 0) {
        AudStreamQueueWorker(Ctx);
    } else if (queue == 3) {
        AudLogRejectOnce(AUD_LOG_WARNING, "endpoint: no work item",
                         "endpoint: the endpoint work item is missing, the status is kept for the next"
                         " device start");
    }
}

// 录音流的 DPC 结算出一份电平报告之后调用（锁外，DISPATCH_LEVEL）：代号取最近收到的状态，报告放进
// 设备上下文并排端点工作项，由工作项写判读、发消息（DPC 里不写日志、不发消息）。工作项晚到时新报告
// 覆盖未发的旧报告，只发最新的一份。收尾已开始或没有工作项时丢弃。
static VOID AudStreamPostLevel(PAUD_DEVICE_CONTEXT Ctx, HRX_AUDIO_LEVEL_MSG *Msg, BOOLEAN Silence, ULONG Serial)
{
    KIRQL old;
    int   queue;

    KeAcquireSpinLock(&Ctx->AudIfLock, &old);
    Msg->Generation = Ctx->AudIfLast.Generation;
    KeReleaseSpinLock(&Ctx->AudIfLock, old);
    KeAcquireSpinLock(&Ctx->EpLock, &old);
    queue = AudStreamMarkLocked(Ctx, &Ctx->EpLevelDirty);
    if (queue == 0 || queue == 1) {
        Ctx->LevelMsg = *Msg;
        Ctx->LevelSilenceClock = Silence;
        Ctx->LevelSerial = Serial;
    }
    KeReleaseSpinLock(&Ctx->EpLock, old);
    if (queue == 0) {
        AudStreamQueueWorker(Ctx);
    }
}

// 工作项例程（PASSIVE_LEVEL 的系统工作线程）。每一轮先在 EpLock 内取走两个待处理标志，再按标志做：
//   - 状态（EpDirty）：格式列表跟随输入（AudCircuitFollowInput）；采样率不符时通知音频引擎重新协商；
//     将正在采集的流切到 DMA 或静音时钟；没有录音流在 DMA 或静音时钟时做一次短时接收自检
//     （AudStreamProbe）。插孔存在状态恒为已连接，不随 Valid 翻转，避免端点变为 DEVICE_STATE_UNPLUGGED
//     导致系统音频引擎关闭正在运行的录音流；
//   - 电平报告（EpLevelDirty）：写判读（只在判读变化时写行）并经回调对象发出（AudStreamLevelReport）。
// 收尾已开始（EpStopped）后不再改格式列表、不再自检、不再发报告。退出时"无待处理即清标志并置空闲
// 事件"在同一临界区内完成（hrx_audio.c 的同一写法：清 Pending 与置事件无时间窗，释放硬件等待才安全）；
// 出临界区后释放排队时取得的设备引用，此后不再访问设备上下文。
static VOID AudStreamWorker(PVOID IoObject, PVOID Context, PIO_WORKITEM IoWorkItem)
{
    PAUD_DEVICE_CONTEXT ctx = (PAUD_DEVICE_CONTEXT)Context;
    WDFDEVICE           device = ctx->Device;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(IoObject);
    UNREFERENCED_PARAMETER(IoWorkItem);
    for (;;) {
        HRX_AUDIO_MSG         last;
        HRX_AUDIO_LEVEL_MSG   level;
        PAUD_STREAM_CONTEXT   s;
        ULONG                 serial;
        ULONG                 levelSerial = 0;
        BOOLEAN               levelSilence = FALSE;
        BOOLEAN               mine = FALSE;    // 序号核对通过：s 仍是当前流（锁内核实，锁外不再读）
        ULONG                 streamFs = 0;
        BOOLEAN               streamRunning = FALSE;
        BOOLEAN               fmtNotify = FALSE;
        ULONG                 fmtFs = 0;
        LONG                  statusDirty;
        LONG                  levelDirty;
        LONG                  stopped;
        KIRQL                 old;
        int                   done;

        // 取走待处理标志、当前流与最近一次状态（EpLock 内嵌套 AudIfLock，两处顺序一致；流字段仅在
        // 锁内读取，锁外仅使用复制出的值，销毁后到达的旧工作项不读取已释放的流）
        RtlZeroMemory(&level, sizeof(level));
        KeAcquireSpinLock(&ctx->EpLock, &old);
        statusDirty = ctx->EpDirty;
        ctx->EpDirty = 0;
        levelDirty = ctx->EpLevelDirty;
        ctx->EpLevelDirty = 0;
        if (levelDirty != 0) {
            level = ctx->LevelMsg;
            levelSilence = ctx->LevelSilenceClock;
            levelSerial = ctx->LevelSerial;
        }
        stopped = ctx->EpStopped;
        s = ctx->EpStream;
        serial = ctx->EpStreamSerial;
        {
            KIRQL o2;
            KeAcquireSpinLock(&ctx->AudIfLock, &o2);
            last = ctx->AudIfLast;
            KeReleaseSpinLock(&ctx->AudIfLock, o2);
        }
        if (s != NULL && serial == s->Serial) {
            mine = TRUE;
            streamFs = s->Fs;
            streamRunning = s->Running;
        }
        KeReleaseSpinLock(&ctx->EpLock, old);

        if (statusDirty != 0) {
            // 格式列表跟随输入：Valid = 1 时列表只留输入的采样率，Valid = 0 时不动
            if (stopped == 0) {
                AudCircuitFollowInput(ctx, last.Valid, last.SampleRate);
            }
            // 格式变化：流正在运行且输入音频有效而采样率不同时，通知引擎重新协商（两个采样率均写入
            // 日志）；状态恢复一致或无效时清标记，下一次采样率不符仍会通知。格式列表跟随之后仍保留这一步
            // 作为最后的处理：保留这一做法，已在运行的流按旧格式建立，列表变化不改它
            {
                unsigned int reported = ctx->EpFormatFs;
                if (AudCalcFormatChangeStep(mine ? 1u : 0u, streamRunning ? 1u : 0u, streamFs,
                                            last.Valid, last.SampleRate, &reported) != 0u) {
                    fmtNotify = TRUE;
                    fmtFs = reported;
                }
                ctx->EpFormatFs = reported;
            }
            if (fmtNotify && ctx->HostPin != NULL) {
                AudLogLine(AUD_LOG_INFO, "endpoint: format change: stream %u Hz, input %u Hz -> the engine"
                           " is asked to renegotiate", streamFs, fmtFs);
                AcxPinNotifyDataFormatChange(ctx->HostPin);
            }
            // 流的模式应用（DMA 与静音的进出；序号在互斥体内再核对一次，销毁后到达的跳过）。
            // 收尾已开始（EpStopped）时同样跳过：释放硬件在同一个互斥体内解除 I2S7 的映射
            // （AudStreamReleaseI2s），互斥体内看到停止标志的工作项不再启动接收、不访问寄存器。
            if (mine) {
                AudEpApplyLock(ctx);
                KeAcquireSpinLock(&ctx->EpLock, &old);
                if (ctx->EpStopped == 0 && ctx->EpStream == s && ctx->EpStreamSerial == serial) {
                    KeReleaseSpinLock(&ctx->EpLock, old);
                    AudStreamApplyMode(s);
                } else {
                    KeReleaseSpinLock(&ctx->EpLock, old);
                }
                AudEpApplyUnlock(ctx);
            }
            // 没有录音流在收时，短时接收自检给出这一代状态的输入电平（同一代号只做一次）
            if (stopped == 0) {
                AudStreamProbe(ctx, &last);
            }
        }
        if (levelDirty != 0 && stopped == 0) {
            AudStreamLevelReport(ctx, &level, levelSilence, levelSerial);
        }

        // 收尾判定：没有新的待处理就清标志并置空闲事件（同一临界区，等待方看到事件置位后
        // 才释放工作项）
        KeAcquireSpinLock(&ctx->EpLock, &old);
        if (ctx->EpStopped != 0 || (ctx->EpDirty == 0 && ctx->EpLevelDirty == 0)) {
            ctx->EpPending = 0;
            KeSetEvent(&ctx->EpIdleEvent, IO_NO_INCREMENT, FALSE);
            done = 1;
        } else {
            done = 0;
        }
        KeReleaseSpinLock(&ctx->EpLock, old);
        if (done) {
            // 排队时取的引用（AudStreamNotifyStatus）；释放之后设备上下文可能随之销毁
            WdfObjectDereference(device);
            return;
        }
    }
}

// =====================================================================================================================
// 输入电平：报告的判读与发送、短时接收自检
// =====================================================================================================================

// 判读的英文说明（日志用；AUD_LEVEL_SILENCE_CLOCK 另写整行）
static PCSTR AudStreamLevelWhy(ULONG Verdict)
{
    switch (Verdict) {
    case AUD_LEVEL_RX_SILENT:     return "digital silence from the receiver (the I2S7 ring is all zero)";
    case AUD_LEVEL_DRIVER_ZEROED: return "the driver zeroed the data (ring nonzero, packets zero)";
    case AUD_LEVEL_SOUND:         return "sound";
    case AUD_LEVEL_NO_SAMPLES:    return "no samples (the DMA position did not advance)";
    default:                      return "no verdict";
    }
}

// 录音流的一份电平报告（端点工作项，PASSIVE）：判读（aud_calc.h 的 AudCalcLevelVerdict）与上一份不同
// 时写一行——"全零"与"有非零"之间的变化、进出静音时钟都会写，持续同一判读时每秒的报告只发不写；
// 换了流（序号不同）从"无结论"重新起算，新流的第一份报告总写一行。随后经回调对象发出
// （AudAudioIfSendLevel），采集驱动据它在连接结论里写明哪一侧为零。
static VOID AudStreamLevelReport(PAUD_DEVICE_CONTEXT Ctx, const HRX_AUDIO_LEVEL_MSG *Msg, BOOLEAN Silence,
                                 ULONG Serial)
{
    ULONG verdict;

    PAGED_CODE();
    verdict = AudCalcLevelVerdict(1u, Silence ? 1u : 0u, Msg->Samples, Msg->RingNonzero, Msg->AcxNonzero);
    if (Serial != Ctx->LevelLastSerial) {
        Ctx->LevelLastSerial = Serial;
        Ctx->LevelLastVerdict = AUD_LEVEL_NONE;
    }
    if (verdict != Ctx->LevelLastVerdict) {
        Ctx->LevelLastVerdict = verdict;
        if (verdict == AUD_LEVEL_SILENCE_CLOCK) {
            AudLogLine(AUD_LOG_INFO, "stream: level: the last %u ms: silence clock at %u Hz, packets to ACX are"
                       " zeros written by the driver (no I2S7 ring was read)", Msg->Ms, Msg->SampleRate);
        } else {
            AudLogLine(AUD_LOG_INFO, "stream: level: the last %u ms: i2s7 ring nonzero %u of %u (peak %u),"
                       " packets to ACX nonzero %u of %u (peak %u) -> %s", Msg->Ms, Msg->RingNonzero,
                       Msg->Samples, Msg->RingPeak, Msg->AcxNonzero, Msg->Samples, Msg->AcxPeak,
                       AudStreamLevelWhy(verdict));
        }
    }
    AudAudioIfSendLevel(Ctx, Msg);
}

// 释放自检的缓冲：只在 I2S 一侧确认不再以它为 DMA 目的时释放；否则写一行原因并保留（PL330 可能仍在写
// 这几页，释放后会写坏别人的内存；与流销毁释放 DMA 环同一判定）。PASSIVE。
static VOID AudStreamProbeFree(PAUD_DEVICE_CONTEXT Ctx, PVOID Buffer)
{
    BOOLEAN inUse;
    KIRQL   old;

    KeAcquireSpinLock(&Ctx->I2sLock, &old);
    inUse = (Ctx->I2sRunning && Ctx->DmaBuffer == Buffer) ? TRUE : FALSE;
    KeReleaseSpinLock(&Ctx->I2sLock, old);
    if (inUse) {
        AudLogLine(AUD_LOG_ERROR, "i2s: probe: the %u-byte buffer %p is still the receive target (i2s running,"
                   " channel %p); it is kept, not freed", AUD_PROBE_BUFFER_BYTES, Buffer, (PVOID)Ctx->DmaChannel);
        return;
    }
    MmFreeContiguousMemory(Buffer);
}

// 短时接收自检（端点工作项在状态处理之后调用，PASSIVE）。没有录音流时 DMA 环里没有样本，电平报告
// 无从统计；信号源接入后又常常没有应用在录音，这时连接结论仍要写明输入是不是全零。做法：
// 1. 条件：最近一次状态 Valid = 1，且代号与上一次自检时不同（同一代号只试一次，失败也不重试）；
// 2. 锁外分配 AUD_PROBE_BUFFER_BYTES 的缓冲（4 GB 以下、物理连续、不可缓存，PL330 用 32 位地址）；
// 3. 持 EpApplyMutex：收尾已开始或有录音流在 DMA 或静音时钟模式时不做（流自己的电平报告覆盖输入）；
//    否则以自检的缓冲开始接收（AudI2sStartOwned：缓冲归自检，停止时不释放），读起始写位置，置
//    ProbeActive，放开互斥体；
// 4. 等 AUD_PROBE_RUN_MS。期间录音流要开 DMA 时，模式应用（持同一互斥体）先停自检的接收、清
//    ProbeActive，再正常开流——自检让路；
// 5. 再持互斥体：ProbeActive 仍在则读结束写位置并停接收；已被清掉（让路）则什么也不统计；
// 6. 统计起止写位置之间 DMA 写进缓冲的样本（按缓冲回绕），写一行 "i2s: probe: …"，收尾没有开始时
//    发一份 Source = PROBE 的电平报告（交给 ACX 的两项为 0，Ms 取两次读写位置之间的 QPC 毫秒数）。
static VOID AudStreamProbe(PAUD_DEVICE_CONTEXT Ctx, const HRX_AUDIO_MSG *Last)
{
    PAUD_STREAM_CONTEXT s;
    PHYSICAL_ADDRESS    highest;
    PHYSICAL_ADDRESS    zero = { 0 };
    PHYSICAL_ADDRESS    phys;
    LARGE_INTEGER       freq;
    LARGE_INTEGER       q0;
    LARGE_INTEGER       q1;
    LARGE_INTEGER       wait;
    HRX_AUDIO_LEVEL_MSG msg;
    PUCHAR              buffer;
    ULONG               pos0 = 0;
    ULONG               pos1 = 0;
    ULONG               elapsedMs;
    unsigned int        nonzero = 0;
    unsigned int        peak = 0;
    unsigned int        samples = 0;
    unsigned int        advance;
    unsigned int        first;
    UCHAR               streamMode = AUD_STREAM_MODE_OFF;
    BOOLEAN             measured = FALSE;
    BOOLEAN             gotPos = FALSE;
    LONG                stopped;
    NTSTATUS            st;
    KIRQL               old;

    PAGED_CODE();
    if (Last->Valid == 0u) {
        return;
    }
    if (Ctx->ProbeHaveGeneration && Ctx->ProbeGeneration == Last->Generation) {
        return;
    }
    Ctx->ProbeHaveGeneration = TRUE;
    Ctx->ProbeGeneration = Last->Generation;

    highest.QuadPart = 0xFFFFFFFFULL;
    buffer = (PUCHAR)MmAllocateContiguousNodeMemory(AUD_PROBE_BUFFER_BYTES, zero, highest, zero,
                                                    PAGE_READWRITE | PAGE_NOCACHE, MM_ANY_NODE_OK);
    if (buffer == NULL) {
        AudLogRejectOnce(AUD_LOG_WARNING, "i2s: probe buffer",
                         "i2s: probe: the %u-byte buffer cannot be allocated (below 4 GB, contiguous, non-cached;"
                         " generation %u) -> no probe for this generation", AUD_PROBE_BUFFER_BYTES, Last->Generation);
        return;
    }
    RtlZeroMemory(buffer, AUD_PROBE_BUFFER_BYTES);
    phys = MmGetPhysicalAddress(buffer);

    AudEpApplyLock(Ctx);
    KeAcquireSpinLock(&Ctx->EpLock, &old);
    stopped = Ctx->EpStopped;
    s = Ctx->EpStream;
    KeReleaseSpinLock(&Ctx->EpLock, old);
    // 持 EpApplyMutex：流销毁先取同一互斥体再摘除，此间 s 不会释放；模式只在互斥体内改写
    if (s != NULL) {
        streamMode = s->Mode;
    }
    if (stopped != 0 || streamMode != AUD_STREAM_MODE_OFF) {
        AudEpApplyUnlock(Ctx);
        if (stopped == 0) {
            AudLogLine(AUD_LOG_INFO, "i2s: probe: skipped for generation %u, the recording stream is in mode %u"
                       " (its own level report covers the input)", Last->Generation, (unsigned)streamMode);
        }
        MmFreeContiguousMemory(buffer);
        return;
    }
    st = AudI2sStartOwned(Ctx, buffer, phys.LowPart, AUD_PROBE_BUFFER_BYTES, AUD_PROBE_PERIOD_BYTES);
    if (!NT_SUCCESS(st)) {
        AudEpApplyUnlock(Ctx);
        AudLogLine(AUD_LOG_WARNING, "i2s: probe: receive start failed (status 0x%08X, generation %u, fs %u,"
                   " buffer %u bytes, period %u bytes) -> no probe report", st, Last->Generation,
                   Last->SampleRate, AUD_PROBE_BUFFER_BYTES, AUD_PROBE_PERIOD_BYTES);
        AudStreamProbeFree(Ctx, buffer);
        return;
    }
    if (!AudI2sWritePosition(Ctx, &pos0) || pos0 >= AUD_PROBE_BUFFER_BYTES) {
        pos0 = 0;
    }
    q0 = KeQueryPerformanceCounter(&freq);
    Ctx->ProbeActive = TRUE;
    AudEpApplyUnlock(Ctx);

    wait.QuadPart = -(LONGLONG)AUD_PROBE_RUN_MS * 10000LL;
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &wait);

    AudEpApplyLock(Ctx);
    q1 = KeQueryPerformanceCounter(NULL);
    if (Ctx->ProbeActive) {
        gotPos = AudI2sWritePosition(Ctx, &pos1);
        (VOID)AudI2sStop(Ctx);
        Ctx->ProbeActive = FALSE;
        measured = TRUE;
    }
    AudEpApplyUnlock(Ctx);
    elapsedMs = (freq.QuadPart != 0) ? (ULONG)((q1.QuadPart - q0.QuadPart) * 1000LL / freq.QuadPart) : 0u;
    if (!measured) {
        AudStreamProbeFree(Ctx, buffer);      // 让路：录音流的模式应用已停接收并写过一行
        return;
    }
    // 起止写位置之间的样本（只取整帧；两次读位置之间 DMA 写进的字节按缓冲回绕计）
    if (gotPos && pos1 < AUD_PROBE_BUFFER_BYTES) {
        pos0 -= pos0 % 4u;
        pos1 -= pos1 % 4u;
        advance = AudCalcRingDelta(pos1, pos0, AUD_PROBE_BUFFER_BYTES);
        first = AUD_PROBE_BUFFER_BYTES - pos0;
        if (first > advance) {
            first = advance;
        }
        AudCalcLevelScan(buffer + pos0, first, &nonzero, &peak, &samples);
        if (advance > first) {
            AudCalcLevelScan(buffer, advance - first, &nonzero, &peak, &samples);
        }
    }
    AudLogLine(AUD_LOG_INFO, "i2s: probe: %u ms at %u Hz: ring nonzero %u of %u (peak %u)", elapsedMs,
               Last->SampleRate, nonzero, samples, peak);
    AudStreamProbeFree(Ctx, buffer);

    KeAcquireSpinLock(&Ctx->EpLock, &old);
    stopped = Ctx->EpStopped;
    KeReleaseSpinLock(&Ctx->EpLock, old);
    if (stopped == 0) {
        RtlZeroMemory(&msg, sizeof(msg));
        msg.Size = HRX_AUDIO_LEVEL_BYTES;
        msg.Version = HRX_AUDIO_MSG_VERSION;
        msg.Type = HRX_AUDIO_MSG_TYPE_LEVEL;
        msg.Generation = Last->Generation;
        msg.SampleRate = Last->SampleRate;
        msg.Source = HRX_AUDIO_LEVEL_SRC_PROBE;
        msg.Samples = samples;
        msg.RingNonzero = nonzero;
        msg.RingPeak = peak;
        msg.Ms = elapsedMs;
        AudAudioIfSendLevel(Ctx, &msg);
    }
}

// RxSelfTest 调试开关的自测：持 EpApplyMutex 进行，与短时接收自检和录音流的启停互斥（I2S7 与 DMA 只有
// 一套，AudI2sStartCommon 的"已运行"判定不是原子的，两方同时开始会重复配置）。PASSIVE。
VOID AudStreamSelfTest(PAUD_DEVICE_CONTEXT Ctx)
{
    PAGED_CODE();
    if (!Ctx->RxSelfTest || !Ctx->EpReady) {
        return;
    }
    AudEpApplyLock(Ctx);
    AudI2sSelfTest(Ctx);
    AudEpApplyUnlock(Ctx);
}

// =====================================================================================================================
// 模式的应用（DMA 与静音时钟的进出）
// =====================================================================================================================

// 包缓冲已分配且完整（持 CountersLock 或在发布前后的单线程路径上调用）。
static BOOLEAN AudStreamPacketsReady(const AUD_STREAM_CONTEXT *S)
{
    return (S->PacketCount != 0u && S->PacketBytes != 0u && S->PacketBuf[0] != NULL &&
            (S->PacketCount == 1u || S->PacketBuf[1] != NULL)) ? TRUE : FALSE;
}

// 向包缓冲写入从流偏移 MBytes 起的 Bytes 字节（持 CountersLock 调用）：Src 非 NULL 时取 DMA 环
// 上从 SrcOffset 起的字节（按环回绕），为 NULL 时写零。分段与积压的封顶见 AudCalcPacketRingPlan。
// 有源时每段统计两次输入电平（aud_calc.h 的 AudCalcLevelScan，累加进流的统计窗口）：复制之前数 DMA 环上
// 这一段的原始样本，复制之后数写进包缓冲（交给 ACX）的同一段；两处分开计，静音时据此判断哪一侧为零。
// 分段的偏移与长度都是整帧（流位置、包大小与环长都是帧长的倍数），满足统计按 4 字节对齐读的要求。
static VOID AudStreamWritePackets(PAUD_STREAM_CONTEXT S, const UCHAR *Src, ULONG SrcOffset, ULONG Bytes)
{
    AUD_RING_SEG seg[AUD_RING_SEG_MAX];
    unsigned int acxSamples = 0;               // 与环一侧的样本数相同，只为满足统计函数的出参
    ULONG        n;
    ULONG        i;

    n = AudCalcPacketRingPlan(S->PacketBytes, S->PacketCount, S->MBytes,
                              (Src != NULL) ? AUD_DMA_RING_BYTES : 0u, SrcOffset, Bytes, seg);
    for (i = 0; i < n; i++) {
        PUCHAR dst = S->PacketBuf[seg[i].Slot] + seg[i].SlotOffset + ((seg[i].Slot == 0u) ? S->FirstPacketOffset : 0u);
        if (Src != NULL) {
            AudCalcLevelScan(Src + seg[i].SrcOffset, seg[i].Bytes, &S->LvRingNonzero, &S->LvRingPeak, &S->LvSamples);
            RtlCopyMemory(dst, Src + seg[i].SrcOffset, seg[i].Bytes);
            AudCalcLevelScan(dst, seg[i].Bytes, &S->LvAcxNonzero, &S->LvAcxPeak, &acxSamples);
        } else {
            RtlZeroMemory(dst, seg[i].Bytes);
        }
    }
}

// 清输入电平的统计窗口（持 CountersLock 或在流进入某一模式的同一临界区内调用）。
static VOID AudStreamLevelReset(PAUD_STREAM_CONTEXT S)
{
    S->LvBytes = 0;
    S->LvSamples = 0;
    S->LvRingNonzero = 0;
    S->LvRingPeak = 0;
    S->LvAcxNonzero = 0;
    S->LvAcxPeak = 0;
}

// 统计窗口满 1 秒（AudCalcLevelWindowDue）就结算（持 CountersLock 调用）：填一份录音流的电平报告并清
// 窗口，回 TRUE；未满回 FALSE。代号由 AudStreamPostLevel 在锁外补上。静音时钟的窗口没有读 DMA 环：
// 样本数与环一侧记 0；交给 ACX 的是驱动写的零，包缓冲一侧同样为 0；Silence 随报告交给工作项写明。
static BOOLEAN AudStreamLevelTake(PAUD_STREAM_CONTEXT S, BOOLEAN Silence, HRX_AUDIO_LEVEL_MSG *Msg)
{
    if (!AudCalcLevelWindowDue(S->LvBytes, S->Fs, S->BytesPerFrame)) {
        return FALSE;
    }
    RtlZeroMemory(Msg, sizeof(*Msg));
    Msg->Size = HRX_AUDIO_LEVEL_BYTES;
    Msg->Version = HRX_AUDIO_MSG_VERSION;
    Msg->Type = HRX_AUDIO_MSG_TYPE_LEVEL;
    Msg->SampleRate = S->Fs;
    Msg->Source = HRX_AUDIO_LEVEL_SRC_STREAM;
    if (!Silence) {
        Msg->Samples = S->LvSamples;
        Msg->RingNonzero = S->LvRingNonzero;
        Msg->RingPeak = S->LvRingPeak;
        Msg->AcxNonzero = S->LvAcxNonzero;
        Msg->AcxPeak = S->LvAcxPeak;
    }
    Msg->Ms = AudCalcLevelWindowMs(S->LvBytes, S->Fs, S->BytesPerFrame);
    AudStreamLevelReset(S);
    return TRUE;
}

// 应用当前应有的模式（持 EpApplyMutex 调用）：引擎已 Run 且 Prepared、回调消息 Valid 且
// 采样率与流一致 → DMA；引擎已 Run 但 Valid 为 0 或采样率不同 → 静音时钟；未 Run 或已
// 释放 → 停（"录音端点"一节的运行中状态表）。切换不改 MBytes：进入 DMA 时从当时的 DMA 写
// 位置起算，进入静音时从当时的 MBytes 起算；从停止进入运行时，下一包的开始时刻取当时。
static VOID AudStreamApplyMode(PAUD_STREAM_CONTEXT S)
{
    PAUD_DEVICE_CONTEXT ctx = S->DevCtx;
    HRX_AUDIO_MSG       last;
    UCHAR               desired;
    UCHAR               prev;
    LARGE_INTEGER       now;
    KIRQL               old;

    {
        KIRQL o2;
        KeAcquireSpinLock(&ctx->AudIfLock, &o2);
        last = ctx->AudIfLast;
        KeReleaseSpinLock(&ctx->AudIfLock, o2);
    }
    desired = (UCHAR)AudCalcDesiredStreamMode(S->Running ? 1u : 0u, S->Prepared ? 1u : 0u,
                                              S->Fs, last.Valid, last.SampleRate);
    // 包还没分配（引擎在缓冲分配之前就 Run 的异常次序）：没有地方写数据，流保持停
    if (desired != AUD_STREAM_MODE_OFF && !AudStreamPacketsReady(S)) {
        AudLogRejectOnce(AUD_LOG_WARNING, "stream: run before allocate",
                         "stream: run arrives before the packets are allocated (packet count %u, %u bytes,"
                         " buffers %p %p, wanted mode %u), the stream stays idle until the packets are allocated",
                         S->PacketCount, S->PacketBytes, (PVOID)S->PacketBuf[0], (PVOID)S->PacketBuf[1],
                         (unsigned)desired);
        desired = AUD_STREAM_MODE_OFF;
    }
    // DMA 缓冲在 PrepareHardware 分配，Prepared 为 TRUE 时必然已有；缺失时按静音时钟继续
    if (desired == AUD_STREAM_MODE_DMA && S->DmaRing == NULL) {
        AudLogRejectOnce(AUD_LOG_WARNING, "stream: dma ring missing",
                         "stream: the dma ring is not allocated (prepared %u, fs %u) -> silence clock instead of dma",
                         (unsigned)S->Prepared, S->Fs);
        desired = AUD_STREAM_MODE_SILENCE;
    }
    prev = S->Mode;
    if (prev == desired) {
        return;
    }

    // 先在锁内置为停：此后的 DPC 核对 Mode 后不再写包缓冲与计数
    KeAcquireSpinLock(&S->CountersLock, &old);
    S->Mode = AUD_STREAM_MODE_OFF;
    KeReleaseSpinLock(&S->CountersLock, old);
    // 离开 DMA：先摘周期回调（之后的 DPC 不再进入流一侧）再停接收；自有缓冲不释放
    if (prev == AUD_STREAM_MODE_DMA) {
        AudI2sSetNotify(ctx, NULL, NULL);
        (VOID)AudI2sStop(ctx);
    }
    // 离开静音：停计时器（ExCancelTimer 不等在途的回调；回调在 CountersLock 内核对 Mode，
    // 上面已置为停，它不再写包缓冲）
    if (S->TimerOn) {
        (VOID)ExCancelTimer(S->SilenceTimer, NULL);
        S->TimerOn = FALSE;
    }

    if (desired == AUD_STREAM_MODE_DMA) {
        NTSTATUS st;
        ULONG    initPos = 0;

        // 短时接收自检正在接收：自检让路——停它的接收（缓冲归自检，停止不释放，自检回来后自己释放）、
        // 清 ProbeActive，录音流正常开 DMA（I2S7 与 DMA 只有一套）
        if (ctx->ProbeActive) {
            (VOID)AudI2sStop(ctx);
            ctx->ProbeActive = FALSE;
            AudLogLine(AUD_LOG_INFO, "i2s: probe: stopped early, the recording stream (fs %u) takes the receiver",
                       S->Fs);
        }
        RtlZeroMemory(S->DmaRing, AUD_DMA_RING_BYTES);
        st = AudI2sStartOwned(ctx, S->DmaRing, S->DmaRingPhysLow, AUD_DMA_RING_BYTES, AUD_DMA_PERIOD_BYTES);
        if (NT_SUCCESS(st)) {
            // 起点取启动后当时的写位置（启动等待期间写入的字节不计入流），按整帧对齐
            if (!AudI2sWritePosition(ctx, &initPos) || initPos >= AUD_DMA_RING_BYTES) {
                initPos = 0;
            }
            initPos -= initPos % S->BytesPerFrame;
            now = KeQueryPerformanceCounter(NULL);
            KeAcquireSpinLock(&S->CountersLock, &old);
            S->LastPos = initPos;
            if (prev == AUD_STREAM_MODE_OFF) {
                S->PrevQpc = now;
            }
            AudStreamLevelReset(S);            // 每个统计窗口只含一种模式：上一模式没满的窗口丢弃
            S->Mode = AUD_STREAM_MODE_DMA;
            KeReleaseSpinLock(&S->CountersLock, old);
            AudI2sSetNotify(ctx, AudStreamDmaTick, S);
            AudLogLine(AUD_LOG_INFO, "stream: mode: dma started (fs %u, dma ring %u bytes, period %u bytes,"
                       " start position %u, stream at %I64u bytes, %u packet(s) of %u bytes, valid %u, input fs %u)",
                       S->Fs, AUD_DMA_RING_BYTES, AUD_DMA_PERIOD_BYTES, initPos, S->MBytes, S->PacketCount,
                       S->PacketBytes, last.Valid, last.SampleRate);
            return;
        }
        // DMA 启动失败：写出行内原因（状态与缓冲几何），转静音时钟，流不报错
        AudLogLine(AUD_LOG_WARNING, "stream: dma start failed (status 0x%08X, dma ring %u bytes, period"
                   " %u bytes) -> the silence clock keeps the stream going", st, AUD_DMA_RING_BYTES,
                   AUD_DMA_PERIOD_BYTES);
        desired = AUD_STREAM_MODE_SILENCE;
    }
    if (desired == AUD_STREAM_MODE_SILENCE) {
        LONGLONG      periodHns;
        ULONG         timerMs;

        now = KeQueryPerformanceCounter(NULL);
        KeAcquireSpinLock(&S->CountersLock, &old);
        S->SilenceStartQpc = now;
        S->SilenceBaseBytes = S->MBytes;
        if (prev == AUD_STREAM_MODE_OFF) {
            S->PrevQpc = now;
        }
        AudStreamLevelReset(S);
        S->Mode = AUD_STREAM_MODE_SILENCE;
        KeReleaseSpinLock(&S->CountersLock, old);
        timerMs = AudCalcSilenceTimerMs(AudCalcPeriodHns(S->PacketBytes, S->BytesPerFrame, S->Fs), S->PacketCount);
        // 高分辨率计时器：首次在一个周期后到期（负值为相对时间），之后按同一周期触发
        periodHns = (LONGLONG)timerMs * 10000LL;
        (VOID)ExSetTimer(S->SilenceTimer, -periodHns, periodHns, NULL);
        S->TimerOn = TRUE;
        AudLogLine(AUD_LOG_INFO, "stream: mode: silence clock started (fs %u, %u packet(s) of %u bytes, timer %u ms,"
                   " stream at %I64u bytes, valid %u, input fs %u)", S->Fs, S->PacketCount, S->PacketBytes,
                   timerMs, S->SilenceBaseBytes, last.Valid, last.SampleRate);
    } else {
        AudLogLine(AUD_LOG_INFO, "stream: mode: off (paused or released; stream at %I64u bytes, %I64u packets completed)",
                   S->MBytes, S->CompletedPackets);
    }
}

// =====================================================================================================================
// 两个 DPC 与包完成
// =====================================================================================================================

// 把累计字节数里已写满的包逐个通知引擎（一个包一个完成通知；一轮至多补发
// AUD_STREAM_MAX_NOTIFY_BATCH 个，余下的由下一轮继续）。完成计数落后、旧包的包槽已被新数据
// 覆盖时先跳到仍完整的最新包（AudCalcCatchUpPackets），跳过的包数写一行原因（同一原因只写第一次）。
// 通知的 QPC 取当前时刻（DDI 页：越接近完成越好）。GetCapturePacket 的开始时刻：本批第一个包
// 取上一次通知的时刻 PrevQpc，其后的包（含跳过的包）每个再加一个包时长（AudCalcPacketStartQpc），
// 同一批的后续包不取本次时刻（那是它的完成时刻，晚了一个包）；本批通知之后 PrevQpc 取本次时刻。
// 模式为停或包缓冲已摘除时不通知。
static VOID AudStreamCompleteReady(PAUD_STREAM_CONTEXT S)
{
    ULONGLONG     pkt[AUD_STREAM_MAX_NOTIFY_BATCH];
    LARGE_INTEGER qpc;
    ULONGLONG     skipped = 0;
    ULONGLONG     doneAfter = 0;
    ULONGLONG     periodHns;
    KIRQL         old;
    ULONG         n = 0;
    ULONG         i;

    qpc = KeQueryPerformanceCounter(NULL);
    KeAcquireSpinLock(&S->CountersLock, &old);
    if (S->Mode == AUD_STREAM_MODE_OFF || !AudStreamPacketsReady(S)) {
        KeReleaseSpinLock(&S->CountersLock, old);
        return;
    }
    skipped = AudCalcCatchUpPackets(S->MBytes, S->PacketBytes, S->PacketCount, &S->CompletedPackets,
                                    &S->CompletedBytes);
    doneAfter = S->CompletedPackets;
    periodHns = AudCalcPeriodHns(S->PacketBytes, S->BytesPerFrame, S->Fs);
    while (n < AUD_STREAM_MAX_NOTIFY_BATCH && S->MBytes - S->CompletedBytes >= S->PacketBytes) {
        S->CompletedBytes += S->PacketBytes;
        pkt[n] = S->CompletedPackets;
        S->CompletedPackets++;
        S->LastQpcStart.QuadPart = (LONGLONG)AudCalcPacketStartQpc((ULONGLONG)S->PrevQpc.QuadPart, skipped + n,
                                                                   periodHns, (ULONGLONG)S->QpcFreq.QuadPart,
                                                                   (ULONGLONG)qpc.QuadPart);
        n++;
    }
    if (n != 0u || skipped != 0u) {
        S->PrevQpc = qpc;
    }
    KeReleaseSpinLock(&S->CountersLock, old);
    if (skipped != 0u) {
        AudLogRejectOnce(AUD_LOG_WARNING, "stream: packets overwritten",
                         "stream: %I64u completed packet(s) were overwritten before the engine took them (packet %u bytes,"
                         " %u packet(s)); notifications resume at packet %I64u", skipped, S->PacketBytes, S->PacketCount,
                         doneAfter);
    }
    for (i = 0; i < n; i++) {
        (VOID)AcxRtStreamNotifyPacketComplete(S->Stream, pkt[i], qpc.QuadPart);
    }
}

// pl330dma 的周期通知（DISPATCH_LEVEL，aud_i2s.c 转发）：读 DMA 写位置，把环上从上次位置到
// 当前位置的字节复制进包缓冲、记进累计（复制时两处统计输入电平），再补发完成通知。统计窗口满 1 秒
// 时结算一份报告，锁外交给端点工作项（DPC 里只累加与比较，不写日志）。模式已切走（切换与本次交叠）
// 或包缓冲已摘除时丢弃这一次。
static VOID AudStreamDmaTick(PVOID Context)
{
    PAUD_STREAM_CONTEXT s = (PAUD_STREAM_CONTEXT)Context;
    HRX_AUDIO_LEVEL_MSG rep = { 0 };       // 只在结算时填写；清零避免编译器判"可能未初始化"
    BOOLEAN             settle = FALSE;
    ULONG               serial = 0;
    ULONG               pos = 0;
    ULONG               delta;
    KIRQL               old;

    if (s == NULL) {
        return;
    }
    if (!AudI2sWritePosition(s->DevCtx, &pos) || pos >= AUD_DMA_RING_BYTES) {
        return;
    }
    KeAcquireSpinLock(&s->CountersLock, &old);
    if (s->Mode != AUD_STREAM_MODE_DMA || !AudStreamPacketsReady(s) || s->DmaRing == NULL ||
        s->BytesPerFrame == 0u) {
        KeReleaseSpinLock(&s->CountersLock, old);
        return;
    }
    pos -= pos % s->BytesPerFrame;             // 只交整帧：MBytes 始终是帧长的倍数
    delta = AudCalcRingDelta(pos, s->LastPos, AUD_DMA_RING_BYTES);
    if (delta != 0u) {
        AudStreamWritePackets(s, (const UCHAR *)s->DmaRing, s->LastPos, delta);
        s->LastPos = pos;
        s->MBytes += delta;
        s->LvBytes += delta;
        settle = AudStreamLevelTake(s, FALSE, &rep);
        serial = s->Serial;
    }
    KeReleaseSpinLock(&s->CountersLock, old);
    if (settle && s->DevCtx != NULL) {
        AudStreamPostLevel(s->DevCtx, &rep, FALSE, serial);
    }
    AudStreamCompleteReady(s);
}

// 静音时钟（高分辨率计时器的回调，DISPATCH_LEVEL）：按 QPC 算出应有的累计字节数，向包缓冲写零
// 补到该位置，再补发完成通知。积压超过包缓冲容量时只写最后一圈（更早的零与位置一起跳过）。
// 流前进的字节同样记进电平统计窗口，满 1 秒结算一份标明静音时钟的报告（交给 ACX 的是驱动写的零）。
static VOID AudStreamSilenceTick(PEX_TIMER Timer, PVOID Context)
{
    PAUD_STREAM_CONTEXT s = (PAUD_STREAM_CONTEXT)Context;
    HRX_AUDIO_LEVEL_MSG rep = { 0 };       // 只在结算时填写；清零避免编译器判"可能未初始化"
    BOOLEAN             settle = FALSE;
    ULONG               serial = 0;
    LARGE_INTEGER       now;
    ULONGLONG           target;
    ULONGLONG           delta;
    ULONGLONG           total;
    KIRQL               old;

    UNREFERENCED_PARAMETER(Timer);
    if (s == NULL) {
        return;
    }
    now = KeQueryPerformanceCounter(NULL);
    KeAcquireSpinLock(&s->CountersLock, &old);
    if (s->Mode != AUD_STREAM_MODE_SILENCE || !AudStreamPacketsReady(s)) {
        KeReleaseSpinLock(&s->CountersLock, old);
        return;
    }
    target = AudCalcSilenceTargetBytes(s->SilenceBaseBytes,
                                       (ULONGLONG)(now.QuadPart - s->SilenceStartQpc.QuadPart),
                                       (ULONGLONG)s->QpcFreq.QuadPart, s->Fs, s->BytesPerFrame);
    if (target > s->MBytes) {
        delta = target - s->MBytes;
        s->LvBytes += delta;
        total = (ULONGLONG)s->PacketBytes * s->PacketCount;
        if (delta > total) {
            s->MBytes += delta - total;        // 只写最后一圈；位置照样推进到目标
            delta = total;
        }
        AudStreamWritePackets(s, NULL, 0, (ULONG)delta);
        s->MBytes += delta;
        settle = AudStreamLevelTake(s, TRUE, &rep);
        serial = s->Serial;
    }
    KeReleaseSpinLock(&s->CountersLock, old);
    if (settle && s->DevCtx != NULL) {
        AudStreamPostLevel(s->DevCtx, &rep, TRUE, serial);
    }
    AudStreamCompleteReady(s);
}

// =====================================================================================================================
// 包的建立与释放（AllocateRtPackets / FreeRtPackets）
// =====================================================================================================================

// 释放一组包缓冲：每块的 MDL 与内存，再释放描述符数组（数组可为 NULL）。PASSIVE。
static VOID AudStreamFreePacketSet(PACX_RTPACKET Packets, PUCHAR *Bufs, PMDL *Mdls, ULONG Count)
{
    ULONG i;

    for (i = 0; i < Count && i < AUD_CALC_MAX_PACKETS; i++) {
        if (Mdls[i] != NULL) {
            IoFreeMdl(Mdls[i]);
        }
        if (Bufs[i] != NULL) {
            ExFreePoolWithTag(Bufs[i], AUD_STREAM_POOL_TAG);
        }
    }
    if (Packets != NULL) {
        ExFreePoolWithTag(Packets, AUD_STREAM_POOL_TAG);
    }
}

// 摘除并释放本流记录的一组包（FreeRtPackets、重复分配与流销毁共用）。框架不保证
// FreeRtPackets 与 ReleaseHardware 的先后（acx-streaming.md），流仍在运行时先停：持 EpApplyMutex
// 清运行标志并应用模式（停 DMA 与静音计时器）。摘除在 CountersLock 内进行，DPC 在同一把锁内核对
// 包缓冲后才写入，摘除之后不再有 DPC 访问这组内存，锁外释放。Ctx 为 NULL（流尚未登记进设备）
// 时只摘除与释放。PASSIVE。
static VOID AudStreamFreePacketMemory(PAUD_STREAM_CONTEXT S)
{
    PAUD_DEVICE_CONTEXT ctx = S->DevCtx;
    PACX_RTPACKET       packets;
    PUCHAR              bufs[AUD_CALC_MAX_PACKETS];
    PMDL                mdls[AUD_CALC_MAX_PACKETS];
    ULONG               count;
    ULONG               i;
    KIRQL               old;

    if (ctx != NULL) {
        AudEpApplyLock(ctx);
        if (S->Mode != AUD_STREAM_MODE_OFF) {
            AudLogLine(AUD_LOG_WARNING, "stream: free packets while the stream is in mode %u (fs %u):"
                       " the stream is stopped first", (unsigned)S->Mode, S->Fs);
            S->Running = FALSE;
            AudStreamApplyMode(S);
        }
    }
    KeAcquireSpinLock(&S->CountersLock, &old);
    packets = S->Packets;
    count = S->PacketCount;
    for (i = 0; i < AUD_CALC_MAX_PACKETS; i++) {
        bufs[i] = S->PacketBuf[i];
        mdls[i] = S->PacketMdl[i];
        S->PacketBuf[i] = NULL;
        S->PacketMdl[i] = NULL;
    }
    S->Packets = NULL;
    S->PacketCount = 0;
    S->PacketBytes = 0;
    S->PacketAllocBytes = 0;
    S->FirstPacketOffset = 0;
    KeReleaseSpinLock(&S->CountersLock, old);
    if (ctx != NULL) {
        AudEpApplyUnlock(ctx);
    }
    if (packets != NULL || count != 0u) {
        AudStreamFreePacketSet(packets, bufs, mdls, AUD_CALC_MAX_PACKETS);
        AudLogLine(AUD_LOG_INFO, "stream: packets freed (%u packet(s), fs %u)", count, S->Fs);
    }
}

// 包几何不合格的原因（日志用）
static PCSTR AudStreamPacketWhy(ULONG Why)
{
    switch (Why) {
    case AUD_PKT_BAD_COUNT:   return "packet count is not 1 or 2";
    case AUD_PKT_BAD_FRAME:   return "the stream has no frame size";
    case AUD_PKT_BAD_SIZE:    return "packet size is 0 or above the limit";
    case AUD_PKT_NOT_ALIGNED: return "packet size is not a whole number of frames";
    default:                  return "unknown";
    }
}

// 引擎请求包（PASSIVE，在 PrepareHardware 之前）：照样例 StreamEngine.cpp 的 AllocateRtPackets，
// 每包分配一块整页、清零的非分页内存与等长的 MDL；两包时包 0 放在它那块的末尾、包 1 放在开头，
// 一包时包长取整到整页（几何见 aud_calc.h 的 AudCalcPacketAlloc）。DMA 不写这些内存（数据由
// DPC 从 DMA 环复制），所以用普通的非分页池。不合格时写出包数、包大小与帧长并拒绝。
static NTSTATUS AudStreamEvtAllocateRtPackets(ACXSTREAM Stream, ULONG PacketCount, ULONG PacketSize,
                                              PACX_RTPACKET *Packets)
{
    PAUD_STREAM_CONTEXT  s = AudGetStreamContext(Stream);
    AUD_PKT_GEOMETRY     g;
    PACX_RTPACKET        packets = NULL;
    PUCHAR               bufs[AUD_CALC_MAX_PACKETS] = { NULL, NULL };
    PMDL                 mdls[AUD_CALC_MAX_PACKETS] = { NULL, NULL };
    ULONG                why;
    ULONG                i;
    KIRQL                old;

    PAGED_CODE();
    *Packets = NULL;
    why = AudCalcPacketAlloc(PacketCount, PacketSize, s->BytesPerFrame, &g);
    if (why != AUD_PKT_OK) {
        AudLogLine(AUD_LOG_ERROR, "stream: allocate: %s (packet count %u, packet size %u bytes, %u bytes per"
                   " frame, fs %u, limit %u bytes) -> %s", AudStreamPacketWhy(why), PacketCount, PacketSize,
                   s->BytesPerFrame, s->Fs, AUD_CALC_PACKET_MAX,
                   (why == AUD_PKT_BAD_COUNT) ? "STATUS_NOT_SUPPORTED" : "STATUS_INVALID_PARAMETER");
        return (why == AUD_PKT_BAD_COUNT) ? STATUS_NOT_SUPPORTED : STATUS_INVALID_PARAMETER;
    }
    // 重复分配（上一组没有经 FreeRtPackets 交回）：先摘除并释放上一组
    if (s->Packets != NULL) {
        AudLogLine(AUD_LOG_WARNING, "stream: allocate: the previous %u packet(s) of %u bytes were not freed"
                   " by the framework; they are freed before the new allocation", s->PacketCount, s->PacketBytes);
        AudStreamFreePacketMemory(s);
    }

    packets = (PACX_RTPACKET)ExAllocatePool2(POOL_FLAG_NON_PAGED, g.PacketCount * sizeof(ACX_RTPACKET),
                                             AUD_STREAM_POOL_TAG);
    if (packets == NULL) {
        AudLogLine(AUD_LOG_ERROR, "stream: allocate: %u packet descriptors cannot be allocated"
                   " -> STATUS_INSUFFICIENT_RESOURCES", g.PacketCount);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (i = 0; i < g.PacketCount; i++) {
        // ExAllocatePool2 清零；不小于一页的分配从页首开始，仍逐块核对（DDI 要求页对齐）
        bufs[i] = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, g.AllocBytes, AUD_STREAM_POOL_TAG);
        if (bufs[i] == NULL || BYTE_OFFSET(bufs[i]) != 0u) {
            AudLogLine(AUD_LOG_ERROR, "stream: allocate: packet buffer %u of %u bytes %s (address %p)"
                       " -> STATUS_INSUFFICIENT_RESOURCES", i, g.AllocBytes,
                       (bufs[i] == NULL) ? "cannot be allocated" : "is not page aligned", (PVOID)bufs[i]);
            AudStreamFreePacketSet(packets, bufs, mdls, AUD_CALC_MAX_PACKETS);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        mdls[i] = IoAllocateMdl(bufs[i], g.AllocBytes, FALSE, TRUE, NULL);
        if (mdls[i] == NULL) {
            AudLogLine(AUD_LOG_ERROR, "stream: allocate: the MDL for packet buffer %u (%u bytes) cannot be"
                       " allocated -> STATUS_INSUFFICIENT_RESOURCES", i, g.AllocBytes);
            AudStreamFreePacketSet(packets, bufs, mdls, AUD_CALC_MAX_PACKETS);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        MmBuildMdlForNonPagedPool(mdls[i]);
        ACX_RTPACKET_INIT(&packets[i]);
        WDF_MEMORY_DESCRIPTOR_INIT_MDL(&packets[i].RtPacketBuffer, mdls[i], g.AllocBytes);
        packets[i].RtPacketOffset = (i == 0u) ? g.FirstOffset : 0u;
        packets[i].RtPacketSize = g.PacketBytes;
    }

    // 发布给 DPC（锁内；此时流尚未运行，DPC 不会写入）
    KeAcquireSpinLock(&s->CountersLock, &old);
    for (i = 0; i < AUD_CALC_MAX_PACKETS; i++) {
        s->PacketBuf[i] = bufs[i];
        s->PacketMdl[i] = mdls[i];
    }
    s->PacketAllocBytes = g.AllocBytes;
    s->FirstPacketOffset = g.FirstOffset;
    s->PacketBytes = g.PacketBytes;
    s->PacketCount = g.PacketCount;
    s->Packets = packets;
    KeReleaseSpinLock(&s->CountersLock, old);
    *Packets = packets;
    AudLogLine(AUD_LOG_INFO, "stream: allocate: %u packet(s) of %u bytes (requested %u, fs %u), each in a"
               " %u-byte page-aligned buffer, packet 0 at offset %u", g.PacketCount, g.PacketBytes, PacketSize,
               s->Fs, g.AllocBytes, g.FirstOffset);
    return STATUS_SUCCESS;
}

// 引擎释放包（PASSIVE）：交回的数组是本流当前的一组时摘除并释放；不是时（重复分配时已先行
// 释放）不改动它，写一行原因，避免重复释放。
static VOID AudStreamEvtFreeRtPackets(ACXSTREAM Stream, PACX_RTPACKET Packets, ULONG PacketCount)
{
    PAUD_STREAM_CONTEXT s = AudGetStreamContext(Stream);

    PAGED_CODE();
    if (Packets == NULL) {
        return;
    }
    if (Packets != s->Packets) {
        AudLogRejectOnce(AUD_LOG_WARNING, "stream: free foreign packets",
                         "stream: free packets: array %p (%u packet(s)) is not the stream's current set %p;"
                         " it was already freed and is left alone", (PVOID)Packets, PacketCount, (PVOID)s->Packets);
        return;
    }
    AudStreamFreePacketMemory(s);
}

// =====================================================================================================================
// 流的建立与销毁
// =====================================================================================================================

// 电路的建流回调（aud_circuit.c 转发进来，PASSIVE）：登记流回调与实时流回调、开通知支持，
// 建 ACX 流对象（AcxRtStreamCreate 消费 StreamInit，ACX 经它取得流对象）并登记进设备
// 上下文成为当前流（序号加 1：旧流尚未销毁时，它到达的工作项按序号失效；I2S7 与 DMA 只有
// 一套，两条流同时请求 DMA 时后到的一条在 AudI2sStartOwned 得到 STATUS_DEVICE_BUSY，落到静音时钟）。
NTSTATUS AudStreamCreate(WDFDEVICE Device, ACXCIRCUIT Circuit, ACXPIN Pin,
                         PACXSTREAM_INIT StreamInit, ACXDATAFORMAT StreamFormat,
                         const GUID *SignalProcessingMode)
{
    static const GUID    zeroGuid = { 0 };
    const GUID          *mode = (SignalProcessingMode != NULL) ? SignalProcessingMode : &zeroGuid;
    PAUD_DEVICE_CONTEXT  ctx = AudGetContext(Device);
    WDF_OBJECT_ATTRIBUTES attr;
    ACX_STREAM_CALLBACKS streamCallbacks;
    ACX_RT_STREAM_CALLBACKS rtCallbacks;
    PAUD_STREAM_CONTEXT  s;
    ACXSTREAM            stream = NULL;
    KIRQL                old;
    NTSTATUS             st;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Pin);
    ACX_STREAM_CALLBACKS_INIT(&streamCallbacks);
    streamCallbacks.EvtAcxStreamPrepareHardware = AudStreamEvtPrepareHardware;
    streamCallbacks.EvtAcxStreamReleaseHardware = AudStreamEvtReleaseHardware;
    streamCallbacks.EvtAcxStreamRun = AudStreamEvtRun;
    streamCallbacks.EvtAcxStreamPause = AudStreamEvtPause;
    st = AcxStreamInitAssignAcxStreamCallbacks(StreamInit, &streamCallbacks);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "stream: the stream callbacks cannot be assigned (status 0x%08X)", st);
        return st;
    }
    ACX_RT_STREAM_CALLBACKS_INIT(&rtCallbacks);
    rtCallbacks.EvtAcxStreamGetHwLatency = AudStreamEvtGetHwLatency;
    rtCallbacks.EvtAcxStreamAllocateRtPackets = AudStreamEvtAllocateRtPackets;
    rtCallbacks.EvtAcxStreamFreeRtPackets = AudStreamEvtFreeRtPackets;
    rtCallbacks.EvtAcxStreamGetCapturePacket = AudStreamEvtGetCapturePacket;
    rtCallbacks.EvtAcxStreamGetCurrentPacket = AudStreamEvtGetCurrentPacket;
    rtCallbacks.EvtAcxStreamGetPresentationPosition = AudStreamEvtGetPresentationPosition;
    st = AcxStreamInitAssignAcxRtStreamCallbacks(StreamInit, &rtCallbacks);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "stream: the realtime callbacks cannot be assigned (status 0x%08X)", st);
        return st;
    }
    AcxStreamInitSetAcxRtStreamSupportsNotifications(StreamInit);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, AUD_STREAM_CONTEXT);
    attr.EvtDestroyCallback = AudStreamEvtDestroy;
    st = AcxRtStreamCreate(Device, Circuit, &attr, &StreamInit, &stream);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "stream: AcxRtStreamCreate failed (status 0x%08X, fs %u, mode"
                   " {%08lX-%04X-%04X-...})", st, AcxDataFormatGetSampleRate(StreamFormat), mode->Data1,
                   mode->Data2, mode->Data3);
        return st;
    }
    s = AudGetStreamContext(stream);
    s->Stream = stream;
    // 静音时钟的高分辨率计时器（回调上下文为本流）。在登记设备上下文之前分配：分配失败时
    // DevCtx 仍为 NULL，框架删除这条流时销毁回调只做本流的收尾，不改动设备上的当前流与 DMA
    s->SilenceTimer = ExAllocateTimer(AudStreamSilenceTick, s, EX_TIMER_HIGH_RESOLUTION);
    if (s->SilenceTimer == NULL) {
        AudLogLine(AUD_LOG_ERROR, "stream: create: ExAllocateTimer (high resolution, silence clock) returned NULL"
                   " (fs %u) -> STATUS_INSUFFICIENT_RESOURCES", AcxDataFormatGetSampleRate(StreamFormat));
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    s->DevCtx = ctx;
    s->Format = StreamFormat;
    s->Fs = AcxDataFormatGetSampleRate(StreamFormat);
    s->BytesPerFrame = AcxDataFormatGetBlockAlign(StreamFormat);
    s->Mode = AUD_STREAM_MODE_OFF;
    (VOID)KeQueryPerformanceCounter(&s->QpcFreq);
    KeInitializeSpinLock(&s->CountersLock);

    // 登记为当前流：序号加 1 使旧流到达的工作项与通知全部失效
    KeAcquireSpinLock(&ctx->EpLock, &old);
    ctx->EpStreamSerial++;
    s->Serial = ctx->EpStreamSerial;
    ctx->EpStream = s;
    KeReleaseSpinLock(&ctx->EpLock, old);
    AudLogLine(AUD_LOG_INFO, "stream: create: fs %u, %u bit, %u channels, %u bytes per frame, signal processing"
               " mode {%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X} (the packet size comes with the buffer"
               " allocation)", s->Fs, AcxDataFormatGetBitsPerSample(StreamFormat),
               AcxDataFormatGetChannelsCount(StreamFormat), s->BytesPerFrame, mode->Data1, mode->Data2, mode->Data3,
               mode->Data4[0], mode->Data4[1], mode->Data4[2], mode->Data4[3], mode->Data4[4], mode->Data4[5],
               mode->Data4[6], mode->Data4[7]);
    return STATUS_SUCCESS;
}

// 流对象销毁（样例 StreamEngine 的同一假设：ACX 在 PASSIVE 删除流）：从设备上下文摘除（序号加 1）、
// 摘 DMA 周期回调、停 DMA 与静音计时器（AudStreamApplyMode → OFF），放开互斥体后删除计时器
// （ExDeleteTimer 取消并等在途回调结束，Wait = TRUE 要在 PASSIVE 调用）、等 pl330dma 的在途 DPC
// 出清（KeFlushQueuedDpcs 要求 PASSIVE），再释放包缓冲与 DMA 环。DMA 环只在 I2S 一侧确认不再以它
// 为目的时释放；否则写一行原因并保留（PL330 可能仍在写这几页，释放后会写坏别人的内存）。
static VOID AudStreamEvtDestroy(WDFOBJECT Object)
{
    PAUD_STREAM_CONTEXT s = AudGetStreamContext((ACXSTREAM)Object);
    PAUD_DEVICE_CONTEXT ctx = s->DevCtx;
    BOOLEAN             inUse = FALSE;
    KIRQL               old;

    if (ctx != NULL) {
        AudEpApplyLock(ctx);
        AudStreamDestroyTeardown(ctx, s);
        AudEpApplyUnlock(ctx);
    } else {
        AudStreamDestroyTeardown(NULL, s);
    }
    if (s->SilenceTimer != NULL) {
        (VOID)ExDeleteTimer(s->SilenceTimer, TRUE, TRUE, NULL);
        s->SilenceTimer = NULL;
    }
    KeFlushQueuedDpcs();
    AudLogLine(AUD_LOG_INFO, "stream: destroy: fs %u, stream at %I64u bytes, %I64u packets completed",
               s->Fs, s->MBytes, s->CompletedPackets);
    AudStreamFreePacketMemory(s);
    if (s->DmaRing != NULL) {
        if (ctx != NULL) {
            KeAcquireSpinLock(&ctx->I2sLock, &old);
            inUse = (ctx->I2sRunning && ctx->DmaBuffer == s->DmaRing) ? TRUE : FALSE;
            KeReleaseSpinLock(&ctx->I2sLock, old);
        }
        if (inUse) {
            AudLogLine(AUD_LOG_ERROR, "stream: destroy: the dma ring %p (phys 0x%08X, %u bytes) is still the"
                       " receive target (i2s running, channel %p); it is kept, not freed", s->DmaRing,
                       s->DmaRingPhysLow, AUD_DMA_RING_BYTES, (PVOID)ctx->DmaChannel);
        } else {
            MmFreeContiguousMemory(s->DmaRing);
            AudLogLine(AUD_LOG_INFO, "stream: destroy: dma ring released");
        }
        s->DmaRing = NULL;
    }
}

// 销毁时的停机（持 EpApplyMutex 或流尚未登记时调用；在途的回调与 DPC 由调用方在放开互斥体后
// 删除计时器、出清 DPC 来等待）。
static VOID AudStreamDestroyTeardown(PAUD_DEVICE_CONTEXT Ctx, PAUD_STREAM_CONTEXT S)
{
    KIRQL old;

    if (Ctx != NULL) {
        KeAcquireSpinLock(&Ctx->EpLock, &old);
        if (Ctx->EpStream == S) {
            Ctx->EpStream = NULL;
            Ctx->EpStreamSerial++;
        }
        KeReleaseSpinLock(&Ctx->EpLock, old);
        // 先摘本流装上的 DMA 周期回调（之后的 DPC 不再进入本流），再停接收。只摘上下文是本流的
        // 那一个：新流建立后旧流才异步销毁时，正在 DMA 模式的新流的回调保持不动（I2S7 与 DMA
        // 只有一套，同一时刻至多一条流在 DMA 模式，回调上下文就是那条流）。
        (VOID)AudI2sClearNotifyIfOwner(Ctx, S);
    }
    S->Running = FALSE;
    S->Prepared = FALSE;
    if (Ctx != NULL) {
        AudStreamApplyMode(S);
    }
    if (S->TimerOn) {
        (VOID)ExCancelTimer(S->SilenceTimer, NULL);
        S->TimerOn = FALSE;
    }
}

// =====================================================================================================================
// 流的状态回调与回包
// =====================================================================================================================

// PrepareHardware（PASSIVE）：状态 Stop → Pause（样例的状态机）。分配 DMA 循环缓冲（4 GB 以下：
// PL330 的传输程序用 32 位地址；不可缓存：DMA 直写、CPU 直读，不需要缓存维护）；已有时（同一条流
// 再次 Prepare）清零复用。失败时写出大小并拒绝，流不进入 Pause。
static NTSTATUS AudStreamEvtPrepareHardware(ACXSTREAM Stream)
{
    PAUD_STREAM_CONTEXT s = AudGetStreamContext(Stream);
    PHYSICAL_ADDRESS    highest;
    PHYSICAL_ADDRESS    zero = { 0 };

    PAGED_CODE();
    if (s->DmaRing == NULL) {
        highest.QuadPart = 0xFFFFFFFFULL;
        s->DmaRing = MmAllocateContiguousNodeMemory(AUD_DMA_RING_BYTES, zero, highest, zero,
                                                    PAGE_READWRITE | PAGE_NOCACHE, MM_ANY_NODE_OK);
        if (s->DmaRing == NULL) {
            AudLogLine(AUD_LOG_ERROR, "stream: prepare: the %u-byte dma ring cannot be allocated (below 4 GB,"
                       " contiguous, non-cached; fs %u) -> STATUS_INSUFFICIENT_RESOURCES", AUD_DMA_RING_BYTES, s->Fs);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        s->DmaRingPhysLow = MmGetPhysicalAddress(s->DmaRing).LowPart;
    }
    RtlZeroMemory(s->DmaRing, AUD_DMA_RING_BYTES);
    s->Prepared = TRUE;
    AudLogLine(AUD_LOG_INFO, "stream: prepare: fs %u, dma ring %u bytes at phys 0x%08X, period %u bytes;"
               " %u packet(s) of %u bytes", s->Fs, AUD_DMA_RING_BYTES, s->DmaRingPhysLow, AUD_DMA_PERIOD_BYTES,
               s->PacketCount, s->PacketBytes);
    return STATUS_SUCCESS;
}

// ReleaseHardware（PASSIVE）：状态 Pause → Stop；停 DMA 与静音计时器，放开互斥体后等在途 DPC
// 出清（样例 StreamEngine.cpp 的 ReleaseHardware 同一做法），再把位置与包计数清 0（停止之后包
// 序号从 0 重新开始，GetCapturePacket 的 DDI 页）。DMA 环保留到流销毁。
static NTSTATUS AudStreamEvtReleaseHardware(ACXSTREAM Stream)
{
    PAUD_STREAM_CONTEXT s = AudGetStreamContext(Stream);
    PAUD_DEVICE_CONTEXT ctx = s->DevCtx;
    KIRQL               old;

    PAGED_CODE();
    AudEpApplyLock(ctx);
    s->Prepared = FALSE;
    s->Running = FALSE;
    AudStreamApplyMode(s);
    AudEpApplyUnlock(ctx);
    KeFlushQueuedDpcs();
    KeAcquireSpinLock(&s->CountersLock, &old);
    s->MBytes = 0;
    s->CompletedBytes = 0;
    s->CompletedPackets = 0;
    s->LastPos = 0;
    s->PrevQpc.QuadPart = 0;
    s->LastQpcStart.QuadPart = 0;
    s->SilenceBaseBytes = 0;
    KeReleaseSpinLock(&s->CountersLock, old);
    return STATUS_SUCCESS;
}

// Run（PASSIVE）：记运行标志并应用模式（DMA 或静音时钟；从停止进入时首包的开始时刻在
// AudStreamApplyMode 里取）。
static NTSTATUS AudStreamEvtRun(ACXSTREAM Stream)
{
    PAUD_STREAM_CONTEXT s = AudGetStreamContext(Stream);
    PAUD_DEVICE_CONTEXT ctx = s->DevCtx;

    PAGED_CODE();
    AudEpApplyLock(ctx);
    s->Running = TRUE;
    AudStreamApplyMode(s);
    AudEpApplyUnlock(ctx);
    return STATUS_SUCCESS;
}

// Pause（PASSIVE）：清运行标志并停（模式 → OFF：停 DMA 与静音计时器）。位置与完成计数
// 保留，再次 Run 从停下的地方继续。
static NTSTATUS AudStreamEvtPause(ACXSTREAM Stream)
{
    PAUD_STREAM_CONTEXT s = AudGetStreamContext(Stream);
    PAUD_DEVICE_CONTEXT ctx = s->DevCtx;

    PAGED_CODE();
    AudEpApplyLock(ctx);
    s->Running = FALSE;
    AudStreamApplyMode(s);
    AudEpApplyUnlock(ctx);
    return STATUS_SUCCESS;
}

// 硬件时延（PASSIVE）：FifoSize 取一个 DMA 周期的字节（数据在 DMA 环上至多停留一个周期才复制进
// 包缓冲），Delay 取 0（样例 StreamEngine.cpp 同值：没有另外的固定电路时延）。
static NTSTATUS AudStreamEvtGetHwLatency(ACXSTREAM Stream, ULONG *FifoSize, ULONG *Delay)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Stream);
    *FifoSize = AUD_DMA_PERIOD_BYTES;
    *Delay = 0;
    return STATUS_SUCCESS;
}

// 当前包（PASSIVE）：正在被硬件写入的包 = 已完成的包数。回单调值，不对槽位数取模（DDI 页：
// 0 起的已完成包计数随每个缓冲前进，OS 由该数推导位置；ULONG 自然回绕）。
static NTSTATUS AudStreamEvtGetCurrentPacket(ACXSTREAM Stream, PULONG CurrentPacket)
{
    PAUD_STREAM_CONTEXT s = AudGetStreamContext(Stream);
    KIRQL               old;
    ULONGLONG           done;

    PAGED_CODE();
    KeAcquireSpinLock(&s->CountersLock, &old);
    done = s->CompletedPackets;
    KeReleaseSpinLock(&s->CountersLock, old);
    *CurrentPacket = (ULONG)done;
    return STATUS_SUCCESS;
}

// 最近完成的包（PASSIVE）：完成通知之后引擎来取；回单调完成数减 1（样例 StreamEngine.cpp
// 的同一写法，ULONG 自然回绕），开始时刻取上一个包完成的时刻。还没有完成过的（引擎在
// 通知前查询）回 0xFFFFFFFF（同一样例的初值）。
static NTSTATUS AudStreamEvtGetCapturePacket(ACXSTREAM Stream, ULONG *LastCapturePacket,
                                             ULONGLONG *QPCPacketStart, BOOLEAN *MoreData)
{
    PAUD_STREAM_CONTEXT s = AudGetStreamContext(Stream);
    KIRQL               old;
    ULONGLONG           done;
    LARGE_INTEGER       start;

    PAGED_CODE();
    KeAcquireSpinLock(&s->CountersLock, &old);
    done = s->CompletedPackets;
    start = s->LastQpcStart;
    KeReleaseSpinLock(&s->CountersLock, old);
    *LastCapturePacket = (ULONG)(done - 1ull);
    *QPCPacketStart = (ULONGLONG)start.QuadPart;
    *MoreData = FALSE;
    return STATUS_SUCCESS;
}

// 当前位置（PASSIVE）：硬件已产生的累计字节数折成帧数，加当前 QPC。
static NTSTATUS AudStreamEvtGetPresentationPosition(ACXSTREAM Stream, ULONGLONG *PositionInBlocks,
                                                    ULONGLONG *QPCPosition)
{
    PAUD_STREAM_CONTEXT s = AudGetStreamContext(Stream);
    KIRQL               old;
    ULONGLONG           produced;

    PAGED_CODE();
    KeAcquireSpinLock(&s->CountersLock, &old);
    produced = s->MBytes;
    KeReleaseSpinLock(&s->CountersLock, old);
    *PositionInBlocks = (s->BytesPerFrame != 0u) ? produced / s->BytesPerFrame : 0ull;
    *QPCPosition = (ULONGLONG)KeQueryPerformanceCounter(NULL).QuadPart;
    return STATUS_SUCCESS;
}
