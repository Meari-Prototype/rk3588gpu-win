/*
 * gpu-win/mesa/tests/vkswap/vkswap.c：不经 zink 的 Win32 WSI 探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 *
 * 缘起：板上 wgltri（zink → PanVK）画完三角形后在 glReadPixels 里先报 "zink: swapchain killed" 再 0xC0000005；
 * zink 不打 vkQueuePresentKHR / vkAcquireNextImageKHR 的 VkResult（zink_kopper.c、）。本程序直接走
 * 同一套 Mesa win32 WSI（PanVK 在 Windows 上 sw_device=true、没有 D3D12 队列 → 恒走 CPU 图像 + GDI StretchBlt 呈现，
 * panvk_wsi.c、wsi_common_win32.cpp/），把每一步的 VkResult 打出来。
 *
 * 流程（每步打印 "[时刻] 步骤 -> VkResult 耗时"）：
 *   隐藏窗口（256x256 客户区、CS_OWNDC，与 wgltri 同款，不 ShowWindow；打印会话号、窗口站是否交互、主显示设备）→
 *   GDI 自检（照抄 WSI 软件呈现：GetDC → CreateCompatibleDC → CreateDIBSection(32bpp top-down) → StretchBlt(窗口 DC ←
 *   内存 DC)；主线程一次、工作线程一次（zink 的 present 在 flush 线程上）；失败不退出，只记进 "GDI probe" 行）→
 *   LoadLibraryW(vulkan-1.dll) → vkCreateInstance（VK_KHR_surface + VK_KHR_win32_surface [+ VK_EXT_debug_utils]）→
 *   选设备（名字含 "Mali" 的第一个，没有就第 0 个）→ vkCreateWin32SurfaceKHR → 各队列族 SurfaceSupport /
 *   Win32PresentationSupport、Capabilities、Formats、PresentModes 全打印 → vkCreateDevice（VK_KHR_swapchain，第一个
 *   GRAPHICS 且能 present 的队列族）→ vkCreateSwapchainKHR（2 张夹到 [min,max]、FIFO、第一个格式、
 *   COLOR_ATTACHMENT|TRANSFER_DST）→ vkGetSwapchainImagesKHR → 3 帧：acquire（帧 0 semaphore+fence、帧 1 只 semaphore、
 *   帧 2 只 fence）→ 录 UNDEFINED→TRANSFER_DST + vkCmdClearColorImage（固定深灰）+ →PRESENT_SRC → vkQueueSubmit →
 *   vkQueuePresentKHR → 等提交 fence → 拆除（vkDeviceWaitIdle 起逐个 Destroy）。
 *   present 失败时补一次 vkAcquireNextImageKHR(timeout 0) 并打出结果（zink 读回前做的正是这一步），然后退出。
 * 结果：最后两行 "GDI probe: main=<ok|FAIL(err N)> worker=<…>" 与 "RESULT pass exit=0" 或
 *   "RESULT step=<步骤> result=<VkResult> exit=<码>"。
 * 退出码（vkgfx 口径）：0 全过；2 vulkan-1.dll / 入口缺；3 缺实例扩展或 vkCreateInstance 失败；4 某步 Vulkan 调用失败；
 *   5 TIMEOUT（-t 看门狗）；6 无物理设备 / 无能 present 的队列族 / 缺 VK_KHR_swapchain；8 窗口失败；10 abort()；
 *   64 用法错误；0xC00000xx 崩溃（先打 CRASH 段）。失败路径用 TerminateProcess 结束，不运行驱动的 DLL 卸载。
 * 用法：vkswap [-t <超时 ms>] [-show] [-frames N] [-size WxH] [-mode fifo|mailbox|immediate|latest]
 *        [-monitor <序号|名字>] [-h]；其余参数见下文
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX，链 user32.lib gdi32.lib；不链 vulkan-1.lib）。
 *
 * 运行模式：-show/-frames/-size/-mode 任一出现时，窗口按 -size 建（-show 才可见）、运行 -frames
 * 帧；vkAcquireNextImageKHR 与 vkQueuePresentKHR 单独计时；拆除前打一行 STATS：帧数、墙钟、
 * 帧率、每帧 CPU 时间（GetProcessTimes 的差 ÷ 帧数）、两者耗时的均值与最大、实际呈现模式与尺寸、进程里是否已加载
 * d3d11.dll 与 dcomp.dll（GetModuleHandleW 只查不加载）。请求的呈现模式表面不支持时退回 FIFO 并写一行原因。
 * 不带新参数时为探针形态，输出除版本行外逐行不变（板上旧证据要逐行对照）。
 *
 * 画面：两种模式的背景都是固定深灰（显示值 0x40，与 GDI 自检的填充值相同，窗口出现后背景不再变）；运行模式另画一个
 * 48x48 的灰块（0x90），按时间以 240 像素/秒左右往返平移，证明呈现在运行。灰块用 vkCmdFillBuffer 填缓冲 +
 * vkCmdCopyBufferToImage 拷进交换链图像，只认每像素 4 字节的 8 位 RGBA/BGRA 格式（灰色与通道顺序无关）；
 * 别的格式只画背景并打一行说明。规则见 docs/testing/display-safety.md。
 *
 * -show 的窗口从出现那一刻起就是深灰：DWM 拿到新窗口第一帧内容之前（电脑上约 0.3 s）会把客户区画成白底，
 * 因此先 cloak 再显示，用背景刷擦成深灰，DwmFlush 等 DWM 收下这一帧再取消 cloak。输出除版本行外不变。
 *
 * HDR、呈现等待与独占全屏的探针共五组参数。画面不变：固定深灰背景加一个 48x48 的慢速平移小灰块；
 * -fse 的窗口盖满显示器，画面相同。颜色按格式与色彩空间换算：背景 40 尼特、灰块 80 尼特，SDR 的显示值是
 * 0x40 与 0x90，HDR10 用 ST2084 的 10 位码值，scRGB 用 0.5 与 1.0（1.0 为 80 尼特）。10 位与 FP16 的灰块按
 * 像素填充（4 字节与 8 字节），不只写 8 位灰块。不带这些参数的输出除版本行外逐行不变。画面规则见
 * docs/testing/display-safety.md。
 *
 *   -list               隐藏窗口，打印全部格式与色彩空间、四个呈现扩展、VK_EXT_full_screen_exclusive 与
 *                       VkSurfaceCapabilitiesFullScreenExclusiveEXT，不呈现；另打印窗口所在的显示器与该显示器
 *                       IDXGIOutput6::GetDesc1 的 ColorSpace、BitsPerColor、MaxLuminance。
 *   -monitor <序号|名字> 列出全部显示器（EnumDisplayMonitors 的次序，从 0 起），把窗口放到所选显示器工作区的
 *                       左上角再各偏 64 像素；名字是设备名（例如 \\.\DISPLAY10，不分大小写）。只改位置，窗口
 *                       尺寸与画面不变；与 -fse 同用时盖满所选显示器。选不到时以退出码 64 结束。
 *   -fmt bgra8|rgb10|fp16、-cs srgb|hdr10|scrgb
 *                       按表面格式选一项；表面不支持这一组合时打印原因，以退出码 4 结束。
 *   -images N           建链的 minImageCount 取 max(N, caps.minImageCount)，再按 maxImageCount 截（2～8）。
 *                       合成交换链的缓冲数是 MAX2(minImageCount, 2)，请求 3 张即 3 个缓冲。
 *   -trace              运行模式每帧写一行 FRAME <帧号> img <图像序号> x <灰块横坐标> qpc_us <微秒>；
 *                       带 -show 时第一帧之前另写 client 与 marker path 两行。画面不变。
 *   -hdrmeta            每 30 帧调一次 vkSetHdrMetadataEXT，元数据固定为 BT.2020、600 尼特。
 *   -pwait 1|2          每帧带呈现标识，呈现后等这一帧（一代用 vkWaitForPresentKHR，二代用 vkWaitForPresent2KHR），
 *                       结束时打等待用时的均值、最大、VK_TIMEOUT 次数与停滞次数，另运行五项小测。二代先经
 *                       vkGetPhysicalDeviceSurfaceCapabilities2KHR 核对表面支持两项，两条链都带
 *                       PRESENT_ID_2 与 PRESENT_WAIT_2 两个建链标志（规范的有效用法要求）。
 *   -pwait-present-only 只带标识不等待，用来看限速：帧数与 595 个刷新周期比总用时。
 *   -mode latest        选 VK_PRESENT_MODE_FIFO_LATEST_READY_KHR；需要设备扩展 VK_KHR_present_mode_fifo_latest_ready
 *                       与特性 presentModeFifoLatestReady。表面不列这一模式时退回 FIFO 并写一行原因。
 *   -maint1             交换链维护扩展的探针：查 FIFO 的兼容组与缩放能力、逐帧换模式、每帧带呈现栅栏并等上一帧的
 *                       栅栏、释放一张图像再取回。末行 RESULT maint1 frames=… failures=… exit=…；扩展或特性缺失时
 *                       写 skip=unsupported 并以 0 退出。画面与运行模式相同。扩展取 KHR 与 EXT 两代名字里
 *                       加载器列出的一代，选法见 maint1_pick_device 前的说明。
 *   -selftest           只运行纯函数的自测（维护扩展两代名字的选择），不加载 vulkan-1.dll、不开窗口；
 *                       末行 RESULT pass=… fail=… skip=0 exit=…（mesa/tests/common/probe_result.h）。
 *   -fse acquire|release|off
 *                       盖满显示器的无边框窗口，按 APPLICATION_CONTROLLED 建链；取得、呈现、放掉、丢失、再取得
 *                       各打印 VkResult，全屏切换之间停留不少于 3 s。
 *   -twowin             一个进程两个可见窗口、两条线程各自呈现自己的链（同一台设备、同一个队列族），验同一
 *                       进程内多条交换链并发呈现时的锁（docs/vulkan/wsi/hw-present/testing.md 第 8 步）。两个
 *                       窗口并排、画面相同：固定深灰背景加 48x48 慢速平移灰块，先 cloak 再以深色显示，整轮都
 *                       不消失。末行 RESULT twowin windows=2 threads=2 frames=… failures=… exit=…。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#define COBJMACROS
#include <windows.h>
#include "probe_umd_id.h"
#include <dxgi1_6.h>

#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#include "../common/probe_result.h" /* -selftest 的末行写法 */

#define VKSWAP_VERSION "1.7 (gpu-win WSI probe, 2026-12-06)"
#define WIN_W 256u
#define WIN_H 256u
#define FRAMES 3
/* 画面设计：背景每帧相同，只让一个 48x48 小灰块平滑移动来证明呈现在运行；灰块按时间移动，帧率再高也不会变成跳动。
 * 禁止改为整窗换色或任何频闪画面：闪烁会诱发光敏性癫痫，伤害无法挽回，这是本项目的 P0 安全规则，严重程度高于
 * 损坏设备和泄露凭据。改画面前先读 docs/testing/display-safety.md。 */
#define BG_GRAY 0x40u          /* 背景显示值，与 gdi_probe 的 memset 值相同 */
#define MARK_GRAY 0x90u        /* 灰块显示值 */
#define MARK_SIDE 48u          /* 灰块边长，规则上限 64 */
#define MARK_SPEED_PX_S 240.0  /* 灰块平移速度：按时间算，与帧率无关 */
#define MAX_IMAGES 8u
#define MAX_LIST 32u
#define WAIT_NS 5000000000ull /* acquire / fence 等待上限 5 s */
/* 颜色：背景 40 尼特、灰块 80 尼特。10 位码值来自 ST2084（HDR10）与显示值的换算，FP16 的 1.0 为 80 尼特。
 * 10 位与 FP16 的灰块按像素填充，像素分别为 4 字节与 8 字节。 */
#define ST2084_BG_CODE 429u    /* 40 尼特的 ST2084 10 位全范围码值 */
#define ST2084_MARK_CODE 497u  /* 80 尼特 */
#define SDR10_BG_CODE 257u     /* 显示值 0x40 的 10 位码值 */
#define SDR10_MARK_CODE 578u   /* 显示值 0x90 的 10 位码值 */
#define SCRGB_BG 0.5f          /* 40 尼特，1.0 为 80 尼特 */
#define SCRGB_MARK_HALF 0x3C00u /* 半精度的 1.0，80 尼特 */
/* 呈现等待与独占全屏的时长 */
#define PWAIT_SMALL_TIMEOUT_NS 100000000ull /* 小测的超时 100 ms */
#define PWAIT_WAIT_TIMEOUT_NS 3000000000ull /* 每帧等待上限 3 s */
#define PWAIT_STALL_MS 2000.0               /* 2 s 没有进展算一次停滞 */
#define FSE_DWELL_MS 3000.0                 /* 全屏切换之间在同一状态停留不少于 3 s */
#define HDRMETA_EVERY 30u                   /* 每 30 帧设一次元数据 */

enum {
   EXIT_PASS = 0,
   EXIT_NO_LOADER = 2,
   EXIT_INSTANCE = 3,
   EXIT_VK_ERROR = 4,
   EXIT_TIMEOUT = 5,
   EXIT_NO_DEVICE = 6,
   EXIT_WINDOW = 8,
   EXIT_ABORT = 10,
   EXIT_USAGE = 64,
};

static const char *volatile g_step = "startup";
static char g_step_buf[128];
static char g_gdi_summary[128] = "not run";
static uint32_t g_timeout_ms = 20000;
static LARGE_INTEGER g_qpf, g_qpc0;
static double g_t0;
/* 运行模式：任一新参数出现即启用；不带新参数时全部保持缺省值，探针行为与输出逐行不变 */
static int g_run_mode;
static int g_show;                                   /* -show：可见窗口（会话 0 里 StretchBlt 会失败） */
/* -twowin：一个进程两个可见窗口、两条线程各自呈现自己的链（同一台设备、同一个队列族）。用途见
 * docs/vulkan/wsi/hw-present/testing.md 第 8 步：同一进程里多条交换链在不同线程上同时呈现，才会并发
 * 使用驱动的同一个即时上下文。画面规则见 docs/testing/display-safety.md：两个窗口都是固定深灰背景
 * 加同一个 48x48 慢速平移灰块，不闪、不高对比、不滚动条纹。 */
static int g_twowin;
/* -twowin 时 submit 与 present 的外部同步：队列族通常只报 1 条队列，两条线程共用它，规范要求
 * vkQueueSubmit / vkQueuePresentKHR 的外部同步由调用方给；有第二条队列时各用各的队列、不加锁。
 * 别的模式（单线程）不用这把锁。 */
static CRITICAL_SECTION *g_queue_lock;
static uint32_t g_frames = FRAMES;                   /* -frames N，缺省 3 帧与探针模式相同 */
static uint32_t g_size_w = WIN_W, g_size_h = WIN_H;  /* -size WxH：窗口客户区与交换链尺寸 */
static int g_has_req_mode;                           /* -mode 出现过 */
static VkPresentModeKHR g_req_mode;                  /* -mode 请求的呈现模式 */
static uint32_t g_images;                            /* -images N：请求的 minImageCount，0 未指定 */
static int g_trace;                                  /* -trace：每帧写一行 FRAME */
static VkPresentModeKHR g_act_mode = VK_PRESENT_MODE_FIFO_KHR; /* 交换链实际用的呈现模式（STATS 行） */
static uint32_t g_act_w = WIN_W, g_act_h = WIN_H;    /* 交换链实际尺寸（STATS 行） */
static VkClearColorValue g_bg_clear;                 /* 背景清屏值：按交换链格式换算，显示值为 BG_GRAY 或 40 尼特 */
static VkBuffer g_mark_buf = VK_NULL_HANDLE;         /* 灰块像素源；VK_NULL_HANDLE = 格式不认，不画灰块 */
static uint32_t g_mark_side;                         /* 灰块实际边长：MARK_SIDE 夹到交换链尺寸以内 */
static uint32_t g_mark_fill;                         /* 灰块像素的 4 字节填充值；8 字节像素重复两次 */
static uint32_t g_mark_bpp;                          /* 灰块像素的字节数：4 或 8；0 表示格式不支持 */
static int g_mark_filled;                            /* 灰块像素源已经填过；只填一次 */

/* VK-WSI 探针的参数与状态。不带这些参数时全部保持缺省值，原形态的输出不变。 */
static int g_list;                                   /* -list：只打印格式、扩展与全屏独占能力 */
static int g_req_fmt = -1;                           /* -fmt：0 bgra8、1 rgb10、2 fp16；-1 未指定 */
static int g_req_cs = -1;                            /* -cs：0 srgb、1 hdr10、2 scrgb；-1 未指定 */
static int g_hdrmeta;                                /* -hdrmeta：每 30 帧设一次元数据 */
static int g_pwait;                                  /* -pwait：0 未启用、1 一代、2 二代 */
static int g_pwait_only;                             /* -pwait-present-only：带标识但不等待 */
static int g_maint1;                                 /* -maint1：交换链维护扩展的探针 */
static uint32_t g_maint1_frames;                     /* -maint1 实际呈现的帧数（RESULT 行） */
static int g_fse;                                    /* -fse：0 未指定、1 acquire、2 release、3 off */
static HMONITOR g_hmon;                              /* 独占全屏的目标显示器；-list 与 -fse 用 */
static const char *g_monitor_arg;                    /* -monitor：显示器序号或设备名；NULL 未指定 */
static uint64_t g_present_id;                        /* 呈现标识，从 1 起递增 */
static int g_check_failures;                         /* 小测与小步失败的条数，写进末行 RESULT */

/* ---- 崩溃 / abort / 看门狗（vkmini.c 同法的精简版） --------------------------------------------------------- */
#if defined(_M_ARM64)
#define CTX_PC(c) ((c).Pc)
#elif defined(_M_X64)
#define CTX_PC(c) ((c).Rip)
#else
#error "vkswap: only x64 and ARM64 are supported"
#endif

static void
print_addr(const char *label, DWORD64 addr)
{
   HMODULE mod = NULL;
   char path[MAX_PATH];
   if (addr != 0 &&
       GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCSTR)(uintptr_t)addr, &mod) &&
       mod != NULL && GetModuleFileNameA(mod, path, (DWORD)sizeof(path)) != 0) {
      const char *base = strrchr(path, '\\');
      fprintf(stderr, "  %-4s 0x%016llx  %s+0x%llx\n", label, (unsigned long long)addr, base ? base + 1 : path,
              (unsigned long long)(addr - (DWORD64)(uintptr_t)mod));
   } else {
      fprintf(stderr, "  %-4s 0x%016llx\n", label, (unsigned long long)addr);
   }
}

static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   CONTEXT ctx = *ep->ContextRecord;
   fflush(stdout);
   fprintf(stderr, "\nCRASH: exception 0x%08lx during step '%s'\n", (unsigned long)ep->ExceptionRecord->ExceptionCode,
           g_step);
   print_addr("pc", (DWORD64)(uintptr_t)ep->ExceptionRecord->ExceptionAddress);
   for (int i = 0; i < 16; i++) { /* .pdata 回溯；第 0 帧无展开信息时按叶函数处理 */
      const DWORD64 pc = CTX_PC(ctx);
      DWORD64 image_base = 0;
      PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(pc, &image_base, NULL);
      if (fn != NULL) {
         PVOID handler_data = NULL;
         DWORD64 establisher = 0;
         RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, pc, fn, &ctx, &handler_data, &establisher, NULL);
      } else if (i == 0) {
#if defined(_M_ARM64)
         ctx.Pc = ctx.Lr;
#else
         ctx.Rip = *(DWORD64 *)(uintptr_t)ctx.Rsp;
         ctx.Rsp += 8;
#endif
      } else {
         break;
      }
      if (CTX_PC(ctx) == 0 || CTX_PC(ctx) == pc)
         break;
      char label[8];
      snprintf(label, sizeof(label), "#%d", i + 1);
      print_addr(label, CTX_PC(ctx));
   }
   fprintf(stderr, "GDI probe: %s\nRESULT step=%s result=CRASH exit=crash\n", g_gdi_summary, g_step);
   fflush(stderr);
   return EXCEPTION_EXECUTE_HANDLER;
}

static void
on_abort(int sig)
{
   (void)sig;
   fflush(stdout);
   fprintf(stderr, "\nABORT: abort() during step '%s' (Mesa assert / unreachable?)\nGDI probe: %s\n"
                   "RESULT step=%s result=abort exit=%d\n",
           g_step, g_gdi_summary, g_step, EXIT_ABORT);
   fflush(stderr);
   _exit(EXIT_ABORT);
}

static DWORD WINAPI
watchdog(LPVOID p)
{
   (void)p;
   Sleep(g_timeout_ms);
   fflush(stdout);
   fprintf(stderr, "\nTIMEOUT: no result after %u ms (stuck in step '%s')\nGDI probe: %s\n"
                   "RESULT step=%s result=TIMEOUT exit=%d\n",
           g_timeout_ms, g_step, g_gdi_summary, g_step, EXIT_TIMEOUT);
   fflush(stderr);
   TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
   return 0;
}

/* ---- 步骤与结果 ------------------------------------------------------------------------------------------- */
static double
now_ms(void)
{
   LARGE_INTEGER c;
   QueryPerformanceCounter(&c);
   return (double)(c.QuadPart - g_qpc0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

/* 两个 QPC 时刻之间的毫秒数（运行模式给单次 acquire / present 计时用） */
static double
elapsed_ms(LARGE_INTEGER a, LARGE_INTEGER b)
{
   return (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

/* QPC 的值换成绝对微秒。-trace 的 FRAME 行用这个时钟，与 WSI 的 wsi: frame 行、
 * capprobe -track 的 qpc_us 同一时基，便于逐帧对照 */
static unsigned long long
qpc_us(LARGE_INTEGER v)
{
   return (unsigned long long)((double)v.QuadPart * 1000000.0 / (double)g_qpf.QuadPart);
}

static void
step(const char *name)
{
   snprintf(g_step_buf, sizeof(g_step_buf), "%s", name);
   g_step = g_step_buf;
   g_t0 = now_ms();
   printf("[%10.3f ms] %-46s", g_t0, name);
   fflush(stdout);
}

static const char *
vk_result_str(VkResult r)
{
   switch (r) {
#define R(x) case x: return #x;
   R(VK_SUCCESS) R(VK_NOT_READY) R(VK_TIMEOUT) R(VK_EVENT_SET) R(VK_EVENT_RESET) R(VK_INCOMPLETE)
   R(VK_ERROR_OUT_OF_HOST_MEMORY) R(VK_ERROR_OUT_OF_DEVICE_MEMORY) R(VK_ERROR_INITIALIZATION_FAILED)
   R(VK_ERROR_DEVICE_LOST) R(VK_ERROR_MEMORY_MAP_FAILED) R(VK_ERROR_LAYER_NOT_PRESENT)
   R(VK_ERROR_EXTENSION_NOT_PRESENT) R(VK_ERROR_FEATURE_NOT_PRESENT) R(VK_ERROR_INCOMPATIBLE_DRIVER)
   R(VK_ERROR_TOO_MANY_OBJECTS) R(VK_ERROR_FORMAT_NOT_SUPPORTED) R(VK_ERROR_FRAGMENTED_POOL) R(VK_ERROR_UNKNOWN)
   R(VK_ERROR_OUT_OF_POOL_MEMORY) R(VK_ERROR_INVALID_EXTERNAL_HANDLE) R(VK_ERROR_FRAGMENTATION)
   R(VK_ERROR_SURFACE_LOST_KHR) R(VK_ERROR_NATIVE_WINDOW_IN_USE_KHR) R(VK_SUBOPTIMAL_KHR)
   R(VK_ERROR_OUT_OF_DATE_KHR) R(VK_ERROR_INCOMPATIBLE_DISPLAY_KHR) R(VK_ERROR_VALIDATION_FAILED_EXT)
   R(VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT)
#undef R
   default: return "VK_RESULT_?";
   }
}

static _Noreturn void
fail(int code, const char *result)
{
   printf("GDI probe: %s\nRESULT step=%s result=%s exit=%d\n", g_gdi_summary, g_step, result, code);
   fflush(stdout);
   fflush(stderr);
   TerminateProcess(GetCurrentProcess(), (UINT)code); /* 不运行 DLL 卸载：驱动拆除出事不该盖掉这里的结论 */
   _exit(code);
}

/* 打印 VkResult 与耗时；VK_SUCCESS / VK_SUBOPTIMAL_KHR / VK_INCOMPLETE 之外一律失败退出（VK_TIMEOUT、VK_NOT_READY 也算） */
static void
vk_check(VkResult r, int code)
{
   printf(" -> %s  %9.3f ms\n", vk_result_str(r), now_ms() - g_t0);
   fflush(stdout);
   if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR && r != VK_INCOMPLETE)
      fail(code, vk_result_str(r));
}

#define VK_STEP(name, call)                                                                                            \
   do {                                                                                                                \
      step(name);                                                                                                      \
      vk_check((call), EXIT_VK_ERROR);                                                                                 \
   } while (0)

static void
done(void)
{
   printf(" ok  %9.3f ms\n", now_ms() - g_t0);
   fflush(stdout);
}

/* ---- Vulkan 入口（VK_NO_PROTOTYPES：全部经 vkGetInstanceProcAddr / vkGetDeviceProcAddr 取） ------------------- */
#define GLOBAL_FUNCS(X) X(vkEnumerateInstanceExtensionProperties) X(vkCreateInstance)
#define INSTANCE_FUNCS(X)                                                                                              \
   X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)                                 \
   X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice)               \
   X(vkGetDeviceProcAddr) X(vkCreateWin32SurfaceKHR) X(vkDestroySurfaceKHR) X(vkGetPhysicalDeviceSurfaceSupportKHR)   \
   X(vkGetPhysicalDeviceWin32PresentationSupportKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                     \
   X(vkGetPhysicalDeviceSurfaceFormatsKHR) X(vkGetPhysicalDeviceSurfacePresentModesKHR)
#define DEVICE_FUNCS(X)                                                                                                \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR)         \
   X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR) X(vkCreateCommandPool)                    \
   X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkResetCommandBuffer) X(vkBeginCommandBuffer)                \
   X(vkEndCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdClearColorImage) X(vkQueueSubmit) X(vkCreateSemaphore)        \
   X(vkDestroySemaphore) X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences) X(vkCreateBuffer)     \
   X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory)      \
   X(vkCmdFillBuffer) X(vkCmdCopyBufferToImage)
