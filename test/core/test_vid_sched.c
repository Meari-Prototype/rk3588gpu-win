// test_vid_sched.c：hosttest_core 的用例之一，覆盖视频引擎调度——超时与复位、抢占应答、两核调度，
//   以及视频运行时电源的组件表、节点切换、F 状态与空闲下电。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// VID-ENG-RST（超时、复位与整卡复位：判超时只看启动时刻、复位动作清单、复位期间不收作业）与 VID-MMU-PF（页错误的
//   解码、归属计划、栅栏号的单调性、影子范围）。纯函数在 video_calc.h（本文件直接包含），实体在 vdec.c、ddi.c。
//   真实输入：开发板实测的两组 IOMMU 读数（空闲 STATUS 0x00000018、AUTO_GATING 0x80000003、产品号 0x53813F05）、
//   故障现场（INT_STATUS 1/2/3、STATUS 0x0000001A 与写访问的 0x0000003A、地址 0x004BF000）、预留区
//   [0x200000, 0x10200000)；第一次真实解码作业的读数（页错误 STATUS 0x0000004B、地址 0x10200000；之后每个作业的
//   0x380 = 0x00000023）；厂商驱动读同一批寄存器（0x380 的 bit2～bit9、软复位就绪 bit9 = 0x200 是它轮询的那一位）。
//   判据见 docs/video/engine/engine-reset/testing.md 与 docs/video/iommu/page-faults/testing.md 的用例表。
// =====================================================================================================================

