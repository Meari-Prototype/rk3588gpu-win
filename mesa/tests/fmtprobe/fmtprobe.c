/*
 * gpu-win/mesa/tests/fmtprobe/fmtprobe.c：DXGI 格式能力探针
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D3D-RES-FMT
 *
 * 用于 d3d10umd 格式与 caps 补齐的判据。对选中适配器（-luid <hi>:<lo>，缺省按公共规则挑：先按适配器类型
 * 排除间接显示设备与不支持渲染的，再挑 Description 含 "RK3588" 且 VendorId=0x50434b52 的，
 * 序号最小的一个；照 d3d11probe 口径）建 D3D11 设备（FL 11_1→10_0 依次试，板上落 10_0），两种模式：
 *
 * 列表模式（缺省）：对 dxgiformat.h 全部有名格式逐行打印
 *   FMT <值> <名字> support=0x%08x <位名|位名|...> msaa=1:x 2:x 4:x 8:x
 *   CheckFormatSupport 是 ID3D11Device 的 API（D3D11_FORMAT_SUPPORT 位，d3d11.h），
 *   MSAA 档 1/2/4/8 用 CheckMultisampleQualityLevels 逐个查（失败记 0）。
 *   全部适配器行格式一致，`grep '^FMT '` 出来即可与 WARP 表逐行 diff（判据素材）。
 *
 * 烟测模式（-smoke）：对 9 个关键格式（dwm 合成用到的：
 * B8G8R8A8_UNORM(_SRGB)、R8G8B8A8_UNORM(_SRGB)、R16G16B16A16_FLOAT、R10G10B10A2_UNORM、
 * A8_UNORM、R8_UNORM、R8G8_UNORM），每个先打一行 support 摘要，然后：
 *   - 报了 RENDER_TARGET 的：建 64x64 → ClearRenderTargetView(0.25,0.5,0.75,1) → CopyResource
 *     到 staging → Map 读回逐像素与"按格式编码的期望字节"比对（每字节 ±1）；
 *   - 报了 SHADER_SAMPLE 的：4x4 图案（值都是 1/8 的倍数，half/byte/10bit 全精确）UpdateSubresource
 *     上传 → SRV + 点采样 → 全屏三角（vs_full=SV_VertexID，ps_tex，照 d3d11probe 的 HLSL /
 *     d3dcompiler_47.dll 动态编译做法）画到 R8G8B8A8 RT → 读回比对 16 个纹素块中心；
 *   - 什么能力都没报的：TEST 行 SKIP（列表模式的 diff 才是缺能力的判据），不算 pass/fail；
 *   - 着色器编不出来（板上没有 d3dcompiler_47.dll）时含采样项的格式整行 SKIP（d3d11probe 同口径）。
 *   每个格式一行 TEST <格式> PASS/FAIL/SKIP。
 *   期望值就地按 DXGI 编码规则算：sRGB 只作用于 RGB（alpha 线性）、R10G10B10A2 的
 *   R 在低 10 位、B8G8R8* 内存序 B,G,R,A。PC 上 NVIDIA / WARP / Intel 全 PASS = 程序本身对的证明。
 *
 * 结果行：RESULT pass=<p> fail=<f> exit=<码> fl=<11_1|11_0|10_1|10_0|none> adapter="<Description>"。
 * 退出码：0 = 全对；1 = 判据有 FAIL（或设备没建成）；2 = 没选到适配器（列表已打）；
 *         3 = DXGI 工厂建失败；4 = TIMEOUT（-t 看门狗）；10 = abort()；64 = 用法错误。
 *
 * -fl <11_1|11_0|10_1|10_0>：最高只试到这一级（缺省 11_1 起）。D3D11 的 CheckFormatSupport
 *   按设备 FL 回答，板上我们的适配器只到 10_0；对照表要用 `-fl 10_0` 在 WARP 上取，两边同 FL 才能逐行比。
 *
 * 用法：fmtprobe [-luid <hi>:<lo>] [-fl <级别>] [-smoke] [-t <超时 ms>] [-h]
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX，链 dxgi.lib d3d11.lib）。
 */
#include <windows.h>
#include <initguid.h>
#include <dxgi.h>
#include <d3d11.h>
#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS（windows.h 不给） */
#endif
#include <d3dkmthk.h> /* D3DKMT* 在 gdi32 导出，已链 gdi32.lib */

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* 缺省选适配器的公共规则（纯函数，不调任何系统接口）。
 * include 路径由 build-tests.ps1 加（-I mesa\tests\common）。 */
#include "adapterpick.h"

#define PROBE_VERSION "1.2 (adapter-pick, 2026-11-03, TST-BRD-PROBE.T1)"
#define RT_SIZE 64u          /* 烟测 RT 边长 */
#define TEX_SIZE 4u          /* 采样图案边长 */
#define CHECK_TOL 1          /* 每字节 / 每 half-ULP 容差 */

enum {
   EXIT_PASS = 0,
   EXIT_FAIL = 1,
   EXIT_NO_ADAPTER = 2,
   EXIT_DXGI = 3,
   EXIT_TIMEOUT = 4,
   EXIT_ABORT = 10,
   EXIT_USAGE = 64,
};

static const char *volatile g_step = "startup";
static char g_adapter[256] = "?";
static uint32_t g_timeout_ms = 20000;
static int g_pass, g_fail;
static int g_smoke; /* -smoke：烟测模式（缺省列表模式） */

/* ---- 崩溃 / abort / 超时取证（d3d11probe 同款最小版） ------------------------------------------------ */
static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   fflush(stdout);
   fprintf(stderr, "\nCRASH: exception 0x%08lx during step '%s'\nRESULT pass=? fail=? exit=crash fl=? adapter=\"%s\"\n",
           (unsigned long)ep->ExceptionRecord->ExceptionCode, g_step, g_adapter);
   fflush(stderr);
   return EXCEPTION_EXECUTE_HANDLER;
}

static void
on_abort(int sig)
{
   (void)sig;
   fflush(stdout);
   fprintf(stderr, "\nABORT: abort() during step '%s' (Mesa assert / unreachable?)\nRESULT pass=? fail=? exit=%d fl=? adapter=\"%s\"\n",
           g_step, EXIT_ABORT, g_adapter);
   fflush(stderr);
   _exit(EXIT_ABORT);
}

static DWORD WINAPI
watchdog(LPVOID p)
{
   (void)p;
   Sleep(g_timeout_ms);
   fflush(stdout);
   fprintf(stderr, "\nTIMEOUT: no result after %u ms (stuck in step '%s'?)\nRESULT pass=? fail=? exit=%d fl=none adapter=\"%s\"\n",
           g_timeout_ms, g_step, EXIT_TIMEOUT, g_adapter);
   fflush(stderr);
   TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
   return 0;
}

/* ---- 计时与步骤（d3d11probe 同款格式） ---------------------------------------------------------------- */
static LARGE_INTEGER g_qpf, g_qpc0;
static double g_step_t0;

