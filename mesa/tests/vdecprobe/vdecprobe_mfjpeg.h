/*
 * vdecprobe_mfjpeg.h：-d3d11mfjpeg 组——观察系统的 MJPEG 解码器（Media Foundation）与 WIC 的 JPEG 解码器是否经本驱动的
 * D3D11 MJPEG/JPEG profile 用 rkjpegd。三项都是观察项：系统组件用不用本驱动由系统决定，探针只读出结果，不判"不用"为失败。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 *   mf_mjpeg_enum   MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_ALL, {MFMediaType_Video, MFVideoFormat_MJPG}, 输出不限)，
 *                   逐个写友好名（MFT_FRIENDLY_NAME_Attribute）、是否硬件 MFT（带 MFT_ENUM_HARDWARE_URL_Attribute）、
 *                   MF_TRANSFORM_FLAGS_Attribute 与类号。SDK 没有 MF 的 MJPEG 解码器类号（只有 DirectShow 的 CLSID_MjpegDec），
 *                   所以按类型枚举。枚举成功即 PASS（一个都没有也是观察结果）；MFTEnumEx 本身失败记 SKIP。
 *   mf_mjpeg_d3d11  取枚举里第一个同步 MFT（MF_TRANSFORM_FLAGS_Attribute 不含 ASYNCMFT、HARDWARE、FIELDOFUSE，且不带硬件
 *                   URL：异步与硬件 MFT 要先解锁、按事件模型传入数据，本组按同步的 ProcessInput/ProcessOutput 传入），激活，
 *                   交 D3D11 设备管理器（VpMfManager，与 -d3d11mf 同一个），输入 MJPG（尺寸取图像的 SOF），输出取解码器给的
 *                   NV12，没有时取 YUY2，把整份图像作一个样本传入，取一帧输出。图像是内置的 Landscape_5.jpg（200x300，
 *                   4:2:0，即 MJPEG_VLD_420 一行）：系统的 MJPEG Decoder MFT 拒收奇数宽的 MJPG 输入类型（电脑上实测
 *                   227x149 与 227x150 回 MF_E_INVALIDMEDIATYPE，228x149、228x150 收下），testorig.jpg 宽 227 用不了。
 *                   前后各读一次 0xE08 的 rkjpegd 段（JpgDone 等）。判定：
 *                     - JpgFail、JpgTimeout、JpgFault 有增加：FAIL（系统解码器经本驱动提交的作业出错）；
 *                     - JpgDone 增量为 0：写 "system MJPEG decoder did not use rkjpegd"，PASS；
 *                     - 增量大于 0：输出与 WIC 在 CPU 上解出的结果比 PSNR（vdecprobe_jpeg.h 的 VpjJudgeNv12，亮度与色度都不低于
 *                       40 dB），通过 PASS、不通过 FAIL；用了 rkjpegd 却没有输出或读不回，FAIL。
 *                   解码器拒收设备管理器（写出 hr）时它不在本设备上解码，仍不带管理器解完这一帧，读数与判定同上。
 *                   激活失败、类型被拒、没有输出而计数没动：系统一侧，记 SKIP 并写哪一步与 hr。
 *   wic_jpeg        CLSID_WICJpegDecoder（SDK um/wincodec.h）解 4096x4096 的拼图（vdecprobe_jpeg.h 的 VpjBigImage），
 *                   按帧的原生像素格式 CopyPixels 整帧，写耗时与 JpgDone 的增量，PASS；错误计数有增加时 FAIL；WIC 某一步
 *                   失败记 SKIP。
 *
 * 组末写一行汇总：选用的 MFT 友好名、是否硬件、两项各自的 JpgDone 增量。探针只读计数与输出样本的类型，不读 UMD 日志：
 * 日志文件属驱动，系统组件建解码器时的 GUID 行由在开发板上读日志的人对照。
 * 带 -anyadapter（别家显卡）时不读计数：第二项在输出读得回时照样与 WIC 比 PSNR（核对探针本身的读回与比较），不符记 SKIP。
 * 本组离屏，没有可见画面。
 *
 * 本文件是 vdecprobe.c 的一部分：在 vdecprobe_jpeg.h、vdecprobe_vlunit.h、vdecprobe_d3d11.h 与 vdecprobe_mf.h 之后包含，
 * 用其中的 VpjParse、VpjBigImage、VpjWicDecode、VpjJudgeNv12、k_vdvj_decode、k_vpjClsidWicFactory、VpuCountOf、
 * VpuCountRead、VpD3d11Open、VpKmtOpen、KmtCountersRead、VpUnbuilt、Vpd11HaveProfile、MfMakeType、MfFeedOne、
 * MfTextureFromSample、MfMpeg2OutSize、MfMpeg2Stride 与 VpMfManager。不单独编译。
 */
#ifndef VDECPROBE_MFJPEG_H
#define VDECPROBE_MFJPEG_H

/* CLSID_WICJpegDecoder 与 IID_IWICBitmapDecoder、GUID_WICPixelFormat24bppBGR，照 SDK um/wincodec.h 本地固化
   （与 vdecprobe_jpeg.h 的 WIC 常量同一写法，不依赖导入库给出 GUID 的定义）。 */
static const GUID k_mfjClsidWicJpegDecoder = { 0x9456a480u, 0xe88bu, 0x43eau,
  { 0x9eu, 0x73u, 0x0bu, 0x2du, 0x9bu, 0x71u, 0xb1u, 0xcau } };
static const GUID k_mfjIidWicBitmapDecoder = { 0x9edde9e7u, 0x8deeu, 0x47eau,
  { 0x99u, 0xdfu, 0xe6u, 0xfau, 0xf2u, 0xedu, 0x44u, 0xbfu } };
static const GUID k_mfjFmt24bppBgr = { 0x6fddc324u, 0x4e03u, 0x4bfeu,
  { 0xb1u, 0x85u, 0x3du, 0x77u, 0x76u, 0x8du, 0xc9u, 0x0cu } };

/* 第二项只驱动同步 MFT：带这几个标志的要按异步事件模型或先解锁才能用。 */
#define MFJ_FLAGS_NOT_SYNC (MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_FIELDOFUSE)

/* 一组里三项共享的读数，组末的汇总行用。 */
typedef struct {
  IMFActivate **Acts;
  UINT32        Count;
  unsigned      HardwareCount;  /* 枚举里带硬件 URL 的 MFT 个数 */
  int           Pick;           /* 第二项用的 MFT 下标；-1 = 没有同步 MFT */
  char          Friendly[128];  /* Pick 的友好名 */
  int           PickHardware;   /* Pick 是否带硬件 URL；-1 = 没有 Pick */
  char          MfDelta[48];    /* 第二项的 JpgDone 增量；没读到时写原因 */
  char          WicDelta[48];   /* 第三项的 JpgDone 增量；没读到时写原因 */
} MFJ_RUN;

