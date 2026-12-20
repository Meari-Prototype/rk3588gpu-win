/*
 * gpu-win/mesa/tests/castsim/castsim.c：投屏旁路探针。不经 Wi-Fi 与接收端，在本机按投屏宿主录到的次序重放
 * 本驱动负责的取帧、转换、映射与编码，逐帧核对计数标记，几十秒内判出投屏链路上 GPU 一侧的缺陷。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：DSP-MIRA-STACK（用法、输出行与判读见 docs/display/miracast/inbox-stack/reference.md 与 testing.md）
 *
 * 用法（程序输出全部是英文：经 ssh 传回的中文会成为乱码）：
 *   castsim.exe [-seconds <n>] [-width <w> -height <h>] [-adapter <DXGI 序号>] [-encode-frames <n>]
 *               [-manager d3d12|d3d11|none] [-nochild] [-noencode]
 *   castsim.exe -child ...（内部用：父进程起的子进程，参数由父进程拼）
 *
 * 次序（照开发板实测的投屏宿主 d3d10umd 日志）：
 *   1. 选适配器：给了 -adapter 用它；否则按 mesa/tests/common/adapterpick.h 认本驱动的适配器（不按序号）。
 *      没有本驱动的适配器、又没给 -adapter 时写一行 ENV，末行 skip=1、退出码 2。
 *   2. 视频处理能力（宿主的第一个设备）：三次 CreateVideoProcessorEnumerator（640x480，30000/1001，
 *      OPTIMAL_QUALITY），各配一次 CheckVideoProcessorFormat（R8_UNORM、R16_UNORM、R16_UNORM，宿主录到的
 *      三次），再建一块 1280x720 的 NV12（绑定渲染目标与着色器资源，即 DDI 的 bind 0x28）后释放。
 *   3. 取帧（宿主的第二个设备）：生产者设备建 4 块共享的 BGRA（MISC_SHARED，相当于系统的交换链缓冲），
 *      转换设备 OpenSharedResource 打开它们。生产者每拍（约 16.7 ms）把计数标记（castmark.h）写进其中一块。
 *   4. 转换：宿主不调 VideoProcessorBlt，自带顶点、几何与像素着色器两遍画进 NV12（bind 0x28、misc 0）的
 *      亮度与色度平面；本探针照做（hlsl/castsim.hlsl），每帧一次 RSSetScissorRects。
 *   5. 映射：CopySubresourceRegion 拷进 NV12 暂存资源（bind 0、misc 0），之后每拍试一次 DONOTWAIT 的 Map，
 *      记忙的次数与最长忙时；映射成功后 CPU 读 NV12，按 BT.709 有限范围核标记计数与两块灰阶，再拷下一帧。
 *      一帧超过截止（castsim_core.h 的 CSC_MAP_DEADLINE_MS）仍忙时写 ERR 并改用阻塞映射继续。
 *   6. 视频处理：每秒一次 VideoProcessorBlt 把当前的 BGRA 转成另一块 NV12，读回核对同样的标记与灰阶
 *      （视频处理器报不支持 NV12 输出时这一项 SKIP）。
 *   7. 跨进程：起一个子进程打开共享的 NV12 与 BGRA。子进程读 NV12 核计数，对 BGRA 的右上角 16 x 16 调一次
 *      UpdateSubresource（打开来的共享资源，用户态驱动在 CPU 写之前要做共享同步屏障），父进程读回这一角。
 *      子进程与本进程的用户态驱动日志（C:\rock5t\tmp\d3d10umd-<pid>.log，本驱动才有）在场时，核对：子进程
 *      对打开来的资源做了屏障；本进程对自建的暂存资源没有做屏障。
 *   8. 编码：MFTEnum2 按本适配器的 LUID 取硬件 H.264 编码器，写 CLSID、名字与是否硬件；把映射时留下的
 *      各帧（每个计数一帧）编码，再用系统的 H.264 解码器解出，逐帧核标记计数与 PSNR。没有硬件编码器时
 *      这一项 SKIP。交给编码器的设备管理器从 -manager 起依次试 d3d12、d3d11、none，每一种都重新激活、
 *      从头配置（有的编码器接受了设备管理器，到设输出类型时才拒绝）；最后一种也失败才记 ERR。
 * 每秒一行 STAT castsim；出错写 ERR castsim（docs/testing/board/criteria.md 的统一格式，同一原因只写第一次），
 * 末行 ERRSUM 与 RESULT。不开窗口，所有画面都在离屏表面上，屏幕上不绘制任何内容，不写注册表。
 */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <d3d10_1.h> /* 先于 d3d10.h 与 d3d11.h：vencprobe_mf.h 的包含次序要求 */
#include <d3d10.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <mfobjects.h>
#include <codecapi.h>
#include <strmif.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
/* d3dkmthk.h 要 NTSTATUS，windows.h 不提供；本程序只用它查适配器类型位。 */
typedef LONG NTSTATUS;
#include <d3dkmthk.h>

#include "../common/adapterpick.h"
#include "../common/probe_result.h"
#include "castsim_core.h"
#include "castsim_dxbc.h"
#include "../vencprobe/vencprobe_core.h"
#include "../vencprobe/vencprobe_mf.h"

/* 源缓冲的个数（相当于交换链的缓冲数）与拍长（60 Hz） */
#define CS_SOURCES 4
#define CS_TICK_MS (1000.0 / 60.0)

/* 看门狗每个阶段的上限（毫秒）。主循环另加 -seconds。 */
#define CS_STAGE_MS 30000u

/* 转换着色器常量表 kCsc 里 BT.709 有限范围那一组的组号（hlsl/castsim.hlsl） */
#define CS_CSC_BT709_LIMITED 2u

/* 编码留帧的上限：系统解码器一段最多取出 VPMF_MAX_FRAMES 帧 */
#define CS_ENC_MAX VPMF_MAX_FRAMES
#define CS_ENC_FPS 30u
#define CS_ENC_FRAME_DURATION 333333
/* 编码的 QP：与 vencprobe 的段表同在 30 以下一档，PSNR 下限取 vencprobe_core.h 的 VPC_PSNR_FLOOR_QP30 */
#define CS_ENC_QP 26u
#define CS_ENC_BITRATE 8000000u

/* 子进程写进共享 BGRA 右上角的 16 x 16 与它的取值（底色是 RGB 192，取一个画面上不出现的值） */
#define CS_CHILD_BOX 16
#define CS_CHILD_VALUE 90u
#define CS_CHILD_WAIT_MS 30000u

/* 子进程的退出码 */
#define CS_CHILD_EXIT_OK 0
#define CS_CHILD_EXIT_FAIL 1
#define CS_CHILD_EXIT_ENV 2

/* 各项的序号：TEST 行的名字与本项写出的 ERR 行数 */
enum {
  CASE_VPCAPS = 0,
  CASE_CONVERT,
  CASE_MAP,
  CASE_MARKS,
  CASE_VPBLT,
  CASE_CHILD,
  CASE_BARRIER,
  CASE_UMD,
  CASE_ENCODE,
  CASE_DECODE,
  CASE_COUNT
};
static const char *const CaseName[CASE_COUNT] = {"vpcaps", "convert", "map", "marks", "vpblt",
                                                 "child", "barrier", "umd", "encode", "decode"};

enum { MGR_D3D12 = 0, MGR_D3D11 = 1, MGR_NONE = 2 };
static const char *const MgrName[] = {"d3d12", "d3d11", "none"};

/* 命令行 */
typedef struct {
  uint32_t seconds;
  int width, height;
  int sizeGiven;
  int adapter;            /* -1 = 自动选择 */
  uint32_t encodeFrames;
  int manager;
  int noChild;
  int noEncode;
  /* 子进程 */
  int child;
  UINT64 nv12Handle, bgraHandle;
  uint32_t childCount;
  uint32_t luidHigh, luidLow;
} CsArgs;

/* 运行期持有的对象 */
typedef struct {
  IDXGIFactory1 *factory;
  UINT adapterCount;
  IDXGIAdapter1 *adapters[ADPICK_MAX_ADAPTERS];
  DXGI_ADAPTER_DESC1 desc[ADPICK_MAX_ADAPTERS];
  char descU8[ADPICK_MAX_ADAPTERS][256];
  int chosen;
  int w, h;
  const char *sizeFrom;

  /* 生产者设备：共享的源缓冲 */
  ID3D11Device *pdev;
  ID3D11DeviceContext *pctx;
  ID3D11Texture2D *src[CS_SOURCES];
  HANDLE srcShared[CS_SOURCES];
  ID3D11Query *pquery;
  ID3D11Texture2D *pstaging;   /* 子进程写过之后读回 BGRA */

  /* 转换设备 */
  ID3D11Device *dev;
  ID3D11DeviceContext *ctx;
  D3D_FEATURE_LEVEL fl;
  ID3D11Texture2D *srcOpen[CS_SOURCES];
  ID3D11ShaderResourceView *srv[CS_SOURCES];
  ID3D11Texture2D *nv12;
  ID3D11RenderTargetView *rtvY, *rtvUV;
  ID3D11Texture2D *staging;
  ID3D11VertexShader *vs;
  ID3D11GeometryShader *gs;
  ID3D11PixelShader *psY, *psUV;
  ID3D11Buffer *cb;
  ID3D11RasterizerState *rs;
  ID3D11Query *query;

  /* 视频处理 */
  ID3D11VideoDevice *vdev;
  ID3D11VideoContext *vctx;
  ID3D11VideoProcessorEnumerator *venum;
  ID3D11VideoProcessor *vp;
  ID3D11Texture2D *vpOut, *vpStaging;
  ID3D11VideoProcessorOutputView *vpOutView;
  ID3D11VideoProcessorInputView *vpIn[CS_SOURCES];
  int vpUsable;

  /* 跨进程 */
  ID3D11Texture2D *sharedNv12;
  HANDLE sharedNv12Handle;
  ID3D11RenderTargetView *srtvY, *srtvUV;

  uint8_t *scratch;           /* W x H 的 BGRA，生产者画面 */
  /* 映射时留下的帧（紧凑 NV12）与它们的计数 */
  uint8_t *encFrame[CS_ENC_MAX];
  unsigned encCount[CS_ENC_MAX];
  unsigned encN;
  unsigned encMax;
} Cs;

/* 计数与状态 */
static pe_log g_Log;
static unsigned g_CaseErr[CASE_COUNT];
static unsigned g_Pass, g_Fail, g_Skip;

/* 主循环的读数 */
typedef struct {
  unsigned frames, converted, copies;
  unsigned marksOk, marksBad, patchesBad, lastCount;
  unsigned vpBlt, vpOk, vpBad;
  csc_map_stats map;
} CsStats;
static CsStats g_St;

/* 看门狗（照 hmftenc.c） */
static SRWLOCK g_WatchLock = SRWLOCK_INIT;
static char g_WatchStage[160] = "setup";
static LONG64 g_WatchDeadline;
static HANDLE g_WatchDone;
static HANDLE g_WatchChanged;
static unsigned g_SetupStep;
static const char *g_SetupCall;
static ULONGLONG g_SetupT0;

/* ---- 输出 ------------------------------------------------------------------------------------------------------------ */

/* 一行输出：拼好之后一次写出并刷新，经管道转给父进程时整行不被拆开 */
static void Say(const char *fmt, ...)
{
  char line[PE_LINE_MAX + 64];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line) - 2, fmt, ap);
  va_end(ap);
  strcat(line, "\n");
  fputs(line, stdout);
  fflush(stdout);
}

static void SinkSay(void *user, const char *line)
{
  (void)user;
  Say("%s", line);
}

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

static const char *Hr(char *buf, size_t n, HRESULT hr)
{
  const char *name = NULL;
  switch ((unsigned long)hr) {
  case 0x887A000Aul: name = "DXGI_ERROR_WAS_STILL_DRAWING"; break;
  case 0x887A0005ul: name = "DXGI_ERROR_DEVICE_REMOVED"; break;
  case 0x887A0001ul: name = "DXGI_ERROR_INVALID_CALL"; break;
  case 0x887A0004ul: name = "DXGI_ERROR_UNSUPPORTED"; break;
  case 0x80070057ul: name = "E_INVALIDARG"; break;
  case 0x80004001ul: name = "E_NOTIMPL"; break;
  case 0x80004002ul: name = "E_NOINTERFACE"; break;
  case 0x80004005ul: name = "E_FAIL"; break;
  case 0x8007000Eul: name = "E_OUTOFMEMORY"; break;
  case 0xC00D36B2ul: name = "MF_E_INVALIDREQUEST"; break;
  case 0xC00D36B4ul: name = "MF_E_INVALIDMEDIATYPE"; break;
  case 0xC00D36E6ul: name = "MF_E_TRANSFORM_TYPE_NOT_SET"; break;
  case 0xC00D3E85ul: name = "MF_E_TRANSFORM_STREAM_CHANGE"; break;
  default: break;
  }
  return pe_rc(buf, n, (uint32_t)hr, name);
}

/* 一项的 ERR：计入本项 */
static void Err(int kase, const char *obj, const char *field, const char *want, const char *got, HRESULT hr,
                const char *basis, const char *fmtCtx, ...)
{
  char rc[64], ctx[384];
  ctx[0] = 0;
  if (fmtCtx) {
    va_list ap;
    va_start(ap, fmtCtx);
    vsnprintf(ctx, sizeof(ctx), fmtCtx, ap);
    va_end(ap);
  }
  if (pe_err(&g_Log, CaseName[kase], obj, field, want, got, hr ? Hr(rc, sizeof(rc), hr) : NULL, basis, ctx))
    g_CaseErr[kase]++;
}

/* 一项的结论行：PASS、FAIL 或 SKIP，带本项 ERR 行数与适配器号 */
static void Test(int kase, const char *verdict, int adapter, const char *fmt, ...)
{
  char tail[512];
  va_list ap;
  tail[0] = 0;
  if (fmt) {
    va_start(ap, fmt);
    vsnprintf(tail, sizeof(tail), fmt, ap);
    va_end(ap);
  }
  if (strcmp(verdict, "PASS") == 0) g_Pass++;
  else if (strcmp(verdict, "FAIL") == 0) g_Fail++;
  else g_Skip++;
  Say("TEST %s %s err=%u adapter=%d%s%s", CaseName[kase], verdict, g_CaseErr[kase], adapter, tail[0] ? " " : "", tail);
}

