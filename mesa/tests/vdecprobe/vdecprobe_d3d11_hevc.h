/*
 * vdecprobe_d3d11_hevc.h：-d3d11caps 与 -d3d11dec 的 HEVC 与 VP9 profile 2 各项。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * -d3d11caps 三项：
 *   - caps_format_hevc：CheckVideoDecoderFormat 按 HEVC Main 只对 NV12 为真、按 Main10 只对 P010 为真；
 *     -expect-hevc off 时六次都应回失败的 hr（运行时对驱动没有报的 profile 不调驱动）。
 *   - caps_format_vp9p2：按 VP9 profile 2 只对 P010 为真；-expect-video off 时三次都应回失败的 hr。
 *   - caps_config_hevc：Main/NV12 与 Main10/P010 的每一项配置 ConfigBitstreamRaw = 1、三个加密 GUID 为
 *     DXVA_NoEncrypt（探针交的片控制是 DXVA_Slice_HEVC_Short）；-expect-hevc off 时 SKIP。
 *   这三项里"只收""每一项"一类的取值是本驱动的；带 -anyadapter 时不符记 SKIP 并写原因（VpOwnOnly）。
 *
 * -d3d11dec 五项，与 -hevc 组用同一份向量与同一份期望（vdecprobe_hevc_vectors.h）：
 *   - dec_hevc_array：两段 8 位（Main/NV12）各建一个解码器，输出是一块 17 层的 NV12 数组
 *     （层数 = 表面池上限），每帧解进它的表面号（CurrPic.Index7Bits）那一层。
 *   - dec_hevc_separate：同两段，每帧一块单层纹理，层号恒为 0、与表面号不同。
 *   - dec_hevc_main10：10 位一段（Main10/P010），17 层 P010 数组，按 P010 的 16 位小端字节算 CRC32。
 *   - dec_hevc_counters：第一段 8 位，前后各读一次 0xE08：Done 的增加量等于提交的帧数，Fail 与
 *     Timeout 不变（带 -anyadapter 时不开 KMT 设备，记 SKIP）。
 *   - dec_vp9p2_build：建 1280x720、P010 输出的 VP9 profile 2 解码器（ConfigBitstreamRaw = 1）、
 *     一块 10 层 P010 解码纹理与每层一个输出视图，全部建成即通过，随即拆毁；不提交帧。
 *
 * DXVA 不在这里再填一遍：向量头里每帧的 DXVA_PicParams_HEVC、DXVA_Qmatrix_HEVC（可空）与
 * DXVA_Slice_HEVC_Short 片表就是 vdecprobe_hevc.h 的主机侧（参数集、片头、POC、参考集与 DPB）填出的，
 * -hevc 组交给寄存器库的也是这一份。每帧的码流缓冲只放这一帧的片段 NAL（三字节起始码、首尾相接，
 * 向量头的 Data 已按帧拆好），片表的 BSNALunitDataLocation 与 SliceBytesInBuffer 指它们。
 * 一帧交三类或四类缓冲：图像参数、量化矩阵（这一帧有缩放表时）、片控制、码流。
 *
 * 解码器与纹理按编码尺寸建（SPS 的 pic_width/height_in_luma_samples，向量头的 CodedWidth/Height），
 * CRC32 只取裁剪后的可见尺寸：先亮度 Height 行、再色度 Height/2 行，每行 Width 个样本（8 位 1 字节、
 * 10 位 2 字节）。暂存纹理与解码纹理同尺寸，映射之后色度平面从"纹理高度 × RowPitch"起。隐藏帧
 * （向量头 Display 为 0）只提交、不比输出。
 *
 * 判据与 SKIP/FAIL 的界线照 vdecprobe_d3d11.h：不带 -anyadapter（对本驱动）时对象建不出来或某一步
 * 被拒判 FAIL 并写 hr，解出但与期望不符判 FAIL；带 -anyadapter 时这两种都记 SKIP 并写原因。
 * 没有报 HEVC profile 时：-expect-hevc on 且对本驱动，四个 HEVC 项各判 FAIL；否则各记 SKIP。
 * 比对失败且给了 -save、不带 -anyadapter 时，把该帧按裁剪尺寸写成 .nv12 或 .p010。
 *
 * 本文件是 vdecprobe.c 的一部分：在 vdecprobe_d3d11.h 与 vdecprobe_d3d11_vp9.h 之后包含，直接用其中的
 * VpD3d11* 辅助函数、VpUnbuilt、VpOwnOnly、VpDecMismatch、VpCounters* 与 vdecprobe_dec.h 的
 * VpdCrcUpdate。不单独编译。程序不开窗口，屏幕上不绘制任何内容。
 */
#ifndef VDECPROBE_D3D11_HEVC_H
#define VDECPROBE_D3D11_HEVC_H

/* dec_hevc_separate 每帧一块单层纹理；三段最多 8 帧，留到 64。 */
#define VPD11H_FRAMES_MAX 64u
/* DecoderBeginFrame 回 E_PENDING（显卡还在用这块输出面）时重试的总时长 */
#define VPD11H_PENDING_MS 2000u

/* 一项的结果：每一项只有一个 TEST 行，段与帧的读数在 INFO 里。Broken 是探针自己的数据不成立
   （与 GPU 无关），Build 是对象建不出来或某一步被拒（Hr 记返回值），Mismatch 是解出但与期望不同。 */
