/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_confbuild.c：一致性建段组：结果分类、CONF/CONF-SCAN 行文、内置向量经建段、H.265 真实输入、POC 规则、裁剪与附录 C.4
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunConfBuild 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * 一致性码流的建段与结果分类（vdecprobe_conffile.h）覆盖六个分类入口（H.264、H.265、VP9、AV1
 * 的库与两个解析器，输入取真实码流会回的原因码）、CONF 与 CONF-SCAN 两种行的逐字节行文
 * （pass、unsupported、ok、error，缺项写 -），以及 H.264、H.265、VP9 三段内置向量按文件
 * 建段后的帧数、输出次序与段名。另有 H.265 一致性码流真实输入、POC 两条规则、HEVC 重排序列
 * 配表面池、裁剪与附录 C.4 建段用例。跨分片使用的 ConfWriteTemp 原型放在 vdecprobe_test_priv.h。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_vectors.h"
#include "vdecprobe_hevc_vectors.h"
#include "vdecprobe_confwin_vectors.h"
#include "vdecprobe_test_conf_priv.h"

/* ---- 一致性码流：结果分类、两种输出行与内置向量经建段 ---------------------------------------------------------- */

/*
 * 结果分类表（写进 docs/video/testing/conformance/reference.md，代码是 vdecprobe_conffile.h 里的那几个函数）。输入取各库与
 * 两个解析器在真实码流上真正会回的原因码：
 *   - H.264 库的 4 是 CHROMA：Hi422FR1_SONY_A 的 profile 122 是 4:2:2，库在第一帧之前就拒；19 是
 *     STREAM_EXTRA（片表覆盖的范围之外还有片），表里没有它，按"其余"记 fail。
 *   - H.265 的宽 8440 是 PICSIZE_B_Bossen_1（8440x1056）的宽、PICSIZE_A_Bossen_1（1056x8440）的高；
 *     布局层回 REJ_SIZE_MAX（字段 "width" 或 "height"、取值 8440），入口转成 LAYOUT。
 *   - AV1 的单色取 av1-1-b8-24-monochrome：库回 CHROMA（字段 "mono_chrome"）。
 *   - VPH_ERR_MMCO 由 VcsFromH264 记 STATE、归 error（分帧改用新入口之后不再得出这个码，留着这一条
 *     是为了证明旧码不会被误判成 parser）；VPH_ERR_GAP 换算成 VCS_ERR_GAP，同样归 error。
 *     sps_range_extension_flag 由解析器以 HPHE_ERR_UNSUPPORTED 写出字段名，归 unsupported。
 */
static void
TestConfClassify (void)
{
  int Ok = 1;

  g_why[0] = '\0';
  Ok = Ok && ExpectU32 ("classify h264 chroma", VcfClassifyH264Lib (VCF_H264_LIB_CHROMA), VCF_UNSUPPORTED);
  Ok = Ok && ExpectU32 ("classify h264 stream extra", VcfClassifyH264Lib (19u), VCF_FAIL);
  Ok = Ok && ExpectU32 ("classify hevc width 8440",
                        VcfClassifyHevcLib (VCF_HEVC_LIB_LAYOUT, VCF_HEVC_LAYOUT_SIZE_MAX), VCF_UNSUPPORTED);
  Ok = Ok && ExpectU32 ("classify av1 monochrome", VcfClassifyAv1Lib (VCF_AV1_LIB_CHROMA, 0u),
                        VCF_UNSUPPORTED);
  Ok = Ok && ExpectU32 ("classify h264 mmco",
                        VcfClassifyH264Parse (VcsFromH264 (VPH_ERR_MMCO), "slice_header"), VCF_ERROR);
  Ok = Ok && ExpectU32 ("classify h264 gap",
                        VcfClassifyH264Parse (VcsFromH264 (VPH_ERR_GAP), "frame_num"), VCF_ERROR);
  Ok = Ok && ExpectU32 ("classify h264 sp slice",
                        VcfClassifyH264Parse (VCS_ERR_UNSUPPORTED, "slice_type"), VCF_UNSUPPORTED);
  Ok = Ok && ExpectU32 ("classify h264 slice groups",
                        VcfClassifyH264Parse (VCS_ERR_UNSUPPORTED, "slice_header"), VCF_UNSUPPORTED);
  Ok = Ok && ExpectU32 ("classify h264 dpb state",
                        VcfClassifyH264Decode (VPH_ERR_STATE, NULL, NULL), VCF_ERROR);
  Ok = Ok && ExpectU32 ("classify hevc sps range extension",
                        VcfClassifyHevcParse (VcsFromHevc (HPHE_ERR_UNSUPPORTED), "sps_range_extension_flag"),
                        VCF_UNSUPPORTED);
  Expect ("conf-classify", Ok);
}

/* 两个写出函数仅向 stdout 写入。核对行文时将 stdout 临时接到一个临时文件（tmpfile），写完读回，
   核到的即是探针实际打印的字节，不是另写一份格式串；结束时将 stdout 接回保存的句柄。 */
static FILE *g_conf_capture;      /* 捕获用的临时文件；NULL 表示 stdout 没有被接管 */
static int   g_conf_saved = -1;   /* 原 stdout 句柄的副本，_dup 得来 */

static int
ConfCaptureStart (void)
{
  fflush (stdout);
  g_conf_saved   = _dup (_fileno (stdout));
  g_conf_capture = tmpfile ();
  if ((g_conf_saved < 0) || (g_conf_capture == NULL)) {
    if (g_conf_saved >= 0) {
      _close (g_conf_saved);
      g_conf_saved = -1;
    }
    if (g_conf_capture != NULL) {
      fclose (g_conf_capture);
      g_conf_capture = NULL;
    }
    Why ("stdout could not be captured (tmpfile or _dup failed)");
    return 0;
  }
  if (_dup2 (_fileno (g_conf_capture), _fileno (stdout)) < 0) {
    _close (g_conf_saved);
    g_conf_saved = -1;
    fclose (g_conf_capture);
    g_conf_capture = NULL;
    Why ("stdout could not be redirected to the capture file");
    return 0;
  }
  return 1;
}

static int
ConfCaptureEnd (char *Text, size_t Cap)
{
  size_t Got;

  fflush (stdout);
  if ((g_conf_saved < 0) || (g_conf_capture == NULL)) {
    return 0;
  }
  if (_dup2 (g_conf_saved, _fileno (stdout)) < 0) {
    Why ("stdout could not be restored");
    return 0;
  }
  _close (g_conf_saved);
  g_conf_saved = -1;
  Text[0] = '\0';
  if (fseek (g_conf_capture, 0, SEEK_SET) != 0) {
    fclose (g_conf_capture);
    g_conf_capture = NULL;
    Why ("the capture file could not be rewound");
    return 0;
  }
  Got = fread (Text, 1u, Cap - 1u, g_conf_capture);
  Text[Got] = '\0';
  fclose (g_conf_capture);
  g_conf_capture = NULL;
  return 1;
}

/* 写一行 CONF 并与 Want 逐字节比。 */
static int
ConfCheckConf (const char *Name, const VCF_CONF *C, const char *Want)
{
  char Text[1024];

  if (ConfCaptureStart () == 0) {
    return 0;
  }
  VcfWriteConf (C);
  if (ConfCaptureEnd (Text, sizeof (Text)) == 0) {
    return 0;
  }
  return ExpectAv1Str (Name, Text, Want);
}

/* 写一行 CONF-SCAN 并与 Want 逐字节比。 */
static int
ConfCheckScan (const char *Name, const VCF_SCAN_LINE *L, const char *Want)
{
  char Text[1024];

  if (ConfCaptureStart () == 0) {
    return 0;
  }
  VcfWriteScanLine (L);
  if (ConfCaptureEnd (Text, sizeof (Text)) == 0) {
    return 0;
  }
  return ExpectAv1Str (Name, Text, Want);
}

/*
 * 两种行的格式（两种结果分类）：一组 pass（48/48，整段算得与期望是同一个值）、一组 unsupported
 * （帧数与期望写 0 与 -，整段两值都缺，原因带字段与取值），CONF-SCAN 另核 ok 与 error 两种、以及
 * 尺寸与位深未知时写 -。
 */
static void
TestConfLines (void)
{
  VCF_CONF      C;
  VCF_SCAN_LINE L;
  int           Ok = 1;

  g_why[0] = '\0';
  memset (&C, 0, sizeof (C));
  C.Name        = "vp9-conf-size-66x66";
  C.Codec       = VCF_CODEC_VP9;
  C.Result      = VCF_PASS;
  C.Frames      = 48u;
  C.HasExpected = 1;
  C.Expected    = 48u;
  C.FirstBad    = VCF_NO_INDEX;
  C.Md5         = "5cedc2c9a2db2746c56e5a25bbd75673";
  C.ExpectedMd5 = "5cedc2c9a2db2746c56e5a25bbd75673";
  Ok = Ok && ConfCheckConf ("conf-line-pass", &C,
                            "CONF vp9-conf-size-66x66 codec=vp9 result=pass frames=48/48 first_bad=- "
                            "md5=5cedc2c9a2db2746c56e5a25bbd75673/5cedc2c9a2db2746c56e5a25bbd75673 "
                            "reason=-\n");

  memset (&C, 0, sizeof (C));
  C.Name        = "PICSIZE_B_Bossen_1";
  C.Codec       = VCF_CODEC_HEVC;
  C.Result      = VCF_UNSUPPORTED;
  C.Frames      = 0u;
  C.HasExpected = 0;
  C.FirstBad    = VCF_NO_INDEX;
  C.Md5         = NULL;
  C.ExpectedMd5 = NULL;
  C.Reason      = "pic_width_in_luma_samples=8440";
  Ok = Ok && ConfCheckConf ("conf-line-unsupported", &C,
                            "CONF PICSIZE_B_Bossen_1 codec=hevc result=unsupported frames=0/- first_bad=- "
                            "md5=-/- reason=pic_width_in_luma_samples=8440\n");

  memset (&L, 0, sizeof (L));
  L.Name     = "WPP_A_ericsson_MAIN_2";
  L.Codec    = VCF_CODEC_HEVC;
  L.Result   = VCF_PASS;
  L.Width    = 416u;
  L.Height   = 240u;
  L.BitDepth = 8u;
  L.Segments = 1u;
  L.Decode   = 48u;
  L.Output   = 48u;
  Ok = Ok && ConfCheckScan ("conf-scan-ok", &L,
                            "CONF-SCAN WPP_A_ericsson_MAIN_2 codec=hevc result=ok size=416x240 bitdepth=8 "
                            "segments=1 decode=48 output=48 reason=-\n");

  memset (&L, 0, sizeof (L));
  L.Name     = "unreadable";
  L.Codec    = VCF_CODEC_AV1;
  L.Result   = VCF_ERROR;
  L.Width    = 0u;
  L.Height   = 0u;
  L.BitDepth = 0u;
  L.Segments = 0u;
  L.Decode   = 0u;
  L.Output   = 0u;
  L.Reason   = "cannot open F:\\streams\\unreadable.ivf";
  Ok = Ok && ConfCheckScan ("conf-scan-error", &L,
                            "CONF-SCAN unreadable codec=av1 result=error size=- bitdepth=- segments=0 "
                            "decode=0 output=0 reason=cannot open F:\\streams\\unreadable.ivf\n");
  Expect ("conf-lines", Ok);
}

/* 把一段缓冲按给定文件名写进 %TEMP%（没有 TEMP 时写当前目录），供建段函数按"文件"读入。 */
int
ConfWriteTemp (const char *Name, const uint8_t *Data, size_t Bytes, char *Path, size_t Cap)
{
  const char *Dir = getenv ("TEMP");
  FILE       *Fp;

  if ((Dir == NULL) || (Dir[0] == '\0')) {
    Dir = ".";
  }
  snprintf (Path, Cap, "%s\\%s", Dir, Name);
  Fp = fopen (Path, "wb");
  if (Fp == NULL) {
    Why ("cannot create %s", Path);
    return 0;
  }
  if (fwrite (Data, 1u, Bytes, Fp) != Bytes) {
    fclose (Fp);
    remove (Path);
    Why ("writing %u byte(s) to %s failed", (unsigned)Bytes, Path);
    return 0;
  }
  fclose (Fp);
  return 1;
}

/* H.264 的第一段（baseline，320x240、3 帧）：向量头的字节写成文件后建段，帧数、输出次序与段名
   与向量头相同。 */
static int
ConfBuildH264Vector (void)
{
  const VDV_SEGMENT *V = &k_vdv_segments[0];
  VCF_H264_SEG       Seg;
  char               Path[512];
  char               BuildWhy[512];
  uint32_t           Rc;
  uint32_t           I;
  int                Ok = 1;

  memset (&Seg, 0, sizeof (Seg));
  memset (BuildWhy, 0, sizeof (BuildWhy));
  if (ConfWriteTemp ("baseline.h264", V->Data, V->Bytes, Path, sizeof (Path)) == 0) {
    return 0;
  }
  Rc = VcfBuildH264 (Path, &Seg, BuildWhy, sizeof (BuildWhy));
  remove (Path);
  if (Rc != VCF_PASS) {
    Why ("%s: build returned %u (%s)", V->Name, (unsigned)Rc, BuildWhy);
    VcfH264Free (&Seg);
    return 0;
  }
  Ok = Ok && ExpectAv1Str ("build h264 name", Seg.C.Name, V->Name);
  Ok = Ok && ExpectU32 ("build h264 frames", Seg.C.FrameCount, V->FrameCount);
  Ok = Ok && ExpectU32 ("build h264 outputs", Seg.C.OutputCount, V->FrameCount);
  for (I = 0u; (Ok != 0) && (I < V->FrameCount); I++) {
    if ((I >= Seg.C.OutputCount) || (Seg.Output[I] != V->Frames[I].DecodeIndex)) {
      Why ("%s: output %u is picture %u, expected %u", V->Name, (unsigned)I,
           (unsigned)((I < Seg.C.OutputCount) ? Seg.Output[I] : VCF_NO_INDEX),
           (unsigned)V->Frames[I].DecodeIndex);
      Ok = 0;
    }
  }
  VcfH264Free (&Seg);
  return Ok;
}

/* H.265 的第一段（hevc-main-320x240，8 帧）：Params 之后接各帧的 Data 拼成一段 Annex B 码流写成
   文件；建段后的帧数、输出次序与段名与向量头相同。 */
static int
ConfBuildHevcVector (void)
{
  const VDVH_SEGMENT *V = &k_vdvh_segments[0];
  VCF_HEVC_SEG        Seg;
  uint8_t            *Stream;
  size_t              Total = V->ParamsBytes;
  size_t              Pos;
  char                Path[512];
  char                BuildWhy[512];
  uint32_t            Rc;
  uint32_t            I;
  int                 Ok = 1;

  memset (&Seg, 0, sizeof (Seg));
  memset (BuildWhy, 0, sizeof (BuildWhy));
  for (I = 0u; I < V->FrameCount; I++) {
    Total += V->Frames[I].Bytes;
  }
  Stream = (uint8_t *)malloc (Total);
  if (Stream == NULL) {
    Why ("%s: malloc(%u) failed", V->Name, (unsigned)Total);
    return 0;
  }
  memcpy (Stream, V->Params, V->ParamsBytes);
  Pos = V->ParamsBytes;
  for (I = 0u; I < V->FrameCount; I++) {
    memcpy (Stream + Pos, V->Frames[I].Data, V->Frames[I].Bytes);
    Pos += V->Frames[I].Bytes;
  }
  Rc = ConfWriteTemp ("hevc-main-320x240.hevc", Stream, Total, Path, sizeof (Path));
  free (Stream);
  if (Rc == 0) {
    return 0;
  }
  Rc = VcfBuildHevc (Path, &Seg, BuildWhy, sizeof (BuildWhy));
  remove (Path);
  if (Rc != VCF_PASS) {
    Why ("%s: build returned %u (%s)", V->Name, (unsigned)Rc, BuildWhy);
    VcfHevcFree (&Seg);
    return 0;
  }
  Ok = Ok && ExpectAv1Str ("build hevc name", Seg.C.Name, V->Name);
  Ok = Ok && ExpectU32 ("build hevc frames", Seg.C.FrameCount, V->FrameCount);
  Ok = Ok && ExpectU32 ("build hevc outputs", Seg.C.OutputCount, V->DisplayCount);
  for (I = 0u; (Ok != 0) && (I < V->DisplayCount); I++) {
    if ((I >= Seg.C.OutputCount) || (Seg.Output[I] != V->Display[I])) {
      Why ("%s: output %u is picture %u, expected %u", V->Name, (unsigned)I,
           (unsigned)((I < Seg.C.OutputCount) ? Seg.Output[I] : VCF_NO_INDEX),
           (unsigned)V->Display[I]);
      Ok = 0;
    }
  }
  VcfHevcFree (&Seg);
  return Ok;
}

/*
 * 把一段参数集字节里的 NAL 原样接到 Out 的 Pos 处：Type 为 0 时接全部，否则只接这一类型。
 * 返回 0 表示放不下。参数集字节取自向量头，是本机硬件编码器出的真实 NAL。
 */
static int
ConfAppendParamNals (uint8_t *Out, size_t Cap, size_t *Pos, const uint8_t *Params, size_t Bytes,
                     uint32_t Type)
{
  size_t At = 0u;
  size_t Start;

  while (HpheFindStartCode (Params, Bytes, At, &Start) != 0) {
    size_t   End = Bytes;
    size_t   Probe;
    uint32_t Got;

    if (HpheFindStartCode (Params, Bytes, Start + 3u, &Probe) != 0) {
      End = Probe;
    }
    At   = End;
    Got  = (uint32_t)(Params[Start + ((Params[Start + 2u] == 1u) ? 3u : 4u)] >> 1u) & 0x3Fu;
    if ((Type != 0u) && (Got != Type)) {
      continue;
    }
    if (((*Pos) + (End - Start)) > Cap) {
      return 0;
    }
    memcpy (Out + *Pos, Params + Start, End - Start);
    *Pos += End - Start;
  }
  return 1;
}

/* 把一段 NAL（含起始码）原样接到 Out 的 Pos 处。返回 0 表示放不下。 */
static int
ConfAppendNal (uint8_t *Out, size_t Cap, size_t *Pos, const uint8_t *Data, size_t Bytes)
{
  if (((*Pos) + Bytes) > Cap) {
    return 0;
  }
  memcpy (Out + *Pos, Data, Bytes);
  *Pos += Bytes;
  return 1;
}

/* 把一段缓冲写成文件，按 HEVC 建段；返回 VcfBuildHevc 的结论，失败原因写进 Why。 */
static uint32_t
ConfBuildHevcBytes (const char *Name, const uint8_t *Data, size_t Bytes, VCF_HEVC_SEG *Seg,
                    char *Why, size_t Cap)
{
  char Path[512];
  uint32_t Rc;

  memset (Seg, 0, sizeof (*Seg));
  Why[0] = '\0';
  if (ConfWriteTemp (Name, Data, Bytes, Path, sizeof (Path)) == 0) {
    return VCF_ERROR;
  }
  Rc = VcfBuildHevc (Path, Seg, Why, Cap);
  remove (Path);
  return Rc;
}

/*
 * H.265 中途重定义参数集：每张图像按它激活时的 SPS、PPS 建段。码流由向量头里两段的真实参数集
 * 与真实片段拼接（默认 320x240 与 1280x720 两段各由硬件编码器出码）：
 *   - 同一个 pps_id 0 先定义 320x240 段的 PPS，再定义 1280x720 段的 PPS（init_qp_minus26 由 0
 *     变为 -7），两张图像用同一个真实 IDR 片段；
 *   - 同上，但第二次定义是同一段 PPS 的原样重复（逐字节相同）；
 *   - SPS 0 的再次定义换成 1280x720 段的 SPS（宽高与 CTB 都变），两张图像各用自己那一段的参数集
 *     与片段。
 */
