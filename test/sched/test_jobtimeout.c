// test_jobtimeout.c：hosttest_sched 的用例之一，覆盖作业超时——杀组的上报与取消分类、硬件调度下作业超时的
//   改判（组超时与探测）、杀组之后的上报计划。
// 各节的总说明见 test/hosttest_sched.c 开头。本文件单独编译，同 test/hosttest_sched.c、其余 test/sched/test_*.c 与
//   driver 下的 5 份源文件链接成 hosttest_sched.exe（test/run-sched.ps1）；节的先后由 hosttest_sched.c 的 main
//   决定。跨文件共用的类型与各节入口在 hosttest_sched.h 声明；只在本文件用到的辅助保持 static。
// 文档：KMD-HWS-SUB-STAGE、KMD-RCV-DET
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 开发板实测的输入（原 test/hosttest_sched.c 文件头的对应段落）：
// - 硬件调度下作业超时的改判（TestJobTimeoutHwsProbe）：vkd3d 的 test_raytracing_huge_dispatch（HwSch 1）里组 5044 有 6 个
//   队列，未完成 38、空闲 07、阻塞 18；CS 3、CS 4 blocked reason 3、scoreboards 0；CS 5 blocked reason 1、scoreboards 00000033；
//   CSG status_ep_cur 00000004；CS 3 的截止时间 121615809470（100 ns）到期杀组。深递归光追的挂起确认最长 802 ms。CS 5 自己
//   超时、探测不确认、执行的 CS 做完之后的现场与挂起门不开是设想值。
#include "hosttest_sched.h"

// 作业超时杀组的上报判定（RkgHwqJobTimeoutPlan）与作废路径的分类（RkgHwqCancelClass）。
// 开发板实测（HwSch = 2，`d3d11probe -window 600 1 -winhang 60`）：组 4185（带硬件上下文）被作业超时杀掉之后
// 75 s 里系统没有判超时、没有调 ResetHwEngine、没有设备移除，约 3480 笔后续提交被当场写栅栏丢弃，其中一笔记下
// 进度栅栏 128、组可接受数为 0、队列存活标志为 1。
void
TestJobTimeoutKill (void)
{
  uint32_t R;

  Section("KMD-HWS-SUB-STAGE job timeout kill report and cancel class");

  // 上报判定（RkgHwqJobTimeoutPlan）
  Check(RkgHwqJobTimeoutPlan(1u, 1u, 0u) == RKG_HWQ_JOBTO_MARK_REPORT,
        "硬件调度开、组带硬件上下文、还没标记（开发板实测：组 4185）→ 标记并报 GPU_ENGINE_TIMEOUT");
  Check(RkgHwqJobTimeoutPlan(1u, 1u, 1u) == RKG_HWQ_JOBTO_KEEP,
        "已带标记（AlreadyPending 1）→ 不再报，等 ResetHwEngine 作废并清标记");
  Check(RkgHwqJobTimeoutPlan(1u, 0u, 0u) == RKG_HWQ_JOBTO_KEEP_NOCTX,
        "硬件调度开、组没有硬件上下文（旧式或只簿记的上下文）→ 按现有规则不报，写一行原因");
  Check(RkgHwqJobTimeoutPlan(0u, 1u, 0u) == RKG_HWQ_JOBTO_KEEP &&
        RkgHwqJobTimeoutPlan(0u, 0u, 0u) == RKG_HWQ_JOBTO_KEEP,
        "硬件调度关 → 不标记不报（软件调度的通道由 RkgKillReportPlan 另判，见 KMD-RCV-DET kill report plan）");

  // 作废路径的分类（RkgHwqCancelClass）
  Check(RkgHwqCancelClass(0u, 1u, 1u) == RKG_HWQ_CANCEL_WAIT_CTX,
        "开发板实测：progress fence 128、group can accept 0、queue alive 1，组带标记 → 等系统作废一类");
  Check(RkgHwqCancelClass(0u, 1u, 0u) == RKG_HWQ_CANCEL_PLAIN,
        "同一笔、组不带标记（改动前 b6-hwsch 第 3 步的现场）→ 现行一类（按组状态带错完成）");
  R = (RkgHwqCancelClass(1u, 1u, 1u) == RKG_HWQ_CANCEL_WAIT_CTX) +
      (RkgHwqCancelClass(0u, 0u, 0u) == RKG_HWQ_CANCEL_PLAIN);
  Check(R == 2u, "组还能收活时路由回 PENDING 到不了分类（带标记同样归等待作废）；队列也拆了的不带标记 → 现行一类");
}

// ---- 硬件调度下作业超时到期的改判：按组判与抢占探测（jobtimeout.h 的 RkgJobTimeoutExpiryPlan，suspack.h 的 RKG_SUSP_PROBE） ----
// 开发板实测（vkd3d 的 test_raytracing_huge_dispatch，内核日志的开发板时刻 12156～12162 s）：同一个包、同一块开发板，HwSch 1
// 跑 3 次全在 5.6 s 被作业超时杀组，HwSch 0 跑 3 次全在约 32 s 通过。杀组现场的组 5044 见下面的 Board5044。

// 组 5044 杀组时的现场：6 个队列（0～2 是没有作业的软件调度子队列，3～5 是三条硬件队列）
static RKG_JT_EXPIRY_IN
Board5044 (uint32_t Queue)
{
  RKG_JT_EXPIRY_IN In;

  memset(&In, 0, sizeof(In));
  In.HwSch = 1u;
  In.Queue = Queue;
  In.QueueCount = 6u;
  In.InFlight = 0x38u;       // in-flight queues 38
  In.IdleQueues = 0x07u;     // idle 07
  In.BlockedQueues = 0x18u;  // blocked 18：CS 3、CS 4 blocked reason 3、scoreboards 0
  In.ExecQueues = 0x20u;     // CS 5：blocked reason 1、scoreboards 00000033，CSG status_ep_cur 00000004
  In.Fresh = 1u;
  In.GateOk = 1u;
  return In;
}

