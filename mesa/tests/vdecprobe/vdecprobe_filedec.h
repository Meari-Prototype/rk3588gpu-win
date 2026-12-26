/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_filedec.h：一致性码流的 -file 解码（VP9、VP8、JPEG、AV1、HEVC、H.264 六个循环）与 -h264conf。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe.c 原样搬出。只由 vdecprobe.c 在 vdecprobe_conffile.h、vdecprobe_confrun.h 与
 * vdecprobe_mpegdec.h 之后原位包含（用它们的建段、逐帧准备与参照读入）。
 */

#ifndef VDECPROBE_FILEDEC_H
#define VDECPROBE_FILEDEC_H

/* ---- 一致性码流的 -file 解码 ------------------------------------------------------------------------------------ */

/* -md5 的逐帧清单与 -md5all 的整段摘要：两项都可缺，都缺时这一段只判五条判据的其余四条、
   结论记 decoded。读入与核对是 vdecprobe_confrun.h 的 VcrExpectLoad（-via 的帧循环用同一个函数，
   原因串两种方式逐字相同）；调用方用完以 VpConfExpectFree 释放。返回 0 时 Why 是读不进来、格式
   不对或分配不到的原因。 */
static int
VpConfExpect (APP *A, VDC_EXPECT *Expect, char *Why, size_t Cap)
{
  return VcrExpectLoad (A->Av1Md5, A->Md5All, Expect, Why, Cap);
}

/* 释放 VpConfExpect 分配的逐帧清单表。 */
static void
VpConfExpectFree (VDC_EXPECT *Expect)
{
  VcrExpectFree (Expect);
}

/* -file 的 CONF 行（不进入解码就结束的段）：原因就是这条失败的前提。Result 是 VCF_FAIL（设备的
   某个前提不通）、VCF_ERROR（参照文件读不进来或格式不对），或旧格式建段与布局核对报出的结论
   （VCF_UNSUPPORTED、VCF_PARSER 等）。TEST 行由调用前提各项与 VpFileExpectFailed 自己写。 */
static void
VpFileConfLine (APP *A, uint32_t Codec, uint32_t Result, const char *Why)
{
  VCF_CONF C;
  char     Name[128];

  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  memset (&C, 0, sizeof (C));
  C.Name = Name;
  C.Codec = Codec;
  C.Result = Result;
  C.FirstBad = VCF_NO_INDEX;
  C.Reason = Why;
  VcfWriteConf (&C);
}

/* -file 的参照（-md5 的逐帧清单、-md5all 的整段摘要）读不进来或格式不对：写 <段名>-init 的
   TEST 行与 result=error 的 CONF 行，不找适配器。 */
static void
VpFileExpectFailed (APP *A, uint32_t Codec, const char *Why)
{
  char Name[128];
  char InitName[160];

  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  Test (InitName, 0, Why);
  VpFileConfLine (A, Codec, VCF_ERROR, Why);
}

/*
 * -vp9 -file：一段磁盘上的 WebM 或 VP9 的 IVF。建段由 VcfBuildVp9 做（拆超帧、解各帧的
 * 非压缩头），解码初始化与逐帧提交沿用 -vp9 组；显示帧按 I420 口径算 MD5 并送进 -md5 的
 * 清单与 -md5all 的整段摘要，末尾写一行 CONF。建段失败时能力之外与解析器限制记 SKIP，
 * 其余记 FAIL；两种都写 CONF。整段 fail 但逐帧 TEST 都通过（帧数或整段摘要不符）时补记
 * 一条失败，保证退出码为 1。
 */
