/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_wic.h：JPEG 各组用系统解码器做的平面解码。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 用途：把一张 JPEG 码流交给 Windows 的系统 JPEG 解码器（WIC），经
 * IWICPlanarBitmapSourceTransform 解成 8bppY、8bppCb、8bppCr 三个平面，色度保持
 * 4:2:0 不上采样（WICPlanarOptionsPreserveSubsampling），三个平面与参照平面逐平面
 * 算 PSNR（vencprobe_core.h 的 VpcPsnr）。只由 vencprobe.c 包含，放在 <initguid.h>
 * 之后；不进 vencprobe_test（单测不调系统接口）。
 *
 * COM 约束：只经 CoCreateInstance 与接口方法用 WIC，不调 windowscodecs.dll 的导出
 * 函数，也不链它的导入库（不改 build-tests.ps1）。接口 IID（IWICImagingFactory 与
 * IWICPlanarBitmapSourceTransform）定义在 windowscodecs.lib 里，本头用 DEFINE_GUID
 * 本地定义（名字加 VPJ_ 前缀，值与 SDK wincodec.h 的 MIDL_INTERFACE 串逐字相同）；
 * CLSID_WICImagingFactory、GUID_ContainerFormatJpeg 与三个 8bpp 像素格式 GUID 是
 * wincodec.h 里的 DEFINE_GUID，因为 vencprobe.c 在最前面包含了 <initguid.h>，它们在
 * 本翻译单元里就有定义。COM 的初始化在函数内做：S_FALSE（别的初始化在先）与
 * RPC_E_CHANGED_MODE（线程已是别的套间模型）正常继续，只有本函数初始化成功时才
 * CoUninitialize。
 *
 * 解码次序照 WIC 文档 jpeg-ycbcr-support.md 的"IWICPlanarBitmapSourceTransform"一节：
 * CoInitializeEx → CoCreateInstance(CLSID_WICImagingFactory) → CreateStream →
 * InitializeFromMemory → CreateDecoderFromStream（厂商 GUID 填 NULL）→
 * GetContainerFormat 必须是 JPEG → GetFrame(0) → GetSize →
 * QueryInterface(IWICPlanarBitmapSourceTransform) → DoesSupportTransform（旋转 0、
 * PreserveSubsampling、三个 8bpp 格式）且返回的三个平面是 W x H 与 ceil(W/2) x
 * ceil(H/2) 两种 → CopyPixels（prcSource 为 NULL，整幅）。每一步失败都写出步骤名与
 * HRESULT，函数返回 0；成功返回 1 并把三个平面交给出参（本函数 malloc，VpjPlanesFree
 * 释放）。
 */

#ifndef VENCPROBE_WIC_H
#define VENCPROBE_WIC_H

#ifndef COBJMACROS
#define COBJMACROS       /* C 里经 IWICImagingFactory_CreateStream 一类宏调 COM 方法 */
#endif
#include <wincodec.h>

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 接口 IID 本地定义：值与 wincodec.h 的 MIDL_INTERFACE 串逐字相同（IID_IWICImagingFactory
 * 是 {ec5ec8a9-c395-4314-9c77-54d7a935ff70}，IID_IWICPlanarBitmapSourceTransform 是
 * {3AFF9CCE-BE95-4303-B927-E7D16FF4A613}）。定义在 windowscodecs.lib，本程序不链它。 */
DEFINE_GUID (VPJ_IID_IWICImagingFactory, 0xec5ec8a9, 0xc395, 0x4314, 0x9c, 0x77, 0x54, 0xd7, 0xa9,
             0x35, 0xff, 0x70);
DEFINE_GUID (VPJ_IID_IWICPlanarBitmapSourceTransform, 0x3aff9cce, 0xbe95, 0x4303, 0xb9, 0x27, 0xe7,
             0xd1, 0x6f, 0xf4, 0xa6, 0x13);

/* ---- 类型 -------------------------------------------------------------------------------------------------------- */

/*
 * 解出的三个平面。Y 是 W x H、Cb 与 Cr 是 CbW x CbH（4:2:0 保持子采样：ceil(W/2) x
 * ceil(H/2)），各自的行距等于自己的宽（DoesSupportTransform 返回的描述值）。
 */
typedef struct {
  uint32_t W;                          /* 亮度平面的宽 */
  uint32_t H;                          /* 亮度平面的高 */
  uint32_t CbW;                        /* 色度平面的宽 */
  uint32_t CbH;                        /* 色度平面的高 */
  uint8_t *Y;                          /* W x H */
  uint8_t *Cb;                         /* CbW x CbH */
  uint8_t *Cr;                         /* CbW x CbH */
} VPJ_PLANES;

static inline void
VpjPlanesFree (VPJ_PLANES *P)
{
  free (P->Y);
  free (P->Cb);
  free (P->Cr);
  memset (P, 0, sizeof (*P));
}

/* ---- 解码 -------------------------------------------------------------------------------------------------------- */

