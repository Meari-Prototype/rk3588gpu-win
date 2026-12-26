// suspack.h：CSG 槽上的挂起请求记录——发起方位图、发出时刻与固件确认上限的判据。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-SLOT-EVICT、KMD-SCH-PRMT
//
// 编译约束同 jobtimeout.h：不引用 ntddk.h 与 render.h，内核（group.c、submit.c）与主机单测（test/hosttest_sched.c）
// 编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。输入是调用方在 SchedLock 下取的快照，这里只做判定：不访问锁、
// 不读写寄存器、不解引用指针。
//
// 规则：
//  - 每个 CSG 槽一份挂起请求记录（render.h 的 RKG_CSG_SUSP）。要让槽上的组离槽的各条路径（换出、轮转、按 VM 换出、
//    中途抢占、作业超时的抢占探测、系统挂起、预留区脱链）只在记录的发起方位图上置自己的位；SUSPEND 只写一次，
//    已发出时再来的发起方并入同一笔请求。确认到达后按位图逐个收尾（group.c 的 RkgSchedSuspendPollLocked）。
//  - "挂起在途"只有一个判据：记录里有发起方且 SUSPEND 已发出（RkgSuspInFlight）。系统挂起在预留区不可达时只置位、
//    不发（发出时刻为 0），这时槽上没有状态转换，不算在途。tiler OOM 回复前后要暂缓的请求同样只置位、不算在途
//    （文件末尾"tiler OOM 回复前后的挂起暂缓"一节）。
//  - 固件在一个 CSG 的状态转换（SUSPEND）完成之前，不确认同一个 req 字里的其它请求位。开发板实测：对这样的槽写
//    ENDPOINT_CONFIG 或 STATUS_UPDATE，100 ms 内都没有确认。所以向一个槽写"要等确认的请求"之前先判在途，在途就不写。
//  - 固件确认上限取 kbase 等 CSG 挂起时用的 csg_suspend_timeout_ms：固件迭代器的挂起超时 4000 ms 加主机侧余量
//    100 ms = 4100 ms [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_config_defaults.h]
//    [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_firmware.c:2409]
//    [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:3563、5199]。
//    kbase 另有按周期数定义的 CSF_CSG_SUSPEND_TIMEOUT_CYCLES，等 CSG 挂起的路径不用它；按周期换算的其它超时另有
//    MAX_TIMEOUT_MS 4500 ms 封顶（同一文件第 305 行）。
//    到上限仍未确认时按 panthor_sched_suspend 升级为该 CSG 的 TERMINATE，TERMINATE 再到上限才判引擎无响应
//    [参考: ref/linux/panthor/panthor_sched.c:2849-2902]。开发板实测的确认时长 41～255 ms 远在上限之内。
//  - 一个槽上挂起请求的推进拆成下面四个判定，group.c 只按判定结果执行（发 SUSPEND、解绑、终止、收尾），
//    主机单测（test/hosttest_sched.c）用同一组函数按"发出 → 下一轮确认 → 离槽"的顺序走各发起方：
//    RkgSuspRequestPlan（置位、写不写 SUSPEND、中途抢占的等待计数加不加）、RkgSuspPollAct（这一轮对这个槽做什么）、
//    RkgSuspLimitUs（这一笔的确认上限）、RkgSuspStepActs（engreset.h 的 RkgErSuspendPlan 判定之后做哪几步），
//    以及 RkgSuspClearWaitDelta（清记录时中途抢占的等待计数减不减）。挂起在途期间出现的 CS 故障怎么并进判定见
//    "挂起在途期间的 CS 故障"一节（RkgSuspFaultNote、RkgSuspResidualPlan、RkgSuspProbePassed）。
//  - 中途抢占的等待计数（render.h 的 RKG_ENGINE.PreemptSuspWaits）只在两处改：记录上第一次出现 RKG_SUSP_PREEMPT 位时
//    加一，清记录（解绑）时有这个位就减一。每条离槽的出口都经过解绑，加减因此成对；TERMINATE 也不确认、组留在槽上时
//    记录与计数都保留，到复位解绑时才减。
#pragma once

#include "rk3588gpu_wddm.h"
#include "engreset.h"          // RKG_ER_SUSPEND_*、RKG_ER_GROUP_*：RkgSuspStepActs 按 RkgErSuspendPlan 的结果取步骤

// 发起方位图（RKG_CSG_SUSP.Origin）
#define RKG_SUSP_SWAP     0x01u   // 空闲换出（腾槽）
#define RKG_SUSP_ROTATE   0x02u   // 时间片轮转
#define RKG_SUSP_VM       0x04u   // 按 VM 整组换出（腾 AS）
#define RKG_SUSP_PREEMPT  0x08u   // 中途抢占：组有被切下的未完成包，确认后才报 DMA_PREEMPTED
#define RKG_SUSP_PROBE    0x10u   // 作业超时的抢占探测（硬件调度）：确认 = 能抢占、没挂死，各队列重算截止时间；见下文
#define RKG_SUSP_OS       0x20u   // 系统挂起（SuspendContext），确认后报 SUSPEND_CONTEXT_COMPLETED
#define RKG_SUSP_UNLINK   0x40u   // 预留区脱链：写无效项之前挂起离槽
#define RKG_SUSP_TEST     0x80u   // 诊断注入开关 Parameters\OomSuspendTestUs：返回 0 块之后按设定的延迟挂起一次，确认后仍然 RESUME
#define RKG_SUSP_ROOM     (RKG_SUSP_SWAP | RKG_SUSP_ROTATE | RKG_SUSP_VM)   // 为等槽组腾地方的三种