typedef struct {
  int      Broken;
  char     BrokenWhy[320];
  int      Build;
  HRESULT  Hr;
  char     BuildWhy[320];
  int      Mismatch;
  uint32_t Frames;                    /* 比过输出的显示帧数 */
  uint32_t Submitted;                 /* 提交成功的帧数（dec_hevc_counters 用） */
} VPD11H_RUN;

/* 枚举解码 profile，记下 HEVC Main、Main10 与 VP9 profile 2 有没有报。-d3d11dec 不经 caps_profiles，
   这里自己枚举一次。 */
static void
Vpd11hGrabProfiles (VP_D3D11 *V)
{
  UINT count = V->videoDev->lpVtbl->GetVideoDecoderProfileCount (V->videoDev);
  UINT i;

  V->haveHevcMain = 0;
  V->haveHevcMain10 = 0;
  V->haveVp9p2 = 0;
  V->hevcMain = k_vpHevcMain;
  V->hevcMain10 = k_vpHevcMain10;
  V->vp9p2 = k_vpVP9Profile2;
  for (i = 0u; i < count; i++) {
    GUID g;

    memset (&g, 0, sizeof (g));
    if (V->videoDev->lpVtbl->GetVideoDecoderProfile (V->videoDev, i, &g) != S_OK) {
      continue;
    }
    if (IsEqualGUID (&g, &k_vpHevcMain) != 0) {
      V->hevcMain = g;
      V->haveHevcMain = 1;
    } else if (IsEqualGUID (&g, &k_vpHevcMain10) != 0) {
      V->hevcMain10 = g;
      V->haveHevcMain10 = 1;
    } else if (IsEqualGUID (&g, &k_vpVP9Profile2) != 0) {
      V->vp9p2 = g;
      V->haveVp9p2 = 1;
    }
  }
}

/* ---- -d3d11caps --------------------------------------------------------------------------------------------- */

/* 按 Profile 查 NV12、P010、YUY2 三次 CheckVideoDecoderFormat，逐条写 INFO。回 1 = 三次都回 S_OK 且与
   Want 相同；*Answered 加上回 S_OK 的次数。Want 为 NULL 时（profile 应不被运行时认识）只写读数，行尾写
   "want a failure hr" 与 OffWhy（为什么期望失败，如 "-expect-hevc off"）。Hr、Got 不为 NULL 时存下三次的
   返回值与 supported 读数（失败时记 -1）。 */
static int
Vpd11hCheckFormats (VP_D3D11 *V, const char *Name, const char *Label, const GUID *Profile, const int *Want,
                    const char *OffWhy, int *Answered, long *Hr, int *Got)
{
  static const DXGI_FORMAT Fmt[3] = { DXGI_FORMAT_NV12, DXGI_FORMAT_P010, DXGI_FORMAT_YUY2 };
  static const char *FmtName[3] = { "NV12", "P010", "YUY2" };
  int ok = 1;
  int i;

  for (i = 0; i < 3; ++i) {
    BOOL sup = FALSE;
    HRESULT hr = V->videoDev->lpVtbl->CheckVideoDecoderFormat (V->videoDev, Profile, Fmt[i], &sup);
    int got = (hr == S_OK) ? (sup ? 1 : 0) : -1;

    if (Want != NULL) {
      Info ("%s: %s %s CheckVideoDecoderFormat hr=0x%08lx supported=%d (want %d)", Name, Label, FmtName[i],
            (unsigned long)hr, got, Want[i]);
      if (got != Want[i]) {
        ok = 0;
      }
    } else {
      Info ("%s: %s %s CheckVideoDecoderFormat hr=0x%08lx supported=%d (want a failure hr: %s)", Name, Label,
            FmtName[i], (unsigned long)hr, got, OffWhy);
    }
    if (hr == S_OK) {
      (*Answered)++;
    }
    if (Hr != NULL) {
      Hr[i] = (long)hr;
    }
    if (Got != NULL) {
      Got[i] = got;
    }
  }
  return ok;
}

/* caps_format_hevc：-expect-hevc on 时 Main 只收 NV12、Main10 只收 P010；off 时六次都应回失败的 hr
   （与 caps_format 对 -expect-h264 off 的判法相同）。 */
static void
VpCapsFormatHevc (VP_D3D11 *V)
{
  static const int WantMain[3] = { 1, 0, 0 };
  static const int WantMain10[3] = { 0, 1, 0 };
  int answered = 0;
  int ok;

  if (V->expectHevc == 0) {
    (void)Vpd11hCheckFormats (V, "caps_format_hevc", "HEVC Main", &V->hevcMain, NULL, "-expect-hevc off", &answered,
                              NULL, NULL);
    (void)Vpd11hCheckFormats (V, "caps_format_hevc", "HEVC Main10", &V->hevcMain10, NULL, "-expect-hevc off",
                              &answered, NULL, NULL);
    if (answered != 0) {
      Test ("caps_format_hevc", 0, "CheckVideoDecoderFormat answered S_OK for a HEVC profile although -expect-hevc "
                                   "off expects the profiles to be unknown to the runtime (readings above)");
    } else {
      Test ("caps_format_hevc", 1, "");
    }
    return;
  }
  ok = Vpd11hCheckFormats (V, "caps_format_hevc", "HEVC Main", &V->hevcMain, WantMain, NULL, &answered, NULL, NULL);
  ok &= Vpd11hCheckFormats (V, "caps_format_hevc", "HEVC Main10", &V->hevcMain10, WantMain10, NULL, &answered, NULL,
                            NULL);
  if (ok == 0) {
    VpOwnOnly (V, "caps_format_hevc", "CheckVideoDecoderFormat disagrees with HEVC Main = NV12 only and HEVC Main10 "
                                      "= P010 only (readings above)");
    return;
  }
  Test ("caps_format_hevc", 1, "");
}

