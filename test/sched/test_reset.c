// test_reset.c：hosttest_sched 的用例之一，覆盖引擎复位——复位窗口里的上报、窗口被适配器复位与设备停启放弃、
//   窗口里的挂起完成与硬件队列页错误、复位 DDI 的等待与上限、作废已终止的组、受害组与被杀组的进度栅栏，以及
//   CSG 请求超时那一刻的判读、排空计划与未确认位的文字。
// 各节的总说明见 test/hosttest_sched.c 开头。本文件单独编译，同 test/hosttest_sched.c、其余 test/sched/test_*.c 与
//   driver 下的 5 份源文件链接成 hosttest_sched.exe（test/run-sched.ps1）；节的先后由 hosttest_sched.c 的 main
//   决定。跨文件共用的类型与各节入口在 hosttest_sched.h 声明；只在本文件用到的辅助保持 static。
// 文档：KMD-HWS-SUB-FENCE、KMD-HWS-SUSP-CTX、KMD-RCV-TDR、KMD-HWS-SUSP、KMD-RCV-ENG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 开发板实测的输入（原 test/hosttest_sched.c 文件头的对应段落）：
// - ResetHwEngine 收尾受害组时的进度栅栏（TestResetHold）：组 4106 CSG 2 的三条硬件队列 cs 3/4/5，栅栏
//   FFFFF70BA38A00C0、FFFFF70BA38A0140、FFFFF70BA38A01C0 复位前为 4、4、7，两笔带错（0xc00000b5）退役的作业为 5、6、
//   5、6、8、9。作废失败、队列已拆、乱序与表满是设想值。
// - 驱动杀组之后的进度栅栏（TestKillHold）：作业超时杀掉的组 4111 CSG 4 的三条硬件队列 cs 3/4/5，栅栏
//   FFFFF702B49C00C0、FFFFF702B49C0140、FFFFF702B49C01C0 杀组前为 4、4、7，两笔带错（0xc00000b5）退役的作业为 5、6、5、6、
//   8、9。杀组之后的提交、作废之前拆队列与取受害表之后才被杀是设想值。
// - 引擎复位窗口里的挂起完成与硬件队列页错误（TestResetWindowSysGated）：没有组的上下文挂起与在槽组挂起的挂起栅栏 1；组 4114 的运行时上下文句柄 FFFF930486294E30、驱动句柄 FFFF930487573140；组 4103 CSG 3 CS 1 的硬件队列 FFFFC20006632F30 的进度栅栏 2044。窗口里连续两笔页错误的第二笔进度值 2045 是设想值。
#include "hosttest_sched.h"

// 引擎复位窗口里的上报判定（RkgHwqWinOpen / RkgHwqWinPlan / RkgHwqWinResume）。
// 开发板实测（硬件调度打开，引擎超时注入之后）：536.815 s 系统调 ResetHwEngine，驱动在 DDI 内自行复位，536.837 s 回成功；
// 随后调度线程执行暂存的系统上下文分页提交（进度值 4294970219～4294970221），给节点 0 报 MONITORED_FENCE_SIGNALED，
// 这一次的进度值 4294970220（上一次 4294970219，该队列已提交的最大值 4294970221），dxgmms2 以 0x119 子类型 0x10 终止系统。
// 其余输入（DMA_COMPLETED、DMA_PREEMPTED 的号、视频节点）是设想值；DXGK_INTERRUPT_TYPE 没有"未定"一类的取值，另输入 0
// 与 SDK 之外的 21 各一次。
void
TestResetWindow (void)
{
  RKG_HWQ_WIN Win[RKG_HWQ_WIN_NODES];
  RKG_HWQ_WIN Out;
  uint32_t    R = 99u;
  uint32_t    A;
  uint32_t    i;

  Section("KMD-HWS-SUB-FENCE reports in the engine reset window");
  memset(Win, 0, sizeof(Win));

  // 窗口外：仍然报
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970219ull, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED,
        "开发板实测：ResetHwEngine 之前节点 0 报 MONITORED_FENCE_SIGNALED 4294970219 → 照常报（窗口没开）");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_COMPLETED, 100u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED, "窗口外 DMA_COMPLETED 100 → 照常报");
  A = RkgHwqWinPlan(NULL, RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 1u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NO_NODE, "载荷不属于有窗口的节点（W 为 NULL）→ 照常报");

  // ResetHwEngine 成功返回：开节点 0 的窗口
  RkgHwqWinOpen(&Win[0]);
  Check(Win[0].Open == 1u && Win[0].Held == 0u, "ResetHwEngine 成功返回 → 节点 0 窗口开，计数为 0");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970220ull, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_COMPLETION && Win[0].HeldSignal == 1u &&
        Win[0].Progress == 4294970220ull,
        "开发板实测：ResetHwEngine 已返回、Resume 未进入，节点 0 报 MONITORED_FENCE_SIGNALED 4294970220（上次 4294970219，"
        "已提交最大 4294970221）→ 压住，记进度值 4294970220");
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_REPLAY && R == RKG_HWQ_WIN_R_REPLAY && Out.HeldSignal == 1u && Out.Progress == 4294970220ull &&
        Out.Held == 1u, "开发板实测的同一窗口：ResumeHwEngine 进入 → 补报一次栅栏中断，进度值 4294970220");
  Check(Win[0].Open == 0u && Win[0].Held == 0u, "补报之后窗口关闭、计数清零");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970221ull, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED, "Resume 之后同一节点报 4294970221 → 照常报");

  // 窗口里连着三笔系统分页提交（4294970219～4294970221），补报取最大值，值单调
  RkgHwqWinOpen(&Win[0]);
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970220ull, &R);
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970221ull, &R);
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970219ull, &R);
  Check(A == RKG_HWQ_WIN_HOLD && Win[0].Progress == 4294970221ull && Win[0].HeldSignal == 3u,
        "窗口里 4294970220、4294970221、再到乱序的 4294970219 → 都压住，记的最大值保持 4294970221（不回退）");
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_REPLAY && Out.Progress == 4294970221ull && Out.HeldSignal == 3u,
        "Resume → 补报一次，值为当时最大值 4294970221");

  // DMA_COMPLETED 与 DMA_PAGE_FAULTED：合成最大完成号，32 位回绕比较
  RkgHwqWinOpen(&Win[0]);
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_COMPLETED, 0xFFFFFFF0u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_COMPLETION && Win[0].Fence == 0xFFFFFFF0u,
        "窗口内 DMA_COMPLETED 0xFFFFFFF0 → 压住");
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_PAGE_FAULTED, 0x00000003u, &R);
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_COMPLETED, 0xFFFFFFF8u, &R);
  Check(Win[0].Fence == 0x00000003u && Win[0].HeldDma == 3u,
        "随后 DMA_PAGE_FAULTED 3（回绕后更新）与 DMA_COMPLETED 0xFFFFFFF8（更旧）→ 最大完成号取 3");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_PREEMPTED, 77u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && Win[0].HeldPreempt == 1u && Win[0].PreemptFence == 77u, "窗口内 DMA_PREEMPTED 77 → 压住");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_NATIVE_FENCE_SIGNALED, 0u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_COMPLETION, "窗口内 NATIVE_FENCE_SIGNALED → 压住（dxgmms2 同样判 0x10）");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_GPU_ENGINE_TIMEOUT, 0u, &R);
  Check(A == RKG_HWQ_WIN_DROP && R == RKG_HWQ_WIN_R_TIMEOUT && Win[0].Dropped == 1u && Win[0].Held == 5u,
        "窗口内 GPU_ENGINE_TIMEOUT → 丢弃、不计入压住数");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SCHEDULING_LOG_INTERRUPT, 0u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NOT_GATED,
        "窗口内 SCHEDULING_LOG_INTERRUPT（15）→ 照常报（dxgmms2 对这一类型不查节点的复位状态）");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED, 5u, &R);
  i = (A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_SYS_GATED) ? 1u : 0u;
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  i += (A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_SYS_GATED) ? 1u : 0u;
  Check(i == 2u && Win[0].HeldFault == 1u && Win[0].HeldSusp == 1u && Win[0].Held == 7u,
        "窗口内 HWQUEUE_PAGE_FAULTED（12）与 SUSPEND_CONTEXT_COMPLETED（17）→ 压住（dxgmms2 对这两类同样查节点的复位状态），"
        "压住数各加 1");
  A = RkgHwqWinPlan(&Win[0], 0u, 0u, &R);
  i = (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NOT_GATED) ? 1u : 0u;
  A = RkgHwqWinPlan(&Win[0], 21u, 0u, &R);
  i += (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NOT_GATED) ? 1u : 0u;
  Check(i == 2u && Win[0].Held == 7u, "窗口内类型 0 与 SDK 之外的 21 → 照常报，不计数");

  // 另一节点不受影响
  A = RkgHwqWinPlan(&Win[1], RKG_HWQ_INT_DMA_COMPLETED, 12u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED && Win[1].Held == 0u,
        "节点 0 窗口开着时视频节点 1 报 DMA_COMPLETED 12 → 照常报");

  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_REPLAY && Out.HeldDma == 3u && Out.Fence == 3u && Out.HeldPreempt == 1u && Out.PreemptFence == 77u &&
        Out.HeldSignal == 1u && Out.Dropped == 1u && Out.HeldSusp == 1u && Out.HeldFault == 1u,
        "Resume → 补报 DMA_COMPLETED 3、DMA_PREEMPTED 77 与一次栅栏中断，带出丢弃的引擎超时 1 次、压住的挂起完成 1 笔与"
        "硬件队列页错误 1 笔");

  // Resume 时没有压住的上报 → 不补报
  RkgHwqWinOpen(&Win[0]);
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_GPU_ENGINE_TIMEOUT, 0u, &R);
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_EMPTY && Out.Held == 0u && Out.Dropped == 1u,
        "窗口开着、只丢过一次引擎超时 → Resume 不补报（原因：窗口空）");
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN && Out.Open == 0u,
        "没有开着的窗口时进入 Resume（ResetHwEngine 没有成功返回）→ 不补报");
  A = RkgHwqWinResume(NULL, NULL, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN, "W、Out 为 NULL → 不补报，不访问空指针");
  Check(strcmp(RkgHwqWinTypeName(RKG_HWQ_INT_MONITORED_FENCE_SIGNALED), "MONITORED_FENCE_SIGNALED") == 0 &&
        strcmp(RkgHwqWinTypeName(21u), "other") == 0 && strcmp(RkgHwqWinReasonName(RKG_HWQ_WIN_R_COUNT), "?") == 0,
        "日志名：类型 11 → MONITORED_FENCE_SIGNALED，21 → other，未定义的原因 → ?");
}

