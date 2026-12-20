// hrx_pin.c：引脚的状态切换、处理函数与帧交付（HRX-CAP-AVS-PIN）。
// 文档：HRX-CAP-AVS-PIN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 引脚处理函数在 PASSIVE_LEVEL 运行（不设 KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING），与 DMA 的
// DPC、无信号节拍的定时器 DPC、代号变化的通知 DPC（都在 DISPATCH_LEVEL）交错，同步规则：
// - 缓冲环的"取帧""归还"与流统计（Stats）的读写持 RingLock（与 DMA 的 DPC 及丢帧属性查询互斥），
//   取帧与归还统一经 HrxDmaRingTake/Return 更新活动复制计数；持锁期间仅修改状态、统计与事件，
//   不复制、不睡眠。设备释放先关闭新取帧，再在 PASSIVE_LEVEL 等待最后一次归还，RingLock 不覆盖
//   缓存维护或格式转换。
// - 信号描述与信号进入锁定的时刻持 SigLock 复制一份后使用。防闪烁"锁定满 1 秒"的起点取
//   信号状态机发布锁定时记录的单调时刻（SignalLockedSince），不在 ACQUIRE 时重置：开流前信号已
//   稳定满 1 秒时首帧直接交付输入画面；未满 1 秒稳定期内替换为黑帧的输入帧单独记入
//   stabilize_black，不计入丢帧。
// - 设备上下文的运行引脚指针（RunningPin）持 RingLock 设与清：引脚进入 STOP 时先清指针，再
//   调用 HrxDmaStop，再调用 KeFlushQueuedDpcs，最后输出一行采集汇总日志。
// - 无信号节拍：KTIMER 加 KDPC，周期为协商的帧间隔，PAUSE → RUN 时开启，RUN → PAUSE 与
//   STOP 时先清启用标志再取消定时器并等待排队的 DPC；DPC 在交不出输入画面或有代号变化未处理时
//   调用 KsPinAttemptProcessing（hrx_calc.h 的 HrxPinTickWantsProcess）。黑帧的张数与采集时刻
//   由处理函数按黑帧节拍（HrxPinBlackDue）决定，不受定时器到期粒度影响。
// - 代号变化：信号线程发布新信号描述后排队通知 DPC（HrxPinNotifyDpc），处理函数按
//   HrxPinStreamRule 停、建、开；通知不持 RingLock 与 DmaBufferMutex。
// - 同一代号内的恢复：计划已建成而"开始"没有打开 DMA（闸忙或按条件未开）、DMA 被 DPC 错误
//   停止、DMA 开着却不出帧时，处理函数按 hrx_calc.h 的 HrxPinStartRetryDue、HrxPinDmaLost、
//   HrxPinDmaStall 补交黑帧、停 DMA 并重试"开始"（HrxPinRecoverSameGeneration）。
// - 时间戳：真实完成帧与无信号黑帧统一以 KeQueryInterruptTimePrecise（100 ns）为时间源，经
//   本次 RUN 第一个样本建立的同一流时间锚点换算；相邻交出样本差小于半个协商帧间隔或倒退时不交出
//   该样本（输入画面计入 ts_guard），后续有效样本按捕获规范置 KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY。
// - 格式转换分带并行：处理函数做第 0 条带，其余条带交给设备级工作线程（HrxConvPoolStart 建立，
//   HrxPinKickStop 停止），等全部条带做完才归还缓冲环；派发权（ConvPoolBusy）以比较交换取得，
//   工作项与结果经事件的置位与等待传递，不持 RingLock。

#include <unknown.h>     // IUnknown 与 IKsReferenceClock 的声明：ks.h 依赖已见 IUnknown 才声明参考时钟接口
#include "hrx.h"
#include <ksmedia.h>     // KS_FRAME_INFO 的字段与 KS_VIDEO_FLAG_FRAME

// ZwWaitForSingleObject 在 ntifs.h 声明；本驱动只包含 ntddk.h，照 hrx_signal.c 补声明供句柄回退清理使用。
NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject(_In_ HANDLE Handle, _In_ BOOLEAN Alertable,
                                              _In_opt_ PLARGE_INTEGER Timeout);

// 本文件分配内存（工作区与映射表）的池标签。
#define HRX_PIN_POOL_TAG 'NRMH'

// 当前毫秒时刻（中断时间），供专用高优先级唤醒线程与引脚关闭的有界等待计算剩余时长。
static uint32_t HrxPinNowMs(VOID)
{
    return (uint32_t)(KeQueryInterruptTime() / 10000ull);
}

// 当前处理器在处理器组 0 内的编号；不在组 0 或编号超出能效表时返回 HRX_CPU_TABLE_MAX。
static uint32_t HrxPinCurrentCpu(VOID)
{
    PROCESSOR_NUMBER pn;

    (VOID)KeGetCurrentProcessorNumberEx(&pn);
    if (pn.Group != 0u || pn.Number >= HRX_CPU_TABLE_MAX) {
        return HRX_CPU_TABLE_MAX;
    }
    return (uint32_t)pn.Number;
}

// 读处理器组 0 内各逻辑处理器的能效等级，选出专用处理线程的亲和性（PASSIVE_LEVEL，线程启动前）。
// 来源是 KeQueryLogicalProcessorRelationship(RelationProcessorCore) 每个核一项的
// PROCESSOR_RELATIONSHIP.EfficiencyClass 与 GroupMask；ARM64 上它取自固件 MADT 的 GICC 项
// "Processor Power Efficiency Class"。读不到时不限制亲和性，并写一行原因。
static VOID HrxPinQueryCpuClasses(PHRX_DEVICE Ctx)
{
    PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX info = NULL;
    PUCHAR cursor;
    ULONG length = 0u;
    ULONG offset;
    NTSTATUS status;

    RtlZeroMemory(Ctx->CpuClass, sizeof(Ctx->CpuClass));
    Ctx->CpuPresentMask = 0ull;
    status = KeQueryLogicalProcessorRelationship(NULL, RelationProcessorCore, NULL, &length);
    if (status == STATUS_INFO_LENGTH_MISMATCH && length != 0u) {
        info = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)ExAllocatePool2(POOL_FLAG_PAGED, length,
                                                                          HRX_PIN_POOL_TAG);
        status = (info != NULL)
                 ? KeQueryLogicalProcessorRelationship(NULL, RelationProcessorCore, info, &length)
                 : STATUS_INSUFFICIENT_RESOURCES;
    }
    if (NT_SUCCESS(status) && info != NULL) {
        cursor = (PUCHAR)info;
        for (offset = 0u; offset + FIELD_OFFSET(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Processor) <= length;) {
            PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX item =
                (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(cursor + offset);
            USHORT g;

            if (item->Size == 0u || offset + item->Size > length) {
                break;
            }
            if (item->Relationship == RelationProcessorCore) {
                for (g = 0u; g < item->Processor.GroupCount; g++) {
                    const GROUP_AFFINITY *ga = &item->Processor.GroupMask[g];
                    uint32_t bit;

                    if (ga->Group != 0u) {
                        continue;
                    }
                    for (bit = 0u; bit < HRX_CPU_TABLE_MAX; bit++) {
                        if (((ULONG64)ga->Mask & (1ull << bit)) != 0ull) {
                            Ctx->CpuClass[bit] = item->Processor.EfficiencyClass;
                            Ctx->CpuPresentMask |= 1ull << bit;
                        }
                    }
                }
            }
            offset += item->Size;
        }
    }
    if (info != NULL) {
        ExFreePoolWithTag(info, HRX_PIN_POOL_TAG);
    }
    HrxCpuPickFastest(Ctx->CpuClass, Ctx->CpuPresentMask, &Ctx->PinKickCpu);
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_WARNING,
                   "pin: KeQueryLogicalProcessorRelationship(RelationProcessorCore) failed (status 0x%08X,"
                   " length %lu); the kick thread runs on any processor", status, length);
    }
}

// 专用高优先级（LOW_REALTIME_PRIORITY = 16）引脚处理唤醒线程主体：
// DPC 置位 PinKickEvent 后，本线程在 PASSIVE_LEVEL 先持 RingLock 取得当前运行引脚的一次占用，
// 放锁后同步调用 KsPinAttemptProcessing(pin, FALSE) 直接在本线程上执行 HrxPinProcess，
// 消除 ks.sys 异步工作项落入普通优先级（12/13）系统工作线程导致的媒体负载抢占尖峰。
static VOID NTAPI HrxPinKickThreadMain(PVOID StartContext)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)StartContext;
    PVOID objects[2];
    GROUP_AFFINITY affinity;
    GROUP_AFFINITY previous;
    uint32_t affinitySet = 0u;

    (VOID)KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);
    // 本线程做格式转换的第 0 条带（其余条带由工作线程做）：线程被换到能效等级低的核（RK3588 的
    // Cortex-A55）上时，一条带的转换耗时约长 3～3.5 倍。因此有大小核之分时，把线程固定在等级
    // 最高的一组核上；工作线程用同一亲和性。
    if (ctx->PinKickCpu.FastMask != 0ull) {
        RtlZeroMemory(&affinity, sizeof(affinity));
        RtlZeroMemory(&previous, sizeof(previous));
        affinity.Group = 0u;
        affinity.Mask = (KAFFINITY)ctx->PinKickCpu.FastMask;
        KeSetSystemGroupAffinityThread(&affinity, &previous);
        affinitySet = 1u;
    }
    objects[0] = &ctx->PinKickExitEvent;
    objects[1] = &ctx->PinKickEvent;
    for (;;) {
        NTSTATUS waitStatus;
        PKSPIN pin = NULL;
        uint64_t serial = 0ull;
        uint32_t acquired = 0u;
        KIRQL oldIrql;

        waitStatus = KeWaitForMultipleObjects(2u, objects, WaitAny, Executive, KernelMode,
                                              FALSE, NULL, NULL);
        if (waitStatus == STATUS_WAIT_0 ||
            InterlockedCompareExchange(&ctx->PinKickExitRequested, 0, 0) != 0) {
            break;
        }
        KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
        if (ctx->RunningPin != NULL &&
            HrxPinKickAcquire(&ctx->KickState, &serial) != 0u) {
            pin = ctx->RunningPin;
            KeClearEvent(&ctx->PinKickDoneEvent);
            acquired = 1u;
        }
        KeReleaseSpinLock(&ctx->RingLock, oldIrql);

        if (acquired != 0u && pin != NULL) {
            KsPinAttemptProcessing(pin, FALSE);
            KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
            (VOID)HrxPinKickRelease(&ctx->KickState, serial);
            KeSetEvent(&ctx->PinKickDoneEvent, IO_NO_INCREMENT, FALSE);
            KeReleaseSpinLock(&ctx->RingLock, oldIrql);
        }
    }
    if (affinitySet != 0u) {
        KeRevertToUserGroupAffinityThread(&previous);
    }
}

static int HrxPinKickThreadStop(PHRX_DEVICE Ctx);

// 启动设备级专用高优先级唤醒线程（HrxStartDevice 调用，PASSIVE_LEVEL）。
// 线程用 IoCreateSystemThread 创建，驱动对象引用保持到线程真正退出为止。
NTSTATUS HrxPinKickStart(PHRX_DEVICE Ctx)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE handle = NULL;
    PVOID thread = NULL;
    NTSTATUS status;

    PAGED_CODE();
    if (Ctx->PinKickThread != NULL) {
        if (InterlockedCompareExchange(&Ctx->PinKickExitRequested, 0, 0) == 0) {
            return STATUS_SUCCESS;
        }
        if (HrxPinKickThreadStop(Ctx) == 0) {
            HrxLogLine(HRX_LOG_WARNING,
                       "pin: previous kick thread %p has not exited; capture falls back to async"
                       " KsPinAttemptProcessing", Ctx->PinKickThread);
            return STATUS_DEVICE_BUSY;
        }
    }
    KeClearEvent(&Ctx->PinKickExitEvent);
    KeClearEvent(&Ctx->PinKickEvent);
    KeSetEvent(&Ctx->PinKickDoneEvent, IO_NO_INCREMENT, FALSE);
    InterlockedExchange(&Ctx->PinKickExitRequested, 0);
    Ctx->PinKickExitTime = 0u;
    HrxPinQueryCpuClasses(Ctx);

    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    status = IoCreateSystemThread(Ctx->DeviceObject->DriverObject, &handle, THREAD_ALL_ACCESS, &oa,
                                  NULL, NULL, HrxPinKickThreadMain, Ctx);
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_WARNING,
                   "pin: IoCreateSystemThread for kick thread failed (status 0x%08X);"
                   " capture falls back to async KsPinAttemptProcessing", status);
        return status;
    }
    status = ObReferenceObjectByHandle(handle, THREAD_ALL_ACCESS, *PsThreadType, KernelMode,
                                       &thread, NULL);
    if (!NT_SUCCESS(status)) {
        InterlockedExchange(&Ctx->PinKickExitRequested, 1);
        KeSetEvent(&Ctx->PinKickExitEvent, IO_NO_INCREMENT, FALSE);
        (VOID)ZwWaitForSingleObject(handle, FALSE, NULL);
        ZwClose(handle);
        HrxLogLine(HRX_LOG_WARNING,
                   "pin: kick thread reference failed (status 0x%08X), stopped and falls back"
                   " to async KsPinAttemptProcessing", status);
        return status;
    }
    ZwClose(handle);
    Ctx->PinKickThread = thread;
    InterlockedExchange(&Ctx->PinKickReady, 1);
    HrxLogLine(HRX_LOG_INFO,
               "pin: kick thread started (priority %d, affinity 0x%llX; %u processor(s) in group 0,"
               " efficiency classes %u..%u, map 0x%llX)",
               (int)LOW_REALTIME_PRIORITY, (ULONG64)Ctx->PinKickCpu.FastMask, Ctx->PinKickCpu.Present,
               Ctx->PinKickCpu.MinClass, Ctx->PinKickCpu.FastClass,
               (ULONG64)HrxCpuClassMap(Ctx->CpuClass, Ctx->CpuPresentMask));
    return STATUS_SUCCESS;
}