void
TestVidEngineReset (void)
{
  RKG_VID_RESET_PLAN Plan;
  RKG_VID_RST_RUN    Run;
  uint32_t           I;
  uint32_t           Seen = 0u;
  uint32_t           Queue = 0xFFFFFFFFu;
  uint32_t           Pump = 0xFFFFFFFFu;
  uint64_t           T0 = 18446744073ull;          /* 一个 GpuNowUs() 量级的启动时刻（约 5 小时的机器时间）*/

  Section("VID-ENG-RST");

  // 1. 每作业软件预算 1.2 秒（严格小于 TDR 的 2 秒，VID-D12V-QUE）；判定只看启动时刻，不看 0x380 的待处理位
  Check(RKG_VID_JOB_TIMEOUT_US == 1200000ull && RKG_VID_JOB_TIMEOUT_US < RKG_VID_JOB_TDR_US,
        "the per-job budget is 1.2 s inside the 2 s TDR window (two orders of magnitude above a 8K frame at 600 MHz)");
  Check(RKG_VID_JOB_TIMEOUT_100NS == 12000000ull && RKG_VID_JOB_TIMEOUT_100NS == 10000ull * 1200ull &&
        (RKG_VID_JOB_TIMEOUT_100NS / 10000ull) == 1200ull &&
        RKG_VID_JOB_TIMEOUT_100NS != (RKG_VID_JOB_TIMEOUT_US / 10ull),
        "1.2 s in KeSetTimer's relative unit (100 ns) is 12000000 - the same conversion as the 12 s watchdog "
        "(-10000 * ms); 120000, which is what dividing the microsecond count by 10 gives, would expire after 12 ms");
  Check(RkgVidJobTimedOut(T0, T0 + 1000000ull) == 0u && RkgVidJobTimedOut(T0, T0 + 1199999ull) == 0u,
        "1 s and 1199999 us since the start bit: not timed out");
  Check(RkgVidJobTimedOut(T0, T0 + 1200000ull) == 1u && RkgVidJobTimedOut(T0, T0 + 1200001ull) == 1u,
        "exactly 1200000 us and one microsecond past it: timed out");
  Check(RkgVidJobTimedOut(0ull, T0) == 0u,
        "a job that was never started (T0 = 0) never times out: a queued job is not running, resetting for it is wrong");
  Check(RkgVidJobTimedOut(T0, T0) == 0u && RkgVidJobTimedOut(T0, T0 - 1ull) == 0u,
        "no elapsed time, and a clock reading that moved backwards between the two reads: not timed out");
  Check(RkgVidJobTimedOut(T0, T0 + 100000000ull) == 1u,
        "100 s: still timed out (no upper bound, the DPC only asks once per job)");
  // 定时器早到（时钟粒度取整）时按剩余时间重新布置：四档——没启动、早到、正好到、时钟读数倒退
  Check(RkgVidJobTimeoutLeftUs(0ull, T0) == 0ull,
        "a job that was never started is not re-armed");
  Check(RkgVidJobTimeoutLeftUs(T0, T0 + 1184375ull) == 15625ull && RkgVidJobTimeoutLeftUs(T0, T0 + 1ull) == 1199999ull,
        "the timer fired 15.625 ms early (one clock tick): it is re-armed for the 15625 us that are left");
  Check(RkgVidJobTimeoutLeftUs(T0, T0 + 1199999ull) == RKG_VID_JOB_REARM_MIN_US &&
        RkgVidJobTimeoutLeftUs(T0, T0 + 1199500ull) == RKG_VID_JOB_REARM_MIN_US,
        "1 us or 500 us left: re-armed for the 1 ms floor (a shorter due time is rounded by the clock tick as well)");
  Check(RkgVidJobTimeoutLeftUs(T0, T0 + 1200000ull) == 0ull && RkgVidJobTimeoutLeftUs(T0, T0 + 1500000ull) == 0ull,
        "the budget or more: nothing is left, the DPC reports the timeout instead of re-arming");
  Check(RkgVidJobTimeoutLeftUs(T0, T0) == RKG_VID_JOB_TIMEOUT_US && RkgVidJobTimeoutLeftUs(T0, T0 - 1ull) == RKG_VID_JOB_TIMEOUT_US,
        "no elapsed time or a clock reading that moved backwards: the whole budget is re-armed");


  // 2. 复位计划：软复位从不跳过；允许时软复位之后一律硬复位（软复位不动 IOMMU，开发板实测一次页错误之后七次软复位
  //    都没有让单元恢复）；软复位没完成又不允许硬复位时作为最后的处理
  Plan = RkgVidResetPlan(1u, 1u);
  Check(Plan.Soft == 1u && Plan.Hard == 1u && Plan.Fail == 0u,
        "soft reset succeeded: the hard reset still follows (it is the only step that resets the two IOMMU groups)");
  Plan = RkgVidResetPlan(0u, 1u);
  Check(Plan.Soft == 1u && Plan.Hard == 1u && Plan.Fail == 1u,
        "soft reset failed and a hard reset is allowed: hard reset next (it reopens the two paging groups)");
  Plan = RkgVidResetPlan(0u, 0u);
  Check(Plan.Soft == 1u && Plan.Hard == 0u && Plan.Fail == 1u,
        "soft reset failed and no hard reset is allowed: the video unit is marked broken");
  Plan = RkgVidResetPlan(1u, 0u);
  Check(Plan.Hard == 0u && Plan.Fail == 0u, "no hard reset allowed: a completed soft reset is the whole reset");

  // 3. 复位动作清单：次序固定、每一步恰好一次、页错误只在页错误那一档上报
  Check(RkgVidRstActions(RKG_VID_RST_WHY_TIMEOUT, &Run) == RKG_VID_RST_ACT_TOTAL && Run.Steps == 6u,
        "six actions per reset, in a fixed order");
  Check(Run.Act[RKG_VID_RST_ACT_QUEUE] == RKG_VID_RST_ACT_QUEUE && Run.Act[1] == RKG_VID_RST_ACT_UNIT &&
        Run.Act[2] == RKG_VID_RST_ACT_MASK && Run.Act[3] == RKG_VID_RST_ACT_SHAD &&
        Run.Act[4] == RKG_VID_RST_ACT_UNBLOCK && Run.Act[5] == RKG_VID_RST_ACT_PUMP,
        "queue first, then the unit reset (vdec0: soft then hard), the interrupt mask, the held shadow table, unblock, pump");
  for (I = 0u; I < Run.Steps; I++) {
    Check(Run.Act[I] < RKG_VID_RST_ACT_TOTAL && (Seen & (1u << Run.Act[I])) == 0u,
          "each action appears once and stays inside the table");
    Seen |= (1u << Run.Act[I]);
    if (Run.Act[I] == RKG_VID_RST_ACT_QUEUE) {
      Queue = I;
    }
    if (Run.Act[I] == RKG_VID_RST_ACT_PUMP) {
      Pump = I;
    }
  }
  Check(Queue == 0u && Pump == 5u && Seen == 0x3Fu,
        "the queue is stopped before anything touches the unit, and the queue is pumped again only at the very end");
  Check(Run.Pf == 0u, "a timeout reset reports no page fault");
  Check(RkgVidRstActions(RKG_VID_RST_WHY_SYSTEM, &Run) == 6u && Run.Pf == 0u &&
        RkgVidRstActions(RKG_VID_RST_WHY_ADAPTER, &Run) == 6u && Run.Pf == 0u &&
        RkgVidRstActions(RKG_VID_RST_WHY_SLOW, &Run) == 6u && Run.Pf == 0u,
        "a system reset, an adapter reset and a slow reset run the same six actions and report no page fault");
  Check(RkgVidRstActions(RKG_VID_RST_WHY_FAULT, &Run) == 6u && Run.Pf == 1u,
        "only the page-fault reset reports the fault (after the completions, which the queue step already did)");
  Check(RkgVidRstActions(RKG_VID_RST_WHY_ERROR, &Run) == 6u && Run.Pf == 0u && Run.Act[1] == RKG_VID_RST_ACT_UNIT,
        "a decoder-error reset (error bits or hardware timeout, the job already reported) runs the same six actions, "
        "unit reset included, and reports no page fault");
  memset(&Run, 0, sizeof(Run));
  Check(RkgVidRstActions(RKG_VID_RST_WHY_COUNT, &Run) == 6u && Run.Pf == 0u,
        "an unknown reason still runs the six actions and reports no page fault");
  Check(RkgVidRstActions(0u, NULL) == RKG_VID_RST_ACT_TOTAL, "no out parameter: the same plan");

  // 4. 原因名：七个原因各一个名字，越界不读过表尾
  Check(strcmp(RkgVidRstWhyName(RKG_VID_RST_WHY_TIMEOUT), "timeout") == 0 &&
        strcmp(RkgVidRstWhyName(RKG_VID_RST_WHY_FAULT), "page fault") == 0 &&
        strcmp(RkgVidRstWhyName(RKG_VID_RST_WHY_SYSTEM), "system request") == 0 &&
        strcmp(RkgVidRstWhyName(RKG_VID_RST_WHY_ADAPTER), "adapter reset") == 0 &&
        strcmp(RkgVidRstWhyName(RKG_VID_RST_WHY_SLOW), "slow reset") == 0 &&
        strcmp(RkgVidRstWhyName(RKG_VID_RST_WHY_ERROR), "decoder error") == 0 &&
        strcmp(RkgVidRstWhyName(RKG_VID_RST_WHY_PURGE), "process destroy") == 0 &&
        RKG_VID_RST_WHY_COUNT == 7u && strcmp(RkgVidRstWhyName(RKG_VID_RST_WHY_COUNT), "?") == 0,
        "each reset reason has a name; an unknown number does not read past the table");
  // 进程销毁清掉了正在执行的队首时排的那一次复位：同样六步含单元复位，没有页错误要报；引擎 2 的名字一致
  Check(RkgVidRstActions(RKG_VID_RST_WHY_PURGE, &Run) == 6u && Run.Pf == 0u && Run.Act[1] == RKG_VID_RST_ACT_UNIT &&
        strcmp(RkgVidVencRstWhyName(RKG_VID_RST_WHY_PURGE), "process destroy") == 0,
        "the process destroy reset (the running head was purged) runs the same six actions with no page fault");

  // 5. 复位期间到达的提交（RkgVidSubmitPlan）：整卡复位期间登记延迟完成；本引擎复位待处理时照常入队、复位成功之后
  //    才启动；两者都不是时照常执行
  Check(RKG_VID_SUB_RUN == 0u && RKG_VID_SUB_HOLD == 1u && RKG_VID_SUB_DEFER == 2u,
        "the three submission plans have the values 0, 1 and 2");
  Check(RkgVidSubmitPlan(0u, 0u) == RKG_VID_SUB_RUN, "nothing resetting: the submission runs");
  Check(RkgVidSubmitPlan(1u, 0u) == RKG_VID_SUB_HOLD,
        "the video engine is being reset: the job is queued and starts after the reset");
  Check(RkgVidSubmitPlan(0u, 1u) == RKG_VID_SUB_DEFER, "an adapter reset is active: defer");
  Check(RkgVidSubmitPlan(1u, 1u) == RKG_VID_SUB_DEFER, "both: the adapter reset wins, defer");
  Check(RkgVidSubmitPlan(0xFFFFFFFFu, 0u) == RKG_VID_SUB_HOLD, "any non-zero reset flag counts as set");
  // 延迟完成入队之后的复查用同一个判据：整卡复位期间本引擎的"复位待处理"可能为 0（引擎 2 的复位工作项见整卡复位
  //   直接退出），只看它会在 RestartFromTimeout 之前放开队列、报完成
  Check(RkgVidSubmitPlan(0u, 1u) != RKG_VID_SUB_RUN,
        "the re-check after queueing a deferred completion keeps the queue blocked while an adapter reset is active, "
        "even when the engine's own reset flag reads 0");
  // 复位第 1 步留不留排着的作业（RkgVidRstKeepQueued）：驱动自己因一个作业排的四种复位留下，其余整队清
  Check(RkgVidRstKeepQueued(RKG_VID_RST_WHY_TIMEOUT) == 1u && RkgVidRstKeepQueued(RKG_VID_RST_WHY_FAULT) == 1u &&
        RkgVidRstKeepQueued(RKG_VID_RST_WHY_ERROR) == 1u && RkgVidRstKeepQueued(RKG_VID_RST_WHY_PURGE) == 1u,
        "a timeout, page-fault, error-bit or process-destroy reset keeps the queued jobs");
  Check(RkgVidRstKeepQueued(RKG_VID_RST_WHY_SYSTEM) == 0u && RkgVidRstKeepQueued(RKG_VID_RST_WHY_ADAPTER) == 0u &&
        RkgVidRstKeepQueued(RKG_VID_RST_WHY_SLOW) == 0u,
        "a system engine reset, an adapter reset and a slow reset purge the whole queue");
  Check(RkgVidRstKeepQueued(RKG_VID_RST_WHY_COUNT) == 0u && RkgVidRstKeepQueued(0xFFFFFFFFu) == 0u,
        "an out-of-range reason purges the whole queue");
  // 第 1 步对一个作业的判定（RkgVidRstPurgeJob：KeepQueued, IsHead, HeadBusy, Faulted）
  {
    static const struct {
      uint32_t In[4];
      uint32_t Want;
    } P[8] = {
      { { 0u, 0u, 0u, 0u }, 1u }, { { 0u, 1u, 0u, 0u }, 1u }, { { 1u, 1u, 1u, 0u }, 1u }, { { 1u, 1u, 0u, 1u }, 1u },
      { { 1u, 1u, 0u, 0u }, 0u }, { { 1u, 0u, 1u, 0u }, 0u }, { { 1u, 0u, 0u, 1u }, 0u }, { { 1u, 0u, 0u, 0u }, 0u },
    };
    uint32_t K;

    for (K = 0u; K < 8u; K++) {
      Check(RkgVidRstPurgeJob(P[K].In[0], P[K].In[1], P[K].In[2], P[K].In[3]) == P[K].Want,
            "reset step 1: a whole-queue purge drops every job; otherwise only a running or faulted head is dropped");
    }
  }
  // 单元复位失败之后要不要把队列里剩下的作业按失败补报（RkgVidRstFailPurgeRest(UnitOk)：只看 UnitOk，第 1 步留下
  //   作业的原因（ERROR）与整队清的原因（SYSTEM）结果相同）：UnitOk 为 0 → 1，1 或其他非 0 → 0
  Check(RkgVidRstFailPurgeRest(0u) == 1u && RkgVidRstKeepQueued(RKG_VID_RST_WHY_ERROR) == 1u,
        "the unit reset failed and step 1 kept jobs: purge them as failed");
  Check(RkgVidRstFailPurgeRest(0u) == 1u && RkgVidRstKeepQueued(RKG_VID_RST_WHY_SYSTEM) == 0u,
        "the unit reset failed after a whole-queue purge: the jobs queued during the reset are purged as failed too");
  Check(RkgVidRstFailPurgeRest(1u) == 0u, "the unit reset succeeded: the kept jobs start at step 6, whatever the reason");
  Check(RkgVidRstFailPurgeRest(2u) == 0u, "any non-zero UnitOk counts as success");
  // 复位工作项返回之前要不要再排一次（RkgVidRstRequeue：Again, Stopping, WorkNull 的八种组合，只有 1,0,0 回 1）
  {
    uint32_t V;

    for (V = 0u; V < 8u; V++) {
      uint32_t Again = V & 1u;
      uint32_t Stopping = (V >> 1) & 1u;
      uint32_t WorkNull = (V >> 2) & 1u;

      Check(RkgVidRstRequeue(Again, Stopping, WorkNull) == ((V == 1u) ? 1u : 0u),
            "the reset work item is queued again only for a request during its run, not while stopping, with a work item");
    }
    Check(RkgVidRstRequeue(0xFFFFFFFFu, 0u, 0u) == 1u && RkgVidRstRequeue(1u, 2u, 0u) == 0u &&
          RkgVidRstRequeue(1u, 0u, 2u) == 0u,
          "any non-zero input counts as set");
  }
  // 工作项已排队时到达的请求要不要记下"又来了一次"（RkgVidRstNoteAgain：Queued, Resetting）
  Check(RkgVidRstNoteAgain(1u, 0u) == 1u,
        "a request after reset step 5 while the work item has not returned: noted, the work item is queued again");
  Check(RkgVidRstNoteAgain(1u, 1u) == 0u && RkgVidRstNoteAgain(1u, 0xFFFFFFFFu) == 0u,
        "a request while the reset is still pending (before step 5): merged into the running reset, no requeue");
  Check(RkgVidRstNoteAgain(0u, 0u) == 0u && RkgVidRstNoteAgain(0u, 1u) == 0u,
        "no work item queued: the request queues the work item itself, nothing to note");

  // 5a. 失败作业在 DPC 里先同步软复位、再报完成（RkgVidFailSoftRst）。开发板实测的码流溢出一帧：0x02C = 0x00000010，
  //     编码核的判定给失败、失败位 0x00000010；同一读数在编码核上做同步软复位，紧随其后的提交不再按复位期间延迟完成
  {
    RKG_VID_JOB_JUDGE OJd;
    uint32_t          V;

    Check(RkgVidJobJudge(&RkgVidJobVenc, 0x00000010u, 0u, &OJd) == RKG_VID_JOB_FAIL && OJd.FailBits == 0x00000010u,
          "board stream overflow 0x02c = 0x00000010: the encoder judgment is fail with fail bits 0x00000010");
    Check(RkgVidFailSoftRst(1u, OJd.Verdict, 0u, 0u, 0u) == 1u,
          "board stream overflow on an encoder core with nothing resetting: soft reset in the dpc before the completion");
    // 收尾动作（RkgVidFailEnd）：软复位成功时推队列并丢掉残留的状态待处理位，不置"等复位"、不排复位工作项，因此
    //   "复位待处理"保持 0，紧随其后的提交按 RkgVidSubmitPlan 照常入队执行；不成功或没有调时与异步复位路径相同
    {
      uint32_t End = RkgVidFailEnd(1u, 1u);

      Check(End == (RKG_VID_FAIL_END_PUMP | RKG_VID_FAIL_END_DROP),
            "after a successful synchronous soft reset: pump the queue and drop the leftover status bits, no block and "
            "no reset work item");
      Check(RkgVidSubmitPlan(((End & RKG_VID_FAIL_END_RESET) != 0u) ? 1u : 0u, 0u) == RKG_VID_SUB_RUN,
            "after a successful synchronous soft reset the reset flag stays 0: the next IDR is queued and runs");
      End = RkgVidFailEnd(1u, 0u);
      Check(End == (RKG_VID_FAIL_END_BLOCK | RKG_VID_FAIL_END_RESET) &&
            RkgVidSubmitPlan(((End & RKG_VID_FAIL_END_RESET) != 0u) ? 1u : 0u, 0u) == RKG_VID_SUB_HOLD,
            "a failed synchronous soft reset: block, queue the reset work item, keep the leftover bits for the empty "
            "queue to drop; a submission meanwhile is queued and starts after the reset");
      Check(RkgVidFailEnd(0u, 0u) == (RKG_VID_FAIL_END_BLOCK | RKG_VID_FAIL_END_RESET) &&
            RkgVidFailEnd(0u, 1u) == (RKG_VID_FAIL_END_BLOCK | RKG_VID_FAIL_END_RESET),
            "no synchronous soft reset tried: the asynchronous reset path, whatever SoftOk reads");
    }
    // 0x11：完成位与溢出位同时置起，失败位仍是 0x10，判定仍是失败
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0x00000011u, 0u, &OJd) == RKG_VID_JOB_FAIL && OJd.FailBits == 0x00000010u &&
          RkgVidFailSoftRst(1u, OJd.Verdict, 0u, 0u, 0u) == 1u,
          "0x02c = 0x00000011 (done and overflow): fail bits 0x10, still a synchronous soft reset");
    // 看门狗（bit8）是硬件超时：同样同步软复位
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0x00000100u, 0u, &OJd) == RKG_VID_JOB_TIMEOUT &&
          RkgVidFailSoftRst(1u, OJd.Verdict, 0u, 0u, 0u) == 1u,
          "0x02c = 0x00000100 (watchdog): hardware timeout, synchronous soft reset");
    // 没有这一入口的引擎（解码核、IEP2 等）：同一失败读数一律走复位工作项
    Check(RkgVidFailSoftRst(0u, RKG_VID_JOB_FAIL, 0u, 0u, 0u) == 0u &&
          RkgVidFailSoftRst(0u, RKG_VID_JOB_TIMEOUT, 0u, 0u, 0u) == 0u,
          "an engine without the entry (decoders, iep2): a failed job keeps the reset work item");
    // 不是失败与硬件超时的判定：不做
    Check(RkgVidFailSoftRst(1u, RKG_VID_JOB_NONE, 0u, 0u, 0u) == 0u &&
          RkgVidFailSoftRst(1u, RKG_VID_JOB_DONE, 0u, 0u, 0u) == 0u &&
          RkgVidFailSoftRst(1u, RKG_VID_JOB_FAULT, 0u, 0u, 0u) == 0u && RkgVidFailSoftRst(1u, 5u, 0u, 0u, 0u) == 0u,
          "none, done, page fault and an out-of-range verdict: no synchronous soft reset (a page fault needs the paging "
          "reopened by the work item)");
    // 复位待处理、整卡复位、等复位任一为真：退回复位工作项
    for (V = 1u; V < 8u; V++) {
      Check(RkgVidFailSoftRst(1u, RKG_VID_JOB_FAIL, V & 1u, (V >> 1) & 1u, (V >> 2) & 1u) == 0u,
            "a reset already pending, an adapter reset or the waiting-for-reset flag: the failed job keeps the reset "
            "work item");
    }
  }

  // 5b. 场景：失败作业后的下一个作业在复位后执行并完成。开发板实测三组失败读数：0x380 = 0x00000023（硬件超时）、
  //     0x00000117 与 0x00000010（错误位）；复位之后的正常帧取开发板实测的完成读数 0x00000107
  {
    static const struct {
      uint32_t St;
      uint32_t Verdict;
      uint32_t FailBits;
    } Board[3] = {
      { 0x00000023u, RKG_VID_JOB_TIMEOUT, 0x00000020u },
      { 0x00000117u, RKG_VID_JOB_FAIL, 0x00000010u },
      { 0x00000010u, RKG_VID_JOB_FAIL, 0x00000010u },
    };
    RKG_VID_JOB_JUDGE SJd;
    RKG_VID_RST_RUN   SRun;
    uint32_t          K;

    for (K = 0u; K < 3u; K++) {
      // 1 失败作业的判定与开发板日志一致
      Check(RkgVidJobJudge(&RkgVidJobVdec0, Board[K].St, 0u, &SJd) == Board[K].Verdict &&
            SJd.FailBits == Board[K].FailBits,
            "board 0x380 reading of a failed job: the verdict and fail bits match the board log");
      // 2 vdec0 没有同步软复位入口：置等复位、报完成、排复位工作项
      Check(RkgVidFailSoftRst(0u, SJd.Verdict, 0u, 0u, 0u) == 0u &&
            RkgVidFailEnd(0u, 0u) == (RKG_VID_FAIL_END_BLOCK | RKG_VID_FAIL_END_RESET),
            "vdec0 has no synchronous soft reset: the failed job blocks the queue and queues the reset work item");
      // 3 下一个提交到达时复位待处理：留队等复位，不登记不执行的延迟完成
      Check(RkgVidSubmitPlan(1u, 0u) == RKG_VID_SUB_HOLD,
            "the next submission while the engine reset is pending is queued, not a deferred completion");
      // 4 复位原因是错误位：排着的下一个作业是队首、没有启动、不带已判故障，第 1 步留下它
      Check(RkgVidRstKeepQueued(RKG_VID_RST_WHY_ERROR) == 1u && RkgVidRstPurgeJob(1u, 1u, 0u, 0u) == 0u,
            "a decoder-error reset keeps the next job: it is the head, not started and not faulted");
      // 5 复位仍是六步，第 5、6 步是放开与推队列；单元复位成功时不补报留下的作业
      memset(&SRun, 0, sizeof(SRun));
      Check(RkgVidRstActions(RKG_VID_RST_WHY_ERROR, &SRun) == 6u && SRun.Act[4] == RKG_VID_RST_ACT_UNBLOCK &&
            SRun.Act[5] == RKG_VID_RST_ACT_PUMP && RkgVidRstFailPurgeRest(1u) == 0u,
            "the reset runs six steps ending with unblock and pump; a successful unit reset keeps the job");
      // 6 放开之后推队列：作业启动，复位之后的正常帧判为完成
      Check(RkgVidSubmitPlan(0u, 0u) == RKG_VID_SUB_RUN &&
            RkgVidJobStartCheck(1u, 0u, 0u, 1u, 0x12345000ull) == RKG_VID_JOB_GO_OK,
            "after the reset the pump starts the kept job");
      Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000107u, 0u, &SJd) == RKG_VID_JOB_DONE && SJd.FailBits == 0u,
            "board completion reading 0x380 = 0x00000107 of the job after the reset: done");
      // 6a 第 6 步在工作项里启动的作业又以同一读数失败、工作项尚未退出：DPC 的请求记下"又来了一次"，例程返回之前
      //    再排一次；下电已开始时不再排
      Check(RkgVidJobJudge(&RkgVidJobVdec0, Board[K].St, 0u, &SJd) == Board[K].Verdict &&
            RkgVidRstNoteAgain(1u, 0u) == 1u && RkgVidRstRequeue(1u, 0u, 0u) == 1u && RkgVidRstRequeue(1u, 1u, 0u) == 0u,
            "the job started at step 6 fails again before the work item returns: the work item is queued once more");
      // 6b 对照：同一失败若落在第 5 步之前（复位待处理仍为 1），并进当次执行、不重排
      Check(RkgVidRstNoteAgain(1u, 1u) == 0u,
            "the same failure before reset step 5 is merged into the running reset: no second reset");
      // 7 对照：单元复位失败时留下的作业按失败补报；系统单引擎复位整队清；整卡复位期间到达的提交仍登记延迟完成
      Check(RkgVidRstFailPurgeRest(0u) == 1u, "the same scene with a failed unit reset: the kept job is failed");
      Check(RkgVidRstKeepQueued(RKG_VID_RST_WHY_SYSTEM) == 0u && RkgVidRstPurgeJob(0u, 1u, 0u, 0u) == 1u,
            "the same scene with a system engine reset: the whole queue is purged as before");
      // 系统单引擎复位失败：第 1 步整队清之后、复位期间按 HOLD 入队的作业同样按失败补报
      Check(RkgVidSubmitPlan(1u, 0u) == RKG_VID_SUB_HOLD && RkgVidRstFailPurgeRest(0u) == 1u,
            "a failed system engine reset: the job queued during the reset is failed too");
      Check(RkgVidSubmitPlan(1u, 1u) == RKG_VID_SUB_DEFER,
            "the same scene during an adapter reset: the submission is still a deferred completion");
    }
  }


  // 6. 厂商驱动读同一批寄存器的位：软复位就绪是 bit9（它轮询的那一位），复位之后的第一帧仍然按 bit2～bit8 判
  Check(RKG_VID_JOB_ST_SOFTRDY == 0x00000200u &&
        RkgVidJobJudge(&RkgVidJobVdec0, 0x00000200u, 0u, NULL) == RKG_VID_JOB_FAIL,
        "the vendor 6.1 driver polls 0x380 bit9 for soft-reset ready (0x200): that bit alone is never a completion "
        "(no ready bit), so a reset cannot be mistaken for one");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x000003FFu, RKG_VID_MMU_INT_PAGE, NULL) == RKG_VID_JOB_FAULT,
        "every status bit set together with a group page fault: the fault wins (the unit is reset before the next job)");

  // 7. 开发板实测的作业结束读数：一次页错误之后每个作业都以 0x380 = 0x23（bit0 中断、bit1 原状态、bit5 硬件超时）
  //    结束，两组 INT_STATUS 为 0；第一次页错误时 0x380 = 0、组 0 的 INT_STATUS = 1
  {
    RKG_VID_JOB_JUDGE Jd;

    Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000023u, 0u, &Jd) == RKG_VID_JOB_TIMEOUT && Jd.FailBits == RKG_VID_JOB_ST_TIMEOUT,
          "board reading 0x380 = 0x23 with no IOMMU interrupt: a hardware timeout, the job is reported and the engine "
          "reset with the decoder-error reason");
    Check(RkgVidJobJudge(&RkgVidJobVdec0, 0u, RKG_VID_MMU_INT_PAGE, &Jd) == RKG_VID_JOB_FAULT && Jd.DoneAlso == 0u,
          "board reading 0x380 = 0, group 0 INT_STATUS = 1 (the first page fault): a page fault, the job stays at the "
          "head until the reset");
  }
  Check(RKG_VID_MMU_INT_RAWSTAT == 0x14u && RKG_VID_MMU_INT_RAWSTAT < RKG_VID_MMU_INT_CLEAR,
        "INT_RAWSTAT (the interrupt status before the mask, read for the diagnostic lines) sits at group offset 0x14, "
        "between PAGE_FAULT_ADDR and INT_CLEAR as in the mainline driver");

  // 8. 按引擎：每个引擎都有单元级复位（引擎 0 是软复位与硬复位表，引擎 1 是 RkgVidAv1Reset，引擎 2 是
  //    RkgVidVencReset，都在引擎描述里：vdec0 的在 vdec.c，其余在各单元文件），动作清单由 RkgVidRstActionsEng 给出、三个引擎相同。整卡复位与
  //    慢复位按引擎循环、各走同一个复位体，不另设分派
  //    整卡复位与慢复位对一个引擎的计划只看它自己：计时器建立过且单元在运行才走复位体。只开编码（VideoEnable = 0、
  //    VideoEnc = 1）时引擎 0 不在运行、引擎 2 在运行：引擎 0 只清队列，引擎 2 照样复位
  // 下电链关闭分页之前要不要先复位单元：清掉了已经启动的队首，或本引擎还有扣留（进程销毁清掉了队首、排的复位因下电
  //   没有执行）时复位；两者都没有时直接关闭分页。三个单元的下电链同一个判据
  Check(RkgVidDownStopPlan(0u, 0u) == RKG_VID_DOWN_IDLE && RkgVidDownStopPlan(1u, 0u) == RKG_VID_DOWN_RESET &&
        RkgVidDownStopPlan(0u, 1u) == RKG_VID_DOWN_RESET && RkgVidDownStopPlan(1u, 1u) == RKG_VID_DOWN_RESET,
        "power off: the unit is reset before its paging is closed when the running job was purged or a hold remains");
  Check(RKG_VID_DOWN_FAIL != RKG_VID_DOWN_IDLE && RKG_VID_DOWN_FAIL != RKG_VID_DOWN_RESET &&
        RkgVidDownStopPlan(2u, 0u) == RKG_VID_DOWN_RESET,
        "the failure result is distinct from both plans; any non-zero input counts as set");
  Check(RkgVidAdapterPlan(1u, 1u) == RKG_VID_ADAPTER_RECOVER && RkgVidAdapterPlan(1u, 0u) == RKG_VID_ADAPTER_PURGE &&
        RkgVidAdapterPlan(0u, 1u) == RKG_VID_ADAPTER_PURGE && RkgVidAdapterPlan(0u, 0u) == RKG_VID_ADAPTER_PURGE,
        "adapter and slow reset: an engine is reset only when its own timer set exists and its unit runs");
  {
    /* 三个引擎的（建立过, 在运行）：vdec0 没上电、AV1 没上电、编码核 0 在运行 */
    static const uint32_t EncOnly[3][2] = { { 0u, 0u }, { 0u, 0u }, { 1u, 1u } };
    uint32_t PlanE[3];
    uint32_t K;

    for (K = 0u; K < 3u; K++) {
      PlanE[K] = RkgVidAdapterPlan(EncOnly[K][0], EncOnly[K][1]);
    }
    Check(PlanE[RKG_VID_ENGINE_VDEC0] == RKG_VID_ADAPTER_PURGE && PlanE[RKG_VID_ENGINE_AV1] == RKG_VID_ADAPTER_PURGE &&
          PlanE[RKG_VID_ENGINE_VENC0] == RKG_VID_ADAPTER_RECOVER,
          "encoder only: the adapter reset purges engines 0 and 1 and resets engine 2 with its own reset body");
  }
  Check(RkgVidRestartPlan(0u, 0u, 0u, 0u) == RKG_VID_RESTART_PURGE &&
        RkgVidRestartPlan(0u, 1u, 1u, 1u) == RKG_VID_RESTART_PURGE,
        "restart: an engine whose unit is not running only purges its queue (failed or not)");
  Check(RkgVidRestartPlan(1u, 1u, 0u, 0u) == RKG_VID_RESTART_FAIL &&
        RkgVidRestartPlan(1u, 1u, 1u, 0u) == RKG_VID_RESTART_FAIL &&
        RkgVidRestartPlan(1u, 1u, 0u, 1u) == RKG_VID_RESTART_FAIL,
        "restart after a failed adapter reset: every running unit is marked broken and its queue is stopped");
  Check(RkgVidRestartPlan(1u, 0u, 1u, 1u) == RKG_VID_RESTART_KEEP,
        "restart: a unit whose reset failed in the window and is marked broken keeps the waiting-for-reset flag");
  Check(RkgVidRestartPlan(1u, 0u, 0u, 1u) == RKG_VID_RESTART_KEEP,
        "restart: a reset body that failed without marking the unit broken (access check refused, no empty page "
        "directory) keeps the waiting-for-reset flag: no job starts on a unit that was not reset");
  Check(RkgVidRestartPlan(1u, 0u, 1u, 0u) == RKG_VID_RESTART_KEEP,
        "restart: a unit marked broken before the window keeps the waiting-for-reset flag");
  Check(RkgVidRestartPlan(1u, 0u, 0u, 0u) == RKG_VID_RESTART_RESUME,
        "restart: a reset unit clears the waiting-for-reset flag and reports the deferred completions in order");

  for (I = 0u; I < RKG_VID_RST_WHY_COUNT; I++) {
    RKG_VID_RST_RUN Per;

    Check(RkgVidRstActions(I, &Per) == RKG_VID_RST_ACT_TOTAL && Per.Steps == 6u &&
          Per.Act[0] == RKG_VID_RST_ACT_QUEUE && Per.Act[5] == RKG_VID_RST_ACT_PUMP,
          "every reset reason gives engine 0 the same six actions: the reason decides whether a page fault is "
          "reported, not the order (the queue is stopped first and pumped last)");
  }
  // 三个引擎同一张清单：逐引擎逐项核对。中止的作业在第一步按队列次序上报完成，单元复位在它们之后，页错误的上报
  //    仍排在完成之后（Run.Pf 只对页错误那一档为 1）
  {
    uint32_t K;
    uint32_t Same = 0u;

    for (K = 0u; K < RKG_VID_ENGINE_COUNT; K++) {
      RKG_VID_RST_RUN Ref;
      uint32_t        J;
      uint32_t        Ok;

      (void)RkgVidRstActions(RKG_VID_RST_WHY_TIMEOUT, &Ref);
      Ok = (RkgVidRstActionsEng(K, RKG_VID_RST_WHY_TIMEOUT, &Run) == 6u && Run.Steps == Ref.Steps && Run.Pf == 0u) ? 1u : 0u;
      for (J = 0u; J < Ref.Steps; J++) {
        if (Run.Act[J] != Ref.Act[J]) {
          Ok = 0u;
        }
      }
      Same += Ok;
    }
    Check(Same == RKG_VID_ENGINE_COUNT,
          "engines 0, 1 and 2 get the same six actions in the same order (queue, unit, mask, shadow, unblock, pump)");
  }
  Check(RkgVidRstActionsEng(RKG_VID_ENGINE_AV1, RKG_VID_RST_WHY_FAULT, &Run) == 6u && Run.Pf == 1u &&
        Run.Act[0] == RKG_VID_RST_ACT_QUEUE && Run.Act[1] == RKG_VID_RST_ACT_UNIT,
        "engine 1 page fault: the fault is reported after the queue step reported the completions, before the reset "
        "step runs");
  Check(RkgVidRstActionsEng(RKG_VID_ENGINE_AV1, RKG_VID_RST_WHY_SYSTEM, &Run) == 6u && Run.Pf == 0u &&
        Run.Act[1] == RKG_VID_RST_ACT_UNIT,
        "engine 1 system request (ResetEngine node 2): the same six actions, no page fault");
  Check(RkgVidRstActionsEng(RKG_VID_ENGINE_COUNT, RKG_VID_RST_WHY_SYSTEM, &Run) == 3u &&
        Run.Act[0] == RKG_VID_RST_ACT_QUEUE && Run.Act[1] == RKG_VID_RST_ACT_UNBLOCK &&
        Run.Act[2] == RKG_VID_RST_ACT_PUMP,
        "an engine outside the table only clears its queue and flags: no unit reset");
  Check(RkgVidRstActionsEng(RKG_VID_ENGINE_AV1, RKG_VID_RST_WHY_COUNT, NULL) == 6u,
        "no out parameter: the same six-step plan for engine 1");
  Check(RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_VDEC0) == RKG_VID_NODE_DECODE &&
        RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_AV1) == RKG_VID_NODE_AV1 &&
        RkgVidJobUnitOfEngine(&g_vidNodes, RKG_VID_ENGINE_VDEC0) == RKG_VID_SUB_UNIT_VDPU381 &&
        RkgVidJobUnitOfEngine(&g_vidNodes, RKG_VID_ENGINE_AV1) == RKG_VID_SUB_UNIT_VDPU981,
        "each engine's reset log line, fault attribution and unit check take that engine's own node (1 or 2) and "
        "unit (1 or 2): one engine's reset never speaks for the other");
  Check(RkgVidJobEngineOfNode(&g_vidNodes, RKG_VID_NODE_DECODE) != RkgVidJobEngineOfNode(&g_vidNodes, RKG_VID_NODE_AV1),
        "node 1 and node 2 land in different engines, and each engine resets its own unit");

  // 9. 引擎 2（编码核 0，VEPU580）接入超时与复位：每作业同一个软件预算（1.2 s），清单与另两个引擎相同，单元复位是
  //    RkgVidVencReset。中止的作业在第一步按失败上报（超时的那一个先按超时收尾、写一行 E），复位排在它之后：次序由
  //    清单的先后给出，单测按动作的下标核对。单元复位自己补写两组的 INT_MASK（末尾写 3），引擎描述里没有 MaskOn，
  //    MASK 那一步因此是空操作
  {
    RKG_VID_RST_RUN Venc;
    RKG_VID_JOB_JUDGE Jd;
    uint32_t        Q = 0xFFFFFFFFu;
    uint32_t        R = 0xFFFFFFFFu;
    int             NameOk = 1;

    Check(RkgVidRstActionsEng(RKG_VID_ENGINE_VENC0, RKG_VID_RST_WHY_TIMEOUT, &Venc) == 6u && Venc.Steps == 6u &&
          Venc.Act[0] == RKG_VID_RST_ACT_QUEUE && Venc.Act[1] == RKG_VID_RST_ACT_UNIT &&
          Venc.Act[4] == RKG_VID_RST_ACT_UNBLOCK && Venc.Act[5] == RKG_VID_RST_ACT_PUMP && Venc.Pf == 0u,
          "engine 2: the queue is stopped first (the timed-out job is reported failed there), then the encoder reset, "
          "then the waiting-for-reset flag is cleared, then the queue is pumped");
    Check(RkgVidRstActionsEng(RKG_VID_ENGINE_VENC0, RKG_VID_RST_WHY_ERROR, &Venc) == 6u && Venc.Act[1] == RKG_VID_RST_ACT_UNIT &&
          RkgVidRstActionsEng(RKG_VID_ENGINE_VENC0, RKG_VID_RST_WHY_SYSTEM, &Venc) == 6u,
          "engine 2: an encoder error (0x02C bit4-bit7, bit9) and a system ResetEngine run the same six actions");
    Check(RkgVidRstActionsEng(RKG_VID_ENGINE_VENC0, RKG_VID_RST_WHY_FAULT, &Venc) == 6u && Venc.Pf == 1u,
          "engine 2 page fault: the fault is reported after the queue step reported the completions");
    for (I = 0u; I < Venc.Steps; I++) {
      if (Venc.Act[I] == RKG_VID_RST_ACT_QUEUE) {
        Q = I;
      }
      if (Venc.Act[I] == RKG_VID_RST_ACT_UNIT) {
        R = I;
      }
      Check(Venc.Act[I] < RKG_VID_RST_ACT_SLOTS, "engine 2's actions stay inside the action array");
    }
    Check(Q == 0u && R == 1u,
          "the aborted job is reported failed (queue step, index 0) before the encoder is reset (index 1): a reset "
          "first would let the reset path report the later fences ahead of the failed one");
    Check(RkgVidJobJudge(&RkgVidJobVenc, RKG_VID_VENC_ST_DONE | RKG_VID_VENC_ST_WDG, 0u, &Jd) == RKG_VID_JOB_TIMEOUT &&
          Jd.FailBits == RKG_VID_VENC_ST_WDG && strcmp(RkgVidJobVerdictName(Jd.Verdict), "timeout") == 0,
          "the encoder watchdog bit (0x02C bit8, together with bit0) is a timeout verdict: the job is reported failed "
          "with the reason 'timeout', which is what the aborted-job line names");
    Check(RkgVidJobJudge(&RkgVidJobVenc, RKG_VID_VENC_ST_DONE | RKG_VID_VENC_ST_OVFL, 0u, &Jd) == RKG_VID_JOB_FAIL &&
          strcmp(RkgVidJobVerdictName(Jd.Verdict), "fail") == 0,
          "a stream overflow (bit4) is a failure, not a continuation: the encoder is reset before the next job");
    Check(RkgVidRstActionsEng(RKG_VID_ENGINE_VENC0, RKG_VID_RST_WHY_TIMEOUT, NULL) == 6u,
          "no out parameter: the same six-step plan for engine 2");
    // 复位原因的名字：引擎 2 的 ERROR 是它自己置起的错误位，不写"decoder error"
    for (I = 0u; I < RKG_VID_RST_WHY_COUNT; I++) {
      const char *N = RkgVidVencRstWhyName(I);

      if (N == NULL || strcmp(N, "?") == 0 || strstr(N, "decoder") != NULL) {
        NameOk = 0;
      }
    }
    Check(NameOk == 1 && strcmp(RkgVidVencRstWhyName(RKG_VID_RST_WHY_ERROR), "encoder error") == 0 &&
          strcmp(RkgVidVencRstWhyName(RKG_VID_RST_WHY_TIMEOUT), "timeout") == 0 &&
          strcmp(RkgVidVencRstWhyName(RKG_VID_RST_WHY_FAULT), "page fault") == 0 &&
          strcmp(RkgVidVencRstWhyName(RKG_VID_RST_WHY_SYSTEM), "system request") == 0 &&
          strcmp(RkgVidVencRstWhyName(RKG_VID_RST_WHY_COUNT), "?") == 0,
          "the encoder reset lines name their own reasons: an encoder error is not a decoder error; out of range '?'");
    // 复位要不要报页错误（三个引擎同一个判据）：页错误那一档要报；故障之后由看门狗或软件超时结束作业的两次也要报
    //   （现场已经记下）
    Check(RkgVidRstPf(RKG_VID_RST_WHY_FAULT, 0u) == 1u && RkgVidRstPf(RKG_VID_RST_WHY_TIMEOUT, 1u) == 1u &&
          RkgVidRstPf(RKG_VID_RST_WHY_ERROR, 1u) == 1u,
          "the encoder reset reports the page fault on the page-fault reason and also when a recorded fault ended the "
          "job through the watchdog or the 2 s timeout (nobody else reports it after the reset)");
    Check(RkgVidRstPf(RKG_VID_RST_WHY_TIMEOUT, 0u) == 0u && RkgVidRstPf(RKG_VID_RST_WHY_SYSTEM, 0u) == 0u &&
          RkgVidRstPf(RKG_VID_RST_WHY_ADAPTER, 0u) == 0u,
          "a plain timeout, a system request and an adapter reset report no page fault when nothing was recorded");
    Check(RkgVidRstPf(RKG_VID_RST_WHY_SYSTEM, 1u) == 1u && RkgVidRstPf(RKG_VID_RST_WHY_PURGE, 1u) == 1u &&
          RkgVidRstPf(RKG_VID_RST_WHY_COUNT, 0u) == 0u,
          "a vdec0 or AV1 reset merged with a recorded page fault reports it too (it is not left for a later reset); "
          "an unknown reason with nothing recorded reports nothing");
  }

  // 拒绝原因行的去重表：同进程同单元同原因第二次回 0；同进程换单元、换进程各自回 1；位号 32 起回 0；16 槽占满
  //   之后第 17 个（进程，单元）按轮换挤掉一槽，被挤的那一对再来时重新写一行
  {
    static RKG_VID_REJ_TABLE Rt;
    uint32_t K;
    uint32_t Evicted = 0u;

    memset(&Rt, 0, sizeof(Rt));
    Check(RkgVidRejClaim(&Rt, 0x1F48u, RKG_VID_SUB_UNIT_VEPU580, 3u) == 1u &&
          RkgVidRejClaim(&Rt, 0x1F48u, RKG_VID_SUB_UNIT_VEPU580, 3u) == 0u,
          "reject dedup: the same process, unit and reason writes its line once, then only counts");
    Check(RkgVidRejClaim(&Rt, 0x1F48u, RKG_VID_SUB_UNIT_VDPU381, 3u) == 1u &&
          RkgVidRejClaim(&Rt, 0x1F48u, RKG_VID_SUB_UNIT_VEPU580, 4u) == 1u &&
          RkgVidRejClaim(&Rt, 0x2000u, RKG_VID_SUB_UNIT_VEPU580, 3u) == 1u,
          "reject dedup: another unit of the same process, another reason, and another process each write their own "
          "first line");
    Check(RkgVidRejClaim(&Rt, 0x1F48u, RKG_VID_SUB_UNIT_VEPU580, 32u) == 0u &&
          RkgVidRejClaim(&Rt, 0x1F48u, RKG_VID_SUB_UNIT_VEPU580, 16u + 2u) == 1u,
          "reject dedup: bit 32 and above claims nothing; the start refusals use the high 16 bits of the same slot");
    memset(&Rt, 0, sizeof(Rt));
    for (K = 1u; K <= RKG_VID_REJ_SLOT_COUNT; K++) {
      (void)RkgVidRejClaim(&Rt, K, RKG_VID_SUB_UNIT_VEPU580, 0u);
    }
    Check(RkgVidRejClaim(&Rt, 100u, RKG_VID_SUB_UNIT_VEPU580, 0u) == 1u && Rt.Roam == 1 &&
          Rt.Slot[1].Key == 100 && Rt.Slot[1].Shown == 1,
          "reject dedup: with all 16 slots taken the 17th (pid, unit) evicts slot (roam mod 16) = 1 and owns only its bit");
    Evicted = RkgVidRejClaim(&Rt, 2u, RKG_VID_SUB_UNIT_VEPU580, 0u);
    Check(RkgVidRejClaim(&Rt, 1u, RKG_VID_SUB_UNIT_VEPU580, 0u) == 0u && Evicted == 1u && Rt.Roam == 2 &&
          Rt.Slot[2].Key == 2 && RkgVidRejClaim(&Rt, 100u, RKG_VID_SUB_UNIT_VEPU580, 0u) == 0u,
          "reject dedup: a process still in the table only counts; the evicted one (pid 2) writes its line again and "
          "takes the next slot by rotation");
    // 进程键：两个来宾进程在宿主上共用 vmmem 的进程号（这里取 0x1F48），VM 序号不同，各自写自己的第一行；没有 VM 的
    //   作业按进程号认，键与 VM 序号不相交，也不是空槽的 0
    memset(&Rt, 0, sizeof(Rt));
    Check(RkgVidRejKey(7ull, 0x1F48u) == 7ull && RkgVidRejKey(8ull, 0x1F48u) == 8ull &&
          RkgVidRejKey(0ull, 0x1F48u) == (RKG_VID_REJ_KEY_PID | 0x1F48ull) && RkgVidRejKey(0ull, 0u) != 0ull &&
          RkgVidRejKey(0ull, 7u) != RkgVidRejKey(7ull, 0u),
          "reject dedup key: the VM sequence when there is one; otherwise the pid with the top bit set, never 0 and "
          "never equal to a VM sequence");
    Check(RkgVidRejClaim(&Rt, RkgVidRejKey(7ull, 0x1F48u), RKG_VID_SUB_UNIT_VDPU381, 3u) == 1u &&
          RkgVidRejClaim(&Rt, RkgVidRejKey(8ull, 0x1F48u), RKG_VID_SUB_UNIT_VDPU381, 3u) == 1u &&
          RkgVidRejClaim(&Rt, RkgVidRejKey(7ull, 0x1F48u), RKG_VID_SUB_UNIT_VDPU381, 3u) == 0u,
          "reject dedup: two guest processes behind the same vmmem pid each write their own first line of a reason; "
          "the same guest only counts the second time");
    Check(RkgVidRejClaim(&Rt, 0ull, RKG_VID_SUB_UNIT_VDPU381, 3u) == 0u && Rt.Slot[2].Key == 0,
          "reject dedup: key 0 (the empty-slot marker) claims nothing and takes no slot");
  }

  // 10. 失败作业的写表补写限次（编码写表的行数是解码的约 8 倍，按解码的 16 个作业补写会占满日志）：引擎 2 的
  //     一张写表 1341 条条目、1351 笔、169 行，按前 2 个失败作业限次；引擎 0、1 的 16 不变（它们的写表 174 笔、22 行）
  //     限次在作业描述里（引擎描述经 Job 引用）；没有作业描述时不补写
  Check(RkgVidJobVdec0.DumpFirst == 16u && RkgVidJobAv1.DumpFirst == 16u && RkgVidJobVenc.DumpFirst == 2u &&
        RkgVidJobDumpFull(NULL, 1u) == 0u,
        "write-table replay limits: 16 failed jobs on engines 0 and 1 as before, 2 on the encoder; no job "
        "description replays nothing");
  Check(RKG_VID_VALID_VEPU580_WRITABLE_COUNT == 1341u && RkgVidJobSteps(&RkgVidJobVenc, RKG_VID_VALID_VEPU580_WRITABLE_COUNT) == 1351u &&
        RkgVidJobDumpLines(&RkgVidJobVenc, RKG_VID_VALID_VEPU580_WRITABLE_COUNT) == 169u,
        "one encoder write table is 1341 entries = 1351 steps (8 fixed + the entries + a barrier + the start bit) in "
        "169 lines of 8 steps; two of them are 338 lines, sixteen would be 2704");
  Check(RkgVidJobDumpLines(&RkgVidJobVdec0, 164u) == 22u &&
        (RkgVidJobVenc.DumpFirst * RkgVidJobDumpLines(&RkgVidJobVenc, RKG_VID_VALID_VEPU580_WRITABLE_COUNT)) == 338u &&
        (RkgVidJobVdec0.DumpFirst * RkgVidJobDumpLines(&RkgVidJobVdec0, 164u)) == 352u,
        "two encoder tables are 338 lines against 16 decoding tables of 22 lines = 352: the encoder limit keeps the "
        "replay log at the same size although one table is seven times longer");
  // 限次本身（RkgVidJobDumpFull）：第几个失败的作业补写整行、第几个只计数。编码核 0 是前 2 个整行（第 3 个与第 169 个
  //   只计数），引擎 0、1 仍是前 16 个（第 17 个只计数），第 0 个（没有这个第几个）不补写
  Check(RkgVidJobDumpFull(&RkgVidJobVenc, 1u) == 1u && RkgVidJobDumpFull(&RkgVidJobVenc, 2u) == 1u &&
        RkgVidJobDumpFull(&RkgVidJobVenc, 3u) == 0u && RkgVidJobDumpFull(&RkgVidJobVenc, 169u) == 0u,
        "the replay decision itself, not only the limit: the first two failed encoder jobs replay the whole table "
        "(the 3rd and the 169th are counted only)");
  Check(RkgVidJobDumpFull(&RkgVidJobVdec0, 16u) == 1u && RkgVidJobDumpFull(&RkgVidJobVdec0, 17u) == 0u &&
        RkgVidJobDumpFull(&RkgVidJobAv1, 16u) == 1u && RkgVidJobDumpFull(&RkgVidJobAv1, 17u) == 0u &&
        RkgVidJobDumpFull(&RkgVidJobVenc, 0u) == 0u,
        "engines 0 and 1 still replay the first 16 failed jobs and count from the 17th; job number 0 replays nothing");

  // 11. 引擎 2 的队列在下电链与进程销毁时清空：RkgVidJobPurge 与 RkgVidJobPurgeOne 按引擎遍历（RKG_VID_ENGINE_COUNT
  //     个），编码核的下电链在清"编码在运行"之前调 RkgVidJobPurgeOne(引擎 2)。节点表按三个单元都在时的次序核对：
  //     编码节点是节点 3、引擎 2 就在其下，清队列与复位都按这个引擎号取
  {
    RKG_VID_NODE_TABLE T3;
    uint32_t           Count = RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &T3);

    Check(RKG_VID_ENGINE_COUNT >= 3u && Count == 4u,
          "%u video engines: the queue purge loop (RkgVidJobPurge, power off and process destroy) walks all of them, "
          "so engine 2 is covered by the same calls as engines 0 and 1", RKG_VID_ENGINE_COUNT);
    Check(RkgVidNodeUnit(&T3, 3u) == RKG_VID_SUB_UNIT_VEPU580 && RkgVidJobEngineOfNode(&T3, 3u) == RKG_VID_ENGINE_VENC0 &&
          RkgVidJobNodeOfEngine(&T3, RKG_VID_ENGINE_VENC0) == 3u,
          "with all three units up the encoder is node 3: node 3 -> engine 2 -> node 3, the engine whose queue the "
          "encoder power-off chain purges and whose reset RkgVidRecoverEngine runs");
  }

}

