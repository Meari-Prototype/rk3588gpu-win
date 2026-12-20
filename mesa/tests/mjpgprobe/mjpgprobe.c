/*
 * gpu-win/mesa/tests/mjpgprobe/mjpgprobe.c：硬件 MJPEG 解码 MFT 的探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 用途：装本驱动的 MJPEG 解码 MFT（直接载入 DLL 或经系统枚举激活），按异步事件模型送入内置的 JPEG 图，
 * 取回输出样本并与 WIC 在 CPU 上解出的结果比 PSNR，判这个 MFT 能否在选定的适配器上解码。用法、输出行、
 * 电脑上的读数与开发板判据见 docs/video/encode/mjpeg-mft/testing.md；MFT 的类型规则见同目录 reference.md
 * 的"类型与属性"一节。
 *
 * 子命令（程序输出全部是英文：经 ssh 传回的中文会成为乱码）：
 *   list [-activate]
 *     不写注册表，电脑与开发板都可运行。类别是 MFT_CATEGORY_VIDEO_DECODER。MFTEnumEx 以输入 {视频, MJPG}
 *     依次用两组标志（硬件 0x4，加排序 0x44）；再用 DXGI 列出全部适配器，对每个适配器以 MFTEnum2 带
 *     MFT_ENUM_ADAPTER_LUID 运行五组：同样的两组，另加两个方向都不给类型、只给输出 NV12、输入 MJPG 加
 *     MFT_ENUM_FLAG_ALL 三组（分组见 PrbEnumCases）。每项一行（友好名、CLSID、厂商号、merit、
 *     MF_TRANSFORM_FLAGS_Attribute 等），每次枚举之后一行 SUMMARY（带 filter=），末行写结果。
 *     -activate 对每个结果调用 ActivateObject，写一行 activate hr=，最后 ShutdownObject。不设
 *     MF_TRANSFORM_ASYNC_UNLOCK，也不调用其它 IMFTransform 方法，因此不会开始解码。
 *   (-dll <MFT 的 DLL 全路径> | -enum) [-manager d3d11|none] [-adapter <DXGI 序号>]
 *               [-out nv12|yuy2] [-image <名>|all] [-frames <n>] [-sizechange]
 *     -dll 用 LoadLibraryW 与 DllGetClassObject 取类工厂，不经 COM 注册，用于电脑上的自测；-enum 在选定
 *     的适配器上以 MFTEnum2（0x44，输入 {视频, MJPG}）枚举，按本 MFT 的 CLSID 找一项再 ActivateObject，
 *     用于开发板判据（前提是驱动包已注册该 MFT）。
 *     -manager d3d11 在选定的适配器上建带 D3D11_CREATE_DEVICE_VIDEO_SUPPORT 的设备，打开多线程保护，建
 *     DXGI 设备管理器并用 ResetDevice 装入该设备，再以 MFT_MESSAGE_SET_D3D_MANAGER 交给 MFT；
 *     -manager none 不建设备、不交设备管理器。
 *     驱动次序：解锁异步、交设备管理器、设输入类型（尺寸取图的 SOF）、按可用类型选 -out 的那一项设输出
 *     类型、BEGIN_STREAMING、START_OF_STREAM，然后按事件送样本、取样本；输入尺寸或输出子类型变化时重设
 *     类型并打印一行 FORMATCHANGE。整个循环 30 秒上限，超时写 FAIL 行并写出送入与取出的帧数。
 *     核对：输出是 D3D11 纹理时拷贝到暂存纹理读回，是系统内存时直接读；与 WIC 解出的结果比 PSNR，亮度
 *     与色度都不低于 40 dB 判通过（灰度图另要求色度全为 0x80）。拒绝图期望不产生输出、后续的正常图正常
 *     产生输出。
 *   -sourcereader [-manager d3d11|none] [-frames <n>] [-expect-ours]
 *     在 %TEMP% 下写一个 MJPEG 的 AVI（RIFF AVI，hdrl 里一个 vids 流，strh 的处理器与 strf 的
 *     BITMAPINFOHEADER.biCompression 都是 MJPG，movi 里 n 个 00dc 块都是 jpeg-ticket267，带 idx1；缺省
 *     30 帧、30 帧每秒），经 MFCreateSourceReaderFromURL 打开、第一个视频流的输出类型设 NV12、同步读完全部
 *     帧，读完删除该文件。读帧之前打印源的原生类型（INPUTTYPE 一行）；用 IMFSourceReaderEx 的
 *     GetTransformForStream 取第 0 个变换、读它的 MFT_ENUM_HARDWARE_URL_Attribute，打印 SOURCEREADER
 *     decoder= 一行（没有 URL 属性时写 software）。判据：帧数等于写入的帧数，第一帧与 WIC 比 PSNR
 *     （-expect-ours 时解码器必须是本 MFT 的友好名）。
 *   -camera (-list | [-frames <n>] [-expect-ours])
 *     -list 用 MFEnumDeviceSources 枚举视频采集设备，每个设备一行 CAMERA device=，写它的原生类型里有没有
 *     MFVideoFormat_MJPG 与类型数；没有设备时一行 CAMERA none。不给 -list 时取第一个有 MJPG 原生类型的
 *     设备，原生类型设成尺寸最大的 MJPG 一项，输出类型 NV12，读 n 帧（缺省 120），打印 CAMERA decoder=
 *     一行。摄像头画面只读进内存，不显示。
 *     两种模式都在 -manager d3d11 时把设备管理器经 MF_SOURCE_READER_D3D_MANAGER 交给 Source Reader。
 *
 * 每项一行 TEST <名>: PASS|FAIL|SKIP (<原因>)；末行 mjpgprobe: PASS (tests=<n> fail=0 skip=<k>) 或
 * mjpgprobe: FAIL (<第一处原因>)，退出码 0 或 1。别家显卡上（本驱动适配器以外）类型被拒、等不到事件或
 * PSNR 偏低时记 SKIP：判据只在本驱动的适配器上判。
 *
 * 本程序不开窗口、不绘制任何内容、不写注册表。内置图与 JPEG 头解析取 vdecprobe 的纯逻辑头
 * （vdecprobe_jpeg.h，定义 VDECPROBE_JPEG_PURE 与 VDECPROBE_JPEG_WIC：前者只要解析，后者另要 WIC 在 CPU
 * 上解出的平面参照）；一帧输出的 PSNR 判定照它的 VpjJudgeNv12 写一份，因为那一份在它的设备段里。适配器
 * 选择用 tests/common/adapterpick.h；MFT 的 CLSID、友好名与输入输出类型取 mft/mjpgdec/mjpgreg.h，与注册值
 * 同一份表。
 */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
/* AVI 的块结构与头常量（-sourcereader 写测试用的 AVI）：MainAVIHeader、AVIStreamHeader、AVIINDEXENTRY、
 * AVIF_HASINDEX、AVIIF_KEYFRAME。 */
#include <vfw.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
/* Source Reader 的接口与属性（-sourcereader、-camera）；MFCreateSourceReaderFromURL 一类的入口不链
 * mfreadwrite.lib，运行时按名字取（构建脚本给的导入库不含它）。 */
#include <mfreadwrite.h>
#include <mfobjects.h>
#include <mferror.h>
#include <dxgi1_2.h>
#include <d3d11.h>
#include <d3d10.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
/* d3dkmthk.h 要 NTSTATUS，windows.h 不提供；本程序只用它查适配器类型位（与 hmftenc 同一做法）。 */
typedef LONG NTSTATUS;
#include <d3dkmthk.h>

/* 纯逻辑段：内置图、JPEG 头解析与 PSNR 的算术；另要 WIC 的平面参照。 */
#define VDECPROBE_JPEG_PURE
#define VDECPROBE_JPEG_WIC
#include "../vdecprobe/vdecprobe_jpeg.h"
#include "../common/adapterpick.h"
/* MFT 的 CLSID、友好名与两种类型：与 mjpgtool inf 生成注册片段时用的同一份表。 */
#include "../../../mft/mjpgdec/mjpgreg.h"

/* 看门狗与单次等事件的上限（毫秒）。看门狗覆盖整个解码循环（判据要求 30 秒）；单次等事件的上限更短，
 * 好让失败的行写出是哪一步没来。 */
#define PRB_LOOP_MS 30000u
#define PRB_EVENT_MS 5000u

/* 帧率：样本时间与时长按 30 帧每秒，单位 100 ns。 */
#define PRB_FPS 30u
#define PRB_FRAME_DURATION 333333

/* 工作项的结论：PASS、FAIL、SKIP。 */
#define PRB_PASS 1
#define PRB_FAIL 0
#define PRB_SKIP 2
/* 带 -tolerate-loss 时这一帧按丢帧处理（已经计过账），后面接着送下一帧。 */
#define PRB_TAKE_DROP 3

/* ---- 输出 ---------------------------------------------------------------------------------------------- */

/* 第一处失败的原因与末行；每项一行 TEST，末行按有无失败选一种。 */
static char g_Why[600];
static char g_FirstFail[600];
static int g_Tests;
static int g_Fails;
static int g_Skips;

/* 记下第一处失败原因。返回 0，调用处直接 return。已有原因时不覆盖。 */
static int Why(const char *fmt, ...)
{
  va_list ap;

  if (g_Why[0]) return 0;
  va_start(ap, fmt);
  vsnprintf(g_Why, sizeof(g_Why), fmt, ap);
  va_end(ap);
  return 0;
}

/* 一项的结论：一行 TEST <名>: PASS|FAIL|SKIP (<原因>)。失败时记下第一处原因（名字与原因）。 */
static void TestItem(const char *name, int result, const char *reason)
{
  const char *word = (result == PRB_PASS) ? "PASS" : ((result == PRB_SKIP) ? "SKIP" : "FAIL");

  g_Tests++;
  if (result == PRB_PASS) {
    printf("TEST %s: PASS\n", name);
    return;
  }
  printf("TEST %s: %s (%s)\n", name, word, (reason != NULL && reason[0] != '\0') ? reason : "no reason given");
  if (result == PRB_SKIP) {
    g_Skips++;
    return;
  }
  g_Fails++;
  if (!g_FirstFail[0])
    snprintf(g_FirstFail, sizeof(g_FirstFail), "%s: %s", name,
             (reason != NULL && reason[0] != '\0') ? reason : "no reason given");
}

/* 命令行错误：直接写末行，退出码非 0。 */
static int UsageFail(const char *fmt, ...)
{
  char buf[400];
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  printf("mjpgprobe: FAIL (%s)\n", buf);
  return 2;
}

/* 宽字符串转成 UTF-8 写进 buf 并返回 buf；s 为 NULL 时写 "-"，转换失败时写 "?"。 */
static const char *U8(const WCHAR *s, char *buf, size_t cb)
{
  if (!s) snprintf(buf, cb, "-");
  else if (!WideCharToMultiByte(CP_UTF8, 0, s, -1, buf, (int)cb, NULL, NULL)) snprintf(buf, cb, "?");
  return buf;
}

static const char *GuidStr(const GUID *g, char *buf, size_t cb)
{
  WCHAR w[40];

  return U8(StringFromGUID2(g, w, ARRAYSIZE(w)) ? w : L"?", buf, cb);
}

/* 输出子类型名（FORMATCHANGE、INFO 与 TEST 行用）。 */
static const char *SubtypeName(const GUID *subtype)
{
  if (IsEqualGUID(subtype, &MFVideoFormat_NV12)) return "NV12";
  if (IsEqualGUID(subtype, &MFVideoFormat_YUY2)) return "YUY2";
  return "?";
}

/* ---- 看门狗 -------------------------------------------------------------------------------------------- */

/* 看门狗的当前阶段与期限。IMFMediaEventGenerator::GetEvent 一类的调用没有超时参数，MFT 或驱动停止响应
 * 时主线程可能一直等待；看门狗按阶段限时，超时写 FAIL 末行并结束进程（与 hmftenc 同一做法）。 */
static SRWLOCK g_WatchLock = SRWLOCK_INIT;
static char g_WatchStage[160] = "setup";
static LONG64 g_WatchDeadline;
static volatile LONG g_FramesIn;
static volatile LONG g_FramesOut;
/* 已收到、还没有应答的 METransformNeedInput 个数。异步 MFT 的 ProcessInput 只对应那个计数，不要求送帧之
 * 前当场看到事件，所以取输出时到达的 NeedInput 先记下、留给下一帧。 */
static volatile LONG g_NeedPending;
static HANDLE g_WatchDone;
static HANDLE g_WatchChanged;

/* 换阶段：阶段名整串复制进 g_WatchStage（调用处的缓冲可以随后复用），期限从现在起算。 */
static void WatchStage(const char *stage, unsigned ms)
{
  AcquireSRWLockExclusive(&g_WatchLock);
  snprintf(g_WatchStage, sizeof(g_WatchStage), "%s", stage);
  g_WatchDeadline = (LONG64)(GetTickCount64() + ms);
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
      printf("mjpgprobe: FAIL (%s did not finish within the time limit: frames_in=%ld frames_out=%ld)\n", stage,
             (long)g_FramesIn, (long)g_FramesOut);
      (void)fflush(stdout);
      TerminateProcess(GetCurrentProcess(), 1);
    }
    if (WaitForMultipleObjects(2, h, FALSE, (DWORD)(deadline - now)) == WAIT_OBJECT_0) return 0;
  }
}

static void WatchStart(void)
{
  HANDLE t = NULL;

  WatchStage("setup", PRB_LOOP_MS);
  g_WatchDone = CreateEventW(NULL, TRUE, FALSE, NULL);
  g_WatchChanged = CreateEventW(NULL, FALSE, FALSE, NULL);
  if (g_WatchDone && g_WatchChanged) t = CreateThread(NULL, 0, WatchdogThread, NULL, 0, NULL);
  if (t) CloseHandle(t);
  else printf("INFO the watchdog could not be started (error %lu); the run has no time limit\n",
              (unsigned long)GetLastError());
}

/* 带 -tolerate-loss 时看门狗按进度计时：每送出或取回一帧就把当前工作项的期限从这一刻起重新算。
 * 原因：重启 GPU 设备那一轮要等重启落在解码中途、再等设备回来并取回 PRB_TDR_AFTER_FRAMES 帧，按开发板实测
 * 每帧约 0.33～0.45 秒的速度超过"整项 30 秒"的上限；不带这个选项时保持按项限时，判据依赖它。 */
static int g_TdrTolerate;
static char g_TdrStage[160] = "setup";

static void WatchProgress(void)
{
  if (!g_TdrTolerate) return;
  WatchStage(g_TdrStage, PRB_LOOP_MS);
}

/* ---- 命令行 -------------------------------------------------------------------------------------------- */

enum { PRB_MGR_D3D11 = 0, PRB_MGR_NONE = 1 };

/* 一次命令行。dllPath 指向 argv；imageName 指向下面的静态缓冲。 */
typedef struct {
  int listMode;
  int activate;
  int sourceReader;       /* -sourcereader */
  int camera;             /* -camera */
  int cameraList;         /* -camera -list */
  int expectOurs;         /* -expect-ours */
  int tolerateLoss;       /* -tolerate-loss */
  int selfTest;           /* -selftest */
  const WCHAR *dllPath;   /* -dll；其余模式为 NULL */
  int useEnum;
  int manager;            /* PRB_MGR_* */
  int adapter;            /* -adapter；-1 = 自动选择 */
  int outYuy2;            /* -out yuy2 */
  int outGiven;           /* 命令行给了 -out */
  int sizeChange;         /* -sizechange */
  uint32_t frames;        /* -frames；0 = 每张图送一次（-sourcereader 30 帧、-camera 120 帧） */
  const char *imageName;  /* -image 的取值；"all" 或一张图的名字 */
  int imageGiven;         /* 命令行给了 -image */
} PrbArgs;

/* -image 的名字：宽字符转成的窄字符串，在进程内一直有效。 */
static char g_ImageName[128];

/* 解析无符号十进制数，范围 [min, max] 的闭区间。 */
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
static int ParseArgs(int argc, WCHAR **argv, PrbArgs *a)
{
  char vb[256];
  int i;

  memset(a, 0, sizeof(*a));
  a->manager = PRB_MGR_D3D11;
  a->adapter = -1;
  a->imageName = "jpeg-testorig";
  if (argc < 2) return 2;
  if (wcscmp(argv[1], L"-selftest") == 0) {
    if (argc > 2)
      return UsageFail("-selftest runs the pure functions only and builds no device; give no other option (%s)",
                       U8(argv[2], vb, sizeof(vb)));
    a->selfTest = 1;
    return 0;
  }
  if (wcscmp(argv[1], L"list") == 0) {
    a->listMode = 1;
    for (i = 2; i < argc; i++) {
      if (wcscmp(argv[i], L"-activate") == 0) a->activate = 1;
      else return UsageFail("option '%s' is not recognized for list", U8(argv[i], vb, sizeof(vb)));
    }
    return 0;
  }
  for (i = 1; i < argc; i++) {
    const WCHAR *opt = argv[i];
    const WCHAR *val = (i + 1 < argc) ? argv[i + 1] : NULL;
    uint32_t v;

    if (wcscmp(opt, L"-enum") == 0) {
      a->useEnum = 1;
      continue;
    }
    if (wcscmp(opt, L"-sizechange") == 0) {
      a->sizeChange = 1;
      continue;
    }
    if (wcscmp(opt, L"-sourcereader") == 0) {
      a->sourceReader = 1;
      continue;
    }
    if (wcscmp(opt, L"-camera") == 0) {
      a->camera = 1;
      continue;
    }
    if (wcscmp(opt, L"-list") == 0) {
      a->cameraList = 1;
      continue;
    }
    if (wcscmp(opt, L"-expect-ours") == 0) {
      a->expectOurs = 1;
      continue;
    }
    if (wcscmp(opt, L"-tolerate-loss") == 0) {
      a->tolerateLoss = 1;
      continue;
    }
    if (wcscmp(opt, L"-help") == 0) return 2;
    if (!val) return UsageFail("option '%s' is not recognized or has no value", U8(opt, vb, sizeof(vb)));
    i++;
    (void)U8(val, vb, sizeof(vb));
    if (wcscmp(opt, L"-dll") == 0) {
      a->dllPath = val;
    } else if (wcscmp(opt, L"-manager") == 0) {
      if (wcscmp(val, L"d3d11") == 0) a->manager = PRB_MGR_D3D11;
      else if (wcscmp(val, L"none") == 0) a->manager = PRB_MGR_NONE;
      else return UsageFail("-manager '%s' is neither d3d11 nor none", vb);
    } else if (wcscmp(opt, L"-adapter") == 0) {
      if (!ParseUInt(val, 0, ADPICK_MAX_ADAPTERS - 1u, &v))
        return UsageFail("-adapter '%s' is not an index in 0..%u", vb, (unsigned)(ADPICK_MAX_ADAPTERS - 1u));
      a->adapter = (int)v;
    } else if (wcscmp(opt, L"-out") == 0) {
      if (wcscmp(val, L"nv12") == 0) a->outYuy2 = 0;
      else if (wcscmp(val, L"yuy2") == 0) a->outYuy2 = 1;
      else return UsageFail("-out '%s' is neither nv12 nor yuy2", vb);
      a->outGiven = 1;
    } else if (wcscmp(opt, L"-image") == 0) {
      if (wcscmp(val, L"all") == 0) {
        a->imageName = "all";
      } else {
        (void)U8(val, g_ImageName, sizeof(g_ImageName));
        a->imageName = g_ImageName;
      }
      a->imageGiven = 1;
    } else if (wcscmp(opt, L"-frames") == 0) {
      if (!ParseUInt(val, 1, 100000, &a->frames)) return UsageFail("-frames '%s' is not a count in 1..100000", vb);
    } else {
      return UsageFail("option '%s' is not recognized", U8(opt, vb, sizeof(vb)));
    }
  }
  if (a->sourceReader + a->camera > 1)
    return UsageFail("-sourcereader and -camera are different modes; give at most one");
  if (a->sourceReader || a->camera) {
    if (a->dllPath != NULL || a->useEnum)
      return UsageFail("-dll and -enum do not apply to -sourcereader or -camera");
    if (a->imageGiven) return UsageFail("-image does not apply to -sourcereader or -camera");
    if (a->outGiven) return UsageFail("-out does not apply to -sourcereader or -camera");
    if (a->sizeChange) return UsageFail("-sizechange does not apply to -sourcereader or -camera");
    if (a->cameraList && !a->camera) return UsageFail("-list belongs to -camera");
    if (a->cameraList && a->frames != 0u)
      return UsageFail("-camera -list reads no frame; -frames does not apply");
    if (a->tolerateLoss)
      return UsageFail("-tolerate-loss belongs to the decode mode with -frames; -sourcereader and -camera keep "
                       "their strict behaviour");
    return 0;
  }
  if (a->expectOurs) return UsageFail("-expect-ours belongs to -sourcereader or -camera");
  if (a->cameraList) return UsageFail("-list belongs to -camera");
  if ((a->dllPath != NULL) + a->useEnum != 1)
    return UsageFail("exactly one of -dll and -enum is required");
  if (a->tolerateLoss && a->frames == 0u)
    return UsageFail("-tolerate-loss needs -frames <n>; without it every image is sent exactly once and no loss is "
                     "expected");
  if (a->sizeChange && strcmp(a->imageName, "all") == 0)
    return UsageFail("-sizechange fixes the two images (jpeg-ticket267 then jpeg-testorig); -image does not apply");
  if (a->frames != 0u && strcmp(a->imageName, "all") == 0)
    return UsageFail("-frames repeats one image; -image all holds ten decode and four reject images");
  return 0;
}

/* ---- 内置图 ------------------------------------------------------------------------------------------ */

/* 两个图名指同一张图：完整名字相同，或去掉 "jpeg-" 前缀之后相同（-image testorig 与 jpeg-testorig 等价）。 */
static int SameImageName(const char *a, const char *b)
{
  const char *pa = (strncmp(a, "jpeg-", 5u) == 0) ? a + 5u : a;
  const char *pb = (strncmp(b, "jpeg-", 5u) == 0) ? b + 5u : b;

  return strcmp(pa, pb) == 0 ? 1 : (strcmp(a, b) == 0 ? 1 : 0);
}

/* 按名字找内置的解码图或拒绝图（两张表都查）。找不到时返回 NULL。 */
static const VDVJ_IMAGE *FindImage(const char *name)
{
  uint32_t i;

  for (i = 0u; i < VDVJ_DECODE_COUNT; i++)
    if (SameImageName(k_vdvj_decode[i].Name, name)) return &k_vdvj_decode[i];
  for (i = 0u; i < VDVJ_REJECT_COUNT; i++)
    if (SameImageName(k_vdvj_reject[i].Name, name)) return &k_vdvj_reject[i];
  return NULL;
}

/* 拒绝图的 TEST 行名：图名去掉 "jpeg-reject-" 前缀，前面加 "reject-"，如 jpeg-reject-arith 写
 * reject-arith。 */
