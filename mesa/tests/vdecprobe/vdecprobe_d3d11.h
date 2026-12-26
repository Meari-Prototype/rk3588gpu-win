/*
 * vdecprobe_d3d11.h：-d3d11caps 与 -d3d11dec 两组，以及 D3D11 各组共用的部分
 * （选适配器与建设备 VpD3d11Open、"建不出来"的统一判定 VpUnbuilt、读 0xE08 用的 KMT 设备 VpKmtOpen、
 * 一套解码对象 VP_DECSET、一帧的提交 VpD3d11DecodeFrame），以及 D3D9 各组也用的按 LUID 开 KMT 设备与读
 * 作业计数（KmtOpenByLuid、KmtClose、KmtCountersRead）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 各组只在显式给出开关时运行，不进缺省组；经 D3D11 运行时访问设备，不开窗口、不绘制、不建交换链。
 * 选适配器：不带 -anyadapter 时只认本驱动的适配器（写法照 mesa/tests/fl11probe：先按适配器类型排除
 * 间接显示设备与不支持渲染的，再挑说明含 RK3588 且厂商号 0x50434b52 的、序号最小的；没有就 adapter
 * 判 FAIL 并写原因）；带 -anyadapter 时用系统缺省的硬件适配器核对探针本身。输出英文，FAIL 行写读数。
 *
 * 本文件是 vdecprobe.c 的一部分：在静态输出函数（Test/Info/Skip 计数）之后被包含，
 * 直接用它们的 g_pass/g_fail。不单独编译。
 */
#ifndef VDECPROBE_D3D11_H
#define VDECPROBE_D3D11_H

/* initguid.h 必须排在接口头之前：让下面的 DEFINE_GUID 在本翻译单元里真正定义
   IID_IDXGIFactory1、IID_ID3D11VideoDevice、IID_ID3D11VideoContext 等符号（写法照
   fmtprobe/d3d11probe/fl11probe，clang 的 C 模式没有 __uuidof，导入库不给出这些 IID）。 */
#include <initguid.h>
#include <d3d11.h>
#include <d3d11_1.h>              /* ID3D11VideoDevice1（caps_protect 的 GetVideoDecoderCaps）与 D3D11_VIDEO_DECODER_CAPS */
#include <dxgi.h>
#include <dxgi1_2.h>
#include <psapi.h>                /* GetProcessMemoryInfo（kernel32 的 K32GetProcessMemoryInfo） */

#include "../common/adapterpick.h"

/* H.264 解码 profile：GetVideoDecoderProfile 回的两个已知 GUID 值（Full 与 DXVA2 E 档），
   任一命中即算报了 H.264。填 desc 时优先用实际枚举到的值，没有则退回 Full。 */
static const GUID k_vpH264Full = { 0x1b81be93u, 0xa0c7u, 0x4b84u,
  { 0x9eu, 0xd3u, 0xa3u, 0x74u, 0xc7u, 0xf6u, 0xe1u, 0xf1u } };
static const GUID k_vpH264E = { 0x1b81be68u, 0xa0c7u, 0x11d3u,
  { 0xb9u, 0x84u, 0x00u, 0xc0u, 0x4fu, 0x2eu, 0x73u, 0xc5u } };
/* VP9 的两个解码 profile：profile 0（8 位 4:2:0，只收 NV12）与 10 位的 profile 2（只收 P010）。
   值照 SDK 的 D3D11 头本地固化，与 DXVA 的同名 GUID 同值；本驱动不设开关就报这两个。 */
static const GUID k_vpVP9Profile0 = { 0x463707f8u, 0xa1d0u, 0x4585u,
  { 0x87u, 0x6du, 0x83u, 0xaau, 0x6du, 0x60u, 0xb8u, 0x9eu } };
static const GUID k_vpVP9Profile2 = { 0xa4c749efu, 0x6ecfu, 0x48aau,
  { 0x84u, 0x48u, 0x50u, 0xa7u, 0xa1u, 0x16u, 0x5fu, 0xf7u } };
/* AV1 Main（DXVA_ModeAV1_VLD_Profile0），值照 SDK 的 dxva.h 本地固化；报不报由内核的节点 2 决定。 */
static const GUID k_vpAV1Profile0 = { 0xb8be4ccbu, 0xcf53u, 0x46bau,
  { 0x8du, 0x59u, 0xd6u, 0xb8u, 0xa6u, 0xdau, 0x5du, 0x2au } };
/* HEVC 的两个解码 profile：Main（只收 NV12）与 Main10（只收 P010），值照 SDK 的 D3D11 头本地固化。
   本驱动只在专利开关 VideoDecodeHevc 打开时报这两个。 */
static const GUID k_vpHevcMain = { 0x5b11d51bu, 0x2f4cu, 0x4452u,
  { 0xbcu, 0xc3u, 0x09u, 0xf2u, 0xa1u, 0x16u, 0x0cu, 0xc0u } };
static const GUID k_vpHevcMain10 = { 0x107af0e0u, 0xef1au, 0x4d19u,
  { 0xabu, 0xa8u, 0x67u, 0xa1u, 0x63u, 0x07u, 0x3du, 0x13u } };
/* JPEG 解码（rkjpegd）的六个 profile，按本驱动报出的次序（表尾）：MJPEG_VLD_420、_422、_444，JPEG_VLD_420、_422、
   _444。值照 SDK um/d3d11.h 的 D3D11_DECODER_PROFILE_MJPEG_VLD_*、_JPEG_VLD_* 本地固化；Sampling 是采样（0 = 4:2:0，
   1 = 4:2:2，2 = 4:4:4）。本驱动在节点元数据里有 "RKJPEGD" 节点时报这六个，D3D9 一侧不报（DXVA2 没有霍夫曼表缓冲）。 */
#define VP_JPEG_PROFILES 6u
static const struct {
  GUID        Guid;
  const char *Name;
  unsigned    Sampling;
} k_vpJpegProfiles[VP_JPEG_PROFILES] = {
  { { 0x725cb506u, 0x0c29u, 0x43c4u, { 0x94u, 0x40u, 0x8eu, 0x93u, 0x97u, 0x90u, 0x3au, 0x04u } }, "MJPEG_VLD_420", 0u },
  { { 0x5b77b9cdu, 0x1a35u, 0x4c30u, { 0x9fu, 0xd8u, 0xefu, 0x4bu, 0x60u, 0xc0u, 0x35u, 0xddu } }, "MJPEG_VLD_422", 1u },
  { { 0xd95161f9u, 0x0d44u, 0x47e6u, { 0xbcu, 0xf5u, 0x1bu, 0xfbu, 0xfbu, 0x26u, 0x8fu, 0x97u } }, "MJPEG_VLD_444", 2u },
  { { 0xcf782c83u, 0xbef5u, 0x4a2cu, { 0x87u, 0xcbu, 0x60u, 0x19u, 0xe7u, 0xb1u, 0x75u, 0xacu } }, "JPEG_VLD_420", 0u },
  { { 0xf04df417u, 0xeee2u, 0x4067u, { 0xa7u, 0x78u, 0xf3u, 0x5cu, 0x15u, 0xabu, 0x97u, 0x21u } }, "JPEG_VLD_422", 1u },
  { { 0x4cd00e17u, 0x89bau, 0x48efu, { 0xb9u, 0xf9u, 0xedu, 0xcbu, 0x82u, 0x71u, 0x3fu, 0x65u } }, "JPEG_VLD_444", 2u },
};
/* 旧格式（VDPU121）的六个 profile：MPEG2_VLD、MPEG1_VLD、MPEG2and1_VLD、MPEG4PT2_VLD_SIMPLE、
   MPEG4PT2_VLD_ADVSIMPLE_NOGMC、VP8_VLD，值照 SDK um/d3d11.h 本地固化。caps_profiles 只把它们认作本驱动会报的
   profile，报不报与各自的判据归 -d3d11legacy。 */
#define VP_LEGACY_PROFILES 6u
static const GUID k_vpLegacyProfiles[VP_LEGACY_PROFILES] = {
  { 0xee27417fu, 0x5e28u, 0x4e65u, { 0xbeu, 0xeau, 0x1du, 0x26u, 0xb5u, 0x08u, 0xadu, 0xc9u } },
  { 0x6f3ec719u, 0x3735u, 0x42ccu, { 0x80u, 0x63u, 0x65u, 0xccu, 0x3cu, 0xb3u, 0x66u, 0x16u } },
  { 0x86695f12u, 0x340eu, 0x4f04u, { 0x9fu, 0xd3u, 0x92u, 0x53u, 0xddu, 0x32u, 0x74u, 0x60u } },
  { 0xefd64d74u, 0xc9e8u, 0x41d7u, { 0xa5u, 0xe9u, 0xe9u, 0xb0u, 0xe3u, 0x9fu, 0xa3u, 0x19u } },
  { 0xed418a9fu, 0x010du, 0x4edau, { 0x9au, 0xe3u, 0x9au, 0x65u, 0x35u, 0x8du, 0x8du, 0x2eu } },
  { 0x90b899eau, 0x3a62u, 0x4705u, { 0x88u, 0xb3u, 0x8du, 0xf0u, 0x4bu, 0x27u, 0x44u, 0xe7u } },
};

/* g 是六个 JPEG profile 之一时回它在 k_vpJpegProfiles 里的下标，否则回 -1。 */
static int
VpJpegProfileIndex (const GUID *g)
{
  unsigned i;

  for (i = 0u; i < VP_JPEG_PROFILES; i++) {
    if (IsEqualGUID (g, &k_vpJpegProfiles[i].Guid)) {
      return (int)i;
    }
  }
  return -1;
}

/* 解码配置里"不加密"的 GUID（照 SDK 的 dxva.h 的 DXVA_NoEncrypt 本地固化） */
static const GUID k_vpNoEncrypt = { 0x1b81bed0u, 0xa0c7u, 0x11d3u,
  { 0xb9u, 0x84u, 0x00u, 0xc0u, 0x4fu, 0x2eu, 0x73u, 0xc5u } };
/* 加密会话的类型与密钥交换 GUID（照 SDK 里 d3d11.h 的 DEFINE_GUID 值本地固化，免依赖额外导入库） */
static const GUID k_vpCryptoAesCtr = { 0x9b6bd711u, 0x4f74u, 0x41c9u,
  { 0x9eu, 0x7bu, 0x0bu, 0xe2u, 0xd7u, 0xd9u, 0x3bu, 0x4fu } };
static const GUID k_vpKeyExchangeHw = { 0xb1170d8au, 0x628du, 0x4da3u,
  { 0xadu, 0x3bu, 0x82u, 0xddu, 0xb0u, 0x8bu, 0x49u, 0x70u } };

/* -anyadapter 带 -Luid 时用的适配器 LUID（main 解析参数后写入；g_vpAnyLuidSet 为 0 时用系统缺省硬件适配器） */
static LUID g_vpAnyLuid;
static int  g_vpAnyLuidSet;

/* 读 0xE08 用的 KMT 适配器与设备（KmtOpenByLuid）。D3D11 与 D3D9 各组共用这一份：两种运行时都不把
   KMT 句柄交给应用，各组按所选适配器的 LUID 另开一个，只用来发 Escape，不建上下文、不提交。 */
typedef struct {
  int         open;   /* 1 = APP 的 hAdapter、hDevice 是本组按所选适配器的 LUID 打开的 */
  const char *step;   /* open 为 0 时失败的那一步；NULL = 没有试（别家显卡或 -anyadapter） */
  NTSTATUS    nt;     /* 那一步的返回值 */
} VP_KMT;

/* 一组里共享的对象与判定入参。全部清零即初值；各组入口只填 expectOn、anyAdapter 与用得到的开关。 */
typedef struct {
  IDXGIFactory1             *factory;   /* VpD3d11Open 建，VpD3d11Close 释放 */
  IDXGIAdapter1             *adapter;   /* 设备所在的适配器，由 VpCreateDevice 记下；带 -anyadapter 时为 NULL
                                           （系统缺省硬件适配器）。读 LUID、在同一适配器上建第二个设备都用它 */
  int                        ownAdapter;/* 1 = adapter 的引用由 VpD3d11Open 取得，VpD3d11Close 释放 */
  ID3D11Device              *device;
  ID3D11DeviceContext       *context;
  ID3D11VideoDevice         *videoDev;
  ID3D11VideoContext        *videoCtx;
  GUID                       h264;      /* 枚举到的 H.264 profile GUID */
  int                        haveH264;  /* 1 = 枚举里出现了 H.264 */
  GUID                       vp9p0;     /* 枚举到的 VP9 profile 0 GUID */
  int                        haveVp9p0; /* 1 = 枚举里出现了 VP9 profile 0 */
  GUID                       vp9p2;     /* 枚举到的 VP9 profile 2 GUID */
  int                        haveVp9p2; /* 1 = 枚举里出现了 VP9 profile 2 */
  int                        haveAv1;   /* 1 = 枚举里出现了 AV1 Main */
  int                        expectNoVideo; /* -expect-video off：一个解码 profile 都不应报 */
  GUID                       hevcMain;  /* 枚举到的 HEVC Main GUID */
  int                        haveHevcMain;
  GUID                       hevcMain10;/* 枚举到的 HEVC Main10 GUID */
  int                        haveHevcMain10;
  int                        expectOn;  /* -expect-h264 on */
  int                        expectHevc;/* -expect-hevc on（缺省 on） */
  int                        anyAdapter;
  int                        skipUnbuilt; /* 1 = 本驱动上建不出来也只记 SKIP（见 VpUnbuilt）。只有 -expect-h264 off 的
                                             -d3d11mf 组置它：开关关着时系统解码器不走本设备，没有可判的对象 */
  int                        deviceOk;  /* 建设备并取到视频接口 */
  VP_KMT                     kmt;       /* 读 0xE08 用的 KMT 设备（VpKmtOpen） */
  const char                *SaveDir;   /* -save 的目录（来自 A->SaveDir）；为空时不写比对失败的帧 */
  int                        jpegIndex[VP_JPEG_PROFILES]; /* 六个 JPEG profile 在枚举里的序号；-1 = 没报 */
  int                        jpegCount; /* 报出的 JPEG profile 个数 */
  int                        legacyCount; /* 报出的旧格式 profile 个数（只计数，判据归 -d3d11legacy） */
  int                        jpegExpect;/* 1 = 节点元数据里有 RKJPEGD 节点，六个 JPEG profile 应报；0 = 没有，应不报；
                                           -1 = 读不到元数据（-anyadapter），不判 */
  int                        jpegOnly;  /* -expect-video jpeg-only：只有 JPEG 的六个 profile 报出（VideoEnable = 0、
                                           VideoJpeg = 1） */
} VP_D3D11;

static int
VpIsH264Profile(const GUID *g)
{
  return (IsEqualGUID(g, &k_vpH264Full) != 0) || (IsEqualGUID(g, &k_vpH264E) != 0);
}

/* 一行 SKIP：不计 pass 也不计 fail，写原因（电脑显卡不支持的项与 -expect-h264 off 时无 profile 可用） */
static void
Skip (const char *Name, const char *Why)
{
  printf("TEST %s SKIP%s%s\n", Name,
         ((Why != NULL) && (Why[0] != '\0')) ? "  " : "",
         ((Why != NULL) && (Why[0] != '\0')) ? Why : "");
}

/* 按 Luid 开 KMT 适配器、建 KMT 设备，句柄写进 A 的 hAdapter、hDevice（A->Luid 写成 Luid）。必须用所选适配器
   的 LUID：系统里可以有两个同名的本驱动适配器，按设备所在的那一个读，读数才与解码的设备对应。Tag 是 INFO 行
   的前缀。开不成时 K->step、K->nt 记下失败的一步，由读计数的那一项写进判定（KmtCountersRead）。 */
static void
KmtOpenByLuid (APP *A, LUID Luid, const char *Tag, VP_KMT *K)
{
  D3DKMT_OPENADAPTERFROMLUID Oa;
  D3DKMT_CREATEDEVICE        Cd;
  D3DKMT_CLOSEADAPTER        Ca;
  NTSTATUS                   Nt;

  memset(K, 0, sizeof(*K));
  A->Luid = Luid;
  memset(&Oa, 0, sizeof(Oa));
  Oa.AdapterLuid = Luid;
  Nt = D3DKMTOpenAdapterFromLuid(&Oa);
  if (Nt != 0) {
    K->step = "D3DKMTOpenAdapterFromLuid";
    K->nt = Nt;
    Info("%s: %s(luid=%s) failed: nt=%s", Tag, K->step, LuidStr(Luid), NtStr(Nt));
    return;
  }
  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = Oa.hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Nt != 0) {
    K->step = "D3DKMTCreateDevice";
    K->nt = Nt;
    Info("%s: %s on luid=%s failed: nt=%s", Tag, K->step, LuidStr(Luid), NtStr(Nt));
    memset(&Ca, 0, sizeof(Ca));
    Ca.hAdapter = Oa.hAdapter;
    (void)D3DKMTCloseAdapter(&Ca);
    return;
  }
  A->hAdapter = Oa.hAdapter;
  A->hDevice = Cd.hDevice;
  K->open = 1;
  Info("%s: KMT adapter and device opened on the selected adapter luid=%s for Escape 0xE08 "
       "(hAdapter=0x%X hDevice=0x%X, answers QKGR=%d)", Tag, LuidStr(Luid), (unsigned)A->hAdapter,
       (unsigned)A->hDevice, IsOurs(A->hAdapter));
}

