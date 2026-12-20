/*
 * vdecprobe_d3d11_av1.h：-d3d11caps 的 caps_av1 一项与 -d3d11dec 的 AV1 四项（dec_av1_array、dec_av1_separate、
 * dec_av1_10bit、dec_av1_counters）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * caps_av1：AV1 Main（DXVA_ModeAV1_VLD_Profile0）是否报出与 -expect-av1 相符；报出时核解码配置一项
 * ConfigBitstreamRaw = 1、CheckVideoDecoderFormat 对 NV12 与 P010 都为真（一个 profile 覆盖 8 位与 10 位码流），
 * 以及 64×64 与 4096×2304 能建、4097×2304 不能建。-expect-av1 off 时只判 AV1 不报（内核开关
 * VideoAv1 为 0 或节点 2 没有起来）。不给 -expect-av1 时，探针按节点元数据推出 on 或 off（有名为 VDPU981、
 * 引擎类型为视频解码的节点即 on，见 vdecprobe.c 的 VpAv1ExpectQuery）；节点元数据查不到时才不判有无：报出时照上面核，
 * 没报时 SKIP 写原因。
 *
 * 四项解码与 -av1 组用同一份向量（vdecprobe_av1_vectors.h 的八段 libaom 码流）、同一套帧头解析与 DXVA 填写
 * （vdecprobe_av1dec.h 的 Vpda1Walk），期望是向量头里每个显示帧的 MD5（Y、U、V 三个平面的可见区，8 位每样本
 * 1 字节，10 位每样本 2 字节小端、取 P010 样本右移 6 位后的 10 位值，与 -av1 组同一口径）。dec_av1_array、
 * dec_av1_separate 与 dec_av1_counters 解 8 位的六段（NV12 输出），dec_av1_10bit 解 10 位的两段（P010 输出、
 * 数组组织）。隐藏帧提交但不比输出；show_existing_frame 的帧不提交，判据是所指纹理已经写出的输出的 MD5。
 *
 * 一帧走 ID3D11VideoContext 的标准流程（三类缓冲，没有量化矩阵）：DecoderBeginFrame →
 * GetDecoderBuffer/ReleaseDecoderBuffer 填图像参数、tile 控制与码流 → SubmitDecoderBuffers → DecoderEndFrame。
 * 码流缓冲放这一帧全部 tile 组的数据（Vpda1Walk 交出的那一段），tile 表的 DataOffset 相对它的起点。输出纹理是
 * NV12（8 位段）或 P010（10 位段）、带 D3D11_BIND_DECODER，按这一段所有帧的最大宽高建：数组组织用一块 10 层的
 * 数组（层数 = 表面池上限），每帧解进它的纹理号那一层；dec_av1_separate 每个纹理号一块单层纹理（层号恒为 0，
 * 与纹理号不同）。读回用 CopySubresourceRegion 到同格式的暂存、Map 后按两平面格式的约定（色度在
 * pData + RowPitch × 暂存高度）算 MD5。dec_av1_counters 前后各读一次 0xE08：Av1Done 的增加量等于提交的帧数，
 * Av1Fail 与 Av1Timeout 不变。
 *
 * 判据与 SKIP/FAIL 的界线照 vdecprobe_d3d11.h：不带 -anyadapter（对本驱动）时解码器、纹理、视图建不出来或
 * 某一步被拒判 FAIL 并写 hr，解出但与期望不符判 FAIL；带 -anyadapter 时这两种情况都记 SKIP 并写原因。AV1 没有
 * 报出时三项都 SKIP（-expect-av1 on 时判 FAIL）。计数经本组已有的 KMT 设备读，带 -anyadapter 时不开，该项记
 * SKIP。程序不开窗口，屏幕上不绘制任何内容。
 *
 * 本文件是 vdecprobe.c 的一部分：在 vdecprobe_d3d11_vp9.h 之后包含，直接用 vdecprobe_d3d11.h 的 VpD3d11* 辅助
 * 函数（建解码器、解码纹理、暂存与输出视图都走按 profile 与格式的那一份）、VpUnbuilt、VpDecMismatch 与
 * VpCountersRead，以及 vdecprobe_av1dec.h 的 Vpda1Walk、Vpda1MaxPass、Vpda1SegFromBuiltin 与 Vpda1Md5Plane。
 * 不单独编译。
 */
#ifndef VDECPROBE_D3D11_AV1_H
#define VDECPROBE_D3D11_AV1_H

/* -expect-av1 的三种取值：不给时不判有无。 */
#define VPD11AV1_EXPECT_ANY  (-1)
#define VPD11AV1_EXPECT_OFF  0
#define VPD11AV1_EXPECT_ON   1

/* 一块单层纹理对应一个纹理号；数组时用 VPDA1_SURFACE_POOL 层。 */
#define VPD11AV1_POOL VPDA1_SURFACE_POOL

