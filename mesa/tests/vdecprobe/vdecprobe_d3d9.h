/*
 * vdecprobe_d3d9.h：-d3d9caps、-d3d9dec 与 -d3d9mf 三组，以及 D3D9 各组共用的部分
 * （按序号选 D3D9 适配器、建不显示的窗口化设备、取 IDirectXVideoDecoderService、
 * 建解码表面与解码器、一帧的提交、只读读回、按所选适配器的 LUID 读 0xE08）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-VDEC
 *
 * 三组只在显式给出开关时运行，不进缺省组；经 D3D9 运行时访问设备，窗口不显示
 * （不调用 ShowWindow），后备缓冲 1×1，屏幕上不绘制任何内容。
 *
 * -d3d9mf 把本设备交给系统 Media Foundation 的 H.264 解码器
 * （CLSID_CMSH264DecoderMFT）：DXVA2CreateDirect3DDeviceManager9 建设备管理器、
 * ResetDevice 交进本设备、MFT_MESSAGE_SET_D3D_MANAGER 交给解码器；解码器经设备
 * 管理器自己建解码表面，输出样本的缓冲能 QueryInterface 出 IDirect3DSurface9，
 * 探针只读 Lock 该表面按向量逐帧比 CRC32。
 *
 * 选适配器：缺省按公共选法 adpick_select（tests/common/adapterpick.h，与 D3D11 一侧
 * 相同）选本驱动的适配器；给出 -adapter <序号> 时用枚举里的第 <序号> 个（电脑上有两块
 * 显卡时换另一块）。用的适配器的 LUID 与选法选中的不同时，建不出来的对象与不符的输出记 SKIP 并写原因：
 * 那是在别的显卡上核对探针本身，别家显卡的取值不是探针的结论。
 *
 * 期望的解码 GUID 表由 0xE08 VIDEO_STATE 的节点状态与三个开关推出（纯函数
 * Vpd9CapsWant，与 D3D11 一侧 BuildProfilePlan 同一组条件）。0xE08 经
 * D3DKMTEscape 发，要 KMT 的适配器句柄；D3D9 运行时不把它的句柄交给应用，
 * 因此按所选适配器的 LUID 另开一个 KMT 适配器、建一个 KMT 设备（vdecprobe_d3d11.h 的
 * KmtOpenByLuid，与 D3D11 各组同一份），只用来发 Escape，组结束时销毁并关闭。
 *
 * 本文件是 vdecprobe.c 的一部分：在 vdecprobe.c 的入口段、vdecprobe_d3d11.h 与
 * 各向量头之后包含，直接用其中的 Test/Info/Skip 计数、VpVectorPrepare、
 * VpVectorCrc、VpD3d11PlanLayers、VpD3d11FrameLayer、VpdCrcUpdate 与各向量表；
 * -d3d9mf 的解码与判定走 vdecprobe_mf.h 的公共 MF 流程（MfOneSeg、MfCounters），
 * 本文件只写 D3D9 一侧的回调（设备管理器、从输出样本读回表面）。
 * 预期一个解码 profile 都不报时（-expect-video off，或期望表为空），GetDecoderDeviceGuids 的失败与 0 个
 * 同样接受：D3D9 运行时在驱动报 0 个时自己返回 E_FAIL（Vpd9GuidsJudge）。
 *
 * 不单独编译。纯逻辑一段（VPD9_PURE 之前的部分）另由 vdecprobe_test_probe.c 定义
 * VDECPROBE_D3D9_PURE 后单独包含，做期望 GUID 表、AV1 期望、GetDecoderDeviceGuids 的判定与读回几何的
 * 逐项单测。
 */
#ifndef VDECPROBE_D3D9_H
#define VDECPROBE_D3D9_H

/* ============================================================================================================
 * 纯逻辑：期望的解码 GUID 表
 *
 * 输入是 0xE08 VIDEO_STATE 的前五项（与内核 rkgpu_video_state 的布局相同）与三个开关。
 * 判定与 D3D11 一侧的 BuildProfilePlan 同一组条件：
 *   · 节点 1（VDPU381：H.264、HEVC、VP9）可用 = 读数被认、VideoEnable = 1、
 *     Running = 1 且 Nodes 不少于 2；
 *   · 节点 2（VDPU981：AV1）可用 = 节点 1 可用、版本 2 及以上且 Nodes 不少于 3；
 *   · H.264 与 HEVC 两个 profile 另要各自的专利开关打开；VP9 没有开关；
 *   · AV1 给了 on 才要求；ExpectAv1 为 -1 时不要求也不禁止（Optional）。不给 -expect-av1 时，探针启动时
 *     先按节点元数据的名字推出 on 或 off（VpAv1ExpectFromNodes），只有元数据查不到时 ExpectAv1 才保持 -1。
 * ============================================================================================================ */

typedef struct {
  uint32_t Size;
  uint32_t Version;
  uint32_t Nodes;
  uint32_t VideoEnable;
  uint32_t Running;
} VPD9_VIDEOSTATE;

enum {
  VPD9_PROFILE_H264 = 0,     /* DXVA2_ModeH264_E */
  VPD9_PROFILE_HEVC_MAIN,    /* DXVA2_ModeHEVC_VLD_Main */
  VPD9_PROFILE_HEVC_MAIN10,  /* DXVA2_ModeHEVC_VLD_Main10 */
  VPD9_PROFILE_VP9_P0,       /* DXVA2_ModeVP9_VLD_Profile0 */
  VPD9_PROFILE_VP9_P2,       /* DXVA2_ModeVP9_VLD_10bit_Profile2 */
  VPD9_PROFILE_AV1,          /* DXVA_ModeAV1_VLD_Profile0 */
  VPD9_PROFILE_COUNT
};

#define VPD9_BIT(Index) (1u << (unsigned)(Index))

/* 0xE08 出参的两种版本：版本 1 恰 64 字节，版本 2 及以上不少于 104 字节（以后的版本只在末尾追加）。
   与 D3D11 一侧 VideoCaps.h 的 VideoStateAbiOk 同一判法。 */
static int
Vpd9StateAbiOk (const VPD9_VIDEOSTATE *St)
{
  if (St->Version == 1u) {
    return (St->Size == 64u) ? 1 : 0;
  }
  return ((St->Version >= 2u) && (St->Size >= 104u)) ? 1 : 0;
}

/* 节点 1 可用。 */
static int
Vpd9Node1 (const VPD9_VIDEOSTATE *St)
{
  if (Vpd9StateAbiOk (St) == 0) {
    return 0;
  }
  if ((St->VideoEnable != 1u) || (St->Running != 1u)) {
    return 0;
  }
  return (St->Nodes >= 2u) ? 1 : 0;
}

/* 节点 2 可用（AV1）。 */
static int
Vpd9Node2 (const VPD9_VIDEOSTATE *St)
{
  if ((Vpd9Node1 (St) == 0) || (St->Version < 2u)) {
    return 0;
  }
  return (St->Nodes >= 3u) ? 1 : 0;
}

/* 期望报出的解码 profile：Want 是必须报出的位图，Optional 是允许报出、不要求也不禁止的位图
   （AV1 未给 -expect-av1 时）。其余位都不应报出。ExpectH264、ExpectHevc 取 0 或 1；
   ExpectAv1 取 1（on）、0（off）或 -1（未给）。 */
static void
Vpd9CapsWant (const VPD9_VIDEOSTATE *St, int ExpectH264, int ExpectHevc, int ExpectAv1,
              uint32_t *Want, uint32_t *Optional)
{
  uint32_t W = 0u;
  uint32_t O = 0u;

  if (Vpd9Node1 (St) != 0) {
    if (ExpectH264 != 0) {
      W |= VPD9_BIT (VPD9_PROFILE_H264);
    }
    if (ExpectHevc != 0) {
      W |= VPD9_BIT (VPD9_PROFILE_HEVC_MAIN) | VPD9_BIT (VPD9_PROFILE_HEVC_MAIN10);
    }
    W |= VPD9_BIT (VPD9_PROFILE_VP9_P0) | VPD9_BIT (VPD9_PROFILE_VP9_P2);
  }
  if (Vpd9Node2 (St) != 0) {
    if (ExpectAv1 > 0) {
      W |= VPD9_BIT (VPD9_PROFILE_AV1);
    } else if (ExpectAv1 < 0) {
      O |= VPD9_BIT (VPD9_PROFILE_AV1);
    }
  }
  *Want = W;
  *Optional = O;
}

/* 该 profile 收不收 NV12 / P010 作解码目标：8 位的 profile 只 NV12，10 位的只 P010；
   H.264 一个 VLD GUID 覆盖 High 与 High 10、AV1 一个 profile 覆盖两种位深，这两个两种都收
   （与驱动 GETDECODERTFORMATS 的报法、公共层 VideoCaps.h 的 PROFILE_TABLE 相同）。 */
static int
Vpd9ProfileNv12 (unsigned Index)
{
  return (Index == (unsigned)VPD9_PROFILE_HEVC_MAIN10) || (Index == (unsigned)VPD9_PROFILE_VP9_P2) ? 0 : 1;
}

static int
Vpd9ProfileP010 (unsigned Index)
{
  return (Index == (unsigned)VPD9_PROFILE_HEVC_MAIN) || (Index == (unsigned)VPD9_PROFILE_VP9_P0) ? 0 : 1;
}

/* 该 profile 的解码配置应有的 ConfigBitstreamRaw：H.264 交短片格式的片控制（DXVA_Slice_H264_Short），
   取 2；HEVC、VP9 与 AV1 交整帧的片控制或 tile 表，取 1。与 D3D11 一侧同一份取值。 */
static unsigned
Vpd9ProfileConfigRaw (unsigned Index)
{
  return (Index == (unsigned)VPD9_PROFILE_H264) ? 2u : 1u;
}

static const char *
Vpd9ProfileName (unsigned Index)
{
  static const char *k_name[VPD9_PROFILE_COUNT] = {
    "H.264", "HEVC Main", "HEVC Main10", "VP9 Profile 0", "VP9 Profile 2", "AV1 Main"
  };

  return (Index < (unsigned)VPD9_PROFILE_COUNT) ? k_name[Index] : "?";
}

/* -d3d9mf 读回一个输出表面的几何：逻辑尺寸是 W × H，表面的描述尺寸是 DescW × DescH。
   回 1 = 表面不小于逻辑尺寸，*ChromaRow 是色度平面的起始行；回 0 = 表面比逻辑尺寸小，
   读不回来，*ChromaRow 写 0。色度起始行取表面的高度：解码器按自己的对齐建表面（电脑实测
   320×240 的码流给出 320×240 的表面，`-d3d11mf` 的纹理则是 320×256），NV12 的色度平面从
   "表面高度 × 行距"起。 */
static int
Vpd9MfReadGeom (unsigned W, unsigned H, unsigned DescW, unsigned DescH, unsigned *ChromaRow)
{
  *ChromaRow = 0u;
  if ((W == 0u) || (H == 0u) || (DescW < W) || (DescH < H)) {
    return 0;
  }
  *ChromaRow = DescH;
  return 1;
}

/* ============================================================================================================
 * 纯逻辑：AV1 期望与 GetDecoderDeviceGuids 的判定
 * ============================================================================================================ */

/* 一个节点的元数据：KMTQAITYPE_NODEMETADATA 的 FriendlyName（UTF-8）与 EngineType。 */
typedef struct {
  const char *Name;
  uint32_t    EngineType;
} VPD_NODE;

/* DXGK_ENGINE_TYPE_VIDEO_DECODE 的取值 [SDK: shared/d3dkmdt.h]。纯逻辑段不包含 SDK 头，按值写。 */
#define VPD_ENGINE_VIDEO_DECODE 2u

/* 不给 -expect-av1 时 AV1 是否应当报出：节点表里有名字为 VDPU981、引擎类型为视频解码的节点才期望报出。
   与驱动按节点名找视频单元同一条规则；节点个数不参与（AV1 关、编码开时节点个数与 AV1 开、编码关时相同）。
   D3D11 与 D3D9 两侧共用。回 1 = 期望报出；0 = 期望不报。 */
static int
VpAv1ExpectFromNodes (const VPD_NODE *Nodes, unsigned Count)
{
  unsigned i;

  for (i = 0u; i < Count; i++) {
    if ((Nodes[i].Name != NULL) && (strcmp (Nodes[i].Name, "VDPU981") == 0) &&
        (Nodes[i].EngineType == VPD_ENGINE_VIDEO_DECODE)) {
      return 1;
    }
  }
  return 0;
}

/* GetDecoderDeviceGuids 的结果怎么用（d9_caps_guids、d9_caps_formats、d9_caps_config 与 -d3d9dec 的报出核对）。 */
enum {
  VPD9_GUIDS_USE = 0,   /* 照返回的列表判 */
  VPD9_GUIDS_NONE = 1,  /* 预期一个 profile 都不报，运行时回答失败或 0 个：d9_caps_guids 通过，依赖列表的项 SKIP */
  VPD9_GUIDS_FAIL = 2   /* 预期有 profile 报出而调用失败：判失败 */
};

/* ExpectNone：预期一个解码 profile 都不报（-expect-video off，或按 VIDEO_STATE 与开关推出的期望表为空）。
   Hr 是 GetDecoderDeviceGuids 的返回值，Count 是成功时的个数。D3D9 运行时在驱动报 0 个时自己返回
   E_FAIL（0x80004005）[开发板]，应用（Media Foundation、ffmpeg）对失败与 0 个同样放弃硬件解码，
   因此预期全不报时两种结果都接受。 */
static int
Vpd9GuidsJudge (int ExpectNone, long Hr, unsigned Count)
{
  if (ExpectNone != 0) {
    return ((Hr != 0) || (Count == 0u)) ? VPD9_GUIDS_NONE : VPD9_GUIDS_USE;
  }
  return (Hr != 0) ? VPD9_GUIDS_FAIL : VPD9_GUIDS_USE;
}

#ifndef VDECPROBE_D3D9_PURE

/* ============================================================================================================
 * 设备部分
 * ============================================================================================================ */

/* initguid.h 必须排在接口头之前：让下面的 IID_IDirectXVideoDecoderService 等符号在本翻译单元里真正定义
   （vdecprobe_d3d11.h 已经为 D3D11 的 IID 做过一次，这里为 D3D9 的再做一次；clang 的 C 模式没有 __uuidof，
   导入库不给出这些 IID）。dxva2api.h 的 D3D9 接口只在 _D3D9_H_ 已定义时展开，d3d9.h 必须排在它前面。 */
#include <initguid.h>
#include <d3d9.h>
#include <dxva2api.h>

/* 解码目标的两种 FOURCC：D3D9 的公开头里没有这两个名字（D3DDDIFMT 的那一套是 DDI 侧），
   应用层按 FOURCC 写。 */
#define VPD9_FMT_NV12 ((D3DFORMAT)MAKEFOURCC ('N', 'V', '1', '2'))
#define VPD9_FMT_P010 ((D3DFORMAT)MAKEFOURCC ('P', '0', '1', '0'))

/* -d3d9mf 用到的两个 GUID 按值写一份：d3d9.h 的 DEFINE_GUID 只在 initguid.h 之后包含时才定义符号，
   而 d3d9.h 在 vdecprobe.c 的入口段已经包含过一次（include 守卫使这里的第二次包含不展开）；
   MR_BUFFER_SERVICE 的值定义在 evr.h，mfapi.h 只声明它。
   IID_IDirect3DSurface9 = {0CFBAF3A-9FF6-429A-99B3-A2796AF8B89B} [SDK: shared/d3d9.h]；
   MR_BUFFER_SERVICE = {A562248C-9AC6-4FFC-9FBA-3AF8F8AD1A4D} [SDK: um/evr.h]。 */