// =====================================================================================================================
// VID-ENG-MCORE（两核调度，header-only video_mcore_calc.h）：第二个解码核或编码核作同一节点的第二个引擎时，提交按
//   上下文分派选引擎，完成按提交次序上报。覆盖三块纯逻辑：分派 RkgVidMcPick 的八个输入（在途绑定、可用集合取
//   深度小者、全不可用回"没有可用的引擎"、绑定引擎不可用仍返回它）；上报表的登记、标结果与可上报前缀（场景 1～5、板上现场与两个边界，另核环形数组的环绕与移出）；四个计数的口径（在途最大、pair、暂存、暂存最大）。
//   期望值取参考脚本 mc_sched_ref.py 的输出。栅栏号取开发板实测的一组（上报器单调性用例的 1874707、
//   1874774、1874775）；深度与在途数是驱动内部的计数，不是传给系统或硬件的结构，取设想值。
// =====================================================================================================================

// 场景驱动：两引擎节点的模型。每引擎一条 FIFO（空闲且未冻结时启动它在表里最老的没有结果的作业），完成判定之后
//   标结果、取可上报前缀逐项上报并移出，再推一次启动；上下文的在途数按"已受理、未上报"计（上报移出时减一）。
//   脚本实现在完成判定时就减在途数，两个口径在这五个场景里的分派与上报输出相同。
//   引擎冻结（Frozen）模拟"故障作业等复位"：冻结的引擎不启动队首，与现行复位路径里队列停住一致。
#define MC_CTX_NUM   3u   // 场景里的上下文个数（A、B、C）
#define MC_REP_NUM   8u   // 每个场景的上报条数上限（场景最多报 4 个作业）

typedef struct _MC_NODE {
  RKG_VID_MC_ORDER Ord;                  // 上报表（video_mcore_calc.h 的数组模型）
  RKG_VID_MC_CNT   Cnt;                  // 节点计数（video_mcore_calc.h 的计数函数）
  uint32_t         Depth[2];             // 各引擎的队列深度
  uint32_t         Frozen[2];            // 各引擎等复位（不启动队首）
  uint32_t         Run[2];               // 各引擎正在执行的栅栏号（0 = 空闲）
  uint32_t         CtxInf[MC_CTX_NUM];   // 各上下文的在途数
  uint32_t         CtxEng[MC_CTX_NUM];   // 各上下文绑定着的引擎序
  uint32_t         Rf[MC_REP_NUM];       // 上报序列的栅栏号
  uint32_t         Rs[MC_REP_NUM];       // 上报序列的结果（RKG_VID_MC_ST_*）
  uint32_t         Rn;                   // 已上报条数
  uint32_t         PreFirst;             // 已应答的抢占栅栏号（RKG_VID_MC_PREEMPT_NONE = 还没有应答过）
  uint32_t         PreLast;              // 应答时刻表里栅栏号不小于 PreFirst 的最大值（PreFirst-1 = 没有）
} MC_NODE;

static void
McNodeInit (MC_NODE *N)
{
  memset(N, 0, sizeof(*N));
  N->PreFirst = RKG_VID_MC_PREEMPT_NONE;
  N->PreLast = RKG_VID_MC_PREEMPT_NONE;
  RkgVidMcOrderInit(&N->Ord);
  RkgVidMcCntInit(&N->Cnt);
}

// 推一次启动：每个引擎在空闲且未冻结时启动它的队首；另一引擎正在执行时计 pair（与脚本的 pump 与 pair 同一口径）
static void
McPump (MC_NODE *N)
{
  uint32_t E;

  for (E = 0u; E < 2u; E++) {
    uint32_t I;

    if (N->Frozen[E] != 0u || N->Run[E] != 0u) {
      continue;
    }
    for (I = 0u; I < N->Ord.Count; I++) {
      RKG_VID_MC_ENT Ent;

      if (RkgVidMcOrderAt(&N->Ord, I, &Ent) != 0u && Ent.Eng == E && Ent.State == RKG_VID_MC_ST_NONE) {
        N->Run[E] = Ent.FenceId;
        RkgVidMcCntStart(&N->Cnt, (N->Run[1u - E] != 0u) ? 1u : 0u);
        break;
      }
    }
  }
}

// 提交：按分派函数选引擎，登记进上报表并更新计数，再推一次启动。返回选出的引擎序（2 = 没有可用的引擎，场景不用）
static uint32_t
McSubmit (MC_NODE *N, uint32_t Fence, uint32_t Ctx, const uint32_t Usable[2])
{
  uint32_t E = RkgVidMcPick(N->CtxInf[Ctx], N->CtxEng[Ctx], N->Depth, Usable);

  if (E < 2u) {
    (void)RkgVidMcOrderReg(&N->Ord, Fence, Ctx, E);
    RkgVidMcCntReg(&N->Cnt, N->Ord.Count);
    N->Depth[E] += 1u;
    N->CtxInf[Ctx] += 1u;
    N->CtxEng[Ctx] = E;
    McPump(N);
  }
  return E;
}

// 上报：取可上报前缀，逐项记下（栅栏号、结果）并移出；上下文的在途数在移出时减一；移出之后按表里剩下的已有
//   结果项数更新暂存最大值。已被应答的抢占撤回的项（RkgVidMcPreemptFence）不报完成，直接移出——系统一侧已没有
//   它的待处理记录，重提交会带着新的、更大的栅栏号再来
static void
McReport (MC_NODE *N)
{
  uint32_t Take = RkgVidMcOrderTake(&N->Ord);
  uint32_t I;

  for (I = 0u; I < Take; I++) {
    RKG_VID_MC_ENT Ent;

    (void)RkgVidMcOrderAt(&N->Ord, 0u, &Ent);
    if (RkgVidMcPreemptFence(Ent.FenceId, N->PreFirst, N->PreLast) != 0u) {
      (void)RkgVidMcOrderPop(&N->Ord);             /* 被撤回：不报完成，移出释放 */
      N->CtxInf[Ent.Ctx] -= 1u;
      continue;
    }
    if (N->Rn < MC_REP_NUM) {
      N->Rf[N->Rn] = Ent.FenceId;
      N->Rs[N->Rn] = Ent.State;
      N->Rn++;
    }
    (void)RkgVidMcOrderPop(&N->Ord);
    N->CtxInf[Ent.Ctx] -= 1u;
  }
  RkgVidMcCntReported(&N->Cnt, RkgVidMcOrderHeldNow(&N->Ord));
}

// 完成判定：本引擎正在执行的作业按 Verdict 标结果，不是表头时计一次暂存，随后上报并再推一次启动
static void
McFinish (MC_NODE *N, uint32_t E, uint32_t Verdict)
{
  RKG_VID_MC_ENT Head;
  uint32_t       HeadFence;

  (void)RkgVidMcOrderAt(&N->Ord, 0u, &Head);
  HeadFence = Head.FenceId;
  (void)RkgVidMcOrderMark(&N->Ord, N->Run[E], Verdict);
  N->Depth[E] -= 1u;
  RkgVidMcCntFinish(&N->Cnt, (N->Run[E] == HeadFence) ? 1u : 0u);
  N->Run[E] = 0u;
  McReport(N);
  McPump(N);
}

// ---- 绑定表驱动（内核 vidMcSubmit / vidJobFinishMc 的同一组判定；调度模型与其上的用例不动） --------
// 上下文的绑定与在途数在 RKG_VID_MC_CTX_TBL（内核放在节点的上报表结构里），不再另设数组：提交先查绑定（表满时按
//   上报表回退），完成在移出时经 RkgVidMcCtxRelease 减一。其余口径（深度、计数、启动与上报）与调度模型相同
typedef struct _MC_NODE2 {
  MC_NODE            Base;     // 上报表、计数、深度、冻结、在执行与上报序列（调度模型）
  RKG_VID_MC_CTX_TBL CtxTbl;   // 上下文的绑定与在途数
} MC_NODE2;

static void
McNode2Init (MC_NODE2 *N)
{
  McNodeInit(&N->Base);
  memset(&N->CtxTbl, 0, sizeof(N->CtxTbl));
}

// 提交（绑定表版）：查绑定（表满时按上报表链表回退，RkgVidMcOrderBound）→ RkgVidMcPick → RkgVidMcCtxBind 登记
static uint32_t
McSubmit2 (MC_NODE2 *N, uint32_t Fence, uint32_t Ctx, const uint32_t Usable[2])
{
  uint32_t Bound = 0u;
  uint32_t E;

  if (RkgVidMcCtxBound(&N->CtxTbl, (const void *)(uintptr_t)Ctx, &Bound) != 0u ||
      RkgVidMcOrderBound(&N->Base.Ord, Ctx, &Bound) != 0u) {
    E = RkgVidMcPick(1u, Bound, N->Base.Depth, Usable);
  } else {
    E = RkgVidMcPick(0u, 0u, N->Base.Depth, Usable);
  }
  if (E >= 2u) {
    return E;
  }
  (void)RkgVidMcCtxBind(&N->CtxTbl, (const void *)(uintptr_t)Ctx, E);
  (void)RkgVidMcOrderReg(&N->Base.Ord, Fence, Ctx, E);
  RkgVidMcCntReg(&N->Base.Cnt, N->Base.Ord.Count);
  N->Base.Depth[E] += 1u;
  McPump(&N->Base);
  return E;
}

// 上报（绑定表版）：取前缀逐项记下并移出，上下文的在途数在移出时经 RkgVidMcCtxRelease 减一。被撤回的项
//   （RkgVidMcPreemptFence）不报完成，直接移出（内核 vidJobFinishMc 上报循环的同一判定）
static void
McReport2 (MC_NODE2 *N)
{
  uint32_t Take = RkgVidMcOrderTake(&N->Base.Ord);
  uint32_t I;

  for (I = 0u; I < Take; I++) {
    RKG_VID_MC_ENT Ent;

    (void)RkgVidMcOrderAt(&N->Base.Ord, 0u, &Ent);
    if (RkgVidMcPreemptFence(Ent.FenceId, N->Base.PreFirst, N->Base.PreLast) != 0u) {
      (void)RkgVidMcOrderPop(&N->Base.Ord);       /* 被撤回：不报完成，移出释放 */
      RkgVidMcCtxRelease(&N->CtxTbl, (const void *)(uintptr_t)Ent.Ctx);
      continue;
    }
    if (N->Base.Rn < MC_REP_NUM) {
      N->Base.Rf[N->Base.Rn] = Ent.FenceId;
      N->Base.Rs[N->Base.Rn] = Ent.State;
      N->Base.Rn++;
    }
    (void)RkgVidMcOrderPop(&N->Base.Ord);
    RkgVidMcCtxRelease(&N->CtxTbl, (const void *)(uintptr_t)Ent.Ctx);
  }
  RkgVidMcCntReported(&N->Base.Cnt, RkgVidMcOrderHeldNow(&N->Base.Ord));
}

// 完成判定（绑定表版）：与 McFinish 同一步骤，上报走 McReport2
static void
McFinish2 (MC_NODE2 *N, uint32_t E, uint32_t Verdict)
{
  RKG_VID_MC_ENT Head;
  uint32_t       HeadFence;

  (void)RkgVidMcOrderAt(&N->Base.Ord, 0u, &Head);
  HeadFence = Head.FenceId;
  (void)RkgVidMcOrderMark(&N->Base.Ord, N->Base.Run[E], Verdict);
  N->Base.Depth[E] -= 1u;
  RkgVidMcCntFinish(&N->Base.Cnt, (N->Base.Run[E] == HeadFence) ? 1u : 0u);
  N->Base.Run[E] = 0u;
  McReport2(N);
  McPump(&N->Base);
}

// 应答抢占（内核 vidMcPreemptNote 的同一判定）：把抢占栅栏号记为撤回区间的下界，上界取表里栅栏号不小于它的
//   最大值（没有时是下界减一 = 空区间）；已记下的区间并进来——上一次应答之后还没有处置的项仍被它盖着
static void
McPreempt (MC_NODE *N, uint32_t AskFence)
{
  uint32_t First = AskFence;
  uint32_t Last = AskFence - 1u;
  uint32_t I;

  if (N->PreFirst != RKG_VID_MC_PREEMPT_NONE) {
    if ((int32_t)(N->PreFirst - First) < 0) {
      First = N->PreFirst;
    }
    if ((int32_t)(N->PreLast - Last) > 0) {
      Last = N->PreLast;
    }
  }
  for (I = 0u; I < N->Ord.Count; I++) {
    RKG_VID_MC_ENT Ent;

    (void)RkgVidMcOrderAt(&N->Ord, I, &Ent);
    if ((int32_t)(Ent.FenceId - First) >= 0 && (int32_t)(Ent.FenceId - Last) > 0) {
      Last = Ent.FenceId;
    }
  }
  N->PreFirst = First;
  N->PreLast = Last;
}