/* 枚举解码 profile，找 AV1 Main。回 1 = 找到。 */
static int
Vpd11av1Reported (VP_D3D11 *V)
{
  UINT count = V->videoDev->lpVtbl->GetVideoDecoderProfileCount (V->videoDev);
  UINT i;

  for (i = 0u; i < count; i++) {
    GUID g;

    memset (&g, 0, sizeof (g));
    if (V->videoDev->lpVtbl->GetVideoDecoderProfile (V->videoDev, i, &g) != S_OK) {
      continue;
    }
    if (IsEqualGUID (&g, &k_vpAV1Profile0) != 0) {
      return 1;
    }
  }
  return 0;
}

/* AV1 不报时的处理：-expect-av1 on 时判 FAIL，其余 SKIP。回 1 = 已经报了、调用方接着跑。 */
static int
Vpd11av1Require (VP_D3D11 *V, const char *Name, int Expect)
{
  if (Vpd11av1Reported (V) != 0) {
    return 1;
  }
  if ((Expect == VPD11AV1_EXPECT_ON) && (V->anyAdapter == 0)) {
    Test (Name, 0, "the AV1 Main decode profile is not reported although -expect-av1 on (Parameters\\VideoAv1=1 and a "
                   "finished AV1 power-on chain are needed; see the video: caps summary line and the kernel line "
                   "'vdec: node 2 not reported')");
  } else {
    Skip (Name, "the AV1 Main decode profile is not reported on this GPU (node 2 not available)");
  }
  return 0;
}

static void
Vpd11av1Desc (D3D11_VIDEO_DECODER_DESC *desc, UINT W, UINT H, DXGI_FORMAT Fmt)
{
  memset (desc, 0, sizeof (*desc));
  desc->Guid = k_vpAV1Profile0;
  desc->SampleWidth = W;
  desc->SampleHeight = H;
  desc->OutputFormat = Fmt;
}

/* 建一个 AV1 解码器（输出 Fmt：8 位段 NV12、10 位段 P010）。配置取第一个 ConfigBitstreamRaw = 1 的（tile 数据加
   DXVA_Tile_AV1 表），写法同其余格式（VpD3d11BuildDecoderFor）。回 NULL 并写 *Hr。 */
static ID3D11VideoDecoder *
Vpd11av1BuildDecoder (VP_D3D11 *V, UINT W, UINT H, DXGI_FORMAT Fmt, HRESULT *Hr)
{
  return VpD3d11BuildDecoderFor (V, &k_vpAV1Profile0, Fmt, W, H, 1u, "dec_av1", "AV1 ", Hr, NULL);
}

/* ---- caps_av1 -------------------------------------------------------------------------------------------------- */

