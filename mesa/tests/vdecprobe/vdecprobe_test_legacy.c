/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_legacy.c：旧格式组：MPEG-1/2 与 MPEG-4 Part 2、VP8、JPEG 的 Host 解析与文件建段及参照比较
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunLegacy 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * MPEG-1/2 与 MPEG-4 Part 2 的主机侧解析（vdecprobe_mpeg2.h、vdecprobe_mpeg4.h）用五段 MPEG-1/2 与两段 MPEG-4
 * 内置码流（真实码流）逐幅遍历，与生成脚本独立算出的逐图像表逐项核对，另核图像参数、量化矩阵与
 * 第一片各字段及拼出的 VOL；VDPU121 作业状态的判定按状态字各位输入一遍；输出比对核对块数、CRC32
 * 与块样本和的取法及容差。文件一侧的建段用真实码流核对 MPEG-1/2、MPEG-4 Part 2、VP8 与 JPEG。
 * vdecprobe_mpeg2es.h 含非 inline 的 static 函数，只能由本文件包含。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_test_conf_priv.h"
#include "vdecprobe_mpeg2es.h"     /* -d3d11mf/-d3d9mf 的 MPEG-2 项：内置码流与逐帧 PSNR */
#include "vdecprobe_mpeg2.h"       /* MPEG-1/2 的主机侧解析、VDPU121 作业状态与输出比对 */
#include "vdecprobe_mpeg4.h"       /* MPEG-4 Part 2 的主机侧解析 */
#include "vdecprobe_mpeg2_vectors.h"
#include "vdecprobe_mpeg4_vectors.h"

/* ---- MPEG-2 项的纯逻辑（vdecprobe_mpeg2es.h）-------------------------------------------------------------------- */

/* PSNR 对已知差值的三块数据。完全相同回上限（VPD_MPEG2_PSNR_MAX）；每字节差 1 的两块均方是 1，
   PSNR = 20*log10(255) = 48.1308 dB；四字节混合差（0,1,2,3 对 1,3,2,5：差值 1,2,0,2、平方和 9、
   均方 2.25）是 10*log10(65025/2.25) = 44.6090 dB。 */
static void
TestMpeg2Psnr (void)
{
  static const uint8_t kA[4] = { 0u, 1u, 2u, 3u };
  static const uint8_t kB[4] = { 1u, 3u, 2u, 5u };
  uint8_t a[64];
  uint8_t b[64];
  double v;

  g_why[0] = '\0';
  memset (a, 0x5Au, sizeof (a));
  memcpy (b, a, sizeof (b));
  v = Mpeg2Psnr (a, b, sizeof (a));
  if (v != VPD_MPEG2_PSNR_MAX) {
    Why ("two identical planes: psnr %.4f, expected the upper limit %g", v, VPD_MPEG2_PSNR_MAX);
    Expect ("mpeg2-psnr-equal-max", 0);
  } else {
    Expect ("mpeg2-psnr-equal-max", 1);
  }

  memset (a, 0x00u, sizeof (a));
  memset (b, 0x01u, sizeof (b));
  v = Mpeg2Psnr (a, b, sizeof (a));
  if ((v < 48.1308 - 0.001) || (v > 48.1308 + 0.001)) {
    Why ("per-byte diff 1: psnr %.4f dB, expected 48.1308", v);
    Expect ("mpeg2-psnr-diff-1", 0);
  } else {
    Expect ("mpeg2-psnr-diff-1", 1);
  }

  v = Mpeg2Psnr (kA, kB, 4u);
  if ((v < 44.6090 - 0.001) || (v > 44.6090 + 0.001)) {
    Why ("mixed diffs (sse 9 over 4 samples): psnr %.4f dB, expected 44.6090", v);
    Expect ("mpeg2-psnr-mixed", 0);
  } else {
    Expect ("mpeg2-psnr-mixed", 1);
  }
}

/* 内置码流的完整性：序列头在前 16 字节里（前 16 字节取自生成脚本的输出），序列头里的宽高与两个
   常量一致，整段恰有 VPD_MPEG2_PICTURES 个图像起始码（00 00 01 00），样本表 k_mpeg2EsPic 的第 0 项
   是 0、其后递增、每项（除第 0 项外）都落在图像起始码上、末项等于总字节数。 */
static void
TestMpeg2Es (void)
{
  static const uint8_t kFirst16[16] = {
    0x00, 0x00, 0x01, 0xb3, 0x2c, 0x80, 0xe8, 0x13,
    0xff, 0xff, 0xe0, 0x18, 0x00, 0x00, 0x01, 0xb5
  };
  unsigned Pics[VPD_MPEG2_PICTURES + 1u];
  unsigned Npic = 0u;
  unsigned W, H;
  unsigned I = 0u;
  int Ok = 1;

  g_why[0] = '\0';
  if (memcmp (k_mpeg2Es, kFirst16, sizeof (kFirst16)) != 0) {
    Why ("the first 16 bytes are not the sequence header the generator wrote");
    Ok = 0;
  }
  W = (((unsigned)k_mpeg2Es[4] << 4) | (k_mpeg2Es[5] >> 4)) & 0xFFFu;
  H = ((((unsigned)k_mpeg2Es[5] & 0xFu) << 8) | k_mpeg2Es[6]) & 0xFFFu;
  if ((W != VPD_MPEG2_WIDTH) || (H != VPD_MPEG2_HEIGHT)) {
    Why ("the sequence header says %ux%u, the constants are %ux%u", W, H, (unsigned)VPD_MPEG2_WIDTH,
         (unsigned)VPD_MPEG2_HEIGHT);
    Ok = 0;
  }
  while ((I + 4u <= sizeof (k_mpeg2Es)) && (Npic < VPD_MPEG2_PICTURES + 1u)) {
    if ((k_mpeg2Es[I] == 0u) && (k_mpeg2Es[I + 1u] == 0u) && (k_mpeg2Es[I + 2u] == 1u) &&
        (k_mpeg2Es[I + 3u] == 0x00u)) {
      Pics[Npic] = I;
      Npic++;
      I += 3u;
    } else {
      I++;
    }
  }
  if (Npic != (unsigned)VPD_MPEG2_PICTURES) {
    Why ("%u picture start code(s), expected exactly %d", Npic, VPD_MPEG2_PICTURES);
    Ok = 0;
  }
  if (k_mpeg2EsPic[0] != 0u) {
    Why ("k_mpeg2EsPic[0] is %u, expected 0 (sample 0 starts at the sequence header)", (unsigned)k_mpeg2EsPic[0]);
    Ok = 0;
  }
  for (I = 0u; (I < (unsigned)VPD_MPEG2_PICTURES) && (Ok != 0); I++) {
    if (k_mpeg2EsPic[I + 1u] <= k_mpeg2EsPic[I]) {
      Why ("k_mpeg2EsPic[%u] (%u) does not come after [%u] (%u)", (unsigned)(I + 1u),
           (unsigned)k_mpeg2EsPic[I + 1u], (unsigned)I, (unsigned)k_mpeg2EsPic[I]);
      Ok = 0;
    } else if (I >= 1u) {
      const uint8_t *P = k_mpeg2Es + k_mpeg2EsPic[I];

      if ((P[0] != 0u) || (P[1] != 0u) || (P[2] != 1u) || (P[3] != 0x00u)) {
        Why ("sample %u does not start at a picture start code (00 00 01 00)", (unsigned)I);
        Ok = 0;
      }
    }
  }
  if (k_mpeg2EsPic[VPD_MPEG2_PICTURES] != sizeof (k_mpeg2Es)) {
    Why ("k_mpeg2EsPic[%d] is %u, expected the total %u bytes", VPD_MPEG2_PICTURES,
         (unsigned)k_mpeg2EsPic[VPD_MPEG2_PICTURES], (unsigned)sizeof (k_mpeg2Es));
    Ok = 0;
  }
  Expect ("mpeg2-es-picture-table", Ok);
}

/* ---- MPEG-1/2 与 MPEG-4 Part 2 的主机侧解析、作业状态与输出比对（vdecprobe_mpeg2.h、vdecprobe_mpeg4.h）--------------------------- */

static VLM2_PIC g_tPic2;

/* 五段 MPEG-1/2 内置码流（真实码流）逐幅遍历：每幅的类型、结构、第二场、跳过、三个表面号、片数、第一片偏移与
   字节数、完成的输出帧号都与生成脚本独立算出的逐图像表相同，图像数与输出帧数也相同，遍历以"完了"结束。 */
static void
TestLegacyMpeg2Walk (void)
{
  uint32_t S;

  for (S = 0u; S < VLM2_SEGMENT_COUNT; S++) {
    const VLM2_VEC_SEGMENT *Seg = &k_vlm2_segments[S];
    VLM2_WALK               W;
    char                    Name[96];
    char                    Err[400];
    uint32_t                N = 0u;
    int                     Rc;
    int                     Ok = 1;

    g_why[0] = '\0';
    snprintf (Name, sizeof (Name), "legacy-m2-walk-%s", Seg->Name);
    Vlm2WalkInit (&W, Seg->Es, Seg->EsBytes);
    while ((Ok != 0) && ((Rc = Vlm2Next (&W, &g_tPic2, Err, sizeof (Err))) == 1)) {
      const VLM2_VEC_PIC *E = &Seg->Pics[(N < Seg->Pictures) ? N : 0u];

      if (N >= Seg->Pictures) {
        Why ("picture %u is beyond the %u pictures of the table", (unsigned)N, (unsigned)Seg->Pictures);
        Ok = 0;
        break;
      }
      Ok = Ok && ExpectU32 ("type", (uint32_t)(uint8_t)g_tPic2.Type, (uint32_t)(uint8_t)E->Type);
      Ok = Ok && ExpectU32 ("structure", g_tPic2.Structure, E->Structure);
      Ok = Ok && ExpectU32 ("second field", g_tPic2.SecondField, E->SecondField);
      Ok = Ok && ExpectU32 ("skip", g_tPic2.Skip, E->Skip);
      Ok = Ok && ExpectU32 ("surface", g_tPic2.Surface & 0xFFFFu, E->Surface);
      Ok = Ok && ExpectU32 ("forward", g_tPic2.Pp.wForwardRefPictureIndex, E->Fwd);
      Ok = Ok && ExpectU32 ("backward", g_tPic2.Pp.wBackwardRefPictureIndex, E->Bwd);
      Ok = Ok && ExpectU32 ("slices", g_tPic2.SliceCount, E->Slices);
      Ok = Ok && ExpectU32 ("first slice", g_tPic2.StreamOffset, E->First);
      Ok = Ok && ExpectU32 ("bytes", g_tPic2.StreamBytes, E->Bytes);
      Ok = Ok && ExpectU32 ("output frame", g_tPic2.OutIndex & 0xFFFFu, Seg->PicOut[N]);
      if (Ok == 0) {
        char Tmp[256];

        snprintf (Tmp, sizeof (Tmp), "picture %u: %s", (unsigned)N, g_why);
        snprintf (g_why, sizeof (g_why), "%s", Tmp);
      }
      N++;
    }
    if ((Ok != 0) && (Rc != 0)) {
      Why ("the walk stopped with %d: %s", Rc, Err);
      Ok = 0;
    }
    Ok = Ok && ExpectU32 ("pictures", N, Seg->Pictures);
    Ok = Ok && ExpectU32 ("frames", W.OutCount, Seg->Frames);
    Expect (Name, Ok);
  }
}

/* 取一段的第 Index 幅图像（解码次序）。回 1 = 取到。 */
static int
LegacyM2Pic (const char *Seg, uint32_t Index)
{
  uint32_t S;
  char     Err[400];

  for (S = 0u; S < VLM2_SEGMENT_COUNT; S++) {
    if (strcmp (k_vlm2_segments[S].Name, Seg) == 0) {
      VLM2_WALK W;

      Vlm2WalkInit (&W, k_vlm2_segments[S].Es, k_vlm2_segments[S].EsBytes);
      while (Vlm2Next (&W, &g_tPic2, Err, sizeof (Err)) == 1) {
        if (g_tPic2.Index == Index) {
          return 1;
        }
      }
    }
  }
  Why ("%s has no picture %u", Seg, (unsigned)Index);
  return 0;
}

/* 逐字段：期望值取自生成脚本的独立解析（vdecprobe_mpeg2_gen.py，按语法从码流直接读图像头、图像编码扩展与第一片的片头）。
   一行一幅：段、图像号、f_code、PCE、宽高（宏块数减 1）、picture_structure、第二场、帧内、后向预测、第一片的
   垂直位置、量化码与 wMBbitOffset（MPEG-2 的 sony-ct3 第一片带一个 extra_information_slice 字节：32 + 5 + 9 + 1）。 */
static void
TestLegacyMpeg2Fields (void)
{
  uint32_t I;
  uint32_t S;
  int      Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; (Ok != 0) && (I < VLM2_FIELD_COUNT); I++) {
    const VLM2_VEC_FIELD         *C = &k_vlm2FieldCases[I];
    const DXVA_PictureParameters *Pp = &g_tPic2.Pp;
    uint32_t                      K;

    if (LegacyM2Pic (C->Seg, C->Index) == 0) {
      Ok = 0;
      break;
    }
    Ok = Ok && ExpectU32 ("wBitstreamFcodes", Pp->wBitstreamFcodes, C->Fcodes);
    Ok = Ok && ExpectU32 ("wBitstreamPCEelements", Pp->wBitstreamPCEelements, C->Pce);
    Ok = Ok && ExpectU32 ("wPicWidthInMBminus1", Pp->wPicWidthInMBminus1, C->WidthM1);
    Ok = Ok && ExpectU32 ("wPicHeightInMBminus1", Pp->wPicHeightInMBminus1, C->HeightM1);
    Ok = Ok && ExpectU32 ("bPicStructure", Pp->bPicStructure, C->Structure);
    Ok = Ok && ExpectU32 ("bSecondField", Pp->bSecondField, C->Second);
    Ok = Ok && ExpectU32 ("bPicIntra", Pp->bPicIntra, C->Intra);
    Ok = Ok && ExpectU32 ("bPicBackwardPrediction", Pp->bPicBackwardPrediction, C->Backward);
    Ok = Ok && ExpectU32 ("bChromaFormat", Pp->bChromaFormat, 1u);
    Ok = Ok && ExpectU32 ("bPicScanMethod", Pp->bPicScanMethod, (C->Pce >> 6) & 1u);
    Ok = Ok && ExpectU32 ("bMVprecisionAndChromaRelation", Pp->bMVprecisionAndChromaRelation, 0u);
    Ok = Ok && ExpectU32 ("bMacroblockWidthMinus1", Pp->bMacroblockWidthMinus1, 15u);
    Ok = Ok && ExpectU32 ("bBPPminus1", Pp->bBPPminus1, 7u);
    Ok = Ok && ExpectU32 ("slice[0].wVerticalPosition", g_tPic2.Slices[0].wVerticalPosition, C->Row);
    Ok = Ok && ExpectU32 ("slice[0].wQuantizerScaleCode", g_tPic2.Slices[0].wQuantizerScaleCode, C->Quant);
    Ok = Ok && ExpectU32 ("slice[0].wMBbitOffset", g_tPic2.Slices[0].wMBbitOffset, C->MbBit);
    Ok = Ok && ExpectU32 ("slice[0].dwSliceDataLocation", g_tPic2.Slices[0].dwSliceDataLocation, 0u);
    Ok = Ok && ExpectU32 ("slice[0].bStartCodeBitOffset", g_tPic2.Slices[0].bStartCodeBitOffset, 0u);
    for (K = 0u; K < 4u; K++) {
      Ok = Ok && ExpectU32 ("bNewQmatrix", g_tPic2.Qm.bNewQmatrix[K], 1u);
    }
    {
      const uint16_t *Intra = (C->Matrix == 1u) ? k_vlm2QmAltIntra : k_vlm2QmIntraZzDefault;
      const uint16_t *Inter = (C->Matrix == 0u) ? k_vlm2QmFlat16 : k_vlm2QmAltInter;

      for (K = 0u; K < 9u; K++) {
        uint32_t At = (K < 8u) ? K : 63u;

        Ok = Ok && ExpectU32 ("Qmatrix[0] (intra, zigzag)", g_tPic2.Qm.Qmatrix[0][At], Intra[K]);
        Ok = Ok && ExpectU32 ("Qmatrix[1] (inter, zigzag)", g_tPic2.Qm.Qmatrix[1][At], Inter[K]);
        Ok = Ok && ExpectU32 ("Qmatrix[2] (chroma intra follows intra)", g_tPic2.Qm.Qmatrix[2][At], Intra[K]);
        Ok = Ok && ExpectU32 ("Qmatrix[3] (chroma inter follows inter)", g_tPic2.Qm.Qmatrix[3][At], Inter[K]);
      }
    }
    if (Ok == 0) {
      char Tmp[256];

      snprintf (Tmp, sizeof (Tmp), "%s picture %u: %s", C->Seg, (unsigned)C->Index, g_why);
      snprintf (g_why, sizeof (g_why), "%s", Tmp);
    }
  }
  /* 片表的位置：sony-ct3 第 2 幅的各片首尾相接，位置相对第一片、最后一片到码流末尾 */
  if ((Ok != 0) && (LegacyM2Pic ("mpeg2-sony-ct3", 2u) != 0)) {
    uint32_t Pos = 0u;

    for (I = 0u; (Ok != 0) && (I < g_tPic2.SliceCount); I++) {
      Ok = Ok && ExpectU32 ("slice data location", g_tPic2.Slices[I].dwSliceDataLocation, Pos);
      Pos += g_tPic2.Slices[I].dwSliceBitsInBuffer / 8u;
    }
    Ok = Ok && ExpectU32 ("slices end at the stream bytes", Pos, g_tPic2.StreamBytes);
  }
  /* 场图的 top_field_first（PCE bit11）为 0：ISO/IEC 13818-2 第 6.3.10 节，一对场图的先后由图像在解码
     次序里的位置表达，不由这一位表达。这一位经 DXVA 的 wBitstreamPCEelements 原样进 VDPU121 寄存器 120
     的 bit5（M2_TOPFIELDFIRST_E），写 1 与同一帧另一场的值不一致，硬件按"顶场先"处理场图。 */
  for (S = 0u; (Ok != 0) && (S < VLM2_SEGMENT_COUNT); S++) {
    const VLM2_VEC_SEGMENT *Seg = &k_vlm2_segments[S];
    uint32_t                P;

    if (Seg->Mpeg1 != 0u) {
      continue;
    }
    for (P = 0u; (Ok != 0) && (P < Seg->Pictures); P++) {
      if (LegacyM2Pic (Seg->Name, P) == 0) {
        Why ("%s has no picture %u", Seg->Name, (unsigned)P);
        Ok = 0;
        break;
      }
      if (g_tPic2.Structure == 3u) {
        continue;
      }
      Ok = Ok && ExpectU32 ("PCE top_field_first of a field picture",
                            (g_tPic2.Pp.wBitstreamPCEelements >> 11) & 1u, 0u);
    }
  }
  Expect ("legacy-m2-fields", Ok);
}

/* 场寄存器的一行与底色审计（vdecprobe_mpeg2.h 的 Vlm2FieldText、VlmFillAudit）：两条都只在开发板上读，电脑上核它们
   的算式——位的位置（57 的 bit17、16、13、15、14 与 120 的 bit5、6、31:23、18:11）与"整行还是填充值"的计数口径。
   寄存器取值照 mpeg2-sony-ct3 第 1 幅（顶场先的第二场 P 图：底场加一行、四个参考都是当前帧、mb 20x16、场序位为 1）。 */
