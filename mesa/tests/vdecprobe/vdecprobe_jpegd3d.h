/*
 * vdecprobe_jpegd3d.h：JPEG 经 D3D11 的探针——-d3d11caps 的 caps_jpeg 一项与 -d3d11jpeg 组。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 期望按节点元数据推：KMTQAITYPE_NODEMETADATA 里有名为 "RKJPEGD" 的节点时，D3D11 在 profile 表尾按次序报
 * MJPEG_VLD_420、_422、_444、JPEG_VLD_420、_422、_444 六个（k_vpJpegProfiles），没有时一个都不报；
 * -expect-video jpeg-only（VideoEnable = 0、VideoJpeg = 1）时六个应报且只有这六个。D3D9 一侧不报（DXVA2 没有
 * 霍夫曼表缓冲类型，d9_caps_guids 判）。
 *
 * caps_jpeg：六个都报且在表尾、次序与上同；每个都有 ConfigBitstreamRaw = 1 的配置；CheckVideoDecoderFormat 收
 * NV12，YUY2 只有 4:2:2 两行收；16x16 与 4096x4096 能建解码器，14x16 与 4098x16 不能建（取偶数，避开 NV12 的
 * 偶数要求，只量驱动的上下限 16～4096）。
 *
 * -d3d11jpeg：用探针包的 JPEG 标记走读（vdecprobe_jpeg.h 的 VpjParse）与内置图像，按图像的采样选 profile
 * （MJPEG 一组为主；单分量取 MJPEG_VLD_420），经 D3D11 解码：一帧交图像参数、量化表（码流有 DQT 时）、霍夫曼表
 * （码流有 DHT 时；API 的缓冲类型 9，到 DDI 是 10）与整份文件作码流，scanOffset[0] 是 SOS 标记在文件里的偏移。
 * 读回的输出与同一张图经 -jpeg 组的直接提交（VpjDecodeDirect，在 RKJPEGD 节点上另建上下文）的输出比，可见区
 * 逐字节相同（NV12 比亮度宽 x 高与色度 2 x ((宽 + 1) / 2) x ((高 + 1) / 2)；YUY2 比 2 x align(宽, 2) x 高）。
 * 灰度图另核读回的色度全为 0x80（前端在提交之前经 3D 上下文填色度）。各项：
 *   d3d11jpeg-<名>（十张内置图与 4096x4096 拼图；第一项另核四类缓冲的大小与片控制缓冲取不到）、
 *   d3d11jpeg-testorig-jpeg420（同一张图经 JPEG_VLD_420）、d3d11jpeg-ticket267-yuy2（4:2:2 的图以 YUY2 输出）、
 *   d3d11jpeg_counters（0xE08 的 JpgDone 增加不少于两条路径提交的作业数，JpgFail、JpgTimeout 不变）。
 * 没有 RKJPEGD 节点时各项记 SKIP（no RKJPEGD node），不计失败。带 -anyadapter（别家显卡）时没有直接提交一侧，
 * 解出的 NV12 改与 WIC 比 PSNR（判据同 -jpeg），对象建不出与不符都记 SKIP。
 *
 * 本文件是 vdecprobe.c 的一部分：在 vdecprobe_d3d11.h、vdecprobe_d3d11_vp8.h 与 vdecprobe_jpeg.h 之后包含，
 * 用其中的 VpD3d11*、Vpd11NodeByName、VpjParse、VpjDecodeDirect、VpjWicDecode、VpjJudgeNv12 与
 * vdecprobe_vlunit.h 的 VpuBegin/VpuEnd。不单独编译。
 */
#ifndef VDECPROBE_JPEGD3D_H
#define VDECPROBE_JPEGD3D_H

#define VPJ3_MIN_BUFFER_PIC   64u     /* sizeof (DXVA_PicParams_MJPEG) */
#define VPJ3_MIN_BUFFER_QM    512u    /* sizeof (DXVA_QMatrix_MJPEG) */
#define VPJ3_MIN_BUFFER_HUFF  2176u   /* sizeof (DXVA_HuffmanTable_MJPEG) */

/* 按节点元数据定 V->jpegExpect（见 VP_D3D11 的注释）。V->kmt 没开时临时开一次、读完即关。 */
static void
VpJpegExpectInit (APP *A, VP_D3D11 *V)
{
  int  Readable = 0;
  int  Opened = 0;
  UINT Node;

  V->jpegExpect = (V->jpegOnly != 0) ? 1 : -1;
  if (V->anyAdapter != 0) {
    return;
  }
  if (V->kmt.open == 0) {
    VpKmtOpen (A, V);
    Opened = V->kmt.open;
  }
  Node = Vpd11NodeByName (A, V, RKG_VID_NODE_NAME_STR_RKJPEGD, &Readable);
  if (Readable != 0) {
    V->jpegExpect = ((Node != 0u) || (V->jpegOnly != 0)) ? 1 : 0;
  }
  Info ("caps_jpeg: node metadata %s%s", (Readable == 0) ? "not readable" :
        ((Node != 0u) ? "has a RKJPEGD node: the six MJPEG/JPEG profiles are expected"
                      : "has no RKJPEGD node: no MJPEG/JPEG profile is expected"),
        (V->jpegOnly != 0) ? " (-expect-video jpeg-only)" : "");
  if (Opened != 0) {
    VpKmtClose (A, V);
  }
}

