/*
 * gpu-win/mesa/tests/vkinterop/vkinterop.c：D3D11 与 Vulkan 之间共享纹理的双向核对。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：TST-BRD-PROBE
 *
 * 用途：核对"每张 Vulkan 交换链图像就是一张 D3D11 共享纹理"（做法 B）两端的基础。做两个方向：
 *   方向一：D3D11 建共享 NT 纹理并写图样 A → Vulkan 按 NT 句柄导入成图像 → 拷进缓冲 → 逐像素与图样 A 比；
 *   方向二：Vulkan 往同一张导入的图像写图样 B → D3D11 拷进 staging 读回 → 逐像素与图样 B 比。
 * 建共享纹理、取 NT 句柄、按适配器 LUID 选设备、逐像素比对的写法与 d3d11probe 的 -share 一项同源。
 *
 * 流程（每步一行 "[时刻] 步骤 ok/FAILED"）：
 *   1. DXGI 枚举适配器（-warp 选软件适配器；否则按 vkinterop_adapter.h 选支持渲染的 RK3588 适配器，没有时退到
 *      第一个支持渲染的非软件适配器）→ D3D11CreateDevice（FL 11_1→10_0）→
 *      256x256 B8G8R8A8_UNORM 共享纹理（MISC_SHARED_NTHANDLE|MISC_SHARED_KEYEDMUTEX；建不出时退到
 *      MISC_SHARED|MISC_SHARED_NTHANDLE 并写明原因）→ IDXGIResource1::CreateSharedHandle 取 NT 句柄。
 *   2. 写图样 A（UpdateSubresource）→ 等 GPU → LoadLibraryW(vulkan-1.dll) → 实例（有就开
 *      VK_KHR_external_memory_capabilities、VK_KHR_get_physical_device_properties2）→ 选物理设备（按 D3D 适配器
 *      的 LUID 匹配，匹配不到退到第 0 个并打 NOTE）→ 设备（VK_KHR_external_memory、VK_KHR_external_memory_win32）。
 *   3. vkGetPhysicalDeviceImageFormatProperties2KHR 查这种句柄 + 格式 + 布局能不能用 →
 *      vkGetMemoryWin32HandlePropertiesKHR → vkCreateImage → vkGetImageMemoryRequirements →
 *      vkAllocateMemory（导入 + dedicated）→ 绑定 → 线性布局时再查 vkGetImageSubresourceLayout 取行距。
 *   4. 两个方向各做一次。每次 Vulkan 访问图像之前以 GENERAL 从 VK_QUEUE_FAMILY_EXTERNAL 取得所有权，访问之后
 *      以 GENERAL 释放回 VK_QUEUE_FAMILY_EXTERNAL（图像的内容归 D3D11，规范要求与外部队列族转移所有权）。
 *
 * 图像布局（两种都试，见下）：D3D11 共享纹理的显存布局由 D3D 驱动决定，不一定是行主序。
 *   - LINEAR：行主序，行距取 vkGetImageSubresourceLayout。本项目自己的驱动（D3D 用户态驱动 + Vulkan 驱动）
 *     分配与导入都是行主序，板上走这一路。
 *   - OPTIMAL：驱动自选布局。NVIDIA 的 D3D11 共享纹理在显存里是 4x4 像素一块的平铺布局，按 LINEAR 导入时
 *     驱动把显存当行主序读，读回的内容对不上；按 OPTIMAL 导入就对得上（电脑上的实测，见文档）。
 *   缺省自动：先 LINEAR，两个方向有不一致的再换 OPTIMAL 重运行一遍。-linear / -optimal 固定一种。
 *
 * 与 WSI 的关系：WSI 每帧做的正是"Vulkan 往导入的共享纹理里渲染 → D3D11 CopyResource 到交换链后备缓冲"。
 * 本程序把这条链的两端各测一遍，证明两边看见的是同一份像素。零拷贝（交换链缓冲直接导入）不在这里测，见
 * d3d11probe -presentcaps 的 buf0_shared 一段。
 *
 * 用法：vkinterop [-warp] [-linear|-optimal] [-ext <d3d11|d3d12|vk|all>] [-depth-share] [-t <超时 ms>] [-h]
 *   程序全程离屏运行，不创建窗口，不在屏幕上绘制任何内容。
 *   -warp      D3D11 建在 WARP（Microsoft Basic Render Driver）上，仅在电脑上用于对照。WARP 没有对应的 Vulkan
 *              设备，Vulkan 侧按 LUID 匹配失败后退到第 0 个设备并输出 NOTE。
 *   -linear    仅使用行主序图像；-optimal 仅使用驱动自选布局。缺省依次尝试两种布局。
 *   -ext <组>  运行扩展互操作组（d3d11、d3d12、vk，或 all 依次执行三组），明细行前缀 VKI-EXT。
 *   -t         看门狗，缺省 60000 ms（外部内存导入需建立驱动内部对象，留足时间）。
 * 输出：每步一行；每项判据一行 "TEST <名字> PASS|FAIL"；末行
 *   RESULT pass=<p> fail=<f> exit=<码> adapter="<D3D 适配器>" vk="<Vulkan 设备>" vkapi=<x.y.z> tiling=<linear|optimal|none>
 * 判据项：d3d11_shared（适配器、设备、共享纹理、NT 句柄）、vk_device（加载器、实例、设备、两个扩展）、
 *   vk_import（格式可用性、句柄属性、导入与绑定、行距）、d3d11_to_vk、vk_to_d3d11。
 * 退出码：0 全部判据通过；1 有 FAIL；5 看门狗；10 abort()；64 用法错；崩溃时末行打 exit=crash 并按异常码退出。
 *   某一步失败只打返回码与原因，后面的步骤照运行，末行照样出。
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX；链 dxgi.lib d3d11.lib；不链 vulkan-1.lib）。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
/* initguid.h 要在接口头之前：IID_IDXGIFactory1 / IID_IDXGIResource1 / IID_IDXGIKeyedMutex 在头里只有声明，
 * 由它变成本文件的定义（与 d3d11probe 同法，不额外链 dxguid.lib） */
#include <initguid.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#include "vkinterop_adapter.h"

#define VKINTEROP_VERSION "1.0 (gpu-win S13-9, 2026-10-25)"
#define IOP_W 256u /* 与 WSI 的最小交换链尺寸同量级；两个方向各用一次 */
#define IOP_H 256u
#define IOP_MAX_LIST 32u
#define LOCK_MS 5000u    /* IDXGIKeyedMutex 的等待上限 */
#define GPU_WAIT_MS 5000 /* 等 D3D11 的 EVENT 查询 */

enum {
   EXIT_PASS = 0,
   EXIT_FAIL = 1,
   EXIT_TIMEOUT = 5,
   EXIT_ABORT = 10,
   EXIT_USAGE = 64,
};

/* 外部内存句柄类型只用 D3D11 纹理（本项目的 Vulkan 驱动只接受这一种）；日志里照抄它的名字 */
#define IOP_HANDLE_TYPE VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT

static const char *volatile g_step = "startup";
static char g_adapter[256] = "?";
static char g_vkname[256] = "?";
static uint32_t g_vkapi;
static uint32_t g_timeout_ms = 60000;
/* -ext 各组的缺省看门狗：外部内存与同步两个矩阵各有多次子进程（每个子进程单独建设备，失败时各等到 15 s），
 * 一组的正常耗时可能超过 60 s；不给 -t 时 -ext 用这个值 */
#define VKI_EXT_TIMEOUT_MS 300000u
static int g_pass, g_fail;
static int g_partial; /* -ext 组：有子项无依据跳过的判定项，不计入 g_pass */
static int g_warp;
static int g_force_tiling; /* 0 = 自动（先 LINEAR 后 OPTIMAL），其它见 TIL_* */
static LARGE_INTEGER g_qpf, g_qpc0;

enum { TIL_LINEAR = 1, TIL_OPTIMAL = 2 };

/* ---- D3D11 侧 ---------------------------------------------------------------------------------------------- */
static IDXGIFactory1 *g_factory;
static IDXGIAdapter1 *g_adapt;
static ID3D11Device *g_d3d;
static ID3D11DeviceContext *g_ctx;
static ID3D11Texture2D *g_tex;
static IDXGIKeyedMutex *g_km;
static HANDLE g_nt;
static const char *g_tex_flags = "?";
static HRESULT g_lock_hr = S_OK; /* 最近一次 d3d11_lock 的结果：调用方要把失败归到取互斥，不是自己那一步 */