// 系统不再调 ResumeHwEngine 时关窗口（RkgHwqWinAbandon）：整卡复位（ResetFromTimeout 返回之前）、StopDevice、StartDevice。
// 开发板实测的那一次上报（节点 0 的 MONITORED_FENCE_SIGNALED，进度值 4294970220）作为窗口里压住的内容；系统随后改走
// 整卡复位而不调 Resume 是设想的去向（开发板上那一次是蓝屏）。
void
TestResetWindowAbandon (void)
{
  RKG_HWQ_WIN W;
  RKG_HWQ_WIN Out;
  uint32_t    R = 99u;
  uint32_t    A;

  Section("KMD-HWS-SUB-FENCE reset window abandoned by adapter reset and device stop/start");
  memset(&W, 0, sizeof(W));

  RkgHwqWinOpen(&W);
  (void)RkgHwqWinPlan(&W, RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970220ull, &R);
  A = RkgHwqWinAbandon(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_DISCARD && R == RKG_HWQ_WIN_R_DISCARD && Out.Open == 1u && Out.Held == 1u && Out.HeldSignal == 1u &&
        Out.Progress == 4294970220ull,
        "开发板实测的压住内容（节点 0 MONITORED_FENCE_SIGNALED 4294970220）、系统改走整卡复位 → 关窗口，压住的 1 次丢弃，"
        "行里带出进度值 4294970220");
  Check(W.Open == 0u && W.Held == 0u && W.Progress == 0u, "关窗口之后计数清零");
  A = RkgHwqWinPlan(&W, RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970221ull, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED,
        "整卡复位的清理期里同一节点报 4294970221 → 照常报（不再压住，清理期的分页栅栏能送到系统）");

  RkgHwqWinOpen(&W);
  (void)RkgHwqWinPlan(&W, RKG_HWQ_INT_DMA_COMPLETED, 0xFFFFFFF0u, &R);
  (void)RkgHwqWinPlan(&W, RKG_HWQ_INT_GPU_ENGINE_TIMEOUT, 0u, &R);
  A = RkgHwqWinAbandon(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_DISCARD && Out.HeldDma == 1u && Out.Fence == 0xFFFFFFF0u && Out.Dropped == 1u,
        "窗口里压住 DMA_COMPLETED 0xFFFFFFF0、丢过一次引擎超时，StopDevice → 丢弃，带出完成号与丢弃数");

  RkgHwqWinOpen(&W);
  A = RkgHwqWinAbandon(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_EMPTY && W.Open == 0u,
        "窗口开着而什么都没压住，整卡复位 → 关窗口（原因：窗口空）");
  A = RkgHwqWinAbandon(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN, "窗口已关（Resume 已正常进入过）时 StartDevice → 不动作");
  A = RkgHwqWinAbandon(NULL, NULL, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN, "W、Out 为 NULL → 不动作，不访问空指针");

  RkgHwqWinOpen(&W);
  (void)RkgHwqWinPlan(&W, RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 7u, &R);
  (void)RkgHwqWinAbandon(&W, &Out, &R);
  A = RkgHwqWinResume(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN,
        "整卡复位关过窗口之后系统仍调了 Resume → 不补报（压住的已丢弃，不会补报两次）");
  Check(strcmp(RkgHwqWinReasonName(RKG_HWQ_WIN_R_DISCARD), "?") != 0, "日志名：R_DISCARD 有英文原因");
}

// 复位窗口里的类型 17（挂起完成）与 12（硬件队列页错误）：窗口里压住，关窗之后补报。
// 依据：dxgmms2.sys 10.0.26100.9444 的 VidSchiProcessIsrSuspendContextCompleted 与 VidSchiProcessIsrHwQueuePageFaulted
// 与完成类一样查节点的复位状态，状态字为 2（ResetHwEngine 成功返回到 ResumeHwEngine 进入）时以 0x119 子类型 0x10 终止
// 系统；状态 1 或节点位图为 1 时静默丢弃（反汇编，见模块文档）。挂起完成的载荷（运行时句柄与栅栏）不带节点序，门控对
// 它取节点 0：本驱动只有节点 0 是硬件调度节点。
// 开发板实测的输入：挂起栅栏 1（没有组的上下文挂起与在槽组挂起的 `fence 1`）；组 4114 的运行时句柄
// FFFF930486294E30、驱动句柄 FFFF930487573140（系统直接判超时那一次的作废行）；硬件队列页错误的进度值 2044、运行时队列
// 句柄 FFFFC20006632F30（组 4103 CSG 3 CS 1 的那条队列）。DXGK_INTERRUPT_TYPE 没有"未定"一类的取值。
void
TestResetWindowSysGated (void)
{
  RKG_HWQ_WIN Win[RKG_HWQ_WIN_NODES];
  RKG_HWQ_WIN Out;
  const uint64_t Rt = 0xFFFF930486294E30ull;   // 开发板实测：组的运行时上下文句柄
  const uint64_t Drv = 0xFFFF930487573140ull;  // 开发板实测：驱动句柄
  uint32_t    R = 99u;
  uint32_t    Why = 99u;
  uint32_t    A;
  uint32_t    i;

  Section("KMD-HWS-SUSP-CTX suspend completions and hw queue page faults in the engine reset window");
  memset(Win, 0, sizeof(Win));

  // 窗口外：仍然报
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  i = (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED) ? 1u : 0u;
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED, 2044u, &R);
  i += (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED) ? 1u : 0u;
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SCHEDULING_LOG_INTERRUPT, 0u, &R);
  i += (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED) ? 1u : 0u;
  Check(i == 3u && Win[0].HeldSusp == 0u && Win[0].HeldFault == 0u,
        "窗口没开时挂起完成、硬件队列页错误与调度日志三种上报 → 都照常报（与改动前相同）");

  // ResetHwEngine 成功返回：开节点 0 的窗口
  RkgHwqWinOpen(&Win[0]);
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_SYS_GATED && Win[0].HeldSusp == 1u && Win[0].Held == 1u,
        "窗口里挂起完成（开发板实测栅栏 1）→ 压住，原因写 dxgmms2 对这一类型查节点的复位状态，压住数加 1");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED, 2044u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_SYS_GATED && Win[0].HeldFault == 1u && Win[0].Held == 2u,
        "窗口里硬件队列页错误（开发板实测进度值 2044）→ 压住，压住数加 1");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED, 2045u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && Win[0].HeldFault == 2u && Win[0].Held == 3u,
        "窗口里第二笔硬件队列页错误 → 同样压住，只计数（载荷只留第一笔，见 RkgHwqWinHoldFault）");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SCHEDULING_LOG_INTERRUPT, 0u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NOT_GATED && Win[0].Held == 3u,
        "窗口里调度日志满（15）→ 仍照常报（dxgmms2 对这一类型不查节点的复位状态），不计数");
  A = RkgHwqWinPlan(NULL, RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NO_NODE,
        "载荷不属于有窗口的节点（门控没有取到节点）→ 照常报");

  // 关窗：压住过挂起完成与页错误 → REPLAY
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_REPLAY && R == RKG_HWQ_WIN_R_REPLAY && Out.HeldSusp == 1u && Out.HeldFault == 2u && Out.Held == 3u,
        "只压住挂起完成与页错误时 ResumeHwEngine 进入 → 补报（挂起完成 1 笔、页错误 2 笔），窗口关闭");
  Check(Win[0].Open == 0u && Win[0].HeldSusp == 0u && Win[0].HeldFault == 0u, "补报之后窗口与两类计数都清零");

  // 另一节点不受影响
  RkgHwqWinOpen(&Win[0]);
  A = RkgHwqWinPlan(&Win[1], RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED && Win[1].HeldSusp == 0u,
        "节点 0 窗口开着时视频节点报挂起完成 → 照常报（挂起完成只查节点 0 的窗口）");

  // 补报的重判：组上留了待补报标记时，按 RkgHwqSuspendReportPlan 重判
  Check(RkgHwqWinSuspendReplayPlan(0u, Rt, Drv, 0u, &Why) == RKG_HWQ_WIN_REPLAY_SKIP && Why == 99u,
        "组上没有待补报标记 → 不补报（原因栏不动）");
  Check(RkgHwqWinSuspendReplayPlan(1u, Rt, Drv, 0u, &Why) == RKG_HWQ_WIN_REPLAY_SEND &&
        Why == RKG_HWQ_SUSP_RPT_SEND,
        "开发板实测的组（运行时句柄 FFFF930486294E30、驱动句柄 FFFF930487573140）带待补报标记 → 补报");
  Check(RkgHwqWinSuspendReplayPlan(1u, Rt, Drv, 1u, &Why) == RKG_HWQ_WIN_REPLAY_DROP &&
        Why == RKG_HWQ_SUSP_RPT_DESTROYED,
        "带标记而组已销毁 → 不补报（系统那一侧的句柄对象可能已释放，原因 DESTROYED）");
  Check(RkgHwqWinSuspendReplayPlan(1u, 0u, Drv, 0u, &Why) == RKG_HWQ_WIN_REPLAY_DROP &&
        Why == RKG_HWQ_SUSP_RPT_NO_RT,
        "带标记而组上没有运行时句柄 → 不补报（系统会读地址 8，原因 NO_RT）");
  Check(RkgHwqWinSuspendReplayPlan(1u, Drv, Drv, 0u, &Why) == RKG_HWQ_WIN_REPLAY_DROP &&
        Why == RKG_HWQ_SUSP_RPT_DRIVER,
        "带标记而运行时句柄等于驱动句柄（取错了句柄）→ 不补报（原因 DRIVER）");

  Check(strcmp(RkgHwqWinReasonName(RKG_HWQ_WIN_R_SYS_GATED), "?") != 0 &&
        strcmp(RkgHwqWinReasonName(RKG_HWQ_WIN_R_NOT_GATED), "?") != 0,
        "日志名：两个原因都有英文说明");
}