/* 一帧输出的 CPU 副本：Buf 按 Pitch 排行；NV12 的色度在 ChromaOffset，YUY2 时为 0；W、H 是输出纹理或输出类型的宽高。 */
typedef struct {
  uint8_t *Buf;
  uint32_t Pitch;
  uint32_t ChromaOffset;
  uint32_t W;
  uint32_t H;
  int      Yuy2;
  int      HasDxgi;       /* 输出样本的缓冲带 IMFDXGIBuffer */
  int      OwnDevice;     /* 那个纹理属于交进管理器的本设备 */
  char     Detail[128];   /* INFO 行里的几何读数 */
} MFJ_FRAME;

/* GUID 的文本形式（INFO 行用）。 */
static void
MfjGuidText (const GUID *G, char *Buf, size_t Cap)
{
  snprintf (Buf, Cap, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", (unsigned long)G->Data1,
            (unsigned)G->Data2, (unsigned)G->Data3, (unsigned)G->Data4[0], (unsigned)G->Data4[1], (unsigned)G->Data4[2],
            (unsigned)G->Data4[3], (unsigned)G->Data4[4], (unsigned)G->Data4[5], (unsigned)G->Data4[6],
            (unsigned)G->Data4[7]);
}

/* 视频子类型的 FOURCC（MF 的视频子类型 GUID 把 FOURCC 放在 Data1）；不可打印的写十六进制。 */
static void
MfjFourcc (const GUID *G, char *Buf, size_t Cap)
{
  char     C[5];
  unsigned I;

  for (I = 0u; I < 4u; I++) {
    C[I] = (char)((G->Data1 >> (8u * I)) & 0xFFu);
    if ((C[I] < 0x20) || (C[I] > 0x7E)) {
      snprintf (Buf, Cap, "0x%08lX", (unsigned long)G->Data1);
      return;
    }
  }
  C[4] = '\0';
  snprintf (Buf, Cap, "%s", C);
}

/* 读 rkjpegd 段的计数。别家显卡（-anyadapter）不读，回 0、不打行；本驱动上读不到或结构短于版本 5 时已打出该项的
   FAIL 行，回 -1，该项到此为止；回 1 = 读到。 */
static int
MfjCount (APP *A, const VP_D3D11 *V, const char *Name, const char *When, VPU_COUNT *C)
{
  rkgpu_video_state St;

  memset (C, 0, sizeof (*C));
  if (V->anyAdapter != 0) {
    return 0;
  }
  if (KmtCountersRead (A, &V->kmt, 0, Name, When, &St) == 0) {
    return -1;
  }
  VpuCountOf (&St, RKG_VID_SUB_UNIT_RKJPEGD, C);
  if (C->Have == 0) {
    Test (Name, 0, "VIDEO_STATE is shorter than version 5 and has no rkjpegd segment (JpgDone cannot be read)");
    return -1;
  }
  return 1;
}

/* 等 rkjpegd 段的计数动一下（Done、Fail、Timeout、Fault 任一变化）或到 -Timeout 的上限：系统组件交回输出不表示内核已经把
   作业记成完成。系统组件没有用 rkjpegd 时等满上限（缺省 2 秒）。只等，不判。 */
static void
MfjWait (APP *A, const VPU_COUNT *B)
{
  DWORD T0 = GetTickCount ();

  for (;;) {
    VPU_COUNT Now;

    if (VpuCountRead (A, RKG_VID_SUB_UNIT_RKJPEGD, &Now) == 0) {
      return;
    }
    if ((Now.Done != B->Done) || (Now.Fail != B->Fail) || (Now.Timeout != B->Timeout) || (Now.Fault != B->Fault)) {
      return;
    }
    if ((GetTickCount () - T0) >= A->TimeoutMs) {
      return;
    }
    Sleep (VP_POLL_MS);
  }
}

/* 计数读数的文本（INFO 行用）与"错误计数有增加"的判断。 */
static void
MfjCountText (const VPU_COUNT *B, const VPU_COUNT *Af, char *Buf, size_t Cap)
{
  snprintf (Buf, Cap, "JpgSubmit %u->%u, JpgDone %u->%u (delta %u), JpgFail %u->%u, JpgTimeout %u->%u, JpgReject %u->%u, "
            "JpgFault %u->%u", (unsigned)B->Submit, (unsigned)Af->Submit, (unsigned)B->Done, (unsigned)Af->Done,
            (unsigned)(Af->Done - B->Done), (unsigned)B->Fail, (unsigned)Af->Fail, (unsigned)B->Timeout,
            (unsigned)Af->Timeout, (unsigned)B->Reject, (unsigned)Af->Reject, (unsigned)B->Fault, (unsigned)Af->Fault);
}

static int
MfjErrorsGrew (const VPU_COUNT *B, const VPU_COUNT *Af)
{
  return ((Af->Fail != B->Fail) || (Af->Timeout != B->Timeout) || (Af->Fault != B->Fault)) ? 1 : 0;
}

/* ---- mf_mjpeg_enum ---------------------------------------------------------------------------------------------- */

