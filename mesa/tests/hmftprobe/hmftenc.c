/*
 * gpu-win/mesa/tests/hmftprobe/hmftenc.c：硬件视频编码 MFT 的端到端编码探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-HMFT
 *
 * 用途：用上游 Media Foundation 前端编出的硬件编码 MFT 编一段 NV12 图样并核对，判定这个 MFT 能否在
 * 选定的适配器上编码。两个 MFT 的 CLSID 与友好名取自 hmftreg.h；用法、输出行与读数见
 * docs/video/encode/hmft/testing.md。图样只写进内存，不开窗口，屏幕上不绘制任何内容，不写注册表。
 *
 * 用法（程序输出全部是英文：经 ssh 传回的中文会成为乱码）：
 *   hmftenc.exe -codec h264|hevc (-dll <MFT 的 DLL 全路径> | -enum)
 *               [-adapter <DXGI 序号>] [-frames <n>] [-qp <q> | -cbr <kbps>] [-norate]
 *               [-width <w> -height <h>] [-save <文件>] [-order upstream|chromium] [-input mem|gpu|gpu-shared]
 *   hmftenc.exe -codec h264|hevc -sinkwriter [-manager d3d12|d3d11|none] [-expect-ours]
 *               [-frames <n>] [-adapter <DXGI 序号>] [-save <文件>] [-input mem|gpu|gpu-shared]
 *
 * -norate（只配 -dll 与 -enum）：输出类型不带 MF_MT_AVG_BITRATE，宽高与帧率照旧设。用来走 HMFT 在缺这个
 * 属性时按分辨率与帧率推缺省码率那一路（MFT 侧写一行 MFE_INFO 给出推出的值，驱动侧不再出现 target_bps=0 的
 * 拒收）。Sink Writer 与 Chromium 都自带码率属性，所以正常跑测覆盖不到这一路。读数见
 * docs/video/encode/hmft/testing.md。
 *
 * 三种模式：
 *   -dll         LoadLibraryW 全路径，经 DllGetClassObject 与类工厂实例化，不经注册表。用于电脑上的自测。
 *   -enum        MFTEnum2 在选定适配器上以 0x44（硬件加排序）枚举，按 MFT_TRANSFORM_CLSID_Attribute 找到
 *                表里的 CLSID 再 ActivateObject。用于开发板判据，前提是驱动包已注册该 MFT。
 *   -sinkwriter  由 Sink Writer 按系统的注册与排序选编码器，编一段写进 MP4，再用 Source Reader 读回核对。
 *
 * 建立次序（-dll 与 -enum）：缺省 upstream 照上游单测，先 MFT_MESSAGE_SET_D3D_MANAGER，再设码率与输出、输入
 * 类型；-order chromium 照 Chromium 的 MediaFoundationVideoEncodeAccelerator::Initialize，先设码率与输出、输入
 * 类型，最后才给设备管理器 [参考: ext-src\chromium-mf-encode\media_foundation_video_encode_accelerator_win.cc:530-541,659-710]。
 *
 * 适配器：给了 -adapter 用它；否则按 mesa/tests/common/adapterpick.h 选本驱动的适配器；都没有时取第一个
 * 非软件适配器中 D3D12 报告支持该编码的一个（电脑上是别家显卡）。
 *
 * 输入（-input）：缺省 mem 交系统内存的 NV12，MFT 自己拷进 D3D12 资源。gpu 与 gpu-shared 在选定适配器上建
 * D3D11 设备（带视频支持与多线程保护），设备管理器装这个 D3D11 设备，每帧建一张 NV12 纹理、包成 DXGI 表面
 * 缓冲交出，走上游前端 encode.cpp 的 D3D11 输入路径：
 *   gpu          纹理只带 D3D11_BIND_RENDER_TARGET、不可共享（与 Sink Writer 插入的视频处理器的输出相同），
 *                前端 CreateSharedHandle 失败，另建一张可共享的 NV12 拷进去，再在 D3D12 一侧打开那一张；
 *   gpu-shared   纹理带 D3D11_RESOURCE_MISC_SHARED_NTHANDLE，前端直接在 D3D12 一侧打开它。
 * 两种都经共享栅栏同步：前端在 D3D11 的立即上下文上 Signal，D3D12 编码队列 Wait。每帧先从 STAGING 拷一遍平灰
 * 的哨兵（Y=200、UV=128），再拷图样，交出之前 Flush；编码器读到哨兵说明它读在 D3D11 的拷贝完成之前。
 *
 * 逐帧判读（H.264）：直接驱动模式用系统软件解码器整段解码，Sink Writer 模式用 Source Reader 把 MP4 解成
 * NV12；每帧与四个候选（本帧图样、上一帧图样、哨兵、全 0）比均方误差，归到最近的一类，最近的一类亮度 PSNR
 * 仍低于 15 dB 时归 other。行 FRAME 写首帧、末帧与每类不符第一次出现的一帧，FRAMES 一行写各类计数；有一帧
 * 不是 match 即判 FAIL，各家适配器一样（与只在本驱动适配器上判的 PSNR 下限不同）。
 */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <mfobjects.h>
#include <mfreadwrite.h>
#include <codecapi.h>
#include <strmif.h>
#include <d3d12.h>
#include <d3d12video.h>
#include <dxgi1_2.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
/* d3dkmthk.h 要 NTSTATUS，windows.h 不提供；本程序只用它查适配器类型位。 */
typedef LONG NTSTATUS;
#include <d3dkmthk.h>
#include "hmftreg.h"
#include "../common/adapterpick.h"
#include "../vencprobe/vencprobe_core.h"
#include "../vencprobe/vencprobe_mf.h"

/* -frames 的上限。H.264 的核对用系统解码器整段解码，一段最多取出 VPMF_MAX_FRAMES 帧；
 * 超过时解码一步失败，因此命令行直接拒绝更大的值。 */
#define ENC_MAX_FRAMES VPMF_MAX_FRAMES

/* 看门狗每个阶段的上限（毫秒）。IMFMediaEventGenerator::GetEvent、WriteSample 与 Finalize 都没有超时
 * 参数，MFT 或驱动停止响应时主线程会一直等待；因此由看门狗线程按阶段限时。建立阶段的每一步（StepBegin）各算
 * 一个阶段：上游 MFT 设置设备管理器与输出类型时各读一遍或两遍编码能力，每遍向驱动发出约 2700 次能力查询，
 * 几步合计的耗时随驱动日志的写盘量变化，限时只用来查出停在某一个调用里不返回的情况。 */
#define ENC_STAGE_MS 30000u

/* 30 帧每秒：样本时间与时长的单位是 100 ns。 */
#define ENC_FPS 30u
#define ENC_FRAME_DURATION 333333

/* CQP 与 Sink Writer 模式下输出类型的平均码率。CQP 时码率由 QP 决定，这个值只用于满足输出类型的必填项。 */
#define ENC_CQP_BITRATE 2000000u

/* 本驱动适配器的 DXGI VendorId（开发板实测）。PSNR 下限只在这个适配器上判。 */
#define ENC_RK3588_VENDOR_ID ADPICK_RK3588_VENDOR_ID

/* HEVC 核对一次送进 VpcCheckH265Syntax 的帧数。核对器一次最多 64 个 NAL；上游每个访问单元写 AUD 与片，
 * 第一组另带参数集：第一组 3 + 5 + 2 × 19 = 46 个 NAL，其后每组 3 + 2 × 20 = 43 个，都在上限之内。 */
#define ENC_HEVC_GROUP 20u

/* VerifySyntax 把 HEVC 的两份期望结构按字节整体写 0xFF，靠的是每个字段都是 uint32_t、写满之后即为
 * VPC_H265_NOCARE。这里按大小核：大小不是 uint32_t 的整数倍时编译失败。字段是同为 4 字节的别的类型
 * （例如 int32_t、float）时查不出，结构的字段类型须与那一处一并核对。 */
_Static_assert(sizeof(VPC_H265_EXPECT) % sizeof(uint32_t) == 0, "VPC_H265_EXPECT must hold only uint32_t fields");
_Static_assert(sizeof(VPC_H265_FRAME_WANT) % sizeof(uint32_t) == 0,
               "VPC_H265_FRAME_WANT must hold only uint32_t fields");
_Static_assert(VPC_H265_NOCARE == 0xFFFFFFFFu, "memset 0xFF must give VPC_H265_NOCARE");

enum { ENC_MGR_D3D12 = 0, ENC_MGR_D3D11 = 1, ENC_MGR_NONE = 2 };
static const char *const EncMgrName[] = {"d3d12", "d3d11", "none"};

/* -input：见文件头。 */
enum { ENC_IN_MEM = 0, ENC_IN_GPU = 1, ENC_IN_GPU_SHARED = 2 };
static const char *const EncInName[] = {"mem", "gpu", "gpu-shared"};

/* GPU 输入每帧先拷的哨兵：整帧平灰，与图样 A（亮度渐变、色度随帧号变）和全 0 都差得远。 */
#define ENC_SENTINEL_Y 200u
#define ENC_SENTINEL_UV 128u

/* 逐帧判读：最近的候选亮度 PSNR 低于这个值时归 other（四个候选哪一个都不像）。 */
#define ENC_JUDGE_OTHER_DB 15.0

/* 逐帧判读的类别；候选的次序与前四类相同。 */
enum { ENC_FR_MATCH = 0, ENC_FR_PREVIOUS, ENC_FR_SENTINEL, ENC_FR_ZERO, ENC_FR_OTHER, ENC_FR_KINDS };
static const char *const EncFrName[ENC_FR_KINDS] = {"match", "previous", "sentinel", "zero", "other"};

/* 一次命令行。指针指向 argv 里的字符串。 */
typedef struct {
  const HmftCodec *codec;
  int hevc;
  const WCHAR *dllPath;    /* -dll；其余模式为 NULL */
  int useEnum;
  int sinkWriter;
  int manager;             /* -manager：ENC_MGR_* */
  int managerGiven;
  int expectOurs;
  int chromiumOrder;       /* -order chromium：输出、输入类型在 SET_D3D_MANAGER 之前 */
  int adapter;            /* -adapter；-1 = 自动选择 */
  uint32_t frames;
  uint32_t qp;
  uint32_t kbps;           /* -cbr；0 = CQP */
  int rateGiven;
  int noRate;              /* -norate：输出类型不设 MF_MT_AVG_BITRATE，验 MFT 自己推缺省码率那一路 */
  uint32_t width;
  uint32_t height;
  const WCHAR *savePath;
  int input;               /* -input：ENC_IN_* */
  int inputGiven;
} EncArgs;

/* 运行期持有的系统对象，统一由 EncRelease 释放。 */
typedef struct {
  IDXGIFactory1 *factory;
  UINT adapterCount;
  IDXGIAdapter1 *adapters[ADPICK_MAX_ADAPTERS];
  DXGI_ADAPTER_DESC1 desc[ADPICK_MAX_ADAPTERS];
  char descU8[ADPICK_MAX_ADAPTERS][256];
  int chosen;              /* 选中的适配器序号 */
  ID3D12Device *dev;
  ID3D11Device *dev11;     /* -sinkwriter -manager d3d11 与 -input gpu、gpu-shared */
  ID3D11DeviceContext *ctx11;
  ID3D11Texture2D *stage[2]; /* GPU 输入的 STAGING 纹理：0 = 哨兵，1 = 图样 */
  IMFDXGIDeviceManager *mgr;
  UINT token;
  HMODULE dll;             /* -dll 装载的模块 */
  IMFTransform *mft;
  IMFMediaEventGenerator *gen;
  ICodecAPI *codecapi;
  IMFSinkWriter *writer;
  IMFSourceReader *reader;
  WCHAR mp4[MAX_PATH];
  int deleteMp4;           /* 1 = 临时 MP4，释放时删除 */
} Enc;

/* 第一处失败的原因，作为末行 FAIL 的括号内容。 */
static char g_Why[512];

/* 编码输出：整段 Annex B 字节，每帧的起点与清洁点。g_FrameStart[i + 1] 是第 i 帧的终点。 */
static UINT8 *g_Stream;
static size_t g_StreamBytes;
static size_t g_StreamCap;
static size_t g_FrameStart[ENC_MAX_FRAMES + 1];
static UINT32 g_FrameClean[ENC_MAX_FRAMES];
static UINT32 g_FrameCount;

/* 看门狗的状态。WatchStage 换阶段时置 g_WatchChanged，看门狗按新期限重新等待；结束时置 g_WatchDone。
 * 阶段名与期限由 g_WatchLock 一起保护：主线程在锁内整串复制阶段名并改期限，看门狗在锁内同时取期限与阶段名，
 * 超时行写出的阶段名一定是那个期限所属的阶段。 */
static SRWLOCK g_WatchLock = SRWLOCK_INIT;
static char g_WatchStage[160] = "setup";
static LONG64 g_WatchDeadline;
static volatile LONG g_FramesIn;
static volatile LONG g_FramesOut;
static HANDLE g_WatchDone;
static HANDLE g_WatchChanged;

/* 建立阶段的逐步记录：每个可能停在 MFT 或驱动里的调用是一步，序号从 1 起。只由主线程读写。 */
static unsigned g_SetupStep;
static const char *g_SetupCall;
static ULONGLONG g_SetupT0;

/* ---- 输出 ------------------------------------------------------------------------------------------------------------ */

/* 宽字符串转成 UTF-8 写进 buf 并返回 buf；s 为 NULL 时写 "-"，转换失败时写 "?"。 */
static const char *U8(const WCHAR *s, char *buf, int cb)
{
  if (!s) snprintf(buf, (size_t)cb, "-");
  else if (!WideCharToMultiByte(CP_UTF8, 0, s, -1, buf, cb, NULL, NULL)) snprintf(buf, (size_t)cb, "?");
  return buf;
}

static const char *GuidStr(const GUID *g, char *buf, int cb)
{
  WCHAR w[40];
  return U8(StringFromGUID2(g, w, 40) ? w : L"?", buf, cb);
}