static const GUID k_vpd9IidSurface9 = { 0x0cfbaf3au, 0x9ff6u, 0x429au,
                                        { 0x99u, 0xb3u, 0xa2u, 0x79u, 0x6au, 0xf8u, 0xb8u, 0x9bu } };
static const GUID k_vpd9MRBufferService = { 0xa562248cu, 0x9ac6u, 0x4ffcu,
                                            { 0x9fu, 0xbau, 0x3au, 0xf8u, 0xf8u, 0xadu, 0x1au, 0x4du } };

/* 六个解码 profile 的 GUID，字节按 GUID 的内存布局（Data1、Data2、Data3 小端，Data4 原样）。
   值与 D3D11 一侧 PROFILE_TABLE 的六个 GUID 相同 [SDK: um/dxva2api.h]、
   [SDK: um/dxva.h]。 */
static const uint8_t k_vpd9Guid[VPD9_PROFILE_COUNT][16] = {
  /* DXVA2_ModeH264_E = DXVA_ModeH264_VLD_NoFGT：1b81be68-a0c7-11d3-b984-00c04f2e73c5 */
  { 0x68, 0xbe, 0x81, 0x1b, 0xc7, 0xa0, 0xd3, 0x11, 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 },
  /* DXVA2_ModeHEVC_VLD_Main：5b11d51b-2f4c-4452-bcc3-09f2a1160cc0 */
  { 0x1b, 0xd5, 0x11, 0x5b, 0x4c, 0x2f, 0x52, 0x44, 0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0 },
  /* DXVA2_ModeHEVC_VLD_Main10：107af0e0-ef1a-4d19-aba8-67a163073d13 */
  { 0xe0, 0xf0, 0x7a, 0x10, 0x1a, 0xef, 0x19, 0x4d, 0xab, 0xa8, 0x67, 0xa1, 0x63, 0x07, 0x3d, 0x13 },
  /* DXVA2_ModeVP9_VLD_Profile0：463707f8-a1d0-4585-876d-83aa6d60b89e */
  { 0xf8, 0x07, 0x37, 0x46, 0xd0, 0xa1, 0x85, 0x45, 0x87, 0x6d, 0x83, 0xaa, 0x6d, 0x60, 0xb8, 0x9e },
  /* DXVA2_ModeVP9_VLD_10bit_Profile2：a4c749ef-6ecf-48aa-8448-50a7a1165ff7 */
  { 0xef, 0x49, 0xc7, 0xa4, 0xcf, 0x6e, 0xaa, 0x48, 0x84, 0x48, 0x50, 0xa7, 0xa1, 0x16, 0x5f, 0xf7 },
  /* DXVA_ModeAV1_VLD_Profile0：b8be4ccb-cf53-46ba-8d59-d6b8a6da5d2a */
  { 0xcb, 0x4c, 0xbe, 0xb8, 0x53, 0xcf, 0xba, 0x46, 0x8d, 0x59, 0xd6, 0xb8, 0xa6, 0xda, 0x5d, 0x2a },
};

/* 解码缓冲的类型与大小上限：一套解码对象最多用到四类缓冲（图像参数、量化矩阵、片控制、码流）。 */
#define VPD9_BUFS_MAX 4u
/* 一套解码对象的表面数上限：HEVC 的表面池是 17 层，AV1 与 VP9 是 10 层，H.264 的层数按计划算。 */
#define VPD9_SURFACES_MAX 17u

/* 一组里共享的对象与判定入参。 */
typedef struct {
  IDirect3D9Ex                 *d3d9;
  IDirect3DDevice9Ex           *dev;
  IDirectXVideoDecoderService  *svc;
  HWND                          win;
  UINT                          adapterIndex;
  D3DADAPTER_IDENTIFIER9        ident;
  LUID                          luid;
  int                           foreign;      /* 1 = 所选适配器不是本驱动：不符与建不出来记 SKIP */
  int                           deviceOk;
  VP_KMT                        kmt;          /* 读 0xE08 用的 KMT 设备（Vpd9KmtOpen）；别家显卡不开 */
  int                           stateOk;      /* 1 = 读到了 VIDEO_STATE */
  VPD9_VIDEOSTATE               state;
  int                           expectNone;   /* 1 = 预期一个解码 profile 都不报（Vpd9SetExpectNone） */
  APP                          *app;          /* KMT 句柄借用 A 的 hAdapter、hDevice */
} VPD9;

/* 一套解码对象：表面数组与解码器。 */
typedef struct {
  IDirect3DSurface9        *surf[VPD9_SURFACES_MAX];
  UINT                      count;
  IDirectXVideoDecoder     *dec;
  DXVA2_ConfigPictureDecode cfg;
  UINT                      width;
  UINT                      height;
  D3DFORMAT                 format;
} VPD9_DECSET;

static LRESULT CALLBACK
Vpd9WndProc (HWND W, UINT M, WPARAM Wp, LPARAM Lp)
{
  return DefWindowProcA (W, M, Wp, Lp);
}

/* 建一个不显示的窗口：CreateDeviceEx 要一个焦点窗口，本程序不调用 ShowWindow，
   窗口不出现，屏幕上不绘制任何内容。 */
static HWND
Vpd9Window (void)
{
  WNDCLASSA wc;

  memset (&wc, 0, sizeof (wc));
  wc.lpfnWndProc = Vpd9WndProc;
  wc.hInstance = GetModuleHandleA (NULL);
  wc.lpszClassName = "gpu-win vdecprobe d3d9 focus window";
  RegisterClassA (&wc);   /* 重复注册失败没有关系：同名类已存在，CreateWindowExA 仍用它 */
  return CreateWindowExA (0, wc.lpszClassName, "vdecprobe d3d9", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                          1, 1, NULL, NULL, wc.hInstance, NULL);
}

/* 选适配器：枚举 D3D9 的每个适配器，取说明、厂商号、LUID 与按 LUID 查到的适配器类型位
   （VpAdapterTypeBits），交给公共选法 adpick_select（tests/common/adapterpick.h：排除间接显示设备
   与不能渲染的适配器，说明含 RK3588 且厂商号为 0x50434b52 的是候选，取序号最小的），与 D3D11 一侧
   VpPickOwnAdapter 同一规则。WantIndex 不小于 0 时用 D3D9 枚举里的第 WantIndex 个；否则用选法选中的。
   foreign 取选法的结论：所用适配器的 LUID 与选法选中的那个不同即为别家（选法没选中任何一个时都算别家）。
   D3D9 给同一块 GPU 的每个显示输出各一个序号，各序号的 LUID 相同；按序号比会把本驱动的第二个输出当成别家。
   每个适配器写一行 INFO（序号、说明、厂商号、设备号、LUID、类型位与选法的理由），再写用的那个。
   回 1 = 选中；0 = 没有可用的适配器，*Why 写原因。 */
static int
Vpd9PickAdapter (VPD9 *V, int WantIndex, const char **Why)
{
  adpick_adapter         In[ADPICK_MAX_ADAPTERS];
  adpick_result          Res;
  D3DADAPTER_IDENTIFIER9 Id[ADPICK_MAX_ADAPTERS];
  LUID                   Luid[ADPICK_MAX_ADAPTERS];
  UINT                   Ordinal[ADPICK_MAX_ADAPTERS];
  HRESULT                hr;
  UINT                   n;
  UINT                   i;
  int                    count = 0;
  int                    k;
  int                    use = -1;

  hr = Direct3DCreate9Ex (D3D_SDK_VERSION, &V->d3d9);
  if ((hr != S_OK) || (V->d3d9 == NULL)) {
    V->d3d9 = NULL;
    Info ("d9_adapter: Direct3DCreate9Ex failed hr=0x%08lx", (unsigned long)hr);
    *Why = "Direct3DCreate9Ex failed (no D3D9 runtime)";
    return 0;
  }
  n = V->d3d9->lpVtbl->GetAdapterCount (V->d3d9);
  Info ("d9_adapter: %u adapter(s) enumerated", (unsigned)n);
  for (i = 0u; (i < n) && (count < ADPICK_MAX_ADAPTERS); i++) {
    UINT  Bits = 0u;
    ULONG St;

    memset (&Id[count], 0, sizeof (Id[count]));
    memset (&Luid[count], 0, sizeof (Luid[count]));
    hr = V->d3d9->lpVtbl->GetAdapterIdentifier (V->d3d9, i, 0u, &Id[count]);
    if (hr != S_OK) {
      Info ("d9_adapter: [%u] GetAdapterIdentifier failed hr=0x%08lx; not considered", (unsigned)i, (unsigned long)hr);
      continue;
    }
    hr = V->d3d9->lpVtbl->GetAdapterLUID (V->d3d9, i, &Luid[count]);
    if (hr != S_OK) {
      Info ("d9_adapter: [%u] GetAdapterLUID failed hr=0x%08lx; not considered", (unsigned)i, (unsigned long)hr);
      continue;
    }
    St = VpAdapterTypeBits (Luid[count], &Bits);
    memset (&In[count], 0, sizeof (In[count]));
    In[count].desc = Id[count].Description;
    In[count].vendor_id = (uint32_t)Id[count].VendorId;
    In[count].luid_high = (uint32_t)Luid[count].HighPart;
    In[count].luid_low = (uint32_t)Luid[count].LowPart;
    In[count].type_bits = (uint32_t)Bits;
    In[count].type_query_ok = (St == 0u) ? 1 : 0;
    In[count].type_query_status = (uint32_t)St;
    Ordinal[count] = i;
    count++;
  }
  adpick_select (In, count, &Res);
  for (k = 0; k < count; k++) {
    if (In[k].type_query_ok != 0) {
      Info ("d9_adapter: [%u] \"%s\" vendor=0x%04x device=0x%04x luid=0x%08x:0x%08x type=0x%04x: %s",
            (unsigned)Ordinal[k], Id[k].Description, (unsigned)Id[k].VendorId, (unsigned)Id[k].DeviceId,
            (unsigned)Luid[k].HighPart, (unsigned)Luid[k].LowPart, (unsigned)In[k].type_bits,
            adpick_reason_text (Res.reason[k], 1));
    } else {
      Info ("d9_adapter: [%u] \"%s\" vendor=0x%04x device=0x%04x luid=0x%08x:0x%08x type query failed nt=0x%08x: %s",
            (unsigned)Ordinal[k], Id[k].Description, (unsigned)Id[k].VendorId, (unsigned)Id[k].DeviceId,
            (unsigned)Luid[k].HighPart, (unsigned)Luid[k].LowPart, (unsigned)In[k].type_query_status,
            adpick_reason_text (Res.reason[k], 0));
    }
    if ((WantIndex >= 0) && ((UINT)WantIndex == Ordinal[k])) {
      use = k;
    }
  }
  if (WantIndex < 0) {
    use = Res.chosen;
  }
  if (use < 0) {
    if (WantIndex >= 0) {
      Info ("d9_adapter: -adapter %d is not among the %u adapter(s) enumerated (the D3D9 runtime enumerates only the "
            "adapters with a display output attached; a render-only GPU is not listed)", WantIndex, (unsigned)n);
      *Why = "no adapter with the index given with -adapter (the D3D9 runtime lists only adapters with a display output)";
    } else {
      *Why = "no adapter of this driver was found: none is RK3588 with vendor 0x50434b52, renders and is not an "
             "indirect display (reasons above; install the driver package, or give -adapter <index>)";
    }
    return 0;
  }
  V->adapterIndex = Ordinal[use];
  V->ident = Id[use];
  V->luid = Luid[use];
  V->foreign = ((Res.chosen >= 0) && (Luid[use].HighPart == Luid[Res.chosen].HighPart) &&
                (Luid[use].LowPart == Luid[Res.chosen].LowPart)) ? 0 : 1;
  Info ("d9_adapter: using [%u] \"%s\" vendor=0x%04x%s", (unsigned)V->adapterIndex, V->ident.Description,
        (unsigned)V->ident.VendorId,
        (V->foreign != 0) ? " (not the adapter the common rule picks for this driver: mismatches and unbuilt objects "
                            "are SKIP)" : "");
  return 1;
}

/* 建窗口化设备并取解码服务。打 d9_device 一行 TEST。回 1 = 建成。 */
static int
Vpd9CreateDevice (VPD9 *V)
{
  D3DPRESENT_PARAMETERS pp;
  DWORD                 flags;
  HRESULT               hr;

  V->win = Vpd9Window ();
  if (V->win == NULL) {
    Info ("d9_device: CreateWindowExA failed gle=%lu", (unsigned long)GetLastError ());
    Test ("d9_device", 0, "the focus window for CreateDeviceEx could not be created");
    return 0;
  }
  memset (&pp, 0, sizeof (pp));
  pp.Windowed = TRUE;
  pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
  pp.hDeviceWindow = V->win;
  pp.BackBufferWidth = 1u;
  pp.BackBufferHeight = 1u;
  pp.BackBufferFormat = D3DFMT_X8R8G8B8;
  pp.BackBufferCount = 1u;
  pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
  flags = D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE | D3DCREATE_MULTITHREADED;
  hr = V->d3d9->lpVtbl->CreateDeviceEx (V->d3d9, V->adapterIndex, D3DDEVTYPE_HAL, V->win, flags, &pp, NULL, &V->dev);
  if ((hr != S_OK) || (V->dev == NULL)) {
    V->dev = NULL;
    Info ("d9_device: CreateDeviceEx(adapter %u, HAL) failed hr=0x%08lx", (unsigned)V->adapterIndex, (unsigned long)hr);
    Test ("d9_device", 0, "CreateDeviceEx with D3DDEVTYPE_HAL failed (hr above)");
    return 0;
  }
  hr = DXVA2CreateVideoService ((IDirect3DDevice9 *)V->dev, &IID_IDirectXVideoDecoderService, (void **)&V->svc);
  if ((hr != S_OK) || (V->svc == NULL)) {
    V->svc = NULL;
    Info ("d9_device: DXVA2CreateVideoService failed hr=0x%08lx", (unsigned long)hr);
    Test ("d9_device", 0, "the device does not expose IDirectXVideoDecoderService (hr above)");
    return 0;
  }
  Info ("d9_device: windowed device on adapter %u, back buffer 1x1, IDirectXVideoDecoderService obtained; the window is "
        "never shown", (unsigned)V->adapterIndex);
  Test ("d9_device", 1, "");
  V->deviceOk = 1;
  return 1;
}

/* 一组的前提：选适配器、建设备、取解码服务。打 d9_adapter 与 d9_device 两行 TEST。
   回 1 = 两项都过；回 0 时 *Why 是其余各项 SKIP 的原因。收尾用 Vpd9Close。 */
static int
Vpd9Open (VPD9 *V, APP *A, int AdapterIndex, const char **Why)
{
  memset (V, 0, sizeof (*V));
  V->app = A;
  V->adapterIndex = 0u;
  if (Vpd9PickAdapter (V, AdapterIndex, Why) == 0) {
    Test ("d9_adapter", 0, *Why);
    return 0;
  }
  Test ("d9_adapter", 1, "");
  if (Vpd9CreateDevice (V) == 0) {
    *Why = "no D3D9 device or no decoder service";
    return 0;
  }
  return 1;
}