static void
MfjEnum (MFJ_RUN *R)
{
  MFT_REGISTER_TYPE_INFO In;
  HRESULT                hr;
  UINT32                 I;
  char                   Why[256];

  memset (&In, 0, sizeof (In));
  In.guidMajorType = MFMediaType_Video;
  In.guidSubtype = MFVideoFormat_MJPG;
  hr = MFTEnumEx (MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_ALL, &In, NULL, &R->Acts, &R->Count);
  if (FAILED (hr)) {
    R->Acts = NULL;
    R->Count = 0u;
    snprintf (Why, sizeof (Why), "MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_ALL, MJPG) failed (hr=0x%08lX)",
              (unsigned long)hr);
    Skip ("mf_mjpeg_enum", Why);
    return;
  }
  Info ("mf_mjpeg_enum: MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_ALL, MJPG -> any) found %u decoder MFT(s)",
        (unsigned)R->Count);
  for (I = 0u; I < R->Count; I++) {
    IMFActivate *Act = R->Acts[I];
    LPWSTR       NameW = NULL;
    UINT32       NameLen = 0u;
    UINT32       UrlLen = 0u;
    UINT32       Flags = 0u;
    GUID         Clsid;
    char         Name[128] = "(no friendly name)";
    char         ClsidText[48] = "(no class id)";
    int          Hardware;
    int          HaveFlags;

    if (SUCCEEDED (Act->lpVtbl->GetAllocatedString (Act, &MFT_FRIENDLY_NAME_Attribute, &NameW, &NameLen)) &&
        (NameW != NULL)) {
      WideCharToMultiByte (CP_ACP, 0, NameW, -1, Name, (int)sizeof (Name), NULL, NULL);
      CoTaskMemFree (NameW);
    }
    Hardware = SUCCEEDED (Act->lpVtbl->GetStringLength (Act, &MFT_ENUM_HARDWARE_URL_Attribute, &UrlLen)) ? 1 : 0;
    HaveFlags = SUCCEEDED (Act->lpVtbl->GetUINT32 (Act, &MF_TRANSFORM_FLAGS_Attribute, &Flags)) ? 1 : 0;
    memset (&Clsid, 0, sizeof (Clsid));
    if (SUCCEEDED (Act->lpVtbl->GetGUID (Act, &MFT_TRANSFORM_CLSID_Attribute, &Clsid))) {
      MfjGuidText (&Clsid, ClsidText, sizeof (ClsidText));
    }
    Info ("mf_mjpeg_enum: [%u] \"%s\" hardware=%d flags=%s0x%08X clsid=%s", (unsigned)I, Name, Hardware,
          (HaveFlags != 0) ? "" : "(not set) ", (unsigned)Flags, ClsidText);
    R->HardwareCount += (Hardware != 0) ? 1u : 0u;
    if ((R->Pick < 0) && (Hardware == 0) && ((Flags & (UINT32)MFJ_FLAGS_NOT_SYNC) == 0u)) {
      R->Pick = (int)I;
      R->PickHardware = 0;
      snprintf (R->Friendly, sizeof (R->Friendly), "%s", Name);
    }
  }
  Test ("mf_mjpeg_enum", 1, NULL);
}

/* ---- mf_mjpeg_d3d11 --------------------------------------------------------------------------------------------- */

/* 在解码器给的输出类型里选 NV12，没有时选 YUY2，设上。回 1 = 设上，*Yuy2 写选中的是哪一种；0 = 都没有或都设不上，Why 写
   解码器给出的子类型。 */
static int
MfjSetOutput (IMFTransform *Dec, int *Yuy2, char *Why, size_t Cap)
{
  char   List[160];
  size_t Len = 0u;
  int    Pass;

  List[0] = '\0';
  for (Pass = 0; Pass < 2; Pass++) {
    const GUID *Want = (Pass == 0) ? &MFVideoFormat_NV12 : &MFVideoFormat_YUY2;
    DWORD       I;

    for (I = 0u; I < 32u; I++) {
      IMFMediaType *T = NULL;
      GUID          Sub;

      if (FAILED (Dec->lpVtbl->GetOutputAvailableType (Dec, 0u, I, &T)) || (T == NULL)) {
        break;
      }
      if (SUCCEEDED (T->lpVtbl->GetGUID (T, &MF_MT_SUBTYPE, &Sub))) {
        if ((Pass == 0) && (Len < sizeof (List))) {
          char Cc[16];
          int  N;

          MfjFourcc (&Sub, Cc, sizeof (Cc));
          N = snprintf (List + Len, sizeof (List) - Len, "%s%s", (Len != 0u) ? " " : "", Cc);
          Len += (N > 0) ? (size_t)N : 0u;
        }
        if (IsEqualGUID (&Sub, Want)) {
          HRESULT hr = Dec->lpVtbl->SetOutputType (Dec, 0u, T, 0u);

          T->lpVtbl->Release (T);
          if (SUCCEEDED (hr)) {
            *Yuy2 = Pass;
            return 1;
          }
          continue;
        }
      }
      T->lpVtbl->Release (T);
    }
  }
  snprintf (Why, Cap, "the decoder offers no NV12 or YUY2 output type it accepts (offered: %s)",
            (List[0] != '\0') ? List : "none");
  return 0;
}

/* 取一帧输出。回 1 = 取到，*Out 是样本（调用方 Release）；0 = 没有，Why 写最后一步与 hr。输出要求换类型
   （MF_E_TRANSFORM_STREAM_CHANGE）时按 MfjSetOutput 重设；要更多输入时发一次 DRAIN 再取。 */
static int
MfjPull (IMFTransform *Dec, int *Yuy2, IMFSample **Out, char *Why, size_t Cap)
{
  int Round;
  int Drained = 0;

  *Out = NULL;
  for (Round = 0; Round < 8; Round++) {
    MFT_OUTPUT_STREAM_INFO Si;
    MFT_OUTPUT_DATA_BUFFER Odb;
    IMFSample             *Supplied = NULL;
    IMFMediaBuffer        *Mb = NULL;
    DWORD                  Status = 0u;
    HRESULT                hr;

    hr = Dec->lpVtbl->GetOutputStreamInfo (Dec, 0u, &Si);
    if (FAILED (hr)) {
      snprintf (Why, Cap, "GetOutputStreamInfo failed (hr=0x%08lX)", (unsigned long)hr);
      return 0;
    }
    memset (&Odb, 0, sizeof (Odb));
    if ((Si.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) == 0u) {
      /* 解码器不出样本时由本方给一个系统内存样本，大小按解码器报的 cbSize（没报时按 4096x4096 的 YUY2 上界）。 */
      if (FAILED (MFCreateSample (&Supplied)) ||
          FAILED (MFCreateMemoryBuffer ((Si.cbSize != 0u) ? Si.cbSize : (DWORD)(4096u * 4096u * 2u), &Mb))) {
        if (Supplied != NULL) {
          Supplied->lpVtbl->Release (Supplied);
        }
        snprintf (Why, Cap, "an output sample of %lu byte(s) could not be created", (unsigned long)Si.cbSize);
        return 0;
      }
      (void)Supplied->lpVtbl->AddBuffer (Supplied, Mb);
      Mb->lpVtbl->Release (Mb);
      Odb.pSample = Supplied;
    }
    hr = Dec->lpVtbl->ProcessOutput (Dec, 0u, 1u, &Odb, &Status);
    if (Odb.pEvents != NULL) {
      Odb.pEvents->lpVtbl->Release (Odb.pEvents);
    }
    if ((hr == S_OK) && (Odb.pSample != NULL)) {
      *Out = Odb.pSample;              /* 本方给的样本即 Supplied，引用转给调用方 */
      return 1;
    }
    if (Odb.pSample != NULL) {
      Odb.pSample->lpVtbl->Release (Odb.pSample);
    }
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
      if (MfjSetOutput (Dec, Yuy2, Why, Cap) == 0) {
        return 0;
      }
      continue;
    }
    if ((hr == MF_E_TRANSFORM_NEED_MORE_INPUT) && (Drained == 0)) {
      (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_COMMAND_DRAIN, 0u);
      Drained = 1;
      continue;
    }
    snprintf (Why, Cap, "ProcessOutput gave no frame (hr=0x%08lX, status 0x%lX)%s", (unsigned long)hr,
              (unsigned long)Status, (Drained != 0) ? " after MFT_MESSAGE_COMMAND_DRAIN" : "");
    return 0;
  }
  snprintf (Why, Cap, "ProcessOutput asked for a new output type more than 8 times");
  return 0;
}

