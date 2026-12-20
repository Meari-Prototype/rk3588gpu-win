/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_rc.h：编码探针的码率组（-rc）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 用途：与 -h264e 或 -h265e 一起用，按 vencprobe_core.h 的五种码率配置各编一段 270 帧（1920×1080、30 帧/秒、
 * 3 个码率窗口；GOP 60：每 60 帧一个 IDR、其余 P；源图样 C，每帧的亮度噪声帧间预测去不掉）。每帧先向码率
 * 控制要这一帧的决定（venc_rc_frame_start 得帧 QP、宏块 QP 的上下限与目标位数），编码入参带这份决定（H.264
 * 是 VENC_H264_ENCODE.Rc、HEVC 是 VENC_H265_ENCODE.Rc，库按它写码率段并取帧 QP）；作业与库的判定通过之后
 * 把本帧的读数换成码率结果的入参（venc_h264_rc_result / venc_h265_rc_result 填实际位数、QP 和与块数），再
 * 提交进状态（venc_rc_frame_end）。编完打印逐帧行、累计行与最后一个码率窗口的一行，并按 core 的四个判据判
 * 一样 TEST 行。HEVC 平均 QP 判据的块数由探针按编码尺寸里的 8×8 块数自算，库给的块数只写在逐帧行里。
 *
 * 约束：本文件是 vencprobe.c 的一部分（由它在 vencprobe_h265.h 之后包含，那里已定义两种格式的分配、提交、
 * 护栏页与结果环的辅助函数），不单独编译。复用与格式无关的辅助函数且不改它们的签名与行为，H.264 一支的固定
 * QP 路径因此逐字节不变：码率组只编、不存盘、不解码（码流的可解性由固定 QP 的两组与 -verify 证明）。
 *
 * 与固定 QP 各组的差别只有三处：每帧的入参多一个码率决定；帧 QP 由码率控制给（段表的 QP 在填库的入参之前
 * 被它替换）；段末不接整段码流、不做两遍比对。一帧失败时整份配置判 FAIL（写帧号与第一处不符），余下的帧
 * 不再编：码率控制要逐帧推进状态，缺一帧之后的读数没有意义。
 *
 * 输出行的格式见 docs/video/testing/vencprobe/reference.md 的 -rc 一节；每项的含义见同目录的 testing.md。
 */

#ifndef VENCPROBE_RC_H
#define VENCPROBE_RC_H

#include "venc_rc.h"

/* 模式与帧类型的编号与库的枚举同值：两边不一致时这里编不过。 */
_Static_assert (VPC_RC_MODE_CBR == VENC_RC_MODE_CBR, "VPC_RC_MODE_CBR is VENC_RC_MODE_CBR");
_Static_assert (VPC_RC_MODE_PEAK_VBR == VENC_RC_MODE_PEAK_VBR, "VPC_RC_MODE_PEAK_VBR is VENC_RC_MODE_PEAK_VBR");
_Static_assert (VPC_RC_MODE_LOW_DELAY_VBR == VENC_RC_MODE_LOW_DELAY_VBR,
                "VPC_RC_MODE_LOW_DELAY_VBR is VENC_RC_MODE_LOW_DELAY_VBR");
_Static_assert (VPC_PLAN_IDR == VENC_RC_FRAME_I, "VPC_PLAN_IDR is VENC_RC_FRAME_I");
_Static_assert (VPC_PLAN_P == VENC_RC_FRAME_P, "VPC_PLAN_P is VENC_RC_FRAME_P");

/* 码率控制的状态（约 8.3 KiB）与两种编码共用的读数、判定与输出行缓冲：放静态区，不放栈上。
   Enable 记录哪一个编码的状态里有本组初始化过的码率状态（两种编码的配置依次运行，同一时刻只用一个）。 */
static VENC_RC_STATE g_vprcState;
static VPC_RC_FRAME_READING g_vprcReadings[VPC_RC_FRAMES];

