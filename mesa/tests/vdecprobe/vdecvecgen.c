/*
 * gpu-win/mesa/tests/vdecprobe/vdecvecgen.c：用系统 Media Foundation 的 H.264
 * 编码器生成探针向量，再用系统解码器给出参照 CRC32，写成 vdecprobe_vectors.h。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-VDEC
 *
 * 编码器是 CLSID_CMSH264EncoderMFT，输入 320x240 的 NV12（图样见 vdecprobe_gen.h 的
 * VpgVecLuma），前三段三帧（关键帧、P、P）。三段：Baseline（CAVLC）、Main（CABAC）、
 * High（CAVLC、8x8 变换）；High 段设 CODECAPI_AVEncSliceControlMode 与
 * CODECAPI_AVEncSliceControlSize 让每帧四片，设不了时每帧一片。第四段在 Main 上开一个
 * B 帧；编码器不接受或码流里没有 B 片时不写这一段。编码器输出不是起始码格式时按 AVCC
 * 的长度前缀换成起始码格式。
 *
 * High 段用 CAVLC：编码器只在质量模式、质量与速度取 100 时打开 8x8 变换，这时 CABAC
 * 码流连系统解码器也解不出来（mfh264enc.dll 10.0.26100.9549：关键帧整帧输出亮度 16、
 * 色度 128；开发板的硬件解码单元从第二个宏块起解错并报错误位）。同一设置下 CAVLC 的
 * 码流能正常解码，8x8 变换照样打开。
 *
 * 参照是 CLSID_CMSH264DecoderMFT，输出 NV12；每帧对裁剪后的 Y 平面与 UV 平面依次算
 * CRC32（多项式 0xEDB88320）。解码器按显示顺序输出，带 B 段时按 POC 把显示顺序对回
 * 解码顺序（VDV_FRAME.DecodeIndex）。参照的每一帧另与源图样逐宏块比亮度
 * （VpgVecLumaDiff），有宏块的平均绝对差超过 VPG_VEC_MB_LIMIT 时不写头文件、退出码 1：
 * 那样的参照是系统解码器没有解出来的结果，拿它的 CRC 当期望会让正确的解码判为失败。
 *
 * 只编 x64：系统编码器与解码器只在电脑上有，程序也不碰本驱动与开发板。不开窗口，
 * 不写注册表。输出的头文件只含数据与生成命令、工具版本，不含时间，连续运行两次
 * 生成的内容相同。
 *
 * -mp4 <文件> [-codec h264|hevc|av1] [-verify]：用 MF 的 Sink Writer 写一段 1280x720、
 * 30 帧每秒、10 秒的短片，图样是 vdecprobe_gen.h 的 VpgClipLuma（平滑渐变上一个 32x32
 * 方块每帧右移 8 像素），给开发板上的浏览器与播放器检验硬件解码。不给 -codec 时用系统的
 * H.264 编码器，输出与加 -codec 之前逐字节相同；hevc、av1 打开
 * MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS，由电脑上的硬件编码 MFT 编（系统没有这两种软件
 * 编码器）。-verify 写完后用 Source Reader（允许硬件解码）读回，核帧数与三帧的亮度。
 * 与上面的向量生成互不影响：不带 -mp4 时行为不变。
 */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mfobjects.h>
#include <mfreadwrite.h>
#include <strmif.h>
#include <codecapi.h>
#include <mferror.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vdecprobe_h264.h"
#include "vdecprobe_gen.h"

#define VDV_WIDTH   320u
#define VDV_HEIGHT  240u
#define VDV_MAX_FRAMES 8u
#define VDV_FRAME_RATE_NUM 30u
#define VDV_FRAME_RATE_DEN 1u
#define VDV_BITRATE 1000000u

/* -mp4 短片：1280x720、30 帧每秒、10 秒、2 Mbit/s。时间基是 100 纳秒，一帧
 * 333333 个基；方块每帧右移 8 像素，走完行程回到左边缘。 */
#define VMP4_WIDTH    1280u
#define VMP4_HEIGHT   720u
#define VMP4_FPS      30u
#define VMP4_SECONDS  10u
#define VMP4_FRAMES   (VMP4_FPS * VMP4_SECONDS)
#define VMP4_TICKS    (10000000u / VMP4_FPS)
#define VMP4_BITRATE  2000000u
#define VMP4_BLOCK    32u
#define VMP4_BLOCK_Y  96u
#define VMP4_STEP     8u

/* 编码器与解码器的 CLSID。wmcodecdsp.h 只声明符号，避免为此链入额外的导入库，这里写出
 * 头文件里的 DECLSPEC_UUID 值。 */
static const CLSID k_clsidEncoder = {
  0x6ca50344, 0x051a, 0x4ded, { 0x97, 0x79, 0xa4, 0x33, 0x05, 0x16, 0x5e, 0x35 }
};
static const CLSID k_clsidDecoder = {
  0x62ce7e72, 0x4c71, 0x4d20, { 0xb1, 0x5d, 0x45, 0x28, 0x31, 0xa8, 0x7d, 0x9d }
};
/* IID_ICodecAPI 在 strmiids.lib 里，同样写出 GUID 避免多链一个库。 */
static const IID k_iidCodecApi = {
  0x901db4c7, 0x31ce, 0x41a2, { 0x85, 0xdc, 0x8f, 0xa0, 0xbf, 0x41, 0xb8, 0xda }
};
/* ICodecAPI 的属性 GUID 在 strmiids.lib 里，按 codecapi.h 的值写出。 */
static const GUID k_codecBPicture = {
  0x8d390aac, 0xdc5c, 0x4200, { 0xb5, 0x7f, 0x81, 0x4d, 0x04, 0xba, 0xba, 0xb2 }
};
static const GUID k_codecRateControl = {
  0x1c0608e9, 0x370c, 0x4710, { 0x8a, 0x58, 0xcb, 0x61, 0x81, 0xc4, 0x24, 0x23 }
};
static const GUID k_codecCabac = {
  0xee6cad62, 0xd305, 0x4248, { 0xa5, 0x0e, 0xe1, 0xb2, 0x55, 0xf7, 0xca, 0xf8 }
};
static const GUID k_codecSliceMode = {
  0xe9e782ef, 0x5f18, 0x44c9, { 0xa9, 0x0b, 0xe9, 0xc3, 0xc2, 0xc1, 0x7b, 0x0b }
};
static const GUID k_codecSliceSize = {
  0x92f51df3, 0x07a5, 0x4172, { 0xae, 0xfe, 0xc6, 0x9c, 0xa3, 0xb6, 0x0e, 0x35 }
};
static const GUID k_codecQuality = {
  0xfcbf57a3, 0x7ea5, 0x4b0c, { 0x96, 0x44, 0x69, 0xb4, 0x0c, 0x39, 0xc3, 0x91 }
};
static const GUID k_codecQualityVsSpeed = {
  0x98332df8, 0x03cd, 0x476b, { 0x89, 0xfa, 0x3f, 0x9e, 0x44, 0x2d, 0xec, 0x9f }
};
static const GUID k_codecEncodeQp = {
  0x2cb5696b, 0x23fb, 0x4ce1, { 0xa0, 0xf9, 0xef, 0x5b, 0x90, 0xfd, 0x55, 0xca }
};

typedef struct {
  uint8_t *Data;
  size_t   Bytes;
  size_t   Cap;
} BUF;

static void
BufFree (BUF *B)
{
  free (B->Data);
  B->Data  = NULL;
  B->Bytes = 0;
  B->Cap   = 0;
}

static int
BufAppend (BUF *B, const void *Src, size_t Bytes)
{
  size_t Need;
  uint8_t *New;

  if (Bytes == 0u) {
    return 1;
  }
  Need = B->Bytes + Bytes;
  if (Need > B->Cap) {
    size_t Cap = (B->Cap == 0u) ? 4096u : B->Cap;
    while (Cap < Need) {
      Cap *= 2u;
    }
    New = (uint8_t *)realloc (B->Data, Cap);
    if (New == NULL) {
      return 0;
    }
    B->Data = New;
    B->Cap  = Cap;
  }
  memcpy (B->Data + B->Bytes, Src, Bytes);
  B->Bytes = Need;
  return 1;
}

/* ---- CRC32（多项式 0xEDB88320） ---------------------------------------------------------------------------------- */

static uint32_t
Crc32Update (uint32_t Crc, const uint8_t *Data, size_t Bytes)
{
  size_t I;
  unsigned Bit;

  for (I = 0; I < Bytes; I++) {
    Crc ^= Data[I];
    for (Bit = 0; Bit < 8u; Bit++) {
      Crc = (Crc >> 1) ^ ((Crc & 1u) ? 0xEDB88320u : 0u);
    }
  }
  return Crc;
}

/* ---- 图样：平滑渐变加一个 32x32 方块，方块每帧右移 8 像素（vdecprobe_gen.h 的 VpgVecLuma） ---------------------- */

static void
FillPattern (uint8_t *Dst, uint32_t Frame)
{
  uint32_t X;
  uint32_t Y;
  uint8_t *Uv = Dst + (VDV_WIDTH * VDV_HEIGHT);

  for (Y = 0; Y < VDV_HEIGHT; Y++) {
    for (X = 0; X < VDV_WIDTH; X++) {
      Dst[Y * VDV_WIDTH + X] = VpgVecLuma (X, Y, VDV_WIDTH, VDV_HEIGHT, Frame);
    }
  }
  for (Y = 0; Y < (VDV_HEIGHT / 2u); Y++) {
    for (X = 0; X < (VDV_WIDTH / 2u); X++) {
      Uv[Y * VDV_WIDTH + 2u * X]     = VpgVecCb (Frame);
      Uv[Y * VDV_WIDTH + 2u * X + 1u] = VpgVecCr (Frame);
    }
  }
}

/* ---- 生成参数与结果 ---------------------------------------------------------------------------------------------- */

typedef struct {
  const char *Name;
  uint32_t    Profile;     /* eAVEncH264VProfile 的取值 */
  int         Cabac;
  int         FourSlices;  /* 1：设每帧四片；0：每帧一片 */
  uint32_t    FrameCount;
  uint32_t    BPictureCount;
} VDV_CONFIG;

typedef struct {
  const char *Name;
  uint8_t  *Data;
  size_t    Bytes;
  uint32_t  FrameCount;      /* 解码顺序的帧数 */
  int32_t   DecodePoc[VDV_MAX_FRAMES];
  uint32_t  DecodeSlices[VDV_MAX_FRAMES];
  uint32_t  DecodeKind[VDV_MAX_FRAMES];
  int       HasBFrame;
  uint32_t  ProfileIdc;
  uint32_t  Width;
  uint32_t  Height;
  uint32_t  EntropyCabac;
  uint32_t  Transform8x8;
  uint32_t  SliceControlMode; /* 1：编码器接受了片控制属性 */
  uint32_t  Crc[VDV_MAX_FRAMES];      /* 显示顺序 */
  VPG_VEC_DIFF Diff[VDV_MAX_FRAMES];  /* 显示顺序：参照解码与源图样逐宏块比亮度 */
  uint32_t  OutputCount;
  int32_t   DisplayPoc[VDV_MAX_FRAMES];
  uint32_t  DisplayDecodeIndex[VDV_MAX_FRAMES];
} VDV_ENCODED;

/* ---- 系统 DLL 版本 ----------------------------------------------------------------------------------------------- */

typedef BOOL (WINAPI *PFN_GETSIZE) (LPCWSTR, LPDWORD);
typedef BOOL (WINAPI *PFN_GETINFO) (LPCWSTR, DWORD, DWORD, LPVOID);
typedef BOOL (WINAPI *PFN_QUERY) (LPCVOID, LPCWSTR, LPVOID *, PUINT);