/* caps_format_vp9p2：VP9 profile 2 只收 P010。别家显卡没有报 profile 2 时记 SKIP。-expect-video off 时
   一个解码 profile 都不报，三次都应回失败的 hr（判定在 vdecprobe_judge.h 的 VpCapsVp9p2Ok）。 */
static void
VpCapsFormatVp9p2 (VP_D3D11 *V)
{
  static const int Want[3] = { 0, 1, 0 };
  int answered = 0;
  long hr[3] = { 0, 0, 0 };
  int got[3] = { 0, 0, 0 };

  if ((V->anyAdapter != 0) && (V->haveVp9p2 == 0)) {
    Skip ("caps_format_vp9p2", "no VP9 profile 2 decoder is reported on this GPU");
    return;
  }
  (void)Vpd11hCheckFormats (V, "caps_format_vp9p2", "VP9 profile 2", &V->vp9p2, (V->expectNoVideo != 0) ? NULL : Want,
                            "-expect-video off", &answered, hr, got);
  if (VpCapsVp9p2Ok (hr, got, V->expectNoVideo) == 0) {
    if (V->expectNoVideo != 0) {
      Test ("caps_format_vp9p2", 0, "CheckVideoDecoderFormat answered S_OK for VP9 profile 2 although -expect-video "
                                    "off expects the profile to be unknown to the runtime (readings above)");
      return;
    }
    VpOwnOnly (V, "caps_format_vp9p2", "CheckVideoDecoderFormat disagrees with VP9 profile 2 = P010 only "
                                       "(readings above)");
    return;
  }
  Test ("caps_format_vp9p2", 1, "");
}

/* 查一个 HEVC profile 的解码配置，逐条写 INFO。回 1 = 至少一项，且每一项 ConfigBitstreamRaw = 1、
   三个加密 GUID 为 DXVA_NoEncrypt。 */
static int
Vpd11hConfigOne (VP_D3D11 *V, const char *Label, const GUID *Profile, DXGI_FORMAT Format)
{
  D3D11_VIDEO_DECODER_DESC desc;
  UINT count = 0u;
  UINT i;
  int ok = 1;
  HRESULT hr;

  memset (&desc, 0, sizeof (desc));
  desc.Guid = *Profile;
  desc.SampleWidth = 1920u;
  desc.SampleHeight = 1080u;
  desc.OutputFormat = Format;
  hr = V->videoDev->lpVtbl->GetVideoDecoderConfigCount (V->videoDev, &desc, &count);
  Info ("caps_config_hevc: %s 1920x1080 GetVideoDecoderConfigCount hr=0x%08lx count=%u (want at least 1)", Label,
        (unsigned long)hr, (unsigned)count);
  if ((hr != S_OK) || (count == 0u)) {
    return 0;
  }
  for (i = 0u; i < count; ++i) {
    D3D11_VIDEO_DECODER_CONFIG cfg;
    int noEnc;

    memset (&cfg, 0, sizeof (cfg));
    hr = V->videoDev->lpVtbl->GetVideoDecoderConfig (V->videoDev, &desc, i, &cfg);
    noEnc = (IsEqualGUID (&cfg.guidConfigBitstreamEncryption, &k_vpNoEncrypt) != 0) &&
            (IsEqualGUID (&cfg.guidConfigMBcontrolEncryption, &k_vpNoEncrypt) != 0) &&
            (IsEqualGUID (&cfg.guidConfigResidDiffEncryption, &k_vpNoEncrypt) != 0);
    Info ("caps_config_hevc: %s config[%u] hr=0x%08lx ConfigBitstreamRaw=%u (want 1) encryption GUIDs all "
          "DXVA_NoEncrypt=%d (want 1)", Label, (unsigned)i, (unsigned long)hr, (unsigned)cfg.ConfigBitstreamRaw,
          noEnc);
    if ((hr != S_OK) || (cfg.ConfigBitstreamRaw != 1u) || (noEnc == 0)) {
      ok = 0;
    }
  }
  return ok;
}

/* caps_config_hevc：Main/NV12 与 Main10/P010 各查一次（-expect-hevc off 时没有 profile 可用，SKIP）。 */
static void
VpCapsConfigHevc (VP_D3D11 *V)
{
  int ok;

  if (V->expectHevc == 0) {
    Skip ("caps_config_hevc", "-expect-hevc off: no HEVC decoder profile available");
    return;
  }
  ok = Vpd11hConfigOne (V, "HEVC Main/NV12", &V->hevcMain, DXGI_FORMAT_NV12);
  ok &= Vpd11hConfigOne (V, "HEVC Main10/P010", &V->hevcMain10, DXGI_FORMAT_P010);
  if (ok == 0) {
    VpOwnOnly (V, "caps_config_hevc", "a HEVC profile has no config, or a config is not ConfigBitstreamRaw == 1 with "
                                      "DXVA_NoEncrypt (readings above)");
    return;
  }
  Test ("caps_config_hevc", 1, "");
}

/* ---- -d3d11dec ---------------------------------------------------------------------------------------------- */

/* 裁剪后的 CRC32：先亮度 Height 行、再色度 Height/2 行，每行 Width × Bps 字节；色度平面从
   TexHeight × RowPitch 起（暂存纹理按编码尺寸建，TexHeight 是它的高）。Bps 为 2 时就是 P010 的 16 位小端
   字节，与生成向量时对两块显卡解出的 P010 算的、-hevc 组把紧凑 10 位拆成 P010 再算的是同一口径。 */