// 有界等待停止专用高优先级唤醒线程（HrxPinKickStop 与 HrxPinKickStart 调用，PASSIVE_LEVEL）。
// 返回 1 = 已退出或本来未建，0 = 到达 HRX_PIN_KICK_WAIT_MS 仍在运行（保留线程引用与设备上下文）。
static int HrxPinKickThreadStop(PHRX_DEVICE Ctx)
{
    uint32_t now;
    uint32_t poll;
    LARGE_INTEGER slice;

    PAGED_CODE();
    if (Ctx->PinKickThread == NULL) {
        return 1;
    }
    InterlockedExchange(&Ctx->PinKickReady, 0);
    if (InterlockedExchange(&Ctx->PinKickExitRequested, 1) == 0) {
        Ctx->PinKickExitTime = HrxPinNowMs();
    }
    KeSetEvent(&Ctx->PinKickExitEvent, IO_NO_INCREMENT, FALSE);
    slice.QuadPart = -10000LL;   // 1 ms
    now = HrxPinNowMs();
    for (;;) {
        LARGE_INTEGER zero = { 0 };
        uint32_t done = (KeWaitForSingleObject(Ctx->PinKickThread, Executive, KernelMode,
                                               FALSE, &zero) == STATUS_SUCCESS) ? 1u : 0u;

        poll = HrxPollStep(done, now, Ctx->PinKickExitTime, HRX_PIN_KICK_WAIT_MS);
        if (poll != HRX_POLL_AGAIN) {
            break;
        }
        if (KeWaitForSingleObject(Ctx->PinKickThread, Executive, KernelMode,
                                  FALSE, &slice) == STATUS_SUCCESS) {
            poll = HRX_POLL_DONE;
            break;
        }
        now = HrxPinNowMs();
    }
    if (HrxAsyncMayRelease(poll) == 0u) {
        KIRQL oldIrql;
        uint64_t activeSerial;

        KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
        activeSerial = Ctx->KickState.ActiveSerial;
        KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
        HrxLogLine(HRX_LOG_ERROR,
                   "pin: kick thread %p has not exited %u ms after the exit request"
                   " (limit %u ms, active pin serial %llu); the thread reference is kept",
                   Ctx->PinKickThread, now - Ctx->PinKickExitTime,
                   HRX_PIN_KICK_WAIT_MS, (ULONG64)activeSerial);
        return 0;
    }
    ObDereferenceObject(Ctx->PinKickThread);
    Ctx->PinKickThread = NULL;
    HrxLogLine(HRX_LOG_INFO, "pin: kick thread stopped %u ms after the exit request",
               HrxPinNowMs() - Ctx->PinKickExitTime);
    return 1;
}

// ---- 格式转换的工作线程池（[HRX-CAP-FDMA] 的"性能"与"并发与加锁"）----
// 一帧按输出行切成 ConvBands 条（hrx_conv.h 的 HrxConvBandRange），处理线程做第 0 条，第 i 条
// 交给工作线程 i。工作线程与专用处理线程同生共死：设备启动时建立，HrxPinKickStop 停止。

// 工作线程主体：优先级与亲和性同专用处理线程。等待对象的次序是"有活"在前、"退出"在后：
// WaitAny 两者都满足时返回下标小的一个，已派发的工作项总是先做完再退出。工作线程只做计算，
// 不等别的对象，因此处理线程等"做完"不设放弃的超时。
static VOID NTAPI HrxConvWorkerMain(PVOID StartContext)
{
    PHRX_CONV_WORKER worker = (PHRX_CONV_WORKER)StartContext;
    PHRX_DEVICE ctx = (PHRX_DEVICE)worker->Device;
    PVOID objects[2];
    GROUP_AFFINITY affinity;
    GROUP_AFFINITY previous;
    uint32_t affinitySet = 0u;

    (VOID)KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);
    if (ctx->PinKickCpu.FastMask != 0ull) {
        RtlZeroMemory(&affinity, sizeof(affinity));
        RtlZeroMemory(&previous, sizeof(previous));
        affinity.Group = 0u;
        affinity.Mask = (KAFFINITY)ctx->PinKickCpu.FastMask;
        KeSetSystemGroupAffinityThread(&affinity, &previous);
        affinitySet = 1u;
    }
    objects[0] = &worker->WorkEvent;
    objects[1] = &ctx->ConvExitEvent;
    for (;;) {
        NTSTATUS waitStatus = KeWaitForMultipleObjects(2u, objects, WaitAny, Executive, KernelMode,
                                                       FALSE, NULL, NULL);

        if (waitStatus != STATUS_WAIT_0) {
            break;
        }
        worker->CpuStart = HrxPinCurrentCpu();
        HrxConvRows(worker->Plan, worker->SrcY, worker->SrcUv, worker->Dst, worker->StartY, worker->EndY);
        worker->CpuEnd = HrxPinCurrentCpu();
        KeSetEvent(&worker->DoneEvent, IO_NO_INCREMENT, FALSE);
    }
    if (affinitySet != 0u) {
        KeRevertToUserGroupAffinityThread(&previous);
    }
}

// 有界确认一个不可复用槽位（StaleHandle 非 NULL）的工作线程已退出（PASSIVE_LEVEL，退出事件已置）：
// 这个线程没有对象引用，只能按保留的内核句柄等（ZwWaitForSingleObject），时限同专用处理线程，
// 从 ConvPoolExitTime（调用时为退出事件的置位时刻）起算 HRX_PIN_KICK_WAIT_MS。确认退出时关句柄、槽位恢复可用，返回 1；到时限
// 仍在运行时保留句柄，返回 0。*Now 写出最后一次检查的时刻，供调用者写原因行。
static int HrxConvStaleWait(PHRX_DEVICE Ctx, PHRX_CONV_WORKER Worker, uint32_t *Now)
{
    LARGE_INTEGER slice;
    uint32_t now;
    uint32_t poll;

    PAGED_CODE();
    slice.QuadPart = -10000LL;   // 1 ms
    now = HrxPinNowMs();
    for (;;) {
        LARGE_INTEGER zero = { 0 };
        uint32_t done = (ZwWaitForSingleObject(Worker->StaleHandle, FALSE, &zero) == STATUS_SUCCESS) ? 1u : 0u;

        poll = HrxPollStep(done, now, Ctx->ConvPoolExitTime, HRX_PIN_KICK_WAIT_MS);
        if (poll != HRX_POLL_AGAIN) {
            break;
        }
        if (ZwWaitForSingleObject(Worker->StaleHandle, FALSE, &slice) == STATUS_SUCCESS) {
            poll = HRX_POLL_DONE;
            break;
        }
        now = HrxPinNowMs();
    }
    *Now = now;
    if (HrxAsyncMayRelease(poll) == 0u) {
        return 0;
    }
    ZwClose(Worker->StaleHandle);
    Worker->StaleHandle = NULL;
    return 1;
}

// 槽位不可复用的原因行（建立失败的分支与停止共用，同一原因只写第一次）。工作线程 n 占槽位
// n - 1，它之前只剩 n - 1 个可用槽位，条带数至多为 n。
static VOID HrxConvStaleLog(PHRX_DEVICE Ctx, PHRX_CONV_WORKER Worker, uint32_t Now)
{
    HrxLogRejectOnce(HRX_LOG_ERROR, "pin: conv worker exit unconfirmed",
                     "pin: conversion worker %u (no thread object reference, handle %p) has not exited"
                     " %u ms after the exit request (limit %u ms); the handle is kept and its slot"
                     " is not reused, so later starts use at most %u band(s) until it exits",
                     Worker->Index, Worker->StaleHandle, Now - Ctx->ConvPoolExitTime,
                     HRX_PIN_KICK_WAIT_MS, Worker->Index);
}

// 有界等待工作线程退出（HrxPinKickStop 调用，PASSIVE_LEVEL）：先清 ConvPoolReady 并等派发权
// 回收（正在转换的一帧做完；时限从第一次停止请求起算），再置退出事件，按专用处理线程的同一时限
// HRX_PIN_KICK_WAIT_MS 等每个线程退出（从退出事件置位起算）；不可复用槽位的线程按保留的句柄同样
// 等。返回 1 = 全部已退出或本来没有，0 = 有线程到时限仍在运行（保留其引用或句柄与设备上下文，
// 写原因）。第一次停止等不到派发权时不置退出事件，下一次停止派发权已回收时才置，并从那时起算。
static int HrxConvPoolStop(PHRX_DEVICE Ctx)
{
    LARGE_INTEGER slice;
    uint32_t now;
    uint32_t poll;
    uint32_t i;
    uint32_t kept = 0u;
    uint32_t stale = 0u;
    uint32_t setExit;
    uint32_t exitSince;

    PAGED_CODE();
    for (i = 0u; i < HRX_CONV_BANDS_MAX - 1u; i++) {
        if (Ctx->ConvWorker[i].StaleHandle != NULL) {
            stale++;
        }
    }
    if (Ctx->ConvWorkerCount == 0u && stale == 0u) {
        return 1;
    }
    stale = 0u;
    Ctx->ConvPoolExitTime = HrxConvStopRequestSince(
        (InterlockedExchange(&Ctx->ConvPoolReady, 0) != 0) ? 1u : 0u, Ctx->ConvPoolExitTime, HrxPinNowMs());
    slice.QuadPart = -10000LL;   // 1 ms
    now = HrxPinNowMs();
    for (;;) {
        poll = HrxPollStep((InterlockedCompareExchange(&Ctx->ConvPoolBusy, 0, 0) == 0) ? 1u : 0u,
                           now, Ctx->ConvPoolExitTime, HRX_PIN_KICK_WAIT_MS);
        if (poll != HRX_POLL_AGAIN) {
            break;
        }
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &slice);
        now = HrxPinNowMs();
    }
    // 派发权未回收时不置退出事件（判定与理由见 hrx_calc.h 的 HrxConvStopAfterDrain）。置退出事件时
    // ConvPoolExitTime 改记置位时刻，下面等线程退出与 HrxConvStaleWait 都从它起算。
    if (HrxConvStopAfterDrain(poll, (KeReadStateEvent(&Ctx->ConvExitEvent) != 0) ? 1u : 0u,
                              Ctx->ConvPoolExitTime, now, &setExit, &exitSince) == HRX_CONV_STOP_KEEP) {
        HrxLogLine(HRX_LOG_ERROR,
                   "pin: conversion still dispatched %u ms after the worker stop request (limit %u ms);"
                   " %u worker thread(s) and the device context are kept",
                   now - Ctx->ConvPoolExitTime, HRX_PIN_KICK_WAIT_MS, Ctx->ConvWorkerCount);
        return 0;
    }
    Ctx->ConvPoolExitTime = exitSince;
    if (setExit != 0u) {
        KeSetEvent(&Ctx->ConvExitEvent, IO_NO_INCREMENT, FALSE);
    }
    for (i = 0u; i < HRX_CONV_BANDS_MAX - 1u; i++) {
        PHRX_CONV_WORKER worker = &Ctx->ConvWorker[i];

        if (worker->Thread == NULL) {
            continue;
        }
        now = HrxPinNowMs();
        for (;;) {
            LARGE_INTEGER zero = { 0 };
            uint32_t done = (KeWaitForSingleObject(worker->Thread, Executive, KernelMode,
                                                   FALSE, &zero) == STATUS_SUCCESS) ? 1u : 0u;

            poll = HrxPollStep(done, now, Ctx->ConvPoolExitTime, HRX_PIN_KICK_WAIT_MS);
            if (poll != HRX_POLL_AGAIN) {
                break;
            }
            if (KeWaitForSingleObject(worker->Thread, Executive, KernelMode, FALSE, &slice) == STATUS_SUCCESS) {
                poll = HRX_POLL_DONE;
                break;
            }
            now = HrxPinNowMs();
        }
        if (HrxAsyncMayRelease(poll) == 0u) {
            HrxLogLine(HRX_LOG_ERROR,
                       "pin: conversion worker %u (thread %p) has not exited %u ms after the exit request"
                       " (limit %u ms); the thread reference is kept",
                       worker->Index, worker->Thread, now - Ctx->ConvPoolExitTime, HRX_PIN_KICK_WAIT_MS);
            kept++;
            continue;
        }
        ObDereferenceObject(worker->Thread);
        worker->Thread = NULL;
    }
    Ctx->ConvWorkerCount = kept;
    for (i = 0u; i < HRX_CONV_BANDS_MAX - 1u; i++) {
        PHRX_CONV_WORKER worker = &Ctx->ConvWorker[i];

        if (worker->StaleHandle == NULL) {
            continue;
        }
        if (HrxConvStaleWait(Ctx, worker, &now) == 0) {
            HrxConvStaleLog(Ctx, worker, now);
            stale++;
            continue;
        }
        HrxLogLine(HRX_LOG_INFO,
                   "pin: conversion worker %u (no thread object reference) has exited; its slot is reusable",
                   worker->Index);
    }
    if (kept != 0u || stale != 0u) {
        return 0;
    }
    Ctx->ConvBands = 1u;
    HrxLogLine(HRX_LOG_INFO, "pin: conversion workers stopped %u ms after the exit request",
               HrxPinNowMs() - Ctx->ConvPoolExitTime);
    return 1;
}

