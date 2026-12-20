// jobtimeout.h：作业超时的纯判定——离槽时计时停不停、状态刷新请求这一轮做什么、挂起再恢复时截止时间从哪算。
// SPDX-License-Identifier: MIT
// Copyright 2023 Collabora ltd.
// Copyright (c) 2026 Meari
// 上面的上游版权行照 Linux drivers/gpu/drm/panthor/panthor_sched.c 保留；panthor 按其双许可中的 MIT 使用。
//
// 文档：KMD-RCV-DET
//
// 编译约束同 logring.h / engreset.h：不引用 ntddk.h 与 render.h，内核（submit.c、group.c）与主机单测
// （test/hosttest_core.c）编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。输入是调用方在 SchedLock 下
// 取的快照，这里只做判定：不访问锁、不读写寄存器、不解引用指针。
//
// 规则对照 panthor（[参考: ref/linux/panthor/panthor_sched.c:1108-1150]、[参考: ref/linux/panthor/panthor_sched.c:3413-3494]）：
//  - 作业超时只看完成情况（与取出点的前进）：截止时间到了、仍没有进展就判超时，杀组。超时检查不向固件发请求，
//    也不因为队列在等 SYNC_WAIT 而续期。
//  - 组离槽（调度换出、系统挂起）时停表：保存队列剩余的超时时间，回槽时按剩余时间接着计。例外是"这个队列阻塞、
//    整组都空闲或阻塞、组还能运行"：能解开等待的只有外部信号，计时不停，离槽组照样会到期（queue_suspend_timeout_locked）。
//    阻塞与空闲位由固件确认挂起或 STATUS_UPDATE 时同步（group.c 的 RkgCsgSyncQueuesStateLocked）。
//  - STATUS_UPDATE 由调度线程异步发出、不等待（panthor 在 tick 里发），下一轮看确认；超过确认上限仍未确认就判引擎
//    无响应，本轮不再向其余槽发请求。
//  - 挂起请求在途的时长（SUSPEND 已发出、固件还没有确认）不计入，但累计加回量以一份超时为限（见下文）。
//  - 与 panthor 不同的一处：硬件调度下到期时先按组判、再看能不能抢占（文件末尾"硬件调度下作业超时到期时怎么判"）。
//    panthor 到期即杀；Windows 判超时看能不能抢占、不看跑了多久，硬件调度下这个判据由驱动承担。
#pragma once

#include "rk3588gpu_wddm.h"

// CS status_blocked_reason 的 SYNC_WAIT、SB_WAIT（等 scoreboard）、RESOURCE（等引擎资源）与 UNBLOCKED
// [参考: ref/linux/panthor/panthor_fw.h]（`CS_STATUS_BLOCKED_REASON_*`）。在这里抄一份编号，是为了本头在主机单测里
// 不用引入内核头。
#define RKG_JT_BLOCKED_SYNC_WAIT  3u
#define RKG_JT_BLOCKED_SB_WAIT    1u
#define RKG_JT_BLOCKED_RESOURCE   5u
#define RKG_JT_BLOCKED_UNBLOCKED  0u

// 组离槽时这个队列的计时停不停（queue_suspend_timeout_locked 的例外）。CanRun：组还能运行（group_can_run）；
// Queue：队列下标；IdleQueues / BlockedQueues：固件最后一次刷新时的空闲与阻塞位。返回 1 = 计时不停（不保存剩余，
// 离槽组照样到期），0 = 停表。
static uint32_t
RkgJobTimeoutKeepsRunning (uint32_t CanRun, uint32_t Queue, uint32_t QueueCount, uint32_t IdleQueues, uint32_t BlockedQueues)
{
  uint32_t All;

  if (CanRun == 0u || QueueCount == 0u || QueueCount > 32u || Queue >= QueueCount || (BlockedQueues & (1u << Queue)) == 0u) {
    return 0u;
  }
  All = (QueueCount == 32u) ? 0xFFFFFFFFu : ((1u << QueueCount) - 1u);
  return (((IdleQueues | BlockedQueues) & All) == All) ? 1u : 0u;   // group_is_idle：整组都空闲或阻塞
}

