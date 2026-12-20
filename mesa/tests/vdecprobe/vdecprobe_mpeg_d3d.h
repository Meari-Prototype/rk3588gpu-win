/*
 * vdecprobe_mpeg_d3d.h：-d3d11legacy（旧格式经 D3D11 视频接口解码的 MPEG 一半）与 DXVA2 的四组
 * （-d3d9mpeg2、-d3d9mpeg1、-d3d9mpeg4 的 MPEG-1/2 与 MPEG-4 Part 2，-d3d9vp8 的 VP8）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 两组都用直接提交组的同一份宿主（vdecprobe_mpeg2.h、vdecprobe_mpeg4.h 造的 DXVA 结构）与同一张运行表
 * （vdecprobe_mpegdec.h 的 k_vlkRuns），只是经系统的视频接口交给本驱动的用户态驱动，由前端出写表、在 VDPU121 的
 * 节点上提交、把原生布局拷进应用的 NV12 表面。每次运行一项 TEST：
 *   - 按运行表的 profile 建解码器（ConfigBitstreamRaw = 1 的配置）、NV12 纹理（D3D11：VLM_SURFACES 层的纹理数组与
 *     每层一个输出视图；D3D9：VLM_SURFACES 个解码目标表面），宽高是序列头或 VOL 的可见宽高；
 *   - 每幅图像交四类缓冲：图像参数、量化矩阵（MPEG-1/2 与 MPEG-4 每幅都交）、片控制与码流
 *     （这幅图像的片，第一片在偏移 0），宏块数写进片控制与码流两块；跳过的 B 不交。MPEG-4 的码流缓冲按 128 字节
 *     的整数倍交、尾部补 0（规范第 5 节："The total quantity of data in the bitstream buffer ... shall be an integer
 *     multiple of 128 bytes"），片控制里的位数仍是 VOP 本身的；MPEG-1/2 照 ffmpeg 的 DXVA2 宿主不补；
 *   - MPEG-4 的 N-VOP 也交（vop_coded = 0、前向参考 = 较新的锚帧、当前表面是另一个号）：前端不起作业，把前向参考的
 *     原生缓冲拷到当前表面号，输出应等于前向参考解出的那一帧；
 *   - 完成一帧时读回那一层（D3D11 拷进暂存纹理再映射；D3D9 只读锁定解码目标），按直接提交组的同一判据比对参照
 *     （块样本和在逐样本容差 2 之内，CRC32 相同另记逐位相同）；
 *   - 前后各读一次 0xE08：VDPU121 一段的 LegDone 增加不少于这一段起的作业数，LegFail、LegTimeout 不变（作业确实
 *     在 VDPU121 上完成）。KMT 设备开不成或不是本驱动的适配器时不判这一条，写一行 INFO。
 * 同一段经直接提交组解出的 CRC32 与这里的应当相同（前端只做拷贝），两组的 INFO 行都写出 CRC 供对照。
 *
 * profile 是否报出按 0xE08 的 VDPU121 节点序推：LegNode 非 0 时五个 MPEG profile 都应报出，为 0 时都不应报出
 * （前端只在 VDPU121 有节点时报，见 docs/video/d3d11-video/caps/）。读不到 0xE08 时不判有无，报出的才解。
 *
 * -d3d11legacy 一组的入口 VpRunD3d11Legacy 也在本文件：先运行这里的 MPEG 一半，再运行 vdecprobe_d3d11_vp8.h 的 VP8
 * 一半，两半共用一个开关。
 *
 * 本文件是 vdecprobe.c 的一部分：在 vdecprobe_d3d11.h、vdecprobe_d3d11_vp8.h、vdecprobe_d3d9.h 与
 * vdecprobe_mpegdec.h 之后包含，用其中的 VpD3d11Open、VpD3d11BuildDecoderFor、VpD3d11PutBuffer、
 * VpD3d11CopyMapRead、VpRunD3d11LegacyVp8、Vpd9Open、Vpd9Submit、Vpd9ReadLock 等。不开窗口（D3D9 的焦点窗口不显示），
 * 屏幕上不绘制任何内容。
 */
#ifndef VDECPROBE_MPEG_D3D_H
#define VDECPROBE_MPEG_D3D_H

/* 0xE08 的 VDPU121 一段（版本 5 起）。回 1 = 读到并有这一段。 */
static int
VlrLegState (APP *A, const VP_KMT *K, rkgpu_video_state *St)
{
  if (K->open == 0) {
    return 0;
  }
  if (VideoState (A, St, NULL, NULL) == 0) {
    return 0;
  }
  return ((St->Version >= RKGPU_VIDEO_STATE_VERSION_5) && (St->Size >= RKGPU_VIDEO_STATE_SIZE_V5)) ? 1 : 0;
}

/* 等 LegDone 比 Before 多出 Want 个，或 LegFail、LegTimeout 动了，或到 -Timeout 的上限：DecoderEndFrame 返回不表示
   内核已经把作业记成完成。只等，不判。 */
static void
VlrLegWait (APP *A, const VP_KMT *K, const rkgpu_video_state *Before, uint32_t Want)
{
  DWORD T0 = GetTickCount ();

  for (;;) {
    rkgpu_video_state Now;

    if (VlrLegState (A, K, &Now) == 0) {
      return;
    }
    if (((uint32_t)(Now.LegDone - Before->LegDone) >= Want) || (Now.LegFail != Before->LegFail) ||
        (Now.LegTimeout != Before->LegTimeout)) {
      return;
    }
    if ((GetTickCount () - T0) >= A->TimeoutMs) {
      return;
    }
    Sleep (VP_POLL_MS);
  }
}

/* 一次运行的计数判定：前后两次都读到时判 LegDone 增量与 LegFail、LegTimeout；读不到写一行 INFO、不判。
   回 1 = 成立或不判；0 = 不成立，Why 写读数。 */