/* ---- Vulkan 侧 ---------------------------------------------------------------------------------------------- */
static HMODULE g_lib;
static PFN_vkGetInstanceProcAddr p_vkGetInstanceProcAddr;
static PFN_vkGetPhysicalDeviceProperties2KHR p_vkGetPhysicalDeviceProperties2KHR;
static PFN_vkGetPhysicalDeviceImageFormatProperties2KHR p_vkGetPhysicalDeviceImageFormatProperties2KHR;
#define GLOBAL_FUNCS(X) X(vkEnumerateInstanceExtensionProperties) X(vkCreateInstance)
#define INSTANCE_FUNCS(X)                                                                                              \
   X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)                                 \
   X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice)               \
   X(vkGetDeviceProcAddr) X(vkGetPhysicalDeviceMemoryProperties) X(vkDestroyImage)
#define DEVICE_FUNCS(X)                                                                                                \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueWaitIdle) X(vkCreateImage)                      \
   X(vkGetImageMemoryRequirements) X(vkGetImageSubresourceLayout) X(vkGetMemoryWin32HandlePropertiesKHR)               \
   X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory) X(vkCreateBuffer) X(vkDestroyBuffer)                       \
   X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory) X(vkUnmapMemory)                              \
   X(vkFlushMappedMemoryRanges) X(vkInvalidateMappedMemoryRanges) X(vkCreateCommandPool) X(vkDestroyCommandPool)       \
   X(vkAllocateCommandBuffers) X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(vkEndCommandBuffer)                   \
   X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer) X(vkCmdCopyBufferToImage) X(vkQueueSubmit)
#define DECLARE(f) static PFN_##f f;
GLOBAL_FUNCS(DECLARE)
INSTANCE_FUNCS(DECLARE)
DEVICE_FUNCS(DECLARE)
#undef DECLARE
static VkInstance g_inst;
static VkPhysicalDevice g_pd;
static VkDevice g_vk;
static VkQueue g_queue;
static uint32_t g_qfi;
static VkImage g_img;
static VkDeviceMemory g_imgmem;
static VkBuffer g_buf;
static VkDeviceMemory g_bufmem;
static void *g_bufmap;
static VkCommandPool g_pool;
static VkCommandBuffer g_cmd;
static int g_buf_coherent = 1;
static VkImageTiling g_tiling = VK_IMAGE_TILING_LINEAR; /* 本次尝试用的布局 */
static const char *g_tiling_name = "none";

/* ---- 崩溃 / abort / 看门狗 ---------------------------------------------------------------------------------- */
static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   fflush(stdout);
   fprintf(stderr,
           "\nCRASH: exception 0x%08lx during step '%s'\nRESULT pass=? fail=? exit=crash adapter=\"%s\" vk=\"%s\""
           " vkapi=%u.%u.%u tiling=%s\n",
           (unsigned long)ep->ExceptionRecord->ExceptionCode, g_step, g_adapter, g_vkname,
           VK_API_VERSION_MAJOR(g_vkapi), VK_API_VERSION_MINOR(g_vkapi), VK_API_VERSION_PATCH(g_vkapi),
           g_tiling_name);
   fflush(stderr);
   return EXCEPTION_EXECUTE_HANDLER;
}

static void
on_abort(int sig)
{
   (void)sig;
   fflush(stdout);
   fprintf(stderr, "\nABORT: abort() during step '%s' (Mesa assert / unreachable?)\n"
                   "RESULT pass=? fail=? exit=%d adapter=\"%s\" vk=\"%s\" vkapi=%u.%u.%u tiling=%s\n",
           g_step, EXIT_ABORT, g_adapter, g_vkname, VK_API_VERSION_MAJOR(g_vkapi), VK_API_VERSION_MINOR(g_vkapi),
           VK_API_VERSION_PATCH(g_vkapi), g_tiling_name);
   fflush(stderr);
   _exit(EXIT_ABORT);
}

static DWORD WINAPI
watchdog(LPVOID p)
{
   (void)p;
   Sleep(g_timeout_ms);
   fflush(stdout);
   /* 主线程可能卡在驱动里：不运行 DLL 卸载（vkswap / d3d11probe 同法） */
   fprintf(stderr, "\nTIMEOUT: no result after %u ms (stuck in step '%s'?)\n"
                   "RESULT pass=? fail=? exit=%d adapter=\"%s\" vk=\"%s\" vkapi=%u.%u.%u tiling=%s\n",
           g_timeout_ms, g_step, EXIT_TIMEOUT, g_adapter, g_vkname, VK_API_VERSION_MAJOR(g_vkapi),
           VK_API_VERSION_MINOR(g_vkapi), VK_API_VERSION_PATCH(g_vkapi), g_tiling_name);
   fflush(stderr);
   TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
   return 0;
}

