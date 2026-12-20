/*
 * gpu-win/mesa/tests/vdecprobe/vdecvecgen_hevc.h：vdecvecgen -hevc 的 HEVC 向量生成。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 向量来源是本机的两家硬件 HEVC 编码器 MFT（NVIDIA {966F107C-...} 与 Intel
 * {BC10864D-...}，异步 MFT）：按 CLSID 从 MFTEnumEx 的硬件编码器里找，先置
 * MF_TRANSFORM_ASYNC_UNLOCK，再交它所属适配器上的 IMFDXGIDeviceManager。适配器按
 * MFT_ENUM_HARDWARE_VENDOR_ID_Attribute 的 VEN_10DE / VEN_8086 找。输入是
 * vdecprobe_gen.h 的源图样（VpgVecLuma、VpgVecCb、VpgVecCr）：8 位段用 NV12，
 * 10 位段用 P010（8 位样值左移 8 位，即 10 位样值左移 6 位）。
 *
 * 三段的参数见 VDVH_CONFIG：hevc-main-320x240（NVIDIA，8 帧，8 位）、
 * hevc-main-1280x720（Intel，8 帧，8 位，B 帧与每帧 2 片）、
 * hevc-main10-320x240（NVIDIA，6 帧，Main10、P010）。一家编码器建不起来时用另一家出
 * 全部三段；两家都建不起来或都编不出 Main10 时由调用方按"停下来"处理。
 *
 * 参照是两块显卡（NVIDIA 与 Intel）的 D3D11 HEVC 解码器各解一遍：8 位段输出 NV12、
 * 10 位段输出 P010。每帧的 DXVA 结构由 vdecprobe_hevc.h 的解析、POC、参考集与 DPB
 * 接口推出；每帧解码前按本帧的 RPS 移出 DPB 里不再引用的图、RefPicList 只收"用于本帧"
 * 的项，规则与一致性码流路径共用 vdecprobe_hevcdpb.h 的 VcfHevcDpbForFrame。再按 D3D11
 * 的视频解码接口提交（GetDecoderBuffer 填压好的片段，再 SubmitDecoderBuffers）。逐个显示帧对
 * 裁剪后的 Y 平面与 UV 平面依次算 CRC32（多项式
 * 0xEDB88320；10 位按 P010 的 16 位小端字节），两家必须相同；亮度另与源图样逐宏块比
 * （VpgVecLumaDiff，10 位取 P010 样值的高 8 位），有宏块平均绝对差超过 VPG_VEC_MB_LIMIT
 * 时不写头文件、退出码 1。出错时写出哪一段、哪一帧。
 *
 * 生成的 vdecprobe_hevc_vectors.h 每帧给这一帧要提交的码流（三字节起始码、只在片段
 * NAL）、尺寸、profile 与位深、显示次序与参照 CRC32，并给出这一帧的 DXVA_PicParams_HEVC、
 * 可选的 DXVA_Qmatrix_HEVC 与 DXVA_Slice_HEVC_Short。DXVA 的两个结构含位域，生成成字节
 * 数组，使用方按 sizeof 重组成结构，不依赖编译器的字段次序。
 *
 * 程序不开窗口，不绘制，不写注册表，不改系统设置；输出只有生成的头文件与 stdout。
 * 生成的头文件只含数据、生成命令、编码器与解码器的 DLL 版本，不含时间；同一台机器连续
 * 运行两次一般得到相同内容（硬件编码器两次出码不同时由调用方记进回复，不阻塞）。
 */

#ifndef VDECVECGEN_HEVC_H
#define VDECVECGEN_HEVC_H

#include <initguid.h>
#include <dxgi.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mfobjects.h>
#include <mferror.h>
#include <codecapi.h>
#include <strmif.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vdecprobe_hevc.h"
#include "vdecprobe_hevcdpb.h"
#include "vdecprobe_gen.h"

/* CLSID 与媒体子类型。wmcodecdsp.h/mfapi.h 只声明符号，这里按头文件的值写出，避免多链
 * 导入库。 */
static const CLSID k_vdvhNvEncoder = {
  0x966F107C, 0x8EA2, 0x425D, { 0xB8, 0x22, 0xE4, 0xA7, 0x1B, 0xEF, 0x01, 0xD7 }
};
static const CLSID k_vdvhIntelEncoder = {
  0xBC10864D, 0x2B34, 0x408F, { 0x91, 0x2A, 0x10, 0x2B, 0x1B, 0x86, 0x7B, 0x6C }
};
static const GUID k_vdvhHevc = {
  0x43564548, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 }
};
static const GUID k_vdvhP010 = {
  0x30313050, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 }
};
/* DXVA_NoEncrypt 在 uuid.lib 里；这里按 dxva.h 的值写出，vdecvecgen 不多链 dxva2.lib。 */
static const GUID k_vdvhNoEncrypt = {
  0x1b81beD0, 0xa0c7, 0x11d3, { 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 }
};
/* ICodecAPI 的属性 GUID 按 codecapi.h 的值写出（与 vdecvecgen.c 的 H.264 路径同值）。 */
static const GUID k_vdvhBpicture = {
  0x8d390aac, 0xdc5c, 0x4200, { 0xb5, 0x7f, 0x81, 0x4d, 0x04, 0xba, 0xba, 0xb2 }
};
static const GUID k_vdvhRateControl = {
  0x1c0608e9, 0x370c, 0x4710, { 0x8a, 0x58, 0xcb, 0x61, 0x81, 0xc4, 0x24, 0x23 }
};
static const GUID k_vdvhQuality = {
  0xfcbf57a3, 0x7ea5, 0x4b0c, { 0x96, 0x44, 0x69, 0xb4, 0x0c, 0x39, 0xc3, 0x91 }
};
static const GUID k_vdvhQualityVsSpeed = {
  0x98332df8, 0x03cd, 0x476b, { 0x89, 0xfa, 0x3f, 0x9e, 0x44, 0x2d, 0xec, 0x9f }
};
static const GUID k_vdvhEncodeQp = {
  0x2cb5696b, 0x23fb, 0x4ce1, { 0xa0, 0xf9, 0xef, 0x5b, 0x90, 0xfd, 0x55, 0xca }
};
static const GUID k_vdvhSliceMode = {
  0xe9e782ef, 0x5f18, 0x44c9, { 0xa9, 0x0b, 0xe9, 0xc3, 0xc2, 0xc1, 0x7b, 0x0b }
};
static const GUID k_vdvhSliceSize = {
  0x92f51df3, 0x07a5, 0x4172, { 0xae, 0xfe, 0xc6, 0x9c, 0xa3, 0xb6, 0x0e, 0x35 }
};

#define VDVH_MAX_FRAMES      64u  /* 一段的帧数上界 */
#define VDVH_MAX_NALS      4096u  /* 一段的 NAL 数上界 */
#define VDVH_SURFACES       17u   /* 表面池上限，与探针的 HPHE_SURFACE_POOL 相同 */
#define VDVH_ALIGN         128u  /* HEVC 解码表面按 128 对齐（FFmpeg 的 d3d11va 同一做法） */

typedef BOOL (WINAPI *VDVH_PFN_D3D11CREATE) (IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                              const D3D_FEATURE_LEVEL *, UINT, UINT,
                                              ID3D11Device **, D3D_FEATURE_LEVEL *,
                                              ID3D11DeviceContext **);
typedef HRESULT (WINAPI *VDVH_PFN_DXGIFACTORY) (REFIID, void **);

static VDVH_PFN_D3D11CREATE k_vdvhD3D11Create;
static VDVH_PFN_DXGIFACTORY  k_vdvhCreateFactory;

/* 一段的编码参数。Encoder 是首选编码器（0 NVIDIA、1 Intel）；输入位深由 BitDepth 决定。 */
typedef struct {
  const char *Name;
  uint32_t    Width;
  uint32_t    Height;
  uint32_t    BitDepth;
  uint32_t    FrameCount;
  uint32_t    BPictureCount;
  uint32_t    SliceMode;   /* AVEncSliceControlMode；0 表示不设 */
  uint32_t    SliceSize;   /* 模式 2 时是每片的 CTB 行数 */
  uint32_t    Encoder;
} VDVH_CONFIG;

/* 一帧在生成头文件里的形态（解码顺序）。PicParams/Qmatrix 是字节数组（sizeof 见注释）。 */
typedef struct {
  uint32_t FrameType;
  uint32_t Display;
  uint32_t SliceCount;
  uint32_t UsesSpsRpsIndex;
  uint32_t InterRpsPrediction;
  uint32_t NumLongTermPics;
  uint32_t CtbLog2;
  uint32_t NumShortTermRps;
  uint32_t ScalingList;
  uint32_t Tiles;
  uint32_t Wpp;
  int32_t  Poc;
  uint32_t DecodeIndex;
  uint32_t Crc32;
  uint8_t *Data;
  size_t   Bytes;
  uint8_t *PicParams;
  uint8_t *Qmatrix;                  /* 没有时 NULL */
  DXVA_Slice_HEVC_Short *Slices;
} VDVH_FRAME;

/* 一段的生成结果；Display 是显示顺序的解码序号。 */
typedef struct {
  const VDVH_CONFIG *Cfg;
  uint32_t    ProfileIdc;
  uint32_t    BitDepth;
  uint32_t    Width;
  uint32_t    Height;
  uint32_t    CodedWidth;
  uint32_t    CodedHeight;
  uint32_t    CtbLog2;
  uint32_t    NumShortTermRps;
  uint32_t    ScalingList;
  uint32_t    Tiles;
  uint32_t    Wpp;
  uint8_t    *Params;                /* VPS + SPS + PPS，Annex B */
  size_t      ParamsBytes;
  VDVH_FRAME  Frames[VDVH_MAX_FRAMES];
  uint32_t    FrameCount;
  uint32_t    DisplayCount;
  uint32_t    Display[VDVH_MAX_FRAMES];
  VPG_VEC_DIFF Diff[VDVH_MAX_FRAMES];  /* 显示顺序，两家参照里较差的那一份 */
} VDVH_SEGMENT;

/* D3D11 解码器的一次会话。 */
typedef struct {
  IDXGIAdapter1                *Adapter;
  ID3D11Device                 *Dev;
  ID3D11DeviceContext          *Ctx;
  ID3D11VideoDevice            *VideoDevice;
  ID3D11VideoContext           *VideoContext;
  ID3D11VideoDecoder           *Decoder;
  ID3D11Texture2D              *Texture[VDVH_SURFACES];
  ID3D11VideoDecoderOutputView  *View[VDVH_SURFACES];
  ID3D11Texture2D              *Stage;
  uint32_t CodedWidth;
  uint32_t CodedHeight;
  uint32_t BitDepth;
  uint32_t CropWidth;
  uint32_t CropHeight;
  GUID     Profile;
} VDVH_SESSION;

/* ---- 小工具 ------------------------------------------------------------------------------------------------------ */

static void
VdvhLoadD3D (void)
{
  HMODULE D3d;
  HMODULE Dxgi;

  if (k_vdvhD3D11Create != NULL) {
    return;
  }
  D3d  = LoadLibraryW (L"d3d11.dll");
  Dxgi = LoadLibraryW (L"dxgi.dll");
  if (D3d != NULL) {
    k_vdvhD3D11Create = (VDVH_PFN_D3D11CREATE)(void *)GetProcAddress (D3d, "D3D11CreateDevice");
  }
  if (Dxgi != NULL) {
    k_vdvhCreateFactory = (VDVH_PFN_DXGIFACTORY)(void *)GetProcAddress (Dxgi, "CreateDXGIFactory1");
  }
  if ((k_vdvhD3D11Create == NULL) || (k_vdvhCreateFactory == NULL)) {
    printf ("vdecvecgen: cannot load d3d11.dll/dxgi.dll (d3d11 %p, dxgi %p)\n",
            (void *)k_vdvhD3D11Create, (void *)k_vdvhCreateFactory);
  }
}