/* 组结束时销毁设备、关闭适配器，并把 A 里的句柄清零。 */
static void
KmtClose (APP *A, VP_KMT *K)
{
  D3DKMT_DESTROYDEVICE Dd;
  D3DKMT_CLOSEADAPTER  Ca;

  if (K->open == 0) {
    return;
  }
  memset(&Dd, 0, sizeof(Dd));
  Dd.hDevice = A->hDevice;
  (void)D3DKMTDestroyDevice(&Dd);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hAdapter = A->hAdapter;
  (void)D3DKMTCloseAdapter(&Ca);
  A->hDevice = 0;
  A->hAdapter = 0;
  K->open = 0;
}

/* 读一次 0xE08 的作业计数。回 1 = 读到。读不到时这一项到此为止，TEST 行已经打出：对本驱动判 FAIL，写出 KMT
   设备失败的一步与 NT 码，或 Escape 的 NT 码与信封状态；Foreign（别家显卡、-anyadapter）时记 SKIP。
   When 写这一次读在提交之前还是之后。 */
static int
KmtCountersRead (APP *A, const VP_KMT *K, int Foreign, const char *Name, const char *When, rkgpu_video_state *St)
{
  NTSTATUS Nt = 0;
  int32_t  Es = 0;
  char     Why[400];

  if ((K->open != 0) && (VideoState(A, St, &Nt, &Es) != 0)) {
    return 1;
  }
  if (K->open != 0) {
    snprintf(Why, sizeof(Why), "Escape 0xE08 VIDEO_STATE is not readable %s on luid=%s: nt=%s envelope status=0x%08lX",
             When, LuidStr(A->Luid), NtStr(Nt), (unsigned long)(ULONG)Es);
  } else if (K->step != NULL) {
    snprintf(Why, sizeof(Why), "Escape 0xE08 VIDEO_STATE cannot be sent %s: %s on the selected adapter (luid=%s) "
             "failed, nt=%s", When, K->step, LuidStr(A->Luid), NtStr(K->nt));
  } else {
    snprintf(Why, sizeof(Why), "Escape 0xE08 VIDEO_STATE is not readable %s: no KMT device is opened (the selected "
             "adapter is not this driver's adapter)", When);
  }
  if (Foreign == 0) {
    Test(Name, 0, Why);
  } else {
    Skip(Name, Why);
  }
  return 0;
}

/* 对象建不出来、一步调用被拒或读不回时的统一判定，D3D11 各组共用。
   不带 -anyadapter（对本驱动）：判 FAIL。探针要核对的正是这些对象；记 SKIP 时整组会以 fail=0 结束，
   按退出码汇总的人会把"一帧没解"读成通过。
   带 -anyadapter：记 SKIP。那是在别的显卡上核对探针本身，显卡不支持某种配置不是探针的结论。
   What 写对象或调用名；Hr 是它的返回值，S_OK 表示没有 HRESULT 可写。 */
static void
VpUnbuilt (const VP_D3D11 *V, const char *Name, HRESULT Hr, const char *What)
{
  char Why[400];

  if (Hr != S_OK) {
    snprintf(Why, sizeof(Why), "%s (hr=0x%08lx)", What, (unsigned long)Hr);
  } else {
    snprintf(Why, sizeof(Why), "%s", What);
  }
  if ((V->anyAdapter == 0) && (V->skipUnbuilt == 0)) {
    Test(Name, 0, Why);
  } else {
    Skip(Name, Why);
  }
}

/* 只对本驱动成立的期望不符时的判定（能力表里本驱动的取值：配置的 ConfigBitstreamRaw、尺寸界、零内容保护、
   哪些格式能作解码输出）。不带 -anyadapter：判 FAIL，Why 写哪一条不符。带 -anyadapter：记 SKIP，
   Why 后面写明这是本驱动的取值：别家显卡报得不同不是探针的错，也不是驱动的错。 */
static void
VpOwnOnly (const VP_D3D11 *V, const char *Name, const char *Why)
{
  char Text[400];

  if (V->anyAdapter == 0) {
    Test(Name, 0, Why);
    return;
  }
  snprintf(Text, sizeof(Text), "%s; this expectation holds for this driver only, a foreign GPU may report "
           "otherwise (-anyadapter)", Why);
  Skip(Name, Text);
}

/* 查适配器类型位（D3DKMT_ADAPTERTYPE），写法照 fl11probe 的 pick_adapter_type；成功回 0 并写 *bits。 */
static ULONG
VpAdapterTypeBits(LUID Luid, UINT *Bits)
{
  D3DKMT_OPENADAPTERFROMLUID Oa;
  D3DKMT_ADAPTERTYPE At;
  D3DKMT_QUERYADAPTERINFO Q;
  D3DKMT_CLOSEADAPTER Ca;
  NTSTATUS Nt;

  memset(&Oa, 0, sizeof(Oa));
  Oa.AdapterLuid = Luid;
  Nt = D3DKMTOpenAdapterFromLuid(&Oa);
  if (Nt != 0) {
    return (ULONG)Nt;
  }
  memset(&At, 0, sizeof(At));
  memset(&Q, 0, sizeof(Q));
  Q.hAdapter = Oa.hAdapter;
  Q.Type = KMTQAITYPE_ADAPTERTYPE;
  Q.pPrivateDriverData = &At;
  Q.PrivateDriverDataSize = (UINT)sizeof(At);
  Nt = D3DKMTQueryAdapterInfo(&Q);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hAdapter = Oa.hAdapter;
  (void)D3DKMTCloseAdapter(&Ca);
  if (Nt != 0) {
    return (ULONG)Nt;
  }
  *Bits = At.Value;
  return 0u;
}

/* WCHAR 适配器说明转 UTF-8（失败写 "?"）。 */
static void
VpWDescToUtf8(const WCHAR *In, char *Out, size_t OutSize)
{
  int N = WideCharToMultiByte(CP_UTF8, 0, In, -1, Out, (int)OutSize, NULL, NULL);
  if (N <= 0) {
    snprintf(Out, OutSize, "?");
  }
}

/* 本驱动适配器：枚举 DXGI 适配器，喂公共选法（adapterpick.h），回选中的 IDXGIAdapter1（没选中回 NULL），
   并把说明写进 DescOut（可空）。 */
static IDXGIAdapter1 *
VpPickOwnAdapter(IDXGIFactory1 *Factory, char *DescOut, size_t DescSize)
{
  adpick_adapter in[ADPICK_MAX_ADAPTERS];
  adpick_result res;
  IDXGIAdapter1 *all[ADPICK_MAX_ADAPTERS];
  DXGI_ADAPTER_DESC1 desc;
  char names[ADPICK_MAX_ADAPTERS][160];
  int n = 0;
  int i;
  UINT j;
  IDXGIAdapter1 *sel = NULL;

  memset(all, 0, sizeof(all));
  for (j = 0u; (j < (UINT)ADPICK_MAX_ADAPTERS) && (n < ADPICK_MAX_ADAPTERS); ++j) {
    IDXGIAdapter1 *ad = NULL;
    if (Factory->lpVtbl->EnumAdapters1(Factory, j, &ad) != S_OK || (ad == NULL)) {
      break;
    }
    memset(&desc, 0, sizeof(desc));
    ad->lpVtbl->GetDesc1(ad, &desc);
    VpWDescToUtf8(desc.Description, names[n], sizeof(names[0]));
    memset(&in[n], 0, sizeof(in[n]));
    in[n].desc = names[n];
    in[n].vendor_id = (uint32_t)desc.VendorId;
    in[n].luid_high = (uint32_t)desc.AdapterLuid.HighPart;
    in[n].luid_low = (uint32_t)desc.AdapterLuid.LowPart;
    {
      UINT bits = 0u;
      ULONG st = VpAdapterTypeBits(desc.AdapterLuid, &bits);
      in[n].type_query_ok = (st == 0u) ? 1 : 0;
      in[n].type_bits = bits;
      in[n].type_query_status = st;
    }
    all[n] = ad;
    Info("adapter[%d]: \"%s\" vendor=0x%04x device=0x%04x luid=0x%08x:0x%08x",
         n, names[n], (unsigned)desc.VendorId, (unsigned)desc.DeviceId,
         (unsigned)desc.AdapterLuid.HighPart, (unsigned)desc.AdapterLuid.LowPart);
    n++;
  }
  adpick_select(in, n, &res);
  if (res.chosen >= 0) {
    sel = all[res.chosen];
    if (DescOut != NULL) {
      snprintf(DescOut, DescSize, "%s", names[res.chosen]);
    }
    Info("adapter: picked \"%s\" (this driver), %d adapter(s) enumerated", names[res.chosen], n);
  } else {
    if (DescOut != NULL) {
      DescOut[0] = '\0';
    }
    Info("adapter: %d adapter(s) enumerated, none matches the driver (RK3588 + vendor 0x50434b52)", n);
  }
  for (i = 0; i < n; ++i) {
    if ((all[i] != NULL) && (all[i] != sel)) {
      all[i]->lpVtbl->Release(all[i]);
    }
  }
  return sel;
}

/* 带视频标志建 D3D11 设备并取 ID3D11VideoDevice / ID3D11VideoContext。
   ad != NULL：建在本驱动适配器上（D3D_DRIVER_TYPE_UNKNOWN）；ad == NULL：系统缺省硬件适配器。 */
static void
VpCreateDevice(VP_D3D11 *V, IDXGIAdapter1 *ad)
{
  D3D_DRIVER_TYPE type = (ad != NULL) ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;
  HRESULT hr;
  D3D_FEATURE_LEVEL got;

  V->adapter = ad;
  hr = D3D11CreateDevice((ad != NULL) ? (IDXGIAdapter *)ad : NULL, type, NULL,
                         D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0u, D3D11_SDK_VERSION,
                         &V->device, &got, &V->context);
  if (hr != S_OK) {
    Info("caps_device: D3D11CreateDevice(video) failed hr=0x%08lx", (unsigned long)hr);
    Test("caps_device", 0, "D3D11CreateDevice with D3D11_CREATE_DEVICE_VIDEO_SUPPORT failed (hr above)");
    V->deviceOk = 0;
    return;
  }
  hr = V->device->lpVtbl->QueryInterface(V->device, &IID_ID3D11VideoDevice, (void **)&V->videoDev);
  if (hr != S_OK || V->videoDev == NULL) {
    Info("caps_device: QueryInterface ID3D11VideoDevice failed hr=0x%08lx", (unsigned long)hr);
    Test("caps_device", 0, "device created but it does not expose ID3D11VideoDevice");
    V->deviceOk = 0;
    return;
  }
  hr = V->context->lpVtbl->QueryInterface(V->context, &IID_ID3D11VideoContext, (void **)&V->videoCtx);
  if (hr != S_OK || V->videoCtx == NULL) {
    Info("caps_device: QueryInterface ID3D11VideoContext failed hr=0x%08lx", (unsigned long)hr);
    Test("caps_device", 0, "video device present but the context does not expose ID3D11VideoContext");
    V->deviceOk = 0;
    return;
  }
  Info("caps_device: feature level 0x%03x, video device and video context obtained", (unsigned)got);
  Test("caps_device", 1, "");
  V->deviceOk = 1;
}

/* caps_profiles：枚举解码 profile，判 H.264 有无、VP9 profile 0 有无与 profile 2 是否不报。 */
static void
VpCapsProfiles(VP_D3D11 *V)
{
  UINT count;
  UINT i;
  int other = 0;

  count = V->videoDev->lpVtbl->GetVideoDecoderProfileCount(V->videoDev);
  Info("caps_profiles: GetVideoDecoderProfileCount = %u", (unsigned)count);
  for (i = 0u; i < VP_JPEG_PROFILES; ++i) {
    V->jpegIndex[i] = -1;
  }
  V->jpegCount = 0;
  V->legacyCount = 0;
  for (i = 0u; i < count; ++i) {
    GUID g;
    memset(&g, 0, sizeof(g));
    if (V->videoDev->lpVtbl->GetVideoDecoderProfile(V->videoDev, i, &g) == S_OK) {
      const char *kind;
      const int   jpeg = VpJpegProfileIndex(&g);
      unsigned    l;
      int         legacy = 0;

      for (l = 0u; l < VP_LEGACY_PROFILES; ++l) {
        legacy |= IsEqualGUID(&g, &k_vpLegacyProfiles[l]) ? 1 : 0;
      }
      if (jpeg >= 0) {
        kind = k_vpJpegProfiles[jpeg].Name;   /* 由 caps_jpeg 判 */
        V->jpegIndex[jpeg] = (int)i;
        V->jpegCount++;
      } else if (legacy != 0) {
        kind = "legacy (judged by -d3d11legacy)";
        V->legacyCount++;
      } else if (VpIsH264Profile(&g) != 0) {
        kind = "H.264";
        V->haveH264 = 1;
        V->h264 = g;
      } else if (IsEqualGUID(&g, &k_vpVP9Profile0) != 0) {
        kind = "VP9 profile 0";
        V->haveVp9p0 = 1;
        V->vp9p0 = g;
      } else if (IsEqualGUID(&g, &k_vpVP9Profile2) != 0) {
        kind = "VP9 profile 2";
        V->haveVp9p2 = 1;
        V->vp9p2 = g;
      } else if (IsEqualGUID(&g, &k_vpAV1Profile0) != 0) {
        kind = "AV1 Main";
        V->haveAv1 = 1;
      } else if (IsEqualGUID(&g, &k_vpHevcMain) != 0) {
        kind = "HEVC Main";
        V->haveHevcMain = 1;
        V->hevcMain = g;
      } else if (IsEqualGUID(&g, &k_vpHevcMain10) != 0) {
        kind = "HEVC Main10";
        V->haveHevcMain10 = 1;
        V->hevcMain10 = g;
      } else {
        kind = "other";
        other++;
      }
      Info("caps_profiles: profile[%u] %s {0x%08x-%04x-%04x-...}", i, kind,
           (unsigned)g.Data1, (unsigned)g.Data2, (unsigned)g.Data3);
    }
  }
  if (!V->haveH264) {
    V->h264 = k_vpH264Full;   /* 未报出时，其余按 profile 查询的项退回 Full 值 */
  }
  if (!V->haveVp9p0) {
    V->vp9p0 = k_vpVP9Profile0;
  }
  if (!V->haveVp9p2) {
    V->vp9p2 = k_vpVP9Profile2;
  }
  if (!V->haveHevcMain) {
    V->hevcMain = k_vpHevcMain;
  }
  if (!V->haveHevcMain10) {
    V->hevcMain10 = k_vpHevcMain10;
  }

  /* -expect-video off：内核没有为视频上电（VideoEnable = 0）时一个解码 profile 都不应报。 */
  if (V->expectNoVideo != 0) {
    /* -expect-video jpeg-only：vdec0 不上电而 rkjpegd 在，只报六个 JPEG profile。 */
    if (V->jpegOnly != 0) {
      Test("caps_profiles", ((count == VP_JPEG_PROFILES) && (V->jpegCount == (int)VP_JPEG_PROFILES)) ? 1 : 0,
           "-expect-video jpeg-only wants exactly the six MJPEG/JPEG profiles (readings above; see the video: caps "
           "summary line for the 0xE08 reading)");
      return;
    }
    Test("caps_profiles", (count == 0u) ? 1 : 0,
         "decode profiles are reported although -expect-video off (the kernel's video unit is expected to be off; "
         "see the video: caps summary line for the 0xE08 reading)");
    return;
  }
  if (V->expectOn != 0) {
    if (V->haveH264 == 0) {
      Test("caps_profiles", 0, "H.264 profile expected (-expect-h264 on) but it is not reported");
      return;
    }
  } else {
    if (V->haveH264 != 0) {
      Test("caps_profiles", 0, "H.264 profile expected absent (-expect-h264 off) but it is reported");
      return;
    }
  }
  /* HEVC 的两个 profile 随开关一起报或一起不报，与 H.264 同样按 -expect-hevc 判 */
  if (V->expectHevc != 0) {
    if ((V->haveHevcMain == 0) || (V->haveHevcMain10 == 0)) {
      Info("caps_profiles: HEVC Main reported=%d, HEVC Main10 reported=%d (want both: -expect-hevc on)",
           V->haveHevcMain, V->haveHevcMain10);
      Test("caps_profiles", 0, "HEVC Main and Main10 expected (-expect-hevc on) but not both are reported "
                               "(readings above)");
      return;
    }
  } else {
    if ((V->haveHevcMain != 0) || (V->haveHevcMain10 != 0)) {
      Info("caps_profiles: HEVC Main reported=%d, HEVC Main10 reported=%d (want neither: -expect-hevc off)",
           V->haveHevcMain, V->haveHevcMain10);
      Test("caps_profiles", 0, "HEVC expected absent (-expect-hevc off) but a HEVC profile is reported "
                               "(readings above)");
      return;
    }
  }
  /* 本驱动不设开关就报 VP9 profile 0 与 profile 2，除 H.264、HEVC Main、Main10、这两个、AV1 Main、旧格式六个与
     JPEG 六个以外不报别的 profile。AV1 Main 随内核的节点 2 报出，有无由 caps_av1 判；旧格式由 -d3d11legacy 判，
     JPEG 由 caps_jpeg 判。-anyadapter 下电脑显卡会报别的 profile，照现有规则不据此判。 */
  if (V->anyAdapter == 0) {
    if (V->haveVp9p0 == 0) {
      Test("caps_profiles", 0, "the VP9 profile 0 decoder is not reported (this driver reports it with no switch)");
      return;
    }
    if (V->haveVp9p2 == 0) {
      Test("caps_profiles", 0, "the VP9 profile 2 decoder is not reported (this driver reports it with no switch, "
                               "output P010)");
      return;
    }
    if (other > 0) {
      Test("caps_profiles", 0, "profiles other than H.264, HEVC Main, HEVC Main10, VP9 profile 0, VP9 profile 2, "
                               "AV1 Main, the six legacy and the six MJPEG/JPEG profiles are reported (this driver "
                               "reports only those)");
      return;
    }
  }
  Test("caps_profiles", 1, "");
}

