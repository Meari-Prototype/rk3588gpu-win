/*
 * vdecprobe_d3d11_conf.h：一致性码流经 D3D11 视频解码接口的后端（-via d3d11）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 帧循环在 vdecprobe_confrun.h：建段、逐帧准备 DXVA 结构、输出过程、裁剪与 MD5 都在那里。本头只做后端：
 * 按子段建解码器、纹理数组、每层一个输出视图与一块暂存纹理（Open），把一帧的缓冲交给解码器（Submit），
 * 把一层复制进暂存纹理并映射交回（View），段末拆掉全部对象（Close）；另有 -via d3d11 的入口
 * VpRunViaD3d11，选适配器、写 INFO 行、调 VcrRunFile、写 CONF 行。
 *
 * 前半是纯逻辑（profile 与 GUID、输出格式与 DXGI_FORMAT 的映射，ConfigBitstreamRaw 的选取），不引用 D3D 头：
 * vdecprobe_test_conf_priv.h 定义 VDECPROBE_D3D11_CONF_PURE 后单独包含它做单测。后半要 vdecprobe_d3d11.h 的
 * VP_D3D11 与辅助函数、vdecprobe_kmt.h 的 Info 与 Test，vdecprobe.c 在 vdecprobe_d3d11*.h 之后包含本头。
 *
 * 设计见 docs/video/testing/conformance/design.md 的"后端与共用的帧循环"：
 *   - 解码器按子段建一次：profile 没报出、输出格式不收、配置数为 0、没有所要 ConfigBitstreamRaw 的配置、
 *     CreateVideoDecoder 回 E_INVALIDARG 记 unsupported，不退回别的配置（H.264 的片控制结构随配置而变）；
 *   - 一帧的码流大于 GetDecoderBuffer 给的码流缓冲容量记 unsupported；其余调用失败记 error，原因写调用名与 hr；
 *   - DecoderBeginFrame 回 E_PENDING 时重试到 2,000 ms，重试次数写进段末的 INFO；
 *   - 读回的色度起点是 pData + RowPitch × 纹理高（暂存纹理的映射布局）。
 */

#ifndef VDECPROBE_D3D11_CONF_H
#define VDECPROBE_D3D11_CONF_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---- 纯逻辑：映射与选取 ------------------------------------------------------------------------------------------ */

/* 与 Windows 的 GUID 同布局的本地结构（纯逻辑区不引用 D3D 头）。 */
typedef struct {
  uint32_t Data1;
  uint16_t Data2;
  uint16_t Data3;
  uint8_t  Data4[8];
} VCD_GUID;

/* 一个解码 profile 的 GUID 与它对应的帧循环 profile（VCR_DXVA_*）。H.264 有两个：本驱动报的 H264_VLD_NOFGT
   与现有 D3D11 各组同样认作 H.264 的另一个值（VpIsH264Profile），任一命中都按 H.264 用。 */
typedef struct {
  uint32_t    Dxva;
  VCD_GUID    Guid;
  const char *Name;
} VCD_PROFILE_GUID;

static const VCD_PROFILE_GUID k_vcdProfiles[] = {
  { VCR_DXVA_H264, { 0x1b81be68u, 0xa0c7u, 0x11d3u, { 0xb9u, 0x84u, 0x00u, 0xc0u, 0x4fu, 0x2eu, 0x73u, 0xc5u } },
    "H264_VLD_NOFGT" },
  { VCR_DXVA_H264, { 0x1b81be93u, 0xa0c7u, 0x4b84u, { 0x9eu, 0xd3u, 0xa3u, 0x74u, 0xc7u, 0xf6u, 0xe1u, 0xf1u } },
    "H.264 (full)" },
  { VCR_DXVA_HEVC_MAIN, { 0x5b11d51bu, 0x2f4cu, 0x4452u, { 0xbcu, 0xc3u, 0x09u, 0xf2u, 0xa1u, 0x16u, 0x0cu, 0xc0u } },
    "HEVC_VLD_MAIN" },
  { VCR_DXVA_HEVC_MAIN10, { 0x107af0e0u, 0xef1au, 0x4d19u, { 0xabu, 0xa8u, 0x67u, 0xa1u, 0x63u, 0x07u, 0x3du, 0x13u } },
    "HEVC_VLD_MAIN10" },
  { VCR_DXVA_VP9_P0, { 0x463707f8u, 0xa1d0u, 0x4585u, { 0x87u, 0x6du, 0x83u, 0xaau, 0x6du, 0x60u, 0xb8u, 0x9eu } },
    "VP9_VLD_PROFILE0" },
  { VCR_DXVA_VP9_P2_10, { 0xa4c749efu, 0x6ecfu, 0x48aau, { 0x84u, 0x48u, 0x50u, 0xa7u, 0xa1u, 0x16u, 0x5fu, 0xf7u } },
    "VP9_VLD_10BIT_PROFILE2" },
  { VCR_DXVA_AV1_P0, { 0xb8be4ccbu, 0xcf53u, 0x46bau, { 0x8du, 0x59u, 0xd6u, 0xb8u, 0xa6u, 0xdau, 0x5du, 0x2au } },
    "AV1_VLD_PROFILE0" },
};