// 离槽组的一个队列这一轮要不要判到期：只有离槽时计时没有停的队列（SuspSince 为 0，见上一函数）带着截止时间，
// 到了截止时间就判（之后调用方再查一次完成）。停表的队列（SuspSince 非 0）与没有截止时间的队列不判。
static uint32_t
RkgJobTimeoutOffSlotDue (uint64_t SuspSince, uint64_t Deadline, uint64_t Now)
{
  return (SuspSince == 0u && Deadline != 0u && Now >= Deadline) ? 1u : 0u;
}

// 一个在槽组这一轮的状态刷新请求（CSG_STATUS_UPDATE）做什么。SentAt：在途请求的发出时刻（0 = 没有）；Acked：
// req 与 ack 的 STATUS_UPDATE 位一致；AckLimit：确认上限（100 ns）；Want：组里有队列已经过半个超时没有进展；
// SuspPending：槽上有挂起在等确认（固件在状态转换完成前不确认同一个 req 字里的其它请求，不发）。
#define RKG_JT_SU_NONE    0u   // 不发
#define RKG_JT_SU_SEND    1u   // 发出，不等确认
#define RKG_JT_SU_WAIT    2u   // 在途，未到上限
#define RKG_JT_SU_ACKED   3u   // 已确认：同步阻塞与空闲位
#define RKG_JT_SU_FAILED  4u   // 在途超过上限：判引擎无响应，本轮不再向其余槽发请求

static uint32_t
RkgJobTimeoutStatusStep (uint64_t SentAt, uint32_t Acked, uint64_t Now, uint64_t AckLimit, uint32_t Want,
                         uint32_t SuspPending)
{
  if (SentAt != 0u) {
    if (Acked != 0u) {
      return RKG_JT_SU_ACKED;
    }
    return (Now >= SentAt && Now - SentAt >= AckLimit) ? RKG_JT_SU_FAILED : RKG_JT_SU_WAIT;
  }
  return (Want != 0u && SuspPending == 0u) ? RKG_JT_SU_SEND : RKG_JT_SU_NONE;
}

// Extract 是否已走出当前队头作业（Extract 与 LastExtract、HeadRingEnd 均为 64 位单调字节偏移）。
// 只在当前作业内推进（例如 +0x28 的 CALL 指令处把 Extract 刷回）不算进展，不续超时。
static uint32_t
RkgJobTimeoutExtractProgress (uint64_t Extract, uint64_t LastExtract, uint64_t HeadRingEnd)
{
  return (Extract != LastExtract && Extract >= HeadRingEnd) ? 1u : 0u;
}

// Deadline == 0 时的下一份截止时间（在槽上的最后处理路径）。LastProgress 非 0 = 这个队列跑到过，从它接着算，
// 不重置已等的时间；LastProgress == 0 = 新队列，从 Now 起算。
static uint64_t
RkgJobTimeoutNextDeadline (uint64_t Now, uint64_t LastProgress, uint64_t Timeout)
{
  return ((LastProgress != 0) ? LastProgress : Now) + Timeout;
}

// 组离槽时（RkgCsSlotResetLocked）保存的剩余超时，回槽时按它接着算，离槽的时长不计入。
// Deadline 有效且在未来 → 剩余；已过期（该杀没杀，超时检查还没跑到）→ 0，回槽后立即到期；
// Deadline == 0（离槽时没有未完成作业）→ 整份超时，同 panthor 的"计时器没在跑就存整份"。
static uint64_t
RkgJobTimeoutSuspendRemain (uint64_t Now, uint64_t Deadline, uint64_t Timeout)
{
  if (Deadline == 0) {
    return Timeout;
  }
  return (Deadline > Now) ? Deadline - Now : 0;
}