#define DECLARE(f) static PFN_##f f;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
static PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT;
static PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT;
GLOBAL_FUNCS(DECLARE)
INSTANCE_FUNCS(DECLARE)
DEVICE_FUNCS(DECLARE)
#undef DECLARE
/* 新功能的入口按需取：原形态不取这些入口，缺入口的驱动上原形态的行为不变。
 * vkGetPhysicalDeviceSurfaceCapabilities2KHR 走实例，其余走设备。 */
static PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR vkGetPhysicalDeviceSurfaceCapabilities2KHR;
static PFN_vkGetPhysicalDeviceFeatures2 vkGetPhysicalDeviceFeatures2;
static PFN_vkWaitForPresentKHR vkWaitForPresentKHR;
static PFN_vkWaitForPresent2KHR vkWaitForPresent2KHR;
static PFN_vkSetHdrMetadataEXT vkSetHdrMetadataEXT;
static PFN_vkAcquireFullScreenExclusiveModeEXT vkAcquireFullScreenExclusiveModeEXT;
static PFN_vkReleaseFullScreenExclusiveModeEXT vkReleaseFullScreenExclusiveModeEXT;
static PFN_vkReleaseSwapchainImagesKHR vkReleaseSwapchainImagesKHR;

static VKAPI_ATTR VkBool32 VKAPI_CALL
debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT types,
         const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
   (void)types;
   (void)user;
   printf("\n    VK_DEBUG %s: %.400s\n", sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ? "ERROR" : "WARN",
          data != NULL && data->pMessage != NULL ? data->pMessage : "?");
   fflush(stdout);
   return VK_FALSE;
}

static int
has_ext(const VkExtensionProperties *e, uint32_t n, const char *name)
{
   for (uint32_t i = 0; i < n; i++)
      if (strcmp(e[i].extensionName, name) == 0)
         return 1;
   return 0;
}

static const char *
fmt_name(VkFormat f)
{
   switch (f) {
   case VK_FORMAT_B8G8R8A8_UNORM: return "B8G8R8A8_UNORM";
   case VK_FORMAT_B8G8R8A8_SRGB: return "B8G8R8A8_SRGB";
   case VK_FORMAT_R8G8B8A8_UNORM: return "R8G8B8A8_UNORM";
   case VK_FORMAT_R8G8B8A8_SRGB: return "R8G8B8A8_SRGB";
   case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return "A2B10G10R10_UNORM_PACK32";
   case VK_FORMAT_A2R10G10B10_UNORM_PACK32: return "A2R10G10B10_UNORM_PACK32";
   case VK_FORMAT_R16G16B16A16_SFLOAT: return "R16G16B16A16_SFLOAT";
   default: return "?";
   }
}

static const char *
pm_name(VkPresentModeKHR m)
{
   switch (m) {
   case VK_PRESENT_MODE_IMMEDIATE_KHR: return "IMMEDIATE";
   case VK_PRESENT_MODE_MAILBOX_KHR: return "MAILBOX";
   case VK_PRESENT_MODE_FIFO_KHR: return "FIFO";
   case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "FIFO_RELAXED";
   case VK_PRESENT_MODE_FIFO_LATEST_READY_KHR: return "fifo_latest_ready";
   default: return "?";
   }
}

/* 表面模式列表一行用的名字：后加的这一模式在列表里仍印 "?"，使不带 -maint1、-mode latest 时 -list
 * 的输出逐行不变（便于按行对照已有记录）。本程序自己请求或用维护扩展时才写它的名字。 */
static const char *
pm_list_name(VkPresentModeKHR m)
{
   return m == VK_PRESENT_MODE_FIFO_LATEST_READY_KHR ? "?" : pm_name(m);
}

/* MAINT1 行的模式名用小写，与切片判据里的写法一致 */
static const char *
pm_tag(VkPresentModeKHR m)
{
   switch (m) {
   case VK_PRESENT_MODE_IMMEDIATE_KHR: return "immediate";
   case VK_PRESENT_MODE_MAILBOX_KHR: return "mailbox";
   case VK_PRESENT_MODE_FIFO_KHR: return "fifo";
   case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "fifo_relaxed";
   case VK_PRESENT_MODE_FIFO_LATEST_READY_KHR: return "fifo_latest_ready";
   default: return "?";
   }
}

static const char *
cs_name(VkColorSpaceKHR cs)
{
   switch (cs) {
   case VK_COLOR_SPACE_SRGB_NONLINEAR_KHR: return "SRGB_NONLINEAR";
   case VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT: return "EXTENDED_SRGB_LINEAR";
   case VK_COLOR_SPACE_HDR10_ST2084_EXT: return "HDR10_ST2084";
   default: return "?";
   }
}

static const char *
fse_name(int mode)
{
   switch (mode) {
   case 1: return "acquire";
   case 2: return "release";
   case 3: return "off";
   default: return "none";
   }
}

/* 每像素 4 字节、8 位通道的格式：灰色三通道相同，RGBA 与 BGRA 的字节序不影响结果，灰块可以直接按字节填 */
static int
mark_format_ok(VkFormat f)
{
   switch (f) {
   case VK_FORMAT_B8G8R8A8_UNORM:
   case VK_FORMAT_B8G8R8A8_SRGB:
   case VK_FORMAT_R8G8B8A8_UNORM:
   case VK_FORMAT_R8G8B8A8_SRGB:
   case VK_FORMAT_A8B8G8R8_UNORM_PACK32:
   case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
      return 1;
   default:
      return 0;
   }
}

/* 背景清屏值。SRGB 格式的清屏值是线性值，写入时再编码，所以先把显示值解码成线性，
 * 两种格式上显示出来都是 BG_GRAY，与 GDI 自检画的灰一致 */
static VkClearColorValue
bg_clear_for(VkFormat f)
{
   VkClearColorValue cc;
   float v = (float)BG_GRAY / 255.0f;
   if (f == VK_FORMAT_B8G8R8A8_SRGB || f == VK_FORMAT_R8G8B8A8_SRGB || f == VK_FORMAT_A8B8G8R8_SRGB_PACK32)
      v = v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
   cc.float32[0] = v;
   cc.float32[1] = v;
   cc.float32[2] = v;
   cc.float32[3] = 1.0f;
   return cc;
}

/* 按格式与色彩空间定背景与灰块的取值。8 位按显示值 0x40 与 0x90；10 位的 SDR 用显示值的 10 位码值，
 * HDR10 用 40 与 80 尼特的 ST2084 码值；FP16（scRGB，1.0 为 80 尼特）用 0.5 与 1.0。
 * 灰块的像素按格式打包：10 位为 A2B10G10R10 的一个 4 字节像素（A 取 3），FP16 为四个半精度像素分量，
 * 4 字节填充值重复两次就是 8 字节像素。不认的格式只画背景。 */
static void
set_colors(VkFormat f, VkColorSpaceKHR cs)
{
   g_mark_bpp = 0;
   g_mark_fill = 0;
   if (f == VK_FORMAT_A2B10G10R10_UNORM_PACK32) {
      const int hdr = cs == VK_COLOR_SPACE_HDR10_ST2084_EXT;
      const uint32_t code = hdr ? ST2084_BG_CODE : SDR10_BG_CODE;
      const uint32_t mark = hdr ? ST2084_MARK_CODE : SDR10_MARK_CODE;
      const float v = (float)code / 1023.0f;
      g_bg_clear.float32[0] = v;
      g_bg_clear.float32[1] = v;
      g_bg_clear.float32[2] = v;
      g_bg_clear.float32[3] = 1.0f;
      g_mark_fill = (3u << 30) | (mark << 20) | (mark << 10) | mark;
      g_mark_bpp = 4;
   } else if (f == VK_FORMAT_R16G16B16A16_SFLOAT) {
      g_bg_clear.float32[0] = SCRGB_BG;
      g_bg_clear.float32[1] = SCRGB_BG;
      g_bg_clear.float32[2] = SCRGB_BG;
      g_bg_clear.float32[3] = 1.0f;
      g_mark_fill = (SCRGB_MARK_HALF << 16) | SCRGB_MARK_HALF;
      g_mark_bpp = 8;
   } else {
      g_bg_clear = bg_clear_for(f);
      if (mark_format_ok(f)) {
         g_mark_fill = 0xFF000000u | (MARK_GRAY << 16) | (MARK_GRAY << 8) | MARK_GRAY;
         g_mark_bpp = 4;
      }
   }
}

/* -fmt 与 -cs 指定的格式在表面列表中的下标；8 位接受 B8G8R8A8 的两种格式（先出现的为准）。
 * 没有这一组合时打印两项取值与列表条数并返回 -1。 */
static int
pick_surface_format(const VkSurfaceFormatKHR *fmts, uint32_t nfmt)
{
   const VkColorSpaceKHR cs = g_req_cs == 1   ? VK_COLOR_SPACE_HDR10_ST2084_EXT
                              : g_req_cs == 2 ? VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT
                                              : VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
   VkFormat f = VK_FORMAT_B8G8R8A8_UNORM;
   if (g_req_fmt == 1)
      f = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
   else if (g_req_fmt == 2)
      f = VK_FORMAT_R16G16B16A16_SFLOAT;
   else if (g_req_cs == 1)
      f = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
   else if (g_req_cs == 2)
      f = VK_FORMAT_R16G16B16A16_SFLOAT;
   for (uint32_t i = 0; i < nfmt; i++) {
      const int fmt_match =
         f == VK_FORMAT_B8G8R8A8_UNORM
            ? fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM || fmts[i].format == VK_FORMAT_B8G8R8A8_SRGB
            : fmts[i].format == f;
      if (fmt_match && fmts[i].colorSpace == cs)
         return (int)i;
   }
   printf("    unsupported: format %d (%s) with colorSpace %d (%s) is not in the surface's %u entries\n",
          (int)f, fmt_name(f), (int)cs, cs_name(cs), nfmt);
   return -1;
}

/* ---- 窗口与 GDI 自检 ----------------------------------------------------------------------------------------- */
/* 首帧之前客户区就要是深灰，避免整窗白闪（P0 安全规则，见 docs/testing/display-safety.md）：DWM 拿到新窗口第一帧
 * 内容之前（电脑上约 0.3 s）把客户区画成白底，背景刷盖不住，1080p 窗口在深色桌面上会先白一下。所以先 cloak 再
 * 显示，用背景刷擦成深灰，DwmFlush 等 DWM 收下这一帧再取消 cloak。dwmapi 运行时取（构建脚本只放行白名单里的
 * DLL），取不到或 cloak 失败时正常显示。DWMWA_CLOAK = 13、DwmFlush [SDK: um/dwmapi.h] */
static void
show_window_dark(HWND hwnd)
{
   typedef HRESULT(WINAPI * PFN_DWM_SET_ATTR)(HWND h, DWORD attr, LPCVOID val, DWORD size);
   typedef HRESULT(WINAPI * PFN_DWM_FLUSH)(void);
   HMODULE dwm = LoadLibraryA("dwmapi.dll");
   PFN_DWM_SET_ATTR set_attr = dwm ? (PFN_DWM_SET_ATTR)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute") : NULL;
   PFN_DWM_FLUSH flush = dwm ? (PFN_DWM_FLUSH)(void *)GetProcAddress(dwm, "DwmFlush") : NULL;
   const BOOL on = TRUE, off = FALSE;
   const int cloaked = set_attr != NULL && SUCCEEDED(set_attr(hwnd, 13u /* DWMWA_CLOAK */, &on, (DWORD)sizeof(on)));
   ShowWindow(hwnd, SW_SHOW);
   UpdateWindow(hwnd);
   GdiFlush();
   if (cloaked) {
      if (flush != NULL)
         flush();
      set_attr(hwnd, 13u /* DWMWA_CLOAK */, &off, (DWORD)sizeof(off));
   }
}

static void
print_session_info(HWND hwnd)
{
   DWORD sess = (DWORD)-1;
   ProcessIdToSessionId(GetCurrentProcessId(), &sess);
   char ws[64] = "?", desk[64] = "?";
   USEROBJECTFLAGS uof;
   memset(&uof, 0, sizeof(uof));
   HWINSTA hws = GetProcessWindowStation();
   GetUserObjectInformationA(hws, UOI_NAME, ws, (DWORD)sizeof(ws), NULL);
   GetUserObjectInformationA(hws, UOI_FLAGS, &uof, (DWORD)sizeof(uof), NULL);
   GetUserObjectInformationA(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, desk, (DWORD)sizeof(desk), NULL);
   DISPLAY_DEVICEA dd;
   const char *primary = "?";
   for (DWORD i = 0; i < 16; i++) {
      memset(&dd, 0, sizeof(dd));
      dd.cb = sizeof(dd);
      if (!EnumDisplayDevicesA(NULL, i, &dd, 0))
         break;
      if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) {
         primary = dd.DeviceString;
         break;
      }
   }
   HDC sdc = GetDC(NULL);
   printf("    session %lu, window station '%s' (%s), desktop '%s'; primary display '%s', screen %dx%d %d bpp;"
          " window %s\n",
          (unsigned long)sess, ws, (uof.dwFlags & WSF_VISIBLE) ? "interactive" : "NON-interactive", desk, primary,
          sdc ? GetDeviceCaps(sdc, HORZRES) : -1, sdc ? GetDeviceCaps(sdc, VERTRES) : -1,
          sdc ? GetDeviceCaps(sdc, BITSPIXEL) : -1, IsWindowVisible(hwnd) ? "visible" : "hidden");
   if (sdc != NULL)
      ReleaseDC(NULL, sdc);
}

/* ---- -monitor：把窗口放到指定显示器，-list 打印窗口所在显示器的 DXGI 读数 ---------------------------------
 * 显示器按 EnumDisplayMonitors 的次序编号（从 0 起），或按 MONITORINFOEX.szDevice（例如 \\.\DISPLAY10，
 * 不分大小写）指定。窗口放在该显示器工作区的左上角再各偏 MONITOR_OFFSET 像素；窗口内容不变。 */
#define MAX_MONITORS 16u
#define MONITOR_OFFSET 64

struct monitor_list {
   HMONITOR mon[MAX_MONITORS];
   uint32_t count;
};

static BOOL CALLBACK
collect_monitor(HMONITOR mon, HDC dc, LPRECT rect, LPARAM data)
{
   struct monitor_list *list = (struct monitor_list *)data;
   (void)dc;
   (void)rect;
   if (list->count < MAX_MONITORS)
      list->mon[list->count++] = mon;
   return TRUE;
}

/* 打印全部显示器，返回 -monitor 选中的那一个；没有选中时为 NULL，并打印原因 */
static HMONITOR
pick_monitor(const char *arg)
{
   struct monitor_list list;
   HMONITOR picked = NULL;
   char *end = NULL;
   const unsigned long index = strtoul(arg, &end, 10);
   const int by_index = end != arg && *end == '\0';

   memset(&list, 0, sizeof(list));
   if (!EnumDisplayMonitors(NULL, NULL, collect_monitor, (LPARAM)&list))
      printf("    monitors: EnumDisplayMonitors failed (GetLastError %lu)\n", (unsigned long)GetLastError());
   for (uint32_t i = 0; i < list.count; i++) {
      MONITORINFOEXA mi;
      memset(&mi, 0, sizeof(mi));
      mi.cbSize = sizeof(mi);
      if (!GetMonitorInfoA(list.mon[i], (MONITORINFO *)&mi)) {
         printf("    monitor[%u]: GetMonitorInfo failed (GetLastError %lu)\n", i, (unsigned long)GetLastError());
         continue;
      }
      const int hit = by_index ? index == i : _stricmp(arg, mi.szDevice) == 0;
      printf("    monitor[%u] '%s' rect (%ld,%ld)-(%ld,%ld) work (%ld,%ld)-(%ld,%ld)%s%s\n", i, mi.szDevice,
             mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom, mi.rcWork.left,
             mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom, (mi.dwFlags & MONITORINFOF_PRIMARY) ? " primary" : "",
             hit && picked == NULL ? " <- -monitor" : "");
      if (hit && picked == NULL)
         picked = list.mon[i];
   }
   if (picked == NULL)
      printf("    -monitor %s: no such monitor (%u monitors; give an index from 0 or a device name)\n", arg,
             list.count);
   return picked;
}

/* DXGI 1.6 的接口经 LoadLibrary 取：本程序不链 dxgi.lib，IID 照 SDK 头（dxgi.h、dxgi1_6.h）写在这里 */
static const IID vkswap_IID_IDXGIFactory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
static const IID vkswap_IID_IDXGIOutput6 = {0x068346e8, 0xaaec, 0x4b84, {0xad, 0xd7, 0x13, 0x7f, 0x51, 0x3f, 0x77, 0xa1}};

/* 找 desc.Monitor 等于 mon 的 DXGI 输出，读 IDXGIOutput6::GetDesc1。读不到时写出是哪一步与返回码。 */
static void
print_monitor_dxgi(HMONITOR mon)
{
   typedef HRESULT(WINAPI * PFN_CREATE_FACTORY1)(REFIID riid, void **factory);
   HMODULE mod = LoadLibraryW(L"dxgi.dll");
   PFN_CREATE_FACTORY1 create = mod ? (PFN_CREATE_FACTORY1)(void *)GetProcAddress(mod, "CreateDXGIFactory1") : NULL;
   IDXGIFactory1 *factory = NULL;
   HRESULT hr;

   if (create == NULL) {
      printf("    window monitor DXGI: dxgi.dll or CreateDXGIFactory1 unavailable (GetLastError %lu)\n",
             (unsigned long)GetLastError());
      return;
   }
   hr = create(&vkswap_IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr)) {
      printf("    window monitor DXGI: CreateDXGIFactory1 -> 0x%08lx\n", (unsigned long)hr);
      return;
   }
   int found = 0;
   for (UINT a = 0; !found; a++) {
      IDXGIAdapter1 *adapter = NULL;
      if (IDXGIFactory1_EnumAdapters1(factory, a, &adapter) != S_OK)
         break;
      for (UINT o = 0; !found; o++) {
         IDXGIOutput *output = NULL;
         DXGI_OUTPUT_DESC desc;
         if (IDXGIAdapter1_EnumOutputs(adapter, o, &output) != S_OK)
            break;
         if (SUCCEEDED(IDXGIOutput_GetDesc(output, &desc)) && desc.Monitor == mon) {
            IDXGIOutput6 *output6 = NULL;
            DXGI_OUTPUT_DESC1 d1;
            found = 1;
            hr = IDXGIOutput_QueryInterface(output, &vkswap_IID_IDXGIOutput6, (void **)&output6);
            if (FAILED(hr)) {
               printf("    window monitor DXGI: adapter %u output %u '%ls': QueryInterface(IDXGIOutput6) -> 0x%08lx\n", a,
                      o, desc.DeviceName, (unsigned long)hr);
            } else {
               hr = IDXGIOutput6_GetDesc1(output6, &d1);
               if (FAILED(hr))
                  printf("    window monitor DXGI: adapter %u output %u '%ls': GetDesc1 -> 0x%08lx\n", a, o,
                         desc.DeviceName, (unsigned long)hr);
               else
                  printf("    window monitor DXGI: adapter %u output %u '%ls' desktop (%ld,%ld)-(%ld,%ld): ColorSpace %u, "
                         "BitsPerColor %u, MaxLuminance %.1f\n",
                         a, o, d1.DeviceName, d1.DesktopCoordinates.left, d1.DesktopCoordinates.top,
                         d1.DesktopCoordinates.right, d1.DesktopCoordinates.bottom, (unsigned)d1.ColorSpace,
                         (unsigned)d1.BitsPerColor, (double)d1.MaxLuminance);
               IDXGIOutput6_Release(output6);
            }
         }
         IDXGIOutput_Release(output);
      }
      IDXGIAdapter1_Release(adapter);
   }
   if (!found)
      printf("    window monitor DXGI: no DXGI output has this monitor\n");
   IDXGIFactory1_Release(factory);
}

/* 打印窗口所在的显示器（MonitorFromWindow，取最近的一块）、窗口矩形与该显示器的 DXGI 读数 */
static void
print_window_monitor(HWND hwnd)
{
   RECT wr;
   MONITORINFOEXA mi;
   const HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);

   memset(&wr, 0, sizeof(wr));
   memset(&mi, 0, sizeof(mi));
   mi.cbSize = sizeof(mi);
   GetWindowRect(hwnd, &wr);
   if (mon == NULL || !GetMonitorInfoA(mon, (MONITORINFO *)&mi)) {
      printf("    window monitor: unavailable (GetLastError %lu); window rect (%ld,%ld)-(%ld,%ld)\n",
             (unsigned long)GetLastError(), wr.left, wr.top, wr.right, wr.bottom);
      return;
   }
   printf("    window monitor: '%s' rect (%ld,%ld)-(%ld,%ld)%s; window rect (%ld,%ld)-(%ld,%ld)\n", mi.szDevice,
          mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom,
          (mi.dwFlags & MONITORINFOF_PRIMARY) ? " primary" : "", wr.left, wr.top, wr.right, wr.bottom);
   print_monitor_dxgi(mon);
}

/* 泵窗口消息：可见窗口不泵消息会被判无响应，独占全屏的呈现还可能等消息线程。 */
static void
pump_messages(void)
{
   MSG msg;
   while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageA(&msg);
   }
}

/* 全屏切换要求窗口在前台并有键盘焦点（DXGI 文档）。系统拒绝普通进程抢前台时，与前台窗口的线程互挂一次
 * 再试；成功与否由调用方读 GetForegroundWindow 判定，打印出来。 */
static void
force_foreground(HWND hwnd)
{
   SetForegroundWindow(hwnd);
   BringWindowToTop(hwnd);
   SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
   SetFocus(hwnd);
   if (GetForegroundWindow() != hwnd) {
      const DWORD tid = GetWindowThreadProcessId(GetForegroundWindow(), NULL);
      if (tid != 0 && tid != GetCurrentThreadId() && AttachThreadInput(GetCurrentThreadId(), tid, TRUE)) {
         SetForegroundWindow(hwnd);
         SetFocus(hwnd);
         AttachThreadInput(GetCurrentThreadId(), tid, FALSE);
      }
   }
   pump_messages();
}

/* 显示器的当前刷新率：取窗口所在显示器的显示模式。取不到（远程会话报 0 或 1）时按 60 Hz 并打印原因，
 * 帧数与刷新周期的比较要用这个值。 */
static uint32_t
refresh_hz(HWND hwnd)
{
   MONITORINFOEXA mi;
   DEVMODEA dm;
   uint32_t hz = 0;
   memset(&mi, 0, sizeof(mi));
   mi.cbSize = sizeof(mi);
   if (GetMonitorInfoA(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), (LPMONITORINFO)&mi)) {
      memset(&dm, 0, sizeof(dm));
      dm.dmSize = sizeof(dm);
      if (EnumDisplaySettingsA(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 30)
         hz = dm.dmDisplayFrequency;
   }
   if (hz == 0) {
      printf("    note: display refresh rate not reported; using 60 Hz\n");
      hz = 60;
   }
   return hz;
}

/* 在同一状态停留到不少于 min_ms。全屏切换太快会连续改变显示模式，规则要求每次之间至少 3 s。 */
static void
dwell_until(double since_ms, double min_ms)
{
   const double spent = now_ms() - since_ms;
   if (spent < min_ms) {
      Sleep((DWORD)(min_ms - spent));
      pump_messages();
   }
}

/* 与 Mesa win32 软件呈现同一组调用：wsi_win32_image_init（wsi_common_win32.cpp，主线程建 DC 与 DIB）+
 * wsi_win32_queue_present 的 StretchBlt（，失败即 chain->status = VK_ERROR_MEMORY_MAP_FAILED 并锁存） */
struct gdi_probe {
   HWND hwnd;
   HDC wdc, mdc;
   HBITMAP bmp;
   HGDIOBJ old;
   void *bits;
   BOOL ok;
   DWORD err;
};

static DWORD WINAPI
gdi_blt(LPVOID p)
{
   struct gdi_probe *g = (struct gdi_probe *)p;
   SetLastError(0);
   g->ok = StretchBlt(g->wdc, 0, 0, (int)WIN_W, (int)WIN_H, g->mdc, 0, 0, (int)WIN_W, (int)WIN_H, SRCCOPY);
   g->err = GetLastError();
   GdiFlush();
   return 0;
}

static void
gdi_report(const struct gdi_probe *g, char *out, size_t n)
{
   if (g->ok)
      snprintf(out, n, "ok");
   else
      snprintf(out, n, "FAIL(err %lu)", (unsigned long)g->err);
   printf(" StretchBlt -> %s (GetLastError %lu)  %9.3f ms\n", g->ok ? "TRUE" : "FALSE", (unsigned long)g->err,
          now_ms() - g_t0);
   fflush(stdout);
}

