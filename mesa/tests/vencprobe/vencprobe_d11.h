/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_d11.h：用 D3D11 的视频解码接口在一块显卡上解 HEVC 码流。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 用途：-verify 与 -selftest 的 HEVC 部分。系统里没有 HEVC 解码器的 MFT（选型见 design.md），本文件把整段
 * Annex B 码流交给显卡的 HEVC Main 解码器，解出裁剪后的 NV12（亮度平面之后接色度平面），交给调用方算 MD5、
 * PSNR 与 CRC32。
 *
 * 每帧的 DXVA 结构由解码探针的纯逻辑（vdecprobe_hevc.h）推出：按 Annex B 拆 NAL、取第一段 SPS 与 PPS、按片头
 * 的 first_slice_segment_in_pic_flag 分帧、推 POC（本程序编出的码流只有 I 与 P，解码顺序即显示顺序）、按 DPB
 * 推参考集、填 DXVA_PicParams_HEVC（CurrPic.Index7Bits 是这一帧的输出表面号）、核对、有缩放表时填
 * DXVA_Qmatrix_HEVC、把这一帧的片段 NAL 压成这一帧的码流缓冲，解完把参考帧记进 DPB。
 *
 * 一帧交四类缓冲：图像参数、量化矩阵（有缩放表时）、片控制、码流。片控制的 NumMBsInBuffer 是这一帧的 CTB 数，
 * 其余三类为 0。DecoderBeginFrame 回 E_PENDING（显卡还在用这块输出面）时按 VPD11_PENDING_MS 的时限重试，
 * 超过时限即判失败并写帧号与返回值。
 *
 * 输出的排法与 vdecprobe_d3d11_hevc.h 的解码输出、vencprobe_mf.h 的 MF 输出同一口径：按 SPS 的编码尺寸
 * （pic_width_in_luma_samples × pic_height_in_luma_samples）建解码纹理，只取裁剪之后的部分——先亮度的高度行、
 * 再高度一半的色度行（Cb、Cr 交织），每行宽度的字节。暂存纹理与解码纹理同尺寸，映射之后色度平面从
 * "纹理高度 × RowPitch"起（H.265 第 7.4.3.2.1 节的裁剪窗只裁可见样点，纹理本身仍是编码尺寸）。
 *
 * 三种结果：
 *   VPD11_OK           解完，帧在 Seg 里；
 *   VPD11_UNSUPPORTED  这一块适配器建不出 HEVC Main/NV12 解码器，或建不出这个尺寸的解码器（打不开视频设备、
 *                      格式不支持、CreateVideoDecoder 被拒、纹理建不出来）：调用方记 SKIP 并写出适配器名、
 *                      阶段与返回值，这一段在这一块适配器上不算失败；
 *   VPD11_FAILED       码流不成立或解码中途失败：调用方记 FAIL，原因里带帧号、阶段与 HRESULT 或 HPHE_ERR 的
 *                      字段与取值。
 *
 * 限制：一帧的表面号从 17 个的池里分配，DPB 只加不减，因此一段的帧数不超过 16（本程序最大的 HEVC 段 10 帧、
 * 解码探针的两段 8 位向量各 8 帧都在内）。超过时参考集推出报 surface pool 或 DPB.Count，按 FAIL 写字段。
 *
 * 本文件只包含 vdecprobe_hevc.h（纯逻辑）与系统的 D3D11/dxva 头，不含解码探针的 vdecprobe_d3d11*.h：那几个文件
 * 是 vdecprobe.c 的一部分，依赖它的 APP 与辅助函数。D3D11 设备由调用方给出（-verify 用每块硬件适配器已经建好的
 * 设备，-selftest 同），本文件只建视频设备与解码器，不建 D3D11 设备、不开窗口、不绘制、不读注册表。MD5 由调用方
 * 算（本文件只交回平面指针），本头因此不依赖探针的 MD5 实现。程序输出的字符串用英文。
 *
 * 本文件是 vencprobe.c 的一部分：在 windows.h、initguid.h 与 vencprobe_core.h 之后被包含，不单独编译。
 */
#ifndef VENCPROBE_D11_H
#define VENCPROBE_D11_H

#include <d3d11.h>
#include <dxva.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../vdecprobe/vdecprobe_hevc.h"  /* 纯逻辑：参数集、片头、POC、参考集、DPB 与三种 DXVA 结构的填写 */

/* 一段最多解出的帧数，与 vencprobe_mf.h 的 VPMF_MAX_FRAMES 相同：调用方按同一上限带帧。 */
#define VPD11_MAX_FRAMES 64u
/* 一段的 NAL 数上界，与生成解码向量的 vdecvecgen 同一取值。 */
#define VPD11_MAX_NALS  4096u
/* 表面池上限，与 HpheSurfaceAlloc 的池相同：16 个参考加当前帧。 */
#define VPD11_SURFACES  HPHE_SURFACE_POOL
/* DecoderBeginFrame 回 E_PENDING 时最多重试的时长（每次间隔 2 毫秒）。 */
#define VPD11_PENDING_MS 2000u

/* 结果：见文件头。 */
enum {
  VPD11_OK          = 0,
  VPD11_UNSUPPORTED = 1,
  VPD11_FAILED      = 2
};

