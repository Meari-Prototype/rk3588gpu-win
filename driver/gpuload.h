// gpuload.h：GPU 负载统计——忙 / 闲两态按 QPC 累计、取样时交出忙时间与总时间再清零。
// 文档：KMD-PWR-DVFS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 diaginfo.h：不引用 ntddk.h / rk3588gpu.h，内核（submit.c、iface.c）与主机单测（test/hosttest_core.c）
// 编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。只做纯计算：不访问锁、不读写寄存器。
//
// 规则见 docs/kmd/power/dvfs/design.md 的"负载统计"一节。状态只有忙与闲：状态变化时把上一状态的持续时间计入对应的
// 累计；同一状态重复置位不重复计时。时间单位 100 ns，与 GpuNow100ns（KeQueryInterruptTimePrecise）相同。
// 忙的起点是调度线程写队列门铃寄存器，终点是固件的 GLB_IDLE 事件。固件在全部任务组空闲 800 µs 之后才置 GLB_IDLE，因此
// 每段忙时间最多多计 0.8 ms：偏差使算出的负载偏高，不会掩盖性能不足 [推断]。
#pragma once

#include "rk3588gpu_wddm.h"

#define GPU_LOAD_LOG_MS  60000u          // 汇总周期：每 60 s 写一行 'I' 级负载汇总
#define GPU_LOAD_LOG_100NS (600000000ull) // 同上，换成 100 ns 单位（60 s）

// 累计量与当前状态。字段只在持有调用方的自旋锁时读写（调度线程与 GLB_IDLE 的 DPC 共用那一把）。
typedef struct _GPU_LOAD {
  uint64_t Busy100ns;   // 上次取样以来累计的忙时间
  uint64_t Idle100ns;   // 上次取样以来累计的闲时间
  uint64_t Since;       // 当前状态的起点（100 ns）；Started = 0 时无意义
  uint32_t Changes;     // 上次取样以来的忙 / 闲变化次数
  uint32_t Busy;        // 1 = 当前忙，0 = 当前闲
  uint32_t Started;     // Since 是否有效
} GPU_LOAD;

// 从 Now 起按闲起算。已经在计时就不动（重复调用不重置当前状态）。
static __inline void
GpuLoadBegin (GPU_LOAD *L, uint64_t Now)
{
  if (L->Started == 0) {
    L->Started = 1;
    L->Since = Now;
  }
}

// 把当前状态的持续时间并入累计。Now 早于起点（时钟不会倒退，防御用）时不并入。
static __inline void
GpuLoadElapsed (GPU_LOAD *L, uint64_t Now)
{
  if (L->Started == 0) {
    return;
  }
  if (Now > L->Since) {
    if (L->Busy != 0) {
      L->Busy100ns += Now - L->Since;
    } else {
      L->Idle100ns += Now - L->Since;
    }
  }
  L->Since = Now;
}

// 记一次状态。Busy 非 0 为忙（写门铃寄存器），0 为闲（GLB_IDLE）。返回 1 = 状态变了，0 = 同一状态重复置位。
// 第一次置位之前没有起点，从 Now 起算，之前的时间不计入任何一边。
static __inline int
GpuLoadMark (GPU_LOAD *L, int Busy, uint64_t Now)
{
  uint32_t New = (Busy != 0) ? 1u : 0u;

  if (L->Started == 0) {
    GpuLoadBegin(L, Now);
    L->Busy = New;
    L->Changes++;
    return 1;
  }
  if (L->Busy == New) {
    return 0;
  }
  GpuLoadElapsed(L, Now);
  L->Busy = New;
  L->Changes++;
  return 1;
}

// 忙时间占的比例（0～100，向下取整）。总时间为 0 时返回 0。
static __inline uint32_t
GpuLoadPercent (uint64_t Busy100ns, uint64_t Total100ns)
{
  return (Total100ns == 0) ? 0u : (uint32_t)((Busy100ns * 100u) / Total100ns);
}

// 取样：并入当前这一段，交出上次取样以来的忙时间、总时间、忙比例与状态变化次数，然后把累计与变化次数清零。
// 当前状态保持不变，起点设为 Now，因此下一次取样从这一刻起算，不会把两段之间的时间丢掉。
static __inline void
GpuLoadSample (GPU_LOAD *L, uint64_t Now, uint64_t *Busy100ns, uint64_t *Total100ns, uint32_t *Percent, uint32_t *Changes)
{
  if (L->Started == 0) {
    GpuLoadBegin(L, Now);
  }
  GpuLoadElapsed(L, Now);
  *Busy100ns = L->Busy100ns;
  *Total100ns = L->Busy100ns + L->Idle100ns;
  *Percent = GpuLoadPercent(*Busy100ns, *Total100ns);
  *Changes = L->Changes;
  L->Busy100ns = 0;
  L->Idle100ns = 0;
  L->Changes = 0;
  L->Since = Now;
}