/* 记下失败原因。返回 0，调用处直接 return。已有原因时不覆盖：末行写第一处原因。 */
static int Why(const char *fmt, ...)
{
  va_list ap;
  if (g_Why[0]) return 0;
  va_start(ap, fmt);
  vsnprintf(g_Why, sizeof(g_Why), fmt, ap);
  va_end(ap);
  return 0;
}

/* 一步被拒：写一行 step 行，并记下原因（末尾补上 HRESULT）。返回 0。 */
static int StepFail(const char *step, HRESULT hr, const char *fmt, ...)
{
  char buf[400];
  va_list ap;
  printf("step %s: FAIL hr=0x%08lX\n", step, (unsigned long)hr);
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  return Why("%s (hr=0x%08lX)", buf, (unsigned long)hr);
}

/* 命令行错误：直接写末行，退出码 2。 */
static int UsageFail(const char *fmt, ...)
{
  char buf[400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  printf("hmftenc: FAIL (%s)\n", buf);
  return 2;
}

/* ---- 看门狗 ---------------------------------------------------------------------------------------------------------- */

/* 换阶段：阶段名整串复制进 g_WatchStage（调用处的缓冲可以随后复用），期限从现在起算 ENC_STAGE_MS。 */
static void WatchStage(const char *stage)
{
  AcquireSRWLockExclusive(&g_WatchLock);
  snprintf(g_WatchStage, sizeof(g_WatchStage), "%s", stage);
  g_WatchDeadline = (LONG64)(GetTickCount64() + ENC_STAGE_MS);
  ReleaseSRWLockExclusive(&g_WatchLock);
  if (g_WatchChanged) SetEvent(g_WatchChanged);
}

/* 期限到了仍未换阶段时写 FAIL 末行并结束进程。不做清理：此时 MFT 可能停在驱动里，Release 也会等待它。 */
static DWORD WINAPI WatchdogThread(LPVOID unused)
{
  (void)unused;
  for (;;) {
    HANDLE h[2] = {g_WatchDone, g_WatchChanged};
    char stage[sizeof(g_WatchStage)];
    LONG64 now, deadline;
    AcquireSRWLockShared(&g_WatchLock);
    now = (LONG64)GetTickCount64();
    deadline = g_WatchDeadline;
    memcpy(stage, g_WatchStage, sizeof(stage));
    ReleaseSRWLockShared(&g_WatchLock);
    if (now >= deadline) {
      printf("hmftenc: FAIL (%s did not finish within %u s: frames_in=%ld frames_out=%ld)\n", stage,
             ENC_STAGE_MS / 1000u, (long)g_FramesIn, (long)g_FramesOut);
      (void)fflush(stdout);
      TerminateProcess(GetCurrentProcess(), 1);
    }
    if (WaitForMultipleObjects(2, h, FALSE, (DWORD)(deadline - now)) == WAIT_OBJECT_0) return 0;
  }
}

static void WatchStart(void)
{
  HANDLE t = NULL;
  WatchStage("setup");
  g_WatchDone = CreateEventW(NULL, TRUE, FALSE, NULL);
  g_WatchChanged = CreateEventW(NULL, FALSE, FALSE, NULL);
  if (g_WatchDone && g_WatchChanged) t = CreateThread(NULL, 0, WatchdogThread, NULL, 0, NULL);
  if (t) CloseHandle(t);
  else printf("INFO the watchdog could not be started (error %lu); the run has no time limit\n",
              (unsigned long)GetLastError());
}

/* 建立阶段的一步开始：写 begin 行，并把看门狗的阶段换成这一步（每一步各有 ENC_STAGE_MS 的期限，超时的
 * FAIL 行写出停在第几步、哪一个调用）。call 是字符串常量。 */
static void StepBegin(const char *call)
{
  char stage[160];
  g_SetupCall = call;
  snprintf(stage, sizeof(stage), "setup step %u (%s)", ++g_SetupStep, call);
  printf("SETUP step=%u call=%s begin\n", g_SetupStep, call);
  g_SetupT0 = GetTickCount64();
  WatchStage(stage);
}

/* 建立阶段的一步结束：写这一步的返回值与耗时（毫秒），原样返回 hr。阶段换成"第 N 步之后"：两步之间没有包成
 * 步骤的调用超时时，FAIL 行写 "setup after step N (<调用>)"，不会算到已经返回的第 N 步头上。 */
static HRESULT StepEnd(HRESULT hr)
{
  char stage[160];
  printf("SETUP step=%u call=%s hr=0x%08lX ms=%llu\n", g_SetupStep, g_SetupCall, (unsigned long)hr,
         (unsigned long long)(GetTickCount64() - g_SetupT0));
  snprintf(stage, sizeof(stage), "setup after step %u (%s)", g_SetupStep, g_SetupCall);
  WatchStage(stage);
  return hr;
}

/* ---- 适配器与设备 ---------------------------------------------------------------------------------------------------- */

/* 查适配器类型位（D3DKMT_ADAPTERTYPE.Value）。成功返回 0，失败返回 NTSTATUS。 */
static ULONG AdapterTypeBits(LUID luid, uint32_t *bits)
{
  D3DKMT_OPENADAPTERFROMLUID oa;
  D3DKMT_ADAPTERTYPE at;
  D3DKMT_QUERYADAPTERINFO q;
  D3DKMT_CLOSEADAPTER ca;
  NTSTATUS st;

  memset(&oa, 0, sizeof(oa));
  oa.AdapterLuid = luid;
  st = D3DKMTOpenAdapterFromLuid(&oa);
  if (st != 0) return (ULONG)st;
  memset(&at, 0, sizeof(at));
  memset(&q, 0, sizeof(q));
  q.hAdapter = oa.hAdapter;
  q.Type = KMTQAITYPE_ADAPTERTYPE;
  q.pPrivateDriverData = &at;
  q.PrivateDriverDataSize = (UINT)sizeof(at);
  st = D3DKMTQueryAdapterInfo(&q);
  memset(&ca, 0, sizeof(ca));
  ca.hAdapter = oa.hAdapter;
  (void)D3DKMTCloseAdapter(&ca);
  if (st != 0) return (ULONG)st;
  *bits = (uint32_t)at.Value;
  return 0u;
}

/* 建 D3D12 设备：先 11_0，再 1_0_CORE。本驱动不报告 12_1；上游 MFT 自己建设备时同样回退到这两级。 */
static HRESULT CreateDevice12(IDXGIAdapter1 *adapter, ID3D12Device **out)
{
  HRESULT hr = D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)out);
  if (FAILED(hr)) hr = D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_1_0_CORE, &IID_ID3D12Device, (void **)out);
  if (FAILED(hr)) *out = NULL;
  return hr;
}

/* 查 D3D12_FEATURE_VIDEO_ENCODER_CODEC。上游 MFT 取到设备后查同一项，不支持时拒绝该设备。 */
static HRESULT CodecSupported(ID3D12Device *dev, const EncArgs *a, int *supported)
{
  ID3D12VideoDevice *vd = NULL;
  D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC data;
  HRESULT hr;

  *supported = 0;
  hr = ID3D12Device_QueryInterface(dev, &IID_ID3D12VideoDevice, (void **)&vd);
  if (FAILED(hr)) return hr;
  memset(&data, 0, sizeof(data));
  data.Codec = a->hevc ? D3D12_VIDEO_ENCODER_CODEC_HEVC : D3D12_VIDEO_ENCODER_CODEC_H264;
  hr = vd->lpVtbl->CheckFeatureSupport(vd, D3D12_FEATURE_VIDEO_ENCODER_CODEC, &data, (UINT)sizeof(data));
  ID3D12VideoDevice_Release(vd);
  if (SUCCEEDED(hr)) *supported = data.IsSupported ? 1 : 0;
  return hr;
}

static void AdapterLine(const Enc *e, int i, const char *tail)
{
  const DXGI_ADAPTER_DESC1 *d = &e->desc[i];
  printf("ADAPTER index=%d vendor=0x%04X luid=%08lX:%08lX desc=\"%s\"%s%s\n", i, (unsigned)d->VendorId,
         (unsigned long)d->AdapterLuid.HighPart, (unsigned long)d->AdapterLuid.LowPart, e->descU8[i],
         tail[0] ? " " : "", tail);
}

/* 列出适配器并选一个，建好 D3D12 设备。成功返回 1；失败返回 0 并记下原因。 */
static int SelectAdapter(Enc *e, const EncArgs *a)
{
  adpick_adapter list[ADPICK_MAX_ADAPTERS];
  adpick_result pick;
  HRESULT hr;
  int i, supported = 0;

  hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&e->factory);
  if (FAILED(hr)) return Why("CreateDXGIFactory1 failed (hr=0x%08lX)", (unsigned long)hr);
  while (e->adapterCount < ADPICK_MAX_ADAPTERS &&
         IDXGIFactory1_EnumAdapters1(e->factory, e->adapterCount, &e->adapters[e->adapterCount]) == S_OK) {
    if (FAILED(IDXGIAdapter1_GetDesc1(e->adapters[e->adapterCount], &e->desc[e->adapterCount]))) {
      IDXGIAdapter1_Release(e->adapters[e->adapterCount]);
      break;
    }
    U8(e->desc[e->adapterCount].Description, e->descU8[e->adapterCount], 256);
    e->adapterCount++;
  }
  if (e->adapterCount == 0u) return Why("DXGI listed no adapter");

  memset(list, 0, sizeof(list));
  for (i = 0; i < (int)e->adapterCount; i++) {
    ULONG st = AdapterTypeBits(e->desc[i].AdapterLuid, &list[i].type_bits);
    list[i].desc = e->descU8[i];
    list[i].vendor_id = e->desc[i].VendorId;
    list[i].luid_high = (uint32_t)e->desc[i].AdapterLuid.HighPart;
    list[i].luid_low = e->desc[i].AdapterLuid.LowPart;
    list[i].type_query_ok = (st == 0u);
    list[i].type_query_status = (uint32_t)st;
    if (st != 0u)
      printf("INFO adapter %d: D3DKMTQueryAdapterInfo(KMTQAITYPE_ADAPTERTYPE) failed status=0x%08lX; it stays a "
             "candidate\n", i, (unsigned long)st);
  }
  adpick_select(list, (int)e->adapterCount, &pick);
  /* 每个适配器一行选法的结论；同一结论只在第一次出现时写全，之后写出第一次出现的序号。 */
  for (i = 0; i < (int)e->adapterCount; i++) {
    char tail[160];
    const char *text = adpick_reason_text(pick.reason[i], list[i].type_query_ok);
    if (pick.repeat[i] == 1) snprintf(tail, sizeof(tail), "%s", text);
    else snprintf(tail, sizeof(tail), "(same as index %d)", pick.first_of_reason[i]);
    AdapterLine(e, i, tail);
  }

  if (a->adapter >= 0) {
    if ((UINT)a->adapter >= e->adapterCount)
      return Why("-adapter %d is out of range; DXGI listed %u adapter(s)", a->adapter, (unsigned)e->adapterCount);
    e->chosen = a->adapter;
  } else if (pick.chosen >= 0) {
    e->chosen = pick.chosen;
  } else {
    /* 没有本驱动的适配器：取第一个非软件适配器中 D3D12 报告支持该编码的一个。 */
    for (i = 0; i < (int)e->adapterCount && e->chosen < 0; i++) {
      if (e->desc[i].Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
        printf("INFO adapter %d skipped: software adapter\n", i);
        continue;
      }
      StepBegin("D3D12CreateDevice");
      hr = StepEnd(CreateDevice12(e->adapters[i], &e->dev));
      if (SUCCEEDED(hr)) {
        StepBegin("CheckFeatureSupport(VIDEO_ENCODER_CODEC)");
        hr = StepEnd(CodecSupported(e->dev, a, &supported));
      }
      if (SUCCEEDED(hr) && supported) {
        e->chosen = i;
        break;
      }
      printf("INFO adapter %d skipped: d3d12 encoder codec %s supported=0 hr=0x%08lX\n", i, a->codec->name,
             (unsigned long)hr);
      if (e->dev) { ID3D12Device_Release(e->dev); e->dev = NULL; }
    }
    if (e->chosen < 0)
      return Why("no adapter reports D3D12 %s encoder support (DXGI listed %u adapter(s))", a->codec->name,
                 (unsigned)e->adapterCount);
  }
  AdapterLine(e, e->chosen, "");

  if (!e->dev) {
    StepBegin("D3D12CreateDevice");
    hr = StepEnd(CreateDevice12(e->adapters[e->chosen], &e->dev));
    if (FAILED(hr))
      return Why("D3D12CreateDevice failed on adapter %d at feature levels 11_0 and 1_0_CORE (hr=0x%08lX)", e->chosen,
                 (unsigned long)hr);
  }
  StepBegin("CheckFeatureSupport(VIDEO_ENCODER_CODEC)");
  hr = StepEnd(CodecSupported(e->dev, a, &supported));
  printf("d3d12 encoder codec %s supported=%d hr=0x%08lX\n", a->codec->name, supported, (unsigned long)hr);
  if (SUCCEEDED(hr) && supported) return 1;
  /* 本驱动的 D3D12 视频编码缺省关，四项同时满足才报支持：服务 Parameters 子键的 VideoEnable 为 1（视频单元
   * 上电，0xE08 报视频开且正在运行；取 2 时只对这一次启动生效，驱动读后写回 0）、VideoEnc 为 1 或 2（编码核 0
   * 上电，VEPU580 才有节点；2 同样只对这一次启动生效）、HwSch 不存在或为 0（硬件调度生效时编码核不上电），以及适配器键下该标准的专利开关
   * 为 1。查询成功而不支持时多写这一行，把判读引向开关；末行照旧。 */
  if (SUCCEEDED(hr) && e->desc[e->chosen].VendorId == ENC_RK3588_VENDOR_ID)
    printf("INFO the RK3588 driver reports the D3D12 %s encoder only when Parameters\\VideoEnable is 1, "
           "Parameters\\VideoEnc is 1 or 2, HwSch is absent or 0 and the adapter key value %s is 1 "
           "(see the D3D12 video module)\n", a->codec->name, a->hevc ? "VideoEncodeHevc" : "VideoEncodeH264");
  if (a->sinkWriter && a->manager != ENC_MGR_D3D12) {
    /* d3d11 与 none 不把这个 D3D12 设备交给编码器，Sink Writer 可能选到不使用 D3D12 的编码器。 */
    printf("INFO adapter %d does not report the D3D12 %s encoder; -manager %s does not hand this device to the "
           "encoder, the run continues\n", e->chosen, a->codec->name, EncMgrName[a->manager]);
    return 1;
  }
  return Why("adapter %d does not support the D3D12 %s encoder (supported=%d, hr=0x%08lX)", e->chosen, a->codec->name,
             supported, (unsigned long)hr);
}

