// dispout_hwfq_k.h：硬件翻转队列的内核侧实体（dispout_hwfq.c）的跨文件原型与三个 DDI。
// 文档：DSP-SCAN-HWFQ
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 判定与格式的纯函数在 dispout_hwfq.h（不含内核头，进主机单测 hosttest_hwfq）；本头只声明需要内核类型与
// RKG_DISP 的部分，因此只由内核的编译单元包含。DDI 实体只在级别不低于 3.0 时编入：2.9 的槽位在低档由
// ddi.c 的记录桩作答。
#pragma once

#include "dispout.h"

// 建上下文（RkgDispCreate）与销毁上下文（RkgDispDestroy）时清空本模块的一段：每源每层的日志环、中断目标、
// 冻结位与计数。只清驱动自己的记录，不访问系统给的日志缓冲。
VOID RkgDispHwfqReset(_Inout_ PRKG_DISP Disp);

// 记一条翻页日志（生效记账在中断同步里或 ISR 里调用，任意 IRQL，不拿锁、不分配、不写日志行）：
// 未声明、编号为 0、冻结时什么也不做；没有缓冲时计 dropped 并置待写位；否则写一条并推进下标，
// 按时刻是否为 0 计已显示或已取消。编号与系统一致用 64 位。
VOID RkgDispHwfqLogRetire(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer, _In_ ULONG64 PresentId,
                          _In_ ULONG64 Timestamp);

// 把设备中断级积累的待写原因行写出来（DPC 里调，DISPATCH）。原型在 dispout.h 的日志一节：dispout_irq.c 的
// RkgDispDpc 要调它，而那个文件只包含 dispout.h 一类头。每源每层第一次没有缓冲而丢弃、两个中断级的 DDI 的两种
// 原因、以及没有显示上下文时的第一次调用各有第一行；"已经写过"的位在写出时才置。

#if RKG_DDI_LEVEL >= 30
// 2.9 的三个槽位：日志缓冲（PASSIVE）、日志写指针与中断目标（设备中断级）。
NTSTATUS RkgDispHwfqSetFlipQueueLogBuffer(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETFLIPQUEUELOGBUFFER pArgs);
NTSTATUS RkgDispHwfqUpdateFlipQueueLog(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_UPDATEFLIPQUEUELOG pArgs);
NTSTATUS RkgDispHwfqSetInterruptTargetPresentId(IN_CONST_HANDLE hAdapter,
                                                IN_CONST_PDXGKARG_SETINTERRUPTTARGETPRESENTID pArgs);
#endif