static void
Vpd9Close (VPD9 *V)
{
  if (V->svc != NULL) {
    V->svc->lpVtbl->Release (V->svc);
  }
  if (V->dev != NULL) {
    V->dev->lpVtbl->Release (V->dev);
  }
  if (V->win != NULL) {
    DestroyWindow (V->win);
  }
  if (V->d3d9 != NULL) {
    V->d3d9->lpVtbl->Release (V->d3d9);
  }
  memset (V, 0, sizeof (*V));
}

/* 按所选适配器的 LUID 另开 KMT 适配器与设备（KmtOpenByLuid），只用来发 Escape 0xE08；句柄借 A 的 hAdapter、
   hDevice（D3D9 各组与 D3DKMT 各组不在同一次运行里跑）。别家显卡不开：不向别家驱动发本驱动的 Escape。 */
static void
Vpd9KmtOpen (VPD9 *V)
{
  memset (&V->kmt, 0, sizeof (V->kmt));
  if (V->foreign != 0) {
    return;
  }
  KmtOpenByLuid (V->app, V->luid, "state", &V->kmt);
}

static void
Vpd9KmtClose (VPD9 *V)
{
  KmtClose (V->app, &V->kmt);
}

/* 读一次 0xE08 VIDEO_STATE 的前五项。回 1 = 读到并认了版本；0 = 读不到，*Why 写原因。
   版本 1 的出参是 64 字节，版本 2 是 104；这里按 104 字节要，回填不少于 64 就认。 */
static int
Vpd9ReadState (VPD9 *V, char *Why, size_t Cap)
{
  rkgpu_video_state St;
  uint32_t          OutSize = 0u;
  int32_t           Status = 0;
  NTSTATUS          Nt;

  V->stateOk = 0;
  if (V->kmt.open == 0) {
    snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE cannot be sent: no KMT adapter and device were opened on the selected "
              "adapter%s", (V->foreign != 0) ? " (it is not this driver's adapter)" : "");
    return 0;
  }
  memset (&St, 0, sizeof (St));
  Nt = EscSend (V->app, RKGPU_ESC_VIDEO_STATE, NULL, 0u, &St, (uint32_t)sizeof (St), &OutSize, &Status);
  if ((Nt != 0) || (Status != 0) || (OutSize < 64u)) {
    snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE is not readable: nt=%s envelope status=0x%08lX backfill=%u byte(s)",
              NtStr (Nt), (unsigned long)(ULONG)Status, (unsigned)OutSize);
    return 0;
  }
  V->state.Size = St.Size;
  V->state.Version = St.Version;
  V->state.Nodes = St.Nodes;
  V->state.VideoEnable = St.VideoEnable;
  V->state.Running = St.Running;
  if (Vpd9StateAbiOk (&V->state) == 0) {
    snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE reports version %u with size %u, which this probe does not accept",
              (unsigned)V->state.Version, (unsigned)V->state.Size);
    return 0;
  }
  V->stateOk = 1;
  Info ("state: VIDEO_STATE size=%u version=%u nodes=%u VideoEnable=%u Running=%u", (unsigned)V->state.Size,
        (unsigned)V->state.Version, (unsigned)V->state.Nodes, (unsigned)V->state.VideoEnable,
        (unsigned)V->state.Running);
  return 1;
}

/* 记下是否预期一个解码 profile 都不报：给了 -expect-video off，或读到了 VIDEO_STATE 且按它与开关推出的
   期望表（必须报出与允许报出的位）为空。在 Vpd9ReadState 之后调用。 */
static void
Vpd9SetExpectNone (VPD9 *V, int ExpectH264, int ExpectHevc, int ExpectAv1)
{
  uint32_t Want = 0u;
  uint32_t Optional = 0u;

  V->expectNone = (V->app->ExpectVideoOff != 0) ? 1 : 0;
  if ((V->expectNone == 0) && (V->stateOk != 0)) {
    Vpd9CapsWant (&V->state, ExpectH264, ExpectHevc, ExpectAv1, &Want, &Optional);
    V->expectNone = ((Want | Optional) == 0u) ? 1 : 0;
  }
}

/* 预期全不报、GetDecoderDeviceGuids 失败或回 0 个时，依赖 GUID 列表的一项记 SKIP，写原因与 hr。 */
static void
Vpd9GuidsSkip (const char *Name, HRESULT Hr, UINT Count)
{
  char Why[200];

  snprintf (Why, sizeof (Why), "no decoder GUID is reported (GetDecoderDeviceGuids hr=0x%08lx count=%u; no decode "
            "profile is expected)", (unsigned long)Hr, (unsigned)Count);
  Skip (Name, Why);
}

/* 建不出来的对象或一步被拒时的判定：本驱动的适配器上判 FAIL 并写原因；别家显卡上记 SKIP
   （那是在核对探针本身，显卡不支持某种对象不是探针的结论）。 */
static void
Vpd9Unbuilt (const VPD9 *V, const char *Name, HRESULT Hr, const char *What)
{
  char Why[400];

  if (Hr != S_OK) {
    snprintf (Why, sizeof (Why), "%s (hr=0x%08lx)", What, (unsigned long)Hr);
  } else {
    snprintf (Why, sizeof (Why), "%s", What);
  }
  if (V->foreign == 0) {
    Test (Name, 0, Why);
  } else {
    Skip (Name, Why);
  }
}

/* 解出但与期望不符时的判定：本驱动的适配器上判 FAIL，别家显卡上记 SKIP（别的显卡的输出不是探针的结论）。
   First 是第一处不符的读数（帧号、表面号、读到的与期望的值），写进说明。 */
static void
Vpd9Mismatch (const VPD9 *V, const char *Name, const char *First)
{
  char Why[480];

  if (V->foreign != 0) {
    snprintf (Why, sizeof (Why), "the system GPU decoded the frame(s) but the output differs from the expected one "
              "(inconclusive on a foreign GPU); first: %s", First);
    Skip (Name, Why);
  } else {
    snprintf (Why, sizeof (Why), "the decoded output differs from the expected frame; first: %s", First);
    Test (Name, 0, Why);
  }
}

/* 按 profile 的 GUID 找它在 k_vpd9Guid 里的序号；不是这六个之一时回 -1。 */
static int
Vpd9ProfileOf (const GUID *G)
{
  unsigned i;

  for (i = 0u; i < (unsigned)VPD9_PROFILE_COUNT; i++) {
    if (memcmp (G, k_vpd9Guid[i], 16u) == 0) {
      return (int)i;
    }
  }
  return -1;
}

/* 查 GetDecoderDeviceGuids 的枚举里有没有某个 profile。回 1 = 报出；0 = 没报出；
   -1 = 枚举失败，*Hr 写返回值。 */
static int
Vpd9ProfileReported (VPD9 *V, unsigned Profile, HRESULT *Hr)
{
  GUID  *Guids = NULL;
  UINT   Count = 0u;
  UINT   i;
  int    found = 0;

  *Hr = V->svc->lpVtbl->GetDecoderDeviceGuids (V->svc, &Count, &Guids);
  if (*Hr != S_OK) {
    return -1;
  }
  for (i = 0u; i < Count; i++) {
    if (memcmp (&Guids[i], k_vpd9Guid[Profile], 16u) == 0) {
      found = 1;
      break;
    }
  }
  CoTaskMemFree (Guids);
  return found;
}

/* 解码前核对 profile 是否报出：报出时回 1，调用方接着解；没报出时判定并回 0。枚举失败时：预期一个
   profile 都不报则记 SKIP 写 hr 并回 0（Vpd9GuidsJudge）；否则回 1，由建解码器写出返回值与原因并判失败。
   Switch 非 NULL 表示有依据要求这个 profile 报出（写依据，例如 `-expect-av1 on`，或 VP9 的
   "VIDEO_STATE 报节点 1 可用"）：没报出时判 FAIL，说明写依据与 VIDEO_STATE 的读数。Switch 为 NULL
   （开关为 off 或未给，或读不到 VIDEO_STATE）时记 SKIP 并写原因：没有要求它报出的依据，没有可判的对象。 */
static int
Vpd9DecRequire (VPD9 *V, unsigned Profile, const char *Name, const char *Switch)
{
  char    Why[400];
  HRESULT hr = S_OK;
  int     reported = Vpd9ProfileReported (V, Profile, &hr);

  if ((reported < 0) && (Vpd9GuidsJudge (V->expectNone, (long)hr, 0u) == VPD9_GUIDS_NONE)) {
    Vpd9GuidsSkip (Name, hr, 0u);
    return 0;
  }
  if (reported != 0) {
    return 1;
  }
  if ((Switch != NULL) && (V->foreign == 0)) {
    if (V->stateOk != 0) {
      snprintf (Why, sizeof (Why), "the %s decoder is not reported although %s: VIDEO_STATE nodes=%u "
                "VideoEnable=%u Running=%u (see the d9_caps_guids line)", Vpd9ProfileName (Profile), Switch,
                (unsigned)V->state.Nodes, (unsigned)V->state.VideoEnable, (unsigned)V->state.Running);
    } else {
      snprintf (Why, sizeof (Why), "the %s decoder is not reported although %s: VIDEO_STATE is not readable "
                "(see the d9_caps_guids line)", Vpd9ProfileName (Profile), Switch);
    }
    Test (Name, 0, Why);
  } else {
    snprintf (Why, sizeof (Why), "the %s decoder is not reported on this GPU: no decoder can be built",
              Vpd9ProfileName (Profile));
    Skip (Name, Why);
  }
  return 0;
}

/* 一个解码描述：尺寸、格式与扩展格式。Ten 非 0 时按 10 位的格式填（P010、10 位样本）。 */
static void
Vpd9VideoDesc (DXVA2_VideoDesc *D, UINT W, UINT H, D3DFORMAT Fmt)
{
  memset (D, 0, sizeof (*D));
  D->SampleWidth = W;
  D->SampleHeight = H;
  D->SampleFormat.value = 0;
  D->SampleFormat.SampleFormat = DXVA2_SampleProgressiveFrame;
  D->SampleFormat.VideoChromaSubsampling = DXVA2_VideoChromaSubsampling_MPEG2;
  D->SampleFormat.NominalRange = DXVA2_NominalRange_16_235;
  D->SampleFormat.VideoTransferMatrix = DXVA2_VideoTransferMatrix_BT709;
  D->Format = Fmt;
  D->InputSampleFreq.Numerator = 30u;
  D->InputSampleFreq.Denominator = 1u;
  D->OutputFrameFreq.Numerator = 30u;
  D->OutputFrameFreq.Denominator = 1u;
}

/* ---- -d3d9caps ---------------------------------------------------------------------------------------------- */

/* 枚举解码 GUID，与按 VIDEO_STATE 与开关推出的期望比。每一项报出的 GUID 打一行 INFO。 */
static void
Vpd9CapsGuids (VPD9 *V, int ExpectH264, int ExpectHevc, int ExpectAv1)
{
  static const char *Name = "d9_caps_guids";
  uint32_t Want = 0u;
  uint32_t Optional = 0u;
  uint32_t Got = 0u;
  uint32_t Jpeg = 0u;                        /* 报出的 JPEG GUID 个数：应为 0 */
  GUID    *Guids = NULL;
  UINT     Count = 0u;
  UINT     i;
  char     Why[640];
  HRESULT  hr;
  int      readOk = Vpd9ReadState (V, Why, sizeof (Why));

  Vpd9SetExpectNone (V, ExpectH264, ExpectHevc, ExpectAv1);
  if (readOk == 0) {
    if (V->foreign != 0) {
      Skip (Name, Why);
    } else {
      Test (Name, 0, Why);
    }
    return;
  }
  Vpd9CapsWant (&V->state, ExpectH264, ExpectHevc, ExpectAv1, &Want, &Optional);
  Info ("d9_caps_guids: -expect-h264 %s, -expect-hevc %s, -expect-av1 %s; want 0x%02x, optional 0x%02x",
        (ExpectH264 != 0) ? "on" : "off", (ExpectHevc != 0) ? "on" : "off",
        (ExpectAv1 > 0) ? "on" : (ExpectAv1 == 0) ? "off" : "not given", (unsigned)Want, (unsigned)Optional);

  hr = V->svc->lpVtbl->GetDecoderDeviceGuids (V->svc, &Count, &Guids);
  switch (Vpd9GuidsJudge (V->expectNone, (long)hr, (hr == S_OK) ? (unsigned)Count : 0u)) {
  case VPD9_GUIDS_NONE:
    Info ("d9_caps_guids: GetDecoderDeviceGuids hr=0x%08lx count=%u; no decode profile is expected, so a failure "
          "and an empty list are both accepted", (unsigned long)hr, (hr == S_OK) ? (unsigned)Count : 0u);
    if (hr == S_OK) {
      CoTaskMemFree (Guids);
    }
    Test (Name, 1, "");
    return;
  case VPD9_GUIDS_FAIL:
    Vpd9Unbuilt (V, Name, hr, "GetDecoderDeviceGuids failed");
    return;
  default:
    break;
  }
  Info ("d9_caps_guids: GetDecoderDeviceGuids = %u", (unsigned)Count);
  for (i = 0u; i < Count; i++) {
    int P = Vpd9ProfileOf (&Guids[i]);
    int J = VpJpegProfileIndex (&Guids[i]);

    if (P >= 0) {
      Got |= VPD9_BIT (P);
      Info ("d9_caps_guids: guid[%u] %s {0x%08x-%04x-%04x-...}", (unsigned)i, Vpd9ProfileName ((unsigned)P),
            (unsigned)Guids[i].Data1, (unsigned)Guids[i].Data2, (unsigned)Guids[i].Data3);
    } else if (J >= 0) {
      /* JPEG 不经 DXVA2：DXVA2 的缓冲类型里没有霍夫曼表（SDK um/dxva2api.h 的 DXVA2_*BufferType 止于 8），
         本驱动只经 D3D11 报这六个 GUID。 */
      Jpeg++;
      Info ("d9_caps_guids: guid[%u] %s {0x%08x-%04x-%04x-...} must not be reported through DXVA2", (unsigned)i,
            k_vpJpegProfiles[J].Name, (unsigned)Guids[i].Data1, (unsigned)Guids[i].Data2, (unsigned)Guids[i].Data3);
    } else {
      Info ("d9_caps_guids: guid[%u] other {0x%08x-%04x-%04x-...}", (unsigned)i, (unsigned)Guids[i].Data1,
            (unsigned)Guids[i].Data2, (unsigned)Guids[i].Data3);
    }
  }
  CoTaskMemFree (Guids);

  if (Jpeg != 0u) {
    snprintf (Why, sizeof (Why), "%u MJPEG/JPEG decoder GUID(s) are reported through DXVA2, which has no Huffman table "
              "buffer; this driver reports them through D3D11 only (readings above)", (unsigned)Jpeg);
    Test (Name, 0, Why);
    return;
  }

  if ((Want & ~Got) != 0u) {
    unsigned P;
    int      First = -1;

    for (P = 0u; P < (unsigned)VPD9_PROFILE_COUNT; P++) {
      if (((Want & ~Got) & VPD9_BIT (P)) != 0u) {
        Info ("d9_caps_guids: %s is expected but not reported", Vpd9ProfileName (P));
        if (First < 0) {
          First = (int)P;
        }
      }
    }
    snprintf (Why, sizeof (Why), "%s is required by the video state and the switches but not reported (want 0x%02x, "
              "optional 0x%02x, reported 0x%02x)", Vpd9ProfileName ((unsigned)First), (unsigned)Want,
              (unsigned)Optional, (unsigned)Got);
    Test (Name, 0, Why);
    return;
  }
  if ((Got & ~(Want | Optional)) != 0u) {
    unsigned P;
    int      First = -1;

    for (P = 0u; P < (unsigned)VPD9_PROFILE_COUNT; P++) {
      if (((Got & ~(Want | Optional)) & VPD9_BIT (P)) != 0u) {
        Info ("d9_caps_guids: %s is reported although the video state and the switches do not allow it",
              Vpd9ProfileName (P));
        if (First < 0) {
          First = (int)P;
        }
      }
    }
    snprintf (Why, sizeof (Why), "%s is reported although the video state and the switches do not allow it (want "
              "0x%02x, optional 0x%02x, reported 0x%02x)", Vpd9ProfileName ((unsigned)First), (unsigned)Want,
              (unsigned)Optional, (unsigned)Got);
    Test (Name, 0, Why);
    return;
  }
  Test (Name, 1, "");
}