/* 建 DXGI 设备管理器并装入 device。 */
static int MakeManager(Enc *e, IUnknown *device, const char *kind)
{
  HRESULT hr;
  StepBegin("MFCreateDXGIDeviceManager");
  hr = StepEnd(MFCreateDXGIDeviceManager(&e->token, &e->mgr));
  if (SUCCEEDED(hr)) {
    StepBegin("IMFDXGIDeviceManager::ResetDevice");
    hr = StepEnd(IMFDXGIDeviceManager_ResetDevice(e->mgr, device, e->token));
  }
  if (FAILED(hr))
    return StepFail("device manager", hr, "MFCreateDXGIDeviceManager or ResetDevice with the %s device failed", kind);
  return 1;
}

/* ---- 媒体类型与输入样本 ---------------------------------------------------------------------------------------------- */

/* 输出类型（该编码、Main profile、平均码率）或输入类型（NV12）。两者的尺寸、帧率、宽高比与逐行相同。
 * -norate 时输出类型不带 MF_MT_AVG_BITRATE：用来验 HMFT 在缺这个属性时按分辨率与帧率推缺省码率那一路
 * （见文件头与 docs/video/encode/hmft/testing.md）。 */
static HRESULT MakeType(const EncArgs *a, int output, IMFMediaType **out)
{
  IMFMediaType *t = NULL;
  HRESULT hr = MFCreateMediaType(&t);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, output ? a->codec->outputSubtype : &MFVideoFormat_NV12);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, ((UINT64)a->width << 32) | a->height);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_RATE, ((UINT64)ENC_FPS << 32) | 1u);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_PIXEL_ASPECT_RATIO, ((UINT64)1 << 32) | 1u);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(t, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  if (output) {
    /* -norate 只跳过这一项：尺寸与帧率仍在类型上，MFT 要靠它们推码率。 */
    if (SUCCEEDED(hr) && !a->noRate)
      hr = IMFMediaType_SetUINT32(t, &MF_MT_AVG_BITRATE, a->kbps ? a->kbps * 1000u : ENC_CQP_BITRATE);
    if (SUCCEEDED(hr))
      hr = IMFMediaType_SetUINT32(t, &MF_MT_MPEG2_PROFILE, a->hevc ? (UINT32)eAVEncH265VProfile_Main_420_8
                                                                   : (UINT32)eAVEncH264VProfile_Main);
  }
  if (FAILED(hr) && t) { IMFMediaType_Release(t); t = NULL; }
  *out = t;
  return hr;
}

/* 一帧系统内存的 NV12（图样 A，行距等于宽度）。MFT 用自己的样本分配器把它复制进 D3D12 资源。 */
static HRESULT MakeInputSample(const EncArgs *a, uint32_t index, IMFSample **out)
{
  IMFMediaBuffer *buf = NULL;
  IMFSample *sample = NULL;
  BYTE *p = NULL;
  DWORD bytes = a->width * a->height * 3u / 2u;
  HRESULT hr = MFCreateMemoryBuffer(bytes, &buf);
  if (SUCCEEDED(hr)) hr = IMFMediaBuffer_Lock(buf, &p, NULL, NULL);
  if (SUCCEEDED(hr)) {
    VpcFillFrame(VPC_PATTERN_A, a->width, a->height, index, p, a->width, p + (size_t)a->width * a->height, a->width);
    (void)IMFMediaBuffer_Unlock(buf);
    hr = IMFMediaBuffer_SetCurrentLength(buf, bytes);
  }
  if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
  if (SUCCEEDED(hr)) hr = IMFSample_AddBuffer(sample, buf);
  if (SUCCEEDED(hr)) hr = IMFSample_SetSampleTime(sample, (LONGLONG)index * ENC_FRAME_DURATION);
  if (SUCCEEDED(hr)) hr = IMFSample_SetSampleDuration(sample, ENC_FRAME_DURATION);
  if (buf) IMFMediaBuffer_Release(buf);
  if (FAILED(hr) && sample) { IMFSample_Release(sample); sample = NULL; }
  *out = sample;
  return hr;
}

/* 在选定适配器上建带视频支持的 D3D11 设备。编码器与 Sink Writer 在自己的线程里用它，因此打开多线程保护。 */
static int MakeDevice11(Enc *e)
{
  D3D_FEATURE_LEVEL fl = (D3D_FEATURE_LEVEL)0;
  HRESULT hr;
  StepBegin("D3D11CreateDevice");
  hr = StepEnd(D3D11CreateDevice((IDXGIAdapter *)e->adapters[e->chosen], D3D_DRIVER_TYPE_UNKNOWN, NULL,
                                 D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0, D3D11_SDK_VERSION, &e->dev11, &fl, NULL));
  if (FAILED(hr))
    return StepFail("d3d11 device", hr, "D3D11CreateDevice with D3D11_CREATE_DEVICE_VIDEO_SUPPORT failed on the "
                    "selected adapter");
  hr = VpmfProtectDevice(e->dev11);
  if (FAILED(hr)) return StepFail("d3d11 multithread protection", hr, "the D3D11 device does not expose ID3D10Multithread");
  printf("MANAGER kind=d3d11 feature_level=0x%04X\n", (unsigned)fl);
  return 1;
}

/* GPU 输入每帧纹理的绑定与杂项标志。 */
static void GpuInputFlags(const EncArgs *a, UINT *bind, UINT *misc)
{
  if (a->input == ENC_IN_GPU_SHARED) {
    *bind = D3D11_BIND_SHADER_RESOURCE;
    *misc = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
  } else {
    *bind = D3D11_BIND_RENDER_TARGET;
    *misc = 0;
  }
}

/* 向一张 STAGING 纹理写一帧：sentinel 时整帧平灰，否则是图样 A 的第 index 帧。D3D11 映射 NV12 时色度平面紧跟
 * 亮度平面，起点是 pData + RowPitch * Height（d3d11.h 的 D3D11_MAPPED_SUBRESOURCE 与 DXGI_FORMAT_NV12 的平面
 * 布局）。 */
static HRESULT FillStaging(Enc *e, const EncArgs *a, ID3D11Texture2D *t, int sentinel, uint32_t index)
{
  D3D11_MAPPED_SUBRESOURCE m;
  BYTE *y, *uv;
  uint32_t r;
  HRESULT hr = ID3D11DeviceContext_Map(e->ctx11, (ID3D11Resource *)t, 0, D3D11_MAP_WRITE, 0, &m);
  if (FAILED(hr)) return hr;
  y = (BYTE *)m.pData;
  uv = y + (size_t)m.RowPitch * a->height;
  if (sentinel) {
    for (r = 0; r < a->height; r++) memset(y + (size_t)r * m.RowPitch, ENC_SENTINEL_Y, a->width);
    for (r = 0; r < a->height / 2u; r++) memset(uv + (size_t)r * m.RowPitch, ENC_SENTINEL_UV, a->width);
  } else {
    VpcFillFrame(VPC_PATTERN_A, a->width, a->height, index, y, m.RowPitch, uv, m.RowPitch);
  }
  ID3D11DeviceContext_Unmap(e->ctx11, (ID3D11Resource *)t, 0);
  return S_OK;
}

/* GPU 输入的准备：两张 STAGING 纹理，哨兵一张先写好。 */
static int GpuInputInit(Enc *e, const EncArgs *a)
{
  D3D11_TEXTURE2D_DESC d;
  UINT bind = 0, misc = 0;
  HRESULT hr;
  int i;

  ID3D11Device_GetImmediateContext(e->dev11, &e->ctx11);
  memset(&d, 0, sizeof(d));
  d.Width = a->width;
  d.Height = a->height;
  d.MipLevels = 1;
  d.ArraySize = 1;
  d.Format = DXGI_FORMAT_NV12;
  d.SampleDesc.Count = 1;
  d.Usage = D3D11_USAGE_STAGING;
  d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  for (i = 0; i < 2; i++) {
    hr = ID3D11Device_CreateTexture2D(e->dev11, &d, NULL, &e->stage[i]);
    if (FAILED(hr))
      return Why("ID3D11Device::CreateTexture2D for the NV12 %u x %u staging texture failed (hr=0x%08lX)",
                 (unsigned)a->width, (unsigned)a->height, (unsigned long)hr);
  }
  hr = FillStaging(e, a, e->stage[0], 1, 0);
  if (FAILED(hr))
    return Why("ID3D11DeviceContext::Map(D3D11_MAP_WRITE) on the NV12 staging texture failed (hr=0x%08lX)",
               (unsigned long)hr);
  GpuInputFlags(a, &bind, &misc);
  printf("INPUT kind=%s format=nv12 bind=0x%X misc=0x%X sentinel=%u/%u\n", EncInName[a->input], bind, misc,
         ENC_SENTINEL_Y, ENC_SENTINEL_UV);
  return 1;
}

/* GPU 输入的一帧：新建一张 NV12 纹理，先拷哨兵、再拷第 index 帧图样，Flush 之后包成 DXGI 表面缓冲。失败时
 * 记下哪一个对象的哪一步。 */
static HRESULT MakeGpuSample(Enc *e, const EncArgs *a, uint32_t index, IMFSample **out)
{
  D3D11_TEXTURE2D_DESC d;
  ID3D11Texture2D *tex = NULL;
  IMFMediaBuffer *buf = NULL;
  IMF2DBuffer *b2 = NULL;
  IMFSample *sample = NULL;
  DWORD len = 0;
  HRESULT hr;

  memset(&d, 0, sizeof(d));
  d.Width = a->width;
  d.Height = a->height;
  d.MipLevels = 1;
  d.ArraySize = 1;
  d.Format = DXGI_FORMAT_NV12;
  d.SampleDesc.Count = 1;
  d.Usage = D3D11_USAGE_DEFAULT;
  GpuInputFlags(a, &d.BindFlags, &d.MiscFlags);
  hr = ID3D11Device_CreateTexture2D(e->dev11, &d, NULL, &tex);
  if (FAILED(hr)) {
    Why("ID3D11Device::CreateTexture2D for input frame %u (NV12 %u x %u bind=0x%X misc=0x%X) failed (hr=0x%08lX)",
        (unsigned)index, (unsigned)a->width, (unsigned)a->height, d.BindFlags, d.MiscFlags, (unsigned long)hr);
    goto out;
  }
  ID3D11DeviceContext_CopyResource(e->ctx11, (ID3D11Resource *)tex, (ID3D11Resource *)e->stage[0]);
  hr = FillStaging(e, a, e->stage[1], 0, index);
  if (FAILED(hr)) {
    Why("ID3D11DeviceContext::Map(D3D11_MAP_WRITE) on the pattern staging texture for frame %u failed (hr=0x%08lX)",
        (unsigned)index, (unsigned long)hr);
    goto out;
  }
  ID3D11DeviceContext_CopyResource(e->ctx11, (ID3D11Resource *)tex, (ID3D11Resource *)e->stage[1]);
  ID3D11DeviceContext_Flush(e->ctx11);
  hr = MFCreateDXGISurfaceBuffer(&IID_ID3D11Texture2D, (IUnknown *)tex, 0, FALSE, &buf);
  if (SUCCEEDED(hr)) hr = IMFMediaBuffer_QueryInterface(buf, &IID_IMF2DBuffer, (void **)&b2);
  if (SUCCEEDED(hr)) hr = IMF2DBuffer_GetContiguousLength(b2, &len);
  if (SUCCEEDED(hr)) hr = IMFMediaBuffer_SetCurrentLength(buf, len);
  if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
  if (SUCCEEDED(hr)) hr = IMFSample_AddBuffer(sample, buf);
  if (SUCCEEDED(hr)) hr = IMFSample_SetSampleTime(sample, (LONGLONG)index * ENC_FRAME_DURATION);
  if (SUCCEEDED(hr)) hr = IMFSample_SetSampleDuration(sample, ENC_FRAME_DURATION);
  if (FAILED(hr))
    Why("wrapping input frame %u into a DXGI surface sample (MFCreateDXGISurfaceBuffer, IMF2DBuffer) failed "
        "(hr=0x%08lX)", (unsigned)index, (unsigned long)hr);
out:
  if (b2) IMF2DBuffer_Release(b2);
  if (buf) IMFMediaBuffer_Release(buf);
  if (tex) ID3D11Texture2D_Release(tex);
  if (FAILED(hr) && sample) { IMFSample_Release(sample); sample = NULL; }
  *out = sample;
  return hr;
}

/* 按 -input 造一帧输入样本。 */
static HRESULT MakeSample(Enc *e, const EncArgs *a, uint32_t index, IMFSample **out)
{
  return a->input == ENC_IN_MEM ? MakeInputSample(a, index, out) : MakeGpuSample(e, a, index, out);
}

/* ---- 逐帧判读 -------------------------------------------------------------------------------------------------------- */

/* 判读的状态。cand 是四个候选帧（紧凑 NV12，行距等于宽度）：0 = 本帧图样，1 = 上一帧图样，2 = 哨兵，3 = 全 0。 */
typedef struct {
  uint32_t width, height;
  UINT8 *cand[4];
  uint32_t judged;
  uint32_t count[ENC_FR_KINDS];
  int shown[ENC_FR_KINDS];
  uint32_t firstBad, lastBad;
  int firstBadKind, lastBadKind;
} EncJudge;

