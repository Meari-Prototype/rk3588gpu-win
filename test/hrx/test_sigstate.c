// test_sigstate.c：hosttest_hrx 的用例之一，覆盖信号状态机与信号线程——状态转换、等待与锁定、一轮处理、
//   退出与收尾、收尾路径上的等待时限、锁定后的比较与提交、PHY 失败、计数、事件环与调试定时器。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-CTRL-SIG-STATE（信号状态机的状态转换，hrx_calc.h 的 HrxSignalTransition）：
//   逐行覆盖 controller/design.md "状态转换"表的六行（IDLE 有 5V、WAIT 判定锁定条件、
//   WAIT 超过上限、WAIT 与 LOCKED 没有 5V、LOCKED 信号变化、LOCKED 的 SCDC 时钟比），
//   另加上限前一个周期（4619 ms）与上限当周期（4620 ms）、第 5 次与第 6 次失败的边界、
//   合理性检查的重读次数（第 9 次还没有翻转、第 10 次翻转同步极性、第 20 次还在重读、
//   第 21 次按未锁定处理）、重读次数在一次锁定尝试的边界上归零（用满 20 次失败后的下一次
//   尝试从 0 计数并走完整的进入锁定序列、信号变化回到 WAIT 后重新在第 10 次翻转极性）
//   与每条合理性规则各自的原因码。另核对 HPD 的两个动作在动作列表里的位置：IDLE 有 5V
//   时置 HPD 排在最前（子模块初始化与 PHY 配置之前），去抖后没有 5V（WAIT 与 LOCKED
//   两处）与等待锁定失败（4620 ms 超时与 20 次重读仍不通过）时列表里都有撤销 HPD，
//   信号变化时列表里没有撤销 HPD（源还接着，厂商的信号变化路径是重新置位）。
//   按原样输入的开发板实测值：
//   厂商驱动那次锁定的日志"i:340"（按每次 7.0～7.7 ms 算是 2380 ms，在 4620 ms 的上限之内）
//   与同一批的解码结果 1920x1080p59.94（反推值，不是开发板读数）。
// - HRX-CAP-CTRL-SIG-THREAD（信号线程的一轮处理，hrx_calc.h 的 HrxSignalPlanRound、
//   HrxSignalActionKind、HrxSignalActionWaitMs、HrxSignalStatePollMs、HrxSignalPublish、
//   HrxSignalNextGeneration）：动作的执行顺序（状态机给出的 7 个动作原样进入执行计划）、
//   单飞闸被占时跳过这一轮的动作且状态与两个计数不变、收到退出请求时不执行动作、两个
//   等待动作各自的毫秒数（300 ms 与 50 ms）与其余动作的种类、三个状态的轮询周期
//   （100、10、20 ms）、信号描述的更新（锁定时写入解码结果，无信号时整份清零）与代号
//   每次变化加 1（到 0xFFFFFFFF 后回到 1）。输入是开发板那次锁定的解码结果
//   1920x1080p59.94（反推值，不是开发板读数）。
// - HRX-CAP-CTRL-SIG-EXIT（信号线程的退出与收尾序列，hrx_calc.h 的 HrxSignalWake、
//   HrxWaitRemainingMs、HrxTeardownNeedGate、HrxTeardownPlan）：等待数组里退出事件排第一、
//   退出请求在任何等待结果之上；5V 变化事件一直置位时主循环在收到退出请求的那一圈退出；等线程
//   的时限自退出请求起算（含 32 位回绕）；线程阻塞时停止设备、移除、进入 D3 与关机通知按闸是否
//   取到的处置（撤销 HPD 与下电、闸留着、映射与上下文），线程已退出的几种作对照。按原样输入的
//   开发板实测值：禁用一直不返回时两份转储里的事件状态（退出请求 1、退出与 5V 变化事件都置位）与
//   控制器状态（IDLE、单飞闸空闲），关机日志的两个时刻（850989 ms 与 855795 ms），0x9F 的
//   参数 2（0x12C 秒）。收尾路径上其余几处等待（teardown waits 组：缓存更新工作项、驱动间接口的
//   状态工作项、日志的落盘工作项与落盘互斥体、启动与收尾序列的互斥体）的时限常量，轮询判定
//   HrxPollStep（先看条件再看时限、恰在时限满足算满足、跨 32 位回绕）在模拟时钟上按 1 ms 与
//   10 ms 两种步长走一遍，释放判定 HrxAsyncMayRelease（超时一律保留执行体会访问的资源）；
//   这几处等待在开发板上还没有超时过，输入是模拟时钟上的退出时刻。
// - HRX-CAP-CTRL-SIG-PHY（子模块初始化与 PHY 配置失败的处理，hrx_calc.h 的 HrxSignalPhyFailed，
//   节名 signal phy fail）：动作列表整份换成"等待锁定失败"的处理（按拔出处理、撤销 HPD、只在
//   第一次写原因）、失败计数加 1、转 IDLE、前 4 次 200 ms 与第 5 次起 1 秒后重试、原因码 14，
//   以及两种状态下的提交（IDLE 那一行不发布信号描述，LOCKED 信号变化那一行发布"无信号"）。
//   HrxSignalTransition 先给出 4 个或 7 个动作，失败处理要能整份替换它们。按原样输入的开发板
//   实测值是 1080p 读数（BoardRawDiag）的三个锁定条件；开发板上 PHY 一直全部成功，失败的
//   PHY 结果是设想值。同一组的 signal timing 一节另加前沿用例：四份开发板实测读数（诊断路径
//   的 1080p、信号线程的 1080p 各一份，720p 两份）与以信号线程那份（BoardRawThread）为底改
//   一个寄存器构造的五行总长偏小的读数（设想值）。
#include "hosttest_hrx.h"

// 开发板实测：信号线程管理时的另一份读数（TMDS 时钟 0x90E0，DMA_STATUS11 为 0x00222220）。
static const HRX_SIGNAL_RAW BoardRawThread2 = {
  0x00000002u, 0x0000001Cu, 0x10000051u, 0x000090E0u, 0x07800438u, 0x08980465u, 0x00300005u,
  0x00940024u, 0x00222220u, 0x00000011u, 0x00000D02u, 0x082000F7u, 0x00004010u, 0x00000000u
};
// =====================================================================================================================
// 信号状态机：状态转换（HRX-CAP-CTRL-SIG，hrx_calc.h 的 HrxSignalTransition）
// =====================================================================================================================
// 输入说明：去抖后的 5V、三个锁定条件、信号变化位、时序合理性、已过毫秒数、连续失败次数
// 都是线程自己的量，开发板上没有直接对应的读数。按原样输入的开发板实测值有两处：
// - 厂商驱动那次锁定的日志"hdmirx_wait_lock_and_get_timing signal lock ok, i:340!"
//   （开发板实测）。按厂商每次循环 7.0 ms 算是 340 × 7.0 = 2380 ms，用它作为
//   "上限之内锁定"的真实输入。
// - 同一批的解码结果 1920x1080p59.94（Sig1080p5994，由解码结果反推、不是开发板读数），
//   时序合理性按它判定通过。
// 其余取值是按设计规则的设想值：上限前一个周期与上限当周期、第 5 次与第 6 次失败、
// 合理性检查的每条规则各一个不通过的输入、重读次数与第 10 次翻转。

// 动作列表里有没有某个动作。
static int
ActionHas (const HRX_SIG_OUTPUT *Out, uint32_t Act)
{
  uint32_t i;

  for (i = 0; i < Out->ActionCount; i++) {
    if (Out->Action[i] == Act) {
      return 1;
    }
  }
  return 0;
}

// 动作列表与期望的次序逐项相同。
static int
ActionListIs (const HRX_SIG_OUTPUT *Out, const uint32_t *Expect, uint32_t Count)
{
  uint32_t i;

  if (Out->ActionCount != Count) {
    return 0;
  }
  for (i = 0; i < Count; i++) {
    if (Out->Action[i] != Expect[i]) {
      return 0;
    }
  }
  return 1;
}

// 一次状态机判定的输入：先把各字段清零，再由各组用例填自己关心的项。
static void
BuildStateInput (HRX_SIG_INPUT *In, uint32_t State)
{
  memset (In, 0, sizeof (*In));
  In->State = State;
}

// 由输入构造解码后的信号描述（合理性检查的对象）。
static void
BuildSignal (const SignalInput *In, HRX_SIGNAL *Sig)
{
  HRX_SIGNAL_RAW raw;

  BuildRaw (In, &raw);
  HrxSignalDecode (&raw, Sig);
}

// IDLE：去抖后有 5V 就置 HPD 并初始化并转 WAIT，否则继续等。
void
TestSignalState (void)
{
  HRX_SIG_INPUT in;
  HRX_SIG_OUTPUT out;
  uint32_t expect[4];

  Section ("signal state");

  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_IDLE_POLL_MS,
         "IDLE without 5V: no action, stays IDLE, waits 100 ms");

  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_SET_HPD;
  expect[1] = HRX_SIG_ACT_INIT_SUBMODULE;
  expect[2] = HRX_SIG_ACT_POWER_PROVIDED;
  expect[3] = HRX_SIG_ACT_PHY_CONFIG;
  Check (ActionListIs (&out, expect, 4) && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS,
         "IDLE with 5V: HPD asserted first, then submodule init, POWERPROVIDED and PHY config, goes to WAIT");

  // 置 HPD 排在最前：信号源先看到 HPD 才会读 EDID、才会送信号。
  Check (out.ActionCount >= 1u && out.Action[0] == HRX_SIG_ACT_SET_HPD &&
         !ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD),
         "IDLE with 5V: the HPD assert is the first action and no revoke is in the list");

  // 连续失败之后重新插上：失败次数照旧带到下一次等待里，退避不重置。
  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  in.FailCount = 5u;
  HrxSignalTransition (&in, &out);
  Check (out.FailCount == 5u && out.NextState == HRX_SIG_STATE_WAIT,
         "IDLE with 5V after 5 failures: the failure count is kept for the next wait");

  // 未知状态按 IDLE 处理：不动，只等 5V。
  BuildStateInput (&in, 99u);
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_IDLE_POLL_MS,
         "unknown state: treated as IDLE, no action, waits 100 ms");
}