/* ---- 计时、步骤、判据 --------------------------------------------------------------------------------------- */
static double
now_ms(void)
{
   LARGE_INTEGER c;
   QueryPerformanceCounter(&c);
   return (double)(c.QuadPart - g_qpc0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

static double g_step_t0;

static void
step_begin(const char *name)
{
   g_step = name;
   g_step_t0 = now_ms();
   printf("[%10.3f ms] %-44s", g_step_t0, name);
   fflush(stdout);
}

static void
step_ok(void)
{
   printf(" ok  %9.3f ms\n", now_ms() - g_step_t0);
   fflush(stdout);
}

static void
step_fail(const char *msg)
{
   printf(" FAILED\nERROR: %s (step '%s')\n", msg, g_step);
   fflush(stdout);
}

static void
count(int ok, const char *name)
{
   if (ok) {
      ++g_pass;
      printf("TEST %-14s PASS\n", name);
   } else {
      ++g_fail;
      printf("TEST %-14s FAIL\n", name);
   }
   fflush(stdout);
}

static void
result(int code, const char *tiling)
{
   printf("RESULT pass=%d fail=%d exit=%d adapter=\"%s\" vk=\"%s\" vkapi=%u.%u.%u tiling=%s\n", g_pass, g_fail, code,
          g_adapter, g_vkname, VK_API_VERSION_MAJOR(g_vkapi), VK_API_VERSION_MINOR(g_vkapi),
          VK_API_VERSION_PATCH(g_vkapi), tiling);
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
   R(VK_ERROR_TOO_MANY_OBJECTS) R(VK_ERROR_FORMAT_NOT_SUPPORTED) R(VK_ERROR_FRAGMENTED_POOL)
   R(VK_ERROR_OUT_OF_POOL_MEMORY) R(VK_ERROR_INVALID_EXTERNAL_HANDLE) R(VK_ERROR_UNKNOWN)
#undef R
   default: return "VK_RESULT_?";
   }
}

/* ---- 图样与比对 ---------------------------------------------------------------------------------------------- */
/* 图样按坐标算（存的是 B8G8R8A8 的内存序：p[0]=B、p[1]=G、p[2]=R、p[3]=A），两侧各自重算，不依赖另一张图。
 * seed 让两个方向用不同的像素，避免"读回的其实是上一次留下的内容"也算通过。 */
static void
pattern_fill(unsigned char *px, uint32_t w, uint32_t h, uint32_t seed)
{
   for (uint32_t y = 0; y < h; y++) {
      for (uint32_t x = 0; x < w; x++) {
         unsigned char *p = px + ((size_t)y * w + x) * 4;
         p[0] = (unsigned char)((x * 3u + y * 5u + seed * 11u) & 0xffu);
         p[1] = (unsigned char)((x * 7u + y * 2u + seed * 23u) & 0xffu);
         p[2] = (unsigned char)((x * 13u + y * 17u + seed * 41u) & 0xffu);
         p[3] = 0xff;
      }
   }
}

/* 逐像素比（每行 w*4 字节紧凑排）；不一致时打印首个坏像素与它的坐标，返回 0 */
static int
pattern_match(const unsigned char *got, const unsigned char *want, uint32_t w, uint32_t h, const char *what)
{
   for (uint32_t y = 0; y < h; y++) {
      for (uint32_t x = 0; x < w; x++) {
         const unsigned char *g = got + ((size_t)y * w + x) * 4;
         const unsigned char *v = want + ((size_t)y * w + x) * 4;
         if (memcmp(g, v, 4) != 0) {
            printf("\n    %s: first bad px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u\n", what, x, y, g[0], g[1], g[2],
                   g[3], v[0], v[1], v[2], v[3]);
            return 0;
         }
      }
   }
   return 1;
}

/* ---- D3D11 侧 ----------------------------------------------------------------------------------------------- */
static unsigned char *d3d11_snapshot(unsigned *w_out, unsigned *h_out);

/* 键控互斥：D3D11 的规矩是"取互斥 → 发命令 → Flush → 放互斥"，放互斥（ReleaseSync）自己会等到 GPU 做完；
 * 在持有互斥时轮询查询会一直等不到。键用 0：新建的互斥就是"空闲、键 0"，而 AcquireSync 等的是指定的那个键
 * （AcquireSync(1) 要一直等到有人 ReleaseSync(1)），所以两端都用 0。没有键控互斥（纹理建在
 * MISC_SHARED|MISC_SHARED_NTHANDLE 上）时就只 Flush。 */
static int
d3d11_lock(void)
{
   if (g_km == NULL) {
      return 1;
   }
   /* 超时与放弃都是"成功"编码的 HRESULT（0x102 / 0x80），要看 != S_OK，不能只看 FAILED */
   const HRESULT hr = g_km->lpVtbl->AcquireSync(g_km, 0, LOCK_MS);
   g_lock_hr = hr;
   if (hr != S_OK) {
      printf("\n    IDXGIKeyedMutex::AcquireSync(key 0) hr=0x%08lx (waited %u ms)\n", (unsigned long)hr, LOCK_MS);
      return 0;
   }
   return 1;
}

static void
d3d11_unlock(void)
{
   g_ctx->lpVtbl->Flush(g_ctx);
   if (g_km == NULL) {
      return;
   }
   const HRESULT hr = g_km->lpVtbl->ReleaseSync(g_km, 0);
   if (hr != S_OK) {
      printf("\n    IDXGIKeyedMutex::ReleaseSync(key 0) hr=0x%08lx\n", (unsigned long)hr);
   }
}

/* 等 GPU 把图样写完再交句柄：EVENT 查询（End → Flush → 轮询 GetData，≤5 s）；查询建不出 / 出错 / 超时就退回
 * staging 读回（Map 会阻塞到拷贝完，只当同步用，不比对）。打开方看不到创建方的读写点，交句柄前必须等完。 */
static int
d3d11_wait_gpu(void)
{
   D3D11_QUERY_DESC qd;
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_EVENT;
   ID3D11Query *q = NULL;
   if (SUCCEEDED(g_d3d->lpVtbl->CreateQuery(g_d3d, &qd, &q)) && q != NULL) {
      g_ctx->lpVtbl->End(g_ctx, (ID3D11Asynchronous *)q);
      g_ctx->lpVtbl->Flush(g_ctx);
      const double t0 = now_ms();
      for (;;) {
         BOOL done = FALSE; /* pData 给 NULL 有的驱动一直回 S_FALSE，按 d3d11probe 的写法给一块数据 */
         const HRESULT d = g_ctx->lpVtbl->GetData(g_ctx, (ID3D11Asynchronous *)q, &done, sizeof(done), 0);
         if (d == S_OK) {
            q->lpVtbl->Release(q);
            return 1;
         }
         if (d != S_FALSE || now_ms() - t0 > (double)GPU_WAIT_MS) {
            printf("\n    GetData(EVENT) hr=0x%08lx after %.0f ms; falling back to a staging readback\n",
                   (unsigned long)d, now_ms() - t0);
            break;
         }
         Sleep(2);
      }
      q->lpVtbl->Release(q);
   }
   unsigned w = 0, h = 0;
   unsigned char *img = d3d11_snapshot(&w, &h);
   const int ok = img != NULL;
   free(img);
   return ok;
}

/* 纹理 → staging（CopyResource）→ Map(READ)：整张拷进紧凑缓冲（4 B/像素，通道序原样）；失败回 NULL */
static unsigned char *
d3d11_snapshot(unsigned *w_out, unsigned *h_out)
{
   D3D11_TEXTURE2D_DESC td;
   g_tex->lpVtbl->GetDesc(g_tex, &td);
   *w_out = td.Width;
   *h_out = td.Height;
   D3D11_TEXTURE2D_DESC sd = td;
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   sd.MiscFlags = 0;
   ID3D11Texture2D *stg = NULL;
   unsigned char *img = NULL;
   const char *what = "CreateTexture2D (staging)";
   HRESULT hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &sd, NULL, &stg);
   if (SUCCEEDED(hr) && stg != NULL) {
      D3D11_MAPPED_SUBRESOURCE m;
      memset(&m, 0, sizeof(m));
      if (d3d11_lock()) {
         g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)stg, (ID3D11Resource *)g_tex);
         d3d11_unlock(); /* Flush + ReleaseSync（有键控互斥时等到拷贝做完） */
         what = "Map (staging, READ)";
         hr = g_ctx->lpVtbl->Map(g_ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
         if (SUCCEEDED(hr) && m.pData != NULL) {
            img = malloc((size_t)td.Width * td.Height * 4);
            if (img != NULL) {
               for (unsigned y = 0; y < td.Height; y++) {
                  memcpy(img + (size_t)y * td.Width * 4, (unsigned char *)m.pData + (size_t)y * m.RowPitch,
                         (size_t)td.Width * 4);
               }
            }
            g_ctx->lpVtbl->Unmap(g_ctx, (ID3D11Resource *)stg, 0);
         }
      } else {
         /* 失败的是取键控互斥（超时 0x102 / 放弃 0x80），不是建 staging 纹理：日志归到真实原因 */
         what = "IDXGIKeyedMutex::AcquireSync (key 0)";
         hr = g_lock_hr;
      }
      stg->lpVtbl->Release(stg);
   }
   if (img == NULL) {
      printf("\n    d3d11 readback: %s failed, hr=0x%08lx\n", what, (unsigned long)hr);
   }
   return img;
}

/* 把图样写进共享纹理并等 GPU 做完。每次尝试（布局不同）之前都要重写一次：Vulkan 那侧写过之后，显存里的
 * 内容已经是图样 B/坐标图样了。 */
static int
d3d11_write_pattern(uint32_t seed)
{
   unsigned char *want = malloc((size_t)IOP_W * IOP_H * 4);
   if (want == NULL) {
      return 0;
   }
   pattern_fill(want, IOP_W, IOP_H, seed);
   step_begin("write D3D11 pattern (UpdateSubresource)");
   const int locked = d3d11_lock();
   if (locked) {
      g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)g_tex, 0, NULL, want, IOP_W * 4, 0);
      d3d11_unlock(); /* Flush + ReleaseSync（有键控互斥时等到上传做完） */
   }
   free(want);
   if (!locked) {
      step_fail("IDXGIKeyedMutex::AcquireSync failed");
      return 0;
   }
   if (!d3d11_wait_gpu()) {
      step_fail("waiting for the GPU after UpdateSubresource failed");
      return 0;
   }
   step_ok();
   return 1;
}

