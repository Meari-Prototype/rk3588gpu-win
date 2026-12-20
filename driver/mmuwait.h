// mmuwait.h：AS 命令的等待——等 AS_STATUS.AS_ACTIVE 清零的时限、超时之后的"MMU 无响应"标记、慢等待诊断，
//   TLB 失效没做成时分页包能不能报完成，以及用户 AS 停用的步骤次序。
// 文档：KMD-MEM-PT、KMD-RCV-PF
// SPDX-License-Identifier: MIT
// Copyright 2019 Linaro, Ltd, Rob Herring <robh@kernel.org>
// Copyright 2023 Collabora ltd.
// Copyright 2025 ARM Limited. All rights reserved.
// Copyright (c) 2026 Meari
// 上面的上游版权行照 Linux drivers/gpu/drm/panthor/panthor_mmu.c 保留；panthor 按其双许可中的 MIT 使用。
//
// 编译约束同 gpuload.h：不引用 ntddk.h / rk3588gpu.h，内核（vm.c 的 RkgAsSendCmd 与 RkgAsDisable、paging.c）与主机单测
// （test/hosttest_core.c 的 KMD-MEM-VM 组）编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。读 AS_STATUS 与写 AS_COMMAND
// 经调用方给的两个回调做，这里只编排步骤、做判定，不访问锁。状态 RKG_MMU_WAIT 由调用方的锁保护（内核里是 Eng->AsLock）。
//
// 规则：
//  - 一条 AS 命令 = 等 AS_ACTIVE 清零 → 写 AS_COMMAND → 再等清零。每次等待最多 RKG_MW_TIMEOUT_US，与 Linux panthor 的
//    wait_ready 相同 [参考: ref/linux/panthor/panthor_mmu.c:536-568]。ARM kbase 按 5000 万个 GPU 周期折算（本平台最低档
//    198 MHz 时约 265 ms）[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_config_defaults.h]。
//    两者都把超时视为 MMU 已无响应、要复位，不视为"再等一会儿就好"。
//  - 一次等待超时：MMU 标记为无响应，调用方写一行原因、请求一次复位。此后的 AS 命令不再等待、不写寄存器，直接回
//    RKG_MW_SKIPPED，直到复位把全部 AS 重新建好、调用方清标记。做法同 kbase 的 mmu_unresponsive
//    [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_hw_direct.c:167-190]。
//    原因：GPU 挂死时 LOCK 等不到在途访问结束，AS_ACTIVE 一直保持。不加标记时之后每条页表更新都要等满时限再失败，
//    开发板实测一次挂死后 41 s 里等了 369 次，分页路径被拖住，系统的超时检测随之推迟。
//  - 跳过的命令只在标记后的第一次让调用方写原因，之后只计数。
//  - 成功的等待记录最长一次；不短于 RKG_MW_SLOW_US 且是新的最大值时让调用方写一行诊断，用来看重负载下离时限还有多远。
//  - TLB 失效（LOCK / UNLOCK，或其中的清缓存）没做成的分页包不报完成，压到复位之后：VidMm 收到分页包完成就可能回收
//    旧映射指向的物理页，而 GPU 的 TLB 里可能还留着旧映射。复位让 GPU 不再访问内存、重建全部 AS 之后，这些包随复位
//    一起报完成。不报完成也让系统的超时检测按时到来，一次卡住只引起一次复位。
//  - 用户 AS 的停用：关该 AS 的故障中断位 → TRANSTAB = 0、MEMATTR = 0、TRANSCFG = UNMAPPED 并 UPDATE、等完成 → 清缓存
//    [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:619-653]。清缓存必须在 UPDATE(UNMAPPED)
//    之后：UNMAPPED 生效之后不再有页表遍历把这个 VM 的数据拉进缓存，这时清缓存写回的才是全部脏行，之后 VidMm 回收这个
//    VM 的页表与页时，L2 不会再把脏行写回已经交还系统的内存。先清缓存的话，清完到 UNMAPPED 生效之间 GPU 仍可经这个 AS
//    访问并写进 L2。UPDATE 失败（超时或 MMU 已标记无响应而跳过）直接返回、不清缓存，AS 状态未知；UPDATE 成功再清缓存，
//    结论取清缓存的结果。两种失败都已由调用方的回调请求过复位。
#pragma once

#include "rk3588gpu_wddm.h"

#define RKG_MW_TIMEOUT_US    100000u   // 一次等待的时限（µs）
#define RKG_MW_SLOW_US       10000u    // 成功的等待超过它（时限的十分之一）算慢等待
#define RKG_MW_SLOW_LOG_MAX  8u        // 慢等待诊断行最多写几行；之后只更新最大值