// WAIT：等锁定、超时与合理性检查的重读。
void
TestSignalWait (void)
{
  HRX_SIG_INPUT in;
  HRX_SIG_OUTPUT out;
  HRX_SIGNAL sig;
  SignalInput sin;
  uint32_t expect[5];
  int ok;

  Section ("signal wait");

  // 三个锁定条件没有同时满足：继续等，每 10 ms 判一次。
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 0u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS && out.Reason == HRX_SIG_REASON_LOCK,
         "WAIT with one lock condition missing: no action, stays WAIT, waits 10 ms");

  // 上限前一个周期（4619 ms）：还在等。
  in.ElapsedMs = 4619u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS,
         "WAIT at 4619 ms (one cycle before the bound): still waiting");

  // 上限当周期（4620 ms）：失败，按拔出处理并撤销 HPD，200 ms 后重试，第一次写原因。
  in.ElapsedMs = 4620u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.Action[2] == HRX_SIG_ACT_LOG_REASON &&
         out.NextState == HRX_SIG_STATE_IDLE && out.NextWaitMs == HRX_SIG_RETRY_MS &&
         out.FailCount == 1u && out.Reason == HRX_SIG_REASON_TIMEOUT,
         "WAIT at 4620 ms (the bound): treated as unplug, HPD revoked, retries in 200 ms, reason written once");
  Check (ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD) &&
         !ActionHas (&out, HRX_SIG_ACT_SET_HPD),
         "WAIT at 4620 ms (the bound): the HPD revoke is in the list and no assert is");

  // 第 5 次失败（此前失败 4 次）：重试间隔为每 1 秒。
  in.ElapsedMs = 4620u;
  in.FailCount = 4u;
  HrxSignalTransition (&in, &out);
  Check (out.FailCount == 5u && out.NextWaitMs == HRX_SIG_RETRY_BACKOFF_MS &&
         out.ActionCount == 2u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD,
         "WAIT 5th failure: retries every 1000 ms, HPD revoked, reason not written again");

  // 第 6 次失败（此前失败 5 次）：仍是每 1 秒。
  in.FailCount = 5u;
  HrxSignalTransition (&in, &out);
  Check (out.FailCount == 6u && out.NextWaitMs == HRX_SIG_RETRY_BACKOFF_MS &&
         out.ActionCount == 2u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         !ActionHas (&out, HRX_SIG_ACT_LOG_REASON),
         "WAIT 6th failure: still retries every 1000 ms, HPD revoked, reason not written again");

  // 三个条件都满足且时序合理：走进入锁定的序列，转 LOCKED。
  // 时序用开发板那次锁定的解码结果 1920x1080p59.94（反推值，不是开发板读数）。
  BuildSignal (&Sig1080p5994, &sig);
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = HrxSignalTimingValid (&sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_DATAPATH_RESET;
  expect[1] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
  expect[2] = HRX_SIG_ACT_DELAY_50MS;
  expect[3] = HRX_SIG_ACT_DECODE_TIMING;
  Check (ActionListIs (&out, expect, 4) && out.NextState == HRX_SIG_STATE_LOCKED &&
         out.NextWaitMs == HRX_SIG_LOCKED_POLL_MS && out.FailCount == 0u &&
         out.Reason == HRX_SIG_REASON_NONE,
         "WAIT with all three lock conditions and valid timing: reset datapath, wait AVI, 50 ms, decode -> LOCKED");

  // 开发板实测：厂商驱动那次锁定用了 340 次，按每次 7.0 ms 是 2380 ms，在 4620 ms 的上限之内。
  in.ElapsedMs = 2380u;
  HrxSignalTransition (&in, &out);
  Check (out.NextState == HRX_SIG_STATE_LOCKED,
         "board reading: lock after 340 vendor iterations (2380 ms) is inside the 4620 ms bound");

  // 合理性检查不通过：算出是哪一条规则不通过，每 10 ms 重读。
  // 宽 50（< 100）是不合理的输入，对应"宽"这一条。
  sin = Sig1080p5994;
  sin.Width = 50u;
  BuildSignal (&sin, &sig);
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = HrxSignalTimingValid (&sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_DATAPATH_RESET;
  expect[1] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
  expect[2] = HRX_SIG_ACT_DELAY_50MS;
  expect[3] = HRX_SIG_ACT_DECODE_TIMING;
  expect[4] = HRX_SIG_ACT_REREAD_TIMING;
  Check (ActionListIs (&out, expect, 5) && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS && out.TimingRetry == 1u &&
         out.Reason == HRX_SIG_REASON_WIDTH,
         "WAIT with invalid timing: reason is the width rule, re-read in 10 ms");

  // 第 10 次重读：加上翻转同步极性的覆盖。
  in.TimingRetry = 9u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_DECODE_TIMING &&
         out.Action[1] == HRX_SIG_ACT_REREAD_TIMING &&
         out.Action[2] == HRX_SIG_ACT_FLIP_SYNC_POLARITY && out.TimingRetry == 10u,
         "WAIT 10th timing re-read: sync polarity flip added");

  // 第 9 次重读还没有翻转。
  in.TimingRetry = 8u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 2u && !ActionHas (&out, HRX_SIG_ACT_FLIP_SYNC_POLARITY) &&
         out.TimingRetry == 9u,
         "WAIT 9th timing re-read: no sync polarity flip yet");

  // 第 20 次重读：还在重读。
  in.TimingRetry = 19u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 2u && out.NextState == HRX_SIG_STATE_WAIT &&
         out.TimingRetry == 20u,
         "WAIT 20th timing re-read: still re-reading");

  // 第 21 次判定仍不合理：按未锁定处理，撤销 HPD，失败次数加 1。
  in.TimingRetry = 20u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.Action[2] == HRX_SIG_ACT_LOG_REASON &&
         out.NextState == HRX_SIG_STATE_IDLE && out.FailCount == 1u &&
         out.NextWaitMs == HRX_SIG_RETRY_MS && out.Reason == HRX_SIG_REASON_WIDTH,
         "WAIT after 20 timing re-reads: treated as not locked, HPD revoked, failure counted");

  // 第一次尝试用满 20 次重读后失败：重新插上时的第二次尝试重新从 0 计数，走完整的进入
  // 锁定序列，第 10 次翻转同步极性的机会重新有。
  ok = 1;
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = 0u;
  in.Sig = &sig;
  in.TimingRetry = 20u;
  HrxSignalTransition (&in, &out);
  if (out.NextState != HRX_SIG_STATE_IDLE || out.TimingRetry != 0u) {
    ok = 0;
  }
  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  HrxSignalTransition (&in, &out);
  if (out.NextState != HRX_SIG_STATE_WAIT || out.TimingRetry != 0u) {
    ok = 0;
  }
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = 0u;
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_DATAPATH_RESET;
  expect[1] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
  expect[2] = HRX_SIG_ACT_DELAY_50MS;
  expect[3] = HRX_SIG_ACT_DECODE_TIMING;
  expect[4] = HRX_SIG_ACT_REREAD_TIMING;
  if (!ActionListIs (&out, expect, 5) || out.TimingRetry != 1u) {
    ok = 0;
  }
  Check (ok,
         "after the first attempt used all 20 re-reads: the second attempt counts from 0 and runs the enter-lock sequence again");

  // 每条合理性规则各对应一个原因，转换函数要能分开给出。
  sin = Sig1080p5994;
  sin.Height = 50u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  in.TimingRetry = 0u;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_HEIGHT, "timing rule: height out of range -> height reason");

  sin = Sig1080p5994;
  sin.HSync = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_HSYNC, "timing rule: hsync 0 -> hsync reason");

  sin = Sig1080p5994;
  sin.VSync = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_VSYNC, "timing rule: vsync 0 -> vsync reason");

  sin = Sig1080p5994;
  sin.HBack = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_HBACK, "timing rule: hback porch 0 -> hback reason");

  sin = Sig1080p5994;
  sin.VBack = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_VBACK, "timing rule: vback porch 0 -> vback reason");

  sin = Sig1080p5994;
  sin.HFront = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_HFRONT, "timing rule: hfront porch 0 -> hfront reason");

  sin = Sig1080p5994;
  sin.VFront = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_VFRONT, "timing rule: vfront porch 0 -> vfront reason");

  // 没有信号描述可查时给一个笼统的原因，不当成通过。
  in.Sig = NULL;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_TIMING && out.NextState == HRX_SIG_STATE_WAIT,
         "timing invalid without a signal description: generic timing reason");

  // 去抖后没有 5V：按拔出处理，撤销 HPD，信号描述置为"无信号"、代号加 1，失败次数清零。
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FailCount = 3u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.Action[2] == HRX_SIG_ACT_CLEAR_SIGNAL &&
         out.NextState == HRX_SIG_STATE_IDLE && out.NextWaitMs == HRX_SIG_IDLE_POLL_MS &&
         out.FailCount == 0u && out.Reason == HRX_SIG_REASON_NO_5V,
         "WAIT without 5V: unplug, HPD revoked, signal cleared, failure count reset");
  Check (ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD) &&
         !ActionHas (&out, HRX_SIG_ACT_SET_HPD),
         "WAIT without 5V: the HPD revoke is in the list and no assert is");
}

// LOCKED：信号变化、SCDC 时钟比与 5V 消失。
void
TestSignalLocked (void)
{
  HRX_SIG_INPUT in;
  HRX_SIG_OUTPUT out;
  uint32_t expect[7];
  int ok;

  Section ("signal locked");

  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_LOCKED &&
         out.NextWaitMs == HRX_SIG_LOCKED_POLL_MS,
         "LOCKED without any change: no action, stays LOCKED, waits 20 ms");

  // SCDC_INT_STATUS bit2 置位：按 SCDC_REGBANK_STATUS1 重设 TMDS_CLOCK_RATIO。
  in.ScdcRatioChanged = 1u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 1u && out.Action[0] == HRX_SIG_ACT_SET_TMDS_RATIO &&
         out.NextState == HRX_SIG_STATE_LOCKED,
         "LOCKED with SCDC_INT_STATUS bit2: TMDS clock ratio reset, stays LOCKED");

  // 信号变化：停止 DMA、复位 axi、清信号描述，50 ms 后重新初始化，转 WAIT。
  // HPD 不动：信号源还接着，厂商的信号变化路径是重新置位而不是拔下。
  in.ScdcRatioChanged = 0u;
  in.SignalChanged = 1u;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_STOP_DMA;
  expect[1] = HRX_SIG_ACT_RESET_AXI;
  expect[2] = HRX_SIG_ACT_CLEAR_SIGNAL;
  expect[3] = HRX_SIG_ACT_DELAY_50MS;
  expect[4] = HRX_SIG_ACT_INIT_SUBMODULE;
  expect[5] = HRX_SIG_ACT_POWER_PROVIDED;
  expect[6] = HRX_SIG_ACT_PHY_CONFIG;
  Check (ActionListIs (&out, expect, 7) && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS && out.FailCount == 0u &&
         out.Reason == HRX_SIG_REASON_SIGNAL_CHANGED,
         "LOCKED with a signal change: stop DMA, reset axi, clear signal, 50 ms, re-init -> WAIT");
  Check (!ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD) &&
         !ActionHas (&out, HRX_SIG_ACT_SET_HPD),
         "LOCKED with a signal change: no HPD revoke and no assert is in the list");

  // 三个锁定条件之一消失：按信号变化处理。
  in.SignalChanged = 0u;
  in.LockTmdsClock = 0u;
  HrxSignalTransition (&in, &out);
  Check (ActionListIs (&out, expect, 7) && out.NextState == HRX_SIG_STATE_WAIT &&
         out.Reason == HRX_SIG_REASON_SIGNAL_CHANGED,
         "LOCKED with one lock condition lost: handled as a signal change");

  // 去抖后没有 5V：按拔出处理，撤销 HPD，信号描述置为"无信号"、代号加 1。
  in.LockTmdsClock = 1u;
  in.FiveV = 0u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.Action[2] == HRX_SIG_ACT_CLEAR_SIGNAL &&
         out.NextState == HRX_SIG_STATE_IDLE && out.NextWaitMs == HRX_SIG_IDLE_POLL_MS &&
         out.FailCount == 0u && out.Reason == HRX_SIG_REASON_NO_5V,
         "LOCKED without 5V: unplug, HPD revoked, signal cleared, goes to IDLE");
  Check (ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD) &&
         !ActionHas (&out, HRX_SIG_ACT_SET_HPD),
         "LOCKED without 5V: the HPD revoke is in the list and no assert is");

  // 信号变化回到 WAIT：重读次数归零，新的等待里第 10 次重读仍然翻转同步极性。
  ok = 1;
  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.SignalChanged = 1u;
  in.TimingRetry = 12u;
  HrxSignalTransition (&in, &out);
  if (out.NextState != HRX_SIG_STATE_WAIT || out.TimingRetry != 0u) {
    ok = 0;
  }
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = 0u;
  in.TimingRetry = 9u;
  HrxSignalTransition (&in, &out);
  if (out.TimingRetry != 10u || !ActionHas (&out, HRX_SIG_ACT_FLIP_SYNC_POLARITY)) {
    ok = 0;
  }
  Check (ok,
         "after a signal change back to WAIT: the re-read count is 0 and the 10th re-read flips the sync polarity again");
}