/* caps_format：按 H.264 profile 查 CheckVideoDecoderFormat。
   -expect-h264 on：NV12 与 P010 真（同一个 VLD GUID 覆盖 High 与 High 10）、YUY2 假。
   -expect-h264 off：三次都应回失败的 hr。开关关着时驱动不报 H.264，运行时对驱动没有报的 profile 不调驱动，
   直接回 E_INVALIDARG；三次都失败说明运行时认不出这个 profile，判 PASS。有一次回 S_OK 判 FAIL。
   supported=-1 是这一次调用失败时的记法。 */
static void
VpCapsFormat(VP_D3D11 *V)
{
  static const DXGI_FORMAT Fmt[3] = { DXGI_FORMAT_NV12, DXGI_FORMAT_P010, DXGI_FORMAT_YUY2 };
  static const int Expect[3] = { 1, 1, 0 };
  static const char *Name[3] = { "NV12", "P010", "YUY2" };
  int ok = 1;
  int answered = 0;
  int i;

  for (i = 0; i < 3; ++i) {
    BOOL sup = FALSE;
    HRESULT hr = V->videoDev->lpVtbl->CheckVideoDecoderFormat(V->videoDev, &V->h264, Fmt[i], &sup);
    int got = (hr == S_OK) ? (sup ? 1 : 0) : -1;
    if (V->expectOn != 0) {
      Info("caps_format: %s CheckVideoDecoderFormat hr=0x%08lx supported=%d (want %d)",
           Name[i], (unsigned long)hr, got, Expect[i]);
    } else {
      Info("caps_format: %s CheckVideoDecoderFormat hr=0x%08lx supported=%d (want a failure hr: -expect-h264 off)",
           Name[i], (unsigned long)hr, got);
    }
    if (hr == S_OK) {
      answered++;
    }
    if ((got != Expect[i]) || (hr != S_OK)) {
      ok = 0;
    }
  }
  if (V->expectOn == 0) {
    if (answered != 0) {
      Test("caps_format", 0, "CheckVideoDecoderFormat answered S_OK for the H.264 profile although -expect-h264 off "
                             "expects the profile to be unknown to the runtime (readings above)");
    } else {
      Test("caps_format", 1, "");
    }
    return;
  }
  if (ok == 0) {
    Test("caps_format", 0, "CheckVideoDecoderFormat disagrees with NV12,P010=true / YUY2=false (readings above)");
    return;
  }
  Test("caps_format", 1, "");
}

/* 尝试按给定尺寸建一个 H.264 / NV12 解码器；回 1 = 可建（GetVideoDecoderConfig 与 CreateVideoDecoder 都成），
   0 = 不可建；*HrOut 回最后一个 HRESULT。 */
static int
VpTryDecoder(VP_D3D11 *V, UINT W, UINT H, HRESULT *HrOut)
{
  D3D11_VIDEO_DECODER_DESC desc;
  D3D11_VIDEO_DECODER_CONFIG cfg;
  UINT cfgCount = 0u;
  ID3D11VideoDecoder *dec = NULL;
  HRESULT hr;

  memset(&desc, 0, sizeof(desc));
  desc.Guid = V->h264;
  desc.SampleWidth = W;
  desc.SampleHeight = H;
  desc.OutputFormat = DXGI_FORMAT_NV12;
  memset(&cfg, 0, sizeof(cfg));
  *HrOut = S_OK;
  hr = V->videoDev->lpVtbl->GetVideoDecoderConfigCount(V->videoDev, &desc, &cfgCount);
  if (hr != S_OK || cfgCount == 0u) {
    *HrOut = hr;
    return 0;
  }
  hr = V->videoDev->lpVtbl->GetVideoDecoderConfig(V->videoDev, &desc, 0u, &cfg);
  if (hr != S_OK) {
    *HrOut = hr;
    return 0;
  }
  hr = V->videoDev->lpVtbl->CreateVideoDecoder(V->videoDev, &desc, &cfg, &dec);
  *HrOut = hr;
  if ((hr == S_OK) && (dec != NULL)) {
    dec->lpVtbl->Release(dec);
    return 1;
  }
  return 0;
}

/* caps_config：每一项 ConfigBitstreamRaw = 2（-expect-h264 off 时无 profile 可用，SKIP）。 */
static void
VpCapsConfig(VP_D3D11 *V)
{
  D3D11_VIDEO_DECODER_DESC desc;
  D3D11_VIDEO_DECODER_CONFIG cfg;
  UINT count = 0u;
  UINT i;
  int ok;
  HRESULT hr;

  if (V->expectOn == 0) {
    Skip("caps_config", "-expect-h264 off: no decoder profile available");
    return;
  }
  memset(&desc, 0, sizeof(desc));
  desc.Guid = V->h264;
  desc.SampleWidth = 1920u;
  desc.SampleHeight = 1088u;
  desc.OutputFormat = DXGI_FORMAT_NV12;
  hr = V->videoDev->lpVtbl->GetVideoDecoderConfigCount(V->videoDev, &desc, &count);
  if ((hr != S_OK) || (count == 0u)) {
    Test("caps_config", 0, "GetVideoDecoderConfigCount returned no config for H.264/NV12");
    return;
  }
  ok = 1;
  for (i = 0u; i < count; ++i) {
    memset(&cfg, 0, sizeof(cfg));
    hr = V->videoDev->lpVtbl->GetVideoDecoderConfig(V->videoDev, &desc, i, &cfg);
    Info("caps_config: config[%u] hr=0x%08lx ConfigBitstreamRaw=%u (want 2)",
         (unsigned)i, (unsigned long)hr, (unsigned)cfg.ConfigBitstreamRaw);
    if ((hr != S_OK) || (cfg.ConfigBitstreamRaw != 2u)) {
      ok = 0;
    }
  }
  if (ok == 0) {
    VpOwnOnly(V, "caps_config", "a H.264 config does not report ConfigBitstreamRaw == 2 (readings above)");
    return;
  }
  Test("caps_config", 1, "");
}

/* caps_config_vp9：VP9 profile 0 的解码配置一项 ConfigBitstreamRaw = 1（整帧片控制）。
   没有报 VP9 profile 0 时记 SKIP（电脑显卡可能没有这个 profile）；有 profile 但取不到配置、
   或配置的值不对时按 VpUnbuilt 的界线判（对本驱动 FAIL，-anyadapter 下 SKIP）。 */
static void
VpCapsConfigVp9(VP_D3D11 *V)
{
  D3D11_VIDEO_DECODER_DESC desc;
  D3D11_VIDEO_DECODER_CONFIG cfg;
  UINT count = 0u;
  UINT i;
  int haveRaw = 0;
  HRESULT hr;

  if (V->haveVp9p0 == 0) {
    Skip("caps_config_vp9", "no VP9 profile 0 decoder is reported on this GPU");
    return;
  }
  memset(&desc, 0, sizeof(desc));
  desc.Guid = V->vp9p0;
  desc.SampleWidth = 1920u;
  desc.SampleHeight = 1080u;
  desc.OutputFormat = DXGI_FORMAT_NV12;
  hr = V->videoDev->lpVtbl->GetVideoDecoderConfigCount(V->videoDev, &desc, &count);
  if ((hr != S_OK) || (count == 0u)) {
    VpUnbuilt(V, "caps_config_vp9", hr,
              "GetVideoDecoderConfigCount returned no config for the VP9 profile 0 / NV12");
    return;
  }
  for (i = 0u; i < count; ++i) {
    memset(&cfg, 0, sizeof(cfg));
    hr = V->videoDev->lpVtbl->GetVideoDecoderConfig(V->videoDev, &desc, i, &cfg);
    Info("caps_config_vp9: config[%u] hr=0x%08lx ConfigBitstreamRaw=%u (want one with 1)",
         (unsigned)i, (unsigned long)hr, (unsigned)cfg.ConfigBitstreamRaw);
    if ((hr == S_OK) && (cfg.ConfigBitstreamRaw == 1u)) {
      haveRaw = 1;
    }
  }
  if (haveRaw == 0) {
    VpUnbuilt(V, "caps_config_vp9", S_OK,
              "no VP9 profile 0 config reports ConfigBitstreamRaw == 1 (readings above)");
    return;
  }
  Test("caps_config_vp9", 1, "");
}

/* caps_limits：64x64 与 4096x2304 能建，62x64 与 16386x64 不能（off 时 SKIP）。 */
static void
VpCapsLimits(VP_D3D11 *V)
{
  static const UINT W[4] = { 64u, 4096u, 62u, 16386u };
  static const UINT H[4] = { 64u, 2304u, 64u, 64u };
  static const int CanBuild[4] = { 1, 1, 0, 0 };
  static const char *Tag[4] = { "64x64", "4096x2304", "62x64", "16386x64" };
  int ok = 1;
  int i;

  if (V->expectOn == 0) {
    Skip("caps_limits", "-expect-h264 off: no decoder profile available");
    return;
  }
  for (i = 0; i < 4; ++i) {
    HRESULT hr;
    int built = VpTryDecoder(V, W[i], H[i], &hr);
    Info("caps_limits: %s built=%d (want %d) hr=0x%08lx", Tag[i], built, CanBuild[i], (unsigned long)hr);
    if (built != CanBuild[i]) {
      ok = 0;
    }
  }
  if (ok == 0) {
    VpOwnOnly(V, "caps_limits", "decoder size limits differ from 64/4096x2304 buildable, 62/16386x64 refused "
                                "(readings above)");
    return;
  }
  Test("caps_limits", 1, "");
}

/* caps_decoder_caps：1080p30 答 0（受支持）。运行时没有公开的按帧率的能力查询（SDK 10.0.26100 的
   ID3D11VideoDevice 上没有 QueryVideoCapabilities），这里用 1920x1080 能否建解码器作为"答 0"的等价读数
   （能建 = 未报不支持/非实时）；与[docs 6.能力查询]的判据一致，偏差写进 testing.md。off 时 SKIP。 */
static void
VpCapsDecoderCaps(VP_D3D11 *V)
{
  HRESULT hr;
  int built;

  if (V->expectOn == 0) {
    Skip("caps_decoder_caps", "-expect-h264 off: no decoder profile available");
    return;
  }
  built = VpTryDecoder(V, 1920u, 1080u, &hr);
  Info("caps_decoder_caps: 1080p30 answer=%d (want 0 = supported) hr=0x%08lx", (built != 0) ? 0 : 1, (unsigned long)hr);
  if (built == 0) {
    Test("caps_decoder_caps", 0, "1080p30 decoder could not be created (expected answer 0 = supported)");
    return;
  }
  Test("caps_decoder_caps", 1, "");
}

/* caps_vp：建视频处理器枚举器，打格式位与能力结构逐项。 */
static void
VpCapsVp(VP_D3D11 *V)
{
  D3D11_VIDEO_PROCESSOR_CONTENT_DESC cdesc;
  ID3D11VideoProcessorEnumerator *en = NULL;
  D3D11_VIDEO_PROCESSOR_CAPS caps;
  HRESULT hr;
  static const DXGI_FORMAT Fmt[5] = { DXGI_FORMAT_NV12, DXGI_FORMAT_P010, DXGI_FORMAT_YUY2,
                                      DXGI_FORMAT_AYUV, DXGI_FORMAT_B8G8R8A8_UNORM };
  static const char *Name[5] = { "NV12", "P010", "YUY2", "AYUV", "BGRA" };
  int i;
  int enumOk;

  memset(&cdesc, 0, sizeof(cdesc));
  cdesc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
  cdesc.InputFrameRate.Numerator = 30u;
  cdesc.InputFrameRate.Denominator = 1u;
  cdesc.InputWidth = 1920u;
  cdesc.InputHeight = 1080u;
  cdesc.OutputFrameRate.Numerator = 30u;
  cdesc.OutputFrameRate.Denominator = 1u;
  cdesc.OutputWidth = 1920u;
  cdesc.OutputHeight = 1080u;
  cdesc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;

  hr = V->videoDev->lpVtbl->CreateVideoProcessorEnumerator(V->videoDev, &cdesc, &en);
  enumOk = ((hr == S_OK) && (en != NULL));
  if (enumOk == 0) {
    Info("caps_vp: CreateVideoProcessorEnumerator failed hr=0x%08lx", (unsigned long)hr);
    Test("caps_vp", 0, "video processor enumerator could not be created");
    return;
  }
  for (i = 0; i < 5; ++i) {
    UINT flags = 0u;
    HRESULT fh = en->lpVtbl->CheckVideoProcessorFormat(en, Fmt[i], &flags);
    Info("caps_vp: CheckVideoProcessorFormat %s hr=0x%08lx flags=0x%08x",
         Name[i], (unsigned long)fh, (unsigned)flags);
  }
  memset(&caps, 0, sizeof(caps));
  hr = en->lpVtbl->GetVideoProcessorCaps(en, &caps);
  if (hr == S_OK) {
    Info("caps_vp: DeviceCaps=0x%x FeatureCaps=0x%x FilterCaps=0x%x InputFormatCaps=0x%x "
         "AutoStreamCaps=0x%x StereoCaps=0x%x RateConversionCapsCount=%u MaxInputStreams=%u MaxStreamStates=%u",
         (unsigned)caps.DeviceCaps, (unsigned)caps.FeatureCaps, (unsigned)caps.FilterCaps,
         (unsigned)caps.InputFormatCaps, (unsigned)caps.AutoStreamCaps, (unsigned)caps.StereoCaps,
         (unsigned)caps.RateConversionCapsCount, (unsigned)caps.MaxInputStreams, (unsigned)caps.MaxStreamStates);
  } else {
    Info("caps_vp: GetVideoProcessorCaps failed hr=0x%08lx", (unsigned long)hr);
  }
  en->lpVtbl->Release(en);
  /* 这一项主要打读数；判定取枚举器建成。 */
  Test("caps_vp", 1, "");
}

/* caps_crypto：报零内容保护能力，建加密会话失败。 */
static void
VpCapsCrypto(VP_D3D11 *V)
{
  D3D11_VIDEO_CONTENT_PROTECTION_CAPS prot;
  ID3D11CryptoSession *cs = NULL;
  HRESULT chr;
  HRESULT shr;
  int zeroCaps;
  int sessionFailed;

  memset(&prot, 0, sizeof(prot));
  chr = V->videoDev->lpVtbl->GetContentProtectionCaps(V->videoDev, NULL, &V->h264, &prot);
  zeroCaps = ((chr == S_OK) && (prot.Caps == 0u) && (prot.KeyExchangeTypeCount == 0u) &&
              (prot.ProtectedMemorySize == 0ull));
  Info("caps_crypto: GetContentProtectionCaps hr=0x%08lx Caps=0x%x KeyExchangeTypeCount=%u ProtectedMemorySize=%llu",
       (unsigned long)chr, (unsigned)prot.Caps, (unsigned)prot.KeyExchangeTypeCount,
       (unsigned long long)prot.ProtectedMemorySize);

  shr = V->videoDev->lpVtbl->CreateCryptoSession(V->videoDev, &k_vpCryptoAesCtr, &V->h264,
                                                 &k_vpKeyExchangeHw, &cs);
  sessionFailed = ((shr != S_OK) || (cs == NULL));
  Info("caps_crypto: CreateCryptoSession hr=0x%08lx session=%p (want failure)",
       (unsigned long)shr, (void *)cs);
  if (cs != NULL) {
    cs->lpVtbl->Release(cs);
  }

  if ((zeroCaps == 0) && (sessionFailed == 0)) {
    VpOwnOnly(V, "caps_crypto", "content protection caps are not zero and a crypto session was created (readings above)");
    return;
  }
  if (zeroCaps == 0) {
    VpOwnOnly(V, "caps_crypto", "GetContentProtectionCaps does not report zero capability (readings above)");
    return;
  }
  if (sessionFailed == 0) {
    VpOwnOnly(V, "caps_crypto", "a crypto session was created although capability is zero (hr above)");
    return;
  }
  Test("caps_crypto", 1, "");
}

