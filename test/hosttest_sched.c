// hosttest_sched.c：预留区可达挂起门、系统挂起推迟判定、硬件队列提交的核对与返回值、ResetHwEngine 的卡住项判定、写环前
// 环空间判定（硬件队列与软件调度共用）、挂起等确认的槽的共用判据，以及 CSG 请求超时那一刻的现场判读
//（RkgErCsgAckVerdict：已应答 / 门铃没被取走 / 门铃取走而状态域没变 / 事件位没取走 / 引擎不在）的主机自测。
// 文档：KMD-SCH-SLOT-EVICT、KMD-HWS-SUSP-CTX、KMD-HWS-SUSP-ENG、KMD-HWS-SUB-STAGE、KMD-HWS-SUB-FENCE、KMD-SCH-RING-PUSH、KMD-SCH-PRMT、KMD-RCV-DET、KMD-RCV-PF、KMD-RCV-TDR、KMD-MEM-KBUF、KMD-SCH-RING-JSEQ、KMD-HWS-SUB-KFEN、KMD-HWS-SUB-SYS、KMD-HWS-SUSP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 被测函数与内核共用 driver/resvlink.h、driver/suspack.h、driver/preemptplan.h、driver/pfplan.h、driver/pwrsave.h、
// driver/hwq_calc.c、driver/jobseq.c、driver/engreset_calc.c、driver/pfscene_calc.c、driver/killplan.h 与 driver/jobtimeout.h。
// 开发板实测的输入与设想值的说明按用例写在各份 test/sched/test_*.c 的文件头（原样从本文件挪过去）。
// 文件分工：本文件只有检查骨架（Check、Section 与分节小计）与 main，main 的调用顺序就是输出顺序；各节用例按主题
//   分在 test/sched/ 下 5 份 test_*.c，跨源文件共用的声明在 test/sched/hosttest_sched.h：
//   - test_susp.c：挂起门、系统挂起推迟、环空间与作业起点、抢占应答、页错误上报计划、挂起确认、tiler OOM、
//     挂起请求的推进（SUSP_SIM 模型与 SimInit、SimRequest、SimRound）、64 KiB 环跨进第二页
//   - test_hwqsub.c：硬件队列提交的核对、栅栏、卡住队列、跨组写环次序、栅栏登记、GDI 记录、注入与自复位、系统提交、
//     栅栏内存状态、同步对象槽复用、流地址范围、调度线程停顿
//   - test_jobtimeout.c：作业超时杀组的上报与取消分类、硬件调度下作业超时的改判、杀组上报计划
//   - test_reset.c：引擎复位窗口、复位 DDI 的等待与上限、作废终止的组、受害组与被杀组的栅栏、CSG 请求超时的判读
//   - test_pfs.c：页错误现场（映射变更表、MOVE48、时间戳链、Polygon List、平铺器上下文、状态字解码、扫描与哨兵）
// 新增一节时，在对应的 test_*.c 写入口函数、在 hosttest_sched.h 声明、在 main 里按位置调用。编译与运行见
// test\run-sched.ps1。
#include "sched/hosttest_sched.h"

static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
static char        gSummary[64][96];
static int         gSecCount;

void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (Ok) {
    gSecPass++;
  } else {
    gSecFail++;
    gFail++;
  }
}

void
Section (const char *Name)
{
  if (gSecName != NULL && gSecCount < (int)(sizeof(gSummary) / sizeof(gSummary[0]))) {
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-44s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

int
main (void)
{
  int i;

  TestSubmitCheck();
  TestFenceGpu();
  TestHangPlan();
  TestSuspAckPending();
  TestOomHold();
  TestOomDrop();
  TestOomDropPickSlot();
  TestSuspRounds();
  TestSuspStuckAfterMidResume();
  TestPreemptAnswer();
  TestPageFaultPlan();
  TestSuspendGate();
  TestDeferredSuspend();
  TestRingSpace();
  TestRingSecondPage();
  TestRingJobStart();
  TestRingPushUnchanged();
  TestOrderGate();
  TestFenceRegistry();
  TestGdiSeal();
  TestInjectAndSelfReset();
  TestSysStale();
  TestTdrLog();
  TestFenceState();
  TestJobTimeoutKill();
  TestJobTimeoutHwsProbe();
  TestKillReportPlan();
  TestResetWindow();
  TestResetWindowAbandon();
  TestResetWindowSysGated();
  TestResetSteps();
  TestResetInvalidate();
  TestResetHold();
  TestKillHold();
  TestPfsHistFind();
  TestPfsUnmapFind();
  TestPfsMov48Targets();
  TestPfsChains();
  TestPfsFragDiag();
  TestPfsPlistSnap();
  TestPfsTilerCtx();
  TestPfsPlistScan();
  TestPfsPlistSource();
  TestPfsFaultDecode();
  TestPfsScan();
  TestPfsPoison();
  TestPfsPushTrace();
  TestSyncobjReuse();
  TestStreamRange();
  TestSchedStall();
  TestErCsgAckVerdict();
  TestErCsgDrainPlan();
  TestErCsgUnackedText();
  Section(NULL);
  printf("\n");
  for (i = 0; i < gSecCount; i++) {
    printf("%s\n", gSummary[i]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}