// 信号线程的一轮处理：动作的执行顺序、单飞闸被占与收到退出请求时的处置、动作的种类与
// 各自的等待、三个状态的轮询周期、信号描述的更新与代号。输入是开发板那次锁定的解码结果
// 1920x1080p59.94（反推值，不是开发板读数）。
void
TestSignalThread (void)
{
  HRX_SIG_INPUT  in;
  HRX_SIG_OUTPUT out;
  HRX_SIG_ROUND  round;
  HRX_SIGNAL     sig;
  HRX_SIGNAL     decoded;
  uint32_t       expect[7];
  uint32_t       i;
  int            ok;

  Section ("signal thread");

  // 动作的执行顺序：状态机给出的动作列表原样进入这一轮的执行计划。
  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.SignalChanged = 1u;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_STOP_DMA;
  expect[1] = HRX_SIG_ACT_RESET_AXI;
  expect[2] = HRX_SIG_ACT_CLEAR_SIGNAL;
  expect[3] = HRX_SIG_ACT_DELAY_50MS;
  expect[4] = HRX_SIG_ACT_INIT_SUBMODULE;
  expect[5] = HRX_SIG_ACT_POWER_PROVIDED;
  expect[6] = HRX_SIG_ACT_PHY_CONFIG;
  HrxSignalPlanRound (&out, 0u, 0u, HRX_SIG_LOCKED_POLL_MS, &round);
  ok = (round.ActionCount == 7u) && (round.AdvanceState == 1u) &&
       (round.SkipReason == HRX_SIG_SKIP_NONE) && (round.NextWaitMs == HRX_SIG_WAIT_POLL_MS);
  for (i = 0; ok && i < 7u; i++) {
    if (round.Action[i] != expect[i]) {
      ok = 0;
    }
  }
  Check (ok, "the round keeps the action order the state machine gives");

  // 单飞闸被诊断操作占着：跳过这一轮的动作，状态与两个计数不变，下一个周期重新判定。
  HrxSignalPlanRound (&out, 1u, 0u, HRX_SIG_LOCKED_POLL_MS, &round);
  Check (round.ActionCount == 0u && round.AdvanceState == 0u &&
         round.SkipReason == HRX_SIG_SKIP_GATE && round.NextWaitMs == HRX_SIG_LOCKED_POLL_MS,
         "the single-flight gate busy: the round is skipped and the state is kept");

  // 收到退出请求：不执行动作，也不推进状态。
  HrxSignalPlanRound (&out, 0u, 1u, HRX_SIG_LOCKED_POLL_MS, &round);
  Check (round.ActionCount == 0u && round.AdvanceState == 0u &&
         round.SkipReason == HRX_SIG_SKIP_EXIT,
         "the exit request: no action is executed and the state is kept");

  // 两个等待动作带自己的等待毫秒数，其余动作是硬件、状态或日志。
  Check (HrxSignalActionKind (HRX_SIG_ACT_WAIT_AVI_INFOFRAME) == HRX_SIG_KIND_WAIT &&
         HrxSignalActionWaitMs (HRX_SIG_ACT_WAIT_AVI_INFOFRAME) == 300u &&
         HrxSignalActionKind (HRX_SIG_ACT_DELAY_50MS) == HRX_SIG_KIND_WAIT &&
         HrxSignalActionWaitMs (HRX_SIG_ACT_DELAY_50MS) == 50u &&
         HrxSignalActionKind (HRX_SIG_ACT_CLEAR_SIGNAL) == HRX_SIG_KIND_STATE &&
         HrxSignalActionKind (HRX_SIG_ACT_LOG_REASON) == HRX_SIG_KIND_LOG &&
         HrxSignalActionKind (HRX_SIG_ACT_DATAPATH_RESET) == HRX_SIG_KIND_HW &&
         HrxSignalActionWaitMs (HRX_SIG_ACT_DATAPATH_RESET) == 0u,
         "the two wait actions carry their own wait time, the others are hardware, state or log");

  // 三个状态的轮询周期。
  Check (HrxSignalStatePollMs (HRX_SIG_STATE_IDLE) == HRX_SIG_IDLE_POLL_MS &&
         HrxSignalStatePollMs (HRX_SIG_STATE_WAIT) == HRX_SIG_WAIT_POLL_MS &&
         HrxSignalStatePollMs (HRX_SIG_STATE_LOCKED) == HRX_SIG_LOCKED_POLL_MS,
         "the poll period of the three states");

  // 信号描述的更新：锁定时写入解码结果，无信号时整份清零，代号每次变化加 1。
  memset (&sig, 0, sizeof (sig));
  memset (&decoded, 0, sizeof (decoded));
  decoded.Locked = 1u;
  decoded.Width = 1920u;
  decoded.Height = 1080u;
  HrxSignalPublish (&sig, &decoded, 1u);
  ok = (sig.Locked == 1u) && (sig.Width == 1920u) && (sig.Height == 1080u) &&
       (sig.Generation == 1u);
  HrxSignalPublish (&sig, &decoded, 0u);
  ok = ok && (sig.Locked == 0u) && (sig.Width == 0u) && (sig.Height == 0u) &&
       (sig.Generation == 2u);
  Check (ok, "the description is written on lock and cleared on no signal, the generation grows by one");

  // 代号：每次变化加 1，到 0xFFFFFFFF 后回到 1。
  Check (HrxSignalNextGeneration (0u) == 1u && HrxSignalNextGeneration (7u) == 8u &&
         HrxSignalNextGeneration (0xFFFFFFFFu) == 1u,
         "the generation grows by one and wraps to 1");
}

// KeWaitForMultipleObjects 的 WaitAny 的模型：返回下标最小的已置位对象，都没有置位时返回
// STATUS_TIMEOUT（0x102）。
static uint32_t
WaitAnyModel (const uint32_t *Signaled, uint32_t Count)
{
  uint32_t i;

  for (i = 0u; i < Count; i++) {
    if (Signaled[i] != 0u) {
      return i;
    }
  }
  return 0x102u;
}

// 信号线程的退出（hrx_calc.h 的 HrxSignalWake 与 HrxWaitRemainingMs）：醒来之后的处置与等线程
// 退出的时限。开发板实测（禁用设备一直不返回时取的 live 转储与随后重启时 0x9F 的完整转储，同一次
// 开机）：设备上下文的 SignalExitRequested 为 1，退出事件与 5V 变化事件的 SignalState 都为 1，
// 诊断请求事件为 0；5V 变化事件当时是手动复位的，5V 中断只来过 1 次（FiveVIrqCount 1）之后
// 一直置位。线程在主循环里空转，KernelTime 7:32 与 14:13，与禁用开始以来的时长相同。
void
TestSignalExit (void)
{
  uint32_t signaled[HRX_SIG_WAIT_COUNT];
  uint32_t exitRequested;
  uint32_t pass;

  Section ("signal exit");

  Check (HRX_SIG_WAIT_EXIT == 0u && HRX_SIG_WAIT_FIVEV == 1u && HRX_SIG_WAIT_REQUEST == 2u &&
         HRX_SIG_WAIT_COUNT == 3u,
         "wait array: exit first (WaitAny reports the lowest signaled index), then 5V, then request");

  // 开发板实测的事件状态：退出与 5V 变化都置位、诊断请求未置位，退出请求为 1。
  signaled[HRX_SIG_WAIT_EXIT] = 1u;
  signaled[HRX_SIG_WAIT_FIVEV] = 1u;
  signaled[HRX_SIG_WAIT_REQUEST] = 0u;
  Check (WaitAnyModel (signaled, HRX_SIG_WAIT_COUNT) == HRX_SIG_WAIT_EXIT &&
         HrxSignalWake (WaitAnyModel (signaled, HRX_SIG_WAIT_COUNT), 1u) == HRX_SIG_WAKE_EXIT,
         "board dump: exit requested 1, exit and 5V events both signaled -> the wait reports exit, the thread exits");

  // 等待报告的不是退出事件（例如 5V 变化先满足了等待），退出请求已置位时仍然退出。
  Check (HrxSignalWake (HRX_SIG_WAIT_FIVEV, 1u) == HRX_SIG_WAKE_EXIT &&
         HrxSignalWake (HRX_SIG_WAIT_REQUEST, 1u) == HRX_SIG_WAKE_EXIT &&
         HrxSignalWake (0x102u, 1u) == HRX_SIG_WAKE_EXIT,
         "exit requested: the thread exits whatever the wait reports (5V, request, timeout 0x102)");
  Check (HrxSignalWake (HRX_SIG_WAIT_EXIT, 0u) == HRX_SIG_WAKE_EXIT &&
         HrxSignalWake (HRX_SIG_WAIT_FIVEV, 0u) == HRX_SIG_WAKE_FIVEV &&
         HrxSignalWake (HRX_SIG_WAIT_REQUEST, 0u) == HRX_SIG_WAKE_ROUND &&
         HrxSignalWake (0x102u, 0u) == HRX_SIG_WAKE_ROUND,
         "no exit request: exit event -> exit, 5V -> debounce round, request and timeout -> round");

  // 卡在等待中：5V 变化事件一直置位（开发板上的情形），主循环第 3 圈收到退出请求，同一圈退出。
  signaled[HRX_SIG_WAIT_EXIT] = 0u;
  signaled[HRX_SIG_WAIT_FIVEV] = 1u;
  signaled[HRX_SIG_WAIT_REQUEST] = 0u;
  exitRequested = 0u;
  for (pass = 0u; pass < 100u; pass++) {
    if (pass == 2u) {
      exitRequested = 1u;
      signaled[HRX_SIG_WAIT_EXIT] = 1u;
    }
    if (HrxSignalWake (WaitAnyModel (signaled, HRX_SIG_WAIT_COUNT), exitRequested) == HRX_SIG_WAKE_EXIT) {
      break;
    }
  }
  Check (pass == 2u, "the 5V event left signaled: the loop exits in the pass of the exit request (pass %u, want 2)",
         pass);

  // 等线程退出的时限自退出请求起算。开发板实测（关机）：自 850989 ms 起算，先同步落盘、再等 2000 ms 的次序要到
  // 855795 ms 才结束（4806 ms，落盘约 2806 ms）。因此先发退出请求、不在中间落盘，按同样的时刻
  // 算，等待最晚在请求后 2000 ms 结束。
  Check (HrxWaitRemainingMs (850990u, 850990u, HRX_TEARDOWN_THREAD_WAIT_MS) == 2000u &&
         HrxWaitRemainingMs (850990u + 500u, 850990u, HRX_TEARDOWN_THREAD_WAIT_MS) == 1500u,
         "the wait for the thread counts from the exit request: 2000 ms at once, 1500 ms after 500 ms");
  Check (HrxWaitRemainingMs (850990u + 2806u, 850990u, HRX_TEARDOWN_THREAD_WAIT_MS) == 0u &&
         HrxWaitRemainingMs (855795u, 850990u, HRX_TEARDOWN_THREAD_WAIT_MS) == 0u,
         "board shutdown times: 2806 ms or 4805 ms after the request nothing is left to wait (only a poll)");
  Check (HrxWaitRemainingMs (0x00000100u, 0xFFFFFF00u, HRX_TEARDOWN_THREAD_WAIT_MS) == 1488u,
         "across the 32-bit wrap: 512 ms elapsed, 1488 ms left");
}