typedef LONG (WINAPI *VDVH_PFN_REG_GET_VALUE) (HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID,
                                               LPDWORD);

/* 按 CLSID 的 InprocServer32 取编码器 DLL 的路径与版本；StdName 是回退的 System32 文件名。 */
static void
VdvhClsidVersion (const CLSID *Clsid, const wchar_t *StdName, char *Out, size_t Cap)
{
  HMODULE Adv;
  VDVH_PFN_REG_GET_VALUE GetValue;
  wchar_t Guid[64];
  wchar_t Key[160];
  wchar_t Path[MAX_PATH];
  DWORD PathBytes = (DWORD)sizeof (Path);

  Out[0] = '\0';
  Adv = LoadLibraryW (L"advapi32.dll");
  GetValue = (Adv != NULL) ? (VDVH_PFN_REG_GET_VALUE)(void *)GetProcAddress (Adv, "RegGetValueW")
                           : NULL;
  if ((GetValue != NULL) && (StringFromGUID2 (Clsid, Guid, 64) != 0)) {
    (void)swprintf (Key, 160, L"CLSID\\%ls\\InprocServer32", Guid);
    Path[0] = L'\0';
    if ((GetValue (HKEY_CLASSES_ROOT, Key, NULL, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, NULL,
                   Path, &PathBytes) == ERROR_SUCCESS) && (Path[0] != L'\0')) {
      QueryDllVersion (Path, Out, Cap);
    }
  }
  if (Out[0] == '\0') {
    QueryDllVersion (StdName, Out, Cap);
  }
  if (Adv != NULL) {
    FreeLibrary (Adv);
  }
}

/* 已经加载进本进程的显卡用户态驱动 DLL 的版本（解码器没有注册表 CLSID）。 */
static void
VdvhLoadedVersion (const wchar_t *Dll, char *Out, size_t Cap)
{
  HMODULE Mod;
  wchar_t Path[MAX_PATH];

  Out[0] = '\0';
  Mod = GetModuleHandleW (Dll);
  if (Mod == NULL) {
    Mod = LoadLibraryW (Dll);
  }
  if ((Mod != NULL) && (GetModuleFileNameW (Mod, Path, MAX_PATH) != 0)) {
    QueryDllVersion (Path, Out, Cap);
  }
}


static void
VdvhPattern (uint8_t *Dst, uint32_t Width, uint32_t Height, uint32_t Frame, uint32_t BitDepth)
{
  uint32_t X;
  uint32_t Y;

  if (BitDepth >= 10u) {
    uint16_t *Luma = (uint16_t *)Dst;
    uint16_t *Chroma = (uint16_t *)(Dst + (size_t)Width * Height * 2u);

    for (Y = 0u; Y < Height; Y++) {
      for (X = 0u; X < Width; X++) {
        Luma[(size_t)Y * Width + X] = (uint16_t)((uint32_t)VpgVecLuma (X, Y, Width, Height, Frame) << 8);
      }
    }
    for (Y = 0u; Y < Height / 2u; Y++) {
      for (X = 0u; X < Width / 2u; X++) {
        Chroma[(size_t)Y * Width + 2u * X] = (uint16_t)((uint32_t)VpgVecCb (Frame) << 8);
        Chroma[(size_t)Y * Width + 2u * X + 1u] = (uint16_t)((uint32_t)VpgVecCr (Frame) << 8);
      }
    }
  } else {
    uint8_t *Luma = Dst;
    uint8_t *Chroma = Dst + (size_t)Width * Height;

    for (Y = 0u; Y < Height; Y++) {
      for (X = 0u; X < Width; X++) {
        Luma[(size_t)Y * Width + X] = VpgVecLuma (X, Y, Width, Height, Frame);
      }
    }
    for (Y = 0u; Y < Height / 2u; Y++) {
      for (X = 0u; X < Width / 2u; X++) {
        Chroma[(size_t)Y * Width + 2u * X] = VpgVecCb (Frame);
        Chroma[(size_t)Y * Width + 2u * X + 1u] = VpgVecCr (Frame);
      }
    }
  }
}

/* ---- 编码器 ------------------------------------------------------------------------------------------------------ */