// 固件确认 SUSPEND 的上限（kbase 的 CSG_SUSPEND_TIMEOUT_FIRMWARE_MS + CSG_SUSPEND_TIMEOUT_HOST_ADDED_MS，见文件头）
#define RKG_CSG_SUSPEND_FW_MS          4000u
#define RKG_CSG_SUSPEND_HOST_ADDED_MS  100u
#define RKG_CSG_SUSPEND_TIMEOUT_US     ((uint64_t)(RKG_CSG_SUSPEND_FW_MS + RKG_CSG_SUSPEND_HOST_ADDED_MS) * 1000ull)

// 槽上有没有已发出、还在等确认的挂起请求。1 = 有：不向这个槽写其它要等确认的请求，组的新作业不推环。
static __inline uint32_t
RkgSuspInFlight (uint32_t Origin, uint64_t SentAt)
{
  return (Origin != 0u && SentAt != 0u) ? 1u : 0u;
}

// 发起方 Origin 在记录（RecOrigin、RecSentAt）上置位的结果。
typedef struct _RKG_SUSP_REQ_PLAN {
  uint32_t Origin;     // 置位之后的发起方位图
  uint32_t Write;      // 1 = 这一次写 SUSPEND、写门铃寄存器、记发出时刻；已发出时为 0（只并入，不重发）
  int32_t  WaitDelta;  // PreemptSuspWaits 的增量：记录上第一次出现 RKG_SUSP_PREEMPT 位时为 +1，其余为 0
} RKG_SUSP_REQ_PLAN;

// Send = 0 只置位（系统挂起在预留区不可达时推迟）；Origin = 0 且 Send = 1 用来发出已推迟的请求。
static __inline RKG_SUSP_REQ_PLAN
RkgSuspRequestPlan (uint32_t RecOrigin, uint64_t RecSentAt, uint32_t Origin, uint32_t Send)
{
  RKG_SUSP_REQ_PLAN P;

  P.Origin = RecOrigin | Origin;
  P.Write = (Send != 0u && RecSentAt == 0u) ? 1u : 0u;
  P.WaitDelta = ((Origin & RKG_SUSP_PREEMPT) != 0u && (RecOrigin & RKG_SUSP_PREEMPT) == 0u) ? 1 : 0;
  return P;
}

// 清掉发起方位图为 RecOrigin 的记录（解绑）时 PreemptSuspWaits 的增量：有 RKG_SUSP_PREEMPT 位为 -1，否则为 0。
static __inline int32_t
RkgSuspClearWaitDelta (uint32_t RecOrigin)
{
  return ((RecOrigin & RKG_SUSP_PREEMPT) != 0u) ? -1 : 0;
}

// 调度线程这一轮对一个槽的挂起请求做什么（RkgSchedSuspendPollLocked）。
#define RKG_SUSP_POLL_NONE   0u   // 槽空或没有请求
#define RKG_SUSP_POLL_HOLD   1u   // 引擎不在 READY、已判死或硬件不可用：不访问接口页，记录留给复位或停引擎清
#define RKG_SUSP_POLL_DEFER  2u   // 只置了位、没有发出（推迟的系统挂起）：按推迟规则推进
#define RKG_SUSP_POLL_STEP   3u   // 已发出：看确认，交 RkgErSuspendPlan 判定

static __inline uint32_t
RkgSuspPollAct (uint32_t Present, uint32_t RecOrigin, uint64_t RecSentAt, uint32_t Usable)
{
  if (Present == 0u || RecOrigin == 0u) {
    return RKG_SUSP_POLL_NONE;
  }
  if (Usable == 0u) {
    return RKG_SUSP_POLL_HOLD;
  }
  return (RecSentAt == 0u) ? RKG_SUSP_POLL_DEFER : RKG_SUSP_POLL_STEP;
}

// ---- 空闲换出的宽限门（刚空闲的组不被换出） ----
// 换出候选的判据是"谁安静得最久"（group.c 的 RkgSchedPickSuspendLocked），只看各队列最近进展。刚恢复、还没跑过的组
// 最近进展停在挂起之前，按它排在最"老"的位置，于是刚回到槽就被再换出去——两次绑槽之间一次作业都没推，代价全是
// 固件往返。这里按"安静时长"再拦一道：安静起点取最近进展与连续在槽起点的晚者，不到 KeepUs 的候选在还有别的候选时
// 跳过（留它在槽上，下一次提交不必重新绑槽）。
// 不饿死等槽组：只剩它一个候选时照换（OtherCandidate == 0 返回 0）。返回 1 = 跳过这个候选。
static __inline uint32_t
RkgSuspIdleKeep (uint64_t Now, uint64_t LastProgress, uint64_t SlotStart, uint32_t KeepUs, uint32_t OtherCandidate)
{
  uint64_t Quiet = (LastProgress > SlotStart) ? LastProgress : SlotStart;
  uint64_t IdleUs = (Now > Quiet) ? (Now - Quiet) / 10u : 0u;

  if (IdleUs >= (uint64_t)KeepUs) {
    return 0u;
  }
  return (OtherCandidate != 0u) ? 1u : 0u;
}