static void
QueryDllVersion (const wchar_t *Dll, char *Out, size_t Cap)
{
  HMODULE Ver = LoadLibraryW (L"version.dll");
  PFN_GETSIZE GetSize;
  PFN_GETINFO GetInfo;
  PFN_QUERY Query;
  VS_FIXEDFILEINFO *Fixed = NULL;
  UINT FixedBytes = 0;
  DWORD Size = 0;
  void *Block;

  Out[0] = '\0';
  if (Ver == NULL) {
    printf ("vdecvecgen: cannot load version.dll (%lu)\n", (unsigned long)GetLastError ());
    return;
  }
  GetSize = (PFN_GETSIZE)(void *)GetProcAddress (Ver, "GetFileVersionInfoSizeW");
  GetInfo = (PFN_GETINFO)(void *)GetProcAddress (Ver, "GetFileVersionInfoW");
  Query   = (PFN_QUERY)(void *)GetProcAddress (Ver, "VerQueryValueW");
  if ((GetSize == NULL) || (GetInfo == NULL) || (Query == NULL)) {
    printf ("vdecvecgen: version.dll has no version API\n");
    FreeLibrary (Ver);
    return;
  }
  {
    DWORD Handle = 0u;
    Size = GetSize (Dll, &Handle);
    if (Size == 0u) {
      DWORD (WINAPI *ExSize) (DWORD, LPCWSTR, LPDWORD);
      ExSize = (DWORD (WINAPI *) (DWORD, LPCWSTR, LPDWORD))(void *)
               GetProcAddress (Ver, "GetFileVersionInfoSizeExW");
      if (ExSize != NULL) {
        Handle = 0u;
        Size = ExSize (2u, Dll, &Handle);
      }
    }
  }
  if (Size == 0u) {
    printf ("vdecvecgen: no version resource in <%ls> (attr 0x%08lx, %lu, size fn %p)\n", Dll,
            (unsigned long)GetFileAttributesW (Dll), (unsigned long)GetLastError (),
            (void *)GetSize);
    FreeLibrary (Ver);
    return;
  }
  Block = malloc (Size);
  if (Block == NULL) {
    FreeLibrary (Ver);
    return;
  }
  if (GetInfo (Dll, 0u, Size, Block) != 0) {
    wchar_t *Text = NULL;
    UINT TextBytes = 0;
    if ((Query (Block, L"\\StringFileInfo\\040904B0\\FileVersion", (LPVOID *)&Text,
                &TextBytes) != 0) && (Text != NULL) && (TextBytes > 0u)) {
      size_t I;
      (void)snprintf (Out, Cap, "%ls", Text);
      for (I = 0u; Out[I] != '\0'; I++) {
        if (Out[I] == ' ') {
          Out[I] = '\0';
          break;
        }
      }
    } else if ((Query (Block, L"\\", (LPVOID *)&Fixed, &FixedBytes) != 0) &&
               (Fixed != NULL) && (FixedBytes >= sizeof (*Fixed))) {
      (void)snprintf (Out, Cap, "%u.%u.%u.%u",
                      (unsigned)(Fixed->dwFileVersionMS >> 16),
                      (unsigned)(Fixed->dwFileVersionMS & 0xFFFFu),
                      (unsigned)(Fixed->dwFileVersionLS >> 16),
                      (unsigned)(Fixed->dwFileVersionLS & 0xFFFFu));
    } else {
      printf ("vdecvecgen: cannot read the version block of %ls\n", Dll);
    }
  } else {
    printf ("vdecvecgen: GetFileVersionInfoW failed for %ls\n", Dll);
  }
  free (Block);
  FreeLibrary (Ver);
}

/* ---- 编码器 ------------------------------------------------------------------------------------------------------ */

static int
ApiSetU32 (ICodecAPI *Api, const GUID *Id, uint32_t Value)
{
  VARIANT Var;

  memset (&Var, 0, sizeof (Var));
  Var.vt    = VT_UI4;
  Var.ulVal = Value;
  return (Api->lpVtbl->SetValue (Api, Id, &Var) == S_OK) ? 1 : 0;
}

static void
ApiSetBool (ICodecAPI *Api, const GUID *Id, int Value)
{
  VARIANT Var;

  memset (&Var, 0, sizeof (Var));
  Var.vt    = VT_BOOL;
  Var.boolVal = (Value != 0) ? VARIANT_TRUE : VARIANT_FALSE;
  (void)Api->lpVtbl->SetValue (Api, Id, &Var);
}

static HRESULT
MakeVideoType (IMFMediaType **Type, const GUID *Subtype, uint32_t Width, uint32_t Height)
{
  IMFMediaType *T = NULL;
  HRESULT Hr;

  Hr = MFCreateMediaType (&T);
  if (FAILED (Hr)) {
    return Hr;
  }
  (void)T->lpVtbl->SetGUID (T, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
  (void)T->lpVtbl->SetGUID (T, &MF_MT_SUBTYPE, Subtype);
  (void)T->lpVtbl->SetUINT32 (T, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  (void)T->lpVtbl->SetUINT64 (T, &MF_MT_FRAME_SIZE,
                              ((uint64_t)Width << 32) | (uint32_t)Height);
  (void)T->lpVtbl->SetUINT64 (T, &MF_MT_FRAME_RATE,
                              ((uint64_t)VDV_FRAME_RATE_NUM << 32) | VDV_FRAME_RATE_DEN);
  (void)T->lpVtbl->SetUINT64 (T, &MF_MT_PIXEL_ASPECT_RATIO,
                              ((uint64_t)1u << 32) | 1u);
  *Type = T;
  return S_OK;
}

static HRESULT
SetEncoderTypes (IMFTransform *Enc, const VDV_CONFIG *Cfg, IMFMediaType **OutType,
                 IMFMediaType **InType)
{
  IMFMediaType *Out = NULL;
  IMFMediaType *In = NULL;
  HRESULT Hr;

  Hr = MakeVideoType (&Out, &MFVideoFormat_H264, VDV_WIDTH, VDV_HEIGHT);
  if (FAILED (Hr)) {
    return Hr;
  }
  (void)Out->lpVtbl->SetUINT32 (Out, &MF_MT_MPEG2_PROFILE, Cfg->Profile);
  (void)Out->lpVtbl->SetUINT32 (Out, &MF_MT_MPEG2_LEVEL, eAVEncH264VLevel4);
  (void)Out->lpVtbl->SetUINT32 (Out, &MF_MT_AVG_BITRATE, VDV_BITRATE);
  Hr = Enc->lpVtbl->SetOutputType (Enc, 0u, Out, 0u);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: %s: SetOutputType failed 0x%08lx\n", Cfg->Name, (unsigned long)Hr);
    Out->lpVtbl->Release (Out);
    return Hr;
  }
  Hr = MakeVideoType (&In, &MFVideoFormat_NV12, VDV_WIDTH, VDV_HEIGHT);
  if (FAILED (Hr)) {
    Out->lpVtbl->Release (Out);
    return Hr;
  }
  Hr = Enc->lpVtbl->SetInputType (Enc, 0u, In, 0u);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: %s: SetInputType(NV12) failed 0x%08lx\n", Cfg->Name, (unsigned long)Hr);
    In->lpVtbl->Release (In);
    Out->lpVtbl->Release (Out);
    return Hr;
  }
  *OutType = Out;
  *InType  = In;
  return S_OK;
}

