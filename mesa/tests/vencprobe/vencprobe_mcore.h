/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_mcore.h：编码探针的两核组（-mcore）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 用途：一个进程两台设备（A、B，同一个适配器），各建一个编码上下文。A 编 high_1280x720、B 编
 * high_1920x1080。先在 A 上把两段各单独编一次作参照（单个上下文，全部在编码核 0 上），再建 B，两次运行（次序 AB 与
 * BA）：每次运行先准备两个上下文的全部帧（填源图样、建写表、按库的规则算出每帧之前的序列状态），再连续提交先手的
 * 全部帧、连续提交后手的全部帧，最后才按提交次序逐帧等栅栏、取结果。先手的作业依次交给编码核 0，后手的作业因为它
 * 排在先手之后上报、一直在途，留在编码核 1；期望由 vencprobe_core.h 的 VpcMcPlan 给出。每段码流与它在 A 上单独编出
 * 的参照逐字节相同才算过；每次运行前后各读一次 VIDEO_STATE，按 VpcMcVerdict 判错误计数、两个核的启动增量之和
 * 等于提交的作业数、两个核都至少启动过、以及"另一引擎正在执行时启动"至少一次。
 *
 * 约束：本文件是 vencprobe.c 的一部分（由它在 -dump 一节之前包含），不单独编译。复用 vencprobe.c 的
 * VphSegLayouts、VphSegSizes、VphBlocksDown、VphBuild、VphSubmitStart、VphFrameFinish、VphEncodeOnce 与
 * VphDeviceRebuild，以及 vencprobe_kmt.h 的 VpkBlockCreate、VpkBlockDestroy、VpkUp、VpkDown、VpkVideoState、
 * VpkStepRead、VpkStepSubmit 与 VpkAdapterClose。两台设备各用自己的一份写表缓冲。
 *
 * 每帧有自己的源块与码流块：准备阶段把全部帧的源图样与写表一次建好，因此某一帧的源或码流不会被后面的帧改写。两块
 * 重建帧与两块缩略帧仍每个上下文一份：同一上下文的作业在同一个核上按提交次序执行，连续提交不会读到还没写好的参考。
 * 写表、库出参、用户序号与"这一帧之前的序列状态"各按帧存一份；序列状态在准备时按库的规则推进（VpcMcSeqNext），
 * 完成时再把库的推进结果与它逐项核对。
 *
 * 与现有各组的差别：每帧不读提交前后的计数、不等日志行（VphFrameStart 交给编码核的写表固定是 g_vphSp，这里每帧另存
 * 一张写表，见 VphMcFramePrep）；计数与日志行改在每次运行前后各判一次。一次运行里某一帧失败之后，这一路上下文余下的
 * 帧不再提交，另一路继续编完；下一次运行之前出错的设备重建设备与编码上下文。
 *
 * 输出行见 docs/video/testing/vencprobe/reference.md 的 -mcore 一节；每项的含义见同目录的 testing.md。
 */

#ifndef VENCPROBE_MCORE_H
#define VENCPROBE_MCORE_H

/* 一次组里运行两次（次序 AB 与 BA），两个上下文（A 编 high_1280x720、B 编 high_1920x1080）。 */
#define VPHMC_RUNS 2u
#define VPHMC_CTX_COUNT  2u

/* 两段在段表里的序号：第 3 段 high_1280x720、第 4 段 high_1920x1080。 */
#define VPHMC_SEG_A 2u
#define VPHMC_SEG_B 3u

/* 失败原因与 SKIP 原因的缓冲：一次运行的判定原因与第一处不符都要放进一行。 */
#define VPHMC_WHY 640u

/* 一个上下文的一帧：源与码流各一块自己的分配，写表、库出参、"这一帧之前的序列状态"与提交读数各存一份。 */
typedef struct {
  VPK_BLOCK                Src;      /* 这一帧的 NV12 源 */
  VPK_BLOCK                Stream;   /* 这一帧的码流缓冲 */
  RKG_VID_SUB_PRIV_VEPU580 Sp;       /* 这一帧的写表，提交时交给内核 */
  VENC_H264_OUT            Out;      /* 这一帧的库出参，完成时装回 State.Out */
  VENC_H264_SEQ            Before;   /* 这一帧之前的序列状态，准备与完成时都装回 State.Seq */
  VPC_MC_SEQ               Next;     /* 库在这一帧之后应有的序列状态，完成时核对 */
  VPH_PLACES               P;        /* 这一帧的地址：源与码流按帧，两块重建帧与两块缩略帧共用 */
  VPK_STEP                 Step;     /* 这一帧的提交读数：用户序号与栅栏 */
} VPHMC_FRAME;

/* 一台设备上的一个编码上下文：设备、库状态、两块重建帧与两块缩略帧、逐帧的记录（Frames）、这一段的逐帧布局。
   Prepared 是准备好（源与写表建好）的帧数，Sent 是已经提交的帧数，Done 是已经给出判定的帧数（余下的帧写成 SKIP），
   Stop 是余下那些帧的 SKIP 原因。 */
typedef struct {
  VPK_APP                  App;
  VPH_STATE                State;
  VPH_BLOCKS               Blk;
  VPHMC_FRAME             *Frames;
  VENC_H264_LAYOUT         Layout[VPC_SEG_MAX_FRAMES];
  const VPC_PLAN_SEGMENT  *Seg;
  uint32_t                 Prepared;
  uint32_t                 Sent;
  uint32_t                 Done;
  int                      Dead;
  char                     Why[VPHMC_WHY];
  char                     Stop[VPHMC_WHY];
} VPHMC_CTX;

static VPHMC_CTX  g_vphMcA;
static VPHMC_CTX *g_vphMcCtx[VPHMC_CTX_COUNT];

/* 两段参照：在 A 上单独编出的整段码流（下标 0 是 high_1280x720、1 是 high_1920x1080）。 */
static uint8_t *g_vphMcRef[VPHMC_CTX_COUNT];
static size_t   g_vphMcRefBytes[VPHMC_CTX_COUNT];

/* 两次运行里两个编码核的启动数增量（g_vphMcStartsOk 为 1 时有效）与组末汇总用。 */
static uint32_t g_vphMcStarts[VPHMC_RUNS][2];
static int      g_vphMcStartsOk[VPHMC_RUNS];

/* 释放两段的参照。 */
static void
VphMcFreeRefs (void)
{
  uint32_t I;

  for (I = 0u; I < VPHMC_CTX_COUNT; I++) {
    free (g_vphMcRef[I]);
    g_vphMcRef[I]      = NULL;
    g_vphMcRefBytes[I] = 0u;
  }
}

/* 一次运行之前把一个上下文复位：段、库状态、每帧的记录、三个帧数与失败标记。（上一次的分配已由 VphMcCtxClose
   拆掉。） */
static void
VphMcCtxReset (VPHMC_CTX *C, const VPC_PLAN_SEGMENT *Seg)
{
  C->Seg      = Seg;
  C->Prepared = 0u;
  C->Sent     = 0u;
  C->Done     = 0u;
  C->Dead     = 0;
  C->Why[0]   = '\0';
  C->Stop[0]  = '\0';
  free (C->State.Stream);
  memset (&C->State, 0, sizeof (C->State));
  memset (&C->Blk, 0, sizeof (C->Blk));
  free (C->Frames);
  C->Frames = NULL;
}

/* 两个计数值之间经过的毫秒数。Freq 取自 QueryPerformanceFrequency。 */
static double
VphMcMs (LARGE_INTEGER From, LARGE_INTEGER To, LARGE_INTEGER Freq)
{
  if (Freq.QuadPart == 0) {
    return 0.0;
  }
  return (double)(To.QuadPart - From.QuadPart) * 1000.0 / (double)Freq.QuadPart;
}

/*
 * 这一段的分配：两块重建帧与两块缩略帧由本上下文的帧轮流读写，每个上下文一份；源与码流每帧各一块。准备阶段把全部
 * 帧的源图样与写表一次建好，因此某一帧的源或码流不会被后面的帧改写。任何一块失败时返回 0，Why 写段名、帧号与字节数
 * （已建的由 VphMcBlocksDown 拆掉）。
 */
static int
VphMcBlocksUp (VPHMC_CTX *C)
{
  UINT64   Min = (C->App.ResvSize != 0u) ? (C->App.ResvStart + C->App.ResvSize) : VPK_LOW_ADDRESS;
  char     What[96];
  uint32_t I;

  for (I = 0u; I < 2u; I++) {
    snprintf (What, sizeof (What), "%-14s recn %u", C->Seg->Name, I);
    if (VpkBlockCreate (&C->App, C->Blk.RecnBytes, Min, VPK_LABEL_BLOCK + 2u + I, &C->Blk.Recn[I], What) == 0) {
      snprintf (C->Why, sizeof (C->Why), "%s: reconstructed frame %u (%llu bytes) could not be mapped and made resident",
                C->Seg->Name, I, (unsigned long long)C->Blk.RecnBytes);
      return 0;
    }
  }
  for (I = 0u; I < 2u; I++) {
    snprintf (What, sizeof (What), "%-14s thumb %u", C->Seg->Name, I);
    if (VpkBlockCreate (&C->App, C->Blk.ThumbBytes, Min, VPK_LABEL_BLOCK + 4u + I, &C->Blk.Thumb[I], What) == 0) {
      snprintf (C->Why, sizeof (C->Why), "%s: thumbnail %u (%llu bytes) could not be mapped and made resident",
                C->Seg->Name, I, (unsigned long long)C->Blk.ThumbBytes);
      return 0;
    }
  }

  for (I = 0u; I < C->Seg->FrameCount; I++) {
    VPHMC_FRAME *F = &C->Frames[I];

    snprintf (What, sizeof (What), "%-14s frame %u source", C->Seg->Name, I);
    if (VpkBlockCreate (&C->App, C->Layout[I].InputSize, Min, VPK_LABEL_BLOCK + 0u, &F->Src, What) == 0) {
      snprintf (C->Why, sizeof (C->Why), "%s: the %llu-byte NV12 input of frame %u could not be mapped and made resident",
                C->Seg->Name, (unsigned long long)C->Layout[I].InputSize, I);
      return 0;
    }
    snprintf (What, sizeof (What), "%-14s frame %u stream", C->Seg->Name, I);
    if (VpkBlockCreate (&C->App, C->Layout[I].StreamMin, Min, VPK_LABEL_BLOCK + 1u, &F->Stream, What) == 0) {
      snprintf (C->Why, sizeof (C->Why),
                "%s: the %llu-byte stream buffer of frame %u could not be mapped and made resident", C->Seg->Name,
                (unsigned long long)C->Layout[I].StreamMin, I);
      return 0;
    }

    /* 这一帧的地址：源与码流是自己的两块，重建帧与缩略帧共用；要写的五块按 k_vphWrittenName 的次序，护栏页由
       VphFrameFinish 按这一帧的 P 核对。 */
    memset (&F->P, 0, sizeof (F->P));
    F->P.Src       = F->Src.Gpu;
    F->P.SrcCpu    = (uint8_t *)F->Src.Cpu;
    F->P.Stream    = F->Stream.Gpu;
    F->P.StreamCpu = (uint8_t *)F->Stream.Cpu;
    F->P.StreamCap = (uint32_t)F->Stream.Bytes;
    F->P.Recn[0]   = C->Blk.Recn[0].Gpu;
    F->P.Recn[1]   = C->Blk.Recn[1].Gpu;
    F->P.Thumb[0]  = C->Blk.Thumb[0].Gpu;
    F->P.Thumb[1]  = C->Blk.Thumb[1].Gpu;
    F->P.Written[0] = &F->Stream;
    F->P.Written[1] = &C->Blk.Recn[0];
    F->P.Written[2] = &C->Blk.Recn[1];
    F->P.Written[3] = &C->Blk.Thumb[0];
    F->P.Written[4] = &C->Blk.Thumb[1];
  }
  return 1;
}

/* 拆这一段的分配：逐帧的源与码流、共用的两块重建帧与两块缩略帧（没有建过的按空处理）。 */
static void
VphMcBlocksDown (VPHMC_CTX *C)
{
  uint32_t I;

  if (C->Frames != NULL) {
    for (I = 0u; I < C->Seg->FrameCount; I++) {
      VpkBlockDestroy (&C->App, &C->Frames[I].Stream);
      VpkBlockDestroy (&C->App, &C->Frames[I].Src);
    }
  }
  VphBlocksDown (&C->App, &C->Blk);
}