static uint32_t
Vpd11hCrc (const uint8_t *P, UINT RowPitch, UINT Width, UINT Height, UINT TexHeight, UINT Bps)
{
  uint32_t Crc = 0xFFFFFFFFu;
  UINT     Row;

  for (Row = 0u; Row < Height; Row++) {
    Crc = VpdCrcUpdate (Crc, P + (size_t)Row * RowPitch, (size_t)Width * Bps);
  }
  for (Row = 0u; Row < (Height / 2u); Row++) {
    Crc = VpdCrcUpdate (Crc, P + ((size_t)TexHeight + Row) * RowPitch, (size_t)Width * Bps);
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* 把比对失败的一帧按裁剪尺寸写成文件（与 Vpd11hCrc 同一排法；8 位 .nv12、10 位 .p010）。 */
static void
Vpd11hSave (const char *Dir, const char *Name, UINT Frame, const uint8_t *P, UINT RowPitch, UINT Width, UINT Height,
            UINT TexHeight, UINT Bps)
{
  char  Path[520];
  FILE *F;
  UINT  Row;
  int   Ok = 1;

  (void)snprintf (Path, sizeof (Path), "%s\\%s-f%u.%s", Dir, Name, (unsigned)Frame, (Bps == 2u) ? "p010" : "nv12");
  F = fopen (Path, "wb");
  if (F == NULL) {
    Info ("%s: cannot open %s for the failed frame", Name, Path);
    return;
  }
  for (Row = 0u; (Ok != 0) && (Row < Height); Row++) {
    Ok = (fwrite (P + (size_t)Row * RowPitch, 1u, (size_t)Width * Bps, F) == (size_t)Width * Bps) ? 1 : 0;
  }
  for (Row = 0u; (Ok != 0) && (Row < (Height / 2u)); Row++) {
    Ok = (fwrite (P + ((size_t)TexHeight + Row) * RowPitch, 1u, (size_t)Width * Bps, F) == (size_t)Width * Bps) ? 1
                                                                                                                 : 0;
  }
  if (fclose (F) != 0) {
    Ok = 0;
  }
  Info ("%s: %s the failed frame to %s", Name, (Ok != 0) ? "saved" : "failed to write", Path);
}

/* 一帧交给 D3D11 解码器：图像参数、量化矩阵（有缩放表时）、片控制、码流。Ctbs 是这一帧的 CTB 数，
   写进片控制与码流两块的 NumMBsInBuffer（整帧一次交完）。DecoderBeginFrame 回 E_PENDING 时重试到
   VPD11H_PENDING_MS。回 1 = 每一步都成；0 = 某一步失败，*Why 写哪一步，*Hr 写返回值。 */
static int
Vpd11hSubmit (VP_D3D11 *V, ID3D11VideoDecoder *dec, ID3D11VideoDecoderOutputView *view, const VDVH_FRAME *F,
              UINT Ctbs, HRESULT *Hr, const char **Why)
{
  ID3D11VideoContext *vc = V->videoCtx;
  DXVA_PicParams_HEVC Pic;
  DXVA_Qmatrix_HEVC   Qm;
  D3D11_VIDEO_DECODER_BUFFER_DESC bd[4];
  D3D11_VIDEO_DECODER_BUFFER_TYPE type[4];
  const char *name[4];
  const char *why[4];
  const void *src[4];
  UINT        bytes[4];
  UINT        n = 0u;
  UINT        i;
  DWORD       t0;
  HRESULT     hr;

  /* 向量头按 sizeof 存结构的字节（结构含位域），这里原样重组 */
  memcpy (&Pic, F->PicParams, sizeof (Pic));
  type[n] = D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS;
  name[n] = "PICTURE_PARAMETERS";
  why[n] = "the picture-parameters decoder buffer is unavailable or too small (INFO above)";
  src[n] = &Pic;
  bytes[n] = (UINT)sizeof (Pic);
  n++;
  if (F->Qmatrix != NULL) {
    memcpy (&Qm, F->Qmatrix, sizeof (Qm));
    type[n] = D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX;
    name[n] = "INVERSE_QUANTIZATION_MATRIX";
    why[n] = "the inverse-quantization-matrix decoder buffer is unavailable or too small (INFO above)";
    src[n] = &Qm;
    bytes[n] = (UINT)sizeof (Qm);
    n++;
  }
  type[n] = D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL;
  name[n] = "SLICE_CONTROL";
  why[n] = "the slice-control decoder buffer is unavailable or too small for the slice count (INFO above)";
  src[n] = F->Slices;
  bytes[n] = (UINT)(F->SliceCount * sizeof (DXVA_Slice_HEVC_Short));
  n++;
  type[n] = D3D11_VIDEO_DECODER_BUFFER_BITSTREAM;
  name[n] = "BITSTREAM";
  why[n] = "the bitstream decoder buffer is unavailable or too small for the frame (INFO above)";
  src[n] = F->Data;
  bytes[n] = (UINT)F->Bytes;
  n++;

  *Why = NULL;
  t0 = GetTickCount ();
  for (;;) {
    hr = vc->lpVtbl->DecoderBeginFrame (vc, dec, view, 0u, NULL);
    if ((hr != E_PENDING) || ((GetTickCount () - t0) >= VPD11H_PENDING_MS)) {
      break;
    }
    Sleep (1u);
  }
  *Hr = hr;
  if (FAILED (hr)) {
    *Why = "DecoderBeginFrame failed";
    return 0;
  }
  memset (bd, 0, sizeof (bd));
  for (i = 0u; i < n; i++) {
    if (VpD3d11PutBuffer (vc, dec, type[i], name[i], src[i], bytes[i], Hr) == 0) {
      (void)vc->lpVtbl->DecoderEndFrame (vc, dec);
      *Why = why[i];
      return 0;
    }
    bd[i].BufferType = type[i];
    bd[i].DataOffset = 0u;
    bd[i].DataSize = bytes[i];
    if ((type[i] == D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL) || (type[i] == D3D11_VIDEO_DECODER_BUFFER_BITSTREAM)) {
      bd[i].NumMBsInBuffer = Ctbs;
    }
  }
  hr = vc->lpVtbl->SubmitDecoderBuffers (vc, dec, n, bd);
  *Hr = hr;
  if (FAILED (hr)) {
    Info ("decode: HEVC SubmitDecoderBuffers hr=0x%08lx with %u buffer(s): pic=%u%s slice=%u (%u slice(s)) "
          "bitstream=%u", (unsigned long)hr, (unsigned)n, (unsigned)bytes[0], (F->Qmatrix != NULL) ? " qm=yes" : "",
          (unsigned)bytes[n - 2u], (unsigned)F->SliceCount, (unsigned)bytes[n - 1u]);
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

/* 记一次"建不出来或被拒"：调用方随后把原因写进 Run->BuildWhy。 */
static void
Vpd11hBuildFail (VPD11H_RUN *Run, HRESULT Hr)
{
  Run->Build = 1;
  Run->Hr = Hr;
}

/* 跑一段的全部帧。Array 非 0 时解进一块 17 层数组的表面号那一层；为 0 时每帧一块单层纹理。
   8 位段用 Main/NV12，10 位段用 Main10/P010。结果累加进 Run。 */
static void
Vpd11hRunSegment (VP_D3D11 *V, const char *Item, const VDVH_SEGMENT *Seg, int Array, VPD11H_RUN *Run)
{
  const int    Ten = (Seg->BitDepth >= 10u) ? 1 : 0;
  const GUID  *Profile = (Ten != 0) ? &V->hevcMain10 : &V->hevcMain;
  const DXGI_FORMAT Fmt = (Ten != 0) ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
  const char  *FmtName = (Ten != 0) ? "P010" : "NV12";
  const UINT   Bps = (Ten != 0) ? 2u : 1u;
  const UINT   Cw = Seg->CodedWidth;
  const UINT   Ch = Seg->CodedHeight;
  const UINT   Ctb = 1u << Seg->CtbLog2;
  const UINT   Ctbs = ((Cw + Ctb - 1u) / Ctb) * ((Ch + Ctb - 1u) / Ctb);
  ID3D11VideoDecoder *dec = NULL;
  ID3D11Texture2D *tex = NULL;
  ID3D11Texture2D *staging = NULL;
  ID3D11VideoDecoderOutputView *views[HPHE_SURFACE_POOL];
  ID3D11VideoDecoderOutputView *fview[VPD11H_FRAMES_MAX];
  ID3D11Texture2D *ftex[VPD11H_FRAMES_MAX];
  HRESULT     hr = S_OK;
  const char *why = NULL;
  UINT        cfgRaw = 0u;
  uint32_t    F;
  uint32_t    SegFrames = 0u;
  int         SegMismatch = 0;
  UINT        i;

  memset (views, 0, sizeof (views));
  memset (fview, 0, sizeof (fview));
  memset (ftex, 0, sizeof (ftex));
  if (Seg->FrameCount > VPD11H_FRAMES_MAX) {
    Run->Broken = 1;
    snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy), "%s has %u frames, more than the %u this item holds",
              Seg->Name, (unsigned)Seg->FrameCount, (unsigned)VPD11H_FRAMES_MAX);
    return;
  }
  Info ("%s: %s: %s %ux%u (visible %ux%u), CTB %u, %u frame(s), output %s in %s", Item, Seg->Name,
        (Ten != 0) ? "HEVC Main10" : "HEVC Main", (unsigned)Cw, (unsigned)Ch, (unsigned)Seg->Width,
        (unsigned)Seg->Height, (unsigned)Ctb, (unsigned)Seg->FrameCount, FmtName,
        (Array != 0) ? "a 17-layer array (layer = surface index)" : "one single-layer texture per frame");

  dec = VpD3d11BuildDecoderFor (V, Profile, Fmt, Cw, Ch, 1u, "dec_hevc", "HEVC ", &hr, &cfgRaw);
  if (dec == NULL) {
    Vpd11hBuildFail (Run, hr);
    snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "the %s decoder for %ux%u could not be created "
              "(GetVideoDecoderConfig or CreateVideoDecoder)", (Ten != 0) ? "HEVC Main10/P010" : "HEVC Main/NV12",
              (unsigned)Cw, (unsigned)Ch);
    goto done;
  }
  staging = VpD3d11StagingOf (V, Fmt, Cw, Ch, &hr);
  if (staging == NULL) {
    Vpd11hBuildFail (Run, hr);
    snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "the %ux%u staging %s texture could not be created",
              (unsigned)Cw, (unsigned)Ch, FmtName);
    goto done;
  }
  if (Array != 0) {
    tex = VpD3d11DecTextureOf (V, Fmt, Cw, Ch, HPHE_SURFACE_POOL, 0, &hr);
    if (tex == NULL) {
      Vpd11hBuildFail (Run, hr);
      snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "the %u-layer %ux%u %s texture with D3D11_BIND_DECODER "
                "could not be created", (unsigned)HPHE_SURFACE_POOL, (unsigned)Cw, (unsigned)Ch, FmtName);
      goto done;
    }
    for (i = 0u; i < HPHE_SURFACE_POOL; i++) {
      views[i] = VpD3d11OutViewFor (V, Profile, tex, i, &hr);
      if (views[i] == NULL) {
        Vpd11hBuildFail (Run, hr);
        snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "the HEVC decoder output view on layer %u of %u (%ux%u %s) "
                  "could not be created", (unsigned)i, (unsigned)HPHE_SURFACE_POOL, (unsigned)Cw, (unsigned)Ch,
                  FmtName);
        goto done;
      }
    }
  }

  for (F = 0u; F < Seg->FrameCount; F++) {
    const VDVH_FRAME    *Vf = &Seg->Frames[F];
    DXVA_PicParams_HEVC  Pic;
    D3D11_MAPPED_SUBRESOURCE m;
    const uint8_t       *p;
    ID3D11Texture2D     *outTex;
    ID3D11VideoDecoderOutputView *outView;
    UINT                 Surface;
    UINT                 Layer;
    uint32_t             Crc;
    char                 Name[160];

    snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, (unsigned)F);
    memcpy (&Pic, Vf->PicParams, sizeof (Pic));
    Surface = (UINT)Pic.CurrPic.Index7Bits;
    if (Surface >= HPHE_SURFACE_POOL) {
      Run->Broken = 1;
      snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy), "%s: CurrPic.Index7Bits %u is outside the %u-surface pool",
                Name, (unsigned)Surface, (unsigned)HPHE_SURFACE_POOL);
      goto done;
    }
    if (Array != 0) {
      outTex = tex;
      outView = views[Surface];
      Layer = Surface;
    } else {
      ftex[F] = VpD3d11DecTextureOf (V, Fmt, Cw, Ch, 1u, 0, &hr);
      if (ftex[F] == NULL) {
        Vpd11hBuildFail (Run, hr);
        snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "%s: a single-layer %ux%u %s texture with "
                  "D3D11_BIND_DECODER could not be created", Name, (unsigned)Cw, (unsigned)Ch, FmtName);
        goto done;
      }
      fview[F] = VpD3d11OutViewFor (V, Profile, ftex[F], 0u, &hr);
      if (fview[F] == NULL) {
        Vpd11hBuildFail (Run, hr);
        snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "%s: the HEVC decoder output view on a single-layer %s "
                  "texture could not be created", Name, FmtName);
        goto done;
      }
      outTex = ftex[F];
      outView = fview[F];
      Layer = 0u;
    }
    if (Vpd11hSubmit (V, dec, outView, Vf, Ctbs, &hr, &why) == 0) {
      Vpd11hBuildFail (Run, hr);
      snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "%s: %s (cfg raw=%u)", Name, why, (unsigned)cfgRaw);
      goto done;
    }
    Run->Submitted++;
    if (Vf->Display == 0u) {
      Info ("%s: hidden frame submitted to surface %u (layer %u); output not compared", Name, (unsigned)Surface,
            (unsigned)Layer);
      continue;
    }
    p = VpD3d11CopyMapRead (V, outTex, Layer, staging, &m, &hr);
    if (p == NULL) {
      Vpd11hBuildFail (Run, hr);
      snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "%s: the decoded layer could not be copied to the staging "
                "texture and mapped", Name);
      goto done;
    }
    Crc = Vpd11hCrc (p, (UINT)m.RowPitch, Seg->Width, Seg->Height, Ch, Bps);
    Run->Frames++;
    SegFrames++;
    Info ("%s: %s frame %u (surface %u, layer %u, POC %d) crc 0x%08X expected 0x%08X (raw=%u)", Name,
          (Array != 0) ? "array" : "separate", (unsigned)F, (unsigned)Surface, (unsigned)Layer, (int)Vf->Poc,
          (unsigned)Crc, (unsigned)Vf->Crc32, (unsigned)cfgRaw);
    if (Crc != Vf->Crc32) {
      SegMismatch = 1;
      Run->Mismatch = 1;
      if ((V->SaveDir != NULL) && (V->SaveDir[0] != '\0') && (V->anyAdapter == 0)) {
        Vpd11hSave (V->SaveDir, Seg->Name, F, p, (UINT)m.RowPitch, Seg->Width, Seg->Height, Ch, Bps);
      }
    }
    V->context->lpVtbl->Unmap (V->context, (ID3D11Resource *)staging, 0u);
  }