/* 每个报出的 GUID 的解码目标格式：8 位的 profile 只 NV12，10 位的只 P010，H.264 与 AV1 两种都收。
   打每个 GUID 的格式表，与 Vpd9ProfileNv12、Vpd9ProfileP010 比。 */
static void
Vpd9CapsFormats (VPD9 *V)
{
  static const char *Name = "d9_caps_formats";
  GUID    *Guids = NULL;
  UINT     Count = 0u;
  UINT     i;
  int      bad = 0;
  char     First[200];
  char     Why[320];
  HRESULT  hr;

  hr = V->svc->lpVtbl->GetDecoderDeviceGuids (V->svc, &Count, &Guids);
  switch (Vpd9GuidsJudge (V->expectNone, (long)hr, (hr == S_OK) ? (unsigned)Count : 0u)) {
  case VPD9_GUIDS_NONE:
    if (hr == S_OK) {
      CoTaskMemFree (Guids);
    }
    Vpd9GuidsSkip (Name, hr, (hr == S_OK) ? Count : 0u);
    return;
  case VPD9_GUIDS_FAIL:
    Vpd9Unbuilt (V, Name, hr, "GetDecoderDeviceGuids failed");
    return;
  default:
    break;
  }
  for (i = 0u; i < Count; i++) {
    D3DFORMAT *Fmts = NULL;
    UINT       FmtCount = 0u;
    int        P = Vpd9ProfileOf (&Guids[i]);
    int        nv12 = 0;
    int        p010 = 0;
    UINT       j;

    hr = V->svc->lpVtbl->GetDecoderRenderTargets (V->svc, &Guids[i], &FmtCount, &Fmts);
    if (hr != S_OK) {
      Info ("d9_caps_formats: GetDecoderRenderTargets(%s) hr=0x%08lx", (P >= 0) ? Vpd9ProfileName ((unsigned)P) : "other",
            (unsigned long)hr);
      if (bad == 0) {
        snprintf (First, sizeof (First), "GetDecoderRenderTargets(%s) failed hr=0x%08lx",
                  (P >= 0) ? Vpd9ProfileName ((unsigned)P) : "other", (unsigned long)hr);
      }
      bad = 1;
      continue;
    }
    for (j = 0u; j < FmtCount; j++) {
      const char *Kind = "other";

      if (Fmts[j] == VPD9_FMT_NV12) {
        Kind = "NV12";
        nv12 = 1;
      } else if (Fmts[j] == VPD9_FMT_P010) {
        Kind = "P010";
        p010 = 1;
      }
      Info ("d9_caps_formats: %s format[%u] %s (0x%08x)", (P >= 0) ? Vpd9ProfileName ((unsigned)P) : "other",
            (unsigned)j, Kind, (unsigned)Fmts[j]);
    }
    CoTaskMemFree (Fmts);
    if (P < 0) {
      continue;
    }
    if ((nv12 != Vpd9ProfileNv12 ((unsigned)P)) || (p010 != Vpd9ProfileP010 ((unsigned)P))) {
      Info ("d9_caps_formats: %s reports NV12=%d P010=%d, want NV12=%d P010=%d", Vpd9ProfileName ((unsigned)P), nv12,
            p010, Vpd9ProfileNv12 ((unsigned)P), Vpd9ProfileP010 ((unsigned)P));
      if (bad == 0) {
        snprintf (First, sizeof (First), "%s reports NV12=%d P010=%d, want NV12=%d P010=%d",
                  Vpd9ProfileName ((unsigned)P), nv12, p010, Vpd9ProfileNv12 ((unsigned)P),
                  Vpd9ProfileP010 ((unsigned)P));
      }
      bad = 1;
    }
  }
  CoTaskMemFree (Guids);
  if (bad != 0) {
    if (V->foreign != 0) {
      snprintf (Why, sizeof (Why), "the decode render targets differ from this driver's table (inconclusive on a "
                "foreign GPU); first: %s", First);
      Skip (Name, Why);
    } else {
      snprintf (Why, sizeof (Why), "a decode profile does not report the render targets this driver reports; first: %s",
                First);
      Test (Name, 0, Why);
    }
    return;
  }
  Test (Name, 1, "");
}

/* 每个报出的 GUID 的解码配置：H.264 的每一项 ConfigBitstreamRaw 应为 2，其余为 1；三个加密 GUID
   应为 DXVA_NoEncrypt。打每一项的读数。 */
static void
Vpd9CapsConfig (VPD9 *V)
{
  static const char *Name = "d9_caps_config";
  static const GUID k_noEncrypt = { 0x1b81bed0u, 0xa0c7u, 0x11d3u,
                                    { 0xb9u, 0x84u, 0x00u, 0xc0u, 0x4fu, 0x2eu, 0x73u, 0xc5u } };
  GUID    *Guids = NULL;
  UINT     Count = 0u;
  UINT     i;
  int      bad = 0;
  char     First[200];
  char     Why[320];
  HRESULT  hr;

  hr = V->svc->lpVtbl->GetDecoderDeviceGuids (V->svc, &Count, &Guids);
  switch (Vpd9GuidsJudge (V->expectNone, (long)hr, (hr == S_OK) ? (unsigned)Count : 0u)) {
  case VPD9_GUIDS_NONE:
    if (hr == S_OK) {
      CoTaskMemFree (Guids);
    }
    Vpd9GuidsSkip (Name, hr, (hr == S_OK) ? Count : 0u);
    return;
  case VPD9_GUIDS_FAIL:
    Vpd9Unbuilt (V, Name, hr, "GetDecoderDeviceGuids failed");
    return;
  default:
    break;
  }
  for (i = 0u; i < Count; i++) {
    DXVA2_VideoDesc           Desc;
    DXVA2_ConfigPictureDecode *Cfgs = NULL;
    UINT                      CfgCount = 0u;
    int                       P = Vpd9ProfileOf (&Guids[i]);
    int                       haveRaw = 0;
    UINT                      j;

    if (P < 0) {
      continue;
    }
    Vpd9VideoDesc (&Desc, 1920u, 1080u, (Vpd9ProfileNv12 ((unsigned)P) == 0) ? VPD9_FMT_P010 : VPD9_FMT_NV12);
    hr = V->svc->lpVtbl->GetDecoderConfigurations (V->svc, &Guids[i], &Desc, NULL, &CfgCount, &Cfgs);
    if ((hr != S_OK) || (CfgCount == 0u)) {
      Info ("d9_caps_config: GetDecoderConfigurations(%s) hr=0x%08lx count=%u", Vpd9ProfileName ((unsigned)P),
            (unsigned long)hr, (unsigned)CfgCount);
      if (bad == 0) {
        snprintf (First, sizeof (First), "GetDecoderConfigurations(%s) hr=0x%08lx count=%u",
                  Vpd9ProfileName ((unsigned)P), (unsigned long)hr, (unsigned)CfgCount);
      }
      bad = 1;
      continue;
    }
    for (j = 0u; j < CfgCount; j++) {
      const int noEnc = (memcmp (&Cfgs[j].guidConfigBitstreamEncryption, &k_noEncrypt, sizeof (GUID)) == 0) &&
                        (memcmp (&Cfgs[j].guidConfigMBcontrolEncryption, &k_noEncrypt, sizeof (GUID)) == 0) &&
                        (memcmp (&Cfgs[j].guidConfigResidDiffEncryption, &k_noEncrypt, sizeof (GUID)) == 0);

      Info ("d9_caps_config: %s config[%u] ConfigBitstreamRaw=%u no-encrypt=%d MinRenderTargetBuffCount=%u (want raw=%u)",
            Vpd9ProfileName ((unsigned)P), (unsigned)j, (unsigned)Cfgs[j].ConfigBitstreamRaw, noEnc,
            (unsigned)Cfgs[j].ConfigMinRenderTargetBuffCount, Vpd9ProfileConfigRaw ((unsigned)P));
      if ((Cfgs[j].ConfigBitstreamRaw == Vpd9ProfileConfigRaw ((unsigned)P)) && (noEnc != 0)) {
        haveRaw = 1;
      }
    }
    CoTaskMemFree (Cfgs);
    if (haveRaw == 0) {
      Info ("d9_caps_config: %s has no config with ConfigBitstreamRaw=%u and DXVA_NoEncrypt", Vpd9ProfileName ((unsigned)P),
            Vpd9ProfileConfigRaw ((unsigned)P));
      if (bad == 0) {
        snprintf (First, sizeof (First), "%s has no config with ConfigBitstreamRaw=%u and DXVA_NoEncrypt",
                  Vpd9ProfileName ((unsigned)P), Vpd9ProfileConfigRaw ((unsigned)P));
      }
      bad = 1;
    }
  }
  CoTaskMemFree (Guids);
  if (bad != 0) {
    if (V->foreign != 0) {
      snprintf (Why, sizeof (Why), "the decode configurations differ from this driver's table (inconclusive on a "
                "foreign GPU); first: %s", First);
      Skip (Name, Why);
    } else {
      snprintf (Why, sizeof (Why), "a decode profile has no configuration with the ConfigBitstreamRaw this driver "
                "reports; first: %s", First);
      Test (Name, 0, Why);
    }
    return;
  }
  Test (Name, 1, "");
}

/* 只对本驱动成立的期望不符时的判定：本驱动的适配器上判 FAIL 并写第一处不符；给出 -adapter 选到别家显卡时
   记 SKIP，说明后面写明这是本驱动的取值。 */
static void
Vpd9OwnOnly (const VPD9 *V, const char *Name, const char *Why)
{
  char Text[600];

  if (V->foreign == 0) {
    Test (Name, 0, Why);
    return;
  }
  snprintf (Text, sizeof (Text), "%s; this expectation holds for this driver only, a foreign GPU may report "
            "otherwise (-adapter)", Why);
  Skip (Name, Text);
}

/* d9_caps_protect：本驱动没有硬件内容保护时经 D3D9 运行时应当看到的四步回答。能力查询回成功、五个字段全 0、
   密钥交换类型为 GUID_NULL；驱动一侧的两种认证通道与加密会话建不出来、接口指针为空。D3D9 型认证通道由运行时
   自己实现，只记录不判。取不到 IDirect3DDevice9Video 时判 FAIL 并写 hr。 */
static void
Vpd9CapsProtect (VPD9 *V)
{
  static const char *Name = "d9_caps_protect";
  static const D3DAUTHENTICATEDCHANNELTYPE kDrvType[2] = { D3DAUTHENTICATEDCHANNEL_DRIVER_SOFTWARE,
                                                            D3DAUTHENTICATEDCHANNEL_DRIVER_HARDWARE };
  static const char *kDrvName[2] = { "DRIVER_SOFTWARE", "DRIVER_HARDWARE" };
  /* D3DCRYPTOTYPE_AES128_CTR [SDK: shared/d3d9caps.h]；H.264 的 profile 取本文件的 GUID 字节表
     （DXVA2_ModeH264_E）。全 0 的 GUID 是 GUID_NULL（这个翻译单元没有它的 DEFINE_GUID 符号）。 */
  static const GUID k_aes128Ctr = { 0x9b6bd711u, 0x4f74u, 0x41c9u,
                                    { 0x9eu, 0x7bu, 0x0bu, 0xe2u, 0xd7u, 0xd9u, 0x3bu, 0x4fu } };
  static const GUID k_zeroGuid = { 0u, 0u, 0u, { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u } };
  /* IID_IDirect3DDevice9Video = {26DC4561-A1EE-4AE7-96DA-118A36C0EC95} [SDK: shared/d3d9.h] */
  static const GUID k_iidDevice9Video = { 0x26dc4561u, 0xa1eeu, 0x4ae7u,
                                          { 0x96u, 0xdau, 0x11u, 0x8au, 0x36u, 0xc0u, 0xecu, 0x95u } };
  IDirect3DDevice9Video          *vid = NULL;
  IDirect3DAuthenticatedChannel9 *ch = NULL;
  IDirect3DCryptoSession9        *cs = NULL;
  D3DCONTENTPROTECTIONCAPS        caps;
  GUID                            h264;
  HANDLE                          handle = NULL;
  HRESULT                         hr;
  char                            First[240];
  int                             ok = 1;
  int                             i;

  memcpy (&h264, k_vpd9Guid[VPD9_PROFILE_H264], sizeof (GUID));
  hr = V->dev->lpVtbl->QueryInterface (V->dev, &k_iidDevice9Video, (void **)&vid);
  if ((hr != S_OK) || (vid == NULL)) {
    vid = NULL;
    Info ("d9_caps_protect: QueryInterface(IDirect3DDevice9Video) hr=0x%08lx; the interface is not available",
          (unsigned long)hr);
    Test (Name, 0, "IDirect3DDevice9Video could not be obtained from the D3D9Ex device (hr above)");
    return;
  }

  /* 1：能力查询回成功、五个字段全 0、密钥交换类型为 GUID_NULL。调用前填非零，驱动没有清结构时读得出来。 */
  memset (&caps, 0xFF, sizeof (caps));
  hr = vid->lpVtbl->GetContentProtectionCaps (vid, &k_aes128Ctr, &h264, &caps);
  Info ("d9_caps_protect: GetContentProtectionCaps crypto=AES128_CTR profile=H.264 hr=0x%08lx Caps=0x%x "
        "KeyExchangeType={0x%08x-%04x-%04x-...} BufferAlignmentStart=%u BlockAlignmentSize=%u "
        "ProtectedMemorySize=%llu (want all zero and GUID_NULL)",
        (unsigned long)hr, (unsigned)caps.Caps, (unsigned)caps.KeyExchangeType.Data1,
        (unsigned)caps.KeyExchangeType.Data2, (unsigned)caps.KeyExchangeType.Data3,
        (unsigned)caps.BufferAlignmentStart, (unsigned)caps.BlockAlignmentSize,
        (unsigned long long)caps.ProtectedMemorySize);
  if ((hr != S_OK) || (caps.Caps != 0u) || (caps.BufferAlignmentStart != 0u) || (caps.BlockAlignmentSize != 0u) ||
      (caps.ProtectedMemorySize != 0ull) || (memcmp (&caps.KeyExchangeType, &k_zeroGuid, sizeof (GUID)) != 0)) {
    ok = 0;
    snprintf (First, sizeof (First), "step 1: GetContentProtectionCaps answered hr=0x%08lx Caps=0x%x "
              "ProtectedMemorySize=%llu", (unsigned long)hr, (unsigned)caps.Caps,
              (unsigned long long)caps.ProtectedMemorySize);
  }

  /* 2：驱动一侧的两种认证通道建不出来，接口指针为空。 */
  for (i = 0; i < 2; ++i) {
    ch = NULL;
    handle = NULL;
    hr = vid->lpVtbl->CreateAuthenticatedChannel (vid, kDrvType[i], &ch, &handle);
    Info ("d9_caps_protect: CreateAuthenticatedChannel %s(%u) hr=0x%08lx channel=%p handle=%p (want failure)",
          kDrvName[i], (unsigned)kDrvType[i], (unsigned long)hr, (void *)ch, (void *)handle);
    if (((hr == S_OK) || (ch != NULL)) && (ok != 0)) {
      ok = 0;
      snprintf (First, sizeof (First), "step 2: CreateAuthenticatedChannel %s answered hr=0x%08lx channel=%p",
                kDrvName[i], (unsigned long)hr, (void *)ch);
    }
    if (ch != NULL) {
      ch->lpVtbl->Release (ch);
    }
  }

  /* 3：D3D9 型的通道是运行时与设备之间的通道，只记录。 */
  ch = NULL;
  handle = NULL;
  hr = vid->lpVtbl->CreateAuthenticatedChannel (vid, D3DAUTHENTICATEDCHANNEL_D3D9, &ch, &handle);
  Info ("d9_caps_protect: CreateAuthenticatedChannel D3D9(1) hr=0x%08lx channel=%p handle=%p (recorded only: the "
        "runtime implements this type)", (unsigned long)hr, (void *)ch, (void *)handle);
  if (ch != NULL) {
    ch->lpVtbl->Release (ch);
  }

  /* 4：加密会话建不出来，接口指针为空。 */
  cs = NULL;
  handle = NULL;
  hr = vid->lpVtbl->CreateCryptoSession (vid, &k_aes128Ctr, &h264, &cs, &handle);
  Info ("d9_caps_protect: CreateCryptoSession crypto=AES128_CTR profile=H.264 hr=0x%08lx session=%p handle=%p "
        "(want failure)", (unsigned long)hr, (void *)cs, (void *)handle);
  if (((hr == S_OK) || (cs != NULL)) && (ok != 0)) {
    ok = 0;
    snprintf (First, sizeof (First), "step 4: CreateCryptoSession answered hr=0x%08lx session=%p",
              (unsigned long)hr, (void *)cs);
  }
  if (cs != NULL) {
    cs->lpVtbl->Release (cs);
  }

  vid->lpVtbl->Release (vid);
  if (ok == 0) {
    Vpd9OwnOnly (V, Name, First);
    return;
  }
  Test (Name, 1, "");
}