// 探测确认之后一条队列的离槽记账与回槽：照 group.c 的 RkgCsSlotResetLocked（离槽）、RkgGroupJtProbePassedLocked（探测确认）
// 与 RkgCsSlotProgLocked（回槽）的次序算回槽之后的截止时间。KeepsRunning = 1 时离槽不停表（阻塞且整组空闲）。返回新截止时间。
static uint64_t
ProbeCycle (uint64_t Deadline, uint64_t SentAt, uint64_t AckAt, uint64_t Rebind, uint64_t Tmo, uint32_t KeepsRunning)
{
  uint64_t Remain = 0u, SuspSince = 0u, D = Deadline;

  if (KeepsRunning == 0u) {
    uint64_t AckWait = AckAt - SentAt;
    uint64_t Overdue = (AckAt > Deadline) ? AckAt - Deadline : 0u;

    Remain = RkgJobTimeoutCreditAckWait(RkgJobTimeoutSuspendRemain(AckAt, Deadline, Tmo),
                                        RkgJobTimeoutAckCredit(AckWait, Overdue, 0u, Tmo), Tmo);
    SuspSince = AckAt;
    D = 0u;
  }
  (void)RkgJobTimeoutProbePassed(SuspSince, AckAt, Tmo, &Remain, &D);
  if (SuspSince != 0u) {
    D = RkgJobTimeoutResumeDeadline(Rebind, Remain);
  }
  return D;
}

// 组 4850 与占着端点的组 4860 的现场（D12-ADV-RT:vkd3d-rt，内核日志 6993.525934～6993.526483）：
// 组 4850（CSG 6）state 1、ep_req 90010404、status_ep_cur 00000000、status_state 00000000，同组 in flight 38、idle 07、
// blocked 18、executing 00；CS 3、CS 4 blocked reason 3（SYNC_WAIT、status_wait c1000000、scoreboards 0）；CS 5 blocked
// reason 5（RESOURCE）、req_resource 00000001、scoreboards 00000000。端点被同时在槽的组 4860（CSG 3）占着：status_ep_cur
// 00000004，它的 CS 5 blocked reason 1、scoreboards 000000c3 在执行，它按"同组还有能运行的队列"每 5 s 续期（日志 6994.143748、
// 6994.143775）。组 4850 的 queue 5 自己 5000 ms 到期被判死（deadline 69935259288）、整组被杀、报 GPU_ENGINE_TIMEOUT。
static RKG_JT_EXPIRY_IN
Board4850 (uint32_t Queue)
{
  RKG_JT_EXPIRY_IN In;

  memset(&In, 0, sizeof(In));
  In.HwSch = 1u;
  In.Queue = Queue;
  In.QueueCount = 6u;
  In.InFlight = 0x38u;       // in flight 38
  In.IdleQueues = 0x07u;     // idle 07
  In.BlockedQueues = 0x18u;  // blocked 18：CS 3、CS 4（blocked reason 3、scoreboards 0）
  In.ExecQueues = 0x00u;     // executing 00：本组没有 CS 在执行
  In.Fresh = 1u;
  In.GateOk = 1u;
  In.DueReason = (Queue == 5u) ? RKG_JT_BLOCKED_RESOURCE : RKG_JT_BLOCKED_SYNC_WAIT;
  In.EpOtherGroup = 4860u;   // 组 4860（CSG 3）占着计算端点
  In.EpOtherCurrent = 0x04u; // 它的 CSG status_ep_cur 00000004（[7:0] 计算端点）
  In.EpOtherProgress = 1u;   // 它的 CS 5 在执行（blocked reason 1、scoreboards 000000c3）
  return In;
}

// 挂起在途期间的 CS 故障（suspack.h 的同名一节）：一笔挂起请求判定那一步的结论，照 group.c 的 RkgCsgSuspendStepLocked 的次序
// 用同一组判定算：
//   1. 挂起在途期间事件轮应答掉的 CS_FAULT 记进位图（RkgSuspFaultNote，RkgCsProcessIrqLocked 调）；
//   2. 判定（RkgErSuspendPlan）的 FaultCs = 位图并上判定时还没应答的事件位（RkgCsgScanCsFaultLocked）；
//   3. 判 OK 时收残留事件，这时写出的 CS_FAULT 同样记进位图，再按 RkgSuspResidualPlan 改判；
//   4. 按 RkgSuspStepActs 执行；解绑之后探测通过与否只看 RkgSuspProbePassed；杀组原因：升级为挂起超时，否则挂起带故障。
// EventCs = 挂起在途、判定之前被事件轮应答的 CS_FAULT；PendingCs = 判定时还没应答的；ResidualCs = 判 OK 之后收残留事件时
// 才写出的。SentAtUs = 0 表示请求只置了位、还没发出（这时事件轮的 CS_FAULT 不算挂起在途期间的）。
typedef struct _PROBE_FAULT_OUT {
  uint32_t       First;          // 第 2 步的判定（收残留事件之前）
  uint32_t       Plan;           // 最终判定
  uint32_t       Acts;           // RkgSuspStepActs
  uint32_t       Passed;         // 1 = 探测通过（group.c 调 RkgGroupJtProbePassedLocked）
  uint32_t       Kill;           // 1 = 终止这个 CSG
  RKG_KILL_CAUSE Cause;          // 杀组原因（Kill 为 1 时有意义）
} PROBE_FAULT_OUT;

static PROBE_FAULT_OUT
ProbeFaultStep (uint32_t Origin, uint64_t SentAtUs, uint64_t NowUs, uint32_t Acked, uint32_t EventCs, uint32_t PendingCs,
                uint32_t ResidualCs)
{
  RKG_ER_SUSPEND_INPUT In;
  PROBE_FAULT_OUT      O;
  uint32_t             Mask = 0u, Cs;

  for (Cs = 0u; Cs < 32u; Cs++) {                    // 1. 事件轮
    if ((EventCs & (1u << Cs)) != 0u) {
      Mask = RkgSuspFaultNote(Origin, SentAtUs, Mask, Cs);
    }
  }
  memset(&In, 0, sizeof(In));                        // 2. 判定
  In.Status = (Acked != 0u) ? 0 : (int32_t)0xC00000B5;
  In.Acked = (Acked != 0u) ? RKG_ER_CSG_STATE_MASK : 0u;
  In.State = (Acked != 0u) ? RKG_ER_GROUP_SUSPENDED : RKG_ER_GROUP_ACTIVE;
  In.FaultCs = Mask | PendingCs;
  In.WaitedUs = NowUs - SentAtUs;
  In.LimitUs = RkgSuspLimitUs(Origin, 900000u);      // render.h 的 RKG_PREEMPT_ANSWER_LIMIT_US
  O.First = RkgErSuspendPlan(&In);
  O.Plan = O.First;
  if (O.Plan == RKG_ER_SUSPEND_OK) {                 // 3. 收残留事件
    for (Cs = 0u; Cs < 32u; Cs++) {
      if ((ResidualCs & (1u << Cs)) != 0u) {
        Mask = RkgSuspFaultNote(Origin, SentAtUs, Mask, Cs);
      }
    }
    O.Plan = RkgSuspResidualPlan(O.Plan, Mask);
  }
  O.Acts = RkgSuspStepActs(O.Plan, In.State);        // 4. 执行
  O.Passed = ((O.Acts & RKG_SUSP_DO_UNBIND) != 0u) ? RkgSuspProbePassed(O.Plan, Origin) : 0u;
  O.Kill = ((O.Acts & RKG_SUSP_DO_KILL) != 0u) ? 1u : 0u;
  O.Cause = ((O.Acts & RKG_SUSP_DO_ESCALATE) != 0u) ? RKG_KILL_SUSPEND_TIMEOUT : RKG_KILL_SUSPEND_FAULT;
  return O;
}