static int JudgeOpen(EncJudge *j, const EncArgs *a)
{
  const size_t luma = (size_t)a->width * a->height, bytes = luma * 3u / 2u;
  int i;
  memset(j, 0, sizeof(*j));
  j->width = a->width;
  j->height = a->height;
  for (i = 0; i < 4; i++) {
    j->cand[i] = (UINT8 *)malloc(bytes);
    if (!j->cand[i]) return Why("the frame judge buffers could not be allocated (4 x %llu byte(s))", (unsigned long long)bytes);
  }
  memset(j->cand[2], ENC_SENTINEL_Y, luma);
  memset(j->cand[2] + luma, ENC_SENTINEL_UV, bytes - luma);
  memset(j->cand[3], 0, bytes);
  return 1;
}

static void JudgeClose(EncJudge *j)
{
  int i;
  for (i = 0; i < 4; i++) free(j->cand[i]);
  memset(j->cand, 0, sizeof(j->cand));
}

static double MseDb(double mse)
{
  return mse <= 0.0 ? 99.0 : 10.0 * log10(255.0 * 255.0 / mse);
}

/* 一帧对一个候选：三个平面（Y、Cb、Cr）的均方误差，以及解码帧与候选各自三个平面的均值。 */
static void FrameStats(const EncJudge *j, const UINT8 *gotY, const UINT8 *gotC, size_t pitch, const UINT8 *ref,
                       double mse[3], double gotMean[3], double refMean[3])
{
  const UINT8 *refC = ref + (size_t)j->width * j->height;
  double se[3] = {0, 0, 0}, gs[3] = {0, 0, 0}, rs[3] = {0, 0, 0};
  uint32_t x, y;
  int c;
  for (y = 0; y < j->height; y++) {
    const UINT8 *g = gotY + (size_t)y * pitch, *r = ref + (size_t)y * j->width;
    for (x = 0; x < j->width; x++) {
      double d = (double)g[x] - (double)r[x];
      se[0] += d * d;
      gs[0] += g[x];
      rs[0] += r[x];
    }
  }
  for (y = 0; y < j->height / 2u; y++) {
    const UINT8 *g = gotC + (size_t)y * pitch, *r = refC + (size_t)y * j->width;
    for (x = 0; x < j->width; x++) {
      double d = (double)g[x] - (double)r[x];
      se[1 + (x & 1u)] += d * d;
      gs[1 + (x & 1u)] += g[x];
      rs[1 + (x & 1u)] += r[x];
    }
  }
  for (c = 0; c < 3; c++) {
    double n = c == 0 ? (double)j->width * j->height : (double)j->width * j->height / 4.0;
    mse[c] = se[c] / n;
    gotMean[c] = gs[c] / n;
    refMean[c] = rs[c] / n;
  }
}

/* 判一帧：f 是帧号，last 是最后一帧的帧号。首帧、末帧与每类不符第一次出现时写一行 FRAME，其余只计数。 */
static void JudgeFrame(EncJudge *j, uint32_t f, uint32_t last, const UINT8 *gotY, const UINT8 *gotC, size_t pitch)
{
  const size_t luma = (size_t)j->width * j->height;
  double mse[4][3], gotMean[3], refMean[3], unused[3], best = 0.0;
  int c, pick = -1, kind;

  VpcFillFrame(VPC_PATTERN_A, j->width, j->height, f, j->cand[0], j->width, j->cand[0] + luma, j->width);
  if (f > 0u) VpcFillFrame(VPC_PATTERN_A, j->width, j->height, f - 1u, j->cand[1], j->width, j->cand[1] + luma, j->width);
  for (c = 0; c < 4; c++) {
    double total;
    if (c == 1 && f == 0u) continue;
    FrameStats(j, gotY, gotC, pitch, j->cand[c], mse[c], c == 0 ? gotMean : unused, c == 0 ? refMean : unused);
    total = mse[c][0] + mse[c][1] + mse[c][2];
    if (pick < 0 || total < best) { pick = c; best = total; }
  }
  kind = MseDb(mse[pick][0]) < ENC_JUDGE_OTHER_DB ? ENC_FR_OTHER : pick;
  j->count[kind]++;
  j->judged++;
  if (kind != ENC_FR_MATCH) {
    if (j->count[ENC_FR_PREVIOUS] + j->count[ENC_FR_SENTINEL] + j->count[ENC_FR_ZERO] + j->count[ENC_FR_OTHER] == 1u) {
      j->firstBad = f;
      j->firstBadKind = kind;
    }
    j->lastBad = f;
    j->lastBadKind = kind;
  }
  if (f == 0u || f == last || (kind != ENC_FR_MATCH && !j->shown[kind])) {
    printf("FRAME index=%u verdict=%s psnr=%.1f/%.1f/%.1f mean=%.0f/%.0f/%.0f want=%.0f/%.0f/%.0f\n", (unsigned)f,
           EncFrName[kind], MseDb(mse[0][0]), MseDb(mse[0][1]), MseDb(mse[0][2]), gotMean[0], gotMean[1], gotMean[2],
           refMean[0], refMean[1], refMean[2]);
  }
  if (kind != ENC_FR_MATCH) j->shown[kind] = 1;
}

/* 写 FRAMES 一行。帧数等于 expect 且每帧都是 match 时返回 1，否则记下原因返回 0。 */
static int JudgeEnd(const EncJudge *j, const EncArgs *a, uint32_t expect)
{
  char fb[32] = "-", lb[32] = "-";
  uint32_t bad = j->judged - j->count[ENC_FR_MATCH];
  if (bad) {
    snprintf(fb, sizeof(fb), "%u:%s", (unsigned)j->firstBad, EncFrName[j->firstBadKind]);
    snprintf(lb, sizeof(lb), "%u:%s", (unsigned)j->lastBad, EncFrName[j->lastBadKind]);
  }
  printf("FRAMES input=%s judged=%u match=%u previous=%u sentinel=%u zero=%u other=%u first_bad=%s last_bad=%s\n",
         EncInName[a->input], (unsigned)j->judged, (unsigned)j->count[ENC_FR_MATCH], (unsigned)j->count[ENC_FR_PREVIOUS],
         (unsigned)j->count[ENC_FR_SENTINEL], (unsigned)j->count[ENC_FR_ZERO], (unsigned)j->count[ENC_FR_OTHER], fb, lb);
  if (j->judged != expect)
    return Why("%u of %u frame(s) were decoded for the frame judge", (unsigned)j->judged, (unsigned)expect);
  if (bad)
    return Why("%u of %u decoded frame(s) are not the input pattern (first_bad=%s last_bad=%s, input=%s)",
               (unsigned)bad, (unsigned)j->judged, fb, lb, EncInName[a->input]);
  return 1;
}

/* ---- 直接驱动模式：激活 ---------------------------------------------------------------------------------------------- */

/* -dll：装载全路径，取类工厂，实例化。DLL 的类工厂只接受表里的 CLSID。 */
static int ActivateDll(Enc *e, const EncArgs *a)
{
  typedef HRESULT(STDAPICALLTYPE * PFN_GET_CLASS_OBJECT)(REFCLSID, REFIID, void **);
  PFN_GET_CLASS_OBJECT fn;
  IClassFactory *factory = NULL;
  char pb[300], cb[64];
  HRESULT hr;

  (void)GuidStr(&a->codec->clsid, cb, sizeof(cb));
  (void)U8(a->dllPath, pb, sizeof(pb));
  e->dll = LoadLibraryW(a->dllPath);
  if (!e->dll) {
    hr = HRESULT_FROM_WIN32(GetLastError());
    printf("ACTIVATE mode=dll clsid=%s hr=0x%08lX\n", cb, (unsigned long)hr);
    return Why("LoadLibraryW(%s) failed (hr=0x%08lX); -dll needs the full path of the MFT DLL", pb, (unsigned long)hr);
  }
  fn = (PFN_GET_CLASS_OBJECT)(void *)GetProcAddress(e->dll, "DllGetClassObject");
  StepBegin("DllGetClassObject");
  hr = StepEnd(fn ? fn(&a->codec->clsid, &IID_IClassFactory, (void **)&factory)
                  : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND));
  if (SUCCEEDED(hr)) {
    StepBegin("IClassFactory::CreateInstance");
    hr = StepEnd(IClassFactory_CreateInstance(factory, NULL, &IID_IMFTransform, (void **)&e->mft));
    IClassFactory_Release(factory);
  }
  printf("ACTIVATE mode=dll clsid=%s hr=0x%08lX\n", cb, (unsigned long)hr);
  if (FAILED(hr))
    return Why("%s did not create an IMFTransform for CLSID %s (DllGetClassObject or CreateInstance, hr=0x%08lX)", pb,
               cb, (unsigned long)hr);
  return 1;
}

/* -enum：在选定适配器上枚举，按 CLSID 找到表里的 MFT 再激活。找不到时原因列出个数与各项 CLSID。 */
static int ActivateEnum(Enc *e, const EncArgs *a)
{
  IMFAttributes *attrs = NULL;
  IMFActivate **acts = NULL;
  MFT_REGISTER_TYPE_INFO outType;
  LUID luid = e->desc[e->chosen].AdapterLuid;
  UINT32 n = 0, i;
  HRESULT hr, actHr = MF_E_NOT_FOUND;
  char list[384] = "-", want[64];
  size_t used = 0;

  (void)GuidStr(&a->codec->clsid, want, sizeof(want));
  HmftFillOutputType(a->codec, &outType);
  hr = MFCreateAttributes(&attrs, 1);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetBlob(attrs, &MFT_ENUM_ADAPTER_LUID, (const UINT8 *)&luid, sizeof(luid));
  if (SUCCEEDED(hr)) {
    StepBegin("MFTEnum2");
    hr = StepEnd(MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, NULL,
                          &outType, attrs, &acts, &n));
  }
  if (attrs) IMFAttributes_Release(attrs);
  printf("ENUM mode=enum count=%u hr=0x%08lX\n", (unsigned)n, (unsigned long)hr);
  if (FAILED(hr)) {
    printf("ACTIVATE mode=enum clsid=%s hr=0x%08lX\n", want, (unsigned long)hr);
    return Why("MFTEnum2 failed (hr=0x%08lX) while looking for the %s CLSID %s", (unsigned long)hr, a->codec->name, want);
  }
  for (i = 0; i < n; i++) {
    GUID clsid;
    WCHAR *name = NULL;
    char nb[256], cb[64];
    /* 激活对象的属性读取可能进到 MFT 的注册信息里，单独算一步 */
    StepBegin("IMFActivate::GetGUID(MFT_TRANSFORM_CLSID_Attribute)");
    if (FAILED(StepEnd(IMFActivate_GetGUID(acts[i], &MFT_TRANSFORM_CLSID_Attribute, &clsid)))) clsid = GUID_NULL;
    StepBegin("IMFActivate::GetAllocatedString(MFT_FRIENDLY_NAME_Attribute)");
    (void)StepEnd(IMFActivate_GetAllocatedString(acts[i], &MFT_FRIENDLY_NAME_Attribute, &name, NULL));
    printf("  item=%u clsid=%s name=\"%s\"\n", (unsigned)i, GuidStr(&clsid, cb, sizeof(cb)), U8(name, nb, sizeof(nb)));
    CoTaskMemFree(name);
    if (used < sizeof(list))
      used += (size_t)snprintf(list + used, sizeof(list) - used, "%s%s", used ? " " : "", cb);
    if (!e->mft && IsEqualGUID(&clsid, &a->codec->clsid)) {
      StepBegin("IMFActivate::ActivateObject");
      actHr = StepEnd(IMFActivate_ActivateObject(acts[i], &IID_IMFTransform, (void **)&e->mft));
      if (FAILED(actHr)) e->mft = NULL;
    }
  }
  for (i = 0; i < n; i++) IMFActivate_Release(acts[i]);
  CoTaskMemFree(acts);
  printf("ACTIVATE mode=enum clsid=%s hr=0x%08lX\n", want, (unsigned long)actHr);
  if (actHr == MF_E_NOT_FOUND)
    return Why("MFTEnum2 listed %u MFT(s) on this adapter [%s], none is the %s CLSID %s; the driver package must "
               "register this MFT under the adapter key", (unsigned)n, list, a->codec->name, want);
  if (FAILED(actHr))
    return Why("IMFActivate::ActivateObject for the %s CLSID %s failed (hr=0x%08lX)", a->codec->name, want,
               (unsigned long)actHr);
  return 1;
}

/* ---- 直接驱动模式：设置与编码循环 ------------------------------------------------------------------------------------ */

static int SetCodecValue(ICodecAPI *c, const GUID *key, const char *keyName, const char *step, VARTYPE vt, ULONGLONG v)
{
  VARIANT var;
  HRESULT hr;
  memset(&var, 0, sizeof(var));
  var.vt = vt;
  if (vt == VT_UI8) var.ullVal = v;
  else var.ulVal = (ULONG)v;
  StepBegin(keyName);
  hr = StepEnd(ICodecAPI_SetValue(c, key, &var));
  if (FAILED(hr)) return StepFail(step, hr, "ICodecAPI::SetValue(%s, %llu) failed", keyName, v);
  return 1;
}

/* 把设备管理器交给 MFT。 */
static int SetD3dManager(Enc *e)
{
  HRESULT hr;
  StepBegin("ProcessMessage(SET_D3D_MANAGER)");
  hr = StepEnd(IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)e->mgr));
  if (FAILED(hr)) return StepFail("set d3d manager", hr, "MFT_MESSAGE_SET_D3D_MANAGER was rejected");
  return 1;
}

/* 照上游单测的次序配置 MFT：解锁异步、设备管理器、码率、输出类型、输入类型、开始流。-order chromium 时设备
 * 管理器放到输入类型之后（Chromium 的次序）。 */
