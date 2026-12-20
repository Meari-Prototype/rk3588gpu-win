/*
 * gpu-win/mesa/tests/hmftprobe/hmftreg.h：两个硬件视频编码 MFT 的注册数据与取值函数。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-ENC-REG
 *
 * 用途：探针 hmftprobe 用它生成驱动包的注册片段，端到端探针 hmftenc 用它激活与核对同一对 MFT，
 * 两处取同一份表，注册值与 DLL 里的类工厂不会不一致。注册值的格式与位置见
 * docs/video/encode/registration/，系统规则见同目录 platform.md。
 *
 * 用法：包含本文件之前先 #define COBJMACROS（照 hmftprobe.c 与 hmftenc.c 的做法）；本文件按
 * 内存次序复制 GUID，得到的字节就是注册表与 INF 里二进制值的字节。
 *
 * 本文件只读，不写注册表。
 */
#ifndef HMFTREG_H
#define HMFTREG_H

#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <stdio.h>
#include <string.h>

/* 上游前端注册时写的厂商号的值；本驱动改为下面的注册厂商号，理由见 platform.md 的"按适配器枚举"。 */
#define HMFT_UPSTREAM_VENDOR_ID L"VEN_1414"

/* 本驱动的注册厂商号：开发板上的 GPU 适配器 DXGI VendorId 是 0x50434B52（开发板实测）。 */
#define HMFT_VENDOR_ID L"VEN_50434B52"

/* 注册标志：说明页规定注册时同步、异步、硬件三个标志互斥，硬件编码器只写硬件标志。
 * [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:127] */
#define HMFT_REGISTER_FLAGS MFT_ENUM_FLAG_HARDWARE

/* MF_SA_D3D12_AWARE 定义在 mfd3d12.h；该头依赖 D3D12 的类型，这里按它的取值单独定义一份。
 * [SDK: mfd3d12.h] */
static const GUID HmftSaD3d12Aware = {0x77f0bacb, 0x17a8, 0x4a50, {0x9a, 0x7d, 0xa5, 0xcc, 0x09, 0xd3, 0x9d, 0x44}};

/* 一个编码 MFT 的注册数据。
 * clsid、friendly、outputSubtype 出自上游源码；regName、regNameX86 与三份实体名是本项目驱动包里的文件名。 */
typedef struct HmftCodec {
  const char *name;          /* 命令行的 -codec 取值 */
  GUID clsid;                /* 类 CLSID；DLL 的类工厂只认它 [参考: mesa/src/gallium/targets/mediafoundation/dllmain.cpp:37,41] */
  const WCHAR *friendly;     /* 友好名，也是 MFT_FRIENDLY_NAME_Attribute 与注册时 URL 属性的值 */
  const char *upstreamDll;   /* 上游产物名 [参考: mesa/src/gallium/targets/mediafoundation/meson.build:56] */
  const char *regName;       /* 64 位视图的注册名：COM 类的 InprocServer32 指向它（ARM64X 垫片） */
  const char *regNameX86;    /* 32 位视图的注册名：32 位 COM 类的 InprocServer32 指向它（纯 x86 实体） */
  const char *entityArm64;   /* 垫片的原生视图装载的实体 */
  const char *entityX64;     /* 垫片的 ARM64EC 视图装载的实体 */
  const GUID *outputSubtype; /* 输出子类型 [参考: mesa/src/gallium/frontends/mediafoundation/hmft_entrypoints.cpp:57-60] */
} HmftCodec;

/* 输入类型三种，次序照上游 [参考: mesa/src/gallium/frontends/mediafoundation/hmft_entrypoints.cpp:64-66]：
 * NV12、P010、AYUV。 */
#define HMFT_INPUT_TYPE_COUNT 3

/* 两个编码的表。CLSID 与友好名出自上游 dllmain.cpp 的 H.264、HEVC 两支；AV1 一支本驱动不编，
 * 不列在这里。输入类型、输出类型与四个属性见 HmftFillInputTypes、HmftBuildAttributes。 */
static const HmftCodec HmftCodecs[] = {
  {
    "h264",
    {0x8994db7c, 0x288a, 0x4c62, {0xa1, 0x36, 0xa3, 0xc3, 0xc2, 0xa2, 0x08, 0xa8}},
    L"Microsoft AVC DX12 Encoder HMFT",
    "msh264enchmft.dll",
    "rk3588gpu_hmft_h264.dll",
    "rk3588gpu_hmft_h264_x86.dll",
    "rk3588gpu_hmft_h264_arm64.dll",
    "rk3588gpu_hmft_h264_x64.dll",
    &MFVideoFormat_H264,
  },
  {
    "hevc",
    {0xe7ffb8eb, 0xfa0b, 0x4fb0, {0xac, 0xdf, 0x12, 0x02, 0xf6, 0x63, 0xcd, 0xe5}},
    L"Microsoft HEVC DX12 Encoder HMFT",
    "msh265enchmft.dll",
    "rk3588gpu_hmft_hevc.dll",
    "rk3588gpu_hmft_hevc_x86.dll",
    "rk3588gpu_hmft_hevc_arm64.dll",
    "rk3588gpu_hmft_hevc_x64.dll",
    &MFVideoFormat_HEVC,
  },
};
#define HMFT_CODEC_COUNT (sizeof(HmftCodecs) / sizeof(HmftCodecs[0]))