static void
VpCapsAv1 (VP_D3D11 *V, int Expect)
{
  static const DXGI_FORMAT Fmt[2] = { DXGI_FORMAT_NV12, DXGI_FORMAT_P010 };
  static const int FmtWant[2] = { 1, 1 };
  static const UINT BuildW[3] = { 64u, 4096u, 4097u };
  static const UINT BuildH[3] = { 64u, 2304u, 2304u };
  static const int BuildWant[3] = { 1, 1, 0 };
  D3D11_VIDEO_DECODER_DESC desc;
  D3D11_VIDEO_DECODER_CONFIG cfg;
  const char *Name = "caps_av1";
  UINT count = 0u;
  UINT i;
  int haveRaw = 0;
  int reported = Vpd11av1Reported (V);
  HRESULT hr;

  Info ("caps_av1: AV1 Main decode profile %s (-expect-av1 %s)", reported ? "reported" : "not reported",
        (Expect == VPD11AV1_EXPECT_ON) ? "on" : (Expect == VPD11AV1_EXPECT_OFF) ? "off" : "not given");
  if (Expect == VPD11AV1_EXPECT_OFF) {
    Test (Name, (reported == 0) ? 1 : 0,
          "the AV1 Main decode profile is reported although -expect-av1 off (node 2 is expected to be unavailable)");
    return;
  }
  if (Vpd11av1Require (V, Name, Expect) == 0) {
    return;
  }

  /* 解码配置：至少一项 ConfigBitstreamRaw = 1。 */
  Vpd11av1Desc (&desc, 1920u, 1080u, DXGI_FORMAT_NV12);
  hr = V->videoDev->lpVtbl->GetVideoDecoderConfigCount (V->videoDev, &desc, &count);
  if ((hr != S_OK) || (count == 0u)) {
    VpUnbuilt (V, Name, hr, "GetVideoDecoderConfigCount returned no config for AV1 Main / NV12");
    return;
  }
  for (i = 0u; i < count; ++i) {
    memset (&cfg, 0, sizeof (cfg));
    hr = V->videoDev->lpVtbl->GetVideoDecoderConfig (V->videoDev, &desc, i, &cfg);
    Info ("caps_av1: config[%u] hr=0x%08lx ConfigBitstreamRaw=%u (want one with 1)", (unsigned)i, (unsigned long)hr,
          (unsigned)cfg.ConfigBitstreamRaw);
    if ((hr == S_OK) && (cfg.ConfigBitstreamRaw == 1u)) {
      haveRaw = 1;
    }
  }
  if (haveRaw == 0) {
    VpUnbuilt (V, Name, S_OK, "no AV1 Main config reports ConfigBitstreamRaw == 1 (readings above)");
    return;
  }

  /* 输出格式：NV12（8 位码流）与 P010（10 位码流）都收。-anyadapter 下别的显卡答复不同时只记 INFO。 */
  for (i = 0u; i < 2u; ++i) {
    BOOL sup = FALSE;

    hr = V->videoDev->lpVtbl->CheckVideoDecoderFormat (V->videoDev, &k_vpAV1Profile0, Fmt[i], &sup);
    Info ("caps_av1: %s CheckVideoDecoderFormat hr=0x%08lx supported=%d (want %d)", (i == 0u) ? "NV12" : "P010",
          (unsigned long)hr, (hr == S_OK) ? (sup ? 1 : 0) : -1, FmtWant[i]);
    if ((V->anyAdapter == 0) && ((hr != S_OK) || ((sup ? 1 : 0) != FmtWant[i]))) {
      Test (Name, 0, "CheckVideoDecoderFormat for AV1 Main disagrees with NV12=true / P010=true (readings above)");
      return;
    }
  }

  /* 尺寸：64×64 与 4096×2304 能建，4097×2304 不能。 */
  for (i = 0u; i < 3u; ++i) {
    HRESULT bhr = S_OK;
    ID3D11VideoDecoder *dec = Vpd11av1BuildDecoder (V, BuildW[i], BuildH[i], DXGI_FORMAT_NV12, &bhr);
    int got = (dec != NULL) ? 1 : 0;

    Info ("caps_av1: %ux%u decoder %s (hr=0x%08lx, want %s)", (unsigned)BuildW[i], (unsigned)BuildH[i],
          got ? "created" : "not created", (unsigned long)bhr, BuildWant[i] ? "created" : "refused");
    if (dec != NULL) {
      dec->lpVtbl->Release (dec);
    }
    if ((V->anyAdapter == 0) && (got != BuildWant[i])) {
      Test (Name, 0, "the AV1 decoder size limits are not 64..4096 x 64..2304 (readings above)");
      return;
    }
  }
  Test (Name, 1, "");
}

/* ---- 解码四项 -------------------------------------------------------------------------------------------------- */

typedef struct {
  int      Broken;
  char     BrokenWhy[320];
  int      Build;
  HRESULT  Hr;
  char     BuildWhy[320];
  int      Mismatch;
  uint32_t Frames;      /* 比过输出的显示帧数 */
  uint32_t Submitted;   /* 提交的帧数 */
} VPD11AV1_RUN;

/* 一段的解码对象与遍历状态（Vpda1Walk 的回调上下文）。 */
typedef struct {
  VP_D3D11                     *V;
  const VPDA1_SEG              *S;
  int                           Array;
  DXGI_FORMAT                   Fmt;                    /* 8 位段 NV12、10 位段 P010 */
  uint32_t                      Bits;                   /* 这一段的位深 */
  ID3D11VideoDecoder           *dec;
  ID3D11Texture2D              *tex;                    /* Array 非 0 时是 VPD11AV1_POOL 层的数组 */
  ID3D11Texture2D              *staging;
  ID3D11VideoDecoderOutputView *views[VPD11AV1_POOL];   /* 数组每层一个，或每块单层纹理一个 */
  ID3D11Texture2D              *ftex[VPD11AV1_POOL];    /* Array 为 0 时每个纹理号一块 */
  uint32_t                      W;                      /* 输出纹理的宽高（这一段的最大值） */
  uint32_t                      H;
  uint32_t                      ShownW[VPD11AV1_POOL];  /* 每个纹理号最近一次写出的显示宽高 */
  uint32_t                      ShownH[VPD11AV1_POOL];
  VPD11AV1_RUN                 *Run;
  uint32_t                      SegFrames;
  int                           SegMismatch;
} VPD11AV1_SEGRUN;