/* 输出纹理读回：拷贝子资源到暂存纹理，整块拷进 F->Buf（NV12 是亮度 Height 行加色度 Height / 2 行）。释放 Tex。 */
static int
MfjReadTexture (VP_D3D11 *V, IMFSample *Sample, ID3D11Texture2D *Tex, MFJ_FRAME *F, char *Why, size_t Cap)
{
  ID3D11Texture2D         *St = NULL;
  IMFMediaBuffer          *Mb = NULL;
  IMFDXGIBuffer           *Dxb = NULL;
  D3D11_TEXTURE2D_DESC     D;
  D3D11_MAPPED_SUBRESOURCE Mp;
  DXGI_FORMAT              Want = (F->Yuy2 != 0) ? DXGI_FORMAT_YUY2 : DXGI_FORMAT_NV12;
  UINT                     Subres = 0u;
  UINT                     Rows;
  UINT                     ArraySize;
  HRESULT                  hr;
  int                      Ok = 0;

  if (SUCCEEDED (Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Mb)) && (Mb != NULL) &&
      SUCCEEDED (Mb->lpVtbl->QueryInterface (Mb, &IID_IMFDXGIBuffer, (void **)&Dxb)) && (Dxb != NULL)) {
    (void)Dxb->lpVtbl->GetSubresourceIndex (Dxb, &Subres);
    Dxb->lpVtbl->Release (Dxb);
  }
  if (Mb != NULL) {
    Mb->lpVtbl->Release (Mb);
  }
  Tex->lpVtbl->GetDesc (Tex, &D);
  ArraySize = D.ArraySize;
  if (D.Format != Want) {
    snprintf (Why, Cap, "the output texture format is DXGI %u, not %s (%u)", (unsigned)D.Format,
              (F->Yuy2 != 0) ? "YUY2" : "NV12", (unsigned)Want);
    goto Out;
  }
  Rows = (F->Yuy2 != 0) ? D.Height : (D.Height + D.Height / 2u);
  D.BindFlags = 0u;
  D.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  D.Usage = D3D11_USAGE_STAGING;
  D.MiscFlags = 0u;
  D.ArraySize = 1u;
  D.MipLevels = 1u;
  hr = V->device->lpVtbl->CreateTexture2D (V->device, &D, NULL, &St);
  if (FAILED (hr) || (St == NULL)) {
    snprintf (Why, Cap, "the staging copy of the output texture (subresource %u) could not be created (hr=0x%08lX)",
              (unsigned)Subres, (unsigned long)hr);
    goto Out;
  }
  V->context->lpVtbl->CopySubresourceRegion (V->context, (ID3D11Resource *)St, 0u, 0u, 0u, 0u, (ID3D11Resource *)Tex,
                                             Subres, NULL);
  V->context->lpVtbl->Flush (V->context);
  hr = V->context->lpVtbl->Map (V->context, (ID3D11Resource *)St, 0u, D3D11_MAP_READ, 0u, &Mp);
  if (FAILED (hr)) {
    snprintf (Why, Cap, "the staging copy of the output texture (subresource %u) could not be mapped (hr=0x%08lX)",
              (unsigned)Subres, (unsigned long)hr);
    goto Out;
  }
  F->Buf = (uint8_t *)malloc ((size_t)Mp.RowPitch * Rows);
  if (F->Buf != NULL) {
    memcpy (F->Buf, Mp.pData, (size_t)Mp.RowPitch * Rows);
  }
  V->context->lpVtbl->Unmap (V->context, (ID3D11Resource *)St, 0u);
  if (F->Buf == NULL) {
    snprintf (Why, Cap, "out of memory for the %ux%u readback copy", (unsigned)D.Width, (unsigned)D.Height);
    goto Out;
  }
  F->Pitch = (uint32_t)Mp.RowPitch;
  F->ChromaOffset = (F->Yuy2 != 0) ? 0u : F->Pitch * D.Height;
  F->W = D.Width;
  F->H = D.Height;
  snprintf (F->Detail, sizeof (F->Detail), "texture %ux%u array %u subresource %u pitch %u", (unsigned)D.Width,
            (unsigned)D.Height, (unsigned)ArraySize, (unsigned)Subres, (unsigned)F->Pitch);
  Ok = 1;
Out:
  if (St != NULL) {
    St->lpVtbl->Release (St);
  }
  Tex->lpVtbl->Release (Tex);
  return Ok;
}

/* 系统内存样本读回：IMFMediaBuffer::Lock 的压平视图，行距取输出类型的 MF_MT_DEFAULT_STRIDE（与 -d3d11mf 的 MPEG-2 软件
   参照同一读法），NV12 的色度从 行距 × 高 起。 */
static int
MfjReadSystem (IMFTransform *Dec, IMFSample *Sample, MFJ_FRAME *F, char *Why, size_t Cap)
{
  IMFMediaBuffer *Mb = NULL;
  BYTE           *P = NULL;
  DWORD           Len = 0u;
  UINT            W = 0u, H = 0u, Stride, Rows;
  HRESULT         hr;
  int             Ok = 0;

  if (MfMpeg2OutSize (Dec, &W, &H) == 0) {
    snprintf (Why, Cap, "the decoder's current output type has no MF_MT_FRAME_SIZE");
    return 0;
  }
  Stride = MfMpeg2Stride (Dec, (F->Yuy2 != 0) ? 2u * W : W);
  Rows = (F->Yuy2 != 0) ? H : (H + (H + 1u) / 2u);
  if (FAILED (Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Mb)) || (Mb == NULL)) {
    snprintf (Why, Cap, "the output sample has no buffer");
    return 0;
  }
  hr = Mb->lpVtbl->Lock (Mb, &P, NULL, &Len);
  if (FAILED (hr) || (P == NULL)) {
    snprintf (Why, Cap, "IMFMediaBuffer::Lock on the output sample failed (hr=0x%08lX)", (unsigned long)hr);
    Mb->lpVtbl->Release (Mb);
    return 0;
  }
  if ((size_t)Stride * Rows > (size_t)Len) {
    snprintf (Why, Cap, "the output sample holds %lu byte(s), less than the %ux%u %s frame at stride %u",
              (unsigned long)Len, (unsigned)W, (unsigned)H, (F->Yuy2 != 0) ? "YUY2" : "NV12", (unsigned)Stride);
  } else {
    F->Buf = (uint8_t *)malloc ((size_t)Stride * Rows);
    if (F->Buf == NULL) {
      snprintf (Why, Cap, "out of memory for the %ux%u readback copy", (unsigned)W, (unsigned)H);
    } else {
      memcpy (F->Buf, P, (size_t)Stride * Rows);
      F->Pitch = Stride;
      F->ChromaOffset = (F->Yuy2 != 0) ? 0u : Stride * H;
      F->W = W;
      F->H = H;
      snprintf (F->Detail, sizeof (F->Detail), "system memory %ux%u stride %u length %lu", (unsigned)W, (unsigned)H,
                (unsigned)Stride, (unsigned long)Len);
      Ok = 1;
    }
  }
  (void)Mb->lpVtbl->Unlock (Mb);
  Mb->lpVtbl->Release (Mb);
  return Ok;
}