/* DXVA_NoEncrypt 在 uuid.lib 里；这里按 dxva.h 的值写出，程序不多链 dxva2.lib（与 vdecvecgen 同一做法）。 */
static const GUID k_vpd11NoEncrypt = {
  0x1b81beD0, 0xa0c7, 0x11d3, { 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 }
};

/* 一帧裁剪后的 NV12。Luma 是 Width × Height、Chroma 是 Width × Height/2，都以行距 Width 连续存放（色度是 Cb、Cr
   交替的半分辨率行）。与 vencprobe_mf.h 的 VPMF_FRAME 同形：两种格式的 PSNR 与 MD5 比对共用一份代码。
   Md5Hex 由调用方填（本头不算 MD5），32 个小写十六进制字符加结尾 0。 */
typedef struct {
  uint8_t *Luma;
  uint8_t *Chroma;
  char     Md5Hex[33];
} VPD11_FRAME;

typedef struct {
  uint32_t    Width;                  /* 裁剪后的可见宽度 */
  uint32_t    Height;                 /* 裁剪后的可见高度 */
  uint32_t    Count;
  VPD11_FRAME Frame[VPD11_MAX_FRAMES];
} VPD11_SEGMENT;

/* 一块适配器上的视频设备与它的输出格式。Dev 与 Ctx 由调用方持有，本文件只借用、不释放。 */
typedef struct {
  ID3D11Device        *Dev;
  ID3D11DeviceContext *Ctx;
  ID3D11VideoDevice   *Video;
  ID3D11VideoContext  *VideoCtx;
  GUID                 Profile;
  DXGI_FORMAT          Format;
} VPD11;

/* 一段的解码器、17 块输出纹理与一块暂存纹理。只在一次 Vpd11DecodeHevc 里活着。 */
typedef struct {
  ID3D11VideoDecoder           *Decoder;
  ID3D11Texture2D              *Texture[VPD11_SURFACES];
  ID3D11VideoDecoderOutputView *View[VPD11_SURFACES];
  ID3D11Texture2D              *Stage;
  uint32_t                      CodedWidth;
  uint32_t                      CodedHeight;
} VPD11_SESSION;

static void
Vpd11SessionClose (VPD11_SESSION *S)
{
  uint32_t I;

  for (I = 0u; I < VPD11_SURFACES; I++) {
    if (S->View[I] != NULL) {
      S->View[I]->lpVtbl->Release (S->View[I]);
    }
    if (S->Texture[I] != NULL) {
      S->Texture[I]->lpVtbl->Release (S->Texture[I]);
    }
  }
  if (S->Stage != NULL) {
    S->Stage->lpVtbl->Release (S->Stage);
  }
  if (S->Decoder != NULL) {
    S->Decoder->lpVtbl->Release (S->Decoder);
  }
  memset (S, 0, sizeof (*S));
}

/* 按编码尺寸建 HEVC Main/NV12 解码器与 17 块带 D3D11_BIND_DECODER 的输出纹理（每块一个输出视图），另建一块同尺寸
   的暂存纹理。建不出来是"这一块适配器解不了这个尺寸"，返回 VPD11_UNSUPPORTED 并写阶段与返回值。 */