/* 建一个解码器只看能不能建，建成即放。 */
static int
Vpj3TryDecoder (VP_D3D11 *V, const GUID *Profile, UINT W, UINT H, HRESULT *Hr)
{
  D3D11_VIDEO_DECODER_DESC   Desc;
  D3D11_VIDEO_DECODER_CONFIG Cfg;
  ID3D11VideoDecoder        *Dec = NULL;
  UINT                       Count = 0u;

  memset (&Desc, 0, sizeof (Desc));
  Desc.Guid = *Profile;
  Desc.SampleWidth = W;
  Desc.SampleHeight = H;
  Desc.OutputFormat = DXGI_FORMAT_NV12;
  memset (&Cfg, 0, sizeof (Cfg));
  *Hr = V->videoDev->lpVtbl->GetVideoDecoderConfigCount (V->videoDev, &Desc, &Count);
  if ((*Hr != S_OK) || (Count == 0u)) {
    return 0;
  }
  *Hr = V->videoDev->lpVtbl->GetVideoDecoderConfig (V->videoDev, &Desc, 0u, &Cfg);
  if (*Hr != S_OK) {
    return 0;
  }
  *Hr = V->videoDev->lpVtbl->CreateVideoDecoder (V->videoDev, &Desc, &Cfg, &Dec);
  if ((*Hr != S_OK) || (Dec == NULL)) {
    return 0;
  }
  Dec->lpVtbl->Release (Dec);
  return 1;
}