/*
 * 一份配置换成库的配置：字段取 core 的缺省常量（venc_rc_test.c 的 cfg_default）与配置表的四项。低延迟一档
 * 的目标码率在表里是 0（低延迟一档没有平均目标）：库要求 target_bps 不小于 1 kbit/s，且低延迟的帧模型用它作 VBR
 * 修正的基准（venc_rc_ratio_vbr 的 Tb），所以这一项填峰值，其余按配置表。帧率取 30/1、GOP 60、起始 QP 自动。
 */
static void
VprcCfgFill (const VPC_RC_CONFIG *Cfg, VENC_RC_CFG *Rc)
{
  memset (Rc, 0, sizeof (*Rc));
  Rc->Mode      = Cfg->Mode;
  Rc->TargetBps = (Cfg->TargetBps != 0u) ? Cfg->TargetBps : Cfg->PeakBps;
  Rc->PeakBps   = Cfg->PeakBps;
  Rc->FpsNum    = VPC_RC_FPS_NUM;
  Rc->FpsDen    = VPC_RC_FPS_DEN;
  Rc->GopLen    = VPC_RC_GOP_LEN;
  Rc->QpInit    = VENC_RC_QP_AUTO;
  Rc->QpMinI    = VPC_RC_QP_MIN;
  Rc->QpMaxI    = VPC_RC_QP_MAX;
  Rc->QpMinP    = VPC_RC_QP_MIN;
  Rc->QpMaxP    = VPC_RC_QP_MAX;
  Rc->QpDeltaIp = VPC_RC_QP_DELTA_IP;
  Rc->BufferMs  = Cfg->BufferMs;
  Rc->Width     = VPC_RC_WIDTH;
  Rc->Height    = VPC_RC_HEIGHT;
}

/* 一份配置的 TEST 行与跳过的名字：rc_<h264|h265>_<配置>。 */
static void
VprcTestName (char *Dst, size_t Cap, const char *Codec, const char *CfgName)
{
  snprintf (Dst, Cap, "rc_%s_%s", Codec, CfgName);
}

/*
 * 先核配置：库拒绝时这一份配置一项 FAIL、原因写原因码名与字段（配置表与库的取值范围不一致时据此定位）。
 * 返回 1 = 库接受，Rc 是交给 venc_rc_init 的配置。
 */
static int
VprcCfgCheck (const char *Codec, const VPC_RC_CONFIG *Cfg, VENC_RC_CFG *Rc)
{
  VENC_RC_ERROR Err;
  char          Name[96];
  char          Why[256];
  uint32_t      Code;

  VprcCfgFill (Cfg, Rc);
  Code = venc_rc_check_config (Rc, &Err);
  if (Code == VENC_RC_OK) {
    return 1;
  }
  VprcTestName (Name, sizeof (Name), Codec, Cfg->Name);
  snprintf (Why, sizeof (Why), "the rate control refused the configuration: %s = %llu (%s)",
            (Err.Field != NULL) ? Err.Field : "?", (unsigned long long)Err.Value, venc_rc_reason_name (Code));
  Test (Name, 0, Why);
  return 0;
}

/* 一份配置编完之后的累计行与 TEST 行：判据的次序见 VpcRcJudge，累计行写出读数与顶到上下限的帧数。 */
static void
VprcReport (const char *Codec, const VPC_RC_CONFIG *Cfg, const VPC_RC_FRAME_READING *Readings, uint32_t Count)
{
  VPC_RC_JUDGE  Jud;
  VPC_RC_WINDOW Win;
  char          Name[96];
  char          Why[640];
  char          Line[512];

  VprcTestName (Name, sizeof (Name), Codec, Cfg->Name);
  Why[0] = '\0';
  VpcRcJudge (Cfg, Readings, Count, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why, sizeof (Why));
  VpcRcTotalLine (Line, sizeof (Line), Codec, Cfg->Name, Cfg, &Jud.Total, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN);
  Info ("%s", Line);
  VpcRcLastWindow (Readings, Count, VpcRcRefBps (Cfg), VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Win);
  VpcRcWindowLine (Line, sizeof (Line), Codec, Cfg->Name, &Win);
  Info ("%s", Line);
  Test (Name, (Jud.Code == VPC_RC_JUDGE_OK) ? 1 : 0, Why);
}

