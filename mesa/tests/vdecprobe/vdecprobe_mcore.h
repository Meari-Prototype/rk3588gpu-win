/*
 * vdecprobe_mcore.h：两核组的纯逻辑与设备部分。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-VDEC
 *
 * 纯逻辑（前缀 Vpm）：先手重复提交的计划、组的前置判定、按次运行的判定与故障隔离的判定。
 * 它们只用整数与共享头 rkgpu_video_state 的字段，不调系统接口、不分配内存、不写日志，
 * 由 vdecprobe_test_probe.c 定义 VDECPROBE_MCORE_PURE 后单独包含（与 vdecprobe_d3d9.h 的
 * VDECPROBE_D3D9_PURE 同一写法）。
 *
 * 设备部分（-mcore 与 -mcorefault 两组的第二台设备、每帧的准备与提交、组入口）在纯函数段之后，
 * 只在 vdecprobe.c 里编入。两核组的判据与每帧的读数见
 * docs/video/testing/vdecprobe/design.md。
 */
#ifndef VDECPROBE_MCORE_H
#define VDECPROBE_MCORE_H

/* ============================================================================================================
 * 纯逻辑
 * ============================================================================================================ */

/* 共享头给出 VIDEO_STATE 的字段名与布局；纯函数按字段名取，不按偏移取。 */
#include <string.h>
#include "../../../driver/rk3588gpu_wddm.h"

/* 一次运行最多记下多少帧的期望引擎。六次运行的段长最大 8 帧；留一倍余量，超过上限的帧数只计
   启动数、不记每帧的引擎（调用方按实际帧数提交，不会用到越界的项）。 */
#define VPM_FRAMES_MAX 16u

/* 计划里这一帧不提交（这一段没有这一帧）。 */
#define VPM_ENGINE_NONE 2u

/* 一次运行的计划。引擎 0 的期望启动数是先手（`Order` 的第一个上下文）的帧数乘遍数，引擎 1 的是
   后手的帧数；先手整段提交 Passes 遍（每遍 Frames 个作业），后手一遍。每个上下文每帧期望进哪个
   引擎：先手的每一帧都进引擎 0，后手的每一帧都进引擎 1；VPM_ENGINE_NONE 表示这一段没有这一帧。 */
typedef struct {
  uint32_t Starts[2];                  /* 期望进引擎 0、引擎 1 的启动数 */
  uint32_t Passes;                     /* 先手整段提交的遍数 */
  uint32_t EngineA[VPM_FRAMES_MAX];    /* 上下文 A 第 n 帧：提交时的引擎，或 VPM_ENGINE_NONE */
  uint32_t EngineB[VPM_FRAMES_MAX];    /* 上下文 B 第 n 帧：提交时的引擎，或 VPM_ENGINE_NONE */
} VPM_PLAN;

/* 先手要提交多少遍：提交数不少于 LeadJobs 的最少遍数，至少一遍；这一段没有帧时为 0。
   作业很短（开发板上一帧约 83～157 µs），一遍的提交数远小于后手第一次提交之前要占住的作业数，
   因此按整段重复提交，每一遍从 IDR 开始、内容相同。 */
static uint32_t
VpmLeadPasses (uint32_t LeadJobs, uint32_t Frames)
{
  uint32_t Passes;

  if (Frames == 0u) {
    return 0u;
  }
  Passes = (LeadJobs + Frames - 1u) / Frames;
  return (Passes == 0u) ? 1u : Passes;
}

/* 按次序把两段排开：先手（Order 的第一个上下文）的帧都进引擎 0，提交 VpmLeadPasses 遍；后手
   的帧都进引擎 1，提交一遍。Order 只接受 "AB" 与 "BA"；其余返回 0 并把计划清空。 */
static int
VpmSchedule (const char *Order, uint32_t FramesA, uint32_t FramesB, uint32_t LeadJobs, VPM_PLAN *Plan)
{
  uint32_t N;

  memset (Plan, 0, sizeof (*Plan));
  for (N = 0u; N < VPM_FRAMES_MAX; N++) {
    Plan->EngineA[N] = VPM_ENGINE_NONE;
    Plan->EngineB[N] = VPM_ENGINE_NONE;
  }
  if ((Order == NULL) || ((Order[0] != 'A') && (Order[0] != 'B')) ||
      ((Order[1] != 'A') && (Order[1] != 'B')) || (Order[0] == Order[1])) {
    return 0;
  }

  Plan->Passes = VpmLeadPasses (LeadJobs, (Order[0] == 'A') ? FramesA : FramesB);
  Plan->Starts[0] = Plan->Passes * ((Order[0] == 'A') ? FramesA : FramesB);
  Plan->Starts[1] = (Order[0] == 'A') ? FramesB : FramesA;
  for (N = 0u; N < VPM_FRAMES_MAX; N++) {
    if (N < FramesA) {
      Plan->EngineA[N] = (Order[0] == 'A') ? 0u : 1u;
    }
    if (N < FramesB) {
      Plan->EngineB[N] = (Order[0] == 'B') ? 0u : 1u;
    }
  }
  return 1;
}

/* 一段的每帧输出面号是否互不相同：有重复时回 0，*Dup 给出第一个重复的帧号（与前面某一帧同号）。
   同一段先手要重复提交多遍、后手一遍，全部提交完才读输出：同一遍里后面的帧写同一块表面时，
   先前的输出已经被改写，CRC 与护栏不能再按帧判。Count 大于 VPM_FRAMES_MAX 时按上限算。
   调用点在主机单测：探针的准备与提交路径按这一条的前提写，只在准备时用单测核过的那几段。 */
static __attribute__((unused)) int
VpmSurfacesUnique (const uint32_t *Index, uint32_t Count, uint32_t *Dup)
{
  uint32_t I;
  uint32_t J;

  if (Dup != NULL) {
    *Dup = 0u;
  }
  for (I = 1u; (I < Count) && (I < VPM_FRAMES_MAX); I++) {
    for (J = 0u; J < I; J++) {
      if (Index[I] == Index[J]) {
        if (Dup != NULL) {
          *Dup = I;
        }
        return 0;
      }
    }
  }
  return 1;
}

/* -mcorelead 的作业数只接受十进制整数 1～512；空串、符号、空白与其他字符都不是有效输入。
   与 -load 的秒数同一写法，上限不同。 */
static int
VpmParseLeadJobs (const char *Text, uint32_t *Jobs)
{
  uint32_t Value = 0u;
  unsigned I;

  if ((Text == NULL) || (Jobs == NULL) || (Text[0] == '\0')) {
    return 0;
  }
  for (I = 0u; Text[I] != '\0'; I++) {
    if ((Text[I] < '0') || (Text[I] > '9')) {
      return 0;
    }
    Value = Value * 10u + (uint32_t)(Text[I] - '0');
    if (Value > 512u) {
      return 0;
    }
  }
  if (Value == 0u) {
    return 0;
  }
  *Jobs = Value;
  return 1;
}

/* 前置判定的三种结论与原因。原因用编号加取值给出：判定为 SKIP 或 FAIL 的组在 TEST 行上写出
   字段名与取值（拒绝要写原因）。 */
enum {
  VPM_PRE_RUN = 0,
  VPM_PRE_SKIP = 1,
  VPM_PRE_FAIL = 2
};

enum {
  VPM_PRE_WHY_NONE = 0,
  VPM_PRE_WHY_VERSION,    /* Arg0 = Version，Arg1 = Size；需要版本 6 与 sizeof(rkgpu_video_state) */
  VPM_PRE_WHY_NO_SECOND,  /* Vd1Node 为 0：第二引擎没有起来 */
  VPM_PRE_WHY_NODE_DIFF   /* Arg0 = Vd1Node，Arg1 = VdecNode：两个引擎不在同一节点 */
};

typedef struct {
  int      Action;        /* VPM_PRE_* */
  int      Why;           /* VPM_PRE_WHY_* */
  uint32_t Arg0;
  uint32_t Arg1;
} VPM_PRECHECK;

/* 组的前置判定：版本不到 6 或出参短于当前结构时整组 SKIP（旧驱动的读数里没有 vdec1 与两核
   调度的字段）；Vd1Node 为 0 时整组 SKIP（VideoDec1 为 0，或 vdec1 没有起来）；两个引擎的
   节点序不同时整组 FAIL（分派规则不成立，见 docs/video/engine/multicore/design.md 的分派
   规则）。 */
static void
VpmPrecheck (const rkgpu_video_state *St, VPM_PRECHECK *Out)
{
  memset (Out, 0, sizeof (*Out));
  Out->Action = VPM_PRE_RUN;
  Out->Why = VPM_PRE_WHY_NONE;
  if ((St->Version < RKGPU_VIDEO_STATE_VERSION) || (St->Size < (uint32_t)sizeof (rkgpu_video_state))) {
    Out->Action = VPM_PRE_SKIP;
    Out->Why = VPM_PRE_WHY_VERSION;
    Out->Arg0 = St->Version;
    Out->Arg1 = St->Size;
    return;
  }
  if (St->Vd1Node == 0u) {
    Out->Action = VPM_PRE_SKIP;
    Out->Why = VPM_PRE_WHY_NO_SECOND;
    return;
  }
  if (St->Vd1Node != St->VdecNode) {
    Out->Action = VPM_PRE_FAIL;
    Out->Why = VPM_PRE_WHY_NODE_DIFF;
    Out->Arg0 = St->Vd1Node;
    Out->Arg1 = St->VdecNode;
    return;
  }
}

/* 按次运行的判定项与次序：errors、dispatch、pair。 */
enum {
  VPM_RUN_ERRORS = 0,
  VPM_RUN_DISPATCH = 1,
  VPM_RUN_PAIR = 2,
  VPM_RUN_ITEM_COUNT = 3
};

/* errors 一项非零的增量字段，顺序与 VPM_RUN.ErrDelta 相同。 */
enum {
  VPM_RUN_ERR_FAIL = 0,
  VPM_RUN_ERR_TIMEOUT = 1,
  VPM_RUN_ERR_VD1FAIL = 2,
  VPM_RUN_ERR_VD1TIMEOUT = 3,
  VPM_RUN_ERR_VD1FAULT = 4,
  VPM_RUN_ERR_VD1RESET = 5,
  VPM_RUN_ERR_COUNT = 6
};

/* 一次运行的判定结果。ErrorsMask 的非零位与 ErrDelta 的下标一一对应，判定项为 FAIL 时调用方
   据此写出字段名与增量。Dispatch 一项的结论在 ItemOk[VPM_RUN_DISPATCH] 与 DispatchWhy 里。
   StartWant 与 Vd1StartWant 是本次运行的期望启动数，只由 dispatch split 的 INFO 行写出；判定按
   VpmDispatchVerdict 的三条，不用这两个数。 */
typedef struct {
  int      ItemOk[VPM_RUN_ITEM_COUNT];
  uint32_t ErrorsMask;
  uint32_t ErrDelta[VPM_RUN_ERR_COUNT];
  uint32_t StartDelta;
  uint32_t Vd1StartDelta;
  uint32_t StartWant;
  uint32_t Vd1StartWant;
  uint32_t PairDelta;
  char     DispatchWhy[192];
} VPM_RUN;

/* dispatch 一项的判定：三条同时成立才通过，次序按下面 VpmDispatchVerdict 的判定次序，第一条
   不成立即停。Why 写不成立的那一条与两个引擎各自的增量，通过时为空串。 */
typedef struct {
  int      Ok;
  char     Why[192];
} VPM_DISPATCH;

/* dispatch 一项改判为三条：两个引擎的启动增量之和等于本次运行提交的作业数；两个引擎的启动
   增量都不小于 1；成对启动增量不小于 1。分派规则（docs/video/engine/multicore/design.md 的
   “提交时选择引擎”）只保证"在途数不为 0 时不换引擎"，两个上下文的作业在系统在途上限 2
   之下哪个核执行哪一个作业不由驱动决定，探针也看不到每帧落在哪个核，因此不判两个引擎各自的
   精确值；这三条是分派规则在两个上下文同时提交时必然成立、又能由 VIDEO_STATE 读出的条件。 */
static void
VpmDispatchVerdict (uint32_t Start0Delta, uint32_t Start1Delta, uint32_t Submitted, uint32_t PairDelta,
                    VPM_DISPATCH *Out)
{
  Out->Ok = 0;
  Out->Why[0] = '\0';
  if ((Start0Delta + Start1Delta) != Submitted) {
    snprintf (Out->Why, sizeof (Out->Why), "the start deltas add up to %u (vdec0 +%u, vdec1 +%u), but this run "
              "submitted %u job(s)", (unsigned)(Start0Delta + Start1Delta), (unsigned)Start0Delta,
              (unsigned)Start1Delta, (unsigned)Submitted);
    return;
  }
  if ((Start0Delta == 0u) || (Start1Delta == 0u)) {
    snprintf (Out->Why, sizeof (Out->Why), "one of the two engines started no job this run (vdec0 +%u, vdec1 +%u)",
              (unsigned)Start0Delta, (unsigned)Start1Delta);
    return;
  }
  if (PairDelta == 0u) {
    snprintf (Out->Why, sizeof (Out->Why), "DecMcPairStart +0; the two engines never ran a job at the same time "
              "(vdec0 +%u, vdec1 +%u)", (unsigned)Start0Delta, (unsigned)Start1Delta);
    return;
  }
  Out->Ok = 1;
}

/* 累计计数从驱动加载起累计，可能回绕：增量按 32 位无符号相减。 */
static uint32_t
VpmDelta (uint32_t After, uint32_t Before)
{
  return After - Before;
}

/* 按次运行的判定：输入本次运行前后两份 VIDEO_STATE 读数、本次运行提交的作业数与计划给出的
   两个引擎期望启动数，依次给出 errors、dispatch、pair 三项。errors 是 0xE08 的失败、超时与
   vdec1 的失败、超时、页错误、复位六项的增量都为 0；dispatch 按 VpmDispatchVerdict 的三条判
   （期望启动数只进 INFO 行）；pair 是 DecMcPairStart（另一引擎正在执行时启动）的增量不小于 1。
   两核组里两个上下文的作业交错，0xE08 的 Last 只有引擎 0 的读数、完成行也只由本进程写，按帧判
   会把另一核的作业算进来，因此这三项改在每次运行前后按增量判。 */
static void
VpmRunVerdict (const rkgpu_video_state *Before, const rkgpu_video_state *After, uint32_t Submitted,
               uint32_t WantStart0, uint32_t WantStart1, VPM_RUN *Out)
{
  const uint32_t BeforeErr[VPM_RUN_ERR_COUNT] = { Before->Fail, Before->Timeout, Before->Vd1Fail,
                                                  Before->Vd1Timeout, Before->Vd1Fault, Before->Vd1Reset };
  const uint32_t AfterErr[VPM_RUN_ERR_COUNT] = { After->Fail, After->Timeout, After->Vd1Fail,
                                                 After->Vd1Timeout, After->Vd1Fault, After->Vd1Reset };
  VPM_DISPATCH Disp;
  uint32_t      I;

  memset (Out, 0, sizeof (*Out));
  for (I = 0u; I < VPM_RUN_ERR_COUNT; I++) {
    Out->ErrDelta[I] = VpmDelta (AfterErr[I], BeforeErr[I]);
    if (Out->ErrDelta[I] != 0u) {
      Out->ErrorsMask |= (1u << I);
    }
  }
  Out->ItemOk[VPM_RUN_ERRORS] = (Out->ErrorsMask == 0u) ? 1 : 0;
  Out->StartDelta = VpmDelta (After->Start, Before->Start);
  Out->Vd1StartDelta = VpmDelta (After->Vd1Start, Before->Vd1Start);
  Out->StartWant = WantStart0;
  Out->Vd1StartWant = WantStart1;
  Out->PairDelta = VpmDelta (After->DecMcPairStart, Before->DecMcPairStart);
  VpmDispatchVerdict (Out->StartDelta, Out->Vd1StartDelta, Submitted, Out->PairDelta, &Disp);
  Out->ItemOk[VPM_RUN_DISPATCH] = Disp.Ok;
  snprintf (Out->DispatchWhy, sizeof (Out->DispatchWhy), "%s", Disp.Why);
  Out->ItemOk[VPM_RUN_PAIR] = (Out->PairDelta >= 1u) ? 1 : 0;
}

