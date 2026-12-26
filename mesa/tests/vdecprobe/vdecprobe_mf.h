/*
 * vdecprobe_mf.h：-d3d11mf 组，以及它与 -d3d9mf 共用的 MF 解码流程（MF_API、MfOneSeg、MfCounters）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 这一组只在显式给出 -d3d11mf 时运行，不进缺省组。它复用 vdecprobe_d3d11.h 的适配器与设备选择
 * （VpD3d11Open：带 D3D11_CREATE_DEVICE_VIDEO_SUPPORT），并打开设备的多线程保护
 * （MfProtectDevice：系统解码器在自己的线程里用这个设备）。经 MFCreateDXGIDeviceManager
 * 建 IMFDXGIDeviceManager，把上面的设备 ResetDevice 进去；CoCreateInstance 建系统
 * H.264 解码器（CLSID_CMSH264DecoderMFT，值照 vdecvecgen.c）；SetInputType(H264)、
 * SetOutputType(NV12)；对 k_vdv_segments[1] 的 Main 段与 [2] 的 High 段各喂一次（起始码格式的
 * 整帧样本），取输出：判样本带 IMFDXGIBuffer、纹理属于本设备（IMFDXGIBuffer->GetResource 取纹理后
 * GetDevice 回来的设备指针应与 ResetDevice 进管理器的本设备同）、逐帧 CRC32 与
 * 向量相同；mf_counters 前后各读一次 0xE08 判 Done 增加，计数经本组按所选适配器的 LUID 打开的
 * KMT 设备读（KmtCountersRead），与 dec_counters 同。解码与判定走公共流程，设备一侧经 MF_API 的回调
 * 接入：-d3d11mf 的回调在本文件，-d3d9mf 的在 vdecprobe_d3d9.h。MF 启停与 COM 初始化照 vdecvecgen.c：
 * CoInitializeEx(COINIT_MULTITHREADED) + MFStartup(MF_VERSION, MFSTARTUP_FULL)。
 *
 * SKIP 与 FAIL 的界线（与 -d3d11dec 一致，见 vdecprobe_d3d11.h 的 VpUnbuilt）：
 *   - 不带 -anyadapter、-expect-h264 on（缺省）：设备管理器建不起来、解码器不接受它、类型设不上、
 *     样本交不进去、没有输出、输出读不回来或输出少于向量的帧数，判 FAIL 并写 hr；解出但与向量不符判 FAIL。
 *   - 带 -anyadapter：上述各种记 SKIP（在别的显卡上核对探针本身）。
 *   - -expect-h264 off：开关关着时系统解码器不走本设备，上述各种记 SKIP。
 *   - 系统没有 MF 的 H.264 解码器（CoCreateInstance 失败）：任何情况都记 SKIP。
 *
 * MPEG-2 项（mf_mpeg2 与 d9_mf_mpeg2）见本文件尾段与 vdecprobe_mpeg2es.h：系统的 MPEG-2 解码器
 * （Msmpeg2vdec.dll，解 MPEG-1 与 MPEG-2，支持 D3D9 与 D3D11 的 DXVA）经设备管理器解内置码流，
 * 同一解码器的软件实例（CODECAPI_AVDecVideoAcceleration_MPEG2 = 0）作参照，逐帧比 PSNR，
 * 前后读 0xE08 判 LegDone。这一项与 -expect-h264 无关，开关关着时照常运行。系统先枚举到商店的
 * MPEG-2 视频扩展（msmpeg2vdec_store.dll，只走 D3D11）时，它不接 Direct3D 9 设备管理器：d9_mf_mpeg2 的
 * MFT_MESSAGE_SET_D3D_MANAGER 回 0x80004002（E_NOINTERFACE），记 SKIP，回归按缺前提放过
 * （tools/board/vid-regress.ps1 的 AllowMissing）。
 *
 * 本文件是 vdecprobe.c 的一部分：在 Test/Info/Skip、VP_D3D11、VP_KMT、VpD3d11Open、VpUnbuilt、
 * KmtCountersRead、VpCountersWait、k_vdv_segments 与 initguid.h 之后被包含。
 */
#ifndef VDECPROBE_MF_H
#define VDECPROBE_MF_H

#include <d3d10.h>                /* ID3D10Multithread（设备的多线程保护） */
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mfobjects.h>
#include <mferror.h>
#include <icodecapi.h>            /* ICodecAPI（MPEG-2 软件参照的 CODECAPI 开关） */
#include <oaidl.h>                /* VARIANT（ICodecAPI::SetValue 的值） */

#include "vdecprobe_mpeg2es.h"    /* 内置的 MPEG-2 基本流与逐帧 PSNR（纯函数） */

/* CLSID_CMSH264DecoderMFT（wmcodecdsp.h 声明，值照 vdecvecgen.c 的 k_clsidDecoder） */
static const CLSID k_mfClsidH264Dec = {
  0x62ce7e72u, 0x4c71u, 0x4d20u,
  { 0xb1u, 0x5du, 0x45u, 0x28u, 0x31u, 0xa8u, 0x7du, 0x9du }
};

static HRESULT
MfMakeType(IMFMediaType **Out, const GUID *Subtype, UINT32 W, UINT32 H)
{
  IMFMediaType *t = NULL;
  HRESULT hr = MFCreateMediaType(&t);
  if (FAILED(hr)) return hr;
  (void)t->lpVtbl->SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
  (void)t->lpVtbl->SetGUID(t, &MF_MT_SUBTYPE, Subtype);
  (void)t->lpVtbl->SetUINT32(t, &MF_MT_ALL_SAMPLES_INDEPENDENT, 1u);
  {
    UINT64 v = (((UINT64)W) << 32) | (UINT64)H;
    (void)t->lpVtbl->SetUINT64(t, &MF_MT_FRAME_SIZE, v);
  }
  {
    UINT64 r = (((UINT64)30u) << 32) | 1u;
    (void)t->lpVtbl->SetUINT64(t, &MF_MT_FRAME_RATE, r);
  }
  *Out = t;
  return S_OK;
}

/* 打开设备的多线程保护（ID3D10Multithread::SetMultithreadProtected）。系统解码器在它自己的线程里用这个设备的
   上下文，探针在主线程里用立即上下文读回输出；立即上下文本身不是线程安全的。不打开时两边同时进入上下文：
   电脑上实测，读回输出的 Flush 偶尔不再返回（同一进程先运行过 -d3d11dec 时 30 次里 2 次）。
   交给设备管理器之前调用；重复调用无害。 */
static HRESULT
MfProtectDevice(VP_D3D11 *V)
{
  ID3D10Multithread *mt = NULL;
  HRESULT hr = V->device->lpVtbl->QueryInterface(V->device, &IID_ID3D10Multithread, (void **)&mt);

  if (FAILED(hr) || (mt == NULL)) {
    return FAILED(hr) ? hr : E_NOINTERFACE;
  }
  (void)mt->lpVtbl->SetMultithreadProtected(mt, TRUE);
  mt->lpVtbl->Release(mt);
  return S_OK;
}

/* 从输出样本取 ID3D11Texture2D：先判 IMFDXGIBuffer（QI 成功），再 GetResource 拿纹理；
   *devMismatch = 1 表示纹理 GetDevice 回来的设备指针与本设备不同。调用方 Release 纹理。 */
static ID3D11Texture2D *
MfTextureFromSample(IMFSample *Sample, VP_D3D11 *V, int *hasDxgi, int *devMismatch)
{
  ID3D11Texture2D *tex = NULL;
  IMFMediaBuffer  *mb  = NULL;
  IMFDXGIBuffer   *dxgi = NULL;
  HRESULT hr;

  *hasDxgi = 0;
  *devMismatch = 0;
  if (FAILED(Sample->lpVtbl->GetBufferByIndex(Sample, 0u, &mb)) || mb == NULL) {
    return NULL;
  }
  hr = mb->lpVtbl->QueryInterface(mb, &IID_IMFDXGIBuffer, (void **)&dxgi);
  if (hr != S_OK || dxgi == NULL) {
    mb->lpVtbl->Release(mb);
    return NULL;
  }
  *hasDxgi = 1;
  if (FAILED(dxgi->lpVtbl->GetResource(dxgi, &IID_ID3D11Texture2D, (void **)&tex)) || tex == NULL) {
    dxgi->lpVtbl->Release(dxgi);
    mb->lpVtbl->Release(mb);
    return NULL;
  }
  dxgi->lpVtbl->Release(dxgi);
  mb->lpVtbl->Release(mb);
  {
    ID3D11Device *td = NULL;
    tex->lpVtbl->GetDevice(tex, &td);
    if (td == NULL) {
      *devMismatch = 1;
    } else {
      /* 设备管理器把 ResetDevice 进去的设备原样交回：纹理的 GetDevice 指针应与本设备同。 */
      if (td != V->device) {
        *devMismatch = 1;
      }
      td->lpVtbl->Release(td);
    }
  }
  return tex;
}

/* 拷贝纹理的一个子资源到 staging，映射算 CRC32；返回 CRC。*Fail = 1 表示拷贝/映射不成。
   纹理的 desc.Height 是 MFT 的输出对齐高度（320x240 常给 320x256），UV 从对齐高度行起算，
   与 vdecvecgen 里 CrcSample 用 Bytes/Pitch 反推的 AlignedHeight 同一口径。 */
static uint32_t
MfTextureCrc(VP_D3D11 *V, ID3D11Texture2D *tex, UINT subres, UINT W, UINT H, int *Fail)
{
  ID3D11Texture2D *st = NULL;
  D3D11_TEXTURE2D_DESC d;
  D3D11_MAPPED_SUBRESOURCE mp;
  uint32_t crc = 0xFFFFFFFFu;
  UINT row;
  HRESULT hr;

  *Fail = 1;
  tex->lpVtbl->GetDesc(tex, &d);
  d.BindFlags = 0u; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  d.Usage = D3D11_USAGE_STAGING; d.MiscFlags = 0u;
  d.ArraySize = 1u; d.MipLevels = 1u;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &d, NULL, &st);
  if (FAILED(hr) || st == NULL) return 0u;
  V->context->lpVtbl->CopySubresourceRegion(V->context, (ID3D11Resource *)st, 0u, 0u, 0u, 0u,
                                            (ID3D11Resource *)tex, subres, NULL);
  V->context->lpVtbl->Flush(V->context);
  hr = V->context->lpVtbl->Map(V->context, (ID3D11Resource *)st, 0u, D3D11_MAP_READ, 0u, &mp);
  if (SUCCEEDED(hr)) {
    const uint8_t *P = (const uint8_t *)mp.pData;
    UINT pitch = (UINT)mp.RowPitch;
    UINT alignedH = d.Height;
    if (alignedH < H) alignedH = (H + 15u) & ~15u;
    for (row = 0u; row < H; row++) {
      crc = VpdCrcUpdate(crc, P + (size_t)row * (size_t)pitch, (size_t)W);
    }
    for (row = 0u; row < (H / 2u); row++) {
      crc = VpdCrcUpdate(crc, P + (size_t)(alignedH + row) * (size_t)pitch, (size_t)W);
    }
    crc ^= 0xFFFFFFFFu;
    V->context->lpVtbl->Unmap(V->context, (ID3D11Resource *)st, 0u);
    *Fail = 0;
  }
  st->lpVtbl->Release(st);
  return crc;
}