/* 一帧交给 D3D11 解码器：图像参数、tile 控制、码流三类缓冲。回 1 = 每一步都成。 */
static int
Vpd11av1Submit (VP_D3D11 *V, ID3D11VideoDecoder *dec, ID3D11VideoDecoderOutputView *view, const VPA_DXVA *Dx,
                const uint8_t *Stream, uint32_t Bytes, HRESULT *Hr, const char **Why)
{
  static const D3D11_VIDEO_DECODER_BUFFER_TYPE k_type[3] = {
    D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL,
    D3D11_VIDEO_DECODER_BUFFER_BITSTREAM
  };
  static const char *k_name[3] = { "PICTURE_PARAMETERS", "SLICE_CONTROL", "BITSTREAM" };
  static const char *k_why[3] = {
    "the picture-parameters decoder buffer is unavailable or too small (INFO above)",
    "the tile-control decoder buffer is unavailable or too small for the frame's tiles (INFO above)",
    "the bitstream decoder buffer is unavailable or too small for the frame (INFO above)"
  };
  ID3D11VideoContext *vc = V->videoCtx;
  D3D11_VIDEO_DECODER_BUFFER_DESC bd[3];
  const void *src[3];
  UINT        bytes[3];
  UINT        i;
  HRESULT     hr;

  *Why = NULL;
  src[0] = &Dx->Pic;
  src[1] = &Dx->Tile[0];
  src[2] = Stream;
  bytes[0] = (UINT)sizeof (DXVA_PicParams_AV1);
  bytes[1] = (UINT)(sizeof (DXVA_Tile_AV1) * Dx->TileCount);
  bytes[2] = Bytes;

  hr = vc->lpVtbl->DecoderBeginFrame (vc, dec, view, 0u, NULL);
  *Hr = hr;
  if (FAILED (hr)) {
    *Why = "DecoderBeginFrame failed";
    return 0;
  }
  memset (bd, 0, sizeof (bd));
  for (i = 0u; i < 3u; i++) {
    if (VpD3d11PutBuffer (vc, dec, k_type[i], k_name[i], src[i], bytes[i], Hr) == 0) {
      (void)vc->lpVtbl->DecoderEndFrame (vc, dec);
      *Why = k_why[i];
      return 0;
    }
    bd[i].BufferType = k_type[i];
    bd[i].DataOffset = 0u;
    bd[i].DataSize = bytes[i];
  }
  hr = vc->lpVtbl->SubmitDecoderBuffers (vc, dec, 3u, bd);
  *Hr = hr;
  if (FAILED (hr)) {
    Info ("decode: AV1 SubmitDecoderBuffers hr=0x%08lx sizes pic=%u tiles=%u bitstream=%u", (unsigned long)hr,
          (unsigned)bytes[0], (unsigned)bytes[1], (unsigned)bytes[2]);
    (void)vc->lpVtbl->DecoderEndFrame (vc, dec);
    *Why = "SubmitDecoderBuffers failed (sizes in the INFO above)";
    return 0;
  }
  hr = vc->lpVtbl->DecoderEndFrame (vc, dec);
  *Hr = hr;
  if (FAILED (hr)) {
    *Why = "DecoderEndFrame failed";
    return 0;
  }
  return 1;
}

/* 一个纹理号的输出纹理与它的层：数组时是数组的那一层，否则是那一号的单层纹理（层 0）。 */
static ID3D11Texture2D *
Vpd11av1TexOf (const VPD11AV1_SEGRUN *R, uint32_t Surface, UINT *Layer)
{
  if (R->Array != 0) {
    *Layer = Surface;
    return R->tex;
  }
  *Layer = 0u;
  return R->ftex[Surface];
}

/* 读回一个纹理号的输出并按显示宽高算 MD5（Y，再色度的 U、V）。回 1 = 读到。 */
static int
Vpd11av1Md5 (VPD11AV1_SEGRUN *R, uint32_t Surface, uint32_t W, uint32_t H, char Hex[VPA_MD5_HEX_BYTES],
             HRESULT *Hr)
{
  D3D11_MAPPED_SUBRESOURCE m;
  const uint8_t *p;
  UINT Layer = 0u;
  ID3D11Texture2D *tex = Vpd11av1TexOf (R, Surface, &Layer);
  VPA_MD5 M;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  const uint8_t *Chroma;

  if (tex == NULL) {
    return 0;
  }
  p = VpD3d11CopyMapRead (R->V, tex, Layer, R->staging, &m, Hr);
  if (p == NULL) {
    return 0;
  }
  /* 8 位（NV12）：亮度每样本 1 字节，色度 U、V 交错、每对 2 字节；10 位（P010）各加倍，样本在 16 位的高 10 位。 */
  Chroma = p + (size_t)m.RowPitch * R->H;
  {
    const uint32_t Ten = (R->Bits == VCODEC_AV1_BIT_DEPTH_10) ? 1u : 0u;

    VpaMd5Init (&M);
    Vpda1Md5Plane (&M, p, (uint32_t)m.RowPitch, H, W, R->Bits, Ten ? 2u : 1u, 0u);
    Vpda1Md5Plane (&M, Chroma, (uint32_t)m.RowPitch, (H + 1u) / 2u, (W + 1u) / 2u, R->Bits, Ten ? 4u : 2u, 0u);
    Vpda1Md5Plane (&M, Chroma, (uint32_t)m.RowPitch, (H + 1u) / 2u, (W + 1u) / 2u, R->Bits, Ten ? 4u : 2u,
                   Ten ? 2u : 1u);
  }
  VpaMd5Final (&M, Digest);
  VpaMd5Hex (Digest, Hex);
  R->V->context->lpVtbl->Unmap (R->V->context, (ID3D11Resource *)R->staging, 0u);
  return 1;
}