static HRESULT
DrainEncoder (IMFTransform *Enc, BUF *Raw)
{
  MFT_OUTPUT_STREAM_INFO Info;
  HRESULT Hr;

  Hr = Enc->lpVtbl->GetOutputStreamInfo (Enc, 0u, &Info);
  if (FAILED (Hr)) {
    return Hr;
  }
  for (;;) {
    MFT_OUTPUT_DATA_BUFFER Odb;
    IMFSample *Sample = NULL;
    IMFMediaBuffer *Buf = NULL;
    IMFMediaBuffer *Contig = NULL;
    BYTE *Ptr = NULL;
    DWORD Bytes = 0;
    DWORD Status = 0u;

    memset (&Odb, 0, sizeof (Odb));
    Odb.dwStreamID = 0u;
    if ((Info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0u) {
      Hr = MFCreateSample (&Sample);
      if (FAILED (Hr)) {
        return Hr;
      }
      Hr = MFCreateMemoryBuffer (Info.cbSize, &Buf);
      if (FAILED (Hr)) {
        Sample->lpVtbl->Release (Sample);
        return Hr;
      }
      (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
    }
    Odb.pSample = Sample;
    Hr = Enc->lpVtbl->ProcessOutput (Enc, 0u, 1u, &Odb, &Status);
    if ((Hr == MF_E_TRANSFORM_NEED_MORE_INPUT) || (Hr == MF_E_TRANSFORM_STREAM_CHANGE)) {
      if (Sample != NULL) {
        Sample->lpVtbl->Release (Sample);
      }
      if (Buf != NULL) {
        Buf->lpVtbl->Release (Buf);
      }
      if (Hr == MF_E_TRANSFORM_STREAM_CHANGE) {
        continue;
      }
      return S_OK;
    }
    if (FAILED (Hr)) {
      if (Sample != NULL) {
        Sample->lpVtbl->Release (Sample);
      }
      if (Buf != NULL) {
        Buf->lpVtbl->Release (Buf);
      }
      return Hr;
    }
    if ((Odb.pSample != NULL) && (SUCCEEDED (Odb.pSample->lpVtbl->ConvertToContiguousBuffer (Odb.pSample, &Contig))) &&
        (SUCCEEDED (Contig->lpVtbl->Lock (Contig, &Ptr, NULL, &Bytes))) && (Bytes > 0u)) {
      if (BufAppend (Raw, Ptr, (size_t)Bytes) == 0) {
        Contig->lpVtbl->Unlock (Contig);
        Contig->lpVtbl->Release (Contig);
        Odb.pSample->lpVtbl->Release (Odb.pSample);
        if (Sample != NULL) {
          Sample->lpVtbl->Release (Sample);
        }
        return E_OUTOFMEMORY;
      }
      (void)Contig->lpVtbl->Unlock (Contig);
    }
    if (Contig != NULL) {
      Contig->lpVtbl->Release (Contig);
    }
    if (Odb.pSample != NULL) {
      Odb.pSample->lpVtbl->Release (Odb.pSample);
    }
    if (Sample != NULL) {
      Sample->lpVtbl->Release (Sample);
    }
    if (Buf != NULL) {
      Buf->lpVtbl->Release (Buf);
    }
    if (Odb.pEvents != NULL) {
      Odb.pEvents->lpVtbl->Release (Odb.pEvents);
    }
  }
}

static HRESULT
EncodeSegment (const VDV_CONFIG *Cfg, BUF *Raw, BUF *SeqHeader)
{
  IMFTransform *Enc = NULL;
  ICodecAPI *Api = NULL;
  IMFMediaType *OutType = NULL;
  IMFMediaType *InType = NULL;
  HRESULT Hr;
  uint32_t I;

  Hr = CoCreateInstance (&k_clsidEncoder, NULL, CLSCTX_INPROC_SERVER, &IID_IMFTransform,
                         (void **)&Enc);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: %s: CoCreateInstance encoder failed 0x%08lx\n",
            Cfg->Name, (unsigned long)Hr);
    return Hr;
  }
  if (SUCCEEDED (Enc->lpVtbl->QueryInterface (Enc, &k_iidCodecApi, (void **)&Api))) {
    ApiSetU32 (Api, &k_codecBPicture, Cfg->BPictureCount);
    ApiSetU32 (Api, &k_codecRateControl, eAVEncCommonRateControlMode_CBR);
    if (Cfg->Profile == eAVEncH264VProfile_High) {
      /* High 档用基于质量的 VBR 与较低的 QP，让编码器真正用上 8x8 变换。 */
      ApiSetU32 (Api, &k_codecRateControl, eAVEncCommonRateControlMode_Quality);
      ApiSetU32 (Api, &k_codecQuality, 90u);
      ApiSetU32 (Api, &k_codecQualityVsSpeed, 100u);
      ApiSetU32 (Api, &k_codecEncodeQp, 20u);
    }
    ApiSetBool (Api, &k_codecCabac, Cfg->Cabac);
    if (Cfg->FourSlices != 0) {
      if ((Api->lpVtbl->IsSupported (Api, &k_codecSliceMode) == S_OK) &&
          (ApiSetU32 (Api, &k_codecSliceMode, 0u) != 0) &&
          (Api->lpVtbl->IsSupported (Api, &k_codecSliceSize) == S_OK) &&
          (ApiSetU32 (Api, &k_codecSliceSize,
                     (VDV_WIDTH / 16u) * (VDV_HEIGHT / 16u) / 4u) != 0)) {
        /* 320x240 有 20x15 = 300 个宏块，按 75 个宏块一片得到四片。 */
      }
    }
  }
  Hr = SetEncoderTypes (Enc, Cfg, &OutType, &InType);
  if (SUCCEEDED (Hr)) {
    uint32_t FrameBytes = VDV_WIDTH * VDV_HEIGHT * 3u / 2u;
    uint8_t *Pixels = (uint8_t *)malloc (FrameBytes);

    if (Pixels == NULL) {
      Hr = E_OUTOFMEMORY;
    } else {
      (void)Enc->lpVtbl->ProcessMessage (Enc, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);
      (void)Enc->lpVtbl->ProcessMessage (Enc, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
      for (I = 0; (I < Cfg->FrameCount) && SUCCEEDED (Hr); I++) {
        IMFSample *Sample = NULL;
        IMFMediaBuffer *Buf = NULL;
        BYTE *Ptr = NULL;
        LONGLONG Time = (LONGLONG)I * 333333;

        FillPattern (Pixels, I);
        Hr = MFCreateSample (&Sample);
        if (SUCCEEDED (Hr)) {
          Hr = MFCreateMemoryBuffer (FrameBytes, &Buf);
        }
        if (SUCCEEDED (Hr)) {
          Hr = Buf->lpVtbl->Lock (Buf, &Ptr, NULL, NULL);
        }
        if (SUCCEEDED (Hr)) {
          memcpy (Ptr, Pixels, FrameBytes);
          (void)Buf->lpVtbl->Unlock (Buf);
          (void)Buf->lpVtbl->SetCurrentLength (Buf, FrameBytes);
          (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
          (void)Sample->lpVtbl->SetSampleTime (Sample, Time);
          (void)Sample->lpVtbl->SetSampleDuration (Sample, 333333);
          Hr = Enc->lpVtbl->ProcessInput (Enc, 0u, Sample, 0u);
          if (Hr == MF_E_NOTACCEPTING) {
            Hr = DrainEncoder (Enc, Raw);
            if (SUCCEEDED (Hr)) {
              Hr = Enc->lpVtbl->ProcessInput (Enc, 0u, Sample, 0u);
            }
          }
          if (FAILED (Hr)) {
            printf ("vdecvecgen: %s: ProcessInput frame %u failed 0x%08lx\n",
                    Cfg->Name, (unsigned)I, (unsigned long)Hr);
          }
        }
        if (Buf != NULL) {
          Buf->lpVtbl->Release (Buf);
        }
        if (Sample != NULL) {
          Sample->lpVtbl->Release (Sample);
        }
        if (SUCCEEDED (Hr)) {
          Hr = DrainEncoder (Enc, Raw);
        }
      }
      free (Pixels);
    }
  }
  if (SUCCEEDED (Hr)) {
    (void)Enc->lpVtbl->ProcessMessage (Enc, MFT_MESSAGE_COMMAND_DRAIN, 0u);
    Hr = DrainEncoder (Enc, Raw);
  }
  if (SeqHeader != NULL) {
    /* 输出媒体类型上的序列头（SPS/PPS），可能是 AVCC 也可能是起始码格式。 */
    if (OutType != NULL) {
      uint8_t Blob[1024];
      UINT32 BlobBytes = 0u;
      if (SUCCEEDED (OutType->lpVtbl->GetBlob (OutType, &MF_MT_MPEG_SEQUENCE_HEADER,
                                               Blob, (UINT32)sizeof (Blob), &BlobBytes)) &&
          (BlobBytes > 0u)) {
        if (BufAppend (SeqHeader, Blob, (size_t)BlobBytes) == 0) {
          Hr = E_OUTOFMEMORY;
        }
      }
    }
  }
  if (InType != NULL) {
    InType->lpVtbl->Release (InType);
  }
  if (OutType != NULL) {
    OutType->lpVtbl->Release (OutType);
  }
  if (Api != NULL) {
    Api->lpVtbl->Release (Api);
  }
  Enc->lpVtbl->Release (Enc);
  if (SUCCEEDED (Hr) && (Raw->Bytes == 0u)) {
    printf ("vdecvecgen: %s: encoder produced no output sample (drain hr 0x%08lx)\n",
            Cfg->Name, (unsigned long)Hr);
    Hr = E_FAIL;
  }
  return Hr;
}

/* ---- 换成起始码格式 ---------------------------------------------------------------------------------------------- */

static int
HasStartCode (const uint8_t *Data, size_t Bytes)
{
  if ((Bytes >= 4u) && (Data[0] == 0u) && (Data[1] == 0u) && (Data[2] == 0u) && (Data[3] == 1u)) {
    return 1;
  }
  if ((Bytes >= 3u) && (Data[0] == 0u) && (Data[1] == 0u) && (Data[2] == 1u)) {
    return 1;
  }
  return 0;
}

/* 把一段 AVCC（4 字节长度前缀）或 avcC 配置记录换成起始码格式。 */
static int
AppendAvcc (BUF *Out, const uint8_t *Data, size_t Bytes)
{
  static const uint8_t Start4[4] = { 0u, 0u, 0u, 1u };
  size_t Pos = 0u;

  while (Pos + 4u <= Bytes) {
    uint32_t Len = ((uint32_t)Data[Pos] << 24) | ((uint32_t)Data[Pos + 1u] << 16) |
                   ((uint32_t)Data[Pos + 2u] << 8) | (uint32_t)Data[Pos + 3u];

    Pos += 4u;
    if ((Len == 0u) || (Pos + Len > Bytes)) {
      return 0;
    }
    if ((BufAppend (Out, Start4, 4u) == 0) || (BufAppend (Out, Data + Pos, Len) == 0)) {
      return 0;
    }
    Pos += Len;
  }
  return (Pos == Bytes) ? 1 : 0;
}

static int
AppendAvccRecord (BUF *Out, const uint8_t *Data, size_t Bytes)
{
  static const uint8_t Start4[4] = { 0u, 0u, 0u, 1u };
  size_t Pos;
  unsigned I;
  unsigned Count;

  if ((Bytes < 7u) || (Data[0] != 1u)) {
    return 0;
  }
  Pos = 5u;
  Count = Data[Pos] & 0x1Fu;
  Pos++;
  for (I = 0; I < Count; I++) {
    uint16_t Len;
    if (Pos + 2u > Bytes) {
      return 0;
    }
    Len = (uint16_t)(((uint16_t)Data[Pos] << 8) | Data[Pos + 1u]);
    Pos += 2u;
    if (Pos + Len > Bytes) {
      return 0;
    }
    if ((BufAppend (Out, Start4, 4u) == 0) || (BufAppend (Out, Data + Pos, Len) == 0)) {
      return 0;
    }
    Pos += Len;
  }
  if (Pos >= Bytes) {
    return 0;
  }
  Count = Data[Pos];
  Pos++;
  for (I = 0; I < Count; I++) {
    uint16_t Len;
    if (Pos + 2u > Bytes) {
      return 0;
    }
    Len = (uint16_t)(((uint16_t)Data[Pos] << 8) | Data[Pos + 1u]);
    Pos += 2u;
    if (Pos + Len > Bytes) {
      return 0;
    }
    if ((BufAppend (Out, Start4, 4u) == 0) || (BufAppend (Out, Data + Pos, Len) == 0)) {
      return 0;
    }
    Pos += Len;
  }
  return 1;
}

/* 把编码器的原始输出换成起始码格式；序列头没有在样例里出现时补在最前。 */
static int
NormalizeStream (const BUF *Raw, const BUF *Seq, BUF *Out)
{
  static const uint8_t Start4[4] = { 0u, 0u, 0u, 1u };
  int RawAnnexB;
  int RawHasSps = 0;

  RawAnnexB = HasStartCode (Raw->Data, Raw->Bytes);
  if (RawAnnexB != 0) {
    VPH_NAL Nal;
    size_t Scan = 0u;
    while (VphNextNal (Raw->Data, Raw->Bytes, &Scan, &Nal) != 0) {
      if ((Raw->Data[Nal.Header] & 0x1Fu) == 7u) {
        RawHasSps = 1;
      }
    }
  }
  if ((Seq->Bytes > 0u) && (RawHasSps == 0)) {
    if (HasStartCode (Seq->Data, Seq->Bytes) != 0) {
      if (BufAppend (Out, Seq->Data, Seq->Bytes) == 0) {
        return 0;
      }
    } else if ((Seq->Data[0] == 1u) && (AppendAvccRecord (Out, Seq->Data, Seq->Bytes) != 0)) {
      /* avcC 记录换完。 */
    } else if (AppendAvcc (Out, Seq->Data, Seq->Bytes) != 0) {
      /* 长度前缀的 NAL 换完。 */
    } else {
      return 0;
    }
    /* 补一个 4 字节起始码，保证后面的样例不与序列头粘连。 */
    if ((Out->Bytes >= 3u) &&
        !((Out->Data[Out->Bytes - 3u] == 0u) && (Out->Data[Out->Bytes - 2u] == 0u) &&
          (Out->Data[Out->Bytes - 1u] == 1u))) {
      (void)BufAppend (Out, Start4, 4u);
    }
  }
  if (RawAnnexB != 0) {
    return BufAppend (Out, Raw->Data, Raw->Bytes);
  }
  return AppendAvcc (Out, Raw->Data, Raw->Bytes);
}

/* ---- 解析编码器的码流：每帧的 POC、片数、片类型 ---------------------------------------------------------------- */

static int
ParseStream (const uint8_t *Data, size_t Bytes, VDV_ENCODED *Encoded)
{
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_DPB Dpb;
  VPH_SLICE Slices[VPH_MAX_SLICES];
  DXVA_PicParams_H264 PicParams;
  DXVA_Qmatrix_H264 Qmatrix;
  DXVA_Slice_H264_Short SliceShort[VPH_MAX_SLICES];
  uint8_t *Rbsp = NULL;
  size_t RbspCap = Bytes;
  size_t Pos = 0u;
  VPH_NAL Nal;
  uint32_t SliceCount = 0u;
  uint32_t FrameIndex = 0u;
  int HaveSps = 0;
  int HavePps = 0;
  int Ok = 1;

  memset (&Sps, 0, sizeof (Sps));
  memset (&Pps, 0, sizeof (Pps));
  VphDpbInit (&Dpb);
  Encoded->FrameCount = 0u;
  Encoded->HasBFrame   = 0;
  if (RbspCap == 0u) {
    return 0;
  }
  Rbsp = (uint8_t *)malloc (RbspCap);
  if (Rbsp == NULL) {
    return 0;
  }

  while (Ok && (VphNextNal (Data, Bytes, &Pos, &Nal) != 0)) {
    uint8_t Header = Data[Nal.Header];
    uint32_t Type = (uint32_t)(Header & 0x1Fu);
    size_t PayloadBytes = (Nal.End > Nal.Payload) ? (Nal.End - Nal.Payload) : 0u;
    size_t RbspBytes = 0u;
    VPH_BITS Bits;

    if ((Type == 7u) || (Type == 8u) || (Type == 5u) || (Type == 1u)) {
      if (VphUnescape (Data + Nal.Payload, PayloadBytes, Rbsp, RbspCap, &RbspBytes) != VPH_OK) {
        Ok = 0;
        break;
      }
      VphBitsInit (&Bits, Rbsp, RbspBytes);
      if (Type == 7u) {
        if (VphParseSps (&Bits, &Sps) != VPH_OK) {
          Ok = 0;
        } else {
          HaveSps = 1;
        }
      } else if (Type == 8u) {
        if ((HaveSps == 0) || (VphParsePps (&Bits, &Sps, &Pps) != VPH_OK)) {
          Ok = 0;
        } else {
          HavePps = 1;
        }
      } else {
        VPH_SLICE Slice;
        if ((HaveSps == 0) || (HavePps == 0) ||
            (VphParseSliceHeader (&Bits, &Sps, &Pps, Header,
                                  (uint32_t)Nal.StartCode,
                                  (uint32_t)(Nal.End - Nal.StartCode), &Slice) != VPH_OK)) {
          Ok = 0;
        } else if ((Slice.FirstMbInSlice == 0u) && (SliceCount > 0u)) {
          /* 上一帧在这儿结束。 */
          if (FrameIndex >= VDV_MAX_FRAMES) {
            Ok = 0;
          } else if (VphDecodePicture (&Dpb, &Sps, &Pps, Slices, SliceCount, FrameIndex,
                                       &PicParams, &Qmatrix, SliceShort, NULL) != VPH_OK) {
            Ok = 0;
          } else {
            Encoded->DecodePoc[FrameIndex]    = VphCurrPicPoc (&PicParams);
            Encoded->DecodeSlices[FrameIndex] = SliceCount;
            Encoded->DecodeKind[FrameIndex]   = VphSliceTypeKind (Slices[0].SliceType);
            Encoded->FrameCount++;
            FrameIndex++;
            SliceCount = 0u;
            Slices[SliceCount++] = Slice;
          }
        } else if (SliceCount >= VPH_MAX_SLICES) {
          Ok = 0;
        } else {
          Slices[SliceCount++] = Slice;
        }
      }
    }
  }
  free (Rbsp);
  if (!Ok || (SliceCount == 0u) || (FrameIndex >= VDV_MAX_FRAMES)) {
    return 0;
  }
  if (VphDecodePicture (&Dpb, &Sps, &Pps, Slices, SliceCount, FrameIndex,
                        &PicParams, &Qmatrix, SliceShort, NULL) != VPH_OK) {
    return 0;
  }
  Encoded->DecodePoc[FrameIndex]    = VphCurrPicPoc (&PicParams);
  Encoded->DecodeSlices[FrameIndex] = SliceCount;
  Encoded->DecodeKind[FrameIndex]   = VphSliceTypeKind (Slices[0].SliceType);
  Encoded->FrameCount++;

  Encoded->ProfileIdc   = Sps.ProfileIdc;
  Encoded->Width        = Sps.Width;
  Encoded->Height       = Sps.Height;
  Encoded->EntropyCabac = Pps.EntropyCodingModeFlag;
  Encoded->Transform8x8 = Pps.Transform8x8ModeFlag;
  Encoded->SliceControlMode = 0u;
  for (FrameIndex = 0u; FrameIndex < Encoded->FrameCount; FrameIndex++) {
    if (Encoded->DecodeKind[FrameIndex] == 1u) {
      Encoded->HasBFrame = 1;
    }
  }
  return 1;
}

/* ---- 解码参照 ---------------------------------------------------------------------------------------------------- */

static HRESULT
SetDecoderTypes (IMFTransform *Dec, const BUF *SeqHeader)
{
  IMFMediaType *Out = NULL;
  IMFMediaType *In = NULL;
  HRESULT Hr;
  unsigned I;

  /* 解码器要先知道输入格式（SPS/PPS 里的尺寸）才能给出 NV12 的输出类型。 */
  Hr = MakeVideoType (&In, &MFVideoFormat_H264, VDV_WIDTH, VDV_HEIGHT);
  if (FAILED (Hr)) {
    return Hr;
  }
  if ((SeqHeader != NULL) && (SeqHeader->Bytes > 0u)) {
    (void)In->lpVtbl->SetBlob (In, &MF_MT_MPEG_SEQUENCE_HEADER, SeqHeader->Data,
                               (UINT32)SeqHeader->Bytes);
  }
  Hr = Dec->lpVtbl->SetInputType (Dec, 0u, In, 0u);
  In->lpVtbl->Release (In);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: decoder SetInputType(H264) failed 0x%08lx\n", (unsigned long)Hr);
    return Hr;
  }

  Hr = MakeVideoType (&Out, &MFVideoFormat_NV12, VDV_WIDTH, VDV_HEIGHT);
  if (SUCCEEDED (Hr)) {
    Hr = Dec->lpVtbl->SetOutputType (Dec, 0u, Out, 0u);
    Out->lpVtbl->Release (Out);
  }
  if (FAILED (Hr)) {
    /* 自己拼的类型不接受时，用解码器给出的第一个 NV12 类型。 */
    for (I = 0u; I < 16u; I++) {
      GUID Subtype;
      IMFMediaType *Avail = NULL;
      if (FAILED (Dec->lpVtbl->GetOutputAvailableType (Dec, 0u, I, &Avail))) {
        break;
      }
      if (SUCCEEDED (Avail->lpVtbl->GetGUID (Avail, &MF_MT_SUBTYPE, &Subtype)) &&
          (IsEqualGUID (&Subtype, &MFVideoFormat_NV12) != 0)) {
        HRESULT Set = Dec->lpVtbl->SetOutputType (Dec, 0u, Avail, 0u);
        Avail->lpVtbl->Release (Avail);
        if (SUCCEEDED (Set)) {
          Hr = Set;
          break;
        }
      }
      Avail->lpVtbl->Release (Avail);
    }
  }
  if (FAILED (Hr)) {
    printf ("vdecvecgen: decoder SetOutputType(NV12) failed 0x%08lx\n", (unsigned long)Hr);
  }
  return Hr;
}

/* 从输出样例里取裁剪后的 Y 与 UV，依次更新同一个 CRC；亮度另与显示顺序第 Frame 帧的源图样逐宏块比，结果写 Diff。 */
static int
CrcSample (IMFSample *Sample, uint32_t Width, uint32_t Height, uint32_t Frame, uint32_t *Crc, VPG_VEC_DIFF *Diff)
{
  IMFMediaBuffer *Buf = NULL;
  IMF2DBuffer *Buf2 = NULL;
  BYTE *Base = NULL;
  BYTE *Line = NULL;
  DWORD MaxBytes = 0;
  DWORD Bytes = 0;
  LONG Pitch = (LONG)Width;
  uint32_t AlignedHeight;
  uint32_t Y;
  uint32_t C;

  if (FAILED (Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Buf))) {
    return 0;
  }
  if (FAILED (Buf->lpVtbl->Lock (Buf, &Base, &MaxBytes, NULL))) {
    Buf->lpVtbl->Release (Buf);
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
  if ((Pitch <= 0) || (Bytes == 0u) || ((size_t)Bytes < (size_t)Pitch * Height)) {
    if (Buf2 != NULL) {
      Buf2->lpVtbl->Release (Buf2);
    }
    (void)Buf->lpVtbl->Unlock (Buf);
    Buf->lpVtbl->Release (Buf);
    return 0;
  }
  AlignedHeight = (uint32_t)(((size_t)Bytes * 2u) / ((size_t)Pitch * 3u));
  if ((AlignedHeight < Height) || (((size_t)AlignedHeight * (size_t)Pitch) > (size_t)Bytes)) {
    AlignedHeight = (Height + 15u) & ~15u;
  }

  C = *Crc;
  for (Y = 0u; Y < Height; Y++) {
    C = Crc32Update (C, Base + (size_t)Y * (size_t)Pitch, (size_t)Width);
  }
  for (Y = 0u; Y < (Height / 2u); Y++) {
    C = Crc32Update (C, Base + (size_t)AlignedHeight * (size_t)Pitch + (size_t)Y * (size_t)Pitch,
                     (size_t)Width);
  }
  *Crc = C;
  VpgVecLumaDiff (Base, (size_t)Pitch, Width, Height, Frame, VPG_VEC_MB_LIMIT, Diff);
  if (Buf2 != NULL) {
    Buf2->lpVtbl->Unlock2D (Buf2);
    Buf2->lpVtbl->Release (Buf2);
  }
  (void)Buf->lpVtbl->Unlock (Buf);
  Buf->lpVtbl->Release (Buf);
  return 1;
}

/* 取出解码器手里的全部输出帧：第 *Count 帧（显示顺序）的 CRC 写 Crcs，与源图样的比对写 Diffs。 */
static HRESULT
DrainDecoder (IMFTransform *Dec, uint32_t *Crcs, VPG_VEC_DIFF *Diffs, uint32_t *Count, uint32_t Cap)
{
  MFT_OUTPUT_STREAM_INFO Info;
  HRESULT Hr;

  Hr = Dec->lpVtbl->GetOutputStreamInfo (Dec, 0u, &Info);
  if (FAILED (Hr)) {
    return Hr;
  }
  for (;;) {
    MFT_OUTPUT_DATA_BUFFER Odb;
    IMFSample *Sample = NULL;
    IMFMediaBuffer *Buf = NULL;
    DWORD Status = 0u;

    memset (&Odb, 0, sizeof (Odb));
    Odb.dwStreamID = 0u;
    if ((Info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0u) {
      Hr = MFCreateSample (&Sample);
      if (FAILED (Hr)) {
        return Hr;
      }
      Hr = MFCreateMemoryBuffer (Info.cbSize, &Buf);
      if (FAILED (Hr)) {
        Sample->lpVtbl->Release (Sample);
        return Hr;
      }
      (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
    }
    Odb.pSample = Sample;
    Hr = Dec->lpVtbl->ProcessOutput (Dec, 0u, 1u, &Odb, &Status);
    if ((Hr == MF_E_TRANSFORM_NEED_MORE_INPUT) || (Hr == MF_E_TRANSFORM_STREAM_CHANGE)) {
      if (Sample != NULL) {
        Sample->lpVtbl->Release (Sample);
      }
      if (Buf != NULL) {
        Buf->lpVtbl->Release (Buf);
      }
      if (Hr == MF_E_TRANSFORM_STREAM_CHANGE) {
        continue;
      }
      return S_OK;
    }
    if (FAILED (Hr)) {
      printf ("vdecvecgen: decoder ProcessOutput failed 0x%08lx (status 0x%08lx)\n",
              (unsigned long)Hr, (unsigned long)Status);
      if (Sample != NULL) {
        Sample->lpVtbl->Release (Sample);
      }
      if (Buf != NULL) {
        Buf->lpVtbl->Release (Buf);
      }
      return Hr;
    }
    if ((Odb.pSample != NULL) && (*Count < Cap)) {
      Crcs[*Count] = 0xFFFFFFFFu;
      if (CrcSample (Odb.pSample, VDV_WIDTH, VDV_HEIGHT, *Count, &Crcs[*Count], &Diffs[*Count])) {
        Crcs[*Count] ^= 0xFFFFFFFFu;
        (*Count)++;
      } else {
        printf ("vdecvecgen: decoder output sample: cannot read NV12 planes\n");
      }
    }
    if (Odb.pSample != NULL) {
      Odb.pSample->lpVtbl->Release (Odb.pSample);
    }
    if (Sample != NULL) {
      Sample->lpVtbl->Release (Sample);
    }
    if (Buf != NULL) {
      Buf->lpVtbl->Release (Buf);
    }
    if (Odb.pEvents != NULL) {
      Odb.pEvents->lpVtbl->Release (Odb.pEvents);
    }
  }
}

/* 按解码顺序切片：每个图像一个样例，序列头与参数集留在第一个样例之前。 */
static int
FeedDecoder (IMFTransform *Dec, const uint8_t *Data, size_t Bytes, uint32_t *Crcs,
             VPG_VEC_DIFF *Diffs, uint32_t *Count)
{
  VPH_NAL Nal;
  size_t Pos = 0u;
  size_t AuStart = 0u;
  size_t AuEnd = 0u;
  uint32_t AuHasSlice = 0u;
  uint32_t SampleIndex = 0u;
  VPH_BITS Bits;
  uint8_t *Rbsp = NULL;
  size_t RbspCap = Bytes;
  int Ok = 1;

  if (RbspCap == 0u) {
    return 0;
  }
  Rbsp = (uint8_t *)malloc (RbspCap);
  if (Rbsp == NULL) {
    return 0;
  }
  AuStart = 0u;
  while (Ok && (VphNextNal (Data, Bytes, &Pos, &Nal) != 0)) {
    uint32_t Type = (uint32_t)(Data[Nal.Header] & 0x1Fu);
    if ((Type == 5u) || (Type == 1u)) {
      size_t PayloadBytes = (Nal.End > Nal.Payload) ? (Nal.End - Nal.Payload) : 0u;
      size_t RbspBytes = 0u;
      VPH_SLICE Slice;
      VPH_SPS DummySps;
      VPH_PPS DummyPps;

      if (VphUnescape (Data + Nal.Payload, PayloadBytes, Rbsp, RbspCap, &RbspBytes) != VPH_OK) {
        Ok = 0;
        break;
      }
      /* 只读 first_mb_in_slice；参数集不必正确，这个样例的边界只靠它。 */
      memset (&DummySps, 0, sizeof (DummySps));
      memset (&DummyPps, 0, sizeof (DummyPps));
      VphBitsInit (&Bits, Rbsp, RbspBytes);
      Slice.FirstMbInSlice = VphReadUe (&Bits);
      if (Bits.Err != VPH_OK) {
        Ok = 0;
        break;
      }
      if ((AuHasSlice != 0u) && (Slice.FirstMbInSlice == 0u)) {
        /* 上一图像结束于这个 NAL 的起始码。 */
        IMFSample *Sample = NULL;
        IMFMediaBuffer *Buf = NULL;
        BYTE *Ptr = NULL;
        size_t Len = Nal.StartCode - AuStart;

        if (Len == 0u) {
          Ok = 0;
          break;
        }
        if (FAILED (MFCreateSample (&Sample)) || FAILED (MFCreateMemoryBuffer ((DWORD)Len, &Buf)) ||
            FAILED (Buf->lpVtbl->Lock (Buf, &Ptr, NULL, NULL))) {
          Ok = 0;
          break;
        }
        memcpy (Ptr, Data + AuStart, Len);
        (void)Buf->lpVtbl->Unlock (Buf);
        (void)Buf->lpVtbl->SetCurrentLength (Buf, (DWORD)Len);
        (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
        (void)Sample->lpVtbl->SetSampleTime (Sample, (LONGLONG)SampleIndex * 333333);
        (void)Sample->lpVtbl->SetSampleDuration (Sample, 333333);
        SampleIndex++;
        {
          HRESULT InHr = Dec->lpVtbl->ProcessInput (Dec, 0u, Sample, 0u);
          if (FAILED (InHr)) {
            printf ("vdecvecgen: decoder ProcessInput sample %u (%u byte(s)) failed 0x%08lx\n",
                    (unsigned)SampleIndex - 1u, (unsigned)Len, (unsigned long)InHr);
            Ok = 0;
          }
        }
        Buf->lpVtbl->Release (Buf);
        Sample->lpVtbl->Release (Sample);
        if (Ok) {
          HRESULT Hr = DrainDecoder (Dec, Crcs, Diffs, Count, VDV_MAX_FRAMES);
          if (FAILED (Hr)) {
            Ok = 0;
          }
        }
        AuStart = Nal.StartCode;
      }
      AuHasSlice = 1u;
      AuEnd = Nal.End;
    } else if (AuHasSlice == 0u) {
      /* 参数集、SEI、AUD 留在本图像之前。 */
      AuEnd = Nal.End;
    }
  }
  free (Rbsp);
  if (!Ok || (AuHasSlice == 0u)) {
    return 0;
  }
  if (AuEnd < Bytes) {
    /* 数据末尾的填充零字节留在样例之外。 */
    AuEnd = Bytes;
  }
  if (AuEnd > AuStart) {
    size_t Len = AuEnd - AuStart;
    IMFSample *Sample = NULL;
    IMFMediaBuffer *Buf = NULL;
    BYTE *Ptr = NULL;

    if (FAILED (MFCreateSample (&Sample)) || FAILED (MFCreateMemoryBuffer ((DWORD)Len, &Buf)) ||
        FAILED (Buf->lpVtbl->Lock (Buf, &Ptr, NULL, NULL))) {
      if (Sample != NULL) {
        Sample->lpVtbl->Release (Sample);
      }
      if (Buf != NULL) {
        Buf->lpVtbl->Release (Buf);
      }
      return 0;
    }
    memcpy (Ptr, Data + AuStart, Len);
    (void)Buf->lpVtbl->Unlock (Buf);
    (void)Buf->lpVtbl->SetCurrentLength (Buf, (DWORD)Len);
    (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
    (void)Sample->lpVtbl->SetSampleTime (Sample, (LONGLONG)SampleIndex * 333333);
    (void)Sample->lpVtbl->SetSampleDuration (Sample, 333333);
    if (FAILED (Dec->lpVtbl->ProcessInput (Dec, 0u, Sample, 0u))) {
      Ok = 0;
    }
    Buf->lpVtbl->Release (Buf);
    Sample->lpVtbl->Release (Sample);
  }
  return Ok;
}

static HRESULT
DecodeReference (const BUF *Stream, const BUF *SeqHeader, VDV_ENCODED *Encoded)
{
  IMFTransform *Dec = NULL;
  HRESULT Hr;
  uint32_t Count = 0u;
  uint32_t I;
  uint32_t Sorted[VDV_MAX_FRAMES];
  uint32_t J;

  Hr = CoCreateInstance (&k_clsidDecoder, NULL, CLSCTX_INPROC_SERVER, &IID_IMFTransform,
                         (void **)&Dec);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: CoCreateInstance decoder failed 0x%08lx\n", (unsigned long)Hr);
    return Hr;
  }
  Hr = SetDecoderTypes (Dec, SeqHeader);
  if (SUCCEEDED (Hr)) {
    (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);
    (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
    if (FeedDecoder (Dec, Stream->Data, Stream->Bytes, Encoded->Crc, Encoded->Diff, &Count) == 0) {
      Hr = E_FAIL;
    }
    if (SUCCEEDED (Hr)) {
      (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_COMMAND_DRAIN, 0u);
      Hr = DrainDecoder (Dec, Encoded->Crc, Encoded->Diff, &Count, VDV_MAX_FRAMES);
    }
  }
  Dec->lpVtbl->Release (Dec);
  if (FAILED (Hr)) {
    return Hr;
  }
  if (Count != Encoded->FrameCount) {
    printf ("vdecvecgen: decoded %u frame(s), stream has %u\n",
            (unsigned)Count, (unsigned)Encoded->FrameCount);
    return E_FAIL;
  }
  Encoded->OutputCount = Count;

  /* 解码顺序按 POC 升序即显示顺序；把每一帧的显示序号与 CRC 排好。 */
  for (I = 0u; I < Count; I++) {
    Sorted[I] = I;
  }
  for (I = 1u; I < Count; I++) {
    uint32_t Key = Sorted[I];
    J = I;
    while ((J > 0u) && (Encoded->DecodePoc[Sorted[J - 1u]] > Encoded->DecodePoc[Key])) {
      Sorted[J] = Sorted[J - 1u];
      J--;
    }
    Sorted[J] = Key;
  }
  for (I = 0u; I < Count; I++) {
    Encoded->DisplayPoc[I]          = Encoded->DecodePoc[Sorted[I]];
    Encoded->DisplayDecodeIndex[I]  = Sorted[I];
    /* Crc 数组此时是解码器的显示顺序。 */
  }
  return S_OK;
}

/* ---- 生成头文件 -------------------------------------------------------------------------------------------------- */

static int
WriteByteArray (FILE *F, const char *Name, const uint8_t *Data, size_t Bytes)
{
  size_t I;

  if (fprintf (F, "static const uint8_t %s[] = {\n", Name) != 0) {
    /* 继续写内容。 */
  }
  for (I = 0u; I < Bytes; I++) {
    if ((I % 16u) == 0u) {
      (void)fputs ("  ", F);
    }
    (void)fprintf (F, "0x%02x", (unsigned)Data[I]);
    if (I + 1u < Bytes) {
      (void)fputs (",", F);
    }
    if ((I % 16u) == 15u) {
      (void)fputs ("\n", F);
    } else if (I + 1u < Bytes) {
      (void)fputs (" ", F);
    }
  }
  if ((Bytes % 16u) != 0u) {
    (void)fputs ("\n", F);
  }
  (void)fputs ("};\n", F);
  return 1;
}

/* 段名里的连接符在 C 标识符里换成下划线。 */
static void
IdentOf (const char *Name, char *Out, size_t Cap)
{
  size_t I;

  for (I = 0u; (Name[I] != '\0') && ((I + 1u) < Cap); I++) {
    Out[I] = (Name[I] == '-') ? '_' : Name[I];
  }
  Out[I] = '\0';
}

static int
WriteHeader (const char *Path, const VDV_ENCODED *Seg, uint32_t Count, const char *EncVersion,
             const char *DecVersion, const char *SliceNote, const char *BNote)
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
    " * gpu-win/mesa/tests/vdecprobe/vdecprobe_vectors.h：MF 编码器生成的解码向量（由程序生成，不要手改）。\n"
    " *\n"
    " * SPDX-License-Identifier: MIT\n"
    " * Copyright (c) 2026 Meari\n"
    " *\n", F);
  (void)fprintf (F,
    " * 生成命令：mesa\\tests\\out\\x64\\vdecvecgen.exe mesa\\tests\\vdecprobe\\vdecprobe_vectors.h\n"
    " * 工具版本：编码器 mfh264enc.dll %s；解码器 msmpeg2vdec.dll %s\n"
    " * 生成内容：320x240，前三段三帧（关键帧、P、P）；High 段用 %s；%s。\n"
    " * 参照：解码器输出的 NV12，逐帧对裁剪后的 Y 平面与 UV 平面依次算 CRC32（0xEDB88320）；\n"
    " * 每帧的亮度与源图样（vdecprobe_gen.h 的 VpgVecLuma）逐宏块比，平均绝对差都不超过 %u。\n"
    " * Frames 是显示顺序，DecodePoc 与 SlicesPerFrame 是解码顺序。\n"
    " */\n\n"
    "#ifndef VDECPROBE_VECTORS_H\n"
    "#define VDECPROBE_VECTORS_H\n\n"
    "#include <stddef.h>\n"
    "#include <stdint.h>\n\n"
    "typedef struct {\n"
    "  int32_t  Poc;          /* 显示顺序的 POC */\n"
    "  uint32_t DecodeIndex;  /* 这一帧在解码顺序里的序号 */\n"
    "  uint32_t Crc32;        /* 裁剪后的 Y 平面与 UV 平面依次算出的 CRC32 */\n"
    "} VDV_FRAME;\n\n"
    "typedef struct {\n"
    "  const char     *Name;\n"
    "  uint32_t        ProfileIdc;\n"
    "  uint32_t        Width;\n"
    "  uint32_t        Height;\n"
    "  uint32_t        FrameCount;      /* 解码顺序的帧数 */\n"
    "  const uint8_t  *Data;\n"
    "  size_t          Bytes;\n"
    "  const int32_t  *DecodePoc;       /* 解码顺序的 POC */\n"
    "  const uint16_t *SlicesPerFrame;  /* 解码顺序每帧的片数 */\n"
    "  const VDV_FRAME *Frames;         /* 显示顺序 */\n"
    "} VDV_SEGMENT;\n\n"
    "#define VDV_SEGMENT_COUNT %u\n\n",
    EncVersion, DecVersion, SliceNote, BNote, (unsigned)VPG_VEC_MB_LIMIT, (unsigned)Count);

  for (I = 0u; I < Count; I++) {
    char Id[32];
    char Name[64];
    IdentOf (Seg[I].Name, Id, sizeof (Id));
    (void)snprintf (Name, sizeof (Name), "k_vdv_%s_data", Id);
    (void)WriteByteArray (F, Name, Seg[I].Data, Seg[I].Bytes);
    (void)fprintf (F, "\nstatic const int32_t k_vdv_%s_poc[] = {", Id);
    for (J = 0u; J < Seg[I].FrameCount; J++) {
      (void)fprintf (F, "%s%d", (J == 0u) ? "" : ", ", (int)Seg[I].DecodePoc[J]);
    }
    (void)fputs ("};\n\n", F);
    (void)fprintf (F, "static const uint16_t k_vdv_%s_slices[] = {", Id);
    for (J = 0u; J < Seg[I].FrameCount; J++) {
      (void)fprintf (F, "%s%u", (J == 0u) ? "" : ", ", (unsigned)Seg[I].DecodeSlices[J]);
    }
    (void)fputs ("};\n\n", F);
    (void)fprintf (F, "static const VDV_FRAME k_vdv_%s_frames[] = {\n", Id);
    for (J = 0u; J < Seg[I].OutputCount; J++) {
      (void)fprintf (F, "  { %d, %u, 0x%08x }%s\n",
                     (int)Seg[I].DisplayPoc[J], (unsigned)Seg[I].DisplayDecodeIndex[J],
                     (unsigned)Seg[I].Crc[J], (J + 1u < Seg[I].OutputCount) ? "," : "");
    }
    (void)fputs ("};\n\n", F);
  }

  (void)fputs ("static const VDV_SEGMENT k_vdv_segments[] = {\n", F);
  for (I = 0u; I < Count; I++) {
    char Id[32];
    IdentOf (Seg[I].Name, Id, sizeof (Id));
    (void)fprintf (F,
      "  { \"%s\", %u, %u, %u, %u, k_vdv_%s_data, sizeof (k_vdv_%s_data),\n"
      "    k_vdv_%s_poc, k_vdv_%s_slices, k_vdv_%s_frames }%s\n",
      Seg[I].Name, (unsigned)Seg[I].ProfileIdc, (unsigned)Seg[I].Width, (unsigned)Seg[I].Height,
      (unsigned)Seg[I].FrameCount, Id, Id, Id, Id, Id, (I + 1u < Count) ? "," : "");
  }
  (void)fputs ("};\n\n#endif /* VDECPROBE_VECTORS_H */\n", F);
  (void)fclose (F);
  return 1;
}

/* ---- -mp4 子命令：MF 的 Sink Writer 写短片 --------------------------------------------------------------------- */

/*
 * 图样是 vdecprobe_gen.h 的 VpgClipLuma（1280x720、方块 32、上边缘 96、每帧右移 8 像素），色度取中性 128。
 * 方块是边长 32 的小标记、背景是静止的慢速渐变，没有大面积的亮暗或颜色交替，符合防闪烁规则
 * （docs/testing/display-safety.md；逐帧统计在 vdecprobe_test 的 clip-pattern 两组）。
 */
static void
Mp4FillNv12 (uint8_t *Dst, uint32_t Frame)
{
  uint32_t X;
  uint32_t Y;
  uint8_t *Uv = Dst + ((size_t)VMP4_WIDTH * VMP4_HEIGHT);

  for (Y = 0; Y < VMP4_HEIGHT; Y++) {
    uint8_t *Row = Dst + (size_t)Y * VMP4_WIDTH;

    for (X = 0; X < VMP4_WIDTH; X++) {
      Row[X] = VpgClipLuma (X, Y, Frame, VMP4_WIDTH, VMP4_HEIGHT, VMP4_BLOCK, VMP4_BLOCK_Y, VMP4_STEP);
    }
  }
  for (Y = 0; Y < (VMP4_HEIGHT / 2u); Y++) {
    for (X = 0; X < (VMP4_WIDTH / 2u); X++) {
      Uv[(size_t)Y * VMP4_WIDTH + 2u * X]       = 128u;
      Uv[(size_t)Y * VMP4_WIDTH + 2u * X + 1u] = 128u;
    }
  }
}

/* -codec 的取值。VMP4_CODEC_DEFAULT 表示不给 -codec：输出与成功行都与加入 -codec 之前逐字节相同，
 * 开发板判据与文档把这份 H.264 短片当作基准。 */
typedef enum {
  VMP4_CODEC_DEFAULT = 0,
  VMP4_CODEC_H264,
  VMP4_CODEC_HEVC,
  VMP4_CODEC_AV1
} VMP4_CODEC;

/* -mp4 的退出码。3 表示这台电脑写不出 AV1 的 MP4（没有 AV1 编码器，或 MP4 写出器不收 AV1），
 * 是环境的结论而不是程序错误；H.264 与 HEVC 写不出时仍是 1。 */
#define VMP4_EXIT_OK          0
#define VMP4_EXIT_FAIL        1
#define VMP4_EXIT_UNSUPPORTED 3

/* -verify 核对的三帧：开头、中间（方块回绕之前）、最后一帧。 */
static const uint32_t k_vmp4VerifyFrames[3] = { 0u, 150u, 299u };

/* 下列 GUID 按 SDK 头文件的值写出（mfapi.h 的 MFVideoFormat_HEVC、MFVideoFormat_AV1 与
 * MFT_CATEGORY_VIDEO_ENCODER，mfreadwrite.h 的两个属性与 IMFSinkWriterEx，mfobjects.h 的
 * IMF2DBuffer），不依赖导入库里是否带这些符号。 */
static const GUID k_vmp4Hevc = {
  0x43564548, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 }
};
static const GUID k_vmp4Av1 = {
  0x31305641, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 }
};
static const GUID k_vmp4HwTransforms = {
  0xa634a91c, 0x822b, 0x41b9, { 0xa4, 0x94, 0x4d, 0xe4, 0x64, 0x36, 0x12, 0xb0 }
};
static const GUID k_vmp4VideoProcessing = {
  0xfb394f3d, 0xccf1, 0x42ee, { 0xbb, 0xb3, 0xf9, 0xb8, 0x45, 0xd5, 0x68, 0x1d }
};
static const GUID k_vmp4CatVideoEncoder = {
  0xf79eac7d, 0xe545, 0x4387, { 0xbd, 0xee, 0xd6, 0x47, 0xd7, 0xbd, 0xe4, 0x2a }
};
static const IID k_vmp4IidSinkWriterEx = {
  0x588d72ab, 0x5bc1, 0x496a, { 0x87, 0x14, 0xb7, 0x06, 0x17, 0x14, 0x1b, 0x25 }
};
static const IID k_vmp4Iid2DBuffer = {
  0x7dc9d5f9, 0x9ed9, 0x44ec, { 0x9b, 0xbf, 0x06, 0x00, 0xbb, 0x58, 0x9f, 0xbb }
};

static const char *
Mp4CodecName (VMP4_CODEC Codec)
{
  switch (Codec) {
  case VMP4_CODEC_HEVC:
    return "hevc";
  case VMP4_CODEC_AV1:
    return "av1";
  default:
    return "h264";
  }
}

/* 出错行里的编码名：不给 -codec 时写 "H.264"。 */
static const char *
Mp4CodecLabel (VMP4_CODEC Codec)
{
  switch (Codec) {
  case VMP4_CODEC_HEVC:
    return "HEVC";
  case VMP4_CODEC_AV1:
    return "AV1";
  default:
    return "H.264";
  }
}

static int
Mp4WidePath (const char *Path, wchar_t *WPath, int Cap)
{
  if (MultiByteToWideChar (CP_UTF8, 0, Path, -1, WPath, Cap) == 0) {
    printf ("vdecvecgen: -mp4: cannot convert path to wide (%lu)\n",
            (unsigned long)GetLastError ());
    return 0;
  }
  return 1;
}

/*
 * Sink Writer 为这一路插入的编码器的友好名（MFT_FRIENDLY_NAME_Attribute）。取不到时写 "unknown"：
 * 系统的软件编码器一般不带这个属性。
 */
static void
Mp4EncoderName (IMFSinkWriter *Writer, DWORD Stream, char *Out, size_t Cap)
{
  IMFSinkWriterEx *Ex = NULL;
  DWORD            I;

  (void)snprintf (Out, Cap, "unknown");
  if (FAILED (Writer->lpVtbl->QueryInterface (Writer, &k_vmp4IidSinkWriterEx, (void **)&Ex))) {
    return;
  }
  for (I = 0u; I < 16u; I++) {
    GUID          Cat;
    IMFTransform *T = NULL;
    IMFAttributes *A = NULL;
    LPWSTR        Name = NULL;
    UINT32        Len = 0u;

    if (FAILED (Ex->lpVtbl->GetTransformForStream (Ex, Stream, I, &Cat, &T))) {
      break;
    }
    if (IsEqualGUID (&Cat, &k_vmp4CatVideoEncoder) &&
        SUCCEEDED (T->lpVtbl->GetAttributes (T, &A)) && (A != NULL)) {
      if (SUCCEEDED (A->lpVtbl->GetAllocatedString (A, &MFT_FRIENDLY_NAME_Attribute, &Name, &Len))) {
        if (WideCharToMultiByte (CP_UTF8, 0, Name, -1, Out, (int)Cap, NULL, NULL) == 0) {
          (void)snprintf (Out, Cap, "unknown");
        }
        CoTaskMemFree (Name);
      }
      A->lpVtbl->Release (A);
    }
    T->lpVtbl->Release (T);
  }
  Ex->lpVtbl->Release (Ex);
}

static int
WriteMp4Clip (const char *Path, VMP4_CODEC Codec)
{
  IMFSinkWriter *Writer = NULL;
  IMFMediaType  *InType = NULL;
  IMFMediaType  *TargetType = NULL;
  IMFAttributes *Attr = NULL;
  wchar_t        WPath[1024];
  HRESULT        Hr;
  DWORD          Stream = 0u;
  uint32_t       FrameBytes = VMP4_WIDTH * VMP4_HEIGHT * 3u / 2u;
  uint32_t       F;
  uint8_t       *Pixels = NULL;
  ULARGE_INTEGER FileSize;
  const char    *Label = Mp4CodecLabel (Codec);
  const GUID    *Subtype = &MFVideoFormat_H264;
  int            NoSupport = (Codec == VMP4_CODEC_AV1) ? VMP4_EXIT_UNSUPPORTED : VMP4_EXIT_FAIL;
  char           Encoder[256];

  if (!Mp4WidePath (Path, WPath, (int)(sizeof (WPath) / sizeof (WPath[0])))) {
    return VMP4_EXIT_FAIL;
  }

  /* HEVC 与 AV1 系统没有软件编码器，Sink Writer 缺省又不用硬件编码器，必须打开
   * MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS。H.264 不设，仍用系统编码器与输出。 */
  if ((Codec == VMP4_CODEC_HEVC) || (Codec == VMP4_CODEC_AV1)) {
    Hr = MFCreateAttributes (&Attr, 1u);
    if (SUCCEEDED (Hr)) {
      Hr = Attr->lpVtbl->SetUINT32 (Attr, &k_vmp4HwTransforms, 1u);
    }
    if (FAILED (Hr)) {
      printf ("vdecvecgen: -mp4: cannot set MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS 0x%08lx\n",
              (unsigned long)Hr);
      if (Attr != NULL) {
        Attr->lpVtbl->Release (Attr);
      }
      return VMP4_EXIT_FAIL;
    }
    Subtype = (Codec == VMP4_CODEC_HEVC) ? &k_vmp4Hevc : &k_vmp4Av1;
  }

  Hr = MFCreateSinkWriterFromURL (WPath, NULL, Attr, &Writer);
  if (Attr != NULL) {
    Attr->lpVtbl->Release (Attr);
  }
  if (FAILED (Hr)) {
    printf ("vdecvecgen: -mp4: MFCreateSinkWriterFromURL failed 0x%08lx\n",
            (unsigned long)Hr);
    return VMP4_EXIT_FAIL;
  }

  /* 放进 MP4 的目标类型：H.264 Main、Level 4；HEVC Main（8 位 4:2:0）；AV1 Main（8 位 4:2:0）。
   * 码率都是 2 Mbit/s。Sink Writer 据此在中间插入编码器。 */
  Hr = MakeVideoType (&TargetType, Subtype, VMP4_WIDTH, VMP4_HEIGHT);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: -mp4: cannot build %s target type 0x%08lx\n", Label, (unsigned long)Hr);
    Writer->lpVtbl->Release (Writer);
    return VMP4_EXIT_FAIL;
  }
  if (Codec == VMP4_CODEC_HEVC) {
    (void)TargetType->lpVtbl->SetUINT32 (TargetType, &MF_MT_MPEG2_PROFILE, eAVEncH265VProfile_Main_420_8);
  } else if (Codec == VMP4_CODEC_AV1) {
    (void)TargetType->lpVtbl->SetUINT32 (TargetType, &MF_MT_MPEG2_PROFILE, eAVEncAV1VProfile_Main_420_8);
  } else {
    (void)TargetType->lpVtbl->SetUINT32 (TargetType, &MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
    (void)TargetType->lpVtbl->SetUINT32 (TargetType, &MF_MT_MPEG2_LEVEL, eAVEncH264VLevel4);
  }
  (void)TargetType->lpVtbl->SetUINT32 (TargetType, &MF_MT_AVG_BITRATE, VMP4_BITRATE);

  Hr = Writer->lpVtbl->AddStream (Writer, TargetType, &Stream);
  TargetType->lpVtbl->Release (TargetType);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: -mp4: AddStream(%s target) failed 0x%08lx%s\n", Label, (unsigned long)Hr,
            (NoSupport == VMP4_EXIT_UNSUPPORTED) ? "; the MP4 writer on this PC does not take this codec" : "");
    Writer->lpVtbl->Release (Writer);
    return NoSupport;
  }

  /* 编码器接受的输入是未压缩的 NV12：喂给 Sink Writer 的每一帧按这个类型。 */
  Hr = MakeVideoType (&InType, &MFVideoFormat_NV12, VMP4_WIDTH, VMP4_HEIGHT);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: -mp4: cannot build NV12 input type 0x%08lx\n", (unsigned long)Hr);
    Writer->lpVtbl->Release (Writer);
    return VMP4_EXIT_FAIL;
  }
  (void)InType->lpVtbl->SetUINT32 (InType, &MF_MT_ALL_SAMPLES_INDEPENDENT, 1u);
  (void)InType->lpVtbl->SetUINT32 (InType, &MF_MT_FIXED_SIZE_SAMPLES, 1u);
  (void)InType->lpVtbl->SetUINT32 (InType, &MF_MT_DEFAULT_STRIDE, VMP4_WIDTH);
  (void)InType->lpVtbl->SetUINT32 (InType, &MF_MT_SAMPLE_SIZE, VMP4_WIDTH * VMP4_HEIGHT * 3u / 2u);

  Hr = Writer->lpVtbl->SetInputMediaType (Writer, Stream, InType, NULL);
  if (FAILED (Hr)) {
    /* 编码器在这一步插入：AV1 失败说明这台电脑没有接受 NV12 的 AV1 编码器。 */
    printf ("vdecvecgen: -mp4: SetInputMediaType(NV12) failed 0x%08lx%s\n", (unsigned long)Hr,
            (NoSupport == VMP4_EXIT_UNSUPPORTED) ? "; no AV1 encoder on this PC takes NV12 1280x720" : "");
    InType->lpVtbl->Release (InType);
    Writer->lpVtbl->Release (Writer);
    return NoSupport;
  }
  Mp4EncoderName (Writer, Stream, Encoder, sizeof (Encoder));
  Hr = Writer->lpVtbl->BeginWriting (Writer);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: -mp4: BeginWriting failed 0x%08lx\n", (unsigned long)Hr);
    InType->lpVtbl->Release (InType);
    Writer->lpVtbl->Release (Writer);
    return VMP4_EXIT_FAIL;
  }

  Pixels = (uint8_t *)malloc (FrameBytes);
  if (Pixels == NULL) {
    printf ("vdecvecgen: -mp4: out of memory for %u frame buffer\n", (unsigned)FrameBytes);
    InType->lpVtbl->Release (InType);
    Writer->lpVtbl->Release (Writer);
    return VMP4_EXIT_FAIL;
  }

  for (F = 0u; F < VMP4_FRAMES; F++) {
    IMFSample      *Sample = NULL;
    IMFMediaBuffer *Buf    = NULL;
    BYTE           *Ptr    = NULL;

    Mp4FillNv12 (Pixels, F);
    Hr = MFCreateSample (&Sample);
    if (SUCCEEDED (Hr)) {
      Hr = MFCreateMemoryBuffer (FrameBytes, &Buf);
    }
    if (SUCCEEDED (Hr)) {
      Hr = Buf->lpVtbl->Lock (Buf, &Ptr, NULL, NULL);
    }
    if (SUCCEEDED (Hr)) {
      memcpy (Ptr, Pixels, FrameBytes);
      (void)Buf->lpVtbl->Unlock (Buf);
      (void)Buf->lpVtbl->SetCurrentLength (Buf, FrameBytes);
      (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
      (void)Sample->lpVtbl->SetSampleTime (Sample, (LONGLONG)F * VMP4_TICKS);
      (void)Sample->lpVtbl->SetSampleDuration (Sample, (LONGLONG)VMP4_TICKS);
      Hr = Writer->lpVtbl->WriteSample (Writer, Stream, Sample);
    }
    if (Buf != NULL) {
      Buf->lpVtbl->Release (Buf);
    }
    if (Sample != NULL) {
      Sample->lpVtbl->Release (Sample);
    }
    if (FAILED (Hr)) {
      printf ("vdecvecgen: -mp4: WriteSample frame %u failed 0x%08lx\n",
              (unsigned)F, (unsigned long)Hr);
      free (Pixels);
      InType->lpVtbl->Release (InType);
      Writer->lpVtbl->Release (Writer);
      return VMP4_EXIT_FAIL;
    }
  }
  free (Pixels);

  Hr = Writer->lpVtbl->Finalize (Writer);
  InType->lpVtbl->Release (InType);
  Writer->lpVtbl->Release (Writer);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: -mp4: Finalize failed 0x%08lx\n", (unsigned long)Hr);
    return VMP4_EXIT_FAIL;
  }

  {
    WIN32_FILE_ATTRIBUTE_DATA Attr;
    if (GetFileAttributesExW (WPath, GetFileExInfoStandard, &Attr) != 0) {
      FileSize.HighPart = Attr.nFileSizeHigh;
      FileSize.LowPart  = Attr.nFileSizeLow;
    } else {
      FileSize.QuadPart = 0u;
    }
  }
  if (Codec == VMP4_CODEC_DEFAULT) {
    printf ("vdecvecgen: -mp4 wrote %s: %u frame(s) %ux%u %u fps, %lu byte(s)\n",
            Path, (unsigned)VMP4_FRAMES, (unsigned)VMP4_WIDTH, (unsigned)VMP4_HEIGHT,
            (unsigned)VMP4_FPS, (unsigned long)FileSize.QuadPart);
  } else {
    /* 编码器名可能带空格，放在行尾。 */
    printf ("vdecvecgen: -mp4 wrote %s: %u frame(s) %ux%u %u fps, %lu byte(s), codec=%s encoder=%s\n",
            Path, (unsigned)VMP4_FRAMES, (unsigned)VMP4_WIDTH, (unsigned)VMP4_HEIGHT,
            (unsigned)VMP4_FPS, (unsigned long)FileSize.QuadPart, Mp4CodecName (Codec), Encoder);
  }
  return VMP4_EXIT_OK;
}