/* 建 D3D11 设备、共享纹理与 NT 句柄。返回 1 = 判据 d3d11_shared 通过 */
static int
d3d11_setup(void)
{
   HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&g_factory);
   if (FAILED(hr) || g_factory == NULL) {
      step_begin("CreateDXGIFactory1");
      step_fail("CreateDXGIFactory1 failed");
      printf("    hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   step_begin("select adapter");
   printf("\n");
   LUID picked_luid;
   (void)vki_pick_adapter(g_factory, g_warp, "    ", &g_adapt, &picked_luid, g_adapter, sizeof(g_adapter));
   if (g_adapt == NULL) {
      step_fail(g_warp ? "-warp: no software adapter (Microsoft Basic Render Driver)" : "no hardware adapter");
      return 0;
   }
   printf("    picked \"%s\"\n", g_adapter);
   step_ok();

   step_begin("D3D11CreateDevice");
   const D3D_FEATURE_LEVEL fls[] = {
      D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
   D3D_FEATURE_LEVEL got = 0;
   for (int i = 0; i < 4 && g_d3d == NULL; i++) {
      hr = D3D11CreateDevice((IDXGIAdapter *)g_adapt, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[i], 1, D3D11_SDK_VERSION,
                             &g_d3d, &got, &g_ctx);
      if (FAILED(hr)) {
         g_d3d = NULL;
         g_ctx = NULL;
      }
   }
   if (g_d3d == NULL) {
      step_fail("D3D11CreateDevice failed");
      printf("    hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   printf("    feature level 0x%x\n", (unsigned)got);
   step_ok();

   step_begin("shared texture + NT handle");
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = IOP_W;
   td.Height = IOP_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; /* 与 WSI 建的纹理同口径 */
   /* 先按 WSI 会用的组合（NTHANDLE|KEYEDMUTEX）；建不出时退到 d3d11probe -share 里验过的
    * MISC_SHARED|MISC_SHARED_NTHANDLE，并写明原因 */
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
   hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &g_tex);
   if (FAILED(hr) || g_tex == NULL) {
      printf("\n    MISC_SHARED_NTHANDLE|MISC_SHARED_KEYEDMUTEX failed hr=0x%08lx; falling back to\n"
             "    MISC_SHARED|MISC_SHARED_NTHANDLE\n", (unsigned long)hr);
      td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
      hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &g_tex);
      g_tex_flags = "SHARED|SHARED_NTHANDLE";
   } else {
      g_tex_flags = "SHARED_NTHANDLE|SHARED_KEYEDMUTEX";
   }
   if (FAILED(hr) || g_tex == NULL) {
      step_fail("CreateTexture2D (shared B8G8R8A8) failed");
      printf("    hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   if (td.MiscFlags & D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX) {
      hr = g_tex->lpVtbl->QueryInterface(g_tex, &IID_IDXGIKeyedMutex, (void **)&g_km);
      if (FAILED(hr) || g_km == NULL) {
         printf("\n    IDXGIKeyedMutex unavailable (hr=0x%08lx); continuing without it", (unsigned long)hr);
         g_km = NULL;
      }
   }
   IDXGIResource1 *res1 = NULL;
   hr = g_tex->lpVtbl->QueryInterface(g_tex, &IID_IDXGIResource1, (void **)&res1);
   if (SUCCEEDED(hr) && res1 != NULL) {
      hr = res1->lpVtbl->CreateSharedHandle(res1, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL,
                                           &g_nt);
      res1->lpVtbl->Release(res1);
   }
   if (FAILED(hr) || g_nt == NULL) {
      step_fail("IDXGIResource1::CreateSharedHandle failed");
      printf("    hr=0x%08lx handle=%p\n", (unsigned long)hr, g_nt);
      return 0;
   }
   printf("\n    %ux%u B8G8R8A8_UNORM misc=%s NT handle 0x%llx\n", IOP_W, IOP_H, g_tex_flags,
          (unsigned long long)(uintptr_t)g_nt);
   step_ok();
   return 1;
}

/* ---- Vulkan 侧 ------------------------------------------------------------------------------------------------ */
static int
has_ext(const VkExtensionProperties *e, uint32_t n, const char *name)
{
   for (uint32_t i = 0; i < n; i++) {
      if (strcmp(e[i].extensionName, name) == 0) {
         return 1;
      }
   }
   return 0;
}

/* 建加载器、实例、设备，取入口。返回 1 = 判据 vk_device 通过 */
static int
vk_setup(void)
{
   step_begin("LoadLibraryW(vulkan-1.dll)");
   g_lib = LoadLibraryW(L"vulkan-1.dll");
   if (g_lib == NULL) {
      step_fail("vulkan-1.dll not loadable");
      printf("    GetLastError=%lu\n", (unsigned long)GetLastError());
      return 0;
   }
   p_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(g_lib, "vkGetInstanceProcAddr");
   const char *missing = p_vkGetInstanceProcAddr == NULL ? "vkGetInstanceProcAddr" : NULL;
#define LOAD_G(f)                                                                                                      \
   if (missing == NULL && (f = (PFN_##f)p_vkGetInstanceProcAddr(NULL, #f)) == NULL)                                      \
      missing = #f;
   GLOBAL_FUNCS(LOAD_G)
   if (missing != NULL) {
      step_fail("vulkan-1.dll lacks an entry point");
      printf("    missing %s\n", missing);
      return 0;
   }
   step_ok();

   step_begin("vkEnumerateInstanceExtensionProperties");
   uint32_t n = 0;
   VkExtensionProperties ie[256];
   VkResult r = vkEnumerateInstanceExtensionProperties(NULL, &n, NULL);
   if (r == VK_SUCCESS) {
      n = n < 256 ? n : 256;
      r = vkEnumerateInstanceExtensionProperties(NULL, &n, ie);
   }
   if (r != VK_SUCCESS) {
      step_fail("vkEnumerateInstanceExtensionProperties failed");
      printf("    result=%s\n", vk_result_str(r));
      return 0;
   }
   const char *iexts[2];
   uint32_t niexts = 0;
   if (has_ext(ie, n, VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME)) {
      iexts[niexts++] = VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME;
   }
   if (has_ext(ie, n, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME)) {
      iexts[niexts++] = VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
   }
   printf("\n    %u instance extensions; %s %s\n", n, VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME,
          niexts >= 1 ? "yes" : "NO");
   if (niexts < 2) {
      /* 1.1 的设备把它当核心；缺了只是查不到格式支持，后面的导入照样试 */
      printf("    note: %s missing; the external image format query is skipped\n",
             VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
   }
   step_ok();

   step_begin("vkCreateInstance");
   const VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "vkinterop",
      .apiVersion = VK_API_VERSION_1_0, /* 1.0 起头：板上的驱动可能只报 1.0 */
   };
   const VkInstanceCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
      .enabledExtensionCount = niexts,
      .ppEnabledExtensionNames = iexts,
   };
   r = vkCreateInstance(&ici, NULL, &g_inst);
   if (r != VK_SUCCESS) {
      step_fail("vkCreateInstance failed");
      printf("    result=%s\n", vk_result_str(r));
      return 0;
   }
#define LOAD_I(f)                                                                                                      \
   if (missing == NULL && (f = (PFN_##f)p_vkGetInstanceProcAddr(g_inst, #f)) == NULL)                                   \
      missing = #f;
   INSTANCE_FUNCS(LOAD_I)
   if (missing != NULL) {
      step_fail("instance entry point missing");
      printf("    missing %s\n", missing);
      return 0;
   }
   /* 这两个是可选的：缺了只影响格式可用性查询与按 LUID 选设备 */
   p_vkGetPhysicalDeviceProperties2KHR =
      (PFN_vkGetPhysicalDeviceProperties2KHR)p_vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceProperties2KHR");
   p_vkGetPhysicalDeviceImageFormatProperties2KHR = (PFN_vkGetPhysicalDeviceImageFormatProperties2KHR)
      p_vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceImageFormatProperties2KHR");
   step_ok();

   step_begin("vkEnumeratePhysicalDevices");
   VkPhysicalDevice pds[IOP_MAX_LIST];
   uint32_t npd = IOP_MAX_LIST;
   r = vkEnumeratePhysicalDevices(g_inst, &npd, pds);
   if (r == VK_ERROR_INITIALIZATION_FAILED) { /* loader 1.3+ 在 0 个设备时这样报 */
      npd = 0;
   } else if (r != VK_SUCCESS) {
      step_fail("vkEnumeratePhysicalDevices failed");
      printf("    result=%s\n", vk_result_str(r));
      return 0;
   }
   if (npd == 0) {
      step_fail("no physical device");
      return 0;
   }
   /* 按 D3D 适配器的 LUID 选设备：做法 B 要求两个驱动看同一块卡。匹配不到时退到第 0 个设备并打 NOTE，
    * 让日志说清楚这一路不是同一块卡上的互操作。 */
   DXGI_ADAPTER_DESC1 ad;
   memset(&ad, 0, sizeof(ad));
   g_adapt->lpVtbl->GetDesc1(g_adapt, &ad);
   const LUID aluid = ad.AdapterLuid;
   uint32_t pick = UINT32_MAX;
   for (uint32_t i = 0; i < npd; i++) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pds[i], &p);
      printf("\n    [%u] %s (api %u.%u.%u, vendor 0x%04x device 0x%04x)\n", i, p.deviceName,
             VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion),
             p.vendorID, p.deviceID);
      int luid_ok = 0;
      if (p_vkGetPhysicalDeviceProperties2KHR != NULL) {
         VkPhysicalDeviceIDProperties idp = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
         VkPhysicalDeviceProperties2KHR p2 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2_KHR, .pNext = &idp};
         p_vkGetPhysicalDeviceProperties2KHR(pds[i], &p2);
         if (idp.deviceLUIDValid) {
            printf("    luid 0x%08lx:%08lx\n", (unsigned long)*(const uint32_t *)(const void *)(idp.deviceLUID + 4),
                   (unsigned long)*(const uint32_t *)(const void *)idp.deviceLUID);
            luid_ok = memcmp(idp.deviceLUID, &aluid, sizeof(LUID)) == 0;
         }
      }
      if (pick == UINT32_MAX && luid_ok) {
         pick = i;
         snprintf(g_vkname, sizeof(g_vkname), "%s", p.deviceName);
         g_vkapi = p.apiVersion;
      }
   }
   if (pick == UINT32_MAX) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pds[0], &p);
      pick = 0;
      snprintf(g_vkname, sizeof(g_vkname), "%s", p.deviceName);
      g_vkapi = p.apiVersion;
      printf("    NOTE: no Vulkan device matches the D3D adapter LUID; using [0] (interop on the same GPU is NOT"
             " proven by this run)\n");
   }
   g_pd = pds[pick];
   printf("    picked [%u] %s\n", pick, g_vkname);
   step_ok();

   step_begin("vkCreateDevice");
   uint32_t ndext = 0;
   vkEnumerateDeviceExtensionProperties(g_pd, NULL, &ndext, NULL);
   /* NVIDIA 这类驱动报的扩展超过 512 条时第二趟回 VK_INCOMPLETE，结果照样可用（只少几条） */
   VkExtensionProperties dext[512];
   ndext = ndext < 512 ? ndext : 512;
   const VkResult de = vkEnumerateDeviceExtensionProperties(g_pd, NULL, &ndext, dext);
   if (de != VK_SUCCESS && de != VK_INCOMPLETE) {
      ndext = 0;
   }
   const int has_extmem = has_ext(dext, ndext, VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME);
   const int has_win32 = has_ext(dext, ndext, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
   printf("\n    %u device extensions; %s %s, %s %s\n", ndext, VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
          has_extmem ? "yes" : "NO", VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME, has_win32 ? "yes" : "NO");
   if (!has_extmem || !has_win32) {
      step_fail("the device lacks VK_KHR_external_memory / VK_KHR_external_memory_win32");
      printf("    this driver cannot import a D3D11 shared texture (S13-8 adds it to the project's driver)\n");
      return 0;
   }
   VkQueueFamilyProperties qfp[IOP_MAX_LIST];
   uint32_t nqf = IOP_MAX_LIST;
   vkGetPhysicalDeviceQueueFamilyProperties(g_pd, &nqf, qfp);
   g_qfi = UINT32_MAX;
   for (uint32_t i = 0; i < nqf; i++) {
      printf("    family[%u] flags 0x%x count %u\n", i, qfp[i].queueFlags, qfp[i].queueCount);
      if (g_qfi == UINT32_MAX && (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
         g_qfi = i;
      }
   }
   if (g_qfi == UINT32_MAX) {
      for (uint32_t i = 0; i < nqf; i++) {
         if (qfp[i].queueCount > 0) {
            g_qfi = i;
         }
      }
   }
   if (g_qfi == UINT32_MAX) {
      step_fail("no queue family");
      return 0;
   }
   const char *dexts[2] = {VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME};
   const float prio = 1.0f;
   const VkDeviceQueueCreateInfo qci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = g_qfi,
      .queueCount = 1,
      .pQueuePriorities = &prio,
   };
   const VkDeviceCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .queueCreateInfoCount = 1,
      .pQueueCreateInfos = &qci,
      .enabledExtensionCount = 2,
      .ppEnabledExtensionNames = dexts,
   };
   r = vkCreateDevice(g_pd, &dci, NULL, &g_vk);
   if (r != VK_SUCCESS) {
      step_fail("vkCreateDevice failed");
      printf("    result=%s\n", vk_result_str(r));
      return 0;
   }
   missing = NULL;
#define LOAD_D(f)                                                                                                      \
   if (missing == NULL && (f = (PFN_##f)vkGetDeviceProcAddr(g_vk, #f)) == NULL)                                         \
      missing = #f;
   DEVICE_FUNCS(LOAD_D)
   if (missing != NULL) {
      step_fail("device entry point missing");
      printf("    missing %s\n", missing);
      return 0;
   }
   vkGetDeviceQueue(g_vk, g_qfi, 0, &g_queue);
   printf("    queue family %u\n", g_qfi);
   step_ok();
   return 1;
}

/* 选一个满足 bits 的内存类型：优先带 prefer 那些属性的（导入的纹理通常在显存里） */
static uint32_t
pick_memory_type(uint32_t bits, VkMemoryPropertyFlags prefer)
{
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g_pd, &mp);
   uint32_t fallback = UINT32_MAX;
   for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
      if ((bits & (1u << i)) == 0) {
         continue;
      }
      if ((mp.memoryTypes[i].propertyFlags & prefer) == prefer) {
         return i;
      }
      if (fallback == UINT32_MAX) {
         fallback = i;
      }
   }
   return fallback;
}

/* 录一条命令缓冲、提交、等它做完 */
static VkResult
cmd_begin(void)
{
   VkResult r = vkResetCommandBuffer(g_cmd, 0);
   if (r != VK_SUCCESS) {
      return r;
   }
   const VkCommandBufferBeginInfo bi = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   return vkBeginCommandBuffer(g_cmd, &bi);
}

static VkResult
cmd_end_submit_wait(void)
{
   VkResult r = vkEndCommandBuffer(g_cmd);
   if (r != VK_SUCCESS) {
      return r;
   }
   const VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1,
      .pCommandBuffers = &g_cmd,
   };
   r = vkQueueSubmit(g_queue, 1, &si, VK_NULL_HANDLE);
   if (r != VK_SUCCESS) {
      return r;
   }
   return vkQueueWaitIdle(g_queue);
}

/* 放掉一次尝试建的东西（图像、导入的内存、中转缓冲、命令池）。Vulkan 内存只释放自己的对象，D3D 侧的分配
 * 由 D3D11 管。 */
static void
vk_drop_image(void)
{
   if (g_vk == VK_NULL_HANDLE) {
      return;
   }
   vkDeviceWaitIdle(g_vk);
   if (g_bufmap != NULL) {
      vkUnmapMemory(g_vk, g_bufmem);
      g_bufmap = NULL;
   }
   if (g_buf != VK_NULL_HANDLE) {
      vkDestroyBuffer(g_vk, g_buf, NULL);
      g_buf = VK_NULL_HANDLE;
   }
   if (g_bufmem != VK_NULL_HANDLE) {
      vkFreeMemory(g_vk, g_bufmem, NULL);
      g_bufmem = VK_NULL_HANDLE;
   }
   if (g_pool != VK_NULL_HANDLE) {
      vkDestroyCommandPool(g_vk, g_pool, NULL);
      g_pool = VK_NULL_HANDLE;
      g_cmd = VK_NULL_HANDLE;
   }
   if (g_img != VK_NULL_HANDLE) {
      vkDestroyImage(g_vk, g_img, NULL);
      g_img = VK_NULL_HANDLE;
   }
   if (g_imgmem != VK_NULL_HANDLE) {
      vkFreeMemory(g_vk, g_imgmem, NULL);
      g_imgmem = VK_NULL_HANDLE;
   }
}

/* 导共享纹理成图像、导入内存并绑定，再建中转缓冲与命令池。返回 1 = 判据 vk_import 通过 */
static int
vk_import(VkImageTiling tiling)
{
   VkResult r;
   g_tiling = tiling;
   g_tiling_name = tiling == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal";

   step_begin("vkGetPhysicalDeviceImageFormatProperties2KHR");
   if (p_vkGetPhysicalDeviceImageFormatProperties2KHR == NULL) {
      printf(" SKIPPED (needs %s)\n", VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
   } else {
      VkPhysicalDeviceExternalImageFormatInfo eifi = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
         .handleType = IOP_HANDLE_TYPE,
      };
      VkPhysicalDeviceImageFormatInfo2 ifi = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
         .pNext = &eifi,
         .format = VK_FORMAT_B8G8R8A8_UNORM,
         .type = VK_IMAGE_TYPE_2D,
         .tiling = tiling,
         .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      };
      VkExternalImageFormatProperties extp = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
      VkImageFormatProperties2 ifp = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &extp};
      r = p_vkGetPhysicalDeviceImageFormatProperties2KHR(g_pd, &ifi, &ifp);
      if (r == VK_SUCCESS) {
         printf("\n    B8G8R8A8_UNORM %s + D3D11_TEXTURE_BIT: features=0x%x handleTypes=0x%x maxExtent=%ux%u\n",
                g_tiling_name, extp.externalMemoryProperties.externalMemoryFeatures,
                extp.externalMemoryProperties.compatibleHandleTypes, ifp.imageFormatProperties.maxExtent.width,
                ifp.imageFormatProperties.maxExtent.height);
      } else {
         /* 这个格式 / 布局不能用这种句柄导入。照实打返回码，后面照样试一次导入（有的驱动查询不全） */
         printf("\n    %s: result=%s (the import below is attempted anyway)\n", g_tiling_name, vk_result_str(r));
      }
      step_ok();
   }

   step_begin("vkGetMemoryWin32HandlePropertiesKHR");
   VkMemoryWin32HandlePropertiesKHR hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
   r = vkGetMemoryWin32HandlePropertiesKHR(g_vk, IOP_HANDLE_TYPE, g_nt, &hp);
   if (r != VK_SUCCESS) {
      step_fail("vkGetMemoryWin32HandlePropertiesKHR rejected the NT handle");
      printf("    result=%s handleType=D3D11_TEXTURE_BIT handle=0x%llx\n", vk_result_str(r),
             (unsigned long long)(uintptr_t)g_nt);
      return 0;
   }
   printf("\n    memoryTypeBits=0x%x\n", hp.memoryTypeBits);
   step_ok();

   step_begin("vkCreateImage (external memory)");
   VkExternalMemoryImageCreateInfo emi = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .handleTypes = IOP_HANDLE_TYPE,
   };
   VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = &emi,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = VK_FORMAT_B8G8R8A8_UNORM,
      .extent = {IOP_W, IOP_H, 1},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = tiling,
      .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      /* 线性图像可以用 PREINITIALIZED 表示"内容已经由外部写好"；驱动自选布局只能用 UNDEFINED。
       * optimal 下方向一因此依赖驱动保留导入纹理的原内容。规范允许丢弃 UNDEFINED 的旧内容，不保证保留；
       * 电脑上的 NVIDIA 驱动保留，本项目的驱动未验证。 */
      .initialLayout = tiling == VK_IMAGE_TILING_LINEAR ? VK_IMAGE_LAYOUT_PREINITIALIZED : VK_IMAGE_LAYOUT_UNDEFINED,
   };
   r = vkCreateImage(g_vk, &ici, NULL, &g_img);
   if (r != VK_SUCCESS) {
      step_fail("vkCreateImage with D3D11_TEXTURE_BIT failed");
      printf("    result=%s format=B8G8R8A8_UNORM tiling=%s\n", vk_result_str(r), g_tiling_name);
      return 0;
   }
   printf("\n    tiling=%s\n", g_tiling_name);
   step_ok();

   step_begin("import memory + bind");
   VkMemoryRequirements mreq;
   memset(&mreq, 0, sizeof(mreq));
   vkGetImageMemoryRequirements(g_vk, g_img, &mreq);
   const uint32_t bits = mreq.memoryTypeBits & hp.memoryTypeBits;
   const uint32_t idx = pick_memory_type(bits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   printf("\n    requirements size=%llu memoryTypeBits=0x%x; import bits=0x%x\n", (unsigned long long)mreq.size,
          mreq.memoryTypeBits, bits);
   if (idx == UINT32_MAX) {
      step_fail("no memory type is usable for both the image and the imported handle");
      printf("    image memoryTypeBits=0x%x handle memoryTypeBits=0x%x\n", mreq.memoryTypeBits, hp.memoryTypeBits);
      return 0;
   }
   VkMemoryDedicatedAllocateInfo ded = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .image = g_img,
   };
   VkImportMemoryWin32HandleInfoKHR imp = {
      .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
      .pNext = &ded,
      .handleType = IOP_HANDLE_TYPE,
      .handle = g_nt,
   };
   VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &imp,
      .allocationSize = mreq.size,
      .memoryTypeIndex = idx,
   };
   r = vkAllocateMemory(g_vk, &ai, NULL, &g_imgmem);
   if (r != VK_SUCCESS) {
      step_fail("vkAllocateMemory (imported, dedicated) failed");
      printf("    result=%s memoryTypeIndex=%u size=%llu\n", vk_result_str(r), idx, (unsigned long long)mreq.size);
      return 0;
   }
   r = vkBindImageMemory(g_vk, g_img, g_imgmem, 0);
   if (r != VK_SUCCESS) {
      step_fail("vkBindImageMemory failed");
      printf("    result=%s\n", vk_result_str(r));
      return 0;
   }
   printf("    memoryTypeIndex=%u\n", idx);
   step_ok();

   if (tiling == VK_IMAGE_TILING_LINEAR) {
      step_begin("vkGetImageSubresourceLayout (row pitch)");
      VkImageSubresource sub = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .arrayLayer = 0};
      VkSubresourceLayout lay;
      memset(&lay, 0, sizeof(lay));
      vkGetImageSubresourceLayout(g_vk, g_img, &sub, &lay);
      printf("\n    offset=%llu rowPitch=%llu size=%llu (width*4=%u)\n", (unsigned long long)lay.offset,
             (unsigned long long)lay.rowPitch, (unsigned long long)lay.size, IOP_W * 4);
      if (lay.rowPitch < IOP_W * 4) {
         step_fail("the imported row pitch cannot hold one row of pixels");
         printf("    rowPitch=%llu width*4=%u: the D3D texture is not row-major in memory\n",
                (unsigned long long)lay.rowPitch, IOP_W * 4);
         return 0;
      }
      step_ok();
   } else {
      /* 驱动自选布局：行距没有意义（vkGetImageSubresourceLayout 对它的返回值不作规定），不查 */
      printf("\n    note: tiling=optimal, the row pitch query does not apply\n");
   }

   step_begin("host buffer + command pool");
   VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = (VkDeviceSize)IOP_W * IOP_H * 4,
      .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   uint32_t bidx = UINT32_MAX;
   r = vkCreateBuffer(g_vk, &bci, NULL, &g_buf);
   if (r == VK_SUCCESS) {
      VkMemoryRequirements breq;
      memset(&breq, 0, sizeof(breq));
      vkGetBufferMemoryRequirements(g_vk, g_buf, &breq);
      bidx = pick_memory_type(breq.memoryTypeBits,
                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      VkMemoryAllocateInfo bai = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
         .allocationSize = breq.size,
         .memoryTypeIndex = bidx,
      };
      if (bidx != UINT32_MAX) {
         r = vkAllocateMemory(g_vk, &bai, NULL, &g_bufmem);
      }
      if (r == VK_SUCCESS) {
         r = vkBindBufferMemory(g_vk, g_buf, g_bufmem, 0);
      }
      if (r == VK_SUCCESS) {
         r = vkMapMemory(g_vk, g_bufmem, 0, VK_WHOLE_SIZE, 0, &g_bufmap);
      }
      if (r == VK_SUCCESS) {
         VkPhysicalDeviceMemoryProperties mp;
         vkGetPhysicalDeviceMemoryProperties(g_pd, &mp);
         g_buf_coherent = (mp.memoryTypes[bidx].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
      }
   }
   if (r != VK_SUCCESS) {
      step_fail("creating the host-visible staging buffer failed");
      printf("    result=%s\n", vk_result_str(r));
      return 0;
   }
   const VkCommandPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
      .queueFamilyIndex = g_qfi,
   };
   r = vkCreateCommandPool(g_vk, &pci, NULL, &g_pool);
   if (r == VK_SUCCESS) {
      const VkCommandBufferAllocateInfo cbi = {
         .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
         .commandPool = g_pool,
         .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
         .commandBufferCount = 1,
      };
      r = vkAllocateCommandBuffers(g_vk, &cbi, &g_cmd);
   }
   if (r != VK_SUCCESS) {
      step_fail("creating the command pool / buffer failed");
      printf("    result=%s\n", vk_result_str(r));
      return 0;
   }
   printf("    %ux%u staging buffer, coherent=%d\n", IOP_W, IOP_H, g_buf_coherent);
   step_ok();
   return 1;
}