static void
RunVp9File (APP *A, const VDC_EXPECT *Expect)
{
  VCF_SEG         Seg;
  uint8_t         Digest[VPA_MD5_DIGEST_BYTES];
  VDV_VP9_SEGMENT View;
  VPD9_DEC        D;
  VPD9_FILE_RUN   Run;
  VCF_CONF        Conf;
  char            Name[128];
  char            InitName[160];
  char            Why[640];
  char            ConfWhy[640];
  const char     *Reason;
  uint32_t        Rc;
  uint32_t        Result;
  int             FailBefore = g_fail;
  int             Verdict;

  Why[0] = '\0';
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_VP9;
  Conf.FirstBad = VCF_NO_INDEX;

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_VP9, A->Av1File, VPA_UNIT_IVF, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  if (VpSegmentDevice (A, Seg.Vp9.C.Name) == 0) {
    Test (InitName, 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines above)");
    Conf.Result = VCF_FAIL;
    Conf.Reason = "the device was in error after an earlier group and could not be rebuilt";
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  memset (&View, 0, sizeof (View));
  View.Name = Seg.Vp9.C.Name;
  View.Width = Seg.Vp9.C.Width;
  View.Height = Seg.Vp9.C.Height;
  View.Profile = Seg.Vp9.Profile;
  View.FrameCount = Seg.Vp9.C.FrameCount;
  View.DisplayCount = Seg.Vp9.C.OutputCount;
  View.Frames = Seg.Vp9.Frames;
  if (Vpd9DecInit (A, &D, &View) == 0) {
    /* 库在布局一层拒绝宽、高或位深是能力之外（与 -scan 的分类表同一套码），记 SKIP 与
       unsupported；其余建不起来的记 FAIL。 */
    if ((D.LayoutCode != VCODEC_VP9_LAYOUT_OK) &&
        (VcfClassifyVp9Lib (VCF_VP9_LIB_LAYOUT, D.LayoutCode) == VCF_UNSUPPORTED)) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the library refused the buffer layout: %s = %u (%s)",
                (D.LayoutField != NULL) ? D.LayoutField : "?", (unsigned)D.LayoutValue,
                vcodec_vp9_layout_reason_name (D.LayoutCode));
      printf ("TEST %s SKIP  %s\n", InitName, ConfWhy);
      Conf.Result = VCF_UNSUPPORTED;
      Conf.Reason = ConfWhy;
    } else {
      Test (InitName, 0, "the decode buffers could not be created (see the INFO lines above)");
      Conf.Result = VCF_FAIL;
      Conf.Reason = "the decode buffers could not be created";
    }
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  Vpd9FileBegin (&Run, Expect, View.Name);
  Vpd9FileRunSeg (A, &D, &View, &Run);
  Vpd9DecDestroy (A, &D);
  Vpd9FileRunEnd (&Run, Digest);

  /* 判据：逐帧清单与整段摘要都与参照相符才是 pass；两项参照都没有是 decoded；其余 fail。 */
  Verdict = VdcVerdictResult (&Run.Verdict);
  if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
    Result = VCF_FAIL;
  } else if (Verdict > 0) {
    Result = VCF_PASS;
  } else {
    Result = VCF_DECODED;
  }
  Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
  if ((Result == VCF_FAIL) && (Reason == NULL)) {
    if (Run.Verdict.FramesMatch == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u frame(s), the -md5 list holds %u line(s)",
                (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
    } else {
      snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                Run.Verdict.WholeHex, Expect->Whole.Hex);
    }
    Reason = ConfWhy;
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;
  VcfWriteConf (&Conf);
  if ((Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  VcfSegFree (&Seg);
}

/*
 * 旧格式（MPEG-1/2、MPEG-4 Part 2、VP8）文件段的布局核对。解码方式在提交作业之前，按 VDPU121 的布局一层
 * （vcodec_vdpu121_layout，L 为 NULL 时只核尺寸，上下限 48..1920 x 48..1088）逐个子段核宽高：越界的段记
 * unsupported、不提交作业，与 -scan 逐幅过库得出的结论相同（conformance/design.md 的"结果分类"）。不先核时
 * 建解码缓冲在同一处被拒，段会被记成 fail。越界时 Why 写子段号、宽高与库的原因码并回 1。
 */
static int
VpLegacyLayoutRefused (uint32_t Sub, uint32_t Width, uint32_t Height, char *Why, size_t Cap)
{
  uint32_t Code = vcodec_vdpu121_layout (Width, Height, NULL);

  if (Code == VCODEC_VDPU121_OK) {
    return 0;
  }
  snprintf (Why, Cap, "sub-segment %u: vcodec_vdpu121_layout refused %ux%u (%s)", (unsigned)Sub, (unsigned)Width,
            (unsigned)Height, vcodec_vdpu121_reason_name (Code));
  return 1;
}

/* MPEG 段的布局核对：按 C.Codec 取 M2 或 M4 的子段表，宽高与 VlkDecInit 建缓冲时的一对相同（宏块数乘 16）。 */
static int
VpMpegLayoutRefused (const VCF_MPEG_SEG *Seg, char *Why, size_t Cap)
{
  uint32_t Sub;

  if (Seg->C.Codec == VCF_CODEC_MPEG4) {
    for (Sub = 0u; Sub < Seg->M4.SubSegments; Sub++) {
      if (VpLegacyLayoutRefused (Sub, Seg->M4.Sub[Sub].MbWidth * 16u, Seg->M4.Sub[Sub].MbHeight * 16u, Why, Cap) != 0) {
        return 1;
      }
    }
    return 0;
  }
  for (Sub = 0u; Sub < Seg->M2.SubSegments; Sub++) {
    if (VpLegacyLayoutRefused (Sub, Seg->M2.Sub[Sub].MbWidth * 16u, Seg->M2.Sub[Sub].MbHeight * 16u, Why, Cap) != 0) {
      return 1;
    }
  }
  return 0;
}

/*
 * -vp8 -file：一段磁盘上的 VP80 IVF。建段由 VcfBuildVp8 做（IVF 拆帧、关键帧换显示尺寸处切子段），解码
 * 初始化与逐帧提交沿用 -vp8 组（vdecprobe_vp8.h 的 Vp8dFileRunSeg），显示帧按 I420 口径算 MD5 并送进
 * -md5 的清单与 -md5all 的整段摘要，末尾写一行 CONF。建段失败时能力之外与解析器限制记 SKIP，其余记 FAIL；
 * 两种都写 CONF。整段 fail 但逐帧 TEST 都通过（帧数或整段摘要不符）时补记一条失败，保证退出码为 1。
 */
static void
RunVp8File (APP *A, const VDC_EXPECT *Expect)
{
  VCF_SEG         Seg;
  VCF_CONF        Conf;
  VP8D_FILE_RUN   Run;
  VP8H_STATE      State;
  VPU_UNIT        U;
  uint8_t         Digest[VPA_MD5_DIGEST_BYTES];
  char            Name[128];
  char            InitName[160];
  char            Why[640];
  char            ConfWhy[640];
  const char     *Reason;
  uint32_t        Rc;
  uint32_t        Result;
  uint32_t        Sub;
  int             FailBefore = g_fail;
  int             Verdict;

  Why[0] = '\0';
  ConfWhy[0] = '\0';
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_VP8;
  Conf.FirstBad = VCF_NO_INDEX;

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_VP8, A->Av1File, VPA_UNIT_IVF, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  /* 子段的尺寸越出 VDPU121 的布局（Vp8dBufInit 用同一对宽高）：记 SKIP 与 unsupported，不建上下文、不提交作业。 */
  for (Sub = 0u; Sub < Seg.Vp8.V8.SubSegments; Sub++) {
    if (VpLegacyLayoutRefused (Sub, Seg.Vp8.V8.Sub[Sub].Width, Seg.Vp8.V8.Sub[Sub].Height, Why, sizeof (Why)) != 0) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
      Conf.Result = VCF_UNSUPPORTED;
      Conf.Reason = Why;
      VcfWriteConf (&Conf);
      VcfSegFree (&Seg);
      return;
    }
  }

  if (VpuBegin (A, &U, RKG_VID_SUB_UNIT_VDPU121, RKG_VID_NODE_NAME_STR_VDPU121, Why, sizeof (Why)) == 0) {
    Test (InitName, 0, Why);
    Conf.Result = VCF_FAIL;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  Vp8hStateInit (&State);
  Vp8dFileBegin (&Run, Expect, Seg.Vp8.C.Name);
  for (Sub = 0u; Sub < Seg.Vp8.C.SubSegments; Sub++) {
    Vp8dFileRunSeg (A, &U, &State, &Seg.Vp8.V8, Sub, &Run);
  }
  Vp8dFileRunEnd (&Run, Digest);
  VpuEnd (A, &U);

  /* 段的读数行：帧数、子段数与显示帧数只记录，判据是逐帧清单与整段摘要两项。 */
  Info ("%s: vp8: %u frame(s) in %u sub-segment(s); %u display frame(s) hashed; %u hidden frame(s)",
        Seg.Vp8.C.Name, (unsigned)Seg.Vp8.C.FrameCount, (unsigned)Seg.Vp8.C.SubSegments,
        (unsigned)Run.Verdict.OutputFrames, (unsigned)Run.Hidden);

  /* "对照规则"：两项参照都相符记 pass，任一项不符记 fail，两项都没有记 decoded。 */
  Verdict = VdcVerdictResult (&Run.Verdict);
  if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
    Result = VCF_FAIL;
  } else if (Verdict > 0) {
    Result = VCF_PASS;
  } else {
    Result = VCF_DECODED;
  }
  Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
  if ((Result == VCF_FAIL) && (Reason == NULL)) {
    if (Run.Verdict.FramesMatch == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u display frame(s), the -md5 list holds %u line(s)",
                (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
    } else {
      snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                Run.Verdict.WholeHex, Expect->Whole.Hex);
    }
    Reason = ConfWhy;
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;
  VcfWriteConf (&Conf);
  if ((Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  VcfSegFree (&Seg);
}

/*
 * -jpeg -file：一份磁盘上的 JPEG。一个文件一段一帧：段由 VcfBuildJpeg 建（VpjFrameInfo 走标记段、
 * VpjFileReject 核能力），VpjParse 的结果与 WIC 的参照由 main 在找适配器之前取好（JpegSegOk）。这里
 * 在 RKJPEGD 的上下文上直接提交这一帧，判据沿用 -jpeg 组（VpjJudgeNv12：亮度与色度 PSNR 都不低于
 * 40 dB，读数写进 INFO 行），输出按 I420 口径算一帧的 MD5，末尾写一行 CONF。
 *
 * 段末的 frames=1/1 表示这一个文件只有一帧；md5 是硬件输出的摘要，右边恒为 -（参照是 WIC 解出的
 * 像素，不是摘要）。PSNR 不到 40 dB 时记 fail、first_bad=0，与其余 -file 组的定位口径相同。
 */
static void
RunJpegFile (APP *A, const VCF_SEG *Seg, const VPJ_PARSE *P, const VPJ_REF *Ref)
{
  const VCF_COMMON *C = VcfSegCommon (Seg);
  VPU_UNIT          U;
  VPJ_DIRECT        Dr;
  VDC_HASH          Hash;
  VDC_FRAME         Frame;
  VCF_CONF          Conf;
  uint8_t           Digest[VPA_MD5_DIGEST_BYTES];
  char              Hex[VPA_MD5_HEX_BYTES];
  char              Name[128];
  char              InitName[192];
  char              Why[640];
  int               Decoded = 0;
  int               Ok;

  Why[0] = '\0';
  Hex[0] = '\0';
  memset (&Dr, 0, sizeof (Dr));
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_JPEG;
  Conf.FirstBad = VCF_NO_INDEX;

  if (VpuBegin (A, &U, RKG_VID_SUB_UNIT_RKJPEGD, RKG_VID_NODE_NAME_STR_RKJPEGD, Why, sizeof (Why)) == 0) {
    Test (InitName, 0, Why);
    Conf.Result = VCF_FAIL;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    return;
  }
  Ok = VpjFileImage (A, &U, Name, P, C->Data, (uint32_t)C->Bytes, Ref, &Dr, &Decoded, Why, sizeof (Why));
  if (Ok != 0) {
    /* 输出的 MD5：按 I420 口径取一帧（NV12 布局，宽高取 SOF 的显示尺寸），与其余 -file 组同一口径。 */
    memset (&Frame, 0, sizeof (Frame));
    Frame.Luma    = Dr.Out;
    Frame.Chroma  = Dr.Out + Dr.ChromaOffset;
    Frame.Stride  = Dr.Pitch;
    Frame.Width   = P->Width;
    Frame.Height  = P->Height;
    Frame.Layout  = VDC_LAYOUT_NV12;
    VdcHashInit (&Hash);
    VdcHashFrame (&Hash, &Frame, Digest);
    VpaMd5Hex (Digest, Hex);
  }
  Info ("%s: jpeg: %ux%u %s, %u component(s), %u scan(s), restart %u; one frame of the file, %s",
        Name, (unsigned)P->Width, (unsigned)P->Height, VpjSamplingName (P->Sampling), (unsigned)P->Components,
        (unsigned)P->ScanCount, (unsigned)P->Pp.restartInterval, (Ok != 0) ? "compared with WIC" : "failed");
  Test (Name, Ok, Why);
  VpuEnd (A, &U);
  Conf.Result = (Ok != 0) ? VCF_PASS : VCF_FAIL;
  Conf.Frames = (Decoded != 0) ? 1u : 0u;
  Conf.HasExpected = 1;
  Conf.Expected = 1u;
  Conf.FirstBad = (Ok != 0) ? VCF_NO_INDEX : 0u;
  Conf.Md5 = (Ok != 0) ? Hex : NULL;
  Conf.ExpectedMd5 = NULL;
  Conf.Reason = (Ok != 0) ? NULL : Why;
  VcfWriteConf (&Conf);
  VpjDirectFree (&Dr);
}

/* ---- -av1 -file：逐帧的摘要与对照 ------------------------------------------------------------------------------- */

/* 一段的结论。Hash 同时算逐帧与整段的 MD5；Verdict 按输出次序与 -md5 的清单对照（没有
   清单时只数输出帧）；FirstBad 是第一张不符的输出帧（从 0 计）；Skip 为 1 表示第一帧被库
   按能力拒绝、这一段不再提交余下的帧，SkipWhy 是那行 SKIP 的原因。 */
typedef struct {
  VDC_HASH          Hash;
  VDC_VERDICT       Verdict;
  const VDC_EXPECT *Expect;   /* -md5 与 -md5all 两项参照；两项都没有时 Verdict 记 decoded */
  const char       *Name;     /* 段名，次序线索行与 SKIP 行用 */
  uint32_t          Submitted;/* 已经交给库的帧数，用来认第一帧 */
  uint32_t          FirstBad;
  int               Skip;
  int               Grid;     /* -grid：每个输出帧另写三个平面的分块网格（只作判读） */
  VDC_SAMPLE_RECT   Rect[VDC_RECT_MAX]; /* -rect：指定输出帧或解码帧的矩形样值（只作判读）；RectCount 为 0 时不写 */
  uint32_t          RectCount;
  int               DecMd5;   /* -decmd5：每个交给硬件的帧另写三个平面的 MD5（只作判读） */
  uint32_t          Exp;     /* -av1exp：VPA_AV1EXP_* 的组合，交给库之前改写 DXVA（只作对照实验） */
  char              SkipWhy[512];
  char              Why[512];
} VP_AV1_FILE_RUN;

/* 一段的开始：整段 MD5 上下文清成初值，对照按参照的有无起步。 */
static void
VpAv1FileBegin (VP_AV1_FILE_RUN *Run, const VDC_EXPECT *Expect, const char *Name)
{
  memset (Run, 0, sizeof (*Run));
  Run->Expect = Expect;
  Run->Name = Name;
  Run->FirstBad = VDC_NO_INDEX;
  VdcHashInit (&Run->Hash);
  VdcVerdictBegin (&Run->Verdict, Expect);
}

/* 一项的失败记进这一段的结论：只在第一处写原因。 */
static void
VpAv1FileFail (VP_AV1_FILE_RUN *Run, uint32_t OutIndex, const char *Why)
{
  if (Run->FirstBad == VDC_NO_INDEX) {
    Run->FirstBad = OutIndex;
    snprintf (Run->Why, sizeof (Run->Why), "%s", (Why != NULL) ? Why : "the frame failed");
  }
}

/* 一个表面的 I420 视图：亮度在后处理器输出块的起点，色度在它的色度偏移；8 位是 NV12
   （U、V 交错），10 位是 P010（16 位样本的高端是 10 位值，口径里右移 6 位）。宽高取这一
   帧的可见尺寸：帧间变分辨率时表面按段的最大尺寸分配，每帧只哈希自己的可见区。 */
static void
VpAv1FileView (const VPDA1_DEC *D, uint32_t Surface, uint32_t Width, uint32_t Height, VDC_FRAME *F)
{
  const uint8_t *Base = (const uint8_t *)D->Pp[Surface].Cpu;

  F->Luma = Base;
  F->Chroma = Base + (size_t)D->Layout.Pp.ChromaOffset;
  F->Stride = D->Stride;
  F->Width = Width;
  F->Height = Height;
  F->Layout = (D->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? VDC_LAYOUT_P010 : VDC_LAYOUT_NV12;
}

/* 一帧的摘要与清单同序号的一项对照。返回 1 = 相符或没有清单；不符时把说明写进 Why。
   ShowExisting 为 1 时这帧是 show_existing_frame（Surface 是它所指的参考槽）。FAIL 行文
   与内置段（Vpda1FrameTest，aaafb8d61）的原句逐字一致：摘要不符带 stride、对齐高度与位深，
   清单不够长时分显示帧与 show_existing_frame 两种原句。 */
static int
VpAv1FileCompare (const VPDA1_DEC *D, const VP_AV1_FILE_RUN *Run, uint32_t Index, uint32_t Surface,
                  int ShowExisting, const char *Hex, char *Why, size_t Cap)
{
  if ((Run->Expect == NULL) || (Run->Expect->HasList == 0)) {
    return 1;
  }
  if (Index >= Run->Expect->Count) {
    if (ShowExisting != 0) {
      snprintf (Why, Cap, "show_existing_frame has display index %u, the vector header has %u MD5 line(s)",
                (unsigned)Index, (unsigned)Run->Expect->Count);
    } else {
      snprintf (Why, Cap, "display index %u is outside the %u MD5 line(s)", (unsigned)Index,
                (unsigned)Run->Expect->Count);
    }
    return 0;
  }
  if (strcmp (Hex, Run->Expect->Entries[Index].Hex) != 0) {
    if (ShowExisting != 0) {
      snprintf (Why, Cap, "show_existing_frame: surface %u output md5 %s differs from the expected %s", Surface,
                Hex, Run->Expect->Entries[Index].Hex);
    } else {
      snprintf (Why, Cap, "output md5 %s differs from the expected %s (stride %u, aligned height %u, bit depth "
                "%u)", Hex, Run->Expect->Entries[Index].Hex, D->Stride, D->HeightAligned, D->BitDepth);
    }
    return 0;
  }
  return 1;
}

/* 一帧没有算出摘要（表面号越界、参考槽空）时仍按输出次序占一个序号：有清单时按不符记，
   没有清单时只数输出帧。 */
static void
VpAv1FileNoDigest (VP_AV1_FILE_RUN *Run)
{
  Run->Verdict.OutputFrames++;
  if ((Run->Expect != NULL) && (Run->Expect->HasList != 0)) {
    Run->Verdict.FramesMatch = 0;
    if (Run->Verdict.FirstBad == VDC_NO_INDEX) {
      Run->Verdict.FirstBad = Run->Verdict.OutputFrames - 1u;
    }
  }
}

/* 给了 -rect 时，序号对上的帧把每块矩形逐行写出（VdcRectLine）：
     "<帧名>: diag: <output|decoded> frame <n> rect <y|u|v> <x>,<y> <宽>x<高> row <行> <样值…>"
   Dec 为 0 时 Index 是输出序号、只取不带 d 的矩形；为 1 时是解码序号、只取带 d 的矩形。宽高是裁到平面之内的
   实际值；矩形的左上角在平面外时写一行说明。只作判读。 */
static void
VpAv1FileRectLines (const VPDA1_DEC *D, const VP_AV1_FILE_RUN *Run, const char *Name, uint32_t Index,
                    uint32_t Dec, uint32_t Surface, uint32_t Width, uint32_t Height)
{
  static const char *const PlaneName[3] = { "y", "u", "v" };
  const char *Kind = (Dec != 0u) ? "decoded" : "output";
  VDC_FRAME View;
  char      Line[VDC_RECT_MAX_W * 4u + 1u];
  uint32_t  I;
  int       HaveView = 0;

  for (I = 0u; I < Run->RectCount; I++) {
    const VDC_SAMPLE_RECT *R = &Run->Rect[I];
    uint32_t        PW = (R->Plane == 0u) ? Width : (Width + 1u) / 2u;
    uint32_t        PH = (R->Plane == 0u) ? Height : (Height + 1u) / 2u;
    uint32_t        W;
    uint32_t        H;
    uint32_t        Row;

    if (R->Out != Index || R->Dec != Dec) {
      continue;
    }
    if (R->X >= PW || R->Y >= PH) {
      Info ("%s: diag: %s frame %u rect %s %u,%u outside the %ux%u plane", Name, Kind, (unsigned)Index,
            PlaneName[R->Plane], (unsigned)R->X, (unsigned)R->Y, (unsigned)PW, (unsigned)PH);
      continue;
    }
    if (HaveView == 0) {
      VpAv1FileView (D, Surface, Width, Height, &View);
      HaveView = 1;
    }
    W = (R->W < PW - R->X) ? R->W : PW - R->X;
    H = (R->H < PH - R->Y) ? R->H : PH - R->Y;
    for (Row = 0u; Row < H; Row++) {
      if (VdcRectLine (&View, R->Plane, R->X, R->Y + Row, W, Line, sizeof (Line)) == 0u) {
        continue;
      }
      Info ("%s: diag: %s frame %u rect %s %u,%u %ux%u row %u %s", Name, Kind, (unsigned)Index, PlaneName[R->Plane],
            (unsigned)R->X, (unsigned)R->Y, (unsigned)W, (unsigned)H, (unsigned)(R->Y + Row), Line);
    }
  }
}

/* 三行分块网格（VdcGridLine）："<帧名>: diag: <output|decoded> frame <n> grid <y|u|v> block <边长> <列>x<行>
   <格子>"。电脑上按同一算法算参照帧的网格，逐格比对就能看出不符的块在哪里。只作判读。 */
static void
VpAv1FileGridLines (const VPDA1_DEC *D, const char *Name, const char *Kind, uint32_t Index, uint32_t Surface,
                    uint32_t Width, uint32_t Height)
{
  static const char *const PlaneName[3] = { "y", "u", "v" };
  VDC_FRAME View;
  size_t    Cap = (size_t)VDC_GRID_MAX_CELLS * 4u + (size_t)VDC_GRID_MAX_CELLS + 1u;
  char     *Line = (char *)malloc (Cap);
  uint32_t  Blk = VdcGridBlock (Width, Height);
  uint32_t  Plane;

  if (Line == NULL) {
    Info ("%s: diag: %s frame %u grid skipped: out of memory for %u bytes", Name, Kind, (unsigned)Index,
          (unsigned)Cap);
    return;
  }
  VpAv1FileView (D, Surface, Width, Height, &View);
  for (Plane = 0u; Plane < 3u; Plane++) {
    uint32_t B = (Plane == 0u) ? Blk : Blk / 2u;
    uint32_t W = (Plane == 0u) ? Width : (Width + 1u) / 2u;
    uint32_t H = (Plane == 0u) ? Height : (Height + 1u) / 2u;

    if (VdcGridLine (&View, Plane, B, Line, Cap) == 0u) {
      Info ("%s: diag: %s frame %u grid %s skipped: %ux%u in blocks of %u needs more than %u bytes", Name, Kind,
            (unsigned)Index, PlaneName[Plane], (unsigned)W, (unsigned)H, (unsigned)B, (unsigned)Cap);
      continue;
    }
    Info ("%s: diag: %s frame %u grid %s block %u %ux%u %s", Name, Kind, (unsigned)Index, PlaneName[Plane],
          (unsigned)B, (unsigned)((W + B - 1u) / B), (unsigned)((H + B - 1u) / B), Line);
  }
  free (Line);
}

/* 一帧交给硬件之后（显示与否都算）：给了 -decmd5 时写一行三个平面的 MD5，
     "<帧名>: diag: decoded frame <n> <宽>x<高> planes md5 y=<…> u=<…> v=<…>"
   同时给了 -grid 时再写这一帧的三行网格（"decoded frame <n> grid …"），最后写序号对上的带 d 的 -rect 矩形。
   n 是解码序号（从 0 起，show_existing_frame 不占号），口径与输出帧的 planes 行相同；不显示的参考帧不加胶片
   颗粒，对照的是参照解码器滤波之后、加颗粒之前的帧。只作判读。 */
static void
VpAv1FileDecodedLines (const VPDA1_DEC *D, const VP_AV1_FILE_RUN *Run, const char *Name, uint32_t DecIndex,
                       uint32_t Surface, uint32_t Width, uint32_t Height)
{
  if (Run->DecMd5 != 0) {
    char Dy[VPA_MD5_HEX_BYTES];
    char Du[VPA_MD5_HEX_BYTES];
    char Dv[VPA_MD5_HEX_BYTES];

    Vpda1PlaneMd5 (D, Surface, 0u, Width, Height, Dy);
    Vpda1PlaneMd5 (D, Surface, 1u, Width, Height, Du);
    Vpda1PlaneMd5 (D, Surface, 2u, Width, Height, Dv);
    Info ("%s: diag: decoded frame %u %ux%u planes md5 y=%s u=%s v=%s", Name, (unsigned)DecIndex, (unsigned)Width,
          (unsigned)Height, Dy, Du, Dv);
    if (Run->Grid != 0) {
      VpAv1FileGridLines (D, Name, "decoded", DecIndex, Surface, Width, Height);
    }
  }
  VpAv1FileRectLines (D, Run, Name, DecIndex, 1u, Surface, Width, Height);
}

/* 没有逐帧清单（只给了 -md5all 或什么都没给）时，每个输出帧另写一行三个平面各自的 MD5：整段
   摘要不符时，拿参照解码器按同一口径（I420、10 位为 16 位小端）逐帧逐平面的摘要对照，就能看出
   哪一帧、哪个平面先错。有清单时不符的帧已由 Vpda1OutputDiag 或
   show_existing 的 diag 行写出，这里不重复。只作判读，不参与判据。
   给了 -grid 时（有没有清单都写）另写三行分块网格（VpAv1FileGridLines）。 */
static void
VpAv1FilePlaneLine (const VPDA1_DEC *D, const VP_AV1_FILE_RUN *Run, const char *Name, uint32_t OutIndex,
                    uint32_t Surface, uint32_t Width, uint32_t Height)
{
  char Dy[VPA_MD5_HEX_BYTES];
  char Du[VPA_MD5_HEX_BYTES];
  char Dv[VPA_MD5_HEX_BYTES];

  if ((Run->Expect == NULL) || (Run->Expect->HasList == 0)) {
    Vpda1PlaneMd5 (D, Surface, 0u, Width, Height, Dy);
    Vpda1PlaneMd5 (D, Surface, 1u, Width, Height, Du);
    Vpda1PlaneMd5 (D, Surface, 2u, Width, Height, Dv);
    Info ("%s: diag: output frame %u %ux%u planes md5 y=%s u=%s v=%s", Name, (unsigned)OutIndex, (unsigned)Width,
          (unsigned)Height, Dy, Du, Dv);
  }
  if (Run->Grid != 0) {
    VpAv1FileGridLines (D, Name, "output", OutIndex, Surface, Width, Height);
  }
  VpAv1FileRectLines (D, Run, Name, OutIndex, 0u, Surface, Width, Height);
}

/*
 * 一帧并判（-file）：显示帧按 I420 口径算 MD5，送进逐帧与整段两个上下文并与 -md5 的清单
 * 对照；隐藏帧不比输出；show_existing_frame 不提交，哈希它所指参考槽的后处理器输出。其余
 * 四条判据与输出行由 Vpda1FrameReport 写。第一帧被库按能力拒绝时只写一行
 * "TEST <段名>-init SKIP <字段与取值>"，记 Skip 并返回 0 让这一段停下：余下的帧不提交、
 * 不逐帧报。返回 1 = 继续下一帧。
 */
static int
VpAv1FileFrameTest (APP *A, VPDA1_DEC *D, const VPDA1_ITEM *Item, VP_AV1_FILE_RUN *Run)
{
  uint32_t         OutIndex = Run->Verdict.OutputFrames;
  VPDA1_RESULT     Res;
  VPD_FRAME_RESULT R;
  VDC_FRAME        View;
  uint8_t          Digest[VPA_MD5_DIGEST_BYTES];
  char             Name[160];
  char             Hex[VPA_MD5_HEX_BYTES];
  char             Why[640];
  char             OutputWhy[640];
  int              OutputOk = 1;
  int              HaveMd5 = 0;
  int              Ok;

  Hex[0] = '\0';
  OutputWhy[0] = '\0';
  Why[0] = '\0';
  snprintf (Name, sizeof (Name), "%s-%u", Run->Name, (unsigned)Item->Index);

  if (Item->Dx.Submit == 0u) {
    uint32_t Surface = Item->Dx.Surface;

    if (Surface >= VPDA1_SURFACE_POOL) {
      snprintf (Why, sizeof (Why), "show_existing_frame points at surface %u, outside 0..%u", Surface,
                (unsigned)(VPDA1_SURFACE_POOL - 1u));
      Test (Name, 0, Why);
      VpAv1FileNoDigest (Run);
      VpAv1FileFail (Run, OutIndex, Why);
      return 1;
    }
    if ((D->PpWidth[Surface] == 0u) || (D->PpHeight[Surface] == 0u)) {
      snprintf (Why, sizeof (Why), "show_existing_frame points at surface %u, which has no successful output yet",
                Surface);
      Test (Name, 0, Why);
      VpAv1FileNoDigest (Run);
      VpAv1FileFail (Run, OutIndex, Why);
      return 1;
    }
    VpAv1FileView (D, Surface, D->PpWidth[Surface], D->PpHeight[Surface], &View);
    VdcHashFrame (&Run->Hash, &View, Digest);
    VpaMd5Hex (Digest, Hex);
    OutputOk = VpAv1FileCompare (D, Run, OutIndex, Surface, 1, Hex, OutputWhy, sizeof (OutputWhy));
    VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
    if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
      Info ("%s: conf: output frame %u equals expected frame %u", Run->Name, (unsigned)OutIndex,
            (unsigned)Run->Verdict.FirstBadInWhole);
    }
    Test (Name, OutputOk, (OutputOk != 0) ? "" : OutputWhy);
    Info ("%s: show_existing_frame surface[%u]; output md5 %s", Name, Surface, Hex);
    VpAv1FilePlaneLine (D, Run, Name, OutIndex, Surface, D->PpWidth[Surface], D->PpHeight[Surface]);
    if (OutputOk == 0) {
      char Dy[VPA_MD5_HEX_BYTES];
      char Du[VPA_MD5_HEX_BYTES];
      char Dv[VPA_MD5_HEX_BYTES];

      Vpda1PlaneMd5 (D, Surface, 0u, D->PpWidth[Surface], D->PpHeight[Surface], Dy);
      Vpda1PlaneMd5 (D, Surface, 1u, D->PpWidth[Surface], D->PpHeight[Surface], Du);
      Vpda1PlaneMd5 (D, Surface, 2u, D->PpWidth[Surface], D->PpHeight[Surface], Dv);
      Info ("%s: diag: show_existing surface[%u] md5 y=%s u=%s v=%s; rows still at the fill byte 0x%02X: y %u/%u, "
            "uv %u/%u", Name, Surface, Dy, Du, Dv, VPD_FILL_BYTE, Vpda1FillRows (D, Surface, 0u), D->HeightAligned,
            Vpda1FillRows (D, Surface, 1u), D->HeightAligned / 2u);
      if (A->SaveDir[0] != '\0') {
        (void)Vpda1SaveSurface (A, D, Surface, D->PpWidth[Surface], D->PpHeight[Surface], Name);
      }
      VpAv1FileFail (Run, OutIndex, OutputWhy);
    }
    return 1;
  }

  memset (&Res, 0, sizeof (Res));
  (void)Vpda1Frame (A, D, Item, &Res);
  R = Res.R;
  /* 第一帧就被库按能力拒绝：整段都是同一个原因，只写一行 SKIP 并停下。 */
  if ((Run->Submitted == 0u) && (Res.EarlyWhy == NULL) && (R.BuildCode != 0u) &&
      (VcfClassifyAv1Lib (R.BuildCode, 0u) == VCF_UNSUPPORTED)) {
    snprintf (Run->SkipWhy, sizeof (Run->SkipWhy), "the library refused %s = %u (%s)",
              (R.Field != NULL) ? R.Field : "?", (unsigned)R.FieldValue, vcodec_av1_build_reason_name (R.BuildCode));
    printf ("TEST %s-init SKIP  %s\n", Run->Name, Run->SkipWhy);
    Run->Skip = 1;
    VpAv1FileFail (Run, OutIndex, Run->SkipWhy);
    return 0;
  }
  Run->Submitted++;
  if ((R.SurfaceIndexOk != 0) && (Res.EarlyWhy == NULL)) {
    VpAv1FileDecodedLines (D, Run, Name, Run->Submitted - 1u, R.SurfaceIndex, Item->Dx.Pic.width,
                           Item->Dx.Pic.height);
  }

  if (Item->Display != 0u) {
    HaveMd5 = 1;
    if (R.SurfaceIndexOk != 0) {
      VpAv1FileView (D, R.SurfaceIndex, Item->Dx.Pic.width, Item->Dx.Pic.height, &View);
      VdcHashFrame (&Run->Hash, &View, Digest);
      VpaMd5Hex (Digest, Hex);
      OutputOk = VpAv1FileCompare (D, Run, OutIndex, 0u, 0, Hex, OutputWhy, sizeof (OutputWhy));
      VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
      if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
        Info ("%s: conf: output frame %u equals expected frame %u", Run->Name, (unsigned)OutIndex,
              (unsigned)Run->Verdict.FirstBadInWhole);
      }
    } else {
      OutputOk = 0;
      VpAv1FileNoDigest (Run);
      snprintf (OutputWhy, sizeof (OutputWhy), "surface index %u out of range (the pool holds %u)", R.SurfaceIndex,
                (unsigned)VPDA1_SURFACE_POOL);
    }
  }

  Ok = Vpda1FrameReport (A, D, Item, &Res, HaveMd5, Hex, OutputOk, OutputWhy, Why, sizeof (Why));
  if ((HaveMd5 != 0) && (R.SurfaceIndexOk != 0)) {
    VpAv1FilePlaneLine (D, Run, Name, OutIndex, R.SurfaceIndex, Item->Dx.Pic.width, Item->Dx.Pic.height);
  }
  if (Ok == 0) {
    VpAv1FileFail (Run, OutIndex, Why);
  }
  return 1;
}

/* -file 一段的遍历上下文。Copy 只在 -av1exp 时用：改写的是这一帧 DXVA 的副本。 */
typedef struct {
  APP             *A;
  VPDA1_DEC       *D;
  VP_AV1_FILE_RUN  *Run;
  VPDA1_ITEM      *Copy;
} VP_AV1_FILE_CTX;

/* 给了 -av1exp 时，提交的帧先按 VpaAv1Experiment 改写 DXVA 的副本再交给库，改了的帧写一行
   "<帧名>: exp: <改了什么>"；解析器的状态（下一帧的全局运动参照等）不受影响。 */
static int
VpAv1FileVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VP_AV1_FILE_CTX *C = (VP_AV1_FILE_CTX *)Ctx;

  (void)Why;
  (void)Cap;
  if ((C->Run->Exp != 0u) && (C->Copy != NULL) && (Item->Dx.Submit != 0u)) {
    char Note[512];

    *C->Copy = *Item;
    if (VpaAv1Experiment (&C->Copy->Dx.Pic, C->Run->Exp, Note, sizeof (Note)) != 0u) {
      Info ("%s-%u: exp: %s", C->Run->Name, (unsigned)Item->Index, Note);
    }
    return VpAv1FileFrameTest (C->A, C->D, C->Copy, C->Run);
  }
  return VpAv1FileFrameTest (C->A, C->D, Item, C->Run);
}

/* 一段逐帧解完：TEST 名与内置段相同（"<段名>-<帧号>"，帧号是解码序）。 */
static void
VpAv1FileRunSeg (APP *A, VPDA1_DEC *D, const VPDA1_SEG *S, VP_AV1_FILE_RUN *Run)
{
  VP_AV1_FILE_CTX Ctx;
  char           Why[640];
  char           Name[160];

  Ctx.A = A;
  Ctx.D = D;
  Ctx.Run = Run;
  Ctx.Copy = (Run->Exp != 0u) ? (VPDA1_ITEM *)malloc (sizeof (VPDA1_ITEM)) : NULL;
  if ((Run->Exp != 0u) && (Ctx.Copy == NULL)) {
    Info ("av1: %s: -av1exp skipped: out of memory for %u bytes", S->Name, (unsigned)sizeof (VPDA1_ITEM));
  }
  if (Vpda1Walk (S, VpAv1FileVisit, &Ctx, Why, sizeof (Why)) == 0) {
    /* -file 建段时已经走过一遍，这一支不该出现；真出现时按一段的失败记。 */
    snprintf (Name, sizeof (Name), "%s-init", S->Name);
    Info ("av1: %s: %s", S->Name, Why);
    Test (Name, 0, Why);
    VpAv1FileFail (Run, Run->Verdict.OutputFrames, Why);
  }
  free (Ctx.Copy);
}

/* 一段收尾：整段上下文收尾，并按整段 MD5 判整段摘要一项。 */
static void
VpAv1FileRunEnd (VP_AV1_FILE_RUN *Run, uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  VdcHashStreamFinal (&Run->Hash, Digest);
  VdcVerdictEnd (&Run->Verdict, Run->Expect, Digest);
}

/*
 * -av1 -file：一段磁盘上的 AV01 IVF。建段由 VcfBuildAv1 做（IVF 帧表、序列头、显示帧数），
 * 解码初始化与逐帧提交沿用 -av1 组；每个显示帧按 I420 口径算 MD5 并送进 -md5 的清单与
 * -md5all 的整段摘要，末尾写一行 CONF。建段或库的布局拒绝落在能力之外时记 SKIP，第一帧
 * 被库按能力拒绝时也只写一行 SKIP 并停下（段内的帧由 VpAv1FileRunSeg 判），两种都写
 * result=unsupported。整段 fail 但逐帧 TEST 都通过（帧数或整段摘要不符）时补记一条失败，
 * 保证退出码为 1。
 */
static void
RunAv1File (APP *A, const VDC_EXPECT *Expect)
{
  VCF_SEG         Seg;
  uint8_t         Digest[VPA_MD5_DIGEST_BYTES];
  VPDA1_SEG       View;
  VPDA1_MAX       M;
  VPDA1_DEC       D;
  VP_AV1_FILE_RUN Run;
  VPDA1_CTX       Ctx;
  VCF_CONF        Conf;
  char            Name[128];
  char            InitName[160];
  char            Why[640];
  char            ConfWhy[640];
  const char     *Reason;
  uint32_t        Rc;
  uint32_t        Result;
  uint32_t        Sub;
  uint32_t        Base = 0u;
  uint32_t        Shown = 0u;
  int             FailBefore = g_fail;
  int             Verdict;

  Why[0] = '\0';
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_AV1;
  Conf.FirstBad = VCF_NO_INDEX;

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_AV1, A->Av1File, A->Av1Obu, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  if (A->DeviceLost != 0) {
    if (VpDeviceRebuild (A, "av1") == 0) {
      Test (InitName, 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines above)");
      Conf.Result = VCF_FAIL;
      Conf.Reason = "the device was in error after an earlier group and could not be rebuilt";
      VcfWriteConf (&Conf);
      VcfSegFree (&Seg);
      return;
    }
  }
  if (Vpda1GroupBegin (A, &Ctx) == 0) {
    Test (InitName, 0, "the node 2 video context could not be created (set Parameters\\VideoAv1=1 and restart the GPU "
                       "device, keep HwSch=0; the ddi: create context line in the driver log names the reason)");
    Conf.Result = VCF_FAIL;
    Conf.Reason = "the node 2 video context could not be created (set Parameters\\VideoAv1=1)";
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  VpAv1FileBegin (&Run, Expect, Seg.Av1.C.Name);
  Run.Grid = A->Av1Grid;
  Run.DecMd5 = A->Av1DecMd5;
  for (Sub = 0u; Sub < A->Av1RectCount && Run.RectCount < VDC_RECT_MAX; Sub++) {
    if (VdcRectParse (A->Av1RectArg[Sub], &Run.Rect[Run.RectCount]) != 0) {
      Run.RectCount++;
    }
  }
  Run.Exp = A->Av1Exp;
  /* 子段各建一次解码缓冲：位深在序列之间变化时布局跟着变，输出序号与整段摘要跨子段连续。
     每个子段只走它自己的时间单元。 */
  for (Sub = 0u; Sub < Seg.Av1.SubCount; Sub++) {
    memset (&View, 0, sizeof (View));
    View.Name = Seg.Av1.C.Name;
    View.Width = Seg.Av1.C.Width;
    View.Height = Seg.Av1.C.Height;
    View.BitDepth = Seg.Av1.SubBitDepth[Sub];
    View.FrameCount = Seg.Av1.SubStart[Sub + 1u] - Seg.Av1.SubStart[Sub];
    View.DisplayCount = Seg.Av1.SubDisplay[Sub];
    View.Ivf = Seg.Av1.C.Data;
    View.IvfBytes = Seg.Av1.C.Bytes;
    View.Units = Seg.Av1.Units;
    View.UnitFirst = Seg.Av1.SubStart[Sub];
    View.UnitCount = View.FrameCount;
    View.UnitKind = Seg.Av1.UnitKind;
    View.IndexBase = Base;
    View.DisplayBase = Shown;
    if (Vpda1MaxPass (&View, &M, Why, sizeof (Why)) == 0) {
      Info ("av1: %s: %s", View.Name, Why);
      Test (InitName, 0, Why);
      Conf.Result = VCF_FAIL;
      Conf.Reason = Why;
      goto Done;
    }
    if (Vpda1DecInit (A, &D, &View, &M, Why, sizeof (Why)) == 0) {
      /* 库在布局一层拒绝宽、高、位深或 tile 列数是能力之外（与 -scan 的分类表同一套码），
         记 SKIP 与 unsupported；其余建不起来的记 FAIL。 */
      if ((D.LayoutCode != VCODEC_AV1_LAYOUT_OK) &&
          (VcfClassifyAv1Lib (VCF_AV1_LIB_LAYOUT, D.LayoutCode) == VCF_UNSUPPORTED)) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the library refused the buffer layout: %s = %u (%s)",
                  (D.LayoutField != NULL) ? D.LayoutField : "?", (unsigned)D.LayoutValue,
                  vcodec_av1_layout_reason_name (D.LayoutCode));
        printf ("TEST %s SKIP  %s\n", InitName, ConfWhy);
        Conf.Result = VCF_UNSUPPORTED;
        Conf.Reason = ConfWhy;
      } else {
        Test (InitName, 0, "the decode buffers could not be created (see the INFO lines above)");
        Conf.Result = VCF_FAIL;
        Conf.Reason = "the decode buffers could not be created";
      }
      goto Done;
    }

    VpAv1FileRunSeg (A, &D, &View, &Run);
    Vpda1DecDestroy (A, &D);
    if (Run.Skip != 0) {
      break;   /* 第一帧被库按能力拒绝：余下的子段也不再提交 */
    }
    Base  += Seg.Av1.SubFrames[Sub];
    Shown += Seg.Av1.SubDisplay[Sub];
  }
  VpAv1FileRunEnd (&Run, Digest);

  if (Run.Skip != 0) {
    /* 第一帧被库按能力拒绝：余下的帧没有提交，整段的结论是 unsupported。 */
    Conf.Result = VCF_UNSUPPORTED;
    Conf.Frames = Run.Verdict.OutputFrames;
    Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
    Conf.Expected = Expect->Count;
    Conf.Reason = Run.SkipWhy;
    goto Done;
  }

  /* 判据：逐帧清单与整段摘要都与参照相符才是 pass；两项参照都没有是 decoded；其余 fail。 */
  Verdict = VdcVerdictResult (&Run.Verdict);
  if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
    Result = VCF_FAIL;
  } else if (Verdict > 0) {
    Result = VCF_PASS;
  } else {
    Result = VCF_DECODED;
  }
  Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
  if ((Result == VCF_FAIL) && (Reason == NULL)) {
    if (Run.Verdict.FramesMatch == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u frame(s), the -md5 list holds %u line(s)",
                (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
    } else {
      snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                Run.Verdict.WholeHex, Expect->Whole.Hex);
    }
    Reason = ConfWhy;
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;

Done:
  Vpda1GroupEnd (A, &Ctx);
  VcfWriteConf (&Conf);
  if ((Conf.Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  VcfSegFree (&Seg);
}

/* ---- -hevc -file：逐显示帧的摘要与对照 -------------------------------------------------------------------------- */

/* 一段的解码缓冲与逐帧的中间缓冲。子段各建一次解码缓冲，都留到整段结束：撞出可以跨子段
   （中途的 CRA 不清空待输出表时），旧子段的表面还要读。 */
typedef struct {
  VPDH_DEC       *Dec;        /* 每个子段一份 */
  HPHE_DPB       *Dpb;        /* 每个子段的参考图像表 */
  HPHE_SURFACES  *Pool;       /* 每个子段的表面池：参考图像与待输出的图像都占着表面 */
  uint8_t        *Held;       /* 每个解码序号：表面还占着（既不在 DPB 也不在待输出表时释放） */
  uint32_t        DecCount;   /* 已经建好解码缓冲的子段数 */
  HPHE_SLICE     *Slices;
  HPHE_NAL       *Nals;
  DXVA_Slice_HEVC_Short *Short;
  uint8_t        *Rbsp;
  uint8_t        *StreamCpu;  /* 这一帧的片段排在这里，提交时由 VpdhFrameBegin 拷进码流块 */
  size_t          StreamCap;
} VP_HEVC_FILE_BUF;

/* 一套中间缓冲的分配与释放：项数取自建好的段。返回 1 = 全部拿到。 */
static int
VpHevcFileBufGet (VP_HEVC_FILE_BUF *B, const VCF_HEVC_SEG *Seg, char *Why, size_t Cap)
{
  uint32_t Count = Seg->C.FrameCount;
  size_t   MaxStream = 0u;
  uint32_t I;
  uint32_t J;

  memset (B, 0, sizeof (*B));
  for (I = 0u; I < Count; I++) {
    size_t Total = 0u;

    for (J = 0u; J < Seg->Pic[I].Pic.SliceCount; J++) {
      Total += Seg->Pic[I].Pic.Slices[J].Bytes;
    }
    if (Total > MaxStream) {
      MaxStream = Total;
    }
  }
  /* 码流块按"一张图像的全部片段首尾相接、每片前面换成三字节起始码"取，另留 64 字节补零。 */
  B->StreamCap = MaxStream + 64u;
  B->Dec   = (VPDH_DEC *)calloc (Seg->C.SubSegments, sizeof (B->Dec[0]));
  B->Dpb   = (HPHE_DPB *)calloc (Seg->C.SubSegments, sizeof (B->Dpb[0]));
  B->Pool  = (HPHE_SURFACES *)calloc (Seg->C.SubSegments, sizeof (B->Pool[0]));
  B->Held  = (uint8_t *)calloc (Count, sizeof (B->Held[0]));
  B->Slices = (HPHE_SLICE *)calloc (HPHE_MAX_SLICES, sizeof (B->Slices[0]));
  B->Nals   = (HPHE_NAL *)calloc (HPHE_MAX_SLICES, sizeof (B->Nals[0]));
  B->Short  = (DXVA_Slice_HEVC_Short *)calloc (HPHE_MAX_SLICES, sizeof (B->Short[0]));
  B->Rbsp   = (uint8_t *)malloc (Seg->C.Bytes + 1u);
  B->StreamCpu = (uint8_t *)calloc (1u, B->StreamCap);
  if ((B->Dec == NULL) || (B->Dpb == NULL) || (B->Pool == NULL) || (B->Held == NULL) ||
      (B->Slices == NULL) || (B->Nals == NULL) || (B->Short == NULL) || (B->Rbsp == NULL) ||
      (B->StreamCpu == NULL)) {
    snprintf (Why, Cap, "malloc failed for the slice, NAL, surface or stream tables of %s", Seg->C.Name);
    return 0;
  }
  return 1;
}

static void
VpHevcFileBufFree (VP_HEVC_FILE_BUF *B)
{
  free (B->Dec);
  free (B->Dpb);
  free (B->Pool);
  free (B->Held);
  free (B->Slices);
  free (B->Nals);
  free (B->Short);
  free (B->Rbsp);
  free (B->StreamCpu);
  memset (B, 0, sizeof (*B));
}

/*
 * 一个解码序图像的表面在两种情况下才释放：它不在本子段的参考 DPB 里，也不在输出过程的待输出
 * 表里。撞出之前表面不能被复用（撞出时读的是它当时的内容）。返回 1 = 释放了。
 */
static int
VpHevcFileRelease (VP_HEVC_FILE_BUF *B, const VCF_HEVC_SEG *Seg, const VPDH_FILE_PIC *Pics,
                   const VCS_HEVC_OUTPUT *State, uint32_t Decode)
{
  uint32_t Sub;
  uint32_t I;

  if (B->Held[Decode] == 0u) {
    return 0;
  }
  Sub = Pics[Decode].Sub;
  for (I = 0u; I < B->Dpb[Sub].Count; I++) {
    if ((B->Dpb[Sub].Pic[I].Valid != 0u) && (B->Dpb[Sub].Pic[I].Poc == Seg->Pic[Decode].Pic.Poc)) {
      return 0;
    }
  }
  for (I = 0u; I < State->PendingCount; I++) {
    if (State->Pending[I].Index == Decode) {
      return 0;
    }
  }
  HpheSurfaceRelease (&B->Pool[Sub], Pics[Decode].Surface);
  B->Held[Decode] = 0u;
  return 1;
}

/*
 * -hevc -file：一段磁盘上的 Annex B 码流。建段由 VcfBuild 做（H.265 的分帧与参数集表、
 * C.5.2 的输出过程、IRAP 处尺寸变化时的子段）；解码初始化与逐帧提交沿用 -hevc 组的
 * VpdhDecInit、VpdhFrameBegin 与 VpdhFrameComplete。每张图像撞出时按它所在表面的当前内容算
 * MD5（8 位 NV12、10 位 RK 紧凑 10 位，按一致性窗口裁剪），与 -md5 的清单和 -md5all 的整段
 * 摘要对照，末尾写一行 CONF。跳过的 RASL 不提交、不占表面。
 *
 * 表面从分配起留到它既不在参考 DPB、也不在待输出表里：撞出时读的是它当时的内容，而撞出
 * 之前它不会被分给别的图像。子段的解码缓冲也留到整段结束，撞出跨子段时从旧子段的缓冲读。
 *
 * 某一张被解析器或库拒绝时按分类表记 unsupported 或 parser，并在这一帧停下：余下的帧不提交
 * （它们多半引用被拒的帧），CONF 写出帧序号与原因。
 */
static void
RunHevcFile (APP *A, const VDC_EXPECT *Expect)
{
  VCF_SEG          Seg;
  uint8_t          Digest[VPA_MD5_DIGEST_BYTES];
  VDVH_SEGMENT     View;
  VDVH_FRAME      *Frames = NULL;
  DXVA_PicParams_HEVC *Geom = NULL;
  VPDH_FILE_PIC   *Pics = NULL;
  VPDH_FILE_RUN    Run;
  VCS_HEVC_OUTPUT *State = NULL;
  VCS_HEVC_STEP   *Step = NULL;
  VCS_OUT_PIC     *Out = NULL;
  VCS_HEVC_DPB_CFG Cfg;
  VCF_HEVC_PREP    Prep;
  VP_HEVC_FILE_BUF B;
  VCF_CONF         Conf;
  char             Name[128];
  char             InitName[160];
  char             Why[640];
  char             ConfWhy[640];
  const char      *Reason = NULL;
  uint32_t         Rc;
  uint32_t         Result;
  uint32_t         Count;
  uint32_t         Sub;
  uint32_t         Frame;
  int              FailBefore = g_fail;
  int              Stop = 0;
  int              Verdict;

  Why[0] = '\0';
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_HEVC;
  Conf.FirstBad = VCF_NO_INDEX;
  memset (&B, 0, sizeof (B));

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_HEVC, A->Av1File, VPA_UNIT_IVF, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }
  Count = Seg.Hevc.C.FrameCount;

  if (VpSegmentDevice (A, Seg.Hevc.C.Name) == 0) {
    Test (InitName, 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines above)");
    Conf.Result = VCF_FAIL;
    Conf.Reason = "the device was in error after an earlier group and could not be rebuilt";
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  if (VpHevcFileBufGet (&B, &Seg.Hevc, Why, sizeof (Why)) == 0) {
    Test (InitName, 0, Why);
    Conf.Result = VCF_ERROR;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VpHevcFileBufFree (&B);
    VcfSegFree (&Seg);
    return;
  }
  Frames = (VDVH_FRAME *)calloc (Count, sizeof (Frames[0]));
  Geom   = (DXVA_PicParams_HEVC *)calloc (Seg.Hevc.C.SubSegments, sizeof (Geom[0]));
  Pics   = (VPDH_FILE_PIC *)calloc (Count, sizeof (Pics[0]));
  State  = (VCS_HEVC_OUTPUT *)malloc (sizeof (State[0]));
  Step   = (VCS_HEVC_STEP *)malloc (sizeof (Step[0]));
  Out    = (VCS_OUT_PIC *)calloc (Count, sizeof (Out[0]));
  if ((Frames == NULL) || (Geom == NULL) || (Pics == NULL) || (State == NULL) || (Step == NULL) ||
      (Out == NULL)) {
    snprintf (ConfWhy, sizeof (ConfWhy), "malloc failed for the %u frame, surface and output tables", (unsigned)Count);
    Test (InitName, 0, ConfWhy);
    Conf.Result = VCF_ERROR;
    Conf.Reason = ConfWhy;
    VcfWriteConf (&Conf);
    goto Done;
  }

  /* 每帧的码流长度给解码缓冲定码流块的大小，几何给 VpdhDecInit 用。 */
  for (Frame = 0u; Frame < Count; Frame++) {
    size_t Total = 0u;
    uint32_t J;

    for (J = 0u; J < Seg.Hevc.Pic[Frame].Pic.SliceCount; J++) {
      Total += Seg.Hevc.Pic[Frame].Pic.Slices[J].Bytes;
    }
    Frames[Frame].Bytes = Total;
    Frames[Frame].Poc   = Seg.Hevc.Pic[Frame].Pic.Poc;
    Frames[Frame].Display = Seg.Hevc.Pic[Frame].Pic.PicOutputFlag;
  }
  VcfHevcOutputCfg ((const HPHE_SPS *)Seg.Hevc.Pic[0].Pic.Sps, &Cfg);
  VcsHevcOutputInit (State, &Cfg);
  for (Frame = 0u; Frame < Count; Frame++) {
    VcsHevcOutFromPicture (&Seg.Hevc.Pic[Frame].Pic, &Out[Frame]);
  }
  VpdhFileBegin (&Run, Expect, Seg.Hevc.C.Name, Pics, Count);

  Result = VCF_PASS;
  for (Sub = 0u; (Sub < Seg.Hevc.C.SubSegments) && (Stop == 0); Sub++) {
    const HPHE_SPS *Sps = (const HPHE_SPS *)Seg.Hevc.Pic[Seg.Hevc.SubStart[Sub]].Pic.Sps;
    uint32_t        First = Seg.Hevc.SubStart[Sub];
    uint32_t        Last = (Sub + 1u < Seg.Hevc.C.SubSegments) ? Seg.Hevc.SubStart[Sub + 1u] : Count;
    uint32_t        BitDepth = 8u + Sps->BitDepthLumaMinus8;
    uint32_t        LumaBit;
    uint32_t        ChromaBit;
    VDC_RECT        Rect;

    VdcCropRectHevc (Sps->Width, Sps->Height, Sps->ChromaFormatIdc, Sps->SeparateColourPlaneFlag,
                     Sps->ConfWinLeftOffset, Sps->ConfWinRightOffset, Sps->ConfWinTopOffset,
                     Sps->ConfWinBottomOffset, &Rect);
    /* 10 位的 RK 紧凑 10 位一行按 10 位样本连续排，裁剪起点不一定落在整字节上（例如
       SubWidthC 为 2 时左偏移 1 个偏移单位 = 2 个亮度样本、1 个色度样本 = 10 位）。不能
       静默取错样本：写出对象、偏移与位深，判 error。 */
    if (VdcCropByteAligned ((BitDepth == 10u) ? VDC_LAYOUT_RK10 : VDC_LAYOUT_NV12, Rect.Left,
                            &LumaBit, &ChromaBit) == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy),
                "sub-segment %u: the conformance window crop starts at luma x %u (conf_win_left_offset %u) "
                "which is not on a byte boundary in the compact 10-bit layout (bit depth %u, luma bit offset "
                "%u, chroma bit offset %u); the frame is not hashed or saved",
                (unsigned)Sub, (unsigned)Rect.Left, (unsigned)Sps->ConfWinLeftOffset, (unsigned)BitDepth,
                (unsigned)LumaBit, (unsigned)ChromaBit);
      Test (InitName, 0, ConfWhy);
      Result = VCF_ERROR;
      Reason = ConfWhy;
      Stop = 1;
      break;
    }
    VcfHevcGeometry (Sps, &Geom[Sub]);
    Frames[First].PicParams = (const uint8_t *)&Geom[Sub];
    memset (&View, 0, sizeof (View));
    View.Name        = Seg.Hevc.C.Name;
    View.ProfileIdc  = Seg.Hevc.ProfileIdc;
    View.BitDepth    = BitDepth;
    View.Width       = Rect.Width;
    View.Height      = Rect.Height;
    View.CodedWidth  = Sps->Width;
    View.CodedHeight = Sps->Height;
    View.CtbLog2     = Seg.Hevc.CtbLog2;
    View.Frames      = &Frames[First];
    View.FrameCount  = Count - First;
    Frame            = First;   /* 建不起缓冲时停下，收尾的 INFO 报这一子段的第一帧 */
    if (VpdhDecInit (A, &B.Dec[Sub], &View) == 0) {
      /* 库在布局一层拒绝尺寸、位深或 CTB 是能力之外（与 -scan 的分类表同一套码），记 SKIP
         与 unsupported；其余建不起来的记 FAIL。 */
      if ((B.Dec[Sub].LayoutCode != VCODEC_HEVC_LAYOUT_OK) &&
          (VcfClassifyHevcLib (VCF_HEVC_LIB_LAYOUT, B.Dec[Sub].LayoutCode) == VCF_UNSUPPORTED)) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the library refused the buffer layout: %s = %u (%s)",
                  (B.Dec[Sub].LayoutField != NULL) ? B.Dec[Sub].LayoutField : "?", (unsigned)B.Dec[Sub].LayoutValue,
                  vcodec_hevc_layout_reason_name (B.Dec[Sub].LayoutCode));
        printf ("TEST %s SKIP  %s\n", InitName, ConfWhy);
        Result = VCF_UNSUPPORTED;
        Reason = ConfWhy;
      } else {
        Test (InitName, 0, "the decode buffers could not be created (see the INFO lines above)");
        Result = VCF_FAIL;
        Reason = "the decode buffers could not be created";
      }
      Stop = 1;
      break;
    }
    B.DecCount = Sub + 1u;
    memset (&B.Dpb[Sub], 0, sizeof (B.Dpb[Sub]));
    HpheSurfacesClear (&B.Pool[Sub]);

    for (Frame = First; (Frame < Last) && (Stop == 0); Frame++) {
      const VCF_HEVC_PIC *P = &Seg.Hevc.Pic[Frame];
      const VCS_PICTURE  *Pic = &P->Pic;
      char                FrameName[160];
      uint32_t            J;

      snprintf (FrameName, sizeof (FrameName), "%s-%u", Seg.Hevc.C.Name, (unsigned)Frame);
      if (P->Skip != 0u) {
        Info ("hevc: %s: decode index %u is a RASL picture associated with an IRAP picture that has NoRaslOutputFlag "
              "equal to 1; it is not decoded, not output and takes no surface", FrameName, (unsigned)Frame);
      } else {
        Rc = VcfHevcPrepare (&Seg.Hevc, Frame, 0u, B.Nals, B.Slices, B.Rbsp, Seg.Hevc.C.Bytes + 1u,
                             &B.Dpb[Sub], &B.Pool[Sub], B.Short, B.StreamCpu, B.StreamCap, &Prep,
                             Why, sizeof (Why));
        if (Rc != VCF_PASS) {
          /* Why 由 VcfHevcPrepare 写好，以 "frame <解码序号>:" 开头；-scan 用同一个 Why 写
             CONF-SCAN，因此这里原样写，两种行的原因逐字相同。 */
          Test (FrameName, 0, Why);
          Result = Rc;
          Reason = Why;
          Stop = 1;
          break;
        }
        {
          VDVH_FRAME F;
          uint32_t   LibCode = 0u;

          memset (&F, 0, sizeof (F));
          F.Data       = B.StreamCpu;
          F.Bytes      = Prep.PackedBytes;
          F.PicParams  = (const uint8_t *)&Prep.Params;
          F.Qmatrix    = (Prep.HaveQmatrix != 0u) ? (const uint8_t *)&Prep.Qm : NULL;
          F.Slices     = B.Short;
          F.SliceCount = Prep.SliceCount;
          F.Poc        = Pic->Poc;
          F.Display    = Pic->PicOutputFlag;
          Rc = VpdhFileFrameTest (A, &B.Dec[Sub], &F, FrameName, &Run, Frame, Sub, &Rect,
                                  View.BitDepth, ((Sub == 0u) && (Frame == 0u)) ? 1 : 0, &LibCode,
                                  Why, sizeof (Why));
          if (Run.Pic[Frame].Have != 0) {
            B.Held[Frame] = 1u;
          }
          /* 这一张没进库或被库拒绝（写表核对、参考集、码流容量等）：按分类表定性并停下，
             后面多半引用它，继续只会产生连锁失败。四条判据的不符（栅栏、作业计数、护栏页）
             照内置组继续提交。 */
          if (Run.Stop != 0) {
            if (Rc == VPDH_FILE_LIB) {
              Result = VcfClassifyHevcLib (LibCode, 0u);
            } else {
              Result = VCF_ERROR;   /* 进库之前就放弃：码流装不下、表面号越界 */
            }
            /* 库拒绝与进库之前的放弃：Why 本身不带帧序号，CONF 的 reason= 补上这一帧的解码
               序号（-scan 的 CONF-SCAN 写库拒绝的原句，两者措辞不同但都指这一帧）。 */
            snprintf (ConfWhy, sizeof (ConfWhy), "frame %u: %s", (unsigned)Frame, Why);
            Reason = ConfWhy;
            Stop = 1;
            break;
          }
        }
        /* 当前图解完一律以短期参考进 DPB（8.1.3 第 4 步），子层非参考图（TRAIL_N 等）也一样：
           SLNR 只是不被同一子层的后续图引用，更高子层的图可以引用它（第 3 节的 NOTE）。表面
           的释放等两件事都成立：已离开 DPB（下一帧的 VcfHevcDpbForFrame 按本帧的参考集移出）
           与已输出（不在 C.5.2 的待输出表里），见 VpHevcFileRelease。 */
        {
          HPHE_ERR HErr;

          if (HpheDpbAdd (&B.Dpb[Sub], Prep.Surface, Pic->Poc, 0u, &HErr) != HPHE_OK) {
            snprintf (ConfWhy, sizeof (ConfWhy), "frame %u: the reference list already holds %u picture(s) (%s=%u)",
                      (unsigned)Frame, (unsigned)B.Dpb[Sub].Count, (HErr.Field != NULL) ? HErr.Field : "?",
                      (unsigned)HErr.Value);
            Test (FrameName, 0, ConfWhy);
            Result = VCF_FAIL;
            Reason = ConfWhy;
            Stop = 1;
            break;
          }
        }
      }

      /* C.5.2 的输出过程一步：这一张解码之前与之后撞出的图像按次序哈希。跳过的 RASL 只是
         走一步状态机（不解码、不输出）。 */
      {
        VCS_ERR OErr;

        Rc = (uint32_t)VcsHevcOutputStep (State, &Out[Frame], Frame, Step, &OErr);
        if (Rc != VCS_OK) {
          snprintf (ConfWhy, sizeof (ConfWhy), "frame %u: the output process failed at %s=%u",
                    (unsigned)Frame, (OErr.Field != NULL) ? OErr.Field : "?", (unsigned)OErr.Value);
          Test (FrameName, 0, ConfWhy);
          Result = VCF_ERROR;
          Reason = ConfWhy;
          Stop = 1;
          break;
        }
      }
      VpdhFileEmit (A, &Run, B.Dec, B.DecCount, Step->Emit, Step->EmitCount);
      for (J = 0u; J < Count; J++) {
        (void)VpHevcFileRelease (&B, &Seg.Hevc, Pics, State, J);
      }
    }
  }

  if (Stop == 0) {
    VCS_ERR OErr;

    Rc = (uint32_t)VcsHevcOutputFlush (State, Step, &OErr);
    if (Rc != VCS_OK) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the output process failed at the end of the stream: %s=%u",
                (OErr.Field != NULL) ? OErr.Field : "?", (unsigned)OErr.Value);
      Test (InitName, 0, ConfWhy);
      Result = VCF_ERROR;
      Reason = ConfWhy;
    } else {
      VpdhFileEmit (A, &Run, B.Dec, B.DecCount, Step->Emit, Step->EmitCount);
    }
  } else if (Count > 0u) {
    Info ("hevc: %s: the segment was stopped at decode index %u; the remaining frame(s) were not submitted",
          Seg.Hevc.C.Name, (unsigned)((Frame < Count) ? Frame : Count - 1u));
  }

  VpdhFileEnd (&Run, Digest);
  if (Result == VCF_PASS) {
    /* 判据：逐帧清单与整段摘要都与参照相符才是 pass；两项参照都没有是 decoded；其余 fail。 */
    Verdict = VdcVerdictResult (&Run.Verdict);
    if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
      Result = VCF_FAIL;
    } else if (Verdict > 0) {
      Result = VCF_PASS;
    } else {
      Result = VCF_DECODED;
    }
    Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
    if ((Result == VCF_FAIL) && (Reason == NULL)) {
      if (Run.Verdict.FramesMatch == 0) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u frame(s), the -md5 list holds %u line(s)",
                  (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
      } else {
        snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                  Run.Verdict.WholeHex, Expect->Whole.Hex);
      }
      Reason = ConfWhy;
    }
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;