// 引擎复位 DDI 里的等待与上限（RkgHwqResetStepPlan / RkgHwqResetStepSeq）。
// 开发板实测（硬件调度打开，引擎超时注入，ResetHwEngine 在 DDI 内自行复位、回成功）：
//   536.815233 栅栏现场最后一行 → 536.815251 取到 HwGate 之后的第一行：取门不超过 18 us；
//   536.815343 MCU 停 → 536.836986 sched: post-reset (ok)：硬件步骤 ②～⑦ 约 21643 us（其中 MCU 启动 115 us、
//   CFG 应答 536.832037 → 536.836952 约 4915 us）；
//   536.837016 → 536.837062：补进待作废组与作废回调（0 个上下文）合计 46 us，两步各按 46 us 输入。
// 之后的开窗口、Resume 各步在那一次没有走到（蓝屏），按 0 us 输入；"之后某一步不应答"按 Resume 的 PING 到 100 ms 上限
// 不应答输入（设想）。
void
TestResetSteps (void)
{
  static const uint32_t Step[8] = {
    RKG_HWQ_RSTEP_GATE, RKG_HWQ_RSTEP_HW, RKG_HWQ_RSTEP_PEND, RKG_HWQ_RSTEP_INVALIDATE,
    RKG_HWQ_RSTEP_WINDOW, RKG_HWQ_RSTEP_REPLAY, RKG_HWQ_RSTEP_RESUME_GATE, RKG_HWQ_RSTEP_PING,
  };
  uint32_t           St[8] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
  uint64_t           Us[8] = { 18u, 21643u, 46u, 46u, 0u, 0u, 0u, 0u };
  RKG_HWQ_RSTEP_PLAN P;
  uint32_t           i, A, Bad = 0u, Sum;

  Section("KMD-RCV-TDR engine reset DDI waits and limits");

  for (i = 0; i < RKG_HWQ_RSTEP_COUNT; i++) {
    uint32_t L = RkgHwqResetStepLimitMs(i);

    A = RkgHwqResetStepPlan(i, RKG_HWQ_RSTEP_ST_TIMEOUT, (uint64_t)L * 1000u + 1u, &P);
    if (L == 0u || A != RKG_HWQ_RSTEP_FAIL || P.Reason != RKG_HWQ_RSTEP_R_TIMEOUT || strcmp(RkgHwqResetStepName(i), "?") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u, "表里 9 步每一步都有上限（> 0 ms）与名字，超时的去向都是失败返回（不合格 %u 步）", Bad);

  A = RkgHwqResetStepSeq(Step, St, Us, 5u, &P);
  Check(A == 5u && P.Action == RKG_HWQ_RSTEP_NEXT && P.Reason == RKG_HWQ_RSTEP_R_OK,
        "开发板实测的 ResetHwEngine 序列：取门 18 us、硬件步骤 21643 us（固件重载成功）、补进与作废各 46 us、开窗口 → "
        "每步都在上限内，DDI 回成功");
  St[7] = RKG_HWQ_RSTEP_ST_TIMEOUT;
  Us[7] = 100120u;
  A = RkgHwqResetStepSeq(Step, St, Us, 8u, &P);
  Check(A == 7u && P.Action == RKG_HWQ_RSTEP_FAIL && P.Reason == RKG_HWQ_RSTEP_R_TIMEOUT && P.LimitMs == 100u,
        "开发板实测的序列（固件重载成功）之后 Resume 的 PING 100 ms 不应答 → 停在第 8 步（下标 7），失败返回");
  St[7] = RKG_HWQ_RSTEP_ST_OK;
  St[6] = RKG_HWQ_RSTEP_ST_TIMEOUT;
  Us[6] = 1000000u;
  A = RkgHwqResetStepSeq(Step, St, Us, 8u, &P);
  Check(A == 6u && P.Reason == RKG_HWQ_RSTEP_R_TIMEOUT && P.LimitMs == RKG_HWQ_RESET_GATE_MS,
        "同一序列里 Resume 取 HwGate 1000 ms 拿不到 → 停在 Resume 取门，失败返回");
  St[1] = RKG_HWQ_RSTEP_ST_ERROR;
  A = RkgHwqResetStepSeq(Step, St, Us, 8u, &P);
  Check(A == 1u && P.Action == RKG_HWQ_RSTEP_FAIL && P.Reason == RKG_HWQ_RSTEP_R_ERROR,
        "硬件步骤报失败（固件重载失败、引擎进 LOST）→ 停在第 2 步，失败返回，不再往下走");
  St[1] = RKG_HWQ_RSTEP_ST_OK;
  St[0] = RKG_HWQ_RSTEP_ST_TIMEOUT;
  Us[0] = 1000000u;
  A = RkgHwqResetStepSeq(Step, St, Us, 8u, &P);
  Check(A == 0u && P.Reason == RKG_HWQ_RSTEP_R_TIMEOUT, "自行复位取 HwGate 1000 ms 拿不到 → 停在第 1 步，失败返回");

  A = RkgHwqResetStepPlan(RKG_HWQ_RSTEP_INVALIDATE, RKG_HWQ_RSTEP_ST_OK, 250000u, &P);
  Check(A == RKG_HWQ_RSTEP_NEXT && P.Reason == RKG_HWQ_RSTEP_R_OVERRUN && P.LimitMs == 200u,
        "作废回调做完但用了 250 ms（上限 200 ms，系统回调不能中途放弃）→ 继续，记超限");
  A = RkgHwqResetStepPlan(RKG_HWQ_RSTEP_GATE, RKG_HWQ_RSTEP_ST_OK, 1000000u, &P);
  Check(A == RKG_HWQ_RSTEP_NEXT && P.Reason == RKG_HWQ_RSTEP_R_OK, "取门正好 1000000 us（等于上限）→ 不算超");
  A = RkgHwqResetStepPlan(RKG_HWQ_RSTEP_HW, RKG_HWQ_RSTEP_ST_TIMEOUT, 0u, &P);
  Check(A == RKG_HWQ_RSTEP_FAIL && P.Reason == RKG_HWQ_RSTEP_R_TIMEOUT, "超时的判定先于用时：用时 0 而结果为超时 → 失败");
  A = RkgHwqResetStepPlan(RKG_HWQ_RSTEP_COUNT, RKG_HWQ_RSTEP_ST_OK, 0u, &P);
  Check(A == RKG_HWQ_RSTEP_FAIL && P.Reason == RKG_HWQ_RSTEP_R_UNKNOWN && P.LimitMs == 0u,
        "步骤号 9（不在表里）→ 失败，原因：不在表里");
  Check(RkgHwqResetStepPlan(RKG_HWQ_RSTEP_PING, RKG_HWQ_RSTEP_ST_OK, 5u, NULL) == RKG_HWQ_RSTEP_NEXT &&
        RkgHwqResetStepSeq(Step, St, Us, 0u, NULL) == 0u, "出参为空、序列长 0 → 只回去向，不访问空指针");
  Sum = RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_GATE) + RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_HW) +
        RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_PEND) + RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_INVALIDATE) +
        RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_WINDOW);
  Check(Sum < 5000u && RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_CORE) + RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_PEND) +
        RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_INVALIDATE) + RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_WINDOW) < 5000u,
        "ResetHwEngine 两条路径各步上限之和（自行复位 %u ms）都在 TdrDdiDelay 缺省 5000 ms 之内", Sum);
  Check(strcmp(RkgHwqResetStepName(99u), "?") == 0 && strcmp(RkgHwqResetStepWaitName(99u), "?") == 0 &&
        strcmp(RkgHwqResetStepReasonName(99u), "?") == 0, "日志名：未定义的步骤与原因 → ?");
}