/* 图像 → 缓冲，与给的图样逐像素比。图像是 D3D11 纹理句柄导入的，内容归 D3D11：
 * 拷贝之前以 GENERAL 从 VK_QUEUE_FAMILY_EXTERNAL 取得所有权，拷完以 GENERAL 释放回
 * VK_QUEUE_FAMILY_EXTERNAL。与外部队列族之间的转移布局只能是 GENERAL（取得另允许
 * UNDEFINED，但 UNDEFINED 允许驱动丢弃内容），PREINITIALIZED 不能用
 * [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:7764-7778]。
 * 返回 1 = 内容与图样一致。 */
static int
vk_read_image(const unsigned char *want, const char *what)
{
   const VkImageMemoryBarrier acquire = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = 0, /* 取得一侧的 srcAccessMask 不起作用 */
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL, /* 线性图像只许 GENERAL / PREINITIALIZED */
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
      .dstQueueFamilyIndex = g_qfi,
      .image = g_img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
   };
   const VkBufferImageCopy reg = {
      .bufferOffset = 0,
      .bufferRowLength = 0,
      .bufferImageHeight = 0,
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageOffset = {0, 0, 0},
      .imageExtent = {IOP_W, IOP_H, 1},
   };
   const VkImageMemoryBarrier release = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
      .dstAccessMask = 0, /* 释放一侧的 dstAccessMask 不起作用 */
      .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = g_qfi,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
      .image = g_img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
   };
   const VkBufferMemoryBarrier to_host = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .buffer = g_buf,
      .offset = 0,
      .size = VK_WHOLE_SIZE,
   };
   VkResult r = cmd_begin();
   if (r == VK_SUCCESS) {
      vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                           NULL, 1, &acquire);
      vkCmdCopyImageToBuffer(g_cmd, g_img, VK_IMAGE_LAYOUT_GENERAL, g_buf, 1, &reg);
      vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 1,
                           &to_host, 1, &release);
      r = cmd_end_submit_wait();
   }
   if (r != VK_SUCCESS) {
      printf("\n    image to buffer copy failed: result=%s\n", vk_result_str(r));
      return 0;
   }
   if (!g_buf_coherent) {
      const VkMappedMemoryRange mr = {
         .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = g_bufmem, .offset = 0, .size = VK_WHOLE_SIZE};
      vkInvalidateMappedMemoryRanges(g_vk, 1, &mr);
   }
   return pattern_match((const unsigned char *)g_bufmap, want, IOP_W, IOP_H, what);
}