static int
VlrLegJudge (APP *A, const VP_KMT *K, const char *Name, int HaveBefore, const rkgpu_video_state *Before, uint32_t Jobs,
             char *Why, size_t Cap)
{
  rkgpu_video_state After;

  if (HaveBefore == 0) {
    Info ("%s: the 0xE08 VDPU121 counters were not read (no KMT device on this adapter, or VIDEO_STATE before version "
          "5); the counter criterion is not judged", Name);
    return 1;
  }
  VlrLegWait (A, K, Before, Jobs);
  if (VlrLegState (A, K, &After) == 0) {
    Info ("%s: the 0xE08 VDPU121 counters could not be read after the decoding; the counter criterion is not judged",
          Name);
    return 1;
  }
  Info ("%s: LegDone %u->%u (delta %u, %u job(s) submitted), LegFail %u->%u, LegTimeout %u->%u", Name,
        (unsigned)Before->LegDone, (unsigned)After.LegDone, (unsigned)(After.LegDone - Before->LegDone),
        (unsigned)Jobs, (unsigned)Before->LegFail, (unsigned)After.LegFail, (unsigned)Before->LegTimeout,
        (unsigned)After.LegTimeout);
  if (((uint32_t)(After.LegDone - Before->LegDone) < Jobs) || (After.LegFail != Before->LegFail) ||
      (After.LegTimeout != Before->LegTimeout)) {
    snprintf (Why, Cap, "the 0xE08 VDPU121 counters do not match: LegDone must rise by %u, LegFail and LegTimeout must "
              "stay; LegDone %u->%u, LegFail %u->%u, LegTimeout %u->%u", (unsigned)Jobs, (unsigned)Before->LegDone,
              (unsigned)After.LegDone, (unsigned)Before->LegFail, (unsigned)After.LegFail,
              (unsigned)Before->LegTimeout, (unsigned)After.LegTimeout);
    return 0;
  }
  return 1;
}

/* 一幅图像的四类缓冲（D3D11 与 D3D9 共用的描述）。Qm 为 NULL 时不交量化矩阵。 */
typedef struct {
  const void *Pp;
  UINT        PpBytes;
  const void *Qm;
  UINT        QmBytes;
  const void *Sl;
  UINT        SlBytes;
  const void *Bs;
  UINT        BsBytes;
  UINT        Mbs;
  uint32_t    Surface;
  uint32_t    Done;           /* 1 = 交完读回比对 */
  uint32_t    OutIndex;       /* 比对用的期望帧号 */
  uint32_t    Job;            /* 1 = 这一幅起一个作业（N-VOP 为 0） */
} VLR_PIC;

/* MPEG-4 码流缓冲按 128 字节的整数倍交：VOP 先拷进这块再补 0。内置码流里最长的 VOP 约 34 KB。 */
#define VLR_PAD_UNIT 128u
#define VLR_PAD_CAP  (256u * 1024u)
static uint8_t g_vlrPad[VLR_PAD_CAP];

/* 运行表的一次运行逐幅取 VLR_PIC 的游标：两种格式各一套遍历状态。 */
typedef struct {
  const VLK_RUN          *Run;
  const VLM2_VEC_SEGMENT *S2;
  const VLM4_VEC_SEGMENT *S4;
  VLM2_WALK               W2;
  VLM4_WALK               W4;
  VLM4_VOP                Vop;
  const uint8_t          *Es;
  uint32_t                Width;
  uint32_t                Height;
  uint32_t                Frames;
  const uint32_t         *Crc;
  const uint16_t         *Sums;
} VLR_CURSOR;

static int
VlrCursorInit (VLR_CURSOR *C, const VLK_RUN *Run)
{
  memset (C, 0, sizeof (*C));
  C->Run = Run;
  if (Run->Kind == VLK_KIND_M2) {
    C->S2 = VlkSeg2 (Run->Seg);
    if (C->S2 == NULL) {
      return 0;
    }
    Vlm2WalkInit (&C->W2, C->S2->Es, C->S2->EsBytes);
    C->Es = C->S2->Es;
    C->Width = C->S2->Width;
    C->Height = C->S2->Height;
    C->Frames = C->S2->Frames;
    C->Crc = C->S2->Crc;
    C->Sums = C->S2->Sums;
  } else {
    C->S4 = VlkSeg4 (Run->Seg);
    if (C->S4 == NULL) {
      return 0;
    }
    Vlm4WalkInit (&C->W4, C->S4->Es, C->S4->EsBytes);
    C->Es = C->S4->Es;
    C->Width = C->S4->Width;
    C->Height = C->S4->Height;
    C->Frames = C->S4->Frames;
    C->Crc = C->S4->Crc;
    C->Sums = C->S4->Sums;
  }
  return 1;
}

/* 下一幅要交的图像（跳过的 B 不交，直接往下取）。回 1 = *P 有效；0 = 完了；-1 = 解析出错，Why 写原因。 */
static int
VlrCursorNext (VLR_CURSOR *C, VLR_PIC *P, uint32_t *Index, char *Why, size_t Cap)
{
  int Rc;

  memset (P, 0, sizeof (*P));
  for (;;) {
    if (C->S2 != NULL) {
      Rc = Vlm2Next (&C->W2, &g_vlkPic2, Why, Cap);
      if (Rc != 1) {
        return Rc;
      }
      if (g_vlkPic2.Skip != 0u) {
        continue;
      }
      *Index = g_vlkPic2.Index;
      P->Pp = &g_vlkPic2.Pp;
      P->PpBytes = (UINT)sizeof (DXVA_PictureParameters);
      P->Qm = &g_vlkPic2.Qm;
      P->QmBytes = (UINT)sizeof (DXVA_QmatrixData);
      P->Sl = g_vlkPic2.Slices;
      P->SlBytes = (UINT)(g_vlkPic2.SliceCount * sizeof (DXVA_SliceInfo));
      P->Bs = C->Es + g_vlkPic2.StreamOffset;
      P->BsBytes = g_vlkPic2.StreamBytes;
      P->Mbs = g_vlkPic2.MbWidth * (g_vlkPic2.MbHeight >> ((g_vlkPic2.Structure != 3u) ? 1u : 0u));
      P->Surface = g_vlkPic2.Surface;
      P->Done = g_vlkPic2.Done;
      P->OutIndex = g_vlkPic2.OutIndex;
      P->Job = 1u;
      return 1;
    }
    Rc = Vlm4Next (&C->W4, &C->Vop, Why, Cap);
    if (Rc != 1) {
      return Rc;
    }
    if ((C->Vop.Coded != 0u) && (C->Vop.Skip != 0u)) {
      continue;
    }
    *Index = C->Vop.Index;
    P->Pp = &C->Vop.Pp;
    P->PpBytes = (UINT)sizeof (DXVA_PicParams_MPEG4_PART2);
    P->Qm = (C->Vop.HaveQm != 0u) ? &C->Vop.Qm : NULL;
    P->QmBytes = (UINT)sizeof (DXVA_QmatrixData);
    P->Sl = &C->Vop.Slice;
    P->SlBytes = (UINT)sizeof (DXVA_SliceInfo);
    if (C->Vop.VopBytes > VLR_PAD_CAP - VLR_PAD_UNIT) {
      snprintf (Why, Cap, "VOP %u has %u bytes, more than the %u-byte padded bitstream copy holds", (unsigned)C->Vop.Index,
                (unsigned)C->Vop.VopBytes, (unsigned)VLR_PAD_CAP);
      return -1;
    }
    memcpy (g_vlrPad, C->Es + C->Vop.VopOffset, C->Vop.VopBytes);
    P->BsBytes = (C->Vop.VopBytes + VLR_PAD_UNIT - 1u) / VLR_PAD_UNIT * VLR_PAD_UNIT;
    memset (g_vlrPad + C->Vop.VopBytes, 0, P->BsBytes - C->Vop.VopBytes);
    P->Bs = g_vlrPad;
    P->Mbs = ((C->Width + 15u) / 16u) * ((C->Height + 15u) / 16u);
    P->Surface = C->Vop.Surface;
    if (C->Vop.Coded == 0u) {
      P->Done = (C->Vop.SameAs != VLM_NOREF) ? 1u : 0u;
      P->OutIndex = C->Vop.SameAs;
      P->Job = 0u;
    } else {
      P->Done = 1u;
      P->OutIndex = C->Vop.OutIndex;
      P->Job = 1u;
    }
    return 1;
  }
}