done:
  if (Run->Broken != 0) {
    Info ("%s: %s: %u display frame(s) compared; the vector could not be run to its end", Item, Seg->Name,
          (unsigned)SegFrames);
  } else if (Run->Build != 0) {
    Info ("%s: %s: %u display frame(s) compared; the decoder, its textures or a submission failed", Item, Seg->Name,
          (unsigned)SegFrames);
  } else {
    Info ("%s: %s: %u display frame(s) compared, %s", Item, Seg->Name, (unsigned)SegFrames,
          (SegMismatch != 0) ? "output differs from the vector" : "all match the vector");
  }
  if (staging != NULL) { staging->lpVtbl->Release (staging); }
  for (i = 0u; i < HPHE_SURFACE_POOL; i++) {
    if (views[i] != NULL) { views[i]->lpVtbl->Release (views[i]); }
  }
  for (F = 0u; F < VPD11H_FRAMES_MAX; F++) {
    if (fview[F] != NULL) { fview[F]->lpVtbl->Release (fview[F]); }
    if (ftex[F] != NULL) { ftex[F]->lpVtbl->Release (ftex[F]); }
  }
  if (tex != NULL) { tex->lpVtbl->Release (tex); }
  if (dec != NULL) { dec->lpVtbl->Release (dec); }
}