// 引擎复位时作废被终止组的硬件上下文（RkgHwqInvalidateHandlePlan / RkgHwqResetInvalidatePlan）与失败写栅栏的日志限次
// （RkgHwqFailLogNote / RkgHwqFailLogForget）。
// 开发板实测（HwSch = 2，d3d11probe -winhang，第 61 帧排一次挂住的绘制）：系统没等驱动的作业超时，约 2.3 s 后直接调
// ResetHwEngine；组 4114 终止为主因（culprit，in-flight 2），日志 "1 group(s) terminated, 0 hw context(s) invalidated"。
// 组 4114 的上下文由 CreateContext 建出：驱动句柄 FFFF930487573140、运行时句柄 FFFF930486294E30、Flags 0x14
// （HwQueueSupported）；整段硬件调度的日志里没有一次 CreateHwContext。之后同一组的两个栅栏 FFFFF586FD6E0080 与
// FFFFF586FD6E0180 各写了 3479 次与 540 次 "after the job failed"。
void
TestResetInvalidate (void)
{
  RKG_HWQ_INV_PLAN     P;
  RKG_HWQ_FAILLOG_SLOT Tab[RKG_HWQ_FAILLOG_SLOTS];
  uint32_t             Next = 0u;
  uint32_t             Nth = 0u;
  uint32_t             First = 0u, Summary = 0u, Count = 0u;
  uint32_t             Invalidated = 0u;
  uint32_t             i, A;

  Section("KMD-HWS-SUSP invalidate terminated groups on ResetHwEngine");

  // 作废用的句柄
  Check(RkgHwqInvalidateHandlePlan(0u, 0xFFFF930486294E30ull, 0xFFFF930487573140ull) == RKG_HWQ_INVH_RECORD,
        "开发板实测：组 4114 还没有句柄、运行时句柄 FFFF930486294E30、驱动句柄 FFFF930487573140 → 记下运行时句柄");
  Check(RkgHwqInvalidateHandlePlan(0xFFFF930486294E30ull, 0xFFFF930486294E30ull, 0xFFFF930487573140ull) ==
        RKG_HWQ_INVH_KEEP, "同一上下文建第二条硬件队列（组已有句柄）→ 不改");
  Check(RkgHwqInvalidateHandlePlan(0u, 0u, 0xFFFF930487573140ull) == RKG_HWQ_INVH_NO_RT,
        "运行时句柄为空 → 不记（写原因）");
  Check(RkgHwqInvalidateHandlePlan(0u, 0xFFFF930487573140ull, 0xFFFF930487573140ull) == RKG_HWQ_INVH_DRIVER,
        "运行时句柄等于驱动句柄 → 不记（取错了句柄）");

  // 作废判定：开发板实测的一次复位，受害表 1 项
  {
    struct { uint32_t Src, Terminated, HasCtx, Innocent; } Vic[1] = {
      { RKG_HWQ_RESET_SRC_OS, 1u, 1u, 0u },          // 组 4114：本次复位终止、主因、记下了运行时句柄
    };

    for (i = 0; i < 1u; i++) {
      A = RkgHwqResetInvalidatePlan(Vic[i].Src, Vic[i].Terminated, Vic[i].HasCtx, Vic[i].Innocent, &P);
      Invalidated += (A == RKG_HWQ_RESET_CTX_INVALIDATE) ? 1u : 0u;
    }
    Check(Invalidated == 1u && P.Collateral == 0u && P.Reason == RKG_HWQ_INV_R_CULPRIT,
          "开发板实测：系统触发的 ResetHwEngine、组 4114 被终止、有一个硬件上下文 → 作废，计数 1，连带位 0");
  }
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 1u, 0u, 0u, &P);
  Check(A == RKG_HWQ_RESET_CTX_SKIP && P.Reason == RKG_HWQ_INV_R_NO_CONTEXT,
        "开发板实测的改动前现场：组 4114 没记句柄 → 不作废（日志 0 hw context(s) invalidated 的原因）");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_JOB_TIMEOUT, 1u, 1u, 0u, &P);
  Check(A == RKG_HWQ_RESET_CTX_INVALIDATE && P.Collateral == 0u && P.Reason == RKG_HWQ_INV_R_CULPRIT,
        "驱动作业超时触发、组被终止 → 作废（与系统触发同一结论），连带位 0");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_JOB_TIMEOUT, 1u, 1u, 1u, &P);
  Check(A == RKG_HWQ_RESET_CTX_INVALIDATE && P.Collateral == 0u,
        "作业超时杀掉的组即使带旁观者标记也按主因（它就是挂住的组）");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 0u, 1u, 1u, &P);
  Check(A == RKG_HWQ_RESET_CTX_SKIP && P.Reason == RKG_HWQ_INV_R_NOT_TERMINATED,
        "组未被终止（无辜）→ 不作废，ResumeHwEngine 之后继续调度");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 0u, 0u, 0u, &P);
  Check(A == RKG_HWQ_RESET_CTX_SKIP && P.Reason == RKG_HWQ_INV_R_NOT_TERMINATED,
        "没终止、也没句柄 → 先按没终止判（判定次序：终止 → 句柄 → 主因/连带）");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 1u, 1u, 1u, &P);
  Check(A == RKG_HWQ_RESET_CTX_INVALIDATE && P.Collateral == 1u && P.Reason == RKG_HWQ_INV_R_COLLATERAL,
        "系统触发、受牵连终止的组（Innocent 1，日志 aborted）→ 作废，连带位 1");
  Check(RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 1u, 1u, 0u, NULL) == RKG_HWQ_RESET_CTX_INVALIDATE,
        "出参为空：仍回动作，不写");
  Check(strcmp(RkgHwqResetInvalidateReasonName(99u), "?") == 0 && strcmp(RkgHwqResetSourceName(99u), "?") == 0 &&
        strcmp(RkgHwqInvalidateHandleName(99u), "?") == 0, "日志名：未定义的取值 → ?");

  // 失败写栅栏的日志限次：开发板实测的两个栅栏交替写入（3479 次与 540 次）
  memset(Tab, 0, sizeof(Tab));
  for (i = 0; i < 3479u + 540u; i++) {
    uint64_t Key = (i < 540u * 2u && (i & 1u) != 0u) ? 0xFFFFF586FD6E0180ull : 0xFFFFF586FD6E0080ull;

    A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, Key, &Nth);
    First += (A == RKG_HWQ_FAILLOG_FIRST) ? 1u : 0u;
    Summary += (A == RKG_HWQ_FAILLOG_SUMMARY) ? 1u : 0u;
    Count += (A == RKG_HWQ_FAILLOG_COUNT) ? 1u : 0u;
  }
  Check(First == 2u && Summary == 15u && Count == 3479u + 540u - 17u,
        "开发板实测 4019 次失败写栅栏（两个栅栏 3479 + 540 次）→ 全行 2 条、累计行 15 条（3479/256 = 13、540/256 = 2）、"
        "其余只计数（全行 %u、累计 %u、计数 %u）", First, Summary, Count);
  Check(RkgHwqFailLogForget(Tab, RKG_HWQ_FAILLOG_SLOTS, 0xFFFFF586FD6E0080ull) == 3479u &&
        RkgHwqFailLogForget(Tab, RKG_HWQ_FAILLOG_SLOTS, 0xFFFFF586FD6E0080ull) == 0u,
        "拆队列：清掉 FFFFF586FD6E0080 的格，回总数 3479；再清回 0");
  A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0xFFFFF586FD6E0080ull, &Nth);
  Check(A == RKG_HWQ_FAILLOG_FIRST && Nth == 1u, "地址清掉之后再写（分给了新队列）→ 重新算第一条");
  memset(Tab, 0, sizeof(Tab));
  Next = 0u;
  for (i = 0; i < RKG_HWQ_FAILLOG_SLOTS; i++) {
    (void)RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0x1000ull + i * 0x100ull, &Nth);
  }
  A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0x9000ull, &Nth);
  Check(A == RKG_HWQ_FAILLOG_FIRST && Tab[0].Key == 0x9000ull && Next == 1u,
        "表满（8 个地址）时第 9 个地址 → 顶掉轮转位置第 0 格，写第一条");
  A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0x1000ull, &Nth);
  Check(A == RKG_HWQ_FAILLOG_FIRST && Tab[1].Key == 0x1000ull, "被顶掉的地址再出现 → 重新算第一条（顶掉第 1 格）");
  A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0u, &Nth);
  Check(A == RKG_HWQ_FAILLOG_COUNT && Nth == 0u, "地址 0 → 只计数，不进表");
  Check(RkgHwqFailLogNote(NULL, RKG_HWQ_FAILLOG_SLOTS, &Next, 0x1000ull, &Nth) == RKG_HWQ_FAILLOG_COUNT &&
        RkgHwqFailLogForget(NULL, RKG_HWQ_FAILLOG_SLOTS, 0x1000ull) == 0u, "表为空指针 → 不访问，只计数 / 回 0");
}

// ResetHwEngine 收尾受害组时的进度栅栏：要不要暂扣，暂扣之后作废成功、失败、没有结果时丢弃还是补写
// （RkgHwqHoldArmPlan / RkgHwqHoldRetire / RkgHwqHoldTake / RkgHwqHoldSettlePlan）。
// 开发板实测（HwSch = 2，d3d12probe -hang 的 a1）：复位核心把组 4106（CSG 2，culprit，in-flight 6，硬件上下文
// FFFFCB898B058FB0）的作业以 0xc00000b5 带错退役，三条硬件队列各两笔，进度值 5、6，5、6，8、9；之后作废上下文成功。
// 栅栏现场表：cs 3 队列 FFFFCB898C3AB490 栅栏 FFFFF70BA38A00C0 现值 4、系统已交 6；cs 4 队列 FFFFCB898C3A9F00 栅栏
// FFFFF70BA38A0140 现值 4、系统已交 6；cs 5 队列 FFFFCB898C3AA2C0 栅栏 FFFFF70BA38A01C0 现值 7、系统已交 9（各 held 2）。
// 队列地址在单测里只作暂扣表的键。作废失败、队列已拆、乱序与表满是设想值。
typedef struct {
  uint32_t Cs;
  uint64_t Queue;
  uint64_t Va;
  uint64_t Mem0;      // 复位前栅栏内存里的值
  uint64_t Job[2];    // 两笔在飞作业的进度值，按退役次序
} HOLD_BOARD_Q;