static void
TestLegacyM2FieldLines (void)
{
   VLM2_FIELD_REGS F;
   char            Txt[320];
   uint8_t         Y[8 * 16];
   uint8_t         Uv[4 * 16];
   VLM_VIEW        V;
   VLM_FILL        Fill;
   int             Ok = 1;

   g_why[0] = '\0';
   F.R57 = 0x00034030u;   /* interlace、fieldmode、inter；底场（topfield 0）、非 B */
   F.R63 = 0x20000140u;   /* 底场：当前帧基址加一行 */
   F.R120 = 0x0A008020u;  /* mb 20x16、topfieldfirst 1、alt_scan 0 */
   F.R131 = 0x20000000u;
   F.R148 = 0x20000000u;
   F.R134 = 0x20000000u;
   F.R135 = 0x20000000u;
   Vlm2FieldText (&F, Txt, sizeof (Txt));
   Ok = Ok && ExpectStr ("field text", Txt,
                         "r57=0x00034030 (interlace 1 fieldmode 1 topfield 0 b 0 inter 1) r63=0x20000140 "
                         "r120=0x0A008020 (topfieldfirst 1 alt_scan 0 mb 20x16) r131=0x20000000 "
                         "r148=0x20000000 r134=0x20000000 r135=0x20000000");
   /* 同一幅的第一场（顶场）：57 的 bit13 为 1、63 不加行；帧图与 B 图的三个位另核一次；120 的交替扫描与宏块数另核。 */
   F.R57 = 0x0003E030u;   /* topfield 1、b 1、inter 1 */
   F.R63 = 0x20000000u;
   F.R120 = 0x0A008060u;  /* topfieldfirst 1、alt_scan 1 */
   Vlm2FieldText (&F, Txt, sizeof (Txt));
   Ok = Ok && ExpectStr ("field text top", Txt,
                         "r57=0x0003E030 (interlace 1 fieldmode 1 topfield 1 b 1 inter 1) r63=0x20000000 "
                         "r120=0x0A008060 (topfieldfirst 1 alt_scan 1 mb 20x16) r131=0x20000000 "
                         "r148=0x20000000 r134=0x20000000 r135=0x20000000");
   F.R57 = 0x00004030u;   /* 渐进帧图：interlace 0、fieldmode 0 */
   F.R120 = 0x1A008000u;  /* mb 52x16、两个位都是 0 */
   Vlm2FieldText (&F, Txt, sizeof (Txt));
   Ok = Ok && ExpectStr ("field text frame", Txt,
                         "r57=0x00004030 (interlace 0 fieldmode 0 topfield 0 b 0 inter 1) r63=0x20000000 "
                         "r120=0x1A008000 (topfieldfirst 0 alt_scan 0 mb 52x16) r131=0x20000000 "
                         "r148=0x20000000 r134=0x20000000 r135=0x20000000");

   /* 底色审计：8 行亮度（行距 16）里第 2、5 行写过，4 行色度里第 1 行写过；其余整行还是 0xCD。 */
   memset (Y, 0xCD, sizeof (Y));
   memset (Uv, 0xCD, sizeof (Uv));
   memset (Y + 2 * 16, 0x11, 16);
   memset (Y + 5 * 16, 0x11, 16);
   memset (Uv + 1 * 16, 0x22, 16);
   V.Y = Y;
   V.YPitch = 16u;
   V.Uv = Uv;
   V.UvPitch = 16u;
   V.Width = 16u;
   V.Height = 8u;
   VlmFillAudit (&V, 0xCDu, &Fill);
   Ok = Ok && ExpectU32 ("fill y lines", Fill.YLines, 8u);
   Ok = Ok && ExpectU32 ("fill y whole lines", Fill.YFillEven + Fill.YFillOdd, 6u);
   Ok = Ok && ExpectU32 ("fill y even", Fill.YFillEven, 3u);
   Ok = Ok && ExpectU32 ("fill y odd", Fill.YFillOdd, 3u);
   Ok = Ok && ExpectU32 ("fill uv whole lines", Fill.UvFillEven + Fill.UvFillOdd, 3u);
   Ok = Ok && ExpectU32 ("fill uv even", Fill.UvFillEven, 2u);
   Ok = Ok && ExpectU32 ("fill uv odd", Fill.UvFillOdd, 1u);
   VlmFillAuditText (&Fill, Txt, sizeof (Txt));
   Ok = Ok && ExpectStr ("fill text", Txt, "y 6/8 fill (even 3, odd 3), uv 3/4 fill (even 2, odd 1)");
   /* 一行只差一个可见字节就不算没写过；行距大于可见宽度时，宽度之外的字节不参与判读。 */
   Y[3 * 16 + 0] = 0x00u;
   Y[0 * 16 + 12] = 0x00u;      /* 第 12 列在可见宽度 8 之外 */
   V.Width = 8u;
   VlmFillAudit (&V, 0xCDu, &Fill);
   Ok = Ok && ExpectU32 ("fill y whole lines with a written byte", Fill.YFillEven + Fill.YFillOdd, 5u);
   Ok = Ok && ExpectU32 ("fill y even with a written byte", Fill.YFillEven, 3u);
   Ok = Ok && ExpectU32 ("fill y odd with a written byte", Fill.YFillOdd, 2u);
   Expect ("legacy-m2-field-lines", Ok);
}

/* 两段 MPEG-4 内置码流（真实码流）逐个 VOP 遍历：类型、vop_coded、跳过、三个表面号、TRB、TRD、宏块数据起点、VOP 的
   偏移与字节数、N-VOP 所等于的输出帧与完成的输出帧号都与生成脚本独立算出的表相同。 */
static void
TestLegacyMpeg4Walk (void)
{
  uint32_t S;

  for (S = 0u; S < VLM4_SEGMENT_COUNT; S++) {
    const VLM4_VEC_SEGMENT *Seg = &k_vlm4_segments[S];
    VLM4_WALK               W;
    VLM4_VOP                V;
    char                    Name[96];
    char                    Err[400];
    uint32_t                N = 0u;
    int                     Rc;
    int                     Ok = 1;

    g_why[0] = '\0';
    snprintf (Name, sizeof (Name), "legacy-m4-walk-%s", Seg->Name);
    Vlm4WalkInit (&W, Seg->Es, Seg->EsBytes);
    while ((Ok != 0) && ((Rc = Vlm4Next (&W, &V, Err, sizeof (Err))) == 1)) {
      const VLM4_VEC_VOP *E = &Seg->VopTable[(N < Seg->Vops) ? N : 0u];

      if (N >= Seg->Vops) {
        Why ("VOP %u is beyond the %u VOPs of the table", (unsigned)N, (unsigned)Seg->Vops);
        Ok = 0;
        break;
      }
      Ok = Ok && ExpectU32 ("type", (uint32_t)(uint8_t)V.Type, (uint32_t)(uint8_t)E->Type);
      Ok = Ok && ExpectU32 ("vop_coded", V.Coded, E->Coded);
      Ok = Ok && ExpectU32 ("skip", V.Skip, E->Skip);
      Ok = Ok && ExpectU32 ("surface", V.Surface & 0xFFFFu, E->Surface);
      Ok = Ok && ExpectU32 ("forward", V.Pp.wForwardRefPictureIndex, E->Fwd);
      Ok = Ok && ExpectU32 ("backward", V.Pp.wBackwardRefPictureIndex, E->Bwd);
      Ok = Ok && ExpectU32 ("TRB", V.Pp.TRB[0], E->Trb);
      Ok = Ok && ExpectU32 ("TRD", V.Pp.TRD[0], E->Trd);
      Ok = Ok && ExpectU32 ("macroblock bit", V.Slice.wMBbitOffset, E->MbBit);
      Ok = Ok && ExpectU32 ("offset", V.VopOffset, E->Off);
      Ok = Ok && ExpectU32 ("bytes", V.VopBytes, E->Bytes);
      Ok = Ok && ExpectU32 ("same as", V.SameAs & 0xFFFFu, E->SameAs);
      Ok = Ok && ExpectU32 ("output frame", V.OutIndex & 0xFFFFu, Seg->PicOut[N]);
      if (Ok == 0) {
        char Tmp[256];

        snprintf (Tmp, sizeof (Tmp), "VOP %u: %s", (unsigned)N, g_why);
        snprintf (g_why, sizeof (g_why), "%s", Tmp);
      }
      N++;
    }
    if ((Ok != 0) && (Rc != 0)) {
      Why ("the walk stopped with %d: %s", Rc, Err);
      Ok = 0;
    }
    Ok = Ok && ExpectU32 ("VOPs", N, Seg->Vops);
    Ok = Ok && ExpectU32 ("frames", W.OutCount, Seg->Frames);
    Expect (Name, Ok);
  }
}

/* 逐字段（期望值取自生成脚本的独立解析 vdecprobe_mpeg4_gen.py）：mpeg4-demo 段的 VOL 写 vop_time_increment_resolution = 5（3 位），
   第一个 VOP 之后时间增量的位数按码流推成 15 位并沿用，交给加速器的分辨率因此是 2^14 + 1 = 16385（15 位）；
   packed 段的 VOS 是 0xF5（245），B-VOP 的两个 f_code、量化与 TRB/TRD，N-VOP 的图像参数与片控制。 */
static void
TestLegacyMpeg4Fields (void)
{
  VLM4_WALK W;
  VLM4_VOP  V;
  char      Err[400];
  uint32_t  N;
  int       Ok = 1;

  g_why[0] = '\0';
  Vlm4WalkInit (&W, k_vlm4_segments[0].Es, k_vlm4_segments[0].EsBytes);
  Ok = Ok && ExpectU32 ("demo VOP 0", (uint32_t)Vlm4Next (&W, &V, Err, sizeof (Err)), 1u);
  Ok = Ok && ExpectU32 ("demo profile_and_level_indication", V.Pp.profile_and_level_indication, k_vlm4DemoHeader.ProfileAndLevel);
  Ok = Ok && ExpectU32 ("demo vop_time_increment_resolution", V.Pp.vop_time_increment_resolution, k_vlm4DemoHeader.TimeIncrementResolution);
  Ok = Ok && ExpectU32 ("demo VOL resolution kept for TRB/TRD", W.Vol.Res, k_vlm4DemoHeader.VolRes);
  Ok = Ok && ExpectU32 ("demo time increment bits after VOP 0", W.Vol.Tib, k_vlm4DemoHeader.Tib);
  Ok = Ok && ExpectU32 ("demo VOP 0 vop_quant", V.Pp.vop_quant, k_vlm4DemoHeader.VopQuant0);
  Ok = Ok && ExpectU32 ("demo VOP 0 intra_dc_vlc_thr", V.Pp.intra_dc_vlc_thr, k_vlm4DemoHeader.IntraDcVlcThr);
  Ok = Ok && ExpectU32 ("demo VOP 0 vop_fcode_forward", V.Pp.vop_fcode_forward, k_vlm4DemoHeader.VopFcodeForward0);
  Ok = Ok && ExpectU32 ("demo VOP 0 macroblock bit", V.MbBit, k_vlm4DemoHeader.MbBit0);
  Ok = Ok && ExpectU32 ("demo resync_marker_disable", V.Pp.resync_marker_disable, k_vlm4DemoHeader.ResyncMarkerDisable);
  Ok = Ok && ExpectU32 ("demo vop_width", V.Pp.vop_width, k_vlm4DemoHeader.Width);
  Ok = Ok && ExpectU32 ("demo vop_height", V.Pp.vop_height, k_vlm4DemoHeader.Height);
  Ok = Ok && ExpectU32 ("demo slice MBs", V.Slice.wNumberMBsInSlice, k_vlm4DemoHeader.SliceMBs);
  /* quant_type = 0 时量化矩阵照样交：bNewQmatrix 为 1、1、0、0，两张表全 16（DXVA MPEG-4 Part 2 规范 4.2 节） */
  Ok = Ok && ExpectU32 ("demo HaveQm", V.HaveQm, k_vlm4DemoHeader.HaveQm);
  Ok = Ok && ExpectU32 ("demo bNewQmatrix[0]", V.Qm.bNewQmatrix[0], k_vlm4DemoHeader.NewQm[0]);
  Ok = Ok && ExpectU32 ("demo bNewQmatrix[1]", V.Qm.bNewQmatrix[1], k_vlm4DemoHeader.NewQm[1]);
  Ok = Ok && ExpectU32 ("demo bNewQmatrix[2]", V.Qm.bNewQmatrix[2], k_vlm4DemoHeader.NewQm[2]);
  Ok = Ok && ExpectU32 ("demo bNewQmatrix[3]", V.Qm.bNewQmatrix[3], k_vlm4DemoHeader.NewQm[3]);
  Ok = Ok && ExpectU32 ("demo Qmatrix[0][0]", V.Qm.Qmatrix[0][0], k_vlm4DemoHeader.Qm00);
  Ok = Ok && ExpectU32 ("demo Qmatrix[1][63]", V.Qm.Qmatrix[1][63], k_vlm4DemoHeader.Qm1_63);
  Ok = Ok && ExpectU32 ("demo VOP 1", (uint32_t)Vlm4Next (&W, &V, Err, sizeof (Err)), 1u);
  Ok = Ok && ExpectU32 ("demo VOP 1 vop_rounding_type", V.Pp.vop_rounding_type, k_vlm4DemoHeader.VopRoundingType1);
  Ok = Ok && ExpectU32 ("demo VOP 1 vop_quant", V.Pp.vop_quant, k_vlm4DemoHeader.VopQuant1);
  Ok = Ok && ExpectU32 ("demo VOP 1 macroblock bit", V.MbBit, k_vlm4DemoHeader.MbBit1);
  Ok = Ok && ExpectU32 ("demo VOP 1 StatusReportFeedbackNumber", V.Pp.StatusReportFeedbackNumber, k_vlm4DemoHeader.StatusReportFeedbackNumber1);

  Vlm4WalkInit (&W, k_vlm4_segments[1].Es, k_vlm4_segments[1].EsBytes);
  for (N = 0u; (Ok != 0) && (N < 3u); N++) {
    Ok = Ok && ExpectU32 ("packed VOP", (uint32_t)Vlm4Next (&W, &V, Err, sizeof (Err)), 1u);
  }
  Ok = Ok && ExpectU32 ("packed profile_and_level_indication", V.Pp.profile_and_level_indication, k_vlm4PackedHeader.ProfileAndLevel);
  Ok = Ok && ExpectU32 ("packed vop_time_increment_resolution", V.Pp.vop_time_increment_resolution, k_vlm4PackedHeader.TimeIncrementResolution);
  Ok = Ok && ExpectU32 ("packed resync_marker_disable", V.Pp.resync_marker_disable, k_vlm4PackedHeader.ResyncMarkerDisable);
  Ok = Ok && ExpectU32 ("packed VOP 2 vop_coding_type", V.Pp.vop_coding_type, k_vlm4PackedHeader.VopCodingType);
  Ok = Ok && ExpectU32 ("packed VOP 2 vop_quant", V.Pp.vop_quant, k_vlm4PackedHeader.VopQuant);
  Ok = Ok && ExpectU32 ("packed VOP 2 vop_fcode_forward", V.Pp.vop_fcode_forward, k_vlm4PackedHeader.VopFcodeForward);
  Ok = Ok && ExpectU32 ("packed VOP 2 vop_fcode_backward", V.Pp.vop_fcode_backward, k_vlm4PackedHeader.VopFcodeBackward);
  Ok = Ok && ExpectU32 ("packed VOP 2 TRB", V.Pp.TRB[0], k_vlm4PackedHeader.Trb);
  Ok = Ok && ExpectU32 ("packed VOP 2 TRD", V.Pp.TRD[0], k_vlm4PackedHeader.Trd);
  Ok = Ok && ExpectU32 ("packed VOP 2 TRB[1]", V.Pp.TRB[1], k_vlm4PackedHeader.Trb1);
  Ok = Ok && ExpectU32 ("packed VOP 3", (uint32_t)Vlm4Next (&W, &V, Err, sizeof (Err)), 1u);
  Ok = Ok && ExpectU32 ("packed VOP 4 (N-VOP)", (uint32_t)Vlm4Next (&W, &V, Err, sizeof (Err)), 1u);
  Ok = Ok && ExpectU32 ("packed VOP 4 vop_coded", V.Pp.vop_coded, k_vlm4PackedHeader.NvopCoded);
  Ok = Ok && ExpectU32 ("packed VOP 4 skip", V.Skip, k_vlm4PackedHeader.NvopSkip);
  Ok = Ok && ExpectU32 ("packed VOP 4 done", V.Done, k_vlm4PackedHeader.NvopDone);
  Ok = Ok && ExpectU32 ("packed VOP 4 same as", V.SameAs, k_vlm4PackedHeader.NvopSameAs);
  Ok = Ok && ExpectU32 ("packed VOP 4 forward", V.Pp.wForwardRefPictureIndex, k_vlm4PackedHeader.NvopForward);
  Ok = Ok && ExpectU32 ("packed VOP 4 slice bits", V.Slice.dwSliceBitsInBuffer, k_vlm4PackedHeader.NvopSliceBits);
  Expect ("legacy-m4-fields", Ok);
}

/* 测试用的位写入器：高位在前，缓冲先清 0。 */
typedef struct {
  uint8_t  *P;
  uint32_t  Bit;
} LEGACY_BW;

static void
LegacyPut (LEGACY_BW *B, uint32_t N, uint32_t V)
{
  while (N != 0u) {
    N--;
    if (((V >> N) & 1u) != 0u) {
      B->P[B->Bit >> 3] |= (uint8_t)(0x80u >> (B->Bit & 7u));
    }
    B->Bit++;
  }
}

/* 拼一个 VOL（176x144，vop_time_increment_resolution 25）。Shape、Sprite 与 QuantType 由用例给；QuantType 为 1 时
   载入帧内矩阵 9、10、11 后以 0 结束，帧间不载入。AddVop 为 1 时其后接一个 I-VOP（量化 5）。回字节数。 */
static uint32_t
LegacyVol (uint8_t *Buf, uint32_t Cap, uint32_t Shape, uint32_t Sprite, uint32_t QuantType, int AddVop)
{
  LEGACY_BW B;

  memset (Buf, 0, Cap);
  B.P = Buf;
  B.Bit = 0u;
  LegacyPut (&B, 32u, 0x00000120u);
  LegacyPut (&B, 1u, 0u);          /* random_accessible_vol */
  LegacyPut (&B, 8u, 1u);          /* video_object_type_indication：Simple */
  LegacyPut (&B, 1u, 0u);          /* is_object_layer_identifier */
  LegacyPut (&B, 4u, 1u);          /* aspect_ratio_info */
  LegacyPut (&B, 1u, 0u);          /* vol_control_parameters */
  LegacyPut (&B, 2u, Shape);
  LegacyPut (&B, 1u, 1u);
  LegacyPut (&B, 16u, 25u);
  LegacyPut (&B, 1u, 1u);
  LegacyPut (&B, 1u, 0u);          /* fixed_vop_rate */
  LegacyPut (&B, 1u, 1u);
  LegacyPut (&B, 13u, 176u);
  LegacyPut (&B, 1u, 1u);
  LegacyPut (&B, 13u, 144u);
  LegacyPut (&B, 1u, 1u);
  LegacyPut (&B, 1u, 0u);          /* interlaced */
  LegacyPut (&B, 1u, 1u);          /* obmc_disable */
  LegacyPut (&B, 1u, Sprite);      /* sprite_enable（verid 1：1 位） */
  LegacyPut (&B, 1u, 0u);          /* not_8_bit */
  LegacyPut (&B, 1u, QuantType);
  if (QuantType != 0u) {
    LegacyPut (&B, 1u, 1u);        /* load_intra_quant_mat */
    LegacyPut (&B, 8u, 9u);
    LegacyPut (&B, 8u, 10u);
    LegacyPut (&B, 8u, 11u);
    LegacyPut (&B, 8u, 0u);
    LegacyPut (&B, 1u, 0u);        /* load_nonintra_quant_mat */
  }
  LegacyPut (&B, 1u, 1u);          /* complexity_estimation_disable */
  LegacyPut (&B, 1u, 1u);          /* resync_marker_disable */
  LegacyPut (&B, 1u, 0u);          /* data_partitioned */
  LegacyPut (&B, 1u, 0u);          /* scalability */
  B.Bit = (B.Bit + 7u) & ~7u;
  if (AddVop != 0) {
    LegacyPut (&B, 32u, 0x000001B6u);
    LegacyPut (&B, 2u, 0u);        /* I */
    LegacyPut (&B, 1u, 0u);        /* modulo_time_base */
    LegacyPut (&B, 1u, 1u);
    LegacyPut (&B, 5u, 0u);        /* vop_time_increment（25 → 5 位） */
    LegacyPut (&B, 1u, 1u);
    LegacyPut (&B, 1u, 1u);        /* vop_coded */
    LegacyPut (&B, 3u, 0u);        /* intra_dc_vlc_thr */
    LegacyPut (&B, 5u, 5u);        /* vop_quant */
    LegacyPut (&B, 32u, 0x5A5A5A5Au);   /* 宏块数据（内容不读） */
  }
  return (B.Bit + 7u) / 8u;
}

/* VOL 的可选部分（设想值：本机没有 quant_type = 1 与 sprite、非矩形的 MPEG-4 码流）：载入的帧内矩阵按 Z 字形次序
   放、遇 0 后的余项取最后一个值，帧间取缺省矩阵的 Z 字形次序（脚本按 ISO/IEC 14496-2 的光栅表与图 7-2 算出前 4 项
   16、17、17、18 与末项 33）；其后的 I-VOP 交量化矩阵、宏块数据起点 32 + 2 + 1 + 1 + 5 + 1 + 1 + 3 + 5 = 51 位。
   非矩形与 sprite 的 VOL 写原因拒绝。 */