// 硬件调度、WDDM 组、带硬件上下文、还活着时按原因 Cause 杀组之后的上报（HwSch 0 = 软件调度）
static uint32_t
ProbeKillReport (RKG_KILL_CAUSE Cause, uint32_t HwSch)
{
  RKG_KILL_IN K;

  memset(&K, 0, sizeof(K));
  K.Cause = Cause;
  K.HwSch = HwSch;
  K.Wddm = 1u;
  K.HasHwContext = 1u;
  K.Live = 1u;
  return RkgKillReportPlan(&K);
}

void
TestJobTimeoutHwsProbe (void)
{
  const uint64_t Tmo = 50000000ull;                  // JobTimeoutMs 缺省 5000（开发板没设）
  const uint64_t Deadline = 121615809470ull;         // CS 3 杀组行的 deadline（100 ns）
  RKG_JT_EXPIRY_IN In;
  SUSP_SIM         S;
  RKG_KILL_IN      K;
  PROBE_FAULT_OUT  F;
  uint32_t         Plan, Exec, i, Ok;
  uint64_t         NowUs, D, Next;

  Section("KMD-RCV-DET hwsch job timeout: group + probe");

  // 哪个 CS 在执行（抢占探测的前提），按开发板的三条 CS 与 CSG 端点
  Check(RkgJobTimeoutCsExecuting(1u, 0x33u, 0x4u) == 1u,
        "[board] CS 5：blocked reason 1（等 scoreboard）、scoreboards 00000033、status_ep_cur 00000004 → 在执行");
  Check(RkgJobTimeoutCsExecuting(3u, 0u, 0x4u) == 0u, "[board] CS 3、CS 4：blocked reason 3（SYNC_WAIT）、scoreboards 0 → 不在执行");
  Exec = 0u;
  Exec |= RkgJobTimeoutCsExecuting(3u, 0u, 0x4u) << 3;
  Exec |= RkgJobTimeoutCsExecuting(3u, 0u, 0x4u) << 4;
  Exec |= RkgJobTimeoutCsExecuting(1u, 0x33u, 0x4u) << 5;
  Check(Exec == 0x20u, "[board] 组 5044 的执行位 = %02x（want 20，只有 CS 5）", Exec);
  Check(RkgJobTimeoutCsExecuting(1u, 0x33u, 0u) == 0u,
        "设想值：CSG 没分到端点（status_ep_cur 0，例如挂起确认时）→ 不算在执行");
  Check(RkgJobTimeoutCsExecuting(0u, 0u, 0x4u) == 0u && RkgJobTimeoutCsExecuting(0u, 0x1u, 0x4u) == 1u,
        "设想值：UNBLOCKED 而 scoreboard 0（没有延后操作）不算；UNBLOCKED 且有 scoreboard 算");
  Check(RkgJobTimeoutCsExecuting(5u, 0x1u, 0x4u) == 0u && RkgJobTimeoutCsExecuting(2u, 0x1u, 0x4u) == 0u,
        "设想值：在等资源（5，RESOURCE）或进展（2）→ 不算在执行，到期照旧杀组");

  // 开发板的现场：CS 3 到期。改动前杀组；改动后按组判，同组 CS 5 能运行，续一份超时
  In = Board5044(3u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW,
        "[board] CS 3 在 SYNC_WAIT、同组 CS 5 能运行 → 续期（改动前这里杀组、报 GPU_ENGINE_TIMEOUT）");
  In.StatusPending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW,
        "[board] 杀组那一刻的诊断行写 refreshed 0（STATUS_UPDATE 在途）：续期不发请求，照样续期");
  In = Board5044(4u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW, "[board] CS 4 同样续期");
  D = Deadline + 10000u + Tmo;                       // 到期后约 1 ms 的那次检查续期：Now + 5 s
  Check(D > Deadline + Tmo, "续期之后的截止时间 %llu 在原截止时间加一份超时之后", (unsigned long long)D);
  In = Board5044(3u);
  In.HwSch = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "同一现场在软件调度下：照旧杀组（软件调度的行为不变）");

  // CS 5 自己的单个作业超过 5 s（设想值：派发没有拆成多个作业）：发抢占探测
  In = Board5044(5u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_PROBE, "CS 5 到期、它在执行 → 发 SUSPEND 作为抢占探测，不杀组");
  In.StatusPending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT,
        "这个槽的 STATUS_UPDATE 还没确认 → 先等一轮（SUSPEND 的状态转换会压住它的确认，100 ms 后判引擎无响应）");
  In = Board5044(5u);
  In.ProbePending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT, "探测在途 → 等它的结果，不杀组也不重发");
  In = Board5044(3u);
  In.ProbePending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT, "探测在途时同组别的队列到期 → 同样等");
  In = Board5044(5u);
  In.Fresh = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT,
        "阻塞与执行位还没在这次上槽之后刷新（接口页可能是槽上一个组的）→ 等刷新");
  In = Board5044(5u);
  In.GateOk = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "设想值：预留区不可达、挂起门不开 → 发不了探测，照旧杀组");

  // 挂起探测成功：不杀组，截止时间往后推
  SimInit(&S);
  NowUs = (Deadline + 10000u) / 10u;                 // 到期后约 1 ms 的一轮（µs）
  SimRequest(&S, RKG_SUSP_PROBE, 1u, NowUs);
  Check(S.Writes == 1u && S.Origin == RKG_SUSP_PROBE && S.Waits == 0,
        "探测：写一次 SUSPEND，发起方 10，不加中途抢占的等待计数");
  (void)SimRound(&S, NowUs + 1000u, 1u, 0u, 0u, 0u, &Plan);
  Check(Plan == RKG_ER_SUSPEND_WAIT && S.Kills == 0u, "1 ms 后还没确认 → 等（不杀组）");
  (void)SimRound(&S, NowUs + 802000u, 1u, 1u, 0u, 0u, &Plan);
  Check(Plan == RKG_ER_SUSPEND_OK && S.Reports == 1u && S.Kills == 0u && S.Present == 0u,
        "[board] 802 ms（深递归光追的最长挂起确认）确认 → 离槽、按发起方收尾、没有终止");
  D = RkgJobTimeoutCreditAckWait(RkgJobTimeoutSuspendRemain(Deadline + 8030000u, Deadline, Tmo),
                                 RkgJobTimeoutAckCredit(8020000u, 8030000u, 0u, Tmo), Tmo);
  Check(D == 0u, "只按离槽规则：截止时间已过，保存的剩余是 0，回槽立即再到期（所以探测确认要重给一份超时）");
  Next = ProbeCycle(Deadline, Deadline + 10000u, Deadline + 8030000u, Deadline + 8040000u, Tmo, 0u);
  Check(Next == Deadline + 8040000u + Tmo && Next > Deadline,
        "探测确认：回槽（确认后 1 ms）之后截止时间 = 回槽 + 5 s = %llu，比原截止时间后推 %llu ms",
        (unsigned long long)Next, (unsigned long long)((Next - Deadline) / 10000u));
  Check(RkgJobTimeoutKeepsRunning(1u, 3u, 6u, 0x27u, 0x18u) == 1u,
        "设想值：CS 5 恰在挂起时做完（确认时空闲 27、阻塞 18）→ CS 3 离槽不停表");
  Next = ProbeCycle(Deadline, Deadline + 10000u, Deadline + 8030000u, Deadline + 8040000u, Tmo, 1u);
  Check(Next == Deadline + 8030000u + Tmo && RkgJobTimeoutOffSlotDue(0u, Next, Deadline + 8030000u) == 0u,
        "这样的队列从确认起给一份超时，离槽检查不立即判到期；真卡住时下一次到期再判");
  // 约 30 s 的派发：每 5 s 到期一次、每次探测都确认，6 轮都不杀组
  Ok = 1u;
  D = Deadline;
  for (i = 0u; i < 6u; i++) {
    In = Board5044(5u);
    if (RkgJobTimeoutExpiryPlan(&In) != RKG_JT_EXP_PROBE) {
      Ok = 0u;
    }
    SimInit(&S);
    SimRequest(&S, RKG_SUSP_PROBE, 1u, D / 10u);
    (void)SimRound(&S, D / 10u + 802000u, 1u, 1u, 0u, 0u, &Plan);
    if (Plan != RKG_ER_SUSPEND_OK || S.Kills != 0u) {
      Ok = 0u;
    }
    Next = ProbeCycle(D, D, D + 8020000u, D + 8030000u, Tmo, 0u);
    if (Next <= D) {
      Ok = 0u;
    }
    D = Next;
  }
  Check(Ok != 0u && D - Deadline >= 6u * Tmo, "约 30 s 的单个作业：6 次到期都发探测、都确认、截止时间逐次后推，不杀组");

  // 挂起探测超时：杀组
  Check(RkgSuspLimitUs(RKG_SUSP_PROBE, 900000u) == RKG_SUSP_PROBE_LIMIT_US && RKG_SUSP_PROBE_LIMIT_US == 1700000u,
        "探测的确认上限 1700000 µs（系统抢占窗口，同 RKG_PREEMPT_PROGRESS_LIMIT_US），不是固件上限 4100000 µs");
  SimInit(&S);
  SimRequest(&S, RKG_SUSP_PROBE, 1u, NowUs);
  (void)SimRound(&S, NowUs + RKG_SUSP_PROBE_LIMIT_US - 1u, 1u, 0u, 0u, 0u, &Plan);
  Check(Plan == RKG_ER_SUSPEND_WAIT && S.Kills == 0u, "差 1 µs 到上限、没确认 → 还在等");
  (void)SimRound(&S, NowUs + RKG_SUSP_PROBE_LIMIT_US, 1u, 0u, 0u, 1u, &Plan);
  Check(Plan == RKG_ER_SUSPEND_ESCALATE && S.Escalates == 1u && S.Kills == 1u,
        "设想值（死循环的着色器挂起不确认）：到 1.7 s → 升级终止、杀组");
  memset(&K, 0, sizeof(K));
  K.Cause = RKG_KILL_SUSPEND_TIMEOUT;
  K.HwSch = 1u;
  K.Wddm = 1u;
  K.HasHwContext = 1u;
  K.Live = 1u;
  Check(RkgKillReportPlan(&K) == RKG_KILL_REPORT_INVALIDATE,
        "探测不确认的杀组原因是 suspend timeout：硬件调度、带硬件上下文 → 报 GPU_ENGINE_TIMEOUT，应用收到设备移除");
  Check(Tmo / 10u + RKG_SUSP_PROBE_LIMIT_US < 10000000u,
        "真挂死从最后一次进展到杀组 = 5 s + 1.7 s，小于 d3d12probe -hang 等栅栏的缺省 10 s");
  SimInit(&S);
  SimRequest(&S, RKG_SUSP_ROTATE, 1u, NowUs);
  SimRequest(&S, RKG_SUSP_PROBE, 1u, NowUs + 100u);
  Check(S.Writes == 1u && S.Origin == (RKG_SUSP_ROTATE | RKG_SUSP_PROBE) &&
            RkgSuspLimitUs(S.Origin, 900000u) == RKG_SUSP_PROBE_LIMIT_US,
        "设想值：探测并进在途的轮转挂起 → 不重发，上限按探测取 1.7 s（组已过作业超时，改动前到期即杀）");
  Check((RKG_SUSP_PROBE & (RKG_SUSP_SWAP | RKG_SUSP_ROTATE | RKG_SUSP_VM | RKG_SUSP_PREEMPT | RKG_SUSP_OS | RKG_SUSP_UNLINK |
                           RKG_SUSP_TEST)) == 0u && (RKG_SUSP_ROOM & RKG_SUSP_PROBE) == 0u,
        "探测的发起方 0x10 与其余七种不重叠，不算腾地方");

  // 探测挂起在途期间的 CS_FAULT（suspack.h 的"挂起在途期间的 CS 故障"）。开发板实测（DSP-MPO-FLIP:tdr-close，HwSch 1，
  // d3d12probe -hang，scene-klog 690～706 行）：37063.202334 发探测 SUSPEND（组 4107 的 CS 5 在执行）；37063.282713～
  // 37063.282767 固件对 CS 0～5 报 CS_FAULT exception 0x69（CSF_RES_EVICTION_TIMEOUT），事件轮写行并应答；随后 CSG 停到
  // SUSPEND（ack 80651 µs），改动前判 "probe passed … not hung"，出错作业的进度栅栏照推，应用拿到的移除原因是 S_OK。
  // 第二次（组 4109，990～1006 行）同样，CS_FAULT 比挂起确认早 4.5 ms（ack 66980 µs）。
  NowUs = 37063202334ull;                            // 探测 SUSPEND 发出（µs）
  {
    RKG_ER_SUSPEND_INPUT Old;

    memset(&Old, 0, sizeof(Old));
    Old.Acked = RKG_ER_CSG_STATE_MASK;
    Old.State = RKG_ER_GROUP_SUSPENDED;
    Old.WaitedUs = 80651u;
    Old.LimitUs = RkgSuspLimitUs(RKG_SUSP_PROBE, 900000u);
    Check(RkgErSuspendPlan(&Old) == RKG_ER_SUSPEND_OK && RkgSuspProbePassed(RKG_ER_SUSPEND_OK, RKG_SUSP_PROBE) == 1u,
          "[board] 改动前的输入：6 个 CS_FAULT 已被事件轮应答，判定时事件位全清（FaultCs 0）→ OK、探测通过（组 4107 的"
          "\"probe passed\"）");
  }
  F = ProbeFaultStep(RKG_SUSP_PROBE, NowUs, NowUs + 80651u, 1u, 0x3Fu, 0u, 0u);
  Check(F.First == RKG_ER_SUSPEND_FATAL && F.Passed == 0u && F.Kill == 1u && F.Cause == RKG_KILL_SUSPEND_FAULT &&
            F.Acts == (RKG_SUSP_DO_UNBIND | RKG_SUSP_DO_REPORT | RKG_SUSP_DO_KILL),
        "[board] 组 4107：探测确认之前 CS 0～5 的 CS_FAULT 0x69 已被事件轮应答，位图 3f 并进判定 → FATAL（规则 1），"
        "探测不算通过；挂起已确认，先解绑、按发起方收尾，再按 suspended with a pending CS fault 杀组（不是挂起超时）："
        "plan %u passed %u kill %u cause %s acts %x", F.Plan, F.Passed, F.Kill, RkgKillCauseName(F.Cause), F.Acts);
  Check(ProbeKillReport(F.Cause, 1u) == RKG_KILL_REPORT_INVALIDATE,
        "[board] 同一现场在硬件调度下（HwSch 1，组带硬件上下文）：杀组后报 %s（want GPU_ENGINE_TIMEOUT：系统随后"
        "ResetHwEngine、作废硬件上下文，应用收到设备移除）", RkgKillReportName(ProbeKillReport(F.Cause, 1u)));
  Check(ProbeKillReport(F.Cause, 0u) == RKG_KILL_REPORT_DMA_FAULT,
        "对照：同样输入在软件调度下（HwSch 0）报 %s（want DMA_PAGE_FAULTED）", RkgKillReportName(ProbeKillReport(F.Cause, 0u)));
  F = ProbeFaultStep(RKG_SUSP_PROBE, NowUs, NowUs + 66980u, 1u, 0x3Fu, 0u, 0u);
  Check(F.Plan == RKG_ER_SUSPEND_FATAL && F.Passed == 0u && F.Kill == 1u && F.Cause == RKG_KILL_SUSPEND_FAULT,
        "[board] 组 4109（第二次挂起，ack 66980 µs、CS_FAULT 早 4.5 ms）：同样不算通过、按挂起带故障杀组");
  F = ProbeFaultStep(RKG_SUSP_PROBE, NowUs, NowUs + 80651u, 1u, 0u, 0u, 0x3Fu);
  Check(F.First == RKG_ER_SUSPEND_OK && F.Plan == RKG_ER_SUSPEND_FATAL && F.Passed == 0u && F.Kill == 1u &&
            F.Cause == RKG_KILL_SUSPEND_FAULT && ProbeKillReport(F.Cause, 1u) == RKG_KILL_REPORT_INVALIDATE,
        "设想值：判定时没有故障（判 OK），收残留事件才写出 CS 0～5 的 CS_FAULT → 改判 FATAL，探测不算通过，按挂起带故障"
        "杀组、硬件调度下报 GPU_ENGINE_TIMEOUT：first %u plan %u passed %u kill %u", F.First, F.Plan, F.Passed, F.Kill);
  F = ProbeFaultStep(RKG_SUSP_PROBE, NowUs, NowUs + 802000u, 1u, 0u, 0u, 0u);
  Check(F.Plan == RKG_ER_SUSPEND_OK && F.Passed == 1u && F.Kill == 0u && F.Acts == (RKG_SUSP_DO_UNBIND | RKG_SUSP_DO_REPORT),
        "回归（eb8cb2300 要保的合法长计算）：挂起期间没有任何 CS 故障、802 ms 确认 → 照旧判通过、不杀组");
  F = ProbeFaultStep(RKG_SUSP_PROBE, NowUs, NowUs + 30000u, 0u, 0x20u, 0u, 0u);
  Check(F.Plan == RKG_ER_SUSPEND_FATAL && F.Acts == RKG_SUSP_DO_KILL && F.Cause == RKG_KILL_SUSPEND_FAULT,
        "设想值：CS 5 的 CS_FAULT 已被应答、挂起还没确认（组仍 ACTIVE）→ 不再等确认，直接终止这个 CSG，原因同样是挂起带故障");
  F = ProbeFaultStep(RKG_SUSP_PROBE, NowUs, NowUs + 80651u, 1u, 0x20u, 0x01u, 0u);
  Check(F.Plan == RKG_ER_SUSPEND_FATAL && F.Passed == 0u && F.Cause == RKG_KILL_SUSPEND_FAULT,
        "设想值：CS 5 的已被应答、CS 0 的判定时还挂着 → 两部分并起来按规则 1 收（原有的未应答一支不变）");
  F = ProbeFaultStep(RKG_SUSP_ROTATE, NowUs, NowUs + 41226u, 1u, 0x08u, 0u, 0u);
  Check(F.Plan == RKG_ER_SUSPEND_FATAL && F.Passed == 0u && F.Kill == 1u && F.Cause == RKG_KILL_SUSPEND_FAULT,
        "设想值：普通的时间片轮转挂起（发起方 02）期间 CS 3 出 CS_FAULT，同样并进判定按规则 1 收：所有发起方都并");
  F = ProbeFaultStep(RKG_SUSP_PROBE, 0u, NowUs, 1u, 0x3Fu, 0u, 0u);
  Check(F.Plan == RKG_ER_SUSPEND_OK && RkgSuspFaultNote(RKG_SUSP_PROBE, 0u, 0u, 5u) == 0u &&
            RkgSuspFaultNote(0u, NowUs, 0u, 5u) == 0u,
        "设想值：请求只置了位、还没发出（发出时刻 0），或槽上没有请求 → 这时的 CS_FAULT 不算挂起在途期间的，不记");
  Check(RkgSuspFaultNote(RKG_SUSP_PROBE, NowUs, 0x01u, 5u) == 0x21u &&
            RkgSuspFaultNote(RKG_SUSP_PROBE, NowUs, 0x01u, 32u) == 0x01u &&
            RkgSuspResidualPlan(RKG_ER_SUSPEND_WAIT, 0x21u) == RKG_ER_SUSPEND_WAIT &&
            RkgSuspResidualPlan(RKG_ER_SUSPEND_ESCALATE, 0x21u) == RKG_ER_SUSPEND_ESCALATE &&
            RkgSuspProbePassed(RKG_ER_SUSPEND_OK, RKG_SUSP_ROTATE) == 0u &&
            RkgSuspProbePassed(RKG_ER_SUSPEND_OK, RKG_SUSP_ROTATE | RKG_SUSP_PROBE) == 1u &&
            RkgSuspProbePassed(RKG_ER_SUSPEND_FATAL, RKG_SUSP_PROBE) == 0u,
        "边界：在途时按 CS 号置位、越界的 CS 号不记；只有 OK 才会被残留事件改判；探测通过要带探测位且最终判 OK"
        "（探测并进轮转的请求同样算）");

  // 组 4850 在等组 4860 占着的计算端点（合法排队等资源，不是挂死）：续一份超时，不杀组
  In = Board4850(5u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW_RES,
        "[board] CS 5 在等计算端点（blocked reason 5、req_resource 00000001）、本组 executing 00、组 4860 占着端点"
        "（status_ep_cur 00000004）并有进展 → 续一份超时（改动前这里杀组、报 GPU_ENGINE_TIMEOUT）");
  In.StatusPending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW_RES,
        "[board] 杀组那一刻组 4850 那一行诊断写 refreshed 0（STATUS_UPDATE 在途）：资源续期不向固件发请求，照样续期");
  In = Board4850(3u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW,
        "[board] CS 3、CS 4 是 SYNC_WAIT（blocked reason 3、status_wait c1000000），照旧走同组有能运行队列那一支续期"
        "（日志 6993.525934、6993.525943）");
  Ok = 1u;
  for (i = 0u; i < RKG_JT_RES_RENEW_MAX; i++) {
    In = Board4850(5u);
    In.ResRenews = i;
    if (RkgJobTimeoutExpiryPlan(&In) != RKG_JT_EXP_RENEW_RES) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u && RKG_JT_RES_RENEW_MAX == 6u && RKG_JT_RES_RENEW_MAX * Tmo == 300000000ull,
        "连续 6 次到期都续期（%u × 5 s = 30 s）：正在等的组不会在每一次 5 s 到期时被杀", RKG_JT_RES_RENEW_MAX);
  In = Board4850(5u);
  In.ResRenews = RKG_JT_RES_RENEW_MAX;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "连续第 7 次到期（6 次资源续期已用掉）→ 上限用完，走现有的升级路径杀组（只防两个组互相等对方的死循环）");
  In = Board4850(5u);
  Check(RkgJobTimeoutResWait(&In) == 1u,
        "[board] 等资源续期的前提在组 4850 queue 5 的现场成立：续期与\"上限用满\"那一行日志用同一个判定");
  In = Board4850(3u);
  Check(RkgJobTimeoutResWait(&In) == 0u, "[board] CS 3、CS 4 是 SYNC_WAIT 而不是等资源 → 前提不成立");
  // 占着端点的组还在不在动（jobtimeout.h 的 RkgJobTimeoutOwnerProgress）：输入取组 4860 的快照（执行位 20、在飞队列 38），
  // 三条判据各一条，再加真挂死与边界
  NowUs = 70000000000ull;                            // 任取的一轮（100 ns）
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs - Tmo / 2u, 0u, NowUs, Tmo) == 1u,
        "判据一：它的在飞队列在最近一份超时之内有过进展（作业完成、环前进）→ 还在动");
  Check(RkgJobTimeoutOwnerProgress(0x20u, 0x38u, 0u, 0u, NowUs, Tmo) == 1u,
        "[board] 判据二：固件的执行位与它的在飞队列相交（组 4860 的 CS 5 在执行）→ 还在动，没有作业完成也算");
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, 0u, NowUs - 1000u, NowUs, Tmo) == 1u,
        "判据三：它在最近一份超时之内续过一份作业超时（它的队列还有能运行的工作）→ 还在动");
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs - 2u * Tmo, NowUs - 2u * Tmo, NowUs, Tmo) == 0u,
        "设想的真挂死：进展与续期都在两份超时之前、执行位里没有它的在飞队列 → 不算活着，等资源的一组照旧杀组");
  Check(RkgJobTimeoutOwnerProgress(0x02u, 0x38u, 0u, 0u, NowUs, Tmo) == 0u,
        "边界：执行位落在没有未完成作业的队列上（02 不在 38 里）→ 不算它的 CS 在执行");
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs - Tmo, NowUs - Tmo, NowUs, Tmo) == 1u &&
        RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs - Tmo - 1u, NowUs - Tmo - 1u, NowUs, Tmo) == 0u,
        "边界：刚好一份超时之内算有进展，多 1 个 100 ns 就不算");
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs + 1u, NowUs + 1u, NowUs, Tmo) == 0u &&
        RkgJobTimeoutOwnerProgress(0u, 0x38u, 0u, 0u, NowUs, Tmo) == 0u,
        "边界：时刻比现在新（记账不一致）与为 0 都按\"没有\"算，相减不下溢");
  // 占着端点的组没有进展、或没有别的组占着端点：照旧杀组
  In = Board4850(5u);
  In.EpOtherProgress = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：组 4860 占着端点但这一轮没有进展（CS 没在执行、最近一份超时之内没续期也没有作业完成）→ 照旧杀组");
  In = Board4850(5u);
  In.EpOtherCurrent = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：没有别的组分到端点（status_ep_cur 0，端点空着）→ 等资源说不通，照旧杀组");
  In = Board4850(5u);
  In.EpOtherGroup = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "设想值：在槽的其它组都没有端点（单进程跑这一条）→ 照旧杀组");
  In = Board4850(5u);
  In.Fresh = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT,
        "位图还没在这次上槽之后刷新 → 等刷新，不续期也不杀组（与其余几支同一口径）");
  In = Board4850(5u);
  In.ExecQueues = 0x20u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_PROBE,
        "设想值：本组自己也有 CS 在执行 → 走抢占探测那一支，不按资源续期（两支互斥）");
  In = Board4850(5u);
  In.DueReason = RKG_JT_BLOCKED_SYNC_WAIT;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：到期的队列自己在等同步对象（blocked reason 3）而不是等资源 → 资源那一支不适用，照旧杀组");
  In = Board4850(5u);
  In.HwSch = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "[board] 同一现场在软件调度下：照旧到期即杀组（软件调度路径不变）");

  // 真挂死的老用例照旧杀组
  memset(&In, 0, sizeof(In));
  In.HwSch = 1u;
  In.QueueCount = 1u;
  In.InFlight = 0x1u;
  In.BlockedQueues = 0x1u;
  In.Fresh = 1u;
  In.GateOk = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "[board] 单队列 SYNC_WAIT（blocked reason 3、scoreboards 0）、整组阻塞（kmtsmoke 的挂死）→ 杀组");
  In.BlockedQueues = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：能运行（不空闲也不阻塞）、没有 CS 在执行、阻塞原因是 UNBLOCKED、别的在槽组都没有端点 → 杀组。"
        "口径已改：改动前\"一直等资源\"也走这一条；现在 blocked reason 5 加上另一个在槽组占着端点并有进展时改为续期"
        "（上面组 4850 的用例），所以这里先把阻塞原因写成 UNBLOCKED");
  In.DueReason = RKG_JT_BLOCKED_RESOURCE;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：同一现场改成一直等资源（blocked reason 5），但单队列、单进程、没有别的组占着端点 → 仍然杀组");
  In = Board5044(3u);
  In.InFlight = 0x18u;
  In.IdleQueues = 0x27u;
  In.ExecQueues = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：CS 5 做完而 CS 3、CS 4 仍在 SYNC_WAIT（整组阻塞或空闲，没有能解开它的队列）→ 杀组");
  In = Board5044(3u);
  In.BlockedQueues = 0x38u;
  In.ExecQueues = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "设想值：三条都在 SYNC_WAIT → 杀组");
  memset(&In, 0, sizeof(In));
  In.HwSch = 1u;
  In.Fresh = 1u;
  In.GateOk = 1u;
  In.InFlight = 0x1u;
  In.ExecQueues = 0x1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "边界：QueueCount 0 → 杀组（不改判）");
  In.QueueCount = 2u;
  In.Queue = 2u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "边界：队列下标越界 → 杀组");
  In.QueueCount = 32u;
  In.Queue = 31u;
  In.InFlight = 0x80000001u;
  In.ExecQueues = 0x80000000u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_PROBE, "边界：32 个队列、最后一条在执行 → 探测");
  // 软件调度：任意现场都照旧杀组
  Ok = 1u;
  for (i = 0u; i < 64u; i++) {
    In = Board5044(3u + (i % 3u));
    In.HwSch = 0u;
    In.Fresh = (i >> 2) & 1u;
    In.ProbePending = (i >> 3) & 1u;
    In.StatusPending = (i >> 4) & 1u;
    In.GateOk = (i >> 5) & 1u;
    if (RkgJobTimeoutExpiryPlan(&In) != RKG_JT_EXP_KILL) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "软件调度：64 种现场都杀组（与改动前相同）");
}

