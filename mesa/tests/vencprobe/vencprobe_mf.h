/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_mf.h：用系统 Media Foundation 的 H.264 解码器核对编码输出。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-VENC
 *
 * 编码器没有参照码流，输出的码流只能由独立的解码器判定。本文件把一段 Annex B 码流交给
 * CLSID_CMSH264DecoderMFT，逐帧取出裁剪后的 NV12，并给每帧算一个 MD5，供调用方与源图样比 PSNR、
 * 与板上记下的 MD5 比。两种模式：
 *   - 软件模式：不给解码器设备管理器，解码器在系统内存里解，输出样本是普通内存缓冲。
 *   - 硬件模式：调用方交入指定适配器的 D3D11 设备（与它的立即上下文），本文件按该设备建
 *     IMFDXGIDeviceManager 并 ResetDevice 进去，再发 MFT_MESSAGE_SET_D3D_MANAGER；输出样本带
 *     IMFDXGIBuffer，纹理拷进同尺寸的暂存纹理后映射读回。
 *
 * 三条实测做法（照 vdecprobe 的 -d3d11mf 与生成解码向量的 vdecvecgen，换别的写法都会解不出帧或比不对）：
 *   1. 逐访问单元传入，最后 DRAIN。系统解码器按访问单元推进、有解码延迟：整段一次传入时它只当收到
 *      一帧，之后停在 NEED_MORE_INPUT，一帧都不出。访问单元的边界按片头的 first_mb_in_slice 为 0 定，
 *      与 vdecvecgen 的 FeedDecoder 同一判据（一帧多片时只有第一片定界）。
 *   2. ProcessOutput 报 MF_E_TRANSFORM_STREAM_CHANGE 时，用解码器自己给的第一个 NV12 可用类型重设输出
 *      类型再继续。手工拼的 NV12 类型会被解码器改写成带真实对齐的版本；死认手工类型就永远停在改类型
 *      这一拍。
 *   3. 色度平面的起点按对齐高度取，不按可见高度取。本机解码器对 320x240 的输出是对齐到 320x256 的
 *      NV12，色度从第 256 行起；按 240 行取会读进底部的填充行，算出的 MD5 与参照不符。软件模式的
 *      对齐高度由缓冲长度与行距反推（与 vdecvecgen 的 CrcSample 同口径），硬件模式取纹理的高度。
 *
 * 每帧的结果是裁剪后的 NV12：亮度 Width x Height、色度 Width x Height/2（Cb 在前、交织），两段都按
 * 紧凑行距存放；MD5 按亮度在前、色度在后的字节流算，与探针里记下的每帧摘要同一口径。缓冲由本文件
 * 分配，调用方用 VpmfFreeSegment 释放。
 *
 * 本文件是 vencprobe.c 的一部分：在 windows.h、initguid.h 与 vencprobe_core.h 之后被包含。
 * 不开窗口、屏幕上不绘制任何内容；输出只有返回值与一行原因。
 */
#ifndef VENCPROBE_MF_H
#define VENCPROBE_MF_H

#include <d3d10_1.h>              /* 先于 d3d10.h：d3d11.h 会带进 d3d10_1.h，次序反了它直接报错 */
#include <d3d10.h>                /* ID3D10Multithread（硬件模式下设备的多线程保护） */
#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mfobjects.h>
#include <mferror.h>
#include <wmcodecdsp.h>           /* CLSID_CMSH264DecoderMFT */

/* 一段最多取出的帧数。编码的测试段最多 30 帧，留一倍余量。 */
#define VPMF_MAX_FRAMES 64u

/* ProcessOutput 报 MF_E_TRANSFORM_STREAM_CHANGE 时最多重设几轮输出类型，与 vdecprobe_mf.h 的 MfPullOne
   同为 4 轮。重设不成功时这里没有别的出口，限轮数免得解码器反复改类型时挂死。 */
#define VPMF_STREAM_CHANGE_ROUNDS 4u

/* 一帧裁剪后的 NV12 与它的 MD5。Luma 是 Width x Height、Chroma 是 Width x Height/2，都以行距
   Width 连续存放（色度是 Cb、Cr 交替的半分辨率行）。Md5Hex 是 32 个小写十六进制字符加结尾 0。 */
typedef struct {
  uint8_t *Luma;
  uint8_t *Chroma;
  char     Md5Hex[33];
} VPMF_FRAME;