/* 这一项要的 HEVC profile 没有报：-expect-hevc on 且对本驱动判 FAIL，否则记 SKIP。 */
static void
Vpd11hNoProfile (const VP_D3D11 *V, const char *Name, const char *Which)
{
  char Why[240];

  if ((V->anyAdapter == 0) && (V->expectHevc != 0)) {
    snprintf (Why, sizeof (Why), "no %s decode profile is reported, so no decoder can be built (the HEVC switch "
              "VideoDecodeHevc is off or the driver does not report it; with the switch off pass -expect-hevc off)",
              Which);
    Test (Name, 0, Why);
  } else {
    snprintf (Why, sizeof (Why), "no %s decode profile is reported on this GPU: no decoder can be built", Which);
    Skip (Name, Why);
  }
}

/* 收成一行 TEST：探针数据不成立 > 建不出来或被拒 > 解出但与期望不符。 */
static void
Vpd11hVerdict (const VP_D3D11 *V, const char *Name, const VPD11H_RUN *Run)
{
  Info ("%s: %u display frame(s) compared, %u frame(s) submitted", Name, (unsigned)Run->Frames,
        (unsigned)Run->Submitted);
  if (Run->Broken != 0) {
    Test (Name, 0, Run->BrokenWhy);
  } else if (Run->Build != 0) {
    VpUnbuilt (V, Name, Run->Hr, Run->BuildWhy);
  } else if (Run->Mismatch != 0) {
    VpDecMismatch (V, Name);
  } else if (Run->Frames == 0u) {
    Test (Name, 0, "no display frame was compared (the vector header has no segment of this kind)");
  } else {
    Test (Name, 1, "");
  }
}