Done:
  for (Sub = 0u; Sub < B.DecCount; Sub++) {
    VpdhDecDestroy (A, &B.Dec[Sub]);
  }
  VcfWriteConf (&Conf);
  if ((Conf.Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  free (Frames);
  free (Geom);
  free (Pics);
  free (State);
  free (Step);
  free (Out);
  VpHevcFileBufFree (&B);
  VcfSegFree (&Seg);
}

/* ---- -h264 -file：按输出次序输出的帧摘要与对照 ------------------------------------------------------------------ */

/* 一张解码序图像落在哪块表面上、哪个子段，输出次序轮到时按它读回。 */
typedef struct {
  uint32_t Surface;
  uint32_t Sub;
  int      Have;
} VP_H264_SLOT;

/* 一段的结论。Hash 同时算逐帧与整段的 MD5；Verdict 按输出次序与 -md5 的清单对照（没有清单时
   只数输出帧）；FirstBad 是第一张不符的输出帧（从 0 计）；Stop 为 1 表示这一帧被拒、这一段余下
   的帧不提交；Note 是不成对的场的说明（没有时为空）。输出帧的并法见 VcfH264Units。 */
/* 一段里"两场长期位不同"最多写多少行 INFO（DXVA 每帧只有一个长期位，同一个 frame_num 只写一行）；
   其后只计数，段末写合计。去重表另按段内的图像数分配，不受这个上限约束。 */
#define VDC_MIXED_MAX 32u

/* 一段里不存在帧最多写多少行逐张 INFO；其后只计数，段末写合计。 */
#define VDC_NONEXIST_MAX 8u

typedef struct {
  VDC_HASH          Hash;
  VDC_VERDICT       Verdict;
  const VDC_EXPECT *Expect;
  const char       *Name;
  VCF_H264_UNIT    *Units;
  const uint32_t   *Order;
  const uint8_t    *Dropped;     /* 每个输出单元是否被 C.4.4 丢弃，UnitCount 项 */
  uint32_t          UnitCount;
  uint32_t          NextOut;
  uint32_t          FirstBad;
  uint32_t          NonExistTotal;   /* 本段跳号新加的不存在帧合计 */
  uint32_t          NonExistLines;   /* 已写出的逐张 INFO 行数，上限 VDC_NONEXIST_MAX */
  uint32_t         *MixedSeen;       /* 本段出现过"一场长期一场短期"的 frame_num（去重表） */
  uint32_t          MixedCount;      /* 去重表里不同的 frame_num 个数，也就是本段的合计 */
  uint32_t          MixedLines;      /* 已写出的行数，上限 VDC_MIXED_MAX */
  int               Stop;
  char              Why[512];
  char              Note[256];
} VP_H264_FILE_RUN;

/* 一项的失败记进这一段的结论：只在第一处写原因。 */
static void
VpH264FileFail (VP_H264_FILE_RUN *Run, uint32_t OutIndex, const char *Why)
{
  if (Run->FirstBad == VDC_NO_INDEX) {
    Run->FirstBad = OutIndex;
    snprintf (Run->Why, sizeof (Run->Why), "%s", (Why != NULL) ? Why : "the frame failed");
  }
}

/*
 * 被 C.4.4 丢弃的输出单元（IDR 的 no_output_of_prior_pics_flag 为 1 时清空全部帧缓冲）解完即释放
 * 表面：它不再哈希、不占输出序号，表面留给后面的图像。Released 记已释放的单元，同一单元只写一行。
 */
static void
VpH264DropReady (VP_H264_FILE_RUN *Run, uint8_t *Held, uint32_t HeldFirst, uint32_t UnitCount,
                 uint8_t *Released)
{
  uint32_t U;

  for (U = 0u; (Run->Dropped != NULL) && (U < UnitCount); U++) {
    VCF_H264_UNIT *Unit = &Run->Units[U];

    if ((Run->Dropped[U] == 0u) || (Released[U] != 0u) || (Unit->Have == 0)) {
      continue;
    }
    Released[U] = 1u;
    if (Unit->First >= HeldFirst) {
      Held[Unit->First - HeldFirst] = 0u;
    }
    if ((Unit->Second != VCF_NO_INDEX) && (Unit->Second >= HeldFirst)) {
      Held[Unit->Second - HeldFirst] = 0u;
    }
    Info ("h264: %s: output unit of decode index %u dropped (no_output_of_prior_pics_flag=1)", Run->Name,
          (unsigned)Unit->First);
  }
}

/* 一项没有算出摘要（没有提交成功）时仍按输出次序占一个序号。 */
static void
VpH264FileNoDigest (VP_H264_FILE_RUN *Run)
{
  Run->Verdict.OutputFrames++;
  if ((Run->Expect != NULL) && (Run->Expect->HasList != 0)) {
    Run->Verdict.FramesMatch = 0;
    if (Run->Verdict.FirstBad == VDC_NO_INDEX) {
      Run->Verdict.FirstBad = Run->Verdict.OutputFrames - 1u;
    }
  }
}

/* 一个输出帧在表面上的视图：亮度在表面起点，色度在 ChromaOffset，行距取布局；起点与宽高取
   SPS 帧裁剪之后的矩形。场对的两个场写在同一块表面上（上、下场按行交错成一帧），因此第二场
   解完之后整块按这一段的布局读就是参考 YUV 里的一帧。
   布局按这一段 SPS 的位深与色度定：8 位 4:2:0 是 NV12；10 位是 RK 紧凑 10 位（4 个样本占 5
   字节，与 MPP 的 MPP_FMT_YUV420SP_10BIT 同一口径）；单色是 YUV400，只有亮度进摘要（单元不
   写色度平面，那块字节还是提交前的填充值）。 */
static void
VpH264FileView (const VPD_DEC *D, uint32_t Surface, const VDC_RECT *Rect, VDC_FRAME *F)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[Surface].Cpu;
  VDC_FRAME      Whole;

  Whole.Luma   = Base;
  Whole.Chroma = Base + (size_t)D->Layout.Surface.ChromaOffset;
  Whole.Stride = D->Layout.Surface.Stride;
  Whole.Width  = D->Width;
  Whole.Height = D->Height;
  if (D->BitDepth == 10u) {
    Whole.Layout = VDC_LAYOUT_RK10;
  } else {
    Whole.Layout = (D->ChromaFormatIdc == 0u) ? VDC_LAYOUT_MONO : VDC_LAYOUT_NV12;
  }
  VdcFrameCrop (&Whole, Rect, F);
}