// 建立格式转换的工作线程池（hrx.h；HrxStartDevice 在读开关之后调用，PASSIVE_LEVEL）。
VOID HrxConvPoolStart(PHRX_DEVICE Ctx)
{
    OBJECT_ATTRIBUTES oa;
    uint32_t fast;
    uint32_t wanted;
    uint32_t invalid = 0u;
    uint32_t started = 0u;
    uint32_t slots;
    uint32_t i;
    NTSTATUS status = STATUS_SUCCESS;

    PAGED_CODE();
    if (Ctx->ConvWorkerCount != 0u) {
        if (InterlockedCompareExchange(&Ctx->ConvPoolReady, 0, 0) != 0) {
            return;
        }
        // 上一次停止时有工作线程没有在时限内退出：它们还可能用着本组事件，不重建。
        HrxLogLine(HRX_LOG_WARNING,
                   "pin: %u conversion worker thread(s) from the previous start have not exited;"
                   " conversion runs on the kick thread only (bands 1)", Ctx->ConvWorkerCount);
        return;
    }
    fast = HrxCpuFastCount(&Ctx->PinKickCpu);
    wanted = HrxConvBandCount(Ctx->ConvBandsSwitch, fast, &invalid);
    // 处理函数把第 i 条带交给槽位 i - 1，槽位必须从 0 起连续：只用第一个不可复用槽位之前的槽位。
    // 不可复用槽位的线程还可能等着本槽位的事件，不重写它。
    for (slots = 0u; slots < HRX_CONV_BANDS_MAX - 1u; slots++) {
        if (Ctx->ConvWorker[slots].StaleHandle != NULL) {
            break;
        }
    }
    if (wanted > slots + 1u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "pin: conv worker slot not reusable",
                         "pin: conversion worker %u still has a thread whose exit is not confirmed;"
                         " bands %u instead of %u", slots + 1u, slots + 1u, wanted);
        wanted = slots + 1u;
    }
    // 派发权此时应为 0：没有工作线程时处理函数取得派发权也只是读到 ConvPoolReady 为 0 后立即放开。
    // 不为 0 说明有一路处理还持有它，强制清零会让它与本次建池并发改写工作项，因此不建池。
    if (InterlockedCompareExchange(&Ctx->ConvPoolBusy, 0, 0) != 0) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "pin: conv pool busy at start",
                         "pin: conversion dispatch flag ConvPoolBusy is %ld at worker pool start"
                         " (expected 0, %u worker thread(s)); no worker is started and conversion runs"
                         " on the kick thread only (bands 1 instead of %u)",
                         InterlockedCompareExchange(&Ctx->ConvPoolBusy, 0, 0), Ctx->ConvWorkerCount, wanted);
        Ctx->ConvBands = 1u;
        return;
    }
    KeClearEvent(&Ctx->ConvExitEvent);
    Ctx->ConvPoolExitTime = 0u;
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    for (i = 0u; i + 1u < wanted; i++) {
        PHRX_CONV_WORKER worker = &Ctx->ConvWorker[i];
        HANDLE handle = NULL;
        PVOID thread = NULL;

        RtlZeroMemory(worker, sizeof(*worker));
        KeInitializeEvent(&worker->WorkEvent, SynchronizationEvent, FALSE);
        KeInitializeEvent(&worker->DoneEvent, NotificationEvent, TRUE);
        worker->Device = Ctx;
        worker->Index = i + 1u;
        status = IoCreateSystemThread(Ctx->DeviceObject->DriverObject, &handle, THREAD_ALL_ACCESS, &oa,
                                      NULL, NULL, HrxConvWorkerMain, worker);
        if (!NT_SUCCESS(status)) {
            HrxLogLine(HRX_LOG_WARNING,
                       "pin: IoCreateSystemThread for conversion worker %u failed (status 0x%08X);"
                       " %u worker thread(s) started, bands %u instead of %u",
                       worker->Index, status, started, started + 1u, wanted);
            break;
        }
        status = ObReferenceObjectByHandle(handle, THREAD_ALL_ACCESS, *PsThreadType, KernelMode,
                                           &thread, NULL);
        if (!NT_SUCCESS(status)) {
            uint32_t now;

            // 没有对象引用，这个线程不能按 HrxConvPoolStop 的写法等，整个池停掉：先置退出事件
            // （全部工作线程都看它），再按句柄有界等这个线程退出，确认后才关句柄。等不到时句柄留在
            // 槽位里、槽位不可复用，由之后的停止继续确认；设备上下文随之保留（停止返回 0）。
            // 已建的线程有引用，按停止的写法退出。
            HrxLogLine(HRX_LOG_WARNING,
                       "pin: conversion worker %u reference failed (status 0x%08X); all worker threads"
                       " are stopped and conversion runs on the kick thread only (bands 1)",
                       worker->Index, status);
            Ctx->ConvWorkerCount = started;
            InterlockedExchange(&Ctx->ConvPoolReady, 0);
            Ctx->ConvPoolExitTime = HrxPinNowMs();
            KeSetEvent(&Ctx->ConvExitEvent, IO_NO_INCREMENT, FALSE);
            worker->StaleHandle = handle;
            if (HrxConvStaleWait(Ctx, worker, &now) == 0) {
                HrxConvStaleLog(Ctx, worker, now);
            }
            if (started != 0u) {
                (VOID)HrxConvPoolStop(Ctx);
            }
            Ctx->ConvBands = 1u;
            return;
        }
        ZwClose(handle);
        worker->Thread = thread;
        started++;
    }
    Ctx->ConvWorkerCount = started;
    Ctx->ConvBands = started + 1u;
    if (started != 0u) {
        InterlockedExchange(&Ctx->ConvPoolReady, 1);
    }
    HrxLogLine(HRX_LOG_INFO,
               "pin: conversion bands %u (switch ConvBands %u, %u processor(s) in the fastest class,"
               " %u worker thread(s), priority %d, affinity 0x%llX)",
               Ctx->ConvBands, Ctx->ConvBandsSwitch, fast, started, (int)LOW_REALTIME_PRIORITY,
               (ULONG64)Ctx->PinKickCpu.FastMask);
}

// 有界等待停止专用高优先级唤醒线程与格式转换的工作线程（HrxStopDevice 与 HrxDeviceRelease 调用，
// PASSIVE_LEVEL）：先停专用处理线程（不再有新的派发），再停工作线程。返回 1 = 两者都已退出或本来
// 未建，0 = 有线程到时限仍在运行（保留线程引用与设备上下文）。
int HrxPinKickStop(PHRX_DEVICE Ctx)
{
    int kick = HrxPinKickThreadStop(Ctx);
    int pool = HrxConvPoolStop(Ctx);

    return (kick != 0 && pool != 0) ? 1 : 0;
}

// 分带并行转换一帧（处理函数第 3 步，PASSIVE_LEVEL，RingLock 外）：取得派发权且池可用时，把第
// 1～n−1 条带写成工作项交给工作线程，处理线程自己做第 0 条带，再等全部"做完"事件；取不到时整帧
// 单线程转换。返回本帧的条带数；CpuStart、CpuEnd 按条带写出转换起止所在处理器，BandMask 的
// 第 i 位表示第 i 条带转换过（空条带不派发，不计处理器）；*WaitLong 为 1 表示等工作线程超过 1 秒。
// 全部条带做完才返回：工作线程还在读帧缓冲时归还缓冲环，DMA 会覆盖正在读的块。
static uint32_t HrxPinConvBanded(PHRX_DEVICE Ctx, const HRX_CONV_PLAN *Plan, const void *SrcY,
                                 const void *SrcUv, void *Dst, uint32_t *CpuStart, uint32_t *CpuEnd,
                                 uint32_t *BandMask, uint32_t *WaitLong)
{
    PVOID objects[HRX_CONV_BANDS_MAX - 1u];
    uint32_t bands = 1u;
    uint32_t waits = 0u;
    uint32_t gotBusy = 0u;
    uint32_t workers = Ctx->ConvWorkerCount;
    uint32_t startY;
    uint32_t endY;
    uint32_t i;

    *BandMask = 0u;
    *WaitLong = 0u;
    if (workers != 0u && InterlockedCompareExchange(&Ctx->ConvPoolBusy, 1, 0) == 0) {
        gotBusy = 1u;
        bands = HrxConvDispatchBands(workers, gotBusy,
                                     (InterlockedCompareExchange(&Ctx->ConvPoolReady, 0, 0) != 0) ? 1u : 0u,
                                     Ctx->ConvBands);
        if (bands <= 1u) {
            InterlockedExchange(&Ctx->ConvPoolBusy, 0);
        }
    }
    if (bands <= 1u) {
        CpuStart[0] = HrxPinCurrentCpu();
        HrxConvFrame(Plan, SrcY, SrcUv, Dst);
        CpuEnd[0] = HrxPinCurrentCpu();
        *BandMask = 1u;
        return 1u;
    }
    for (i = 1u; i < bands; i++) {
        PHRX_CONV_WORKER worker = &Ctx->ConvWorker[i - 1u];

        (VOID)HrxConvBandRange(Plan->OutHeight, bands, i, &startY, &endY);
        if (startY >= endY) {
            continue;
        }
        worker->Plan = Plan;
        worker->SrcY = SrcY;
        worker->SrcUv = SrcUv;
        worker->Dst = Dst;
        worker->StartY = startY;
        worker->EndY = endY;
        worker->CpuStart = HRX_CPU_TABLE_MAX;
        worker->CpuEnd = HRX_CPU_TABLE_MAX;
        KeClearEvent(&worker->DoneEvent);
        objects[waits++] = &worker->DoneEvent;
        *BandMask |= 1u << i;
        KeSetEvent(&worker->WorkEvent, IO_NO_INCREMENT, FALSE);
    }
    (VOID)HrxConvBandRange(Plan->OutHeight, bands, 0u, &startY, &endY);
    CpuStart[0] = HrxPinCurrentCpu();
    if (startY < endY) {
        HrxConvRows(Plan, SrcY, SrcUv, Dst, startY, endY);
        *BandMask |= 1u;
    }
    CpuEnd[0] = HrxPinCurrentCpu();
    if (waits != 0u) {
        LARGE_INTEGER limit;

        limit.QuadPart = -10000000LL;   // 1 s
        for (;;) {
            // 对象数不超过 HRX_CONV_BANDS_MAX - 1 = 3 = THREAD_WAIT_OBJECTS，内置等待块够用；
            // 仍传入设备上下文预留的等待块，分带上限加大时不必改这里。
            NTSTATUS waitStatus = KeWaitForMultipleObjects(waits, objects, WaitAll, Executive, KernelMode,
                                                           FALSE, &limit, Ctx->ConvWaitBlocks);

            // WaitAll 只在全部"做完"事件都置位时返回 STATUS_WAIT_0。其它返回值都不能说明条带已做完，
            // 一律按超时处理、继续等：工作线程还在读帧缓冲时不能归还缓冲环。
            if (waitStatus == STATUS_WAIT_0) {
                break;
            }
            if (waitStatus != STATUS_TIMEOUT) {
                HrxLogRejectOnce(HRX_LOG_WARNING, "pin: conv band wait status",
                                 "pin: KeWaitForMultipleObjects (WaitAll) for %u conversion band(s) of a %ux%u"
                                 " frame returned status 0x%08X instead of STATUS_WAIT_0; treated as a"
                                 " timeout, the kick thread keeps waiting", waits, Plan->OutWidth,
                                 Plan->OutHeight, waitStatus);
            }
            if (*WaitLong == 0u) {
                *WaitLong = 1u;
                HrxLogRejectOnce(HRX_LOG_WARNING, "pin: conv band wait",
                                 "pin: conversion workers have not finished %u band(s) of a %ux%u frame"
                                 " after 1 s; the kick thread keeps waiting (the frame buffer is not"
                                 " returned while a worker reads it; counted as wait_over_1s)",
                                 waits, Plan->OutWidth, Plan->OutHeight);
            }
        }
    }
    // 先读各工作线程记录的处理器编号，再放开派发权：放开之后下一次派发会重写这些记录。
    for (i = 1u; i < bands; i++) {
        CpuStart[i] = Ctx->ConvWorker[i - 1u].CpuStart;
        CpuEnd[i] = Ctx->ConvWorker[i - 1u].CpuEnd;
    }
    InterlockedExchange(&Ctx->ConvPoolBusy, 0);
    return bands;
}