#define VCD_PROFILE_COUNT ((uint32_t)(sizeof (k_vcdProfiles) / sizeof (k_vcdProfiles[0])))

/* DXGI_FORMAT 的两个取值（纯逻辑区不引用 dxgiformat.h）：DXGI_FORMAT_NV12 与 DXGI_FORMAT_P010。0 是
   DXGI_FORMAT_UNKNOWN。 */
#define VCD_DXGI_UNKNOWN 0u
#define VCD_DXGI_NV12    103u
#define VCD_DXGI_P010    104u

/* 没有对应的输出格式。 */
#define VCD_NO_FORMAT 0xFFFFFFFFu

static inline int
VcdGuidEqual (const VCD_GUID *A, const VCD_GUID *B)
{
  return (A->Data1 == B->Data1) && (A->Data2 == B->Data2) && (A->Data3 == B->Data3) &&
         (memcmp (A->Data4, B->Data4, sizeof (A->Data4)) == 0);
}

/* 枚举到的一个 GUID 是哪个帧循环 profile；不认识（含全零）回 VCR_DXVA_NONE。 */
static inline uint32_t
VcdDxvaOfGuid (const VCD_GUID *G)
{
  uint32_t I;

  for (I = 0u; I < VCD_PROFILE_COUNT; I++) {
    if (VcdGuidEqual (G, &k_vcdProfiles[I].Guid) != 0) {
      return k_vcdProfiles[I].Dxva;
    }
  }
  return VCR_DXVA_NONE;
}

/* 帧循环的输出格式到 DXGI_FORMAT；不认识回 DXGI_FORMAT_UNKNOWN（0）。 */
static inline uint32_t
VcdDxgiFormat (uint32_t Format)
{
  if (Format == VCR_FMT_NV12) {
    return VCD_DXGI_NV12;
  }
  if (Format == VCR_FMT_P010) {
    return VCD_DXGI_P010;
  }
  return VCD_DXGI_UNKNOWN;
}

/* DXGI_FORMAT 到帧循环的输出格式；NV12、P010 以外（含 DXGI_FORMAT_UNKNOWN）回 VCD_NO_FORMAT。 */
static inline uint32_t
VcdFormatOfDxgi (uint32_t Dxgi)
{
  if (Dxgi == VCD_DXGI_NV12) {
    return VCR_FMT_NV12;
  }
  if (Dxgi == VCD_DXGI_P010) {
    return VCR_FMT_P010;
  }
  return VCD_NO_FORMAT;
}

/* 要的 ConfigBitstreamRaw：H.264 取 2（短片格式，帧循环交的是 DXVA_Slice_H264_Short），其余取 1；
   VCR_DXVA_NONE 回 0（没有可要的配置）。 */
static inline uint32_t
VcdWantRaw (uint32_t Dxva)
{
  if (Dxva == VCR_DXVA_H264) {
    return 2u;
  }
  if ((Dxva == VCR_DXVA_HEVC_MAIN) || (Dxva == VCR_DXVA_HEVC_MAIN10) || (Dxva == VCR_DXVA_VP9_P0) ||
      (Dxva == VCR_DXVA_VP9_P2_10) || (Dxva == VCR_DXVA_AV1_P0)) {
    return 1u;
  }
  return 0u;
}

/* 在 Count 个配置的 ConfigBitstreamRaw 里取第一个等于 WantRaw 的序号；没有（或 WantRaw 为 0）回 -1。
   不退回第 0 项：H.264 的片控制缓冲的结构随这个值而变，取错的配置交出去的结构不符。 */
static inline int
VcdPickConfig (const uint32_t *Raw, uint32_t Count, uint32_t WantRaw)
{
  uint32_t I;

  if (WantRaw == 0u) {
    return -1;
  }
  for (I = 0u; I < Count; I++) {
    if (Raw[I] == WantRaw) {
      return (int)I;
    }
  }
  return -1;
}