/* 一个输出帧的两张图都提交成功才算可以输出（场对的第二场还没解出来时等它）。 */
static void
VpH264UpdateHave (VCF_H264_UNIT *Unit, const VP_H264_SLOT *Slots)
{
  Unit->Have = ((Slots[Unit->First].Have != 0) &&
                ((Unit->Second == VCF_NO_INDEX) || (Slots[Unit->Second].Have != 0))) ? 1 : 0;
}

/*
 * 撞出（输出次序轮到）的输出帧逐个哈希：按输出次序送进逐帧与整段两个上下文、与 -md5 的清单
 * 对照，写一行 INFO；不符时写一行 TEST 与诊断，给了 -save 的目录时把那块表面写成文件。Order 是
 * 建段时 VcfH264OrderAndSplit 按 H.264 附录 C.4 走出来的输出帧次序（输出单元号），Dropped 是同一
 * 遍定下的丢弃表；NextOut 是本段下一个要输出的位置，前面的输出帧还没解出来时就此停下，等它。
 * 这一帧没有表面时仍占一个输出序号。
 */
static void
VpH264EmitReady (APP *A, VP_H264_FILE_RUN *Run, VPD_DEC *Decs, uint32_t DecCount, VP_H264_SLOT *Slots,
                 uint8_t *Held, uint32_t HeldFirst, const VDC_RECT *SubRects)
{
  while (Run->NextOut < Run->UnitCount) {
    uint32_t    UnitIndex = Run->Order[Run->NextOut];
    VCF_H264_UNIT *U = &Run->Units[UnitIndex];
    VP_H264_SLOT *S1 = &Slots[U->First];
    uint32_t    OutIndex = Run->Verdict.OutputFrames;
    char        Name[160];
    char        Hex[VPA_MD5_HEX_BYTES];
    char        Why[640];
    uint8_t     Digest[VPA_MD5_DIGEST_BYTES];
    VDC_FRAME   View;
    VPD_DEC    *D;
    const VDC_RECT *Rect;
    int         Ok = 1;

    if (U->Have == 0) {
      break;
    }
    snprintf (Name, sizeof (Name), "%s-out%u", Run->Name, (unsigned)OutIndex);
    if ((S1->Have == 0) || (S1->Sub >= DecCount)) {
      snprintf (Why, sizeof (Why), "output frame %u is decode index %u, which has no surface: the frame was not "
                "submitted", (unsigned)OutIndex, (unsigned)U->First);
      Test (Name, 0, Why);
      VpH264FileNoDigest (Run);
      VpH264FileFail (Run, OutIndex, Why);
      if (U->First >= HeldFirst) {
        Held[U->First - HeldFirst] = 0u;
      }
      Run->NextOut++;
      continue;
    }
    if ((U->Second != VCF_NO_INDEX) && ((Slots[U->Second].Have == 0) ||
                                        (Slots[U->Second].Surface != S1->Surface))) {
      snprintf (Why, sizeof (Why), "output frame %u: the two fields of the pair (decode indices %u and %u) did not "
                "reach the same surface", (unsigned)OutIndex, (unsigned)U->First, (unsigned)U->Second);
      Test (Name, 0, Why);
      VpH264FileNoDigest (Run);
      VpH264FileFail (Run, OutIndex, Why);
      if (U->First >= HeldFirst) {
        Held[U->First - HeldFirst] = 0u;
        if (U->Second != VCF_NO_INDEX) {
          Held[U->Second - HeldFirst] = 0u;
        }
      }
      Run->NextOut++;
      continue;
    }
    D = &Decs[S1->Sub];
    Rect = &SubRects[S1->Sub];
    VpH264FileView (D, S1->Surface, Rect, &View);
    VdcHashFrame (&Run->Hash, &View, Digest);
    VpaMd5Hex (Digest, Hex);
    Ok = 1;
    if ((Run->Expect != NULL) && (Run->Expect->HasList != 0)) {
      if (OutIndex >= Run->Expect->Count) {
        snprintf (Why, sizeof (Why), "output frame %u has md5 %s, the -md5 list holds %u line(s)",
                  (unsigned)OutIndex, Hex, (unsigned)Run->Expect->Count);
        Ok = 0;
      } else if (strcmp (Hex, Run->Expect->Entries[OutIndex].Hex) != 0) {
        snprintf (Why, sizeof (Why), "output md5 %s differs from the expected %s", Hex,
                  Run->Expect->Entries[OutIndex].Hex);
        Ok = 0;
      }
    }
    VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
    if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
      Info ("%s: conf: output frame %u equals expected frame %u", Run->Name, (unsigned)OutIndex,
            (unsigned)Run->Verdict.FirstBadInWhole);
    }
    Info ("%s: output frame %u: decode index %u%s surface[%u], output md5 %s%s%s", Name, (unsigned)OutIndex,
          (unsigned)U->First, (U->Second != VCF_NO_INDEX) ? " and" : "", S1->Surface, Hex, (Ok != 0) ? "" : ": ",
          (Ok != 0) ? "" : Why);
    if (U->Second != VCF_NO_INDEX) {
      Info ("%s: output frame %u: decode index %u (second field of the pair on surface[%u])", Name,
            (unsigned)OutIndex, (unsigned)U->Second, S1->Surface);
    }
    if (Ok == 0) {
      Test (Name, 0, Why);
      Info ("%s: diag: surface[%u] crc 0x%08X (stride %u, coded %ux%u); rows still at the fill byte 0x%02X: "
            "y %u/%u, uv %u/%u", Name, S1->Surface, VpdSurfaceCrc (D, S1->Surface, D->Width, D->Height),
            D->Layout.Surface.Stride, (unsigned)D->Width, (unsigned)D->Height, VPD_FILL_BYTE,
            VpdFillRows (D, S1->Surface, 0u), VpdPlaneRows (D, 0u),
            VpdFillRows (D, S1->Surface, 1u), VpdPlaneRows (D, 1u));
      if (A->SaveDir[0] != '\0') {
        (void)VpdSaveSurfaceRect (D, S1->Surface, Rect->Left, Rect->Top, Rect->Width, Rect->Height,
                                  A->SaveDir, Name);
      }
      VpH264FileFail (Run, OutIndex, Why);
    }
    if (U->First >= HeldFirst) {
      Held[U->First - HeldFirst] = 0u;
      if (U->Second != VCF_NO_INDEX) {
        Held[U->Second - HeldFirst] = 0u;
      }
    }
    Run->NextOut++;
  }
}