// 杀组之后的上报判定（killplan.h 的 RkgKillReportPlan）、事件轮认原因（RkgKillCauseOfFlags）与两个名字函数。
// 开发板实测（HwSch = 1、HwFlipQueue = 1、EngineReset = 0，d3d12probe -hang）：
//   W sched: CSG 5 progress timeout (group 4116)
//   I sched: group 4116 killed (destroyed 0 timedout 1 fatal_queues 00000000)
// 组带硬件上下文、没有待作废标记，应用拿到的设备移除原因是 S_OK（hr=0x00000000）。
// 开发板实测（软件调度，kmtsmoke -LongMs 12000）：作业超时杀组 4107，fence 92111 以 0xc00000b5 带错完成，设备没有丢失
// （系统事件 4101、141 为 0），应用没有收到设备移除。
// 开发板实测（软件调度，kmtsmoke -FatalPreempt）：CS_FATAL 异常 0x4a，group 4099 killed (destroyed 0 timedout 0
// fatal_queues 00000001)。其余组合是设想值，逐个原因、逐种调度方式核对。
void
TestKillReportPlan (void)
{
  // 每个原因是不是"组的工作因错误被丢弃、应用必须知道"的一类。不写数组长度：新增原因而这里没有补一项时，下面的
  // 长度核对编译失败。
  static const unsigned char JobError[] = {
    1u,   // RKG_KILL_JOB_TIMEOUT
    1u,   // RKG_KILL_SUSPEND_TIMEOUT
    1u,   // RKG_KILL_PROGRESS_TIMER
    1u,   // RKG_KILL_CS_FATAL
    1u,   // RKG_KILL_SUSPEND_FAULT
    1u,   // RKG_KILL_HEAP_GROW
    1u,   // RKG_KILL_QUEUE_STOP
    1u,   // RKG_KILL_BIND_FAIL
    0u,   // RKG_KILL_PAGE_FAULT：页错误路径自己报
    0u,   // RKG_KILL_DESTROY
    0u,   // RKG_KILL_VM_CLOSE
  };
  typedef char KillTableMatchesEnum[(sizeof(JobError) == (size_t)RKG_KILL_CAUSE_COUNT) ? 1 : -1];
  RKG_KILL_IN In;
  unsigned    c, k, Bad = 0u, Named = 0u;

  Section("KMD-RCV-DET kill report plan");

  // 开发板实测的三处杀组
  memset(&In, 0, sizeof(In));
  In.Cause = RkgKillCauseOfFlags(0u, 1u);            // destroyed 0 timedout 1
  In.HwSch = 1u;
  In.Wddm = 1u;
  In.HasHwContext = 1u;
  In.Live = 1u;
  Check(In.Cause == RKG_KILL_PROGRESS_TIMER && RkgKillReportPlan(&In) == RKG_KILL_REPORT_INVALIDATE,
        "[board] HwSch 1, group 4116 killed on CSG 5 with timedout 1 (firmware progress timer), hw context present, not "
        "marked: cause %s, plan %s (want GPU_ENGINE_TIMEOUT: mark and report after the lock)", RkgKillCauseName(In.Cause),
        RkgKillReportName(RkgKillReportPlan(&In)));
  In.PendInvalidate = 1u;
  Check(RkgKillReportPlan(&In) == RKG_KILL_REPORT_NONE, "same group already marked: plan %s (want none, reported once)",
        RkgKillReportName(RkgKillReportPlan(&In)));
  memset(&In, 0, sizeof(In));
  In.Cause = RKG_KILL_JOB_TIMEOUT;
  In.Wddm = 1u;
  In.Live = 1u;
  Check(RkgKillReportPlan(&In) == RKG_KILL_REPORT_DMA_FAULT,
        "[board] software scheduling, job timeout kills group 4107 (fence 92111 failed with 0xc00000b5, the device "
        "was not removed): plan %s (want DMA_PAGE_FAULTED with va 0 and the vendor code)", RkgKillReportName(RkgKillReportPlan(&In)));
  In.Cause = RkgKillCauseOfFlags(0u, 0u);            // destroyed 0 timedout 0 fatal_queues 00000001
  Check(In.Cause == RKG_KILL_CS_FATAL && RkgKillReportPlan(&In) == RKG_KILL_REPORT_DMA_FAULT,
        "[board] software scheduling, CS_FATAL 0x4a kills group 4099 (fatal_queues 00000001): cause %s, plan %s (want "
        "DMA_PAGE_FAULTED)", RkgKillCauseName(In.Cause), RkgKillReportName(RkgKillReportPlan(&In)));
  In.EngineFaulted = 1u;
  Check(RkgKillReportPlan(&In) == RKG_KILL_REPORT_NONE,
        "CS_FATAL 0x41 judges the engine dead before the kill (Faulted 1): plan %s (want none, the TDR removes the device)",
        RkgKillReportName(RkgKillReportPlan(&In)));
  Check(RkgKillCauseOfFlags(1u, 1u) == RKG_KILL_DESTROY && RkgKillCauseOfFlags(1u, 0u) == RKG_KILL_DESTROY,
        "event round: a destroyed group is a context destroy whatever else is set (no report)");

  // 逐个原因 × 调度方式与现场
  for (c = 0u; c < (unsigned)RKG_KILL_CAUSE_COUNT; c++) {
    uint32_t WantHw = JobError[c] ? RKG_KILL_REPORT_INVALIDATE : RKG_KILL_REPORT_NONE;
    uint32_t WantNoCtx = JobError[c] ? RKG_KILL_REPORT_NOCTX : RKG_KILL_REPORT_NONE;
    uint32_t WantSw = JobError[c] ? RKG_KILL_REPORT_DMA_FAULT : RKG_KILL_REPORT_NONE;
    uint32_t Got[8];

    memset(&In, 0, sizeof(In));
    In.Cause = (RKG_KILL_CAUSE)c;
    In.Wddm = 1u;
    In.Live = 1u;
    In.HwSch = 1u;
    In.HasHwContext = 1u;
    Got[0] = RkgKillReportPlan(&In);                 // 硬件调度、带硬件上下文
    In.HasHwContext = 0u;
    Got[1] = RkgKillReportPlan(&In);                 // 硬件调度、没有硬件上下文
    In.HwSch = 0u;
    Got[2] = RkgKillReportPlan(&In);                 // 软件调度、WDDM 组
    In.Wddm = 0u;
    Got[3] = RkgKillReportPlan(&In);                 // 软件调度、非 WDDM 组
    In.Wddm = 1u;
    In.WaitForTdr = 1u;
    Got[4] = RkgKillReportPlan(&In);                 // 软件调度、挂起超时扣着上报等 TDR
    In.WaitForTdr = 0u;
    In.Live = 0u;
    Got[5] = RkgKillReportPlan(&In);                 // 组进来时已终止过
    In.Live = 1u;
    In.EngineFaulted = 1u;
    Got[6] = RkgKillReportPlan(&In);                 // 引擎已判死
    In.EngineFaulted = 0u;
    In.HwSch = 1u;
    In.HasHwContext = 1u;
    In.PendInvalidate = 1u;
    Got[7] = RkgKillReportPlan(&In);                 // 硬件调度、已带标记
    k = (Got[0] == WantHw) + (Got[1] == WantNoCtx) + (Got[2] == WantSw) + (Got[3] == RKG_KILL_REPORT_NONE) +
        (Got[4] == RKG_KILL_REPORT_NONE) + (Got[5] == RKG_KILL_REPORT_NONE) + (Got[6] == RKG_KILL_REPORT_NONE) +
        (Got[7] == RKG_KILL_REPORT_NONE);
    if (k != 8u) {
      Bad++;
      printf("  cause %u (%s): plans %u %u %u %u %u %u %u %u, want %u %u %u 0 0 0 0 0\n", c,
             RkgKillCauseName((RKG_KILL_CAUSE)c), Got[0], Got[1], Got[2], Got[3], Got[4], Got[5], Got[6], Got[7], WantHw,
             WantNoCtx, WantSw);
    }
    if (strcmp(RkgKillCauseName((RKG_KILL_CAUSE)c), "unknown cause") != 0) {
      Named++;
    }
  }
  Check(Bad == 0u, "%u cause(s) x 8 situations: every job-error cause is reported in both scheduling modes (hw context -> "
        "GPU_ENGINE_TIMEOUT, no hw context -> one reason line, software scheduling -> DMA_PAGE_FAULTED); destroy, VM close and "
        "page fault are not reported here; engine faulted, TDR held, already terminated or already marked -> none (%u bad)",
        (unsigned)RKG_KILL_CAUSE_COUNT, Bad);
  Check(Named == (unsigned)RKG_KILL_CAUSE_COUNT && strcmp(RkgKillCauseName(RKG_KILL_CAUSE_COUNT), "unknown cause") == 0 &&
        strcmp(RkgKillReportName(RKG_KILL_REPORT_DMA_FAULT), "DMA_PAGE_FAULTED") == 0 &&
        strcmp(RkgKillReportName(9u), "unknown") == 0,
        "every cause has a name (%u of %u), the out-of-range value reads 'unknown cause', report names read back",
        Named, (unsigned)RKG_KILL_CAUSE_COUNT);
  (void)sizeof(KillTableMatchesEnum);
}