/* 比一个显示帧：读回、算 MD5、与向量头比。 */
static void
Vpd11av1Compare (VPD11AV1_SEGRUN *R, const VPDA1_ITEM *Item, uint32_t Surface, uint32_t W, uint32_t H,
                 const char *Name, const char *Kind)
{
  char    Hex[VPA_MD5_HEX_BYTES];
  HRESULT hr = S_OK;

  if (Item->DisplayIndex >= R->S->DisplayCount) {
    R->Run->Broken = 1;
    snprintf (R->Run->BrokenWhy, sizeof (R->Run->BrokenWhy), "%s: display index %u is outside the %u MD5 line(s)", Name,
              (unsigned)Item->DisplayIndex, (unsigned)R->S->DisplayCount);
    return;
  }
  if (Vpd11av1Md5 (R, Surface, W, H, Hex, &hr) == 0) {
    R->Run->Build = 1;
    R->Run->Hr = hr;
    snprintf (R->Run->BuildWhy, sizeof (R->Run->BuildWhy),
              "%s: the decoded texture of index %u could not be copied to the staging texture and mapped", Name,
              (unsigned)Surface);
    return;
  }
  R->Run->Frames++;
  R->SegFrames++;
  Info ("%s: %s texture index %u md5 %s expected %s", Name, Kind, (unsigned)Surface, Hex,
        R->S->Md5[Item->DisplayIndex]);
  if (strcmp (Hex, R->S->Md5[Item->DisplayIndex]) != 0) {
    R->SegMismatch = 1;
    R->Run->Mismatch = 1;
    if ((R->V->SaveDir != NULL) && (R->V->SaveDir[0] != '\0') && (R->V->anyAdapter == 0)) {
      D3D11_MAPPED_SUBRESOURCE m;
      UINT Layer = 0u;
      ID3D11Texture2D *tex = Vpd11av1TexOf (R, Surface, &Layer);
      const uint8_t *p = (tex != NULL) ? VpD3d11CopyMapRead (R->V, tex, Layer, R->staging, &m, &hr) : NULL;

      if (p != NULL) {
        /* P010 一行的字节数是宽的两倍，排法与 NV12 相同（亮度行、再交错色度行）。 */
        (void)VpD3d11SaveNv12 (R->V->SaveDir, R->S->Name, Item->Index, p, (UINT)m.RowPitch,
                               (R->Bits == VCODEC_AV1_BIT_DEPTH_10) ? R->W * 2u : R->W, R->H);
        R->V->context->lpVtbl->Unmap (R->V->context, (ID3D11Resource *)R->staging, 0u);
      }
    }
  }
}