// 作业超时只计组能运行的在槽时间。CSG SUSPEND 发出之后、固件确认之前，组仍在槽上，但固件正在停它，命令流
// 不前进；这段时长在离槽时加回剩余超时（下面两个函数）。对照 panthor：它的计时到 CS 槽复位才停，挂起请求在途
// 的时间计入（panthor_sched.c 的 queue_suspend_timeout 在 cs_slot_reset_locked 里调用）。本驱动发 SUSPEND 的来源比
// panthor 的时间片轮转多：空闲换出、时间片轮转、按 VM 换出，以及系统抢占时对仍在执行被切下包的组发的挂起；开发板实测
// 挂起确认要 40～255 ms。抢占频繁时（桌面合成每帧都可能抢占），照 panthor 的口径一个组的 5 s 超时会大半耗在挂起请求
// 在途的时间上。
//
// 这次离槽可以加回多少。
//  - AckWait：这次挂起从发出 SUSPEND 到确认的时长；终止等不经挂起的离槽为 0。
//  - Overdue：离槽时截止时间已经过去多久。过期之后的时间本来就没有从剩余超时里扣（剩余不为负），不加回；
//    整个挂起都发生在过期之后时加返回 0，回槽后的第一次检查立即到期。
//  - Credited：自上次进展以来已经加回的累计。累计上限是一份超时：一个没有进展的队列在槽上（能运行的时间加上
//    挂起请求在途的时间）最多停留两份超时就会到期，接连的挂起不能把判定无限推后。
static uint64_t
RkgJobTimeoutAckCredit (uint64_t AckWait, uint64_t Overdue, uint64_t Credited, uint64_t Timeout)
{
  uint64_t Counted = (AckWait > Overdue) ? AckWait - Overdue : 0;
  uint64_t Room = (Credited < Timeout) ? Timeout - Credited : 0;

  return (Counted < Room) ? Counted : Room;
}

// 把加回量并进离槽时保存的剩余超时。结果不超过整份超时：加回的量不能让一个队列得到比刚有进展时更长的期限。
static uint64_t
RkgJobTimeoutCreditAckWait (uint64_t Remain, uint64_t Credit, uint64_t Timeout)
{
  if (Remain >= Timeout || Credit >= Timeout - Remain) {
    return Timeout;
  }
  return Remain + Credit;
}

// 作业超时诊断：在槽时间里组能运行的那一部分 = 在槽时间 − 挂起从发出到确认的累计。两个量来自不同的记账点，
// 后者偏大时结果取 0，不下溢。
static uint64_t
RkgJobTimeoutRunnable (uint64_t InSlot, uint64_t AckWait)
{
  return (InSlot > AckWait) ? InSlot - AckWait : 0;
}

// 组回槽时（RkgCsSlotProgLocked）的下一份截止时间：从保存的剩余时间接着算。
static uint64_t
RkgJobTimeoutResumeDeadline (uint64_t Now, uint64_t Remain)
{
  return Now + Remain;
}