static const HOLD_BOARD_Q HoldBoardQ[3] = {
  { 3u, 0xFFFFCB898C3AB490ull, 0xFFFFF70BA38A00C0ull, 4u, { 5u, 6u } },
  { 4u, 0xFFFFCB898C3A9F00ull, 0xFFFFF70BA38A0140ull, 4u, { 5u, 6u } },
  { 5u, 0xFFFFCB898C3AA2C0ull, 0xFFFFF70BA38A01C0ull, 7u, { 8u, 9u } },
};

#define HOLD_BOARD_GROUP 4106u
#define HOLD_BOARD_ERROR 0xC00000B5u

// 栅栏内存的模型：驱动的写只增不减（与 RkgHwqFenceRaise 相同）
static void
HoldMemRaise (uint64_t *Mem, uint64_t Va, uint64_t Value)
{
  uint32_t q;

  for (q = 0; q < 3u; q++) {
    if (HoldBoardQ[q].Va == Va && Value > Mem[q]) {
      Mem[q] = Value;
    }
  }
}

// 复位核心收尾组 4106：按退役次序交六笔带错作业，照写的值写进 Mem。回暂扣（KEPT 或 MORE）的笔数，*Kept 带回新格数。
static uint32_t
HoldReplayRetire (RKG_HWQ_HOLD_SLOT *Tab, uint64_t *Mem, uint32_t *Kept)
{
  uint32_t Armed = (RkgHwqHoldArmPlan(1u, 1u, NULL) == RKG_HWQ_HOLD_ARM) ? 1u : 0u;
  uint32_t Held = 0u;
  uint32_t q, j, A;

  *Kept = 0u;
  for (q = 0; q < 3u; q++) {
    Mem[q] = HoldBoardQ[q].Mem0;
  }
  for (q = 0; q < 3u; q++) {
    for (j = 0; j < 2u; j++) {
      A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, Armed, 1u, 0u, HOLD_BOARD_GROUP, HoldBoardQ[q].Cs, HoldBoardQ[q].Queue,
                           HoldBoardQ[q].Job[j], HoldBoardQ[q].Va, Mem[q], HOLD_BOARD_ERROR, NULL);
      if (A == RKG_HWQ_HOLD_WRITE) {
        HoldMemRaise(Mem, HoldBoardQ[q].Va, HoldBoardQ[q].Job[j]);
      } else {
        Held++;
        *Kept += (A == RKG_HWQ_HOLD_KEPT) ? 1u : 0u;
      }
    }
  }
  return Held;
}

// 结算组 4106 的每一格：补写的值写进 Mem。Act[] 按动作计数（DISCARD / WRITE_BACK / DROP），*Reason 带回最后一格的原因。
static uint32_t
HoldReplaySettle (RKG_HWQ_HOLD_SLOT *Tab, uint32_t Outcome, uint32_t Alive, uint64_t *Mem, uint32_t *Act, uint32_t *Reason)
{
  RKG_HWQ_HOLD_SLOT S;
  uint32_t          N = 0u;
  uint32_t          A;

  Act[0] = Act[1] = Act[2] = 0u;
  while (RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, HOLD_BOARD_GROUP, &S) != 0u) {
    A = RkgHwqHoldSettlePlan(Outcome, Alive, 0u, Reason);   // 复位核心的受害组：结算之后不再等作废
    if (A == RKG_HWQ_HOLD_WRITE_BACK) {
      HoldMemRaise(Mem, S.Va, S.Value);
    }
    if (A <= RKG_HWQ_HOLD_DROP) {
      Act[A]++;
    }
    N++;
  }
  return N;
}

void
TestResetHold (void)
{
  static RKG_HWQ_HOLD_SLOT Tab[RKG_HWQ_HOLD_SLOTS];
  RKG_HWQ_HOLD_SLOT        S;
  uint64_t                 Mem[3];
  uint32_t                 Act[3];
  uint32_t                 Reason = 99u;
  uint32_t                 Kept = 0u;
  uint32_t                 Held, N, A, i, q;
  int                      Ok;

  Section("KMD-HWS-SUB-FENCE reset victim fence hold");

  // 要不要暂扣：记进受害表 → 有上下文句柄
  Check(RkgHwqHoldArmPlan(1u, 1u, &Reason) == RKG_HWQ_HOLD_ARM && Reason == RKG_HWQ_HOLD_R_OK,
        "开发板实测的现场：组 4106 记进受害表、有硬件上下文 → 暂扣");
  Check(RkgHwqHoldArmPlan(0u, 1u, &Reason) == RKG_HWQ_HOLD_NOARM && Reason == RKG_HWQ_HOLD_R_NOT_LISTED,
        "组超出受害表容量（不会被作废）→ 不暂扣");
  Check(RkgHwqHoldArmPlan(1u, 0u, &Reason) == RKG_HWQ_HOLD_NOARM && Reason == RKG_HWQ_HOLD_R_NO_CONTEXT,
        "组没有硬件上下文句柄 → 不暂扣");
  Check(RkgHwqHoldArmPlan(0u, 0u, &Reason) == RKG_HWQ_HOLD_NOARM && Reason == RKG_HWQ_HOLD_R_NOT_LISTED &&
        RkgHwqHoldArmPlan(1u, 1u, NULL) == RKG_HWQ_HOLD_ARM,
        "两项都不成立 → 先判受害表；出参为空时只回判定");

  // 作废成功：六笔都暂扣、不写；三条队列各一格（最大值 6、6、9，作业数 2）；结算全部丢弃，驱动不写
  memset(Tab, 0, sizeof(Tab));
  Held = HoldReplayRetire(Tab, Mem, &Kept);
  Ok = (Held == 6u && Kept == 3u && Mem[0] == 4u && Mem[1] == 4u && Mem[2] == 7u);
  for (q = 0; q < 3u; q++) {
    Ok = Ok && Tab[q].Group == HOLD_BOARD_GROUP && Tab[q].Cs == HoldBoardQ[q].Cs && Tab[q].Value == HoldBoardQ[q].Job[1] &&
         Tab[q].Va == HoldBoardQ[q].Va && Tab[q].First == HoldBoardQ[q].Mem0 && Tab[q].Jobs == 2u &&
         Tab[q].Error == HOLD_BOARD_ERROR;
  }
  Check(Ok, "开发板实测的六笔：全部暂扣（%u 笔、%u 格），栅栏留在 %llu、%llu、%llu（要 4、4、7）；"
        "三格为 cs 3/4/5、值 6/6/9、作业数 2、暂扣时栅栏 4/4/7、错误码 0xc00000b5", Held, Kept,
        (unsigned long long)Mem[0], (unsigned long long)Mem[1], (unsigned long long)Mem[2]);
  N = HoldReplaySettle(Tab, RKG_HWQ_HOLD_INV_OK, 1u, Mem, Act, &Reason);
  Check(N == 3u && Act[RKG_HWQ_HOLD_DISCARD] == 3u && Reason == RKG_HWQ_HOLD_R_INVALIDATED && Mem[0] == 4u && Mem[1] == 4u &&
        Mem[2] == 7u && RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, 0u, &S) == 0u,
        "作废成功（开发板实测 STATUS_SUCCESS）：三格都丢弃，驱动不写，栅栏留给系统了结（%llu、%llu、%llu），表已空",
        (unsigned long long)Mem[0], (unsigned long long)Mem[1], (unsigned long long)Mem[2]);

  // 作废失败：补写 6、6、9（开窗口之前）
  memset(Tab, 0, sizeof(Tab));
  (void)HoldReplayRetire(Tab, Mem, &Kept);
  N = HoldReplaySettle(Tab, RKG_HWQ_HOLD_INV_FAILED, 1u, Mem, Act, &Reason);
  Check(N == 3u && Act[RKG_HWQ_HOLD_WRITE_BACK] == 3u && Reason == RKG_HWQ_HOLD_R_INV_FAILED && Mem[0] == 6u && Mem[1] == 6u &&
        Mem[2] == 9u, "作废失败：三格补写，栅栏到 %llu、%llu、%llu（要 6、6、9，即每条队列最后一笔作业的进度值）",
        (unsigned long long)Mem[0], (unsigned long long)Mem[1], (unsigned long long)Mem[2]);

  // 没有调回调 / 没有作废结果：同样补写，原因分开写
  memset(Tab, 0, sizeof(Tab));
  (void)HoldReplayRetire(Tab, Mem, &Kept);
  N = HoldReplaySettle(Tab, RKG_HWQ_HOLD_INV_SKIPPED, 1u, Mem, Act, &Reason);
  Check(N == 3u && Act[RKG_HWQ_HOLD_WRITE_BACK] == 3u && Reason == RKG_HWQ_HOLD_R_INV_SKIPPED && Mem[2] == 9u,
        "没有调作废回调（判定不作废或回调表里没有）：补写，原因 not invalidated");
  memset(Tab, 0, sizeof(Tab));
  (void)HoldReplayRetire(Tab, Mem, &Kept);
  N = HoldReplaySettle(Tab, RKG_HWQ_HOLD_INV_NONE, 1u, Mem, Act, &Reason);
  Check(N == 3u && Act[RKG_HWQ_HOLD_WRITE_BACK] == 3u && Reason == RKG_HWQ_HOLD_R_NO_RESULT && Mem[0] == 6u,
        "ResetHwEngine 提前返回、没有这个组的作废结果：补写，原因 no invalidate result");

  // 队列已拆：作废失败时不写（系统已回收栅栏）；作废成功时照样按丢弃记
  Check(RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_FAILED, 0u, 0u, &Reason) == RKG_HWQ_HOLD_DROP &&
          Reason == RKG_HWQ_HOLD_R_QUEUE_GONE,
        "作废失败、队列已拆 → 不写，原因：组或队列已拆");
  Check(RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_OK, 0u, 0u, &Reason) == RKG_HWQ_HOLD_DISCARD &&
          Reason == RKG_HWQ_HOLD_R_INVALIDATED,
        "作废成功、队列已拆 → 丢弃（先判作废结果）");
  Check(RkgHwqHoldSettlePlan(7u, 1u, 0u, &Reason) == RKG_HWQ_HOLD_WRITE_BACK && Reason == RKG_HWQ_HOLD_R_NO_RESULT &&
        RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_OK, 1u, 0u, NULL) == RKG_HWQ_HOLD_DISCARD,
        "不认识的作废结果 → 按没有结果补写；出参为空时只回动作");

  // 暂扣中的其余照写：作业正常完成、队列号已拆；没有表、组号 0、没有写地址按不在暂扣中
  memset(Tab, 0, sizeof(Tab));
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 0u, 0u, HOLD_BOARD_GROUP, 3u, HoldBoardQ[0].Queue, 5u, HoldBoardQ[0].Va,
                       4u, 0u, &Reason);
  Check(A == RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_JOB_OK && Tab[0].Group == 0u, "暂扣中、作业正常完成 → 照写，不进表");
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 1u, HOLD_BOARD_GROUP, 3u, HoldBoardQ[0].Queue, 5u, HoldBoardQ[0].Va,
                       4u, HOLD_BOARD_ERROR, &Reason);
  Check(A == RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_QUEUE_DEAD && Tab[0].Group == 0u,
        "暂扣中、队列号已拆（拆队列返回之前要写完栅栏）→ 照写");
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 0u, 1u, 0u, HOLD_BOARD_GROUP, 3u, HoldBoardQ[0].Queue, 5u, HoldBoardQ[0].Va,
                       4u, HOLD_BOARD_ERROR, &Reason);
  Check(A == RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_NOT_ARMED, "不在暂扣中（正常退役）→ 照写");
  Check(RkgHwqHoldRetire(NULL, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 1u, 5u, 1u, 4u, 0u, &Reason) ==
          RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_NOT_ARMED &&
        RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, 0u, 3u, 1u, 5u, 1u, 4u, 0u, NULL) == RKG_HWQ_HOLD_WRITE &&
        RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 1u, 5u, 0u, 4u, 0u, NULL) ==
          RKG_HWQ_HOLD_WRITE && Tab[0].Group == 0u,
        "没有表、组号 0（与空格同值）、写地址 0 → 照写，不动表");

  // 乱序：先 6 后 5，格里留 6 与它的写地址
  memset(Tab, 0, sizeof(Tab));
  (void)RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 0x10ull, 6u, 0x2000ull, 4u, 1u, NULL);
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 0x10ull, 5u, 0x3000ull, 4u, 2u, NULL);
  Check(A == RKG_HWQ_HOLD_MORE && Tab[0].Value == 6u && Tab[0].Va == 0x2000ull && Tab[0].Jobs == 2u && Tab[0].Error == 1u,
        "乱序退役（先 6 后 5）→ 并入同一格，值留 6、地址留 6 那一笔的，作业数 2，错误码留第一笔的");
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 0x11ull, 7u, 0x4000ull, 4u, 1u, NULL);
  Check(A == RKG_HWQ_HOLD_KEPT && Tab[1].Queue == 0x11ull, "同一组同一队列号、换了队列对象（拆后重建）→ 另记一格");

  // 表满：新的队列照写，已有的队列仍并入
  memset(Tab, 0, sizeof(Tab));
  for (i = 0; i < RKG_HWQ_HOLD_SLOTS; i++) {
    (void)RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, 0x1000u + i / 8u, i % 8u, 0x100ull + i, 2u, 0x8000ull + i * 8u,
                           1u, 1u, NULL);
  }
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, 0x2000u, 0u, 0x900ull, 2u, 0x9000ull, 1u, 1u, &Reason);
  Check(A == RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_TABLE_FULL, "表满（%u 格）时新来的队列 → 照写，原因：表满",
        RKG_HWQ_HOLD_SLOTS);
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, 0x1000u, 0u, 0x100ull, 3u, 0x8000ull, 1u, 1u, NULL);
  Check(A == RKG_HWQ_HOLD_MORE && Tab[0].Value == 3u, "表满时已有的队列 → 仍并入，值抬到 3");

  // 按组取：只取这个组的格；组号 0 取任意一格
  Check(RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, 0x1001u, &S) == 1u && S.Group == 0x1001u && S.Cs == 0u &&
        Tab[8].Group == 0u && Tab[0].Group == 0x1000u, "按组 0x1001 取 → 取到它的第一格（cs 0），其余组的格不动");
  N = 0u;
  while (RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, 0u, &S) != 0u) {
    N++;
  }
  Check(N == RKG_HWQ_HOLD_SLOTS - 1u && RkgHwqHoldTake(NULL, RKG_HWQ_HOLD_SLOTS, 0u, &S) == 0u &&
        RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, 0u, NULL) == 0u, "组号 0 逐格取空（%u 格）；表或出参为空 → 回 0", N);
  Check(strcmp(RkgHwqHoldReasonName(99u), "?") == 0 && strcmp(RkgHwqHoldSettleName(99u), "?") == 0 &&
        strcmp(RkgHwqHoldSettleName(RKG_HWQ_HOLD_WRITE_BACK), "written back") == 0,
        "日志名：未定义的取值 → ?；补写 → written back");
}