// DPC 请求唤醒引脚处理（IRQL <= DISPATCH_LEVEL，RingLock 外调用）：
// 专用唤醒线程在运行时置位 PinKickEvent（IO_VIDEO_INCREMENT 提升唤醒响应）；线程未建时回退异步通知。
VOID HrxPinRequestProcess(PHRX_DEVICE Ctx, PKSPIN FallbackPin)
{
    if (InterlockedCompareExchange(&Ctx->PinKickReady, 0, 0) != 0) {
        KeSetEvent(&Ctx->PinKickEvent, IO_VIDEO_INCREMENT, FALSE);
        return;
    }
    if (FallbackPin != NULL) {
        KsPinAttemptProcessing(FallbackPin, TRUE);
    }
}

static VOID HrxPinTickStop(PHRX_PIN_CONTEXT PinCtx);

// 引脚关闭分派（KSPIN_DISPATCH.Close，PASSIVE_LEVEL，AVStream 仅持外层 Filter Control Mutex，
// 不持 Processing Mutex）：先停节拍并在 RingLock 内清除运行登记，若专用唤醒线程正对该引脚执行
// KsPinAttemptProcessing，则按 AVStream 正向锁序（Device -> Filter Control -> Processing）有界等待
// 其返回后再允许 ks.sys 销毁 PKSPIN，彻底消除悬垂访问与 SetDeviceState 反向等待死锁。
NTSTATUS HrxPinClose(PKSPIN Pin, PIRP Irp)
{
    PKSDEVICE device = (Pin != NULL) ? KsPinGetDevice(Pin) : NULL;
    PHRX_DEVICE ctx = (device != NULL) ? (PHRX_DEVICE)device->Context : NULL;
    PHRX_PIN_CONTEXT pinCtx = (Pin != NULL) ? (PHRX_PIN_CONTEXT)Pin->Context : NULL;
    KIRQL oldIrql;
    uint32_t since;
    uint32_t now;
    uint32_t active;
    uint32_t poll = HRX_POLL_DONE;
    LARGE_INTEGER slice;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    if (ctx == NULL || pinCtx == NULL) {
        return STATUS_SUCCESS;
    }
    HrxPinTickStop(pinCtx);
    KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
    if (ctx->RunningPin == Pin) {
        ctx->RunningPin = NULL;
    }
    HrxPinKickUnregister(&ctx->KickState, pinCtx->PinSerial);
    active = HrxPinKickIsActiveFor(&ctx->KickState, pinCtx->PinSerial);
    KeReleaseSpinLock(&ctx->RingLock, oldIrql);
    KeFlushQueuedDpcs();

    if (active != 0u) {
        since = HrxPinNowMs();
        now = since;
        slice.QuadPart = -10000LL;   // 1 ms
        for (;;) {
            KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
            active = HrxPinKickIsActiveFor(&ctx->KickState, pinCtx->PinSerial);
            KeReleaseSpinLock(&ctx->RingLock, oldIrql);
            poll = HrxPollStep((active == 0u) ? 1u : 0u, now, since, HRX_PIN_KICK_DRAIN_WAIT_MS);
            if (poll != HRX_POLL_AGAIN) {
                break;
            }
            (VOID)KeWaitForSingleObject(&ctx->PinKickDoneEvent, Executive, KernelMode,
                                        FALSE, &slice);
            now = HrxPinNowMs();
        }
        if (poll != HRX_POLL_DONE) {
            HrxLogLine(HRX_LOG_WARNING,
                       "pin: close: kick thread %p is still in KsPinAttemptProcessing for pin %p"
                       " (serial %llu) %u ms after close began (limit %u ms)",
                       ctx->PinKickThread, Pin, (ULONG64)pinCtx->PinSerial,
                       now - since, HRX_PIN_KICK_DRAIN_WAIT_MS);
        }
    }
    return STATUS_SUCCESS;
}

// 仅在首次 ACQUIRE 把固定大小的工作区登记进引脚对象包一次；映射表扩容不增删对象包项。
static VOID HrxPinFreeWorkspace(PVOID Data)
{
    PHRX_PIN_WORKSPACE workspace = (PHRX_PIN_WORKSPACE)Data;

    if (workspace->Map != NULL) {
        ExFreePoolWithTag(workspace->Map, HRX_PIN_POOL_TAG);
    }
    ExFreePoolWithTag(workspace, HRX_PIN_POOL_TAG);
}

// ---- 引脚的标准属性 ----

// PROPSETID_VIDCAP_DROPPEDFRAMES 的 KSPROPERTY_DROPPEDFRAMES_CURRENT（只读）：返回已交出帧数、
// 丢帧数与平均帧大小。flags 仅接受 GET，出参缓冲不足时写出原因并返回错误。
static NTSTATUS
HrxPinDroppedFramesHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    KSPROPERTY_DROPPEDFRAMES_CURRENT_S *out = (KSPROPERTY_DROPPEDFRAMES_CURRENT_S *)Data;
    PKSPIN pin;
    PHRX_DEVICE ctx;
    PHRX_PIN_CONTEXT pinCtx;
    uint64_t pictureNumber = 0ull;
    uint64_t dropCount = 0ull;
    KIRQL oldIrql;

    PAGED_CODE();
    if ((Request->Flags & KSPROPERTY_TYPE_GET) == 0 || (Request->Flags & ~KSPROPERTY_TYPE_GET) != 0) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "pin prop: flags",
                         "prop dropped frames: unsupported flags 0x%08X -> STATUS_INVALID_PARAMETER",
                         Request->Flags);
        return STATUS_INVALID_PARAMETER;
    }
    if (stack->Parameters.DeviceIoControl.OutputBufferLength <
        sizeof(KSPROPERTY_DROPPEDFRAMES_CURRENT_S)) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "pin prop: buffer",
                         "prop dropped frames: output buffer %u bytes, need %u ->"
                         " STATUS_BUFFER_TOO_SMALL",
                         stack->Parameters.DeviceIoControl.OutputBufferLength,
                         (ULONG)sizeof(KSPROPERTY_DROPPEDFRAMES_CURRENT_S));
        return STATUS_BUFFER_TOO_SMALL;
    }
    pin = KsGetPinFromIrp(Irp);
    pinCtx = (pin != NULL) ? (PHRX_PIN_CONTEXT)pin->Context : NULL;
    if (pinCtx == NULL) {
        HrxLogLine(HRX_LOG_ERROR, "prop dropped frames: no pin context on the request IRP");
        return STATUS_INVALID_DEVICE_STATE;
    }
    ctx = (KsPinGetDevice(pin) != NULL) ? (PHRX_DEVICE)KsPinGetDevice(pin)->Context : NULL;
    if (ctx != NULL) {
        KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
        if (HrxPinOwnsDma(ctx->DmaOwnerToken, pinCtx->DmaClaimToken) &&
            InterlockedCompareExchange(&pinCtx->TickEnabled, 0, 0) != 0) {
            HrxPinSyncRingCounters(&pinCtx->Stats, ctx->DmaRunEpoch,
                                   ctx->Ring.CompletedFrames, ctx->Ring.DropRing);
        }
        pictureNumber = pinCtx->Stats.PictureNumber;
        dropCount = pinCtx->Stats.DropCount;
        KeReleaseSpinLock(&ctx->RingLock, oldIrql);
    }
    out->PictureNumber = (LONGLONG)pictureNumber;
    out->DropCount = (LONGLONG)dropCount;
    out->AverageFrameSize = pinCtx->Format.SizeImage;
    Irp->IoStatus.Information = sizeof(KSPROPERTY_DROPPEDFRAMES_CURRENT_S);
    return STATUS_SUCCESS;
}

static const KSPROPERTY_ITEM HrxPinDroppedFramesItems[] = {
    DEFINE_KSPROPERTY_ITEM(KSPROPERTY_DROPPEDFRAMES_CURRENT, HrxPinDroppedFramesHandler,
                           sizeof(KSPROPERTY), sizeof(KSPROPERTY_DROPPEDFRAMES_CURRENT_S),
                           NULL, NULL, 0, NULL, NULL, 0),
};

static const KSPROPERTY_SET HrxPinDroppedFramesSet[1] = {
    {
        &PROPSETID_VIDCAP_DROPPEDFRAMES,
        SIZEOF_ARRAY(HrxPinDroppedFramesItems),
        HrxPinDroppedFramesItems,
        0,
        NULL
    }
};

// 引脚的自动化表（hrx.h 声明，hrx_filter.c 的引脚描述引用）。
DEFINE_KSAUTOMATION_TABLE(HrxPinAutomation) {
    DEFINE_KSAUTOMATION_PROPERTIES(HrxPinDroppedFramesSet),
    DEFINE_KSAUTOMATION_METHODS_NULL,
    DEFINE_KSAUTOMATION_EVENTS_NULL
};

// 无信号节拍的周期：协商的帧间隔（100 ns 单位）；未协商出帧间隔时按 60 Hz 计算。
static ULONGLONG HrxPinTickPeriod(const PHRX_PIN_CONTEXT PinCtx)
{
    return (PinCtx->Format.AvgTimePerFrame != 0ull) ? PinCtx->Format.AvgTimePerFrame
                                                    : (HRX_PIN_LOCK_STABLE_100NS / 60ull);
}

// 停止无信号节拍：先原子清启用标志，再取消定时器；排队未运行的 DPC 由调用方随后冲洗。
static VOID HrxPinTickStop(PHRX_PIN_CONTEXT PinCtx)
{
    InterlockedExchange(&PinCtx->TickEnabled, 0);
    KeCancelTimer(&PinCtx->NoSignalTimer);
}

// 按当前信号建立转换计划的源一侧（输出一侧不变）；信号未锁定或不受支持时返回 0。
// 建成时记下源一侧布局（HeldSource），下一次代号变化时 HrxPinStreamRule 据此判断布局是否改变。
static uint32_t HrxPinBuildPlan(PHRX_PIN_CONTEXT PinCtx, const HRX_SIGNAL *Sig)
{
    HRX_FRAME_LAYOUT layout;
    uint32_t reason;

    reason = HrxFrameLayoutCompute(Sig, &layout);
    if (reason != HRX_UNSUPPORTED_NONE) {
        HrxLogLine(HRX_LOG_INFO,
                   "pin: plan not built (frame layout reason %u %s %llu), the pin shows black frames until"
                   " the signal locks", reason, HrxUnsupportedName(reason), (ULONG64)HrxUnsupportedValue(Sig, reason));
        return 0u;
    }
    reason = HrxConvPlanInit(&PinCtx->Plan, Sig, &layout, PinCtx->Format.Subtype,
                             PinCtx->Format.Width, PinCtx->Format.Height,
                             HrxPinStride(0, PinCtx->Format.Subtype, PinCtx->Format.Width),
                             (PinCtx->Format.Subtype == HRX_MODE_FMT_RGB32) ? 1u : 0u,
                             PinCtx->Workspace->Map, PinCtx->MapBytes);
    if (reason != HRX_CONV_OK) {
        HrxLogLine(HRX_LOG_WARNING,
                   "pin: plan init failed (reason %u, format %ux%u subtype code %u),"
                   " the pin shows black frames",
                   reason, PinCtx->Format.Width, PinCtx->Format.Height, PinCtx->Format.Subtype);
        return 0u;
    }
    PinCtx->HeldSource = layout;
    return 1u;
}

// 调"开始"并按结果记下引脚的恢复状态（hrx_calc.h 的 HrxPinStartNeedsRetry）：DMA 打开时记下
// 打开时刻（不出帧判定的起点之一）与"引脚打开过 DMA"；计划已建成而 DMA 没有打开、原因是闸忙
// 或"开始"按条件未开时置 StartRetry，处理函数在 HRX_PIN_START_RETRY_100NS 之后重试。
static NTSTATUS HrxPinStartDma(PHRX_DEVICE Ctx, PHRX_PIN_CONTEXT PinCtx)
{
    ULONGLONG qpc = 0;
    NTSTATUS status;
    uint64_t now;
    uint32_t open;

    status = HrxDmaStart(Ctx);
    now = KeQueryInterruptTimePrecise(&qpc);
    open = (InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0) != 0) ? 1u : 0u;
    PinCtx->DmaExpectOpen = open;
    if (open != 0u) {
        PinCtx->DmaOpenedAt = now;
    }
    PinCtx->StartRetry = HrxPinStartNeedsRetry(PinCtx->PlanReady, (status == STATUS_DEVICE_BUSY) ? 1u : 0u,
                                               NT_SUCCESS(status) ? 1u : 0u, open);
    PinCtx->StartRetryAt = now + HRX_PIN_START_RETRY_100NS;
    return status;
}

// 规则（HrxPinStreamRule 的 Mode）的日志文字。
static PCSTR HrxPinRuleText(uint32_t Mode)
{
    switch (Mode) {
    case HRX_PIN_RULE_BLACK:    return "no signal: dma stopped and not reopened, black frames";
    case HRX_PIN_RULE_SAME:     return "locked, same source layout: plan rebuilt, dma reopened";
    case HRX_PIN_RULE_RESOURCE: return "locked, new source layout: source side rebuilt, dma reopened";
    default:                    return "unchanged";
    }
}