typedef struct {
  uint32_t   Width;
  uint32_t   Height;
  uint32_t   Count;
  VPMF_FRAME Frame[VPMF_MAX_FRAMES];
} VPMF_SEGMENT;

/* 一个解码器实例。Hardware 为 1 表示输出走交入的 D3D11 设备；Device 与 Context 由调用方持有，
   本文件只借用、不释放。BindFlags 是硬件模式下最近一帧输出纹理的 D3D11_TEXTURE2D_DESC.BindFlags（原值，
   供 INFO 行与判据用；软件模式为 0）。 */
typedef struct {
  IMFTransform         *Dec;
  IMFDXGIDeviceManager *Mgr;
  UINT                  Token;
  int                   Hardware;
  ID3D11Device         *Device;
  ID3D11DeviceContext  *Context;
  UINT                  BindFlags;
} VPMF_DEC;

/* 打开设备的多线程保护。硬件模式下解码器在自己的线程里用这个设备的上下文，调用方在主线程里用立即
   上下文读回输出，而立即上下文本身不是线程安全的；交给设备管理器之前打开。重复调用无害。 */
static HRESULT
VpmfProtectDevice (ID3D11Device *Device)
{
  ID3D10Multithread *mt = NULL;
  HRESULT hr = Device->lpVtbl->QueryInterface (Device, &IID_ID3D10Multithread, (void **)&mt);

  if (FAILED (hr) || (mt == NULL)) {
    return FAILED (hr) ? hr : E_NOINTERFACE;
  }
  (void)mt->lpVtbl->SetMultithreadProtected (mt, TRUE);
  mt->lpVtbl->Release (mt);
  return S_OK;
}

/* 建解码器实例。Hardware 为 0 时不建设备管理器、不发 SET_D3D_MANAGER（软件模式）；为 1 时 Device 与
   Context 必须给出，本文件按它们建设备管理器并交进解码器。
   失败时 *Why 指向一行英文原因；*NoDecoder 置 1 表示失败的是 CoCreateInstance：系统里没有 MF 的
   H.264 解码器，与驱动无关，调用方按 SKIP 记。其余各步失败由调用方按 FAIL 记。 */
static HRESULT
VpmfOpen (VPMF_DEC *D, int Hardware, ID3D11Device *Device, ID3D11DeviceContext *Context, const char **Why,
          int *NoDecoder)
{
  HRESULT hr;

  memset (D, 0, sizeof (*D));
  *NoDecoder  = 0;
  D->Hardware = (Hardware != 0) ? 1 : 0;
  D->Device   = Device;
  D->Context  = Context;
  if (D->Hardware != 0) {
    if ((Device == NULL) || (Context == NULL)) {
      *Why = "hardware mode needs a D3D11 device and its immediate context";
      return E_INVALIDARG;
    }
    hr = VpmfProtectDevice (Device);
    if (FAILED (hr)) {
      *Why = "the device does not expose ID3D10Multithread, its multithread protection cannot be turned on";
      return hr;
    }
    hr = MFCreateDXGIDeviceManager (&D->Token, &D->Mgr);
    if (FAILED (hr)) {
      *Why = "MFCreateDXGIDeviceManager failed";
      return hr;
    }
    hr = D->Mgr->lpVtbl->ResetDevice (D->Mgr, (IUnknown *)Device, D->Token);
    if (FAILED (hr)) {
      *Why = "IMFDXGIDeviceManager::ResetDevice with this device failed";
      return hr;
    }
  }
  hr = CoCreateInstance (&CLSID_CMSH264DecoderMFT, NULL, CLSCTX_INPROC_SERVER, &IID_IMFTransform,
                         (void **)&D->Dec);
  if (FAILED (hr)) {
    *NoDecoder = 1;
    *Why = "CoCreateInstance(CLSID_CMSH264DecoderMFT) failed: the system has no Media Foundation H.264 decoder";
    return hr;
  }
  if (D->Hardware != 0) {
    hr = D->Dec->lpVtbl->ProcessMessage (D->Dec, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)D->Mgr);
    if (FAILED (hr)) {
      *Why = "MFT_MESSAGE_SET_D3D_MANAGER was rejected by the decoder";
      return hr;
    }
  }
  return S_OK;
}

static void
VpmfClose (VPMF_DEC *D)
{
  if (D->Dec != NULL) { D->Dec->lpVtbl->Release (D->Dec); D->Dec = NULL; }
  if (D->Mgr != NULL) { D->Mgr->lpVtbl->Release (D->Mgr); D->Mgr = NULL; }
}

