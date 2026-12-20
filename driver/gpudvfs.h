// gpudvfs.h：按负载选档的纯函数——devfreq 的 simple_ondemand 调速器（上限 45%、回差 5%），取不低于目标的最低档，
//   结果夹在工具设定的范围与上限档、温控上限档之内；稳定功耗状态固定为上限档。
// 文档：KMD-PWR-DVFS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 gpuclk.h：不引用 WDK 头，内核（device.c）与主机单测（test/hosttest_core.c 的 KMD-PWR-DVFS 组）编同一份。
// 规则见 docs/kmd/power/dvfs/design.md 的"选档"一节；阈值的出处见 docs/kmd/power/dvfs/platform.md 的
// "负载统计的参照"（panthor：上限 45%、回差 5%、周期 50 ms）。只做纯计算：不访问锁与寄存器，不读注册表。
#pragma once

#include "gpuclk.h"     // GPU_CLK_SEL、GpuClkTable：档位表的唯一来源

#define GPU_DVFS_PERIOD_MS        50u    // 选档周期；约 3 帧，与 panthor 相同
#define GPU_DVFS_UP_PERCENT       45u    // upthreshold：负载高于它（不含 45%）时选上限档
#define GPU_DVFS_DOWN_DIFF        5u     // downdifferential：负载高于 45% − 5% = 40%（不含 40%）时保持当前档
#define GPU_DVFS_KEEP_PERCENT     (GPU_DVFS_UP_PERCENT - GPU_DVFS_DOWN_DIFF)          // 40
#define GPU_DVFS_TARGET_DIV       (GPU_DVFS_UP_PERCENT - GPU_DVFS_DOWN_DIFF / 2u)     // 整数运算 45 − 2 = 43
#define GPU_DVFS_THERMAL_NONE_MHZ 750u   // 单测用：没有温控上限时的取值，即档位表的最高一档

// 档位表的档数
#define GPU_DVFS_TIERS (sizeof(GpuClkTable) / sizeof(GpuClkTable[0]))

// 表里不低于 Mhz 的最低一档；没有更高的档时取最高一档。Mhz 可以不是表内的值。
static CSF_U32
GpuDvfsTierAtLeast (CSF_U32 Mhz)
{
  CSF_U32 i;

  for (i = 0; i < GPU_DVFS_TIERS; i++) {
    if (GpuClkTable[i].Mhz >= Mhz) {
      return GpuClkTable[i].Mhz;
    }
  }
  return GpuClkTable[GPU_DVFS_TIERS - 1].Mhz;
}

// 表里不高于 Mhz 的最高一档；比最低档还低时取最低一档。用于把结果夹到上限档与温控上限档。
static CSF_U32
GpuDvfsTierAtMost (CSF_U32 Mhz)
{
  CSF_U32 i;

  for (i = GPU_DVFS_TIERS; i > 0; i--) {
    if (GpuClkTable[i - 1].Mhz <= Mhz) {
      return GpuClkTable[i - 1].Mhz;
    }
  }
  return GpuClkTable[0].Mhz;
}