/* Vpda1Walk 的回调：show_existing_frame 读所指纹理；其余提交，显示帧读回比 MD5。 */
static int
Vpd11av1Visit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VPD11AV1_SEGRUN *R = (VPD11AV1_SEGRUN *)Ctx;
  char             Name[160];
  uint32_t         Surface = Item->Dx.Surface;
  HRESULT          hr = S_OK;
  const char      *why = NULL;
  UINT             Layer = 0u;

  (void)Why;
  (void)Cap;
  snprintf (Name, sizeof (Name), "%s-%u", R->S->Name, (unsigned)Item->Index);
  if (Surface >= VPD11AV1_POOL) {
    R->Run->Broken = 1;
    snprintf (R->Run->BrokenWhy, sizeof (R->Run->BrokenWhy), "%s: texture index %u is outside the pool of %u", Name,
              (unsigned)Surface, (unsigned)VPD11AV1_POOL);
    return 0;
  }
  if (Item->Dx.Submit == 0u) {
    if ((R->ShownW[Surface] == 0u) || (R->ShownH[Surface] == 0u)) {
      R->Run->Broken = 1;
      snprintf (R->Run->BrokenWhy, sizeof (R->Run->BrokenWhy),
                "%s: show_existing_frame points at texture index %u, which has no output yet", Name, (unsigned)Surface);
      return 0;
    }
    Vpd11av1Compare (R, Item, Surface, R->ShownW[Surface], R->ShownH[Surface], Name, "show_existing_frame");
    return ((R->Run->Broken == 0) && (R->Run->Build == 0)) ? 1 : 0;
  }

  if ((R->Array == 0) && (R->ftex[Surface] == NULL)) {
    R->ftex[Surface] = VpD3d11DecTextureOf (R->V, R->Fmt, R->W, R->H, 1u, 0, &hr);
    if (R->ftex[Surface] == NULL) {
      R->Run->Build = 1;
      R->Run->Hr = hr;
      snprintf (R->Run->BuildWhy, sizeof (R->Run->BuildWhy),
                "%s: a single-layer %ux%u %s texture with D3D11_BIND_DECODER could not be created", Name,
                (unsigned)R->W, (unsigned)R->H, (R->Fmt == DXGI_FORMAT_P010) ? "P010" : "NV12");
      return 0;
    }
    R->views[Surface] = VpD3d11OutViewFor (R->V, &k_vpAV1Profile0, R->ftex[Surface], 0u, &hr);
    if (R->views[Surface] == NULL) {
      R->Run->Build = 1;
      R->Run->Hr = hr;
      snprintf (R->Run->BuildWhy, sizeof (R->Run->BuildWhy),
                "%s: the AV1 decoder output view on a single-layer texture could not be created", Name);
      return 0;
    }
  }
  (void)Vpd11av1TexOf (R, Surface, &Layer);
  if (Vpd11av1Submit (R->V, R->dec, R->views[Surface], &Item->Dx, Item->Stream, Item->StreamBytes, &hr, &why) == 0) {
    R->Run->Build = 1;
    R->Run->Hr = hr;
    snprintf (R->Run->BuildWhy, sizeof (R->Run->BuildWhy), "%s: %s", Name, why);
    return 0;
  }
  R->Run->Submitted++;
  R->ShownW[Surface] = Item->Dx.Pic.width;
  R->ShownH[Surface] = Item->Dx.Pic.height;
  if (Item->Display == 0u) {
    Info ("%s: hidden frame submitted to texture index %u (layer %u); output not compared", Name, (unsigned)Surface,
          (unsigned)Layer);
    return 1;
  }
  Vpd11av1Compare (R, Item, Surface, Item->Dx.Pic.width, Item->Dx.Pic.height, Name,
                   (R->Array != 0) ? "array" : "separate");
  return ((R->Run->Broken == 0) && (R->Run->Build == 0)) ? 1 : 0;
}

/* 解一段：按这一段的最大宽高建解码器与纹理，再逐帧走一遍。 */
static void
Vpd11av1RunSegment (VP_D3D11 *V, const VPDA1_SEG *S, int Array, VPD11AV1_RUN *Run)
{
  VPD11AV1_SEGRUN R;
  VPDA1_MAX       M;
  char            Why[640];
  HRESULT         hr = S_OK;
  UINT            i;

  memset (&R, 0, sizeof (R));
  R.V = V;
  R.S = S;
  R.Array = Array;
  R.Bits = S->BitDepth;
  R.Fmt = (S->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
  R.Run = Run;
  if (Vpda1MaxPass (S, &M, Why, sizeof (Why)) == 0) {
    Run->Broken = 1;
    snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy), "%s: %s", S->Name, Why);
    return;
  }
  R.W = M.MaxWidth;
  R.H = M.MaxHeight;
  R.dec = Vpd11av1BuildDecoder (V, R.W, R.H, R.Fmt, &hr);
  if (R.dec == NULL) {
    Run->Build = 1;
    Run->Hr = hr;
    snprintf (Run->BuildWhy, sizeof (Run->BuildWhy),
              "the AV1 Main decoder for %ux%u %s could not be created (GetVideoDecoderConfig or CreateVideoDecoder)",
              (unsigned)R.W, (unsigned)R.H, (R.Fmt == DXGI_FORMAT_P010) ? "P010" : "NV12");
    goto done;
  }
  if (Array != 0) {
    R.tex = VpD3d11DecTextureOf (V, R.Fmt, R.W, R.H, VPD11AV1_POOL, 0, &hr);
    if (R.tex == NULL) {
      Run->Build = 1;
      Run->Hr = hr;
      snprintf (Run->BuildWhy, sizeof (Run->BuildWhy),
                "the %u-layer %ux%u %s texture with D3D11_BIND_DECODER could not be created", (unsigned)VPD11AV1_POOL,
                (unsigned)R.W, (unsigned)R.H, (R.Fmt == DXGI_FORMAT_P010) ? "P010" : "NV12");
      goto done;
    }
    for (i = 0u; i < VPD11AV1_POOL; i++) {
      R.views[i] = VpD3d11OutViewFor (V, &k_vpAV1Profile0, R.tex, i, &hr);
      if (R.views[i] == NULL) {
        Run->Build = 1;
        Run->Hr = hr;
        snprintf (Run->BuildWhy, sizeof (Run->BuildWhy),
                  "the AV1 decoder output view on layer %u of %u (%ux%u) could not be created", (unsigned)i,
                  (unsigned)VPD11AV1_POOL, (unsigned)R.W, (unsigned)R.H);
        goto done;
      }
    }
  }
  R.staging = VpD3d11StagingOf (V, R.Fmt, R.W, R.H, &hr);
  if (R.staging == NULL) {
    Run->Build = 1;
    Run->Hr = hr;
    snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "the %ux%u staging %s texture could not be created",
              (unsigned)R.W, (unsigned)R.H, (R.Fmt == DXGI_FORMAT_P010) ? "P010" : "NV12");
    goto done;
  }
  if ((Vpda1Walk (S, Vpd11av1Visit, &R, Why, sizeof (Why)) == 0) && (Run->Broken == 0) && (Run->Build == 0)) {
    Run->Broken = 1;
    snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy), "%s: %s", S->Name, Why);
  }