/* 本帧之后码率控制的状态要不要重来：一份配置编完（或中途失败）之后下一份从 venc_rc_init 重新开始。 */
static void
VprcStateReset (void)
{
  memset (&g_vprcState, 0, sizeof (g_vprcState));
}

/* ---------------------------------------------------------------------------------------------------------------- */
/* ---- H.264 一支的码率循环 --------------------------------------------------------------------------------------- */

/*
 * 编一帧（H.264）：帧开始 → 填源图样与库的入参（带这一帧的码率决定）→ 出写表 → 提交 → 护栏 → 库判定 →
 * 结果换成码率的入参 → 帧结束 → 记读数与逐帧行。返回 1 = 这一帧通过；失败时 Why 写第一处不符。
 */
static int
VprcH264Frame (VPK_APP *A, VPC_PLAN_SEGMENT *Seg, uint32_t Index, const char *CfgName, const VPH_PLACES *P,
               VENC_H264_LAYOUT *Layout, VPH_STATE *S, VENC_RC_FRAME *RcFrame, VPC_RC_FRAME_READING *R, char *Why,
               size_t Cap)
{
  VENC_H264_ENCODE       Enc;
  VENC_H264_BUILD_ERROR  BErr;
  VENC_H264_FINISH_ERROR FErr;
  VENC_H264_STATUS       St;
  VENC_RC_RESULT         RcRes;
  VENC_RC_ERROR          RcErr;
  rkgpu_video_enc_result Res;
  uint32_t               Fence = 0u;
  uint32_t               Code;
  uint32_t               Total;
  char                   Name[96];
  char                   Line[512];

  Code = venc_rc_frame_start (&g_vprcState,
                              (Seg->Frame[Index].FrameType == VPC_PLAN_IDR) ? VENC_RC_FRAME_I : VENC_RC_FRAME_P,
                              RcFrame, &RcErr);
  if (Code != VENC_RC_OK) {
    snprintf (Why, Cap, "frame %u: the rate control refused the frame: %s = %llu (%s)", Index,
              (RcErr.Field != NULL) ? RcErr.Field : "?", (unsigned long long)RcErr.Value,
              venc_rc_reason_name (Code));
    return 0;
  }

  /* 帧 QP 由码率控制给：写进段表，段表与库的入参因此一致（库在 Rc 非空时取 Rc->Qp，不看 In->Qp）。 */
  Seg->Frame[Index].Qp = RcFrame->Qp;
  if (P->SrcCpu != NULL) {
    VpcFillFrame (Seg->Pattern, Seg->Frame[Index].Width, Seg->Frame[Index].Height, Index, P->SrcCpu, Layout->StrideY,
                  P->SrcCpu + (size_t)Layout->ChromaStart, Layout->StrideY);
  }
  VphEncFill (Seg, &Seg->Frame[Index], P, Layout, S, A->ResvStart, A->ResvSize, &Enc);
  Enc.Rc = RcFrame;
  if (venc_h264_build (&Enc, &S->Out, &BErr) != VENC_H264_BUILD_OK) {
    snprintf (Why, Cap, "frame %u: the library refused the write table: %s = %u (%s, inner %u, register 0x%X)", Index,
              (BErr.Field != NULL) ? BErr.Field : "?", BErr.Value, venc_h264_build_reason_name (BErr.Code),
              BErr.Inner, BErr.Detail);
    return 0;
  }
  memcpy (&g_vphSp, &S->Priv, sizeof (g_vphSp));

  snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, Index);
  if (VphSubmit (A, Name, NULL, &Res, &Fence, Why, Cap) == 0) {
    return 0;
  }
  if (VphGuardsCheck (P, Name, Why, Cap) == 0) {
    return 0;
  }
  if (Res.ReadOk == 0u) {
    snprintf (Why, Cap, "frame %u (fence %u): the result says ReadOk 0, so the driver read no state register; the "
              "verdict %u with 0x02C = 0x%08X and 0x4000 = %u cannot be judged", Index, Fence, Res.Verdict, Res.Status,
              Res.BsBytes);
    return 0;
  }

  St.Status      = Res.Status;
  St.StreamBytes = Res.BsBytes;
  St.WritePtr    = Res.BsPtr;
  St.StreamCap   = P->StreamCap;
  if (venc_h264_finish (&St, &S->Out, &S->Seq, &FErr) != VENC_H264_FINISH_OK) {
    snprintf (Why, Cap, "frame %u (fence %u): the library rejected the job: %s = 0x%X (%s, error bits 0x%X, limit %u; "
              "0x02C = 0x%08X, 0x4000 = %u, 0x402C = 0x%08X)", Index, Fence, (FErr.Field != NULL) ? FErr.Field : "?",
              FErr.Value, venc_h264_finish_reason_name (FErr.Code), FErr.Bits, FErr.Limit, Res.Status, Res.BsBytes,
              Res.BsPtr);
    return 0;
  }
  if (venc_h264_rc_result (&S->Out, &S->Ps, Res.QpSum, &RcRes, &FErr) != VENC_H264_FINISH_OK) {
    snprintf (Why, Cap, "frame %u: the library could not make the rate result: %s = 0x%X (%s)", Index,
              (FErr.Field != NULL) ? FErr.Field : "?", FErr.Value, venc_h264_finish_reason_name (FErr.Code));
    return 0;
  }

  Total = S->Out.FrameBytes;
  R->FrameType  = Seg->Frame[Index].FrameType;
  R->Qp         = RcFrame->Qp;
  R->QpMin      = RcFrame->QpMin;
  R->QpMax      = RcFrame->QpMax;
  R->QpSum      = RcRes.QpSum;
  R->Blocks     = RcRes.QpBlocks;
  R->LibBlocks  = RcRes.QpBlocks;
  R->TargetBits = (RcFrame->TargetBits > 0) ? (uint64_t)RcFrame->TargetBits : 0u;
  R->Bits       = (uint64_t)Total * 8u;
  VpcRcFrameLine (Line, sizeof (Line), "h264", CfgName, Index, R);
  Info ("%s", Line);

  /* 判定通过的帧才推进码率状态：作业失败要重编同一帧时不调 frame_end（见 venc_rc.h 的文件头）。 */
  Code = venc_rc_frame_end (&g_vprcState, RcFrame, &RcRes, &RcErr);
  if (Code != VENC_RC_OK) {
    snprintf (Why, Cap, "frame %u: the rate control refused the result: %s = %llu (%s)", Index,
              (RcErr.Field != NULL) ? RcErr.Field : "?", (unsigned long long)RcErr.Value,
              venc_rc_reason_name (Code));
    return 0;
  }
  return 1;
}