/*
 * 取一帧亮度平面的首行与行距。系统内存的帧带 IMF2DBuffer 时按它的行距读；否则合成连续缓冲，行距取输出类型的
 * MF_MT_DEFAULT_STRIDE，没有时按宽度。调用方用完后以 Mp4UnlockLuma 解锁。
 */
static HRESULT
Mp4LockLuma (IMFSample *Sample, IMFMediaBuffer **OutBuf, IMF2DBuffer **Out2d, const uint8_t **Y, LONG *Pitch,
             LONG DefaultStride)
{
  IMFMediaBuffer *Buf = NULL;
  IMF2DBuffer    *B2 = NULL;
  BYTE           *Ptr = NULL;
  HRESULT         Hr;

  *OutBuf = NULL;
  *Out2d = NULL;
  Hr = Sample->lpVtbl->ConvertToContiguousBuffer (Sample, &Buf);
  if (FAILED (Hr)) {
    return Hr;
  }
  if (SUCCEEDED (Buf->lpVtbl->QueryInterface (Buf, &k_vmp4Iid2DBuffer, (void **)&B2))) {
    Hr = B2->lpVtbl->Lock2D (B2, &Ptr, Pitch);
    if (SUCCEEDED (Hr)) {
      *Y = Ptr;
      *OutBuf = Buf;
      *Out2d = B2;
      return S_OK;
    }
    B2->lpVtbl->Release (B2);
  }
  Hr = Buf->lpVtbl->Lock (Buf, &Ptr, NULL, NULL);
  if (FAILED (Hr)) {
    Buf->lpVtbl->Release (Buf);
    return Hr;
  }
  *Y = Ptr;
  *Pitch = DefaultStride;
  *OutBuf = Buf;
  return S_OK;
}