/* 释放一段的逐帧缓冲。没取到帧、或没有分配的项按空处理。 */
static void
VpmfFreeSegment (VPMF_SEGMENT *S)
{
  uint32_t I;

  for (I = 0; I < S->Count; I++) {
    free (S->Frame[I].Luma);
    free (S->Frame[I].Chroma);
    S->Frame[I].Luma   = NULL;
    S->Frame[I].Chroma = NULL;
  }
  S->Count = 0;
}

/* 建一个媒体类型：视频、指定的子类型、给定的尺寸与 30/1 的帧率。 */
static HRESULT
VpmfMakeType (IMFMediaType **Out, const GUID *Subtype, uint32_t Width, uint32_t Height)
{
  IMFMediaType *t = NULL;
  HRESULT hr = MFCreateMediaType (&t);
  UINT64 v;

  if (FAILED (hr)) {
    return hr;
  }
  (void)t->lpVtbl->SetGUID (t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
  (void)t->lpVtbl->SetGUID (t, &MF_MT_SUBTYPE, Subtype);
  v = (((UINT64)Width) << 32) | (UINT64)Height;
  (void)t->lpVtbl->SetUINT64 (t, &MF_MT_FRAME_SIZE, v);
  v = (((UINT64)30u) << 32) | 1u;
  (void)t->lpVtbl->SetUINT64 (t, &MF_MT_FRAME_RATE, v);
  *Out = t;
  return S_OK;
}

static int VpmfReNegotiate (IMFTransform *Dec, unsigned *Offered, unsigned *Rejected);

/* 设输入类型 H264 与输出类型 NV12。手工的输出类型被拒时，改用解码器自己给的第一个 NV12 类型
   （与 vdecvecgen 的 SetDecoderTypes 回退同法）。两条消息在类型设好之后才发：类型没设就发
   BEGIN_STREAMING、START_OF_STREAM，本机的解码器会在收输出时走进访问违例。 */
static HRESULT
VpmfSetTypes (VPMF_DEC *D, uint32_t Width, uint32_t Height, const char **Why)
{
  IMFMediaType *In = NULL;
  IMFMediaType *Out = NULL;
  unsigned Offered = 0u;      /* 只在回退重设时累加，本函数不判定这两个计数 */
  unsigned Rejected = 0u;
  HRESULT hr;

  hr = VpmfMakeType (&In, &MFVideoFormat_H264, Width, Height);
  if (FAILED (hr)) {
    *Why = "the H.264 input media type could not be built";
    return hr;
  }
  hr = D->Dec->lpVtbl->SetInputType (D->Dec, 0u, In, 0u);
  In->lpVtbl->Release (In);
  if (FAILED (hr)) {
    *Why = "SetInputType(H264) was rejected by the decoder";
    return hr;
  }
  hr = VpmfMakeType (&Out, &MFVideoFormat_NV12, Width, Height);
  if (FAILED (hr)) {
    *Why = "the NV12 output media type could not be built";
    return hr;
  }
  hr = D->Dec->lpVtbl->SetOutputType (D->Dec, 0u, Out, 0u);
  Out->lpVtbl->Release (Out);
  if (FAILED (hr)) {
    (void)VpmfReNegotiate (D->Dec, &Offered, &Rejected);
    hr = D->Dec->lpVtbl->GetOutputCurrentType (D->Dec, 0u, &Out);
    if (SUCCEEDED (hr) && (Out != NULL)) {
      Out->lpVtbl->Release (Out);
      hr = S_OK;
    } else {
      *Why = "SetOutputType(NV12) was rejected by the decoder and it offered no NV12 type instead";
      return FAILED (hr) ? hr : E_FAIL;
    }
  }
  (void)D->Dec->lpVtbl->ProcessMessage (D->Dec, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);
  (void)D->Dec->lpVtbl->ProcessMessage (D->Dec, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
  return S_OK;
}

/* 取当前输出类型的默认行距（MF_MT_DEFAULT_STRIDE，负数表示自下而上，取绝对值）。没有该属性时按
   宽度。软件模式的输出缓冲不带 IMF2DBuffer 时用它当行距。 */
static LONG
VpmfOutputStride (VPMF_DEC *D, uint32_t Width)
{
  IMFMediaType *t = NULL;
  UINT32 v = 0u;
  LONG s;

  if (FAILED (D->Dec->lpVtbl->GetOutputCurrentType (D->Dec, 0u, &t)) || (t == NULL)) {
    return (LONG)Width;
  }
  if (FAILED (t->lpVtbl->GetUINT32 (t, &MF_MT_DEFAULT_STRIDE, &v))) {
    t->lpVtbl->Release (t);
    return (LONG)Width;
  }
  t->lpVtbl->Release (t);
  s = (LONG)v;
  if (s < 0) {
    s = -s;
  }
  return (s >= (LONG)Width) ? s : (LONG)Width;
}

/* 把软件模式的一帧输出裁进 F：亮度取前 Height 行，色度从对齐高度那一行起取 Height/2 行。
   对齐高度由缓冲长度与行距反推，反推不出合理值时按 16 行对齐的可见高度。 */
static int
VpmfCropCpu (IMFSample *Sample, VPMF_DEC *D, uint32_t Width, uint32_t Height, VPMF_FRAME *F, const char **Why)
{
  IMFMediaBuffer *Buf = NULL;
  IMF2DBuffer *Buf2 = NULL;
  BYTE *Base = NULL;
  BYTE *Line = NULL;
  DWORD MaxBytes = 0;
  DWORD Bytes = 0;
  LONG Pitch;
  uint32_t AlignedHeight;
  uint32_t Row;

  Pitch = VpmfOutputStride (D, Width);
  if (FAILED (Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Buf)) || (Buf == NULL)) {
    *Why = "an output sample has no buffer";
    return 0;
  }
  if (FAILED (Buf->lpVtbl->Lock (Buf, &Base, &MaxBytes, NULL))) {
    Buf->lpVtbl->Release (Buf);
    *Why = "the output buffer could not be locked";
    return 0;
  }
  (void)Buf->lpVtbl->GetCurrentLength (Buf, &Bytes);
  if (Bytes == 0u) {
    Bytes = MaxBytes;
  }
  if (SUCCEEDED (Buf->lpVtbl->QueryInterface (Buf, &IID_IMF2DBuffer, (void **)&Buf2))) {
    if (SUCCEEDED (Buf2->lpVtbl->Lock2D (Buf2, &Line, &Pitch)) && (Line != NULL)) {
      Base = Line;
    }
  }
  if ((Pitch < (LONG)Width) || (Bytes == 0u) || ((size_t)Pitch * (size_t)Height > (size_t)Bytes)) {
    *Why = "an output buffer is shorter than its visible rows or its row pitch is narrower than the width";
    goto Fail;
  }
  AlignedHeight = (uint32_t)(((size_t)Bytes * 2u) / ((size_t)Pitch * 3u));
  if ((AlignedHeight < Height) ||
      ((size_t)(AlignedHeight + (Height / 2u)) * (size_t)Pitch > (size_t)Bytes)) {
    AlignedHeight = (Height + 15u) & ~15u;
  }
  if ((size_t)(AlignedHeight + (Height / 2u)) * (size_t)Pitch > (size_t)Bytes) {
    *Why = "an output buffer has no room for the chroma plane at the aligned height";
    goto Fail;
  }
  for (Row = 0u; Row < Height; Row++) {
    memcpy (F->Luma + ((size_t)Row * (size_t)Width), Base + ((size_t)Row * (size_t)Pitch), (size_t)Width);
  }
  for (Row = 0u; Row < (Height / 2u); Row++) {
    memcpy (F->Chroma + ((size_t)Row * (size_t)Width),
            Base + ((size_t)(AlignedHeight + Row) * (size_t)Pitch), (size_t)Width);
  }
  if (Buf2 != NULL) {
    (void)Buf2->lpVtbl->Unlock2D (Buf2);
    Buf2->lpVtbl->Release (Buf2);
  }
  (void)Buf->lpVtbl->Unlock (Buf);
  Buf->lpVtbl->Release (Buf);
  return 1;

Fail:
  if (Buf2 != NULL) {
    (void)Buf2->lpVtbl->Unlock2D (Buf2);
    Buf2->lpVtbl->Release (Buf2);
  }
  (void)Buf->lpVtbl->Unlock (Buf);
  Buf->lpVtbl->Release (Buf);
  return 0;
}

/* 把硬件模式的一帧输出裁进 F：从样本取 IMFDXGIBuffer 与纹理，整块拷进同尺寸的暂存纹理后映射，
   色度从纹理的高度（对齐高度）那一行起取。
   输出纹理必须带 D3D11_BIND_DECODER（[SDK: um\d3d11.h]）：D3D11 视频解码器的输出视图只能建在带这一位的
   纹理上，没有这一位的纹理不是这块设备上的硬件解码器写的 [推断]。没有时这一帧不算硬件解码，按失败返回。 */
static int
VpmfCropGpu (IMFSample *Sample, VPMF_DEC *D, uint32_t Width, uint32_t Height, VPMF_FRAME *F, const char **Why)
{
  IMFMediaBuffer *Buf = NULL;
  IMFDXGIBuffer *Dx = NULL;
  ID3D11Texture2D *Tex = NULL;
  ID3D11Texture2D *Staging = NULL;
  D3D11_TEXTURE2D_DESC Desc;
  D3D11_MAPPED_SUBRESOURCE Map;
  UINT Subres = 0u;
  uint32_t Row;
  int Ok = 0;

  if (FAILED (Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Buf)) || (Buf == NULL)) {
    *Why = "an output sample has no buffer";
    return 0;
  }
  if (FAILED (Buf->lpVtbl->QueryInterface (Buf, &IID_IMFDXGIBuffer, (void **)&Dx)) || (Dx == NULL)) {
    *Why = "an output sample did not carry IMFDXGIBuffer: the decoder did not decode on the given device";
    Buf->lpVtbl->Release (Buf);
    return 0;
  }
  (void)Dx->lpVtbl->GetSubresourceIndex (Dx, &Subres);
  if (FAILED (Dx->lpVtbl->GetResource (Dx, &IID_ID3D11Texture2D, (void **)&Tex)) || (Tex == NULL)) {
    *Why = "an output sample's DXGI buffer is not an ID3D11Texture2D";
    Dx->lpVtbl->Release (Dx);
    Buf->lpVtbl->Release (Buf);
    return 0;
  }
  Dx->lpVtbl->Release (Dx);
  Buf->lpVtbl->Release (Buf);

  Tex->lpVtbl->GetDesc (Tex, &Desc);
  D->BindFlags = Desc.BindFlags;
  if ((Desc.BindFlags & D3D11_BIND_DECODER) == 0u) {
    *Why = "an output texture has no D3D11_BIND_DECODER: the frame was not written by a hardware decoder on this device";
    Tex->lpVtbl->Release (Tex);
    return 0;
  }
  if ((Desc.Width < Width) || (Desc.Height < Height)) {
    *Why = "an output texture is smaller than the visible frame";
    Tex->lpVtbl->Release (Tex);
    return 0;
  }
  Desc.BindFlags      = 0u;
  Desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  Desc.Usage          = D3D11_USAGE_STAGING;
  Desc.MiscFlags      = 0u;
  Desc.ArraySize      = 1u;
  Desc.MipLevels      = 1u;
  if (FAILED (D->Device->lpVtbl->CreateTexture2D (D->Device, &Desc, NULL, &Staging)) || (Staging == NULL)) {
    *Why = "the staging texture for an output frame could not be created";
    Tex->lpVtbl->Release (Tex);
    return 0;
  }
  D->Context->lpVtbl->CopySubresourceRegion (D->Context, (ID3D11Resource *)Staging, 0u, 0u, 0u, 0u,
                                            (ID3D11Resource *)Tex, Subres, NULL);
  D->Context->lpVtbl->Flush (D->Context);
  if (SUCCEEDED (D->Context->lpVtbl->Map (D->Context, (ID3D11Resource *)Staging, 0u, D3D11_MAP_READ, 0u, &Map))) {
    const uint8_t *P = (const uint8_t *)Map.pData;
    size_t Pitch = (size_t)Map.RowPitch;

    if (Pitch >= (size_t)Width) {
      for (Row = 0u; Row < Height; Row++) {
        memcpy (F->Luma + ((size_t)Row * (size_t)Width), P + ((size_t)Row * Pitch), (size_t)Width);
      }
      /* 色度从纹理高度（解码器的对齐高度）那一行起：320x240 的纹理高 256，色度在第 256 行。 */
      for (Row = 0u; Row < (Height / 2u); Row++) {
        memcpy (F->Chroma + ((size_t)Row * (size_t)Width), P + ((size_t)(Desc.Height + Row) * Pitch),
                (size_t)Width);
      }
      Ok = 1;
    } else {
      *Why = "the mapped staging texture is narrower than the visible frame";
    }
    D->Context->lpVtbl->Unmap (D->Context, (ID3D11Resource *)Staging, 0u);
  } else {
    *Why = "the staging texture of an output frame could not be mapped";
  }
  Staging->lpVtbl->Release (Staging);
  Tex->lpVtbl->Release (Tex);
  return Ok;
}