// 驱动杀组（作业超时）并报 GPU_ENGINE_TIMEOUT 之后的进度栅栏：暂扣到系统调 ResetHwEngine 作废上下文
// （RkgHwqHoldArmPlan / RkgHwqHoldRetire / RkgHwqHoldTakeQueue / RkgHwqHoldSettlePlan / 日志名）。
// 开发板实测（HwSch = 2，d3d12probe -hang）：作业超时 5000 ms 杀掉组 4111（CSG 4、硬件上下文
// FFFF888F3A4FEEB0），三条硬件队列 cs 3 FFFF888F38FF1750 栅栏 FFFFF702B49C00C0、cs 4 FFFF888F38FF1B10 栅栏
// FFFFF702B49C0140、cs 5 FFFF888F38FF1CF0 栅栏 FFFFF702B49C01C0，杀组前栅栏 4、4、7，在飞作业 5、6，5、6，8、9 以 0xc00000b5
// 带错退役；当时驱动当场写出 5、5、8 并报 MONITORED_FENCE_SIGNALED，应用读到 first=0x1。杀组之后到达的提交（cs 3 的 7）、
// 作废之前拆队列、取受害表之后才被杀的组是设想值。
typedef struct {
  uint32_t Cs;
  uint64_t Queue;
  uint64_t Va;
  uint64_t Mem0;      // 杀组前栅栏内存里的值
  uint64_t Job[2];    // 两笔在飞作业的进度值，按退役次序
} KILL_BOARD_Q;

static const KILL_BOARD_Q KillBoardQ[3] = {
  { 3u, 0xFFFF888F38FF1750ull, 0xFFFFF702B49C00C0ull, 4u, { 5u, 6u } },
  { 4u, 0xFFFF888F38FF1B10ull, 0xFFFFF702B49C0140ull, 4u, { 5u, 6u } },
  { 5u, 0xFFFF888F38FF1CF0ull, 0xFFFFF702B49C01C0ull, 7u, { 8u, 9u } },
};

#define KILL_BOARD_GROUP 4111u