static void
TestLegacyMpeg4Vol (void)
{
  uint8_t   Buf[96];
  uint32_t  Bytes;
  VLM4_WALK W;
  VLM4_VOP  V;
  char      Err[400];
  int       Ok = 1;

  g_why[0] = '\0';
  Bytes = LegacyVol (Buf, sizeof (Buf), 0u, 0u, 1u, 1);
  Vlm4WalkInit (&W, Buf, Bytes);
  Ok = Ok && ExpectU32 ("VOL + I-VOP", (uint32_t)Vlm4Next (&W, &V, Err, sizeof (Err)), 1u);
  Ok = Ok && ExpectU32 ("width", W.Vol.Width, 176u);
  Ok = Ok && ExpectU32 ("height", W.Vol.Height, 144u);
  Ok = Ok && ExpectU32 ("time increment bits", W.Vol.Tib, 5u);
  Ok = Ok && ExpectU32 ("intra[0]", W.Vol.Q[0][0], 9u);
  Ok = Ok && ExpectU32 ("intra[1]", W.Vol.Q[0][1], 10u);
  Ok = Ok && ExpectU32 ("intra[2]", W.Vol.Q[0][2], 11u);
  Ok = Ok && ExpectU32 ("intra[3] (last value repeated)", W.Vol.Q[0][3], 11u);
  Ok = Ok && ExpectU32 ("intra[63] (last value repeated)", W.Vol.Q[0][63], 11u);
  Ok = Ok && ExpectU32 ("inter[0]", W.Vol.Q[1][0], 16u);
  Ok = Ok && ExpectU32 ("inter[1]", W.Vol.Q[1][1], 17u);
  Ok = Ok && ExpectU32 ("inter[2]", W.Vol.Q[1][2], 17u);
  Ok = Ok && ExpectU32 ("inter[3]", W.Vol.Q[1][3], 18u);
  Ok = Ok && ExpectU32 ("inter[63]", W.Vol.Q[1][63], 33u);
  Ok = Ok && ExpectU32 ("quant_type", V.Pp.quant_type, 1u);
  Ok = Ok && ExpectU32 ("HaveQm", V.HaveQm, 1u);
  Ok = Ok && ExpectU32 ("bNewQmatrix[0]", V.Qm.bNewQmatrix[0], 1u);
  Ok = Ok && ExpectU32 ("bNewQmatrix[1]", V.Qm.bNewQmatrix[1], 1u);
  Ok = Ok && ExpectU32 ("Qmatrix[0][0]", V.Qm.Qmatrix[0][0], 9u);
  Ok = Ok && ExpectU32 ("Qmatrix[1][3]", V.Qm.Qmatrix[1][3], 18u);
  Ok = Ok && ExpectU32 ("vop_quant", V.Pp.vop_quant, 5u);
  Ok = Ok && ExpectU32 ("macroblock bit", V.MbBit, 51u);
  Ok = Ok && ExpectU32 ("surface", V.Surface, 0u);
  Ok = Ok && ExpectU32 ("end", (uint32_t)Vlm4Next (&W, &V, Err, sizeof (Err)), 0u);
  Expect ("legacy-m4-vol-quant-type", Ok);

  Ok = 1;
  g_why[0] = '\0';
  Bytes = LegacyVol (Buf, sizeof (Buf), 1u, 0u, 0u, 0);
  Vlm4WalkInit (&W, Buf, Bytes);
  Ok = Ok && ExpectI32 ("binary shape VOL", Vlm4Next (&W, &V, Err, sizeof (Err)), -1);
  if ((Ok != 0) && (strstr (Err, "video_object_layer_shape 1") == NULL)) {
    Why ("the reason \"%s\" does not name video_object_layer_shape 1", Err);
    Ok = 0;
  }
  Bytes = LegacyVol (Buf, sizeof (Buf), 0u, 1u, 0u, 0);
  Vlm4WalkInit (&W, Buf, Bytes);
  Ok = Ok && ExpectI32 ("sprite VOL", Vlm4Next (&W, &V, Err, sizeof (Err)), -1);
  if ((Ok != 0) && (strstr (Err, "sprite_enable 1") == NULL)) {
    Why ("the reason \"%s\" does not name sprite_enable 1", Err);
    Ok = 0;
  }
  Expect ("legacy-m4-vol-reject", Ok);
}

/* 交给加速器的 vop_time_increment_resolution（期望值由脚本按 ceil(log2(res)) 与 2^(Tib−1) + 1 算出）：VOL 与 VOP 头
   位数相符时原样交（5/3、30000/15、1/1、25/5、16385/15、65535/16）；不相符时交位数恰为 Tib 的最小值（5 被推成 15 位
   时交 16385，被推成 1 位时交 2；30000 被推成 2 位时交 3）。前两类各取一个真实码流的值：mpeg4-demo 段的 5 与 15、
   packed_bframes.avi 的 30000 与 15。 */
static void
TestLegacyMpeg4DxvaResolution (void)
{
  static const struct {
    uint32_t Res, Tib, Want;
  } Cases[] = {
    { 5u, 3u, 5u },         { 5u, 15u, 16385u }, { 30000u, 15u, 30000u }, { 1u, 1u, 1u },
    { 25u, 5u, 25u },       { 5u, 1u, 2u },      { 16385u, 15u, 16385u }, { 65535u, 16u, 65535u },
    { 30000u, 2u, 3u },
  };
  uint32_t I;
  int      Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; I < (uint32_t)(sizeof (Cases) / sizeof (Cases[0])); I++) {
    VLM4_VOL V;
    uint32_t Got;

    memset (&V, 0, sizeof (V));
    V.Res = Cases[I].Res;
    V.Tib = Cases[I].Tib;
    Got = Vlm4DxvaResolution (&V);
    if (Got != Cases[I].Want) {
      Why ("resolution %u with %u time increment bits: %u, expected %u", (unsigned)Cases[I].Res,
           (unsigned)Cases[I].Tib, (unsigned)Got, (unsigned)Cases[I].Want);
      Ok = 0;
      break;
    }
  }
  Expect ("legacy-m4-dxva-resolution", Ok);
}

/* 超差块的逐个清单（VlmBadBlockList）：32x16 的平坦帧（亮度 100、Cb 120、Cr 140）作期望，输出改三处——亮度块 1
   每样本 +3（差 768，超过 2 x 256）、Cb 块 1 每样本 -3（差 192，超过 2 x 64）、Cr 块 0 每样本 -2（差 128，正好等于
   2 x 64，不算超差）。核清单的次序与写法、Max 截断与 Cap 截断时只写完整的项、返回值总是全部超差块数。 */
static void
TestLegacyBadBlockList (void)
{
  uint8_t  Y[32 * 16];
  uint8_t  Uv[32 * 8];
  uint16_t Exp[6];
  char     Out[64];
  VLM_VIEW V;
  uint32_t X;
  uint32_t R;
  uint32_t Bad;
  int      Ok = 1;

  g_why[0] = '\0';
  for (R = 0u; R < 16u; R++) {
    for (X = 0u; X < 32u; X++) {
      Y[R * 32u + X] = (uint8_t)((X >= 16u) ? 103u : 100u);
    }
  }
  for (R = 0u; R < 8u; R++) {
    for (X = 0u; X < 16u; X++) {
      Uv[R * 32u + 2u * X] = (uint8_t)((X >= 8u) ? 117u : 120u);
      Uv[R * 32u + 2u * X + 1u] = (uint8_t)((X < 8u) ? 138u : 140u);
    }
  }
  Exp[0] = 25600u;
  Exp[1] = 25600u;
  Exp[2] = 7680u;
  Exp[3] = 7680u;
  Exp[4] = 8960u;
  Exp[5] = 8960u;
  V.Y = Y;
  V.YPitch = 32u;
  V.Uv = Uv;
  V.UvPitch = 32u;
  V.Width = 32u;
  V.Height = 16u;

  Bad = VlmBadBlockList (&V, Exp, 400u, Out, sizeof (Out));
  Ok = Ok && ExpectU32 ("bad blocks", Bad, 2u);
  Ok = Ok && ExpectStr ("bad block list", Out, "y1,0:+768 cb1,0:-192");
  Bad = VlmBadBlockList (&V, Exp, 1u, Out, sizeof (Out));
  Ok = Ok && ExpectU32 ("bad blocks with max 1", Bad, 2u);
  Ok = Ok && ExpectStr ("bad block list with max 1", Out, "y1,0:+768");
  Bad = VlmBadBlockList (&V, Exp, 400u, Out, 12u);
  Ok = Ok && ExpectU32 ("bad blocks with cap 12", Bad, 2u);
  Ok = Ok && ExpectStr ("bad block list with cap 12", Out, "y1,0:+768");
  Bad = VlmBadBlockList (&V, Exp, 400u, Out, 5u);
  Ok = Ok && ExpectU32 ("bad blocks with cap 5", Bad, 2u);
  Ok = Ok && ExpectStr ("bad block list with cap 5", Out, "");
  Exp[1] = 25600u + 768u;
  Exp[3] = 7680u - 192u;
  Bad = VlmBadBlockList (&V, Exp, 400u, Out, sizeof (Out));
  Ok = Ok && ExpectU32 ("bad blocks when the sums match", Bad, 0u);
  Ok = Ok && ExpectStr ("bad block list when the sums match", Out, "");
  Expect ("legacy-bad-block-list", Ok);
}

/* VDPU121 作业状态的判定。按状态字的定义各位输入一遍——只有完成位、完成位加每个错误位（bit5、6、8、12、13）、
   只有硬件超时位、全 0（"未写"）、全 1（"未定义"），以及计数增加与回绕、读数没有 VDPU121 一段。完成数不增的几条
   取开发板读数（legacy-smoke 的 MPEG 文件一段：作业提交在节点 1 的上下文上，VDPU121 的完成、失败、超时三个计数都
   不动，LegLast 仍是上一个作业的 0x10），完成位与错误位都不能替它判出这个作业没有到 VDPU121。 */
static void
TestLegacyLegVerdict (void)
{
  static const struct {
    int      Have;
    uint32_t D0, D1, F0, F1, T0, T1, Last, Want;
  } Cases[] = {
    { 1, 0u, 1u, 0u, 0u, 0u, 0u, 0x00000010u, VLM_LEG_OK },
    { 1, 40u, 41u, 7u, 7u, 3u, 3u, 0x00000011u, VLM_LEG_OK },
    { 1, 0xFFFFFFFFu, 0u, 0u, 0u, 0u, 0u, 0x00000010u, VLM_LEG_OK },
    { 1, 0u, 1u, 0u, 0u, 0u, 0u, 0x00000030u, VLM_LEG_ERROR_BITS },
    { 1, 0u, 1u, 0u, 0u, 0u, 0u, 0x00000050u, VLM_LEG_ERROR_BITS },
    { 1, 0u, 1u, 0u, 0u, 0u, 0u, 0x00000110u, VLM_LEG_ERROR_BITS },
    { 1, 0u, 1u, 0u, 0u, 0u, 0u, 0x00001010u, VLM_LEG_ERROR_BITS },
    { 1, 0u, 1u, 0u, 0u, 0u, 0u, 0x00002000u, VLM_LEG_ERROR_BITS },
    { 1, 0u, 1u, 0u, 0u, 0u, 0u, 0x00000000u, VLM_LEG_NOT_DONE },
    { 1, 0u, 1u, 0u, 0u, 0u, 0u, 0xFFFFFFFFu, VLM_LEG_ERROR_BITS },
    { 1, 0u, 1u, 0u, 1u, 0u, 0u, 0x00000010u, VLM_LEG_FAIL },
    { 1, 0u, 1u, 0xFFFFFFFFu, 0u, 0u, 0u, 0x00000010u, VLM_LEG_FAIL },
    { 1, 0u, 1u, 0u, 0u, 4u, 5u, 0x00000010u, VLM_LEG_TIMEOUT },
    { 0, 0u, 1u, 0u, 0u, 0u, 0u, 0x00000010u, VLM_LEG_NO_SEGMENT },
    { 1, 38u, 38u, 0u, 0u, 0u, 0u, 0x00000010u, VLM_LEG_NOT_RUN },
    { 1, 38u, 38u, 0u, 0u, 0u, 0u, 0x00000030u, VLM_LEG_NOT_RUN },
    { 1, 38u, 38u, 0u, 1u, 0u, 0u, 0x00000010u, VLM_LEG_FAIL },
    { 1, 38u, 38u, 0u, 0u, 2u, 3u, 0x00000010u, VLM_LEG_TIMEOUT },
  };
  uint32_t I;
  int      Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; I < (uint32_t)(sizeof (Cases) / sizeof (Cases[0])); I++) {
    uint32_t Got = VlmLegVerdict (Cases[I].Have, Cases[I].D0, Cases[I].D1, Cases[I].F0, Cases[I].F1, Cases[I].T0,
                                  Cases[I].T1, Cases[I].Last);

    if (Got != Cases[I].Want) {
      Why ("case %u (LegLast 0x%08X): verdict %u (%s), expected %u (%s)", (unsigned)I, (unsigned)Cases[I].Last,
           (unsigned)Got, VlmLegVerdictName (Got), (unsigned)Cases[I].Want, VlmLegVerdictName (Cases[I].Want));
      Ok = 0;
      break;
    }
  }
  Expect ("legacy-leg-verdict", Ok);
}

/* 输出比对：块数（脚本算出，与生成文件里每段的块样本和数组的长度对得上；各段的宽高、帧数与块样本和长度
   从段表派生，不在判据里写死；块数本身与生成脚本的读数比）、CRC32 的取法（4x2 的一帧：亮度 0～7，色度一行
   100～103，zlib.crc32 = 0x2F01BA42）、块样本和与容差（40x20：亮度 3x2 块，Cb、Cr 各 3x2 块，最右一列亮度块
   宽 8、最下一行高 4）。 */
static void
TestLegacyCheck (void)
{
  static const uint32_t kSegmentBlocks[7] = {
    2025u, 960u, 1056u, 288u, 720u, 900u, 2244u
  };
  uint8_t   Tiny[12];
  uint8_t   Y[40 * 20];
  uint8_t   Uv[40 * 10];
  uint16_t  Exp[18];
  VLM_VIEW  V;
  VLM_CHECK C;
  uint32_t  I;
  uint32_t  X;
  uint32_t  R;
  int       Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; I < VLM2_SEGMENT_COUNT; I++) {
    Ok = Ok && ExpectU32 ("block count", VlmBlockCount (k_vlm2_segments[I].Width, k_vlm2_segments[I].Height),
                          kSegmentBlocks[I]);
  }
  for (I = 0u; I < VLM4_SEGMENT_COUNT; I++) {
    Ok = Ok && ExpectU32 ("block count", VlmBlockCount (k_vlm4_segments[I].Width, k_vlm4_segments[I].Height),
                          kSegmentBlocks[VLM2_SEGMENT_COUNT + I]);
  }
  Ok = Ok && ExpectU32 ("block count", VlmBlockCount (40u, 20u), 18u);
  Ok = Ok && ExpectU32 ("block count", VlmBlockCount (41u, 21u), 18u);
  Ok = Ok && ExpectU32 ("matrixbench sums", (uint32_t)(sizeof (k_vlm2MatrixbenchSums) / 2u),
                        k_vlm2_segments[0].Frames * VlmBlockCount (k_vlm2_segments[0].Width, k_vlm2_segments[0].Height));
  Ok = Ok && ExpectU32 ("sony-ct3 sums", (uint32_t)(sizeof (k_vlm2SonyCt3Sums) / 2u),
                        k_vlm2_segments[1].Frames * VlmBlockCount (k_vlm2_segments[1].Width, k_vlm2_segments[1].Height));
  Ok = Ok && ExpectU32 ("field sums", (uint32_t)(sizeof (k_vlm2FieldSums) / 2u),
                        k_vlm2_segments[2].Frames * VlmBlockCount (k_vlm2_segments[2].Width, k_vlm2_segments[2].Height));
  Ok = Ok && ExpectU32 ("zelda sums", (uint32_t)(sizeof (k_vlm2ZeldaSums) / 2u),
                        k_vlm2_segments[3].Frames * VlmBlockCount (k_vlm2_segments[3].Width, k_vlm2_segments[3].Height));
  Ok = Ok && ExpectU32 ("japad sums", (uint32_t)(sizeof (k_vlm2JapadSums) / 2u),
                        k_vlm2_segments[4].Frames * VlmBlockCount (k_vlm2_segments[4].Width, k_vlm2_segments[4].Height));
  Ok = Ok && ExpectU32 ("demo sums", (uint32_t)(sizeof (k_vlm4DemoSums) / 2u),
                        k_vlm4_segments[0].Frames * VlmBlockCount (k_vlm4_segments[0].Width, k_vlm4_segments[0].Height));
  Ok = Ok && ExpectU32 ("packed sums", (uint32_t)(sizeof (k_vlm4PackedSums) / 2u),
                        k_vlm4_segments[1].Frames * VlmBlockCount (k_vlm4_segments[1].Width, k_vlm4_segments[1].Height));

  for (I = 0u; I < 8u; I++) {
    Tiny[I] = (uint8_t)I;
  }
  for (I = 0u; I < 4u; I++) {
    Tiny[8u + I] = (uint8_t)(100u + I);
  }
  V.Y = Tiny;
  V.YPitch = 4u;
  V.Uv = Tiny + 8;
  V.UvPitch = 4u;
  V.Width = 4u;
  V.Height = 2u;
  Ok = Ok && ExpectU32 ("crc of the 4x2 frame", VlmViewCrc (&V), 0x2F01BA42u);

  /* 40x20 的一帧：亮度 (x + 3y) & 0xFF，色度 Cb = 128 + x、Cr = 60 + y；期望的块和按定义逐样本加出 */
  for (R = 0u; R < 20u; R++) {
    for (X = 0u; X < 40u; X++) {
      Y[R * 40u + X] = (uint8_t)((X + 3u * R) & 0xFFu);
    }
  }
  for (R = 0u; R < 10u; R++) {
    for (X = 0u; X < 20u; X++) {
      Uv[R * 40u + 2u * X] = (uint8_t)(128u + X);
      Uv[R * 40u + 2u * X + 1u] = (uint8_t)(60u + R);
    }
  }
  memset (Exp, 0, sizeof (Exp));
  for (R = 0u; R < 20u; R++) {
    for (X = 0u; X < 40u; X++) {
      Exp[(R / 16u) * 3u + (X / 16u)] = (uint16_t)(Exp[(R / 16u) * 3u + (X / 16u)] + Y[R * 40u + X]);
    }
  }
  for (R = 0u; R < 10u; R++) {
    for (X = 0u; X < 20u; X++) {
      Exp[6u + (R / 8u) * 3u + (X / 8u)] = (uint16_t)(Exp[6u + (R / 8u) * 3u + (X / 8u)] + Uv[R * 40u + 2u * X]);
      Exp[12u + (R / 8u) * 3u + (X / 8u)] = (uint16_t)(Exp[12u + (R / 8u) * 3u + (X / 8u)] + Uv[R * 40u + 2u * X + 1u]);
    }
  }
  V.Y = Y;
  V.YPitch = 40u;
  V.Uv = Uv;
  V.UvPitch = 40u;
  V.Width = 40u;
  V.Height = 20u;
  /* 生成脚本的 crc_and_sums 对同一帧（以 yuv420p 输入）算出的 CRC32 与 18 个块和：块序与取法两边一致 */
  {
    static const uint16_t kGen[18] = { 7680u, 11776u, 7424u, 3840u, 4864u, 2816u, 8416u, 8928u, 4656u,
                                       2104u, 2232u, 1164u, 4064u, 4064u, 2032u, 1096u, 1096u, 548u };

    Ok = Ok && ExpectU32 ("crc of the 40x20 frame (generator)", VlmViewCrc (&V), 0x91E1005Au);
    for (I = 0u; I < 18u; I++) {
      Ok = Ok && ExpectU32 ("block sum (generator)", VlmBlockSum (&V, I), kGen[I]);
      Ok = Ok && ExpectU32 ("block sum (test loop)", Exp[I], kGen[I]);
    }
  }
  VlmCheck (&V, VlmViewCrc (&V), Exp, &C);
  Ok = Ok && ExpectU32 ("identical: exact", (uint32_t)C.Exact, 1u);
  Ok = Ok && ExpectU32 ("identical: close", (uint32_t)C.Close, 1u);
  Ok = Ok && ExpectU32 ("identical: blocks", C.Blocks, 18u);
  Y[5] = (uint8_t)(Y[5] + 2u);                       /* 一个样本差 2：在容差之内，不再逐位相同 */
  VlmCheck (&V, 0x12345678u, Exp, &C);
  Ok = Ok && ExpectU32 ("one sample +2: exact", (uint32_t)C.Exact, 0u);
  Ok = Ok && ExpectU32 ("one sample +2: close", (uint32_t)C.Close, 1u);
  Y[5] = (uint8_t)(Y[5] - 2u);
  for (R = 16u; R < 20u; R++) {                      /* 右下角亮度块（8x4 = 32 个样本）每个 +3：差 96 > 64 */
    for (X = 32u; X < 40u; X++) {
      Y[R * 40u + X] = (uint8_t)(Y[R * 40u + X] + 3u);
    }
  }
  VlmCheck (&V, 0u, Exp, &C);
  Ok = Ok && ExpectU32 ("block +3: close", (uint32_t)C.Close, 0u);
  Ok = Ok && ExpectU32 ("block +3: bad blocks", C.BadBlocks, 1u);
  Ok = Ok && ExpectU32 ("block +3: worst index", C.WorstIndex, 5u);
  Ok = Ok && ExpectU32 ("block +3: worst samples", C.WorstSamples, 32u);
  Ok = Ok && ExpectU32 ("block +3: worst difference", C.WorstGot - C.WorstExp, 96u);
  Expect ("legacy-output-check", Ok);
}