/* 解码器报 MF_E_TRANSFORM_STREAM_CHANGE 时，用解码器自己给的第一个 NV12 可用类型重设输出类型，
   与 vdecvecgen 的 SetDecoderTypes 回退同法（手工拼的类型可能被解码器改写成带真实对齐/绑定位的版本）。 */
static void
MfReNegotiate(IMFTransform *dec)
{
  UINT i;
  for (i = 0u; i < 16u; i++) {
    IMFMediaType *avail = NULL;
    GUID sub;
    if (FAILED(dec->lpVtbl->GetOutputAvailableType(dec, 0u, i, &avail))) {
      break;
    }
    if (SUCCEEDED(avail->lpVtbl->GetGUID(avail, &MF_MT_SUBTYPE, &sub)) &&
        (IsEqualGUID(&sub, &MFVideoFormat_NV12) != 0)) {
      HRESULT s = dec->lpVtbl->SetOutputType(dec, 0u, avail, 0u);
      avail->lpVtbl->Release(avail);
      if (SUCCEEDED(s)) {
        return;
      }
    } else {
      avail->lpVtbl->Release(avail);
    }
  }
}

/* 喂一个起始码格式的整帧样本；回 ProcessInput（或建样本那一步）的 HRESULT。 */
static HRESULT
MfFeedOne(IMFTransform *dec, const uint8_t *Data, size_t Bytes, LONGLONG Ticks)
{
  IMFSample *s = NULL;
  IMFMediaBuffer *b = NULL;
  BYTE *p = NULL;
  HRESULT hr;

  hr = MFCreateSample(&s);
  if (FAILED(hr)) return hr;
  hr = MFCreateMemoryBuffer((DWORD)Bytes, &b);
  if (FAILED(hr)) { s->lpVtbl->Release(s); return hr; }
  hr = b->lpVtbl->Lock(b, &p, NULL, NULL);
  if (FAILED(hr)) { b->lpVtbl->Release(b); s->lpVtbl->Release(s); return hr; }
  memcpy(p, Data, Bytes);
  (void)b->lpVtbl->Unlock(b);
  (void)b->lpVtbl->SetCurrentLength(b, (DWORD)Bytes);
  (void)s->lpVtbl->AddBuffer(s, b);
  b->lpVtbl->Release(b);
  (void)s->lpVtbl->SetSampleTime(s, Ticks);
  (void)s->lpVtbl->SetSampleDuration(s, 333333);
  hr = dec->lpVtbl->ProcessInput(dec, 0u, s, 0u);
  s->lpVtbl->Release(s);
  return hr;
}

/* ---- 两种设备共用的 MF 解码流程 -------------------------------------------------------------------------------
   -d3d11mf 与 -d3d9mf 走同一条流程：建设备管理器并把本设备交进去，建系统 H.264 解码器，按访问单元喂入，
   取出每帧输出判所属设备与 CRC32，最后判定。两组只在下面 MF_API 的几个回调上不同：设备管理器的种类、
   从输出样本读出一帧的方法、"建不出来"与"内容不符"的判定口径。 */

/* 一帧输出的读数，由 MF_API.Read 填写（进来时已清零）。 */
typedef struct {
  uint32_t Crc;
  int      HasBuffer;     /* 1 = 样本的缓冲带本设备一侧的对象（D3D11 纹理或 D3D9 表面） */
  int      DevMismatch;   /* 1 = 那个对象的设备不是交进管理器的本设备 */
  int      ReadFail;      /* 1 = 对象带着但读不回来，Crc 无效，原因在 ReadWhy */
  char     Detail[96];    /* INFO 行里写的几何读数（子资源号或表面尺寸） */
  char     ReadWhy[400];
} MF_FRAME;

/* 一组的设备一侧。Ctx 原样交给各回调。 */
typedef struct {
  /* 建设备管理器并 ResetDevice 本设备；成功时 *Dm 是管理器（调用方 Release），失败时 *Why 写哪一步 */
  HRESULT   (*Manager) (void *Ctx, IUnknown **Dm, const char **Why);
  /* 从一个输出样本读出一帧，填 F */
  void      (*Read) (void *Ctx, IMFSample *Sample, UINT W, UINT H, MF_FRAME *F);
  /* 建不出来、被拒或帧数不够时的判定 */
  void      (*Unbuilt) (void *Ctx, const char *Name, HRESULT Hr, const char *What);
  /* 解出但 CRC32 与向量不符时的判定；First 写第一处不符的读数 */
  void      (*Mismatch) (void *Ctx, const char *Name, const char *First);
  void       *Ctx;
  int         Foreign;    /* 1 = 别家显卡：输出对象的设备不符也只记 SKIP */
  const char *Buffer;     /* 输出样本应带的接口名，写进判定说明 */
  const char *Tag;        /* INFO 行里"样本带着这个对象"一项的名字 */
} MF_API;

typedef struct {
  IMFTransform *dec;
  IUnknown     *dm;
} MF_STATE;

/* 建设备管理器与解码器，把设备管理器交给解码器。失败：hr 回原因，*Why 指向一行文本。*NoDecoder 置 1 表示
   失败的是 CoCreateInstance：系统里没有 MF 的 H.264 解码器，与本驱动无关，调用方记 SKIP。 */
static HRESULT
MfBuild (const MF_API *Api, MF_STATE *S, const char **Why, int *NoDecoder)
{
  HRESULT hr;

  *NoDecoder = 0;
  hr = Api->Manager (Api->Ctx, &S->dm, Why);
  if (FAILED (hr)) {
    return hr;
  }
  hr = CoCreateInstance (&k_mfClsidH264Dec, NULL, CLSCTX_INPROC_SERVER, &IID_IMFTransform, (void **)&S->dec);
  if (FAILED (hr) || (S->dec == NULL)) {
    S->dec = NULL;
    *NoDecoder = 1;
    *Why = "CoCreateInstance(CLSID_CMSH264DecoderMFT) failed: the system has no Media Foundation H.264 decoder";
    return FAILED (hr) ? hr : E_FAIL;
  }
  /* 解码器不接受设备管理器时不退回软件路径：那样解出来的帧不经本设备 */
  hr = S->dec->lpVtbl->ProcessMessage (S->dec, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)S->dm);
  if (FAILED (hr)) {
    *Why = "MFT_MESSAGE_SET_D3D_MANAGER was rejected by the decoder";
    return hr;
  }
  return S_OK;
}

static void
MfFree (MF_STATE *S)
{
  if (S->dec != NULL) {
    S->dec->lpVtbl->Release (S->dec);
    S->dec = NULL;
  }
  if (S->dm != NULL) {
    S->dm->lpVtbl->Release (S->dm);
    S->dm = NULL;
  }
}

/* 取一帧输出并经 Api->Read 读出；返回 0 = 结束（NEED_MORE_INPUT 或出错）、1 = 已产出一帧。ProcessOutput 报
   STREAM_CHANGE 时用解码器自己给的 NV12 类型重设（MfReNegotiate），最多几轮，避免与解码器反复改类型死循环。 */
static int
MfPullOne (IMFTransform *dec, const MF_API *Api, UINT W, UINT H, MF_FRAME *F)
{
  int attempt;

  memset (F, 0, sizeof (*F));
  for (attempt = 0; attempt < 4; attempt++) {
    MFT_OUTPUT_STREAM_INFO  si;
    MFT_OUTPUT_DATA_BUFFER  odb;
    IMFSample              *Supplied = NULL;
    IMFMediaBuffer         *Sb = NULL;
    DWORD                   Status = 0u;
    HRESULT                 hr;

    hr = dec->lpVtbl->GetOutputStreamInfo (dec, 0u, &si);
    if (FAILED (hr)) {
      return 0;
    }
    memset (&odb, 0, sizeof (odb));
    odb.dwStreamID = 0u;
    if ((si.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0u) {
      if (FAILED (MFCreateSample (&Supplied))) {
        return 0;
      }
      if (FAILED (MFCreateMemoryBuffer (si.cbSize ? si.cbSize : (DWORD)(W * H * 3u / 2u), &Sb))) {
        Supplied->lpVtbl->Release (Supplied);
        return 0;
      }
      (void)Supplied->lpVtbl->AddBuffer (Supplied, Sb);
      Sb->lpVtbl->Release (Sb);
      odb.pSample = Supplied;
    }
    hr = dec->lpVtbl->ProcessOutput (dec, 0u, 1u, &odb, &Status);
    if ((hr == S_OK) && (odb.pSample != NULL)) {
      Api->Read (Api->Ctx, odb.pSample, W, H, F);
    }
    if (Supplied != NULL) {
      Supplied->lpVtbl->Release (Supplied);
    }
    if ((odb.pSample != NULL) && (odb.pSample != Supplied)) {
      odb.pSample->lpVtbl->Release (odb.pSample);
    }
    if (odb.pEvents != NULL) {
      odb.pEvents->lpVtbl->Release (odb.pEvents);
    }
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
      MfReNegotiate (dec);
      continue;
    }
    return ((hr == S_OK) && (odb.pSample != NULL)) ? 1 : 0;
  }
  return 0;
}

/* 一段解下来的读数；判定由 MfJudgeSeg 做，计数一项只用其中的 what 与 got。 */
typedef struct {
  const char *what;           /* 非空 = 某一步建不出来或被拒，hr 是它的返回值 */
  HRESULT     hr;
  uint32_t    got;            /* 取到的输出帧数 */
  int         anyNoBuffer;    /* 有输出样本不带本设备一侧的对象 */
  int         anyDevMismatch; /* 有输出对象不属于交进管理器的本设备 */
  int         firstReadFail;  /* 第一个读不回来的帧（显示序）；-1 = 没有。原因在 readWhy */
  char        readWhy[400];
  int         firstMismatch;  /* 第一个 CRC32 不符的帧（显示序）；-1 = 没有 */
  uint32_t    mismatchGot;    /* 该帧读到的 CRC32 与期望值 */
  uint32_t    mismatchWant;
} MF_RUN;