// 选档，按 simple_ondemand 的整数式 [参考: ext-src/linux-7.4-rc1-files/drivers/devfreq/governor_simpleondemand.c:44-81]：
//   总时间为 0 → 最高（DEVFREQ_MAX_FREQ）；Busy × 100 > Total × 45 → 最高；当前频率为 0 → 最高；
//   Busy × 100 > Total × 40 → 保持当前档；其余目标 = Busy × Cur ÷ Total（向下取整）× 100 ÷ 43（向下取整）。
// 目标交给档位表取不低于它的一档（devfreq 缺省标志下 devfreq_recommended_opp 取 ceil）。
// "最高"与结果都夹在频率范围之内（devfreq_get_freq_range）：上限 = 上限档与温控上限档中的较小者，
// 下限 = 工具设定的档（ToolMhz，0 = 没有设定），下限高于上限时按上限——温控优先于工具设定。
// Linux 为防 32 位溢出在 Busy、Total 不小于 2^24 时各右移 7 位；这里全程 64 位运算，不需要。
// 参数：CurMhz 当前档；Busy/Total 上一次取样以来的忙时间与总时间（100 ns）；UpperMhz 上限档（注册表 GpuClockMHz）；
// ThermalMhz 温控上限档（单测用 GPU_DVFS_THERMAL_NONE_MHZ 表示没有上限）；Fixed 非 0 = 稳定功耗状态：固定为上限
// （仍受温控）；ToolMhz 工具经 0xE06 设定的档（devfreq 的用户 min = max = 该档）。
static CSF_U32
GpuDvfsPick (CSF_U32 CurMhz, uint64_t Busy100ns, uint64_t Total100ns, CSF_U32 UpperMhz, CSF_U32 ThermalMhz, int Fixed,
             CSF_U32 ToolMhz)
{
  CSF_U32  Cap = GpuDvfsTierAtMost((UpperMhz < ThermalMhz) ? UpperMhz : ThermalMhz);
  CSF_U32  Floor = (ToolMhz != 0u) ? GpuDvfsTierAtLeast(ToolMhz) : 0u;
  CSF_U32  Want;
  uint64_t B;

  if (Floor > Cap) {
    Floor = Cap;
  }
  if (ToolMhz != 0u) {
    Cap = (Floor < Cap) ? Floor : Cap;               // 工具设定 min = max：范围收成这一档（不高于温控上限）
  }
  if (Fixed != 0 || Total100ns == 0 || Busy100ns * 100u > Total100ns * GPU_DVFS_UP_PERCENT || CurMhz == 0u) {
    return Cap;
  }
  if (Busy100ns * 100u > Total100ns * GPU_DVFS_KEEP_PERCENT) {
    Want = CurMhz;
  } else {
    B = Busy100ns * (uint64_t)CurMhz / Total100ns;
    B = B * 100u / GPU_DVFS_TARGET_DIV;
    Want = GpuDvfsTierAtLeast((B > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (CSF_U32)B);
  }
  if (Want < Floor) {
    Want = Floor;
  }
  return (Want < Cap) ? Want : Cap;
}

// GpuDvfs 为 0 的固定档每 50 ms 的目标档。ThermalForced 是上一次的“温控强制”标志，*NextForced 交回更新后的值。
// ToolMhz 是诊断接口 0xE06 设过的档，0 = 没有设定。温度上限档是上限，不是目标。
// 恢复终点 Restore 是温控降档之后回升到的那一档：设定了工具档时取 min(ToolMhz, UpperMhz) 按档位表向下取档，
// 没有设定时取上限档 Upper。四种情形：
//  1. 温度上限档低于上限档、没有标志、当前档不高于温度上限档 → 返返回 CurMhz，标志保持 0。当前档不是温控降下来的
//     （工具经 0xE06 设定的低档）：过热时不往上换到温度上限档，温度回落后也不往上换。
//  2. 温度上限档低于上限档、当前档高于它 → 取温度上限档并置标志：温控优先于工具设定的档。
//  3. 温度上限档低于上限档、已有标志 → 温度上限档不低于恢复终点时回到恢复终点并清标志；否则取温度上限档、仍置
//     标志：当前档是温控降下来的，随温度上限档逐档升降。
//  4. 温度上限档不低于上限档 → 有标志时回到恢复终点一次（逐档恢复的最后一步）并清标志；没有标志时返返回 CurMhz，
//     调用者不换档，工具经 0xE06 设定的档不被覆盖。
// 恢复的终点是工具设定的档，不是上限档：温控降档之后不会把工具经 0xE06 设定的档换掉。
static CSF_U32
GpuDvfsFixedPick (CSF_U32 CurMhz, CSF_U32 UpperMhz, CSF_U32 ThermalMhz, int ThermalForced, CSF_U32 ToolMhz,
                  int *NextForced)
{
  CSF_U32 Upper   = GpuDvfsTierAtMost(UpperMhz);
  CSF_U32 Cap     = GpuDvfsTierAtMost((UpperMhz < ThermalMhz) ? UpperMhz : ThermalMhz);
  CSF_U32 Restore = (ToolMhz != 0u) ? GpuDvfsTierAtMost((ToolMhz < UpperMhz) ? ToolMhz : UpperMhz) : Upper;

  if (Cap < Upper) {
    if (ThermalForced == 0 && CurMhz <= Cap) {
      *NextForced = 0;
      return CurMhz;
    }
    if (ThermalForced != 0 && Cap >= Restore) {
      *NextForced = 0;
      return Restore;
    }
    *NextForced = 1;
    return Cap;
  }
  *NextForced = 0;
  return (ThermalForced != 0) ? Restore : CurMhz;
}