/* 把 Count 个 ConfigBitstreamRaw 写成 "1, 2" 的样子（原因串用）；一个都没有写 "none"。 */
static inline void
VcdRawList (const uint32_t *Raw, uint32_t Count, char *Out, size_t Cap)
{
  size_t   Used = 0u;
  uint32_t I;

  if (Cap == 0u) {
    return;
  }
  Out[0] = '\0';
  if (Count == 0u) {
    snprintf (Out, Cap, "none");
    return;
  }
  for (I = 0u; (I < Count) && (Used + 1u < Cap); I++) {
    int N = snprintf (Out + Used, Cap - Used, "%s%u", (I == 0u) ? "" : ", ", (unsigned)Raw[I]);

    if (N < 0) {
      break;
    }
    Used += (size_t)N;
  }
}

#ifndef VDECPROBE_D3D11_CONF_PURE

/* ---- 后端 -------------------------------------------------------------------------------------------------------- */

#define VCD_PENDING_MS  2000u /* DecoderBeginFrame 回 E_PENDING 时重试的上限 */
#define VCD_MAX_CONFIGS 16u   /* 一个解码描述最多看几个配置 */

/* 一个子段的解码对象。 */
typedef struct {
  int                           Open;
  uint32_t                      Codec;
  uint32_t                      Format; /* VCR_FMT_* */
  uint32_t                      Width;  /* 解码器与纹理的宽高 */
  uint32_t                      Height;
  uint32_t                      Layers;
  ID3D11VideoDecoder           *Dec;
  ID3D11Texture2D              *Tex;
  ID3D11VideoDecoderOutputView *View[VCR_MAX_SURFACES];
  ID3D11Texture2D              *Staging;
} VCD_SUB;

/* 后端的上下文：设备与各子段的对象，正在映射的暂存纹理。 */
typedef struct {
  VP_D3D11        *V;
  const char      *Name;     /* 段名（INFO 行用） */
  VCD_SUB          Subs[VCR_MAX_SUBS];
  ID3D11Texture2D *Mapped;   /* 正在映射的暂存纹理；下一次 View 或 Close 之前取消映射 */
  uint32_t         Pending;  /* DecoderBeginFrame 回 E_PENDING 的累计次数 */
} VCD_CTX;

/* VCD_GUID 与 GUID 同布局，按字节互转。 */
typedef char VCD_GUID_SIZE_CHECK[(sizeof (VCD_GUID) == sizeof (GUID)) ? 1 : -1];

static void
VcdUnmap (VCD_CTX *C)
{
  if (C->Mapped != NULL) {
    C->V->context->lpVtbl->Unmap (C->V->context, (ID3D11Resource *)C->Mapped, 0u);
    C->Mapped = NULL;
  }
}

/* 在适配器枚举的解码 profile 里找 Dxva 对应的一个（H.264 取第一个命中的，照 VpD3d11GrabH264）。 */
static int
VcdFindProfile (VP_D3D11 *V, uint32_t Dxva, GUID *Out, uint32_t *Count)
{
  UINT N = V->videoDev->lpVtbl->GetVideoDecoderProfileCount (V->videoDev);
  UINT I;

  *Count = (uint32_t)N;
  for (I = 0u; I < N; I++) {
    GUID     G;
    VCD_GUID L;

    memset (&G, 0, sizeof (G));
    if (V->videoDev->lpVtbl->GetVideoDecoderProfile (V->videoDev, I, &G) != S_OK) {
      continue;
    }
    memcpy (&L, &G, sizeof (L));
    if (VcdDxvaOfGuid (&L) == Dxva) {
      *Out = G;
      return 1;
    }
  }
  return 0;
}