// ---- 提交等重新绑槽（等多久才回到槽上） ----
// 从提交路径置起 UnboundSince（submit.c 的两条提交路径）到 BindWaiting 绑上 / 恢复成功为止的微秒数。0 = 这一段没有
// 提交在等（UnboundSince 为 0）。饱和到 32 位：这一段在等的是固件，正常是几十到几千微秒。
static __inline uint32_t
RkgSuspOffSlotBackUs (uint64_t Now, uint64_t UnboundSince)
{
  uint64_t Us;

  if (UnboundSince == 0u) {
    return 0u;
  }
  Us = (Now > UnboundSince) ? (Now - UnboundSince) / 10u : 0u;
  return (Us > (uint64_t)0x7FFFFFFFu) ? 0x7FFFFFFFu : (uint32_t)Us;
}

// ---- 作业超时的抢占探测（RKG_SUSP_PROBE） ----
// 硬件调度下系统不判单个上下文的超时，驱动的作业超时是唯一的挂死判据（docs/kmd/recovery/fault-detection/design.md 第
// 3.4 节）。Windows 判超时看的是能不能抢占、不看跑了多久：一直能被抢占的任务没有触发点（docs/external/dxgkrnl/tdr.md 的
// "进展与抢占"）。所以作业超时到期、组里还有 CS 在执行时，驱动先发一次 SUSPEND 作为探测（jobtimeout.h 的
// RkgJobTimeoutExpiryPlan）：上限之内确认 = 能抢占，各队列按整份超时重算截止时间、组随后回槽接着跑；到上限仍不确认，走
// 现有的升级终止与杀组（RkgSuspStepActs 的 ESCALATE）。上限取系统的抢占窗口：软件调度下系统发抢占之后约 1 s、节点
// TdrDelay（缺省 2 s）没有进展才判超时，驱动对中途抢占的同一窗口取 1.7 s（render.h 的 RKG_PREEMPT_PROGRESS_LIMIT_US）；
// 开发板上深递归光追的挂起确认最长 802 ms，死循环的计算着色器挂起不确认（KMD-RCV-DET:hang-removed-hws）；死循环的着色器
// 也见过固件先对各 CS 报 CS_FAULT 0x69（逐出超时）再确认的，那样的确认不算通过（"挂起在途期间的 CS 故障"一节）。
#define RKG_SUSP_PROBE_LIMIT_US  1700000u

// 一笔挂起请求的确认上限（µs）：固件确认上限；带中途抢占位时取它与系统抢占窗口内的回报期限 PreemptLimitUs 的小者；
// 带抢占探测位时再取它与 RKG_SUSP_PROBE_LIMIT_US 的小者（探测并进了别的发起方的请求时同样按探测的上限：组已经过了作业
// 超时，改动前到期即杀组）。
static __inline uint64_t
RkgSuspLimitUs (uint32_t RecOrigin, uint64_t PreemptLimitUs)
{
  uint64_t Limit = RKG_CSG_SUSPEND_TIMEOUT_US;

  if ((RecOrigin & RKG_SUSP_PREEMPT) != 0u && PreemptLimitUs < Limit) {
    Limit = PreemptLimitUs;
  }
  if ((RecOrigin & RKG_SUSP_PROBE) != 0u && (uint64_t)RKG_SUSP_PROBE_LIMIT_US < Limit) {
    Limit = RKG_SUSP_PROBE_LIMIT_US;
  }
  return Limit;
}

// RkgErSuspendPlan 判定之后这一步要做的事（位图，按下面的次序执行）。
#define RKG_SUSP_DO_UNBIND    0x1u   // 解绑离槽（清记录；PreemptSuspWaits 按 RkgSuspClearWaitDelta 减）
#define RKG_SUSP_DO_REPORT    0x2u   // 解绑之后按发起方收尾（系统挂起报完成、中途抢占记冻结）
#define RKG_SUSP_DO_ESCALATE  0x4u   // 到上限仍未确认：能运行的组记为连带、组记超时（panthor_sched_suspend 的升级）
#define RKG_SUSP_DO_KILL      0x8u   // 终止这个 CSG：在槽时 TERMINATE 并等确认，确认后由杀组路径解绑、清记录、收尾

// Plan = RKG_ER_SUSPEND_*；State = 判定之后的组状态（RKG_ER_GROUP_*）。
//   OK       → 解绑、收尾；
//   FATAL    → 挂起其实确认了（SUSPENDED）时先解绑、收尾，再终止（离槽的组只做终止簿记）；没确认时直接终止；
//   ESCALATE → 记连带与超时，再终止；
//   WAIT / RESET → 不动（下一轮再查 / 交给复位）。
static __inline uint32_t
RkgSuspStepActs (uint32_t Plan, uint32_t State)
{
  switch (Plan) {
  case RKG_ER_SUSPEND_OK:
    return RKG_SUSP_DO_UNBIND | RKG_SUSP_DO_REPORT;
  case RKG_ER_SUSPEND_FATAL:
    return (State == RKG_ER_GROUP_SUSPENDED) ? (RKG_SUSP_DO_UNBIND | RKG_SUSP_DO_REPORT | RKG_SUSP_DO_KILL) : RKG_SUSP_DO_KILL;
  case RKG_ER_SUSPEND_ESCALATE:
    return RKG_SUSP_DO_ESCALATE | RKG_SUSP_DO_KILL;
  default:
    return 0u;
  }
}