/* ---- 看门狗 ---------------------------------------------------------------------------------------------------------- */

static void WatchStageMs(const char *stage, DWORD ms)
{
  AcquireSRWLockExclusive(&g_WatchLock);
  snprintf(g_WatchStage, sizeof(g_WatchStage), "%s", stage);
  g_WatchDeadline = (LONG64)(GetTickCount64() + ms);
  ReleaseSRWLockExclusive(&g_WatchLock);
  if (g_WatchChanged) SetEvent(g_WatchChanged);
}

static void WatchStage(const char *stage)
{
  WatchStageMs(stage, CS_STAGE_MS);
}

/* 期限到了仍未换阶段时写 ERR、ERRSUM 与末行并结束进程。不做清理：此时调用可能停在驱动里。 */
static DWORD WINAPI WatchdogThread(LPVOID unused)
{
  (void)unused;
  for (;;) {
    HANDLE h[2] = {g_WatchDone, g_WatchChanged};
    char stage[sizeof(g_WatchStage)], got[200];
    LONG64 now, deadline;
    AcquireSRWLockShared(&g_WatchLock);
    now = (LONG64)GetTickCount64();
    deadline = g_WatchDeadline;
    memcpy(stage, g_WatchStage, sizeof(stage));
    ReleaseSRWLockShared(&g_WatchLock);
    if (now >= deadline) {
      snprintf(got, sizeof(got), "stuck(%s)", stage);
      (void)pe_err(&g_Log, "watchdog", "process", "stage", "returns", got, NULL, "CS_STAGE_MS=30000", NULL);
      pe_errsum(&g_Log);
      Say(PROBE_RESULT_FMT " reason=watchdog", g_Pass, g_Fail + 1u, g_Skip, 1);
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
  else Say("INFO the watchdog could not be started (error %lu); the run has no time limit", (unsigned long)GetLastError());
}

static void StepBegin(const char *call)
{
  char stage[160];
  g_SetupCall = call;
  snprintf(stage, sizeof(stage), "setup step %u (%s)", ++g_SetupStep, call);
  Say("SETUP step=%u call=%s begin", g_SetupStep, call);
  g_SetupT0 = GetTickCount64();
  WatchStage(stage);
}

static HRESULT StepEnd(HRESULT hr)
{
  char stage[160];
  Say("SETUP step=%u call=%s hr=0x%08lX ms=%llu", g_SetupStep, g_SetupCall, (unsigned long)hr,
      (unsigned long long)(GetTickCount64() - g_SetupT0));
  snprintf(stage, sizeof(stage), "setup after step %u (%s)", g_SetupStep, g_SetupCall);
  WatchStage(stage);
  return hr;
}

static double NowMs(void)
{
  static LARGE_INTEGER freq;
  LARGE_INTEGER c;
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&c);
  return (double)c.QuadPart * 1000.0 / (double)freq.QuadPart;
}

/* ---- 适配器 ---------------------------------------------------------------------------------------------------------- */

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

static void ListAdapters(Cs *c)
{
  if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&c->factory))) return;
  while (c->adapterCount < ADPICK_MAX_ADAPTERS &&
         IDXGIFactory1_EnumAdapters1(c->factory, c->adapterCount, &c->adapters[c->adapterCount]) == S_OK) {
    if (FAILED(IDXGIAdapter1_GetDesc1(c->adapters[c->adapterCount], &c->desc[c->adapterCount]))) {
      IDXGIAdapter1_Release(c->adapters[c->adapterCount]);
      break;
    }
    U8(c->desc[c->adapterCount].Description, c->descU8[c->adapterCount], 256);
    c->adapterCount++;
  }
}

static void AdapterLine(const Cs *c, int i, const char *tail)
{
  const DXGI_ADAPTER_DESC1 *d = &c->desc[i];
  Say("ADAPTER index=%d vendor=0x%04X luid=%08lX:%08lX desc=\"%s\"%s%s", i, (unsigned)d->VendorId,
      (unsigned long)d->AdapterLuid.HighPart, (unsigned long)d->AdapterLuid.LowPart, c->descU8[i], tail[0] ? " " : "",
      tail);
}

/* 选适配器。返回 1 = 选好；0 = 没有可用的适配器（已写 ENV） */
static int SelectAdapter(Cs *c, const CsArgs *a)
{
  adpick_adapter list[ADPICK_MAX_ADAPTERS];
  adpick_result pick;
  char got[64], ctx[96];
  int i;

  ListAdapters(c);
  memset(list, 0, sizeof(list));
  for (i = 0; i < (int)c->adapterCount; i++) {
    ULONG st = AdapterTypeBits(c->desc[i].AdapterLuid, &list[i].type_bits);
    list[i].desc = c->descU8[i];
    list[i].vendor_id = c->desc[i].VendorId;
    list[i].luid_high = (uint32_t)c->desc[i].AdapterLuid.HighPart;
    list[i].luid_low = c->desc[i].AdapterLuid.LowPart;
    list[i].type_query_ok = (st == 0u);
    list[i].type_query_status = (uint32_t)st;
  }
  adpick_select(list, (int)c->adapterCount, &pick);
  for (i = 0; i < (int)c->adapterCount; i++) {
    char tail[160];
    const char *text = adpick_reason_text(pick.reason[i], list[i].type_query_ok);
    if (pick.repeat[i] == 1) snprintf(tail, sizeof(tail), "%s", text);
    else snprintf(tail, sizeof(tail), "(same as index %d)", pick.first_of_reason[i]);
    AdapterLine(c, i, tail);
  }
  if (a->adapter >= 0) {
    if ((UINT)a->adapter >= c->adapterCount) {
      snprintf(got, sizeof(got), "%d", a->adapter);
      snprintf(ctx, sizeof(ctx), "adapters=%u", (unsigned)c->adapterCount);
      (void)pe_env(&g_Log, "adapter", "dxgi", "-adapter", "<listed index>", got, ctx);
      return 0;
    }
    c->chosen = a->adapter;
    Say("INFO -adapter %d selects \"%s\" (vendor 0x%04X); thresholds that apply to the RK3588 driver only are recorded "
        "as INFO on other adapters", a->adapter, c->descU8[a->adapter], (unsigned)c->desc[a->adapter].VendorId);
  } else if (pick.chosen >= 0) {
    c->chosen = pick.chosen;
  } else {
    snprintf(ctx, sizeof(ctx), "adapters=%u,hint=-adapter <index> runs the flow on another adapter",
             (unsigned)c->adapterCount);
    (void)pe_env(&g_Log, "adapter", "dxgi", "RK3588", "present", "absent", ctx);
    return 0;
  }
  AdapterLine(c, c->chosen, "selected");
  return 1;
}

static int IsOurs(const Cs *c)
{
  return c->desc[c->chosen].VendorId == ADPICK_RK3588_VENDOR_ID;
}

/* ---- 尺寸 ------------------------------------------------------------------------------------------------------------ */

/* 尺寸：给了 -width/-height 用它；否则取选中适配器第一个输出的桌面尺寸（当前目标模式）；都没有时取录到的
 * 1920 x 1080。不按哪个口接了哪台显示器取值。 */
static void PickSize(Cs *c, const CsArgs *a)
{
  int w = a->width, h = a->height;
  c->sizeFrom = "arg";
  if (!a->sizeGiven) {
    IDXGIOutput *out = NULL;
    w = h = 0;
    c->sizeFrom = "default";
    if (IDXGIAdapter1_EnumOutputs(c->adapters[c->chosen], 0, &out) == S_OK) {
      DXGI_OUTPUT_DESC od;
      if (SUCCEEDED(IDXGIOutput_GetDesc(out, &od)) && od.AttachedToDesktop) {
        w = od.DesktopCoordinates.right - od.DesktopCoordinates.left;
        h = od.DesktopCoordinates.bottom - od.DesktopCoordinates.top;
        c->sizeFrom = "output";
      }
      IDXGIOutput_Release(out);
    }
  }
  if (!csc_fix_size(&w, &h) && strcmp(c->sizeFrom, "arg") == 0)
    Say("INFO the size was adjusted to %dx%d (even, at least %dx%d, at most %d)", w, h, CMK_MIN_WIDTH, CMK_MIN_HEIGHT,
        CSC_MAX_DIM);
  c->w = w;
  c->h = h;
}

/* ---- 设备 ------------------------------------------------------------------------------------------------------------ */

static HRESULT MakeDevice(IDXGIAdapter1 *adapter, UINT flags, ID3D11Device **dev, ID3D11DeviceContext **ctx,
                          D3D_FEATURE_LEVEL *fl)
{
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                             D3D_FEATURE_LEVEL_10_0};
  HRESULT hr = D3D11CreateDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, flags, levels, 4,
                                 D3D11_SDK_VERSION, dev, fl, ctx);
  if (hr == E_INVALIDARG) /* 11.0 运行时不认 11_1 */
    hr = D3D11CreateDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, flags, levels + 1, 3,
                           D3D11_SDK_VERSION, dev, fl, ctx);
  return hr;
}

static const char *FmtName(DXGI_FORMAT f)
{
  switch (f) {
  case DXGI_FORMAT_R8_UNORM: return "R8_UNORM";
  case DXGI_FORMAT_R16_UNORM: return "R16_UNORM";
  case DXGI_FORMAT_NV12: return "NV12";
  case DXGI_FORMAT_B8G8R8A8_UNORM: return "B8G8R8A8_UNORM";
  default: return "?";
  }
}

/* 宿主的第一个设备：视频处理能力的三次查询与一块 1280x720 NV12。返回 1 = 没有失败。 */
static int ReplayVpCaps(Cs *c)
{
  static const DXGI_FORMAT checks[3] = {DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R16_UNORM, DXGI_FORMAT_R16_UNORM};
  ID3D11Device *dev = NULL;
  ID3D11DeviceContext *ctx = NULL;
  ID3D11VideoDevice *vdev = NULL;
  D3D_FEATURE_LEVEL fl;
  D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd;
  D3D11_TEXTURE2D_DESC td;
  ID3D11Texture2D *tex = NULL;
  HRESULT hr;
  int i, ok = 1;
  char got[64];

  StepBegin("D3D11CreateDevice(video probe device)");
  hr = StepEnd(MakeDevice(c->adapters[c->chosen], D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                          &dev, &ctx, &fl));
  if (FAILED(hr)) {
    Err(CASE_VPCAPS, "device", "D3D11CreateDevice", "S_OK", "failed", hr, NULL, "flags=VIDEO_SUPPORT|BGRA_SUPPORT");
    Test(CASE_VPCAPS, "FAIL", c->chosen, "device=none");
    return 0;
  }
  hr = ID3D11Device_QueryInterface(dev, &IID_ID3D11VideoDevice, (void **)&vdev);
  if (FAILED(hr)) {
    (void)pe_skip(&g_Log, "vpcaps", "device", "ID3D11VideoDevice", "present", "absent", NULL);
    Test(CASE_VPCAPS, "SKIP", c->chosen, "video-device=absent");
    ID3D11DeviceContext_Release(ctx);
    ID3D11Device_Release(dev);
    return 1;
  }
  memset(&cd, 0, sizeof(cd));
  cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
  cd.InputFrameRate.Numerator = 30000;
  cd.InputFrameRate.Denominator = 1001;
  cd.InputWidth = 640;
  cd.InputHeight = 480;
  cd.OutputFrameRate = cd.InputFrameRate;
  cd.OutputWidth = 640;
  cd.OutputHeight = 480;
  cd.Usage = D3D11_VIDEO_USAGE_OPTIMAL_QUALITY;
  for (i = 0; i < 3; i++) {
    ID3D11VideoProcessorEnumerator *e = NULL;
    UINT support = 0;
    StepBegin("CreateVideoProcessorEnumerator(640x480)");
    hr = StepEnd(ID3D11VideoDevice_CreateVideoProcessorEnumerator(vdev, &cd, &e));
    if (FAILED(hr)) {
      Err(CASE_VPCAPS, "vp-enum", "CreateVideoProcessorEnumerator", "S_OK", "failed", hr, NULL,
          "in=640x480@30000/1001,usage=OPTIMAL_QUALITY,call=%d", i + 1);
      ok = 0;
      continue;
    }
    hr = ID3D11VideoProcessorEnumerator_CheckVideoProcessorFormat(e, checks[i], &support);
    /* 录到的三次都被拒（R8_UNORM、R16_UNORM 不是视频处理的输入输出格式）：只记录 */
    Say("VPFMT call=%d format=%u(%s) support=0x%X hr=0x%08lX", i + 1, (unsigned)checks[i], FmtName(checks[i]),
        (unsigned)support, (unsigned long)hr);
    ID3D11VideoProcessorEnumerator_Release(e);
  }
  memset(&td, 0, sizeof(td));
  td.Width = 1280;
  td.Height = 720;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_NV12;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  StepBegin("CreateTexture2D(NV12 1280x720 RT|SR)");
  hr = StepEnd(ID3D11Device_CreateTexture2D(dev, &td, NULL, &tex));
  if (FAILED(hr)) {
    snprintf(got, sizeof(got), "failed");
    Err(CASE_VPCAPS, "nv12-1280x720", "CreateTexture2D", "S_OK", got, hr, NULL, "bind=RENDER_TARGET|SHADER_RESOURCE");
    ok = 0;
  } else {
    ID3D11Texture2D_Release(tex);
  }
  ID3D11VideoDevice_Release(vdev);
  ID3D11DeviceContext_Release(ctx);
  ID3D11Device_Release(dev);
  Test(CASE_VPCAPS, ok ? "PASS" : "FAIL", c->chosen, "enums=3 nv12_1280x720=%s fl=0x%X", tex ? "ok" : "failed",
       (unsigned)fl);
  return ok;
}