/* 取当前所有可取的输出帧，读数记进 R。输出按显示顺序到达（Main/High 无 B 帧，显示顺序即解码顺序，
   与 k_vdv_segments[].Frames 同序）。 */
static void
MfPullRecord (IMFTransform *dec, const MF_API *Api, const VDV_SEGMENT *Seg, const char *Name, MF_RUN *R)
{
  for (;;) {
    MF_FRAME F;

    if (MfPullOne (dec, Api, (UINT)Seg->Width, (UINT)Seg->Height, &F) == 0) {
      break;
    }
    if (F.HasBuffer == 0) {
      R->anyNoBuffer = 1;
    }
    if (F.DevMismatch != 0) {
      R->anyDevMismatch = 1;
    }
    if ((F.ReadFail != 0) && (R->firstReadFail < 0)) {
      R->firstReadFail = (int)R->got;
      snprintf (R->readWhy, sizeof (R->readWhy), "%s", F.ReadWhy);
    }
    if ((R->got < Seg->FrameCount) && ((F.ReadFail != 0) || (F.HasBuffer == 0))) {
      Info ("%s: frame %u (display) not read back %s=%d own-device=%d", Name, (unsigned)R->got, Api->Tag,
            F.HasBuffer, (F.DevMismatch == 0) ? 1 : 0);
    } else if (R->got < Seg->FrameCount) {
      uint32_t Want = Seg->Frames[R->got].Crc32;

      Info ("%s: frame %u (display) got=0x%08x want=0x%08x %s %s=%d own-device=%d", Name, (unsigned)R->got,
            (unsigned)F.Crc, (unsigned)Want, F.Detail, Api->Tag, F.HasBuffer, (F.DevMismatch == 0) ? 1 : 0);
      if ((F.Crc != Want) && (R->firstMismatch < 0)) {
        R->firstMismatch = (int)R->got;
        R->mismatchGot = F.Crc;
        R->mismatchWant = Want;
      }
    }
    R->got++;
  }
}

/* 解一段，读数记进 R，不打 TEST 行。按解码顺序把整段起始码码流切成每个图像一个访问单元（第一个 AU 含
   SPS/PPS/SEI/AUD 等参数集，靠 first_mb_in_slice==0 定界，与 vdecvecgen 的 FeedDecoder 同一判据），逐 AU
   作为一个起始码格式样本喂入（整帧喂入），每喂一个取当前输出，最后 DRAIN 取尽。Name 只用于 INFO 行的前缀。 */