done:
  if (Run->Broken != 0) {
    Info ("dec_av1: %s: %u display frame(s) compared; the vector could not be run to its end", S->Name,
          (unsigned)R.SegFrames);
  } else if (Run->Build != 0) {
    Info ("dec_av1: %s: %u display frame(s) compared; the decoder or its textures could not be built", S->Name,
          (unsigned)R.SegFrames);
  } else {
    Info ("dec_av1: %s: %u display frame(s) compared, %s", S->Name, (unsigned)R.SegFrames,
          (R.SegMismatch != 0) ? "output differs from the vector" : "all match the vector");
  }
  if (R.staging != NULL) { R.staging->lpVtbl->Release (R.staging); }
  for (i = 0u; i < VPD11AV1_POOL; i++) {
    if (R.views[i] != NULL) { R.views[i]->lpVtbl->Release (R.views[i]); }
    if (R.ftex[i] != NULL) { R.ftex[i]->lpVtbl->Release (R.ftex[i]); }
  }
  if (R.tex != NULL) { R.tex->lpVtbl->Release (R.tex); }
  if (R.dec != NULL) { R.dec->lpVtbl->Release (R.dec); }
}

/* 跑完一个 AV1 项的各段：位深等于 Bits 的段进 Run，其余各写一行 INFO 说明由哪一项解。结果收成一行 TEST。
   Limit 非 0 时只跑第一段符合的（计数项用）。 */