static void RejectTestName(const VDVJ_IMAGE *img, char *buf, size_t cb)
{
  const char *suffix = img->Name;

  if (strncmp(suffix, "jpeg-reject-", 12u) == 0) suffix += 12u;
  else if (strncmp(suffix, "jpeg-", 5u) == 0) suffix += 5u;
  snprintf(buf, cb, "reject-%s", suffix);
}

/* ---- 适配器与设备 ------------------------------------------------------------------------------------ */

/* 运行期持有的系统对象。 */
typedef struct {
  IDXGIFactory1 *factory;
  UINT adapterCount;
  IDXGIAdapter1 *adapters[ADPICK_MAX_ADAPTERS];
  DXGI_ADAPTER_DESC1 desc[ADPICK_MAX_ADAPTERS];
  char descU8[ADPICK_MAX_ADAPTERS][256];
  int chosen;          /* 选中的适配器序号 */
  int onOurAdapter;    /* 1 = 选中的是本驱动的适配器（厂商号与名字都对上） */
  ID3D11Device *dev;   /* -manager d3d11：交给设备管理器的设备 */
  IMFDXGIDeviceManager *mgr;
  UINT token;
  HMODULE dll;         /* -dll 装载的模块 */
  IMFTransform *mft;
  IMFMediaEventGenerator *gen;
} PrbDev;

/* 查适配器类型位（D3DKMT_ADAPTERTYPE.Value）。成功返回 0，失败返回 NTSTATUS（与 hmftenc 同一做法）。 */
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

/* 列出一个适配器：序号、厂商号、LUID、说明与选法结论。 */
static void AdapterLine(const PrbDev *d, int index, const char *tail)
{
  const DXGI_ADAPTER_DESC1 *ad = &d->desc[index];

  printf("ADAPTER index=%d vendor=0x%04X luid=%08lX:%08lX desc=\"%s\"%s%s\n", index, (unsigned)ad->VendorId,
         (unsigned long)ad->AdapterLuid.HighPart, (unsigned long)ad->AdapterLuid.LowPart, d->descU8[index],
         tail[0] ? " " : "", tail);
}

/* 枚举适配器并按 tests/common/adapterpick.h 选一个，再按 -adapter 覆盖。没有本驱动的适配器（电脑上是别家
 * 显卡）时取第一个非软件适配器，判据在那样的适配器上记 SKIP。成功返回 1。 */
static int SelectAdapter(PrbDev *d, const PrbArgs *a)
{
  adpick_adapter list[ADPICK_MAX_ADAPTERS];
  adpick_result pick;
  HRESULT hr;
  int i;

  hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&d->factory);
  if (FAILED(hr)) return Why("CreateDXGIFactory1 failed (hr=0x%08lX)", (unsigned long)hr);
  while (d->adapterCount < ADPICK_MAX_ADAPTERS &&
         IDXGIFactory1_EnumAdapters1(d->factory, d->adapterCount, &d->adapters[d->adapterCount]) == S_OK) {
    if (FAILED(IDXGIAdapter1_GetDesc1(d->adapters[d->adapterCount], &d->desc[d->adapterCount]))) {
      IDXGIAdapter1_Release(d->adapters[d->adapterCount]);
      break;
    }
    U8(d->desc[d->adapterCount].Description, d->descU8[d->adapterCount], sizeof(d->descU8[0]));
    d->adapterCount++;
  }
  if (d->adapterCount == 0u) return Why("DXGI listed no adapter");

  memset(list, 0, sizeof(list));
  for (i = 0; i < (int)d->adapterCount; i++) {
    ULONG st = AdapterTypeBits(d->desc[i].AdapterLuid, &list[i].type_bits);

    list[i].desc = d->descU8[i];
    list[i].vendor_id = d->desc[i].VendorId;
    list[i].luid_high = (uint32_t)d->desc[i].AdapterLuid.HighPart;
    list[i].luid_low = d->desc[i].AdapterLuid.LowPart;
    list[i].type_query_ok = (st == 0u);
    list[i].type_query_status = (uint32_t)st;
    if (st != 0u)
      printf("INFO adapter %d: D3DKMTQueryAdapterInfo(KMTQAITYPE_ADAPTERTYPE) failed status=0x%08lX; it stays a "
             "candidate\n", i, (unsigned long)st);
  }
  adpick_select(list, (int)d->adapterCount, &pick);
  /* 每个适配器一行选法的结论；同一结论只在第一次出现时写全，之后写出第一次出现的序号。 */
  for (i = 0; i < (int)d->adapterCount; i++) {
    char tail[200];
    const char *text = adpick_reason_text(pick.reason[i], list[i].type_query_ok);

    if (pick.repeat[i] == 1) snprintf(tail, sizeof(tail), "%s", text);
    else snprintf(tail, sizeof(tail), "(same as index %d)", pick.first_of_reason[i]);
    AdapterLine(d, i, tail);
  }

  if (a->adapter >= 0) {
    if ((UINT)a->adapter >= d->adapterCount)
      return Why("-adapter %d is out of range; DXGI listed %u adapter(s)", a->adapter, (unsigned)d->adapterCount);
    d->chosen = a->adapter;
    d->onOurAdapter = (d->desc[d->chosen].VendorId == ADPICK_RK3588_VENDOR_ID &&
                       adpick_contains(d->descU8[d->chosen], ADPICK_RK3588_NAME));
    printf("INFO -adapter %d names an adapter that is %sthis driver's adapter\n", d->chosen,
           d->onOurAdapter ? "" : "not ");
  } else if (pick.chosen >= 0) {
    d->chosen = pick.chosen;
    d->onOurAdapter = 1;
  } else {
    /* 没有本驱动的适配器：取第一个非软件适配器，判据在它上面记 SKIP。 */
    for (i = 0; i < (int)d->adapterCount && d->chosen < 0; i++) {
      if (d->desc[i].Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
        printf("INFO adapter %d skipped: software adapter\n", i);
        continue;
      }
      d->chosen = i;
    }
    if (d->chosen < 0) return Why("DXGI listed only software adapters (%u adapter(s))", (unsigned)d->adapterCount);
    d->onOurAdapter = 0;
    printf("INFO no adapter has this driver's vendor and name; adapter %d is used and items are judged SKIP\n",
           d->chosen);
  }
  AdapterLine(d, d->chosen, "");
  return 1;
}

/* 在给定的适配器上建带视频标志的 D3D11 设备，并对 ID3D10Multithread 打开多线程保护。成功时 *out 是新设备、
 * *flOut 是它的特性等级；失败时回 HRESULT。重新建设备时按同一做法建，见 RebuildClientDevice。 */
static HRESULT CreateVideoDevice(IDXGIAdapter1 *ad, ID3D11Device **out, D3D_FEATURE_LEVEL *flOut)
{
  D3D_FEATURE_LEVEL fl = (D3D_FEATURE_LEVEL)0;
  ID3D10Multithread *mt = NULL;
  HRESULT hr;

  hr = D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                         NULL, 0, D3D11_SDK_VERSION, out, &fl, NULL);
  if (FAILED(hr)) return hr;
  hr = ID3D11Device_QueryInterface(*out, &IID_ID3D10Multithread, (void **)&mt);
  if (FAILED(hr) || mt == NULL) {
    if (FAILED(hr)) return hr;
    return E_NOINTERFACE;
  }
  (void)ID3D10Multithread_SetMultithreadProtected(mt, TRUE);
  ID3D10Multithread_Release(mt);
  *flOut = fl;
  return S_OK;
}

/* 在选定的适配器上建带视频标志的 D3D11 设备，打开多线程保护，建 DXGI 设备管理器并装入该设备。MFT 在它
 * 自己的调用里用这个设备，探针读回输出时另取纹理自己的设备，两处都开保护。 */
static int MakeManager(PrbDev *d)
{
  D3D_FEATURE_LEVEL fl = (D3D_FEATURE_LEVEL)0;
  HRESULT hr;

  hr = CreateVideoDevice(d->adapters[d->chosen], &d->dev, &fl);
  if (hr == E_NOINTERFACE)
    return Why("the D3D11 device does not expose ID3D10Multithread (hr=0x%08lX)", (unsigned long)hr);
  if (FAILED(hr))
    return Why("D3D11CreateDevice with D3D11_CREATE_DEVICE_VIDEO_SUPPORT failed on adapter %d (hr=0x%08lX)",
               d->chosen, (unsigned long)hr);
  hr = MFCreateDXGIDeviceManager(&d->token, &d->mgr);
  if (SUCCEEDED(hr)) hr = IMFDXGIDeviceManager_ResetDevice(d->mgr, (IUnknown *)d->dev, d->token);
  if (FAILED(hr))
    return Why("MFCreateDXGIDeviceManager or ResetDevice with the d3d11 device failed (hr=0x%08lX)",
               (unsigned long)hr);
  printf("MANAGER kind=d3d11 feature_level=0x%04X\n", (unsigned)fl);
  return 1;
}

/* ---- 设备丢失容忍（-tolerate-loss）------------------------------------------------------------------ */

/*
 * 带 -tolerate-loss 时探针把自己当作客户处理设备丢失：丢掉的帧只记账，客户设备丢了就重建设备。两个判定写成
 * 纯函数，-selftest 只核对它们，不建设备、不激活 MFT。判定表的依据是 design.md 的"异步处理"（本 MFT 一次只
 * 在途一帧，输出未取走时不发需要输入）与"设备丢失"（自建设备还没有回来时停止要输入、由定时器每秒重试，回来
 * 之后再要输入；设备回来了而不再给出当前输出时报一次 MEError 并停止要输入）两节。
 */

/* 等事件时探针所处的阶段。 */
typedef enum {
  PRB_TDR_WAIT_OUTPUT = 0, /* TakeOne 里等这一帧的 METransformHaveOutput */
  PRB_TDR_WAIT_INPUT       /* SendOne 里等 METransformNeedInput */
} PrbTdrState;

/* 一次事件或一处失败。 */
typedef enum {
  PRB_TDR_EV_NEED_INPUT = 0, /* METransformNeedInput；hr 不用 */
  PRB_TDR_EV_HAVE_OUTPUT,    /* METransformHaveOutput；hr 不用 */
  PRB_TDR_EV_ERROR,          /* MEError；hr 是事件状态 */
  PRB_TDR_EV_FAILURE         /* 建暂存纹理或 Map 失败；hr 是那一步的 HRESULT */
} PrbTdrEvent;

/* 下一步动作。 */
typedef enum {
  PRB_TDR_KEEP = 0, /* 正常处理这个事件 */
  PRB_TDR_NEXT,     /* 这一帧计为丢弃，送下一帧 */
  PRB_TDR_REBUILD,  /* 客户设备丢失：这一帧计为丢弃，重建设备，继续送帧 */
  PRB_TDR_FLUSH,    /* 设备失效的 MEError：重建设备（有客户设备时），再发清空与开始流，继续送帧 */
  PRB_TDR_FAIL      /* 判失败 */
} PrbTdrAction;

/* 一次判定所需的读数。 */
typedef struct {
  PrbTdrState state;
  PrbTdrEvent event;
  HRESULT hr;
  HRESULT removed;  /* 客户设备的 GetDeviceRemovedReason；haveRemoved 为 0 时不看 */
  int haveRemoved;
  int clientDevice; /* 有客户的设备管理器（-manager d3d11）时为 1 */
  int meerrorSeen;  /* 这一轮已经收到过一个 MEError */
} PrbTdrInput;

/* 判定的结果。 */
typedef struct {
  PrbTdrAction action;
  const char *kind;   /* 丢失的类别（dropped、client-device、meerror）；没有丢失时是 NULL */
  int dropFrame;      /* 1 = 这一次确实有一帧在途，它计为丢弃（送入 = 取回 + 丢弃） */
  const char *reason; /* 判失败时的英文原因；其余动作为 NULL */
} PrbTdrDecision;

/* 末尾判定的读数。 */
typedef struct {
  long framesIn;
  long outputs;
  long dropped;      /* 送入而没有取回的帧数 */
  long meerror;      /* 收到的 MEError 个数 */
  int lossKinds;     /* 写出过的 LOSS 行数：0 表示这一次没有看到设备丢失 */
  int clientRebuilt;
  long outputsAfterLoss;
  int lastJudgeOk;   /* 最后一帧与参照比过且通过 */
  const char *lastJudge; /* 最后一帧没通过时的读数；通过时是空串 */
} PrbTdrReport;

/* 四个 DXGI 设备失效码：一帧失败或 MEError 的状态是其中之一时算设备丢失。设备被移除、挂起、复位与驱动内部
 * 错误都是用户态必须重开设备的读数（见 docs/external/dxgkrnl/tdr.md 的"结束"一行）。 */
