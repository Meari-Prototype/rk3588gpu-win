/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_confseq.c：一致性分帧与输出次序组：H.264/HEVC 输出次序、分帧、HEVC 参数表与 FREXT1 缩放表/参数保留
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunConfSeq 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * 覆盖一致性码流测试的分帧与输出次序（vdecprobe_confseq.h）：HEVC 与 H.264 输出次序、
 * 内置向量分帧、HEVC 参数表，以及 FREXT1 缩放表与参数保留用例。跨分片使用的 ConfSeqFill
 * 原型放在 vdecprobe_test_priv.h。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_vectors.h"
#include "vdecprobe_hevc_vectors.h"
#include "vdecprobe_test_conf_priv.h"

/* ---- 一致性码流测试的分帧与输出次序（vdecprobe_confseq.h） ------------------------------------------------------ */

/*
 * 合成的解码序：Kind 用 'T'（TRAIL）、'I'（IDR）、'C'（CRA）、'B'（BLA）、'R'（RASL）、
 * 'E'（EOS，不是图像）给，OutFlags、NoPrior 与 NoRasl 每张一个字符（'1' 或 '0'）。四项都由
 * 调用方给：输出过程这一步读的是图上的 NoRaslOutputFlag（第 8.1.3 节），不按次序自己推，
 * 所以这里必须填。NoRasl 为 NULL 时每张记 0（H.264 的各组不用这个标志）。
 */
void
ConfSeqFill (const char *Kinds, const int32_t *Poc, const char *OutFlags, const char *NoPrior,
             const char *NoRasl, uint32_t Count, VCS_OUT_PIC *Pics)
{
  uint32_t I;

  memset (Pics, 0, sizeof (*Pics) * Count);
  for (I = 0u; I < Count; I++) {
    switch (Kinds[I]) {
    case 'I':
      Pics[I].Kind = VCS_PIC_KIND_IDR;
      break;
    case 'C':
      Pics[I].Kind = VCS_PIC_KIND_CRA;
      break;
    case 'B':
      Pics[I].Kind = VCS_PIC_KIND_BLA;
      break;
    case 'R':
      Pics[I].Kind = VCS_PIC_KIND_RASL;
      break;
    case 'E':
      Pics[I].Kind = VCS_PIC_KIND_EOS;
      break;
    default:
      Pics[I].Kind = VCS_PIC_KIND_TRAIL;
      break;
    }
    Pics[I].Poc                     = Poc[I];
    Pics[I].PicOutputFlag           = (OutFlags[I] == '1') ? 1u : 0u;
    Pics[I].NoOutputOfPriorPicsFlag = (NoPrior[I] == '1') ? 1u : 0u;
    Pics[I].NoRaslOutputFlag        = ((NoRasl != NULL) && (NoRasl[I] == '1')) ? 1u : 0u;
  }
}

/*
 * H.265 的输出过程，期望次序取自参照实现（参照实现的九行次序）。
 * 每行一个用例：解码序的名字用下标给，期望写输出次序的下标与被跳过的下标。
 */