static uint32_t
VcdOpen (void *Ctx, const VCR_SUB *S, char *Why, size_t Cap)
{
  VCD_CTX                    *C = (VCD_CTX *)Ctx;
  VP_D3D11                   *V = C->V;
  VCD_SUB                    *D;
  GUID                        Guid;
  DXGI_FORMAT                 Fmt;
  D3D11_VIDEO_DECODER_DESC    Desc;
  D3D11_VIDEO_DECODER_CONFIG  Cfg[VCD_MAX_CONFIGS];
  uint32_t                    Raw[VCD_MAX_CONFIGS];
  uint32_t                    Profiles = 0u;
  uint32_t                    Want = VcdWantRaw (S->Profile.Dxva);
  const char                 *Prof = VcrDxvaName (S->Profile.Dxva);
  const char                 *FmtName = VcrFormatName (S->Profile.Format);
  char                        List[96];
  UINT                        Count = 0u;
  UINT                        I;
  BOOL                        Supported = FALSE;
  HRESULT                     Hr;
  int                         Pick;

  if ((S->Sub >= VCR_MAX_SUBS) || (S->Surfaces == 0u) || (S->Surfaces > VCR_MAX_SURFACES)) {
    snprintf (Why, Cap, "sub-segment %u with %u surface(s) is outside the backend tables (%u sub-segments, %u layers)",
              (unsigned)S->Sub, (unsigned)S->Surfaces, (unsigned)VCR_MAX_SUBS, (unsigned)VCR_MAX_SURFACES);
    return VCF_ERROR;
  }
  D = &C->Subs[S->Sub];
  if (D->Open != 0) {
    snprintf (Why, Cap, "sub-segment %u is opened twice", (unsigned)S->Sub);
    return VCF_ERROR;
  }
  if (VcdFindProfile (V, S->Profile.Dxva, &Guid, &Profiles) == 0) {
    snprintf (Why, Cap, "the adapter does not report the %s decode profile (%u profile(s) enumerated)", Prof,
              (unsigned)Profiles);
    return VCF_UNSUPPORTED;
  }
  Fmt = (DXGI_FORMAT)VcdDxgiFormat (S->Profile.Format);
  Hr = V->videoDev->lpVtbl->CheckVideoDecoderFormat (V->videoDev, &Guid, Fmt, &Supported);
  if (FAILED (Hr) || (Supported == FALSE)) {
    snprintf (Why, Cap, "%s does not take %s output (CheckVideoDecoderFormat hr=0x%08lx supported=%d)", Prof, FmtName,
              (unsigned long)Hr, (int)Supported);
    return VCF_UNSUPPORTED;
  }
  memset (&Desc, 0, sizeof (Desc));
  Desc.Guid = Guid;
  Desc.SampleWidth = S->Width;
  Desc.SampleHeight = S->Height;
  Desc.OutputFormat = Fmt;
  Hr = V->videoDev->lpVtbl->GetVideoDecoderConfigCount (V->videoDev, &Desc, &Count);
  if (FAILED (Hr) || (Count == 0u)) {
    snprintf (Why, Cap, "%s %s %ux%u has no decoder configuration (GetVideoDecoderConfigCount hr=0x%08lx count=%u)",
              Prof, FmtName, (unsigned)S->Width, (unsigned)S->Height, (unsigned long)Hr, (unsigned)Count);
    return VCF_UNSUPPORTED;
  }
  if (Count > VCD_MAX_CONFIGS) {
    Count = VCD_MAX_CONFIGS;
  }
  memset (Cfg, 0, sizeof (Cfg));
  for (I = 0u; I < Count; I++) {
    Hr = V->videoDev->lpVtbl->GetVideoDecoderConfig (V->videoDev, &Desc, I, &Cfg[I]);
    if (FAILED (Hr)) {
      snprintf (Why, Cap, "GetVideoDecoderConfig(%s %s %ux%u, %u) returned 0x%08lx", Prof, FmtName,
                (unsigned)S->Width, (unsigned)S->Height, (unsigned)I, (unsigned long)Hr);
      return VCF_ERROR;
    }
    Raw[I] = (uint32_t)Cfg[I].ConfigBitstreamRaw;
  }
  Pick = VcdPickConfig (Raw, (uint32_t)Count, Want);
  if (Pick < 0) {
    VcdRawList (Raw, (uint32_t)Count, List, sizeof (List));
    snprintf (Why, Cap, "%s %s %ux%u has no configuration with ConfigBitstreamRaw=%u (offered: %s)", Prof, FmtName,
              (unsigned)S->Width, (unsigned)S->Height, (unsigned)Want, List);
    return VCF_UNSUPPORTED;
  }
  Hr = V->videoDev->lpVtbl->CreateVideoDecoder (V->videoDev, &Desc, &Cfg[Pick], &D->Dec);
  if (FAILED (Hr) || (D->Dec == NULL)) {
    D->Dec = NULL;
    snprintf (Why, Cap, "CreateVideoDecoder(%s %s %ux%u, ConfigBitstreamRaw=%u) returned 0x%08lx", Prof, FmtName,
              (unsigned)S->Width, (unsigned)S->Height, (unsigned)Want, (unsigned long)Hr);
    return (Hr == E_INVALIDARG) ? VCF_UNSUPPORTED : VCF_ERROR;
  }
  D->Open = 1;
  D->Codec = S->Codec;
  D->Format = S->Profile.Format;
  D->Width = S->Width;
  D->Height = S->Height;
  D->Layers = S->Surfaces;
  D->Tex = VpD3d11DecTextureOf (V, Fmt, S->Width, S->Height, S->Surfaces, 0, &Hr);
  if (D->Tex == NULL) {
    snprintf (Why, Cap, "CreateTexture2D(%s %ux%u, %u layer(s), BIND_DECODER) returned 0x%08lx", FmtName,
              (unsigned)S->Width, (unsigned)S->Height, (unsigned)S->Surfaces, (unsigned long)Hr);
    return VCF_ERROR;
  }
  for (I = 0u; I < S->Surfaces; I++) {
    D->View[I] = VpD3d11OutViewFor (V, &Guid, D->Tex, I, &Hr);
    if (D->View[I] == NULL) {
      snprintf (Why, Cap, "CreateVideoDecoderOutputView(%s, layer %u) returned 0x%08lx", Prof, (unsigned)I,
                (unsigned long)Hr);
      return VCF_ERROR;
    }
  }
  D->Staging = VpD3d11StagingOf (V, Fmt, S->Width, S->Height, &Hr);
  if (D->Staging == NULL) {
    snprintf (Why, Cap, "CreateTexture2D(staging %s %ux%u) returned 0x%08lx", FmtName, (unsigned)S->Width,
              (unsigned)S->Height, (unsigned long)Hr);
    return VCF_ERROR;
  }
  Info ("%s: sub %u frames %u-%u: %s %s decoder %ux%u texture %ux%ux%u raw=%u specific=0x%x", C->Name,
        (unsigned)S->Sub, (unsigned)S->FirstDecode, (unsigned)S->LastDecode, Prof, FmtName, (unsigned)S->Width,
        (unsigned)S->Height, (unsigned)S->Width, (unsigned)S->Height, (unsigned)S->Surfaces,
        (unsigned)Cfg[Pick].ConfigBitstreamRaw, (unsigned)Cfg[Pick].ConfigDecoderSpecific);
  return VCF_PASS;
}