/* 给当前取到的帧分配紧凑的 NV12 缓冲并存一行 MD5。分配失败时返回 0。 */
static int
VpmfFrameAlloc (VPMF_DEC *D, IMFSample *Sample, VPMF_SEGMENT *Seg, const char **Why)
{
  VPMF_FRAME *F;
  VPC_MD5 Ctx;
  uint8_t Digest[16];
  size_t LumaBytes;
  size_t ChromaBytes;
  int Ok;

  if (Seg->Count >= VPMF_MAX_FRAMES) {
    *Why = "the decoder produced more frames than VPMF_MAX_FRAMES";
    return 0;
  }
  F = &Seg->Frame[Seg->Count];
  LumaBytes   = (size_t)Seg->Width * (size_t)Seg->Height;
  ChromaBytes = (size_t)Seg->Width * (size_t)(Seg->Height / 2u);
  F->Luma   = (uint8_t *)malloc (LumaBytes != 0u ? LumaBytes : 1u);
  F->Chroma = (uint8_t *)malloc (ChromaBytes != 0u ? ChromaBytes : 1u);
  if ((F->Luma == NULL) || (F->Chroma == NULL)) {
    free (F->Luma);
    free (F->Chroma);
    F->Luma   = NULL;
    F->Chroma = NULL;
    *Why = "the per-frame NV12 buffer could not be allocated";
    return 0;
  }
  Ok = (D->Hardware != 0) ? VpmfCropGpu (Sample, D, Seg->Width, Seg->Height, F, Why)
                          : VpmfCropCpu (Sample, D, Seg->Width, Seg->Height, F, Why);
  if (Ok == 0) {
    free (F->Luma);
    free (F->Chroma);
    F->Luma   = NULL;
    F->Chroma = NULL;
    return 0;
  }
  VpcMd5Init (&Ctx);
  VpcMd5Update (&Ctx, F->Luma, LumaBytes);
  VpcMd5Update (&Ctx, F->Chroma, ChromaBytes);
  VpcMd5Final (&Ctx, Digest);
  VpcMd5Hex (Digest, F->Md5Hex);
  Seg->Count++;
  return 1;
}