static void
MfRunSeg (const MF_API *Api, MF_STATE *S, const VDV_SEGMENT *Seg, const char *Name, MF_RUN *R)
{
  IMFMediaType *In = NULL;
  IMFMediaType *Out = NULL;
  uint8_t      *Rbsp = NULL;
  size_t        Pos = 0u;
  size_t        AuStart = 0u;
  int           AuHasSlice = 0;
  long          AuIndex = 0;
  VPH_NAL       Nal;

  memset (R, 0, sizeof (*R));
  R->firstReadFail = -1;
  R->firstMismatch = -1;

  R->hr = MfMakeType (&In, &MFVideoFormat_H264, (UINT32)Seg->Width, (UINT32)Seg->Height);
  if (FAILED (R->hr)) {
    R->what = "the H.264 input media type could not be built";
    return;
  }
  R->hr = S->dec->lpVtbl->SetInputType (S->dec, 0u, In, 0u);
  In->lpVtbl->Release (In);
  if (FAILED (R->hr)) {
    R->what = "SetInputType(H264) was rejected by the decoder";
    return;
  }
  R->hr = MfMakeType (&Out, &MFVideoFormat_NV12, (UINT32)Seg->Width, (UINT32)Seg->Height);
  if (FAILED (R->hr)) {
    R->what = "the NV12 output media type could not be built";
    return;
  }
  R->hr = S->dec->lpVtbl->SetOutputType (S->dec, 0u, Out, 0u);
  Out->lpVtbl->Release (Out);
  if (FAILED (R->hr)) {
    R->what = "SetOutputType(NV12) was rejected by the decoder";
    return;
  }
  /* 这两条只能在输入输出类型设好之后发：没设类型前发，本机会让 ProcessOutput 之外的路径访问违例。 */
  (void)S->dec->lpVtbl->ProcessMessage (S->dec, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);
  (void)S->dec->lpVtbl->ProcessMessage (S->dec, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
  Rbsp = (uint8_t *)malloc (Seg->Bytes != 0u ? Seg->Bytes : 1u);
  if (Rbsp == NULL) {
    R->hr = E_OUTOFMEMORY;
    R->what = "the slice-header scratch buffer could not be allocated";
    return;
  }
  while (VphNextNal (Seg->Data, Seg->Bytes, &Pos, &Nal)) {
    uint32_t Type = (uint32_t)(Seg->Data[Nal.Header] & 0x1Fu);

    if ((Type == 1u) || (Type == 5u)) {
      size_t   PayloadBytes = (Nal.End > Nal.Payload) ? (Nal.End - Nal.Payload) : 0u;
      size_t   RbspBytes = 0u;
      uint32_t FirstMb = 0u;
      VPH_BITS Bits;

      if (VphUnescape (Seg->Data + Nal.Payload, PayloadBytes, Rbsp, Seg->Bytes, &RbspBytes) == VPH_OK) {
        VphBitsInit (&Bits, Rbsp, RbspBytes);
        FirstMb = VphReadUe (&Bits);
      }
      if ((AuHasSlice != 0) && (FirstMb == 0u)) {
        size_t Len = Nal.StartCode - AuStart;

        if (Len > 0u) {
          R->hr = MfFeedOne (S->dec, Seg->Data + AuStart, Len, (LONGLONG)AuIndex * 333333);
          if (FAILED (R->hr)) {
            Info ("%s: ProcessInput of access unit %ld (%u byte(s)) hr=0x%08lx", Name, AuIndex, (unsigned)Len,
                  (unsigned long)R->hr);
            R->what = "ProcessInput of an access-unit sample failed";
            free (Rbsp);
            return;
          }
        }
        AuIndex++;
        MfPullRecord (S->dec, Api, Seg, Name, R);
        AuStart = Nal.StartCode;
      }
      AuHasSlice = 1;
    }
  }
  /* 最后一个 AU：从当前 AuStart 到码流末尾（末尾的填充零字节由解码器忽略）。 */
  if ((AuHasSlice != 0) && (Seg->Bytes > AuStart)) {
    R->hr = MfFeedOne (S->dec, Seg->Data + AuStart, Seg->Bytes - AuStart, (LONGLONG)AuIndex * 333333);
    if (FAILED (R->hr)) {
      Info ("%s: ProcessInput of the last access unit %ld (%u byte(s)) hr=0x%08lx", Name, AuIndex,
            (unsigned)(Seg->Bytes - AuStart), (unsigned long)R->hr);
      R->what = "ProcessInput of the last access-unit sample failed";
      free (Rbsp);
      return;
    }
  }
  (void)S->dec->lpVtbl->ProcessMessage (S->dec, MFT_MESSAGE_COMMAND_DRAIN, 0u);
  MfPullRecord (S->dec, Api, Seg, Name, R);
  free (Rbsp);
  R->hr = S_OK;
}

/* 一段的判定（main 与 high 两项）。 */
static void
MfJudgeSeg (const MF_API *Api, const char *Name, const VDV_SEGMENT *Seg, const MF_RUN *R)
{
  char Why[480];

  if (R->what != NULL) {
    Api->Unbuilt (Api->Ctx, Name, R->hr, R->what);
    return;
  }
  if (R->anyNoBuffer != 0) {
    /* 样本不带本设备一侧的对象：解码器走了软件路径，帧不在本设备上 */
    snprintf (Why, sizeof (Why), "an output sample did not carry %s (the decoder did not decode on this device)",
              Api->Buffer);
    Api->Unbuilt (Api->Ctx, Name, S_OK, Why);
    return;
  }
  if (R->anyDevMismatch != 0) {
    if (Api->Foreign != 0) {
      Skip (Name, "an output object's device was not the device given to the manager (inconclusive on a foreign GPU)");
    } else {
      Test (Name, 0, "an output object's device was not the device given to the manager");
    }
    return;
  }
  if (R->firstReadFail >= 0) {
    /* 读不回来的帧没有 CRC，不按"内容不符"判 */
    snprintf (Why, sizeof (Why), "frame %d (display): the output could not be read back: %s", R->firstReadFail,
              R->readWhy);
    Api->Unbuilt (Api->Ctx, Name, S_OK, Why);
    return;
  }
  if (R->got < Seg->FrameCount) {
    snprintf (Why, sizeof (Why), "the decoder produced %u of %u output frame(s)", (unsigned)R->got,
              (unsigned)Seg->FrameCount);
    Api->Unbuilt (Api->Ctx, Name, S_OK, Why);
    return;
  }
  if (R->firstMismatch >= 0) {
    snprintf (Why, sizeof (Why), "frame %d (display) crc 0x%08X expected 0x%08X", R->firstMismatch,
              (unsigned)R->mismatchGot, (unsigned)R->mismatchWant);
    Api->Mismatch (Api->Ctx, Name, Why);
    return;
  }
  Test (Name, 1, "");
}

/* 建解码器失败时的判定：系统没有 MF 的 H.264 解码器记 SKIP，其余交 Api->Unbuilt。 */
static void
MfBuildFailed (const MF_API *Api, const char *Name, HRESULT Hr, const char *What, int NoDecoder)
{
  char Why[400];

  if (NoDecoder != 0) {
    snprintf (Why, sizeof (Why), "%s (hr=0x%08lx)", What, (unsigned long)Hr);
    Skip (Name, Why);
  } else {
    Api->Unbuilt (Api->Ctx, Name, Hr, What);
  }
}

/* 建一个解码器实例、解一段、拆掉，并判这一项。每段各用一个实例，避免类型与缓冲状态串到下一段。
   BuiltName 非空时另打建解码器的一行（第一段用）；回 1 = 解码器建成。 */
static int
MfOneSeg (const MF_API *Api, const VDV_SEGMENT *Seg, const char *Name, const char *BuiltName)
{
  MF_STATE    S;
  MF_RUN      R;
  const char *why = NULL;
  int         noDecoder = 0;
  HRESULT     hr;

  memset (&S, 0, sizeof (S));
  hr = MfBuild (Api, &S, &why, &noDecoder);
  if (FAILED (hr)) {
    MfFree (&S);
    MfBuildFailed (Api, (BuiltName != NULL) ? BuiltName : Name, hr, why, noDecoder);
    if (BuiltName != NULL) {
      char Why[96];

      snprintf (Why, sizeof (Why), "%s did not succeed", BuiltName);
      Skip (Name, Why);
    }
    return 0;
  }
  if (BuiltName != NULL) {
    Test (BuiltName, 1, "");
  }
  MfRunSeg (Api, &S, Seg, Name, &R);
  MfFree (&S);
  MfJudgeSeg (Api, Name, Seg, &R);
  return 1;
}

/* 计数一项：再解 Main 一遍，前后各读一次 0xE08（K 是按所选适配器的 LUID 打开的 KMT 设备，见 KmtOpenByLuid），
   判 Done 增加、Fail 与 Timeout 不变。这一遍只取读数，不另打 main 一行。 */
static void
MfCounters (APP *A, const MF_API *Api, const VP_KMT *K, const char *Name)
{
  const VDV_SEGMENT *Seg = &k_vdv_segments[1];
  rkgpu_video_state  Before;
  rkgpu_video_state  After;
  MF_STATE           S;
  MF_RUN             R;
  const char        *why = NULL;
  int                noDecoder = 0;
  uint32_t           DoneDelta;
  char               Why[400];
  HRESULT            hr;

  if (KmtCountersRead (A, K, Api->Foreign, Name, "before the MF submissions", &Before) == 0) {
    return;
  }
  memset (&S, 0, sizeof (S));
  hr = MfBuild (Api, &S, &why, &noDecoder);
  if (FAILED (hr)) {
    MfFree (&S);
    MfBuildFailed (Api, Name, hr, why, noDecoder);
    return;
  }
  MfRunSeg (Api, &S, Seg, Name, &R);
  MfFree (&S);
  if (R.what != NULL) {
    Api->Unbuilt (Api->Ctx, Name, R.hr, R.what);
    return;
  }
  VpCountersWait (A, &Before, (uint32_t)Seg->FrameCount);
  if (KmtCountersRead (A, K, Api->Foreign, Name, "after the MF submissions", &After) == 0) {
    return;
  }
  DoneDelta = After.Done - Before.Done;
  Info ("%s: luid=%s Done %u->%u (delta %u, output frames %u of %u), Fail %u->%u, Timeout %u->%u, Submit %u->%u, "
        "last=0x%08X", Name, LuidStr (A->Luid), (unsigned)Before.Done, (unsigned)After.Done, (unsigned)DoneDelta,
        (unsigned)R.got, (unsigned)Seg->FrameCount, (unsigned)Before.Fail, (unsigned)After.Fail,
        (unsigned)Before.Timeout, (unsigned)After.Timeout, (unsigned)Before.Submit, (unsigned)After.Submit,
        (unsigned)After.Last);
  snprintf (Why, sizeof (Why), "the 0xE08 counters do not match after MF decoding: Done must rise, Fail and Timeout "
            "must stay; Done %u->%u, Fail %u->%u, Timeout %u->%u", (unsigned)Before.Done, (unsigned)After.Done,
            (unsigned)Before.Fail, (unsigned)After.Fail, (unsigned)Before.Timeout, (unsigned)After.Timeout);
  Test (Name, ((DoneDelta > 0u) && (After.Fail == Before.Fail) && (After.Timeout == Before.Timeout)) ? 1 : 0, Why);
}

/* ---- MPEG-2 项（-d3d11mf 的 mf_mpeg2 与 -d3d9mf 的 d9_mf_mpeg2）------------------------------------------------
   系统的 MPEG-2 解码器（Msmpeg2vdec.dll，解 MPEG-1 与 MPEG-2，支持 D3D9 与 D3D11 的 DXVA）经设备管理器
   在本设备上解 vdecprobe_mpeg2es.h 的 10 幅图，同一解码器另建一份软件实例（CODECAPI_AVDecVideoAcceleration_
   MPEG2 = 0）解同一段作参照，两路输出逐帧比 PSNR（亮度、色度分算，下限 40 dB），前后各读一次 0xE08 判
   LegDone 增加不少于帧数、LegFail 不变。SDK 没有 MF 的 MPEG-2 解码器类号（wmcodecdsp.h 只有 DirectShow 的
   CLSID_CMPEG2VidDecoderDS），经 MFTEnumEx 取第一个；没有时写 skip 与 MFTEnumEx 的返回值（开发板上有没有
   这个 DLL 未核实，写 skip 时把结论写进文档）。
   SKIP 与 FAIL 的界线：系统一侧的失败记 SKIP——枚举不到、激活失败（电脑上没有 MPEG-2 解码许可时
   ActivateObject 报 0xC004F011 一类）、解码器拒设备管理器、软件参照建不起来或解不出帧；解码器接受设备
   管理器之后的失败记 FAIL——输出样本不带本设备一侧的对象（解码器走了软件路径）、读不回来、帧数不够、
   PSNR 不达或计数不符（与 mf_main 同一口径）。UMD 日志里的 CreateVideoDecoder GUID 行由人工读，探针
   只写枚举出的 MFT 友好名与是否用了硬件（MF_SA_D3D11_AWARE 与输出样本带的接口）。这一项与 -expect-h264
   无关：开关关着时照常运行。 */

/* 一帧的两个平面（从输出样本按 NV12 抽出，亮度 W*H、色度 W*(H/2) 交错原样拷）。 */
typedef struct {
  uint8_t *Luma;
  uint8_t *Chroma;
  UINT     W;
  UINT     H;
} MF_MPEG2_PLANES;

/* 一帧输出的读数，由 MF_MPEG2_API.ReadPlanes 填写（进来时已清零）。 */
typedef struct {
  int             HasBuffer;     /* 硬件侧：样本的缓冲带本设备一侧的对象（软件实例不用设备，恒 0） */
  int             DevMismatch;   /* 那个对象的设备不是交进管理器的本设备 */
  int             ReadFail;      /* 带着但读不回来，平面无效；原因在 ReadWhy */
  MF_MPEG2_PLANES Planes;
  char            Detail[96];    /* INFO 行里的几何读数 */
  char            ReadWhy[400];
} MF_MPEG2_FRAME;

/* 一次解码的全部读数；判定在本文件尾段的 MfMpeg2Item。 */
typedef struct {
  uint32_t       got;            /* 取到的输出帧数（比 VPD_MPEG2_PICTURES 多的也计数，但平面不存） */
  int            anyNoBuffer;    /* 硬件侧：有输出样本不带本设备一侧的对象 */
  int            anyDevMismatch; /* 有输出对象不属于交进管理器的本设备 */
  int            firstReadFail;  /* 第一个读不回来的帧号；-1 = 没有。原因在 readWhy */
  char           readWhy[400];
  MF_MPEG2_FRAME Frame[VPD_MPEG2_PICTURES];
} MF_MPEG2_RUN;

/* MPEG-2 项的设备一侧，两接口各填一份（D3D11 的在本文件尾段，D3D9 的在 vdecprobe_d3d9.h）。 */
typedef struct {
  /* 建设备管理器并 ResetDevice 本设备（与 H.264 各项共用同一个回调）；失败时 *Why 写哪一步 */
  HRESULT   (*Manager)   (void *Ctx, IUnknown **Dm, const char **Why);
  /* 从一个输出样本读出两个平面；Stride 是软件实例 contiguous 视图的行距，纹理与表面路径不用它 */
  void      (*ReadPlanes)(void *Ctx, IMFSample *Sample, UINT W, UINT H, UINT Stride, MF_MPEG2_FRAME *F);
  /* 设备一侧建不出来或被拒时的判定（外接口按 -anyadapter 记 SKIP） */
  void      (*Unbuilt)   (void *Ctx, const char *Name, HRESULT Hr, const char *What);
  void       *Ctx;
  int        Foreign;     /* 1 = 别家显卡（-anyadapter）：0xE08 读不到时本项只记 SKIP */
  const char *Buffer;     /* 硬件侧输出样本应带的接口名，写进判定与 INFO */
} MF_MPEG2_API;

static void
MfMpeg2PlanesFree (MF_MPEG2_PLANES *P)
{
  free (P->Luma);
  free (P->Chroma);
  memset (P, 0, sizeof (*P));
}

static void
MfMpeg2RunFree (MF_MPEG2_RUN *R)
{
  uint32_t i;

  for (i = 0; i < (uint32_t)VPD_MPEG2_PICTURES; i++) {
    MfMpeg2PlanesFree (&R->Frame[i].Planes);
  }
}

/* 解码器当前输出类型的帧大小（STREAM_CHANGE 重设之后是解码器自己给的值）；取不到回 0。 */
static int
MfMpeg2OutSize (IMFTransform *Dec, UINT *W, UINT *H)
{
  IMFMediaType *t = NULL;
  UINT64 fs = 0u;
  int ok = 0;

  *W = 0u;
  *H = 0u;
  if (FAILED (Dec->lpVtbl->GetOutputCurrentType (Dec, 0u, &t)) || (t == NULL)) {
    return 0;
  }
  if (SUCCEEDED (t->lpVtbl->GetUINT64 (t, &MF_MT_FRAME_SIZE, &fs))) {
    *W = (UINT)(fs >> 32);
    *H = (UINT)(fs & 0xFFFFFFFFu);
    ok = 1;
  }
  t->lpVtbl->Release (t);
  return ok;
}

/* 解码器当前输出类型的 contiguous 行距（MF_MT_DEFAULT_STRIDE，"a contiguous representation" 的行距，
   见 mfapi.h 的属性说明）；没有该属性时按 W。软件实例的系统内存样本按它抽平面。 */
static UINT
MfMpeg2Stride (IMFTransform *Dec, UINT W)
{
  IMFMediaType *t = NULL;
  UINT32 v = 0u;

  if (FAILED (Dec->lpVtbl->GetOutputCurrentType (Dec, 0u, &t)) || (t == NULL)) {
    return W;
  }
  if (FAILED (t->lpVtbl->GetUINT32 (t, &MF_MT_DEFAULT_STRIDE, &v)) || (v == 0u) || ((int32_t)v <= 0)) {
    v = W;
  }
  t->lpVtbl->Release (t);
  return (UINT)v;
}

/* 建一个 MPEG-2 解码器实例的三个步骤，失败都是系统一侧（激活、软件开关）或 MFT 一侧（拒设备管理器），
   调用方记 SKIP；设备管理器建不起来才是本驱动一侧（MfMpeg2Item 交 Unbuilt）。
   IID_ICodecAPI 按值写（strmiids.lib 不在本程序的链接表里，写法照 vdecprobe_d3d9.h 的 k_vpd9IidSurface9）。 */
static const GUID kMfIidCodecApi = { 0x901db4c7u, 0x31ceu, 0x41a2u,
  { 0x85u, 0xdcu, 0x8fu, 0xa0u, 0xbfu, 0x41u, 0xb8u, 0xdau } };

/* CODECAPI_AVDecVideoAcceleration_MPEG2 的值照 SDK 的 codecapi.h（C 模式下该头的宏依赖 ks.h 一套
   DEFINE_GUIDEX 宏，与探针的包含序不合，按值写）。值的类型是 UINT32（codecapi.h 的
   "AVDecVideoAcceleration_MPEG2 (UINT32)"），ICodecAPI::SetValue 交 VT_UI4，0 是关、1 是开；交 VT_BOOL 时
   解码器回 E_INVALIDARG（有 MPEG-2 许可的 Windows 11 专业版 26300 上实测 0x80070057）。写法照
   vdecvecgen.c 的 ApiSetU32。 */
static const GUID kMfMpeg2CodecAccel = { 0xf7db8a2eu, 0x4f48u, 0x4ee8u,
  { 0xaeu, 0x31u, 0x8bu, 0x6eu, 0xbeu, 0x55u, 0x8au, 0xe2u } };

/* 激活一份实例并马上 DetachObject：同一激活对象第二次 ActivateObject 回的是第一次建的同一个实例，直到
   ShutdownObject 或 DetachObject 为止 [参考: ext-src/ms-sdk-api-mf/sdk-api-src/content/mfobjects/
   nf-mfobjects-imfactivate-activateobject.md 的 Remarks]。不脱开时软件参照（MfMpeg2Item 的第二次激活）拿到的
   就是已经收了设备管理器、解过一遍的硬件实例，比的是硬件对硬件。脱开后实例只由调用方持有，Release 即销毁
   （同步 MFT 不要求 Shutdown）。DetachObject 失败只写一行 INFO：调用方另按两次的指针是否相同判。 */
static HRESULT
MfMpeg2ActivateDec (IMFActivate *Act, IMFTransform **Dec, const char **Why)
{
  IMFTransform *dec = NULL;
  HRESULT hr;

  *Dec = NULL;
  hr = Act->lpVtbl->ActivateObject (Act, &IID_IMFTransform, (void **)&dec);
  if (FAILED (hr) || (dec == NULL)) {
    *Why = "ActivateObject of the MPEG-2 decoder MFT failed (the machine has no MPEG-2 decode license, or the "
           "decoder cannot be created)";
    return FAILED (hr) ? hr : E_FAIL;
  }
  hr = Act->lpVtbl->DetachObject (Act);
  if (FAILED (hr)) {
    Info ("mpeg2: IMFActivate::DetachObject failed hr=0x%08lx (a second ActivateObject returns the same instance)",
          (unsigned long)hr);
  }
  *Dec = dec;
  return S_OK;
}

static HRESULT
MfMpeg2SetManager (IMFTransform *Dec, IUnknown *Dm, const char **Why)
{
  /* 解码器不接受设备管理器时不退回软件路径：那样解出来的帧不在本设备上（与 H.264 各项同一口径）。 */
  HRESULT hr = Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)Dm);

  if (FAILED (hr)) {
    *Why = "MFT_MESSAGE_SET_D3D_MANAGER was rejected by the MPEG-2 decoder MFT (it may not support DXVA on this "
           "machine)";
  }
  return hr;
}