// 计划的五项是否等于期望值。
static int
TeardownIs (const HRX_TEARDOWN_PLAN *Plan, uint32_t PowerOff, uint32_t KeepGate, uint32_t ReleaseGate,
            uint32_t Unmap, uint32_t FreeContext)
{
  return Plan->PowerOff == PowerOff && Plan->KeepGate == KeepGate && Plan->ReleaseGate == ReleaseGate &&
         Plan->Unmap == Unmap && Plan->FreeContext == FreeContext;
}

// 收尾序列的计划（hrx_calc.h 的 HrxTeardownNeedGate 与 HrxTeardownPlan）：信号线程卡在等待中、
// 没有在时限内退出时，停止设备、移除、进入 D3 与关机通知各自的处置；线程已退出的几种作对照。
// 开发板实测（禁用一直不返回时的 live 转储）：控制器状态 1（IDLE）、状态机 2（LOCKED）、单飞闸空闲
// （HrxDiagPowerInFlight 0）、线程没有退出——按这一组，收尾取得到闸。
void
TestTeardown (void)
{
  HRX_TEARDOWN_PLAN plan;

  Section ("teardown");

  // 时限：等线程与等闸各有上限，加起来远小于开发板 0x9F 里系统等即插即用锁的 300 秒（参数 2 为 0x12C）。
  Check (HRX_TEARDOWN_THREAD_WAIT_MS == 2000u && HRX_TEARDOWN_GATE_WAIT_MS == 2000u &&
         HRX_TEARDOWN_THREAD_WAIT_MS + HRX_TEARDOWN_GATE_WAIT_MS < 0x12Cu * 1000u,
         "each teardown waits at most 2000 ms for the thread and 2000 ms for the gate (board 0x9F limit 0x12C s)");

  // 线程阻塞、控制器 IDLE（开发板实测）：要取闸；取到时撤销 HPD、下电，闸留着挡住线程。
  Check (HrxTeardownNeedGate (0u, 0u) == 1u && HrxTeardownNeedGate (0u, 1u) == 1u,
         "thread stuck: the gate is taken whether the controller is IDLE or OFF");
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 0u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 1u, 0u, 1u, 0u),
         "stop, thread stuck, gate taken: HPD revoke and power off, gate kept, mappings released");
  HrxTeardownPlan (HRX_TEARDOWN_REMOVE, 0u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 1u, 0u, 0u, 0u),
         "remove, thread stuck, gate taken: power off, gate kept, the context (with the mappings) goes to the thread");
  HrxTeardownPlan (HRX_TEARDOWN_KEEP, 0u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 1u, 0u, 0u, 0u),
         "D3 and shutdown, thread stuck, gate taken: power off, gate kept, mappings and context kept");

  // 线程阻塞、闸取不到（线程或诊断请求卡在一次访问里）：三条路径都不访问硬件，移除仍不释放上下文。
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 0u, 0u, 0u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 0u, 0u),
         "stop, thread stuck, gate busy: no hardware access, mappings kept");
  HrxTeardownPlan (HRX_TEARDOWN_REMOVE, 0u, 0u, 0u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 0u, 0u),
         "remove, thread stuck, gate busy: no hardware access, the context goes to the thread");
  HrxTeardownPlan (HRX_TEARDOWN_KEEP, 0u, 0u, 0u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 0u, 0u),
         "D3 and shutdown, thread stuck, gate busy: HPD and power left as they are");

  // 线程阻塞、上一次收尾已经持闸下电（闸留着）：再次收尾不再下电，闸照样留着。
  HrxTeardownPlan (HRX_TEARDOWN_KEEP, 0u, 1u, 1u, &plan);
  Check (TeardownIs (&plan, 0u, 1u, 0u, 0u, 0u),
         "thread still stuck after an earlier fenced power off: nothing to power off, gate still kept");

  // 对照：线程已退出。控制器 OFF 时不取闸，停止设备解除映射。
  Check (HrxTeardownNeedGate (1u, 1u) == 0u && HrxTeardownNeedGate (1u, 0u) == 1u,
         "thread gone: the gate is taken only when the controller is not OFF");
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 1u, 0u, 1u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 1u, 0u),
         "stop, thread gone, controller OFF: no gate, no power off, mappings released");
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 1u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 0u, 1u, 1u, 0u),
         "stop, thread gone, gate taken: power off, gate released, mappings released");
  HrxTeardownPlan (HRX_TEARDOWN_REMOVE, 1u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 0u, 1u, 0u, 1u),
         "remove, thread gone, gate taken: power off, gate released, the context is freed");
  HrxTeardownPlan (HRX_TEARDOWN_KEEP, 1u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 0u, 1u, 0u, 0u),
         "D3 and shutdown, thread gone, gate taken: power off, gate released, mappings kept");

  // 线程已退出、闸被诊断请求占着超过时限：不下电；停止设备不解除映射（诊断请求还可能访问寄存器）。
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 1u, 0u, 0u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 0u, 0u),
         "stop, thread gone, gate busy with a request: no power off, mappings kept");

  // 线程在上一次超时之后退出了（闸是上一次留下的，控制器已下电）：这一次放闸并解除映射。
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 1u, 1u, 1u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 1u, 1u, 0u),
         "the thread exited after an earlier timeout: the kept gate is released, mappings released");
}

// 停用、移除、进入 D3 与关机路径上其余几处等待的时限（hrx_calc.h 的 HRX_CACHE_WORKER_WAIT_MS
// 一段）与轮询判定 HrxPollStep、释放判定 HrxAsyncMayRelease。输入是模拟时钟上的退出时刻（不是
// 开发板读数：这几处等待在开发板上还没有超时过）；回绕一组从 0xFFFFFF00 起算，跨过 32 位毫秒数
// 的回绕点。
void
TestTeardownWaits (void)
{
  uint32_t exitMs = 0u;
  uint32_t r;

  Section ("teardown waits");
  Check (HRX_CACHE_WORKER_WAIT_MS == 2000u && HRX_AUDIO_IF_IDLE_WAIT_MS == 2000u &&
         HRX_LOG_DETACH_WAIT_MS == 2000u && HRX_LOG_FILE_MUTEX_WAIT_MS == 1000u,
         "cache worker 2000 ms, audio status work item 2000 ms, log flush work item 2000 ms, log mutex 1000 ms");
  Check (HRX_PATH_MUTEX_NOTE_MS == HRX_TEARDOWN_THREAD_WAIT_MS + HRX_TEARDOWN_GATE_WAIT_MS &&
         HRX_PATH_MUTEX_NOTE_MS == 4000u,
         "the sequence mutex note comes after 4000 ms, the longest bounded hold (thread 2000 + gate 2000)");
  Check (HRX_CACHE_WORKER_WAIT_MS + HRX_AUDIO_IF_IDLE_WAIT_MS + HRX_LOG_DETACH_WAIT_MS +
         2u * HRX_LOG_FILE_MUTEX_WAIT_MS + HRX_TEARDOWN_THREAD_WAIT_MS + 2u * HRX_TEARDOWN_GATE_WAIT_MS <
         0x12Cu * 1000u,
         "all teardown limits of one removal together (14000 ms) stay far below the board 0x9F limit 0x12C s");

  // 一步判定：先看条件再看时限；恰在时限那一刻满足的算满足。
  Check (HrxPollStep (1u, 100u, 100u, 2000u) == HRX_POLL_DONE, "done at 0 ms -> DONE");
  Check (HrxPollStep (0u, 100u, 100u, 2000u) == HRX_POLL_AGAIN, "not done at 0 ms -> AGAIN");
  Check (HrxPollStep (0u, 100u + 1999u, 100u, 2000u) == HRX_POLL_AGAIN, "not done at 1999 ms -> AGAIN");
  Check (HrxPollStep (0u, 100u + 2000u, 100u, 2000u) == HRX_POLL_TIMEOUT, "not done at 2000 ms -> TIMEOUT");
  Check (HrxPollStep (1u, 100u + 2000u, 100u, 2000u) == HRX_POLL_DONE,
         "done exactly at 2000 ms -> DONE (the condition is checked before the limit)");
  Check (HrxPollStep (0u, 0xFFFFFF00u + 1999u, 0xFFFFFF00u, 2000u) == HRX_POLL_AGAIN &&
         HrxPollStep (0u, 0xFFFFFF00u + 2000u, 0xFFFFFF00u, 2000u) == HRX_POLL_TIMEOUT,
         "across the 32-bit wrap (since 0xFFFFFF00): AGAIN at 1999 ms, TIMEOUT at 2000 ms");

  // 缓存更新工作项的等待（1 ms 一步）：37 ms 退出 -> 37 ms 判 DONE；一直不退出 -> 2000 ms 判 TIMEOUT。
  r = PollRun (5000u, 1u, HRX_CACHE_WORKER_WAIT_MS, 37u, &exitMs);
  Check (r == HRX_POLL_DONE && exitMs == 37u, "cache worker exits at 37 ms: DONE after 37 ms (got %u at %u)", r, exitMs);
  r = PollRun (5000u, 1u, HRX_CACHE_WORKER_WAIT_MS, 0xFFFFFFFFu, &exitMs);
  Check (r == HRX_POLL_TIMEOUT && exitMs == 2000u, "cache worker never exits: TIMEOUT after 2000 ms (got %u at %u)",
         r, exitMs);
  // 日志落盘工作项的等待（10 ms 一步）：37 ms 退出 -> 下一步 40 ms 判 DONE；不退出 -> 2000 ms 判 TIMEOUT；
  // 跨回绕同样 2000 ms。
  r = PollRun (5000u, 10u, HRX_LOG_DETACH_WAIT_MS, 37u, &exitMs);
  Check (r == HRX_POLL_DONE && exitMs == 40u, "log flush item exits at 37 ms: DONE at the 40 ms step (got %u at %u)",
         r, exitMs);
  r = PollRun (0xFFFFFF00u, 10u, HRX_LOG_DETACH_WAIT_MS, 0xFFFFFFFFu, &exitMs);
  Check (r == HRX_POLL_TIMEOUT && exitMs == 2000u,
         "log flush item never exits, clock wraps during the wait: TIMEOUT after 2000 ms (got %u at %u)", r, exitMs);

  // 释放判定：只有执行体已退出才释放；超时（或还在等）一律保留它会访问的资源。
  Check (HrxAsyncMayRelease (HRX_POLL_DONE) == 1u, "executor exited: its work item / object / context may be freed");
  Check (HrxAsyncMayRelease (HRX_POLL_TIMEOUT) == 0u && HrxAsyncMayRelease (HRX_POLL_AGAIN) == 0u,
         "executor still running at the limit: everything it may touch is kept (leaked), not freed");

  // 专用高优先级唤醒线程的停止上限与引脚关闭排空上限，以及计入唤醒线程停止上限后的单次移除总上限。
  Check (HRX_PIN_KICK_WAIT_MS == 2000u && HRX_PIN_KICK_DRAIN_WAIT_MS == 2000u &&
         HRX_CACHE_WORKER_WAIT_MS + HRX_AUDIO_IF_IDLE_WAIT_MS + HRX_LOG_DETACH_WAIT_MS +
         2u * HRX_LOG_FILE_MUTEX_WAIT_MS + HRX_TEARDOWN_THREAD_WAIT_MS + 2u * HRX_TEARDOWN_GATE_WAIT_MS +
         HRX_PIN_KICK_WAIT_MS < 300000u,
         "pin kick stop 2000 ms, pin close drain 2000 ms, removal limits with pin kick (16000 ms) < 300000 ms (300 s)");
}