/* caps_protect：本驱动没有硬件内容保护时经运行时应当看到的五步回答。密钥交换类型查询失败；驱动一侧的
   两种认证通道建不出、接口指针为空；带加密类型的解码能力查询答 UNSUPPORTED、不带时答得出来；
   带 HW_PROTECTED 的纹理建不出、不带时建得成。D3D11 型认证通道由运行时自己实现，只记录不判。
   H.264 profile 没有报出或取不到 ID3D11VideoDevice1 时，解码能力这一步记一行 INFO 并跳过。
   这些取值只对本驱动成立：-anyadapter 下不符记 SKIP 并写原因。 */
static void
VpCapsProtect(VP_D3D11 *V)
{
  static const D3D11_AUTHENTICATED_CHANNEL_TYPE kDrvType[2] = { D3D11_AUTHENTICATED_CHANNEL_DRIVER_SOFTWARE,
                                                                D3D11_AUTHENTICATED_CHANNEL_DRIVER_HARDWARE };
  static const char *kDrvName[2] = { "DRIVER_SOFTWARE", "DRIVER_HARDWARE" };
  ID3D11VideoDevice1        *videoDev1 = NULL;
  ID3D11AuthenticatedChannel *ch = NULL;
  ID3D11Texture2D           *tex = NULL;
  D3D11_TEXTURE2D_DESC       td;
  DXGI_RATIONAL              rate;
  GUID                       kx;
  UINT                       caps = 0u;
  HRESULT                    hr;
  char                       First[200];
  int                        ok = 1;
  int                        i;

  /* 1：密钥交换类型的查询应当失败（驱动没有报 KeyExchangeTypeCount）。 */
  memset(&kx, 0, sizeof(kx));
  hr = V->videoDev->lpVtbl->CheckCryptoKeyExchange(V->videoDev, &k_vpCryptoAesCtr, &V->h264, 0u, &kx);
  Info("caps_protect: CheckCryptoKeyExchange crypto=AES128_CTR profile=H.264 index=0 hr=0x%08lx "
       "key-exchange={0x%08x-%04x-%04x-...} (want failure)",
       (unsigned long)hr, (unsigned)kx.Data1, (unsigned)kx.Data2, (unsigned)kx.Data3);
  if ((hr == S_OK) && (ok != 0)) {
    ok = 0;
    snprintf(First, sizeof(First), "step 1: CheckCryptoKeyExchange answered S_OK");
  }

  /* 2：驱动一侧的两种认证通道建不出来，出参为空。 */
  for (i = 0; i < 2; ++i) {
    ch = NULL;
    hr = V->videoDev->lpVtbl->CreateAuthenticatedChannel(V->videoDev, kDrvType[i], &ch);
    Info("caps_protect: CreateAuthenticatedChannel %s(%u) hr=0x%08lx channel=%p (want failure)",
         kDrvName[i], (unsigned)kDrvType[i], (unsigned long)hr, (void *)ch);
    if (((hr == S_OK) || (ch != NULL)) && (ok != 0)) {
      ok = 0;
      snprintf(First, sizeof(First), "step 2: CreateAuthenticatedChannel %s answered hr=0x%08lx channel=%p",
               kDrvName[i], (unsigned long)hr, (void *)ch);
    }
    if (ch != NULL) {
      ch->lpVtbl->Release(ch);
    }
  }

  /* 3：D3D11 型的通道是运行时与设备之间的通道，只记录。 */
  ch = NULL;
  hr = V->videoDev->lpVtbl->CreateAuthenticatedChannel(V->videoDev, D3D11_AUTHENTICATED_CHANNEL_D3D11, &ch);
  Info("caps_protect: CreateAuthenticatedChannel D3D11(1) hr=0x%08lx channel=%p (recorded only: the runtime "
       "implements this type)", (unsigned long)hr, (void *)ch);
  if (ch != NULL) {
    ch->lpVtbl->Release(ch);
  }

  /* 4：解码能力对加密类型与不加密两种查询的回答。 */
  hr = V->videoDev->lpVtbl->QueryInterface(V->videoDev, &IID_ID3D11VideoDevice1, (void **)&videoDev1);
  if ((hr != S_OK) || (videoDev1 == NULL)) {
    videoDev1 = NULL;
    Info("caps_protect: ID3D11VideoDevice1 is not available hr=0x%08lx; GetVideoDecoderCaps is not run",
         (unsigned long)hr);
  } else if (V->haveH264 == 0) {
    Info("caps_protect: GetVideoDecoderCaps is not run: no H.264 decode profile is reported on this GPU");
  } else {
    rate.Numerator = 30u;
    rate.Denominator = 1u;
    caps = 0u;
    hr = videoDev1->lpVtbl->GetVideoDecoderCaps(videoDev1, &V->h264, 1920u, 1080u, &rate, 0u, &k_vpCryptoAesCtr,
                                                &caps);
    Info("caps_protect: GetVideoDecoderCaps H.264 1920x1080 30/1 bitrate=0 crypto=AES128_CTR hr=0x%08lx "
         "caps=0x%x UNSUPPORTED=%d (want 1)",
         (unsigned long)hr, (unsigned)caps,
         ((hr == S_OK) && ((caps & D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED) != 0u)) ? 1 : 0);
    if (((hr != S_OK) || ((caps & D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED) == 0u)) && (ok != 0)) {
      ok = 0;
      snprintf(First, sizeof(First), "step 4: GetVideoDecoderCaps with AES128_CTR answered hr=0x%08lx caps=0x%x",
               (unsigned long)hr, (unsigned)caps);
    }
    caps = 0u;
    hr = videoDev1->lpVtbl->GetVideoDecoderCaps(videoDev1, &V->h264, 1920u, 1080u, &rate, 0u, NULL, &caps);
    Info("caps_protect: GetVideoDecoderCaps H.264 1920x1080 30/1 bitrate=0 crypto=NULL hr=0x%08lx caps=0x%x "
         "UNSUPPORTED=%d (want 0)",
         (unsigned long)hr, (unsigned)caps,
         ((hr == S_OK) && ((caps & D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED) != 0u)) ? 1 : 0);
    if (((hr != S_OK) || ((caps & D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED) != 0u)) && (ok != 0)) {
      ok = 0;
      snprintf(First, sizeof(First), "step 4: GetVideoDecoderCaps without a crypto type answered hr=0x%08lx "
               "caps=0x%x", (unsigned long)hr, (unsigned)caps);
    }
  }
  if (videoDev1 != NULL) {
    videoDev1->lpVtbl->Release(videoDev1);
  }

  /* 5：带受保护内容杂项位的 64x64 BGRA 纹理建不出来，不带时建得成（对照）。 */
  memset(&td, 0, sizeof(td));
  td.Width = 64u;
  td.Height = 64u;
  td.MipLevels = 1u;
  td.ArraySize = 1u;
  td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  td.SampleDesc.Count = 1u;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  td.MiscFlags = D3D11_RESOURCE_MISC_HW_PROTECTED;
  tex = NULL;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, NULL, &tex);
  Info("caps_protect: CreateTexture2D 64x64 BGRA HW_PROTECTED hr=0x%08lx texture=%p (want failure)",
       (unsigned long)hr, (void *)tex);
  if (((hr == S_OK) || (tex != NULL)) && (ok != 0)) {
    ok = 0;
    snprintf(First, sizeof(First), "step 5: CreateTexture2D with HW_PROTECTED answered hr=0x%08lx texture=%p",
             (unsigned long)hr, (void *)tex);
  }
  if (tex != NULL) {
    tex->lpVtbl->Release(tex);
  }
  td.MiscFlags = 0u;
  tex = NULL;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, NULL, &tex);
  Info("caps_protect: CreateTexture2D 64x64 BGRA no misc flag hr=0x%08lx texture=%p (want success)",
       (unsigned long)hr, (void *)tex);
  if (((hr != S_OK) || (tex == NULL)) && (ok != 0)) {
    ok = 0;
    snprintf(First, sizeof(First), "step 5: CreateTexture2D without the misc flag answered hr=0x%08lx texture=%p",
             (unsigned long)hr, (void *)tex);
  }
  if (tex != NULL) {
    tex->lpVtbl->Release(tex);
  }

  if (ok == 0) {
    VpOwnOnly(V, "caps_protect", First);
    return;
  }
  Test("caps_protect", 1, "");
}

/* caps_formats：四种视频格式的 CheckFormatSupport 位（DECODER_OUTPUT 只 NV12 与 P010 有；读数逐条打印）。
   P010 是 HEVC Main10、VP9 profile 2 与 10 位 AV1 的解码输出。-expect-video off 时一个解码 profile 都不报，
   P010、YUY2、AYUV 都应没有 DECODER_OUTPUT；NV12 的这一位由 D3D11 运行时按必需位置上，只打印不判
   （期望与判定在 vdecprobe_judge.h 的 VpCapsFormatsWant、VpCapsFormatsOk）。 */
static void
VpCapsFormats(VP_D3D11 *V)
{
  static const DXGI_FORMAT Fmt[4] = { DXGI_FORMAT_NV12, DXGI_FORMAT_P010, DXGI_FORMAT_YUY2, DXGI_FORMAT_AYUV };
  static const char *Name[4] = { "NV12", "P010", "YUY2", "AYUV" };
  int ok = 1;
  unsigned i;

  _Static_assert(D3D11_FORMAT_SUPPORT_DECODER_OUTPUT == VP_FORMAT_SUPPORT_DECODER_OUTPUT,
                 "the pure judge's DECODER_OUTPUT bit matches d3d11.h");
  for (i = 0u; i < 4u; ++i) {
    UINT support = 0u;
    HRESULT hr = V->device->lpVtbl->CheckFormatSupport(V->device, Fmt[i], &support);
    int decOut = ((hr == S_OK) && ((support & D3D11_FORMAT_SUPPORT_DECODER_OUTPUT) != 0u)) ? 1 : 0;
    /* 报 JPEG 的六个 profile 时（RKJPEGD 节点在，或 -expect-video jpeg-only），4:2:2 两行另收 YUY2，YUY2 有
       DECODER_OUTPUT；其余各格照 VpCapsFormatsWant。 */
    const int yuy2Jpeg = (i == 2u) && ((V->jpegExpect == 1) || (V->jpegOnly != 0));
    const int want = yuy2Jpeg ? 1 : VpCapsFormatsWant(i, V->expectNoVideo);
    if (want < 0) {
      Info("caps_formats: %s CheckFormatSupport hr=0x%08lx support=0x%08x DECODER_OUTPUT=%d (not judged: the D3D11 "
           "runtime sets this bit for NV12 at feature level 10_0 and above without asking the driver)",
           Name[i], (unsigned long)hr, (unsigned)support, decOut);
    } else {
      Info("caps_formats: %s CheckFormatSupport hr=0x%08lx support=0x%08x DECODER_OUTPUT=%d (want %d)",
           Name[i], (unsigned long)hr, (unsigned)support, decOut, want);
    }
    if (yuy2Jpeg) {
      ok = ok && (hr == S_OK) && (decOut == 1);
    } else if (VpCapsFormatsOk(i, (long)hr, (uint32_t)support, V->expectNoVideo) == 0) {
      ok = 0;
    }
  }
  if (ok == 0) {
    VpOwnOnly(V, "caps_formats", (V->expectNoVideo != 0)
                                      ? "CheckFormatSupport reports DECODER_OUTPUT for P010, YUY2 or AYUV although "
                                        "-expect-video off (readings above)"
                                      : "CheckFormatSupport DECODER_OUTPUT is not exactly NV12 and P010, plus YUY2 when "
                                        "the MJPEG/JPEG profiles are expected (readings above)");
    return;
  }
  Test("caps_formats", 1, "");
}

static void
VpD3d11Release(VP_D3D11 *V)
{
  if (V->videoCtx != NULL) { V->videoCtx->lpVtbl->Release(V->videoCtx); }
  if (V->videoDev != NULL) { V->videoDev->lpVtbl->Release(V->videoDev); }
  if (V->context != NULL) { V->context->lpVtbl->Release(V->context); }
  if (V->device != NULL) { V->device->lpVtbl->Release(V->device); }
}

/* 一组的前提：建 DXGI 工厂、选适配器（带 -anyadapter 时用系统缺省硬件适配器）、带视频标志建设备、取视频接口。
   打 adapter 与 caps_device 两行 TEST。回 1 = 两项都过；回 0 时 *Why 是其余各项 SKIP 的原因（失败的那一项已经
   判 FAIL，其余没有可判的对象）。Group 是组的开关名，只用于 INFO。收尾用 VpD3d11Close。 */
static int
VpD3d11Open (VP_D3D11 *V, const char *Group, const char **Why)
{
  HRESULT hr;

  *Why = NULL;
  hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&V->factory);
  if ((hr != S_OK) || (V->factory == NULL)) {
    V->factory = NULL;
    Info("adapter: CreateDXGIFactory1 failed hr=0x%08lx", (unsigned long)hr);
    Test("adapter", 0, "CreateDXGIFactory1 failed; cannot select an adapter");
    *Why = "no adapter / device";
    return 0;
  }
  if ((V->anyAdapter != 0) && (g_vpAnyLuidSet != 0)) {
    /* -anyadapter 带 -Luid：在这块别家显卡上核对探针（电脑上有两块显卡时用来换另一块） */
    IDXGIAdapter1 *ad = NULL;
    UINT j;

    for (j = 0u; V->factory->lpVtbl->EnumAdapters1(V->factory, j, &ad) == S_OK; ++j) {
      DXGI_ADAPTER_DESC1 desc;
      char name[160];

      memset(&desc, 0, sizeof(desc));
      ad->lpVtbl->GetDesc1(ad, &desc);
      if ((desc.AdapterLuid.HighPart == g_vpAnyLuid.HighPart) && (desc.AdapterLuid.LowPart == g_vpAnyLuid.LowPart)) {
        VpWDescToUtf8(desc.Description, name, sizeof(name));
        Info("adapter: mode=-anyadapter -Luid %s: \"%s\" vendor=0x%04x; validating the %s probe against this GPU",
             LuidStr(g_vpAnyLuid), name, (unsigned)desc.VendorId, Group);
        break;
      }
      ad->lpVtbl->Release(ad);
      ad = NULL;
    }
    if (ad == NULL) {
      Test("adapter", 0, "no DXGI adapter has the LUID given with -Luid");
      *Why = "no adapter with the given LUID";
      return 0;
    }
    Test("adapter", 1, "");
    V->adapter = ad;
    V->ownAdapter = 1;
  } else if (V->anyAdapter != 0) {
    Test("adapter", 1, "");
    Info("adapter: mode=default-hardware (-anyadapter); validating the %s probe against the system default GPU",
         Group);
  } else {
    IDXGIAdapter1 *ad = VpPickOwnAdapter(V->factory, NULL, 0u);

    if (ad == NULL) {
      Test("adapter", 0, "no adapter of this driver was found (install the driver package)");
      *Why = "no adapter of this driver";
      return 0;
    }
    Test("adapter", 1, "");
    V->adapter = ad;
    V->ownAdapter = 1;
  }
  VpCreateDevice(V, V->adapter);
  if (V->deviceOk == 0) {
    *Why = "no video device: the device or its video interfaces could not be obtained";
    return 0;
  }
  return 1;
}

static void
VpD3d11Close (VP_D3D11 *V)
{
  VpD3d11Release(V);
  if ((V->ownAdapter != 0) && (V->adapter != NULL)) { V->adapter->lpVtbl->Release(V->adapter); }
  if (V->factory != NULL) { V->factory->lpVtbl->Release(V->factory); }
  memset(V, 0, sizeof(*V));
}

/* ---- D3D11 组读 Escape 0xE08 用的 KMT 适配器与设备 ------------------------------------------------------------
   取设备所在 DXGI 适配器的 LUID，交 KmtOpenByLuid 开。带 -anyadapter 时不开：缺省硬件适配器不是本驱动的，
   不向别家驱动发本驱动的 Escape。 */