/* 取一块解码缓冲、写入 Bytes 字节、交还。容量不够时码流缓冲记 unsupported，其余记 error。 */
static uint32_t
VcdPut (ID3D11VideoContext *Vc, ID3D11VideoDecoder *Dec, D3D11_VIDEO_DECODER_BUFFER_TYPE Type, const char *TypeName,
        const void *Src, uint32_t Bytes, uint32_t *Used, char *Why, size_t Cap)
{
  void   *Buf = NULL;
  UINT    Size = 0u;
  HRESULT Hr;

  Hr = Vc->lpVtbl->GetDecoderBuffer (Vc, Dec, Type, &Size, &Buf);
  if (FAILED (Hr) || (Buf == NULL)) {
    snprintf (Why, Cap, "GetDecoderBuffer(%s) returned 0x%08lx", TypeName, (unsigned long)Hr);
    return VCF_ERROR;
  }
  if (Size < Bytes) {
    (void)Vc->lpVtbl->ReleaseDecoderBuffer (Vc, Dec, Type);
    if (Type == D3D11_VIDEO_DECODER_BUFFER_BITSTREAM) {
      snprintf (Why, Cap, "the bitstream buffer holds %u bytes and the frame has %u", (unsigned)Size,
                (unsigned)Bytes);
      return VCF_UNSUPPORTED;
    }
    snprintf (Why, Cap, "the %s buffer holds %u bytes and the frame needs %u", TypeName, (unsigned)Size,
              (unsigned)Bytes);
    return VCF_ERROR;
  }
  if (Bytes > 0u) {
    memcpy (Buf, Src, Bytes);
  }
  *Used = Bytes;
  Hr = Vc->lpVtbl->ReleaseDecoderBuffer (Vc, Dec, Type);
  if (FAILED (Hr)) {
    snprintf (Why, Cap, "ReleaseDecoderBuffer(%s) returned 0x%08lx", TypeName, (unsigned long)Hr);
    return VCF_ERROR;
  }
  return VCF_PASS;
}