/* 缓冲里的图样 → 图像。所有权的取得与释放同 vk_read_image：拷贝之前以 GENERAL 从
 * VK_QUEUE_FAMILY_EXTERNAL 取得（图像整幅被覆盖，内容不需保留，取得仍按 GENERAL
 * 写，与读的一侧同一写法），拷完以 GENERAL 释放给 VK_QUEUE_FAMILY_EXTERNAL，D3D11
 * 再按 GPU 拷贝读这份内容。 */
static int
vk_write_image(const unsigned char *want)
{
   memcpy(g_bufmap, want, (size_t)IOP_W * IOP_H * 4);
   const VkBufferMemoryBarrier from_host = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_HOST_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .buffer = g_buf,
      .offset = 0,
      .size = VK_WHOLE_SIZE,
   };
   const VkImageMemoryBarrier acquire = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = 0,
      .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
      .dstQueueFamilyIndex = g_qfi,
      .image = g_img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
   };
   const VkBufferImageCopy reg = {
      .bufferOffset = 0,
      .bufferRowLength = 0,
      .bufferImageHeight = 0,
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageOffset = {0, 0, 0},
      .imageExtent = {IOP_W, IOP_H, 1},
   };
   const VkImageMemoryBarrier release = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = 0,
      .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = g_qfi,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
      .image = g_img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
   };
   VkResult r = cmd_begin();
   if (r == VK_SUCCESS) {
      if (!g_buf_coherent) {
         const VkMappedMemoryRange mr = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = g_bufmem, .offset = 0, .size = VK_WHOLE_SIZE};
         vkFlushMappedMemoryRanges(g_vk, 1, &mr);
      }
      vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 1, &from_host, 1, &acquire);
      vkCmdCopyBufferToImage(g_cmd, g_buf, g_img, VK_IMAGE_LAYOUT_GENERAL, 1, &reg);
      vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0,
                           NULL, 1, &release);
      r = cmd_end_submit_wait();
   }
   if (r != VK_SUCCESS) {
      printf("\n    buffer to image copy failed: result=%s\n", vk_result_str(r));
      return 0;
   }
   return 1;
}