// AS_COMMAND 的命令码（与 regs.h 的 AS_COMMAND_UPDATE、vm.c 的 LOCK / UNLOCK 同值，vm.c 里有编译期核对）
#define RKG_MW_CMD_UPDATE    1u
#define RKG_MW_CMD_LOCK      2u
#define RKG_MW_CMD_UNLOCK    3u

// 等一次 AS_ACTIVE 清零。返回 0 = 已清零，1 = 超时。*Status = 最后读到的 AS_STATUS，*WaitedUs = 这一次等了多久（µs）。
typedef uint32_t (*RKG_MW_POLL_FN)(void *Ctx, uint32_t As, uint32_t TimeoutUs, uint32_t *Status, uint32_t *WaitedUs);
// 写 AS_COMMAND。
typedef void (*RKG_MW_WRITE_FN)(void *Ctx, uint32_t As, uint32_t Cmd);

// 一个 GPU 的 AS 命令等待状态。
typedef struct _RKG_MMU_WAIT {
  uint32_t Stuck;          // 1 = MMU 已标记为无响应
  uint32_t StuckAs;        // 第一次超时的 AS
  uint32_t StuckCmd;       // 当时的命令（RKG_MW_CMD_*）
  uint32_t StuckAfter;     // 0 = 写命令之前 AS 就一直忙（上一条命令没做完），1 = 写命令之后没做完
  uint32_t StuckStatus;    // 当时最后读到的 AS_STATUS
  uint32_t Skipped;        // 标记之后跳过的命令数
  uint32_t Episodes;       // 标记过几次（累计，清标记时不清）
  uint32_t MaxWaitUs;      // 成功的等待里最长的一次（累计，清标记时不清）
  uint32_t SlowLogged;     // 已让调用方写的慢等待诊断行数
} RKG_MMU_WAIT;

typedef enum _RKG_MW_RESULT {
  RKG_MW_OK = 0,           // 命令已写入并完成
  RKG_MW_TIMEOUT = 1,      // 这一次等待超时，MMU 刚标记为无响应：调用方写一行原因、请求一次复位
  RKG_MW_SKIPPED = 2       // MMU 已标记为无响应：没有等待、没有写命令
} RKG_MW_RESULT;

// 一条命令的执行结果，供调用方写日志。
typedef struct _RKG_MW_EVENT {
  uint32_t Result;         // RKG_MW_*
  uint32_t After;          // TIMEOUT：0 = 写命令之前，1 = 写命令之后
  uint32_t Status;         // 最后读到的 AS_STATUS（SKIPPED 时为 0：没有读）
  uint32_t WaitedUs;       // 本条命令的等待合计（µs）
  uint32_t FirstSkip;      // SKIPPED：标记之后的第一次跳过（调用方写一行原因，之后只计数）
  uint32_t SlowLog;        // OK：有一次等待不短于 RKG_MW_SLOW_US 且是新的最大值，诊断行还没写满（调用方写一行）
  uint32_t SlowUs;         // SlowLog 那一次等待的时长（µs）
} RKG_MW_EVENT;

static __inline const char *
RkgMmuCmdName (uint32_t Cmd)
{
  switch (Cmd) {
  case RKG_MW_CMD_UPDATE: return "UPDATE";
  case RKG_MW_CMD_LOCK:   return "LOCK";
  case RKG_MW_CMD_UNLOCK: return "UNLOCK";
  default:                return "?";
  }
}

// 执行一条 AS 命令：MMU 已标记为无响应时直接跳过；否则等 AS_ACTIVE 清零 → 写命令 → 再等清零，任一次等待超时
// 就标记。返返回 RKG_MW_*，*Ev 同时填好。
static __inline uint32_t
RkgMmuCmdRun (RKG_MMU_WAIT *W, uint32_t As, uint32_t Cmd, RKG_MW_POLL_FN Poll, RKG_MW_WRITE_FN Write, void *Ctx,
              RKG_MW_EVENT *Ev)
{
  uint32_t Phase;
  uint32_t Status = 0;
  uint32_t Waited = 0;

  Ev->Result = RKG_MW_OK;
  Ev->After = 0;
  Ev->Status = 0;
  Ev->WaitedUs = 0;
  Ev->FirstSkip = 0;
  Ev->SlowLog = 0;
  Ev->SlowUs = 0;
  if (W->Stuck != 0) {
    W->Skipped++;
    Ev->Result = RKG_MW_SKIPPED;
    Ev->FirstSkip = (W->Skipped == 1u) ? 1u : 0u;
    return RKG_MW_SKIPPED;
  }
  for (Phase = 0; Phase < 2u; Phase++) {
    if (Phase == 1u) {
      Write(Ctx, As, Cmd);
    }
    Status = 0;
    Waited = 0;
    if (Poll(Ctx, As, RKG_MW_TIMEOUT_US, &Status, &Waited) != 0) {
      Ev->WaitedUs += Waited;
      Ev->Status = Status;
      Ev->Result = RKG_MW_TIMEOUT;
      Ev->After = Phase;
      W->Stuck = 1;
      W->StuckAs = As;
      W->StuckCmd = Cmd;
      W->StuckAfter = Phase;
      W->StuckStatus = Status;
      W->Skipped = 0;
      W->Episodes++;
      return RKG_MW_TIMEOUT;
    }
    Ev->WaitedUs += Waited;
    Ev->Status = Status;
    if (Waited > W->MaxWaitUs) {
      W->MaxWaitUs = Waited;
      if (Waited >= RKG_MW_SLOW_US && W->SlowLogged < RKG_MW_SLOW_LOG_MAX) {
        W->SlowLogged++;
        Ev->SlowLog = 1;
        Ev->SlowUs = Waited;
      }
    }
  }
  return RKG_MW_OK;
}