static void
TestConfOrderHevc (void)
{
  static const int32_t k_reorder2[]  = { 0, 8, 4, 2, 6, 16, 12, 10, 14 };
  static const int32_t k_noprior[]   = { 0, 4, 2, 0, 2 };
  static const int32_t k_rasl_first[] = { 8, 6, 7, 12 };
  static const int32_t k_rasl_mid[]  = { 0, 8, 6, 12 };
  static const int32_t k_rasl_eos[]  = { 0, 4, 0, 8, 6, 12 };
  static const int32_t k_outflag0[]  = { 0, 1, 2 };
  static const int32_t k_latency[]   = { 0, 4, 1, 2, 3 };
  static const uint32_t k_exp_reorder2[]  = { 0, 3, 2, 4, 1, 7, 6, 8, 5 };
  static const uint32_t k_exp_noprior1[]  = { 0, 2, 3, 4 };
  static const uint32_t k_exp_noprior0[]  = { 0, 2, 1, 3, 4 };
  static const uint32_t k_exp_rasl_first[] = { 0, 3 };
  static const uint32_t k_exp_rasl_mid[]  = { 0, 2, 1, 3 };
  static const uint32_t k_exp_rasl_eos[]  = { 3, 5 };
  static const uint32_t k_exp_outflag0[]  = { 0, 2 };
  static const uint32_t k_exp_latency0[]  = { 0, 2, 3, 4, 1 };
  static const uint32_t k_skip_rasl_first[] = { 1, 2 };
  static const uint32_t k_skip_rasl_eos[]   = { 4 };
  static const struct {
    const char     *Name;
    const char     *Kinds;
    const int32_t  *Poc;
    const char     *OutFlags;
    const char     *NoPrior;
    const char     *NoRasl;
    uint32_t        Count;
    uint32_t        Reorder;
    uint32_t        LatencyPlus1;
    const uint32_t *Expect;
    uint32_t        ExpectCount;
    const uint32_t *Skip;
    uint32_t        SkipCount;
  } Cases[] = {
    { "reorder2", "ITTTTTTTT", k_reorder2, "111111111", "000000000", "100000000", 9u, 2u, 0u,
      k_exp_reorder2, 9u, NULL, 0u },
    { "noprior1", "ITTIT", k_noprior, "11111", "00010", "10010", 5u, 1u, 0u,
      k_exp_noprior1, 4u, NULL, 0u },
    { "noprior0", "ITTIT", k_noprior, "11111", "00000", "10010", 5u, 1u, 0u,
      k_exp_noprior0, 5u, NULL, 0u },
    { "rasl-first", "CRRT", k_rasl_first, "1111", "0000", "1000", 4u, 2u, 0u,
      k_exp_rasl_first, 2u, k_skip_rasl_first, 2u },
    { "rasl-mid", "ICRT", k_rasl_mid, "1111", "0000", "1000", 4u, 2u, 0u,
      k_exp_rasl_mid, 4u, NULL, 0u },
    { "rasl-eos", "ITECRT", k_rasl_eos, "111111", "000000", "100100", 6u, 2u, 0u,
      k_exp_rasl_eos, 2u, k_skip_rasl_eos, 1u },
    { "outflag0", "ITT", k_outflag0, "101", "000", "100", 3u, 0u, 0u,
      k_exp_outflag0, 2u, NULL, 0u },
    { "latency0", "ITTTT", k_latency, "11111", "00000", "10000", 5u, 3u, 0u,
      k_exp_latency0, 5u, NULL, 0u },
    { "latency1", "ITTTT", k_latency, "11111", "00000", "10000", 5u, 3u, 1u,
      k_exp_latency0, 5u, NULL, 0u },
  };
  static VCS_OUT_PIC      Pics[16];
  static VCS_HEVC_OUTPUT  State;
  static VCS_HEVC_STEP    Step;
  static uint32_t         Order[16];
  static uint32_t         SkipSeen[16];
  uint32_t                Case;
  int                     Ok = 1;

  g_why[0] = '\0';
  for (Case = 0u; Case < (uint32_t)(sizeof (Cases) / sizeof (Cases[0])); Case++) {
    VCS_HEVC_DPB_CFG Cfg;
    VCS_ERR          Err;
    uint32_t         I;
    uint32_t         OrderCount = 0u;
    uint32_t         SkipCount = 0u;
    int              Rc;
    int              CaseOk = 1;

    ConfSeqFill (Cases[Case].Kinds, Cases[Case].Poc, Cases[Case].OutFlags, Cases[Case].NoPrior,
                 Cases[Case].NoRasl, Cases[Case].Count, Pics);
    memset (&Cfg, 0, sizeof (Cfg));
    Cfg.MaxNumReorderPics   = Cases[Case].Reorder;
    Cfg.MaxDecPicBuffering  = 16u;
    Cfg.LatencyEnabled      = (Cases[Case].LatencyPlus1 != 0u) ? 1u : 0u;
    Cfg.SpsMaxLatencyPictures =
        (Cases[Case].LatencyPlus1 != 0u) ? (Cases[Case].Reorder + Cases[Case].LatencyPlus1 - 1u) : 0u;
    VcsHevcOutputInit (&State, &Cfg);
    /* 逐步走，顺带记下被跳过的图像；参照实现按"每张之后撞出"记，这里同样一步一张。 */
    for (I = 0u; I < Cases[Case].Count; I++) {
      Rc = VcsHevcOutputStep (&State, &Pics[I], I, &Step, &Err);
      if (Rc != VCS_OK) {
        Why ("%s: step %u returned %d at %s=%u", Cases[Case].Name, (unsigned)I, Rc,
             (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        CaseOk = 0;
        break;
      }
      if (Step.Skip != 0u) {
        SkipSeen[SkipCount] = I;
        SkipCount++;
      }
      {
        uint32_t J;

        for (J = 0u; (J < Step.EmitCount) && (OrderCount < 16u); J++) {
          Order[OrderCount] = Step.Emit[J];
          OrderCount++;
        }
      }
    }
    if (CaseOk != 0) {
      Rc = VcsHevcOutputFlush (&State, &Step, &Err);
      if (Rc != VCS_OK) {
        Why ("%s: flush returned %d", Cases[Case].Name, Rc);
        CaseOk = 0;
      } else {
        uint32_t J;

        for (J = 0u; (J < Step.EmitCount) && (OrderCount < 16u); J++) {
          Order[OrderCount] = Step.Emit[J];
          OrderCount++;
        }
      }
    }
    if ((CaseOk != 0) && (OrderCount != Cases[Case].ExpectCount)) {
      Why ("%s: %u output picture(s), expected %u", Cases[Case].Name, (unsigned)OrderCount,
           (unsigned)Cases[Case].ExpectCount);
      CaseOk = 0;
    }
    for (I = 0u; (CaseOk != 0) && (I < Cases[Case].ExpectCount); I++) {
      if (Order[I] != Cases[Case].Expect[I]) {
        Why ("%s: output %u is picture %u, expected %u", Cases[Case].Name, (unsigned)I,
             (unsigned)Order[I], (unsigned)Cases[Case].Expect[I]);
        CaseOk = 0;
      }
    }
    if ((CaseOk != 0) && (SkipCount != Cases[Case].SkipCount)) {
      Why ("%s: %u skipped picture(s), expected %u", Cases[Case].Name, (unsigned)SkipCount,
           (unsigned)Cases[Case].SkipCount);
      CaseOk = 0;
    }
    for (I = 0u; (CaseOk != 0) && (I < Cases[Case].SkipCount); I++) {
      if (SkipSeen[I] != Cases[Case].Skip[I]) {
        Why ("%s: skipped picture %u is %u, expected %u", Cases[Case].Name, (unsigned)I,
             (unsigned)SkipSeen[I], (unsigned)Cases[Case].Skip[I]);
        CaseOk = 0;
      }
    }
    {
      char Name[64];

      snprintf (Name, sizeof (Name), "conf-order-hevc-%s", Cases[Case].Name);
      Expect (Name, CaseOk);
    }
    Ok = Ok && CaseOk;
  }
  Expect ("conf-order-hevc", Ok);
}

/*
 * 两段时延用例的按步撞出时刻（参照实现的 steps 一列）：reorder 3、SpsMaxLatencyPictures 3，
 * 解码序 a:0 IDR、b:4、c:1、d:2、e:3。时延关时 d 之后撞出 a、e 之后撞出 c、末尾撞出 d、e、b；
 * 时延开时 d 之后撞出 a、e 之后一次撞出 c、d、e、b、末尾没有。
 */
static void
TestConfOrderHevcSteps (void)
{
  static const int32_t k_poc[5] = { 0, 4, 1, 2, 3 };
  static const char   *const k_expect[2][6] = {
    { "", "", "", "0", "2", "3,4,1" },
    { "", "", "", "0", "2,3,4,1", "" }
  };
  static VCS_OUT_PIC     Pics[5];
  static VCS_HEVC_OUTPUT State;
  static VCS_HEVC_STEP   Step;
  uint32_t               Lat;
  int                    Ok = 1;

  g_why[0] = '\0';
  for (Lat = 0u; Lat < 2u; Lat++) {
    VCS_HEVC_DPB_CFG Cfg;
    VCS_ERR          Err;
    uint32_t         I;
    int              CaseOk = 1;

    ConfSeqFill ("ITTTT", k_poc, "11111", "00000", "10000", 5u, Pics);
    memset (&Cfg, 0, sizeof (Cfg));
    Cfg.MaxNumReorderPics    = 3u;
    Cfg.MaxDecPicBuffering   = 16u;
    Cfg.LatencyEnabled       = Lat;
    Cfg.SpsMaxLatencyPictures = (Lat != 0u) ? 3u : 0u;
    VcsHevcOutputInit (&State, &Cfg);
    for (I = 0u; (I < 5u) && (CaseOk != 0); I++) {
      char     Got[64];
      size_t   Pos = 0u;
      uint32_t J;

      Got[0] = '\0';
      if (VcsHevcOutputStep (&State, &Pics[I], I, &Step, &Err) != VCS_OK) {
        Why ("latency%u: step %u returned %d", (unsigned)Lat, (unsigned)I, Err.Code);
        CaseOk = 0;
        break;
      }
      for (J = 0u; J < Step.EmitCount; J++) {
        Pos += (size_t)snprintf (Got + Pos, sizeof (Got) - Pos, "%s%u", (Pos == 0u) ? "" : ",",
                                 (unsigned)Step.Emit[J]);
      }
      Ok = Ok && ExpectAv1Str ("step emit", Got, k_expect[Lat][I]);
    }
    if (CaseOk != 0) {
      char   Got[64];
      size_t Pos = 0u;
      uint32_t J;

      Got[0] = '\0';
      if (VcsHevcOutputFlush (&State, &Step, &Err) != VCS_OK) {
        Why ("latency%u: flush returned %d", (unsigned)Lat, Err.Code);
        CaseOk = 0;
      }
      for (J = 0u; (CaseOk != 0) && (J < Step.EmitCount); J++) {
        Pos += (size_t)snprintf (Got + Pos, sizeof (Got) - Pos, "%s%u", (Pos == 0u) ? "" : ",",
                                 (unsigned)Step.Emit[J]);
      }
      if (CaseOk != 0) {
        Ok = Ok && ExpectAv1Str ("flush emit", Got, k_expect[Lat][5]);
      }
    }
    {
      char Name[64];

      snprintf (Name, sizeof (Name), "conf-order-hevc-latency-steps%u", (unsigned)Lat);
      Expect (Name, CaseOk);
    }
    Ok = Ok && CaseOk;
  }
  Expect ("conf-order-hevc-steps", Ok);
}

/*
 * H.264 的段内 POC 次序：段 0 是 IDR 0、8、4、2、6，段 1 是 IDR 0、4、2，输出次序的解码序号
 * 为 0、3、2、4、1、5、7、6。第二张 IDR 的 no_output_of_prior_pics_flag 为 1 时回
 * VCS_ERR_PARSER，字段与取值是 no_output_of_prior_pics_flag=1。
 */
static void
TestConfOrderH264 (void)
{
  static const int32_t k_poc[8] = { 0, 8, 4, 2, 6, 0, 4, 2 };
  static const uint32_t k_expect[8] = { 0u, 3u, 2u, 4u, 1u, 5u, 7u, 6u };
  static VCS_OUT_PIC Pics[8];
  static uint32_t    Seg[8];
  static uint32_t    Order[8];
  VCS_ERR            Err;
  uint32_t           I;
  uint32_t           OrderCount = 0u;
  int                Ok = 1;
  int                Rc;

  g_why[0] = '\0';
  ConfSeqFill ("ITTTTITT", k_poc, "11111111", "00000000", NULL, 8u, Pics);
  Rc = VcsH264OutputOrder (Pics, 8u, Seg, Order, 8u, &OrderCount, &Err);
  Ok = Ok && ExpectU32 ("order code", (uint32_t)Rc, 0u);
  Ok = Ok && ExpectU32 ("order count", OrderCount, 8u);
  for (I = 0u; (Rc == VCS_OK) && (I < 8u); I++) {
    if (Order[I] != k_expect[I]) {
      Why ("conf-order-h264: output %u is picture %u, expected %u", (unsigned)I,
           (unsigned)Order[I], (unsigned)k_expect[I]);
      Ok = 0;
    }
  }
  Ok = Ok && ExpectU32 ("segment of the sixth picture", Seg[5], 1u);
  Expect ("conf-order-h264", Ok);

  /* 第二张 IDR 带 no_output_of_prior_pics_flag = 1：回 parser 与原因。 */
  ConfSeqFill ("ITTTTITT", k_poc, "11111111", "00000100", NULL, 8u, Pics);
  Rc = VcsH264OutputOrder (Pics, 8u, Seg, Order, 8u, &OrderCount, &Err);
  Ok = 1;
  Ok = Ok && ExpectU32 ("no prior code", (uint32_t)Rc, (uint32_t)VCS_ERR_PARSER);
  Ok = Ok && ExpectU32 ("no prior field",
                        (uint32_t)((Err.Field != NULL) &&
                                   (strcmp (Err.Field, "no_output_of_prior_pics_flag") == 0)), 1u);
  Ok = Ok && ExpectU32 ("no prior value", Err.Value, 1u);
  Ok = Ok && ExpectU32 ("no prior order count", OrderCount, 0u);
  Expect ("conf-order-h264-no-prior", Ok);
}

/*
 * H.264 附录 C.4 的输出 DPB（VCS_H264_OUTPUT）。每例给一段合成的解码序：单元用字母给，不存在帧
 * 另用 p、q 两个字母；Flags 的位是 1 参考、2 IDR、4 no_output_of_prior_pics_flag、8 含 MMCO5、
 * 16 互补场对的第二场。Unref 是这一步之后不再被参考的单元（按参考 DPB 的读数写）；Emit 与 Drop
 * 是这一步撞出（含非参考图的直接输出）与丢弃的单元，末行是最终输出次序，都取自参照实现
 * （参照脚本 `dpb_ref.py cases` 的输出里各例的逐行 bumped=、ORDER 与 DROPPED；那份输出留在
 * tmp 目录下，不进仓库）。
 */
#define CONF_H264_C4_REF     1u
#define CONF_H264_C4_IDR     2u
#define CONF_H264_C4_NOPRIOR 4u
#define CONF_H264_C4_MMCO5   8u
#define CONF_H264_C4_SECOND  16u

typedef struct {
  uint32_t    Kind; /* VCS_H264_OUT_KIND_* */
  char        Unit;
  int32_t     Poc;
  uint32_t    Flags;
  const char *Unref;
  const char *Emit;
  const char *Drop;
} CONF_H264_C4_STEP;

typedef struct {
  const char             *Name;
  uint32_t                Size;
  const CONF_H264_C4_STEP *Step;
  uint32_t                Count;
  const char             *Flush;
  const char             *Order;
} CONF_H264_C4_CASE;

/* 输出单元号：字母减 'a'，状态机不认识别的含义。 */
static uint32_t
ConfH264C4Unit (char Letter)
{
  return (uint32_t)(Letter - 'a');
}

/* 把一步报出的单元串成字母（撞出次序），没有时为空串。 */
static void
ConfH264C4Join (const uint32_t *Units, uint32_t Count, char *Dst, size_t Cap)
{
  uint32_t I;

  Dst[0] = '\0';
  for (I = 0u; I < Count; I++) {
    if ((size_t)(I + 2u) > Cap) {
      break;
    }
    Dst[I]      = (char)('a' + (char)Units[I]);
    Dst[I + 1u] = '\0';
  }
}

static void
TestConfOrderH264C4 (void)
{
  /* reorder：dpb=3，参考图占满时撞出 POC 最小的；非参考图也在待输出里参与比较。 */
  static const CONF_H264_C4_STEP k_reorder[] = {
    { VCS_H264_OUT_KIND_PICTURE, 'a', 0, CONF_H264_C4_REF | CONF_H264_C4_IDR, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'b', 8, CONF_H264_C4_REF, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'c', 4, 0u, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'd', 16, CONF_H264_C4_REF, "a", "a", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'e', 12, 0u, "", "c", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'f', 24, CONF_H264_C4_REF, "b", "b", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'g', 20, 0u, "", "e", "" },
  };
  /* mmco5：含 MMCO5 的 d 清空全部待输出（按 POC 次序 a、c、b），此后 POC 从 0 重新起算。 */
  static const CONF_H264_C4_STEP k_mmco5[] = {
    { VCS_H264_OUT_KIND_PICTURE, 'a', 0, CONF_H264_C4_REF | CONF_H264_C4_IDR, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'b', 8, CONF_H264_C4_REF, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'c', 4, 0u, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'd', 0, CONF_H264_C4_REF | CONF_H264_C4_MMCO5, "ab", "acb", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'e', 4, CONF_H264_C4_REF, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'f', 2, 0u, "", "", "" },
  };
  /* idr-noprior1：第二个 IDR 带 no_output_of_prior_pics_flag=1，先前的待输出图像全部丢弃。 */
  static const CONF_H264_C4_STEP k_noprior1[] = {
    { VCS_H264_OUT_KIND_PICTURE, 'a', 0, CONF_H264_C4_REF | CONF_H264_C4_IDR, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'b', 8, CONF_H264_C4_REF, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'c', 4, 0u, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'd', 0,
      CONF_H264_C4_REF | CONF_H264_C4_IDR | CONF_H264_C4_NOPRIOR, "ab", "", "abc" },
    { VCS_H264_OUT_KIND_PICTURE, 'e', 2, CONF_H264_C4_REF, "", "", "" },
  };
  /* idr-noprior0：同一段码流的标志为 0，先前的待输出图像反复撞出（次序 a、c、b）。 */
  static const CONF_H264_C4_STEP k_noprior0[] = {
    { VCS_H264_OUT_KIND_PICTURE, 'a', 0, CONF_H264_C4_REF | CONF_H264_C4_IDR, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'b', 8, CONF_H264_C4_REF, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'c', 4, 0u, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'd', 0, CONF_H264_C4_REF | CONF_H264_C4_IDR, "ab", "acb", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'e', 2, CONF_H264_C4_REF, "", "", "" },
  };
  /* nonref-direct：dpb=2 时非参考图 c 先撞出 a（a 仍被参考、缓冲不空），再直接输出自己。 */
  static const CONF_H264_C4_STEP k_nonref[] = {
    { VCS_H264_OUT_KIND_PICTURE, 'a', 0, CONF_H264_C4_REF | CONF_H264_C4_IDR, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'b', 8, CONF_H264_C4_REF, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'c', 2, 0u, "", "ac", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'd', 4, 0u, "", "d", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'e', 16, CONF_H264_C4_REF, "a", "", "" },
  };
  /* gap：p、q 是两张不存在帧（不待输出、被参考），之后被滑动窗口取消参考并清掉。 */
  static const CONF_H264_C4_STEP k_gap[] = {
    { VCS_H264_OUT_KIND_PICTURE,  'a', 0, CONF_H264_C4_REF | CONF_H264_C4_IDR, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE,  'b', 2, CONF_H264_C4_REF, "", "", "" },
    { VCS_H264_OUT_KIND_NONEXIST, 'p', 0, 0u, "a", "", "" },
    { VCS_H264_OUT_KIND_NONEXIST, 'q', 0, 0u, "b", "", "" },
    { VCS_H264_OUT_KIND_PICTURE,  'c', 8, CONF_H264_C4_REF, "p", "", "" },
    { VCS_H264_OUT_KIND_PICTURE,  'd', 10, CONF_H264_C4_REF, "q", "", "" },
  };
  /* 场对：两场同号，第二场并入第一场的帧缓冲，帧缓冲数始终等于帧数。 */
  static const CONF_H264_C4_STEP k_fields[] = {
    { VCS_H264_OUT_KIND_PICTURE, 'a', 0, CONF_H264_C4_REF | CONF_H264_C4_IDR, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'a', 1, CONF_H264_C4_REF | CONF_H264_C4_SECOND, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'b', 4, CONF_H264_C4_REF, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'b', 5, CONF_H264_C4_REF | CONF_H264_C4_SECOND, "", "", "" },
  };
  /* nonref-no-pending：dpb=2，两张参考图撞出后仍被参考、待输出集合空；非参考图 c 撞出 a、b
     之后直接输出自己，d 也直接输出（C.4.5.2 第三款的「低于全部待输出图像」在空集合上空真）。 */
  static const CONF_H264_C4_STEP k_no_pending[] = {
    { VCS_H264_OUT_KIND_PICTURE, 'a', 0, CONF_H264_C4_REF | CONF_H264_C4_IDR, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'b', 8, CONF_H264_C4_REF, "", "", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'c', 20, 0u, "", "abc", "" },
    { VCS_H264_OUT_KIND_PICTURE, 'd', 24, 0u, "", "d", "" },
  };
  static const CONF_H264_C4_CASE k_cases[] = {
    { "conf-order-h264-c4-reorder", 3u, k_reorder, 7u, "dgf", "acbedgf" },
    { "conf-order-h264-c4-mmco5", 4u, k_mmco5, 6u, "dfe", "acbdfe" },
    { "conf-order-h264-c4-idr-noprior1", 4u, k_noprior1, 5u, "de", "de" },
    { "conf-order-h264-c4-idr-noprior0", 4u, k_noprior0, 5u, "de", "acbde" },
    { "conf-order-h264-c4-nonref-direct", 2u, k_nonref, 5u, "be", "acdbe" },
    { "conf-order-h264-c4-gap", 4u, k_gap, 6u, "abcd", "abcd" },
    { "conf-order-h264-c4-field-pair", 2u, k_fields, 4u, "ab", "ab" },
    { "conf-order-h264-c4-nonref-no-pending", 2u, k_no_pending, 4u, "", "abcd" },
  };
  static VCS_H264_OUTPUT  State;
  static VCS_H264_OUT_STEP Step;
  static uint32_t         Order[32];
  uint32_t                Case;
  int                     Ok = 1;

  g_why[0] = '\0';
  for (Case = 0u; Case < (uint32_t)(sizeof (k_cases) / sizeof (k_cases[0])); Case++) {
    const CONF_H264_C4_CASE *C = &k_cases[Case];
    VCS_ERR                  Err;
    uint32_t                 OrderCount = 0u;
    uint32_t                 I;
    int                      CaseOk = 1;

    VcsH264OutputInit (&State, C->Size);
    if (CaseOk != 0) {
      CaseOk = ExpectU32 ("DPB size", State.Size, C->Size);
    }
    for (I = 0u; (CaseOk != 0) && (I < C->Count); I++) {
      const CONF_H264_C4_STEP *S = &C->Step[I];
      VCS_H264_OUT_IN          In;
      uint32_t                 Unref[8];
      uint32_t                 UnrefCount = 0u;
      char                     Got[32];
      size_t                   Len;
      int                      Rc;

      memset (&In, 0, sizeof (In));
      In.Kind = S->Kind;
      In.Unit = ConfH264C4Unit (S->Unit);
      In.Poc  = S->Poc;
      In.Ref  = ((S->Flags & CONF_H264_C4_REF) != 0u) ? 1u : 0u;
      In.Idr  = ((S->Flags & CONF_H264_C4_IDR) != 0u) ? 1u : 0u;
      In.NoOutputOfPriorPicsFlag = ((S->Flags & CONF_H264_C4_NOPRIOR) != 0u) ? 1u : 0u;
      In.Mmco5       = ((S->Flags & CONF_H264_C4_MMCO5) != 0u) ? 1u : 0u;
      In.SecondField = ((S->Flags & CONF_H264_C4_SECOND) != 0u) ? 1u : 0u;
      for (Len = 0u; (S->Unref[Len] != '\0') && (UnrefCount < 8u); Len++) {
        Unref[UnrefCount] = ConfH264C4Unit (S->Unref[Len]);
        UnrefCount++;
      }
      In.Unref      = Unref;
      In.UnrefCount = UnrefCount;
      Rc = VcsH264OutputStep (&State, &In, &Step, &Err);
      if (Rc != VCS_OK) {
        Why ("%s: step %u (%c) returned %d at %s=%u", C->Name, (unsigned)I, S->Unit, Rc,
             (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        CaseOk = 0;
        break;
      }
      ConfH264C4Join (Step.Emit, Step.EmitCount, Got, sizeof (Got));
      if (ExpectAv1Str ("emit", Got, S->Emit) == 0) {
        Why ("%s: step %u (%c) emit is %s, expected %s", C->Name, (unsigned)I, S->Unit, Got,
             S->Emit);
        CaseOk = 0;
        break;
      }
      ConfH264C4Join (Step.Drop, Step.DropCount, Got, sizeof (Got));
      if (strcmp (Got, S->Drop) != 0) {
        Why ("%s: step %u (%c) dropped %s, expected %s", C->Name, (unsigned)I, S->Unit, Got,
             S->Drop);
        CaseOk = 0;
        break;
      }
      if ((CaseOk != 0) && (State.Count > State.Size)) {
        Why ("%s: step %u (%c) left %u frame buffer(s), DPB size is %u", C->Name, (unsigned)I,
             S->Unit, (unsigned)State.Count, (unsigned)State.Size);
        CaseOk = 0;
        break;
      }
      {
        uint32_t J;

        for (J = 0u; (J < Step.EmitCount) && (OrderCount < 32u); J++) {
          Order[OrderCount] = Step.Emit[J];
          OrderCount++;
        }
      }
    }
    if (CaseOk != 0) {
      char   Got[32];
      size_t Len;
      int    Rc = VcsH264OutputFlush (&State, &Step, &Err);

      if (Rc != VCS_OK) {
        Why ("%s: flush returned %d at %s=%u", C->Name, Rc,
             (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        CaseOk = 0;
      } else {
        ConfH264C4Join (Step.Emit, Step.EmitCount, Got, sizeof (Got));
        if (strcmp (Got, C->Flush) != 0) {
          Why ("%s: flush emitted %s, expected %s", C->Name, Got, C->Flush);
          CaseOk = 0;
        }
        for (Len = 0u; (Len < Step.EmitCount) && (OrderCount < 32u); Len++) {
          Order[OrderCount] = Step.Emit[Len];
          OrderCount++;
        }
        if ((CaseOk != 0) && (State.Count > State.Size)) {
          Why ("%s: %u frame buffer(s) left after the flush, DPB size is %u", C->Name,
               (unsigned)State.Count, (unsigned)State.Size);
          CaseOk = 0;
        }
        /* 撞完之后没有待输出的帧缓冲；仍被参考的留下（码流里的参考标记不因结束而取消）。 */
        for (Len = 0u; (CaseOk != 0) && (Len < State.Count); Len++) {
          if (State.Buf[Len].Out != 0u) {
            Why ("%s: unit %c is still waiting for output after the flush", C->Name,
                 (char)('a' + (char)State.Buf[Len].Unit));
            CaseOk = 0;
          }
        }
      }
    }
    if (CaseOk != 0) {
      char Got[32];

      ConfH264C4Join (Order, OrderCount, Got, sizeof (Got));
      if (strcmp (Got, C->Order) != 0) {
        Why ("%s: output order is %s, expected %s", C->Name, Got, C->Order);
        CaseOk = 0;
      }
    }
    Expect (C->Name, CaseOk);
    Ok = Ok && CaseOk;
  }
  Expect ("conf-order-h264-c4-steps", Ok);
}

/* 分帧的回调：留下每张图像与它的片（Pic.Slices 只在回调期间有效）。 */
typedef struct {
  VCS_PICTURE     Pics[32];
  VCS_SLICE_RANGE Slices[32][8];
  uint32_t        Count;
  uint32_t        MaxSlices; /* 一张超过 8 片时置 0 表示失败 */
} CONF_CAPTURE;

static int
ConfCapturePicture (void *User, const VCS_PICTURE *Pic)
{
  CONF_CAPTURE *Cap = (CONF_CAPTURE *)User;
  uint32_t      I;

  if (Cap->Count >= 32u) {
    return 0;
  }
  if (Pic->SliceCount > 8u) {
    Cap->MaxSlices = 0u;
    return 0;
  }
  Cap->Pics[Cap->Count] = *Pic;
  for (I = 0u; I < Pic->SliceCount; I++) {
    Cap->Slices[Cap->Count][I] = Pic->Slices[I];
  }
  Cap->Pics[Cap->Count].Slices = Cap->Slices[Cap->Count];
  Cap->Count++;
  return 1;
}

/*
 * H.264 分帧的真实输入：vdecprobe_vectors.h 的四段 MF 向量。每段图像数等于 FrameCount，
 * 每张的片数等于 SlicesPerFrame、POC 等于 DecodePoc，输出次序的解码序号等于
 * Frames[].DecodeIndex。
 */
static void
TestConfSplitH264Vectors (void)
{
  static VCS_H264_PARAMS Params;
  static CONF_CAPTURE    Cap;
  static VCS_OUT_PIC     Out[32];
  static uint32_t        Seg[32];
  static uint32_t        Order[32];
  uint32_t               S;
  int                    Ok = 1;

  g_why[0] = '\0';
  for (S = 0u; S < VDV_SEGMENT_COUNT; S++) {
    const VDV_SEGMENT *Vector = &k_vdv_segments[S];
    VCS_ERR            Err;
    uint8_t           *Rbsp;
    uint32_t           Pictures = 0u;
    uint32_t           I;
    uint32_t           OrderCount = 0u;
    int                Rc;
    int                SegOk = 1;
    char               Name[64];

    VcsH264ParamsClear (&Params);
    memset (&Cap, 0, sizeof (Cap));
    Cap.MaxSlices = 1u;
    Rbsp = (uint8_t *)malloc ((size_t)Vector->Bytes + 16u);
    if (Rbsp == NULL) {
      Why ("%s: malloc(%u) failed", Vector->Name, (unsigned)Vector->Bytes);
      Ok = 0;
      continue;
    }
    Rc = VcsH264Split (Vector->Data, (size_t)Vector->Bytes, &Params, Rbsp,
                       (size_t)Vector->Bytes + 16u, ConfCapturePicture, &Cap, &Pictures, &Err);
    free (Rbsp);
    if (Rc != VCS_OK) {
      Why ("%s: split returned %d at %s=%u", Vector->Name, Rc,
           (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      SegOk = 0;
    }
    if ((SegOk != 0) && ((Pictures != Vector->FrameCount) || (Cap.Count != Vector->FrameCount))) {
      Why ("%s: %u picture(s), expected %u", Vector->Name, (unsigned)Cap.Count,
           (unsigned)Vector->FrameCount);
      SegOk = 0;
    }
    if ((SegOk != 0) && (Cap.MaxSlices == 0u)) {
      Why ("%s: a picture has more than 8 slices", Vector->Name);
      SegOk = 0;
    }
    for (I = 0u; (SegOk != 0) && (I < Cap.Count); I++) {
      if (Cap.Pics[I].SliceCount != (uint32_t)Vector->SlicesPerFrame[I]) {
        Why ("%s: picture %u has %u slice(s), expected %u", Vector->Name, (unsigned)I,
             (unsigned)Cap.Pics[I].SliceCount, (unsigned)Vector->SlicesPerFrame[I]);
        SegOk = 0;
      } else if (Cap.Pics[I].Poc != Vector->DecodePoc[I]) {
        Why ("%s: picture %u has poc %d, expected %d", Vector->Name, (unsigned)I,
             (int)Cap.Pics[I].Poc, (int)Vector->DecodePoc[I]);
        SegOk = 0;
      }
    }
    if (SegOk != 0) {
      for (I = 0u; I < Cap.Count; I++) {
        memset (&Out[I], 0, sizeof (Out[I]));
        Out[I].Kind                     = (Cap.Pics[I].Idr != 0u) ? VCS_PIC_KIND_IDR
                                                                  : VCS_PIC_KIND_TRAIL;
        Out[I].Poc                      = Cap.Pics[I].Poc;
        Out[I].PicOutputFlag            = Cap.Pics[I].PicOutputFlag;
        Out[I].NoOutputOfPriorPicsFlag  = Cap.Pics[I].NoOutputOfPriorPicsFlag;
      }
      Rc = VcsH264OutputOrder (Out, Cap.Count, Seg, Order, 32u, &OrderCount, &Err);
      if (Rc != VCS_OK) {
        Why ("%s: output order returned %d at %s=%u", Vector->Name, Rc,
             (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        SegOk = 0;
      } else if (OrderCount != Vector->FrameCount) {
        Why ("%s: output order has %u picture(s), expected %u", Vector->Name,
             (unsigned)OrderCount, (unsigned)Vector->FrameCount);
        SegOk = 0;
      } else {
        uint32_t J;

        for (J = 0u; J < OrderCount; J++) {
          if (Order[J] != Vector->Frames[J].DecodeIndex) {
            Why ("%s: output %u is picture %u, expected %u", Vector->Name, (unsigned)J,
                 (unsigned)Order[J], (unsigned)Vector->Frames[J].DecodeIndex);
            SegOk = 0;
            break;
          }
        }
      }
    }
    snprintf (Name, sizeof (Name), "conf-split-h264-%s", Vector->Name);
    Expect (Name, SegOk);
    Ok = Ok && SegOk;
  }
  Expect ("conf-split-h264-vectors", Ok);
}

/*
 * H.265 分帧的真实输入：vdecprobe_hevc_vectors.h 的三段。Params 之后接各帧的 Data 拼成一段
 * 码流；每段图像数等于 FrameCount，各帧 POC 等于 Frames[].Poc，输出次序等于 Display[]
 * （显示顺序的解码序号）。
 */
static void
TestConfSplitHevcVectors (void)
{
  static VCS_HEVC_PARAMS Params;
  static CONF_CAPTURE    Cap;
  static VCS_OUT_PIC     Out[32];
  static VCS_HEVC_OUTPUT State;
  static VCS_HEVC_STEP   Step;
  static uint32_t        Order[32];
  uint32_t               S;
  int                    Ok = 1;

  g_why[0] = '\0';
  for (S = 0u; S < VDVH_SEGMENT_COUNT; S++) {
    const VDVH_SEGMENT *Vector = &k_vdvh_segments[S];
    VCS_ERR             Err;
    VCS_HEVC_DPB_CFG    Cfg;
    uint8_t            *Stream;
    uint8_t            *Rbsp;
    size_t              Total = Vector->ParamsBytes;
    size_t              Pos;
    uint32_t            Pictures = 0u;
    uint32_t            I;
    uint32_t            OrderCount = 0u;
    int                 Rc;
    int                 SegOk = 1;
    char                Name[64];

    for (I = 0u; I < Vector->FrameCount; I++) {
      Total += Vector->Frames[I].Bytes;
    }
    Stream = (uint8_t *)malloc (Total + 16u);
    Rbsp   = (uint8_t *)malloc (Total + 16u);
    if ((Stream == NULL) || (Rbsp == NULL)) {
      Why ("%s: malloc(%u) failed", Vector->Name, (unsigned)Total);
      free (Stream);
      free (Rbsp);
      Ok = 0;
      continue;
    }
    memcpy (Stream, Vector->Params, Vector->ParamsBytes);
    Pos = Vector->ParamsBytes;
    for (I = 0u; I < Vector->FrameCount; I++) {
      memcpy (Stream + Pos, Vector->Frames[I].Data, Vector->Frames[I].Bytes);
      Pos += Vector->Frames[I].Bytes;
    }
    VcsHevcParamsClear (&Params);
    memset (&Cap, 0, sizeof (Cap));
    Cap.MaxSlices = 1u;
    Rc = VcsHevcSplit (Stream, Pos, &Params, Rbsp, Total + 16u, ConfCapturePicture, &Cap, &Pictures,
                       &Err);
    free (Stream);
    free (Rbsp);
    if (Rc != VCS_OK) {
      Why ("%s: split returned %d at %s=%u", Vector->Name, Rc,
           (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      SegOk = 0;
    }
    if ((SegOk != 0) && ((Pictures != Vector->FrameCount) || (Cap.Count != Vector->FrameCount))) {
      Why ("%s: %u picture(s), expected %u", Vector->Name, (unsigned)Cap.Count,
           (unsigned)Vector->FrameCount);
      SegOk = 0;
    }
    for (I = 0u; (SegOk != 0) && (I < Cap.Count); I++) {
      if (Cap.Pics[I].Poc != Vector->Frames[I].Poc) {
        Why ("%s: picture %u has poc %d, expected %d", Vector->Name, (unsigned)I,
             (int)Cap.Pics[I].Poc, (int)Vector->Frames[I].Poc);
        SegOk = 0;
      } else if (Cap.Pics[I].SliceCount != Vector->Frames[I].SliceCount) {
        Why ("%s: picture %u has %u slice(s), expected %u", Vector->Name, (unsigned)I,
             (unsigned)Cap.Pics[I].SliceCount, (unsigned)Vector->Frames[I].SliceCount);
        SegOk = 0;
      }
    }
    if (SegOk != 0) {
      const HPHE_SPS *Sps = (const HPHE_SPS *)Cap.Pics[0].Sps;

      memset (&Cfg, 0, sizeof (Cfg));
      Cfg.MaxNumReorderPics    = Sps->MaxNumReorderPics;
      Cfg.MaxDecPicBuffering   = Sps->MaxDecPicBufferingMinus1 + 1u;
      Cfg.LatencyEnabled       = (Sps->MaxLatencyIncreasePlus1 != 0u) ? 1u : 0u;
      Cfg.SpsMaxLatencyPictures = (Sps->MaxLatencyIncreasePlus1 != 0u)
          ? (Sps->MaxNumReorderPics + Sps->MaxLatencyIncreasePlus1 - 1u) : 0u;
      for (I = 0u; I < Cap.Count; I++) {
        VcsHevcOutFromPicture (&Cap.Pics[I], &Out[I]);
      }
      VcsHevcOutputInit (&State, &Cfg);
      Rc = VcsHevcOutputOrder (&State, &Step, Out, Cap.Count, Order, 32u, &OrderCount, &Err);
      if (Rc != VCS_OK) {
        Why ("%s: output order returned %d at %s=%u", Vector->Name, Rc,
             (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        SegOk = 0;
      } else if (OrderCount != Vector->DisplayCount) {
        Why ("%s: output order has %u picture(s), expected %u", Vector->Name,
             (unsigned)OrderCount, (unsigned)Vector->DisplayCount);
        SegOk = 0;
      } else {
        uint32_t J;

        for (J = 0u; J < OrderCount; J++) {
          if (Order[J] != Vector->Display[J]) {
            Why ("%s: output %u is picture %u, expected %u", Vector->Name, (unsigned)J,
                 (unsigned)Order[J], (unsigned)Vector->Display[J]);
            SegOk = 0;
            break;
          }
        }
      }
    }
    snprintf (Name, sizeof (Name), "conf-split-hevc-%s", Vector->Name);
    Expect (Name, SegOk);
    Ok = Ok && SegOk;
  }
  Expect ("conf-split-hevc-vectors", Ok);
}

/* 一个最小 PPS NAL（类型 34）：id 与 init_qp_minus26 由参数给，其余按缺省。 */
static size_t
ConfBuildHevcPps (uint8_t *Buf, size_t Cap, uint32_t PpsId, int32_t InitQpMinus26)
{
  VPG_WRITER W;

  VpgInit (&W, Buf, Cap);
  HtBeginNal (&W, 34u, 0u, 1u);
  VpgPutUe (&W, PpsId);      /* pps_pic_parameter_set_id */
  VpgPutUe (&W, 0u);         /* pps_seq_parameter_set_id */
  VpgPutBits (&W, 0u, 1);    /* dependent_slice_segments_enabled_flag */
  VpgPutBits (&W, 0u, 1);    /* output_flag_present_flag */
  VpgPutBits (&W, 0u, 3);    /* num_extra_slice_header_bits */
  VpgPutBits (&W, 0u, 1);    /* sign_data_hiding_enabled_flag */
  VpgPutBits (&W, 0u, 1);    /* cabac_init_present_flag */
  VpgPutUe (&W, 0u);         /* num_ref_idx_l0_default_active_minus1 */
  VpgPutUe (&W, 0u);         /* num_ref_idx_l1_default_active_minus1 */
  VpgPutSe (&W, InitQpMinus26);
  VpgPutBits (&W, 0u, 1);    /* constrained_intra_pred_flag */
  VpgPutBits (&W, 0u, 1);    /* transform_skip_enabled_flag */
  VpgPutBits (&W, 0u, 1);    /* cu_qp_delta_enabled_flag */
  VpgPutSe (&W, 0);          /* pps_cb_qp_offset */
  VpgPutSe (&W, 0);          /* pps_cr_qp_offset */
  VpgPutBits (&W, 0u, 1);    /* pps_slice_chroma_qp_offsets_present_flag */
  VpgPutBits (&W, 0u, 1);    /* weighted_pred_flag */
  VpgPutBits (&W, 0u, 1);    /* weighted_bipred_flag */
  VpgPutBits (&W, 0u, 1);    /* transquant_bypass_enabled_flag */
  VpgPutBits (&W, 0u, 1);    /* tiles_enabled_flag */
  VpgPutBits (&W, 0u, 1);    /* entropy_coding_sync_enabled_flag */
  VpgPutBits (&W, 0u, 1);    /* pps_loop_filter_across_slices_enabled_flag */
  VpgPutBits (&W, 0u, 1);    /* deblocking_filter_control_present_flag */
  VpgPutBits (&W, 0u, 1);    /* pps_scaling_list_data_present_flag */
  VpgPutBits (&W, 0u, 1);    /* lists_modification_present_flag */
  VpgPutUe (&W, 0u);         /* log2_parallel_merge_level_minus2 */
  VpgPutBits (&W, 0u, 1);    /* slice_segment_header_extension_present_flag */
  VpgPutBits (&W, 0u, 1);    /* pps_extension_present_flag */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  return W.Len;
}

/* 一个 IDR 片段 NAL（类型 19）：first 1、no_output 1、pps_id 由参数给、I 片。 */
static size_t
ConfBuildHevcIdr (uint8_t *Buf, size_t Cap, uint32_t PpsId)
{
  VPG_WRITER W;

  VpgInit (&W, Buf, Cap);
  HtBeginNal (&W, 19u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);    /* first_slice_segment_in_pic_flag */
  VpgPutBits (&W, 1u, 1);    /* no_output_of_prior_pics_flag */
  VpgPutUe (&W, PpsId);      /* slice_pic_parameter_set_id */
  VpgPutUe (&W, 2u);         /* slice_type：I */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  return W.Len;
}

/*
 * H.265 的参数集表：两个 PPS（id 0 与 1，init_qp_minus26 为 -2 与 3），两张图像分别引用。
 * 两张图像激活的 PPS 各自正确，表里两份的取值也各自正确。
 */
static void
TestConfHevcParamTable (void)
{
  static VCS_HEVC_PARAMS Params;
  static CONF_CAPTURE    Cap;
  static uint8_t         Buf[4096];
  static uint8_t         Rbsp[4096];
  static uint8_t         Sps[128];
  uint8_t               *Stream;
  size_t                 Len;
  size_t                 Total = 0u;
  VCS_ERR                Err;
  VPG_WRITER             W;
  uint32_t               Pictures = 0u;
  int                    Ok = 1;
  int                    Rc;

  g_why[0] = '\0';
  /* SPS：320x240、Main、CTB 64（HtSpsBody 的缺省取值）。 */
  {
    HT_SPS_HEAD Head;

    memset (&Head, 0, sizeof (Head));
    Head.ProfileIdc = 1u;
    Head.LevelIdc = 93u;
    Head.ChromaFormatIdc = 1u;
    Head.Width = 320u;
    Head.Height = 240u;
    Head.Log2MaxPocLsbMinus4 = 4u;
    VpgInit (&W, Buf, sizeof (Buf));
    HtBeginNal (&W, 33u, 0u, 1u);
    HtSpsBody (&W, &Head);
    HtSpsPlainTail (&W);
    VpgEndNal (&W);
    if (W.Len > sizeof (Sps)) {
      Why ("conf-params-hevc: the SPS does not fit in %u byte(s)", (unsigned)sizeof (Sps));
      Ok = 0;
    } else {
      memcpy (Sps, Buf, W.Len);
      Total = W.Len;
    }
  }
  Stream = (uint8_t *)malloc (sizeof (Buf) * 4u);
  if (Stream == NULL) {
    Why ("conf-params-hevc: malloc failed");
    Expect ("conf-params-hevc", 0);
    return;
  }
  memcpy (Stream, Sps, Total);
  Len = ConfBuildHevcPps (Buf, sizeof (Buf), 0u, -2);
  memcpy (Stream + Total, Buf, Len);
  Total += Len;
  Len = ConfBuildHevcPps (Buf, sizeof (Buf), 1u, 3);
  memcpy (Stream + Total, Buf, Len);
  Total += Len;
  Len = ConfBuildHevcIdr (Buf, sizeof (Buf), 0u);
  memcpy (Stream + Total, Buf, Len);
  Total += Len;
  Len = ConfBuildHevcIdr (Buf, sizeof (Buf), 1u);
  memcpy (Stream + Total, Buf, Len);
  Total += Len;

  VcsHevcParamsClear (&Params);
  memset (&Cap, 0, sizeof (Cap));
  Cap.MaxSlices = 1u;
  Rc = VcsHevcSplit (Stream, Total, &Params, Rbsp, sizeof (Rbsp), ConfCapturePicture, &Cap,
                     &Pictures, &Err);
  free (Stream);
  if (Rc != VCS_OK) {
    Why ("conf-params-hevc: split returned %d at %s=%u", Rc,
         (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
    Ok = 0;
  }
  Ok = Ok && ExpectU32 ("pps count", Params.PpsCount, 2u);
  Ok = Ok && ExpectU32 ("picture count", Pictures, 2u);
  Ok = Ok && ExpectU32 ("pictures kept", Cap.Count, 2u);
  if (Cap.Count == 2u) {
    Ok = Ok && ExpectU32 ("first picture pps", Cap.Pics[0].PpsId, 0u);
    Ok = Ok && ExpectU32 ("second picture pps", Cap.Pics[1].PpsId, 1u);
    Ok = Ok && ExpectU32 ("first picture sps", Cap.Pics[0].SpsId, 0u);
    Ok = Ok && ExpectU32 ("first pps id", Params.Pps[0].Pps.PpsId, 0u);
    Ok = Ok && ExpectU32 ("second pps id", Params.Pps[1].Pps.PpsId, 1u);
    Ok = Ok && ExpectU32 ("first pps qp", (uint32_t)(-Params.Pps[0].Pps.InitQpMinus26), 2u);
    Ok = Ok && ExpectU32 ("second pps qp", (uint32_t)Params.Pps[1].Pps.InitQpMinus26, 3u);
    Ok = Ok && ExpectU32 ("first picture points at pps 0",
                          (uint32_t)(Cap.Pics[0].Pps == &Params.Pps[0].Pps), 1u);
    Ok = Ok && ExpectU32 ("second picture points at pps 1",
                          (uint32_t)(Cap.Pics[1].Pps == &Params.Pps[1].Pps), 1u);
    Ok = Ok && ExpectU32 ("both pictures idle as IDR",
                          (uint32_t)((Cap.Pics[0].Idr != 0u) && (Cap.Pics[1].Idr != 0u)), 1u);
  }
  Expect ("conf-params-hevc", Ok);
}

/* 参数集：SPS、六个 PPS、SPS、两个 PPS，取自 FRExt1_Panasonic.avc，共 771 字节。 */
static const uint8_t k_frext1_ps[] = {
  0x00, 0x00, 0x01, 0x67, 0x64, 0x00, 0x15, 0xAD, 0x94, 0x64, 0x76, 0x3B,
  0x8A, 0xC4, 0x44, 0x4A, 0x39, 0x8E, 0x68, 0x20, 0xD2, 0x14, 0x54, 0x64,
  0x69, 0x46, 0x47, 0x26, 0x3B, 0x8A, 0x4C, 0x44, 0x55, 0x08, 0x8A, 0xCD,
  0xCD, 0x9A, 0x6A, 0x14, 0xC4, 0x24, 0x29, 0xB6, 0x64, 0x88, 0xCD, 0x42,
  0x22, 0x93, 0x37, 0x32, 0x66, 0x88, 0x94, 0x44, 0xCD, 0x1B, 0x9B, 0xC5,
  0x7C, 0x9F, 0x93, 0xF9, 0xBF, 0x27, 0xC9, 0xE4, 0xE4, 0xCD, 0x25, 0x1A,
  0x46, 0x89, 0xC9, 0xEB, 0xE4, 0xFD, 0x7F, 0x27, 0xEB, 0xE4, 0xF5, 0xC9,
  0xA9, 0x0B, 0x6C, 0x16, 0x09, 0x44, 0x00, 0x00, 0x00, 0x01, 0x68, 0xCE,
  0x01, 0x66, 0x2C, 0x00, 0x00, 0x00, 0x01, 0x68, 0xCE, 0x01, 0x66, 0x38,
  0xF7, 0x1E, 0xE3, 0xDC, 0x7B, 0x8F, 0x71, 0xEE, 0x3D, 0xC7, 0xBC, 0x00,
  0x00, 0x00, 0x01, 0x68, 0xCA, 0x40, 0x16, 0x63, 0x00, 0xC0, 0x00, 0x00,
  0x00, 0x01, 0x68, 0xCA, 0x40, 0x16, 0x63, 0x84, 0x61, 0x18, 0x46, 0x11,
  0x84, 0x61, 0x18, 0x46, 0x11, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x68, 0xCA,
  0x40, 0x16, 0x63, 0x84, 0xD4, 0x7B, 0x8F, 0x29, 0x0A, 0x42, 0x90, 0xA4,
  0x29, 0x0A, 0x42, 0x90, 0xB0, 0x99, 0x0A, 0x42, 0x90, 0xA4, 0x29, 0x0A,
  0x42, 0x90, 0xA4, 0x84, 0xD4, 0x7B, 0x84, 0xC8, 0x52, 0x14, 0x85, 0x21,
  0x48, 0x52, 0x14, 0x85, 0x21, 0x48, 0x52, 0x14, 0x85, 0x21, 0x48, 0x52,
  0x14, 0x85, 0x21, 0x48, 0x52, 0x14, 0x85, 0x21, 0x48, 0x52, 0x14, 0x85,
  0x21, 0x48, 0x52, 0x14, 0x85, 0x21, 0x48, 0x52, 0x14, 0x85, 0x24, 0x79,
  0x48, 0x52, 0x14, 0x85, 0x21, 0x48, 0x52, 0x14, 0x85, 0x21, 0x48, 0x52,
  0x14, 0x85, 0x21, 0x48, 0x52, 0x14, 0x85, 0x21, 0x48, 0x52, 0x14, 0x85,
  0x21, 0x48, 0x52, 0x14, 0x85, 0x21, 0x48, 0x52, 0x14, 0x85, 0x21, 0x48,
  0x52, 0x14, 0x85, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x68, 0xCA, 0x40, 0x16,
  0x63, 0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04, 0x04,
  0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40, 0x40, 0x20, 0x20, 0x10,
  0x10, 0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0xC0,
  0x7F, 0x00, 0xFE, 0x01, 0xFC, 0x03, 0xF8, 0x07, 0xF0, 0x0F, 0xE0, 0x1F,
  0xC0, 0x3F, 0xA0, 0x10, 0x10, 0x1F, 0xC0, 0x10, 0x10, 0x1F, 0xC0, 0x10,
  0x10, 0x1F, 0xC0, 0x10, 0x10, 0x1F, 0xC0, 0x10, 0x10, 0x1F, 0xC0, 0x10,
  0x10, 0x1F, 0xC0, 0x10, 0x10, 0x1F, 0xC0, 0x10, 0x10, 0x08, 0x0C, 0x02,
  0x02, 0x03, 0xF8, 0x02, 0x02, 0x03, 0xF8, 0x02, 0x02, 0x03, 0xF8, 0x02,
  0x02, 0x03, 0xF8, 0x02, 0x02, 0x03, 0xF8, 0x02, 0x02, 0x03, 0xF8, 0x02,
  0x02, 0x03, 0xF8, 0x02, 0x02, 0x01, 0x01, 0x80, 0x40, 0x40, 0x20, 0x20,
  0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80,
  0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02,
  0x02, 0x01, 0x01, 0x00, 0x80, 0xC0, 0x7F, 0x00, 0xFE, 0x01, 0xFC, 0x03,
  0xF8, 0x07, 0xF0, 0x0F, 0xE0, 0x1F, 0xC0, 0x3F, 0xA0, 0x10, 0x10, 0x08,
  0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40, 0x40,
  0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01,
  0x00, 0x80, 0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04,
  0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40, 0x40, 0x20, 0x20,
  0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80,
  0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02,
  0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10,
  0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40,
  0x40, 0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01,
  0x01, 0x00, 0x80, 0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10, 0x08, 0x08,
  0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40, 0x40, 0x20,
  0x30, 0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0x80,
  0x40, 0x40, 0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02, 0x02,
  0x01, 0x01, 0x00, 0x80, 0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10, 0x08,
  0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40, 0x40,
  0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01,
  0x00, 0x80, 0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04,
  0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40, 0x40, 0x20, 0x20,
  0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80,
  0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02,
  0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40, 0x40, 0x20, 0x20, 0x10, 0x10,
  0x08, 0x08, 0x04, 0x04, 0x02, 0x02, 0x01, 0x01, 0x00, 0x80, 0x80, 0x40,
  0x40, 0x20, 0x20, 0x10, 0x1C, 0x00, 0x00, 0x00, 0x01, 0x67, 0x64, 0x00,
  0x15, 0xAD, 0x94, 0x64, 0x76, 0x3B, 0x8A, 0xC4, 0x44, 0x25, 0x19, 0x1C,
  0x98, 0xEE, 0x29, 0x31, 0x11, 0x4A, 0x14, 0xC4, 0x24, 0x29, 0xB6, 0x64,
  0x88, 0xCC, 0x0B, 0x6C, 0x16, 0x09, 0x44, 0x00, 0x00, 0x00, 0x01, 0x68,
  0xCA, 0x80, 0x59, 0x8B, 0x00, 0x00, 0x00, 0x01, 0x68, 0xCE, 0x01, 0x66,
  0x30, 0x0C, 0x00,
};

/* 混流：第一份 SPS、第一个 PPS、第 7 张图（IDR）的片、第二个 PPS、第 8 张图的片，共 2470 字节。 */
static const uint8_t k_frext1_mix[] = {
  0x00, 0x00, 0x01, 0x67, 0x64, 0x00, 0x15, 0xAD, 0x94, 0x64, 0x76, 0x3B,
  0x8A, 0xC4, 0x44, 0x4A, 0x39, 0x8E, 0x68, 0x20, 0xD2, 0x14, 0x54, 0x64,
  0x69, 0x46, 0x47, 0x26, 0x3B, 0x8A, 0x4C, 0x44, 0x55, 0x08, 0x8A, 0xCD,
  0xCD, 0x9A, 0x6A, 0x14, 0xC4, 0x24, 0x29, 0xB6, 0x64, 0x88, 0xCD, 0x42,
  0x22, 0x93, 0x37, 0x32, 0x66, 0x88, 0x94, 0x44, 0xCD, 0x1B, 0x9B, 0xC5,
  0x7C, 0x9F, 0x93, 0xF9, 0xBF, 0x27, 0xC9, 0xE4, 0xE4, 0xCD, 0x25, 0x1A,
  0x46, 0x89, 0xC9, 0xEB, 0xE4, 0xFD, 0x7F, 0x27, 0xEB, 0xE4, 0xF5, 0xC9,
  0xA9, 0x0B, 0x6C, 0x16, 0x09, 0x44, 0x00, 0x00, 0x00, 0x01, 0x68, 0xCE,
  0x01, 0x66, 0x2C, 0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x80, 0x40, 0x3E,
  0x03, 0xC4, 0x87, 0x8E, 0x23, 0xEE, 0xF0, 0xCB, 0x0D, 0x45, 0xCD, 0x4C,
  0x43, 0xD7, 0x2C, 0xFC, 0x42, 0x90, 0x18, 0x01, 0x87, 0xF1, 0x1E, 0xCD,
  0xF8, 0xF4, 0x5E, 0xDC, 0x50, 0x71, 0x1A, 0x2A, 0xF8, 0x8A, 0xD6, 0x3D,
  0x0E, 0x8A, 0xEC, 0xE2, 0x86, 0x9A, 0xAE, 0xB3, 0xA0, 0x39, 0xD7, 0xCB,
  0x0F, 0xEF, 0x0C, 0xC5, 0x1D, 0x6F, 0x15, 0xA8, 0x88, 0xD1, 0x97, 0xF2,
  0xC5, 0x1C, 0x5E, 0x21, 0xFD, 0x45, 0x03, 0x77, 0x9D, 0x3F, 0xC4, 0xC5,
  0xEF, 0x5E, 0xFF, 0xF8, 0x7E, 0xBF, 0xEF, 0x0C, 0xC4, 0xBD, 0x55, 0xD7,
  0xC5, 0xEE, 0xF9, 0xAE, 0xAB, 0x7A, 0xC4, 0x1F, 0x15, 0xA8, 0xE9, 0x77,
  0xF5, 0x15, 0xF4, 0xEE, 0xBA, 0xC5, 0x3F, 0x5D, 0xDF, 0x85, 0xAB, 0xD7,
  0x91, 0x3F, 0xC4, 0x5F, 0xAF, 0x5B, 0xF3, 0xFF, 0xAB, 0xF7, 0x5D, 0x6F,
  0x17, 0xBD, 0x8F, 0xA9, 0xD4, 0x48, 0x0F, 0x97, 0x89, 0x3E, 0xD6, 0xBF,
  0x75, 0xCB, 0xE6, 0x72, 0xC5, 0x03, 0xEB, 0xCF, 0xFC, 0x4B, 0x46, 0x5F,
  0xC3, 0xD7, 0xFF, 0x38, 0xA8, 0xA0, 0x35, 0x78, 0x80, 0x3E, 0xD6, 0x2B,
  0xFE, 0x78, 0x4A, 0xBD, 0xFF, 0xCE, 0x16, 0x88, 0x07, 0xCB, 0xC5, 0xC5,
  0x6B, 0x83, 0xE7, 0x88, 0x88, 0x7F, 0xBF, 0x5E, 0x55, 0x7C, 0xCE, 0xE2,
  0x41, 0xF6, 0xAD, 0x8B, 0xF5, 0xF7, 0xFE, 0x71, 0x51, 0x46, 0x2E, 0xF1,
  0x4D, 0xD6, 0xFF, 0x08, 0x3D, 0x45, 0x37, 0xD7, 0x9F, 0xB7, 0x3D, 0x62,
  0x9D, 0xE0, 0xFA, 0xBD, 0x62, 0xBD, 0xD3, 0xE2, 0x9B, 0xBF, 0xDD, 0xEE,
  0x28, 0x25, 0x7E, 0x9C, 0x57, 0xDF, 0xB0, 0x4F, 0xD6, 0xBF, 0xF8, 0x52,
  0xFD, 0xFF, 0xDE, 0x15, 0x8A, 0x0E, 0x2F, 0x15, 0xFE, 0xF7, 0x9E, 0x28,
  0xD4, 0x5E, 0x9E, 0xAB, 0x7E, 0x5F, 0x79, 0x0B, 0x14, 0x7C, 0x40, 0x72,
  0x28, 0xEB, 0xEB, 0xBF, 0x85, 0xA2, 0xF7, 0xAF, 0xAF, 0xE4, 0x0C, 0xD7,
  0xAF, 0xBF, 0xF4, 0x26, 0xBC, 0x5F, 0xAF, 0xFD, 0x13, 0xF2, 0x07, 0xAF,
  0xFF, 0x87, 0xAF, 0xF5, 0xCD, 0x02, 0x2A, 0xF8, 0x5C, 0xF3, 0x60, 0x82,
  0xFF, 0xF8, 0x7E, 0xBF, 0x33, 0x9C, 0x25, 0x12, 0xFE, 0xBF, 0xCE, 0x81,
  0x05, 0x7E, 0x69, 0x32, 0x02, 0x7B, 0xF1, 0x5F, 0xFD, 0x02, 0x9B, 0xF5,
  0xFA, 0xE6, 0x14, 0x20, 0xBA, 0x6F, 0xBF, 0x7A, 0xF0, 0x70, 0xC5, 0xC5,
  0xC5, 0x6F, 0x7E, 0xFF, 0x8E, 0x82, 0x71, 0x2F, 0x77, 0x75, 0xFF, 0x90,
  0x10, 0xC5, 0x6A, 0xBF, 0x77, 0x63, 0x27, 0xF5, 0xBD, 0x62, 0xBF, 0xBB,
  0xF5, 0x7A, 0xC5, 0x7C, 0x41, 0xEE, 0x28, 0xD4, 0xF9, 0x9E, 0x5E, 0xF9,
  0x14, 0x9D, 0xC5, 0x6A, 0xFD, 0x7B, 0xF2, 0x27, 0x7F, 0x13, 0x7E, 0xFD,
  0xFF, 0xE4, 0x08, 0xDF, 0xFA, 0x05, 0x11, 0x7E, 0xBE, 0xBF, 0xB2, 0x7F,
  0x27, 0xF2, 0x7E, 0xC9, 0xFC, 0x9F, 0xA2, 0x69, 0xA4, 0x31, 0x7E, 0xF7,
  0xC1, 0xCF, 0x36, 0x4F, 0xE1, 0x1F, 0xB9, 0xA4, 0xC8, 0x2E, 0x2B, 0xEB,
  0xC4, 0xBF, 0xF9, 0xD0, 0x23, 0xAF, 0xAE, 0x68, 0x78, 0x7A, 0x25, 0xFF,
  0xD2, 0x40, 0xFD, 0xFE, 0x10, 0x58, 0xBB, 0xF1, 0x5B, 0x7D, 0x57, 0xEE,
  0x71, 0x11, 0x46, 0xA2, 0xEE, 0xFE, 0xEE, 0xB0, 0x77, 0x77, 0xC6, 0x4D,
  0x8F, 0xBD, 0xFA, 0xFC, 0xA8, 0x2D, 0x17, 0xBD, 0x7D, 0x7F, 0x44, 0xFD,
  0x13, 0xF4, 0x08, 0x62, 0x5E, 0xAA, 0xFF, 0x90, 0x12, 0x53, 0x75, 0xD7,
  0xF8, 0x7A, 0xBF, 0xF6, 0x4F, 0xE4, 0xFE, 0x4F, 0xD9, 0x3F, 0x93, 0xF8,
  0x7A, 0xFF, 0xF8, 0x7F, 0x5F, 0x3C, 0xD8, 0x5A, 0x7F, 0xCF, 0xF9, 0x01,
  0xCF, 0x36, 0x11, 0xBF, 0xF8, 0x9A, 0xFA, 0xEB, 0xF3, 0x49, 0x90, 0x10,
  0xC4, 0xBF, 0xFA, 0x60, 0x8A, 0xBE, 0xFF, 0xD8, 0xAB, 0xFA, 0xEF, 0xF0,
  0x83, 0xD5, 0xEB, 0x4C, 0x56, 0x2B, 0x51, 0x40, 0xDF, 0x5E, 0x6B, 0xB9,
  0x68, 0x25, 0x7A, 0xC5, 0xFF, 0xE4, 0x0F, 0x5F, 0xFF, 0x27, 0xDD, 0x06,
  0x62, 0x8D, 0x45, 0xDD, 0x75, 0xEF, 0xBD, 0x3B, 0xF1, 0x41, 0xA8, 0xBF,
  0x57, 0x15, 0xD7, 0xBE, 0xED, 0x57, 0x8A, 0xEB, 0x4D, 0xC5, 0x6A, 0xFF,
  0x2E, 0x5D, 0x82, 0x2B, 0xBE, 0xFF, 0xC8, 0x4F, 0xD1, 0x3F, 0x21, 0x3F,
  0x21, 0x3F, 0x93, 0xF8, 0x66, 0xF5, 0xBD, 0x65, 0x4F, 0xE4, 0x27, 0xEC,
  0x9F, 0xB0, 0xBD, 0xFB, 0xAF, 0x2E, 0x79, 0xA0, 0x49, 0x5F, 0x07, 0x3C,
  0xD8, 0x24, 0xBF, 0xAF, 0x5E, 0x08, 0x6B, 0xF4, 0xA5, 0x04, 0xEF, 0xDF,
  0xFF, 0x0A, 0x5F, 0xBF, 0xC2, 0x18, 0x4F, 0x7E, 0xDF, 0xFC, 0x12, 0xC5,
  0x1C, 0x5E, 0x54, 0xFB, 0xB9, 0x06, 0x5E, 0xB7, 0xEF, 0xF7, 0x7D, 0xA8,
  0xAE, 0xB1, 0x5F, 0x7E, 0x2F, 0x15, 0xA9, 0xD3, 0xEE, 0xF7, 0x7A, 0xCB,
  0xF7, 0x55, 0xEB, 0xF7, 0x7C, 0x80, 0x8F, 0xBE, 0xBF, 0xC2, 0xD1, 0x4F,
  0xBF, 0x7F, 0xF0, 0x41, 0x5F, 0xF9, 0x03, 0x3D, 0x6F, 0x5C, 0x5F, 0x19,
  0x0F, 0x5E, 0x2B, 0xAC, 0x50, 0x7C, 0x0F, 0x98, 0xDA, 0xF7, 0x12, 0x08,
  0x8A, 0xEB, 0x7E, 0xFC, 0xA8, 0x45, 0x2D, 0xDF, 0x22, 0xEB, 0xD6, 0xFC,
  0x57, 0xF2, 0xE3, 0xD6, 0xFC, 0x57, 0xBB, 0xF1, 0x5D, 0xE3, 0xA6, 0x3B,
  0x6D, 0xFF, 0xE9, 0x5F, 0xBF, 0x7F, 0xAF, 0x2F, 0xE8, 0xD5, 0xEB, 0xC5,
  0xDF, 0x8B, 0xF5, 0x45, 0xAF, 0x17, 0xEF, 0x58, 0xF2, 0xFA, 0xE2, 0xAB,
  0xF7, 0x8B, 0xFF, 0xE0, 0x96, 0xBE, 0x5C, 0xF3, 0x65, 0xAF, 0x7E, 0x2F,
  0xC8, 0x0E, 0x79, 0xB1, 0x95, 0xEF, 0xD7, 0xF5, 0xE0, 0x8E, 0xFF, 0xBC,
  0xCC, 0xD0, 0x21, 0xBF, 0xC1, 0xC3, 0x51, 0x2F, 0x59, 0x8B, 0xF7, 0xF8,
  0xAD, 0x7B, 0xBB, 0xBE, 0x17, 0xBD, 0x6B, 0x7E, 0x5C, 0x1C, 0x68, 0xDB,
  0x8A, 0xD7, 0x7B, 0xF2, 0x27, 0xF8, 0x22, 0x8A, 0xFD, 0xFF, 0x90, 0x3D,
  0x7F, 0xFA, 0x27, 0xF0, 0xCD, 0xF8, 0x97, 0xAA, 0xC5, 0x37, 0xDD, 0xD1,
  0xA2, 0xBE, 0x24, 0x7A, 0xAC, 0x57, 0xC1, 0xAE, 0x0B, 0xF1, 0x7D, 0x05,
  0xAF, 0xDF, 0x82, 0x45, 0x0C, 0xAF, 0xD1, 0xFB, 0xDE, 0xBD, 0xE2, 0x24,
  0xA3, 0xFA, 0x0B, 0x45, 0x7D, 0xF9, 0x81, 0xFD, 0x06, 0x6F, 0xDF, 0x8F,
  0xBF, 0xA0, 0xAD, 0xF8, 0xAF, 0xFE, 0x81, 0x0D, 0x7F, 0xE8, 0x14, 0x45,
  0x7C, 0x5F, 0xC6, 0xF4, 0xC8, 0x08, 0xA2, 0xBE, 0x01, 0x2F, 0x48, 0x30,
  0x9D, 0xFD, 0xFF, 0xE2, 0xEB, 0xD7, 0xAF, 0xFC, 0x82, 0x22, 0xEF, 0x8B,
  0xF5, 0xFD, 0xCF, 0x36, 0x18, 0xBF, 0x17, 0xE4, 0x07, 0x3C, 0xD9, 0x3A,
  0x70, 0xAD, 0x7D, 0x7C, 0x21, 0xA8, 0xA0, 0x62, 0xBD, 0x7C, 0xFF, 0x5E,
  0x3F, 0xFF, 0x61, 0x2B, 0xF7, 0xFF, 0xC9, 0xFA, 0x04, 0xD7, 0xEF, 0xFF,
  0x44, 0xFD, 0x05, 0x2F, 0xDE, 0xBC, 0x8B, 0x21, 0xAF, 0xC5, 0x07, 0xD7,
  0x8E, 0xC7, 0xFF, 0x88, 0xBF, 0x7E, 0x28, 0xD7, 0x07, 0x79, 0x3F, 0xA5,
  0x15, 0xD6, 0x28, 0xF8, 0xA3, 0xE2, 0xEF, 0x8D, 0x20, 0xE5, 0xD0, 0x4A,
  0xFD, 0x7F, 0xE8, 0x10, 0xD7, 0xFE, 0xC1, 0x0C, 0x57, 0x5F, 0xBE, 0x2E,
  0xFD, 0xFE, 0xBF, 0xE2, 0x2F, 0xD6, 0xF1, 0x7F, 0x5F, 0xC8, 0x1F, 0xAF,
  0xFD, 0x05, 0x22, 0xBF, 0xBF, 0x0C, 0x88, 0xA4, 0xEF, 0xAF, 0x93, 0xE2,
  0xFD, 0xFC, 0xCE, 0x45, 0x14, 0x75, 0xDD, 0x6F, 0x78, 0xAF, 0xBF, 0xCF,
  0x35, 0x7D, 0x77, 0xF1, 0x7F, 0x82, 0x8A, 0xF7, 0xEF, 0xCF, 0x38, 0x9A,
  0xF7, 0xEB, 0xF4, 0xD5, 0x82, 0x0B, 0xFC, 0x21, 0x93, 0xF2, 0x13, 0xEE,
  0x82, 0xB7, 0xAB, 0x8A, 0xEB, 0xF7, 0x76, 0x19, 0xEB, 0x5F, 0xDE, 0xF7,
  0x41, 0x38, 0xA0, 0xE2, 0xEE, 0xF5, 0xEE, 0xFA, 0x09, 0x57, 0xBD, 0x79,
  0x9C, 0x60, 0x8A, 0xF5, 0xEB, 0xCA, 0x04, 0x5A, 0xEF, 0xDE, 0xFA, 0xBE,
  0x99, 0x7E, 0xC1, 0x35, 0x7A, 0xFF, 0xEA, 0xBD, 0x7A, 0xF5, 0xED, 0xFD,
  0x04, 0xEB, 0xD7, 0xFC, 0x22, 0xE2, 0xBE, 0x2F, 0x7B, 0xFF, 0x55, 0x82,
  0x3B, 0xFA, 0xFE, 0xC4, 0xC5, 0x7D, 0xFA, 0xFF, 0xD8, 0xAA, 0xF1, 0x7E,
  0xBF, 0x87, 0x3E, 0xAB, 0x55, 0xDF, 0xE7, 0xFE, 0xC5, 0xC5, 0xFA, 0xBE,
  0xBF, 0x9E, 0xC2, 0x91, 0x7B, 0xDF, 0xF3, 0x3C, 0x65, 0xFA, 0xF7, 0xFE,
  0xB9, 0x3F, 0x87, 0xEB, 0xF3, 0xCD, 0x07, 0xA2, 0xFF, 0x00, 0x0C, 0xBB,
  0x7E, 0x2E, 0xE2, 0x80, 0xD7, 0xF7, 0x70, 0xBA, 0x0C, 0xC4, 0x7C, 0x56,
  0xA2, 0x8D, 0x73, 0xA7, 0x28, 0xAA, 0x71, 0x5F, 0x7A, 0xD7, 0xBA, 0xFB,
  0xD3, 0x17, 0x5E, 0x2B, 0xEF, 0xFF, 0x61, 0x5B, 0xF7, 0xFF, 0xC9, 0xF9,
  0x01, 0x2D, 0x7C, 0x9B, 0x87, 0x4A, 0xFD, 0x7A, 0xF5, 0x5D, 0x1F, 0xC0,
  0xB8, 0xBB, 0xF5, 0xEB, 0xFF, 0x20, 0x9A, 0xF5, 0xEB, 0xFE, 0x04, 0x55,
  0xE2, 0xFC, 0x5E, 0xF5, 0xFE, 0xFA, 0xD0, 0x52, 0xBC, 0x53, 0xFC, 0x32,
  0x09, 0xEF, 0x5E, 0xBF, 0x07, 0xD1, 0x3F, 0x41, 0x28, 0xBF, 0x5F, 0x98,
  0x64, 0x05, 0x17, 0xEB, 0xD2, 0xFF, 0x67, 0x8A, 0x6D, 0xBC, 0x5D, 0x77,
  0xEF, 0xFD, 0x84, 0x7D, 0xEB, 0xC1, 0x0D, 0x7E, 0x86, 0xB8, 0x7E, 0xFF,
  0x5C, 0xD8, 0x24, 0x9F, 0xFE, 0xFE, 0xC3, 0xF5, 0xF8, 0x38, 0x6A, 0x28,
  0x6E, 0xF1, 0x4F, 0xBB, 0xEF, 0xEF, 0xC7, 0xC1, 0x0D, 0xFF, 0xED, 0x45,
  0x7D, 0xFB, 0xF7, 0xFD, 0xCD, 0x69, 0x75, 0xE2, 0xBE, 0xFC, 0x5F, 0xE1,
  0x55, 0x4B, 0xAC, 0x51, 0xF7, 0xEF, 0xEB, 0xEB, 0x20, 0xA8, 0xAF, 0xBF,
  0x15, 0xFF, 0xEE, 0xFC, 0x57, 0xDF, 0xBF, 0xF4, 0x06, 0x16, 0xAF, 0x15,
  0xF6, 0xFA, 0x58, 0x4E, 0xAF, 0xAF, 0xFE, 0x12, 0xBF, 0x5F, 0xFB, 0x0C,
  0xC5, 0x7C, 0x57, 0xFB, 0xD7, 0x22, 0x8B, 0xF5, 0xE2, 0xBE, 0x2B, 0xED,
  0xFE, 0x2A, 0x2F, 0xD7, 0xBF, 0xFD, 0x82, 0x1B, 0xD7, 0xE0, 0xB1, 0x95,
  0xE2, 0xB8, 0xBD, 0x7F, 0x40, 0xD4, 0x50, 0xFA, 0xF5, 0xE2, 0xB5, 0xF6,
  0xE9, 0xAB, 0x0C, 0xEB, 0xAF, 0x97, 0xCE, 0xC9, 0xFC, 0x10, 0xDF, 0xF3,
  0xE4, 0xF0, 0x34, 0x4C, 0xEA, 0x6C, 0x11, 0x5F, 0xF7, 0x08, 0x60, 0x83,
  0x3F, 0xFF, 0x20, 0x23, 0xBF, 0xEF, 0xF0, 0x4D, 0x5E, 0xBF, 0xA6, 0x82,
  0x95, 0xEB, 0xFD, 0x31, 0x55, 0xEB, 0xD7, 0xE8, 0x1A, 0x0A, 0xD7, 0xBF,
  0xFC, 0x8E, 0x28, 0xFB, 0xFD, 0xEF, 0xF3, 0x09, 0xC5, 0x5F, 0xAF, 0x77,
  0x5F, 0xEC, 0xF1, 0x7F, 0xAD, 0xEB, 0x49, 0xFD, 0x13, 0x86, 0x81, 0x3C,
  0x51, 0xF7, 0xF8, 0x06, 0x83, 0x31, 0x5F, 0x15, 0xF6, 0xE1, 0x82, 0x0B,
  0xDF, 0xAB, 0xBF, 0xBC, 0xF6, 0x2E, 0xBD, 0x7A, 0xFF, 0xEA, 0x2B, 0xBE,
  0xEB, 0x17, 0xF5, 0xEF, 0xFD, 0x02, 0x8A, 0xFB, 0xE9, 0x57, 0xED, 0xEB,
  0xEB, 0x15, 0xF5, 0xF9, 0xAD, 0x58, 0x7A, 0xFF, 0xCF, 0x09, 0xDF, 0xBF,
  0xFD, 0x0B, 0xBF, 0x7E, 0xFF, 0x8E, 0x89, 0x9E, 0x68, 0x13, 0xC9, 0xFA,
  0xFC, 0x21, 0x93, 0xF2, 0x05, 0x6F, 0xD7, 0xFF, 0x04, 0x15, 0xFF, 0xB0,
  0x4F, 0x5E, 0xBF, 0x34, 0xA4, 0x9F, 0xB0, 0xA4, 0x57, 0xDF, 0xFE, 0x42,
  0xD7, 0x8B, 0xF5, 0xFD, 0xE1, 0xA0, 0xB5, 0xD7, 0x7E, 0x6B, 0xA7, 0x9A,
  0xFD, 0x78, 0xBF, 0xF9, 0xFD, 0x85, 0x2F, 0xDF, 0xFF, 0x17, 0x5F, 0x7C,
  0x5F, 0xF2, 0xDA, 0xAF, 0x5E, 0x29, 0xFA, 0xFD, 0xF2, 0xCD, 0xAE, 0x28,
  0x3A, 0xC5, 0x1E, 0xB5, 0xF7, 0x76, 0x0A, 0x2B, 0xD7, 0x57, 0x3F, 0x90,
  0x64, 0x5F, 0xBD, 0xD5, 0xDA, 0xFC, 0xEC, 0x9F, 0xC2, 0xF7, 0x7D, 0xFA,
  0x7F, 0xE8, 0x25, 0xAE, 0x2B, 0xF8, 0xAE, 0x85, 0x5E, 0xB5, 0xEF, 0xF3,
  0xA9, 0xA0, 0x41, 0x5F, 0xFB, 0x0F, 0x5F, 0xFF, 0x04, 0xD7, 0xEF, 0xF0,
  0x86, 0x08, 0xEF, 0xE5, 0xFD, 0x93, 0xF6, 0x1F, 0xAF, 0xFE, 0x1F, 0xAF,
  0xEB, 0xA0, 0xF5, 0x7F, 0xF0, 0x95, 0xFB, 0xFF, 0xE1, 0x58, 0xBF, 0x17,
  0xFF, 0x56, 0x32, 0xBC, 0x53, 0xF4, 0xFD, 0x29, 0x27, 0x7D, 0x78, 0xA7,
  0x7B, 0xBF, 0x20, 0xEA, 0x5F, 0x9B, 0xFF, 0x20, 0x7E, 0x2B, 0xF9, 0xF6,
  0x22, 0xBD, 0xF8, 0xA3, 0x7D, 0xBF, 0xB1, 0x97, 0xE2, 0xBE, 0x2B, 0xFF,
  0xA5, 0x5E, 0x29, 0xDE, 0x2F, 0xC5, 0x7D, 0x32, 0xFD, 0x9A, 0xFC, 0x57,
  0xF5, 0xA5, 0x5A, 0xF2, 0x2B, 0xFD, 0x6F, 0x5E, 0xB6, 0x3F, 0xB5, 0xAE,
  0x2B, 0xE2, 0xEF, 0xD7, 0x67, 0xF6, 0x16, 0xBF, 0x7F, 0xDF, 0xC8, 0x2E,
  0xFD, 0xFB, 0xFF, 0xD0, 0xBA, 0xF7, 0xEF, 0x5F, 0x5D, 0x38, 0xAF, 0xAF,
  0x7E, 0x2B, 0xF9, 0xC5, 0x48, 0x2A, 0x2B, 0xAD, 0xF8, 0xBF, 0xF4, 0xA0,
  0xAD, 0xFB, 0xFC, 0x21, 0x97, 0x6F, 0x7E, 0xFF, 0x5F, 0xC8, 0x08, 0x6F,
  0xFF, 0x20, 0x20, 0xBF, 0xFD, 0x87, 0xAB, 0xFF, 0x87, 0xAB, 0xF5, 0x3A,
  0x22, 0x7A, 0x51, 0xAB, 0xD7, 0xAF, 0xAF, 0xF5, 0x5E, 0x29, 0xBE, 0xBE,
  0xBA, 0x6F, 0xED, 0x6F, 0xBF, 0x75, 0xC9, 0xD7, 0x05, 0x18, 0xD0, 0xAF,
  0xD8, 0x28, 0x8A, 0x7D, 0x7B, 0x79, 0xE4, 0x2D, 0x6F, 0x7F, 0x5D, 0xFF,
  0xB7, 0x7E, 0x2B, 0xE2, 0xBE, 0x2B, 0xFF, 0xC4, 0x57, 0x8A, 0x3E, 0xFF,
  0xBC, 0xF4, 0x7A, 0xF5, 0xE2, 0xFD, 0xCF, 0x0C, 0x82, 0xEB, 0x78, 0xBF,
  0x17, 0xFF, 0xB1, 0x17, 0x7E, 0xBB, 0xF7, 0xFE, 0xC1, 0x3D, 0x7A, 0xFF,
  0xD0, 0x7A, 0xBF, 0xF2, 0x05, 0x2B, 0xD7, 0xFF, 0x15, 0x7E, 0xBC, 0x57,
  0xFA, 0xF0, 0xF5, 0xFE, 0xA7, 0x58, 0x20, 0xBF, 0xC2, 0x18, 0x27, 0xDF,
  0x5F, 0xFB, 0x27, 0xEC, 0x3D, 0x5F, 0xF9, 0x09, 0xFB, 0x0F, 0xD7, 0xFF,
  0x26, 0x9A, 0x5D, 0x7A, 0xF5, 0x7D, 0x7F, 0x0D, 0x2A, 0xF5, 0xEB, 0xD7,
  0xBF, 0xA6, 0xC3, 0x97, 0xEE, 0xB8, 0x82, 0xA1, 0x50, 0xEF, 0xBC, 0x57,
  0xF0, 0x48, 0x23, 0xBF, 0x39, 0x15, 0xFF, 0x6B, 0x7D, 0xF8, 0xA3, 0xEF,
  0xFD, 0xFE, 0xE2, 0xBE, 0xFD, 0xFB, 0xFF, 0xAA, 0x2C, 0x57, 0xC5, 0x1F,
  0x14, 0x7D, 0xFA, 0xF4, 0x18, 0x8A, 0xF8, 0xA3, 0xEC, 0x7C, 0x00, 0x81,
  0x6B, 0xF7, 0xF5, 0xF2, 0xB5, 0x7E, 0xFD, 0xFB, 0xFF, 0xBF, 0xB7, 0x7E,
  0xFD, 0xFB, 0xFF, 0xE3, 0x2B, 0xDF, 0xBF, 0xFE, 0x1E, 0xAF, 0xFD, 0x13,
  0xF4, 0x1E, 0xBF, 0xFD, 0x07, 0xEF, 0xF0, 0x86, 0x16, 0xDB, 0xDF, 0xB7,
  0xF4, 0x09, 0xAB, 0xDF, 0xFF, 0x27, 0xEC, 0x9F, 0xB2, 0x7F, 0x04, 0x15,
  0xFD, 0x34, 0x4F, 0xAB, 0x2D, 0x79, 0xBF, 0x14, 0xF8, 0xDF, 0xE2, 0x9A,
  0xD7, 0xBF, 0x7F, 0x5D, 0x09, 0x23, 0x2F, 0x97, 0xFC, 0xCF, 0x04, 0xB7,
  0xE3, 0x71, 0x14, 0xBC, 0xF3, 0x57, 0xBF, 0x17, 0xE1, 0xB3, 0x58, 0xFD,
  0x89, 0xBF, 0x15, 0xF7, 0xFF, 0x91, 0x5F, 0x8A, 0xFB, 0xF7, 0xF5, 0xD4,
  0x34, 0x08, 0x2F, 0xFF, 0x22, 0xBF, 0x7E, 0x29, 0x9B, 0xEF, 0xC6, 0xE2,
  0x09, 0x73, 0xD5, 0x07, 0x2F, 0xD7, 0x80, 0x50, 0x61, 0x27, 0xED, 0xEB,
  0xEB, 0x6E, 0xFD, 0xFE, 0xEA, 0xFF, 0xF8, 0x26, 0xBF, 0x7F, 0xFC, 0x13,
  0xDF, 0xBF, 0xFE, 0x1F, 0xAF, 0xFE, 0x2E, 0x2F, 0xDF, 0xBF, 0xFE, 0x0A,
  0x2F, 0xDF, 0xF7, 0x08, 0x60, 0x86, 0xFF, 0xF8, 0x23, 0xBF, 0xEF, 0xE8,
  0x10, 0x5F, 0xFF, 0x27, 0xE8, 0x33, 0x15, 0xF1, 0x5D, 0x79, 0x7F, 0x20,
  0x66, 0x28, 0xF8, 0xA3, 0xE6, 0x45, 0x5F, 0x91, 0x5E, 0xB1, 0x47, 0x58,
  0xAF, 0x8B, 0xF7, 0xFF, 0x57, 0xE2, 0xBE, 0x28, 0xFB, 0xFB, 0xFF, 0x41,
  0x4A, 0xF1, 0x5A, 0x4A, 0xFD, 0x42, 0x8F, 0x5E, 0xB6, 0xAF, 0xDB, 0xFD,
  0x56, 0xF5, 0x7E, 0x97, 0x48, 0x4F, 0x33, 0x40, 0x47, 0x38, 0x1C, 0x33,
  0x7D, 0xDD, 0x25, 0x7E, 0xF8, 0x03, 0x0A, 0xDF, 0xAF, 0xF0, 0x0A, 0x8B,
  0xF1, 0x4F, 0xEB, 0x5E, 0xFF, 0xC8, 0x0A, 0x2E, 0xFB, 0xD5, 0xD3, 0xFE,
  0x0C, 0x6D, 0x78, 0xBF, 0x17, 0x49, 0x5D, 0x01, 0x4F, 0xF2, 0x7C, 0xD7,
  0x61, 0x78, 0xA0, 0x3A, 0xA8, 0xA0, 0x03, 0xF5, 0xD6, 0xAB, 0x11, 0x7F,
  0x8B, 0xF6, 0x9D, 0xFE, 0x01, 0x04, 0x11, 0x5A, 0x5F, 0x80, 0x31, 0x17,
  0xE2, 0x9B, 0xDC, 0x51, 0xCD, 0x92, 0xA3, 0x2F, 0x00, 0x22, 0xBF, 0x5B,
  0xA8, 0xA0, 0x06, 0xA2, 0xEF, 0x4A, 0xA0, 0x57, 0x02, 0x5B, 0x00, 0xF8,
  0xBF, 0x14, 0x0D, 0x21, 0x47, 0x13, 0xEE, 0xEC, 0xB7, 0x4A, 0xA2, 0x28,
  0x0A, 0x16, 0xD3, 0x26, 0xFC, 0x00, 0x00, 0x00, 0x01, 0x68, 0xCE, 0x01,
  0x66, 0x38, 0xF7, 0x1E, 0xE3, 0xDC, 0x7B, 0x8F, 0x71, 0xEE, 0x3D, 0xC7,
  0xBC, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x02, 0x10, 0x84, 0xF3, 0x7F,
  0xFF, 0x8F, 0x9F, 0xBF, 0x96, 0xBE, 0x58, 0x42, 0x3F, 0x2E, 0x78, 0x46,
  0x1B, 0xD5, 0xE6, 0xD4, 0xD1, 0xF8, 0x32, 0xC7, 0x5C, 0x7E, 0x3E, 0x1D,
  0xCF, 0x0C, 0xE5, 0xD4, 0x42, 0xE1, 0xAD, 0xFD, 0xE1, 0x6F, 0x05, 0x5C,
  0x1C, 0xEA, 0x08, 0xF4, 0xFE, 0x3F, 0x0F, 0x78, 0xE9, 0x23, 0xFC, 0xD8,
  0x9D, 0x4F, 0xFC, 0x33, 0xC1, 0xDE, 0xA0, 0x8F, 0xAF, 0xE3, 0xB2, 0x6A,
  0x26, 0x1D, 0x93, 0x11, 0xFF, 0xC1, 0x0E, 0x2F, 0xFD, 0x5E, 0xF0, 0x65,
  0xC7, 0xE1, 0x09, 0xF5, 0x87, 0xBC, 0x33, 0xC3, 0xE3, 0x78, 0xE5, 0xE1,
  0x95, 0x69, 0x77, 0x17, 0x72, 0xEE, 0xB9, 0x3D, 0x41, 0xF4, 0x9E, 0xEE,
  0x3E, 0xB7, 0x05, 0xBF, 0xC9, 0x1F, 0x84, 0x7C, 0x2C, 0xBD, 0x7A, 0x48,
  0x53, 0x51, 0xD8, 0x45, 0x7F, 0x9E, 0xA6, 0xC4, 0x40, 0x00,
};

/* 八个 PPS 定义的八张表，传送次序（DXVA 与探针的次序）。由 ref_tables.py 按 JM 19.0 与
   FFmpeg 的写法从码流算出，勿手工修改。 */
static const uint8_t k_frext1_4x4[8][6][16] = {
  {
    { 6, 12, 12, 19, 19, 19, 26, 26, 26, 26, 31, 31, 31, 35, 35, 39 },
    { 6, 13, 12, 19, 18, 19, 27, 26, 27, 28, 33, 31, 32, 35, 36, 39 },
    { 6, 12, 12, 19, 20, 19, 26, 26, 26, 26, 31, 32, 31, 35, 35, 40 },
    { 9, 13, 13, 18, 18, 18, 21, 21, 21, 21, 24, 24, 24, 27, 27, 30 },
    { 9, 14, 13, 17, 18, 19, 24, 23, 22, 21, 24, 25, 26, 28, 27, 30 },
    { 9, 13, 13, 18, 19, 18, 21, 21, 21, 21, 24, 25, 24, 27, 27, 31 },
  },
  {
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
  },
  {
    { 6, 12, 12, 19, 19, 19, 26, 26, 26, 26, 31, 31, 31, 35, 35, 39 },
    { 6, 12, 12, 19, 19, 19, 26, 26, 26, 26, 31, 31, 31, 35, 35, 39 },
    { 6, 12, 12, 19, 19, 19, 26, 26, 26, 26, 31, 31, 31, 35, 35, 39 },
    { 9, 13, 13, 18, 18, 18, 21, 21, 21, 21, 24, 24, 24, 27, 27, 30 },
    { 9, 13, 13, 18, 18, 18, 21, 21, 21, 21, 24, 24, 24, 27, 27, 30 },
    { 9, 13, 13, 18, 18, 18, 21, 21, 21, 21, 24, 24, 24, 27, 27, 30 },
  },
  {
    { 6, 13, 13, 20, 20, 20, 28, 28, 28, 28, 32, 32, 32, 37, 37, 42 },
    { 6, 13, 13, 20, 20, 20, 28, 28, 28, 28, 32, 32, 32, 37, 37, 42 },
    { 6, 13, 13, 20, 20, 20, 28, 28, 28, 28, 32, 32, 32, 37, 37, 42 },
    { 10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34 },
    { 10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34 },
    { 10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34 },
  },
  {
    { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255 },
    { 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1 },
    { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
  },
  {
    { 136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8 },
    { 135, 6, 133, 4, 131, 2, 129, 129, 129, 129, 129, 129, 129, 129, 129, 129 },
    { 136, 7, 135, 6, 134, 5, 133, 4, 132, 3, 131, 2, 130, 1, 129, 1 },
    { 136, 7, 135, 6, 134, 5, 133, 4, 132, 3, 131, 2, 130, 1, 129, 1 },
    { 136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8 },
    { 135, 6, 133, 4, 131, 2, 129, 129, 129, 129, 129, 129, 129, 129, 129, 129 },
  },
  {
    { 6, 12, 12, 19, 19, 19, 26, 26, 26, 26, 31, 31, 31, 35, 35, 39 },
    { 6, 12, 12, 19, 19, 19, 26, 26, 26, 26, 31, 31, 31, 35, 35, 39 },
    { 6, 12, 12, 19, 20, 19, 26, 26, 26, 26, 31, 32, 31, 35, 35, 40 },
    { 10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34 },
    { 9, 14, 13, 17, 18, 19, 24, 23, 22, 21, 24, 25, 26, 28, 27, 30 },
    { 9, 14, 13, 17, 18, 19, 24, 23, 22, 21, 24, 25, 26, 28, 27, 30 },
  },
  {
    { 6, 12, 12, 19, 19, 19, 26, 26, 26, 26, 31, 31, 31, 35, 35, 39 },
    { 6, 12, 12, 19, 19, 19, 26, 26, 26, 26, 31, 31, 31, 35, 35, 39 },
    { 6, 12, 12, 19, 19, 19, 26, 26, 26, 26, 31, 31, 31, 35, 35, 39 },
    { 10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34 },
    { 10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34 },
    { 10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34 },
  },
};
static const uint8_t k_frext1_8x8[8][2][64] = {
  {
    {
      6, 10, 10, 13, 12, 13, 16, 16, 16, 16, 19, 19,
      19, 19, 19, 24, 24, 24, 24, 24, 24, 26, 26, 26,
      26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28,
      31, 31, 31, 31, 31, 31, 31, 33, 33, 33, 33, 33,
      33, 35, 35, 35, 35, 35, 37, 37, 37, 37, 39, 39,
      39, 42, 42, 44,
    },
    {
      9, 12, 12, 14, 13, 14, 16, 16, 16, 16, 18, 18,
      18, 18, 18, 19, 19, 19, 19, 19, 19, 21, 21, 21,
      21, 21, 21, 21, 22, 22, 22, 22, 22, 22, 22, 22,
      24, 24, 24, 24, 24, 24, 24, 25, 25, 25, 25, 25,
      25, 27, 27, 27, 27, 27, 28, 28, 28, 28, 30, 30,
      30, 31, 31, 33,
    },
  },
  {
    {
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1,
    },
    {
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      1, 1, 1, 1,
    },
  },
  {
    {
      6, 10, 10, 13, 12, 13, 16, 16, 16, 16, 19, 19,
      19, 19, 19, 24, 24, 24, 24, 24, 24, 26, 26, 26,
      26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28,
      31, 31, 31, 31, 31, 31, 31, 33, 33, 33, 33, 33,
      33, 35, 35, 35, 35, 35, 37, 37, 37, 37, 39, 39,
      39, 42, 42, 44,
    },
    {
      9, 12, 12, 14, 13, 14, 16, 16, 16, 16, 18, 18,
      18, 18, 18, 19, 19, 19, 19, 19, 19, 21, 21, 21,
      21, 21, 21, 21, 22, 22, 22, 22, 22, 22, 22, 22,
      24, 24, 24, 24, 24, 24, 24, 25, 25, 25, 25, 25,
      25, 27, 27, 27, 27, 27, 28, 28, 28, 28, 30, 30,
      30, 31, 31, 33,
    },
  },
  {
    {
      6, 10, 10, 13, 11, 13, 16, 16, 16, 16, 18, 18,
      18, 18, 18, 23, 23, 23, 23, 23, 23, 25, 25, 25,
      25, 25, 25, 25, 27, 27, 27, 27, 27, 27, 27, 27,
      29, 29, 29, 29, 29, 29, 29, 31, 31, 31, 31, 31,
      31, 33, 33, 33, 33, 33, 36, 36, 36, 36, 38, 38,
      38, 40, 40, 42,
    },
    {
      9, 13, 13, 15, 13, 15, 17, 17, 17, 17, 19, 19,
      19, 19, 19, 21, 21, 21, 21, 21, 21, 22, 22, 22,
      22, 22, 22, 22, 24, 24, 24, 24, 24, 24, 24, 24,
      25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27, 27,
      27, 28, 28, 28, 28, 28, 30, 30, 30, 30, 32, 32,
      32, 33, 33, 35,
    },
  },
  {
    {
      255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1,
      255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1,
      255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1,
      255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1,
      255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1,
      255, 1, 255, 1,
    },
    {
      1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255,
      1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255,
      1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255,
      1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255,
      1, 255, 1, 255, 1, 255, 1, 255, 1, 255, 1, 255,
      1, 255, 1, 255,
    },
  },
  {
    {
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8,
    },
    {
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8, 136, 8, 136, 8, 136, 8, 136, 8,
      136, 8, 136, 8,
    },
  },
  {
    {
      6, 10, 10, 13, 11, 13, 16, 16, 16, 16, 18, 18,
      18, 18, 18, 23, 23, 23, 23, 23, 23, 25, 25, 25,
      25, 25, 25, 25, 27, 27, 27, 27, 27, 27, 27, 27,
      29, 29, 29, 29, 29, 29, 29, 31, 31, 31, 31, 31,
      31, 33, 33, 33, 33, 33, 36, 36, 36, 36, 38, 38,
      38, 40, 40, 42,
    },
    {
      9, 13, 13, 15, 13, 15, 17, 17, 17, 17, 19, 19,
      19, 19, 19, 21, 21, 21, 21, 21, 21, 22, 22, 22,
      22, 22, 22, 22, 24, 24, 24, 24, 24, 24, 24, 24,
      25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27, 27,
      27, 28, 28, 28, 28, 28, 30, 30, 30, 30, 32, 32,
      32, 33, 33, 35,
    },
  },
  {
    {
      6, 10, 10, 13, 11, 13, 16, 16, 16, 16, 18, 18,
      18, 18, 18, 23, 23, 23, 23, 23, 23, 25, 25, 25,
      25, 25, 25, 25, 27, 27, 27, 27, 27, 27, 27, 27,
      29, 29, 29, 29, 29, 29, 29, 31, 31, 31, 31, 31,
      31, 33, 33, 33, 33, 33, 36, 36, 36, 36, 38, 38,
      38, 40, 40, 42,
    },
    {
      9, 13, 13, 15, 13, 15, 17, 17, 17, 17, 19, 19,
      19, 19, 19, 21, 21, 21, 21, 21, 21, 22, 22, 22,
      22, 22, 22, 22, 24, 24, 24, 24, 24, 24, 24, 24,
      25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27, 27,
      27, 28, 28, 28, 28, 28, 30, 30, 30, 30, 32, 32,
      32, 33, 33, 35,
    },
  },
};

/*
 * FRExt1_Panasonic 的八个 PPS 定义各自用的八张缩放表。这一段在每张图像之前都重新定义
 * pps_id 0：表分别取自序列参数集、回退规则、缺省表与三种显式表。期望值由 ref_tables.py
 * 按 JM 19.0 的 parset.c 与 quant.c、FFmpeg 的 h264_ps.c 与 dxva2_h264.c 从同一份码流
 * 算出；表按传送次序（DXVA 与探针的次序），每张四乘四 16 个、八乘八 64 个。
 */
static void
TestFrext1Scaling (void)
{
  static VPH_SPS Sps;
  static VPH_PPS Pps;
  uint8_t       *Rbsp;
  size_t         Pos = 0u;
  VPH_NAL        Nal;
  uint32_t       Def = 0u;
  int            Ok = 1;

  g_why[0] = '\0';
  Rbsp = (uint8_t *)malloc (sizeof (k_frext1_ps) + 1u);
  if (Rbsp == NULL) {
    Why ("h264-frext1-pps: malloc(%u) failed", (unsigned)sizeof (k_frext1_ps));
    Expect ("h264-frext1-pps0", 0);
    return;
  }
  while (VphNextNal (k_frext1_ps, sizeof (k_frext1_ps), &Pos, &Nal) != 0) {
    uint32_t  Type = (uint32_t)(k_frext1_ps[Nal.Header] & 0x1Fu);
    size_t    RbspBytes = 0u;
    VPH_BITS  Bits;

    if (VphUnescape (k_frext1_ps + Nal.Payload, Nal.End - Nal.Payload, Rbsp,
                     sizeof (k_frext1_ps) + 1u, &RbspBytes) != VPH_OK) {
      Why ("h264-frext1-pps: NAL type %u unescape failed", (unsigned)Type);
      Ok = 0;
      break;
    }
    VphBitsInit (&Bits, Rbsp, RbspBytes);
    if (Type == 7u) {
      if (VphParseSps (&Bits, &Sps) != VPH_OK) {
        Why ("h264-frext1-pps: SPS parse returned %d at bit %u", Bits.Err, (unsigned)Bits.BitPos);
        Ok = 0;
        break;
      }
      continue;
    }
    if (Type != 8u) {
      continue;
    }
    if (Def >= 8u) {
      Why ("h264-frext1-pps: more than 8 PPS definitions");
      Ok = 0;
      break;
    }
    memset (&Pps, 0, sizeof (Pps));
    if (VphParsePps (&Bits, &Sps, &Pps) != VPH_OK) {
      Why ("h264-frext1-pps%u: PPS parse returned %d at bit %u", (unsigned)Def, Bits.Err,
           (unsigned)Bits.BitPos);
      Ok = 0;
      break;
    }
    {
      char     Name[64];
      uint32_t I;
      uint32_t J;
      int      Same = 1;

      for (I = 0u; (Same != 0) && (I < 6u); I++) {
        for (J = 0u; J < 16u; J++) {
          if (Pps.ScalingList4x4[I][J] != k_frext1_4x4[Def][I][J]) {
            Why ("h264-frext1-pps%u: 4x4[%u][%u] is %u, expected %u", (unsigned)Def,
                 (unsigned)I, (unsigned)J, (unsigned)Pps.ScalingList4x4[I][J],
                 (unsigned)k_frext1_4x4[Def][I][J]);
            Same = 0;
            break;
          }
        }
      }
      for (I = 0u; (Same != 0) && (I < 2u); I++) {
        for (J = 0u; J < 64u; J++) {
          if (Pps.ScalingList8x8[I][J] != k_frext1_8x8[Def][I][J]) {
            Why ("h264-frext1-pps%u: 8x8[%u][%u] is %u, expected %u", (unsigned)Def,
                 (unsigned)I, (unsigned)J, (unsigned)Pps.ScalingList8x8[I][J],
                 (unsigned)k_frext1_8x8[Def][I][J]);
            Same = 0;
            break;
          }
        }
      }
      snprintf (Name, sizeof (Name), "h264-frext1-pps%u", (unsigned)Def);
      Expect (Name, Same);
      Ok = Ok && Same;
    }
    Def++;
  }
  free (Rbsp);
  if ((Ok != 0) && (Def != 8u)) {
    Why ("h264-frext1-pps: %u PPS definition(s), expected 8", (unsigned)Def);
    Expect ("h264-frext1-pps-count", 0);
  }
}

/*
 * 同一 pps_id 的再次定义：分帧存下的参数集表按 id 一项，后一次定义覆盖前一次，因此每张
 * 图像必须留下它当时的取值。混流用真实的参数集与真实的片：第一个 PPS 没有图像级表（用
 * 序列级表），第二个 PPS 的八张表全是 1。不保留时两张图像都会读到最后一次定义（全 1）。
 */
static void
TestFrext1ParamRetain (void)
{
  static VCS_H264_PARAMS Params;
  static VCF_H264_COLLECT K;
  uint8_t       *Rbsp;
  VCS_ERR        Err;
  uint32_t       Pictures = 0u;
  int            Rc;
  int            Ok = 1;

  g_why[0] = '\0';
  memset (&K, 0, sizeof (K));
  VcsH264ParamsClear (&Params);
  Rbsp = (uint8_t *)malloc (sizeof (k_frext1_mix) + 1u);
  if (Rbsp == NULL) {
    Why ("h264-frext1-param-retain: malloc(%u) failed", (unsigned)sizeof (k_frext1_mix));
    Expect ("h264-frext1-param-retain", 0);
    return;
  }
  VcsErrClear (&Err);
  Rc = VcsH264Split (k_frext1_mix, sizeof (k_frext1_mix), &Params, Rbsp, sizeof (k_frext1_mix) + 1u,
                     VcfH264OnPicture, &K, &Pictures, &Err);
  free (Rbsp);
  if (Rc != VCS_OK) {
    Why ("h264-frext1-param-retain: split returned %d at %s=%u", Rc,
         (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
    Ok = 0;
  }
  Ok = Ok && ExpectU32 ("h264-frext1-param-retain pictures", K.Count, 2u);
  if ((Ok != 0) && (K.Count == 2u)) {
    const VPH_PPS *First  = (const VPH_PPS *)K.Pic[0].Pic.Pps;
    const VPH_PPS *Second = (const VPH_PPS *)K.Pic[1].Pic.Pps;
    uint32_t       I;
    uint32_t       J;

    Ok = Ok && ExpectU32 ("h264-frext1-param-retain first pps flag",
                          First->PicScalingMatrixPresentFlag, 0u);
    Ok = Ok && ExpectU32 ("h264-frext1-param-retain second pps flag",
                          Second->PicScalingMatrixPresentFlag, 1u);
    Ok = Ok && ExpectU32 ("h264-frext1-param-retain separate copies",
                          (uint32_t)(First != Second), 1u);
    /* 第一张的 4x4 第 1 张（Intra Cb）是序列级表，第二张的八张表全是 1。 */
    for (I = 0u; (Ok != 0) && (I < 6u); I++) {
      for (J = 0u; J < 16u; J++) {
        if (First->ScalingList4x4[I][J] != k_frext1_4x4[0][I][J]) {
          Why ("h264-frext1-param-retain: first picture 4x4[%u][%u] is %u, expected %u",
               (unsigned)I, (unsigned)J, (unsigned)First->ScalingList4x4[I][J],
               (unsigned)k_frext1_4x4[0][I][J]);
          Ok = 0;
          break;
        }
      }
    }
    for (I = 0u; (Ok != 0) && (I < 6u); I++) {
      for (J = 0u; J < 16u; J++) {
        if (Second->ScalingList4x4[I][J] != 1u) {
          Why ("h264-frext1-param-retain: second picture 4x4[%u][%u] is %u, expected 1",
               (unsigned)I, (unsigned)J, (unsigned)Second->ScalingList4x4[I][J]);
          Ok = 0;
          break;
        }
      }
    }
    for (I = 0u; (Ok != 0) && (I < 2u); I++) {
      for (J = 0u; J < 64u; J++) {
        if (Second->ScalingList8x8[I][J] != 1u) {
          Why ("h264-frext1-param-retain: second picture 8x8[%u][%u] is %u, expected 1",
               (unsigned)I, (unsigned)J, (unsigned)Second->ScalingList8x8[I][J]);
          Ok = 0;
          break;
        }
      }
    }
  }
  free (K.Pic);
  free (K.Slices);
  Expect ("h264-frext1-param-retain", Ok);
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunConfSeq (void)
{
  TestConfOrderHevc ();
  TestConfOrderHevcSteps ();
  TestConfOrderH264 ();
  TestConfOrderH264C4 ();
  TestConfSplitH264Vectors ();
  TestConfSplitHevcVectors ();
  TestConfHevcParamTable ();
  TestFrext1Scaling ();
  TestFrext1ParamRetain ();
}