/* 跑一个 HEVC 解码项：位深为 BitDepth 的各段，Array 选输出纹理的建法。 */
static void
Vpd11hItem (VP_D3D11 *V, const char *Name, uint32_t BitDepth, int Array)
{
  VPD11H_RUN Run;
  uint32_t   S;
  int        Have = (BitDepth >= 10u) ? V->haveHevcMain10 : V->haveHevcMain;

  if (Have == 0) {
    Vpd11hNoProfile (V, Name, (BitDepth >= 10u) ? "HEVC Main10" : "HEVC Main");
    return;
  }
  memset (&Run, 0, sizeof (Run));
  for (S = 0u; S < VDVH_SEGMENT_COUNT; S++) {
    const VDVH_SEGMENT *Seg = &k_vdvh_segments[S];

    if (Seg->BitDepth != BitDepth) {
      continue;
    }
    Vpd11hRunSegment (V, Name, Seg, Array, &Run);
    if ((Run.Broken != 0) || (Run.Build != 0)) {
      break;
    }
  }
  Vpd11hVerdict (V, Name, &Run);
}

/* dec_hevc_counters：第一段 8 位按数组方式解完，前后各读一次 0xE08：Done 的增加量等于提交的帧数，
   Fail 与 Timeout 不变。输出照样比对，不符只写 INFO（这一项判的是作业计数）。 */
static void
VpDecHevcCounters (APP *A, VP_D3D11 *V)
{
  const char         *Name = "dec_hevc_counters";
  const VDVH_SEGMENT *Seg = NULL;
  VPD11H_RUN          Run;
  rkgpu_video_state   before;
  rkgpu_video_state   after;
  uint32_t            S;

  if (VpCountersRead (A, V, Name, "before the submissions", &before) == 0) {
    return;
  }
  if (V->haveHevcMain == 0) {
    Vpd11hNoProfile (V, Name, "HEVC Main");
    return;
  }
  for (S = 0u; (S < VDVH_SEGMENT_COUNT) && (Seg == NULL); S++) {
    if (k_vdvh_segments[S].BitDepth == 8u) {
      Seg = &k_vdvh_segments[S];
    }
  }
  if (Seg == NULL) {
    Test (Name, 0, "the vector header has no 8-bit HEVC segment");
    return;
  }
  memset (&Run, 0, sizeof (Run));
  Vpd11hRunSegment (V, Name, Seg, 1, &Run);
  if (Run.Broken != 0) {
    Test (Name, 0, Run.BrokenWhy);
    return;
  }
  if (Run.Build != 0) {
    VpUnbuilt (V, Name, Run.Hr, Run.BuildWhy);
    return;
  }
  if (Run.Mismatch != 0) {
    Info ("%s: the output differs from the vector (see dec_hevc_array); this item judges the job counters only", Name);
  }
  V->context->lpVtbl->Flush (V->context);
  VpCountersWait (A, &before, Run.Submitted);
  if (VpCountersRead (A, V, Name, "after the submissions", &after) != 0) {
    uint32_t doneDelta = after.Done - before.Done;

    Info ("%s: luid=%s Done %u->%u (delta %u, submitted frames %u), Fail %u->%u, Timeout %u->%u, last=0x%08X", Name,
          LuidStr (A->Luid), (unsigned)before.Done, (unsigned)after.Done, (unsigned)doneDelta,
          (unsigned)Run.Submitted, (unsigned)before.Fail, (unsigned)after.Fail, (unsigned)before.Timeout,
          (unsigned)after.Timeout, (unsigned)after.Last);
    Test (Name, ((doneDelta == Run.Submitted) && (after.Fail == before.Fail) && (after.Timeout == before.Timeout)) ? 1
                                                                                                                   : 0,
          "the 0xE08 counters do not match: Done must rise by the submitted frame count, Fail and Timeout must stay "
          "(readings above)");
  }
}

