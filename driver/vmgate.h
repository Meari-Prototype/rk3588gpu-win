// vmgate.h：地址空间操作此刻能不能写 GPU 寄存器、能不能当场把页还给系统——vm.c 全部 MMU 操作共用的一个判定。
// 文档：KMD-MEM-VM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 mmuwait.h：不引用 ntddk.h / rk3588gpu.h，内核（vm.c 的 RkgVmHwEnter）与主机单测（test/hosttest_core.c）
// 编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。输入由调用方在取硬件门之后读一次，这里只做判定，不访问锁。
//
// 参考：Linux panthor 的 MMU 操作只有一种判断——drm_dev_enter 判设备还在，持 slots_lock 操作；复位前后由
// panthor_mmu_pre_reset / panthor_mmu_post_reset 统一收回全部 AS，各操作点没有按复位窗口分支的特例
// [参考: ref/linux/panthor/panthor_mmu.c:1982-2032]。LOCK 失败时 panthor 的解除映射返回错误、不拆映射，BO 页仍由映射
// 持有，页不会先于 TLB 失效被释放 [参考: ref/linux/panthor/panthor_mmu.c:3233-3246]。
// 本驱动的差别：整卡 TDR 的 ResetFromTimeout 在一个 DDI 内持 HwGate 独占做完复位的 ②～⑦（reset.c RkgResetSteps），
// 返回前放门；返回之后到 RestartFromTimeout 之间是系统的清理期，门仍然可取，GPU 已复位、固件已重载、引擎仍是
// RESETTING。别的线程在独占期间等门，只有复位线程自己会在 ②～⑦ 里经 vm.c 的入口（持独占再取共享）走到本判定，
// 所以 Tdr.Stage 只在 2～6 这一段起作用，其余时刻（含清理期）按通常规则判 [参考: ext-src/windows-driver-docs/
// windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:19-38]。Tdr.Stage 是 RkgResetSteps 正在做的那一步：
// 2 = ②③ 终止组，3 = ④ MCU 停与软复位，4 = ⑤ 收回 AS，5 = ⑥ 固件重载，6 = ⑦ 槽清空，7 = 返回；Tdr.Failed 在失败
// 一确定时就写。
//
// 三种结果：
//  - RKG_VMHW_OK：可写硬件。不在复位线程的 ②～⑦ 里、引擎在 READY 或 RESETTING、硬件已上电且没判死、
//    该地址空间已启用（AS0 看 As0Enabled，用户 AS 恒为 1）。整卡 TDR 的清理期属于这一档：AS0 已重新启用、MCU 在运行，
//    MCU 窗口的映射与解除仍然发 LOCK/UNLOCK（panthor 在 post_reset 之后同样仍然操作 MMU）。
//  - RKG_VMHW_HALTED：GPU 已不再经这个地址空间访存，TLB 里不会有可用的旧项。调用方只改簿记，可以当场放页。
//    情形：复位线程在 ⑤～⑦ 里（Tdr.Stage 4～6）且 ④ 没有失败，软复位清掉了全部 AS 寄存器；GPU 已下电；引擎 OFF
//   （停止时已逐个关 AS，或硬件已复位）或 SUSPENDED（挂起时已关全部用户 AS）；引擎在运行但该地址空间没有启用。
//  - RKG_VMHW_STALE：GPU 可能仍在运行，TLB 没有失效。调用方只改簿记，不得放页：页挂到延迟链，等全部 AS 被收回
//    （复位第 ⑤ 步、引擎停止）之后再放。情形：复位线程在 ②③④ 里（Tdr.Stage 2～3），或在 ⑤～⑦ 里而复位已失败；
//    硬件已判死（软复位超时）；引擎 LOST（复位失败后的状态，GPU 不一定停了）。
// 复位线程在 ⑥ 重启固件之后 MCU 又在运行，此时仍判 HALTED：②③ 已终止全部组，重启后的固件不再访问这些组的内核对象，
// 用户 AS 在 ⑤ 已全部收回 [推断：依据 reset.c RkgResetSteps 的步骤次序]。
#pragma once

#include "rk3588gpu_wddm.h"

#define RKG_VMHW_OK      0u
#define RKG_VMHW_HALTED  1u
#define RKG_VMHW_STALE   2u

// 引擎状态（与 rk3588gpu_uapi.h 的 RKGPU_ENGINE_* 同值，vm.c 里有编译期核对）
#define RKG_VMHW_ENG_OFF        0u
#define RKG_VMHW_ENG_READY      1u
#define RKG_VMHW_ENG_RESETTING  2u
#define RKG_VMHW_ENG_LOST       3u
#define RKG_VMHW_ENG_SUSPENDED  4u

// RkgResetSteps 写的 Tdr.Stage：②③ 开始时为 2，④（MCU 停 + 软复位）做完之后为 4，⑦ 做完之后为 7
#define RKG_VMHW_TDR_STEPS_STAGE 2u
#define RKG_VMHW_TDR_HALT_STAGE  4u
#define RKG_VMHW_TDR_DONE_STAGE  7u

typedef struct _RKG_VMHW_IN {
  uint32_t TdrActive;    // Eng->Tdr.Active != 0
  uint32_t TdrStage;     // Eng->Tdr.Stage（RkgResetSteps 走到的步骤，见文件头）
  uint32_t TdrFailed;    // Eng->Tdr.Failed
  uint32_t EngineState;  // RKG_VMHW_ENG_*
  uint32_t HwOn;         // Dev->HwOn（GPU 已上电）
  uint32_t HwBroken;     // Dev->HwState == BROKEN（软复位超时后判死，不再访问寄存器）
  uint32_t AsEnabled;    // 该地址空间在硬件上已启用：AS0 = Dev->Mmu.As0Enabled；用户 AS 恒 1（启用状态归 AsId 管）
} RKG_VMHW_IN;

static __inline uint32_t
RkgVmHwDecide (const RKG_VMHW_IN *In)
{
  if (In->TdrActive != 0u && In->TdrStage >= RKG_VMHW_TDR_STEPS_STAGE && In->TdrStage < RKG_VMHW_TDR_DONE_STAGE) {
    // 复位线程在 ②～⑦ 里（只有它持着门）：看复位进行到哪一步
    return (In->TdrStage >= RKG_VMHW_TDR_HALT_STAGE && In->TdrFailed == 0u) ? RKG_VMHW_HALTED : RKG_VMHW_STALE;
  }
  if (In->HwOn == 0u) {
    return RKG_VMHW_HALTED;                          // 已下电
  }
  if (In->HwBroken != 0u) {
    return RKG_VMHW_STALE;
  }
  switch (In->EngineState) {
  case RKG_VMHW_ENG_READY:
  case RKG_VMHW_ENG_RESETTING:
    return (In->AsEnabled != 0u) ? RKG_VMHW_OK : RKG_VMHW_HALTED;
  case RKG_VMHW_ENG_OFF:
  case RKG_VMHW_ENG_SUSPENDED:
    return RKG_VMHW_HALTED;
  default:
    return RKG_VMHW_STALE;                           // LOST 与不认识的值
  }
}

static __inline const char *
RkgVmHwName (uint32_t R)
{
  switch (R) {
  case RKG_VMHW_OK:     return "ok";
  case RKG_VMHW_HALTED: return "gpu halted";
  case RKG_VMHW_STALE:  return "gpu may still run";
  default:              return "?";
  }
}