/* 按 CLSID 找硬件编码器 MFT；同时核对厂商号与输入/输出子类型。 */
static IMFTransform *
VdvhFindEncoder (const VDVH_CONFIG *Cfg, const CLSID *Want, const GUID *Input)
{
  MFT_REGISTER_TYPE_INFO OutInfo;
  MFT_REGISTER_TYPE_INFO InInfo;
  IMFActivate **Acts = NULL;
  UINT32 Count = 0u;
  UINT32 I;
  IMFTransform *Found = NULL;

  if (Want == NULL) {
    return NULL;
  }
  memset (&OutInfo, 0, sizeof (OutInfo));
  memset (&InInfo, 0, sizeof (InInfo));
  OutInfo.guidMajorType = MFMediaType_Video;
  OutInfo.guidSubtype   = k_vdvhHevc;
  InInfo.guidMajorType  = MFMediaType_Video;
  InInfo.guidSubtype    = *Input;
  if (FAILED (MFTEnumEx (MFT_CATEGORY_VIDEO_ENCODER,
                         MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_ASYNCMFT |
                         MFT_ENUM_FLAG_SORTANDFILTER,
                         &InInfo, &OutInfo, &Acts, &Count))) {
    printf ("vdecvecgen: %s: MFTEnumEx (HEVC encoder) failed\n", Cfg->Name);
    return NULL;
  }
  for (I = 0u; I < Count; I++) {
    GUID Clsid = { 0 };
    WCHAR Vendor[64];
    UINT32 VendorBytes = 0u;

    Vendor[0] = L'\0';
    (void)IMFActivate_GetGUID (Acts[I], &MFT_TRANSFORM_CLSID_Attribute, &Clsid);
    (void)IMFActivate_GetString (Acts[I], &MFT_ENUM_HARDWARE_VENDOR_ID_Attribute, Vendor,
                                 (UINT32)(sizeof (Vendor) / sizeof (Vendor[0])), &VendorBytes);
    if ((Found == NULL) && (IsEqualGUID (&Clsid, Want) != 0)) {
      IMFTransform *Mft = NULL;

      if (SUCCEEDED (IMFActivate_ActivateObject (Acts[I], &IID_IMFTransform, (void **)&Mft)) &&
          (Mft != NULL)) {
        IMFAttributes *Attr = NULL;

        if (SUCCEEDED (IMFTransform_GetAttributes (Mft, &Attr)) && (Attr != NULL)) {
          (void)IMFAttributes_SetUINT32 (Attr, &MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
          IMFAttributes_Release (Attr);
        }
        Found = Mft;
      }
    }
    IMFActivate_Release (Acts[I]);
  }
  CoTaskMemFree (Acts);
  return Found;
}

/* 按厂商号取第一个适配器，在它上面建设备与设备管理器；硬件 MFT 只接受自己适配器上的
 * 设备管理器。 */
static IMFDXGIDeviceManager *
VdvhManagerForVendor (UINT32 VendorId)
{
  IDXGIFactory1 *Factory = NULL;
  IDXGIAdapter1 *Adapter = NULL;
  IMFDXGIDeviceManager *Manager = NULL;
  UINT32 I;

  if (FAILED (k_vdvhCreateFactory (&IID_IDXGIFactory1, (void **)&Factory))) {
    return NULL;
  }
  for (I = 0u; IDXGIFactory1_EnumAdapters1 (Factory, I, &Adapter) == S_OK; I++) {
    DXGI_ADAPTER_DESC1 Desc;

    (void)IDXGIAdapter1_GetDesc1 (Adapter, &Desc);
    if (Desc.VendorId == VendorId) {
      ID3D11Device *Dev = NULL;
      UINT32 Token = 0u;

      if (SUCCEEDED (k_vdvhD3D11Create ((IDXGIAdapter *)Adapter, D3D_DRIVER_TYPE_UNKNOWN,
                                        NULL, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0u,
                                        D3D11_SDK_VERSION, &Dev, NULL, NULL)) &&
          SUCCEEDED (MFCreateDXGIDeviceManager (&Token, &Manager)) && (Manager != NULL)) {
        (void)IMFDXGIDeviceManager_ResetDevice (Manager, (IUnknown *)Dev, Token);
      }
      if (Dev != NULL) {
        ID3D11Device_Release (Dev);
      }
      IDXGIAdapter1_Release (Adapter);
      break;
    }
    IDXGIAdapter1_Release (Adapter);
  }
  IDXGIFactory1_Release (Factory);
  return Manager;
}

/* 试编 Count 帧：只用来判断编码器与 Main10 能不能用。Hr 非 0 时 Err 里带回原因。 */
static int
VdvhEncode (const VDVH_CONFIG *Cfg, const CLSID *Clsid, UINT32 VendorId, const GUID *Input,
            UINT32 Profile, UINT32 Count, BUF *Raw, BUF *Seq)
{
  IMFTransform *Mft = NULL;
  IMFDXGIDeviceManager *Manager = NULL;
  IMFMediaType *OutType = NULL;
  IMFMediaType *InType = NULL;
  IMFMediaEventGenerator *Events = NULL;
  ICodecAPI *Api = NULL;
  HRESULT Hr;
  MFT_OUTPUT_STREAM_INFO OutInfo;
  uint32_t Fed = 0u;
  uint32_t Produced = 0u;
  int NeedInput = 1;
  int Ok = 1;

  Mft = VdvhFindEncoder (Cfg, Clsid, Input);
  if (Mft == NULL) {
    printf ("vdecvecgen: %s: no hardware HEVC encoder with the requested CLSID/input\n", Cfg->Name);
    return 0;
  }
  Manager = VdvhManagerForVendor (VendorId);
  if (Manager == NULL) {
    printf ("vdecvecgen: %s: no D3D11 device manager for vendor %04x\n", Cfg->Name,
            (unsigned)VendorId);
    IMFTransform_Release (Mft);
    return 0;
  }
  Hr = MakeVideoType (&OutType, &k_vdvhHevc, Cfg->Width, Cfg->Height);
  if (SUCCEEDED (Hr)) {
    (void)OutType->lpVtbl->SetUINT32 (OutType, &MF_MT_AVG_BITRATE, 1000000u);
    (void)OutType->lpVtbl->SetUINT32 (OutType, &MF_MT_MPEG2_PROFILE, Profile);
    if (SUCCEEDED (IMFTransform_QueryInterface (Mft, &k_iidCodecApi, (void **)&Api)) &&
        (Api != NULL)) {
      if (Cfg->BPictureCount != 0u) {
        (void)ApiSetU32 (Api, &k_vdvhBpicture, Cfg->BPictureCount);
      }
      (void)ApiSetU32 (Api, &k_vdvhRateControl, 3u); /* eAVEncCommonRateControlMode_Quality */
      (void)ApiSetU32 (Api, &k_vdvhQuality, 90u);
      (void)ApiSetU32 (Api, &k_vdvhQualityVsSpeed, 100u);
      (void)ApiSetU32 (Api, &k_vdvhEncodeQp, 20u);
      if ((Cfg->SliceMode != 0u) &&
          (Api->lpVtbl->IsSupported (Api, &k_vdvhSliceMode) == S_OK)) {
        (void)ApiSetU32 (Api, &k_vdvhSliceMode, Cfg->SliceMode);
        (void)ApiSetU32 (Api, &k_vdvhSliceSize, Cfg->SliceSize);
      }
      Api->lpVtbl->Release (Api);
    }
    Hr = Mft->lpVtbl->SetOutputType (Mft, 0u, OutType, 0u);
  }
  if (FAILED (Hr)) {
    printf ("vdecvecgen: %s: SetOutputType (profile %u) failed 0x%08lx\n", Cfg->Name,
            (unsigned)Profile, (unsigned long)Hr);
    Ok = 0;
  }
  if (Ok != 0) {
    (void)Mft->lpVtbl->ProcessMessage (Mft, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)Manager);
    Hr = MakeVideoType (&InType, Input, Cfg->Width, Cfg->Height);
    if (SUCCEEDED (Hr)) {
      Hr = Mft->lpVtbl->SetInputType (Mft, 0u, InType, 0u);
    }
    if (FAILED (Hr)) {
      printf ("vdecvecgen: %s: SetInputType failed 0x%08lx\n", Cfg->Name, (unsigned long)Hr);
      Ok = 0;
    }
  }
  if ((Ok != 0) && (Seq != NULL) && (OutType != NULL)) {
    uint8_t Blob[4096];
    UINT32 BlobBytes = 0u;

    if (SUCCEEDED (OutType->lpVtbl->GetBlob (OutType, &MF_MT_MPEG_SEQUENCE_HEADER, Blob,
                                             (UINT32)sizeof (Blob), &BlobBytes)) &&
        (BlobBytes > 0u) && (BufAppend (Seq, Blob, (size_t)BlobBytes) == 0)) {
      Ok = 0;
    }
  }
  if (Ok != 0) {
    if (FAILED (IMFTransform_QueryInterface (Mft, &IID_IMFMediaEventGenerator,
                                             (void **)&Events)) || (Events == NULL)) {
      printf ("vdecvecgen: %s: the MFT has no event generator\n", Cfg->Name);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    (void)Mft->lpVtbl->ProcessMessage (Mft, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);
    (void)Mft->lpVtbl->ProcessMessage (Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
    Hr = Mft->lpVtbl->GetOutputStreamInfo (Mft, 0u, &OutInfo);
    if (FAILED (Hr)) {
      Ok = 0;
    }
  }
  while ((Ok != 0) && (Fed < Count || Produced < Count)) {
    if (NeedInput != 0) {
      if (Fed < Count) {
        IMFSample *Sample = NULL;
        IMFMediaBuffer *Buf = NULL;
        BYTE *Ptr = NULL;
        uint32_t FrameBytes = Cfg->Width * Cfg->Height * 3u / 2u;
        uint32_t Bytes = FrameBytes * ((Cfg->BitDepth >= 10u) ? 2u : 1u);

        Hr = MFCreateSample (&Sample);
        if (SUCCEEDED (Hr)) {
          Hr = MFCreateMemoryBuffer (Bytes, &Buf);
        }
        if (SUCCEEDED (Hr)) {
          Hr = Buf->lpVtbl->Lock (Buf, &Ptr, NULL, NULL);
        }
        if (SUCCEEDED (Hr)) {
          VdvhPattern (Ptr, Cfg->Width, Cfg->Height, Fed, Cfg->BitDepth);
          (void)Buf->lpVtbl->Unlock (Buf);
          (void)Buf->lpVtbl->SetCurrentLength (Buf, Bytes);
          (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
          (void)Sample->lpVtbl->SetSampleTime (Sample, (LONGLONG)Fed * 333333);
          (void)Sample->lpVtbl->SetSampleDuration (Sample, 333333);
          Hr = Mft->lpVtbl->ProcessInput (Mft, 0u, Sample, 0u);
          if (Hr == MF_E_NOTACCEPTING) {
            NeedInput = 0;
            Hr = S_OK;
          } else if (SUCCEEDED (Hr)) {
            Fed++;
            NeedInput = 0;
          } else {
            printf ("vdecvecgen: %s: ProcessInput frame %u failed 0x%08lx\n", Cfg->Name,
                    (unsigned)Fed, (unsigned long)Hr);
            Ok = 0;
          }
        } else {
          Ok = 0;
        }
        if (Buf != NULL) {
          Buf->lpVtbl->Release (Buf);
        }
        if (Sample != NULL) {
          Sample->lpVtbl->Release (Sample);
        }
        if (Hr == MF_E_NOTACCEPTING) {
          continue;
        }
      } else {
        (void)Mft->lpVtbl->ProcessMessage (Mft, MFT_MESSAGE_COMMAND_DRAIN, 0u);
        NeedInput = 0;
      }
    }
    if (Ok == 0) {
      break;
    }
    {
      IMFMediaEvent *Event = NULL;
      MediaEventType Type = (MediaEventType)0;
      HRESULT EventHr = Events->lpVtbl->GetEvent (Events, 0u, &Event);

      if (FAILED (EventHr) || (Event == NULL)) {
        printf ("vdecvecgen: %s: GetEvent failed 0x%08lx\n", Cfg->Name, (unsigned long)EventHr);
        Ok = 0;
        break;
      }
      (void)Event->lpVtbl->GetType (Event, &Type);
      if (Type == METransformNeedInput) {
        NeedInput = 1;
      } else if (Type == METransformHaveOutput) {
        MFT_OUTPUT_DATA_BUFFER Odb;

        memset (&Odb, 0, sizeof (Odb));
        Odb.dwStreamID = 0u;
        if ((OutInfo.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0u) {
          IMFSample *Sample = NULL;
          IMFMediaBuffer *Buf = NULL;

          if (SUCCEEDED (MFCreateSample (&Sample)) &&
              SUCCEEDED (MFCreateMemoryBuffer (OutInfo.cbSize, &Buf))) {
            (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
            Odb.pSample = Sample;
            Buf->lpVtbl->Release (Buf);
          }
        }
        {
          DWORD Status = 0u;
          Hr = Mft->lpVtbl->ProcessOutput (Mft, 0u, 1u, &Odb, &Status);
          if (SUCCEEDED (Hr) && (Odb.pSample != NULL)) {
            IMFMediaBuffer *Contig = NULL;
            BYTE *Ptr = NULL;
            DWORD Bytes = 0u;

            if (SUCCEEDED (Odb.pSample->lpVtbl->ConvertToContiguousBuffer (Odb.pSample, &Contig)) &&
                SUCCEEDED (Contig->lpVtbl->Lock (Contig, &Ptr, NULL, &Bytes)) && (Bytes > 0u)) {
              if (BufAppend (Raw, Ptr, (size_t)Bytes) == 0) {
                Ok = 0;
              }
              (void)Contig->lpVtbl->Unlock (Contig);
            }
            if (Contig != NULL) {
              Contig->lpVtbl->Release (Contig);
            }
            Produced++;
          } else if (Hr != MF_E_TRANSFORM_NEED_MORE_INPUT) {
            printf ("vdecvecgen: %s: ProcessOutput failed 0x%08lx\n", Cfg->Name,
                    (unsigned long)Hr);
            Ok = 0;
          }
        }
        if (Odb.pSample != NULL) {
          Odb.pSample->lpVtbl->Release (Odb.pSample);
        }
        if (Odb.pEvents != NULL) {
          Odb.pEvents->lpVtbl->Release (Odb.pEvents);
        }
      } else if (Type == METransformDrainComplete) {
        NeedInput = 0;
        if (Fed >= Count) {
          Event->lpVtbl->Release (Event);
          break;
        }
      }
      Event->lpVtbl->Release (Event);
    }
  }
  if (Events != NULL) {
    Events->lpVtbl->Release (Events);
  }
  if (InType != NULL) {
    InType->lpVtbl->Release (InType);
  }
  if (OutType != NULL) {
    OutType->lpVtbl->Release (OutType);
  }
  if (Manager != NULL) {
    IMFDXGIDeviceManager_Release (Manager);
  }
  IMFTransform_Release (Mft);
  if ((Ok != 0) && ((Produced == 0u) || (Raw->Bytes == 0u))) {
    printf ("vdecvecgen: %s: the encoder produced no output sample\n", Cfg->Name);
    Ok = 0;
  }
  if ((Ok != 0) && (Produced < Count)) {
    printf ("vdecvecgen: %s: the encoder produced %u sample(s), expected %u\n", Cfg->Name,
            (unsigned)Produced, (unsigned)Count);
    Ok = 0;
  }
  return (Ok != 0) ? 1 : 0;
}

/* ---- 码流的规范化：起始码或长度前缀 ---------------------------------------------------------------- */

static int
VdvhHasStartCode (const uint8_t *Data, size_t Bytes)
{
  return ((Bytes >= 3u) && (Data[0] == 0u) && (Data[1] == 0u) && (Data[2] == 1u)) ||
         ((Bytes >= 4u) && (Data[0] == 0u) && (Data[1] == 0u) && (Data[2] == 0u) && (Data[3] == 1u));
}

static int
VdvhAppendStartCode (BUF *Out)
{
  static const uint8_t Start[4] = { 0u, 0u, 0u, 1u };

  return BufAppend (Out, Start, 4u);
}

/* 把一段 hvcC（HEVCDecoderConfigurationRecord）里的参数集换成起始码格式。 */
static int
VdvhAppendHvcC (BUF *Out, const uint8_t *Data, size_t Bytes, uint32_t *LengthSize)
{
  size_t Pos;
  unsigned Arrays;
  unsigned I;

  if (Bytes < 23u) {
    return 0;
  }
  *LengthSize = (uint32_t)(Data[21] & 3u) + 1u;
  Arrays = Data[22];
  Pos = 24u;
  for (I = 0u; I < Arrays; I++) {
    unsigned Count;
    unsigned J;

    if (Pos + 3u > Bytes) {
      return 0;
    }
    Count = ((unsigned)Data[Pos + 1u] << 8) | Data[Pos + 2u];
    Pos += 3u;
    for (J = 0u; J < Count; J++) {
      unsigned Len;

      if (Pos + 2u > Bytes) {
        return 0;
      }
      Len = ((unsigned)Data[Pos] << 8) | Data[Pos + 1u];
      Pos += 2u;
      if (Pos + Len > Bytes) {
        return 0;
      }
      if ((VdvhAppendStartCode (Out) == 0) || (BufAppend (Out, Data + Pos, Len) == 0)) {
        return 0;
      }
      Pos += Len;
    }
  }
  return 1;
}

/* 把编码器的样例换成 Annex B。编码器多数直接出 Annex B；长度前缀的按 hvcC 的 lengthSize
 * 或 4 字节拆开。序列头只在样例里没有参数集时补在最前。 */
static int
VdvhNormalize (const BUF *Raw, const BUF *Seq, BUF *Out, uint32_t *LengthSize)
{
  uint32_t LenSize = 4u;
  int RawAnnexB;
  int RawHasParams = 0;

  RawAnnexB = VdvhHasStartCode (Raw->Data, Raw->Bytes);
  if (RawAnnexB != 0) {
    HPHE_ERR Err;
    size_t Pos = 0u;

    while (Pos < Raw->Bytes) {
      size_t Start;
      if (HpheFindStartCode (Raw->Data, Raw->Bytes, Pos, &Start) == 0) {
        break;
      }
      {
        size_t Header = Start + ((Raw->Data[Start + 2u] == 1u) ? 3u : 4u);
        size_t Next;
        uint32_t Type = 0u;
        uint32_t Layer = 0u;
        uint32_t Tid = 0u;

        if (Header + 2u > Raw->Bytes) {
          break;
        }
        (void)HpheNalHeader (Raw->Data + Header, Raw->Bytes - Header, &Type, &Layer, &Tid, &Err);
        if ((Type == 32u) || (Type == 33u) || (Type == 34u)) {
          RawHasParams = 1;
        }
        if (HpheFindStartCode (Raw->Data, Raw->Bytes, Header + 1u, &Next) == 0) {
          break;
        }
        Pos = Next;
      }
    }
  }
  if ((Seq->Bytes > 0u) && (RawHasParams == 0)) {
    if (VdvhHasStartCode (Seq->Data, Seq->Bytes) != 0) {
      if (BufAppend (Out, Seq->Data, Seq->Bytes) == 0) {
        return 0;
      }
    } else if (Seq->Data[0] == 1u && (VdvhAppendHvcC (Out, Seq->Data, Seq->Bytes, &LenSize) != 0)) {
      /* hvcC 记录拆完。 */
    } else {
      return 0;
    }
  }
  if (RawAnnexB != 0) {
    *LengthSize = LenSize;
    return BufAppend (Out, Raw->Data, Raw->Bytes);
  }
  {
    size_t Pos = 0u;
    size_t Unit = (size_t)LenSize;

    while (Pos + Unit <= Raw->Bytes) {
      size_t Len = 0u;
      size_t I;

      for (I = 0u; I < Unit; I++) {
        Len = (Len << 8) | Raw->Data[Pos + I];
      }
      Pos += Unit;
      if ((Len == 0u) || (Pos + Len > Raw->Bytes)) {
        return 0;
      }
      if ((VdvhAppendStartCode (Out) == 0) || (BufAppend (Out, Raw->Data + Pos, Len) == 0)) {
        return 0;
      }
      Pos += Len;
    }
    if (Pos != Raw->Bytes) {
      return 0;
    }
  }
  *LengthSize = LenSize;
  return 1;
}

/* ---- 解析与 DXVA ------------------------------------------------------------------------------------------------ */

/* 解析一个片段 NAL，必要时按解析结果重试：显式参考集要先知道位数与参考集合项数。 */
static int
VdvhParseSlice (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                const HPHE_SPS *Sps, const HPHE_PPS *Pps, HPHE_SLICE *Slice, HPHE_ERR *Err)
{
  uint32_t NumDelta = 0u;
  uint32_t Bits = 0u;
  int Try;

  for (Try = 0; Try < 3; Try++) {
    int Rc2 = HpheSliceParse (Data, Bytes, Rbsp, RbspCap, Sps, Pps, NumDelta, Bits, Slice, Err);

    if (Rc2 == HPHE_OK) {
      return HPHE_OK;
    }
    if ((Err->Code == HPHE_ERR_SYNTAX) && (Err->Field != NULL) &&
        (strcmp (Err->Field, "ucNumDeltaPocsOfRefRpsIdx") == 0) &&
        (NumDelta != Slice->NumDeltaRef)) {
      NumDelta = Slice->NumDeltaRef;
      continue;
    }
    if ((Err->Code == HPHE_ERR_SYNTAX) && (Err->Field != NULL) &&
        (strcmp (Err->Field, "wNumBitsForShortTermRPSInSlice") == 0) &&
        (Bits != Slice->StRpsBits)) {
      Bits = Slice->StRpsBits;
      if (NumDelta == 0u && Slice->InterRefPicSetPredictionFlag != 0u) {
        NumDelta = Slice->NumDeltaRef;
      }
      continue;
    }
    return Rc2;
  }
  return HPHE_ERR_SYNTAX;
}

/* 一帧的片段之间只按 first_slice_segment_in_pic_flag 分组；参数集在前。 */
static int
VdvhParseSegment (const uint8_t *Data, size_t Bytes, VDVH_SEGMENT *Seg)
{
  HPHE_NAL *Nals = NULL;
  HPHE_SPS Sps;
  HPHE_PPS Pps;
  HPHE_SLICE *FirstSlices = NULL;
  HPHE_SLICE Slice;
  HPHE_ERR Err;
  uint32_t NalCount = 0u;
  uint32_t SpsIndex = 0u;
  uint32_t PpsIndex = 0u;
  uint32_t Start[VDVH_MAX_FRAMES];
  uint32_t Count[VDVH_MAX_FRAMES];
  uint32_t FrameType[VDVH_MAX_FRAMES];
  uint32_t Reference[VDVH_MAX_FRAMES];
  uint32_t F = 0u;
  uint32_t CurStart = 0u;
  uint32_t CurCount = 0u;
  uint32_t I;
  uint8_t *Rbsp = NULL;
  HPHE_SLICE CurFirst;
  HPHE_POC_STATE PocState;
  HPHE_DPB Dpb;
  int Ok = 1;

  memset (&Sps, 0, sizeof (Sps));
  memset (&Pps, 0, sizeof (Pps));
  memset (&CurFirst, 0, sizeof (CurFirst));
  memset (&PocState, 0, sizeof (PocState));
  HpheDpbClear (&Dpb);
  Nals = (HPHE_NAL *)malloc (sizeof (*Nals) * VDVH_MAX_NALS);
  FirstSlices = (HPHE_SLICE *)malloc (sizeof (*FirstSlices) * VDVH_MAX_FRAMES);
  Rbsp = (uint8_t *)malloc (Bytes + 16u);
  if ((Nals == NULL) || (FirstSlices == NULL) || (Rbsp == NULL) || (Bytes == 0u)) {
    Ok = 0;
  }
  if (Ok != 0) {
    if (HpheSplitAnnexB (Data, Bytes, Nals, VDVH_MAX_NALS, &NalCount, &Err) != HPHE_OK) {
      printf ("vdecvecgen: HEVC split failed at %s (%u)\n",
              (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    if (HpheFindParamSet (Nals, NalCount, &SpsIndex, &PpsIndex) == 0) {
      printf ("vdecvecgen: the HEVC stream has no SPS/PPS\n");
      Ok = 0;
    }
  }
  if (Ok != 0) {
    if (HpheParseSpsNal (Data + Nals[SpsIndex].Header, Nals[SpsIndex].End - Nals[SpsIndex].Header,
                         Rbsp, Bytes + 16u, &Sps, &Err) != HPHE_OK) {
      printf ("vdecvecgen: SPS parse failed at %s (%u)\n",
              (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      Ok = 0;
    }
    if ((Ok != 0) &&
        (HpheParsePpsNal (Data + Nals[PpsIndex].Header, Nals[PpsIndex].End - Nals[PpsIndex].Header,
                          Rbsp, Bytes + 16u, &Pps, &Err) != HPHE_OK)) {
      printf ("vdecvecgen: PPS parse failed at %s (%u)\n",
              (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    for (I = 0u; I < NalCount; I++) {
      uint32_t Type = Nals[I].Type;
      int Vcl = ((Type <= 9u) || ((Type >= 16u) && (Type <= 21u))) ? 1 : 0;

      if (Vcl == 0) {
        continue;
      }
      if (VdvhParseSlice (Data + Nals[I].Header, Nals[I].End - Nals[I].Header,
                          Rbsp, Bytes + 16u, &Sps, &Pps, &Slice, &Err) != HPHE_OK) {
        printf ("vdecvecgen: slice %u parse failed at %s (%u)\n", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        Ok = 0;
        break;
      }
      if (Slice.FirstSliceSegmentInPicFlag != 0u) {
        if (CurCount != 0u) {
          if (F >= VDVH_MAX_FRAMES) {
            printf ("vdecvecgen: more than %u frame(s)\n", (unsigned)VDVH_MAX_FRAMES);
            Ok = 0;
            break;
          }
          Start[F] = CurStart;
          Count[F] = CurCount;
          FirstSlices[F] = CurFirst;
          FrameType[F] = CurFirst.SliceType;
          Reference[F] = ((Nals[CurStart].Type & 1u) ||
                          (Nals[CurStart].Type == 16u) || (Nals[CurStart].Type == 17u) ||
                          (Nals[CurStart].Type == 19u) || (Nals[CurStart].Type == 21u)) ? 1u : 0u;
          F++;
        }
        CurStart = I;
        CurCount = 1u;
        CurFirst = Slice;
      } else {
        CurCount++;
      }
    }
    if ((Ok != 0) && (CurCount != 0u)) {
      if (F >= VDVH_MAX_FRAMES) {
        Ok = 0;
      } else {
        Start[F] = CurStart;
        Count[F] = CurCount;
        FirstSlices[F] = CurFirst;
        FrameType[F] = CurFirst.SliceType;
        Reference[F] = ((Nals[CurStart].Type & 1u) ||
                        (Nals[CurStart].Type == 16u) || (Nals[CurStart].Type == 17u) ||
                        (Nals[CurStart].Type == 19u) || (Nals[CurStart].Type == 21u)) ? 1u : 0u;
        F++;
      }
    }
  }
  if (Ok != 0) {
    uint32_t Log2Ctb = Sps.Log2MinLumaCbSizeMinus3 + 3u + Sps.Log2DiffMaxMinLumaCbSize;

    Seg->ProfileIdc  = Sps.ProfileIdc;
    Seg->BitDepth    = 8u + Sps.BitDepthLumaMinus8;
    Seg->CodedWidth  = Sps.Width;
    Seg->CodedHeight = Sps.Height;
    Seg->Width       = Sps.Width - (Sps.ConfWinLeftOffset + Sps.ConfWinRightOffset) * 2u;
    Seg->Height      = Sps.Height - (Sps.ConfWinTopOffset + Sps.ConfWinBottomOffset) * 2u;
    Seg->CtbLog2     = Log2Ctb;
    Seg->NumShortTermRps = Sps.NumShortTermRps;
    Seg->ScalingList = ((HpheScalingSelect (&Sps, &Pps, NULL) != NULL) ? 1u : 0u);
    Seg->Tiles       = Pps.TilesEnabled;
    Seg->Wpp         = Pps.EntropyCodingSyncEnabled;
    {
      BUF ParamBuf = { 0 };
      uint32_t K;

      for (K = 0u; K < NalCount; K++) {
        uint32_t Type = Nals[K].Type;

        if ((Type == 32u) || (Type == 33u) || (Type == 34u)) {
          if ((VdvhAppendStartCode (&ParamBuf) == 0) ||
              (BufAppend (&ParamBuf, Data + Nals[K].Header, Nals[K].End - Nals[K].Header) == 0)) {
            Ok = 0;
            break;
          }
        }
      }
      Seg->Params = ParamBuf.Data;
      Seg->ParamsBytes = ParamBuf.Bytes;
      if ((Ok == 0) || (ParamBuf.Bytes == 0u)) {
        free (ParamBuf.Data);
        Seg->Params = NULL;
        Ok = 0;
      }
    }
  }
  /* 推 POC 与显示顺序，再逐帧填 DXVA、排码流。 */
  if (Ok != 0) {
    uint32_t Disp[VDVH_MAX_FRAMES];
    uint32_t J;

    for (I = 0u; I < F; I++) {
      if (HphePocDerive (&Sps, &FirstSlices[I], &PocState, &Seg->Frames[I].Poc, &Err) != HPHE_OK) {
        printf ("vdecvecgen: POC of frame %u failed at %s\n", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?");
        Ok = 0;
        break;
      }
      HphePocUpdate (&PocState, &FirstSlices[I], Seg->Frames[I].Poc);
      Disp[I] = I;
    }
    if (Ok != 0) {
      for (I = 1u; I < F; I++) {
        uint32_t Key = Disp[I];
        J = I;
        while ((J > 0u) && (Seg->Frames[Disp[J - 1u]].Poc > Seg->Frames[Key].Poc)) {
          Disp[J] = Disp[J - 1u];
          J--;
        }
        Disp[J] = Key;
      }
      for (I = 0u; I < F; I++) {
        Seg->Display[I] = Disp[I];
      }
    }
  }
  if (Ok != 0) {
    Seg->FrameCount = F;
    Seg->DisplayCount = F;
    for (I = 0u; I < F; I++) {
      VDVH_FRAME *Fr = &Seg->Frames[I];
      HPHE_REF_SET Set;
      HPHE_DPB RefDpb;
      DXVA_PicParams_HEVC Params;
      DXVA_Qmatrix_HEVC Qmatrix;
      size_t PackedBytes = 0u;
      uint8_t *Packed;
      int HaveQmatrix;

      Fr->FrameType = FrameType[I];
      Fr->Display = 1u;
      Fr->DecodeIndex = I;
      Fr->UsesSpsRpsIndex = FirstSlices[I].ShortTermRefPicSetSpsFlag;
      Fr->InterRpsPrediction = FirstSlices[I].InterRefPicSetPredictionFlag;
      Fr->NumLongTermPics = FirstSlices[I].NumLongTermSps + FirstSlices[I].NumLongTermPics;
      Fr->CtbLog2 = Seg->CtbLog2;
      Fr->NumShortTermRps = Sps.NumShortTermRps;
      Fr->ScalingList = Seg->ScalingList;
      Fr->Tiles = Pps.TilesEnabled;
      Fr->Wpp = Pps.EntropyCodingSyncEnabled;
      /* 8.3.3：本帧 RPS 之外的图先移出 DPB（这里的表面号就是解码序号，没有表面池要释放）；
       * RefPicList 只放"用于本帧"的图，与 MPP 的解析器一致。 */
      if (VcfHevcDpbForFrame (&Sps, &FirstSlices[I], Fr->Poc, &Dpb, NULL, 0u, &RefDpb, &Err) != HPHE_OK) {
        printf ("vdecvecgen: reference set of frame %u failed at %s (%u)\n", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        Ok = 0;
        break;
      }
      if (HpheRpsDerive (&Sps, &FirstSlices[I], Fr->Poc, &RefDpb, &Set, &Err) != HPHE_OK) {
        printf ("vdecvecgen: reference set of frame %u failed at %s (%u)\n", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        Ok = 0;
        break;
      }
      if (HpheFillPicParams (&Sps, &Pps, &FirstSlices[I], I, &Set, Fr->Poc, 0u,
                             &Params, &Err) != HPHE_OK) {
        printf ("vdecvecgen: DXVA parameters of frame %u failed at %s\n", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?");
        Ok = 0;
        break;
      }
      /* 参考集位数按 MPP 的口径：起点在 short_term_ref_pic_set_sps_flag 之后，用 SPS 下标时
       * 也含 short_term_ref_pic_set_idx 的位数（集合数为 1 时为 0，7 个时为 3）；显式与
       * 显式预测时是实际消耗的位数。ucNumDeltaPocsOfRefRpsIdx 只在显式预测时填。 */
      Params.wNumBitsForShortTermRPSInSlice =
          (USHORT)((FirstSlices[I].ShortTermRefPicSetSpsFlag != 0u)
                       ? HpheCeilLog2 (Sps.NumShortTermRps)
                       : FirstSlices[I].StRpsBits);
      Params.ucNumDeltaPocsOfRefRpsIdx = (UCHAR)0u;
      if (FirstSlices[I].InterRefPicSetPredictionFlag != 0u) {
        Params.ucNumDeltaPocsOfRefRpsIdx = (UCHAR)FirstSlices[I].NumDeltaRef;
      }
      if (HphePicParamsCheck (&Params, &Err) != HPHE_OK) {
        printf ("vdecvecgen: DXVA parameters of frame %u do not check at %s (%u)\n", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value);
        Ok = 0;
        break;
      }
      HaveQmatrix = (HpheScalingSelect (&Sps, &Pps, NULL) != NULL);
      memset (&Qmatrix, 0, sizeof (Qmatrix));
      if (HaveQmatrix != 0) {
        HpheFillQmatrix (&Sps, &Pps, &Qmatrix);
      }
      Packed = (uint8_t *)malloc (Bytes + (size_t)Count[I] * 3u + 16u);
      if (Packed == NULL) {
        Ok = 0;
        break;
      }
      Fr->Slices = (DXVA_Slice_HEVC_Short *)malloc (sizeof (DXVA_Slice_HEVC_Short) * Count[I]);
      if (Fr->Slices == NULL) {
        free (Packed);
        Ok = 0;
        break;
      }
      if (HphePackSlices (Data, Bytes, Nals + Start[I], Count[I], Packed,
                          Bytes + (size_t)Count[I] * 3u, Fr->Slices, HPHE_MAX_SLICES,
                          &PackedBytes, &Err) != HPHE_OK) {
        printf ("vdecvecgen: packing frame %u failed at %s\n", (unsigned)I,
                (Err.Field != NULL) ? Err.Field : "?");
        free (Packed);
        Ok = 0;
        break;
      }
      Fr->Data = Packed;
      Fr->Bytes = PackedBytes;
      Fr->SliceCount = Count[I];
      Fr->PicParams = (uint8_t *)malloc (sizeof (Params));
      if (Fr->PicParams == NULL) {
        Ok = 0;
        break;
      }
      memcpy (Fr->PicParams, &Params, sizeof (Params));
      if (HaveQmatrix != 0) {
        Fr->Qmatrix = (uint8_t *)malloc (sizeof (Qmatrix));
        if (Fr->Qmatrix == NULL) {
          Ok = 0;
          break;
        }
        memcpy (Fr->Qmatrix, &Qmatrix, sizeof (Qmatrix));
      }
      if (Reference[I] != 0u) {
        if (HpheDpbAdd (&Dpb, I, Fr->Poc, 0u, &Err) != HPHE_OK) {
          Ok = 0;
          break;
        }
      }
    }
  }
  free (Rbsp);
  free (FirstSlices);
  free (Nals);
  return (Ok != 0) ? 1 : 0;
}

/* ---- D3D11 解码器 ------------------------------------------------------------------------------------------------ */

static void
VdvhSessionClose (VDVH_SESSION *S)
{
  uint32_t I;

  for (I = 0u; I < VDVH_SURFACES; I++) {
    if (S->View[I] != NULL) {
      ID3D11VideoDecoderOutputView_Release (S->View[I]);
    }
    if (S->Texture[I] != NULL) {
      ID3D11Texture2D_Release (S->Texture[I]);
    }
  }
  if (S->Stage != NULL) {
    ID3D11Texture2D_Release (S->Stage);
  }
  if (S->Decoder != NULL) {
    ID3D11VideoDecoder_Release (S->Decoder);
  }
  if (S->VideoContext != NULL) {
    ID3D11VideoContext_Release (S->VideoContext);
  }
  if (S->VideoDevice != NULL) {
    ID3D11VideoDevice_Release (S->VideoDevice);
  }
  if (S->Ctx != NULL) {
    ID3D11DeviceContext_Release (S->Ctx);
  }
  if (S->Dev != NULL) {
    ID3D11Device_Release (S->Dev);
  }
  if (S->Adapter != NULL) {
    IDXGIAdapter1_Release (S->Adapter);
  }
  memset (S, 0, sizeof (*S));
}

/* 在两个厂商的第一个适配器上建 HEVC 解码器与 17 块输出表面。 */
static int
VdvhSessionOpen (VDVH_SESSION *S, UINT32 VendorId, uint32_t CodedWidth, uint32_t CodedHeight,
                 uint32_t BitDepth, uint32_t CropWidth, uint32_t CropHeight)
{
  IDXGIFactory1 *Factory = NULL;
  IDXGIAdapter1 *Adapter = NULL;
  UINT32 I;
  HRESULT Hr;
  DXGI_FORMAT Format;
  D3D11_VIDEO_DECODER_DESC Desc;
  D3D11_VIDEO_DECODER_CONFIG Config;

  memset (S, 0, sizeof (*S));
  S->CodedWidth = CodedWidth;
  S->CodedHeight = CodedHeight;
  S->BitDepth = BitDepth;
  S->CropWidth = CropWidth;
  S->CropHeight = CropHeight;
  if (BitDepth >= 10u) {
    S->Profile = *(const GUID *)&D3D11_DECODER_PROFILE_HEVC_VLD_MAIN10;
    Format = DXGI_FORMAT_P010;
  } else {
    S->Profile = *(const GUID *)&D3D11_DECODER_PROFILE_HEVC_VLD_MAIN;
    Format = DXGI_FORMAT_NV12;
  }
  if (FAILED (k_vdvhCreateFactory (&IID_IDXGIFactory1, (void **)&Factory))) {
    return 0;
  }
  for (I = 0u; IDXGIFactory1_EnumAdapters1 (Factory, I, &Adapter) == S_OK; I++) {
    DXGI_ADAPTER_DESC1 Desc2;

    (void)IDXGIAdapter1_GetDesc1 (Adapter, &Desc2);
    if (Desc2.VendorId == VendorId) {
      S->Adapter = Adapter;
      break;
    }
    IDXGIAdapter1_Release (Adapter);
  }
  IDXGIFactory1_Release (Factory);
  if (S->Adapter == NULL) {
    printf ("vdecvecgen: no adapter for vendor %04x\n", (unsigned)VendorId);
    return 0;
  }
  Hr = k_vdvhD3D11Create ((IDXGIAdapter *)S->Adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL,
                          D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0u, D3D11_SDK_VERSION,
                          &S->Dev, NULL, &S->Ctx);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: D3D11CreateDevice failed 0x%08lx\n", (unsigned long)Hr);
    VdvhSessionClose (S);
    return 0;
  }
  if (FAILED (ID3D11Device_QueryInterface (S->Dev, &IID_ID3D11VideoDevice,
                                           (void **)&S->VideoDevice)) ||
      FAILED (ID3D11DeviceContext_QueryInterface (S->Ctx, &IID_ID3D11VideoContext,
                                                  (void **)&S->VideoContext))) {
    printf ("vdecvecgen: no ID3D11VideoDevice/Context\n");
    VdvhSessionClose (S);
    return 0;
  }
  {
    BOOL Supported = FALSE;

    (void)ID3D11VideoDevice_CheckVideoDecoderFormat (S->VideoDevice, &S->Profile, Format,
                                                     &Supported);
    if (Supported == FALSE) {
      printf ("vdecvecgen: the adapter does not decode HEVC %s\n",
              (BitDepth >= 10u) ? "Main10/P010" : "Main/NV12");
      VdvhSessionClose (S);
      return 0;
    }
  }
  memset (&Desc, 0, sizeof (Desc));
  Desc.Guid = S->Profile;
  Desc.SampleWidth = CodedWidth;
  Desc.SampleHeight = CodedHeight;
  Desc.OutputFormat = Format;
  memset (&Config, 0, sizeof (Config));
  Config.guidConfigBitstreamEncryption = k_vdvhNoEncrypt;
  Config.guidConfigMBcontrolEncryption = k_vdvhNoEncrypt;
  Config.guidConfigResidDiffEncryption = k_vdvhNoEncrypt;
  Config.ConfigBitstreamRaw = 1u;
  Hr = ID3D11VideoDevice_CreateVideoDecoder (S->VideoDevice, &Desc, &Config, &S->Decoder);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: CreateVideoDecoder failed 0x%08lx\n", (unsigned long)Hr);
    VdvhSessionClose (S);
    return 0;
  }
  for (I = 0u; I < VDVH_SURFACES; I++) {
    D3D11_TEXTURE2D_DESC TexDesc;
    D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC ViewDesc;

    memset (&TexDesc, 0, sizeof (TexDesc));
    TexDesc.Width = CodedWidth;
    TexDesc.Height = CodedHeight;
    TexDesc.MipLevels = 1u;
    TexDesc.ArraySize = 1u;
    TexDesc.Format = Format;
    TexDesc.SampleDesc.Count = 1u;
    TexDesc.Usage = D3D11_USAGE_DEFAULT;
    TexDesc.BindFlags = D3D11_BIND_DECODER;
    Hr = ID3D11Device_CreateTexture2D (S->Dev, &TexDesc, NULL, &S->Texture[I]);
    if (FAILED (Hr)) {
      printf ("vdecvecgen: decoder texture %u failed 0x%08lx\n", (unsigned)I, (unsigned long)Hr);
      VdvhSessionClose (S);
      return 0;
    }
    memset (&ViewDesc, 0, sizeof (ViewDesc));
    ViewDesc.DecodeProfile = S->Profile;
    ViewDesc.ViewDimension = D3D11_VDOV_DIMENSION_TEXTURE2D;
    ViewDesc.Texture2D.ArraySlice = 0u;
    Hr = ID3D11VideoDevice_CreateVideoDecoderOutputView (S->VideoDevice,
                                                         (ID3D11Resource *)S->Texture[I],
                                                         &ViewDesc, &S->View[I]);
    if (FAILED (Hr)) {
      printf ("vdecvecgen: decoder view %u failed 0x%08lx\n", (unsigned)I, (unsigned long)Hr);
      VdvhSessionClose (S);
      return 0;
    }
  }
  {
    D3D11_TEXTURE2D_DESC TexDesc;

    memset (&TexDesc, 0, sizeof (TexDesc));
    TexDesc.Width = CodedWidth;
    TexDesc.Height = CodedHeight;
    TexDesc.MipLevels = 1u;
    TexDesc.ArraySize = 1u;
    TexDesc.Format = Format;
    TexDesc.SampleDesc.Count = 1u;
    TexDesc.Usage = D3D11_USAGE_STAGING;
    TexDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    Hr = ID3D11Device_CreateTexture2D (S->Dev, &TexDesc, NULL, &S->Stage);
    if (FAILED (Hr)) {
      printf ("vdecvecgen: staging texture failed 0x%08lx\n", (unsigned long)Hr);
      VdvhSessionClose (S);
      return 0;
    }
  }
  return 1;
}

/* 填一块解码缓冲：GetDecoderBuffer 给出的地址写好后 ReleaseDecoderBuffer。 */
static int
VdvhCommitBuffer (VDVH_SESSION *S, D3D11_VIDEO_DECODER_BUFFER_TYPE Type,
                  const void *Data, uint32_t Bytes, D3D11_VIDEO_DECODER_BUFFER_DESC *Desc,
                  uint32_t NumMbs)
{
  uint32_t Size = 0u;
  void *Ptr = NULL;
  HRESULT Hr;

  Hr = ID3D11VideoContext_GetDecoderBuffer (S->VideoContext, S->Decoder, Type, &Size, &Ptr);
  if (FAILED (Hr) || (Ptr == NULL) || (Size < Bytes)) {
    printf ("vdecvecgen: GetDecoderBuffer(%u) failed 0x%08lx size %u need %u\n",
            (unsigned)Type, (unsigned long)Hr, (unsigned)Size, (unsigned)Bytes);
    return 0;
  }
  memcpy (Ptr, Data, Bytes);
  (void)ID3D11VideoContext_ReleaseDecoderBuffer (S->VideoContext, S->Decoder, Type);
  memset (Desc, 0, sizeof (*Desc));
  Desc->BufferType = Type;
  Desc->DataSize = Bytes;
  Desc->NumMBsInBuffer = NumMbs;
  return 1;
}

/* 解一帧并把裁剪后的 Y/UV 的 CRC 与亮度逐宏块差写出来。失败时返回 0。 */
static int
VdvhDecodeFrame (VDVH_SESSION *S, const VDVH_FRAME *Frame, uint32_t DisplayIndex,
                 uint32_t *Crc, VPG_VEC_DIFF *Diff)
{
  DXVA_PicParams_HEVC Params;
  DXVA_Qmatrix_HEVC Qmatrix;
  D3D11_VIDEO_DECODER_BUFFER_DESC Buffers[4];
  uint32_t BufferCount = 0u;
  HRESULT Hr;
  uint32_t Rows;
  uint32_t BytesPerSample = (S->BitDepth >= 10u) ? 2u : 1u;

  memcpy (&Params, Frame->PicParams, sizeof (Params));
  if (Frame->Qmatrix != NULL) {
    memcpy (&Qmatrix, Frame->Qmatrix, sizeof (Qmatrix));
  }
  for (;;) {
    Hr = ID3D11VideoContext_DecoderBeginFrame (S->VideoContext, S->Decoder,
                                               S->View[Frame->DecodeIndex], 0u, NULL);
    if (Hr != E_PENDING) {
      break;
    }
    Sleep (2u);
  }
  if (FAILED (Hr)) {
    printf ("vdecvecgen: DecoderBeginFrame failed 0x%08lx\n", (unsigned long)Hr);
    return 0;
  }
  if (VdvhCommitBuffer (S, D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, &Params,
                        (uint32_t)sizeof (Params), &Buffers[BufferCount], 0u) == 0) {
    return 0;
  }
  BufferCount++;
  if (Frame->Qmatrix != NULL) {
    if (VdvhCommitBuffer (S, D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX,
                          &Qmatrix, (uint32_t)sizeof (Qmatrix),
                          &Buffers[BufferCount], 0u) == 0) {
      return 0;
    }
    BufferCount++;
  }
  if (VdvhCommitBuffer (S, D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, Frame->Slices,
                        Frame->SliceCount * (uint32_t)sizeof (DXVA_Slice_HEVC_Short),
                        &Buffers[BufferCount],
                        ((S->CodedWidth + 63u) / 64u) * ((S->CodedHeight + 63u) / 64u)) == 0) {
    return 0;
  }
  BufferCount++;
  if (VdvhCommitBuffer (S, D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, Frame->Data,
                        (uint32_t)Frame->Bytes, &Buffers[BufferCount], 0u) == 0) {
    return 0;
  }
  BufferCount++;
  Hr = ID3D11VideoContext_SubmitDecoderBuffers (S->VideoContext, S->Decoder,
                                                BufferCount, Buffers);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: SubmitDecoderBuffers failed 0x%08lx\n", (unsigned long)Hr);
    return 0;
  }
  Hr = ID3D11VideoContext_DecoderEndFrame (S->VideoContext, S->Decoder);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: DecoderEndFrame failed 0x%08lx\n", (unsigned long)Hr);
    return 0;
  }
  ID3D11DeviceContext_CopySubresourceRegion (S->Ctx, (ID3D11Resource *)S->Stage, 0u, 0u, 0u,
                                             0u, (ID3D11Resource *)S->Texture[Frame->DecodeIndex],
                                             0u, NULL);
  {
    D3D11_MAPPED_SUBRESOURCE Map;
    uint8_t *Luma;
    uint32_t C = 0xFFFFFFFFu;

    Hr = ID3D11DeviceContext_Map (S->Ctx, (ID3D11Resource *)S->Stage, 0u, D3D11_MAP_READ, 0u,
                                  &Map);
    if (FAILED (Hr)) {
      printf ("vdecvecgen: Map failed 0x%08lx\n", (unsigned long)Hr);
      return 0;
    }
    for (Rows = 0u; Rows < S->CropHeight; Rows++) {
      C = Crc32Update (C, (const uint8_t *)Map.pData + (size_t)Rows * Map.RowPitch,
                       (size_t)S->CropWidth * BytesPerSample);
    }
    for (Rows = 0u; Rows < S->CropHeight / 2u; Rows++) {
      C = Crc32Update (C, (const uint8_t *)Map.pData +
                          (size_t)S->CodedHeight * Map.RowPitch +
                          (size_t)Rows * Map.RowPitch,
                       (size_t)S->CropWidth * BytesPerSample);
    }
    Luma = (uint8_t *)malloc ((size_t)S->CropWidth * S->CropHeight);
    if (Luma == NULL) {
      ID3D11DeviceContext_Unmap (S->Ctx, (ID3D11Resource *)S->Stage, 0u);
      return 0;
    }
    for (Rows = 0u; Rows < S->CropHeight; Rows++) {
      const uint8_t *Row = (const uint8_t *)Map.pData + (size_t)Rows * Map.RowPitch;
      uint32_t X;

      for (X = 0u; X < S->CropWidth; X++) {
        if (S->BitDepth >= 10u) {
          Luma[(size_t)Rows * S->CropWidth + X] =
              (uint8_t)((((uint16_t)Row[X * 2u]) | ((uint16_t)Row[X * 2u + 1u] << 8)) >> 8);
        } else {
          Luma[(size_t)Rows * S->CropWidth + X] = Row[X];
        }
      }
    }
    VpgVecLumaDiff (Luma, S->CropWidth, S->CropWidth, S->CropHeight, DisplayIndex,
                    VPG_VEC_MB_LIMIT, Diff);
    free (Luma);
    ID3D11DeviceContext_Unmap (S->Ctx, (ID3D11Resource *)S->Stage, 0u);
    *Crc = C ^ 0xFFFFFFFFu;
  }
  return 1;
}

/* ---- 生成头文件 -------------------------------------------------------------------------------------------------- */

static void
VdvhWriteDxvaBytes (FILE *F, const char *Name, const uint8_t *Data, size_t Bytes)
{
  size_t I;

  (void)fprintf (F, "static const uint8_t %s[%u] = {\n", Name, (unsigned)Bytes);
  for (I = 0u; I < Bytes; I++) {
    if ((I % 12u) == 0u) {
      (void)fputs ("  ", F);
    }
    (void)fprintf (F, "0x%02x", (unsigned)Data[I]);
    if (I + 1u < Bytes) {
      (void)fputs (",", F);
    }
    if (((I % 12u) == 11u) || (I + 1u == Bytes)) {
      (void)fputs ("\n", F);
    } else {
      (void)fputs (" ", F);
    }
  }
  (void)fputs ("};\n\n", F);
}

static int
VdvhWriteHeader (const char *Path, const VDVH_SEGMENT *Seg, uint32_t Count,
                 const char *EncNv, const char *EncIntel, const char *DecNv,
                 const char *DecIntel, const char *FallbackNote)
{
  FILE *F;
  uint32_t I;
  uint32_t J;

  F = fopen (Path, "wb");
  if (F == NULL) {
    printf ("vdecvecgen: cannot create %s\n", Path);
    return 0;
  }
  (void)fputs (
    "/*\n"
    " * gpu-win/mesa/tests/vdecprobe/vdecprobe_hevc_vectors.h：HEVC 解码向量（由程序生成，不要手改）。\n"
    " *\n"
    " * SPDX-License-Identifier: MIT\n"
    " * Copyright (c) 2026 Meari\n"
    " *\n", F);
  (void)fprintf (F,
    " * 生成命令：mesa\\tests\\out\\x64\\vdecvecgen.exe -hevc <本文件>\n"
    " * 工具版本：NVIDIA 编码器 nvEncMFThevcx.dll %s；Intel 编码器 mfx_mft_h265ve_64.dll %s；\n"
    " *           参照解码器是两块显卡的 D3D11 HEVC 解码器（NVIDIA 显示驱动 %s、Intel 显示驱动 %s）。\n"
    " * 向量来源：本机硬件 HEVC 编码器 MFT，输入是 vdecprobe_gen.h 的源图样（VpgVecLuma/Cb/Cr）；\n"
    " *           8 位段用 NV12，10 位段用 P010（8 位样值左移 8 位）。%s\n"
    " * 参照：两块显卡的 D3D11 HEVC 解码器各解一遍，逐个显示帧对裁剪后的 Y 平面与 UV 平面依次算\n"
    " *       CRC32（0xEDB88320；10 位按 P010 的 16 位小端字节）；两家必须相同，亮度另与源图样逐宏块比。\n"
    " * 每帧的 Data 是这一帧要提交的码流（三字节起始码、只在片段 NAL）；Params 是 VPS+SPS+PPS。\n"
    " * PicParams 是 sizeof(DXVA_PicParams_HEVC) 字节、Qmatrix 是 sizeof(DXVA_Qmatrix_HEVC) 字节，\n"
    " * 使用方按 sizeof 重组成结构（结构含位域，生成成字节数组，不依赖字段次序）；Qmatrix 为 NULL\n"
    " * 表示这一帧没有缩放表。Frames 是解码顺序，Display 是显示顺序的解码序号。\n"
    " */\n\n"
    "#ifndef VDECPROBE_HEVC_VECTORS_H\n"
    "#define VDECPROBE_HEVC_VECTORS_H\n\n"
    "#include <windows.h>\n"
    "#include <dxva.h>\n"
    "#include <stddef.h>\n"
    "#include <stdint.h>\n\n"
    "typedef struct {\n"
    "  uint32_t FrameType;        /* HPHE_SLICE_I/P/B */\n"
    "  uint32_t Display;          /* 1：有显示输出 */\n"
    "  uint32_t SliceCount;\n"
    "  uint32_t UsesSpsRpsIndex;  /* 片头用 short_term_ref_pic_set_sps_flag = 1 */\n"
    "  uint32_t InterRpsPrediction; /* 片头显式且 inter_ref_pic_set_prediction_flag = 1 */\n"
    "  uint32_t NumLongTermPics;\n"
    "  uint32_t CtbLog2;\n"
    "  uint32_t NumShortTermRps;\n"
    "  uint32_t ScalingList;\n"
    "  uint32_t Tiles;\n"
    "  uint32_t Wpp;\n"
    "  int32_t  Poc;\n"
    "  uint32_t DecodeIndex;\n"
    "  uint32_t Crc32;            /* 裁剪后的 Y 平面与 UV 平面依次算出的 CRC32 */\n"
    "  const uint8_t *Data;\n"
    "  size_t   Bytes;\n"
    "  const uint8_t *PicParams;\n"
    "  const uint8_t *Qmatrix;\n"
    "  const DXVA_Slice_HEVC_Short *Slices;\n"
    "} VDVH_FRAME;\n\n"
    "typedef struct {\n"
    "  const char *Name;\n"
    "  uint32_t ProfileIdc;\n"
    "  uint32_t BitDepth;\n"
    "  uint32_t Width;\n"
    "  uint32_t Height;\n"
    "  uint32_t CodedWidth;\n"
    "  uint32_t CodedHeight;\n"
    "  uint32_t CtbLog2;\n"
    "  uint32_t NumShortTermRps;\n"
    "  uint32_t ScalingListEnabled;\n"
    "  uint32_t TilesEnabled;\n"
    "  uint32_t WppEnabled;\n"
    "  const uint8_t *Params;\n"
    "  size_t ParamsBytes;\n"
    "  uint32_t FrameCount;        /* 解码顺序 */\n"
    "  uint32_t DisplayCount;      /* 显示顺序，等于参照 CRC 的条数 */\n"
    "  const VDVH_FRAME *Frames;   /* 解码顺序 */\n"
    "  const uint32_t *Display;    /* 显示顺序的解码序号 */\n"
    "} VDVH_SEGMENT;\n\n"
    "#define VDVH_SEGMENT_COUNT %u\n\n",
    EncNv, EncIntel, DecNv, DecIntel, FallbackNote, (unsigned)Count);

  for (I = 0u; I < Count; I++) {
    char Id[64];
    char Name[96];

    IdentOf (Seg[I].Cfg->Name, Id, sizeof (Id));
    (void)snprintf (Name, sizeof (Name), "k_vdvh_%s_params", Id);
    VdvhWriteDxvaBytes (F, Name, Seg[I].Params, Seg[I].ParamsBytes);
    for (J = 0u; J < Seg[I].FrameCount; J++) {
      char FrameName[96];
      char FrameId[96];

      (void)snprintf (FrameId, sizeof (FrameId), "%s_f%u", Id, (unsigned)J);
      (void)snprintf (FrameName, sizeof (FrameName), "k_vdvh_%s_data", FrameId);
      VdvhWriteDxvaBytes (F, FrameName, Seg[I].Frames[J].Data, Seg[I].Frames[J].Bytes);
      (void)snprintf (FrameName, sizeof (FrameName), "k_vdvh_%s_pp", FrameId);
      VdvhWriteDxvaBytes (F, FrameName, Seg[I].Frames[J].PicParams, sizeof (DXVA_PicParams_HEVC));
      if (Seg[I].Frames[J].Qmatrix != NULL) {
        (void)snprintf (FrameName, sizeof (FrameName), "k_vdvh_%s_qm", FrameId);
        VdvhWriteDxvaBytes (F, FrameName, Seg[I].Frames[J].Qmatrix, sizeof (DXVA_Qmatrix_HEVC));
      }
      (void)fprintf (F, "static const DXVA_Slice_HEVC_Short k_vdvh_%s_slices[] = {\n",
                     FrameId);
      {
        uint32_t K;

        for (K = 0u; K < Seg[I].Frames[J].SliceCount; K++) {
          (void)fprintf (F, "  { %u, %u, 0 }%s\n",
                         (unsigned)Seg[I].Frames[J].Slices[K].BSNALunitDataLocation,
                         (unsigned)Seg[I].Frames[J].Slices[K].SliceBytesInBuffer,
                         (K + 1u < Seg[I].Frames[J].SliceCount) ? "," : "");
        }
      }
      (void)fputs ("};\n\n", F);
    }
    (void)fprintf (F, "static const uint32_t k_vdvh_%s_display[] = {", Id);
    for (J = 0u; J < Seg[I].DisplayCount; J++) {
      (void)fprintf (F, "%s%u", (J == 0u) ? "" : ", ", (unsigned)Seg[I].Display[J]);
    }
    (void)fputs ("};\n\n", F);
    (void)fprintf (F, "static const VDVH_FRAME k_vdvh_%s_frames[] = {\n", Id);
    for (J = 0u; J < Seg[I].FrameCount; J++) {
      char FrameId[96];
      char Qname[128];

      (void)snprintf (FrameId, sizeof (FrameId), "%s_f%u", Id, (unsigned)J);
      (void)snprintf (Qname, sizeof (Qname), "k_vdvh_%s_qm", FrameId);
      (void)fprintf (F,
        "  { %u, %u, %u, %u, %u, %u, %u, %u, %u, %u, %u, %d, %u, 0x%08x,\n"
        "    k_vdvh_%s_data, sizeof (k_vdvh_%s_data), k_vdvh_%s_pp, %s, k_vdvh_%s_slices }%s\n",
        (unsigned)Seg[I].Frames[J].FrameType, (unsigned)Seg[I].Frames[J].Display,
        (unsigned)Seg[I].Frames[J].SliceCount, (unsigned)Seg[I].Frames[J].UsesSpsRpsIndex,
        (unsigned)Seg[I].Frames[J].InterRpsPrediction,
        (unsigned)Seg[I].Frames[J].NumLongTermPics, (unsigned)Seg[I].Frames[J].CtbLog2,
        (unsigned)Seg[I].Frames[J].NumShortTermRps, (unsigned)Seg[I].Frames[J].ScalingList,
        (unsigned)Seg[I].Frames[J].Tiles, (unsigned)Seg[I].Frames[J].Wpp,
        (int)Seg[I].Frames[J].Poc, (unsigned)Seg[I].Frames[J].DecodeIndex,
        (unsigned)Seg[I].Frames[J].Crc32, FrameId, FrameId, FrameId,
        (Seg[I].Frames[J].Qmatrix != NULL) ? Qname : "NULL", FrameId,
        (J + 1u < Seg[I].FrameCount) ? "," : "");
    }
    (void)fputs ("};\n\n", F);
  }
  (void)fputs ("static const VDVH_SEGMENT k_vdvh_segments[] = {\n", F);
  for (I = 0u; I < Count; I++) {
    char Id[64];

    IdentOf (Seg[I].Cfg->Name, Id, sizeof (Id));
    (void)fprintf (F,
      "  { \"%s\", %u, %u, %u, %u, %u, %u, %u, %u, %u, %u, %u,\n"
      "    k_vdvh_%s_params, sizeof (k_vdvh_%s_params), %u, %u,\n"
      "    k_vdvh_%s_frames, k_vdvh_%s_display }%s\n",
      Seg[I].Cfg->Name, (unsigned)Seg[I].ProfileIdc, (unsigned)Seg[I].BitDepth,
      (unsigned)Seg[I].Width, (unsigned)Seg[I].Height, (unsigned)Seg[I].CodedWidth,
      (unsigned)Seg[I].CodedHeight, (unsigned)Seg[I].CtbLog2,
      (unsigned)Seg[I].NumShortTermRps, (unsigned)Seg[I].ScalingList,
      (unsigned)Seg[I].Tiles, (unsigned)Seg[I].Wpp,
      Id, Id, (unsigned)Seg[I].FrameCount, (unsigned)Seg[I].DisplayCount,
      Id, Id, (I + 1u < Count) ? "," : "");
  }
  (void)fputs ("};\n\n#endif /* VDECPROBE_HEVC_VECTORS_H */\n", F);
  (void)fclose (F);
  return 1;
}

/* ---- 主入口 ------------------------------------------------------------------------------------------------------ */

static int
VdvHevcGen (const char *Path)
{
  static const VDVH_CONFIG Configs[3] = {
    { "hevc-main-320x240",    320u,  240u,  8u,  8u, 0u, 0u, 0u, 0u },
    { "hevc-main-1280x720",  1280u,  720u,  8u,  8u, 2u, 2u, 6u, 1u },
    { "hevc-main10-320x240",  320u,  240u, 10u,  6u, 0u, 0u, 0u, 0u },
  };
  VDVH_SEGMENT Seg[3];
  char EncNv[32];
  char EncIntel[32];
  char DecNv[32];
  char DecIntel[32];
  char Note[128];
  int EncoderMain8[2];
  int EncoderMain10[2];
  int Decoder[2];
  int Ok = 1;
  uint32_t I;
  HRESULT Hr;

  memset (Seg, 0, sizeof (Seg));
  VdvhLoadD3D ();
  if ((k_vdvhD3D11Create == NULL) || (k_vdvhCreateFactory == NULL)) {
    return 1;
  }
  Hr = CoInitializeEx (NULL, COINIT_MULTITHREADED);
  if (FAILED (Hr) && (Hr != RPC_E_CHANGED_MODE)) {
    printf ("vdecvecgen: CoInitializeEx failed 0x%08lx\n", (unsigned long)Hr);
    return 1;
  }
  Hr = MFStartup (MF_VERSION, MFSTARTUP_FULL);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: MFStartup failed 0x%08lx\n", (unsigned long)Hr);
    (void)CoUninitialize ();
    return 1;
  }
  VdvhClsidVersion (&k_vdvhNvEncoder, L"C:\\Windows\\System32\\nvEncMFThevcx.dll", EncNv,
                    sizeof (EncNv));
  VdvhClsidVersion (&k_vdvhIntelEncoder, L"C:\\Windows\\System32\\mfx_mft_h265ve_64.dll",
                    EncIntel, sizeof (EncIntel));
  DecNv[0] = '\0';
  DecIntel[0] = '\0';
  if (EncNv[0] == '\0') {
    (void)strcpy (EncNv, "unknown");
  }
  if (EncIntel[0] == '\0') {
    (void)strcpy (EncIntel, "unknown");
  }
  if (DecNv[0] == '\0') {
    (void)strcpy (DecNv, "unknown");
  }
  if (DecIntel[0] == '\0') {
    (void)strcpy (DecIntel, "unknown");
  }

  /* 第一步：两家编码器各试编 2 帧（Main 与 Main10），两块显卡各建 HEVC 解码器。 */
  for (I = 0u; I < 2u; I++) {
    const CLSID *Clsid = (I == 0u) ? &k_vdvhNvEncoder : &k_vdvhIntelEncoder;
    UINT32 Vendor = (I == 0u) ? 0x10DEu : 0x8086u;
    VDVH_CONFIG Probe = Configs[0];
    BUF Raw = { 0 };

    Probe.Name = (I == 0u) ? "probe-nvidia" : "probe-intel";
    Probe.FrameCount = 2u;
    Probe.BitDepth = 8u;
    EncoderMain8[I] = 0;
    EncoderMain10[I] = 0;
    if (VdvhEncode (&Probe, Clsid, Vendor, &MFVideoFormat_NV12, eAVEncH265VProfile_Main_420_8,
                    2u, &Raw, NULL) != 0) {
      EncoderMain8[I] = 1;
      BufFree (&Raw);
      Probe.BitDepth = 10u;
      if (VdvhEncode (&Probe, Clsid, Vendor, &k_vdvhP010, eAVEncH265VProfile_Main_420_10,
                      2u, &Raw, NULL) != 0) {
        EncoderMain10[I] = 1;
      }
      BufFree (&Raw);
    }
    printf ("vdecvecgen: %s: Main %s, Main10 %s\n", Probe.Name,
            (EncoderMain8[I] != 0) ? "ok" : "FAILED",
            (EncoderMain10[I] != 0) ? "ok" : "FAILED");
  }
  if ((EncoderMain8[0] == 0) && (EncoderMain8[1] == 0)) {
    printf ("vdecvecgen: neither HEVC encoder can be built; stopping (no vector header written)\n");
    MFShutdown ();
    (void)CoUninitialize ();
    return 1;
  }
  if ((EncoderMain10[0] == 0) && (EncoderMain10[1] == 0)) {
    printf ("vdecvecgen: neither HEVC encoder can produce Main10; stopping (no vector header written)\n");
    MFShutdown ();
    (void)CoUninitialize ();
    return 1;
  }
  {
    VDVH_SESSION Probe0;
    VDVH_SESSION Probe1;

    memset (&Probe0, 0, sizeof (Probe0));
    memset (&Probe1, 0, sizeof (Probe1));
    Decoder[0] = VdvhSessionOpen (&Probe0, 0x10DEu, 320u, 256u, 10u, 320u, 240u);
    Decoder[1] = VdvhSessionOpen (&Probe1, 0x8086u, 320u, 256u, 10u, 320u, 240u);
    VdvhLoadedVersion (L"nvwgf2umx.dll", DecNv, sizeof (DecNv));
    if (DecNv[0] == '\0') {
      VdvhLoadedVersion (L"nvldumdx.dll", DecNv, sizeof (DecNv));
    }
    if (DecNv[0] == '\0') {
      VdvhLoadedVersion (L"nvapi64.dll", DecNv, sizeof (DecNv));
    }
    VdvhLoadedVersion (L"igd10iumd64.dll", DecIntel, sizeof (DecIntel));
    if (DecIntel[0] == '\0') {
      VdvhLoadedVersion (L"igd12umd64.dll", DecIntel, sizeof (DecIntel));
    }
    VdvhSessionClose (&Probe0);
    VdvhSessionClose (&Probe1);
  }
  if (DecNv[0] == '\0') {
    (void)strcpy (DecNv, "unknown");
  }
  if (DecIntel[0] == '\0') {
    (void)strcpy (DecIntel, "unknown");
  }
  if ((Decoder[0] == 0) || (Decoder[1] == 0)) {
    printf ("vdecvecgen: a D3D11 HEVC decoder could not be built; stopping (no vector header written)\n");
    MFShutdown ();
    (void)CoUninitialize ();
    return 1;
  }

  Note[0] = '\0';
  for (I = 0u; (I < 3u) && (Ok != 0); I++) {
    const VDVH_CONFIG *Cfg = &Configs[I];
    uint32_t Encoder = Cfg->Encoder;
    const CLSID *Clsid;
    UINT32 Vendor;
    const GUID *Input;
    UINT32 Profile;
    BUF Raw = { 0 };
    BUF Seq = { 0 };
    BUF Stream = { 0 };
    VDVH_SESSION SessionNv;
    VDVH_SESSION SessionIntel;
    uint32_t LengthSize = 4u;
    int HaveBothDecoders = 1;
    uint32_t F;

    if (EncoderMain8[Encoder] == 0) {
      Encoder = 1u - Encoder;
      (void)snprintf (Note, sizeof (Note),
                      "首选编码器不成，%s 改用另一家编码器出码", Cfg->Name);
      printf ("vdecvecgen: %s: the preferred encoder is not available, using the other one\n",
              Cfg->Name);
    }
    if ((Cfg->BitDepth >= 10u) && (EncoderMain10[Encoder] == 0)) {
      Encoder = 1u - Encoder;
      (void)snprintf (Note, sizeof (Note),
                      "首选编码器编不出 Main10，%s 改用另一家编码器出码", Cfg->Name);
      printf ("vdecvecgen: %s: the preferred encoder cannot produce Main10, using the other one\n",
              Cfg->Name);
    }
    if ((Cfg->BitDepth >= 10u) && (EncoderMain10[Encoder] == 0)) {
      printf ("vdecvecgen: %s: no encoder produces Main10; stopping\n", Cfg->Name);
      Ok = 0;
      break;
    }
    Clsid = (Encoder == 0u) ? &k_vdvhNvEncoder : &k_vdvhIntelEncoder;
    Vendor = (Encoder == 0u) ? 0x10DEu : 0x8086u;
    if (Cfg->BitDepth >= 10u) {
      Input = &k_vdvhP010;
      Profile = eAVEncH265VProfile_Main_420_10;
    } else {
      Input = &MFVideoFormat_NV12;
      Profile = eAVEncH265VProfile_Main_420_8;
    }
    if (VdvhEncode (Cfg, Clsid, Vendor, Input, Profile, Cfg->FrameCount, &Raw, &Seq) == 0) {
      printf ("vdecvecgen: %s: encode failed\n", Cfg->Name);
      BufFree (&Raw);
      BufFree (&Seq);
      Ok = 0;
      break;
    }
    if (VdvhNormalize (&Raw, &Seq, &Stream, &LengthSize) == 0) {
      printf ("vdecvecgen: %s: cannot convert the encoder output to Annex B\n", Cfg->Name);
      BufFree (&Raw);
      BufFree (&Seq);
      BufFree (&Stream);
      Ok = 0;
      break;
    }
    BufFree (&Raw);
    BufFree (&Seq);
    if (VdvhParseSegment (Stream.Data, Stream.Bytes, &Seg[I]) == 0) {
      printf ("vdecvecgen: %s: parse failed\n", Cfg->Name);
      BufFree (&Stream);
      Ok = 0;
      break;
    }
    BufFree (&Stream);
    Seg[I].Cfg = Cfg;
    if ((Seg[I].ProfileIdc != Profile) || (Seg[I].BitDepth != Cfg->BitDepth) ||
        (Seg[I].CodedWidth != Cfg->Width) || (Seg[I].CodedHeight < Cfg->Height) ||
        (Seg[I].Width != Cfg->Width) || (Seg[I].Height != Cfg->Height)) {
      printf ("vdecvecgen: %s: parsed %ux%u profile %u depth %u, expected %ux%u depth %u\n",
              Cfg->Name, (unsigned)Seg[I].Width, (unsigned)Seg[I].Height,
              (unsigned)Seg[I].ProfileIdc, (unsigned)Seg[I].BitDepth, (unsigned)Cfg->Width,
              (unsigned)Cfg->Height, (unsigned)Cfg->BitDepth);
      Ok = 0;
      break;
    }
    if (Seg[I].FrameCount != Cfg->FrameCount) {
      printf ("vdecvecgen: %s: parsed %u frame(s), expected %u\n", Cfg->Name,
              (unsigned)Seg[I].FrameCount, (unsigned)Cfg->FrameCount);
      Ok = 0;
      break;
    }
    memset (&SessionNv, 0, sizeof (SessionNv));
    memset (&SessionIntel, 0, sizeof (SessionIntel));
    HaveBothDecoders = VdvhSessionOpen (&SessionNv, 0x10DEu, Seg[I].CodedWidth,
                                        Seg[I].CodedHeight, Seg[I].BitDepth,
                                        Seg[I].Width, Seg[I].Height);
    if (HaveBothDecoders != 0) {
      HaveBothDecoders = VdvhSessionOpen (&SessionIntel, 0x8086u, Seg[I].CodedWidth,
                                          Seg[I].CodedHeight, Seg[I].BitDepth,
                                          Seg[I].Width, Seg[I].Height);
    }
    if (HaveBothDecoders == 0) {
      printf ("vdecvecgen: %s: reference decoder could not be built\n", Cfg->Name);
      VdvhSessionClose (&SessionNv);
      VdvhSessionClose (&SessionIntel);
      Ok = 0;
      break;
    }
    for (F = 0u; (F < Seg[I].FrameCount) && (Ok != 0); F++) {
      uint32_t CrcNv = 0u;
      uint32_t CrcIntel = 0u;
      VPG_VEC_DIFF DiffNv;
      VPG_VEC_DIFF DiffIntel;
      uint32_t DisplayIndex = 0u;
      uint32_t D;

      for (D = 0u; D < Seg[I].DisplayCount; D++) {
        if (Seg[I].Display[D] == F) {
          DisplayIndex = D;
          break;
        }
      }
      if ((VdvhDecodeFrame (&SessionNv, &Seg[I].Frames[F], DisplayIndex, &CrcNv, &DiffNv) == 0) ||
          (VdvhDecodeFrame (&SessionIntel, &Seg[I].Frames[F], DisplayIndex, &CrcIntel,
                            &DiffIntel) == 0)) {
        printf ("vdecvecgen: %s: frame %u (decode order): reference decode failed\n",
                Cfg->Name, (unsigned)F);
        Ok = 0;
        break;
      }
      if (CrcNv != CrcIntel) {
        printf ("vdecvecgen: %s: frame %u (decode order, display %u): the two adapters differ: "
                "NVIDIA 0x%08x, Intel 0x%08x\n", Cfg->Name, (unsigned)F, (unsigned)DisplayIndex,
                (unsigned)CrcNv, (unsigned)CrcIntel);
        Ok = 0;
        break;
      }
      if ((DiffNv.Bad != 0u) || (DiffIntel.Bad != 0u)) {
        printf ("vdecvecgen: %s: frame %u (display %u): the reference differs from the source "
                "pattern: %u/%u macroblock(s) over the limit on NVIDIA, %u/%u on Intel "
                "(worst %u, %u)\n", Cfg->Name, (unsigned)F, (unsigned)DisplayIndex,
                (unsigned)DiffNv.Bad, (unsigned)DiffNv.MbCount, (unsigned)DiffIntel.Bad,
                (unsigned)DiffIntel.MbCount, (unsigned)DiffNv.Worst, (unsigned)DiffIntel.Worst);
        Ok = 0;
        break;
      }
      Seg[I].Frames[F].Crc32 = CrcNv;
      Seg[I].Diff[DisplayIndex] = (DiffNv.Worst >= DiffIntel.Worst) ? DiffNv : DiffIntel;
      printf ("vdecvecgen: %s: frame %u (display %u) %s, %u slice(s), POC %d, CRC32 0x%08x\n",
              Cfg->Name, (unsigned)F, (unsigned)DisplayIndex,
              (Seg[I].Frames[F].FrameType == HPHE_SLICE_I) ? "I" :
              ((Seg[I].Frames[F].FrameType == HPHE_SLICE_P) ? "P" : "B"),
              (unsigned)Seg[I].Frames[F].SliceCount, (int)Seg[I].Frames[F].Poc,
              (unsigned)CrcNv);
    }
    VdvhSessionClose (&SessionNv);
    VdvhSessionClose (&SessionIntel);
    if (Ok == 0) {
      break;
    }
  }
  if (Ok != 0) {
    Ok = VdvhWriteHeader (Path, Seg, 3u, EncNv, EncIntel, DecNv, DecIntel,
                          (Note[0] != '\0') ? Note : "三段都由首选编码器出码。");
  }
  for (I = 0u; I < 3u; I++) {
    uint32_t J;

    for (J = 0u; J < Seg[I].FrameCount; J++) {
      free (Seg[I].Frames[J].Data);
      free (Seg[I].Frames[J].PicParams);
      free (Seg[I].Frames[J].Qmatrix);
      free (Seg[I].Frames[J].Slices);
    }
    free (Seg[I].Params);
  }
  MFShutdown ();
  (void)CoUninitialize ();
  return (Ok != 0) ? 0 : 1;
}

#endif /* VDECVECGEN_HEVC_H */