/* ---- VP8 的 Host 解析（vdecprobe_vp8.h） ----------------------------------------------------------------------- */

/* 两帧帧头读数与独立脚本逐项相同（18 段的第 0、1 帧）。 */
static void
TestVp8HeaderScan (void)
{
  uint32_t R;
  int      Ok = 1;

  g_why[0] = '\0';
  for (R = 0u; (R < VDV8_SCAN_COUNT) && (Ok != 0); R++) {
    const VDV8_SCAN_ROW *E = &k_vdv8Scan[R];
    const VDV8_SEGMENT *Seg = &k_vdv8_segments[E->Seg - 1u];
    VP8H_STATE          S;
    VP8H_FRAME          Fr;
    char                W[256];
    uint32_t            F;

    Vp8hStateInit (&S);
    for (F = 0u; F <= E->Frame; F++) {
      if (Vp8hParse (&S, Seg->Data + Seg->Off[F], Seg->Off[F + 1u] - Seg->Off[F], F, &Fr, W, sizeof (W)) == 0) {
        Why ("%s frame %u: %s", Seg->Name, (unsigned)F, W);
        Ok = 0;
        break;
      }
      if (F < E->Frame) {
        Vp8hFinish (&S, &Fr);
      }
    }
    if ((Ok != 0) &&
        ((Fr.KeyFrame != E->Key) || (Fr.Version != E->Ver) || (Fr.FirstPartSize != E->Fps) || (Fr.HeaderBits != E->Bits) ||
         (Fr.BoolValue != E->Value) || (Fr.BoolRange != E->Range) || ((1u << Fr.Log2Parts) != E->Parts) ||
         (Fr.Pic.base_qindex != E->YAc) || (Fr.Pic.filter_level != E->Lvl) || (Fr.Pic.filter_type != E->Type) ||
         (Fr.Pic.sharpness_level != E->Sharp) || (Fr.Pic.y1dc_delta_q != E->Qd[0]) || (Fr.Pic.y2dc_delta_q != E->Qd[1]) ||
         (Fr.Pic.y2ac_delta_q != E->Qd[2]) || (Fr.Pic.uvdc_delta_q != E->Qd[3]) || (Fr.Pic.uvac_delta_q != E->Qd[4]))) {
      Why ("%s frame %u: key %u ver %u fps %u bits %u value 0x%02X range 0x%02X parts %u q %u lf %u/%u/%u; want key %u "
           "ver %u fps %u bits %u value 0x%02X range 0x%02X parts %u q %u lf %u/%u/%u", Seg->Name, (unsigned)E->Frame,
           (unsigned)Fr.KeyFrame, (unsigned)Fr.Version, (unsigned)Fr.FirstPartSize, (unsigned)Fr.HeaderBits,
           (unsigned)Fr.BoolValue, (unsigned)Fr.BoolRange, 1u << Fr.Log2Parts, (unsigned)Fr.Pic.base_qindex,
           (unsigned)Fr.Pic.filter_type, (unsigned)Fr.Pic.filter_level, (unsigned)Fr.Pic.sharpness_level,
           (unsigned)E->Key, (unsigned)E->Ver, (unsigned)E->Fps, (unsigned)E->Bits, (unsigned)E->Value,
           (unsigned)E->Range, (unsigned)E->Parts, (unsigned)E->YAc, (unsigned)E->Type, (unsigned)E->Lvl,
           (unsigned)E->Sharp);
      Ok = 0;
    }
  }
  Expect ("vp8-header-scan", Ok);
}

/* 内置向量的全部帧都解析得通；DXVA 的帧标记与参考号自洽；refresh_entropy_probs 为 0 的帧解完之后概率换回原值；
   显示帧数与 .md5 的行数相同。 */
static void
TestVp8AllFrames (void)
{
  uint32_t I, F, Frames = 0u, Shown = 0u, Md5 = 0u, NoRefresh = 0u;
  uint32_t WantFrames = 0u, WantShown = 0u;
  int      Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; I < VDV8_SEGMENT_COUNT; I++) {
    WantFrames += k_vdv8_segments[I].FrameCount;
    WantShown  += k_vdv8_segments[I].Md5Count;
  }
  for (I = 0u; (I < VDV8_SEGMENT_COUNT) && (Ok != 0); I++) {
    const VDV8_SEGMENT *Seg = &k_vdv8_segments[I];
    VP8H_STATE          S;
    uint32_t            SegShown = 0u;

    Vp8hStateInit (&S);
    for (F = 0u; F < Seg->FrameCount; F++) {
      VP8H_FRAME   Fr;
      VP8H_ENTROPY Before;
      char         W[256];

      if (Vp8hParse (&S, Seg->Data + Seg->Off[F], Seg->Off[F + 1u] - Seg->Off[F], F, &Fr, W, sizeof (W)) == 0) {
        Why ("%s frame %u: %s", Seg->Name, (unsigned)F, W);
        Ok = 0;
        break;
      }
      Before = Fr.Saved;
      if ((Fr.Pic.frame_type != ((Fr.KeyFrame != 0u) ? 0u : 1u)) || (Fr.Pic.width != Seg->Width) ||
          (Fr.Pic.height != Seg->Height) || (Fr.Current >= VP8H_SURFACES) ||
          ((Fr.KeyFrame != 0u) && ((Fr.Pic.lst_fb_idx.bPicEntry != VP8H_INVALID) ||
                                   (Fr.Pic.gld_fb_idx.bPicEntry != VP8H_INVALID) ||
                                   (Fr.Pic.alt_fb_idx.bPicEntry != VP8H_INVALID))) ||
          ((Fr.KeyFrame == 0u) && ((Fr.Pic.lst_fb_idx.bPicEntry >= VP8H_SURFACES) ||
                                   (Fr.Pic.gld_fb_idx.bPicEntry >= VP8H_SURFACES) ||
                                   (Fr.Pic.alt_fb_idx.bPicEntry >= VP8H_SURFACES) ||
                                   (Fr.Current == Fr.Pic.lst_fb_idx.bPicEntry) ||
                                   (Fr.Current == Fr.Pic.gld_fb_idx.bPicEntry) ||
                                   (Fr.Current == Fr.Pic.alt_fb_idx.bPicEntry))) ||
          (Fr.Slice.SliceBytesInBuffer != Seg->Off[F + 1u] - Seg->Off[F])) {
        Why ("%s frame %u: frame_type %u key %u size %ux%u current %u refs l%u g%u a%u slice %u", Seg->Name, (unsigned)F,
             (unsigned)Fr.Pic.frame_type, (unsigned)Fr.KeyFrame, (unsigned)Fr.Pic.width, (unsigned)Fr.Pic.height,
             (unsigned)Fr.Current, (unsigned)Fr.Pic.lst_fb_idx.bPicEntry, (unsigned)Fr.Pic.gld_fb_idx.bPicEntry,
             (unsigned)Fr.Pic.alt_fb_idx.bPicEntry, (unsigned)Fr.Slice.SliceBytesInBuffer);
        Ok = 0;
        break;
      }
      Vp8hFinish (&S, &Fr);
      if (Fr.RefreshEntropy == 0u) {
        NoRefresh++;
        if (memcmp (&S.Entropy, &Before, sizeof (Before)) != 0) {
          Why ("%s frame %u: refresh_entropy_probs = 0 but the probabilities were not restored", Seg->Name, (unsigned)F);
          Ok = 0;
          break;
        }
      }
      Frames++;
      SegShown += Fr.ShowFrame;
    }
    if ((Ok != 0) && (SegShown != Seg->Md5Count)) {
      Why ("%s: %u display frame(s) but %u MD5 line(s)", Seg->Name, (unsigned)SegShown, (unsigned)Seg->Md5Count);
      Ok = 0;
    }
    Shown += SegShown;
    Md5 += Seg->Md5Count;
  }
  /* 帧数与 MD5 行数由段表累加，不在判据里写死；018 的前 10 帧里有一帧隐藏帧（生成脚本统计）。 */
  if ((Ok != 0) && ((Frames != WantFrames) || (Shown != WantShown) || (Md5 != WantShown) || (NoRefresh == 0u))) {
    Why ("frames %u (want %u), display frames %u (want %u), MD5 %u, frames with refresh_entropy_probs = 0: %u (want > 0)",
         (unsigned)Frames, (unsigned)WantFrames, (unsigned)Shown, (unsigned)WantShown, (unsigned)Md5, (unsigned)NoRefresh);
    Ok = 0;
  }
  Expect ("vp8-all-frames", Ok);
}

/* 参考更新的次序（RFC 6386 参考解码器）：先 copy_buffer_to_alternate，再 copy_buffer_to_golden（取已更新的 altref），
   再三个 refresh。手算：last 0、golden 1、altref 2，本帧表面 3，altref 取 golden、golden 取 altref、刷新 last：
   altref = 1，golden = 1（取的是已更新的 altref），last = 3。 */
static void
TestVp8RefUpdate (void)
{
  VP8H_STATE S;
  VP8H_FRAME Fr;
  int        Ok;

  Vp8hStateInit (&S);
  S.Last = 0u;
  S.Golden = 1u;
  S.AltRef = 2u;
  S.HaveKey = 1u;
  memset (&Fr, 0, sizeof (Fr));
  Fr.Current = 3u;
  Fr.CopyAlt = 2u;
  Fr.CopyGolden = 2u;
  Fr.RefreshLast = 1u;
  Fr.RefreshEntropy = 1u;
  Vp8hFinish (&S, &Fr);
  Ok = (S.AltRef == 1u) && (S.Golden == 1u) && (S.Last == 3u);
  Why ("altref %u golden %u last %u, want 1 1 3", (unsigned)S.AltRef, (unsigned)S.Golden, (unsigned)S.Last);
  Expect ("vp8-ref-update-copy", Ok);

  /* 关键帧三个参考都换成本帧；copy 1 取 last。 */
  memset (&Fr, 0, sizeof (Fr));
  Fr.Current = 2u;
  Fr.KeyFrame = 1u;
  Fr.RefreshGolden = 1u;
  Fr.RefreshAlt = 1u;
  Fr.RefreshLast = 1u;
  Fr.RefreshEntropy = 1u;
  Vp8hFinish (&S, &Fr);
  memset (&Fr, 0, sizeof (Fr));
  Fr.Current = 0u;
  Fr.CopyAlt = 1u;
  Fr.RefreshLast = 1u;
  Fr.RefreshEntropy = 1u;
  Vp8hFinish (&S, &Fr);
  Ok = (S.AltRef == 2u) && (S.Golden == 2u) && (S.Last == 0u);
  Why ("altref %u golden %u last %u, want 2 2 0", (unsigned)S.AltRef, (unsigned)S.Golden, (unsigned)S.Last);
  Expect ("vp8-ref-update-key", Ok);
}

/* 码流不成立与"未定义"取值：版本 4（RFC 6386 只定义 0～3）、关键帧缺起始码、第一分区越出帧、关键帧之前的帧间帧，
   各拒一次。 */
static void
TestVp8Reject (void)
{
  const VDV8_SEGMENT *Seg = &k_vdv8_segments[0];
  uint8_t             Buf[64];
  VP8H_STATE          S;
  VP8H_FRAME          Fr;
  char                W[256];
  int                 Ok = 1;

  memcpy (Buf, Seg->Data, sizeof (Buf));
  Buf[0] = (uint8_t)((Buf[0] & ~0x0Eu) | (4u << 1));
  Vp8hStateInit (&S);
  Ok &= (Vp8hParse (&S, Buf, sizeof (Buf), 0u, &Fr, W, sizeof (W)) == 0) && (strstr (W, "version 4") != NULL);
  memcpy (Buf, Seg->Data, sizeof (Buf));
  Buf[3] = 0x9Cu;
  Vp8hStateInit (&S);
  Ok &= (Vp8hParse (&S, Buf, sizeof (Buf), 0u, &Fr, W, sizeof (W)) == 0) && (strstr (W, "start code") != NULL);
  Vp8hStateInit (&S);
  Ok &= (Vp8hParse (&S, Seg->Data, 64u, 0u, &Fr, W, sizeof (W)) == 0) && (strstr (W, "first partition") != NULL);
  Vp8hStateInit (&S);
  Ok &= (Vp8hParse (&S, Seg->Data + Seg->Off[1], Seg->Off[2] - Seg->Off[1], 1u, &Fr, W, sizeof (W)) == 0) &&
        (strstr (W, "before any key frame") != NULL);
  Why ("last reason: %s", W);
  Expect ("vp8-reject", Ok);
}

/* I420 口径的 MD5：3x3 的 NV12 原生布局（行距 16，色度在 48）拆成 Y 9 字节、U 4 字节、V 4 字节，与直接对 I420 字节算的
   MD5 相同。 */
static void
TestVp8I420Md5 (void)
{
  uint8_t  Native[16 * 3 + 16 * 2];
  uint8_t  I420[9 + 4 + 4];
  char     A[VPA_MD5_HEX_BYTES];
  char     B[VPA_MD5_HEX_BYTES];
  uint32_t X, Y;

  memset (Native, 0xEE, sizeof (Native));
  for (Y = 0u; Y < 3u; Y++) {
    for (X = 0u; X < 3u; X++) {
      Native[Y * 16u + X] = (uint8_t)(10u * Y + X);
      I420[Y * 3u + X] = (uint8_t)(10u * Y + X);
    }
  }
  for (Y = 0u; Y < 2u; Y++) {
    for (X = 0u; X < 2u; X++) {
      Native[48u + Y * 16u + 2u * X] = (uint8_t)(100u + 10u * Y + X);
      Native[48u + Y * 16u + 2u * X + 1u] = (uint8_t)(200u + 10u * Y + X);
      I420[9u + Y * 2u + X] = (uint8_t)(100u + 10u * Y + X);
      I420[13u + Y * 2u + X] = (uint8_t)(200u + 10u * Y + X);
    }
  }
  Vp8hI420Md5 (Native, 16u, 48u, 3u, 3u, A);
  VpaMd5Of (I420, sizeof (I420), B);
  Why ("native %s, i420 %s", A, B);
  Expect ("vp8-i420-md5", strcmp (A, B) == 0);
}

/* ---- JPEG 的 Host 解析（vdecprobe_jpeg.h） ---------------------------------------------------------------------- */

/* 每张内置图的尺寸、分量数、采样与第一个 SOS 的偏移与生成脚本独立走读的结果相同；逐图的特性判据（重启间隔、
   有无 DHT、样本精度、SOF 标记、扫描数、SOF 表号与分量标识、DC 表 bits[1]）在同目录的头里，0xFFFFu 表示不核；
   单扫描图的 scanSize[0] 到文件末尾。 */
static void
TestJpegParseVectors (void)
{
  uint32_t I;
  int      Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; (I < VDVJ_DECODE_COUNT + VDVJ_REJECT_COUNT) && (Ok != 0); I++) {
    const VDVJ_IMAGE *Im = (I < VDVJ_DECODE_COUNT) ? &k_vdvj_decode[I] : &k_vdvj_reject[I - VDVJ_DECODE_COUNT];
    VPJ_PARSE         P;
    char              W[256];

    if (VpjParse (Im->Data, Im->Bytes, &P, W, sizeof (W)) == 0) {
      Why ("%s: %s", Im->Name, W);
      Ok = 0;
      break;
    }
    if ((P.Width != Im->Width) || (P.Height != Im->Height) || (P.Components != Im->Components) ||
        (P.Sampling != Im->Sampling) || (P.Pp.scanOffset[0] != Im->SosOffset) || (P.Pp.width != Im->Width) ||
        (P.Pp.numComponents != Im->Components)) {
      Why ("%s: %ux%u %u comp sampling %u sos %u; want %ux%u %u comp sampling %u sos %u", Im->Name, (unsigned)P.Width,
           (unsigned)P.Height, (unsigned)P.Components, (unsigned)P.Sampling, (unsigned)P.Pp.scanOffset[0],
           (unsigned)Im->Width, (unsigned)Im->Height, (unsigned)Im->Components, (unsigned)Im->Sampling,
           (unsigned)Im->SosOffset);
      Ok = 0;
      break;
    }
    if ((P.ScanCount == 1u) && (P.Pp.scanOffset[0] + P.Pp.scanSize[0] != Im->Bytes)) {
      Why ("%s: scan 0 at %u size %u does not end at the %u-byte end", Im->Name, (unsigned)P.Pp.scanOffset[0],
           (unsigned)P.Pp.scanSize[0], (unsigned)Im->Bytes);
      Ok = 0;
    }
    if ((Im->RestartInterval != 0xFFFFu) && (P.Pp.restartInterval != Im->RestartInterval)) {
      Why ("%s: restart interval %u; want %u", Im->Name, (unsigned)P.Pp.restartInterval, (unsigned)Im->RestartInterval);
      Ok = 0;
      break;
    }
    if ((Im->HaveHuff != 0xFFFFu) && ((uint32_t)P.HaveHuff != Im->HaveHuff)) {
      Why ("%s: huffman tables %d; want %u", Im->Name, P.HaveHuff, (unsigned)Im->HaveHuff);
      Ok = 0;
      break;
    }
    if ((Im->BitDepth != 0xFFFFu) && (P.Pp.bitDepth != Im->BitDepth)) {
      Why ("%s: bit depth %u; want %u", Im->Name, (unsigned)P.Pp.bitDepth, (unsigned)Im->BitDepth);
      Ok = 0;
      break;
    }
    if ((Im->SofMarker != 0xFFFFu) && (P.SofMarker != Im->SofMarker)) {
      Why ("%s: SOF 0x%02X; want 0x%02X", Im->Name, (unsigned)P.SofMarker, (unsigned)Im->SofMarker);
      Ok = 0;
      break;
    }
    if ((Im->ScanCount != 0xFFFFu) && (P.ScanCount != Im->ScanCount)) {
      Why ("%s: scans %u; want %u", Im->Name, (unsigned)P.ScanCount, (unsigned)Im->ScanCount);
      Ok = 0;
      break;
    }
    if ((Im->QTableSelector1 != 0xFFFFu) && (P.Pp.quantizationTableSelector[1] != Im->QTableSelector1)) {
      Why ("%s: qsel1 %u; want %u", Im->Name, (unsigned)P.Pp.quantizationTableSelector[1], (unsigned)Im->QTableSelector1);
      Ok = 0;
      break;
    }
    if ((Im->QTableSelector2 != 0xFFFFu) && (P.Pp.quantizationTableSelector[2] != Im->QTableSelector2)) {
      Why ("%s: qsel2 %u; want %u", Im->Name, (unsigned)P.Pp.quantizationTableSelector[2], (unsigned)Im->QTableSelector2);
      Ok = 0;
      break;
    }
    if ((Im->ComponentId2 != 0xFFFFu) && (P.Pp.componentIdentifier[2] != Im->ComponentId2)) {
      Why ("%s: cid2 %u; want %u", Im->Name, (unsigned)P.Pp.componentIdentifier[2], (unsigned)Im->ComponentId2);
      Ok = 0;
      break;
    }
    if ((Im->HuffBitsDc01 != 0xFFFFu) && (P.Huff.bits_dc[0][1] != Im->HuffBitsDc01)) {
      Why ("%s: DC table 0 bits[1] %u; want %u", Im->Name, (unsigned)P.Huff.bits_dc[0][1], (unsigned)Im->HuffBitsDc01);
      Ok = 0;
      break;
    }
    if ((Im->SosTable2 != 0xFFu) && (P.SosTdTa[2] != Im->SosTable2)) {
      Why ("%s: SOS Cr Td/Ta 0x%02X; want 0x%02X", Im->Name, (unsigned)P.SosTdTa[2], (unsigned)Im->SosTable2);
      Ok = 0;
      break;
    }
  }
  Expect ("jpeg-parse-vectors", Ok);
}