// =====================================================================================================================
// 锁定后的比较（hrx_calc.h 的 HrxSignalTimingDiff）。输入是开发板实测的三份原始读数：同一路
// 1920x1080 信号源，诊断路径一次、信号线程两次（读数原样抄自 hrxdiag signal 的 raw reads）。
// 三份之间 DMA_STATUS11 的 [31:9]、行同步宽与 TMDS 时钟不同，旧的比较（DMA_STATUS2 与
// DMA_STATUS11 整个寄存器字）把它们判为信号变化，锁定后反复丢锁。
// =====================================================================================================================

void
TestSignalCompare (void)
{
  HRX_SIGNAL     a, b, c, now;
  HRX_SIGNAL_RAW raw;
  HRX_SIG_DIFF   d;

  Section ("signal compare");

  HrxSignalDecode (&BoardRawDiag, &a);
  HrxSignalDecode (&BoardRawThread, &b);
  HrxSignalDecode (&BoardRawThread2, &c);

  // 三份读数的寄存器字确实不同：旧的比较按整个寄存器字判定，会判为信号变化。
  Check (BoardRawDiag.DmaStatus11 != BoardRawThread2.DmaStatus11 &&
         BoardRawDiag.DmaStatus4 != BoardRawThread.DmaStatus4 &&
         BoardRawDiag.CmuTmdsQpClkFreq != BoardRawThread2.CmuTmdsQpClkFreq,
         "board readings: DMA_STATUS11 0x01111020 / 0x00222220, h sync 48 / 44, TMDS 37126 / 37088 differ");
  Check (a.HSync == 48u && b.HSync == 44u && a.HFrontPorch == 84u && b.HFrontPorch == 88u &&
         a.PixelClock == 148504000ull && c.PixelClock == 148352000ull &&
         a.ColorFormat == c.ColorFormat && a.BitDepth == c.BitDepth && a.Interlaced == c.Interlaced,
         "board readings decode to the same 1920x1080 RGB 24-bit, only h sync, h front and pixel clock move");

  // 稳定信号：三份两两比较都相同，不判为信号变化。
  Check (HrxSignalTimingDiff (&a, &b, &d) == HRX_SIG_DIFF_NONE && d.Field == HRX_SIG_DIFF_NONE,
         "board: diag reading vs thread reading (h sync 48 vs 44) -> no difference");
  Check (HrxSignalTimingDiff (&a, &c, &d) == HRX_SIG_DIFF_NONE,
         "board: DMA_STATUS11 upper bits and TMDS 37126 vs 37088 (0.1%%) -> no difference");
  Check (HrxSignalTimingDiff (&b, &c, &d) == HRX_SIG_DIFF_NONE &&
         HrxSignalTimingDiff (&c, &a, &d) == HRX_SIG_DIFF_NONE,
         "board: the other pairs, both directions -> no difference");

  // 720p 行总长 1648 与 1652 交替（开发板实测）：锁定在任一读数上，之后交替的读数都不丢锁。
  {
    HRX_SIGNAL     p720a, p720b, locked;
    uint32_t       k, lost = 0u;

    HrxSignalDecode (&BoardRaw720a, &p720a);
    HrxSignalDecode (&BoardRaw720b, &p720b);
    Check (p720a.Width == 1280u && p720a.Height == 720u && p720a.HTotal == 1652u && p720b.HTotal == 1648u &&
           p720a.VTotal == 750u && p720b.VTotal == 750u,
           "board 720p readings decode to 1280x720, h total 1652 / 1648, v total 750");
    Check (HrxSignalTimingDiff (&p720a, &p720b, &d) == HRX_SIG_DIFF_NONE &&
           HrxSignalTimingDiff (&p720b, &p720a, &d) == HRX_SIG_DIFF_NONE,
           "board 720p: h total locked 1652, now 1648 (and reverse) -> no difference");
    locked = p720b;
    for (k = 0u; k < 150u; k++) {
      if (HrxSignalTimingDiff (&locked, ((k & 1u) != 0u) ? &p720a : &p720b, &d) != HRX_SIG_DIFF_NONE) {
        lost++;
      }
    }
    Check (lost == 0u, "board 720p: 150 alternating readings after the lock -> no unlock (lost %u)", lost);

    // 容差的边界：1650 的 1% 是 16.5，相差 16 不算不同，相差 17 算不同。
    locked.HTotal = 1650u;
    now = locked;
    now.HTotal = 1666u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_NONE, "h total 1650 -> 1666 (0.97%%) -> no difference");
    now.HTotal = 1667u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_HTOTAL && d.Locked == 1650ull && d.Now == 1667ull,
           "h total 1650 -> 1667 (1.03%%) -> differs with both values");
    now.HTotal = 1633u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_HTOTAL, "h total 1650 -> 1633 -> differs");
    now = locked;
    now.VTotal = 757u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_NONE, "v total 750 -> 757 (0.93%%) -> no difference");
    now.VTotal = 758u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_VTOTAL, "v total 750 -> 758 (1.07%%) -> differs");

    // 分辨率真的改了要重锁：720p 锁定后信号源改为 1080p60（开发板实测的 1080p 读数），报宽；
    // 1080p 锁定后改为 720p 同样报宽；720p60 改为 720p50（行总长 1980），报行总长。
    Check (HrxSignalTimingDiff (&p720b, &a, &d) == HRX_SIG_DIFF_WIDTH && d.Locked == 1280ull && d.Now == 1920ull,
           "720p -> 1080p: width differs, locked 1280, now 1920");
    Check (HrxSignalTimingDiff (&a, &p720a, &d) == HRX_SIG_DIFF_WIDTH && d.Locked == 1920ull && d.Now == 1280ull,
           "1080p -> 720p: width differs, locked 1920, now 1280");
    now = p720b;
    now.HTotal = 1980u;
    Check (HrxSignalTimingDiff (&p720b, &now, &d) == HRX_SIG_DIFF_HTOTAL && d.Now == 1980ull,
           "720p60 -> 720p50: h total 1648 -> 1980 differs");
    now = a;
    now.HTotal = 2750u;
    a.HTotal = 2640u;
    Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_HTOTAL,
           "1080p25 -> 1080p24: h total 2640 -> 2750 (4%%) differs");
    a.HTotal = 2200u;
  }

  // 真实的分辨率变化：信号源改为 1280x800（DMA_STATUS2 0x05000320），报宽与两边的值。
  raw = BoardRawThread2;
  raw.DmaStatus2 = 0x05000320u;
  HrxSignalDecode (&raw, &now);
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_WIDTH && d.Locked == 1920ull && d.Now == 1280ull,
         "1920x1080 -> 1280x800: width differs, locked 1920, now 1280");
  now = a;
  now.Height = 720u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_HEIGHT && d.Locked == 1080ull && d.Now == 720ull,
         "height 1080 -> 720: height differs with both values");

  // 真实的帧率变化：1080p50 的行总长 2640，报行总长；1080p30 总长相同、像素时钟减半，报像素时钟。
  now = a;
  now.HTotal = 2640u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_HTOTAL && d.Locked == 2200ull && d.Now == 2640ull,
         "1080p60 -> 1080p50: h total 2200 -> 2640 differs");
  now = a;
  now.PixelClock = 74250000ull;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_PIXEL_CLOCK &&
         d.Locked == 148504000ull && d.Now == 74250000ull,
         "1080p60 -> 1080p30: pixel clock 148504000 -> 74250000 Hz differs");
  now = a;
  now.VTotal = 1250u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_VTOTAL, "v total 1125 -> 1250 differs");

  // 其余精确比较的字段。
  now = a;
  now.Interlaced = 1u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_INTERLACED, "progressive -> interlaced differs");
  now = a;
  now.ColorFormat = HRX_COLOR_FMT_422;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_COLOR_FORMAT && d.Now == HRX_COLOR_FMT_422,
         "RGB -> 4:2:2 differs");
  now = a;
  now.BitDepth = 30u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_BIT_DEPTH && d.Locked == 24ull && d.Now == 30ull,
         "24-bit -> 30-bit differs");
  now = a;
  now.DviMode = 1u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_DVI_MODE, "HDMI -> DVI differs");

  // 不参与比较的字段：同步宽、前后沿、量化范围、VIC、代号。
  now = a;
  now.HSync = 60u;
  now.VFrontPorch = 9u;
  now.HBackPorch = 100u;
  now.QuantRange = HRX_RANGE_LIMITED;
  now.Vic = 0u;
  now.Generation = 99u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_NONE,
         "sync, porches, range, VIC and generation are not compared");

  // 像素时钟的容差边界：相差正好 1% 不算不同，多 1 Hz 即不同。
  a.PixelClock = 148500000ull;
  now = a;
  now.PixelClock = 148500000ull + 1485000ull;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_NONE, "pixel clock +1%% exactly -> no difference");
  now.PixelClock = 148500000ull + 1485001ull;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_PIXEL_CLOCK, "pixel clock +1%% + 1 Hz -> differs");
  now.PixelClock = 148500000ull - 1485001ull;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_PIXEL_CLOCK, "pixel clock -1%% - 1 Hz -> differs");

  // 字段名（日志行用）。
  Check (strcmp (HrxSignalDiffName (HRX_SIG_DIFF_WIDTH), "width") == 0 &&
         strcmp (HrxSignalDiffName (HRX_SIG_DIFF_PIXEL_CLOCK), "pixel clock") == 0 &&
         strcmp (HrxSignalDiffName (HRX_SIG_DIFF_NONE), "none") == 0 &&
         strcmp (HrxSignalDiffName (99u), "none") == 0,
         "field names for the log line");
}