static int TdrLostHr(HRESULT hr)
{
  return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DEVICE_RESET ||
         hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

/* 一个事件或一处失败之后怎么走。纯函数：不读全局、不调系统接口，-selftest 逐行核对。 */
static void PrbTdrDecide(const PrbTdrInput *in, PrbTdrDecision *out)
{
  out->action = PRB_TDR_FAIL;
  out->kind = NULL;
  out->dropFrame = 0;
  out->reason = NULL;
  switch (in->event) {
  case PRB_TDR_EV_NEED_INPUT:
    if (in->state == PRB_TDR_WAIT_OUTPUT) {
      /* 输出未取走时本 MFT 不发需要输入：等的那一帧已经被丢掉了。 */
      out->action = PRB_TDR_NEXT;
      out->kind = "dropped";
      out->dropFrame = 1;
      return;
    }
    out->action = PRB_TDR_KEEP;
    return;
  case PRB_TDR_EV_HAVE_OUTPUT:
    out->action = PRB_TDR_KEEP;
    return;
  case PRB_TDR_EV_ERROR:
    if (in->meerrorSeen) {
      out->reason = "a second MEError arrived";
      return;
    }
    /* 只看事件状态，不看客户设备的移除原因：MFT 判为设备丢失时把状态写成设备失效码（design.md 的"设备丢失"
     * 一节），客户只能凭状态把它与别的致命错误分开。 */
    if (!TdrLostHr(in->hr)) {
      out->reason = "MEError with a status that is not a lost DXGI device";
      return;
    }
    out->action = PRB_TDR_FLUSH;
    out->kind = "meerror";
    /* 只有等这一帧的输出时收到的 MEError 才让这一帧计为丢弃：等需要输入时上一帧已经取回，没有在途的帧。 */
    out->dropFrame = (in->state == PRB_TDR_WAIT_OUTPUT) ? 1 : 0;
    return;
  case PRB_TDR_EV_FAILURE:
    if (!TdrLostHr(in->hr) && !(in->haveRemoved != 0 && FAILED(in->removed))) {
      out->reason = "a failure that is not a device loss";
      return;
    }
    if (!in->clientDevice) {
      /* 没有客户的设备管理器（-manager none）：设备归 MFT 自己，探针没有可重建的东西，丢这一帧等它重开。 */
      out->action = PRB_TDR_NEXT;
      out->kind = "dropped";
      out->dropFrame = 1;
      return;
    }
    out->action = PRB_TDR_REBUILD;
    out->kind = "client-device";
    out->dropFrame = 1;
    return;
  }
  out->reason = "an event that the loss tolerance does not cover";
}

/* 末尾的判定：下列次序里第一条成立的即判失败，原因写出读数。返回 1 = 通过。 */
static int PrbTdrJudge(const PrbTdrReport *r, char *why, size_t cap)
{
  if (r->lossKinds == 0) {
    snprintf(why, cap, "no device loss was seen (the GPU restart did not land within the run): frames_in=%ld "
             "frames_out=%ld", r->framesIn, r->outputs);
    return 0;
  }
  if (r->outputsAfterLoss == 0) {
    snprintf(why, cap, "no output came back after the first loss: frames_in=%ld frames_out=%ld dropped=%ld "
             "meerror=%ld", r->framesIn, r->outputs, r->dropped, r->meerror);
    return 0;
  }
  if (r->meerror > 1) {
    snprintf(why, cap, "the MFT sent %ld MEError event(s); at most one is expected", r->meerror);
    return 0;
  }
  if (r->lastJudgeOk == 0) {
    snprintf(why, cap, "the last frame does not pass the PSNR check: %s",
             (r->lastJudge != NULL && r->lastJudge[0] != '\0') ? r->lastJudge
                                                               : "it was not compared to the reference");
    return 0;
  }
  return 1;
}

/* 带 -tolerate-loss 时，第一次丢失之后取回这么多帧就不再送帧、转去排空：恢复之后再看一秒的码流（样本时间
 * 按 PRB_FPS 帧每秒），末尾判定看的是其中最后一帧。这个数没有出处，只为看出恢复之后连续出帧，又不让一轮
 * 把 -frames 全部送完——开发板实测每帧约 0.33～0.45 秒，1200 帧要运行 400 秒以上，超过切片等探针的上限。 */
#define PRB_TDR_AFTER_FRAMES PRB_FPS

/* 这一项还要不要接着送帧：不带 -tolerate-loss 时送满 -frames；带时第一次丢失之后取回 PRB_TDR_AFTER_FRAMES
 * 帧就停。纯函数，-selftest 核对。 */
static int PrbTdrKeepSending(int tolerate, long outputsAfterLoss)
{
  return tolerate == 0 || outputsAfterLoss < (long)PRB_TDR_AFTER_FRAMES;
}

/* 带 -tolerate-loss 时这一轮的读数。 */
static struct {
  long dropped;
  long meerror;
  int clientRebuilt;
  long outputsAfterLoss;
  int lossKinds;
  int wroteDropped;
  int wroteClient;
  int wroteMeeerror;
  long firstLossFrame;
  const char *firstKind;
  ULONGLONG firstLossTick;
  long gapMs;
  int lastJudgeOk;
  char lastJudge[256];
} g_Tdr;

/* 一次丢失：每一类第一次出现时写一行 LOSS，之后只计数（计数在末尾的 INFO tdr 行里）。 */
static void TdrLoss(const char *kind, HRESULT hr)
{
  long frame = (long)g_FramesIn;
  int *wrote;

  if (kind == NULL) return;
  wrote = (strcmp(kind, "client-device") == 0) ? &g_Tdr.wroteClient
                                               : ((strcmp(kind, "meerror") == 0) ? &g_Tdr.wroteMeeerror
                                                                                 : &g_Tdr.wroteDropped);
  if (*wrote != 0) return;
  *wrote = 1;
  if (g_Tdr.firstKind == NULL) {
    g_Tdr.firstKind = kind;
    g_Tdr.firstLossFrame = frame;
    g_Tdr.firstLossTick = GetTickCount64();
  }
  g_Tdr.lossKinds++;
  printf("LOSS frame=%ld kind=%s hr=0x%08lX\n", frame, kind, (unsigned long)hr);
}

/* 客户设备的重建（只在 -manager d3d11 下）：重新枚举适配器并选一个、照 MakeManager 建带视频标志的设备，以
 * 建管理器时拿到的 token 对同一份设备管理器 ResetDevice，再放掉旧设备。重启之后本 GPU 的 LUID 会变（开发板
 * 实测由 00000000:00CA069A 变为 00000000:00CCFCCA），因此每一次尝试都重新枚举。建设备或装入失败（设备还没有
 * 回来）时每隔 1 秒再试，从开始重建起最多 PRB_LOOP_MS 毫秒，与看门狗同一上限。读回输出时按纹理自己的设备建
 * 暂存纹理（见 ReadTexture），所以重建之后自然用新设备。 */
static int RebuildClientDevice(PrbDev *d, const PrbArgs *a, char *why, size_t cap)
{
  ULONGLONG t0 = GetTickCount64();
  unsigned attempts = 0;
  HRESULT last = S_OK;
  char detail[300] = "";

  WatchStage("the client device rebuild", PRB_LOOP_MS);
  for (;;) {
    ID3D11Device *dev = NULL;
    D3D_FEATURE_LEVEL fl = (D3D_FEATURE_LEVEL)0;
    char savedWhy[sizeof(g_Why)];
    UINT i;

    attempts++;
    for (i = 0; i < d->adapterCount; i++) IDXGIAdapter1_Release(d->adapters[i]);
    d->adapterCount = 0u;
    /* SelectAdapter 的回退一支只在 chosen 为 -1 时选：不清掉时沿用上一轮的序号，重新枚举之后那一项可能已经不在
     * 表里（开发板实测设备停下期间写出 "adapter 1 is used"）。 */
    d->chosen = -1;
    if (d->factory) {
      IDXGIFactory1_Release(d->factory);
      d->factory = NULL;
    }
    /* 选适配器失败要重试，它写的"第一处失败原因"在这一段里作废，免得整轮末行的原因指向一次已重试过的失败。 */
    memcpy(savedWhy, g_Why, sizeof(savedWhy));
    if (!SelectAdapter(d, a)) {
      last = E_FAIL;
      snprintf(detail, sizeof(detail), "the adapter pick failed: %s", g_Why);
      memcpy(g_Why, savedWhy, sizeof(g_Why));
    } else if (!d->onOurAdapter) {
      /* 选中的不是本驱动的适配器：建出来的设备解不了本驱动的码流，按一次失败处理、等本 GPU 回来再试。
       * 两种来源分开写原因——不带 -adapter 时是枚举里没有本驱动的适配器、SelectAdapter 回落到第一个非软件
       * 适配器（开发板上是虚拟显示器的适配器）；带 -adapter 时是那一项被指定、它就在枚举里，只是不属于本
       * 驱动，不能说成"枚举里没有"。 */
      last = E_FAIL;
      if (a->adapter >= 0)
        snprintf(detail, sizeof(detail), "adapter %d (vendor 0x%04X) named by -adapter is not this driver's adapter",
                 d->chosen, (unsigned)d->desc[d->chosen].VendorId);
      else
        snprintf(detail, sizeof(detail),
                 "no adapter of this driver was listed; adapter %d (vendor 0x%04X) is the fallback", d->chosen,
                 (unsigned)d->desc[d->chosen].VendorId);
      memcpy(g_Why, savedWhy, sizeof(g_Why));
    } else {
      last = CreateVideoDevice(d->adapters[d->chosen], &dev, &fl);
      if (SUCCEEDED(last)) last = IMFDXGIDeviceManager_ResetDevice(d->mgr, (IUnknown *)dev, d->token);
      if (SUCCEEDED(last)) {
        ID3D11Device *old = d->dev;

        d->dev = dev;
        if (old) ID3D11Device_Release(old);
        memcpy(g_Why, savedWhy, sizeof(g_Why));
        g_Tdr.clientRebuilt = 1;
        printf("RECOVER client device rebuilt on adapter %d luid=%08lX:%08lX after %llu ms (%u attempt(s)), "
               "ResetDevice hr=0x%08lX\n", d->chosen, (unsigned long)d->desc[d->chosen].AdapterLuid.HighPart,
               (unsigned long)d->desc[d->chosen].AdapterLuid.LowPart, (unsigned long long)(GetTickCount64() - t0),
               attempts, (unsigned long)last);
        return 1;
      }
      if (dev) ID3D11Device_Release(dev);
      snprintf(detail, sizeof(detail), "adapter %d, hr=0x%08lX", d->chosen, (unsigned long)last);
      memcpy(g_Why, savedWhy, sizeof(g_Why));
    }
    if (GetTickCount64() - t0 >= PRB_LOOP_MS) {
      snprintf(why, cap, "the client device could not be rebuilt within %u ms (%u attempt(s), last %s)", PRB_LOOP_MS,
               attempts, detail);
      return 0;
    }
    Sleep(1000u);
  }
}

/* 按 PrbTdrDecide 处理一次事件或一处失败，写 LOSS 与 RECOVER 行。回 1 = 继续（这一帧可能计为丢弃）；0 = 判
 * 失败，why 写原因与读数。 */
static int TdrHandle(PrbDev *d, const PrbArgs *a, PrbTdrEvent event, PrbTdrState state, HRESULT hr, char *why,
                     size_t cap)
{
  PrbTdrInput in;
  PrbTdrDecision dec;

  memset(&in, 0, sizeof(in));
  in.state = state;
  in.event = event;
  in.hr = hr;
  in.clientDevice = (d->dev != NULL);
  in.meerrorSeen = (g_Tdr.meerror > 0);
  if (in.clientDevice) {
    in.haveRemoved = 1;
    in.removed = ID3D11Device_GetDeviceRemovedReason(d->dev);
  }
  PrbTdrDecide(&in, &dec);
  if (event == PRB_TDR_EV_ERROR) g_Tdr.meerror++;
  if (dec.action == PRB_TDR_FAIL) {
    snprintf(why, cap, "%s (event status=0x%08lX, removed reason 0x%08lX, frames_in=%ld frames_out=%ld)",
             dec.reason != NULL ? dec.reason : "the loss tolerance rejects this event", (unsigned long)in.hr,
             (unsigned long)(in.haveRemoved != 0 ? in.removed : S_OK), (long)g_FramesIn, (long)g_FramesOut);
    return 0;
  }
  if (dec.kind != NULL) {
    TdrLoss(dec.kind, hr);
    /* 只有确实有一帧在途时才加一帧丢弃：等需要输入时收到的 MEError 前面已经取回了一帧，多记一帧会让
     * counts（送入 = 取回 + 丢弃）判失败。 */
    if (dec.dropFrame != 0) g_Tdr.dropped++;
  }
  if (dec.action == PRB_TDR_REBUILD && !RebuildClientDevice(d, a, why, cap)) return 0;
  if (dec.action == PRB_TDR_FLUSH) {
    HRESULT hr2;

    if (in.clientDevice && !RebuildClientDevice(d, a, why, cap)) return 0;
    /* 客户重新开始流化：MFT 在这一条上清掉已报 MEError 的标记并恢复要输入（design.md 的"设备丢失"一节）。 */
    hr2 = IMFTransform_ProcessMessage(d->mft, MFT_MESSAGE_COMMAND_FLUSH, 0u);
    if (SUCCEEDED(hr2)) hr2 = IMFTransform_ProcessMessage(d->mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
    if (FAILED(hr2)) {
      snprintf(why, cap, "COMMAND_FLUSH or NOTIFY_START_OF_STREAM after the MEError failed (hr=0x%08lX)",
               (unsigned long)hr2);
      return 0;
    }
    (void)InterlockedExchange(&g_NeedPending, 0);
    printf("RECOVER flush and start of stream sent after MEError\n");
  }
  return 1;
}

/* 一轮的最后一步：写一行 INFO tdr 的汇总读数，再按 PrbTdrJudge 写 TEST tdr-recover。 */
static void TdrReport(void)
{
  PrbTdrReport rep;
  char detail[400];

  memset(&rep, 0, sizeof(rep));
  rep.framesIn = (long)g_FramesIn;
  rep.outputs = (long)g_FramesOut;
  rep.dropped = g_Tdr.dropped;
  rep.meerror = g_Tdr.meerror;
  rep.lossKinds = g_Tdr.lossKinds;
  rep.clientRebuilt = g_Tdr.clientRebuilt;
  rep.outputsAfterLoss = g_Tdr.outputsAfterLoss;
  rep.lastJudgeOk = g_Tdr.lastJudgeOk;
  rep.lastJudge = g_Tdr.lastJudge;
  printf("INFO tdr: first_loss_frame=%ld first_kind=%s dropped=%ld meerror=%ld client_rebuilt=%d "
         "outputs_after_loss=%ld gap_ms=%ld\n", g_Tdr.firstLossFrame,
         (g_Tdr.firstKind != NULL) ? g_Tdr.firstKind : "none", g_Tdr.dropped, g_Tdr.meerror, g_Tdr.clientRebuilt,
         g_Tdr.outputsAfterLoss, g_Tdr.gapMs);
  if (PrbTdrJudge(&rep, detail, sizeof(detail)) != 0) {
    TestItem("tdr-recover", PRB_PASS, NULL);
    return;
  }
  TestItem("tdr-recover", PRB_FAIL, detail);
  if (!g_Why[0]) (void)Why("%s", detail);
}

/* ---- 激活 -------------------------------------------------------------------------------------------- */

/* -dll：装载全路径，取类工厂，实例化。类工厂只接受本 MFT 的 CLSID。 */
static int ActivateDll(PrbDev *d, const PrbArgs *a)
{
  typedef HRESULT(STDAPICALLTYPE * PFN_GET_CLASS_OBJECT)(REFCLSID, REFIID, void **);
  PFN_GET_CLASS_OBJECT fn;
  IClassFactory *factory = NULL;
  char pb[400], cb[64];
  HRESULT hr;

  (void)GuidStr(&MjrClsid, cb, sizeof(cb));
  (void)U8(a->dllPath, pb, sizeof(pb));
  d->dll = LoadLibraryW(a->dllPath);
  if (!d->dll) {
    hr = HRESULT_FROM_WIN32(GetLastError());
    printf("ACTIVATE mode=dll clsid=%s hr=0x%08lX\n", cb, (unsigned long)hr);
    return Why("LoadLibraryW(%s) failed (hr=0x%08lX); -dll needs the full path of the MFT DLL", pb,
               (unsigned long)hr);
  }
  fn = (PFN_GET_CLASS_OBJECT)(void *)GetProcAddress(d->dll, "DllGetClassObject");
  hr = fn ? fn(&MjrClsid, &IID_IClassFactory, (void **)&factory) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
  if (SUCCEEDED(hr)) {
    hr = IClassFactory_CreateInstance(factory, NULL, &IID_IMFTransform, (void **)&d->mft);
    IClassFactory_Release(factory);
  }
  printf("ACTIVATE mode=dll clsid=%s hr=0x%08lX\n", cb, (unsigned long)hr);
  if (FAILED(hr) || d->mft == NULL)
    return Why("%s did not create an IMFTransform for CLSID %s (DllGetClassObject or CreateInstance, hr=0x%08lX)",
               pb, cb, (unsigned long)hr);
  return 1;
}

/* 枚举视频解码器类别：luid 为 NULL 时用 MFTEnumEx；否则用 MFTEnum2 带 MFT_ENUM_ADAPTER_LUID，即应用
 * 按适配器找解码器的写法（MFTEnum2 说明页的 FindHWDecoder 示例）。in、out 为 NULL 时不按该方向的类型
 * 过滤。-enum 与 list 共用这一处，两处的枚举条件因此只在参数上不同。 */
static HRESULT EnumDecoders(UINT32 flags, const LUID *luid, const MFT_REGISTER_TYPE_INFO *in,
                            const MFT_REGISTER_TYPE_INFO *out, IMFActivate ***acts, UINT32 *n)
{
  IMFAttributes *attrs = NULL;
  HRESULT hr;

  *acts = NULL;
  *n = 0;
  if (luid == NULL) {
    hr = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, flags, in, out, acts, n);
  } else {
    hr = MFCreateAttributes(&attrs, 1);
    if (SUCCEEDED(hr)) hr = IMFAttributes_SetBlob(attrs, &MFT_ENUM_ADAPTER_LUID, (const UINT8 *)luid, sizeof(*luid));
    if (SUCCEEDED(hr)) hr = MFTEnum2(MFT_CATEGORY_VIDEO_DECODER, flags, in, out, attrs, acts, n);
    if (attrs) IMFAttributes_Release(attrs);
  }
  /* 两个函数的说明页都没有写失败时个数出参的取值：失败时显式置 0，调用方打印的 count 与失败一致，也不读 acts。 */
  if (FAILED(hr)) *n = 0;
  return hr;
}

/* -enum：在选定适配器上以 0x44 枚举输入 {视频, MJPG} 的 MFT，按 CLSID 找本 MFT 再激活。找不到时原因里
 * 写出适配器的 LUID、个数与各项的 CLSID。 */
static int ActivateEnum(PrbDev *d)
{
  IMFActivate **acts = NULL;
  MFT_REGISTER_TYPE_INFO inType;
  LUID luid = d->desc[d->chosen].AdapterLuid;
  UINT32 n = 0, i;
  HRESULT hr, actHr = MF_E_NOT_FOUND;
  char list[384] = "none", want[64], cb[64], nb[256];
  size_t used = 0;

  (void)GuidStr(&MjrClsid, want, sizeof(want));
  MjrFillInputTypes(&inType);
  hr = EnumDecoders(MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, &luid, &inType, NULL, &acts, &n);
  printf("ENUM mode=enum count=%u hr=0x%08lX\n", (unsigned)n, (unsigned long)hr);
  if (FAILED(hr)) {
    printf("ACTIVATE mode=enum clsid=%s hr=0x%08lX\n", want, (unsigned long)hr);
    return Why("MFTEnum2 failed (hr=0x%08lX) while looking for CLSID %s", (unsigned long)hr, want);
  }
  for (i = 0; i < n; i++) {
    GUID clsid = GUID_NULL;
    WCHAR *name = NULL;

    (void)IMFActivate_GetGUID(acts[i], &MFT_TRANSFORM_CLSID_Attribute, &clsid);
    (void)IMFActivate_GetAllocatedString(acts[i], &MFT_FRIENDLY_NAME_Attribute, &name, NULL);
    printf("  item=%u clsid=%s name=\"%s\"\n", (unsigned)i, GuidStr(&clsid, cb, sizeof(cb)), U8(name, nb, sizeof(nb)));
    CoTaskMemFree(name);
    if (used < sizeof(list))
      used += (size_t)snprintf(list + used, sizeof(list) - used, "%s%s", used ? " " : "", cb);
    if (d->mft == NULL && IsEqualGUID(&clsid, &MjrClsid)) {
      actHr = IMFActivate_ActivateObject(acts[i], &IID_IMFTransform, (void **)&d->mft);
      if (FAILED(actHr)) d->mft = NULL;
    }
  }
  for (i = 0; i < n; i++) IMFActivate_Release(acts[i]);
  CoTaskMemFree(acts);
  printf("ACTIVATE mode=enum clsid=%s hr=0x%08lX\n", want, (unsigned long)actHr);
  if (actHr == MF_E_NOT_FOUND)
    return Why("MFTEnum2 listed %u MFT(s) on adapter luid=%08lX:%08lX [%s], none is CLSID %s; the driver package "
               "must register this MFT under the adapter key", (unsigned)n, (unsigned long)luid.HighPart,
               (unsigned long)luid.LowPart, list, want);
  if (FAILED(actHr))
    return Why("IMFActivate::ActivateObject for CLSID %s failed (hr=0x%08lX)", want, (unsigned long)actHr);
  return 1;
}

/* ---- 媒体类型与样本 ---------------------------------------------------------------------------------- */

/* 输入类型：视频、MJPG、尺寸取图的 SOF、逐行、30 帧每秒。 */
static HRESULT MakeInputType(uint32_t w, uint32_t h, IMFMediaType **out)
{
  IMFMediaType *t = NULL;
  HRESULT hr = MFCreateMediaType(&t);

  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, &MFVideoFormat_MJPG);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, (((UINT64)w) << 32) | (UINT64)h);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(t, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_RATE, (((UINT64)PRB_FPS) << 32) | 1u);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_PIXEL_ASPECT_RATIO, (((UINT64)1u) << 32) | 1u);
  if (FAILED(hr) && t) {
    IMFMediaType_Release(t);
    t = NULL;
  }
  *out = t;
  return hr;
}

/* 一个系统内存的 MJPG 样本：整份码流一个缓冲，样本时间按时序递增。 */
static HRESULT MakeSample(const VDVJ_IMAGE *img, uint32_t index, IMFSample **out)
{
  IMFMediaBuffer *buf = NULL;
  IMFSample *sample = NULL;
  BYTE *p = NULL;
  HRESULT hr = MFCreateMemoryBuffer(img->Bytes, &buf);

  if (SUCCEEDED(hr)) hr = IMFMediaBuffer_Lock(buf, &p, NULL, NULL);
  if (SUCCEEDED(hr)) {
    memcpy(p, img->Data, img->Bytes);
    (void)IMFMediaBuffer_Unlock(buf);
    hr = IMFMediaBuffer_SetCurrentLength(buf, img->Bytes);
  }
  if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
  if (SUCCEEDED(hr)) hr = IMFSample_AddBuffer(sample, buf);
  if (SUCCEEDED(hr)) hr = IMFSample_SetSampleTime(sample, (LONGLONG)index * PRB_FRAME_DURATION);
  if (SUCCEEDED(hr)) hr = IMFSample_SetSampleDuration(sample, PRB_FRAME_DURATION);
  if (buf) IMFMediaBuffer_Release(buf);
  if (FAILED(hr) && sample) {
    IMFSample_Release(sample);
    sample = NULL;
  }
  *out = sample;
  return hr;
}

/* ---- 一帧输出的读回 ---------------------------------------------------------------------------------- */

/* 一帧输出的 CPU 副本：Buf 按 Pitch 排行；NV12 的色度在 ChromaOffset，YUY2 时为 0；W、H 是输出的宽高。 */
typedef struct {
  uint8_t *Buf;
  uint32_t Pitch;
  uint32_t ChromaOffset;
  uint32_t W;
  uint32_t H;
  int Yuy2;
  int HasDxgi;      /* 样本的缓冲带 IMFDXGIBuffer */
  int OwnDevice;    /* 那个纹理属于交给设备管理器的设备；-1 = 没有交设备管理器 */
  HRESULT FailHr;   /* 读回失败那一步的 HRESULT（-tolerate-loss 判设备丢失用）；成功时是 S_OK */
  char Detail[160]; /* INFO 行里的几何读数 */
} PrbFrame;

/* 纹理读回：用纹理自己的设备建暂存纹理、拷贝子资源、映射，整块拷进 f->Buf。纹理的设备未必是交给设备
 * 管理器的那个（没有设备管理器时由 MFT 自建设备），所以设备与上下文都从纹理取。 */
static int ReadTexture(PrbDev *d, IMFSample *sample, ID3D11Texture2D *tex, PrbFrame *f, char *why, size_t cap)
{
  ID3D11Texture2D *st = NULL;
  IMFMediaBuffer *mb = NULL;
  IMFDXGIBuffer *dxb = NULL;
  ID3D11Device *td = NULL;
  ID3D11DeviceContext *ctx = NULL;
  D3D11_TEXTURE2D_DESC desc;
  D3D11_MAPPED_SUBRESOURCE mp;
  DXGI_FORMAT want = (f->Yuy2 != 0) ? DXGI_FORMAT_YUY2 : DXGI_FORMAT_NV12;
  UINT subres = 0u;
  UINT rows;
  HRESULT hr;
  int ok = 0;

  if (SUCCEEDED(IMFSample_GetBufferByIndex(sample, 0u, &mb)) && mb != NULL &&
      SUCCEEDED(IMFMediaBuffer_QueryInterface(mb, &IID_IMFDXGIBuffer, (void **)&dxb)) && dxb != NULL) {
    (void)IMFDXGIBuffer_GetSubresourceIndex(dxb, &subres);
    IMFDXGIBuffer_Release(dxb);
  }
  if (mb != NULL) IMFMediaBuffer_Release(mb);
  ID3D11Texture2D_GetDesc(tex, &desc);
  if (desc.Format != want) {
    snprintf(why, cap, "the output texture format is DXGI %u, not %s (%u)", (unsigned)desc.Format,
             SubtypeName(f->Yuy2 != 0 ? &MFVideoFormat_YUY2 : &MFVideoFormat_NV12), (unsigned)want);
    goto out;
  }
  ID3D11Texture2D_GetDevice(tex, &td);
  if (td == NULL) {
    snprintf(why, cap, "the output texture does not report its device");
    goto out;
  }
  f->OwnDevice = (d->dev != NULL) ? ((td == d->dev) ? 1 : 0) : -1;
  ID3D11Device_GetImmediateContext(td, &ctx);
  if (ctx == NULL) {
    snprintf(why, cap, "the output texture's device did not give an immediate context");
    goto out;
  }
  rows = (f->Yuy2 != 0) ? desc.Height : (desc.Height + desc.Height / 2u);
  desc.BindFlags = 0u;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  desc.Usage = D3D11_USAGE_STAGING;
  desc.MiscFlags = 0u;
  desc.ArraySize = 1u;
  desc.MipLevels = 1u;
  hr = ID3D11Device_CreateTexture2D(td, &desc, NULL, &st);
  if (FAILED(hr) || st == NULL) {
    f->FailHr = hr;
    snprintf(why, cap, "the staging copy of the output texture (subresource %u) could not be created (hr=0x%08lX)",
             (unsigned)subres, (unsigned long)hr);
    goto out;
  }
  ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)st, 0u, 0u, 0u, 0u, (ID3D11Resource *)tex,
                                            subres, NULL);
  ID3D11DeviceContext_Flush(ctx);
  hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0u, D3D11_MAP_READ, 0u, &mp);
  if (FAILED(hr)) {
    f->FailHr = hr;
    snprintf(why, cap, "the staging copy of the output texture (subresource %u) could not be mapped (hr=0x%08lX)",
             (unsigned)subres, (unsigned long)hr);
    goto out;
  }
  f->Buf = (uint8_t *)malloc((size_t)mp.RowPitch * rows);
  if (f->Buf != NULL) memcpy(f->Buf, mp.pData, (size_t)mp.RowPitch * rows);
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0u);
  if (f->Buf == NULL) {
    snprintf(why, cap, "out of memory for the %ux%u readback copy", (unsigned)desc.Width, (unsigned)desc.Height);
    goto out;
  }
  f->Pitch = (uint32_t)mp.RowPitch;
  f->ChromaOffset = (f->Yuy2 != 0) ? 0u : f->Pitch * desc.Height;
  f->W = desc.Width;
  f->H = desc.Height;
  snprintf(f->Detail, sizeof(f->Detail), "texture %ux%u subresource %u pitch %u", (unsigned)desc.Width,
           (unsigned)desc.Height, (unsigned)subres, (unsigned)f->Pitch);
  ok = 1;
out:
  if (ctx) ID3D11DeviceContext_Release(ctx);
  if (td) ID3D11Device_Release(td);
  if (st) ID3D11Texture2D_Release(st);
  return ok;
}

/* 系统内存样本读回：IMFMediaBuffer::Lock 的压平视图，行距取给定类型的 MF_MT_DEFAULT_STRIDE（没有时按宽
 * 度或两倍宽度），NV12 的色度从行距乘高度起。type 是这一帧所属的输出类型：MFT 的当前输出类型，或
 * Source Reader 的当前输出类型。 */
static int ReadSystemType(IMFMediaType *type, IMFSample *sample, PrbFrame *f, char *why, size_t cap)
{
  IMFMediaBuffer *mb = NULL;
  BYTE *p = NULL;
  DWORD len = 0u;
  UINT32 stride = 0u;
  UINT64 size = 0;
  UINT32 w = 0u, h = 0u;
  UINT rows;
  HRESULT hr;
  int ok = 0;

  if (type != NULL) {
    (void)IMFMediaType_GetUINT64(type, &MF_MT_FRAME_SIZE, &size);
    (void)IMFMediaType_GetUINT32(type, &MF_MT_DEFAULT_STRIDE, &stride);
    w = (UINT32)(size >> 32);
    h = (UINT32)(size & 0xFFFFFFFFu);
  }
  if (w == 0u || h == 0u) {
    snprintf(why, cap, "the output type has no MF_MT_FRAME_SIZE");
    return 0;
  }
  if (stride == 0u) stride = (f->Yuy2 != 0) ? 2u * w : w;
  rows = (f->Yuy2 != 0) ? h : (h + (h + 1u) / 2u);
  if (SUCCEEDED(IMFSample_GetBufferByIndex(sample, 0u, &mb)) && mb != NULL) {
    hr = IMFMediaBuffer_Lock(mb, &p, NULL, &len);
    if (FAILED(hr) || p == NULL) {
      f->FailHr = hr;
      snprintf(why, cap, "IMFMediaBuffer::Lock on the output sample failed (hr=0x%08lX)", (unsigned long)hr);
    } else if ((size_t)stride * rows > (size_t)len) {
      snprintf(why, cap, "the output sample holds %lu byte(s), less than the %ux%u %s frame at stride %lu",
               (unsigned long)len, (unsigned)w, (unsigned)h, f->Yuy2 != 0 ? "YUY2" : "NV12", (unsigned long)stride);
    } else {
      f->Buf = (uint8_t *)malloc((size_t)stride * rows);
      if (f->Buf == NULL) {
        snprintf(why, cap, "out of memory for the %ux%u readback copy", (unsigned)w, (unsigned)h);
      } else {
        memcpy(f->Buf, p, (size_t)stride * rows);
        f->Pitch = stride;
        f->ChromaOffset = (f->Yuy2 != 0) ? 0u : stride * h;
        snprintf(f->Detail, sizeof(f->Detail), "system memory %ux%u stride %lu length %lu", (unsigned)w, (unsigned)h,
                 (unsigned long)stride, (unsigned long)len);
        ok = 1;
      }
    }
    (void)IMFMediaBuffer_Unlock(mb);
    IMFMediaBuffer_Release(mb);
  } else {
    snprintf(why, cap, "the output sample has no buffer");
  }
  if (ok) {
    f->W = w;
    f->H = h;
  }
  f->HasDxgi = 0;
  f->OwnDevice = -1;
  return ok;
}

/* MFT 输出的系统内存样本读回：类型取 MFT 的当前输出类型。 */
static int ReadSystem(IMFTransform *mft, IMFSample *sample, PrbFrame *f, char *why, size_t cap)
{
  IMFMediaType *type = NULL;
  int ok;

  if (FAILED(IMFTransform_GetOutputCurrentType(mft, 0u, &type)) || type == NULL) {
    snprintf(why, cap, "the MFT's current output type is not available");
    return 0;
  }
  ok = ReadSystemType(type, sample, f, why, cap);
  IMFMediaType_Release(type);
  return ok;
}