// 信号代号变化（hrx_calc.h 的 HrxPinStreamRule）：先"停止"并把这一轮的环计数同步进流统计，
// 信号锁定、受支持且帧布局能算出时按新信号重建转换计划的源一侧并"开始"；否则不重开 DMA，
// 处理函数按黑帧节拍交黑帧。锁定持续时长按信号状态机记录的 SignalLockedSince 判定。
// "停止"因单飞闸被占返回 STATUS_DEVICE_BUSY 时不接受新代号、返回 0：下一次节拍或通知时重来
// （节拍 DPC 见代号未处理就会再调处理函数）。每次接受代号变化写一行：旧代号、新代号、信号状态、
// 动作与各步结果。
static uint32_t HrxPinRestartForSignal(PHRX_DEVICE Ctx, PHRX_PIN_CONTEXT PinCtx, const HRX_SIGNAL *Sig)
{
    HRX_PIN_RULE rule;
    NTSTATUS stop = STATUS_SUCCESS;
    NTSTATUS start = STATUS_SUCCESS;
    KIRQL oldIrql;
    uint32_t previous = PinCtx->HeldGeneration;

    HrxPinStreamRule(previous, &PinCtx->HeldSource, Sig, PinCtx->Format.Width, PinCtx->Format.Height,
                     &rule);
    if (rule.Mode == HRX_PIN_RULE_NONE) {
        return 0u;
    }
    if (rule.StopDma != 0u) {
        stop = HrxDmaStop(Ctx);
        if (stop == STATUS_DEVICE_BUSY) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "pin: generation stop busy",
                             "pin: generation %u -> %u: dma stop returned 0x%08X (single-flight gate busy);"
                             " the pin keeps generation %u, shows black frames and retries on the next tick",
                             previous, Sig->Generation, stop, previous);
            return 0u;
        }
        PinCtx->DmaExpectOpen = 0u;
    }
    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    HrxPinSyncRingCounters(&PinCtx->Stats, Ctx->DmaRunEpoch,
                           Ctx->Ring.CompletedFrames, Ctx->Ring.DropRing);
    if (rule.MarkResume != 0u) {
        PinCtx->Stats.ResumePending = 1u;
    }
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);

    PinCtx->HeldGeneration = Sig->Generation;
    PinCtx->PlanReady = 0u;
    PinCtx->StartRetry = 0u;
    if (rule.BuildPlan != 0u) {
        PinCtx->PlanReady = HrxPinBuildPlan(PinCtx, Sig);
    }
    if (rule.StartDma != 0u && PinCtx->PlanReady != 0u) {
        start = HrxPinStartDma(Ctx, PinCtx);
    }
    HrxLogLine(HRX_LOG_INFO,
               "pin: generation %u -> %u: signal locked %u %ux%u (unsupported %u %s %llu, layout reason %u);"
               " %s; stop 0x%08X, plan %u, scaled %u, start 0x%08X%s",
               previous, Sig->Generation, Sig->Locked, Sig->Width, Sig->Height,
               rule.Unsupported, HrxUnsupportedName(rule.Unsupported),
               (ULONG64)HrxUnsupportedValue(Sig, rule.Unsupported), rule.LayoutReason, HrxPinRuleText(rule.Mode), stop,
               PinCtx->PlanReady, rule.Scaled, start,
               (PinCtx->StartRetry != 0u) ? " (start retried by the process function)" : "");
    return 1u;
}

// 信号线程发布新信号描述之后调用（hrx.h）：只排队通知 DPC。
VOID HrxPinSignalNotify(PHRX_DEVICE Ctx)
{
    (VOID)KeInsertQueueDpc(&Ctx->PinNotifyDpc, NULL, NULL);
}

// 代号变化通知的 DPC（DISPATCH_LEVEL，DeferredContext 是设备上下文）：持 RingLock 读运行引脚，
// 放锁之后调 KsPinAttemptProcessing（与帧 DMA 的 DPC 相同的写法）。没有运行引脚时无事可做：
// 下一次 ACQUIRE 按当时的信号描述建计划。
VOID HrxPinNotifyDpc(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)DeferredContext;
    PKSPIN pin;
    KIRQL oldIrql;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);
    if (ctx == NULL) {
        return;
    }
    KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
    pin = ctx->RunningPin;
    KeReleaseSpinLock(&ctx->RingLock, oldIrql);
    if (pin != NULL) {
        HrxPinRequestProcess(ctx, pin);
    }
}

// 无信号节拍的定时器 DPC（DISPATCH_LEVEL，DeferredContext 是设备上下文）：每过一个协商帧间隔
// 触发一次，按 HrxPinTickWantsProcess（交不出输入画面、有代号变化未处理、DMA 未开或开着却
// 不出帧）唤醒专用高优先级处理线程；处理函数按黑帧节拍决定交几张黑帧。
VOID HrxPinNoSignalDpc(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)DeferredContext;
    PKSPIN pin;
    PHRX_PIN_CONTEXT pinCtx;
    HRX_SIGNAL sig;
    uint64_t lockedSince;
    ULONGLONG qpc = 0;
    uint64_t now;
    uint32_t pathOpen;
    uint32_t stall;
    LARGE_INTEGER due;
    KIRQL oldIrql;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);
    if (ctx == NULL) {
        return;
    }
    KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
    pin = ctx->RunningPin;
    KeReleaseSpinLock(&ctx->RingLock, oldIrql);
    if (pin == NULL || pin->Context == NULL) {
        return;
    }
    pinCtx = (PHRX_PIN_CONTEXT)pin->Context;
    if (InterlockedCompareExchange(&pinCtx->TickEnabled, 0, 0) == 0) {
        return;
    }
    due.QuadPart = -(LONGLONG)HrxPinTickPeriod(pinCtx);
    (VOID)KeSetTimer(&pinCtx->NoSignalTimer, due, &pinCtx->NoSignalDpc);
    if (InterlockedCompareExchange(&pinCtx->TickEnabled, 0, 0) == 0) {
        KeCancelTimer(&pinCtx->NoSignalTimer);
        return;
    }

    KeAcquireSpinLock(&ctx->SigLock, &oldIrql);
    sig = ctx->Signal;
    lockedSince = ctx->SignalLockedSince;
    KeReleaseSpinLock(&ctx->SigLock, oldIrql);
    now = KeQueryInterruptTimePrecise(&qpc);
    // HeldGeneration 与 PlanReady 由处理函数在 PASSIVE_LEVEL 写，这里不加锁读：读到旧值只会
    // 多或少调一次处理函数，下一次节拍再判定。
    // DmaOpenedAt 同样由处理函数写；DmaIdleTime 由 ISR 写，64 位对齐读不会读到半个值。
    pathOpen = (pinCtx->PlanReady != 0u && InterlockedCompareExchange(&ctx->DmaOpen, 0, 0) != 0) ? 1u : 0u;
    stall = HrxPinDmaStall((pathOpen != 0u && pinCtx->HeldGeneration == sig.Generation) ? 1u : 0u,
                           ctx->DmaIdleTime, pinCtx->DmaOpenedAt, now, pinCtx->Format.AvgTimePerFrame);
    if (HrxPinTickWantsProcess(HrxPinInputReady(&sig, HrxPinLockHeld100ns(&sig, lockedSince, now)),
                               pinCtx->HeldGeneration, sig.Generation, pathOpen, stall)) {
        HrxPinRequestProcess(ctx, pin);
    }
}

// STOP → ACQUIRE：领取独占凭据、准备映射表、初始化流统计与耗时计数、建立转换计划并启动帧 DMA。
// 不重置信号锁定时刻：若开流前信号已稳定满 1 秒，首帧直接交付输入画面。
static NTSTATUS HrxPinAcquire(PKSPIN Pin, PHRX_DEVICE Ctx, PHRX_PIN_CONTEXT PinCtx)
{
    HRX_SIGNAL sig;
    KIRQL oldIrql;
    NTSTATUS status;
    uint64_t owner;
    uint32_t claimed;
    uint32_t releasing;
    ULONG mapBytes;
    PHRX_PIN_WORKSPACE workspace;
    PVOID map;
    uint32_t i;

    // 锁定后信号线程的帧 DMA 自检可能正占着凭据（最长约 200 ms）：等它让出再领，应用打开设备
    // 恰逢自检时不因凭据被占而失败（hrx_diag.c 的 HrxDmaProbeYield）。
    HrxDmaProbeYield(Ctx);
    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    releasing = Ctx->DmaResourceRelease;
    claimed = HrxPinDmaClaimGated(&Ctx->DmaOwnerToken, &Ctx->DmaClaimSerial,
                                  &PinCtx->DmaClaimToken, releasing);
    owner = Ctx->DmaOwnerToken;
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
    if (claimed == 0u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "pin: dma owner",
                         "pin: acquire pin %p token %llu refused: frame DMA owner token %llu,"
                         " resource release %u -> STATUS_DEVICE_BUSY",
                         Pin, (ULONG64)PinCtx->DmaClaimToken, (ULONG64)owner, releasing);
        return STATUS_DEVICE_BUSY;
    }
    PinCtx->PlanReady = 0u;
    mapBytes = HrxPinMapBytes(PinCtx->Format.Width, PinCtx->Format.Height);
    if (PinCtx->Workspace == NULL) {
        workspace = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*workspace), HRX_PIN_POOL_TAG);
        if (workspace == NULL) {
            HrxLogLine(HRX_LOG_ERROR,
                       "pin: workspace allocation failed (%Iu bytes for %ux%u)",
                       sizeof(*workspace), PinCtx->Format.Width, PinCtx->Format.Height);
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto FailOwner;
        }
        workspace->Map = ExAllocatePool2(POOL_FLAG_NON_PAGED, mapBytes, HRX_PIN_POOL_TAG);
        if (workspace->Map == NULL) {
            HrxLogLine(HRX_LOG_ERROR,
                       "pin: initial map allocation failed (%u bytes for %ux%u);"
                       " the empty workspace is released",
                       mapBytes, PinCtx->Format.Width, PinCtx->Format.Height);
            HrxPinFreeWorkspace(workspace);
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto FailOwner;
        }
        status = KsAddItemToObjectBag(Pin->Bag, workspace, HrxPinFreeWorkspace);
        if (!NT_SUCCESS(status)) {
            HrxPinFreeWorkspace(workspace);
            HrxLogLine(HRX_LOG_ERROR,
                       "pin: bag add workspace failed (status 0x%08X, map bytes %u)",
                       status, mapBytes);
            goto FailOwner;
        }
        PinCtx->Workspace = workspace;
        PinCtx->MapBytes = mapBytes;
    } else if (!HrxPinMapCapacityEnough(PinCtx->MapBytes, mapBytes)) {
        map = ExAllocatePool2(POOL_FLAG_NON_PAGED, mapBytes, HRX_PIN_POOL_TAG);
        if (map == NULL) {
            HrxLogLine(HRX_LOG_ERROR,
                       "pin: map growth failed (%ux%u needs %u bytes, allocated capacity %u bytes);"
                       " the previous map is retained",
                       PinCtx->Format.Width, PinCtx->Format.Height, mapBytes, PinCtx->MapBytes);
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto FailOwner;
        }
        if (PinCtx->Workspace->Map != NULL) {
            ExFreePoolWithTag(PinCtx->Workspace->Map, HRX_PIN_POOL_TAG);
        }
        PinCtx->Workspace->Map = map;
        PinCtx->MapBytes = mapBytes;
    }
    PinCtx->StartRetry = 0u;
    PinCtx->StartRetryAt = 0ull;
    PinCtx->DmaExpectOpen = 0u;
    PinCtx->DmaOpenedAt = 0ull;
    PinCtx->RunEntered = 0u;
    RtlZeroMemory(&PinCtx->HeldSource, sizeof(PinCtx->HeldSource));
    InterlockedExchange(&PinCtx->TickEnabled, 0);
    PinCtx->NextBlack = 0ull;
    HrxPinTimestampReset(&PinCtx->Ts);

    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    releasing = Ctx->DmaResourceRelease;
    claimed = HrxPinDmaRegistrationValid(Ctx->DmaOwnerToken, PinCtx->DmaClaimToken, releasing);
    owner = Ctx->DmaOwnerToken;
    if (claimed != 0u) {
        HrxPinStageTimingReset(&Ctx->ConvTiming);
        HrxPinStageTimingReset(&Ctx->CacheTiming);
        HrxPinStageTimingReset(&Ctx->WaitTiming);
        HrxPinStageTimingReset(&Ctx->SchedTiming);
        for (i = 0u; i < HRX_CONV_BANDS_MAX; i++) {
            HrxConvCpuCountReset(&Ctx->ConvCpu[i]);
        }
        Ctx->ConvBandsUsed = 0u;
        Ctx->ConvWaitLong = 0u;
        HrxPinStreamStatsInit(&PinCtx->Stats, Ctx->DmaRunEpoch,
                              Ctx->Ring.CompletedFrames, Ctx->Ring.DropRing);
        Ctx->RunningPin = Pin;
        HrxPinKickRegister(&Ctx->KickState, PinCtx->PinSerial);
    }
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
    if (claimed == 0u) {
        status = STATUS_DEVICE_BUSY;
        HrxLogRejectOnce(HRX_LOG_WARNING, "pin: dma acquire released",
                         "pin: acquire pin %p lost token %llu before running-pin registration:"
                         " current owner %llu, resource release %u -> STATUS_DEVICE_BUSY",
                         Pin, (ULONG64)PinCtx->DmaClaimToken, (ULONG64)owner, releasing);
        goto FailOwner;
    }

    KeAcquireSpinLock(&Ctx->SigLock, &oldIrql);
    sig = Ctx->Signal;
    KeReleaseSpinLock(&Ctx->SigLock, oldIrql);
    PinCtx->HeldGeneration = sig.Generation;
    if (sig.Locked != 0u && HrxSignalUnsupported(&sig) == HRX_UNSUPPORTED_NONE) {
        PinCtx->PlanReady = HrxPinBuildPlan(PinCtx, &sig);
    }
    // 闸忙（STATUS_DEVICE_BUSY）或"开始"按条件未开（例如控制状态不是 IDLE）而计划已建成时，
    // HrxPinStartDma 置 StartRetry：进入 RUN 后节拍见 DMA 未开就调处理函数，处理函数重试。
    status = HrxPinStartDma(Ctx, PinCtx);
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_WARNING,
                   "pin: dma start failed (status 0x%08X), the pin still acquires and shows black"
                   " frames%s", status,
                   (PinCtx->StartRetry != 0u) ? "; start retried by the process function" : "");
    }
    HrxLogLine(HRX_LOG_INFO, "pin: acquired, %ux%u subtype code %u, generation %u, plan %u, dma open %u,"
               " start retry %u",
               PinCtx->Format.Width, PinCtx->Format.Height, PinCtx->Format.Subtype,
               sig.Generation, PinCtx->PlanReady, PinCtx->DmaExpectOpen, PinCtx->StartRetry);
    return STATUS_SUCCESS;