void
TestVidMcore (void)
{
  static const uint32_t PickIn[8][6] = {
    /* CtxInflight, CtxEng, Depth0, Depth1, Usable0, Usable1 */
    { 0u, 0u, 0u, 0u, 1u, 1u },
    { 0u, 0u, 1u, 0u, 1u, 1u },
    { 0u, 1u, 2u, 2u, 1u, 1u },
    { 0u, 0u, 0u, 3u, 0u, 1u },
    { 0u, 0u, 0u, 0u, 0u, 0u },
    { 2u, 1u, 0u, 5u, 1u, 1u },
    { 1u, 0u, 9u, 0u, 1u, 1u },
    { 1u, 1u, 0u, 0u, 1u, 0u },
  };
  static const uint32_t PickWant[8] = { 0u, 1u, 0u, 1u, 2u, 1u, 0u, 1u };
  const uint32_t Both[2]  = { 1u, 1u };
  const uint32_t Only0[2] = { 1u, 0u };
  const uint32_t Only1[2] = { 0u, 1u };
  MC_NODE   N;
  MC_NODE2  N2;                                  // 绑定表驱动（Base 是调度模型，CtxTbl 是上下文绑定）
  RKG_VID_MC_PREEMPT Pr;                         // 按节点应答的抢占模型
  uint32_t  Got[8];
  uint32_t  Bad;
  uint32_t  E1;
  uint32_t  E2;
  uint32_t  E3;
  uint32_t  E4;
  uint32_t  I;
  uint32_t  Qr[2];                               // 节点查询与节点复位的两个引擎
  uint32_t  Qs[2];
  uint32_t  Qstall;
  uint32_t  Qreset;
  RKG_VID_ENG EngSt;                             // QueryEngineStatus 的出参（复用 video_calc.h 的纯函数）

  Section("VID-ENG-MCORE");

  // 1. 分派的八个输入：在途绑定；可用集合取深度小者、相等取主引擎；全不可用回 2；
  //    绑定引擎已不可用仍返回它（它队列里的在途作业按失败上报之后，上下文自然换引擎）
  Bad = 0u;
  for (I = 0u; I < 8u; I++) {
    const uint32_t Depth[2]  = { PickIn[I][2], PickIn[I][3] };
    const uint32_t Usable[2] = { PickIn[I][4], PickIn[I][5] };

    Got[I] = RkgVidMcPick(PickIn[I][0], PickIn[I][1], Depth, Usable);
    if (Got[I] != PickWant[I]) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "pick, the script's eight inputs: got %u %u %u %u %u %u %u %u, want 0 1 0 1 2 1 0 1 (%u wrong)",
        Got[0], Got[1], Got[2], Got[3], Got[4], Got[5], Got[6], Got[7], Bad);

  // 1b. 分派诊断档（RkgVidMcPickWhy）：与 RkgVidMcPick 的返回值一一对应，选中主引擎时按入参分成绑定、
  //     第二引擎不可用、深度相等与第二引擎更深四档。按全部可达入参穷举（在途数 0、1、2，绑定引擎 0 或 1，
  //     两个深度 0～2、两个可用性 0/1 共 216 组），每组的档与"按 RkgVidMcPick 自己重算一遍"一致
  {
    uint32_t In; uint32_t Ce; uint32_t D0; uint32_t D1; uint32_t U0; uint32_t U1;
    uint32_t Case; uint32_t Wrong; uint32_t Picked; uint32_t Why; uint32_t Want;

    Case = 0u; Wrong = 0u;
    for (In = 0u; In <= 2u; In++) {
      for (Ce = 0u; Ce <= 1u; Ce++) {
        for (D0 = 0u; D0 <= 2u; D0++) {
          for (D1 = 0u; D1 <= 2u; D1++) {
            for (U0 = 0u; U0 <= 1u; U0++) {
              for (U1 = 0u; U1 <= 1u; U1++) {
                const uint32_t Depth[2]  = { D0, D1 };
                const uint32_t Usable[2] = { U0, U1 };

                Picked = RkgVidMcPick(In, Ce, Depth, Usable);
                Why = RkgVidMcPickWhy(In, Picked, Depth, Usable);
                if (Picked == RKG_VID_MC_PICK_NONE) {
                  Want = RKG_VID_MC_WHY_NONE;
                } else if (Picked == 1u) {
                  Want = RKG_VID_MC_WHY_PICKED1;
                } else if (In != 0u) {
                  Want = RKG_VID_MC_WHY_INFLIGHT;
                } else if (U1 == 0u) {
                  Want = RKG_VID_MC_WHY_UNUSABLE;
                } else if (D0 == D1) {
                  Want = RKG_VID_MC_WHY_TIE;
                } else {
                  Want = RKG_VID_MC_WHY_BUSIER;
                }
                if (Why != Want) {
                  Wrong++;
                }
                Case++;
              }
            }
          }
        }
      }
    }
    Check(Wrong == 0u, "pick why, all %u reachable inputs (inflight 0..2, bound engine 0 or 1, depth 0..2, "
                       "usable 0 or 1): the class follows the pick (%u wrong)", Case, Wrong);
  }

  // 1c. 板上那条读数的两种解释：rga3-idle 的 dual 项两核都没跑起来（Rg1Start +0），只有队列深度与可用性
  //     能分出是哪一种 —— 两个引擎都可用、深度相等（没有排队作业可分）与第二引擎不在可用集合里
  {
    const uint32_t IdleDepth[2]   = { 0u, 0u };
    const uint32_t QueuedDepth[2] = { 1u, 0u };
    const uint32_t BothUsable[2]  = { 1u, 1u };
    const uint32_t MasterOnly[2]  = { 1u, 0u };

    Check(RkgVidMcPick(0u, 0u, IdleDepth, BothUsable) == 0u &&
          RkgVidMcPickWhy(0u, 0u, IdleDepth, BothUsable) == RKG_VID_MC_WHY_TIE,
          "board rga3 dual, no queued work: both engines usable, depth equal -> primary by rule "
          "(the load never queued, nothing to share)");
    Check(RkgVidMcPick(0u, 0u, QueuedDepth, MasterOnly) == 0u &&
          RkgVidMcPickWhy(0u, 0u, QueuedDepth, MasterOnly) == RKG_VID_MC_WHY_UNUSABLE,
          "board rga3 dual, primary queued: the second engine is not usable -> primary by rule "
          "(the driver never offered it)");
    Check(RkgVidMcPick(0u, 0u, QueuedDepth, BothUsable) == 1u &&
          RkgVidMcPickWhy(0u, 1u, QueuedDepth, BothUsable) == RKG_VID_MC_WHY_PICKED1,
          "board rga3 dual, primary queued and both usable -> node engine 1 (what the slice wants)");
    Check(RkgVidMcPick(1u, 1u, IdleDepth, BothUsable) == 1u &&
          RkgVidMcPickWhy(1u, 1u, IdleDepth, BothUsable) == RKG_VID_MC_WHY_PICKED1 &&
          RkgVidMcPickWhy(1u, 0u, IdleDepth, BothUsable) == RKG_VID_MC_WHY_INFLIGHT,
          "a context with work in flight stays bound (engine order from the binding, class INFLIGHT)");
  }

  // 1d. 档的写法：七种写法互不相同、越界回 "?"（日志与主机单测共用 RkgVidMcPickWhyText）
  {
    uint32_t A; uint32_t B; uint32_t Dup; uint32_t BadText;

    Dup = 0u; BadText = 0u;
    for (A = 0u; A < RKG_VID_MC_WHY_TOTAL; A++) {
      if (strcmp(RkgVidMcPickWhyText(A), "?") == 0) {
        BadText++;
      }
      for (B = 0u; B < A; B++) {
        if (strcmp(RkgVidMcPickWhyText(A), RkgVidMcPickWhyText(B)) == 0) {
          Dup++;
        }
      }
    }
    Check(BadText == 0u && Dup == 0u && strcmp(RkgVidMcPickWhyText(RKG_VID_MC_WHY_TOTAL), "?") == 0,
          "every class has its own text (%u duplicates, %u missing) and an out-of-range value reads '?'", Dup, BadText);
  }

  // 2. 结果判据：四种结果都算"已有结果"，NONE 不算
  Check(RkgVidMcStFinal(RKG_VID_MC_ST_NONE) == 0u && RkgVidMcStFinal(RKG_VID_MC_ST_DONE) == 1u &&
        RkgVidMcStFinal(RKG_VID_MC_ST_FAIL) == 1u && RkgVidMcStFinal(RKG_VID_MC_ST_TIMEOUT) == 1u &&
        RkgVidMcStFinal(RKG_VID_MC_ST_FAULT) == 1u,
        "st final: none %u, done %u, fail %u, timeout %u, fault %u",
        RkgVidMcStFinal(RKG_VID_MC_ST_NONE), RkgVidMcStFinal(RKG_VID_MC_ST_DONE),
        RkgVidMcStFinal(RKG_VID_MC_ST_FAIL), RkgVidMcStFinal(RKG_VID_MC_ST_TIMEOUT),
        RkgVidMcStFinal(RKG_VID_MC_ST_FAULT));

  // 3. 边界：空表取前缀为 0、移出为 0；表头没有结果时，后面的项全有结果也取 0；不认识的栅栏号标不上
  RkgVidMcOrderInit(&N.Ord);
  E1 = RkgVidMcOrderTake(&N.Ord);
  E2 = RkgVidMcOrderPop(&N.Ord);
  E3 = RkgVidMcOrderHeldNow(&N.Ord);
  Check(E1 == 0u && E2 == 0u && E3 == 0u,
        "empty table: take %u, pop %u, held now %u", E1, E2, E3);
  (void)RkgVidMcOrderReg(&N.Ord, 1u, 0u, 0u);
  (void)RkgVidMcOrderReg(&N.Ord, 2u, 1u, 1u);
  (void)RkgVidMcOrderMark(&N.Ord, 2u, RKG_VID_MC_ST_DONE);
  E1 = RkgVidMcOrderTake(&N.Ord);
  E2 = RkgVidMcOrderHeldNow(&N.Ord);
  E3 = RkgVidMcOrderMark(&N.Ord, 9u, RKG_VID_MC_ST_DONE);
  Check(E1 == 0u && E2 == 1u && E3 == 0u,
        "head without a result: take 0 even though entry 2 is done (held now %u); an unknown fence does not mark",
        E2);
  (void)RkgVidMcOrderMark(&N.Ord, 1u, RKG_VID_MC_ST_FAIL);
  Check(RkgVidMcOrderTake(&N.Ord) == 2u && RkgVidMcOrderPop(&N.Ord) == 1u && RkgVidMcOrderPop(&N.Ord) == 1u &&
        RkgVidMcOrderPop(&N.Ord) == 0u,
        "both final: take 2, pop twice, then pop on the empty table again is 0");

  // 4. 环形数组的环绕：填满、移出 60、再登记 60（表头下标绕回两圈），次序仍是登记次序；满后再登记被拒
  RkgVidMcOrderInit(&N.Ord);
  Bad = 0u;
  for (I = 0u; I < RKG_VID_MC_ORDER_CAP; I++) {
    Bad += (RkgVidMcOrderReg(&N.Ord, I + 1u, 0u, 0u) == 0u) ? 1u : 0u;
  }
  Bad += (RkgVidMcOrderReg(&N.Ord, 0xFFFFu, 0u, 0u) != 0u) ? 1u : 0u;
  for (I = 0u; I < 60u; I++) {
    (void)RkgVidMcOrderPop(&N.Ord);
  }
  for (I = 0u; I < 60u; I++) {
    Bad += (RkgVidMcOrderReg(&N.Ord, 100u + I, 0u, 0u) == 0u) ? 1u : 0u;
  }
  Bad += (RkgVidMcOrderReg(&N.Ord, 0xFFFFu, 0u, 0u) != 0u) ? 1u : 0u;
  {
    RKG_VID_MC_ENT Ent;

    for (I = 0u; I < N.Ord.Count; I++) {
      uint32_t Want = (I < 4u) ? (61u + I) : (100u + I - 4u);

      (void)RkgVidMcOrderAt(&N.Ord, I, &Ent);
      if (Ent.FenceId != Want) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u && N.Ord.Count == RKG_VID_MC_ORDER_CAP,
        "ring wrap: fill %u, refuse when full, drain 60, refill 60, the order is still the submit order "
        "(fences 61..64 then 100..159, %u wrong)", RKG_VID_MC_ORDER_CAP, Bad);

  // 5. 场景 1：A、B 两个上下文交替提交 1～4，引擎 1 每次先完成
  McNodeInit(&N);
  E1 = McSubmit(&N, 1u, 0u, Both);
  E2 = McSubmit(&N, 2u, 1u, Both);
  E3 = McSubmit(&N, 3u, 0u, Both);
  E4 = McSubmit(&N, 4u, 1u, Both);
  Check(E1 == 0u && E2 == 1u && E3 == 0u && E4 == 1u,
        "S1 assign: %u %u %u %u (contexts A and B alternate; depth ties take the primary engine)", E1, E2, E3, E4);
  McFinish(&N, 1u, RKG_VID_MC_ST_DONE);
  Check(N.Rn == 0u && RkgVidMcOrderTake(&N.Ord) == 0u,
        "S1: the first engine-1 completion (fence 2) is held behind fence 1, nothing reportable (%u reported)", N.Rn);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  Check(N.Rn == 2u && N.Rf[0] == 1u && N.Rf[1] == 2u,
        "S1: fence 1 done, fences 1 and 2 report in submit order (%u then %u)", N.Rf[0], N.Rf[1]);
  McFinish(&N, 1u, RKG_VID_MC_ST_DONE);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  Check(N.Rn == 4u && N.Rf[0] == 1u && N.Rf[1] == 2u && N.Rf[2] == 3u && N.Rf[3] == 4u &&
        N.Cnt.PairStart == 3u && N.Cnt.OrderHeld == 2u && N.Cnt.OrderHeldMax == 1u &&
        N.Cnt.NodeInflightMax == 4u,
        "S1: report 1 2 3 4; pair_start %u, order_held %u (max %u), node inflight max %u (script)",
        N.Cnt.PairStart, N.Cnt.OrderHeld, N.Cnt.OrderHeldMax, N.Cnt.NodeInflightMax);

  // 6. 场景 2：一个上下文提交 1～3，全在引擎 0，与单引擎节点相同
  McNodeInit(&N);
  E1 = McSubmit(&N, 1u, 0u, Both);
  E2 = McSubmit(&N, 2u, 0u, Both);
  E3 = McSubmit(&N, 3u, 0u, Both);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  Check(E1 == 0u && E2 == 0u && E3 == 0u && N.Rn == 3u && N.Rf[0] == 1u && N.Rf[1] == 2u && N.Rf[2] == 3u &&
        N.Cnt.PairStart == 0u && N.Cnt.OrderHeld == 0u && N.Cnt.NodeInflightMax == 3u,
        "S2: one context stays on engine 0 (%u %u %u), report 1 2 3, pair_start %u, order_held %u, "
        "inflight max %u (same as a single-engine node)", E1, E2, E3, N.Cnt.PairStart, N.Cnt.OrderHeld,
        N.Cnt.NodeInflightMax);

  // 7. 场景 3：引擎 0 的作业 1 判故障等复位，引擎 1 完成 2、3；故障作业成为表头之后按故障上报，
  //    随后 2、3 按提交次序跟着上报
  McNodeInit(&N);
  (void)McSubmit(&N, 1u, 0u, Both);
  (void)McSubmit(&N, 2u, 1u, Both);
  (void)McSubmit(&N, 3u, 1u, Both);
  N.Frozen[0] = 1u;
  McFinish(&N, 1u, RKG_VID_MC_ST_DONE);
  McFinish(&N, 1u, RKG_VID_MC_ST_DONE);
  Check(N.Rn == 0u && RkgVidMcOrderTake(&N.Ord) == 0u && N.Cnt.OrderHeld == 2u && N.Cnt.OrderHeldMax == 2u,
        "S3: fences 2 and 3 done while the faulted fence 1 waits for the reset, nothing reportable, "
        "order_held %u (max %u)", N.Cnt.OrderHeld, N.Cnt.OrderHeldMax);
  McFinish(&N, 0u, RKG_VID_MC_ST_FAULT);
  Check(N.Rn == 3u && N.Rf[0] == 1u && N.Rs[0] == RKG_VID_MC_ST_FAULT &&
        N.Rf[1] == 2u && N.Rs[1] == RKG_VID_MC_ST_DONE && N.Rf[2] == 3u && N.Rs[2] == RKG_VID_MC_ST_DONE,
        "S3: after the fault is marked, report 1 (fault), 2 (done), 3 (done) in submit order");

  // 8. 场景 4：引擎 1 不可用，三个上下文全在引擎 0，与单引擎节点相同
  McNodeInit(&N);
  E1 = McSubmit(&N, 1u, 0u, Only0);
  E2 = McSubmit(&N, 2u, 1u, Only0);
  E3 = McSubmit(&N, 3u, 2u, Only0);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  Check(E1 == 0u && E2 == 0u && E3 == 0u && N.Rn == 3u && N.Rf[0] == 1u && N.Rf[1] == 2u && N.Rf[2] == 3u &&
        N.Cnt.PairStart == 0u && N.Cnt.OrderHeld == 0u,
        "S4: engine 1 not usable, three contexts all on engine 0 (%u %u %u), report 1 2 3, pair_start %u, "
        "order_held %u", E1, E2, E3, N.Cnt.PairStart, N.Cnt.OrderHeld);

  // 9. 场景 5：上下文 C 在途归零后重新选引擎，第 4 个作业回到引擎 0
  McNodeInit(&N);
  E1 = McSubmit(&N, 1u, 0u, Both);
  E2 = McSubmit(&N, 2u, 1u, Both);
  E3 = McSubmit(&N, 3u, 2u, Both);
  Check(E1 == 0u && E2 == 1u && E3 == 0u, "S5 assign: %u %u %u (C takes the depth tie on engine 0)", E1, E2, E3);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  Check(N.Rn == 1u && N.Rf[0] == 1u, "S5: fence 1 reports at once (%u)", N.Rf[0]);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  Check(N.Rn == 1u && N.Cnt.OrderHeld == 1u && N.Cnt.OrderHeldMax == 1u,
        "S5: fence 3 done while fence 2 still runs, held (%u, max %u)", N.Cnt.OrderHeld, N.Cnt.OrderHeldMax);
  E4 = McSubmit(&N, 4u, 2u, Both);
  Check(E4 == 0u, "S5: context C's next job goes to engine 0 again (%u; C is still bound to it because its held "
        "job is not reported yet, and the depth (0,1) picks 0 too)", E4);
  McFinish(&N, 1u, RKG_VID_MC_ST_DONE);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  Check(N.Rn == 4u && N.Rf[0] == 1u && N.Rf[1] == 2u && N.Rf[2] == 3u && N.Rf[3] == 4u,
        "S5: report 1 2 3 4 in submit order");

  // 10. 板上现场（上报器单调性用例的开发板实测栅栏号：最后上报值 1874707 已越过后，后提交的组 1874775 先页
  //     错误被杀、先提交的组 1874774 随后完成）：完成按提交次序先报，故障作业最后报，三个号都大于已上报的
  //     1874707，节点的上报栅栏号单调
  McNodeInit(&N);
  (void)McSubmit(&N, 1874707u, 0u, Both);
  (void)McSubmit(&N, 1874774u, 0u, Both);
  (void)McSubmit(&N, 1874775u, 1u, Both);
  N.Frozen[1] = 1u;
  McFinish(&N, 1u, RKG_VID_MC_ST_FAULT);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  McFinish(&N, 0u, RKG_VID_MC_ST_DONE);
  Check(N.Rn == 3u && N.Rf[0] == 1874707u && N.Rs[0] == RKG_VID_MC_ST_DONE &&
        N.Rf[1] == 1874774u && N.Rs[1] == RKG_VID_MC_ST_DONE &&
        N.Rf[2] == 1874775u && N.Rs[2] == RKG_VID_MC_ST_FAULT &&
        N.Cnt.PairStart == 1u && N.Cnt.OrderHeld == 1u && N.Cnt.OrderHeldMax == 1u,
        "board fences 1874707/1874774/1874775: completions report first, the faulted job reports last, all above "
        "the last reported 1874707 (pair %u, held %u, max %u)",
        N.Cnt.PairStart, N.Cnt.OrderHeld, N.Cnt.OrderHeldMax);

  // 11. 引擎集合 → 节点内引擎序（RkgVidMcSetPair，内核 vidMcEnginesOf 的同一判据）：节点 1 的集合
  //     {vdec0(0), vdec1(3)} → 2 个引擎、第二引擎 3；单引擎集合与空集合 → 1 个、第二引擎没有；主引擎不在集合里
  //     （空项的防御路径）同样按单引擎
  E1 = RkgVidMcSetPair((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1), RKG_VID_ENGINE_VDEC0, &E2);
  Check(E1 == 2u && E2 == RKG_VID_ENGINE_VDEC1,
        "node 1 with VideoDec1: set {0,3}, master 0 -> %u engines, second engine %u", E1, E2);
  E1 = RkgVidMcSetPair(1u << RKG_VID_ENGINE_AV1, RKG_VID_ENGINE_AV1, &E2);
  Check(E1 == 1u && E2 == RKG_VID_MC_PICK_NONE,
        "AV1 node (one engine): %u engine, second %u = none", E1, E2);
  E1 = RkgVidMcSetPair(0u, RKG_VID_ENGINE_VDEC0, &E2);
  Check(E1 == 1u && E2 == RKG_VID_MC_PICK_NONE,
        "empty set (node 0 / table not published): %u engine, second %u = none", E1, E2);
  E1 = RkgVidMcSetPair(1u << RKG_VID_ENGINE_AV1, RKG_VID_ENGINE_VDEC0, &E2);
  Check(E1 == 1u && E2 == RKG_VID_MC_PICK_NONE,
        "master not in the set (defensive): %u engine, second %u = none", E1, E2);

  // 12. 可用性（RkgVidMcUsable，分派 Usable 入参的口径）：能接作业（在运行、RtpmOff、RtpmHold 三项之一）、没有失效、
  //     不在复位三者同时成立才算可用。三项电源状态的 8 种组合逐个核对，失效或复位待处理任一为 1 时一律不可用
  {
    static const uint32_t PowerWant[8] = { 0u, 1u, 1u, 1u, 1u, 1u, 1u, 1u };   // 下标 = Running*4 + Off*2 + Hold
    uint32_t P;

    Bad = 0u;
    for (P = 0u; P < 8u; P++) {
      uint32_t Ru = (P >> 2) & 1u;
      uint32_t Of = (P >> 1) & 1u;
      uint32_t Ho = P & 1u;

      Bad += (RkgVidMcUsable(Ru, Of, Ho, 0u, 0u) != PowerWant[P]) ? 1u : 0u;
      Bad += (RkgVidMcUsable(Ru, Of, Ho, 1u, 0u) != 0u) ? 1u : 0u;
      Bad += (RkgVidMcUsable(Ru, Of, Ho, 0u, 1u) != 0u) ? 1u : 0u;
      Bad += (RkgVidMcUsable(Ru, Of, Ho, 1u, 1u) != 0u) ? 1u : 0u;
    }
    Check(Bad == 0u, "usable = (running || RtpmOff || RtpmHold) && !broken && !reset-pending: 32 inputs, %u wrong",
          Bad);
  }

  // 13. 绑定表（RkgVidMcCtxBound / Bind / Release，内核 vidMcSubmit 的绑定段）：同一上下文重复绑定在途数累加、
  //     引擎序不变；归零清槽；八个槽占满后绑定被拒（内核此刻回退到按上报表链表找绑定，正确性不依赖本表）
  McNode2Init(&N2);
  Check(RkgVidMcCtxBound(&N2.CtxTbl, (const void *)1, &E1) == 0u, "empty table: context 1 is not bound");
  Check(RkgVidMcCtxBind(&N2.CtxTbl, (const void *)1, 0u) == 1u && RkgVidMcCtxBind(&N2.CtxTbl, (const void *)1, 1u) == 1u,
        "bind context 1 twice: both accepted");
  Check(RkgVidMcCtxBound(&N2.CtxTbl, (const void *)1, &E1) == 1u && E1 == 0u,
        "context 1 is bound to engine order %u (the first binding wins, re-binding keeps it)", E1);
  RkgVidMcCtxRelease(&N2.CtxTbl, (const void *)1);
  Check(RkgVidMcCtxBound(&N2.CtxTbl, (const void *)1, NULL) == 1u, "one release leaves the binding (inflight 1)");
  RkgVidMcCtxRelease(&N2.CtxTbl, (const void *)1);
  Check(RkgVidMcCtxBound(&N2.CtxTbl, (const void *)1, NULL) == 0u, "second release frees the slot (inflight 0)");
  RkgVidMcCtxRelease(&N2.CtxTbl, (const void *)1);
  Check(RkgVidMcCtxBound(&N2.CtxTbl, (const void *)1, NULL) == 0u, "release without a slot does nothing");
  Bad = 0u;
  for (I = 0u; I < RKG_VID_MC_CTX_CAP; I++) {
    Bad += (RkgVidMcCtxBind(&N2.CtxTbl, (const void *)(uintptr_t)(2u + I), 1u) == 0u) ? 1u : 0u;
  }
  Bad += (RkgVidMcCtxBind(&N2.CtxTbl, (const void *)99, 0u) != 0u) ? 1u : 0u;
  RkgVidMcCtxRelease(&N2.CtxTbl, (const void *)2);
  Bad += (RkgVidMcCtxBind(&N2.CtxTbl, (const void *)99, 0u) == 0u) ? 1u : 0u;
  Check(Bad == 0u, "full table: %u slots bind, the next bind is refused, a freed slot is reused",
        (uint32_t)RKG_VID_MC_CTX_CAP);

  // 14. 绑定表满时的链表回退（RkgVidMcOrderBound，内核 vidMcOrderFindCtx 的同一判定）：按提交次序找本上下文的
  //     第一项，它的引擎序就是绑定
  RkgVidMcOrderInit(&N.Ord);
  (void)RkgVidMcOrderReg(&N.Ord, 1u, 5u, 1u);
  (void)RkgVidMcOrderReg(&N.Ord, 2u, 6u, 0u);
  (void)RkgVidMcOrderReg(&N.Ord, 3u, 5u, 1u);
  E1 = 9u;
  E2 = 9u;
  E3 = 9u;
  Check(RkgVidMcOrderBound(&N.Ord, 5u, &E1) == 1u && E1 == 1u &&
        RkgVidMcOrderBound(&N.Ord, 6u, &E2) == 1u && E2 == 0u &&
        RkgVidMcOrderBound(&N.Ord, 7u, &E3) == 0u,
        "list fallback: ctx 5 -> engine %u (first entry wins), ctx 6 -> engine %u, ctx 7 -> not found (%u %u %u)",
        E1, E2, E1, E2, E3);

  // 15. 场景 1 经绑定表驱动：分派与调度模型相同（A、B 交替 0、1、0、1），上报 1、2、3、4，计数一致；
  //     全部上报之后两个上下文的绑定都归零（内核里槽已清，下一次提交按深度重选）
  McNode2Init(&N2);
  E1 = McSubmit2(&N2, 1u, 1u, Both);
  E2 = McSubmit2(&N2, 2u, 2u, Both);
  E3 = McSubmit2(&N2, 3u, 1u, Both);
  E4 = McSubmit2(&N2, 4u, 2u, Both);
  Check(E1 == 0u && E2 == 1u && E3 == 0u && E4 == 1u,
        "S1 via the binding table: assign %u %u %u %u (contexts 1 and 2 alternate)", E1, E2, E3, E4);
  McFinish2(&N2, 1u, RKG_VID_MC_ST_DONE);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);
  McFinish2(&N2, 1u, RKG_VID_MC_ST_DONE);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);
  Check(N2.Base.Rn == 4u && N2.Base.Rf[0] == 1u && N2.Base.Rf[1] == 2u && N2.Base.Rf[2] == 3u && N2.Base.Rf[3] == 4u &&
        N2.Base.Cnt.PairStart == 3u && N2.Base.Cnt.OrderHeld == 2u && N2.Base.Cnt.OrderHeldMax == 1u &&
        N2.Base.Cnt.NodeInflightMax == 4u &&
        RkgVidMcCtxBound(&N2.CtxTbl, (const void *)1, NULL) == 0u &&
        RkgVidMcCtxBound(&N2.CtxTbl, (const void *)2, NULL) == 0u,
        "S1 via the binding table: report 1 2 3 4, pair %u held %u (max %u) inflight max %u, both contexts released",
        N2.Base.Cnt.PairStart, N2.Base.Cnt.OrderHeld, N2.Base.Cnt.OrderHeldMax, N2.Base.Cnt.NodeInflightMax);

  // 16. 场景 3 经绑定表驱动：上下文 1 的作业 1 判故障等复位，上下文 2 完成 2、3；故障作业标定之后
  //     1（故障）、2、3 按提交次序上报
  McNode2Init(&N2);
  (void)McSubmit2(&N2, 1u, 1u, Both);
  (void)McSubmit2(&N2, 2u, 2u, Both);
  (void)McSubmit2(&N2, 3u, 2u, Both);
  N2.Base.Frozen[0] = 1u;
  McFinish2(&N2, 1u, RKG_VID_MC_ST_DONE);
  McFinish2(&N2, 1u, RKG_VID_MC_ST_DONE);
  Check(N2.Base.Rn == 0u && N2.Base.Cnt.OrderHeld == 2u && N2.Base.Cnt.OrderHeldMax == 2u &&
        RkgVidMcCtxBound(&N2.CtxTbl, (const void *)1, &E1) == 1u && E1 == 0u,
        "S3 via the binding table: fences 2 and 3 held behind the faulted fence 1 (held %u, max %u), context 1 still "
        "bound to engine %u", N2.Base.Cnt.OrderHeld, N2.Base.Cnt.OrderHeldMax, E1);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_FAULT);
  Check(N2.Base.Rn == 3u && N2.Base.Rf[0] == 1u && N2.Base.Rs[0] == RKG_VID_MC_ST_FAULT &&
        N2.Base.Rf[1] == 2u && N2.Base.Rs[1] == RKG_VID_MC_ST_DONE && N2.Base.Rf[2] == 3u &&
        RkgVidMcCtxBound(&N2.CtxTbl, (const void *)1, NULL) == 0u,
        "S3 via the binding table: report 1 (fault), 2, 3 in submit order; the faulted context is released");

  // 17. 场景 5 经绑定表驱动：上下文 3 在途归零（上报移出）后重新选引擎，第 4 个作业回引擎 0
  McNode2Init(&N2);
  E1 = McSubmit2(&N2, 1u, 1u, Both);
  E2 = McSubmit2(&N2, 2u, 2u, Both);
  E3 = McSubmit2(&N2, 3u, 3u, Both);
  Check(E1 == 0u && E2 == 1u && E3 == 0u, "S5 via the binding table: assign %u %u %u (ctx 3 takes the depth tie)", E1, E2, E3);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);
  E4 = McSubmit2(&N2, 4u, 3u, Both);
  Check(E4 == 0u, "S5 via the binding table: ctx 3's next job goes to engine %u again (its held job keeps the binding, "
        "and the depth (0,1) picks 0 too)", E4);
  McFinish2(&N2, 1u, RKG_VID_MC_ST_DONE);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);
  Check(N2.Base.Rn == 4u && N2.Base.Rf[0] == 1u && N2.Base.Rf[1] == 2u && N2.Base.Rf[2] == 3u && N2.Base.Rf[3] == 4u,
        "S5 via the binding table: report 1 2 3 4 in submit order");

  // 18. 同一上下文连续提交与另一上下文的一个作业（绑定表驱动的单测表）：前者全在同一引擎（在途绑定），两个引擎从不同时
  //     执行同一上下文的作业——模型里同一引擎的队首串行执行，绑定表保证分派不换引擎
  McNode2Init(&N2);
  E1 = McSubmit2(&N2, 1u, 1u, Both);
  E2 = McSubmit2(&N2, 2u, 1u, Both);
  E3 = McSubmit2(&N2, 3u, 1u, Both);
  E4 = McSubmit2(&N2, 4u, 2u, Both);
  Check(E1 == 0u && E2 == 0u && E3 == 0u && E4 == 1u,
        "three jobs of ctx 1 all on engine %u %u %u, ctx 2's job on engine %u (depth (3,0))", E1, E2, E3, E4);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);
  Check(N2.Base.Run[0] == 2u && N2.Base.Run[1] == 4u,
        "engine 0 runs fence %u (ctx 1) while engine 1 runs fence %u (ctx 2): the two engines never run the same "
        "context at the same time", N2.Base.Run[0], N2.Base.Run[1]);

  // 19. 按节点的抢占应答（RkgVidMcPreemptRequest / JobEnd，内核 vidMcSubmit 之外按节点记的请求）：一个引擎在执行
  //     时不记立即应答也不应答；最后一个空闲的引擎在作业结束时应答一次；两个队列都空时收到请求立即应答，载荷的
  //     最后完成值是节点当时的最后上报值。板上现场：最后上报值 1874707（与用例 10 同一现场）
  memset(&Pr, 0, sizeof(Pr));
  Pr.Last = 1874707u;
  Pr.Busy[0] = 1u;                                   /* 引擎 0 执行中、引擎 1 空闲 */
  Check(RkgVidMcPreemptRequest(&Pr, 1874776u, 0u, &E1) == 0u && Pr.Ask == 1u && Pr.Fence == 1874776u,
        "preempt while engine 0 runs: recorded on the node (ask %u, fence %u), not answered", Pr.Ask, Pr.Fence);
  Check(RkgVidMcPreemptJobEnd(&Pr) == 0u, "engine 1's idle check does not answer while engine 0 still runs");
  Pr.Busy[0] = 0u;
  E1 = RkgVidMcPreemptJobEnd(&Pr);
  Check(E1 == 1874776u && Pr.Ask == 0u && Pr.Fence == 0u,
        "the last idle engine answers once with the request's fence %u (payload's last completed is the node's %u)",
        E1, Pr.Last);
  Check(RkgVidMcPreemptJobEnd(&Pr) == 0u, "the request is cleared: a second job end does not answer again");
  memset(&Pr, 0, sizeof(Pr));
  Pr.Last = 1874707u;
  E1 = 0u;
  Check(RkgVidMcPreemptRequest(&Pr, 1874776u, 1u, &E1) == 1u && E1 == 1874707u && Pr.Ask == 0u,
        "both queues empty: answered at once (last completed %u), nothing recorded", E1);
  memset(&Pr, 0, sizeof(Pr));
  Pr.Busy[1] = 1u;
  Check(RkgVidMcPreemptRequest(&Pr, 5u, 0u, NULL) == 0u && RkgVidMcPreemptJobEnd(&Pr) == 0u && Pr.Busy[1] == 1u,
        "engine 1 executing (engine 0 idle): recorded, not answered until engine 1 goes idle");

  // 20. 页错误上报的推迟判定（RkgVidMcPfReady，内核 vidPfReport 的推迟与 vidJobFinishMc 的补报查点用同一判据）：
  //     肇事栅栏号高于节点最后上报值 → 推迟；不高于（含相等与改报）→ 可以报。板上现场：最后上报值 1874707
  Check(RkgVidMcPfReady(1874775u, 1874707u) == 0u && RkgVidMcPfReady(1874707u, 1874707u) == 1u &&
        RkgVidMcPfReady(1874700u, 1874707u) == 1u && RkgVidMcPfReady(42u, 0u) == 0u,
        "pf ready: fence above the last reported %u -> deferred (wait for its completion), equal or below -> ready "
        "(as-is or raised), nothing reported yet -> deferred too", 1874707u);

  // 21. 推迟上报的取出判定（RkgVidPfTakeVerdict，内核 vidPfReport 在节点的上报表锁内一次判完"有没有现场"与"能不能
  //     取"）：没有现场 → 不取；两引擎节点且肇事栅栏号还高于最后上报值 → 推迟（待上报位保持 1，由完成路径补报）；
  //     其余可以取。栅栏号是第 20 项同一组开发板实测值（最后上报 1874707，肇事 1874775 与 1874707）
  Check(RkgVidPfTakeVerdict(1u, 1u, 1874775u, 1874707u) == RKG_VID_PFT_DEFER,
        "two engines, faulted fence 1874775 above the last reported 1874707: deferred (the scene stays)");
  Check(RkgVidPfTakeVerdict(1u, 1u, 1874707u, 1874707u) == RKG_VID_PFT_TAKE,
        "two engines, faulted fence equal to the last reported 1874707: taken");
  Check(RkgVidPfTakeVerdict(1u, 1u, 1874700u, 1874707u) == RKG_VID_PFT_TAKE,
        "two engines, faulted fence 1874700 below the last reported 1874707: taken (reported as the last value)");
  Check(RkgVidPfTakeVerdict(1u, 1u, 42u, 0u) == RKG_VID_PFT_DEFER,
        "two engines, nothing reported yet (last 0): fence 42 is deferred as well");
  Check(RkgVidPfTakeVerdict(0u, 1u, 1874707u, 1874707u) == RKG_VID_PFT_NONE,
        "no scene pending: nothing to take (the read value is 0 whatever the fences are)");
  Check(RkgVidPfTakeVerdict(1u, 0u, 1874775u, 1874707u) == RKG_VID_PFT_TAKE,
        "one-engine node: taken at once, the fences are not consulted");

  // 22. ISR 的故障现场先到先留（RkgVidMmuIsrKeepScene，video_hw.c 的 RkgVidMmuIsrGroup 用它决定写不写
  //     PAGE_FAULT_ADDR 与 STATUS）：待处理位里已经有页错误位时保留第一次的那一份，之后的认领只清源与并位。
  //     输入取页错误测试用例表的四种 INT_STATUS（页错误 1、总线读错误 2、两者 3、没有 0）；开发板实测的故障地址
  //     0x004BF000 与 STATUS 0x0000001A（空闲 0x00000018 加页错误的 bit1）
  {
    uint32_t Pend;
    uint32_t Ist;
    uint32_t Iova = 0x004BF000u;
    uint32_t Status = 0x0000001Au;

    for (Pend = 0u; Pend < 4u; Pend++) {
      for (Ist = 1u; Ist < 4u; Ist++) {
        Check(RkgVidMmuIsrKeepScene(Pend, Ist) == (((Pend & RKG_VID_MMU_INT_PAGE) != 0u) ? 1u : 0u),
              "pending bits 0x%x, INT_STATUS 0x%x: %s", Pend, Ist,
              ((Pend & RKG_VID_MMU_INT_PAGE) != 0u) ? "the first scene is kept" : "the readback is written");
      }
    }
    /* 模拟的 ISR 两步：先以页错误写入这对值，再以总线读错误、地址 0x00500000 走一次，地址与状态都不变 */
    if (RkgVidMmuIsrKeepScene(0u, RKG_VID_MMU_INT_PAGE) == 0u) {
      Iova = 0x004BF000u;
      Status = 0x0000001Au;
    }
    if (RkgVidMmuIsrKeepScene(RKG_VID_MMU_INT_PAGE, RKG_VID_MMU_INT_BUS) == 0u) {
      Iova = 0x00500000u;
      Status = 0x00000018u;
    }
    Check(Iova == 0x004BF000u && Status == 0x0000001Au,
          "a second claim (bus error, address 0x00500000) does not overwrite the first scene: addr 0x%08x status 0x%08x",
          Iova, Status);
  }

  // 23. 复位完成行的页错误计数（RkgVidRstPfCounts，内核 vidRecoverRun 按本单元实有的 IOMMU 组数读）：计数按组定长，
  //     只有一组的九个引擎的计数数组只有 [种类] 三格，按两组读会越过数组末尾。用 malloc 恰好分配三格与六格各走一遍
  {
    uint32_t *One = (uint32_t *)malloc(3u * sizeof(uint32_t));
    uint32_t *Two = (uint32_t *)malloc(6u * sizeof(uint32_t));
    uint32_t  Out[RKG_VID_MMU_GROUPS][2];
    uint32_t  K;

    Check(One != NULL && Two != NULL, "two count arrays allocated (3 and 6 entries)");
    if (One != NULL && Two != NULL) {
      One[0] = 7u;
      One[1] = 9u;
      One[2] = 11u;
      RkgVidRstPfCounts(One, 1u, Out);
      Check(Out[0][0] == 7u && Out[0][1] == 9u && Out[1][0] == 0u && Out[1][1] == 0u,
            "one group: page fault read/write %u/%u, the missing group is 0/0 (three entries read)", Out[0][0], Out[0][1]);
      for (K = 0u; K < 6u; K++) {
        Two[K] = K + 1u;
      }
      RkgVidRstPfCounts(Two, 2u, Out);
      Check(Out[0][0] == 1u && Out[0][1] == 2u && Out[1][0] == 4u && Out[1][1] == 5u,
            "two groups: page fault read/write %u/%u and %u/%u (per group, not adjacent entries)",
            Out[0][0], Out[0][1], Out[1][0], Out[1][1]);
    }
    free(One);
    free(Two);
  }

  // ---- 两核的超时、错误、页错误、系统要求的节点复位与清队列 --------------------------------------------
  // 内核路径（vidRecoverRun、RkgVidRecoverEngine、vidJobPurgeRun、RkgDxgkQueryEngineStatus）不链接进主机单测；新增的
  //   的判定写成 video_calc.h 的纯函数，这里是它们与它们的输入口径的用例。除标注"板上"的栅栏号与 StallMs 外，深度与
  //   在途数是驱动内部的计数，取设想值

  // 24. 系统要求的节点复位要动哪些引擎（RkgVidMcNodeResetEngines，内核 RkgVidRecoverEngine 的两引擎分支）：节点 1 的
  //     集合 {vdec0, vdec1} → 两个引擎，按引擎号小的先；单引擎集合与空集合（节点表还没发布、节点 0）→ 只有调用者给的
  //     主引擎；调用者给的是第二引擎时同样按引擎号排（主引擎在前）
  Qr[0] = 0xFFFFFFFFu;
  Qr[1] = 0xFFFFFFFFu;
  Check(RkgVidMcNodeResetEngines((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1), RKG_VID_ENGINE_VDEC0, Qr) == 2u &&
        Qr[0] == RKG_VID_ENGINE_VDEC0 && Qr[1] == RKG_VID_ENGINE_VDEC1,
        "node 1 with VideoDec1: reset engines %u and %u (lower engine first)", Qr[0], Qr[1]);
  Check(RkgVidMcNodeResetEngines(1u << RKG_VID_ENGINE_AV1, RKG_VID_ENGINE_AV1, Qr) == 1u && Qr[0] == RKG_VID_ENGINE_AV1,
        "AV1 node (one engine): reset engine %u only", Qr[0]);
  Check(RkgVidMcNodeResetEngines(0u, RKG_VID_ENGINE_VDEC0, Qr) == 1u && Qr[0] == RKG_VID_ENGINE_VDEC0,
        "empty set (node table not published): the caller's primary engine %u only", Qr[0]);
  Check(RkgVidMcNodeResetEngines((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1),
                                 RKG_VID_ENGINE_VDEC1, Qr) == 2u && Qr[0] == RKG_VID_ENGINE_VDEC0 &&
        Qr[1] == RKG_VID_ENGINE_VDEC1,
        "the caller passed the second engine: still engine %u then engine %u (primary first)", Qr[0], Qr[1]);

  // 25. LastAbortedFenceId 的取法（RkgVidMcAbortFence）：两个引擎最后中止的栅栏号与节点最后上报完成值的最大。区间
  //     规则 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md:88-96]：
  //     LastAbortedFenceId 不小于最后完成值、不大于最后提交值时系统才继续复位恢复，否则蓝屏 0x119（子类型 0xA）。
  //     板上栅栏号 1874707（最后上报值）、1874774、1874775（节点 1 同一轮提交的两个作业）
  Check(RkgVidMcAbortFence(1874774u, 1874775u, 1874707u) == 1874775u,
        "both engines aborted a job: the larger fence 1874775 wins over 1874774 and the last reported 1874707");
  // 引擎 0 的作业 1874774 超时触发节点复位，引擎 1 的 1874775 在超时之前已经完成、暂存在表里：复位先报 1874774
  // （中止）、紧接着报 1874775（暂存的完成），驱动推进的最后完成值在返回之前已经是 1874775（完成通知是同步例程处理
  // 的）。只取被中止的作业中最大的一个会回 1874774，小于最后完成值 → 0x119；取最大值回 1874775，在区间内
  Check(RkgVidMcAbortFence(1874774u, 0u, 1874775u) == 1874775u &&
        RkgVidMcAbortInRange(1874774u, 1874775u, 1874775u) == 0u &&
        RkgVidMcAbortInRange(1874775u, 1874775u, 1874775u) == 1u,
        "aborted 1874774 with a held completion 1874775 reported in the same reset: return 1874775 (1874774 alone is "
        "below the last completed and is rejected)");
  Check(RkgVidMcAbortFence(0u, 0u, 1874707u) == 1874707u,
        "nothing aborted (unit not running, queue empty): the node's last completed fence 1874707");
  // 边界：等于最后完成值与最后提交值都在区间内；两端之外都不在
  Check(RkgVidMcAbortInRange(0u, 0u, 0u) == 1u && RkgVidMcAbortInRange(3u, 3u, 7u) == 1u &&
        RkgVidMcAbortInRange(7u, 3u, 7u) == 1u && RkgVidMcAbortInRange(2u, 3u, 7u) == 0u &&
        RkgVidMcAbortInRange(8u, 3u, 7u) == 0u,
        "range: 0 in [0,0], 3 in [3,7], 7 in [3,7]; 2 below [3,7] and 8 above it are out");
  // 栅栏号回绕：最大按 (int32_t)(A - B) > 0 取，中止号 0 不参与。旧的无符号比较会选回绕前的大数（第一例回 0xFFFFFFF0，
  //   在 [10, 12] 之外 → 0x119），或丢掉回绕后真实中止的小数（第二例回 0xFFFFFFFE）
  Check(RkgVidMcAbortFence(0xFFFFFFF0u, 0u, 10u) == 10u && RkgVidMcAbortInRange(10u, 10u, 12u) == 1u &&
        RkgVidMcAbortInRange(0xFFFFFFF0u, 10u, 12u) == 0u,
        "wrapped: an abort number from before the wrap (0xFFFFFFF0) is older than the last reported 10: return 10");
  Check(RkgVidMcAbortFence(11u, 0u, 0xFFFFFFFEu) == 11u && RkgVidMcAbortInRange(11u, 0xFFFFFFFEu, 12u) == 1u,
        "wrapped: the aborted 11 comes after the last reported 0xFFFFFFFE: return 11");
  Check(RkgVidMcAbortFence(0xFFFFFFFFu, 1u, 0xFFFFFFFDu) == 1u && RkgVidMcAbortInRange(1u, 0xFFFFFFFDu, 1u) == 1u,
        "wrapped across the two engines: 0xFFFFFFFF then 1; the later one (1) wins");
  Check(RkgVidMcAbortFence(7u, 0u, 0u) == 7u && RkgVidMcAbortFence(0u, 0u, 0x80000005u) == 0x80000005u,
        "nothing reported yet: the abort number; nothing aborted: the last reported value, whatever its size");

  // 26. QueryEngineStatus 的节点回答（RkgVidMcNodeQuery 与 RkgVidEngineStatus）：节点的任一引擎复位中 → 不响应；
  //     StallMs 取两个引擎执行中作业的较大者。板上取值：2 秒预算下的 2000 ms 与一个 300 ms 的队首
  Qr[0] = 0u;
  Qr[1] = 0u;
  Qs[0] = 2000u;
  Qs[1] = 300u;
  Qreset = RkgVidMcNodeQuery(Qr, Qs, &Qstall);
  Check(Qreset == 0u && Qstall == 2000u, "both engines running, no reset: responsive (reset %u), stall %u ms (the "
        "larger of 2000 and 300)", Qreset, Qstall);
  Qr[1] = 1u;                                    /* 引擎 1（第二引擎）复位中 */
  Qs[0] = 0u;
  Qs[1] = 300u;
  Qreset = RkgVidMcNodeQuery(Qr, Qs, &Qstall);
  (void)RkgVidEngineStatus(1u, 1u, Qstall, Qreset, &EngSt);
  Check(Qreset == 1u && Qstall == 300u && EngSt.Responsive == 0u,
        "the second engine resets: the node reports not responsive (reset %u, stall %u ms), even though the primary "
        "engine's queue is empty", Qreset, Qstall);
  Qr[0] = 1u;
  Qr[1] = 0u;
  Qs[0] = 0u;
  Qs[1] = 2000u;
  Qreset = RkgVidMcNodeQuery(Qr, Qs, &Qstall);
  Check(Qreset == 1u && Qstall == 2000u, "the primary engine resets while the second runs: not responsive, stall "
        "%u ms", Qstall);
  Qr[0] = 0u;
  Qr[1] = 0u;
  Qs[0] = 0u;
  Qs[1] = 0u;
  Qreset = RkgVidMcNodeQuery(Qr, Qs, &Qstall);
  Check(Qreset == 0u && Qstall == 0u, "single-engine node (second entry 0) keeps the starting values: responsive, "
        "stall 0");

  // 27. 一个引擎复位期间与第二引擎失效之后的分派（RkgVidMcPick 的 Usable 入参，vidMcUsableOf 的口径）：在途为 0 的
  //     上下文进可用的主引擎，即使主引擎的队列更深；两个引擎都不可用 → 没有可用的引擎（起始路径按"引擎不可用"
  //     处理）
  {
    const uint32_t Deep[2]  = { 4u, 0u };
    const uint32_t Prim[2]  = { 1u, 0u };
    const uint32_t NoEng[2] = { 0u, 0u };

    Check(RkgVidMcPick(0u, 0u, Deep, Prim) == 0u && RkgVidMcPick(0u, 0u, Deep, NoEng) == 2u &&
          RkgVidMcPick(1u, 1u, NoEng, Prim) == 1u,
          "engine 1 resetting (not usable, depth 0) while engine 0 is usable (depth 4): a new context goes to engine "
          "0; both unusable -> none; a context already bound to engine 1 keeps it");
  }

  // 28. 两引擎：引擎 1 的作业 6 超时（复位），引擎 0 的作业 5 随后完成；引擎 1 复位期间新提交（在途为 0 的上下文）
  //     进引擎 0。上报次序按提交次序。模型用绑定表驱动（内核的 vidJobFinishMc 同一判定）
  McNode2Init(&N2);
  E1 = McSubmit2(&N2, 5u, 1u, Both);
  E2 = McSubmit2(&N2, 6u, 2u, Both);
  Check(E1 == 0u && E2 == 1u, "fence 5 on engine %u, fence 6 on engine %u", E1, E2);
  N2.Base.Frozen[1] = 1u;                        /* 引擎 1 的复位：不再启动队首 */
  McFinish2(&N2, 1u, RKG_VID_MC_ST_TIMEOUT);     /* 6 超时；表头 5 还在执行 → 暂存 */
  Check(N2.Base.Rn == 0u && RkgVidMcOrderTake(&N2.Base.Ord) == 0u,
        "fence 6 timed out while fence 5 still runs: nothing reportable yet (%u reported)", N2.Base.Rn);
  E3 = McSubmit2(&N2, 7u, 3u, Only0);            /* 引擎 1 复位中：新上下文只能进引擎 0 */
  Check(E3 == 0u, "a new context submitted while engine 1 resets goes to engine %u (engine 1's depth is 0, engine "
        "0's is 1: the usable set decides)", E3);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);        /* 5 完成 → 报 5、6 */
  Check(N2.Base.Rn == 2u && N2.Base.Rf[0] == 5u && N2.Base.Rs[0] == RKG_VID_MC_ST_DONE &&
        N2.Base.Rf[1] == 6u && N2.Base.Rs[1] == RKG_VID_MC_ST_TIMEOUT,
        "fence 5 done: report 5 (done) then 6 (timeout) in submit order");
  McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);        /* 7 在引擎 0 上启动，完成后报出 */
  Check(N2.Base.Rn == 3u && N2.Base.Rf[2] == 7u, "fence 7 reports after its own completion (%u reported)", N2.Base.Rn);

  // 29. 系统要求的节点复位：两个引擎各有一个执行中作业（栅栏 5、6），表里另有等待的 7。节点复位把两个引擎的作业
  //     都中止并按提交次序上报（5、6、7）；引擎 0 的最后中止是 5、引擎 1 的最后中止是 7（6、7 都在它那一次复位里），
  //     最后上报值 7。区间假设快照为 [4, 7]：7 在区间内
  McNode2Init(&N2);
  E1 = McSubmit2(&N2, 5u, 1u, Both);
  E2 = McSubmit2(&N2, 6u, 2u, Both);
  E3 = McSubmit2(&N2, 7u, 2u, Both);             /* 上下文 2 仍在途：7 排在引擎 1 的 6 之后 */
  Check(E1 == 0u && E2 == 1u && E3 == 1u && N2.Base.Depth[1] == 2u,
        "fence 5 on engine %u; fences 6 and 7 both on engine %u (context 2's in-flight job keeps the binding), "
        "depth %u", E1, E2, N2.Base.Depth[1]);
  McFinish2(&N2, 1u, RKG_VID_MC_ST_TIMEOUT);     /* 引擎 1 的复位：6 中止（7 随后在它上面启动） */
  Check(N2.Base.Rn == 0u && N2.Base.Cnt.OrderHeld == 1u,
        "engine 1's reset aborts fence 6 behind fence 5: held %u", N2.Base.Cnt.OrderHeld);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_TIMEOUT);     /* 引擎 0 的复位：5 中止 → 报 5、6 */
  Check(N2.Base.Rn == 2u && N2.Base.Rf[0] == 5u && N2.Base.Rf[1] == 6u, "both engines reset: report 5 then 6");
  McFinish2(&N2, 1u, RKG_VID_MC_ST_FAIL);        /* 引擎 1 的复位也中止了 7 */
  Check(N2.Base.Rn == 3u && N2.Base.Rf[2] == 7u && N2.Base.Rs[2] == RKG_VID_MC_ST_FAIL,
        "fence 7 reports as failed: 5, 6, 7 in submit order");
  Check(RkgVidMcAbortFence(5u, 7u, N2.Base.Rf[2]) == 7u && RkgVidMcAbortInRange(7u, 4u, 7u) == 1u,
        "LastAbortedFenceId 7 = the larger of both engines' last aborted fences and the node's last reported 7, "
        "inside the snapshot range 4..7 (no 0x119)");

  // 30. 节点复位时被中止的作业之后还有暂存的完成（同一场景的另一支，也是取最大值而不是"被中止者最大"的理由）：
  //     引擎 0 的 5 超时，引擎 1 的 6 已在超时之前完成、暂存在表里；复位先报 5（中止）再报 6（暂存）。驱动推进的
  //     最后完成值是 6，所以 LastAbortedFenceId 必须是 6：回 5 小于最后完成值，系统判 0x119
  McNode2Init(&N2);
  E1 = McSubmit2(&N2, 5u, 1u, Both);
  E2 = McSubmit2(&N2, 6u, 2u, Both);
  McFinish2(&N2, 1u, RKG_VID_MC_ST_DONE);        /* 6 完成，暂存（5 在跑） */
  Check(E1 == 0u && E2 == 1u && N2.Base.Rn == 0u && N2.Base.Cnt.OrderHeld == 1u,
        "fence 6 completed before the timeout and is held (nothing reported, held %u)", N2.Base.Cnt.OrderHeld);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_TIMEOUT);     /* 节点复位：5 中止 → 报 5、6 */
  Check(N2.Base.Rn == 2u && N2.Base.Rf[0] == 5u && N2.Base.Rs[0] == RKG_VID_MC_ST_TIMEOUT &&
        N2.Base.Rf[1] == 6u && N2.Base.Rs[1] == RKG_VID_MC_ST_DONE,
        "the reset reports the aborted 5 then the held 6: the node's last completed becomes 6");
  Check(RkgVidMcAbortFence(5u, 0u, N2.Base.Rf[1]) == 6u && RkgVidMcAbortInRange(6u, 6u, 6u) == 1u &&
        RkgVidMcAbortInRange(5u, 6u, 6u) == 0u,
        "LastAbortedFenceId 6 (not the aborted-max 5: 5 is below the last completed 6 and would bugcheck 0x119)");

  // 31. 清队列的补报段（RkgVidPurgeReports，内核 vidJobPurgeRun 的 Report 计数）：每个引擎的队列各判各的，只有从
  //     队首起连续属于本次清理的那一段补报，遇到别的进程的作业即停。归属键是进程 VM 的 RKG_VM.Seq（板上实测进程号
  //     0x2678 与 0x26E0 在宿主上同为 vmmem，按进程号认不出，序号取设想值 2、3）；栅栏号取板上 1874707 一组
  {
    static const struct { uint64_t Seq; uint32_t Fence; } Q0[3] = { { 2ull, 1874707u }, { 3ull, 1874774u },
                                                                    { 2ull, 1874775u } };
    static const struct { uint64_t Seq; uint32_t Fence; } Q1[2] = { { 2ull, 1874776u }, { 3ull, 1874777u } };
    uint32_t Rep0 = 0u;
    uint32_t Rep1 = 0u;
    uint32_t RepAll = 0u;
    uint32_t Keep = 0u;
    uint32_t Ix;

    for (Ix = 0u; Ix < 3u; Ix++) {
      uint32_t In = RkgVidJobInPurge(0u, Q0[Ix].Seq, 2ull);

      Rep0 += RkgVidPurgeReports(In, Keep);
      if (In == 0u) {
        Keep = 1u;
      }
      RepAll += RkgVidJobInPurge(1u, Q0[Ix].Seq, 2ull);
    }
    for (Ix = 0u; Ix < 2u; Ix++) {
      uint32_t In = RkgVidJobInPurge(0u, Q1[Ix].Seq, 2ull);

      Rep1 += RkgVidPurgeReports(In, (Ix == 0u) ? 0u : 1u);
    }
    Check(Rep0 == 1u && Rep1 == 1u && RepAll == 3u,
          "process destroy on two engines: engine 0 reports its head segment only (1 of 3, the rest of that process "
          "is behind another process's job), engine 1 reports 1 of 2; a full queue purge reports all 3 (%u %u %u)",
          Rep0, Rep1, RepAll);
  }

  // 32. 第二引擎失效（复位失败，vidEngMarkBroken → Usable 为 0）：之后的提交全进主引擎；在途作业已经在失效的引擎上
  //     的上下文，在它们按失败上报之后自然换到主引擎（分派的绑定与场景 4/5 的同一判据）
  McNode2Init(&N2);
  E1 = McSubmit2(&N2, 1u, 1u, Both);
  E2 = McSubmit2(&N2, 2u, 2u, Both);
  Check(E1 == 0u && E2 == 1u, "before the failure: engine %u then engine %u", E1, E2);
  McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);
  McFinish2(&N2, 1u, RKG_VID_MC_ST_DONE);        /* 两个作业都报出：两个上下文的绑定归零 */
  E3 = McSubmit2(&N2, 3u, 3u, Only0);
  E4 = McSubmit2(&N2, 4u, 1u, Only0);
  Check(E3 == 0u && E4 == 0u, "after the second engine is broken: new submissions go to the primary engine (%u %u)",
        E3, E4);

  // 33. "等复位"的两个值都挡启动（RkgVidJobStartCheck 按非 0 判）：2 = 下电或整卡复位的整队清留在队列上的标记
  //     （重新上电之后可以放开），1 = 错误位、超时、页错误与进程销毁留下的（必须等复位）；值 2 与 1 同等挡启动，
  //     0 才放行。物理地址取用例 9 的同一假值
  Check(RkgVidJobStartCheck(1u, 0u, 2u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_BLOCKED &&
        RkgVidJobStartCheck(1u, 0u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_OK,
        "blocked value 2 (left by a power-off or whole-adapter-reset purge) blocks the start exactly like 1; only 0 "
        "lets the job start");

  // 34. 开发板次序的重现（0x119 子类型 1 的现场，全部取值是开发板实测）：节点 1 的两引擎是 vdec0 与 vdec1。坏帧
  //     上下文 2 的作业 104 在 vdec1 页错误、复位完成（复位清队列按失败报出 104）；新上下文 3 提交 177（启动）与
  //     178（排队，绑定在 vdec1）；177 判超时（0x380 的 bit5，26.7 ms）→ 报出 177；同一刻节点上还挂着一个抢占请求
  //     （AskFence = 1），两个引擎就此全空闲，抢占应答（DMA_PREEMPTED，PreemptionFenceId = 1）——系统把栅栏号
  //     不小于 1、还没有报出完成的提交（178）撤回，等重提交（重提交会得到新的、更大的栅栏号，板上即 179）。
  //     复位工作项随后清队列：178 已被撤回，不报完成、摘出上报表直接释放。断言：上报序列是 104（fail）、177
  //     （timeout），不含 178；上下文 3 的绑定归零；撤回区间是 [1, 178]
  McNode2Init(&N2);
  E1 = McSubmit2(&N2, 104u, 2u, Only1);            /* 坏帧上下文：vdec0 排着别的上下文的作业，分派进 vdec1 */
  N2.Base.Frozen[1] = 1u;                          /* 页错误：作业留在队首等复位，不启动下一个 */
  N2.Base.Run[1] = 0u;
  N2.Base.Depth[1] -= 1u;                          /* 引擎的队首出队（留在上报表里等复位清掉） */
  RkgVidMcOrderMark(&N2.Base.Ord, 104u, RKG_VID_MC_ST_FAIL);
  McReport2(&N2);                                  /* 复位完成：清队列把 104 按失败补报 */
  N2.Base.Frozen[1] = 0u;                          /* 复位完成：放开 */
  E2 = McSubmit2(&N2, 177u, 3u, Only1);            /* 新上下文的恢复帧：进 vdec1 */
  E3 = McSubmit2(&N2, 178u, 3u, Only1);            /* 绑定 vdec1：178 排队（177 在执行） */
  Check(E1 == 1u && E2 == 1u && E3 == 1u && N2.Base.Run[1] == 177u,
        "T74 order: fences 104, 177 and 178 all go to engine 1 (the other context keeps engine 0 busy), 177 running",
        E1, E2, E3);
  McFinish2(&N2, 1u, RKG_VID_MC_ST_TIMEOUT);       /* 177 判超时：报出 177（表头之前只有 104，已报） */
  N2.Base.Frozen[1] = 1u;                          /* 判超时置"等复位"：178 不再启动 */
  McPreempt(&N2.Base, 1u);                         /* 两引擎全空闲：应答挂着的抢占（AskFence = 1），撤回 178 */
  RkgVidMcOrderMark(&N2.Base.Ord, 178u, RKG_VID_MC_ST_FAIL);   /* 复位工作项清队列：按失败补报的标记 */
  McReport2(&N2);                                  /* 178 已被撤回：不报完成，摘出释放 */
  Check(N2.Base.Rn == 2u && N2.Base.Rf[0] == 104u && N2.Base.Rs[0] == RKG_VID_MC_ST_FAIL &&
        N2.Base.Rf[1] == 177u && N2.Base.Rs[1] == RKG_VID_MC_ST_TIMEOUT,
        "T74 order: the recovery reports 104 (fail) then 177 (timeout); the withdrawn fence 178 is not reported "
        "(%u reports, last fence %u)", N2.Base.Rn, N2.Base.Rf[N2.Base.Rn - 1u]);
  Check(N2.Base.PreFirst == 1u && N2.Base.PreLast == 178u,
        "the answered preemption fence %u withdraws up to the node's highest outstanding fence %u",
        N2.Base.PreFirst, N2.Base.PreLast);
  Check(RkgVidMcOrderTake(&N2.Base.Ord) == 0u &&
        RkgVidMcCtxBound(&N2.CtxTbl, (const void *)3, NULL) == 0u,
        "the withdrawn fence 178 leaves the order table (nothing reportable left) and releases context 3");
  Check(RkgVidMcPreemptFence(178u, 1u, 178u) == 1u &&
        RkgVidMcPreemptFence(179u, 1u, 178u) == 0u &&
        RkgVidMcPreemptFence(0u, 1u, 178u) == 0u &&
        RkgVidMcPreemptFence(42u, RKG_VID_MC_PREEMPT_NONE, 41u) == 0u &&
        RkgVidMcPreemptFence(5u, 6u, 5u) == 0u,
        "preempt fence: 178 in [1,178]; the resubmitted 179 and the fence 0 below are outside; no answer yet "
        "withdraws nothing; an empty range (last = first - 1) withdraws nothing");

  // 35. 运行时电源与两核分派：节点上电前后哪些引擎可以接作业（RkgVidMcUsable 的电源三项，vidMcUsableOf 的口径；
  //     上电期间的扣住是 video_rtpm.c 的 RkgVidRtpmNodeUp 第 1 段）。
  //     开发板实测（VideoRtpm = 2，vdecprobe -mcore 的一轮，节点从 F1 上电）：节点在 F1 时上下文 A 交了两个作业；节点
  //     上电时 vdec0 的上电链在 611.687141 完成，vdec1 的在 611.712761 完成；其间上下文 B 的第一个作业（611.687620，
  //     A 的两个已报出）与 A 在途归零之后的下一个作业（611.688106，B 的作业 5 正在 vdec0 上执行，vdec0 深度 1、vdec1
  //     深度 0）先后到达。只看"在运行"的判法在这一刻把两个上下文都分到 vdec0 并按在途数绑定，整轮 69 个作业都在 vdec0
  {
    const uint32_t Dep10[2] = { 1u, 0u };
    uint32_t       Now[2];
    uint32_t       Old[2];
    uint32_t       UpU[2];
    uint32_t       F1U[2];
    uint32_t       RunU[2];
    uint32_t       NoV1[2];

    // (a) 开发板那一刻的电源状态："vdec0 已在运行、vdec1 正在上电"（不在运行、RtpmOff 1）
    Now[0] = RkgVidMcUsable(1u, 0u, 0u, 0u, 0u);
    Now[1] = RkgVidMcUsable(0u, 1u, 0u, 0u, 0u);
    Old[0] = RkgVidMcUsable(1u, 0u, 0u, 0u, 0u);           // 对照：电源三项只看"在运行"（RtpmOff、RtpmHold 按 0 传）
    Old[1] = RkgVidMcUsable(0u, 0u, 0u, 0u, 0u);
    Check(Now[0] == 1u && Now[1] == 1u && RkgVidMcPick(0u, 0u, Dep10, Now) == 1u &&
          Old[1] == 0u && RkgVidMcPick(0u, 0u, Dep10, Old) == 0u,
          "board state (vdec0 running, vdec1 powering on): both engines usable, the context with no job in flight goes "
          "to vdec1 (depth 1 vs 0); the running-only reading picks vdec0 as on the board");

    // (b) 新的上电第 1 段：vdec0 的链已完成（在运行、RtpmOff 1、RtpmHold 1）、vdec1 的链还在执行（不在运行、RtpmOff 1、
    //     RtpmHold 1）：两个都可选，两个都不启动（受理判定 HOLD 与 OPEN）
    UpU[0] = RkgVidMcUsable(1u, 1u, 1u, 0u, 0u);
    UpU[1] = RkgVidMcUsable(0u, 1u, 1u, 0u, 0u);
    Check(UpU[0] == 1u && UpU[1] == 1u && RkgVidRtpmAccept(1u, 1u, 1u) == RKG_VID_RTPM_ACC_HOLD &&
          RkgVidRtpmAccept(0u, 1u, 1u) == RKG_VID_RTPM_ACC_OPEN,
          "power-on phase 1 (vdec0 chain done, vdec1 chain running, both held): both usable, neither starts a job");

    // (c) 节点在 F1（两个都不在运行、RtpmOff 1）与两个都在运行：两个都可选
    F1U[0] = RkgVidMcUsable(0u, 1u, 0u, 0u, 0u);
    F1U[1] = RkgVidMcUsable(0u, 1u, 0u, 0u, 0u);
    RunU[0] = RkgVidMcUsable(1u, 0u, 0u, 0u, 0u);
    RunU[1] = RkgVidMcUsable(1u, 0u, 0u, 0u, 0u);
    Check(F1U[0] == 1u && F1U[1] == 1u && RunU[0] == 1u && RunU[1] == 1u &&
          RkgVidMcPick(0u, 0u, Dep10, F1U) == 1u && RkgVidMcPick(0u, 0u, Dep10, RunU) == 1u,
          "node in F1 and both engines running: both usable, the new context goes to the shallower vdec1");

    // (d) vdec1 没有上电（上电链失败或从未上电：三项都为 0）、或由运行时电源关着但已失效、复位待处理：不可选
    NoV1[0] = RkgVidMcUsable(1u, 0u, 0u, 0u, 0u);
    NoV1[1] = RkgVidMcUsable(0u, 0u, 0u, 0u, 0u);
    Check(NoV1[1] == 0u && RkgVidMcPick(0u, 0u, Dep10, NoV1) == 0u &&
          RkgVidMcUsable(0u, 1u, 0u, 1u, 0u) == 0u && RkgVidMcUsable(0u, 1u, 0u, 0u, 1u) == 0u,
          "vdec1 never powered on: not usable, the new context stays on vdec0; powered off by runtime power but "
          "broken or reset-pending: not usable");

    // (e) 整轮：节点在 F1 时 A 交 1、2，B 交 3；上电期间 B 交 4。两个引擎在第 2 段一起放开（Frozen 模拟 RtpmHold
    //     与 RtpmOff：作业入队、不启动），vdec0 启动 A 的 1，vdec1 启动 B 的 3 时 vdec0 正在执行：PairStart 计 1；
    //     随后按提交次序上报 1、2、3、4
    McNode2Init(&N2);
    N2.Base.Frozen[0] = 1u;
    N2.Base.Frozen[1] = 1u;
    E1 = McSubmit2(&N2, 1u, 1u, F1U);
    E2 = McSubmit2(&N2, 2u, 1u, F1U);
    E3 = McSubmit2(&N2, 3u, 2u, F1U);
    E4 = McSubmit2(&N2, 4u, 2u, UpU);
    Check(E1 == 0u && E2 == 0u && E3 == 1u && E4 == 1u && N2.Base.Run[0] == 0u && N2.Base.Run[1] == 0u,
          "F1 and power-on: A's 1, 2 on vdec0 (engines %u %u), B's 3, 4 on vdec1 (engines %u %u), nothing started",
          E1, E2, E3, E4);
    N2.Base.Frozen[0] = 0u;                          /* 第 2 段：全部单元上电之后逐个引擎放开 */
    N2.Base.Frozen[1] = 0u;
    McPump(&N2.Base);
    Check(N2.Base.Run[0] == 1u && N2.Base.Run[1] == 3u && N2.Base.Cnt.PairStart == 1u,
          "after power-on both engines start together (vdec0 runs %u, vdec1 runs %u): pair start %u",
          N2.Base.Run[0], N2.Base.Run[1], N2.Base.Cnt.PairStart);
    McFinish2(&N2, 1u, RKG_VID_MC_ST_DONE);
    McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);
    McFinish2(&N2, 0u, RKG_VID_MC_ST_DONE);
    McFinish2(&N2, 1u, RKG_VID_MC_ST_DONE);
    Check(N2.Base.Rn == 4u && N2.Base.Rf[0] == 1u && N2.Base.Rf[1] == 2u && N2.Base.Rf[2] == 3u &&
          N2.Base.Rf[3] == 4u,
          "reports stay in submit order 1, 2, 3, 4 (%u reports)", N2.Base.Rn);
  }
}