static void
gdi_probe(HWND hwnd)
{
   struct gdi_probe g;
   char main_s[40] = "not run", worker_s[40] = "not run";
   memset(&g, 0, sizeof(g));
   g.hwnd = hwnd;

   step("gdi.GetDC+CreateCompatibleDC+CreateDIBSection");
   g.wdc = GetDC(hwnd);
   g.mdc = g.wdc ? CreateCompatibleDC(g.wdc) : NULL;
   BITMAPINFO bi;
   memset(&bi, 0, sizeof(bi));
   bi.bmiHeader.biSize = sizeof(BITMAPINFO); /* WSI 原样写的是 sizeof(BITMAPINFO) */
   bi.bmiHeader.biWidth = (LONG)WIN_W;
   bi.bmiHeader.biHeight = -(LONG)WIN_H;
   bi.bmiHeader.biPlanes = 1;
   bi.bmiHeader.biBitCount = 32;
   bi.bmiHeader.biCompression = BI_RGB;
   g.bmp = g.mdc ? CreateDIBSection(g.mdc, &bi, DIB_RGB_COLORS, &g.bits, NULL, 0) : NULL;
   if (g.bmp == NULL || g.bits == NULL) {
      printf(" FAILED (GetDC %s, CreateCompatibleDC %s, CreateDIBSection %s; GetLastError %lu)\n", g.wdc ? "ok" : "NULL",
             g.mdc ? "ok" : "NULL", g.bmp ? "ok" : "NULL", (unsigned long)GetLastError());
      snprintf(g_gdi_summary, sizeof(g_gdi_summary), "setup FAILED (no DC/DIB)");
   } else {
      done();
      g.old = SelectObject(g.mdc, g.bmp);
      memset(g.bits, 0x40, (size_t)WIN_W * WIN_H * 4);

      step("gdi.StretchBlt(main thread)");
      gdi_blt(&g);
      gdi_report(&g, main_s, sizeof(main_s));

      step("gdi.StretchBlt(worker thread)");
      HANDLE t = CreateThread(NULL, 0, gdi_blt, &g, 0, NULL);
      if (t != NULL) {
         WaitForSingleObject(t, INFINITE);
         CloseHandle(t);
         gdi_report(&g, worker_s, sizeof(worker_s));
      } else {
         printf(" CreateThread FAILED (GetLastError %lu)\n", (unsigned long)GetLastError());
      }
      snprintf(g_gdi_summary, sizeof(g_gdi_summary), "main=%s worker=%s", main_s, worker_s);
      if (strcmp(main_s, "ok") != 0 || strcmp(worker_s, "ok") != 0)
         printf("    note: Mesa's win32 software WSI (PanVK on Windows) presents with this StretchBlt; a FALSE here\n"
                "          latches VK_ERROR_MEMORY_MAP_FAILED into the swapchain (wsi_common_win32.cpp)\n");
      SelectObject(g.mdc, g.old);
   }
   if (g.bmp != NULL)
      DeleteObject(g.bmp);
   if (g.mdc != NULL)
      DeleteDC(g.mdc);
   if (g.wdc != NULL)
      ReleaseDC(hwnd, g.wdc);
}

static void
usage(void)
{
   printf("vkswap %s\n"
          "usage: vkswap [-t <timeout ms>] [-show] [-frames N] [-size WxH] [-mode fifo|mailbox|immediate|latest]\n"
          "              [-images N] [-trace] [-monitor <index|name>] [-h]\n"
          "  Win32 WSI probe without zink: hidden 256x256 window, GDI StretchBlt self-check (the call Mesa's win32\n"
          "  software WSI presents with), then VK_KHR_win32_surface + VK_KHR_swapchain on the Mali device (else\n"
          "  device 0): surface support / caps / formats / present modes, a 2-image FIFO swapchain, 3 frames of\n"
          "  acquire (sem+fence, sem, fence) -> clear -> submit -> present; every call prints its VkResult\n"
          "  -t watchdog (%u ms default) hard-exits with code 5\n"
          "  any of -show/-frames/-size/-mode switches to run mode: window at -size (visible with -show), N frames\n"
          "  of a static dark-gray background with one small (48x48) gray square sliding sideways; no flashing;\n"
          "  the window is already dark gray when it appears (no white client area before the first frame),\n"
          "  then one STATS line (frames, wall, fps, cpu/frame, present and acquire avg/max, actual mode and size,\n"
          "  d3d11.dll / dcomp.dll loaded); without these options the probe output is kept line-for-line identical\n"
          "  to the pre-S13-2 one except the version\n"
          "  -show show the window; -frames N (1..1000000, default 3); -size WxH client size (1..8192,\n"
          "        default 256x256); -mode fifo|mailbox|immediate|latest, falls back to FIFO with a reason if\n"
          "        unsupported; latest is VK_PRESENT_MODE_FIFO_LATEST_READY_KHR and needs the device extension\n"
          "        VK_KHR_present_mode_fifo_latest_ready and its feature (else it falls back to FIFO)\n"
          "  -images N asks for minImageCount = max(N, caps.minImageCount), clamped by maxImageCount (2..8);\n"
          "        the composite swapchain then has max(minImageCount, 2) buffers, so 3 images means 3 buffers\n"
          "  -trace writes one line per frame of the run: FRAME <n> img <image index> x <block x>\n"
          "        qpc_us <QueryPerformanceCounter in microseconds when the frame was recorded>; the run with\n"
          "        -show first prints 'client: screen (l,t)-(r,b) size WxH' and 'marker path: side S range R\n"
          "        speed 240 px/s', and the picture is unchanged\n"
          "  surface format, present id/wait and full-screen-exclusive options (surface format entries for\n"
          "  HDR10 and scRGB appear only when VK_EXT_swapchain_colorspace is enabled and the display has HDR on):\n"
          "  -list prints every surface format and color space, the four present extensions, VK_EXT_hdr_metadata,\n"
          "        VK_EXT_full_screen_exclusive and VkSurfaceCapabilitiesFullScreenExclusiveEXT in a hidden window;\n"
          "        nothing is presented; exits 0 unless the capability query fails; also prints the monitor the\n"
          "        window is on (MonitorFromWindow) and that output's IDXGIOutput6::GetDesc1 ColorSpace,\n"
          "        BitsPerColor and MaxLuminance\n"
          "  -monitor <index|name> lists the monitors (EnumDisplayMonitors order, index from 0) and puts the\n"
          "        window at the top-left of that monitor's work area plus 64 px (name: the device name such as\n"
          "        \\\\.\\DISPLAY10, any case); window size and content are unchanged; with -fse the window covers\n"
          "        that monitor instead of the primary; an unknown monitor exits 64; also prints the window monitor\n"
          "  -fmt bgra8|rgb10|fp16 and -cs srgb|hdr10|scrgb pick one surface format; a combination the surface\n"
          "        does not list prints the pair and exits 4; background is 40 nits and the square 80 nits\n"
          "        (SDR display values 0x40/0x90, HDR10 ST2084 10-bit codes, scRGB 0.5/1.0)\n"
          "  -hdrmeta sets the same BT.2020 600-nit HDR metadata every 30 frames\n"
          "  -pwait 1|2 presents with a present id and waits for that frame each time; prints the wait avg/max,\n"
          "        VK_TIMEOUT and stall counts and runs five small checks (the fifth puts its second swapchain\n"
          "        on a second window that is never shown, so nothing else appears on screen); -pwait 2 first\n"
          "        needs the surface to report presentId2Supported and presentWait2Supported (else exits 6;\n"
          "        the second surface is checked the same way, else the fifth check fails) and creates both\n"
          "        swapchains with PRESENT_ID_2 | PRESENT_WAIT_2; -pwait-present-only carries ids\n"
          "        without waiting and checks that the frames take at least (frames - 5) refresh periods\n"
          "  -maint1 runs the swapchain-maintenance probe: queries the FIFO compatibility group and scaling\n"
          "        capabilities, rotates present modes per frame when the group has more than one, presents\n"
          "        with a fence each frame and waits for the previous fence (3 s), releases one acquired image\n"
          "        and reacquires images; last line 'RESULT maint1 frames=.. failures=.. exit=..', or\n"
          "        'RESULT maint1 .. skip=unsupported ..' with exit 0 when an extension or feature is missing;\n"
          "        uses the KHR extension names when the loader lists them, else the EXT names\n"
          "  -selftest (alone) runs the pure-function checks without a loader or window;\n"
          "        last line 'RESULT pass=.. fail=.. skip=0 exit=..'\n"
          "  -fse acquire|release|off uses a borderless window covering the monitor and an APPLICATION_CONTROLLED\n"
          "        swapchain: acquire, present N frames, release, present (must return MODE_LOST), acquire again;\n"
          "        every step prints its VkResult and full-screen states stay >= 3 s apart; -frames default 300\n"
          "  -twowin puts two visible windows side by side in one process, each with its own swapchain on the\n"
          "        same device, presented by its own thread at the same time (the immediate-context lock): both\n"
          "        windows show the same static dark-gray background and the same 48x48 gray square sliding at\n"
          "        240 px/s, are cloaked and shown dark before the first frame, and stay up for the whole run;\n"
          "        one queue per thread when the family reports two, else one queue shared with a lock; prints\n"
          "        one line per thread and 'STATS twowin ..'; -frames default 600, -trace is ignored\n"
          "exit: 0 pass, 2 no vulkan-1.dll, 3 instance extension / vkCreateInstance, 4 Vulkan call failed, 5 TIMEOUT,\n"
          "      6 no device / present queue / VK_KHR_swapchain, 8 window, 10 abort(), 64 usage, 0xC00000xx crash\n"
          "last lines: 'GDI probe: main=.. worker=..' then 'RESULT pass exit=0' or\n"
          "            'RESULT <fse|pwait|maint1|twowin|list> ...' or 'RESULT step=<step> result=<VkResult> exit=<code>'\n",
          VKSWAP_VERSION, g_timeout_ms);
}

/* -show 的运行模式在第一帧之前写两行：客户区在屏幕上的位置与尺寸、灰块的行程与速度。
 * 后一行给 capprobe -track 的判读对照用（side 与 range 是它算回退幅度的依据） */
static void
print_run_client(HWND hwnd)
{
   RECT rc;
   POINT p;

   if (!GetClientRect(hwnd, &rc))
      return;
   p.x = rc.left;
   p.y = rc.top;
   if (!ClientToScreen(hwnd, &p))
      return;
   printf("client: screen (%ld,%ld)-(%ld,%ld) size %ux%u\n", (long)p.x, (long)p.y,
          (long)(p.x + (rc.right - rc.left)), (long)(p.y + (rc.bottom - rc.top)), (unsigned)(rc.right - rc.left),
          (unsigned)(rc.bottom - rc.top));
   printf("marker path: side %u range %u speed %.0f px/s\n", (unsigned)g_mark_side,
          (unsigned)(g_act_w > g_mark_side ? g_act_w - g_mark_side : 0u), MARK_SPEED_PX_S);
}

/* ---- 探针模式的 3 帧（原 main 里的循环原样搬来）：逐调用打 VkResult 与耗时，帧 0/1/2 各试一种 acquire 同步组合
 * （sem+fence / sem / fence）。不带新参数时输出逐行不变，打印一个字都不改。
 * 窗口在这个模式里从不显示；清屏色与运行模式相同，是固定深灰，代码里不留整屏换色。以后若让这个模式可见，
 * 也不得改回按帧换色（光敏性癫痫，P0 安全规则，见 docs/testing/display-safety.md）。 ---- */
static void
probe_frames(VkDevice dev, VkQueue queue, VkSwapchainKHR sc, const VkImage *imgs, uint32_t nimg,
             VkCommandBuffer cmd, VkSemaphore sem_acq, const VkSemaphore *sem_render, VkFence fence_acq,
             VkFence fence_submit)
{
   char nm[96];
   VkResult r;
   for (int f = 0; f < FRAMES; f++) {
      const int use_sem = f != 2, use_fence = f != 1;
      uint32_t idx = UINT32_MAX;
      snprintf(nm, sizeof(nm), "frame%d.vkAcquireNextImageKHR(%s)", f,
               use_sem && use_fence ? "sem+fence" : use_sem ? "sem" : "fence");
      step(nm);
      vk_check(vkAcquireNextImageKHR(dev, sc, WAIT_NS, use_sem ? sem_acq : VK_NULL_HANDLE,
                                     use_fence ? fence_acq : VK_NULL_HANDLE, &idx),
               EXIT_VK_ERROR);
      printf("    image index %u\n", idx);
      if (idx >= nimg)
         fail(EXIT_VK_ERROR, "image-index-out-of-range");
      if (use_fence) {
         snprintf(nm, sizeof(nm), "frame%d.vkWaitForFences(acquire)", f);
         VK_STEP(nm, vkWaitForFences(dev, 1, &fence_acq, VK_TRUE, WAIT_NS));
         snprintf(nm, sizeof(nm), "frame%d.vkResetFences(acquire)", f);
         VK_STEP(nm, vkResetFences(dev, 1, &fence_acq));
      }

      snprintf(nm, sizeof(nm), "frame%d.record(barrier+clear+barrier)", f);
      step(nm);
      const VkCommandBufferBeginInfo cbbi = {
         .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
         .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
      };
      r = vkResetCommandBuffer(cmd, 0);
      if (r == VK_SUCCESS)
         r = vkBeginCommandBuffer(cmd, &cbbi);
      if (r == VK_SUCCESS) {
         VkImageMemoryBarrier b = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = imgs[idx],
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
         };
         vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                              NULL, 1, &b);
         vkCmdClearColorImage(cmd, imgs[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &g_bg_clear, 1,
                              &b.subresourceRange);
         b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
         b.dstAccessMask = 0;
         b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
         b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
         vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0,
                              NULL, 1, &b);
         r = vkEndCommandBuffer(cmd);
      }
      vk_check(r, EXIT_VK_ERROR);

      const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      const VkSubmitInfo si = {
         .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
         .waitSemaphoreCount = use_sem ? 1u : 0u,
         .pWaitSemaphores = &sem_acq,
         .pWaitDstStageMask = &wait_stage,
         .commandBufferCount = 1,
         .pCommandBuffers = &cmd,
         .signalSemaphoreCount = 1,
         .pSignalSemaphores = &sem_render[idx],
      };
      snprintf(nm, sizeof(nm), "frame%d.vkQueueSubmit", f);
      VK_STEP(nm, vkQueueSubmit(queue, 1, &si, fence_submit));

      VkResult pres = VK_RESULT_MAX_ENUM;
      const VkPresentInfoKHR pi = {
         .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
         .waitSemaphoreCount = 1,
         .pWaitSemaphores = &sem_render[idx],
         .swapchainCount = 1,
         .pSwapchains = &sc,
         .pImageIndices = &idx,
         .pResults = &pres,
      };
      snprintf(nm, sizeof(nm), "frame%d.vkQueuePresentKHR", f);
      step(nm);
      r = vkQueuePresentKHR(queue, &pi);
      printf(" -> %s (pResults[0] %s)  %9.3f ms\n", vk_result_str(r), vk_result_str(pres), now_ms() - g_t0);
      fflush(stdout);
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         if (r == VK_ERROR_MEMORY_MAP_FAILED)
            printf("    note: in Mesa's win32 software WSI this is the StretchBlt-failed latch "
                   "(wsi_common_win32.cpp)\n");
         /* zink 读回前紧跟一次 timeout 0 的 acquire（zink_kopper.c），它拿到的就是下面这个结果 */
         uint32_t idx2 = UINT32_MAX;
         const VkResult r2 = vkAcquireNextImageKHR(dev, sc, 0, VK_NULL_HANDLE, fence_acq, &idx2);
         printf("    after the failed present: vkAcquireNextImageKHR(timeout 0) -> %s\n", vk_result_str(r2));
         fail(EXIT_VK_ERROR, vk_result_str(r));
      }

      snprintf(nm, sizeof(nm), "frame%d.vkWaitForFences(submit)", f);
      VK_STEP(nm, vkWaitForFences(dev, 1, &fence_submit, VK_TRUE, WAIT_NS));
      snprintf(nm, sizeof(nm), "frame%d.vkResetFences(submit)", f);
      VK_STEP(nm, vkResetFences(dev, 1, &fence_submit));
      MSG msg;
      while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
         TranslateMessage(&msg);
         DispatchMessageA(&msg);
      }
   }
}

/* 看门狗与失败行用的 step 名：带帧号，超时和失败能定位到帧 */
static void
run_stepf(uint32_t f, const char *what)
{
   snprintf(g_step_buf, sizeof(g_step_buf), "run.frame%u.%s", (unsigned)f, what);
   g_step = g_step_buf;
}

/* 灰块左上角的 x：按开运行以来的时间在 [0, 宽 - 边长] 里往返。按时间而不按帧算，
 * 帧率从几十到上千都是同样平稳的移动，不会在高帧率下变成快速跳动 */
static uint32_t
mark_x(double ms)
{
   const uint32_t range = g_act_w > g_mark_side ? g_act_w - g_mark_side : 0u;
   if (range == 0u)
      return 0u;
   const double p = fmod(MARK_SPEED_PX_S * ms / 1000.0, 2.0 * (double)range);
   return (uint32_t)(p <= (double)range ? p : 2.0 * (double)range - p);
}

/* 录一帧：屏障 → 清成固定深灰背景 → （有灰块时）第一次填像素源并拷进图里 → 屏障到 PRESENT_SRC。
 * 画面是每帧同一深灰背景加一个按时间慢速平移的小灰块；禁止改为按帧换色等频闪画面（光敏性癫痫，
 * P0 安全规则），见 docs/testing/display-safety.md。 */
static VkResult
record_frame(VkCommandBuffer cmd, VkImage img, double ms)
{
   const VkCommandBufferBeginInfo cbbi = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   VkResult r = vkResetCommandBuffer(cmd, 0);
   if (r != VK_SUCCESS)
      return r;
   r = vkBeginCommandBuffer(cmd, &cbbi);
   if (r != VK_SUCCESS)
      return r;
   VkImageMemoryBarrier b = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = 0,
      .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
   };
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                        &b);
   vkCmdClearColorImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &g_bg_clear, 1, &b.subresourceRange);
   if (g_mark_buf != VK_NULL_HANDLE) {
      if (!g_mark_filled) {
         /* 灰块像素只填一次：每帧都等提交 fence，之后各帧的拷贝读到的都是这次的结果。
          * 填充值按格式打包（8 位 0xFF909090，10 位与 FP16 见 set_colors） */
         vkCmdFillBuffer(cmd, g_mark_buf, 0, VK_WHOLE_SIZE, g_mark_fill);
         const VkBufferMemoryBarrier bb = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = g_mark_buf,
            .offset = 0,
            .size = VK_WHOLE_SIZE,
         };
         vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 1,
                              &bb, 0, NULL);
         g_mark_filled = 1;
      }
      /* 清屏与拷贝都写这张图，两次写之间要一道屏障，否则写入顺序不保证 */
      b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL,
                           1, &b);
      const VkBufferImageCopy reg = {
         .bufferOffset = 0,
         .bufferRowLength = 0,
         .bufferImageHeight = 0,
         .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
         .imageOffset = {(int32_t)mark_x(ms), (int32_t)((g_act_h - g_mark_side) / 2u), 0},
         .imageExtent = {g_mark_side, g_mark_side, 1},
      };
      vkCmdCopyBufferToImage(cmd, g_mark_buf, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
   }
   b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
   b.dstAccessMask = 0;
   b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
   b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0,
                        NULL, 1, &b);
   return vkEndCommandBuffer(cmd);
}

/* 设一次 HDR 元数据：BT.2020 的主色与 D65 白点、最大母带亮度 600 尼特、MaxCLL 600、MaxFALL 400。
 * 色度按 1/50000、MinMasteringLuminance 按 1/10000 尼特换算，这里直接写换算后的值。
 * 元数据在下一个 vkQueuePresentKHR 生效；同一份元数据重复设置不改变画面亮度。 */
static void
set_hdr_metadata(VkDevice dev, VkSwapchainKHR sc)
{
   VkHdrMetadataEXT md = {
      .sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT,
      .maxLuminance = 600.0f,
      .minLuminance = 0.0f,
      .maxContentLightLevel = 600.0f,
      .maxFrameAverageLightLevel = 400.0f,
   };
   md.displayPrimaryRed = (VkXYColorEXT){35400.0f / 50000.0f, 14600.0f / 50000.0f};
   md.displayPrimaryGreen = (VkXYColorEXT){8500.0f / 50000.0f, 39850.0f / 50000.0f};
   md.displayPrimaryBlue = (VkXYColorEXT){6550.0f / 50000.0f, 2300.0f / 50000.0f};
   md.whitePoint = (VkXYColorEXT){15635.0f / 50000.0f, 16450.0f / 50000.0f};
   vkSetHdrMetadataEXT(dev, 1, &sc, &md);
}

/* ---- 运行模式的帧循环：每帧 acquire → 清成固定深灰 + 拷入灰块 → submit → present → 等 fence → 泵消息。
 * 逐步不打 VkResult（输出量随帧数涨，板上 600 帧的日志只留心跳），每 30 帧一行心跳，结束后一行 STATS。
 * acquire 与 present 各自用 QPC 计时；墙钟与 CPU 时间取整个循环（GetProcessTimes 差 ÷ 帧数）。 ---- */
static void
run_frames(VkDevice dev, VkQueue queue, VkSwapchainKHR sc, const VkImage *imgs, uint32_t nimg,
           VkCommandBuffer cmd, VkSemaphore sem_acq, const VkSemaphore *sem_render, VkFence fence_acq,
           VkFence fence_submit)
{
   const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
   LARGE_INTEGER t0, t1, ta, tb;
   FILETIME ftc, fte, ftk, ftu;
   ULARGE_INTEGER k0, u0, k1, u1;
   double acquire_sum = 0.0, present_sum = 0.0, acquire_max = 0.0, present_max = 0.0, wall_ms, cpu_ms;

   GetProcessTimes(GetCurrentProcess(), &ftc, &fte, &ftk, &ftu);
   memcpy(&k0, &ftk, sizeof(k0));
   memcpy(&u0, &ftu, sizeof(u0));
   QueryPerformanceCounter(&t0);

   for (uint32_t f = 0; f < g_frames; f++) {
      uint32_t idx = UINT32_MAX;
      VkResult r;

      run_stepf(f, "acquire");
      QueryPerformanceCounter(&ta);
      r = vkAcquireNextImageKHR(dev, sc, WAIT_NS, sem_acq, fence_acq, &idx);
      QueryPerformanceCounter(&tb);
      {
         const double dt = elapsed_ms(ta, tb);
         acquire_sum += dt;
         if (dt > acquire_max)
            acquire_max = dt;
      }
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         printf("run frame %u: vkAcquireNextImageKHR -> %s\n", (unsigned)f, vk_result_str(r));
         fflush(stdout);
         fail(EXIT_VK_ERROR, vk_result_str(r));
      }
      if (idx >= nimg)
         fail(EXIT_VK_ERROR, "image-index-out-of-range");

      run_stepf(f, "waitfence-acquire");
      r = vkWaitForFences(dev, 1, &fence_acq, VK_TRUE, WAIT_NS);
      if (r == VK_SUCCESS)
         r = vkResetFences(dev, 1, &fence_acq);
      if (r != VK_SUCCESS)
         fail(EXIT_VK_ERROR, vk_result_str(r));

      run_stepf(f, "record");
      {
         LARGE_INTEGER tm;
         double ms;
         QueryPerformanceCounter(&tm);
         ms = elapsed_ms(t0, tm);
         r = record_frame(cmd, imgs[idx], ms);
         if (r == VK_SUCCESS && g_trace)
            printf("FRAME %u img %u x %u qpc_us %llu\n", (unsigned)(f + 1), (unsigned)idx, (unsigned)mark_x(ms),
                   qpc_us(tm));
      }
      if (r != VK_SUCCESS)
         fail(EXIT_VK_ERROR, vk_result_str(r));

      run_stepf(f, "submit");
      {
         const VkSubmitInfo si = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &sem_acq,
            .pWaitDstStageMask = &wait_stage,
            .commandBufferCount = 1,
            .pCommandBuffers = &cmd,
            .signalSemaphoreCount = 1,
            .pSignalSemaphores = &sem_render[idx],
         };
         r = vkQueueSubmit(queue, 1, &si, fence_submit);
      }
      if (r != VK_SUCCESS)
         fail(EXIT_VK_ERROR, vk_result_str(r));

      if (g_hdrmeta && f % HDRMETA_EVERY == 0)
         set_hdr_metadata(dev, sc);

      run_stepf(f, "present");
      {
         const VkPresentInfoKHR pi = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &sem_render[idx],
            .swapchainCount = 1,
            .pSwapchains = &sc,
            .pImageIndices = &idx,
         };
         QueryPerformanceCounter(&ta);
         r = vkQueuePresentKHR(queue, &pi);
         QueryPerformanceCounter(&tb);
      }
      {
         const double dt = elapsed_ms(ta, tb);
         present_sum += dt;
         if (dt > present_max)
            present_max = dt;
      }
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         if (r == VK_ERROR_MEMORY_MAP_FAILED)
            printf("    note: in Mesa's win32 software WSI this is the StretchBlt-failed latch "
                   "(wsi_common_win32.cpp)\n");
         /* 与探针模式相同：失败后紧跟一次 timeout 0 的 acquire，便于对照 zink 读回前的那一步 */
         uint32_t idx2 = UINT32_MAX;
         const VkResult r2 = vkAcquireNextImageKHR(dev, sc, 0, VK_NULL_HANDLE, fence_acq, &idx2);
         printf("run frame %u: vkQueuePresentKHR -> %s (after: acquire(0) -> %s)\n", (unsigned)f, vk_result_str(r),
                vk_result_str(r2));
         fflush(stdout);
         fail(EXIT_VK_ERROR, vk_result_str(r));
      }

      run_stepf(f, "waitfence-submit");
      r = vkWaitForFences(dev, 1, &fence_submit, VK_TRUE, WAIT_NS);
      if (r == VK_SUCCESS)
         r = vkResetFences(dev, 1, &fence_submit);
      if (r != VK_SUCCESS)
         fail(EXIT_VK_ERROR, vk_result_str(r));

      /* 可见窗口不泵消息会被判无响应，软件路径的画面也送不到窗口 */
      MSG msg;
      while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
         TranslateMessage(&msg);
         DispatchMessageA(&msg);
      }

      if ((f + 1) % 30 == 0 || f + 1 == g_frames) {
         printf("    frame %u/%u: acquire avg %.3f ms max %.3f ms, present avg %.3f ms max %.3f ms\n",
                (unsigned)(f + 1), (unsigned)g_frames, acquire_sum / (double)(f + 1), acquire_max,
                present_sum / (double)(f + 1), present_max);
         fflush(stdout);
      }
   }

   QueryPerformanceCounter(&t1);
   GetProcessTimes(GetCurrentProcess(), &ftc, &fte, &ftk, &ftu);
   memcpy(&k1, &ftk, sizeof(k1));
   memcpy(&u1, &ftu, sizeof(u1));
   wall_ms = elapsed_ms(t0, t1);
   /* FILETIME 单位 100 ns；用户态 + 内核态时间差摊到每帧 */
   cpu_ms = (double)(k1.QuadPart - k0.QuadPart) / 10000.0 + (double)(u1.QuadPart - u0.QuadPart) / 10000.0;

   /* STATS 行给回归脚本解析：一行写完、字段名固定、全英文 */
   printf("STATS frames=%u wall_ms=%.3f fps=%.2f cpu_per_frame_ms=%.3f present_avg_ms=%.3f present_max_ms=%.3f"
          " acquire_avg_ms=%.3f acquire_max_ms=%.3f mode=%s size=%ux%u d3d11=%s dcomp=%s\n",
          (unsigned)g_frames, wall_ms, wall_ms > 0.0 ? (double)g_frames * 1000.0 / wall_ms : 0.0,
          cpu_ms / (double)g_frames, present_sum / (double)g_frames, present_max, acquire_sum / (double)g_frames,
          acquire_max, pm_name(g_act_mode), (unsigned)g_act_w, (unsigned)g_act_h,
          GetModuleHandleW(L"d3d11.dll") != NULL ? "yes" : "no",
          GetModuleHandleW(L"dcomp.dll") != NULL ? "yes" : "no");
   fflush(stdout);
}