static HRESULT
MfMpeg2ForceSoftware (IMFTransform *Dec, const char **Why)
{
  ICodecAPI *codec = NULL;
  VARIANT v;
  HRESULT hr;

  if (FAILED (Dec->lpVtbl->QueryInterface (Dec, &kMfIidCodecApi, (void **)&codec)) || (codec == NULL)) {
    *Why = "the MPEG-2 decoder MFT does not expose ICodecAPI; the software reference cannot be forced";
    return E_NOINTERFACE;
  }
  memset (&v, 0, sizeof (v));
  v.vt = VT_UI4;
  v.ulVal = 0u;
  hr = codec->lpVtbl->SetValue (codec, &kMfMpeg2CodecAccel, &v);
  codec->lpVtbl->Release (codec);
  if (FAILED (hr)) {
    *Why = "CODECAPI_AVDecVideoAcceleration_MPEG2 = 0 was rejected; the reference decode may not be software";
  }
  return hr;
}

/* 取当前所有可取的输出并读出，记进 R。W/H 按解码器输出类型的当前值走（STREAM_CHANGE 之后是解码器给的
   真实帧大小，MfReNegotiate 重设），每帧按它自己的大小抽平面。STREAM_CHANGE 的重设次数有上限（与
   MfPullOne 同，避免与解码器反复改类型死循环）。 */
static void
MfMpeg2Collect (IMFTransform *Dec, const MF_MPEG2_API *Api, const char *Name, const char *Side,
                UINT *W, UINT *H, MF_MPEG2_RUN *R)
{
  int sc = 0;   /* STREAM_CHANGE 的次数，重设超过 16 次按出不了帧结束 */

  for (;;) {
    MFT_OUTPUT_STREAM_INFO  si;
    MFT_OUTPUT_DATA_BUFFER  odb;
    IMFSample              *Supplied = NULL;
    IMFMediaBuffer         *Sb = NULL;
    MF_MPEG2_FRAME          F;
    UINT                    Stride = 0u;
    DWORD                   Status = 0u;
    HRESULT                 hr;

    hr = Dec->lpVtbl->GetOutputStreamInfo (Dec, 0u, &si);
    if (FAILED (hr)) {
      return;
    }
    memset (&odb, 0, sizeof (odb));
    odb.dwStreamID = 0u;
    if ((si.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0u) {
      if (FAILED (MFCreateSample (&Supplied))) {
        return;
      }
      if (FAILED (MFCreateMemoryBuffer (si.cbSize ? si.cbSize : (DWORD)(*W * *H * 3u / 2u), &Sb))) {
        Supplied->lpVtbl->Release (Supplied);
        return;
      }
      (void)Supplied->lpVtbl->AddBuffer (Supplied, Sb);
      Sb->lpVtbl->Release (Sb);
      odb.pSample = Supplied;
    }
    hr = Dec->lpVtbl->ProcessOutput (Dec, 0u, 1u, &odb, &Status);
    memset (&F, 0, sizeof (F));
    if ((hr == S_OK) && (odb.pSample != NULL)) {
      (void)MfMpeg2OutSize (Dec, W, H);
      Stride = MfMpeg2Stride (Dec, *W);
      Api->ReadPlanes (Api->Ctx, odb.pSample, *W, *H, Stride, &F);
      if (R->got < (uint32_t)VPD_MPEG2_PICTURES) {
        R->Frame[R->got] = F;
        if (Api->Foreign == 0) {
          Info ("%s: %s frame %u (display) %s=%d own-device=%d %s", Name, Side, (unsigned)R->got, Api->Buffer,
                F.HasBuffer, (F.DevMismatch == 0) ? 1 : 0, F.Detail);
        }
      } else {
        MfMpeg2PlanesFree (&F.Planes);
      }
      if (F.HasBuffer == 0) {
        R->anyNoBuffer = 1;
      }
      if (F.DevMismatch != 0) {
        R->anyDevMismatch = 1;
      }
      if ((F.ReadFail != 0) && (R->firstReadFail < 0)) {
        R->firstReadFail = (int)R->got;
        snprintf (R->readWhy, sizeof (R->readWhy), "%s", F.ReadWhy);
      }
      R->got++;
    }
    if (Supplied != NULL) {
      Supplied->lpVtbl->Release (Supplied);
    }
    if ((odb.pSample != NULL) && (odb.pSample != Supplied)) {
      odb.pSample->lpVtbl->Release (odb.pSample);
    }
    if (odb.pEvents != NULL) {
      odb.pEvents->lpVtbl->Release (odb.pEvents);
    }
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
      MfReNegotiate (Dec);
      if (++sc > 16) {
        return;
      }
      continue;
    }
    if ((hr == S_OK) && (odb.pSample != NULL)) {
      continue;
    }
    return;
  }
}

/* 解一段（vdecprobe_mpeg2es.h 的 10 个样本，第 0 个含序列头），读数记进 R，不打判定行；每帧一行 INFO
  （Side 是 hw / sw）。回 0 = 类型被拒或喂入失败（WhyBuf 写哪一步与 hr），1 = 解码走完。 */