FailOwner:
    KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
    HrxPinDmaRelease(&Ctx->DmaOwnerToken, PinCtx->DmaClaimToken, 1u);
    KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
    return status;
}

// 状态切换（KSPIN_DISPATCH 的 SetDeviceState，PASSIVE_LEVEL）。
NTSTATUS HrxPinSetDeviceState(PKSPIN Pin, KSSTATE ToState, KSSTATE FromState)
{
    PHRX_DEVICE ctx;
    PHRX_PIN_CONTEXT pinCtx;
    HRX_PIN_STREAM_STATS statsSnap = { 0 };
    HRX_STAGE_TIMING convSnap = { 0 };
    HRX_STAGE_TIMING cacheSnap = { 0 };
    HRX_STAGE_TIMING waitSnap = { 0 };
    HRX_STAGE_TIMING schedSnap = { 0 };
    HRX_CONV_CPU_COUNT cpuSnap[HRX_CONV_BANDS_MAX] = { 0 };
    uint32_t bandsSnap = 0u;
    uint32_t waitLongSnap = 0u;
    KIRQL oldIrql;
    uint32_t ownsDma;
    NTSTATUS result = STATUS_SUCCESS;

    PAGED_CODE();
    ctx = (KsPinGetDevice(Pin) != NULL) ? (PHRX_DEVICE)KsPinGetDevice(Pin)->Context : NULL;
    pinCtx = (PHRX_PIN_CONTEXT)Pin->Context;
    if (ctx == NULL || pinCtx == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    switch (ToState) {
    case KSSTATE_ACQUIRE:
        if (FromState != KSSTATE_STOP) {
            break;
        }
        return HrxPinAcquire(Pin, ctx, pinCtx);

    case KSSTATE_PAUSE:
        if (FromState == KSSTATE_RUN) {
            HrxPinTickStop(pinCtx);
            KeFlushQueuedDpcs();
            // 退出 RUN 时同步本段运行期间的环计数，避免随后 PAUSE → STOP 拆流期间硬件继续写入导致的
            // 环溢出误记进本轮采集统计。
            KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
            if (HrxPinOwnsDma(ctx->DmaOwnerToken, pinCtx->DmaClaimToken)) {
                HrxPinSyncRingCounters(&pinCtx->Stats, ctx->DmaRunEpoch,
                                       ctx->Ring.CompletedFrames, ctx->Ring.DropRing);
            }
            KeReleaseSpinLock(&ctx->RingLock, oldIrql);
        }
        break;

    case KSSTATE_RUN:
        if (FromState != KSSTATE_RUN) {
            LARGE_INTEGER due;

            uint32_t firstRun = HrxPinRunEnterFirst(&pinCtx->RunEntered);

            // 进入 RUN 前丢弃 ACQUIRE/PAUSE 预热或暂停期间留在环中未被消费的完成块并对齐环计数基线：
            // 本次 ACQUIRE 之后首次进入 RUN（HrxPinRunEnterFirst）时同时清零预热阶段产生的环溢出
            // 计数，确保首帧即实时新帧且 DropCount 与不连续标志均为 0；从暂停恢复时（即使暂停前
            // 一帧也没有交出）不改已累计的 PictureNumber 与 DropCount。
            KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
            if (HrxPinOwnsDma(ctx->DmaOwnerToken, pinCtx->DmaClaimToken)) {
                HrxRingDiscardDone(&ctx->Ring, firstRun);
                HrxPinStreamStatsSyncBaseline(&pinCtx->Stats, ctx->DmaRunEpoch,
                                              ctx->Ring.CompletedFrames, ctx->Ring.DropRing);
            }
            HrxPinRateReset(&pinCtx->Rate);        // 交帧率从本次 RUN 的第一个样本起计
            KeReleaseSpinLock(&ctx->RingLock, oldIrql);
            HrxPinTimestampReset(&pinCtx->Ts);
            pinCtx->NextBlack = 0ull;
            InterlockedExchange(&pinCtx->TickEnabled, 1);
            due.QuadPart = -(LONGLONG)HrxPinTickPeriod(pinCtx);
            (VOID)KeSetTimer(&pinCtx->NoSignalTimer, due, &pinCtx->NoSignalDpc);
            if (pinCtx->ClockIface == NULL) {
                NTSTATUS status = KsPinGetReferenceClockInterface(Pin,
                                                                  (PIKSREFERENCECLOCK *)&pinCtx->ClockIface);
                if (!NT_SUCCESS(status)) {
                    pinCtx->ClockIface = NULL;
                }
            }
        }
        break;

    case KSSTATE_STOP:
    default:
        {
            LONG wasRunning = InterlockedCompareExchange(&pinCtx->TickEnabled, 0, 0);
            HRX_PIN_RATE_REPORT rateTotal;

            RtlZeroMemory(&rateTotal, sizeof(rateTotal));
            HrxPinTickStop(pinCtx);
            KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
            ownsDma = HrxPinOwnsDma(ctx->DmaOwnerToken, pinCtx->DmaClaimToken);
            if (ownsDma != 0u) {
                ctx->RunningPin = NULL;
                HrxPinKickUnregister(&ctx->KickState, pinCtx->PinSerial);
            }
            KeReleaseSpinLock(&ctx->RingLock, oldIrql);
            if (ownsDma != 0u) {
                result = HrxDmaStop(ctx);
                if (!NT_SUCCESS(result)) {
                    HrxLogLine(HRX_LOG_WARNING,
                               "pin: stop pin %p kept DMA owner token %llu (status 0x%08X);"
                               " new capture is refused until the stop or device resource release succeeds",
                               Pin, (ULONG64)pinCtx->DmaClaimToken, result);
                }
            }
            KeFlushQueuedDpcs();
            KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
            if (ownsDma != 0u) {
                if (wasRunning != 0) {
                    HrxPinSyncRingCounters(&pinCtx->Stats, ctx->DmaRunEpoch,
                                           ctx->Ring.CompletedFrames, ctx->Ring.DropRing);
                }
                statsSnap = pinCtx->Stats;
                convSnap = ctx->ConvTiming;
                cacheSnap = ctx->CacheTiming;
                waitSnap = ctx->WaitTiming;
                schedSnap = ctx->SchedTiming;
                RtlCopyMemory(cpuSnap, ctx->ConvCpu, sizeof(cpuSnap));
                bandsSnap = ctx->ConvBandsUsed;
                waitLongSnap = ctx->ConvWaitLong;
                // 本次 RUN 的交帧总数与用时；最近一秒的读数随采集停止作废（READY 写"没有读数"）。
                HrxPinRateRunTotal(&pinCtx->Rate, &rateTotal);
                ctx->RateLastSecondTime = 0ull;
            }
            HrxPinDmaRelease(&ctx->DmaOwnerToken, pinCtx->DmaClaimToken, NT_SUCCESS(result) ? 1u : 0u);
            KeReleaseSpinLock(&ctx->RingLock, oldIrql);
            if (ownsDma != 0u) {
                HrxLogLine(HRX_LOG_INFO,
                           "pin: stop summary: bands %u, completed %llu, delivered %llu, dropped %llu"
                           " (ring %llu, incomplete %llu, layout %llu, ts_guard %llu),"
                           " stabilize_black %llu,"
                           " conv avg %u us max %u us [%u/%u/%u/%u/%u],"
                           " cache avg %u us max %u us [%u/%u/%u/%u/%u],"
                           " wait avg %u us max %u us [%u/%u/%u/%u/%u],"
                           " sched avg %u us max %u us,"
                           " stall_restart %llu, error_restart %llu",
                           bandsSnap,
                           (ULONG64)statsSnap.CompletedFrames,
                           (ULONG64)statsSnap.PictureNumber,
                           (ULONG64)statsSnap.DropCount,
                           (ULONG64)statsSnap.DropRing,
                           (ULONG64)statsSnap.DropIncomplete,
                           (ULONG64)statsSnap.DropLayout,
                           (ULONG64)statsSnap.DropTsGuard,
                           (ULONG64)statsSnap.StabilizeBlack,
                           HrxPinStageTimingAvgUs(&convSnap), convSnap.MaxUs,
                           convSnap.Bins[0], convSnap.Bins[1], convSnap.Bins[2],
                           convSnap.Bins[3], convSnap.Bins[4],
                           HrxPinStageTimingAvgUs(&cacheSnap), cacheSnap.MaxUs,
                           cacheSnap.Bins[0], cacheSnap.Bins[1], cacheSnap.Bins[2],
                           cacheSnap.Bins[3], cacheSnap.Bins[4],
                           HrxPinStageTimingAvgUs(&waitSnap), waitSnap.MaxUs,
                           waitSnap.Bins[0], waitSnap.Bins[1], waitSnap.Bins[2],
                           waitSnap.Bins[3], waitSnap.Bins[4],
                           HrxPinStageTimingAvgUs(&schedSnap), schedSnap.MaxUs,
                           (ULONG64)statsSnap.StallRestart, (ULONG64)statsSnap.ErrorRestart);
                // 汇总行已经很长，转换所在处理器的计数单独写一行：每条带一组
                // fast/slow/migrated（第 0 条带是处理线程，第 i 条带是工作线程 i；没有用到的条带为
                // 0/0/0），后接等工作线程超过 1 秒的帧数。
                HrxLogLine(HRX_LOG_INFO,
                           "pin: stop conv cpu: bands %u, fast/slow/migrated band0 %u/%u/%u,"
                           " band1 %u/%u/%u, band2 %u/%u/%u, band3 %u/%u/%u, wait_over_1s %u"
                           " (thread affinity 0x%llX, efficiency classes %u..%u)",
                           bandsSnap,
                           cpuSnap[0].Fast, cpuSnap[0].Slow, cpuSnap[0].Migrated,
                           cpuSnap[1].Fast, cpuSnap[1].Slow, cpuSnap[1].Migrated,
                           cpuSnap[2].Fast, cpuSnap[2].Slow, cpuSnap[2].Migrated,
                           cpuSnap[3].Fast, cpuSnap[3].Slow, cpuSnap[3].Migrated,
                           waitLongSnap, (ULONG64)ctx->PinKickCpu.FastMask,
                           ctx->PinKickCpu.MinClass, ctx->PinKickCpu.FastClass);
                // 应用实际收到的帧率：本次 RUN 第一个样本到最后一个样本（[HRX-CAP-AVS] 的"交帧率"）。
                HrxLogLine(HRX_LOG_INFO,
                           "pin: stop rate: %llu sample(s) after the first in %llu ms (%u.%02u fps), input %llu,"
                           " negotiated interval %llu",
                           (ULONG64)rateTotal.Samples, (ULONG64)(rateTotal.Elapsed / 10000ull),
                           rateTotal.CentiFps / 100u, rateTotal.CentiFps % 100u, (ULONG64)rateTotal.Input,
                           (ULONG64)pinCtx->Format.AvgTimePerFrame);
            }
            if (pinCtx->ClockIface != NULL) {
                ((PIKSREFERENCECLOCK)pinCtx->ClockIface)->lpVtbl->Release((PIKSREFERENCECLOCK)pinCtx->ClockIface);
                pinCtx->ClockIface = NULL;
            }
            pinCtx->PlanReady = 0u;
            pinCtx->StartRetry = 0u;
            pinCtx->DmaExpectOpen = 0u;
            HrxPinTimestampReset(&pinCtx->Ts);
            pinCtx->NextBlack = 0ull;
        }
        break;
    }
    return result;
}

// 同一代号内的恢复（处理函数第 1 步之后调用，PASSIVE_LEVEL；规则见 hrx_calc.h 的"同一代号内
// 帧 DMA 停了或不出帧时的恢复"）。代号变化未处理（"停止"忙）时不做，下一次由 HrxPinStreamRule
// 处置。按次序：
// 1. DMA 在引脚没有停它时被关掉（HrxPinDmaLost）：同步环计数，置 StartRetry 立即重试。环已被
//    "中止"时是信号线程一轮里的"停止 DMA"动作（随后通常发布新代号），不计 error_restart；否则
//    是帧 DMA 的 DPC 遇总线错误关了 DMA，计 error_restart。
// 2. DMA 开着却不出帧（HrxPinDmaStall）：写一次原因；满 500 ms 且到了重试时刻时"停止"，成功后
//    同步环计数、计 stall_restart、置 StartRetry 立即重试；"停止"闸忙时推后一个重试间隔。
// 3. 到期的"开始"重试（HrxPinStartRetryDue）。
// 后两种恢复之后的第一张输入画面置不连续标志（ResumePending）。日志同一原因只写第一次，次数见
// 停止时的汇总行。
static VOID HrxPinRecoverSameGeneration(PHRX_DEVICE Ctx, PHRX_PIN_CONTEXT PinCtx, const HRX_SIGNAL *Sig)
{
    ULONGLONG qpc = 0;
    uint64_t now;
    uint64_t lastIdle;
    uint32_t dmaOpen;
    uint32_t aborted;
    uint32_t stall;
    KIRQL oldIrql;
    NTSTATUS status;

    if (HrxPinGenerationChanged(PinCtx->HeldGeneration, Sig->Generation)) {
        return;
    }
    now = KeQueryInterruptTimePrecise(&qpc);
    dmaOpen = (InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0) != 0) ? 1u : 0u;

    if (HrxPinDmaLost(PinCtx->DmaExpectOpen, dmaOpen, 1u)) {
        PinCtx->DmaExpectOpen = 0u;
        KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
        aborted = Ctx->Ring.Aborted;
        HrxPinSyncRingCounters(&PinCtx->Stats, Ctx->DmaRunEpoch,
                               Ctx->Ring.CompletedFrames, Ctx->Ring.DropRing);
        if (aborted == 0u) {
            PinCtx->Stats.ErrorRestart++;
        }
        PinCtx->Stats.ResumePending = 1u;
        KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
        PinCtx->StartRetry = PinCtx->PlanReady;
        PinCtx->StartRetryAt = now;
        if (aborted == 0u) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "pin: dma error stop",
                             "pin: generation %u: the frame DMA was closed without a pin stop (DMA DPC"
                             " error stop), signal locked %u %ux%u, plan %u; black frames until start is"
                             " retried (counted as error_restart in the stop summary)",
                             Sig->Generation, Sig->Locked, Sig->Width, Sig->Height, PinCtx->PlanReady);
        } else {
            HrxLogRejectOnce(HRX_LOG_INFO, "pin: dma aborted",
                             "pin: generation %u: the frame DMA was aborted by the signal thread before"
                             " a new generation was published, plan %u; start is retried until the"
                             " generation changes", Sig->Generation, PinCtx->PlanReady);
        }
    }

    lastIdle = Ctx->DmaIdleTime;
    stall = HrxPinDmaStall((PinCtx->PlanReady != 0u && dmaOpen != 0u) ? 1u : 0u, lastIdle,
                           PinCtx->DmaOpenedAt, now, PinCtx->Format.AvgTimePerFrame);
    if (stall != HRX_PIN_STALL_NONE) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "pin: dma stall",
                         "pin: generation %u: the frame DMA is open but has no DMA idle interrupt since"
                         " %llu (dma opened at %llu, now %llu, frame interval %llu, all 100 ns);"
                         " black frames on the frame cadence, dma stop and start after %llu",
                         Sig->Generation, (ULONG64)lastIdle, (ULONG64)PinCtx->DmaOpenedAt, (ULONG64)now,
                         (ULONG64)PinCtx->Format.AvgTimePerFrame, (ULONG64)HRX_PIN_STALL_RESTART_100NS);
    }
    if (stall == HRX_PIN_STALL_RESTART && now >= PinCtx->StartRetryAt) {
        status = HrxDmaStop(Ctx);
        if (status == STATUS_DEVICE_BUSY) {
            PinCtx->StartRetryAt = KeQueryInterruptTimePrecise(&qpc) + HRX_PIN_START_RETRY_100NS;
            HrxLogRejectOnce(HRX_LOG_WARNING, "pin: dma stall stop busy",
                             "pin: generation %u: dma stop for the stalled frame DMA returned 0x%08X"
                             " (single-flight gate busy); retried after %llu (100 ns)",
                             Sig->Generation, status, (ULONG64)HRX_PIN_START_RETRY_100NS);
        } else {
            PinCtx->DmaExpectOpen = 0u;
            KeAcquireSpinLock(&Ctx->RingLock, &oldIrql);
            HrxPinSyncRingCounters(&PinCtx->Stats, Ctx->DmaRunEpoch,
                                   Ctx->Ring.CompletedFrames, Ctx->Ring.DropRing);
            PinCtx->Stats.StallRestart++;
            PinCtx->Stats.ResumePending = 1u;
            KeReleaseSpinLock(&Ctx->RingLock, oldIrql);
            PinCtx->StartRetry = PinCtx->PlanReady;
            PinCtx->StartRetryAt = 0ull;
            HrxLogRejectOnce(HRX_LOG_WARNING, "pin: dma stall restart",
                             "pin: generation %u: the stalled frame DMA was stopped (0x%08X) and start is"
                             " retried (counted as stall_restart in the stop summary)",
                             Sig->Generation, status);
        }
        dmaOpen = (InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0) != 0) ? 1u : 0u;
    }

    now = KeQueryInterruptTimePrecise(&qpc);
    if (HrxPinStartRetryDue(PinCtx->StartRetry, PinCtx->PlanReady, 1u, dmaOpen, PinCtx->StartRetryAt, now)) {
        status = HrxPinStartDma(Ctx, PinCtx);
        HrxLogRejectOnce(HRX_LOG_INFO, "pin: start retry",
                         "pin: generation %u: start retried by the process function -> 0x%08X,"
                         " dma open %u, retry again %u", Sig->Generation, status,
                         PinCtx->DmaExpectOpen, PinCtx->StartRetry);
    }
}