static double
now_ms(void)
{
   LARGE_INTEGER c;
   QueryPerformanceCounter(&c);
   return (double)(c.QuadPart - g_qpc0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

static void
step_begin(const char *name)
{
   g_step = name;
   g_step_t0 = now_ms();
   printf("[%10.3f ms] %-34s", g_step_t0, name);
}

static void
step_ok(void)
{
   printf(" ok  %9.3f ms\n", now_ms() - g_step_t0);
}

static void
step_fail(const char *msg)
{
   printf(" FAILED\nERROR: %s (step '%s')\n", msg, g_step);
}

static void
result(int code, const char *fl)
{
   printf("RESULT pass=%d fail=%d exit=%d fl=%s adapter=\"%s\"\n", g_pass, g_fail, code, fl, g_adapter);
}

static void
count(int ok, const char *name)
{
   if (ok) {
      ++g_pass;
      printf("TEST %-40s PASS\n", name);
   } else {
      ++g_fail;
      printf("TEST %-40s FAIL\n", name);
   }
}

static void
count_skip(const char *name, const char *why)
{
   printf("TEST %-40s SKIP (%s)\n", name, why);
}

/* ---- DXGI 全部有名格式（dxgiformat.h；值 0..115、130..132、189..191） -------------------------------- */
static const struct {
   unsigned v;
   const char *n;
} g_dxgi[] = {
   { 0, "UNKNOWN" },
   { 1, "R32G32B32A32_TYPELESS" },
   { 2, "R32G32B32A32_FLOAT" },
   { 3, "R32G32B32A32_UINT" },
   { 4, "R32G32B32A32_SINT" },
   { 5, "R32G32B32_TYPELESS" },
   { 6, "R32G32B32_FLOAT" },
   { 7, "R32G32B32_UINT" },
   { 8, "R32G32B32_SINT" },
   { 9, "R16G16B16A16_TYPELESS" },
   { 10, "R16G16B16A16_FLOAT" },
   { 11, "R16G16B16A16_UNORM" },
   { 12, "R16G16B16A16_UINT" },
   { 13, "R16G16B16A16_SNORM" },
   { 14, "R16G16B16A16_SINT" },
   { 15, "R32G32_TYPELESS" },
   { 16, "R32G32_FLOAT" },
   { 17, "R32G32_UINT" },
   { 18, "R32G32_SINT" },
   { 19, "R32G8X24_TYPELESS" },
   { 20, "D32_FLOAT_S8X24_UINT" },
   { 21, "R32_FLOAT_X8X24_TYPELESS" },
   { 22, "X32_TYPELESS_G8X24_UINT" },
   { 23, "R10G10B10A2_TYPELESS" },
   { 24, "R10G10B10A2_UNORM" },
   { 25, "R10G10B10A2_UINT" },
   { 26, "R11G11B10_FLOAT" },
   { 27, "R8G8B8A8_TYPELESS" },
   { 28, "R8G8B8A8_UNORM" },
   { 29, "R8G8B8A8_UNORM_SRGB" },
   { 30, "R8G8B8A8_UINT" },
   { 31, "R8G8B8A8_SNORM" },
   { 32, "R8G8B8A8_SINT" },
   { 33, "R16G16_TYPELESS" },
   { 34, "R16G16_FLOAT" },
   { 35, "R16G16_UNORM" },
   { 36, "R16G16_UINT" },
   { 37, "R16G16_SNORM" },
   { 38, "R16G16_SINT" },
   { 39, "R32_TYPELESS" },
   { 40, "D32_FLOAT" },
   { 41, "R32_FLOAT" },
   { 42, "R32_UINT" },
   { 43, "R32_SINT" },
   { 44, "R24G8_TYPELESS" },
   { 45, "D24_UNORM_S8_UINT" },
   { 46, "R24_UNORM_X8_TYPELESS" },
   { 47, "X24_TYPELESS_G8_UINT" },
   { 48, "R8G8_TYPELESS" },
   { 49, "R8G8_UNORM" },
   { 50, "R8G8_UINT" },
   { 51, "R8G8_SNORM" },
   { 52, "R8G8_SINT" },
   { 53, "R16_TYPELESS" },
   { 54, "R16_FLOAT" },
   { 55, "D16_UNORM" },
   { 56, "R16_UNORM" },
   { 57, "R16_UINT" },
   { 58, "R16_SNORM" },
   { 59, "R16_SINT" },
   { 60, "R8_TYPELESS" },
   { 61, "R8_UNORM" },
   { 62, "R8_UINT" },
   { 63, "R8_SNORM" },
   { 64, "R8_SINT" },
   { 65, "A8_UNORM" },
   { 66, "R1_UNORM" },
   { 67, "R9G9B9E5_SHAREDEXP" },
   { 68, "R8G8_B8G8_UNORM" },
   { 69, "G8R8_G8B8_UNORM" },
   { 70, "BC1_TYPELESS" },
   { 71, "BC1_UNORM" },
   { 72, "BC1_UNORM_SRGB" },
   { 73, "BC2_TYPELESS" },
   { 74, "BC2_UNORM" },
   { 75, "BC2_UNORM_SRGB" },
   { 76, "BC3_TYPELESS" },
   { 77, "BC3_UNORM" },
   { 78, "BC3_UNORM_SRGB" },
   { 79, "BC4_TYPELESS" },
   { 80, "BC4_UNORM" },
   { 81, "BC4_SNORM" },
   { 82, "BC5_TYPELESS" },
   { 83, "BC5_UNORM" },
   { 84, "BC5_SNORM" },
   { 85, "B5G6R5_UNORM" },
   { 86, "B5G5R5A1_UNORM" },
   { 87, "B8G8R8A8_UNORM" },
   { 88, "B8G8R8X8_UNORM" },
   { 89, "R10G10B10_XR_BIAS_A2_UNORM" },
   { 90, "B8G8R8A8_TYPELESS" },
   { 91, "B8G8R8A8_UNORM_SRGB" },
   { 92, "B8G8R8X8_TYPELESS" },
   { 93, "B8G8R8X8_UNORM_SRGB" },
   { 94, "BC6H_TYPELESS" },
   { 95, "BC6H_UF16" },
   { 96, "BC6H_SF16" },
   { 97, "BC7_TYPELESS" },
   { 98, "BC7_UNORM" },
   { 99, "BC7_UNORM_SRGB" },
   { 100, "AYUV" },
   { 101, "Y410" },
   { 102, "Y416" },
   { 103, "NV12" },
   { 104, "P010" },
   { 105, "P016" },
   { 106, "420_OPAQUE" },
   { 107, "YUY2" },
   { 108, "Y210" },
   { 109, "Y216" },
   { 110, "NV11" },
   { 111, "AI44" },
   { 112, "IA44" },
   { 113, "P8" },
   { 114, "A8P8" },
   { 115, "B4G4R4A4_UNORM" },
   { 130, "P208" },
   { 131, "V208" },
   { 132, "V408" },
   { 189, "SAMPLER_FEEDBACK_MIN_MIP_OPAQUE" },
   { 190, "SAMPLER_FEEDBACK_MIP_REGION_USED_OPAQUE" },
   { 191, "A4B4G4R4_UNORM" },
};

/* ---- D3D11_FORMAT_SUPPORT 位名（SDK um/d3d11.h，D3D11_FORMAT_SUPPORT 的 30 位，全列） --------------------------------- */
static const struct {
   UINT bit;
   const char *name;
} g_support_bits[] = {
   { D3D11_FORMAT_SUPPORT_BUFFER, "BUFFER" },
   { D3D11_FORMAT_SUPPORT_IA_VERTEX_BUFFER, "IA_VERTEX_BUFFER" },
   { D3D11_FORMAT_SUPPORT_IA_INDEX_BUFFER, "IA_INDEX_BUFFER" },
   { D3D11_FORMAT_SUPPORT_SO_BUFFER, "SO_BUFFER" },
   { D3D11_FORMAT_SUPPORT_TEXTURE1D, "TEXTURE1D" },
   { D3D11_FORMAT_SUPPORT_TEXTURE2D, "TEXTURE2D" },
   { D3D11_FORMAT_SUPPORT_TEXTURE3D, "TEXTURE3D" },
   { D3D11_FORMAT_SUPPORT_TEXTURECUBE, "TEXTURECUBE" },
   { D3D11_FORMAT_SUPPORT_SHADER_LOAD, "SHADER_LOAD" },
   { D3D11_FORMAT_SUPPORT_SHADER_SAMPLE, "SHADER_SAMPLE" },
   { D3D11_FORMAT_SUPPORT_SHADER_SAMPLE_COMPARISON, "SHADER_SAMPLE_COMPARISON" },
   { D3D11_FORMAT_SUPPORT_SHADER_SAMPLE_MONO_TEXT, "SHADER_SAMPLE_MONO_TEXT" },
   { D3D11_FORMAT_SUPPORT_MIP, "MIP" },
   { D3D11_FORMAT_SUPPORT_MIP_AUTOGEN, "MIP_AUTOGEN" },
   { D3D11_FORMAT_SUPPORT_RENDER_TARGET, "RENDER_TARGET" },
   { D3D11_FORMAT_SUPPORT_BLENDABLE, "BLENDABLE" },
   { D3D11_FORMAT_SUPPORT_DEPTH_STENCIL, "DEPTH_STENCIL" },
   { D3D11_FORMAT_SUPPORT_CPU_LOCKABLE, "CPU_LOCKABLE" },
   { D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE, "MULTISAMPLE_RESOLVE" },
   { D3D11_FORMAT_SUPPORT_DISPLAY, "DISPLAY" },
   { D3D11_FORMAT_SUPPORT_CAST_WITHIN_BIT_LAYOUT, "CAST_WITHIN_BIT_LAYOUT" },
   { D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET, "MULTISAMPLE_RENDERTARGET" },
   { D3D11_FORMAT_SUPPORT_MULTISAMPLE_LOAD, "MULTISAMPLE_LOAD" },
   { D3D11_FORMAT_SUPPORT_SHADER_GATHER, "SHADER_GATHER" },
   { D3D11_FORMAT_SUPPORT_BACK_BUFFER_CAST, "BACK_BUFFER_CAST" },
   { D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW, "TYPED_UAV" },
   { D3D11_FORMAT_SUPPORT_SHADER_GATHER_COMPARISON, "SHADER_GATHER_COMPARISON" },
   { D3D11_FORMAT_SUPPORT_DECODER_OUTPUT, "DECODER_OUTPUT" },
   { D3D11_FORMAT_SUPPORT_VIDEO_PROCESSOR_OUTPUT, "VIDEO_PROCESSOR_OUTPUT" },
   { D3D11_FORMAT_SUPPORT_VIDEO_PROCESSOR_INPUT, "VIDEO_PROCESSOR_INPUT" },
   { D3D11_FORMAT_SUPPORT_VIDEO_ENCODER, "VIDEO_ENCODER" },
};

static void
support_names(UINT sup, char *out, size_t cap)
{
   size_t len = 0;
   out[0] = 0;
   for (size_t i = 0; i < sizeof(g_support_bits) / sizeof(g_support_bits[0]); i++) {
      if (sup & g_support_bits[i].bit) {
         int n = snprintf(out + len, cap - len, "%s%s", len ? "|" : "", g_support_bits[i].name);
         if (n < 0 || (size_t)n >= cap - len) {
            break; /* 截断（cap 足够大，不会走到） */
         }
         len += (size_t)n;
      }
   }
   if (len == 0) {
      snprintf(out, cap, "none");
   }
}

static const char *
fl_name(D3D_FEATURE_LEVEL fl)
{
   switch (fl) {
   case D3D_FEATURE_LEVEL_11_1: return "11_1";
   case D3D_FEATURE_LEVEL_11_0: return "11_0";
   case D3D_FEATURE_LEVEL_10_1: return "10_1";
   case D3D_FEATURE_LEVEL_10_0: return "10_0";
   default: return "?";
   }
}

/* ---- 列表模式 --------------------------------------------------------------------------------------- */
static void
run_list(ID3D11Device *dev)
{
   static const UINT counts[4] = { 1, 2, 4, 8 };
   char bits[600];
   for (size_t i = 0; i < sizeof(g_dxgi) / sizeof(g_dxgi[0]); i++) {
      DXGI_FORMAT fmt = (DXGI_FORMAT)g_dxgi[i].v;
      UINT sup = 0;
      HRESULT hr = dev->lpVtbl->CheckFormatSupport(dev, fmt, &sup);
      UINT q[4] = { 0, 0, 0, 0 };
      for (int k = 0; k < 4; k++) {
         dev->lpVtbl->CheckMultisampleQualityLevels(dev, fmt, counts[k], &q[k]); /* 失败保持 0 */
      }
      if (FAILED(hr)) {
         /* 合法值不应失败；真失败也保持行格式（hr 位一致）可 diff */
         printf("FMT %3u %-44s hr=0x%08lx msaa=%u/%u/%u/%u\n", g_dxgi[i].v, g_dxgi[i].n, (unsigned long)hr,
                q[0], q[1], q[2], q[3]);
         continue;
      }
      support_names(sup, bits, sizeof(bits));
      printf("FMT %3u %-44s support=0x%08x %s msaa=%u/%u/%u/%u\n", g_dxgi[i].v, g_dxgi[i].n, sup, bits, q[0],
             q[1], q[2], q[3]);
   }
}

/* ---- 烟测：按格式族的编码 / 期望值 -------------------------------------------------------------------- */

/* 格式族（烟测关键格式的内存布局与编码规则） */
enum {
   K_RGBA8,       /* 4 B：R,G,B,A 内存序，UNORM 字节 */
   K_BGRA8,       /* 4 B：B,G,R,A 内存序 */
   K_RGBA8_SRGB,  /* 4 B：写进 RT / 纹理时 RGB 走 sRGB 编码（alpha 线性） */
   K_BGRA8_SRGB,  /* 4 B：B,G,R,A 内存序 + sRGB */
   K_RGBA16F,     /* 8 B：4 个 half */
   K_R10G10B10A2, /* 4 B 打包：R 低 10 位、A 高 2 位 */
   K_A8,          /* 1 B：alpha */
   K_R8,          /* 1 B：red */
   K_RG8,         /* 2 B：R,G */
};

static const struct {
   DXGI_FORMAT fmt;
   int kind;
   unsigned bpp;
} g_key[] = {
   { DXGI_FORMAT_B8G8R8A8_UNORM, K_BGRA8, 4 },
   { DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, K_BGRA8_SRGB, 4 },
   { DXGI_FORMAT_R8G8B8A8_UNORM, K_RGBA8, 4 },
   { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, K_RGBA8_SRGB, 4 },
   { DXGI_FORMAT_R16G16B16A16_FLOAT, K_RGBA16F, 8 },
   { DXGI_FORMAT_R10G10B10A2_UNORM, K_R10G10B10A2, 4 },
   { DXGI_FORMAT_A8_UNORM, K_A8, 1 },
   { DXGI_FORMAT_R8_UNORM, K_R8, 1 },
   { DXGI_FORMAT_R8G8_UNORM, K_RG8, 2 },
};

/* sRGB 编解码（IEC 61966-2-1，D3D 用的同一条） */
static float
srgb_encode(float c)
{
   return c <= 0.0031308f ? 12.92f * c : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
}

static float
srgb_decode(float c)
{
   return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static unsigned char
b8(float c)
{
   long v = lroundf(c * 255.0f);
   if (v < 0) {
      v = 0;
   }
   if (v > 255) {
      v = 255;
   }
   return (unsigned char)v;
}

/* float → half 位型（舍入到最近偶）。只覆盖本工具的取值域（[0,1] 的正规区，值都是
 * 1/8 的倍数）；越界按 0 / 饱和处理，不做次正规——烟测不会遇到。 */
static uint16_t
f32_to_f16(float f)
{
   if (!(f > 0.0f)) {
      return 0; /* 0（负数不出现） */
   }
   if (f >= 65504.0f) {
      return 0x7bff; /* 饱和到最大正规 half */
   }
   uint32_t x;
   memcpy(&x, &f, 4);
   int e = (int)((x >> 23) & 0xffu) - 127;
   uint32_t m = x & 0x7fffffu;
   if (e < -14) {
      return 0; /* 次正规区不出现 */
   }
   uint32_t half = ((uint32_t)(e + 15) << 10) | (m >> 13);
   uint32_t rem = m & 0x1fffu;
   if (rem > 0x1000u || (rem == 0x1000u && (half & 1u))) {
      half++; /* 进位会自然滚进指数位 */
   }
   return (uint16_t)half;
}

/* 逻辑 RGBA(0..1) → 该格式族的一个纹素（写纹理 / 清 RT 后硬件存的字节就是它） */
static void
enc_texel(int kind, const float c[4], unsigned char out[8])
{
   uint32_t u;
   uint16_t h[4];
   memset(out, 0, 8);
   switch (kind) {
   case K_RGBA8:
      out[0] = b8(c[0]);
      out[1] = b8(c[1]);
      out[2] = b8(c[2]);
      out[3] = b8(c[3]);
      break;
   case K_BGRA8:
      out[0] = b8(c[2]);
      out[1] = b8(c[1]);
      out[2] = b8(c[0]);
      out[3] = b8(c[3]);
      break;
   case K_RGBA8_SRGB:
      out[0] = b8(srgb_encode(c[0]));
      out[1] = b8(srgb_encode(c[1]));
      out[2] = b8(srgb_encode(c[2]));
      out[3] = b8(c[3]); /* sRGB 只作用于 RGB */
      break;
   case K_BGRA8_SRGB:
      out[0] = b8(srgb_encode(c[2]));
      out[1] = b8(srgb_encode(c[1]));
      out[2] = b8(srgb_encode(c[0]));
      out[3] = b8(c[3]);
      break;
   case K_RGBA16F:
      for (int i = 0; i < 4; i++) {
         h[i] = f32_to_f16(c[i]);
      }
      memcpy(out, h, 8);
      break;
   case K_R10G10B10A2:
      u = ((uint32_t)(lroundf(c[0] * 1023.0f) & 0x3ff)) | ((uint32_t)(lroundf(c[1] * 1023.0f) & 0x3ff) << 10) |
          ((uint32_t)(lroundf(c[2] * 1023.0f) & 0x3ff) << 20) | ((uint32_t)(lroundf(c[3] * 3.0f) & 0x3) << 30);
      memcpy(out, &u, 4);
      break;
   case K_A8:
      out[0] = b8(c[3]);
      break;
   case K_R8:
      out[0] = b8(c[0]);
      break;
   case K_RG8:
      out[0] = b8(c[0]);
      out[1] = b8(c[1]);
      break;
   default:
      break;
   }
}

/* 纹理里存了 enc_texel(kind,c) 后，点采样得到的线性 RGBA 画到 R8G8B8A8 RT 的期望字节
 * （R,G,B,A 内存序）。全部从"存下的字节"出发推导，免双重舍入。 */
static void
exp_sample(int kind, const float c[4], unsigned char out[4])
{
   unsigned char st[8];
   float d[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   enc_texel(kind, c, st);
   switch (kind) {
   case K_RGBA8:
      d[0] = st[0] / 255.0f;
      d[1] = st[1] / 255.0f;
      d[2] = st[2] / 255.0f;
      d[3] = st[3] / 255.0f;
      break;
   case K_BGRA8:
      d[0] = st[2] / 255.0f;
      d[1] = st[1] / 255.0f;
      d[2] = st[0] / 255.0f;
      d[3] = st[3] / 255.0f;
      break;
   case K_RGBA8_SRGB:
      d[0] = srgb_decode(st[0] / 255.0f);
      d[1] = srgb_decode(st[1] / 255.0f);
      d[2] = srgb_decode(st[2] / 255.0f);
      d[3] = st[3] / 255.0f;
      break;
   case K_BGRA8_SRGB:
      d[0] = srgb_decode(st[2] / 255.0f);
      d[1] = srgb_decode(st[1] / 255.0f);
      d[2] = srgb_decode(st[0] / 255.0f);
      d[3] = st[3] / 255.0f;
      break;
   case K_RGBA16F: {
      uint16_t h[4];
      memcpy(h, st, 8);
      /* 图案值都是 1/8 的倍数，half 精确；按 half 位还原（指数-127+15 偏移的反变换） */
      for (int i = 0; i < 4; i++) {
         int e = (int)((h[i] >> 10) & 0x1f) - 15;
         if (h[i] == 0) {
            d[i] = 0.0f;
         } else {
            d[i] = (float)((1u << 23) | ((uint32_t)(h[i] & 0x3ff) << 13)) / (float)(1u << 23) *
                   (float)powf(2.0f, (float)e);
         }
      }
      break;
   }
   case K_R10G10B10A2: {
      uint32_t u;
      memcpy(&u, st, 4);
      d[0] = (float)(u & 0x3ff) / 1023.0f;
      d[1] = (float)((u >> 10) & 0x3ff) / 1023.0f;
      d[2] = (float)((u >> 20) & 0x3ff) / 1023.0f;
      d[3] = (float)((u >> 30) & 0x3) / 3.0f;
      break;
   }
   case K_A8:
      d[0] = d[1] = d[2] = 0.0f;
      d[3] = st[0] / 255.0f;
      break;
   case K_R8:
      d[0] = st[0] / 255.0f;
      d[1] = d[2] = 0.0f;
      d[3] = 1.0f;
      break;
   case K_RG8:
      d[0] = st[0] / 255.0f;
      d[1] = st[1] / 255.0f;
      d[2] = 0.0f;
      d[3] = 1.0f;
      break;
   default:
      break;
   }
   out[0] = b8(d[0]);
   out[1] = b8(d[1]);
   out[2] = b8(d[2]);
   out[3] = b8(d[3]);
}

/* 读回字节 vs 期望：每字节 ±1；half 族按 16 位单位 ±1 ULP；打包格式按通道量化步 ±1 */
static int
tol_bad(int kind, unsigned bpp, const unsigned char *got, const unsigned char *want)
{
   if (kind == K_RGBA16F) {
      uint16_t hg[4], hw[4];
      memcpy(hg, got, 8);
      memcpy(hw, want, 8);
      for (int i = 0; i < 4; i++) {
         int dd = (int)hg[i] - (int)hw[i];
         if (dd < -CHECK_TOL || dd > CHECK_TOL) {
            return 1;
         }
      }
      return 0;
   }
   if (kind == K_R10G10B10A2) {
      /* 打包格式解包比：清屏 0.5 在 NVIDIA 上落 511 / WARP 与 Intel 落 512（1 个 10-bit
       * 步），逐字节比会把通道内 1 步差异放大成整字节（实测 PC 三家） */
      uint32_t gu, wu;
      memcpy(&gu, got, 4);
      memcpy(&wu, want, 4);
      for (int s = 0; s < 4; s++) {
         unsigned sh = s == 3 ? 30 : (unsigned)(10 * s);
         unsigned msk = s == 3 ? 3u : 0x3ffu;
         int dd = (int)((gu >> sh) & msk) - (int)((wu >> sh) & msk);
         if (dd < -CHECK_TOL || dd > CHECK_TOL) {
            return 1;
         }
      }
      return 0;
   }
   for (unsigned i = 0; i < bpp; i++) {
      int dd = (int)got[i] - (int)want[i];
      if (dd < -CHECK_TOL || dd > CHECK_TOL) {
         return 1;
      }
   }
   return 0;
}

/* 首个坏像素取证（最小版） */
static void
bad_px(const char *item, unsigned x, unsigned y, unsigned bpp, const unsigned char *got,
       const unsigned char *want)
{
   printf("\n    %s: first bad px(%u,%u) got", item, x, y);
   for (unsigned i = 0; i < bpp; i++) {
      printf(" %02x", got[i]);
   }
   printf(" want");
   for (unsigned i = 0; i < bpp; i++) {
      printf(" %02x", want[i]);
   }
   printf("\n");
}

/* 纹理 → 临时 staging（CopyResource）→ Map(READ)：拷进紧凑缓冲（bpp B/像素），失败 NULL */
static unsigned char *
snap(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, unsigned bpp, unsigned *w_out,
     unsigned *h_out)
{
   D3D11_TEXTURE2D_DESC td;
   tex->lpVtbl->GetDesc(tex, &td);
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
   HRESULT hr = dev->lpVtbl->CreateTexture2D(dev, &sd, NULL, &stg);
   if (SUCCEEDED(hr) && stg != NULL) {
      D3D11_MAPPED_SUBRESOURCE m;
      memset(&m, 0, sizeof(m));
      ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
      what = "Map (staging, READ)";
      hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
      if (SUCCEEDED(hr) && m.pData != NULL) {
         img = malloc((size_t)td.Width * td.Height * bpp);
         if (img != NULL) {
            for (unsigned y = 0; y < td.Height; y++) {
               memcpy(img + (size_t)y * td.Width * bpp, (unsigned char *)m.pData + (size_t)y * m.RowPitch,
                      (size_t)td.Width * bpp);
            }
         }
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
      }
      stg->lpVtbl->Release(stg);
   }
   if (img == NULL) {
      printf("\n    readback: %s failed, hr=0x%08lx", what, (unsigned long)hr);
   }
   return img;
}

/* ---- 烟测的着色器（d3d11probe v1.2 的 vs_full / ps_tex，d3dcompiler_47.dll 动态编译） ------------------ */
#define HLSL_VO "struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
#define HLSL_VS_FULL HLSL_VO                                                                                         \
   "VO vs_full(uint id : SV_VertexID) { VO o; float2 v = float2(id == 1 ? 3.0f : -1.0f, id == 2 ? 3.0f : -1.0f);\n" \
   "  o.p = float4(v, 0.0f, 1.0f); o.uv = float2(v.x * 0.5f + 0.5f, 0.5f - v.y * 0.5f); return o; }\n"
#define HLSL_PS_TEX "Texture2D tex : register(t0); SamplerState samp : register(s0);\n" HLSL_VO                       \
   "float4 ps_tex(VO i) : SV_Target { return tex.Sample(samp, i.uv); }\n"

typedef HRESULT(WINAPI *PFN_D3DCOMPILE)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT,
                                        UINT, ID3DBlob **, ID3DBlob **);

static ID3DBlob *
compile_hlsl(const char *src, const char *entry, const char *sm)
{
   static PFN_D3DCOMPILE dc;
   static int tried;
   if (!tried) {
      HMODULE mod = LoadLibraryA("d3dcompiler_47.dll");
      tried = 1;
      if (mod) {
         dc = (PFN_D3DCOMPILE)(void *)(uintptr_t)GetProcAddress(mod, "D3DCompile");
      }
   }
   ID3DBlob *code = NULL, *err = NULL;
   if (!dc || FAILED(dc(src, strlen(src), NULL, NULL, NULL, entry, sm, 0, 0, &code, &err))) {
      if (err) {
         char eb[200];
         size_t n = err->lpVtbl->GetBufferSize(err);
         if (n > sizeof(eb) - 1) {
            n = sizeof(eb) - 1;
         }
         memcpy(eb, err->lpVtbl->GetBufferPointer(err), n);
         eb[n] = 0;
         printf("    D3DCompile(%s, %s) failed: %s\n", entry, sm, eb);
         err->lpVtbl->Release(err);
      } else {
         printf("    no D3DCompile: d3dcompiler_47.dll not loadable\n");
      }
      if (code) {
         code->lpVtbl->Release(code);
      }
      return NULL;
   }
   return code;
}

/* 采样烟测的公共件：R8G8B8A8 RT + CULL_NONE 光栅态 + vs_full / ps_tex */
typedef struct {
   ID3D11Device *dev;
   ID3D11DeviceContext *ctx;
   ID3D11Texture2D *rt;
   ID3D11RenderTargetView *rtv;
   ID3D11RasterizerState *rs;
   ID3D11VertexShader *vs;
   ID3D11PixelShader *ps;
} kit_t;

static int
kit_ready(kit_t *k, ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   memset(k, 0, sizeof(*k));
   k->dev = dev;
   k->ctx = ctx;
   D3D11_TEXTURE2D_DESC td;
   D3D11_RASTERIZER_DESC rd;
   memset(&td, 0, sizeof(td));
   memset(&rd, 0, sizeof(rd));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   if (FAILED(dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &k->rt)) || k->rt == NULL) {
      return -1;
   }
   D3D11_RENDER_TARGET_VIEW_DESC rv;
   memset(&rv, 0, sizeof(rv));
   rv.Format = td.Format;
   rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
   if (FAILED(dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)k->rt, &rv, &k->rtv)) || k->rtv == NULL) {
      return -1;
   }
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   if (FAILED(dev->lpVtbl->CreateRasterizerState(dev, &rd, &k->rs)) || k->rs == NULL) {
      return -1;
   }
   ID3DBlob *vb = compile_hlsl(HLSL_VS_FULL, "vs_full", "vs_4_0");
   ID3DBlob *pb = compile_hlsl(HLSL_PS_TEX, "ps_tex", "ps_4_0");
   int ok = vb != NULL && pb != NULL;
   if (ok) {
      HRESULT h1 = dev->lpVtbl->CreateVertexShader(dev, vb->lpVtbl->GetBufferPointer(vb),
                                                   vb->lpVtbl->GetBufferSize(vb), NULL, &k->vs);
      HRESULT h2 = dev->lpVtbl->CreatePixelShader(dev, pb->lpVtbl->GetBufferPointer(pb),
                                                  pb->lpVtbl->GetBufferSize(pb), NULL, &k->ps);
      ok = SUCCEEDED(h1) && SUCCEEDED(h2) && k->vs != NULL && k->ps != NULL;
      if (!ok) {
         printf("    CreateVertexShader/CreatePixelShader failed (hr=0x%08lx/0x%08lx)", (unsigned long)h1,
                (unsigned long)h2);
      }
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   if (pb) {
      pb->lpVtbl->Release(pb);
   }
   return ok ? 1 : 0;
}

static void
kit_free(kit_t *k)
{
#define REL(o) do { if ((o) != NULL) (o)->lpVtbl->Release(o); } while (0)
   REL(k->ps);
   REL(k->vs);
   REL(k->rs);
   REL(k->rtv);
   REL(k->rt);
#undef REL
}

static void
kit_bind(kit_t *k)
{
   const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)RT_SIZE, (float)RT_SIZE, 0.0f, 1.0f };
   k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, k->rtv, black);
   k->ctx->lpVtbl->OMSetRenderTargets(k->ctx, 1, &k->rtv, NULL);
   k->ctx->lpVtbl->RSSetViewports(k->ctx, 1, &vp);
   k->ctx->lpVtbl->RSSetState(k->ctx, k->rs);
   k->ctx->lpVtbl->IASetPrimitiveTopology(k->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   k->ctx->lpVtbl->IASetInputLayout(k->ctx, NULL);
   k->ctx->lpVtbl->IASetVertexBuffers(k->ctx, 0, 0, NULL, NULL, NULL);
   k->ctx->lpVtbl->VSSetShader(k->ctx, k->vs, NULL, 0);
   k->ctx->lpVtbl->PSSetShader(k->ctx, k->ps, NULL, 0);
}