/* 一帧的比对与 INFO。回 1 = 在容差之内；First 记第一处不符；不在容差之内且给了 -save 的目录（SaveDir）时把这一帧
   写成文件。 */
static int
VlrCheckFrame (const VLR_CURSOR *C, const char *Name, uint32_t Index, const VLR_PIC *P, const VLM_VIEW *V, int *Exact,
               char *First, size_t Cap, int *HaveFirst, const char *SaveDir)
{
  VLM_CHECK Chk;
  char      Txt[400];
  uint32_t  Blocks = VlmBlockCount (C->Width, C->Height);

  if (P->OutIndex >= C->Frames) {
    if (*HaveFirst == 0) {
      snprintf (First, Cap, "picture %u: output frame %u is outside the %u frame(s) of the vector table", (unsigned)Index,
                (unsigned)P->OutIndex, (unsigned)C->Frames);
      *HaveFirst = 1;
    }
    return 0;
  }
  VlmCheck (V, C->Crc[P->OutIndex], &C->Sums[(size_t)P->OutIndex * Blocks], &Chk);
  VlmCheckText (&Chk, C->Width, C->Height, C->Crc[P->OutIndex], Txt, sizeof (Txt));
  Info ("%s: picture %u (surface %u, output frame %u%s): %s", Name, (unsigned)Index, (unsigned)P->Surface,
        (unsigned)P->OutIndex, (P->Job == 0u) ? ", not-coded VOP" : "", Txt);
  if (Chk.Exact != 0) {
    (*Exact)++;
  }
  if ((Chk.Close == 0) && (*HaveFirst == 0)) {
    snprintf (First, Cap, "picture %u (surface %u, output frame %u): %s", (unsigned)Index, (unsigned)P->Surface,
              (unsigned)P->OutIndex, Txt);
    *HaveFirst = 1;
  }
  if (Chk.Close == 0) {
    VlkSaveView (SaveDir, Name, P->OutIndex, V);
  }
  return Chk.Close;
}

/* ---- -d3d11legacy ------------------------------------------------------------------------------------------- */

/* 一幅图像交给 D3D11 解码器：BeginFrame、三或四类缓冲、SubmitDecoderBuffers、EndFrame。 */
static int
VlrD3d11Submit (VP_D3D11 *V, ID3D11VideoDecoder *Dec, ID3D11VideoDecoderOutputView *View, const VLR_PIC *P,
                HRESULT *Hr, const char **Why)
{
  ID3D11VideoContext             *Vc = V->videoCtx;
  D3D11_VIDEO_DECODER_BUFFER_DESC Bd[4];
  UINT                            N = 0u;
  HRESULT                         hr;

  *Why = NULL;
  hr = Vc->lpVtbl->DecoderBeginFrame (Vc, Dec, View, 0u, NULL);
  *Hr = hr;
  if (FAILED (hr)) {
    *Why = "DecoderBeginFrame failed";
    return 0;
  }
  memset (Bd, 0, sizeof (Bd));
  if (VpD3d11PutBuffer (Vc, Dec, D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, "PICTURE_PARAMETERS", P->Pp, P->PpBytes,
                        Hr) == 0) {
    *Why = "the picture-parameters decoder buffer is unavailable or too small (INFO above)";
  } else {
    Bd[N].BufferType = D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS;
    Bd[N].DataSize = P->PpBytes;
    N++;
  }
  if ((*Why == NULL) && (P->Qm != NULL)) {
    if (VpD3d11PutBuffer (Vc, Dec, D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX,
                          "INVERSE_QUANTIZATION_MATRIX", P->Qm, P->QmBytes, Hr) == 0) {
      *Why = "the inverse-quantization-matrix decoder buffer is unavailable or too small (INFO above)";
    } else {
      Bd[N].BufferType = D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX;
      Bd[N].DataSize = P->QmBytes;
      N++;
    }
  }
  if (*Why == NULL) {
    if (VpD3d11PutBuffer (Vc, Dec, D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, "SLICE_CONTROL", P->Sl, P->SlBytes,
                          Hr) == 0) {
      *Why = "the slice-control decoder buffer is unavailable or too small for the slice count (INFO above)";
    } else {
      Bd[N].BufferType = D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL;
      Bd[N].DataSize = P->SlBytes;
      Bd[N].NumMBsInBuffer = P->Mbs;
      N++;
    }
  }
  if (*Why == NULL) {
    if (VpD3d11PutBuffer (Vc, Dec, D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, "BITSTREAM", P->Bs, P->BsBytes, Hr) == 0) {
      *Why = "the bitstream decoder buffer is unavailable or too small for the picture (INFO above)";
    } else {
      Bd[N].BufferType = D3D11_VIDEO_DECODER_BUFFER_BITSTREAM;
      Bd[N].DataSize = P->BsBytes;
      Bd[N].NumMBsInBuffer = P->Mbs;
      N++;
    }
  }
  if (*Why != NULL) {
    (void)Vc->lpVtbl->DecoderEndFrame (Vc, Dec);
    return 0;
  }
  hr = Vc->lpVtbl->SubmitDecoderBuffers (Vc, Dec, N, Bd);
  *Hr = hr;
  if (FAILED (hr)) {
    Info ("decode: SubmitDecoderBuffers hr=0x%08lx with %u buffer(s): pic=%u slice=%u bitstream=%u", (unsigned long)hr,
          (unsigned)N, (unsigned)P->PpBytes, (unsigned)P->SlBytes, (unsigned)P->BsBytes);
    (void)Vc->lpVtbl->DecoderEndFrame (Vc, Dec);
    *Why = "SubmitDecoderBuffers failed (sizes in the INFO above)";
    return 0;
  }
  hr = Vc->lpVtbl->DecoderEndFrame (Vc, Dec);
  *Hr = hr;
  if (FAILED (hr)) {
    *Why = "DecoderEndFrame failed";
    return 0;
  }
  return 1;
}