/* 解码器报 MF_E_TRANSFORM_STREAM_CHANGE 时，用解码器自己给的第一个 NV12 可用类型重设输出类型。
   手工拼的类型会被解码器改写成带真实对齐的版本；不重设就停在改类型这一拍。返回 1 = 重设成功，
   0 = 没有 NV12 类型或都被拒。*Offered 与 *Rejected 累加给出过的 NV12 类型个数与被拒的个数。 */
static int
VpmfReNegotiate (IMFTransform *Dec, unsigned *Offered, unsigned *Rejected)
{
  UINT i;

  for (i = 0u; i < 16u; i++) {
    IMFMediaType *Avail = NULL;
    GUID Sub;

    if (FAILED (Dec->lpVtbl->GetOutputAvailableType (Dec, 0u, i, &Avail)) || (Avail == NULL)) {
      break;
    }
    if (SUCCEEDED (Avail->lpVtbl->GetGUID (Avail, &MF_MT_SUBTYPE, &Sub)) &&
        (IsEqualGUID (&Sub, &MFVideoFormat_NV12) != 0)) {
      HRESULT Hr = Dec->lpVtbl->SetOutputType (Dec, 0u, Avail, 0u);

      (*Offered)++;
      Avail->lpVtbl->Release (Avail);
      if (SUCCEEDED (Hr)) {
        return 1;
      }
      (*Rejected)++;
    } else {
      Avail->lpVtbl->Release (Avail);
    }
  }
  return 0;
}