// ---- 挂起在途期间的 CS 故障 ----
// 开发板实测（DSP-MPO-FLIP:tdr-close，HwSch 1，d3d12probe -hang）：作业超时到期、组 4107 的 CS 5 在执行，驱动发 SUSPEND 作
// 抢占探测（RKG_SUSP_PROBE）；固件对这个组全部 6 个 CS 报 CS_FAULT exception 0x69（CSF_RES_EVICTION_TIMEOUT：挂起时逐出
// 在执行的工作超时，ref/linux/panthor/panthor_device.h:452），80651 µs 后 CSG 停到 SUSPEND。这 6 个 CS_FAULT 在挂起判定之前
// 已被事件轮应答（group.c 的 RkgCsProcessIrqLocked），判定只看未应答的事件位（group.c 的 RkgCsgScanCsFaultLocked），于是判
// "确认、没有故障"，探测通过：死循环的着色器被当成没挂，组回槽接着跑，应用拿不到设备移除，系统也不复位。
// 规则：
//  - 挂起在途（RkgSuspInFlight）时出现的 CS_FAULT 记进这一笔请求的故障位图（RkgSuspFaultNote；写 SUSPEND 时与请求结束时
//    清零），判定时并进 RKG_ER_SUSPEND_INPUT.FaultCs，由 RkgErSuspendPlan 的规则 1 判 FATAL：组按 RKG_KILL_SUSPEND_FAULT
//    收掉，硬件调度下报 GPU_ENGINE_TIMEOUT（系统随后 ResetHwEngine、作废硬件上下文，应用收到设备移除），软件调度下报
//    DMA_PAGE_FAULTED。所有发起方都并：挂起期间出故障的组本来就该按规则 1 收，不只是探测。
//  - 判 OK 之后收残留事件（panthor :2339-2342）时才写出的 CS_FAULT（固件在判定与收取之间翻的位）同样记进位图，按
//    RkgSuspResidualPlan 改判 FATAL。
//  - 抢占探测只在最终判定为 OK 时算通过（RkgSuspProbePassed）。

// 挂起记录（RecOrigin、RecSentAt）在途时，把 CS Cs 上的 CS_FAULT 记进位图 FaultCs；不在途（没有请求，或只置了位、还没发出）
// 时不记。返回新的位图。
static __inline uint32_t
RkgSuspFaultNote (uint32_t RecOrigin, uint64_t RecSentAt, uint32_t FaultCs, uint32_t Cs)
{
  if (RkgSuspInFlight(RecOrigin, RecSentAt) == 0u || Cs >= 32u) {
    return FaultCs;
  }
  return FaultCs | (1u << Cs);
}

// 判定 Plan 之后收了残留事件，这一笔请求的故障位图是 FaultCs：判 OK 而位图不为 0（只能是收残留事件时刚记下的：判定时
// 位图已并进输入）就改判 FATAL，其余照旧。
static __inline uint32_t
RkgSuspResidualPlan (uint32_t Plan, uint32_t FaultCs)
{
  return (Plan == RKG_ER_SUSPEND_OK && FaultCs != 0u) ? RKG_ER_SUSPEND_FATAL : Plan;
}

// 作业超时的抢占探测算不算通过（各队列重给一份超时、组回槽接着跑）：请求带探测位，且最终判定为 OK（挂起已确认，挂起
// 在途期间与收残留事件时都没有 CS 故障）。1 = 通过。
static __inline uint32_t
RkgSuspProbePassed (uint32_t Plan, uint32_t RecOrigin)
{
  return (Plan == RKG_ER_SUSPEND_OK && (RecOrigin & RKG_SUSP_PROBE) != 0u) ? 1u : 0u;
}

// ---- tiler OOM 回复前后的挂起暂缓 --------------------------------------------------------------------------------------
// 现象（开发板实测）：tiler 堆到上限（2 of 2 chunks、1 render pass in flight、0 fragment job pending；vt_start 28、vt_end 27、
// frag_end 27），驱动照 panthor 与 kbase 的约定返回 0 块，固件随即调用户态登记的 tiler OOM 异常处理程序做增量渲染。返回 0 块
// 之后 0.12 ms 与 0.38 ms 发出的 CSG SUSPEND 都得到确认、RESUME 也确认，但组此后不再报任何 CS 事件（没有 TILER_OOM，作业也
// 不完成），约 2 s 后系统复位节点；1.04 ms 与 2.48 ms 之后发出的挂起，恢复后仍然继续。固件在这一段里的状态没有公开文档，
// 规则由开发板判定（每次返回 0 块之后 200 µs 挂起一次：不暂缓与只等门铃都使设备被移除；按下面的规则暂缓、与一直等到作业
// 结束都通过，下面的规则放行更早；读数见 docs/kmd/scheduling/slot-scheduling/design.md 的"设计选择"）：增量渲染进行中的
// 挂起恢复不了，固件停在等内核回复的点上时挂起可以恢复。所以要写 SUSPEND 时，组里任一条队列有下面的情况就暂缓：
//  - 固件还没确认带最近一次回复的那次 CS 门铃寄存器（CSG 的 DOORBELL_REQ 与 DOORBELL_ACK 在这个 CS 的位上不同）；
//  - 最近一次回复是 0 块，之后这个 CS 没再报 TILER_OOM（分块器还没停到等内核回复的点上），环里的作业也没完成。kbase 写明
//    CSG 恢复时固件把 CS_ACK 置成 CS_REQ，挂起之前报的事件都算已应答，恢复后固件会再报 OOM
//    [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:2065-2071]；panthor 同一口径
//    [参考: ref/linux/panthor/panthor_sched.c:1598-1600]。
// 另有一条：槽上有已发出、未确认的 SUSPEND 时不回复 TILER_OOM，事件留到解绑时作废，恢复后由固件再报。panthor 在调度锁内等
// 挂起确认 [参考: ref/linux/panthor/panthor_sched.c:2482、1985]，回复 OOM 要拿同一把锁
// [参考: ref/linux/panthor/panthor_sched.c:1630]；kbase 同样在调度锁内回复 OOM
// [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:2043]、在调度锁内等挂起确认
// [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:5187-5194]：两者都不会在挂起
// 在途时回复。本驱动的挂起发出即返回、由调度线程逐轮推进，所以要显式判（group.c 的 RkgGroupProcessTilerOom，判据就是
// RkgSuspInFlight）。
// 每笔暂缓最长 RKG_OOM_HOLD_CAP_US，到时照发并写原因。
// 暂缓上限（µs）：开发板上一个增量渲染的批里相邻两次 TILER_OOM 最长相隔 12 ms，一次暂缓一般不超过它；加上开发板实测
// 最长 255 ms 的挂起确认，仍在系统等抢占约 1 s 的窗口与 render.h 的 RKG_PREEMPT_ANSWER_LIMIT_US（900 ms）之内。
#define RKG_OOM_HOLD_CAP_US     100000u
// 诊断注入开关 Parameters\OomSuspendTestUs 的上限（µs）：开发板上出事的两次挂起在回复之后 0.12 ms 与 0.38 ms，没出事的在
// 1.04 ms 与 2.48 ms；5 ms 盖住这一段，调度线程每次返回 0 块之后最多忙等这么久。
#define RKG_OOM_TEST_US_MAX     5000u