/* 建这一段的逐帧布局、每帧的记录与分配。失败时 Why 与 VphMcBlocksUp 同一条，返回 0（已建的由本函数拆掉）。 */
static int
VphMcCtxOpen (VPHMC_CTX *C)
{
  if (VphSegLayouts (C->Seg, C->Layout, C->Why, sizeof (C->Why)) == 0) {
    return 0;
  }
  VphSegSizes (C->Seg, C->Layout, &C->Blk);
  C->Frames = (VPHMC_FRAME *)calloc ((size_t)C->Seg->FrameCount, sizeof (*C->Frames));
  if (C->Frames == NULL) {
    snprintf (C->Why, sizeof (C->Why), "%s: out of memory for the %u frame record(s) of this context",
              C->Seg->Name, C->Seg->FrameCount);
    return 0;
  }
  if (VphMcBlocksUp (C) == 0) {
    VphMcBlocksDown (C);
    return 0;
  }
  return 1;
}

/* 拆这一段的分配、每帧的记录与这一遍的码流缓冲（没有建过的按空处理）。 */
static void
VphMcCtxClose (VPHMC_CTX *C)
{
  VphMcBlocksDown (C);
  free (C->Frames);
  C->Frames = NULL;
  free (C->State.Stream);
  C->State.Stream    = NULL;
  C->State.StreamCap = 0u;
}

/*
 * 库的序列状态与纯逻辑头的同构结构互转：五个字段同名同序（FrameNum、PocLsb、IdrPicId、RecnIndex、HaveIdr）。
 * vencprobe_core.h 不包含编码库的头（hmftenc 与 d3d12probe 也包含它，它们的包含路径里没有库头），因此推进的纯函数
 * 用五个 uint32_t，在这里换算。
 */
static void
VphMcSeqFromLib (const VENC_H264_SEQ *In, VPC_MC_SEQ *Out)
{
  Out->FrameNum  = In->FrameNum;
  Out->PocLsb    = In->PocLsb;
  Out->IdrPicId  = In->IdrPicId;
  Out->RecnIndex = In->RecnIndex;
  Out->HaveIdr   = In->HaveIdr;
}

static void
VphMcSeqToLib (const VPC_MC_SEQ *In, VENC_H264_SEQ *Out)
{
  Out->FrameNum  = In->FrameNum;
  Out->PocLsb    = In->PocLsb;
  Out->IdrPicId  = In->IdrPicId;
  Out->RecnIndex = In->RecnIndex;
  Out->HaveIdr   = In->HaveIdr;
}

/* 库在这一帧之后推进的序列状态与准备时算出的核对：五个字段逐一比，第一处不同时 Why 写字段名与两边的取值。 */
static int
VphMcSeqCheck (const VENC_H264_SEQ *Got, const VPC_MC_SEQ *Want, char *Why, size_t Cap)
{
  static const char *const Names[5] = { "frame_num", "poc_lsb", "idr_pic_id", "recn_index", "have_idr" };
  uint32_t                 Got5[5];
  uint32_t                 Want5[5];
  uint32_t                 I;

  Got5[0]  = Got->FrameNum;
  Got5[1]  = Got->PocLsb;
  Got5[2]  = Got->IdrPicId;
  Got5[3]  = Got->RecnIndex;
  Got5[4]  = Got->HaveIdr;
  Want5[0] = Want->FrameNum;
  Want5[1] = Want->PocLsb;
  Want5[2] = Want->IdrPicId;
  Want5[3] = Want->RecnIndex;
  Want5[4] = Want->HaveIdr;
  for (I = 0u; I < 5u; I++) {
    if (Got5[I] != Want5[I]) {
      snprintf (Why, Cap, "seq.%s: after the library's advance it is %u, prepared %u", Names[I], Got5[I], Want5[I]);
      return 0;
    }
  }
  return 1;
}

/*
 * 准备一帧：这一帧之前的序列状态（第 0 帧全 0，其后是上一帧准备时算出的推进结果）装进 State.Seq → 填源图样、建
 * 写表（VphBuild：源写进这一帧自己的源块，IDR 帧的参数集写进这一帧自己的码流块，写表写进 State.Priv 与 State.Out）
 * → 把写表与库出参存进这一帧 → 按库的规则算出这一帧之后的序列状态。不提交；除序列状态以外不需要上一帧的任何硬件
 * 结果（写表由库按配置与序列状态重建，库的判定在完成一半）。
 */
static int
VphMcFramePrep (VPHMC_CTX *C, uint32_t Index)
{
  VPHMC_FRAME          *F  = &C->Frames[Index];
  const VPC_PLAN_FRAME *Fr = &C->Seg->Frame[Index];
  VPC_MC_SEQ            Before;

  if (Index == 0u) {
    memset (&F->Before, 0, sizeof (F->Before));
  } else {
    VphMcSeqToLib (&C->Frames[Index - 1u].Next, &F->Before);
  }
  C->State.Seq = F->Before;
  if (VphBuild (&C->App, C->Seg, Index, &F->P, &C->Layout[Index], &C->State, C->Why, sizeof (C->Why)) == 0) {
    return 0;
  }
  memcpy (&F->Sp, &C->State.Priv, sizeof (F->Sp));
  F->Out = C->State.Out;
  VphMcSeqFromLib (&F->Before, &Before);
  VpcMcSeqNext (&Before, (Fr->FrameType == VPC_PLAN_IDR) ? 1u : 0u, F->Out.MaxFrameNum, F->Out.MaxPocLsb, &F->Next);
  return 1;
}

/* 提交一帧：把准备时建好的写表交出去，信号栅栏。不等栅栏、不取结果。失败时 Why 写帧号与提交的返回码。 */
static int
VphMcFrameSubmit (VPHMC_CTX *C, uint32_t Index)
{
  VPK_STEP *Step = &C->Frames[Index].Step;

  VphSubmitStart (&C->App, &C->Frames[Index].Sp, 0, Step);
  if (Step->SubmitNt != 0) {
    snprintf (C->Why, sizeof (C->Why), "frame %u: D3DKMTSubmitCommand returned %s; the job must be accepted", Index,
              VpkNtStr (Step->SubmitNt));
    return 0;
  }
  C->Sent = Index + 1u;
  return 1;
}

/*
 * 完成一帧：把这一帧的库出参与"这一帧之前的序列状态"装回 State，再调 VphFrameFinish（等这一帧的栅栏、按这一帧的
 * 用户序号取结果、核对这一帧的码流块与共用的四块的护栏页、由库判定并推进序列状态、接码流）；之后核对库推进出来的
 * 序列状态与准备时算出的一致。Check 为 0：本组不逐帧核语法。
 */
static int
VphMcFrameFinish (VPHMC_CTX *C, uint32_t Index)
{
  VPHMC_FRAME *F = &C->Frames[Index];

  C->State.Out = F->Out;
  C->State.Seq = F->Before;
  if (VphFrameFinish (&C->App, C->Seg, Index, &F->P, &C->State, 0, 0, &F->Step, C->Why, sizeof (C->Why)) == 0) {
    return 0;
  }
  return VphMcSeqCheck (&C->State.Seq, &F->Next, C->Why, sizeof (C->Why));
}

/* 每帧一项的名字：mcore-<运行号>-<A|B><帧号>。 */
static void
VphMcFrameName (char *Name, size_t Cap, uint32_t Run, uint32_t Ctx, uint32_t Index)
{
  snprintf (Name, Cap, "mcore-%u-%c%u", Run, (Ctx == 0u) ? 'A' : 'B', Index);
}

/* 一帧一项。 */
static void
VphMcFrameItem (uint32_t Run, uint32_t Ctx, uint32_t Index, int Ok, const char *Why)
{
  char Name[64];

  VphMcFrameName (Name, sizeof (Name), Run, Ctx, Index);
  Test (Name, Ok, Why);
}

/* 一帧不提交（这一路上下文已经停下）时这一帧的 SKIP。 */
static void
VphMcFrameSkip (uint32_t Run, uint32_t Ctx, uint32_t Index, const char *Why)
{
  char Name[64];

  VphMcFrameName (Name, sizeof (Name), Run, Ctx, Index);
  Skip (Name, Why);
}

/*
 * 一次运行的各项 SKIP：两路上下文的每帧、每段的 match、三项判定。设备侧不可用或第二个设备建不起来时用；原因相同。
 */
static void
VphMcSkipRun (uint32_t Run, const VPC_PLAN_SEGMENT *Segs, const char *Why)
{
  uint32_t C;
  uint32_t N;
  char     Name[96];

  for (C = 0u; C < VPHMC_CTX_COUNT; C++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[VPHMC_SEG_A + C];

    for (N = 0u; N < Seg->FrameCount; N++) {
      VphMcFrameSkip (Run, C, N, Why);
    }
    snprintf (Name, sizeof (Name), "mcore-%u-%c-match", Run, (C == 0u) ? 'A' : 'B');
    Skip (Name, Why);
  }
  snprintf (Name, sizeof (Name), "mcore-%u-errors", Run);
  Skip (Name, Why);
  snprintf (Name, sizeof (Name), "mcore-%u-dispatch", Run);
  Skip (Name, Why);
  snprintf (Name, sizeof (Name), "mcore-%u-pair", Run);
  Skip (Name, Why);
}

/* 整组不可用（设备侧、第二个设备）时的各项 SKIP：两段参照与两次运行的各项。 */
static void
VphMcSkipAll (const VPC_PLAN_SEGMENT *Segs, const char *Why)
{
  uint32_t R;
  uint32_t S;
  char     Name[96];

  for (S = 0u; S < VPHMC_CTX_COUNT; S++) {
    snprintf (Name, sizeof (Name), "mcore-ref-%s", Segs[VPHMC_SEG_A + S].Name);
    Skip (Name, Why);
  }
  for (R = 1u; R <= VPHMC_RUNS; R++) {
    VphMcSkipRun (R, Segs, Why);
  }
}

/*
 * 一次运行：先准备两路上下文的全部帧，再连续提交先手的全部帧、连续提交后手的全部帧，最后按提交次序逐帧等栅栏、取
 * 结果；运行前后各读一次 VIDEO_STATE，判三项；两段各自与参照比对。Run 是运行号（1、2），FirstB 非 0 时次序是 BA。
 * 一帧失败时这一路余下的帧不再提交，另一路继续编完。
 */