/* caps_jpeg。 */
static void
VpCapsJpeg (VP_D3D11 *V)
{
  static const struct { UINT W, H; int Want; } k_sizes[4] = {
    { 16u, 16u, 1 }, { 4096u, 4096u, 1 }, { 14u, 16u, 0 }, { 4098u, 16u, 0 }
  };
  UINT     Count = V->videoDev->lpVtbl->GetVideoDecoderProfileCount (V->videoDev);
  char     Why[512];
  unsigned K, S;

  Why[0] = '\0';
  Info ("caps_jpeg: %d of %u MJPEG/JPEG profile(s) reported among %u; expectation %s", V->jpegCount,
        (unsigned)VP_JPEG_PROFILES, (unsigned)Count,
        (V->jpegExpect == 1) ? "reported" : ((V->jpegExpect == 0) ? "not reported" : "not derived"));
  if (V->jpegExpect == 0) {
    Test ("caps_jpeg", (V->jpegCount == 0) ? 1 : 0,
          "MJPEG/JPEG profiles are reported although the node metadata has no RKJPEGD node");
    return;
  }
  if ((V->jpegExpect < 0) && (V->jpegCount == 0)) {
    Skip ("caps_jpeg", "no MJPEG/JPEG profile is reported and the node metadata is not readable (-anyadapter)");
    return;
  }
  for (K = 0u; K < VP_JPEG_PROFILES; K++) {
    const GUID                *G = &k_vpJpegProfiles[K].Guid;
    const char                *N = k_vpJpegProfiles[K].Name;
    D3D11_VIDEO_DECODER_DESC   Desc;
    D3D11_VIDEO_DECODER_CONFIG Cfg;
    UINT                       Cfgs = 0u;
    BOOL                       Nv12 = FALSE, Yuy2 = FALSE;
    HRESULT                    HrN, HrY, Hr;
    const int                  WantYuy2 = (k_vpJpegProfiles[K].Sampling == 1u) ? 1 : 0;

    if (V->jpegIndex[K] < 0) {
      snprintf (Why, sizeof (Why), "%s is not reported", N);
      break;
    }
    if ((V->jpegExpect == 1) && (V->jpegIndex[K] != (int)(Count - VP_JPEG_PROFILES + K))) {
      snprintf (Why, sizeof (Why), "%s is profile %d, want %u (the six MJPEG/JPEG profiles close the table in the order "
                "MJPEG 420/422/444, JPEG 420/422/444)", N, V->jpegIndex[K], (unsigned)(Count - VP_JPEG_PROFILES + K));
      break;
    }
    memset (&Desc, 0, sizeof (Desc));
    Desc.Guid = *G;
    Desc.SampleWidth = 256u;
    Desc.SampleHeight = 256u;
    Desc.OutputFormat = DXGI_FORMAT_NV12;
    memset (&Cfg, 0, sizeof (Cfg));
    Hr = V->videoDev->lpVtbl->GetVideoDecoderConfigCount (V->videoDev, &Desc, &Cfgs);
    if ((Hr == S_OK) && (Cfgs != 0u)) {
      Hr = V->videoDev->lpVtbl->GetVideoDecoderConfig (V->videoDev, &Desc, 0u, &Cfg);
    }
    HrN = V->videoDev->lpVtbl->CheckVideoDecoderFormat (V->videoDev, G, DXGI_FORMAT_NV12, &Nv12);
    HrY = V->videoDev->lpVtbl->CheckVideoDecoderFormat (V->videoDev, G, DXGI_FORMAT_YUY2, &Yuy2);
    Info ("caps_jpeg: %s profile[%d] configs=%u ConfigBitstreamRaw=%u (want 1); NV12 hr=0x%08lX supported=%d (want 1); "
          "YUY2 hr=0x%08lX supported=%d (want %d)", N, V->jpegIndex[K], (unsigned)Cfgs, (unsigned)Cfg.ConfigBitstreamRaw,
          (unsigned long)HrN, (int)Nv12, (unsigned long)HrY, (int)Yuy2, WantYuy2);
    if ((Hr != S_OK) || (Cfgs == 0u) || (Cfg.ConfigBitstreamRaw != 1u)) {
      snprintf (Why, sizeof (Why), "%s: %u configuration(s), ConfigBitstreamRaw=%u (want 1), hr=0x%08lX", N,
                (unsigned)Cfgs, (unsigned)Cfg.ConfigBitstreamRaw, (unsigned long)Hr);
      break;
    }
    if ((HrN != S_OK) || (Nv12 == FALSE) || (HrY != S_OK) || (((Yuy2 != FALSE) ? 1 : 0) != WantYuy2)) {
      snprintf (Why, sizeof (Why), "%s: CheckVideoDecoderFormat NV12 %d (hr=0x%08lX), YUY2 %d (hr=0x%08lX); want NV12 1 "
                "and YUY2 %d", N, (int)Nv12, (unsigned long)HrN, (int)Yuy2, (unsigned long)HrY, WantYuy2);
      break;
    }
    for (S = 0u; S < 4u; S++) {
      int Got = Vpj3TryDecoder (V, G, k_sizes[S].W, k_sizes[S].H, &Hr);

      Info ("caps_jpeg: %s %ux%u decoder %s (hr=0x%08lX, want %s)", N, (unsigned)k_sizes[S].W, (unsigned)k_sizes[S].H,
            (Got != 0) ? "created" : "not created", (unsigned long)Hr, (k_sizes[S].Want != 0) ? "created" : "refused");
      if (Got != k_sizes[S].Want) {
        snprintf (Why, sizeof (Why), "%s: a %ux%u decoder was %s (hr=0x%08lX); the limits are 16x16..4096x4096", N,
                  (unsigned)k_sizes[S].W, (unsigned)k_sizes[S].H, (Got != 0) ? "created" : "not created",
                  (unsigned long)Hr);
        break;
      }
    }
    if (Why[0] != '\0') {
      break;
    }
  }
  if (Why[0] != '\0') {
    VpOwnOnly (V, "caps_jpeg", Why);
    return;
  }
  Test ("caps_jpeg", 1, "");
}

/* 一份解码输出的可见区描述：Luma 起点、行距，NV12 的色度起点（YUY2 为 NULL），宽高。 */
typedef struct {
  const uint8_t *Luma;
  const uint8_t *Chroma;
  uint32_t       Pitch;
  uint32_t       W;
  uint32_t       H;
  int            Yuy2;
} VPJ3_VIEW;

/* 两份输出的可见区逐字节比。回 1 = 相同；不同时 Why 写第一处的平面、行、字节与两个值。 */
static int
Vpj3Same (const VPJ3_VIEW *X, const VPJ3_VIEW *Y, char *Why, size_t Cap)
{
  uint32_t Rows = X->H;
  uint32_t Bytes = X->Yuy2 ? 2u * ((X->W + 1u) & ~1u) : X->W;
  uint32_t R, B, Plane;

  for (Plane = 0u; Plane < (X->Yuy2 ? 1u : 2u); Plane++) {
    const uint8_t *Px = (Plane == 0u) ? X->Luma : X->Chroma;
    const uint8_t *Py = (Plane == 0u) ? Y->Luma : Y->Chroma;

    if (Plane == 1u) {
      Rows = (X->H + 1u) / 2u;
      Bytes = 2u * ((X->W + 1u) / 2u);
    }
    for (R = 0u; R < Rows; R++) {
      for (B = 0u; B < Bytes; B++) {
        uint8_t Vx = Px[(size_t)R * X->Pitch + B];
        uint8_t Vy = Py[(size_t)R * Y->Pitch + B];

        if (Vx != Vy) {
          snprintf (Why, Cap, "the D3D11 output differs from the direct submission at %s row %u byte %u: 0x%02X vs 0x%02X",
                    X->Yuy2 ? "YUY2" : ((Plane == 0u) ? "luma" : "chroma"), (unsigned)R, (unsigned)B, (unsigned)Vx,
                    (unsigned)Vy);
          return 0;
        }
      }
    }
  }
  return 1;
}