// 暂缓的原因（位图）
#define RKG_OOM_WAIT_DOORBELL   0x1u   // 固件还没确认带回复的 CS 门铃
#define RKG_OOM_WAIT_IR         0x2u   // 返回 0 块之后增量渲染还没结束：这个 CS 没再报 TILER_OOM，环里的作业也没完成

// 一条队列的输入：调用方在 SchedLock 下从接口页与队列簿记取的快照。
typedef struct _RKG_OOM_HOLD_IN {
  uint32_t Replied;           // 1 = 这条队列回复过 TILER_OOM
  uint32_t NullReply;         // 1 = 最近一次回复是 0 块
  uint32_t DoorbellPending;   // 1 = CSG 的 DOORBELL_REQ 与 DOORBELL_ACK 在这个 CS 的位上不同
  uint32_t OomPending;        // 1 = 这个 CS 的 TILER_OOM 事件位挂着（固件又报了、驱动还没回复）
  uint32_t Progress;          // 1 = 最近一次回复之后环的取出点前进过（环里的作业完成了）
} RKG_OOM_HOLD_IN;

// 这条队列要 SUSPEND 暂缓的原因（RKG_OOM_WAIT_* 位图）；0 = 不暂缓。
static __inline uint32_t
RkgSuspOomWait (const RKG_OOM_HOLD_IN *In)
{
  uint32_t Why = 0u;

  if (In->Replied == 0u) {
    return 0u;
  }
  if (In->OomPending != 0u) {
    // 固件又报了 TILER_OOM：分块器停在等内核回复的点上，在这一点挂起可以恢复，放行。事件位要等驱动应答（CS_REQ 与 CS_ACK
    // 相同）之后才能再翻，所以上一次回复它已经取走，门铃一项也不再等 [推断]。驱动处理这次事件时会当场翻这个 CS 的门铃请求位
    // （照 panthor 的 cs_slot_process_irq_locked），这时的门铃位不属于上一次回复。
    return 0u;
  }
  if (In->DoorbellPending != 0u) {
    Why |= RKG_OOM_WAIT_DOORBELL;
  }
  if (In->NullReply != 0u && In->Progress == 0u) {
    Why |= RKG_OOM_WAIT_IR;
  }
  return Why;
}

// 暂缓中的 SUSPEND 这一轮怎么办。Why = 各队列 RkgSuspOomWait 的合并；HeldUs = 从第一次暂缓起的时长（µs）。
#define RKG_OOM_ACT_SEND      0u   // 不用暂缓：发出
#define RKG_OOM_ACT_HOLD      1u   // 暂缓，下一轮再判
#define RKG_OOM_ACT_SEND_CAP  2u   // 原因还在，但暂缓已到 RKG_OOM_HOLD_CAP_US：照发并写原因

static __inline uint32_t
RkgSuspOomHoldAct (uint32_t Why, uint64_t HeldUs)
{
  if (Why == 0u) {
    return RKG_OOM_ACT_SEND;
  }
  return (HeldUs >= RKG_OOM_HOLD_CAP_US) ? RKG_OOM_ACT_SEND_CAP : RKG_OOM_ACT_HOLD;
}

// 带中途抢占位的请求暂缓过 HeldUs 之后剩下的确认期限：系统的抢占窗口从请求到达时算起，暂缓的时长从回报期限里扣掉。
static __inline uint64_t
RkgSuspPreemptLimitAfterHold (uint64_t PreemptLimitUs, uint64_t HeldUs)
{
  return (HeldUs < PreemptLimitUs) ? PreemptLimitUs - HeldUs : 0u;
}