/*
 * -h264 -file：一段磁盘上的 Annex B 码流。建段由 VcfBuild 做（7.4.1.2.4 的分帧、按 id 的参数集表、
 * 附录 C.4 的输出次序与丢弃、IRAP 处尺寸变化时的子段）；解码初始化与逐帧提交沿用 -h264 组的两半帧
 * 函数 VpdDecFrameBegin、VpdDecFrameComplete，每一帧的 DXVA 输入由 VcfH264Prepare 准备（参考标记、
 * 跳号的不存在帧与 MMCO5 的 POC 都在那里做）。输出按建段定下的次序：场对并成一个输出单元（第二场
 * 解完才哈希整帧），不成对的场单独一帧；被 C.4.4 丢弃的单元照常解码、不哈希、解完即释放表面。每帧
 * 按 SPS 的帧裁剪算 NV12 的 MD5，与 -md5 的清单和 -md5all 的整段摘要对照，末尾写一行 CONF。
 *
 * 表面在子段内按"不在参考 DPB 里、也不被还没输出的帧占着"分配：撞出时读的是它当时的内容，而两个场
 * 共写第一场那块表面（提交第二场时不清它）。跳号新加的不存在帧也经同一个函数取号，占到它离开参考
 * DPB 为止（不解码、不提交）。某个子段的解码缓冲都留到整段结束：跨子段的输出次序还在旧子段的表面里。
 *
 * 某一张被解析器或库拒绝时按分类表记 unsupported、parser 或 error，并在这一帧停下：余下的帧不提交
 * （它们多半引用被拒的帧），CONF 写出帧序号与原因。
 */