/* 码流不成立与"未指定"取值：缺 SOI、DQT 表号 4、DHT 表号 4、SOF 分量数 0、没有 SOS，各拒一次。 */
static void
TestJpegReject (void)
{
  static const uint8_t k_noSoi[4] = { 0xFF, 0xD9, 0x00, 0x00 };
  static const uint8_t k_dqt4[2 + 4 + 65] = { 0xFF, 0xD8, 0xFF, 0xDB, 0x00, 0x43, 0x04 };
  static const uint8_t k_dht4[2 + 4 + 17] = { 0xFF, 0xD8, 0xFF, 0xC4, 0x00, 0x13, 0x04 };
  static const uint8_t k_sof0[16] = { 0xFF, 0xD8, 0xFF, 0xC0, 0x00, 0x08, 8, 0, 16, 0, 16, 0, 0xFF, 0xD9, 0, 0 };
  static const uint8_t k_nosos[6] = { 0xFF, 0xD8, 0xFF, 0xD9, 0x00, 0x00 };
  VPJ_PARSE P;
  char      W[256];
  int       Ok = 1;

  Ok &= (VpjParse (k_noSoi, sizeof (k_noSoi), &P, W, sizeof (W)) == 0) && (strstr (W, "SOI") != NULL);
  Ok &= (VpjParse (k_dqt4, sizeof (k_dqt4), &P, W, sizeof (W)) == 0) && (strstr (W, "DQT") != NULL) &&
        (strstr (W, "table 4") != NULL);
  Ok &= (VpjParse (k_dht4, sizeof (k_dht4), &P, W, sizeof (W)) == 0) && (strstr (W, "DHT") != NULL) &&
        (strstr (W, "table 4") != NULL);
  Ok &= (VpjParse (k_sof0, sizeof (k_sof0), &P, W, sizeof (W)) == 0) && (strstr (W, "0 components") != NULL);
  Ok &= (VpjParse (k_nosos, sizeof (k_nosos), &P, W, sizeof (W)) == 0) && (strstr (W, "no SOS") != NULL);
  Why ("last reason: %s", W);
  Expect ("jpeg-reject-parse", Ok);
}

/* 4096x4096 的拼图与生成脚本按同一算法拼出的长度、CRC32 相同，走读得到 4096x4096 与同一 SOS 偏移。 */
static void
TestJpegSpliceBig (void)
{
  uint32_t  Room = VDVJ_BIG_BYTES + 4096u;
  uint8_t  *Big = (uint8_t *)malloc (Room);
  uint32_t  Bytes = 0u;
  VPJ_PARSE P;
  char      W[256];
  int       Ok = 0;

  W[0] = '\0';
  if ((Big != NULL) &&
      (VpjSpliceBig (k_vdvj_tile, (uint32_t)sizeof (k_vdvj_tile), 4096u, 4096u, Big, Room, &Bytes, W, sizeof (W)) != 0)) {
    uint32_t Crc = VpjCrc32 (Big, Bytes);

    Ok = (Bytes == VDVJ_BIG_BYTES) && (Crc == VDVJ_BIG_CRC32) && (VpjParse (Big, Bytes, &P, W, sizeof (W)) != 0) &&
         (P.Width == 4096u) && (P.Height == 4096u) && (P.Pp.scanOffset[0] == VDVJ_BIG_SOS) &&
         (P.Sampling == VPJ_SAMP_420) && (P.Pp.restartInterval == 16u);
    Why ("%u bytes crc 0x%08X (want %u, 0x%08X); %s", (unsigned)Bytes, Crc, (unsigned)VDVJ_BIG_BYTES,
         (unsigned)VDVJ_BIG_CRC32, W);
  } else {
    Why ("splice failed: %s", W);
  }
  free (Big);
  Expect ("jpeg-splice-big", Ok);
}

/* 色度换成 4:2:0 与 PSNR 的手算值：4:2:2 的 2x2 色度平面 [10 20; 30 41] 到 2x1，平均为 (10 + 30 + 1) / 2 = 20、
   (20 + 41 + 1) / 2 = 31，取左上为 10、20；4:4:4 的 2x2 [1 2; 3 5] 到 1x1，平均 (1 + 2 + 3 + 5 + 2) / 4 = 3，
   取左上为 1。PSNR：平方和 0 回 99.99；1 个样本差 1 时 10 log10(65025) = 48.13 dB。 */
static void
TestJpegChromaPsnr (void)
{
  static const uint8_t k_422[4] = { 10, 20, 30, 41 };
  static const uint8_t k_444[4] = { 1, 2, 3, 5 };
  uint8_t Avg[2], Dec[2], A1, D1;
  double  P0 = VpjPsnr (0u, 100u);
  double  P1 = VpjPsnr (1u, 1u);

  VpjChromaTo420 (k_422, 2u, 2u, Avg, 2u, 1u, 1);
  VpjChromaTo420 (k_422, 2u, 2u, Dec, 2u, 1u, 0);
  VpjChromaTo420 (k_444, 2u, 2u, &A1, 1u, 1u, 1);
  VpjChromaTo420 (k_444, 2u, 2u, &D1, 1u, 1u, 0);
  Why ("422 avg %u %u dec %u %u; 444 avg %u dec %u; psnr %.2f %.2f", Avg[0], Avg[1], Dec[0], Dec[1], A1, D1, P0, P1);
  Expect ("jpeg-chroma-psnr", (Avg[0] == 20u) && (Avg[1] == 31u) && (Dec[0] == 10u) && (Dec[1] == 20u) && (A1 == 3u) &&
                              (D1 == 1u) && (P0 == VPJ_PSNR_SAME) && (P1 > 48.12) && (P1 < 48.14));
}

/* ---- 旧格式的参照比较与 MPEG-1/2 的文件建段 ---------------------------------------------------------------- */

/* 参照与输出的两个视图比一帧，核对四个读数（逐位相同、偏差大于 2 的样本数、最大偏差、超出块和的块数）。 */
static void
ConfLegacyOne (const char *Name, const VLM_VIEW *Out, const VLM_VIEW *Ref, uint32_t WantBitExact, uint32_t WantGt2,
               uint32_t WantMax, uint32_t WantBeyond, uint16_t *Scratch)
{
  VCL_CMP Cmp;

  VclCompare (Out, Ref, Scratch, &Cmp);
  Why ("bit-exact %u (want %u), beyond 2 %u (want %u), max %u (want %u), beyond blocks %u (want %u)",
       (unsigned)Cmp.BitExact, (unsigned)WantBitExact, (unsigned)Cmp.Gt2, (unsigned)WantGt2, (unsigned)Cmp.Max,
       (unsigned)WantMax, (unsigned)Cmp.Check.BadBlocks, (unsigned)WantBeyond);
  Expect (Name, ((Cmp.BitExact == WantBitExact) && (Cmp.Gt2 == WantGt2) && (Cmp.Max == WantMax) &&
                 (Cmp.Check.BadBlocks == WantBeyond)) ? 1 : 0);
}

/* 32x32 的一帧（亮度 32 行 32 字节，色度 16 行、每行 32 字节的 U、V 交错）。参照全 100，输出按用例改动；
   期望值取自编写者的 unit-cases.txt 的 TOL 各行。 */
static void
TestLegacyYuvTolerance (void)
{
  enum { W = 32, H = 32, CW2 = 32, CH = 16 };
  static uint8_t  RefY[W * H];
  static uint8_t  RefUv[CW2 * CH];
  static uint8_t  OutY[W * H];
  static uint8_t  OutUv[CW2 * CH];
  static uint16_t Scratch[64];         /* 一帧 12 块，留余量 */
  VLM_VIEW        Ref;
  VLM_VIEW        Out;
  uint32_t        X;
  uint32_t        Y;

  memset (RefY, 100, sizeof (RefY));
  memset (RefUv, 100, sizeof (RefUv));
  memcpy (OutY, RefY, sizeof (OutY));
  memcpy (OutUv, RefUv, sizeof (OutUv));
  memset (&Ref, 0, sizeof (Ref));
  Ref.Y = RefY;
  Ref.YPitch = W;
  Ref.Uv = RefUv;
  Ref.UvPitch = CW2;
  Ref.Width = W;
  Ref.Height = H;
  Out = Ref;
  Out.Y = OutY;
  Out.Uv = OutUv;

  /* 相同：逐位相同一帧，没有违例、没有超差块。 */
  ConfLegacyOne ("conf-legacy-yuv-identical", &Out, &Ref, 1u, 0u, 0u, 0u, Scratch);

  /* 一个亮度样本 +3：一处违例、最大偏差 3，块和差 3 在容差之内。 */
  OutY[0] = 103u;
  ConfLegacyOne ("conf-legacy-yuv-one-sample", &Out, &Ref, 0u, 1u, 3u, 0u, Scratch);
  OutY[0] = 100u;

  /* 亮度第 (0,0) 块 256 个样本各 +2：和差 512 不大于容差 512。 */
  for (Y = 0u; Y < 16u; Y++) {
    for (X = 0u; X < 16u; X++) {
      OutY[Y * W + X] = 102u;
    }
  }
  ConfLegacyOne ("conf-legacy-yuv-luma2", &Out, &Ref, 0u, 0u, 2u, 0u, Scratch);

  /* 同一块各 +3：和差 768 超出容差 512，256 处违例。 */
  for (Y = 0u; Y < 16u; Y++) {
    for (X = 0u; X < 16u; X++) {
      OutY[Y * W + X] = 103u;
    }
  }
  ConfLegacyOne ("conf-legacy-yuv-luma3", &Out, &Ref, 0u, 256u, 3u, 1u, Scratch);

  /* 亮度块 +3 与 -3 相间：和差为 0，256 处违例、没有超差块。 */
  for (Y = 0u; Y < 16u; Y++) {
    for (X = 0u; X < 16u; X++) {
      OutY[Y * W + X] = (((X + Y) % 2u) == 0u) ? 103u : 97u;
    }
  }
  ConfLegacyOne ("conf-legacy-yuv-checker", &Out, &Ref, 0u, 256u, 3u, 0u, Scratch);
  memset (OutY, 100, sizeof (OutY));

  /* Cb 第 (0,0) 块 64 个样本各 +2 / 各 +3：和差 128（等于容差）/ 192（超出），违例 0 / 64。 */
  for (Y = 0u; Y < 8u; Y++) {
    for (X = 0u; X < 8u; X++) {
      OutUv[Y * CW2 + 2u * X] = 102u;
    }
  }
  ConfLegacyOne ("conf-legacy-yuv-cb2", &Out, &Ref, 0u, 0u, 2u, 0u, Scratch);
  for (Y = 0u; Y < 8u; Y++) {
    for (X = 0u; X < 8u; X++) {
      OutUv[Y * CW2 + 2u * X] = 103u;
    }
  }
  ConfLegacyOne ("conf-legacy-yuv-cb3", &Out, &Ref, 0u, 64u, 3u, 1u, Scratch);
}

/* 参照文件：长度不是整数帧时拒绝（原因含文件长度与帧字节数）；帧数按长度算，读到末尾之外时拒绝。 */
static void
TestLegacyYuvRef (void)
{
  enum { W = 32, H = 32, FRAME = W * H + 2 * 16 * 16 };
  static uint8_t Buf[3 * FRAME + 1];
  char           Path[520];
  char           Msg[640];
  VCL_REF        R;
  int            Ok;

  memset (Buf, 100, sizeof (Buf));

  /* 比三帧多 1 字节（4609 对 1536）：记 error，原因含文件长度与帧字节数。 */
  Ok = 0;
  if (ConfWriteTemp ("conf-legacy-yuv-odd.yuv", Buf, 3u * FRAME + 1u, Path, sizeof (Path)) != 0) {
    if (VclRefOpen (&R, Path, W, H, Msg, sizeof (Msg)) != 0) {
      VclRefClose (&R);
      Why ("a reference 1 byte longer than three frames was accepted");
    } else if ((strstr (Msg, "4609") == NULL) || (strstr (Msg, "1536") == NULL)) {
      Why ("the reason does not name the length and the frame size: %s", Msg);
    } else {
      Ok = 1;
    }
    remove (Path);
  }
  Expect ("conf-legacy-yuv-ref-length", Ok);

  /* 正好三帧：帧数、帧字节数与块数对得上，第 2 帧读得进来，第 3 帧（从 0 计）拒绝并说明参照有几帧。 */
  Ok = 0;
  memset (&R, 0, sizeof (R));
  if (ConfWriteTemp ("conf-legacy-yuv-three.yuv", Buf, 3u * FRAME, Path, sizeof (Path)) != 0) {
    if (VclRefOpen (&R, Path, W, H, Msg, sizeof (Msg)) == 0) {
      Why ("a three frame reference was refused: %s", Msg);
    } else if ((R.Frames != 3u) || (R.FrameBytes != (size_t)FRAME) || (R.Blocks != VlmBlockCount (W, H))) {
      Why ("frames %u (want 3), frame bytes %u (want %u), blocks %u (want %u)", (unsigned)R.Frames,
           (unsigned)R.FrameBytes, (unsigned)FRAME, (unsigned)R.Blocks, (unsigned)VlmBlockCount (W, H));
      VclRefClose (&R);
    } else if (VclRefRead (&R, 2u, Msg, sizeof (Msg)) == 0) {
      Why ("frame 2 of a three frame reference was refused: %s", Msg);
      VclRefClose (&R);
    } else {
      VLM_VIEW V;

      VclRefView (&R, &V);
      if ((V.Width != W) || (V.Height != H) || (V.Y[0] != 100u)) {
        Why ("the view is %ux%u with first sample %u", (unsigned)V.Width, (unsigned)V.Height, (unsigned)V.Y[0]);
      } else if (VclRefRead (&R, 3u, Msg, sizeof (Msg)) != 0) {
        Why ("frame 3 of a three frame reference was accepted");
      } else if (strstr (Msg, "holds 3 frame(s)") == NULL) {
        Why ("the reason does not name the frame count: %s", Msg);
      } else {
        Ok = 1;
      }
      VclRefClose (&R);
    }
    remove (Path);
  }
  Expect ("conf-legacy-yuv-ref-frames", Ok);
}

/* 输出帧数与参照帧数不同时的结论：fail、first_bad 取较短一侧的长度，原因写两个帧数与参照的路径；
   已经有更早的超差帧时保留它。规则在 VclFrameCountVerdict 里，不依赖设备。 */
static void
TestLegacyYuvCount (void)
{
  char     Msg[640];
  uint32_t FirstBad;
  uint32_t Rc;
  int      Ok;

  /* 输出 4 帧、参照 3 帧：fail，first_bad 取参照的 3。 */
  Msg[0] = '\0';
  FirstBad = VCF_NO_INDEX;
  Rc = VclFrameCountVerdict (4u, 3u, "tcela-6.yuv", VCF_NO_INDEX, &FirstBad, Msg, sizeof (Msg));
  Ok = ((Rc == VCF_FAIL) && (FirstBad == 3u) && (strstr (Msg, "the output has 4 frame(s)") != NULL) &&
        (strstr (Msg, "tcela-6.yuv holds 3 frame(s)") != NULL)) ? 1 : 0;
  if (Ok == 0) {
    Why ("result %u (want %u), first_bad %u (want 3), reason \"%s\"", (unsigned)Rc, (unsigned)VCF_FAIL,
         (unsigned)FirstBad, Msg);
  }
  Expect ("conf-legacy-yuv-count-more", Ok);

  /* 输出 3 帧、参照 4 帧：first_bad 仍是较短一侧的 3。 */
  FirstBad = VCF_NO_INDEX;
  Rc = VclFrameCountVerdict (3u, 4u, "tcela-6.yuv", VCF_NO_INDEX, &FirstBad, Msg, sizeof (Msg));
  Ok = ((Rc == VCF_FAIL) && (FirstBad == 3u) && (strstr (Msg, "the output has 3 frame(s)") != NULL) &&
        (strstr (Msg, "holds 4 frame(s)") != NULL)) ? 1 : 0;
  if (Ok == 0) {
    Why ("result %u (want %u), first_bad %u (want 3), reason \"%s\"", (unsigned)Rc, (unsigned)VCF_FAIL,
         (unsigned)FirstBad, Msg);
  }
  Expect ("conf-legacy-yuv-count-fewer", Ok);

  /* 已经定下第一张超差帧（输出序号 1）：保留它，不换成帧数。 */
  FirstBad = VCF_NO_INDEX;
  Rc = VclFrameCountVerdict (5u, 4u, "tcela-6.yuv", 1u, &FirstBad, Msg, sizeof (Msg));
  Ok = ((Rc == VCF_FAIL) && (FirstBad == 1u)) ? 1 : 0;
  if (Ok == 0) {
    Why ("result %u (want %u), first_bad %u (want the earlier 1)", (unsigned)Rc, (unsigned)VCF_FAIL,
         (unsigned)FirstBad);
  }
  Expect ("conf-legacy-yuv-count-firstbad", Ok);

  /* 第一张超差帧是输出序号 0：0 是有效序号（不是 VCF_NO_INDEX），同样保留。 */
  FirstBad = VCF_NO_INDEX;
  Rc = VclFrameCountVerdict (5u, 4u, "tcela-6.yuv", 0u, &FirstBad, Msg, sizeof (Msg));
  Ok = ((Rc == VCF_FAIL) && (FirstBad == 0u)) ? 1 : 0;
  if (Ok == 0) {
    Why ("first_bad %u (want the earlier 0)", (unsigned)FirstBad);
  }
  Expect ("conf-legacy-yuv-count-firstbad0", Ok);

  /* 帧数相符：不判帧数这一条（逐帧的块和决定结论），first_bad 原样回写、原因不写。 */
  Msg[0] = 'x';
  Msg[1] = '\0';
  FirstBad = 7u;
  Rc = VclFrameCountVerdict (4u, 4u, "tcela-6.yuv", VCF_NO_INDEX, &FirstBad, Msg, sizeof (Msg));
  Ok = ((Rc == VCF_PASS) && (FirstBad == VCF_NO_INDEX) && (Msg[0] == 'x')) ? 1 : 0;
  if (Ok == 0) {
    Why ("result %u (want %u), first_bad %u (want %u), reason \"%s\"", (unsigned)Rc, (unsigned)VCF_PASS,
         (unsigned)FirstBad, (unsigned)VCF_NO_INDEX, Msg);
  }
  Expect ("conf-legacy-yuv-count-equal", Ok);
}

/* 按码流读入并建一段 MPEG-1/2 的基本流。码流不在时 *Skip 置 1；建段失败时 Msg 是原因。
   Seg->Es 指向这里分配的字节，调用方用完 free 它（先 VclM2Free 再 free，顺序不限）。 */
static int
ConfLegacyBuild (const char *Rel, VCL_M2_SEG *Seg, char *Msg, size_t Cap, int *Skip)
{
  char         Path[520];
  uint8_t     *Data = NULL;
  size_t       Bytes = 0u;
  struct _stat St;
  uint32_t     Rc;

  *Skip = 0;
  memset (Seg, 0, sizeof (*Seg));
  snprintf (Path, sizeof (Path), "%s/%s", LegacyExtDir (), Rel);
  if (_stat (Path, &St) != 0) {
    *Skip = 1;
    strcpy (Msg, Path);
    return 0;
  }
  if (VcfReadFile (Path, &Data, &Bytes, Msg, Cap) == 0) {
    return 0;
  }
  Rc = VclM2Build ("test", Data, Bytes, Seg, Msg, Cap);
  if (Rc != VCF_PASS) {
    free (Data);
    return 0;
  }
  Seg->Es = Data;
  Seg->EsBytes = Bytes;
  return 1;
}

/* 一段的逐帧表与实际比对：帧数、第一场图像号与输出次序。期望值取自 unit-cases.txt 的 ORDER 各行。 */
static int
ConfLegacyFramesOk (const VCL_M2_SEG *Seg, const uint32_t *First, const uint32_t *Out, uint32_t Count)
{
  uint32_t I;

  if (Seg->Frames != Count) {
    Why ("%s: %u frame(s), %u expected", Seg->Name, (unsigned)Seg->Frames, (unsigned)Count);
    return 0;
  }
  for (I = 0u; I < Count; I++) {
    if ((Seg->Frame[I].First != First[I]) || (Seg->Frame[I].Out != Out[I])) {
      Why ("%s: frame %u has first picture %u and output %u, want %u and %u", Seg->Name, (unsigned)I,
           (unsigned)Seg->Frame[I].First, (unsigned)Seg->Frame[I].Out, (unsigned)First[I], (unsigned)Out[I]);
      return 0;
    }
  }
  return 1;
}