static int ConfigureMft(Enc *e, const EncArgs *a)
{
  IMFAttributes *attrs = NULL;
  IMFMediaType *type = NULL;
  UINT32 async = 0;
  HRESULT hr;

  /* 硬件 MFT 是异步 MFT：事件经 IMFMediaEventGenerator 送出，解锁之前其余方法都返回 MF_E_TRANSFORM_ASYNC_LOCKED。 */
  hr = IMFTransform_GetAttributes(e->mft, &attrs);
  if (FAILED(hr)) return Why("IMFTransform::GetAttributes failed (hr=0x%08lX)", (unsigned long)hr);
  (void)IMFAttributes_GetUINT32(attrs, &MF_TRANSFORM_ASYNC, &async);
  hr = async ? IMFAttributes_SetUINT32(attrs, &MF_TRANSFORM_ASYNC_UNLOCK, TRUE) : S_OK;
  IMFAttributes_Release(attrs);
  if (!async) return Why("MF_TRANSFORM_ASYNC is not set on this MFT; hmftenc drives asynchronous hardware MFTs only");
  if (FAILED(hr)) return StepFail("async unlock", hr, "setting MF_TRANSFORM_ASYNC_UNLOCK failed");
  hr = IMFTransform_QueryInterface(e->mft, &IID_IMFMediaEventGenerator, (void **)&e->gen);
  if (FAILED(hr)) return Why("IMFTransform::QueryInterface(IID_IMFMediaEventGenerator) failed (hr=0x%08lX)",
                             (unsigned long)hr);

  /* 上游 MFT 没有设备管理器时，ProcessInput 等返回 MF_E_DXGI_DEVICE_NOT_INITIALIZED。上游在这一步建 gallium
   * 屏幕并读一遍编码能力（encoder_capabilities::initialize），设置输出类型时再读两遍。-order chromium 时这一步
   * 放到输入类型之后。 */
  printf("ORDER %s\n", a->chromiumOrder ? "chromium: rate control, output type, input type, then SET_D3D_MANAGER"
                                        : "upstream: SET_D3D_MANAGER, rate control, output type, input type");
  /* -norate：先写一行，日志里能看出这一次走的是「输出类型没有码率属性」那一路；MFT 侧随后自己写推出的值。 */
  if (a->noRate)
    printf("RATE no MF_MT_AVG_BITRATE on the output type (-norate): %u x %u at %u fps, the MFT derives the target bitrate\n",
           (unsigned)a->width, (unsigned)a->height, (unsigned)ENC_FPS);
  if (!a->chromiumOrder && !SetD3dManager(e)) return 0;

  /* QP 仅在 Quality 模式下被接受，因此先设码率控制模式。 */
  hr = IMFTransform_QueryInterface(e->mft, &IID_ICodecAPI, (void **)&e->codecapi);
  if (FAILED(hr)) return Why("IMFTransform::QueryInterface(IID_ICodecAPI) failed (hr=0x%08lX)", (unsigned long)hr);
  if (!SetCodecValue(e->codecapi, &CODECAPI_AVEncCommonRateControlMode, "CODECAPI_AVEncCommonRateControlMode",
                     "rate control mode", VT_UI4,
                     a->kbps ? eAVEncCommonRateControlMode_CBR : eAVEncCommonRateControlMode_Quality))
    return 0;
  if (a->kbps) {
    if (!SetCodecValue(e->codecapi, &CODECAPI_AVEncCommonMeanBitRate, "CODECAPI_AVEncCommonMeanBitRate",
                       "mean bitrate", VT_UI4, a->kbps * 1000u))
      return 0;
  } else if (!SetCodecValue(e->codecapi, &CODECAPI_AVEncVideoEncodeQP, "CODECAPI_AVEncVideoEncodeQP", "encode qp",
                            VT_UI8, a->qp)) {
    return 0;
  }

  /* 输出类型在输入类型之前：上游 MFT 按输出类型决定可接受的输入类型。 */
  hr = MakeType(a, 1, &type);
  if (SUCCEEDED(hr)) {
    StepBegin("IMFTransform::SetOutputType");
    hr = StepEnd(IMFTransform_SetOutputType(e->mft, 0, type, 0));
  }
  if (type) { IMFMediaType_Release(type); type = NULL; }
  if (FAILED(hr))
    return StepFail("output type", hr, "the MFT rejected the %s output type (%u x %u, %s)", a->codec->name,
                    (unsigned)a->width, (unsigned)a->height, a->kbps ? "cbr" : "cqp");
  hr = MakeType(a, 0, &type);
  if (SUCCEEDED(hr)) {
    StepBegin("IMFTransform::SetInputType");
    hr = StepEnd(IMFTransform_SetInputType(e->mft, 0, type, 0));
  }
  if (type) IMFMediaType_Release(type);
  if (FAILED(hr))
    return StepFail("input type", hr, "the MFT rejected the NV12 input type (%u x %u)", (unsigned)a->width,
                    (unsigned)a->height);
  if (a->chromiumOrder && !SetD3dManager(e)) return 0;

  StepBegin("ProcessMessage(NOTIFY_BEGIN_STREAMING)");
  hr = StepEnd(IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
  if (SUCCEEDED(hr)) {
    StepBegin("ProcessMessage(NOTIFY_START_OF_STREAM)");
    hr = StepEnd(IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
  }
  if (FAILED(hr)) return StepFail("start streaming", hr, "BEGIN_STREAMING or START_OF_STREAM was rejected");
  return 1;
}

/* 收一个输出样本：字节接到整段末尾，记下这一帧的起点、终点与清洁点。 */
static int TakeOutputSample(const EncArgs *a, IMFSample *sample)
{
  IMFMediaBuffer *buf = NULL;
  BYTE *p = NULL;
  DWORD len = 0;
  UINT32 clean = 0;
  HRESULT hr;

  if (g_FrameCount >= a->frames)
    return Why("the MFT produced more than the %u frame(s) sent", (unsigned)a->frames);
  hr = IMFSample_ConvertToContiguousBuffer(sample, &buf);
  if (SUCCEEDED(hr)) hr = IMFMediaBuffer_Lock(buf, &p, NULL, &len);
  if (FAILED(hr)) {
    if (buf) IMFMediaBuffer_Release(buf);
    return Why("output sample %u could not be read (hr=0x%08lX)", (unsigned)g_FrameCount, (unsigned long)hr);
  }
  if (g_StreamBytes + len > g_StreamCap) {
    size_t cap = g_StreamCap ? g_StreamCap : 65536u;
    UINT8 *q;
    while (cap < g_StreamBytes + len) cap *= 2u;
    q = (UINT8 *)realloc(g_Stream, cap);
    if (!q) {
      (void)IMFMediaBuffer_Unlock(buf);
      IMFMediaBuffer_Release(buf);
      return Why("the output stream buffer could not grow to %llu byte(s)", (unsigned long long)cap);
    }
    g_Stream = q;
    g_StreamCap = cap;
  }
  memcpy(g_Stream + g_StreamBytes, p, len);
  g_StreamBytes += len;
  (void)IMFMediaBuffer_Unlock(buf);
  IMFMediaBuffer_Release(buf);
  (void)IMFSample_GetUINT32(sample, &MFSampleExtension_CleanPoint, &clean);
  g_FrameClean[g_FrameCount++] = clean;
  g_FrameStart[g_FrameCount] = g_StreamBytes;
  return 1;
}

/* 事件循环：NEED_INPUT 时送一帧，送完后发 END_OF_STREAM 与 COMMAND_DRAIN；HAVE_OUTPUT 时取一个由 MFT 分配
 * 的样本；DRAIN_COMPLETE 结束。返回 1 = 正常结束。 */
static int EncodeLoop(Enc *e, const EncArgs *a)
{
  uint32_t sent = 0;
  int eos = 0;
  HRESULT hr;

  WatchStage("the encode loop");
  for (;;) {
    IMFMediaEvent *ev = NULL;
    MediaEventType type = MEUnknown;
    HRESULT status = S_OK;

    hr = IMFMediaEventGenerator_GetEvent(e->gen, 0, &ev);
    if (SUCCEEDED(hr)) {
      hr = IMFMediaEvent_GetType(ev, &type);
      /* 上游 MFT 出错时以失败的 HRESULT 作为事件状态排队 MEError。 */
      if (SUCCEEDED(hr)) hr = IMFMediaEvent_GetStatus(ev, &status);
      IMFMediaEvent_Release(ev);
    }
    if (FAILED(hr))
      return Why("reading the next MFT event failed (hr=0x%08lX, frames_in=%u frames_out=%u)", (unsigned long)hr,
                 (unsigned)sent, (unsigned)g_FrameCount);

    if (type == METransformNeedInput) {
      if (sent < a->frames) {
        IMFSample *sample = NULL;
        hr = MakeSample(e, a, sent, &sample);
        if (SUCCEEDED(hr)) hr = IMFTransform_ProcessInput(e->mft, 0, sample, 0);
        if (sample) IMFSample_Release(sample);
        if (FAILED(hr))
          return Why("IMFTransform::ProcessInput on frame %u of %u failed (hr=0x%08lX)", (unsigned)sent,
                     (unsigned)a->frames, (unsigned long)hr);
        g_FramesIn = (LONG)++sent;
      } else if (!eos) {
        hr = IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_COMMAND_DRAIN, 0);
        if (FAILED(hr)) return Why("END_OF_STREAM or COMMAND_DRAIN was rejected (hr=0x%08lX)", (unsigned long)hr);
        eos = 1;
      }
    } else if (type == METransformHaveOutput) {
      MFT_OUTPUT_DATA_BUFFER out;
      DWORD flags = 0;
      int ok;
      memset(&out, 0, sizeof(out));
      hr = IMFTransform_ProcessOutput(e->mft, 0, 1, &out, &flags);
      if (out.pEvents) IMFCollection_Release(out.pEvents);
      if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
        /* 上游单测的做法：取 MFT 给出的第一个可用输出类型重设。 */
        IMFMediaType *t = NULL;
        if (out.pSample) IMFSample_Release(out.pSample);
        hr = IMFTransform_GetOutputAvailableType(e->mft, 0, 0, &t);
        if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(e->mft, 0, t, 0);
        if (t) IMFMediaType_Release(t);
        if (FAILED(hr))
          return Why("the output type could not be set again after MF_E_TRANSFORM_STREAM_CHANGE (hr=0x%08lX)",
                     (unsigned long)hr);
        printf("INFO the MFT changed the output type; its first available type was set\n");
        continue;
      }
      if (FAILED(hr) || !out.pSample) {
        if (out.pSample) IMFSample_Release(out.pSample);
        return Why("IMFTransform::ProcessOutput returned no sample (hr=0x%08lX, status=0x%lX, frames_out=%u)",
                   (unsigned long)hr, (unsigned long)flags, (unsigned)g_FrameCount);
      }
      ok = TakeOutputSample(a, out.pSample);
      IMFSample_Release(out.pSample);
      if (!ok) return 0;
      g_FramesOut = (LONG)g_FrameCount;
    } else if (type == METransformDrainComplete) {
      return 1;
    } else if (type == MEError) {
      return Why("MEError from MFT hr=0x%08lX frames_in=%u frames_out=%u", (unsigned long)status, (unsigned)sent,
                 (unsigned)g_FrameCount);
    } else {
      return Why("an unexpected MFT event arrived (type=%lu, status=0x%08lX, frames_in=%u frames_out=%u)",
                 (unsigned long)type, (unsigned long)status, (unsigned)sent, (unsigned)g_FrameCount);
    }
  }
}

/* ---- 直接驱动模式：核对 ---------------------------------------------------------------------------------------------- */

/* 第一帧里第一组参数集的范围：H.264 的 SPS、PPS，HEVC 的 VPS、SPS、PPS。上游每个访问单元以 AUD 开头，
 * 其后可能有 SEI；范围从第一个参数集的起始码起，到最后一个参数集结束，不含 AUD、SEI 与片。 */
static int ParamSetSpan(const EncArgs *a, size_t *start, size_t *bytes)
{
  const uint32_t need = a->hevc ? 3u : 2u;
  uint32_t seen = 0;
  size_t pos = 0, end = 0;
  VPH_NAL nal;

  while (seen < need && VphNextNal(g_Stream, g_FrameStart[1], &pos, &nal)) {
    UINT8 h = g_Stream[nal.Header];
    uint32_t t = a->hevc ? ((h >> 1) & 0x3Fu) : (h & 0x1Fu);
    int param = a->hevc ? (t >= 32u && t <= 34u) : (t == 7u || t == 8u);
    int slice = a->hevc ? (t < 32u) : (t >= 1u && t <= 5u);
    if (slice) break;
    if (!param) continue;
    if (seen++ == 0u) *start = nal.StartCode;
    end = nal.End;
  }
  if (seen != need)
    return Why("the first frame carries %u of the %u %s parameter sets before its first slice", (unsigned)seen,
               (unsigned)need, a->codec->name);
  *bytes = end - *start;
  return 1;
}

/* 语法核对，只判四项：编码尺寸与裁剪等于 -width、-height；第一帧是 IDR；每帧一个片；帧数相等。
 * 后续帧只带片，核对器要求参数集在同一段里，因此每段前面接上第一帧的参数集。profile、level、QP、片类型
 * 由上游 MFT 与码率控制决定，不判。 */