/* legacy_profiles：枚举解码 profile，记下五个 MPEG profile 报没报，并按 VDPU121 节点判有无。 */
static void
VlrD3d11Profiles (VP_D3D11 *V, int HaveState, uint32_t LegNode, int Reported[VLK_PROF_COUNT])
{
  UINT    Count = V->videoDev->lpVtbl->GetVideoDecoderProfileCount (V->videoDev);
  UINT    I;
  UINT    P;
  char    List[200];
  int     Want;
  int     Ok = 1;

  for (P = 0u; P < VLK_PROF_COUNT; P++) {
    Reported[P] = 0;
  }
  for (I = 0u; I < Count; I++) {
    GUID G;

    if (V->videoDev->lpVtbl->GetVideoDecoderProfile (V->videoDev, I, &G) != S_OK) {
      continue;
    }
    for (P = 0u; P < VLK_PROF_COUNT; P++) {
      if (memcmp (&G, &k_vlkProfile[P], sizeof (GUID)) == 0) {
        Reported[P] = 1;
      }
    }
  }
  List[0] = '\0';
  for (P = 0u; P < VLK_PROF_COUNT; P++) {
    size_t Len = strlen (List);

    snprintf (List + Len, sizeof (List) - Len, "%s%s=%d", (Len != 0u) ? " " : "", k_vlkProfileName[P], Reported[P]);
  }
  Info ("legacy_profiles: %u profile(s) reported; %s; VIDEO_STATE %s", (unsigned)Count, List,
        (HaveState != 0) ? ((LegNode != 0u) ? "names a VDPU121 node" : "has no VDPU121 node") : "not read");
  if (HaveState == 0) {
    Skip ("legacy_profiles", "VIDEO_STATE (version 5 or later) is not readable, so whether the MPEG profiles must be "
          "reported is unknown; the reported ones are decoded below");
    return;
  }
  Want = (LegNode != 0u) ? 1 : 0;
  for (P = 0u; P < VLK_PROF_COUNT; P++) {
    if (Reported[P] != Want) {
      Ok = 0;
    }
  }
  if (Ok != 0) {
    Test ("legacy_profiles", 1, "");
  } else {
    char Why[320];

    snprintf (Why, sizeof (Why), "the MPEG profiles must be %s (VIDEO_STATE LegNode %u); reported: %s",
              (Want != 0) ? "all reported" : "all absent", (unsigned)LegNode, List);
    VpOwnOnly (V, "legacy_profiles", Why);
  }
}

/* 一次运行经 D3D11。 */
static void
VlrD3d11Run (APP *A, VP_D3D11 *V, const VLK_RUN *Run, int Reported, int Expected)
{
  ID3D11VideoDecoder           *Dec = NULL;
  ID3D11Texture2D              *Tex = NULL;
  ID3D11Texture2D              *Stg = NULL;
  ID3D11VideoDecoderOutputView *View[VLM_SURFACES];
  VLR_CURSOR                    Cur;
  rkgpu_video_state             Before;
  char                          Name[96];
  char                          Why[400];
  char                          First[480];
  const char                   *Fail = NULL;
  HRESULT                       hr = S_OK;
  UINT                          CfgRaw = 0u;
  uint32_t                      Jobs = 0u;
  uint32_t                      Index = 0u;
  uint32_t                      I;
  int                           HaveBefore;
  int                           HaveFirst = 0;
  int                           Exact = 0;
  int                           Rc;

  memset (View, 0, sizeof (View));
  snprintf (Name, sizeof (Name), "d11_%s", Run->Name);
  if (Reported == 0) {
    if (Expected != 0) {
      snprintf (Why, sizeof (Why), "%s is not reported although VIDEO_STATE names a VDPU121 node",
                k_vlkProfileName[Run->Profile]);
      VpOwnOnly (V, Name, Why);
    } else {
      snprintf (Why, sizeof (Why), "%s is not reported (no VDPU121 node, or VIDEO_STATE not read)",
                k_vlkProfileName[Run->Profile]);
      Skip (Name, Why);
    }
    return;
  }
  if (VlrCursorInit (&Cur, Run) == 0) {
    Test (Name, 0, "the vector segment of this run is missing from the generated table");
    return;
  }
  Dec = VpD3d11BuildDecoderFor (V, &k_vlkProfile[Run->Profile], DXGI_FORMAT_NV12, Cur.Width, Cur.Height, 1u, Name,
                                "", &hr, &CfgRaw);
  if (Dec == NULL) {
    VpUnbuilt (V, Name, hr, "the decoder could not be created");
    return;
  }
  if (CfgRaw != 1u) {
    snprintf (Why, sizeof (Why), "the decoder configuration has ConfigBitstreamRaw %u, this driver reports 1 for %s",
              (unsigned)CfgRaw, k_vlkProfileName[Run->Profile]);
    VpOwnOnly (V, Name, Why);
    Dec->lpVtbl->Release (Dec);
    return;
  }
  Tex = VpD3d11DecTextureOf (V, DXGI_FORMAT_NV12, Cur.Width, Cur.Height, VLM_SURFACES, 0, &hr);
  if (Tex != NULL) {
    for (I = 0u; (I < VLM_SURFACES) && (Fail == NULL); I++) {
      View[I] = VpD3d11OutViewFor (V, &k_vlkProfile[Run->Profile], Tex, I, &hr);
      if (View[I] == NULL) {
        Fail = "a decoder output view could not be created";
      }
    }
    if (Fail == NULL) {
      Stg = VpD3d11StagingOf (V, DXGI_FORMAT_NV12, Cur.Width, Cur.Height, &hr);
      if (Stg == NULL) {
        Fail = "the staging texture could not be created";
      }
    }
  } else {
    Fail = "the NV12 decode texture could not be created";
  }
  HaveBefore = VlrLegState (A, &V->kmt, &Before);
  while (Fail == NULL) {
    VLR_PIC P;

    Rc = VlrCursorNext (&Cur, &P, &Index, Why, sizeof (Why));
    if (Rc == 0) {
      break;
    }
    if (Rc < 0) {
      Fail = Why;
      hr = S_OK;
      break;
    }
    if (VlrD3d11Submit (V, Dec, View[P.Surface], &P, &hr, &Fail) == 0) {
      break;
    }
    Jobs += P.Job;
    if (P.Done != 0u) {
      D3D11_MAPPED_SUBRESOURCE Map;
      const uint8_t           *Px = VpD3d11CopyMapRead (V, Tex, P.Surface, Stg, &Map, &hr);
      VLM_VIEW                 Vw;

      if (Px == NULL) {
        Fail = "the decoded layer could not be read back (Map of the staging texture failed)";
        break;
      }
      Vw.Y = Px;
      Vw.YPitch = Map.RowPitch;
      Vw.Uv = Px + (size_t)Cur.Height * Map.RowPitch;
      Vw.UvPitch = Map.RowPitch;
      Vw.Width = Cur.Width;
      Vw.Height = Cur.Height;
      (void)VlrCheckFrame (&Cur, Name, Index, &P, &Vw, &Exact, First, sizeof (First), &HaveFirst, V->SaveDir);
      V->context->lpVtbl->Unmap (V->context, (ID3D11Resource *)Stg, 0u);
    }
  }
  for (I = 0u; I < VLM_SURFACES; I++) {
    if (View[I] != NULL) {
      View[I]->lpVtbl->Release (View[I]);
    }
  }
  if (Stg != NULL) {
    Stg->lpVtbl->Release (Stg);
  }
  if (Tex != NULL) {
    Tex->lpVtbl->Release (Tex);
  }
  Dec->lpVtbl->Release (Dec);
  if (Fail != NULL) {
    VpUnbuilt (V, Name, hr, Fail);
    return;
  }
  Info ("%s: %d of %u output frame(s) are bit-exact with the reference decoder (CRC32)", Name, Exact,
        (unsigned)Cur.Frames);
  if (HaveFirst != 0) {
    snprintf (Why, sizeof (Why), "the output is outside the tolerance of the reference: %s", First);
    VpOwnOnly (V, Name, Why);
    return;
  }
  if (VlrLegJudge (A, &V->kmt, Name, HaveBefore, &Before, Jobs, Why, sizeof (Why)) == 0) {
    VpOwnOnly (V, Name, Why);
    return;
  }
  Test (Name, 1, "");
}