/* ---- 呈现标识与等待（-pwait/-pwait-present-only）、独占全屏（-fse）----------------------------------------- */

/* 一次帧提交需要的设备资源；新路径共用一份命令缓冲、acquire 信号量与两个 fence。 */
struct frame_dev {
   VkDevice dev;
   VkQueue queue;
   VkCommandBuffer cmd;
   VkSemaphore sem_acq;
   VkFence fence_acq;
   VkFence fence_submit;
};

/* 一条交换链的帧目标：图像与每张图的 render 信号量。 */
struct frame_tgt {
   VkSwapchainKHR sc;
   const VkImage *imgs;
   uint32_t nimg;
   const VkSemaphore *render;
};

/* 一帧：取图 → 清背景 + 拷灰块 → 提交 → 呈现（标识非 0 时带呈现标识）→ 等提交 fence → 泵消息。
 * 返回 vkQueuePresentKHR 的结果；取图、提交与等 fence 的失败不在判定内，直接退出。 */
static VkResult
frame_present(const struct frame_dev *d, const struct frame_tgt *t, uint64_t present_id)
{
   const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
   uint32_t idx = UINT32_MAX;
   VkResult r = vkAcquireNextImageKHR(d->dev, t->sc, WAIT_NS, d->sem_acq, d->fence_acq, &idx);
   if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
      printf("    vkAcquireNextImageKHR -> %s\n", vk_result_str(r));
      fail(EXIT_VK_ERROR, vk_result_str(r));
   }
   if (idx >= t->nimg)
      fail(EXIT_VK_ERROR, "image-index-out-of-range");
   r = vkWaitForFences(d->dev, 1, &d->fence_acq, VK_TRUE, WAIT_NS);
   if (r == VK_SUCCESS)
      r = vkResetFences(d->dev, 1, &d->fence_acq);
   if (r != VK_SUCCESS)
      fail(EXIT_VK_ERROR, vk_result_str(r));

   {
      LARGE_INTEGER tq;
      double ms;
      static uint32_t trace_no; /* -pwait/-fse 的帧号；每个进程只走其中一条路径 */
      QueryPerformanceCounter(&tq);
      ms = elapsed_ms(g_qpc0, tq);
      r = record_frame(d->cmd, t->imgs[idx], ms);
      if (r == VK_SUCCESS && g_trace)
         printf("FRAME %u img %u x %u qpc_us %llu\n", ++trace_no, (unsigned)idx, (unsigned)mark_x(ms), qpc_us(tq));
   }
   if (r != VK_SUCCESS)
      fail(EXIT_VK_ERROR, vk_result_str(r));

   const VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .waitSemaphoreCount = 1,
      .pWaitSemaphores = &d->sem_acq,
      .pWaitDstStageMask = &wait_stage,
      .commandBufferCount = 1,
      .pCommandBuffers = &d->cmd,
      .signalSemaphoreCount = 1,
      .pSignalSemaphores = &t->render[idx],
   };
   /* -twowin 且队列族只报一条队列时，两条线程共用这条队列：规范要求调用方给外部同步，锁只包住
    * submit 与 present 两次调用，驱动的内部工作仍在锁外并行（等同一条队列上的正常排队）。 */
   if (g_queue_lock != NULL)
      EnterCriticalSection(g_queue_lock);
   r = vkQueueSubmit(d->queue, 1, &si, d->fence_submit);
   if (r != VK_SUCCESS) {
      if (g_queue_lock != NULL)
         LeaveCriticalSection(g_queue_lock);
      fail(EXIT_VK_ERROR, vk_result_str(r));
   }

   const VkPresentId2KHR pid2 = {
      .sType = VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR,
      .swapchainCount = 1,
      .pPresentIds = &present_id,
   };
   const VkPresentIdKHR pid1 = {
      .sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR,
      .swapchainCount = 1,
      .pPresentIds = &present_id,
   };
   const VkPresentInfoKHR pi = {
      .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
      .pNext = present_id == 0 ? NULL : (g_pwait == 2 ? (const void *)&pid2 : (const void *)&pid1),
      .waitSemaphoreCount = 1,
      .pWaitSemaphores = &t->render[idx],
      .swapchainCount = 1,
      .pSwapchains = &t->sc,
      .pImageIndices = &idx,
   };
   r = vkQueuePresentKHR(d->queue, &pi);
   if (g_queue_lock != NULL)
      LeaveCriticalSection(g_queue_lock);

   VkResult w = vkWaitForFences(d->dev, 1, &d->fence_submit, VK_TRUE, WAIT_NS);
   if (w == VK_SUCCESS)
      w = vkResetFences(d->dev, 1, &d->fence_submit);
   if (w != VK_SUCCESS)
      fail(EXIT_VK_ERROR, vk_result_str(w));
   pump_messages();
   return r;
}

/* 等一帧：一代用 vkWaitForPresentKHR，二代用 vkWaitForPresent2KHR。timeout 为纳秒。 */
static VkResult
wait_for_present(VkDevice dev, VkSwapchainKHR sc, uint64_t id, uint64_t timeout_ns)
{
   if (g_pwait == 2) {
      const VkPresentWait2InfoKHR wi = {
         .sType = VK_STRUCTURE_TYPE_PRESENT_WAIT_2_INFO_KHR,
         .presentId = id,
         .timeout = timeout_ns,
      };
      return vkWaitForPresent2KHR(dev, sc, &wi);
   }
   return vkWaitForPresentKHR(dev, sc, id, timeout_ns);
}

/* 二代的表面能力：经 vkGetPhysicalDeviceSurfaceCapabilities2KHR 取 VkSurfaceCapabilitiesPresentId2KHR 与
 * VkSurfaceCapabilitiesPresentWait2KHR，打印一行 "<which> surface: ..."。规范按表面要求这两项：带非零标识的
 * VkPresentId2KHR 要求该表面 presentId2Supported 为真 [参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc]，
 * vkWaitForPresent2KHR 要求该表面有 PresentWait2 能力 [参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc]。
 * 主链与小测 5 的第二条链各在自己的表面上查一次。返回查询的 VkResult；*pid2 与 *pw2 是两项的取值（查询失败时为 0）。 */
static VkResult
pwait2_surface_caps(VkPhysicalDevice pd, VkSurfaceKHR surf, const char *which, int *pid2, int *pw2)
{
   const VkPhysicalDeviceSurfaceInfo2KHR si2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR,
      .surface = surf,
   };
   VkSurfaceCapabilitiesPresentWait2KHR pw2_caps = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_WAIT_2_KHR,
   };
   VkSurfaceCapabilitiesPresentId2KHR pid2_caps = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR,
      .pNext = &pw2_caps,
   };
   VkSurfaceCapabilities2KHR caps2 = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,
      .pNext = &pid2_caps,
   };
   const VkResult r = vkGetPhysicalDeviceSurfaceCapabilities2KHR(pd, &si2, &caps2);
   printf("    %s surface: vkGetPhysicalDeviceSurfaceCapabilities2KHR -> %s, presentId2Supported %u, "
          "presentWait2Supported %u\n",
          which, vk_result_str(r), (unsigned)pid2_caps.presentId2Supported, (unsigned)pw2_caps.presentWait2Supported);
   fflush(stdout);
   *pid2 = r == VK_SUCCESS && pid2_caps.presentId2Supported;
   *pw2 = r == VK_SUCCESS && pw2_caps.presentWait2Supported;
   return r;
}

/* 小测的一行：名称、VkResult、耗时、期望与结论；不通过时计入失败条数。 */
static void
print_check(const char *name, VkResult r, double ms, const char *expect, int ok)
{
   printf("    check %-16s %-42s %8.3f ms (expect %s) %s\n", name, vk_result_str(r), ms, expect,
          ok ? "PASS" : "FAIL");
   fflush(stdout);
   if (!ok)
      g_check_failures++;
}

/* -pwait 建第二条链要的环境：第一条链的窗口与建链参数，建第二个表面要的实例、物理设备与队列族。 */
struct pwait_env {
   VkInstance inst;
   VkPhysicalDevice pd;
   uint32_t qfi;
   HWND hwnd;
   const VkSwapchainCreateInfoKHR *sci;
};

/* 小测 5 两条链交替：另建一个同样大小的窗口与表面，按第一条链的建链参数（含二代的两个建链标志）建第二条链，
 * 标识接着递增，在两条链上交替呈现 4 帧，每次呈现后等这一帧。规范规定一个原生窗口同一时刻只能关联一条
 * 未退役的交换链 [参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc]，同一窗口上再建一条
 * oldSwapchain 为空的链是无效用法（电脑上 NVIDIA 回 VK_ERROR_NATIVE_WINDOW_IN_USE_KHR），所以第二条链建在
 * 第二个窗口上。规范只限制关联，不要求窗口可见。
 *
 * 第二个窗口不带 WS_VISIBLE，从建立到销毁都不显示，-show 时也一样，屏幕上没有任何变化。不能改为显示：
 * 小测 5 在第二条链上只呈现 2 帧，显示的话第二个窗口的出现、第一帧与消失三次整窗变化挤在约 0.1 s 内，
 * 违反画面安全规则（docs/testing/display-safety.md："程序连续开关多个窗口时，每个窗口至少显示 1 秒"）。
 * 不显示的窗口上建链与呈现，与不带 -show 时的主窗口同一做法。 */
static void
pwait_two_chains(const struct frame_dev *d, const struct frame_tgt *t, const struct pwait_env *e)
{
   VkSwapchainKHR sc2 = VK_NULL_HANDLE;
   VkSurfaceKHR surf2 = VK_NULL_HANDLE;
   VkImage imgs2[MAX_IMAGES];
   VkSemaphore render2[MAX_IMAGES];
   uint32_t nimg2 = MAX_IMAGES, nsem = 0;
   VkSurfaceCapabilitiesKHR caps2;
   VkSwapchainCreateInfoKHR sci2 = *e->sci;
   VkBool32 supported = VK_FALSE;
   RECT wr = {0, 0, (LONG)e->sci->imageExtent.width, (LONG)e->sci->imageExtent.height};
   double t0, dt;
   VkResult r;
   int ok;

   memset(render2, 0, sizeof(render2));
   memset(&caps2, 0, sizeof(caps2));
   AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
   /* 样式里没有 WS_VISIBLE，之后也不调 ShowWindow：这个窗口始终不显示（见上）。位置给定值而不用
    * CW_USEDEFAULT：重叠窗口的 x 为 CW_USEDEFAULT 时 y 会被当作显示方式，这里不留这条路。 */
   HWND hwnd2 = CreateWindowExA(0, "vkswap", "vkswap (second chain)", WS_OVERLAPPEDWINDOW, 0, 0,
                                wr.right - wr.left, wr.bottom - wr.top, NULL, NULL, GetModuleHandleA(NULL), NULL);
   if (hwnd2 == NULL) {
      printf("    second chain: CreateWindowEx -> NULL (GetLastError %lu)\n", (unsigned long)GetLastError());
      fflush(stdout);
      g_check_failures++;
      return;
   }

   do {
      const VkWin32SurfaceCreateInfoKHR wsci2 = {
         .sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
         .hinstance = GetModuleHandleA(NULL),
         .hwnd = hwnd2,
      };
      r = vkCreateWin32SurfaceKHR(e->inst, &wsci2, NULL, &surf2);
      if (r == VK_SUCCESS)
         r = vkGetPhysicalDeviceSurfaceSupportKHR(e->pd, e->qfi, surf2, &supported);
      if (r == VK_SUCCESS)
         r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(e->pd, surf2, &caps2);
      if (r != VK_SUCCESS || !supported) {
         printf("    second chain: surface on the second window -> %s, queue family %u surface support %u\n",
                vk_result_str(r), (unsigned)e->qfi, (unsigned)supported);
         fflush(stdout);
         g_check_failures++;
         break;
      }
      /* 二代：第二条链的表面同样要报出两项能力，才能带建链标志、带标识呈现并等待（规范按表面要求） */
      if (g_pwait == 2) {
         int pid2_ok = 0, pw2_ok = 0;
         r = pwait2_surface_caps(e->pd, surf2, "second chain pwait2", &pid2_ok, &pw2_ok);
         if (r != VK_SUCCESS || !pid2_ok || !pw2_ok) {
            printf("    second chain: skipped (the second surface does not report %s)\n",
                   r != VK_SUCCESS ? "its capabilities" : !pid2_ok ? "presentId2Supported" : "presentWait2Supported");
            fflush(stdout);
            g_check_failures++;
            break;
         }
      }
      /* 第二个窗口的客户区与主窗口相同；表面报出确定的 currentExtent 时以它为准 */
      sci2.surface = surf2;
      if (caps2.currentExtent.width != 0xFFFFFFFFu)
         sci2.imageExtent = caps2.currentExtent;
      sci2.preTransform = caps2.currentTransform;

      t0 = now_ms();
      r = vkCreateSwapchainKHR(d->dev, &sci2, NULL, &sc2);
      dt = now_ms() - t0;
      ok = r == VK_SUCCESS;
      print_check("second-chain", r, dt, "VK_SUCCESS", ok);
      if (!ok) {
         sc2 = VK_NULL_HANDLE;
         break;
      }
      r = vkGetSwapchainImagesKHR(d->dev, sc2, &nimg2, imgs2);
      if (r != VK_SUCCESS || nimg2 == 0) {
         printf("    second chain: vkGetSwapchainImagesKHR -> %s, %u images\n", vk_result_str(r), (unsigned)nimg2);
         fflush(stdout);
         g_check_failures++;
         break;
      }
      const VkSemaphoreCreateInfo semci2 = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
      for (nsem = 0; nsem < nimg2; nsem++) {
         r = vkCreateSemaphore(d->dev, &semci2, NULL, &render2[nsem]);
         if (r != VK_SUCCESS)
            break;
      }
      if (nsem != nimg2) {
         printf("    second chain: vkCreateSemaphore -> %s\n", vk_result_str(r));
         fflush(stdout);
         g_check_failures++;
         break;
      }
      const struct frame_tgt t2 = {.sc = sc2, .imgs = imgs2, .nimg = nimg2, .render = render2};
      for (uint32_t i = 0; i < 4; i++) {
         const struct frame_tgt *pick = (i % 2 == 0) ? t : &t2;
         g_present_id++;
         r = frame_present(d, pick, g_present_id);
         if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
            printf("    present(presentId %llu) -> %s\n", (unsigned long long)g_present_id, vk_result_str(r));
            fflush(stdout);
            g_check_failures++;
            break;
         }
         t0 = now_ms();
         r = wait_for_present(d->dev, pick->sc, g_present_id, PWAIT_WAIT_TIMEOUT_NS);
         dt = now_ms() - t0;
         ok = r == VK_SUCCESS;
         print_check("two-chains", r, dt, "VK_SUCCESS", ok);
         if (!ok)
            break;
      }
   } while (0);

   /* 核对第二个窗口确实一直不显示：建链与呈现都不应让它变为可见。变为可见时写一行并计入失败，
    * 说明画面安全的前提不成立（见本函数前的说明）。 */
   if (IsWindowVisible(hwnd2)) {
      printf("    second chain: the second window became visible (it must stay hidden)\n");
      fflush(stdout);
      g_check_failures++;
   }

   /* 释放第二条链之前等设备空闲：链上的呈现都已完成 */
   (void)vkDeviceWaitIdle(d->dev);
   for (uint32_t i = 0; i < nsem; i++)
      vkDestroySemaphore(d->dev, render2[i], NULL);
   if (sc2 != VK_NULL_HANDLE)
      vkDestroySwapchainKHR(d->dev, sc2, NULL);
   if (surf2 != VK_NULL_HANDLE)
      vkDestroySurfaceKHR(e->inst, surf2, NULL);
   DestroyWindow(hwnd2);
   pump_messages();
}

/* -pwait 的五项小测：未呈现标识的 100 ms 超时为 VK_TIMEOUT 且用时 90～200 ms、已完成的标识立即返回、
 * 0 超时、标识跳号、两条链交替。每条打印 VkResult 与结论；失败计入 g_check_failures，不中止。 */
static void
pwait_checks(const struct frame_dev *d, const struct frame_tgt *t, const struct pwait_env *e)
{
   double t0, dt;
   VkResult r;
   int ok;

   g_present_id = 1; /* 标识 1 先等、不呈现；之后的标识从 2 起 */

   /* 1 未呈现的标识：100 ms 超时。还没有任何帧入列，驱动只能等到截止时刻。 */
   t0 = now_ms();
   r = wait_for_present(d->dev, t->sc, g_present_id, PWAIT_SMALL_TIMEOUT_NS);
   dt = now_ms() - t0;
   ok = r == VK_TIMEOUT && dt >= 90.0 && dt <= 200.0;
   print_check("unpresented-id", r, dt, "VK_TIMEOUT in 90..200 ms", ok);

   /* 2 已完成的标识立即返回：呈现标识 2、3、4，再等标识 2（已被后面的帧越过） */
   for (uint32_t i = 0; i < 3; i++) {
      g_present_id++;
      r = frame_present(d, t, g_present_id);
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         printf("    present(presentId %llu) -> %s\n", (unsigned long long)g_present_id, vk_result_str(r));
         fflush(stdout);
         g_check_failures++;
         return;
      }
   }
   /* 先按完整上限等最后入列的 4（失败才打一行），标识 2 这时一定已经完成；否则 2 可能还在呈现引擎里，
    * 计到的是呈现延迟而不是"已完成的标识立即返回"（理由同小测 4） */
   t0 = now_ms();
   r = wait_for_present(d->dev, t->sc, g_present_id, PWAIT_WAIT_TIMEOUT_NS);
   dt = now_ms() - t0;
   if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
      print_check("presented-id", r, dt, "VK_SUCCESS or VK_SUBOPTIMAL_KHR", 0);
   t0 = now_ms();
   r = wait_for_present(d->dev, t->sc, 2, PWAIT_WAIT_TIMEOUT_NS);
   dt = now_ms() - t0;
   ok = r == VK_SUCCESS && dt <= 50.0;
   print_check("completed-id", r, dt, "VK_SUCCESS in <= 50 ms", ok);

   /* 3 0 超时：已完成的标识用 timeout 0 立即返回 */
   t0 = now_ms();
   r = wait_for_present(d->dev, t->sc, 2, 0);
   dt = now_ms() - t0;
   ok = r == VK_SUCCESS && dt <= 50.0;
   print_check("zero-timeout", r, dt, "VK_SUCCESS in <= 50 ms", ok);

   /* 4 标识跳号：跳过 5，呈现标识 6；6 呈现完之后等 5 立即成功，等没有给出的 7 超时。
    * 一代的等待在"链上已呈现的标识不小于给定值"时返回 [参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc]，
    * 二代在对应的呈现请求开始呈现时返回 [参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc]。刚入列 6
    * 就等 5，等的是 6 的呈现，用时取决于呈现引擎的延迟（电脑上不显示的窗口实测 13～126 ms），与"跳过的
    * 标识算已完成"无关。所以先按完整上限等 6（失败才打一行），再计 5 的用时。 */
   g_present_id += 2;
   r = frame_present(d, t, g_present_id);
   if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
      printf("    present(presentId %llu) -> %s\n", (unsigned long long)g_present_id, vk_result_str(r));
      fflush(stdout);
      g_check_failures++;
      return;
   }
   t0 = now_ms();
   r = wait_for_present(d->dev, t->sc, g_present_id, PWAIT_WAIT_TIMEOUT_NS);
   dt = now_ms() - t0;
   if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
      print_check("presented-id", r, dt, "VK_SUCCESS or VK_SUBOPTIMAL_KHR", 0);
   t0 = now_ms();
   r = wait_for_present(d->dev, t->sc, 5, PWAIT_WAIT_TIMEOUT_NS);
   dt = now_ms() - t0;
   ok = r == VK_SUCCESS && dt <= 50.0;
   print_check("skipped-id", r, dt, "VK_SUCCESS in <= 50 ms", ok);
   t0 = now_ms();
   r = wait_for_present(d->dev, t->sc, 7, PWAIT_SMALL_TIMEOUT_NS);
   dt = now_ms() - t0;
   ok = r == VK_TIMEOUT && dt >= 90.0 && dt <= 200.0;
   print_check("future-id", r, dt, "VK_TIMEOUT in 90..200 ms", ok);

   pwait_two_chains(d, t, e);
}

/* 独占全屏下呈现 n 帧，返回成功呈现的帧数；失败的帧写一行并计入失败。 */
static uint32_t
fse_present_frames(const struct frame_dev *d, const struct frame_tgt *t, uint32_t n)
{
   uint32_t done = 0;
   for (uint32_t f = 0; f < n; f++) {
      if (g_hdrmeta && f % HDRMETA_EVERY == 0)
         set_hdr_metadata(d->dev, t->sc);
      const VkResult r = frame_present(d, t, 0);
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         printf("    fse present frame %u/%u -> %s\n", (unsigned)(f + 1), (unsigned)n, vk_result_str(r));
         g_check_failures++;
         break;
      }
      done++;
   }
   return done;
}

/* -pwait 的主循环：每帧带标识并在呈现后等这一帧，结束打等待用时的均值、最大、VK_TIMEOUT 次数与停滞次数。
 * -pwait-present-only 只带标识不等待，用帧数与 595 个刷新周期比总用时，判限速是否有效。 */
static void
run_pwait(const struct frame_dev *d, const struct frame_tgt *t, const struct pwait_env *e)
{
   LARGE_INTEGER t0, t1;
   double sum = 0.0, max = 0.0, wall_ms;
   uint32_t timeouts = 0, stalls = 0, waited = 0;
   const uint32_t hz = refresh_hz(e->hwnd);
   const uint32_t required = g_frames > 5 ? g_frames - 5u : 0u;

   printf("    pwait: generation %d, %s, %u frames, refresh %u Hz\n", g_pwait,
          g_pwait_only ? "present only" : "wait each frame", (unsigned)g_frames, (unsigned)hz);
   fflush(stdout);
   if (!g_pwait_only)
      pwait_checks(d, t, e);

   QueryPerformanceCounter(&t0);
   for (uint32_t f = 0; f < g_frames; f++) {
      g_present_id++;
      if (g_hdrmeta && f % HDRMETA_EVERY == 0)
         set_hdr_metadata(d->dev, t->sc);
      VkResult r = frame_present(d, t, g_present_id);
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         printf("    present(presentId %llu) -> %s\n", (unsigned long long)g_present_id, vk_result_str(r));
         fflush(stdout);
         g_check_failures++;
         break;
      }
      if (!g_pwait_only) {
         const double ta = now_ms();
         r = wait_for_present(d->dev, t->sc, g_present_id, PWAIT_WAIT_TIMEOUT_NS);
         const double dt = now_ms() - ta;
         waited++;
         if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
            sum += dt;
            if (dt > max)
               max = dt;
         } else if (r == VK_TIMEOUT) {
            timeouts++;
         } else {
            printf("    wait(presentId %llu) -> %s\n", (unsigned long long)g_present_id, vk_result_str(r));
            fflush(stdout);
            g_check_failures++;
         }
         if (dt >= PWAIT_STALL_MS)
            stalls++;
      }
      if ((f + 1) % 30 == 0 || f + 1 == g_frames) {
         printf("    pwait frame %u/%u: avg %.3f ms max %.3f ms, timeouts %u stalls %u\n", (unsigned)(f + 1),
                (unsigned)g_frames, waited > 0 ? sum / (double)waited : 0.0, max, (unsigned)timeouts,
                (unsigned)stalls);
         fflush(stdout);
      }
   }
   QueryPerformanceCounter(&t1);
   wall_ms = elapsed_ms(t0, t1);
   if (g_pwait_only) {
      const double cycles = wall_ms * (double)hz / 1000.0;
      const int ok = cycles >= (double)required;
      printf("PWAIT present-only gen=%d frames=%u wall_ms=%.3f refresh_hz=%u cycles=%.1f required=%u %s\n", g_pwait,
             (unsigned)g_frames, wall_ms, (unsigned)hz, cycles, (unsigned)required, ok ? "pass" : "FAIL");
      if (!ok)
         g_check_failures++;
   } else {
      printf("PWAIT wait gen=%d frames=%u avg_ms=%.3f max_ms=%.3f timeouts=%u stalls=%u\n", g_pwait,
             (unsigned)g_frames, waited > 0 ? sum / (double)waited : 0.0, max, (unsigned)timeouts,
             (unsigned)stalls);
   }
   /* 带显式 -mode 的呈现等待另写一行 STATS，判据按它核对实际模式与两条呈现组件（新的呈现模式与它的
    * FIFO 对照各一次）。这一行是运行模式统计行的子集：呈现等待的路径不单独给 acquire 与 present 计时，
    * 四个耗时字段不写。单用 -pwait 不写这一行，输出与不带新参数时逐行一致。 */
   if (g_has_req_mode)
      printf("STATS frames=%u wall_ms=%.3f fps=%.2f mode=%s size=%ux%u d3d11=%s dcomp=%s\n", (unsigned)g_frames,
             wall_ms, wall_ms > 0.0 ? (double)g_frames * 1000.0 / wall_ms : 0.0, pm_name(g_act_mode),
             (unsigned)g_act_w, (unsigned)g_act_h, GetModuleHandleW(L"d3d11.dll") != NULL ? "yes" : "no",
             GetModuleHandleW(L"dcomp.dll") != NULL ? "yes" : "no");
   fflush(stdout);
}

