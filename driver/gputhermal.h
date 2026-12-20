// gputhermal.h：温控降频的纯函数——TSADC 码值与温度换算、码值有效性、注册表降频温度、
//   每 1 s 一次的温度上限档升降、Windows 百分比换档与散热接口核对。选档线程取两个上限档中的较低者。
// 文档：KMD-PWR-THERM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 gpudvfs.h：不引用 WDK 头，内核（device.c）与主机单测（test/hosttest_core.c 的 KMD-PWR-THERM 组）编同一份。
// 规则见 docs/kmd/power/thermal/README.md 的"降频与恢复"与"测试开关"两节，寄存器与码值表见同目录 platform.md 的
// "TSADC 的寄存器与通道"。只做纯计算：不访问锁与寄存器，不读注册表。
#pragma once

#include "gpudvfs.h"   // GpuDvfsTierAtMost、GPU_DVFS_TIERS：档位表与夹取（gpuclk.h 随之引入）

#define GPU_THERMAL_PERIOD_MS       1000u   // 温度上限档的调整周期；温度本身每 50 ms（选档周期）读一次
#define GPU_THERMAL_PERIOD_100NS    10000000ull   // 同上，100 ns 单位（1 s）
#define GPU_THERMAL_HYST_C          2u      // 回差：温度低于降频温度 2 °C 才开始升档（与 Linux 主线相同）
#define GPU_THERMAL_TRIP_MIN_C      50u     // 注册表 GpuThermalTripC 的下限（测试用）
#define GPU_THERMAL_TRIP_MAX_C      85u     // 上限，也是缺省值
#define GPU_THERMAL_TRIP_DEFAULT_C  85u
#define GPU_THERMAL_CAP_MIN_MHZ     198u    // 温度上限档最低到档位表的最低一档
#define GPU_THERMAL_MAX_DECI_C      1150L   // PERFDATACAPS 的 TemperatureMax：115 °C（0.1 °C）

// Windows 的性能百分比大于 100 时按无限制处理，调用者用 Clamped 记录无效请求。
static __inline CSF_U32
GpuThermalOsPercent (CSF_U32 Percent, int *Clamped)
{
  *Clamped = (Percent > 100u) ? 1 : 0;
  return *Clamped ? 100u : Percent;
}

// Windows 上限按有效上限档的频率比例向下取档，低于最低档时仍取 198 MHz。
static __inline CSF_U32
GpuThermalOsCap (CSF_U32 Percent, CSF_U32 UpperMhz)
{
  int     Clamped;
  CSF_U32 P = GpuThermalOsPercent(Percent, &Clamped);
  CSF_U32 Ceil = GpuDvfsTierAtMost(UpperMhz);

  return GpuDvfsTierAtMost(Ceil * P / 100u);
}

typedef enum _GPU_THERMAL_QI_RESULT {
  GPU_THERMAL_QI_OK,
  GPU_THERMAL_QI_VERSION,
  GPU_THERMAL_QI_BUFFER
} GPU_THERMAL_QI_RESULT;

// 先核版本再核缓冲，与 QueryInterface 的返回状态及日志原因保持一致。
static __inline GPU_THERMAL_QI_RESULT
GpuThermalQiCheck (CSF_U32 Version, CSF_U32 Size, int HaveBuffer, CSF_U32 WantVersion, CSF_U32 WantSize)
{
  if (Version != WantVersion) {
    return GPU_THERMAL_QI_VERSION;
  }
  return (!HaveBuffer || Size < WantSize) ? GPU_THERMAL_QI_BUFFER : GPU_THERMAL_QI_OK;
}

// TSADC 码值与温度（0.1 °C）的四个点：215 = −40 °C、285 = 25 °C、350 = 85 °C、395 = 125 °C，其间线性插值。
// Linux 用同一张表（rockchip_thermal.c 的 rk3588_code_table），区间内按 "温度差 × 码差 ÷ 码跨度" 取整。
typedef struct _GPU_TSADC_POINT {
  CSF_U32 Code;
  int     DeciC;
} GPU_TSADC_POINT;

static const GPU_TSADC_POINT GpuThermalPoints[] = {
  { 215, -400 },
  { 285, 250 },
  { 350, 850 },
  { 395, 1250 },
};