static int VerifySyntax(const EncArgs *a)
{
  size_t hs = 0, hb = 0;
  UINT8 *tmp;
  uint32_t first, group;
  int ok = 0;

  if (!ParamSetSpan(a, &hs, &hb)) return 0;
  tmp = (UINT8 *)malloc(hb + g_StreamBytes);
  if (!tmp) return Why("the syntax-check buffer could not be allocated (%llu byte(s))",
                       (unsigned long long)(hb + g_StreamBytes));
  memcpy(tmp, g_Stream + hs, hb);

  for (first = 0; first < g_FrameCount; first += group) {
    size_t frameBytes;
    group = a->hevc ? min(ENC_HEVC_GROUP, g_FrameCount - first) : 1u;
    frameBytes = g_FrameStart[first + group] - g_FrameStart[first];
    memcpy(tmp + hb, g_Stream + g_FrameStart[first], frameBytes);

    if (!a->hevc) {
      VPC_SYNTAX_WANT want;
      VPC_SYNTAX syn;
      memset(&want, 0, sizeof(want));
      /* 期望全为 0：字段的不符（VPC_SYNTAX_MISMATCH）不判，只取解析出的值判下面三项。 */
      if (VpcCheckSyntax(tmp, hb + frameBytes, &want, &syn) == VPC_SYNTAX_BAD_STREAM) {
        Why("H.264 frame %u does not parse (%s, error %d)", (unsigned)first, syn.ErrField ? syn.ErrField : "-", syn.Err);
        goto done;
      }
      if (syn.Sps.Width != a->width || syn.Sps.Height != a->height) {
        Why("H.264 frame %u is %u x %u, not %u x %u", (unsigned)first, (unsigned)syn.Sps.Width,
            (unsigned)syn.Sps.Height, (unsigned)a->width, (unsigned)a->height);
        goto done;
      }
      if (syn.SliceCount != 1u) {
        Why("H.264 frame %u has %u slices, one slice per frame is expected", (unsigned)first, (unsigned)syn.SliceCount);
        goto done;
      }
      if (first == 0u && !syn.Slice.IdrPicFlag) {
        Why("H.264 frame 0 is not an IDR");
        goto done;
      }
    } else {
      VPC_H265_EXPECT want;
      VPC_H265_FRAME_WANT frames[ENC_HEVC_GROUP];
      VPC_H265_SYNTAX syn;
      int rc;
      /* 只判裁剪后的宽高与 4:2:0 8 位；编码尺寸按 CTU 对齐由编码器决定，与其余字段一样写 NOCARE。 */
      memset(&want, 0xFF, sizeof(want));
      want.Width = a->width;
      want.Height = a->height;
      want.ChromaFormatIdc = 1;
      want.BitDepthLumaMinus8 = 0;
      want.BitDepthChromaMinus8 = 0;
      /* 逐帧片头不核：整个数组按字节写 0xFF，每个字段都成为 VPC_H265_NOCARE（0xFFFFFFFF），以后加的
       * 字段也不会留成栈上的残值。前提是 VPC_H265_EXPECT 与 VPC_H265_FRAME_WANT 的字段都必须是
       * uint32_t：字段是别的类型时按字节写 0xFF 得不到 NOCARE，须逐字段赋值。ENC_HEVC_GROUP 定义之后的
       * _Static_assert 按大小核这一前提，只能查出大小不是 4 的整数倍的改动。片类型、POC、片 QP、
       * NAL 类型与参考集项数由上游 MFT 的 GOP 与码率控制决定，本程序没有期望值的来源；第 0 帧是否为
       * IDR 在下面按 NAL 类型单独判。 */
      memset(frames, 0xFF, sizeof(frames));
      rc = VpcCheckH265Syntax(tmp, hb + frameBytes, &want, frames, group, &syn);
      if (rc == VPC_SYNTAX_BAD_STREAM) {
        Why("HEVC frames %u..%u do not parse (%s, field %s, error %d)", (unsigned)first, (unsigned)(first + group - 1u),
            syn.ErrPlace ? syn.ErrPlace : "-", syn.ErrField ? syn.ErrField : "-", syn.Err);
        goto done;
      }
      if (rc == VPC_SYNTAX_MISMATCH) {
        Why("HEVC frames %u..%u: %s is %lld, expected %lld (frame %u)", (unsigned)first, (unsigned)(first + group - 1u),
            syn.Field ? syn.Field : "-", (long long)syn.Got, (long long)syn.Want, (unsigned)syn.Frame);
        goto done;
      }
      if (syn.PictureCount != group || syn.SliceCount != group) {
        Why("HEVC frames %u..%u hold %u picture(s) and %u slice(s), %u of each expected", (unsigned)first,
            (unsigned)(first + group - 1u), (unsigned)syn.PictureCount, (unsigned)syn.SliceCount, (unsigned)group);
        goto done;
      }
      if (first == 0u && syn.Slice.NalType != 19u && syn.Slice.NalType != 20u) {
        Why("HEVC frame 0 is not an IDR (NAL type %u)", (unsigned)syn.Slice.NalType);
        goto done;
      }
    }
  }
  ok = 1;
done:
  free(tmp);
  return ok;
}

/* H.264 用系统的软件解码器整段解码，帧数相等时先逐帧判读（JudgeFrame，各家适配器都判），再逐帧比三个平面的
 * PSNR。CQP 时取最小值与 VpcPsnrFloor 比：本驱动的适配器上低于下限判 FAIL，别家显卡上只写 INFO 行，因为下限
 * 按本驱动的编码核定出。 */
static int VerifyPsnr(const EncArgs *a, uint32_t vendorId)
{
  const size_t luma = (size_t)a->width * a->height, quarter = luma / 4u;
  VPMF_DEC dec;
  VPMF_SEGMENT seg;
  EncJudge judge;
  const char *decWhy = NULL;
  UINT8 *src = NULL, *planes = NULL;
  double minY = 99.0, minU = 99.0, minV = 99.0, floorDb;
  int noDecoder = 0, ok = 0, framesOk = 0;
  uint32_t f;
  size_t i;
  HRESULT hr;

  memset(&seg, 0, sizeof(seg));
  memset(&judge, 0, sizeof(judge));
  hr = VpmfOpen(&dec, 0, NULL, NULL, &decWhy, &noDecoder);
  if (SUCCEEDED(hr)) hr = VpmfDecode(&dec, g_Stream, g_StreamBytes, a->width, a->height, &seg, &decWhy);
  VpmfClose(&dec);
  if (FAILED(hr) && noDecoder) {
    printf("VERIFY nal=ok decode=skip psnr_min=-/-/- floor=- (the system has no H.264 decoder: %s)\n",
           decWhy ? decWhy : "-");
    return 1;
  }
  if (FAILED(hr)) {
    Why("the H.264 decoder failed on the whole stream (%s, hr=0x%08lX)", decWhy ? decWhy : "-", (unsigned long)hr);
    goto done;
  }
  if (seg.Count != g_FrameCount) {
    Why("the H.264 decoder produced %u of %u frame(s)", (unsigned)seg.Count, (unsigned)g_FrameCount);
    goto done;
  }
  if (!JudgeOpen(&judge, a)) goto done;
  for (f = 0; f < seg.Count; f++)
    JudgeFrame(&judge, f, seg.Count - 1u, seg.Frame[f].Luma, seg.Frame[f].Chroma, a->width);
  framesOk = JudgeEnd(&judge, a, g_FrameCount);
  if (a->kbps) {
    printf("VERIFY nal=ok decode=ok psnr_min=-/-/- floor=- (cbr: the rate control decides the QP, no psnr floor)\n");
    ok = framesOk;
    goto done;
  }

  /* 源图样是紧凑的 NV12，解码帧的色度同样是 Cb、Cr 交织；先拆成四个半分辨率平面再比。 */
  src = (UINT8 *)malloc(luma * 3u / 2u);
  planes = (UINT8 *)malloc(quarter * 4u);
  if (!src || !planes) {
    Why("the PSNR buffers could not be allocated (%llu byte(s))", (unsigned long long)(luma * 3u / 2u + quarter * 4u));
    goto done;
  }
  for (f = 0; f < g_FrameCount; f++) {
    UINT8 *refU = planes, *refV = planes + quarter, *gotU = planes + 2u * quarter, *gotV = planes + 3u * quarter;
    double y, u, v;
    VpcFillFrame(VPC_PATTERN_A, a->width, a->height, f, src, a->width, src + luma, a->width);
    for (i = 0; i < quarter; i++) {
      refU[i] = src[luma + 2u * i];
      refV[i] = src[luma + 2u * i + 1u];
      gotU[i] = seg.Frame[f].Chroma[2u * i];
      gotV[i] = seg.Frame[f].Chroma[2u * i + 1u];
    }
    y = VpcPsnr(src, a->width, seg.Frame[f].Luma, a->width, a->width, a->height);
    u = VpcPsnr(refU, a->width / 2u, gotU, a->width / 2u, a->width / 2u, a->height / 2u);
    v = VpcPsnr(refV, a->width / 2u, gotV, a->width / 2u, a->width / 2u, a->height / 2u);
    minY = min(minY, y);
    minU = min(minU, u);
    minV = min(minV, v);
  }
  floorDb = VpcPsnrFloor(VPC_PATTERN_A, a->qp);
  printf("VERIFY nal=ok decode=ok psnr_min=%.2f/%.2f/%.2f floor=%.2f\n", minY, minU, minV, floorDb);
  ok = framesOk;
  if (minY < floorDb || minU < floorDb || minV < floorDb) {
    if (vendorId == ENC_RK3588_VENDOR_ID) {
      ok = Why("the PSNR %.2f/%.2f/%.2f is below the floor %.2f on this driver's adapter (qp %u)", minY, minU, minV,
               floorDb, (unsigned)a->qp);
    } else {
      printf("INFO psnr below floor %.2f/%.2f/%.2f < %.2f on adapter vendor 0x%04X; the floor applies to this "
             "driver's adapter only\n", minY, minU, minV, floorDb, (unsigned)vendorId);
    }
  }
done:
  JudgeClose(&judge);
  VpmfFreeSegment(&seg);
  free(src);
  free(planes);
  return ok;
}

static int RunDirect(Enc *e, const EncArgs *a)
{
  uint32_t vendorId = e->desc[e->chosen].VendorId;
  char pb[300];

  if (a->input == ENC_IN_MEM) {
    if (!MakeManager(e, (IUnknown *)e->dev, "d3d12")) return 0;
  } else if (!MakeDevice11(e) || !MakeManager(e, (IUnknown *)e->dev11, "d3d11") || !GpuInputInit(e, a)) {
    return 0;
  }
  if (!(a->useEnum ? ActivateEnum(e, a) : ActivateDll(e, a))) return 0;
  if (!ConfigureMft(e, a)) return 0;
  if (!EncodeLoop(e, a)) return 0;

  WatchStage("verification");
  printf("ENCODE codec=%s frames_in=%u frames_out=%u bytes=%llu first_clean_point=%u\n", a->codec->name,
         (unsigned)a->frames, (unsigned)g_FrameCount, (unsigned long long)g_StreamBytes,
         g_FrameCount ? (unsigned)g_FrameClean[0] : 0u);
  if (g_FrameCount != a->frames)
    return Why("the MFT produced %u of %u frame(s)", (unsigned)g_FrameCount, (unsigned)a->frames);
  if (!g_FrameClean[0])
    return Why("the first output frame is not a clean point (MFSampleExtension_CleanPoint is 0)");
  if (!VerifySyntax(a)) return 0;
  if (!a->hevc) {
    if (!VerifyPsnr(a, vendorId)) return 0;
  } else {
    printf("VERIFY nal=ok decode=skip psnr_min=-/-/- floor=- (the system may have no HEVC decoder, none is used)\n");
  }

  if (a->savePath) {
    FILE *f = _wfopen(a->savePath, L"wb");
    size_t put = f ? fwrite(g_Stream, 1, g_StreamBytes, f) : 0;
    if (f && fclose(f) != 0) put = 0;
    if (put != g_StreamBytes)
      return Why("%s could not be written (%llu byte(s))", U8(a->savePath, pb, sizeof(pb)),
                 (unsigned long long)g_StreamBytes);
    printf("SAVE file=\"%s\" bytes=%llu\n", U8(a->savePath, pb, sizeof(pb)), (unsigned long long)g_StreamBytes);
  }
  printf("hmftenc: PASS (codec=%s frames=%u activation=%s adapter=0x%04X)\n", a->codec->name, (unsigned)g_FrameCount,
         a->useEnum ? "enum" : "dll", (unsigned)vendorId);
  return 1;
}

/* ---- Sink Writer 模式 ------------------------------------------------------------------------------------------------ */

/* 按 -manager 建设备管理器。d3d11 在选定适配器上建 D3D11 设备（MakeDevice11）；-input gpu、gpu-shared 的纹理
 * 也建在这个设备上。none 不建。 */
static int SinkWriterManager(Enc *e, const EncArgs *a)
{
  if (a->manager == ENC_MGR_NONE) {
    printf("MANAGER kind=none (MF_SINK_WRITER_D3D_MANAGER is not set)\n");
    return 1;
  }
  if (a->manager == ENC_MGR_D3D12) {
    printf("MANAGER kind=d3d12\n");
    return MakeManager(e, (IUnknown *)e->dev, "d3d12");
  }
  if (!MakeDevice11(e) || !MakeManager(e, (IUnknown *)e->dev11, "d3d11")) return 0;
  return a->input == ENC_IN_MEM ? 1 : GpuInputInit(e, a);
}

/* SINKWRITER transform 行的类别名，与 capprobe 的 REC transform 行同名（mesa/tests/capprobe/cap_rec.c 的
 * cap_rec_category_name）。 */
static const char *TransformCategory(const GUID *g)
{
  if (IsEqualGUID(g, &MFT_CATEGORY_VIDEO_ENCODER)) return "video-encoder";
  if (IsEqualGUID(g, &MFT_CATEGORY_VIDEO_PROCESSOR)) return "video-processor";
  if (IsEqualGUID(g, &MFT_CATEGORY_VIDEO_EFFECT)) return "video-effect";
  if (IsEqualGUID(g, &MFT_CATEGORY_VIDEO_DECODER)) return "video-decoder";
  if (IsEqualGUID(g, &MFT_CATEGORY_MULTIPLEXER)) return "multiplexer";
  return "unknown";
}

/* 实现这个变换的模块的文件名：取虚表首项（QueryInterface）所在的已装载模块。系统软件编码器写出 mfh264enc.dll
 * 一类的系统 DLL，商店扩展写出 mfH265Enc.dll，本项目的 HMFT 写出驱动包里的 DLL；地址不在任何模块里时写 "-"，
 * 取不到文件名时写 "?"。 */
static const char *TransformModule(IMFTransform *t, char *buf, int cb)
{
  HMODULE m = NULL;
  WCHAR w[MAX_PATH];
  const WCHAR *base;
  DWORD n;

  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCWSTR)(*(void ***)t)[0], &m)) {
    snprintf(buf, (size_t)cb, "-");
    return buf;
  }
  n = GetModuleFileNameW(m, w, MAX_PATH);
  if (n == 0u || n >= MAX_PATH) {
    snprintf(buf, (size_t)cb, "?");
    return buf;
  }
  base = wcsrchr(w, L'\\');
  return U8(base ? base + 1 : w, buf, cb);
}