/* MPEG-1/2 的文件建段：真实码流的图像数、帧数、输出次序、语法与子段，以及 D 图像的拒绝。 */
static void
TestLegacyM2File (void)
{
  static VCL_M2_SEG Seg;
  char              Msg[640];
  int               Skip;
  int               Ok;

  /* tcela-6：帧图像 I P B B，输出次序 0 2 3 1（解码第 0、2、3、1 帧）。 */
  {
    static const uint32_t First[4] = { 0u, 1u, 2u, 3u };
    static const uint32_t Out[4] = { 0u, 3u, 1u, 2u };

    Msg[0] = '\0';
    if (ConfLegacyBuild ("iso-13818-4-video/extracted/Video/bitstreams/main-profile/tcela/tcela-6-slices/"
                         "tcela-6.bits", &Seg, Msg, sizeof (Msg), &Skip) == 0) {
      if (Skip != 0) {
        printf ("SKIP  conf-mpeg2-file-tcela-6: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Msg);
      } else {
        Expect ("conf-mpeg2-file-tcela-6", 0);
      }
    } else {
      Ok = ((Seg.Pictures == 4u) && (Seg.Frames == 4u) && (Seg.Mpeg1 == 0u) && (Seg.SubSegments == 1u) &&
            (Seg.Width == 720u) && (Seg.Height == 480u) && (Seg.Pic[0].Type == 'I') && (Seg.Pic[1].Type == 'P') &&
            (Seg.Pic[2].Type == 'B') && (Seg.Pic[3].Type == 'B')) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u picture(s), %u frame(s), mpeg1 %u, %u sub-segment(s), %ux%u, types %c%c%c%c", (unsigned)Seg.Pictures,
             (unsigned)Seg.Frames, (unsigned)Seg.Mpeg1, (unsigned)Seg.SubSegments, (unsigned)Seg.Width,
             (unsigned)Seg.Height, Seg.Pic[0].Type, Seg.Pic[1].Type, Seg.Pic[2].Type, Seg.Pic[3].Type);
      } else {
        Ok = ConfLegacyFramesOk (&Seg, First, Out, 4u);
      }
      Expect ("conf-mpeg2-file-tcela-6", Ok);
      VclM2Free (&Seg);
      free ((void *)Seg.Es);
    }
  }

  /* MEI.stream16v2：首个序列头之后没有序列扩展，语法记 MPEG-1；输出次序与 tcela-6 相同。 */
  {
    static const uint32_t First[4] = { 0u, 1u, 2u, 3u };
    static const uint32_t Out[4] = { 0u, 3u, 1u, 2u };
    uint8_t              *Es;

    Msg[0] = '\0';
    if (ConfLegacyBuild ("iso-13818-4-video/extracted/Video/bitstreams/main-profile/mei/MEI.stream16v2/"
                         "MEI.stream16v2", &Seg, Msg, sizeof (Msg), &Skip) == 0) {
      if (Skip != 0) {
        printf ("SKIP  conf-mpeg2-file-mpeg1: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Msg);
      } else {
        Expect ("conf-mpeg2-file-mpeg1", 0);
      }
    } else {
      Es = (uint8_t *)Seg.Es;
      Ok = ((Seg.Pictures == 4u) && (Seg.Mpeg1 == 1u) && (Seg.Width == 352u) && (Seg.Height == 240u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u picture(s), mpeg1 %u, %ux%u", (unsigned)Seg.Pictures, (unsigned)Seg.Mpeg1, (unsigned)Seg.Width,
             (unsigned)Seg.Height);
      } else {
        Ok = ConfLegacyFramesOk (&Seg, First, Out, 4u);
      }
      Expect ("conf-mpeg2-file-mpeg1", Ok);
      VclM2Free (&Seg);
      free (Es);
    }
  }

  /* sony-ct3：10 张图（三对场图像加四张帧图像）、7 帧；首场图像号 0 2 3 4 6 8 9，
     输出次序（解码帧 0 1 3 2 5 6 4 的次序）为 0 1 3 2 6 4 5。 */
  {
    static const uint32_t First[7] = { 0u, 2u, 3u, 4u, 6u, 8u, 9u };
    static const uint32_t Out[7] = { 0u, 1u, 3u, 2u, 6u, 4u, 5u };
    uint8_t              *Es;

    Msg[0] = '\0';
    if (ConfLegacyBuild ("iso-13818-4-video/extracted/Video/bitstreams/main-profile/sony/sony-ct3/sony-ct3.bs",
                         &Seg, Msg, sizeof (Msg), &Skip) == 0) {
      if (Skip != 0) {
        printf ("SKIP  conf-mpeg2-file-sony-ct3: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Msg);
      } else {
        Expect ("conf-mpeg2-file-sony-ct3", 0);
      }
    } else {
      Es = (uint8_t *)Seg.Es;
      Ok = ((Seg.Pictures == 10u) && (Seg.Frames == 7u) && (Seg.Pic[0].Structure != 3u) &&
            (Seg.Pic[1].SecondField == 1u) && (Seg.Pic[2].Structure == 3u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u picture(s), %u frame(s), structures %u %u %u", (unsigned)Seg.Pictures, (unsigned)Seg.Frames,
             (unsigned)Seg.Pic[0].Structure, (unsigned)Seg.Pic[1].Structure, (unsigned)Seg.Pic[2].Structure);
      } else {
        Ok = ConfLegacyFramesOk (&Seg, First, Out, 7u);
      }
      Expect ("conf-mpeg2-file-sony-ct3", Ok);
      VclM2Free (&Seg);
      free (Es);
    }
  }

  /* tcela-8：全是场图像，8 张图 4 帧，输出次序与解码次序相同（首场 0 2 4 6）。 */
  {
    static const uint32_t First[4] = { 0u, 2u, 4u, 6u };
    static const uint32_t Out[4] = { 0u, 1u, 2u, 3u };
    uint8_t              *Es;

    Msg[0] = '\0';
    if (ConfLegacyBuild ("iso-13818-4-video/extracted/Video/bitstreams/main-profile/tcela/tcela-8-fp-dp/"
                         "tcela-8.bits", &Seg, Msg, sizeof (Msg), &Skip) == 0) {
      if (Skip != 0) {
        printf ("SKIP  conf-mpeg2-file-tcela-8: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Msg);
      } else {
        Expect ("conf-mpeg2-file-tcela-8", 0);
      }
    } else {
      Es = (uint8_t *)Seg.Es;
      Ok = ((Seg.Pictures == 8u) && (Seg.Frames == 4u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u picture(s), %u frame(s)", (unsigned)Seg.Pictures, (unsigned)Seg.Frames);
      } else {
        Ok = ConfLegacyFramesOk (&Seg, First, Out, 4u);
      }
      Expect ("conf-mpeg2-file-tcela-8", Ok);
      VclM2Free (&Seg);
      free (Es);
    }
  }

  /* tcela-18：31 张 D 图像（picture_coding_type 4），建段报 unsupported，原因写字段与取值。 */
  {
    char         Path[520];
    uint8_t     *Data = NULL;
    size_t       Bytes = 0u;
    struct _stat St;
    uint32_t     Rc;

    snprintf (Path, sizeof (Path), "%s/%s", LegacyExtDir (),
              "iso-13818-4-video/extracted/Video/bitstreams/main-profile/tcela/tcela-18-d-pict/tcela-18.bits");
    if (_stat (Path, &St) != 0) {
      printf ("SKIP  conf-mpeg2-file-d-picture: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
    } else {
      Msg[0] = '\0';
      Ok = 0;
      if (VcfReadFile (Path, &Data, &Bytes, Msg, sizeof (Msg)) != 0) {
        memset (&Seg, 0, sizeof (Seg));
        Rc = VclM2Build ("tcela-18", Data, Bytes, &Seg, Msg, sizeof (Msg));
        Ok = ((Rc == VCF_UNSUPPORTED) && (strstr (Msg, "picture_coding_type=4") != NULL)) ? 1 : 0;
        if (Ok == 0) {
          Why ("build returned %u: %s", (unsigned)Rc, Msg);
        }
        VclM2Free (&Seg);
        free (Data);
      }
      Expect ("conf-mpeg2-file-d-picture", Ok);
    }
  }

  /* 子段：mei_2stream.4f（704x480）与 tcela-6.bits（720x480）首尾拼接，2 个子段、8 帧，
     第二个子段从第 5 张图（从 0 计是第 4 张）起。 */
  {
    char         PathA[520];
    char         PathB[520];
    uint8_t     *A = NULL;
    uint8_t     *B = NULL;
    size_t       ABytes = 0u;
    size_t       BBytes = 0u;
    uint8_t     *All;
    struct _stat St;

    snprintf (PathA, sizeof (PathA), "%s/%s", LegacyExtDir (),
              "iso-13818-4-video/extracted/Video/bitstreams/main-profile/mei/mei.2conftest.4f/mei_2stream.4f");
    snprintf (PathB, sizeof (PathB), "%s/%s", LegacyExtDir (),
              "iso-13818-4-video/extracted/Video/bitstreams/main-profile/tcela/tcela-6-slices/tcela-6.bits");
    if ((_stat (PathA, &St) != 0) || (_stat (PathB, &St) != 0)) {
      printf ("SKIP  conf-mpeg2-file-subsegments: streams not found: %s and %s (set VDECPROBE_EXT_SRC)\n", PathA, PathB);
    } else {
      Msg[0] = '\0';
      Ok = 0;
      if ((VcfReadFile (PathA, &A, &ABytes, Msg, sizeof (Msg)) != 0) &&
          (VcfReadFile (PathB, &B, &BBytes, Msg, sizeof (Msg)) != 0)) {
        All = (uint8_t *)malloc (ABytes + BBytes);
        if (All == NULL) {
          Why ("cannot allocate %u byte(s) for the concatenated stream", (unsigned)(ABytes + BBytes));
        } else {
          memcpy (All, A, ABytes);
          memcpy (All + ABytes, B, BBytes);
          memset (&Seg, 0, sizeof (Seg));
          if (VclM2Build ("joined", All, ABytes + BBytes, &Seg, Msg, sizeof (Msg)) != VCF_PASS) {
            Ok = 0;
          } else {
            Ok = ((Seg.SubSegments == 2u) && (Seg.Pictures == 8u) && (Seg.Frames == 8u) && (Seg.Sub[1].First == 4u) &&
                  (Seg.Sub[0].Width == 704u) && (Seg.Sub[1].Width == 720u) && (Seg.Sub[0].Frames == 4u) &&
                  (Seg.Sub[1].Frames == 4u)) ? 1 : 0;
            if (Ok == 0) {
              Why ("%u sub-segment(s), %u picture(s), %u frame(s), second starts at picture %u, widths %u and %u, "
                   "frames %u and %u", (unsigned)Seg.SubSegments, (unsigned)Seg.Pictures, (unsigned)Seg.Frames,
                   (unsigned)Seg.Sub[1].First, (unsigned)Seg.Sub[0].Width, (unsigned)Seg.Sub[1].Width,
                   (unsigned)Seg.Sub[0].Frames, (unsigned)Seg.Sub[1].Frames);
            }
            VclM2Free (&Seg);
          }
          free (All);
        }
      }
      Expect ("conf-mpeg2-file-subsegments", Ok);
      free (A);
      free (B);
    }
  }
}

/* ---- MPEG-4 Part 2 的文件建段 -------------------------------------------------------------------------------- */

/* 按码流读入并建一段 MPEG-4 Part 2 的基本流。码流不在时 *Skip 置 1，Msg 写路径；建段失败时 Msg 是原因。
   Seg->Es 指向这里分配的字节，调用方用完 free 它（先 VclM4Free 再 free，顺序不限）。 */
static int
ConfLegacyM4Build (const char *Rel, VCL_M4_SEG *Seg, char *Msg, size_t Cap, int *Skip)
{
  char         Path[520];
  struct _stat St;
  uint8_t     *Data = NULL;
  size_t       Bytes = 0u;
  uint32_t     Rc;

  *Skip = 0;
  memset (Seg, 0, sizeof (*Seg));
  snprintf (Path, sizeof (Path), "%s/%s", LegacyExtDir (), Rel);
  if (_stat (Path, &St) != 0) {
    *Skip = 1;
    snprintf (Msg, Cap, "%s", Path);
    return 0;
  }
  if (VcfReadFile (Path, &Data, &Bytes, Msg, Cap) == 0) {
    return 0;
  }
  Rc = VclM4Build ("test", Data, Bytes, Seg, Msg, Cap);
  if (Rc != VCF_PASS) {
    free (Data);
    return 0;
  }
  Seg->Es = Data;
  Seg->EsBytes = Bytes;
  return 1;
}

/* 前 Count 个输出帧各自是哪个解码序号。表的取法：Done 为 1 的 VOP 按 Out 排（Out 跨子段连续）。 */
static int
ConfLegacyM4Order (const VCL_M4_SEG *Seg, const uint32_t *Want, uint32_t Count, char *Msg, size_t Cap)
{
  uint32_t Map[16];
  uint32_t I;

  if (Count > (uint32_t)(sizeof (Map) / sizeof (Map[0]))) {
    snprintf (Msg, Cap, "the case asks for %u output frame(s), the table holds %u", (unsigned)Count,
              (unsigned)(sizeof (Map) / sizeof (Map[0])));
    return 0;
  }
  for (I = 0u; I < Count; I++) {
    Map[I] = VCL_NONE;
  }
  for (I = 0u; I < Seg->Vops; I++) {
    if ((Seg->Vop[I].Done != 0u) && (Seg->Vop[I].Out < Count)) {
      Map[Seg->Vop[I].Out] = I;
    }
  }
  for (I = 0u; I < Count; I++) {
    if (Map[I] != Want[I]) {
      snprintf (Msg, Cap, "output %u is decode index %u (want %u)", (unsigned)I, (unsigned)Map[I], (unsigned)Want[I]);
      return 0;
    }
  }
  return 1;
}

/* MPEG-4 Part 2 的文件建段：真实码流的 VOP 数、类型、输出次序、子段与读出 VOL 的几项，以及三个拒绝。
   期望值取自编写者的 unit-cases.txt（ORDER 各行）与 m4v-summary.txt。 */
static void
TestLegacyM4File (void)
{
  static VCL_M4_SEG Seg;
  char              Msg[640];
  int               Skip;
  int               Ok;

  /* a1ge12_asp_L1：I 与 B-VOP（11 个 I、90 个 B，没有 P），前 12 个 VOP 按解码次序是 I I B B B B B B B B B I，
     输出次序（解码序号）0 2 3 4 5 6 7 8 9 10 1 12。 */
  {
    static const uint32_t Out[12] = { 0u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 1u, 12u };
    static const char     Types[13] = "IIBBBBBBBBBI";
    uint32_t              I;
    uint32_t              Count[3] = { 0u, 0u, 0u };
    uint8_t              *Es;

    Msg[0] = '\0';
    if (ConfLegacyM4Build ("iso-14496-4-video/extracted/c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_"
                           "Bitstreams/c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_Bitstreams.zip/"
                           "a1ge12_asp_L1.bits", &Seg, Msg, sizeof (Msg), &Skip) == 0) {
      if (Skip != 0) {
        printf ("SKIP  conf-mpeg4-file-i-and-b: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Msg);
      } else {
        Expect ("conf-mpeg4-file-i-and-b", 0);
      }
    } else {
      Es = (uint8_t *)Seg.Es;
      for (I = 0u; I < Seg.Vops; I++) {
        Count[(Seg.Vop[I].Type == 'I') ? 0u : ((Seg.Vop[I].Type == 'P') ? 1u : 2u)]++;
      }
      Ok = ((Seg.Vops == 101u) && (Seg.Frames == 101u) && (Seg.SubSegments == 1u) && (Count[0] == 11u) &&
            (Count[1] == 0u) && (Count[2] == 90u) && (Seg.Width == 352u) && (Seg.Height == 288u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u VOP(s), %u frame(s), %u sub-segment(s), I %u P %u B %u, %ux%u", (unsigned)Seg.Vops,
             (unsigned)Seg.Frames, (unsigned)Seg.SubSegments, (unsigned)Count[0], (unsigned)Count[1],
             (unsigned)Count[2], (unsigned)Seg.Width, (unsigned)Seg.Height);
      } else {
        char Got[13];

        for (I = 0u; I < 12u; I++) {
          Got[I] = Seg.Vop[I].Type;
        }
        Got[12] = '\0';
        if (memcmp (Got, Types, 12u) != 0) {
          Why ("the first 12 VOP types are %s (want %s)", Got, Types);
          Ok = 0;
        }
      }
      if (Ok != 0) {
        Ok = ConfLegacyM4Order (&Seg, Out, 12u, Msg, sizeof (Msg));
        if (Ok == 0) {
          Why ("%s", Msg);
        }
      }
      Expect ("conf-mpeg4-file-i-and-b", Ok);
      VclM4Free (&Seg);
      free (Es);
    }
  }

  /* vcon_a1ge_13_asp_l1：I、P、B 与四分之一像素（quarter_sample 1），前 12 个输出帧的解码序号
     0 2 3 1 5 6 4 8 9 7 11 12。 */
  {
    static const uint32_t Out[12] = { 0u, 2u, 3u, 1u, 5u, 6u, 4u, 8u, 9u, 7u, 11u, 12u };
    uint8_t              *Es;

    Msg[0] = '\0';
    if (ConfLegacyM4Build ("iso-14496-4-video/extracted/c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_"
                           "Bitstreams/c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_Bitstreams.zip/"
                           "vcon_a1ge_13_asp_l1.bits", &Seg, Msg, sizeof (Msg), &Skip) == 0) {
      if (Skip != 0) {
        printf ("SKIP  conf-mpeg4-file-ipb: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Msg);
      } else {
        Expect ("conf-mpeg4-file-ipb", 0);
      }
    } else {
      Es = (uint8_t *)Seg.Es;
      Ok = ((Seg.Vops == 100u) && (Seg.Frames == 100u) && (Seg.QuarterSample == 1u) && (Seg.Interlaced == 0u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u VOP(s), %u frame(s), quarter_sample %u, interlaced %u", (unsigned)Seg.Vops, (unsigned)Seg.Frames,
             (unsigned)Seg.QuarterSample, (unsigned)Seg.Interlaced);
      } else {
        Ok = ConfLegacyM4Order (&Seg, Out, 12u, Msg, sizeof (Msg));
        if (Ok == 0) {
          Why ("%s", Msg);
        }
      }
      Expect ("conf-mpeg4-file-ipb", Ok);
      VclM4Free (&Seg);
      free (Es);
    }
  }

  /* vcon_ge_1_asp_l4：隔行（interlaced 1）、1920x1088、41 个 VOP。 */
  {
    uint8_t *Es;

    Msg[0] = '\0';
    if (ConfLegacyM4Build ("iso-14496-4-video/extracted/c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_"
                           "Bitstreams/c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_Bitstreams.zip/"
                           "vcon_ge_1_asp_l4.bits", &Seg, Msg, sizeof (Msg), &Skip) == 0) {
      if (Skip != 0) {
        printf ("SKIP  conf-mpeg4-file-interlaced: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Msg);
      } else {
        Expect ("conf-mpeg4-file-interlaced", 0);
      }
    } else {
      Es = (uint8_t *)Seg.Es;
      Ok = ((Seg.Interlaced == 1u) && (Seg.Vops == 41u) && (Seg.Frames == 41u) && (Seg.Width == 1920u) &&
            (Seg.Height == 1088u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("interlaced %u, %u VOP(s), %u frame(s), %ux%u", (unsigned)Seg.Interlaced, (unsigned)Seg.Vops,
             (unsigned)Seg.Frames, (unsigned)Seg.Width, (unsigned)Seg.Height);
      }
      Expect ("conf-mpeg4-file-interlaced", Ok);
      VclM4Free (&Seg);
      free (Es);
    }
  }

  /* nok_720p：两个 VOL（尺寸相同）不切子段，60 个 VOP。 */
  {
    uint8_t *Es;

    Msg[0] = '\0';
    if (ConfLegacyM4Build ("iso-14496-4-video/extracted/c046298_ISOIEC_14496-4_2004_Amd_28_2008_bitstreams/"
                           "C046298e_Electronic_inserts/nok_720p.cmp", &Seg, Msg, sizeof (Msg), &Skip) == 0) {
      if (Skip != 0) {
        printf ("SKIP  conf-mpeg4-file-two-vols: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Msg);
      } else {
        Expect ("conf-mpeg4-file-two-vols", 0);
      }
    } else {
      Es = (uint8_t *)Seg.Es;
      Ok = ((Seg.SubSegments == 1u) && (Seg.Vops == 60u) && (Seg.Frames == 60u) && (Seg.Width == 1280u) &&
            (Seg.Height == 720u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u sub-segment(s), %u VOP(s), %u frame(s), %ux%u", (unsigned)Seg.SubSegments, (unsigned)Seg.Vops,
             (unsigned)Seg.Frames, (unsigned)Seg.Width, (unsigned)Seg.Height);
      }
      Expect ("conf-mpeg4-file-two-vols", Ok);
      VclM4Free (&Seg);
      free (Es);
    }
  }

  /* vcon-asp5L0：GMC（sprite_enable 2）与 S-VOP，建段报 unsupported，原因写字段与取值。 */
  {
    char         Path[520];
    struct _stat St;
    uint8_t     *Data = NULL;
    size_t       Bytes = 0u;
    uint32_t     Rc;

    snprintf (Path, sizeof (Path), "%s/%s", LegacyExtDir (),
              "iso-14496-4-video/extracted/C051232_ISO_IEC_14496_4_2004_Amd_1_2005_Cor_2_2008_bitstreams/"
              "C051232e_Electronic inserts/advanced_simple/vcon-asp5L0.bits");
    if (_stat (Path, &St) != 0) {
      printf ("SKIP  conf-mpeg4-file-gmc: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
    } else {
      Msg[0] = '\0';
      Ok = 0;
      if (VcfReadFile (Path, &Data, &Bytes, Msg, sizeof (Msg)) != 0) {
        memset (&Seg, 0, sizeof (Seg));
        Rc = VclM4Build ("vcon-asp5L0", Data, Bytes, &Seg, Msg, sizeof (Msg));
        Ok = ((Rc == VCF_UNSUPPORTED) && (strstr (Msg, "sprite_enable=2") != NULL)) ? 1 : 0;
        if (Ok == 0) {
          Why ("build returned %u: %s", (unsigned)Rc, Msg);
        }
        VclM4Free (&Seg);
        free (Data);
      }
      Expect ("conf-mpeg4-file-gmc", Ok);
    }
  }

  /* ti_vga：数据分割（data_partitioned 1），建段报 unsupported，原因写字段与取值。 */
  {
    char         Path[520];
    struct _stat St;
    uint8_t     *Data = NULL;
    size_t       Bytes = 0u;
    uint32_t     Rc;

    snprintf (Path, sizeof (Path), "%s/%s", LegacyExtDir (),
              "iso-14496-4-video/extracted/c041491_ISO_IEC0_14496-4_2004_Amd_10_2005_Conformance_Testing/"
              "A6-GE19/A6-GE19/ti_vga.cmp");
    if (_stat (Path, &St) != 0) {
      printf ("SKIP  conf-mpeg4-file-data-partitioned: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
    } else {
      Msg[0] = '\0';
      Ok = 0;
      if (VcfReadFile (Path, &Data, &Bytes, Msg, sizeof (Msg)) != 0) {
        memset (&Seg, 0, sizeof (Seg));
        Rc = VclM4Build ("ti_vga", Data, Bytes, &Seg, Msg, sizeof (Msg));
        Ok = ((Rc == VCF_UNSUPPORTED) && (strstr (Msg, "data_partitioned=1") != NULL)) ? 1 : 0;
        if (Ok == 0) {
          Why ("build returned %u: %s", (unsigned)Rc, Msg);
        }
        VclM4Free (&Seg);
        free (Data);
      }
      Expect ("conf-mpeg4-file-data-partitioned", Ok);
    }
  }

  /* N-VOP：取 vcon_a1ge_13_asp_l1 第 1 个 P-VOP 的头，把 vop_coded 那一位改为 0 并截到该字节，接在第 0 个
     VOP 之后：2 个 VOP、1 帧输出，不编码的 VOP 计 1 个。 */
  {
    char         Path[520];
    struct _stat St;
    uint8_t     *Data = NULL;
    size_t       Bytes = 0u;
    uint8_t     *New = NULL;
    VLM4_WALK    W;
    VLM4_VOP     V;
    char         WalkWhy[400];

    snprintf (Path, sizeof (Path), "%s/%s", LegacyExtDir (),
              "iso-14496-4-video/extracted/c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_Bitstreams/"
              "c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_Bitstreams.zip/vcon_a1ge_13_asp_l1.bits");
    if (_stat (Path, &St) != 0) {
      printf ("SKIP  conf-mpeg4-file-nvop: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
    } else {
      Ok = 0;
      Msg[0] = '\0';
      if (VcfReadFile (Path, &Data, &Bytes, Msg, sizeof (Msg)) != 0) {
        Vlm4WalkInit (&W, Data, (uint32_t)Bytes);
        WalkWhy[0] = '\0';
        if ((Vlm4Next (&W, &V, WalkWhy, sizeof (WalkWhy)) != 1) || (V.Type != 'I')) {
          Why ("the first VOP is not an I-VOP: %s", WalkWhy);
        } else if ((Vlm4Next (&W, &V, WalkWhy, sizeof (WalkWhy)) != 1) || (V.Type != 'P')) {
          Why ("the second VOP is not a P-VOP: %s", WalkWhy);
        } else {
          uint32_t Off = V.VopOffset;
          uint32_t Bit = V.CodedBit;
          uint32_t Keep = Bit / 8u + 1u;

          New = (uint8_t *)malloc ((size_t)Off + (size_t)Keep);
          if (New == NULL) {
            Why ("cannot allocate %u byte(s) for the N-VOP case", (unsigned)(Off + Keep));
          } else {
            memcpy (New, Data, Off);
            memcpy (New + Off, Data + Off, Keep);
            New[Off + Bit / 8u] = (uint8_t)(New[Off + Bit / 8u] & (uint8_t)~(0x80u >> (Bit % 8u)));
            memset (&Seg, 0, sizeof (Seg));
            if (VclM4Build ("nvop", New, (size_t)Off + (size_t)Keep, &Seg, Msg, sizeof (Msg)) != VCF_PASS) {
              Why ("the N-VOP stream was refused: %s", Msg);
            } else {
              Ok = ((Seg.Vops == 2u) && (Seg.Frames == 1u) && (Seg.NotCoded == 1u) && (Seg.Vop[1].Coded == 0u) &&
                    (Seg.Vop[1].Out == VCL_NONE)) ? 1 : 0;
              if (Ok == 0) {
                Why ("%u VOP(s), %u frame(s), %u not-coded, second coded %u out %u", (unsigned)Seg.Vops,
                     (unsigned)Seg.Frames, (unsigned)Seg.NotCoded, (unsigned)Seg.Vop[1].Coded,
                     (unsigned)Seg.Vop[1].Out);
              }
              VclM4Free (&Seg);
            }
            free (New);
          }
        }
        free (Data);
      }
      Expect ("conf-mpeg4-file-nvop", Ok);
    }
  }

  /* 子段：vcon_a1ge_13_asp_l1（352x288）与 vcon_a1ge_13_asp_l3（720x576）首尾拼接，2 个子段、200 个 VOP，
     第二个子段从第 100 个 VOP 起。 */
  {
    char         PathA[520];
    char         PathB[520];
    struct _stat St;
    uint8_t     *A = NULL;
    uint8_t     *B = NULL;
    size_t       ABytes = 0u;
    size_t       BBytes = 0u;
    uint8_t     *All = NULL;

    snprintf (PathA, sizeof (PathA), "%s/%s", LegacyExtDir (),
              "iso-14496-4-video/extracted/c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_Bitstreams/"
              "c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_Bitstreams.zip/vcon_a1ge_13_asp_l1.bits");
    snprintf (PathB, sizeof (PathB), "%s/%s", LegacyExtDir (),
              "iso-14496-4-video/extracted/c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_Bitstreams/"
              "c041935_ISO_IEC_14496-4_2004_Amd_1_2005_Cor_1_2005_Bitstreams.zip/vcon_a1ge_13_asp_l3.bits");
    if ((_stat (PathA, &St) != 0) || (_stat (PathB, &St) != 0)) {
      printf ("SKIP  conf-mpeg4-file-subsegments: streams not found: %s and %s (set VDECPROBE_EXT_SRC)\n", PathA,
              PathB);
    } else {
      Ok = 0;
      Msg[0] = '\0';
      if ((VcfReadFile (PathA, &A, &ABytes, Msg, sizeof (Msg)) != 0) &&
          (VcfReadFile (PathB, &B, &BBytes, Msg, sizeof (Msg)) != 0)) {
        All = (uint8_t *)malloc (ABytes + BBytes);
        if (All == NULL) {
          Why ("cannot allocate %u byte(s) for the concatenated stream", (unsigned)(ABytes + BBytes));
        } else {
          memcpy (All, A, ABytes);
          memcpy (All + ABytes, B, BBytes);
          memset (&Seg, 0, sizeof (Seg));
          if (VclM4Build ("joined", All, ABytes + BBytes, &Seg, Msg, sizeof (Msg)) != VCF_PASS) {
            Why ("the concatenated stream was refused: %s", Msg);
          } else {
            Ok = ((Seg.SubSegments == 2u) && (Seg.Vops == 200u) && (Seg.Frames == 200u) && (Seg.Sub[1].First == 100u) &&
                  (Seg.Sub[0].Vops == 100u) && (Seg.Sub[1].Vops == 100u) && (Seg.Sub[0].Width == 352u) &&
                  (Seg.Sub[1].Width == 720u) && (Seg.Sub[1].Height == 576u)) ? 1 : 0;
            if (Ok == 0) {
              Why ("%u sub-segment(s), %u VOP(s), %u frame(s), second starts at %u, VOPs %u and %u, sizes %ux%u and "
                   "%ux%u", (unsigned)Seg.SubSegments, (unsigned)Seg.Vops, (unsigned)Seg.Frames,
                   (unsigned)Seg.Sub[1].First, (unsigned)Seg.Sub[0].Vops, (unsigned)Seg.Sub[1].Vops,
                   (unsigned)Seg.Sub[0].Width, (unsigned)Seg.Sub[0].Height, (unsigned)Seg.Sub[1].Width,
                   (unsigned)Seg.Sub[1].Height);
            }
            VclM4Free (&Seg);
          }
          free (All);
        }
      }
      Expect ("conf-mpeg4-file-subsegments", Ok);
      free (A);
      free (B);
    }
  }
}

/* ---- VP8 的文件建段（-vp8 -file） --------------------------------------------------------------------------- */

/* 读一段 IVF 并建成 VP8 的段：*DataSet 交出码流字节（调用方 free），帧表与子段表由 VclV8Free 释放。
   段名取文件名去掉扩展名（与探针取段名同一函数）。 */
static int
ConfVp8BuildFile (const char *Path, VP8H_FILE_SEG *Seg, uint8_t **DataSet, char *Why, size_t Cap)
{
  uint8_t *Data = NULL;
  size_t   Bytes = 0u;
  char     Name[128];

  *DataSet = NULL;
  memset (Seg, 0, sizeof (*Seg));
  if (VcfReadFile (Path, &Data, &Bytes, Why, Cap) == 0) {
    return 0;
  }
  VdcSegmentName (Path, Name, sizeof (Name));
  if (VclV8Build (Name, Data, Bytes, Seg, Why, Cap) != VCF_PASS) {
    free (Data);
    return 0;
  }
  *DataSet = Data;
  return 1;
}

/* 把两段帧拼成一份 IVF：32 字节文件头照 Header 拷、帧数写 Count，随后逐帧写 12 字节帧头与载荷。
   Sizes 与 Data 是各帧的字节数与载荷。返回 malloc 得到的缓冲，*OutBytes 是总字节数。 */
static uint8_t *
ConfVp8SpliceIvf (const uint8_t *Header, const uint32_t *Sizes, const uint8_t *const *Data, uint32_t Count,
                  size_t *OutBytes)
{
  size_t   Total = 32u;
  uint8_t *Ivf;
  size_t   Pos;
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    Total += 12u + Sizes[I];
  }
  Ivf = (uint8_t *)malloc (Total);
  if (Ivf == NULL) {
    *OutBytes = 0u;
    return NULL;
  }
  memcpy (Ivf, Header, 32u);
  Ivf[24] = (uint8_t)(Count & 0xFFu);
  Ivf[25] = (uint8_t)((Count >> 8) & 0xFFu);
  Ivf[26] = (uint8_t)((Count >> 16) & 0xFFu);
  Ivf[27] = (uint8_t)((Count >> 24) & 0xFFu);
  Pos = 32u;
  for (I = 0u; I < Count; I++) {
    memset (Ivf + Pos, 0, 12u);                    /* 时间戳不参与建段 */
    Ivf[Pos + 0u] = (uint8_t)(Sizes[I] & 0xFFu);
    Ivf[Pos + 1u] = (uint8_t)((Sizes[I] >> 8) & 0xFFu);
    Ivf[Pos + 2u] = (uint8_t)((Sizes[I] >> 16) & 0xFFu);
    Ivf[Pos + 3u] = (uint8_t)((Sizes[I] >> 24) & 0xFFu);
    memcpy (Ivf + Pos + 12u, Data[I], Sizes[I]);
    Pos += 12u + Sizes[I];
  }
  *OutBytes = Total;
  return Ivf;
}

/* VP8 的文件建段：真实码流的帧数、输出帧数、尺寸、子段与隐藏帧，-md5 清单的行形，fourcc 的拒绝，以及
   两段真实码流首尾拼成一份 IVF 时的子段切分。期望值取自 vp8-expect.tsv 与 unit-cases.txt 的 VP8 两行。 */
static void
TestVp8File (void)
{
  static VP8H_FILE_SEG Seg;
  static VCF_SEG       Full;
  char                 Path[520];
  char                 Msg[640];
  uint8_t             *Ivf = NULL;
  struct _stat         St;
  uint32_t             Rc;
  int                  Ok;

  /* comprehensive-001：29 帧、29 个输出，176x144，1 个子段；第 0 帧是关键帧且要显示。 */
  snprintf (Path, sizeof (Path), "%s/vp8-test-vectors/vp80-00-comprehensive-001.ivf", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-vp8-file-001: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    Msg[0] = '\0';
    if (ConfVp8BuildFile (Path, &Seg, &Ivf, Msg, sizeof (Msg)) == 0) {
      Why ("the build failed: %s", Msg);
      Expect ("conf-vp8-file-001", 0);
    } else {
      Ok = ((Seg.Frames == 29u) && (Seg.Output == 29u) && (Seg.SubSegments == 1u) && (Seg.Width == 176u) &&
            (Seg.Height == 144u) && (Seg.Sub[0].Width == 176u) && (Seg.Sub[0].Height == 144u) &&
            (Seg.Sub[0].First == 0u) && (Seg.Sub[0].Frames == 29u) && (Seg.Frame[0].Key == 1u) &&
            (Seg.Frame[0].Show == 1u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u frame(s), %u output(s), %u sub-segment(s), %ux%u, sub0 %ux%u first %u frames %u, frame0 key %u "
             "show %u", (unsigned)Seg.Frames, (unsigned)Seg.Output, (unsigned)Seg.SubSegments, (unsigned)Seg.Width,
             (unsigned)Seg.Height, (unsigned)Seg.Sub[0].Width, (unsigned)Seg.Sub[0].Height,
             (unsigned)Seg.Sub[0].First, (unsigned)Seg.Sub[0].Frames, (unsigned)Seg.Frame[0].Key,
             (unsigned)Seg.Frame[0].Show);
      }
      Expect ("conf-vp8-file-001", Ok);
      VclV8Free (&Seg);
      free (Ivf);
      Ivf = NULL;
    }
  }

  /* comprehensive-018：第 0 帧是关键帧但 show_frame 为 0，29 帧里 28 个输出（unit-cases.txt 的 hidden=[0]）。 */
  snprintf (Path, sizeof (Path), "%s/vp8-test-vectors/vp80-00-comprehensive-018.ivf", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-vp8-file-018: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    Msg[0] = '\0';
    if (ConfVp8BuildFile (Path, &Seg, &Ivf, Msg, sizeof (Msg)) == 0) {
      Why ("the build failed: %s", Msg);
      Expect ("conf-vp8-file-018", 0);
    } else {
      Ok = ((Seg.Frames == 29u) && (Seg.Output == 28u) && (Seg.Frame[0].Key == 1u) && (Seg.Frame[0].Show == 0u) &&
            (Seg.Frame[1].Show == 1u) && (Seg.Sub[0].Frames == 29u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u frame(s), %u output(s), frame0 key %u show %u, frame1 show %u", (unsigned)Seg.Frames,
             (unsigned)Seg.Output, (unsigned)Seg.Frame[0].Key, (unsigned)Seg.Frame[0].Show,
             (unsigned)Seg.Frame[1].Show);
      }
      Expect ("conf-vp8-file-018", Ok);
      VclV8Free (&Seg);
      free (Ivf);
      Ivf = NULL;
    }
  }

  /* comprehensive-006：奇数尺寸 175x143，48 帧，48 个输出。 */
  snprintf (Path, sizeof (Path), "%s/vp8-test-vectors/vp80-00-comprehensive-006.ivf", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-vp8-file-006: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    Msg[0] = '\0';
    if (ConfVp8BuildFile (Path, &Seg, &Ivf, Msg, sizeof (Msg)) == 0) {
      Why ("the build failed: %s", Msg);
      Expect ("conf-vp8-file-006", 0);
    } else {
      Ok = ((Seg.Frames == 48u) && (Seg.Output == 48u) && (Seg.Width == 175u) && (Seg.Height == 143u) &&
            (Seg.Sub[0].Width == 175u) && (Seg.Sub[0].Height == 143u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("%u frame(s), %u output(s), %ux%u, sub0 %ux%u", (unsigned)Seg.Frames, (unsigned)Seg.Output,
             (unsigned)Seg.Width, (unsigned)Seg.Height, (unsigned)Seg.Sub[0].Width, (unsigned)Seg.Sub[0].Height);
      }
      Expect ("conf-vp8-file-006", Ok);
      VclV8Free (&Seg);
      free (Ivf);
      Ivf = NULL;
    }
  }

  /* -md5 的清单：套件的行形是「摘要 + 两个空格 + 帧文件名」，VdcParseFrameList 只读第一列；29 行，第 0 行
     摘要为 83c78b5db579710f61f9354d5c51e8c8（文件第一行的前 32 个字符）。 */
  snprintf (Path, sizeof (Path), "%s/vp8-test-vectors/vp80-00-comprehensive-001.ivf.md5", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-vp8-file-list: list not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    uint8_t       *Text = NULL;
    size_t         Bytes = 0u;
    VPA_MD5_ENTRY *Entries = NULL;
    uint32_t       Count = 0u;

    Msg[0] = '\0';
    Ok = 0;
    if (VcfReadFile (Path, &Text, &Bytes, Msg, sizeof (Msg)) == 0) {
      Why ("the list could not be read: %s", Msg);
    } else {
      Rc = (uint32_t)VdcLoadFrameList ((const char *)Text, Bytes, Path, &Entries, &Count, Msg, sizeof (Msg));
      Ok = ((Rc == VDC_OK) && (Count == 29u) && (Entries != NULL) &&
            (strcmp (Entries[0].Hex, "83c78b5db579710f61f9354d5c51e8c8") == 0)) ? 1 : 0;
      if (Ok == 0) {
        Why ("the list read %u line(s) (want 29), first digest %s: %s", (unsigned)Count,
             (Entries != NULL) ? Entries[0].Hex : "-", Msg);
      }
      VdcFrameListFree (Entries);
      free (Text);
    }
    Expect ("conf-vp8-file-list", Ok);
  }

  /* fourcc 不对：VP90 的 IVF 交给 -vp8 记 error，原因写两边的 fourcc（VcfContainerForCodec 的拒绝）。 */
  snprintf (Path, sizeof (Path), "%s/libvpx-vp9-full/vp90-2-09-subpixel-00.ivf", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-vp8-file-fourcc: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    Msg[0] = '\0';
    memset (&Full, 0, sizeof (Full));
    Rc = VcfBuild (VCF_CODEC_VP8, Path, VPA_UNIT_IVF, &Full, Msg, sizeof (Msg));
    Ok = ((Rc == VCF_ERROR) && (strstr (Msg, "VP90") != NULL) && (strstr (Msg, "VP80") != NULL)) ? 1 : 0;
    if (Ok == 0) {
      Why ("the build returned %u: %s", (unsigned)Rc, Msg);
    }
    Expect ("conf-vp8-file-fourcc", Ok);
    VcfSegFree (&Full);
  }

  /* 子段：comprehensive-001（176x144、29 帧）与 comprehensive-008（1432x888、2 帧）的帧表首尾拼成一份
     IVF，2 个子段、31 帧，第二个子段从第 29 帧起。 */
  {
    char          PathB[520];
    uint8_t      *A = NULL;
    uint8_t      *B = NULL;
    size_t        ABytes = 0u;
    size_t        BBytes = 0u;
    VPA_IVF       Ha;
    VPA_IVF       Hb;
    VPA_IVF_FRAME *Fa = NULL;
    VPA_IVF_FRAME *Fb = NULL;
    uint32_t      Ca = 0u;
    uint32_t      Cb = 0u;
    uint32_t      Sizes[64];
    const uint8_t *Parts[64];
    uint8_t      *All = NULL;
    size_t        AllBytes = 0u;
    uint32_t      I;

    snprintf (Path, sizeof (Path), "%s/vp8-test-vectors/vp80-00-comprehensive-001.ivf", LegacyExtDir ());
    snprintf (PathB, sizeof (PathB), "%s/vp8-test-vectors/vp80-00-comprehensive-008.ivf", LegacyExtDir ());
    if ((_stat (Path, &St) != 0) || (_stat (PathB, &St) != 0)) {
      printf ("SKIP  conf-vp8-file-subsegments: streams not found: %s and %s (set VDECPROBE_EXT_SRC)\n", Path, PathB);
    } else {
      Ok = 0;
      Msg[0] = '\0';
      memset (&Ha, 0, sizeof (Ha));
      memset (&Hb, 0, sizeof (Hb));
      if ((VcfReadFile (Path, &A, &ABytes, Msg, sizeof (Msg)) != 0) &&
          (VcfReadFile (PathB, &B, &BBytes, Msg, sizeof (Msg)) != 0)) {
        if ((VpaIvfParseFourCc (A, ABytes, (const uint8_t *)"VP80", &Ha) != VPA_OK) ||
            (VpaIvfParseFourCc (B, BBytes, (const uint8_t *)"VP80", &Hb) != VPA_OK)) {
          Why ("the IVF headers did not parse: %s", Msg);
        } else if ((Ha.FrameCount > 32u) || (Hb.FrameCount > 32u)) {
          Why ("unexpected frame counts %u and %u", (unsigned)Ha.FrameCount, (unsigned)Hb.FrameCount);
        } else {
          Fa = (VPA_IVF_FRAME *)calloc ((size_t)Ha.FrameCount, sizeof (Fa[0]));
          Fb = (VPA_IVF_FRAME *)calloc ((size_t)Hb.FrameCount, sizeof (Fb[0]));
          if ((Fa == NULL) || (Fb == NULL)) {
            Why ("calloc failed for the frame tables");
          } else if ((VpaIvfParseFramesFourCc (A, ABytes, (const uint8_t *)"VP80", &Ha, Fa, Ha.FrameCount, &Ca) !=
                      VPA_OK) ||
                     (VpaIvfParseFramesFourCc (B, BBytes, (const uint8_t *)"VP80", &Hb, Fb, Hb.FrameCount, &Cb) !=
                      VPA_OK)) {
            Why ("the IVF frame tables did not parse: %s", Msg);
          } else {
            for (I = 0u; I < Ca; I++) {
              Sizes[I] = Fa[I].Bytes;
              Parts[I] = Fa[I].Data;
            }
            for (I = 0u; I < Cb; I++) {
              Sizes[Ca + I] = Fb[I].Bytes;
              Parts[Ca + I] = Fb[I].Data;
            }
            All = ConfVp8SpliceIvf (A, Sizes, Parts, Ca + Cb, &AllBytes);
            if (All == NULL) {
              Why ("malloc failed for the %u-byte spliced IVF", (unsigned)AllBytes);
            } else {
              memset (&Seg, 0, sizeof (Seg));
              if (VclV8Build ("spliced", All, AllBytes, &Seg, Msg, sizeof (Msg)) != VCF_PASS) {
                Why ("the spliced stream was refused: %s", Msg);
              } else {
                Ok = ((Seg.Frames == 31u) && (Seg.SubSegments == 2u) && (Seg.Sub[1].First == 29u) &&
                      (Seg.Sub[0].Width == 176u) && (Seg.Sub[0].Height == 144u) && (Seg.Sub[1].Width == 1432u) &&
                      (Seg.Sub[1].Height == 888u) && (Seg.Sub[1].Frames == 2u) && (Seg.Frame[29].Key == 1u) &&
                      (Seg.Width == 176u)) ? 1 : 0;
                if (Ok == 0) {
                  Why ("%u frame(s), %u sub-segment(s), second starts at %u with %u frame(s) %ux%u, first sub %ux%u, "
                       "width %u", (unsigned)Seg.Frames, (unsigned)Seg.SubSegments, (unsigned)Seg.Sub[1].First,
                       (unsigned)Seg.Sub[1].Frames, (unsigned)Seg.Sub[1].Width, (unsigned)Seg.Sub[1].Height,
                       (unsigned)Seg.Sub[0].Width, (unsigned)Seg.Sub[0].Height, (unsigned)Seg.Width);
                }
                VclV8Free (&Seg);
              }
              free (All);
            }
          }
          free (Fa);
          free (Fb);
        }
      }
      Expect ("conf-vp8-file-subsegments", Ok);
      free (A);
      free (B);
    }
  }
}

/* ---- JPEG 的文件建段（-jpeg -file） ------------------------------------------------------------------------- */

/* 一份文件的建段结论与原因：Rc 是 VcfBuild 的返回值，Why 是原因。段由调用方以 VcfSegFree 释放。 */
static uint32_t
ConfJpegBuildFile (const char *RelPath, VCF_SEG *Seg, char *Why, size_t Cap)
{
  char         Path[640];
  struct _stat St;
  int          Skip;

  snprintf (Path, sizeof (Path), "%s/%s", LegacyExtDir (), RelPath);
  memset (Seg, 0, sizeof (*Seg));
  Why[0] = '\0';
  St = (struct _stat){ 0 };
  Skip = (_stat (Path, &St) == 0) ? 1 : 0;
  if (Skip == 0) {
    return 0xFFFFFFFFu;                          /* 文件不在本机：调用方写一行 SKIP */
  }
  return VcfBuild (VCF_CODEC_JPEG, Path, VPA_UNIT_IVF, Seg, Why, Cap);
}

/*
 * JPEG 的文件建段：一个文件一段一帧，帧头概览由 VpjFrameInfo 走读，能力按 VpjFileReject 核。期望值取自
 * scan-expect.tsv 的 JPEG 两组与 jpegscan-all.txt（SOF、精度、尺寸、分量、采样因子、扫描数）。
 *   - ticket267：1280x720、4:2:2、重启间隔 10、库接受；
 *   - ycbcr-444：99x99、4:4:4、库接受；
 *   - A1（四个分量）与 B2（255 个分量）：unsupported，原因含分量数；
 *   - B1：只含表，unsupported，原因 no frame header；
 *   - black-6000x6000：尺寸越界，unsupported，原因含 6000；
 *   - 12bpp（SOF1、12 位）与 testimgari（SOF9）：unsupported，原因是位深与 SOF 标记；
 *   - A1 交给 -mpeg2：容器与格式组不符，error，原因写两边的容器与格式组；
 *   - testorig：建段的读数（227x149、编码尺寸 240x160、1 帧、1 个输出、1 个子段、段名）。
 */
static void
TestJpegFile (void)
{
  static VCF_SEG Seg;
  char           Path[640];
  char           Msg[640];
  struct _stat   St;
  uint32_t       Rc;
  int            Ok;

  /* ticket267：4:2:2、重启间隔 10、能力之内。 */
  snprintf (Path, sizeof (Path), "%s/jpeg-testimages/fate-jpg/ticket267.jpg", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-jpeg-file-422: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    Msg[0] = '\0';
    Rc = VcfBuild (VCF_CODEC_JPEG, Path, VPA_UNIT_IVF, &Seg, Msg, sizeof (Msg));
    Ok = ((Rc == VCF_PASS) && (Seg.Jpeg.Frame.SofMarker == 0xC0u) && (Seg.Jpeg.Frame.Precision == 8u) &&
          (Seg.Jpeg.Frame.Width == 1280u) && (Seg.Jpeg.Frame.Height == 720u) && (Seg.Jpeg.Frame.Components == 3u) &&
          (Seg.Jpeg.Frame.H[0] == 2u) && (Seg.Jpeg.Frame.V[0] == 1u) && (Seg.Jpeg.Frame.ScanCount == 1u) &&
          (Seg.Jpeg.C.Width == 1280u) && (Seg.Jpeg.C.Height == 720u) && (Seg.Jpeg.C.CodedWidth == 1280u) &&
          (Seg.Jpeg.C.CodedHeight == 720u) && (Seg.Jpeg.C.FrameCount == 1u) && (Seg.Jpeg.C.OutputCount == 1u) &&
          (Seg.Jpeg.C.SubSegments == 1u) && (Seg.Jpeg.C.Codec == VCF_CODEC_JPEG)) ? 1 : 0;
    if (Ok == 0) {
      Why ("the build returned %u: SOF 0x%02X %u-bit %ux%u %u component(s) %ux%u, %u scan(s), C %ux%u coded %ux%u "
           "frames %u output %u sub-segments %u codec %u: %s", (unsigned)Rc, (unsigned)Seg.Jpeg.Frame.SofMarker,
           (unsigned)Seg.Jpeg.Frame.Precision, (unsigned)Seg.Jpeg.Frame.Width, (unsigned)Seg.Jpeg.Frame.Height,
           (unsigned)Seg.Jpeg.Frame.Components, (unsigned)Seg.Jpeg.Frame.H[0], (unsigned)Seg.Jpeg.Frame.V[0],
           (unsigned)Seg.Jpeg.Frame.ScanCount, (unsigned)Seg.Jpeg.C.Width, (unsigned)Seg.Jpeg.C.Height,
           (unsigned)Seg.Jpeg.C.CodedWidth, (unsigned)Seg.Jpeg.C.CodedHeight, (unsigned)Seg.Jpeg.C.FrameCount,
           (unsigned)Seg.Jpeg.C.OutputCount, (unsigned)Seg.Jpeg.C.SubSegments, (unsigned)Seg.Jpeg.C.Codec, Msg);
    }
    Expect ("conf-jpeg-file-422", Ok);
    VcfSegFree (&Seg);
  }

  /* 重启间隔另由 VpjParse 读（帧头概览不带它）：DRI 10 与 4:2:2 的采样一起核。 */
  snprintf (Path, sizeof (Path), "%s/jpeg-testimages/fate-jpg/ticket267.jpg", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-jpeg-file-parse: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    uint8_t  *Data = NULL;
    size_t    Bytes = 0u;
    VPJ_PARSE P;

    Msg[0] = '\0';
    Ok = 0;
    if (VcfReadFile (Path, &Data, &Bytes, Msg, sizeof (Msg)) == 0) {
      Why ("the file could not be read: %s", Msg);
    } else if (VpjParse (Data, (uint32_t)Bytes, &P, Msg, sizeof (Msg)) == 0) {
      Why ("the parse failed: %s", Msg);
    } else {
      Ok = ((P.Pp.restartInterval == 10u) && (P.Sampling == VPJ_SAMP_422) && (P.Components == 3u) &&
            (P.Width == 1280u) && (P.Height == 720u) && (P.ScanCount == 1u)) ? 1 : 0;
      if (Ok == 0) {
        Why ("restart %u (want 10), sampling %u (want 4:2:2), %u component(s), %ux%u, %u scan(s)",
             (unsigned)P.Pp.restartInterval, (unsigned)P.Sampling, (unsigned)P.Components, (unsigned)P.Width,
             (unsigned)P.Height, (unsigned)P.ScanCount);
      }
    }
    Expect ("conf-jpeg-file-parse", Ok);
    free (Data);
  }

  /* ycbcr-444：99x99、三个分量都不降采样，能力之内；编码尺寸按 16 取整为 112x112。 */
  snprintf (Path, sizeof (Path), "%s/chromium-jpeg-testimages/ycbcr-444.jpg", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-jpeg-file-444: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    Msg[0] = '\0';
    Rc = VcfBuild (VCF_CODEC_JPEG, Path, VPA_UNIT_IVF, &Seg, Msg, sizeof (Msg));
    Ok = ((Rc == VCF_PASS) && (Seg.Jpeg.C.Width == 99u) && (Seg.Jpeg.C.Height == 99u) &&
          (Seg.Jpeg.C.CodedWidth == 112u) && (Seg.Jpeg.C.CodedHeight == 112u) && (Seg.Jpeg.Frame.H[0] == 1u) &&
          (Seg.Jpeg.Frame.V[0] == 1u) && (Seg.Jpeg.Frame.H[1] == 1u) && (Seg.Jpeg.Frame.V[1] == 1u)) ? 1 : 0;
    if (Ok == 0) {
      Why ("the build returned %u: %ux%u coded %ux%u, sampling %ux%u,%ux%u: %s", (unsigned)Rc,
           (unsigned)Seg.Jpeg.C.Width, (unsigned)Seg.Jpeg.C.Height, (unsigned)Seg.Jpeg.C.CodedWidth,
           (unsigned)Seg.Jpeg.C.CodedHeight, (unsigned)Seg.Jpeg.Frame.H[0], (unsigned)Seg.Jpeg.Frame.V[0],
           (unsigned)Seg.Jpeg.Frame.H[1], (unsigned)Seg.Jpeg.Frame.V[1], Msg);
    }
    Expect ("conf-jpeg-file-444", Ok);
    VcfSegFree (&Seg);
  }

  /* A1：四个分量（T.83 的 A1）；B2：255 个分量（T.83 的 B2）。两份都 unsupported，原因含分量数。 */
  {
    static const struct {
      const char *Rel;
      uint32_t    Components;
      const char *Name;
    } k_cases[2] = {
      { "itu-t83-jpeg/extracted/A1.JPG", 4u, "conf-jpeg-file-components-4" },
      { "itu-t83-jpeg/extracted/B2.JPG", 255u, "conf-jpeg-file-components-255" },
    };
    uint32_t I;

    for (I = 0u; I < 2u; I++) {
      char Want[32];

      Rc = ConfJpegBuildFile (k_cases[I].Rel, &Seg, Msg, sizeof (Msg));
      if (Rc == 0xFFFFFFFFu) {
        printf ("SKIP  %s: stream not found (set VDECPROBE_EXT_SRC)\n", k_cases[I].Name);
      } else {
        snprintf (Want, sizeof (Want), "= %u ", (unsigned)k_cases[I].Components);
        Ok = ((Rc == VCF_UNSUPPORTED) && (strstr (Msg, Want) != NULL) &&
              (Seg.Jpeg.Frame.Components == k_cases[I].Components)) ? 1 : 0;
        if (Ok == 0) {
          Why ("the build returned %u with %u component(s): %s", (unsigned)Rc, (unsigned)Seg.Jpeg.Frame.Components,
               Msg);
        }
        Expect (k_cases[I].Name, Ok);
        VcfSegFree (&Seg);
      }
    }
  }

  /* B1：只含表的简略格式（T.83 的 B1），没有帧头，unsupported。 */
  Rc = ConfJpegBuildFile ("itu-t83-jpeg/extracted/B1.JPG", &Seg, Msg, sizeof (Msg));
  if (Rc == 0xFFFFFFFFu) {
    printf ("SKIP  conf-jpeg-file-tables: stream not found (set VDECPROBE_EXT_SRC)\n");
  } else {
    Ok = ((Rc == VCF_UNSUPPORTED) && (strstr (Msg, "no frame header") != NULL) &&
          (Seg.Jpeg.Frame.HaveSof == 0) && (Seg.Jpeg.Frame.HaveSos == 0) && (Seg.Jpeg.Frame.ScanCount == 0u)) ? 1 : 0;
    if (Ok == 0) {
      Why ("the build returned %u: SOF %d SOS %d %u scan(s): %s", (unsigned)Rc, Seg.Jpeg.Frame.HaveSof,
           Seg.Jpeg.Frame.HaveSos, (unsigned)Seg.Jpeg.Frame.ScanCount, Msg);
    }
    Expect ("conf-jpeg-file-tables", Ok);
    VcfSegFree (&Seg);
  }

  /* black-6000x6000：宽 6000 越出 16～4096，unsupported，原因含 6000。 */
  Rc = ConfJpegBuildFile ("jpeg-restart-420/jpeg-js/black-6000x6000.jpg", &Seg, Msg, sizeof (Msg));
  if (Rc == 0xFFFFFFFFu) {
    printf ("SKIP  conf-jpeg-file-size: stream not found (set VDECPROBE_EXT_SRC)\n");
  } else {
    Ok = ((Rc == VCF_UNSUPPORTED) && (strstr (Msg, "6000") != NULL) && (Seg.Jpeg.Frame.Width == 6000u)) ? 1 : 0;
    if (Ok == 0) {
      Why ("the build returned %u with width %u: %s", (unsigned)Rc, (unsigned)Seg.Jpeg.Frame.Width, Msg);
    }
    Expect ("conf-jpeg-file-size", Ok);
    VcfSegFree (&Seg);
  }

  /* 12bpp：SOF1、12 位（位深先拒）；testimgari：SOF9（算术编码，SOF 标记拒）。 */
  {
    static const struct {
      const char *Rel;
      const char *Want;
      const char *Name;
    } k_cases[2] = {
      { "jpeg-testimages/fate-jpg/12bpp.jpg", "bit_depth = 12", "conf-jpeg-file-bit-depth" },
      { "jpeg-testimages/libjpeg-turbo/testimgari.jpg", "sof marker = FF C9", "conf-jpeg-file-sof" },
    };
    uint32_t I;

    for (I = 0u; I < 2u; I++) {
      Rc = ConfJpegBuildFile (k_cases[I].Rel, &Seg, Msg, sizeof (Msg));
      if (Rc == 0xFFFFFFFFu) {
        printf ("SKIP  %s: stream not found (set VDECPROBE_EXT_SRC)\n", k_cases[I].Name);
      } else {
        Ok = ((Rc == VCF_UNSUPPORTED) && (strstr (Msg, k_cases[I].Want) != NULL)) ? 1 : 0;
        if (Ok == 0) {
          Why ("the build returned %u: %s", (unsigned)Rc, Msg);
        }
        Expect (k_cases[I].Name, Ok);
        VcfSegFree (&Seg);
      }
    }
  }

  /* 容器：以 FF D8 起头的一份文件交给 -mpeg2（VCF_CODEC_MPEG2）记 error，原因写容器与格式组。 */
  snprintf (Path, sizeof (Path), "%s/itu-t83-jpeg/extracted/A1.JPG", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-jpeg-file-container: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    Msg[0] = '\0';
    Rc = VcfBuild (VCF_CODEC_MPEG2, Path, VPA_UNIT_IVF, &Seg, Msg, sizeof (Msg));
    Ok = ((Rc == VCF_ERROR) && (strstr (Msg, "JPEG") != NULL) && (strstr (Msg, "mpeg2") != NULL)) ? 1 : 0;
    if (Ok == 0) {
      Why ("the build returned %u: %s", (unsigned)Rc, Msg);
    }
    Expect ("conf-jpeg-file-container", Ok);
    VcfSegFree (&Seg);
  }

  /* testorig：建段的读数与段名（227x149，编码尺寸 240x160，一帧一输出一子段），段名取文件名去掉扩展名。 */
  snprintf (Path, sizeof (Path), "%s/jpeg-testimages/libjpeg-turbo/testorig.jpg", LegacyExtDir ());
  if (_stat (Path, &St) != 0) {
    printf ("SKIP  conf-jpeg-file-build: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Path);
  } else {
    Msg[0] = '\0';
    Rc = VcfBuild (VCF_CODEC_JPEG, Path, VPA_UNIT_IVF, &Seg, Msg, sizeof (Msg));
    Ok = ((Rc == VCF_PASS) && (strcmp (Seg.Jpeg.C.Name, "testorig") == 0) && (Seg.Jpeg.C.BitDepth == 8u) &&
          (Seg.Jpeg.C.Width == 227u) && (Seg.Jpeg.C.Height == 149u) && (Seg.Jpeg.C.CodedWidth == 240u) &&
          (Seg.Jpeg.C.CodedHeight == 160u) && (Seg.Jpeg.C.Bytes == (size_t)St.st_size) &&
          (Seg.Jpeg.C.HasCrc == 0u)) ? 1 : 0;
    if (Ok == 0) {
      Why ("the build returned %u: name \"%s\" %ubit %ux%u coded %ux%u %lu byte(s) has-crc %u: %s", (unsigned)Rc,
           Seg.Jpeg.C.Name, (unsigned)Seg.Jpeg.C.BitDepth, (unsigned)Seg.Jpeg.C.Width, (unsigned)Seg.Jpeg.C.Height,
           (unsigned)Seg.Jpeg.C.CodedWidth, (unsigned)Seg.Jpeg.C.CodedHeight, (unsigned long)Seg.Jpeg.C.Bytes,
           (unsigned)Seg.Jpeg.C.HasCrc, Msg);
    }
    Expect ("conf-jpeg-file-build", Ok);
    VcfSegFree (&Seg);
  }
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunLegacy (void)
{
  TestMpeg2Psnr ();
  TestMpeg2Es ();
  TestLegacyMpeg2Walk ();
  TestLegacyMpeg2Fields ();
  TestLegacyM2FieldLines ();
  TestLegacyMpeg4Walk ();
  TestLegacyMpeg4Fields ();
  TestLegacyMpeg4Vol ();
  TestLegacyMpeg4DxvaResolution ();
  TestLegacyLegVerdict ();
  TestLegacyBadBlockList ();
  TestLegacyCheck ();
  TestVp8HeaderScan ();
  TestVp8AllFrames ();
  TestVp8RefUpdate ();
  TestVp8Reject ();
  TestVp8I420Md5 ();
  TestJpegParseVectors ();
  TestJpegReject ();
  TestJpegSpliceBig ();
  TestJpegChromaPsnr ();
  TestLegacyYuvTolerance ();
  TestLegacyYuvRef ();
  TestLegacyYuvCount ();
  TestLegacyM2File ();
  TestLegacyM4File ();
  TestVp8File ();
  TestJpegFile ();
}