// ---- 硬件调度下作业超时到期时怎么判 ----
// 开发板实测（D12-ADV-RT:vkd3d-rt，HwSch 1）：组 4850（CSG 6）的 CS 3、CS 4 在 SYNC_WAIT
// （blocked reason 3、status_wait c1000000），CS 5 在等计算端点（blocked reason 5、req_resource 00000001、scoreboards 0），
// 本组的 status_ep_cur 00000000、executing 00；端点被同时在槽的组 4860（CSG 3）占着（status_ep_cur 00000004，它的 CS 5
// 是 blocked reason 1、scoreboards 000000c3），该组按"同组还有能运行的队列"每 5 s 续期。队列 5 自己的 5000 ms 到期被判死、
// 整组被杀并报 GPU_ENGINE_TIMEOUT——合法排队等资源被误杀，不是挂死。
// 开发板实测（HwSch 1，vkd3d 的 test_raytracing_huge_dispatch）：组 5044 的三条硬件队列里，CS 3、
// CS 4 在 SYNC_WAIT（blocked reason 3、scoreboard 0）等同组的 CS 5 做完约 30 s 的派发；CS 5 在执行（blocked reason 1 即
// 等 scoreboard、scoreboards 00000033，CSG status_ep_cur 00000004），作业一个个完成（杀组时它的进度栅栏已到 7）。CS 3 按
// 自己的 5 s 作业超时到期，整组被杀、报 GPU_ENGINE_TIMEOUT；软件调度下同一测试 3 次都在约 32 s 通过。改判的规则：
//  - 只在硬件调度下改判。软件调度照旧到期即杀组：系统有自己按抢占判的超时，行为不变。
//  - 队列在 SYNC_WAIT 阻塞、同组还有别的队列能运行（有未完成作业、不空闲也不阻塞）：能解开它的可能就是同组的队列，进展
//    按组判，这个队列续一份超时、不单独杀组（panthor 的 group_is_idle 口径，与 RkgJobTimeoutKeepsRunning 同一判据）。能
//    运行的那条队列有自己的截止时间，它卡住时由它判。
//  - 否则，到期的队列自己在等引擎资源（blocked reason 5 即 RESOURCE）、本组没有 CS 在执行（ExecQueues 与在飞队列不相交），
//    而同一时刻另有在槽的组占着端点（它的 CSG status_ep_cur 非 0，或被后到的高优先级短组抢走而呈 status_ep_cur 0 但仍有
//    CS 呈 RESOURCE + scoreboard 非 0，见 RkgJobTimeoutGroupHoldsEndpoint）并且有进展（RkgJobTimeoutOwnerProgress：它的 CS 在
//    执行，或它在飞队列里有作业在最近一份超时之内完成过、它自己在最近一份超时之内续过期）：这是合法地排队等另一个组让出端点，
//    续一份超时（RKG_JT_EXP_RENEW_RES、RKG_QUEUE.JtResRenews）。连续因资源续期不超过 RKG_JT_RES_RENEW_MAX（6 次，
//    JobTimeoutMs 缺省 5000 时 30 s），超过就照旧杀组。上限只是截断，不是"那个组还活着"的证明：两个组可以互相作证——A 的
//    JtRenewAt 在 A 自己续期时刷新，而那次续期又可能正是"B 占着端点并且还在动"给的（B 同理）。占着端点的那组自己挂死会由
//    它自己的超时（抢占探测不确认、系统挂起超时）抓到。
//  - 否则组里有 CS 在执行（RkgJobTimeoutCsExecuting）：发一次 SUSPEND 作为抢占探测（suspack.h 的 RKG_SUSP_PROBE），上限内
//    确认就按整份超时重算截止时间（RkgJobTimeoutProbePassed），不确认走现有的升级终止与杀组。探测在途时等它的结果。挂起门
//    不开（预留区不可达，挂起的写回会页错误）时发不了探测，照旧杀组。
//  - 其余（整组阻塞或空闲、没有 CS 在执行、没有别的组占着端点或它没有进展）照旧杀组。
//  - 阻塞、空闲与执行位是固件最后一次刷新时的（STATUS_UPDATE 或挂起的确认，group.c 的 RkgCsgSyncQueuesStateLocked），
//    要求刷新发生在组这一次上槽之后：回槽之前的接口页可能是这个槽上一个组留下的。还没刷新时等一轮：过了截止时间的
//    队列必定请求刷新（submit.c），确认上限 100 ms，超时判引擎无响应。

// 一个 CS 在执行或持着执行上下文（抢占探测与端点归属的前提），两条判据：
//  - 固件给这个 CSG 分了端点（CSG_STATUS_EP_CURRENT 非 0），这个 CS 有未完成的延后操作（scoreboard 非 0），且不在等
//    同步对象、资源或别的条件（阻塞原因是 UNBLOCKED 或 SB_WAIT）；
//  - 端点被后到的高优先级短组抢走（CSG_STATUS_EP_CURRENT 归零），本 CS 呈等资源（RESOURCE，5）且仍有未完成的延后操作
//    （scoreboard 非 0）：占核长组还在执行，只是端点被短组抢走，同样判为在执行/持端点。
static uint32_t
RkgJobTimeoutCsExecuting (uint32_t Reason, uint32_t Scoreboards, uint32_t EpCurrent)
{
  if (Scoreboards == 0u) {
    return 0u;
  }
  if (EpCurrent != 0u) {
    return (Reason == RKG_JT_BLOCKED_UNBLOCKED || Reason == RKG_JT_BLOCKED_SB_WAIT) ? 1u : 0u;
  }
  return (Reason == RKG_JT_BLOCKED_RESOURCE) ? 1u : 0u;
}

// 另一个在槽组是否占着端点：分到了端点（EpCurrent 非 0），或端点被后到的高优先级短组抢走（EpCurrent 0）但本组仍有
// CS 呈持端点态。后者由 RkgJobTimeoutCsExecuting 在 EpCurrent 0 时只认 RESOURCE + scoreboard 的 CS 保证，因此它的执行位
// 与在飞队列位图相交就说明它持着端点。ExecQueues / InFlight 是该组的执行位与有未完成作业的队列位图。
static uint32_t
RkgJobTimeoutGroupHoldsEndpoint (uint32_t EpCurrent, uint32_t ExecQueues, uint32_t InFlight)
{
  if (EpCurrent != 0u) {
    return 1u;
  }
  return ((ExecQueues & InFlight) != 0u) ? 1u : 0u;
}