/* 报了 RENDER_TARGET 的：64x64 清屏读回比对 */
static int
rt_smoke(ID3D11Device *dev, ID3D11DeviceContext *ctx, DXGI_FORMAT fmt, int kind, unsigned bpp)
{
   const float clr[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
   unsigned char want[8];
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   ID3D11Texture2D *rt = NULL;
   HRESULT hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &rt);
   int ok = SUCCEEDED(hr) && rt != NULL;
   if (!ok) {
      printf("    rt_clear  : CreateTexture2D failed, hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   D3D11_RENDER_TARGET_VIEW_DESC rv;
   memset(&rv, 0, sizeof(rv));
   rv.Format = fmt;
   rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
   ID3D11RenderTargetView *rtv = NULL;
   hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)rt, &rv, &rtv);
   ok = SUCCEEDED(hr) && rtv != NULL;
   if (!ok) {
      printf("    rt_clear  : CreateRenderTargetView failed, hr=0x%08lx\n", (unsigned long)hr);
      rt->lpVtbl->Release(rt);
      return 0;
   }
   ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, clr);
   unsigned w = 0, h = 0;
   unsigned char *img = snap(dev, ctx, rt, bpp, &w, &h);
   enc_texel(kind, clr, want); /* 清屏后硬件存的字节 = 格式编码(颜色) */
   ok = img != NULL;
   if (ok) {
      for (unsigned y = 0; y < h && ok; y++) {
         for (unsigned x = 0; x < w; x++) {
            const unsigned char *px = img + (size_t)(y * w + x) * bpp;
            if (tol_bad(kind, bpp, px, want)) {
               bad_px("rt_clear", x, y, bpp, px, want);
               ok = 0;
               break;
            }
         }
      }
   }
   if (ok) {
      printf("    rt_clear  : PASS (%ux%u clear 0.25,0.50,0.75,1.00 -> staging readback)\n", RT_SIZE, RT_SIZE);
   }
   free(img);
   rtv->lpVtbl->Release(rtv);
   rt->lpVtbl->Release(rt);
   return ok;
}

