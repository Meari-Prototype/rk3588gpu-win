// preemptplan.h：抢占的应答时机。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-PRMT
//
// 编译约束同 suspack.h：不引用 ntddk.h 与 render.h，内核（submit.c）与主机单测（test/hosttest_sched.c）编同一份；
// 定宽整数取 rk3588gpu_wddm.h 的双模式定义。输入是调用方取的快照，这里只做判定：不访问锁、不读写寄存器、不解引用指针。
//
// 背景：
//  - 系统的调度器在一个节点上已提交的包没有完成、又要让另一个上下文（分页包所在的系统上下文、桌面合成等）先执行时，
//    调 PreemptCommand。驱动的应答是 DMA_PREEMPTED：LastCompletedFenceId 之后的包已被抢占、不在硬件上执行
//    [SDK: shared/d3dkmddi.h 的 DmaPreempted]；之后系统提交那个上下文的包，再按原序重提交被抢占的包。
//  - 本驱动应答之前切下退役表里没完成的项扣在所属组上，对仍在槽上执行被切下包的组发 CSG SUSPEND，这些组都离槽之后
//    才应答（RkgPreemptSuspendWanted、RkgPreemptAnswerReady）。重提交到来时按原序认领，组回槽从停下的地方继续。
//  - 应答之后，被切下包的组都已离槽（确认离槽、挂起时发现 CS 故障而终止、到回报期限升级为终止），随后的分页包改页表
//    或在 CPU 上读写显存内容时没有被抢占而仍在执行的组，分页记录执行前不再另行挂起。预留区不可达的组不能挂起（挂起时
//    固件写回 CS 现场会出页错误），留在槽上执行到完成，与分页包并行。
#pragma once

#include "rk3588gpu_wddm.h"

// ---- 抢占的应答（submit.c 的 RkgSchedPreemptTake 与 RkgRetireAdvanceLocked） ----

// 一个在槽组要不要因这次抢占挂起：WDDM 组、ACTIVE、未完成作业里有被切下（保留）的包。没有被切下的包仍在执行时
// 不用停：系统知道它在执行。
static __inline uint32_t
RkgPreemptSuspendWanted (uint32_t Wddm, uint32_t Active, uint32_t HeldInFlight)
{
  return (Wddm != 0u && Active != 0u && HeldInFlight != 0u) ? 1u : 0u;
}

// 现在能不能报 DMA_PREEMPTED：有等待中的抢占、退役表已空（切点之前的完成都已报出），并且带抢占位的挂起请求都已收尾
// （SuspWaits 为 0：组确认离槽、挂起时发现 CS 故障而终止、到回报期限升级为终止）。
static __inline uint32_t
RkgPreemptAnswerReady (uint32_t Waiting, uint32_t RetireEmpty, int32_t SuspWaits)
{
  return (Waiting != 0u && RetireEmpty != 0u && SuspWaits <= 0) ? 1u : 0u;
}