void
TestKillHold (void)
{
  static RKG_HWQ_HOLD_SLOT Tab[RKG_HWQ_HOLD_SLOTS];
  RKG_HWQ_HOLD_SLOT        S;
  uint64_t                 Mem[3];
  uint32_t                 Reason = 99u;
  uint32_t                 Held = 0u, Kept = 0u, Keep = 0u, A, j, q;
  int                      Ok;

  Section("KMD-HWS-SUB-FENCE killed group fence hold");

  // 杀组：刚置上待作废标记、有硬件上下文 → 暂扣；六笔全部暂扣、不写
  memset(Tab, 0, sizeof(Tab));
  for (q = 0; q < 3u; q++) {
    Mem[q] = KillBoardQ[q].Mem0;
  }
  Check(RkgHwqHoldArmPlan(1u, 1u, &Reason) == RKG_HWQ_HOLD_ARM && Reason == RKG_HWQ_HOLD_R_OK,
        "开发板实测的现场：组 4111 被作业超时杀掉、带待作废标记与硬件上下文 FFFF888F3A4FEEB0 → 暂扣");
  for (q = 0; q < 3u; q++) {
    for (j = 0; j < 2u; j++) {
      A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, KILL_BOARD_GROUP, KillBoardQ[q].Cs, KillBoardQ[q].Queue,
                           KillBoardQ[q].Job[j], KillBoardQ[q].Va, Mem[q], 0xC00000B5u, NULL);
      Held += (A == RKG_HWQ_HOLD_KEPT || A == RKG_HWQ_HOLD_MORE) ? 1u : 0u;
      Kept += (A == RKG_HWQ_HOLD_KEPT) ? 1u : 0u;
    }
  }
  Check(Held == 6u && Kept == 3u && Mem[0] == 4u && Mem[1] == 4u && Mem[2] == 7u,
        "开发板实测的六笔（5、6，5、6，8、9）：全部暂扣（%u 笔、%u 格），栅栏留在 4、4、7，不是当时写出的 5、5、8", Held, Kept);

  // 杀组之后、作废之前 cs 3 又到一笔（排空时带错退役）：并进 cs 3 的格，值抬到 7
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, 7u, KillBoardQ[0].Va,
                       Mem[0], 0xC00000B5u, NULL);
  Check(A == RKG_HWQ_HOLD_MORE && Tab[0].Value == 7u && Tab[0].Jobs == 3u && Tab[0].First == 4u,
        "待作废组的提交（cs 3 值 7）→ 并入 cs 3 的格：值 7、作业数 3、暂扣时栅栏 4");

  // 作废之前拆 cs 3：按组号、队列号与队列对象取出这一格补写；对象不符、组号 0 取不到
  Check(RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[1].Queue, &S) == 0u &&
          RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, 0u, 3u, KillBoardQ[0].Queue, &S) == 0u &&
          RkgHwqHoldTakeQueue(NULL, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, &S) == 0u &&
          RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, NULL) == 0u,
        "拆队列取格：队列对象不符、组号 0、表或出参为空 → 回 0");
  Ok = RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, &S) == 1u;
  if (Ok && S.Value > Mem[0]) {
    Mem[0] = S.Value;
  }
  Check(Ok && S.Value == 7u && S.Va == KillBoardQ[0].Va && Tab[0].Group == 0u && Tab[1].Group == KILL_BOARD_GROUP &&
          Tab[2].Group == KILL_BOARD_GROUP && Mem[0] == 7u &&
          RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, &S) == 0u,
        "作废之前拆 cs 3：取出 cs 3 的格（值 7、栅栏 FFFFF702B49C00C0），补写到 7；cs 4、cs 5 的格不动；再取回 0");

  // 结算：没有作废结果而组仍等着作废 → 留在表里；其余次序不变
  Check(RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_NONE, 1u, 1u, &Reason) == RKG_HWQ_HOLD_KEEP &&
          Reason == RKG_HWQ_HOLD_R_WAIT_INVALIDATE,
        "取受害表之后才被杀的组（没有作废结果、仍带待作废标记）→ 留到下一次 ResetHwEngine");
  Check(RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_OK, 1u, 1u, &Reason) == RKG_HWQ_HOLD_DISCARD &&
          Reason == RKG_HWQ_HOLD_R_INVALIDATED &&
          RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_FAILED, 1u, 1u, &Reason) == RKG_HWQ_HOLD_WRITE_BACK &&
          Reason == RKG_HWQ_HOLD_R_INV_FAILED &&
          RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_SKIPPED, 1u, 1u, &Reason) == RKG_HWQ_HOLD_WRITE_BACK &&
          Reason == RKG_HWQ_HOLD_R_INV_SKIPPED &&
          RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_NONE, 0u, 1u, &Reason) == RKG_HWQ_HOLD_DROP &&
          Reason == RKG_HWQ_HOLD_R_QUEUE_GONE,
        "组仍带待作废标记时：作废成功 → 丢弃；作废失败、没调回调 → 补写；队列已拆 → 不写（先于留下判）");
  for (q = 0; q < RKG_HWQ_HOLD_SLOTS; q++) {
    if (Tab[q].Group != 0u &&
        RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_NONE, 1u, 1u, NULL) == RKG_HWQ_HOLD_KEEP) {
      Keep++;
    }
  }
  Check(Keep == 2u && Tab[1].Value == 6u && Tab[2].Value == 9u, "留下的两格仍是 cs 4 值 6、cs 5 值 9");
  for (q = 0; q < RKG_HWQ_HOLD_SLOTS; q++) {
    if (Tab[q].Group != 0u && RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_OK, 1u, 0u, NULL) == RKG_HWQ_HOLD_DISCARD) {
      memset(&Tab[q], 0, sizeof(Tab[q]));
    }
  }
  Check(Tab[1].Group == 0u && Tab[2].Group == 0u && Mem[1] == 4u && Mem[2] == 7u,
        "下一次 ResetHwEngine 作废成功 → 两格丢弃，栅栏仍是 4、7（由系统了结时写成 UINT64_MAX）");

  // 日志名
  Check(strcmp(RkgHwqHoldSrcName(RKG_HWQ_HOLD_SRC_RESET), "reset hw engine") == 0 &&
          strcmp(RkgHwqHoldSrcName(RKG_HWQ_HOLD_SRC_KILL), "group killed by the driver") == 0 &&
          strcmp(RkgHwqHoldSrcName(RKG_HWQ_HOLD_SRC_WAITCTX), "submission to a group killed by the driver") == 0 &&
          strcmp(RkgHwqHoldSrcName(RKG_HWQ_HOLD_SRC_NONE), "?") == 0 &&
          strcmp(RkgHwqHoldSettleName(RKG_HWQ_HOLD_KEEP), "kept") == 0 &&
          strcmp(RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_WAIT_INVALIDATE), "?") != 0 &&
          strcmp(RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_QUEUE_DESTROY), "?") != 0 &&
          strcmp(RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_ADAPTER_RESET), "?") != 0 &&
          strcmp(RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_QUEUE_GONE), "?") != 0,
        "日志名：三个来源、留下（kept）与新增的三个原因都有名字；来源 0 → ?");
}

// CSG 请求等不到确认那一刻的现场判读（driver/engreset_calc.c 的 RkgErCsgAckVerdict）。三种情形取自开发板
// 的读数：同槽的请求 0.8 ms 前全部应答、0.4 ms 后 TERMINATE 等满 100 ms 不应答。而"那一刻的 req/ack 停在哪一位"
// 以前没有读数，所以"没送到"与"送到了固件不认"分不开。
// 门铃的判据（已按板上读数修正）：门铃是翻位信号，响门铃把 req 写成与 ack 相反、固件取走一次才把 ack 抄成同一个值
// （group.c 的 RkgRingCsgDoorbells 里调的 CsfToggleReqs、csffw.c 的 CsfToggleReqs；参考 panthor_fw.h 的事件位定义
// 写 req 位 = !ack 位、panthor_fw.c 的 panthor_fw_csg_wait_acks 以 (ack & mask) == req 算应答）。因此 req 位 == ack 位 = 固件已经取走，req 位 != ack 位 = 还在等固件取。
// 后三组输入是三次上板超时行的原文（slot / req / ack / 门铃）：ENC 组 12873 在 CSG 7、DEC 组 4348 在 CSG 6、
// DEC 组 4832 在 CSG 3；三例的门铃 req 与 ack 逐字相同，判读都是"门铃已取走而状态域没变"。
void
TestErCsgAckVerdict (void)
{
  RKG_ER_CSG_ACK_INPUT In;
  uint32_t             V[6];
  int                  i, j;

  Section("KMD-RCV-ENG csg ack verdict");

  memset(&In, 0, sizeof(In));
  In.Slot = 5;                                       // 开发板实测：组 15360 在 CSG 5
  In.WantState = 0u;                                 // TERMINATE = 0
  In.HwOn = 1u;
  In.IfaceReady = 1u;
  In.WaitedUs = 100772u;                             // 开发板实测：38918.875862 → 38918.976636

  // 1. 已应答：状态域就是 TERMINATE（0）。同槽的其它位不妨碍判定。
  In.Req = 0x00000000u;
  In.Ack = 0x00000000u;
  In.DoorbellReq = 1u << 5;
  In.DoorbellAck = 0u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_REQ_ACKED, "已应答：ack 的状态域已是 TERMINATE（req %08x ack %08x）",
        In.Req, In.Ack);

  // 2. 门铃没被取走：状态域还停在 START，全局 doorbell_req 的第 5 位与 ack **不同**（翻位信号还没被固件取走）。
  In.Ack = 0x00000001u;                              // START
  In.DoorbellReq = 0x00000020u;
  In.DoorbellAck = 0x00000000u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_DOORBELL_NOT_TAKEN,
        "门铃没被取走：doorbell_req 第 5 位 %08x 与 ack 第 5 位 %08x 不同（翻位还在等固件取），状态域仍是 START",
        In.DoorbellReq, In.DoorbellAck);

  // 3. 门铃取走了而状态域没变：req 位与 ack 位相同（固件把 ack 抄回了同一个值），ack 的状态域还是 START。
  In.DoorbellAck = 0x00000020u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED,
        "门铃取走了而状态域没变：doorbell req %08x ack %08x 逐位相同，CSG ack 仍 %u", In.DoorbellReq, In.DoorbellAck,
        In.Ack & 7u);

  // 4. 事件位没取走：槽上还有固件置的 SYNC_UPDATE / IDLE / 进度计时事件没应答时，先收走再发，不判引擎死。
  In.Req = 0x10000000u;                              // SYNC_UPDATE
  In.Ack = 0x00000001u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_EVENTS_UNACKED,
        "事件没取走：req %08x ack %08x，未应答事件 %08x", In.Req, In.Ack, (In.Req ^ In.Ack) & RKG_ER_CSG_EVT_MASK);
  In.Req = 0x90000000u;                              // SYNC_UPDATE | PROGRESS_TIMER_EVENT
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_EVENTS_UNACKED, "两个事件位都在（req %08x）：同一判定", In.Req);
  // 事件位收走（req 与 ack 的这些位相同）之后回到上一类判定。
  In.Req = 0x00000000u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED, "事件位收走、门铃已取走：回到门铃取走而状态域没变");

  // 5. 引擎不在：门铃写不下去（HwOn / iface ready），或引擎已判死——请求没有去处，不是固件不认这个转换。
  In.HwOn = 0u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_ENGINE_DOWN, "HwOn 0：引擎不在");
  In.HwOn = 1u;
  In.IfaceReady = 0u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_ENGINE_DOWN, "iface ready 0：引擎不在");
  In.IfaceReady = 1u;
  In.Faulted = 1u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_ENGINE_DOWN, "引擎已判死：引擎不在");
  // 已应答优先于引擎不在：状态域已经是 TERMINATE 时按已确认收，不重复判死。
  In.Ack = 0x00000000u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_REQ_ACKED, "状态域已是 TERMINATE 且引擎已判死：仍按已应答收");
  In.Faulted = 0u;

  // 6. 开发板上三次超时行的原文（现场签名）：状态域 req = TERMINATE(0)、ack = SUSPEND(2)，status_state = 1，
  //    门铃 req 与 ack 逐字相同（固件已取走），未应答事件 0。三例判读都应是"门铃取走而状态域没变"。
  In.Slot = 7;                                       // ENC 组 12873
  In.Req = 0x10000030u;
  In.Ack = 0x10000032u;
  In.DoorbellReq = 0x0000005du;
  In.DoorbellAck = 0x0000005du;
  In.SlotDoorbellReq = 0x0000003fu;
  In.SlotDoorbellAck = 0x0000003fu;
  In.StatusState = 0x00000001u;                      // IS_IDLE
  In.WaitedUs = 124225u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED,
        "[board] ENC 组 12873 CSG 7：req %08x ack %08x（状态域 %u/%u）、门铃 %08x 与 %08x 相同 → 门铃已取走、状态域没变",
        In.Req, In.Ack, In.Req & 7u, In.Ack & 7u, In.DoorbellReq, In.DoorbellAck);
  In.Slot = 6;                                       // DEC 组 4348
  In.Req = 0x10000010u;
  In.Ack = 0x10000012u;
  In.DoorbellReq = 0x0000003bu;
  In.DoorbellAck = 0x0000003bu;
  In.WaitedUs = 120893u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED,
        "[board] DEC 组 4348 CSG 6：req %08x ack %08x、门铃 %08x → 同一判读", In.Req, In.Ack, In.DoorbellReq);
  In.Slot = 3;                                       // DEC 组 4832
  In.Req = 0x00000000u;
  In.Ack = 0x00000002u;
  In.DoorbellReq = 0x000000feu;
  In.DoorbellAck = 0x000000feu;
  In.WaitedUs = 121624u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED,
        "[board] DEC 组 4832 CSG 3：req %08x ack %08x、门铃 %08x → 同一判读", In.Req, In.Ack, In.DoorbellReq);

  // 7. 重发一次的条件：三类"请求没被固件处理"的现场值得再发一次（收走事件位、重翻门铃），
  //    已应答与引擎不在不值得。六个名字都非空且互不相同。
  V[0] = RKG_ER_CSG_REQ_ACKED;
  V[1] = RKG_ER_CSG_DOORBELL_NOT_TAKEN;
  V[2] = RKG_ER_CSG_STATE_UNCHANGED;
  V[3] = RKG_ER_CSG_EVENTS_UNACKED;
  V[4] = RKG_ER_CSG_ENGINE_DOWN;
  Check(RkgErCsgAckRetryable(V[0]) == 0 && RkgErCsgAckRetryable(V[4]) == 0 &&
        RkgErCsgAckRetryable(V[1]) == 1 && RkgErCsgAckRetryable(V[2]) == 1 && RkgErCsgAckRetryable(V[3]) == 1,
        "重发：门铃没被取走 / 门铃取走而状态域没变 / 事件没取走 三类；已应答与引擎不在不重发");
  V[5] = RKG_ER_CSG_ENGINE_DOWN + 1u;
  for (i = 0; i < 6; i++) {
    for (j = i + 1; j < 6; j++) {
      if (strcmp(RkgErCsgAckName(V[i]), RkgErCsgAckName(V[j])) == 0) {
        Check(0, "判定名重复：%u 与 %u 都写作 \"%s\"", V[i], V[j], RkgErCsgAckName(V[i]));
        return;
      }
    }
  }
  Check(1, "五个判定各有一个不同的日志名（含越界值的兜底名）");
}