// 带中途抢占位的请求从发出 SUSPEND 算起的回报期限（µs），取两个截止时刻的晚者（依据见 render.h 的
// RKG_PREEMPT_PROGRESS_LIMIT_US）：AfterHoldUs 是按请求算的期限（RkgSuspPreemptLimitAfterHold 的结果）；
// ProgressAt 之后 ProgressLimitUs 是按节点进展算的截止时刻。SentAt、ProgressAt 是同一时钟的 100 ns 计数，ProgressAt
// 为 0 表示节点还没报过进展，只按请求算。进展的截止时刻已过（超时抢占：节点早就没有进展）时同样只按请求算。
static __inline uint64_t
RkgSuspPreemptAnswerUs (uint64_t AfterHoldUs, uint64_t SentAt, uint64_t ProgressAt, uint64_t ProgressLimitUs)
{
  uint64_t Deadline;
  uint64_t ByProgress = 0u;

  if (ProgressAt != 0u) {
    Deadline = ProgressAt + ProgressLimitUs * 10u;
    if (Deadline > SentAt) {
      ByProgress = (Deadline - SentAt) / 10u;
    }
  }
  return (ByProgress > AfterHoldUs) ? ByProgress : AfterHoldUs;
}

// 诊断注入开关 OomSuspendTestUs 原值的归一。Found = 0：注册表里没有这个值（或读不出），取 0（关）。回归一后的值；*Bad = 1
// 表示原值超过 RKG_OOM_TEST_US_MAX，调用方写一行原因。
static __inline uint32_t
RkgSuspOomTestUs (uint32_t Found, uint32_t Raw, uint32_t *Bad)
{
  *Bad = (Found != 0u && Raw > RKG_OOM_TEST_US_MAX) ? 1u : 0u;
  return (Found == 0u || *Bad != 0u) ? 0u : Raw;
}

// ---- 挂起在途时不回复的 TILER_OOM 之后的去向（诊断行，以及回槽时取哪个槽，见下面的 RkgOomDropPickSlot） ---------------------
// 开发板实测：挂起在途时不回复的 TILER_OOM 共 8 次。
// 7 次组回到挂起前的 CSG 槽（都是 CSG 6），恢复后 3～26 ms 固件再报；1 次组换到另一个槽恢复（CSG 1 → CSG 0），此后约 4.4 s
// 既没有 TILER_OOM 也没有作业完成，系统复位节点。恢复时固件读新槽的接口页，上面的 CS_REQ 事件位与
// HEAP_START/END 是新槽上一个组留下的。开发板读数分辨了这一点：换槽之后固件没再报（卡住时的现场
// req/ack 相同、pending none，驱动也没记下 TILER_OOM），不是驱动漏收中断（见 RkgOomDropPickSlot 前的说明）。
// 每条队列一份状态（RKG_QUEUE.OomDropState），按下面的事件推进，返回这一步要写哪一行：
//   DROP     RkgGroupProcessTilerOom 因挂起在途不回复：任何状态都回到 OFF（这一行由原有的 not replied 行写）
//   BIND     组回槽、CS 槽编程：OFF → BACK，写新槽接口页里的残留值；其余状态不变（之后的回槽不再写）
//   OOM      处理到这个 CS 的 TILER_OOM：BACK / STUCK → NONE，写"再报"
//   PROGRESS 环的取出点前进，或未完成作业已全部完成：OFF / BACK / STUCK → NONE，写"没再报而作业继续"
//   POLL     调度线程每轮对槽上的队列：BACK 且回槽已满 RKG_OOM_DROP_STALL_US → STUCK，写一次 CS 现场
// 回槽后多久没再报算卡住：开发板上 7 次再报都在不回复之后 26 ms 以内，增量渲染相邻两次 TILER_OOM 最长相隔 12 ms；取 100 ms，
// 远小于约 2～4 s 的系统复位。
#define RKG_OOM_DROP_STALL_US     100000u

#define RKG_OOM_DROP_NONE         0u   // 没有记下，或已有结果
#define RKG_OOM_DROP_OFF          1u   // 记下了不回复，组还没回槽
#define RKG_OOM_DROP_BACK         2u   // 组已回槽，等固件再报
#define RKG_OOM_DROP_STUCK        3u   // 回槽满 RKG_OOM_DROP_STALL_US 仍没再报、环也没前进（现场已写）

#define RKG_OOM_DROP_EV_DROP      1u
#define RKG_OOM_DROP_EV_BIND      2u
#define RKG_OOM_DROP_EV_OOM       3u
#define RKG_OOM_DROP_EV_PROGRESS  4u
#define RKG_OOM_DROP_EV_POLL      5u

#define RKG_OOM_DROP_LOG_NONE     0u
#define RKG_OOM_DROP_LOG_BACK     1u   // 回槽：同槽还是换槽，新槽 CS 接口页的残留值
#define RKG_OOM_DROP_LOG_RERAISED 2u   // 回槽之后固件再报了 TILER_OOM
#define RKG_OOM_DROP_LOG_PROGRESS 3u   // 没再报，环照样前进
#define RKG_OOM_DROP_LOG_STUCK    4u   // 没再报，环也不前进：CS 现场
#define RKG_OOM_DROP_LOG_KINDS    5u