// =====================================================================================================================
// VID-ENG-JOB preempt：视频节点的抢占应答与队列推进（video_calc.h 的 RkgVidPreemptPlan；实体在 vdec.c 的
//   vidJobPump 与 vid_mcore.c 的 vidJobAnswerPreempt、vidMcPreemptTry、RkgVidPreempt）。
//   场景用一个最小的模型：系统一侧记"已提交、未完成"的栅栏号，DMA_PREEMPTED 撤回最后完成值之后的全部提交并以新的
//   栅栏号重新提交；驱动一侧是单引擎节点的队列。系统一侧收到不在"已提交、未完成"里的栅栏号即判 0x119（子类型 1）。
//   真实输入（开发板实测）：抢占栅栏号 7，应答时最后完成 2295，蓝屏参数 Arg2 = 0x8F8（2296）。
// =====================================================================================================================

#define VPP_MAX  16u

typedef struct _VPP_SYS {
  uint32_t Pending[VPP_MAX];     // 已提交、未完成（按提交次序）
  uint32_t NPending;
  uint32_t Withdrawn[VPP_MAX];   // DMA_PREEMPTED 撤回、等重新提交的
  uint32_t NWithdrawn;
  uint32_t LastCompleted;
  uint32_t NextFence;
  uint32_t Bad;                  // 判 0x119 的次数
  uint32_t BadFence;             // 第一次判 0x119 的栅栏号
  uint32_t Reported[VPP_MAX];    // 报出的完成（按上报次序）
  uint32_t NReported;
} VPP_SYS;