/* 一帧输出读回：带 IMFDXGIBuffer 时读纹理，否则读系统内存。 */
static int ReadFrame(PrbDev *d, IMFSample *sample, PrbFrame *f, char *why, size_t cap)
{
  IMFMediaBuffer *mb = NULL;
  IMFDXGIBuffer *dxb = NULL;
  ID3D11Texture2D *tex = NULL;

  if (SUCCEEDED(IMFSample_GetBufferByIndex(sample, 0u, &mb)) && mb != NULL &&
      SUCCEEDED(IMFMediaBuffer_QueryInterface(mb, &IID_IMFDXGIBuffer, (void **)&dxb)) && dxb != NULL) {
    f->HasDxgi = 1;
    if (FAILED(IMFDXGIBuffer_GetResource(dxb, &IID_ID3D11Texture2D, (void **)&tex)) || tex == NULL) {
      snprintf(why, cap, "IMFDXGIBuffer::GetResource(ID3D11Texture2D) failed");
      IMFDXGIBuffer_Release(dxb);
      IMFMediaBuffer_Release(mb);
      return 0;
    }
    IMFDXGIBuffer_Release(dxb);
  }
  if (mb != NULL) IMFMediaBuffer_Release(mb);
  if (tex != NULL) {
    int ok = ReadTexture(d, sample, tex, f, why, cap);

    ID3D11Texture2D_Release(tex);
    return ok;
  }
  return ReadSystem(d->mft, sample, f, why, cap);
}

/* ---- WIC 参照的一帧缓存 ------------------------------------------------------------------------------ */

/* 同一张图的 WIC 参照只解一次：-frames 会把一张图送很多次。 */
static const VDVJ_IMAGE *g_RefImage;
static VPJ_REF g_Ref;
static int g_RefHave;

/* 取这张图的 WIC 参照：还没有时现解一次。回 1 = 有参照；0 = WIC 某一步失败，why 写原因。 */
static int GetRef(const VDVJ_IMAGE *img, const VPJ_REF **out, char *why, size_t cap)
{
  VPJ_REF ref;

  *out = &g_Ref;
  if (g_RefHave && g_RefImage == img) return 1;
  g_RefImage = NULL;
  g_RefHave = 0;
  VpjRefFree(&g_Ref);
  if (VpjWicDecode(img->Data, img->Bytes, &ref, why, cap) == 0) return 0;
  if (ref.W != img->Width || ref.H != img->Height) {
    snprintf(why, cap, "WIC reports %ux%u but SOF says %ux%u", (unsigned)ref.W, (unsigned)ref.H, (unsigned)img->Width,
             (unsigned)img->Height);
    VpjRefFree(&ref);
    return 0;
  }
  g_Ref = ref;
  g_RefImage = img;
  g_RefHave = 1;
  return 1;
}

/* ---- 一帧输出与 WIC 参照的判定 ---------------------------------------------------------------------- */

/* YUY2 的排法换成 NV12：亮度取偶数字节，色度取相邻两行的平均（4:2:2 换成 4:2:0）。宽高取参照的 W x H
 * （纹理可能比图像对齐得更大）。返回 malloc 的缓冲，调用者 free；失败时返回 NULL。 */
static uint8_t *Yuy2ToNv12(const PrbFrame *f, const VPJ_REF *ref, uint32_t *pitchOut)
{
  uint32_t pitch = 2u * ref->Cw;
  uint32_t x, y;
  uint8_t *out = (uint8_t *)malloc((size_t)pitch * (ref->H + ref->Ch));

  *pitchOut = pitch;
  if (out == NULL) return NULL;
  for (y = 0u; y < ref->H; y++)
    for (x = 0u; x < ref->W; x++) out[(size_t)y * pitch + x] = f->Buf[(size_t)y * f->Pitch + 2u * x];
  for (y = 0u; y < ref->Ch; y++) {
    uint32_t r0 = 2u * y;
    uint32_t r1 = (r0 + 1u < ref->H) ? r0 + 1u : r0;

    for (x = 0u; x < ref->Cw; x++) {
      const uint8_t *a0 = f->Buf + (size_t)r0 * f->Pitch + 4u * x;
      const uint8_t *a1 = f->Buf + (size_t)r1 * f->Pitch + 4u * x;

      out[(size_t)pitch * ref->H + (size_t)y * pitch + 2u * x] = (uint8_t)(((uint32_t)a0[1] + a1[1] + 1u) / 2u);
      out[(size_t)pitch * ref->H + (size_t)y * pitch + 2u * x + 1u] = (uint8_t)(((uint32_t)a0[3] + a1[3] + 1u) / 2u);
    }
  }
  return out;
}

/* 一帧输出与 WIC 参照比 PSNR：亮度与色度都不低于 40 dB 判通过；灰度图另要求色度的字节全为 0x80。照
 * vdecprobe_jpeg.h 的 VpjJudgeNv12 写一份（那一份在它的设备段里，纯逻辑段取不到）。色度取相邻两行平均与
 * 左上取样两种算法中较高的一个：硬件转 4:2:0 用哪种没有资料，两个读数都写进 INFO。返回 1 = 通过。 */
static int JudgeFrame(const char *name, const PrbFrame *f, const VPJ_REF *ref, char *why, size_t cap)
{
  const uint8_t *out = f->Buf;
  uint32_t pitch = f->Pitch, chromaOffset = f->ChromaOffset;
  uint8_t *converted = NULL;
  uint64_t count;
  double py;

  if (f->Yuy2 != 0) {
    converted = Yuy2ToNv12(f, ref, &pitch);
    if (converted == NULL) {
      snprintf(why, cap, "out of memory for the YUY2 to NV12 conversion");
      return 0;
    }
    out = converted;
    chromaOffset = pitch * ref->H;
  }
  count = (uint64_t)ref->W * ref->H;
  py = VpjPsnr(VpjSse(out, pitch, ref->Y, ref->W, ref->W, ref->H), count);
  if (ref->Gray != 0) {
    uint32_t x, y, bad = 0u;
    int ok;

    for (y = 0u; y < ref->Ch; y++)
      for (x = 0u; x < 2u * ref->Cw; x++)
        bad += (out[chromaOffset + (size_t)y * pitch + x] != 0x80u) ? 1u : 0u;
    printf("INFO %s: psnr y %.2f dB against WIC (8bppGray); chroma bytes not 0x80: %u\n", name, py, (unsigned)bad);
    ok = (py >= VPJ_PSNR_MIN && bad == 0u);
    if (!ok)
      snprintf(why, cap, "luma psnr %.2f dB (want >= %.0f) and %u chroma byte(s) not 0x80", py, VPJ_PSNR_MIN,
               (unsigned)bad);
    free(converted);
    return ok;
  }
  {
    uint8_t *cb = (uint8_t *)malloc((size_t)ref->Cw * ref->Ch);
    uint8_t *cr = (uint8_t *)malloc((size_t)ref->Cw * ref->Ch);
    uint64_t ccount = 2u * (uint64_t)ref->Cw * ref->Ch;
    double pavg, pdec, pc;
    uint32_t x, y;
    int ok;

    if (cb == NULL || cr == NULL) {
      free(cb);
      free(cr);
      free(converted);
      snprintf(why, cap, "out of memory for the chroma planes");
      return 0;
    }
    for (y = 0u; y < ref->Ch; y++)
      for (x = 0u; x < ref->Cw; x++) {
        cb[(size_t)y * ref->Cw + x] = out[chromaOffset + (size_t)y * pitch + 2u * x];
        cr[(size_t)y * ref->Cw + x] = out[chromaOffset + (size_t)y * pitch + 2u * x + 1u];
      }
    pavg = VpjPsnr(VpjSse(cb, ref->Cw, ref->CbAvg, ref->Cw, ref->Cw, ref->Ch) +
                       VpjSse(cr, ref->Cw, ref->CrAvg, ref->Cw, ref->Cw, ref->Ch),
                   ccount);
    pdec = VpjPsnr(VpjSse(cb, ref->Cw, ref->CbDec, ref->Cw, ref->Cw, ref->Ch) +
                       VpjSse(cr, ref->Cw, ref->CrDec, ref->Cw, ref->Cw, ref->Ch),
                   ccount);
    free(cb);
    free(cr);
    pc = (pavg > pdec) ? pavg : pdec;
    printf("INFO %s: psnr y %.2f dB, chroma %.2f dB (WIC chroma %ux%u averaged to 4:2:0) / %.2f dB (top-left "
           "sample)\n", name, py, pavg, (unsigned)ref->NativeCw, (unsigned)ref->NativeCh, pdec);
    ok = (py >= VPJ_PSNR_MIN && pc >= VPJ_PSNR_MIN);
    if (!ok) snprintf(why, cap, "psnr y %.2f dB, chroma %.2f dB (want both >= %.0f)", py, pc, VPJ_PSNR_MIN);
    free(converted);
    return ok;
  }
}

/* ---- 事件与解码循环 ---------------------------------------------------------------------------------- */

/* 一个工作项：一张图送 Repeat 次（只核首尾帧的 PSNR）；或者先送拒绝图再送 Follow 这张正常图、只期望一个
 * 输出。 */
typedef struct {
  char *Name;                /* TEST 行的名字；BuildItems 分配 */
  const VDVJ_IMAGE *Image;
  uint32_t Repeat;
  const VDVJ_IMAGE *Follow;  /* 非 NULL 时这是拒绝图那一项 */
} PrbItem;

/* 带 -tolerate-loss 时单次等事件的上限：自建设备还没有回来时本 MFT 停止要输入、由定时器每秒重试，这段时间
 * 没有事件是正常的，长短取决于 GPU 设备多久回来。上限比按进度计时的看门狗（PRB_LOOP_MS）短一个 PRB_EVENT_MS，
 * 好让超时仍由 WaitEvent 写出是哪一步没来，而不是被看门狗直接结束。 */
#define PRB_TDR_EVENT_MS (PRB_LOOP_MS - PRB_EVENT_MS)

/* 等一个事件，最多等 PRB_EVENT_MS（带 -tolerate-loss 时 PRB_TDR_EVENT_MS）。回 1 = 取到、0 = 期限内没有、
 * -1 = 取事件本身失败（why 写原因）。 */
static int WaitEvent(IMFMediaEventGenerator *gen, MediaEventType *type, HRESULT *status, char *why, size_t cap)
{
  ULONGLONG t0 = GetTickCount64();
  unsigned limit = g_TdrTolerate ? PRB_TDR_EVENT_MS : PRB_EVENT_MS;

  for (;;) {
    IMFMediaEvent *ev = NULL;
    HRESULT hr = IMFMediaEventGenerator_GetEvent(gen, MF_EVENT_FLAG_NO_WAIT, &ev);

    if (hr == MF_E_NO_EVENTS_AVAILABLE) {
      if (GetTickCount64() - t0 >= limit) {
        snprintf(why, cap, "the MFT sent no event within %u ms", limit);
        return 0;
      }
      Sleep(1);
      continue;
    }
    if (FAILED(hr)) {
      snprintf(why, cap, "IMFMediaEventGenerator::GetEvent failed (hr=0x%08lX)", (unsigned long)hr);
      return -1;
    }
    *type = MEUnknown;
    *status = S_OK;
    if (ev != NULL) {
      (void)IMFMediaEvent_GetType(ev, type);
      (void)IMFMediaEvent_GetStatus(ev, status);
      IMFMediaEvent_Release(ev);
    }
    return 1;
  }
}

/* 看门狗的阶段名换到"第 n 项：名字"，好让超时的行写出停在哪一项。带 -tolerate-loss 时这一项的期限此后随
 * 每一帧的进度重新起算（见 WatchProgress）。 */
static void WatchItem(unsigned index, const char *name)
{
  char stage[160];

  snprintf(stage, sizeof(stage), "item %u (%s)", index, name);
  snprintf(g_TdrStage, sizeof(g_TdrStage), "%s", stage);
  WatchStage(stage, PRB_LOOP_MS);
}

/* 送一帧：先等一个 METransformNeedInput（已经收到过时直接用掉），再 ProcessInput。回 1 = 送出。 */
static int SendOne(PrbDev *d, const PrbArgs *a, const VDVJ_IMAGE *img, uint32_t index, char *why, size_t cap)
{
  IMFSample *sample = NULL;
  MediaEventType type = MEUnknown;
  HRESULT status = S_OK, hr;

  if (g_NeedPending <= 0) {
    for (;;) {
      int w = WaitEvent(d->gen, &type, &status, why, cap);

      if (w <= 0) return 0;
      if (type == METransformNeedInput) {
        InterlockedIncrement(&g_NeedPending);
        break;
      }
      if (type == MEError && g_TdrTolerate) {
        /* 设备失效的 MEError：重建设备（有客户设备时）、发清空与开始流，再接着等需要输入。 */
        if (!TdrHandle(d, a, PRB_TDR_EV_ERROR, PRB_TDR_WAIT_INPUT, status, why, cap)) return 0;
        continue;
      }
      if (type == MEError) {
        snprintf(why, cap, "MEError from the MFT before frame %u (status=0x%08lX)", (unsigned)index,
                 (unsigned long)status);
        return 0;
      }
      snprintf(why, cap, "an unexpected event arrived while waiting for METransformNeedInput (type=%lu status=0x%08lX)",
               (unsigned long)type, (unsigned long)status);
      return 0;
    }
  }
  InterlockedDecrement(&g_NeedPending);
  hr = MakeSample(img, index, &sample);
  if (SUCCEEDED(hr)) hr = IMFTransform_ProcessInput(d->mft, 0u, sample, 0u);
  if (sample) IMFSample_Release(sample);
  if (FAILED(hr)) {
    snprintf(why, cap, "IMFTransform::ProcessInput of %s (%u byte(s), frame %u) failed (hr=0x%08lX)", img->Name,
             (unsigned)img->Bytes, (unsigned)index, (unsigned long)hr);
    return 0;
  }
  InterlockedIncrement(&g_FramesIn);
  WatchProgress();
  return 1;
}

/* 上一次打印的（子类型, 输入宽高）文本：只有实际与它不同时才打印 FORMATCHANGE。 */
static char g_LastFormat[64];

/* 重设输出类型：按 -out 那一种取可用类型，不可用或设不上时回落到第 0 项（NV12）。实际与上一次打印的
 * 不同时打印一行 FORMATCHANGE old=<子类型> <宽>x<高> new=<...>，宽高用输入的（判据写的是图从 1280x720 改
 * 为 227x149）。回 1 = 设上。 */
static int SetOutput(PrbDev *d, const PrbArgs *a, uint32_t inW, uint32_t inH, GUID *subOut, char *why, size_t cap)
{
  char want[64], got[64];
  IMFMediaType *t = NULL;
  GUID sub = GUID_NULL;
  DWORD index;
  HRESULT hr = MF_E_NO_MORE_TYPES;
  int attempt;

  snprintf(want, sizeof(want), "%s %ux%u", a->outYuy2 != 0 ? "YUY2" : "NV12", (unsigned)inW, (unsigned)inH);
  /* 请求的那一项与第 0 项各试一次：YUY2 只有 4:2:2 图、设备报 4:2:2 输出时可用，其余图回落 NV12。 */
  for (attempt = 0; attempt < 2; attempt++) {
    index = (attempt == 0 && a->outYuy2 != 0) ? 1u : 0u;

    hr = IMFTransform_GetOutputAvailableType(d->mft, 0u, index, &t);
    if (FAILED(hr) || t == NULL) {
      if (index == 0u) {
        snprintf(why, cap, "the MFT offers no output type after the input type was set (hr=0x%08lX)",
                 (unsigned long)hr);
        return 0;
      }
      printf("INFO the MFT does not offer the YUY2 output type (hr=0x%08lX); the NV12 output type is set instead\n",
             (unsigned long)hr);
      continue;
    }
    (void)IMFMediaType_GetGUID(t, &MF_MT_SUBTYPE, &sub);
    hr = IMFTransform_SetOutputType(d->mft, 0u, t, 0u);
    IMFMediaType_Release(t);
    t = NULL;
    if (SUCCEEDED(hr)) break;
    if (index != 0u) {
      printf("INFO the MFT rejected the %s output type (hr=0x%08lX); the NV12 output type is set instead\n",
             SubtypeName(&sub), (unsigned long)hr);
      continue;
    }
    snprintf(why, cap, "IMFTransform::SetOutputType(%s) failed (hr=0x%08lX)", SubtypeName(&sub), (unsigned long)hr);
    return 0;
  }
  if (FAILED(hr)) {
    snprintf(why, cap, "the MFT accepted no output type (hr=0x%08lX)", (unsigned long)hr);
    return 0;
  }
  snprintf(got, sizeof(got), "%s %ux%u", SubtypeName(&sub), (unsigned)inW, (unsigned)inH);
  if (g_LastFormat[0] != 0 && strcmp(g_LastFormat, got) != 0)
    printf("FORMATCHANGE old=%s new=%s\n", g_LastFormat, got);
  else if (strcmp(want, got) != 0)
    printf("FORMATCHANGE old=%s new=%s\n", want, got);
  snprintf(g_LastFormat, sizeof(g_LastFormat), "%s", got);
  printf("INFO output type %s %lux%lu (requested %s)\n", SubtypeName(&sub), (unsigned long)inW, (unsigned long)inH,
         a->outYuy2 != 0 ? "yuy2" : "nv12");
  *subOut = sub;
  return 1;
}

/* 首次协商：解锁、交设备管理器、设输入类型、按可用类型设输出类型、BEGIN_STREAMING 与 START_OF_STREAM。
 * 回 1 = 通过；2 = 别家显卡上 SetInputType 被拒（判 SKIP，判据只在本驱动的适配器上判）；0 = 失败。 */
static int Configure(PrbDev *d, const PrbArgs *a, const VDVJ_IMAGE *img, char *why, size_t cap)
{
  IMFAttributes *attrs = NULL;
  IMFMediaType *type = NULL;
  UINT32 async = 0;
  GUID sub = GUID_NULL;
  HRESULT hr;

  /* 硬件 MFT 是异步 MFT：解锁之前其余方法都返回 MF_E_TRANSFORM_ASYNC_LOCKED。 */
  hr = IMFTransform_GetAttributes(d->mft, &attrs);
  if (FAILED(hr) || attrs == NULL) {
    snprintf(why, cap, "IMFTransform::GetAttributes failed (hr=0x%08lX)", (unsigned long)hr);
    return 0;
  }
  (void)IMFAttributes_GetUINT32(attrs, &MF_TRANSFORM_ASYNC, &async);
  hr = async ? IMFAttributes_SetUINT32(attrs, &MF_TRANSFORM_ASYNC_UNLOCK, TRUE) : S_OK;
  IMFAttributes_Release(attrs);
  if (!async) {
    snprintf(why, cap, "MF_TRANSFORM_ASYNC is not set on this MFT; the probe drives asynchronous hardware MFTs only");
    return 0;
  }
  if (FAILED(hr)) {
    snprintf(why, cap, "setting MF_TRANSFORM_ASYNC_UNLOCK failed (hr=0x%08lX)", (unsigned long)hr);
    return 0;
  }
  hr = IMFTransform_QueryInterface(d->mft, &IID_IMFMediaEventGenerator, (void **)&d->gen);
  if (FAILED(hr) || d->gen == NULL) {
    snprintf(why, cap, "IMFTransform::QueryInterface(IID_IMFMediaEventGenerator) failed (hr=0x%08lX)",
             (unsigned long)hr);
    return 0;
  }
  if (d->mgr != NULL) {
    hr = IMFTransform_ProcessMessage(d->mft, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)d->mgr);
    if (FAILED(hr)) {
      snprintf(why, cap, "MFT_MESSAGE_SET_D3D_MANAGER with the d3d11 device manager was rejected (hr=0x%08lX)",
               (unsigned long)hr);
      return 0;
    }
    printf("MANAGER the MFT accepted the d3d11 device manager\n");
  } else {
    printf("MANAGER kind=none (MFT_MESSAGE_SET_D3D_MANAGER is not sent)\n");
  }
  hr = MakeInputType(img->Width, img->Height, &type);
  if (SUCCEEDED(hr)) hr = IMFTransform_SetInputType(d->mft, 0u, type, 0u);
  if (type) IMFMediaType_Release(type);
  if (FAILED(hr)) {
    printf("SETUP setinput hr=0x%08lX\n", (unsigned long)hr);
    if (!d->onOurAdapter) {
      snprintf(why, cap, "SetInputType(MJPG %ux%u) on a foreign adapter (vendor 0x%04X) returned hr=0x%08lX; the "
               "criterion applies to this driver's adapter only", (unsigned)img->Width, (unsigned)img->Height,
               (unsigned)d->desc[d->chosen].VendorId, (unsigned long)hr);
      return 2;
    }
    snprintf(why, cap, "IMFTransform::SetInputType(MJPG %ux%u) failed (hr=0x%08lX)", (unsigned)img->Width,
             (unsigned)img->Height, (unsigned long)hr);
    return 0;
  }
  if (!SetOutput(d, a, img->Width, img->Height, &sub, why, cap)) return 0;
  hr = IMFTransform_ProcessMessage(d->mft, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);
  if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(d->mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
  if (FAILED(hr)) {
    snprintf(why, cap, "BEGIN_STREAMING or START_OF_STREAM was rejected (hr=0x%08lX)", (unsigned long)hr);
    return 0;
  }
  return 1;
}

/* 从输出缓冲区取一帧：等 HaveOutput、ProcessOutput、读回、与参照比 PSNR。回 1 = 取到并比过；
 * 2 = 参照不可用或别家显卡上偏低（判 SKIP）；0 = 失败（why 写原因）。 */