/* 报了 SHADER_SAMPLE 的：4x4 图案 → 点采样画到 RGBA8 RT → 读回比对（need_kit!=0 表示 kit 可用） */
static int
sample_smoke(ID3D11Device *dev, ID3D11DeviceContext *ctx, DXGI_FORMAT fmt, int kind, unsigned bpp, kit_t *kit)
{
   unsigned char data[TEX_SIZE * TEX_SIZE * 8]; /* 最大 8 B/纹素 */
   memset(data, 0, sizeof(data));
   for (unsigned j = 0; j < TEX_SIZE; j++) {
      for (unsigned i = 0; i < TEX_SIZE; i++) {
         /* 值都是 1/8 的倍数：half / byte / 10bit 全精确，期望值免舍入分歧 */
         float c[4] = { i * 0.25f, j * 0.25f, (float)((i + j) & 3) * 0.25f, (float)((i + 2 * j) & 7) / 8.0f };
         enc_texel(kind, c, data + (size_t)(j * TEX_SIZE + i) * bpp); /* UpdateSubresource 按紧凑 bpp 行读 */
      }
   }
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = TEX_SIZE;
   td.Height = TEX_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
   ID3D11Texture2D *tex = NULL;
   HRESULT hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex);
   int ok = SUCCEEDED(hr) && tex != NULL;
   if (!ok) {
      printf("    sample    : CreateTexture2D failed, hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)tex, 0, NULL, data, TEX_SIZE * bpp, 0);
   D3D11_SHADER_RESOURCE_VIEW_DESC sv;
   memset(&sv, 0, sizeof(sv));
   sv.Format = fmt;
   sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
   sv.Texture2D.MostDetailedMip = 0;
   sv.Texture2D.MipLevels = 1;
   ID3D11ShaderResourceView *srv = NULL;
   hr = dev->lpVtbl->CreateShaderResourceView(dev, (ID3D11Resource *)tex, &sv, &srv);
   ok = SUCCEEDED(hr) && srv != NULL;
   if (!ok) {
      printf("    sample    : CreateShaderResourceView failed, hr=0x%08lx\n", (unsigned long)hr);
      tex->lpVtbl->Release(tex);
      return 0;
   }
   D3D11_SAMPLER_DESC sd;
   memset(&sd, 0, sizeof(sd));
   sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
   sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
   sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
   sd.MaxLOD = D3D11_FLOAT32_MAX;
   ID3D11SamplerState *samp = NULL;
   hr = dev->lpVtbl->CreateSamplerState(dev, &sd, &samp);
   ok = SUCCEEDED(hr) && samp != NULL;
   if (!ok) {
      printf("    sample    : CreateSamplerState failed, hr=0x%08lx\n", (unsigned long)hr);
      srv->lpVtbl->Release(srv);
      tex->lpVtbl->Release(tex);
      return 0;
   }
   kit_bind(kit);
   ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, &srv);
   ctx->lpVtbl->PSSetSamplers(ctx, 0, 1, &samp);
   ctx->lpVtbl->Draw(ctx, 3, 0);
   unsigned w = 0, h = 0;
   unsigned char *img = snap(dev, ctx, kit->rt, 4, &w, &h);
   ok = img != NULL;
   if (ok) {
      for (unsigned j = 0; j < TEX_SIZE && ok; j++) {
         for (unsigned i = 0; i < TEX_SIZE && ok; i++) {
            float c[4] = { i * 0.25f, j * 0.25f, (float)((i + j) & 3) * 0.25f, (float)((i + 2 * j) & 7) / 8.0f };
            unsigned char want[4];
            exp_sample(kind, c, want);
            unsigned x = (RT_SIZE / TEX_SIZE) * i + RT_SIZE / TEX_SIZE / 2;
            unsigned y = (RT_SIZE / TEX_SIZE) * j + RT_SIZE / TEX_SIZE / 2;
            const unsigned char *px = img + (size_t)(y * w + x) * 4;
            if (tol_bad(K_RGBA8, 4, px, want)) {
               bad_px("sample", x, y, 4, px, want);
               ok = 0;
            }
         }
      }
   }
   if (ok) {
      printf("    sample    : PASS (4x4 pattern -> point sample -> R8G8B8A8 RT)\n");
   }
   free(img);
   samp->lpVtbl->Release(samp);
   srv->lpVtbl->Release(srv);
   tex->lpVtbl->Release(tex);
   return ok;
}