typedef struct _VPP_DRV {
  uint32_t Queue[VPP_MAX];       // 队首在 [0]；Busy 为 1 时队首正在执行
  uint32_t NQueue;
  uint32_t Busy;
  uint32_t Ask;
  uint32_t Dropped;              // 应答时摘下、不报完成的作业数（累计）
  uint32_t Answers;
  uint32_t OldOrder;             // 1 = 按改前的次序：推队列不看请求，应答不摘下未开始的作业
} VPP_DRV;

static uint32_t
VppSubmit (VPP_SYS *S, VPP_DRV *D)
{
  uint32_t F = S->NextFence++;

  S->Pending[S->NPending++] = F;
  D->Queue[D->NQueue++] = F;
  return F;
}

// 系统收到 DMA_COMPLETED：栅栏号必须在"已提交、未完成"里，且比最后完成值大
static void
VppSysComplete (VPP_SYS *S, uint32_t F)
{
  uint32_t I;
  uint32_t K = 0u;
  uint32_t Found = 0u;

  S->Reported[S->NReported++] = F;
  for (I = 0u; I < S->NPending; I++) {
    if (S->Pending[I] == F) {
      Found = 1u;
    }
  }
  if ((Found == 0u) || (F <= S->LastCompleted)) {
    if (S->Bad == 0u) {
      S->BadFence = F;
    }
    S->Bad++;
    return;
  }
  for (I = 0u; I < S->NPending; I++) {
    if (S->Pending[I] > F) {
      S->Pending[K++] = S->Pending[I];
    }
  }
  S->NPending = K;
  S->LastCompleted = F;
}

// 系统收到 DMA_PREEMPTED：最后完成值之后的提交全部撤回
static void
VppSysPreempted (VPP_SYS *S)
{
  uint32_t I;

  for (I = 0u; I < S->NPending; I++) {
    S->Withdrawn[S->NWithdrawn++] = S->Pending[I];
  }
  S->NPending = 0u;
}

// 驱动判一次应答（vidJobAnswerPreempt 的单引擎节点）
static void
VppAnswer (VPP_SYS *S, VPP_DRV *D)
{
  RKG_VID_PRE_PLAN P;

  (void)RkgVidPreemptPlan(D->Ask, D->Busy, 0u, (D->Busy != 0u) ? (D->NQueue - 1u) : D->NQueue, &P);
  if (P.Answer == 0u) {
    return;
  }
  D->Ask = 0u;
  D->Answers++;
  if (D->OldOrder == 0u) {
    D->Dropped += P.Drop;
    D->NQueue = 0u;
  }
  VppSysPreempted(S);
}

// 驱动推队列（vidJobPump）：有请求时不启动
static void
VppPump (VPP_SYS *S, VPP_DRV *D)
{
  RKG_VID_PRE_PLAN P;

  if ((D->Ask != 0u) && (D->OldOrder == 0u)) {
    VppAnswer(S, D);
    return;
  }
  (void)RkgVidPreemptPlan((D->OldOrder != 0u) ? 0u : D->Ask, D->Busy, 0u, D->NQueue, &P);
  if ((P.Start != 0u) && (D->Busy == 0u) && (D->NQueue != 0u)) {
    D->Busy = 1u;
  }
}

// 队首作业结束（DPC）：报完成、判应答、推队列
static void
VppFinish (VPP_SYS *S, VPP_DRV *D)
{
  uint32_t F = D->Queue[0];
  uint32_t I;

  for (I = 1u; I < D->NQueue; I++) {
    D->Queue[I - 1u] = D->Queue[I];
  }
  D->NQueue--;
  D->Busy = 0u;
  VppSysComplete(S, F);
  VppAnswer(S, D);
  VppPump(S, D);
}

// 按开发板次序跑一遍：A 在执行时收到请求 → A 结束 → 应答 → 系统以新栅栏号重提交被撤回的 → 全部做完
static void
VppBoardRun (VPP_SYS *S, VPP_DRV *D, uint32_t OldOrder)
{
  uint32_t I;
  uint32_t Guard;

  memset(S, 0, sizeof(*S));
  memset(D, 0, sizeof(*D));
  D->OldOrder = OldOrder;
  S->LastCompleted = 2294u;                        // 开发板实测：应答之前的完成值递增到 2295
  S->NextFence = 2295u;
  (void)VppSubmit(S, D);                           // A = 2295
  (void)VppSubmit(S, D);                           // B = 2296（蓝屏 Arg2 = 0x8F8）
  (void)VppSubmit(S, D);                           // C = 2297
  VppPump(S, D);                                   // A 开始执行
  D->Ask = 1u;                                     // 抢占栅栏号 7：A 在执行，等它结束
  VppAnswer(S, D);
  VppFinish(S, D);                                 // A 结束：报 2295，应答
  for (I = 0u; I < S->NWithdrawn; I++) {           // 系统以新栅栏号重新提交被撤回的
    uint32_t F = S->NextFence++;

    S->Pending[S->NPending++] = F;
    D->Queue[D->NQueue++] = F;
  }
  S->NWithdrawn = 0u;
  VppPump(S, D);
  for (Guard = 0u; (D->NQueue != 0u) && (Guard < VPP_MAX); Guard++) {
    if (D->Busy == 0u) {
      VppPump(S, D);
    }
    VppFinish(S, D);
  }
}

void
TestVidPreemptPlan (void)
{
  static const struct {
    uint32_t Ask, Busy, Wait, NotStarted;
    uint32_t Act, Start, Answer, Drop;
    const char *Why;
  } Case[] = {
    { 0u, 0u, 0u, 3u, RKG_VID_PRE_START,  1u, 0u, 0u, "no request: start the head, no answer" },
    { 1u, 1u, 0u, 3u, RKG_VID_PRE_WAIT,   0u, 0u, 0u, "request, a job in flight: no start, no answer (it ends first)" },
    { 1u, 0u, 1u, 3u, RKG_VID_PRE_WAIT,   0u, 0u, 0u, "request, waiting for the reset with 3 queued: no start, no answer" },
    { 1u, 0u, 0u, 3u, RKG_VID_PRE_ANSWER, 0u, 1u, 3u, "request, idle: answer now and drop the 3 jobs not started" },
    { 1u, 0u, 0u, 0u, RKG_VID_PRE_ANSWER, 0u, 1u, 0u, "request, idle, empty queue: answer now, drop 0" },
    { 1u, 0u, 1u, 0u, RKG_VID_PRE_ANSWER, 0u, 1u, 0u,
      "request, waiting for the reset but nothing left to report: answer now (waiting would stall to the system timeout)" },
    { 1u, 1u, 1u, 3u, RKG_VID_PRE_WAIT,   0u, 0u, 0u,
      "board 15272: the faulted job stays at the head (still in flight) while the engine waits for its reset: wait" },
    { 0u, 1u, 1u, 3u, RKG_VID_PRE_START,  1u, 0u, 0u, "no request: the plan does not block (the start checks decide)" },
    { 1u, 0u, 0u, 0xFFFFFFFFu, RKG_VID_PRE_ANSWER, 0u, 1u, 0xFFFFFFFFu, "the drop count is passed through unchanged" },
  };
  RKG_VID_PRE_PLAN P;
  VPP_SYS          S;
  VPP_DRV          D;
  uint32_t         I;
  uint32_t         Bad = 0u;
  uint32_t         Mono = 1u;

  Section("VID-ENG-JOB preempt");

  // 1. 逐值表（前五行是规定取值，其余是边界与开发板实测的现场）
  for (I = 0u; I < (uint32_t)(sizeof(Case) / sizeof(Case[0])); I++) {
    uint32_t Ok;

    memset(&P, 0xCC, sizeof(P));
    Ok = (RkgVidPreemptPlan(Case[I].Ask, Case[I].Busy, Case[I].Wait, Case[I].NotStarted, &P) == Case[I].Act &&
          P.Act == Case[I].Act && P.Start == Case[I].Start && P.Answer == Case[I].Answer &&
          P.Drop == Case[I].Drop) ? 1u : 0u;
    if (Ok == 0u) {
      Bad++;
      printf("    FAIL case %u: act %u start %u answer %u drop %u\n", I, P.Act, P.Start, P.Answer, P.Drop);
    }
    Check(Ok != 0u, "%s", Case[I].Why);
  }
  Check(Bad == 0u, "all %u rows of the table match", (uint32_t)(sizeof(Case) / sizeof(Case[0])));
  Check(RkgVidPreemptPlan(1u, 0u, 0u, 2u, NULL) == RKG_VID_PRE_ANSWER, "no out parameter: the same verdict");
  Check(RKG_VID_PRE_START != RKG_VID_PRE_WAIT && RKG_VID_PRE_WAIT != RKG_VID_PRE_ANSWER &&
        RKG_VID_PRE_START != RKG_VID_PRE_ANSWER, "the three verdicts are distinct");

  // 2. 按开发板次序：改前的次序（应答之后照常启动 B）在模型里报出被撤回的 2296，与蓝屏参数相同
  VppBoardRun(&S, &D, 1u);
  Check(S.Bad != 0u && S.BadFence == 0x8F8u,
        "board order, old behaviour: after DMA_PREEMPTED (last completed 2295) the queued 2296 is started and reported; "
        "the system no longer has it (0x119 subtype 1, Arg2 = 0x%X)", S.BadFence);

  // 3. 改后：A 结束 → 应答（最后完成 2295）、B、C 摘下 → 系统以新栅栏号重提交 B'、C' → 依次完成
  VppBoardRun(&S, &D, 0u);
  for (I = 1u; I < S.NReported; I++) {
    if (S.Reported[I] <= S.Reported[I - 1u]) {
      Mono = 0u;
    }
  }
  Check(S.Bad == 0u && D.Answers == 1u && D.Dropped == 2u,
        "board order, new behaviour: one answer, 2 jobs not yet started (2296, 2297) dropped, no invalid fence");
  Check(S.NReported == 3u && S.Reported[0] == 2295u && S.Reported[1] == 2298u && S.Reported[2] == 2299u && Mono != 0u,
        "reported in order 2295, 2298, 2299: every fence once, increasing; 2296 and 2297 never reported");
  Check(S.NPending == 0u && S.LastCompleted == 2299u && D.NQueue == 0u && D.Busy == 0u,
        "afterwards the system has nothing pending and the queue is empty");
}

// VID-PLAT-RTPM comp：运行时电源的组件表、开关换算、动作判定、空闲判定、F 状态与 GUID（header-only video_rtpm_calc.h）
// =====================================================================================================================
// 组件表的十行组合：开关 0、1、2 与 3（非法），节点组合为没有视频节点、仅 vdec0、vdec0 + AV1（开发板实测的
// `vdec: jobs: nodes 2`）、三个、全部五个、仅编码核 0、vdec0 + rkjpegd。名字、GUID 的 16 字节、F 状态与空闲的取值、
// 动作判定的十四行与空闲判定的五行都取自 docs\video\platform\runtime-power\reference.md 的取值表。

// GUID 的前三段按小端读（GUID 在内存里的布局：前三段小端，后八字节原序）
uint32_t
RtpmLe16 (const uint8_t *B)
{
  return (uint32_t)B[0] | ((uint32_t)B[1] << 8);
}

uint32_t
RtpmLe32 (const uint8_t *B)
{
  return (uint32_t)B[0] | ((uint32_t)B[1] << 8) | ((uint32_t)B[2] << 16) | ((uint32_t)B[3] << 24);
}

// 组件表的一行：开关、九个主引擎的"已上电"位（bit0 vdec0、bit1 AV1、bit2 编码核 0、bit3 VDPU121、bit4 rkjpegd、
//   bit5～8 VEPU121 四核）、期望的组件数与报告的组件数、期望的组件名（前 WantComps 项有效）
typedef struct _RTPM_ROW {
  uint32_t    Mode;
  uint32_t    Mask;
  uint32_t    WantComps;
  uint32_t    WantReported;
  const char *Text[RKG_VID_RTPM_COMP_MAX];
} RTPM_ROW;

// 动作判定的一行
typedef struct _RTPM_PLAN_ROW {
  uint32_t Cur;
  uint32_t Want;
  uint32_t QueueEmpty;
  uint32_t Inflight;
  uint32_t ResetPending;
  uint32_t Tdr;
  uint32_t Stopping;
  uint32_t Act;
} RTPM_PLAN_ROW;

// 组件 GUID 的一行：名字编号、前三段、后八字节、组件名
typedef struct _RTPM_GUID_ROW {
  uint32_t    Name;
  uint32_t    D1;
  uint32_t    D2;
  uint32_t    D3;
  uint8_t     Rest[8];
  const char *Text;
} RTPM_GUID_ROW;