/*
 * -h264conf：一段的结论。VCF_* 的取值与原因，供分组自己写 TEST 行（-file 方式不看这个）。
 * Frames 是解出的输出帧数。
 */
typedef struct {
  uint32_t Result;
  uint32_t Frames;
  char     Why[640];
} VP_H264_FILE_OUT;

static void
RunH264File (APP *A, const VDC_EXPECT *Expect, VP_H264_FILE_OUT *Out)
{
  VCF_SEG               Seg;
  uint8_t               Digest[VPA_MD5_DIGEST_BYTES];
  VPD_DEC              *Decs = NULL;
  VPH_DPB              *Dpbs = NULL;
  VP_H264_SLOT         *Slots = NULL;
  VDC_RECT             *SubRects = NULL;
  uint8_t              *Held = NULL;
  uint8_t              *Released = NULL;
  uint32_t             *MixedSeen = NULL;
  VPH_SLICE            *Slices = NULL;
  DXVA_Slice_H264_Short *Short = NULL;
  uint8_t              *Rbsp = NULL;
  uint8_t              *StreamCpu = NULL;
  size_t                StreamCap = 0u;
  VP_H264_FILE_RUN      Run;
  VCF_H264_SURFACES     Surf;
  VCF_H264_CHECK        Chk;
  VCF_CONF              Conf;
  char                  Name[128];
  char                  InitName[160];
  char                  Why[640];
  char                  ConfWhy[640];
  const char           *Reason = NULL;
  uint32_t              Rc;
  uint32_t              Result;
  uint32_t              Count;
  uint32_t              DecCount = 0u;
  uint32_t              Sub;
  uint32_t              Frame = 0u;
  uint32_t              HeldFirst = 0u;
  uint32_t              J;
  int                   FailBefore = g_fail;
  int                   Stop = 0;
  int                   Verdict;

  Why[0] = '\0';
  /* 建表失败的分支在 VcfH264CheckStart 之前就 goto Done，Done 无条件 VcfH264CheckFree */
  memset (&Chk, 0, sizeof (Chk));
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_H264;
  Conf.FirstBad = VCF_NO_INDEX;

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_H264, A->Av1File, VPA_UNIT_IVF, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }
  Count = Seg.H264.C.FrameCount;

  if (VpSegmentDevice (A, Seg.H264.C.Name) == 0) {
    Test (InitName, 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines above)");
    Conf.Result = VCF_FAIL;
    Conf.Reason = "the device was in error after an earlier group and could not be rebuilt";
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  Rbsp     = (uint8_t *)malloc (Seg.H264.C.Bytes + 1u);
  Slots    = (VP_H264_SLOT *)calloc (Count, sizeof (Slots[0]));
  Held     = (uint8_t *)calloc (Count, sizeof (Held[0]));
  Released = (uint8_t *)calloc (Seg.H264.UnitCount, sizeof (Released[0]));
  Decs     = (VPD_DEC *)calloc (Seg.H264.C.SubSegments, sizeof (Decs[0]));
  Dpbs     = (VPH_DPB *)calloc (Seg.H264.C.SubSegments, sizeof (Dpbs[0]));
  SubRects = (VDC_RECT *)calloc (Seg.H264.C.SubSegments, sizeof (SubRects[0]));
  Slices   = (VPH_SLICE *)calloc (VPH_MAX_SLICES, sizeof (Slices[0]));
  Short    = (DXVA_Slice_H264_Short *)calloc (VPH_MAX_SLICES, sizeof (Short[0]));
  MixedSeen = (uint32_t *)calloc (Count + 1u, sizeof (MixedSeen[0]));
  if ((Rbsp == NULL) || (Slots == NULL) || (Held == NULL) || (Released == NULL) || (Decs == NULL) ||
      (Dpbs == NULL) || (SubRects == NULL) || (Slices == NULL) || (Short == NULL) ||
      (MixedSeen == NULL)) {
    snprintf (ConfWhy, sizeof (ConfWhy), "malloc failed for the frame, surface and output tables of %u picture(s)",
              (unsigned)Count);
    Test (InitName, 0, ConfWhy);
    Conf.Result = VCF_ERROR;
    Conf.Reason = ConfWhy;
    goto Done;
  }

  if (VcfH264CheckStart (&Chk, &Seg.H264) != VCF_PASS) {
    snprintf (ConfWhy, sizeof (ConfWhy), "malloc(%u) failed for the surface numbers of the second output pass",
              (unsigned)(Seg.H264.UnitCount * sizeof (uint32_t)));
    Test (InitName, 0, ConfWhy);
    Conf.Result = VCF_ERROR;
    Conf.Reason = ConfWhy;
    goto Done;
  }
  Surf.Check = (Chk.Active != 0) ? &Chk : NULL;
  memset (&Run, 0, sizeof (Run));
  Run.Expect    = Expect;
  Run.Name      = Seg.H264.C.Name;
  Run.Units     = Seg.H264.Units;
  Run.Dropped   = Seg.H264.Dropped;
  Run.Order     = Seg.H264.Output;
  Run.UnitCount = Seg.H264.OutputUnits;
  Run.MixedSeen = MixedSeen;
  Run.FirstBad  = VDC_NO_INDEX;
  snprintf (Run.Note, sizeof (Run.Note), "%s", Seg.H264.UnitsNote);
  VdcHashInit (&Run.Hash);
  VdcVerdictBegin (&Run.Verdict, Expect);

  /* 不成对的场：按一帧输出，并写一行说明（CONF 的原因里也写一句）。 */
  for (Frame = 0u; Frame < Seg.H264.UnitCount; Frame++) {
    if (Seg.H264.Units[Frame].LoneField != 0) {
      Info ("h264: %s: decode index %u is a field picture (field_pic_flag=1) with no complementary field of "
            "the same frame_num and PPS next in decoding order; it is output as one frame",
            Seg.H264.C.Name, (unsigned)Seg.H264.Units[Frame].First);
    }
  }

  Result = VCF_PASS;
  for (Sub = 0u; (Sub < Seg.H264.C.SubSegments) && (Stop == 0); Sub++) {
    const VPH_SPS *Sps = (const VPH_SPS *)Seg.H264.Pic[Seg.H264.SubStart[Sub]].Pic.Sps;
    uint32_t       First = Seg.H264.SubStart[Sub];
    uint32_t       Last = (Sub + 1u < Seg.H264.C.SubSegments) ? Seg.H264.SubStart[Sub + 1u] : Count;
    uint32_t       CodedWidth = Sps->PicWidthInMbs * 16u;
    uint32_t       CodedHeight = Sps->FrameHeightInMbs * 16u;
    uint32_t       SurfaceCount = Last - First;
    uint32_t       MaxStream = 0u;
    uint32_t       LumaBit = 0u;
    uint32_t       ChromaBit = 0u;

    VdcCropRectH264 (Sps->Width, Sps->Height, Sps->CropUnitX, Sps->CropUnitY,
                     Sps->FrameCropLeftOffset, Sps->FrameCropTopOffset, &SubRects[Sub]);
    for (Frame = First; Frame < Last; Frame++) {
      uint32_t Total = 0u;

      for (J = 0u; J < Seg.H264.Pic[Frame].Pic.SliceCount; J++) {
        Total += (uint32_t)Seg.H264.Pic[Frame].Pic.Slices[J].Bytes;
      }
      if (Total > MaxStream) {
        MaxStream = Total;
      }
    }
    StreamCap = ((size_t)MaxStream + 64u + 15u) & ~(size_t)15u;
    free (StreamCpu);
    StreamCpu = (uint8_t *)calloc (1u, StreamCap);
    if (StreamCpu == NULL) {
      snprintf (ConfWhy, sizeof (ConfWhy), "calloc(%u) failed for the stream block of sub-segment %u",
                (unsigned)StreamCap, (unsigned)Sub);
      Test (InitName, 0, ConfWhy);
      Result = VCF_ERROR;
      Reason = ConfWhy;
      Stop = 1;
      break;
    }
    if (SurfaceCount > VPD_MAX_SURFACES) {
      SurfaceCount = VPD_MAX_SURFACES;
    }
    Frame = First;   /* 建不起缓冲时停下，收尾的 INFO 报这一子段的第一帧 */
    if (VpdDecInit (A, &Decs[Sub], CodedWidth, CodedHeight, Sps->FrameMbsOnlyFlag,
                    8u + Sps->BitDepthLumaMinus8, Sps->ChromaFormatIdc, (uint32_t)StreamCap,
                    SurfaceCount) == 0) {
      /* 库在布局一层拒绝尺寸或位深是能力之外（与 -scan 的分类表同一套码），记 SKIP 与
         unsupported；其余建不起来的记 FAIL。 */
      if (Decs[Sub].LayoutCode != 0u) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the library refused the buffer layout: %s = %u (%s)",
                  (Decs[Sub].LayoutField != NULL) ? Decs[Sub].LayoutField : "?", (unsigned)Decs[Sub].LayoutValue,
                  vcodec_layout_reason_name (Decs[Sub].LayoutCode));
        printf ("TEST %s SKIP  %s\n", InitName, ConfWhy);
        Result = VCF_UNSUPPORTED;
        Reason = ConfWhy;
      } else {
        Test (InitName, 0, "the decode buffers could not be created (see the INFO lines above)");
        Result = VCF_FAIL;
        Reason = "the decode buffers could not be created";
      }
      Stop = 1;
      break;
    }
    /* 10 位按 RK 紧凑 10 位读：裁剪起点落在整字节上才取得到对的样本（与 HEVC 的一致性窗口同一
       判据）。起点不在整字节上时写出偏移与位深，判 error，这一段不再往下。 */
    if ((8u + Sps->BitDepthLumaMinus8 == 10u) &&
        (VdcCropByteAligned (VDC_LAYOUT_RK10, SubRects[Sub].Left, &LumaBit, &ChromaBit) == 0)) {
      snprintf (ConfWhy, sizeof (ConfWhy),
                "sub-segment %u: the frame crop starts at luma x %u (frame_crop_left_offset %u) which is not "
                "on a byte boundary in the compact 10-bit layout (luma bit offset %u, chroma bit offset %u); "
                "the frame is not hashed or saved", (unsigned)Sub, (unsigned)SubRects[Sub].Left,
                (unsigned)Sps->FrameCropLeftOffset, (unsigned)LumaBit, (unsigned)ChromaBit);
      Test (InitName, 0, ConfWhy);
      Result = VCF_ERROR;
      Reason = ConfWhy;
      Stop = 1;
      break;
    }
    /* 单色与 10 位的输出形状：单元按 YUV400 只写亮度 / 按紧凑 10 位写两个平面，摘要与保存都按它读 */
    if ((Sps->ChromaFormatIdc == 0u) || (Sps->BitDepthLumaMinus8 != 0u)) {
      Info ("h264: %s: sub-segment %u: %u-bit %s, stride %u aligned height %u; %s", Seg.H264.C.Name,
            (unsigned)Sub, (unsigned)(8u + Sps->BitDepthLumaMinus8),
            (Sps->ChromaFormatIdc == 0u) ? "monochrome 4:0:0" : "4:2:0",
            (unsigned)Decs[Sub].Layout.Surface.Stride, (unsigned)Decs[Sub].Layout.Surface.Height,
            (Sps->ChromaFormatIdc == 0u)
              ? "the unit writes luma only (MPP_FMT_YUV400): the chroma plane keeps the fill byte and is not "
                "part of the output md5"
              : "the output is compact 10-bit (4 samples in 5 bytes, MPP_FMT_YUV420SP_10BIT)");
    }
    DecCount = Sub + 1u;
    HeldFirst = First;
    VphDpbInit (&Dpbs[Sub]);
    VcfH264CheckDpb (&Chk, Sps);
    memset (Held, 0, Count);
    memset (&Surf, 0, sizeof (Surf));
    Surf.SurfaceCount = SurfaceCount;
    Surf.Check        = (Chk.Active != 0) ? &Chk : NULL;

    for (Frame = First; (Frame < Last) && (Stop == 0); Frame++) {
      const VCS_PICTURE *Pic = &Seg.H264.Pic[Frame].Pic;
      VCF_H264_UNIT     *U = &Seg.H264.Units[Seg.H264.UnitOf[Frame]];
      VPD_FRAME_IN       In;
      VCF_H264_PREP      Prep;
      char               FrameName[160];
      uint32_t           Surface = 0u;
      uint32_t           LibCode = 0u;
      uint32_t           GotSurface = 0u;
      int                SurfaceOk = 0;
      int                Second = (U->Second == Frame) ? 1 : 0;
      uint32_t           K;

      snprintf (FrameName, sizeof (FrameName), "%s-%u", Seg.H264.C.Name, (unsigned)Frame);
      if (Second != 0) {
        Surface = U->Surface;   /* 场对的第二场写进第一场那块表面 */
      } else if (VcfH264PickSurface (&Dpbs[Sub], Held, First, Last, Frame, SurfaceCount, &Surface, Why,
                                     sizeof (Why)) == 0) {
        Test (FrameName, 0, Why);
        Result = VCF_FAIL;
        Reason = Why;
        Stop = 1;
        break;
      }
      Surf.SurfaceCount = SurfaceCount;
      Rc = VcfH264CheckBegin (&Chk, &Seg.H264, Frame, &Dpbs[Sub], ConfWhy, sizeof (ConfWhy));
      if (Rc != VCF_PASS) {
        Test (FrameName, 0, ConfWhy);
        Result = VCF_ERROR;
        Reason = ConfWhy;
        Stop = 1;
        break;
      }
      Rc = VcfH264Prepare (&Seg.H264, Frame, &Dpbs[Sub], Surface, Slices, Short, Rbsp, Seg.H264.C.Bytes + 1u,
                           StreamCpu, StreamCap, &Prep, &Surf, Why, sizeof (Why));
      if (Rc != VCF_PASS) {
        /* Why 由 VcfH264Prepare 写好，以 "frame <解码序号>:" 开头；-scan 用同一个 Why 写
           CONF-SCAN，因此这里原样写，两种行的原因逐字相同。 */
        Test (FrameName, 0, Why);
        Result = Rc;
        Reason = Why;
        Stop = 1;
        break;
      }
      if (Second == 0) {
        U->Surface = Surface;
      }
      /* 走读两遍一致：这一张的撞出、丢弃与不存在帧数都要与建段表相同，否则输出次序与序号会错位 */
      Rc = VcfH264CheckPicture (&Chk, &Seg.H264, Frame, Surface, Surf.NewCount, &Prep.Info, &Dpbs[Sub], ConfWhy,
                                sizeof (ConfWhy));
      if (Rc != VCF_PASS) {
        Test (FrameName, 0, ConfWhy);
        Result = VCF_ERROR;
        Reason = ConfWhy;
        Stop = 1;
        break;
      }
      /* 跳号新加的不存在帧：同一段只写前 8 行逐张（解码序号、frame_num、表面号），其后只计数，
         段末写一行合计（8.2.5.2 的每一帧都占一块表面） */
      for (K = 0u; (K < Surf.NewCount) && (K < VCF_H264_INFO_PAIRS) &&
                  (Run.NonExistLines < VDC_NONEXIST_MAX); K++) {
        Info ("h264: %s: decode index %u: non-existing frame_num %u takes surface %u", Seg.H264.C.Name,
              (unsigned)Frame, (unsigned)Surf.NewFrameNum[K], (unsigned)Surf.NewSurface[K]);
        Run.NonExistLines++;
      }
      Run.NonExistTotal += Surf.NewCount;
      /* 两场长期位不同（DXVA 每帧只有一个长期位）：同一段里同一个 frame_num 只写一次 */
      for (J = 0u; J < Prep.Info.MixedCount; J++) {
        uint32_t Num = Prep.Info.MixedFrameNum[J];
        int      Seen = 0;

        for (K = 0u; K < Run.MixedCount; K++) {
          if (Run.MixedSeen[K] == Num) {
            Seen = 1;
            break;
          }
        }
        if (Seen != 0) {
          continue;
        }
        /* 同一原因只在第一次出现时写行：前 VDC_MIXED_MAX 个写行，其后只计数；去重表按段内
           图像数给足，合计因此是真正不同的 frame_num 个数 */
        Run.MixedSeen[Run.MixedCount] = Num;
        Run.MixedCount++;
        if (Run.MixedLines < VDC_MIXED_MAX) {
          Run.MixedLines++;
          Info ("h264: %s: decode index %u: frame_num %u has one long-term and one short-term field",
                Seg.H264.C.Name, (unsigned)Frame, (unsigned)Num);
        }
      }
      memset (&In, 0, sizeof (In));
      In.Pic            = &Prep.Params;
      In.Qm             = &Prep.Qm;
      In.Slices         = Short;
      In.SliceCount     = Prep.SliceCount;
      In.StreamCpu      = StreamCpu;
      In.StreamLength   = Prep.PackedBytes;
      In.TimeoutThreshold = 0u;
      In.FieldCoded     = Pic->FieldPicFlag;
      In.KeepSurface    = Second;
      Rc = VpdFileFrameTest (A, &Decs[Sub], &In, FrameName, &LibCode, Why, sizeof (Why), &GotSurface,
                             &SurfaceOk);
      if (SurfaceOk != 0) {
        Slots[Frame].Surface = GotSurface;
        Slots[Frame].Sub     = Sub;
        Slots[Frame].Have    = 1;
        Held[Frame - First]  = (uint8_t)(GotSurface + 1u);
      }
      VpH264UpdateHave (U, Slots);
      if ((Rc == VPD_FILE_LIB) || (Rc == VPD_FILE_EARLY)) {
        Result = (Rc == VPD_FILE_LIB) ? VcfClassifyH264Lib (LibCode) : VCF_ERROR;
        /* Why 本身不带帧序号：CONF 的 reason= 补上这一帧的解码序号。H.264 的输出次序在这一帧
           之后才定（还有已解未输出的帧排在它前面），定位不到输出帧，first_bad 因此写 -。 */
        snprintf (ConfWhy, sizeof (ConfWhy), "frame %u: %s", (unsigned)Frame, Why);
        Reason = ConfWhy;
        Stop = 1;
        break;
      }
      if (Rc == VPD_FILE_CRITERIA) {
        VpH264FileFail (&Run, Run.Verdict.OutputFrames, Why);
      }
      /* 被 C.4.4 丢弃的输出单元解完即释放表面：不哈希、不占输出序号 */
      VpH264DropReady (&Run, Held, First, Seg.H264.UnitCount, Released);
      VpH264EmitReady (A, &Run, Decs, DecCount, Slots, Held, First, SubRects);
    }
    /* 子段结束：第二遍把输出 DPB 撞完，最后一段另核次序表与丢弃表是否都核过 */
    if (Stop == 0) {
      Rc = VcfH264CheckFlush (&Chk, &Seg.H264, (Last > 0u) ? (Last - 1u) : 0u,
                              (Sub + 1u == Seg.H264.C.SubSegments) ? 1u : 0u, ConfWhy,
                              sizeof (ConfWhy));
      if (Rc != VCF_PASS) {
        Test (InitName, 0, ConfWhy);
        Result = VCF_ERROR;
        Reason = ConfWhy;
        Stop = 1;
        break;
      }
    }
  }

  /* 全部解完之后把还没走的输出帧走完（每个子段的最后一帧之后已经走过一遍，这里是兜底）。
     被拒停下时不再往前：后面的帧没解，按次序挡在前面的输出帧也无法输出。 */
  if (Stop == 0) {
    VpH264EmitReady (A, &Run, Decs, DecCount, Slots, Held, HeldFirst, SubRects);
  } else if (Count > 0u) {
    Info ("h264: %s: the segment was stopped at decode index %u; the remaining frame(s) were not submitted",
          Seg.H264.C.Name, (unsigned)((Frame < Count) ? Frame : Count - 1u));
  }
  if (Run.NonExistTotal != 0u) {
    Info ("h264: %s: %u non-existing frame(s) took a surface (at most %u line(s) were written per "
          "segment; after that only counted)", Seg.H264.C.Name, (unsigned)Run.NonExistTotal,
          (unsigned)VDC_NONEXIST_MAX);
  }
  if (Run.MixedCount != 0u) {
    Info ("h264: %s: %u frame_num(s) had one long-term and one short-term field (at most %u line(s) were "
          "written; after that only counted)", Seg.H264.C.Name, (unsigned)Run.MixedCount,
          (unsigned)VDC_MIXED_MAX);
  }

  VdcHashStreamFinal (&Run.Hash, Digest);
  VdcVerdictEnd (&Run.Verdict, Expect, Digest);
  if (Result == VCF_PASS) {
    /* 判据：逐帧清单与整段摘要都与参照相符才是 pass；两项参照都没有是 decoded；其余 fail。 */
    Verdict = VdcVerdictResult (&Run.Verdict);
    if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
      Result = VCF_FAIL;
    } else if (Verdict > 0) {
      Result = VCF_PASS;
    } else {
      Result = VCF_DECODED;
    }
    Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
    if ((Result == VCF_FAIL) && (Reason == NULL)) {
      if (Run.Verdict.FramesMatch == 0) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u frame(s), the -md5 list holds %u line(s)",
                  (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
      } else {
        snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                  Run.Verdict.WholeHex, Expect->Whole.Hex);
      }
      Reason = ConfWhy;
    }
    if (Run.Note[0] != '\0') {
      Reason = Run.Note;   /* 不成对的场：结论不改，原因里注明 */
    }
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;