/* 取 Sink Writer 为该流装上的变换链：逐个序号取变换，直到序号越界（GetTransformForStream 返回失败，链上的变换
 * 已取完）。每个变换写一行 SINKWRITER transform=<序号> category=<类别> module=<模块文件名> name="<友好名>"，
 * 一眼看出选中的编码器是谁：系统与商店的软件编码器没有友好名（name 写 "-"），模块是系统或商店的 DLL
 * （Sink Writer 拿到 D3D12 设备管理器时选的是这一类，见 docs/video/encode/hmft/platform.md）。
 * 第一个类别为 MFT_CATEGORY_VIDEO_ENCODER 的变换是选用的编码器，交出它的友好名与 URL（取不到时为 NULL）。 */
static int SinkWriterEncoder(Enc *e, DWORD stream, WCHAR **friendly, WCHAR **url)
{
  IMFSinkWriterEx *ex = NULL;
  DWORD i;
  int found = 0;
  HRESULT hr = IMFSinkWriter_QueryInterface(e->writer, &IID_IMFSinkWriterEx, (void **)&ex);

  if (FAILED(hr)) return Why("IMFSinkWriter::QueryInterface(IID_IMFSinkWriterEx) failed (hr=0x%08lX)", (unsigned long)hr);
  for (i = 0;; i++) {
    GUID category;
    IMFTransform *t = NULL;
    IMFAttributes *attrs = NULL;
    WCHAR *name = NULL;
    char mb[MAX_PATH * 3], nb[256];
    int encoder;
    if (FAILED(IMFSinkWriterEx_GetTransformForStream(ex, stream, i, &category, &t))) break;
    encoder = !found && IsEqualGUID(&category, &MFT_CATEGORY_VIDEO_ENCODER);
    if (SUCCEEDED(IMFTransform_GetAttributes(t, &attrs))) {
      (void)IMFAttributes_GetAllocatedString(attrs, &MFT_FRIENDLY_NAME_Attribute, &name, NULL);
      if (encoder) (void)IMFAttributes_GetAllocatedString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, url, NULL);
      IMFAttributes_Release(attrs);
    }
    printf("SINKWRITER transform=%lu category=%s module=%s name=\"%s\"\n", (unsigned long)i, TransformCategory(&category),
           TransformModule(t, mb, sizeof(mb)), U8(name, nb, sizeof(nb)));
    if (encoder) {
      found = 1;
      *friendly = name;
      name = NULL;
    }
    CoTaskMemFree(name);
    IMFTransform_Release(t);
  }
  IMFSinkWriterEx_Release(ex);
  if (!found)
    return Why("the sink writer holds %lu transform(s) for stream %lu, none in MFT_CATEGORY_VIDEO_ENCODER",
               (unsigned long)i, (unsigned long)stream);
  return 1;
}

/* 用 Source Reader 读回 MP4 的第一个视频流。不设解码输出类型，读到的是压缩样本。核对子类型、样本数与
 * 第一个样本的清洁点。 */