static void
run_smoke(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   kit_t kit;
   int kit_ok = kit_ready(&kit, dev, ctx);
   if (kit_ok < 0) {
      printf("sample kit creation failed (RT/rasterizer); smoke needs it\n");
   } else if (kit_ok == 0) {
      printf("NOTE: shaders unavailable (d3dcompiler_47.dll); sampling items will SKIP\n");
   }
   for (size_t i = 0; i < sizeof(g_key) / sizeof(g_key[0]); i++) {
      DXGI_FORMAT fmt = g_key[i].fmt;
      int kind = g_key[i].kind;
      unsigned bpp = g_key[i].bpp;
      const char *name = NULL;
      for (size_t j = 0; j < sizeof(g_dxgi) / sizeof(g_dxgi[0]); j++) {
         if (g_dxgi[j].v == (unsigned)fmt) {
            name = g_dxgi[j].n;
            break;
         }
      }
      char full[64];
      snprintf(full, sizeof(full), "DXGI_FORMAT_%s", name ? name : "?");
      UINT sup = 0;
      HRESULT hr = dev->lpVtbl->CheckFormatSupport(dev, fmt, &sup);
      if (FAILED(hr)) {
         sup = 0;
      }
      char bits[600];
      support_names(sup, bits, sizeof(bits));
      printf("FMT %3u %-44s support=0x%08x %s\n", (unsigned)fmt, name ? name : "?", sup, bits);
      if ((sup & (D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE)) == 0) {
         count_skip(full, "no RENDER_TARGET / SHADER_SAMPLE reported; see list-mode diff");
         continue;
      }
      if ((sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) && kit_ok != 1) {
         count_skip(full, kit_ok < 0 ? "sample kit unavailable" : "no d3dcompiler_47.dll");
         continue;
      }
      int ok = 1;
      if (sup & D3D11_FORMAT_SUPPORT_RENDER_TARGET) {
         ok = rt_smoke(dev, ctx, fmt, kind, bpp) && ok;
      }
      if (ok && (sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE)) {
         ok = sample_smoke(dev, ctx, fmt, kind, bpp, &kit) && ok;
      }
      count(ok, full);
   }
   if (kit_ok == 1) {
      kit_free(&kit);
   }
}