static void
VpKmtOpen (APP *A, VP_D3D11 *V)
{
  DXGI_ADAPTER_DESC1 Desc;
  HRESULT            hr;

  memset(&V->kmt, 0, sizeof(V->kmt));
  if ((V->adapter == NULL) || (V->anyAdapter != 0)) {
    return;
  }
  memset(&Desc, 0, sizeof(Desc));
  hr = V->adapter->lpVtbl->GetDesc1(V->adapter, &Desc);
  if (hr != S_OK) {
    V->kmt.step = "IDXGIAdapter1::GetDesc1";
    V->kmt.nt = (NTSTATUS)hr;
    Info("counters: %s failed hr=0x%08lx; the adapter LUID is unknown, Escape 0xE08 cannot be sent", V->kmt.step,
         (unsigned long)hr);
    return;
  }
  KmtOpenByLuid(A, Desc.AdapterLuid, "counters", &V->kmt);
}

static void
VpKmtClose (APP *A, VP_D3D11 *V)
{
  KmtClose(A, &V->kmt);
}

/* 读一次 0xE08 的作业计数（KmtCountersRead）：带 -anyadapter 时读不到记 SKIP。 */
static int
VpCountersRead (APP *A, const VP_D3D11 *V, const char *Name, const char *When, rkgpu_video_state *St)
{
  return KmtCountersRead(A, &V->kmt, V->anyAdapter, Name, When, St);
}

/* 等作业计数落定：Done 比 Before 多出 Want 个，或 Fail、Timeout 动了，或到 -Timeout 的上限。
   DecoderEndFrame 与系统解码器取到输出都不表示内核已经把这一个作业记成完成，紧跟着读会少读。
   这里只等，不判；调用方随后用 VpCountersRead 读最终值。 */
static void
VpCountersWait (APP *A, const rkgpu_video_state *Before, uint32_t Want)
{
  DWORD T0 = GetTickCount();

  for (;;) {
    rkgpu_video_state Now;

    if (VideoState(A, &Now, NULL, NULL) == 0) {
      return;
    }
    if (((uint32_t)(Now.Done - Before->Done) >= Want) || (Now.Fail != Before->Fail) ||
        (Now.Timeout != Before->Timeout)) {
      return;
    }
    if ((GetTickCount() - T0) >= A->TimeoutMs) {
      return;
    }
    Sleep(VP_POLL_MS);
  }
}

/* 本进程的私有提交字节数与句柄数。建、用、拆的循环项每轮打印它们，看有没有随轮数增长。 */
static void
VpProcReading (unsigned long long *PrivateBytes, unsigned long *Handles)
{
  PROCESS_MEMORY_COUNTERS_EX Pm;
  DWORD                      Hc = 0u;

  memset(&Pm, 0, sizeof(Pm));
  Pm.cb = (DWORD)sizeof(Pm);
  *PrivateBytes = 0ull;
  if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&Pm, (DWORD)sizeof(Pm)) != 0) {
    *PrivateBytes = (unsigned long long)Pm.PrivateUsage;
  }
  (void)GetProcessHandleCount(GetCurrentProcess(), &Hc);
  *Handles = (unsigned long)Hc;
}

/* -d3d11caps 的 HEVC 与 VP9 profile 2 三项，定义在 vdecprobe_d3d11_hevc.h；caps_av1 在 vdecprobe_d3d11_av1.h
   （两者都在本头之后包含）。 */
static void VpCapsFormatHevc (VP_D3D11 *V);
static void VpCapsFormatVp9p2 (VP_D3D11 *V);
static void VpCapsConfigHevc (VP_D3D11 *V);
static void VpCapsAv1 (VP_D3D11 *V, int Expect);
static void VpJpegExpectInit (APP *A, VP_D3D11 *V);   /* vdecprobe_jpegd3d.h */
static void VpCapsJpeg (VP_D3D11 *V);

/* -d3d11caps 主入口：选适配器、建设备、跑十六项。不读 0xE08；JPEG 的期望按节点元数据推，为此按设备的 LUID 开一次
   KMT 设备读 KMTQAITYPE_NODEMETADATA（VpJpegExpectInit，读完即关）。 */
void
VpRunD3d11Caps (APP *A, int anyAdapter, int expectOn)
{
  static const char *Rest[15] = { "caps_profiles", "caps_format", "caps_format_hevc", "caps_format_vp9p2",
                                  "caps_config", "caps_config_vp9", "caps_config_hevc", "caps_av1", "caps_jpeg",
                                  "caps_limits", "caps_decoder_caps", "caps_vp", "caps_crypto", "caps_protect",
                                  "caps_formats" };
  VP_D3D11 V;
  const char *Why = NULL;
  int i;

  memset(&V, 0, sizeof(V));
  V.expectOn = expectOn;
  V.expectHevc = A->ExpectHevc;
  V.anyAdapter = anyAdapter;
  V.expectNoVideo = A->ExpectVideoOff;
  V.jpegOnly = A->ExpectVideoJpegOnly;

  if (VpD3d11Open(&V, "-d3d11caps", &Why) != 0) {
    VpJpegExpectInit(A, &V);
    VpCapsProfiles(&V);
    VpCapsFormat(&V);
    VpCapsFormatHevc(&V);
    VpCapsFormatVp9p2(&V);
    VpCapsConfig(&V);
    VpCapsConfigVp9(&V);
    VpCapsConfigHevc(&V);
    VpCapsAv1(&V, A->ExpectAv1);
    VpCapsJpeg(&V);
    VpCapsLimits(&V);
    VpCapsDecoderCaps(&V);
    VpCapsVp(&V);
    VpCapsCrypto(&V);
    VpCapsProtect(&V);
    VpCapsFormats(&V);
  } else {
    /* 适配器、设备或视频接口取不到时，其余十五项没有可判的对象：逐条 SKIP 写原因。 */
    for (i = 0; i < 15; ++i) {
      Skip(Rest[i], Why);
    }
  }
  VpD3d11Close(&V);
}

/* ============================================================================================================
 * -d3d11dec：H.264 七项（本文件）；VP9 三项、HEVC 四项与 dec_vp9p2_build 见 vdecprobe_d3d11_vp9.h 与
 * vdecprobe_d3d11_hevc.h。
 *
 * 复用 vdecprobe.c 里已解析好的 DXVA 结构：每帧的 DXVA_PicParams_H264 / DXVA_Qmatrix_H264 /
 * DXVA_Slice_H264_Short[] 与该帧排好的码流都在 VP_PICTURE 里（-pcm 与 -h264 用的同一份），
 * 期望的逐帧 CRC32 在 k_vdv_segments[] 里（VpVectorCrc），I_PCM 的期望 NV12 由 VpPcmExpected 现算，
 * CRC32 算法用 dec.h 的 VpdCrcUpdate（多项式 0xEDB88320），与 -h264 完全同一条。
 *
 * 流程：建 NV12 纹理数组（BIND_DECODER）→ 每层建一个输出视图 → 每帧解进它的表面号那一层：
 * DecoderBeginFrame → 逐类型 GetDecoderBuffer 填 DXVA 再 ReleaseDecoderBuffer → SubmitDecoderBuffers →
 * DecoderEndFrame → CopySubresourceRegion 那一层到 staging → Map 读 → 算 CRC32 或逐字节比对。
 *
 * SKIP 与 FAIL 的界线：
 *   - 不带 -anyadapter（对本驱动）：解码器、纹理、视图、暂存建不出来，或某一步调用被拒、读不回，判 FAIL
 *     并写 hr（VpUnbuilt）；解出但与期望不符判 FAIL；0xE08 读不到判 FAIL 并写 NT 码与信封状态。
 *   - 带 -anyadapter（在别的显卡上核对探针本身）：上述各种都记 SKIP 写原因。显卡收下这份码流时照样
 *     解码并比对，相符判 PASS。
 *   - 没有 H.264 profile：-expect-h264 on 且不带 -anyadapter 时七项各判 FAIL，否则各记 SKIP。
 *   - 适配器或设备取不到：adapter 或 caps_device 已判 FAIL，七项各记 SKIP。
 * ========================================================================================================= */

/* 从 staging 的 NV12 映射按裁剪尺寸算 CRC32：先亮度 Height 行、再色度 Height/2 行，行距 RowPitch。 */
static uint32_t
VpD3d11Nv12Crc(const uint8_t *P, UINT RowPitch, UINT Width, UINT Height)
{
  uint32_t Crc = 0xFFFFFFFFu;
  uint32_t Row;

  for (Row = 0u; Row < Height; Row++) {
    Crc = VpdCrcUpdate(Crc, P + (size_t)Row * RowPitch, Width);
  }
  for (Row = 0u; Row < (Height / 2u); Row++) {
    Crc = VpdCrcUpdate(Crc, P + (size_t)(Height + Row) * RowPitch, Width);
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* 逐字节比对 staging 的裁剪 NV12 与打包期望（期望行距=宽度）。返回 1=相同；*Mismatch 回第一个不同字节。 */
static int
VpD3d11Nv12BytesEqual(const uint8_t *P, UINT RowPitch, UINT Width, UINT Height,
                      const uint8_t *Expect, size_t *Mismatch)
{
  size_t   Pos = 0u;
  uint32_t Row;
  uint32_t Col;

  *Mismatch = 0u;
  for (Row = 0u; Row < Height; Row++) {
    const uint8_t *Src = P + (size_t)Row * RowPitch;
    for (Col = 0u; Col < Width; Col++) {
      if (Src[Col] != Expect[Pos + Col]) {
        *Mismatch = Pos + Col;
        return 0;
      }
    }
    Pos += Width;
  }
  for (Row = 0u; Row < (Height / 2u); Row++) {
    const uint8_t *Src = P + (size_t)(Height + Row) * RowPitch;
    for (Col = 0u; Col < Width; Col++) {
      if (Src[Col] != Expect[Pos + Col]) {
        *Mismatch = Pos + Col;
        return 0;
      }
    }
    Pos += Width;
  }
  return 1;
}

/* 把 -d3d11dec 读回的一帧裁剪 NV12（映射行距 RowPitch，UV 平面在 Height×RowPitch 起）原样写成文件：
   先亮度 Height 行、再色度 Height/2 行，每行只写 Width 字节。路径由 -save 目录、子测试名与帧号拼成。
   只在比对失败且不带 -anyadapter 时由调用方写；供拉回电脑查看。回 1 = 写成，0 = 打不开或写失败。 */
static int
VpD3d11SaveNv12(const char *Dir, const char *Name, UINT Frame, const uint8_t *P,
                UINT RowPitch, UINT Width, UINT Height)
{
  char           Path[520];
  FILE          *F;
  UINT           Row;
  int            Ok = 1;

  (void)snprintf(Path, sizeof(Path), "%s\\%s-f%u.nv12", Dir, Name, (unsigned)Frame);
  F = fopen(Path, "wb");
  if (F == NULL) {
    Info("%s: cannot open %s for the failed frame", Name, Path);
    return 0;
  }
  for (Row = 0u; Row < Height; Row++) {
    if (fwrite(P + (size_t)Row * RowPitch, 1u, Width, F) != Width) {
      Ok = 0;
      break;
    }
  }
  for (Row = 0u; (Ok != 0) && (Row < (Height / 2u)); Row++) {
    if (fwrite(P + (size_t)(Height + Row) * RowPitch, 1u, Width, F) != Width) {
      Ok = 0;
    }
  }
  if (fclose(F) != 0) {
    Ok = 0;
  }
  if (Ok != 0) {
    Info("%s: the failed frame was saved as NV12 in %s", Name, Path);
  } else {
    Info("%s: writing the failed frame to %s failed", Name, Path);
  }
  return Ok;
}

/* 按 profile、输出格式与尺寸建解码器，回 *dec；建不出回 NULL 并写 *Hr。*CfgRaw 回所用配置的 ConfigBitstreamRaw。
   配置取第一个 ConfigBitstreamRaw = WantRaw 的：探针交的片控制只有这一种配置读得懂（H.264 是短片格式
   DXVA_Slice_H264_Short，要 2；VP9 与 HEVC 是 DXVA_Slice_VPx_Short 与 DXVA_Slice_HEVC_Short，要 1）。
   本驱动每个 profile 只报这一种；别的显卡把别的配置排在前面时跳过它们。没有这种配置时退回第 0 个并写
   一行 INFO。Label 是 INFO 行的前缀，Codec 是写在 "configuration" 前面的编码名（可为空串）。 */
static ID3D11VideoDecoder *
VpD3d11BuildDecoderFor(VP_D3D11 *V, const GUID *Profile, DXGI_FORMAT Format, UINT W, UINT H, UINT WantRaw,
                       const char *Label, const char *Codec, HRESULT *Hr, UINT *CfgRaw)
{
  D3D11_VIDEO_DECODER_DESC desc;
  D3D11_VIDEO_DECODER_CONFIG cfg;
  D3D11_VIDEO_DECODER_CONFIG first;
  ID3D11VideoDecoder *dec = NULL;
  UINT count = 0u;
  UINT i;
  int haveFirst = 0;
  int haveWanted = 0;
  HRESULT hr;

  memset(&desc, 0, sizeof(desc));
  desc.Guid = *Profile;
  desc.SampleWidth = W;
  desc.SampleHeight = H;
  desc.OutputFormat = Format;
  if (CfgRaw != NULL) {
    *CfgRaw = 0u;
  }
  memset(&cfg, 0, sizeof(cfg));
  memset(&first, 0, sizeof(first));
  *Hr = S_OK;
  hr = V->videoDev->lpVtbl->GetVideoDecoderConfigCount(V->videoDev, &desc, &count);
  if (hr != S_OK) {
    *Hr = hr;
    return NULL;
  }
  for (i = 0u; (i < count) && (haveWanted == 0); i++) {
    hr = V->videoDev->lpVtbl->GetVideoDecoderConfig(V->videoDev, &desc, i, &cfg);
    if (hr != S_OK) {
      continue;
    }
    if (haveFirst == 0) {
      first = cfg;
      haveFirst = 1;
    }
    if (cfg.ConfigBitstreamRaw == WantRaw) {
      haveWanted = 1;
    }
  }
  if (haveFirst == 0) {
    /* 一个配置也取不到：hr 是最后一次 GetVideoDecoderConfig 的返回值；配置数为 0 时没有调用过它 */
    Info("%s: %ux%u has no usable %sdecoder configuration (GetVideoDecoderConfigCount=%u, last hr=0x%08lx)",
         Label, (unsigned)W, (unsigned)H, Codec, (unsigned)count, (unsigned long)hr);
    *Hr = (hr != S_OK) ? hr : E_FAIL;
    return NULL;
  }
  if (haveWanted == 0) {
    cfg = first;
    Info("%s: %ux%u reports no %sconfiguration with ConfigBitstreamRaw=%u among %u; using the first one (raw=%u)",
         Label, (unsigned)W, (unsigned)H, Codec, (unsigned)WantRaw, (unsigned)count,
         (unsigned)cfg.ConfigBitstreamRaw);
  }
  if (CfgRaw != NULL) {
    *CfgRaw = cfg.ConfigBitstreamRaw;
  }
  hr = V->videoDev->lpVtbl->CreateVideoDecoder(V->videoDev, &desc, &cfg, &dec);
  *Hr = hr;
  if ((hr != S_OK) || (dec == NULL)) {
    return NULL;
  }
  return dec;
}

/* 按尺寸建 H.264/NV12 解码器（短片格式，ConfigBitstreamRaw = 2）。 */
static ID3D11VideoDecoder *
VpD3d11BuildDecoder(VP_D3D11 *V, UINT W, UINT H, HRESULT *Hr, UINT *CfgRaw)
{
  return VpD3d11BuildDecoderFor(V, &V->h264, DXGI_FORMAT_NV12, W, H, 2u, "decoder", "", Hr, CfgRaw);
}

/* 建 Format 格式的解码纹理（BindFlags 含 BIND_DECODER），Layers 层；miscShared 非 0 时置
   D3D11_RESOURCE_MISC_SHARED。 */
static ID3D11Texture2D *
VpD3d11DecTextureOf(VP_D3D11 *V, DXGI_FORMAT Format, UINT W, UINT H, UINT Layers, int miscShared, HRESULT *Hr)
{
  D3D11_TEXTURE2D_DESC td;
  ID3D11Texture2D *tex = NULL;
  HRESULT hr;

  memset(&td, 0, sizeof(td));
  td.Width = W;
  td.Height = H;
  td.MipLevels = 1u;
  td.ArraySize = (Layers < 1u) ? 1u : Layers;
  td.Format = Format;
  td.SampleDesc.Count = 1u;
  td.SampleDesc.Quality = 0u;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_DECODER;
  td.CPUAccessFlags = 0u;
  td.MiscFlags = (miscShared != 0) ? D3D11_RESOURCE_MISC_SHARED : 0u;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, NULL, &tex);
  *Hr = hr;
  if ((hr != S_OK) || (tex == NULL)) {
    return NULL;
  }
  return tex;
}

/* 建 NV12 解码纹理。 */
static ID3D11Texture2D *
VpD3d11DecTexture(VP_D3D11 *V, UINT W, UINT H, UINT Layers, int miscShared, HRESULT *Hr)
{
  return VpD3d11DecTextureOf(V, DXGI_FORMAT_NV12, W, H, Layers, miscShared, Hr);
}

/* 按 Profile 建第 Layer 层的解码输出视图。 */
static ID3D11VideoDecoderOutputView *
VpD3d11OutViewFor(VP_D3D11 *V, const GUID *Profile, ID3D11Texture2D *tex, UINT Layer, HRESULT *Hr)
{
  D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC vd;
  ID3D11VideoDecoderOutputView *view = NULL;
  HRESULT hr;

  memset(&vd, 0, sizeof(vd));
  vd.DecodeProfile = *Profile;
  vd.ViewDimension = D3D11_VDOV_DIMENSION_TEXTURE2D;
  vd.Texture2D.ArraySlice = Layer;
  hr = V->videoDev->lpVtbl->CreateVideoDecoderOutputView(V->videoDev, (ID3D11Resource *)tex, &vd, &view);
  *Hr = hr;
  if ((hr != S_OK) || (view == NULL)) {
    return NULL;
  }
  return view;
}

/* 建第 Layer 层的 H.264 解码输出视图。 */
static ID3D11VideoDecoderOutputView *
VpD3d11OutView(VP_D3D11 *V, ID3D11Texture2D *tex, UINT Layer, HRESULT *Hr)
{
  return VpD3d11OutViewFor(V, &V->h264, tex, Layer, Hr);
}

/* 取一类解码缓冲、拷入 Bytes 字节、放回。回 1 = 成。取不到、放不下或放回失败时回 0，
   INFO 写缓冲类型、返回值、缓冲的大小与要放的字节数。 */
static int
VpD3d11PutBuffer(ID3D11VideoContext *vc, ID3D11VideoDecoder *dec, D3D11_VIDEO_DECODER_BUFFER_TYPE Type,
                 const char *TypeName, const void *Src, UINT Bytes, HRESULT *Hr)
{
  void   *buf = NULL;
  UINT    sz = 0u;
  HRESULT hr;

  hr = vc->lpVtbl->GetDecoderBuffer(vc, dec, Type, &sz, &buf);
  *Hr = hr;
  if (FAILED(hr) || (buf == NULL) || (sz < Bytes)) {
    Info("decode: GetDecoderBuffer(%s) hr=0x%08lx buffer=%u byte(s), %u byte(s) to store", TypeName,
         (unsigned long)hr, (unsigned)sz, (unsigned)Bytes);
    if (SUCCEEDED(hr)) {
      (void)vc->lpVtbl->ReleaseDecoderBuffer(vc, dec, Type);
    }
    return 0;
  }
  memcpy(buf, Src, Bytes);
  hr = vc->lpVtbl->ReleaseDecoderBuffer(vc, dec, Type);
  *Hr = hr;
  if (FAILED(hr)) {
    Info("decode: ReleaseDecoderBuffer(%s) hr=0x%08lx after storing %u byte(s)", TypeName, (unsigned long)hr,
         (unsigned)Bytes);
    return 0;
  }
  return 1;
}

/* 把一帧交给解码器：DecoderBeginFrame，四类缓冲（图像参数、量化矩阵、片控制、码流）各取一块填好放回，
   SubmitDecoderBuffers 交出四块各自的字节数，DecoderEndFrame。四块的内容只有经 SubmitDecoderBuffers 才到驱动：
   少了这一步，结束帧时驱动手里一块缓冲也没有。
   回 1 = 每一步都成；0 = 某一步失败，*Why 写是哪一步，*Hr 写它的返回值（缓冲一步另有一行 INFO 写大小）。
   带 -anyadapter 时同样提交：显卡不收这份码流布局时调用方记 SKIP。 */
static int
VpD3d11DecodeFrame(VP_D3D11 *V, ID3D11VideoDecoder *dec, ID3D11VideoDecoderOutputView *view,
                   VP_PICTURE *F, HRESULT *Hr, const char **Why)
{
  static const D3D11_VIDEO_DECODER_BUFFER_TYPE k_type[4] = {
    D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX,
    D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, D3D11_VIDEO_DECODER_BUFFER_BITSTREAM };
  static const char *k_name[4] = { "PICTURE_PARAMETERS", "INVERSE_QUANTIZATION_MATRIX", "SLICE_CONTROL",
                                   "BITSTREAM" };
  static const char *k_why[4] = {
    "the picture-parameters decoder buffer is unavailable or too small (INFO above)",
    "the inverse-quantization-matrix decoder buffer is unavailable or too small (INFO above)",
    "the slice-control decoder buffer is unavailable or too small for the slice count (INFO above)",
    "the bitstream decoder buffer is unavailable or too small for the frame (INFO above)" };
  ID3D11VideoContext *vc = V->videoCtx;
  D3D11_VIDEO_DECODER_BUFFER_DESC bd[4];
  const void *src[4];
  UINT        bytes[4];
  UINT        mbs;
  UINT        i;
  HRESULT     hr;
  const char *sink;                 /* Why 传 NULL 时的落点，避免解引用空指针 */

  if (Why == NULL) {
    Why = &sink;
  }
  *Why = NULL;
  src[0] = &F->Pic;
  bytes[0] = (UINT)sizeof(DXVA_PicParams_H264);
  src[1] = &F->Qm;
  bytes[1] = (UINT)sizeof(DXVA_Qmatrix_H264);
  src[2] = F->Slices;
  bytes[2] = (UINT)(F->SliceCount * sizeof(DXVA_Slice_H264_Short));
  src[3] = F->Data;
  bytes[3] = (UINT)F->Bytes;
  mbs = ((UINT)F->Pic.wFrameWidthInMbsMinus1 + 1u) * ((UINT)F->Pic.wFrameHeightInMbsMinus1 + 1u);

  hr = vc->lpVtbl->DecoderBeginFrame(vc, dec, view, 0u, NULL);
  *Hr = hr;
  if (FAILED(hr)) {
    *Why = "DecoderBeginFrame failed";
    return 0;
  }
  memset(bd, 0, sizeof(bd));
  for (i = 0u; i < 4u; i++) {
    if (VpD3d11PutBuffer(vc, dec, k_type[i], k_name[i], src[i], bytes[i], Hr) == 0) {
      (void)vc->lpVtbl->DecoderEndFrame(vc, dec);
      *Why = k_why[i];
      return 0;
    }
    bd[i].BufferType = k_type[i];
    bd[i].DataOffset = 0u;
    bd[i].DataSize = bytes[i];
  }
  /* 片控制与码流两块带这一帧的宏块数（整帧一次交完） */
  bd[2].NumMBsInBuffer = mbs;
  bd[3].NumMBsInBuffer = mbs;
  hr = vc->lpVtbl->SubmitDecoderBuffers(vc, dec, 4u, bd);
  *Hr = hr;
  if (FAILED(hr)) {
    Info("decode: SubmitDecoderBuffers hr=0x%08lx sizes pic=%u qm=%u slice=%u (%u slice(s)) bitstream=%u",
         (unsigned long)hr, (unsigned)bytes[0], (unsigned)bytes[1], (unsigned)bytes[2], (unsigned)F->SliceCount,
         (unsigned)bytes[3]);
    (void)vc->lpVtbl->DecoderEndFrame(vc, dec);
    *Why = "SubmitDecoderBuffers failed (sizes in the INFO above)";
    return 0;
  }
  hr = vc->lpVtbl->DecoderEndFrame(vc, dec);
  *Hr = hr;
  if (FAILED(hr)) {
    *Why = "DecoderEndFrame failed";
    return 0;
  }
  return 1;
}

/* 建与 tex 同尺寸、同格式的 staging（CPU_READ）。 */
static ID3D11Texture2D *
VpD3d11StagingOf(VP_D3D11 *V, DXGI_FORMAT Format, UINT W, UINT H, HRESULT *Hr)
{
  D3D11_TEXTURE2D_DESC td;
  ID3D11Texture2D *st = NULL;
  HRESULT hr;

  memset(&td, 0, sizeof(td));
  td.Width = W;
  td.Height = H;
  td.MipLevels = 1u;
  td.ArraySize = 1u;
  td.Format = Format;
  td.SampleDesc.Count = 1u;
  td.Usage = D3D11_USAGE_STAGING;
  td.BindFlags = 0u;
  td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  td.MiscFlags = 0u;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, NULL, &st);
  *Hr = hr;
  if ((hr != S_OK) || (st == NULL)) {
    return NULL;
  }
  return st;
}