/*
 * 按一条配置编整段（H.264）：建这一段的七块缓冲，逐帧调 VprcH264Frame，拆缓冲。返回 1 = 每帧都通过；
 * Readings 由调用方给（VPC_RC_FRAMES 项），只在返回 1 时填满。
 */
static int
VprcH264Run (VPK_APP *A, VPC_PLAN_SEGMENT *Seg, const VPC_RC_CONFIG *Cfg, const VENC_RC_CFG *Rc, VPH_STATE *S,
             VPC_RC_FRAME_READING *Readings, char *Why, size_t Cap)
{
  VENC_H264_LAYOUT Layout[VPC_SEG_MAX_FRAMES];
  VENC_RC_FRAME    RcFrame;
  VPH_BLOCKS       Blk;
  VPH_PLACES       P;
  VENC_RC_ERROR    RcErr;
  const char      *CfgName = Cfg->Name;
  uint32_t         Code;
  uint32_t         I;

  memset (&Blk, 0, sizeof (Blk));
  if (VphSegLayouts (Seg, Layout, Why, Cap) == 0) {
    return 0;
  }
  VphSegSizes (Seg, Layout, &Blk);
  if (VphBlocksUp (A, Seg, &Blk, Why, Cap) == 0) {
    VphBlocksDown (A, &Blk);
    return 0;
  }
  VphPlacesGpu (&Blk, &P);

  memset (&S->Seq, 0, sizeof (S->Seq));
  Code = venc_rc_init (Rc, &g_vprcState, &RcErr);
  if (Code != VENC_RC_OK) {
    snprintf (Why, Cap, "the rate control refused the configuration at init: %s = %llu (%s)",
              (RcErr.Field != NULL) ? RcErr.Field : "?", (unsigned long long)RcErr.Value,
              venc_rc_reason_name (Code));
    VphBlocksDown (A, &Blk);
    return 0;
  }
  memset (Readings, 0, sizeof (VPC_RC_FRAME_READING) * VPC_RC_FRAMES);
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (VprcH264Frame (A, Seg, I, CfgName, &P, &Layout[I], S, &RcFrame, &Readings[I], Why, Cap) == 0) {
      VphBlocksDown (A, &Blk);
      return 0;
    }
  }
  VphBlocksDown (A, &Blk);
  return 1;
}