// SinceBackUs：回槽到现在的时长（µs），只有 POLL 用。
static __inline uint32_t
RkgOomDropStep (uint32_t *State, uint32_t Event, uint64_t SinceBackUs)
{
  uint32_t S = *State;

  switch (Event) {
  case RKG_OOM_DROP_EV_DROP:
    *State = RKG_OOM_DROP_OFF;
    return RKG_OOM_DROP_LOG_NONE;
  case RKG_OOM_DROP_EV_BIND:
    if (S == RKG_OOM_DROP_OFF) {
      *State = RKG_OOM_DROP_BACK;
      return RKG_OOM_DROP_LOG_BACK;
    }
    return RKG_OOM_DROP_LOG_NONE;
  case RKG_OOM_DROP_EV_OOM:
    if (S == RKG_OOM_DROP_BACK || S == RKG_OOM_DROP_STUCK) {
      *State = RKG_OOM_DROP_NONE;
      return RKG_OOM_DROP_LOG_RERAISED;
    }
    return RKG_OOM_DROP_LOG_NONE;                  // OFF：挂起还在途，这次照样不回复，接着由 DROP 记下
  case RKG_OOM_DROP_EV_PROGRESS:
    if (S != RKG_OOM_DROP_NONE) {
      *State = RKG_OOM_DROP_NONE;
      return RKG_OOM_DROP_LOG_PROGRESS;
    }
    return RKG_OOM_DROP_LOG_NONE;
  case RKG_OOM_DROP_EV_POLL:
    if (S == RKG_OOM_DROP_BACK && SinceBackUs >= RKG_OOM_DROP_STALL_US) {
      *State = RKG_OOM_DROP_STUCK;
      return RKG_OOM_DROP_LOG_STUCK;
    }
    return RKG_OOM_DROP_LOG_NONE;
  default:
    return RKG_OOM_DROP_LOG_NONE;
  }
}

// ---- 不回复过 TILER_OOM 的组回原槽 ----
// 开发板实测：挂起在途时不回复的 TILER_OOM
// 之后，组回到原 CSG 槽的 15 次固件都在 3～26 ms 内再报；换槽恢复的 3 次（CSG 1→0、2→4、3→4）都再也没报、环不动，约 4 s
// 后系统复位。回槽前读到的值：原槽 8 次，CS_REQ 与 CS_ACK 的 TILER_OOM 位都还不同（0/1 或 1/0，与不回复时
// 一样，事件挂着）；换槽那次新槽是上一个组留下的 0/0，而不回复时这个 CS 是 req 1、ack 0，新槽的 req 位正好等于固件的 ack 位；
// 卡住 112 ms 时现场 req 00000501 ack 00000001（pending none），驱动没记下 TILER_OOM。CS 接口页按 CSG 槽与 CS 号分
// [参考: ref/linux/panthor/panthor_fw.c:318-324]，换槽后固件恢复时读的是新槽的 CS_REQ 与 HEAP_START/END（这里都是 0）；
// panthor 回槽编程只改 IDLE 与 STATE 位、不搬事件位 [参考: ref/linux/panthor/panthor_sched.c:1185-1213]，恢复取编号最小的空槽
// [参考: ref/linux/panthor/panthor_sched.c:2365]，不看组挂起前在哪个槽。两次换槽都是别的组在同一段时间先回槽，
// 取走了编号更小的原槽；另一次原槽空着，只是编号比 CSG 0 大。按读数，固件按新槽的 CS_REQ 判这次 TILER_OOM
// 已被应答，不再报 [推断]。回原槽时接口页与不回复时完全相同，是开发板上唯一验证过的做法；把旧槽的事件位搬到新槽要改
// 新槽上属于固件握手的位，没有读数，不采用。
// 绑槽取哪个空槽：Free = 空槽位图；Own = 本组要回的槽（某条队列不回复过 TILER_OOM、还没回过槽时是当时所在的槽，否则 -1）；
// Reserved = 其他离槽组按同一规则要回的槽的位图。
//  1. Own 空着 → Own；
//  2. 否则取不在 Reserved 里的编号最小的空槽；
//  3. 空槽都被预留时取编号最小的空槽：只作最后处理，不让等槽的组卡住（回槽诊断行照样写出换槽）；
//  4. 没有空槽 → -1。
static __inline int32_t
RkgOomDropPickSlot (uint32_t Free, int32_t Own, uint32_t Reserved)
{
  uint32_t Pick;
  int32_t  i;

  if (Free == 0u) {
    return -1;
  }
  if (Own >= 0 && Own < 32 && (Free & (1u << (uint32_t)Own)) != 0u) {
    return Own;
  }
  Pick = ((Free & ~Reserved) != 0u) ? (Free & ~Reserved) : Free;
  for (i = 0; i < 32; i++) {
    if ((Pick & (1u << (uint32_t)i)) != 0u) {
      return i;
    }
  }
  return -1;
}