/* 一张图经 D3D11 解码。ProfileIdx 是 k_vpJpegProfiles 的下标，Fmt 是 NV12 或 YUY2。ProbeBuffers 非 0 时在本帧里
   另取五类缓冲看大小（图像参数、量化表、霍夫曼表、码流应取得到且不小于结构大小与码流长度，片控制应取不到）。
   成功时 *Out 是 malloc 的读回副本（暂存映射的行距 *Pitch，NV12 的色度在 *Pitch × 纹理高处），*TexH 是纹理高。
   回 1 = 解出并读回；0 = 失败，*Unbuilt 置 1 表示建不出或某一步被拒（Why 写哪一步与 hr）。 */
static int
Vpj3Decode (VP_D3D11 *V, const char *Item, unsigned ProfileIdx, DXGI_FORMAT Fmt, const VPJ_PARSE *P,
            const uint8_t *Data, uint32_t Len, int ProbeBuffers, uint8_t **Out, uint32_t *Pitch, uint32_t *TexH,
            DWORD *Ms, int *Unbuilt, char *Why, size_t Cap)
{
  const GUID                   *G = &k_vpJpegProfiles[ProfileIdx].Guid;
  ID3D11VideoContext           *Vc = V->videoCtx;
  ID3D11VideoDecoder           *Dec = NULL;
  ID3D11Texture2D              *Tex = NULL;
  ID3D11Texture2D              *Staging = NULL;
  ID3D11VideoDecoderOutputView *View = NULL;
  D3D11_VIDEO_DECODER_BUFFER_DESC Bd[4];
  D3D11_MAPPED_SUBRESOURCE      M;
  const uint8_t                *Map;
  UINT                          W2 = (P->Width + 1u) & ~1u;
  UINT                          H2 = (Fmt == DXGI_FORMAT_NV12) ? ((P->Height + 1u) & ~1u) : P->Height;
  UINT                          Raw = 0u, N = 0u, I;
  HRESULT                       hr = S_OK;
  DWORD                         T0;
  int                           Ok = 0;
  int                           Begun = 0;

  *Out = NULL;
  *Unbuilt = 0;
  *Ms = 0u;
  *TexH = H2;
  Dec = VpD3d11BuildDecoderFor (V, G, Fmt, W2, H2, 1u, Item, "JPEG ", &hr, &Raw);
  if (Dec == NULL) {
    snprintf (Why, Cap, "the %s decoder %ux%u (%s) could not be created (hr=0x%08lX)", k_vpJpegProfiles[ProfileIdx].Name,
              W2, H2, (Fmt == DXGI_FORMAT_YUY2) ? "YUY2" : "NV12", (unsigned long)hr);
    *Unbuilt = 1;
    goto Done;
  }
  Tex = VpD3d11DecTextureOf (V, Fmt, W2, H2, 1u, 0, &hr);
  Staging = (Tex != NULL) ? VpD3d11StagingOf (V, Fmt, W2, H2, &hr) : NULL;
  View = (Staging != NULL) ? VpD3d11OutViewFor (V, G, Tex, 0u, &hr) : NULL;
  if (View == NULL) {
    snprintf (Why, Cap, "the %ux%u %s decode texture, its staging copy or the output view could not be created (hr=0x%08lX)",
              W2, H2, (Fmt == DXGI_FORMAT_YUY2) ? "YUY2" : "NV12", (unsigned long)hr);
    *Unbuilt = 1;
    goto Done;
  }
  T0 = GetTickCount ();
  hr = Vc->lpVtbl->DecoderBeginFrame (Vc, Dec, View, 0u, NULL);
  if (FAILED (hr)) {
    snprintf (Why, Cap, "DecoderBeginFrame hr=0x%08lX", (unsigned long)hr);
    *Unbuilt = 1;
    goto Done;
  }
  Begun = 1;
  if (ProbeBuffers != 0) {
    static const struct { D3D11_VIDEO_DECODER_BUFFER_TYPE T; const char *N; UINT Min; } k_probe[5] = {
      { D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, "PICTURE_PARAMETERS", VPJ3_MIN_BUFFER_PIC },
      { D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX, "INVERSE_QUANTIZATION_MATRIX", VPJ3_MIN_BUFFER_QM },
      { D3D11_VIDEO_DECODER_BUFFER_HUFFMAN_TABLE, "HUFFMAN_TABLE", VPJ3_MIN_BUFFER_HUFF },
      { D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, "BITSTREAM", 0u },
      { D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, "SLICE_CONTROL", 0u },
    };
    for (I = 0u; I < 5u; I++) {
      void *Buf = NULL;
      UINT  Sz = 0u;
      UINT  Min = (k_probe[I].T == D3D11_VIDEO_DECODER_BUFFER_BITSTREAM) ? Len : k_probe[I].Min;

      hr = Vc->lpVtbl->GetDecoderBuffer (Vc, Dec, k_probe[I].T, &Sz, &Buf);
      Info ("%s: GetDecoderBuffer(%s) hr=0x%08lX size=%u (want %s %u)", Item, k_probe[I].N, (unsigned long)hr,
            (unsigned)Sz, (I < 4u) ? "at least" : "none, not", (unsigned)Min);
      if (SUCCEEDED (hr)) {
        (void)Vc->lpVtbl->ReleaseDecoderBuffer (Vc, Dec, k_probe[I].T);
      }
      if ((I < 4u) && (FAILED (hr) || (Sz < Min))) {
        snprintf (Why, Cap, "the %s decoder buffer is unavailable or %u bytes (want at least %u, hr=0x%08lX)", k_probe[I].N,
                  (unsigned)Sz, (unsigned)Min, (unsigned long)hr);
        goto Done;
      }
      if ((I == 4u) && SUCCEEDED (hr)) {
        snprintf (Why, Cap, "a SLICE_CONTROL decoder buffer of %u bytes is available although JPEG takes no slice control",
                  (unsigned)Sz);
        goto Done;
      }
    }
  }
  memset (Bd, 0, sizeof (Bd));
  {
    const struct { D3D11_VIDEO_DECODER_BUFFER_TYPE T; const char *N; const void *Src; UINT Bytes; int Use; } k_put[4] = {
      { D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, "PICTURE_PARAMETERS", &P->Pp, (UINT)sizeof (P->Pp), 1 },
      { D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX, "INVERSE_QUANTIZATION_MATRIX", &P->Qm,
        (UINT)sizeof (P->Qm), P->HaveQm },
      { D3D11_VIDEO_DECODER_BUFFER_HUFFMAN_TABLE, "HUFFMAN_TABLE", &P->Huff, (UINT)sizeof (P->Huff), P->HaveHuff },
      { D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, "BITSTREAM", Data, Len, 1 },
    };

    for (I = 0u; I < 4u; I++) {
      if (k_put[I].Use == 0) {
        continue;
      }
      if (VpD3d11PutBuffer (Vc, Dec, k_put[I].T, k_put[I].N, k_put[I].Src, k_put[I].Bytes, &hr) == 0) {
        snprintf (Why, Cap, "the %s decoder buffer is unavailable or too small for %u bytes (hr=0x%08lX, INFO above)",
                  k_put[I].N, (unsigned)k_put[I].Bytes, (unsigned long)hr);
        *Unbuilt = 1;
        goto Done;
      }
      Bd[N].BufferType = k_put[I].T;
      Bd[N].DataSize = k_put[I].Bytes;
      N++;
    }
  }
  hr = Vc->lpVtbl->SubmitDecoderBuffers (Vc, Dec, N, Bd);
  if (FAILED (hr)) {
    snprintf (Why, Cap, "SubmitDecoderBuffers with %u buffer(s) hr=0x%08lX (qm %d, huffman %d, bitstream %u bytes)",
              (unsigned)N, (unsigned long)hr, P->HaveQm, P->HaveHuff, (unsigned)Len);
    *Unbuilt = 1;
    goto Done;
  }
  Begun = 0;
  hr = Vc->lpVtbl->DecoderEndFrame (Vc, Dec);
  if (FAILED (hr)) {
    snprintf (Why, Cap, "DecoderEndFrame hr=0x%08lX", (unsigned long)hr);
    *Unbuilt = 1;
    goto Done;
  }
  Map = VpD3d11CopyMapRead (V, Tex, 0u, Staging, &M, &hr);
  *Ms = GetTickCount () - T0;
  if (Map == NULL) {
    snprintf (Why, Cap, "the decoded texture could not be copied to the staging texture and mapped (hr=0x%08lX)",
              (unsigned long)hr);
    *Unbuilt = 1;
    goto Done;
  }
  {
    size_t Bytes = (size_t)M.RowPitch * H2 * ((Fmt == DXGI_FORMAT_NV12) ? 3u : 2u) / 2u;

    *Pitch = (uint32_t)M.RowPitch;
    *Out = (uint8_t *)malloc (Bytes);
    if (*Out != NULL) {
      memcpy (*Out, Map, Bytes);
    }
  }
  V->context->lpVtbl->Unmap (V->context, (ID3D11Resource *)Staging, 0u);
  if (*Out == NULL) {
    snprintf (Why, Cap, "out of memory for the readback copy");
    goto Done;
  }
  Info ("%s: %s %ux%u (texture %ux%u %s, cfg raw=%u), %u buffer(s), decoded and read back in %u ms", Item,
        k_vpJpegProfiles[ProfileIdx].Name, (unsigned)P->Width, (unsigned)P->Height, W2, H2,
        (Fmt == DXGI_FORMAT_YUY2) ? "YUY2" : "NV12", Raw, (unsigned)N, (unsigned)*Ms);
  Ok = 1;
Done:
  if (Begun != 0) {
    (void)Vc->lpVtbl->DecoderEndFrame (Vc, Dec);
  }
  if (View != NULL) {
    View->lpVtbl->Release (View);
  }
  if (Staging != NULL) {
    Staging->lpVtbl->Release (Staging);
  }
  if (Tex != NULL) {
    Tex->lpVtbl->Release (Tex);
  }
  if (Dec != NULL) {
    Dec->lpVtbl->Release (Dec);
  }
  return Ok;
}