/* ---- 交换链维护扩展（-maint1）：兼容组、缩放能力、逐帧换模式、呈现栅栏与释放图像 ------------------------- */

/* 维护扩展有两代名字：KHR 版（VK_KHR_surface_maintenance1 与 VK_KHR_swapchain_maintenance1，Vulkan 1.4.321 加入）由
 * EXT 版（1.3.237 加入）提升而来，结构、枚举与入口一一对应，sType 取值相同（vulkan_core.h 里 EXT 的各项是 KHR 的
 * 别名）。早于 1.4.321 的加载器不把 KHR 的实例扩展名列给应用：开发板实测，驱动两代都报，加载器 1.3.300.0 列出的
 * 14 个实例扩展里没有 VK_KHR_surface_maintenance1。所以实例侧两代里列出的都启用，设备侧先取 KHR、不成再取 EXT。
 * vk.xml 里 KHR 的设备扩展依赖 KHR 的实例扩展、EXT 的依赖 EXT 的，设备扩展只能取实例已启用的那一代；mesa 对别名
 * 入口按各自的扩展判定是否启用，vkReleaseSwapchainImages 的入口名也要与设备扩展同一代，否则取到 NULL。 */
struct maint1_pick {
   const char *swapchain; /* 要启用的设备扩展；两代都不可用时为 NULL */
   const char *release;   /* 与 swapchain 同一代的 vkReleaseSwapchainImages 入口名 */
   const char *missing;   /* swapchain 为 NULL 时缺的扩展名，写进 RESULT 行的 missing= */
};

/* 实例侧：两代表面维护扩展都没列出时返回缺的名字（两个都写），列出任一个时返回 NULL。 */
static const char *
maint1_instance_missing(int surf_khr, int surf_ext)
{
   return surf_khr || surf_ext ? NULL : "VK_KHR_surface_maintenance1,VK_EXT_surface_maintenance1";
}

/* 设备侧：surf_* 是实例已启用的两代表面维护扩展，scm_* 是设备列出的两代交换链维护扩展。 */
static struct maint1_pick
maint1_pick_device(int surf_khr, int surf_ext, int scm_khr, int scm_ext)
{
   struct maint1_pick p = {NULL, NULL, NULL};
   if (surf_khr && scm_khr) {
      p.swapchain = VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
      p.release = "vkReleaseSwapchainImagesKHR";
   } else if (surf_ext && scm_ext) {
      p.swapchain = VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
      p.release = "vkReleaseSwapchainImagesEXT";
   } else if (!surf_khr && !surf_ext) {
      p.missing = maint1_instance_missing(0, 0); /* 缺的是实例侧：哪一代的设备扩展都不能启用 */
   } else {
      p.missing = surf_khr && surf_ext ? "VK_KHR_swapchain_maintenance1,VK_EXT_swapchain_maintenance1"
                  : surf_khr           ? VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME
                                       : VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
   }
   return p;
}

/* 两个字符串相同（都为 NULL 也算相同）。 */
static int
str_same(const char *a, const char *b)
{
   return (a == NULL || b == NULL) ? a == b : strcmp(a, b) == 0;
}

/* -selftest：维护扩展两代名字的选择。第一组是开发板实测的实例侧（加载器 1.3.300.0 没有列出
 * VK_KHR_surface_maintenance1），驱动的设备扩展表两代都报；其余按两代各自列出与否的组合各输入一遍。 */
static int
run_selftest(void)
{
   static const struct {
      const char *what;
      int surf_khr, surf_ext, scm_khr, scm_ext;
      const char *inst_missing, *swapchain, *release, *dev_missing;
   } cases[] = {
      {"board: loader lists only the EXT surface name", 0, 1, 1, 1, NULL, "VK_EXT_swapchain_maintenance1",
       "vkReleaseSwapchainImagesEXT", NULL},
      {"no surface maintenance name at all", 0, 0, 1, 1, "VK_KHR_surface_maintenance1,VK_EXT_surface_maintenance1",
       NULL, NULL, "VK_KHR_surface_maintenance1,VK_EXT_surface_maintenance1"},
      {"both generations listed: KHR wins", 1, 1, 1, 1, NULL, "VK_KHR_swapchain_maintenance1",
       "vkReleaseSwapchainImagesKHR", NULL},
      {"KHR instance only, KHR device only", 1, 0, 1, 0, NULL, "VK_KHR_swapchain_maintenance1",
       "vkReleaseSwapchainImagesKHR", NULL},
      {"both instance names, EXT device only", 1, 1, 0, 1, NULL, "VK_EXT_swapchain_maintenance1",
       "vkReleaseSwapchainImagesEXT", NULL},
      {"KHR instance only, EXT device only: no matching generation", 1, 0, 0, 1, NULL, NULL, NULL,
       "VK_KHR_swapchain_maintenance1"},
      {"EXT instance only, KHR device only: no matching generation", 0, 1, 1, 0, NULL, NULL, NULL,
       "VK_EXT_swapchain_maintenance1"},
      {"both instance names, no device name", 1, 1, 0, 0, NULL, NULL, NULL,
       "VK_KHR_swapchain_maintenance1,VK_EXT_swapchain_maintenance1"},
   };
   unsigned pass = 0, fail = 0;
   printf("vkswap %s, selftest\n", VKSWAP_VERSION);
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      const char *im = maint1_instance_missing(cases[i].surf_khr, cases[i].surf_ext);
      const struct maint1_pick p =
         maint1_pick_device(cases[i].surf_khr, cases[i].surf_ext, cases[i].scm_khr, cases[i].scm_ext);
      const int ok = str_same(im, cases[i].inst_missing) && str_same(p.swapchain, cases[i].swapchain) &&
                     str_same(p.release, cases[i].release) && str_same(p.missing, cases[i].dev_missing);
      printf("TEST selftest_maint1_%u %s %s: instance_missing=%s swapchain=%s release=%s device_missing=%s\n",
             (unsigned)i, ok ? "PASS" : "FAIL", cases[i].what, im ? im : "-", p.swapchain ? p.swapchain : "-",
             p.release ? p.release : "-", p.missing ? p.missing : "-");
      if (ok)
         pass++;
      else
         fail++;
   }
   PROBE_PRINT_RESULT(pass, fail, 0u, fail ? EXIT_VK_ERROR : EXIT_PASS);
   return fail ? EXIT_VK_ERROR : EXIT_PASS;
}

/* 设备特性 swapchainMaintenance1：入口缺少或扩展不在时返回 0。 */
static int
query_scm1_feature(VkPhysicalDevice pd)
{
   if (vkGetPhysicalDeviceFeatures2 == NULL)
      return 0;
   VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR f = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR,
   };
   VkPhysicalDeviceFeatures2 f2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
      .pNext = &f,
   };
   vkGetPhysicalDeviceFeatures2(pd, &f2);
   return f.swapchainMaintenance1 == VK_TRUE;
}

/* 设备特性 presentModeFifoLatestReady：入口缺少或扩展不在时返回 0。 */
static int
query_latest_feature(VkPhysicalDevice pd)
{
   if (vkGetPhysicalDeviceFeatures2 == NULL)
      return 0;
   VkPhysicalDevicePresentModeFifoLatestReadyFeaturesKHR f = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_MODE_FIFO_LATEST_READY_FEATURES_KHR,
   };
   VkPhysicalDeviceFeatures2 f2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
      .pNext = &f,
   };
   vkGetPhysicalDeviceFeatures2(pd, &f2);
   return f.presentModeFifoLatestReady == VK_TRUE;
}

/* 对 FIFO 查兼容组与缩放能力，各写一行 MAINT1 与一行 TEST；返回兼容组的模式数（查询失败为 0），
 * 模式写进 out。判法照 CTS 的 scalingQueryTest：兼容组须含 FIFO；缩放与重力的位只能在 SDK 的集合内。 */
static uint32_t
maint1_query(VkPhysicalDevice pd, VkSurfaceKHR surf, VkPresentModeKHR *out)
{
   VkSurfacePresentScalingCapabilitiesEXT scaling = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_PRESENT_SCALING_CAPABILITIES_EXT,
   };
   VkSurfacePresentModeCompatibilityEXT compat = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_COMPATIBILITY_EXT,
      .pNext = &scaling,
      .presentModeCount = MAX_LIST,
      .pPresentModes = out,
   };
   VkSurfaceCapabilities2KHR caps2 = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,
      .pNext = &compat,
   };
   const VkSurfacePresentModeEXT spm = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_EXT,
      .presentMode = VK_PRESENT_MODE_FIFO_KHR,
   };
   const VkPhysicalDeviceSurfaceInfo2KHR si2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR,
      .pNext = &spm,
      .surface = surf,
   };
   const VkResult r = vkGetPhysicalDeviceSurfaceCapabilities2KHR(pd, &si2, &caps2);
   /* 查询失败时不留下只有 count=0 的一行：写出调用、表面与呈现模式，以及 VkResult 的名字。 */
   if (r != VK_SUCCESS)
      printf("    maint1: vkGetPhysicalDeviceSurfaceCapabilities2KHR(presentMode=FIFO) surface=0x%llx -> %s\n",
             (unsigned long long)surf, vk_result_str(r));
   uint32_t n = r == VK_SUCCESS ? compat.presentModeCount : 0;
   if (n > MAX_LIST)
      n = MAX_LIST;
   char names[256] = "";
   for (uint32_t i = 0; i < n; i++)
      snprintf(names + strlen(names), sizeof(names) - strlen(names), "%s%s", i != 0 ? "," : "", pm_tag(out[i]));
   int has_fifo = 0;
   for (uint32_t i = 0; i < n; i++)
      has_fifo |= out[i] == VK_PRESENT_MODE_FIFO_KHR;
   const int compat_ok = r == VK_SUCCESS && n >= 1 && has_fifo;
   printf("MAINT1 compat mode=fifo count=%u modes=%s\n", (unsigned)n, names);
   printf("TEST maint1_compat %s count=%u modes=%s\n", compat_ok ? "PASS" : "FAIL", (unsigned)n, names);
   if (!compat_ok)
      g_check_failures++;

   const uint32_t scaling_mask = (uint32_t)VK_PRESENT_SCALING_ONE_TO_ONE_BIT_KHR |
                                 (uint32_t)VK_PRESENT_SCALING_ASPECT_RATIO_STRETCH_BIT_KHR |
                                 (uint32_t)VK_PRESENT_SCALING_STRETCH_BIT_KHR;
   const uint32_t gravity_mask = (uint32_t)VK_PRESENT_GRAVITY_MIN_BIT_KHR |
                                 (uint32_t)VK_PRESENT_GRAVITY_MAX_BIT_KHR |
                                 (uint32_t)VK_PRESENT_GRAVITY_CENTERED_BIT_KHR;
   const int scaling_ok = r == VK_SUCCESS &&
      (((uint32_t)scaling.supportedPresentScaling & ~scaling_mask) == 0) &&
      (((uint32_t)scaling.supportedPresentGravityX & ~gravity_mask) == 0) &&
      (((uint32_t)scaling.supportedPresentGravityY & ~gravity_mask) == 0);
   printf("MAINT1 scaling supported=0x%x gravity_x=0x%x gravity_y=0x%x\n",
          (unsigned)scaling.supportedPresentScaling, (unsigned)scaling.supportedPresentGravityX,
          (unsigned)scaling.supportedPresentGravityY);
   printf("TEST maint1_scaling %s supported=0x%x gravity_x=0x%x gravity_y=0x%x\n", scaling_ok ? "PASS" : "FAIL",
          (unsigned)scaling.supportedPresentScaling, (unsigned)scaling.supportedPresentGravityX,
          (unsigned)scaling.supportedPresentGravityY);
   if (!scaling_ok)
      g_check_failures++;
   fflush(stdout);
   return r == VK_SUCCESS ? n : 0;
}

/* -maint1 的帧循环：每帧带呈现栅栏，交这一帧之前等上一帧的栅栏（上限 PWAIT_WAIT_TIMEOUT_NS，3 s）；
 * 兼容组多于一个模式时每帧用 VkSwapchainPresentModeInfoKHR 在组内轮换。呈现结束后释放一张图像再取回。
 * chain_min 是建链时的 minImageCount，一条链上能同时持有的图像数上限是 imageCount - chain_min + 1。 */
static void
run_maint1(const struct frame_dev *d, const struct frame_tgt *t, uint32_t chain_min,
           const VkPresentModeKHR *compat, uint32_t ncompat)
{
   const VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
   VkFence fences[2];
   uint32_t fence_timeouts = 0, mode_switches = 0, presented = 0;
   LARGE_INTEGER t0, t1;
   VkResult r;

   VK_STEP("vkCreateFence(present)", vkCreateFence(d->dev, &fci, NULL, &fences[0]));
   VK_STEP("vkCreateFence(present)", vkCreateFence(d->dev, &fci, NULL, &fences[1]));
   printf("    maint1: %u frames, %u compatible modes\n", (unsigned)g_frames, (unsigned)ncompat);
   fflush(stdout);
   QueryPerformanceCounter(&t0);

   for (uint32_t f = 0; f < g_frames; f++) {
      uint32_t idx = UINT32_MAX;

      run_stepf(f, "acquire");
      r = vkAcquireNextImageKHR(d->dev, t->sc, WAIT_NS, d->sem_acq, d->fence_acq, &idx);
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         printf("    maint1 frame %u: vkAcquireNextImageKHR -> %s\n", (unsigned)f, vk_result_str(r));
         fflush(stdout);
         fail(EXIT_VK_ERROR, vk_result_str(r));
      }
      if (idx >= t->nimg)
         fail(EXIT_VK_ERROR, "image-index-out-of-range");
      run_stepf(f, "waitfence-acquire");
      r = vkWaitForFences(d->dev, 1, &d->fence_acq, VK_TRUE, WAIT_NS);
      if (r == VK_SUCCESS)
         r = vkResetFences(d->dev, 1, &d->fence_acq);
      if (r != VK_SUCCESS)
         fail(EXIT_VK_ERROR, vk_result_str(r));

      /* 交这一帧之前等上一帧的呈现栅栏：上一帧的呈现引擎操作完成之后才复用它的缓冲与信号量。
       * 超时不再复用这道栅栏（它仍被上一帧引用），计数后结束帧循环。 */
      if (f > 0) {
         const VkFence prev = fences[(f - 1u) % 2u];
         run_stepf(f, "waitfence-present");
         r = vkWaitForFences(d->dev, 1, &prev, VK_TRUE, PWAIT_WAIT_TIMEOUT_NS);
         if (r == VK_TIMEOUT) {
            fence_timeouts++;
            break;
         }
         if (r != VK_SUCCESS)
            fail(EXIT_VK_ERROR, vk_result_str(r));
         (void)vkResetFences(d->dev, 1, &prev);
      }

      run_stepf(f, "record");
      {
         LARGE_INTEGER tq;
         double ms;
         QueryPerformanceCounter(&tq);
         ms = elapsed_ms(g_qpc0, tq);
         r = record_frame(d->cmd, t->imgs[idx], ms);
         if (r == VK_SUCCESS && g_trace)
            printf("FRAME %u img %u x %u qpc_us %llu\n", (unsigned)(f + 1), (unsigned)idx, (unsigned)mark_x(ms),
                   qpc_us(tq));
      }
      if (r != VK_SUCCESS)
         fail(EXIT_VK_ERROR, vk_result_str(r));

      run_stepf(f, "submit");
      {
         const VkSubmitInfo si = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &d->sem_acq,
            .pWaitDstStageMask = &wait_stage,
            .commandBufferCount = 1,
            .pCommandBuffers = &d->cmd,
            .signalSemaphoreCount = 1,
            .pSignalSemaphores = &t->render[idx],
         };
         r = vkQueueSubmit(d->queue, 1, &si, d->fence_submit);
      }
      if (r != VK_SUCCESS)
         fail(EXIT_VK_ERROR, vk_result_str(r));

      VkPresentModeKHR frame_mode = VK_PRESENT_MODE_FIFO_KHR;
      VkSwapchainPresentModeInfoKHR pmi = {
         .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODE_INFO_KHR,
         .swapchainCount = 1,
      };
      VkSwapchainPresentFenceInfoKHR pfi = {
         .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR,
         .swapchainCount = 1,
         .pFences = &fences[f % 2u],
      };
      if (ncompat > 1) {
         frame_mode = compat[f % ncompat];
         pmi.pPresentModes = &frame_mode;
         pfi.pNext = &pmi;
         if (f > 0 && frame_mode != compat[(f - 1u) % ncompat])
            mode_switches++;
      }
      const VkPresentInfoKHR pi = {
         .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
         .pNext = &pfi,
         .waitSemaphoreCount = 1,
         .pWaitSemaphores = &t->render[idx],
         .swapchainCount = 1,
         .pSwapchains = &t->sc,
         .pImageIndices = &idx,
      };
      run_stepf(f, "present");
      r = vkQueuePresentKHR(d->queue, &pi);

      run_stepf(f, "waitfence-submit");
      {
         VkResult w = vkWaitForFences(d->dev, 1, &d->fence_submit, VK_TRUE, WAIT_NS);
         if (w == VK_SUCCESS)
            w = vkResetFences(d->dev, 1, &d->fence_submit);
         if (w != VK_SUCCESS)
            fail(EXIT_VK_ERROR, vk_result_str(w));
      }
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         printf("    maint1 frame %u: vkQueuePresentKHR -> %s\n", (unsigned)f, vk_result_str(r));
         fflush(stdout);
         fail(EXIT_VK_ERROR, vk_result_str(r));
      }
      pump_messages();
      presented++;
      if ((f + 1) % 30 == 0 || f + 1 == g_frames) {
         printf("    maint1 frame %u/%u: presented %u, fence timeouts %u, mode switches %u\n", (unsigned)(f + 1),
                (unsigned)g_frames, (unsigned)presented, (unsigned)fence_timeouts, (unsigned)mode_switches);
         fflush(stdout);
      }
   }

   /* 等最后一帧的呈现栅栏。帧循环因超时结束时，那一道栅栏已经计数过，不再重复等。 */
   if (fence_timeouts == 0 && presented > 0) {
      const VkFence last = fences[(presented - 1u) % 2u];
      r = vkWaitForFences(d->dev, 1, &last, VK_TRUE, PWAIT_WAIT_TIMEOUT_NS);
      if (r == VK_TIMEOUT)
         fence_timeouts++;
      else if (r != VK_SUCCESS)
         fail(EXIT_VK_ERROR, vk_result_str(r));
      else
         (void)vkResetFences(d->dev, 1, &last);
   }
   const int present_ok = presented == g_frames && fence_timeouts == 0;
   printf("MAINT1 frames=%u fence_timeouts=%u mode_switches=%u\n", (unsigned)presented, (unsigned)fence_timeouts,
          (unsigned)mode_switches);
   printf("TEST maint1_present %s frames=%u/%u fence_timeouts=%u\n", present_ok ? "PASS" : "FAIL", (unsigned)presented,
          (unsigned)g_frames, (unsigned)fence_timeouts);
   if (!present_ok)
      g_check_failures++;
   const int modes_ok = ncompat <= 1 ? mode_switches == 0 : mode_switches >= 1;
   printf("TEST maint1_modes %s count=%u mode_switches=%u\n", modes_ok ? "PASS" : "FAIL", (unsigned)ncompat,
          (unsigned)mode_switches);
   if (!modes_ok)
      g_check_failures++;
   fflush(stdout);

   /* 释放一张图像再取回：取一张不呈现、还回，随后连续取 imageCount - minImageCount + 1 张，
    * 全部要在 3 s 内取到。退出的每条路径都把仍持有的图像还回链。 */
   uint32_t released = 0, reacquired = 0;
   uint32_t held[MAX_IMAGES];
   uint32_t held_n = 0;
   uint32_t rel_idx = UINT32_MAX;
   const uint32_t need = t->nimg >= chain_min ? t->nimg - chain_min + 1u : 1u;
   int all_ok = 1;

   run_stepf(0, "maint1-release");
   r = vkAcquireNextImageKHR(d->dev, t->sc, PWAIT_WAIT_TIMEOUT_NS, VK_NULL_HANDLE, d->fence_acq, &rel_idx);
   int acquired = r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR;
   if (!acquired)
      printf("    maint1 release: vkAcquireNextImageKHR -> %s, no image to release (last index %u)\n",
             vk_result_str(r), (unsigned)rel_idx);
   if (acquired) {
      r = vkWaitForFences(d->dev, 1, &d->fence_acq, VK_TRUE, PWAIT_WAIT_TIMEOUT_NS);
      if (r == VK_SUCCESS)
         r = vkResetFences(d->dev, 1, &d->fence_acq);
      if (r != VK_SUCCESS)
         printf("    maint1 release: vkWaitForFences image %u -> %s\n", (unsigned)rel_idx, vk_result_str(r));
      acquired = r == VK_SUCCESS;
   }
   if (acquired) {
      const VkReleaseSwapchainImagesInfoKHR ri = {
         .sType = VK_STRUCTURE_TYPE_RELEASE_SWAPCHAIN_IMAGES_INFO_KHR,
         .swapchain = t->sc,
         .imageIndexCount = 1,
         .pImageIndices = &rel_idx,
      };
      r = vkReleaseSwapchainImagesKHR(d->dev, &ri);
      if (r == VK_SUCCESS)
         released = 1;
      else {
         printf("    maint1 release: vkReleaseSwapchainImagesKHR image %u -> %s\n", (unsigned)rel_idx,
                vk_result_str(r));
         if (held_n < MAX_IMAGES)
            held[held_n++] = rel_idx;
      }
   } else {
      all_ok = 0;
      if (rel_idx != UINT32_MAX && held_n < MAX_IMAGES)
         held[held_n++] = rel_idx;
   }
   /* 取回失败时打印 VkResult 与图像序号，与帧循环的写法一致；每一处失败都结束本段，所以同一原因只写一次。 */
   for (uint32_t i = 0; released && i < need; i++) {
      uint32_t got = UINT32_MAX;
      r = vkAcquireNextImageKHR(d->dev, t->sc, PWAIT_WAIT_TIMEOUT_NS, VK_NULL_HANDLE, d->fence_acq, &got);
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         printf("    maint1 release: vkAcquireNextImageKHR reacquire %u/%u -> %s\n", (unsigned)i, (unsigned)need,
                vk_result_str(r));
         all_ok = 0;
         break;
      }
      if (got != UINT32_MAX && held_n < MAX_IMAGES)
         held[held_n++] = got;
      r = vkWaitForFences(d->dev, 1, &d->fence_acq, VK_TRUE, PWAIT_WAIT_TIMEOUT_NS);
      if (r == VK_SUCCESS)
         r = vkResetFences(d->dev, 1, &d->fence_acq);
      if (r != VK_SUCCESS) {
         printf("    maint1 release: vkWaitForFences reacquire image %u -> %s\n", (unsigned)got, vk_result_str(r));
         all_ok = 0;
         break;
      }
      reacquired++;
   }
   const int release_ok = released == 1 && reacquired == need && all_ok;
   printf("TEST maint1_release %s released=%u reacquired=%u/%u\n", release_ok ? "PASS" : "FAIL", (unsigned)released,
          (unsigned)reacquired, (unsigned)need);
   if (!release_ok)
      g_check_failures++;
   fflush(stdout);
   if (held_n > 0) {
      const VkReleaseSwapchainImagesInfoKHR ri = {
         .sType = VK_STRUCTURE_TYPE_RELEASE_SWAPCHAIN_IMAGES_INFO_KHR,
         .swapchain = t->sc,
         .imageIndexCount = held_n,
         .pImageIndices = held,
      };
      r = vkReleaseSwapchainImagesKHR(d->dev, &ri);
      if (r != VK_SUCCESS)
         printf("    maint1 release: returning %u held images -> %s\n", (unsigned)held_n, vk_result_str(r));
   }
   /* 与运行模式的统计行同形，但只写这条路径计到的项：帧数、墙钟、帧率、实际模式与尺寸、两条呈现组件。
    * 呈现栅栏的等待用时记在 TEST maint1_present 与 MAINT1 行。 */
   QueryPerformanceCounter(&t1);
   {
      const double wall_ms = elapsed_ms(t0, t1);
      printf("STATS frames=%u wall_ms=%.3f fps=%.2f mode=%s size=%ux%u d3d11=%s dcomp=%s\n", (unsigned)presented,
             wall_ms, wall_ms > 0.0 ? (double)presented * 1000.0 / wall_ms : 0.0, pm_name(g_act_mode),
             (unsigned)g_act_w, (unsigned)g_act_h, GetModuleHandleW(L"d3d11.dll") != NULL ? "yes" : "no",
             GetModuleHandleW(L"dcomp.dll") != NULL ? "yes" : "no");
      fflush(stdout);
   }
   g_maint1_frames = presented;
}

/* -fse：acquire 走完整流程（取得、呈现、放掉、呈现应返回 MODE_LOST、再取得、呈现），release 走到放掉为止，
 * off 不进独占、只核对普通窗口链。每步打印 VkResult；全屏切换之间在同一状态停留不少于 3 s。 */