/* 取当前所有可取的输出帧，逐帧裁出 NV12 并算 MD5。返回 1 = 取完（NEED_MORE_INPUT），
   0 = 某一步失败（原因写 *Why）。重设输出类型最多 VPMF_STREAM_CHANGE_ROUNDS 轮。 */
static int
VpmfPullAll (VPMF_DEC *D, VPMF_SEGMENT *Seg, const char **Why)
{
  unsigned Changes = 0u;       /* 已重设输出类型的轮数 */
  unsigned Offered = 0u;       /* 解码器给出过的 NV12 类型个数 */
  unsigned Rejected = 0u;      /* 其中被 SetOutputType 拒掉的个数 */
  static char Reason[192];     /* 超限时的原因行，*Why 指向它 */

  for (;;) {
    MFT_OUTPUT_STREAM_INFO Info;
    MFT_OUTPUT_DATA_BUFFER Odb;
    IMFSample *Supplied = NULL;
    IMFMediaBuffer *Buf = NULL;
    DWORD Status = 0u;
    HRESULT hr;
    DWORD MinBytes = (DWORD)((size_t)Seg->Width * (size_t)Seg->Height * 3u / 2u);

    if (FAILED (D->Dec->lpVtbl->GetOutputStreamInfo (D->Dec, 0u, &Info))) {
      *Why = "GetOutputStreamInfo failed";
      return 0;
    }
    memset (&Odb, 0, sizeof (Odb));
    Odb.dwStreamID = 0u;
    if ((Info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0u) {
      if (FAILED (MFCreateSample (&Supplied))) {
        *Why = "MFCreateSample for an output frame failed";
        return 0;
      }
      if (FAILED (MFCreateMemoryBuffer ((Info.cbSize > MinBytes) ? Info.cbSize : MinBytes, &Buf))) {
        Supplied->lpVtbl->Release (Supplied);
        *Why = "MFCreateMemoryBuffer for an output frame failed";
        return 0;
      }
      (void)Supplied->lpVtbl->AddBuffer (Supplied, Buf);
      Buf->lpVtbl->Release (Buf);
      Odb.pSample = Supplied;
    }
    hr = D->Dec->lpVtbl->ProcessOutput (D->Dec, 0u, 1u, &Odb, &Status);
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
      if (Supplied != NULL) {
        Supplied->lpVtbl->Release (Supplied);
      }
      if ((Odb.pSample != NULL) && (Odb.pSample != Supplied)) {
        Odb.pSample->lpVtbl->Release (Odb.pSample);
      }
      if (Odb.pEvents != NULL) {
        Odb.pEvents->lpVtbl->Release (Odb.pEvents);
      }
      Changes++;
      if (Changes > VPMF_STREAM_CHANGE_ROUNDS) {
        snprintf (Reason, sizeof (Reason),
                  "the decoder asked to change its output type %u time(s): %u NV12 type(s) offered, %u "
                  "rejected by SetOutputType; giving up after %u rounds",
                  Changes, Offered, Rejected, (unsigned)VPMF_STREAM_CHANGE_ROUNDS);
        *Why = Reason;
        return 0;
      }
      (void)VpmfReNegotiate (D->Dec, &Offered, &Rejected);
      continue;
    }
    if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
      if (Supplied != NULL) {
        Supplied->lpVtbl->Release (Supplied);
      }
      if ((Odb.pSample != NULL) && (Odb.pSample != Supplied)) {
        Odb.pSample->lpVtbl->Release (Odb.pSample);
      }
      if (Odb.pEvents != NULL) {
        Odb.pEvents->lpVtbl->Release (Odb.pEvents);
      }
      return 1;
    }
    if (FAILED (hr) || (Odb.pSample == NULL)) {
      if (Supplied != NULL) {
        Supplied->lpVtbl->Release (Supplied);
      }
      *Why = "ProcessOutput of a decoded frame failed";
      return 0;
    }
    {
      int Ok = VpmfFrameAlloc (D, Odb.pSample, Seg, Why);

      if ((Supplied != NULL) && (Supplied != Odb.pSample)) {
        Supplied->lpVtbl->Release (Supplied);
      }
      Odb.pSample->lpVtbl->Release (Odb.pSample);
      if (Odb.pEvents != NULL) {
        Odb.pEvents->lpVtbl->Release (Odb.pEvents);
      }
      if (Ok == 0) {
        return 0;
      }
    }
  }
}