static void
Vpd11av1ItemRun (VP_D3D11 *V, const char *Name, int Array, int Expect, uint32_t Bits, VPD11AV1_RUN *Out,
                 int Limit)
{
  VPD11AV1_RUN Run;
  VPDA1_SEG    Seg;
  uint32_t     I;
  int          Ran = 0;
  int          Skipped = 0;

  memset (&Run, 0, sizeof (Run));
  if (Vpd11av1Require (V, Name, Expect) == 0) {
    if (Out != NULL) {
      Out->Broken = -1;
    }
    return;
  }
#if VDVA1_SEGMENT_COUNT != 0
  for (I = 0u; I < VDVA1_SEGMENT_COUNT; I++) {
    Vpda1SegFromBuiltin (&Seg, &k_vdva1_segments[I]);
    if (Seg.BitDepth != Bits) {
      Info ("%s: %s (%u-bit) is not decoded here: %s", Name, Seg.Name, (unsigned)Seg.BitDepth,
            (Seg.BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? "the 10-bit segments go to P010 in dec_av1_10bit"
                                                       : "the 8-bit segments go to NV12 in the other AV1 items");
      continue;
    }
    Ran++;
    Vpd11av1RunSegment (V, &Seg, Array, &Run);
    /* 带 -anyadapter 时别的显卡可能只建不出某一尺寸的解码器（例如 66×66）：记下原因，接着跑下一段，让探针的
       DXVA 与 MD5 在能建的段上照样被核对。对本驱动建不出来就停（判 FAIL）。 */
    if ((Run.Build != 0) && (V->anyAdapter != 0) && (Limit == 0)) {
      Info ("%s: %s skipped on this GPU: %s (hr=0x%08lx)", Name, Seg.Name, Run.BuildWhy, (unsigned long)Run.Hr);
      Skipped++;
      Run.Build = 0;
      continue;
    }
    if ((Run.Broken != 0) || (Run.Build != 0) || (Limit != 0)) {
      break;
    }
  }
#else
  (void)I;
  (void)Seg;
  (void)Array;
  (void)Limit;
  (void)Skipped;
#endif
  if (Out != NULL) {
    *Out = Run;
  }
  if (Ran == 0) {
    Skip (Name, (Bits == VCODEC_AV1_BIT_DEPTH_10)
                  ? "no 10-bit AV1 vector segment is available (the AV1 vector header has none)"
                  : "no 8-bit AV1 vector segment is available (the AV1 vector header is empty)");
    if (Out != NULL) {
      Out->Broken = -1;
    }
    return;
  }
  Info ("%s: %u display frame(s) compared, %u frame(s) submitted", Name, (unsigned)Run.Frames,
        (unsigned)Run.Submitted);
  if (Limit != 0) {
    return;   /* 计数项自己判 */
  }
  if (Run.Broken != 0) {
    Test (Name, 0, Run.BrokenWhy);
  } else if (Run.Build != 0) {
    VpUnbuilt (V, Name, Run.Hr, Run.BuildWhy);
  } else if (Run.Mismatch != 0) {
    VpDecMismatch (V, Name);
  } else if ((Skipped != 0) && (Run.Frames == 0u)) {
    Skip (Name, "no AV1 segment of this bit depth could be decoded on this GPU (INFO above)");
  } else {
    Test (Name, 1, "");
  }
}

/* dec_av1_array：一块 10 层的纹理数组；每帧解进它的纹理号那一层。 */
static void
VpDecAv1Array (VP_D3D11 *V, int Expect)
{
  Vpd11av1ItemRun (V, "dec_av1_array", 1, Expect, VCODEC_AV1_BIT_DEPTH_8, NULL, 0);
}

/* dec_av1_separate：每个纹理号一块单层纹理，层号恒为 0。 */
static void
VpDecAv1Separate (VP_D3D11 *V, int Expect)
{
  Vpd11av1ItemRun (V, "dec_av1_separate", 0, Expect, VCODEC_AV1_BIT_DEPTH_8, NULL, 0);
}

/* dec_av1_10bit：10 位的两段，P010 输出的 10 层数组；每帧解进它的纹理号那一层，MD5 按 10 位样值算。 */
static void
VpDecAv110bit (VP_D3D11 *V, int Expect)
{
  Vpd11av1ItemRun (V, "dec_av1_10bit", 1, Expect, VCODEC_AV1_BIT_DEPTH_10, NULL, 0);
}

/* dec_av1_counters：解第一段 8 位的（数组组织），前后各读一次 0xE08：Av1Done 的增加量等于提交的帧数，
   Av1Fail 与 Av1Timeout 不变；输出也要与向量相符。 */
static void
VpDecAv1Counters (APP *A, VP_D3D11 *V, int Expect)
{
  const char       *Name = "dec_av1_counters";
  rkgpu_video_state before;
  rkgpu_video_state after;
  VPD11AV1_RUN      Run;
  DWORD             T0;

  if (Vpd11av1Require (V, Name, Expect) == 0) {
    return;
  }
  if (VpCountersRead (A, V, Name, "before the submissions", &before) == 0) {
    return;
  }
  memset (&Run, 0, sizeof (Run));
  Vpd11av1ItemRun (V, Name, 1, Expect, VCODEC_AV1_BIT_DEPTH_8, &Run, 1);
  if (Run.Broken < 0) {
    return;
  }
  if (Run.Broken != 0) {
    Test (Name, 0, Run.BrokenWhy);
    return;
  }
  if (Run.Build != 0) {
    VpUnbuilt (V, Name, Run.Hr, Run.BuildWhy);
    return;
  }
  V->context->lpVtbl->Flush (V->context);
  /* 等作业计数落定：Av1Done 多出提交的帧数，或 Av1Fail、Av1Timeout 动了，或到 -Timeout 的上限。 */
  T0 = GetTickCount ();
  for (;;) {
    rkgpu_video_state Now;

    if (VideoState (A, &Now, NULL, NULL) == 0) {
      break;
    }
    if (((uint32_t)(Now.Av1Done - before.Av1Done) >= Run.Submitted) || (Now.Av1Fail != before.Av1Fail) ||
        (Now.Av1Timeout != before.Av1Timeout) || ((GetTickCount () - T0) >= A->TimeoutMs)) {
      break;
    }
    Sleep (VP_POLL_MS);
  }
  if (VpCountersRead (A, V, Name, "after the submissions", &after) != 0) {
    uint32_t doneDelta = after.Av1Done - before.Av1Done;

    Info ("%s: luid=%s Av1Done %u->%u (delta %u, submitted frames %u), Av1Fail %u->%u, Av1Timeout %u->%u, "
          "Av1Last=0x%08X, md5 mismatch=%d", Name, LuidStr (A->Luid), (unsigned)before.Av1Done,
          (unsigned)after.Av1Done, (unsigned)doneDelta, (unsigned)Run.Submitted, (unsigned)before.Av1Fail,
          (unsigned)after.Av1Fail, (unsigned)before.Av1Timeout, (unsigned)after.Av1Timeout,
          (unsigned)after.Av1Last, Run.Mismatch);
    Test (Name, ((doneDelta == Run.Submitted) && (after.Av1Fail == before.Av1Fail) &&
                 (after.Av1Timeout == before.Av1Timeout) && (Run.Mismatch == 0)) ? 1 : 0,
          "the 0xE08 AV1 counters or the output do not match: Av1Done must rise by the submitted frame count, "
          "Av1Fail and Av1Timeout must stay, every display frame must match its MD5 (readings above)");
  }
}

#endif /* VDECPROBE_D3D11_AV1_H */