static inline int
VpjWicFail (char *Why, size_t Cap, const char *Fmt, ...)
{
  va_list Ap;

  if ((Why != NULL) && (Cap > 0u)) {
    va_start (Ap, Fmt);
    vsnprintf (Why, Cap, Fmt, Ap);
    va_end (Ap);
  }
  return 0;
}

/*
 * 解一张 JPEG 的三个平面。Jpg 是整张码流（SOI 到 EOI）；Out 的三个平面由本函数
 * malloc，调用方用 VpjPlanesFree 释放。返回 1 = 成功；返回 0 = 失败，Why（可省）
 * 写出步骤名与 HRESULT 或期望值。
 */
static inline int
VpjWicDecode (const uint8_t *Jpg, size_t Bytes, VPJ_PLANES *Out, char *Why, size_t Cap)
{
  IWICImagingFactory             *Fac = NULL;
  IWICStream                     *Stm = NULL;
  IWICBitmapDecoder              *Dec = NULL;
  IWICBitmapFrameDecode          *Fr = NULL;
  IWICPlanarBitmapSourceTransform *Pl = NULL;
  WICPixelFormatGUID Fmt[3] = { GUID_WICPixelFormat8bppY, GUID_WICPixelFormat8bppCb,
                                GUID_WICPixelFormat8bppCr };
  WICBitmapPlaneDescription Desc[3];
  WICBitmapPlane    Plane[3];
  GUID              Container;
  UINT              W = 0u;
  UINT              H = 0u;
  BOOL              Supported = FALSE;
  HRESULT           hr;
  int               ComInit = 0;
  int               Ok = 0;
  UINT              i;

  memset (Out, 0, sizeof (*Out));
  memset (Desc, 0, sizeof (Desc));
  memset (Plane, 0, sizeof (Plane));
  if ((Why != NULL) && (Cap > 0u)) {
    Why[0] = '\0';
  }

  /* COM 的初始化照 VpRunSelfTest 的做法：S_FALSE（别的初始化在先）与
     RPC_E_CHANGED_MODE（线程已是别的套间模型）正常继续，只有本函数初始化成功
     （S_OK）时才 CoUninitialize。 */
  hr = CoInitializeEx (NULL, COINIT_MULTITHREADED);
  if (hr == RPC_E_CHANGED_MODE) {
    /* 继续用线程现有的套间。 */
  } else if (SUCCEEDED (hr)) {
    ComInit = (hr == S_OK) ? 1 : 0;
  } else {
    return VpjWicFail (Why, Cap, "CoInitializeEx(COINIT_MULTITHREADED) failed hr=0x%08lx",
                       (unsigned long)hr);
  }

  hr = CoCreateInstance (&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                         &VPJ_IID_IWICImagingFactory, (void **)&Fac);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "CoCreateInstance(CLSID_WICImagingFactory) failed hr=0x%08lx",
                (unsigned long)hr);
    goto done;
  }

  /* 码流交给 WIC 自己的流对象：InitializeFromMemory 只读这块内存，解码期间要有效。 */
  hr = IWICImagingFactory_CreateStream (Fac, &Stm);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "IWICImagingFactory::CreateStream failed hr=0x%08lx", (unsigned long)hr);
    goto done;
  }
  hr = IWICStream_InitializeFromMemory (Stm, (BYTE *)Jpg, (DWORD)Bytes);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "IWICStream::InitializeFromMemory failed hr=0x%08lx", (unsigned long)hr);
    goto done;
  }

  /* 厂商 GUID 填 NULL：用 WIC 按容器格式挑系统解码器。 */
  hr = IWICImagingFactory_CreateDecoderFromStream (Fac, (IStream *)Stm, NULL,
                                                   WICDecodeMetadataCacheOnDemand, &Dec);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "IWICImagingFactory::CreateDecoderFromStream failed hr=0x%08lx",
                (unsigned long)hr);
    goto done;
  }

  /* 容器必须是 JPEG：平面接口是 JPEG 解码器的实现，别的解码器没有。 */
  hr = IWICBitmapDecoder_GetContainerFormat (Dec, &Container);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "IWICBitmapDecoder::GetContainerFormat failed hr=0x%08lx",
                (unsigned long)hr);
    goto done;
  }
  if (!IsEqualGUID (&Container, &GUID_ContainerFormatJpeg)) {
    VpjWicFail (Why, Cap, "container format is {%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}, "
                          "expected the JPEG container",
                (unsigned long)Container.Data1, (unsigned)Container.Data2, (unsigned)Container.Data3,
                (unsigned)Container.Data4[0], (unsigned)Container.Data4[1],
                (unsigned)Container.Data4[2], (unsigned)Container.Data4[3],
                (unsigned)Container.Data4[4], (unsigned)Container.Data4[5],
                (unsigned)Container.Data4[6], (unsigned)Container.Data4[7]);
    goto done;
  }

  hr = IWICBitmapDecoder_GetFrame (Dec, 0, &Fr);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "IWICBitmapDecoder::GetFrame(0) failed hr=0x%08lx", (unsigned long)hr);
    goto done;
  }
  hr = IWICBitmapFrameDecode_GetSize (Fr, &W, &H);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "IWICBitmapFrameDecode::GetSize failed hr=0x%08lx", (unsigned long)hr);
    goto done;
  }

  /* 平面接口从帧对象的 QueryInterface 取（jpeg-ycbcr-support.md：它挂在 JPEG 解码器的
     IWICBitmapFrameDecode 实现上）。 */
  hr = IWICBitmapFrameDecode_QueryInterface (Fr, &VPJ_IID_IWICPlanarBitmapSourceTransform,
                                             (void **)&Pl);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "QueryInterface(IWICPlanarBitmapSourceTransform) on frame failed "
                          "hr=0x%08lx (the JPEG decoder does not expose planar access)",
                (unsigned long)hr);
    goto done;
  }

  /* 先问支持再取数据（文档要求）：旋转 0、色度保持 4:2:0、三个 8bpp 格式。 */
  hr = IWICPlanarBitmapSourceTransform_DoesSupportTransform (Pl, &W, &H, WICBitmapTransformRotate0,
                                                             WICPlanarOptionsPreserveSubsampling,
                                                             Fmt, Desc, 3, &Supported);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "IWICPlanarBitmapSourceTransform::DoesSupportTransform failed "
                          "hr=0x%08lx (frame %ux%u)", (unsigned long)hr, (unsigned)W, (unsigned)H);
    goto done;
  }
  if (!Supported) {
    VpjWicFail (Why, Cap, "the JPEG decoder does not support planar 8bpp Y/Cb/Cr output with "
                          "PreserveSubsampling (frame %ux%u)", (unsigned)W, (unsigned)H);
    goto done;
  }

  /* 返回的平面描述必须就是全幅与 4:2:0 的两种尺寸：亮度 W x H、色度 ceil(W/2) x
     ceil(H/2)。不一样时按失败处理（缓冲与 PSNR 的参照都装不下）。 */
  if ((Desc[0].Width != W) || (Desc[0].Height != H) ||
      (Desc[1].Width != (W + 1u) / 2u) || (Desc[1].Height != (H + 1u) / 2u) ||
      (Desc[2].Width != (W + 1u) / 2u) || (Desc[2].Height != (H + 1u) / 2u)) {
    VpjWicFail (Why, Cap, "plane descriptions are %ux%u %ux%u %ux%u, expected %ux%u and two of "
                          "%ux%u", (unsigned)Desc[0].Width, (unsigned)Desc[0].Height,
                (unsigned)Desc[1].Width, (unsigned)Desc[1].Height,
                (unsigned)Desc[2].Width, (unsigned)Desc[2].Height,
                (unsigned)W, (unsigned)H, (unsigned)((W + 1u) / 2u), (unsigned)((H + 1u) / 2u));
    goto done;
  }

  for (i = 0; i < 3u; i++) {
    Plane[i].Format       = Fmt[i];
    Plane[i].cbStride     = Desc[i].Width;
    Plane[i].cbBufferSize = Desc[i].Width * Desc[i].Height;
    Plane[i].pbBuffer     = (BYTE *)malloc (Plane[i].cbBufferSize);
    if (Plane[i].pbBuffer == NULL) {
      VpjWicFail (Why, Cap, "out of memory for plane %u (%u byte(s))", (unsigned)i,
                  (unsigned)Plane[i].cbBufferSize);
      goto done;
    }
  }

  /* 整幅：prcSource 为 NULL。uiWidth 与 uiHeight 是 DoesSupportTransform 返回的值。 */
  hr = IWICPlanarBitmapSourceTransform_CopyPixels (Pl, NULL, W, H, WICBitmapTransformRotate0,
                                                   WICPlanarOptionsPreserveSubsampling, Plane, 3);
  if (FAILED (hr)) {
    VpjWicFail (Why, Cap, "IWICPlanarBitmapSourceTransform::CopyPixels failed hr=0x%08lx",
                (unsigned long)hr);
    goto done;
  }

  Out->W   = (uint32_t)W;
  Out->H   = (uint32_t)H;
  Out->CbW = (uint32_t)Desc[1].Width;
  Out->CbH = (uint32_t)Desc[1].Height;
  Out->Y   = Plane[0].pbBuffer;
  Out->Cb  = Plane[1].pbBuffer;
  Out->Cr  = Plane[2].pbBuffer;
  Ok = 1;

done:
  if (Ok == 0) {
    for (i = 0; i < 3u; i++) {
      free (Plane[i].pbBuffer);
    }
  }
  if (Pl != NULL) {
    IWICPlanarBitmapSourceTransform_Release (Pl);
  }
  if (Fr != NULL) {
    IWICBitmapFrameDecode_Release (Fr);
  }
  if (Dec != NULL) {
    IWICBitmapDecoder_Release (Dec);
  }
  if (Stm != NULL) {
    IWICStream_Release (Stm);
  }
  if (Fac != NULL) {
    IWICImagingFactory_Release (Fac);
  }
  if (ComInit != 0) {
    CoUninitialize ();
  }
  return Ok;
}

#endif /* VENCPROBE_WIC_H */