static int
Vpd11SessionOpen (VPD11 *D, VPD11_SESSION *S, uint32_t CodedWidth, uint32_t CodedHeight, char *Why,
                  size_t Cap)
{
  D3D11_VIDEO_DECODER_DESC  Desc;
  D3D11_VIDEO_DECODER_CONFIG Config;
  D3D11_TEXTURE2D_DESC      TexDesc;
  HRESULT                   Hr;
  UINT32                    I;

  memset (S, 0, sizeof (*S));
  S->CodedWidth  = CodedWidth;
  S->CodedHeight = CodedHeight;
  memset (&Desc, 0, sizeof (Desc));
  Desc.Guid         = D->Profile;
  Desc.SampleWidth  = CodedWidth;
  Desc.SampleHeight = CodedHeight;
  Desc.OutputFormat = D->Format;
  memset (&Config, 0, sizeof (Config));
  /* 三个加密 GUID 写 DXVA_NoEncrypt、ConfigBitstreamRaw = 1：片控制按 DXVA_Slice_HEVC_Short 交 */
  Config.guidConfigBitstreamEncryption = k_vpd11NoEncrypt;
  Config.guidConfigMBcontrolEncryption = k_vpd11NoEncrypt;
  Config.guidConfigResidDiffEncryption = k_vpd11NoEncrypt;
  Config.ConfigBitstreamRaw            = 1u;
  Hr = D->Video->lpVtbl->CreateVideoDecoder (D->Video, &Desc, &Config, &S->Decoder);
  if (FAILED (Hr)) {
    snprintf (Why, Cap, "CreateVideoDecoder(HEVC Main, NV12, %ux%u) failed hr=0x%08lX", (unsigned)CodedWidth,
              (unsigned)CodedHeight, (unsigned long)Hr);
    Vpd11SessionClose (S);
    return VPD11_UNSUPPORTED;
  }
  for (I = 0u; I < VPD11_SURFACES; I++) {
    D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC ViewDesc;

    memset (&TexDesc, 0, sizeof (TexDesc));
    TexDesc.Width              = CodedWidth;
    TexDesc.Height             = CodedHeight;
    TexDesc.MipLevels          = 1u;
    TexDesc.ArraySize          = 1u;
    TexDesc.Format             = D->Format;
    TexDesc.SampleDesc.Count   = 1u;
    TexDesc.Usage              = D3D11_USAGE_DEFAULT;
    TexDesc.BindFlags          = D3D11_BIND_DECODER;
    Hr = D->Dev->lpVtbl->CreateTexture2D (D->Dev, &TexDesc, NULL, &S->Texture[I]);
    if (FAILED (Hr)) {
      snprintf (Why, Cap, "decoder texture %u of %u (%ux%u) failed hr=0x%08lX", (unsigned)I,
                (unsigned)VPD11_SURFACES, (unsigned)CodedWidth, (unsigned)CodedHeight, (unsigned long)Hr);
      Vpd11SessionClose (S);
      return VPD11_UNSUPPORTED;
    }
    memset (&ViewDesc, 0, sizeof (ViewDesc));
    ViewDesc.DecodeProfile        = D->Profile;
    ViewDesc.ViewDimension        = D3D11_VDOV_DIMENSION_TEXTURE2D;
    ViewDesc.Texture2D.ArraySlice = 0u;
    Hr = D->Video->lpVtbl->CreateVideoDecoderOutputView (D->Video, (ID3D11Resource *)S->Texture[I], &ViewDesc,
                                                        &S->View[I]);
    if (FAILED (Hr)) {
      snprintf (Why, Cap, "decoder output view %u of %u failed hr=0x%08lX", (unsigned)I, (unsigned)VPD11_SURFACES,
                (unsigned long)Hr);
      Vpd11SessionClose (S);
      return VPD11_UNSUPPORTED;
    }
  }
  memset (&TexDesc, 0, sizeof (TexDesc));
  TexDesc.Width            = CodedWidth;
  TexDesc.Height           = CodedHeight;
  TexDesc.MipLevels        = 1u;
  TexDesc.ArraySize        = 1u;
  TexDesc.Format           = D->Format;
  TexDesc.SampleDesc.Count = 1u;
  TexDesc.Usage            = D3D11_USAGE_STAGING;
  TexDesc.CPUAccessFlags   = D3D11_CPU_ACCESS_READ;
  Hr = D->Dev->lpVtbl->CreateTexture2D (D->Dev, &TexDesc, NULL, &S->Stage);
  if (FAILED (Hr)) {
    snprintf (Why, Cap, "staging texture (%ux%u) failed hr=0x%08lX", (unsigned)CodedWidth, (unsigned)CodedHeight,
              (unsigned long)Hr);
    Vpd11SessionClose (S);
    return VPD11_UNSUPPORTED;
  }
  return VPD11_OK;
}

/* 打一块解码缓冲：GetDecoderBuffer 给出的地址写好后 ReleaseDecoderBuffer。Buffer 的 DataSize 与
   NumMBsInBuffer 按调用方给的填。 */
static int
Vpd11CommitBuffer (VPD11 *D, VPD11_SESSION *S, D3D11_VIDEO_DECODER_BUFFER_TYPE Type, const void *Data,
                   uint32_t Bytes, uint32_t NumMbs, D3D11_VIDEO_DECODER_BUFFER_DESC *Buffer, char *Why,
                   size_t Cap)
{
  uint32_t Size = 0u;
  void    *Ptr  = NULL;
  HRESULT  Hr;

  Hr = D->VideoCtx->lpVtbl->GetDecoderBuffer (D->VideoCtx, S->Decoder, Type, &Size, &Ptr);
  if (FAILED (Hr) || (Ptr == NULL) || (Size < Bytes)) {
    snprintf (Why, Cap, "GetDecoderBuffer(type %u) failed hr=0x%08lX: %u byte(s) given, %u needed", (unsigned)Type,
              (unsigned long)Hr, (unsigned)Size, (unsigned)Bytes);
    return 0;
  }
  memcpy (Ptr, Data, Bytes);
  (void)D->VideoCtx->lpVtbl->ReleaseDecoderBuffer (D->VideoCtx, S->Decoder, Type);
  memset (Buffer, 0, sizeof (*Buffer));
  Buffer->BufferType     = Type;
  Buffer->DataSize       = Bytes;
  Buffer->NumMBsInBuffer = NumMbs;
  return 1;
}

/* 解一帧：DecoderBeginFrame（E_PENDING 重试）→ 四类缓冲 → SubmitDecoderBuffers → DecoderEndFrame → 拷进暂存纹理
   → 映射后取裁剪后的亮度与色度。CtbCount 是这一帧的 CTB 数，写进片控制的 NumMBsInBuffer。Frame 里的两个平面由
   本函数分配，失败时已分配的部分由调用方经 Vpd11FreeSegment 释放。 */