static uint32_t
VcdSubmit (void *Ctx, const VCR_SUBMIT *S, char *Why, size_t Cap)
{
  VCD_CTX                        *C = (VCD_CTX *)Ctx;
  ID3D11VideoContext             *Vc = C->V->videoCtx;
  VCD_SUB                        *D;
  D3D11_VIDEO_DECODER_BUFFER_DESC Bd[4];
  D3D11_VIDEO_DECODER_BUFFER_TYPE Type[4];
  const char                     *Name[4];
  const void                     *Src[4];
  uint32_t                        Bytes[4];
  uint32_t                        N = 0u;
  uint32_t                        I;
  uint32_t                        Rc;
  uint32_t                        Retries = 0u;
  DWORD                           T0;
  HRESULT                         Hr;

  if ((S->Sub >= VCR_MAX_SUBS) || (C->Subs[S->Sub].Open == 0) || (S->Surface >= C->Subs[S->Sub].Layers)) {
    snprintf (Why, Cap, "surface %u of sub-segment %u has no output view", (unsigned)S->Surface, (unsigned)S->Sub);
    return VCF_ERROR;
  }
  D = &C->Subs[S->Sub];
  VcdUnmap (C);

  Type[N] = D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS;
  Name[N] = "PICTURE_PARAMETERS";
  Src[N] = S->Pic;
  Bytes[N] = S->PicBytes;
  N++;
  if ((S->Qm != NULL) && (S->QmBytes > 0u)) {
    Type[N] = D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX;
    Name[N] = "INVERSE_QUANTIZATION_MATRIX";
    Src[N] = S->Qm;
    Bytes[N] = S->QmBytes;
    N++;
  }
  Type[N] = D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL;
  Name[N] = "SLICE_CONTROL";
  Src[N] = S->Slices;
  Bytes[N] = S->SliceBytes;
  N++;
  Type[N] = D3D11_VIDEO_DECODER_BUFFER_BITSTREAM;
  Name[N] = "BITSTREAM";
  Src[N] = S->Data;
  Bytes[N] = S->DataBytes;
  N++;

  T0 = GetTickCount ();
  for (;;) {
    Hr = Vc->lpVtbl->DecoderBeginFrame (Vc, D->Dec, D->View[S->Surface], 0u, NULL);
    if ((Hr != E_PENDING) || ((GetTickCount () - T0) >= VCD_PENDING_MS)) {
      break;
    }
    Retries++;
    Sleep (1u);
  }
  C->Pending += Retries;
  if (FAILED (Hr)) {
    snprintf (Why, Cap, "DecoderBeginFrame returned 0x%08lx (after %u E_PENDING retries)", (unsigned long)Hr,
              (unsigned)Retries);
    return VCF_ERROR;
  }
  memset (Bd, 0, sizeof (Bd));
  for (I = 0u; I < N; I++) {
    Rc = VcdPut (Vc, D->Dec, Type[I], Name[I], Src[I], Bytes[I], &Bytes[I], Why, Cap);
    if (Rc != VCF_PASS) {
      (void)Vc->lpVtbl->DecoderEndFrame (Vc, D->Dec);
      return Rc;
    }
    Bd[I].BufferType = Type[I];
    Bd[I].DataOffset = 0u;
    Bd[I].DataSize = Bytes[I];
    /* 片控制与码流两块带这一帧的宏块数或 CTB 数（整帧一次交完）；VP9、AV1 为 0 */
    if ((Type[I] == D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL) || (Type[I] == D3D11_VIDEO_DECODER_BUFFER_BITSTREAM)) {
      Bd[I].NumMBsInBuffer = S->MbCount;
    }
  }
  Hr = Vc->lpVtbl->SubmitDecoderBuffers (Vc, D->Dec, N, Bd);
  if (FAILED (Hr)) {
    (void)Vc->lpVtbl->DecoderEndFrame (Vc, D->Dec);
    snprintf (Why, Cap, "SubmitDecoderBuffers returned 0x%08lx (%u buffer(s): picture %u, slice %u, bitstream %u "
              "bytes)", (unsigned long)Hr, (unsigned)N, (unsigned)S->PicBytes, (unsigned)S->SliceBytes,
              (unsigned)S->DataBytes);
    return VCF_ERROR;
  }
  Hr = Vc->lpVtbl->DecoderEndFrame (Vc, D->Dec);
  if (FAILED (Hr)) {
    snprintf (Why, Cap, "DecoderEndFrame returned 0x%08lx", (unsigned long)Hr);
    return VCF_ERROR;
  }
  return VCF_PASS;
}