/* 一整份配置（H.264）：核配置 → 编 → 累计行与 TEST 行。A 的设备与上下文由调用方建。 */
static void
VprcH264Config (VPK_APP *A, VPC_PLAN_SEGMENT *Seg, const VPC_RC_CONFIG *Cfg)
{
  VENC_RC_CFG Rc;
  char        Why[640];
  char        Name[96];

  if (VprcCfgCheck ("h264", Cfg, &Rc) == 0) {
    return;
  }
  Why[0] = '\0';
  if (VprcH264Run (A, Seg, Cfg, &Rc, &g_vphState, g_vprcReadings, Why, sizeof (Why)) == 0) {
    VprcTestName (Name, sizeof (Name), "h264", Cfg->Name);
    Test (Name, 0, Why);
    return;
  }
  VprcReport ("h264", Cfg, g_vprcReadings, Seg->FrameCount);
}

/* 一整组 -rc 的 H.264 一支：适配器 → 编码节点 → 设备与上下文 → 选中的配置各编一遍。没有编码节点时每一份
   选中的配置一项 SKIP 并写原因（与 -h264e 一样，原因取自 VpkUp）。 */
static void
VpRunRcH264 (const char *LuidArg, DWORD TimeoutMs, uint32_t Mask)
{
  VPK_APP         *A = &g_vphApp;
  VPC_PLAN_SEGMENT Seg;
  VPC_RC_CONFIG    Cfgs[VPC_RC_CFG_MAX];
  VPC_PLAN_FRAME   Frames[VPC_SEG_MAX_FRAMES];
  char             Why[640];
  char             Name[96];
  uint32_t         Count;
  uint32_t         I;

  memset (A, 0, sizeof (*A));
  free (g_vphState.Stream);
  memset (&g_vphState, 0, sizeof (g_vphState));
  VprcStateReset ();
  A->TimeoutMs = TimeoutMs;
  snprintf (A->PidTag, sizeof (A->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());

  Count = VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  VpcRcSegment (VPC_PROFILE_HIGH, VPC_PATTERN_C, &Seg);
  memcpy (Frames, Seg.Frame, sizeof (Frames));
  if ((Count == 0u) || (Seg.FrameCount != VPC_RC_FRAMES)) {
    Test ("rc_h264", 0, "the rate-control segment plan could not be built");
    return;
  }

  if (VpkUp (A, LuidArg, Why, sizeof (Why)) == 0) {
    Info ("rc h264: the device side is not available: %s", Why);
    for (I = 0u; I < Count; I++) {
      if ((Mask & (1u << I)) != 0u) {
        VprcTestName (Name, sizeof (Name), "h264", Cfgs[I].Name);
        Skip (Name, Why);
      }
    }
    VpkAdapterClose (A);
    return;
  }
  for (I = 0u; I < Count; I++) {
    if ((Mask & (1u << I)) == 0u) {
      continue;
    }
    memcpy (Seg.Frame, Frames, sizeof (Frames));
    VprcH264Config (A, &Seg, &Cfgs[I]);
  }
  VpkDown (A);
  VpkAdapterClose (A);
}

/* ---------------------------------------------------------------------------------------------------------------- */
/* ---- HEVC 一支的码率循环 ---------------------------------------------------------------------------------------- */

/*
 * 编一帧（HEVC）：与 H.264 一支同一串步骤，差别只在库的入口（venc_h265_build、venc_h265_finish、
 * venc_h265_rc_result，块数由库按 8×8 块数填）与多核两块同位运动矢量缓冲的护栏页。
 */
static int
VprcH265Frame (VPK_APP *A, VPC_PLAN_SEGMENT *Seg, uint32_t Index, const char *CfgName, const VPH265_BLOCKS *B,
               const VPH265_PLACES *P, const VPH_PLACES *G, VENC_H265_LAYOUT *Layout, VPH265_STATE *S,
               VENC_RC_FRAME *RcFrame, VPC_RC_FRAME_READING *R, char *Why, size_t Cap)
{
  VENC_H265_ENCODE       Enc;
  VENC_H265_BUILD_ERROR  BErr;
  VENC_H265_FINISH_ERROR FErr;
  VENC_H265_STATUS       St;
  VENC_RC_RESULT         RcRes;
  VENC_RC_ERROR          RcErr;
  VPC_H265_GEOMETRY      Geo;
  rkgpu_video_enc_result Res;
  uint32_t               Fence = 0u;
  uint32_t               Code;
  uint32_t               Total;
  char                   Name[96];
  char                   Line[512];

  Code = venc_rc_frame_start (&g_vprcState,
                              (Seg->Frame[Index].FrameType == VPC_PLAN_IDR) ? VENC_RC_FRAME_I : VENC_RC_FRAME_P,
                              RcFrame, &RcErr);
  if (Code != VENC_RC_OK) {
    snprintf (Why, Cap, "frame %u: the rate control refused the frame: %s = %llu (%s)", Index,
              (RcErr.Field != NULL) ? RcErr.Field : "?", (unsigned long long)RcErr.Value,
              venc_rc_reason_name (Code));
    return 0;
  }

  Seg->Frame[Index].Qp = RcFrame->Qp;
  if (P->SrcCpu != NULL) {
    VpcFillFrame (Seg->Pattern, Seg->Frame[Index].Width, Seg->Frame[Index].Height, Index, P->SrcCpu, Layout->StrideY,
                  P->SrcCpu + (size_t)Layout->ChromaStart, Layout->StrideY);
  }
  Vph265EncFill (Seg, &Seg->Frame[Index], P, Layout, S, A->ResvStart, A->ResvSize, RcFrame, &Enc);
  if (venc_h265_build (&Enc, &S->Out, &BErr) != VENC_H265_BUILD_OK) {
    snprintf (Why, Cap, "frame %u: the library refused the write table: %s = %u (%s, inner %u, register 0x%X)", Index,
              (BErr.Field != NULL) ? BErr.Field : "?", BErr.Value, venc_h265_build_reason_name (BErr.Code),
              BErr.Inner, BErr.Detail);
    return 0;
  }
  memcpy (&g_vphSp, &S->Priv, sizeof (g_vphSp));

  snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, Index);
  if (VphSubmit (A, Name, NULL, &Res, &Fence, Why, Cap) == 0) {
    return 0;
  }
  if (VphGuardsCheck (G, Name, Why, Cap) == 0) {
    return 0;
  }
  if (Vph265CmvGuards (B, Name, Why, Cap) == 0) {
    return 0;
  }
  if (Res.ReadOk == 0u) {
    snprintf (Why, Cap, "frame %u (fence %u): the result says ReadOk 0, so the driver read no state register; the "
              "verdict %u with 0x02C = 0x%08X and 0x4000 = %u cannot be judged", Index, Fence, Res.Verdict, Res.Status,
              Res.BsBytes);
    return 0;
  }

  St.Status      = Res.Status;
  St.StreamBytes = Res.BsBytes;
  St.WritePtr    = Res.BsPtr;
  St.StreamCap   = P->StreamCap;
  if (venc_h265_finish (&St, &S->Out, &S->Seq, &FErr) != VENC_H265_FINISH_OK) {
    snprintf (Why, Cap, "frame %u (fence %u): the library rejected the job: %s = 0x%X (%s, error bits 0x%X, limit %u; "
              "0x02C = 0x%08X, 0x4000 = %u, 0x402C = 0x%08X)", Index, Fence, (FErr.Field != NULL) ? FErr.Field : "?",
              FErr.Value, venc_h265_finish_reason_name (FErr.Code), FErr.Bits, FErr.Limit, Res.Status, Res.BsBytes,
              Res.BsPtr);
    return 0;
  }
  if (venc_h265_rc_result (&S->Out, Layout, Res.QpSum, &RcRes, &FErr) != VENC_H265_FINISH_OK) {
    snprintf (Why, Cap, "frame %u: the library could not make the rate result: %s = 0x%X (%s)", Index,
              (FErr.Field != NULL) ? FErr.Field : "?", FErr.Value, venc_h265_finish_reason_name (FErr.Code));
    return 0;
  }

  /* 判定的块数按编码尺寸里的 8×8 块自算（硬件的 QP 和只累加这些块）；库给的块数只打印，两者不同时逐帧行可见 */
  VpcH265Geometry (Seg->Frame[Index].Width, Seg->Frame[Index].Height, &Geo);
  Total = S->Out.FrameBytes;
  R->FrameType  = Seg->Frame[Index].FrameType;
  R->Qp         = RcFrame->Qp;
  R->QpMin      = RcFrame->QpMin;
  R->QpMax      = RcFrame->QpMax;
  R->QpSum      = RcRes.QpSum;
  R->Blocks     = Geo.Blocks;
  R->LibBlocks  = RcRes.QpBlocks;
  R->TargetBits = (RcFrame->TargetBits > 0) ? (uint64_t)RcFrame->TargetBits : 0u;
  R->Bits       = (uint64_t)Total * 8u;
  VpcRcFrameLine (Line, sizeof (Line), "h265", CfgName, Index, R);
  Info ("%s", Line);

  Code = venc_rc_frame_end (&g_vprcState, RcFrame, &RcRes, &RcErr);
  if (Code != VENC_RC_OK) {
    snprintf (Why, Cap, "frame %u: the rate control refused the result: %s = %llu (%s)", Index,
              (RcErr.Field != NULL) ? RcErr.Field : "?", (unsigned long long)RcErr.Value,
              venc_rc_reason_name (Code));
    return 0;
  }
  return 1;
}