// =====================================================================================================================
// 一轮的提交（hrx_calc.h 的 HrxSignalCommit）：状态与信号描述同一轮写入，状态为 LOCKED 时
// 信号描述一定是已锁定的读数。开发板上见过的不一致：状态 LOCKED、信号描述为空（复位数据通路
// 之后重读的那一份没有通过，此时仍转入 LOCKED）。
// =====================================================================================================================

// WAIT 状态下三个锁定条件都满足、有 5V 的输入。
static void
BuildLockedWaitInput (HRX_SIG_INPUT *In, uint32_t TimingValid)
{
  BuildStateInput (In, HRX_SIG_STATE_WAIT);
  In->FiveV = 1u;
  In->LockTmdsValid = 1u;
  In->LockDma = 1u;
  In->LockTmdsClock = 1u;
  In->TimingValid = TimingValid;
}

void
TestSignalCommit (void)
{
  HRX_SIG_INPUT  in;
  HRX_SIG_OUTPUT out;
  HRX_SIG_COMMIT c;
  HRX_SIGNAL     shared;
  HRX_SIGNAL     locked;

  Section ("signal commit");

  // WAIT：复位之前的读数通过，转换给出 LOCKED。
  BuildLockedWaitInput (&in, 1u);
  in.FailCount = 3u;
  HrxSignalTransition (&in, &out);
  Check (out.NextState == HRX_SIG_STATE_LOCKED, "WAIT with lock and valid timing: the transition says LOCKED");

  // 复位之后重读的那一份没有通过：留在 WAIT，计数不变，不发布。
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_WAIT && c.Publish == HRX_SIG_PUBLISH_NONE && c.FailCount == 3u &&
         c.TimingRetry == 0u && c.NextWaitMs == HRX_SIG_WAIT_POLL_MS,
         "the reading after the reset fails: stay in WAIT, counters kept, nothing published");

  // 通过：进入 LOCKED 并发布，计数清零。
  HrxSignalCommit (&in, &out, 1u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_LOCKED && c.Publish == HRX_SIG_PUBLISH_LOCKED && c.FailCount == 0u &&
         c.NextWaitMs == HRX_SIG_LOCKED_POLL_MS,
         "the reading after the reset passes: LOCKED and published");

  // 合理性重读那一行：重读通过即进入 LOCKED；不通过照转换的输出留在 WAIT、重读次数加 1。
  BuildLockedWaitInput (&in, 0u);
  in.TimingRetry = 4u;
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 1u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_LOCKED && c.Publish == HRX_SIG_PUBLISH_LOCKED && c.TimingRetry == 0u,
         "timing re-read row, the decode passes: LOCKED and published, re-read count cleared");
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_WAIT && c.Publish == HRX_SIG_PUBLISH_NONE && c.TimingRetry == 5u,
         "timing re-read row, the decode fails: WAIT, re-read count 5, nothing published");

  // LOCKED 信号变化：清信号描述，转 WAIT。
  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.SignalChanged = HRX_SIG_CHG_TIMING_DIFF;
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 1u, &c);
  Check (c.State == HRX_SIG_STATE_WAIT && c.Publish == HRX_SIG_PUBLISH_CLEAR,
         "LOCKED, signal changed: WAIT and the description cleared in the same commit");

  // LOCKED 去抖后没有 5V：清信号描述，转 IDLE。
  in.FiveV = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 1u, &c);
  Check (c.State == HRX_SIG_STATE_IDLE && c.Publish == HRX_SIG_PUBLISH_CLEAR,
         "LOCKED, no 5V: IDLE and the description cleared");

  // LOCKED 稳定：仍是 LOCKED，信号描述不动。
  in.FiveV = 1u;
  in.SignalChanged = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_LOCKED && c.Publish == HRX_SIG_PUBLISH_NONE &&
         c.NextWaitMs == HRX_SIG_LOCKED_POLL_MS,
         "LOCKED steady: still LOCKED, the description untouched");

  // 开发板的那一次：信号变化后描述已清空（代号为偶数 218），复位之后重读的那一份不通过——
  // 提交后状态不是 LOCKED；下一轮通过后状态 LOCKED 且描述是开发板读数 1920x1080。
  memset (&shared, 0, sizeof (shared));
  shared.Generation = 217u;
  HrxSignalPublish (&shared, &shared, 0u);
  BuildLockedWaitInput (&in, 1u);
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (shared.Generation == 218u && shared.Locked == 0u && c.State != HRX_SIG_STATE_LOCKED,
         "board case: generation 218, description empty -> the state is not LOCKED");
  HrxSignalDecode (&BoardRawThread2, &locked);
  HrxSignalCommit (&in, &out, 1u, 0u, &c);
  if (c.Publish == HRX_SIG_PUBLISH_LOCKED) {
    HrxSignalPublish (&shared, &locked, 1u);
  }
  Check (c.State == HRX_SIG_STATE_LOCKED && shared.Locked == 1u && shared.Width == 1920u &&
         shared.Height == 1080u && shared.PixelClock == 148352000ull && shared.Generation == 219u,
         "board case: next round passes -> LOCKED with 1920x1080, pixel clock 148352000 Hz, generation 219");
}

// =====================================================================================================================
// 子模块初始化与 PHY 配置失败（hrx_calc.h 的 HrxSignalPhyFailed）：这一轮改按"等待锁定失败"
// 处理，不等锁定上限。三个锁定条件取开发板实测的 1080p 读数；开发板上 PHY 一直全部成功
// （controller/testing.md 的"验证记录"一节），失败的 PHY 结果是设想的，计数与重试间隔按修法算出。
// =====================================================================================================================
void
TestSignalPhyFail (void)
{
  HRX_SIG_INPUT      in;
  HRX_SIG_OUTPUT     out;
  HRX_SIG_COMMIT     c;
  HRX_LOCK_CONDITION lock;

  Section ("signal phy fail");

  // IDLE 去抖后有 5V 那一行（置 HPD、子模块初始化、POWERPROVIDED、PHY 配置）里的 PHY 失败。
  // 失败处理把动作列表整份换掉：按拔出处理、撤销 HPD、只在第一次写原因。
  HrxSignalLockCondition (&BoardRawDiag, &lock);
  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  in.LockTmdsValid = lock.TmdsValidStable;
  in.LockDma = lock.DmaLock;
  in.LockTmdsClock = lock.TmdsClockLocked;
  in.ElapsedMs = 0u;
  in.TimingRetry = 0u;

  in.FailCount = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD && out.Action[2] == HRX_SIG_ACT_LOG_REASON &&
         out.FailCount == 1u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_RETRY_MS && out.Reason == HRX_SIG_REASON_PHY &&
         out.TimingRetry == 0u,
         "first failure: unplug, clear HPD, log the reason; count 1, IDLE, retry 200 ms, reason 14");

  // 连续失败：原因只在第一次写；第 5 次起改为 1 秒后重试。
  in.FailCount = 3u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  Check (out.ActionCount == 2u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.FailCount == 4u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_RETRY_MS && out.Reason == HRX_SIG_REASON_PHY &&
         out.TimingRetry == 0u,
         "fourth failure: unplug and clear HPD only; count 4, IDLE, retry 200 ms");

  in.FailCount = 4u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  Check (out.ActionCount == 2u && out.FailCount == 5u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_RETRY_BACKOFF_MS && out.Reason == HRX_SIG_REASON_PHY &&
         out.TimingRetry == 0u,
         "fifth failure: count 5, IDLE, retry 1000 ms");

  in.FailCount = 7u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  Check (out.ActionCount == 2u && out.FailCount == 8u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_RETRY_BACKOFF_MS && out.Reason == HRX_SIG_REASON_PHY &&
         out.TimingRetry == 0u,
         "eighth failure: count 8, IDLE, retry 1000 ms");

  // 提交：IDLE 那一行失败后按一次失败处理，没有执行过"清信号描述"，不发布。
  in.FailCount = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_IDLE && c.FailCount == 1u && c.TimingRetry == 0u &&
         c.NextWaitMs == HRX_SIG_RETRY_MS && c.Publish == HRX_SIG_PUBLISH_NONE,
         "commit after an IDLE-row failure: IDLE, count 1, retry 200 ms, nothing published");

  // LOCKED 信号变化那一行的失败：本轮已执行"清信号描述"，提交时发布无信号。
  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.SignalChanged = HRX_SIG_CHG_TIMING_DIFF;
  in.FailCount = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 1u, &c);
  Check (c.State == HRX_SIG_STATE_IDLE && c.FailCount == 1u && c.NextWaitMs == HRX_SIG_RETRY_MS &&
         c.Publish == HRX_SIG_PUBLISH_CLEAR,
         "commit after a LOCKED-row failure: IDLE, count 1, retry 200 ms, the description cleared");
}

// =====================================================================================================================
// 驱动计数、状态转换环与调试开关（hrx_calc.h 的 HrxSignalCount*、HrxSignalEvent*、HrxDebug*；
// controller/design.md 的"计数、事件环与调试开关"）。一轮按 hrx_signal.c 的次序走：转换、（PHY 失败时）
// 重排计划、提交、计数、按需写一项。锁定条件与时序摘要的真实输入是开发板实测的 1080p 读数
// （BoardRawDiag）。
// =====================================================================================================================

// 一轮：转换 → 可选的 PHY 失败 → 提交 → 计数 → 按需写一项。返回提交后的状态。
static uint32_t
CountRound (HRX_SIG_COUNTERS *C, HRX_SIG_EVENT_RING *R, HRX_SIG_INPUT *In, uint32_t PhyFail,
            uint32_t DecodeLocked, uint32_t Cleared, uint64_t Time, const HRX_SIGNAL_RAW *Raw,
            uint32_t Generation)
{
  HRX_SIG_OUTPUT     out;
  HRX_SIG_COMMIT     c;
  HRX_SIG_EVENT      e;
  HRX_SIGNAL         sig;
  HRX_LOCK_CONDITION lock;

  HrxSignalTransition (In, &out);
  if (PhyFail != 0u) {
    HrxSignalPhyFailed (In, &out);
  }
  HrxSignalCommit (In, &out, DecodeLocked, Cleared, &c);
  HrxSignalCountRound (C, In->State, c.State, out.Reason, c.Publish, In->FailCount, c.FailCount);
  if (HrxSignalEventDue (In->State, c.State, In->FailCount, c.FailCount) != 0u) {
    HrxSignalLockCondition (Raw, &lock);
    HrxSignalDecode (Raw, &sig);
    HrxSignalEventMake (&e, Time, In->State, c.State, out.Reason, &lock, &sig, Raw, Generation, In->FiveV,
                        c.FailCount);
    HrxSignalEventPush (R, &e);
  }
  In->State = c.State;
  In->FailCount = c.FailCount;
  In->TimingRetry = c.TimingRetry;
  return c.State;
}