static void
TestConfHevcParamVersions (void)
{
  const VDVH_SEGMENT *Main   = &k_vdvh_segments[0];
  const VDVH_SEGMENT *Big    = &k_vdvh_segments[1];
  static uint8_t      Stream[8192];
  VCF_HEVC_SEG        Seg;
  char                BuildWhy[512];
  size_t              Pos;
  uint32_t            Rc;
  uint32_t            I;
  int                 CaseOk;
  int                 Ok = 1;

  g_why[0] = '\0';

  /* 一、同一 pps_id 0 的两次定义：第一张用 A（qp 0），第二张用 B（qp -7）。 */
  Pos    = 0u;
  CaseOk = 1;
  CaseOk = CaseOk && ConfAppendParamNals (Stream, sizeof (Stream), &Pos, Main->Params,
                                          Main->ParamsBytes, 0u);
  CaseOk = CaseOk && ConfAppendNal (Stream, sizeof (Stream), &Pos, Main->Frames[0].Data,
                                    Main->Frames[0].Bytes);
  CaseOk = CaseOk && ConfAppendParamNals (Stream, sizeof (Stream), &Pos, Big->Params,
                                          Big->ParamsBytes, 34u);
  CaseOk = CaseOk && ConfAppendNal (Stream, sizeof (Stream), &Pos, Main->Frames[0].Data,
                                    Main->Frames[0].Bytes);
  if (CaseOk == 0) {
    Why ("conf-hevc-param-pps: the stream does not fit in %u byte(s)", (unsigned)sizeof (Stream));
  } else {
    Rc = ConfBuildHevcBytes ("hevc-param-pps.hevc", Stream, Pos, &Seg, BuildWhy, sizeof (BuildWhy));
    if (Rc != VCF_PASS) {
      Why ("conf-hevc-param-pps: build returned %u (%s)", (unsigned)Rc, BuildWhy);
      CaseOk = 0;
    } else {
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-pps pictures", Seg.C.FrameCount, 2u);
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-pps pps versions", Seg.PpsDefCount, 2u);
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-pps sps versions", Seg.SpsDefCount, 1u);
      if ((CaseOk != 0) && (Seg.C.FrameCount == 2u)) {
        const HPHE_PPS *First  = (const HPHE_PPS *)Seg.Pic[0].Pic.Pps;
        const HPHE_PPS *Second = (const HPHE_PPS *)Seg.Pic[1].Pic.Pps;

        CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-pps first qp",
                                     (uint32_t)(First->InitQpMinus26 + 26), 26u);
        CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-pps second qp",
                                     (uint32_t)(Second->InitQpMinus26 + 26), 19u);
        CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-pps separate copies",
                                     (uint32_t)(First != Second), 1u);
      }
    }
    VcfHevcFree (&Seg);
  }
  Expect ("conf-hevc-param-pps", CaseOk);
  Ok = Ok && CaseOk;

  /* 二、第二次定义与 A 逐字节相同（同一段的 PPS 原样再定义一次）：只留一份。 */
  Pos    = 0u;
  CaseOk = 1;
  CaseOk = CaseOk && ConfAppendParamNals (Stream, sizeof (Stream), &Pos, Main->Params,
                                          Main->ParamsBytes, 0u);
  CaseOk = CaseOk && ConfAppendNal (Stream, sizeof (Stream), &Pos, Main->Frames[0].Data,
                                    Main->Frames[0].Bytes);
  CaseOk = CaseOk && ConfAppendParamNals (Stream, sizeof (Stream), &Pos, Main->Params,
                                          Main->ParamsBytes, 34u);
  CaseOk = CaseOk && ConfAppendNal (Stream, sizeof (Stream), &Pos, Main->Frames[0].Data,
                                    Main->Frames[0].Bytes);
  if (CaseOk == 0) {
    Why ("conf-hevc-param-same: the stream does not fit in %u byte(s)", (unsigned)sizeof (Stream));
  } else {
    Rc = ConfBuildHevcBytes ("hevc-param-same.hevc", Stream, Pos, &Seg, BuildWhy, sizeof (BuildWhy));
    if (Rc != VCF_PASS) {
      Why ("conf-hevc-param-same: build returned %u (%s)", (unsigned)Rc, BuildWhy);
      CaseOk = 0;
    } else {
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-same pictures", Seg.C.FrameCount, 2u);
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-same pps versions", Seg.PpsDefCount, 1u);
      if ((CaseOk != 0) && (Seg.C.FrameCount == 2u)) {
        CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-same shared",
                                     (uint32_t)(Seg.Pic[0].Pic.Pps == Seg.Pic[1].Pic.Pps), 1u);
      }
    }
    VcfHevcFree (&Seg);
  }
  Expect ("conf-hevc-param-same", CaseOk);
  Ok = Ok && CaseOk;

  /* 三、SPS 0 的再次定义换成 1280x720：两张图像各按自己的 SPS 建段。 */
  Pos    = 0u;
  CaseOk = 1;
  CaseOk = CaseOk && ConfAppendParamNals (Stream, sizeof (Stream), &Pos, Main->Params,
                                          Main->ParamsBytes, 0u);
  CaseOk = CaseOk && ConfAppendNal (Stream, sizeof (Stream), &Pos, Main->Frames[0].Data,
                                    Main->Frames[0].Bytes);
  CaseOk = CaseOk && ConfAppendParamNals (Stream, sizeof (Stream), &Pos, Big->Params,
                                          Big->ParamsBytes, 0u);
  CaseOk = CaseOk && ConfAppendNal (Stream, sizeof (Stream), &Pos, Big->Frames[0].Data,
                                    Big->Frames[0].Bytes);
  if (CaseOk == 0) {
    Why ("conf-hevc-param-sps: the stream does not fit in %u byte(s)", (unsigned)sizeof (Stream));
  } else {
    Rc = ConfBuildHevcBytes ("hevc-param-sps.hevc", Stream, Pos, &Seg, BuildWhy, sizeof (BuildWhy));
    if (Rc != VCF_PASS) {
      Why ("conf-hevc-param-sps: build returned %u (%s)", (unsigned)Rc, BuildWhy);
      CaseOk = 0;
    } else {
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-sps pictures", Seg.C.FrameCount, 2u);
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-sps sps versions", Seg.SpsDefCount, 2u);
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-sps subsegments", Seg.C.SubSegments, 2u);
      if ((CaseOk != 0) && (Seg.C.FrameCount == 2u)) {
        const HPHE_SPS *First  = (const HPHE_SPS *)Seg.Pic[0].Pic.Sps;
        const HPHE_SPS *Second = (const HPHE_SPS *)Seg.Pic[1].Pic.Sps;

        CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-sps first width", First->Width, 320u);
        CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-sps second width", Second->Width, 1280u);
        CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-sps separate copies",
                                     (uint32_t)(First != Second), 1u);
      }
    }
    VcfHevcFree (&Seg);
  }
  Expect ("conf-hevc-param-sps", CaseOk);
  Ok = Ok && CaseOk;

  /* 四、不重定义的入库段（-dump 用的第一段）：一个 SPS、一个 PPS，八张图像共用同一份。 */
  Pos    = 0u;
  CaseOk = 1;
  CaseOk = CaseOk && ConfAppendParamNals (Stream, sizeof (Stream), &Pos, Main->Params,
                                          Main->ParamsBytes, 0u);
  for (I = 0u; (CaseOk != 0) && (I < Main->FrameCount); I++) {
    CaseOk = CaseOk && ConfAppendNal (Stream, sizeof (Stream), &Pos, Main->Frames[I].Data,
                                      Main->Frames[I].Bytes);
  }
  if (CaseOk == 0) {
    Why ("conf-hevc-param-single: the stream does not fit in %u byte(s)", (unsigned)sizeof (Stream));
  } else {
    Rc = ConfBuildHevcBytes ("hevc-param-single.hevc", Stream, Pos, &Seg, BuildWhy, sizeof (BuildWhy));
    if (Rc != VCF_PASS) {
      Why ("conf-hevc-param-single: build returned %u (%s)", (unsigned)Rc, BuildWhy);
      CaseOk = 0;
    } else {
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-single frames", Seg.C.FrameCount,
                                    Main->FrameCount);
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-single sps versions", Seg.SpsDefCount, 1u);
      CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-single pps versions", Seg.PpsDefCount, 1u);
      if ((CaseOk != 0) && (Seg.C.FrameCount == Main->FrameCount)) {
        CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-single shared sps",
                                     (uint32_t)(Seg.Pic[0].Pic.Sps == Seg.Pic[Main->FrameCount - 1u].Pic.Sps),
                                     1u);
        CaseOk = CaseOk && ExpectU32 ("conf-hevc-param-single shared pps",
                                     (uint32_t)(Seg.Pic[0].Pic.Pps == Seg.Pic[Main->FrameCount - 1u].Pic.Pps),
                                     1u);
      }
    }
    VcfHevcFree (&Seg);
  }
  Expect ("conf-hevc-param-single", CaseOk);
  Ok = Ok && CaseOk;

  Expect ("conf-hevc-param-versions", Ok);
}

/* VP9 的 vp9-conf-size-66x66（11 帧、10 个显示帧）：向量头存的是各帧字节，按 IVF（fourcc VP90）
   包成文件再建段。段里的帧数、每帧的显示序号与 show_existing 标志与向量头相同，隐藏帧 1 个、
   显示帧 10 个。 */
static int
ConfBuildVp9Vector (void)
{
  const VDV_VP9_SEGMENT *V = NULL;
  VCF_VP9_SEG            Seg;
  uint8_t               *Ivf;
  size_t                 Cap;
  size_t                 Bytes;
  size_t                 Pos;
  uint32_t               Hidden = 0u;
  uint32_t               Shown = 0u;
  uint32_t               S;
  uint32_t               I;
  uint32_t               Rc;
  char                   Path[512];
  char                   BuildWhy[512];
  int                    Ok = 1;

  for (S = 0u; S < VDV_VP9_SEGMENT_COUNT; S++) {
    if (strcmp (k_vdv_vp9_segments[S].Name, "vp9-conf-size-66x66") == 0) {
      V = &k_vdv_vp9_segments[S];
      break;
    }
  }
  if (V == NULL) {
    Why ("vp9-conf-size-66x66 is not in vdecprobe_vp9_vectors.h");
    return 0;
  }
  memset (&Seg, 0, sizeof (Seg));
  memset (BuildWhy, 0, sizeof (BuildWhy));
  Cap = 32u;
  for (I = 0u; I < V->FrameCount; I++) {
    Cap += 12u + V->Frames[I].Bytes;
  }
  Ivf = (uint8_t *)calloc (1u, Cap);
  if (Ivf == NULL) {
    Why ("%s: calloc(%u) failed", V->Name, (unsigned)Cap);
    return 0;
  }
  memcpy (Ivf, "DKIF", 4);
  Av1Put16 (Ivf + 4u, 0u);
  Av1Put16 (Ivf + 6u, 32u);
  memcpy (Ivf + 8u, "VP90", 4);
  Av1Put16 (Ivf + 12u, (uint16_t)V->Width);
  Av1Put16 (Ivf + 14u, (uint16_t)V->Height);
  Av1Put32 (Ivf + 16u, 30u);
  Av1Put32 (Ivf + 20u, 1u);
  Av1Put32 (Ivf + 24u, V->FrameCount);
  Av1Put32 (Ivf + 28u, 0u);
  Pos = 32u;
  for (I = 0u; I < V->FrameCount; I++) {
    Av1Put32 (Ivf + Pos, V->Frames[I].Bytes);
    Av1Put32 (Ivf + Pos + 4u, I);
    Av1Put32 (Ivf + Pos + 8u, 0u);
    memcpy (Ivf + Pos + 12u, V->Frames[I].Data, V->Frames[I].Bytes);
    Pos += 12u + V->Frames[I].Bytes;
  }
  Bytes = Pos;
  if (ConfWriteTemp ("vp9-conf-size-66x66.ivf", Ivf, Bytes, Path, sizeof (Path)) == 0) {
    free (Ivf);
    return 0;
  }
  free (Ivf);
  Rc = VcfBuildVp9 (Path, &Seg, BuildWhy, sizeof (BuildWhy));
  remove (Path);
  if (Rc != VCF_PASS) {
    Why ("%s: build returned %u (%s)", V->Name, (unsigned)Rc, BuildWhy);
    VcfVp9Free (&Seg);
    return 0;
  }
  Ok = Ok && ExpectAv1Str ("build vp9 name", Seg.C.Name, V->Name);
  Ok = Ok && ExpectU32 ("build vp9 frames", Seg.C.FrameCount, V->FrameCount);
  Ok = Ok && ExpectU32 ("build vp9 outputs", Seg.C.OutputCount, V->DisplayCount);
  for (I = 0u; (Ok != 0) && (I < V->FrameCount); I++) {
    if (Seg.Frames[I].DisplayIndex == VCF_NO_INDEX) {
      Hidden++;
    } else {
      Shown++;
    }
    if (Seg.Frames[I].DisplayIndex != V->Frames[I].DisplayIndex) {
      Why ("%s: frame %u has display index %u, expected %u", V->Name, (unsigned)I,
           (unsigned)Seg.Frames[I].DisplayIndex, (unsigned)V->Frames[I].DisplayIndex);
      Ok = 0;
    } else if (Seg.Frames[I].ShowExisting != V->Frames[I].ShowExisting) {
      Why ("%s: frame %u is show_existing %u, expected %u", V->Name, (unsigned)I,
           (unsigned)Seg.Frames[I].ShowExisting, (unsigned)V->Frames[I].ShowExisting);
      Ok = 0;
    } else if (Seg.Frames[I].Bytes != V->Frames[I].Bytes) {
      Why ("%s: frame %u has %u byte(s), expected %u", V->Name, (unsigned)I,
           (unsigned)Seg.Frames[I].Bytes, (unsigned)V->Frames[I].Bytes);
      Ok = 0;
    }
  }
  Ok = Ok && ExpectU32 ("build vp9 hidden frames", Hidden, 1u);
  Ok = Ok && ExpectU32 ("build vp9 shown frames", Shown, 10u);
  VcfVp9Free (&Seg);
  return Ok;
}

/*
 * T2 的"HEVC 重排"序列（reorder 2、DPB 上限 16，解码序 POC 0、8、4、2、6、16、12、10、14）
 * 配 vdecprobe_hevc.h 的表面池与 vdecprobe_conffile.h 的 DPB 表：每张图像解码前用
 * HpheSurfaceAlloc 取号（只取既没分配、也不在 DPB 里的号），解码后进 DPB；VcsHevcOutputStep
 * 把它撞出时先核对号还归它（池里仍标着已分配，测试自己的表里也没有被别的未撞出图像拿走），
 * 再按 VcfHevcDpbPrune 移出 DPB 并释放。为了在 9 张图像里走到表面复用，先占掉 0..12 共 13
 * 个号（相当于同一次运行里别的缓冲占着号）：剩 13..16 四个号，正好是 reorder 2 的待输出
 * 上限 2 加当前帧与撞出前的一张。撞出前被复用会在"同一号有第二张活着的图像"处暴露。
 */
static void
TestConfHevcBumpSurface (void)
{
  static const int32_t  k_poc[]     = { 0, 8, 4, 2, 6, 16, 12, 10, 14 };
  static const uint32_t k_surface[] = { 13, 14, 15, 13, 13, 15, 13, 14, 14 };
  static const uint32_t k_order[]   = { 0, 3, 2, 4, 1, 7, 6, 8, 5 };
  enum { k_pics = 9, k_held = 13 };
  static VCS_HEVC_OUTPUT State;
  static VCS_HEVC_STEP   Step;
  VCS_OUT_PIC      Pics[k_pics];
  VCS_HEVC_DPB_CFG Cfg;
  HPHE_DPB         Dpb;
  HPHE_SURFACES    Pool;
  uint32_t         Owner[HPHE_SURFACE_POOL]; /* 表面号归哪张图像，VCF_NO_INDEX = 空闲 */
  uint32_t         Got[k_pics];
  uint32_t         Order[k_pics];
  uint32_t         OrderCount = 0u;
  uint32_t         I;
  int              Ok = 1;

  memset (Got, 0, sizeof (Got));
  memset (Order, 0, sizeof (Order));
  ConfSeqFill ("ITTTTTTTT", k_poc, "111111111", "000000000", "100000000", (uint32_t)k_pics, Pics);
  memset (&Dpb, 0, sizeof (Dpb));
  HpheSurfacesClear (&Pool);
  for (I = 0u; I < (uint32_t)HPHE_SURFACE_POOL; I++) {
    Owner[I] = VCF_NO_INDEX;
  }
  for (I = 0u; I < (uint32_t)k_held; I++) {
    Pool.Used[I] = 1u;
    Pool.Count++;
    Owner[I] = 0xFFFFFFFEu; /* 同一次运行里别的缓冲占着 */
  }
  memset (&Cfg, 0, sizeof (Cfg));
  Cfg.MaxNumReorderPics  = 2u;
  Cfg.MaxDecPicBuffering = 16u;
  VcsHevcOutputInit (&State, &Cfg);

  for (I = 0u; (Ok != 0) && (I < (uint32_t)k_pics); I++) {
    HPHE_ERR HErr;
    VCS_ERR  OErr;
    uint32_t Surf = 0u;
    uint32_t J;

    if (HpheSurfaceAlloc (&Pool, &Dpb, &Surf, &HErr) != HPHE_OK) {
      Why ("picture %u: no free surface", (unsigned)I);
      Ok = 0;
      break;
    }
    if (Owner[Surf] != VCF_NO_INDEX) {
      Why ("picture %u got surface %u, live picture %u holds it", (unsigned)I, (unsigned)Surf,
           (unsigned)Owner[Surf]);
      Ok = 0;
      break;
    }
    if (Surf != k_surface[I]) {
      Why ("picture %u got surface %u, expected %u", (unsigned)I, (unsigned)Surf,
           (unsigned)k_surface[I]);
      Ok = 0;
      break;
    }
    Owner[Surf] = I;
    Got[I]      = Surf;
    if (HpheDpbAdd (&Dpb, Surf, Pics[I].Poc, 0u, &HErr) != HPHE_OK) {
      Why ("picture %u: the DPB already holds %u picture(s)", (unsigned)I, (unsigned)Dpb.Count);
      Ok = 0;
      break;
    }
    if (VcsHevcOutputStep (&State, &Pics[I], I, &Step, &OErr) != VCS_OK) {
      Why ("picture %u: the output process failed at %s=%u", (unsigned)I,
           (OErr.Field != NULL) ? OErr.Field : "?", (unsigned)OErr.Value);
      Ok = 0;
      break;
    }
    for (J = 0u; (Ok != 0) && (J < Step.EmitCount); J++) {
      uint32_t E = Step.Emit[J];

      if ((E >= (uint32_t)k_pics) || (E > I)) {
        Why ("picture %u bumped an unknown picture %u", (unsigned)I, (unsigned)E);
        Ok = 0;
      } else if ((Owner[Got[E]] != E) || (Pool.Used[Got[E]] == 0u)) {
        Why ("picture %u was bumped out with surface %u not held by it", (unsigned)E,
             (unsigned)Got[E]);
        Ok = 0;
      } else {
        Order[OrderCount] = E;
        OrderCount++;
        Owner[Got[E]] = VCF_NO_INDEX;
      }
    }
    if (Ok == 0) {
      break;
    }
    /* 待输出表里留着的图就是 DPB 里还要留的图；移出其余的并释放它们的表面。 */
    {
      uint8_t  Keep[HPHE_MAX_DPB];
      uint32_t K;

      memset (Keep, 0, sizeof (Keep));
      for (K = 0u; K < Dpb.Count; K++) {
        for (J = 0u; J < State.PendingCount; J++) {
          if ((Dpb.Pic[K].Valid != 0u) && (Dpb.Pic[K].Poc == State.Pending[J].Poc)) {
            Keep[K] = 1u;
          }
        }
      }
      VcfHevcDpbPrune (&Dpb, &Pool, Keep, 1u);
    }
  }
  if (Ok != 0) {
    VCS_ERR  OErr;
    uint32_t J;

    if (VcsHevcOutputFlush (&State, &Step, &OErr) != VCS_OK) {
      Why ("the end of the segment failed at %s=%u", (OErr.Field != NULL) ? OErr.Field : "?",
           (unsigned)OErr.Value);
      Ok = 0;
    }
    for (J = 0u; (Ok != 0) && (J < Step.EmitCount); J++) {
      uint32_t E = Step.Emit[J];

      if ((E >= (uint32_t)k_pics) || (Owner[Got[E]] != E) || (Pool.Used[Got[E]] == 0u)) {
        Why ("picture %u was bumped out at the end with surface %u not held by it", (unsigned)E,
             (unsigned)Got[E]);
        Ok = 0;
      } else {
        Order[OrderCount] = E;
        OrderCount++;
        Owner[Got[E]] = VCF_NO_INDEX;
      }
    }
    VcfHevcDpbPrune (&Dpb, &Pool, NULL, 1u);
  }
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("bump-surface outputs", OrderCount, (uint32_t)k_pics);
    for (I = 0u; (Ok != 0) && (I < (uint32_t)k_pics); I++) {
      if (Order[I] != k_order[I]) {
        Why ("output %u is picture %u, expected %u", (unsigned)I, (unsigned)Order[I],
             (unsigned)k_order[I]);
        Ok = 0;
      }
    }
    Ok = Ok && ExpectU32 ("bump-surface DPB left", Dpb.Count, 0u);
    Ok = Ok && ExpectU32 ("bump-surface pool left", Pool.Count, (uint32_t)k_held);
  }
  Expect ("conf-hevc-bump-surface", Ok);
}