/* 三种输入类型。 */
static inline void
HmftFillInputTypes(MFT_REGISTER_TYPE_INFO types[HMFT_INPUT_TYPE_COUNT])
{
  types[0].guidMajorType = MFMediaType_Video;
  types[0].guidSubtype = MFVideoFormat_NV12;
  types[1].guidMajorType = MFMediaType_Video;
  types[1].guidSubtype = MFVideoFormat_P010;
  types[2].guidMajorType = MFMediaType_Video;
  types[2].guidSubtype = MFVideoFormat_AYUV;
}

/* 一种编码的输出类型。 */
static inline void
HmftFillOutputType(const HmftCodec *codec, MFT_REGISTER_TYPE_INFO *type)
{
  type->guidMajorType = MFMediaType_Video;
  type->guidSubtype = *codec->outputSubtype;
}

/* 把 count 个类型写进 buf，返回字节数。MFT_REGISTER_TYPE_INFO 是两个 GUID，按内存次序写出；
 * 注册值的类型数组就是这段字节。buf 至少要有 count * sizeof(MFT_REGISTER_TYPE_INFO) 字节。 */
static inline UINT32
HmftTypesBytes(const MFT_REGISTER_TYPE_INFO *types, UINT32 count, UINT8 *buf)
{
  memcpy(buf, types, (size_t)count * sizeof(MFT_REGISTER_TYPE_INFO));
  return count * (UINT32)sizeof(MFT_REGISTER_TYPE_INFO);
}

/* 建一种编码的属性仓：厂商号、URL、D3D11 与 D3D12 两个 AWARE。次序照上游 RegisterMFT，只换厂商号
 * [参考: mesa/src/gallium/targets/mediafoundation/dllmain.cpp:108-114]。不写优先级：没有 OPM 证书时写了会让
 * ActivateObject 失败（见 platform.md 的"激活与优先级核验"）。成功时 *out 由调用者 Release。 */
static inline HRESULT
HmftBuildAttributes(const HmftCodec *codec, IMFAttributes **out)
{
  IMFAttributes *attrs = NULL;
  HRESULT hr = MFCreateAttributes(&attrs, 4);
  *out = NULL;
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetString(attrs, &MFT_ENUM_HARDWARE_VENDOR_ID_Attribute, HMFT_VENDOR_ID);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, codec->friendly);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &MF_SA_D3D11_AWARE, TRUE);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &HmftSaD3d12Aware, TRUE);
  if (FAILED(hr)) {
    if (attrs) IMFAttributes_Release(attrs);
    return hr;
  }
  *out = attrs;
  return S_OK;
}

/* 属性仓的序列化字节（注册值的 Attributes）。*blob 用 CoTaskMemAlloc 分配，调用者 CoTaskMemFree。 */
static inline HRESULT
HmftAttributesBlob(IMFAttributes *attrs, UINT8 **blob, UINT32 *size)
{
  UINT32 cb = 0;
  UINT8 *p;
  HRESULT hr = MFGetAttributesAsBlobSize(attrs, &cb);
  *blob = NULL;
  *size = 0;
  if (FAILED(hr)) return hr;
  p = (UINT8 *)CoTaskMemAlloc(cb);
  if (!p) return E_OUTOFMEMORY;
  hr = MFGetAttributesAsBlob(attrs, p, cb);
  if (FAILED(hr)) {
    CoTaskMemFree(p);
    return hr;
  }
  *blob = p;
  *size = cb;
  return S_OK;
}

/* CLSID 的小写、不带大括号形式：变换键与类别键里的键名。 */
static inline void
HmftClsidLower(const GUID *clsid, char *buf, size_t cb)
{
  WCHAR w[40];
  size_t i, n = 0;
  buf[0] = 0;
  if (StringFromGUID2(clsid, w, ARRAYSIZE(w)) <= 0 || cb < 2) return;
  /* w 形如 {8994DB7C-288A-4C62-A136-A3C3C2A208A8}；去掉两头的大括号，逐字转成小写。 */
  for (i = 1; w[i] && w[i] != L'}' && n + 1 < cb; i++) {
    WCHAR c = w[i];
    buf[n++] = (c >= L'A' && c <= L'Z') ? (char)(c - L'A' + L'a') : (char)c;
  }
  buf[n] = 0;
}

/* CLSID 的大写、带大括号形式：COM 类键名的写法。StringFromGUID2 的结果已经是大写带大括号，
 * 这里只转成窄字符串。 */
static inline void
HmftClsidUpper(const GUID *clsid, char *buf, size_t cb)
{
  WCHAR w[40];
  size_t i, n = 0;
  buf[0] = 0;
  if (StringFromGUID2(clsid, w, ARRAYSIZE(w)) <= 0 || cb < 2) return;
  for (i = 0; w[i] && n + 1 < cb; i++) buf[n++] = (char)w[i];
  buf[n] = 0;
}

#endif /* HMFTREG_H */