/* ---- 用法 / 主流程（d3d11probe 口径） ---------------------------------------------------------------- */
static void
usage(void)
{
   printf("fmtprobe %s\n"
          "usage: fmtprobe [-luid <hi>:<lo>] [-fl <11_1|11_0|10_1|10_0>] [-smoke] [-t <timeout ms>] [-h]\n"
          "  -luid   pick the adapter by LUID (hex, optional 0x, e.g. 0:9e2d); default: adapter type first\n"
"          (indirect display devices and adapters without render support are excluded), then\n"
"          Description contains RK3588 and VendorId=0x50434b52; the lowest index wins\n"
          "  -fl     highest feature level to try (default 11_1, then down to 10_0). CheckFormatSupport answers\n"
          "          per device FL: take the reference table with -fl 10_0 to diff against a 10_0 device\n"
          "  (none)  list mode: one FMT line per named DXGI format with CheckFormatSupport bits by name and\n"
          "          CheckMultisampleQualityLevels for 1/2/4/8; `grep '^FMT '` output diffs line-by-line against\n"
          "          the WARP table (board criterion, S8-25)\n"
          "  -smoke  smoke mode: for the 9 key formats (B8G8R8A8/R8G8B8A8 UNORM+SRGB, RGBA16F, RGB10A2,\n"
          "          A8, R8, R8G8) test what is reported: RENDER_TARGET -> 64x64 clear + staging readback compare;\n"
          "          SHADER_SAMPLE -> 4x4 pattern point-sampled into an RGBA8 RT + readback compare.\n"
          "          One TEST <format> PASS/FAIL line each; unreported-capability or no-compiler cases SKIP.\n"
          "  -t      watchdog timeout in ms (default %u)\n"
          "exit: 0 pass, 1 judged FAIL, 2 no adapter selected, 3 DXGI factory, 4 TIMEOUT, 10 abort(), 64 usage,\n"
          "      0xC0000005 etc = crash (CRASH block)\n",
          PROBE_VERSION, g_timeout_ms);
}