/*
 * vdecprobe_hevcdpb.h 的 VcfHevcDpbForFrame：按本帧参考集移出 DPB、新图填最前面的空项、
 * RefPicList 按项序只收用于本帧的图。输入是内置 hevc-main-1280x720 的解码序 POC 0～7 与各帧
 * 片头的短期参考集（全部用于本帧，取自 vdecprobe -dump 的 ref 行）。期望是 MPP 的解析器对
 * 同一码流给出的 RefPicList 的 POC 次序（寄存器对照台 regoracle -ours 读出的 reg067～
 * reg069 逐槽相同）：例如第 5 帧解码前 POC 2 移出，POC 4 已填进 POC 1 空出的第 1 项，
 * RefPicList 是 {0, 4, 3}。另核对表尾的空项从 Count 里去掉、IDR（空参考集）清空整张表。
 */
static void
TestHevcDpbForFrame (void)
{
  /* 每帧参考集里的 POC（-1 表示没有这一项）与期望的 RefPicList 次序。 */
  static const int32_t k_refs[8][3] = {
    { -1, -1, -1 }, { 0, -1, -1 }, { 1, 0, -1 }, { 2, 1, 0 },
    { 3, 2, 0 },    { 4, 3, 0 },   { 5, 3, 0 },  { 6, 3, 0 },
  };
  static const int32_t k_want[8][3] = {
    { -1, -1, -1 }, { 0, -1, -1 }, { 0, 1, -1 }, { 0, 1, 2 },
    { 0, 2, 3 },    { 0, 4, 3 },   { 0, 5, 3 },  { 0, 6, 3 },
  };
  HPHE_SPS   Sps;
  HPHE_SLICE Sl;
  HPHE_DPB   Dpb;
  HPHE_DPB   Ref;
  HPHE_ERR   Err;
  int        Ok = 1;
  int32_t    Poc;
  uint32_t   J;

  memset (&Sps, 0, sizeof (Sps));
  Sps.Log2MaxPocLsbMinus4 = 4u;
  HpheDpbClear (&Dpb);
  for (Poc = 0; Poc < 8; Poc++) {
    memset (&Sl, 0, sizeof (Sl));
    for (J = 0u; (J < 3u) && (k_refs[Poc][J] >= 0); J++) {
      Sl.ShortTermRps.DeltaPocS0[J] = k_refs[Poc][J] - Poc;
      Sl.ShortTermRps.UsedS0[J] = 1u;
      Sl.ShortTermRps.NumNegative++;
    }
    Ok = Ok && ExpectU32 ("dpb-for-frame match",
                          (uint32_t)VcfHevcDpbForFrame (&Sps, &Sl, Poc, &Dpb, NULL, 0u, &Ref, &Err),
                          (uint32_t)HPHE_OK);
    for (J = 0u; J < 3u; J++) {
      int32_t Got = (J < Ref.Count) ? Ref.Pic[J].Poc : -1;

      if (Got != k_want[Poc][J]) {
        Why ("POC %d: RefPicList[%u] is POC %d, expected %d", (int)Poc, (unsigned)J, (int)Got,
             (int)k_want[Poc][J]);
        Ok = 0;
      }
    }
    Ok = Ok && ExpectU32 ("dpb-for-frame add",
                          (uint32_t)HpheDpbAdd (&Dpb, (uint32_t)Poc, Poc, 0u, &Err), (uint32_t)HPHE_OK);
  }
  /* 此时 DPB 是 {0, 6, 7, 3}；只留 POC 0 与 6：表尾两项变成空项并从 Count 里去掉。 */
  {
    uint8_t Keep[HPHE_MAX_DPB];

    memset (Keep, 0, sizeof (Keep));
    for (J = 0u; J < Dpb.Count; J++) {
      Keep[J] = (uint8_t)((Dpb.Pic[J].Poc == 0) || (Dpb.Pic[J].Poc == 6));
    }
    VcfHevcDpbPrune (&Dpb, NULL, Keep, 0u);
    Ok = Ok && ExpectU32 ("dpb-for-frame trimmed count", Dpb.Count, 2u);
  }
  memset (&Sl, 0, sizeof (Sl));
  Ok = Ok && ExpectU32 ("dpb-for-frame idr match",
                        (uint32_t)VcfHevcDpbForFrame (&Sps, &Sl, 8, &Dpb, NULL, 0u, &Ref, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectU32 ("dpb-for-frame idr count", Dpb.Count, 0u);
  Ok = Ok && ExpectU32 ("dpb-for-frame idr refs", Ref.Count, 0u);

  /* 满表与中间的空项：16 项（HPHE_MAX_DPB）都有图（POC 100～115，表面号同下标）时 HpheDpbAdd
     拒绝第 17 张、表不变；16 张有效图多于 RefPicList 的 15 项，HpheRpsDerive 拒绝并写有效项数。
     移出中间的 POC 107 后表里有一个空项（Count 仍是 16），HpheRpsDerive 的 RefPicList 跳过它、
     参考集存的是 RefPicList 的下标；新图（POC 116，表面 16）填进这个空项后表又满，再加一张同样
     拒绝；一致性码流路径的 VcfHevcDpbAdd 在满表时撞出 POC 最小的一张（第 0 项的 POC 100）、
     释放它的表面，新图（POC 117，表面 7）填进空出的第 0 项。 */
  {
    uint8_t      Keep[HPHE_MAX_DPB];
    HPHE_REF_SET Set;
    HPHE_SURFACES Pool;

    HpheDpbClear (&Dpb);
    for (J = 0u; J < HPHE_MAX_DPB; J++) {
      Ok = Ok && ExpectU32 ("dpb-full add", (uint32_t)HpheDpbAdd (&Dpb, J, 100 + (int32_t)J, 0u, &Err),
                            (uint32_t)HPHE_OK);
    }
    Ok = Ok && ExpectU32 ("dpb-full count", Dpb.Count, HPHE_MAX_DPB);
    Ok = Ok && ExpectU32 ("dpb-full reject", (uint32_t)HpheDpbAdd (&Dpb, 16u, 200, 0u, &Err),
                          (uint32_t)HPHE_ERR_RANGE);
    Ok = Ok && ExpectErr ("dpb-full reject reason", &Err, HPHE_ERR_RANGE, "DPB.Count", HPHE_MAX_DPB + 1u);
    Ok = Ok && ExpectU32 ("dpb-full reject count", Dpb.Count, HPHE_MAX_DPB);
    Ok = Ok && ExpectI32 ("dpb-full reject last", Dpb.Pic[HPHE_MAX_DPB - 1u].Poc, 115);
    memset (&Sl, 0, sizeof (Sl));
    Ok = Ok && ExpectU32 ("dpb-full derive",
                          (uint32_t)HpheRpsDerive (&Sps, &Sl, 120, &Dpb, &Set, &Err), (uint32_t)HPHE_ERR_RANGE);
    Ok = Ok && ExpectErr ("dpb-full derive reason", &Err, HPHE_ERR_RANGE, "RefPicList", HPHE_MAX_DPB);

    for (J = 0u; J < HPHE_MAX_DPB; J++) {
      Keep[J] = (uint8_t)(J != 7u);
    }
    VcfHevcDpbPrune (&Dpb, NULL, Keep, 0u);
    Ok = Ok && ExpectU32 ("dpb-hole count", Dpb.Count, HPHE_MAX_DPB);
    Ok = Ok && ExpectU32 ("dpb-hole valid", Dpb.Pic[7].Valid, 0u);

    /* 本帧 POC 120，短期参考 POC 108 与 106（都用于本帧）：DPB 的第 8、6 项，跳过第 7 项的
       空项后是 RefPicList 的第 7、6 项。 */
    Sl.ShortTermRps.NumNegative = 2u;
    Sl.ShortTermRps.DeltaPocS0[0] = -12;
    Sl.ShortTermRps.DeltaPocS0[1] = -14;
    Sl.ShortTermRps.UsedS0[0] = 1u;
    Sl.ShortTermRps.UsedS0[1] = 1u;
    Ok = Ok && ExpectU32 ("dpb-hole derive",
                          (uint32_t)HpheRpsDerive (&Sps, &Sl, 120, &Dpb, &Set, &Err), (uint32_t)HPHE_OK);
    Ok = Ok && ExpectU32 ("dpb-hole ref list", Set.RefListCount, HPHE_MAX_REF_LIST);
    Ok = Ok && ExpectI32 ("dpb-hole ref list 6", Set.RefList[6].Poc, 106);
    Ok = Ok && ExpectI32 ("dpb-hole ref list 7", Set.RefList[7].Poc, 108);
    Ok = Ok && ExpectU32 ("dpb-hole ref list valid", Set.RefList[7].Valid, 1u);
    Ok = Ok && ExpectU32 ("dpb-hole before 0", Set.StCurrBefore[0], 7u);
    Ok = Ok && ExpectU32 ("dpb-hole before 1", Set.StCurrBefore[1], 6u);

    Ok = Ok && ExpectU32 ("dpb-hole fill", (uint32_t)HpheDpbAdd (&Dpb, 16u, 116, 0u, &Err),
                          (uint32_t)HPHE_OK);
    Ok = Ok && ExpectI32 ("dpb-hole fill slot", Dpb.Pic[7].Poc, 116);
    Ok = Ok && ExpectU32 ("dpb-hole fill count", Dpb.Count, HPHE_MAX_DPB);
    Ok = Ok && ExpectU32 ("dpb-refull reject", (uint32_t)HpheDpbAdd (&Dpb, 7u, 117, 0u, &Err),
                          (uint32_t)HPHE_ERR_RANGE);
    Ok = Ok && ExpectErr ("dpb-refull reject reason", &Err, HPHE_ERR_RANGE, "DPB.Count", HPHE_MAX_DPB + 1u);

    HpheSurfacesClear (&Pool);
    for (J = 0u; J < HPHE_SURFACE_POOL; J++) {
      Pool.Used[J] = 1u;
    }
    Pool.Count = HPHE_SURFACE_POOL;
    VcfHevcDpbAdd (&Dpb, &Pool, 7u, 117);
    Ok = Ok && ExpectU32 ("dpb-bump released", Pool.Used[0], 0u);
    Ok = Ok && ExpectI32 ("dpb-bump slot", Dpb.Pic[0].Poc, 117);
    Ok = Ok && ExpectU32 ("dpb-bump surface", Dpb.Pic[0].Surface, 7u);
    Ok = Ok && ExpectI32 ("dpb-bump keeps 116", Dpb.Pic[7].Poc, 116);
    Ok = Ok && ExpectU32 ("dpb-bump count", Dpb.Count, HPHE_MAX_DPB);
  }
  Expect ("hevc-dpb-for-frame", Ok);
}

/*
 * 设想值：vdecprobe_hevc.h 的 HpheSliceLtPoc 按式 (7-52) 累加 delta_poc_msb_cycle_lt。
 * num_long_term_sps 为 1、num_long_term_pics 为 2，三项都带 MSB，原值 1、2、3：第 0 项与第
 * num_long_term_sps 项（第 1 项）取原值，第 2 项加上第 1 项，累加值为 1、2、5。MaxPocLsb 256、
 * 当前 POC 1000（低位 232）、三项 PocLsbLt 都为 0，pocLt = 0 + 1000 - 累加值 x 256 - 232，
 * 即 512、256、-512。另核对不带 MSB 的一项给出低位本身、口径为 0。
 */
static void
TestHevcLtPoc (void)
{
  HPHE_SPS   Sps;
  HPHE_PPS   Pps;
  HPHE_SLICE Sl;
  HPHE_ERR   Err;
  int32_t    PocLt = 0;
  uint32_t   UseMsb = 0u;
  int        Ok = 1;

  g_why[0] = '\0';
  HtHevcDefaults (&Sps, &Pps);
  memset (&Sl, 0, sizeof (Sl));
  Sl.NumLongTermSps = 1u;
  Sl.NumLongTermPics = 2u;
  Sl.DeltaPocMsbPresent[0] = 1u;
  Sl.DeltaPocMsbPresent[1] = 1u;
  Sl.DeltaPocMsbPresent[2] = 1u;
  Sl.DeltaPocMsbCycleLt[0] = 1u;
  Sl.DeltaPocMsbCycleLt[1] = 2u;
  Sl.DeltaPocMsbCycleLt[2] = 3u;
  Ok = Ok && ExpectU32 ("lt-poc 0", (uint32_t)HpheSliceLtPoc (&Sps, &Sl, 1000, 0u, &PocLt, &UseMsb, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectI32 ("lt-poc 0 value", PocLt, 512);
  Ok = Ok && ExpectU32 ("lt-poc 0 msb", UseMsb, 1u);
  Ok = Ok && ExpectU32 ("lt-poc 1", (uint32_t)HpheSliceLtPoc (&Sps, &Sl, 1000, 1u, &PocLt, &UseMsb, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectI32 ("lt-poc 1 value", PocLt, 256);
  Ok = Ok && ExpectU32 ("lt-poc 2", (uint32_t)HpheSliceLtPoc (&Sps, &Sl, 1000, 2u, &PocLt, &UseMsb, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectI32 ("lt-poc 2 value", PocLt, -512);

  Sl.DeltaPocMsbPresent[2] = 0u;
  Sl.DeltaPocMsbCycleLt[2] = 0u;
  Sl.PocLsbLt[2] = 77u;
  Ok = Ok && ExpectU32 ("lt-poc lsb", (uint32_t)HpheSliceLtPoc (&Sps, &Sl, 1000, 2u, &PocLt, &UseMsb, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectI32 ("lt-poc lsb value", PocLt, 77);
  Ok = Ok && ExpectU32 ("lt-poc lsb msb", UseMsb, 0u);
  Expect ("hevc-lt-poc", Ok);
}

/*
 * 设想值：同一低位的两张参考图（POC 3 与 259，MaxPocLsb 256），当前 POC 300，片头一项长期
 * 参考 PocLsbLt 3、用于本帧。
 *   - 不带 MSB：7.4.7.1 要求此时 delta_poc_msb_present_flag 为 1，VcfHevcDpbForFrame 按码流
 *     错误拒绝（HPHE_ERR_SYNTAX，字段 PocLsbLt，取值 3），DPB 不变。
 *   - 带 MSB、delta_poc_msb_cycle_lt 为 1：pocLt = 3 + 300 - 256 - 44 = 3，找到 POC 3 并标成
 *     长期；POC 259 不在本帧 RPS 里，移出。HpheRpsDerive 的 LtCurr 指向它，LongTerm 为 1。
 *   - 带 MSB、delta_poc_msb_cycle_lt 为 0：pocLt 为 259，找到另一张。
 */
static void
TestHevcLtSameLsb (void)
{
  HPHE_SPS     Sps;
  HPHE_PPS     Pps;
  HPHE_SLICE   Sl;
  HPHE_DPB     Dpb;
  HPHE_DPB     Ref;
  HPHE_REF_SET Set;
  HPHE_ERR     Err;
  int          Ok = 1;

  g_why[0] = '\0';
  HtHevcDefaults (&Sps, &Pps);
  memset (&Sl, 0, sizeof (Sl));
  Sl.NumLongTermPics = 1u;
  Sl.PocLsbLt[0] = 3u;
  Sl.UsedByCurrPicLt[0] = 1u;

  HpheDpbClear (&Dpb);
  (void)HpheDpbAdd (&Dpb, 0u, 3, 0u, &Err);
  (void)HpheDpbAdd (&Dpb, 1u, 259, 0u, &Err);
  Ok = Ok && ExpectU32 ("lt-same-lsb reject",
                        (uint32_t)VcfHevcDpbForFrame (&Sps, &Sl, 300, &Dpb, NULL, 0u, &Ref, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("lt-same-lsb reason", &Err, HPHE_ERR_SYNTAX, "PocLsbLt", 3u);
  Ok = Ok && ExpectU32 ("lt-same-lsb dpb kept", Dpb.Count, 2u);
  Ok = Ok && ExpectU32 ("lt-same-lsb not marked", Dpb.Pic[0].LongTerm + Dpb.Pic[1].LongTerm, 0u);
  Ok = Ok && ExpectU32 ("lt-same-lsb no refs", Ref.Count, 0u);

  Sl.DeltaPocMsbPresent[0] = 1u;
  Sl.DeltaPocMsbCycleLt[0] = 1u;
  Ok = Ok && ExpectU32 ("lt-same-lsb msb",
                        (uint32_t)VcfHevcDpbForFrame (&Sps, &Sl, 300, &Dpb, NULL, 0u, &Ref, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectU32 ("lt-same-lsb msb count", Dpb.Count, 1u);
  Ok = Ok && ExpectI32 ("lt-same-lsb msb poc", Dpb.Pic[0].Poc, 3);
  Ok = Ok && ExpectU32 ("lt-same-lsb msb marked", Dpb.Pic[0].LongTerm, 1u);
  Ok = Ok && ExpectU32 ("lt-same-lsb msb refs", Ref.Count, 1u);
  Ok = Ok && ExpectU32 ("lt-same-lsb msb derive",
                        (uint32_t)HpheRpsDerive (&Sps, &Sl, 300, &Ref, &Set, &Err), (uint32_t)HPHE_OK);
  Ok = Ok && ExpectU32 ("lt-same-lsb msb lt count", Set.NumLt, 1u);
  Ok = Ok && ExpectU32 ("lt-same-lsb msb lt 0", Set.LtCurr[0], 0u);
  Ok = Ok && ExpectU32 ("lt-same-lsb msb lt flag", Set.RefList[0].LongTerm, 1u);

  HpheDpbClear (&Dpb);
  (void)HpheDpbAdd (&Dpb, 0u, 3, 0u, &Err);
  (void)HpheDpbAdd (&Dpb, 1u, 259, 0u, &Err);
  Sl.DeltaPocMsbCycleLt[0] = 0u;
  Ok = Ok && ExpectU32 ("lt-same-lsb msb 0",
                        (uint32_t)VcfHevcDpbForFrame (&Sps, &Sl, 300, &Dpb, NULL, 0u, &Ref, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectU32 ("lt-same-lsb msb 0 refs", Ref.Count, 1u);
  Ok = Ok && ExpectI32 ("lt-same-lsb msb 0 poc", Ref.Pic[0].Poc, 259);
  Ok = Ok && ExpectU32 ("lt-same-lsb msb 0 marked", Ref.Pic[0].LongTerm, 1u);
  Expect ("hevc-lt-same-lsb", Ok);
}

/* ---- H.265 一致性码流的真实输入：-scan 路径的长期参考标记 ------------------------------------ */

/* JCT-VC 一致性码流的解压目录（每份码流一个同名子目录），只读打开，不复制、不改写。目录用环境
   变量 VDECPROBE_JCT_STREAMS 覆盖，缺省是 ext-src 下的 jctvc-conformance/extracted（ExtSrcDir）。
   码流不在时用例写 SKIP 与路径，不判失败。 */
#define JCT_STREAM_SUBDIR "jctvc-conformance/extracted"

static const char *
JctStreamDir (void)
{
  static char Def[512];
  const char *Env = getenv ("VDECPROBE_JCT_STREAMS");

  return ((Env != NULL) && (Env[0] != '\0')) ? Env : ExtSrcDir (Def, sizeof (Def), JCT_STREAM_SUBDIR);
}

/* 一份码流前若干张图在 -scan 路径上的读数：VcfHevcPrepare 之后、当前图加入 DPB 之前的 DPB
   （本帧的长期标记与 8.3.3 的移除已做）、参考集与 DXVA 图像参数。 */
typedef struct {
  int32_t             Poc;
  HPHE_DPB            Dpb;
  HPHE_REF_SET        Set;
  DXVA_PicParams_HEVC Params;
} JCT_HEVC_PIC;

/* 按 -scan 的准备路径走一段码流的前 Want 张图。VcfHevcPrepare 与 VcfScanHevc 在
   vdecprobe_conffile.h 的寄存器库一节（本程序不链接寄存器库），这里按它们的次序调用同一组
   纯函数：VcfBuildHevc 建段；每张图 VcsHevcParseSlice 解第一个片段的片头、VcfHevcDpbForFrame
   （Release 为 1）标长期参考并移出不再引用的图、HpheSurfaceAlloc 取表面号、HpheRpsDerive 推
   参考集、HpheFillPicParams 填 DXVA；当前图解完一律进 DPB（8.1.3 第 4 步，子层非参考图也一样），
   它的表面在离开 DPB 时由 VcfHevcDpbForFrame 释放。只走第一个子段，前 Want 张里不许有跳过的
   RASL。码流不在时 *Skip 置 1 并返回 0；其余失败写 g_why。 */
static int
JctHevcScanPictures (const char *Name, uint32_t Want, JCT_HEVC_PIC *Out, int *Skip)
{
  VCF_HEVC_SEG           Seg;
  HPHE_DPB               Dpb;
  HPHE_DPB               RefDpb;
  HPHE_SURFACES          Pool;
  HPHE_SLICE             Slice;
  HPHE_ERR               HErr;
  VCS_ERR                VErr;
  uint8_t               *Rbsp = NULL;
  char                   Path[512];
  char                   Reason[512];
  struct _stat           St;
  uint32_t               Frame;
  uint32_t               Rc;
  int                    Ok = 0;

  *Skip = 0;
  snprintf (Path, sizeof (Path), "%s/%s/%s.bit", JctStreamDir (), Name, Name);
  if (_stat (Path, &St) != 0) {
    *Skip = 1;
    Why ("stream not found: %s (set VDECPROBE_JCT_STREAMS to the extracted JCT-VC directory)", Path);
    return 0;
  }
  memset (&Seg, 0, sizeof (Seg));
  Reason[0] = '\0';
  Rc = VcfBuildHevc (Path, &Seg, Reason, sizeof (Reason));
  if (Rc != VCF_PASS) {
    Why ("%s: build returned %u (%s)", Path, (unsigned)Rc, Reason);
    VcfHevcFree (&Seg);
    return 0;
  }
  if ((Seg.C.FrameCount < Want) || ((Seg.C.SubSegments > 1u) && (Seg.SubStart[1] < Want))) {
    Why ("%s: %u picture(s) in the first sub-segment, %u wanted", Path, (unsigned)Seg.C.FrameCount,
         (unsigned)Want);
    VcfHevcFree (&Seg);
    return 0;
  }
  Rbsp = (uint8_t *)malloc (Seg.C.Bytes + 1u);
  if (Rbsp == NULL) {
    Why ("%s: malloc failed for %u byte(s)", Path, (unsigned)Seg.C.Bytes);
    goto Done;
  }
  HpheDpbClear (&Dpb);
  HpheSurfacesClear (&Pool);
  for (Frame = 0u; Frame < Want; Frame++) {
    const VCS_PICTURE     *Pic = &Seg.Pic[Frame].Pic;
    const HPHE_SPS        *Sps = (const HPHE_SPS *)Pic->Sps;
    const HPHE_PPS        *Pps = (const HPHE_PPS *)Pic->Pps;
    const VCS_SLICE_RANGE *R = &Pic->Slices[0];
    size_t                 Header = R->StartCode + ((Seg.C.Data[R->StartCode + 2u] == 1u) ? 3u : 4u);
    uint32_t               Surface = 0u;

    if (Seg.Pic[Frame].Skip != 0u) {
      Why ("%s: picture %u is a skipped RASL picture", Path, (unsigned)Frame);
      goto Done;
    }
    Rc = (uint32_t)VcsHevcParseSlice (Seg.C.Data + Header, R->StartCode + R->Bytes - Header, Rbsp,
                                      Seg.C.Bytes + 1u, Sps, Pps, &Slice, &VErr);
    if (Rc != VCS_OK) {
      Why ("%s: picture %u: slice header failed at %s=%u", Path, (unsigned)Frame,
           (VErr.Field != NULL) ? VErr.Field : "?", (unsigned)VErr.Value);
      goto Done;
    }
    if (VcfHevcDpbForFrame (Sps, &Slice, Pic->Poc, &Dpb, &Pool, 1u, &RefDpb, &HErr) != HPHE_OK) {
      Why ("%s: picture %u: reference set failed at %s=%u", Path, (unsigned)Frame,
           (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
      goto Done;
    }
    if (HpheSurfaceAlloc (&Pool, &Dpb, &Surface, &HErr) != HPHE_OK) {
      Why ("%s: picture %u: no free surface (%s=%u)", Path, (unsigned)Frame,
           (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
      goto Done;
    }
    if (HpheRpsDerive (Sps, &Slice, Pic->Poc, &RefDpb, &Out[Frame].Set, &HErr) != HPHE_OK) {
      Why ("%s: picture %u: derive failed at %s=%u", Path, (unsigned)Frame,
           (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
      goto Done;
    }
    if (HpheFillPicParams (Sps, Pps, &Slice, Surface, &Out[Frame].Set, Pic->Poc, 0u,
                           &Out[Frame].Params, &HErr) != HPHE_OK) {
      Why ("%s: picture %u: DXVA parameters failed at %s=%u", Path, (unsigned)Frame,
           (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
      goto Done;
    }
    Out[Frame].Poc = Pic->Poc;
    Out[Frame].Dpb = Dpb;
    VcfHevcDpbAdd (&Dpb, &Pool, Surface, Pic->Poc);
  }
  Ok = 1;

Done:
  free (Rbsp);
  VcfHevcFree (&Seg);
  return Ok;
}

/* DPB 里 POC 为 Poc 的有效项的下标；没有时返回 HPHE_MAX_DPB。 */
static uint32_t
JctDpbIndex (const HPHE_DPB *Dpb, int32_t Poc)
{
  uint32_t I;

  for (I = 0u; I < Dpb->Count; I++) {
    if ((Dpb->Pic[I].Valid != 0u) && (Dpb->Pic[I].Poc == Poc)) {
      return I;
    }
  }
  return HPHE_MAX_DPB;
}

/* RefPicList 里有没有 POC 为 Poc 的项。 */
static int
JctRefListHas (const HPHE_REF_SET *Set, int32_t Poc)
{
  uint32_t I;

  for (I = 0u; I < Set->RefListCount; I++) {
    if (Set->RefList[I].Poc == Poc) {
      return 1;
    }
  }
  return 0;
}

/* 参考集一组里有没有指向 POC 为 Poc 的 RefPicList 项。 */
static int
JctSetHas (const HPHE_REF_SET *Set, const uint32_t *List, uint32_t Count, int32_t Poc)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if ((List[I] < Set->RefListCount) && (Set->RefList[List[I]].Poc == Poc)) {
      return 1;
    }
  }
  return 0;
}

/*
 * 码流实测：LTRPSPS_A_Qualcomm_1 前 12 幅。SPS 的长期候选 8 项
 * [(192,0),(64,1),(128,1),(128,0),(0,0),(64,0),(192,1),(0,1)]（低位、用于本帧）；第 10 幅（POC 12）
 * lt_idx_sps 4（低位 0、不用于本帧，属 LtFoll），第 11 幅（POC 10）lt_idx_sps 7（低位 0、用于
 * 本帧），两项都不带 MSB。POC 0 是第 0 幅 IDR：第 10 幅把它标成长期，第 11 幅按低位找到它。
 * 期望：第 10 幅之后 DPB 里 POC 0 的项 LongTerm 为 1、不在 RefPicList；第 11 幅 LtCurr 一项
 * 指向 POC 0，DXVA RefPicList 里这一项 AssociatedFlag 为 1，短期两组不含它（短期集合是 SPS
 * 第 2 个，s0 = -2、-4，s1 = 2、6，即 POC 8、6 与 12、16）。
 */
static void
TestJctLtrpspsMark (void)
{
  static JCT_HEVC_PIC Pics[12];
  int                 Skip = 0;
  int                 Ok;

  g_why[0] = '\0';
  Ok = JctHevcScanPictures ("LTRPSPS_A_Qualcomm_1", 12u, Pics, &Skip);
  if (Ok != 0) {
    const JCT_HEVC_PIC *P10 = &Pics[10];
    const JCT_HEVC_PIC *P11 = &Pics[11];
    uint32_t            D10 = JctDpbIndex (&P10->Dpb, 0);
    uint32_t            L;

    Ok = Ok && ExpectI32 ("ltrpsps frame 10 poc", P10->Poc, 12);
    Ok = Ok && ExpectI32 ("ltrpsps frame 11 poc", P11->Poc, 10);
    Ok = Ok && ExpectU32 ("ltrpsps frame 10 poc 0 in dpb", (uint32_t)(D10 < HPHE_MAX_DPB), 1u);
    Ok = Ok && ExpectU32 ("ltrpsps frame 10 poc 0 long-term", P10->Dpb.Pic[D10 % HPHE_MAX_DPB].LongTerm, 1u);
    Ok = Ok && ExpectU32 ("ltrpsps frame 10 lt count", P10->Set.NumLt, 0u);
    Ok = Ok && ExpectU32 ("ltrpsps frame 10 poc 0 not in ref list",
                          (uint32_t)JctRefListHas (&P10->Set, 0), 0u);
    Ok = Ok && ExpectU32 ("ltrpsps frame 11 lt count", P11->Set.NumLt, 1u);
    L = P11->Set.LtCurr[0];
    Ok = Ok && ExpectU32 ("ltrpsps frame 11 lt index", (uint32_t)(L < P11->Set.RefListCount), 1u);
    if (Ok != 0) {
      Ok = Ok && ExpectI32 ("ltrpsps frame 11 lt poc", P11->Set.RefList[L].Poc, 0);
      Ok = Ok && ExpectU32 ("ltrpsps frame 11 lt flag", P11->Set.RefList[L].LongTerm, 1u);
      Ok = Ok && ExpectU32 ("ltrpsps frame 11 AssociatedFlag",
                            P11->Params.RefPicList[L].AssociatedFlag, 1u);
      Ok = Ok && ExpectI32 ("ltrpsps frame 11 PicOrderCntValList", P11->Params.PicOrderCntValList[L], 0);
    }
    Ok = Ok && ExpectU32 ("ltrpsps frame 11 before count", P11->Set.NumBefore, 2u);
    Ok = Ok && ExpectU32 ("ltrpsps frame 11 after count", P11->Set.NumAfter, 2u);
    Ok = Ok && ExpectU32 ("ltrpsps frame 11 st without poc 0",
                          (uint32_t)(JctSetHas (&P11->Set, P11->Set.StCurrBefore, P11->Set.NumBefore, 0) +
                                     JctSetHas (&P11->Set, P11->Set.StCurrAfter, P11->Set.NumAfter, 0)), 0u);
  }
  JvtExpect ("jct-ltrpsps-mark", Ok, Skip);
}

/*
 * 码流实测：RPS_D_ericsson_6 第 7、8 幅。第 7 幅（POC 70）片头显式短期 s0 = [(-10, 1)]，即
 * POC 60 是短期参考；第 8 幅（POC 80）短期集合取 SPS 第 0 个（s0 = [(-10, 1)]，即 POC 70），
 * 显式长期一项 poc_lsb_lt 60、用于本帧、不带 MSB：POC 60 由短期改标长期。期望：第 7 幅时
 * POC 60 的项 LongTerm 为 0；第 8 幅 LtCurr 一项指向 POC 60、LongTerm 为 1，StCurrBefore 只有
 * POC 70，StCurrAfter 为空，两组短期都不含 POC 60。
 */
static void
TestJctRpsDMark (void)
{
  static JCT_HEVC_PIC Pics[9];
  int                 Skip = 0;
  int                 Ok;

  g_why[0] = '\0';
  Ok = JctHevcScanPictures ("RPS_D_ericsson_6", 9u, Pics, &Skip);
  if (Ok != 0) {
    const JCT_HEVC_PIC *P7 = &Pics[7];
    const JCT_HEVC_PIC *P8 = &Pics[8];
    uint32_t            D7 = JctDpbIndex (&P7->Dpb, 60);
    uint32_t            D8 = JctDpbIndex (&P8->Dpb, 60);

    Ok = Ok && ExpectI32 ("rps-d frame 7 poc", P7->Poc, 70);
    Ok = Ok && ExpectI32 ("rps-d frame 8 poc", P8->Poc, 80);
    Ok = Ok && ExpectU32 ("rps-d frame 7 poc 60 in dpb", (uint32_t)(D7 < HPHE_MAX_DPB), 1u);
    Ok = Ok && ExpectU32 ("rps-d frame 8 poc 60 in dpb", (uint32_t)(D8 < HPHE_MAX_DPB), 1u);
    if (Ok != 0) {
      Ok = Ok && ExpectU32 ("rps-d frame 7 poc 60 short-term", P7->Dpb.Pic[D7].LongTerm, 0u);
      Ok = Ok && ExpectU32 ("rps-d frame 8 poc 60 long-term", P8->Dpb.Pic[D8].LongTerm, 1u);
    }
    Ok = Ok && ExpectU32 ("rps-d frame 8 lt count", P8->Set.NumLt, 1u);
    Ok = Ok && ExpectU32 ("rps-d frame 8 lt poc 60",
                          (uint32_t)JctSetHas (&P8->Set, P8->Set.LtCurr, P8->Set.NumLt, 60), 1u);
    Ok = Ok && ExpectU32 ("rps-d frame 8 before count", P8->Set.NumBefore, 1u);
    Ok = Ok && ExpectU32 ("rps-d frame 8 before poc 70",
                          (uint32_t)JctSetHas (&P8->Set, P8->Set.StCurrBefore, P8->Set.NumBefore, 70), 1u);
    Ok = Ok && ExpectU32 ("rps-d frame 8 after count", P8->Set.NumAfter, 0u);
  }
  JvtExpect ("jct-rps-d-mark", Ok, Skip);
}

/*
 * 码流实测：RPS_E_qualcomm_5 第 7～9 幅（显式长期参考，都不带 MSB）。第 7 幅（POC 3）一项
 * poc_lsb_lt 5、用于本帧；第 8 幅（POC 4）两项 5 与 2，都用于本帧；第 9 幅（POC 10）低位 5 一项
 * 转为不用于本帧（LtFoll），低位 2 一项仍用于本帧。期望：第 7 幅 LtCurr 指向 POC 5；第 8 幅
 * LtCurr 两项依次指向 POC 5 与 2，两张图 LongTerm 为 1；第 9 幅 POC 5 仍在 DPB、LongTerm 为
 * 1、不在 RefPicList，LtCurr 只有 POC 2 一项。
 */
static void
TestJctRpsEMark (void)
{
  static JCT_HEVC_PIC Pics[10];
  int                 Skip = 0;
  int                 Ok;

  g_why[0] = '\0';
  Ok = JctHevcScanPictures ("RPS_E_qualcomm_5", 10u, Pics, &Skip);
  if (Ok != 0) {
    const JCT_HEVC_PIC *P7 = &Pics[7];
    const JCT_HEVC_PIC *P8 = &Pics[8];
    const JCT_HEVC_PIC *P9 = &Pics[9];
    uint32_t            D5 = JctDpbIndex (&P8->Dpb, 5);
    uint32_t            D2 = JctDpbIndex (&P8->Dpb, 2);
    uint32_t            E5 = JctDpbIndex (&P9->Dpb, 5);

    Ok = Ok && ExpectI32 ("rps-e frame 7 poc", P7->Poc, 3);
    Ok = Ok && ExpectI32 ("rps-e frame 8 poc", P8->Poc, 4);
    Ok = Ok && ExpectI32 ("rps-e frame 9 poc", P9->Poc, 10);
    Ok = Ok && ExpectU32 ("rps-e frame 7 lt count", P7->Set.NumLt, 1u);
    Ok = Ok && ExpectU32 ("rps-e frame 7 lt poc 5",
                          (uint32_t)JctSetHas (&P7->Set, P7->Set.LtCurr, 1u, 5), 1u);
    Ok = Ok && ExpectU32 ("rps-e frame 8 lt count", P8->Set.NumLt, 2u);
    Ok = Ok && ExpectU32 ("rps-e frame 8 lt 0 poc 5",
                          (uint32_t)JctSetHas (&P8->Set, &P8->Set.LtCurr[0], 1u, 5), 1u);
    Ok = Ok && ExpectU32 ("rps-e frame 8 lt 1 poc 2",
                          (uint32_t)JctSetHas (&P8->Set, &P8->Set.LtCurr[1], 1u, 2), 1u);
    Ok = Ok && ExpectU32 ("rps-e frame 8 dpb has 5 and 2",
                          (uint32_t)((D5 < HPHE_MAX_DPB) && (D2 < HPHE_MAX_DPB)), 1u);
    if (Ok != 0) {
      Ok = Ok && ExpectU32 ("rps-e frame 8 poc 5 long-term", P8->Dpb.Pic[D5].LongTerm, 1u);
      Ok = Ok && ExpectU32 ("rps-e frame 8 poc 2 long-term", P8->Dpb.Pic[D2].LongTerm, 1u);
    }
    Ok = Ok && ExpectU32 ("rps-e frame 9 poc 5 in dpb", (uint32_t)(E5 < HPHE_MAX_DPB), 1u);
    if (Ok != 0) {
      Ok = Ok && ExpectU32 ("rps-e frame 9 poc 5 long-term", P9->Dpb.Pic[E5].LongTerm, 1u);
    }
    Ok = Ok && ExpectU32 ("rps-e frame 9 poc 5 not in ref list", (uint32_t)JctRefListHas (&P9->Set, 5), 0u);
    Ok = Ok && ExpectU32 ("rps-e frame 9 lt count", P9->Set.NumLt, 1u);
    Ok = Ok && ExpectU32 ("rps-e frame 9 lt poc 2",
                          (uint32_t)JctSetHas (&P9->Set, P9->Set.LtCurr, 1u, 2), 1u);
  }
  JvtExpect ("jct-rps-e-mark", Ok, Skip);
}

/*
 * 码流实测：RPS_E_qualcomm_5 第 17、18 幅。第 17 幅（POC 22）的 RPS 有 15 项：片头显式短期 s0
 * 12 项（-6、-7、-8、-9、-10、-11、-12、-14、-15、-16、-18、-22，即 POC 16～0），长期 3 项（低位
 * 9、2、1）。这 15 张加上第 17 幅本身，第 18 幅解码前 DPB 里有 16 张参考图（HPHE_MAX_DPB）。
 * 第 18 幅（POC 20）的 s0 里 -20 一项用于本帧，指向 POC 0；DPB 只有 15 项时 POC 0 在第 17 幅
 * 加入时被撞出，第 18 幅找不到它。期望：第 17 幅移除之后 DPB 有 15 张有效图；第 18 幅
 * StCurrBefore 有 8 项（-8、-9、-10、-12、-13、-14、-16、-20），其中一项指向 POC 0。
 */
static void
TestJctRpsEDpb16 (void)
{
  static JCT_HEVC_PIC Pics[19];
  int                 Skip = 0;
  int                 Ok;

  g_why[0] = '\0';
  Ok = JctHevcScanPictures ("RPS_E_qualcomm_5", 19u, Pics, &Skip);
  if (Ok != 0) {
    const JCT_HEVC_PIC *P17 = &Pics[17];
    const JCT_HEVC_PIC *P18 = &Pics[18];
    uint32_t            Valid = 0u;
    uint32_t            I;

    for (I = 0u; I < P17->Dpb.Count; I++) {
      Valid += (P17->Dpb.Pic[I].Valid != 0u) ? 1u : 0u;
    }
    Ok = Ok && ExpectI32 ("rps-e frame 17 poc", P17->Poc, 22);
    Ok = Ok && ExpectI32 ("rps-e frame 18 poc", P18->Poc, 20);
    Ok = Ok && ExpectU32 ("rps-e frame 17 dpb pictures", Valid, 15u);
    Ok = Ok && ExpectU32 ("rps-e frame 18 before count", P18->Set.NumBefore, 8u);
    Ok = Ok && ExpectU32 ("rps-e frame 18 before poc 0",
                          (uint32_t)JctSetHas (&P18->Set, P18->Set.StCurrBefore, P18->Set.NumBefore, 0), 1u);
  }
  JvtExpect ("jct-rps-e-dpb16", Ok, Skip);
}

/* ---- POC 的两条规则（8.3.1）与子层非参考图在 DPB 里的去留 ---------------------------------------- */

/* 一张图像的输入：NAL 类型、TemporalId、slice_pic_order_cnt_lsb 与建段给出的 NoRaslOutputFlag；
   Spec 是按第 8.3.1 节推出的 POC，Old 是旧函数（高位取 0 看 no_output_of_prior_pics_flag、
   prevTid0Pic 只排除 TemporalId 不为 0 的图）在同一输入下的 POC。 */
typedef struct {
  uint32_t NalType;
  uint32_t TemporalId;
  uint32_t Lsb;
  uint32_t NoRasl;
  int32_t  Spec;
  int32_t  Old;
} HEPX_PIC;

/*
 * 按表喂一串图像，两种推法各推进一份 prevTid0Pic：HphePocDeriveEx 与 HphePocUpdateEx 比 Spec
 * 列，HphePocDerive 与 HphePocUpdate 比 Old 列（旧函数对同一输入的输出不许变）。PresetMsb、
 * PresetLsb 是起始的 prevTid0Pic。
 */
static int
HepxRun (const HPHE_SPS *Sps, const HEPX_PIC *Pics, uint32_t Count, int32_t PresetMsb,
         int32_t PresetLsb, const char *Prefix)
{
  HPHE_POC_STATE New;
  HPHE_POC_STATE Old;
  HPHE_SLICE     Sl;
  HPHE_ERR       Err;
  char           Field[96];
  int32_t        Poc;
  uint32_t       I;
  int            Ok = 1;

  memset (&New, 0, sizeof (New));
  memset (&Old, 0, sizeof (Old));
  New.PrevTid0PocMsb = PresetMsb;
  New.PrevTid0PocLsb = PresetLsb;
  Old.PrevTid0PocMsb = PresetMsb;
  Old.PrevTid0PocLsb = PresetLsb;
  for (I = 0u; (I < Count) && (Ok != 0); I++) {
    memset (&Sl, 0, sizeof (Sl));
    Sl.NalType             = Pics[I].NalType;
    Sl.TemporalId          = Pics[I].TemporalId;
    Sl.SlicePicOrderCntLsb = Pics[I].Lsb;
    Sl.IrapPicFlag         = ((Pics[I].NalType >= 16u) && (Pics[I].NalType <= 23u)) ? 1u : 0u;
    Sl.IdrPicFlag          = ((Pics[I].NalType == 19u) || (Pics[I].NalType == 20u)) ? 1u : 0u;
    /* 旧函数判"高位取 0"用的是片头的 no_output_of_prior_pics_flag，这几组输入里都是 0。 */
    Sl.NoOutputOfPriorPicsFlag = 0u;
    Poc = 0;
    snprintf (Field, sizeof (Field), "%s new %u", Prefix, (unsigned)I);
    Ok = Ok && ExpectU32 (Field, (uint32_t)HphePocDeriveEx (Sps, &Sl, Pics[I].NoRasl, &New, &Poc, &Err),
                          (uint32_t)HPHE_OK);
    snprintf (Field, sizeof (Field), "%s new %u poc", Prefix, (unsigned)I);
    Ok = Ok && ExpectI32 (Field, Poc, Pics[I].Spec);
    HphePocUpdateEx (&New, &Sl, Poc);
    Poc = 0;
    snprintf (Field, sizeof (Field), "%s old %u", Prefix, (unsigned)I);
    Ok = Ok && ExpectU32 (Field, (uint32_t)HphePocDerive (Sps, &Sl, &Old, &Poc, &Err),
                          (uint32_t)HPHE_OK);
    snprintf (Field, sizeof (Field), "%s old %u poc", Prefix, (unsigned)I);
    Ok = Ok && ExpectI32 (Field, Poc, Pics[I].Old);
    HphePocUpdate (&Old, &Sl, Poc);
  }
  return Ok;
}

/*
 * 第 8.3.1 节的两条：高位取 0 按 NoRaslOutputFlag（IDR、BLA、码流第一张与紧跟 EOS 的 CRA），
 * 与片头的 no_output_of_prior_pics_flag 不是同一条；prevTid0Pic 不取 RASL、RADL 与子层非参考图
 * （SLNR）。前两组取两份真实码流的图像表（NAL 类型、TemporalId 与低位抄自码流），后三组是合成
 * 序列。期望值取自编写者的 `poc_cases.py` 与 `hevc_poc.py`（spec_poc 与 probe_poc 两列）。
 */
static void
TestHevcPocEx (void)
{
  static const HEPX_PIC k_pocA[5] = {
    { 19u, 0u,   0u, 1u,   0,   0 }, /* IDR_W_RADL */
    {  7u, 0u,   9u, 0u,  -7,  -7 }, /* RADL_R：不更新 prevTid0Pic */
    {  1u, 0u,   8u, 0u,   8,  -8 }, /* TRAIL_R */
    {  0u, 0u,   0u, 0u,  16,   0 }, /* TRAIL_N */
    {  0u, 0u,   1u, 0u,   1,   1 }, /* TRAIL_N */
  };
  static const HEPX_PIC k_nutA[7] = {
    { 16u, 0u, 220u, 1u, 220, 220 }, /* BLA_W_RADL */
    {  0u, 0u, 200u, 0u, 200, 200 }, /* RADL_N */
    {  7u, 0u, 190u, 0u, 190, 190 }, /* RADL_R */
    {  0u, 0u, 210u, 0u, 210, 210 }, /* RADL_N */
    { 17u, 0u,  54u, 1u,  54, 310 }, /* BLA_W_LP：BLA 的高位取 0，旧函数取上一张的高位 256 */
    {  7u, 1u,  34u, 0u,  34, 290 }, /* RADL_R，TemporalId 1 */
    {  0u, 1u,  44u, 0u,  44, 300 }, /* RADL_N，TemporalId 1 */
  };
  static const HEPX_PIC k_craEos[1] = { { 21u, 0u, 4u, 1u, 4, 260 } };   /* CRA 紧跟 EOS */
  static const HEPX_PIC k_craMid[1] = { { 21u, 0u, 4u, 0u, 260, 260 } }; /* CRA 不在段首、不紧跟 EOS */
  static const HEPX_PIC k_slnr[3] = {
    { 19u, 0u,   0u, 1u,   0,   0 }, /* IDR_W_RADL */
    {  0u, 0u, 120u, 0u, 120, 120 }, /* TRAIL_N */
    {  1u, 0u, 200u, 0u, -56, 200 }, /* TRAIL_R：200 与 IDR 的 0 相差超过 128，高位取 -256 */
  };
  HPHE_SPS Sps;
  HPHE_PPS Pps;
  int      Ok = 1;

  g_why[0] = '\0';
  HtHevcDefaults (&Sps, &Pps);
  Sps.Log2MaxPocLsbMinus4 = 0u; /* MaxPicOrderCntLsb 16：POC_A_Bossen_3 的 SPS 取 4 */
  Ok = Ok && HepxRun (&Sps, k_pocA, 5u, 0, 0, "hevc-poc-ex poc-a");
  Sps.Log2MaxPocLsbMinus4 = 4u; /* MaxPicOrderCntLsb 256 */
  /* NUT_A_ericsson_5 第 19 张之前，prevTid0Pic 是第 14 张的 CRA（POC 180）。 */
  Ok = Ok && HepxRun (&Sps, k_nutA, 7u, 0, 180, "hevc-poc-ex nut-a");
  Ok = Ok && HepxRun (&Sps, k_craEos, 1u, 0, 200, "hevc-poc-ex cra-eos");
  Ok = Ok && HepxRun (&Sps, k_craMid, 1u, 0, 200, "hevc-poc-ex cra-mid");
  Ok = Ok && HepxRun (&Sps, k_slnr, 3u, 0, 0, "hevc-poc-ex slnr");
  Expect ("hevc-poc-ex", Ok);
}

/* 按真实码流建段后逐张取读数用的一张图像的期望。 */
typedef struct {
  int32_t  Poc;
  uint32_t NoRasl;
  uint32_t Skip;
} HES_WANT;

/*
 * 由文件建段，逐张比对 POC、NoRaslOutputFlag 与"跳过"（与 -scan 用同一个 VcfBuildHevc）。码流
 * 不在时写 SKIP 与路径；比对不符时写第一处不同。返回 1 表示这一段通过。
 */
static int
HesCheckStream (const char *File, const char *Name, const HES_WANT *Want, uint32_t Count,
                uint32_t WantOutput, int *Skip)
{
  VCF_HEVC_SEG Seg;
  char         Path[512];
  char         Reason[512];
  struct _stat St;
  uint32_t     I;
  int          Ok = 0;

  *Skip = 0;
  snprintf (Path, sizeof (Path), "%s/%s", JctStreamDir (), File);
  if (_stat (Path, &St) != 0) {
    *Skip = 1;
    Why ("stream not found: %s (set VDECPROBE_JCT_STREAMS to the extracted JCT-VC directory)", Path);
    return 0;
  }
  memset (&Seg, 0, sizeof (Seg));
  Reason[0] = '\0';
  if (VcfBuildHevc (Path, &Seg, Reason, sizeof (Reason)) != VCF_PASS) {
    Why ("%s: build failed (%s)", Path, Reason);
    VcfHevcFree (&Seg);
    return 0;
  }
  if (Seg.C.FrameCount != Count) {
    Why ("%s: %u picture(s), expected %u", Path, (unsigned)Seg.C.FrameCount, (unsigned)Count);
    VcfHevcFree (&Seg);
    return 0;
  }
  Ok = 1;
  for (I = 0u; (I < Count) && (Ok != 0); I++) {
    const VCS_PICTURE *Pic = &Seg.Pic[I].Pic;

    if (Pic->Poc != Want[I].Poc) {
      Why ("%s: picture %u is POC %d, expected %d", Name, (unsigned)I, (int)Pic->Poc,
           (int)Want[I].Poc);
      Ok = 0;
    } else if (Pic->NoRaslOutputFlag != Want[I].NoRasl) {
      Why ("%s: picture %u NoRaslOutputFlag is %u, expected %u", Name, (unsigned)I,
           (unsigned)Pic->NoRaslOutputFlag, (unsigned)Want[I].NoRasl);
      Ok = 0;
    } else if (Seg.Pic[I].Skip != Want[I].Skip) {
      Why ("%s: picture %u skip is %u, expected %u", Name, (unsigned)I,
           (unsigned)Seg.Pic[I].Skip, (unsigned)Want[I].Skip);
      Ok = 0;
    }
  }
  if ((Ok != 0) && (Seg.C.OutputCount != WantOutput)) {
    Why ("%s: %u output picture(s), expected %u", Name, (unsigned)Seg.C.OutputCount,
         (unsigned)WantOutput);
    Ok = 0;
  }
  VcfHevcFree (&Seg);
  return Ok;
}

/*
 * 真实码流的两份 POC 表按第 8.3.1 节（期望值按 8.3.1 的算式推出）。
 * POC_A_Bossen_3 的 SPS 取 log2_max_pic_order_cnt_lsb 4，五张的 POC 是 0、-7、8、16、1；
 * 第 4 张 TRAIL_N 是 16，因为第 2 张 RADL_R 不作 prevTid0Pic。
 * NUT_A_ericsson_5 的 36 张覆盖 16 种 NAL 类型：第 14 张 CRA 之后的两张 RASL（第 26、27 张）
 * 与 NoRaslOutputFlag 为 1 的 BLA 关联，不解码、不输出，因此输出 34 张。
 */
static void
TestHevcPocExStream (void)
{
  static const HES_WANT k_pocA[5] = {
    {   0, 1u, 0u }, /* IDR_W_RADL */
    {  -7, 0u, 0u }, /* RADL_R */
    {   8, 0u, 0u }, /* TRAIL_R */
    {  16, 0u, 0u }, /* TRAIL_N */
    {   1, 0u, 0u }, /* TRAIL_N */
  };
  static const HES_WANT k_nutA[36] = {
    {   0, 1u, 0u }, {  10, 0u, 0u }, {  20, 0u, 0u }, {  30, 0u, 0u }, /* 0～3：IDR、TRAIL_N、TRAIL_R、TSA_N */
    {  40, 0u, 0u }, {  50, 0u, 0u }, {  60, 0u, 0u }, {  70, 0u, 0u }, /* 4～7 */
    {  80, 0u, 0u }, {  90, 0u, 0u }, { 100, 0u, 0u }, { 110, 0u, 0u }, /* 8～11 */
    { 120, 0u, 0u }, { 130, 0u, 0u }, { 180, 0u, 0u }, { 140, 0u, 0u }, /* 12～15：第 14 张是 CRA */
    { 160, 0u, 0u }, { 150, 0u, 0u }, { 170, 0u, 0u }, { 220, 1u, 0u }, /* 16～19：第 19 张是 BLA_W_RADL */
    { 200, 0u, 0u }, { 190, 0u, 0u }, { 210, 0u, 0u }, {  54, 1u, 0u }, /* 20～23：第 23 张是 BLA_W_LP */
    {  34, 0u, 0u }, {  44, 0u, 0u }, {  24, 0u, 1u }, {  14, 0u, 1u }, /* 24～27：第 26、27 张是跳过的 RASL */
    { 144, 1u, 0u }, { 124, 0u, 0u }, { 134, 0u, 0u }, { 154, 0u, 0u }, /* 28～31 */
    { 234, 1u, 0u }, { 244, 0u, 0u }, {   0, 1u, 0u }, {-120, 0u, 0u }, /* 32～35：BLA_N_LP、TSA_N、IDR、RADL_N */
  };
  int SkipA = 0;
  int SkipN = 0;
  int OkA;
  int OkN;

  g_why[0] = '\0';
  OkA = HesCheckStream ("POC_A_Bossen_3/POC_A_Bossen_3.bin", "POC_A_Bossen_3", k_pocA, 5u, 5u, &SkipA);
  JvtExpect ("hevc-poc-ex-stream-poc-a", OkA, SkipA);
  g_why[0] = '\0';
  OkN = HesCheckStream ("NUT_A_ericsson_5/NUT_A_ericsson_5.bit", "NUT_A_ericsson_5", k_nutA, 36u, 34u,
                        &SkipN);
  JvtExpect ("hevc-poc-ex-stream-nut-a", OkN, SkipN);
}

/*
 * sizeof (HPHE_SLICE) 与 sizeof (HPHE_POC_STATE) 是共享结构的尺寸：d3d12probe、vencprobe 与
 * vkvdec 按值包含 vdecprobe_hevc.h 的结构，改了会让两侧错位。取值是 x64、/MT、/W4 编译出的
 * 现有尺寸；新增内容只放在函数里，不进结构。
 */
static void
TestHevcPocExSize (void)
{
  g_why[0] = '\0';
  Expect ("hevc-poc-ex-size",
          ExpectU32 ("sizeof (HPHE_SLICE)", (uint32_t)sizeof (HPHE_SLICE), 1136u) &&
          ExpectU32 ("sizeof (HPHE_POC_STATE)", (uint32_t)sizeof (HPHE_POC_STATE), 8u));
}

/* 走一段码流时每一张的读数：解码前的 DPB 与表面池、分到的表面号与 VcfHevcDpbForFrame 的结论。 */
typedef struct {
  int32_t       Poc;
  HPHE_DPB      Dpb;
  HPHE_SURFACES Pool;
  uint32_t      Surface;
  uint32_t      Rc;
  HPHE_ERR      Err;
} HES_PIC;

/*
 * 按 -scan 的次序走 NUT_A_ericsson_5 的前 Want 张，只走到 VcfHevcDpbForFrame 或
 * HpheSurfaceAlloc 失败为止。OldRule 为 1 时只让 NAL 类型为奇数或 IRAP 的当前图进 DPB（NAL 类型为奇数或
 * IRAP），为 0 时按 8.1.3 第 4 步（当前图一律进）。失败的那一张也写进 Out（Rc 与 Err），
 * 返回 1 表示走完或走到要的那种失败；码流不在时 *Skip 置 1。
 */
static int
HesWalkNuta (uint32_t Want, int OldRule, HES_PIC *Out, int *Skip)
{
  VCF_HEVC_SEG Seg;
  HPHE_DPB     Dpb;
  HPHE_DPB     RefDpb;
  HPHE_SURFACES Pool;
  HPHE_SLICE   Slice;
  HPHE_ERR     HErr;
  VCS_ERR      VErr;
  uint8_t     *Rbsp = NULL;
  char         Path[512];
  char         Reason[512];
  struct _stat St;
  uint32_t     Frame;
  int          Ok = 0;

  *Skip = 0;
  snprintf (Path, sizeof (Path), "%s/NUT_A_ericsson_5/NUT_A_ericsson_5.bit", JctStreamDir ());
  if (_stat (Path, &St) != 0) {
    *Skip = 1;
    Why ("stream not found: %s (set VDECPROBE_JCT_STREAMS to the extracted JCT-VC directory)", Path);
    return 0;
  }
  memset (&Seg, 0, sizeof (Seg));
  Reason[0] = '\0';
  if (VcfBuildHevc (Path, &Seg, Reason, sizeof (Reason)) != VCF_PASS) {
    Why ("%s: build failed (%s)", Path, Reason);
    VcfHevcFree (&Seg);
    return 0;
  }
  if (Seg.C.FrameCount < Want) {
    Why ("%s: %u picture(s), %u wanted", Path, (unsigned)Seg.C.FrameCount, (unsigned)Want);
    VcfHevcFree (&Seg);
    return 0;
  }
  Rbsp = (uint8_t *)malloc (Seg.C.Bytes + 1u);
  if (Rbsp == NULL) {
    Why ("%s: malloc failed for %u byte(s)", Path, (unsigned)Seg.C.Bytes);
    VcfHevcFree (&Seg);
    return 0;
  }
  memset (Out, 0, (size_t)Want * sizeof (Out[0]));
  HpheDpbClear (&Dpb);
  HpheSurfacesClear (&Pool);
  for (Frame = 0u; Frame < Want; Frame++) {
    const VCS_PICTURE     *Pic = &Seg.Pic[Frame].Pic;
    const VCS_SLICE_RANGE *R = &Pic->Slices[0];
    size_t                 Header = R->StartCode + ((Seg.C.Data[R->StartCode + 2u] == 1u) ? 3u : 4u);
    uint32_t               Surface = 0u;

    Out[Frame].Poc = Pic->Poc;
    Out[Frame].Dpb = Dpb;
    Out[Frame].Pool = Pool;
    if ((uint32_t)VcsHevcParseSlice (Seg.C.Data + Header, R->StartCode + R->Bytes - Header, Rbsp,
                                     Seg.C.Bytes + 1u, (const HPHE_SPS *)Pic->Sps,
                                     (const HPHE_PPS *)Pic->Pps, &Slice, &VErr) != VCS_OK) {
      Why ("%s: picture %u: slice header failed at %s=%u", Path, (unsigned)Frame,
           (VErr.Field != NULL) ? VErr.Field : "?", (unsigned)VErr.Value);
      goto Done;
    }
    Out[Frame].Rc = (uint32_t)VcfHevcDpbForFrame ((const HPHE_SPS *)Pic->Sps, &Slice, Pic->Poc, &Dpb,
                                                 &Pool, 1u, &RefDpb, &HErr);
    Out[Frame].Err = HErr;
    if (Out[Frame].Rc != (uint32_t)HPHE_OK) {
      Ok = 1; /* 用例要的正是这一种失败：读数已记下，不再往后走 */
      goto Done;
    }
    if (HpheSurfaceAlloc (&Pool, &Dpb, &Surface, &HErr) != HPHE_OK) {
      Why ("%s: picture %u: no free surface (%s=%u)", Path, (unsigned)Frame,
           (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
      goto Done;
    }
    Out[Frame].Surface = Surface;
    if ((OldRule != 0) && (((Pic->NalType & 1u) == 0u) && (Pic->NalType < 16u))) {
      HpheSurfaceRelease (&Pool, Surface); /* OldRule 为 1 时这样的图不进 DPB，表面当场释放 */
    } else {
      VcfHevcDpbAdd (&Dpb, &Pool, Surface, Pic->Poc);
    }
  }
  Ok = 1;

Done:
  free (Rbsp);
  VcfHevcFree (&Seg);
  return Ok;
}

/*
 * 子层非参考图留在 DPB（8.1.3 第 4 步）。真实输入取 NUT_A_ericsson_5 的前 4 张：第 1 张是
 * TRAIL_N（TemporalId 0、POC 10），第 3 张是 TSA_N（TemporalId 1、POC 30），它的
 * RefPicSetStCurrBefore 含 POC 10。
 *   - 当前图一律进 DPB：第 3 张在 DPB 里找到 POC 10，返回 HPHE_OK，POC 10 的表面仍占着；
 *   - OldRule 为 1 的规则（NAL 类型为奇数或 IRAP 才进）：第 1 张不进 DPB，第 3 张失败，返回
 *     HPHE_ERR_STATE、字段 RefPicSetStCurrBefore、取值 10，与开工基线 -scan 的
 *     `frame 3: reference set failed at RefPicSetStCurrBefore=10` 逐字对应。
 */
static void
TestHevcDpbSlnr (void)
{
  static HES_PIC Pics[4];
  static HES_PIC Old[4];
  int            Skip = 0;
  uint32_t       D10;
  int            Ok;

  g_why[0] = '\0';
  Ok = HesWalkNuta (4u, 0, Pics, &Skip);
  if (Ok != 0) {
    D10 = JctDpbIndex (&Pics[3].Dpb, 10);
    Ok = Ok && ExpectI32 ("slnr frame 1 poc", Pics[1].Poc, 10);
    Ok = Ok && ExpectI32 ("slnr frame 3 poc", Pics[3].Poc, 30);
    Ok = Ok && ExpectU32 ("slnr frame 3 match", Pics[3].Rc, (uint32_t)HPHE_OK);
    Ok = Ok && ExpectU32 ("slnr frame 3 poc 10 in dpb", (uint32_t)(D10 < HPHE_MAX_DPB), 1u);
    Ok = Ok && ExpectU32 ("slnr frame 3 poc 10 surface kept",
                          Pics[3].Pool.Used[Pics[1].Surface], 1u);
  }
  if (Ok != 0) {
    g_why[0] = '\0';
    Ok = HesWalkNuta (4u, 1, Old, &Skip);
  }
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("slnr old rule frame 3 match", Old[3].Rc, (uint32_t)HPHE_ERR_STATE);
    Ok = Ok && ExpectU32 ("slnr old rule dpb without poc 10",
                          (uint32_t)(JctDpbIndex (&Old[3].Dpb, 10) < HPHE_MAX_DPB), 0u);
    Ok = Ok && ExpectErr ("slnr old rule frame 3 reason", &Old[3].Err, HPHE_ERR_STATE,
                          "RefPicSetStCurrBefore", 10u);
  }
  JvtExpect ("hevc-dpb-slnr", Ok, Skip);
}

/*
 * 表面的两个释放条件：一张图在"已离开 DPB"与"已输出或不输出"两件事都成立时才释放。用扫描
 * 一侧的 VcfHevcDpbForFrame 与 C.5.2 的输出过程各取一件：
 *   - Release 为 1（扫描一侧只有这一件）：下一帧的参考集不含它时它离开 DPB，表面当场释放；
 *   - Release 为 0（文件解码一侧）：离开 DPB 之后表面仍占着，此时它还在输出过程的待输出表里；
 *     码流结束撞出它之后待输出表空了，两件事都成立（vdecprobe_filedec.h 的 VpHevcFileRelease）。
 */
static void
TestHevcDpbSlnrRelease (void)
{
  HPHE_SPS         Sps;
  HPHE_SLICE       Sl;
  HPHE_DPB         Dpb;
  HPHE_DPB         Ref;
  HPHE_SURFACES    Pool;
  HPHE_ERR         Err;
  VCS_ERR          VErr;
  VCS_HEVC_OUTPUT *State;
  VCS_HEVC_STEP   *Step;
  VCS_HEVC_DPB_CFG Cfg;
  VCS_OUT_PIC      A;
  VCS_OUT_PIC      B;
  uint32_t         Surface = 0u;
  uint32_t         E;
  int              Ok = 1;

  g_why[0] = '\0';
  memset (&Sps, 0, sizeof (Sps));
  Sps.Log2MaxPocLsbMinus4 = 4u;
  /* 扫描一侧：Release 为 1。 */
  HpheDpbClear (&Dpb);
  HpheSurfacesClear (&Pool);
  memset (&Sl, 0, sizeof (Sl));
  Sl.NalType = 0u;
  Ok = Ok && ExpectU32 ("slnr release match",
                        (uint32_t)VcfHevcDpbForFrame (&Sps, &Sl, 2, &Dpb, &Pool, 1u, &Ref, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectU32 ("slnr release alloc",
                        (uint32_t)HpheSurfaceAlloc (&Pool, &Dpb, &Surface, &Err), (uint32_t)HPHE_OK);
  VcfHevcDpbAdd (&Dpb, &Pool, Surface, 2);
  Ok = Ok && ExpectU32 ("slnr release in dpb", (uint32_t)(JctDpbIndex (&Dpb, 2) < HPHE_MAX_DPB), 1u);
  /* 下一帧的参考集不含 POC 2：它离开 DPB，表面跟着释放。 */
  Ok = Ok && ExpectU32 ("slnr release next match",
                        (uint32_t)VcfHevcDpbForFrame (&Sps, &Sl, 4, &Dpb, &Pool, 1u, &Ref, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectU32 ("slnr release left dpb", (uint32_t)(JctDpbIndex (&Dpb, 2) < HPHE_MAX_DPB), 0u);
  Ok = Ok && ExpectU32 ("slnr release surface freed", Pool.Used[Surface], 0u);

  /* 文件解码一侧：Release 为 0，表面留到输出之后。 */
  HpheDpbClear (&Dpb);
  HpheSurfacesClear (&Pool);
  Surface = 0u;
  Ok = Ok && ExpectU32 ("slnr hold match",
                        (uint32_t)VcfHevcDpbForFrame (&Sps, &Sl, 2, &Dpb, &Pool, 0u, &Ref, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectU32 ("slnr hold alloc",
                        (uint32_t)HpheSurfaceAlloc (&Pool, &Dpb, &Surface, &Err), (uint32_t)HPHE_OK);
  VcfHevcDpbAdd (&Dpb, &Pool, Surface, 2);
  Ok = Ok && ExpectU32 ("slnr hold next match",
                        (uint32_t)VcfHevcDpbForFrame (&Sps, &Sl, 4, &Dpb, &Pool, 0u, &Ref, &Err),
                        (uint32_t)HPHE_OK);
  Ok = Ok && ExpectU32 ("slnr hold left dpb", (uint32_t)(JctDpbIndex (&Dpb, 2) < HPHE_MAX_DPB), 0u);
  Ok = Ok && ExpectU32 ("slnr hold surface kept", Pool.Used[Surface], 1u);

  State = (VCS_HEVC_OUTPUT *)malloc (sizeof (State[0]));
  Step  = (VCS_HEVC_STEP *)malloc (sizeof (Step[0]));
  if ((State == NULL) || (Step == NULL)) {
    Why ("malloc failed for the output state (%u + %u bytes)", (unsigned)sizeof (State[0]),
         (unsigned)sizeof (Step[0]));
    Ok = 0;
  }
  if (Ok != 0) {
    memset (&Cfg, 0, sizeof (Cfg));
    Cfg.MaxNumReorderPics = 2u;
    Cfg.MaxDecPicBuffering = 16u;
    VcsHevcOutputInit (State, &Cfg);
    /* 重排 2：两张都在待输出表里，POC 2 这一张还没有轮到输出。 */
    memset (&A, 0, sizeof (A));
    A.Kind = VCS_PIC_KIND_TRAIL;
    A.Poc = 2;
    A.PicOutputFlag = 1u;
    B = A;
    B.Poc = 4;
    Ok = Ok && ExpectU32 ("slnr hold out a",
                          (uint32_t)VcsHevcOutputStep (State, &A, 0u, Step, &VErr), (uint32_t)VCS_OK);
    Ok = Ok && ExpectU32 ("slnr hold out b",
                          (uint32_t)VcsHevcOutputStep (State, &B, 1u, Step, &VErr), (uint32_t)VCS_OK);
    Ok = Ok && ExpectU32 ("slnr hold pending", State->PendingCount, 2u);
    Ok = Ok && ExpectU32 ("slnr hold not yet output", (uint32_t)(State->PendingCount != 0u), 1u);
    Ok = Ok && ExpectU32 ("slnr hold flush",
                          (uint32_t)VcsHevcOutputFlush (State, Step, &VErr), (uint32_t)VCS_OK);
    Ok = Ok && ExpectU32 ("slnr hold flushed count", Step->EmitCount, 2u);
    Ok = Ok && ExpectU32 ("slnr hold output done", State->PendingCount, 0u);
    /* 撞出的第一张是 POC 2（POC 最小）：两件事都成立之后表面才由调用方释放。 */
    E = Step->Emit[0];
    Ok = Ok && ExpectU32 ("slnr hold first emitted", E, 0u);
    HpheSurfaceRelease (&Pool, Surface);
    Ok = Ok && ExpectU32 ("slnr hold released after output", Pool.Used[Surface], 0u);
  }
  free (State);
  free (Step);
  JvtExpect ("hevc-dpb-slnr-release", Ok, 0);
}

/*
 * RAP_A_docomo_6 第 88 幅（码流内的图像序号，从 0 计）的片头显式给出短期集合并按 SPS 的 st[0]
 * 做帧间预测（7.4.8）。期望取自码流实测（对照台查证时逐位解出的片头）：delta_idx_minus1 10、
 * deltaRps 4、参考集合 st[0] 有 4 项（NumDeltaRef 4），used_by_curr_pic_flag 与 use_delta_flag
 * 都是 1 1 0 0 0（后三项的 use_delta_flag 读到 0），推出的本帧集合 S0 为 (-4,1)(-6,1)、S1 为空。
 * HPHE_SLICE 存下的两组标志供 -scan -regs -mem 的 DUMPRPS 行使用。
 */
static void
TestJctRapaInterRps (void)
{
  static const uint32_t k_flags[5] = { 1u, 1u, 0u, 0u, 0u };
  VCF_HEVC_SEG Seg;
  HPHE_SLICE   Slice;
  VCS_ERR      VErr;
  uint8_t     *Rbsp = NULL;
  char         Path[512];
  char         Reason[512];
  char         Field[64];
  struct _stat St;
  uint32_t     Rc;
  uint32_t     J;
  int          Ok = 0;

  g_why[0] = '\0';
  snprintf (Path, sizeof (Path), "%s/RAP_A_docomo_6/RAP_A_docomo_6.bit", JctStreamDir ());
  if (_stat (Path, &St) != 0) {
    Why ("stream not found: %s (set VDECPROBE_JCT_STREAMS to the extracted JCT-VC directory)", Path);
    JvtExpect ("jct-rapa-inter-rps", 0, 1);
    return;
  }
  memset (&Seg, 0, sizeof (Seg));
  Reason[0] = '\0';
  Rc = VcfBuildHevc (Path, &Seg, Reason, sizeof (Reason));
  if (Rc != VCF_PASS) {
    Why ("%s: build returned %u (%s)", Path, (unsigned)Rc, Reason);
  } else if (Seg.C.FrameCount <= 88u) {
    Why ("%s: %u picture(s), picture 88 wanted", Path, (unsigned)Seg.C.FrameCount);
  } else if ((Rbsp = (uint8_t *)malloc (Seg.C.Bytes + 1u)) == NULL) {
    Why ("%s: malloc failed for %u byte(s)", Path, (unsigned)Seg.C.Bytes);
  } else {
    const VCS_PICTURE     *Pic = &Seg.Pic[88].Pic;
    const VCS_SLICE_RANGE *R = &Pic->Slices[0];
    size_t                 Header = R->StartCode + ((Seg.C.Data[R->StartCode + 2u] == 1u) ? 3u : 4u);

    Rc = (uint32_t)VcsHevcParseSlice (Seg.C.Data + Header, R->StartCode + R->Bytes - Header, Rbsp,
                                      Seg.C.Bytes + 1u, (const HPHE_SPS *)Pic->Sps,
                                      (const HPHE_PPS *)Pic->Pps, &Slice, &VErr);
    if (Rc != VCS_OK) {
      Why ("%s: picture 88: slice header failed at %s=%u", Path, (VErr.Field != NULL) ? VErr.Field : "?",
           (unsigned)VErr.Value);
    } else {
      Ok = 1;
      Ok = Ok && ExpectU32 ("rapa 88 sps flag", Slice.ShortTermRefPicSetSpsFlag, 0u);
      Ok = Ok && ExpectU32 ("rapa 88 inter pred", Slice.InterRefPicSetPredictionFlag, 1u);
      Ok = Ok && ExpectU32 ("rapa 88 delta_idx_minus1", Slice.DeltaIdxMinus1, 10u);
      Ok = Ok && ExpectI32 ("rapa 88 delta_rps", Slice.DeltaRps, 4);
      Ok = Ok && ExpectU32 ("rapa 88 num_delta", Slice.NumDeltaRef, 4u);
      for (J = 0u; J < 5u; J++) {
        snprintf (Field, sizeof (Field), "rapa 88 used_by_curr_pic_flag[%u]", (unsigned)J);
        Ok = Ok && ExpectU32 (Field, Slice.UsedByCurrPicFlag[J], k_flags[J]);
        snprintf (Field, sizeof (Field), "rapa 88 use_delta_flag[%u]", (unsigned)J);
        Ok = Ok && ExpectU32 (Field, Slice.UseDeltaFlag[J], k_flags[J]);
      }
      Ok = Ok && ExpectU32 ("rapa 88 s0 count", Slice.ShortTermRps.NumNegative, 2u);
      Ok = Ok && ExpectU32 ("rapa 88 s1 count", Slice.ShortTermRps.NumPositive, 0u);
      Ok = Ok && ExpectI32 ("rapa 88 s0[0]", Slice.ShortTermRps.DeltaPocS0[0], -4);
      Ok = Ok && ExpectU32 ("rapa 88 s0[0] used", Slice.ShortTermRps.UsedS0[0], 1u);
      Ok = Ok && ExpectI32 ("rapa 88 s0[1]", Slice.ShortTermRps.DeltaPocS0[1], -6);
      Ok = Ok && ExpectU32 ("rapa 88 s0[1] used", Slice.ShortTermRps.UsedS0[1], 1u);
    }
  }
  free (Rbsp);
  VcfHevcFree (&Seg);
  JvtExpect ("jct-rapa-inter-rps", Ok, 0);
}

/*
 * 内置 pcm-1920x1080 的 SPS：生成器按 1920x1080 建 I_PCM 关键帧，编码高 1088 行（68 个
 * 宏块），SPS 末尾裁剪 4 个单位（色度 4:2:0 的 CropUnitY 为 2，共 8 行）。取码流里第一段
 * SPS NAL 经 VphParseSpsNal 解析，核对哈希用的可见尺寸是 1920x1080。
 */
static void
TestConfH264Crop (void)
{
  VPG_SEQ Seq;
  uint8_t *Key = NULL;
  uint8_t *Rbsp = NULL;
  size_t   Need = 0u;
  size_t   Len = 0u;
  size_t   Pos = 0u;
  VPH_SPS  Sps;
  VPH_NAL  Nal;
  int      Found = 0;
  int      Rc;
  int      Ok = 1;

  memset (&Sps, 0, sizeof (Sps));
  if (VpgSeqInit (&Seq, 1920u, 1080u) != VPG_OK) {
    Why ("VpgSeqInit(1920, 1080) failed");
    Expect ("conf-h264-crop", 0);
    return;
  }
  VpgBuildKeyframe (&Seq, NULL, 0, &Need);
  Key  = (uint8_t *)malloc (Need);
  Rbsp = (uint8_t *)malloc (Need + 1u);
  if ((Key == NULL) || (Rbsp == NULL)) {
    Why ("malloc failed for the %u-byte keyframe", (unsigned)Need);
    free (Key);
    free (Rbsp);
    Expect ("conf-h264-crop", 0);
    return;
  }
  if (VpgBuildKeyframe (&Seq, Key, Need, &Len) != VPG_OK) {
    Why ("the 1920x1080 keyframe could not be generated");
    free (Key);
    free (Rbsp);
    Expect ("conf-h264-crop", 0);
    return;
  }
  while (VphNextNal (Key, Len, &Pos, &Nal) != 0) {
    if ((Key[Nal.Header] & 0x1Fu) == 7u) {
      Found = 1;
      break;
    }
  }
  if (Found == 0) {
    Why ("the keyframe has no SPS NAL unit");
    Ok = 0;
  } else {
    Rc = VphParseSpsNal (Key + Nal.Header, Nal.End - Nal.Header, Rbsp, Len + 1u, &Sps);
    if (Rc != VPH_OK) {
      Why ("VphParseSpsNal returned %d", Rc);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    VDC_RECT Rect;

    VdcCropRectH264 (Sps.Width, Sps.Height, Sps.CropUnitX, Sps.CropUnitY,
                     Sps.FrameCropLeftOffset, Sps.FrameCropTopOffset, &Rect);
    Ok = Ok && ExpectU32 ("h264 coded mb height", Sps.FrameHeightInMbs, 68u);
    Ok = Ok && ExpectU32 ("h264 crop bottom offset", Sps.FrameCropBottomOffset, 4u);
    Ok = Ok && ExpectU32 ("h264 visible width", Sps.Width, 1920u);
    Ok = Ok && ExpectU32 ("h264 visible height", Sps.Height, 1080u);
    Ok = Ok && ExpectU32 ("h264 crop rect left", Rect.Left, 0u);
    Ok = Ok && ExpectU32 ("h264 crop rect top", Rect.Top, 0u);
    Ok = Ok && ExpectU32 ("h264 crop rect width", Rect.Width, 1920u);
    Ok = Ok && ExpectU32 ("h264 crop rect height", Rect.Height, 1080u);
  }
  free (Key);
  free (Rbsp);
  Expect ("conf-h264-crop", Ok);
}

/*
 * 内置 hevc-main-320x240 的参数集：编码尺寸 320x256，一致性窗口的下偏移 8（色度 4:2:0
 * 每单位两行），可见 320x240。参数集取向量头的字节，拆 NAL 后经 HpheParseSpsNal 解析。
 */
static void
TestConfHevcCrop (void)
{
  const VDVH_SEGMENT *V = &k_vdvh_segments[0];
  HPHE_NAL  Nals[8];
  HPHE_SPS  Sps;
  HPHE_ERR  HErr;
  uint8_t  *Rbsp = NULL;
  uint32_t  Count = 0u;
  uint32_t  SpsIndex = 0u;
  uint32_t  PpsIndex = 0u;
  uint32_t  Width;
  uint32_t  Height;
  int       Rc;
  int       Ok = 1;

  memset (Nals, 0, sizeof (Nals));
  memset (&Sps, 0, sizeof (Sps));
  memset (&HErr, 0, sizeof (HErr));
  Rbsp = (uint8_t *)malloc (V->ParamsBytes + 1u);
  if (Rbsp == NULL) {
    Why ("malloc failed for the %u-byte parameter set", (unsigned)V->ParamsBytes);
    Expect ("conf-hevc-crop", 0);
    return;
  }
  Rc = HpheSplitAnnexB (V->Params, V->ParamsBytes, Nals, (uint32_t)(sizeof (Nals) / sizeof (Nals[0])),
                        &Count, &HErr);
  if (Rc != HPHE_OK) {
    Why ("HpheSplitAnnexB returned %d at %s=%u", Rc, (HErr.Field != NULL) ? HErr.Field : "?",
         (unsigned)HErr.Value);
    Ok = 0;
  } else if (HpheFindParamSet (Nals, Count, &SpsIndex, &PpsIndex) == 0) {
    Why ("the parameter set has no SPS and PPS pair");
    Ok = 0;
  } else {
    Rc = HpheParseSpsNal (V->Params + Nals[SpsIndex].Header,
                          Nals[SpsIndex].End - Nals[SpsIndex].Header, Rbsp, V->ParamsBytes + 1u,
                          &Sps, &HErr);
    if (Rc != HPHE_OK) {
      Why ("HpheParseSpsNal returned %d at %s=%u", Rc,
           (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    VDC_RECT Rect;

    VdcCropRectHevc (Sps.Width, Sps.Height, Sps.ChromaFormatIdc, Sps.SeparateColourPlaneFlag,
                     Sps.ConfWinLeftOffset, Sps.ConfWinRightOffset, Sps.ConfWinTopOffset,
                     Sps.ConfWinBottomOffset, &Rect);
    Width  = Rect.Width;
    Height = Rect.Height;
    Ok = Ok && ExpectU32 ("hevc coded height", Sps.Height, 256u);
    Ok = Ok && ExpectU32 ("hevc conformance window bottom", Sps.ConfWinBottomOffset, 8u);
    Ok = Ok && ExpectU32 ("hevc visible width", Width, 320u);
    Ok = Ok && ExpectU32 ("hevc visible height", Height, 240u);
    Ok = Ok && ExpectU32 ("hevc crop rect left", Rect.Left, 0u);
    Ok = Ok && ExpectU32 ("hevc crop rect top", Rect.Top, 0u);
  }
  free (Rbsp);
  Expect ("conf-hevc-crop", Ok);
}

/*
 * 自制 HEVC 码流（Main、yuv420p、编码 416×240、可见 412×236）的 SPS：四边
 * conf_win_*_offset 都是 1，色度 4:2:0 时 SubWidthC、SubHeightC 各为 2，因此裁剪矩形从
 * 亮度 (2, 2) 起、尺寸 412×236。SPS 的 NAL 字节取自这一段码流的第一个 SPS（NAL
 * 类型 33，41 字节），由 vdecprobe_confwin_gen.py 写进向量头。
 */
static void
TestConfHevcCropConfwin (void)
{
  uint8_t  *Rbsp = NULL;
  HPHE_SPS  Sps;
  HPHE_ERR  HErr;
  VDC_RECT  Rect;
  int       Rc;
  int       Ok = 1;

  memset (&Sps, 0, sizeof (Sps));
  memset (&HErr, 0, sizeof (HErr));
  Rbsp = (uint8_t *)malloc (VDC_CONFWIN_SPS_BYTES + 1u);
  if (Rbsp == NULL) {
    Why ("malloc failed for the %u-byte SPS", (unsigned)VDC_CONFWIN_SPS_BYTES);
    Expect ("conf-hevc-confwin-crop", 0);
    return;
  }
  Rc = HpheParseSpsNal (k_vdc_confwin_sps, VDC_CONFWIN_SPS_BYTES, Rbsp, VDC_CONFWIN_SPS_BYTES + 1u, &Sps, &HErr);
  if (Rc != HPHE_OK) {
    Why ("HpheParseSpsNal returned %d at %s=%u", Rc, (HErr.Field != NULL) ? HErr.Field : "?",
         (unsigned)HErr.Value);
    Ok = 0;
  }
  if (Ok != 0) {
    VdcCropRectHevc (Sps.Width, Sps.Height, Sps.ChromaFormatIdc, Sps.SeparateColourPlaneFlag,
                     Sps.ConfWinLeftOffset, Sps.ConfWinRightOffset, Sps.ConfWinTopOffset,
                     Sps.ConfWinBottomOffset, &Rect);
    Ok = Ok && ExpectU32 ("confwin coded width", Sps.Width, 416u);
    Ok = Ok && ExpectU32 ("confwin coded height", Sps.Height, 240u);
    Ok = Ok && ExpectU32 ("confwin left offset", Sps.ConfWinLeftOffset, 1u);
    Ok = Ok && ExpectU32 ("confwin right offset", Sps.ConfWinRightOffset, 1u);
    Ok = Ok && ExpectU32 ("confwin top offset", Sps.ConfWinTopOffset, 1u);
    Ok = Ok && ExpectU32 ("confwin bottom offset", Sps.ConfWinBottomOffset, 1u);
    Ok = Ok && ExpectU32 ("confwin crop rect left", Rect.Left, 2u);
    Ok = Ok && ExpectU32 ("confwin crop rect top", Rect.Top, 2u);
    Ok = Ok && ExpectU32 ("confwin crop rect width", Rect.Width, 412u);
    Ok = Ok && ExpectU32 ("confwin crop rect height", Rect.Height, 236u);
  }
  free (Rbsp);
  Expect ("conf-hevc-confwin-crop", Ok);
}

/*
 * 场编码的 SPS：ChromaFormatIdc 为 1、frame_mbs_only_flag 为 0 时 CropUnitY 是
 * SubHeightC × (2 - frame_mbs_only_flag) = 4，上偏移 1 个单位因此是亮度第 4 行。字段取值是
 * VphParseSpsNal 对这样一份 SPS 算出的结果，这里直接给结构，单测核 CropUnitY 的乘法。
 */
static void
TestConfH264CropField (void)
{
  VPH_SPS  Sps;
  VDC_RECT Rect;
  int      Ok = 1;

  memset (&Sps, 0, sizeof (Sps));
  Sps.ChromaFormatIdc     = 1u;
  Sps.FrameMbsOnlyFlag    = 0u;
  Sps.CropUnitX           = 2u;
  Sps.CropUnitY           = 4u;
  Sps.FrameCropLeftOffset = 0u;
  Sps.FrameCropTopOffset  = 1u;
  Sps.FrameCropBottomOffset = 2u;
  Sps.Width               = 1920u;
  Sps.Height              = 1080u;
  VdcCropRectH264 (Sps.Width, Sps.Height, Sps.CropUnitX, Sps.CropUnitY,
                   Sps.FrameCropLeftOffset, Sps.FrameCropTopOffset, &Rect);
  Ok = Ok && ExpectU32 ("field crop rect left", Rect.Left, 0u);
  Ok = Ok && ExpectU32 ("field crop rect top", Rect.Top, 4u);
  Ok = Ok && ExpectU32 ("field crop rect width", Rect.Width, 1920u);
  Ok = Ok && ExpectU32 ("field crop rect height", Rect.Height, 1080u);
  Expect ("conf-h264-crop-field", Ok);
}

/*
 * 裁剪直接取像素：8×8 的 NV12 表面，亮度第 y 行第 x 个样本的值为 y × 8 + x，色度同样按
 * 4 行 8 列的 U、V 交错排、值取 y × 8 + x。矩形 (2, 2, 4, 4)，亮度第一行应是
 * 18、19、20、21；整帧的摘要还应等于把这块 4×4 单独排成 NV12 后算的摘要。
 */
static void
TestConfCropPixels (void)
{
  uint8_t   Surface[8u * 8u + 8u * 4u];
  uint8_t   Copy[4u * 4u + 2u * 4u];
  VDC_FRAME Whole;
  VDC_FRAME View;
  VDC_FRAME Direct;
  VDC_RECT  Rect;
  VDC_HASH  Hash;
  uint8_t   D1[VPA_MD5_DIGEST_BYTES];
  uint8_t   D2[VPA_MD5_DIGEST_BYTES];
  uint32_t  Y;
  uint32_t  X;
  int       Ok = 1;

  for (Y = 0u; Y < 8u; Y++) {
    for (X = 0u; X < 8u; X++) {
      Surface[Y * 8u + X] = (uint8_t)(Y * 8u + X);
    }
  }
  for (Y = 0u; Y < 4u; Y++) {
    for (X = 0u; X < 8u; X++) {
      Surface[64u + Y * 8u + X] = (uint8_t)(Y * 8u + X);
    }
  }
  memset (&Whole, 0, sizeof (Whole));
  Whole.Luma   = Surface;
  Whole.Chroma = Surface + 64u;
  Whole.Stride = 8u;
  Whole.Width  = 8u;
  Whole.Height = 8u;
  Whole.Layout = VDC_LAYOUT_NV12;
  Rect.Left    = 2u;
  Rect.Top     = 2u;
  Rect.Width   = 4u;
  Rect.Height  = 4u;
  VdcFrameCrop (&Whole, &Rect, &View);
  Ok = Ok && ExpectU32 ("crop view width", View.Width, 4u);
  Ok = Ok && ExpectU32 ("crop view height", View.Height, 4u);
  Ok = Ok && ExpectU32 ("crop view stride", View.Stride, 8u);
  Ok = Ok && ExpectU32 ("crop view luma row 0 byte 0", View.Luma[0], 18u);
  Ok = Ok && ExpectU32 ("crop view luma row 0 byte 1", View.Luma[1], 19u);
  Ok = Ok && ExpectU32 ("crop view luma row 0 byte 2", View.Luma[2], 20u);
  Ok = Ok && ExpectU32 ("crop view luma row 0 byte 3", View.Luma[3], 21u);
  Ok = Ok && ExpectU32 ("crop view chroma row 0 byte 0", View.Chroma[0], 10u);
  Ok = Ok && ExpectU32 ("crop view chroma row 0 byte 1", View.Chroma[1], 11u);

  /* 同一块 4×4 单独排成 NV12：亮度取裁剪后的四行，色度取 (1, 1) 起的两行 4 个字节。两块
     内容相同时摘要必须相同，证明裁剪取的就是这四个字节起的那一块。 */
  for (Y = 0u; Y < 4u; Y++) {
    for (X = 0u; X < 4u; X++) {
      Copy[Y * 4u + X] = Surface[(2u + Y) * 8u + 2u + X];
    }
  }
  for (Y = 0u; Y < 2u; Y++) {
    for (X = 0u; X < 4u; X++) {
      Copy[16u + Y * 4u + X] = Surface[64u + (1u + Y) * 8u + 2u + X];
    }
  }
  memset (&Direct, 0, sizeof (Direct));
  Direct.Luma   = Copy;
  Direct.Chroma = Copy + 16u;
  Direct.Stride = 4u;
  Direct.Width  = 4u;
  Direct.Height = 4u;
  Direct.Layout = VDC_LAYOUT_NV12;

  VdcHashInit (&Hash);
  VdcHashFrame (&Hash, &View, D1);
  VdcHashFrame (&Hash, &Direct, D2);
  if (memcmp (D1, D2, sizeof (D1)) != 0) {
    Why ("the cropped view and the copied 4x4 frame hash differently");
    Ok = 0;
  }
  Expect ("conf-crop-first-row", Ok);
}

/*
 * 第 0 帧的裁剪摘要：自制的 HEVC 码流（vdecprobe_confwin_vectors.h，四边
 * conf_win_*_offset 都是 1、编码 416x240、可见 412x236），参照解码器是 ffmpeg 的 HEVC
 * 解码器（N-129046，-flags2 +ignorecrop 关掉裁剪窗口），单测里把色度交错成 NV12。
 * 期望：矩形 (2, 2, 412, 236) 与 (0, 0, 412, 236) 的摘要各是本文件里的两个常量，两者不同
 * （旧版探针按 (0, 0) 取起点，所以这一档也要核）。开发板解出的第 0 帧要与 (2, 2) 那一档
 * 相同，换向量之后第一次上板要重取读数。
 */
static void
TestConfConfwinFrame (void)
{
  const size_t  Chroma = (size_t)(VDC_CONFWIN_HEIGHT / 2u) * (VDC_CONFWIN_WIDTH / 2u);
  uint8_t      *Nv12 = NULL;
  VDC_FRAME     Whole;
  VDC_FRAME     View;
  VDC_RECT      Rect;
  VDC_HASH      Hash;
  uint8_t       Digest[VPA_MD5_DIGEST_BYTES];
  char          Hex[VPA_MD5_HEX_BYTES];
  uint32_t      Row;
  uint32_t      Col;
  int           Ok = 1;

  Nv12 = (uint8_t *)malloc (VDC_CONFWIN_BYTES);
  if (Nv12 == NULL) {
    Why ("malloc failed for the %u-byte NV12 frame", (unsigned)VDC_CONFWIN_BYTES);
    Expect ("conf-confwin-f0-crop", 0);
    return;
  }
  memcpy (Nv12, k_vdc_confwin_f0_416, (size_t)VDC_CONFWIN_WIDTH * VDC_CONFWIN_HEIGHT);
  for (Row = 0u; Row < (VDC_CONFWIN_HEIGHT / 2u); Row++) {
    const uint8_t *U = k_vdc_confwin_f0_416 + (size_t)VDC_CONFWIN_WIDTH * VDC_CONFWIN_HEIGHT +
                       (size_t)Row * (VDC_CONFWIN_WIDTH / 2u);
    const uint8_t *V = U + Chroma;

    for (Col = 0u; Col < (VDC_CONFWIN_WIDTH / 2u); Col++) {
      Nv12[(size_t)VDC_CONFWIN_WIDTH * VDC_CONFWIN_HEIGHT + (size_t)Row * VDC_CONFWIN_WIDTH + Col * 2u] = U[Col];
      Nv12[(size_t)VDC_CONFWIN_WIDTH * VDC_CONFWIN_HEIGHT + (size_t)Row * VDC_CONFWIN_WIDTH + Col * 2u + 1u] = V[Col];
    }
  }
  memset (&Whole, 0, sizeof (Whole));
  Whole.Luma   = Nv12;
  Whole.Chroma = Nv12 + (size_t)VDC_CONFWIN_WIDTH * VDC_CONFWIN_HEIGHT;
  Whole.Stride = VDC_CONFWIN_WIDTH;
  Whole.Width  = VDC_CONFWIN_WIDTH;
  Whole.Height = VDC_CONFWIN_HEIGHT;
  Whole.Layout = VDC_LAYOUT_NV12;

  Rect.Left   = 2u;
  Rect.Top    = 2u;
  Rect.Width  = 412u;
  Rect.Height = 236u;
  VdcHashInit (&Hash);
  VdcFrameCrop (&Whole, &Rect, &View);
  VdcHashFrame (&Hash, &View, Digest);
  VpaMd5Hex (Digest, Hex);
  if (strcmp (Hex, VDC_CONFWIN_MD5_CROP22) != 0) {
    Why ("the (2, 2, 412, 236) crop has md5 %s, expected %s", Hex, VDC_CONFWIN_MD5_CROP22);
    Ok = 0;
  }

  Rect.Left   = 0u;
  Rect.Top    = 0u;
  VdcFrameCrop (&Whole, &Rect, &View);
  VdcHashFrame (&Hash, &View, Digest);
  VpaMd5Hex (Digest, Hex);
  if (strcmp (Hex, VDC_CONFWIN_MD5_CROP00) != 0) {
    Why ("the (0, 0, 412, 236) crop has md5 %s; the board measured %s", Hex, VDC_CONFWIN_MD5_CROP00);
    Ok = 0;
  }
  free (Nv12);
  Expect ("conf-confwin-f0-crop", Ok);
}

/*
 * 裁剪起点在一行里的位偏移：NV12 与 P010 的样本按整字节排，任何左偏移都可以；RK 紧凑
 * 10 位的亮度起点是 Left × 10 位，色度是 U、V 交错的样本串、从第 Left 个交错样本起
 * （色度第 Left / 2 列），也是 Left × 10 位。两者都是 8 的整数倍才能按指针前移：Left 为 4
 * 的倍数时可以（Left 为 4 与 8 时都是 40 位与 80 位），Left 为 2 时是 20 位，不行。
 */
static void
TestConfCropAligned (void)
{
  uint32_t LumaBit = 0u;
  uint32_t ChromaBit = 0u;
  int      Ok = 1;

  if (VdcCropByteAligned (VDC_LAYOUT_NV12, 2u, &LumaBit, &ChromaBit) == 0) {
    Why ("NV12 at left 2 is not aligned");
    Ok = 0;
  }
  Ok = Ok && ExpectU32 ("nv12 left 2 luma bit", LumaBit, 0u);
  if (VdcCropByteAligned (VDC_LAYOUT_P010, 2u, &LumaBit, &ChromaBit) == 0) {
    Why ("P010 at left 2 is not aligned");
    Ok = 0;
  }
  if (VdcCropByteAligned (VDC_LAYOUT_RK10, 2u, &LumaBit, &ChromaBit) != 0) {
    Why ("RK10 at left 2 is aligned, the luma start is not on a byte boundary");
    Ok = 0;
  }
  Ok = Ok && ExpectU32 ("rk10 left 2 luma bit", LumaBit, 20u);
  Ok = Ok && ExpectU32 ("rk10 left 2 chroma bit", ChromaBit, 20u);
  if (VdcCropByteAligned (VDC_LAYOUT_RK10, 4u, &LumaBit, &ChromaBit) == 0) {
    Why ("RK10 at left 4 is not aligned, both starts are 40 bits");
    Ok = 0;
  }
  Ok = Ok && ExpectU32 ("rk10 left 4 luma bit", LumaBit, 40u);
  Ok = Ok && ExpectU32 ("rk10 left 4 chroma bit", ChromaBit, 40u);
  if (VdcCropByteAligned (VDC_LAYOUT_RK10, 8u, &LumaBit, &ChromaBit) == 0) {
    Why ("RK10 at left 8 is not aligned");
    Ok = 0;
  }
  Ok = Ok && ExpectU32 ("rk10 left 8 luma bit", LumaBit, 80u);
  Ok = Ok && ExpectU32 ("rk10 left 8 chroma bit", ChromaBit, 80u);
  Expect ("conf-crop-byte-aligned", Ok);
}

/*
 * RK 紧凑 10 位的色度是一行 10 位样本、U、V 交错：裁剪左为 Left 个亮度样本时，色度从第
 * Left 个交错样本起（色度第 Left / 2 列），不是从第 Left / 2 个样本起。Left 为 8 时亮度与
 * 色度的字节起点因此都是 10 × 8 / 8 = 10 字节。表面按 16 个亮度样本一行（20 字节）排。
 */
static void
TestConfCropRk10 (void)
{
  uint8_t   Surface[96];
  VDC_FRAME Whole;
  VDC_FRAME View;
  VDC_RECT  Rect;
  int       Ok = 1;

  memset (Surface, 0, sizeof (Surface));
  memset (&Whole, 0, sizeof (Whole));
  Whole.Luma   = Surface;
  Whole.Chroma = Surface + 40u;
  Whole.Stride = 20u;
  Whole.Width  = 16u;
  Whole.Height = 2u;
  Whole.Layout = VDC_LAYOUT_RK10;
  Rect.Left    = 8u;
  Rect.Top     = 0u;
  Rect.Width   = 8u;
  Rect.Height  = 2u;
  VdcFrameCrop (&Whole, &Rect, &View);
  if (View.Luma != (Surface + 10u)) {
    Why ("the rk10 luma starts at byte %u, expected 10", (unsigned)(size_t)(View.Luma - Surface));
    Ok = 0;
  }
  if (View.Chroma != (Surface + 50u)) {
    Why ("the rk10 chroma starts at byte %u, expected 50", (unsigned)(size_t)(View.Chroma - Surface));
    Ok = 0;
  }
  Ok = Ok && ExpectU32 ("rk10 crop width", View.Width, 8u);
  Ok = Ok && ExpectU32 ("rk10 crop stride", View.Stride, 20u);
  Expect ("conf-crop-rk10", Ok);
}

/* 三段内置向量各按"文件"建一次段（缓冲取向量头里的字节）。 */
static void
TestConfBuildVectors (void)
{
  int H264;
  int Hevc;
  int Vp9;

  g_why[0] = '\0';
  H264 = ConfBuildH264Vector ();
  Expect ("conf-build-h264-vector", H264);
  Hevc = ConfBuildHevcVector ();
  Expect ("conf-build-hevc-vector", Hevc);
  Vp9  = ConfBuildVp9Vector ();
  Expect ("conf-build-vp9-vector", Vp9);
  Expect ("conf-build-vectors", ((H264 != 0) && (Hevc != 0) && (Vp9 != 0)) ? 1 : 0);
}

/* ---- 建段：按附录 C.4 排输出次序、丢弃与不存在帧（conf-build-h264-*） ------------------------------- */

/* 一段合成码流里的一张帧图：frame_num、pic_order_cnt_lsb、是否 IDR、IDR 的
   no_output_of_prior_pics_flag、是否参考片，以及参考标记命令表（Ops 为 NULL 时 adaptive 标志写 0，
   Args 给每条命令带的两个参数）。 */
typedef struct {
  uint32_t        FrameNum;
  uint32_t        PocLsb;
  uint32_t        Idr;
  uint32_t        NoPrior;
  uint32_t        Ref;
  const uint32_t *Ops;
  const uint32_t (*Args)[2];
} CONF_PIC;

/*
 * 写一段测试码流：参数集（Baseline、POC 类型 0、无加权表）与 Count 张帧图。片头按 SPS 的
 * log2_max_frame_num_minus4 与 log2_max_pic_order_cnt_lsb_minus4 写 frame_num 与
 * pic_order_cnt_lsb；参考表修改不出现，参考标记命令表按 Ops 写。返回字节数，0 表示写不下。
 */
static size_t
BuildConfStream (const VPH_SPS *Sps, const VPH_PPS *Pps, const CONF_PIC *Pics, uint32_t Count,
                 uint8_t *Buf, size_t Cap)
{
  VPG_WRITER W;
  uint32_t   I;

  VpgInit (&W, Buf, Cap);
  VpgBeginNal (&W, 0x67u);
  VpgPutBits (&W, 66u, 8);                    /* profile_idc：Baseline */
  VpgPutBits (&W, 0u, 8);                     /* constraint_set0～5 */
  VpgPutBits (&W, 40u, 8);                    /* level_idc */
  VpgPutUe (&W, Sps->SpsId);
  VpgPutUe (&W, Sps->Log2MaxFrameNumMinus4);
  VpgPutUe (&W, Sps->PicOrderCntType);
  if (Sps->PicOrderCntType == 0u) {
    VpgPutUe (&W, Sps->Log2MaxPicOrderCntLsbMinus4);
  }
  VpgPutUe (&W, Sps->MaxNumRefFrames);
  VpgPutBits (&W, Sps->GapsInFrameNumValueAllowedFlag, 1);
  VpgPutUe (&W, Sps->PicWidthInMbs - 1u);
  VpgPutUe (&W, Sps->FrameHeightInMbs - 1u);
  VpgPutBits (&W, Sps->FrameMbsOnlyFlag, 1);
  if (Sps->FrameMbsOnlyFlag == 0u) {
    VpgPutBits (&W, 0u, 1);                   /* mb_adaptive_frame_field_flag */
  }
  VpgPutBits (&W, 1u, 1);                     /* direct_8x8_inference_flag */
  VpgPutBits (&W, 0u, 1);                     /* frame_cropping_flag */
  VpgPutBits (&W, 0u, 1);                     /* vui_parameters_present_flag */
  VpgTrailingBits (&W);
  if (VpgEndNal (&W) != VPG_OK) {
    return 0u;
  }
  VpgWritePps (&W, NULL);
  if (VpgEndNal (&W) != VPG_OK) {
    return 0u;
  }
  for (I = 0u; I < Count; I++) {
    const CONF_PIC *P = &Pics[I];
    uint32_t        NalType = (P->Idr != 0u) ? 5u : 1u;
    uint32_t        SliceType = (P->Idr != 0u) ? 2u : 0u;
    uint32_t        Op;

    VpgBeginNal (&W, (uint8_t)((P->Ref != 0u) ? (NalType | 0x60u) : NalType));
    VpgPutUe (&W, 0u);                        /* first_mb_in_slice */
    VpgPutUe (&W, SliceType);
    VpgPutUe (&W, Pps->PpsId);
    VpgPutBits (&W, P->FrameNum, Sps->Log2MaxFrameNumMinus4 + 4u);
    if (NalType == 5u) {
      VpgPutUe (&W, 0u);                      /* idr_pic_id */
    }
    if (Sps->PicOrderCntType == 0u) {
      VpgPutBits (&W, P->PocLsb, Sps->Log2MaxPicOrderCntLsbMinus4 + 4u);
    }
    if (SliceType == 0u) {
      VpgPutBits (&W, 0u, 1);                 /* num_ref_idx_active_override_flag */
      VpgPutBits (&W, 0u, 1);                 /* ref_pic_list_modification_flag_l0 */
    }
    if (NalType == 5u) {
      VpgPutBits (&W, P->NoPrior, 1);
      VpgPutBits (&W, 0u, 1);                 /* long_term_reference_flag */
    } else if (P->Ref != 0u) {
      if (P->Ops == NULL) {
        VpgPutBits (&W, 0u, 1);               /* adaptive_ref_pic_marking_mode_flag */
      } else {
        VpgPutBits (&W, 1u, 1);
        for (Op = 0u; Op < VPH_MAX_MARKING; Op++) {
          VpgPutUe (&W, P->Ops[Op]);
          if (P->Ops[Op] == 0u) {
            break;
          }
          if ((P->Ops[Op] == 1u) || (P->Ops[Op] == 2u) || (P->Ops[Op] == 3u) ||
              (P->Ops[Op] == 4u)) {
            VpgPutUe (&W, P->Args[Op][0]);
          }
          if ((P->Ops[Op] == 3u) || (P->Ops[Op] == 6u)) {
            VpgPutUe (&W, P->Args[Op][1]);
          }
        }
      }
    }
    VpgPutSe (&W, 0);                         /* slice_qp_delta */
    VpgPutUe (&W, 1u);                        /* disable_deblocking_filter_idc */
    VpgTrailingBits (&W);
    if (VpgEndNal (&W) != VPG_OK) {
      return 0u;
    }
  }
  if (W.Overflow != 0) {
    return 0u;
  }
  return W.Len;
}

/* 一段合成码流建成段。返回 VCF_PASS 或分类表的结论；失败时 Text 写原因。 */
static uint32_t
BuildConfSeg (const VPH_SPS *Sps, const VPH_PPS *Pps, const CONF_PIC *Pics, uint32_t Count,
              VCF_H264_SEG *Seg, char *Text, size_t Cap)
{
  VCS_ERR           Err;
  VCF_H264_COLLECT  K;
  uint8_t           Buf[4096];
  uint8_t          *Data;
  uint8_t          *Rbsp;
  size_t            Len;
  uint32_t          Rc;
  uint32_t          I;

  memset (Seg, 0, sizeof (*Seg));
  memset (&K, 0, sizeof (K));
  Len = BuildConfStream (Sps, Pps, Pics, Count, Buf, sizeof (Buf));
  if (Len == 0u) {
    snprintf (Text, Cap, "the test stream does not fit in %u bytes", (unsigned)sizeof (Buf));
    return VCF_ERROR;
  }
  Data = (uint8_t *)malloc (Len);
  Rbsp = (uint8_t *)malloc (Len + 1u);
  Seg->Params = (VCS_H264_PARAMS *)malloc (sizeof (Seg->Params[0]));
  if ((Data == NULL) || (Rbsp == NULL) || (Seg->Params == NULL)) {
    free (Data);
    free (Rbsp);
    free (Seg->Params);
    Seg->Params = NULL;
    snprintf (Text, Cap, "malloc failed for the test stream");
    return VCF_ERROR;
  }
  memcpy (Data, Buf, Len);
  VcsH264ParamsClear (Seg->Params);
  VcsErrClear (&Err);
  Rc = (uint32_t)VcsH264Split (Data, Len, Seg->Params, Rbsp, Len + 1u, VcfH264OnPicture, &K, NULL,
                               &Err);
  Seg->Pic        = K.Pic;
  Seg->Slices     = K.Slices;
  Seg->SliceTotal = K.SliceCount;
  if ((Rc != VCS_OK) || (K.Failed != 0) || (K.Count == 0u)) {
    snprintf (Text, Cap, "the test stream did not split (%s=%u, code %u)",
              (Err.Field != NULL) ? Err.Field : "picture count", (unsigned)Err.Value, (unsigned)Rc);
    free (Rbsp);
    free (Data);
    return VCF_ERROR;
  }
  for (I = 0u; I < K.Count; I++) {
    Seg->Pic[I].Pic.Slices = &Seg->Slices[Seg->Pic[I].SliceFirst];
  }
  VcfH264Common (Seg, "conf-build-h264-test.h264", Data, Len, K.Count);
  /* 子段、输出单元、输出次序、丢弃与不存在帧都在这里定下 */
  Rc = VcfH264OrderAndSplit (Seg, Rbsp, Len + 1u, Text, Cap);
  free (Rbsp);
  return Rc;
}

/*
 * 一个用例的第二遍：与 -scan、-h264 -file 同一条路——逐帧 VcfH264Prepare（参考标记、不存在帧、DXVA
 * 填写），再用 VcfH264Check* 按附录 C.4 走一遍输出 DPB，把每一步的撞出、丢弃与不存在帧数与建段表
 * 逐项比对。返回 VCF_PASS 或 VCF_ERROR，失败时 Text 写原因（含解码序号）。
 */
static uint32_t
WalkConfSeg (VCF_H264_SEG *Seg, uint32_t Mmco5Frame, uint32_t SurfaceCount, char *Text, size_t Cap)
{
  VPH_DPB               Dpb;
  VPH_SLICE             Slices[VPH_MAX_SLICES];
  DXVA_Slice_H264_Short Short[VPH_MAX_SLICES];
  VCF_H264_PREP         Prep;
  VCF_H264_SURFACES     Surf;
  VCF_H264_CHECK        Chk;
  const VPH_SPS        *Sps;
  uint8_t              *Rbsp   = (uint8_t *)malloc (Seg->C.Bytes + 1u);
  uint8_t              *Stream = (uint8_t *)malloc ((Seg->C.Bytes * 2u) + 64u);
  uint32_t              Frame;
  uint32_t              Surface = 0u;
  uint32_t              Rc;
  int                   Ok = 1;

  Text[0] = 0;
  if ((Rbsp == NULL) || (Stream == NULL)) {
    snprintf (Text, Cap, "malloc failed for the second pass");
    free (Rbsp);
    free (Stream);
    return VCF_ERROR;
  }
  memset (&Chk, 0, sizeof (Chk));
  if (VcfH264CheckStart (&Chk, Seg) != VCF_PASS) {
    snprintf (Text, Cap, "malloc failed for the surface numbers of the second pass");
    free (Stream);
    free (Rbsp);
    return VCF_ERROR;
  }
  memset (&Surf, 0, sizeof (Surf));
  Surf.SurfaceCount = SurfaceCount;
  Surf.Check        = (Chk.Active != 0) ? &Chk : NULL;
  VphDpbInit (&Dpb);
  Sps = (const VPH_SPS *)Seg->Pic[Seg->SubStart[0]].Pic.Sps;
  VcfH264CheckDpb (&Chk, Sps);
  for (Frame = 0u; (Frame < Seg->C.FrameCount) && (Ok != 0); Frame++) {
    VCF_H264_UNIT *U = &Seg->Units[Seg->UnitOf[Frame]];

    if (U->Second == Frame) {
      /* 场对的第二场写第一场那块表面 */
      Surface = U->Surface;
    } else if (U->Second == VCF_NO_INDEX) {
      if (VcfH264PickSurface (&Dpb, NULL, 0u, 0u, Frame, SurfaceCount, &Surface, Text, Cap) == 0) {
        Ok = 0;
        break;
      }
      U->Surface = Surface;
    }
    Rc = VcfH264CheckBegin (&Chk, Seg, Frame, &Dpb, Text, Cap);
    if (Rc != VCF_PASS) {
      Ok = 0;
      break;
    }
    Rc = VcfH264Prepare (Seg, Frame, &Dpb, Surface, Slices, Short, Rbsp, Seg->C.Bytes + 1u, Stream,
                         (Seg->C.Bytes * 2u) + 64u, &Prep, &Surf, Text, Cap);
    if (Rc != VCF_PASS) {
      Ok = 0;
      break;
    }
    Rc = VcfH264CheckPicture (&Chk, Seg, Frame, Surface, Surf.NewCount, &Prep.Info, &Dpb, Text, Cap);
    if (Rc != VCF_PASS) {
      Ok = 0;
      break;
    }
    if (Prep.Info.HasMmco5 != ((Frame == Mmco5Frame) ? 1u : 0u)) {
      snprintf (Text, Cap, "decode index %u: the second pass reports MMCO5 %u", (unsigned)Frame,
                (unsigned)Prep.Info.HasMmco5);
      Ok = 0;
      break;
    }
  }
  if (Ok != 0) {
    Rc = VcfH264CheckFlush (&Chk, Seg, (Seg->C.FrameCount > 0u) ? (Seg->C.FrameCount - 1u) : 0u, 1u, Text, Cap);
    if (Rc != VCF_PASS) {
      Ok = 0;
    }
  }
  VcfH264CheckFree (&Chk);
  free (Stream);
  free (Rbsp);
  return (Ok != 0) ? VCF_PASS : VCF_ERROR;
}

/* Text 里含有 Want 时通过（比对原因行里的解码序号）。 */
static int
ExpectTextHas (const char *Field, const char *Text, const char *Want)
{
  if (strstr (Text, Want) != NULL) {
    return 1;
  }
  g_why[0] = '\0';
  snprintf (g_why, sizeof (g_why), "%s: \"%s\" is not in \"%s\"", Field, Want, Text);
  return 0;
}

/*
 * 第二遍的比对本身：同一段合成码流，建段表原样时两遍一致；把丢弃表或次序表改一处，第二遍就该在
 * 那一张上报 error，且原因里有解码序号。
 */
static void
TestConfCheckH264 (void)
{
  static const CONF_PIC k_pics[] = {
    { 0u, 0u, 1u, 0u, 1u, NULL, NULL },    /* a：IDR，POC 0 */
    { 1u, 8u, 0u, 0u, 1u, NULL, NULL },    /* b：参考，POC 8 */
    { 2u, 4u, 0u, 0u, 1u, NULL, NULL },    /* c：参考，POC 4 */
    { 0u, 0u, 1u, 1u, 1u, NULL, NULL },    /* d：IDR，no_output_of_prior_pics_flag 1 */
    { 1u, 4u, 0u, 0u, 1u, NULL, NULL }     /* e：参考，POC 4 */
  };
  VPH_SPS      Sps;
  VPH_PPS      Pps;
  VCF_H264_SEG Seg;
  uint8_t      Params[512];
  char         Text[512];
  uint32_t     Rc;
  int          Ok = 1;

  g_why[0] = '\0';
  if (BuildTestParams (Params, sizeof (Params), 1u, 1u, 0u, 0u, 0u, 0u, 0, 0, 0u, 0, 1u, 0u, 4u, &Sps, &Pps) == 0) {
    Ok = 0;
  }
  if (Ok != 0) {
    Rc = BuildConfSeg (&Sps, &Pps, k_pics, 5u, &Seg, Text, sizeof (Text));
    if (Rc != VCF_PASS) {
      Why ("the drop case did not build: %s", Text);
      Ok = 0;
    } else {
      /* 建段表原样：两遍一致 */
      Rc = WalkConfSeg (&Seg, VCF_NO_INDEX, 4u, Text, sizeof (Text));
      Ok = Ok && ExpectU32 ("conf-check-h264 match", Rc, VCF_PASS);
      /* 丢弃表里 a 的位写 0：第二遍在 d（解码序号 3）丢出 a、表里没有记，应当报 error */
      Seg.Dropped[0] = 0u;
      Rc = WalkConfSeg (&Seg, VCF_NO_INDEX, 4u, Text, sizeof (Text));
      Ok = Ok && ExpectU32 ("conf-check-h264 drop", Rc, VCF_ERROR);
      Ok = Ok && ExpectTextHas ("conf-check-h264 drop index", Text, "decode index 3");
      Ok = Ok && ExpectTextHas ("conf-check-h264 drop units", Text, "dropped {0,1,2}");
      Seg.Dropped[0] = 1u;
      /* 次序表的第二项写 3（d）：第二遍撞出 d、e 时与表不符（末张 e 的解码序号 4） */
      Seg.Output[1] = 3u;
      Rc = WalkConfSeg (&Seg, VCF_NO_INDEX, 4u, Text, sizeof (Text));
      Ok = Ok && ExpectU32 ("conf-check-h264 order", Rc, VCF_ERROR);
      Ok = Ok && ExpectTextHas ("conf-check-h264 order index", Text, "decode index 4");
      Ok = Ok && ExpectTextHas ("conf-check-h264 order units", Text, "emitted {3,4}");
    }
    VcfH264Free (&Seg);
  }
  Expect ("conf-check-h264", Ok);
}

/*
 * 建段按附录 C.4 排出的次序与丢弃（VcfH264OrderAndSplit），以及走读与解码一致：第二遍逐帧
 * VcfH264Prepare 不信走读报的数字，由参考标记的返回值自己数不存在帧与 MMCO5。
 */
static void
TestConfBuildH264Walk (void)
{
  VPH_SPS       Sps;
  VPH_PPS       Pps;
  VCF_H264_SEG  Seg;
  uint8_t       Params[512];
  char          Text[512];
  uint32_t      I;
  int           Ok = 1;

  g_why[0] = 0;
  if (BuildTestParams (Params, sizeof (Params), 1u, 1u, 0u, 0u, 0u, 0u, 0, 0, 0u, 0, 1u, 0u, 4u,
                       &Sps, &Pps) == 0) {
    Ok = 0;
  }

  /* 用例一：IDR 的 no_output_of_prior_pics_flag 为 1 时，在它之前的三个输出单元被丢弃、不占输出序号 */
  if (Ok != 0) {
    static const CONF_PIC k_pics[] = {
      { 0u, 0u, 1u, 0u, 1u, NULL, NULL },    /* a：IDR，POC 0 */
      { 1u, 8u, 0u, 0u, 1u, NULL, NULL },    /* b：参考，POC 8 */
      { 2u, 4u, 0u, 0u, 1u, NULL, NULL },    /* c：参考，POC 4 */
      { 0u, 0u, 1u, 1u, 1u, NULL, NULL },    /* d：IDR，no_output_of_prior_pics_flag 1 */
      { 1u, 4u, 0u, 0u, 1u, NULL, NULL }     /* e：参考，POC 4 */
    };
    uint32_t Rc;

    Text[0] = 0;
    Rc = BuildConfSeg (&Sps, &Pps, k_pics, 5u, &Seg, Text, sizeof (Text));
    if (Rc != VCF_PASS) {
      Why ("the no_output_of_prior_pics_flag case did not build: %s", Text);
      Ok = 0;
    } else {
      Ok = Ok && ExpectU32 ("conf-build-h264-drop units", Seg.UnitCount, 5u);
      Ok = Ok && ExpectU32 ("conf-build-h264-drop output units", Seg.OutputUnits, 2u);
      Ok = Ok && ExpectU32 ("conf-build-h264-drop output count", Seg.C.OutputCount, 5u);
      Ok = Ok && ExpectU32 ("conf-build-h264-drop order 0", Seg.Output[0], 3u);
      Ok = Ok && ExpectU32 ("conf-build-h264-drop order 1", Seg.Output[1], 4u);
      for (I = 0u; I < 5u; I++) {
        static const char *const k_names[5] = { "a", "b", "c", "d", "e" };
        char                     Name[64];

        snprintf (Name, sizeof (Name), "conf-build-h264-drop %s", k_names[I]);
        Ok = Ok && ExpectU32 (Name, Seg.Dropped[I], (I < 3u) ? 1u : 0u);
      }
      if (WalkConfSeg (&Seg, VCF_NO_INDEX, 4u, Text, sizeof (Text)) != VCF_PASS) {
        Why ("the no_output_of_prior_pics_flag case: %s", Text);
        Ok = 0;
      }
    }
    VcfH264Free (&Seg);
  }

  /* 用例二：含 MMCO5 的图像之后 POC 归零，输出次序在它那里重新起算（d 之后是 e、f 的 POC 4、2） */
  if (Ok != 0) {
    static const uint32_t k_ops5[] = { 5u, 0u };
    static const CONF_PIC k_pics[] = {
      { 0u, 0u,  1u, 0u, 1u, NULL,   NULL },  /* a：IDR，POC 0 */
      { 1u, 8u,  0u, 0u, 1u, NULL,   NULL },  /* b：参考，POC 8 */
      { 2u, 4u,  0u, 0u, 1u, NULL,   NULL },  /* c：参考，POC 4 */
      { 3u, 12u, 0u, 0u, 1u, k_ops5, NULL },  /* d：参考，命令 5；之后 POC 归零 */
      { 1u, 4u,  0u, 0u, 1u, NULL,   NULL },  /* e：参考，POC 4 */
      { 2u, 2u,  0u, 0u, 0u, NULL,   NULL }   /* f：非参考，POC 2 */
    };
    static const uint32_t k_order[] = { 0u, 2u, 1u, 3u, 5u, 4u };
    uint32_t Rc;

    Text[0] = 0;
    Rc = BuildConfSeg (&Sps, &Pps, k_pics, 6u, &Seg, Text, sizeof (Text));
    if (Rc != VCF_PASS) {
      Why ("the MMCO5 case did not build: %s", Text);
      Ok = 0;
    } else {
      Ok = Ok && ExpectU32 ("conf-build-h264-mmco5 units", Seg.UnitCount, 6u);
      Ok = Ok && ExpectU32 ("conf-build-h264-mmco5 output units", Seg.OutputUnits, 6u);
      Ok = Ok && ExpectU32 ("conf-build-h264-mmco5 output count", Seg.C.OutputCount, 6u);
      for (I = 0u; I < 6u; I++) {
        char Name[64];

        snprintf (Name, sizeof (Name), "conf-build-h264-mmco5 order %u", (unsigned)I);
        Ok = Ok && ExpectU32 (Name, Seg.Output[I], k_order[I]);
        snprintf (Name, sizeof (Name), "conf-build-h264-mmco5 keep %u", (unsigned)I);
        Ok = Ok && ExpectU32 (Name, Seg.Dropped[I], 0u);
        snprintf (Name, sizeof (Name), "conf-build-h264-mmco5 gap %u", (unsigned)I);
        Ok = Ok && ExpectU32 (Name, Seg.NonExist[I], 0u);
      }
      if (WalkConfSeg (&Seg, 3u, 4u, Text, sizeof (Text)) != VCF_PASS) {
        Why ("the MMCO5 case: %s", Text);
        Ok = 0;
      }
    }
    VcfH264Free (&Seg);
  }
  Expect ("conf-build-h264-walk", Ok);
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunConfBuild (void)
{
  TestConfClassify ();
  TestConfLines ();
  TestConfBuildVectors ();
  TestConfBuildH264Walk ();
  TestConfCheckH264 ();
  TestConfHevcParamVersions ();
  TestConfHevcBumpSurface ();
  TestHevcDpbForFrame ();
  TestHevcLtPoc ();
  TestHevcLtSameLsb ();
  TestJctLtrpspsMark ();
  TestJctRpsDMark ();
  TestJctRpsEMark ();
  TestJctRpsEDpb16 ();
  TestHevcPocEx ();
  TestHevcPocExStream ();
  TestHevcPocExSize ();
  TestHevcDpbSlnr ();
  TestHevcDpbSlnrRelease ();
  TestJctRapaInterRps ();
  TestConfH264Crop ();
  TestConfHevcCrop ();
  TestConfHevcCropConfwin ();
  TestConfH264CropField ();
  TestConfCropPixels ();
  TestConfConfwinFrame ();
  TestConfCropAligned ();
  TestConfCropRk10 ();
}