/* 按一条配置编整段（HEVC）：建这一段的八块缓冲，逐帧调 VprcH265Frame，拆缓冲。 */
static int
VprcH265Run (VPK_APP *A, VPC_PLAN_SEGMENT *Seg, const VPC_RC_CONFIG *Cfg, const VENC_RC_CFG *Rc, VPH265_STATE *S,
             VPC_RC_FRAME_READING *Readings, char *Why, size_t Cap)
{
  VENC_H265_LAYOUT Layout[VPC_SEG_MAX_FRAMES];
  VENC_RC_FRAME    RcFrame;
  VPH265_BLOCKS    Blk;
  VPH265_PLACES    P;
  VPH_PLACES       G;
  VENC_RC_ERROR    RcErr;
  const char      *CfgName = Cfg->Name;
  uint32_t         Code;
  uint32_t         I;

  memset (&Blk, 0, sizeof (Blk));
  if (Vph265SegLayouts (Seg, Layout, Why, Cap) == 0) {
    return 0;
  }
  Vph265SegSizes (Seg, Layout, &Blk);
  if (Vph265BlocksUp (A, Seg, &Blk, Why, Cap) == 0) {
    Vph265BlocksDown (A, &Blk);
    return 0;
  }
  Vph265PlacesGpu (&Blk, &P, &G);

  memset (&S->Seq, 0, sizeof (S->Seq));
  Code = venc_rc_init (Rc, &g_vprcState, &RcErr);
  if (Code != VENC_RC_OK) {
    snprintf (Why, Cap, "the rate control refused the configuration at init: %s = %llu (%s)",
              (RcErr.Field != NULL) ? RcErr.Field : "?", (unsigned long long)RcErr.Value,
              venc_rc_reason_name (Code));
    Vph265BlocksDown (A, &Blk);
    return 0;
  }
  memset (Readings, 0, sizeof (VPC_RC_FRAME_READING) * VPC_RC_FRAMES);
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (VprcH265Frame (A, Seg, I, CfgName, &Blk, &P, &G, &Layout[I], S, &RcFrame, &Readings[I], Why, Cap) == 0) {
      Vph265BlocksDown (A, &Blk);
      return 0;
    }
  }
  Vph265BlocksDown (A, &Blk);
  return 1;
}