/* 建与 tex 同尺寸的 staging NV12。 */
static ID3D11Texture2D *
VpD3d11Staging(VP_D3D11 *V, UINT W, UINT H, HRESULT *Hr)
{
  return VpD3d11StagingOf(V, DXGI_FORMAT_NV12, W, H, Hr);
}

/* 把 decTex 的 Layer 层拷进 staging 并映射，回映射指针（调用方 Unmap）。*Hr 写 HRESULT。 */
static const uint8_t *
VpD3d11CopyMapRead(VP_D3D11 *V, ID3D11Texture2D *decTex, UINT Layer, ID3D11Texture2D *staging,
                   D3D11_MAPPED_SUBRESOURCE *Map, HRESULT *Hr)
{
  HRESULT hr;

  V->context->lpVtbl->CopySubresourceRegion(V->context, (ID3D11Resource *)staging, 0u, 0u, 0u, 0u,
                                            (ID3D11Resource *)decTex, Layer, NULL);
  V->context->lpVtbl->Flush(V->context);
  hr = V->context->lpVtbl->Map(V->context, (ID3D11Resource *)staging, 0u, D3D11_MAP_READ, 0u, Map);
  *Hr = hr;
  if (hr != S_OK) {
    return NULL;
  }
  return (const uint8_t *)Map->pData;
}

/* ---- 一套解码对象：解码器、NV12 纹理数组、每层一个输出视图、一块暂存 ------------------------------------- */

#define VP_DEC_LAYERS_MAX 17u     /* H.264 最多 16 个参考帧加当前帧 */

typedef struct {
  ID3D11VideoDecoder           *dec;
  ID3D11Texture2D              *tex;
  ID3D11VideoDecoderOutputView *view[VP_DEC_LAYERS_MAX];
  ID3D11Texture2D              *staging;
  UINT                          layers;
  UINT                          cfgRaw;   /* 所用配置的 ConfigBitstreamRaw */
} VP_DECSET;

static void
VpDecSetFree(VP_DECSET *S)
{
  UINT i;

  if (S->staging != NULL) { S->staging->lpVtbl->Release(S->staging); }
  for (i = 0u; i < VP_DEC_LAYERS_MAX; i++) {
    if (S->view[i] != NULL) { S->view[i]->lpVtbl->Release(S->view[i]); }
  }
  if (S->tex != NULL) { S->tex->lpVtbl->Release(S->tex); }
  if (S->dec != NULL) { S->dec->lpVtbl->Release(S->dec); }
  memset(S, 0, sizeof(*S));
}

/* 建一套。回 NULL = 全部建成；否则回建不出来的那个对象的说明（静态缓冲，下一次调用前有效），*Hr 是它的返回值。
   不论成败，调用方都用 VpDecSetFree 收尾。Shared 非 0 时纹理带 D3D11_RESOURCE_MISC_SHARED。 */
static const char *
VpDecSetBuild(VP_D3D11 *V, VP_DECSET *S, UINT W, UINT H, UINT Layers, int Shared, HRESULT *Hr)
{
  static char What[200];
  UINT i;

  memset(S, 0, sizeof(*S));
  if (Layers < 1u) {
    Layers = 1u;
  }
  if (Layers > VP_DEC_LAYERS_MAX) {
    Layers = VP_DEC_LAYERS_MAX;
  }
  S->layers = Layers;
  S->dec = VpD3d11BuildDecoder(V, W, H, Hr, &S->cfgRaw);
  if (S->dec == NULL) {
    snprintf(What, sizeof(What), "the H.264 decoder for %ux%u could not be created (GetVideoDecoderConfig or "
             "CreateVideoDecoder)", (unsigned)W, (unsigned)H);
    return What;
  }
  S->tex = VpD3d11DecTexture(V, W, H, Layers, Shared, Hr);
  if (S->tex == NULL) {
    snprintf(What, sizeof(What), "the %u-layer %ux%u NV12 texture with D3D11_BIND_DECODER%s could not be created",
             (unsigned)Layers, (unsigned)W, (unsigned)H, (Shared != 0) ? " and D3D11_RESOURCE_MISC_SHARED" : "");
    return What;
  }
  for (i = 0u; i < Layers; i++) {
    S->view[i] = VpD3d11OutView(V, S->tex, i, Hr);
    if (S->view[i] == NULL) {
      snprintf(What, sizeof(What), "the decoder output view on layer %u of %u (%ux%u) could not be created",
               (unsigned)i, (unsigned)Layers, (unsigned)W, (unsigned)H);
      return What;
    }
  }
  S->staging = VpD3d11Staging(V, W, H, Hr);
  if (S->staging == NULL) {
    snprintf(What, sizeof(What), "the %ux%u staging NV12 texture could not be created", (unsigned)W, (unsigned)H);
    return What;
  }
  return NULL;
}

/* 一帧解进哪一层：它的表面号（CurrPic.Index7Bits）。参考帧表里写的也是表面号，驱动按"哪个号上一次解进了哪块表面"
   找参考面。每帧因此解进自己那一号的层，参考帧留在各自的层里；全部帧解进同一层时，参考面与输出面是同一块，
   解码单元读参考的同时在写它。 */
static UINT
VpD3d11FrameLayer(const VP_PICTURE *F)
{
  return (UINT)F->Pic.CurrPic.Index7Bits;
}

/* 一份计划要的层数：装得下每一帧的表面号，且不少于参考帧数加一。 */
static UINT
VpD3d11PlanLayers(const VP_PLAN *Plan)
{
  UINT n = (UINT)Plan->Sps.MaxNumRefFrames + 1u;
  UINT i;

  for (i = 0u; i < Plan->FrameCount; i++) {
    if ((VpD3d11FrameLayer(&Plan->Frame[i]) + 1u) > n) {
      n = VpD3d11FrameLayer(&Plan->Frame[i]) + 1u;
    }
  }
  if (n < 2u) {
    n = 2u;
  }
  return n;
}

/* 解出但与期望不符时的判定：对本驱动判 FAIL；带 -anyadapter 时记 SKIP（别的显卡的输出不是探针的结论）。 */
static void
VpDecMismatch(const VP_D3D11 *V, const char *Name)
{
  if (V->anyAdapter != 0) {
    Skip(Name, "the system GPU decoded the frame(s) but the output differs from the expected one "
               "(inconclusive on a foreign GPU, readings above)");
  } else {
    Test(Name, 0, "the decoded output differs from the expected frame (readings above)");
  }
}

/* 解一份计划的全部帧，每帧解进它的表面号那一层，读回那一层比对，打一行 TEST。
   ExpectNv12 非空：每帧与这份打包的 NV12 逐字节比（I_PCM：全跳过 P 帧的输出与关键帧相同）；
   为空：按 Seg 的逐帧 CRC32 比（MF 向量）。 */