/* 建一块 NV12（DEFAULT，渲染目标与着色器资源）与两个平面的渲染目标视图 */
static HRESULT MakeNv12Target(Cs *c, UINT misc, ID3D11Texture2D **tex, ID3D11RenderTargetView **y,
                              ID3D11RenderTargetView **uv)
{
  D3D11_TEXTURE2D_DESC td;
  D3D11_RENDER_TARGET_VIEW_DESC rd;
  HRESULT hr;

  memset(&td, 0, sizeof(td));
  td.Width = (UINT)c->w;
  td.Height = (UINT)c->h;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_NV12;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  td.MiscFlags = misc;
  hr = ID3D11Device_CreateTexture2D(c->dev, &td, NULL, tex);
  if (FAILED(hr)) return hr;
  memset(&rd, 0, sizeof(rd));
  rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
  rd.Format = DXGI_FORMAT_R8_UNORM; /* NV12 的亮度平面 */
  hr = ID3D11Device_CreateRenderTargetView(c->dev, (ID3D11Resource *)*tex, &rd, y);
  if (SUCCEEDED(hr)) {
    rd.Format = DXGI_FORMAT_R8G8_UNORM; /* 色度平面（半宽半高） */
    hr = ID3D11Device_CreateRenderTargetView(c->dev, (ID3D11Resource *)*tex, &rd, uv);
  }
  return hr;
}

static HRESULT MakeStaging(ID3D11Device *dev, int w, int h, DXGI_FORMAT f, ID3D11Texture2D **out)
{
  D3D11_TEXTURE2D_DESC td;
  memset(&td, 0, sizeof(td));
  td.Width = (UINT)w;
  td.Height = (UINT)h;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = f;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_STAGING;
  td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  return ID3D11Device_CreateTexture2D(dev, &td, NULL, out);
}

/* 等设备上之前的工作做完（事件查询）。返回 1 = 做完。 */
static int WaitIdle(ID3D11DeviceContext *ctx, ID3D11Query *q)
{
  HRESULT hr;
  ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q);
  ID3D11DeviceContext_Flush(ctx);
  for (;;) {
    BOOL done = FALSE;
    hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q, &done, sizeof(done), 0);
    if (hr == S_OK) return 1;
    if (FAILED(hr)) return 0;
    Sleep(0);
  }
}

/* 取帧与转换的全部对象。返回 1 = 建好；失败时已写 ERR 与 TEST convert FAIL。 */
static int SetupPipeline(Cs *c)
{
  D3D11_TEXTURE2D_DESC td;
  D3D11_QUERY_DESC qd;
  D3D11_BUFFER_DESC bd;
  D3D11_RASTERIZER_DESC rsd;
  UINT support = 0;
  HRESULT hr;
  int i;
  const char *what = NULL;

  /* 生产者：共享的 BGRA 源 */
  StepBegin("D3D11CreateDevice(producer)");
  hr = StepEnd(MakeDevice(c->adapters[c->chosen], D3D11_CREATE_DEVICE_BGRA_SUPPORT, &c->pdev, &c->pctx, &c->fl));
  if (FAILED(hr)) { what = "producer D3D11CreateDevice"; goto fail; }
  memset(&td, 0, sizeof(td));
  td.Width = (UINT)c->w;
  td.Height = (UINT)c->h;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
  c->scratch = (uint8_t *)malloc((size_t)c->w * (size_t)c->h * 4u);
  if (!c->scratch) { hr = E_OUTOFMEMORY; what = "scratch buffer"; goto fail; }
  cmk_draw_full(c->scratch, (size_t)c->w * 4u, c->w, c->h, 0u, 0u);
  for (i = 0; i < CS_SOURCES; i++) {
    D3D11_SUBRESOURCE_DATA init;
    IDXGIResource *res = NULL;
    init.pSysMem = c->scratch;
    init.SysMemPitch = (UINT)c->w * 4u;
    init.SysMemSlicePitch = 0;
    hr = ID3D11Device_CreateTexture2D(c->pdev, &td, &init, &c->src[i]);
    if (FAILED(hr)) { what = "shared BGRA CreateTexture2D"; goto fail; }
    hr = ID3D11Texture2D_QueryInterface(c->src[i], &IID_IDXGIResource, (void **)&res);
    if (SUCCEEDED(hr)) {
      hr = IDXGIResource_GetSharedHandle(res, &c->srcShared[i]);
      IDXGIResource_Release(res);
    }
    if (FAILED(hr)) { what = "shared BGRA GetSharedHandle"; goto fail; }
  }
  memset(&qd, 0, sizeof(qd));
  qd.Query = D3D11_QUERY_EVENT;
  hr = ID3D11Device_CreateQuery(c->pdev, &qd, &c->pquery);
  if (FAILED(hr)) { what = "producer CreateQuery(EVENT)"; goto fail; }
  if (!WaitIdle(c->pctx, c->pquery)) { hr = E_FAIL; what = "producer initial upload"; goto fail; }

  /* 转换设备：打开共享的源，建 NV12、暂存资源与着色器 */
  StepBegin("D3D11CreateDevice(convert)");
  hr = StepEnd(MakeDevice(c->adapters[c->chosen], D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                          &c->dev, &c->ctx, &c->fl));
  if (FAILED(hr)) { what = "convert D3D11CreateDevice"; goto fail; }
  Say("DEVICE fl=0x%X size=%dx%d from=%s", (unsigned)c->fl, c->w, c->h, c->sizeFrom);
  for (i = 0; i < CS_SOURCES; i++) {
    hr = ID3D11Device_OpenSharedResource(c->dev, c->srcShared[i], &IID_ID3D11Texture2D, (void **)&c->srcOpen[i]);
    if (FAILED(hr)) { what = "OpenSharedResource(BGRA)"; goto fail; }
    hr = ID3D11Device_CreateShaderResourceView(c->dev, (ID3D11Resource *)c->srcOpen[i], NULL, &c->srv[i]);
    if (FAILED(hr)) { what = "CreateShaderResourceView(BGRA)"; goto fail; }
  }
  hr = ID3D11Device_CheckFormatSupport(c->dev, DXGI_FORMAT_NV12, &support);
  Say("FORMAT NV12 support=0x%X hr=0x%08lX", (unsigned)support, (unsigned long)hr);
  if (FAILED(hr) || !(support & D3D11_FORMAT_SUPPORT_RENDER_TARGET)) {
    char got[32];
    snprintf(got, sizeof(got), "0x%X", (unsigned)support);
    (void)pe_skip(&g_Log, "convert", "NV12", "FORMAT_SUPPORT_RENDER_TARGET", "set", got, NULL);
    Test(CASE_CONVERT, "SKIP", c->chosen, "nv12_render_target=0");
    return 0;
  }
  StepBegin("CreateTexture2D(NV12 RT|SR, misc 0)");
  hr = StepEnd(MakeNv12Target(c, 0, &c->nv12, &c->rtvY, &c->rtvUV));
  if (FAILED(hr)) { what = "NV12 convert target and its R8/R8G8 views"; goto fail; }
  StepBegin("CreateTexture2D(NV12 staging, bind 0, misc 0)");
  hr = StepEnd(MakeStaging(c->dev, c->w, c->h, DXGI_FORMAT_NV12, &c->staging));
  if (FAILED(hr)) { what = "NV12 staging"; goto fail; }
  hr = ID3D11Device_CreateVertexShader(c->dev, castsim_dxbc_vs_main, sizeof(castsim_dxbc_vs_main), NULL, &c->vs);
  if (SUCCEEDED(hr))
    hr = ID3D11Device_CreateGeometryShader(c->dev, castsim_dxbc_gs_main, sizeof(castsim_dxbc_gs_main), NULL, &c->gs);
  if (SUCCEEDED(hr))
    hr = ID3D11Device_CreatePixelShader(c->dev, castsim_dxbc_ps_y, sizeof(castsim_dxbc_ps_y), NULL, &c->psY);
  if (SUCCEEDED(hr))
    hr = ID3D11Device_CreatePixelShader(c->dev, castsim_dxbc_ps_uv, sizeof(castsim_dxbc_ps_uv), NULL, &c->psUV);
  if (FAILED(hr)) { what = "shaders (vs_4_0, gs_4_0, ps_4_0)"; goto fail; }
  {
    /* 常量：尺寸、局部数组的下标（运行时给，编译器不能折叠）、色彩空间号与 0。色彩空间号是着色器常量表
     * kCsc 的组号，运行时才给，转换着色器只能按动态下标读这张表（与投屏宿主相同）；取 BT.709 有限范围，
     * 与计数标记的核对口径（castmark.h 的 cmk_bt709_limited）一致 */
    UINT data[8];
    D3D11_SUBRESOURCE_DATA init;
    float zero = 0.0f;
    data[0] = (UINT)c->w;
    data[1] = (UINT)c->h;
    data[2] = (UINT)(GetTickCount64() % 96u);
    data[3] = CS_CSC_BT709_LIMITED;
    memcpy(&data[4], &zero, sizeof(zero));
    data[5] = data[6] = data[7] = 0;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(data);
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    init.pSysMem = data;
    init.SysMemPitch = init.SysMemSlicePitch = 0;
    hr = ID3D11Device_CreateBuffer(c->dev, &bd, &init, &c->cb);
  }
  if (FAILED(hr)) { what = "constant buffer"; goto fail; }
  memset(&rsd, 0, sizeof(rsd));
  rsd.FillMode = D3D11_FILL_SOLID;
  rsd.CullMode = D3D11_CULL_NONE;
  rsd.DepthClipEnable = TRUE;
  rsd.ScissorEnable = TRUE;
  hr = ID3D11Device_CreateRasterizerState(c->dev, &rsd, &c->rs);
  if (SUCCEEDED(hr)) hr = ID3D11Device_CreateQuery(c->dev, &qd, &c->query);
  if (FAILED(hr)) { what = "rasterizer state or query"; goto fail; }
  return 1;

fail:
  Err(CASE_CONVERT, "pipeline", what ? what : "?", "S_OK", "failed", hr, NULL, "size=%dx%d,fl=0x%X", c->w, c->h,
      (unsigned)c->fl);
  Test(CASE_CONVERT, "FAIL", c->chosen, "stage=setup");
  return 0;
}