/* 传入一个起始码格式的访问单元样本；回 ProcessInput 的 HRESULT。 */
static HRESULT
VpmfFeedOne (VPMF_DEC *D, const uint8_t *Data, size_t Bytes, int64_t Ticks)
{
  IMFSample *s = NULL;
  IMFMediaBuffer *b = NULL;
  BYTE *p = NULL;
  HRESULT hr;

  hr = MFCreateSample (&s);
  if (FAILED (hr)) {
    return hr;
  }
  hr = MFCreateMemoryBuffer ((DWORD)Bytes, &b);
  if (FAILED (hr)) {
    s->lpVtbl->Release (s);
    return hr;
  }
  hr = b->lpVtbl->Lock (b, &p, NULL, NULL);
  if (FAILED (hr)) {
    b->lpVtbl->Release (b);
    s->lpVtbl->Release (s);
    return hr;
  }
  memcpy (p, Data, Bytes);
  (void)b->lpVtbl->Unlock (b);
  (void)b->lpVtbl->SetCurrentLength (b, (DWORD)Bytes);
  (void)s->lpVtbl->AddBuffer (s, b);
  b->lpVtbl->Release (b);
  (void)s->lpVtbl->SetSampleTime (s, (LONGLONG)Ticks);
  (void)s->lpVtbl->SetSampleDuration (s, 333333);
  hr = D->Dec->lpVtbl->ProcessInput (D->Dec, 0u, s, 0u);
  s->lpVtbl->Release (s);
  return hr;
}