Done:
  if (Out != NULL) {
    Out->Result = Conf.Result;
    Out->Frames = Conf.Frames;
    snprintf (Out->Why, sizeof (Out->Why), "%s", (Conf.Reason != NULL) ? Conf.Reason : "");
  }
  for (Sub = 0u; Sub < DecCount; Sub++) {
    VpdDecDestroy (A, &Decs[Sub]);
  }
  VcfWriteConf (&Conf);
  if ((Conf.Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  VcfH264CheckFree (&Chk);
  free (Rbsp);
  free (Slots);
  free (Held);
  free (Released);
  free (MixedSeen);
  free (Decs);
  free (Dpbs);
  free (SubRects);
  free (StreamCpu);
  free (Slices);
  free (Short);
  VcfSegFree (&Seg);
}

/* ---- -h264conf：H.264 一致性集里的单色两段与 10 位两段 --------------------------------------------------------- */

/* 四段的段名、目录内的相对路径与官方给出的参数（JVT 一致性包的 readme 与 .txt）：单色两段是 CIF 352x288、
   100 帧、High profile、chroma_format_idc 为 0；10 位两段是 1920x1088、4:2:0，bit_depth_luma_minus8 与
   bit_depth_chroma_minus8 都是 2，第一段只有 I 切片。码流不内置（单色两段各 1.8 MB 上下，10 位的一段近
   100 MB），由 -h264conf <目录> 给出磁盘上的目录：先按段名找子目录里的那一份，找不到再按下面 Rel 的
   文件名的在目录里平铺的那一份（JVT 的 zip 解出来就是平铺的）。 */
typedef struct {
  const char *Name;
  const char *Rel;
  const char *Note;
} VP_H264_CONF_SEG;

static const VP_H264_CONF_SEG k_h264Conf[] = {
  { "HPCAMOLQ_BRCM_B", "HPCAMOLQ_BRCM_B/HPCAMOLQ_BRCM_B.264",
    "JVT-L047d11 Foreman CIF 352x288, 100 frames, High profile, chroma_format_idc 0 (monochrome)" },
  { "HPCVMOLQ_BRCM_B", "HPCVMOLQ_BRCM_B/HPCVMOLQ_BRCM_B.264",
    "JVT-L047d11 CIF 352x288, 100 frames, High profile, chroma_format_idc 0 (monochrome)" },
  { "FREH10-1", "FREH10-1/WB_10bit_QP21_I-Only_1920x1088.264",
    "FRExt 10-bit 4:2:0 1920x1088, I slices only, bit_depth_luma_minus8 2" },
  { "FREH10-2", "FREH10-2/WB_10bit_QP21_1920x1088.264",
    "FRExt 10-bit 4:2:0 1920x1088, I, P and B slices, bit_depth_luma_minus8 2" },
};

#define VP_H264_CONF_COUNT ((uint32_t)(sizeof (k_h264Conf) / sizeof (k_h264Conf[0])))

/* JVT 一致性包解出来的码流是平铺的（一个 zip 里就是 <段名>.264 与 10 位那两段的
   WB_10bit_*.264），不按段名分子目录。k_h264Conf 的 Rel 先按子目录找（与 board-checks.psd1 里
   写的前提一致），找不到再按文件名的最后一段在同一个目录里找一层。返回找到的路径写进 Path，
   没找到时 Path 里留的是子目录那条（要写进 SKIP 行）。 */
static int
VpH264ConfFind (const char *Dir, const char *Rel, char *Path, size_t Cap)
{
  const char *Base = strrchr (Rel, '/');
  FILE       *Fp;

  Base = (Base != NULL) ? (Base + 1) : Rel;
  snprintf (Path, Cap, "%s/%s", Dir, Rel);
  Fp = fopen (Path, "rb");
  if (Fp != NULL) {
    fclose (Fp);
    return 1;
  }
  snprintf (Path, Cap, "%s/%s", Dir, Base);
  Fp = fopen (Path, "rb");
  if (Fp != NULL) {
    fclose (Fp);
    return 1;
  }
  snprintf (Path, Cap, "%s/%s", Dir, Rel);
  return 0;
}

/*
 * -h264conf：按 k_h264Conf 逐段解码，每段一行 TEST。解码走 -h264 -file 的同一条路径（建段、附录 C.4 的
 * 输出次序、逐帧提交与判据）；没有逐帧参照，结论记 decoded 时同样算通过。
 *   TEST h264conf-<段名> PASS   解完 Frames 帧（帧数写在前一行 INFO）
 *   TEST h264conf-<段名> SKIP   寄存器库按能力之外拒绝（色度不是 4:2:0 与 4:0:0、位深不是 8 与 10、
 *                               单色而位深不是 8、FMO）：原因照抄库里那句，本表四段不落在这里
 *   TEST h264conf-<段名> FAIL   其它（解析器拒绝、提交失败、设备出错）
 * 目录里没有这一段时写 SKIP 并给出找过的两条路径（子目录那条与平铺的文件名），不影响其它段。
 */
static void
RunH264ConfGroup (APP *A, const char *Dir)
{
  VDC_EXPECT       Empty;
  VP_H264_FILE_OUT Out;
  char             Path[VP_PATH_ARG];
  char             Name[96];
  uint32_t         I;

  memset (&Empty, 0, sizeof (Empty));
  for (I = 0u; I < VP_H264_CONF_COUNT; I++) {
    snprintf (Name, sizeof (Name), "h264conf-%s", k_h264Conf[I].Name);
    Info ("h264conf: %s: %s", k_h264Conf[I].Name, k_h264Conf[I].Note);
    if (VpH264ConfFind (Dir, k_h264Conf[I].Rel, Path, sizeof (Path)) == 0) {
      const char *Base = strrchr (k_h264Conf[I].Rel, '/');

      Base = (Base != NULL) ? (Base + 1) : k_h264Conf[I].Rel;
      printf ("TEST %s SKIP  the stream is not in the directory given by -h264conf: %s (nor as %s/%s)\n",
              Name, Path, Dir, Base);
      continue;
    }
    snprintf (A->Av1File, sizeof (A->Av1File), "%s", Path);
    memset (&Out, 0, sizeof (Out));
    RunH264File (A, &Empty, &Out);
    if ((Out.Result == VCF_PASS) || (Out.Result == VCF_DECODED)) {
      Info ("h264conf: %s: %u frame(s) decoded", k_h264Conf[I].Name, (unsigned)Out.Frames);
      Test (Name, 1, NULL);
    } else if (Out.Result == VCF_UNSUPPORTED) {
      printf ("TEST %s SKIP  %s\n", Name, (Out.Why[0] != '\0') ? Out.Why : "the library refused the stream");
    } else {
      Test (Name, 0, (Out.Why[0] != '\0') ? Out.Why : "the segment did not decode");
    }
  }
  A->Av1File[0] = '\0';
}

/* 前提（适配器、节点 1、上下文、日志、命令缓冲）不通时四段各写一行 SKIP，段表与 RunH264ConfGroup 同一份。 */
static void
VpH264ConfSkipLines (void)
{
  uint32_t I;

  for (I = 0u; I < VP_H264_CONF_COUNT; I++) {
    printf ("TEST h264conf-%s SKIP  a precondition test did not pass\n", k_h264Conf[I].Name);
  }
}

#endif /* VDECPROBE_FILEDEC_H */