// ---- 挂起到上限仍未确认时的现场判读 ----
// 开发板实测（record-hwenc 停设备）：组 4101 在 CSG 0 上包中途挂起（确认 1926 us）、
// 重提交认领之后 RESUME（确认 443 us），51 ms 后第二次抢占的 SUSPEND 907628 us 没有确认（Ack 3、req 2），TERMINATE 也不确认；
// 随后停 MCU、清缓存（GPU_CMD 00003304）与软复位都超时，GPU_STATUS 00000001。转储的 MMU_INT_RAWSTAT 是 00ff0000、
// GPU_FAULTSTATUS 与 AS0 FAULTSTATUS 都是 0、页错误计数 0。MMU_INT_RAWSTAT 的 [31:16] 在 CSF 上是各 AS 的命令完成位，
// 不是总线错误 [参考: ref/linux/panthor/panthor_mmu.c:661-665]（mcupt.h 的 McuPtFaultDecode 同一读法），所以这次没有任何
// 故障锁存。超时那一刻只有挂起超时与终止超时两行，没有能区分候选根因的读数；group.c 的 RkgCsgSuspStuckNoteLocked 在升级
// 为终止之前读一次现场，按下面的次序判一类，与读数写进同一行：
//  1. FAULT：MMU_INT_RAWSTAT[15:0] 有页错误位、某个 AS 的 FAULTSTATUS 非 0、或 GPU_FAULTSTATUS 的异常类型非 0（0x80 是
//     总线错误）——GPU 访问了已拆掉或不可达的映射；
//  2. BUS_IDLE：PMU 总线空闲应答（0x118）的 GPU 位为 1——GPU 的总线口被请求空闲，访存做不完；
//  3. VOP_FAULT：显示 IOMMU 有一组停在页错误态（STATUS bit1）——两者共用读通路时，挂着的读会占住 GPU 的访存通路
//     [推断，见 docs/kmd/firmware/mcu-boot/troubleshooting.md 的"可能的原因"]；
//  4. ENGINE_BUSY：没有故障，着色核或平铺器仍在执行（SHADER_PWRACTIVE / TILER_PWRACTIVE 非 0）——在跑的作业不让出：访存
//     发出后不返回也不报错，或着色器不结束；复位时的清缓存能把两者分开（前者清缓存也超时）；
//  5. FW_SILENT：没有故障，执行单元也都空闲——固件自己没有处理这笔请求（恢复路径留下的状态、固件内部卡住）。
// 只判读输入，不读写寄存器；读不到的项由调用者填 0。
#define RKG_SUSP_STUCK_FW_SILENT     0u
#define RKG_SUSP_STUCK_FAULT         1u
#define RKG_SUSP_STUCK_BUS_IDLE      2u
#define RKG_SUSP_STUCK_VOP_FAULT     3u
#define RKG_SUSP_STUCK_ENGINE_BUSY   4u

#define RKG_SUSP_STUCK_MMU_PF_MASK   0x0000FFFFu   // MMU_INT_RAWSTAT 的页错误位（mcupt.h 的 MCUPT_MMU_IRQ_FAULT_MASK）
#define RKG_SUSP_STUCK_GPU_EXC_MASK  0x000000FFu   // GPU_FAULTSTATUS 的异常类型（mcupt.h 的 MCUPT_GPU_FAULT_EXC_MASK）
#define RKG_SUSP_STUCK_PMU_GPU_BIT   0x00000001u   // PMU 总线空闲应答的 GPU 位（regs.h 的 PMU_GPU_BIT）
#define RKG_SUSP_STUCK_VOP_FAULT_ST  0x00000002u   // 显示 IOMMU STATUS 的页错误位（rk_iommu_v2.h 的 RKG_VID_MMU_ST_FAULT）

typedef struct _RKG_SUSP_STUCK_IN {
  uint32_t MmuRawStat;      // MMU_INT_RAWSTAT
  uint32_t GpuFaultStatus;  // GPU_FAULTSTATUS
  uint32_t AsFaultMask;     // bit n = AS n 的 FAULTSTATUS 非 0
  uint32_t PmuIdleAck;      // PMU 0x118 原值（PMU 没映射时 0）
  uint32_t VopMapped;       // 1 = VopStatus 是即时读数（显示 IOMMU 窗口已映射）
  uint32_t VopStatus[2];    // 显示 IOMMU 组 0、组 1 的 STATUS
  uint64_t ShaderActive;    // SHADER_PWRACTIVE
  uint64_t TilerActive;     // TILER_PWRACTIVE
} RKG_SUSP_STUCK_IN;

static __inline uint32_t
RkgSuspStuckVerdict (const RKG_SUSP_STUCK_IN *In)
{
  if ((In->MmuRawStat & RKG_SUSP_STUCK_MMU_PF_MASK) != 0u || In->AsFaultMask != 0u ||
      (In->GpuFaultStatus & RKG_SUSP_STUCK_GPU_EXC_MASK) != 0u) {
    return RKG_SUSP_STUCK_FAULT;
  }
  if ((In->PmuIdleAck & RKG_SUSP_STUCK_PMU_GPU_BIT) != 0u) {
    return RKG_SUSP_STUCK_BUS_IDLE;
  }
  if (In->VopMapped != 0u && ((In->VopStatus[0] | In->VopStatus[1]) & RKG_SUSP_STUCK_VOP_FAULT_ST) != 0u) {
    return RKG_SUSP_STUCK_VOP_FAULT;
  }
  if (In->ShaderActive != 0u || In->TilerActive != 0u) {
    return RKG_SUSP_STUCK_ENGINE_BUSY;
  }
  return RKG_SUSP_STUCK_FW_SILENT;
}

static __inline const char *
RkgSuspStuckName (uint32_t Verdict)
{
  switch (Verdict) {
  case RKG_SUSP_STUCK_FAULT:
    return "a GPU access faulted: a mapping still in use is missing or unreachable";
  case RKG_SUSP_STUCK_BUS_IDLE:
    return "the GPU bus port is idle-requested at the PMU: its memory accesses cannot complete";
  case RKG_SUSP_STUCK_VOP_FAULT:
    return "a display IOMMU group is stuck in a page fault while no GPU fault is latched";
  case RKG_SUSP_STUCK_ENGINE_BUSY:
    return "no fault latched and the cores are still executing: the running job does not yield (memory accesses not "
           "returning, or a shader that does not end)";
  default:
    return "no fault latched and the cores are idle: the firmware does not act on the request";
  }
}