static int TakeOne(PrbDev *d, const PrbArgs *a, const PrbItem *item, const VDVJ_IMAGE *judge, int judgeIt, char *why,
                   size_t cap)
{
  int round;

  for (round = 0; round < 8; round++) {
    MediaEventType type = MEUnknown;
    HRESULT status = S_OK, hr;
    MFT_OUTPUT_STREAM_INFO info;
    MFT_OUTPUT_DATA_BUFFER out;
    DWORD outStatus = 0u;
    IMFMediaType *cur = NULL;
    PrbFrame frame;
    const VPJ_REF *ref = NULL;
    GUID sub = a->outYuy2 != 0 ? MFVideoFormat_YUY2 : MFVideoFormat_NV12;
    char detail[600];
    int w;

    memset(&frame, 0, sizeof(frame));
    memset(&info, 0, sizeof(info));
    memset(&out, 0, sizeof(out));
    /* 先等一个 METransformHaveOutput；期间的 NeedInput 记下、留给下一帧。带 -tolerate-loss 时，丢失的两种
     * 情形按 PrbTdrDecide 处理：这一帧被丢掉（回来的 NeedInput 说明输出不会再来了），或者 MFT 报设备失效的
     * MEError（重建设备、清空并重新开始流之后接着送下一帧）。 */
    for (;;) {
      w = WaitEvent(d->gen, &type, &status, why, cap);
      if (w <= 0) return 0;
      if (type == METransformHaveOutput) break;
      if (type == METransformNeedInput && g_TdrTolerate) {
        if (!TdrHandle(d, a, PRB_TDR_EV_NEED_INPUT, PRB_TDR_WAIT_OUTPUT, status, why, cap)) return 0;
        InterlockedIncrement(&g_NeedPending);
        return PRB_TAKE_DROP;
      }
      if (type == METransformNeedInput) {
        InterlockedIncrement(&g_NeedPending);
        continue;
      }
      if (type == MEError && g_TdrTolerate) {
        if (!TdrHandle(d, a, PRB_TDR_EV_ERROR, PRB_TDR_WAIT_OUTPUT, status, why, cap)) return 0;
        return PRB_TAKE_DROP;
      }
      if (type == MEError) {
        snprintf(why, cap, "MEError from the MFT (status=0x%08lX, frames_in=%ld frames_out=%ld)",
                 (unsigned long)status, (long)g_FramesIn, (long)g_FramesOut);
        return 0;
      }
      if (type == METransformDrainComplete) {
        snprintf(why, cap, "the MFT drained before %s produced an output (frames_in=%ld frames_out=%ld)", item->Name,
                 (long)g_FramesIn, (long)g_FramesOut);
        return 0;
      }
      snprintf(why, cap, "an unexpected event arrived while waiting for METransformHaveOutput (type=%lu status=0x%08lX)",
               (unsigned long)type, (unsigned long)status);
      return 0;
    }
    hr = IMFTransform_GetOutputStreamInfo(d->mft, 0u, &info);
    if (FAILED(hr)) {
      snprintf(why, cap, "IMFTransform::GetOutputStreamInfo failed (hr=0x%08lX)", (unsigned long)hr);
      return 0;
    }
    if ((info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) == 0u) {
      /* MFT 不出样本时由本方给一个系统内存样本，大小按它报的 cbSize（没报时按 4096x4096 的 YUY2 上界）。 */
      IMFMediaBuffer *mb = NULL;

      hr = MFCreateSample(&out.pSample);
      if (SUCCEEDED(hr))
        hr = MFCreateMemoryBuffer(info.cbSize != 0u ? info.cbSize : (DWORD)(4096u * 4096u * 2u), &mb);
      if (SUCCEEDED(hr)) hr = IMFSample_AddBuffer(out.pSample, mb);
      if (mb) IMFMediaBuffer_Release(mb);
      if (FAILED(hr)) {
        if (out.pSample) IMFSample_Release(out.pSample);
        out.pSample = NULL;
        snprintf(why, cap, "an output sample of %lu byte(s) could not be created (hr=0x%08lX)",
                 (unsigned long)info.cbSize, (unsigned long)hr);
        return 0;
      }
    }
    if (SUCCEEDED(IMFTransform_GetOutputCurrentType(d->mft, 0u, &cur)) && cur != NULL) {
      (void)IMFMediaType_GetGUID(cur, &MF_MT_SUBTYPE, &sub);
      IMFMediaType_Release(cur);
    }
    frame.Yuy2 = IsEqualGUID(&sub, &MFVideoFormat_YUY2) ? 1 : 0;
    /* pdwStatus 是 [out] 参数，不能为空：传空时 MFT 回 E_POINTER、不交出样本。 */
    outStatus = 0u;
    hr = IMFTransform_ProcessOutput(d->mft, 0u, 1u, &out, &outStatus);
    if (out.pEvents) IMFCollection_Release(out.pEvents);
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
      /* 输出类型变了：按当前输入类型的尺寸重设一次，再把这一帧取回来。 */
      uint32_t w32 = 0u, h32 = 0u;
      IMFMediaType *in = NULL;

      if (out.pSample) IMFSample_Release(out.pSample);
      if (SUCCEEDED(IMFTransform_GetInputCurrentType(d->mft, 0u, &in)) && in != NULL) {
        UINT64 v = 0;

        (void)IMFMediaType_GetUINT64(in, &MF_MT_FRAME_SIZE, &v);
        w32 = (UINT32)(v >> 32);
        h32 = (UINT32)(v & 0xFFFFFFFFu);
        IMFMediaType_Release(in);
      }
      if (w32 == 0u || h32 == 0u) {
        w32 = judge->Width;
        h32 = judge->Height;
      }
      printf("INFO the MFT asked for a new output type at %ux%u\n", (unsigned)w32, (unsigned)h32);
      (void)SetOutput(d, a, w32, h32, &sub, why, cap);
      continue;
    }
    if (FAILED(hr) || out.pSample == NULL) {
      if (out.pSample) IMFSample_Release(out.pSample);
      snprintf(why, cap,
               "IMFTransform::ProcessOutput returned no sample (hr=0x%08lX, status=0x%08lX, buffer_status=0x%08lX, "
               "frames_in=%ld frames_out=%ld)",
               (unsigned long)hr, (unsigned long)outStatus, (unsigned long)out.dwStatus, (long)g_FramesIn,
               (long)g_FramesOut);
      return 0;
    }
    {
      int ok = ReadFrame(d, out.pSample, &frame, detail, sizeof(detail));

      IMFSample_Release(out.pSample);
      out.pSample = NULL;
      if (!ok && g_TdrTolerate) {
        /* 客户设备丢了：暂存纹理建不出来或 Map 失败，HRESULT 是四个 DXGI 设备失效码之一，或客户设备的
         * GetDeviceRemovedReason 回失败码。这一帧丢弃、重建设备，接着送下一帧。 */
        free(frame.Buf);
        if (!TdrHandle(d, a, PRB_TDR_EV_FAILURE, PRB_TDR_WAIT_OUTPUT, frame.FailHr, why, cap)) return 0;
        return PRB_TAKE_DROP;
      }
      if (!ok) {
        free(frame.Buf);
        snprintf(why, cap, "%s", detail);
        return 0;
      }
    }
    InterlockedIncrement(&g_FramesOut);
    WatchProgress();
    if (g_Tdr.firstKind != NULL) {
      /* 丢失之后的第一个输出：记下从第一次丢失到恢复的毫秒数。 */
      if (g_Tdr.outputsAfterLoss == 0) g_Tdr.gapMs = (long)(GetTickCount64() - g_Tdr.firstLossTick);
      g_Tdr.outputsAfterLoss++;
    }
    if (!judgeIt) {
      free(frame.Buf);
      return 1;
    }
    if (!GetRef(judge, &ref, detail, sizeof(detail))) {
      free(frame.Buf);
      printf("INFO %s: the WIC reference is not available: %s\n", item->Name, detail);
      snprintf(why, cap, "%s", detail);
      return 2;
    }
    printf("INFO %s: output=%s %s dxgi-buffer=%d own-device=%d\n", item->Name, SubtypeName(&sub), frame.Detail,
           frame.HasDxgi, frame.OwnDevice);
    {
      int ok = JudgeFrame(item->Name, &frame, ref, detail, sizeof(detail));

      if (g_TdrTolerate) {
        /* 末尾的判定要看最后一帧与参照比过没有（见 PrbTdrJudge）。 */
        g_Tdr.lastJudgeOk = (ok != 0) ? 1 : 0;
        snprintf(g_Tdr.lastJudge, sizeof(g_Tdr.lastJudge), "%s", ok ? "" : detail);
      }
      free(frame.Buf);
      if (!ok) {
        if (!d->onOurAdapter) {
          snprintf(why, cap, "%s (inconclusive on a foreign adapter, vendor 0x%04X)", detail,
                   (unsigned)d->desc[d->chosen].VendorId);
          return 2;
        }
        snprintf(why, cap, "%s", detail);
        return 0;
      }
    }
    return 1;
  }
  snprintf(why, cap, "the MFT asked for a new output type 8 times for one frame");
  return 0;
}

/* 换输入尺寸：MFT 支持动态格式变化（异步 MFT 必须支持），客户端可以在流化中设新的输入类型；设完重设输出
 * 类型，由 SetOutput 打印 FORMATCHANGE 那一行。回 1 = 换好。 */
static int Renegotiate(PrbDev *d, const PrbArgs *a, uint32_t w, uint32_t h, char *why, size_t cap)
{
  IMFMediaType *type = NULL;
  GUID sub = GUID_NULL;
  HRESULT hr;

  printf("INFO the input type changes to MJPG %ux%u\n", (unsigned)w, (unsigned)h);
  hr = MakeInputType(w, h, &type);
  if (SUCCEEDED(hr)) hr = IMFTransform_SetInputType(d->mft, 0u, type, 0u);
  if (type) IMFMediaType_Release(type);
  if (FAILED(hr)) {
    snprintf(why, cap, "IMFTransform::SetInputType(MJPG %ux%u) during streaming failed (hr=0x%08lX)", (unsigned)w,
             (unsigned)h, (unsigned long)hr);
    return 0;
  }
  if (!SetOutput(d, a, w, h, &sub, why, cap)) return 0;
  return 1;
}

/* 一项失败的结论：在别家显卡上记 SKIP（判据只在本驱动的适配器上判），否则记 FAIL。 */
static int FailResult(const PrbDev *d)
{
  return d->onOurAdapter ? PRB_FAIL : PRB_SKIP;
}

/* 运行一个工作项：送帧、取帧、判定，写一行 TEST。回 1 = 这一项通过、继续下一项；2 = 这一项记 SKIP、后面的
 * 项也不再运行；0 = FAIL（这一项已写 FAIL 行，why 写原因）。 */
static int RunItem(PrbDev *d, const PrbArgs *a, const PrbItem *item, unsigned index, uint32_t *lastW, uint32_t *lastH,
                   char *why, size_t cap)
{
  char detail[600];
  uint32_t i, sent = 0u;

  WatchItem(index, item->Name);
  if (item->Follow != NULL) {
    /* 拒绝图：先按当前的输入类型送它（它会被丢帧，尺寸不参与协商），再换到正常图的尺寸送一张，只有一次
     * 输出，且与那张正常图比 PSNR。 */
    if (!SendOne(d, a, item->Image, 0u, why, cap)) {
      TestItem(item->Name, FailResult(d), why);
      return FailResult(d) == PRB_FAIL ? 0 : 2;
    }
    if (item->Follow->Width != *lastW || item->Follow->Height != *lastH) {
      if (!Renegotiate(d, a, item->Follow->Width, item->Follow->Height, why, cap)) {
        TestItem(item->Name, FailResult(d), why);
        return FailResult(d) == PRB_FAIL ? 0 : 2;
      }
      *lastW = item->Follow->Width;
      *lastH = item->Follow->Height;
    }
    if (!SendOne(d, a, item->Follow, 1u, why, cap)) {
      TestItem(item->Name, FailResult(d), why);
      return FailResult(d) == PRB_FAIL ? 0 : 2;
    }
    i = (uint32_t)TakeOne(d, a, item, item->Follow, 1, detail, sizeof(detail));
    TestItem(item->Name, (int)i, detail);
    if (i == 2) return 2;
    if (i == 0) {
      snprintf(why, cap, "%s", detail);
      return 0;
    }
    return 1;
  }
  for (i = 0; i < item->Repeat && PrbTdrKeepSending(g_TdrTolerate, g_Tdr.outputsAfterLoss); i++) {
    /* 带 -tolerate-loss 时每一帧都与参照比：丢失之后的最后一帧就是末尾判定要看的那一帧（见 PrbTdrJudge）。
     * 不带时仍只比首尾两帧。 */
    int judge = (g_TdrTolerate || i == 0u || i + 1u == item->Repeat) ? 1 : 0;
    int r;

    if (item->Image->Width != *lastW || item->Image->Height != *lastH) {
      /* 换图前先设新的输入类型：动态格式变化允许在流化中改输入类型，输出类型随后由 SetOutput 换上。 */
      if (!Renegotiate(d, a, item->Image->Width, item->Image->Height, why, cap)) {
        TestItem(item->Name, FailResult(d), why);
        return FailResult(d) == PRB_FAIL ? 0 : 2;
      }
      *lastW = item->Image->Width;
      *lastH = item->Image->Height;
    }
    if (!SendOne(d, a, item->Image, i, why, cap)) {
      TestItem(item->Name, FailResult(d), why);
      return FailResult(d) == PRB_FAIL ? 0 : 2;
    }
    sent++;
    r = TakeOne(d, a, item, item->Image, judge, detail, sizeof(detail));
    if (r == PRB_TAKE_DROP) continue; /* 这一帧已经按丢帧记账，接着送下一帧 */
    if (r == 0 && !d->onOurAdapter) {
      /* 别家显卡上等不到事件、读不回输出或 PSNR 偏低：记 SKIP，后面的项也不再运行。 */
      TestItem(item->Name, PRB_SKIP, detail);
      snprintf(why, cap, "%s", detail);
      return 2;
    }
    if (r != 1) {
      TestItem(item->Name, r, detail);
      if (r == 0) snprintf(why, cap, "%s", detail);
      return r;
    }
  }
  if (item->Repeat > 1u) {
    if (g_TdrTolerate)
      printf("INFO %s: %u of %u frame(s) sent, %ld taken after the first loss (the run stops at %u), %ld dropped by "
             "the loss tolerance, every taken frame was compared\n", item->Name, (unsigned)sent,
             (unsigned)item->Repeat, g_Tdr.outputsAfterLoss, (unsigned)PRB_TDR_AFTER_FRAMES, g_Tdr.dropped);
    else
      printf("INFO %s: %u frame(s) sent and taken, the first and the last were compared\n", item->Name,
             (unsigned)item->Repeat);
  }
  TestItem(item->Name, PRB_PASS, NULL);
  return 1;
}

/* 排空：END_OF_STREAM 与 COMMAND_DRAIN，等 DrainComplete；期间到达的输出正常取（不应有）。回 1 = 排空
 * 完成。 */
static int Drain(PrbDev *d, char *why, size_t cap)
{
  HRESULT hr;

  hr = IMFTransform_ProcessMessage(d->mft, MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0u);
  if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(d->mft, MFT_MESSAGE_COMMAND_DRAIN, 0u);
  if (FAILED(hr)) {
    snprintf(why, cap, "END_OF_STREAM or COMMAND_DRAIN was rejected (hr=0x%08lX)", (unsigned long)hr);
    return 0;
  }
  WatchStage("the drain", PRB_LOOP_MS);
  for (;;) {
    MediaEventType type = MEUnknown;
    HRESULT status = S_OK;
    int w = WaitEvent(d->gen, &type, &status, why, cap);

    if (w <= 0) return 0;
    if (type == METransformDrainComplete) {
      printf("INFO the MFT drained after %ld frame(s) in and %ld out\n", (long)g_FramesIn, (long)g_FramesOut);
      return 1;
    }
    if (type == METransformNeedInput) {
      InterlockedIncrement(&g_NeedPending);
      continue;
    }
    if (type == MEError) {
      snprintf(why, cap, "MEError from the MFT during the drain (status=0x%08lX)", (unsigned long)status);
      return 0;
    }
    if (type == METransformHaveOutput) {
      MFT_OUTPUT_DATA_BUFFER out;
      DWORD outStatus = 0u;

      memset(&out, 0, sizeof(out));
      hr = IMFTransform_ProcessOutput(d->mft, 0u, 1u, &out, &outStatus);
      if (out.pEvents) IMFCollection_Release(out.pEvents);
      if (out.pSample) IMFSample_Release(out.pSample);
      if (FAILED(hr)) {
        snprintf(why, cap,
                 "IMFTransform::ProcessOutput during the drain failed (hr=0x%08lX, status=0x%08lX, "
                 "buffer_status=0x%08lX)", (unsigned long)hr, (unsigned long)outStatus, (unsigned long)out.dwStatus);
        return 0;
      }
      InterlockedIncrement(&g_FramesOut);
      continue;
    }
    snprintf(why, cap, "an unexpected event arrived during the drain (type=%lu status=0x%08lX)", (unsigned long)type,
             (unsigned long)status);
    return 0;
  }
}

/* ---- list -------------------------------------------------------------------------------------------- */

static int g_Enumerations;
static int g_MftLines;

/* 读一个字符串属性；没有时返回 NULL。调用者 CoTaskMemFree。 */
static WCHAR *GetStr(IMFAttributes *a, REFGUID key)
{
  WCHAR *s = NULL;
  UINT32 len = 0;

  if (FAILED(IMFAttributes_GetAllocatedString(a, key, &s, &len))) return NULL;
  return s;
}

/* 读一个 UINT32 属性写成十进制；没有时写 "absent"。hex 为真时写成 0x 十六进制。 */
static const char *U32Str(IMFAttributes *a, REFGUID key, BOOL hex, char *buf, size_t cb)
{
  UINT32 v = 0;

  if (FAILED(IMFAttributes_GetUINT32(a, key, &v))) return "absent";
  snprintf(buf, cb, hex ? "0x%X" : "%u", v);
  return buf;
}

/* 激活一个结果并写一行 activate hr=；最后 ShutdownObject。不设解锁，因此不会开始解码。 */
static void ActivateOne(IMFActivate *act)
{
  IMFTransform *mft = NULL;
  HRESULT hr = IMFActivate_ActivateObject(act, &IID_IMFTransform, (void **)&mft);

  printf("  activate hr=0x%08lX\n", (unsigned long)hr);
  if (mft) IMFTransform_Release(mft);
  (void)IMFActivate_ShutdownObject(act);
}

/* 打印一个结果行。回 1 = 这一项是本 MFT（按 CLSID 或友好名认）。 */
static BOOL PrintOne(const char *fn, UINT32 flags, const char *adapter, const char *filter, UINT32 idx,
                     IMFActivate *act, BOOL activate)
{
  IMFAttributes *a = (IMFAttributes *)act;
  WCHAR *name = GetStr(a, &MFT_FRIENDLY_NAME_Attribute);
  WCHAR *vendor = GetStr(a, &MFT_ENUM_HARDWARE_VENDOR_ID_Attribute);
  WCHAR *url = GetStr(a, &MFT_ENUM_HARDWARE_URL_Attribute);
  GUID clsid = GUID_NULL;
  BOOL haveClsid = SUCCEEDED(IMFAttributes_GetGUID(a, &MFT_TRANSFORM_CLSID_Attribute, &clsid));
  LUID luid;
  UINT32 luidSize = 0;
  BOOL haveLuid = SUCCEEDED(IMFAttributes_GetBlob(a, &MFT_ENUM_ADAPTER_LUID, (UINT8 *)&luid, sizeof(luid), &luidSize)) &&
                  luidSize == sizeof(luid);
  char nb[256], cb[64], vb[128], ub[512], mb[16], lb[32], fb[16];
  BOOL isOurs = (haveClsid && IsEqualGUID(&clsid, &MjrClsid)) || (name != NULL && wcscmp(name, MJR_FRIENDLY_NAME) == 0);

  if (haveLuid) snprintf(lb, sizeof(lb), "%08lX:%08lX", (unsigned long)luid.HighPart, (unsigned long)luid.LowPart);
  printf("%s flags=0x%X adapter=%s filter=%s idx=%u name=\"%s\" clsid=%s vendor=%s url=\"%s\" merit=%s luid=%s "
         "tflags=%s%s\n",
         fn, flags, adapter, filter, idx, U8(name, nb, sizeof(nb)), haveClsid ? GuidStr(&clsid, cb, sizeof(cb)) : "-",
         U8(vendor, vb, sizeof(vb)), U8(url, ub, sizeof(ub)),
         U32Str(a, &MFT_CODEC_MERIT_Attribute, FALSE, mb, sizeof(mb)), haveLuid ? lb : "absent",
         U32Str(a, &MF_TRANSFORM_FLAGS_Attribute, TRUE, fb, sizeof(fb)), isOurs ? " OURS" : "");
  g_MftLines++;
  if (activate) ActivateOne(act);
  CoTaskMemFree(name);
  CoTaskMemFree(vendor);
  CoTaskMemFree(url);
  return isOurs;
}

/* list 的一组枚举：filter 是写进输出行的名字；in、out 为真时按输入 {视频, MJPG}、输出 {视频, NV12}
 * 过滤；adapterOnly 为真的几组只在按适配器枚举（MFTEnum2）时运行。
 * - in（0x4 与 0x44）：应用的常见写法，-enum 用 0x44 一组。
 * - null：两个方向都不给类型，看输入类型的匹配是否排除本 MFT。
 * - out：只给输出 NV12，看按输出类型能否找到。
 * - in-all：输入 MJPG 加 MFT_ENUM_FLAG_ALL（0x3F：同步、异步、硬件、需解锁、本进程注册、仅转码，不排序），
 *   放开全部"缺省排除"一类的标志 [SDK: um\mfapi.h 的 _MFT_ENUM_FLAG]。
 * 后三组用来在一次运行里分开类型过滤、标志过滤与注册内容三种原因。 */
typedef struct PrbEnumCase {
  const char *filter;
  UINT32 flags;
  BOOL in;
  BOOL out;
  BOOL adapterOnly;
} PrbEnumCase;

static const PrbEnumCase PrbEnumCases[] = {
  {"in", MFT_ENUM_FLAG_HARDWARE, TRUE, FALSE, FALSE},
  {"in", MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, TRUE, FALSE, FALSE},
  {"null", MFT_ENUM_FLAG_HARDWARE, FALSE, FALSE, TRUE},
  {"out", MFT_ENUM_FLAG_HARDWARE, FALSE, TRUE, TRUE},
  {"in-all", MFT_ENUM_FLAG_ALL, TRUE, FALSE, TRUE},
};

/* 一次枚举：luid 为 NULL 时用 MFTEnumEx，否则用 MFTEnum2 带 MFT_ENUM_ADAPTER_LUID。回本 MFT 在结果里的
 * 序号，不在时 -1。 */
static int RunEnum(const PrbEnumCase *c, const LUID *luid, BOOL activate)
{
  IMFActivate **acts = NULL;
  UINT32 n = 0, i;
  int ours = -1;
  char adapter[32] = "-";
  const char *fn = luid ? "MFTEnum2" : "MFTEnumEx";
  MFT_REGISTER_TYPE_INFO inType, outTypes[MJR_OUTPUT_TYPE_COUNT];
  HRESULT hr;

  MjrFillInputTypes(&inType);
  MjrFillOutputTypes(outTypes); /* 第一项是 NV12 */
  if (luid)
    snprintf(adapter, sizeof(adapter), "%08lX:%08lX", (unsigned long)luid->HighPart, (unsigned long)luid->LowPart);
  hr = EnumDecoders(c->flags, luid, c->in ? &inType : NULL, c->out ? &outTypes[0] : NULL, &acts, &n);
  g_Enumerations++;
  if (SUCCEEDED(hr)) {
    for (i = 0; i < n; i++) {
      if (PrintOne(fn, c->flags, adapter, c->filter, i, acts[i], activate) && ours < 0) ours = (int)i;
      IMFActivate_Release(acts[i]);
    }
    CoTaskMemFree(acts);
  }
  printf("SUMMARY %s flags=0x%X adapter=%s filter=%s count=%u hr=0x%08lX\n", fn, c->flags, adapter, c->filter, n,
         (unsigned long)hr);
  return ours;
}