/* -d3d11legacy 的 MPEG 一半。 */
static void
VlrRunD3d11Legacy (APP *A, int AnyAdapter)
{
  VP_D3D11          V;
  rkgpu_video_state St;
  const char       *Why = NULL;
  int               Reported[VLK_PROF_COUNT];
  int               HaveState;
  uint32_t          I;

  memset (&V, 0, sizeof (V));
  V.anyAdapter = AnyAdapter;
  V.SaveDir = A->SaveDir;
  if (VpD3d11Open (&V, "-d3d11legacy", &Why) == 0) {
    Skip ("legacy_profiles", Why);
    for (I = 0u; I < VLK_RUN_COUNT; I++) {
      char Name[96];

      snprintf (Name, sizeof (Name), "d11_%s", k_vlkRuns[I].Name);
      Skip (Name, Why);
    }
    VpD3d11Close (&V);
    return;
  }
  VpKmtOpen (A, &V);
  HaveState = VlrLegState (A, &V.kmt, &St);
  VlrD3d11Profiles (&V, HaveState, (HaveState != 0) ? St.LegNode : 0u, Reported);
  for (I = 0u; I < VLK_RUN_COUNT; I++) {
    VlrD3d11Run (A, &V, &k_vlkRuns[I], Reported[k_vlkRuns[I].Profile],
                 ((HaveState != 0) && (St.LegNode != 0u)) ? 1 : 0);
  }
  VpKmtClose (A, &V);
  VpD3d11Close (&V);
}

/* ---- DXVA2 的四组（-d3d9mpeg2、-d3d9mpeg1、-d3d9mpeg4、-d3d9vp8）------------------------------------- */

/* 一次 MPEG 运行经 DXVA2：解码器按 Run->Profile 建（MPEG2_VLD、MPEG1_VLD、MPEG2and1_VLD 与
   MPEG4PT2_VLD_SIMPLE / _ADVSIMPLE_NOGMC —— DXVA2 与 D3D11 同名同值）。 */