static int
Vpd11DecodeOne (VPD11 *D, VPD11_SESSION *S, uint32_t Surface, const DXVA_PicParams_HEVC *Params,
                const DXVA_Qmatrix_HEVC *Qmatrix, const DXVA_Slice_HEVC_Short *Slices, uint32_t SliceCount,
                uint32_t CtbCount, const uint8_t *Data, size_t Bytes, uint32_t Width, uint32_t Height,
                uint32_t Index, VPD11_FRAME *Frame, char *Why, size_t Cap)
{
  D3D11_VIDEO_DECODER_BUFFER_DESC Buffers[4];
  uint32_t                        BufferCount = 0u;
  D3D11_MAPPED_SUBRESOURCE        Map;
  HRESULT                         Hr;
  uint32_t                        Tries;
  uint32_t                        Rows;
  const uint8_t                  *Base;
  char                            Tmp[192];

  for (Tries = 0u;; Tries++) {
    Hr = D->VideoCtx->lpVtbl->DecoderBeginFrame (D->VideoCtx, S->Decoder, S->View[Surface], 0u, NULL);
    if (Hr != E_PENDING) {
      break;
    }
    if (Tries >= (VPD11_PENDING_MS / 2u)) {
      break;
    }
    Sleep (2u);
  }
  if (Hr == E_PENDING) {
    snprintf (Why, Cap, "frame %u: DecoderBeginFrame on surface %u still returns E_PENDING after %u ms",
              (unsigned)Index, (unsigned)Surface, (unsigned)VPD11_PENDING_MS);
    return VPD11_FAILED;
  }
  if (FAILED (Hr)) {
    snprintf (Why, Cap, "frame %u: DecoderBeginFrame on surface %u failed hr=0x%08lX", (unsigned)Index,
              (unsigned)Surface, (unsigned long)Hr);
    return VPD11_FAILED;
  }
  if (Vpd11CommitBuffer (D, S, D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, Params, (uint32_t)sizeof (*Params), 0u,
                         &Buffers[BufferCount], Why, Cap) == 0) {
    /* 原文（类型、HRESULT 与字节数）留在 Tmp 里，阶段名拼在它前面：两者都要在 FAIL 行里看到 */
    snprintf (Tmp, sizeof (Tmp), "%s", Why);
    snprintf (Why, Cap, "frame %u: the picture parameters were not committed: %s", (unsigned)Index, Tmp);
    return VPD11_FAILED;
  }
  BufferCount++;
  if (Qmatrix != NULL) {
    if (Vpd11CommitBuffer (D, S, D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX, Qmatrix,
                           (uint32_t)sizeof (*Qmatrix), 0u, &Buffers[BufferCount], Why, Cap) == 0) {
      snprintf (Tmp, sizeof (Tmp), "%s", Why);
      snprintf (Why, Cap, "frame %u: the quantization matrix was not committed: %s", (unsigned)Index, Tmp);
      return VPD11_FAILED;
    }
    BufferCount++;
  }
  /* 片控制的 NumMBsInBuffer 是这一帧的 CTB 数（H.265 第 7.4.3.4 节 CTB 尺寸下的 PicSizeInCtbsY） */
  if (Vpd11CommitBuffer (D, S, D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, Slices,
                         SliceCount * (uint32_t)sizeof (*Slices), CtbCount, &Buffers[BufferCount], Why,
                         Cap) == 0) {
    snprintf (Tmp, sizeof (Tmp), "%s", Why);
    snprintf (Why, Cap, "frame %u: the slice control was not committed: %s", (unsigned)Index, Tmp);
    return VPD11_FAILED;
  }
  BufferCount++;
  if (Vpd11CommitBuffer (D, S, D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, Data, (uint32_t)Bytes, 0u,
                         &Buffers[BufferCount], Why, Cap) == 0) {
    snprintf (Tmp, sizeof (Tmp), "%s", Why);
    snprintf (Why, Cap, "frame %u: the bitstream was not committed: %s", (unsigned)Index, Tmp);
    return VPD11_FAILED;
  }
  BufferCount++;
  Hr = D->VideoCtx->lpVtbl->SubmitDecoderBuffers (D->VideoCtx, S->Decoder, BufferCount, Buffers);
  if (FAILED (Hr)) {
    snprintf (Why, Cap, "frame %u: SubmitDecoderBuffers failed hr=0x%08lX", (unsigned)Index, (unsigned long)Hr);
    return VPD11_FAILED;
  }
  Hr = D->VideoCtx->lpVtbl->DecoderEndFrame (D->VideoCtx, S->Decoder);
  if (FAILED (Hr)) {
    snprintf (Why, Cap, "frame %u: DecoderEndFrame failed hr=0x%08lX", (unsigned)Index, (unsigned long)Hr);
    return VPD11_FAILED;
  }
  D->Ctx->lpVtbl->CopySubresourceRegion (D->Ctx, (ID3D11Resource *)S->Stage, 0u, 0u, 0u, 0u,
                                         (ID3D11Resource *)S->Texture[Surface], 0u, NULL);
  Hr = D->Ctx->lpVtbl->Map (D->Ctx, (ID3D11Resource *)S->Stage, 0u, D3D11_MAP_READ, 0u, &Map);
  if (FAILED (Hr)) {
    snprintf (Why, Cap, "frame %u: Map of the staging texture failed hr=0x%08lX", (unsigned)Index,
              (unsigned long)Hr);
    return VPD11_FAILED;
  }
  Frame->Luma   = (uint8_t *)malloc (((size_t)Width * (size_t)Height) + 1u);
  Frame->Chroma = (uint8_t *)malloc (((size_t)Width * (size_t)(Height / 2u)) + 1u);
  if ((Frame->Luma == NULL) || (Frame->Chroma == NULL)) {
    snprintf (Why, Cap, "frame %u: out of memory for the %ux%u NV12 frame", (unsigned)Index, (unsigned)Width,
              (unsigned)Height);
    /* 两个平面在这一帧里一起分配：只成功一个时把已分配的那个放掉，调用方按失败处理、不再碰这两个指针 */
    free (Frame->Luma);
    free (Frame->Chroma);
    Frame->Luma   = NULL;
    Frame->Chroma = NULL;
    D->Ctx->lpVtbl->Unmap (D->Ctx, (ID3D11Resource *)S->Stage, 0u);
    return VPD11_FAILED;
  }
  Base = (const uint8_t *)Map.pData;
  for (Rows = 0u; Rows < Height; Rows++) {
    memcpy (Frame->Luma + (size_t)Rows * (size_t)Width, Base + (size_t)Rows * Map.RowPitch, (size_t)Width);
  }
  /* 色度平面从"纹理高度 × RowPitch"起：暂存纹理是编码尺寸，可见高度之下的行是填充 */
  Base += (size_t)S->CodedHeight * Map.RowPitch;
  for (Rows = 0u; Rows < (Height / 2u); Rows++) {
    memcpy (Frame->Chroma + (size_t)Rows * (size_t)Width, Base + (size_t)Rows * Map.RowPitch, (size_t)Width);
  }
  D->Ctx->lpVtbl->Unmap (D->Ctx, (ID3D11Resource *)S->Stage, 0u);
  return VPD11_OK;
}