/* 解一段 Annex B 码流，逐帧裁出 NV12 与 MD5 写进 Out。边界靠片头的 first_mb_in_slice 定：一个图像
   一个访问单元，传入完就取一次输出，最后 DRAIN 再取尽。Out 里的缓冲由调用方用 VpmfFreeSegment 释放。
   返回 S_OK 或失败的 HRESULT，原因写 *Why。 */
static HRESULT
VpmfDecode (VPMF_DEC *D, const uint8_t *Stream, size_t Bytes, uint32_t Width, uint32_t Height, VPMF_SEGMENT *Out,
            const char **Why)
{
  uint8_t *Rbsp = NULL;
  size_t Pos = 0u;
  size_t AuStart = 0u;
  int AuHasSlice = 0;
  int64_t AuIndex = 0;
  VPH_NAL Nal;
  HRESULT hr;

  memset (Out, 0, sizeof (*Out));
  Out->Width  = Width;
  Out->Height = Height;
  hr = VpmfSetTypes (D, Width, Height, Why);
  if (FAILED (hr)) {
    return hr;
  }
  Rbsp = (uint8_t *)malloc ((Bytes != 0u) ? Bytes : 1u);
  if (Rbsp == NULL) {
    *Why = "the slice-header scratch buffer could not be allocated";
    return E_OUTOFMEMORY;
  }
  while (VphNextNal (Stream, Bytes, &Pos, &Nal)) {
    uint32_t Type = (uint32_t)(Stream[Nal.Header] & 0x1Fu);

    if ((Type == 1u) || (Type == 5u)) {
      size_t PayloadBytes = (Nal.End > Nal.Payload) ? (Nal.End - Nal.Payload) : 0u;
      size_t RbspBytes = 0u;
      uint32_t FirstMb = 0u;
      VPH_BITS Bits;

      if (VphUnescape (Stream + Nal.Payload, PayloadBytes, Rbsp, Bytes, &RbspBytes) == VPH_OK) {
        VphBitsInit (&Bits, Rbsp, RbspBytes);
        FirstMb = VphReadUe (&Bits);
      }
      if ((AuHasSlice != 0) && (FirstMb == 0u)) {
        size_t Len = Nal.StartCode - AuStart;

        if (Len != 0u) {
          hr = VpmfFeedOne (D, Stream + AuStart, Len, AuIndex * 333333);
          if (FAILED (hr)) {
            *Why = "ProcessInput of an access-unit sample failed";
            free (Rbsp);
            return hr;
          }
        }
        AuIndex++;
        if (VpmfPullAll (D, Out, Why) == 0) {
          free (Rbsp);
          return E_FAIL;
        }
        AuStart = Nal.StartCode;
      }
      AuHasSlice = 1;
    }
  }
  if ((AuHasSlice != 0) && (Bytes > AuStart)) {
    hr = VpmfFeedOne (D, Stream + AuStart, Bytes - AuStart, AuIndex * 333333);
    if (FAILED (hr)) {
      *Why = "ProcessInput of the last access-unit sample failed";
      free (Rbsp);
      return hr;
    }
  }
  (void)D->Dec->lpVtbl->ProcessMessage (D->Dec, MFT_MESSAGE_COMMAND_DRAIN, 0u);
  free (Rbsp);
  if (VpmfPullAll (D, Out, Why) == 0) {
    return E_FAIL;
  }
  return S_OK;
}

#endif /* VENCPROBE_MF_H */