static void
VlrD3d9Run (VPD9 *V, const VLK_RUN *Run)
{
  static const UINT k_type[4] = { DXVA2_PictureParametersBufferType, DXVA2_InverseQuantizationMatrixBufferType,
                                  DXVA2_SliceControlBufferType, DXVA2_BitStreamDateBufferType };
  VPD9_DECSET       D;
  VLR_CURSOR        Cur;
  rkgpu_video_state Before;
  char              Name[96];
  char              Why[400];
  char              First[480];
  const char       *Fail = NULL;
  HRESULT           hr = S_OK;
  uint32_t          Jobs = 0u;
  uint32_t          Index = 0u;
  int               HaveBefore;
  int               HaveFirst = 0;
  int               Exact = 0;

  snprintf (Name, sizeof (Name), "d9_%s", Run->Name);
  memset (&D, 0, sizeof (D));
  if (VlrCursorInit (&Cur, Run) == 0) {
    Test (Name, 0, "the vector segment of this run is missing from the generated table");
    return;
  }
  if (Vpd9SurfaceBuild (V, &D, Cur.Width, Cur.Height, VLM_SURFACES, VPD9_FMT_NV12, &hr) == 0) {
    Vpd9Unbuilt (V, Name, hr, "the NV12 decode targets could not be created");
    Vpd9DecFree (&D);
    return;
  }
  if (Vpd9DecoderBuild (V, &D, &k_vlkProfile[Run->Profile], 1u, Name, &hr) == 0) {
    snprintf (Why, sizeof (Why), "the %s decoder could not be created", k_vlkProfileName[Run->Profile]);
    Vpd9Unbuilt (V, Name, hr, Why);
    Vpd9DecFree (&D);
    return;
  }
  if (D.cfg.ConfigBitstreamRaw != 1u) {
    snprintf (Why, sizeof (Why), "the decoder configuration has ConfigBitstreamRaw %u, this driver reports 1",
              (unsigned)D.cfg.ConfigBitstreamRaw);
    Vpd9Unbuilt (V, Name, S_OK, Why);
    Vpd9DecFree (&D);
    return;
  }
  HaveBefore = VlrLegState (V->app, &V->kmt, &Before);
  while (Fail == NULL) {
    VLR_PIC     P;
    const void *Src[4];
    UINT        Bytes[4];
    int         Rc = VlrCursorNext (&Cur, &P, &Index, Why, sizeof (Why));

    if (Rc == 0) {
      break;
    }
    if (Rc < 0) {
      Fail = Why;
      break;
    }
    Src[0] = P.Pp;
    Src[1] = P.Qm;
    Src[2] = P.Sl;
    Src[3] = P.Bs;
    Bytes[0] = P.PpBytes;
    Bytes[1] = P.QmBytes;
    Bytes[2] = P.SlBytes;
    Bytes[3] = P.BsBytes;
    if (Vpd9Submit (V, &D, P.Surface, k_type, Src, Bytes, 4u, P.Mbs, &hr, &Fail) == 0) {
      break;
    }
    Jobs += P.Job;
    if (P.Done != 0u) {
      IDirect3DSurface9 *Sys = NULL;
      D3DLOCKED_RECT     Lr;
      VLM_VIEW           Vw;
      char               Rw[400];

      if (Vpd9ReadLock (V, D.surf[P.Surface], D.width, D.height, D.format, "the decode target", &Lr, &Sys, Rw,
                        sizeof (Rw)) == 0) {
        snprintf (Why, sizeof (Why), "picture %u: %s", (unsigned)Index, Rw);
        Fail = Why;
        hr = S_OK;
        break;
      }
      Vw.Y = (const uint8_t *)Lr.pBits;
      Vw.YPitch = (uint32_t)Lr.Pitch;
      Vw.Uv = (const uint8_t *)Lr.pBits + (size_t)D.height * (size_t)Lr.Pitch;
      Vw.UvPitch = (uint32_t)Lr.Pitch;
      Vw.Width = Cur.Width;
      Vw.Height = Cur.Height;
      (void)VlrCheckFrame (&Cur, Name, Index, &P, &Vw, &Exact, First, sizeof (First), &HaveFirst,
                           V->app->SaveDir);
      Vpd9ReadUnlock (D.surf[P.Surface], Sys);
    }
  }
  Vpd9DecFree (&D);
  if (Fail != NULL) {
    Vpd9Unbuilt (V, Name, hr, Fail);
    return;
  }
  Info ("%s: %d of %u output frame(s) are bit-exact with the reference decoder (CRC32)", Name, Exact,
        (unsigned)Cur.Frames);
  if (HaveFirst != 0) {
    Vpd9Mismatch (V, Name, First);
    return;
  }
  if (VlrLegJudge (V->app, &V->kmt, Name, HaveBefore, &Before, Jobs, Why, sizeof (Why)) == 0) {
    Vpd9Mismatch (V, Name, Why);
    return;
  }
  Test (Name, 1, "");
}

/* 一个 DXVA2 组的入口：按 Group 取运行表里的运行（-d3d9mpeg2 的三段、-d3d9mpeg1 的两段、
   -d3d9mpeg4 的两段），每段按 Run->Profile 建解码器、判据与直接提交组相同。先在组开头读一次
   GetDecoderDeviceGuids 与 0xE08，把本组要的 profile 报不报、VDPU121 有没有节点写成一行 INFO；
   某段要的 profile 没报出时，VIDEO_STATE 说 VDPU121 有节点就判 FAIL（应报没报），否则各项 SKIP。 */
static void
VlrRunD3d9Group (APP *A, int AdapterIndex, uint32_t Group, const char *Switch)
{
  VPD9              V;
  rkgpu_video_state St;
  const char       *Why = NULL;
  GUID             *Guids = NULL;
  UINT              Count = 0u;
  HRESULT           hr;
  int               Reported[VLK_PROF_COUNT];
  int               HaveState;
  uint32_t          I;
  char              Line[400];
  size_t            Len = 0u;

  memset (Reported, 0, sizeof (Reported));
  if (Vpd9Open (&V, A, AdapterIndex, &Why) == 0) {
    for (I = 0u; I < VLK_RUN_COUNT; I++) {
      char Name[96];

      if (k_vlkRuns[I].Group != Group) {
        continue;
      }
      snprintf (Name, sizeof (Name), "d9_%s", k_vlkRuns[I].Name);
      Skip (Name, Why);
    }
    Vpd9Close (&V);
    return;
  }
  Vpd9KmtOpen (&V);
  HaveState = VlrLegState (A, &V.kmt, &St);
  hr = V.svc->lpVtbl->GetDecoderDeviceGuids (V.svc, &Count, &Guids);
  if ((hr == S_OK) && (Guids != NULL)) {
    for (I = 0u; I < Count; I++) {
      uint32_t P;

      for (P = 0u; P < VLK_PROF_COUNT; P++) {
        if (memcmp (&Guids[I], &k_vlkProfile[P], sizeof (GUID)) == 0) {
          Reported[P] = 1;
        }
      }
    }
    CoTaskMemFree (Guids);
  }
  Line[0] = '\0';
  for (I = 0u; I < VLK_RUN_COUNT; I++) {
    int N;

    if (k_vlkRuns[I].Group != Group) {
      continue;
    }
    N = snprintf (Line + Len, sizeof (Line) - Len, "%s%s %s", (Len != 0u) ? ", " : "",
                  k_vlkProfileName[k_vlkRuns[I].Profile],
                  (Reported[k_vlkRuns[I].Profile] != 0) ? "reported" : "not reported");
    Len += (N > 0) ? (size_t)N : 0u;
  }
  Info ("d9_%s: GetDecoderDeviceGuids hr=0x%08lx count=%u, %s; VIDEO_STATE %s", Switch, (unsigned long)hr,
        (unsigned)Count, Line,
        (HaveState != 0) ? ((St.LegNode != 0u) ? "names a VDPU121 node" : "has no VDPU121 node") : "not read");
  for (I = 0u; I < VLK_RUN_COUNT; I++) {
    char Name[96];

    if (k_vlkRuns[I].Group != Group) {
      continue;
    }
    snprintf (Name, sizeof (Name), "d9_%s", k_vlkRuns[I].Name);
    if (Reported[k_vlkRuns[I].Profile] == 0) {
      if ((HaveState != 0) && (St.LegNode != 0u)) {
        snprintf (Line, sizeof (Line), "%s is not reported although VIDEO_STATE names a VDPU121 node",
                  k_vlkProfileName[k_vlkRuns[I].Profile]);
        Vpd9Unbuilt (&V, Name, hr, Line);
      } else {
        snprintf (Line, sizeof (Line), "%s is not reported (no VDPU121 node, or VIDEO_STATE not read)",
                  k_vlkProfileName[k_vlkRuns[I].Profile]);
        Skip (Name, Line);
      }
      continue;
    }
    VlrD3d9Run (&V, &k_vlkRuns[I]);
  }
  Vpd9KmtClose (&V);
  Vpd9Close (&V);
}