/* -d3d9caps 主入口：选适配器、建设备、读 VIDEO_STATE、跑四项。 */
void
VpRunD3d9Caps (APP *A, int AdapterIndex, int ExpectH264, int ExpectHevc, int ExpectAv1)
{
  static const char *Rest[4] = { "d9_caps_guids", "d9_caps_formats", "d9_caps_config", "d9_caps_protect" };
  VPD9        V;
  const char *Why = NULL;
  int         i;

  if (Vpd9Open (&V, A, AdapterIndex, &Why) != 0) {
    Vpd9KmtOpen (&V);
    Vpd9CapsGuids (&V, ExpectH264, ExpectHevc, ExpectAv1);
    Vpd9CapsFormats (&V);
    Vpd9CapsConfig (&V);
    Vpd9CapsProtect (&V);
  } else {
    for (i = 0; i < 4; ++i) {
      Skip (Rest[i], Why);
    }
  }
  Vpd9KmtClose (&V);
  Vpd9Close (&V);
}

/* ---- -d3d9dec ----------------------------------------------------------------------------------------------- */

/* 建 Count 个解码目标表面。回 1 = 建成；0 = 失败，*Hr 写返回值。 */
static int
Vpd9SurfaceBuild (VPD9 *V, VPD9_DECSET *D, UINT W, UINT H, UINT Count, D3DFORMAT Fmt, HRESULT *Hr)
{
  UINT i;

  memset (D->surf, 0, sizeof (D->surf));
  D->count = 0u;
  D->width = W;
  D->height = H;
  D->format = Fmt;
  if (Count < 1u) {
    Count = 1u;
  }
  if (Count > VPD9_SURFACES_MAX) {
    Count = VPD9_SURFACES_MAX;
  }
  *Hr = V->svc->lpVtbl->CreateSurface (V->svc, W, H, Count - 1u, Fmt, D3DPOOL_DEFAULT, 0u,
                                       (DWORD)DXVA2_VideoDecoderRenderTarget, D->surf, NULL);
  if (*Hr != S_OK) {
    return 0;
  }
  for (i = 0u; i < Count; i++) {
    if (D->surf[i] == NULL) {
      *Hr = E_FAIL;
      return 0;
    }
  }
  D->count = Count;
  return 1;
}

/* 建解码器：取该 GUID 与描述的第一项 ConfigBitstreamRaw 等于 WantRaw 的配置（没有时退回第 0 项并写一行
   INFO），再把全部表面交进去。回 1 = 建成；0 = 失败，*Hr 写返回值。 */
static int
Vpd9DecoderBuild (VPD9 *V, VPD9_DECSET *D, const GUID *Guid, UINT WantRaw, const char *Label, HRESULT *Hr)
{
  DXVA2_VideoDesc           Desc;
  DXVA2_ConfigPictureDecode *Cfgs = NULL;
  UINT                      Count = 0u;
  UINT                      i;
  int                       picked = -1;

  Vpd9VideoDesc (&Desc, D->width, D->height, D->format);
  *Hr = V->svc->lpVtbl->GetDecoderConfigurations (V->svc, Guid, &Desc, NULL, &Count, &Cfgs);
  if ((*Hr != S_OK) || (Count == 0u)) {
    Info ("%s: GetDecoderConfigurations(%ux%u) hr=0x%08lx count=%u", Label, (unsigned)D->width, (unsigned)D->height,
          (unsigned long)*Hr, (unsigned)Count);
    return 0;
  }
  for (i = 0u; i < Count; i++) {
    Info ("%s: config[%u] ConfigBitstreamRaw=%u MinRenderTargetBuffCount=%u", Label, (unsigned)i,
          (unsigned)Cfgs[i].ConfigBitstreamRaw, (unsigned)Cfgs[i].ConfigMinRenderTargetBuffCount);
    if ((picked < 0) && (Cfgs[i].ConfigBitstreamRaw == WantRaw)) {
      picked = (int)i;
    }
  }
  if (picked < 0) {
    picked = 0;
    Info ("%s: no config with ConfigBitstreamRaw=%u; using config[0] (ConfigBitstreamRaw=%u)", Label, (unsigned)WantRaw,
          (unsigned)Cfgs[0].ConfigBitstreamRaw);
  }
  D->cfg = Cfgs[picked];
  CoTaskMemFree (Cfgs);
  *Hr = V->svc->lpVtbl->CreateVideoDecoder (V->svc, Guid, &Desc, &D->cfg, D->surf, D->count, &D->dec);
  if ((*Hr != S_OK) || (D->dec == NULL)) {
    D->dec = NULL;
    Info ("%s: CreateVideoDecoder(%ux%u, %u surface(s)) hr=0x%08lx", Label, (unsigned)D->width, (unsigned)D->height,
          (unsigned)D->count, (unsigned long)*Hr);
    return 0;
  }
  return 1;
}

static void
Vpd9DecFree (VPD9_DECSET *D)
{
  UINT i;

  if (D->dec != NULL) {
    D->dec->lpVtbl->Release (D->dec);
  }
  for (i = 0u; i < D->count; i++) {
    if (D->surf[i] != NULL) {
      D->surf[i]->lpVtbl->Release (D->surf[i]);
    }
  }
  memset (D, 0, sizeof (*D));
}

/* 一帧交进解码器：BeginFrame 到这一帧的表面，四类缓冲各取一块填好放回，Execute 交出各块的大小与
   宏块数，EndFrame。Bufs 是 (类型, 数据, 字节数) 的数组；NumMBs 写进片控制与码流两块（整帧一次交完）。
   回 1 = 每一步都成；0 = 某一步失败，*Why 写哪一步，*Hr 写返回值。 */
static int
Vpd9Submit (VPD9 *V, VPD9_DECSET *D, UINT Surface, const UINT *Type, const void *const *Src, const UINT *Bytes,
            UINT Num, UINT NumMBs, HRESULT *Hr, const char **Why)
{
  static const char *k_name[VPD9_BUFS_MAX] = { "PICTURE_PARAMETERS", "INVERSE_QUANTIZATION_MATRIX", "SLICE_CONTROL",
                                               "BITSTREAM" };
  DXVA2_DecodeBufferDesc Bd[VPD9_BUFS_MAX];
  DXVA2_DecodeExecuteParams Ep;
  UINT i;

  *Why = NULL;
  (void)V;
  if ((Surface >= D->count) || (Num > VPD9_BUFS_MAX)) {
    *Why = "the frame's surface index is outside the surfaces this decoder was built with";
    *Hr = E_INVALIDARG;
    return 0;
  }
  *Hr = D->dec->lpVtbl->BeginFrame (D->dec, D->surf[Surface], NULL);
  if (*Hr != S_OK) {
    *Why = "BeginFrame failed";
    return 0;
  }
  memset (Bd, 0, sizeof (Bd));
  for (i = 0u; i < Num; i++) {
    void   *Buf = NULL;
    UINT    Size = 0u;

    *Hr = D->dec->lpVtbl->GetBuffer (D->dec, Type[i], &Buf, &Size);
    if ((*Hr != S_OK) || (Buf == NULL) || (Size < Bytes[i])) {
      Info ("decode: GetBuffer(%s) hr=0x%08lx buffer=%u byte(s), %u byte(s) to store", k_name[i],
            (unsigned long)*Hr, (unsigned)Size, (unsigned)Bytes[i]);
      if (*Hr == S_OK) {
        (void)D->dec->lpVtbl->ReleaseBuffer (D->dec, Type[i]);
      }
      (void)D->dec->lpVtbl->EndFrame (D->dec, NULL);
      *Why = "a decoder buffer is unavailable or too small (INFO above)";
      return 0;
    }
    memcpy (Buf, Src[i], Bytes[i]);
    *Hr = D->dec->lpVtbl->ReleaseBuffer (D->dec, Type[i]);
    if (*Hr != S_OK) {
      Info ("decode: ReleaseBuffer(%s) hr=0x%08lx after storing %u byte(s)", k_name[i], (unsigned long)*Hr,
            (unsigned)Bytes[i]);
      (void)D->dec->lpVtbl->EndFrame (D->dec, NULL);
      *Why = "ReleaseBuffer failed";
      return 0;
    }
    Bd[i].CompressedBufferType = Type[i];
    Bd[i].DataOffset = 0u;
    Bd[i].DataSize = Bytes[i];
    if ((Type[i] == DXVA2_SliceControlBufferType) || (Type[i] == DXVA2_BitStreamDateBufferType)) {
      Bd[i].NumMBsInBuffer = NumMBs;
    }
  }
  memset (&Ep, 0, sizeof (Ep));
  Ep.NumCompBuffers = Num;
  Ep.pCompressedBuffers = Bd;
  Ep.pExtensionData = NULL;
  *Hr = D->dec->lpVtbl->Execute (D->dec, &Ep);
  if (*Hr != S_OK) {
    Info ("decode: Execute hr=0x%08lx with %u buffer(s)", (unsigned long)*Hr, (unsigned)Num);
    (void)D->dec->lpVtbl->EndFrame (D->dec, NULL);
    *Why = "Execute failed";
    return 0;
  }
  *Hr = D->dec->lpVtbl->EndFrame (D->dec, NULL);
  if (*Hr != S_OK) {
    *Why = "EndFrame failed";
    return 0;
  }
  return 1;
}

/* 只读锁定一个表面以读回其内容。What 是写进说明的对象名（例如 "the decode target"）。
   本驱动的适配器上只直接 LockRect：解码目标的暂存复制与视频格式表面的直接映射正是被测的路径，锁不上就是
   该项的失败，回 0 并写对象与 hr。别家显卡的驱动不保证解码目标可锁，锁不上时经 GetRenderTargetData 拷到
   同尺寸（DescW × DescH、格式 Fmt）的系统内存表面再锁，写一行 INFO；拷出来的排法与直接锁相同（NV12 与
   P010 的色度在"表面高度 × 行距"起）。成功时 *Lr 是锁到的矩形（pBits 非空、Pitch 为正），*Sys 是系统内存
   副本（直接锁到时为 NULL），用完调 Vpd9ReadUnlock。回 1 = 锁到；0 = 失败，Why 写哪一步与 hr。 */
static int
Vpd9ReadLock (VPD9 *V, IDirect3DSurface9 *Src, UINT DescW, UINT DescH, D3DFORMAT Fmt, const char *What,
              D3DLOCKED_RECT *Lr, IDirect3DSurface9 **Sys, char *Why, size_t Cap)
{
  IDirect3DSurface9 *Copy = NULL;
  IDirect3DSurface9 *Locked = Src;
  HRESULT            hr;

  *Sys = NULL;
  memset (Lr, 0, sizeof (*Lr));
  hr = Src->lpVtbl->LockRect (Src, Lr, NULL, D3DLOCK_READONLY);
  if ((hr != S_OK) && (V->foreign == 0)) {
    snprintf (Why, Cap, "LockRect(D3DLOCK_READONLY) on %s (%ux%u, format 0x%08lx) failed hr=0x%08lx", What,
              (unsigned)DescW, (unsigned)DescH, (unsigned long)Fmt, (unsigned long)hr);
    return 0;
  }
  if (hr != S_OK) {
    Info ("d9_readback: LockRect on %s hr=0x%08lx on a foreign GPU; reading it through GetRenderTargetData", What,
          (unsigned long)hr);
    hr = V->dev->lpVtbl->CreateOffscreenPlainSurface (V->dev, DescW, DescH, Fmt, D3DPOOL_SYSTEMMEM, &Copy, NULL);
    if ((hr != S_OK) || (Copy == NULL)) {
      snprintf (Why, Cap, "CreateOffscreenPlainSurface(%ux%u, format 0x%08lx) for reading back %s failed hr=0x%08lx",
                (unsigned)DescW, (unsigned)DescH, (unsigned long)Fmt, What, (unsigned long)hr);
      return 0;
    }
    hr = V->dev->lpVtbl->GetRenderTargetData (V->dev, Src, Copy);
    if (hr != S_OK) {
      snprintf (Why, Cap, "GetRenderTargetData from %s failed hr=0x%08lx", What, (unsigned long)hr);
      Copy->lpVtbl->Release (Copy);
      return 0;
    }
    memset (Lr, 0, sizeof (*Lr));
    hr = Copy->lpVtbl->LockRect (Copy, Lr, NULL, D3DLOCK_READONLY);
    if (hr != S_OK) {
      snprintf (Why, Cap, "LockRect on the system-memory copy of %s failed hr=0x%08lx", What, (unsigned long)hr);
      Copy->lpVtbl->Release (Copy);
      return 0;
    }
    Locked = Copy;
  }
  if ((Lr->pBits == NULL) || (Lr->Pitch <= 0)) {
    snprintf (Why, Cap, "the locked rectangle of %s has no bits or a pitch of %d", What, (int)Lr->Pitch);
    (void)Locked->lpVtbl->UnlockRect (Locked);
    if (Copy != NULL) {
      Copy->lpVtbl->Release (Copy);
    }
    return 0;
  }
  *Sys = Copy;
  return 1;
}

/* 解开 Vpd9ReadLock 锁的表面：有系统内存副本时解它并释放，否则解原表面。 */
static void
Vpd9ReadUnlock (IDirect3DSurface9 *Src, IDirect3DSurface9 *Sys)
{
  if (Sys != NULL) {
    (void)Sys->lpVtbl->UnlockRect (Sys);
    Sys->lpVtbl->Release (Sys);
  } else {
    (void)Src->lpVtbl->UnlockRect (Src);
  }
}