// 处理函数（KSPIN_DISPATCH 的 Process，PASSIVE_LEVEL）：循环处理领先边沿，直到队列耗尽、
// 无可交出内容或出错。
NTSTATUS HrxPinProcess(PKSPIN Pin)
{
    PHRX_DEVICE ctx;
    PHRX_PIN_CONTEXT pinCtx;
    PKSSTREAM_POINTER leading;
    HRX_SIGNAL sig;
    uint64_t lockedSince;
    uint32_t inputReady;
    uint32_t genSame;
    uint32_t pathOpen;
    uint32_t stalled;
    ULONGLONG qpc = 0;
    uint64_t frameStart;
    uint64_t now;
    KIRQL oldIrql;
    NTSTATUS status;

    PAGED_CODE();
    frameStart = KeQueryInterruptTimePrecise(&qpc);
    ctx = (KsPinGetDevice(Pin) != NULL) ? (PHRX_DEVICE)KsPinGetDevice(Pin)->Context : NULL;
    pinCtx = (PHRX_PIN_CONTEXT)Pin->Context;
    if (ctx == NULL || pinCtx == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
    inputReady = HrxPinOwnsDma(ctx->DmaOwnerToken, pinCtx->DmaClaimToken) && ctx->RunningPin == Pin;
    KeReleaseSpinLock(&ctx->RingLock, oldIrql);
    if (inputReady == 0u) {
        return STATUS_PENDING;
    }

    KeAcquireSpinLock(&ctx->SigLock, &oldIrql);
    sig = ctx->Signal;
    lockedSince = ctx->SignalLockedSince;
    KeReleaseSpinLock(&ctx->SigLock, oldIrql);

    // 第 1 步：信号代号变化时按 HrxPinStreamRule 停、建、开（无信号时停而不开）。
    if (HrxPinGenerationChanged(pinCtx->HeldGeneration, sig.Generation)) {
        if (HrxPinRestartForSignal(ctx, pinCtx, &sig)) {
            HrxFilterCacheUpdateQueue(ctx);
        }
        KeAcquireSpinLock(&ctx->SigLock, &oldIrql);
        sig = ctx->Signal;
        lockedSince = ctx->SignalLockedSince;
        KeReleaseSpinLock(&ctx->SigLock, oldIrql);
    }
    // 第 1 步之二：同一代号内的恢复（hrx_calc.h 的"同一代号内帧 DMA 停了或不出帧时的恢复"）。
    HrxPinRecoverSameGeneration(ctx, pinCtx, &sig);

    // 输入画面可交出：锁定满 1 秒且受支持、计划已建成、帧 DMA 已打开。代号变化尚未处理（"停止"
    // 忙）或 DMA 没有打开时按黑帧节拍交黑帧，不空等。DMA 开着却不出帧时（stalled）没有完成帧
    // 的那几轮同样按黑帧节拍补交黑帧。
    now = KeQueryInterruptTimePrecise(&qpc);
    genSame = HrxPinGenerationChanged(pinCtx->HeldGeneration, sig.Generation) ? 0u : 1u;
    pathOpen = (pinCtx->PlanReady != 0u && genSame != 0u &&
                InterlockedCompareExchange(&ctx->DmaOpen, 0, 0) != 0) ? 1u : 0u;
    inputReady = HrxPinInputReady(&sig, HrxPinLockHeld100ns(&sig, lockedSince, now));
    if (pathOpen == 0u) {
        inputReady = 0u;
    }
    stalled = (HrxPinDmaStall(pathOpen, ctx->DmaIdleTime, pinCtx->DmaOpenedAt, now,
                              pinCtx->Format.AvgTimePerFrame) != HRX_PIN_STALL_NONE) ? 1u : 0u;

    // 进入循环前获取并锁定领先边沿流指针（ks.h KsPinGetLeadingEdgeStreamPointer）：队列为空或
    // 加锁失败时返回 STATUS_PENDING。循环内丢弃帧时直接复用该锁定指针；KsStreamPointerAdvance
    // 返回 STATUS_SUCCESS 时已将指针推进到下一帧并保持锁定，返回错误时已先解锁再推进失败，无需再解锁。
    leading = KsPinGetLeadingEdgeStreamPointer(Pin, KSSTREAM_POINTER_STATE_LOCKED);
    if (leading == NULL) {
        return STATUS_PENDING;
    }

    for (;;) {
        PKS_FRAME_INFO frameInfo = NULL;
        PUCHAR dst;
        uint32_t stride;
        int block;
        HRX_RING_TAKEN taken;
        HRX_FRAME_LAYOUT dmaLayout;
        uint32_t layoutMismatch = 0u;
        uint32_t blockBytes = 0u;
        uint32_t tickDue;
        uint32_t frameReady;
        uint64_t blackTime = 0ull;
        uint32_t action;
        int64_t presentationTime = 0;
        uint32_t convUs = 0u;
        uint32_t cacheUs = 0u;
        uint32_t waitUs = 0u;
        uint32_t schedUs = 0u;
        uint32_t convCpuStart[HRX_CONV_BANDS_MAX] = { 0u };
        uint32_t convCpuEnd[HRX_CONV_BANDS_MAX] = { 0u };
        uint32_t convBands = 0u;
        uint32_t convBandMask = 0u;
        uint32_t convWaitLong = 0u;
        uint32_t band;
        uint64_t pictureNumber;
        uint64_t dropCount;
        uint32_t discontinuity;

        // 输出地址取流指针的 OffsetOut.Data：本引脚不置 KSPIN_FLAG_GENERATE_MAPPINGS，此时 Data 是
        // 写出数据的缓冲、Remaining 是其后可写的字节数，两者同属 OffsetOut（ks.h 的
        // KSSTREAM_POINTER_OFFSET；ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/
        // ns-ks-_ksstream_pointer_offset.md 的 Data 与 Remaining）。本循环每帧从帧首开始写，取值与
        // StreamHeader->Data 相同。为 NULL 时这一帧没有数据区：照 avshws 的 CCapturePin::Process
        // 跳过它（DataUsed 记 0 交出），写一次原因；推进的返回值按第 7 步同样处理。
        dst = (PUCHAR)leading->OffsetOut.Data;
        if (dst == NULL) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "pin: frame data null",
                             "pin: leading edge frame has no data buffer (OffsetOut.Data NULL,"
                             " remaining %u bytes); the frame is returned with DataUsed 0",
                             leading->OffsetOut.Remaining);
            leading->StreamHeader->DataUsed = 0u;
            status = KsStreamPointerAdvance(leading);
            if (status == STATUS_DEVICE_NOT_READY) {
                return STATUS_SUCCESS;
            }
            if (!NT_SUCCESS(status)) {
                return status;
            }
            frameStart = KeQueryInterruptTimePrecise(&qpc);
            continue;
        }
        if (leading->OffsetOut.Remaining < pinCtx->Format.SizeImage) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "pin: frame size",
                             "pin: leading edge frame is %u bytes, want %u (allocator framing"
                             " mismatch)", leading->OffsetOut.Remaining, pinCtx->Format.SizeImage);
            KsStreamPointerUnlock(leading, FALSE);
            return STATUS_PENDING;
        }
        if (leading->StreamHeader->Size >= sizeof(KSSTREAM_HEADER) + sizeof(KS_FRAME_INFO)) {
            frameInfo = (PKS_FRAME_INFO)(leading->StreamHeader + 1);
        }

        // 第 2 步：取帧并同步环内部丢帧计数（持 RingLock，与 DMA 的 DPC 互斥）。
        KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
        dmaLayout = ctx->DmaLayout;
        block = HrxDmaRingTake(ctx, &taken);
        HrxPinSyncRingCounters(&pinCtx->Stats, ctx->DmaRunEpoch,
                               ctx->Ring.CompletedFrames, ctx->Ring.DropRing);
        if (block >= 0 && pinCtx->PlanReady != 0u &&
            !HrxPinLayoutMatches(&pinCtx->Plan.SrcLayout, &dmaLayout, ctx->Bufs[block].Bytes)) {
            blockBytes = ctx->Bufs[block].Bytes;
            HrxDmaRingReturn(ctx, (uint32_t)block);
            ctx->Ring.Dropped++;
            HrxPinRecordDrop(&pinCtx->Stats, HRX_DROP_REASON_LAYOUT);
            layoutMismatch = 1u;
        }
        KeReleaseSpinLock(&ctx->RingLock, oldIrql);
        if (layoutMismatch != 0u) {
            const HRX_FRAME_LAYOUT *plan = &pinCtx->Plan.SrcLayout;

            HrxLogRejectOnce(HRX_LOG_WARNING, "pin: frame layout",
                             "pin: frame layout changed: plan %ux%u color %u Y %u UV %u/%u/%u bytes %u;"
                             " DMA %ux%u color %u Y %u UV %u/%u/%u bytes %u, block bytes %u"
                             " -> STATUS_PENDING; the next signal generation rebuilds the plan",
                             plan->Width, plan->Height, plan->ColorFormat, plan->YStride,
                             plan->UvOffset, plan->UvStride, plan->UvRows, plan->BufferBytes,
                             dmaLayout.Width, dmaLayout.Height, dmaLayout.ColorFormat, dmaLayout.YStride,
                             dmaLayout.UvOffset, dmaLayout.UvStride, dmaLayout.UvRows,
                             dmaLayout.BufferBytes, blockBytes);
            KsStreamPointerUnlock(leading, FALSE);
            return STATUS_PENDING;
        }
        // 没有完成帧且交不出输入画面（或 DMA 开着却不出帧）时按黑帧节拍判定此刻要不要交黑帧
        // （HrxPinBlackDue 会推进节拍，只在这种情形下调用）。取到完成帧时按原样交输入画面。
        tickDue = 0u;
        frameReady = (block < 0 && stalled != 0u) ? 0u : inputReady;
        if (block < 0 && frameReady == 0u) {
            tickDue = HrxPinBlackDue(&pinCtx->NextBlack, KeQueryInterruptTimePrecise(&qpc),
                                     pinCtx->Format.AvgTimePerFrame, &blackTime);
        }
        action = HrxPinFrameAction(block, taken.MaybeIncomplete, frameReady, tickDue);

        // 第 6 步：都没有，返回 STATUS_PENDING（设计"处理函数"的次序）。
        if (action == HRX_PIN_ACT_PENDING) {
            KsStreamPointerUnlock(leading, FALSE);
            return STATUS_PENDING;
        }
        if (action == HRX_PIN_ACT_DROP_CONTINUE) {
            KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
            ctx->Ring.Dropped++;
            HrxDmaRingReturn(ctx, (uint32_t)block);
            HrxPinRecordDrop(&pinCtx->Stats, HRX_DROP_REASON_INCOMPLETE);
            KeReleaseSpinLock(&ctx->RingLock, oldIrql);
            continue;
        }

        // 第 3 步：在像素转换之前先计算并校验流时间戳：时间倒退或相邻差不足半个协商帧间隔的样本直接丢弃，
        // 避免无谓的整帧像素转换，并防止在 60 tbn 下产生重复的 DTS。
        if (pinCtx->ClockIface != NULL) {
            uint64_t frameTime = (action == HRX_PIN_ACT_FRAME || action == HRX_PIN_ACT_DROP_BLACK)
                                 ? taken.IsrTime
                                 : blackTime;

            if (pinCtx->Ts.AnchorValid == 0u) {
                LONGLONG correlatedSystem;
                LONGLONG streamNow = ((PIKSREFERENCECLOCK)pinCtx->ClockIface)->lpVtbl->GetCorrelatedTime(
                    (PIKSREFERENCECLOCK)pinCtx->ClockIface, &correlatedSystem);
                uint64_t interruptNow = KeQueryInterruptTimePrecise(&qpc);

                HrxPinTimestampAnchor(&pinCtx->Ts, streamNow, interruptNow);
            }
            if (!HrxPinTimestampNext(&pinCtx->Ts, frameTime, pinCtx->Format.AvgTimePerFrame,
                                     &presentationTime)) {
                int64_t lastPts = pinCtx->Ts.LastPresentation;
                uint64_t minStep = HrxPinTimestampMinStep(pinCtx->Format.AvgTimePerFrame);
                uint32_t isRealDrop;

                if (block >= 0) {
                    HrxPinBlackDefer(&pinCtx->NextBlack, frameTime, pinCtx->Format.AvgTimePerFrame);
                }
                KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
                isRealDrop = HrxPinRecordTsGuard(&pinCtx->Stats, action);
                if (block >= 0) {
                    if (isRealDrop != 0u) {
                        ctx->Ring.Dropped++;
                    }
                    HrxDmaRingReturn(ctx, (uint32_t)block);
                }
                KeReleaseSpinLock(&ctx->RingLock, oldIrql);
                if (isRealDrop != 0u) {
                    HrxLogRejectOnce(HRX_LOG_WARNING, "pin: timestamp guard",
                                     "pin: sample dropped by timestamp guard (frame time %llu,"
                                     " last presentation %lld, min step %llu)",
                                     (ULONG64)frameTime, (LONGLONG)lastPts, (ULONG64)minStep);
                }
                if (block >= 0) {
                    continue;
                }
                KsStreamPointerUnlock(leading, FALSE);
                return STATUS_PENDING;
            }
        }

        stride = HrxPinStride((frameInfo != NULL) ? frameInfo->lSurfacePitch : 0,
                              pinCtx->Format.Subtype, pinCtx->Format.Width);
        if (stride == 0u) {
            stride = pinCtx->Format.SizeImage / pinCtx->Format.Height;
        }

        if (action == HRX_PIN_ACT_FRAME) {
            // 第 4 步：先对完成帧做整块缓存失效（整块一次，在派发条带之前），再分带并行地直接从
            // 可缓存帧缓冲转换到领先边沿数据区，全部条带做完才往下走；CPU（处理线程与工作线程）
            // 严格只读帧缓冲、绝不产生脏行，归还前不再重复刷写。分别记下转换（派发前到全部条带
            // 做完的墙钟，即这一帧转换的关键路径）、缓存失效、本轮处理起点到转换前 c0 的等待，
            // 以及完成帧中断时刻到 c0 的调度延迟。
            ULONGLONG c0, c1, c2;

            HrxPinBlackDefer(&pinCtx->NextBlack, taken.IsrTime, pinCtx->Format.AvgTimePerFrame);
            c0 = KeQueryInterruptTimePrecise(&qpc);
            HrxDmaCacheSyncForCpu(ctx, (uint32_t)block);
            c1 = KeQueryInterruptTimePrecise(&qpc);
            pinCtx->Plan.OutStride = stride;
            convBands = HrxPinConvBanded(ctx, &pinCtx->Plan, ctx->Bufs[block].Virtual,
                                         (PUCHAR)ctx->Bufs[block].Virtual + pinCtx->Plan.SrcLayout.UvOffset,
                                         dst, convCpuStart, convCpuEnd, &convBandMask, &convWaitLong);
            c2 = KeQueryInterruptTimePrecise(&qpc);

            convUs = HrxElapsedUs32(c1, c2);
            cacheUs = HrxElapsedUs32(c0, c1);
            waitUs = HrxElapsedUs32(frameStart, c0);
            schedUs = HrxElapsedUs32(taken.IsrTime, c0);
        } else {
            // 第 5 步：无信号黑帧直接写入应用缓冲；稳定期内替换黑帧的完成块归还缓冲环，
            // 单独计入 stabilize_black，不计入 dropped。
            HrxConvFillBlack(pinCtx->Format.Subtype, pinCtx->Format.Width, pinCtx->Format.Height,
                             stride, (pinCtx->Format.Subtype == HRX_MODE_FMT_RGB32) ? 1u : 0u, dst);
            if (action == HRX_PIN_ACT_DROP_BLACK) {
                HrxPinBlackDefer(&pinCtx->NextBlack, taken.IsrTime, pinCtx->Format.AvgTimePerFrame);
            }
        }

        // 在 RingLock 内统一完成块归还、分段耗时直方图累计、稳定期计数、交出计数、不连续标志消费及快照拷出。
        KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
        if (action == HRX_PIN_ACT_FRAME) {
            HrxPinStageTimingRecord(&ctx->ConvTiming, convUs);
            HrxPinStageTimingRecord(&ctx->CacheTiming, cacheUs);
            HrxPinStageTimingRecord(&ctx->WaitTiming, waitUs);
            HrxPinStageTimingRecord(&ctx->SchedTiming, schedUs);
            for (band = 0u; band < convBands && band < HRX_CONV_BANDS_MAX; band++) {
                if ((convBandMask & (1u << band)) != 0u) {
                    HrxConvCpuCountRecord(&ctx->ConvCpu[band], ctx->CpuClass, ctx->CpuPresentMask,
                                          ctx->PinKickCpu.FastClass, convCpuStart[band], convCpuEnd[band]);
                }
            }
            if (convBands > ctx->ConvBandsUsed) {
                ctx->ConvBandsUsed = convBands;
            }
            ctx->ConvWaitLong += convWaitLong;
            HrxDmaRingReturn(ctx, (uint32_t)block);
        } else if (action == HRX_PIN_ACT_DROP_BLACK) {
            HrxDmaRingReturn(ctx, (uint32_t)block);
            HrxPinRecordStabilizeBlack(&pinCtx->Stats);
        }
        // 最近一秒的交帧读数（hrx_calc.h 的 HrxPinRateRecord）：每满一秒结算一次存进设备上下文，诊断
        // 属性 READY 随时读得到（[HRX-CAP-AVS] 的"交帧率"）。
        {
            HRX_PIN_RATE_REPORT rateReport;
            uint64_t rateNow = KeQueryInterruptTimePrecise(&qpc);

            if (HrxPinRateRecord(&pinCtx->Rate, rateNow, (action == HRX_PIN_ACT_FRAME) ? 1u : 0u,
                                 (action == HRX_PIN_ACT_FRAME) ? convUs : 0u, pinCtx->Stats.DropCount,
                                 ctx->Ring.FifoOverflow, &rateReport) != 0u) {
                ctx->RateLastSecond = rateReport;
                ctx->RateLastSecondTime = rateNow;
            }
        }
        pinCtx->Stats.PictureNumber++;
        discontinuity = HrxPinConsumeSampleDiscontinuity(&pinCtx->Stats,
                                                         (action == HRX_PIN_ACT_FRAME) ? 1u : 0u);
        pictureNumber = pinCtx->Stats.PictureNumber;
        dropCount = pinCtx->Stats.DropCount;
        KeReleaseSpinLock(&ctx->RingLock, oldIrql);

        // 第 7 步：填写流头与 KS_FRAME_INFO；自上一交出样本以来发生过丢帧时置不连续标志，否则清除残留位。
        leading->StreamHeader->DataUsed = pinCtx->Format.SizeImage;
        if (discontinuity != 0u) {
            leading->StreamHeader->OptionsFlags |= KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY;
        } else {
            leading->StreamHeader->OptionsFlags &= ~KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY;
        }
        if (pinCtx->ClockIface != NULL) {
            leading->StreamHeader->PresentationTime.Time = presentationTime;
            leading->StreamHeader->PresentationTime.Numerator = 1;
            leading->StreamHeader->PresentationTime.Denominator = 1;
            leading->StreamHeader->Duration = (LONGLONG)pinCtx->Format.AvgTimePerFrame;
            leading->StreamHeader->OptionsFlags |= KSSTREAM_HEADER_OPTIONSF_TIMEVALID |
                                                   KSSTREAM_HEADER_OPTIONSF_DURATIONVALID;
        } else {
            leading->StreamHeader->PresentationTime.Time = 0;
            leading->StreamHeader->OptionsFlags &= ~(KSSTREAM_HEADER_OPTIONSF_TIMEVALID |
                                                     KSSTREAM_HEADER_OPTIONSF_DURATIONVALID);
        }
        if (frameInfo != NULL) {
            frameInfo->ExtendedHeaderSize = sizeof(KS_FRAME_INFO);
            frameInfo->dwFrameFlags = KS_VIDEO_FLAG_FRAME;
            frameInfo->PictureNumber = (LONGLONG)pictureNumber;
            frameInfo->DropCount = (LONGLONG)dropCount;
        }

        // 第 7 步：交出该帧。KsStreamPointerAdvance 返回 STATUS_SUCCESS 时已指向下一帧并保持锁定；
        // 返回 STATUS_DEVICE_NOT_READY（队尾）或其他重锁错误时 AVStream 已在推进前解锁，直接返回。
        // 同一循环后续帧的等待起点取上一帧 KsStreamPointerAdvance 返回时刻，不重复计入上一帧转换耗时。
        status = KsStreamPointerAdvance(leading);
        if (status == STATUS_DEVICE_NOT_READY) {
            return STATUS_SUCCESS;
        }
        if (!NT_SUCCESS(status)) {
            return status;
        }
        frameStart = KeQueryInterruptTimePrecise(&qpc);
    }
}