/* 一整份配置（HEVC）：核配置 → 编 → 累计行与 TEST 行。 */
static void
VprcH265Config (VPK_APP *A, VPC_PLAN_SEGMENT *Seg, const VPC_RC_CONFIG *Cfg)
{
  VENC_RC_CFG Rc;
  char        Why[640];
  char        Name[96];

  if (VprcCfgCheck ("h265", Cfg, &Rc) == 0) {
    return;
  }
  Why[0] = '\0';
  if (VprcH265Run (A, Seg, Cfg, &Rc, &g_vph265State, g_vprcReadings, Why, sizeof (Why)) == 0) {
    VprcTestName (Name, sizeof (Name), "h265", Cfg->Name);
    Test (Name, 0, Why);
    return;
  }
  VprcReport ("h265", Cfg, g_vprcReadings, Seg->FrameCount);
}

/* 一整组 -rc 的 HEVC 一支：与 H.264 一支同一串步骤，profile 取 Main、段表的图样与 H.264 相同。 */
static void
VpRunRcH265 (const char *LuidArg, DWORD TimeoutMs, uint32_t Mask)
{
  VPK_APP         *A = &g_vph265App;
  VPC_PLAN_SEGMENT Seg;
  VPC_RC_CONFIG    Cfgs[VPC_RC_CFG_MAX];
  VPC_PLAN_FRAME   Frames[VPC_SEG_MAX_FRAMES];
  char             Why[640];
  char             Name[96];
  uint32_t         Count;
  uint32_t         I;

  memset (A, 0, sizeof (*A));
  free (g_vph265State.Stream);
  memset (&g_vph265State, 0, sizeof (g_vph265State));
  VprcStateReset ();
  A->TimeoutMs = TimeoutMs;
  snprintf (A->PidTag, sizeof (A->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());

  Count = VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  VpcRcSegment (VPC_H265_PROFILE_MAIN, VPC_PATTERN_C, &Seg);
  memcpy (Frames, Seg.Frame, sizeof (Frames));
  if ((Count == 0u) || (Seg.FrameCount != VPC_RC_FRAMES)) {
    Test ("rc_h265", 0, "the rate-control segment plan could not be built");
    return;
  }

  if (VpkUp (A, LuidArg, Why, sizeof (Why)) == 0) {
    Info ("rc h265: the device side is not available: %s", Why);
    for (I = 0u; I < Count; I++) {
      if ((Mask & (1u << I)) != 0u) {
        VprcTestName (Name, sizeof (Name), "h265", Cfgs[I].Name);
        Skip (Name, Why);
      }
    }
    VpkAdapterClose (A);
    return;
  }
  for (I = 0u; I < Count; I++) {
    if ((Mask & (1u << I)) == 0u) {
      continue;
    }
    memcpy (Seg.Frame, Frames, sizeof (Frames));
    VprcH265Config (A, &Seg, &Cfgs[I]);
  }
  VpkDown (A);
  VpkAdapterClose (A);
}

#endif /* VENCPROBE_RC_H */