/* -d3d11legacy 组的入口（vdecprobe.c 的 D3D11 组表要的签名）：一个开关运行两半，先 MPEG 一半，再 VP8 一半
   （vdecprobe_d3d11_vp8.h）。两半各自打开 D3D11 设备，因此 adapter 与 caps_device 两行各出现两次。 */
static void
VpRunD3d11Legacy (APP *A, int AnyAdapter, int ExpectOn)
{
  (void)ExpectOn;
  VlrRunD3d11Legacy (A, AnyAdapter);
  VpRunD3d11LegacyVp8 (A, AnyAdapter);
}

/* ---- -d3d9vp8 ----------------------------------------------------------------------------------------------- */

/* 一段 VP8 经 DXVA2。DXVA2 没有 VP8 的 Mode GUID：本驱动 D3D9 一侧的 GetDecoderDeviceGuids 回
   D3D11_DECODER_PROFILE_VP8_VLD 的同值 GUID（{90b899ea-3a62-4705-88b3-8df04b2744e7}），所以这里用
   k_vpVp8Vld（vdecprobe_d3d11_vp8.h）建解码器。一帧交三类缓冲（图像参数、片控制、码流；VP8 没有
   量化矩阵），表面号取 Host 解析给的当前帧号；显示帧锁那一块目标表面，按 I420 三个平面拆开算 MD5，
   与向量里的 libvpx 摘要比（口径同 -vp8 组）。回 1 = 每个显示帧都相同；0 = 有不符或建不出（*Unbuilt
   置 1 表示是建不出或被拒）。 */
static int
VlrD3d9Vp8Segment (VPD9 *V, const char *Item, const VDV8_SEGMENT *Seg, uint32_t *Submitted, int *Unbuilt,
                   HRESULT *HrOut, char *Why, size_t Cap)
{
  static const UINT k_type[3] = { DXVA2_PictureParametersBufferType, DXVA2_SliceControlBufferType,
                                  DXVA2_BitStreamDateBufferType };
  VPD9_DECSET  D;
  VP8H_STATE   S;
  UINT         W2 = (Seg->Width + 1u) & ~1u;
  UINT         H2 = (Seg->Height + 1u) & ~1u;
  UINT         Raw = 0u;
  UINT         Mbs = ((W2 + 15u) / 16u) * ((H2 + 15u) / 16u);
  HRESULT      hr = S_OK;
  uint32_t     I, Shown = 0u;
  int          Ok = 0;

  memset (&D, 0, sizeof (D));
  *Unbuilt = 0;
  if (Vpd9SurfaceBuild (V, &D, W2, H2, VP8H_SURFACES, VPD9_FMT_NV12, &hr) == 0) {
    snprintf (Why, Cap, "%s: the %u NV12 decode targets %ux%u could not be created (hr=0x%08lX)", Seg->Name,
              (unsigned)VP8H_SURFACES, W2, H2, (unsigned long)hr);
    *Unbuilt = 1;
    goto Done;
  }
  if (Vpd9DecoderBuild (V, &D, &k_vpVp8Vld, 1u, Item, &hr) == 0) {
    snprintf (Why, Cap, "%s: the VP8_VLD decoder could not be created (hr=0x%08lX)", Seg->Name, (unsigned long)hr);
    *Unbuilt = 1;
    goto Done;
  }
  Raw = D.cfg.ConfigBitstreamRaw;
  if (Raw != 1u) {
    snprintf (Why, Cap, "%s: the decoder configuration has ConfigBitstreamRaw %u, this driver reports 1",
              Seg->Name, (unsigned)Raw);
    *Unbuilt = 1;
    goto Done;
  }
  Info ("%s: %s: VP8_VLD %ux%u (targets %ux%u, %u layers, layer = surface index), cfg raw=%u, %u frame(s)", Item,
        Seg->Name, (unsigned)Seg->Width, (unsigned)Seg->Height, W2, H2, (unsigned)VP8H_SURFACES, (unsigned)Raw,
        (unsigned)Seg->FrameCount);
  Vp8hStateInit (&S);
  for (I = 0u; I < Seg->FrameCount; I++) {
    const void *Src[3];
    UINT        Bytes[3];
    VP8H_FRAME  Fr;
    const uint8_t *Frame = Seg->Data + Seg->Off[I];
    uint32_t    Len = Seg->Off[I + 1u] - Seg->Off[I];
    char        FrWhy[256];
    const char *Fail = NULL;

    if (Vp8hParse (&S, Frame, Len, I, &Fr, FrWhy, sizeof (FrWhy)) == 0) {
      snprintf (Why, Cap, "%s-%u: %s", Seg->Name, (unsigned)I, FrWhy);
      goto Done;
    }
    Src[0] = &Fr.Pic;
    Src[1] = &Fr.Slice;
    Src[2] = Frame;
    Bytes[0] = (UINT)sizeof (DXVA_PicParams_VP8);
    Bytes[1] = (UINT)sizeof (DXVA_Slice_VPx_Short);
    Bytes[2] = Len;
    if (Vpd9Submit (V, &D, Fr.Current, k_type, Src, Bytes, 3u, Mbs, &hr, &Fail) == 0) {
      snprintf (Why, Cap, "%s-%u: %s (hr=0x%08lX)", Seg->Name, (unsigned)I, Fail, (unsigned long)hr);
      *Unbuilt = 1;
      goto Done;
    }
    (*Submitted)++;
    if (Fr.ShowFrame != 0u) {
      D3DLOCKED_RECT     Lr;
      IDirect3DSurface9 *Sys = NULL;
      char               Rw[400];
      char               Md5[VPA_MD5_HEX_BYTES];

      if (Vpd9ReadLock (V, D.surf[Fr.Current], W2, H2, VPD9_FMT_NV12, "the decode target", &Lr, &Sys, Rw,
                        sizeof (Rw)) == 0) {
        snprintf (Why, Cap, "%s-%u: %s", Seg->Name, (unsigned)I, Rw);
        goto Done;
      }
      Vp8hI420Md5 ((const uint8_t *)Lr.pBits, (uint32_t)Lr.Pitch, (uint32_t)(Lr.Pitch * H2), Seg->Width,
                   Seg->Height, Md5);
      Vpd9ReadUnlock (D.surf[Fr.Current], Sys);
      Info ("%s-%u: layer %u md5 %s expected %s", Seg->Name, (unsigned)I, (unsigned)Fr.Current, Md5,
            (Shown < Seg->Md5Count) ? Seg->Md5[Shown] : "(none)");
      if ((Shown >= Seg->Md5Count) || (strcmp (Md5, Seg->Md5[Shown]) != 0)) {
        snprintf (Why, Cap, "%s-%u: display frame %u md5 %s differs from the vector md5 %s", Seg->Name,
                  (unsigned)I, (unsigned)Shown, Md5, (Shown < Seg->Md5Count) ? Seg->Md5[Shown] : "(none)");
        goto Done;
      }
      Shown++;
    } else {
      Info ("%s-%u: hidden frame submitted to layer %u; output not compared", Seg->Name, (unsigned)I,
            (unsigned)Fr.Current);
    }
    Vp8hFinish (&S, &Fr);
  }
  Info ("%s: %s: %u display frame(s) compared, all match the vector md5", Item, Seg->Name, (unsigned)Shown);
  Ok = 1;
Done:
  *HrOut = hr;
  Vpd9DecFree (&D);
  return Ok;
}