/* 故障运行的判定原因，次序与下面 VpmFaultVerdict 的判定次序相同。 */
enum {
  VPM_FAULT_WHY_NONE = 0,
  VPM_FAULT_WHY_NO_FENCE,   /* 坏帧的栅栏没有到点 */
  VPM_FAULT_WHY_NOT_FAULT,  /* 坏帧没有被判成故障 */
  VPM_FAULT_WHY_OTHER_LOST, /* 另一台设备被系统置为出错 */
  VPM_FAULT_WHY_OTHER_FAIL, /* 另一上下文的帧有失败的 */
  VPM_FAULT_WHY_VD1,        /* Vd1Fault、Vd1Reset 的增量与坏帧所在的引擎不符 */
  VPM_FAULT_WHY_RESET,      /* 日志里的复位行落在不该复位的引擎上 */
  VPM_FAULT_WHY_RECOVERY    /* 复位之后的恢复运行没有全部通过 */
};

typedef struct {
  int      Ok;
  int      Why;
  uint32_t Vd1FaultDelta;   /* VPM_FAULT_WHY_VD1 的读数 */
  uint32_t Vd1ResetDelta;
  uint32_t Vd1Want;         /* 坏帧在 vdec1 时 1、在 vdec0 时 0 */
  uint32_t ResetVdec0;      /* VPM_FAULT_WHY_RESET 的读数（1 = 有复位行） */
  uint32_t ResetVdec1;
} VPM_FAULT;

/* 故障运行的四项：坏帧按故障收尾；另一上下文的每帧通过、它的设备没有被置为出错；只有执行
   坏帧的引擎复位（vdec0 段没有 Fault 与 Reset 计数，页错误与复位靠本次运行的日志段判，vdec1
   靠 Vd1Fault、Vd1Reset 的增量判）；复位之后的恢复运行三项都通过。BadEngine 0 = vdec0、
   1 = vdec1。判定次序按四项的依赖排：先证明坏帧按故障收尾，再证明隔离，最后证明两核恢复。
   调用点在主机单测与 -mcorefault 组；只包含 -mcore 设备段的编译单元没有调用点，标注 unused
   以免 -W4 /WX 把 -Wunused-function 当成错误。 */
static __attribute__((unused)) void
VpmFaultVerdict (int BadEngine, int BadFenceOk, int BadIsFault, int OtherAllPass, int OtherDeviceLost,
                 uint32_t Vd1FaultDelta, uint32_t Vd1ResetDelta, int ResetVdec0, int ResetVdec1,
                 int RecoveryPass, VPM_FAULT *Out)
{
  memset (Out, 0, sizeof (*Out));
  Out->Vd1FaultDelta = Vd1FaultDelta;
  Out->Vd1ResetDelta = Vd1ResetDelta;
  Out->Vd1Want = (BadEngine == 1) ? 1u : 0u;
  Out->ResetVdec0 = (ResetVdec0 != 0) ? 1u : 0u;
  Out->ResetVdec1 = (ResetVdec1 != 0) ? 1u : 0u;
  Out->Why = VPM_FAULT_WHY_NONE;
  if (BadFenceOk == 0) {
    Out->Why = VPM_FAULT_WHY_NO_FENCE;
    return;
  }
  if (BadIsFault == 0) {
    Out->Why = VPM_FAULT_WHY_NOT_FAULT;
    return;
  }
  if (OtherDeviceLost != 0) {
    Out->Why = VPM_FAULT_WHY_OTHER_LOST;
    return;
  }
  if (OtherAllPass == 0) {
    Out->Why = VPM_FAULT_WHY_OTHER_FAIL;
    return;
  }
  if ((Vd1FaultDelta != Out->Vd1Want) || (Vd1ResetDelta != Out->Vd1Want)) {
    Out->Why = VPM_FAULT_WHY_VD1;
    return;
  }
  if ((Out->ResetVdec0 != ((BadEngine == 0) ? 1u : 0u)) ||
      (Out->ResetVdec1 != ((BadEngine == 1) ? 1u : 0u))) {
    Out->Why = VPM_FAULT_WHY_RESET;
    return;
  }
  if (RecoveryPass == 0) {
    Out->Why = VPM_FAULT_WHY_RECOVERY;
    return;
  }
  Out->Ok = 1;
}

/* 坏帧落核的判定结果。Known 为 0 时判不了（坏帧没有按故障收尾、读数里没有可判的增量，或运行前的
   读数读不到）。 */
typedef struct {
  int      Known;
  int      Ok;
  int      Actual;      /* 实际落核：0 = vdec0、1 = vdec1 */
} VPM_LANDING;

/* 坏帧实际落在哪个核的判定。VIDEO_STATE 第 6 版里只有 vdec1 一侧有页错误计数（Vd1Fault）；
   vdec0 的页错误在驱动里只计数不导出，因此按 vdec1 的增量推：坏帧的页错误上报行已出现
   （BadIsFault，这一行每次故障都写）时，Vd1Fault 的增量直接给出落错的引擎——增量为 0 落在
   vdec0，增量为 1 落在 vdec1。增量大于 1 时这一次运行不是一次干净的坏帧故障，判不了。 */
static void
VpmLandingVerdict (int WantEngine, int BadIsFault, uint32_t Vd1FaultDelta, VPM_LANDING *Out)
{
  Out->Known = ((BadIsFault != 0) && (Vd1FaultDelta <= 1u)) ? 1 : 0;
  Out->Actual = (Vd1FaultDelta != 0u) ? 1 : 0;
  Out->Ok = ((Out->Known != 0) && (Out->Actual == WantEngine)) ? 1 : 0;
}

/* 坏帧落核的判定，入参是运行前后两份读数里的 Vd1Fault 而不是增量。运行前的读数读不到时
   （HaveBefore 为 0）Before 全是 0，绝对计数会被当成增量：坏帧恰在 vdec1 上、Vd1Fault 恰为 0
   时会被判成 vdec0。这种情况一律判不了（Known 为 0，Actual 也置 0），调用方据此既不写"落错"
   也不重试。读数读到时的判定与 VpmLandingVerdict 逐值相同。 */
static void
VpmLandingFromState (int HaveBefore, int WantEngine, int BadIsFault, uint32_t AfterVd1Fault,
                     uint32_t BeforeVd1Fault, VPM_LANDING *Out)
{
  if (HaveBefore == 0) {
    Out->Known = 0;
    Out->Ok = 0;
    Out->Actual = 0;
    return;
  }
  VpmLandingVerdict (WantEngine, BadIsFault, VpmDelta (AfterVd1Fault, BeforeVd1Fault), Out);
}

/* 坏帧在第二引擎的次序里，等先手的第一帧在主引擎上开始执行的上限（毫秒）。 */
#define VPM_LEAD_START_MS 200u

/* 紧循环的读次数上限：QueryPerformanceFrequency 读数异常（微秒数判不出来）时也退出。 */
#define VPM_LEAD_START_POLLS 200000u

/* 紧循环的一次读之后是否退出：按 QueryPerformanceCounter 算出的经过时间到上限，或读次数到上限。
   频率读不到时 ElapsedUs 恒为 0，此时只有读次数上限能退出。 */
static int
VpmPollExpired (uint64_t ElapsedUs, uint32_t LimitMs, uint32_t Polls)
{
  return ((ElapsedUs >= ((uint64_t)LimitMs * 1000u)) || (Polls >= VPM_LEAD_START_POLLS)) ? 1 : 0;
}

/* 引导帧的尺寸与耗时读数（开发板实测）：H.264 段只有 320×240，解一帧 83～157 µs；引导帧从提交到
   启动计数出现增量的时长 114～122 µs（坏帧在第二引擎的次序里紧循环读到 Start 增量为止）；后手
   第一次提交距先手最后一次提交 11 µs（66 个作业在 1 ms 以内交完，作业之间的间隔不超过这个读数）。
   判"队列仍非空"时取最小的一帧时长与最小的启动时长：得出的可排队作业数偏少，判定偏保守。 */
#define VPM_LEAD_FRAME_US  83u
#define VPM_LEAD_START_US  114u
#define VPM_LEAD_SUBMIT_US 11u

/* 坏帧提交时主引擎的队列是否仍非空（先手还有作业没有完成）。分派规则在上下文在途数为 0 时取队列较浅
   的引擎，深度相等取主引擎；作业完成后才出队，正在执行的作业仍在队首、仍计入队列深度，因此判据是
   "已提交的引导作业里还有没有未完成的"。模型：LeadJobs 个作业按 SubmitUs 的间隔连续提交，第一个在
   StartUs（启动计数出现增量的时刻）交给引擎启动、再用一个 FrameUs 完成，其后每 FrameUs 完成一个并
   紧接着开始下一个；坏帧在最后一个引导作业之后 GapUs 提交。已提交的作业数大于已完成的作业数时
   队列非空，返回 1；返回 0 时坏帧会按"深度相等取主引擎"落回 vdec0。忽略引导作业之间的提交跨度之
   外的其他耗时：调用点的 GapUs 只有一两次提交的量级。 */
static int
VpmLeadQueuesMain (uint32_t LeadJobs, uint32_t StartUs, uint32_t FrameUs, uint32_t SubmitUs, uint32_t GapUs)
{
  uint64_t Elapsed;
  uint64_t Done;

  if ((LeadJobs == 0u) || (FrameUs == 0u)) {
    return 0;
  }
  Elapsed = ((uint64_t)(LeadJobs - 1u) * SubmitUs) + GapUs;
  /* 第一个作业在 StartUs（启动计数出现增量的时刻）交给引擎启动、再用一个 FrameUs 完成，此后每
     FrameUs 完成一个。 */
  Done = (Elapsed < StartUs) ? 0u : ((Elapsed - StartUs) / FrameUs);
  return ((Done < LeadJobs) ? 1 : 0);
}

#ifndef VDECPROBE_MCORE_PURE
/* ============================================================================================================
 * 设备部分：-mcore 组
 *
 * 一次运行有两个上下文，各在一台设备上（A 是主程序已经打开的 APP，B 按 A 的适配器 LUID 另打开一份）。
 * 每次运行先把两个上下文的全部帧准备好（每帧自己的码流块与私有表块、写表建好但不提交），再连续提交
 * 先手的整段（重复到不少于 -mcorelead 个作业）与后手的一遍，最后才等栅栏、逐帧读输出与护栏。先手的
 * 作业排在后手之前，后手第一次提交时引擎 0 还有作业，后手因此进引擎 1。每帧只判提交返回、栅栏、输出
 * 与护栏（帧函数的按帧计数标志为 0）；0xE08 的增量改在每次运行前后两份读数上判。判据的道理见
 * docs/video/testing/vdecprobe/design.md 的"两核组"一节。
 * ============================================================================================================ */

/* 六次运行的次序与段名；帧数是向量头里这一段的帧数，只用于与向量表核对，计划按实际帧数算。 */
#define VPM_RUNS 6u

/* 两个上下文的 H.264 计划放在 g_plans 的这两个空闲槽位。D3D11 与 D3D9 各组用最后一个槽位，但不与
   D3DKMT 各组同时运行（main 的分派在两者之间只走一边），因此这里不冲突。 */
#define VPM_PLAN_SLOT_A 2u
#define VPM_PLAN_SLOT_B 3u

typedef struct {
  const char *Order;      /* "AB" 或 "BA" */
  const char *NameA;
  const char *NameB;
  uint32_t    FramesA;
  uint32_t    FramesB;
  int         Hevc;       /* 1 = 这一组用 HEVC 段，0 = H.264 段 */
} VPM_RUN_DEF;

/* 一个上下文解的那一段：H.264 用 Seg 与 Plan，HEVC 用 VSeg；两个解码缓冲各指进本函数栈上的实体。 */
typedef struct {
  const VDV_SEGMENT  *Seg;
  const VDVH_SEGMENT *VSeg;
  VP_PLAN            *Plan;
  VPD_DEC            *Dec;
  VPDH_DEC           *HDec;
  uint32_t            Frames;
} VPM_STREAM;

/* 一帧的准备结果：自己的码流块与私有表块、解码缓冲的副本（只换这两块）、写表与最近一遍的读数。
   先手重复提交时用同一份写表、码流与私有表；每次提交之前把副本的栅栏值与主缓冲对齐，提交之后
   写回主缓冲，各遍因此各拿一个新值。 */
typedef struct {
  VPD_BLOCK        Stream;      /* 这一帧自己的码流块 */
  VPD_BLOCK        Priv;        /* 这一帧自己的私有表块（建好时整块复制主缓冲的内容） */
  VPD_DEC          Dec;         /* 解码缓冲的副本：表面池、表面表、行缓冲与栅栏仍用主缓冲的 */
  VPDH_DEC         HDec;
  RKG_VID_SUB_PRIV Sp;          /* 准备好的写表；各遍重复提交这一份 */
  VPD_FRAME_RESULT R;           /* H.264 最近一遍的结果 */
  VPDH_RESULT      Res;         /* HEVC 最近一遍的结果 */
  uint32_t         HaveExpCrc;  /* 1 = 这一帧有显示输出，要比 CRC32（HEVC 的隐藏帧为 0） */
  uint32_t         ExpCrc;
  uint32_t         PatternFrame;/* H.264 的源图样帧号，比对失败时按宏块诊断用 */
  int              IsHevc;
  int              Prepared;    /* 1 = 码流、私有表与写表都准备好了 */
  int              Sent;        /* 1 = 提交过至少一遍 */
} VPM_FRAME;

/* 一次运行里的一个上下文：它属于哪台设备、解的那一段、每帧的准备结果与提交的累计读数。 */
typedef struct {
  APP          *App;
  char          Side;          /* 'A' 或 'B'：TEST 名里的上下文标记 */
  VPM_STREAM    Str;
  VPM_FRAME    *Frame;         /* 每帧一份，按段长分配 */
  int           Ready;         /* 1 = 全部帧都准备好了 */
  int           Stopped;       /* 1 = 一次提交被系统置为出错，余下的帧不再提交 */
  uint32_t      Attempted;     /* 已经提交或已经写过 TEST 行的帧数：停止之后从这里报到段末 */
  uint32_t      Sent;          /* 提交成功的次数（先手是同一帧提交多遍的合计） */
  UINT64        MaxFence;      /* 提交过的最大栅栏值：等它等于等这一段已经提交的全部作业 */
} VPM_CTX;

static const VPM_RUN_DEF k_runs[VPM_RUNS] = {
  { "AB", "main",                    "high",                      3u, 3u, 0 },
  { "BA", "main",                    "high",                      3u, 3u, 0 },
  { "AB", "baseline",                "main-b",                    3u, 4u, 0 },
  { "AB", "hevc-main-320x240",       "hevc-main-1280x720",         8u, 8u, 1 },
  { "BA", "hevc-main-320x240",       "hevc-main-1280x720",         8u, 8u, 1 },
  { "AB", "hevc-main10-320x240",     "hevc-main-320x240",          6u, 8u, 1 },
};