static int
MfMpeg2RunSeg (IMFTransform *Dec, const MF_MPEG2_API *Api, const char *Name, const char *Side,
               UINT *W, UINT *H, MF_MPEG2_RUN *R, char *WhyBuf, size_t WhyCap)
{
  IMFMediaType *In = NULL;
  IMFMediaType *Out = NULL;
  HRESULT hr;
  uint32_t i;

  memset (R, 0, sizeof (*R));
  R->firstReadFail = -1;
  hr = MfMakeType (&In, &MFVideoFormat_MPEG2, (UINT32)VPD_MPEG2_WIDTH, (UINT32)VPD_MPEG2_HEIGHT);
  if (FAILED (hr)) {
    snprintf (WhyBuf, WhyCap, "the MPEG-2 input media type could not be built (hr=0x%08lx)", (unsigned long)hr);
    return 0;
  }
  hr = Dec->lpVtbl->SetInputType (Dec, 0u, In, 0u);
  In->lpVtbl->Release (In);
  if (FAILED (hr)) {
    snprintf (WhyBuf, WhyCap, "SetInputType(MPEG2) was rejected by the decoder (hr=0x%08lx)", (unsigned long)hr);
    return 0;
  }
  hr = MfMakeType (&Out, &MFVideoFormat_NV12, (UINT32)VPD_MPEG2_WIDTH, (UINT32)VPD_MPEG2_HEIGHT);
  if (FAILED (hr)) {
    snprintf (WhyBuf, WhyCap, "the NV12 output media type could not be built (hr=0x%08lx)", (unsigned long)hr);
    return 0;
  }
  hr = Dec->lpVtbl->SetOutputType (Dec, 0u, Out, 0u);
  Out->lpVtbl->Release (Out);
  if (FAILED (hr)) {
    snprintf (WhyBuf, WhyCap, "SetOutputType(NV12) was rejected by the decoder (hr=0x%08lx)", (unsigned long)hr);
    return 0;
  }
  /* 这两条只能在输入输出类型设好之后发（与 H.264 各项同）。 */
  (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);
  (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
  for (i = 0; i < (uint32_t)VPD_MPEG2_PICTURES; i++) {
    const uint8_t *Data = k_mpeg2Es + k_mpeg2EsPic[i];
    size_t Bytes = (size_t)(k_mpeg2EsPic[i + 1] - k_mpeg2EsPic[i]);

    hr = MfFeedOne (Dec, Data, Bytes, (LONGLONG)i * 333333);
    if (FAILED (hr)) {
      snprintf (WhyBuf, WhyCap, "ProcessInput of picture %u (%u byte(s)) failed (hr=0x%08lx)", (unsigned)i,
                (unsigned)Bytes, (unsigned long)hr);
      return 0;
    }
    MfMpeg2Collect (Dec, Api, Name, Side, W, H, R);
  }
  (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_COMMAND_DRAIN, 0u);
  MfMpeg2Collect (Dec, Api, Name, Side, W, H, R);
  return 1;
}

/* 等 VDPU121 的作业计数落定：LegDone 比 Before 多出 Want 个，或 LegFail、LegTimeout 动了，或到 -Timeout
   的上限（VpCountersWait 同法，等的是旧格式的 LegDone：MPEG-2 走 VDPU121，vdec0 的 Done 不动）。
   这里只等，不判；视频状态读不到时立即返回。 */
static void
MfMpeg2CountersWait (APP *A, const rkgpu_video_state *Before, uint32_t Want)
{
  DWORD T0 = GetTickCount ();

  for (;;) {
    rkgpu_video_state Now;

    if (VideoState (A, &Now, NULL, NULL) == 0) {
      return;
    }
    if (((uint32_t)(Now.LegDone - Before->LegDone) >= Want) || (Now.LegFail != Before->LegFail) ||
        (Now.LegTimeout != Before->LegTimeout)) {
      return;
    }
    if ((GetTickCount () - T0) >= A->TimeoutMs) {
      return;
    }
    Sleep (VP_POLL_MS);
  }
}

/* 软件实例的系统内存样本：IMFMediaBuffer::Lock 的压平视图（2D 缓冲 Lock 时由 MF 压平，普通缓冲本就
   紧排），行距按输出类型的 MF_MT_DEFAULT_STRIDE（"a contiguous representation" 的行距，见 mfapi.h 的
   属性说明），色度从 Stride*H 起。软件实例不用设备管理器，样本不带设备一侧的对象，HasBuffer 恒 0。 */
static void
MfMpeg2ReadSystem (void *Ctx, IMFSample *Sample, UINT W, UINT H, UINT Stride, MF_MPEG2_FRAME *F)
{
  IMFMediaBuffer *Mb = NULL;
  BYTE *p = NULL;
  DWORD len = 0u;
  UINT row;
  HRESULT hr;

  (void)Ctx;
  if (FAILED (Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Mb)) || (Mb == NULL)) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the software sample has no buffer");
    return;
  }
  hr = Mb->lpVtbl->Lock (Mb, &p, NULL, &len);
  if (FAILED (hr) || (p == NULL)) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "IMFMediaBuffer::Lock on the software sample failed (hr=0x%08lx)",
              (unsigned long)hr);
    Mb->lpVtbl->Release (Mb);
    return;
  }
  F->Planes.Luma = (uint8_t *)malloc ((size_t)W * H);
  F->Planes.Chroma = (uint8_t *)malloc ((size_t)W * (H / 2u));
  F->Planes.W = W;
  F->Planes.H = H;
  if ((F->Planes.Luma == NULL) || (F->Planes.Chroma == NULL)) {
    MfMpeg2PlanesFree (&F->Planes);
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the %ux%u NV12 frame does not fit in memory", (unsigned)W,
              (unsigned)H);
  } else if (((size_t)Stride * H * 3u / 2u) > (size_t)len) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the software sample holds %lu byte(s), less than the %ux%u NV12 "
              "frame at stride %u", (unsigned long)len, (unsigned)W, (unsigned)H, (unsigned)Stride);
  } else {
    for (row = 0u; row < H; row++) {
      memcpy (F->Planes.Luma + ((size_t)row * W), p + ((size_t)row * Stride), W);
    }
    for (row = 0u; row < (H / 2u); row++) {
      memcpy (F->Planes.Chroma + ((size_t)row * W), p + (((size_t)H + row) * Stride), W);
    }
    snprintf (F->Detail, sizeof (F->Detail), "flat stride=%u len=%lu", (unsigned)Stride, (unsigned long)len);
  }
  (void)Mb->lpVtbl->Unlock (Mb);
  Mb->lpVtbl->Release (Mb);
}

/* MPEG-2 项本体。Api 的回调由两接口各填一份（硬件实例用）；软件实例用本文件的 MfMpeg2ReadSystem。
   计数经 K 读（两接口各自按所选适配器的 LUID 打开的 KMT 设备）。 */