/* 一帧输出读回：带 IMFDXGIBuffer 时读纹理（并判纹理所属设备），否则读系统内存。 */
static int
MfjReadFrame (VP_D3D11 *V, IMFTransform *Dec, IMFSample *Sample, MFJ_FRAME *F, char *Why, size_t Cap)
{
  int              Mismatch = 0;
  ID3D11Texture2D *Tex = MfTextureFromSample (Sample, V, &F->HasDxgi, &Mismatch);

  if (Tex != NULL) {
    F->OwnDevice = (Mismatch == 0) ? 1 : 0;
    return MfjReadTexture (V, Sample, Tex, F, Why, Cap);
  }
  if (F->HasDxgi != 0) {
    snprintf (Why, Cap, "IMFDXGIBuffer::GetResource(ID3D11Texture2D) failed");
    return 0;
  }
  return MfjReadSystem (Dec, Sample, F, Why, Cap);
}

/* 输出与 WIC 参照比 PSNR。YUY2 先换成 NV12 的排法：亮度取偶数字节，色度取相邻两行的平均（4:2:2 → 4:2:0）。 */
static int
MfjJudge (const char *Name, const MFJ_FRAME *F, const VPJ_REF *Ref, char *Why, size_t Cap)
{
  VPJ_DIRECT Dr;
  uint8_t   *Tmp = NULL;
  int        Ok;

  if ((F->W < Ref->W) || (F->H < Ref->H)) {
    snprintf (Why, Cap, "the output is %ux%u, smaller than the %ux%u image", (unsigned)F->W, (unsigned)F->H,
              (unsigned)Ref->W, (unsigned)Ref->H);
    return 0;
  }
  memset (&Dr, 0, sizeof (Dr));
  if (F->Yuy2 == 0) {
    Dr.Out = F->Buf;
    Dr.Pitch = F->Pitch;
    Dr.ChromaOffset = F->ChromaOffset;
  } else {
    uint32_t P = 2u * Ref->Cw;
    uint32_t X, Y;

    Tmp = (uint8_t *)malloc ((size_t)P * (Ref->H + Ref->Ch));
    if (Tmp == NULL) {
      snprintf (Why, Cap, "out of memory for the YUY2 to NV12 conversion");
      return 0;
    }
    for (Y = 0u; Y < Ref->H; Y++) {
      for (X = 0u; X < Ref->W; X++) {
        Tmp[(size_t)Y * P + X] = F->Buf[(size_t)Y * F->Pitch + 2u * X];
      }
    }
    for (Y = 0u; Y < Ref->Ch; Y++) {
      uint32_t R0 = 2u * Y;
      uint32_t R1 = (R0 + 1u < Ref->H) ? R0 + 1u : R0;

      for (X = 0u; X < Ref->Cw; X++) {
        const uint8_t *A0 = F->Buf + (size_t)R0 * F->Pitch + 4u * X;
        const uint8_t *A1 = F->Buf + (size_t)R1 * F->Pitch + 4u * X;

        Tmp[(size_t)P * Ref->H + (size_t)Y * P + 2u * X] = (uint8_t)(((uint32_t)A0[1] + A1[1] + 1u) / 2u);
        Tmp[(size_t)P * Ref->H + (size_t)Y * P + 2u * X + 1u] = (uint8_t)(((uint32_t)A0[3] + A1[3] + 1u) / 2u);
      }
    }
    Dr.Out = Tmp;
    Dr.Pitch = P;
    Dr.ChromaOffset = P * Ref->H;
  }
  Ok = VpjJudgeNv12 (Name, &Dr, Ref, Why, Cap);
  free (Tmp);
  return Ok;
}

/* 第二项传入的内置图（为什么不用 testorig.jpg 见文件头注释）。 */
#define MFJ_MF_IMAGE "jpeg-landscape5"

/* 按名字找内置图；找不到回 NULL。 */
static const VDVJ_IMAGE *
MfjImage (const char *Name)
{
  uint32_t I;

  for (I = 0u; I < VDVJ_DECODE_COUNT; I++) {
    if (strcmp (k_vdvj_decode[I].Name, Name) == 0) {
      return &k_vdvj_decode[I];
    }
  }
  return NULL;
}