static void
VpDecRunPlan(VP_D3D11 *V, const char *Name, VP_PLAN *Plan, const VDV_SEGMENT *Seg, const uint8_t *ExpectNv12)
{
  VP_DECSET   S;
  HRESULT     hr = S_OK;
  const char *what;
  const char *broken = NULL;      /* 探针自己的数据不成立（与 GPU 无关），判 FAIL */
  UINT        Frame;
  int         mismatch = 0;

  what = VpDecSetBuild(V, &S, Plan->Width, Plan->Height, VpD3d11PlanLayers(Plan), 0, &hr);
  for (Frame = 0u; (what == NULL) && (broken == NULL) && (Frame < Plan->FrameCount); Frame++) {
    D3D11_MAPPED_SUBRESOURCE m;
    const uint8_t *p;
    UINT Layer = VpD3d11FrameLayer(&Plan->Frame[Frame]);

    if (Layer >= S.layers) {
      broken = "a frame's surface index is beyond the texture array of this subtest";
      break;
    }
    if (VpD3d11DecodeFrame(V, S.dec, S.view[Layer], &Plan->Frame[Frame], &hr, &what) == 0) {
      break;
    }
    p = VpD3d11CopyMapRead(V, S.tex, Layer, S.staging, &m, &hr);
    if (p == NULL) {
      what = "the decoded layer could not be copied to the staging texture and mapped";
      break;
    }
    if (ExpectNv12 != NULL) {
      size_t mm = 0u;

      if (VpD3d11Nv12BytesEqual(p, m.RowPitch, Plan->Width, Plan->Height, ExpectNv12, &mm) == 0) {
        Info("%s: frame %u (layer %u) differs from the expected NV12 at packed byte %u (raw=%u)", Name,
             (unsigned)Frame, (unsigned)Layer, (unsigned)mm, (unsigned)S.cfgRaw);
        mismatch = 1;
      } else {
        Info("%s: frame %u (layer %u) equals the expected NV12", Name, (unsigned)Frame, (unsigned)Layer);
      }
    } else {
      uint32_t expCrc = 0u;
      uint32_t disp = 0u;
      uint32_t got;

      if (VpVectorCrc(Seg, Frame, &expCrc, &disp) == 0) {
        broken = "the vector header has no frame with this decode index";
      } else {
        got = VpD3d11Nv12Crc(p, m.RowPitch, Plan->Width, Plan->Height);
        Info("%s: frame %u (layer %u, display %u) crc 0x%08X expected 0x%08X (raw=%u)", Name, (unsigned)Frame,
             (unsigned)Layer, (unsigned)disp, (unsigned)got, (unsigned)expCrc, (unsigned)S.cfgRaw);
        if (got != expCrc) {
          mismatch = 1;
        }
      }
    }
    if ((mismatch != 0) && (V->SaveDir != NULL) && (V->SaveDir[0] != '\0') && (V->anyAdapter == 0)) {
      (void)VpD3d11SaveNv12(V->SaveDir, Name, Frame, p, (UINT)m.RowPitch, Plan->Width, Plan->Height);
    }
    V->context->lpVtbl->Unmap(V->context, (ID3D11Resource *)S.staging, 0u);
  }
  VpDecSetFree(&S);

  if (broken != NULL) {
    Test(Name, 0, broken);
  } else if (what != NULL) {
    VpUnbuilt(V, Name, hr, what);
  } else if (mismatch != 0) {
    VpDecMismatch(V, Name);
  } else {
    Test(Name, 1, "");
  }
}

/* dec_array：一个纹理数组，每帧解进自己那一层。两种 I_PCM 逐字节比，各段 MF 向量逐帧比 CRC32。 */
static void
VpDecArray(VP_D3D11 *V)
{
  static const struct { uint32_t Width; uint32_t Height; const char *Name; const char *CTag; }
    k_sizes[2] = { { 176u, 144u, "pcm-176x144", "pcm_176x144" }, { 1920u, 1080u, "pcm-1920x1080", "pcm_1920x1080" } };
  VP_PLAN *Plan = &g_plans[VP_MAX_PLANS - 1u];   /* 本组各子测试串行借用同一份计划位，用后即 VpPlanReset */
  uint32_t I;
  char     Name[96];

  for (I = 0u; I < 2u; I++) {
    uint8_t *Key = NULL;
    uint8_t *SkipBuf = NULL;
    uint32_t KeyLen = 0u;
    uint32_t SkipLen = 0u;
    uint8_t *Expect;

    snprintf(Name, sizeof(Name), "dec_array-%s", k_sizes[I].Name);
    if (VpPcmPrepare(Plan, k_sizes[I].Width, k_sizes[I].Height, k_sizes[I].Name, k_sizes[I].CTag,
                     &Key, &KeyLen, &SkipBuf, &SkipLen) == 0) {
      Test(Name, 0, "the I_PCM stream could not be prepared");
      continue;
    }
    Expect = VpPcmExpected(k_sizes[I].Width, k_sizes[I].Height);
    if (Expect == NULL) {
      Test(Name, 0, "malloc failed for the expected NV12");
    } else {
      VpDecRunPlan(V, Name, Plan, NULL, Expect);
    }
    free(Expect);
    free(Key);
    free(SkipBuf);
    VpPlanReset(Plan);
  }
  for (I = 0u; I < VDV_SEGMENT_COUNT; I++) {
    const VDV_SEGMENT *Seg = &k_vdv_segments[I];

    snprintf(Name, sizeof(Name), "dec_array-h264-%s", Seg->Name);
    if (VpVectorPrepare(Plan, Seg) == 0) {
      Test(Name, 0, "the vector segment could not be parsed");
      continue;
    }
    VpDecRunPlan(V, Name, Plan, Seg, NULL);
    VpPlanReset(Plan);
  }
}

/* dec_array_last：1920x1080 的 I_PCM 关键帧解进 17 层数组的最后一层（第 16 层），逐字节比对。
   这一帧的表面号是 0、层号是 16：驱动不得假定表面号等于层号。 */
static void
VpDecArrayLast(VP_D3D11 *V)
{
  const char *Name = "dec_array_last";
  const UINT  Last = VP_DEC_LAYERS_MAX - 1u;
  VP_PLAN    *Plan = &g_plans[VP_MAX_PLANS - 1u];
  VP_DECSET   S;
  uint8_t    *Key = NULL;
  uint8_t    *SkipBuf = NULL;
  uint32_t    KeyLen = 0u;
  uint32_t    SkipLen = 0u;
  uint8_t    *Expect;
  HRESULT     hr = S_OK;
  const char *what;
  int         mismatch = 0;

  if (VpPcmPrepare(Plan, 1920u, 1080u, "pcm-1920x1080", "pcm_1920x1080", &Key, &KeyLen, &SkipBuf, &SkipLen) == 0) {
    Test(Name, 0, "the 1920x1080 I_PCM stream could not be prepared");
    return;
  }
  Expect = VpPcmExpected(1920u, 1080u);
  if (Expect == NULL) {
    Test(Name, 0, "malloc failed for the expected NV12");
    free(Key);
    free(SkipBuf);
    VpPlanReset(Plan);
    return;
  }
  what = VpDecSetBuild(V, &S, 1920u, 1080u, VP_DEC_LAYERS_MAX, 0, &hr);
  if ((what == NULL) && (VpD3d11DecodeFrame(V, S.dec, S.view[Last], &Plan->Frame[0], &hr, &what) != 0)) {
    D3D11_MAPPED_SUBRESOURCE m;
    const uint8_t *p = VpD3d11CopyMapRead(V, S.tex, Last, S.staging, &m, &hr);
    size_t mm = 0u;

    if (p == NULL) {
      what = "array layer 16 could not be copied to the staging texture and mapped";
    } else {
      if (VpD3d11Nv12BytesEqual(p, m.RowPitch, 1920u, 1080u, Expect, &mm) == 0) {
        Info("%s: layer %u differs from the expected NV12 at packed byte %u", Name, (unsigned)Last, (unsigned)mm);
        if ((V->SaveDir != NULL) && (V->SaveDir[0] != '\0') && (V->anyAdapter == 0)) {
          (void)VpD3d11SaveNv12(V->SaveDir, Name, 0u, p, (UINT)m.RowPitch, 1920u, 1080u);
        }
        mismatch = 1;
      } else {
        Info("%s: layer %u equals the expected NV12 (surface index %u)", Name, (unsigned)Last,
             (unsigned)VpD3d11FrameLayer(&Plan->Frame[0]));
      }
      V->context->lpVtbl->Unmap(V->context, (ID3D11Resource *)S.staging, 0u);
    }
  }
  VpDecSetFree(&S);
  free(Expect);
  free(Key);
  free(SkipBuf);
  VpPlanReset(Plan);

  if (what != NULL) {
    VpUnbuilt(V, Name, hr, what);
  } else if (mismatch != 0) {
    VpDecMismatch(V, Name);
  } else {
    Test(Name, 1, "");
  }
}

/* dec_separate：每帧一个单层 NV12 纹理与它自己的输出视图（层号恒为 0，与表面号不同），逐帧比 CRC32。 */
static void
VpDecSeparate(VP_D3D11 *V)
{
  const char *Name = "dec_separate";
  const VDV_SEGMENT *Seg = &k_vdv_segments[0];
  VP_PLAN *Plan = &g_plans[VP_MAX_PLANS - 1u];
  ID3D11VideoDecoder *dec = NULL;
  ID3D11Texture2D *staging = NULL;
  ID3D11Texture2D *texes[VP_MAX_FRAMES];
  ID3D11VideoDecoderOutputView *views[VP_MAX_FRAMES];
  HRESULT     hr = S_OK;
  UINT        Frame;
  const char *what = NULL;
  const char *broken = NULL;
  int         mismatch = 0;

  memset(texes, 0, sizeof(texes));
  memset(views, 0, sizeof(views));
  if (VpVectorPrepare(Plan, Seg) == 0) {
    Test(Name, 0, "the vector segment could not be parsed");
    return;
  }
  dec = VpD3d11BuildDecoder(V, Seg->Width, Seg->Height, &hr, NULL);
  if (dec == NULL) {
    what = "the H.264 decoder could not be created (GetVideoDecoderConfig or CreateVideoDecoder)";
  }
  if (what == NULL) {
    staging = VpD3d11Staging(V, Seg->Width, Seg->Height, &hr);
    if (staging == NULL) {
      what = "the staging NV12 texture could not be created";
    }
  }
  for (Frame = 0u; (what == NULL) && (Frame < Plan->FrameCount); Frame++) {
    texes[Frame] = VpD3d11DecTexture(V, Seg->Width, Seg->Height, 1u, 0, &hr);
    if (texes[Frame] == NULL) {
      what = "a single-layer NV12 texture with D3D11_BIND_DECODER could not be created";
      break;
    }
    views[Frame] = VpD3d11OutView(V, texes[Frame], 0u, &hr);
    if (views[Frame] == NULL) {
      what = "the decoder output view on a single-layer texture could not be created";
    }
  }
  for (Frame = 0u; (what == NULL) && (broken == NULL) && (Frame < Plan->FrameCount); Frame++) {
    D3D11_MAPPED_SUBRESOURCE m;
    const uint8_t *p;
    uint32_t expCrc = 0u;
    uint32_t disp = 0u;
    uint32_t got;

    if (VpVectorCrc(Seg, Frame, &expCrc, &disp) == 0) {
      broken = "the vector header has no frame with this decode index";
      break;
    }
    if (VpD3d11DecodeFrame(V, dec, views[Frame], &Plan->Frame[Frame], &hr, &what) == 0) {
      break;
    }
    p = VpD3d11CopyMapRead(V, texes[Frame], 0u, staging, &m, &hr);
    if (p == NULL) {
      what = "the decoded single-layer texture could not be copied to the staging texture and mapped";
      break;
    }
    got = VpD3d11Nv12Crc(p, m.RowPitch, Seg->Width, Seg->Height);
    Info("%s: frame %u (its own texture, surface index %u) crc 0x%08X expected 0x%08X", Name, (unsigned)Frame,
         (unsigned)VpD3d11FrameLayer(&Plan->Frame[Frame]), (unsigned)got, (unsigned)expCrc);
    if (got != expCrc) {
      if ((V->SaveDir != NULL) && (V->SaveDir[0] != '\0') && (V->anyAdapter == 0)) {
        (void)VpD3d11SaveNv12(V->SaveDir, Name, Frame, p, (UINT)m.RowPitch, Seg->Width, Seg->Height);
      }
      mismatch = 1;
    }
    V->context->lpVtbl->Unmap(V->context, (ID3D11Resource *)staging, 0u);
  }

  for (Frame = 0u; Frame < VP_MAX_FRAMES; Frame++) {
    if (views[Frame] != NULL) { views[Frame]->lpVtbl->Release(views[Frame]); }
    if (texes[Frame] != NULL) { texes[Frame]->lpVtbl->Release(texes[Frame]); }
  }
  if (staging != NULL) { staging->lpVtbl->Release(staging); }
  if (dec != NULL) { dec->lpVtbl->Release(dec); }
  VpPlanReset(Plan);

  if (broken != NULL) {
    Test(Name, 0, broken);
  } else if (what != NULL) {
    VpUnbuilt(V, Name, hr, what);
  } else if (mismatch != 0) {
    VpDecMismatch(V, Name);
  } else {
    Test(Name, 1, "");
  }
}

/* dec_shared_open：第一帧解进一块 D3D11_RESOURCE_MISC_SHARED 的单层 NV12，同一适配器上的第二个设备
   OpenSharedResource 后拷到它自己的暂存，比 CRC32。每一步建不出来各写各的原因，不带着空句柄往下走。
   第二个设备读之前，先在解码的设备上读回一次：本设备的读回等这一帧解完，第二个设备对这块表面没有可等的对象。 */
static void
VpDecSharedOpen(VP_D3D11 *V)
{
  const char *Name = "dec_shared_open";
  const VDV_SEGMENT *Seg = &k_vdv_segments[0];
  VP_PLAN *Plan = &g_plans[VP_MAX_PLANS - 1u];
  VP_DECSET S;
  IDXGIResource *res = NULL;
  HANDLE hShared = NULL;
  ID3D11Device *dev2 = NULL;
  ID3D11DeviceContext *ctx2 = NULL;
  ID3D11Texture2D *opened = NULL;
  ID3D11Texture2D *staging2 = NULL;
  D3D11_MAPPED_SUBRESOURCE m;
  D3D_FEATURE_LEVEL level;
  HRESULT     hr = S_OK;
  const char *what;
  uint32_t    expCrc = 0u;
  uint32_t    disp = 0u;
  uint32_t    crc1 = 0u;
  uint32_t    crc2 = 0u;
  int         compared = 0;

  if ((VpVectorPrepare(Plan, Seg) == 0) || (VpVectorCrc(Seg, 0u, &expCrc, &disp) == 0)) {
    Test(Name, 0, "the vector segment could not be parsed");
    VpPlanReset(Plan);
    return;
  }
  /* 共享的纹理只能是单层；这一项只解第一帧（关键帧），一层够用 */
  what = VpDecSetBuild(V, &S, Seg->Width, Seg->Height, 1u, 1, &hr);
  if (what == NULL) {
    hr = S.tex->lpVtbl->QueryInterface(S.tex, &IID_IDXGIResource, (void **)&res);
    if (FAILED(hr) || (res == NULL)) {
      what = "the shared NV12 texture does not expose IDXGIResource";
    }
  }
  if (what == NULL) {
    hr = res->lpVtbl->GetSharedHandle(res, &hShared);
    if (FAILED(hr) || (hShared == NULL)) {
      what = "IDXGIResource::GetSharedHandle returned no handle for the shared NV12 texture";
    }
  }
  if (what == NULL) {
    /* 第二个设备建在同一个适配器上：共享句柄只在创建它的适配器上打得开 */
    hr = D3D11CreateDevice((IDXGIAdapter *)V->adapter, (V->adapter != NULL) ? D3D_DRIVER_TYPE_UNKNOWN
                                                                           : D3D_DRIVER_TYPE_HARDWARE,
                           NULL, 0u, NULL, 0u, D3D11_SDK_VERSION, &dev2, &level, &ctx2);
    if (FAILED(hr) || (dev2 == NULL) || (ctx2 == NULL)) {
      what = "a second D3D11 device on the same adapter could not be created";
    }
  }
  if (what == NULL) {
    hr = dev2->lpVtbl->OpenSharedResource(dev2, hShared, &IID_ID3D11Texture2D, (void **)&opened);
    if (FAILED(hr) || (opened == NULL)) {
      what = "OpenSharedResource of the shared NV12 texture on the second device failed";
    }
  }
  if ((what == NULL) && (VpD3d11DecodeFrame(V, S.dec, S.view[0], &Plan->Frame[0], &hr, &what) != 0)) {
    const uint8_t *p = VpD3d11CopyMapRead(V, S.tex, 0u, S.staging, &m, &hr);

    if (p == NULL) {
      what = "the decoded shared texture could not be copied to the staging texture and mapped on the decoding device";
    } else {
      crc1 = VpD3d11Nv12Crc(p, m.RowPitch, Seg->Width, Seg->Height);
      V->context->lpVtbl->Unmap(V->context, (ID3D11Resource *)S.staging, 0u);
    }
  }
  if (what == NULL) {
    D3D11_TEXTURE2D_DESC td;

    memset(&td, 0, sizeof(td));
    td.Width = Seg->Width;
    td.Height = Seg->Height;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_NV12;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = dev2->lpVtbl->CreateTexture2D(dev2, &td, NULL, &staging2);
    if (FAILED(hr) || (staging2 == NULL)) {
      what = "the staging NV12 texture on the second device could not be created";
    }
  }
  if (what == NULL) {
    ctx2->lpVtbl->CopyResource(ctx2, (ID3D11Resource *)staging2, (ID3D11Resource *)opened);
    ctx2->lpVtbl->Flush(ctx2);
    hr = ctx2->lpVtbl->Map(ctx2, (ID3D11Resource *)staging2, 0u, D3D11_MAP_READ, 0u, &m);
    if (FAILED(hr)) {
      what = "the copy of the opened shared texture could not be mapped on the second device";
    } else {
      const uint8_t *p = (const uint8_t *)m.pData;

      crc2 = VpD3d11Nv12Crc(p, m.RowPitch, Seg->Width, Seg->Height);
      compared = 1;
      Info("%s: crc 0x%08X on the decoding device, 0x%08X on the second device, expected 0x%08X", Name,
           (unsigned)crc1, (unsigned)crc2, (unsigned)expCrc);
      if ((crc2 != expCrc) && (V->SaveDir != NULL) && (V->SaveDir[0] != '\0') && (V->anyAdapter == 0)) {
        (void)VpD3d11SaveNv12(V->SaveDir, Name, 0u, p, (UINT)m.RowPitch, Seg->Width, Seg->Height);
      }
      ctx2->lpVtbl->Unmap(ctx2, (ID3D11Resource *)staging2, 0u);
    }
  }

  if (staging2 != NULL) { staging2->lpVtbl->Release(staging2); }
  if (opened != NULL) { opened->lpVtbl->Release(opened); }
  if (ctx2 != NULL) { ctx2->lpVtbl->Release(ctx2); }
  if (dev2 != NULL) { dev2->lpVtbl->Release(dev2); }
  if (res != NULL) { res->lpVtbl->Release(res); }
  VpDecSetFree(&S);
  VpPlanReset(Plan);

  if (what != NULL) {
    VpUnbuilt(V, Name, hr, what);
  } else if ((compared == 0) || (crc2 != expCrc)) {
    VpDecMismatch(V, Name);
  } else {
    Test(Name, 1, "");
  }
}