/* 释放一段的逐帧缓冲。没有解出的帧按空处理。 */
static void
Vpd11FreeSegment (VPD11_SEGMENT *S)
{
  uint32_t I;

  for (I = 0u; I < S->Count; I++) {
    free (S->Frame[I].Luma);
    free (S->Frame[I].Chroma);
    S->Frame[I].Luma   = NULL;
    S->Frame[I].Chroma = NULL;
  }
  S->Count = 0;
}

/* 放掉 Vpd11Open 取到的两个接口。D3D11 设备本身由调用方持有，不在这里释放。 */
static void
Vpd11Close (VPD11 *D)
{
  if (D->VideoCtx != NULL) {
    D->VideoCtx->lpVtbl->Release (D->VideoCtx);
  }
  if (D->Video != NULL) {
    D->Video->lpVtbl->Release (D->Video);
  }
  D->Video    = NULL;
  D->VideoCtx = NULL;
}

/* 建一块适配器上的视频设备：设备与它的立即上下文由调用方给出，本函数取 ID3D11VideoDevice 与
   ID3D11VideoContext，并按 HEVC Main/NV12 问一次 CheckVideoDecoderFormat。不支持时返回 VPD11_UNSUPPORTED 并写
   原因（调用方记 SKIP）。 */
static int
Vpd11Open (VPD11 *D, ID3D11Device *Dev, ID3D11DeviceContext *Ctx, char *Why, size_t Cap)
{
  BOOL    Supported = FALSE;
  HRESULT Hr;

  memset (D, 0, sizeof (*D));
  D->Dev    = Dev;
  D->Ctx    = Ctx;
  D->Format = DXGI_FORMAT_NV12;
  D->Profile = *(const GUID *)&D3D11_DECODER_PROFILE_HEVC_VLD_MAIN;
  if ((Dev == NULL) || (Ctx == NULL)) {
    snprintf (Why, Cap, "no D3D11 device was given for this adapter");
    return VPD11_UNSUPPORTED;
  }
  Hr = Dev->lpVtbl->QueryInterface (Dev, &IID_ID3D11VideoDevice, (void **)&D->Video);
  if (FAILED (Hr) || (D->Video == NULL)) {
    snprintf (Why, Cap, "ID3D11VideoDevice is not available on this device hr=0x%08lX", (unsigned long)Hr);
    memset (D, 0, sizeof (*D));
    return VPD11_UNSUPPORTED;
  }
  Hr = Ctx->lpVtbl->QueryInterface (Ctx, &IID_ID3D11VideoContext, (void **)&D->VideoCtx);
  if (FAILED (Hr) || (D->VideoCtx == NULL)) {
    snprintf (Why, Cap, "ID3D11VideoContext is not available on this device hr=0x%08lX", (unsigned long)Hr);
    Vpd11Close (D);
    return VPD11_UNSUPPORTED;
  }
  Hr = D->Video->lpVtbl->CheckVideoDecoderFormat (D->Video, &D->Profile, D->Format, &Supported);
  if (FAILED (Hr) || (Supported == FALSE)) {
    snprintf (Why, Cap, "this adapter does not decode HEVC Main with NV12 output (hr=0x%08lX)", (unsigned long)Hr);
    Vpd11Close (D);
    return VPD11_UNSUPPORTED;
  }
  return VPD11_OK;
}