/* 只读读回一个表面，按裁剪后的尺寸算 CRC32：先亮度 Height 行、再色度 Height/2 行，每行 Width × Bps 字节，
   色度平面从 ChromaRow × 行距起（锁定见 Vpd9ReadLock）。回 1 = 读到；0 = 失败，Why 写哪一步。
   两个调用方：-d3d9dec 读自己建的解码目标（ChromaRow 是逻辑高度），-d3d9mf 读系统解码器建的表面
   （ChromaRow 是表面的描述高度，见 Vpd9MfReadGeom）。 */
static int
Vpd9CrcSurface (VPD9 *V, IDirect3DSurface9 *Src, UINT DescW, UINT DescH, D3DFORMAT Fmt, UINT Width, UINT Height,
                UINT ChromaRow, UINT Bps, uint32_t *Crc, char *Why, size_t Cap)
{
  IDirect3DSurface9 *Sys = NULL;
  D3DLOCKED_RECT     Lr;
  uint32_t           C = 0xFFFFFFFFu;
  UINT               Row;

  if (Vpd9ReadLock (V, Src, DescW, DescH, Fmt, "the decode target", &Lr, &Sys, Why, Cap) == 0) {
    return 0;
  }
  for (Row = 0u; Row < Height; Row++) {
    C = VpdCrcUpdate (C, (const uint8_t *)Lr.pBits + ((size_t)Row * (size_t)Lr.Pitch), (size_t)Width * Bps);
  }
  for (Row = 0u; Row < (Height / 2u); Row++) {
    C = VpdCrcUpdate (C, (const uint8_t *)Lr.pBits + (((size_t)ChromaRow + Row) * (size_t)Lr.Pitch),
                      (size_t)Width * Bps);
  }
  *Crc = C ^ 0xFFFFFFFFu;
  Vpd9ReadUnlock (Src, Sys);
  return 1;
}

/* 只读读回一个解码目标：表面号在解码器的表面数组之内时按 Vpd9CrcSurface 读，色度从 TexHeight × 行距起。
   回 1 = 读到；0 = 失败，*Why 写哪一步。 */
static int
Vpd9ReadCrc (VPD9 *V, VPD9_DECSET *D, UINT Surface, UINT Width, UINT Height, UINT TexHeight, UINT Bps, uint32_t *Crc,
             char *Why, size_t Cap)
{
  if (Surface >= D->count) {
    snprintf (Why, Cap, "the frame's surface index %u is outside the %u surface(s) of this decoder", (unsigned)Surface,
              (unsigned)D->count);
    return 0;
  }
  return Vpd9CrcSurface (V, D->surf[Surface], D->width, D->height, D->format, Width, Height, TexHeight, Bps, Crc, Why,
                         Cap);
}

/* H.264 的一段：解进与表面号相同的表面，逐帧 CRC32 与向量头比。 */
static void
Vpd9DecH264 (VPD9 *V, const VDV_SEGMENT *Seg)
{
  char        Name[96];
  VP_PLAN    *Plan = &g_plans[VP_MAX_PLANS - 1u];
  VPD9_DECSET    D;
  HRESULT     hr = S_OK;
  const char *why = NULL;
  UINT        Layers;
  UINT        Frame;
  int         mismatch = 0;
  char        First[200];

  First[0] = '\0';
  snprintf (Name, sizeof (Name), "d9_dec_h264-%s", Seg->Name);
  if (VpVectorPrepare (Plan, Seg) == 0) {
    Test (Name, 0, "the vector segment could not be parsed");
    return;
  }
  Layers = VpD3d11PlanLayers (Plan);
  memset (&D, 0, sizeof (D));
  if (Vpd9SurfaceBuild (V, &D, Plan->Width, Plan->Height, Layers, VPD9_FMT_NV12, &hr) == 0) {
    Vpd9Unbuilt (V, Name, hr, "the NV12 decode targets could not be created");
    Vpd9DecFree (&D);
    VpPlanReset (Plan);
    return;
  }
  if (Vpd9DecoderBuild (V, &D, (const GUID *)k_vpd9Guid[VPD9_PROFILE_H264], 2u, Name, &hr) == 0) {
    Vpd9Unbuilt (V, Name, hr, "the H.264 decoder could not be created");
    Vpd9DecFree (&D);
    VpPlanReset (Plan);
    return;
  }
  for (Frame = 0u; (why == NULL) && (Frame < Plan->FrameCount); Frame++) {
    VP_PICTURE     *F = &Plan->Frame[Frame];
    const UINT      Type[4] = { DXVA2_PictureParametersBufferType, DXVA2_InverseQuantizationMatrixBufferType,
                                DXVA2_SliceControlBufferType, DXVA2_BitStreamDateBufferType };
    const void     *Src[4];
    UINT            Bytes[4];
    const UINT      Mbs = ((UINT)F->Pic.wFrameWidthInMbsMinus1 + 1u) * ((UINT)F->Pic.wFrameHeightInMbsMinus1 + 1u);
    const UINT      Surface = VpD3d11FrameLayer (F);
    uint32_t        Got = 0u;
    uint32_t        Exp = 0u;
    uint32_t        Disp = 0u;
    char            Txt[400];

    Src[0] = &F->Pic;
    Src[1] = &F->Qm;
    Src[2] = F->Slices;
    Src[3] = F->Data;
    Bytes[0] = (UINT)sizeof (DXVA_PicParams_H264);
    Bytes[1] = (UINT)sizeof (DXVA_Qmatrix_H264);
    Bytes[2] = (UINT)(F->SliceCount * sizeof (DXVA_Slice_H264_Short));
    Bytes[3] = (UINT)F->Bytes;
    if (Vpd9Submit (V, &D, Surface, Type, Src, Bytes, 4u, Mbs, &hr, &why) == 0) {
      break;
    }
    if (Vpd9ReadCrc (V, &D, Surface, Plan->Width, Plan->Height, Plan->Height, 1u, &Got, Txt, sizeof (Txt)) == 0) {
      why = Txt;
      break;
    }
    if (VpVectorCrc (Seg, Frame, &Exp, &Disp) == 0) {
      Test (Name, 0, "the vector header has no frame with this decode index");
      Vpd9DecFree (&D);
      VpPlanReset (Plan);
      return;
    }
    Info ("%s: frame %u (surface %u, display %u) crc 0x%08X expected 0x%08X", Name, (unsigned)Frame,
          (unsigned)Surface, (unsigned)Disp, Got, Exp);
    if ((Got != Exp) && (mismatch == 0)) {
      mismatch = 1;
      snprintf (First, sizeof (First), "frame %u (surface %u, display %u) crc 0x%08X expected 0x%08X",
                (unsigned)Frame, (unsigned)Surface, (unsigned)Disp, Got, Exp);
    }
  }
  Vpd9DecFree (&D);
  VpPlanReset (Plan);
  if (why != NULL) {
    Vpd9Unbuilt (V, Name, hr, why);
  } else if (mismatch != 0) {
    Vpd9Mismatch (V, Name, First);
  } else {
    Test (Name, 1, "");
  }
}

/* HEVC 的一段：按编码尺寸建表面，逐帧交图像参数、量化矩阵（有缩放表时）、片控制与码流，
   CRC32 只取裁剪后的可见尺寸，色度从编码高度 × 行距起。 */
static void
Vpd9DecHevc (VPD9 *V, const VDVH_SEGMENT *Seg)
{
  char        Name[96];
  VPD9_DECSET    D;
  HRESULT     hr = S_OK;
  const char *why = NULL;
  const int   Ten = (Seg->BitDepth >= 10u) ? 1 : 0;
  const UINT  Bps = (Ten != 0) ? 2u : 1u;
  const UINT  Ctb = 1u << Seg->CtbLog2;
  const UINT  Ctbs = ((Seg->CodedWidth + Ctb - 1u) / Ctb) * ((Seg->CodedHeight + Ctb - 1u) / Ctb);
  UINT        Frame;
  int         mismatch = 0;
  char        First[200];

  First[0] = '\0';
  snprintf (Name, sizeof (Name), "d9_dec_hevc-%s", Seg->Name);
  memset (&D, 0, sizeof (D));
  if (Vpd9SurfaceBuild (V, &D, Seg->CodedWidth, Seg->CodedHeight, 17u, (Ten != 0) ? VPD9_FMT_P010 : VPD9_FMT_NV12,
                        &hr) == 0) {
    Vpd9Unbuilt (V, Name, hr, (Ten != 0) ? "the P010 decode targets could not be created"
                                         : "the NV12 decode targets could not be created");
    Vpd9DecFree (&D);
    return;
  }
  if (Vpd9DecoderBuild (V, &D, (const GUID *)k_vpd9Guid[(Ten != 0) ? VPD9_PROFILE_HEVC_MAIN10 : VPD9_PROFILE_HEVC_MAIN],
                        1u, Name, &hr) == 0) {
    Vpd9Unbuilt (V, Name, hr, "the HEVC decoder could not be created");
    Vpd9DecFree (&D);
    return;
  }
  for (Frame = 0u; (why == NULL) && (Frame < Seg->FrameCount); Frame++) {
    const VDVH_FRAME *F = &Seg->Frames[Frame];
    UINT              Type[4];
    const void       *Src[4];
    UINT              Bytes[4];
    UINT              n = 0u;
    DXVA_PicParams_HEVC Pic;
    DXVA_Qmatrix_HEVC   Qm;
    uint32_t          Got = 0u;
    char              Txt[400];

    memcpy (&Pic, F->PicParams, sizeof (Pic));
    Type[n] = DXVA2_PictureParametersBufferType;
    Src[n] = &Pic;
    Bytes[n] = (UINT)sizeof (Pic);
    n++;
    if (F->Qmatrix != NULL) {
      memcpy (&Qm, F->Qmatrix, sizeof (Qm));
      Type[n] = DXVA2_InverseQuantizationMatrixBufferType;
      Src[n] = &Qm;
      Bytes[n] = (UINT)sizeof (Qm);
      n++;
    }
    Type[n] = DXVA2_SliceControlBufferType;
    Src[n] = F->Slices;
    Bytes[n] = (UINT)(F->SliceCount * sizeof (DXVA_Slice_HEVC_Short));
    n++;
    Type[n] = DXVA2_BitStreamDateBufferType;
    Src[n] = F->Data;
    Bytes[n] = (UINT)F->Bytes;
    n++;
    if (Vpd9Submit (V, &D, (UINT)Pic.CurrPic.Index7Bits, Type, Src, Bytes, n, Ctbs, &hr, &why) == 0) {
      break;
    }
    if (F->Display == 0u) {
      Info ("%s: frame %u (surface %u) is not displayed; output not compared", Name, (unsigned)Frame,
            (unsigned)Pic.CurrPic.Index7Bits);
      continue;
    }
    if (Vpd9ReadCrc (V, &D, (UINT)Pic.CurrPic.Index7Bits, Seg->Width, Seg->Height, Seg->CodedHeight, Bps, &Got, Txt,
                     sizeof (Txt)) == 0) {
      why = Txt;
      break;
    }
    Info ("%s: frame %u (surface %u) crc 0x%08X expected 0x%08X", Name, (unsigned)Frame,
          (unsigned)Pic.CurrPic.Index7Bits, Got, F->Crc32);
    if ((Got != F->Crc32) && (mismatch == 0)) {
      mismatch = 1;
      snprintf (First, sizeof (First), "frame %u (surface %u) crc 0x%08X expected 0x%08X", (unsigned)Frame,
                (unsigned)Pic.CurrPic.Index7Bits, Got, F->Crc32);
    }
  }
  Vpd9DecFree (&D);
  if (why != NULL) {
    Vpd9Unbuilt (V, Name, hr, why);
  } else if (mismatch != 0) {
    Vpd9Mismatch (V, Name, First);
  } else {
    Test (Name, 1, "");
  }
}

/* VP9 profile 0 的一段：一帧交图像参数、片控制与码流（没有量化矩阵），解进它的表面号那一层；
   隐藏帧不比输出，show_existing_frame 的帧不提交、读所指表面的输出。 */
static void
Vpd9DecVp9 (VPD9 *V, const VDV_VP9_SEGMENT *Seg)
{
  char         Name[96];
  VPD9_DECSET     D;
  VPP9_STATE   State;
  HRESULT      hr = S_OK;
  const char  *why = NULL;
  uint32_t     F;
  int          mismatch = 0;
  char         First[240];

  First[0] = '\0';
  snprintf (Name, sizeof (Name), "d9_dec_vp9-%s", Seg->Name);
  memset (&D, 0, sizeof (D));
  if (Vpd9SurfaceBuild (V, &D, Seg->Width, Seg->Height, VPP9_MAX_SURFACES, VPD9_FMT_NV12, &hr) == 0) {
    Vpd9Unbuilt (V, Name, hr, "the NV12 decode targets could not be created");
    Vpd9DecFree (&D);
    return;
  }
  if (Vpd9DecoderBuild (V, &D, (const GUID *)k_vpd9Guid[VPD9_PROFILE_VP9_P0], 1u, Name, &hr) == 0) {
    Vpd9Unbuilt (V, Name, hr, "the VP9 profile 0 decoder could not be created");
    Vpd9DecFree (&D);
    return;
  }
  Vpp9StateInit (&State);
  for (F = 0u; (why == NULL) && (F < Seg->FrameCount); F++) {
    const VDV_VP9_FRAME *Vf = &Seg->Frames[F];
    VPP9_HEADER          H;
    VPP9_DXVA            Dxva;
    uint32_t             Got = 0u;
    char                 Txt[400];
    char                 FrameName[160];

    snprintf (FrameName, sizeof (FrameName), "%s-%u", Seg->Name, (unsigned)F);
    if (Vpp9ParseHeader (Vf->Data, Vf->Bytes, &State.Slots, &H) != VPP9_OK) {
      Test (Name, 0, "the uncompressed header could not be parsed");
      Vpd9DecFree (&D);
      return;
    }
    if (Vf->ShowExisting != 0u) {
      const uint32_t Slot = H.ShowExistingRef;

      if ((Slot >= 8u) || (State.SlotSurface[Slot] == VPP9_NO_SURFACE)) {
        Test (Name, 0, "show_existing_frame refers to a slot that holds no surface");
        Vpd9DecFree (&D);
        return;
      }
      if (Vpd9ReadCrc (V, &D, State.SlotSurface[Slot], Seg->Width, Seg->Height, Seg->Height, 1u, &Got, Txt,
                       sizeof (Txt)) == 0) {
        why = Txt;
        break;
      }
      Info ("%s: show_existing_frame: slot %u holds surface %u; crc 0x%08X (want 0x%08X); the frame is not submitted",
            FrameName, (unsigned)Slot, (unsigned)State.SlotSurface[Slot], Got, Vf->Crc32);
      if ((Got != Vf->Crc32) && (mismatch == 0)) {
        mismatch = 1;
        snprintf (First, sizeof (First), "%s (show_existing_frame, surface %u) crc 0x%08X expected 0x%08X",
                  FrameName, (unsigned)State.SlotSurface[Slot], Got, Vf->Crc32);
      }
      continue;
    }
    if (Vpp9FrameBuild (&H, Vf->Bytes, &State, &Dxva) != VPP9_OK) {
      Test (Name, 0, "the DXVA structures could not be filled");
      Vpd9DecFree (&D);
      return;
    }
    {
      const UINT      Type[3] = { DXVA2_PictureParametersBufferType, DXVA2_SliceControlBufferType,
                                  DXVA2_BitStreamDateBufferType };
      const void     *Src[3];
      UINT            Bytes[3];
      const uint32_t  Surface = (uint32_t)Dxva.Pic.CurrPic.Index7Bits;

      Src[0] = &Dxva.Pic;
      Src[1] = &Dxva.Slice;
      Src[2] = Vf->Data;
      Bytes[0] = (UINT)sizeof (DXVA_PicParams_VP9);
      Bytes[1] = (UINT)sizeof (DXVA_Slice_VPx_Short);
      Bytes[2] = Vf->Bytes;
      if (Vpd9Submit (V, &D, Surface, Type, Src, Bytes, 3u, 0u, &hr, &why) == 0) {
        break;
      }
      if (Vf->ShowFrame == 0u) {
        Info ("%s: hidden frame submitted to surface %u; output not compared", FrameName, (unsigned)Surface);
        continue;
      }
      if (Vpd9ReadCrc (V, &D, Surface, Seg->Width, Seg->Height, Seg->Height, 1u, &Got, Txt, sizeof (Txt)) == 0) {
        why = Txt;
        break;
      }
      Info ("%s: surface %u crc 0x%08X expected 0x%08X", FrameName, (unsigned)Surface, Got, Vf->Crc32);
      if ((Got != Vf->Crc32) && (mismatch == 0)) {
        mismatch = 1;
        snprintf (First, sizeof (First), "%s (surface %u) crc 0x%08X expected 0x%08X", FrameName, (unsigned)Surface,
                  Got, Vf->Crc32);
      }
    }
  }
  Vpd9DecFree (&D);
  if (why != NULL) {
    Vpd9Unbuilt (V, Name, hr, why);
  } else if (mismatch != 0) {
    Vpd9Mismatch (V, Name, First);
  } else {
    Test (Name, 1, "");
  }
}