/* list 子命令：MFTEnumEx 两组（输入 MJPG），再对每个 DXGI 适配器用 MFTEnum2 运行 PrbEnumCases 的五组。 */
static int CmdList(const PrbArgs *a)
{
  IDXGIFactory1 *factory = NULL;
  IDXGIAdapter1 *ad = NULL;
  LUID luids[ADPICK_MAX_ADAPTERS];
  UINT nAd = 0, i, k;
  HRESULT hr;

  for (k = 0; k < ARRAYSIZE(PrbEnumCases); k++)
    if (!PrbEnumCases[k].adapterOnly) (void)RunEnum(&PrbEnumCases[k], NULL, a->activate);
  hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
  if (FAILED(hr)) {
    printf("ADAPTERS CreateDXGIFactory1 hr=0x%08lX\n", (unsigned long)hr);
  } else {
    while (nAd < ARRAYSIZE(luids) && IDXGIFactory1_EnumAdapters1(factory, nAd, &ad) == S_OK) {
      DXGI_ADAPTER_DESC1 d;
      char db[256];

      if (SUCCEEDED(IDXGIAdapter1_GetDesc1(ad, &d))) {
        luids[nAd] = d.AdapterLuid;
        printf("ADAPTER index=%u vendor=0x%04X luid=%08lX:%08lX desc=\"%s\"\n", nAd, (unsigned)d.VendorId,
               (unsigned long)d.AdapterLuid.HighPart, (unsigned long)d.AdapterLuid.LowPart,
               U8(d.Description, db, sizeof(db)));
      }
      IDXGIAdapter1_Release(ad);
      nAd++;
    }
    IDXGIFactory1_Release(factory);
  }
  for (i = 0; i < nAd; i++)
    for (k = 0; k < ARRAYSIZE(PrbEnumCases); k++) (void)RunEnum(&PrbEnumCases[k], &luids[i], a->activate);
  printf("RESULT: %d enumeration(s), %d MFT line(s)\n", g_Enumerations, g_MftLines);
  printf("mjpgprobe: PASS (mode=list enumerations=%d mfts=%d)\n", g_Enumerations, g_MftLines);
  return 0;
}

/* ---- 释放 -------------------------------------------------------------------------------------------- */

static void PrbRelease(PrbDev *d)
{
  UINT i;

  if (d->gen) IMFMediaEventGenerator_Release(d->gen);
  if (d->mft) {
    /* 关闭之后再放对象：Shutdown 关掉事件队列，之后除 GetShutdownStatus 外的方法返回 MF_E_SHUTDOWN。 */
    IMFShutdown *sd = NULL;

    if (SUCCEEDED(IMFTransform_QueryInterface(d->mft, &IID_IMFShutdown, (void **)&sd)) && sd != NULL) {
      (void)IMFShutdown_Shutdown(sd);
      IMFShutdown_Release(sd);
    }
    IMFTransform_Release(d->mft);
  }
  if (d->mgr) IMFDXGIDeviceManager_Release(d->mgr);
  if (d->dev) ID3D11Device_Release(d->dev);
  for (i = 0; i < d->adapterCount; i++) IDXGIAdapter1_Release(d->adapters[i]);
  if (d->factory) IDXGIFactory1_Release(d->factory);
}

/* MFT 的对象可能在最后一次 Release 之后仍引用 DLL 的代码。因此在 MFShutdown 之后、且 DLL 的
 * DllCanUnloadNow 返回 S_OK 时才卸载；否则留给进程退出。 */
static void UnloadDll(HMODULE dll)
{
  typedef HRESULT(STDAPICALLTYPE * PFN_CAN_UNLOAD)(void);
  PFN_CAN_UNLOAD fn;

  if (!dll) return;
  fn = (PFN_CAN_UNLOAD)(void *)GetProcAddress(dll, "DllCanUnloadNow");
  if (fn && fn() == S_OK) FreeLibrary(dll);
}

/* ---- 解码模式的全程 ---------------------------------------------------------------------------------- */

/* 排好工作项。-image all 是先十张解码图、后四张拒绝图（拒绝图后面各跟一张 jpeg-testorig）；-sizechange
 * 是固定两张；其余是选定的一张图送 -frames 次（拒绝图那一张只送一次、后面跟一张正常图）。 */
static int BuildItems(const PrbArgs *a, PrbItem *items, size_t cap, const VDVJ_IMAGE **firstImage, size_t *count,
                      char *why, size_t cap2)
{
  size_t n = 0;
  uint32_t i;

  memset(items, 0, sizeof(PrbItem) * cap);
  if (a->sizeChange) {
    const VDVJ_IMAGE *ticket = FindImage("jpeg-ticket267");
    const VDVJ_IMAGE *orig = FindImage("jpeg-testorig");

    if (ticket == NULL || orig == NULL) {
      snprintf(why, cap2, "-sizechange needs the images jpeg-ticket267 and jpeg-testorig in "
               "vdecprobe_jpeg_vectors.h");
      return 0;
    }
    items[0].Name = _strdup("sizechange-jpeg-ticket267");
    items[0].Image = ticket;
    items[0].Repeat = 1u;
    items[1].Name = _strdup("sizechange-jpeg-testorig");
    items[1].Image = orig;
    items[1].Repeat = 1u;
    if (items[0].Name == NULL || items[1].Name == NULL) {
      snprintf(why, cap2, "out of memory for the test names");
      return 0;
    }
    *firstImage = ticket;
    *count = 2u;
    return 1;
  }
  if (strcmp(a->imageName, "all") == 0) {
    for (i = 0u; i < VDVJ_DECODE_COUNT; i++) {
      char name[96];

      if (n + 1u >= cap) {
        snprintf(why, cap2, "the item buffer (%u) is too small for %u decode and %u reject image(s)", (unsigned)cap,
                 (unsigned)VDVJ_DECODE_COUNT, (unsigned)VDVJ_REJECT_COUNT);
        return 0;
      }
      snprintf(name, sizeof(name), "decode-%s", k_vdvj_decode[i].Name);
      items[n].Name = _strdup(name);
      items[n].Image = &k_vdvj_decode[i];
      items[n].Repeat = 1u;
      n++;
    }
    for (i = 0u; i < VDVJ_REJECT_COUNT; i++) {
      char name[96];

      if (n + 1u >= cap) {
        snprintf(why, cap2, "the item buffer (%u) is too small for %u decode and %u reject image(s)", (unsigned)cap,
                 (unsigned)VDVJ_DECODE_COUNT, (unsigned)VDVJ_REJECT_COUNT);
        return 0;
      }
      RejectTestName(&k_vdvj_reject[i], name, sizeof(name));
      items[n].Name = _strdup(name);
      items[n].Image = &k_vdvj_reject[i];
      items[n].Repeat = 1u;
      items[n].Follow = FindImage("jpeg-testorig");
      if (items[n].Follow == NULL) {
        snprintf(why, cap2, "the follow image jpeg-testorig is missing from vdecprobe_jpeg_vectors.h");
        return 0;
      }
      n++;
    }
    for (i = 0u; i < n; i++) {
      if (items[i].Name == NULL) {
        snprintf(why, cap2, "out of memory for the test names");
        return 0;
      }
    }
    *firstImage = &k_vdvj_decode[0];
    *count = n;
    return 1;
  }
  {
    const VDVJ_IMAGE *img = FindImage(a->imageName);

    if (img == NULL) {
      snprintf(why, cap2, "-image '%s' is not a built-in decode or reject image; try 'all'", a->imageName);
      return 0;
    }
    if (img->Reason != NULL) {
      char name[96];

      RejectTestName(img, name, sizeof(name));
      items[0].Name = _strdup(name);
      items[0].Image = img;
      items[0].Repeat = 1u;
      items[0].Follow = FindImage("jpeg-testorig");
      if (items[0].Follow == NULL) {
        snprintf(why, cap2, "the follow image jpeg-testorig is missing from vdecprobe_jpeg_vectors.h");
        return 0;
      }
    } else {
      char name[96];

      snprintf(name, sizeof(name), "decode-%s", img->Name);
      items[0].Name = _strdup(name);
      items[0].Image = img;
      items[0].Repeat = (a->frames != 0u) ? a->frames : 1u;
    }
    if (items[0].Name == NULL) {
      snprintf(why, cap2, "out of memory for the test name");
      return 0;
    }
    *firstImage = img;
    *count = 1u;
    return 1;
  }
}

/* 一个工作项期望的输出数：拒绝图那一项只有一个，其余按送的次数。 */
static uint32_t ItemOutputs(const PrbItem *item)
{
  return (item->Follow != NULL) ? 1u : item->Repeat;
}

/* 释放工作项的名字。 */
static void FreeItems(PrbItem *items, size_t cap)
{
  size_t i;

  for (i = 0; i < cap; i++) free(items[i].Name);
}

/* 进程级的启动：看门狗、COM 与 Media Foundation。回 1 = 可以运行；*why 写原因。 */
static int StartProbe(char *why, size_t cap)
{
  HRESULT hr;

  WatchStart();
  hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
  if (FAILED(hr)) {
    snprintf(why, cap, "CoInitializeEx failed (hr=0x%08lX)", (unsigned long)hr);
    return 0;
  }
  hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
  if (FAILED(hr)) {
    snprintf(why, cap, "MFStartup failed (hr=0x%08lX)", (unsigned long)hr);
    CoUninitialize();
    return 0;
  }
  return 1;
}

/* 末行：没有失败项时写 PASS，否则写第一处原因。 */
static int FinishProbe(void)
{
  if (g_Fails == 0) {
    printf("mjpgprobe: PASS (tests=%d fail=0 skip=%d)\n", g_Tests, g_Skips);
    return 0;
  }
  printf("mjpgprobe: FAIL (%s)\n", g_FirstFail[0] ? g_FirstFail : (g_Why[0] ? g_Why : "unknown"));
  return 1;
}

static int RunDecode(const PrbArgs *a)
{
  PrbDev d;
  PrbItem items[VDVJ_DECODE_COUNT + VDVJ_REJECT_COUNT + 4u];
  const VDVJ_IMAGE *firstImage = NULL;
  size_t count = 0, index;
  uint32_t lastW = 0u, lastH = 0u, expected = 0u;
  char why[600];
  int configured = 0;
  int ran = 0;
  int skipped = 0;

  memset(&d, 0, sizeof(d));
  memset(items, 0, sizeof(items));
  d.chosen = -1;
  g_TdrTolerate = a->tolerateLoss;

  if (!StartProbe(why, sizeof(why))) {
    printf("mjpgprobe: FAIL (%s)\n", why);
    if (g_WatchDone) SetEvent(g_WatchDone);
    return 1;
  }
  if (a->tolerateLoss)
    printf("INFO the loss tolerance is on: a frame the MFT drops is counted, a lost client device is rebuilt, and "
           "TEST tdr-recover judges the run\n");
  if (!SelectAdapter(&d, a)) {
    TestItem("setup", PRB_FAIL, g_Why);
    goto done;
  }
  if (a->manager == PRB_MGR_D3D11) {
    if (!MakeManager(&d)) {
      TestItem("setup", PRB_FAIL, g_Why);
      goto done;
    }
  } else {
    printf("MANAGER kind=none (no d3d11 device is built and no device manager is handed to the MFT)\n");
  }
  if (!(a->useEnum ? ActivateEnum(&d) : ActivateDll(&d, a))) {
    TestItem("setup", PRB_FAIL, g_Why);
    goto done;
  }
  if (!BuildItems(a, items, ARRAYSIZE(items), &firstImage, &count, why, sizeof(why))) {
    TestItem("setup", PRB_FAIL, why);
    goto done;
  }
  {
    int r = Configure(&d, a, firstImage, why, sizeof(why));

    if (r == 2) {
      /* 别家显卡上 SetInputType 被拒：每一张图都记 SKIP，不判失败。 */
      printf("INFO every item is skipped: %s\n", why);
      for (index = 0; index < count; index++) TestItem(items[index].Name, PRB_SKIP, why);
      if (a->tolerateLoss) TestItem("tdr-recover", PRB_SKIP, why);
      configured = 1;
      goto finish;
    }
    if (r == 0) {
      TestItem("setup", PRB_FAIL, why);
      if (!g_Why[0]) (void)Why("%s", why);
      goto finish;
    }
    configured = 1;
  }
  lastW = firstImage->Width;
  lastH = firstImage->Height;
  for (index = 0; index < count; index++) {
    char detail[600];
    int r;

    expected += ItemOutputs(&items[index]);
    r = RunItem(&d, a, &items[index], (unsigned)index + 1u, &lastW, &lastH, detail, sizeof(detail));
    if (r == 2) {
      /* 别家显卡上读不到或偏低：后面的项也不再运行，排空与帧数核对一并略过（MFT 没有被真正运行起来）。 */
      printf("INFO the remaining item(s) are skipped: %s\n", detail);
      for (index++; index < count; index++) TestItem(items[index].Name, PRB_SKIP, detail);
      skipped = 1;
      break;
    }
    if (r == 0) {
      printf("INFO the remaining item(s) are not run: %s\n", detail);
      if (!g_Why[0]) (void)Why("%s", detail);
      break;
    }
    ran = 1;
    if (index + 1u == count) ran = 2; /* 全部运行完 */
  }
  if (!skipped) {
    char detail[600];
    int ok;

    ok = Drain(&d, detail, sizeof(detail));
    TestItem("drain", ok ? PRB_PASS : PRB_FAIL, detail);
    if (!ok && !g_Why[0]) (void)Why("%s", detail);
    if (!ok) ran = 1; /* 排空失败时不再核对帧数 */
  } else if (a->tolerateLoss) {
    /* 别家显卡上这一项记 SKIP：丢失判定同样没有在真正的适配器上判过。 */
    TestItem("tdr-recover", PRB_SKIP, g_Why);
  }
finish:
  /* 送入与取出的帧数与期望比一次：拒绝图那一帧不该有输出，多出或少一个都在这里露出来。带 -tolerate-loss 时
   * 丢掉的帧不产生输出，按"取回数加丢弃数等于送入数"判。 */
  if (configured != 0 && ran == 2 && !skipped) {
    char detail[256];
    int in = (int)InterlockedCompareExchange(&g_FramesIn, 0, 0);
    int out = (int)InterlockedCompareExchange(&g_FramesOut, 0, 0);

    if (a->tolerateLoss) {
      snprintf(detail, sizeof(detail), "frames_in=%d frames_out=%d dropped=%ld (want in == out + dropped)",
               in, out, g_Tdr.dropped);
      TestItem("counts", (long)in == (long)out + g_Tdr.dropped ? PRB_PASS : PRB_FAIL, detail);
      if ((long)in != (long)out + g_Tdr.dropped && !g_Why[0]) (void)Why("%s", detail);
      TdrReport();
    } else {
      snprintf(detail, sizeof(detail), "frames_in=%d frames_out=%d expected_out=%u", in, out, (unsigned)expected);
      TestItem("counts", out == (int)expected ? PRB_PASS : PRB_FAIL, detail);
      if (out != (int)expected && !g_Why[0]) (void)Why("%s", detail);
    }
  }
done:
  WatchStage("cleanup", PRB_LOOP_MS);
  PrbRelease(&d);
  MFShutdown();
  UnloadDll(d.dll);
  CoUninitialize();
  if (g_WatchDone) SetEvent(g_WatchDone);
  FreeItems(items, ARRAYSIZE(items));
  if (g_RefHave) VpjRefFree(&g_Ref);
  return FinishProbe();
}

/* ---- AVI 写入（-sourcereader 的输入） ---------------------------------------------------------------- */

/* 块的标识用 SDK 的 MAKEFOURCC（wingdi.h）；AVI 的四个头取 um\vfw.h 的 MainAVIHeader、AVIStreamHeader 与
 * AVIINDEXENTRY，帧格式头取 wingdi.h 的 BITMAPINFOHEADER，字段布局以这几个头为准，不另抄一份。 */

/* 写 8 字节的块头：标识与内容长度（长度不含对齐补的字节）。 */
static int AviHead(FILE *f, DWORD id, DWORD size)
{
  uint8_t b[8];

  b[0] = (uint8_t)id;
  b[1] = (uint8_t)(id >> 8);
  b[2] = (uint8_t)(id >> 16);
  b[3] = (uint8_t)(id >> 24);
  b[4] = (uint8_t)size;
  b[5] = (uint8_t)(size >> 8);
  b[6] = (uint8_t)(size >> 16);
  b[7] = (uint8_t)(size >> 24);
  return fwrite(b, 1u, 8u, f) == 8u;
}

/* 写 4 字节的标识：LIST 的列表类型与 RIFF 的形式类型没有长度字段。 */
static int AviId(FILE *f, DWORD id)
{
  uint8_t b[4];

  b[0] = (uint8_t)id;
  b[1] = (uint8_t)(id >> 8);
  b[2] = (uint8_t)(id >> 16);
  b[3] = (uint8_t)(id >> 24);
  return fwrite(b, 1u, 4u, f) == 4u;
}

/* 写一个结构块：块头之后整份结构。 */
static int AviStruct(FILE *f, DWORD id, const void *p, size_t cb)
{
  return AviHead(f, id, (DWORD)cb) && fwrite(p, 1u, cb, f) == cb;
}

/* 在 path 写一个 MJPEG 的 AVI：hdrl 里一个 vids 流（strh 的处理器与 strf 的 biCompression 都是 MJPG），
 * movi 里 frames 个 00dc 块都是同一张图的字节，末尾 idx1 每帧一项。块结构：
 *   RIFF <大小> 'AVI '  LIST <200> 'hdrl'  'avih' <56>  LIST <124> 'strl'  'strh' <64>  'strf' <40>
 *   LIST <movi> 'movi'  '00dc' <码流字节> …  'idx1' <16 乘帧数> 索引项 …
 * 这里的尺寸是 SDK um/vfw.h 的结构算出来的：'strh' 是 AVIStreamHeader 的 64 字节，比 AVI 参考的四个 short
 * （56 字节）多一个 RECT rcFrame 的 8 字节，所以 'strl' 是 124、'hdrl' 是 200；不自己拼 56 字节版本。
 * 每个块对齐到偶数字节（码流为奇数时补一个 0，块长度仍写不补的字节数）；idx1 的偏移相对 'movi' 四个字节，
 * 第一项是 4。回 1 = 写好；0 时 why 写原因，失败的文件已删除。 */
static int AviWrite(const WCHAR *path, const VDVJ_IMAGE *img, uint32_t frames, char *why, size_t cap)
{
  MainAVIHeader mainHdr;
  AVIStreamHeader streamHdr;
  BITMAPINFOHEADER bmpHdr;
  FILE *f = NULL;
  uint8_t padByte = 0u;
  DWORD frameBytes = (DWORD)img->Bytes;
  DWORD framePad = frameBytes & 1u;
  /* strl 列表 = 'strl' + 'strh' 块 + 'strf' 块；hdrl 列表 = 'hdrl' + 'avih' 块 + strl 列表。 */
  DWORD strlSize = 4u + ((DWORD)sizeof(streamHdr) + 8u) + ((DWORD)sizeof(bmpHdr) + 8u);
  DWORD hdrlSize = 4u + ((DWORD)sizeof(mainHdr) + 8u) + (strlSize + 8u);
  DWORD moviSize = 4u + frames * (8u + frameBytes + framePad);
  DWORD idx1Size = 16u * frames;
  DWORD riffSize = 4u + (hdrlSize + 8u) + (moviSize + 8u) + (idx1Size + 8u);
  uint32_t i;
  char pb[400];
  int ok;

  memset(&mainHdr, 0, sizeof(mainHdr));
  mainHdr.dwMicroSecPerFrame = 1000000u / PRB_FPS;
  mainHdr.dwMaxBytesPerSec = frameBytes * PRB_FPS;
  mainHdr.dwFlags = AVIF_HASINDEX;
  mainHdr.dwTotalFrames = frames;
  mainHdr.dwStreams = 1u;
  mainHdr.dwSuggestedBufferSize = frameBytes;
  mainHdr.dwWidth = img->Width;
  mainHdr.dwHeight = img->Height;

  memset(&streamHdr, 0, sizeof(streamHdr));
  streamHdr.fccType = MAKEFOURCC('v', 'i', 'd', 's');
  streamHdr.fccHandler = MAKEFOURCC('M', 'J', 'P', 'G');
  streamHdr.dwScale = 1u;
  streamHdr.dwRate = PRB_FPS;
  streamHdr.dwLength = frames;
  streamHdr.dwSuggestedBufferSize = frameBytes;
  streamHdr.dwQuality = 0xFFFFFFFFu;
  streamHdr.rcFrame.right = (LONG)img->Width;
  streamHdr.rcFrame.bottom = (LONG)img->Height;

  memset(&bmpHdr, 0, sizeof(bmpHdr));
  bmpHdr.biSize = (DWORD)sizeof(bmpHdr);
  bmpHdr.biWidth = (LONG)img->Width;
  bmpHdr.biHeight = (LONG)img->Height;
  bmpHdr.biPlanes = 1u;
  bmpHdr.biBitCount = 24u;
  bmpHdr.biCompression = MAKEFOURCC('M', 'J', 'P', 'G');
  bmpHdr.biSizeImage = frameBytes;

  if (_wfopen_s(&f, path, L"wb") != 0 || f == NULL) {
    snprintf(why, cap, "the AVI file %s could not be created for writing", U8(path, pb, sizeof(pb)));
    if (f) (void)fclose(f);
    return 0;
  }
  ok = AviHead(f, MAKEFOURCC('R', 'I', 'F', 'F'), riffSize) && AviId(f, MAKEFOURCC('A', 'V', 'I', ' ')) &&
       AviHead(f, MAKEFOURCC('L', 'I', 'S', 'T'), hdrlSize) && AviId(f, MAKEFOURCC('h', 'd', 'r', 'l')) &&
       AviStruct(f, MAKEFOURCC('a', 'v', 'i', 'h'), &mainHdr, sizeof(mainHdr)) &&
       AviHead(f, MAKEFOURCC('L', 'I', 'S', 'T'), strlSize) && AviId(f, MAKEFOURCC('s', 't', 'r', 'l')) &&
       AviStruct(f, MAKEFOURCC('s', 't', 'r', 'h'), &streamHdr, sizeof(streamHdr)) &&
       AviStruct(f, MAKEFOURCC('s', 't', 'r', 'f'), &bmpHdr, sizeof(bmpHdr)) &&
       AviHead(f, MAKEFOURCC('L', 'I', 'S', 'T'), moviSize) && AviId(f, MAKEFOURCC('m', 'o', 'v', 'i'));
  for (i = 0u; ok && i < frames; i++) {
    ok = AviHead(f, MAKEFOURCC('0', '0', 'd', 'c'), frameBytes) && fwrite(img->Data, 1u, frameBytes, f) == frameBytes;
    if (ok && framePad != 0u) ok = fwrite(&padByte, 1u, 1u, f) == 1u;
  }
  if (ok) ok = AviHead(f, MAKEFOURCC('i', 'd', 'x', '1'), idx1Size);
  for (i = 0u; ok && i < frames; i++) {
    AVIINDEXENTRY e;

    memset(&e, 0, sizeof(e));
    e.ckid = MAKEFOURCC('0', '0', 'd', 'c');
    e.dwFlags = AVIIF_KEYFRAME;
    e.dwChunkOffset = 4u + i * (8u + frameBytes + framePad);
    e.dwChunkLength = frameBytes;
    ok = fwrite(&e, 1u, sizeof(e), f) == sizeof(e);
  }
  if (fclose(f) != 0) ok = 0;
  if (!ok) {
    snprintf(why, cap, "writing the AVI file %s failed", U8(path, pb, sizeof(pb)));
    (void)DeleteFileW(path);
    return 0;
  }
  return 1;
}

/* ---- Source Reader 与摄像头 -------------------------------------------------------------------------- */