static int SinkWriterReadBack(Enc *e, const EncArgs *a)
{
  IMFMediaType *native = NULL;
  GUID subtype = GUID_NULL;
  uint32_t samples = 0;
  UINT32 firstClean = 0;
  char gb[64];
  HRESULT hr;

  WatchStage("the source reader readback");
  hr = MFCreateSourceReaderFromURL(e->mp4, NULL, &e->reader);
  if (FAILED(hr)) return Why("MFCreateSourceReaderFromURL on the written MP4 failed (hr=0x%08lX)", (unsigned long)hr);
  hr = IMFSourceReader_SetStreamSelection(e->reader, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
  if (SUCCEEDED(hr)) hr = IMFSourceReader_SetStreamSelection(e->reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
  if (SUCCEEDED(hr))
    hr = IMFSourceReader_GetNativeMediaType(e->reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &native);
  if (SUCCEEDED(hr)) hr = IMFMediaType_GetGUID(native, &MF_MT_SUBTYPE, &subtype);
  if (native) IMFMediaType_Release(native);
  if (FAILED(hr)) return Why("the MP4 has no readable video stream (hr=0x%08lX)", (unsigned long)hr);
  if (!IsEqualGUID(&subtype, a->codec->outputSubtype))
    return Why("the MP4 video stream has subtype %s, not %s", GuidStr(&subtype, gb, sizeof(gb)), a->codec->name);

  for (;;) {
    DWORD index = 0, flags = 0;
    LONGLONG ts = 0;
    IMFSample *sample = NULL;
    hr = IMFSourceReader_ReadSample(e->reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &index, &flags, &ts,
                                    &sample);
    if (FAILED(hr))
      return Why("IMFSourceReader::ReadSample failed after %u sample(s) (hr=0x%08lX)", (unsigned)samples,
                 (unsigned long)hr);
    if (sample) {
      if (samples == 0u) (void)IMFSample_GetUINT32(sample, &MFSampleExtension_CleanPoint, &firstClean);
      g_FramesOut = (LONG)++samples;
      IMFSample_Release(sample);
    }
    if (flags & MF_SOURCE_READERF_ERROR)
      return Why("the source reader reported a stream error (flags=0x%lX) after %u sample(s)", (unsigned long)flags,
                 (unsigned)samples);
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
  }
  printf("READBACK samples=%u first_clean_point=%u\n", (unsigned)samples, (unsigned)firstClean);
  if (samples != a->frames) return Why("the MP4 holds %u of %u video sample(s)", (unsigned)samples, (unsigned)a->frames);
  if (!firstClean)
    return Why("the first video sample of the MP4 is not a clean point (MFSampleExtension_CleanPoint is 0)");
  return 1;
}

/* Sink Writer 模式的逐帧判读（H.264）：Source Reader 把 MP4 解成 NV12，逐帧与写入的图样比（JudgeFrame）。解码器
 * 输出的帧高可能按宏块对齐，色度平面的起点按输出类型的帧高算，取左上 width x height 判读。系统没有 H.264
 * 解码器、设不上 NV12 输出时写一行 FRAMES decode=skip，不判。 */
static int SinkWriterJudge(Enc *e, const EncArgs *a)
{
  IMFSourceReader *r = NULL;
  IMFMediaType *t = NULL, *cur = NULL;
  EncJudge j;
  UINT64 size = 0;
  uint32_t fh = 0, n = 0;
  int ok = 0;
  HRESULT hr;

  memset(&j, 0, sizeof(j));
  WatchStage("the source reader decode");
  hr = MFCreateSourceReaderFromURL(e->mp4, NULL, &r);
  if (SUCCEEDED(hr)) hr = IMFSourceReader_SetStreamSelection(r, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
  if (SUCCEEDED(hr)) hr = IMFSourceReader_SetStreamSelection(r, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
  if (SUCCEEDED(hr)) hr = MFCreateMediaType(&t);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, &MFVideoFormat_NV12);
  if (FAILED(hr)) {
    Why("the source reader for the frame judge could not be set up (hr=0x%08lX)", (unsigned long)hr);
    goto out;
  }
  hr = IMFSourceReader_SetCurrentMediaType(r, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, t);
  if (FAILED(hr)) {
    printf("FRAMES input=%s decode=skip (IMFSourceReader::SetCurrentMediaType(NV12) hr=0x%08lX: no H.264 decoder)\n",
           EncInName[a->input], (unsigned long)hr);
    ok = 1;
    goto out;
  }
  hr = IMFSourceReader_GetCurrentMediaType(r, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur);
  if (SUCCEEDED(hr)) hr = IMFMediaType_GetUINT64(cur, &MF_MT_FRAME_SIZE, &size);
  if (FAILED(hr)) {
    Why("the NV12 output type of the source reader has no MF_MT_FRAME_SIZE (hr=0x%08lX)", (unsigned long)hr);
    goto out;
  }
  fh = (uint32_t)size;
  if ((uint32_t)(size >> 32) < a->width || fh < a->height) {
    Why("the decoder outputs %u x %u, smaller than the encoded %u x %u", (unsigned)(size >> 32), (unsigned)fh,
        (unsigned)a->width, (unsigned)a->height);
    goto out;
  }
  if (!JudgeOpen(&j, a)) goto out;
  for (;;) {
    DWORD index = 0, flags = 0;
    LONGLONG ts = 0;
    IMFSample *sample = NULL;
    IMFMediaBuffer *buf = NULL;
    IMF2DBuffer *b2 = NULL;
    BYTE *p = NULL;
    LONG pitch = 0;
    DWORD len = 0;

    hr = IMFSourceReader_ReadSample(r, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &index, &flags, &ts, &sample);
    if (FAILED(hr)) {
      Why("IMFSourceReader::ReadSample with NV12 output failed after %u frame(s) (hr=0x%08lX)", (unsigned)n,
          (unsigned long)hr);
      goto out;
    }
    if (sample) {
      hr = IMFSample_ConvertToContiguousBuffer(sample, &buf);
      if (SUCCEEDED(hr) && SUCCEEDED(IMFMediaBuffer_QueryInterface(buf, &IID_IMF2DBuffer, (void **)&b2))) {
        hr = IMF2DBuffer_Lock2D(b2, &p, &pitch);
      } else if (SUCCEEDED(hr)) {
        hr = IMFMediaBuffer_Lock(buf, &p, NULL, &len);
        pitch = (LONG)(size >> 32);
      }
      if (SUCCEEDED(hr)) {
        if (pitch > 0 && n < a->frames) JudgeFrame(&j, n, a->frames - 1u, p, p + (size_t)pitch * fh, (size_t)pitch);
        if (b2) (void)IMF2DBuffer_Unlock2D(b2);
        else (void)IMFMediaBuffer_Unlock(buf);
      }
      if (b2) IMF2DBuffer_Release(b2);
      if (buf) IMFMediaBuffer_Release(buf);
      IMFSample_Release(sample);
      if (FAILED(hr) || pitch <= 0) {
        Why("decoded frame %u could not be locked (hr=0x%08lX, pitch=%ld)", (unsigned)n, (unsigned long)hr, (long)pitch);
        goto out;
      }
      n++;
    }
    if (flags & MF_SOURCE_READERF_ERROR) {
      Why("the source reader reported a stream error while decoding (flags=0x%lX) after %u frame(s)",
          (unsigned long)flags, (unsigned)n);
      goto out;
    }
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
  }
  if (n != j.judged) printf("INFO the source reader decoded %u frame(s); the first %u were judged\n", (unsigned)n,
                            (unsigned)j.judged);
  ok = JudgeEnd(&j, a, a->frames) && n == a->frames;
  if (ok == 0) Why("the source reader decoded %u of %u frame(s)", (unsigned)n, (unsigned)a->frames);
out:
  JudgeClose(&j);
  if (cur) IMFMediaType_Release(cur);
  if (t) IMFMediaType_Release(t);
  if (r) IMFSourceReader_Release(r);
  return ok;
}

/* Sink Writer 模式的全程：设备管理器、建 Sink Writer、设类型、取选用的编码器、逐帧写入、Finalize、读回。 */
static int RunSinkWriter(Enc *e, const EncArgs *a)
{
  IMFAttributes *attrs = NULL;
  IMFMediaType *type = NULL;
  DWORD stream = 0;
  WCHAR *friendly = NULL, *url = NULL;
  char fb[256], ub[512], ob[128];
  uint32_t i;
  HRESULT hr;
  int ok = 0;

  if (!SinkWriterManager(e, a)) return 0;

  if (a->savePath) {
    if (wcslen(a->savePath) >= MAX_PATH)
      return Why("-save path is longer than %u characters", (unsigned)(MAX_PATH - 1));
    wcscpy(e->mp4, a->savePath);
  } else {
    WCHAR dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    if (n == 0u || n >= MAX_PATH ||
        _snwprintf_s(e->mp4, MAX_PATH, _TRUNCATE, L"%shmftenc-%hs-%lu.mp4", dir, a->codec->name,
                     (unsigned long)GetCurrentProcessId()) < 0)
      return Why("the temporary MP4 path could not be formed (GetTempPathW returned %lu)", (unsigned long)n);
    e->deleteMp4 = 1;
  }

  /* Sink Writer 缺省不用硬件编码器，因此打开硬件变换；none 时不设设备管理器。 */
  hr = MFCreateAttributes(&attrs, 2);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
  if (SUCCEEDED(hr) && e->mgr) hr = IMFAttributes_SetUnknown(attrs, &MF_SINK_WRITER_D3D_MANAGER, (IUnknown *)e->mgr);
  if (SUCCEEDED(hr)) {
    StepBegin("MFCreateSinkWriterFromURL");
    hr = StepEnd(MFCreateSinkWriterFromURL(e->mp4, NULL, attrs, &e->writer));
  }
  if (attrs) IMFAttributes_Release(attrs);
  if (FAILED(hr)) return StepFail("create sink writer", hr, "MFCreateSinkWriterFromURL for %s failed", U8(e->mp4, ub, sizeof(ub)));

  /* Sink Writer 在 SetInputMediaType 时按输出与输入两个类型选编码器，上游 MFT 的建立与大量能力查询发生在
   * 这一步里；AddStream、SetInputMediaType 与 BeginWriting 各算一步。 */
  hr = MakeType(a, 1, &type);
  if (SUCCEEDED(hr)) {
    StepBegin("IMFSinkWriter::AddStream");
    hr = StepEnd(IMFSinkWriter_AddStream(e->writer, type, &stream));
  }
  if (type) { IMFMediaType_Release(type); type = NULL; }
  if (FAILED(hr))
    return StepFail("add stream", hr, "IMFSinkWriter::AddStream with the %s output type (%u x %u) failed",
                    a->codec->name, (unsigned)a->width, (unsigned)a->height);
  hr = MakeType(a, 0, &type);
  if (SUCCEEDED(hr)) {
    StepBegin("IMFSinkWriter::SetInputMediaType");
    hr = StepEnd(IMFSinkWriter_SetInputMediaType(e->writer, stream, type, NULL));
  }
  if (type) IMFMediaType_Release(type);
  if (FAILED(hr))
    return StepFail("input type", hr, "IMFSinkWriter::SetInputMediaType with NV12 %u x %u failed; no encoder accepted "
                    "it with -manager %s", (unsigned)a->width, (unsigned)a->height, EncMgrName[a->manager]);
  StepBegin("IMFSinkWriter::BeginWriting");
  hr = StepEnd(IMFSinkWriter_BeginWriting(e->writer));
  if (FAILED(hr)) return StepFail("begin writing", hr, "IMFSinkWriter::BeginWriting failed");

  /* 编码器在 SetInputMediaType 之后已装好；Finalize 之后变换链拆除，因此在写入之前取。 */
  if (!SinkWriterEncoder(e, stream, &friendly, &url)) goto out;
  (void)U8(friendly, fb, sizeof(fb));
  printf("SINKWRITER manager=%s encoder=\"%s\" url=\"%s\"\n", EncMgrName[a->manager], fb, U8(url, ub, sizeof(ub)));
  if (a->expectOurs && (!friendly || wcscmp(friendly, a->codec->friendly) != 0)) {
    Why("the sink writer chose the encoder \"%s\", not \"%s\" (-expect-ours)", fb, U8(a->codec->friendly, ob, sizeof(ob)));
    goto out;
  }

  WatchStage("the sink writer encode");
  for (i = 0; i < a->frames; i++) {
    IMFSample *sample = NULL;
    hr = MakeSample(e, a, i, &sample);
    if (SUCCEEDED(hr)) hr = IMFSinkWriter_WriteSample(e->writer, stream, sample);
    if (sample) IMFSample_Release(sample);
    if (FAILED(hr)) {
      Why("IMFSinkWriter::WriteSample on frame %u of %u failed (hr=0x%08lX)", (unsigned)i, (unsigned)a->frames,
          (unsigned long)hr);
      goto out;
    }
    g_FramesIn = (LONG)(i + 1u);
  }
  hr = IMFSinkWriter_Finalize(e->writer);
  if (FAILED(hr)) {
    Why("IMFSinkWriter::Finalize failed after %u frame(s) (hr=0x%08lX)", (unsigned)a->frames, (unsigned long)hr);
    goto out;
  }
  /* Sink Writer 持有文件；释放之后 Source Reader 才能打开它。 */
  IMFSinkWriter_Release(e->writer);
  e->writer = NULL;

  if (!SinkWriterReadBack(e, a)) goto out;
  IMFSourceReader_Release(e->reader);
  e->reader = NULL;
  if (!a->hevc && !SinkWriterJudge(e, a)) goto out;
  if (a->savePath) printf("SAVE file=\"%s\" container=mp4\n", U8(e->mp4, ub, sizeof(ub)));
  printf("hmftenc: PASS (codec=%s frames=%u activation=sinkwriter manager=%s encoder=\"%s\")\n", a->codec->name,
         (unsigned)a->frames, EncMgrName[a->manager], fb);
  ok = 1;
out:
  CoTaskMemFree(friendly);
  CoTaskMemFree(url);
  return ok;
}

/* ---- 释放 ------------------------------------------------------------------------------------------------------------ */

static void EncRelease(Enc *e)
{
  UINT i;
  if (e->reader) IMFSourceReader_Release(e->reader);
  if (e->writer) IMFSinkWriter_Release(e->writer);
  if (e->deleteMp4 && !DeleteFileW(e->mp4) && GetLastError() != ERROR_FILE_NOT_FOUND)
    printf("INFO the temporary MP4 could not be deleted (error %lu)\n", (unsigned long)GetLastError());
  if (e->codecapi) ICodecAPI_Release(e->codecapi);
  if (e->gen) IMFMediaEventGenerator_Release(e->gen);
  if (e->mft) IMFTransform_Release(e->mft);
  if (e->mgr) IMFDXGIDeviceManager_Release(e->mgr);
  for (i = 0; i < 2u; i++)
    if (e->stage[i]) ID3D11Texture2D_Release(e->stage[i]);
  if (e->ctx11) ID3D11DeviceContext_Release(e->ctx11);
  if (e->dev11) ID3D11Device_Release(e->dev11);
  if (e->dev) ID3D12Device_Release(e->dev);
  for (i = 0; i < e->adapterCount; i++) IDXGIAdapter1_Release(e->adapters[i]);
  if (e->factory) IDXGIFactory1_Release(e->factory);
}

/* MFT 的工作队列与对象可能在最后一次 Release 之后仍引用 DLL 的代码。因此在 MFShutdown 之后、且 DLL 的
 * DllCanUnloadNow 返回 S_OK 时才卸载；否则留给进程退出。 */
static void UnloadDll(HMODULE dll)
{
  typedef HRESULT(STDAPICALLTYPE * PFN_CAN_UNLOAD)(void);
  PFN_CAN_UNLOAD fn;
  if (!dll) return;
  fn = (PFN_CAN_UNLOAD)(void *)GetProcAddress(dll, "DllCanUnloadNow");
  if (fn && fn() == S_OK) FreeLibrary(dll);
}

/* ---- 命令行 ---------------------------------------------------------------------------------------------------------- */

static int Usage(void)
{
  printf("usage: hmftenc -codec h264|hevc (-dll <full path of the MFT DLL> | -enum)\n"
         "               [-adapter <DXGI index>] [-frames <n>] [-qp <q> | -cbr <kbps>] [-norate]\n"
         "               [-width <w> -height <h>] [-save <file>] [-order upstream|chromium]\n"
         "               [-input mem|gpu|gpu-shared]\n"
         "       hmftenc -codec h264|hevc -sinkwriter [-manager d3d12|d3d11|none] [-expect-ours]\n"
         "               [-frames <n>] [-adapter <DXGI index>] [-save <file.mp4>] [-input mem|gpu|gpu-shared]\n"
         "       defaults: -frames 60 -qp 26 -width 320 -height 240 -manager d3d12 -input mem; -frames 1..%u\n"
         "       -input gpu|gpu-shared hands D3D11 NV12 textures with a D3D11 device manager (with -sinkwriter the\n"
         "       manager defaults to d3d11 and must be d3d11)\n"
         "       -norate leaves MF_MT_AVG_BITRATE off the output type (-dll and -enum only), to exercise the\n"
         "       MFT's derived default bitrate (frame size and frame rate); the MFT logs the derived value\n",
         (unsigned)ENC_MAX_FRAMES);
  return 2;
}

/* 解析无符号十进制数，范围 [min, max]。 */
static int ParseUInt(const WCHAR *s, uint32_t min, uint32_t max, uint32_t *out)
{
  WCHAR *end = NULL;
  unsigned long v;
  if (*s < L'0' || *s > L'9') return 0;
  v = wcstoul(s, &end, 10);
  if (*end != 0 || v < min || v > max) return 0;
  *out = (uint32_t)v;
  return 1;
}

/* 解析命令行。返回 0 = 可以运行，2 = 用法错误（已写末行）。 */
static int ParseArgs(int argc, WCHAR **argv, EncArgs *a)
{
  char vb[256];
  int i;

  memset(a, 0, sizeof(*a));
  a->adapter = -1;
  a->frames = 60;
  a->qp = 26;
  a->width = 320;
  a->height = 240;
  for (i = 1; i < argc; i++) {
    const WCHAR *opt = argv[i];
    const WCHAR *val = (i + 1 < argc) ? argv[i + 1] : NULL;
    uint32_t v;
    if (wcscmp(opt, L"-enum") == 0) { a->useEnum = 1; continue; }
    if (wcscmp(opt, L"-sinkwriter") == 0) { a->sinkWriter = 1; continue; }
    if (wcscmp(opt, L"-expect-ours") == 0) { a->expectOurs = 1; continue; }
    if (wcscmp(opt, L"-norate") == 0) { a->noRate = 1; continue; }
    if (!val) return UsageFail("option '%s' is not recognized or has no value", U8(opt, vb, sizeof(vb)));
    i++;
    (void)U8(val, vb, sizeof(vb));
    if (wcscmp(opt, L"-codec") == 0) {
      if (wcscmp(val, L"h264") == 0) a->codec = &HmftCodecs[0];
      else if (wcscmp(val, L"hevc") == 0) a->codec = &HmftCodecs[1];
      else return UsageFail("-codec '%s' is neither h264 nor hevc", vb);
      a->hevc = (a->codec == &HmftCodecs[1]);
    } else if (wcscmp(opt, L"-dll") == 0) {
      a->dllPath = val;
    } else if (wcscmp(opt, L"-adapter") == 0) {
      if (!ParseUInt(val, 0, ADPICK_MAX_ADAPTERS - 1u, &v))
        return UsageFail("-adapter '%s' is not an index in 0..%u", vb, (unsigned)(ADPICK_MAX_ADAPTERS - 1u));
      a->adapter = (int)v;
    } else if (wcscmp(opt, L"-frames") == 0) {
      if (!ParseUInt(val, 1, ENC_MAX_FRAMES, &a->frames))
        return UsageFail("-frames '%s' is not a count in 1..%u", vb, (unsigned)ENC_MAX_FRAMES);
    } else if (wcscmp(opt, L"-qp") == 0) {
      if (!ParseUInt(val, 0, 51, &a->qp)) return UsageFail("-qp '%s' is not a value in 0..51", vb);
      a->rateGiven = 1;
    } else if (wcscmp(opt, L"-cbr") == 0) {
      if (!ParseUInt(val, 1, 200000, &a->kbps)) return UsageFail("-cbr '%s' is not a bit rate in 1..200000 kbps", vb);
      a->rateGiven = 1;
    } else if (wcscmp(opt, L"-manager") == 0) {
      if (wcscmp(val, L"d3d12") == 0) a->manager = ENC_MGR_D3D12;
      else if (wcscmp(val, L"d3d11") == 0) a->manager = ENC_MGR_D3D11;
      else if (wcscmp(val, L"none") == 0) a->manager = ENC_MGR_NONE;
      else return UsageFail("-manager '%s' is not d3d12, d3d11 or none", vb);
      a->managerGiven = 1;
    } else if (wcscmp(opt, L"-width") == 0) {
      if (!ParseUInt(val, 16, 4096, &a->width)) return UsageFail("-width '%s' is not a width in 16..4096", vb);
    } else if (wcscmp(opt, L"-height") == 0) {
      if (!ParseUInt(val, 16, 4096, &a->height)) return UsageFail("-height '%s' is not a height in 16..4096", vb);
    } else if (wcscmp(opt, L"-save") == 0) {
      a->savePath = val;
    } else if (wcscmp(opt, L"-input") == 0) {
      if (wcscmp(val, L"mem") == 0) a->input = ENC_IN_MEM;
      else if (wcscmp(val, L"gpu") == 0) a->input = ENC_IN_GPU;
      else if (wcscmp(val, L"gpu-shared") == 0) a->input = ENC_IN_GPU_SHARED;
      else return UsageFail("-input '%s' is not mem, gpu or gpu-shared", vb);
      a->inputGiven = 1;
    } else if (wcscmp(opt, L"-order") == 0) {
      if (wcscmp(val, L"chromium") == 0) a->chromiumOrder = 1;
      else if (wcscmp(val, L"upstream") == 0) a->chromiumOrder = 0;
      else return UsageFail("-order '%s' is neither upstream nor chromium", vb);
    } else {
      return UsageFail("option '%s' is not recognized", U8(opt, vb, sizeof(vb)));
    }
  }
  if (!a->codec) return UsageFail("-codec is required (h264 or hevc)");
  if ((a->dllPath != NULL) + a->useEnum + a->sinkWriter != 1)
    return UsageFail("exactly one of -dll, -enum and -sinkwriter is required");
  if (a->sinkWriter && a->rateGiven)
    return UsageFail("-qp and -cbr do not apply to -sinkwriter; the output type carries a mean bit rate of %u",
                     (unsigned)ENC_CQP_BITRATE);
  if (!a->sinkWriter && (a->managerGiven || a->expectOurs))
    return UsageFail("-manager and -expect-ours require -sinkwriter");
  if (a->sinkWriter && a->noRate)
    return UsageFail("-norate applies to -dll and -enum; the sink writer needs MF_MT_AVG_BITRATE on the output type");
  if (a->sinkWriter && a->chromiumOrder)
    return UsageFail("-order chromium applies to -dll and -enum; the sink writer drives the MFT in its own order");
  if (a->sinkWriter && a->input != ENC_IN_MEM) {
    if (!a->managerGiven) a->manager = ENC_MGR_D3D11;
    else if (a->manager != ENC_MGR_D3D11)
      return UsageFail("-input %s makes D3D11 textures and needs -manager d3d11, not %s", EncInName[a->input],
                       EncMgrName[a->manager]);
  }
  if (a->width % 2u || a->height % 2u)
    return UsageFail("-width %u and -height %u must both be even (NV12)", (unsigned)a->width, (unsigned)a->height);
  return 0;
}

int wmain(int argc, WCHAR **argv)
{
  EncArgs a;
  Enc e;
  HRESULT hr;
  int ok = 0, rc;

  /* 崩溃与找不到文件时不弹系统错误框，失败只写 FAIL 行。MFT 自己的 CRT 断言框不受本设置影响。 */
  (void)SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
  /* 标准输出不缓冲：程序被看门狗或外部超时结束时，已写出的行仍然保留。 */
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc < 2) return Usage();
  rc = ParseArgs(argc, argv, &a);
  if (rc != 0) return rc;

  memset(&e, 0, sizeof(e));
  e.chosen = -1;
  /* 看门狗覆盖整个运行：建设备、激活与释放 MFT 都可能停在驱动里。 */
  WatchStart();
  hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
  if (FAILED(hr)) {
    printf("hmftenc: FAIL (CoInitializeEx failed (hr=0x%08lX))\n", (unsigned long)hr);
    return 1;
  }
  hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
  if (FAILED(hr)) {
    printf("hmftenc: FAIL (MFStartup failed (hr=0x%08lX))\n", (unsigned long)hr);
    CoUninitialize();
    return 1;
  }

  if (SelectAdapter(&e, &a)) ok = a.sinkWriter ? RunSinkWriter(&e, &a) : RunDirect(&e, &a);
  if (!ok) printf("hmftenc: FAIL (%s)\n", g_Why[0] ? g_Why : "unknown");

  WatchStage("cleanup");
  EncRelease(&e);
  MFShutdown();
  UnloadDll(e.dll);
  CoUninitialize();
  free(g_Stream);
  if (g_WatchDone) SetEvent(g_WatchDone);
  return ok ? 0 : 1;
}