// 占着端点的那个在槽组还在动：三条判据任一条命中。ExecQueues / InFlight：它的执行位与有未完成作业的队列位图；
// LastProgress：它那些在飞队列里最近一次进展的时刻（0 = 没有）；RenewAt：它最近一次续作业超时的时刻（0 = 没续过）；
// Now / Timeout：这一轮的现在与一份 JobTimeoutMs（100 ns）。顺序是先看有没有作业完成过，再看固件的执行位，最后看它自己
// 还在不在续期。时刻比 Now 还新（时钟或记账不一致）与为 0 都按"没有"算，相减不下溢，与该头其余函数的写法一致。
static uint32_t
RkgJobTimeoutOwnerProgress (uint32_t ExecQueues, uint32_t InFlight, uint64_t LastProgress, uint64_t RenewAt,
                            uint64_t Now, uint64_t Timeout)
{
  if (LastProgress != 0u && Now >= LastProgress && Now - LastProgress <= Timeout) {
    return 1u;
  }
  if ((ExecQueues & InFlight) != 0u) {
    return 1u;
  }
  if (RenewAt != 0u && Now >= RenewAt && Now - RenewAt <= Timeout) {
    return 1u;
  }
  return 0u;
}

#define RKG_JT_EXP_KILL   0u   // 判超时、杀组（改动前到期的唯一结果）
#define RKG_JT_EXP_WAIT   1u   // 这一轮不判：探测在途，或这三个位图还没在这次上槽之后刷新过
#define RKG_JT_EXP_RENEW  2u   // SYNC_WAIT 阻塞、同组还有能运行的队列：续一份超时
#define RKG_JT_EXP_PROBE  3u   // 组里有 CS 在执行：发 SUSPEND 作为抢占探测
#define RKG_JT_EXP_RENEW_RES 4u // 队列在等引擎资源、另一个在槽组占着端点并且有进展：续一份超时

// 连续因等资源续期的上限：6 次（JobTimeoutMs 缺省 5000 时 30 s）。上限只防两个组互相等对方的死循环——占着端点的那组
// 自己挂死时由它自己的作业超时（抢占探测不确认、系统挂起超时）抓到，等资源的一组不需要无限等下去。
// 它也只是截断，不能当成"那个组还活着"的证明：两个组可以互相作证——A 组的 JtRenewAt 在 A 自己续期时刷新，而 A 的那次
// 续期又可能正是"B 占着端点并且还在动"给的（B 同理），于是两边的进展判据互相成立。截断靠的就是这个上限。
#define RKG_JT_RES_RENEW_MAX 6u

typedef struct _RKG_JT_EXPIRY_IN {
  uint32_t HwSch;          // 1 = 硬件调度打开（RKG_ENGINE.HwSchActive）
  uint32_t Queue;          // 到期的队列下标
  uint32_t QueueCount;
  uint32_t InFlight;       // 有未完成作业的队列位图（驱动的簿记，即时）
  uint32_t IdleQueues;     // 固件最后一次刷新时的空闲、阻塞与执行位
  uint32_t BlockedQueues;
  uint32_t ExecQueues;
  uint32_t Fresh;          // 1 = 这三个位图在组这一次上槽之后刷新过
  uint32_t ProbePending;   // 1 = 槽上的挂起请求带抢占探测位（已发出，或因 tiler OOM 暂缓中）
  uint32_t StatusPending;  // 1 = 这个槽有 STATUS_UPDATE 已发出或本轮要发、还没确认
  uint32_t GateOk;         // 1 = 挂起门开着（预留区可达）
  uint32_t DueReason;      // 到期队列自己的阻塞原因（CS_STATUS_BLOCKED_REASON；0xff = 读不到）
  uint32_t ResRenews;      // 这条队列连续因等资源续期的次数（RKG_QUEUE.JtResRenews）
  uint32_t EpOtherGroup;   // 同一时刻占着端点的另一个在槽组的组号（0 = 没有）
  uint32_t EpOtherCurrent; // 它的 CSG_STATUS_EP_CURRENT（固件分给它的端点；被抢走时为 0）
  uint32_t EpOtherHeld;    // 1 = 端点被后到的高优先级短组抢走（EpOtherCurrent 为 0）但本组仍持端点
  uint32_t EpOtherProgress;// 1 = 它这一轮有进展（CS 在执行，或最近一份超时之内续过期、有作业完成）
} RKG_JT_EXPIRY_IN;