/* MFReadWrite.dll 与 mf.dll 的入口按名字取：本程序不链 mfreadwrite.lib 与 mf.lib（构建脚本给 mjpgprobe 的
 * 导入库不含它们），与运行时取 Vulkan 入口同一做法。MFEnumDeviceSources 在 mf.dll 里。 */
typedef HRESULT(WINAPI *PrbFromUrlFn)(LPCWSTR, IMFAttributes *, IMFSourceReader **);
typedef HRESULT(WINAPI *PrbFromSourceFn)(IMFMediaSource *, IMFAttributes *, IMFSourceReader **);
typedef HRESULT(WINAPI *PrbEnumDevicesFn)(IMFAttributes *, IMFActivate ***, UINT32 *);

typedef struct {
  HMODULE rwDll;
  HMODULE mfDll;
  PrbFromUrlFn fromUrl;
  PrbFromSourceFn fromSource;
  PrbEnumDevicesFn enumDevices;
} PrbRw;

/* 载入 MFReadWrite.dll 与 mf.dll 并取 Source Reader 与设备枚举的入口。回 1 = 可用；0 时 why 写原因，
 * 已载入的模块留给 RwFree。 */
static int RwLoad(PrbRw *rw, char *why, size_t cap)
{
  memset(rw, 0, sizeof(*rw));
  rw->rwDll = LoadLibraryW(L"MFReadWrite.dll");
  if (rw->rwDll == NULL) {
    snprintf(why, cap, "LoadLibraryW(MFReadWrite.dll) failed (error %lu)", (unsigned long)GetLastError());
    return 0;
  }
  rw->mfDll = LoadLibraryW(L"mf.dll");
  if (rw->mfDll == NULL) {
    snprintf(why, cap, "LoadLibraryW(mf.dll) failed (error %lu)", (unsigned long)GetLastError());
    return 0;
  }
  rw->fromUrl = (PrbFromUrlFn)(void *)GetProcAddress(rw->rwDll, "MFCreateSourceReaderFromURL");
  rw->fromSource = (PrbFromSourceFn)(void *)GetProcAddress(rw->rwDll, "MFCreateSourceReaderFromMediaSource");
  rw->enumDevices = (PrbEnumDevicesFn)(void *)GetProcAddress(rw->mfDll, "MFEnumDeviceSources");
  if (rw->fromUrl == NULL || rw->fromSource == NULL || rw->enumDevices == NULL) {
    snprintf(why, cap, "MFReadWrite.dll or mf.dll does not export MFCreateSourceReaderFromURL, "
                       "MFCreateSourceReaderFromMediaSource or MFEnumDeviceSources");
    return 0;
  }
  return 1;
}

static void RwFree(PrbRw *rw)
{
  if (rw->rwDll) (void)FreeLibrary(rw->rwDll);
  if (rw->mfDll) (void)FreeLibrary(rw->mfDll);
  memset(rw, 0, sizeof(*rw));
}

/* Source Reader 的属性：打开硬件变换；交了设备管理器时另写 MF_SOURCE_READER_D3D_MANAGER。 */
static HRESULT ReaderAttrs(PrbDev *d, IMFAttributes **out)
{
  IMFAttributes *attrs = NULL;
  HRESULT hr = MFCreateAttributes(&attrs, 2);

  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
  if (SUCCEEDED(hr) && d->mgr != NULL)
    hr = IMFAttributes_SetUnknown(attrs, &MF_SOURCE_READER_D3D_MANAGER, (IUnknown *)d->mgr);
  if (FAILED(hr)) {
    if (attrs) IMFAttributes_Release(attrs);
    attrs = NULL;
  }
  *out = attrs;
  return hr;
}

/* Source Reader 的输出类型：NV12，帧尺寸取源的原生类型（读者的解码器只按主类型、子类型与尺寸找）。 */
static HRESULT ReaderOutType(IMFMediaType *native, IMFMediaType **out)
{
  IMFMediaType *t = NULL;
  UINT64 size = 0;
  HRESULT hr = MFCreateMediaType(&t);

  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, &MFVideoFormat_NV12);
  if (SUCCEEDED(hr) && native != NULL) {
    (void)IMFMediaType_GetUINT64(native, &MF_MT_FRAME_SIZE, &size);
    if (size != 0u) hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, size);
  }
  if (FAILED(hr) && t) {
    IMFMediaType_Release(t);
    t = NULL;
  }
  *out = t;
  return hr;
}

/* 源的原生类型的子类型名：三种常见的写名字，其余写 GUID。 */
static const char *MpSubtype(const GUID *g, char *buf, size_t cb)
{
  if (IsEqualGUID(g, &MFVideoFormat_MJPG)) return "MJPG";
  if (IsEqualGUID(g, &MFVideoFormat_NV12)) return "NV12";
  if (IsEqualGUID(g, &MFVideoFormat_YUY2)) return "YUY2";
  return GuidStr(g, buf, cb);
}

/* 打印源交给解码 MFT 的输入类型：原生类型的那一项。开发板上读到的这一行补进类型协商的单测。 */
static void PrintInputType(const char *site, IMFMediaType *type)
{
  GUID sub = GUID_NULL;
  UINT64 size = 0, rate = 0;
  UINT32 interlace = 0;
  char sb[64], ib[16] = "absent", rb[32] = "absent";

  if (type == NULL) {
    printf("INPUTTYPE %s subtype=- size=0x0 interlace=absent rate=absent\n", site);
    return;
  }
  (void)IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &sub);
  (void)IMFMediaType_GetUINT64(type, &MF_MT_FRAME_SIZE, &size);
  if (SUCCEEDED(IMFMediaType_GetUINT32(type, &MF_MT_INTERLACE_MODE, &interlace)))
    snprintf(ib, sizeof(ib), "%lu", (unsigned long)interlace);
  if (SUCCEEDED(IMFMediaType_GetUINT64(type, &MF_MT_FRAME_RATE, &rate)))
    snprintf(rb, sizeof(rb), "%lu/%lu", (unsigned long)(rate >> 32), (unsigned long)(rate & 0xFFFFFFFFu));
  printf("INPUTTYPE %s subtype=%s size=%lux%lu interlace=%s rate=%s\n", site, MpSubtype(&sub, sb, sizeof(sb)),
         (unsigned long)(size >> 32), (unsigned long)(size & 0xFFFFFFFFu), ib, rb);
}

/* 读者链上的第 0 个变换，即源之后第一个变换（解码器）。取不到时 *out 为 NULL，并写一行 INFO。 */
static void ReaderTransform(IMFSourceReader *reader, IMFTransform **out)
{
  IMFSourceReaderEx *ex = NULL;
  GUID cat = GUID_NULL;
  HRESULT hr;

  *out = NULL;
  if (FAILED(IMFSourceReader_QueryInterface(reader, &IID_IMFSourceReaderEx, (void **)&ex)) || ex == NULL) return;
  hr = IMFSourceReaderEx_GetTransformForStream(ex, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0u, &cat, out);
  IMFSourceReaderEx_Release(ex);
  if (FAILED(hr) || *out == NULL) {
    *out = NULL;
    printf("INFO GetTransformForStream found no decoder for the video stream (hr=0x%08lX)\n", (unsigned long)hr);
  }
}

/* 解码器的名字：MFT_ENUM_HARDWARE_URL_Attribute；没有这个属性时写 software（软件 MFT 不写 URL）。
 * *urlW 是取到的宽串，调用者 CoTaskMemFree；为 NULL 表示软件解码器。 */
static void DecoderName(IMFTransform *mft, WCHAR **urlW, char *buf, size_t cb)
{
  IMFAttributes *attrs = NULL;
  UINT32 len = 0;

  *urlW = NULL;
  if (mft != NULL && SUCCEEDED(IMFTransform_GetAttributes(mft, &attrs)) && attrs != NULL) {
    (void)IMFAttributes_GetAllocatedString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, urlW, &len);
    IMFAttributes_Release(attrs);
  }
  if (*urlW == NULL) snprintf(buf, cb, "software");
  else (void)U8(*urlW, buf, cb);
}

/* -expect-ours 的判定：解码器是本 MFT 的友好名时回 1，否则 why 写实际选中的解码器。 */
static int ExpectOursCheck(const WCHAR *urlW, const char *decoder, char *why, size_t cap)
{
  char ob[64];

  if (urlW != NULL && wcscmp(urlW, MJR_FRIENDLY_NAME) == 0) return 1;
  snprintf(why, cap, "the source reader chose the decoder \"%s\", not \"%s\" (-expect-ours)", decoder,
           U8(MJR_FRIENDLY_NAME, ob, sizeof(ob)));
  return 0;
}

/* 一帧读回（Source Reader 的样本）：带 IMFDXGIBuffer 时读纹理，否则按读者当前输出类型的行距读系统内存。 */
static int ReadReaderFrame(PrbDev *d, IMFSourceReader *reader, IMFSample *sample, PrbFrame *f, char *why, size_t cap)
{
  IMFMediaBuffer *mb = NULL;
  IMFDXGIBuffer *dxb = NULL;
  ID3D11Texture2D *tex = NULL;

  if (SUCCEEDED(IMFSample_GetBufferByIndex(sample, 0u, &mb)) && mb != NULL &&
      SUCCEEDED(IMFMediaBuffer_QueryInterface(mb, &IID_IMFDXGIBuffer, (void **)&dxb)) && dxb != NULL) {
    f->HasDxgi = 1;
    (void)IMFDXGIBuffer_GetResource(dxb, &IID_ID3D11Texture2D, (void **)&tex);
    IMFDXGIBuffer_Release(dxb);
  }
  if (mb != NULL) IMFMediaBuffer_Release(mb);
  if (tex != NULL) {
    int ok = ReadTexture(d, sample, tex, f, why, cap);

    ID3D11Texture2D_Release(tex);
    return ok;
  }
  {
    IMFMediaType *type = NULL;
    int ok;

    if (FAILED(IMFSourceReader_GetCurrentMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &type)) ||
        type == NULL) {
      snprintf(why, cap, "the source reader's current output type is not available");
      return 0;
    }
    ok = ReadSystemType(type, sample, f, why, cap);
    IMFMediaType_Release(type);
    return ok;
  }
}

/* 一次读帧的结果：第一帧的 PSNR 只在 refImg 非空时由 JudgeOk 记。 */
typedef struct {
  uint32_t Frames;
  int JudgeOk;
  char JudgeWhy[400];
} PrbReadResult;

/* 读帧：want 为 0 时读到流尾；refImg 非 NULL 时第一帧与 WIC 参照比 PSNR。每读到一帧就续一次看门狗的期限
 * （摄像头按自己的帧率送，整段时长不定）。回 1 = 读完；0 = 失败，why 写步骤与 HRESULT。 */
static int ReaderRead(PrbDev *d, IMFSourceReader *reader, uint32_t want, const VDVJ_IMAGE *refImg, const char *site,
                      const char *stage, PrbReadResult *res, char *why, size_t cap)
{
  memset(res, 0, sizeof(*res));
  res->JudgeOk = 1;
  for (;;) {
    DWORD index = 0, flags = 0;
    LONGLONG ts = 0;
    IMFSample *sample = NULL;
    HRESULT hr = IMFSourceReader_ReadSample(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &index, &flags,
                                            &ts, &sample);

    if (FAILED(hr)) {
      if (sample) IMFSample_Release(sample);
      snprintf(why, cap, "IMFSourceReader::ReadSample failed after %u frame(s) (hr=0x%08lX)",
               (unsigned)res->Frames, (unsigned long)hr);
      return 0;
    }
    if ((flags & MF_SOURCE_READERF_ERROR) != 0u) {
      if (sample) IMFSample_Release(sample);
      snprintf(why, cap, "the source reader reported a stream error (flags=0x%lX) after %u frame(s)",
               (unsigned long)flags, (unsigned)res->Frames);
      return 0;
    }
    if (sample != NULL) {
      if (res->Frames == 0u && refImg != NULL) {
        PrbFrame fr;
        const VPJ_REF *ref = NULL;

        memset(&fr, 0, sizeof(fr));
        res->JudgeOk = 0;
        if (ReadReaderFrame(d, reader, sample, &fr, res->JudgeWhy, sizeof(res->JudgeWhy))) {
          if (GetRef(refImg, &ref, res->JudgeWhy, sizeof(res->JudgeWhy))) {
            printf("INFO %s first frame: %s\n", site, fr.Detail);
            res->JudgeOk = JudgeFrame(site, &fr, ref, res->JudgeWhy, sizeof(res->JudgeWhy));
          }
        }
        free(fr.Buf);
      }
      res->Frames++;
      g_FramesIn = (LONG)res->Frames;
      WatchStage(stage, PRB_LOOP_MS);
      IMFSample_Release(sample);
    }
    if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0u) break;
    if (want != 0u && res->Frames >= want) break;
  }
  return 1;
}

/* -sourcereader 的全程：写 AVI、开 Source Reader、输出设 NV12、读回、辨认解码器。 */
static int RunSourceReader(const PrbArgs *a)
{
  PrbDev d;
  PrbRw rw;
  IMFAttributes *attrs = NULL;
  IMFSourceReader *reader = NULL;
  IMFMediaType *native = NULL, *outType = NULL;
  IMFTransform *mftr = NULL;
  const VDVJ_IMAGE *ticket;
  WCHAR path[MAX_PATH];
  WCHAR *urlW = NULL;
  PrbReadResult res;
  char decoder[512];
  char why[600];
  char pb[400];
  uint32_t want;
  int haveAvi = 0;
  HRESULT hr;

  memset(&d, 0, sizeof(d));
  memset(&rw, 0, sizeof(rw));
  memset(&res, 0, sizeof(res));
  d.chosen = -1;
  if (!StartProbe(why, sizeof(why))) {
    printf("mjpgprobe: FAIL (%s)\n", why);
    if (g_WatchDone) SetEvent(g_WatchDone);
    return 1;
  }
  if (!RwLoad(&rw, why, sizeof(why))) {
    TestItem("setup", PRB_FAIL, why);
    goto clean;
  }
  if (!SelectAdapter(&d, a)) {
    TestItem("setup", PRB_FAIL, g_Why);
    goto clean;
  }
  if (a->manager == PRB_MGR_D3D11) {
    if (!MakeManager(&d)) {
      TestItem("setup", PRB_FAIL, g_Why);
      goto clean;
    }
  } else {
    printf("MANAGER kind=none (no d3d11 device is built and no device manager is handed to the source reader)\n");
  }
  ticket = FindImage("jpeg-ticket267");
  if (ticket == NULL) {
    TestItem("setup", PRB_FAIL, "the built-in image jpeg-ticket267 is missing");
    goto clean;
  }
  want = (a->frames != 0u) ? a->frames : 30u;
  {
    WCHAR dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);

    if (n == 0u || n >= MAX_PATH ||
        _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%smjpgprobe-%lu.avi", dir,
                     (unsigned long)GetCurrentProcessId()) < 0) {
      snprintf(why, sizeof(why), "the temporary AVI path could not be formed (GetTempPathW returned %lu)",
               (unsigned long)n);
      TestItem("setup", PRB_FAIL, why);
      goto clean;
    }
  }
  if (!AviWrite(path, ticket, want, why, sizeof(why))) {
    TestItem("setup", PRB_FAIL, why);
    goto clean;
  }
  haveAvi = 1;
  printf("INFO the AVI %s holds %u frame(s) of %s\n", U8(path, pb, sizeof(pb)), (unsigned)want, ticket->Name);
  hr = ReaderAttrs(&d, &attrs);
  if (SUCCEEDED(hr)) hr = rw.fromUrl(path, attrs, &reader);
  if (attrs) {
    IMFAttributes_Release(attrs);
    attrs = NULL;
  }
  if (FAILED(hr) || reader == NULL) {
    snprintf(why, sizeof(why), "MFCreateSourceReaderFromURL(%s) failed (hr=0x%08lX)", U8(path, pb, sizeof(pb)),
             (unsigned long)hr);
    TestItem("setup", PRB_FAIL, why);
    goto clean;
  }
  hr = IMFSourceReader_SetStreamSelection(reader, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
  if (SUCCEEDED(hr))
    hr = IMFSourceReader_SetStreamSelection(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
  if (SUCCEEDED(hr))
    hr = IMFSourceReader_GetNativeMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &native);
  if (FAILED(hr) || native == NULL) {
    snprintf(why, sizeof(why), "the AVI has no readable video stream (hr=0x%08lX)", (unsigned long)hr);
    TestItem("setup", PRB_FAIL, why);
    goto clean;
  }
  PrintInputType("sourcereader", native);
  hr = ReaderOutType(native, &outType);
  if (SUCCEEDED(hr))
    hr = IMFSourceReader_SetCurrentMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, outType);
  if (outType) {
    IMFMediaType_Release(outType);
    outType = NULL;
  }
  if (native) {
    IMFMediaType_Release(native);
    native = NULL;
  }
  if (FAILED(hr)) {
    snprintf(why, sizeof(why), "IMFSourceReader::SetCurrentMediaType(NV12) failed (hr=0x%08lX)", (unsigned long)hr);
    TestItem("setup", PRB_FAIL, why);
    goto clean;
  }
  ReaderTransform(reader, &mftr);
  DecoderName(mftr, &urlW, decoder, sizeof(decoder));
  if (mftr) {
    IMFTransform_Release(mftr);
    mftr = NULL;
  }
  WatchStage("the source reader read", PRB_LOOP_MS);
  if (!ReaderRead(&d, reader, 0u, ticket, "sourcereader", "the source reader read", &res, why, sizeof(why))) {
    printf("SOURCEREADER decoder=%s frames=%u\n", decoder, (unsigned)res.Frames);
    TestItem("sourcereader-frames", FailResult(&d), why);
    goto clean;
  }
  printf("SOURCEREADER decoder=%s frames=%u\n", decoder, (unsigned)res.Frames);
  if (res.Frames != want) {
    snprintf(why, sizeof(why), "the source reader returned %u of %u frame(s)", (unsigned)res.Frames, (unsigned)want);
    TestItem("sourcereader-frames", FailResult(&d), why);
  } else {
    TestItem("sourcereader-frames", PRB_PASS, NULL);
  }
  if (res.Frames > 0u)
    TestItem("sourcereader-psnr", res.JudgeOk ? PRB_PASS : FailResult(&d), res.JudgeWhy);
  if (a->expectOurs)
    TestItem("sourcereader-decoder", ExpectOursCheck(urlW, decoder, why, sizeof(why)) ? PRB_PASS : PRB_FAIL, why);
clean:
  if (reader) IMFSourceReader_Release(reader);
  if (haveAvi && !DeleteFileW(path)) {
    DWORD err = GetLastError();

    printf("INFO the temporary AVI %s could not be deleted (error %lu); it stays in %%TEMP%%\n",
           U8(path, pb, sizeof(pb)), (unsigned long)err);
  }
  if (urlW) CoTaskMemFree(urlW);
  RwFree(&rw);
  PrbRelease(&d);
  MFShutdown();
  CoUninitialize();
  if (g_WatchDone) SetEvent(g_WatchDone);
  if (g_RefHave) VpjRefFree(&g_Ref);
  return FinishProbe();
}

/* 枚举一个读者的原生类型：回类型数，另写其中有没有 MFVideoFormat_MJPG。 */
static void CountNative(IMFSourceReader *reader, uint32_t *types, int *mjpg)
{
  DWORD i = 0;

  *types = 0u;
  *mjpg = 0;
  for (;;) {
    IMFMediaType *t = NULL;
    GUID sub = GUID_NULL;

    if (FAILED(IMFSourceReader_GetNativeMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, &t)) ||
        t == NULL)
      break;
    i++;
    (*types)++;
    if (SUCCEEDED(IMFMediaType_GetGUID(t, &MF_MT_SUBTYPE, &sub)) && IsEqualGUID(&sub, &MFVideoFormat_MJPG))
      *mjpg = 1;
    IMFMediaType_Release(t);
  }
}

/* 取尺寸最大的 MJPG 原生类型（引用交给调用者）。没有 MJPG 类型时 *out 为 NULL、回 MF_E_NOT_FOUND；
 * *types 写类型数。 */
static HRESULT LargestMjpg(IMFSourceReader *reader, IMFMediaType **out, uint32_t *types)
{
  IMFMediaType *best = NULL;
  uint64_t bestArea = 0u;
  DWORD i = 0;

  *out = NULL;
  *types = 0u;
  for (;;) {
    IMFMediaType *t = NULL;
    GUID sub = GUID_NULL;
    UINT64 size = 0;

    if (FAILED(IMFSourceReader_GetNativeMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, &t)) ||
        t == NULL)
      break;
    i++;
    (*types)++;
    (void)IMFMediaType_GetGUID(t, &MF_MT_SUBTYPE, &sub);
    if (!IsEqualGUID(&sub, &MFVideoFormat_MJPG)) {
      IMFMediaType_Release(t);
      continue;
    }
    (void)IMFMediaType_GetUINT64(t, &MF_MT_FRAME_SIZE, &size);
    if ((uint64_t)(size >> 32) * (uint64_t)(size & 0xFFFFFFFFu) > bestArea) {
      bestArea = (uint64_t)(size >> 32) * (uint64_t)(size & 0xFFFFFFFFu);
      if (best) IMFMediaType_Release(best);
      best = t;
    } else {
      IMFMediaType_Release(t);
    }
  }
  *out = best;
  return (best != NULL) ? S_OK : MF_E_NOT_FOUND;
}