static void
VphMcRun (uint32_t Run, int FirstB, const VPC_PLAN_SEGMENT *Segs)
{
  VPK_APP          *A = &g_vphMcCtx[0]->App;
  VPK_APP          *B = &g_vphMcCtx[1]->App;
  VPC_MC_PLAN       Plan;
  rkgpu_video_state Before;
  rkgpu_video_state After;
  VPC_MC_DELTA      D;
  VPC_MC_VERDICT    V;
  NTSTATUS          NtB = 0;
  NTSTATUS          NtA = 0;
  int32_t           StB = 0;
  int32_t           StA = 0;
  int               HaveBefore;
  int               HaveAfter;
  size_t            Dropped0;
  size_t            RunFrom;
  const char       *BadLine = NULL;
  LARGE_INTEGER     Freq;
  LARGE_INTEGER     T0;
  LARGE_INTEGER     T1;
  LARGE_INTEGER     T2;
  LARGE_INTEGER     T3;
  LARGE_INTEGER     T4;
  uint32_t          Order[VPHMC_CTX_COUNT];
  char              Why[VPHMC_WHY];
  char              Line[512];
  char              Name[96];
  uint32_t          K;
  uint32_t          W;
  uint32_t          N;
  uint32_t          I;

  memset (g_vphMcStarts[Run - 1u], 0, sizeof (g_vphMcStarts[0]));
  g_vphMcStartsOk[Run - 1u] = 0;

  if (VpcMcPlan (&Plan, Segs[VPHMC_SEG_A].FrameCount, Segs[VPHMC_SEG_B].FrameCount, FirstB) == 0) {
    Info ("mcore %u: the plan of this run could not be built", Run);
    VphMcSkipRun (Run, Segs, "the two-core plan could not be built");
    return;
  }
  Order[0] = Plan.First;
  Order[1] = 1u - Plan.First;

  VphMcCtxReset (g_vphMcCtx[0], &Segs[VPHMC_SEG_A]);
  VphMcCtxReset (g_vphMcCtx[1], &Segs[VPHMC_SEG_B]);
  for (K = 0u; K < VPHMC_CTX_COUNT; K++) {
    if (VphMcCtxOpen (g_vphMcCtx[K]) == 0) {
      g_vphMcCtx[K]->Dead = 1;
      g_vphMcCtx[K]->Done = 0u;
      snprintf (g_vphMcCtx[K]->Stop, sizeof (g_vphMcCtx[K]->Stop),
                "the buffers of this segment could not be created: %s", g_vphMcCtx[K]->Why);
      VphMcFrameSkip (Run, K, 0u, g_vphMcCtx[K]->Stop);
      for (N = 1u; N < g_vphMcCtx[K]->Seg->FrameCount; N++) {
        VphMcFrameSkip (Run, K, N, g_vphMcCtx[K]->Stop);
      }
      g_vphMcCtx[K]->Done = g_vphMcCtx[K]->Seg->FrameCount;
    }
  }

  (void)QueryPerformanceFrequency (&Freq);
  (void)QueryPerformanceCounter (&T0);

  /* 准备：两路上下文的全部帧，先手在前（与提交的次序相同）。某一帧准备失败时这一路余下的帧不再准备。 */
  for (K = 0u; K < VPHMC_CTX_COUNT; K++) {
    VPHMC_CTX *C = g_vphMcCtx[Order[K]];

    W = Order[K];
    if (C->Dead != 0) {
      continue;
    }
    for (N = 0u; N < C->Seg->FrameCount; N++) {
      if (VphMcFramePrep (C, N) == 0) {
        C->Dead = 1;
        C->Done = N + 1u;
        snprintf (C->Stop, sizeof (C->Stop), "the context stopped at frame %u: %s", N, C->Why);
        /* 已经准备好的帧不再提交，各写一条 SKIP，这一帧本身写 FAIL：每次运行的帧项数因此不变。 */
        for (I = 0u; I < N; I++) {
          VphMcFrameSkip (Run, W, I, C->Stop);
        }
        VphMcFrameItem (Run, W, N, 0, C->Why);
        break;
      }
      C->Prepared = N + 1u;
    }
  }
  (void)QueryPerformanceCounter (&T1);

  HaveBefore = VpkVideoState (A, &Before, &NtB, &StB);

  /* 本次运行的日志段：先把已经写出的日志读完并记下起点，运行结束时从这里往后找工作本进程的失败行。 */
  (void)VpkStepRead (A);
  Dropped0 = A->RunDropped;
  RunFrom  = A->RunLen;
  /* 第二个设备也读日志：从同一个位置起读，两处不重复读同一段（判定只按 A 的这一段）。 */
  B->LogPos = A->LogPos;

  /* 连续提交：先手的全部帧，再后手的全部帧。之后才等栅栏，先手的作业因此在后手第一次提交时还排着。准备失败的那一路
     不提交（它已停）。 */
  (void)QueryPerformanceCounter (&T2);
  for (K = 0u; K < VPHMC_CTX_COUNT; K++) {
    VPHMC_CTX *C = g_vphMcCtx[Order[K]];

    if (C->Dead == 0) {
      for (N = 0u; N < C->Prepared; N++) {
        if (VphMcFrameSubmit (C, N) == 0) {
          C->Dead = 1;
          C->Done = N + 1u;
          snprintf (C->Stop, sizeof (C->Stop), "the context stopped at frame %u: %s", N, C->Why);
          VphMcFrameItem (Run, Order[K], N, 0, C->Why);
          break;
        }
      }
    }
    if (K == 0u) {
      (void)QueryPerformanceCounter (&T3);
    }
  }
  (void)QueryPerformanceCounter (&T4);

  Info ("mcore %u: prepared %u+%u frame(s) in %.1f ms; submitted the first context's %u in %.1f ms, the second's "
        "%u in %.1f ms", Run, g_vphMcCtx[Order[0]]->Prepared, g_vphMcCtx[Order[1]]->Prepared,
        VphMcMs (T0, T1, Freq), g_vphMcCtx[Order[0]]->Sent, VphMcMs (T2, T3, Freq),
        g_vphMcCtx[Order[1]]->Sent, VphMcMs (T3, T4, Freq));

  /* 等待与取结果：按提交的次序逐帧等这一帧自己的栅栏、取结果。某一帧失败时这一路余下的帧不再等。Done 只增不减：
     提交失败的那一帧已经写了一条 FAIL，其后等完的帧不能把它改小，否则这一帧会在下面的 SKIP 里再写一次。 */
  for (K = 0u; K < VPHMC_CTX_COUNT; K++) {
    VPHMC_CTX *C = g_vphMcCtx[Order[K]];

    for (N = 0u; N < C->Sent; N++) {
      if (VphMcFrameFinish (C, N) != 0) {
        if (C->Done < N + 1u) {
          C->Done = N + 1u;
        }
        VphMcFrameItem (Run, Order[K], N, 1, "");
        continue;
      }
      C->Dead = 1;
      if (C->Done < N + 1u) {
        C->Done = N + 1u;
      }
      snprintf (C->Stop, sizeof (C->Stop), "the context stopped at frame %u: %s", N, C->Why);
      VphMcFrameItem (Run, Order[K], N, 0, C->Why);
      break;
    }
  }

  /* 停在某一帧的那一路余下的帧写成 SKIP。 */
  for (K = 0u; K < VPHMC_CTX_COUNT; K++) {
    VPHMC_CTX *C = g_vphMcCtx[K];

    if (C->Dead == 0) {
      continue;
    }
    for (N = C->Done; N < C->Seg->FrameCount; N++) {
      VphMcFrameSkip (Run, K, N, C->Stop);
    }
  }

  /* 运行结束：读日志段与运行后的 VIDEO_STATE（两者都在这一步之内，不留给下一帧或下一次运行）。 */
  (void)VpkStepRead (A);
  HaveAfter = VpkVideoState (A, &After, &NtA, &StA);
  if ((A->RunDropped == Dropped0) && (A->RunLen >= RunFrom)) {
    static const char *const Heads[3] = { "timed out", "page fault", "engine reset (" };

    for (I = 0u; I < 3u; I++) {
      BadLine = VpcLineFind (A->Run + RunFrom, Heads[I], "", A->PidTag, 0);
      if (BadLine != NULL) {
        break;
      }
    }
  } else {
    Info ("mcore %u: the probe's log buffer dropped earlier lines (%llu -> %llu byte(s)), so the lines of this run "
          "cannot be attributed to it", Run, (unsigned long long)Dropped0, (unsigned long long)A->RunDropped);
  }

  /* 两段各自与参照比对。 */
  for (K = 0u; K < VPHMC_CTX_COUNT; K++) {
    VPC_MC_DIFF Diff;

    snprintf (Name, sizeof (Name), "mcore-%u-%c-match", Run, (K == 0u) ? 'A' : 'B');
    if ((g_vphMcCtx[K]->Dead != 0) || (g_vphMcCtx[K]->State.Stream == NULL)) {
      snprintf (Why, sizeof (Why), "the segment has no complete stream: %s", g_vphMcCtx[K]->Stop);
      Test (Name, 0, Why);
    } else if (g_vphMcRef[K] == NULL) {
      Skip (Name, "the reference of this segment was not produced on the first device");
    } else if (VpcMcStreamDiff (g_vphMcRef[K], g_vphMcRefBytes[K], g_vphMcCtx[K]->State.Stream,
                                g_vphMcCtx[K]->State.Run.StreamBytes, &Diff) != 0) {
      Test (Name, 1, "");
    } else {
      VpcMcStreamText (Why, sizeof (Why), g_vphMcCtx[K]->Seg->Name, &Diff);
      Test (Name, 0, Why);
    }
  }

  /* 本次运行的三项判定：错误计数、两个核的启动增量之和与两个核都启动过、另一引擎正在执行时启动。
     提交的作业数是两个上下文实际提交成功的帧数之和（提交失败的那一路停在失败那一帧）。 */
  memset (&D, 0, sizeof (D));
  memset (&V, 0, sizeof (V));
  if ((HaveBefore != 0) && (HaveAfter != 0)) {
    D.EncFail          = VpcMcDelta (After.EncFail, Before.EncFail);
    D.EncTimeout       = VpcMcDelta (After.EncTimeout, Before.EncTimeout);
    D.EncFault         = VpcMcDelta (After.EncFault, Before.EncFault);
    D.EncReset         = VpcMcDelta (After.EncReset, Before.EncReset);
    D.Ve1Fail          = VpcMcDelta (After.Ve1Fail, Before.Ve1Fail);
    D.Ve1Timeout       = VpcMcDelta (After.Ve1Timeout, Before.Ve1Timeout);
    D.Ve1Fault         = VpcMcDelta (After.Ve1Fault, Before.Ve1Fault);
    D.Ve1Reset         = VpcMcDelta (After.Ve1Reset, Before.Ve1Reset);
    D.EncStart         = VpcMcDelta (After.EncStart, Before.EncStart);
    D.Ve1Start         = VpcMcDelta (After.Ve1Start, Before.Ve1Start);
    D.EncMcPairStart   = VpcMcDelta (After.EncMcPairStart, Before.EncMcPairStart);
    VpcMcVerdict (&D, g_vphMcCtx[0]->Sent + g_vphMcCtx[1]->Sent, &V);
  }

  snprintf (Name, sizeof (Name), "mcore-%u-errors", Run);
  if ((HaveBefore == 0) || (HaveAfter == 0)) {
    snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE could not be read %s: nt=%s status 0x%08lX",
              (HaveBefore == 0) ? "before this run" : "after this run", VpkNtStr ((HaveBefore == 0) ? NtB : NtA),
              (unsigned long)(ULONG)((HaveBefore == 0) ? StB : StA));
    Test (Name, 0, Why);
    snprintf (Name, sizeof (Name), "mcore-%u-dispatch", Run);
    Test (Name, 0, Why);
    snprintf (Name, sizeof (Name), "mcore-%u-pair", Run);
    Test (Name, 0, Why);
  } else {
    Why[0] = '\0';
    if (V.Pass[VPC_MC_ITEM_ERRORS] == 0) {
      snprintf (Why, sizeof (Why), "%s", V.Why[VPC_MC_ITEM_ERRORS]);
    }
    /* 本次运行的日志段里有本进程的超时、页错误或复位行：这一项同样不通过，原因写出那一行。 */
    if (BadLine != NULL) {
      size_t At = strlen (Why);

      snprintf (Line, sizeof (Line), "%s", VpkOneLine (BadLine));
      if ((At != 0u) && (At + 1u < sizeof (Why))) {
        snprintf (Why + At, sizeof (Why) - At, "; the run's log holds \"%s\"", Line);
      } else if (At == 0u) {
        snprintf (Why, sizeof (Why), "the run's log holds \"%s\"", Line);
      }
    }
    Test (Name, (V.Pass[VPC_MC_ITEM_ERRORS] != 0u) && (BadLine == NULL) ? 1 : 0, Why);
    snprintf (Name, sizeof (Name), "mcore-%u-dispatch", Run);
    Test (Name, V.Pass[VPC_MC_ITEM_DISPATCH], V.Why[VPC_MC_ITEM_DISPATCH]);
    snprintf (Name, sizeof (Name), "mcore-%u-pair", Run);
    Test (Name, V.Pass[VPC_MC_ITEM_PAIR], V.Why[VPC_MC_ITEM_PAIR]);
    /* 两个核各自分到多少个作业由内核的分派规则在运行时决定，只记录；计划给出的期望启动数（改前的判法）
       也只写在这一行。 */
    Info ("mcore %u: dispatch split enc0 +%u enc1 +%u (the per-engine split is decided at run time; before the "
          "change the expected split was +%u +%u)", Run, D.EncStart, D.Ve1Start, Plan.Starts[0], Plan.Starts[1]);
    Info ("mcore %u: EncMcNodeInflightMax +%u, EncMcOrderHeld +%u, EncMcOrderHeldMax %u", Run,
          VpcMcDelta (After.EncMcNodeInflightMax, Before.EncMcNodeInflightMax),
          VpcMcDelta (After.EncMcOrderHeld, Before.EncMcOrderHeld), After.EncMcOrderHeldMax);
    g_vphMcStarts[Run - 1u][0] = D.EncStart;
    g_vphMcStarts[Run - 1u][1] = D.Ve1Start;
    g_vphMcStartsOk[Run - 1u]   = 1;
  }

  for (K = 0u; K < VPHMC_CTX_COUNT; K++) {
    free (g_vphMcCtx[K]->State.Stream);
    g_vphMcCtx[K]->State.Stream    = NULL;
    g_vphMcCtx[K]->State.StreamCap = 0u;
  }
  for (K = 0u; K < VPHMC_CTX_COUNT; K++) {
    VphMcCtxClose (g_vphMcCtx[K]);
  }

  /* 出错的设备在下一次运行之前重建（系统把出错的设备置为出错之后，同一设备上的提交会被拒绝）。 */
  if (Run < VPHMC_RUNS) {
    for (K = 0u; K < VPHMC_CTX_COUNT; K++) {
      char Tag[64];

      if (g_vphMcCtx[K]->Dead == 0) {
        continue;
      }
      snprintf (Tag, sizeof (Tag), "mcore run %u context %c", Run, (K == 0u) ? 'A' : 'B');
      (void)VphDeviceRebuild (&g_vphMcCtx[K]->App, Tag);
    }
  }
}

/*
 * 一整组 -mcore：A 上先编两段参照，再建 B，两次运行（AB、BA），组末一行 INFO 汇总两核的启动数。没有编码节点时整组
 * SKIP 并写原因；读 VIDEO_STATE 判编码核 1 没有起来时整组一行 SKIP。
 */