/* -d3d9vp8 的入口：-vp8 组的 18 段按段一项 TEST，判据与 -vp8 组的逐帧 MD5 相同，另加 0xE08 的
   VDPU121 段（LegDone 的增加量不少于提交的帧数，LegFail、LegTimeout 不变）。 */
static void
VlrRunD3d9Vp8 (APP *A, int AdapterIndex)
{
  VPD9              V;
  rkgpu_video_state Before;
  const char       *Why = NULL;
  GUID             *Guids = NULL;
  UINT              Count = 0u;
  HRESULT           hr;
  char              Judge[400];
  int               Reported = 0;
  int               HaveBefore;
  uint32_t          I, Submitted = 0u;

  if (Vpd9Open (&V, A, AdapterIndex, &Why) == 0) {
    for (I = 0u; I < VDV8_SEGMENT_COUNT; I++) {
      char Name[96];

      snprintf (Name, sizeof (Name), "d9_vp8-%s", k_vdv8_segments[I].Name);
      Skip (Name, Why);
    }
    Vpd9Close (&V);
    return;
  }
  Vpd9KmtOpen (&V);
  hr = V.svc->lpVtbl->GetDecoderDeviceGuids (V.svc, &Count, &Guids);
  if ((hr == S_OK) && (Guids != NULL)) {
    for (I = 0u; I < Count; I++) {
      if (memcmp (&Guids[I], &k_vpVp8Vld, sizeof (GUID)) == 0) {
        Reported = 1;
      }
    }
    CoTaskMemFree (Guids);
  }
  Info ("d9_vp8: GetDecoderDeviceGuids hr=0x%08lx count=%u, VP8_VLD %s", (unsigned long)hr, (unsigned)Count,
        (Reported != 0) ? "reported" : "not reported");
  if (Reported == 0) {
    for (I = 0u; I < VDV8_SEGMENT_COUNT; I++) {
      char Name[96];

      snprintf (Name, sizeof (Name), "d9_vp8-%s", k_vdv8_segments[I].Name);
      Skip (Name, "VP8_VLD is not reported by the DXVA2 decoder device");
    }
    Vpd9KmtClose (&V);
    Vpd9Close (&V);
    return;
  }
  HaveBefore = VlrLegState (A, &V.kmt, &Before);
  for (I = 0u; I < VDV8_SEGMENT_COUNT; I++) {
    char Name[96];
    char VWhy[400];
    int  Unbuilt = 0;

    snprintf (Name, sizeof (Name), "d9_vp8-%s", k_vdv8_segments[I].Name);
    if (VlrD3d9Vp8Segment (&V, "d9_vp8", &k_vdv8_segments[I], &Submitted, &Unbuilt, &hr, VWhy, sizeof (VWhy)) == 0) {
      if (Unbuilt != 0) {
        Vpd9Unbuilt (&V, Name, hr, VWhy);
      } else {
        Vpd9Mismatch (&V, Name, VWhy);
      }
    } else {
      Test (Name, 1, "");
    }
  }
  if (VlrLegJudge (A, &V.kmt, "d9_vp8 counters", HaveBefore, &Before, Submitted, Judge, sizeof (Judge)) == 0) {
    Vpd9Mismatch (&V, "d9_vp8 counters", Judge);
  }
  Vpd9KmtClose (&V);
  Vpd9Close (&V);
}

/* DXVA2 的四组（vdecprobe.c 在 D3D9 各组之后调用）。 */
static void
VlrRunD3d (APP *A, const VLK_OPTS *O, int AdapterIndex)
{
  if (O->D3d9Mpeg2 != 0) {
    Info ("group -d3d9mpeg2");
    VlrRunD3d9Group (A, AdapterIndex, VLK_GROUP_MPEG2, "mpeg2");
  }
  if (O->D3d9Mpeg1 != 0) {
    Info ("group -d3d9mpeg1");
    VlrRunD3d9Group (A, AdapterIndex, VLK_GROUP_MPEG1, "mpeg1");
  }
  if (O->D3d9Mpeg4 != 0) {
    Info ("group -d3d9mpeg4");
    VlrRunD3d9Group (A, AdapterIndex, VLK_GROUP_MPEG4, "mpeg4");
  }
  if (O->D3d9Vp8 != 0) {
    Info ("group -d3d9vp8");
    VlrRunD3d9Vp8 (A, AdapterIndex);
  }
}

#endif /* VDECPROBE_MPEG_D3D_H */