static void
MfjDecodeItem (APP *A, VP_D3D11 *V, MFJ_RUN *R)
{
  const char       *Name = "mf_mjpeg_d3d11";
  const VDVJ_IMAGE *Img = MfjImage (MFJ_MF_IMAGE);
  const uint8_t    *Data = (Img != NULL) ? Img->Data : NULL;
  uint32_t          Len = (Img != NULL) ? Img->Bytes : 0u;
  VPJ_PARSE         P;
  VPJ_REF           Ref;
  MFJ_FRAME         F;
  VPU_COUNT         B, Af;
  IMFTransform     *Dec = NULL;
  IMFAttributes    *Attr = NULL;
  IUnknown         *Dm = NULL;
  IMFMediaType     *In = NULL;
  IMFSample        *Out = NULL;
  const char       *MgrWhy = NULL;
  char              Why[600];
  char              Step[400];
  char              Counts[256];
  char              Manager[80] = "accepted";
  HRESULT           ManagerHr;
  UINT32            Aware = 0u;
  int               HaveAware = 0;
  int               Yuy2 = 0;
  int               Got = 0;
  int               Read = 0;
  int               HaveB = 0, HaveAf = 0, Known;
  uint32_t          Delta = 0u;
  HRESULT           hr;

  memset (&F, 0, sizeof (F));
  memset (&Ref, 0, sizeof (Ref));
  memset (&B, 0, sizeof (B));
  memset (&Af, 0, sizeof (Af));
  Step[0] = '\0';
  if (R->Pick < 0) {
    snprintf (R->MfDelta, sizeof (R->MfDelta), "not run");
    Skip (Name, (R->Count == 0u) ? "no MJPEG decoder MFT is registered (see mf_mjpeg_enum)"
                                 : "every MJPEG decoder MFT is asynchronous, hardware or field-of-use locked; this item "
                                   "drives a synchronous MFT only (see mf_mjpeg_enum)");
    return;
  }
  if (Img == NULL) {
    Test (Name, 0, "the built-in image " MFJ_MF_IMAGE " is missing from vdecprobe_jpeg_vectors.h");
    return;
  }
  if (VpjParse (Data, Len, &P, Why, sizeof (Why)) == 0) {
    Test (Name, 0, Why);
    return;
  }
  hr = R->Acts[R->Pick]->lpVtbl->ActivateObject (R->Acts[R->Pick], &IID_IMFTransform, (void **)&Dec);
  if (FAILED (hr) || (Dec == NULL)) {
    snprintf (R->MfDelta, sizeof (R->MfDelta), "not run");
    snprintf (Why, sizeof (Why), "ActivateObject of \"%s\" failed (hr=0x%08lX)", R->Friendly, (unsigned long)hr);
    Skip (Name, Why);
    Dec = NULL;
    goto Done;
  }
  if (SUCCEEDED (Dec->lpVtbl->GetAttributes (Dec, &Attr)) && (Attr != NULL)) {
    HaveAware = SUCCEEDED (Attr->lpVtbl->GetUINT32 (Attr, &MF_SA_D3D11_AWARE, &Aware)) ? 1 : 0;
    Attr->lpVtbl->Release (Attr);
  }
  hr = VpMfManager (V, &Dm, &MgrWhy);
  if (FAILED (hr)) {
    snprintf (R->MfDelta, sizeof (R->MfDelta), "not run");
    VpUnbuilt (V, Name, hr, MgrWhy);
    goto Done;
  }
  /* 拒收设备管理器的解码器在系统内存里解码，不会用 rkjpegd：这本身就是观察结果。仍照样解完这一帧，读出输出与计数，
     判定与收下管理器时相同（计数不动即 PASS）。 */
  ManagerHr = Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)Dm);
  if (FAILED (ManagerHr)) {
    snprintf (Manager, sizeof (Manager), "refused (MFT_MESSAGE_SET_D3D_MANAGER hr=0x%08lX)", (unsigned long)ManagerHr);
    Info ("%s: mft=\"%s\" refused the D3D11 device manager (hr=0x%08lX): it does not decode on this device; the frame is "
          "decoded without the manager to read the output and the job counters", Name, R->Friendly,
          (unsigned long)ManagerHr);
  }
  HaveB = MfjCount (A, V, Name, "before the MJPEG decoder ran", &B);
  if (HaveB < 0) {
    snprintf (R->MfDelta, sizeof (R->MfDelta), "not read");
    goto Done;
  }

  hr = MfMakeType (&In, &MFVideoFormat_MJPG, (UINT32)P.Width, (UINT32)P.Height);
  if (SUCCEEDED (hr)) {
    (void)In->lpVtbl->SetUINT32 (In, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    (void)In->lpVtbl->SetUINT64 (In, &MF_MT_PIXEL_ASPECT_RATIO, (((UINT64)1u) << 32) | 1u);
    hr = Dec->lpVtbl->SetInputType (Dec, 0u, In, 0u);
  }
  if (FAILED (hr)) {
    snprintf (Step, sizeof (Step), "SetInputType(MJPG %ux%u) was rejected (hr=0x%08lX)", (unsigned)P.Width,
              (unsigned)P.Height, (unsigned long)hr);
    goto Judge;
  }
  if (MfjSetOutput (Dec, &Yuy2, Step, sizeof (Step)) == 0) {
    goto Judge;
  }
  (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);
  (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
  hr = MfFeedOne (Dec, Data, Len, 0);
  if (FAILED (hr)) {
    snprintf (Step, sizeof (Step), "ProcessInput of the %u-byte %s sample failed (hr=0x%08lX)", (unsigned)Len,
              Img->Name, (unsigned long)hr);
    goto Judge;
  }
  Got = MfjPull (Dec, &Yuy2, &Out, Step, sizeof (Step));
  if (Got != 0) {
    F.Yuy2 = Yuy2;
    Read = MfjReadFrame (V, Dec, Out, &F, Step, sizeof (Step));
  }

Judge:
  if (HaveB > 0) {
    MfjWait (A, &B);
    HaveAf = MfjCount (A, V, Name, "after the MJPEG decoder ran", &Af);
    if (HaveAf < 0) {
      snprintf (R->MfDelta, sizeof (R->MfDelta), "not read");
      goto Done;
    }
  }
  Known = ((HaveB > 0) && (HaveAf > 0)) ? 1 : 0;
  if (Known != 0) {
    Delta = Af.Done - B.Done;
    MfjCountText (&B, &Af, Counts, sizeof (Counts));
    snprintf (R->MfDelta, sizeof (R->MfDelta), "%u", (unsigned)Delta);
  } else {
    snprintf (Counts, sizeof (Counts), "job counters not read (-anyadapter)");
    snprintf (R->MfDelta, sizeof (R->MfDelta), "not read (-anyadapter)");
  }
  Info ("%s: mft=\"%s\" d3d11aware=%d manager=%s input=MJPG %ux%u (%s) output=%s frame=%s dxgi-buffer=%d "
        "own-device=%d %s; %s", Name, R->Friendly, (HaveAware != 0) ? (int)Aware : -1, Manager, (unsigned)P.Width,
        (unsigned)P.Height, Img->Name,
        (Yuy2 != 0) ? "YUY2" : "NV12", (Got == 0) ? "none" : ((Read == 0) ? "unreadable" : "read"), F.HasDxgi,
        F.OwnDevice, (Read != 0) ? F.Detail : Step, Counts);

  if ((Known != 0) && (MfjErrorsGrew (&B, &Af) != 0)) {
    snprintf (Why, sizeof (Why), "a rkjpegd job submitted for the system MJPEG decoder failed: %s", Counts);
    Test (Name, 0, Why);
  } else if ((Known != 0) && (Delta == 0u)) {
    Info ("%s: system MJPEG decoder did not use rkjpegd (JpgDone delta 0)", Name);
    Test (Name, 1, NULL);
  } else if (Read == 0) {
    if (Known != 0) {
      snprintf (Why, sizeof (Why), "rkjpegd completed %u job(s) for the system MJPEG decoder but %s: %s", (unsigned)Delta,
                (Got == 0) ? "it gave no output" : "its output could not be read back", Step);
      Test (Name, 0, Why);
    } else {
      snprintf (Why, sizeof (Why), "the system MJPEG decoder gave %s: %s", (Got == 0) ? "no output" : "an unreadable output",
                Step);
      Skip (Name, Why);
    }
  } else {
    if (Known != 0) {
      Info ("%s: system MJPEG decoder used rkjpegd (JpgDone delta %u); comparing its output with WIC", Name,
            (unsigned)Delta);
    }
    if (VpjWicDecode (Data, Len, &Ref, Why, sizeof (Why)) == 0) {
      char Full[700];

      snprintf (Full, sizeof (Full), "the WIC reference could not be decoded: %s", Why);
      Skip (Name, Full);
    } else if (MfjJudge (Name, &F, &Ref, Why, sizeof (Why)) != 0) {
      Test (Name, 1, NULL);
    } else if (Known != 0) {
      Test (Name, 0, Why);
    } else {
      (void)strncat (Why, " (inconclusive on a foreign GPU)", sizeof (Why) - strlen (Why) - 1u);
      Skip (Name, Why);
    }
    VpjRefFree (&Ref);
  }

Done:
  free (F.Buf);
  if (Out != NULL) {
    Out->lpVtbl->Release (Out);
  }
  if (In != NULL) {
    In->lpVtbl->Release (In);
  }
  if (Dec != NULL) {
    Dec->lpVtbl->Release (Dec);
  }
  if (Dm != NULL) {
    Dm->lpVtbl->Release (Dm);
  }
}

/* ---- wic_jpeg ----------------------------------------------------------------------------------------------------- */

static void
MfjWicItem (APP *A, VP_D3D11 *V, MFJ_RUN *R)
{
  const char            *Name = "wic_jpeg";
  IWICImagingFactory    *Fac = NULL;
  IWICStream            *Stream = NULL;
  IWICBitmapDecoder     *Dec = NULL;
  IWICBitmapFrameDecode *Frame = NULL;
  WICPixelFormatGUID     Fmt;
  VPU_COUNT              B, Af;
  uint8_t               *Big = NULL;
  uint8_t               *Pixels = NULL;
  uint32_t               BigBytes = 0u;
  UINT                   W = 0u, H = 0u, Bpp;
  DWORD                  T0, Ms = 0u;
  char                   Why[512];
  char                   Step[300];
  char                   Counts[256];
  char                   FmtText[48];
  int                    HaveB, HaveAf = 0;
  HRESULT                hr;

  Step[0] = '\0';
  FmtText[0] = '\0';
  memset (&Fmt, 0, sizeof (Fmt));
  memset (&B, 0, sizeof (B));
  memset (&Af, 0, sizeof (Af));
  Big = VpjBigImage (&BigBytes, Why, sizeof (Why));
  if (Big == NULL) {
    snprintf (R->WicDelta, sizeof (R->WicDelta), "not run");
    Test (Name, 0, Why);
    return;
  }
  HaveB = MfjCount (A, V, Name, "before the WIC decode", &B);
  if (HaveB < 0) {
    snprintf (R->WicDelta, sizeof (R->WicDelta), "not read");
    free (Big);
    return;
  }
  /* 流由 WIC 工厂建（IWICStream::InitializeFromMemory），解码器按类号建，不经工厂的容器格式查找。 */
  hr = CoCreateInstance (&k_vpjClsidWicFactory, NULL, CLSCTX_INPROC_SERVER, &k_vpjIidWicFactory, (void **)&Fac);
  if (FAILED (hr) || (Fac == NULL)) {
    Fac = NULL;
    snprintf (Step, sizeof (Step), "CoCreateInstance(CLSID_WICImagingFactory) failed (hr=0x%08lX)", (unsigned long)hr);
    goto Judge;
  }
  hr = Fac->lpVtbl->CreateStream (Fac, &Stream);
  if (SUCCEEDED (hr)) {
    hr = Stream->lpVtbl->InitializeFromMemory (Stream, (BYTE *)Big, BigBytes);
  }
  if (FAILED (hr)) {
    snprintf (Step, sizeof (Step), "the WIC memory stream over the %u-byte image could not be built (hr=0x%08lX)",
              (unsigned)BigBytes, (unsigned long)hr);
    goto Judge;
  }
  hr = CoCreateInstance (&k_mfjClsidWicJpegDecoder, NULL, CLSCTX_INPROC_SERVER, &k_mfjIidWicBitmapDecoder,
                         (void **)&Dec);
  if (FAILED (hr) || (Dec == NULL)) {
    Dec = NULL;
    snprintf (Step, sizeof (Step), "CoCreateInstance(CLSID_WICJpegDecoder) failed (hr=0x%08lX)", (unsigned long)hr);
    goto Judge;
  }
  hr = Dec->lpVtbl->Initialize (Dec, (IStream *)Stream, WICDecodeMetadataCacheOnDemand);
  if (SUCCEEDED (hr)) {
    hr = Dec->lpVtbl->GetFrame (Dec, 0u, &Frame);
  }
  if (SUCCEEDED (hr)) {
    hr = Frame->lpVtbl->GetSize (Frame, &W, &H);
  }
  if (SUCCEEDED (hr)) {
    hr = Frame->lpVtbl->GetPixelFormat (Frame, &Fmt);
  }
  if (FAILED (hr)) {
    snprintf (Step, sizeof (Step), "the WIC JPEG decoder could not open the image (initialize, frame, size or pixel "
              "format) (hr=0x%08lX)", (unsigned long)hr);
    goto Judge;
  }
  /* 按帧的原生像素格式取整帧（JPEG 三分量是 24bppBGR，单分量是 8bppGray；其余格式按 4 字节一像素留够行距）。 */
  if (IsEqualGUID (&Fmt, &k_mfjFmt24bppBgr)) {
    Bpp = 3u;
    snprintf (FmtText, sizeof (FmtText), "24bppBGR");
  } else if (IsEqualGUID (&Fmt, &k_vpjFmt8bppGray)) {
    Bpp = 1u;
    snprintf (FmtText, sizeof (FmtText), "8bppGray");
  } else {
    Bpp = 4u;
    MfjGuidText (&Fmt, FmtText, sizeof (FmtText));
  }
  Pixels = (uint8_t *)malloc ((size_t)W * H * Bpp);
  if (Pixels == NULL) {
    snprintf (Step, sizeof (Step), "out of memory for the %ux%u decoded frame", (unsigned)W, (unsigned)H);
    goto Judge;
  }
  T0 = GetTickCount ();
  hr = Frame->lpVtbl->CopyPixels (Frame, NULL, W * Bpp, W * H * Bpp, Pixels);
  Ms = GetTickCount () - T0;
  if (FAILED (hr)) {
    snprintf (Step, sizeof (Step), "IWICBitmapFrameDecode::CopyPixels (%s) failed (hr=0x%08lX)", FmtText,
              (unsigned long)hr);
  }

Judge:
  if (HaveB > 0) {
    MfjWait (A, &B);
    HaveAf = MfjCount (A, V, Name, "after the WIC decode", &Af);
    if (HaveAf < 0) {
      snprintf (R->WicDelta, sizeof (R->WicDelta), "not read");
      goto Done;
    }
  }
  if ((HaveB > 0) && (HaveAf > 0)) {
    MfjCountText (&B, &Af, Counts, sizeof (Counts));
    snprintf (R->WicDelta, sizeof (R->WicDelta), "%u", (unsigned)(Af.Done - B.Done));
  } else {
    snprintf (Counts, sizeof (Counts), "job counters not read (-anyadapter)");
    snprintf (R->WicDelta, sizeof (R->WicDelta), "not read (-anyadapter)");
  }
  if (Step[0] != '\0') {
    Info ("%s: CLSID_WICJpegDecoder on the %u-byte 4096x4096 image: %s; %s", Name, (unsigned)BigBytes, Step, Counts);
  } else {
    Info ("%s: CLSID_WICJpegDecoder %ux%u (%u bytes) pixel format %s, CopyPixels of the whole frame in %u ms; %s", Name,
          (unsigned)W, (unsigned)H, (unsigned)BigBytes, FmtText, (unsigned)Ms, Counts);
  }
  if ((HaveB > 0) && (HaveAf > 0) && (MfjErrorsGrew (&B, &Af) != 0)) {
    snprintf (Why, sizeof (Why), "a rkjpegd job submitted during the WIC decode failed: %s", Counts);
    Test (Name, 0, Why);
  } else if (Step[0] != '\0') {
    Skip (Name, Step);
  } else {
    if ((HaveB > 0) && (HaveAf > 0)) {
      Info ("%s: the WIC JPEG decoder %s rkjpegd (JpgDone delta %u)", Name, (Af.Done != B.Done) ? "used" : "did not use",
            (unsigned)(Af.Done - B.Done));
    }
    Test (Name, 1, NULL);
  }

Done:
  free (Pixels);
  if (Frame != NULL) {
    Frame->lpVtbl->Release (Frame);
  }
  if (Dec != NULL) {
    Dec->lpVtbl->Release (Dec);
  }
  if (Stream != NULL) {
    Stream->lpVtbl->Release (Stream);
  }
  if (Fac != NULL) {
    Fac->lpVtbl->Release (Fac);
  }
  free (Big);
}

/* -d3d11mfjpeg 组的入口（D3D11 组表的签名；ExpectOn 不用：系统组件用不用 rkjpegd 与 -expect-h264 无关）。 */
static void
VpRunD3d11MfJpeg (APP *A, int AnyAdapter, int ExpectOn)
{
  static const char *k_items[3] = { "mf_mjpeg_enum", "mf_mjpeg_d3d11", "wic_jpeg" };
  VP_D3D11    V;
  MFJ_RUN     R;
  const char *Why = NULL;
  HRESULT     hr;
  unsigned    I, Reported = 0u;
  int         ComInit = 0;
  int         MfInit = 0;

  (void)ExpectOn;
  memset (&V, 0, sizeof (V));
  memset (&R, 0, sizeof (R));
  R.Pick = -1;
  R.PickHardware = -1;
  snprintf (R.Friendly, sizeof (R.Friendly), "(none)");
  snprintf (R.MfDelta, sizeof (R.MfDelta), "not run");
  snprintf (R.WicDelta, sizeof (R.WicDelta), "not run");
  V.anyAdapter = AnyAdapter;

  hr = CoInitializeEx (NULL, COINIT_MULTITHREADED);
  if (SUCCEEDED (hr)) {
    ComInit = 1;
  } else if (hr != RPC_E_CHANGED_MODE) {
    char Text[96];

    snprintf (Text, sizeof (Text), "CoInitializeEx failed (hr=0x%08lX)", (unsigned long)hr);
    for (I = 0u; I < 3u; I++) {
      Skip (k_items[I], Text);
    }
    return;
  }
  hr = MFStartup (MF_VERSION, MFSTARTUP_FULL);
  if (FAILED (hr)) {
    char Text[96];

    snprintf (Text, sizeof (Text), "MFStartup failed (hr=0x%08lX)", (unsigned long)hr);
    for (I = 0u; I < 3u; I++) {
      Skip (k_items[I], Text);
    }
    goto Out;
  }
  MfInit = 1;
  if (VpD3d11Open (&V, "-d3d11mfjpeg", &Why) == 0) {
    for (I = 0u; I < 3u; I++) {
      Skip (k_items[I], Why);
    }
    VpD3d11Close (&V);
    goto Out;
  }
  VpKmtOpen (A, &V);
  for (I = 0u; I < VP_JPEG_PROFILES; I++) {
    Reported += (Vpd11HaveProfile (&V, &k_vpJpegProfiles[I].Guid) != 0) ? 1u : 0u;
  }
  Info ("d3d11mfjpeg: this device reports %u of the %u MJPEG/JPEG decoder profiles (MJPEG_VLD_420 is the one a 4:2:0 "
        "MJPEG decoder would open)", Reported, (unsigned)VP_JPEG_PROFILES);

  MfjEnum (&R);
  MfjDecodeItem (A, &V, &R);
  MfjWicItem (A, &V, &R);
  Info ("d3d11mfjpeg: mft=\"%s\" hardware=%s (%u MJPEG decoder MFT(s) enumerated, %u hardware) mf JpgDone delta=%s, "
        "wic JpgDone delta=%s", R.Friendly, (R.PickHardware < 0) ? "-" : ((R.PickHardware != 0) ? "1" : "0"),
        (unsigned)R.Count, R.HardwareCount, R.MfDelta, R.WicDelta);

  for (I = 0u; I < R.Count; I++) {
    R.Acts[I]->lpVtbl->Release (R.Acts[I]);
  }
  CoTaskMemFree (R.Acts);
  VpKmtClose (A, &V);
  VpD3d11Close (&V);
Out:
  if (MfInit != 0) {
    (void)MFShutdown ();
  }
  if (ComInit != 0) {
    CoUninitialize ();
  }
}

#endif /* VDECPROBE_MFJPEG_H */