static void
VpRunMcore (const char *LuidArg, DWORD TimeoutMs)
{
  VPK_APP          *A = &g_vphMcA.App;
  VPK_APP          *B;
  VPC_PLAN_SEGMENT  Segs[VPC_SEG_MAX];
  rkgpu_video_state St;
  NTSTATUS          Nt = 0;
  int32_t           Status = 0;
  char              Why[VPHMC_WHY];
  char              LuidB[64];
  char              Name[96];
  uint8_t          *Stream;
  size_t            Bytes;
  uint32_t          Count;
  uint32_t          Pre;
  uint32_t          R;
  uint32_t          S;
  uint32_t          Sum0 = 0u;
  uint32_t          Sum1 = 0u;

  /* A 在静态区，B 在堆上分配：两台设备各一份编码上下文、写表与库状态。B 在参照编完之后才建（前置判定 SKIP
     时不建第二台设备）。 */
  g_vphMcCtx[0] = &g_vphMcA;
  g_vphMcCtx[1] = NULL;
  memset (A, 0, sizeof (*A));
  VphMcFreeRefs ();
  memset (g_vphMcStarts, 0, sizeof (g_vphMcStarts));
  memset (g_vphMcStartsOk, 0, sizeof (g_vphMcStartsOk));
  A->TimeoutMs = TimeoutMs;
  snprintf (A->PidTag, sizeof (A->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());

  Count = VpcSegmentPlan (Segs, VPC_SEG_MAX);
  if (Count == 0u) {
    Test ("mcore", 0, "the segment plan could not be built");
    return;
  }

  if (VpkUp (A, LuidArg, Why, sizeof (Why)) == 0) {
    Info ("mcore: the device side is not available: %s", Why);
    VphMcSkipAll (Segs, Why);
    VpkAdapterClose (A);
    return;
  }
  if (VpkVideoState (A, &St, &Nt, &Status) == 0) {
    snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE could not be read: nt=%s status 0x%08lX (it is a public "
              "read-only code, so this is not an elevation problem)", VpkNtStr (Nt), (unsigned long)(ULONG)Status);
    Test ("mcore", 0, Why);
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }
  Info ("mcore: VIDEO_STATE version %u (%u bytes), EncNode %u, Ve1Node %u", St.Version, St.Size, St.EncNode,
        St.Ve1Node);
  Pre = VpcMcPrecheck (St.Size, St.Version, St.EncNode, St.Ve1Node, Why, sizeof (Why));
  if (Pre == VPC_MC_SKIP) {
    Skip ("mcore", Why);
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }
  if (Pre == VPC_MC_FAIL) {
    Test ("mcore", 0, Why);
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }

  /* 参照：在 A 上把两段各单独编一次（单个上下文，全部在编码核 0 上），判据与 -h264e 的整段一项相同。 */
  for (R = 0u; R < VPHMC_CTX_COUNT; R++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[VPHMC_SEG_A + R];

    Stream = NULL;
    Bytes  = 0u;
    snprintf (Name, sizeof (Name), "mcore-ref-%s", Seg->Name);
    if (VphEncodeOnce (A, Seg, g_vphMcCtx[0]->Layout, 1, &g_vphMcCtx[0]->State, &Stream, &Bytes, Why,
                       sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      continue;
    }
    Test (Name, 1, "");
    Info ("mcore: the reference of %s is %llu byte(s) in %u frame(s)", Seg->Name, (unsigned long long)Bytes,
          Seg->FrameCount);
    g_vphMcRef[R]      = Stream;
    g_vphMcRefBytes[R] = Bytes;
  }

  /* 第二个设备与 A 在同一个适配器上（同一个 LUID）。第二台设备的上下文在堆上分配。 */
  g_vphMcCtx[1] = (VPHMC_CTX *)calloc (1u, sizeof (*g_vphMcCtx[1]));
  if (g_vphMcCtx[1] == NULL) {
    Info ("mcore: out of memory for the context of the second device");
    for (R = 1u; R <= VPHMC_RUNS; R++) {
      VphMcSkipRun (R, Segs, "out of memory for the context of the second device");
    }
    VphMcFreeRefs ();
    free (g_vphMcCtx[0]->State.Stream);
    g_vphMcCtx[0]->State.Stream    = NULL;
    g_vphMcCtx[0]->State.StreamCap = 0u;
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }
  B = &g_vphMcCtx[1]->App;
  memset (B, 0, sizeof (*B));
  B->TimeoutMs = TimeoutMs;
  snprintf (B->PidTag, sizeof (B->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());
  snprintf (LuidB, sizeof (LuidB), "%s", VpkLuidStr (A->Luid));
  if (VpkUp (B, LuidB, Why, sizeof (Why)) == 0) {
    Info ("mcore: the second device on the same adapter is not available: %s", Why);
    for (R = 1u; R <= VPHMC_RUNS; R++) {
      VphMcSkipRun (R, Segs, Why);
    }
    VphMcFreeRefs ();
    free (g_vphMcCtx[1]);
    g_vphMcCtx[1] = NULL;
    free (g_vphMcCtx[0]->State.Stream);
    g_vphMcCtx[0]->State.Stream    = NULL;
    g_vphMcCtx[0]->State.StreamCap = 0u;
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }

  /* 两次运行：次序 AB 与 BA。 */
  for (R = 0u; R < VPHMC_RUNS; R++) {
    VphMcRun (R + 1u, (R == 1u) ? 1 : 0, Segs);
  }
  for (S = 0u; S < VPHMC_RUNS; S++) {
    if (g_vphMcStartsOk[S] != 0) {
      Sum0 += g_vphMcStarts[S][0];
      Sum1 += g_vphMcStarts[S][1];
    }
  }
  Info ("mcore: run 1 started +%u job(s) on encoder core 0 and +%u on core 1; run 2 +%u and +%u; the two runs +%u "
        "and +%u", g_vphMcStarts[0][0], g_vphMcStarts[0][1], g_vphMcStarts[1][0], g_vphMcStarts[1][1], Sum0, Sum1);

  VphMcFreeRefs ();
  for (S = 0u; S < VPHMC_CTX_COUNT; S++) {
    free (g_vphMcCtx[S]->State.Stream);
    g_vphMcCtx[S]->State.Stream    = NULL;
    g_vphMcCtx[S]->State.StreamCap = 0u;
  }
  VpkDown (B);
  VpkAdapterClose (B);
  free (g_vphMcCtx[1]);
  g_vphMcCtx[1] = NULL;
  VpkDown (A);
  VpkAdapterClose (A);
}

/* ---- 故障组（-mcorefault）：坏帧落在一个编码核上，另一个核在它复位期间仍然编码 -------------------------------- */

/*
 * 两项故障运行（坏帧落编码核 0 一次、落编码核 1 一次），每次判四项：坏帧按失败收尾并对上日志、另一个上下文每帧与
 * 每遍都通过且不被系统置为出错、页错误与复位只出现在执行坏帧的那个核上、另一个上下文有帧整个落在那个核的复位期间；
 * 之后两个上下文按两核组的运行 1 再编一次（一项 recovery）。坏帧是段表第 0 段（176x144、Baseline）的第 0 帧，写表里
 * 的四个码流地址改到一段 0xE02 核实没有映射的地址（与 -fault 的 fault_badaddr 同一个函数）；另一个上下文编
 * high_1920x1080（段表里最大的 H.264 段，每帧的执行时间最长）。
 *
 * 提交的次序按分派规则安排坏帧落在哪个核：两个核都空闲、两个队列都空时先提交坏帧，它按"队列一样深取号小的"进
 * 编码核 0，随后另一个上下文的第一遍连续提交；要让坏帧进编码核 1，另一个上下文先只交一帧 1920x1080（段表里画面
 * 最大的段、一帧的执行时间最长），紧循环读主引擎的启动计数（不睡固定毫秒，上限 200 ms），待那一帧在主引擎上开始执行、主
 * 引擎队列深 1 时提交坏帧，它按规则进编码核 1，之后另一个上下文连续交其余各帧。坏帧落错时这一次运行判 SKIP 并重
 * 做，次序与重试见 VphMcfRun。另一个上下文的第一遍按两核组的做法先准备好全部帧；其后各遍复用同一份准备好的写表
 * 与源（每遍从 IDR 开始、序列状态从全 0 起，写表逐字节相同），逐帧"读日志、提交、等栅栏、读日志"。复位行的先后
 * 只按日志判定，不与探针自己的时钟比较。
 */
#define VPHMCF_RUNS      2u        /* venc0（坏帧落编码核 0）与 venc1（落编码核 1） */
#define VPHMCF_SEG_BAD   0u        /* 坏帧的段：base_176x144 的第 0 帧 */
#define VPHMCF_SEG_OTHER 3u        /* 另一个上下文的段：high_1920x1080 */
#define VPHMCF_SEG_RECOV 2u        /* 恢复运行里出故障那一路的段：high_1280x720（同两核组的运行 1） */
#define VPHMCF_PASS_MAX  8u        /* 另一个上下文最多编 8 遍（80 帧），第一遍算在内 */
#define VPHMCF_LOOP_MS   10000u    /* 另一个上下文的循环上限 */
#define VPHMCF_WAIT_MS   10000u    /* 等复位完成行的上限 */
#define VPHMCF_WHY       768u      /* 一条 FAIL 与 SKIP 原因的长度 */
#define VPHMCF_MAX_TRIES     3u    /* 坏帧落错时一次故障运行的重试上限 */
#define VPHMCF_START_WAIT_MS 200u  /* 落编码核 1 时等另一路第 0 帧在主引擎上启动的上限（紧循环读启动计数） */
#define VPHMCF_START_POLL_MAX 200000u /* 紧循环的读次数上限：QueryPerformanceFrequency 读数异常（上限判不出来）时也退出 */

/* STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE：系统把出事的设备置为出错之后，这台设备上的提交都回这个码。用户态头文件
   不带 ntstatus.h，按值定义（与系统头文件同值）。 */
#define VPHMCF_NT_GPU_EXCEPTION ((NTSTATUS)0xC01E0200L)

static VPHMC_CTX  g_vphMcfA;          /* 出故障的上下文，A 在静态区 */
static VPHMC_CTX *g_vphMcfOther;      /* 正常编码的上下文，在堆上分配 */
static uint8_t   *g_vphMcfRef;        /* high_1920x1080 的参照：在 A 上单独编一遍 */
static size_t     g_vphMcfRefBytes;
static int        g_vphMcfADeviceFaulted;   /* 1 = A 的设备在上一次运行里被置为出错，还没有重建 */

/* 一次运行的名字：venc0 或 venc1。 */
static const char *
VphMcfTag (uint32_t Run)
{
  return (Run == 2u) ? "venc1" : "venc0";
}

/* 一项在本次运行里的序号：bad、other、isolation、overlap、recovery（与 vencprobe_core.h 的 VpcMcFaultItemName 同一
   次序）。 */
static uint32_t
VphMcfItemIndex (const char *Item)
{
  static const char *const Items[VPC_MCF_RUN_ITEMS] = { "bad", "other", "isolation", "overlap", "recovery" };
  uint32_t                 I;

  for (I = 0u; I < VPC_MCF_RUN_ITEMS; I++) {
    if (strcmp (Item, Items[I]) == 0) {
      return I;
    }
  }
  return 0u;
}

/* 一项 TEST 的名字：mcorefault-<venc0|venc1>-<项>（整组的十一项由 VpcMcFaultItemName 给出）。 */
static void
VphMcfName (char *Name, size_t Cap, uint32_t Run, const char *Item)
{
  VpcMcFaultItemName (1u + (Run - 1u) * VPC_MCF_RUN_ITEMS + VphMcfItemIndex (Item), Name, Cap);
}

/* 核 Core 的一行日志的片段：行首是 "video: venc" 或 "video: venc1"，后接 Tail。 */
static void
VphMcfHead (uint32_t Core, const char *Tail, char *Dst, size_t Cap)
{
  snprintf (Dst, Cap, "video: %s%s", (Core == 0u) ? "venc" : "venc1", Tail);
}

/* 本次运行的日志窗口：从坏帧提交之前记下的日志环位置读到判定时的末尾（VpkWinBegin / VpkWinRead）。两项日志判据
   （bad、overlap）只看这一步读到的日志；isolation 的另一个核的行数按整次运行的日志段（Run + From）计。起点与丢行
   计数记在这里，整次运行段在丢过行之后归属不成立（VphMcfLogOk）。 */
typedef struct {
  VPK_APP *App;
  size_t   From;      /* 整次运行段的起点：坏帧提交之前读到的位置（汇总里的偏移） */
  size_t   Dropped;   /* 记下 From 时的 RunDropped，用来判整次运行段是否还成立 */
} VPHMCF_LOG;

/* 整次运行的日志段的归属仍成立（没有丢过行，起点还在汇总里）。 */
static int
VphMcfLogOk (const VPHMCF_LOG *L)
{
  return ((L->App->RunDropped == L->Dropped) && (L->From <= L->App->RunLen)) ? 1 : 0;
}

/* 日志窗口里找一行：Head 与 Tail 在同一行，RequirePid 时带本进程的 pid。 */
static const char *
VphMcfFind (const VPHMCF_LOG *L, const char *Head, const char *Tail, int RequirePid)
{
  return VpkWinFind (&L->App->Win, Head, Tail, (RequirePid != 0) ? L->App->PidTag : NULL);
}

/* 坏帧现在有没有提交入口拒收的证据（原因码 12，RKG_VID_REJ_IOVA_MAP）：日志窗口里有本进程的 refused: ... has no
   mapping 行，或核 X 的 0xE08 Reject 计数比 Before 增了而 Fault 与 Timeout 计数都没动（同进程同原因第 2 次起日志被
   去重，或日志环被写满时只看计数）。有页错误行的不是入口拒收。判定复用 vencprobe_core.h 的 VpcMcFaultRefused。 */
static int
VphMcfRefusedNow (VPK_APP *App, const VPHMCF_LOG *Log, uint32_t X, const char *FaultHead,
                  const rkgpu_video_state *Before)
{
  uint32_t          RefuseLine;
  uint32_t          FaultLine;
  rkgpu_video_state Now;
  uint32_t          BReject;
  uint32_t          AReject;
  uint32_t          BFault;
  uint32_t          AFault;
  uint32_t          BTimeout;
  uint32_t          ATimeout;

  RefuseLine = (VphMcfFind (Log, "refused: ", "has no mapping in the process's", 1) != NULL) ? 1u : 0u;
  FaultLine  = (VphMcfFind (Log, FaultHead, "", 1) != NULL) ? 1u : 0u;
  if (FaultLine != 0u) {
    return 0;
  }
  if (RefuseLine != 0u) {
    return 1;
  }
  memset (&Now, 0, sizeof (Now));
  if (VpkVideoState (App, &Now, NULL, NULL) == 0) {
    return 0;
  }
  if (X == 0u) {
    BReject  = Before->EncReject;
    AReject  = Now.EncReject;
    BFault   = Before->EncFault;
    AFault   = Now.EncFault;
    BTimeout = Before->EncTimeout;
    ATimeout = Now.EncTimeout;
  } else {
    BReject  = Before->Ve1Reject;
    AReject  = Now.Ve1Reject;
    BFault   = Before->Ve1Fault;
    AFault   = Now.Ve1Fault;
    BTimeout = Before->Ve1Timeout;
    ATimeout = Now.Ve1Timeout;
  }
  return VpcMcFaultRefused (0u, 0u, BReject, AReject, BFault, AFault, BTimeout, ATimeout);
}

/* 整次运行的日志段里这样的行的条数：段被截断过时回 0（行可能在被丢掉的那一段里，不据此判 FAIL）。 */
static uint32_t
VphMcfRunCount (const VPHMCF_LOG *L, const char *Head, const char *Tail, int RequirePid)
{
  const char *Tag = (RequirePid != 0) ? L->App->PidTag : NULL;
  const char *P;
  uint32_t    Count = 0u;

  if (VphMcfLogOk (L) == 0) {
    return 0u;
  }
  P = L->App->Run + L->From;
  for (;;) {
    const char *Hit = VpcLineFind (P, Head, Tail, Tag, 0);
    const char *End;

    if (Hit == NULL) {
      break;
    }
    Count++;
    End = strchr (Hit, '\n');
    if (End == NULL) {
      break;
    }
    P = End + 1;
  }
  return Count;
}

/* 两个计数值之间经过的微秒数。Freq 取自 QueryPerformanceFrequency。 */
static uint64_t
VphMcfUs (LARGE_INTEGER From, LARGE_INTEGER To, LARGE_INTEGER Freq)
{
  if (Freq.QuadPart == 0) {
    return 0u;
  }
  return (uint64_t)(((To.QuadPart - From.QuadPart) * 1000000) / Freq.QuadPart);
}

/* 一项按三态写行：通过、失败、跳过（复位比一帧还短时跳过）。 */
static void
VphMcfItem (const char *Name, uint32_t Result, const char *Why)
{
  if (Result == VPC_MCF_SKIP) {
    Skip (Name, Why);
    return;
  }
  Test (Name, (Result == VPC_MCF_PASS) ? 1 : 0, Why);
}

/* 一次运行的五项 SKIP：设备侧或分配建不起来时用，原因相同。 */
static void
VphMcfSkipRun (uint32_t Run, const char *Why)
{
  static const char *const Items[5] = { "bad", "other", "isolation", "overlap", "recovery" };
  char                     Name[96];
  uint32_t                 I;

  for (I = 0u; I < 5u; I++) {
    VphMcfName (Name, sizeof (Name), Run, Items[I]);
    Skip (Name, Why);
  }
}

/* 一次运行的五项 FAIL：原因相同（坏帧三次尝试都落在另一个核上时用）。 */
static void
VphMcfFailRun (uint32_t Run, const char *Why)
{
  static const char *const Items[5] = { "bad", "other", "isolation", "overlap", "recovery" };
  char                     Name[96];
  uint32_t                 I;

  for (I = 0u; I < 5u; I++) {
    VphMcfName (Name, sizeof (Name), Run, Items[I]);
    Test (Name, 0, Why);
  }
}

/* 整组不可用时的十一项 SKIP：参照一项与两次运行的五项。 */
static void
VphMcfSkipAll (const char *Why)
{
  char Name[96];

  VpcMcFaultItemName (0u, Name, sizeof (Name));
  Skip (Name, Why);
  VphMcfSkipRun (1u, Why);
  VphMcfSkipRun (2u, Why);
}

/*
 * 恢复运行：A 的设备重建之后，两个上下文按两核组的运行 1 再编一次（A 编 high_1280x720、B 编 high_1920x1080、次序
 * AB，与 -mcore 的运行 1 同一配置），判三项（VpcMcVerdict）与每帧的判定，合成一项 recovery。B 的设备不重建。
 * 逐帧结果只写在库里那一行 INFO 上（与两核组同一写法），本组不另出 TEST 行。
 */
static void
VphMcfRecovery (uint32_t Run, const VPC_PLAN_SEGMENT *Segs)
{
  static const char *const Items[VPC_MC_ITEM_MAX] = { "errors", "dispatch", "pair" };
  VPHMC_CTX        *A = &g_vphMcfA;
  VPHMC_CTX        *B = g_vphMcfOther;
  VPC_MC_PLAN       Plan;
  rkgpu_video_state Before;
  rkgpu_video_state After;
  VPC_MC_DELTA      D;
  VPC_MC_VERDICT    V;
  char              Tag[64];
  char              Name[96];
  char              Why[VPHMCF_WHY];
  uint32_t          Attempts = 0u;
  uint32_t          Failed = 0u;
  uint32_t          I;
  uint32_t          K;
  int               ReadTried[2] = { 0, 0 };
  int               ReadOk[2] = { 0, 0 };
  int               Ok = 1;
  NTSTATUS          Nt = 0;
  int32_t           Status = 0;

  VphMcfName (Name, sizeof (Name), Run, "recovery");
  snprintf (Tag, sizeof (Tag), "mcorefault %s recovery", VphMcfTag (Run));
  Why[0] = '\0';

  if (VphDeviceRebuild (&A->App, Tag) == 0) {
    Test (Name, 0, "the device of the faulting context could not be rebuilt after the fault");
    return;
  }
  g_vphMcfADeviceFaulted = 0;

  memset (&Plan, 0, sizeof (Plan));
  memset (&D, 0, sizeof (D));
  memset (&V, 0, sizeof (V));
  if (VpcMcPlan (&Plan, Segs[VPHMCF_SEG_RECOV].FrameCount, Segs[VPHMCF_SEG_OTHER].FrameCount, 0) == 0) {
    Test (Name, 0, "the plan of the recovery run could not be built");
    return;
  }

  VphMcCtxReset (A, &Segs[VPHMCF_SEG_RECOV]);
  VphMcCtxReset (B, &Segs[VPHMCF_SEG_OTHER]);
  if (VphMcCtxOpen (A) == 0) {
    snprintf (Why, sizeof (Why), "the context of the faulting device could not be created after the rebuild: %s", A->Why);
    Test (Name, 0, Why);
    return;
  }
  if (VphMcCtxOpen (B) == 0) {
    snprintf (Why, sizeof (Why), "the context of the second device could not be created: %s", B->Why);
    Test (Name, 0, Why);
    VphMcCtxClose (A);
    return;
  }

  /* 准备两个上下文的全部帧，次序 AB（与 -mcore 的运行 1 相同）。 */
  for (K = 0u; (Ok != 0) && (K < 2u); K++) {
    VPHMC_CTX *C = (K == 0u) ? A : B;

    for (I = 0u; I < C->Seg->FrameCount; I++) {
      if (VphMcFramePrep (C, I) == 0) {
        Ok = 0;
        snprintf (Why, sizeof (Why), "%c: %s", (K == 0u) ? 'A' : 'B', C->Why);
        break;
      }
      C->Prepared = I + 1u;
    }
  }

  if (Ok != 0) {
    ReadTried[0] = 1;
    ReadOk[0] = VpkVideoState (&A->App, &Before, &Nt, &Status);
  }
  /* 提交：A 的全部帧，再 B 的全部帧。 */
  for (K = 0u; (Ok != 0) && (K < 2u); K++) {
    VPHMC_CTX *C = (K == 0u) ? A : B;

    for (I = 0u; I < C->Prepared; I++) {
      if (VphMcFrameSubmit (C, I) == 0) {
        Ok = 0;
        snprintf (Why, sizeof (Why), "%c: %s", (K == 0u) ? 'A' : 'B', C->Why);
        break;
      }
    }
  }
  /* 完成：按提交的次序逐帧等栅栏、取结果、由库判定。 */
  for (K = 0u; (Ok != 0) && (K < 2u); K++) {
    VPHMC_CTX *C = (K == 0u) ? A : B;

    for (I = 0u; I < C->Sent; I++) {
      Attempts++;
      if (VphMcFrameFinish (C, I) == 0) {
        Failed++;
        Ok = 0;
        snprintf (Why, sizeof (Why), "%c: %s", (K == 0u) ? 'A' : 'B', C->Why);
        break;
      }
    }
  }
  if (Ok != 0) {
    ReadTried[1] = 1;
    ReadOk[1] = VpkVideoState (&A->App, &After, &Nt, &Status);
  }

  if ((ReadOk[0] != 0) && (ReadOk[1] != 0)) {
    D.EncFail        = VpcMcDelta (After.EncFail, Before.EncFail);
    D.EncTimeout     = VpcMcDelta (After.EncTimeout, Before.EncTimeout);
    D.EncFault       = VpcMcDelta (After.EncFault, Before.EncFault);
    D.EncReset       = VpcMcDelta (After.EncReset, Before.EncReset);
    D.Ve1Fail        = VpcMcDelta (After.Ve1Fail, Before.Ve1Fail);
    D.Ve1Timeout     = VpcMcDelta (After.Ve1Timeout, Before.Ve1Timeout);
    D.Ve1Fault       = VpcMcDelta (After.Ve1Fault, Before.Ve1Fault);
    D.Ve1Reset       = VpcMcDelta (After.Ve1Reset, Before.Ve1Reset);
    D.EncStart       = VpcMcDelta (After.EncStart, Before.EncStart);
    D.Ve1Start       = VpcMcDelta (After.Ve1Start, Before.Ve1Start);
    D.EncMcPairStart = VpcMcDelta (After.EncMcPairStart, Before.EncMcPairStart);
    VpcMcVerdict (&D, A->Sent + B->Sent, &V);
  }

  /* 两个核各自分到多少个作业由内核的分派规则在运行时决定，只记录；计划给出的期望启动数（改前的判法）
     也只写在这一行。 */
  if ((ReadOk[0] != 0) && (ReadOk[1] != 0)) {
    Info ("%s: dispatch split enc0 +%u enc1 +%u (the per-engine split is decided at run time; before the change the "
          "expected split was +%u +%u)", Tag, D.EncStart, D.Ve1Start, Plan.Starts[0], Plan.Starts[1]);
  }

  /* 帧失败时保留那一帧的原因；只有真的试过而没读到 VIDEO_STATE 时才写 Escape 行。 */
  if (Ok != 0) {
    Ok = VpcMcRecoveryFail (1u, "", (uint32_t)ReadTried[0], (uint32_t)ReadOk[0], (uint32_t)ReadTried[1],
                            (uint32_t)ReadOk[1], VpkNtStr (Nt), (uint32_t)Status, Why, sizeof (Why));
  }
  for (I = 0u; (Ok != 0) && (I < VPC_MC_ITEM_MAX); I++) {
    if (V.Pass[I] == 0u) {
      Info ("%s: %s: %s", Tag, Items[I], V.Why[I]);
      snprintf (Why, sizeof (Why), "%s: %s", Items[I], V.Why[I]);
      Ok = 0;
    }
  }
  Info ("%s: %u frame(s) of the two contexts were submitted, %u failed; encoder core 0 started +%u job(s), core 1 +%u",
        Tag, Attempts, Failed, D.EncStart, D.Ve1Start);
  Test (Name, Ok, Why);

  VphMcCtxClose (A);
  VphMcCtxClose (B);
}

/*
 * 一次故障运行的尝试结果：TRY_OK 坏帧落在预期的核上（四项已写出，调用方接着做恢复运行）；TRY_LATE 落在另一
 * 个核上（行未写，*Landed 给实际的核，由调用方判 SKIP 并重试，或判 FAIL）；TRY_SKIP 这一次运行的五项已写
 * SKIP（前置失败，或另一路的引导帧没有在时限内启动）。
 */
#define VPHMCF_TRY_OK   0
#define VPHMCF_TRY_LATE 1
#define VPHMCF_TRY_SKIP 2

/*
 * 一次故障运行的尝试。Run 1 是 venc0（坏帧落编码核 0）、Run 2 是 venc1（落编码核 1）。判四项、写两行 INFO。
 * 坏帧的提交次序按分派规则安排：落在主引擎（编码核 0）时两个核都空闲、先交坏帧；落在第二引擎（编码核 1）
 * 时 B 先只交一帧 1920x1080，等它在主引擎上开始执行（紧循环读主引擎的启动计数，不睡固定毫秒，上限 200 ms），坏帧
 * 所在的上下文在途数为 0、主引擎队列深 1，交坏帧后它按规则进第二引擎，之后 B 连续交其余各帧。判 bad 之前
 * 先按两个编码核的页错误计数增量判坏帧实际落在哪个核：落错时五项不判，返回 TRY_LATE 交给调用方重试。分配、
 * 写表或坏帧的地址建不起来时这一次运行的五项各写一行 SKIP 并写原因，返回 TRY_SKIP。
 */
static int
VphMcfAttempt (uint32_t Run, const VPC_PLAN_SEGMENT *Segs, uint32_t *LandedOut, int *RefusedOut)
{
  const char            *Tag = VphMcfTag (Run);
  uint32_t               X = Run - 1u;
  VPHMC_CTX             *A = &g_vphMcfA;
  VPHMC_CTX             *B = g_vphMcfOther;
  VPC_PLAN_SEGMENT       One = Segs[VPHMCF_SEG_BAD];
  VPHMCF_LOG             Log;
  rkgpu_video_state      Before;
  rkgpu_video_state      After;
  VPC_MCF_IN             In;
  VPC_MCF_VERDICT        V;
  rkgpu_video_enc_result Res;
  VPK_STEP              *BadStep;
  char                   StartHead[64];
  char                   DoneHead[64];
  char                   FaultHead[64];
  char                   EngineHead[64];
  char                   OtherFaultHead[64];
  char                   OtherResetHead[64];
  char                   Name[96];
  char                   FirstWhy[VPHMCF_WHY];
  char                   PassWhy[VPHMCF_WHY];
  char                   Why[VPHMCF_WHY];
  uint64_t               Bad = 0u;
  uint64_t               MinUs = (uint64_t)-1;
  uint64_t               ResetUs = 0u;
  uint32_t               Pass;
  uint32_t               N;
  uint32_t               Attempts = 0u;
  uint32_t               Failed = 0u;
  uint32_t               Passes = 0u;
  uint32_t               PassDiffs = 0u;
  uint32_t               Overlaps = 0u;
  uint32_t               Fence = 0u;
  uint32_t               OtherFaultLines = 0u;
  uint32_t               OtherResetLines = 0u;
  int                    DeviceLost = 0;
  int                    DoneSeen = 0;
  int                    StartSeen = 0;
  int                    BadOk = 1;
  int                    BadFinishOk = 0;
  int                    BadRefused = 0;
  int                    HaveBefore;
  int                    HaveAfter;
  LARGE_INTEGER          Freq;
  LARGE_INTEGER          F0;
  LARGE_INTEGER          F1;
  DWORD                  LoopFrom;
  NTSTATUS               Nt = 0;
  int32_t                Status = 0;

  memset (&In, 0, sizeof (In));
  memset (&V, 0, sizeof (V));
  memset (&Res, 0, sizeof (Res));
  memset (&Log, 0, sizeof (Log));
  if (LandedOut != NULL) {
    *LandedOut = 0u;
  }
  if (RefusedOut != NULL) {
    *RefusedOut = 0;
  }
  FirstWhy[0] = '\0';
  PassWhy[0] = '\0';
  Why[0] = '\0';

  VphMcfHead (X, " reset start (running ", StartHead, sizeof (StartHead));
  VphMcfHead (X, " reset done: ", DoneHead, sizeof (DoneHead));
  VphMcfHead (X, " page fault group ", FaultHead, sizeof (FaultHead));
  VphMcfHead (X, " engine reset (", EngineHead, sizeof (EngineHead));
  VphMcfHead (1u - X, " page fault group ", OtherFaultHead, sizeof (OtherFaultHead));
  VphMcfHead (1u - X, " engine reset (", OtherResetHead, sizeof (OtherResetHead));

  /* 上一次运行的坏帧把 A 的设备置为出错；恢复运行已经重建过，这里只在它没有重建成功时补一次。重试的尝试
     也从这里重建（落错的那一次把坏帧交了出去，设备已被系统置为出错）。 */
  if (g_vphMcfADeviceFaulted != 0) {
    snprintf (Name, sizeof (Name), "mcorefault %s", Tag);
    if (VphDeviceRebuild (&A->App, Name) == 0) {
      VphMcfSkipRun (Run, "the device of the faulting context could not be rebuilt after the previous run");
      return VPHMCF_TRY_SKIP;
    }
    g_vphMcfADeviceFaulted = 0;
  }

  One.FrameCount = 1u;
  VphMcCtxReset (A, &One);
  VphMcCtxReset (B, &Segs[VPHMCF_SEG_OTHER]);
  if (VphMcCtxOpen (A) == 0) {
    snprintf (Why, sizeof (Why), "the context of the faulting device could not be created: %s", A->Why);
    VphMcCtxClose (A);
    VphMcfSkipRun (Run, Why);
    return VPHMCF_TRY_SKIP;
  }
  if (VphMcCtxOpen (B) == 0) {
    snprintf (Why, sizeof (Why), "the context of the second device could not be created: %s", B->Why);
    VphMcCtxClose (A);
    VphMcCtxClose (B);
    VphMcfSkipRun (Run, Why);
    return VPHMCF_TRY_SKIP;
  }

  /* 坏帧的写表：准备好（准备阶段把源与写表建好）之后把四个码流地址改到一段没有映射的地址，提交时只交出这张表。 */
  if (VphMcFramePrep (A, 0u) == 0) {
    snprintf (Why, sizeof (Why), "the write table of the bad frame could not be built: %s", A->Why);
  } else if (VphFindUnmapped (&A->App, A->Frames[0].P.StreamCap, &Bad) == 0) {
    snprintf (Why, sizeof (Why), "no unmapped address below 0x%llX could be verified with 0xE02 PT_WALK, so the page "
              "fault cannot be provoked", (unsigned long long)VPK_TOP_ADDRESS);
  } else if (VphFaultStreamAddrs (&A->Frames[0].Sp, &A->Frames[0].P, Bad, Why, sizeof (Why)) == 0) {
    /* 原因已写进 Why */
  } else {
    Why[0] = '\0';
  }
  if (Why[0] != '\0') {
    VphMcCtxClose (A);
    VphMcCtxClose (B);
    VphMcfSkipRun (Run, Why);
    return VPHMCF_TRY_SKIP;
  }

  /* 另一个上下文的第一遍：全部帧先准备好（其后各遍复用这一份，不重新准备）。 */
  for (N = 0u; N < B->Seg->FrameCount; N++) {
    if (VphMcFramePrep (B, N) == 0) {
      snprintf (Why, sizeof (Why), "the second context stopped at frame %u: %s", N, B->Why);
      VphMcCtxClose (A);
      VphMcCtxClose (B);
      VphMcfSkipRun (Run, Why);
      return VPHMCF_TRY_SKIP;
    }
    B->Prepared = N + 1u;
  }

  (void)QueryPerformanceFrequency (&Freq);
  HaveBefore = VpkVideoState (&A->App, &Before, &Nt, &Status);
  VpkWinBegin (&A->App);   /* 先读完提交之前的日志，再把本步的窗口清空：bad 与 overlap 只看这一步 */
  Log.App     = &A->App;
  Log.From    = A->App.RunLen;
  Log.Dropped = A->App.RunDropped;

  /*
   * 提交的次序按分派规则安排坏帧落在哪个核。落在编码核 0（venc0）：两个核都空闲、两个队列都空，坏帧所在
   * 的上下文先交坏帧（取主引擎），B 随后连续交满第一遍。落在编码核 1（venc1）：B 先只交一帧 1920x1080（段表
   * 里画面最大的段、一帧耗时最长，开发板实测最短约 7450 µs），等主引擎的启动计数比交帧前多 1（它进主引擎、
   * 在途数为 1），坏帧所在的上下文（在途数为 0）再交坏帧：主引擎队列深 1、第二引擎 0，按规则进第二引擎；
   * 之后 B 连续交其余各帧。启动计数用紧循环读，不睡固定毫秒：两次读之间不主动等待，间隔由读 VIDEO_STATE
   * 的耗时决定，超时按 QueryPerformanceCounter 判，上限 200 ms；到点还没有启动时这一次运行的五项判 SKIP 并
   * 写原因，不重试（引导帧没有在 200 ms 内启动，说明系统没有按序受理提交，重试没有意义）。
   */
  if (X == 0u) {
    BadOk = VphMcFrameSubmit (A, 0u);
    g_vphMcfADeviceFaulted = 1;
    for (N = 0u; N < B->Prepared; N++) {
      if (VphMcFrameSubmit (B, N) == 0) {
        Failed = 1u;
        snprintf (FirstWhy, sizeof (FirstWhy), "%s", B->Why);
        break;
      }
      if (B->Frames[N].Step.SubmitNt == VPHMCF_NT_GPU_EXCEPTION) {
        DeviceLost = 1;
      }
    }
  } else {
    rkgpu_video_state PollBase;
    rkgpu_video_state Poll;
    LARGE_INTEGER      PollFrom;
    LARGE_INTEGER      PollNow;
    uint32_t           Polls;
    NTSTATUS           PNt = 0;
    int32_t            PStatus = 0;

    if (VpkVideoState (&A->App, &PollBase, &PNt, &PStatus) == 0) {
      VphMcCtxClose (A);
      VphMcCtxClose (B);
      snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE could not be read before the lead frame: nt=%s status "
                "0x%08lX", VpkNtStr (PNt), (unsigned long)(ULONG)PStatus);
      VphMcfSkipRun (Run, Why);
      return VPHMCF_TRY_SKIP;
    }
    if (VphMcFrameSubmit (B, 0u) == 0) {
      VphMcCtxClose (A);
      VphMcCtxClose (B);
      snprintf (Why, sizeof (Why), "the second context's lead frame could not be submitted: %s", B->Why);
      VphMcfSkipRun (Run, Why);
      return VPHMCF_TRY_SKIP;
    }
    /*
     * 紧循环，不睡固定毫秒。这台电脑上 Sleep (1) 实测平均 15.37 ms（timeBeginPeriod (1) 之后 1.95 ms），而引导帧
     * （1920x1080）一帧约 7450 µs：睡一次就跨过了它的执行，醒来时主引擎的队列已由 1 变 0，坏帧按"队列一样深取
     * 主引擎"落回编码核 0，正是这里要避免的落错。两次读之间只调 SwitchToThread 让出时间片，周期间隔由读
     * VIDEO_STATE 的耗时决定（本机的 SwitchToThread 与读时钟合计约 3 µs，读 ioctl 的耗时另计）；超时按
     * QueryPerformanceCounter 判，上限 200 ms。读次数另有上限，QueryPerformanceFrequency 读数异常、上限判不
     * 出来时也会退出。
     */
    (void)QueryPerformanceCounter (&PollFrom);
    for (Polls = 0u; ; Polls++) {
      if ((VpkVideoState (&A->App, &Poll, &PNt, &PStatus) != 0) &&
          (VpcMcDelta (Poll.EncStart, PollBase.EncStart) >= 1u)) {
        break;
      }
      (void)QueryPerformanceCounter (&PollNow);
      if ((VphMcfUs (PollFrom, PollNow, Freq) >= ((uint64_t)VPHMCF_START_WAIT_MS * 1000u)) ||
          (Polls >= VPHMCF_START_POLL_MAX)) {
        /* 引导帧仍在途：等它完成再拆，不拆执行中的分配。 */
        (void)VphMcFrameFinish (B, 0u);
        VphMcCtxClose (A);
        VphMcCtxClose (B);
        snprintf (Why, sizeof (Why), "the other context's first frame did not start within %u ms",
                  VPHMCF_START_WAIT_MS);
        Info ("mcorefault %s: %s (the main engine's start counter did not move)", Tag, Why);
        VphMcfSkipRun (Run, Why);
        return VPHMCF_TRY_SKIP;
      }
      (void)SwitchToThread ();
    }
    (void)QueryPerformanceCounter (&PollNow);
    Info ("mcorefault %s: the other context's first frame started on the main engine after %llu us, so the bad "
          "frame is submitted with the main engine's queue one deep", Tag,
          (unsigned long long)VphMcfUs (PollFrom, PollNow, Freq));
    BadOk = VphMcFrameSubmit (A, 0u);
    g_vphMcfADeviceFaulted = 1;
    for (N = 1u; N < B->Prepared; N++) {
      if (VphMcFrameSubmit (B, N) == 0) {
        Failed = 1u;
        snprintf (FirstWhy, sizeof (FirstWhy), "%s", B->Why);
        break;
      }
      if (B->Frames[N].Step.SubmitNt == VPHMCF_NT_GPU_EXCEPTION) {
        DeviceLost = 1;
      }
    }
  }

  LoopFrom = GetTickCount ();
  Pass = 0u;
  for (;;) {
    for (N = 0u; N < B->Prepared; N++) {
      int StartBefore = 0;

      /* 提交在某一帧失败时，本遍已提交的帧仍等完（第一遍的提交在循环之前，可能停在中间）。 */
      if ((Failed != 0) && ((Pass > 0u) || (N >= B->Sent))) {
        break;
      }
      Attempts++;
      if (Pass > 0u) {
        /* 提交之前读一次日志：核 X 的复位开始行已经出现、完成行还没有时，这一帧提交之后可能整个落在复位期间。 */
        (void)VpkWinRead (&A->App);
        StartSeen = (VphMcfFind (&Log, StartHead, "", 0) != NULL) ? 1 : 0;
        DoneSeen  = (VphMcfFind (&Log, DoneHead, "", 0) != NULL) ? 1 : 0;
        StartBefore = ((StartSeen != 0) && (DoneSeen == 0)) ? 1 : 0;
        (void)QueryPerformanceCounter (&F0);
        if (VphMcFrameSubmit (B, N) == 0) {
          Failed = 1u;
          snprintf (FirstWhy, sizeof (FirstWhy), "%s", B->Why);
          break;
        }
        if (B->Frames[N].Step.SubmitNt == VPHMCF_NT_GPU_EXCEPTION) {
          DeviceLost = 1;
        }
      }
      if (VphMcFrameFinish (B, N) == 0) {
        Failed = 1u;
        snprintf (FirstWhy, sizeof (FirstWhy), "%s", B->Why);
        break;
      }
      (void)QueryPerformanceCounter (&F1);
      if (Pass > 0u) {
        uint64_t Us = VphMcfUs (F0, F1, Freq);

        if (Us < MinUs) {
          MinUs = Us;
        }
        /* 栅栏到点之后读一次日志：仍没有复位完成行时，这一帧整个落在复位期间。 */
        (void)VpkWinRead (&A->App);
        DoneSeen = (VphMcfFind (&Log, DoneHead, "", 0) != NULL) ? 1 : 0;
        if ((StartBefore != 0) && (DoneSeen == 0)) {
          Overlaps++;
        }
      }
    }

    /* 这一遍编完：与参照逐字节比（各遍从准备好的第 0 帧再来，写表与源不变）。 */
    Passes++;
    if (Failed == 0u) {
      VPC_MC_DIFF Diff;

      memset (&Diff, 0, sizeof (Diff));
      if ((B->State.Stream == NULL) ||
          (VpcMcStreamDiff (g_vphMcfRef, g_vphMcfRefBytes, B->State.Stream, B->State.Run.StreamBytes, &Diff) == 0)) {
        if (PassDiffs == 0u) {
          if (B->State.Stream == NULL) {
            snprintf (PassWhy, sizeof (PassWhy), "%s: the pass produced no stream", B->Seg->Name);
          } else {
            VpcMcStreamText (PassWhy, sizeof (PassWhy), B->Seg->Name, &Diff);
          }
        }
        PassDiffs++;
      }
    }

    /* 停：另一路编完当前这一遍，并且坏帧的栅栏到点、核 X 的复位完成行已出现；另有遍数与时间的上限。 */
    if (Failed != 0u) {
      break;
    }
    if (Passes >= VPHMCF_PASS_MAX) {
      break;
    }
    if ((DWORD)(GetTickCount () - LoopFrom) >= VPHMCF_LOOP_MS) {
      break;
    }
    (void)VpkWinRead (&A->App);
    DoneSeen = (VphMcfFind (&Log, DoneHead, "", 0) != NULL) ? 1 : 0;
    if ((A->App.FenceCpu != NULL) && (*A->App.FenceCpu >= A->App.FenceValue)) {
      if ((DoneSeen == 0) && (BadRefused == 0)) {
        BadRefused = VphMcfRefusedNow (&A->App, &Log, X, FaultHead, &Before);
      }
      if ((DoneSeen != 0) ||
          (VphFaultWaitKind (VPH_FAULT_BADADDR, BadRefused) == VPH_FAULT_WAIT_NONE)) {
        break;
      }
    }
    /* 下一遍：从准备好的第 0 帧再来，序列状态由每帧的 Before 装回，码流从头累计。 */
    B->State.Run.StreamBytes = 0u;
    B->Sent = 0u;
    Pass++;
  }

  /* 坏帧的完成一半：只等栅栏、取结果，不做库的判定（坏帧按失败收尾）。提交是否被受理与完成一半的结果分开记：
     提交失败才把 BadSubmitted 置 0；完成一半失败时由栅栏超时或结果取不到各自的原因写出。 */
  BadStep = &A->Frames[0].Step;
  VphMcfName (Name, sizeof (Name), Run, "bad");
  if (BadOk != 0) {
    if (VphSubmitFinish (&A->App, Name, NULL, 0, BadStep, &Res, &Fence, Why, sizeof (Why)) != 0) {
      Info ("mcorefault %s: bad fence %u: verdict %u, ReadOk %u, 0x02C 0x%08X, 0x4000 %u byte(s), 0x402C 0x%08X", Tag,
            Fence, Res.Verdict, Res.ReadOk, Res.Status, Res.BsBytes, Res.BsPtr);
      BadFinishOk = 1;
    } else {
      BadFinishOk = 0;
    }
  } else {
    BadFinishOk = 0;
  }

  (void)VpkWinRead (&A->App);
  if (BadRefused == 0) {
    BadRefused = VphMcfRefusedNow (&A->App, &Log, X, FaultHead, &Before);
  }
  if ((VphFaultWaitKind (VPH_FAULT_BADADDR, BadRefused) != VPH_FAULT_WAIT_NONE) &&
      (VphMcfFind (&Log, EngineHead, ") done: ", 0) == NULL)) {
    /*
     * 复位完成行可能在等坏帧的栅栏期间才写出：用窗口读循环等它。窗口读把新日志同时接进本步的窗口，覆盖字节数
     * 累加进 Wrapped，环在本步之内被覆盖时 bad 与 overlap 自然记 SKIP；只读整次运行汇总的 VphWaitStep 会把这段
     * 日志留在窗口之外，既读不到行也不累加 Wrapped。
     */
    const char *Hit;
    DWORD       Deadline = GetTickCount () + VPHMCF_WAIT_MS;

    for (;;) {
      Sleep (VPK_POLL_MS);
      (void)VpkWinRead (&A->App);
      Hit = VphMcfFind (&Log, EngineHead, ") done: ", 0);
      if (Hit != NULL) {
        Info ("mcorefault %s: log: %s", Tag, VpkOneLine (Hit));
        break;
      }
      if ((long)(Deadline - GetTickCount ()) <= 0) {
        break;
      }
    }
  } else if ((BadRefused != 0) && (VphMcfFind (&Log, EngineHead, ") done: ", 0) == NULL)) {
    Info ("mcorefault %s: the bad frame was refused at the submit check (reason 12, RKG_VID_REJ_IOVA_MAP), so the bad "
          "core did not execute it and no engine reset follows; the %u ms reset-done wait is skipped", Tag, VPHMCF_WAIT_MS);
  }
  HaveAfter = VpkVideoState (&A->App, &After, &Nt, &Status);

  /* 本次运行的日志：坏帧的页错误行与复位完成行取自本步的窗口，另一个核的两类行取自整次运行段，复位两行的时刻取自
     本步的窗口。 */
  {
    const char *Hit = VphMcfFind (&Log, StartHead, "", 0);

    StartSeen = 0;
    DoneSeen  = 0;
    ResetUs   = 0u;
    if (Hit != NULL) {
      const char *HitD;

      StartSeen = 1;
      HitD = VpcLineFind (Hit, DoneHead, "", NULL, 0);
      if (HitD != NULL) {
        uint64_t T0 = 0u;
        uint64_t T1 = 0u;

        DoneSeen = 1;
        if ((VpcMcStampUs (Hit, &T0) != 0) && (VpcMcStampUs (HitD, &T1) != 0) && (T1 >= T0)) {
          ResetUs = T1 - T0;
        }
      }
    }
  }

  /*
   * 判 bad 之前先按两个编码核的页错误计数增量判坏帧实际落在哪个核。落错时这一次运行的五项都不判（返回
   * TRY_LATE 交给调用方写 SKIP 并重试）：日志与计数判的都是"落在预期的核上"的坏帧，落错时它们只会把落错
   * 写成孤立的原因。判不出（两个核都报了或都没报）时正常走四项判定，由 isolation 与 bad 写出原因。
   */
  if ((HaveBefore != 0) && (HaveAfter != 0)) {
    uint32_t Land = VpcMcfLanding (VpcMcDelta (After.EncFault, Before.EncFault),
                                   VpcMcDelta (After.Ve1Fault, Before.Ve1Fault), X, LandedOut);

    if (Land == VPC_MCF_LAND_WRONG) {
      uint32_t BadFaultLine = (VphMcfFind (&Log, FaultHead, "", 1) != NULL) ? 1u : 0u;
      uint32_t BadRefuseLine = (VphMcfFind (&Log, "refused: ", "has no mapping in the process's", 1) != NULL) ? 1u : 0u;
      int      ResetDone = (VphMcfFind (&Log, EngineHead, ") done: ", 0) != NULL) ? 1 : 0;

      if (RefusedOut != NULL) {
        *RefusedOut = ((ResetDone == 0) &&
                       (VpcMcFaultRefused (BadRefuseLine, BadFaultLine,
                                           (X == 0u) ? Before.EncReject : Before.Ve1Reject,
                                           (X == 0u) ? After.EncReject : After.Ve1Reject,
                                           (X == 0u) ? Before.EncFault : Before.Ve1Fault,
                                           (X == 0u) ? After.EncFault : After.Ve1Fault,
                                           (X == 0u) ? Before.EncTimeout : Before.Ve1Timeout,
                                           (X == 0u) ? After.EncTimeout : After.Ve1Timeout) != 0)) ? 1 : 0;
      }
      VphMcCtxClose (A);
      VphMcCtxClose (B);
      Info ("mcorefault %s: the bad frame ran on core %u, wanted core %u", Tag, *LandedOut, X);
      return VPHMCF_TRY_LATE;
    }
  }

  In.Core             = X;
  In.BadSubmitted     = (BadOk != 0) ? 1u : 0u;
  In.SubmitText       = VpkNtStr (BadStep->SubmitNt);
  In.BadFenceOk       = BadStep->FenceOk;
  In.TimeoutMs        = (uint32_t)A->App.TimeoutMs;
  In.BadFinishOk      = BadFinishOk;
  In.BadFinishText    = Why;
  In.BadDone          = ((Res.ReadOk != 0u) && (Res.Verdict == RKGPU_VID_ENC_RD_DONE)) ? 1u : 0u;
  In.BadVerdict       = Res.Verdict;
  In.BadFaultLine     = (VphMcfFind (&Log, FaultHead, "", 1) != NULL) ? 1u : 0u;
  In.BadResetDoneLine = (VphMcfFind (&Log, EngineHead, ") done: ", 0) != NULL) ? 1u : 0u;
  In.BadRefuseLine    = (VphMcfFind (&Log, "refused: ", "has no mapping in the process's", 1) != NULL) ? 1u : 0u;
  In.OtherFrames      = Attempts;
  In.OtherFailedFrames = Failed;
  In.OtherFirstWhy    = FirstWhy;
  In.OtherPassDiffs   = PassDiffs;
  In.OtherPassWhy     = PassWhy;
  In.OtherDeviceLost  = (DeviceLost != 0) ? 1u : 0u;
  OtherFaultLines     = VphMcfRunCount (&Log, OtherFaultHead, "", 0);
  OtherResetLines     = VphMcfRunCount (&Log, OtherResetHead, "", 0);
  In.OtherFaultLines  = OtherFaultLines;
  In.OtherResetLines  = OtherResetLines;
  In.OverlapFrames    = Overlaps;
  In.ResetStartLine   = (uint32_t)StartSeen;
  In.ResetDoneLine    = (uint32_t)DoneSeen;
  In.ResetUs          = ResetUs;
  In.OtherMinUs       = (MinUs == (uint64_t)-1) ? 0u : MinUs;
  if ((HaveBefore != 0) && (HaveAfter != 0)) {
    In.BeforeFault[0] = Before.EncFault;
    In.AfterFault[0]  = After.EncFault;
    In.BeforeReset[0] = Before.EncReset;
    In.AfterReset[0]  = After.EncReset;
    In.BeforeFail[0]  = Before.EncFail;
    In.AfterFail[0]   = After.EncFail;
    In.BeforeTimeout[0] = Before.EncTimeout;
    In.AfterTimeout[0]  = After.EncTimeout;
    In.BeforeReject[0] = Before.EncReject;
    In.AfterReject[0]  = After.EncReject;
    In.BeforeFault[1] = Before.Ve1Fault;
    In.AfterFault[1]  = After.Ve1Fault;
    In.BeforeReset[1] = Before.Ve1Reset;
    In.AfterReset[1]  = After.Ve1Reset;
    In.BeforeFail[1]  = Before.Ve1Fail;
    In.AfterFail[1]   = After.Ve1Fail;
    In.BeforeTimeout[1] = Before.Ve1Timeout;
    In.AfterTimeout[1]  = After.Ve1Timeout;
    In.BeforeReject[1] = Before.Ve1Reject;
    In.AfterReject[1]  = After.Ve1Reject;
  }

  VpcMcFaultVerdict (&In, &V);
  /* 本步的日志环被覆盖时，两项的 FAIL 改记 SKIP：期望的行可能在被覆盖的那一段里。 */
  if (A->App.Win.Wrapped != 0u) {
    VpkMcFaultWrapped (&V, X);
  }
  if ((HaveBefore == 0) || (HaveAfter == 0)) {
    snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE could not be read %s: nt=%s status 0x%08lX",
              (HaveBefore == 0) ? "before this run" : "after this run", VpkNtStr (Nt), (unsigned long)(ULONG)Status);
    VpcMcFaultItem (&V, VPC_MCF_ITEM_ISOLATION, VPC_MCF_FAIL, Why);
  }

  VphMcfName (Name, sizeof (Name), Run, "bad");
  VphMcfItem (Name, V.Result[VPC_MCF_ITEM_BAD], V.Why[VPC_MCF_ITEM_BAD]);
  VphMcfName (Name, sizeof (Name), Run, "other");
  VphMcfItem (Name, V.Result[VPC_MCF_ITEM_OTHER], V.Why[VPC_MCF_ITEM_OTHER]);
  VphMcfName (Name, sizeof (Name), Run, "isolation");
  VphMcfItem (Name, V.Result[VPC_MCF_ITEM_ISOLATION], V.Why[VPC_MCF_ITEM_ISOLATION]);
  VphMcfName (Name, sizeof (Name), Run, "overlap");
  VphMcfItem (Name, V.Result[VPC_MCF_ITEM_OVERLAP], V.Why[VPC_MCF_ITEM_OVERLAP]);

  Info ("mcorefault %s: the second context encoded %u frame(s) in %u pass(es); %u of them lie inside the reset of core "
        "%u; the shortest frame %llu us, the reset %llu us", Tag, Attempts, Passes, Overlaps, X,
        (unsigned long long)((MinUs == (uint64_t)-1) ? 0u : MinUs), (unsigned long long)ResetUs);
  if ((HaveBefore != 0) && (HaveAfter != 0)) {
    Info ("mcorefault %s: EncMcOrderHeld +%u, EncMcOrderHeldMax %u, EncMcPairStart +%u (recorded only)", Tag,
          VpcMcDelta (After.EncMcOrderHeld, Before.EncMcOrderHeld), After.EncMcOrderHeldMax,
          VpcMcDelta (After.EncMcPairStart, Before.EncMcPairStart));
  }

  /* 拆这一轮的两个上下文（A 的设备在坏帧之后被系统置为出错，由下一次尝试或恢复运行重建）。 */
  VphMcCtxClose (A);
  VphMcCtxClose (B);
  return VPHMCF_TRY_OK;
}

/*
 * 一次故障运行（venc0 或 venc1）。坏帧实际落在哪个核由 VphMcfAttempt 按页错误计数的增量判：落错时这一次
 * 运行的五项各写一行 SKIP、原因写出实际与预期的核，等实际落核的复位完成行出现之后重做这一次运行，最多
 * 3 次（A 的设备与两个上下文在重做的入口重建，做法与恢复运行重建 A 的设备相同）；3 次都落错时五项各写
 * 一行 FAIL，原因同上加 "after 3 tries"，不再重做。落在预期的核上时四项照判，之后做恢复运行。
 */
static void
VphMcfRun (uint32_t Run, const VPC_PLAN_SEGMENT *Segs)
{
  uint32_t X = Run - 1u;
  uint32_t Try;

  for (Try = 1u; ; Try++) {
    uint32_t Landed = 0u;
    char     Why[VPHMCF_WHY];
    int      Refused = 0;
    int      R = VphMcfAttempt (Run, Segs, &Landed, &Refused);

    if (R == VPHMCF_TRY_OK) {
      VphMcfRecovery (Run, Segs);
      return;
    }
    if (R != VPHMCF_TRY_LATE) {
      return;
    }
    if (Try < VPHMCF_MAX_TRIES) {
      char        DoneHead[64];
      const char *Hit = NULL;

      snprintf (Why, sizeof (Why), "the bad frame ran on core %u, wanted core %u", Landed, X);
      Info ("mcorefault %s: try %u: %s; this try's five items are skipped and the run is redone", VphMcfTag (Run),
            Try, Why);
      VphMcfSkipRun (Run, Why);
      /* 重做之前等实际落核的复位完成：复位还在进行时下一次提交的分派不受控。行没有出现时照样重做，
         由落核判定再写一次实际落核。坏帧在提交入口被拒收时没有复位，跳过这一等待。 */
      VphMcfHead (Landed, " reset done: ", DoneHead, sizeof (DoneHead));
      if (VphFaultWaitKind (VPH_FAULT_BADADDR, Refused) != VPH_FAULT_WAIT_NONE) {
        if (VphWaitStep (&g_vphMcfA.App, DoneHead, "", 0, VPHMCF_WAIT_MS, &Hit) == 0) {
          Info ("mcorefault %s: no \"%s\" line appeared within %u ms; the run is redone anyway", VphMcfTag (Run),
                DoneHead, VPHMCF_WAIT_MS);
        }
      } else {
        Info ("mcorefault %s: the bad frame was refused at the submit check, so no reset follows; the retry does not "
              "wait for \"%s\"", VphMcfTag (Run), DoneHead);
      }
      continue;
    }
    snprintf (Why, sizeof (Why), "the bad frame ran on core %u, wanted core %u after 3 tries", Landed, X);
    Info ("mcorefault %s: %s", VphMcfTag (Run), Why);
    VphMcfFailRun (Run, Why);
    return;
  }
}

/*
 * 一整组 -mcorefault：前置判定同两核组；在 A 上把另一个上下文的段（high_1920x1080）单独编一遍作参照，再建第二台
 * 设备，两次故障运行。参照不通过时两次运行的五项各写一行 SKIP 并写原因。
 */
static void
VpRunMcoreFault (const char *LuidArg, DWORD TimeoutMs)
{
  VPK_APP          *A;
  VPK_APP          *B;
  VPC_PLAN_SEGMENT  Segs[VPC_SEG_MAX];
  rkgpu_video_state St;
  NTSTATUS          Nt = 0;
  int32_t           Status = 0;
  char              Why[VPHMCF_WHY];
  char              LuidB[64];
  uint8_t          *Stream;
  size_t            Bytes;
  uint32_t          Count;
  uint32_t          Pre;
  uint32_t          R;

  free (g_vphMcfA.State.Stream);
  memset (&g_vphMcfA, 0, sizeof (g_vphMcfA));
  g_vphMcfOther = NULL;
  g_vphMcfADeviceFaulted = 0;
  free (g_vphMcfRef);
  g_vphMcfRef      = NULL;
  g_vphMcfRefBytes = 0u;
  A = &g_vphMcfA.App;
  A->TimeoutMs = TimeoutMs;
  snprintf (A->PidTag, sizeof (A->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());

  Count = VpcSegmentPlan (Segs, VPC_SEG_MAX);
  if (Count == 0u) {
    Test ("mcorefault", 0, "the segment plan could not be built");
    return;
  }
  if (VpkUp (A, LuidArg, Why, sizeof (Why)) == 0) {
    Info ("mcorefault: the device side is not available: %s", Why);
    VphMcfSkipAll (Why);
    VpkAdapterClose (A);
    return;
  }
  if (VpkVideoState (A, &St, &Nt, &Status) == 0) {
    snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE could not be read: nt=%s status 0x%08lX (it is a public "
              "read-only code, so this is not an elevation problem)", VpkNtStr (Nt), (unsigned long)(ULONG)Status);
    Test ("mcorefault", 0, Why);
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }
  Info ("mcorefault: VIDEO_STATE version %u (%u bytes), EncNode %u, Ve1Node %u", St.Version, St.Size, St.EncNode,
        St.Ve1Node);
  Pre = VpcMcPrecheck (St.Size, St.Version, St.EncNode, St.Ve1Node, Why, sizeof (Why));
  if (Pre == VPC_MC_SKIP) {
    Skip ("mcorefault", Why);
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }
  if (Pre == VPC_MC_FAIL) {
    Test ("mcorefault", 0, Why);
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }

  /* 参照：另一个上下文的段在 A 上单独编一遍（单个上下文，全部在编码核 0 上），判据与 -h264e 的整段一项相同。 */
  Stream = NULL;
  Bytes  = 0u;
  if (VphEncodeOnce (A, &Segs[VPHMCF_SEG_OTHER], g_vphMcfA.Layout, 1, &g_vphMcfA.State, &Stream, &Bytes, Why,
                     sizeof (Why)) == 0) {
    /* 参照那一项已经写成 FAIL；两次运行的五项各写一行 SKIP，整组仍是十一项。 */
    Test ("mcorefault-ref", 0, Why);
    VphMcfSkipRun (1u, "the reference of high_1920x1080 was not produced");
    VphMcfSkipRun (2u, "the reference of high_1920x1080 was not produced");
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }
  Test ("mcorefault-ref", 1, "");
  Info ("mcorefault: the reference of %s is %llu byte(s) in %u frame(s)", Segs[VPHMCF_SEG_OTHER].Name,
        (unsigned long long)Bytes, Segs[VPHMCF_SEG_OTHER].FrameCount);
  g_vphMcfRef      = Stream;
  g_vphMcfRefBytes = Bytes;

  /* 第二台设备与 A 在同一个适配器上（同一个 LUID）。 */
  g_vphMcfOther = (VPHMC_CTX *)calloc (1u, sizeof (*g_vphMcfOther));
  if (g_vphMcfOther == NULL) {
    VphMcfSkipRun (1u, "out of memory for the context of the second device");
    VphMcfSkipRun (2u, "out of memory for the context of the second device");
    free (g_vphMcfRef);
    g_vphMcfRef      = NULL;
    g_vphMcfRefBytes = 0u;
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }
  B = &g_vphMcfOther->App;
  memset (B, 0, sizeof (*B));
  B->TimeoutMs = TimeoutMs;
  snprintf (B->PidTag, sizeof (B->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());
  snprintf (LuidB, sizeof (LuidB), "%s", VpkLuidStr (A->Luid));
  if (VpkUp (B, LuidB, Why, sizeof (Why)) == 0) {
    Info ("mcorefault: the second device on the same adapter is not available: %s", Why);
    VphMcfSkipRun (1u, Why);
    VphMcfSkipRun (2u, Why);
    free (g_vphMcfOther);
    g_vphMcfOther = NULL;
    free (g_vphMcfRef);
    g_vphMcfRef      = NULL;
    g_vphMcfRefBytes = 0u;
    VpkDown (A);
    VpkAdapterClose (A);
    return;
  }

  for (R = 1u; R <= VPHMCF_RUNS; R++) {
    VphMcfRun (R, Segs);
  }

  free (g_vphMcfRef);
  g_vphMcfRef      = NULL;
  g_vphMcfRefBytes = 0u;
  VpkDown (B);
  VpkAdapterClose (B);
  free (g_vphMcfOther);
  g_vphMcfOther = NULL;
  VpkDown (A);
  VpkAdapterClose (A);
}

#endif /* VENCPROBE_MCORE_H */