/* dec_vp9p2_build 的尺寸。不取 profile 2 向量的 160x90：电脑上的 NVIDIA 显卡对 VP9 有最小尺寸，160x90 与
   66x66 都建不出解码器；取常见尺寸，这一项本身才能在别家显卡上核对。本驱动的尺寸界 64～8192 × 64～4352
   包含它。 */
#define VPD11H_VP9P2_W 1280u
#define VPD11H_VP9P2_H 720u

/* dec_vp9p2_build：建 P010 输出的 VP9 profile 2 解码器（ConfigBitstreamRaw = 1）、一块 VPP9_MAX_SURFACES 层的
   P010 解码纹理与每层一个输出视图，全部建成即通过，随即拆毁。 */
static void
VpDecVp9p2Build (VP_D3D11 *V)
{
  const char            *Name = "dec_vp9p2_build";
  const UINT             W = VPD11H_VP9P2_W;
  const UINT             H = VPD11H_VP9P2_H;
  ID3D11VideoDecoder    *dec = NULL;
  ID3D11Texture2D       *tex = NULL;
  ID3D11VideoDecoderOutputView *views[VPP9_MAX_SURFACES];
  HRESULT                hr = S_OK;
  UINT                   cfgRaw = 0u;
  char                   What[240];
  UINT                   i;

  memset (views, 0, sizeof (views));
  What[0] = '\0';
  if (V->haveVp9p2 == 0) {
    if (V->anyAdapter == 0) {
      Test (Name, 0, "no VP9 profile 2 decode profile is reported (this driver reports it with no switch)");
    } else {
      Skip (Name, "no VP9 profile 2 decoder is reported on this GPU: no decoder can be built");
    }
    return;
  }
  dec = VpD3d11BuildDecoderFor (V, &V->vp9p2, DXGI_FORMAT_P010, W, H, 1u, Name, "VP9 profile 2 ", &hr, &cfgRaw);
  if (dec == NULL) {
    snprintf (What, sizeof (What), "the VP9 profile 2 decoder with P010 output for %ux%u could not be created "
              "(GetVideoDecoderConfig or CreateVideoDecoder)", (unsigned)W, (unsigned)H);
    goto done;
  }
  tex = VpD3d11DecTextureOf (V, DXGI_FORMAT_P010, W, H, VPP9_MAX_SURFACES, 0, &hr);
  if (tex == NULL) {
    snprintf (What, sizeof (What), "the %u-layer %ux%u P010 texture with D3D11_BIND_DECODER could not be created",
              (unsigned)VPP9_MAX_SURFACES, (unsigned)W, (unsigned)H);
    goto done;
  }
  for (i = 0u; i < VPP9_MAX_SURFACES; i++) {
    views[i] = VpD3d11OutViewFor (V, &V->vp9p2, tex, i, &hr);
    if (views[i] == NULL) {
      snprintf (What, sizeof (What), "the VP9 profile 2 decoder output view on layer %u of %u (%ux%u P010) could not "
                "be created", (unsigned)i, (unsigned)VPP9_MAX_SURFACES, (unsigned)W, (unsigned)H);
      goto done;
    }
  }
  Info ("%s: %ux%u: VP9 profile 2 decoder (cfg raw=%u), %u-layer P010 texture and %u output view(s) built; "
        "releasing them", Name, (unsigned)W, (unsigned)H, (unsigned)cfgRaw, (unsigned)VPP9_MAX_SURFACES,
        (unsigned)VPP9_MAX_SURFACES);

done:
  for (i = 0u; i < VPP9_MAX_SURFACES; i++) {
    if (views[i] != NULL) { views[i]->lpVtbl->Release (views[i]); }
  }
  if (tex != NULL) { tex->lpVtbl->Release (tex); }
  if (dec != NULL) { dec->lpVtbl->Release (dec); }
  if (What[0] != '\0') {
    VpUnbuilt (V, Name, hr, What);
  } else if (cfgRaw != 1u) {
    VpOwnOnly (V, Name, "the VP9 profile 2 decoder was built, but with no ConfigBitstreamRaw == 1 configuration "
                        "(INFO above)");
  } else {
    Test (Name, 1, "");
  }
}

/* -d3d11dec 的 HEVC 四项与 dec_vp9p2_build，按这个次序。 */
static void
VpDecHevcItems (APP *A, VP_D3D11 *V)
{
  Vpd11hGrabProfiles (V);
  Info ("dec_hevc: HEVC Main reported=%d, HEVC Main10 reported=%d, VP9 profile 2 reported=%d (-expect-hevc %s)",
        V->haveHevcMain, V->haveHevcMain10, V->haveVp9p2, (V->expectHevc != 0) ? "on" : "off");
  Vpd11hItem (V, "dec_hevc_array", 8u, 1);
  Vpd11hItem (V, "dec_hevc_separate", 8u, 0);
  Vpd11hItem (V, "dec_hevc_main10", 10u, 1);
  VpDecHevcCounters (A, V);
  VpDecVp9p2Build (V);
}

#endif /* VDECPROBE_D3D11_HEVC_H */