void
TestSignalCounters (void)
{
  HRX_SIG_COUNTERS   c;
  HRX_SIG_EVENT_RING r;
  HRX_SIG_INPUT      in;
  HRX_SIG_OUTPUT     out;
  HRX_SIG_COMMIT     commit;
  HRX_SIGNAL         sig;
  HRX_LOCK_CONDITION lock;
  const HRX_SIG_EVENT *e;
  uint32_t           i;
  uint32_t           sum;
  uint32_t           expectLost[7];
  uint32_t           expectLock[4];

  Section ("signal counters");
  Check (sizeof (HRX_SIG_COUNTERS) == 104u && offsetof (HRX_SIG_COUNTERS, Lock) == 16u &&
         offsetof (HRX_SIG_COUNTERS, PhyFail) == 28u && offsetof (HRX_SIG_COUNTERS, FiveVLevel) == 32u &&
         offsetof (HRX_SIG_COUNTERS, LockLostBy) == 40u && HRX_SIG_REASON_COUNT == HRX_SIG_REASON_PHY + 2u,
         "HRX_SIG_COUNTERS: 104 bytes, Lock@16, PhyFail@28, FiveVLevel@32, LockLostBy[16]@40 (tools/hrxdiag.ps1)");

  // 5V：只计去抖结论的变化；起点是"没有 5V"。三次插拔各计一次上升、一次下降。
  memset (&c, 0, sizeof (c));
  HrxSignalCountFiveV (&c, 0u);
  Check (c.FiveVRise == 0u && c.FiveVFall == 0u, "5V absent from the start: nothing counted");
  for (i = 0u; i < 3u; i++) {
    HrxSignalCountFiveV (&c, 1u);
    HrxSignalCountFiveV (&c, 1u);
    HrxSignalCountFiveV (&c, 0u);
  }
  Check (c.FiveVRise == 3u && c.FiveVFall == 3u && c.FiveVLevel == 0u,
         "three plug cycles, each 5V level reported twice: rise 3, fall 3");
  HrxSignalCountFiveV (&c, 7u);
  Check (c.FiveVRise == 4u && c.FiveVLevel == 1u, "a non-zero level counts as present");

  // HPD：重复置位、重复撤销不计。
  HrxSignalCountHpd (&c, 0u);
  HrxSignalCountHpd (&c, 1u);
  HrxSignalCountHpd (&c, 1u);
  HrxSignalCountHpd (&c, 0u);
  HrxSignalCountHpd (&c, 0u);
  Check (c.HpdAssert == 1u && c.HpdRevoke == 1u, "HPD assert twice, revoke twice: one of each counted");

  // 一串真实的轮次：IDLE 有 5V → WAIT；等锁定超时 → IDLE（失败 1）；再进 WAIT 时 PHY 失败
  // → IDLE（失败 2，PHY）；再进 WAIT，锁定（读数为开发板实测的 1080p）；锁定后信号变化 → WAIT；
  // 再锁定；5V 消失 → IDLE。
  memset (&c, 0, sizeof (c));
  memset (&r, 0, sizeof (r));
  HrxSignalLockCondition (&BoardRawDiag, &lock);
  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  Check (CountRound (&c, &r, &in, 0u, 0u, 0u, 100u, &BoardRawDiag, 0u) == HRX_SIG_STATE_WAIT,
         "round 1: IDLE with 5V -> WAIT");
  in.ElapsedMs = HRX_SIG_LOCK_TIMEOUT_MS;
  Check (CountRound (&c, &r, &in, 0u, 0u, 0u, 200u, &BoardRawDiag, 0u) == HRX_SIG_STATE_IDLE &&
         c.LockFail == 1u && c.PhyFail == 0u && c.Lock == 0u,
         "round 2: WAIT without the three conditions past the limit -> IDLE, lock failures 1");
  in.ElapsedMs = 0u;
  Check (CountRound (&c, &r, &in, 1u, 0u, 0u, 300u, &BoardRawDiag, 0u) == HRX_SIG_STATE_IDLE &&
         c.LockFail == 2u && c.PhyFail == 1u,
         "round 3: IDLE -> WAIT, the PHY configuration fails -> IDLE, lock failures 2, PHY failures 1");
  (void) CountRound (&c, &r, &in, 0u, 0u, 0u, 400u, &BoardRawDiag, 0u);
  in.LockTmdsValid = lock.TmdsValidStable;
  in.LockDma = lock.DmaLock;
  in.LockTmdsClock = lock.TmdsClockLocked;
  in.TimingValid = 1u;
  Check (CountRound (&c, &r, &in, 0u, 1u, 0u, 500u, &BoardRawDiag, 1u) == HRX_SIG_STATE_LOCKED && c.Lock == 1u,
         "round 5: WAIT with the board 1080p reading, the decode passes -> LOCKED, locks 1");
  in.SignalChanged = HRX_SIG_CHG_TIMING_DIFF;
  Check (CountRound (&c, &r, &in, 0u, 0u, 1u, 600u, &BoardRawDiag, 2u) == HRX_SIG_STATE_WAIT &&
         c.LockLost == 1u && c.LockLostBy[HRX_SIG_REASON_SIGNAL_CHANGED] == 1u && c.LockFail == 2u,
         "round 6: LOCKED, the signal changes -> WAIT, lock losses 1 (signal changed), no lock failure");
  in.SignalChanged = 0u;
  (void) CountRound (&c, &r, &in, 0u, 1u, 0u, 700u, &BoardRawDiag, 3u);
  in.FiveV = 0u;
  Check (CountRound (&c, &r, &in, 0u, 0u, 1u, 800u, &BoardRawDiag, 4u) == HRX_SIG_STATE_IDLE &&
         c.Lock == 2u && c.LockLost == 2u && c.LockLostBy[HRX_SIG_REASON_NO_5V] == 1u,
         "round 8: LOCKED, 5V gone -> IDLE, locks 2, lock losses 2 (one signal changed, one no 5V)");
  // 没有转换的轮次不计也不记：IDLE 没有 5V。
  (void) CountRound (&c, &r, &in, 0u, 0u, 0u, 900u, &BoardRawDiag, 4u);
  for (sum = 0u, i = 0u; i < HRX_SIG_REASON_COUNT; i++) {
    sum += c.LockLostBy[i];
  }
  Check (sum == c.LockLost && r.Total == 8u && r.Count == 8u,
         "the per-reason lock losses add up to the total; 8 rounds changed something, 8 events");
  e = HrxSignalEventAt (&r, 2u);
  Check (e != NULL && e->OldState == HRX_SIG_STATE_IDLE && e->NewState == HRX_SIG_STATE_IDLE &&
         e->Reason == HRX_SIG_REASON_PHY && e->FailCount == 2u && e->Time == 300u,
         "event 2: IDLE -> IDLE, reason PHY, failure count 2 (recorded by the failure count, not the state)");
  e = HrxSignalEventAt (&r, 7u);
  Check (e != NULL && e->OldState == HRX_SIG_STATE_LOCKED && e->NewState == HRX_SIG_STATE_IDLE &&
         e->Reason == HRX_SIG_REASON_NO_5V && e->FiveV == 0u && e->Generation == 4u,
         "event 7: LOCKED -> IDLE, reason no 5V, 5V 0, generation 4");

  // 越界的原因码归入最后一格。
  memset (&c, 0, sizeof (c));
  HrxSignalCountRound (&c, HRX_SIG_STATE_LOCKED, HRX_SIG_STATE_WAIT, 99u, HRX_SIG_PUBLISH_CLEAR, 0u, 0u);
  Check (c.LockLost == 1u && c.LockLostBy[HRX_SIG_REASON_COUNT - 1u] == 1u && HrxSignalReasonSlot (14u) == 14u,
         "reason 99 is counted in the last slot; reason 14 (PHY) keeps its own slot");

  // 诊断 replug 的那个序列：LOCKED → 锁定条件消失 → WAIT → 重锁。核对动作、计数与代号：
  // 动作是停止 DMA、复位 axi、清信号描述、等 50 ms、重新初始化与 PHY；计数一次失锁（原因
  // SIGNAL_CHANGED）、一次重锁；代号每次发布加 1（失锁一次、重锁一次）。
  memset (&c, 0, sizeof (c));
  memset (&sig, 0, sizeof (sig));
  memset (&in, 0, sizeof (in));
  sig.Generation = 5u;
  HrxSignalLockCondition (&BoardRawDiag, &lock);
  in.State = HRX_SIG_STATE_LOCKED;
  in.FiveV = 1u;
  in.LockTmdsValid = 0u;   // 撤销 HPD 后信号源停发：三个锁定条件不再同时满足
  in.LockDma = 0u;
  in.LockTmdsClock = 0u;
  HrxSignalTransition (&in, &out);
  expectLost[0] = HRX_SIG_ACT_STOP_DMA;
  expectLost[1] = HRX_SIG_ACT_RESET_AXI;
  expectLost[2] = HRX_SIG_ACT_CLEAR_SIGNAL;
  expectLost[3] = HRX_SIG_ACT_DELAY_50MS;
  expectLost[4] = HRX_SIG_ACT_INIT_SUBMODULE;
  expectLost[5] = HRX_SIG_ACT_POWER_PROVIDED;
  expectLost[6] = HRX_SIG_ACT_PHY_CONFIG;
  Check (out.NextState == HRX_SIG_STATE_WAIT && out.Reason == HRX_SIG_REASON_SIGNAL_CHANGED &&
         ActionListIs (&out, expectLost, 7u),
         "replug sequence: LOCKED without the lock conditions -> WAIT, stop/reset/clear/50 ms/init/PHY");
  HrxSignalCommit (&in, &out, 0u, 0u, &commit);
  HrxSignalCountRound (&c, in.State, commit.State, out.Reason, commit.Publish, in.FailCount, commit.FailCount);
  HrxSignalPublish (&sig, &sig, 0u);
  Check (commit.State == HRX_SIG_STATE_WAIT && c.LockLost == 1u &&
         c.LockLostBy[HRX_SIG_REASON_SIGNAL_CHANGED] == 1u && sig.Generation == 6u,
         "replug sequence: one lock loss (signal changed); the published generation is 6");
  in.State = HRX_SIG_STATE_WAIT;
  in.ElapsedMs = 0u;
  in.LockTmdsValid = lock.TmdsValidStable;
  in.LockDma = lock.DmaLock;
  in.LockTmdsClock = lock.TmdsClockLocked;
  in.TimingValid = 1u;
  HrxSignalTransition (&in, &out);
  expectLock[0] = HRX_SIG_ACT_DATAPATH_RESET;
  expectLock[1] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
  expectLock[2] = HRX_SIG_ACT_DELAY_50MS;
  expectLock[3] = HRX_SIG_ACT_DECODE_TIMING;
  Check (out.NextState == HRX_SIG_STATE_LOCKED && ActionListIs (&out, expectLock, 4u),
         "replug sequence: WAIT with the three conditions -> LOCKED (datapath reset, AVI, 50 ms, decode)");
  HrxSignalCommit (&in, &out, 1u, 0u, &commit);
  HrxSignalCountRound (&c, in.State, commit.State, out.Reason, commit.Publish, in.FailCount, commit.FailCount);
  HrxSignalPublish (&sig, &sig, 1u);
  Check (commit.State == HRX_SIG_STATE_LOCKED && c.Lock == 1u && c.LockLost == 1u && sig.Generation == 7u,
         "replug sequence: one relock; the published generation is 7 (forward from 5)");

  // replug 的 pending/完成/超时纯函数：受理分支、低电平规整与就绪判断。
  Check (HrxReplugAccept (1u, 1u, 0u) == HRX_REPLUG_ACCEPT_OK &&
         HrxReplugAccept (0u, 0u, 0u) == HRX_REPLUG_ACCEPT_OFF &&
         HrxReplugAccept (1u, 0u, 0u) == HRX_REPLUG_ACCEPT_NO_THREAD &&
         HrxReplugAccept (1u, 1u, 1u) == HRX_REPLUG_ACCEPT_BUSY,
         "replug accept: managed + thread + idle accepted; switch off, no thread and a pending one rejected");
  Check (HrxReplugSeqMatches (3u, 3u) == 1u && HrxReplugSeqMatches (3u, 4u) == 0u &&
         HrxReplugSeqMatches (0u, 0u) == 1u,
         "replug sequence: an old run (seq 3) does not match the new registration (seq 4) and is discarded");
  Check (HrxReplugLowMs (0u) == 143u && HrxReplugLowMs (142u) == 143u && HrxReplugLowMs (200u) == 200u &&
         HrxReplugLowMs (5000u) == HRX_REPLUG_LOW_MAX_MS,
         "replug low level: below 143 ms becomes 143, above the cap becomes the cap");
  Check (HrxReplugReadiness (100u, 3100u, HRX_REPLUG_READY_BUDGET_MS) == HRX_REPLUG_READY_IN_BUDGET &&
         HrxReplugReadiness (100u, 3101u, HRX_REPLUG_READY_BUDGET_MS) == HRX_REPLUG_READY_LATE &&
         HrxReplugReadiness (100u, 0u, HRX_REPLUG_READY_BUDGET_MS) == HRX_REPLUG_READY_TIMEOUT &&
         HrxReplugReadiness (0u, 2000u, HRX_REPLUG_READY_BUDGET_MS) == HRX_REPLUG_READY_TIMEOUT,
         "replug readiness: exactly 3000 ms is in budget, 3001 is late, no ready is a timeout");
  Check (HrxReplugFollow (200u, 900u, 1500u, 5u, 7u) == HRX_REPLUG_FOLLOWED &&
         HrxReplugFollow (0u, 0u, 0u, 5u, 5u) == HRX_REPLUG_IGNORED_HPD &&
         HrxReplugFollow (200u, 0u, 0u, 5u, 6u) == HRX_REPLUG_IGNORED_RELOCK &&
         HrxReplugFollow (200u, 900u, 0u, 5u, 6u) == HRX_REPLUG_DRIVER_LAG &&
         HrxReplugFollow (200u, 900u, 1500u, 5u, 5u) == HRX_REPLUG_DRIVER_LAG,
         "replug follow: followed vs source ignored HPD / relock vs driver lag (no ready or generation not forward)");
}