// 码值是否有效：215～395。越界时驱动把这次读数视为无效读数，不调温度上限档。
static __inline int
GpuThermalCodeValid (CSF_U32 Code)
{
  return (Code >= GpuThermalPoints[0].Code && Code <= GpuThermalPoints[3].Code) ? 1 : 0;
}

// 码值 → 温度（0.1 °C）。有效码值按上表线性插值；越界时返回表两端的值，调用者先用 GpuThermalCodeValid 判。
static int
GpuThermalCodeToDeciC (CSF_U32 Code)
{
  CSF_U32 i;

  if (Code <= GpuThermalPoints[0].Code) {
    return GpuThermalPoints[0].DeciC;
  }
  for (i = 1; i < sizeof(GpuThermalPoints) / sizeof(GpuThermalPoints[0]); i++) {
    if (Code <= GpuThermalPoints[i].Code) {
      int SpanCode = (int)(GpuThermalPoints[i].Code - GpuThermalPoints[i - 1].Code);
      int SpanTemp = GpuThermalPoints[i].DeciC - GpuThermalPoints[i - 1].DeciC;
      int Offset   = (int)(Code - GpuThermalPoints[i - 1].Code);

      return GpuThermalPoints[i - 1].DeciC + SpanTemp * Offset / SpanCode;   // 被除数非负，截断方向与 Linux 相同
    }
  }
  return GpuThermalPoints[sizeof(GpuThermalPoints) / sizeof(GpuThermalPoints[0]) - 1].DeciC;
}

// 注册表 GpuThermalTripC → 降频温度（°C）。Have = 0（没有这个值，或类型不是 REG_DWORD）取缺省 85；有但不在
// 50～85 时夹到最近的边界，*Bad = 1 让调用者写一行 'W'。夹到下限比缺省更早降频，夹到上限等于缺省，两种情况都不放大
// 85 °C 以上的风险。
static CSF_U32
GpuThermalTripPick (int Have, CSF_U32 Req, int *Bad)
{
  *Bad = 0;
  if (!Have) {
    return GPU_THERMAL_TRIP_DEFAULT_C;
  }
  if (Req < GPU_THERMAL_TRIP_MIN_C) {
    *Bad = 1;
    return GPU_THERMAL_TRIP_MIN_C;
  }
  if (Req > GPU_THERMAL_TRIP_MAX_C) {
    *Bad = 1;
    return GPU_THERMAL_TRIP_MAX_C;
  }
  return Req;
}

// 温度上限档升降一档。温度单位 0.1 °C；TripC 是降频温度（°C），UpperMhz 是注册表的上限档（温度上限档不超过它）。
// 不低于降频温度 → 降一档（最低 198 MHz）；降频温度减 2 °C 到降频温度之间 → 保持；低于下沿 → 升一档（最高到上限档）。
// 返回档位表里的一档。CapMhz 应已是表内的一档；不是时按"不超过上限档"夹取，再按上面的规则升降。
static CSF_U32
GpuThermalStep (CSF_U32 CapMhz, int TempDeciC, CSF_U32 TripC, CSF_U32 UpperMhz)
{
  CSF_U32 Ceil  = GpuDvfsTierAtMost(UpperMhz);
  CSF_U32 Cap   = (CapMhz < Ceil) ? CapMhz : Ceil;
  CSF_U32 Lower = (TripC > GPU_THERMAL_HYST_C) ? (TripC - GPU_THERMAL_HYST_C) : 0u;   // 回差下沿（°C）
  CSF_U32 i;

  if (TempDeciC >= (int)(TripC * 10u)) {
    for (i = GPU_DVFS_TIERS; i > 0; i--) {
      if (GpuClkTable[i - 1].Mhz < Cap) {
        return GpuClkTable[i - 1].Mhz;
      }
    }
    return GPU_THERMAL_CAP_MIN_MHZ;
  }
  if (TempDeciC >= (int)(Lower * 10u)) {
    return Cap;
  }
  for (i = 0; i < GPU_DVFS_TIERS; i++) {
    if (GpuClkTable[i].Mhz > Cap) {
      return (GpuClkTable[i].Mhz < Ceil) ? GpuClkTable[i].Mhz : Ceil;
    }
  }
  return Ceil;
}