/* 一帧的栅栏在坏帧处理之后才到点（故障运行里在坏帧之后提交的另一上下文的帧）：先按帧的上限等一次，没到点再按
   ExtraMs 的上限轮询监视栅栏的 CPU 值。VpdFenceWait 的上限固定为 VPD_FRAME_MS，不能传一个更长的上限；
   轮询用同一份监视栅栏的 CPU 值，到点之后完成一半的那次等待立即返回（栅栏已到，不再等）。返回 1 = 到点；
   Ms 写两次等待的毫秒数之和。 */
static int
VpmFenceWaitLong (APP *A, D3DKMT_HANDLE hFence, volatile UINT64 *FenceCpu, UINT64 Value, DWORD ExtraMs, DWORD *Ms)
{
  DWORD M1 = 0u;
  DWORD T0;

  *Ms = 0u;
  if (VpdFenceWait (A, hFence, Value, &M1) != 0) {
    *Ms = M1;
    return 1;
  }
  if (FenceCpu == NULL) {
    *Ms = M1;
    return 0;
  }
  T0 = GetTickCount ();
  while ((*FenceCpu < Value) && ((GetTickCount () - T0) < ExtraMs)) {
    Sleep (VP_POLL_MS);
  }
  *Ms = M1 + (GetTickCount () - T0);
  return (*FenceCpu >= Value) ? 1 : 0;
}

/* 一次运行的判定结果（调用方要三项的结论时用；-mcore 每次运行自己写三项，恢复运行由调用方写成一行）。 */
typedef struct {
  int Valid;                            /* 1 = 三项都判了（运行前后两份读数都读到） */
  int ItemOk[VPM_RUN_ITEM_COUNT];
} VPM_RUN_OUT;

/* 坏了的一帧：故障运行里 A 的哪一帧用没有映射的输出地址；VPM_BAD_NONE 表示这一次运行没有坏帧。 */
#define VPM_BAD_NONE 0xFFFFFFFFu

/* 一次故障运行的观测结果，按 VpmFaultVerdict 的入参次序填：坏帧栅栏到没到、坏帧判没判故障、另一
   上下文的帧是否全通过、另一台设备是否被置为出错、Vd1Fault 与 Vd1Reset 的增量、两个引擎各有没有
   复位行。SetupOk 为 0 时其余各项没有意义（段、计划、解码缓冲或坏地址没取到）。Landing* 是坏帧
   实际落核的判定（VpmLandingFromState）：落错时这一次运行的判定项都记 SKIP、重做。LeadStartOk 是
   坏帧在第二引擎的次序里先手的第一帧有没有在 200 ms 内开始执行（0 = 超时，只作 INFO 行；落核仍
   按页错误计数判）。 */
typedef struct {
  int      SetupOk;
  int      BadSubmitted;
  NTSTATUS BadSubmitNt;
  int      BadFenceOk;
  int      BadIsFault;
  int      OtherAllPass;
  uint32_t OtherFailed;    /* 另一上下文判失败的帧数 */
  int      OtherDeviceLost;
  uint32_t Vd1FaultDelta;
  uint32_t Vd1ResetDelta;
  int      ResetVdec0;
  int      ResetVdec1;
  int      LandingKnown;
  int      LandingOk;
  int      LandingActual;
  int      LeadStartOk;
} VPM_FAULT_OBS;

/* 一行 SKIP：不计 pass、不计 fail，写明原因。前置判定为 SKIP 时整组只写这一行。 */
static void
VpmSkip (const char *Name, const char *Why)
{
  printf ("TEST %s SKIP%s%s\n", Name, ((Why != NULL) && (Why[0] != '\0')) ? "  " : "",
          ((Why != NULL) && (Why[0] != '\0')) ? Why : "");
}

static const VDV_SEGMENT *
VpmFindH264 (const char *Name)
{
  uint32_t I;

  for (I = 0u; I < VDV_SEGMENT_COUNT; I++) {
    if (strcmp (k_vdv_segments[I].Name, Name) == 0) {
      return &k_vdv_segments[I];
    }
  }
  return NULL;
}

static const VDVH_SEGMENT *
VpmFindHevc (const char *Name)
{
  uint32_t I;

  for (I = 0u; I < VDVH_SEGMENT_COUNT; I++) {
    if (strcmp (k_vdvh_segments[I].Name, Name) == 0) {
      return &k_vdvh_segments[I];
    }
  }
  return NULL;
}

/* H.264 一帧的输入：DXVA 两结构与这一帧的码流取自计划。源图样帧号供比对失败时按宏块诊断。 */
static void
VpmFrameIn (const VPM_CTX *C, uint32_t Frame, VPD_FRAME_IN *In)
{
  memset (In, 0, sizeof (*In));
  In->Pic = &C->Str.Plan->Frame[Frame].Pic;
  In->Qm = &C->Str.Plan->Frame[Frame].Qm;
  In->Slices = C->Str.Plan->Frame[Frame].Slices;
  In->SliceCount = C->Str.Plan->Frame[Frame].SliceCount;
  In->StreamCpu = C->Str.Plan->Frame[Frame].Data;
  In->StreamLength = C->Str.Plan->Frame[Frame].Bytes;
  In->TimeoutThreshold = 0u;
  In->HavePattern = 1;
  In->PatternFrame = C->Frame[Frame].PatternFrame;
}

/* 这一帧的结果按路径取：HEVC 的结果在 VPDH_RESULT 里的 VPD_FRAME_RESULT 部分。 */
static VPD_FRAME_RESULT *
VpmFrameR (VPM_FRAME *Fr)
{
  return (Fr->IsHevc != 0) ? &Fr->Res.R : &Fr->R;
}

/* 这个上下文等的监视栅栏：每帧的副本与主缓冲用同一个栅栏对象。 */
static D3DKMT_HANDLE
VpmCtxFence (const VPM_CTX *C)
{
  return (C->Str.VSeg != NULL) ? C->Str.HDec->hFence : C->Str.Dec->hFence;
}

/* 提交一帧。副本的栅栏值先与主缓冲对齐，提交之后写回主缓冲：主缓冲的 FenceValue 是这一段下一次
   提交要用的下一个值，各遍因此各拿一个新值。返回 1 = 提交成功、栅栏已排入（完成一半接着做）；
   0 = 这一帧没有提交，读数（库的原因、提交返回码）留在这一帧的结果里。 */
static int
VpmFrameSend (VPM_CTX *C, uint32_t Frame)
{
  VPM_FRAME *Fr = &C->Frame[Frame];
  int        Ok;

  if (Fr->Prepared == 0) {
    return 0;
  }
  if (Fr->IsHevc != 0) {
    Fr->HDec.FenceValue = C->Str.HDec->FenceValue;
    Ok = VpdhFrameSend (C->App, &Fr->HDec, &Fr->Sp, &Fr->Res);
    C->Str.HDec->FenceValue = Fr->HDec.FenceValue;
  } else {
    Fr->Dec.FenceValue = C->Str.Dec->FenceValue;
    Ok = VpdDecFrameSend (C->App, &Fr->Dec, &Fr->Sp, &Fr->R);
    C->Str.Dec->FenceValue = Fr->Dec.FenceValue;
  }
  Fr->Sent = 1;
  C->Attempted = Frame + 1u;
  if (Ok == 0) {
    return 0;
  }
  C->Sent++;
  if (VpmFrameR (Fr)->FenceValue > C->MaxFence) {
    C->MaxFence = VpmFrameR (Fr)->FenceValue;
  }
  return 1;
}

/* 为一个上下文的每一帧建自己的码流块与私有表块（大小与标签照主缓冲的那一块），把主缓冲的私有表
   整块复制过去（初始化时写下的表不能丢），再复制解码缓冲、换掉这两块。写表在这里建好、不提交。
   坏帧（BadFrame）的输出地址在准备之前换成一个没有映射的地址，写表因此带着那个地址。
   返回 1 = 全部帧都准备好；0 = 有一帧没有准备好，原因写进 INFO 行，Why 给出一句带到 TEST 行上。 */
static int
VpmCtxPrepare (VPM_CTX *C, uint32_t BadFrame, uint64_t BadAddr, char *Why, size_t Cap)
{
  VPD_DEC  *Main = C->Str.Dec;
  VPDH_DEC *HMain = C->Str.HDec;
  uint32_t  F;

  for (F = 0u; F < C->Str.Frames; F++) {
    VPM_FRAME *Fr = &C->Frame[F];
    const char *Side = (C->Side == 'A') ? "A" : "B";

    Fr->IsHevc = (C->Str.VSeg != NULL) ? 1 : 0;
    if (Fr->IsHevc != 0) {
      Fr->HaveExpCrc = C->Str.VSeg->Frames[F].Display;
      Fr->ExpCrc = C->Str.VSeg->Frames[F].Crc32;
      Fr->PatternFrame = 0u;
    } else if (VpVectorCrc (C->Str.Seg, F, &Fr->ExpCrc, &Fr->PatternFrame) == 0) {
      snprintf (Why, Cap, "%s frame %u: the vector header has no frame with this decode index", Side, (unsigned)F);
      C->Stopped = 1;
      return 0;
    } else {
      Fr->HaveExpCrc = 1u;
    }

    if (Fr->IsHevc != 0) {
      if ((VpdBlockCreate (C->App, HMain->Layout.StreamSize, HMain->MinAddress, VPD_LABEL_STREAM, &Fr->Stream,
                           "stream") == 0) ||
          (VpdBlockCreate (C->App, HMain->Layout.Priv.Size, HMain->MinAddress, VPD_LABEL_PRIV, &Fr->Priv,
                           "private table") == 0)) {
        snprintf (Why, Cap, "%s frame %u: the frame's own stream or private table block could not be created (see the "
                  "INFO lines above)", Side, (unsigned)F);
        C->Stopped = 1;
        return 0;
      }
      if (HMain->Priv.Bytes != 0u) {
        memcpy (Fr->Priv.Cpu, HMain->Priv.Cpu, (size_t)HMain->Priv.Bytes);
      }
      Fr->HDec = *HMain;
      Fr->HDec.Stream = Fr->Stream;
      Fr->HDec.Priv = Fr->Priv;
      if (VpdhFramePrep (C->App, &Fr->HDec, &C->Str.VSeg->Frames[F], &Fr->Res, &Fr->Sp) == 0) {
        snprintf (Why, Cap, "%s frame %u: the frame could not be prepared (see the INFO line above)", Side, (unsigned)F);
        C->Stopped = 1;
        return 0;
      }
    } else {
      VPD_FRAME_IN In;

      if ((VpdBlockCreate (C->App, Main->Layout.StreamSize, Main->MinAddress, VPD_LABEL_STREAM, &Fr->Stream,
                           "stream") == 0) ||
          (VpdBlockCreate (C->App, Main->Layout.Priv.Size, Main->MinAddress, VPD_LABEL_PRIV, &Fr->Priv,
                           "private table") == 0)) {
        snprintf (Why, Cap, "%s frame %u: the frame's own stream or private table block could not be created (see the "
                  "INFO lines above)", Side, (unsigned)F);
        C->Stopped = 1;
        return 0;
      }
      if (Main->Priv.Bytes != 0u) {
        memcpy (Fr->Priv.Cpu, Main->Priv.Cpu, (size_t)Main->Priv.Bytes);
      }
      Fr->Dec = *Main;
      Fr->Dec.Stream = Fr->Stream;
      Fr->Dec.Priv = Fr->Priv;
      VpmFrameIn (C, F, &In);
      if ((F == BadFrame) && (BadAddr != 0u)) {
        uint32_t Idx = (uint32_t)In.Pic->CurrPic.Index7Bits;

        if (Idx < Fr->Dec.SurfaceCount) {
          Fr->Dec.Surfaces[Idx].LumaGpu = (uint32_t)BadAddr;
          Fr->Dec.Surfaces[Idx].ColmvGpu = (uint32_t)BadAddr;
        } else {
          Info ("%s: the bad frame's surface index %u is out of range (only %u surfaces are allocated)", Side,
                (unsigned)Idx, (unsigned)Fr->Dec.SurfaceCount);
        }
      }
      if (VpdDecFramePrep (C->App, &Fr->Dec, &In, &Fr->R, &Fr->Sp) == 0) {
        snprintf (Why, Cap, "%s frame %u: the frame could not be prepared (see the INFO line above)", Side, (unsigned)F);
        C->Stopped = 1;
        return 0;
      }
    }
    Fr->Prepared = 1;
  }
  return 1;
}

/* 拆掉这个上下文的每帧缓冲（码流与私有表两块）；主缓冲由 VpdDecDestroy、VpdhDecDestroy 拆。 */
static void
VpmCtxFramesDown (VPM_CTX *C)
{
  uint32_t F;

  if (C->Frame == NULL) {
    return;
  }
  for (F = 0u; F < C->Str.Frames; F++) {
    VpdBlockDestroy (C->App, &C->Frame[F].Priv);
    VpdBlockDestroy (C->App, &C->Frame[F].Stream);
  }
}

/* 护栏页变了时写第一处不符（块名、序号、字节与读数）。 */
static void
VpmGuardWhy (const VPD_FRAME_RESULT *R, char *Why, size_t Cap)
{
  if (R->GuardBlock == NULL) {
    snprintf (Why, Cap, "a guard page changed, but the failing block was not recorded");
    return;
  }
  if (R->GuardIndex != 0xFFFFFFFFu) {
    snprintf (Why, Cap, "the guard page of %s %u changed at byte %u: read 0x%02X, want 0xA5 (GPU address 0x%llX)",
              R->GuardBlock, R->GuardIndex, R->GuardByte, (unsigned)R->GuardValue, (unsigned long long)R->GuardGpu);
  } else {
    snprintf (Why, Cap, "the guard page of %s changed at byte %u: read 0x%02X, want 0xA5 (GPU address 0x%llX)",
              R->GuardBlock, R->GuardByte, (unsigned)R->GuardValue, (unsigned long long)R->GuardGpu);
  }
}

/* 一帧的完成一半与判定：判提交返回、栅栏、输出与护栏，不判按帧的作业计数（两核组里两个上下文的作业
   交错，计数与完成行不能归到某一帧）。返回 1 = 四条都成立；0 = 至少一条不成立，Why 写第一处不符与读数。
   输出不符时另写诊断行，给了 -save 的目录时把该帧写成文件。判的是这一帧最近一遍的读数。
   FaultWaitMs 非 0 时（故障运行里在坏帧之后提交的另一上下文的帧）：它的结果在坏帧上报之后才发栅栏，
   先在按帧的上限之外再等这一段，到点之后完成一半里的那次等待立即返回；总等待时间写回结果。 */