static void
run_fse(const struct frame_dev *d, const struct frame_tgt *t, HWND hwnd)
{
   VkResult r;
   uint32_t n;

   force_foreground(hwnd);
   printf("    fse mode=%s hmonitor=0x%llx foreground=%d focus=%d frames=%u\n", fse_name(g_fse),
          (unsigned long long)(uintptr_t)g_hmon, GetForegroundWindow() == hwnd ? 1 : 0, GetFocus() == hwnd ? 1 : 0,
          (unsigned)g_frames);
   fflush(stdout);

   if (g_fse == 3) { /* 不进独占：普通窗口链在同一窗口、同一尺寸上呈现 */
      n = fse_present_frames(d, t, g_frames);
      printf("    fse off: %u/%u frames presented, no exclusive mode requested\n", (unsigned)n,
             (unsigned)g_frames);
      if (n != g_frames)
         g_check_failures++;
      fflush(stdout);
      return;
   }

   /* 取得 */
   const double t_acq = now_ms();
   r = vkAcquireFullScreenExclusiveModeEXT(d->dev, t->sc);
   printf("    fse acquire -> %s in %.3f ms\n", vk_result_str(r), now_ms() - t_acq);
   fflush(stdout);
   if (r != VK_SUCCESS) {
      g_check_failures++;
      return;
   }
   n = fse_present_frames(d, t, g_frames);
   printf("    fse exclusive: %u/%u frames presented\n", (unsigned)n, (unsigned)g_frames);
   if (n != g_frames)
      g_check_failures++;
   dwell_until(t_acq, FSE_DWELL_MS);

   /* 放掉，然后呈现一帧：应返回 MODE_LOST */
   const double t_rel = now_ms();
   r = vkReleaseFullScreenExclusiveModeEXT(d->dev, t->sc);
   printf("    fse release -> %s in %.3f ms\n", vk_result_str(r), now_ms() - t_rel);
   fflush(stdout);
   if (r != VK_SUCCESS)
      g_check_failures++;
   r = frame_present(d, t, 0);
   printf("    fse present after release -> %s (%s)\n", vk_result_str(r),
          r == VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT ? "expected" : "FAIL, expected MODE_LOST");
   fflush(stdout);
   if (r != VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT)
      g_check_failures++;
   dwell_until(t_rel, FSE_DWELL_MS);
   if (g_fse != 1)
      return; /* release：核到放掉与丢失为止 */

   /* 再取得，呈现一段，停留之后再销毁（销毁时驱动按规范放掉独占） */
   r = vkAcquireFullScreenExclusiveModeEXT(d->dev, t->sc);
   printf("    fse acquire again -> %s\n", vk_result_str(r));
   fflush(stdout);
   if (r != VK_SUCCESS) {
      g_check_failures++;
      return;
   }
   n = fse_present_frames(d, t, 30);
   printf("    fse exclusive again: %u/30 frames presented\n", (unsigned)n);
   if (n != 30)
      g_check_failures++;
   /* 销毁之前在全屏再停留 3 s：释放交换链时驱动按规范放掉独占，这一步也会切换显示模式 */
   Sleep((DWORD)FSE_DWELL_MS);
   pump_messages();
   fflush(stdout);
}

/* ---- -twowin：一个进程两个可见窗口、两条线程各自呈现自己的链 ---------------------------------------------
 * 验的是同一进程内多条交换链在不同线程上同时呈现时的锁：-show 的两个 vkcube 进程各有自己的 WSI 设备，
 * 只验长时间排队不被报成设备丢失；锁本身要一个进程里两条链并发呈现才碰得到（docs/vulkan/wsi/hw-present/
 * testing.md 第 8 步）。判据：没有崩溃、没有 VK_ERROR_DEVICE_LOST、退出码 0；上板时再看内核日志与
 * D3D11 调试层有没有线程冲突的报告。
 *
 * 画面（docs/testing/display-safety.md）：两个窗口都是固定深灰背景（显示值 0x40）加同一个 48x48 灰块
 * （显示值 0x90），灰块按时间约 240 像素/秒平移，两窗口的灰块位置同步。背景每帧相同，灰块只做平滑
 * 低速移动，没有按帧换色、没有整屏或大块对比、没有滚动条纹。两个窗口都先 cloak 再以深色显示（同
 * show_window_dark），第一帧之前不出白底；两个窗口都留到整轮结束，不连开连关。
 *
 * 队列：队列族只有一条队列时两条线程共用它，submit 与 present 用 g_queue_lock 做外部同步（规范要求）；
 * 队列族报两条以上时各用一条。设备、物理设备、实例与灰块像素源都是同一个。 */

/* 每条线程自己的一套：链、图像、render 信号量、命令缓冲与两枚 fence。 */
struct twowin_thread {
   const char *name;            /* "window 1" / "window 2" */
   struct frame_dev d;          /* 本线程的队列、命令缓冲与同步对象 */
   struct frame_tgt t;          /* 本线程的链与图像 */
   VkResult last;               /* 最后一帧 vkQueuePresentKHR 的结果 */
   uint32_t frames;             /* 实际呈现的帧数 */
   double wall_ms;              /* 本线程墙钟 */
   int failed;                  /* 取图、提交、等 fence 之外的自判失败（帧数不足、present 结果不对） */
};

/* 灰块像素源只填一次。两条线程各自录帧时都会走 record_frame 的"第一次填"，谁先到就谁填、另一条
 * 线程的拷贝可能早于这次填充落地，所以 -twowin 在起线程之前用一次单独的提交填好，并把 g_mark_filled
 * 置上：线程里的每一帧只拷不填，读到的都是这次的结果。填入的像素与 record_frame 的填法相同。 */
static void
marker_prefill(VkDevice dev, uint32_t qfi, VkQueue queue)
{
   const VkCommandPoolCreateInfo cpci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
      .queueFamilyIndex = qfi,
   };
   VkCommandPool pool = VK_NULL_HANDLE;
   VkCommandBuffer cmd = VK_NULL_HANDLE;
   VkFence fence = VK_NULL_HANDLE;

   if (g_mark_buf == VK_NULL_HANDLE || g_mark_filled)
      return;
   VK_STEP("twowin.vkCreateCommandPool(marker)", vkCreateCommandPool(dev, &cpci, NULL, &pool));
   const VkCommandBufferAllocateInfo cbai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1,
   };
   VK_STEP("twowin.vkAllocateCommandBuffers(marker)", vkAllocateCommandBuffers(dev, &cbai, &cmd));
   const VkCommandBufferBeginInfo cbbi = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   VK_STEP("twowin.vkBeginCommandBuffer(marker)", vkBeginCommandBuffer(cmd, &cbbi));
   vkCmdFillBuffer(cmd, g_mark_buf, 0, VK_WHOLE_SIZE, g_mark_fill);
   /* 填充的写要对之后各线程拷贝的读可见：同一条队列上的后续提交靠这道屏障拿到内存依赖 */
   const VkBufferMemoryBarrier bb = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .buffer = g_mark_buf,
      .offset = 0,
      .size = VK_WHOLE_SIZE,
   };
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 1, &bb, 0,
                        NULL);
   VK_STEP("twowin.vkEndCommandBuffer(marker)", vkEndCommandBuffer(cmd));
   const VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1,
      .pCommandBuffers = &cmd,
   };
   const VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VK_STEP("twowin.vkCreateFence(marker)", vkCreateFence(dev, &fci, NULL, &fence));
   VK_STEP("twowin.vkQueueSubmit(marker)", vkQueueSubmit(queue, 1, &si, fence));
   vk_check(vkWaitForFences(dev, 1, &fence, VK_TRUE, WAIT_NS), EXIT_VK_ERROR);
   g_mark_filled = 1;
   vkDestroyFence(dev, fence, NULL);
   vkDestroyCommandPool(dev, pool, NULL);
}

/* 一条线程：在自己的链上呈现 g_frames 帧。逐帧不打 VkResult（两条线程的输出会交错），最后各写一行。 */
static DWORD WINAPI
twowin_thread_proc(LPVOID arg)
{
   struct twowin_thread *s = arg;
   LARGE_INTEGER t0, t1;
   VkResult r;

   QueryPerformanceCounter(&t0);
   for (uint32_t f = 0; f < g_frames; f++) {
      r = frame_present(&s->d, &s->t, 0);
      s->last = r;
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
         break;
      s->frames++;
   }
   QueryPerformanceCounter(&t1);
   s->wall_ms = elapsed_ms(t0, t1);
   return 0;
}

/* -twowin 主体：建第二个窗口与表面，按第一条链的参数建第二条链，起两条线程各自呈现，等两条都结束，
 * 打两行 STATS 与一行 RESULT，再拆掉第二条链与第二个窗口（第一条链由 main 照常拆）。 */
static void
run_twowin(VkInstance inst, VkPhysicalDevice pd, VkDevice dev, VkQueue queue, uint32_t qfi, VkQueue queue2,
           const VkSwapchainCreateInfoKHR *base, HWND hwnd1, VkSwapchainKHR sc1, const VkImage *imgs1,
           uint32_t nimg1, VkCommandBuffer cmd1, VkSemaphore sem_acq1, const VkSemaphore *render1,
           VkFence fence_acq1, VkFence fence_submit1)
{
   struct twowin_thread tw[2];
   CRITICAL_SECTION lock;
   HANDLE thr[2] = {NULL, NULL};
   VkSurfaceKHR surf2 = VK_NULL_HANDLE;
   VkSwapchainKHR sc2 = VK_NULL_HANDLE;
   VkImage imgs2[MAX_IMAGES];
   VkSemaphore render2[MAX_IMAGES];
   VkCommandPool pool2 = VK_NULL_HANDLE;
   VkSurfaceCapabilitiesKHR caps2;
   VkBool32 supported = VK_FALSE;
   HWND hwnd2 = NULL;
   VkResult r;
   LARGE_INTEGER t0, t1;
   double wall_ms = 0.0;
   double t_show = 0.0;
   uint32_t i;
   uint32_t nimg2 = 0;
   int lock_ready = 0;

   memset(tw, 0, sizeof(tw));
   memset(render2, 0, sizeof(render2));
   memset(imgs2, 0, sizeof(imgs2));
   memset(&caps2, 0, sizeof(caps2));

   /* 第二个窗口：放在第一个窗口右边再隔 32 像素；放不下时放到它下面（不出工作区）。尺寸与客户区相同，
    * 两个窗口不重叠，背景与灰块各自完整可见。 */
   {
      RECT r1;
      MONITORINFO mi;
      RECT wr = {0, 0, (LONG)g_size_w, (LONG)g_size_h};
      int wx = CW_USEDEFAULT, wy = CW_USEDEFAULT;

      memset(&mi, 0, sizeof(mi));
      mi.cbSize = sizeof(mi);
      AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
      if (GetWindowRect(hwnd1, &r1) && GetMonitorInfoA(MonitorFromWindow(hwnd1, MONITOR_DEFAULTTOPRIMARY), &mi)) {
         wx = r1.right + 32;
         wy = r1.top;
         if (wx + (wr.right - wr.left) > mi.rcWork.right) {
            wx = r1.left;
            wy = r1.bottom + 32;
         }
      }
      hwnd2 = CreateWindowExA(0, "vkswap", "vkswap (second window)", WS_OVERLAPPEDWINDOW, wx, wy,
                              wr.right - wr.left, wr.bottom - wr.top, NULL, NULL, GetModuleHandleA(NULL), NULL);
      if (hwnd2 == NULL) {
         printf("    twowin: CreateWindowEx -> NULL (GetLastError %lu)\n", (unsigned long)GetLastError());
         fflush(stdout);
         g_check_failures++;
         return;
      }
      /* 与第一个窗口同一做法：先 cloak 再显示，用深灰背景刷擦一遍，DwmFlush 之后取消 cloak */
      show_window_dark(hwnd2);
      t_show = now_ms();
   }

   const VkWin32SurfaceCreateInfoKHR wsci2 = {
      .sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
      .hinstance = GetModuleHandleA(NULL),
      .hwnd = hwnd2,
   };
   r = vkCreateWin32SurfaceKHR(inst, &wsci2, NULL, &surf2);
   if (r != VK_SUCCESS)
      fail(EXIT_VK_ERROR, vk_result_str(r));
   r = vkGetPhysicalDeviceSurfaceSupportKHR(pd, qfi, surf2, &supported);
   if (r != VK_SUCCESS || !supported)
      fail(EXIT_VK_ERROR, r != VK_SUCCESS ? vk_result_str(r) : "surface-no-present-support");
   r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, surf2, &caps2);
   if (r != VK_SUCCESS)
      fail(EXIT_VK_ERROR, vk_result_str(r));

   /* 第二条链照第一条的参数：同一个格式、色彩空间、呈现模式、合成方式与缓冲数；尺寸与变换取第二个
    * 表面的能力。-twowin 不与 -pwait/-maint1/-fse 同用，所以不带建链标志与 pNext。 */
   VkSwapchainCreateInfoKHR sci2 = *base;
   sci2.pNext = NULL;
   sci2.flags = 0;
   sci2.surface = surf2;
   if (caps2.currentExtent.width != 0xFFFFFFFFu)
      sci2.imageExtent = caps2.currentExtent;
   sci2.preTransform = caps2.currentTransform;
   sci2.oldSwapchain = VK_NULL_HANDLE;
   r = vkCreateSwapchainKHR(dev, &sci2, NULL, &sc2);
   if (r != VK_SUCCESS) {
      printf("    twowin: second window vkCreateSwapchainKHR -> %s\n", vk_result_str(r));
      fflush(stdout);
      g_check_failures++;
      goto cleanup;
   }
   nimg2 = MAX_IMAGES;
   r = vkGetSwapchainImagesKHR(dev, sc2, &nimg2, imgs2);
   if (r != VK_SUCCESS || nimg2 == 0) {
      printf("    twowin: second window vkGetSwapchainImagesKHR -> %s, %u images\n", vk_result_str(r), (unsigned)nimg2);
      fflush(stdout);
      g_check_failures++;
      goto cleanup;
   }
   printf("    twowin: window 1 %ux%u, window 2 %ux%u; each window owns its swapchain (%u and %u images);"
          " queues %u\n",
          g_act_w, g_act_h, sci2.imageExtent.width, sci2.imageExtent.height, nimg1, nimg2, queue2 != NULL ? 2u : 1u);
   fflush(stdout);

   /* 第二条链的渲染信号量、命令池与同步对象（每条线程一套，互不相干） */
   {
      const VkSemaphoreCreateInfo semci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
      for (i = 0; i < nimg2; i++) {
         r = vkCreateSemaphore(dev, &semci, NULL, &render2[i]);
         if (r != VK_SUCCESS)
            fail(EXIT_VK_ERROR, vk_result_str(r));
      }
      const VkCommandPoolCreateInfo cpci = {
         .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
         .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
         .queueFamilyIndex = qfi,
      };
      VK_STEP("twowin.vkCreateCommandPool(2)", vkCreateCommandPool(dev, &cpci, NULL, &pool2));
      const VkCommandBufferAllocateInfo cbai = {
         .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
         .commandPool = pool2,
         .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
         .commandBufferCount = 1,
      };
      VkCommandBuffer cmd2 = VK_NULL_HANDLE;
      VK_STEP("twowin.vkAllocateCommandBuffers(2)", vkAllocateCommandBuffers(dev, &cbai, &cmd2));
      VkSemaphore sem_acq2 = VK_NULL_HANDLE;
      VkFence fence_acq2 = VK_NULL_HANDLE, fence_submit2 = VK_NULL_HANDLE;
      const VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
      VK_STEP("twowin.vkCreateSemaphore(acquire, 2)", vkCreateSemaphore(dev, &semci, NULL, &sem_acq2));
      VK_STEP("twowin.vkCreateFence(acquire, 2)", vkCreateFence(dev, &fci, NULL, &fence_acq2));
      VK_STEP("twowin.vkCreateFence(submit, 2)", vkCreateFence(dev, &fci, NULL, &fence_submit2));

      tw[0].name = "window 1";
      tw[0].d = (struct frame_dev){dev, queue, cmd1, sem_acq1, fence_acq1, fence_submit1};
      tw[0].t = (struct frame_tgt){sc1, imgs1, nimg1, render1};
      tw[1].name = "window 2";
      tw[1].d = (struct frame_dev){dev, queue2 != NULL ? queue2 : queue, cmd2, sem_acq2, fence_acq2, fence_submit2};
      tw[1].t = (struct frame_tgt){sc2, imgs2, nimg2, render2};

      /* 队列只有一条时两条线程共用：submit 与 present 用这把锁外部同步（见 g_queue_lock） */
      if (queue2 == NULL) {
         InitializeCriticalSection(&lock);
         lock_ready = 1;
         g_queue_lock = &lock;
      }
      marker_prefill(dev, qfi, queue);

      QueryPerformanceCounter(&t0);
      for (i = 0; i < 2; i++) {
         thr[i] = CreateThread(NULL, 0, twowin_thread_proc, &tw[i], 0, NULL);
         if (thr[i] == NULL) {
            printf("    twowin: CreateThread -> NULL (GetLastError %lu)\n", (unsigned long)GetLastError());
            fflush(stdout);
            g_check_failures++;
            break;
         }
      }
      if (i != 2) {
         /* 只起来一条：等它跑完再走拆除，不留悬挂线程 */
         for (uint32_t k = 0; k < i; k++) {
            WaitForSingleObject(thr[k], INFINITE);
            CloseHandle(thr[k]);
            thr[k] = NULL;
         }
         g_queue_lock = NULL;
         goto cleanup;
      }

      /* 等两条线程：主线程在这段时间里泵窗口消息，两个可见窗口才不会被判无响应（同 pump_messages 的
       * 理由）。看门狗仍在跑，整轮超过 -t 就按 TIMEOUT 结束。 */
      for (;;) {
         pump_messages();
         const DWORD w = MsgWaitForMultipleObjects(2, thr, TRUE, 100, QS_ALLINPUT);
         if (w == WAIT_OBJECT_0)
            break;
         if (w == WAIT_OBJECT_0 + 2)
            continue; /* 只有消息 */
         if (w == WAIT_TIMEOUT) {
            LARGE_INTEGER tn;
            QueryPerformanceCounter(&tn);
            if (elapsed_ms(t0, tn) > (double)g_timeout_ms)
               fail(EXIT_TIMEOUT, "twowin-threads");
            continue;
         }
         fail(EXIT_VK_ERROR, "twowin-wait");
      }
      for (i = 0; i < 2; i++) {
         CloseHandle(thr[i]);
         thr[i] = NULL;
      }
      g_queue_lock = NULL;
      QueryPerformanceCounter(&t1);
      wall_ms = elapsed_ms(t0, t1);

      for (i = 0; i < 2; i++) {
         const double frames = (double)tw[i].frames;
         const double fps = tw[i].wall_ms > 0.0 ? frames * 1000.0 / tw[i].wall_ms : 0.0;
         printf("    twowin thread %u (%s): %u/%u frames presented in %.1f ms (%.1f fps), last present -> %s\n",
                i + 1, tw[i].name, tw[i].frames, g_frames, tw[i].wall_ms, fps, vk_result_str(tw[i].last));
         if (tw[i].frames != g_frames || (tw[i].last != VK_SUCCESS && tw[i].last != VK_SUBOPTIMAL_KHR))
            g_check_failures++;
      }
      printf("STATS twowin windows=2 threads=%u frames=%u wall_ms=%.1f fps=%.1f\n", (unsigned)i,
             (unsigned)(tw[0].frames + tw[1].frames), wall_ms, wall_ms > 0.0 ? 2.0 * g_frames * 1000.0 / wall_ms : 0.0);
      fflush(stdout);
   }

cleanup:
   g_queue_lock = NULL;
   if (lock_ready)
      DeleteCriticalSection(&lock);
   /* 每个窗口至少显示 1 秒（docs/testing/display-safety.md："程序连续开关多个窗口时，每个窗口至少显示
    * 1 秒"）：-frames 小到几十毫秒时补足，画面不变，只多等一会儿。 */
   while (t_show > 0.0 && now_ms() - t_show < 1000.0) {
      pump_messages();
      Sleep(20);
   }
   (void)vkDeviceWaitIdle(dev);
   for (i = 0; i < nimg2; i++) {
      if (render2[i] != VK_NULL_HANDLE)
         vkDestroySemaphore(dev, render2[i], NULL);
   }
   if (sc2 != VK_NULL_HANDLE)
      vkDestroySwapchainKHR(dev, sc2, NULL);
   if (surf2 != VK_NULL_HANDLE)
      vkDestroySurfaceKHR(inst, surf2, NULL);
   if (pool2 != VK_NULL_HANDLE)
      vkDestroyCommandPool(dev, pool2, NULL);
   if (hwnd2 != NULL) {
      DestroyWindow(hwnd2);
      pump_messages();
   }
   fflush(stdout);
}