// 等资源续期的前提（不看这个队列已经续过几次）：到期的队列自己在等引擎资源（RESOURCE）、本组没有 CS 在执行（执行位与在飞
// 队列不相交）、同一时刻另有在槽的组占着端点（EpOtherCurrent 非 0，或端点被抢走但仍持端点即 EpOtherHeld 为 1）并且有
// 进展（RkgJobTimeoutOwnerProgress）。判定用一次，调用方写"上限用满"那一行日志时用同一次，不各自抄一遍条件。
static uint32_t
RkgJobTimeoutResWait (const RKG_JT_EXPIRY_IN *In)
{
  uint32_t All;

  if (In->DueReason != RKG_JT_BLOCKED_RESOURCE || In->EpOtherGroup == 0u ||
      (In->EpOtherCurrent == 0u && In->EpOtherHeld == 0u) || In->EpOtherProgress == 0u || In->QueueCount == 0u ||
      In->QueueCount > 32u) {
    return 0u;
  }
  All = (In->QueueCount == 32u) ? 0xFFFFFFFFu : ((1u << In->QueueCount) - 1u);
  return ((In->ExecQueues & In->InFlight & All) == 0u) ? 1u : 0u;
}

// 判定次序：探测在途或位图不新 → 等；SYNC_WAIT 阻塞且同组有能运行的队列 → 续期；到期的队列自己在等引擎资源、本组没有
// CS 在执行、另一个在槽组占着端点并有进展 → 按资源续期（连续超过 RKG_JT_RES_RENEW_MAX 次就杀组）；有 CS 在执行且挂起门开
// → 探测，但这个槽的 STATUS_UPDATE 还没确认时先等一轮：固件在 SUSPEND 的状态转换完成之前不确认同一个 req 字里的其它请求
// （suspack.h 文件头），状态刷新会超过 100 ms 的确认上限而判引擎无响应；它确认的那一轮（随即同步位图、清发出时刻）就发
// 探测。其余 → 杀组。资源续期与探测互斥：前者要求本组没有 CS 在执行。
static uint32_t
RkgJobTimeoutExpiryPlan (const RKG_JT_EXPIRY_IN *In)
{
  uint32_t All, Bit, Runnable, Executing;

  if (In->HwSch == 0u || In->QueueCount == 0u || In->QueueCount > 32u || In->Queue >= In->QueueCount) {
    return RKG_JT_EXP_KILL;
  }
  if (In->ProbePending != 0u || In->Fresh == 0u) {
    return RKG_JT_EXP_WAIT;
  }
  All = (In->QueueCount == 32u) ? 0xFFFFFFFFu : ((1u << In->QueueCount) - 1u);
  Bit = 1u << In->Queue;
  Runnable = In->InFlight & All & ~Bit & ~(In->IdleQueues | In->BlockedQueues);
  if ((In->BlockedQueues & Bit) != 0u && Runnable != 0u) {
    return RKG_JT_EXP_RENEW;
  }
  Executing = In->ExecQueues & In->InFlight & All;
  if (RkgJobTimeoutResWait(In) != 0u) {
    return (In->ResRenews < RKG_JT_RES_RENEW_MAX) ? RKG_JT_EXP_RENEW_RES : RKG_JT_EXP_KILL;
  }
  if (Executing != 0u && In->GateOk != 0u) {
    return (In->StatusPending != 0u) ? RKG_JT_EXP_WAIT : RKG_JT_EXP_PROBE;
  }
  return RKG_JT_EXP_KILL;
}

// 抢占探测确认之后，一个有未完成作业的队列的新期限（组已离槽，RkgCsSlotResetLocked 已按离槽规则记过账：截止时间已过，
// 保存的剩余是 0）。停表的队列（SuspSince 非 0）回槽时从整份超时接着算；计时没停的队列（离槽时阻塞且整组空闲，例如执行
// 的那条恰好在挂起时做完）从现在起给整份超时，真卡住时下一次到期再判。探测确认只说明 GPU 能被抢占、没有挂死，不是这个
// 队列的进展：调用方不动 LastProgress，杀组行的 waited 照样从上一次真进展算。返回 1 = 改了 *Remain，0 = 改了 *Deadline。
static uint32_t
RkgJobTimeoutProbePassed (uint64_t SuspSince, uint64_t Now, uint64_t Timeout, uint64_t *Remain, uint64_t *Deadline)
{
  if (SuspSince != 0u) {
    *Remain = Timeout;
    return 1u;
  }
  *Deadline = Now + Timeout;
  return 0u;
}