void
TestSignalEventRing (void)
{
  HRX_SIG_EVENT_RING   r;
  HRX_SIG_EVENT        e;
  HRX_SIGNAL           sig;
  HRX_LOCK_CONDITION   lock;
  const HRX_SIG_EVENT *p;
  uint8_t              avi[HRX_SIG_AVI_BYTES];
  uint32_t             i;
  int                  ok;

  Section ("event ring");
  Check (sizeof (HRX_SIG_EVENT) == 64u && offsetof (HRX_SIG_EVENT, Seq) == 8u &&
         offsetof (HRX_SIG_EVENT, Lock) == 24u && offsetof (HRX_SIG_EVENT, CentiHz) == 40u &&
         offsetof (HRX_SIG_EVENT, TmdsKhz) == 44u && offsetof (HRX_SIG_EVENT, FailCount) == 56u &&
         HRX_SIG_EVENT_MAX == 32u,
         "HRX_SIG_EVENT: 64 bytes, Seq@8, Lock@24, CentiHz@40, TmdsKhz@44, FailCount@56; 32 entries");

  // 时序摘要：开发板实测的 1080p 读数。三个锁定条件都满足；1920x1080 逐行 HDMI；帧率
  // 148504 kHz ÷ (2200 × 1125) = 60.0016 Hz，取 6000；TMDS 0x9106 × 4 = 148504 kHz。
  HrxSignalLockCondition (&BoardRawDiag, &lock);
  HrxSignalDecode (&BoardRawDiag, &sig);
  HrxSignalEventMake (&e, 123456789ull, HRX_SIG_STATE_WAIT, HRX_SIG_STATE_LOCKED, HRX_SIG_REASON_NONE, &lock, &sig,
                      &BoardRawDiag, 5u, 1u, 0u);
  Check (e.Lock == 7u && e.Width == 1920u && e.Height == 1080u && e.Flags == 0u && e.CentiHz == 6000u &&
         e.TmdsKhz == 148504u && e.Generation == 5u && e.Time == 123456789ull,
         "board 1080p reading: lock 7, 1920x1080, progressive HDMI, 60.00 Hz, TMDS 148504 kHz (got %u %ux%u %u %u)",
         e.Lock, e.Width, e.Height, e.CentiHz, e.TmdsKhz);
  sig.Interlaced = 1u;
  sig.DviMode = 1u;
  HrxSignalEventMake (&e, 0ull, 0u, 1u, 0u, &lock, &sig, &BoardRawDiag, 0u, 1u, 0u);
  Check (e.Flags == (HRX_SIG_EVENT_FLAG_INTERLACED | HRX_SIG_EVENT_FLAG_DVI), "interlaced DVI: flags 3");
  Check (HrxSignalCentiHz (60000ull, 1001ull) == 5994u && HrxSignalCentiHz (60ull, 0ull) == 0u &&
         HrxSignalCentiHz (24000ull, 1001ull) == 2398u,
         "frame rate x 100: 59.94, 23.98; denominator 0 gives 0");
  HrxSignalAviBytes (&BoardRawDiag, avi);
  Check (avi[0] == 0x02u && avi[1] == 0x0Du && avi[2] == 0xF7u && avi[3] == 0x00u && avi[4] == 0x20u &&
         avi[5] == 0x08u && avi[6] == 0x10u && avi[7] == 0x40u && avi[8] == 0x00u && avi[9] == 0x00u,
         "AVI bytes of the board reading: 02 0D F7 00 20 08 10 40 00 00 (version 2, length 13, VIC 16)");
  Check (HrxSignalEventDue (1u, 2u, 0u, 0u) == 1u && HrxSignalEventDue (0u, 0u, 1u, 2u) == 1u &&
         HrxSignalEventDue (2u, 2u, 0u, 0u) == 0u && HrxSignalEventDue (1u, 1u, 2u, 2u) == 0u,
         "an event is due on a state change or a new failure, not otherwise");

  // 不满的环：从旧到新。
  memset (&r, 0, sizeof (r));
  for (i = 0u; i < 5u; i++) {
    e.Time = 1000u + i;
    HrxSignalEventPush (&r, &e);
  }
  p = HrxSignalEventAt (&r, 0u);
  Check (r.Count == 5u && r.Total == 5u && p != NULL && p->Seq == 0u && p->Time == 1000u &&
         HrxSignalEventAt (&r, 4u)->Seq == 4u && HrxSignalEventAt (&r, 5u) == NULL,
         "5 events: count 5, oldest seq 0, newest seq 4, index 5 is NULL");

  // 满 32 项之后覆盖最旧的：第 33 项写入后最旧的是序号 1。
  memset (&r, 0, sizeof (r));
  for (i = 0u; i < 33u; i++) {
    e.Time = i;
    HrxSignalEventPush (&r, &e);
  }
  Check (r.Count == 32u && r.Total == 33u && HrxSignalEventAt (&r, 0u)->Seq == 1u &&
         HrxSignalEventAt (&r, 31u)->Seq == 32u && HrxSignalEventAt (&r, 31u)->Time == 32u &&
         HrxSignalEventAt (&r, 32u) == NULL,
         "33 events: count stays 32, the oldest (seq 0) is overwritten, oldest seq 1, newest seq 32");

  // 序号跨过 0xFFFFFFFF 回绕：从 0xFFFFFFF0 起写 40 项，环里是最后 32 项，序号连续、时刻递增。
  memset (&r, 0, sizeof (r));
  r.Total = 0xFFFFFFF0u;
  for (i = 0u; i < 40u; i++) {
    e.Time = 5000u + i;
    HrxSignalEventPush (&r, &e);
  }
  ok = (r.Count == 32u && r.Total == 0x18u);
  for (i = 0u; i < 32u && ok; i++) {
    p = HrxSignalEventAt (&r, i);
    ok = (p != NULL && p->Seq == 0xFFFFFFF8u + i && p->Time == 5008u + i);
  }
  Check (ok, "total wraps from 0xFFFFFFF0 past 0xFFFFFFFF (40 events): 32 kept, seq 0xFFFFFFF8..0x17 in order");
}

void
TestDebugTimer (void)
{
  uint64_t now = 1234567890123ull;
  uint64_t until;

  Section ("debug timer");
  Check (HrxDebugSecondsValid (0u) == 1u && HrxDebugSecondsValid (1u) == 1u && HrxDebugSecondsValid (600u) == 1u &&
         HrxDebugSecondsValid (HRX_DEBUG_QUERY) == 1u && HrxDebugSecondsValid (601u) == 0u &&
         HrxDebugSecondsValid (0xFFFFFFFEu) == 0u,
         "input: 0, 1..600 and 0xFFFFFFFF are valid; 601 and 0xFFFFFFFE are not");
  until = HrxDebugUntil (now, 10u);
  Check (until == now + 100000000ull && HrxDebugUntil (now, 0u) == 0ull,
         "10 s expire 100,000,000 x 100 ns later; 0 s means off");
  Check (HrxDebugActive (until, now) == 1u && HrxDebugActive (until, until - 1ull) == 1u &&
         HrxDebugActive (until, until) == 0u && HrxDebugActive (0ull, now) == 0u,
         "on until the expiry (exclusive); off when the expiry is 0");
  Check (HrxDebugRemainingMs (until, now) == 10000u && HrxDebugRemainingMs (until, until - 1ull) == 1u &&
         HrxDebugRemainingMs (until, until) == 0u && HrxDebugRemainingMs (0ull, now) == 0u,
         "remaining 10000 ms at the start, 1 ms 100 ns before the expiry (rounded up), 0 after");
  Check (HrxDebugRemainingMs (HrxDebugUntil (now, HRX_DEBUG_SECONDS_MAX), now) == 600000u,
         "the longest window: 600 s = 600000 ms");
  Check (HrxDebugRawDue (1u, 0u, 5u, 0u) == 1u && HrxDebugRawDue (0u, 1u, 150u, 100u) == 0u &&
         HrxDebugRawDue (0u, 1u, 200u, 100u) == 1u && HrxDebugRawDue (0u, 0u, 5000u, 100u) == 0u,
         "raw dump: always the first round; a change 50 ms after the last dump waits, 100 ms later it is due;"
         " no change, no dump");
  Check (HrxDebugRawDue (0u, 3u, 0x00000040u, 0xFFFFFFC0u) == 1u,
         "raw dump interval across the 32-bit millisecond wrap (128 ms)");
}