static void
wdesc_to_utf8(const WCHAR *w, char *out, size_t cap)
{
   int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap - 1, NULL, NULL);
   if (n <= 0) {
      out[0] = 0;
   }
}

/* 缺省选适配器用的适配器信息（DXGI 枚举出来的）。 */
typedef struct {
   char desc[160];
   UINT vendor;
   UINT luid_high;
   UINT luid_low;
   UINT type_bits;    /* D3DKMT_ADAPTERTYPE 的位 */
   int type_ok;       /* 类型查询是否成功 */
   ULONG type_status; /* 失败时的状态码 */
} pick_adapter;

/* 查适配器类型（D3DKMT_ADAPTERTYPE）；成功返回 0 并给出类型位，失败返回状态码。
 * 查不到不排除该适配器，只把状态码带出去打一行原因。 */
static ULONG
pick_adapter_type(LUID luid, UINT *bits)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   const NTSTATUS st = D3DKMTOpenAdapterFromLuid(&oa);
   if (st != 0) {
      return (ULONG)st;
   }
   D3DKMT_ADAPTERTYPE at;
   memset(&at, 0, sizeof(at));
   D3DKMT_QUERYADAPTERINFO q;
   memset(&q, 0, sizeof(q));
   q.hAdapter = oa.hAdapter;
   q.Type = KMTQAITYPE_ADAPTERTYPE;
   q.pPrivateDriverData = &at;
   q.PrivateDriverDataSize = (UINT)sizeof(at);
   const NTSTATUS st_at = D3DKMTQueryAdapterInfo(&q);
   D3DKMT_CLOSEADAPTER ca;
   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   D3DKMTCloseAdapter(&ca);
   if (st_at != 0) {
      return (ULONG)st_at;
   }
   *bits = at.Value;
   return 0;
}

/* 按公共规则选适配器并打原因行；返回选中的序号（没有候选是 -1）。
 * 公共规则在 tests\common\adapterpick.h：间接显示设备与不支持渲染的排除；名字含
 * RK3588 且 VendorId=0x50434b52 的候选，多个时取序号最小的。
 * 同一理由只写一遍，后面的只写计数（写明跟哪个适配器同理由）。 */
static int
pick_select_adapter(const pick_adapter *list, int n)
{
   adpick_adapter in[ADPICK_MAX_ADAPTERS];
   adpick_result res;
   int i;
   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      in[i].desc = list[i].desc;
      in[i].vendor_id = list[i].vendor;
      in[i].luid_high = list[i].luid_high;
      in[i].luid_low = list[i].luid_low;
      in[i].type_bits = list[i].type_bits;
      in[i].type_query_ok = list[i].type_ok;
      in[i].type_query_status = list[i].type_status;
   }
   adpick_select(in, n, &res);
   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      const char *kind = (i == res.chosen) ? "SELECT"
                         : (res.reason[i] == ADPICK_R_CANDIDATE) ? "NOTE" : "EXCLUDE";
      char tbuf[16];
      if (list[i].type_ok) {
         snprintf(tbuf, sizeof(tbuf), "0x%04x", list[i].type_bits);
      } else {
         snprintf(tbuf, sizeof(tbuf), "?");
      }
      if (res.repeat[i] == 1) {
         printf("    %s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=%s\n", kind, i, list[i].desc,
                list[i].luid_high, list[i].luid_low, tbuf, adpick_reason_text(res.reason[i], list[i].type_ok));
      } else {
         printf("    %s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=same as adapter[%d] (%d)\n", kind, i,
                list[i].desc, list[i].luid_high, list[i].luid_low, tbuf, res.first_of_reason[i], res.repeat[i]);
      }
      if (!list[i].type_ok) {
         printf("    NOTE adapter[%d]: \"%s\" luid=0x%08x:0x%08x adapter type query failed 0x%08lx\n", i,
                list[i].desc, list[i].luid_high, list[i].luid_low, (unsigned long)list[i].type_status);
      }
   }
   return res.chosen;
}