void
TestVidRtpmComp (void)
{
  static const uint32_t RtEng[10] = { RKG_VID_ENGINE_VDEC0, RKG_VID_ENGINE_AV1, RKG_VID_ENGINE_VENC0,
                                      RKG_VID_ENGINE_VDPU121, RKG_VID_ENGINE_JPEGD,
                                      RKG_VID_ENGINE_JPEGE0, RKG_VID_ENGINE_JPEGE1, RKG_VID_ENGINE_JPEGE2,
                                      RKG_VID_ENGINE_JPEGE3, RKG_VID_ENGINE_RGA3_0 };
  static const RTPM_ROW Rows[] = {
    { 0u, 0x07u, 0u, 0u, { NULL } },
    { 1u, 0x00u, 0u, 0u, { NULL } },
    { 1u, 0x01u, 2u, 2u, { "GPU CSF", "VDPU381" } },
    { 1u, 0x03u, 3u, 3u, { "GPU CSF", "VDPU381", "VDPU981" } },
    { 1u, 0x07u, 4u, 4u, { "GPU CSF", "VDPU381", "VDPU981", "VEPU580" } },
    { 1u, 0x1Fu, 6u, 6u, { "GPU CSF", "VDPU381", "VDPU981", "VEPU580", "VDPU121", "RKJPEGD" } },
    { 1u, 0x04u, 2u, 2u, { "GPU CSF", "VEPU580" } },
    { 1u, 0x11u, 3u, 3u, { "GPU CSF", "VDPU381", "RKJPEGD" } },
    { 2u, 0x07u, 4u, 0u, { "GPU CSF", "VDPU381", "VDPU981", "VEPU580" } },
    { 3u, 0x07u, 0u, 0u, { NULL } },
    { 1u, 0x1FFu, 10u, 10u, { "GPU CSF", "VDPU381", "VDPU981", "VEPU580", "VDPU121", "RKJPEGD", "VEPU121-0",
                              "VEPU121-1", "VEPU121-2", "VEPU121-3" } },
    { 1u, 0x1E0u, 5u, 5u, { "GPU CSF", "VEPU121-0", "VEPU121-1", "VEPU121-2", "VEPU121-3" } },
    { 1u, 0x67u, 6u, 6u, { "GPU CSF", "VDPU381", "VDPU981", "VEPU580", "VEPU121-0", "VEPU121-1" } },
    { 1u, 0x3FFu, 11u, 11u, { "GPU CSF", "VDPU381", "VDPU981", "VEPU580", "VDPU121", "RKJPEGD", "VEPU121-0",
                              "VEPU121-1", "VEPU121-2", "VEPU121-3", "RGA3" } },
    { 1u, 0x200u, 2u, 2u, { "GPU CSF", "RGA3" } },
    { 1u, 0x100u, 2u, 2u, { "GPU CSF", "VEPU121-3" } },
  };
  static const RTPM_PLAN_ROW Plan[] = {
    { 0u, 1u, 1u, 0u, 0u, 0u, 0u, RKG_VID_RTPM_ACT_DOWN },
    { 0u, 1u, 0u, 0u, 0u, 0u, 0u, RKG_VID_RTPM_ACT_REFUSE_BUSY },
    { 0u, 1u, 1u, 1u, 0u, 0u, 0u, RKG_VID_RTPM_ACT_REFUSE_BUSY },
    { 0u, 1u, 1u, 0u, 1u, 0u, 0u, RKG_VID_RTPM_ACT_REFUSE_RESET },
    { 0u, 1u, 0u, 1u, 1u, 0u, 0u, RKG_VID_RTPM_ACT_REFUSE_RESET },
    { 0u, 1u, 1u, 0u, 0u, 1u, 0u, RKG_VID_RTPM_ACT_REFUSE_TDR },
    { 0u, 1u, 1u, 0u, 1u, 1u, 0u, RKG_VID_RTPM_ACT_REFUSE_TDR },
    { 1u, 1u, 1u, 0u, 0u, 0u, 0u, RKG_VID_RTPM_ACT_NONE },
    { 1u, 0u, 1u, 0u, 0u, 0u, 0u, RKG_VID_RTPM_ACT_UP },
    { 1u, 0u, 0u, 0u, 0u, 0u, 0u, RKG_VID_RTPM_ACT_UP },
    { 1u, 0u, 0u, 0u, 0u, 1u, 0u, RKG_VID_RTPM_ACT_DEFER_TDR },
    { 0u, 0u, 0u, 1u, 1u, 1u, 0u, RKG_VID_RTPM_ACT_NONE },
    { 1u, 0u, 0u, 0u, 0u, 0u, 1u, RKG_VID_RTPM_ACT_SKIP_STOPPING },
    { 0u, 1u, 1u, 0u, 0u, 0u, 1u, RKG_VID_RTPM_ACT_SKIP_STOPPING },
  };
  static const RTPM_GUID_ROW Guids[] = {
    { RKG_VID_RTPM_NAME_3D,      0xa4ba68b9u, 0x52f1u, 0x530au, { 0xae, 0x1f, 0xc6, 0xcf, 0xe5, 0xc7, 0xc8, 0x2d },
      "GPU CSF" },
    { RKG_VID_NODE_NAME_VDPU381, 0x104853f9u, 0xfafbu, 0x50f1u, { 0xa6, 0x6a, 0xc9, 0xee, 0xcc, 0x1d, 0x9e, 0x68 },
      "VDPU381" },
    { RKG_VID_NODE_NAME_VDPU981, 0x9c4fe286u, 0x74beu, 0x5e16u, { 0x9d, 0x9a, 0xec, 0x10, 0x2a, 0x69, 0xc0, 0xfc },
      "VDPU981" },
    { RKG_VID_NODE_NAME_VEPU580, 0xc69692dcu, 0x5ea9u, 0x53cdu, { 0xb4, 0x59, 0x9c, 0xb6, 0x32, 0xfb, 0x29, 0xd6 },
      "VEPU580" },
    { RKG_VID_NODE_NAME_VDPU121, 0x1a963e44u, 0x43b3u, 0x51d6u, { 0x80, 0x3f, 0x12, 0xe2, 0x34, 0x62, 0x9b, 0x90 },
      "VDPU121" },
    { RKG_VID_NODE_NAME_RKJPEGD, 0xf3645942u, 0x1684u, 0x51c3u, { 0xab, 0xd3, 0x08, 0x5a, 0x0b, 0x8b, 0x5d, 0x1c },
      "RKJPEGD" },
    { RKG_VID_NODE_NAME_VEPU121_0, 0x732725fdu, 0xb203u, 0x5859u, { 0x9c, 0x03, 0x35, 0x66, 0xb0, 0xa3, 0x74, 0x8c },
      "VEPU121-0" },
    { RKG_VID_NODE_NAME_VEPU121_1, 0xf6712699u, 0xf141u, 0x5a7eu, { 0x9d, 0xa4, 0xe8, 0xff, 0x5f, 0x31, 0x82, 0xaf },
      "VEPU121-1" },
    { RKG_VID_NODE_NAME_VEPU121_2, 0x2d9d2f02u, 0x318fu, 0x5059u, { 0xb1, 0xcf, 0xb3, 0xe9, 0x62, 0xa6, 0xd7, 0xf2 },
      "VEPU121-2" },
    { RKG_VID_NODE_NAME_VEPU121_3, 0x589b645du, 0x9113u, 0x5bc0u, { 0xbe, 0x6c, 0x49, 0xf1, 0x4f, 0x41, 0xc5, 0x19 },
      "VEPU121-3" },
    { RKG_VID_NODE_NAME_RGA3, 0x67a3b3f6u, 0xaebcu, 0x528eu, { 0x82, 0xfc, 0x5e, 0x8e, 0xa2, 0x64, 0xea, 0x47 },
      "RGA3" },
    { RKG_VID_NODE_NAME_IEP2, 0x2eb914c4u, 0x57e3u, 0x5094u, { 0x81, 0xe9, 0x97, 0x7c, 0xb0, 0xdf, 0xf3, 0x17 },
      "IEP2" },
  };
  RKG_VID_NODE_TABLE  Tab;
  RKG_VID_RTPM_COMP   Comp[RKG_VID_RTPM_COMP_MAX];
  RKG_VID_RTPM_FSTATE Fs;
  const RKG_VID_RTPM_GUID *G;
  const RTPM_ROW     *Row;
  uint32_t            Up[RKG_VID_ENGINE_SLOTS];
  uint32_t            Comps;
  uint32_t            Reported;
  uint32_t            Mode;
  uint32_t            Act;
  uint32_t            Reason;
  uint32_t            I;
  uint32_t            J;
  int                 Ok;

  Section("VID-PLAT-RTPM comp");

  // 1. 组件表：开关与节点组合的十行。组件 0 是节点 0（状态数 1、标志 0、没有引擎），其后每个视频节点一个组件
  //    （状态数 2、标志 0x6），组件 k 的节点序是 k、主引擎与名字取自节点表第 k 项；开关为 2 时表照建、报告 0，
  //    开关为 0 与 3 时一个组件都不建
  Check(RKG_VID_RTPM_COMP_MAX == 16u && RKG_VID_NODE_COUNT_MAX <= RKG_VID_RTPM_COMP_MAX,
        "the component table holds %u entries, covering node 0 and every video node (node count limit %u)",
        RKG_VID_RTPM_COMP_MAX, RKG_VID_NODE_COUNT_MAX);
  for (I = 0u; I < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); I++) {
    Row = &Rows[I];
    for (J = 0u; J < RKG_VID_ENGINE_SLOTS; J++) {
      Up[J] = 0u;
    }
    for (J = 0u; J < 10u; J++) {
      if ((Row->Mask & (1u << J)) != 0u) {
        Up[RtEng[J]] = 1u;
      }
    }
    (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
    Comps = RkgVidRtpmCompBuild(Row->Mode, &Tab, &Reported, Comp);
    Ok = (Comps == Row->WantComps && Reported == Row->WantReported &&
          RkgVidRtpmCapsOn(Reported) == ((Row->WantReported != 0u) ? 1u : 0u)) ? 1 : 0;
    for (J = 0u; J < Comps && Ok != 0; J++) {
      if (Comp[J].Node != J) {
        Ok = 0;
        break;
      }
      if (J == 0u) {
        if (Comp[J].StateCount != 1u || Comp[J].Flags != 0u || Comp[J].EngIx != RKG_VID_ENGINE_COUNT) {
          Ok = 0;
          break;
        }
      } else {
        if (Comp[J].StateCount != 2u || Comp[J].Flags != RKG_VID_RTPM_VIDEO_FLAGS) {
          Ok = 0;
          break;
        }
        if (Comp[J].Name != Tab.Node[J].Name || Comp[J].EngIx != Tab.Node[J].EngIx) {
          Ok = 0;
          break;
        }
      }
      if (Row->Text[J] == NULL || strcmp(RkgVidRtpmCompText(Comp[J].Name), Row->Text[J]) != 0) {
        Ok = 0;
        break;
      }
    }
    Check(Ok != 0, "mode %u, up engines 0x%02x (%u node(s)): %u component(s), %u reported, capability %u, names in "
          "node order", Row->Mode, Row->Mask, Tab.Count, Comps, Reported, RkgVidRtpmCapsOn(Reported));
  }

  // 2. 组件 0 与视频组件的状态数与标志：0 与 0x6；1 与 2
  for (J = 0u; J < RKG_VID_ENGINE_SLOTS; J++) {
    Up[J] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Comps = RkgVidRtpmCompBuild(1u, &Tab, &Reported, Comp);
  Check(Comps == 2u && Comp[0].Flags == 0u && Comp[0].StateCount == 1u &&
        Comp[1].Flags == (RKG_VID_RTPM_FLAG_DRIVER_COMPLETES | RKG_VID_RTPM_FLAG_F0_ON_DX) && Comp[1].Flags == 0x6u &&
        Comp[1].StateCount == 2u,
        "component 0: flags 0x%x, %u state(s); video components: flags 0x%x (DriverCompletesFStateTransition | "
        "TransitionTo_F0_OnDx), 2 states", Comp[0].Flags, Comp[0].StateCount, Comp[1].Flags);

  // 3. F 状态的取值：F0 为 (0, 0, 100000)，F1 为 (1980000, 1000000, 0)，其余状态序全 0
  RkgVidRtpmFState(RKG_VID_RTPM_F0, &Fs);
  Check(Fs.TransitionLatency == 0ull && Fs.ResidencyRequirement == 0ull &&
        Fs.NominalPower == RKG_VID_RTPM_F0_POWER_UW && Fs.NominalPower == 100000u,
        "F0: TransitionLatency %llu, ResidencyRequirement %llu, NominalPower %u uW", Fs.TransitionLatency,
        Fs.ResidencyRequirement, Fs.NominalPower);
  RkgVidRtpmFState(RKG_VID_RTPM_F1, &Fs);
  Check(Fs.TransitionLatency == 1980000ull && Fs.ResidencyRequirement == 1000000ull && Fs.NominalPower == 0u,
        "F1: TransitionLatency %llu (198 ms), ResidencyRequirement %llu (100 ms), NominalPower %u uW",
        Fs.TransitionLatency, Fs.ResidencyRequirement, Fs.NominalPower);
  RkgVidRtpmFState(2u, &Fs);
  Check(Fs.TransitionLatency == 0ull && Fs.ResidencyRequirement == 0ull && Fs.NominalPower == 0u,
        "an F-state beyond the two of a video component is all zero");
  Check(RKG_VID_RTPM_IDLE_MS == 100u && RKG_VID_RTPM_IDLE_DUE == -1000000ll,
        "the driver-managed idle time is %u ms (KeSetTimer due time %lld)", RKG_VID_RTPM_IDLE_MS, RKG_VID_RTPM_IDLE_DUE);

  // 4. 十二个组件的 GUID 与名字：前三段按小端读、后八字节逐字节比，名字按同一规则（四个 VEPU121
  //    核、RGA3 与 IEP2 的 GUID 是同一规则生成的 uuid5）；十二个 GUID 互不相同
  for (I = 0u; I < (uint32_t)(sizeof(Guids) / sizeof(Guids[0])); I++) {
    G = RkgVidRtpmCompGuid(Guids[I].Name);
    Check(RtpmLe32(G->B) == Guids[I].D1 && RtpmLe16(G->B + 4) == Guids[I].D2 && RtpmLe16(G->B + 6) == Guids[I].D3 &&
          memcmp(G->B + 8, Guids[I].Rest, 8) == 0 && strcmp(RkgVidRtpmCompText(Guids[I].Name), Guids[I].Text) == 0 &&
          strlen(Guids[I].Text) < 40u,
          "component \"%s\": GUID 0x%08x-0x%04x-0x%04x-%02x%02x%02x%02x%02x%02x%02x%02x, name %u characters",
          Guids[I].Text, Guids[I].D1, Guids[I].D2, Guids[I].D3, Guids[I].Rest[0], Guids[I].Rest[1], Guids[I].Rest[2],
          Guids[I].Rest[3], Guids[I].Rest[4], Guids[I].Rest[5], Guids[I].Rest[6], Guids[I].Rest[7],
          (uint32_t)strlen(Guids[I].Text));
  }
  Ok = 1;
  for (I = 0u; I < (uint32_t)(sizeof(Guids) / sizeof(Guids[0])); I++) {
    for (J = I + 1u; J < (uint32_t)(sizeof(Guids) / sizeof(Guids[0])); J++) {
      if (memcmp(RkgVidRtpmCompGuid(Guids[I].Name)->B, RkgVidRtpmCompGuid(Guids[J].Name)->B, 16) == 0) {
        Ok = 0;
      }
    }
  }
  Check(Ok != 0, "the twelve component GUIDs are pairwise different");
  {
    /* 最后一个节点名（IEP2）之后的编号没有名字：回全 0 与 "?"（名字编号跟随节点名走，IEP2 接入后最末的名字是 11） */
    const uint32_t          UnknownName = RKG_VID_NODE_NAME_IEP2 + 1u;
    const RKG_VID_RTPM_GUID *Unknown = RkgVidRtpmCompGuid(UnknownName);
    const RKG_VID_RTPM_GUID *Node3D = RkgVidRtpmCompGuid(RKG_VID_RTPM_NAME_3D);
    int AnySet = 0;

    for (I = 0u; I < 16u; I++) {
      if (Node3D->B[I] != 0u) {
        AnySet = 1;
      }
    }
    Ok = 1;
    for (I = 0u; I < 16u; I++) {
      if (Unknown->B[I] != 0u) {
        Ok = 0;                                  // 未知名字回全 0，节点 0 的 GUID 不为 0
      }
    }
    Check(Ok != 0 && AnySet != 0 && strcmp(RkgVidRtpmCompText(UnknownName), "?") == 0,
          "an unknown name answers \"?\" and the all-zero GUID; the node 0 GUID is not all zero");
  }

  // 5. 动作判定：十四行。停止中先于"已在目标状态"；要 F1 时整卡复位先于复位待处理、复位待处理先于忙；
  //    要 F0 时整卡复位只推迟
  for (I = 0u; I < (uint32_t)(sizeof(Plan) / sizeof(Plan[0])); I++) {
    Act = RkgVidRtpmPlan(Plan[I].Cur, Plan[I].Want, Plan[I].QueueEmpty, Plan[I].Inflight, Plan[I].ResetPending,
                         Plan[I].Tdr, Plan[I].Stopping);
    Check(Act == Plan[I].Act, "plan(cur %u, want %u, queue empty %u, inflight %u, reset %u, tdr %u, stopping %u) "
          "-> action %u", Plan[I].Cur, Plan[I].Want, Plan[I].QueueEmpty, Plan[I].Inflight, Plan[I].ResetPending,
          Plan[I].Tdr, Plan[I].Stopping, Act);
  }

  // 6. 空闲判定：五组。(2,0,1,0)=1，其余四组为 0；两引擎节点里一个引擎忙时不布置（由调用点把
  //    两个引擎的队列与在执行合成一个入参，本节核合成之后的判定）
  Check(RkgVidRtpmIdleArm(2u, 0u, 1u, 0u) == 1u && RkgVidRtpmIdleArm(2u, 0u, 0u, 0u) == 0u &&
        RkgVidRtpmIdleArm(2u, 0u, 1u, 1u) == 0u && RkgVidRtpmIdleArm(2u, 1u, 1u, 0u) == 0u &&
        RkgVidRtpmIdleArm(1u, 0u, 1u, 0u) == 0u,
        "idle arm(mode 2, F0, queue empty, nothing executing) is 1; a busy queue, a job executing, an already "
        "powered-down node and mode 1 all arm nothing");
  //    开关为 0（缺省）与 2 同属驱动自管：同样的空闲条件也布置，忙与已在 F1 时不布置
  Check(RkgVidRtpmIdleArm(0u, 0u, 1u, 0u) == 1u && RkgVidRtpmIdleArm(0u, 0u, 0u, 0u) == 0u &&
        RkgVidRtpmIdleArm(0u, 0u, 1u, 1u) == 0u && RkgVidRtpmIdleArm(0u, 1u, 1u, 0u) == 0u,
        "idle arm(mode 0, F0, queue empty, nothing executing) is 1 like mode 2; busy or already in F1 arms nothing");

  // 7. 开关换算：值 0、1、2、3、0xFFFFFFFF、值不存在、类型不是 REG_DWORD。非法取值与类型不符各写一行 W（去重位由
  //    调用点按 RKG_VID_RTPM_SW_BIT_* 置），值不存在按 0、不写日志
  Mode = 0xFFFFFFFFu;
  Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_OK, 0u, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_OFF && Reason == RKG_VID_RTPM_SW_NONE && Mode == 0u,
        "switch value 0: mode %u, no line", Mode);
  Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_OK, 1u, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_WDDM && Reason == RKG_VID_RTPM_SW_NONE, "switch value 1: mode %u (WDDM power "
        "components), no line", Mode);
  Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_OK, 2u, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_DRIVER && Reason == RKG_VID_RTPM_SW_NONE, "switch value 2: mode %u (driver "
        "managed), no line", Mode);
  Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_OK, 3u, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_OFF && Reason == RKG_VID_RTPM_SW_RANGE, "switch value 3: mode %u, one W line",
        Mode);
  Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_OK, 0xFFFFFFFFu, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_OFF && Reason == RKG_VID_RTPM_SW_RANGE, "switch value 0xFFFFFFFF: mode %u, the "
        "same W line", Mode);
  Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_ABSENT, 0u, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_OFF && Reason == RKG_VID_RTPM_SW_NONE, "the value does not exist: mode %u, no "
        "line", Mode);
  Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_TYPE, 1u, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_OFF && Reason == RKG_VID_RTPM_SW_TYPE, "the value is a REG_SZ (a REG_DWORD read "
        "answers a type mismatch): mode %u, one W line", Mode);

  // 7b. 带缺省值的开关换算（RkgVidRtpmModePlanDef，VideoRtpm 缺省为 RKG_VID_RTPM_DEFAULT_MODE = 2）：
  //     值不存在、类型不符与取值越界均落回缺省 2，显式 0/1/2 照原值收下；GpuRtpm 仍用缺省 0 不受影响。
  Check(RKG_VID_RTPM_DEFAULT_MODE == RKG_VID_RTPM_MODE_DRIVER, "VideoRtpm default mode is 2 (got %u)",
        RKG_VID_RTPM_DEFAULT_MODE);
  Reason = RkgVidRtpmModePlanDef(RKG_VID_RTPM_READ_ABSENT, 0u, RKG_VID_RTPM_DEFAULT_MODE, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_DRIVER && Reason == RKG_VID_RTPM_SW_NONE,
        "VideoRtpm absent: default mode %u (want 2), no line", Mode);
  Reason = RkgVidRtpmModePlanDef(RKG_VID_RTPM_READ_OK, 0u, RKG_VID_RTPM_DEFAULT_MODE, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_OFF && Reason == RKG_VID_RTPM_SW_NONE,
        "VideoRtpm explicit 0: mode %u (want 0), no line", Mode);
  Reason = RkgVidRtpmModePlanDef(RKG_VID_RTPM_READ_OK, 1u, RKG_VID_RTPM_DEFAULT_MODE, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_WDDM && Reason == RKG_VID_RTPM_SW_NONE,
        "VideoRtpm explicit 1: mode %u (want 1), no line", Mode);
  Reason = RkgVidRtpmModePlanDef(RKG_VID_RTPM_READ_OK, 2u, RKG_VID_RTPM_DEFAULT_MODE, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_DRIVER && Reason == RKG_VID_RTPM_SW_NONE,
        "VideoRtpm explicit 2: mode %u (want 2), no line", Mode);
  Reason = RkgVidRtpmModePlanDef(RKG_VID_RTPM_READ_OK, 3u, RKG_VID_RTPM_DEFAULT_MODE, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_DRIVER && Reason == RKG_VID_RTPM_SW_RANGE,
        "VideoRtpm value 3: fallback to default mode %u (want 2), one W line", Mode);
  Reason = RkgVidRtpmModePlanDef(RKG_VID_RTPM_READ_OK, 0xFFFFFFFFu, RKG_VID_RTPM_DEFAULT_MODE, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_DRIVER && Reason == RKG_VID_RTPM_SW_RANGE,
        "VideoRtpm value 0xFFFFFFFF: fallback to default mode %u (want 2), one W line", Mode);
  Reason = RkgVidRtpmModePlanDef(RKG_VID_RTPM_READ_TYPE, 0u, RKG_VID_RTPM_DEFAULT_MODE, &Mode);
  Check(Mode == RKG_VID_RTPM_MODE_DRIVER && Reason == RKG_VID_RTPM_SW_TYPE,
        "VideoRtpm bad type: fallback to default mode %u (want 2), one W line", Mode);

  // 8. 查询：节点表没有建（启动设备之前、停止设备之后）时组件数 0、能力位为假，与没有运行时电源时相同
  Reported = 0xFFFFFFFFu;
  Comps = RkgVidRtpmCompBuild(1u, NULL, &Reported, Comp);
  Check(Comps == 0u && Reported == 0u, "no node table: %u component(s), %u reported (the capability bit stays off)",
        Comps, Reported);
  for (J = 0u; J < RKG_VID_ENGINE_SLOTS; J++) {
    Up[J] = 0u;
  }
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Comps = RkgVidRtpmCompBuild(1u, &Tab, &Reported, Comp);
  Check(Tab.Count == 1u && Comps == 0u && Reported == 0u, "node 0 only (%u node): %u component(s), %u reported",
        Tab.Count, Comps, Reported);

  // 9. POWERCOMPONENTINFO 的入参：报告的组件数 3，组件序 0 与 2 收，3 与 0xFFFFFFFF 回参数错；入参长度 0 与 3 回
  //    参数错（这一入参在开发板上没有收到过，按 UINT 的边界值各输一遍）
  Check(RkgVidRtpmPcCheck(4u, 0u, 3u) == RKG_VID_RTPM_PC_OK && RkgVidRtpmPcCheck(4u, 2u, 3u) == RKG_VID_RTPM_PC_OK &&
        RkgVidRtpmPcCheck(4u, 3u, 3u) == RKG_VID_RTPM_PC_BAD_INDEX &&
        RkgVidRtpmPcCheck(4u, 0xFFFFFFFFu, 3u) == RKG_VID_RTPM_PC_BAD_INDEX &&
        RkgVidRtpmPcCheck(0u, 0u, 3u) == RKG_VID_RTPM_PC_BAD_INPUT &&
        RkgVidRtpmPcCheck(3u, 0u, 3u) == RKG_VID_RTPM_PC_BAD_INPUT,
        "POWERCOMPONENTINFO indices 0 and 2 of 3 are accepted; index 3, 0xFFFFFFFF, a 0-byte and a 3-byte input are "
        "refused");
}

// =====================================================================================================================
// VID-PLAT-RTPM node（运行时电源的节点切换：节点内引擎的次序、一次提交的受理、切换期间的清队列；header-only
//   video_rtpm_calc.h，video_rtpm.c 的 RkgVidRtpmNodeDown / NodeUp 与 vdec.c 的 vidJobPump、
//   RkgVidEngPowerDownStop、RkgVidRstInit 用同一份判定）。
//   真实输入：节点表按 video_hw.c 的 RkgVidNodeTableBuild 的写法填（按引擎号的"已上电"数组，开关为 1 时建表）；开发板实测的两个
//   视频节点（VDPU381 与 VDPU981，11-16 的包日志 "vdec: jobs: nodes 2"）与 vdec1、编码核 1 接入之后的四引擎组合。
//   VideoRtpm 为 0 时的逐笔不变由起点就有的用例证明（这一节只追加）：本节另核"切换为 0 时 DownStop 与起点的
//   RkgVidDownStopPlan 逐值相同"。
// =====================================================================================================================
// 模拟引擎的下电链"停单元"一段（vid_reset.c 的 RkgVidEngPowerDownStop 的次序）：Queue 是队列里的作业数（这里只有一个
//   排队未启动的作业），Held 是引擎上还有扣留的项。按 RkgVidRtpmDownStop 决定清不清队列、要不要先复位单元；清队列时
//   被清掉的作业按失败上报（Left 归 0、Purged 记数），要复位时记一次（Resets）。返回停单元一段的结果
//   （RKG_VID_DOWN_*），与调用点的三条分支一一对应。寄存器级的复位体、影子页表的登记与"等正在写寄存器的那一次启动"
//   不在主机上（vdec.c 不进本程序），留给开发板判据
static uint32_t
VidRtpmDownSim (uint32_t Switching, uint32_t Busy, uint32_t Held, uint32_t Queue, uint32_t *Left, uint32_t *Resets,
                uint32_t *Purged)
{
  uint32_t Plan;
  uint32_t Purge = RKG_VID_RTPM_DS_PURGE;

  *Left = Queue;
  *Resets = 0u;
  *Purged = 0u;
  Plan = RkgVidRtpmDownStop(Switching, Busy, Held, &Purge);
  if (Purge != 0u) {
    *Purged = *Left;
    *Left = 0u;
  }
  if (Plan == RKG_VID_DOWN_RESET) {
    (*Resets)++;
  }
  return Plan;
}

// 模拟上电链的清队列（vid_reset.c 的 RkgVidRstInit 里那一段）：返回调用之后队列里的作业数
static uint32_t
VidRtpmRstInitSim (uint32_t Switching, uint32_t Queue)
{
  return (RkgVidRtpmRstInitPurge(Switching) != 0u) ? 0u : Queue;
}