/* 转换一帧：源 k 两遍画进 NV12 的亮度与色度平面 */
static void Convert(Cs *c, int k, ID3D11RenderTargetView *rtvY, ID3D11RenderTargetView *rtvUV)
{
  ID3D11DeviceContext *x = c->ctx;
  D3D11_VIEWPORT vp;
  D3D11_RECT sc;
  ID3D11ShaderResourceView *nullSrv = NULL;

  ID3D11DeviceContext_IASetInputLayout(x, NULL);
  ID3D11DeviceContext_IASetPrimitiveTopology(x, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
  ID3D11DeviceContext_VSSetShader(x, c->vs, NULL, 0);
  ID3D11DeviceContext_GSSetShader(x, c->gs, NULL, 0);
  ID3D11DeviceContext_GSSetConstantBuffers(x, 0, 1, &c->cb);
  ID3D11DeviceContext_PSSetShaderResources(x, 0, 1, &c->srv[k]);
  ID3D11DeviceContext_RSSetState(x, c->rs);
  memset(&vp, 0, sizeof(vp));
  vp.Width = (float)c->w;
  vp.Height = (float)c->h;
  vp.MaxDepth = 1.0f;
  sc.left = sc.top = 0;
  sc.right = c->w;
  sc.bottom = c->h;
  ID3D11DeviceContext_RSSetViewports(x, 1, &vp);
  ID3D11DeviceContext_RSSetScissorRects(x, 1, &sc);
  ID3D11DeviceContext_OMSetRenderTargets(x, 1, &rtvY, NULL);
  ID3D11DeviceContext_PSSetShader(x, c->psY, NULL, 0);
  ID3D11DeviceContext_Draw(x, 1, 0);
  vp.Width = (float)(c->w / 2);
  vp.Height = (float)(c->h / 2);
  sc.right = c->w / 2;
  sc.bottom = c->h / 2;
  ID3D11DeviceContext_RSSetViewports(x, 1, &vp);
  ID3D11DeviceContext_RSSetScissorRects(x, 1, &sc);
  ID3D11DeviceContext_OMSetRenderTargets(x, 1, &rtvUV, NULL);
  ID3D11DeviceContext_PSSetShader(x, c->psUV, NULL, 0);
  ID3D11DeviceContext_Draw(x, 1, 0);
  ID3D11DeviceContext_OMSetRenderTargets(x, 0, NULL, NULL);
  ID3D11DeviceContext_PSSetShaderResources(x, 0, 1, &nullSrv);
}

/* 生产者写一帧：重画标记与慢移方块两块区域，写进源 k，等它做完 */
static int Produce(Cs *c, int k, unsigned count, uint64_t frame)
{
  cmk_rect r[2];
  int i;
  cmk_draw_dynamic(c->scratch, (size_t)c->w * 4u, c->w, c->h, count, frame);
  r[0] = cmk_mark_rect();
  r[1] = cmk_square_band(c->w);
  for (i = 0; i < 2; i++) {
    D3D11_BOX box;
    box.left = (UINT)r[i].x0;
    box.top = (UINT)r[i].y0;
    box.right = (UINT)r[i].x1;
    box.bottom = (UINT)r[i].y1;
    box.front = 0;
    box.back = 1;
    ID3D11DeviceContext_UpdateSubresource(c->pctx, (ID3D11Resource *)c->src[k], 0, &box,
                                          c->scratch + (size_t)r[i].y0 * (size_t)c->w * 4u + (size_t)r[i].x0 * 4u,
                                          (UINT)c->w * 4u, 0);
  }
  return WaitIdle(c->pctx, c->pquery);
}

/* 一帧映射好的 NV12：核标记与灰阶，留作编码 */
static void CheckMapped(Cs *c, const D3D11_MAPPED_SUBRESOURCE *m, unsigned want, uint64_t frame, int keep)
{
  const uint8_t *y = (const uint8_t *)m->pData;
  const uint8_t *uv = y + (size_t)m->RowPitch * (size_t)c->h;
  csc_frame_check fc;
  char w[48], g[48];

  (void)csc_check_nv12(y, m->RowPitch, uv, m->RowPitch, c->w, c->h, &fc);
  if (fc.marker_ok && fc.count == want) {
    g_St.marksOk++;
    g_St.lastCount = fc.count;
  } else {
    g_St.marksBad++;
    snprintf(w, sizeof(w), "%u", want);
    if (fc.marker_ok) snprintf(g, sizeof(g), "%u", fc.count);
    else snprintf(g, sizeof(g), "absent");
    Err(CASE_MARKS, "staging-nv12", "castmark.count", w, g, 0, NULL, "frame=%llu,size=%dx%d,margin=%.1f",
        (unsigned long long)frame, c->w, c->h, fc.margin);
  }
  if (!fc.patch_ok) {
    g_St.patchesBad++;
    snprintf(w, sizeof(w), "Y=%.0f/%.0f,CbCr=128", fc.want_y[0], fc.want_y[1]);
    snprintf(g, sizeof(g), "Y=%.1f/%.1f,Cb=%.1f/%.1f,Cr=%.1f/%.1f", fc.y[0], fc.y[1], fc.cb[0], fc.cb[1], fc.cr[0],
             fc.cr[1]);
    Err(CASE_MARKS, "staging-nv12", "gray-patches", w, g, 0, CSC_PATCH_BASIS, "frame=%llu", (unsigned long long)frame);
  }
  /* 编码留帧：每个新计数留一帧（紧凑 NV12） */
  if (keep && fc.marker_ok && fc.count == want && c->encN < c->encMax &&
      (c->encN == 0 || c->encCount[c->encN - 1] != want)) {
    size_t luma = (size_t)c->w * (size_t)c->h;
    uint8_t *f = (uint8_t *)malloc(luma * 3u / 2u);
    if (f) {
      int r;
      for (r = 0; r < c->h; r++) memcpy(f + (size_t)r * c->w, y + (size_t)r * m->RowPitch, (size_t)c->w);
      for (r = 0; r < c->h / 2; r++)
        memcpy(f + luma + (size_t)r * c->w, uv + (size_t)r * m->RowPitch, (size_t)c->w);
      c->encFrame[c->encN] = f;
      c->encCount[c->encN] = want;
      c->encN++;
    }
  }
}

/* ---- 视频处理 -------------------------------------------------------------------------------------------------------- */

/* 视频处理器与它的输入输出视图。返回 1 = 可用；不支持时已写 SKIP 行，失败时已写 ERR。 */
static int SetupVp(Cs *c)
{
  D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd;
  D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ov;
  D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC iv;
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs;
  RECT rc;
  UINT inSup = 0, outSup = 0;
  HRESULT hr;
  ID3D11RenderTargetView *y = NULL, *uv = NULL;
  int i;
  char got[48];

  hr = ID3D11Device_QueryInterface(c->dev, &IID_ID3D11VideoDevice, (void **)&c->vdev);
  if (SUCCEEDED(hr)) hr = ID3D11DeviceContext_QueryInterface(c->ctx, &IID_ID3D11VideoContext, (void **)&c->vctx);
  if (FAILED(hr)) {
    (void)pe_skip(&g_Log, "vpblt", "device", "ID3D11VideoDevice", "present", "absent", NULL);
    return 0;
  }
  memset(&cd, 0, sizeof(cd));
  cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
  cd.InputFrameRate.Numerator = 60;
  cd.InputFrameRate.Denominator = 1;
  cd.InputWidth = (UINT)c->w;
  cd.InputHeight = (UINT)c->h;
  cd.OutputFrameRate = cd.InputFrameRate;
  cd.OutputWidth = (UINT)c->w;
  cd.OutputHeight = (UINT)c->h;
  cd.Usage = D3D11_VIDEO_USAGE_OPTIMAL_QUALITY;
  hr = ID3D11VideoDevice_CreateVideoProcessorEnumerator(c->vdev, &cd, &c->venum);
  if (FAILED(hr)) {
    Err(CASE_VPBLT, "vp-enum", "CreateVideoProcessorEnumerator", "S_OK", "failed", hr, NULL, "size=%dx%d", c->w, c->h);
    return 0;
  }
  (void)ID3D11VideoProcessorEnumerator_CheckVideoProcessorFormat(c->venum, DXGI_FORMAT_B8G8R8A8_UNORM, &inSup);
  (void)ID3D11VideoProcessorEnumerator_CheckVideoProcessorFormat(c->venum, DXGI_FORMAT_NV12, &outSup);
  Say("VPFMT format=%u(B8G8R8A8_UNORM) support=0x%X; format=%u(NV12) support=0x%X", (unsigned)DXGI_FORMAT_B8G8R8A8_UNORM,
      (unsigned)inSup, (unsigned)DXGI_FORMAT_NV12, (unsigned)outSup);
  if (!(inSup & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) || !(outSup & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT)) {
    snprintf(got, sizeof(got), "in=0x%X,out=0x%X", (unsigned)inSup, (unsigned)outSup);
    (void)pe_skip(&g_Log, "vpblt", "vp-enum", "BGRA-in,NV12-out", "supported", got, NULL);
    return 0;
  }
  hr = ID3D11VideoDevice_CreateVideoProcessor(c->vdev, c->venum, 0, &c->vp);
  if (SUCCEEDED(hr)) hr = MakeNv12Target(c, 0, &c->vpOut, &y, &uv);
  if (y) ID3D11RenderTargetView_Release(y);
  if (uv) ID3D11RenderTargetView_Release(uv);
  if (SUCCEEDED(hr)) {
    memset(&ov, 0, sizeof(ov));
    ov.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    hr = ID3D11VideoDevice_CreateVideoProcessorOutputView(c->vdev, (ID3D11Resource *)c->vpOut, c->venum, &ov,
                                                          &c->vpOutView);
  }
  for (i = 0; SUCCEEDED(hr) && i < CS_SOURCES; i++) {
    memset(&iv, 0, sizeof(iv));
    iv.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    hr = ID3D11VideoDevice_CreateVideoProcessorInputView(c->vdev, (ID3D11Resource *)c->srcOpen[i], c->venum, &iv,
                                                         &c->vpIn[i]);
  }
  if (SUCCEEDED(hr)) hr = MakeStaging(c->dev, c->w, c->h, DXGI_FORMAT_NV12, &c->vpStaging);
  if (FAILED(hr)) {
    Err(CASE_VPBLT, "vp", "CreateVideoProcessor/views", "S_OK", "failed", hr, NULL, "size=%dx%d", c->w, c->h);
    return 0;
  }
  /* 输入是全范围 RGB，输出是 BT.709 有限范围的 YCbCr（与着色器转换同一口径） */
  memset(&cs, 0, sizeof(cs));
  cs.RGB_Range = 0;
  cs.YCbCr_Matrix = 1;
  cs.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
  ID3D11VideoContext_VideoProcessorSetStreamColorSpace(c->vctx, c->vp, 0, &cs);
  memset(&cs, 0, sizeof(cs));
  cs.YCbCr_Matrix = 1;
  cs.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
  ID3D11VideoContext_VideoProcessorSetOutputColorSpace(c->vctx, c->vp, &cs);
  ID3D11VideoContext_VideoProcessorSetStreamFrameFormat(c->vctx, c->vp, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
  /* 一路输入的目标矩形缺省是空矩形，不设就不往输出上画（VideoProcessorSetStreamDestRect 的说明）；源矩形与输出
   * 目标矩形缺省是整幅，这里一并写明。 */
  rc.left = 0;
  rc.top = 0;
  rc.right = c->w;
  rc.bottom = c->h;
  ID3D11VideoContext_VideoProcessorSetStreamSourceRect(c->vctx, c->vp, 0, TRUE, &rc);
  ID3D11VideoContext_VideoProcessorSetStreamDestRect(c->vctx, c->vp, 0, TRUE, &rc);
  ID3D11VideoContext_VideoProcessorSetOutputTargetRect(c->vctx, c->vp, TRUE, &rc);
  return 1;
}

/* 一次 VideoProcessorBlt 并读回核对 */
static void VpBltCheck(Cs *c, int k, unsigned want, uint64_t frame)
{
  D3D11_VIDEO_PROCESSOR_STREAM st;
  D3D11_MAPPED_SUBRESOURCE m;
  csc_frame_check fc;
  HRESULT hr;
  char w[48], g[64];

  memset(&st, 0, sizeof(st));
  st.Enable = TRUE;
  st.pInputSurface = c->vpIn[k];
  hr = ID3D11VideoContext_VideoProcessorBlt(c->vctx, c->vp, c->vpOutView, 0, 1, &st);
  g_St.vpBlt++;
  if (FAILED(hr)) {
    g_St.vpBad++;
    Err(CASE_VPBLT, "vp", "VideoProcessorBlt", "S_OK", "failed", hr, NULL, "frame=%llu", (unsigned long long)frame);
    return;
  }
  ID3D11DeviceContext_CopyResource(c->ctx, (ID3D11Resource *)c->vpStaging, (ID3D11Resource *)c->vpOut);
  hr = ID3D11DeviceContext_Map(c->ctx, (ID3D11Resource *)c->vpStaging, 0, D3D11_MAP_READ, 0, &m);
  if (FAILED(hr)) {
    g_St.vpBad++;
    Err(CASE_VPBLT, "vp-staging", "Map", "S_OK", "failed", hr, NULL, "frame=%llu", (unsigned long long)frame);
    return;
  }
  (void)csc_check_nv12((const uint8_t *)m.pData, m.RowPitch, (const uint8_t *)m.pData + (size_t)m.RowPitch * c->h,
                       m.RowPitch, c->w, c->h, &fc);
  ID3D11DeviceContext_Unmap(c->ctx, (ID3D11Resource *)c->vpStaging, 0);
  if (fc.marker_ok && fc.count == want && fc.patch_ok) {
    g_St.vpOk++;
    return;
  }
  g_St.vpBad++;
  if (!(fc.marker_ok && fc.count == want)) {
    snprintf(w, sizeof(w), "%u", want);
    if (fc.marker_ok) snprintf(g, sizeof(g), "%u", fc.count);
    else snprintf(g, sizeof(g), "absent");
    Err(CASE_VPBLT, "vp-nv12", "castmark.count", w, g, 0, NULL, "frame=%llu", (unsigned long long)frame);
  }
  if (!fc.patch_ok) {
    snprintf(w, sizeof(w), "Y=%.0f/%.0f,CbCr=128", fc.want_y[0], fc.want_y[1]);
    snprintf(g, sizeof(g), "Y=%.1f/%.1f,Cb=%.1f/%.1f,Cr=%.1f/%.1f", fc.y[0], fc.y[1], fc.cb[0], fc.cb[1], fc.cr[0],
             fc.cr[1]);
    Err(CASE_VPBLT, "vp-nv12", "gray-patches", w, g, 0, CSC_PATCH_BASIS, "frame=%llu", (unsigned long long)frame);
  }
}

/* ---- 主循环 ---------------------------------------------------------------------------------------------------------- */

typedef struct {
  int pending;
  unsigned count;
  uint64_t frame;
  double t;
} CsPending;

/* 试一次 DONOTWAIT 映射；就绪时核对。block 为 1 时（收尾）超过截止之前每拍再试，之后改用阻塞映射。 */
static void TryMap(Cs *c, CsPending *p)
{
  D3D11_MAPPED_SUBRESOURCE m;
  HRESULT hr;
  double ms;
  char got[64];

  if (!p->pending) return;
  hr = ID3D11DeviceContext_Map(c->ctx, (ID3D11Resource *)c->staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
  ms = NowMs() - p->t;
  if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
    if (!csc_map_try(&g_St.map, 1, ms)) return;
    /* 超过截止：写 ERR，改用阻塞映射接着跑 */
    snprintf(got, sizeof(got), "busy(%u tries,%.0fms)", g_St.map.run, ms);
    Err(CASE_MAP, "staging-nv12", "DONOTWAIT", "ready<=2000ms", got, hr, CSC_MAP_DEADLINE_BASIS,
        "fmt=NV12,%dx%d,bind=0x0,misc=0x0,frame=%llu", c->w, c->h, (unsigned long long)p->frame);
    hr = ID3D11DeviceContext_Map(c->ctx, (ID3D11Resource *)c->staging, 0, D3D11_MAP_READ, 0, &m);
    csc_map_after_block(&g_St.map, SUCCEEDED(hr), NowMs() - p->t);
    if (FAILED(hr)) {
      Err(CASE_MAP, "staging-nv12", "Map(blocking)", "S_OK", "failed", hr, NULL, "frame=%llu",
          (unsigned long long)p->frame);
      p->pending = 0;
      return;
    }
  } else if (FAILED(hr)) {
    g_St.map.tries++;
    g_St.map.errors++;
    Err(CASE_MAP, "staging-nv12", "Map(DONOTWAIT)", "S_OK|WAS_STILL_DRAWING", "failed", hr, NULL, "frame=%llu",
        (unsigned long long)p->frame);
    p->pending = 0;
    return;
  } else {
    (void)csc_map_try(&g_St.map, 0, ms);
  }
  CheckMapped(c, &m, p->count, p->frame, 1);
  ID3D11DeviceContext_Unmap(c->ctx, (ID3D11Resource *)c->staging, 0);
  p->pending = 0;
}

static void StatLine(double tMs)
{
  Say("STAT castsim t_ms=%.0f frames=%u converted=%u copies=%u map_tries=%u map_ok=%u map_busy=%u map_busy_run_max=%u "
      "map_ms_max=%.1f map_timeouts=%u marks_ok=%u marks_bad=%u patches_bad=%u count=%u vp_blt=%u vp_ok=%u",
      tMs, g_St.frames, g_St.converted, g_St.copies, g_St.map.tries, g_St.map.ok, g_St.map.busy, g_St.map.longest_run,
      g_St.map.longest_ms, g_St.map.timeouts, g_St.marksOk, g_St.marksBad, g_St.patchesBad, g_St.lastCount,
      g_St.vpBlt, g_St.vpOk);
}

static void RunLoop(Cs *c, const CsArgs *a)
{
  CsPending p;
  double t0 = NowMs(), end = t0 + a->seconds * 1000.0, nextStat = t0 + 1000.0, now;
  double nextVp = t0 + CSC_VP_FIRST_MS;
  uint64_t frame;
  char stage[96];

  memset(&p, 0, sizeof(p));
  snprintf(stage, sizeof(stage), "the main loop (%u s)", (unsigned)a->seconds);
  WatchStageMs(stage, a->seconds * 1000u + CS_STAGE_MS);
  for (frame = 0;; frame++) {
    double next = t0 + (double)frame * CS_TICK_MS;
    unsigned count;
    int k = (int)(frame % CS_SOURCES);

    while ((now = NowMs()) < next) Sleep((DWORD)((next - now) > 2.0 ? 1 : 0));
    if (now >= end) break;
    TryMap(c, &p);
    count = cmk_count_at_ms((uint64_t)(now - t0));
    if (!Produce(c, k, count, frame)) {
      Err(CASE_CONVERT, "producer", "event-query", "S_OK", "failed", E_FAIL, NULL, "frame=%llu",
          (unsigned long long)frame);
      break;
    }
    Convert(c, k, c->rtvY, c->rtvUV);
    g_St.converted++;
    if (!p.pending) {
      /* 宿主录到的拷贝：整块 NV12 拷进暂存资源（目标位置 (0,0,0)，源框为空即整块） */
      ID3D11DeviceContext_CopySubresourceRegion(c->ctx, (ID3D11Resource *)c->staging, 0, 0, 0, 0,
                                                (ID3D11Resource *)c->nv12, 0, NULL);
      g_St.copies++;
      p.pending = 1;
      p.count = count;
      p.frame = frame;
      p.t = NowMs();
    }
    ID3D11DeviceContext_Flush(c->ctx);
    if (c->vpUsable && csc_vp_due(now, &nextVp)) VpBltCheck(c, k, count, frame);
    g_St.frames++;
    if (now >= nextStat) {
      StatLine(now - t0);
      nextStat += 1000.0;
    }
  }
  /* 收尾：最后一次拷贝照样按 DONOTWAIT 轮询到就绪或截止 */
  while (p.pending) {
    TryMap(c, &p);
    if (p.pending) Sleep(16);
  }
  StatLine(NowMs() - t0);
}

/* 主循环之后的三项结论 */
static void JudgeLoop(Cs *c)
{
  csc_map_verdict v = csc_map_judge(&g_St.map);
  char got[96];

  Test(CASE_CONVERT, g_St.converted ? "PASS" : "FAIL", c->chosen, "frames=%u converted=%u", g_St.frames,
       g_St.converted);
  if (v == CSC_MAP_NEVER) {
    snprintf(got, sizeof(got), "never-ready(busy %u/%u tries)", g_St.map.busy, g_St.map.tries);
    Err(CASE_MAP, "staging-nv12", "DONOTWAIT", "ready", got, DXGI_ERROR_WAS_STILL_DRAWING, CSC_MAP_DEADLINE_BASIS,
        "fmt=NV12,%dx%d,bind=0x0,misc=0x0,timeouts=%u", c->w, c->h, g_St.map.timeouts);
  }
  Test(CASE_MAP, (v == CSC_MAP_OK) ? "PASS" : "FAIL", c->chosen,
       "verdict=%s tries=%u ok=%u busy=%u busy_run_max=%u ms_max=%.1f timeouts=%u errors=%u",
       csc_map_verdict_name(v), g_St.map.tries, g_St.map.ok, g_St.map.busy, g_St.map.longest_run, g_St.map.longest_ms,
       g_St.map.timeouts, g_St.map.errors);
  Test(CASE_MARKS, (g_St.marksOk > 0 && g_St.marksBad == 0 && g_St.patchesBad == 0) ? "PASS" : "FAIL", c->chosen,
       "ok=%u bad=%u patches_bad=%u kept=%u", g_St.marksOk, g_St.marksBad, g_St.patchesBad, c->encN);
  if (!g_St.marksOk && !g_St.marksBad)
    Err(CASE_MARKS, "staging-nv12", "frames-read", ">=1", "0", 0, NULL, "map=%s", csc_map_verdict_name(v));
}

/* ---- 跨进程 ---------------------------------------------------------------------------------------------------------- */

/* 读一个用户态驱动日志文件。返回 1 = 读到（文件在） */
static int ReadUmdLog(DWORD pid, csc_umd_scan *s, char *path, size_t n)
{
  HANDLE f;
  LARGE_INTEGER size;
  char *buf;
  DWORD got = 0;

  snprintf(path, n, "C:\\rock5t\\tmp\\d3d10umd-%lu.log", (unsigned long)pid);
  csc_umd_init(s);
  f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                  FILE_ATTRIBUTE_NORMAL, NULL);
  if (f == INVALID_HANDLE_VALUE) return 0;
  if (!GetFileSizeEx(f, &size) || size.QuadPart > 64ll * 1024 * 1024) {
    CloseHandle(f);
    return 0;
  }
  buf = (char *)malloc((size_t)size.QuadPart + 1u);
  if (buf && ReadFile(f, buf, (DWORD)size.QuadPart, &got, NULL)) csc_umd_text(s, buf, got);
  free(buf);
  CloseHandle(f);
  return 1;
}

/* 子进程：打开父进程给的共享 NV12 与 BGRA，读、写、核对。只写自己的行，最后一行 CHILDSUM。 */
static int ChildMain(const CsArgs *a)
{
  Cs c;
  ID3D11Texture2D *nv12 = NULL, *bgra = NULL, *st = NULL, *stb = NULL;
  D3D11_TEXTURE2D_DESC td;
  D3D11_MAPPED_SUBRESOURCE m;
  csc_frame_check fc;
  HRESULT hr;
  UINT i;
  unsigned pass = 0, fail = 0;
  char w[64], g[64];
  uint8_t box[CS_CHILD_BOX * CS_CHILD_BOX * 4];
  D3D11_BOX b;

  memset(&c, 0, sizeof(c));
  c.chosen = -1;
  c.w = a->width;
  c.h = a->height;
  ListAdapters(&c);
  for (i = 0; i < c.adapterCount; i++)
    if ((uint32_t)c.desc[i].AdapterLuid.HighPart == a->luidHigh && c.desc[i].AdapterLuid.LowPart == a->luidLow)
      c.chosen = (int)i;
  if (c.chosen < 0) {
    snprintf(g, sizeof(g), "%08X:%08X", (unsigned)a->luidHigh, (unsigned)a->luidLow);
    (void)pe_env(&g_Log, "child", "dxgi", "adapter-luid", "listed", g, NULL);
    Say("CHILDSUM pass=0 fail=0 skip=1 err=%u env=%u repeats=%u", g_Log.err, g_Log.env, g_Log.repeats);
    return CS_CHILD_EXIT_ENV;
  }
  hr = MakeDevice(c.adapters[c.chosen], D3D11_CREATE_DEVICE_BGRA_SUPPORT, &c.dev, &c.ctx, &c.fl);
  if (FAILED(hr)) {
    Err(CASE_CHILD, "device", "D3D11CreateDevice", "S_OK", "failed", hr, NULL, NULL);
    fail++;
    goto done;
  }
  /* 共享的 NV12：打开、拷进自己的暂存资源、映射、核计数 */
  hr = ID3D11Device_OpenSharedResource(c.dev, (HANDLE)(ULONG_PTR)a->nv12Handle, &IID_ID3D11Texture2D, (void **)&nv12);
  if (FAILED(hr)) {
    Err(CASE_CHILD, "shared-nv12", "OpenSharedResource", "S_OK", "failed", hr, NULL, "handle=0x%llX",
        (unsigned long long)a->nv12Handle);
    fail++;
  } else {
    ID3D11Texture2D_GetDesc(nv12, &td);
    if (td.Format != DXGI_FORMAT_NV12 || (int)td.Width != c.w || (int)td.Height != c.h) {
      snprintf(w, sizeof(w), "NV12,%dx%d", c.w, c.h);
      snprintf(g, sizeof(g), "fmt=%u,%ux%u", (unsigned)td.Format, td.Width, td.Height);
      Err(CASE_CHILD, "shared-nv12", "desc", w, g, 0, NULL, NULL);
      fail++;
    } else if (FAILED(hr = MakeStaging(c.dev, c.w, c.h, DXGI_FORMAT_NV12, &st))) {
      Err(CASE_CHILD, "staging-nv12", "CreateTexture2D", "S_OK", "failed", hr, NULL, NULL);
      fail++;
    } else {
      ID3D11DeviceContext_CopyResource(c.ctx, (ID3D11Resource *)st, (ID3D11Resource *)nv12);
      hr = ID3D11DeviceContext_Map(c.ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m);
      if (FAILED(hr)) {
        Err(CASE_CHILD, "staging-nv12", "Map", "S_OK", "failed", hr, NULL, NULL);
        fail++;
      } else {
        (void)csc_check_nv12((const uint8_t *)m.pData, m.RowPitch, (const uint8_t *)m.pData + (size_t)m.RowPitch * c.h,
                             m.RowPitch, c.w, c.h, &fc);
        ID3D11DeviceContext_Unmap(c.ctx, (ID3D11Resource *)st, 0);
        if (fc.marker_ok && fc.count == a->childCount && fc.patch_ok) {
          pass++;
          Say("CHILD nv12 PASS count=%u y=%.1f/%.1f", fc.count, fc.y[0], fc.y[1]);
        } else {
          snprintf(w, sizeof(w), "%u", (unsigned)a->childCount);
          if (fc.marker_ok) snprintf(g, sizeof(g), "%u", fc.count);
          else snprintf(g, sizeof(g), "absent");
          Err(CASE_CHILD, "shared-nv12", "castmark.count", w, g, 0, NULL, "patch_ok=%d,y=%.1f/%.1f", fc.patch_ok,
              fc.y[0], fc.y[1]);
          fail++;
        }
      }
    }
  }
  /* 共享的 BGRA：打开，对右上角调一次 UpdateSubresource（CPU 写打开来的共享资源），再读回这一角 */
  hr = ID3D11Device_OpenSharedResource(c.dev, (HANDLE)(ULONG_PTR)a->bgraHandle, &IID_ID3D11Texture2D, (void **)&bgra);
  if (FAILED(hr)) {
    Err(CASE_CHILD, "shared-bgra", "OpenSharedResource", "S_OK", "failed", hr, NULL, "handle=0x%llX",
        (unsigned long long)a->bgraHandle);
    fail++;
    goto done;
  }
  for (i = 0; i < sizeof(box); i += 4) {
    box[i] = box[i + 1] = box[i + 2] = (uint8_t)CS_CHILD_VALUE;
    box[i + 3] = 255u;
  }
  b.left = (UINT)(c.w - CS_CHILD_BOX);
  b.right = (UINT)c.w;
  b.top = 0;
  b.bottom = CS_CHILD_BOX;
  b.front = 0;
  b.back = 1;
  ID3D11DeviceContext_UpdateSubresource(c.ctx, (ID3D11Resource *)bgra, 0, &b, box, CS_CHILD_BOX * 4, 0);
  ID3D11DeviceContext_Flush(c.ctx);
  hr = MakeStaging(c.dev, c.w, c.h, DXGI_FORMAT_B8G8R8A8_UNORM, &stb);
  if (SUCCEEDED(hr)) {
    ID3D11DeviceContext_CopyResource(c.ctx, (ID3D11Resource *)stb, (ID3D11Resource *)bgra);
    hr = ID3D11DeviceContext_Map(c.ctx, (ID3D11Resource *)stb, 0, D3D11_MAP_READ, 0, &m);
  }
  if (FAILED(hr)) {
    Err(CASE_CHILD, "shared-bgra", "readback", "S_OK", "failed", hr, NULL, NULL);
    fail++;
  } else {
    const uint8_t *in = (const uint8_t *)m.pData + (size_t)(c.w - CS_CHILD_BOX / 2) * 4u + (size_t)(CS_CHILD_BOX / 2) * m.RowPitch;
    const uint8_t *out = (const uint8_t *)m.pData + (size_t)(c.w - CS_CHILD_BOX - 4) * 4u + (size_t)(CS_CHILD_BOX / 2) * m.RowPitch;
    if (in[0] == CS_CHILD_VALUE && in[1] == CS_CHILD_VALUE && in[2] == CS_CHILD_VALUE && out[0] == CMK_RGB_BG) {
      pass++;
      Say("CHILD bgra-write PASS inside=%u outside=%u", in[0], out[0]);
    } else {
      snprintf(w, sizeof(w), "inside=%u,outside=%u", CS_CHILD_VALUE, CMK_RGB_BG);
      snprintf(g, sizeof(g), "inside=%u,outside=%u", in[0], out[0]);
      Err(CASE_CHILD, "shared-bgra", "UpdateSubresource", w, g, 0, NULL, NULL);
      fail++;
    }
    ID3D11DeviceContext_Unmap(c.ctx, (ID3D11Resource *)stb, 0);
  }
done:
  if (stb) ID3D11Texture2D_Release(stb);
  if (st) ID3D11Texture2D_Release(st);
  if (bgra) ID3D11Texture2D_Release(bgra);
  if (nv12) ID3D11Texture2D_Release(nv12);
  if (c.ctx) ID3D11DeviceContext_Release(c.ctx);
  if (c.dev) ID3D11Device_Release(c.dev);
  Say("CHILDSUM pass=%u fail=%u skip=0 err=%u env=%u repeats=%u", pass, fail, g_Log.err, g_Log.env, g_Log.repeats);
  return fail ? CS_CHILD_EXIT_FAIL : CS_CHILD_EXIT_OK;
}

/* 父进程一侧：备好共享 NV12，起子进程，转发它的输出，读回它写的一角，再看两份日志 */
static void RunChild(Cs *c)
{
  WCHAR exe[MAX_PATH], cmd[1024];
  SECURITY_ATTRIBUTES sa;
  HANDLE rd = NULL, wr = NULL;
  STARTUPINFOW si;
  PROCESS_INFORMATION pi;
  IDXGIResource *res = NULL;
  unsigned want, cpass = 0, cfail = 0, cskip = 0, cerr = 0, cenv = 0, crep = 0, gotSum = 0;
  DWORD code = 0;
  HRESULT hr;
  int k = 0, bgraOk = 0;
  char line[PE_LINE_MAX], path[MAX_PATH];
  size_t used = 0;
  csc_umd_scan s;

  WatchStageMs("the child process", CS_CHILD_WAIT_MS + CS_STAGE_MS);
  hr = MakeNv12Target(c, D3D11_RESOURCE_MISC_SHARED, &c->sharedNv12, &c->srtvY, &c->srtvUV);
  if (SUCCEEDED(hr)) {
    hr = ID3D11Texture2D_QueryInterface(c->sharedNv12, &IID_IDXGIResource, (void **)&res);
    if (SUCCEEDED(hr)) {
      hr = IDXGIResource_GetSharedHandle(res, &c->sharedNv12Handle);
      IDXGIResource_Release(res);
    }
  }
  if (FAILED(hr)) {
    Err(CASE_CHILD, "shared-nv12", "CreateTexture2D(MISC_SHARED)", "S_OK", "failed", hr, NULL, "size=%dx%d", c->w,
        c->h);
    Test(CASE_CHILD, "FAIL", c->chosen, "stage=shared-nv12");
    (void)pe_skip(&g_Log, "barrier", "child", "process", "started", "absent", NULL);
    Test(CASE_BARRIER, "SKIP", c->chosen, "child=not-started");
    return;
  }
  /* 一个子进程才会读到的计数：主循环用过的计数之后再加 1 */
  want = (g_St.lastCount + 1u) & CMK_COUNT_MASK;
  if (!Produce(c, k, want, 0)) {
    Err(CASE_CHILD, "producer", "event-query", "S_OK", "failed", E_FAIL, NULL, NULL);
  }
  Convert(c, k, c->srtvY, c->srtvUV);
  (void)WaitIdle(c->ctx, c->query);

  GetModuleFileNameW(NULL, exe, MAX_PATH);
  swprintf(cmd, 1024, L"\"%ls\" -child -nv12 0x%llX -bgra 0x%llX -width %d -height %d -count %u -luid %08lX:%08lX", exe,
           (unsigned long long)(ULONG_PTR)c->sharedNv12Handle, (unsigned long long)(ULONG_PTR)c->srcShared[k], c->w,
           c->h, want, (unsigned long)c->desc[c->chosen].AdapterLuid.HighPart,
           (unsigned long)c->desc[c->chosen].AdapterLuid.LowPart);
  memset(&sa, 0, sizeof(sa));
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  if (!CreatePipe(&rd, &wr, &sa, 0)) {
    Err(CASE_CHILD, "process", "CreatePipe", "ok", "failed", HRESULT_FROM_WIN32(GetLastError()), NULL, NULL);
    Test(CASE_CHILD, "FAIL", c->chosen, "stage=pipe");
    Test(CASE_BARRIER, "SKIP", c->chosen, "child=not-started");
    return;
  }
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  memset(&si, 0, sizeof(si));
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = wr;
  si.hStdError = wr;
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  memset(&pi, 0, sizeof(pi));
  if (!CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
    Err(CASE_CHILD, "process", "CreateProcessW", "ok", "failed", HRESULT_FROM_WIN32(GetLastError()), NULL, NULL);
    CloseHandle(rd);
    CloseHandle(wr);
    Test(CASE_CHILD, "FAIL", c->chosen, "stage=create-process");
    Test(CASE_BARRIER, "SKIP", c->chosen, "child=not-started");
    return;
  }
  CloseHandle(wr);
  Say("CHILD pid=%lu count=%u", (unsigned long)pi.dwProcessId, want);
  /* 转发子进程的行；CHILDSUM 一行取计数 */
  for (;;) {
    char buf[512];
    DWORD n = 0, i;
    if (!ReadFile(rd, buf, sizeof(buf), &n, NULL) || n == 0) break;
    for (i = 0; i < n; i++) {
      if (buf[i] == '\r') continue;
      if (buf[i] != '\n' && used + 1 < sizeof(line)) {
        line[used++] = buf[i];
        continue;
      }
      if (buf[i] != '\n') continue;
      line[used] = 0;
      used = 0;
      if (sscanf(line, "CHILDSUM pass=%u fail=%u skip=%u err=%u env=%u repeats=%u", &cpass, &cfail, &cskip, &cerr,
                 &cenv, &crep) == 6)
        gotSum = 1;
      Say("%s", line);
    }
  }
  CloseHandle(rd);
  if (WaitForSingleObject(pi.hProcess, CS_CHILD_WAIT_MS) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  pe_add_counts(&g_Log, cerr, cenv, 0, crep);
  g_CaseErr[CASE_CHILD] += cerr;

  /* 父进程读回子进程写的一角（经创建它的生产者设备） */
  if (SUCCEEDED(MakeStaging(c->pdev, c->w, c->h, DXGI_FORMAT_B8G8R8A8_UNORM, &c->pstaging))) {
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11DeviceContext_CopyResource(c->pctx, (ID3D11Resource *)c->pstaging, (ID3D11Resource *)c->src[k]);
    if (SUCCEEDED(ID3D11DeviceContext_Map(c->pctx, (ID3D11Resource *)c->pstaging, 0, D3D11_MAP_READ, 0, &m))) {
      const uint8_t *in =
          (const uint8_t *)m.pData + (size_t)(c->w - CS_CHILD_BOX / 2) * 4u + (size_t)(CS_CHILD_BOX / 2) * m.RowPitch;
      bgraOk = in[0] == CS_CHILD_VALUE && in[1] == CS_CHILD_VALUE && in[2] == CS_CHILD_VALUE;
      if (!bgraOk && code != CS_CHILD_EXIT_ENV) {
        char g[32];
        snprintf(g, sizeof(g), "%u", in[0]);
        Err(CASE_CHILD, "shared-bgra", "parent-readback", "90", g, 0, NULL, "child_exit=%lu", (unsigned long)code);
      }
      ID3D11DeviceContext_Unmap(c->pctx, (ID3D11Resource *)c->pstaging, 0);
    }
  }
  if (code == CS_CHILD_EXIT_ENV) {
    Test(CASE_CHILD, "SKIP", c->chosen, "child_exit=%lu", (unsigned long)code);
  } else if (!gotSum) {
    char g[32];
    snprintf(g, sizeof(g), "exit=%lu", (unsigned long)code);
    Err(CASE_CHILD, "process", "CHILDSUM", "present", g, 0, NULL, NULL);
    Test(CASE_CHILD, "FAIL", c->chosen, "child_exit=%lu childsum=absent", (unsigned long)code);
  } else {
    Test(CASE_CHILD, (code == 0 && cfail == 0 && cpass >= 2 && bgraOk) ? "PASS" : "FAIL", c->chosen,
         "child_exit=%lu child_pass=%u child_fail=%u parent_readback=%d", (unsigned long)code, cpass, cfail, bgraOk);
  }

  /* 子进程的用户态驱动日志：CPU 写打开来的共享资源之前要有屏障行 */
  if (!ReadUmdLog(pi.dwProcessId, &s, path, sizeof(path))) {
    (void)pe_skip(&g_Log, "barrier", "umd-log", "file", "present", "absent", path);
    Test(CASE_BARRIER, "SKIP", c->chosen, "log=absent");
  } else if (s.barrier_update > 0) {
    Test(CASE_BARRIER, "PASS", c->chosen, "update_barrier=%u opened=%u update_skip=%u lines=%u", s.barrier_update,
         s.barrier_opened, s.skip_update, s.lines);
  } else {
    char g[64];
    snprintf(g, sizeof(g), s.skip_update ? "skip(%u)" : "absent", s.skip_update);
    Err(CASE_BARRIER, "shared-bgra(opened)", "SharedSync.barrier", "barrier(cross-process)", g, 0,
        "opened resources are shared across processes (SharedSyncCrossProcess)", "where=ResourceUpdateSubResourceUP,log=%s",
        path);
    Test(CASE_BARRIER, "FAIL", c->chosen, "update_barrier=0 update_skip=%u lines=%u", s.skip_update, s.lines);
  }
}

/* 本进程的用户态驱动日志：自建的暂存资源不做屏障；线程栈块的读数 */
static void CheckOwnLog(Cs *c)
{
  csc_umd_scan s;
  char path[MAX_PATH];

  if (!ReadUmdLog(GetCurrentProcessId(), &s, path, sizeof(path))) {
    (void)pe_skip(&g_Log, "umd", "umd-log", "file", "present", "absent", path);
    Test(CASE_UMD, "SKIP", c->chosen, "log=absent");
    return;
  }
  Say("STAT castsim-umd lines=%u map_barrier=%u map_skip=%u update_barrier=%u timeouts_max=%u tls_created=%u "
      "tls_large=%u tls_kinds=%u tls_per_thread_max=%u capped=%u",
      s.lines, s.barrier_map, s.skip_map, s.barrier_update, s.timeouts_max, s.tls_created, s.tls_large, s.tls_kind_max,
      s.tls_per_thread_max, s.capped);
  if (s.tls_large == 0)
    Say("INFO castsim did not take a 0x4c00000 thread stack block (largest request %u bytes per thread); the kernel-log "
        "count of size 4c00000 blocks does not exercise the bounded reuse in this run",
        s.tls_per_thread_max);
  if (s.barrier_map > 0) {
    char g[48];
    snprintf(g, sizeof(g), "barrier(%u line(s),timeouts_max=%u)", s.barrier_map, s.timeouts_max);
    Err(CASE_UMD, "staging-nv12", "SharedSync.barrier", "none(not-cross-process)", g, 0,
        "SharedSyncCrossProcess: own resource without MISC_SHARED/KEYEDMUTEX/BIND_PRESENT", "first=%s",
        s.first_barrier_map);
    Test(CASE_UMD, "FAIL", c->chosen, "map_barrier=%u map_skip=%u", s.barrier_map, s.skip_map);
  } else {
    Test(CASE_UMD, "PASS", c->chosen, "map_barrier=0 map_skip=%u tls_large=%u", s.skip_map, s.tls_large);
  }
}

/* ---- 编码与解码 ------------------------------------------------------------------------------------------------------ */

typedef struct {
  IMFTransform *mft;
  IMFMediaEventGenerator *gen;
  ICodecAPI *codecapi;
  IMFDXGIDeviceManager *mgr;
  ID3D12Device *dev12;
  UINT token;
  int qpSet;
  uint8_t *stream;
  size_t bytes, cap;
  unsigned out;
} CsEnc;

/* 配置编码器失败的那一步：由调用方决定写 INFO（还有别的设备管理器可试）还是 ERR（已是最后一种） */
typedef struct {
  const char *field, *want, *got;
  HRESULT hr;
  char ctx[64];
} CsEncFail;

static int EncFail(CsEncFail *f, const char *field, const char *want, const char *got, HRESULT hr, const char *ctx)
{
  f->field = field;
  f->want = want;
  f->got = got;
  f->hr = hr;
  snprintf(f->ctx, sizeof(f->ctx), "%s", ctx ? ctx : "");
  return 0;
}

static void EncRelease(CsEnc *e)
{
  if (e->codecapi) ICodecAPI_Release(e->codecapi);
  if (e->gen) IMFMediaEventGenerator_Release(e->gen);
  if (e->mft) IMFTransform_Release(e->mft);
  if (e->mgr) IMFDXGIDeviceManager_Release(e->mgr);
  if (e->dev12) ID3D12Device_Release(e->dev12);
  free(e->stream);
  memset(e, 0, sizeof(*e));
}

static HRESULT MakeType(const Cs *c, int output, IMFMediaType **out)
{
  IMFMediaType *t = NULL;
  HRESULT hr = MFCreateMediaType(&t);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, output ? &MFVideoFormat_H264 : &MFVideoFormat_NV12);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, ((UINT64)c->w << 32) | (UINT32)c->h);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_RATE, ((UINT64)CS_ENC_FPS << 32) | 1u);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_PIXEL_ASPECT_RATIO, ((UINT64)1 << 32) | 1u);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(t, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  if (output) {
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(t, &MF_MT_AVG_BITRATE, CS_ENC_BITRATE);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(t, &MF_MT_MPEG2_PROFILE, (UINT32)eAVEncH264VProfile_Main);
  }
  if (FAILED(hr) && t) { IMFMediaType_Release(t); t = NULL; }
  *out = t;
  return hr;
}