int
main(int argc, char **argv)
{
   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
   SetUnhandledExceptionFilter(crash_filter);
   _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
   signal(SIGABRT, on_abort);
   QueryPerformanceFrequency(&g_qpf);
   QueryPerformanceCounter(&g_qpc0);

   /* -selftest 只运行纯函数，必须单独给出：不加载加载器、不开窗口，电脑上就能运行 */
   if (argc == 2 && strcmp(argv[1], "-selftest") == 0)
      return run_selftest();

   int timeout_set = 0;
   int frames_set = 0;
   for (int i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
         char *end = NULL;
         const unsigned long v = strtoul(argv[++i], &end, 0);
         if (end == argv[i] || *end != '\0' || v == 0 || v > 3600000ul) {
            usage();
            return EXIT_USAGE;
         }
         g_timeout_ms = (uint32_t)v;
         timeout_set = 1;
      } else if (strcmp(argv[i], "-show") == 0) {
         g_show = 1;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-twowin") == 0) {
         /* 两个可见窗口、两条线程各自呈现：窗口必须显示，-show 由此一并置上 */
         g_twowin = 1;
         g_show = 1;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-frames") == 0 && i + 1 < argc) {
         char *end = NULL;
         const unsigned long v = strtoul(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || v == 0 || v > 1000000ul) {
            usage();
            return EXIT_USAGE;
         }
         g_frames = (uint32_t)v;
         frames_set = 1;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-size") == 0 && i + 1 < argc) {
         char *end = NULL;
         const unsigned long w = strtoul(argv[++i], &end, 10);
         unsigned long h;
         if (end == argv[i] || *end != 'x' || end[1] == '\0') {
            usage();
            return EXIT_USAGE;
         }
         h = strtoul(end + 1, &end, 10);
         if (*end != '\0' || w == 0 || w > 8192ul || h == 0 || h > 8192ul) {
            usage();
            return EXIT_USAGE;
         }
         g_size_w = (uint32_t)w;
         g_size_h = (uint32_t)h;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-mode") == 0 && i + 1 < argc) {
         ++i;
         if (strcmp(argv[i], "fifo") == 0)
            g_req_mode = VK_PRESENT_MODE_FIFO_KHR;
         else if (strcmp(argv[i], "mailbox") == 0)
            g_req_mode = VK_PRESENT_MODE_MAILBOX_KHR;
         else if (strcmp(argv[i], "immediate") == 0)
            g_req_mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
         else if (strcmp(argv[i], "latest") == 0)
            g_req_mode = VK_PRESENT_MODE_FIFO_LATEST_READY_KHR;
         else {
            usage();
            return EXIT_USAGE;
         }
         g_has_req_mode = 1;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-images") == 0 && i + 1 < argc) {
         char *end = NULL;
         const unsigned long v = strtoul(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || v < 2 || v > 8) {
            usage();
            return EXIT_USAGE;
         }
         g_images = (uint32_t)v;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-trace") == 0) {
         g_trace = 1;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-list") == 0) {
         g_list = 1;
      } else if (strcmp(argv[i], "-monitor") == 0 && i + 1 < argc) {
         g_monitor_arg = argv[++i];
      } else if (strcmp(argv[i], "-fmt") == 0 && i + 1 < argc) {
         ++i;
         if (strcmp(argv[i], "bgra8") == 0)
            g_req_fmt = 0;
         else if (strcmp(argv[i], "rgb10") == 0)
            g_req_fmt = 1;
         else if (strcmp(argv[i], "fp16") == 0)
            g_req_fmt = 2;
         else {
            usage();
            return EXIT_USAGE;
         }
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-cs") == 0 && i + 1 < argc) {
         ++i;
         if (strcmp(argv[i], "srgb") == 0)
            g_req_cs = 0;
         else if (strcmp(argv[i], "hdr10") == 0)
            g_req_cs = 1;
         else if (strcmp(argv[i], "scrgb") == 0)
            g_req_cs = 2;
         else {
            usage();
            return EXIT_USAGE;
         }
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-hdrmeta") == 0) {
         g_hdrmeta = 1;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-pwait") == 0 && i + 1 < argc) {
         char *end = NULL;
         const unsigned long v = strtoul(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || v < 1 || v > 2) {
            usage();
            return EXIT_USAGE;
         }
         g_pwait = (int)v;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-pwait-present-only") == 0) {
         g_pwait_only = 1;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-maint1") == 0) {
         g_maint1 = 1;
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-fse") == 0 && i + 1 < argc) {
         ++i;
         if (strcmp(argv[i], "acquire") == 0)
            g_fse = 1;
         else if (strcmp(argv[i], "release") == 0)
            g_fse = 2;
         else if (strcmp(argv[i], "off") == 0)
            g_fse = 3;
         else {
            usage();
            return EXIT_USAGE;
         }
         g_run_mode = 1;
      } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/?") == 0) {
         usage();
         return 0;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }
   /* -list 只打印，与会呈现的模式互斥；独占全屏、呈现等待与维护扩展不能在同一进程里同时判定 */
   if (g_list && (g_pwait || g_pwait_only || g_fse || g_maint1 || g_twowin)) {
      printf("ERROR: -list cannot be combined with -pwait, -pwait-present-only, -fse, -maint1 or -twowin"
             " (list=1 pwait=%d pwait_present_only=%d fse=%d maint1=%d twowin=%d)\n",
             g_pwait, g_pwait_only, g_fse, g_maint1, g_twowin);
      return EXIT_USAGE;
   }
   /* -pwait-present-only 单独给出时也走呈现等待路径，下面才把 g_pwait 置 1；互斥检查按选中的路径判，
    * 不能等 g_pwait 置好之后再判，否则它可与 -maint1 同时通过检查而实际运行 -pwait。 */
   const int pwait_selected = g_pwait || g_pwait_only;
   if ((pwait_selected && g_fse) || (pwait_selected && g_maint1) || (g_fse && g_maint1) || (g_twowin && (pwait_selected || g_fse || g_maint1))) {
      printf("ERROR: -pwait, -pwait-present-only, -fse, -maint1 and -twowin are mutually exclusive"
             " (pwait=%d pwait_present_only=%d fse=%d maint1=%d twowin=%d)\n",
             g_pwait, g_pwait_only, g_fse, g_maint1, g_twowin);
      return EXIT_USAGE;
   }
   if (g_pwait_only && !g_pwait) {
      g_pwait = 1; /* 只给 -pwait-present-only 时按一代标识 */
      printf("note: -pwait-present-only without -pwait uses generation 1\n");
   }
   /* 帧数缺省：呈现等待 600 帧（与 595 个刷新周期比），独占全屏 300 帧（规则给的缺省），维护扩展 300 帧 */
   if ((g_pwait || g_pwait_only) && !frames_set)
      g_frames = 600;
   if (g_fse && !frames_set)
      g_frames = 300;
   if (g_maint1 && !frames_set)
      g_frames = 300;
   /* -twowin：缺省 600 帧（两个窗口各 600 帧，60 Hz 上约 10 s；上板要跑数分钟时用 -frames 加长）。
    * -trace 在这个模式里关掉：frame_present 的帧号是静态变量，两条线程同时写会乱。 */
   if (g_twowin && !frames_set)
      g_frames = 600;
   if (g_twowin && g_trace) {
      g_trace = 0;
      printf("note: -trace is ignored with -twowin (the frame counter in frame_present is shared by two threads)\n");
   }
   if (g_fse)
      g_show = 1; /* 独占全屏要求窗口在前台，窗口必须显示 */
   /* 运行模式没给 -t 时按帧数放宽看门狗：软件路径限速约 30 帧/秒，600 帧约 20 s，缺省 20 s 会误杀 */
   if (g_run_mode && !timeout_set)
      g_timeout_ms = 30000u + g_frames * 200u;
   CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));

   printf("vkswap %s, %s build, timeout %u ms\n", VKSWAP_VERSION,
#if defined(_M_ARM64)
          "ARM64",
#else
          "x64",
#endif
          g_timeout_ms);
   static const char *const env_names[] = {"MESA_VK_WSI_DEBUG", "MESA_VK_WSI_PRESENT_MODE", "VK_LOADER_DEBUG",
                                           "VK_DRIVER_FILES",   "VK_ICD_FILENAMES",         "PANVK_DEBUG",
                                           "MESA_LOG_LEVEL"};
   for (size_t i = 0; i < sizeof(env_names) / sizeof(env_names[0]); i++) {
      const char *v = getenv(env_names[i]);
      if (v != NULL)
         printf("env %s=%s\n", env_names[i], v);
   }
   fflush(stdout);

   /* -monitor：先列出显示器并选出目标，选不到按用法错误结束（不在别的显示器上开窗口） */
   HMONITOR place_mon = NULL;
   if (g_monitor_arg != NULL) {
      place_mon = pick_monitor(g_monitor_arg);
      if (place_mon == NULL)
         return EXIT_USAGE;
   }

   /* ---- 1. 隐藏窗口（wgltri 同款）+ GDI 自检 ---- */
   step("CreateWindowEx(hidden)");
   WNDCLASSA wc;
   memset(&wc, 0, sizeof(wc));
   wc.style = CS_OWNDC;
   wc.lpfnWndProc = DefWindowProcA;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.lpszClassName = "vkswap";
   /* 背景刷与清屏色同为 BG_GRAY：-show 时 show_window_dark 用它把首帧之前的客户区擦成深灰，避免整窗白闪
    * （P0 安全规则，见 docs/testing/display-safety.md） */
   wc.hbrBackground = CreateSolidBrush(RGB(BG_GRAY, BG_GRAY, BG_GRAY));
   RECT wr = {0, 0, (LONG)g_size_w, (LONG)g_size_h};
   AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
   DWORD style = WS_OVERLAPPEDWINDOW;
   int wx = CW_USEDEFAULT, wy = CW_USEDEFAULT;
   int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
   if (place_mon != NULL && !g_fse) {
      /* -monitor：窗口左上角放在该显示器工作区左上角再偏 MONITOR_OFFSET；尺寸与内容不变 */
      MONITORINFO mi;
      memset(&mi, 0, sizeof(mi));
      mi.cbSize = sizeof(mi);
      if (GetMonitorInfoA(place_mon, &mi)) {
         wx = mi.rcWork.left + MONITOR_OFFSET;
         wy = mi.rcWork.top + MONITOR_OFFSET;
      }
   }
   if (g_fse) {
      /* 独占全屏：无边框窗口盖满目标显示器，客户区与显示器矩形相同（规范要求交换链的 extent 与显示器一致）。
       * 目标显示器缺省是主显示器，-monitor 给出时是它。 */
      POINT pt = {0, 0};
      MONITORINFO mi;
      memset(&mi, 0, sizeof(mi));
      mi.cbSize = sizeof(mi);
      g_hmon = place_mon != NULL ? place_mon : MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
      if (g_hmon != NULL && GetMonitorInfoA(g_hmon, &mi)) {
         wx = mi.rcMonitor.left;
         wy = mi.rcMonitor.top;
         ww = mi.rcMonitor.right - mi.rcMonitor.left;
         wh = mi.rcMonitor.bottom - mi.rcMonitor.top;
      } else {
         printf("    note: monitor info unavailable (GetLastError %lu); using -size at the default position\n",
                (unsigned long)GetLastError());
      }
      style = WS_POPUP;
      g_size_w = (uint32_t)ww;
      g_size_h = (uint32_t)wh;
   }
   HWND hwnd = RegisterClassA(&wc) == 0 ? NULL
                                        : CreateWindowExA(0, "vkswap", "vkswap", style, wx, wy, ww, wh, NULL, NULL,
                                                          wc.hInstance, NULL);
   if (hwnd == NULL) {
      printf(" FAILED (GetLastError %lu)\n", (unsigned long)GetLastError());
      fail(EXIT_WINDOW, "n/a");
   }
   done();
   if (g_hmon == NULL)
      g_hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
   if (g_show)
      show_window_dark(hwnd); /* -show 才走这里：先显示再查 caps，currentExtent 才跟客户区一致 */
   print_session_info(hwnd);
   if (g_list || g_monitor_arg != NULL)
      print_window_monitor(hwnd);
   gdi_probe(hwnd);

   /* ---- 2. loader + instance ---- */
   step("LoadLibraryW(vulkan-1.dll)");
   HMODULE lib = LoadLibraryW(L"vulkan-1.dll");
   if (lib == NULL) {
      printf(" FAILED (GetLastError %lu)\n", (unsigned long)GetLastError());
      fail(EXIT_NO_LOADER, "n/a");
   }
   vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(lib, "vkGetInstanceProcAddr");
   const char *missing = vkGetInstanceProcAddr == NULL ? "vkGetInstanceProcAddr" : NULL;