static uint32_t
VcdView (void *Ctx, uint32_t Sub, uint32_t Surface, uint32_t Decode, VDC_FRAME *F, char *Why, size_t Cap)
{
  VCD_CTX                 *C = (VCD_CTX *)Ctx;
  VCD_SUB                 *D;
  D3D11_MAPPED_SUBRESOURCE Map;
  const uint8_t           *P;
  HRESULT                  Hr = S_OK;

  (void)Decode;
  VcdUnmap (C);
  if ((Sub >= VCR_MAX_SUBS) || (C->Subs[Sub].Open == 0) || (Surface >= C->Subs[Sub].Layers)) {
    snprintf (Why, Cap, "surface %u of sub-segment %u has no texture layer", (unsigned)Surface, (unsigned)Sub);
    return VCF_ERROR;
  }
  D = &C->Subs[Sub];
  memset (&Map, 0, sizeof (Map));
  P = VpD3d11CopyMapRead (C->V, D->Tex, Surface, D->Staging, &Map, &Hr);
  if (P == NULL) {
    snprintf (Why, Cap, "Map(staging copy of layer %u) returned 0x%08lx", (unsigned)Surface, (unsigned long)Hr);
    return VCF_ERROR;
  }
  C->Mapped = D->Staging;
  F->Luma = P;
  F->Chroma = P + (size_t)Map.RowPitch * D->Height;
  F->Stride = (uint32_t)Map.RowPitch;
  F->Width = D->Width;
  F->Height = D->Height;
  F->Layout = (D->Format == VCR_FMT_P010) ? VDC_LAYOUT_P010 : VDC_LAYOUT_NV12;
  return VCF_PASS;
}

static void
VcdClose (void *Ctx)
{
  VCD_CTX *C = (VCD_CTX *)Ctx;
  uint32_t K;
  uint32_t I;

  VcdUnmap (C);
  for (K = 0u; K < VCR_MAX_SUBS; K++) {
    VCD_SUB *D = &C->Subs[K];

    for (I = 0u; I < VCR_MAX_SURFACES; I++) {
      if (D->View[I] != NULL) {
        D->View[I]->lpVtbl->Release (D->View[I]);
      }
    }
    if (D->Staging != NULL) {
      D->Staging->lpVtbl->Release (D->Staging);
    }
    if (D->Tex != NULL) {
      D->Tex->lpVtbl->Release (D->Tex);
    }
    if (D->Dec != NULL) {
      D->Dec->lpVtbl->Release (D->Dec);
    }
    memset (D, 0, sizeof (*D));
  }
}

static void
VcdLine (void *Ctx, uint32_t Kind, const char *Name, const char *Text)
{
  (void)Ctx;
  if (Kind == VCR_LINE_INFO) {
    Info ("%s: %s", Name, Text);
  } else if (Kind == VCR_LINE_PASS) {
    Test (Name, 1, "");
  } else if (Kind == VCR_LINE_SKIP) {
    printf ("TEST %s SKIP  %s\n", Name, Text);
  } else {
    Test (Name, 0, Text);
  }
}

/* 设备所在适配器的说明、LUID 与厂商号：VpD3d11Open 记下了适配器时直接读，-anyadapter 不带 -Luid（系统缺省
   硬件适配器）时经设备的 IDXGIDevice 取。 */
static int
VcdAdapterDesc (VP_D3D11 *V, DXGI_ADAPTER_DESC *Desc)
{
  IDXGIDevice  *Dev = NULL;
  IDXGIAdapter *Ad = NULL;
  HRESULT       Hr;

  memset (Desc, 0, sizeof (*Desc));
  if (V->adapter != NULL) {
    return (V->adapter->lpVtbl->GetDesc (V->adapter, Desc) == S_OK) ? 1 : 0;
  }
  Hr = V->device->lpVtbl->QueryInterface (V->device, &IID_IDXGIDevice, (void **)&Dev);
  if (FAILED (Hr) || (Dev == NULL)) {
    return 0;
  }
  Hr = Dev->lpVtbl->GetAdapter (Dev, &Ad);
  Dev->lpVtbl->Release (Dev);
  if (FAILED (Hr) || (Ad == NULL)) {
    return 0;
  }
  Hr = Ad->lpVtbl->GetDesc (Ad, Desc);
  Ad->lpVtbl->Release (Ad);
  return (Hr == S_OK) ? 1 : 0;
}

