// hosttest_sched.h：主机自测 hosttest_sched 各源文件共用的声明。
//   test/hosttest_sched.c 是主文件：检查骨架（Check、Section 与分节小计）与 main，main 按固定顺序调用各节入口，
//   输出的节序与逐条 ok/FAIL 由它决定。各节的用例按主题分在 test/sched/test_*.c，每份单独编译，只改一份时
//   test/run-sched.ps1 只重编这一份再链接。
//   本头文件只放跨源文件用到的东西：驱动头的包含、挂起请求推进的单槽模型 SUSP_SIM 与它的三个操作（定义在
//   test/sched/test_susp.c，test_jobtimeout.c 也用）、Check 与 Section、各节入口的原型。只在一个源文件里用到的
//   保持 static，留在那个文件里。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#ifndef HOSTTEST_SCHED_H
#define HOSTTEST_SCHED_H

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "resvlink.h"
#include "suspack.h"
#include "preemptplan.h"
#include "pfplan.h"            // 页错误记到哪里、何时上报、报哪个号（RkgPfPlan）
#include "pwrsave.h"          // 退役表一批的上报顺序（RkgPsRetireReportPlan，抢占应答前报出的完成值）
#include "hwq.h"
#include "hwq_calc.h"         // 引擎复位窗口里的上报判定（RkgHwqWinPlan / RkgHwqWinResume）
#include "jobseq.h"
#include "pfscene.h"           // 映射变更表的查表、MOVE48 目标、时间戳链与节点邻近的行（RkgPfs*）
#include "killplan.h"          // 杀组之后的上报判定（RkgKillReportPlan）
#include "engreset.h"         // CSG 请求超时那一刻的判读（RkgErCsgAckVerdict）
#include "jobtimeout.h"        // 硬件调度下作业超时到期的改判（RkgJobTimeoutExpiryPlan）与离槽、回槽的剩余超时

// 挂起请求推进的单槽模型（说明见 test/sched/test_susp.c 的"挂起请求的推进"一节）
typedef struct _SUSP_SIM {
  uint32_t Present;      // 槽上有组
  uint32_t Origin;       // 记录的发起方位图
  uint64_t SentAt;       // 发出时刻（µs）；0 = 没发出
  int32_t  Waits;        // PreemptSuspWaits
  uint32_t Writes;       // 写 SUSPEND 的次数
  uint32_t Reports;      // 解绑后按发起方收尾的次数
  uint32_t Kills;        // 终止这个 CSG 的次数
  uint32_t Escalates;    // 升级的次数
} SUSP_SIM;

// test/hosttest_sched.c
void Check (int Ok, const char *Fmt, ...);
void Section (const char *Name);

// test/sched/test_susp.c
void SimRequest (SUSP_SIM *S, uint32_t Origin, uint32_t Send, uint64_t NowUs);
uint32_t SimRound (SUSP_SIM *S, uint64_t NowUs, uint32_t Usable, uint32_t Acked, uint32_t BadCs, uint32_t TermAcked,
                   uint32_t *Plan);
void SimInit (SUSP_SIM *S);

// 各节入口：按所在文件分组，组内按 main 的调用次序
// test/sched/test_susp.c
void TestSuspAckPending (void);
void TestOomHold (void);
void TestOomDrop (void);
void TestOomDropPickSlot (void);
void TestSuspRounds (void);
void TestSuspStuckAfterMidResume (void);
void TestPreemptAnswer (void);
void TestPageFaultPlan (void);
void TestSuspendGate (void);
void TestDeferredSuspend (void);
void TestRingSpace (void);
void TestRingSecondPage (void);
void TestRingJobStart (void);
void TestRingPushUnchanged (void);
// test/sched/test_hwqsub.c
void TestSubmitCheck (void);
void TestFenceGpu (void);
void TestHangPlan (void);
void TestOrderGate (void);
void TestFenceRegistry (void);
void TestGdiSeal (void);
void TestInjectAndSelfReset (void);
void TestSysStale (void);
void TestTdrLog (void);
void TestFenceState (void);
void TestSyncobjReuse (void);
void TestStreamRange (void);
void TestSchedStall (void);
// test/sched/test_jobtimeout.c
void TestJobTimeoutKill (void);
void TestJobTimeoutHwsProbe (void);
void TestKillReportPlan (void);
// test/sched/test_reset.c
void TestResetWindow (void);
void TestResetWindowAbandon (void);
void TestResetWindowSysGated (void);
void TestResetSteps (void);
void TestResetInvalidate (void);
void TestResetHold (void);
void TestKillHold (void);
void TestErCsgAckVerdict (void);
void TestErCsgDrainPlan (void);
void TestErCsgUnackedText (void);
// test/sched/test_pfs.c
void TestPfsHistFind (void);
void TestPfsUnmapFind (void);
void TestPfsMov48Targets (void);
void TestPfsChains (void);
void TestPfsFragDiag (void);
void TestPfsPlistSnap (void);
void TestPfsTilerCtx (void);
void TestPfsPlistScan (void);
void TestPfsPlistSource (void);
void TestPfsFaultDecode (void);
void TestPfsScan (void);
void TestPfsPoison (void);
void TestPfsPushTrace (void);

#endif  // HOSTTEST_SCHED_H