/* 组内共享：直接提交一侧是否可用、提交计数。 */
typedef struct {
  VPU_UNIT U;
  int      DirectOk;
  char     DirectWhy[512];
  uint32_t D3dJobs;
  uint32_t DirectJobs;
} VPJ3_RUN;

/* 一项：Item 名、图像、profile、输出格式；ProbeBuffers 见 Vpj3Decode。 */
static void
Vpj3Item (APP *A, VP_D3D11 *V, VPJ3_RUN *Run, const char *Item, const uint8_t *Data, uint32_t Len, int ForceProfile,
          int Yuy2, int ProbeBuffers)
{
  VPJ_PARSE  P;
  VPJ_DIRECT Dr;
  uint8_t   *Out = NULL;
  uint32_t   Pitch = 0u, TexH = 0u;
  DWORD      Ms = 0u;
  int        Unbuilt = 0;
  unsigned   Idx;
  char       Why[512];

  memset (&Dr, 0, sizeof (Dr));
  if (VpjParse (Data, Len, &P, Why, sizeof (Why)) == 0) {
    Test (Item, 0, Why);
    return;
  }
  Idx = (ForceProfile >= 0) ? (unsigned)ForceProfile : VpjProfileSampling (&P);
  if (Vpj3Decode (V, Item, Idx, Yuy2 ? DXGI_FORMAT_YUY2 : DXGI_FORMAT_NV12, &P, Data, Len, ProbeBuffers, &Out, &Pitch,
                  &TexH, &Ms, &Unbuilt, Why, sizeof (Why)) == 0) {
    if (V->anyAdapter != 0) {
      Skip (Item, Why);
    } else {
      Test (Item, 0, Why);
    }
    return;
  }
  Run->D3dJobs++;
  if (V->anyAdapter != 0) {
    /* 别家显卡：没有直接提交一侧，与 WIC 比 PSNR，不符记 SKIP。 */
    VPJ_REF Ref;

    if (Yuy2 != 0) {
      Skip (Item, "the YUY2 output is compared with the direct submission only (-anyadapter has none)");
    } else if (VpjWicDecode (Data, Len, &Ref, Why, sizeof (Why)) == 0) {
      Skip (Item, Why);
    } else {
      Dr.Out = Out;
      Dr.Pitch = Pitch;
      Dr.ChromaOffset = Pitch * TexH;
      if (VpjJudgeNv12 (Item, &Dr, &Ref, Why, sizeof (Why)) != 0) {
        Test (Item, 1, NULL);
      } else {
        Skip (Item, Why);
      }
      Dr.Out = NULL;
      VpjRefFree (&Ref);
    }
    free (Out);
    return;
  }
  if (Run->DirectOk == 0) {
    snprintf (Why, sizeof (Why), "the direct submission path is not available: %s", Run->DirectWhy);
    Test (Item, 0, Why);
    free (Out);
    return;
  }
  if (VpjDecodeDirect (A, &Run->U, Item, &P, Data, Len, Yuy2 ? VCODEC_JPEG_OUT_YUY2 : VCODEC_JPEG_OUT_NV12, &Dr, Why,
                       sizeof (Why)) == 0) {
    char Full[600];

    snprintf (Full, sizeof (Full), "direct submission: %s", Why);
    Test (Item, 0, Full);
    free (Out);
    return;
  }
  Run->DirectJobs++;
  {
    VPJ3_VIEW X, Y;
    int       Ok;

    X.Luma = Out;
    X.Chroma = Yuy2 ? NULL : Out + (size_t)Pitch * TexH;
    X.Pitch = Pitch;
    X.W = P.Width;
    X.H = P.Height;
    X.Yuy2 = Yuy2;
    Y.Luma = Dr.Out;
    Y.Chroma = Yuy2 ? NULL : Dr.Out + Dr.ChromaOffset;
    Y.Pitch = Dr.Pitch;
    Y.W = P.Width;
    Y.H = P.Height;
    Y.Yuy2 = Yuy2;
    Ok = Vpj3Same (&X, &Y, Why, sizeof (Why));
    if ((Ok != 0) && (P.Sampling == VPJ_SAMP_GRAY)) {
      uint32_t R, B, Bad = 0u;

      for (R = 0u; R < (P.Height + 1u) / 2u; R++) {
        for (B = 0u; B < 2u * ((P.Width + 1u) / 2u); B++) {
          Bad += (X.Chroma[(size_t)R * Pitch + B] != 0x80u) ? 1u : 0u;
        }
      }
      Info ("%s: gray image: %u D3D11 chroma byte(s) not 0x80", Item, (unsigned)Bad);
      if (Bad != 0u) {
        snprintf (Why, sizeof (Why), "%u chroma byte(s) of the D3D11 output are not 0x80 for a one-component image",
                  (unsigned)Bad);
        Ok = 0;
      }
    }
    Info ("%s: D3D11 output %s the direct submission (%ux%u, %s; direct job %u us)", Item, Ok ? "equals" : "differs from",
          (unsigned)P.Width, (unsigned)P.Height, Yuy2 ? "YUY2" : "NV12", (unsigned)Dr.JobUs);
    Test (Item, Ok, Why);
  }
  VpjDirectFree (&Dr);
  free (Out);
}