static int
VpmFrameJudge (VPM_CTX *C, uint32_t Frame, const char *Name, char *Why, size_t Cap, uint32_t FaultWaitMs)
{
  VPM_FRAME        *Fr = &C->Frame[Frame];
  VPD_FRAME_RESULT *R = VpmFrameR (Fr);
  int               IsHevc = Fr->IsHevc;
  int               OutputOk;
  DWORD             PreMs = 0u;
  int               PreOk = 1;

  Why[0] = '\0';
  if ((FaultWaitMs != 0u) && (R->SubmitOk != 0)) {
    PreOk = VpmFenceWaitLong (C->App, (IsHevc != 0) ? Fr->HDec.hFence : Fr->Dec.hFence,
                              (IsHevc != 0) ? Fr->HDec.FenceCpu : Fr->Dec.FenceCpu, R->FenceValue, FaultWaitMs,
                              &PreMs);
    Info ("%s: the result is held until the fault of the other context is reported: the fence was waited %lu ms "
          "(at most %u + %u ms); %s", Name, (unsigned long)PreMs, VPD_FRAME_MS, FaultWaitMs,
          (PreOk != 0) ? "reached" : "not reached");
  }
  if (IsHevc != 0) {
    const VDVH_FRAME *F = &C->Str.VSeg->Frames[Frame];

    (void)VpdhFrameComplete (C->App, &Fr->HDec, F, &Fr->Res, 0);
    if ((FaultWaitMs != 0u) && (PreOk != 0)) {
      R->FenceOk = 1;
      R->FenceMs = PreMs;
    }
    R = &Fr->Res.R;
    OutputOk = ((Fr->HaveExpCrc != 0) ? (((R->SurfaceIndexOk != 0) && (R->Crc32 == Fr->ExpCrc)) ? 1 : 0) : 1);
    R->HaveExpectedCrc = Fr->HaveExpCrc;
    R->ExpectedCrc = Fr->ExpCrc;
    R->HaveCrcCheck = Fr->HaveExpCrc;
    R->OutputOk = OutputOk;
    if (Fr->Res.EarlyWhy != NULL) {
      snprintf (Why, Cap, "%s", Fr->Res.EarlyWhy);
      return 0;
    }
  } else {
    VPD_FRAME_IN In;

    VpmFrameIn (C, Frame, &In);
    (void)VpdDecFrameComplete (C->App, &Fr->Dec, &In, &Fr->R, 0);
    if ((FaultWaitMs != 0u) && (PreOk != 0)) {
      R->FenceOk = 1;
      R->FenceMs = PreMs;
    }
    R = &Fr->R;
    OutputOk = ((R->SurfaceIndexOk != 0) && (R->Crc32 == Fr->ExpCrc)) ? 1 : 0;
    R->HaveExpectedCrc = 1;
    R->ExpectedCrc = Fr->ExpCrc;
    R->HaveCrcCheck = 1;
    R->OutputOk = OutputOk;
  }

  if (R->BuildCode != 0u) {
    if (IsHevc != 0) {
      snprintf (Why, Cap, "library refused %s = %u (%s)", (R->Field != NULL) ? R->Field : "?", R->FieldValue,
                vcodec_hevc_reason_name (R->BuildCode));
    } else {
      snprintf (Why, Cap, "library refused %s = %u (%s)", (R->Field != NULL) ? R->Field : "?", R->FieldValue,
                vcodec_h264_reason_name (R->BuildCode));
    }
    return 0;
  }
  if (R->SubmitOk == 0) {
    snprintf (Why, Cap, "submit returned %s (entries %u, addresses %u)%s", NtStr (R->SubmitNt), (unsigned)R->Entries,
              (unsigned)R->AddrEntries, VpdNtMeaning (R->SubmitNt));
    return 0;
  }
  if (R->FenceOk == 0) {
    snprintf (Why, Cap, "fence %llu not reached within %u ms (signal nt=%s, wait after %lu ms)",
              (unsigned long long)R->FenceValue, VPD_FRAME_MS, NtStr (R->SignalNt), (unsigned long)R->FenceMs);
    return 0;
  }
  if (OutputOk == 0) {
    if (R->SurfaceIndexOk == 0) {
      snprintf (Why, Cap, "surface index %u out of range", (unsigned)R->SurfaceIndex);
    } else {
      snprintf (Why, Cap, "output crc 0x%08X differs from the expected 0x%08X", R->Crc32, Fr->ExpCrc);
    }
    if ((R->SurfaceIndexOk != 0) && (C->App->SaveDir[0] != '\0')) {
      if (IsHevc != 0) {
        (void)VpdhSaveSurface (C->App, &Fr->HDec, R->SurfaceIndex, Name);
      } else {
        (void)VpdSaveSurface (&Fr->Dec, R->SurfaceIndex, Fr->Dec.Width, Fr->Dec.Height, C->App->SaveDir, Name);
      }
    }
  } else if (R->GuardOk == 0) {
    VpmGuardWhy (R, Why, Cap);
    return 0;
  } else {
    return 1;
  }

  /* 输出不符：写诊断行（只作判读，不参与判据）。 */
  if (IsHevc != 0) {
    const VDVH_FRAME *F = &C->Str.VSeg->Frames[Frame];
    DXVA_PicParams_HEVC Pic;

    memcpy (&Pic, F->PicParams, sizeof (Pic));
    VpdhOutputDiag (&Fr->HDec, &Pic, R->SurfaceIndex, (uint32_t)F->Bytes, F->Slices, F->SliceCount, Name);
  } else {
    VPD_FRAME_IN In;

    VpmFrameIn (C, Frame, &In);
    VpdOutputDiag (&Fr->Dec, &In, Name, R->SurfaceIndex, NULL, 0u);
  }
  return 0;
}

/* 一帧的 TEST 名之后的一行 INFO：提交返回码、栅栏与 CRC32（HEVC 的隐藏帧不比输出）。 */
static void
VpmFrameInfo (const VPM_CTX *C, uint32_t Frame, const char *Name)
{
  const VPM_FRAME        *Fr = &C->Frame[Frame];
  const VPD_FRAME_RESULT *R = (Fr->IsHevc != 0) ? &Fr->Res.R : &Fr->R;

  if (Fr->IsHevc != 0) {
    Info ("%s: submit nt=%s; fence %llu in %lu ms; crc 0x%08X%s%s", Name, NtStr (R->SubmitNt),
          (unsigned long long)R->FenceValue, (unsigned long)R->FenceMs, R->Crc32,
          (Fr->HaveExpCrc != 0) ? "" : " (hidden frame, the output is not compared)",
          (R->SubmitOk != 0) ? "" : " (not submitted)");
  } else {
    Info ("%s: submit nt=%s; entries=%u (%u address(es)); fence %llu in %lu ms; crc 0x%08X, expected 0x%08X",
          Name, NtStr (R->SubmitNt), (unsigned)R->Entries, (unsigned)R->AddrEntries, (unsigned long long)R->FenceValue,
          (unsigned long)R->FenceMs, R->Crc32, Fr->ExpCrc);
  }
}

/* errors 一项失败时写非零的增量：字段名与增量。 */
static void
VpmErrorsWhy (const VPM_RUN *V, char *Why, size_t Cap)
{
  static const char *k_fields[VPM_RUN_ERR_COUNT] = { "Fail", "Timeout", "Vd1Fail", "Vd1Timeout", "Vd1Fault",
                                                     "Vd1Reset" };
  size_t   Len = 0u;
  uint32_t I;

  Why[0] = '\0';
  for (I = 0u; I < VPM_RUN_ERR_COUNT; I++) {
    int N;

    if ((V->ErrorsMask & (1u << I)) == 0u) {
      continue;
    }
    N = snprintf (Why + Len, Cap - Len, "%s%s +%u", (Len != 0u) ? ", " : "", k_fields[I], (unsigned)V->ErrDelta[I]);
    if (N > 0) {
      size_t Add = (size_t)N;

      Len += (Add < (Cap - Len)) ? Add : (Cap - Len);
    }
  }
}

/* 本次运行的三项都判失败，写同一条原因（段取不到、计划准备不了、解码缓冲建不起来时用）。WriteItems 为 0
   时（恢复运行）三项由调用方写成一行，这里不写 TEST 行。 */
static void
VpmRunItemsFail (const char *Tag, int WriteItems, const char *Why)
{
  char Name[96];

  if (WriteItems == 0) {
    return;
  }
  snprintf (Name, sizeof (Name), "%s-errors", Tag);
  Test (Name, 0, Why);
  snprintf (Name, sizeof (Name), "%s-dispatch", Tag);
  Test (Name, 0, Why);
  snprintf (Name, sizeof (Name), "%s-pair", Tag);
  Test (Name, 0, Why);
}

/* 这一段的全部帧写 FAIL：运行在提交之前放弃（段取不到、计划或解码缓冲建不起来）。 */
static void
VpmSideFramesFail (const VPM_CTX *C, const char *Tag, const char *Why)
{
  uint32_t F;
  char     Name[96];

  for (F = 0u; F < C->Str.Frames; F++) {
    snprintf (Name, sizeof (Name), "%s-%c%u", Tag, C->Side, F);
    Test (Name, 0, Why);
  }
}

/* 这一次运行：建两个上下文的解码缓冲，准备两个上下文的全部帧，先手整段提交 Plan.Passes 遍、
   后手一遍，等栅栏之后逐帧判，判三项，拆缓冲；设备被系统置为出错时在之后重建它。SumStarts、
   SumPairs 累计本次运行观察到的启动增量。Tag 是 TEST 名与 INFO 行的前缀，每帧的名字是
   "<Tag>-<A|B><帧号>"，三项是 "<Tag>-errors"、"-dispatch"、"-pair"。WriteItems 为 0 时三项不写
   TEST 行（恢复运行由调用方写成一行），结论放进 Out（Out 为 NULL 时不填）。LeadJobs 是先手要
   提交到的最少作业数（-mcorelead）。 */