/* 解一帧的片头。HpheSliceParse 需要参考集的个数与位数才能走过显式预测的短期集合，这两项要由解析结果本身给出：
   第一次按 0 试，报这两个字段时用上一轮读到的取值再试（与 vdecvecgen 的 VdvhParseSlice 同一做法）。 */
static int
Vpd11ParseSlice (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap, const HPHE_SPS *Sps,
                 const HPHE_PPS *Pps, HPHE_SLICE *Slice, HPHE_ERR *Err)
{
  uint32_t NumDelta = 0u;
  uint32_t Bits     = 0u;
  int      Try;

  for (Try = 0; Try < 3; Try++) {
    int Rc = HpheSliceParse (Data, Bytes, Rbsp, RbspCap, Sps, Pps, NumDelta, Bits, Slice, Err);

    if (Rc == HPHE_OK) {
      return HPHE_OK;
    }
    if ((Err->Code == HPHE_ERR_SYNTAX) && (Err->Field != NULL) &&
        (strcmp (Err->Field, "ucNumDeltaPocsOfRefRpsIdx") == 0) && (NumDelta != Slice->NumDeltaRef)) {
      NumDelta = Slice->NumDeltaRef;
      continue;
    }
    if ((Err->Code == HPHE_ERR_SYNTAX) && (Err->Field != NULL) &&
        (strcmp (Err->Field, "wNumBitsForShortTermRPSInSlice") == 0) && (Bits != Slice->StRpsBits)) {
      Bits = Slice->StRpsBits;
      if ((NumDelta == 0u) && (Slice->InterRefPicSetPredictionFlag != 0u)) {
        NumDelta = Slice->NumDeltaRef;
      }
      continue;
    }
    return Rc;
  }
  return HPHE_ERR_SYNTAX;
}

/* 一整段 Annex B 解成逐帧裁剪后的 NV12，帧按解码顺序排（本程序编出的码流只有 I 与 P，解码顺序即显示顺序）。
   参数集、分帧、POC、参考集与 DPB 的写法照 vdecvecgen 的 VdvhParseSegment。失败时 Why 写出帧号、阶段与
   HRESULT 或 HPHE_ERR 的字段与取值。 */