/* 交给编码器一种设备管理器（d3d12 或 d3d11 设备；none 不交）。返回 S_OK 或失败的 HRESULT */
static HRESULT SetManager(Cs *c, CsEnc *e, int m)
{
  HRESULT hr;
  if (m == MGR_NONE) return S_OK;
  hr = MFCreateDXGIDeviceManager(&e->token, &e->mgr);
  if (SUCCEEDED(hr) && m == MGR_D3D12) {
    hr = D3D12CreateDevice((IUnknown *)c->adapters[c->chosen], D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device,
                           (void **)&e->dev12);
    if (SUCCEEDED(hr)) hr = IMFDXGIDeviceManager_ResetDevice(e->mgr, (IUnknown *)e->dev12, e->token);
  } else if (SUCCEEDED(hr)) {
    (void)VpmfProtectDevice(c->dev);
    hr = IMFDXGIDeviceManager_ResetDevice(e->mgr, (IUnknown *)c->dev, e->token);
  }
  if (SUCCEEDED(hr)) {
    StepBegin("ProcessMessage(SET_D3D_MANAGER)");
    hr = StepEnd(IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)e->mgr));
  }
  return hr;
}

static int SetCodecValue(ICodecAPI *api, const GUID *key, VARTYPE vt, ULONGLONG v)
{
  VARIANT var;
  memset(&var, 0, sizeof(var));
  var.vt = vt;
  if (vt == VT_UI8) var.ullVal = v;
  else var.ulVal = (ULONG)v;
  return SUCCEEDED(ICodecAPI_SetValue(api, key, &var));
}