/* 方向一：D3D11 写的图样 A 用 Vulkan 读回来。返回 1 = 内容一致 */
static int
d3d11_to_vk(void)
{
   unsigned char *want = malloc((size_t)IOP_W * IOP_H * 4);
   if (want == NULL) {
      step_begin("d3d11 -> vk");
      step_fail("out of memory for the pattern");
      return 0;
   }
   pattern_fill(want, IOP_W, IOP_H, 1);

   step_begin("d3d11 -> vk: image to buffer + compare");
   const int ok = vk_read_image(want, "d3d11_to_vk");
   free(want);
   if (ok) {
      printf("\n    %ux%u pixels match pattern A (tiling=%s)\n", IOP_W, IOP_H, g_tiling_name);
      step_ok();
   } else {
      step_fail("the Vulkan readback differs from the D3D11 pattern");
   }
   return ok;
}

/* 方向二：Vulkan 写的图样 B 用 D3D11 读回来。返回 1 = 内容一致 */
static int
vk_to_d3d11(void)
{
   unsigned char *want = malloc((size_t)IOP_W * IOP_H * 4);
   if (want == NULL) {
      step_begin("vk -> d3d11");
      step_fail("out of memory for the pattern");
      return 0;
   }
   pattern_fill(want, IOP_W, IOP_H, 2); /* 与方向一的图样不同，读回来是旧内容也不算过 */

   step_begin("vk -> d3d11: buffer to image");
   const int wrote = vk_write_image(want);
   if (wrote) {
      step_ok();
   } else {
      step_fail("buffer to image copy failed");
      free(want);
      return 0;
   }

   step_begin("vk -> d3d11: readback + compare");
   unsigned w = 0, h = 0;
   unsigned char *got = d3d11_snapshot(&w, &h);
   if (got == NULL) {
      step_fail("the D3D11 staging readback failed");
      free(want);
      return 0;
   }
   int ok = 1;
   if (w != IOP_W || h != IOP_H) {
      ok = 0;
      printf("\n    size mismatch: got %ux%u, want %ux%u\n", w, h, IOP_W, IOP_H);
   } else {
      ok = pattern_match(got, want, IOP_W, IOP_H, "vk_to_d3d11");
   }
   free(got);
   free(want);
   if (ok) {
      printf("\n    %ux%u pixels match pattern B (tiling=%s)\n", IOP_W, IOP_H, g_tiling_name);
      step_ok();
   } else {
      step_fail("the D3D11 readback differs from the Vulkan pattern");
   }
   return ok;
}

/* ---- 拆除（顺序与创建相反） ---------------------------------------------------------------------------------- */
static void
cleanup(void)
{
   vk_drop_image();
   if (g_vk != VK_NULL_HANDLE) {
      vkDestroyDevice(g_vk, NULL);
   }
   if (g_inst != VK_NULL_HANDLE) {
      vkDestroyInstance(g_inst, NULL);
   }
   if (g_km != NULL) {
      g_km->lpVtbl->Release(g_km);
   }
   if (g_nt != NULL) {
      CloseHandle(g_nt); /* NT 句柄归创建方关 */
   }
   if (g_tex != NULL) {
      g_tex->lpVtbl->Release(g_tex);
   }
   if (g_ctx != NULL) {
      g_ctx->lpVtbl->Release(g_ctx);
   }
   if (g_d3d != NULL) {
      g_d3d->lpVtbl->Release(g_d3d);
   }
   if (g_adapt != NULL) {
      g_adapt->lpVtbl->Release(g_adapt);
   }
   if (g_factory != NULL) {
      g_factory->lpVtbl->Release(g_factory);
   }
}

#include "vkinterop_ext.h"