static int
Vpd11DecodeHevc (VPD11 *D, const uint8_t *Stream, size_t Bytes, VPD11_SEGMENT *Seg, char *Why, size_t Cap)
{
  HPHE_NAL        *Nals        = NULL;
  HPHE_SLICE      *FirstSlices = NULL;
  HPHE_SPS         Sps;
  HPHE_PPS         Pps;
  HPHE_SLICE       Slice;
  HPHE_SLICE       CurFirst;
  HPHE_ERR         Err;
  HPHE_POC_STATE   PocState;
  HPHE_DPB         Dpb;
  HPHE_SURFACES    Pool;
  VPD11_SESSION    Session;
  uint32_t         Start[VPD11_MAX_FRAMES];
  uint32_t         Count[VPD11_MAX_FRAMES];
  uint32_t         Reference[VPD11_MAX_FRAMES];
  uint32_t         NalCount  = 0u;
  uint32_t         SpsIndex  = 0u;
  uint32_t         PpsIndex  = 0u;
  uint32_t         F         = 0u;
  uint32_t         CurStart  = 0u;
  uint32_t         CurCount  = 0u;
  uint32_t         Width;
  uint32_t         Height;
  uint32_t         I;
  uint8_t         *Rbsp = NULL;
  int              Rc   = VPD11_FAILED;

  memset (Seg, 0, sizeof (*Seg));
  memset (&Sps, 0, sizeof (Sps));
  memset (&Pps, 0, sizeof (Pps));
  memset (&CurFirst, 0, sizeof (CurFirst));
  memset (&PocState, 0, sizeof (PocState));
  memset (&Session, 0, sizeof (Session));
  memset (&Err, 0, sizeof (Err));
  HpheDpbClear (&Dpb);
  HpheSurfacesClear (&Pool);
  if ((Stream == NULL) || (Bytes == 0u)) {
    snprintf (Why, Cap, "the stream is empty");
    return VPD11_FAILED;
  }
  Nals        = (HPHE_NAL *)malloc (sizeof (*Nals) * VPD11_MAX_NALS);
  FirstSlices = (HPHE_SLICE *)malloc (sizeof (*FirstSlices) * VPD11_MAX_FRAMES);
  Rbsp        = (uint8_t *)malloc (Bytes + 16u);
  if ((Nals == NULL) || (FirstSlices == NULL) || (Rbsp == NULL)) {
    snprintf (Why, Cap, "out of memory for the parse buffers of %llu byte(s)", (unsigned long long)Bytes);
    goto Done;
  }

  /* 1) 参数集 */
  if (HpheSplitAnnexB (Stream, Bytes, Nals, VPD11_MAX_NALS, &NalCount, &Err) != HPHE_OK) {
    snprintf (Why, Cap, "splitting the Annex B stream failed at %s (%u)",
              (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
    goto Done;
  }
  if (HpheFindParamSet (Nals, NalCount, &SpsIndex, &PpsIndex) == 0) {
    snprintf (Why, Cap, "the stream has no SPS/PPS among its %u NAL unit(s)", (unsigned)NalCount);
    goto Done;
  }
  if (HpheParseSpsNal (Stream + Nals[SpsIndex].Header, Nals[SpsIndex].End - Nals[SpsIndex].Header, Rbsp, Bytes + 16u,
                       &Sps, &Err) != HPHE_OK) {
    snprintf (Why, Cap, "the SPS was not parsed at %s (%u)", (Err.Field != NULL) ? Err.Field : "?",
              (unsigned)Err.Value);
    goto Done;
  }
  if (HpheParsePpsNal (Stream + Nals[PpsIndex].Header, Nals[PpsIndex].End - Nals[PpsIndex].Header, Rbsp, Bytes + 16u,
                       &Pps, &Err) != HPHE_OK) {
    snprintf (Why, Cap, "the PPS was not parsed at %s (%u)", (Err.Field != NULL) ? Err.Field : "?",
              (unsigned)Err.Value);
    goto Done;
  }
  if (Sps.BitDepthLumaMinus8 != 0u) {
    /* 输出缓冲是 NV12：10 位的码流要 P010，本程序编不出 10 位的码流，这条路径不做 */
    snprintf (Why, Cap, "the SPS gives bit_depth_luma_minus8 %u: this program decodes 8-bit streams only",
              (unsigned)Sps.BitDepthLumaMinus8);
    Rc = VPD11_UNSUPPORTED;
    goto Done;
  }

  /* 2) 按 first_slice_segment_in_pic_flag 分帧 */
  for (I = 0u; I < NalCount; I++) {
    uint32_t Type = Nals[I].Type;
    int      Vcl  = ((Type <= 9u) || ((Type >= 16u) && (Type <= 21u))) ? 1 : 0;

    if (Vcl == 0) {
      continue;
    }
    if (Vpd11ParseSlice (Stream + Nals[I].Header, Nals[I].End - Nals[I].Header, Rbsp, Bytes + 16u, &Sps, &Pps,
                         &Slice, &Err) != HPHE_OK) {
      snprintf (Why, Cap, "slice %u: the slice header was not parsed at %s (%u)", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      goto Done;
    }
    if (Slice.FirstSliceSegmentInPicFlag != 0u) {
      if (CurCount != 0u) {
        if (F >= VPD11_MAX_FRAMES) {
          snprintf (Why, Cap, "more than %u frame(s) in the stream", (unsigned)VPD11_MAX_FRAMES);
          goto Done;
        }
        Start[F] = CurStart;
        Count[F] = CurCount;
        FirstSlices[F] = CurFirst;
        Reference[F] = ((Nals[CurStart].Type & 1u) || (Nals[CurStart].Type == 16u) ||
                        (Nals[CurStart].Type == 17u) || (Nals[CurStart].Type == 19u) ||
                        (Nals[CurStart].Type == 21u)) ? 1u : 0u;
        F++;
      }
      CurStart = I;
      CurCount = 1u;
      CurFirst = Slice;
    } else {
      CurCount++;
    }
  }
  if (CurCount != 0u) {
    if (F >= VPD11_MAX_FRAMES) {
      snprintf (Why, Cap, "more than %u frame(s) in the stream", (unsigned)VPD11_MAX_FRAMES);
      goto Done;
    }
    Start[F] = CurStart;
    Count[F] = CurCount;
    FirstSlices[F] = CurFirst;
    Reference[F] = ((Nals[CurStart].Type & 1u) || (Nals[CurStart].Type == 16u) || (Nals[CurStart].Type == 17u) ||
                    (Nals[CurStart].Type == 19u) || (Nals[CurStart].Type == 21u)) ? 1u : 0u;
    F++;
  }
  if (F == 0u) {
    snprintf (Why, Cap, "the stream holds no VCL NAL unit among its %u NAL unit(s)", (unsigned)NalCount);
    goto Done;
  }

  /* 3) 可见尺寸与解码器 */
  Width  = Sps.Width - (Sps.ConfWinLeftOffset + Sps.ConfWinRightOffset) * 2u;
  Height = Sps.Height - (Sps.ConfWinTopOffset + Sps.ConfWinBottomOffset) * 2u;
  if ((Width == 0u) || (Height == 0u)) {
    snprintf (Why, Cap, "the cropping window leaves no visible sample: coded %ux%u",
              (unsigned)Sps.Width, (unsigned)Sps.Height);
    goto Done;
  }
  Seg->Width  = Width;
  Seg->Height = Height;
  Rc = Vpd11SessionOpen (D, &Session, Sps.Width, Sps.Height, Why, Cap);
  if (Rc != VPD11_OK) {
    goto Done;
  }

  /* 4) 逐帧推 DXVA、提交、读回 */
  for (I = 0u; I < F; I++) {
    DXVA_PicParams_HEVC   Params;
    DXVA_Qmatrix_HEVC     Qmatrix;
    DXVA_Slice_HEVC_Short *Slices = NULL;
    HPHE_REF_SET          Set;
    uint8_t              *Packed = NULL;
    size_t                PackedBytes = 0u;
    size_t                PackedCap;
    uint32_t              Surface = 0u;
    uint32_t              CtbCount;
    int32_t               Poc = 0;
    int                   HaveQmatrix;

    if (HphePocDerive (&Sps, &FirstSlices[I], &PocState, &Poc, &Err) != HPHE_OK) {
      snprintf (Why, Cap, "frame %u: POC derivation failed at %s (%u)", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      Rc = VPD11_FAILED;
      goto Done;
    }
    HphePocUpdate (&PocState, &FirstSlices[I], Poc);
    if (HpheRpsDerive (&Sps, &FirstSlices[I], Poc, &Dpb, &Set, &Err) != HPHE_OK) {
      snprintf (Why, Cap, "frame %u: reference set derivation failed at %s (%u)", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      Rc = VPD11_FAILED;
      goto Done;
    }
    if (HpheSurfaceAlloc (&Pool, &Dpb, &Surface, &Err) != HPHE_OK) {
      snprintf (Why, Cap, "frame %u: surface allocation failed at %s (%u)", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      Rc = VPD11_FAILED;
      goto Done;
    }
    memset (&Params, 0, sizeof (Params));
    if (HpheFillPicParams (&Sps, &Pps, &FirstSlices[I], Surface, &Set, Poc, 0u, &Params, &Err) != HPHE_OK) {
      snprintf (Why, Cap, "frame %u: filling DXVA_PicParams_HEVC failed at %s (%u)", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      Rc = VPD11_FAILED;
      goto Done;
    }
    /* 参考集位数按 MPP 的口径：起点在 short_term_ref_pic_set_sps_flag 之后，用 SPS 下标时也含
       short_term_ref_pic_set_idx 的位数；显式与显式预测时是实际消耗的位数。ucNumDeltaPocsOfRefRpsIdx
       只在显式预测时填（照 vdecvecgen 的 VdvhParseSegment）。 */
    Params.wNumBitsForShortTermRPSInSlice =
        (USHORT)((FirstSlices[I].ShortTermRefPicSetSpsFlag != 0u) ? HpheCeilLog2 (Sps.NumShortTermRps)
                                                                 : FirstSlices[I].StRpsBits);
    Params.ucNumDeltaPocsOfRefRpsIdx = (UCHAR)0u;
    if (FirstSlices[I].InterRefPicSetPredictionFlag != 0u) {
      Params.ucNumDeltaPocsOfRefRpsIdx = (UCHAR)FirstSlices[I].NumDeltaRef;
    }
    if (HphePicParamsCheck (&Params, &Err) != HPHE_OK) {
      snprintf (Why, Cap, "frame %u: DXVA_PicParams_HEVC does not check at %s (%u)", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      Rc = VPD11_FAILED;
      goto Done;
    }
    HaveQmatrix = (HpheScalingSelect (&Sps, &Pps, NULL) != NULL) ? 1 : 0;
    memset (&Qmatrix, 0, sizeof (Qmatrix));
    if (HaveQmatrix != 0) {
      HpheFillQmatrix (&Sps, &Pps, &Qmatrix);
    }
    CtbCount  = ((Sps.Width + 63u) / 64u) * ((Sps.Height + 63u) / 64u);
    PackedCap = Bytes + (size_t)Count[I] * 3u + 16u;
    Packed    = (uint8_t *)malloc (PackedCap);
    Slices    = (DXVA_Slice_HEVC_Short *)malloc (sizeof (*Slices) * Count[I]);
    if ((Packed == NULL) || (Slices == NULL)) {
      snprintf (Why, Cap, "frame %u: out of memory for the %u slice(s)", (unsigned)I, (unsigned)Count[I]);
      free (Packed);
      free (Slices);
      Rc = VPD11_FAILED;
      goto Done;
    }
    if (HphePackSlices (Stream, Bytes, Nals + Start[I], Count[I], Packed, PackedCap, Slices, Count[I],
                        &PackedBytes, &Err) != HPHE_OK) {
      snprintf (Why, Cap, "frame %u: packing the slice NAL units failed at %s (%u)", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      free (Packed);
      free (Slices);
      Rc = VPD11_FAILED;
      goto Done;
    }
    /* 片控制的 NumMBsInBuffer 与解码器同口径：CTB 数 */
    Rc = Vpd11DecodeOne (D, &Session, Surface, &Params, (HaveQmatrix != 0) ? &Qmatrix : NULL, Slices, Count[I],
                         CtbCount, Packed, PackedBytes, Width, Height, I, &Seg->Frame[I], Why, Cap);
    free (Packed);
    free (Slices);
    if (Rc != VPD11_OK) {
      goto Done;
    }
    Seg->Count++;
    if (Reference[I] != 0u) {
      if (HpheDpbAdd (&Dpb, Surface, Poc, 0u, &Err) != HPHE_OK) {
        snprintf (Why, Cap, "frame %u: the DPB was not advanced at %s (%u)", (unsigned)I,
                  (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        Rc = VPD11_FAILED;
        goto Done;
      }
    }
  }
  Rc = VPD11_OK;

Done:
  Vpd11SessionClose (&Session);
  free (Nals);
  free (FirstSlices);
  free (Rbsp);
  return Rc;
}

#endif /* VENCPROBE_D11_H */