/* 枚举并激活编码器。quiet 为 1 时不再写 ENUM 与 ENCODER 行（换设备管理器重试的各轮）。
 * 返回 1 = 激活好；0 = 没有硬件编码器（已写 SKIP）或失败（已写 ERR） */
static int ActivateEncoder(Cs *c, CsEnc *e, int quiet)
{
  IMFAttributes *attrs = NULL;
  IMFActivate **acts = NULL;
  MFT_REGISTER_TYPE_INFO inType, outType;
  LUID luid = c->desc[c->chosen].AdapterLuid;
  UINT32 n = 0, i;
  HRESULT hr;
  char ctx[96];

  inType.guidMajorType = MFMediaType_Video;
  inType.guidSubtype = MFVideoFormat_NV12;
  outType.guidMajorType = MFMediaType_Video;
  outType.guidSubtype = MFVideoFormat_H264;
  hr = MFCreateAttributes(&attrs, 1);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetBlob(attrs, &MFT_ENUM_ADAPTER_LUID, (const UINT8 *)&luid, sizeof(luid));
  if (SUCCEEDED(hr)) {
    StepBegin("MFTEnum2(VIDEO_ENCODER, HARDWARE|SORTANDFILTER)");
    hr = StepEnd(MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, &inType,
                          &outType, attrs, &acts, &n));
  }
  if (attrs) IMFAttributes_Release(attrs);
  if (!quiet)
    Say("ENUM count=%u hr=0x%08lX luid=%08lX:%08lX", (unsigned)n, (unsigned long)hr, (unsigned long)luid.HighPart,
        (unsigned long)luid.LowPart);
  if (FAILED(hr)) {
    Err(CASE_ENCODE, "mft", "MFTEnum2", "S_OK", "failed", hr, NULL, NULL);
    return 0;
  }
  for (i = 0; !quiet && i < n; i++) {
    GUID clsid = GUID_NULL;
    WCHAR *name = NULL, *url = NULL;
    char nb[256], cb[64], ub[256];
    (void)IMFActivate_GetGUID(acts[i], &MFT_TRANSFORM_CLSID_Attribute, &clsid);
    (void)IMFActivate_GetAllocatedString(acts[i], &MFT_FRIENDLY_NAME_Attribute, &name, NULL);
    (void)IMFActivate_GetAllocatedString(acts[i], &MFT_ENUM_HARDWARE_URL_Attribute, &url, NULL);
    Say("ENCODER item=%u clsid=%s name=\"%s\" hardware=%d url=\"%s\"%s", (unsigned)i, GuidStr(&clsid, cb, sizeof(cb)),
        U8(name, nb, sizeof(nb)), url ? 1 : 0, U8(url, ub, sizeof(ub)), i == 0 ? " selected" : "");
    CoTaskMemFree(name);
    CoTaskMemFree(url);
  }
  if (n == 0) {
    snprintf(ctx, sizeof(ctx), "luid=%08lX:%08lX", (unsigned long)luid.HighPart, (unsigned long)luid.LowPart);
    (void)pe_skip(&g_Log, "encode", "mft", "hardware-h264-encoder", ">=1", "0", ctx);
    CoTaskMemFree(acts);
    return 0;
  }
  StepBegin("IMFActivate::ActivateObject");
  hr = StepEnd(IMFActivate_ActivateObject(acts[0], &IID_IMFTransform, (void **)&e->mft));
  for (i = 0; i < n; i++) IMFActivate_Release(acts[i]);
  CoTaskMemFree(acts);
  if (FAILED(hr)) {
    e->mft = NULL;
    Err(CASE_ENCODE, "mft", "ActivateObject", "S_OK", "failed", hr, NULL, NULL);
    return 0;
  }
  return 1;
}