int
main(int argc, char **argv)
{
   LUID want_luid;
   int have_luid = 0;
   const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                     D3D_FEATURE_LEVEL_10_0 };
   const char *got_fl = "none";
   int fl_first = 0; /* -fl：从 fls[fl_first] 起往下试 */
   int exit_code = EXIT_PASS;

   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
   SetUnhandledExceptionFilter(crash_filter);
   signal(SIGABRT, on_abort);
   QueryPerformanceFrequency(&g_qpf);
   QueryPerformanceCounter(&g_qpc0);

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-luid") == 0 && i + 1 < argc) {
         unsigned long long hi = 0, lo = 0;
         if (sscanf(argv[++i], "%llx:%llx", &hi, &lo) == 2) {
            want_luid.HighPart = (LONG)hi;
            want_luid.LowPart = (DWORD)lo;
            have_luid = 1;
         } else {
            usage();
            return EXIT_USAGE;
         }
      } else if (strcmp(a, "-fl") == 0 && i + 1 < argc) {
         const char *want = argv[++i];
         fl_first = -1;
         for (int k = 0; k < (int)(sizeof(fls) / sizeof(fls[0])); k++) {
            if (strcmp(want, fl_name(fls[k])) == 0) {
               fl_first = k;
               break;
            }
         }
         if (fl_first < 0) {
            usage();
            return EXIT_USAGE;
         }
      } else if (strcmp(a, "-smoke") == 0) {
         g_smoke = 1;
      } else if (strcmp(a, "-t") == 0 && i + 1 < argc) {
         g_timeout_ms = (uint32_t)strtoul(argv[++i], NULL, 10);
         if (g_timeout_ms == 0) {
            usage();
            return EXIT_USAGE;
         }
      } else if (strcmp(a, "-h") == 0) {
         usage();
         return 0;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }

   CreateThread(NULL, 0, watchdog, NULL, 0, NULL);
   printf("fmtprobe %s, mode %s, timeout %u ms%s, max FL %s\n", PROBE_VERSION, g_smoke ? "smoke" : "list",
          g_timeout_ms, have_luid ? ", -luid" : "", fl_name(fls[fl_first]));

   step_begin("CreateDXGIFactory1");
   IDXGIFactory1 *factory = NULL;
   HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr) || !factory) {
      step_fail("CreateDXGIFactory1 failed");
      result(EXIT_DXGI, "none");
      return EXIT_DXGI;
   }
   step_ok();

   step_begin("EnumAdapters1");
   IDXGIAdapter1 *adapters[16];
   DXGI_ADAPTER_DESC1 descs[16];
   char names[16][160];
   pick_adapter picks[16];
   int n_adapters = 0;
   int sel = -1;
   for (int i = 0; i < 16; i++) {
      IDXGIAdapter1 *ad = NULL;
      if (factory->lpVtbl->EnumAdapters1(factory, i, &ad) != S_OK || !ad) {
         break;
      }
      adapters[n_adapters] = ad;
      memset(&descs[n_adapters], 0, sizeof(descs[0]));
      ad->lpVtbl->GetDesc1(ad, &descs[n_adapters]);
      wdesc_to_utf8(descs[n_adapters].Description, names[n_adapters], sizeof(names[0]));
      UINT64 vmem = descs[n_adapters].DedicatedVideoMemory;
      printf("\n    adapter[%d]: \"%s\" vendor=0x%04x device=0x%04x luid=0x%08x:0x%08x vmem=%llu MiB\n", n_adapters,
             names[n_adapters], descs[n_adapters].VendorId, descs[n_adapters].DeviceId,
             (unsigned)descs[n_adapters].AdapterLuid.HighPart, (unsigned)descs[n_adapters].AdapterLuid.LowPart,
             (unsigned long long)(vmem >> 20));
      /* 缺省选适配器要先看适配器类型（排除间接显示设备），先把类型查出来。
       * 给了 -luid 时不走排除规则，也就不查类型（行为不变）。 */
      memset(&picks[n_adapters], 0, sizeof(picks[0]));
      snprintf(picks[n_adapters].desc, sizeof(picks[0].desc), "%s", names[n_adapters]);
      picks[n_adapters].vendor = descs[n_adapters].VendorId;
      picks[n_adapters].luid_high = (UINT)descs[n_adapters].AdapterLuid.HighPart;
      picks[n_adapters].luid_low = (UINT)descs[n_adapters].AdapterLuid.LowPart;
      if (!have_luid) {
         const ULONG st_type = pick_adapter_type(descs[n_adapters].AdapterLuid, &picks[n_adapters].type_bits);
         picks[n_adapters].type_ok = (st_type == 0);
         picks[n_adapters].type_status = st_type;
      }
      if (have_luid) {
         if (descs[n_adapters].AdapterLuid.HighPart == want_luid.HighPart &&
             descs[n_adapters].AdapterLuid.LowPart == want_luid.LowPart) {
            sel = n_adapters;
         }
      }
      n_adapters++;
   }
   printf("\n");
   if (n_adapters == 0) {
      step_fail("EnumAdapters1 returned no adapters");
   } else {
      step_ok();
   }

   /* 缺省选适配器——按适配器类型排除间接显示设备与不支持渲染的，再按
    * 名字含 RK3588 且 VendorId=0x50434b52 选；多个时取序号最小的，其余打 NOTE。
    * 规则在 tests\common\adapterpick.h。 */
   if (!have_luid && n_adapters > 0) {
      sel = pick_select_adapter(picks, n_adapters);
   }

   if (sel < 0) {
      count(0, "adapter_select");
      snprintf(g_adapter, sizeof(g_adapter), "(none)");
      result(EXIT_NO_ADAPTER, "none");
      return EXIT_NO_ADAPTER;
   }

   snprintf(g_adapter, sizeof(g_adapter), "%s", names[sel]);
   count(1, "adapter_select");

   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   for (int i = fl_first; i < (int)(sizeof(fls) / sizeof(fls[0])); i++) {
      step_begin("D3D11CreateDevice");
      printf("(FL %s) ", fl_name(fls[i]));
      ID3D11Device *d = NULL;
      ID3D11DeviceContext *c = NULL;
      D3D_FEATURE_LEVEL got = 0;
      hr = D3D11CreateDevice((IDXGIAdapter *)adapters[sel], D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[i], 1,
                             D3D11_SDK_VERSION, &d, &got, &c);
      printf("FL %s -> hr=0x%08lx\n", fl_name(fls[i]), (unsigned long)hr);
      if (SUCCEEDED(hr) && d) {
         dev = d;
         ctx = c;
         got_fl = fl_name(got);
         step_ok();
         break;
      }
      printf("[%10.3f ms] %-34s      (rejected)\n", now_ms(), "");
   }
   count(dev != NULL, "device_created");

   if (dev) {
      if (g_smoke) {
         run_smoke(dev, ctx);
      } else {
         run_list(dev);
      }
      ctx->lpVtbl->Release(ctx);
      dev->lpVtbl->Release(dev);
   }

   for (int i = 0; i < n_adapters; i++) {
      adapters[i]->lpVtbl->Release(adapters[i]);
   }
   factory->lpVtbl->Release(factory);

   if (g_fail) {
      exit_code = EXIT_FAIL;
   }
   result(exit_code, got_fl);
   return exit_code;
}