// 发终止前把该槽状态域以外的请求位收干净的判定（driver/engreset_calc.c 的 RkgErCsgDrainPlan）。输入是开发板上三次
// 超时那一刻的 req/ack 原文，以及"该槽还留着没被取走的 ENDPOINT_CONFIG"的构造现场。
void
TestErCsgDrainPlan (void)
{
  RKG_ER_CSG_DRAIN_INPUT In;
  RKG_ER_CSG_DRAIN_OUT   Out;

  Section("KMD-RCV-ENG csg drain plan");

  // 1. 上板现场的 req/ack（ENC 组 12873 CSG 7）：bit4 两边都是 1、bit5 两边都是 0，事件位 0 → 已经收干净。
  memset(&In, 0, sizeof(In));
  memset(&Out, 0xFF, sizeof(Out));
  In.Req = 0x10000030u;
  In.Ack = 0x10000032u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_DONE && Out.Pending == 0u && Out.EvtAck == 0u,
        "[board] req %08x ack %08x：状态域以外的位都与 ack 相等，不等固件（Pending %08x）", In.Req, In.Ack, Out.Pending);

  // 2. 还有固件置的事件位（SYNC_UPDATE = bit28）：把 ack 那段抄回 req 应答，不判死、不等待。
  In.Req = 0x10000030u;
  In.Ack = 0x00000032u;                              // bit28 只在 req 有 → 未应答事件
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_ACK_EVT && Out.EvtAck == 0x10000000u &&
        Out.Pending == 0x10000000u,
        "事件位没取走（req %08x ack %08x）：要应答 %08x，先收再发", In.Req, In.Ack, Out.EvtAck);
  In.Req = 0x90000030u;                              // SYNC_UPDATE | PROGRESS_TIMER_EVENT
  In.Ack = 0x00000032u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_ACK_EVT && Out.EvtAck == 0x90000000u,
        "两个事件位都在：一并应答 %08x", Out.EvtAck);

  // 3. 还留着没被固件取走的 ENDPOINT_CONFIG（bit4）：host 不能自己应答翻位请求，只能等（上板未应答 EP_CFG 的构造现场）。
  In.Req = 0x00000010u;
  In.Ack = 0x00000002u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_WAIT_UPDATE && Out.EvtAck == 0u && Out.Pending == 0x10u,
        "EP_CFG 还没被取走（req %08x ack %08x）：只能等固件取走", In.Req, In.Ack);
  In.Req = 0x00000030u;                              // EP_CFG + STATUS_UPDATE
  In.Ack = 0x00000002u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_WAIT_UPDATE && Out.Pending == 0x30u,
        "EP_CFG 与 STATUS_UPDATE 都没被取走：Pending %08x，仍只能等", Out.Pending);

  // 4. 到上限：EXPIRED，把还没收干净的位与还要应答的事件位一并交回调用者，不再让它等（不放大等待）。
  In.Expired = 1u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_EXPIRED && Out.Pending == 0x30u,
        "到期：EXPIRED（Pending %08x），带着没收干净的现场继续发终止", Out.Pending);
  In.Req = 0x10000030u;
  In.Ack = 0x00000032u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_EXPIRED && Out.EvtAck == 0x10000000u,
        "到期且事件位还挂着：仍返回 EXPIRED（避免固件持续置位时循环不停），事件位一并交回 %08x", Out.EvtAck);
  In.Expired = 0u;
  // 5. 空输入不崩：按已收干净处理。
  Check(RkgErCsgDrainPlan(NULL, &Out) == RKG_ER_CSG_DRAIN_DONE, "无输入：按已收干净");
  Check(RkgErCsgDrainPlan(&In, NULL) == RKG_ER_CSG_DRAIN_DONE, "无输出：判定照样返回");
}

// 未应答位按名字枚举（driver/engreset_calc.c 的 RkgErCsgUnackedText）：上板要看的日志文字就是这一份，不能只写十六进制。
void
TestErCsgUnackedText (void)
{
  char Buf[RKG_ER_CSG_BITS_TEXT_MAX];
  char Small[8];
  uint32_t Len;

  Section("KMD-RCV-ENG csg unacked bits text");

  Len = RkgErCsgUnackedText(0x10000030u, 0x10000030u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(Len == 4u && strcmp(Buf, "none") == 0, "req 与 ack 相同：写 none（\"%s\"）", Buf);

  (void)RkgErCsgUnackedText(0x00000000u, 0x00000002u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(strcmp(Buf, "STATE req=TERMINATE ack=SUSPEND") == 0, "[board] req %08x ack %08x → \"%s\"", 0u, 2u, Buf);

  (void)RkgErCsgUnackedText(0x10000030u, 0x00000012u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(strcmp(Buf, "STATE req=TERMINATE ack=SUSPEND STATUS_UPDATE(5) SYNC_UPDATE(28)") == 0,
        "状态域 + EP_CFG 相等 + 两个位不同 → \"%s\"", Buf);

  (void)RkgErCsgUnackedText(0x80000000u, 0x40000000u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(strcmp(Buf, "DOORBELL(30) PROGRESS_TIMER_EVENT(31)") == 0, "两个高位 → \"%s\"", Buf);

  (void)RkgErCsgUnackedText(0x00000008u, 0x00000000u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(strcmp(Buf, "OTHER") == 0, "不认识的位写 OTHER（十六进制在日志行里）：\"%s\"", Buf);

  // 缓冲区不够时不越界、结尾仍有 NUL（日志单行预算有限，截断是正常路径）。
  memset(Small, 'X', sizeof(Small));
  Len = RkgErCsgUnackedText(0x90000010u, 0x00000002u, Small, (uint32_t)sizeof(Small));
  Check(Len == (uint32_t)sizeof(Small) - 1u && Small[(uint32_t)sizeof(Small) - 1u] == '\0',
        "缓冲区 8 字节：写满 7 字节并留 NUL（\"%s\"）", Small);
  Check(RkgErCsgUnackedText(0x00000000u, 0x00000002u, NULL, 0u) == 0u, "无缓冲：返回 0，不写");
}