/* -camera 的全程：-list 列设备与原生类型里有没有 MJPG；不给 -list 时取第一个有 MJPG 的设备读帧。 */
static int RunCamera(const PrbArgs *a)
{
  PrbDev d;
  PrbRw rw;
  IMFAttributes *enumAttrs = NULL, *readerAttrs = NULL;
  IMFActivate **acts = NULL;
  IMFActivate *chosenAct = NULL;
  IMFMediaSource *chosenSrc = NULL;
  IMFSourceReader *reader = NULL;
  IMFMediaType *native = NULL, *outType = NULL;
  IMFTransform *mftr = NULL;
  IMFSourceReaderEx *ex = NULL;
  WCHAR *urlW = NULL;
  PrbReadResult res;
  char decoder[512];
  char why[600];
  UINT32 count = 0u, i;
  uint32_t nw = 0u, nh = 0u, want;
  DWORD streamFlags = 0;
  HRESULT hr;

  memset(&d, 0, sizeof(d));
  memset(&rw, 0, sizeof(rw));
  memset(&res, 0, sizeof(res));
  d.chosen = -1;
  if (!StartProbe(why, sizeof(why))) {
    printf("mjpgprobe: FAIL (%s)\n", why);
    if (g_WatchDone) SetEvent(g_WatchDone);
    return 1;
  }
  if (!RwLoad(&rw, why, sizeof(why))) {
    TestItem("setup", PRB_FAIL, why);
    goto clean;
  }
  hr = MFCreateAttributes(&enumAttrs, 1);
  if (SUCCEEDED(hr))
    hr = IMFAttributes_SetGUID(enumAttrs, &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                               &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
  if (SUCCEEDED(hr)) hr = rw.enumDevices(enumAttrs, &acts, &count);
  if (enumAttrs) {
    IMFAttributes_Release(enumAttrs);
    enumAttrs = NULL;
  }
  if (FAILED(hr)) {
    snprintf(why, sizeof(why), "MFEnumDeviceSources for the video capture category failed (hr=0x%08lX)",
             (unsigned long)hr);
    TestItem("setup", PRB_FAIL, why);
    goto clean;
  }
  if (a->cameraList) {
    /* -list：每个设备的友好名、原生类型数与有没有 MJPG；没有设备时一行 CAMERA none。 */
    if (count == 0u) printf("CAMERA none\n");
    for (i = 0u; i < count; i++) {
      WCHAR *name = NULL;
      char nb[256];
      IMFMediaSource *src = NULL;
      IMFSourceReader *rd = NULL;
      uint32_t types = 0u;
      int mjpg = 0;
      HRESULT ahr = IMFActivate_ActivateObject(acts[i], &IID_IMFMediaSource, (void **)&src);
      HRESULT rhr = (SUCCEEDED(ahr) && src != NULL) ? rw.fromSource(src, NULL, &rd) : ahr;

      (void)IMFActivate_GetAllocatedString(acts[i], &MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, NULL);
      if (SUCCEEDED(ahr) && SUCCEEDED(rhr) && rd != NULL) CountNative(rd, &types, &mjpg);
      if (FAILED(ahr) || FAILED(rhr))
        printf("INFO the native types of device %u could not be read (activate hr=0x%08lX, reader hr=0x%08lX)\n",
               (unsigned)i, (unsigned long)ahr, (unsigned long)rhr);
      printf("CAMERA device=\"%s\" mjpg=%d types=%u\n", U8(name, nb, sizeof(nb)), mjpg, (unsigned)types);
      CoTaskMemFree(name);
      if (rd) IMFSourceReader_Release(rd);
      if (src) IMFMediaSource_Release(src);
      (void)IMFActivate_ShutdownObject(acts[i]);
      IMFActivate_Release(acts[i]);
      acts[i] = NULL;
    }
    TestItem("camera-list", (count == 0u) ? PRB_SKIP : PRB_PASS,
             (count == 0u) ? "no video capture device" : NULL);
    goto clean;
  }
  if (!SelectAdapter(&d, a)) {
    TestItem("setup", PRB_FAIL, g_Why);
    goto clean;
  }
  if (a->manager == PRB_MGR_D3D11) {
    if (!MakeManager(&d)) {
      TestItem("setup", PRB_FAIL, g_Why);
      goto clean;
    }
  } else {
    printf("MANAGER kind=none (no d3d11 device is built and no device manager is handed to the source reader)\n");
  }
  hr = ReaderAttrs(&d, &readerAttrs);
  if (FAILED(hr) || readerAttrs == NULL) {
    snprintf(why, sizeof(why), "the source reader attributes could not be built (hr=0x%08lX)", (unsigned long)hr);
    TestItem("setup", PRB_FAIL, why);
    goto clean;
  }
  /* 取第一个有 MJPG 原生类型的设备；它的原生类型取尺寸最大的一项。 */
  for (i = 0u; i < count && reader == NULL; i++) {
    IMFMediaSource *src = NULL;
    IMFSourceReader *rd = NULL;
    IMFMediaType *best = NULL;
    uint32_t types = 0u;
    HRESULT ahr = IMFActivate_ActivateObject(acts[i], &IID_IMFMediaSource, (void **)&src);
    HRESULT rhr = (SUCCEEDED(ahr) && src != NULL) ? rw.fromSource(src, readerAttrs, &rd) : ahr;

    if (SUCCEEDED(ahr) && SUCCEEDED(rhr) && rd != NULL) (void)LargestMjpg(rd, &best, &types);
    if (best != NULL) {
      UINT64 size = 0;

      chosenAct = acts[i];
      acts[i] = NULL; /* 选中的一项由后面的收尾单独处理 */
      chosenSrc = src;
      reader = rd;
      native = best;
      (void)IMFMediaType_GetUINT64(best, &MF_MT_FRAME_SIZE, &size);
      nw = (uint32_t)(size >> 32);
      nh = (uint32_t)(size & 0xFFFFFFFFu);
      printf("INFO device %u offers %u native type(s); its largest MFVideoFormat_MJPG one is selected\n", (unsigned)i,
             (unsigned)types);
    } else {
      printf("INFO device %u offers no MFVideoFormat_MJPG native type (%u type(s))\n", (unsigned)i, (unsigned)types);
      if (rd) IMFSourceReader_Release(rd);
      if (src) IMFMediaSource_Release(src);
      (void)IMFActivate_ShutdownObject(acts[i]);
      IMFActivate_Release(acts[i]);
      acts[i] = NULL;
      if (FAILED(ahr) || FAILED(rhr))
        printf("INFO device %u could not be opened (activate hr=0x%08lX, reader hr=0x%08lX)\n", (unsigned)i,
               (unsigned long)ahr, (unsigned long)rhr);
    }
  }
  if (reader == NULL) {
    printf("INFO no video capture device offers an MFVideoFormat_MJPG native type\n");
    TestItem("camera-frames", PRB_SKIP, "no video capture device offers an MFVideoFormat_MJPG native type");
    goto clean;
  }
  PrintInputType("camera", native);
  hr = IMFSourceReader_QueryInterface(reader, &IID_IMFSourceReaderEx, (void **)&ex);
  if (SUCCEEDED(hr) && ex != NULL)
    hr = IMFSourceReaderEx_SetNativeMediaType(ex, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, native, &streamFlags);
  if (ex) {
    IMFSourceReaderEx_Release(ex);
    ex = NULL;
  }
  if (FAILED(hr)) {
    snprintf(why, sizeof(why), "IMFSourceReaderEx::SetNativeMediaType(MJPG %ux%u) failed (hr=0x%08lX)",
             (unsigned)nw, (unsigned)nh, (unsigned long)hr);
    TestItem("camera-frames", FailResult(&d), why);
    goto clean;
  }
  hr = ReaderOutType(native, &outType);
  if (SUCCEEDED(hr))
    hr = IMFSourceReader_SetCurrentMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, outType);
  if (outType) {
    IMFMediaType_Release(outType);
    outType = NULL;
  }
  if (FAILED(hr)) {
    snprintf(why, sizeof(why), "IMFSourceReader::SetCurrentMediaType(NV12) failed (hr=0x%08lX)", (unsigned long)hr);
    TestItem("camera-frames", FailResult(&d), why);
    goto clean;
  }
  ReaderTransform(reader, &mftr);
  DecoderName(mftr, &urlW, decoder, sizeof(decoder));
  if (mftr) {
    IMFTransform_Release(mftr);
    mftr = NULL;
  }
  want = (a->frames != 0u) ? a->frames : 120u;
  WatchStage("the camera read", PRB_LOOP_MS);
  if (!ReaderRead(&d, reader, want, NULL, "camera", "the camera read", &res, why, sizeof(why))) {
    printf("CAMERA decoder=%s frames=%u size=%ux%u\n", decoder, (unsigned)res.Frames, (unsigned)nw, (unsigned)nh);
    TestItem("camera-frames", FailResult(&d), why);
    goto clean;
  }
  printf("CAMERA decoder=%s frames=%u size=%ux%u\n", decoder, (unsigned)res.Frames, (unsigned)nw, (unsigned)nh);
  if (res.Frames != want) {
    snprintf(why, sizeof(why), "the camera returned %u of %u frame(s)", (unsigned)res.Frames, (unsigned)want);
    TestItem("camera-frames", FailResult(&d), why);
  } else {
    TestItem("camera-frames", PRB_PASS, NULL);
  }
  if (a->expectOurs)
    TestItem("camera-decoder", ExpectOursCheck(urlW, decoder, why, sizeof(why)) ? PRB_PASS : PRB_FAIL, why);
clean:
  if (reader) IMFSourceReader_Release(reader);
  if (chosenSrc) IMFMediaSource_Release(chosenSrc);
  if (chosenAct) {
    (void)IMFActivate_ShutdownObject(chosenAct);
    IMFActivate_Release(chosenAct);
  }
  if (acts) {
    for (i = 0u; i < count; i++)
      if (acts[i] != NULL) {
        (void)IMFActivate_ShutdownObject(acts[i]);
        IMFActivate_Release(acts[i]);
      }
    CoTaskMemFree(acts);
  }
  if (native) IMFMediaType_Release(native);
  if (urlW) CoTaskMemFree(urlW);
  if (readerAttrs) IMFAttributes_Release(readerAttrs);
  RwFree(&rw);
  PrbRelease(&d);
  MFShutdown();
  CoUninitialize();
  if (g_WatchDone) SetEvent(g_WatchDone);
  return FinishProbe();
}

/* ---- 命令行与入口 ------------------------------------------------------------------------------------ */

/* ---- -selftest ---------------------------------------------------------------------------------------- */

/* 检查的计数与第一处失败。 */
static int g_SelfChecks;
static int g_SelfFails;
static char g_SelfFirst[400];

/* 一项检查：通过时写一行，失败时另写原因并记下第一处。返回 1 = 通过。 */
static int SelfCheck(const char *name, int ok, const char *why)
{
  g_SelfChecks++;
  if (ok != 0) {
    printf("check %s: PASS\n", name);
    return 1;
  }
  g_SelfFails++;
  printf("check %s: FAIL (%s)\n", name, (why != NULL && why[0] != '\0') ? why : "no reason given");
  if (g_SelfFirst[0] == '\0')
    snprintf(g_SelfFirst, sizeof(g_SelfFirst), "%s: %s", name,
             (why != NULL && why[0] != '\0') ? why : "no reason given");
  return 0;
}

/* 一项判定：输入的读数与期望的动作、丢失类别、以及这一帧是否计为丢弃。 */
static void SelfDecide(const char *name, PrbTdrState state, PrbTdrEvent event, HRESULT hr, HRESULT removed,
                       int haveRemoved, int clientDevice, int meerrorSeen, PrbTdrAction wantAction, const char *wantKind,
                       int wantDrop)
{
  PrbTdrInput in;
  PrbTdrDecision dec;
  char why[300];

  memset(&in, 0, sizeof(in));
  in.state = state;
  in.event = event;
  in.hr = hr;
  in.removed = removed;
  in.haveRemoved = haveRemoved;
  in.clientDevice = clientDevice;
  in.meerrorSeen = meerrorSeen;
  PrbTdrDecide(&in, &dec);
  if (dec.action == wantAction && dec.dropFrame == wantDrop &&
      ((wantKind == NULL && dec.kind == NULL) ||
       (wantKind != NULL && dec.kind != NULL && strcmp(wantKind, dec.kind) == 0))) {
    SelfCheck(name, 1, "");
    return;
  }
  snprintf(why, sizeof(why), "action=%d kind=%s drop=%d, want action=%d kind=%s drop=%d", (int)dec.action,
           dec.kind != NULL ? dec.kind : "-", dec.dropFrame, (int)wantAction, wantKind != NULL ? wantKind : "-",
           wantDrop);
  SelfCheck(name, 0, why);
}

/* 一项末判：读数与它应当给出的结论；判失败时另核原因里的原文（wantText）。 */
static void SelfJudge(const char *name, const PrbTdrReport *rep, int wantPass, const char *wantText)
{
  char why[600];
  char msg[800];
  int got = PrbTdrJudge(rep, why, sizeof(why));
  int ok = (got == wantPass);

  if (ok && wantPass == 0 && wantText != NULL && strstr(why, wantText) == NULL) ok = 0;
  if (ok != 0) {
    SelfCheck(name, 1, "");
    return;
  }
  snprintf(msg, sizeof(msg), "judged %s (%s), want %s%s%s", got != 0 ? "PASS" : "FAIL", why,
           wantPass != 0 ? "PASS" : "FAIL", wantText != NULL ? " with " : "", wantText != NULL ? wantText : "");
  SelfCheck(name, 0, msg);
}

/* 一项"还要不要送帧"：读数与期望。 */
static void SelfKeep(const char *name, int tolerate, long outputsAfterLoss, int want)
{
  char why[160];
  int got = PrbTdrKeepSending(tolerate, outputsAfterLoss);

  snprintf(why, sizeof(why), "tolerate=%d outputs_after_loss=%ld: keep sending=%d, want %d", tolerate,
           outputsAfterLoss, got, want);
  SelfCheck(name, got == want, why);
}

/* -selftest：只核对三个纯函数，不建设备、不激活 MFT、不启动看门狗、不碰文件与注册表。输入含开发板实测的
 * 读数：设备重启之后建暂存纹理收到 0x887A0005，SetInputType 被拒时返回 0xC00D6D76。 */
static int RunSelfTest(void)
{
  static const HRESULT lost[4] = {DXGI_ERROR_DEVICE_REMOVED, DXGI_ERROR_DEVICE_HUNG, DXGI_ERROR_DEVICE_RESET,
                                  DXGI_ERROR_DRIVER_INTERNAL_ERROR};
  static const char *const lostNames[4] = {"removed", "hung", "reset", "driver-internal"};
  PrbTdrReport rep;
  char name[96];
  int i;

  g_SelfChecks = 0;
  g_SelfFails = 0;
  g_SelfFirst[0] = '\0';

  /* 第 2 步的表第一行：等这一帧的输出时到达需要输入，说明这一帧已经被 MFT 丢掉。 */
  SelfDecide("tdr-decide-need-input-while-waiting", PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_NEED_INPUT, S_OK, S_OK, 0, 1, 0,
             PRB_TDR_NEXT, "dropped", 1);
  SelfDecide("tdr-decide-need-input-as-usual", PRB_TDR_WAIT_INPUT, PRB_TDR_EV_NEED_INPUT, S_OK, S_OK, 0, 1, 0,
             PRB_TDR_KEEP, NULL, 0);
  SelfDecide("tdr-decide-have-output", PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_HAVE_OUTPUT, S_OK, S_OK, 0, 1, 0, PRB_TDR_KEEP,
             NULL, 0);
  /* 建暂存纹理或 Map 失败的四个 DXGI 设备失效码：客户设备丢失，重建设备。 */
  for (i = 0; i < 4; i++) {
    snprintf(name, sizeof(name), "tdr-decide-staging-%s", lostNames[i]);
    SelfDecide(name, PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_FAILURE, lost[i], S_OK, 1, 1, 0, PRB_TDR_REBUILD,
               "client-device", 1);
  }
  /* 那一步的 HRESULT 不是四个码，而客户设备的 GetDeviceRemovedReason 回失败码：同样算丢失。 */
  SelfDecide("tdr-decide-staging-removed-reason", PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_FAILURE, E_FAIL,
             DXGI_ERROR_DEVICE_HUNG, 1, 1, 0, PRB_TDR_REBUILD, "client-device", 1);
  /* 上一行以外的失败判失败，与不带 -tolerate-loss 时相同。 */
  SelfDecide("tdr-decide-staging-e-fail", PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_FAILURE, E_FAIL, S_OK, 1, 1, 0, PRB_TDR_FAIL,
             NULL, 0);
  SelfDecide("tdr-decide-staging-outofmemory", PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_FAILURE, E_OUTOFMEMORY, S_OK, 1, 1, 0,
             PRB_TDR_FAIL, NULL, 0);
  /* 没有客户的设备管理器（-manager none）：探针没有可重建的东西，丢这一帧等 MFT 自己重开。 */
  SelfDecide("tdr-decide-staging-no-client-device", PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_FAILURE,
             DXGI_ERROR_DEVICE_REMOVED, S_OK, 0, 0, 0, PRB_TDR_NEXT, "dropped", 1);
  /* MEError：四个设备失效的状态重建设备、发清空与开始流，继续送帧。等这一帧的输出时收到的才算丢掉这一帧。 */
  for (i = 0; i < 4; i++) {
    snprintf(name, sizeof(name), "tdr-decide-meerror-%s", lostNames[i]);
    SelfDecide(name, PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_ERROR, lost[i], S_OK, 1, 1, 0, PRB_TDR_FLUSH, "meerror", 1);
  }
  /* 等需要输入时收到的 MEError：上一帧已经取回，没有在途的帧，丢弃数不加（丢弃只在有一帧在途时记）。 */
  SelfDecide("tdr-decide-meerror-no-client-device", PRB_TDR_WAIT_INPUT, PRB_TDR_EV_ERROR, DXGI_ERROR_DEVICE_REMOVED,
             S_OK, 0, 0, 0, PRB_TDR_FLUSH, "meerror", 0);
  SelfDecide("tdr-decide-meerror-while-waiting-input", PRB_TDR_WAIT_INPUT, PRB_TDR_EV_ERROR, DXGI_ERROR_DEVICE_HUNG,
             S_OK, 1, 1, 0, PRB_TDR_FLUSH, "meerror", 0);
  /* 状态是别的值（开发板实测的 0xC00D6D76 与一般的失败）判失败。 */
  SelfDecide("tdr-decide-meerror-unsupported-d3d-type", PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_ERROR,
             MF_E_UNSUPPORTED_D3D_TYPE, S_OK, 1, 1, 0, PRB_TDR_FAIL, NULL, 0);
  SelfDecide("tdr-decide-meerror-e-fail", PRB_TDR_WAIT_INPUT, PRB_TDR_EV_ERROR, E_FAIL, S_OK, 1, 1, 0, PRB_TDR_FAIL,
             NULL, 0);
  /* 开发板实测：MEError 的状态是 E_FAIL，客户设备的移除原因是 0x887A0005。
   * 契约要求事件状态本身是设备失效码（MFT 的 MjdLostStatus），客户设备也丢了不能替 MFT 补上，仍判失败。 */
  SelfDecide("tdr-decide-meerror-e-fail-removed-board", PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_ERROR, E_FAIL,
             DXGI_ERROR_DEVICE_REMOVED, 1, 1, 0, PRB_TDR_FAIL, NULL, 0);
  /* 已经收到过一个 MEError：第二个判失败。 */
  SelfDecide("tdr-decide-meerror-second", PRB_TDR_WAIT_OUTPUT, PRB_TDR_EV_ERROR, DXGI_ERROR_DEVICE_REMOVED, S_OK, 1, 1,
             1, PRB_TDR_FAIL, NULL, 0);

  /* 第 6 步的末判，每一条一例。 */
  memset(&rep, 0, sizeof(rep));
  rep.framesIn = 1200;
  rep.outputs = 1200;
  rep.lastJudgeOk = 1;
  SelfJudge("tdr-judge-no-loss", &rep, 0, "no device loss was seen");
  memset(&rep, 0, sizeof(rep));
  rep.framesIn = 1200;
  rep.outputs = 4;
  rep.lossKinds = 1;
  rep.dropped = 4;
  rep.lastJudgeOk = 1;
  SelfJudge("tdr-judge-no-output-after-loss", &rep, 0, "no output came back after the first loss");
  memset(&rep, 0, sizeof(rep));
  rep.framesIn = 1200;
  rep.outputs = 1100;
  rep.lossKinds = 1;
  rep.outputsAfterLoss = 1090;
  rep.meerror = 2;
  rep.clientRebuilt = 1;
  rep.lastJudgeOk = 1;
  SelfJudge("tdr-judge-two-meerror", &rep, 0, "at most one is expected");
  memset(&rep, 0, sizeof(rep));
  rep.framesIn = 1200;
  rep.outputs = 1100;
  rep.lossKinds = 1;
  rep.outputsAfterLoss = 1090;
  rep.meerror = 1;
  rep.clientRebuilt = 1;
  rep.lastJudge = "psnr y 31.00 dB, chroma 45.00 dB (want both >= 40)";
  SelfJudge("tdr-judge-last-frame", &rep, 0, "does not pass the PSNR check");
  memset(&rep, 0, sizeof(rep));
  rep.framesIn = 3000;
  rep.outputs = 2900;
  rep.lossKinds = 2;
  rep.dropped = 100;
  rep.outputsAfterLoss = 2890;
  rep.meerror = 1;
  rep.clientRebuilt = 1;
  rep.lastJudgeOk = 1;
  SelfJudge("tdr-judge-pass", &rep, 1, NULL);

  /* 丢失之后取回几帧就停。开发板实测：重启落在第 22 帧（自建设备）与第 24 帧（客户管理器）之前，丢失之前
   * 不停；客户管理器那一轮恢复之后取回 454 帧仍在送，探针运行过了切片等它的上限。 */
  SelfKeep("tdr-keep-before-loss", 1, 0, 1);
  SelfKeep("tdr-keep-after-loss", 1, (long)PRB_TDR_AFTER_FRAMES - 1, 1);
  SelfKeep("tdr-keep-stop", 1, (long)PRB_TDR_AFTER_FRAMES, 0);
  SelfKeep("tdr-keep-stop-board", 1, 454, 0);
  SelfKeep("tdr-keep-no-tolerance", 0, 454, 1);

  if (g_SelfFails == 0) {
    printf("mjpgprobe: PASS (mode=selftest checks=%d)\n", g_SelfChecks);
    return 0;
  }
  printf("mjpgprobe: FAIL (%s)\n", g_SelfFirst);
  return 1;
}

static int Usage(void)
{
  printf("usage: mjpgprobe list [-activate]\n"
         "       mjpgprobe (-dll <full path of rk3588gpu_mjpgdec_<arch>.dll> | -enum)\n"
         "                 [-manager d3d11|none] [-adapter <DXGI index>] [-out nv12|yuy2]\n"
         "                 [-image <name>|all] [-frames <n>] [-sizechange] [-tolerate-loss]\n"
         "       mjpgprobe -selftest\n"
         "       mjpgprobe -sourcereader [-manager d3d11|none] [-adapter <DXGI index>] [-frames <n>] [-expect-ours]\n"
         "       mjpgprobe -camera (-list | [-manager d3d11|none] [-adapter <DXGI index>] [-frames <n>] [-expect-ours])\n"
         "       defaults: -manager d3d11 -out nv12 -image jpeg-testorig; -image all sends ten decode images and\n"
         "       then four reject images; -sourcereader writes 30 frames and -camera reads 120 frames; -tolerate-loss\n"
         "       needs -frames and counts the frames the MFT drops\n");
  return 2;
}

int wmain(int argc, WCHAR **argv)
{
  PrbArgs a;
  int rc;

  /* 崩溃与找不到文件时不弹系统错误框，失败只写 FAIL 行。 */
  (void)SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
  /* 标准输出不缓冲：程序被看门狗或外部超时结束时，已写出的行仍然保留。 */
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc < 2) return Usage();
  rc = ParseArgs(argc, argv, &a);
  if (rc != 0) {
    if (rc == 2 && (argc == 2 || wcscmp(argv[1], L"-help") == 0)) return Usage();
    return rc;
  }
  if (a.selfTest) return RunSelfTest();
  if (a.listMode) {
    HRESULT hr;

    (void)CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    if (FAILED(hr)) {
      printf("mjpgprobe: FAIL (MFStartup failed (hr=0x%08lX))\n", (unsigned long)hr);
      CoUninitialize();
      return 1;
    }
    rc = CmdList(&a);
    MFShutdown();
    CoUninitialize();
    return rc;
  }
  if (a.sourceReader) return RunSourceReader(&a);
  if (a.camera) return RunCamera(&a);
  return RunDecode(&a);
}