// ---- 同槽同档（或低档压高档）在槽组端点饥饿：受控让出判定 ----
// 背景（开发板上 D12-ADV-RT:cts-rtp 的读数）：8 个 CSG 槽只占 4 槽（槽未满），深递归组（tier 1、CSG 2、
// fw prio 13）按静态固件优先级一直占着端点，亮屏桌面 dwm.exe（tier 1、CSG 3、fw prio 12）的 CS 1 连续 35 s 呈 blocked
// reason 5 (RESOURCE)，5 s 续期 6 次用尽 RKG_JT_RES_RENEW_MAX 后遭 KMD 误杀。槽满时间片轮转只处理"有组等槽"，覆盖不到
// 同在槽的这两组。规则（快照由调用方在 SchedLock 下取，这里只做纯判定，不访问锁 / 寄存器 / 指针）：
//  - 持端点组（Victim）必须：有未完成作业、持端点、连续在槽满自己的时间片（含宽限期，0 = 关）、挂起守卫全过；
//  - 等待组（Waiter）必须：有未完成作业、在等引擎资源（RESOURCE）、连续无进展达到公平阈值、挂起守卫全过；
//  - 严格档位隔离：Victim.Tier <= Waiter.Tier（低档等待组绝不能迫使高档 / 中档组让出），且 Waiter.FwPrio < Victim.FwPrio；
//  - 多个候选时按 Victim 档位最低、fw prio 最高、连续在槽最久（RunTicks 大 = SlotStart 小）、槽号最小确定性地挑一个；
//  - 返回要挂起让出的槽下标，-1 = 不让出（零流量）。
// 公平等待阈值（ms）：max(400, min(1000, 20 × TimeSliceMs))，且不超过 JobTimeoutMs 的一半；任一项为 0 → 0（关）。
// 缺省 50 ms / 5000 ms → 1000 ms（远小于 5 s 作业超时）；preempt-load 的 2000 ms → 1000 ms（正好一半，短 900 ms 的
// spin 包在阈值内自然完成、不触发让出）。
#define RKG_JT_FAIR_MIN_MS      400u
#define RKG_JT_FAIR_MAX_MS      1000u
#define RKG_JT_FAIR_SLICE_MULT  20u
#define RKG_JT_FAIR_SLOTS       8u
// 公平让出后写进 RKG_GROUP.KeepSlot 的内部控制值：区别于 -1（没有原槽）与 >= 0（抢占前的原槽），
// BindWaiting 认它把组先留在槽外一个时间片（group.c / submit.c 共用）。
#define RKG_JT_KEEP_FAIR_HOLD   (-2L)

static uint32_t
RkgJobTimeoutFairWaitMs (uint32_t TimeSliceMs, uint32_t JobTimeoutMs)
{
  uint64_t Ms;

  if (TimeSliceMs == 0u || JobTimeoutMs == 0u) {
    return 0u;
  }
  Ms = (uint64_t)TimeSliceMs * RKG_JT_FAIR_SLICE_MULT;
  if (Ms < RKG_JT_FAIR_MIN_MS) {
    Ms = RKG_JT_FAIR_MIN_MS;
  }
  if (Ms > RKG_JT_FAIR_MAX_MS) {
    Ms = RKG_JT_FAIR_MAX_MS;
  }
  if (Ms * 2u > (uint64_t)JobTimeoutMs) {
    Ms = (uint64_t)JobTimeoutMs / 2u;
  }
  return (uint32_t)Ms;
}

