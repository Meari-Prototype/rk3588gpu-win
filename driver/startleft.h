// startleft.h：StartDevice 发现 GPU 电源域在上电前已开着（上一个适配器上下文没有断电，例如停在 BROKEN）时，
// 停 MCU 并软复位之后的核对——纯函数，device.c 的启动路径与 test/hosttest_core.c 共用同一份。
// 文档：KMD-LC-START
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 不包含内核头文件：只包含纯定义的 csffw.h（整数类型、CSF_C_ASSERT）与 regs.h（寄存器常量）。
// 判据照 Linux panthor 的寄存器定义，两项都满足才算残留状态已清除：
//   - MCU 已停：MCU_STATUS == MCU_STATUS_DISABLED（panthor_fw_regs.h 的 MCU_STATUS_DISABLED = 0，取 regs.h 已有的定义）；
//   - GPU 空闲：GPU_STATUS 的 GPU_STATUS_ACTIVE（panthor_gpu_regs.h 的 BIT(0)）为 0。
// 只看 GPU_STATUS 的 bit0：panthor 的复位与启动路径不读 GPU_STATUS_PWR_ACTIVE（bit1）等其余位，这里同样不判。
#pragma once

#include "csffw.h"
#include "regs.h"

#define GPU_STATUS_ACTIVE              0x00000001u   // panthor_gpu_regs.h GPU_STATUS_ACTIVE：GPU 正在执行

// 复位后核对的结论。两项都不满足时取 MCU_NOT_DISABLED：MCU 没停下是更直接的原因，GPU 忙通常是它的结果。
#define RKG_START_LEFT_CLEAN            0u   // MCU 已停、GPU 空闲：仍然 L2 上电、装载并启动固件
#define RKG_START_LEFT_MCU_NOT_DISABLED 1u   // MCU_STATUS 不是 DISABLED（ENABLED、HALT、FATAL 或其它值）
#define RKG_START_LEFT_GPU_ACTIVE       2u   // MCU 已停，GPU_STATUS_ACTIVE 仍为 1
#define RKG_START_LEFT_COUNT            3u

static __inline CSF_U32
RkgStartLeftCheck (CSF_U32 McuStatus, CSF_U32 GpuStatus)
{
  if (McuStatus != MCU_STATUS_DISABLED) {
    return RKG_START_LEFT_MCU_NOT_DISABLED;
  }
  if ((GpuStatus & GPU_STATUS_ACTIVE) != 0u) {
    return RKG_START_LEFT_GPU_ACTIVE;
  }
  return RKG_START_LEFT_CLEAN;
}

// 结论名（英文，写进日志）。不认识的取值回 "?"。
static __inline const char *
RkgStartLeftName (CSF_U32 Verdict)
{
  switch (Verdict) {
  case RKG_START_LEFT_CLEAN:            return "CLEAN";
  case RKG_START_LEFT_MCU_NOT_DISABLED: return "MCU_NOT_DISABLED";
  case RKG_START_LEFT_GPU_ACTIVE:       return "GPU_ACTIVE";
  default:                              return "?";
  }
}