/* 按指定的一种设备管理器配置编码器：异步解锁、设备管理器、CQP、输出与输入类型、开始流。
 * 返回 1 = 配好；0 = 失败，失败的一步写进 *f，本函数不写 ERR */
static int ConfigureEncoder(Cs *c, CsEnc *e, int manager, CsEncFail *f)
{
  IMFAttributes *attrs = NULL;
  IMFMediaType *type = NULL;
  UINT32 async = 0;
  HRESULT hr;
  char ctx[64];

  hr = IMFTransform_GetAttributes(e->mft, &attrs);
  if (SUCCEEDED(hr)) {
    (void)IMFAttributes_GetUINT32(attrs, &MF_TRANSFORM_ASYNC, &async);
    if (async) hr = IMFAttributes_SetUINT32(attrs, &MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
    IMFAttributes_Release(attrs);
  }
  if (FAILED(hr) || !async) return EncFail(f, "MF_TRANSFORM_ASYNC", "1", async ? "unlock-failed" : "0", hr, NULL);
  hr = IMFTransform_QueryInterface(e->mft, &IID_IMFMediaEventGenerator, (void **)&e->gen);
  if (FAILED(hr)) return EncFail(f, "IMFMediaEventGenerator", "present", "absent", hr, NULL);
  hr = SetManager(c, e, manager);
  if (FAILED(hr)) return EncFail(f, "SET_D3D_MANAGER", "S_OK", "failed", hr, MgrName[manager]);
  Say("MANAGER kind=%s", MgrName[manager]);
  /* CQP：先设码率控制模式再设 QP（QP 只在 Quality 模式下被接受）。设不上时用编码器的缺省码率控制，
   * PSNR 只记录不判。 */
  if (SUCCEEDED(IMFTransform_QueryInterface(e->mft, &IID_ICodecAPI, (void **)&e->codecapi))) {
    e->qpSet = SetCodecValue(e->codecapi, &CODECAPI_AVEncCommonRateControlMode, VT_UI4,
                             eAVEncCommonRateControlMode_Quality) &&
               SetCodecValue(e->codecapi, &CODECAPI_AVEncVideoEncodeQP, VT_UI8, CS_ENC_QP);
  }
  if (!e->qpSet)
    Say("INFO the encoder did not take CQP %u; its default rate control is used and the PSNR is recorded only",
        CS_ENC_QP);
  hr = MakeType(c, 1, &type);
  if (SUCCEEDED(hr)) {
    StepBegin("IMFTransform::SetOutputType(H264)");
    hr = StepEnd(IMFTransform_SetOutputType(e->mft, 0, type, 0));
  }
  if (type) { IMFMediaType_Release(type); type = NULL; }
  snprintf(ctx, sizeof(ctx), "%dx%d,manager=%s", c->w, c->h, MgrName[manager]);
  if (FAILED(hr)) return EncFail(f, "SetOutputType(h264)", "S_OK", "failed", hr, ctx);
  hr = MakeType(c, 0, &type);
  if (SUCCEEDED(hr)) {
    StepBegin("IMFTransform::SetInputType(NV12)");
    hr = StepEnd(IMFTransform_SetInputType(e->mft, 0, type, 0));
  }
  if (type) IMFMediaType_Release(type);
  if (FAILED(hr)) return EncFail(f, "SetInputType(nv12)", "S_OK", "failed", hr, ctx);
  hr = IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
  if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
  if (FAILED(hr)) return EncFail(f, "BEGIN_STREAMING", "S_OK", "failed", hr, ctx);
  return 1;
}

static HRESULT MakeSample(const Cs *c, unsigned i, IMFSample **out)
{
  IMFMediaBuffer *buf = NULL;
  IMFSample *s = NULL;
  BYTE *p = NULL;
  DWORD bytes = (DWORD)((size_t)c->w * c->h * 3u / 2u);
  HRESULT hr = MFCreateMemoryBuffer(bytes, &buf);
  if (SUCCEEDED(hr)) hr = IMFMediaBuffer_Lock(buf, &p, NULL, NULL);
  if (SUCCEEDED(hr)) {
    memcpy(p, c->encFrame[i], bytes);
    (void)IMFMediaBuffer_Unlock(buf);
    hr = IMFMediaBuffer_SetCurrentLength(buf, bytes);
  }
  if (SUCCEEDED(hr)) hr = MFCreateSample(&s);
  if (SUCCEEDED(hr)) hr = IMFSample_AddBuffer(s, buf);
  if (SUCCEEDED(hr)) hr = IMFSample_SetSampleTime(s, (LONGLONG)i * CS_ENC_FRAME_DURATION);
  if (SUCCEEDED(hr)) hr = IMFSample_SetSampleDuration(s, CS_ENC_FRAME_DURATION);
  if (buf) IMFMediaBuffer_Release(buf);
  if (FAILED(hr) && s) { IMFSample_Release(s); s = NULL; }
  *out = s;
  return hr;
}

static int TakeOutput(CsEnc *e, IMFSample *sample)
{
  IMFMediaBuffer *buf = NULL;
  BYTE *p = NULL;
  DWORD len = 0;
  HRESULT hr = IMFSample_ConvertToContiguousBuffer(sample, &buf);
  if (SUCCEEDED(hr)) hr = IMFMediaBuffer_Lock(buf, &p, NULL, &len);
  if (FAILED(hr)) {
    if (buf) IMFMediaBuffer_Release(buf);
    return 0;
  }
  if (e->bytes + len > e->cap) {
    size_t cap = e->cap ? e->cap : 65536u;
    uint8_t *q;
    while (cap < e->bytes + len) cap *= 2u;
    q = (uint8_t *)realloc(e->stream, cap);
    if (!q) {
      (void)IMFMediaBuffer_Unlock(buf);
      IMFMediaBuffer_Release(buf);
      return 0;
    }
    e->stream = q;
    e->cap = cap;
  }
  memcpy(e->stream + e->bytes, p, len);
  e->bytes += len;
  e->out++;
  (void)IMFMediaBuffer_Unlock(buf);
  IMFMediaBuffer_Release(buf);
  return 1;
}

/* 异步 MFT 的事件循环（照 hmftenc.c 的 EncodeLoop）。返回 1 = 正常结束。 */
static int EncodeLoop(Cs *c, CsEnc *e)
{
  unsigned sent = 0;
  int eos = 0;
  HRESULT hr;
  char got[64];

  WatchStage("the encode loop");
  for (;;) {
    IMFMediaEvent *ev = NULL;
    MediaEventType type = MEUnknown;
    HRESULT status = S_OK;
    hr = IMFMediaEventGenerator_GetEvent(e->gen, 0, &ev);
    if (SUCCEEDED(hr)) {
      hr = IMFMediaEvent_GetType(ev, &type);
      if (SUCCEEDED(hr)) hr = IMFMediaEvent_GetStatus(ev, &status);
      IMFMediaEvent_Release(ev);
    }
    if (FAILED(hr)) {
      Err(CASE_ENCODE, "mft", "GetEvent", "S_OK", "failed", hr, NULL, "in=%u,out=%u", sent, e->out);
      return 0;
    }
    if (type == METransformNeedInput) {
      if (sent < c->encN) {
        IMFSample *s = NULL;
        hr = MakeSample(c, sent, &s);
        if (SUCCEEDED(hr)) hr = IMFTransform_ProcessInput(e->mft, 0, s, 0);
        if (s) IMFSample_Release(s);
        if (FAILED(hr)) {
          Err(CASE_ENCODE, "mft", "ProcessInput", "S_OK", "failed", hr, NULL, "frame=%u", sent);
          return 0;
        }
        sent++;
      } else if (!eos) {
        hr = IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(e->mft, MFT_MESSAGE_COMMAND_DRAIN, 0);
        if (FAILED(hr)) {
          Err(CASE_ENCODE, "mft", "DRAIN", "S_OK", "failed", hr, NULL, NULL);
          return 0;
        }
        eos = 1;
      }
    } else if (type == METransformHaveOutput) {
      MFT_OUTPUT_DATA_BUFFER out;
      DWORD flags = 0;
      memset(&out, 0, sizeof(out));
      hr = IMFTransform_ProcessOutput(e->mft, 0, 1, &out, &flags);
      if (out.pEvents) IMFCollection_Release(out.pEvents);
      if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
        IMFMediaType *t = NULL;
        if (out.pSample) IMFSample_Release(out.pSample);
        hr = IMFTransform_GetOutputAvailableType(e->mft, 0, 0, &t);
        if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(e->mft, 0, t, 0);
        if (t) IMFMediaType_Release(t);
        if (FAILED(hr)) {
          Err(CASE_ENCODE, "mft", "SetOutputType(after STREAM_CHANGE)", "S_OK", "failed", hr, NULL, NULL);
          return 0;
        }
        continue;
      }
      if (FAILED(hr) || !out.pSample) {
        if (out.pSample) IMFSample_Release(out.pSample);
        Err(CASE_ENCODE, "mft", "ProcessOutput", "sample", "none", hr, NULL, "out=%u", e->out);
        return 0;
      }
      if (!TakeOutput(e, out.pSample)) {
        IMFSample_Release(out.pSample);
        Err(CASE_ENCODE, "mft", "output-sample", "readable", "failed", E_FAIL, NULL, "out=%u", e->out);
        return 0;
      }
      IMFSample_Release(out.pSample);
    } else if (type == METransformDrainComplete) {
      return 1;
    } else {
      snprintf(got, sizeof(got), "event=%lu", (unsigned long)type);
      Err(CASE_ENCODE, "mft", "event", "NeedInput|HaveOutput|DrainComplete", got, status, NULL, "in=%u,out=%u", sent,
          e->out);
      return 0;
    }
  }
}

/* 解出码流，逐帧核标记计数与 PSNR */
static void Decode(Cs *c, const CsEnc *e)
{
  VPMF_DEC dec;
  VPMF_SEGMENT seg;
  const char *why = NULL;
  int noDecoder = 0;
  unsigned f, bad = 0;
  double minY = 99.0, minU = 99.0, minV = 99.0, floorDb = VPC_PSNR_FLOOR_QP30;
  size_t luma = (size_t)c->w * c->h, quarter = luma / 4u, i;
  uint8_t *planes = NULL;
  HRESULT hr;
  char w[32], g[64];

  WatchStage("decode");
  memset(&seg, 0, sizeof(seg));
  hr = VpmfOpen(&dec, 0, NULL, NULL, &why, &noDecoder);
  if (SUCCEEDED(hr)) hr = VpmfDecode(&dec, e->stream, e->bytes, (uint32_t)c->w, (uint32_t)c->h, &seg, &why);
  VpmfClose(&dec);
  if (FAILED(hr) && noDecoder) {
    (void)pe_skip(&g_Log, "decode", "mf", "h264-decoder", "present", "absent", why);
    Test(CASE_DECODE, "SKIP", c->chosen, "decoder=absent");
    return;
  }
  if (FAILED(hr) || seg.Count != c->encN) {
    snprintf(w, sizeof(w), "%u", c->encN);
    snprintf(g, sizeof(g), "%u", (unsigned)seg.Count);
    Err(CASE_DECODE, "h264", "frames", w, g, hr, NULL, "why=%s", why ? why : "-");
    Test(CASE_DECODE, "FAIL", c->chosen, "frames=%u/%u", (unsigned)seg.Count, c->encN);
    VpmfFreeSegment(&seg);
    return;
  }
  planes = (uint8_t *)malloc(quarter * 4u);
  for (f = 0; f < seg.Count; f++) {
    cmk_read r;
    if (!cmk_decode(seg.Frame[f].Luma, (size_t)c->w, c->w, c->h, &r) || r.count != c->encCount[f]) {
      bad++;
      snprintf(w, sizeof(w), "%u", c->encCount[f]);
      if (r.ok) snprintf(g, sizeof(g), "%u", r.count);
      else snprintf(g, sizeof(g), "absent");
      Err(CASE_DECODE, "h264-frame", "castmark.count", w, g, 0, NULL, "frame=%u", f);
    }
    if (planes) {
      const uint8_t *src = c->encFrame[f];
      uint8_t *refU = planes, *refV = planes + quarter, *gotU = planes + 2u * quarter, *gotV = planes + 3u * quarter;
      for (i = 0; i < quarter; i++) {
        refU[i] = src[luma + 2u * i];
        refV[i] = src[luma + 2u * i + 1u];
        gotU[i] = seg.Frame[f].Chroma[2u * i];
        gotV[i] = seg.Frame[f].Chroma[2u * i + 1u];
      }
      minY = min(minY, VpcPsnr(src, (size_t)c->w, seg.Frame[f].Luma, (size_t)c->w, (uint32_t)c->w, (uint32_t)c->h));
      minU = min(minU, VpcPsnr(refU, (size_t)c->w / 2u, gotU, (size_t)c->w / 2u, (uint32_t)c->w / 2u, (uint32_t)c->h / 2u));
      minV = min(minV, VpcPsnr(refV, (size_t)c->w / 2u, gotV, (size_t)c->w / 2u, (uint32_t)c->w / 2u, (uint32_t)c->h / 2u));
    }
  }
  free(planes);
  VpmfFreeSegment(&seg);
  Say("VERIFY frames=%u marks_bad=%u psnr_min=%.2f/%.2f/%.2f floor=%.2f qp=%s", c->encN, bad, minY, minU, minV, floorDb,
      e->qpSet ? "26" : "default");
  if (minY < floorDb || minU < floorDb || minV < floorDb) {
    if (IsOurs(c) && e->qpSet) {
      snprintf(w, sizeof(w), ">=%.2f", floorDb);
      snprintf(g, sizeof(g), "%.2f/%.2f/%.2f", minY, minU, minV);
      Err(CASE_DECODE, "h264", "psnr-min", w, g, 0, "VPC_PSNR_FLOOR_QP30(vencprobe_core.h)", "qp=%u", CS_ENC_QP);
      bad++;
    } else {
      Say("INFO psnr below floor %.2f/%.2f/%.2f < %.2f; the floor applies to this driver's adapter at CQP only", minY,
          minU, minV, floorDb);
    }
  }
  Test(CASE_DECODE, bad ? "FAIL" : "PASS", c->chosen, "frames=%u marks_bad=%u psnr_min_y=%.2f", c->encN, bad, minY);
}