/* 等 rkjpegd 段的计数落定（同 Vpd11WaitLegDone）。 */
static void
Vpj3WaitDone (APP *A, const rkgpu_video_state *Before, uint32_t Want)
{
  DWORD     T0 = GetTickCount ();
  VPU_COUNT B;

  VpuCountOf (Before, RKG_VID_SUB_UNIT_RKJPEGD, &B);
  for (;;) {
    VPU_COUNT Now;

    if ((B.Have == 0) || (VpuCountRead (A, RKG_VID_SUB_UNIT_RKJPEGD, &Now) == 0)) {
      return;
    }
    if (((uint32_t)(Now.Done - B.Done) >= Want) || (Now.Fail != B.Fail) || (Now.Timeout != B.Timeout)) {
      return;
    }
    if ((GetTickCount () - T0) >= A->TimeoutMs) {
      return;
    }
    Sleep (VP_POLL_MS);
  }
}

/* -d3d11jpeg 组的入口（D3D11 组表的签名）。 */
static void
VpRunD3d11Jpeg (APP *A, int AnyAdapter, int ExpectOn)
{
  VP_D3D11          V;
  VPJ3_RUN          Run;
  const char       *OpenWhy = NULL;
  char              Names[VDVJ_DECODE_COUNT + 4u][64];
  char              Why[512];
  rkgpu_video_state Before, After;
  uint32_t          I, ItemCount = 0u, BigBytes = 0u;
  int               HaveBefore = 0, Missing = -1;
  uint8_t          *Big = NULL;

  (void)ExpectOn;
  for (I = 0u; I < VDVJ_DECODE_COUNT; I++) {
    snprintf (Names[ItemCount++], sizeof (Names[0]), "d3d11jpeg-%s", k_vdvj_decode[I].Name + 5);
  }
  snprintf (Names[ItemCount++], sizeof (Names[0]), "d3d11jpeg-big-4096");
  snprintf (Names[ItemCount++], sizeof (Names[0]), "d3d11jpeg-testorig-jpeg420");
  snprintf (Names[ItemCount++], sizeof (Names[0]), "d3d11jpeg-ticket267-yuy2");
  snprintf (Names[ItemCount++], sizeof (Names[0]), "d3d11jpeg_counters");

  memset (&V, 0, sizeof (V));
  memset (&Run, 0, sizeof (Run));
  V.anyAdapter = AnyAdapter;
  V.jpegOnly = A->ExpectVideoJpegOnly;
  V.SaveDir = A->SaveDir;
  if (VpD3d11Open (&V, "-d3d11jpeg", &OpenWhy) == 0) {
    for (I = 0u; I < ItemCount; I++) {
      Skip (Names[I], OpenWhy);
    }
    VpD3d11Close (&V);
    return;
  }
  VpKmtOpen (A, &V);
  VpJpegExpectInit (A, &V);
  for (I = 0u; I < VP_JPEG_PROFILES; I++) {
    if ((Missing < 0) && (Vpd11HaveProfile (&V, &k_vpJpegProfiles[I].Guid) == 0)) {
      Missing = (int)I;
    }
  }
  if ((V.jpegExpect == 0) || ((V.jpegExpect < 0) && (Missing >= 0))) {
    for (I = 0u; I < ItemCount; I++) {
      Skip (Names[I], (V.jpegExpect == 0) ? "no RKJPEGD node" : "no MJPEG/JPEG decoder is reported on this GPU");
    }
    VpKmtClose (A, &V);
    VpD3d11Close (&V);
    return;
  }
  if (Missing >= 0) {
    snprintf (Why, sizeof (Why), "%s is not reported although the node metadata has a RKJPEGD node (see the video: caps "
              "summary line in the driver log)", k_vpJpegProfiles[Missing].Name);
    for (I = 0u; I < ItemCount; I++) {
      Test (Names[I], 0, Why);
    }
    VpKmtClose (A, &V);
    VpD3d11Close (&V);
    return;
  }

  /* 直接提交一侧：在 RKJPEGD 节点上建上下文，再对齐日志、建命令缓冲（与主路径同一次序）。 */
  if ((AnyAdapter == 0) && (V.kmt.open != 0)) {
    Run.DirectOk = VpuBegin (A, &Run.U, RKG_VID_SUB_UNIT_RKJPEGD, RKG_VID_NODE_NAME_STR_RKJPEGD, Run.DirectWhy,
                             sizeof (Run.DirectWhy));
    if (Run.DirectOk != 0) {
      (void)LogSeekEnd (A);
      if (CmdSetup (A) == 0) {
        snprintf (Run.DirectWhy, sizeof (Run.DirectWhy), "the command buffer could not be set up (INFO above)");
        VpuEnd (A, &Run.U);
        Run.DirectOk = 0;
      }
    }
  } else if (AnyAdapter == 0) {
    snprintf (Run.DirectWhy, sizeof (Run.DirectWhy), "no KMT device could be opened for this adapter (INFO above)");
  }
  if (AnyAdapter == 0) {
    HaveBefore = VpCountersRead (A, &V, "d3d11jpeg_counters", "before", &Before);
  }

  for (I = 0u; I < VDVJ_DECODE_COUNT; I++) {
    Vpj3Item (A, &V, &Run, Names[I], k_vdvj_decode[I].Data, k_vdvj_decode[I].Bytes, -1, 0, (I == 0u) ? 1 : 0);
  }
  Big = VpjBigImage (&BigBytes, Why, sizeof (Why));
  if (Big == NULL) {
    Test (Names[VDVJ_DECODE_COUNT], 0, Why);
  } else {
    Vpj3Item (A, &V, &Run, Names[VDVJ_DECODE_COUNT], Big, BigBytes, -1, 0, 0);
    free (Big);
  }
  Vpj3Item (A, &V, &Run, Names[VDVJ_DECODE_COUNT + 1u], k_vdvj_decode[0].Data, k_vdvj_decode[0].Bytes, 3, 0, 0);
  Vpj3Item (A, &V, &Run, Names[VDVJ_DECODE_COUNT + 2u], k_vdvj_decode[1].Data, k_vdvj_decode[1].Bytes, 1, 1, 0);

  if ((AnyAdapter == 0) && (HaveBefore != 0)) {
    VPU_COUNT B, Af;
    uint32_t  Jobs = Run.D3dJobs + Run.DirectJobs;

    Vpj3WaitDone (A, &Before, Jobs);
    if (VpCountersRead (A, &V, "d3d11jpeg_counters", "after", &After) != 0) {
      VpuCountOf (&Before, RKG_VID_SUB_UNIT_RKJPEGD, &B);
      VpuCountOf (&After, RKG_VID_SUB_UNIT_RKJPEGD, &Af);
      Info ("d3d11jpeg_counters: JpgDone %u->%u (delta %u; D3D11 frames %u, direct jobs %u), JpgFail %u->%u, JpgTimeout "
            "%u->%u, JpgFault %u->%u, JpgLast=0x%08X", (unsigned)B.Done, (unsigned)Af.Done, (unsigned)(Af.Done - B.Done),
            (unsigned)Run.D3dJobs, (unsigned)Run.DirectJobs, (unsigned)B.Fail, (unsigned)Af.Fail, (unsigned)B.Timeout,
            (unsigned)Af.Timeout, (unsigned)B.Fault, (unsigned)Af.Fault, (unsigned)Af.Last);
      if ((B.Have == 0) || (Af.Have == 0)) {
        Test (Names[ItemCount - 1u], 0, "VIDEO_STATE is shorter than version 5 and has no rkjpegd segment");
      } else if (((uint32_t)(Af.Done - B.Done) < Jobs) || (Af.Fail != B.Fail) || (Af.Timeout != B.Timeout)) {
        snprintf (Why, sizeof (Why), "JpgDone grew by %u for %u job(s); JpgFail %u->%u, JpgTimeout %u->%u",
                  (unsigned)(Af.Done - B.Done), (unsigned)Jobs, (unsigned)B.Fail, (unsigned)Af.Fail,
                  (unsigned)B.Timeout, (unsigned)Af.Timeout);
        Test (Names[ItemCount - 1u], 0, Why);
      } else {
        Test (Names[ItemCount - 1u], 1, NULL);
      }
    }
  } else if (AnyAdapter != 0) {
    Skip (Names[ItemCount - 1u], "the job counters belong to this driver only (-anyadapter)");
  }
  if (Run.DirectOk != 0) {
    VpuEnd (A, &Run.U);
    CmdTeardown (A);
  }
  VpKmtClose (A, &V);
  VpD3d11Close (&V);
}

#endif /* VDECPROBE_JPEGD3D_H */