/* dec_counters：解一段的全部帧，前后各读一次 0xE08：Done 的增加量等于提交的帧数，Fail 与 Timeout 不变。
   计数经本组按所选适配器的 LUID 打开的 KMT 设备读（VpKmtOpen）。 */
static void
VpDecCounters(APP *A, VP_D3D11 *V)
{
  const char *Name = "dec_counters";
  const VDV_SEGMENT *Seg = &k_vdv_segments[0];
  VP_PLAN *Plan = &g_plans[VP_MAX_PLANS - 1u];
  VP_DECSET S;
  rkgpu_video_state before;
  rkgpu_video_state after;
  HRESULT     hr = S_OK;
  UINT        Frame;
  const char *what;

  if (VpCountersRead(A, V, Name, "before the submissions", &before) == 0) {
    return;
  }
  if (VpVectorPrepare(Plan, Seg) == 0) {
    Test(Name, 0, "the vector segment could not be parsed");
    return;
  }
  what = VpDecSetBuild(V, &S, Seg->Width, Seg->Height, VpD3d11PlanLayers(Plan), 0, &hr);
  for (Frame = 0u; (what == NULL) && (Frame < Plan->FrameCount); Frame++) {
    UINT Layer = VpD3d11FrameLayer(&Plan->Frame[Frame]);

    (void)VpD3d11DecodeFrame(V, S.dec, S.view[(Layer < S.layers) ? Layer : 0u], &Plan->Frame[Frame], &hr, &what);
  }
  if (what != NULL) {
    VpUnbuilt(V, Name, hr, what);
  } else {
    V->context->lpVtbl->Flush(V->context);
    VpCountersWait(A, &before, (uint32_t)Plan->FrameCount);
    if (VpCountersRead(A, V, Name, "after the submissions", &after) != 0) {
      uint32_t doneDelta = after.Done - before.Done;

      Info("%s: luid=%s Done %u->%u (delta %u, frames %u), Fail %u->%u, Timeout %u->%u, Submit %u->%u, last=0x%08X",
           Name, LuidStr(A->Luid), (unsigned)before.Done, (unsigned)after.Done, (unsigned)doneDelta,
           (unsigned)Plan->FrameCount, (unsigned)before.Fail, (unsigned)after.Fail, (unsigned)before.Timeout,
           (unsigned)after.Timeout, (unsigned)before.Submit, (unsigned)after.Submit, (unsigned)after.Last);
      Test(Name, ((doneDelta == (uint32_t)Plan->FrameCount) && (after.Fail == before.Fail) &&
                  (after.Timeout == before.Timeout)) ? 1 : 0,
           "the 0xE08 counters do not match: Done must rise by the frame count, Fail and Timeout must stay "
           "(readings above)");
    }
  }
  VpDecSetFree(&S);
  VpPlanReset(Plan);
}

/* 按给定输出格式与尺寸试建解码器，只回建成与否；*Hr 是最后一步的返回值，*Step 是它的名字。 */
static int
VpDecTryCreate(VP_D3D11 *V, DXGI_FORMAT Out, UINT W, UINT H, HRESULT *Hr, const char **Step)
{
  D3D11_VIDEO_DECODER_DESC desc;
  D3D11_VIDEO_DECODER_CONFIG cfg;
  ID3D11VideoDecoder *dec = NULL;

  memset(&desc, 0, sizeof(desc));
  desc.Guid = V->h264;
  desc.SampleWidth = W;
  desc.SampleHeight = H;
  desc.OutputFormat = Out;
  memset(&cfg, 0, sizeof(cfg));
  *Step = "GetVideoDecoderConfig";
  *Hr = V->videoDev->lpVtbl->GetVideoDecoderConfig(V->videoDev, &desc, 0u, &cfg);
  if (*Hr != S_OK) {
    return 0;
  }
  *Step = "CreateVideoDecoder";
  *Hr = V->videoDev->lpVtbl->CreateVideoDecoder(V->videoDev, &desc, &cfg, &dec);
  if ((*Hr == S_OK) && (dec != NULL)) {
    dec->lpVtbl->Release(dec);
    return 1;
  }
  return 0;
}

/* dec_reject：三种应被拒的配置各一次：YUY2 输出（H.264 只收 NV12 与 P010）、奇数高度（1920x1081）、
   DecoderBeginFrame 带非空 pContentKey。
   先建一套合法的 1920x1080 对象：它建不出来时，后面的"被拒"说明不了什么，这一项按建不出来判。 */
static void
VpDecReject(VP_D3D11 *V)
{
  const char *Name = "dec_reject";
  VP_DECSET   S;
  HRESULT     hr = S_OK;
  const char *what;
  const char *step = "";
  uint8_t     key[32];
  int         r1;
  int         r2;
  int         r3;

  what = VpDecSetBuild(V, &S, 1920u, 1080u, 1u, 0, &hr);
  if (what != NULL) {
    VpDecSetFree(&S);
    VpUnbuilt(V, Name, hr, what);
    return;
  }
  r1 = (VpDecTryCreate(V, DXGI_FORMAT_YUY2, 1920u, 1088u, &hr, &step) == 0) ? 1 : 0;
  Info("%s: YUY2 output 1920x1088 rejected=%d (%s hr=0x%08lx)", Name, r1, step, (unsigned long)hr);
  r2 = (VpDecTryCreate(V, DXGI_FORMAT_NV12, 1920u, 1081u, &hr, &step) == 0) ? 1 : 0;
  Info("%s: odd height 1920x1081 rejected=%d (%s hr=0x%08lx)", Name, r2, step, (unsigned long)hr);
  memset(key, 0xAB, sizeof(key));
  if (V->anyAdapter != 0) {
    /* 别家显卡上不发这一次：Intel UHD 770 的驱动收到这把假密钥时在本进程里访问违例，整个探针随之退出；
       而带 -anyadapter 时这一项本来只记 SKIP（下面的判定） */
    r3 = 0;
    Info("%s: DecoderBeginFrame with a non-null pContentKey is not sent with -anyadapter (a foreign driver may "
         "crash the process on it)", Name);
  } else {
    hr = V->videoCtx->lpVtbl->DecoderBeginFrame(V->videoCtx, S.dec, S.view[0], (UINT)sizeof(key), key);
    r3 = FAILED(hr) ? 1 : 0;
    if (r3 == 0) {
      (void)V->videoCtx->lpVtbl->DecoderEndFrame(V->videoCtx, S.dec);
    }
    Info("%s: DecoderBeginFrame with a %u-byte pContentKey rejected=%d (hr=0x%08lx)", Name, (unsigned)sizeof(key), r3,
         (unsigned long)hr);
  }
  VpDecSetFree(&S);

  if ((r1 != 0) && (r2 != 0) && (r3 != 0)) {
    Test(Name, 1, "");
  } else if (V->anyAdapter != 0) {
    Skip(Name, "a foreign GPU accepted a configuration expected to be rejected (YUY2 output / odd height / content "
               "key); the rejection judgment applies to this driver");
  } else {
    Test(Name, 0, "a configuration that must be rejected (YUY2 output / odd height / non-null pContentKey) was "
                  "accepted (readings above)");
  }
}

/* dec_loop：建一套、解一帧、拆掉，50 次。每轮打印纹理与视图的引用数、本进程的私有字节数与句柄数。
   建得出来只打印读数，不计 pass 也不计 fail；建不出来或这一帧交不进去按 VpUnbuilt 判。 */
static void
VpDecLoop(VP_D3D11 *V)
{
  const char *Name = "dec_loop";
  const VDV_SEGMENT *Seg = &k_vdv_segments[0];
  VP_PLAN *Plan = &g_plans[VP_MAX_PLANS - 1u];
  HRESULT     hr = S_OK;
  const char *what = NULL;
  unsigned long long priv0 = 0ull;
  unsigned long long priv = 0ull;
  unsigned long handles0 = 0ul;
  unsigned long handles = 0ul;
  UINT        layers;
  int         round;

  if (VpVectorPrepare(Plan, Seg) == 0) {
    Test(Name, 0, "the vector segment could not be parsed");
    return;
  }
  layers = VpD3d11PlanLayers(Plan);
  VpProcReading(&priv0, &handles0);
  Info("%s: create/decode/destroy x50, %ux%u, %u layer(s); prints readings only, no pass/fail when every round "
       "builds (before: private bytes %llu, handles %lu)", Name, (unsigned)Seg->Width, (unsigned)Seg->Height,
       (unsigned)layers, priv0, handles0);
  for (round = 0; (round < 50) && (what == NULL); round++) {
    VP_DECSET S;

    what = VpDecSetBuild(V, &S, Seg->Width, Seg->Height, layers, 0, &hr);
    if ((what == NULL) && (VpD3d11DecodeFrame(V, S.dec, S.view[0], &Plan->Frame[0], &hr, &what) != 0)) {
      ULONG rcTex;
      ULONG rcView;

      V->context->lpVtbl->Flush(V->context);
      rcTex = S.tex->lpVtbl->AddRef(S.tex);         /* AddRef 回增后的引用数；随即 Release 抵消 */
      (void)S.tex->lpVtbl->Release(S.tex);
      rcView = S.view[0]->lpVtbl->AddRef(S.view[0]);
      (void)S.view[0]->lpVtbl->Release(S.view[0]);
      VpProcReading(&priv, &handles);
      Info("%s: round %d refcount tex=%lu view=%lu private bytes %llu handles %lu", Name, round,
           (unsigned long)rcTex, (unsigned long)rcView, priv, handles);
    }
    VpDecSetFree(&S);
    if (what != NULL) {
      Info("%s: stopped in round %d", Name, round);
    }
  }
  VpPlanReset(Plan);
  if (what != NULL) {
    VpUnbuilt(V, Name, hr, what);
    return;
  }
  V->context->lpVtbl->Flush(V->context);
  VpProcReading(&priv, &handles);
  Info("%s: 50 rounds completed; private bytes %llu -> %llu (%+lld), handles %lu -> %lu", Name, priv0, priv,
       (long long)(priv - priv0), handles0, handles);
}

/* 取 H.264 profile GUID（建解码器用）。回 1 = 找到，0 = 没有报 H.264。 */
static int
VpD3d11GrabH264(VP_D3D11 *V)
{
  UINT count = 0u;
  UINT i;

  count = V->videoDev->lpVtbl->GetVideoDecoderProfileCount(V->videoDev);
  V->haveH264 = 0;
  for (i = 0u; i < count; i++) {
    GUID g;
    if ((V->videoDev->lpVtbl->GetVideoDecoderProfile(V->videoDev, i, &g) == S_OK) && (VpIsH264Profile(&g) != 0)) {
      V->h264 = g;
      V->haveH264 = 1;
      return 1;
    }
  }
  if (V->expectOn != 0) {
    V->h264 = k_vpH264Full;   /* 没枚举到但期望有：退回 Full 供建解码器尝试 */
  }
  return 0;
}

/* -d3d11dec 的 VP9 三项，定义在 vdecprobe_d3d11_vp9.h（本头之后包含）。 */
static void VpDecVp9Array (VP_D3D11 *V);
static void VpDecVp9Separate (VP_D3D11 *V);
static void VpDecVp9Counters (APP *A, VP_D3D11 *V);
/* -d3d11dec 的 HEVC 四项与 VP9 profile 2 一项，定义在 vdecprobe_d3d11_hevc.h（本头之后包含）。 */
static void VpDecHevcItems (APP *A, VP_D3D11 *V);
/* -d3d11dec 的 AV1 各项，定义在 vdecprobe_d3d11_av1.h（本头之后包含）。 */
static void VpDecAv1Array (VP_D3D11 *V, int Expect);
static void VpDecAv1Separate (VP_D3D11 *V, int Expect);
static void VpDecAv110bit (VP_D3D11 *V, int Expect);
static void VpDecAv1Counters (APP *A, VP_D3D11 *V, int Expect);

/* -d3d11dec 主入口：选适配器、建设备、按所选适配器的 LUID 开 KMT 设备、取 profile、跑七项。
   之后跑 VP9 三项、HEVC 四项、dec_vp9p2_build 与 AV1 各项：它们各自找自己的 profile，与 H.264 有无无关。 */
void
VpRunD3d11Dec (APP *A, int anyAdapter, int expectOn)
{
  static const char *k_all[19] = { "dec_array", "dec_array_last", "dec_separate", "dec_shared_open",
                                   "dec_counters", "dec_reject", "dec_loop",
                                   "dec_vp9_array", "dec_vp9_separate", "dec_vp9_counters",
                                   "dec_hevc_array", "dec_hevc_separate", "dec_hevc_main10", "dec_hevc_counters",
                                   "dec_vp9p2_build",
                                   "dec_av1_array", "dec_av1_separate", "dec_av1_10bit", "dec_av1_counters" };
  VP_D3D11 V;
  const char *Why = NULL;
  int i;

  memset(&V, 0, sizeof(V));
  V.expectOn = expectOn;
  V.expectHevc = A->ExpectHevc;
  V.anyAdapter = anyAdapter;
  V.SaveDir = (A->SaveDir[0] != '\0') ? A->SaveDir : NULL;

  if (VpD3d11Open(&V, "-d3d11dec", &Why) == 0) {
    for (i = 0; i < 19; i++) {
      Skip(k_all[i], Why);
    }
    VpD3d11Close(&V);
    return;
  }
  if (VpD3d11GrabH264(&V) == 0) {
    /* 没有 H.264 profile 就建不出 H.264 解码器。期望有（-expect-h264 on）而且是本驱动时，这是七项各自的
       失败；-expect-h264 off 与 -anyadapter 下没有可判的对象。VP9 三项与 H.264 有无无关，仍照常运行。 */
    UINT count = V.videoDev->lpVtbl->GetVideoDecoderProfileCount(V.videoDev);

    Info("decoder: no H.264 decode profile among the %u reported profile(s)", (unsigned)count);
    for (i = 0; i < 7; i++) {
      if ((anyAdapter == 0) && (expectOn != 0)) {
        Test(k_all[i], 0, "no H.264 decode profile is reported, so no decoder can be built (the H.264 switch is off "
                          "or the driver does not report the profile; with the switch off pass -expect-h264 off)");
      } else {
        Skip(k_all[i], "no H.264 decode profile is reported on this GPU: no decoder can be built");
      }
    }
    VpKmtOpen(A, &V);
    VpDecVp9Array(&V);
    VpDecVp9Separate(&V);
    VpDecVp9Counters(A, &V);
    VpDecHevcItems(A, &V);
    VpDecAv1Array(&V, A->ExpectAv1);
    VpDecAv1Separate(&V, A->ExpectAv1);
    VpDecAv110bit(&V, A->ExpectAv1);
    VpDecAv1Counters(A, &V, A->ExpectAv1);
    VpKmtClose(A, &V);
    VpD3d11Close(&V);
    return;
  }

  VpKmtOpen(A, &V);
  VpDecArray(&V);
  VpDecArrayLast(&V);
  VpDecSeparate(&V);
  VpDecSharedOpen(&V);
  VpDecCounters(A, &V);
  VpDecReject(&V);
  VpDecLoop(&V);
  VpDecVp9Array(&V);
  VpDecVp9Separate(&V);
  VpDecVp9Counters(A, &V);
  VpDecHevcItems(A, &V);
  VpDecAv1Array(&V, A->ExpectAv1);
  VpDecAv1Separate(&V, A->ExpectAv1);
  VpDecAv110bit(&V, A->ExpectAv1);
  VpDecAv1Counters(A, &V, A->ExpectAv1);
  VpKmtClose(A, &V);
  VpD3d11Close(&V);
}

#endif /* VDECPROBE_D3D11_H */