// 复位把全部 AS 重新建好之后清标记。返回 1 = 之前标记着（*Skipped = 标记期间跳过的命令数），0 = 没有标记。
static __inline uint32_t
RkgMmuWaitClear (RKG_MMU_WAIT *W, uint32_t *Skipped)
{
  *Skipped = W->Skipped;
  if (W->Stuck == 0) {
    return 0;
  }
  W->Stuck = 0;
  W->StuckAs = 0;
  W->StuckCmd = 0;
  W->StuckAfter = 0;
  W->StuckStatus = 0;
  W->Skipped = 0;
  return 1;
}

// 一条分页记录写完页表之后，这个分页包要不要压到复位之后再报完成。Flushed = 该 VM 占着 AS、发过 TLB 失效命令；
// FlushOk = 失效命令成功。VM 不占 AS 时 TLB 里没有它的映射，仍然报完成。
static __inline uint32_t
RkgMmuPagingMustWait (uint32_t Flushed, uint32_t FlushOk)
{
  return (Flushed != 0 && FlushOk == 0) ? 1u : 0u;
}

// ---- 用户 AS 的停用（vm.c 的 RkgAsDisable） ---------------------------------------------------------------------------

typedef enum _RKG_ASOFF_RESULT {
  RKG_ASOFF_OK = 0,              // 已置 UNMAPPED，之后的清缓存也成功
  RKG_ASOFF_UNMAP_FAILED = 1,    // UPDATE(UNMAPPED) 失败：没有清缓存，AS 状态未知
  RKG_ASOFF_FLUSH_FAILED = 2     // 已置 UNMAPPED，之后的清缓存失败：缓存没有确认写回
} RKG_ASOFF_RESULT;

// 停用的结论。Unmapped = UPDATE(UNMAPPED) 已成功（硬件 AS 已不再翻译），与 Result 分开给出：FLUSH_FAILED 时同样为 1。
typedef struct _RKG_ASOFF_OUT {
  uint32_t Result;               // RKG_ASOFF_*
  uint32_t Unmapped;             // 1 = UPDATE(UNMAPPED) 已成功
} RKG_ASOFF_OUT;

// 关该 AS 的故障中断位。
typedef void (*RKG_ASOFF_IRQ_FN)(void *Ctx, uint32_t As);
// 置 UNMAPPED 并 UPDATE、等完成，或清缓存。返回 0 = 成功，非 0 = 失败（回调里已写原因、已请求复位）。
typedef uint32_t (*RKG_ASOFF_STEP_FN)(void *Ctx, uint32_t As);

static __inline const char *
RkgMmuAsOffName (uint32_t Result)
{
  switch (Result) {
  case RKG_ASOFF_OK:           return "disabled";
  case RKG_ASOFF_UNMAP_FAILED: return "UNMAPPED failed";
  case RKG_ASOFF_FLUSH_FAILED: return "cache flush failed";
  default:                     return "?";
  }
}

// 按文件头"用户 AS 的停用"一条的次序调用三个回调：IrqOff → Unmap；Unmap 失败就返回，不调 Flush；成功再 Flush。
// 返返回 RKG_ASOFF_*，*Out 同时填好。
static __inline uint32_t
RkgMmuAsDisableRun (void *Ctx, uint32_t As, RKG_ASOFF_IRQ_FN IrqOff, RKG_ASOFF_STEP_FN Unmap, RKG_ASOFF_STEP_FN Flush,
                    RKG_ASOFF_OUT *Out)
{
  Out->Result = RKG_ASOFF_OK;
  Out->Unmapped = 0;
  IrqOff(Ctx, As);
  if (Unmap(Ctx, As) != 0) {
    Out->Result = RKG_ASOFF_UNMAP_FAILED;
    return Out->Result;
  }
  Out->Unmapped = 1;
  if (Flush(Ctx, As) != 0) {
    Out->Result = RKG_ASOFF_FLUSH_FAILED;
  }
  return Out->Result;
}