static void RunEncode(Cs *c, const CsArgs *a)
{
  CsEnc e;
  int m;
  memset(&e, 0, sizeof(e));
  WatchStage("encode setup");
  if (c->encN == 0) {
    (void)pe_skip(&g_Log, "encode", "frames", "kept", ">=1", "0", NULL);
    Test(CASE_ENCODE, "SKIP", c->chosen, "frames=0");
    Test(CASE_DECODE, "SKIP", c->chosen, "encode=skipped");
    return;
  }
  /* 设备管理器按 a->manager 起依次试 d3d12、d3d11、none：每一种都重新激活编码器、从头配置，
   * 因为有的编码器接受了某种设备管理器，却在随后设类型时才拒绝。最后一种也失败才记 ERR。 */
  for (m = a->manager; m <= MGR_NONE; m++) {
    CsEncFail f;
    memset(&f, 0, sizeof(f));
    if (!ActivateEncoder(c, &e, m != a->manager)) {
      int skipped = g_CaseErr[CASE_ENCODE] == 0;
      Test(CASE_ENCODE, skipped ? "SKIP" : "FAIL", c->chosen, "encoder=%s", skipped ? "none" : "failed");
      Test(CASE_DECODE, "SKIP", c->chosen, "encode=%s", skipped ? "skipped" : "failed");
      EncRelease(&e);
      return;
    }
    if (ConfigureEncoder(c, &e, m, &f)) break;
    if (m < MGR_NONE) {
      char rc[64];
      Say("INFO the encoder failed at %s with the %s device manager (%s); the next kind is tried", f.field, MgrName[m],
          Hr(rc, sizeof(rc), f.hr));
      EncRelease(&e);
      continue;
    }
    Err(CASE_ENCODE, "mft", f.field, f.want, f.got, f.hr, NULL, f.ctx[0] ? "%s" : NULL, f.ctx);
    Test(CASE_ENCODE, "FAIL", c->chosen, "frames_in=%u frames_out=0 step=%s", c->encN, f.field);
    Test(CASE_DECODE, "SKIP", c->chosen, "encode=failed");
    EncRelease(&e);
    return;
  }
  if (!EncodeLoop(c, &e) || e.out != c->encN) {
    if (e.out != c->encN && g_CaseErr[CASE_ENCODE] == 0) {
      char w[16], g[16];
      snprintf(w, sizeof(w), "%u", c->encN);
      snprintf(g, sizeof(g), "%u", e.out);
      Err(CASE_ENCODE, "mft", "frames-out", w, g, 0, NULL, NULL);
    }
    Test(CASE_ENCODE, "FAIL", c->chosen, "frames_in=%u frames_out=%u", c->encN, e.out);
    Test(CASE_DECODE, "SKIP", c->chosen, "encode=failed");
    EncRelease(&e);
    return;
  }
  Test(CASE_ENCODE, "PASS", c->chosen, "frames=%u bytes=%llu", e.out, (unsigned long long)e.bytes);
  Decode(c, &e);
  EncRelease(&e);
}

/* ---- 释放与命令行 ---------------------------------------------------------------------------------------------------- */

#define REL(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)

static void CsRelease(Cs *c)
{
  int i;
  for (i = 0; i < CS_SOURCES; i++) {
    REL(c->vpIn[i], ID3D11VideoProcessorInputView);
    REL(c->srv[i], ID3D11ShaderResourceView);
    REL(c->srcOpen[i], ID3D11Texture2D);
    REL(c->src[i], ID3D11Texture2D);
  }
  REL(c->vpOutView, ID3D11VideoProcessorOutputView);
  REL(c->vpOut, ID3D11Texture2D);
  REL(c->vpStaging, ID3D11Texture2D);
  REL(c->vp, ID3D11VideoProcessor);
  REL(c->venum, ID3D11VideoProcessorEnumerator);
  REL(c->vctx, ID3D11VideoContext);
  REL(c->vdev, ID3D11VideoDevice);
  REL(c->srtvY, ID3D11RenderTargetView);
  REL(c->srtvUV, ID3D11RenderTargetView);
  REL(c->sharedNv12, ID3D11Texture2D);
  REL(c->rtvY, ID3D11RenderTargetView);
  REL(c->rtvUV, ID3D11RenderTargetView);
  REL(c->nv12, ID3D11Texture2D);
  REL(c->staging, ID3D11Texture2D);
  REL(c->vs, ID3D11VertexShader);
  REL(c->gs, ID3D11GeometryShader);
  REL(c->psY, ID3D11PixelShader);
  REL(c->psUV, ID3D11PixelShader);
  REL(c->cb, ID3D11Buffer);
  REL(c->rs, ID3D11RasterizerState);
  REL(c->query, ID3D11Query);
  REL(c->ctx, ID3D11DeviceContext);
  REL(c->dev, ID3D11Device);
  REL(c->pstaging, ID3D11Texture2D);
  REL(c->pquery, ID3D11Query);
  REL(c->pctx, ID3D11DeviceContext);
  REL(c->pdev, ID3D11Device);
  for (i = 0; i < (int)c->adapterCount; i++) REL(c->adapters[i], IDXGIAdapter1);
  REL(c->factory, IDXGIFactory1);
  for (i = 0; i < (int)c->encN; i++) free(c->encFrame[i]);
  free(c->scratch);
}

static int Usage(const char *why)
{
  Say("castsim: usage error (%s)", why);
  Say("usage: castsim.exe [-seconds <2..600>] [-width <w> -height <h>] [-adapter <DXGI index>] [-encode-frames <0..%u>] "
      "[-manager d3d12|d3d11|none] [-nochild] [-noencode]",
      (unsigned)CS_ENC_MAX);
  return 2;
}

static int ParseU(const WCHAR *s, uint32_t lo, uint32_t hi, uint32_t *out)
{
  WCHAR *end = NULL;
  unsigned long v;
  if (!s) return 0;
  v = wcstoul(s, &end, 0);
  if (!end || *end || v < lo || v > hi) return 0;
  *out = (uint32_t)v;
  return 1;
}

static int ParseArgs(int argc, WCHAR **argv, CsArgs *a)
{
  int i;
  uint32_t v;
  memset(a, 0, sizeof(*a));
  a->seconds = 10;
  a->adapter = -1;
  a->encodeFrames = 24;
  a->manager = MGR_D3D12;
  for (i = 1; i < argc; i++) {
    const WCHAR *o = argv[i], *n = (i + 1 < argc) ? argv[i + 1] : NULL;
    if (!wcscmp(o, L"-seconds")) {
      if (!ParseU(n, 2, 600, &a->seconds)) return Usage("-seconds takes 2..600");
      i++;
    } else if (!wcscmp(o, L"-width") || !wcscmp(o, L"-height")) {
      if (!ParseU(n, 1, CSC_MAX_DIM, &v)) return Usage("-width and -height take 1..8192");
      if (o[1] == L'w') a->width = (int)v;
      else a->height = (int)v;
      i++;
    } else if (!wcscmp(o, L"-adapter")) {
      if (!ParseU(n, 0, ADPICK_MAX_ADAPTERS - 1, &v)) return Usage("-adapter takes a DXGI index 0..15");
      a->adapter = (int)v;
      i++;
    } else if (!wcscmp(o, L"-encode-frames")) {
      if (!ParseU(n, 0, CS_ENC_MAX, &a->encodeFrames)) return Usage("-encode-frames takes 0..64");
      i++;
    } else if (!wcscmp(o, L"-manager")) {
      if (n && !wcscmp(n, L"d3d12")) a->manager = MGR_D3D12;
      else if (n && !wcscmp(n, L"d3d11")) a->manager = MGR_D3D11;
      else if (n && !wcscmp(n, L"none")) a->manager = MGR_NONE;
      else return Usage("-manager takes d3d12, d3d11 or none");
      i++;
    } else if (!wcscmp(o, L"-nochild")) {
      a->noChild = 1;
    } else if (!wcscmp(o, L"-noencode")) {
      a->noEncode = 1;
    } else if (!wcscmp(o, L"-child")) {
      a->child = 1;
    } else if (!wcscmp(o, L"-nv12") || !wcscmp(o, L"-bgra")) {
      if (!n) return Usage("-nv12 and -bgra take a handle");
      if (o[1] == L'n') a->nv12Handle = _wcstoui64(n, NULL, 16);
      else a->bgraHandle = _wcstoui64(n, NULL, 16);
      i++;
    } else if (!wcscmp(o, L"-count")) {
      if (!ParseU(n, 0, CMK_COUNT_MASK, &a->childCount)) return Usage("-count takes 0..4095");
      i++;
    } else if (!wcscmp(o, L"-luid")) {
      unsigned long hi = 0, lo = 0;
      if (!n || swscanf(n, L"%lx:%lx", &hi, &lo) != 2) return Usage("-luid takes <high>:<low> in hex");
      a->luidHigh = (uint32_t)hi;
      a->luidLow = (uint32_t)lo;
      i++;
    } else {
      return Usage("unknown option");
    }
  }
  if ((a->width != 0) != (a->height != 0)) return Usage("-width and -height go together");
  a->sizeGiven = a->width != 0;
  return 0;
}

int wmain(int argc, WCHAR **argv)
{
  CsArgs a;
  Cs c;
  int rc, exitCode;
  HRESULT hrCo, hrMf = E_FAIL;

  pe_init(&g_Log, "castsim", SinkSay, NULL);
  rc = ParseArgs(argc, argv, &a);
  if (rc) {
    Say(PROBE_RESULT_FMT " reason=usage", 0u, 0u, 1u, 2);
    return 2;
  }
  if (a.child) return ChildMain(&a);

  memset(&c, 0, sizeof(c));
  c.chosen = -1;
  c.encMax = a.noEncode ? 0u : a.encodeFrames;
  hrCo = CoInitializeEx(NULL, COINIT_MULTITHREADED);
  WatchStart();
  Say("CASTSIM seconds=%u encode_frames=%u manager=%s child=%d pid=%lu", (unsigned)a.seconds, c.encMax,
      MgrName[a.manager], !a.noChild, (unsigned long)GetCurrentProcessId());
  if (!SelectAdapter(&c, &a)) {
    pe_errsum(&g_Log);
    Say(PROBE_RESULT_FMT " reason=no-adapter", 0u, 0u, 1u, 2);
    CsRelease(&c);
    if (SUCCEEDED(hrCo)) CoUninitialize();
    return 2;
  }
  PickSize(&c, &a);
  Say("SIZE w=%d h=%d from=%s", c.w, c.h, c.sizeFrom);
  (void)ReplayVpCaps(&c);
  if (SetupPipeline(&c)) {
    c.vpUsable = SetupVp(&c);
    RunLoop(&c, &a);
    JudgeLoop(&c);
    if (!c.vpUsable) Test(CASE_VPBLT, g_CaseErr[CASE_VPBLT] ? "FAIL" : "SKIP", c.chosen, "vp=unusable");
    else Test(CASE_VPBLT, (g_St.vpOk > 0 && g_St.vpBad == 0) ? "PASS" : "FAIL", c.chosen, "blt=%u ok=%u bad=%u",
              g_St.vpBlt, g_St.vpOk, g_St.vpBad);
    if (a.noChild) {
      Test(CASE_CHILD, "SKIP", c.chosen, "-nochild");
      Test(CASE_BARRIER, "SKIP", c.chosen, "-nochild");
    } else {
      RunChild(&c);
    }
    CheckOwnLog(&c);
    if (a.noEncode) {
      Test(CASE_ENCODE, "SKIP", c.chosen, "-noencode");
      Test(CASE_DECODE, "SKIP", c.chosen, "-noencode");
    } else {
      hrMf = MFStartup(MF_VERSION, MFSTARTUP_FULL);
      if (FAILED(hrMf)) {
        Err(CASE_ENCODE, "mf", "MFStartup", "S_OK", "failed", hrMf, NULL, NULL);
        Test(CASE_ENCODE, "FAIL", c.chosen, "mf=failed");
        Test(CASE_DECODE, "SKIP", c.chosen, "encode=failed");
      } else {
        RunEncode(&c, &a);
      }
    }
  }
  WatchStage("cleanup");
  CsRelease(&c);
  if (SUCCEEDED(hrMf)) MFShutdown();
  if (g_WatchDone) SetEvent(g_WatchDone);
  pe_errsum(&g_Log);
  exitCode = g_Fail ? 1 : 0;
  Say(PROBE_RESULT_FMT, g_Pass, g_Fail, g_Skip, exitCode);
  if (SUCCEEDED(hrCo)) CoUninitialize();
  return exitCode;
}