static void
usage(FILE *f)
{
   fprintf(f,
           "vkinterop " VKINTEROP_VERSION "\n"
           "usage: vkinterop [-warp] [-linear|-optimal] [-ext <d3d11|d3d12|vk|all>] [-depth-share] [-t <ms>]\n"
           "  Off-screen D3D/Vulkan external memory and sync probe. Opens no window and draws nothing on screen.\n"
           "  Default mode: D3D11 shared NT texture -> Vulkan import -> copy and compare, both directions.\n"
           "  -warp        create the D3D11 device on WARP (Microsoft Basic Render Driver); PC self-test only\n"
           "  -linear      import as a row-major image only\n"
           "  -optimal     import as a driver-chosen layout image only\n"
           "               (default: try linear, then optimal if the contents do not match)\n"
           "  -ext <group> extended interop groups (d3d11 | d3d12 | vk | all):\n"
           "                 d3d11: kmt_import, fmt_sweep (fmt_r8g8b8a8_unorm, fmt_r8g8b8a8_srgb,\n"
           "                        fmt_r8g8b8a8_typeless, fmt_b8g8r8a8_srgb, fmt_r10g10b10a2_unorm,\n"
           "                        fmt_r16g16b16a16_float, fmt_r32g32b32a32_float, fmt_r16_uint,\n"
           "                        fmt_r8_unorm, fmt_d16_unorm, fmt_d32_float, fmt_r8g8b8a8_mips7),\n"
           "                        optimal_import, bc_optimal_import, vk_export_image_to_d3d11,\n"
           "                        keyed_mutex_nt, keyed_mutex_kmt,\n"
           "                        km_fact, km_fact2, km_kmt_fact, s_d3d11_fence, s_km_xproc,\n"
           "                        s_km_two_queues, s_km_holder_exit, s_km_all_or_none, keyed_mutex_timeout\n"
           "                 d3d12: d3d12_heap, d3d12_tex, d3d12_fence, vk_export_to_d3d12,\n"
           "                        vk_export_image_to_d3d12, s_d3d12_fence_xproc, fence_kmt_fact\n"
           "                 vk:    vk_mem_nt, vk_mem_kmt, vk_mem_name, vk_timeline, vk_fence, s_timeline_40,\n"
           "                        s_host_vs_queue, s_sem_name, s_fence_kmt_name, s_inherit,\n"
           "                        s_name_collision, s_binary_query\n"
           "                       (children: -vkchild <test> <handle-or-parent-pid>; named memory:\n"
           "                        Local\\vkinterop-<parent-pid>; NT handles use a restricted inherit list;\n"
           "                        D3D children of s_* cells get an inherited IPC mapping instead)\n"
           "                 x_* cells of the external memory matrix run inside each group\n"
           "                 all:   run d3d11, d3d12, vk in order\n"
           "  -depth-share fmt_d16_unorm / fmt_d32_float also create the D3D11 shared depth textures\n"
           "               (D3D11.1 does not allow sharing them; default: check the Vulkan side only, SKIP)\n"
           "  -t <ms>      watchdog timeout, default %u ms (-ext groups: %u ms)\n"
           "  -h           this text\n"
           "exit: 0 all criteria pass, 1 a criterion failed, 5 watchdog, 10 abort(), 64 usage\n",
           (unsigned)g_timeout_ms, (unsigned)VKI_EXT_TIMEOUT_MS);
}

int
main(int argc, char **argv)
{
   setvbuf(stdout, NULL, _IONBF, 0);
   QueryPerformanceFrequency(&g_qpf);
   QueryPerformanceCounter(&g_qpc0);
   SetUnhandledExceptionFilter(crash_filter);
   signal(SIGABRT, on_abort);
   const char *vkchild = NULL;
   unsigned long long vkchild_value = 0;
   int timeout_given = 0;

   for (int i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-warp") == 0) {
         g_warp = 1;
      } else if (strcmp(argv[i], "-linear") == 0) {
         g_force_tiling = TIL_LINEAR;
      } else if (strcmp(argv[i], "-optimal") == 0) {
         g_force_tiling = TIL_OPTIMAL;
      } else if (strcmp(argv[i], "-depth-share") == 0) {
         g_vki_depth_share = 1;
      } else if (strcmp(argv[i], "-ext") == 0 && i + 1 < argc) {
         if (!vki_ext_parse_arg(argv[++i])) {
            fprintf(stderr, "vkinterop: unknown -ext group '%s' (expected d3d11, d3d12, vk or all)\n", argv[i]);
            usage(stderr);
            return EXIT_USAGE;
         }
      } else if (strcmp(argv[i], "-vkchild") == 0 && i + 2 < argc) {
         vkchild = argv[++i];
         char *end = NULL;
         vkchild_value = strtoull(argv[++i], &end, 0);
         if (end == NULL || *end != '\0') {
            fprintf(stderr, "vkinterop: invalid -vkchild value '%s'\n", argv[i]);
            return EXIT_USAGE;
         }
      } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
         usage(stdout);
         return EXIT_PASS;
      } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
         const long v = strtol(argv[++i], NULL, 10);
         if (v < 1000 || v > 3600000) {
            fprintf(stderr, "vkinterop: -t %ld out of range (1000..3600000)\n", v);
            return EXIT_USAGE;
         }
         g_timeout_ms = (uint32_t)v;
         timeout_given = 1;
      } else {
         fprintf(stderr, "vkinterop: unexpected argument '%s'\n", argv[i]);
         usage(stderr);
         return EXIT_USAGE;
      }
   }

   if (vkchild != NULL) {
      if (g_ext_mode != VKI_EXT_NONE) {
         fprintf(stderr, "vkinterop: -vkchild cannot be combined with -ext\n");
         return EXIT_USAGE;
      }
      return vki_ext_run_vkchild(vkchild, vkchild_value);
   }

   if (g_ext_mode != VKI_EXT_NONE && !timeout_given) g_timeout_ms = VKI_EXT_TIMEOUT_MS;
   printf("vkinterop " VKINTEROP_VERSION "  %ux%u  d3d11=%s  timeout=%u ms\n", IOP_W, IOP_H,
          g_warp ? "WARP" : "hardware adapter", g_timeout_ms);
   HANDLE th = CreateThread(NULL, 0, watchdog, NULL, 0, NULL);
   if (th != NULL) {
      CloseHandle(th);
   }

   if (g_ext_mode != VKI_EXT_NONE) {
      return vki_ext_run();
   }

   if (!d3d11_setup()) {
      /* 没有共享纹理就没有可导入的东西：后面三项记 FAIL，末行照样出 */
      count(0, "d3d11_shared");
      printf("NOTE: no NT shared texture, so the Vulkan criteria cannot run (step '%s')\n", g_step);
      count(0, "vk_device");
      count(0, "vk_import");
      count(0, "d3d11_to_vk");
      count(0, "vk_to_d3d11");
      cleanup();
      result(EXIT_FAIL, "none");
      return EXIT_FAIL;
   }
   count(1, "d3d11_shared");

   if (!vk_setup()) {
      count(0, "vk_device");
      printf("NOTE: no Vulkan device, so the import cannot run (step '%s')\n", g_step);
      count(0, "vk_import");
      count(0, "d3d11_to_vk");
      count(0, "vk_to_d3d11");
      cleanup();
      result(EXIT_FAIL, "none");
      return EXIT_FAIL;
   }
   count(1, "vk_device");

   /* 布局：缺省先 LINEAR（本项目驱动的做法），两个方向有不一致再换 OPTIMAL 重运行一遍（NVIDIA 的 D3D11
    * 共享纹理在显存里是平铺的，按 LINEAR 读不对）。-linear / -optimal 固定一种。 */
   VkImageTiling order[2] = {VK_IMAGE_TILING_LINEAR, VK_IMAGE_TILING_OPTIMAL};
   int ntry = 0;
   if (g_force_tiling == TIL_LINEAR) {
      order[0] = VK_IMAGE_TILING_LINEAR;
      ntry = 1;
   } else if (g_force_tiling == TIL_OPTIMAL) {
      order[0] = VK_IMAGE_TILING_OPTIMAL;
      ntry = 1;
   } else {
      ntry = 2;
   }
   int imp_ok = 0, a_ok = 0, b_ok = 0;
   for (int t = 0; t < ntry; t++) {
      if (t > 0) {
         printf("\nNOTE: tiling=linear did not pass; retrying with tiling=optimal\n");
      }
      vk_drop_image();
      if (!d3d11_write_pattern(1)) {
         break;
      }
      imp_ok = vk_import(order[t]);
      if (!imp_ok) {
         printf("NOTE: tiling=%s import failed, so its criteria cannot run (step '%s')\n",
                order[t] == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal", g_step);
         a_ok = b_ok = 0;
         continue;
      }
      /* 两个方向各自独立：方向一失败不挡方向二（图像内容被方向二覆盖，互不影响） */
      a_ok = d3d11_to_vk();
      b_ok = vk_to_d3d11();
      if (a_ok && b_ok) {
         break;
      }
   }
   count(imp_ok, "vk_import");
   count(a_ok, "d3d11_to_vk");
   count(b_ok, "vk_to_d3d11");

   cleanup();
   const int code = g_fail == 0 ? EXIT_PASS : EXIT_FAIL;
   result(code, imp_ok ? g_tiling_name : "none");
   return code;
}