static void
MfMpeg2Item (const MF_MPEG2_API *Api, APP *A, const VP_KMT *K, const char *Name)
{
  MFT_REGISTER_TYPE_INFO In;
  MFT_REGISTER_TYPE_INFO Out;
  IMFActivate **Acts = NULL;
  UINT32 Count = 0u;
  rkgpu_video_state Before;
  rkgpu_video_state After;
  IUnknown *Dm = NULL;
  IMFTransform *Hdec = NULL;
  IMFTransform *Sdec = NULL;
  MF_MPEG2_RUN Hrun;
  MF_MPEG2_RUN Srun;
  const char *mgrWhy = NULL;
  const char *decWhy = NULL;
  UINT Hw = (UINT)VPD_MPEG2_WIDTH;
  UINT Hh = (UINT)VPD_MPEG2_HEIGHT;
  UINT Sw = (UINT)VPD_MPEG2_WIDTH;
  UINT Sh = (UINT)VPD_MPEG2_HEIGHT;
  UINT32 Aware = 0u;
  int haveAware = 0;
  int haveFriendly = 0;
  char Friendly[128] = "";
  char Why[560];
  char Fail[480];
  char RefWhy[560];
  HRESULT hr;
  uint32_t i;
  uint32_t legDoneDelta;
  int anyBad = 0;
  int failFrame = -1;
  int failPlane = 0;            /* 0 = 亮度，1 = 色度 */
  double failPsnr = 0.0;
  double psnrMin = 1e6;

  memset (&Hrun, 0, sizeof (Hrun));
  memset (&Srun, 0, sizeof (Srun));
  Fail[0] = '\0';

  /* 枚举：MFTEnumEx 取 MPEG2 -> NV12 的第一个解码 MFT。 */
  memset (&In, 0, sizeof (In));
  In.guidMajorType = MFMediaType_Video;
  In.guidSubtype = MFVideoFormat_MPEG2;
  memset (&Out, 0, sizeof (Out));
  Out.guidMajorType = MFMediaType_Video;
  Out.guidSubtype = MFVideoFormat_NV12;
  hr = MFTEnumEx (MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER,
                  &In, &Out, &Acts, &Count);
  if (FAILED (hr) || (Acts == NULL) || (Count == 0u)) {
    snprintf (Why, sizeof (Why), "no MPEG-2 decoder MFT: MFTEnumEx hr=0x%08lx count=%lu",
              (unsigned long)hr, (unsigned long)Count);
    Skip (Name, Why);
    if (Acts != NULL) {
      CoTaskMemFree (Acts);
    }
    return;
  }
  /* 枚举出的 MFT 友好名与 MF_SA_D3D11_AWARE（判定行写这两个事实；UMD 日志的 GUID 行由人工读）。 */
  {
    LPWSTR NameW = NULL;
    UINT32 NameLen = 0u;

    if (SUCCEEDED (Acts[0]->lpVtbl->GetAllocatedString (Acts[0], &MFT_FRIENDLY_NAME_Attribute, &NameW,
                                                        &NameLen)) && (NameW != NULL)) {
      WideCharToMultiByte (CP_ACP, 0, NameW, -1, Friendly, sizeof (Friendly), NULL, NULL);
      CoTaskMemFree (NameW);
      haveFriendly = 1;
    }
    if (SUCCEEDED (Acts[0]->lpVtbl->GetUINT32 (Acts[0], &MF_SA_D3D11_AWARE, &Aware))) {
      haveAware = 1;
    }
  }
  /* 硬件实例先激活（系统一侧，失败记 SKIP），再建设备管理器（本驱动一侧，失败交 Unbuilt），再交管理器
     （MFT 一侧，拒绝记 SKIP——MFT 在这台机器上可能根本不支持 DXVA）。顺序把系统一侧的失败放在计数
     读数之前：电脑上没有 MPEG-2 解码许可时这一项在激活处写 SKIP，0xE08 还没读。 */
  hr = MfMpeg2ActivateDec (Acts[0], &Hdec, &decWhy);
  if (FAILED (hr)) {
    snprintf (Why, sizeof (Why), "%s (hr=0x%08lx)", decWhy, (unsigned long)hr);
    Skip (Name, Why);
    goto Done;
  }
  hr = Api->Manager (Api->Ctx, &Dm, &mgrWhy);
  if (FAILED (hr)) {
    Api->Unbuilt (Api->Ctx, Name, hr, mgrWhy);
    goto Done;
  }
  hr = MfMpeg2SetManager (Hdec, Dm, &decWhy);
  if (FAILED (hr)) {
    snprintf (Why, sizeof (Why), "%s (hr=0x%08lx)", decWhy, (unsigned long)hr);
    Skip (Name, Why);
    goto Done;
  }
  /* 计数在此之前读一次：读不到（含 -anyadapter 的别家显卡）这一项到此为止，行已由 KmtCountersRead 打出。 */
  if (KmtCountersRead (A, K, Api->Foreign, Name, "before the MPEG-2 submissions", &Before) == 0) {
    goto Done;
  }
  if (MfMpeg2RunSeg (Hdec, Api, Name, "hw", &Hw, &Hh, &Hrun, Why, sizeof (Why)) == 0) {
    Api->Unbuilt (Api->Ctx, Name, S_OK, Why);
    goto Done;
  }
  /* 软件参照：同一激活再建一份实例（MfMpeg2ActivateDec 已把上一份脱开），系统内存读法。参照一侧建不起来或
     解不出是系统一侧，记 SKIP；回来的仍是硬件实例（DetachObject 没有生效）时比的是硬件对硬件，同样记 SKIP。 */
  hr = MfMpeg2ActivateDec (Acts[0], &Sdec, &decWhy);
  if (FAILED (hr)) {
    snprintf (Why, sizeof (Why), "%s (hr=0x%08lx)", decWhy, (unsigned long)hr);
    Skip (Name, Why);
    goto Done;
  }
  if (Sdec == Hdec) {
    Sdec->lpVtbl->Release (Sdec);
    Sdec = NULL;
    Skip (Name, "the second ActivateObject returned the hardware instance again; the software reference would not be "
          "an independent decoder");
    goto Done;
  }
  hr = MfMpeg2ForceSoftware (Sdec, &decWhy);
  if (FAILED (hr)) {
    snprintf (Why, sizeof (Why), "%s (hr=0x%08lx)", decWhy, (unsigned long)hr);
    Skip (Name, Why);
    goto Done;
  }
  {
    MF_MPEG2_API SwApi;

    memset (&SwApi, 0, sizeof (SwApi));
    SwApi.ReadPlanes = MfMpeg2ReadSystem;
    SwApi.Ctx = NULL;
    SwApi.Foreign = Api->Foreign;
    SwApi.Buffer = "system memory";
    if (MfMpeg2RunSeg (Sdec, &SwApi, Name, "sw", &Sw, &Sh, &Srun, RefWhy, sizeof (RefWhy)) == 0) {
      snprintf (Why, sizeof (Why), "the software reference decode did not run: %s", RefWhy);
      Skip (Name, Why);
      goto Done;
    }
  }
  if (Srun.got < (uint32_t)VPD_MPEG2_PICTURES) {
    snprintf (Why, sizeof (Why), "the software reference produced %u of %u output frame(s)", (unsigned)Srun.got,
              (unsigned)VPD_MPEG2_PICTURES);
    Skip (Name, Why);
    goto Done;
  }

  /* 硬件侧的读数检查（与 mf_main 同一口径：样本不带本设备一侧对象、设备不符、读不回、帧数不够都 FAIL）。 */
  if (Hrun.got < (uint32_t)VPD_MPEG2_PICTURES) {
    snprintf (Fail, sizeof (Fail), "the decoder produced %u of %u output frame(s)", (unsigned)Hrun.got,
              (unsigned)VPD_MPEG2_PICTURES);
    anyBad = 1;
  } else {
    for (i = 0; i < (uint32_t)VPD_MPEG2_PICTURES; i++) {
      if (Hrun.Frame[i].HasBuffer == 0) {
        snprintf (Fail, sizeof (Fail), "frame %u (display) did not carry %s (the decoder did not decode on this "
                  "device)", (unsigned)i, Api->Buffer);
        anyBad = 1;
        break;
      }
    }
    if (anyBad == 0) {
      if (Hrun.anyDevMismatch != 0) {
        snprintf (Fail, sizeof (Fail), "an output object's device was not the device given to the manager");
        anyBad = 1;
      } else {
        for (i = 0; i < (uint32_t)VPD_MPEG2_PICTURES; i++) {
          if (Hrun.Frame[i].ReadFail != 0) {
            snprintf (Fail, sizeof (Fail), "frame %u (display): the output could not be read back: %s",
                      (unsigned)i, Hrun.Frame[i].ReadWhy);
            anyBad = 1;
            break;
          }
        }
      }
    }
  }
  /* 两路的平面逐帧比 PSNR（亮度、色度分算；尺寸不同直接判，PSNR 只在等尺寸的平面上有意义）。 */
  for (i = 0; (anyBad == 0) && (i < (uint32_t)VPD_MPEG2_PICTURES); i++) {
    MF_MPEG2_FRAME *a = &Hrun.Frame[i];
    MF_MPEG2_FRAME *b = &Srun.Frame[i];
    double pl;
    double pc;

    if ((a->Planes.W != b->Planes.W) || (a->Planes.H != b->Planes.H) || (a->Planes.Luma == NULL) ||
        (b->Planes.Luma == NULL)) {
      snprintf (Fail, sizeof (Fail), "frame %u (display): the hardware frame is %ux%u and the reference frame is "
                "%ux%u", (unsigned)i, (unsigned)a->Planes.W, (unsigned)a->Planes.H, (unsigned)b->Planes.W,
                (unsigned)b->Planes.H);
      anyBad = 1;
      break;
    }
    pl = Mpeg2Psnr (a->Planes.Luma, b->Planes.Luma, (size_t)a->Planes.W * a->Planes.H);
    pc = Mpeg2Psnr (a->Planes.Chroma, b->Planes.Chroma, (size_t)a->Planes.W * (a->Planes.H / 2u));
    if (pl < psnrMin) {
      psnrMin = pl;
    }
    if (pc < psnrMin) {
      psnrMin = pc;
    }
    if (((pl < VPD_MPEG2_PSNR_MIN) || (pc < VPD_MPEG2_PSNR_MIN)) && (failFrame < 0)) {
      failFrame = (int)i;
      failPlane = (pl < VPD_MPEG2_PSNR_MIN) ? 0 : 1;
      failPsnr = (pl < pc) ? pl : pc;
    }
  }
  if (failFrame >= 0) {
    snprintf (Fail, sizeof (Fail), "frame %d (display) %s PSNR is %.2f dB, below the %.0f dB bound", failFrame,
              (failPlane == 0) ? "luma" : "chroma", failPsnr, VPD_MPEG2_PSNR_MIN);
    anyBad = 1;
  }
  /* 计数在此之后读一次，判 LegDone 增加、LegFail 不变。 */
  MfMpeg2CountersWait (A, &Before, (uint32_t)VPD_MPEG2_PICTURES);
  if (KmtCountersRead (A, K, Api->Foreign, Name, "after the MPEG-2 submissions", &After) == 0) {
    goto Done;
  }
  legDoneDelta = After.LegDone - Before.LegDone;
  Info ("%s: mft=\"%s\" d3d11aware=%d hw-frames=%u %s own-device=%d sw-frames=%u psnr-min=%.2f dB, "
        "LegDone %u->%u (delta %u), LegFail %u->%u", Name, haveFriendly ? Friendly : "(unknown)",
        haveAware ? (int)Aware : -1, (unsigned)Hrun.got, Api->Buffer, (Hrun.anyDevMismatch == 0) ? 1 : 0,
        (unsigned)Srun.got, psnrMin, (unsigned)Before.LegDone, (unsigned)After.LegDone, (unsigned)legDoneDelta,
        (unsigned)Before.LegFail, (unsigned)After.LegFail);
  if (anyBad == 0) {
    if ((legDoneDelta < (uint32_t)VPD_MPEG2_PICTURES) || (After.LegFail != Before.LegFail)) {
      snprintf (Fail, sizeof (Fail), "the 0xE08 counters do not match after the MPEG-2 decoding: LegDone must rise "
                "by %d, LegFail must stay; LegDone %u->%u (delta %u), LegFail %u->%u", VPD_MPEG2_PICTURES,
                (unsigned)Before.LegDone, (unsigned)After.LegDone, (unsigned)legDoneDelta,
                (unsigned)Before.LegFail, (unsigned)After.LegFail);
      anyBad = 1;
    }
  }
  if ((anyBad != 0) && (Api->Foreign != 0)) {
    /* 别家显卡（-anyadapter）上的失败不是本驱动的结论，与 VpUnbuilt 的口径相同记 SKIP。 */
    (void)strncat (Fail, " (inconclusive on a foreign GPU)", sizeof (Fail) - strlen (Fail) - 1);
    Skip (Name, Fail);
  } else {
    Test (Name, (anyBad == 0) ? 1 : 0, Fail);
  }

Done:
  if (Hdec != NULL) {
    Hdec->lpVtbl->Release (Hdec);
  }
  if (Sdec != NULL) {
    Sdec->lpVtbl->Release (Sdec);
  }
  if (Dm != NULL) {
    Dm->lpVtbl->Release (Dm);
  }
  /* 枚举回的每个激活对象都要 Release，数组再 CoTaskMemFree（写法照 vdecvecgen_hevc.h 的枚举段）；
     只放 Acts[0] 会在枚举出多个解码器时漏掉其余的。 */
  for (i = 0; i < (uint32_t)Count; i++) {
    Acts[i]->lpVtbl->Release (Acts[i]);
  }
  CoTaskMemFree (Acts);
  MfMpeg2RunFree (&Hrun);
  MfMpeg2RunFree (&Srun);
}

/* -d3d11mf 的 MPEG-2 读法：MfTextureFromSample 判样本带 IMFDXGIBuffer 且属于本设备，staging 拷贝后抽
   两个平面（色度从纹理的对齐高度行起，与 MfTextureCrc 同一口径）。Stride 是软件实例的 contiguous
   行距，纹理路径不用它。 */