/* AV1 一段的解码对象与遍历状态（Vpda1Walk 的回调上下文）。 */
typedef struct {
  VPD9             *V;
  const VPDA1_SEG  *Seg;
  VPD9_DECSET          D;
  uint32_t          Bits;
  uint32_t          W;              /* 输出表面的宽高（这一段的最大值） */
  uint32_t          H;
  uint32_t          ShownW[VPDA1_SURFACE_POOL];
  uint32_t          ShownH[VPDA1_SURFACE_POOL];
  int               Broken;
  int               Build;
  int               Mismatch;
  char              First[240];     /* 第一处不符的读数（Mismatch 为 1 时） */
  HRESULT           Hr;
  char              Why[400];
} VPD9_AV1RUN;

/* 读回一个表面并按显示宽高算 MD5（Y，再色度的 U、V）。回 1 = 读到。 */
static int
Vpd9Av1Md5 (VPD9_AV1RUN *R, uint32_t Surface, uint32_t W, uint32_t H, char Hex[VPA_MD5_HEX_BYTES])
{
  IDirect3DSurface9 *Sys = NULL;
  IDirect3DSurface9 *Src;
  D3DLOCKED_RECT     Lr;
  const uint8_t     *p;
  const uint8_t     *Chroma;
  VPA_MD5            M;
  uint8_t            Digest[VPA_MD5_DIGEST_BYTES];
  const uint32_t     Ten = (R->Bits == VCODEC_AV1_BIT_DEPTH_10) ? 1u : 0u;

  if (Surface >= R->D.count) {
    snprintf (R->Why, sizeof (R->Why), "texture index %u is outside the %u surface(s)", (unsigned)Surface,
              (unsigned)R->D.count);
    return 0;
  }
  Src = R->D.surf[Surface];
  if (Vpd9ReadLock (R->V, Src, R->D.width, R->D.height, R->D.format, "the decode target", &Lr, &Sys, R->Why,
                    sizeof (R->Why)) == 0) {
    return 0;
  }
  p = (const uint8_t *)Lr.pBits;
  Chroma = p + ((size_t)Lr.Pitch * R->H);
  VpaMd5Init (&M);
  Vpda1Md5Plane (&M, p, (uint32_t)Lr.Pitch, H, W, R->Bits, Ten ? 2u : 1u, 0u);
  Vpda1Md5Plane (&M, Chroma, (uint32_t)Lr.Pitch, (H + 1u) / 2u, (W + 1u) / 2u, R->Bits, Ten ? 4u : 2u, 0u);
  Vpda1Md5Plane (&M, Chroma, (uint32_t)Lr.Pitch, (H + 1u) / 2u, (W + 1u) / 2u, R->Bits, Ten ? 4u : 2u,
                 Ten ? 2u : 1u);
  VpaMd5Final (&M, Digest);
  VpaMd5Hex (Digest, Hex);
  Vpd9ReadUnlock (Src, Sys);
  return 1;
}

/* Vpda1Walk 的回调：show_existing_frame 读所指表面；其余提交，显示帧读回比 MD5。 */
static int
Vpd9Av1Visit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VPD9_AV1RUN   *R = (VPD9_AV1RUN *)Ctx;
  char           Name[160];
  const uint32_t Surface = Item->Dx.Surface;
  char           Hex[VPA_MD5_HEX_BYTES];
  HRESULT        hr = S_OK;
  const char    *why = NULL;

  (void)Why;
  (void)Cap;
  snprintf (Name, sizeof (Name), "%s-%u", R->Seg->Name, (unsigned)Item->Index);
  if (Surface >= R->D.count) {
    R->Broken = 1;
    snprintf (R->Why, sizeof (R->Why), "%s: texture index %u is outside the pool of %u", Name, (unsigned)Surface,
              (unsigned)R->D.count);
    return 0;
  }
  if (Item->Dx.Submit == 0u) {
    if ((R->ShownW[Surface] == 0u) || (R->ShownH[Surface] == 0u)) {
      R->Broken = 1;
      snprintf (R->Why, sizeof (R->Why), "%s: show_existing_frame points at texture index %u, which has no output yet",
                Name, (unsigned)Surface);
      return 0;
    }
    if (Vpd9Av1Md5 (R, Surface, R->ShownW[Surface], R->ShownH[Surface], Hex) == 0) {
      char Txt[400];

      snprintf (Txt, sizeof (Txt), "%s", R->Why);
      R->Build = 1;
      R->Hr = S_OK;
      snprintf (R->Why, sizeof (R->Why), "%s: %s", Name, Txt);
      return 0;
    }
    Info ("%s: show_existing_frame texture index %u md5 %s expected %s", Name, (unsigned)Surface, Hex,
          R->Seg->Md5[Item->DisplayIndex]);
    if ((strcmp (Hex, R->Seg->Md5[Item->DisplayIndex]) != 0) && (R->Mismatch == 0)) {
      R->Mismatch = 1;
      snprintf (R->First, sizeof (R->First), "%s (show_existing_frame, texture index %u) md5 %s expected %s", Name,
                (unsigned)Surface, Hex, R->Seg->Md5[Item->DisplayIndex]);
    }
    return 1;
  }
  {
    const UINT  Type[3] = { DXVA2_PictureParametersBufferType, DXVA2_SliceControlBufferType,
                            DXVA2_BitStreamDateBufferType };
    const void *Src[3];
    UINT        Bytes[3];

    Src[0] = &Item->Dx.Pic;
    Src[1] = &Item->Dx.Tile[0];
    Src[2] = Item->Stream;
    Bytes[0] = (UINT)sizeof (DXVA_PicParams_AV1);
    Bytes[1] = (UINT)(sizeof (DXVA_Tile_AV1) * Item->Dx.TileCount);
    Bytes[2] = Item->StreamBytes;
    if (Vpd9Submit (R->V, &R->D, Surface, Type, Src, Bytes, 3u, 0u, &hr, &why) == 0) {
      R->Build = 1;
      R->Hr = hr;
      snprintf (R->Why, sizeof (R->Why), "%s: %s", Name, why);
      return 0;
    }
  }
  R->ShownW[Surface] = Item->Dx.Pic.width;
  R->ShownH[Surface] = Item->Dx.Pic.height;
  if (Item->Display == 0u) {
    Info ("%s: hidden frame submitted to texture index %u; output not compared", Name, (unsigned)Surface);
    return 1;
  }
  if (Item->DisplayIndex >= R->Seg->DisplayCount) {
    R->Broken = 1;
    snprintf (R->Why, sizeof (R->Why), "%s: display index %u is outside the %u MD5 line(s)", Name,
              (unsigned)Item->DisplayIndex, (unsigned)R->Seg->DisplayCount);
    return 0;
  }
  if (Vpd9Av1Md5 (R, Surface, Item->Dx.Pic.width, Item->Dx.Pic.height, Hex) == 0) {
    char Txt[400];

    snprintf (Txt, sizeof (Txt), "%s", R->Why);
    R->Build = 1;
    R->Hr = S_OK;
    snprintf (R->Why, sizeof (R->Why), "%s: %s", Name, Txt);
    return 0;
  }
  Info ("%s: texture index %u md5 %s expected %s", Name, (unsigned)Surface, Hex, R->Seg->Md5[Item->DisplayIndex]);
  if ((strcmp (Hex, R->Seg->Md5[Item->DisplayIndex]) != 0) && (R->Mismatch == 0)) {
    R->Mismatch = 1;
    snprintf (R->First, sizeof (R->First), "%s (texture index %u) md5 %s expected %s", Name, (unsigned)Surface, Hex,
              R->Seg->Md5[Item->DisplayIndex]);
  }
  return 1;
}