void
TestVidRtpmNode (void)
{
  static const uint32_t AccWant[8] = {
    RKG_VID_RTPM_ACC_REJECT,   // Running 0, Off 0, Hold 0：照现有规则拒绝
    RKG_VID_RTPM_ACC_OPEN,     // Running 0, Off 0, Hold 1
    RKG_VID_RTPM_ACC_OPEN,     // Running 0, Off 1, Hold 0
    RKG_VID_RTPM_ACC_OPEN,     // Running 0, Off 1, Hold 1
    RKG_VID_RTPM_ACC_START,    // Running 1, Off 0, Hold 0
    RKG_VID_RTPM_ACC_HOLD,     // Running 1, Off 0, Hold 1
    RKG_VID_RTPM_ACC_START,    // Running 1, Off 1, Hold 0（在运行优先：Off 是过期的标记）
    RKG_VID_RTPM_ACC_HOLD,     // Running 1, Off 1, Hold 1
  };
  RKG_VID_NODE_TABLE Tab;
  uint32_t           Up[RKG_VID_ENGINE_SLOTS];
  uint32_t           Eng[4];
  uint32_t           Set;
  uint32_t           Refs;
  uint32_t           NewMask;
  uint32_t           Pu;
  uint32_t           Pd;
  uint32_t           Purge;
  uint32_t           Plan;
  uint32_t           N;
  uint32_t           I;
  uint32_t           Bad;
  uint32_t           Node;
  uint32_t           Left;
  uint32_t           Resets;
  uint32_t           Purged;

  Section("VID-PLAT-RTPM node");

  // 1. 节点 1 的两个引擎（vdec0 与 vdec1）：下电按引擎号从大到小 [vdec1, vdec0]，上电反过来。集合取自按 qai.c 的
  //    写法建的节点表（RkgVidNodeEngines），不是手工拼的位掩码
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_VDEC1] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Set = RkgVidNodeEngines(&Tab, RKG_VID_NODE_DECODE);
  Check(Tab.Count == 2u && Set == ((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1)),
        "vdec0 and vdec1 up: %u node(s), node 1 engine set 0x%02x (vdec1 does not take a node ordinal)", Tab.Count, Set);
  N = RkgVidRtpmNodeOrder(Set, 1u, Eng, 4u);
  Check(N == 2u && Eng[0] == RKG_VID_ENGINE_VDEC1 && Eng[1] == RKG_VID_ENGINE_VDEC0,
        "node 1 down order: [%u, %u] (the second engine first)", Eng[0], Eng[1]);
  N = RkgVidRtpmNodeOrder(Set, 0u, Eng, 4u);
  Check(N == 2u && Eng[0] == RKG_VID_ENGINE_VDEC0 && Eng[1] == RKG_VID_ENGINE_VDEC1,
        "node 1 up order: [%u, %u] (the main engine first)", Eng[0], Eng[1]);

  // 2. 只有 vdec0 的节点 1（VideoDec1 为 0）与两个单引擎节点（AV1、VDPU121、rkjpegd）：各一项
  Up[RKG_VID_ENGINE_VDEC1] = 0u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Set = RkgVidNodeEngines(&Tab, RKG_VID_NODE_DECODE);
  N = RkgVidRtpmNodeOrder(Set, 1u, Eng, 4u);
  Check(Set == (1u << RKG_VID_ENGINE_VDEC0) && N == 1u && Eng[0] == RKG_VID_ENGINE_VDEC0,
        "node 1 with vdec0 only: down order [%u]", Eng[0]);
  Up[RKG_VID_ENGINE_AV1] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Set = RkgVidNodeEngines(&Tab, RKG_VID_NODE_AV1);
  N = RkgVidRtpmNodeOrder(Set, 1u, Eng, 4u);
  Check(Tab.Count == 3u && Set == (1u << RKG_VID_ENGINE_AV1) && N == 1u && Eng[0] == RKG_VID_ENGINE_AV1,
        "node 2 (AV1) alone: %u node(s), down order [%u]", Tab.Count, Eng[0]);
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDPU121] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Set = RkgVidNodeEngines(&Tab, RKG_VID_NODE_DECODE);
  N = RkgVidRtpmNodeOrder(Set, 0u, Eng, 4u);
  Check(Set == (1u << RKG_VID_ENGINE_VDPU121) && N == 1u && Eng[0] == RKG_VID_ENGINE_VDPU121,
        "VDPU121 alone: node 1 engine set 0x%02x, up order [%u]", Set, Eng[0]);
  Up[RKG_VID_ENGINE_VDPU121] = 0u;
  Up[RKG_VID_ENGINE_JPEGD] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(RkgVidNodeEngines(&Tab, RKG_VID_NODE_DECODE) == (1u << RKG_VID_ENGINE_JPEGD),
        "rkjpegd alone: node 1 engine set 0x%02x", RkgVidNodeEngines(&Tab, RKG_VID_NODE_DECODE));

  // 3. 编码节点（编码核 0 与核 1）：下电 [核 1, 核 0]、上电 [核 0, 核 1]；核 1 是第二引擎（引擎号 4）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VENC0] = 1u;
  Up[RKG_VID_ENGINE_VENC1] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Node = RKG_VID_NODE_DECODE;                       // vdec0 没有起来时编码节点是第一项视频节点
  Set = RkgVidNodeEngines(&Tab, Node);
  N = RkgVidRtpmNodeOrder(Set, 1u, Eng, 4u);
  Check(Set == ((1u << RKG_VID_ENGINE_VENC0) | (1u << RKG_VID_ENGINE_VENC1)) && N == 2u &&
        Eng[0] == RKG_VID_ENGINE_VENC1 && Eng[1] == RKG_VID_ENGINE_VENC0,
        "encoder node: down order [%u, %u] (core 1 before core 0)", Eng[0], Eng[1]);
  N = RkgVidRtpmNodeOrder(Set, 0u, Eng, 4u);
  Check(N == 2u && Eng[0] == RKG_VID_ENGINE_VENC0 && Eng[1] == RKG_VID_ENGINE_VENC1,
        "encoder node: up order [%u, %u]", Eng[0], Eng[1]);

  // 4. 次序函数的边界：空集合 0 项、容量不足时只取前 Cap 项、Eng 为 NULL 回 0。集合里的每一项只在 [0, 引擎数) 内
  Check(RkgVidRtpmNodeOrder(0u, 1u, Eng, 4u) == 0u && RkgVidRtpmNodeOrder(0u, 0u, Eng, 4u) == 0u,
        "an empty engine set orders nothing");
  Set = (1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1);
  N = RkgVidRtpmNodeOrder(Set, 1u, Eng, 1u);
  Check(N == 1u && Eng[0] == RKG_VID_ENGINE_VDEC1, "a capacity of one keeps the first item of the down order (%u)", Eng[0]);
  Check(RkgVidRtpmNodeOrder(Set, 1u, NULL, 4u) == 0u, "no output array: no items");

  // 5. 一次提交的受理：Running、RtpmOff、RtpmHold 的八种组合。Running 为真时照现有规则（Hold 时只受理不启动）；
  //    Running 为假时只有"由运行时电源关闭"或"已扣住"才受理并由驱动打开，三项都假时照现有规则拒绝
  Bad = 0u;
  for (I = 0u; I < 8u; I++) {
    uint32_t Running = (I & 4u) ? 1u : 0u;
    uint32_t Off = (I & 2u) ? 1u : 0u;
    uint32_t Hold = (I & 1u) ? 1u : 0u;
    uint32_t Got = RkgVidRtpmAccept(Running, Off, Hold);

    if (Got != AccWant[I]) {
      Bad++;
      Check(0, "accept(Running %u, Off %u, Hold %u) = %u, want %u", Running, Off, Hold, Got, AccWant[I]);
    }
  }
  Check(Bad == 0u, "accept: running and not held starts; running and held is accepted but not started; not running "
        "with Off or Hold is accepted and asks for a power-on; none of the three refuses as before");
  Check(RkgVidRtpmAccept(1u, 0u, 0u) == RKG_VID_RTPM_ACC_START &&
        RkgVidRtpmAccept(0u, 0u, 0u) == RKG_VID_RTPM_ACC_REJECT,
        "with VideoRtpm = 0 (Off and Hold both 0) the decision is exactly the old one: start when running, refuse "
        "otherwise");

  // 6. 下电链的"停单元"一段：纯函数决定计划与"清不清队列"，再以模拟引擎走一遍调用点的次序。队列里只有一个排队未启动
  //    的作业；切换期间（开关为 1）没有作业在执行、没有扣留时不清队列、计划为"空闲"，有扣留时先复位单元、作业仍在
  //    队列里。VidJobBusy 非 0（判定与启动之间的漏洞）时退回现有的清队列
  Plan = RkgVidRtpmDownStop(1u, 0u, 0u, &Purge);
  Check(Purge == RKG_VID_RTPM_DS_KEEP && Plan == RKG_VID_DOWN_IDLE,
        "runtime power off, one queued job, nothing executing: the queue is kept, the plan is idle (%u)", Plan);
  Plan = RkgVidRtpmDownStop(1u, 0u, 1u, &Purge);
  Check(Purge == RKG_VID_RTPM_DS_KEEP && Plan == RKG_VID_DOWN_RESET,
        "runtime power off, nothing executing but a shadow page table is held: the queue is kept, the unit is reset "
        "first (%u)", Plan);
  Plan = RkgVidRtpmDownStop(1u, 1u, 0u, &Purge);
  Check(Purge == RKG_VID_RTPM_DS_PURGE && Plan == RKG_VID_DOWN_RESET,
        "runtime power off with a job executing (a race between the judgment and the start): falls back to the "
        "existing purge (%u)", Plan);

  // 6b. 同上，以模拟引擎跑调用点的次序：队列里一个未启动作业。切换期间不清队列、返回"空闲"，作业仍在队列
  Plan = VidRtpmDownSim(1u, 0u, 0u, 1u, &Left, &Resets, &Purged);
  Check(Plan == RKG_VID_DOWN_IDLE && Purged == 0u && Left == 1u && Resets == 0u,
        "simulated engine, runtime power off: the queued job is not purged (%u left), the plan is idle, no reset", Left);
  // 6c. 有扣留：复位单元一次、返回"已复位"，作业仍在队列
  Plan = VidRtpmDownSim(1u, 0u, 1u, 1u, &Left, &Resets, &Purged);
  Check(Plan == RKG_VID_DOWN_RESET && Resets == 1u && Purged == 0u && Left == 1u,
        "simulated engine, runtime power off with a held page table: the unit is reset once (%u), the queued job is "
        "kept (%u left)", Resets, Left);
  // 6d. 没有切换时与起点相同：队列清掉（作业按失败上报）、按需先复位
  Plan = VidRtpmDownSim(0u, 0u, 0u, 1u, &Left, &Resets, &Purged);
  Check(Plan == RKG_VID_DOWN_IDLE && Purged == 1u && Left == 0u && Resets == 0u,
        "simulated engine, no runtime power switch: the queued job is purged (%u) and the plan is idle", Purged);
  Plan = VidRtpmDownSim(0u, 1u, 0u, 1u, &Left, &Resets, &Purged);
  Check(Plan == RKG_VID_DOWN_RESET && Purged == 1u && Left == 0u && Resets == 1u,
        "simulated engine, no switch with the head executing: the queue is purged and the unit is reset once");

  // 7. 没有切换时与起点的计划逐值相同（四组 Busy/Held），并且一定要清队列：VideoRtpm 为 0 时的下电链不变
  Bad = 0u;
  for (I = 0u; I < 4u; I++) {
    uint32_t Busy = I & 1u;
    uint32_t Held = (I >> 1) & 1u;

    Plan = RkgVidRtpmDownStop(0u, Busy, Held, &Purge);
    if (Purge != RKG_VID_RTPM_DS_PURGE || Plan != RkgVidDownStopPlan(Busy, Held)) {
      Bad++;
      Check(0, "DownStop(no switch, busy %u, held %u) = plan %u, purge %u", Busy, Held, Plan, Purge);
    }
  }
  Check(Bad == 0u, "without a runtime power switch the stop plan and the purge are exactly RkgVidDownStopPlan (four "
        "Busy/Held combinations)");

  // 8. 上电链的清队列：切换期间保留 F1 期间到达的作业，其余时候照现有规则清。以模拟引擎跑调用点的次序
  Check(RkgVidRtpmRstInitPurge(1u) == 0u && RkgVidRtpmRstInitPurge(0u) == 1u,
        "the power-on purge keeps the jobs that arrived during F1 while a runtime power switch is in progress, and "
        "purges them otherwise");
  Check(VidRtpmRstInitSim(1u, 1u) == 1u && VidRtpmRstInitSim(0u, 1u) == 0u,
        "simulated engine: a queued job survives the power-on chain while a runtime power switch is in progress, and "
        "is purged by the ordinary power-on");

  // 9. 公共段（引用掩码）：节点 1 下电时 vdec0 的链放引用，掩码还留着 AV1 ⇒ 不写公共段的下电表；节点 1
  //    上电时取引用，掩码非 0 ⇒ 不写上电表，掩码回到 {vdec0, AV1}。掩码只有 vdec0 时下电要执行公共段的下电表，
  //    AV1 单独上电要执行公共段的上电表。单元号取 video.h 的 RKG_VID_UNIT_*（本文件不包含它）：0 = vdec0、1 = av1
  Refs = (1u << 0u) | (1u << 1u);
  NewMask = RkgVidVdpuPutPlan(Refs, 0u, &Pd);
  Check(Pd == 0u && NewMask == (1u << 1u),
        "node 1 down with AV1 still holding the common segment: no common-segment write, mask 0x%02x", NewMask);
  NewMask = RkgVidVdpuGetPlan(NewMask, 0u, &Pu);
  Check(Pu == 0u && NewMask == Refs, "node 1 up again: no common-segment write, mask back to 0x%02x", NewMask);
  Refs = 1u << 0u;
  NewMask = RkgVidVdpuPutPlan(Refs, 0u, &Pd);
  Check(Pd == 1u && NewMask == 0u, "the last user of the common segment powers it off (mask 0x%02x)", NewMask);
  NewMask = RkgVidVdpuGetPlan(0u, 1u, &Pu);
  Check(Pu == 1u && NewMask == (1u << 1u),
        "node 2 up from an empty mask powers the common segment on first (mask 0x%02x)", NewMask);
}

// =====================================================================================================================
// VID-PLAT-RTPM fstate（系统 F 状态请求的入参判定、控制请求的 GUID、请求合并与停止时的补调；纯函数在 wddmif.h，
//   两个 DDI 与工作项用同一份）。真实输入：三个 dxgkrnl 电源管理 GUID 的 16 字节取自 WDK 的 DEFINE_GUID
//   （shared\d3dkmddi.h），另一个 GUID 取 GUID_DXGKDDI_POWER_VOLTAGE_UP；组件序与 F 状态按 UINT 的边界值
//   各输一遍；F 状态切换的动作判定用 video_rtpm_calc.h 的 RkgVidRtpmPlan。
// =====================================================================================================================
void
TestVidRtpmFState (void)
{
  static const uint8_t Prepare[16] = { 0xd4, 0x49, 0xa5, 0xcb, 0x3a, 0xcf, 0x5c, 0x44,
                                       0x94, 0x68, 0x23, 0x83, 0xfd, 0x52, 0x31, 0x16 };
  static const uint8_t Started[16] = { 0x1d, 0x9c, 0x92, 0x6c, 0x76, 0x7d, 0x38, 0x45,
                                       0x93, 0xad, 0x44, 0x9d, 0xc9, 0xfd, 0xc2, 0x39 };
  static const uint8_t Stopped[16] = { 0x21, 0x96, 0x9d, 0x0a, 0x21, 0xbc, 0xd4, 0x4d,
                                       0xa0, 0xfc, 0xd9, 0x76, 0xe4, 0x28, 0xf7, 0x38 };
  static const uint8_t VoltageUp[16] = { 0xed, 0xc9, 0x31, 0x61, 0xec, 0xb9, 0xb3, 0x40,
                                         0xa5, 0xe2, 0xc0, 0x61, 0x3e, 0x43, 0x7b, 0x7e };
  static const uint8_t Zero[16] = { 0u };
  static const uint32_t Acts[8] = {
    RKG_VID_RTPM_ACT_NONE, RKG_VID_RTPM_ACT_DOWN, RKG_VID_RTPM_ACT_UP, RKG_VID_RTPM_ACT_REFUSE_BUSY,
    RKG_VID_RTPM_ACT_REFUSE_RESET, RKG_VID_RTPM_ACT_REFUSE_TDR, RKG_VID_RTPM_ACT_DEFER_TDR,
    RKG_VID_RTPM_ACT_SKIP_STOPPING,
  };
  uint32_t Cur;
  uint32_t Act;
  uint32_t Calls;
  uint32_t Expect;
  uint32_t I;

  Section("VID-PLAT-RTPM fstate");

  // 1. F 状态请求的入参：报告 3 个组件（组件 0 只有 F0、组件 1 与 2 有 F0/F1）。组件序与 F 状态用 UINT 的边界值
  Check(RkgFStateRequestPlan(3u, 0u, 1u, 0u) == RKG_FSTATE_REQ_NOACT,
        "component 0 F0: accepted without action and without a completion callback");
  Check(RkgFStateRequestPlan(3u, 0u, 1u, 1u) == RKG_FSTATE_REQ_BAD_F,
        "component 0 F1: refused (the component has one state)");
  Check(RkgFStateRequestPlan(3u, 1u, 2u, 1u) == RKG_FSTATE_REQ_SWITCH,
        "component 1 F1: accepted and switched");
  Check(RkgFStateRequestPlan(3u, 2u, 2u, 0u) == RKG_FSTATE_REQ_SWITCH,
        "component 2 F0 (the last reported one): accepted and switched");
  Check(RkgFStateRequestPlan(3u, 3u, 0u, 0u) == RKG_FSTATE_REQ_BAD_COMP,
        "component 3 with 3 reported: refused (index not below the count)");
  Check(RkgFStateRequestPlan(3u, 1u, 2u, 2u) == RKG_FSTATE_REQ_BAD_F,
        "component 1 F2: refused (F state not below the state count)");
  Check(RkgFStateRequestPlan(3u, 1u, 2u, 0xFFFFFFFFu) == RKG_FSTATE_REQ_BAD_F,
        "component 1 F 0xFFFFFFFF: refused (UINT boundary)");

  // 2. 控制请求的 GUID：三个 dxgkrnl GUID 各回一个状态，电压一类的 GUID 与全 0 回"不支持"，空指针回"不支持"判 0
  Check(RkgRtpmCtlState(Prepare) == RKG_RTPM_CTL_PREPARE &&
        RkgRtpmCtlState(Started) == RKG_RTPM_CTL_STARTED &&
        RkgRtpmCtlState(Stopped) == RKG_RTPM_CTL_STOPPED,
        "the three dxgkrnl GUIDs: states 1, 2 and 3");
  Check(RkgRtpmCtlState(VoltageUp) == RKG_RTPM_CTL_NONE && RkgRtpmCtlState(Zero) == RKG_RTPM_CTL_NONE &&
        RkgRtpmCtlState(NULL) == RKG_RTPM_CTL_NONE,
        "GUID_DXGKDDI_POWER_VOLTAGE_UP, an all-zero GUID and a NULL pointer: not one of the three states");

  // 3. 请求合并：系统要 F1 而驱动"要打开"也在（节点已 F1）时，先上电；随后 F1 判定看到刚到达的作业，按忙拒绝；
  //    这一次系统请求恰好完成一次回调
  Cur = RKG_VID_RTPM_F1;
  Calls = 0u;
  Act = RkgVidRtpmPlan(Cur, RKG_VID_RTPM_F0, 1u, 0u, 0u, 0u, 0u);
  Check(Act == RKG_VID_RTPM_ACT_UP, "the driver's open request first: F1 -> F0 (act %u)", Act);
  if (Act == RKG_VID_RTPM_ACT_UP) {
    Cur = RKG_VID_RTPM_F0;
  }
  Act = RkgVidRtpmPlan(Cur, RKG_VID_RTPM_F1, 0u, 0u, 0u, 0u, 0u);
  Check(Act == RKG_VID_RTPM_ACT_REFUSE_BUSY, "the system F1 request after the node was opened: busy (act %u)", Act);
  Calls += RkgRtpmSysCompletes((Act == RKG_VID_RTPM_ACT_DEFER_TDR) ? 1u : 0u,
                               (Act == RKG_VID_RTPM_ACT_SKIP_STOPPING) ? 1u : 0u);
  Check(Calls == 1u, "the merged system request completes the transition exactly once (callbacks %u)", Calls);

  // 4. 每一个动作的完成次数：只有"推迟"与"停止中"不在这里调（前者等 RestartFromTimeout，后者由停止一侧补调）
  Calls = 0u;
  for (I = 0u; I < 8u; I++) {
    Expect = (Acts[I] == RKG_VID_RTPM_ACT_DEFER_TDR || Acts[I] == RKG_VID_RTPM_ACT_SKIP_STOPPING) ? 0u : 1u;
    Check(RkgRtpmSysCompletes((Acts[I] == RKG_VID_RTPM_ACT_DEFER_TDR) ? 1u : 0u,
                              (Acts[I] == RKG_VID_RTPM_ACT_SKIP_STOPPING) ? 1u : 0u) == Expect,
          "action %u: completion %s", Acts[I], (Expect == 0u) ? "left for later" : "called once here");
  }

  // 5. 停止设备时的补调：没有未完成的请求 -> 不调；电源管理状态 2（已启动）-> 调一次；3（已停止）-> 只清标记
  Check(RkgRtpmStopPlan(0u, 2u) == RKG_RTPM_STOP_NONE,
        "no pending system request at stop device: no callback");
  Check(RkgRtpmStopPlan(1u, 2u) == RKG_RTPM_STOP_CALL,
        "pending system request, power management state 2: one callback");
  Check(RkgRtpmStopPlan(1u, 3u) == RKG_RTPM_STOP_DROP,
        "pending system request, power management state 3: only the flag is cleared");

  // 6. 整卡复位时的两行：要 F1 拒绝、要 F0 推迟
  Check(RkgVidRtpmPlan(RKG_VID_RTPM_F0, RKG_VID_RTPM_F1, 1u, 0u, 0u, 1u, 0u) == RKG_VID_RTPM_ACT_REFUSE_TDR &&
        RkgVidRtpmPlan(RKG_VID_RTPM_F1, RKG_VID_RTPM_F0, 1u, 0u, 0u, 1u, 0u) == RKG_VID_RTPM_ACT_DEFER_TDR,
        "adapter reset active: F1 is refused, F0 is deferred");
}

// =====================================================================================================================
// VID-PLAT-RTPM idle（驱动自管的空闲下电：哪一组入参布置计时器、布置的相对时间、开关为 1 与 0 不布置）。判定是 header-only
//   video_rtpm_calc.h 的 RkgVidRtpmIdleArm，video_rtpm.c 的 RkgVidRtpmIdleEdge 用同一份。
//   真实输入：脚本末行的五组（rtpm_ref.py 的输出）；两引擎节点的引擎集合取自按 qai.c 的写法建的节点表（vdec0 与
//   vdec1，vdec1 接入之后的节点 1）。计时器的布置与取消本身在 video_rtpm.c，主机单测不含它：本节核"给它哪一组入参"。
// =====================================================================================================================
void
TestVidRtpmIdle (void)
{
  RKG_VID_NODE_TABLE Tab;
  uint32_t           Up[RKG_VID_ENGINE_SLOTS];
  uint32_t           Eng[4];
  uint32_t           Set;
  uint32_t           N;
  uint32_t           I;
  uint32_t           E;
  uint32_t           Qe;
  uint32_t           In;
  // 两引擎节点每个引擎的队列与"在执行"：1 = 有。Engine 0 是 vdec0、1 是 vdec1（下电与上电的次序不在这里判）
  static const uint32_t Queue[4][2] = { { 0u, 0u }, { 0u, 0u }, { 0u, 1u }, { 1u, 1u } };
  static const uint32_t Busy[4][2]  = { { 0u, 0u }, { 1u, 0u }, { 0u, 0u }, { 0u, 0u } };

  Section("VID-PLAT-RTPM idle");

  // 1. 空闲判定的五组：(2,0,1,0)=1，其余四组为 0
  Check(RkgVidRtpmIdleArm(2u, 0u, 1u, 0u) == 1u,
        "mode 2, F0, queue empty, nothing executing: the idle timer is armed");
  Check(RkgVidRtpmIdleArm(2u, 0u, 0u, 0u) == 0u, "mode 2 with a job queued: not armed");
  Check(RkgVidRtpmIdleArm(2u, 0u, 1u, 1u) == 0u, "mode 2 with a job executing: not armed");
  Check(RkgVidRtpmIdleArm(2u, 1u, 1u, 0u) == 0u, "mode 2 on a node already in F1: not armed");
  Check(RkgVidRtpmIdleArm(1u, 0u, 1u, 0u) == 0u, "mode 1 (WDDM components): the system judges idle, not armed");
  // 开发板实测（VID-PLAT-PWR:on-demand，30.26.1210.1154）：开关取缺省 0，vdecprobe -h264 之后 vdec0 与 vdec1 已上电，
  //   等 9 s 仍是"powered, up 1, down 0"——空闲判定拿开关原值 0 比 2，计时器从没布置。0 与 2 同属驱动自管，要布置
  Check(RkgVidRtpmIdleArm(0u, 0u, 1u, 0u) == 1u,
        "mode 0 (the default, driver-managed like 2), F0, queue empty, nothing executing: the idle timer is armed");
  Check(RkgVidRtpmIdleArm(0u, 0u, 0u, 0u) == 0u, "mode 0 with a job queued: not armed");

  // 2. 布置的相对时间：100 ms 折成 100 ns 单位，KeSetTimer 的负数到期时间
  Check(RKG_VID_RTPM_IDLE_MS == 100u && RKG_VID_RTPM_IDLE_DUE == -1000000ll,
        "the idle timer is armed %u ms ahead (KeSetTimer due time %lld)", RKG_VID_RTPM_IDLE_MS, RKG_VID_RTPM_IDLE_DUE);

  // 3. 两引擎节点（vdec0 与 vdec1）：一个节点一个组件，两个引擎的队列与"在执行"合成一组入参 —— 任一引擎有作业排队或在
  //    执行时不布置（按引擎计时会在一个引擎空闲时关掉另一个仍在用的单元）；两个都空时才布置
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_VDEC1] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Set = RkgVidNodeEngines(&Tab, RKG_VID_NODE_DECODE);
  N = RkgVidRtpmNodeOrder(Set, 0u, Eng, 4u);
  Check(N == 2u, "node 1 of the two-engine case has %u engine(s) (vdec0 and vdec1)", N);
  for (I = 0u; I < 4u; I++) {
    Qe = 1u;
    In = 0u;
    for (E = 0u; E < N && E < 2u; E++) {
      if (Queue[I][E] != 0u) {
        Qe = 0u;
      }
      if (Busy[I][E] != 0u) {
        In = 1u;
      }
    }
    Check(RkgVidRtpmIdleArm(2u, 0u, Qe, In) == ((I == 0u) ? 1u : 0u),
          "two-engine node, vdec0 queue %u busy %u, vdec1 queue %u busy %u: %s", Queue[I][0], Busy[I][0], Queue[I][1],
          Busy[I][1], (I == 0u) ? "armed" : "not armed");
  }

  // 4. 开关为 1：空闲边沿不布置（由系统判）。开关为 0（缺省）与 2 同属驱动自管，空闲节点要布置；组件的当前状态也要是 F0
  Check(RkgVidRtpmIdleArm(1u, 0u, 1u, 0u) == 0u, "switch 1 with an idle node: nothing is armed");
  Check(RkgVidRtpmIdleArm(0u, 0u, 1u, 0u) == 1u, "switch 0 with an idle node: armed (driver-managed like switch 2)");
}