typedef struct _RKG_JT_FAIR_SLOT {
  uint32_t Present;        // 1 = 槽上是 ACTIVE / 能运行的 WDDM 组
  uint32_t Tier;           // 0 LOW / 1 MEDIUM / 2 HIGH（同 group.c 的 RkgGroupTier）
  uint32_t FwPrio;         // 固件优先级 0..15
  uint32_t InFlight;       // 1 = 组有未完成作业
  uint32_t ResourceWait;   // 1 = 有在飞队列的 CS 阻塞原因是 RESOURCE（等引擎资源）
  uint32_t HoldsEndpoint;  // 1 = 组持端点（status_ep_cur 非 0，或执行位与在飞队列相交）
  uint32_t SuspendReady;   // 1 = 挂起守卫全过（预留区可达、Susp.Origin==0、TilerOom==0、StatusUpdateSentAt==0）
  uint64_t WaitTicks;      // 在飞队列最近一次进展至今（100 ns）
  uint64_t RunTicks;       // 连续在槽时长（100 ns）
  uint64_t SliceTicks;     // 这个组的时间片含宽限期（100 ns）；0 = 关
} RKG_JT_FAIR_SLOT;

static int32_t
RkgJobTimeoutFairYieldSlot (const RKG_JT_FAIR_SLOT *Slots, uint32_t Count, uint64_t ThresholdTicks)
{
  int32_t  Best = -1;
  uint32_t BestTier = 0xFFFFFFFFu;
  uint32_t BestPrio = 0u;
  uint64_t BestRun = 0u;
  uint32_t i, j;

  if (Slots == NULL || Count == 0u || Count > RKG_JT_FAIR_SLOTS || ThresholdTicks == 0u) {
    return -1;
  }
  for (i = 0; i < Count; i++) {
    if (Slots[i].Present == 0u || Slots[i].InFlight == 0u || Slots[i].HoldsEndpoint == 0u ||
        Slots[i].SuspendReady == 0u || Slots[i].SliceTicks == 0u || Slots[i].RunTicks < Slots[i].SliceTicks) {
      continue;
    }
    for (j = 0; j < Count; j++) {
      if (j == i || Slots[j].Present == 0u || Slots[j].InFlight == 0u || Slots[j].ResourceWait == 0u ||
          Slots[j].SuspendReady == 0u || Slots[j].WaitTicks < ThresholdTicks) {
        continue;
      }
      if (Slots[j].Tier < Slots[i].Tier || Slots[j].FwPrio >= Slots[i].FwPrio) {
        continue;                                      // 低档等待组不能挤高档/中档；等待组必须 fw 优先级更低
      }
      if (Best < 0 || Slots[i].Tier < BestTier ||
          (Slots[i].Tier == BestTier &&
           (Slots[i].FwPrio > BestPrio ||
            (Slots[i].FwPrio == BestPrio &&
             (Slots[i].RunTicks > BestRun || (Slots[i].RunTicks == BestRun && i < (uint32_t)Best)))))) {
        Best = (int32_t)i;
        BestTier = Slots[i].Tier;
        BestPrio = Slots[i].FwPrio;
        BestRun = Slots[i].RunTicks;
      }
      break;
    }
  }
  return Best;
}

// 资源续期兜底（submit.c 的 RKG_JT_EXP_RENEW_RES）：等资源的组 G 已经到期，占端点的另一个在槽组仍有进展。
// 持有者档位不高于等待组（OwnerTier <= WaiterTier）且守卫全过（挂起门、槽上没有挂起请求、没有待处理 TILER_OOM、
// 没有在途 STATUS_UPDATE、持有者有未完成作业且确实持端点）才返回 1 = 对持有者触发一次让出；否则 0 = 保持原样。
typedef struct _RKG_JT_RESYIELD_IN {
  uint32_t OwnerTier;
  uint32_t WaiterTier;
  uint32_t GateOk;         // RkgGroupSuspendGateLocked == RKG_RG_SUSPEND
  uint32_t SlotIdle;       // Susp.Origin == 0（槽上没有挂起请求）
  uint32_t TilerOomFree;   // 1 = 没有待处理 TILER_OOM 事件
  uint32_t StatusIdle;     // 1 = StatusUpdateSentAt == 0
  uint32_t OwnerInFlight;  // 1 = 持有者有未完成作业
  uint32_t OwnerHolds;     // 1 = 持有者持端点
} RKG_JT_RESYIELD_IN;

static uint32_t
RkgJobTimeoutResYieldPlan (const RKG_JT_RESYIELD_IN *In)
{
  if (In == NULL || In->GateOk == 0u || In->SlotIdle == 0u || In->TilerOomFree == 0u || In->StatusIdle == 0u ||
      In->OwnerInFlight == 0u || In->OwnerHolds == 0u) {
    return 0u;
  }
  return (In->OwnerTier <= In->WaiterTier) ? 1u : 0u;
}