static void
VpmRunOne (APP *A, APP *B, const VPM_RUN_DEF *Run, const char *Tag, int WriteItems, VPM_RUN_OUT *Out,
           uint32_t SumStarts[2], uint32_t *SumPairs, uint32_t LeadJobs)
{
  VPM_PLAN  Plan;
  VPM_CTX   Ca;
  VPM_CTX   Cb;
  VPM_CTX  *First;
  VPM_CTX  *Second;
  VPD_DEC   DecA;
  VPD_DEC   DecB;
  VPDH_DEC  HDecA;
  VPDH_DEC  HDecB;
  VP_PLAN  *PlanA = &g_plans[VPM_PLAN_SLOT_A];
  VP_PLAN  *PlanB = &g_plans[VPM_PLAN_SLOT_B];
  rkgpu_video_state Before;
  rkgpu_video_state After;
  VPM_RUN   V;
  LARGE_INTEGER Qpc0;
  LARGE_INTEGER Qpc1;
  LARGE_INTEGER Qpc2;
  LARGE_INTEGER QpcFreq;
  NTSTATUS  E08Nt = 0;
  int32_t   E08Status = 0;
  int       HaveBefore;
  int       HaveAfter;
  int       PrepOk = 1;
  int       InitOk = 1;
  int       SecondFirst = 0;
  const char *LogHit = NULL;
  char      Name[96];
  char      RbTag[96];
  char      Why[640];
  uint64_t  FirstUs = 0u;
  uint64_t  SecondUs = 0u;
  uint32_t  Pass;
  uint32_t  F;
  uint32_t  N;
  DWORD     WaitMs = 0u;

  memset (&Ca, 0, sizeof (Ca));
  memset (&Cb, 0, sizeof (Cb));
  memset (&DecA, 0, sizeof (DecA));
  memset (&DecB, 0, sizeof (DecB));
  memset (&HDecA, 0, sizeof (HDecA));
  memset (&HDecB, 0, sizeof (HDecB));
  memset (&Before, 0, sizeof (Before));
  memset (&After, 0, sizeof (After));
  memset (&Qpc0, 0, sizeof (Qpc0));
  memset (&Qpc1, 0, sizeof (Qpc1));
  memset (&Qpc2, 0, sizeof (Qpc2));
  QpcFreq.QuadPart = 1;
  (void)QueryPerformanceFrequency (&QpcFreq);
  if (QpcFreq.QuadPart <= 0) {
    QpcFreq.QuadPart = 1;
  }
  if (Out != NULL) {
    memset (Out, 0, sizeof (*Out));
  }
  Ca.App = A;
  Ca.Side = 'A';
  Cb.App = B;
  Cb.Side = 'B';
  Ca.Str.Plan = PlanA;
  Cb.Str.Plan = PlanB;
  Ca.Str.Dec = &DecA;
  Cb.Str.Dec = &DecB;
  Ca.Str.HDec = &HDecA;
  Cb.Str.HDec = &HDecB;

  if (Run->Hevc != 0) {
    Ca.Str.VSeg = VpmFindHevc (Run->NameA);
    Cb.Str.VSeg = VpmFindHevc (Run->NameB);
  } else {
    Ca.Str.Seg = VpmFindH264 (Run->NameA);
    Cb.Str.Seg = VpmFindH264 (Run->NameB);
  }
  if (((Ca.Str.Seg == NULL) && (Ca.Str.VSeg == NULL)) || ((Cb.Str.Seg == NULL) && (Cb.Str.VSeg == NULL))) {
    snprintf (Why, sizeof (Why), "the run table names \"%s\" and \"%s\"; one of them is not in the vector table",
              Run->NameA, Run->NameB);
    Info ("%s: %s", Tag, Why);
    VpmRunItemsFail (Tag, WriteItems, Why);
    return;
  }
  Ca.Str.Frames = (Run->Hevc != 0) ? Ca.Str.VSeg->FrameCount : Ca.Str.Seg->FrameCount;
  Cb.Str.Frames = (Run->Hevc != 0) ? Cb.Str.VSeg->FrameCount : Cb.Str.Seg->FrameCount;
  if ((Ca.Str.Frames != Run->FramesA) || (Cb.Str.Frames != Run->FramesB)) {
    Info ("%s: the vector table has %u and %u frame(s); the run table says %u and %u", Tag,
          (unsigned)Ca.Str.Frames, (unsigned)Cb.Str.Frames, (unsigned)Run->FramesA, (unsigned)Run->FramesB);
  }
  if (VpmSchedule (Run->Order, Ca.Str.Frames, Cb.Str.Frames, LeadJobs, &Plan) == 0) {
    snprintf (Why, sizeof (Why), "the order \"%s\" was refused by VpmSchedule", Run->Order);
    Info ("%s: %s", Tag, Why);
    VpmRunItemsFail (Tag, WriteItems, Why);
    return;
  }
  Info ("%s: order %s; A %s %u frame(s), B %s %u frame(s); expected starts vdec0 %u, vdec1 %u; first context %c "
        "submitted %u pass(es)", Tag, Run->Order, Run->NameA, (unsigned)Ca.Str.Frames, Run->NameB,
        (unsigned)Cb.Str.Frames, (unsigned)Plan.Starts[0], (unsigned)Plan.Starts[1], Run->Order[0],
        (unsigned)Plan.Passes);

  /* H.264 的两段先解成计划：DXVA 与每帧码流从这里取。HEVC 直接从向量取。 */
  if (Run->Hevc == 0) {
    if (VpVectorPrepare (PlanA, Ca.Str.Seg) == 0) {
      PrepOk = 0;
      Info ("%s: the H.264 plan of \"%s\" could not be prepared: %s", Tag, Run->NameA, g_why);
    }
    if (VpVectorPrepare (PlanB, Cb.Str.Seg) == 0) {
      PrepOk = 0;
      Info ("%s: the H.264 plan of \"%s\" could not be prepared: %s", Tag, Run->NameB, g_why);
    }
  }
  if (PrepOk == 0) {
    VpmSideFramesFail (&Ca, Tag, "the H.264 plan could not be prepared (see the INFO lines above)");
    VpmSideFramesFail (&Cb, Tag, "the H.264 plan could not be prepared (see the INFO lines above)");
    VpmRunItemsFail (Tag, WriteItems, "the H.264 plans could not be prepared (see the INFO lines above)");
    VpPlanReset (PlanA);
    VpPlanReset (PlanB);
    return;
  }

  /* 两台设备各建一份这一段自己的解码缓冲。 */
  if (Run->Hevc != 0) {
    InitOk = VpdhDecInit (A, &HDecA, Ca.Str.VSeg);
    if (InitOk != 0) {
      InitOk = VpdhDecInit (B, &HDecB, Cb.Str.VSeg);
    }
  } else {
    InitOk = VpdDecInit (A, &DecA, Ca.Str.Seg->Width, Ca.Str.Seg->Height, 1u, 8u, 1u,
                         (uint32_t)Ca.Str.Seg->Bytes, Ca.Str.Frames);
    if (InitOk != 0) {
      InitOk = VpdDecInit (B, &DecB, Cb.Str.Seg->Width, Cb.Str.Seg->Height, 1u, 8u, 1u,
                           (uint32_t)Cb.Str.Seg->Bytes, Cb.Str.Frames);
    }
  }
  if (InitOk == 0) {
    Info ("%s: the decode buffers could not be created on both devices", Tag);
    VpmSideFramesFail (&Ca, Tag, "the decode buffers could not be created (see the INFO lines above)");
    VpmSideFramesFail (&Cb, Tag, "the decode buffers could not be created (see the INFO lines above)");
    VpmRunItemsFail (Tag, WriteItems, "the decode buffers could not be created (see the INFO lines above)");
    goto Done;
  }

  /* 每帧一份准备结果：自己的码流块与私有表块、解码缓冲的副本。 */
  Ca.Frame = (VPM_FRAME *)calloc (Ca.Str.Frames, sizeof (VPM_FRAME));
  Cb.Frame = (VPM_FRAME *)calloc (Cb.Str.Frames, sizeof (VPM_FRAME));
  if ((Ca.Frame == NULL) || (Cb.Frame == NULL)) {
    snprintf (Why, sizeof (Why), "calloc(%u and %u frame(s) of %u bytes) failed for the per-frame stream and private "
              "table blocks", (unsigned)Ca.Str.Frames, (unsigned)Cb.Str.Frames, (unsigned)sizeof (VPM_FRAME));
    Info ("%s: %s", Tag, Why);
    VpmSideFramesFail (&Ca, Tag, Why);
    VpmSideFramesFail (&Cb, Tag, Why);
    VpmRunItemsFail (Tag, WriteItems, Why);
    goto Done;
  }

  /* 准备两个上下文的全部帧：每帧建自己的码流与私有表、复制主缓冲、建写表，先不提交。 */
  Ca.Ready = VpmCtxPrepare (&Ca, VPM_BAD_NONE, 0u, Why, sizeof (Why));
  if (Ca.Ready == 0) {
    Info ("%s: %s", Tag, Why);
  }
  Cb.Ready = VpmCtxPrepare (&Cb, VPM_BAD_NONE, 0u, Why, sizeof (Why));
  if (Cb.Ready == 0) {
    Info ("%s: %s", Tag, Why);
  }

  /* 本次运行只看自己的日志段：先读掉建缓冲与重建写下的行，再清零汇总，运行结束时读到的就是这一次运行的段。 */
  (void)StepRead (A);
  A->RunLen = 0u;
  A->Run[0] = '\0';
  HaveBefore = VideoState (A, &Before, &E08Nt, &E08Status);
  if (HaveBefore == 0) {
    Info ("%s: VIDEO_STATE before the run is not readable: nt=%s status=0x%08lX; the three items cannot be "
          "judged", Tag, NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
  }

  First = (Run->Order[0] == 'A') ? &Ca : &Cb;
  Second = (Run->Order[0] == 'A') ? &Cb : &Ca;

  /* 先手：整段按 0、1、…、最后一帧的次序提交 Plan.Passes 遍。每一遍从 IDR 开始、内容相同，用同一份
     准备好的写表、码流与私有表，只判最后一遍。 */
  QueryPerformanceCounter (&Qpc0);
  if (First->Ready != 0) {
    for (Pass = 0u; (Pass < Plan.Passes) && (First->Stopped == 0); Pass++) {
      for (F = 0u; F < First->Str.Frames; F++) {
        if (VpmFrameSend (First, F) == 0) {
          First->Stopped = 1;
          break;
        }
      }
    }
  }
  QueryPerformanceCounter (&Qpc1);

  /* 后手：整段一遍。记下它第一次提交返回的时刻，供下面的 INFO 行给出先手占住引擎 0 的余量。 */
  if (Second->Ready != 0) {
    for (F = 0u; (F < Second->Str.Frames) && (Second->Stopped == 0); F++) {
      if (VpmFrameSend (Second, F) == 0) {
        Second->Stopped = 1;
        break;
      }
      if ((F == 0u) && (SecondFirst == 0)) {
        QueryPerformanceCounter (&Qpc2);
        SecondFirst = 1;
      }
    }
  }
  if (SecondFirst == 0) {
    QueryPerformanceCounter (&Qpc2);
  }
  FirstUs = (uint64_t)(Qpc1.QuadPart - Qpc0.QuadPart) * 1000000u / (uint64_t)QpcFreq.QuadPart;
  SecondUs = (uint64_t)(Qpc2.QuadPart - Qpc1.QuadPart) * 1000000u / (uint64_t)QpcFreq.QuadPart;

  /* 等后手最后一帧的栅栏、先手最后一遍最后一帧的栅栏。两个上下文各用自己设备的监视栅栏。 */
  if ((Second->Ready != 0) && (Second->MaxFence != 0u)) {
    (void)VpdFenceWait (Second->App, VpmCtxFence (Second), Second->MaxFence, &WaitMs);
  }
  if ((First->Ready != 0) && (First->MaxFence != 0u)) {
    WaitMs = 0u;
    (void)VpdFenceWait (First->App, VpmCtxFence (First), First->MaxFence, &WaitMs);
  }

  /* 逐帧判：先手只判最后一遍（每帧的读数是它最后一遍写下的），后手判它的一遍。 */
  for (N = 0u; N < 2u; N++) {
    VPM_CTX *C = (N == 0u) ? First : Second;

    for (F = 0u; F < C->Str.Frames; F++) {
      VPM_FRAME *Fr = &C->Frame[F];
      int        Ok;

      snprintf (Name, sizeof (Name), "%s-%c%u", Tag, C->Side, F);
      if (Fr->Prepared == 0) {
        Test (Name, 0, "this frame was not submitted: the frames of this context could not be prepared (see the "
              "INFO lines above)");
        continue;
      }
      if (Fr->Sent == 0) {
        Test (Name, 0, "this frame was not submitted: an earlier frame on this device failed (see the TEST and "
              "INFO lines above)");
        continue;
      }
      Ok = VpmFrameJudge (C, F, Name, Why, sizeof (Why), 0u);
      Test (Name, Ok, Why);
      VpmFrameInfo (C, F, Name);
    }
  }

  (void)StepRead (A);
  LogHit = LineFind (A, A->Run, "vdec: ", " timed out", 1);
  if (LogHit == NULL) {
    LogHit = LineFind (A, A->Run, "vdec: ", "page fault", 1);
  }
  if (LogHit == NULL) {
    LogHit = LineFind (A, A->Run, "vdec: engine reset (", "", 0);
  }
  HaveAfter = VideoState (A, &After, &E08Nt, &E08Status);
  if (HaveAfter == 0) {
    Info ("%s: VIDEO_STATE after the run is not readable: nt=%s status=0x%08lX; the three items cannot be "
          "judged", Tag, NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
  }

  if ((HaveBefore == 0) || (HaveAfter == 0)) {
    snprintf (Why, sizeof (Why), "the VIDEO_STATE readings around the run are not readable (nt=%s status=0x%08lX); "
              "the three items cannot be judged", NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
    VpmRunItemsFail (Tag, WriteItems, Why);
  } else {
    const uint32_t Submitted = First->Sent + Second->Sent;

    VpmRunVerdict (&Before, &After, Submitted, Plan.Starts[0], Plan.Starts[1], &V);
    SumStarts[0] += V.StartDelta;
    SumStarts[1] += V.Vd1StartDelta;
    *SumPairs += V.PairDelta;
    Info ("%s: dispatch split vdec0 +%u vdec1 +%u (the per-engine split is decided at run time; before the change "
          "the expected split was +%u +%u)", Tag, (unsigned)V.StartDelta, (unsigned)V.Vd1StartDelta,
          (unsigned)V.StartWant, (unsigned)V.Vd1StartWant);

    Why[0] = '\0';
    if (LogHit != NULL) {
      snprintf (Why, sizeof (Why), "log: %s", OneLine (LogHit));
      V.ItemOk[VPM_RUN_ERRORS] = 0;
    } else if (V.ItemOk[VPM_RUN_ERRORS] == 0) {
      VpmErrorsWhy (&V, Why, sizeof (Why));
    }
    if (WriteItems != 0) {
      snprintf (Name, sizeof (Name), "%s-errors", Tag);
      Test (Name, V.ItemOk[VPM_RUN_ERRORS], Why);
    }

    if (V.ItemOk[VPM_RUN_DISPATCH] != 0) {
      Why[0] = '\0';
    } else {
      snprintf (Why, sizeof (Why), "%s", V.DispatchWhy);
    }
    if (WriteItems != 0) {
      snprintf (Name, sizeof (Name), "%s-dispatch", Tag);
      Test (Name, V.ItemOk[VPM_RUN_DISPATCH], Why);
    }

    if (V.ItemOk[VPM_RUN_PAIR] != 0) {
      Why[0] = '\0';
    } else {
      snprintf (Why, sizeof (Why), "DecMcPairStart +%u; the two engines never ran a job at the same time",
                (unsigned)V.PairDelta);
    }
    if (WriteItems != 0) {
      snprintf (Name, sizeof (Name), "%s-pair", Tag);
      Test (Name, V.ItemOk[VPM_RUN_PAIR], Why);
    }
    if (Out != NULL) {
      Out->Valid = 1;
      for (N = 0u; N < VPM_RUN_ITEM_COUNT; N++) {
        Out->ItemOk[N] = V.ItemOk[N];
      }
    }
  }

  if (SecondFirst != 0) {
    Info ("%s: the first context submitted %u job(s) in %llu ms; the second context's first submission came %llu us "
          "after the first context's last; DecMcNodeInflightMax %u", Tag, (unsigned)First->Sent,
          (unsigned long long)(FirstUs / 1000u), (unsigned long long)SecondUs,
          (unsigned)((HaveAfter != 0) ? After.DecMcNodeInflightMax : 0u));
  } else {
    Info ("%s: the first context submitted %u job(s) in %llu ms; the second context submitted no job (see the TEST "
          "lines above); DecMcNodeInflightMax %u", Tag, (unsigned)First->Sent,
          (unsigned long long)(FirstUs / 1000u), (unsigned)((HaveAfter != 0) ? After.DecMcNodeInflightMax : 0u));
  }
  Info ("%s: start %u->%u, vd1_start %u->%u, dec_mc_pair_start %u->%u; dec_mc_node_inflight_max %u, "
        "dec_mc_order_held %u (max %u); the last three are for reading only", Tag, Before.Start, After.Start,
        Before.Vd1Start, After.Vd1Start, Before.DecMcPairStart, After.DecMcPairStart, After.DecMcNodeInflightMax,
        After.DecMcOrderHeld, After.DecMcOrderHeldMax);

Done:
  VpmCtxFramesDown (&Ca);
  VpmCtxFramesDown (&Cb);
  free (Ca.Frame);
  free (Cb.Frame);
  Ca.Frame = NULL;
  Cb.Frame = NULL;
  if (Run->Hevc != 0) {
    VpdhDecDestroy (A, &HDecA);
    VpdhDecDestroy (B, &HDecB);
  } else {
    VpdDecDestroy (A, &DecA);
    VpdDecDestroy (B, &DecB);
    VpPlanReset (PlanA);
    VpPlanReset (PlanB);
  }
  if (A->DeviceLost != 0) {
    snprintf (RbTag, sizeof (RbTag), "%s-A", Tag);
    if (VpDeviceRebuild (A, RbTag) == 0) {
      Info ("%s: the device of A is still in error after the rebuild; the next run reports it on every synthetic "
            "item", RbTag);
    }
  }
  if (B->DeviceLost != 0) {
    snprintf (RbTag, sizeof (RbTag), "%s-B", Tag);
    if (VpDeviceRebuild (B, RbTag) == 0) {
      Info ("%s: the device of B is still in error after the rebuild; the next run reports it on every synthetic "
            "item", RbTag);
    }
  }
}

/* 按 A 的适配器 LUID 再打开一份：适配器、设备、节点 1 的视频上下文与命令缓冲。只经 A 读日志，
   B 的日志位置与进程片段不用。返回 1 = 成功；失败时把原因写进 Why。Tag 是打开成功那行 INFO 的前缀。 */
static int
VpmSecondOpen (APP *A, APP *B, const char *Tag, char *Why, size_t Cap)
{
  D3DKMT_CREATEDEVICE Cd;
  NTSTATUS             Nt;

  memset (B, 0, sizeof (*B));
  B->TimeoutMs = A->TimeoutMs;
  snprintf (B->SaveDir, sizeof (B->SaveDir), "%s", A->SaveDir);
  if (OpenAdapter (B, LuidStr (A->Luid)) == 0) {
    snprintf (Why, Cap, "the second adapter could not be opened by luid %s (see the INFO lines above)",
              LuidStr (A->Luid));
    return 0;
  }
  memset (&Cd, 0, sizeof (Cd));
  Cd.hAdapter = B->hAdapter;
  Nt = D3DKMTCreateDevice (&Cd);
  if ((Nt != 0) || (Cd.hDevice == 0)) {
    snprintf (Why, Cap, "D3DKMTCreateDevice on the second adapter returned %s", NtStr (Nt));
    return 0;
  }
  B->hDevice = Cd.hDevice;
  Nt = CreateVideoContext (B);
  if ((Nt != 0) || (B->hContext == 0)) {
    snprintf (Why, Cap, "D3DKMTCreateContextVirtual on node 1 of the second device returned %s", NtStr (Nt));
    return 0;
  }
  if (CmdSetup (B) == 0) {
    snprintf (Why, Cap, "the command buffer of the second device could not be created, mapped or locked (see the "
              "INFO lines above)");
    return 0;
  }
  Info ("%s: the second device is open: luid=%s hAdapter=0x%X hDevice=0x%X hContext=0x%X; the log and the "
        "VIDEO_STATE readings are read through A only", Tag, LuidStr (B->Luid), (unsigned)B->hAdapter,
        (unsigned)B->hDevice, (unsigned)B->hContext);
  return 1;
}

/* 拆掉 B：命令缓冲、视频上下文、设备、适配器，次序与 main 的收尾相同。 */
static void
VpmSecondClose (APP *B)
{
  D3DKMT_DESTROYCONTEXT Dc;
  D3DKMT_DESTROYDEVICE  Dd;
  D3DKMT_CLOSEADAPTER    Ca;

  CmdTeardown (B);
  memset (&Dc, 0, sizeof (Dc));
  if (B->hContext != 0) {
    Dc.hContext = B->hContext;
    (void)D3DKMTDestroyContext (&Dc);
    B->hContext = 0;
  }
  memset (&Dd, 0, sizeof (Dd));
  if (B->hDevice != 0) {
    Dd.hDevice = B->hDevice;
    (void)D3DKMTDestroyDevice (&Dd);
    B->hDevice = 0;
  }
  memset (&Ca, 0, sizeof (Ca));
  if (B->hAdapter != 0) {
    Ca.hAdapter = B->hAdapter;
    (void)D3DKMTCloseAdapter (&Ca);
    B->hAdapter = 0;
  }
}

/* ============================================================================================================
 * 设备部分：-mcorefault 组
 *
 * 两次故障运行都用 A = main、B = high（各 3 帧），A 的第 1 帧（第二帧）的输出地址换成一段没有映射的地址
 * （照 -fault 组的 VpFindUnmapped 与 VpBadAddrFrame）：次序 AB 时这一帧在引擎 0（vdec0）上执行，次序 BA 时
 * 在引擎 1（vdec1）上执行。坏帧之后 A 不再提交，B 的余下帧仍然提交；坏帧之后提交的另一上下文的帧，结果在
 * 坏帧上报之后才发栅栏，等它的上限加上 VPD_RESET_WAIT_MS。坏帧按故障收尾，只有执行它的引擎复位；A 的设备
 * 被系统置为出错，在故障运行之后重建，B 的设备不重建。之后按 -mcore 的运行 1 再解一次，三项都要通过。
 * 判据的道理见 docs/video/testing/vdecprobe/design.md 的"两核组"一节。
 * ============================================================================================================ */

/* 坏帧落错时的重试上限：3 次都落错时这一次运行的判定项都记 FAIL。 */
#define VPM_FAULT_TRIES 3u

/* 复位行的行首按引擎取：驱动给每个引擎各写一个行首（引擎描述的 `RstLine`：vdec0 的在 `driver/vdec.c`，vdec1 的在 `driver/video_vdec1_hw.c`；行首之后接
   " (...)"）。引擎 0（vdec0）是 "vdec: engine reset ("，引擎 1（vdec1）是 "vdec: engine 3 (node 1): engine
   reset ("（引擎号 RKG_VID_ENGINE_VDEC1、它的节点序 1）。两个行首按行首匹配分得开：vdec1 的行里
   "engine reset (" 之前隔着 "engine 3 (node 1): "，不会命中 vdec0 的行首。下标 0 = vdec0、1 = vdec1，与
   VPM_PLAN 的引擎号相同。 */
static const char *const k_vpmRstLine[2] = {
  "vdec: engine reset (",
  "vdec: engine 3 (node 1): engine reset (",
};

/* VPM_FAULT_WHY_* 的英文说法：写进整体判定的 INFO 行。四项各自的原因写在各自的 TEST 行上。 */
static const char *
VpmFaultWhyText (int Why)
{
  switch (Why) {
  case VPM_FAULT_WHY_NO_FENCE:
    return "the fence of the bad frame did not arrive";
  case VPM_FAULT_WHY_NOT_FAULT:
    return "the bad frame was not judged a fault";
  case VPM_FAULT_WHY_OTHER_LOST:
    return "the other device was put into the error state";
  case VPM_FAULT_WHY_OTHER_FAIL:
    return "a frame of the other context failed";
  case VPM_FAULT_WHY_VD1:
    return "Vd1Fault and Vd1Reset do not match the engine of the bad frame";
  case VPM_FAULT_WHY_RESET:
    return "a reset line appeared on the engine that did not execute the bad frame";
  case VPM_FAULT_WHY_RECOVERY:
    return "the run after the reset failed";
  default:
    return "the bad frame faulted, only its engine was reset, and the run after the reset passed";
  }
}

/* 两个计数值之间经过的微秒数。Freq 取自 QueryPerformanceFrequency；为 0 时回 0（此时时限判不出来，
   由调用方的读次数上限兜底）。 */
static uint64_t
VpmUs (LARGE_INTEGER From, LARGE_INTEGER To, LARGE_INTEGER Freq)
{
  if (Freq.QuadPart == 0) {
    return 0u;
  }
  return (uint64_t)(((To.QuadPart - From.QuadPart) * 1000000) / Freq.QuadPart);
}

/* 等先手的第一帧在主引擎上跑起来：VIDEO_STATE 的主引擎启动计数（Start）比交帧前多 1。读到增量只
   说明这一帧已经交给主引擎启动，它仍在队首、仍计入队列深度。
   紧循环读，不睡固定毫秒：两次读之间只调 SwitchToThread 让出时间片，间隔由读 VIDEO_STATE 的耗时
   决定；超时按 QueryPerformanceCounter 计，上限 LimitMs，读次数另按 VPM_LEAD_START_POLLS 兜底。
   返回 1 = 读到增量（*UsOut 写从进入本函数到读到增量的微秒数），0 = 读数读不到或到上限还没有启动，
   调用方照旧把余下各帧交完：这一次运行的落核仍按页错误计数判出，落错时整次运行记 SKIP 重做。
   不用 Sleep (1)：这台电脑上它实测平均 15.37 ms（timeBeginPeriod (1) 之后 1.95 ms），而开发板上解
   一帧只有 83～157 µs，睡一次就跨过了引导帧那一段留出主引擎队列的窗口，坏帧按"队列一样
   深取主引擎"落回 vdec0，正是这条次序要避免的落错。 */
static int
VpmWaitMainStart (APP *A, const rkgpu_video_state *Before, uint32_t LimitMs, uint64_t *UsOut)
{
  LARGE_INTEGER     From;
  LARGE_INTEGER     Now;
  LARGE_INTEGER     Freq;
  rkgpu_video_state St;
  NTSTATUS          Nt = 0;
  int32_t           Status = 0;
  uint32_t          Polls;

  Freq.QuadPart = 0;
  (void)QueryPerformanceFrequency (&Freq);
  (void)QueryPerformanceCounter (&From);
  for (Polls = 0u; ; Polls++) {
    /* 第一次轮询之前不等待：引导帧刚提交，先读一次，把"看晚"的窗口压到最小。 */
    if (VideoState (A, &St, &Nt, &Status) == 0) {
      return 0;
    }
    if (VpmDelta (St.Start, Before->Start) >= 1u) {
      (void)QueryPerformanceCounter (&Now);
      *UsOut = VpmUs (From, Now, Freq);
      return 1;
    }
    (void)QueryPerformanceCounter (&Now);
    if (VpmPollExpired (VpmUs (From, Now, Freq), LimitMs, Polls) != 0) {
      return 0;
    }
    (void)SwitchToThread ();
  }
}

/* 一次故障运行：建两个上下文的解码缓冲，准备两个上下文的全部帧（A 的 BadFrame 帧用没有映射的输出
    地址准备写表），再按次序提交。坏帧在先手（主引擎）时：先手只提交到坏帧为止、后手一遍——两个核
    都空闲时坏帧所在的上下文先交，按分派规则取主引擎。坏帧在后手（第二引擎）时：先手先交第 0 帧，
    等它在主引擎上启动（VpmWaitMainStart），再把整段的其余各帧交完，最后后手（在途数 0）交到
    坏帧为止——主引擎的队列里排着先手的作业，后手的第一帧按规则进第二引擎，坏帧跟着留在第二引擎。
    之后读运行前后的读数、本次运行的日志段与复位行，拆缓冲并重建 A 的设备。
    判 bad 之前先按 VpmLandingFromState 判坏帧实际落在哪个核：落错时这一次运行不写逐帧行，等落错的
    那个引擎复位完成之后返回，调用方把判定项记 SKIP 并重做；运行前的读数读不到时落核判不了（绝对
    计数不能当增量），记一行 INFO 后按四项各自的判据判，既不 SKIP 也不重试。BadEngine 是本组的计划里
    坏帧应当进的引擎（0 = vdec0、1 = vdec1），用于核对次序与本函数自己的计划表；它不参与四项判据。
    LeadJobs 是先手整段提交到的最少作业数（坏帧在先手时不重复）。 */
static void
VpmFaultRun (APP *A, APP *B, const VPM_RUN_DEF *Run, const char *Tag, uint32_t BadFrame, int BadEngine,
             uint32_t LeadJobs, VPM_FAULT_OBS *Obs)
{
  VPM_PLAN  Plan;
  VPM_CTX   Ca;
  VPM_CTX   Cb;
  VPM_CTX  *First;
  VPM_CTX  *Second;
  VPD_DEC   DecA;
  VPD_DEC   DecB;
  VP_PLAN  *PlanA = &g_plans[VPM_PLAN_SLOT_A];
  VP_PLAN  *PlanB = &g_plans[VPM_PLAN_SLOT_B];
  const char *RstLine = k_vpmRstLine[(BadEngine == 0) ? 0u : 1u];
  rkgpu_video_state Before;
  rkgpu_video_state After;
  NTSTATUS  E08Nt = 0;
  int32_t   E08Status = 0;
  int       HaveBefore;
  int       HaveAfter;
  int       PrepOk = 1;
  int       InitOk = 1;
  int       BadOnFirst;
  uint64_t  Bad = 0u;
  uint32_t  BadFlags = 0u;
  uint32_t  BadLevels = 0u;
  const char *Hit = NULL;
  const char *BeginLine;
  char      Name[96];
  char      Why[640];
  char      PfLine[512];
  uint32_t  Passes;
  uint32_t  LeadFrames;
  uint32_t  FollowerFrames;
  uint32_t  LeadSubmits;
  uint32_t  SecondSubmits;
  uint32_t  Pass;
  uint32_t  F;
  uint32_t  N;
  uint64_t  LeadUs = 0u;
  DWORD     WaitMs = 0u;

  memset (Obs, 0, sizeof (*Obs));
  memset (&Ca, 0, sizeof (Ca));
  memset (&Cb, 0, sizeof (Cb));
  memset (&DecA, 0, sizeof (DecA));
  memset (&DecB, 0, sizeof (DecB));
  memset (&Before, 0, sizeof (Before));
  memset (&After, 0, sizeof (After));
  Ca.App = A;
  Ca.Side = 'A';
  Cb.App = B;
  Cb.Side = 'B';
  Ca.Str.Plan = PlanA;
  Cb.Str.Plan = PlanB;
  Ca.Str.Dec = &DecA;
  Cb.Str.Dec = &DecB;

  if (Run->Hevc != 0) {
    Info ("%s: this group uses the H.264 segments only", Tag);
    return;
  }
  Ca.Str.Seg = VpmFindH264 (Run->NameA);
  Cb.Str.Seg = VpmFindH264 (Run->NameB);
  if ((Ca.Str.Seg == NULL) || (Cb.Str.Seg == NULL)) {
    Info ("%s: the run table names \"%s\" and \"%s\"; one of them is not in the H.264 vector table", Tag, Run->NameA,
          Run->NameB);
    return;
  }
  Ca.Str.Frames = Ca.Str.Seg->FrameCount;
  Cb.Str.Frames = Cb.Str.Seg->FrameCount;
  if ((Ca.Str.Frames != Run->FramesA) || (Cb.Str.Frames != Run->FramesB)) {
    Info ("%s: the vector table has %u and %u frame(s); the run table says %u and %u", Tag, (unsigned)Ca.Str.Frames,
          (unsigned)Cb.Str.Frames, (unsigned)Run->FramesA, (unsigned)Run->FramesB);
  }
  if ((Ca.Str.Frames <= BadFrame) || (Cb.Str.Frames == 0u)) {
    Info ("%s: the bad frame %u is past the end of \"%s\" (%u frame(s))", Tag, (unsigned)BadFrame, Run->NameA,
          (unsigned)Ca.Str.Frames);
    return;
  }
  if (VpmSchedule (Run->Order, Ca.Str.Frames, Cb.Str.Frames, LeadJobs, &Plan) == 0) {
    Info ("%s: the order \"%s\" was refused by VpmSchedule", Tag, Run->Order);
    return;
  }
  if ((int)Plan.EngineA[BadFrame] != BadEngine) {
    Info ("%s: the order %s puts A's frame %u on engine %u, but this case expects engine %d", Tag, Run->Order,
          (unsigned)BadFrame, (unsigned)Plan.EngineA[BadFrame], BadEngine);
    return;
  }

  /* 坏帧在先手时先手只提交到坏帧为止、不重复，坏帧在后手时先手整段提交 Plan.Passes 遍、后手
     提交到坏帧为止（提交次序本身按下面注释里的两种引擎分叉）。两段期望启动数按实际提交算，
     只写进 INFO 行，不再参与判据。 */
  First = (Run->Order[0] == 'A') ? &Ca : &Cb;
  Second = (Run->Order[0] == 'A') ? &Cb : &Ca;
  BadOnFirst = (First == &Ca) ? 1 : 0;
  Passes = (BadOnFirst != 0) ? 1u : Plan.Passes;
  LeadFrames = (BadOnFirst != 0) ? (BadFrame + 1u) : First->Str.Frames;
  FollowerFrames = (BadOnFirst != 0) ? Second->Str.Frames : (BadFrame + 1u);
  LeadSubmits = LeadFrames * Passes;
  SecondSubmits = FollowerFrames;
  Info ("%s: order %s; A %s %u frame(s) with the bad frame %u, B %s %u frame(s); expected starts vdec0 %u, "
        "vdec1 %u", Tag, Run->Order, Run->NameA, (unsigned)Ca.Str.Frames, (unsigned)BadFrame, Run->NameB,
        (unsigned)Cb.Str.Frames, (unsigned)LeadSubmits, (unsigned)SecondSubmits);

  if (VpVectorPrepare (PlanA, Ca.Str.Seg) == 0) {
    Info ("%s: the H.264 plan of \"%s\" could not be prepared: %s", Tag, Run->NameA, g_why);
    PrepOk = 0;
  }
  if (VpVectorPrepare (PlanB, Cb.Str.Seg) == 0) {
    Info ("%s: the H.264 plan of \"%s\" could not be prepared: %s", Tag, Run->NameB, g_why);
    PrepOk = 0;
  }
  if (PrepOk == 0) {
    VpPlanReset (PlanA);
    VpPlanReset (PlanB);
    return;
  }
  InitOk = VpdDecInit (A, &DecA, Ca.Str.Seg->Width, Ca.Str.Seg->Height, 1u, 8u, 1u,
                       (uint32_t)Ca.Str.Seg->Bytes, Ca.Str.Frames);
  if (InitOk != 0) {
    InitOk = VpdDecInit (B, &DecB, Cb.Str.Seg->Width, Cb.Str.Seg->Height, 1u, 8u, 1u,
                         (uint32_t)Cb.Str.Seg->Bytes, Cb.Str.Frames);
  }
  if (InitOk == 0) {
    Info ("%s: the decode buffers could not be created on both devices", Tag);
    goto Done;
  }
  if (VpFindUnmapped (A, DecA.MinAddress, &Bad, &BadFlags, &BadLevels) == 0) {
    Info ("%s: no unmapped address in the mapping range could be verified with 0xE02 PT_WALK", Tag);
    goto Done;
  }

  /* 每帧一份准备结果（自己的码流块与私有表块、解码缓冲的副本）。坏帧的输出地址在准备写表之前换掉。 */
  Ca.Frame = (VPM_FRAME *)calloc (Ca.Str.Frames, sizeof (VPM_FRAME));
  Cb.Frame = (VPM_FRAME *)calloc (Cb.Str.Frames, sizeof (VPM_FRAME));
  if ((Ca.Frame == NULL) || (Cb.Frame == NULL)) {
    Info ("%s: calloc(%u and %u frame(s) of %u bytes) failed for the per-frame stream and private table blocks", Tag,
          (unsigned)Ca.Str.Frames, (unsigned)Cb.Str.Frames, (unsigned)sizeof (VPM_FRAME));
    goto Done;
  }
  Ca.Ready = VpmCtxPrepare (&Ca, BadFrame, Bad, Why, sizeof (Why));
  if (Ca.Ready == 0) {
    Info ("%s: %s", Tag, Why);
  }
  Cb.Ready = VpmCtxPrepare (&Cb, VPM_BAD_NONE, 0u, Why, sizeof (Why));
  if (Cb.Ready == 0) {
    Info ("%s: %s", Tag, Why);
  }

  /* 本次运行只看自己的日志段：先读掉建缓冲写下的行，再清零汇总。 */
  (void)StepRead (A);
  A->RunLen = 0u;
  A->Run[0] = '\0';
  HaveBefore = VideoState (A, &Before, &E08Nt, &E08Status);
  if (HaveBefore == 0) {
    Info ("%s: VIDEO_STATE before the run is not readable: nt=%s status=0x%08lX; the isolation item cannot be "
          "judged", Tag, NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
  }

  /* 提交按坏帧应当进的引擎分两种次序。坏帧在主引擎（先手）：先手只提交到坏帧为止、不重复，
     后手整段一遍——两个核都空闲时坏帧所在的上下文先交，按分派规则取主引擎。坏帧在第二引擎
     （后手）：先手先交第 0 帧（H.264 段表里只有 320x240 四段，段内各帧画面同大），等它在主引擎上
     开始执行，再把整段的其余各帧交完，最后后手（在途数 0）交到坏帧为止——主引擎的队列里排着先手
     的作业、第二引擎空，按分派规则进第二引擎。 */
  if (BadEngine == 0) {
    if (First->Ready != 0) {
      for (Pass = 0u; (Pass < Passes) && (First->Stopped == 0); Pass++) {
        for (F = 0u; F < LeadFrames; F++) {
          if ((First == &Ca) && (F == BadFrame)) {
            /* 页错误行与复位行只看坏帧之后的日志。 */
            A->StepLen = 0u;
            A->Step[0] = '\0';
          }
          if (VpmFrameSend (First, F) == 0) {
            First->Stopped = 1;
            break;
          }
        }
      }
    }
    /* 后手：提交整段。 */
    if (Second->Ready != 0) {
      for (F = 0u; (F < FollowerFrames) && (Second->Stopped == 0); F++) {
        if (VpmFrameSend (Second, F) == 0) {
          Second->Stopped = 1;
          break;
        }
      }
    }
  } else {
    /* 坏帧在第二引擎：先手先交第 0 帧，轮询到主引擎的启动计数出现增量（这时那一帧已交给主引擎启动，
       仍在队首），再把整段的其余各帧交完，最后才交后手的第 0 帧与坏帧。坏帧分派之前那一帧完成并出队，
       这时若交坏帧，分派规则在两个引擎深度相等时取主引擎，坏帧因此落回 vdec0。整段交完再交坏帧时，
       主引擎的队列里仍排着先手的作业（作业完成后才出队，正在执行的那一帧也算一个），后手（在途数 0）
       的第一帧进第二引擎，坏帧跟着留在第二引擎。队列是否仍非空按 VpmLeadQueuesMain 与开发板实测的
       时长核。 */
    if (First->Ready != 0) {
      if (VpmFrameSend (First, 0u) != 0) {
        /* 紧循环读主引擎的启动计数：读到增量说明引导帧已经交给 vdec0 启动；坏帧分派时它已完成并
           出队。超时或读数读不到时照旧交完余下各帧，落核由页错误计数判出。 */
        Obs->LeadStartOk = ((HaveBefore != 0) &&
                            (VpmWaitMainStart (A, &Before, VPM_LEAD_START_MS, &LeadUs) != 0)) ? 1 : 0;
        if (Obs->LeadStartOk != 0) {
          Info ("%s: the other context's first frame started on the main engine after %llu us", Tag,
                (unsigned long long)LeadUs);
        } else {
          Info ("%s: the other context's first frame did not start within %u ms; the rest is still submitted and "
                "the landing is judged from the page fault counts", Tag, (unsigned)VPM_LEAD_START_MS);
        }
        /* 先手的其余各帧：第一遍从第 1 帧起（第 0 帧已交），其后各遍全段。 */
        for (Pass = 0u; (Pass < Passes) && (First->Stopped == 0); Pass++) {
          for (F = (Pass == 0u) ? 1u : 0u; F < First->Str.Frames; F++) {
            if (VpmFrameSend (First, F) == 0) {
              First->Stopped = 1;
              break;
            }
          }
        }
        /* 交完之后按实测时长核一次：队列仍非空才算占住主引擎。不成立时（引导帧启动得比预期慢、
           或 -mcorelead 取到很小的值）再补交一遍整段；多交的作业只加深队列，判定不受影响。 */
        if ((First->Stopped == 0) && (First->Sent != 0u) &&
            (VpmLeadQueuesMain (First->Sent, VPM_LEAD_START_US, VPM_LEAD_FRAME_US, VPM_LEAD_SUBMIT_US,
                                VPM_LEAD_SUBMIT_US) == 0)) {
          for (F = 0u; (F < First->Str.Frames) && (First->Stopped == 0); F++) {
            if (VpmFrameSend (First, F) == 0) {
              First->Stopped = 1;
              break;
            }
          }
        }
        Info ("%s: the other context submitted %u job(s) before the bad frame; a 320x240 frame takes %u us or more "
              "and starts after %u us, so the main engine's queue is %s when the bad frame is submitted", Tag,
              (unsigned)First->Sent, (unsigned)VPM_LEAD_FRAME_US, (unsigned)VPM_LEAD_START_US,
              (VpmLeadQueuesMain (First->Sent, VPM_LEAD_START_US, VPM_LEAD_FRAME_US, VPM_LEAD_SUBMIT_US,
                                  VPM_LEAD_SUBMIT_US) != 0) ? "still busy" : "already empty");
      } else {
        First->Stopped = 1;
      }
    }
    /* 后手：提交到坏帧为止。 */
    if (Second->Ready != 0) {
      for (F = 0u; (F < FollowerFrames) && (Second->Stopped == 0); F++) {
        if ((Second == &Ca) && (F == BadFrame)) {
          A->StepLen = 0u;
          A->Step[0] = '\0';
        }
        if (VpmFrameSend (Second, F) == 0) {
          Second->Stopped = 1;
          break;
        }
      }
    }
  }
  if (Ca.Frame[BadFrame].Sent != 0) {
    Obs->BadSubmitted = VpmFrameR (&Ca.Frame[BadFrame])->SubmitOk;
    Obs->BadSubmitNt = VpmFrameR (&Ca.Frame[BadFrame])->SubmitNt;
  }
  Ca.Stopped = 1;      /* 坏帧之后 A 不再提交 */

  /* 等后手最后一帧的栅栏、先手最后一遍最后一帧的栅栏（两个上下文各用自己设备的监视栅栏）。 */
  if ((Second->Ready != 0) && (Second->MaxFence != 0u)) {
    (void)VpdFenceWait (Second->App, VpmCtxFence (Second), Second->MaxFence, &WaitMs);
  }
  if ((First->Ready != 0) && (First->MaxFence != 0u)) {
    WaitMs = 0u;
    (void)VpdFenceWait (First->App, VpmCtxFence (First), First->MaxFence, &WaitMs);
  }

  /* 坏帧：判栅栏到点与页错误上报，不判输出（这一帧的输出地址是没有映射的）。 */
  if (Ca.Frame[BadFrame].Sent != 0) {
    VPD_FRAME_RESULT *R = &Ca.Frame[BadFrame].R;

    if (R->SubmitOk != 0) {
      R->FenceOk = VpdFenceWait (A, DecA.hFence, R->FenceValue, &R->FenceMs);
    }
    (void)VpWaitStepLine (A, "vdec: page fault group ", "pid ", 1, 3000u, &Hit);
    Obs->BadFenceOk = R->FenceOk;
    Obs->BadIsFault = (Hit != NULL) ? 1 : 0;
    if (Hit != NULL) {
      VpCopyLine (Hit, PfLine, sizeof (PfLine));
    }
    Info ("%s: the bad frame: submit nt=%s; fence %llu %s after %lu ms; %s", Tag, NtStr (R->SubmitNt),
          (unsigned long long)R->FenceValue, (R->FenceOk != 0) ? "reached" : "not reached", (unsigned long)R->FenceMs,
          (Hit != NULL) ? PfLine : "no \"vdec: page fault group ... pid ...\" line appeared within 3000 ms");

    /* 判 bad 之前先判坏帧实际落在哪个核：页错误行已出现（BadIsFault，这一行每次故障都写）时
       读一次 VIDEO_STATE，按 VpmLandingFromState 用 Vd1Fault 的增量判。落错时这一次运行不写
       逐帧行：等落错的那个引擎复位完成之后返回，调用方把判定项记 SKIP 并重做这一次运行。
       运行前的读数读不到时没有增量基线，落核按判不出处理（见下面的分支）。 */
    if (Obs->BadIsFault != 0) {
      rkgpu_video_state Probe;
      VPM_LANDING      Landing;

      if (HaveBefore == 0) {
        /* 运行前的读数读不到时 Before.Vd1Fault 是 0（结构体已清零），Vd1Fault 的绝对计数会被当成
           增量：坏帧恰在 vdec1 上、Vd1Fault 恰为 0 时，判出的是 vdec0，这一次运行会被误判成落错。
           落核因此判不了，按"判不出"记一行 INFO，不记 SKIP、也不重试；四项仍各自判，isolation
           一项因增量取不到而失败，原因在读数读不到的那行 INFO 里。 */
        VpmLandingFromState (HaveBefore, BadEngine, 1, 0u, 0u, &Landing);
        Obs->LandingKnown = Landing.Known;
        Obs->LandingOk = Landing.Ok;
        Obs->LandingActual = Landing.Actual;
        Info ("%s: the bad frame's engine cannot be judged: the VIDEO_STATE reading before the run is not readable, "
              "so Vd1Fault's absolute count is not a delta", Tag);
      } else if (VideoState (A, &Probe, &E08Nt, &E08Status) != 0) {
        VpmLandingFromState (HaveBefore, BadEngine, 1, Probe.Vd1Fault, Before.Vd1Fault, &Landing);
        Obs->LandingKnown = Landing.Known;
        Obs->LandingOk = Landing.Ok;
        Obs->LandingActual = Landing.Actual;
      }
      if (Obs->LandingKnown != 0) {
        Info ("%s: the bad frame ran on vdec%u, wanted vdec%u", Tag, (unsigned)Obs->LandingActual,
              (unsigned)BadEngine);
      }
      if ((Obs->LandingKnown != 0) && (Obs->LandingOk == 0)) {
        /* 落错：等实际落核的那个引擎复位完成，之后这一次运行作废。 */
        const char *ActualRst = k_vpmRstLine[(Obs->LandingActual == 0) ? 0 : 1];

        Obs->SetupOk = 1;
        if (VpWaitStepLine (A, ActualRst, " done: ", 0, 10000u, &Hit) != 0) {
          Info ("%s: log: %s", Tag, OneLine (Hit));
        } else {
          Info ("%s: no done line of the vdec%u engine reset within 10000 ms after the bad frame (the awaited line "
                "begins with \"%s\"): that engine may still be resetting", Tag, (unsigned)Obs->LandingActual,
                ActualRst);
        }
        goto Done;
      }
    }

    /* 等执行坏帧的那个引擎复位完成：页错误上报之后驱动自己复位这个引擎。行首按引擎取（k_vpmRstLine），
       上限取 -fault 组硬件超时那一项的 10000 毫秒（vdec1 的复位在软复位之后还有一次 CRU 复位）。 */
    if (VpWaitStepLine (A, RstLine, " done: ", 0, 10000u, &Hit) != 0) {
      Info ("%s: log: %s", Tag, OneLine (Hit));
      BeginLine = LineFind (A, A->Step, RstLine, " step(s), ", 0);
      if (BeginLine != NULL) {
        Info ("%s: log: %s", Tag, OneLine (BeginLine));
      }
    } else {
      Info ("%s: no done line of the vdec%u engine reset within 10000 ms after the bad frame (the awaited line begins "
            "with \"%s\"): that engine may still be resetting", Tag, (unsigned)BadEngine, RstLine);
    }
  } else {
    Info ("%s: the bad frame A%u was not submitted (see the INFO lines above)", Tag, (unsigned)BadFrame);
  }

  /* 其余提交过的帧逐帧判。坏帧在先手时，后手的帧排在坏帧之后提交、完成也在坏帧上报之后才发出，
     等它们时在帧上限之外再加复位上限。 */
  for (N = 0u; N < 2u; N++) {
    VPM_CTX *C = (N == 0u) ? First : Second;
    uint32_t Hold = ((C == Second) && (BadOnFirst != 0)) ? VPD_RESET_WAIT_MS : 0u;

    for (F = 0u; F < C->Str.Frames; F++) {
      VPM_FRAME *Fr = &C->Frame[F];
      int        Ok;

      if ((C == &Ca) && (F == BadFrame)) {
        continue;      /* 坏帧已判 */
      }
      snprintf (Name, sizeof (Name), "%s-%c%u", Tag, C->Side, F);
      if (Fr->Sent == 0) {
        if (C == &Cb) {
          Test (Name, 0, "this frame was not submitted: the other context could not prepare or submit its frames "
                "(see the INFO lines above)");
          Obs->OtherFailed++;
        }
        continue;      /* 坏帧之后 A 的余下帧不提交，也不写 TEST 行（由 bad 一项说明） */
      }
      Ok = VpmFrameJudge (C, F, Name, Why, sizeof (Why), Hold);
      Test (Name, Ok, Why);
      VpmFrameInfo (C, F, Name);
      if (C == &Cb) {
        if (Ok == 0) {
          Obs->OtherFailed++;
        }
        if (VpmFrameR (Fr)->SubmitNt == VPD_NT_GPU_EXCEPTION) {
          Obs->OtherDeviceLost = 1;
        }
      }
    }
  }

  /* 坏帧之后 A 的余下帧不提交，也不写 TEST 行（它们属于"坏帧之后 A 不再提交"，由 bad 一项说明）。 */
  if (Ca.Attempted < Ca.Str.Frames) {
    Info ("%s: A stops after the bad frame: frame(s) %u to %u of A are not submitted (the bad item carries the "
          "reason)", Tag, (unsigned)Ca.Attempted, (unsigned)(Ca.Str.Frames - 1u));
  }

  (void)StepRead (A);
  HaveAfter = VideoState (A, &After, &E08Nt, &E08Status);
  if (HaveAfter == 0) {
    Info ("%s: VIDEO_STATE after the run is not readable: nt=%s status=0x%08lX; the isolation item cannot be "
          "judged", Tag, NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
  }
  if ((HaveBefore != 0) && (HaveAfter != 0)) {
    Obs->Vd1FaultDelta = VpmDelta (After.Vd1Fault, Before.Vd1Fault);
    Obs->Vd1ResetDelta = VpmDelta (After.Vd1Reset, Before.Vd1Reset);
  } else {
    /* 读数读不到时把增量置成不可能的取值，isolation 一项因此失败。 */
    Obs->Vd1FaultDelta = 0xFFFFFFFFu;
    Obs->Vd1ResetDelta = 0xFFFFFFFFu;
  }

  /* 复位行的引擎名：vdec1 的行首是 "vdec: engine 3 (node 1): engine reset ("，vdec0 的是 "vdec: engine reset ("；
     后者不会匹配前者（vdec1 的行里 "engine reset (" 之前隔着 "engine 3 (node 1): "）。 */
  Obs->ResetVdec0 = (LineFind (A, A->Run, "vdec: engine reset (", " done: ", 0) != NULL) ? 1 : 0;
  Obs->ResetVdec1 = (LineFind (A, A->Run, "vdec: engine 3 (node 1): engine reset (", " done: ", 0) != NULL) ? 1 : 0;

  if (B->DeviceLost != 0) {
    Obs->OtherDeviceLost = 1;
  }
  Obs->OtherAllPass = (Obs->OtherFailed == 0u) ? 1 : 0;
  Obs->SetupOk = 1;

Done:
  VpmCtxFramesDown (&Ca);
  VpmCtxFramesDown (&Cb);
  free (Ca.Frame);
  free (Cb.Frame);
  Ca.Frame = NULL;
  Cb.Frame = NULL;
  VpdDecDestroy (A, &DecA);
  VpdDecDestroy (B, &DecB);
  VpPlanReset (PlanA);
  VpPlanReset (PlanB);
  if (Obs->SetupOk != 0) {
    /* 页错误上报之后系统把肇事的设备置为出错：重建 A 的设备。B 的设备不重建——它的提交没有回
       0xC01E0200 正是隔离的证据。 */
    if (VpDeviceRebuild (A, Tag) == 0) {
      Info ("%s: the device of A could not be rebuilt after the fault; the run after the reset reports it", Tag);
    }
  }
  if (B->DeviceLost != 0) {
    char BTag[96];

    snprintf (BTag, sizeof (BTag), "%s-B", Tag);
    if (VpDeviceRebuild (B, BTag) == 0) {
      Info ("%s: the device of B is still in error after the rebuild", BTag);
    }
  }
}

/* -mcorefault 组的入口：前置判定同 -mcore；两次故障运行（坏帧在 vdec0 一次、在 vdec1 一次），每次之后按
   -mcore 的运行 1 再解一次。坏帧落错时这一次运行的判定项都记 SKIP 并重做，最多 3 次。前置判定
    为 SKIP 时整组一行 SKIP、不打开 B。 */
static void
VpRunMcoreFault (APP *A, uint32_t LeadJobs)
{
  static const char *k_tags[2] = { "mcorefault-vdec0", "mcorefault-vdec1" };
  static const char *k_orders[2] = { "AB", "BA" };
  rkgpu_video_state St;
  VPM_PRECHECK      Pc;
  APP              *B;
  NTSTATUS          Nt = 0;
  int32_t           Status = 0;
  uint32_t          Case;
  char              Why[480];

  if (VideoState (A, &St, &Nt, &Status) == 0) {
    snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE is not readable before the group: nt=%s status=0x%08lX; "
              "the group needs the version 6 fields", NtStr (Nt), (unsigned long)(ULONG)Status);
    Test ("mcorefault", 0, Why);
    return;
  }
  VpmPrecheck (&St, &Pc);
  if (Pc.Action == VPM_PRE_SKIP) {
    if (Pc.Why == VPM_PRE_WHY_VERSION) {
      snprintf (Why, sizeof (Why), "VIDEO_STATE version %u (%u bytes); version 6 (%u bytes) is needed",
                (unsigned)Pc.Arg0, (unsigned)Pc.Arg1, (unsigned)sizeof (rkgpu_video_state));
    } else {
      snprintf (Why, sizeof (Why), "Vd1Node is %u: Parameters\\VideoDec1 is not 1, or vdec1 did not come up",
                (unsigned)St.Vd1Node);
    }
    VpmSkip ("mcorefault", Why);
    return;
  }
  if (Pc.Action == VPM_PRE_FAIL) {
    snprintf (Why, sizeof (Why), "Vd1Node %u differs from VdecNode %u: the two engines are not on the same node",
              (unsigned)Pc.Arg0, (unsigned)Pc.Arg1);
    Test ("mcorefault", 0, Why);
    return;
  }

  /* 把组开始之前的日志文本读掉：第 1 次故障运行的日志段只含它自己的行。 */
  (void)StepRead (A);
  A->RunLen = 0u;
  A->Run[0] = '\0';

  B = (APP *)calloc (1u, sizeof (APP));
  if (B == NULL) {
    Test ("mcorefault", 0, "calloc(sizeof(APP)) failed for the second device (APP holds the 2 MiB log buffer)");
    return;
  }
  if (VpmSecondOpen (A, B, "mcorefault", Why, sizeof (Why)) == 0) {
    Test ("mcorefault", 0, Why);
    VpmSecondClose (B);
    free (B);
    return;
  }

  for (Case = 0u; Case < 2u; Case++) {
    VPM_RUN_DEF   Fr;
    VPM_RUN_DEF   Rr;
    VPM_FAULT_OBS Obs;
    VPM_FAULT     Fv;
    VPM_RUN_OUT   Rec;
    uint32_t      SumS[2] = { 0u, 0u };
    uint32_t      SumP = 0u;
    uint32_t      Want = (Case == 0u) ? 0u : 1u;
    uint32_t      Try;
    int           RecoveryPass = 0;
    char          RecTag[96];
    char          Name[96];
    char          RWhy[640];

    Fr.Order = k_orders[Case];
    Fr.NameA = "main";
    Fr.NameB = "high";
    Fr.FramesA = 3u;
    Fr.FramesB = 3u;
    Fr.Hevc = 0;
    Rr.Order = "AB";
    Rr.NameA = "main";
    Rr.NameB = "high";
    Rr.FramesA = 3u;
    Rr.FramesB = 3u;
    Rr.Hevc = 0;

    /* 故障运行：坏帧实际落在另一个核上（落错）时，这一次运行的判定项都记 SKIP，复位完成之后
       整次重做，最多 3 次；3 次都落错时判定项记 FAIL。落核判定不了（准备失败、坏帧没有按
       故障收尾、读数读不到）时不重试，按各判定项自己的失败原因写行。 */
    for (Try = 0u; ; Try++) {
      VpmFaultRun (A, B, &Fr, k_tags[Case], 1u, (int)Case, LeadJobs, &Obs);
      if ((Obs.LandingKnown != 0) && (Obs.LandingOk != 0)) {
        break;
      }
      if ((Try + 1u) >= VPM_FAULT_TRIES) {
        break;
      }
      if ((Obs.LandingKnown != 0) && (Obs.LandingOk == 0)) {
        snprintf (RWhy, sizeof (RWhy), "the bad frame ran on vdec%u, wanted vdec%u", (unsigned)Obs.LandingActual,
                  (unsigned)Want);
        snprintf (Name, sizeof (Name), "%s-bad", k_tags[Case]);
        VpmSkip (Name, RWhy);
        snprintf (Name, sizeof (Name), "%s-other", k_tags[Case]);
        VpmSkip (Name, RWhy);
        snprintf (Name, sizeof (Name), "%s-isolation", k_tags[Case]);
        VpmSkip (Name, RWhy);
        snprintf (Name, sizeof (Name), "%s-recovery", k_tags[Case]);
        VpmSkip (Name, RWhy);
        Info ("%s: try %u of %u: the bad frame ran on vdec%u, wanted vdec%u; this try is skipped and the run is "
              "redone", k_tags[Case], (unsigned)(Try + 1u), (unsigned)VPM_FAULT_TRIES,
              (unsigned)Obs.LandingActual, (unsigned)Want);
      } else {
        break;
      }
    }

    /* 3 次都落错：四个判定项记 FAIL。 */
    if ((Obs.LandingKnown != 0) && (Obs.LandingOk == 0)) {
      snprintf (RWhy, sizeof (RWhy), "the bad frame ran on vdec%u, wanted vdec%u after %u tries",
                (unsigned)Obs.LandingActual, (unsigned)Want, (unsigned)VPM_FAULT_TRIES);
      snprintf (Name, sizeof (Name), "%s-bad", k_tags[Case]);
      Test (Name, 0, RWhy);
      snprintf (Name, sizeof (Name), "%s-other", k_tags[Case]);
      Test (Name, 0, RWhy);
      snprintf (Name, sizeof (Name), "%s-isolation", k_tags[Case]);
      Test (Name, 0, RWhy);
      snprintf (Name, sizeof (Name), "%s-recovery", k_tags[Case]);
      Test (Name, 0, RWhy);
      continue;
    }

    /* 前三项：坏帧按故障收尾；另一上下文的每帧通过、它的设备没有被置为出错；只有执行坏帧的引擎复位。 */
    if (Obs.SetupOk == 0) {
      snprintf (RWhy, sizeof (RWhy), "the fault run could not be prepared (see the INFO lines above)");
    } else if (Obs.BadSubmitted == 0) {
      snprintf (RWhy, sizeof (RWhy), "the bad frame was not submitted (submit nt=%s; an INFO line above carries the "
                "reason)", NtStr (Obs.BadSubmitNt));
    } else if (Obs.BadFenceOk == 0) {
      snprintf (RWhy, sizeof (RWhy), "the fence of the bad frame did not arrive within %u ms", VPD_FRAME_MS);
    } else if (Obs.BadIsFault == 0) {
      snprintf (RWhy, sizeof (RWhy), "no \"vdec: page fault group ... pid ...\" line appeared within 3000 ms after "
                "the bad frame");
    } else {
      RWhy[0] = '\0';
    }
    snprintf (Name, sizeof (Name), "%s-bad", k_tags[Case]);
    Test (Name, ((Obs.SetupOk != 0) && (Obs.BadFenceOk != 0) && (Obs.BadIsFault != 0)) ? 1 : 0, RWhy);

    if (Obs.SetupOk == 0) {
      snprintf (RWhy, sizeof (RWhy), "the fault run could not be prepared (see the INFO lines above)");
    } else if (Obs.OtherDeviceLost != 0) {
      snprintf (RWhy, sizeof (RWhy), "the device of the other context was put into the error state (a submission "
                "returned STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE)");
    } else if (Obs.OtherAllPass == 0) {
      snprintf (RWhy, sizeof (RWhy), "%u frame(s) of the other context failed (see their TEST lines above)",
                (unsigned)Obs.OtherFailed);
    } else {
      RWhy[0] = '\0';
    }
    snprintf (Name, sizeof (Name), "%s-other", k_tags[Case]);
    Test (Name, ((Obs.SetupOk != 0) && (Obs.OtherAllPass != 0) && (Obs.OtherDeviceLost == 0)) ? 1 : 0, RWhy);

    if (Obs.SetupOk == 0) {
      snprintf (RWhy, sizeof (RWhy), "the fault run could not be prepared (see the INFO lines above)");
    } else {
      snprintf (RWhy, sizeof (RWhy), "Vd1Fault +%u Vd1Reset +%u, expected +%u +%u; reset lines vdec0 %u vdec1 %u "
                "(expected only on vdec%u)", (unsigned)Obs.Vd1FaultDelta, (unsigned)Obs.Vd1ResetDelta, (unsigned)Want,
                (unsigned)Want, (unsigned)Obs.ResetVdec0, (unsigned)Obs.ResetVdec1, (unsigned)Want);
    }
    snprintf (Name, sizeof (Name), "%s-isolation", k_tags[Case]);
    Test (Name,
          ((Obs.SetupOk != 0) && (Obs.Vd1FaultDelta == Want) && (Obs.Vd1ResetDelta == Want) &&
           (Obs.ResetVdec0 == (int)((Want == 0u) ? 1 : 0)) && (Obs.ResetVdec1 == (int)Want)) ? 1 : 0, RWhy);

    /* 复位之后的恢复运行：与 -mcore 的运行 1 相同（main、high、次序 AB），三项都判。 */
    snprintf (RecTag, sizeof (RecTag), "%s-recovery", k_tags[Case]);
    memset (&Rec, 0, sizeof (Rec));
    VpmRunOne (A, B, &Rr, RecTag, 0, &Rec, SumS, &SumP, LeadJobs);
    RecoveryPass = ((Rec.Valid != 0) && (Rec.ItemOk[VPM_RUN_ERRORS] != 0) &&
                    (Rec.ItemOk[VPM_RUN_DISPATCH] != 0) && (Rec.ItemOk[VPM_RUN_PAIR] != 0)) ? 1 : 0;
    if (RecoveryPass == 0) {
      snprintf (RWhy, sizeof (RWhy), "the run after the reset did not pass its three items (errors, dispatch, pair; "
                "see the TEST lines above)");
    } else {
      RWhy[0] = '\0';
    }
    snprintf (Name, sizeof (Name), "%s-recovery", k_tags[Case]);
    Test (Name, RecoveryPass, RWhy);

    VpmFaultVerdict ((int)Case, Obs.BadFenceOk, Obs.BadIsFault, Obs.OtherAllPass, Obs.OtherDeviceLost,
                     Obs.Vd1FaultDelta, Obs.Vd1ResetDelta, Obs.ResetVdec0, Obs.ResetVdec1, RecoveryPass, &Fv);
    Info ("%s: the fault verdict %s: %s; vd1_fault +%u, vd1_reset +%u, reset lines vdec0 %u vdec1 %u; the run after "
          "the reset %s", k_tags[Case], (Fv.Ok != 0) ? "passes" : "fails", VpmFaultWhyText (Fv.Why),
          (unsigned)Fv.Vd1FaultDelta, (unsigned)Fv.Vd1ResetDelta, (unsigned)Fv.ResetVdec0, (unsigned)Fv.ResetVdec1,
          (RecoveryPass != 0) ? "passed" : "failed");
  }

  VpmSecondClose (B);
  free (B);
}

/* -mcore 组的入口：读一次 VIDEO_STATE 做前置判定，打开 B，依次做六次运行，组末拆 B。
   前置判定为 SKIP 时整组一行 SKIP、不打开 B。 */
static void
VpRunMcore (APP *A, uint32_t LeadJobs)
{
  rkgpu_video_state St;
  VPM_PRECHECK      Pc;
  APP              *B;
  NTSTATUS          Nt = 0;
  int32_t           Status = 0;
  uint32_t          SumStarts[2] = { 0u, 0u };
  uint32_t          SumPairs = 0u;
  uint32_t          I;
  char              Why[320];

  if (VideoState (A, &St, &Nt, &Status) == 0) {
    snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE is not readable before the group: nt=%s status=0x%08lX; "
              "the group needs the version 6 fields", NtStr (Nt), (unsigned long)(ULONG)Status);
    Test ("mcore", 0, Why);
    return;
  }
  VpmPrecheck (&St, &Pc);
  if (Pc.Action == VPM_PRE_SKIP) {
    if (Pc.Why == VPM_PRE_WHY_VERSION) {
      snprintf (Why, sizeof (Why), "VIDEO_STATE version %u (%u bytes); version 6 (%u bytes) is needed",
                (unsigned)Pc.Arg0, (unsigned)Pc.Arg1, (unsigned)sizeof (rkgpu_video_state));
    } else {
      snprintf (Why, sizeof (Why), "Vd1Node is %u: Parameters\\VideoDec1 is not 1, or vdec1 did not come up",
                (unsigned)St.Vd1Node);
    }
    VpmSkip ("mcore", Why);
    return;
  }
  if (Pc.Action == VPM_PRE_FAIL) {
    snprintf (Why, sizeof (Why), "Vd1Node %u differs from VdecNode %u: the two engines are not on the same node",
              (unsigned)Pc.Arg0, (unsigned)Pc.Arg1);
    Test ("mcore", 0, Why);
    return;
  }

  /* 把组开始之前的日志文本读掉：第 1 次运行的日志段只含它自己的行（前面别组写下的失败行不计入）。 */
  (void)StepRead (A);
  A->RunLen = 0u;
  A->Run[0] = '\0';

  B = (APP *)calloc (1u, sizeof (APP));
  if (B == NULL) {
    Test ("mcore", 0, "calloc(sizeof(APP)) failed for the second device (APP holds the 2 MiB log buffer)");
    return;
  }
  if (VpmSecondOpen (A, B, "mcore", Why, sizeof (Why)) == 0) {
    Test ("mcore", 0, Why);
    VpmSecondClose (B);
    free (B);
    return;
  }

  for (I = 0u; I < VPM_RUNS; I++) {
    char RunTag[32];

    snprintf (RunTag, sizeof (RunTag), "mcore-%u", I + 1u);
    VpmRunOne (A, B, &k_runs[I], RunTag, 1, NULL, SumStarts, &SumPairs, LeadJobs);
  }
  Info ("mcore: over the six runs vdec0 started %u job(s), vdec1 started %u; DecMcPairStart +%u (the per-run items "
        "carry the expected values)", (unsigned)SumStarts[0], (unsigned)SumStarts[1], (unsigned)SumPairs);
  VpmSecondClose (B);
  free (B);
}

#endif /* VDECPROBE_MCORE_PURE */

#endif /* VDECPROBE_MCORE_H */