/*
 * -via d3d11：一段码流经 D3D11 视频解码接口解码，写一行 CONF。Expect 由调用方在找适配器之前读好（与直通方式
 * 同一次序与原因）。AnyAdapter 为 0 时只用本驱动的适配器，找不到时这一段记 error，原因写"给 -anyadapter 可用
 * 别的显卡"；-anyadapter 带 -Luid 时 g_vpAnyLuid 已由调用方写好。
 */
static void
VpRunViaD3d11 (APP *A, uint32_t Codec, const VDC_EXPECT *Expect, int AnyAdapter)
{
  VP_D3D11          V;
  VCD_CTX          *C;
  VCR_BACKEND       B;
  VCR_ARGS          Args;
  VCR_OUT          *Out;
  DXGI_ADAPTER_DESC Desc;
  const char       *OpenWhy = NULL;
  char              Name[128];
  char              Reason[640];
  char              AdName[160];
  VCF_CONF          Conf;

  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  memset (&V, 0, sizeof (V));
  V.anyAdapter = AnyAdapter;
  if (VpD3d11Open (&V, "-via d3d11", &OpenWhy) == 0) {
    if (AnyAdapter == 0) {
      snprintf (Reason, sizeof (Reason), "%s among the enumerated adapters (adapter[n] lines above); give "
                "-anyadapter to decode on another GPU", (OpenWhy != NULL) ? OpenWhy : "no adapter");
    } else {
      snprintf (Reason, sizeof (Reason), "%s", (OpenWhy != NULL) ? OpenWhy : "no adapter / device");
    }
    memset (&Conf, 0, sizeof (Conf));
    Conf.Name = Name;
    Conf.Codec = Codec;
    Conf.Result = VCF_ERROR;
    Conf.FirstBad = VCF_NO_INDEX;
    Conf.Reason = Reason;
    VcfWriteConf (&Conf);
    VpD3d11Close (&V);
    return;
  }
  if (VcdAdapterDesc (&V, &Desc) != 0) {
    VpWDescToUtf8 (Desc.Description, AdName, sizeof (AdName));
    Info ("%s: via d3d11 adapter \"%s\" luid=0x%08x:0x%08x this-driver=%d", Name, AdName,
          (unsigned)Desc.AdapterLuid.HighPart, (unsigned)Desc.AdapterLuid.LowPart,
          (Desc.VendorId == ADPICK_RK3588_VENDOR_ID) ? 1 : 0);
  } else {
    Info ("%s: via d3d11 adapter \"?\" luid=? this-driver=%d (the adapter description could not be read)", Name,
          (AnyAdapter == 0) ? 1 : 0);
  }

  C = (VCD_CTX *)calloc (1u, sizeof (VCD_CTX));
  Out = (VCR_OUT *)calloc (1u, sizeof (VCR_OUT));
  if ((C == NULL) || (Out == NULL)) {
    snprintf (Reason, sizeof (Reason), "out of memory for %u bytes of backend state",
              (unsigned)(sizeof (VCD_CTX) + sizeof (VCR_OUT)));
    snprintf (AdName, sizeof (AdName), "%s-init", Name);
    Test (AdName, 0, Reason);
    memset (&Conf, 0, sizeof (Conf));
    Conf.Name = Name;
    Conf.Codec = Codec;
    Conf.Result = VCF_ERROR;
    Conf.FirstBad = VCF_NO_INDEX;
    Conf.Reason = Reason;
    VcfWriteConf (&Conf);
    free (C);
    free (Out);
    VpD3d11Close (&V);
    return;
  }
  C->V = &V;
  C->Name = Name;
  memset (&B, 0, sizeof (B));
  B.Ctx = C;
  B.Open = VcdOpen;
  B.Submit = VcdSubmit;
  B.View = VcdView;
  B.Close = VcdClose;
  B.Line = VcdLine;
  memset (&Args, 0, sizeof (Args));
  Args.Codec = Codec;
  Args.Path = A->Av1File;
  Args.Obu = A->Av1Obu;
  Args.SaveDir = (A->SaveDir[0] != '\0') ? A->SaveDir : NULL;
  (void)VcrRunFile (&Args, Expect, &B, Out);
  if (C->Pending > 0u) {
    Info ("%s: DecoderBeginFrame answered E_PENDING %u time(s); each was retried after 1 ms", Name,
          (unsigned)C->Pending);
  }
  VcfWriteConf (&Out->Conf);
  VcdClose (C);
  free (C);
  free (Out);
  VpD3d11Close (&V);
}

#endif /* VDECPROBE_D3D11_CONF_PURE */

#endif /* VDECPROBE_D3D11_CONF_H */