/* AV1 的一段：按这一段的最大宽高建表面（10 层），再逐帧走一遍。 */
static void
Vpd9DecAv1 (VPD9 *V, const VPDA1_SEG *S)
{
  char        Name[96];
  VPD9_AV1RUN R;
  VPDA1_MAX   M;
  char        Why[640];
  HRESULT     hr = S_OK;

  snprintf (Name, sizeof (Name), "d9_dec_av1-%s", S->Name);
  memset (&R, 0, sizeof (R));
  R.V = V;
  R.Seg = S;
  R.Bits = S->BitDepth;
  if (Vpda1MaxPass (S, &M, Why, sizeof (Why)) == 0) {
    Test (Name, 0, Why);
    return;
  }
  R.W = M.MaxWidth;
  R.H = M.MaxHeight;
  if (Vpd9SurfaceBuild (V, &R.D, R.W, R.H, VPDA1_SURFACE_POOL,
                        (S->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? VPD9_FMT_P010 : VPD9_FMT_NV12, &hr) == 0) {
    Vpd9Unbuilt (V, Name, hr, (S->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? "the P010 decode targets could not be created"
                                                                        : "the NV12 decode targets could not be created");
    Vpd9DecFree (&R.D);
    return;
  }
  if (Vpd9DecoderBuild (V, &R.D, (const GUID *)k_vpd9Guid[VPD9_PROFILE_AV1], 1u, Name, &hr) == 0) {
    Vpd9Unbuilt (V, Name, hr, "the AV1 Main decoder could not be created");
    Vpd9DecFree (&R.D);
    return;
  }
  if ((Vpda1Walk (S, Vpd9Av1Visit, &R, Why, sizeof (Why)) == 0) && (R.Broken == 0) && (R.Build == 0)) {
    R.Broken = 1;
    snprintf (R.Why, sizeof (R.Why), "%s: %s", S->Name, Why);
  }
  Vpd9DecFree (&R.D);
  if (R.Broken != 0) {
    Test (Name, 0, R.Why);
  } else if (R.Build != 0) {
    Vpd9Unbuilt (V, Name, R.Hr, R.Why);
  } else if (R.Mismatch != 0) {
    Vpd9Mismatch (V, Name, R.First);
  } else {
    Test (Name, 1, "");
  }
}

/* -d3d9dec 主入口：选适配器、建设备、逐段解四种编码的向量。 */
void
VpRunD3d9Dec (APP *A, int AdapterIndex, int ExpectH264, int ExpectHevc, int ExpectAv1)
{
  VPD9        V;
  const char *Why = NULL;
  const char *Vp9Need = NULL;
  char        StateWhy[640];
  uint32_t    I;

  if (Vpd9Open (&V, A, AdapterIndex, &Why) == 0) {
    /* 适配器或设备取不到：每一项各记 SKIP，名字与下面各段用的同一套。 */
    for (I = 0u; I < (uint32_t)VDV_SEGMENT_COUNT; I++) {
      char Name[96];

      snprintf (Name, sizeof (Name), "d9_dec_h264-%s", k_vdv_segments[I].Name);
      Skip (Name, Why);
    }
    for (I = 0u; I < (uint32_t)VDVH_SEGMENT_COUNT; I++) {
      char Name[96];

      snprintf (Name, sizeof (Name), "d9_dec_hevc-%s", k_vdvh_segments[I].Name);
      Skip (Name, Why);
    }
    for (I = 0u; I < (uint32_t)VDV_VP9_SEGMENT_COUNT; I++) {
      char Name[96];

      if (k_vdv_vp9_segments[I].Profile != 0u) {
        continue;   /* profile 2 的一段不在这里逐帧解，正常路径只写一行 INFO */
      }
      snprintf (Name, sizeof (Name), "d9_dec_vp9-%s", k_vdv_vp9_segments[I].Name);
      Skip (Name, Why);
    }
    for (I = 0u; I < (uint32_t)VDVA1_SEGMENT_COUNT; I++) {
      char Name[96];

      snprintf (Name, sizeof (Name), "d9_dec_av1-%s", k_vdva1_segments[I].Name);
      Skip (Name, Why);
    }
    Vpd9Close (&V);
    return;
  }
  Vpd9KmtOpen (&V);
  /* 读一次视频状态：解码本身按向量判，这一行把板上的节点状态写进同一次运行的日志，判读时与
     d9_caps_guids 的读数对照。读不到时解码照常进行。 */
  if (Vpd9ReadState (&V, StateWhy, sizeof (StateWhy)) == 0) {
    Info ("d9_dec: %s; the formats are decoded anyway and judged by the vectors", StateWhy);
  }
  Vpd9SetExpectNone (&V, ExpectH264, ExpectHevc, ExpectAv1);

  /* H.264：-expect-h264 off 时记 SKIP（开关关着时驱动不报这个 profile）。 */
  for (I = 0u; I < (uint32_t)VDV_SEGMENT_COUNT; I++) {
    char Name[96];

    snprintf (Name, sizeof (Name), "d9_dec_h264-%s", k_vdv_segments[I].Name);
    if (ExpectH264 == 0) {
      Skip (Name, "-expect-h264 off: this driver does not report the H.264 profile");
      continue;
    }
    Vpd9DecH264 (&V, &k_vdv_segments[I]);
  }
  /* HEVC：-expect-hevc off 时记 SKIP。 */
  for (I = 0u; I < (uint32_t)VDVH_SEGMENT_COUNT; I++) {
    char Name[96];

    snprintf (Name, sizeof (Name), "d9_dec_hevc-%s", k_vdvh_segments[I].Name);
    if (ExpectHevc == 0) {
      Skip (Name, "-expect-hevc off: this driver does not report the HEVC profiles");
      continue;
    }
    Vpd9DecHevc (&V, &k_vdvh_segments[I]);
  }
  /* VP9：只解 profile 0 的两段；第三段是 profile 2，各写一行 INFO。VP9 没有专利开关：读到了
     VIDEO_STATE 且按它推出的期望表要求 profile 0（节点 1 可用）时，没报出判 FAIL；读不到状态或节点 1
     不可用时，没报出记 SKIP。 */
  if (V.stateOk != 0) {
    uint32_t Want = 0u;
    uint32_t Optional = 0u;

    Vpd9CapsWant (&V.state, ExpectH264, ExpectHevc, ExpectAv1, &Want, &Optional);
    if ((Want & VPD9_BIT (VPD9_PROFILE_VP9_P0)) != 0u) {
      Vp9Need = "VIDEO_STATE reports the VDPU381 node available (VP9 has no switch)";
    }
  }
  for (I = 0u; I < (uint32_t)VDV_VP9_SEGMENT_COUNT; I++) {
    const VDV_VP9_SEGMENT *Seg = &k_vdv_vp9_segments[I];
    char                   Name[96];

    snprintf (Name, sizeof (Name), "d9_dec_vp9-%s", Seg->Name);
    if (Seg->Profile != 0u) {
      Info ("d9_dec_vp9: %s is profile %u; it is not decoded frame by frame here (the P010 path is covered by HEVC "
            "Main10)", Seg->Name, (unsigned)Seg->Profile);
      continue;
    }
    if (Vpd9DecRequire (&V, VPD9_PROFILE_VP9_P0, Name, Vp9Need) == 0) {
      continue;
    }
    Vpd9DecVp9 (&V, Seg);
  }
  /* AV1：报出才解。-expect-av1 off 时记 SKIP；未给时看驱动报没报，没报出记 SKIP；
     给了 on 而没报出时判 FAIL（开关打开时驱动应当报出这个 profile）。 */
  for (I = 0u; I < (uint32_t)VDVA1_SEGMENT_COUNT; I++) {
    VPDA1_SEG Seg;
    char      Name[96];

    Vpda1SegFromBuiltin (&Seg, &k_vdva1_segments[I]);
    snprintf (Name, sizeof (Name), "d9_dec_av1-%s", Seg.Name);
    if (ExpectAv1 == 0) {
      Skip (Name, "-expect-av1 off: this driver does not report the AV1 profile");
      continue;
    }
    if (Vpd9DecRequire (&V, VPD9_PROFILE_AV1, Name, (ExpectAv1 > 0) ? "-expect-av1 on" : NULL) == 0) {
      continue;
    }
    Vpd9DecAv1 (&V, &Seg);
  }
  Vpd9KmtClose (&V);
  Vpd9Close (&V);
}

/* ---- -d3d9mf ------------------------------------------------------------------------------------------------ */

/* 这一组走 vdecprobe_mf.h 的公共 MF 流程（MfOneSeg、MfCounters），这里只写 D3D9 一侧的回调。
   设备管理器由 DXVA2CreateDirect3DDeviceManager9 建，ResetDevice 把本设备交进去；系统解码器经它取
   IDirectXVideoDecoderService 自己建解码表面，输出样本的缓冲能 QueryInterface 出 IDirect3DSurface9。
   D3D9 一侧没有 ID3D10Multithread：设备建的时候带了 D3DCREATE_MULTITHREADED（Vpd9CreateDevice），
   设备管理器另在自己的锁里用这个设备 [推断]。 */
static HRESULT
Vpd9MfManager (void *Ctx, IUnknown **Dm, const char **Why)
{
  VPD9                    *V = (VPD9 *)Ctx;
  IDirect3DDeviceManager9 *M = NULL;
  UINT                     Token = 0u;
  HRESULT                  hr;

  hr = DXVA2CreateDirect3DDeviceManager9 (&Token, &M);
  if ((hr != S_OK) || (M == NULL)) {
    *Why = "DXVA2CreateDirect3DDeviceManager9 failed";
    return (hr != S_OK) ? hr : E_FAIL;
  }
  *Dm = (IUnknown *)M;
  hr = M->lpVtbl->ResetDevice (M, (IDirect3DDevice9 *)V->dev, Token);
  if (hr != S_OK) {
    *Why = "IDirect3DDeviceManager9::ResetDevice with this device failed";
    return FAILED (hr) ? hr : E_FAIL;
  }
  return S_OK;
}

/* 从输出样本取 IDirect3DSurface9：先对样本的缓冲 QueryInterface，不成再经 IMFGetService 的
   MR_BUFFER_SERVICE 取（两种写法都是 D3D9 的 DX 表面缓冲对外暴露表面的方式 [推断]）；
   *hasSurface = 1 表示取到；*devMismatch = 1 表示表面的 GetDevice 不是本设备。调用方 Release 表面。 */
static IDirect3DSurface9 *
Vpd9MfSurfaceFromSample (IMFSample *Sample, VPD9 *V, int *hasSurface, int *devMismatch)
{
  IDirect3DSurface9 *Surf = NULL;
  IMFMediaBuffer    *Mb = NULL;
  IMFGetService     *Gs = NULL;
  IDirect3DDevice9  *Dev = NULL;
  HRESULT            hr;

  *hasSurface = 0;
  *devMismatch = 0;
  if ((Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Mb) != S_OK) || (Mb == NULL)) {
    return NULL;
  }
  hr = Mb->lpVtbl->QueryInterface (Mb, &k_vpd9IidSurface9, (void **)&Surf);
  if ((hr != S_OK) || (Surf == NULL)) {
    hr = Mb->lpVtbl->QueryInterface (Mb, &IID_IMFGetService, (void **)&Gs);
    if ((hr == S_OK) && (Gs != NULL)) {
      (void)Gs->lpVtbl->GetService (Gs, &k_vpd9MRBufferService, &k_vpd9IidSurface9, (void **)&Surf);
      Gs->lpVtbl->Release (Gs);
    }
  }
  Mb->lpVtbl->Release (Mb);
  if (Surf == NULL) {
    return NULL;
  }
  *hasSurface = 1;
  if ((Surf->lpVtbl->GetDevice (Surf, &Dev) != S_OK) || (Dev == NULL)) {
    *devMismatch = 1;
  } else {
    if (Dev != (IDirect3DDevice9 *)V->dev) {
      *devMismatch = 1;
    }
    Dev->lpVtbl->Release (Dev);
  }
  return Surf;
}

/* 一帧：取表面，判所属设备，按表面的描述尺寸定色度起始行（Vpd9MfReadGeom），锁住读回算 CRC32。 */
static void
Vpd9MfRead (void *Ctx, IMFSample *Sample, UINT W, UINT H, MF_FRAME *F)
{
  VPD9              *V = (VPD9 *)Ctx;
  IDirect3DSurface9 *Surf = Vpd9MfSurfaceFromSample (Sample, V, &F->HasBuffer, &F->DevMismatch);
  D3DSURFACE_DESC    Sd;
  HRESULT            Dh;
  unsigned           ChromaRow = 0u;
  int                ok = 0;

  if (Surf == NULL) {
    return;
  }
  memset (&Sd, 0, sizeof (Sd));
  Dh = Surf->lpVtbl->GetDesc (Surf, &Sd);
  if (Dh != S_OK) {
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "IDirect3DSurface9::GetDesc failed hr=0x%08lx", (unsigned long)Dh);
  } else if (Vpd9MfReadGeom (W, H, (unsigned)Sd.Width, (unsigned)Sd.Height, &ChromaRow) == 0) {
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the output surface is %ux%u, smaller than the %ux%u frame",
              (unsigned)Sd.Width, (unsigned)Sd.Height, (unsigned)W, (unsigned)H);
  } else {
    snprintf (F->Detail, sizeof (F->Detail), "surface=%ux%u chroma-row=%u", (unsigned)Sd.Width, (unsigned)Sd.Height,
              ChromaRow);
    if (Vpd9CrcSurface (V, Surf, (UINT)Sd.Width, (UINT)Sd.Height, Sd.Format, W, H, ChromaRow, 1u, &F->Crc, F->ReadWhy,
                        sizeof (F->ReadWhy)) != 0) {
      ok = 1;
    }
  }
  if (ok == 0) {
    F->ReadFail = 1;
    Info ("mf: an output surface could not be read back: %s", F->ReadWhy);
  }
  Surf->lpVtbl->Release (Surf);
}

static void
Vpd9MfUnbuilt (void *Ctx, const char *Name, HRESULT Hr, const char *What)
{
  Vpd9Unbuilt ((const VPD9 *)Ctx, Name, Hr, What);
}

static void
Vpd9MfMismatch (void *Ctx, const char *Name, const char *First)
{
  Vpd9Mismatch ((const VPD9 *)Ctx, Name, First);
}

/* -d3d9mf 的 MPEG-2 读法：Vpd9MfSurfaceFromSample 判样本带 IDirect3DSurface9 且属于本设备，
   Vpd9ReadLock 读回后抽两个平面（色度从表面的描述高度行起，与 Vpd9CrcSurface 同一口径）。
   Stride 是软件实例的 contiguous 行距，表面路径不用它。 */
static void
Vpd9MfMpeg2Read (void *Ctx, IMFSample *Sample, UINT W, UINT H, UINT Stride, MF_MPEG2_FRAME *F)
{
  VPD9              *V = (VPD9 *)Ctx;
  IDirect3DSurface9 *Surf = Vpd9MfSurfaceFromSample (Sample, V, &F->HasBuffer, &F->DevMismatch);
  D3DSURFACE_DESC    Sd;
  D3DLOCKED_RECT     Lr;
  IDirect3DSurface9 *Sys = NULL;
  UINT               ChromaRow = 0u;
  UINT               row;
  char               Why[400];

  (void)Stride;
  if (Surf == NULL) {
    return;
  }
  memset (&Sd, 0, sizeof (Sd));
  if (Surf->lpVtbl->GetDesc (Surf, &Sd) != S_OK) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "IDirect3DSurface9::GetDesc failed on the MPEG-2 output surface");
  } else if (Vpd9MfReadGeom (W, H, (unsigned)Sd.Width, (unsigned)Sd.Height, &ChromaRow) == 0) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the output surface is %ux%u, smaller than the %ux%u frame",
              (unsigned)Sd.Width, (unsigned)Sd.Height, (unsigned)W, (unsigned)H);
  } else if (Vpd9ReadLock (V, Surf, Sd.Width, Sd.Height, Sd.Format, "the MPEG-2 output surface", &Lr, &Sys, Why,
                           sizeof (Why)) == 0) {
    F->ReadFail = 1;
    snprintf (F->ReadWhy, sizeof (F->ReadWhy), "%s", Why);
  } else {
    F->Planes.Luma = (uint8_t *)malloc ((size_t)W * H);
    F->Planes.Chroma = (uint8_t *)malloc ((size_t)W * (H / 2u));
    F->Planes.W = W;
    F->Planes.H = H;
    if ((F->Planes.Luma == NULL) || (F->Planes.Chroma == NULL)) {
      MfMpeg2PlanesFree (&F->Planes);
      F->ReadFail = 1;
      snprintf (F->ReadWhy, sizeof (F->ReadWhy), "the %ux%u NV12 frame does not fit in memory", (unsigned)W,
                (unsigned)H);
    } else {
      for (row = 0u; row < H; row++) {
        memcpy (F->Planes.Luma + ((size_t)row * W), (const uint8_t *)Lr.pBits + ((size_t)row * (size_t)Lr.Pitch), W);
      }
      for (row = 0u; row < (H / 2u); row++) {
        memcpy (F->Planes.Chroma + ((size_t)row * W),
                (const uint8_t *)Lr.pBits + (((size_t)ChromaRow + row) * (size_t)Lr.Pitch), W);
      }
      snprintf (F->Detail, sizeof (F->Detail), "surface=%ux%u chroma-row=%u", (unsigned)Sd.Width,
                (unsigned)Sd.Height, ChromaRow);
    }
    Vpd9ReadUnlock (Surf, Sys);
  }
  Surf->lpVtbl->Release (Surf);
}

/* -d3d9mf 主入口：起 MF、选适配器、建设备、按所选适配器的 LUID 开 KMT 设备（读计数用），
   解 Main 与 High 两段，最后数一次作业。-expect-h264 off 时驱动不报 H.264，系统解码器不在本设备上解，
   四项各记 SKIP 并写原因；d9_mf_mpeg2（系统的 MPEG-2 解码器，vdecprobe_mf.h 的 MfMpeg2Item）与
   -expect-h264 无关，开关关着时也运行，所以设备与 KMT 设备在开关关着时同样要建。 */
void
VpRunD3d9Mf (APP *A, int AdapterIndex, int ExpectOn)
{
  static const char *k_all[5] = { "d9_mf_build", "d9_mf_main", "d9_mf_high", "d9_mf_counters", "d9_mf_mpeg2" };
  VPD9        V;
  MF_API      Api;
  MF_MPEG2_API M2;
  const char *Why = NULL;
  HRESULT     hr;
  int         comInit = 0;
  int         mfInit = 0;
  int         i;

  hr = CoInitializeEx (NULL, COINIT_MULTITHREADED);
  if (SUCCEEDED (hr)) {
    comInit = 1;
  } else if (hr != RPC_E_CHANGED_MODE) {
    Info ("d9_mf_build: CoInitializeEx failed hr=0x%08lx", (unsigned long)hr);
    for (i = 0; i < 5; i++) {
      Skip (k_all[i], "CoInitializeEx failed");
    }
    return;
  }
  hr = MFStartup (MF_VERSION, MFSTARTUP_FULL);
  if (hr != S_OK) {
    Info ("d9_mf_build: MFStartup failed hr=0x%08lx", (unsigned long)hr);
    for (i = 0; i < 5; i++) {
      Skip (k_all[i], "MFStartup failed");
    }
    if (comInit != 0) {
      CoUninitialize ();
    }
    return;
  }
  mfInit = 1;

  if (Vpd9Open (&V, A, AdapterIndex, &Why) == 0) {
    for (i = 0; i < 5; i++) {
      Skip (k_all[i], Why);
    }
    Vpd9Close (&V);
  } else {
    Vpd9KmtOpen (&V);
    memset (&Api, 0, sizeof (Api));
    Api.Manager = Vpd9MfManager;
    Api.Read = Vpd9MfRead;
    Api.Unbuilt = Vpd9MfUnbuilt;
    Api.Mismatch = Vpd9MfMismatch;
    Api.Ctx = &V;
    Api.Foreign = V.foreign;
    Api.Buffer = "IDirect3DSurface9";
    Api.Tag = "d3d9-surface";
    if (ExpectOn == 0) {
      const char *OffWhy = "-expect-h264 off: this driver does not report the H.264 profile, so the system decoder "
                           "does not decode on this device";

      for (i = 0; i < 4; i++) {
        Skip (k_all[i], OffWhy);
      }
    } else if (MfOneSeg (&Api, &k_vdv_segments[1], "d9_mf_main", "d9_mf_build") == 0) {
      Skip ("d9_mf_high", "d9_mf_build did not succeed");
      Skip ("d9_mf_counters", "d9_mf_build did not succeed");
    } else {
      (void)MfOneSeg (&Api, &k_vdv_segments[2], "d9_mf_high", NULL);
      MfCounters (A, &Api, &V.kmt, "d9_mf_counters");
    }
    memset (&M2, 0, sizeof (M2));
    M2.Manager = Vpd9MfManager;
    M2.ReadPlanes = Vpd9MfMpeg2Read;
    M2.Unbuilt = Vpd9MfUnbuilt;
    M2.Ctx = &V;
    M2.Foreign = V.foreign;
    M2.Buffer = "IDirect3DSurface9";
    MfMpeg2Item (&M2, A, &V.kmt, "d9_mf_mpeg2");
    Vpd9KmtClose (&V);
    Vpd9Close (&V);
  }
  if (mfInit != 0) {
    (void)MFShutdown ();
  }
  if (comInit != 0) {
    CoUninitialize ();
  }
}

#endif /* VDECPROBE_D3D9_PURE */
#endif /* VDECPROBE_D3D9_H */