#define LOAD_G(f)                                                                                                      \
   if (missing == NULL && (f = (PFN_##f)vkGetInstanceProcAddr(NULL, #f)) == NULL)                                      \
      missing = #f;
   GLOBAL_FUNCS(LOAD_G)
   if (missing != NULL) {
      printf(" FAILED (missing %s)\n", missing);
      fail(EXIT_NO_LOADER, "n/a");
   }
   done();

   step("vkEnumerateInstanceExtensionProperties");
   uint32_t n = 0;
   VkExtensionProperties ie[256];
   VkResult r = vkEnumerateInstanceExtensionProperties(NULL, &n, NULL);
   if (r == VK_SUCCESS) {
      n = n < 256 ? n : 256;
      r = vkEnumerateInstanceExtensionProperties(NULL, &n, ie);
   }
   vk_check(r, EXIT_INSTANCE);
   const int has_dbg = has_ext(ie, n, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
   const int has_surf = has_ext(ie, n, VK_KHR_SURFACE_EXTENSION_NAME);
   const int has_win32 = has_ext(ie, n, VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
   /* 表面维护扩展的两代名字，列出的都启用（maint1_pick_device 前的说明） */
   const int has_surf_maint1_khr = has_ext(ie, n, VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
   const int has_surf_maint1_ext = has_ext(ie, n, VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
   /* 新功能用到的两个实例扩展：全屏独占与二代呈现等待的表面能力查询要第 2 版表面能力（二代的两个设备扩展
    * 在 vk.xml 里也依赖它），HDR 的两行要色彩空间扩展，维护扩展的两项查询要 surface_maintenance1。
    * 只在用到时才启用：原形态的实例扩展集与格式表都不变。 */
   const int has_caps2 = has_ext(ie, n, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
   const int has_cs_ext = has_ext(ie, n, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
   const int want_caps2 = (g_list || g_pwait == 2 || (g_fse >= 1 && g_fse <= 2) || g_maint1) && has_caps2;
   const int want_cs_ext = (g_list || g_req_fmt >= 0 || g_req_cs >= 0) && has_cs_ext;
   printf("    %u instance extensions; VK_KHR_surface %s, VK_KHR_win32_surface %s, VK_EXT_debug_utils %s\n", n,
          has_surf ? "yes" : "NO", has_win32 ? "yes" : "NO", has_dbg ? "yes" : "no");
   if (g_list || g_req_fmt >= 0 || g_req_cs >= 0 || g_fse || g_pwait == 2 || g_maint1)
      printf("    probe: VK_KHR_get_surface_capabilities2 %s (%s), VK_EXT_swapchain_colorspace %s (%s)\n",
             has_caps2 ? "listed" : "not listed", want_caps2 ? "enabled" : "off",
             has_cs_ext ? "listed" : "not listed", want_cs_ext ? "enabled" : "off");
   if (!has_surf || !has_win32)
      fail(EXIT_INSTANCE, "VK_ERROR_EXTENSION_NOT_PRESENT");
   if (g_pwait == 2 && !has_caps2)
      fail(EXIT_INSTANCE, "VK_KHR_get_surface_capabilities2-not-present");
   /* -maint1：两代名字各列没列出，连同加载器的实例版本写一行；KHR 名字缺失时由版本看出是不是加载器早于 1.4.321。 */
   if (g_maint1) {
      const PFN_vkEnumerateInstanceVersion eiv =
         (PFN_vkEnumerateInstanceVersion)vkGetInstanceProcAddr(NULL, "vkEnumerateInstanceVersion");
      uint32_t iv = VK_API_VERSION_1_0;
      const VkResult ivr = eiv != NULL ? eiv(&iv) : VK_SUCCESS;
      printf("    maint1: loader instance version %u.%u.%u (%s); VK_KHR_surface_maintenance1 %s, "
             "VK_EXT_surface_maintenance1 %s\n",
             VK_API_VERSION_MAJOR(iv), VK_API_VERSION_MINOR(iv), VK_API_VERSION_PATCH(iv),
             eiv == NULL ? "no vkEnumerateInstanceVersion" : vk_result_str(ivr),
             has_surf_maint1_khr ? "listed" : "not listed", has_surf_maint1_ext ? "listed" : "not listed");
   }
   /* -maint1：表面维护扩展（任一代）与第 2 版表面能力缺一不可，缺时如实跳过并以 0 退出（写明缺哪一项）。 */
   const char *maint1_inst_missing = maint1_instance_missing(has_surf_maint1_khr, has_surf_maint1_ext);
   if (g_maint1 && (!has_caps2 || maint1_inst_missing != NULL)) {
      const char *why = !has_caps2 ? "VK_KHR_get_surface_capabilities2" : maint1_inst_missing;
      printf("    maint1: unsupported (%s is not listed)\n", why);
      fflush(stdout);
      DestroyWindow(hwnd);
      printf("GDI probe: %s\nRESULT maint1 frames=0 failures=0 skip=unsupported missing=%s exit=%d\n", g_gdi_summary,
             why, EXIT_PASS);
      fflush(stdout);
      return EXIT_PASS;
   }

   step("vkCreateInstance");
   const char *iexts[8];
   uint32_t niext = 0;
   iexts[niext++] = VK_KHR_SURFACE_EXTENSION_NAME;
   iexts[niext++] = VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
   if (has_dbg)
      iexts[niext++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
   if (want_caps2)
      iexts[niext++] = VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME;
   if (g_maint1 && has_surf_maint1_khr)
      iexts[niext++] = VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME;
   if (g_maint1 && has_surf_maint1_ext)
      iexts[niext++] = VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME;
   if (want_cs_ext)
      iexts[niext++] = VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME;
   VkDebugUtilsMessengerCreateInfoEXT mci = {
      .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
      .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
      .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                     VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
      .pfnUserCallback = debug_cb,
   };
   const VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "vkswap",
      .apiVersion = VK_API_VERSION_1_1,
   };
   const VkInstanceCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pNext = has_dbg ? &mci : NULL,
      .pApplicationInfo = &app,
      .enabledExtensionCount = niext,
      .ppEnabledExtensionNames = iexts,
   };
   VkInstance inst = VK_NULL_HANDLE;
   vk_check(vkCreateInstance(&ici, NULL, &inst), EXIT_INSTANCE);
#define LOAD_I(f)                                                                                                      \
   if (missing == NULL && (f = (PFN_##f)vkGetInstanceProcAddr(inst, #f)) == NULL)                                      \
      missing = #f;
   INSTANCE_FUNCS(LOAD_I)
   if (missing != NULL) {
      printf("    instance entry point missing: %s\n", missing);
      fail(EXIT_VK_ERROR, "entrypoint-missing");
   }
   if (want_caps2) {
      vkGetPhysicalDeviceSurfaceCapabilities2KHR =
         (PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR)vkGetInstanceProcAddr(
            inst, "vkGetPhysicalDeviceSurfaceCapabilities2KHR");
      if (vkGetPhysicalDeviceSurfaceCapabilities2KHR == NULL) {
         printf("    VK_KHR_get_surface_capabilities2 enabled but vkGetPhysicalDeviceSurfaceCapabilities2KHR is "
                "missing; full-screen-exclusive capabilities will not be queried\n");
         if (g_pwait == 2)
            fail(EXIT_VK_ERROR, "vkGetPhysicalDeviceSurfaceCapabilities2KHR-missing");
      }
   }
   /* 维护扩展与 FIFO_LATEST_READY 要看设备特性：入口在 Vulkan 1.1 核心里，按需取；缺入口时两项都按不支持处理 */
   if (g_maint1 || (g_run_mode && g_has_req_mode && g_req_mode == VK_PRESENT_MODE_FIFO_LATEST_READY_KHR))
      vkGetPhysicalDeviceFeatures2 = (PFN_vkGetPhysicalDeviceFeatures2)vkGetInstanceProcAddr(
         inst, "vkGetPhysicalDeviceFeatures2");
   VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
   if (has_dbg) {
      vkCreateDebugUtilsMessengerEXT =
         (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(inst, "vkCreateDebugUtilsMessengerEXT");
      vkDestroyDebugUtilsMessengerEXT =
         (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(inst, "vkDestroyDebugUtilsMessengerEXT");
      if (vkCreateDebugUtilsMessengerEXT != NULL)
         vkCreateDebugUtilsMessengerEXT(inst, &mci, NULL, &messenger);
   }

   /* ---- 3. 选设备 ---- */
   step("vkEnumeratePhysicalDevices");
   VkPhysicalDevice pds[16];
   uint32_t npd = 16;
   r = vkEnumeratePhysicalDevices(inst, &npd, pds);
   probe_umd_report("vk");
   if (r == VK_ERROR_INITIALIZATION_FAILED) /* loader 1.3+ 在 0 个设备时这样报（vkmini.c 文件头） */
      npd = 0;
   else
      vk_check(r, EXIT_VK_ERROR);
   if (npd == 0) {
      printf(" -> 0 physical devices\n");
      fail(EXIT_NO_DEVICE, vk_result_str(r));
   }
   uint32_t pick = UINT32_MAX;
   for (uint32_t i = 0; i < npd; i++) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pds[i], &p);
      printf("    [%u] %s (api %u.%u.%u, driverVersion 0x%08x, vendor 0x%04x device 0x%04x)\n", i, p.deviceName,
             VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion),
             p.driverVersion, p.vendorID, p.deviceID);
      if (pick == UINT32_MAX && strstr(p.deviceName, "Mali") != NULL)
         pick = i;
   }
   if (pick == UINT32_MAX)
      pick = 0;
   const VkPhysicalDevice pd = pds[pick];
   printf("    picked [%u]\n", pick);

   /* ---- 4. surface 与它的全部查询 ---- */
   step("vkCreateWin32SurfaceKHR");
   const VkWin32SurfaceCreateInfoKHR wsci = {
      .sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
      .hinstance = wc.hInstance,
      .hwnd = hwnd,
   };
   VkSurfaceKHR surf = VK_NULL_HANDLE;
   vk_check(vkCreateWin32SurfaceKHR(inst, &wsci, NULL, &surf), EXIT_VK_ERROR);

   step("vkGetPhysicalDeviceSurfaceSupportKHR");
   VkQueueFamilyProperties qfp[16];
   uint32_t nqf = 16, qfi = UINT32_MAX;
   VkBool32 sup[16];
   vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, qfp);
   r = VK_SUCCESS;
   for (uint32_t i = 0; i < nqf && r == VK_SUCCESS; i++) {
      sup[i] = VK_FALSE;
      r = vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, surf, &sup[i]);
   }
   vk_check(r, EXIT_VK_ERROR);
   for (uint32_t i = 0; i < nqf; i++) {
      printf("    family[%u] flags 0x%x count %u: surface support %u, Win32PresentationSupport %u\n", i,
             qfp[i].queueFlags, qfp[i].queueCount, sup[i], vkGetPhysicalDeviceWin32PresentationSupportKHR(pd, i));
      if (qfi == UINT32_MAX && sup[i] && (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))
         qfi = i;
   }
   if (qfi == UINT32_MAX)
      fail(EXIT_NO_DEVICE, "no-graphics-family-with-present-support");

   step("vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
   VkSurfaceCapabilitiesKHR caps;
   memset(&caps, 0, sizeof(caps));
   vk_check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, surf, &caps), EXIT_VK_ERROR);
   printf("    imageCount min %u max %u; currentExtent %ux%u, min %ux%u, max %ux%u; maxArrayLayers %u\n"
          "    transforms 0x%x (current 0x%x); compositeAlpha 0x%x; usage 0x%x\n",
          caps.minImageCount, caps.maxImageCount, caps.currentExtent.width, caps.currentExtent.height,
          caps.minImageExtent.width, caps.minImageExtent.height, caps.maxImageExtent.width, caps.maxImageExtent.height,
          caps.maxImageArrayLayers, caps.supportedTransforms, caps.currentTransform, caps.supportedCompositeAlpha,
          caps.supportedUsageFlags);

   step("vkGetPhysicalDeviceSurfaceFormatsKHR");
   VkSurfaceFormatKHR fmts[MAX_LIST];
   uint32_t nfmt = MAX_LIST;
   vk_check(vkGetPhysicalDeviceSurfaceFormatsKHR(pd, surf, &nfmt, fmts), EXIT_VK_ERROR);
   for (uint32_t i = 0; i < nfmt; i++)
      printf("    [%u] format %d (%s), colorSpace %d\n", i, (int)fmts[i].format, fmt_name(fmts[i].format),
             (int)fmts[i].colorSpace);
   if (nfmt == 0)
      fail(EXIT_VK_ERROR, "no-surface-format");

   /* -fmt/-cs 指定的组合必须在表面列表里；不在时按用法错误处理，退出码 4。原形态取第一项。 */
   int sel = 0;
   if (g_req_fmt >= 0 || g_req_cs >= 0) {
      sel = pick_surface_format(fmts, nfmt);
      if (sel < 0)
         fail(EXIT_VK_ERROR, "surface-format-unsupported");
      printf("    picked format %d (%s) with colorSpace %d (%s)\n", (int)fmts[sel].format,
             fmt_name(fmts[sel].format), (int)fmts[sel].colorSpace, cs_name(fmts[sel].colorSpace));
   }

   step("vkGetPhysicalDeviceSurfacePresentModesKHR");
   VkPresentModeKHR pms[MAX_LIST];
   uint32_t npm = MAX_LIST;
   vk_check(vkGetPhysicalDeviceSurfacePresentModesKHR(pd, surf, &npm, pms), EXIT_VK_ERROR);
   int has_fifo = 0;
   for (uint32_t i = 0; i < npm; i++) {
      printf("    [%u] %d (%s)\n", i, (int)pms[i], pm_list_name(pms[i]));
      has_fifo |= pms[i] == VK_PRESENT_MODE_FIFO_KHR;
   }
   if (!has_fifo)
      printf("    note: FIFO not listed (the spec requires it); using FIFO anyway\n");
   /* 运行模式才用请求的呈现模式；探针模式照旧固定 FIFO。维护扩展一律以 FIFO 为底。 */
   VkPresentModeKHR chosen = VK_PRESENT_MODE_FIFO_KHR;
   if (g_run_mode && g_has_req_mode) {
      int have = 0;
      for (uint32_t i = 0; i < npm; i++)
         have |= pms[i] == g_req_mode;
      if (have)
         chosen = g_req_mode;
      else /* 请求的模式表面不支持：退回 FIFO 并写明原因 */
         printf("    note: requested present mode %s not in the surface's list (%u modes); using FIFO instead\n",
                pm_name(g_req_mode), npm);
   }
   if (g_maint1)
      chosen = VK_PRESENT_MODE_FIFO_KHR;

   /* ---- 5. device + swapchain ---- */
   step("vkEnumerateDeviceExtensionProperties");
   VkExtensionProperties de[512];
   uint32_t nde = 512;
   vk_check(vkEnumerateDeviceExtensionProperties(pd, NULL, &nde, de), EXIT_VK_ERROR);
   const int has_pid1 = has_ext(de, nde, VK_KHR_PRESENT_ID_EXTENSION_NAME);
   const int has_pw1 = has_ext(de, nde, VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
   const int has_pid2 = has_ext(de, nde, VK_KHR_PRESENT_ID_2_EXTENSION_NAME);
   const int has_pw2 = has_ext(de, nde, VK_KHR_PRESENT_WAIT_2_EXTENSION_NAME);
   const int has_hdrmeta = has_ext(de, nde, VK_EXT_HDR_METADATA_EXTENSION_NAME);
   const int has_fse = has_ext(de, nde, VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME);
   const int has_scm1_khr = has_ext(de, nde, VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
   const int has_scm1_ext = has_ext(de, nde, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
   /* 交换链维护扩展取与实例同一代（实例侧只启用了列出的名字，见 maint1_pick_device 前的说明） */
   const struct maint1_pick scm1 = maint1_pick_device(has_surf_maint1_khr, has_surf_maint1_ext, has_scm1_khr,
                                                      has_scm1_ext);
   const int has_latest = has_ext(de, nde, VK_KHR_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME);
   printf("    %u device extensions; VK_KHR_swapchain %s\n", nde,
          has_ext(de, nde, VK_KHR_SWAPCHAIN_EXTENSION_NAME) ? "yes" : "NO");
   if (!has_ext(de, nde, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
      fail(EXIT_NO_DEVICE, "VK_ERROR_EXTENSION_NOT_PRESENT");
   if (g_list || g_pwait || g_hdrmeta || (g_fse >= 1 && g_fse <= 2))
      printf("    probe: VK_KHR_present_id %s, VK_KHR_present_wait %s, VK_KHR_present_id2 %s, "
             "VK_KHR_present_wait2 %s, VK_EXT_hdr_metadata %s, VK_EXT_full_screen_exclusive %s\n",
             has_pid1 ? "yes" : "no", has_pw1 ? "yes" : "no", has_pid2 ? "yes" : "no", has_pw2 ? "yes" : "no",
             has_hdrmeta ? "yes" : "no", has_fse ? "yes" : "no");
   if (g_maint1 || (g_run_mode && g_has_req_mode && g_req_mode == VK_PRESENT_MODE_FIFO_LATEST_READY_KHR))
      printf("    probe: VK_KHR_swapchain_maintenance1 %s, VK_EXT_swapchain_maintenance1 %s, "
             "VK_KHR_present_mode_fifo_latest_ready %s\n",
             has_scm1_khr ? "yes" : "no", has_scm1_ext ? "yes" : "no", has_latest ? "yes" : "no");
   /* 两项特性只在用到时才查：维护扩展要 swapchainMaintenance1，latest 要 presentModeFifoLatestReady。
    * 扩展没列出或特性为假时不能带建链结构、不能用这一模式，按不支持处理。两代的特性结构 sType 相同。 */
   const int scm1_ok = g_maint1 ? (scm1.swapchain != NULL && query_scm1_feature(pd)) : 0;
   if (g_maint1 && scm1.swapchain != NULL)
      printf("MAINT1 ext device=%s release=%s\n", scm1.swapchain, scm1.release);
   const int latest_ok =
      (g_run_mode && g_has_req_mode && g_req_mode == VK_PRESENT_MODE_FIFO_LATEST_READY_KHR) ? (has_latest &&
                                                                                                query_latest_feature(pd))
                                                                                              : 0;
   if (chosen == VK_PRESENT_MODE_FIFO_LATEST_READY_KHR && !latest_ok) {
      printf("    note: requested present mode fifo_latest_ready needs VK_KHR_present_mode_fifo_latest_ready and its "
             "feature (%s); using FIFO instead\n",
             !has_latest ? "extension not listed" : "feature not supported");
      chosen = VK_PRESENT_MODE_FIFO_KHR;
   }

   /* -list：打印格式、扩展与全屏独占的能力后收尾，不建设备、不呈现。 */
   if (g_list) {
      if (want_caps2 && vkGetPhysicalDeviceSurfaceCapabilities2KHR != NULL) {
         VkSurfaceFullScreenExclusiveWin32InfoEXT fse_win = {
            .sType = VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_WIN32_INFO_EXT,
            .hmonitor = g_hmon,
         };
         VkSurfaceFullScreenExclusiveInfoEXT fse_info = {
            .sType = VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT,
            .pNext = &fse_win,
            .fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_APPLICATION_CONTROLLED_EXT,
         };
         const VkPhysicalDeviceSurfaceInfo2KHR si2 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR,
            .pNext = &fse_info,
            .surface = surf,
         };
         VkSurfaceCapabilitiesFullScreenExclusiveEXT fse_caps = {
            .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_FULL_SCREEN_EXCLUSIVE_EXT,
         };
         VkSurfaceCapabilities2KHR caps2 = {
            .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,
            .pNext = &fse_caps,
         };
         r = vkGetPhysicalDeviceSurfaceCapabilities2KHR(pd, &si2, &caps2);
         printf("    VkSurfaceCapabilitiesFullScreenExclusiveEXT: vkGetPhysicalDeviceSurfaceCapabilities2KHR -> %s, "
                "fullScreenExclusiveSupported %u\n", vk_result_str(r), (unsigned)fse_caps.fullScreenExclusiveSupported);
         if (r != VK_SUCCESS)
            g_check_failures++;
      } else {
         printf("    VkSurfaceCapabilitiesFullScreenExclusiveEXT: not queried (%s)\n",
                want_caps2 ? "entry point missing" : "VK_KHR_get_surface_capabilities2 not available");
      }
      vkDestroySurfaceKHR(inst, surf, NULL);
      if (messenger != VK_NULL_HANDLE && vkDestroyDebugUtilsMessengerEXT != NULL)
         vkDestroyDebugUtilsMessengerEXT(inst, messenger, NULL);
      vkDestroyInstance(inst, NULL);
      DestroyWindow(hwnd);
      printf("GDI probe: %s\nRESULT list formats=%u modes=%u failures=%d exit=%d\n", g_gdi_summary,
             (unsigned)nfmt, (unsigned)npm, g_check_failures, g_check_failures ? EXIT_VK_ERROR : EXIT_PASS);
      fflush(stdout);
      return g_check_failures ? EXIT_VK_ERROR : EXIT_PASS;
   }

   /* -maint1：设备扩展（与实例同一代）或特性缺一不可，缺时如实跳过并以 0 退出（写明缺哪一项）。 */
   if (g_maint1 && !scm1_ok) {
      const char *why = scm1.swapchain == NULL ? scm1.missing : "swapchainMaintenance1 feature";
      printf("    maint1: unsupported (%s is not available)\n", why);
      fflush(stdout);
      vkDestroySurfaceKHR(inst, surf, NULL);
      if (messenger != VK_NULL_HANDLE && vkDestroyDebugUtilsMessengerEXT != NULL)
         vkDestroyDebugUtilsMessengerEXT(inst, messenger, NULL);
      vkDestroyInstance(inst, NULL);
      DestroyWindow(hwnd);
      printf("GDI probe: %s\nRESULT maint1 frames=0 failures=0 skip=unsupported missing=%s exit=%d\n", g_gdi_summary,
             why, EXIT_PASS);
      fflush(stdout);
      return EXIT_PASS;
   }

   /* 要用的设备扩展：呈现等待按代取两个，独占全屏与元数据按参数取。缺一项时说明并退出。 */
   const char *dexts[8];
   uint32_t nde_ext = 0;
   dexts[nde_ext++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
   if (g_pwait == 1 && (!has_pid1 || !has_pw1))
      fail(EXIT_NO_DEVICE, !has_pid1 ? "VK_KHR_present_id-not-present" : "VK_KHR_present_wait-not-present");
   if (g_pwait == 2 && (!has_pid2 || !has_pw2))
      fail(EXIT_NO_DEVICE, !has_pid2 ? "VK_KHR_present_id2-not-present" : "VK_KHR_present_wait2-not-present");
   /* 二代：扩展在设备上报出不等于这个表面支持。规范要求表面报出 VkSurfaceCapabilitiesPresentId2KHR 与
    * VkSurfaceCapabilitiesPresentWait2KHR 才能在它的链上带这两个建链标志；任一项为假时说明并退出，
    * 不带标志硬运行（那样的等待只能等到截止时刻，结论无意义）。 */
   if (g_pwait == 2) {
      int pid2_ok = 0, pw2_ok = 0;
      r = pwait2_surface_caps(pd, surf, "pwait2", &pid2_ok, &pw2_ok);
      if (r != VK_SUCCESS)
         fail(EXIT_VK_ERROR, vk_result_str(r));
      if (!pid2_ok || !pw2_ok)
         fail(EXIT_NO_DEVICE, !pid2_ok ? "surface-presentId2Supported-false" : "surface-presentWait2Supported-false");
   }
   if (g_pwait == 1) {
      dexts[nde_ext++] = VK_KHR_PRESENT_ID_EXTENSION_NAME;
      dexts[nde_ext++] = VK_KHR_PRESENT_WAIT_EXTENSION_NAME;
   } else if (g_pwait == 2) {
      dexts[nde_ext++] = VK_KHR_PRESENT_ID_2_EXTENSION_NAME;
      dexts[nde_ext++] = VK_KHR_PRESENT_WAIT_2_EXTENSION_NAME;
   }
   if (g_hdrmeta) {
      if (!has_hdrmeta)
         fail(EXIT_NO_DEVICE, "VK_EXT_hdr_metadata-not-present");
      dexts[nde_ext++] = VK_EXT_HDR_METADATA_EXTENSION_NAME;
   }
   if (g_fse >= 1 && g_fse <= 2) {
      if (!has_fse)
         fail(EXIT_NO_DEVICE, "VK_EXT_full_screen_exclusive-not-present");
      dexts[nde_ext++] = VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME;
   }
   if (g_maint1)
      dexts[nde_ext++] = scm1.swapchain;
   if (chosen == VK_PRESENT_MODE_FIFO_LATEST_READY_KHR)
      dexts[nde_ext++] = VK_KHR_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME;

   step("vkCreateDevice");
   const float prio = 1.0f;
   /* -twowin 且队列族报两条以上时建两条队列（两条线程各一条，不必共用一条队列做外部同步）；别的模式
    * 仍只建 1 条，设备与输出逐行不变。 */
   const uint32_t twowin_qcount = g_twowin && qfp[qfi].queueCount >= 2 ? 2u : 1u;
   const VkDeviceQueueCreateInfo qci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = qfi,
      .queueCount = twowin_qcount,
      .pQueuePriorities = &prio,
   };
   VkPhysicalDevicePresentIdFeaturesKHR pid_feat = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR,
      .presentId = VK_TRUE,
   };
   VkPhysicalDevicePresentWaitFeaturesKHR pw_feat = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR,
      .presentWait = VK_TRUE,
   };
   VkPhysicalDevicePresentId2FeaturesKHR pid2_feat = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR,
      .presentId2 = VK_TRUE,
   };
   VkPhysicalDevicePresentWait2FeaturesKHR pw2_feat = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_2_FEATURES_KHR,
      .presentWait2 = VK_TRUE,
   };
   VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR scm1_feat = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR,
      .swapchainMaintenance1 = VK_TRUE,
   };
   VkPhysicalDevicePresentModeFifoLatestReadyFeaturesKHR latest_feat = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_MODE_FIFO_LATEST_READY_FEATURES_KHR,
      .presentModeFifoLatestReady = VK_TRUE,
   };
   const void *feat_next = NULL;
   if (g_pwait == 1) {
      pid_feat.pNext = &pw_feat;
      feat_next = &pid_feat;
   } else if (g_pwait == 2) {
      pid2_feat.pNext = &pw2_feat;
      feat_next = &pid2_feat;
   }
   if (g_maint1) {
      scm1_feat.pNext = (void *)feat_next;
      feat_next = &scm1_feat;
   }
   if (chosen == VK_PRESENT_MODE_FIFO_LATEST_READY_KHR) {
      latest_feat.pNext = (void *)feat_next;
      feat_next = &latest_feat;
   }
   VkDeviceCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .pNext = feat_next,
      .queueCreateInfoCount = 1,
      .pQueueCreateInfos = &qci,
      .enabledExtensionCount = nde_ext,
      .ppEnabledExtensionNames = dexts,
   };
   VkDevice dev = VK_NULL_HANDLE;
   vk_check(vkCreateDevice(pd, &dci, NULL, &dev), EXIT_VK_ERROR);
   printf("    queue family %u\n", qfi);
#define LOAD_D(f)                                                                                                      \
   if (missing == NULL && (f = (PFN_##f)vkGetDeviceProcAddr(dev, #f)) == NULL)                                         \
      missing = #f;
   DEVICE_FUNCS(LOAD_D)
   if (missing != NULL) {
      printf("    device entry point missing: %s\n", missing);
      fail(EXIT_VK_ERROR, "entrypoint-missing");
   }
   /* 新功能的入口：用到才取，缺入口时说明并退出 */
   if (g_pwait == 1) {
      vkWaitForPresentKHR = (PFN_vkWaitForPresentKHR)vkGetDeviceProcAddr(dev, "vkWaitForPresentKHR");
      if (vkWaitForPresentKHR == NULL)
         fail(EXIT_VK_ERROR, "vkWaitForPresentKHR-missing");
   } else if (g_pwait == 2) {
      vkWaitForPresent2KHR = (PFN_vkWaitForPresent2KHR)vkGetDeviceProcAddr(dev, "vkWaitForPresent2KHR");
      if (vkWaitForPresent2KHR == NULL)
         fail(EXIT_VK_ERROR, "vkWaitForPresent2KHR-missing");
   }
   if (g_hdrmeta) {
      vkSetHdrMetadataEXT = (PFN_vkSetHdrMetadataEXT)vkGetDeviceProcAddr(dev, "vkSetHdrMetadataEXT");
      if (vkSetHdrMetadataEXT == NULL)
         fail(EXIT_VK_ERROR, "vkSetHdrMetadataEXT-missing");
   }
   if (g_fse >= 1 && g_fse <= 2) {
      vkAcquireFullScreenExclusiveModeEXT =
         (PFN_vkAcquireFullScreenExclusiveModeEXT)vkGetDeviceProcAddr(dev, "vkAcquireFullScreenExclusiveModeEXT");
      vkReleaseFullScreenExclusiveModeEXT =
         (PFN_vkReleaseFullScreenExclusiveModeEXT)vkGetDeviceProcAddr(dev, "vkReleaseFullScreenExclusiveModeEXT");
      if (vkAcquireFullScreenExclusiveModeEXT == NULL || vkReleaseFullScreenExclusiveModeEXT == NULL)
         fail(EXIT_VK_ERROR, "vkAcquire/ReleaseFullScreenExclusiveModeEXT-missing");
   }
   /* 入口名与启用的设备扩展同一代；EXT 入口与 KHR 入口的参数相同，存进同一个指针 */
   if (g_maint1) {
      vkReleaseSwapchainImagesKHR = (PFN_vkReleaseSwapchainImagesKHR)vkGetDeviceProcAddr(dev, scm1.release);
      if (vkReleaseSwapchainImagesKHR == NULL) {
         printf("    device entry point missing: %s (enabled %s)\n", scm1.release, scm1.swapchain);
         fail(EXIT_VK_ERROR, "vkReleaseSwapchainImages-missing");
      }
   }
   VkQueue queue = VK_NULL_HANDLE;
   vkGetDeviceQueue(dev, qfi, 0, &queue);

   /* -maint1：建链之前先查 FIFO 的兼容组与缩放能力；兼容组多于一个模式时建链要带
    * VkSwapchainPresentModesCreateInfoKHR（列出兼容组），该结构也决定逐帧能否换模式。 */
   VkPresentModeKHR compat_modes[MAX_LIST];
   uint32_t ncompat = 0;
   if (g_maint1)
      ncompat = maint1_query(pd, surf, compat_modes);

   step("vkCreateSwapchainKHR");
   uint32_t want = caps.minImageCount > 2 ? caps.minImageCount : 2;
   /* -images N：请求的 minImageCount 取 max(N, caps.minImageCount)，再按 maxImageCount 截。
    * 合成交换链的缓冲数是 MAX2(minImageCount, 2)，请求 3 张即 3 个缓冲 */
   if (g_images != 0u && g_images > want)
      want = g_images;
   if (caps.maxImageCount != 0 && want > caps.maxImageCount)
      want = caps.maxImageCount;
   VkExtent2D ext = caps.currentExtent;
   if (ext.width == 0xFFFFFFFFu) { /* 窗口还没有有效客户区：用请求尺寸夹进 [min,max] */
      ext.width = g_size_w < caps.minImageExtent.width ? caps.minImageExtent.width : g_size_w;
      ext.height = g_size_h < caps.minImageExtent.height ? caps.minImageExtent.height : g_size_h;
      if (caps.maxImageExtent.width != 0 && ext.width > caps.maxImageExtent.width)
         ext.width = caps.maxImageExtent.width;
      if (caps.maxImageExtent.height != 0 && ext.height > caps.maxImageExtent.height)
         ext.height = caps.maxImageExtent.height;
   }
   const VkFormat format = fmts[sel].format == VK_FORMAT_UNDEFINED ? VK_FORMAT_B8G8R8A8_UNORM : fmts[sel].format;
   const VkColorSpaceKHR cs = fmts[sel].colorSpace;
   const VkCompositeAlphaFlagBitsKHR alpha =
      (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) || caps.supportedCompositeAlpha == 0
         ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
         : (VkCompositeAlphaFlagBitsKHR)(caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha + 1u));
   if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
      printf(" supportedUsageFlags lacks TRANSFER_DST (needed for vkCmdClearColorImage)\n");
      fail(EXIT_VK_ERROR, "TRANSFER_DST-usage-unsupported");
   }
   /* 独占全屏的链用 APPLICATION_CONTROLLED，并把目标显示器交给驱动；其余模式不加 pNext。 */
   VkSurfaceFullScreenExclusiveWin32InfoEXT fse_win = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_WIN32_INFO_EXT,
      .hmonitor = g_hmon,
   };
   VkSurfaceFullScreenExclusiveInfoEXT fse_info = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT,
      .pNext = &fse_win,
      .fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_APPLICATION_CONTROLLED_EXT,
   };
   /* 二代的标识与等待都要求链带对应的建链标志（VUID-VkPresentId2KHR-None-10820、
    * VUID-vkWaitForPresent2KHR-None-10816）；表面支持两项已在建设备前核过。一代没有建链标志，由设备特性打开。
    * -pwait 的第二条链照用这一份参数。维护扩展的兼容组多于一个模式时，建链列出整组（presentMode 须在组内）。 */
   const VkSwapchainCreateFlagsKHR sc_flags =
      g_pwait == 2 ? VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR | VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR : 0;
   const VkSwapchainPresentModesCreateInfoKHR sc_modes = {
      .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODES_CREATE_INFO_KHR,
      .presentModeCount = ncompat,
      .pPresentModes = compat_modes,
   };
   const VkSwapchainCreateInfoKHR scci = {
      .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
      .pNext = g_fse >= 1 && g_fse <= 2 ? (const void *)&fse_info
               : g_maint1 && ncompat > 1 ? (const void *)&sc_modes
                                         : NULL,
      .flags = sc_flags,
      .surface = surf,
      .minImageCount = want,
      .imageFormat = format,
      .imageColorSpace = cs,
      .imageExtent = ext,
      .imageArrayLayers = 1,
      .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .preTransform = caps.currentTransform,
      .compositeAlpha = alpha,
      .presentMode = chosen,
      .clipped = VK_TRUE,
   };
   VkSwapchainKHR sc = VK_NULL_HANDLE;
   vk_check(vkCreateSwapchainKHR(dev, &scci, NULL, &sc), EXIT_VK_ERROR);
   printf("    minImageCount %u, format %d (%s), extent %ux%u, %s, compositeAlpha 0x%x\n", want, (int)format,
          fmt_name(format), ext.width, ext.height, pm_name(chosen), (unsigned)alpha);
   if (sc_flags != 0)
      printf("    swapchain flags 0x%x (PRESENT_ID_2 | PRESENT_WAIT_2)\n", (unsigned)sc_flags);
   if (g_maint1 && ncompat > 1)
      printf("    swapchain present modes: %u listed for per-frame switching\n", (unsigned)ncompat);
   g_act_mode = chosen; /* STATS 行写实际的模式与尺寸 */
   g_act_w = ext.width;
   g_act_h = ext.height;
   set_colors(format, cs);

   step("vkGetSwapchainImagesKHR");
   VkImage imgs[MAX_IMAGES];
   uint32_t nimg = MAX_IMAGES;
   vk_check(vkGetSwapchainImagesKHR(dev, sc, &nimg, imgs), EXIT_VK_ERROR);
   printf("    %u images\n", nimg);
   if (nimg == 0)
      fail(EXIT_VK_ERROR, "no-swapchain-images");

   /* ---- 6. 命令与同步对象：acquire 信号量 1 个（每帧等完提交 fence 才复用）、render 信号量每张图一个 ---- */
   const VkCommandPoolCreateInfo cpci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
      .queueFamilyIndex = qfi,
   };
   VkCommandPool pool = VK_NULL_HANDLE;
   VK_STEP("vkCreateCommandPool", vkCreateCommandPool(dev, &cpci, NULL, &pool));
   const VkCommandBufferAllocateInfo cbai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1,
   };
   VkCommandBuffer cmd = VK_NULL_HANDLE;
   VK_STEP("vkAllocateCommandBuffers", vkAllocateCommandBuffers(dev, &cbai, &cmd));
   const VkSemaphoreCreateInfo semci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
   const VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkSemaphore sem_acq = VK_NULL_HANDLE, sem_render[MAX_IMAGES];
   VkFence fence_acq = VK_NULL_HANDLE, fence_submit = VK_NULL_HANDLE;
   memset(sem_render, 0, sizeof(sem_render));
   VK_STEP("vkCreateSemaphore(acquire)", vkCreateSemaphore(dev, &semci, NULL, &sem_acq));
   for (uint32_t i = 0; i < nimg; i++)
      VK_STEP("vkCreateSemaphore(render)", vkCreateSemaphore(dev, &semci, NULL, &sem_render[i]));
   VK_STEP("vkCreateFence(acquire)", vkCreateFence(dev, &fci, NULL, &fence_acq));
   VK_STEP("vkCreateFence(submit)", vkCreateFence(dev, &fci, NULL, &fence_submit));

   /* ---- 6b. 运行模式的灰块像素源（探针模式不建，输出保持不变）：设备内存缓冲，第一帧用 vkCmdFillBuffer 填，
    * 不需要映射；内存类型取要求里的第一个。格式不认时不建，只画背景 ---- */
   VkDeviceMemory mark_mem = VK_NULL_HANDLE;
   if (g_run_mode) {
      g_mark_side = MARK_SIDE;
      if (g_mark_side > g_act_w)
         g_mark_side = g_act_w;
      if (g_mark_side > g_act_h)
         g_mark_side = g_act_h;
      if (g_mark_bpp == 0) {
         printf("    marker: off (swapchain format %d (%s) is not 8-bit RGBA/BGRA); background only\n", (int)format,
                fmt_name(format));
      } else {
         const VkBufferCreateInfo bci = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = (VkDeviceSize)g_mark_side * g_mark_side * g_mark_bpp,
            .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
         };
         VK_STEP("vkCreateBuffer(marker)", vkCreateBuffer(dev, &bci, NULL, &g_mark_buf));
         VkMemoryRequirements mr;
         vkGetBufferMemoryRequirements(dev, g_mark_buf, &mr);
         uint32_t mt = 0;
         while (mt < 32u && !(mr.memoryTypeBits & (1u << mt)))
            mt++;
         if (mt == 32u) {
            printf("    marker buffer: memoryTypeBits 0x%x has no usable type (size %llu)\n", mr.memoryTypeBits,
                   (unsigned long long)mr.size);
            fail(EXIT_VK_ERROR, "marker-no-memory-type");
         }
         const VkMemoryAllocateInfo mai = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = mr.size,
            .memoryTypeIndex = mt,
         };
         VK_STEP("vkAllocateMemory(marker)", vkAllocateMemory(dev, &mai, NULL, &mark_mem));
         VK_STEP("vkBindBufferMemory(marker)", vkBindBufferMemory(dev, g_mark_buf, mark_mem, 0));
         if (format == VK_FORMAT_A2B10G10R10_UNORM_PACK32)
            printf("    marker: %ux%u 10-bit gray code %u on %u, 4-byte pixels, sliding at %.0f px/s (memory type %u)\n",
                   g_mark_side, g_mark_side, (unsigned)((g_mark_fill >> 10) & 0x3FFu),
                   (unsigned)(g_bg_clear.float32[0] * 1023.0f + 0.5f), MARK_SPEED_PX_S, mt);
         else if (format == VK_FORMAT_R16G16B16A16_SFLOAT)
            printf("    marker: %ux%u scRGB gray 1.000 on 0.500, 8-byte pixels, sliding at %.0f px/s (memory type %u)\n",
                   g_mark_side, g_mark_side, MARK_SPEED_PX_S, mt);
         else
            printf("    marker: %ux%u gray 0x%02x on gray 0x%02x background, sliding at %.0f px/s (memory type %u)\n",
                   g_mark_side, g_mark_side, MARK_GRAY, BG_GRAY, MARK_SPEED_PX_S, mt);
      }
   }

   /* ---- 7. 帧：按参数选路径。原探针形态与运行模式不变，新参数各自一条路径 ---- */
   const struct frame_dev fd = {dev, queue, cmd, sem_acq, fence_acq, fence_submit};
   const struct frame_tgt ft = {sc, imgs, nimg, sem_render};
   const struct pwait_env pe = {inst, pd, qfi, hwnd, &scci};
   if (g_pwait)
      run_pwait(&fd, &ft, &pe);
   else if (g_maint1)
      run_maint1(&fd, &ft, want, compat_modes, ncompat);
   else if (g_fse)
      run_fse(&fd, &ft, hwnd);
   else if (g_twowin) {
      /* 建设备时按 -twowin 要了两条队列（队列族报得出来时）：各线程一条，否则两条线程共用第一条
       * （见 g_queue_lock）。 */
      VkQueue queue2 = NULL;
      if (twowin_qcount >= 2) {
         vkGetDeviceQueue(dev, qfi, 1, &queue2);
         if (queue2 == NULL) {
            printf("    twowin: vkGetDeviceQueue(1) gave no second queue though the device asked for 2; sharing one\n");
            fflush(stdout);
         }
      }
      run_twowin(inst, pd, dev, queue, qfi, queue2, &scci, hwnd, sc, imgs, nimg, cmd, sem_acq, sem_render,
                 fence_acq, fence_submit);
   } else if (g_run_mode) {
      if (g_show)
         print_run_client(hwnd);
      run_frames(dev, queue, sc, imgs, nimg, cmd, sem_acq, sem_render, fence_acq, fence_submit);
   } else
      probe_frames(dev, queue, sc, imgs, nimg, cmd, sem_acq, sem_render, fence_acq, fence_submit);

   /* ---- 8. 拆除 ---- */
   VK_STEP("vkDeviceWaitIdle", vkDeviceWaitIdle(dev));
   step("teardown(Destroy*)");
   vkDestroyFence(dev, fence_submit, NULL);
   vkDestroyFence(dev, fence_acq, NULL);
   for (uint32_t i = 0; i < nimg; i++)
      vkDestroySemaphore(dev, sem_render[i], NULL);
   vkDestroySemaphore(dev, sem_acq, NULL);
   if (g_mark_buf != VK_NULL_HANDLE)
      vkDestroyBuffer(dev, g_mark_buf, NULL);
   if (mark_mem != VK_NULL_HANDLE)
      vkFreeMemory(dev, mark_mem, NULL);
   vkDestroyCommandPool(dev, pool, NULL);
   vkDestroySwapchainKHR(dev, sc, NULL);
   vkDestroyDevice(dev, NULL);
   vkDestroySurfaceKHR(inst, surf, NULL);
   if (messenger != VK_NULL_HANDLE && vkDestroyDebugUtilsMessengerEXT != NULL)
      vkDestroyDebugUtilsMessengerEXT(inst, messenger, NULL);
   vkDestroyInstance(inst, NULL);
   DestroyWindow(hwnd);
   done();

   printf("GDI probe: %s\n", g_gdi_summary);
   /* 与前一段的分派次序一致：先 -pwait，再 -maint1，最后 -fse。 */
   if (g_pwait)
      printf("RESULT pwait gen=%d frames=%u failures=%d exit=%d\n", g_pwait, (unsigned)g_frames, g_check_failures,
             g_check_failures ? EXIT_VK_ERROR : EXIT_PASS);
   else if (g_maint1)
      printf("RESULT maint1 frames=%u failures=%d exit=%d\n", (unsigned)g_maint1_frames, g_check_failures,
             g_check_failures ? EXIT_VK_ERROR : EXIT_PASS);
   else if (g_fse)
      printf("RESULT fse mode=%s frames=%u failures=%d exit=%d\n", fse_name(g_fse), (unsigned)g_frames,
             g_check_failures, g_check_failures ? EXIT_VK_ERROR : EXIT_PASS);
   else if (g_twowin)
      printf("RESULT twowin windows=2 threads=2 frames=%u failures=%d exit=%d\n", (unsigned)g_frames, g_check_failures,
             g_check_failures ? EXIT_VK_ERROR : EXIT_PASS);
   else
      printf("RESULT pass exit=%d\n", EXIT_PASS);
   fflush(stdout);
   return g_check_failures ? EXIT_VK_ERROR : EXIT_PASS;
}