static void
VpMfMpeg2Read (void *Ctx, IMFSample *Sample, UINT W, UINT H, UINT Stride, MF_MPEG2_FRAME *F)
{
  VP_D3D11        *V = (VP_D3D11 *)Ctx;
  ID3D11Texture2D *Tex = MfTextureFromSample (Sample, V, &F->HasBuffer, &F->DevMismatch);
  ID3D11Texture2D *St = NULL;
  IMFMediaBuffer  *Mb = NULL;
  IMFDXGIBuffer   *Dxb = NULL;
  D3D11_TEXTURE2D_DESC d;
  D3D11_MAPPED_SUBRESOURCE mp;
  UINT Subres = 0u;
  UINT row;
  UINT alignedH;
  HRESULT hr;

  (void)Stride;
  if (Tex == NULL) {
    if (F->HasBuffer != 0) {
      F->ReadFail = 1;
      snprintf (F->ReadWhy, sizeof (F->ReadWhy), "IMFDXGIBuffer::GetResource(ID3D11Texture2D) failed");
    }
    return;
  }
  if (SUCCEEDED (Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Mb)) && (Mb != NULL) &&
      SUCCEEDED (Mb->lpVtbl->QueryInterface (Mb, &IID_IMFDXGIBuffer, (void **)&Dxb)) && (Dxb != NULL)) {
    (void)Dxb->lpVtbl->GetSubresourceIndex (Dxb, &Subres);
    Dxb->lpVtbl->Release (Dxb);
  }
  if (Mb != NULL) {
    Mb->lpVtbl->Release (Mb);
  }
  F->Planes.Luma = (uint8_t *)malloc ((size_t)W * H);
  F->Planes.Chroma = (uint8_t *)malloc ((size_t)W * (H / 2u));
  F->Planes.W = W;
  F->Planes.H = H;
  if ((F->Planes.Luma == NULL) || (F->Planes.Chroma == NULL)) {
    MfMpeg2PlanesFree (&F->Planes);
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the %ux%u NV12 frame does not fit in memory", (unsigned)W,
              (unsigned)H);
    goto Out;
  }
  Tex->lpVtbl->GetDesc (Tex, &d);
  if ((d.Width < W) || (d.Height < H)) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the output texture is %ux%u, smaller than the %ux%u frame",
              (unsigned)d.Width, (unsigned)d.Height, (unsigned)W, (unsigned)H);
    goto Out;
  }
  d.BindFlags = 0u;
  d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  d.Usage = D3D11_USAGE_STAGING;
  d.MiscFlags = 0u;
  d.ArraySize = 1u;
  d.MipLevels = 1u;
  hr = V->device->lpVtbl->CreateTexture2D (V->device, &d, NULL, &St);
  if (FAILED (hr) || (St == NULL)) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the staging copy of the output texture (subresource %u) could not "
              "be created (hr=0x%08lx)", (unsigned)Subres, (unsigned long)hr);
    goto Out;
  }
  V->context->lpVtbl->CopySubresourceRegion (V->context, (ID3D11Resource *)St, 0u, 0u, 0u, 0u,
                                             (ID3D11Resource *)Tex, Subres, NULL);
  V->context->lpVtbl->Flush (V->context);
  hr = V->context->lpVtbl->Map (V->context, (ID3D11Resource *)St, 0u, D3D11_MAP_READ, 0u, &mp);
  if (FAILED (hr)) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the staging copy of the output texture (subresource %u) could not "
              "be mapped (hr=0x%08lx)", (unsigned)Subres, (unsigned long)hr);
    goto Out;
  }
  alignedH = d.Height;
  if (alignedH < H) {
    alignedH = (H + 15u) & ~15u;
  }
  for (row = 0u; row < H; row++) {
    memcpy (F->Planes.Luma + ((size_t)row * W), (const uint8_t *)mp.pData + ((size_t)row * (size_t)mp.RowPitch), W);
  }
  for (row = 0u; row < (H / 2u); row++) {
    memcpy (F->Planes.Chroma + ((size_t)row * W),
            (const uint8_t *)mp.pData + ((size_t)(alignedH + row) * (size_t)mp.RowPitch), W);
  }
  (void)V->context->lpVtbl->Unmap (V->context, (ID3D11Resource *)St, 0u);
  snprintf (F->Detail, sizeof (F->Detail), "subresource=%u tex=%ux%u", (unsigned)Subres, (unsigned)d.Width,
            (unsigned)d.Height);

Out:
  if (St != NULL) {
    St->lpVtbl->Release (St);
  }
  Tex->lpVtbl->Release (Tex);
}

/* ---- -d3d11mf 的设备一侧 --------------------------------------------------------------------------------------- */

/* 设备管理器：打开多线程保护，MFCreateDXGIDeviceManager，ResetDevice 本设备。 */
static HRESULT
VpMfManager (void *Ctx, IUnknown **Dm, const char **Why)
{
  VP_D3D11             *V = (VP_D3D11 *)Ctx;
  IMFDXGIDeviceManager *M = NULL;
  UINT                  Token = 0u;
  HRESULT               hr;

  hr = MfProtectDevice (V);
  if (FAILED (hr)) {
    *Why = "the device does not expose ID3D10Multithread, its multithread protection cannot be turned on";
    return hr;
  }
  hr = MFCreateDXGIDeviceManager (&Token, &M);
  if (FAILED (hr) || (M == NULL)) {
    *Why = "MFCreateDXGIDeviceManager failed";
    return FAILED (hr) ? hr : E_FAIL;
  }
  *Dm = (IUnknown *)M;
  hr = M->lpVtbl->ResetDevice (M, (IUnknown *)V->device, Token);
  if (FAILED (hr)) {
    *Why = "IMFDXGIDeviceManager::ResetDevice with this device failed";
    return hr;
  }
  return S_OK;
}

/* 一帧：取 IMFDXGIBuffer 的纹理与子资源号，判纹理所属设备，拷到 staging 算 CRC32。 */
static void
VpMfRead (void *Ctx, IMFSample *Sample, UINT W, UINT H, MF_FRAME *F)
{
  VP_D3D11        *V = (VP_D3D11 *)Ctx;
  ID3D11Texture2D *Tex = MfTextureFromSample (Sample, V, &F->HasBuffer, &F->DevMismatch);
  IMFMediaBuffer  *Mb = NULL;
  IMFDXGIBuffer   *Dxb = NULL;
  UINT             Subres = 0u;
  int              Fail = 1;

  if (Tex == NULL) {
    if (F->HasBuffer != 0) {
      F->ReadFail = 1;
      snprintf (F->ReadWhy, sizeof (F->ReadWhy), "IMFDXGIBuffer::GetResource(ID3D11Texture2D) failed");
    }
    return;
  }
  if (SUCCEEDED (Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Mb)) && (Mb != NULL) &&
      SUCCEEDED (Mb->lpVtbl->QueryInterface (Mb, &IID_IMFDXGIBuffer, (void **)&Dxb)) && (Dxb != NULL)) {
    (void)Dxb->lpVtbl->GetSubresourceIndex (Dxb, &Subres);
    Dxb->lpVtbl->Release (Dxb);
  }
  if (Mb != NULL) {
    Mb->lpVtbl->Release (Mb);
  }
  F->Crc = MfTextureCrc (V, Tex, Subres, W, H, &Fail);
  snprintf (F->Detail, sizeof (F->Detail), "subresource=%u", (unsigned)Subres);
  if (Fail != 0) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the output texture (subresource %u) could not be copied to a staging "
              "texture and mapped", (unsigned)Subres);
    Info ("mf: %s", F->ReadWhy);
  }
  Tex->lpVtbl->Release (Tex);
}

static void
VpMfUnbuilt (void *Ctx, const char *Name, HRESULT Hr, const char *What)
{
  VpUnbuilt ((const VP_D3D11 *)Ctx, Name, Hr, What);
}

/* 内容不符：本驱动判 FAIL；别家显卡（-anyadapter）的输出不是本驱动的向量，记 SKIP。 */
static void
VpMfMismatch (void *Ctx, const char *Name, const char *First)
{
  const VP_D3D11 *V = (const VP_D3D11 *)Ctx;
  char            Why[480];

  if (V->anyAdapter != 0) {
    snprintf (Why, sizeof (Why), "a foreign GPU's H.264 output differs from the driver's vector (inconclusive on this "
              "machine); first: %s", First);
    Skip (Name, Why);
  } else {
    snprintf (Why, sizeof (Why), "an output frame's CRC32 differs from the driver-generated vector; first: %s", First);
    Test (Name, 0, Why);
  }
}

void
VpRunD3d11Mf(APP *A, int anyAdapter, int expectOn)
{
  static const char *k_all[5] = { "mf_build", "mf_main", "mf_high", "mf_counters", "mf_mpeg2" };
  VP_D3D11 V;
  MF_API   Api;
  MF_MPEG2_API M2;
  const char *Why = NULL;
  HRESULT hr;
  int comInit = 0, mfInit = 0;
  int i;

  memset(&V, 0, sizeof(V));
  V.anyAdapter = anyAdapter;
  V.expectOn = expectOn;
  V.skipUnbuilt = (expectOn == 0) ? 1 : 0;
  memset(&Api, 0, sizeof(Api));
  Api.Manager = VpMfManager;
  Api.Read = VpMfRead;
  Api.Unbuilt = VpMfUnbuilt;
  Api.Mismatch = VpMfMismatch;
  Api.Ctx = &V;
  Api.Foreign = anyAdapter;
  Api.Buffer = "IMFDXGIBuffer";
  Api.Tag = "dxgi-buffer";

  hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
  if (SUCCEEDED(hr)) comInit = 1;
  else if (hr != RPC_E_CHANGED_MODE) {
    Info("mf_build: CoInitializeEx failed hr=0x%08lx", (unsigned long)hr);
    for (i = 0; i < 5; i++) Skip(k_all[i], "CoInitializeEx failed");
    return;
  }
  hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
  if (FAILED(hr)) {
    Info("mf_build: MFStartup failed hr=0x%08lx", (unsigned long)hr);
    for (i = 0; i < 5; i++) Skip(k_all[i], "MFStartup failed");
    if (comInit) CoUninitialize();
    return;
  }
  mfInit = 1;

  if (VpD3d11Open(&V, "-d3d11mf", &Why) == 0) {
    for (i = 0; i < 5; i++) Skip(k_all[i], Why);
    goto Done;
  }
  VpKmtOpen(A, &V);

  if (MfOneSeg(&Api, &k_vdv_segments[1], "mf_main", "mf_build") == 0) {
    Skip("mf_high", "mf_build did not succeed");
    Skip("mf_counters", "mf_build did not succeed");
  } else {
    (void)MfOneSeg(&Api, &k_vdv_segments[2], "mf_high", NULL);
    if (V.skipUnbuilt != 0) {
      Skip("mf_counters", "-expect-h264 off: the system decoder does not decode on this device, there is no job to count");
    } else {
      MfCounters(A, &Api, &V.kmt, "mf_counters");
    }
  }
  /* MPEG-2 项与 -expect-h264 无关：开关关着时也运行。 */
  memset(&M2, 0, sizeof(M2));
  M2.Manager = VpMfManager;
  M2.ReadPlanes = VpMfMpeg2Read;
  M2.Unbuilt = VpMfUnbuilt;
  M2.Ctx = &V;
  M2.Foreign = anyAdapter;
  M2.Buffer = "IMFDXGIBuffer";
  MfMpeg2Item(&M2, A, &V.kmt, "mf_mpeg2");

Done:
  VpKmtClose(A, &V);
  VpD3d11Close(&V);
  if (mfInit) { (void)MFShutdown(); }
  if (comInit) { CoUninitialize(); }
}

#endif /* VDECPROBE_MF_H */