static void
Mp4UnlockLuma (IMFMediaBuffer *Buf, IMF2DBuffer *B2)
{
  if (B2 != NULL) {
    (void)B2->lpVtbl->Unlock2D (B2);
    B2->lpVtbl->Release (B2);
  } else {
    (void)Buf->lpVtbl->Unlock (Buf);
  }
  Buf->lpVtbl->Release (Buf);
}

/*
 * -verify：用 Source Reader 读回短片（允许硬件解码，打开视频处理以输出 NV12），数出帧数，并把第 0、150、299 帧的
 * 亮度与 VpgClipLuma 的图样逐宏块比（口径同 VpgVecLumaDiff，上限 VPG_VEC_MB_LIMIT）。帧号按解码器输出的次序数，
 * 即显示次序。系统没有这种编码的解码器时写 SKIP、退出码 0：电脑上缺 AV1 解码器不说明短片有错。
 */
static int
VerifyMp4Clip (const char *Path)
{
  IMFAttributes  *Attr = NULL;
  IMFSourceReader *Reader = NULL;
  IMFMediaType   *Type = NULL;
  wchar_t         WPath[1024];
  HRESULT         Hr;
  UINT64          Size = 0u;
  UINT32          W;
  UINT32          H;
  UINT32          DefStride = 0u;
  uint32_t        Count = 0u;
  uint32_t        WorstMean = 0u;
  uint32_t        Checked = 0u;
  int             Ok = 1;

  if (!Mp4WidePath (Path, WPath, (int)(sizeof (WPath) / sizeof (WPath[0])))) {
    return VMP4_EXIT_FAIL;
  }
  Hr = MFCreateAttributes (&Attr, 2u);
  if (SUCCEEDED (Hr)) {
    (void)Attr->lpVtbl->SetUINT32 (Attr, &k_vmp4HwTransforms, 1u);
    (void)Attr->lpVtbl->SetUINT32 (Attr, &k_vmp4VideoProcessing, 1u);
    Hr = MFCreateSourceReaderFromURL (WPath, Attr, &Reader);
    Attr->lpVtbl->Release (Attr);
  }
  if (FAILED (Hr)) {
    printf ("vdecvecgen: -verify %s: MFCreateSourceReaderFromURL failed 0x%08lx: FAIL\n", Path, (unsigned long)Hr);
    return VMP4_EXIT_FAIL;
  }

  Hr = MFCreateMediaType (&Type);
  if (SUCCEEDED (Hr)) {
    (void)Type->lpVtbl->SetGUID (Type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    (void)Type->lpVtbl->SetGUID (Type, &MF_MT_SUBTYPE, &MFVideoFormat_NV12);
    Hr = Reader->lpVtbl->SetCurrentMediaType (Reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, Type);
    Type->lpVtbl->Release (Type);
    Type = NULL;
  }
  if ((Hr == MF_E_TOPO_CODEC_NOT_FOUND) || (Hr == MF_E_INVALIDMEDIATYPE)) {
    printf ("vdecvecgen: -verify %s: SKIP no decoder (hr 0x%08lx)\n", Path, (unsigned long)Hr);
    Reader->lpVtbl->Release (Reader);
    return VMP4_EXIT_OK;
  }
  if (SUCCEEDED (Hr)) {
    Hr = Reader->lpVtbl->GetCurrentMediaType (Reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &Type);
  }
  if (SUCCEEDED (Hr)) {
    Hr = Type->lpVtbl->GetUINT64 (Type, &MF_MT_FRAME_SIZE, &Size);
    if (FAILED (Type->lpVtbl->GetUINT32 (Type, &MF_MT_DEFAULT_STRIDE, &DefStride))) {
      DefStride = 0u;
    }
    Type->lpVtbl->Release (Type);
  }
  if (FAILED (Hr)) {
    printf ("vdecvecgen: -verify %s: cannot set NV12 output 0x%08lx: FAIL\n", Path, (unsigned long)Hr);
    Reader->lpVtbl->Release (Reader);
    return VMP4_EXIT_FAIL;
  }
  W = (UINT32)(Size >> 32);
  H = (UINT32)(Size & 0xFFFFFFFFu);
  if ((W != VMP4_WIDTH) || (H != VMP4_HEIGHT)) {
    printf ("vdecvecgen: -verify %s: output frame size %ux%u, expected %ux%u: FAIL\n", Path, (unsigned)W,
            (unsigned)H, (unsigned)VMP4_WIDTH, (unsigned)VMP4_HEIGHT);
    Reader->lpVtbl->Release (Reader);
    return VMP4_EXIT_FAIL;
  }
  if (((int32_t)DefStride) < (int32_t)VMP4_WIDTH) {
    DefStride = VMP4_WIDTH;
  }

  for (;;) {
    IMFSample *Sample = NULL;
    DWORD      Flags = 0u;
    DWORD      Index = 0u;
    LONGLONG   Ts = 0;
    uint32_t   K;

    Hr = Reader->lpVtbl->ReadSample (Reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0u, &Index, &Flags, &Ts,
                                     &Sample);
    if (FAILED (Hr)) {
      printf ("vdecvecgen: -verify %s: ReadSample after %u frame(s) failed 0x%08lx\n", Path, (unsigned)Count,
              (unsigned long)Hr);
      Ok = 0;
      break;
    }
    if (Sample == NULL) {
      if ((Flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0u) {
        break;
      }
      continue;
    }
    for (K = 0u; K < 3u; K++) {
      IMFMediaBuffer *Buf = NULL;
      IMF2DBuffer    *B2 = NULL;
      const uint8_t  *Y = NULL;
      LONG            Pitch = 0;
      VPG_VEC_DIFF    D;

      if (k_vmp4VerifyFrames[K] != Count) {
        continue;
      }
      Hr = Mp4LockLuma (Sample, &Buf, &B2, &Y, &Pitch, (LONG)DefStride);
      if (FAILED (Hr) || (Pitch < (LONG)VMP4_WIDTH)) {
        printf ("vdecvecgen: -verify %s: frame %u: cannot lock the NV12 buffer (hr 0x%08lx, pitch %ld)\n", Path,
                (unsigned)Count, (unsigned long)Hr, (long)Pitch);
        if (SUCCEEDED (Hr)) {
          Mp4UnlockLuma (Buf, B2);
        }
        Ok = 0;
        continue;
      }
      VpgClipLumaDiff (Y, (size_t)Pitch, VMP4_WIDTH, VMP4_HEIGHT, Count, VMP4_BLOCK, VMP4_BLOCK_Y, VMP4_STEP,
                       VPG_VEC_MB_LIMIT, &D);
      Mp4UnlockLuma (Buf, B2);
      Checked++;
      if (D.Worst > WorstMean) {
        WorstMean = D.Worst;
      }
      if (D.Bad != 0u) {
        printf ("vdecvecgen: -verify %s: frame %u: %u of %u macroblock(s) differ from the pattern by more than %u "
                "on average (first %u, worst %u at macroblock %u)\n", Path, (unsigned)Count, (unsigned)D.Bad,
                (unsigned)D.MbCount, (unsigned)VPG_VEC_MB_LIMIT, (unsigned)D.FirstBad, (unsigned)D.Worst,
                (unsigned)D.WorstMb);
        Ok = 0;
      }
    }
    Sample->lpVtbl->Release (Sample);
    Count++;
    if ((Flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0u) {
      break;
    }
  }
  Reader->lpVtbl->Release (Reader);

  if (Count != VMP4_FRAMES) {
    printf ("vdecvecgen: -verify %s: read %u frame(s), expected %u\n", Path, (unsigned)Count,
            (unsigned)VMP4_FRAMES);
    Ok = 0;
  }
  if (Checked != 3u) {
    printf ("vdecvecgen: -verify %s: compared %u of the 3 frames 0/150/299\n", Path, (unsigned)Checked);
    Ok = 0;
  }
  printf ("vdecvecgen: -verify %s: %u frame(s), mb diff max %u (limit %u) on frames 0/150/299: %s\n", Path,
          (unsigned)Count, (unsigned)WorstMean, (unsigned)VPG_VEC_MB_LIMIT, Ok ? "PASS" : "FAIL");
  return Ok ? VMP4_EXIT_OK : VMP4_EXIT_FAIL;
}

/* ---- 主程序 ------------------------------------------------------------------------------------------------------ */

/* -vp9 的向量生成在本文件的全部辅助函数之后包含：它复用 BUF、CRC32Update、QueryDllVersion、
 * ApiSetU32、MakeVideoType、WriteByteArray、IdentOf 与已有的 ICodecAPI 属性 GUID。 */
#include "vdecvecgen_vp9.h"
/* -hevc 的向量生成同样放在辅助函数之后：它复用 BUF、CRC32Update、QueryDllVersion、ApiSetU32、
 * MakeVideoType、WriteByteArray、IdentOf 与 k_iidCodecApi。 */
#include "vdecvecgen_hevc.h"
/* -av1 读下载目录里的 libaom 测试码流与 .md5，复用 IdentOf 写向量头。 */
#include "vdecvecgen_av1.h"

/*
 * 参照解码的核对：每一帧（显示顺序）的亮度与源图样逐宏块比，有宏块的平均绝对差超过 VPG_VEC_MB_LIMIT 时
 * 写一行原因并返回 0。系统解码器解不出的码流会照样输出帧（关键帧整帧亮度 16），只比 CRC 看不出来。
 */
static int
CheckReference (const char *Name, const VDV_ENCODED *Enc)
{
  uint32_t I;

  for (I = 0u; I < Enc->OutputCount; I++) {
    const VPG_VEC_DIFF *D = &Enc->Diff[I];

    if ((D->MbCount == 0u) || (D->Bad != 0u)) {
      printf ("vdecvecgen: %s: reference frame %u (display order) does not match the source pattern: %u of %u "
              "macroblock(s) differ by more than %u on average (first %u, worst %u at macroblock %u); the system "
              "decoder did not decode this stream\n", Name, (unsigned)I, (unsigned)D->Bad, (unsigned)D->MbCount,
              (unsigned)VPG_VEC_MB_LIMIT, (unsigned)D->FirstBad, (unsigned)D->Worst, (unsigned)D->WorstMb);
      return 0;
    }
  }
  return 1;
}

int
main (int argc, char **argv)
{
  /* -vp9：用 libvpx v1.17.0 的一致性码流（ext-src\libvpx-vectors）与系统 VP9 解码器
   * CLSID_MSVPxDecoder 生成 VP9 向量（vdecvecgen_vp9.h），与 H.264 的路径互不影响；
   * 输出路径是下一个参数，缺省 vdecprobe_vp9_vectors.h。追加 -save-ref <目录> 时，
   * 另把全部参照显示帧写成与 vdecprobe -save 相同的 NV12/P010 文件。 */
  if ((argc > 1) && (strcmp (argv[1], "-vp9") == 0)) {
    const char *Path = (argc > 2) ? argv[2] : "vdecprobe_vp9_vectors.h";
    const char *SaveDir = NULL;

    if (argc > 3) {
      if ((argc == 5) && (strcmp (argv[3], "-save-ref") == 0)) {
        SaveDir = argv[4];
      } else {
        printf ("usage: vdecvecgen -vp9 [header] [-save-ref directory]\n");
        return 1;
      }
    }
    return VdvVp9Gen (Path, SaveDir);
  }
  /* -hevc：用本机两家的硬件 HEVC 编码器出三段向量，再用两块显卡的 D3D11 HEVC 解码器
   * 出参照（vdecvecgen_hevc.h）。输出路径是下一个参数，缺省值见下。 */
  if ((argc > 1) && (strcmp (argv[1], "-hevc") == 0)) {
    const char *Path = (argc > 2) ? argv[2] : "vdecprobe_hevc_vectors.h";

    if (argc > 3) {
      printf ("usage: vdecvecgen -hevc [header]\n");
      return 1;
    }
    return VdvHevcGen (Path);
  }
  /* -av1：读下载目录里的 8 份 libaom 测试码流与 .md5，按 libaom 的 SHA-1 核对后
   * 生成 AV1 向量头（vdecvecgen_av1.h）。目录与输出路径都是必选参数。 */
  if ((argc > 1) && (strcmp (argv[1], "-av1") == 0)) {
    if (argc != 4) {
      printf ("usage: vdecvecgen -av1 <download-directory> <header>\n");
      return 1;
    }
    return Vdva1Gen (argv[2], argv[3]);
  }
  /* High 段用 CAVLC 的原因见文件头：这一版编码器打开 8x8 变换时 CABAC 码流解不出来 */
  static const VDV_CONFIG Configs[4] = {
    { "baseline", eAVEncH264VProfile_Base, 0, 0, 3u, 0u },
    { "main",     eAVEncH264VProfile_Main, 1, 0, 3u, 0u },
    { "high",     eAVEncH264VProfile_High, 0, 1, 3u, 0u },
    { "main-b",   eAVEncH264VProfile_Main, 1, 0, 4u, 1u },
  };
  const char *Path;
  VDV_ENCODED Seg[4];
  uint32_t Count = 0u;
  uint32_t I;
  char EncVersion[32];
  char DecVersion[32];
  char SliceNote[96];
  char BNote[96];
  HRESULT Hr;
  int Ok = 1;

  /* -mp4 <文件> [-codec h264|hevc|av1] [-verify]：MF 的 Sink Writer 写一段短片，可选读回核对。
   * 其余情况沿用原用法。 */
  if ((argc > 1) && (strcmp (argv[1], "-mp4") == 0)) {
    VMP4_CODEC Codec = VMP4_CODEC_DEFAULT;
    int        Verify = 0;
    int        Arg;
    int        Rc;

    if (argc < 3) {
      printf ("usage: vdecvecgen [-mp4 <file.mp4> [-codec h264|hevc|av1] [-verify]] [header.h]\n");
      return 2;
    }
    for (Arg = 3; Arg < argc; Arg++) {
      if ((strcmp (argv[Arg], "-codec") == 0) && ((Arg + 1) < argc) && (Codec == VMP4_CODEC_DEFAULT)) {
        Arg++;
        if (strcmp (argv[Arg], "h264") == 0) {
          Codec = VMP4_CODEC_H264;
        } else if (strcmp (argv[Arg], "hevc") == 0) {
          Codec = VMP4_CODEC_HEVC;
        } else if (strcmp (argv[Arg], "av1") == 0) {
          Codec = VMP4_CODEC_AV1;
        } else {
          printf ("vdecvecgen: -mp4: unknown codec '%s' (expected h264, hevc or av1)\n", argv[Arg]);
          return 2;
        }
      } else if (strcmp (argv[Arg], "-verify") == 0) {
        Verify = 1;
      } else {
        printf ("vdecvecgen: -mp4: unexpected argument '%s'\n", argv[Arg]);
        printf ("usage: vdecvecgen [-mp4 <file.mp4> [-codec h264|hevc|av1] [-verify]] [header.h]\n");
        return 2;
      }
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
    Rc = WriteMp4Clip (argv[2], Codec);
    if ((Rc == VMP4_EXIT_OK) && (Verify != 0)) {
      Rc = VerifyMp4Clip (argv[2]);
    }
    (void)MFShutdown ();
    (void)CoUninitialize ();
    return Rc;
  }

  Path = (argc > 1) ? argv[1] : "vdecprobe_vectors.h";

  memset (Seg, 0, sizeof (Seg));
  QueryDllVersion (L"C:\\Windows\\System32\\mfh264enc.dll", EncVersion, sizeof (EncVersion));
  QueryDllVersion (L"C:\\Windows\\System32\\msmpeg2vdec.dll", DecVersion, sizeof (DecVersion));
  if (EncVersion[0] == '\0') {
    (void)strcpy (EncVersion, "unknown");
  }
  if (DecVersion[0] == '\0') {
    (void)strcpy (DecVersion, "unknown");
  }
  (void)snprintf (SliceNote, sizeof (SliceNote), "CAVLC、8x8 变换、每帧四片");
  (void)snprintf (BNote, sizeof (BNote), "第四段未生成（编码器不接受 B 帧或码流里没有 B 片）");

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

  for (I = 0u; (I < 3u) && Ok; I++) {
    BUF Raw = { 0 };
    BUF Stream = { 0 };
    BUF Seq = { 0 };
    VDV_ENCODED Enc;

    memset (&Enc, 0, sizeof (Enc));
    Hr = EncodeSegment (&Configs[I], &Raw, &Seq);
    if (FAILED (Hr)) {
      printf ("vdecvecgen: %s: encode failed 0x%08lx\n", Configs[I].Name, (unsigned long)Hr);
      BufFree (&Raw);
      BufFree (&Seq);
      Ok = 0;
      break;
    }
    if (NormalizeStream (&Raw, &Seq, &Stream) == 0) {
      printf ("vdecvecgen: %s: cannot convert to Annex B\n", Configs[I].Name);
      BufFree (&Raw);
      BufFree (&Stream);
      BufFree (&Seq);
      Ok = 0;
      break;
    }
    BufFree (&Raw);
    if (ParseStream (Stream.Data, Stream.Bytes, &Enc) == 0) {
      printf ("vdecvecgen: %s: parse failed\n", Configs[I].Name);
      BufFree (&Stream);
      BufFree (&Seq);
      Ok = 0;
      break;
    }
    if ((Enc.FrameCount != Configs[I].FrameCount) || (Enc.ProfileIdc != Configs[I].Profile)) {
      printf ("vdecvecgen: %s: parsed %u frame(s), profile %u\n", Configs[I].Name,
              (unsigned)Enc.FrameCount, (unsigned)Enc.ProfileIdc);
      BufFree (&Stream);
      BufFree (&Seq);
      Ok = 0;
      break;
    }
    if (DecodeReference (&Stream, &Seq, &Enc) != S_OK) {
      printf ("vdecvecgen: %s: reference decode failed\n", Configs[I].Name);
      BufFree (&Stream);
      BufFree (&Seq);
      Ok = 0;
      break;
    }
    if (CheckReference (Configs[I].Name, &Enc) == 0) {
      BufFree (&Stream);
      BufFree (&Seq);
      Ok = 0;
      break;
    }
    if ((I == 2u) && (Enc.Transform8x8 == 0u)) {
      printf ("vdecvecgen: high: the PPS has transform_8x8_mode_flag 0; the segment would not test the 8x8 "
              "transform\n");
      BufFree (&Stream);
      BufFree (&Seq);
      Ok = 0;
      break;
    }
    if ((I == 2u) && (Enc.DecodeSlices[0] != 4u)) {
      printf ("vdecvecgen: high: slice control gave %u slice(s), keep going\n",
              (unsigned)Enc.DecodeSlices[0]);
      Enc.SliceControlMode = 0u;
      (void)snprintf (SliceNote, sizeof (SliceNote), "CAVLC、8x8 变换、每帧一片（片控制属性未生效）");
    } else if (I == 2u) {
      Enc.SliceControlMode = 1u;
    }
    Enc.Name  = Configs[I].Name;
    Enc.Data  = Stream.Data;
    Enc.Bytes = Stream.Bytes;
    Stream.Data = NULL;
    BufFree (&Seq);
    Seg[Count++] = Enc;
    printf ("vdecvecgen: %s %u frame(s) %u byte(s) profile %u entropy %u t8x8 %u crc %08x\n",
            Configs[I].Name, (unsigned)Enc.FrameCount, (unsigned)Enc.Bytes,
            (unsigned)Enc.ProfileIdc, (unsigned)Enc.EntropyCabac, (unsigned)Enc.Transform8x8,
            (unsigned)Enc.Crc[0]);
  }

  /* 第四段：开一个 B 帧；编码器不接受或码流里没有 B 片时跳过。 */
  if (Ok) {
    BUF Raw = { 0 };
    BUF Stream = { 0 };
    BUF Seq = { 0 };
    VDV_ENCODED Enc;

    memset (&Enc, 0, sizeof (Enc));
    Hr = EncodeSegment (&Configs[3], &Raw, &Seq);
    if (SUCCEEDED (Hr) && (NormalizeStream (&Raw, &Seq, &Stream) != 0) &&
        (ParseStream (Stream.Data, Stream.Bytes, &Enc) != 0) && (Enc.HasBFrame != 0) &&
        (Enc.FrameCount == Configs[3].FrameCount) && (DecodeReference (&Stream, &Seq, &Enc) == S_OK) &&
        (CheckReference (Configs[3].Name, &Enc) != 0)) {
      Enc.Name  = Configs[3].Name;
      Enc.Data  = Stream.Data;
      Enc.Bytes = Stream.Bytes;
      Stream.Data = NULL;
      Seg[Count++] = Enc;
      {
        uint32_t B = 0u;
        uint32_t K;
        for (K = 0u; K < Enc.FrameCount; K++) {
          if (Enc.DecodeKind[K] == 1u) {
            B++;
          }
        }
        (void)snprintf (BNote, sizeof (BNote), "第四段 main-b 共 %u 帧、其中 %u 个 B 帧",
                        (unsigned)Enc.FrameCount, (unsigned)B);
        printf ("vdecvecgen: main-b %u frame(s) %u byte(s) %u B frame(s)\n",
                (unsigned)Enc.FrameCount, (unsigned)Enc.Bytes, (unsigned)B);
      }
    } else {
      printf ("vdecvecgen: main-b skipped (encoder rejected B frames or stream has no B slice)\n");
    }
    BufFree (&Raw);
    BufFree (&Stream);
    BufFree (&Seq);
  }

  if (Ok) {
    Ok = WriteHeader (Path, Seg, Count, EncVersion, DecVersion, SliceNote, BNote);
  }
  for (I = 0u; I < Count; I++) {
    free (Seg[I].Data);
  }
  (void)MFShutdown ();
  (void)CoUninitialize ();
  if (!Ok) {
    return 1;
  }
  printf ("vdecvecgen: wrote %s (%u segment(s))\n", Path, (unsigned)Count);
  return 0;
}
