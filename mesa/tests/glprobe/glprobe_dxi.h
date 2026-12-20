/*
 * gpu-win/mesa/tests/glprobe/glprobe_dxi.h：glprobe -dxi 的 D3D11 互操作测试。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：GL-ZINK-DXI
 *
 * 十个子测试覆盖 WGL_NV_DX_interop / WGL_NV_DX_interop2 的三条路线：
 *   零拷贝（zero-copy）  dxi_tex_nthandle（SHARED_NTHANDLE 的 NT 句柄）
 *                        dxi_tex_kmt（SHARED 的全局句柄）
 *                        dxi_d3d10（D3D10 设备的共享二维纹理）
 *   副本（copy）         dxi_tex_plain（不带共享标志的二维纹理）
 *                        dxi_rb_backbuffer（交换链后备缓冲注册为渲染缓冲）
 *                        dxi_cube（立方体纹理）
 *                        dxi_array（四层二维数组）
 *                        dxi_write_discard（WRITE_DISCARD 只写左半）
 *   暂存（staging）      dxi_buffer（4096 字节缓冲）
 *                        dxi_tex3d（16×16×4 三维纹理）
 *
 * 每个子测试的往返：D3D 写图样甲 → 锁定 → GL 读回逐像素比对 → GL 写图样乙 → 解锁 →
 * D3D 读回逐像素比对。dxi_write_discard 例外：GL 只清左半，不做 D3D → GL 的读回，解锁后
 * D3D 只比左半。二维类的图样是 64×64 的四色象限；立方体六个面各一个纯色，GL 按
 * 六个方向采样；缓冲与三维纹理各有逐处的图样（见各子测试的注释）。
 *
 * 环境行 GLP-DXENV 与扩展检查先于全部子测试打印，字段见 dxi_print_env。扩展串里没有
 * WGL_NV_DX_interop 或 WGL_NV_DX_interop2 时整组 SKIP，原因 no_extension。
 *
 * D3D11、DXGI 与 D3D10 的入口都在运行时经 LoadLibraryA 取，不链它们的导入库（程序的
 * 导入表只有 opengl32、gdi32、user32、KERNEL32 与 UCRT）。D3DKMT 的适配器类型查询由
 * gdi32 提供，与其它探针相同。
 *
 * 只建隐藏窗口、只画进帧缓冲对象或离屏纹理；交换链只建不 Present，屏幕上不出现任何画面。
 *
 * 适配器：设备与 GL 必须在同一适配器上。探针按 tests\common\adapterpick.h 的公共规则先挑
 * （开发板上是 RK3588 的 GPU 适配器），其余适配器按序号跟在后面；逐个建设备并调
 * wglDXOpenDeviceNV，第一个返回非空的留下。别的适配器上的设备按规范返回
 * ERROR_NOT_SUPPORTED，因此这条路同时验证了 LUID 对照。
 */
#ifndef GLPROBE_DXI_H
#define GLPROBE_DXI_H

#include <windows.h>

#include <initguid.h> /* 以下头的 GUID 在本文件定义，不链 uuid.lib */
#include <dxgi.h>
#include <dxgi1_2.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <d3d11_4.h>
#include <d3d10_1.h>
#include <d3dkmthk.h>

#include <GL/gl.h>
#include <GL/wglext.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "glprobe_tess.h"
#include "../common/adapterpick.h"

/* ---- 图样与尺寸 ---------------------------------------------------------------- */

/* 二维类图样的边长：四个象限各 32×32。 */
#define GLPROBE_DXI_SIZE 64

/* 读回比对的每通道容差。清屏与直接读回逐位相同，采样路径的过滤器取 NEAREST。 */
#define GLPROBE_DXI_TOL 1

/* 缓冲测试的字节数（4096 字节，正好 4 KiB，逐字节可分辨）。 */
#define GLPROBE_DXI_BUFFER_BYTES 4096

/* 三维纹理的尺寸与数组纹理的层数。 */
#define GLPROBE_DXI_3D_W 16
#define GLPROBE_DXI_3D_H 16
#define GLPROBE_DXI_3D_D 4
#define GLPROBE_DXI_ARRAY_LAYERS 4

/* 一次最多看多少个适配器（与公共选法一致）。 */
#define DXI_MAX_ADAPTERS ADPICK_MAX_ADAPTERS

/* 十个子测试的名字，按执行次序；整组跳过或整组失败时按这个表逐行打印。 */
#define DXI_CASE_COUNT 10

static const char *const glp_dxi_cases[DXI_CASE_COUNT] = {
   "dxi_tex_nthandle", "dxi_tex_kmt", "dxi_tex_plain", "dxi_rb_backbuffer", "dxi_cube",
   "dxi_array",        "dxi_buffer",  "dxi_tex3d",   "dxi_write_discard", "dxi_d3d10",
};

/*
 * 两份四色象限图样，颜色按 GL 的坐标（左下、右下、左上、右上）给出。甲是 D3D 先写的，
 * 乙是 GL 写完给 D3D 读回比的。两份之中任意两个象限的颜色都不同，路线走错或没写进去
 * 都会落在比对里。
 */
static const unsigned char glp_dxi_pat_a[4][3] = {
   {255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0},
};

static const unsigned char glp_dxi_pat_b[4][3] = {
   {0, 128, 255}, {255, 0, 255}, {255, 255, 255}, {0, 255, 255},
};

/* 后备缓冲子测试里 GL 清成的绿色。与两份图样里的颜色都不同，避免把"没写"当成"写对了"。 */
static const unsigned char glp_dxi_green[3] = {0, 192, 32};

/* 立方体六个面的纯色（面序 +X、-X、+Y、-Y、+Z、-Z，D3D 与 GL 的枚举次序相同）。 */
static const unsigned char glp_dxi_cube_a[6][3] = {
   {255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {255, 0, 255}, {0, 255, 255},
};

static const unsigned char glp_dxi_cube_b[6][3] = {
   {128, 0, 0}, {0, 128, 0}, {0, 0, 128}, {128, 128, 0}, {128, 0, 128}, {0, 128, 128},
};

/* 立方体采样的六个方向：+X、-X、+Y、-Y、+Z、-Z，与面的次序对应。 */
static const float glp_dxi_cube_dir[6][3] = {
   {1.0f, 0.0f, 0.0f},  {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
   {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f},  {0.0f, 0.0f, -1.0f},
};

/*
 * 三维纹理的逐纹素图样，坐标是 GL 的 (x, y, z)。甲的三个通道各编一个坐标：红编 x、绿编
 * y、蓝编 z，1024 个纹素的颜色互不相同；乙用 255 减去同一编码，两套也互不相同。
 */
static void
dxi_3d_color(int pat, unsigned x, unsigned y, unsigned z, unsigned char rgba[4])
{
   rgba[0] = (unsigned char)(pat == 0 ? x * 16u : 255u - x * 16u);
   rgba[1] = (unsigned char)(pat == 0 ? y * 16u : y * 16u + 15u);
   rgba[2] = (unsigned char)(pat == 0 ? z * 64u : 255u - z * 64u);
   rgba[3] = 255;
}

/* 缓冲测试的逐字节图样：甲按序号取低 8 位，乙把它按位取反再异或 0xa5。 */
static unsigned char
dxi_buffer_byte(int pat, unsigned i)
{
   const unsigned b = i & 0xffu;

   return (unsigned char)(pat == 0 ? b : (0xa5u ^ (b ^ 0xffu)));
}

/* ---- 两份图样的填充与比对 ------------------------------------------------------- */

/*
 * 把四色象限图样填进一份 RGBA 缓冲。缓冲按纹理的行序写：第 0 行是纹理的第一行，也就是
 * D3D 子资源的第一行；GL 的帧缓冲坐标与纹理行序一致（glReadPixels 的 y=0 就是纹理的
 * 第 0 行），因此两边读到的是同一行，不需要翻转。
 */
static void
dxi_fill_quadrants(unsigned char *buf, unsigned w, unsigned h, int pat)
{
   unsigned x, y;

   for (y = 0; y < h; y++) {
      for (x = 0; x < w; x++) {
         const unsigned q = ((y >= h / 2) ? 2u : 0u) | ((x >= w / 2) ? 1u : 0u);
         const unsigned char *c = (pat == 0) ? glp_dxi_pat_a[q] : glp_dxi_pat_b[q];
         unsigned char *p = buf + ((size_t)y * w + x) * 4;

         p[0] = c[0];
         p[1] = c[1];
         p[2] = c[2];
         p[3] = 255;
      }
   }
}

/* 把单一颜色填进一份 RGBA 缓冲（D3D 的行序，颜色与行序无关）。 */
static void
dxi_fill_solid(unsigned char *buf, unsigned w, unsigned h, const unsigned char c[3])
{
   unsigned i;

   for (i = 0; i < w * h; i++) {
      unsigned char *p = buf + (size_t)i * 4;

      p[0] = c[0];
      p[1] = c[1];
      p[2] = c[2];
      p[3] = 255;
   }
}

/* 一份读回的像素是否在容差内等于期望颜色。 */
static int
dxi_pixel_near(const unsigned char *got, const unsigned char want[3])
{
   int i;

   for (i = 0; i < 3; i++) {
      if (abs((int)got[i] - (int)want[i]) > GLPROBE_DXI_TOL)
         return 0;
   }
   return 1;
}

/* 比对失败时打印首个坏像素：坐标、读回值与期望值。 */
static void
dxi_report_bad(const char *name, unsigned x, unsigned row, const unsigned char *got,
               const unsigned char want[3])
{
   printf("GLP-DXI-ITEM name=%s mismatch px=(%u,%u) got=%u,%u,%u,%u want=%u,%u,%u\n", name, x, row,
          got[0], got[1], got[2], got[3], want[0], want[1], want[2]);
}

/*
 * 逐像素比对四色象限图样，相同返回 1。缓冲的第 0 行是纹理的第一行：D3D 的子资源与
 * glReadPixels 都从这一行开始，两边的行号直接对应。
 */
static int
dxi_check_quadrants(const unsigned char *buf, unsigned w, unsigned h, int pat, const char *name)
{
   unsigned x, row;

   for (row = 0; row < h; row++) {
      for (x = 0; x < w; x++) {
         const unsigned q = ((row >= h / 2) ? 2u : 0u) | ((x >= w / 2) ? 1u : 0u);
         const unsigned char *c = (pat == 0) ? glp_dxi_pat_a[q] : glp_dxi_pat_b[q];
         const unsigned char *p = buf + ((size_t)row * w + x) * 4;

         if (!dxi_pixel_near(p, c)) {
            dxi_report_bad(name, x, row, p, c);
            return 0;
         }
      }
   }
   return 1;
}

/* 逐像素比对一种纯色，相同返回 1（纯色与行序无关）。 */
static int
dxi_check_solid(const unsigned char *buf, unsigned w, unsigned h, const unsigned char c[3],
                const char *name)
{
   unsigned x, row;

   for (row = 0; row < h; row++) {
      for (x = 0; x < w; x++) {
         const unsigned char *p = buf + ((size_t)row * w + x) * 4;

         if (!dxi_pixel_near(p, c)) {
            dxi_report_bad(name, x, row, p, c);
            return 0;
         }
      }
   }
   return 1;
}

/* ---- 互操作入口与 GL 入口 ------------------------------------------------------- */

/* 8 个 WGL_NV_DX_interop 入口。它们不进 DLL 的导出表，经 wglGetProcAddress 取。 */
typedef struct {
   PFNWGLDXSETRESOURCESHAREHANDLENVPROC SetResourceShareHandle;
   PFNWGLDXOPENDEVICENVPROC OpenDevice;
   PFNWGLDXCLOSEDEVICENVPROC CloseDevice;
   PFNWGLDXREGISTEROBJECTNVPROC RegisterObject;
   PFNWGLDXUNREGISTEROBJECTNVPROC UnregisterObject;
   PFNWGLDXOBJECTACCESSNVPROC ObjectAccess;
   PFNWGLDXLOCKOBJECTSNVPROC LockObjects;
   PFNWGLDXUNLOCKOBJECTSNVPROC UnlockObjects;
} glprobe_dxi_nv;

/* 本组另外要用的 GL 入口。其余（着色器、帧缓冲、缓冲、查询）用 glprobe_gl 的。 */
typedef struct {
   PFNGLFRAMEBUFFERTEXTURELAYERPROC FramebufferTextureLayer;
   PFNGLFRAMEBUFFERRENDERBUFFERPROC FramebufferRenderbuffer;
   PFNGLTEXSUBIMAGE3DPROC TexSubImage3D;
   PFNGLBUFFERSUBDATAPROC BufferSubData;
   PFNGLUNIFORM3FVPROC Uniform3fv;
   PFNGLACTIVETEXTUREPROC ActiveTexture;
   PFNGLUNIFORM1IPROC Uniform1i;
   PFNGLGETBUFFERSUBDATAPROC GetBufferSubData;
   PFNGLGENRENDERBUFFERSPROC GenRenderbuffers;
   PFNGLDELETERENDERBUFFERSPROC DeleteRenderbuffers;
} glprobe_dxi_gl;

#define DXI_GL_LOAD(type, field, name)                                              \
   do {                                                                             \
      dgl->field = (type)(void *)wglGetProcAddress(name);                           \
      if (dgl->field == NULL) {                                                     \
         printf("GLP-PROC missing=%s\n", name);                                     \
         missing++;                                                                 \
      }                                                                             \
   } while (0)

/* 取本组另外要用的 GL 入口，返回取不到的个数（每个已打印一行原因）。 */
static int
dxi_gl_load(glprobe_dxi_gl *dgl)
{
   int missing = 0;

   memset(dgl, 0, sizeof(*dgl));
   DXI_GL_LOAD(PFNGLFRAMEBUFFERTEXTURELAYERPROC, FramebufferTextureLayer,
               "glFramebufferTextureLayer");
   DXI_GL_LOAD(PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer,
               "glFramebufferRenderbuffer");
   DXI_GL_LOAD(PFNGLTEXSUBIMAGE3DPROC, TexSubImage3D, "glTexSubImage3D");
   DXI_GL_LOAD(PFNGLBUFFERSUBDATAPROC, BufferSubData, "glBufferSubData");
   DXI_GL_LOAD(PFNGLUNIFORM3FVPROC, Uniform3fv, "glUniform3fv");
   DXI_GL_LOAD(PFNGLACTIVETEXTUREPROC, ActiveTexture, "glActiveTexture");
   DXI_GL_LOAD(PFNGLUNIFORM1IPROC, Uniform1i, "glUniform1i");
   DXI_GL_LOAD(PFNGLGETBUFFERSUBDATAPROC, GetBufferSubData, "glGetBufferSubData");
   DXI_GL_LOAD(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers, "glGenRenderbuffers");
   DXI_GL_LOAD(PFNGLDELETERENDERBUFFERSPROC, DeleteRenderbuffers, "glDeleteRenderbuffers");
   return missing;
}

#define DXI_NV_LOAD(type, field, name)                                              \
   do {                                                                             \
      nv->field = (type)(void *)wglGetProcAddress(name);                            \
      if (nv->field == NULL) {                                                      \
         printf("GLP-PROC missing=%s\n", name);                                     \
         missing++;                                                                 \
      }                                                                             \
   } while (0)

/* 取 8 个互操作入口，返回取不到的个数（每个已打印一行原因）。 */
static int
dxi_nv_load(glprobe_dxi_nv *nv)
{
   int missing = 0;

   memset(nv, 0, sizeof(*nv));
   DXI_NV_LOAD(PFNWGLDXSETRESOURCESHAREHANDLENVPROC, SetResourceShareHandle,
               "wglDXSetResourceShareHandleNV");
   DXI_NV_LOAD(PFNWGLDXOPENDEVICENVPROC, OpenDevice, "wglDXOpenDeviceNV");
   DXI_NV_LOAD(PFNWGLDXCLOSEDEVICENVPROC, CloseDevice, "wglDXCloseDeviceNV");
   DXI_NV_LOAD(PFNWGLDXREGISTEROBJECTNVPROC, RegisterObject, "wglDXRegisterObjectNV");
   DXI_NV_LOAD(PFNWGLDXUNREGISTEROBJECTNVPROC, UnregisterObject, "wglDXUnregisterObjectNV");
   DXI_NV_LOAD(PFNWGLDXOBJECTACCESSNVPROC, ObjectAccess, "wglDXObjectAccessNV");
   DXI_NV_LOAD(PFNWGLDXLOCKOBJECTSNVPROC, LockObjects, "wglDXLockObjectsNV");
   DXI_NV_LOAD(PFNWGLDXUNLOCKOBJECTSNVPROC, UnlockObjects, "wglDXUnlockObjectsNV");
   return missing;
}

/* 当前上下文的 WGL 扩展串：先取 ARB 版本，取不到时退回 EXT 版本，都取不到返回 NULL。 */
static const char *
dxi_wgl_extensions(HDC hdc)
{
   PFNWGLGETEXTENSIONSSTRINGARBPROC arb =
      (PFNWGLGETEXTENSIONSSTRINGARBPROC)(void *)wglGetProcAddress("wglGetExtensionsStringARB");

   if (arb != NULL) {
      const char *s = arb(hdc);

      if (s != NULL)
         return s;
   }
   {
      PFNWGLGETEXTENSIONSSTRINGEXTPROC ext =
         (PFNWGLGETEXTENSIONSSTRINGEXTPROC)(void *)wglGetProcAddress("wglGetExtensionsStringEXT");

      if (ext != NULL) {
         const char *s = ext();

         if (s != NULL)
            return s;
      }
   }
   return NULL;
}

/* 规范列出的错误码的名字。只用于打印，认不出的写 unknown。 */
static const char *
dxi_wgl_error_text(DWORD gle)
{
   switch (gle) {
   case ERROR_SUCCESS:
      return "ERROR_SUCCESS";
   case ERROR_INVALID_HANDLE:
      return "ERROR_INVALID_HANDLE";
   case ERROR_INVALID_DATA:
      return "ERROR_INVALID_DATA";
   case ERROR_OPEN_FAILED:
      return "ERROR_OPEN_FAILED";
   case ERROR_NOT_SUPPORTED:
      return "ERROR_NOT_SUPPORTED";
   case ERROR_BUSY:
      return "ERROR_BUSY";
   case ERROR_LOCK_FAILED:
      return "ERROR_LOCK_FAILED";
   case ERROR_NOT_LOCKED:
      return "ERROR_NOT_LOCKED";
   default:
      return "unknown";
   }
}

/* ---- 适配器与设备 --------------------------------------------------------------- */

/* 一台适配器与一个运行时的入口。 */
typedef struct {
   HMODULE d3d11;
   HMODULE d3d10_1;
   HMODULE dxgi;
} dxi_modules;

typedef HRESULT(WINAPI *dxi_pfn_create_device)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                               const D3D_FEATURE_LEVEL *, UINT, UINT,
                                               ID3D11Device **, D3D_FEATURE_LEVEL *,
                                               ID3D11DeviceContext **);

typedef HRESULT(WINAPI *dxi_pfn_create_device10_1)(IDXGIAdapter *, D3D10_DRIVER_TYPE, HMODULE, UINT,
                                                   D3D10_FEATURE_LEVEL1, UINT, ID3D10Device1 **);

typedef HRESULT(WINAPI *dxi_pfn_create_factory1)(REFIID, void **);

/* 一台 DXGI 适配器与它的选法信息。 */
typedef struct {
   IDXGIAdapter1 *ad;
   char desc[160];
   UINT vendor;
   LUID luid;
   UINT type_bits;
   int type_ok;
   ULONG type_status;
} dxi_adapter;

/* 整组共用的状态。 */
typedef struct {
   glprobe_gl gl;
   glprobe_dxi_gl dgl;
   glprobe_dxi_nv nv;
   dxi_modules mods;
   IDXGIFactory1 *factory;
   ID3D11Device *dev;
   ID3D11DeviceContext *ctx;
   IDXGIAdapter1 *ad; /* 设备所在的适配器；由 dxi_case_d3d10 再建一台 D3D10 设备用 */
   HANDLE idev;       /* wglDXOpenDeviceNV 返回的互操作设备 */
   LUID luid;
   HWND hwnd;
   IDXGISwapChain *swapchain;
   ID3D11Texture2D *backbuffer;
   GLuint fbo;
   int *pass;
   int *fail;
} dxi_state;

/* 一个子测试的 TEST 行。被跳过的项不经过这里，不计 pass 与 fail。 */
static void
dxi_test(dxi_state *s, const char *name, int ok, const char *reason)
{
   if (ok) {
      (*s->pass)++;
      printf("TEST %s PASS\n", name);
   } else {
      (*s->fail)++;
      printf("TEST %s FAIL reason=%s\n", name, reason != NULL ? reason : "mismatch");
   }
}

/* 前置条件不满足时记 FAIL 并返回。子测试里必须已有名为 name 的局部变量。 */
#define DXI_NEED(s, cond, why)                                                      \
   do {                                                                             \
      if (!(cond)) {                                                                \
         dxi_test((s), name, 0, (why));                                             \
         return;                                                                    \
      }                                                                             \
   } while (0)

/* 整组跳过：原因写在每行 reason= 之后，退出码不变。 */
static void
dxi_skip_all(const char *reason)
{
   int i;

   for (i = 0; i < DXI_CASE_COUNT; i++)
      printf("TEST %s SKIP reason=%s\n", glp_dxi_cases[i], reason);
}

/* 整组失败：环境不够、入口缺失等，每项各一行 FAIL。 */
static void
dxi_fail_all(const char *reason)
{
   int i;

   for (i = 0; i < DXI_CASE_COUNT; i++)
      printf("TEST %s FAIL reason=%s\n", glp_dxi_cases[i], reason);
}

/* 宽的适配器说明转 UTF-8；失败时写空串。 */
static void
dxi_utf8(const WCHAR *w, char *out, size_t cap)
{
   int n;

   if (cap == 0)
      return;
   out[0] = '\0';
   if (w == NULL)
      return;
   n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
   if (n <= 0)
      out[0] = '\0';
}

/* 查适配器类型（D3DKMT_ADAPTERTYPE）；成功返回 0 并给出类型位，失败返回状态码。 */
static ULONG
dxi_adapter_type(LUID luid, UINT *bits)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   D3DKMT_QUERYADAPTERINFO q;
   D3DKMT_ADAPTERTYPE at;
   D3DKMT_CLOSEADAPTER ca;
   NTSTATUS st;
   NTSTATUS st_at;

   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   st = D3DKMTOpenAdapterFromLuid(&oa);
   if (st != 0)
      return (ULONG)st;

   memset(&at, 0, sizeof(at));
   memset(&q, 0, sizeof(q));
   q.hAdapter = oa.hAdapter;
   q.Type = KMTQAITYPE_ADAPTERTYPE;
   q.pPrivateDriverData = &at;
   q.PrivateDriverDataSize = (UINT)sizeof(at);
   st_at = D3DKMTQueryAdapterInfo(&q);

   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   D3DKMTCloseAdapter(&ca);

   if (st_at != 0)
      return (ULONG)st_at;
   *bits = at.Value;
   return 0;
}

/*
 * 枚举适配器、查类型、按公共规则挑，并打印每台的理由（同一理由只写一遍，其后写计数）。
 * 返回枚举到的台数，*chosen 是公共规则选中的序号（没有候选时为 -1）。
 */
static int
dxi_enum_adapters(IDXGIFactory1 *factory, dxi_adapter *list, int *chosen)
{
   adpick_adapter in[ADPICK_MAX_ADAPTERS];
   adpick_result res;
   int n = 0;
   int i;

   for (i = 0; i < DXI_MAX_ADAPTERS; i++) {
      IDXGIAdapter1 *ad = NULL;
      DXGI_ADAPTER_DESC1 desc;
      HRESULT hr = factory->lpVtbl->EnumAdapters1(factory, (UINT)i, &ad);

      if (hr == DXGI_ERROR_NOT_FOUND)
         break;
      if (FAILED(hr) || ad == NULL) {
         printf("GLP-DXI-ITEM enumerate_adapters idx=%d hr=0x%08lx\n", i, (unsigned long)hr);
         break;
      }
      memset(&desc, 0, sizeof(desc));
      if (FAILED(ad->lpVtbl->GetDesc1(ad, &desc))) {
         ad->lpVtbl->Release(ad);
         break;
      }
      memset(&list[n], 0, sizeof(list[n]));
      list[n].ad = ad;
      dxi_utf8(desc.Description, list[n].desc, sizeof(list[n].desc));
      list[n].vendor = desc.VendorId;
      list[n].luid = desc.AdapterLuid;
      list[n].type_status = dxi_adapter_type(desc.AdapterLuid, &list[n].type_bits);
      list[n].type_ok = (list[n].type_status == 0);
      n++;
   }

   memset(in, 0, sizeof(in));
   for (i = 0; i < n; i++) {
      in[i].desc = list[i].desc;
      in[i].vendor_id = list[i].vendor;
      in[i].luid_high = (uint32_t)list[i].luid.HighPart;
      in[i].luid_low = list[i].luid.LowPart;
      in[i].type_bits = list[i].type_bits;
      in[i].type_query_ok = list[i].type_ok;
      in[i].type_query_status = list[i].type_status;
   }
   memset(&res, 0, sizeof(res));
   adpick_select(in, n, &res);

   for (i = 0; i < n; i++) {
      if (res.repeat[i] == 1) {
         printf("GLP-DXI-ITEM adapter[%d] desc=\"%s\" luid=0x%08x:0x%08x type=%s pick=%s\n", i,
                list[i].desc, (unsigned)list[i].luid.HighPart, (unsigned)list[i].luid.LowPart,
                list[i].type_ok ? "queried" : "unknown",
                adpick_reason_text(res.reason[i], list[i].type_ok));
      } else {
         printf("GLP-DXI-ITEM adapter[%d] desc=\"%s\" luid=0x%08x:0x%08x type=%s "
                "pick=same_as_adapter[%d](%d)\n",
                i, list[i].desc, (unsigned)list[i].luid.HighPart, (unsigned)list[i].luid.LowPart,
                list[i].type_ok ? "queried" : "unknown", res.first_of_reason[i], res.repeat[i]);
      }
      if (!list[i].type_ok) {
         printf("GLP-DXI-ITEM adapter[%d] adapter_type_query status=0x%08lx\n", i,
                (unsigned long)list[i].type_status);
      }
   }

   *chosen = res.chosen;
   return n;
}

/* 在一台适配器上建 D3D11 设备（FL 11_1 → 10_0 逐个试）。失败返回 NULL 并打印最后的 hr。 */
static ID3D11Device *
dxi_make_device(IDXGIAdapter1 *ad, dxi_pfn_create_device create, ID3D11DeviceContext **ctx_out)
{
   static const D3D_FEATURE_LEVEL fls[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                           D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
   HRESULT hr = E_FAIL;
   D3D_FEATURE_LEVEL got = 0;
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   size_t i;

   for (i = 0; i < sizeof(fls) / sizeof(fls[0]); i++) {
      dev = NULL;
      ctx = NULL;
      hr = create((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[i], 1,
                  D3D11_SDK_VERSION, &dev, &got, &ctx);
      if (SUCCEEDED(hr) && dev != NULL && ctx != NULL)
         break;
      if (dev != NULL)
         dev->lpVtbl->Release(dev);
      if (ctx != NULL)
         ctx->lpVtbl->Release(ctx);
      dev = NULL;
      ctx = NULL;
   }
   if (dev == NULL || ctx == NULL) {
      printf("GLP-DXI-ITEM create_device hr=0x%08lx feature_levels=4\n", (unsigned long)hr);
      return NULL;
   }
   printf("GLP-DXI-ITEM create_device fl=%u.%u\n", (unsigned)(got >> 12),
          (unsigned)((got >> 8) & 0xf));
   *ctx_out = ctx;
   return dev;
}

/* ---- D3D 一侧的填充与读回 ------------------------------------------------------- */

/* 建一张二维纹理（单采样、单 mip、USAGE_DEFAULT）。失败时打印 hr 并返回 NULL。 */
static ID3D11Texture2D *
dxi_make_tex2d(ID3D11Device *dev, unsigned w, unsigned h, unsigned layers, DXGI_FORMAT fmt,
               UINT bind, UINT misc)
{
   D3D11_TEXTURE2D_DESC td;
   ID3D11Texture2D *tex = NULL;
   HRESULT hr;

   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = 1;
   td.ArraySize = layers;
   td.Format = fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = bind;
   td.MiscFlags = misc;
   hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      printf("GLP-DXI-ITEM create_texture2d %ux%ux%u fmt=%u bind=0x%x misc=0x%x hr=0x%08lx\n", w,
             h, layers, (unsigned)fmt, bind, misc, (unsigned long)hr);
      return NULL;
   }
   return tex;
}

/* 填完 D3D 资源后核对设备仍可用。UpdateSubresource 与 CopyResource 没有返回值，失败
 * 只表现为设备被移除，所以这里查一次设备状态。 */
static int
dxi_device_ok(dxi_state *s)
{
   HRESULT hr = s->dev->lpVtbl->GetDeviceRemovedReason(s->dev);

   if (FAILED(hr)) {
      printf("GLP-DXI-ITEM device_removed_reason=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 用图样甲/乙填一张二维纹理（可能是数组）的每一层。返回 1 成功。 */
static int
dxi_d3d_fill_2d(dxi_state *s, ID3D11Texture2D *tex, int pat)
{
   D3D11_TEXTURE2D_DESC td;
   unsigned char *buf;
   UINT layer;

   tex->lpVtbl->GetDesc(tex, &td);
   buf = malloc((size_t)td.Width * td.Height * 4);
   if (buf == NULL) {
      printf("GLP-DXI-ITEM fill_texture2d out_of_memory bytes=%u\n", td.Width * td.Height * 4);
      return 0;
   }
   dxi_fill_quadrants(buf, td.Width, td.Height, pat);
   for (layer = 0; layer < td.ArraySize; layer++)
      s->ctx->lpVtbl->UpdateSubresource(s->ctx, (ID3D11Resource *)tex, layer, NULL, buf,
                                       td.Width * 4, 0);
   free(buf);
   return dxi_device_ok(s);
}

/* 立方体六个面各填一个纯色（面序 +X、-X、+Y、-Y、+Z、-Z）。返回 1 成功。 */
static int
dxi_d3d_fill_faces(dxi_state *s, ID3D11Texture2D *tex, int pat)
{
   D3D11_TEXTURE2D_DESC td;
   unsigned char *buf;
   UINT face;

   tex->lpVtbl->GetDesc(tex, &td);
   buf = malloc((size_t)td.Width * td.Height * 4);
   if (buf == NULL) {
      printf("GLP-DXI-ITEM fill_faces out_of_memory bytes=%u\n", td.Width * td.Height * 4);
      return 0;
   }
   for (face = 0; face < 6; face++) {
      const unsigned char *c = (pat == 0) ? glp_dxi_cube_a[face] : glp_dxi_cube_b[face];

      dxi_fill_solid(buf, td.Width, td.Height, c);
      s->ctx->lpVtbl->UpdateSubresource(s->ctx, (ID3D11Resource *)tex, face, NULL, buf,
                                       td.Width * 4, 0);
   }
   free(buf);
   return dxi_device_ok(s);
}

/*
 * 把一张二维纹理（可能是数组或立方体）整张读回：建同样尺寸的 STAGING 纹理，逐层
 * CopySubresourceRegion，再一次 Map 拿整份数据。返回 malloc 的紧凑缓冲（层序、纹理行序，
 * 每像素 4 字节），失败返回 NULL 并打印原因。
 */
static unsigned char *
dxi_d3d_read_2d(dxi_state *s, ID3D11Texture2D *tex, unsigned *w, unsigned *h, unsigned *layers)
{
   D3D11_TEXTURE2D_DESC td;
   D3D11_TEXTURE2D_DESC sd;
   ID3D11Texture2D *stg = NULL;
   D3D11_MAPPED_SUBRESOURCE m;
   unsigned char *img = NULL;
   HRESULT hr;
   UINT layer;

   tex->lpVtbl->GetDesc(tex, &td);
   *w = td.Width;
   *h = td.Height;
   *layers = td.ArraySize;

   sd = td;
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.MipLevels = 1;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   /* 只保留立方体位：其余标志（共享等）不能出现在 STAGING 资源上。 */
   sd.MiscFlags = td.MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE;

   hr = s->dev->lpVtbl->CreateTexture2D(s->dev, &sd, NULL, &stg);
   if (FAILED(hr) || stg == NULL) {
      printf("GLP-DXI-ITEM read_2d create_staging hr=0x%08lx\n", (unsigned long)hr);
      return NULL;
   }
   for (layer = 0; layer < td.ArraySize; layer++)
      s->ctx->lpVtbl->CopySubresourceRegion(s->ctx, (ID3D11Resource *)stg, layer, 0, 0, 0,
                                           (ID3D11Resource *)tex, layer, NULL);

   memset(&m, 0, sizeof(m));
   hr = s->ctx->lpVtbl->Map(s->ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(hr) || m.pData == NULL) {
      printf("GLP-DXI-ITEM read_2d map hr=0x%08lx\n", (unsigned long)hr);
      stg->lpVtbl->Release(stg);
      return NULL;
   }
   img = malloc((size_t)td.Width * td.Height * 4 * td.ArraySize);
   if (img != NULL) {
      for (layer = 0; layer < td.ArraySize; layer++) {
         unsigned y;

         for (y = 0; y < td.Height; y++) {
            memcpy(img + ((size_t)layer * td.Height + y) * td.Width * 4,
                   (const unsigned char *)m.pData + (size_t)layer * m.DepthPitch +
                      (size_t)y * m.RowPitch,
                   (size_t)td.Width * 4);
         }
      }
   }
   s->ctx->lpVtbl->Unmap(s->ctx, (ID3D11Resource *)stg, 0);
   stg->lpVtbl->Release(stg);
   if (img == NULL)
      printf("GLP-DXI-ITEM read_2d out_of_memory bytes=%u\n", td.Width * td.Height * 4);
   return img;
}

/* 建一张三维纹理（单 mip、USAGE_DEFAULT）。失败时打印 hr 并返回 NULL。 */
static ID3D11Texture3D *
dxi_make_tex3d(ID3D11Device *dev, unsigned w, unsigned h, unsigned d, DXGI_FORMAT fmt, UINT bind)
{
   D3D11_TEXTURE3D_DESC td;
   ID3D11Texture3D *tex = NULL;
   HRESULT hr;

   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.Depth = d;
   td.MipLevels = 1;
   td.Format = fmt;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = bind;
   hr = dev->lpVtbl->CreateTexture3D(dev, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      printf("GLP-DXI-ITEM create_texture3d %ux%ux%u hr=0x%08lx\n", w, h, d, (unsigned long)hr);
      return NULL;
   }
   return tex;
}

/* 用逐纹素图样填一张三维纹理（行序与二维相同：第 0 行是纹理的第一行）。返回 1 成功。 */
static int
dxi_d3d_fill_3d(dxi_state *s, ID3D11Texture3D *tex, int pat)
{
   D3D11_TEXTURE3D_DESC td;
   unsigned char *buf;
   unsigned x, y, z;

   tex->lpVtbl->GetDesc(tex, &td);
   buf = malloc((size_t)td.Width * td.Height * td.Depth * 4);
   if (buf == NULL) {
      printf("GLP-DXI-ITEM fill_3d out_of_memory\n");
      return 0;
   }
   for (z = 0; z < td.Depth; z++) {
      for (y = 0; y < td.Height; y++) {
         for (x = 0; x < td.Width; x++) {
            unsigned char rgba[4];
            unsigned char *p = buf + (((size_t)z * td.Height + y) * td.Width + x) * 4;

            dxi_3d_color(pat, x, y, z, rgba);
            p[0] = rgba[0];
            p[1] = rgba[1];
            p[2] = rgba[2];
            p[3] = rgba[3];
         }
      }
   }
   s->ctx->lpVtbl->UpdateSubresource(s->ctx, (ID3D11Resource *)tex, 0, NULL, buf, td.Width * 4,
                                     td.Width * 4 * td.Height);
   free(buf);
   return dxi_device_ok(s);
}

/* 把一张三维纹理整张读回（STAGING + CopyResource + 一次 Map）。失败返回 NULL。 */
static unsigned char *
dxi_d3d_read_3d(dxi_state *s, ID3D11Texture3D *tex, unsigned *w, unsigned *h, unsigned *d)
{
   D3D11_TEXTURE3D_DESC td;
   ID3D11Texture3D *stg = NULL;
   D3D11_MAPPED_SUBRESOURCE m;
   unsigned char *img = NULL;
   HRESULT hr;
   unsigned z;

   tex->lpVtbl->GetDesc(tex, &td);
   *w = td.Width;
   *h = td.Height;
   *d = td.Depth;

   memset(&td, 0, sizeof(td));
   tex->lpVtbl->GetDesc(tex, &td);
   td.Usage = D3D11_USAGE_STAGING;
   td.BindFlags = 0;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   hr = s->dev->lpVtbl->CreateTexture3D(s->dev, &td, NULL, &stg);
   if (FAILED(hr) || stg == NULL) {
      printf("GLP-DXI-ITEM read_3d create_staging hr=0x%08lx\n", (unsigned long)hr);
      return NULL;
   }
   s->ctx->lpVtbl->CopyResource(s->ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
   memset(&m, 0, sizeof(m));
   hr = s->ctx->lpVtbl->Map(s->ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(hr) || m.pData == NULL) {
      printf("GLP-DXI-ITEM read_3d map hr=0x%08lx\n", (unsigned long)hr);
      stg->lpVtbl->Release(stg);
      return NULL;
   }
   img = malloc((size_t)td.Width * td.Height * td.Depth * 4);
   if (img != NULL) {
      for (z = 0; z < td.Depth; z++) {
         unsigned y;

         for (y = 0; y < td.Height; y++) {
            memcpy(img + ((size_t)z * td.Height + y) * td.Width * 4,
                   (const unsigned char *)m.pData + (size_t)z * m.DepthPitch +
                      (size_t)y * m.RowPitch,
                   (size_t)td.Width * 4);
         }
      }
   }
   s->ctx->lpVtbl->Unmap(s->ctx, (ID3D11Resource *)stg, 0);
   stg->lpVtbl->Release(stg);
   if (img == NULL)
      printf("GLP-DXI-ITEM read_3d out_of_memory\n");
   return img;
}

/* 建一个 USAGE_DEFAULT 的缓冲。失败时打印 hr 并返回 NULL。 */
static ID3D11Buffer *
dxi_make_buffer(ID3D11Device *dev, unsigned bytes)
{
   D3D11_BUFFER_DESC bd;
   ID3D11Buffer *buf = NULL;
   HRESULT hr;

   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = bytes;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
   hr = dev->lpVtbl->CreateBuffer(dev, &bd, NULL, &buf);
   if (FAILED(hr) || buf == NULL) {
      printf("GLP-DXI-ITEM create_buffer bytes=%u hr=0x%08lx\n", bytes, (unsigned long)hr);
      return NULL;
   }
   return buf;
}

/* 把一张缓冲整份读回（STAGING + CopyResource + Map）。失败返回 NULL。 */
static unsigned char *
dxi_d3d_read_buffer(dxi_state *s, ID3D11Buffer *src, unsigned *bytes)
{
   D3D11_BUFFER_DESC bd;
   D3D11_BUFFER_DESC sd;
   ID3D11Buffer *stg = NULL;
   D3D11_MAPPED_SUBRESOURCE m;
   unsigned char *img = NULL;
   HRESULT hr;

   src->lpVtbl->GetDesc(src, &bd);
   *bytes = bd.ByteWidth;
   sd = bd;
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   sd.MiscFlags = 0;
   sd.StructureByteStride = 0;
   hr = s->dev->lpVtbl->CreateBuffer(s->dev, &sd, NULL, &stg);
   if (FAILED(hr) || stg == NULL) {
      printf("GLP-DXI-ITEM read_buffer create_staging hr=0x%08lx\n", (unsigned long)hr);
      return NULL;
   }
   s->ctx->lpVtbl->CopyResource(s->ctx, (ID3D11Resource *)stg, (ID3D11Resource *)src);
   memset(&m, 0, sizeof(m));
   hr = s->ctx->lpVtbl->Map(s->ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(hr) || m.pData == NULL) {
      printf("GLP-DXI-ITEM read_buffer map hr=0x%08lx\n", (unsigned long)hr);
      stg->lpVtbl->Release(stg);
      return NULL;
   }
   img = malloc(bd.ByteWidth);
   if (img != NULL)
      memcpy(img, m.pData, bd.ByteWidth);
   s->ctx->lpVtbl->Unmap(s->ctx, (ID3D11Resource *)stg, 0);
   stg->lpVtbl->Release(stg);
   return img;
}

/* ---- GL 一侧的挂载、读回与写入 -------------------------------------------------- */

/* 清掉此前留下的 GL 错误，判据只反映本项自己的调用。 */
static void
dxi_gl_clear_errors(void)
{
   while (glGetError() != GL_NO_ERROR) {
      /* 清掉此前留下的错误 */
   }
}

/*
 * 把一张已注册的纹理或渲染缓冲挂到共用的帧缓冲对象的颜色附件 0 上。layer 为负时按普通
 * 二维挂载（立方体的面用 tex_target 指定），否则挂第 layer 层（二维数组）。is_rb 为 1 时
 * 按渲染缓冲挂载。返回 1 表示帧缓冲完整。
 */
static int
dxi_gl_attach(dxi_state *s, GLenum tex_target, GLuint name, int layer, int is_rb)
{
   GLenum status;

   dxi_gl_clear_errors();
   s->gl.BindFramebuffer(GL_FRAMEBUFFER, s->fbo);
   if (is_rb)
      s->dgl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, name);
   else if (layer >= 0)
      s->dgl.FramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, name, 0, layer);
   else
      s->gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex_target, name, 0);
   status = s->gl.CheckFramebufferStatus(GL_FRAMEBUFFER);
   if (status != GL_FRAMEBUFFER_COMPLETE || glGetError() != GL_NO_ERROR) {
      printf("GLP-DXI-ITEM framebuffer status=0x%04x name=%u layer=%d rb=%d\n", (unsigned)status,
             (unsigned)name, layer, is_rb);
      return 0;
   }
   return 1;
}

/* 从当前挂好的帧缓冲读回 w×h 的 RGBA 像素（第 0 行是纹理的第一行）。返回 1 成功。 */
static int
dxi_gl_read(unsigned w, unsigned h, unsigned char *buf)
{
   dxi_gl_clear_errors();
   glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
   if (glGetError() != GL_NO_ERROR) {
      printf("GLP-DXI-ITEM glReadPixels %ux%u failed\n", w, h);
      return 0;
   }
   return 1;
}

/*
 * 用图样甲/乙覆盖当前挂好的附件：每个象限一次裁剪清屏。mask 的位 0～3 选择要清的象限
 * （位 0 左下、位 1 右下、位 2 左上、位 3 右上），0xf 是整幅。返回 1 成功。
 */
static int
dxi_gl_clear_quadrants(unsigned w, unsigned h, int pat, unsigned mask)
{
   int q;

   dxi_gl_clear_errors();
   glDisable(GL_DEPTH_TEST);
   glDisable(GL_BLEND);
   glDisable(GL_DITHER);
   glDisable(GL_FRAMEBUFFER_SRGB);
   glEnable(GL_SCISSOR_TEST);
   glViewport(0, 0, (GLsizei)w, (GLsizei)h);
   for (q = 0; q < 4; q++) {
      const unsigned char *c = (pat == 0) ? glp_dxi_pat_a[q] : glp_dxi_pat_b[q];

      if ((mask & (1u << q)) == 0)
         continue;
      glScissor((q & 1) ? (GLint)w / 2 : 0, (q & 2) ? (GLint)h / 2 : 0, (GLsizei)w / 2,
                (GLsizei)h / 2);
      glClearColor(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
   }
   glDisable(GL_SCISSOR_TEST);
   if (glGetError() != GL_NO_ERROR) {
      printf("GLP-DXI-ITEM glClear %ux%u mask=0x%x failed\n", w, h, mask);
      return 0;
   }
   return 1;
}

/* 用单一颜色覆盖当前挂好的整个附件。返回 1 成功。 */
static int
dxi_gl_clear_solid(unsigned w, unsigned h, const unsigned char c[3])
{
   dxi_gl_clear_errors();
   glDisable(GL_DEPTH_TEST);
   glDisable(GL_BLEND);
   glDisable(GL_DITHER);
   glDisable(GL_FRAMEBUFFER_SRGB);
   glDisable(GL_SCISSOR_TEST);
   glViewport(0, 0, (GLsizei)w, (GLsizei)h);
   glClearColor(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, 1.0f);
   glClear(GL_COLOR_BUFFER_BIT);
   if (glGetError() != GL_NO_ERROR) {
      printf("GLP-DXI-ITEM glClear solid %ux%u failed\n", w, h);
      return 0;
   }
   return 1;
}

/* ---- 锁定与解锁 ----------------------------------------------------------------- */

/* 锁定一个互操作对象；失败时打印 GetLastError 的取值与规范里的名字。 */
static int
dxi_lock(dxi_state *s, HANDLE obj)
{
   HANDLE objs[1];
   DWORD gle;

   objs[0] = obj;
   SetLastError(0);
   if (!s->nv.LockObjects(s->idev, 1, objs)) {
      gle = GetLastError();
      printf("GLP-DXI-ITEM lock object=%p failed gle=%lu(%s)\n", obj, (unsigned long)gle,
             dxi_wgl_error_text(gle));
      return 0;
   }
   return 1;
}

/* 解锁一个互操作对象；失败时打印 GetLastError 的取值与规范里的名字。 */
static int
dxi_unlock(dxi_state *s, HANDLE obj)
{
   HANDLE objs[1];
   DWORD gle;

   objs[0] = obj;
   SetLastError(0);
   if (!s->nv.UnlockObjects(s->idev, 1, objs)) {
      gle = GetLastError();
      printf("GLP-DXI-ITEM unlock object=%p failed gle=%lu(%s)\n", obj, (unsigned long)gle,
             dxi_wgl_error_text(gle));
      return 0;
   }
   return 1;
}

/* 注册一个对象；失败时打印 dxObject、GL 名字、类型、访问方式与 GetLastError。 */
static HANDLE
dxi_register(dxi_state *s, void *dx_object, GLuint gname, GLenum type, GLenum access)
{
   HANDLE obj;
   DWORD gle;

   SetLastError(0);
   obj = s->nv.RegisterObject(s->idev, dx_object, gname, type, access);
   if (obj == NULL) {
      gle = GetLastError();
      printf("GLP-DXI-ITEM register resource=%p name=%u type=0x%04x access=0x%04x failed "
             "gle=%lu(%s)\n",
             dx_object, (unsigned)gname, (unsigned)type, (unsigned)access, (unsigned long)gle,
             dxi_wgl_error_text(gle));
   }
   return obj;
}

/* 注销一个对象；失败时打印原因（解锁后才可注销，已锁定时规范返回 ERROR_BUSY）。 */
static int
dxi_unregister(dxi_state *s, HANDLE obj)
{
   DWORD gle;

   SetLastError(0);
   if (!s->nv.UnregisterObject(s->idev, obj)) {
      gle = GetLastError();
      printf("GLP-DXI-ITEM unregister object=%p failed gle=%lu(%s)\n", obj, (unsigned long)gle,
             dxi_wgl_error_text(gle));
      return 0;
   }
   return 1;
}

/* ---- 环境行 --------------------------------------------------------------------- */

/* 一个 HRESULT 字段的打印文本：没尝试过时写 none，尝试过写 0x…。返回 buf。 */
static const char *
dxi_hr_text(char *buf, size_t cap, int attempted, HRESULT hr)
{
   if (attempted)
      snprintf(buf, cap, "0x%08lx", (unsigned long)hr);
   else
      snprintf(buf, cap, "none");
   return buf;
}

/*
 * 打印环境行 GLP-DXENV 与它的明细行。字段按 D3D11 的一侧取：
 *   device5          设备能否 QueryInterface 到 ID3D11Device5（共享栅栏的前提）
 *   mt_protected     ID3D11Multithread 的多线程保护是否打开（规范要求应用打开）
 *   fence_shared_hr  CreateFence(D3D11_FENCE_FLAG_SHARED) 的 hr，未尝试时 none
 *   fence_handle_hr  ID3D11Fence::CreateSharedHandle 的 hr，未尝试时 none
 *   misc_shared_kmt  带 SHARED 的二维纹理能否取到全局句柄：nonempty / empty / noresource
 *   misc_nthandle_hr 带 SHARED_NTHANDLE 的二维纹理的 CreateSharedHandle 的 hr
 *   backbuffer       交换链后备缓冲的描述：格式、绑定标志、杂项标志与用法
 * 取不到的每一项另打一行 GLP-DXENV-ITEM 写明对象、字段与 hr（拒绝要写原因）。
 */
static void
dxi_print_env(dxi_state *s)
{
   ID3D11Device5 *dev5 = NULL;
   ID3D11Multithread *mt = NULL;
   ID3D11Fence *fence = NULL;
   ID3D11Texture2D *kmt_tex = NULL;
   ID3D11Texture2D *nt_tex = NULL;
   BOOL mt_protected = FALSE;
   HRESULT hr5;
   HRESULT hr = E_FAIL;
   HRESULT hr_fence = E_FAIL;
   HRESULT hr_fence_handle = E_FAIL;
   HRESULT hr_nt = E_FAIL;
   int fence_attempted = 0;
   int handle_attempted = 0;
   int nt_attempted = 0;
   int kmt_state = 0; /* 0 = 没有资源，1 = 空句柄，2 = 非空句柄 */
   char fb[24], fh[24], fn[24];

   if (s->dev != NULL) {
      hr5 = s->dev->lpVtbl->QueryInterface(s->dev, &IID_ID3D11Device5, (void **)&dev5);
      if (FAILED(hr5) || dev5 == NULL) {
         printf("GLP-DXENV-ITEM name=device5 field=IID_ID3D11Device5 hr=0x%08lx\n",
                (unsigned long)hr5);
         dev5 = NULL;
      }

      if (SUCCEEDED(s->dev->lpVtbl->QueryInterface(s->dev, &IID_ID3D11Multithread, (void **)&mt)) &&
          mt != NULL) {
         mt_protected = mt->lpVtbl->GetMultithreadProtected(mt);
         mt->lpVtbl->Release(mt);
      } else {
         printf("GLP-DXENV-ITEM name=multithread field=IID_ID3D11Multithread hr=no_interface\n");
      }
   }

   if (dev5 != NULL) {
      hr_fence = dev5->lpVtbl->CreateFence(dev5, 0, D3D11_FENCE_FLAG_SHARED, &IID_ID3D11Fence,
                                          (void **)&fence);
      fence_attempted = 1;
      if (FAILED(hr_fence) || fence == NULL) {
         printf("GLP-DXENV-ITEM name=fence_shared field=CreateFence flags=0x%x hr=0x%08lx\n",
                (unsigned)D3D11_FENCE_FLAG_SHARED, (unsigned long)hr_fence);
         fence = NULL;
      }
   }
   if (fence != NULL) {
      HANDLE fh = NULL;

      hr_fence_handle = fence->lpVtbl->CreateSharedHandle(
         fence, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL, &fh);
      handle_attempted = 1;
      if (FAILED(hr_fence_handle) || fh == NULL) {
         printf("GLP-DXENV-ITEM name=fence_handle field=CreateSharedHandle hr=0x%08lx\n",
                (unsigned long)hr_fence_handle);
      } else {
         CloseHandle(fh); /* 本进程创建的句柄由本进程关掉 */
      }
      fence->lpVtbl->Release(fence);
   }

   if (s->dev != NULL) {
      IDXGIResource *res = NULL;

      kmt_tex = dxi_make_tex2d(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, 1,
                               DXGI_FORMAT_R8G8B8A8_UNORM,
                               D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                               D3D11_RESOURCE_MISC_SHARED);
      if (kmt_tex != NULL &&
          SUCCEEDED(kmt_tex->lpVtbl->QueryInterface(kmt_tex, &IID_IDXGIResource, (void **)&res)) &&
          res != NULL) {
         HANDLE sh = NULL;

         hr = res->lpVtbl->GetSharedHandle(res, &sh);
         res->lpVtbl->Release(res);
         if (FAILED(hr)) {
            printf("GLP-DXENV-ITEM name=misc_shared field=GetSharedHandle hr=0x%08lx\n",
                   (unsigned long)hr);
            kmt_state = 1;
         } else {
            /* 全局句柄不是真句柄，不能 CloseHandle，也不能 DuplicateHandle。 */
            kmt_state = (sh != NULL) ? 2 : 1;
         }
      } else {
         kmt_state = 0;
      }

      {
         IDXGIResource1 *res1 = NULL;

         nt_tex = dxi_make_tex2d(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, 1,
                                 DXGI_FORMAT_R8G8B8A8_UNORM,
                                 D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                                 D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE);
         if (nt_tex != NULL &&
             SUCCEEDED(nt_tex->lpVtbl->QueryInterface(nt_tex, &IID_IDXGIResource1, (void **)&res1)) &&
             res1 != NULL) {
            HANDLE sh = NULL;

            hr = res1->lpVtbl->CreateSharedHandle(res1, NULL,
                                                 DXGI_SHARED_RESOURCE_READ |
                                                    DXGI_SHARED_RESOURCE_WRITE,
                                                 NULL, &sh);
            nt_attempted = 1;
            hr_nt = hr;
            res1->lpVtbl->Release(res1);
            if (FAILED(hr) || sh == NULL) {
               printf("GLP-DXENV-ITEM name=misc_nthandle field=CreateSharedHandle hr=0x%08lx\n",
                      (unsigned long)hr);
            } else {
               CloseHandle(sh); /* NT 句柄由打开的一方关掉 */
            }
         }
      }
   }

   printf("GLP-DXENV d3d11 device5=%d mt_protected=%d fence_shared_hr=%s fence_handle_hr=%s "
          "misc_shared_kmt=%s misc_nthandle_hr=%s",
          dev5 != NULL, mt_protected ? 1 : 0,
          dxi_hr_text(fb, sizeof(fb), fence_attempted, hr_fence),
          dxi_hr_text(fh, sizeof(fh), handle_attempted, hr_fence_handle),
          kmt_state == 2 ? "nonempty" : (kmt_state == 1 ? "empty" : "noresource"),
          dxi_hr_text(fn, sizeof(fn), nt_attempted, hr_nt));
   if (s->backbuffer != NULL) {
      D3D11_TEXTURE2D_DESC bd;

      s->backbuffer->lpVtbl->GetDesc(s->backbuffer, &bd);
      printf(" backbuffer fmt=%u bind=0x%x misc=0x%x usage=%u\n", (unsigned)bd.Format,
             (unsigned)bd.BindFlags, (unsigned)bd.MiscFlags, (unsigned)bd.Usage);
   } else {
      printf(" backbuffer fmt=none bind=0x0 misc=0x0 usage=0\n");
   }
   if (s->dev != NULL) {
      printf("GLP-DXENV-ITEM name=d3d11_device luid=0x%08x:0x%08x\n", (unsigned)s->luid.HighPart,
             (unsigned)s->luid.LowPart);
   }
   if (dev5 != NULL)
      dev5->lpVtbl->Release(dev5);
   if (kmt_tex != NULL)
      kmt_tex->lpVtbl->Release(kmt_tex);
   if (nt_tex != NULL)
      nt_tex->lpVtbl->Release(nt_tex);
}

/* ---- 子测试 --------------------------------------------------------------------- */

/*
 * D3D11 二维类纹理的完整往返：D3D 写图样甲 → 锁定 → GL 读回逐像素比对甲 → GL 写图样乙 →
 * 解锁 → D3D 读回逐像素比对乙。by_layer 为 1 时逐层挂载（二维数组），否则整张挂载。
 * 返回 1 表示两步都对；失败时 *reason 是原因，明细已打印。
 */
static int
dxi_roundtrip(dxi_state *s, const char *name, ID3D11Texture2D *tex, GLuint gname, HANDLE obj,
              GLenum tex_target, int by_layer, const char **reason)
{
   D3D11_TEXTURE2D_DESC td;
   unsigned char *d3dbuf = NULL;
   unsigned char *glbuf = NULL;
   unsigned w, h, layers, layer;
   int locked = 0;
   int ok = 0;

   tex->lpVtbl->GetDesc(tex, &td);
   w = td.Width;
   h = td.Height;
   layers = by_layer ? td.ArraySize : 1;
   glbuf = malloc((size_t)w * h * 4);
   if (glbuf == NULL) {
      *reason = "out_of_memory";
      return 0;
   }

   if (!dxi_d3d_fill_2d(s, tex, 0)) {
      *reason = "d3d_fill";
      goto out;
   }
   if (!dxi_lock(s, obj)) {
      *reason = "lock";
      goto out;
   }
   locked = 1;

   for (layer = 0; layer < layers; layer++) {
      if (!dxi_gl_attach(s, tex_target, gname, by_layer ? (int)layer : -1, 0)) {
         *reason = "framebuffer";
         goto out;
      }
      if (!dxi_gl_read(w, h, glbuf)) {
         *reason = "gl_read";
         goto out;
      }
      if (!dxi_check_quadrants(glbuf, w, h, 0, name)) {
         *reason = "mismatch_d3d_to_gl";
         goto out;
      }
   }
   printf("GLP-DXI-ITEM name=%s d3d_to_gl=ok pixels=%u layers=%u\n", name, w * h, layers);

   for (layer = 0; layer < layers; layer++) {
      if (!dxi_gl_attach(s, tex_target, gname, by_layer ? (int)layer : -1, 0)) {
         *reason = "framebuffer";
         goto out;
      }
      if (!dxi_gl_clear_quadrants(w, h, 1, 0x0fu)) {
         *reason = "gl_write";
         goto out;
      }
   }

   if (!dxi_unlock(s, obj)) {
      *reason = "unlock";
      locked = 0;
      goto out;
   }
   locked = 0;

   d3dbuf = dxi_d3d_read_2d(s, tex, &w, &h, &layers);
   if (d3dbuf == NULL) {
      *reason = "d3d_readback";
      goto out;
   }
   for (layer = 0; layer < layers; layer++) {
      if (!dxi_check_quadrants(d3dbuf + (size_t)layer * w * h * 4, w, h, 1, name)) {
         *reason = "mismatch_gl_to_d3d";
         goto out;
      }
   }
   printf("GLP-DXI-ITEM name=%s gl_to_d3d=ok pixels=%u layers=%u\n", name, w * h, layers);
   ok = 1;

out:
   if (locked)
      dxi_unlock(s, obj);
   free(glbuf);
   free(d3dbuf);
   return ok;
}

/*
 * dxi_tex_nthandle：带 SHARED | SHARED_NTHANDLE 的二维纹理注册为 GL_TEXTURE_2D，走 NT
 * 句柄的零拷贝。两个标志要同时置位：只给 SHARED_NTHANDLE 时 D3D11 建资源返回
 * E_INVALIDARG。
 *
 * 注册失败记 SKIP 而不是 FAIL：扩展规范允许驱动拒绝一条资源（例如不支持 NT 句柄的
 * 互操作），电脑上的 NVIDIA 驱动就是这样（GetLastError 为 0xC007006E，即十进制
 * 3221684334；低 16 位 0x006E 为 110，即 ERROR_OPEN_FAILED）。失败的对象、类型、
 * 访问方式与 GetLastError 已由 dxi_register 打印，驱动一侧的原因在驱动日志里。
 */
static void
dxi_case_tex_nthandle(dxi_state *s)
{
   const char *name = "dxi_tex_nthandle";
   const char *reason = "mismatch";
   ID3D11Texture2D *tex = NULL;
   HANDLE obj = NULL;
   GLuint gtex = 0;
   int ok = 0;

   printf("GLP-DXI name=%s path=zero-copy handle=nt\n", name);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   tex = dxi_make_tex2d(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, 1,
                        DXGI_FORMAT_R8G8B8A8_UNORM,
                        D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                        D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE);
   if (tex == NULL) {
      dxi_test(s, name, 0, "create_texture");
      return;
   }
   glGenTextures(1, &gtex);
   obj = dxi_register(s, tex, gtex, GL_TEXTURE_2D, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      glDeleteTextures(1, &gtex);
      tex->lpVtbl->Release(tex);
      printf("TEST %s SKIP reason=register_failed\n", name);
      return;
   }

   ok = dxi_roundtrip(s, name, tex, gtex, obj, GL_TEXTURE_2D, 0, &reason);

   dxi_unregister(s, obj);
   glDeleteTextures(1, &gtex);
   tex->lpVtbl->Release(tex);
   dxi_test(s, name, ok, reason);
}

/* dxi_tex_kmt：带 SHARED 的二维纹理，走全局句柄的零拷贝。 */
static void
dxi_case_tex_kmt(dxi_state *s)
{
   const char *name = "dxi_tex_kmt";
   const char *reason = "mismatch";
   ID3D11Texture2D *tex = NULL;
   HANDLE obj = NULL;
   GLuint gtex = 0;
   int ok = 0;

   printf("GLP-DXI name=%s path=zero-copy handle=kmt\n", name);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   tex = dxi_make_tex2d(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, 1,
                        DXGI_FORMAT_R8G8B8A8_UNORM,
                        D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                        D3D11_RESOURCE_MISC_SHARED);
   DXI_NEED(s, tex != NULL, "create_texture");
   glGenTextures(1, &gtex);
   obj = dxi_register(s, tex, gtex, GL_TEXTURE_2D, WGL_ACCESS_READ_WRITE_NV);
   DXI_NEED(s, obj != NULL, "register");

   ok = dxi_roundtrip(s, name, tex, gtex, obj, GL_TEXTURE_2D, 0, &reason);

   dxi_unregister(s, obj);
   glDeleteTextures(1, &gtex);
   tex->lpVtbl->Release(tex);
   dxi_test(s, name, ok, reason);
}

/* dxi_tex_plain：不带共享标志的二维纹理，走副本。 */
static void
dxi_case_tex_plain(dxi_state *s)
{
   const char *name = "dxi_tex_plain";
   const char *reason = "mismatch";
   ID3D11Texture2D *tex = NULL;
   HANDLE obj = NULL;
   GLuint gtex = 0;
   int ok = 0;

   printf("GLP-DXI name=%s path=copy\n", name);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   tex = dxi_make_tex2d(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, 1,
                        DXGI_FORMAT_R8G8B8A8_UNORM,
                        D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0);
   DXI_NEED(s, tex != NULL, "create_texture");
   glGenTextures(1, &gtex);
   obj = dxi_register(s, tex, gtex, GL_TEXTURE_2D, WGL_ACCESS_READ_WRITE_NV);
   DXI_NEED(s, obj != NULL, "register");

   ok = dxi_roundtrip(s, name, tex, gtex, obj, GL_TEXTURE_2D, 0, &reason);

   dxi_unregister(s, obj);
   glDeleteTextures(1, &gtex);
   tex->lpVtbl->Release(tex);
   dxi_test(s, name, ok, reason);
}

/*
 * dxi_rb_backbuffer：交换链后备缓冲注册为 GL_RENDERBUFFER，走副本。D3D 先写图样甲，GL
 * 读回比对后清成绿色，解锁后 D3D 整张读回必须是绿色。
 */
static void
dxi_case_rb_backbuffer(dxi_state *s)
{
   const char *name = "dxi_rb_backbuffer";
   const char *reason = "mismatch";
   HANDLE obj = NULL;
   GLuint grb = 0;
   unsigned char *glbuf = NULL;
   unsigned char *d3dbuf = NULL;
   unsigned w = GLPROBE_DXI_SIZE, h = GLPROBE_DXI_SIZE, layers = 0;
   int locked = 0;
   int ok = 0;

   printf("GLP-DXI name=%s path=copy\n", name);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   DXI_NEED(s, s->backbuffer != NULL, "no_swapchain");

   glbuf = malloc((size_t)w * h * 4);
   DXI_NEED(s, glbuf != NULL, "out_of_memory");
   /* D3D 侧先写图样甲，GL 读回时四种颜色都在。 */
   if (!dxi_d3d_fill_2d(s, s->backbuffer, 0)) {
      reason = "d3d_fill";
      goto out;
   }

   s->dgl.GenRenderbuffers(1, &grb);
   obj = dxi_register(s, s->backbuffer, grb, GL_RENDERBUFFER, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      reason = "register";
      goto out;
   }
   if (!dxi_lock(s, obj)) {
      reason = "lock";
      goto out;
   }
   locked = 1;
   if (!dxi_gl_attach(s, GL_RENDERBUFFER, grb, -1, 1)) {
      reason = "framebuffer";
      goto out;
   }
   if (!dxi_gl_read(w, h, glbuf) || !dxi_check_quadrants(glbuf, w, h, 0, name)) {
      reason = "mismatch_d3d_to_gl";
      goto out;
   }
   printf("GLP-DXI-ITEM name=%s d3d_to_gl=ok pixels=%u\n", name, w * h);
   if (!dxi_gl_clear_solid(w, h, glp_dxi_green)) {
      reason = "gl_write";
      goto out;
   }
   if (!dxi_unlock(s, obj)) {
      reason = "unlock";
      locked = 0;
      goto out;
   }
   locked = 0;

   d3dbuf = dxi_d3d_read_2d(s, s->backbuffer, &w, &h, &layers);
   if (d3dbuf == NULL) {
      reason = "d3d_readback";
      goto out;
   }
   if (!dxi_check_solid(d3dbuf, w, h, glp_dxi_green, name)) {
      reason = "mismatch_gl_to_d3d";
      goto out;
   }
   printf("GLP-DXI-ITEM name=%s gl_to_d3d=ok pixels=%u colour=%u,%u,%u\n", name, w * h,
          glp_dxi_green[0], glp_dxi_green[1], glp_dxi_green[2]);
   ok = 1;

out:
   if (locked)
      dxi_unlock(s, obj);
   if (obj != NULL)
      dxi_unregister(s, obj);
   if (grb != 0)
      s->dgl.DeleteRenderbuffers(1, &grb);
   free(glbuf);
   free(d3dbuf);
   dxi_test(s, name, ok, reason);
}

/* 立方体采样用的着色器：全屏三角 + 按统一变量给的方向采一个立方体贴图。 */
static const char glp_dxi_vs_full[] = "#version 150\n"
                                      "void main()\n"
                                      "{\n"
                                      "   vec2 p = vec2(float((gl_VertexID << 1) & 2), "
                                      "float(gl_VertexID & 2));\n"
                                      "   gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
                                      "}\n";

static const char glp_dxi_fs_cube[] = "#version 150\n"
                                      "uniform samplerCube uCube;\n"
                                      "uniform vec3 uDir;\n"
                                      "out vec4 oColor;\n"
                                      "void main()\n"
                                      "{\n"
                                      "   oColor = texture(uCube, uDir);\n"
                                      "}\n";

/*
 * dxi_cube：六个面各一个纯色的立方体纹理注册为 GL_TEXTURE_CUBE_MAP，走副本。GL 按六个
 * 方向各采一次中心像素比对甲，再把六个面写成乙，解锁后 D3D 逐面读回比对乙。
 */
static void
dxi_case_cube(dxi_state *s)
{
   const char *name = "dxi_cube";
   const char *reason = "mismatch";
   ID3D11Texture2D *tex = NULL;
   HANDLE obj = NULL;
   GLuint gcube = 0;
   GLuint scratch = 0;
   GLuint vao = 0;
   GLuint prog = 0;
   unsigned char *d3dbuf = NULL;
   unsigned char *px = NULL;
   unsigned w = GLPROBE_DXI_SIZE, h = GLPROBE_DXI_SIZE, layers = 0;
   int locked = 0;
   int ok = 0;
   int face;

   printf("GLP-DXI name=%s path=copy faces=6\n", name);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");

   tex = dxi_make_tex2d(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, 6,
                        DXGI_FORMAT_R8G8B8A8_UNORM,
                        D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                        D3D11_RESOURCE_MISC_TEXTURECUBE);
   DXI_NEED(s, tex != NULL, "create_texture");
   px = malloc((size_t)w * h * 4);
   DXI_NEED(s, px != NULL, "out_of_memory");

   glGenTextures(1, &gcube);
   obj = dxi_register(s, tex, gcube, GL_TEXTURE_CUBE_MAP, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      reason = "register";
      goto out;
   }
   if (!dxi_d3d_fill_faces(s, tex, 0)) {
      reason = "d3d_fill";
      goto out;
   }
   if (!dxi_lock(s, obj)) {
      reason = "lock";
      goto out;
   }
   locked = 1;

   /* GL 采样要一张自己的绘制目标，不能拿被采样的立方体本身当附件。 */
   glGenTextures(1, &scratch);
   glBindTexture(GL_TEXTURE_2D, scratch);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                NULL);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   glBindTexture(GL_TEXTURE_2D, 0);

   prog = glprobe_make_program(&s->gl, glp_dxi_vs_full, NULL, NULL, glp_dxi_fs_cube);
   if (prog == 0) {
      reason = "program";
      goto out;
   }
   s->gl.GenVertexArrays(1, &vao);
   s->gl.BindVertexArray(vao);
   s->gl.UseProgram(prog);
   s->dgl.Uniform1i(s->gl.GetUniformLocation(prog, "uCube"), 0);

   s->dgl.ActiveTexture(GL_TEXTURE0);
   glBindTexture(GL_TEXTURE_CUBE_MAP, gcube);
   glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   for (face = 0; face < 6; face++) {
      GLint loc = s->gl.GetUniformLocation(prog, "uDir");

      if (!dxi_gl_attach(s, GL_TEXTURE_2D, scratch, -1, 0)) {
         reason = "framebuffer";
         goto out;
      }
      dxi_gl_clear_errors();
      s->dgl.Uniform3fv(loc, 1, glp_dxi_cube_dir[face]);
      glDrawArrays(GL_TRIANGLES, 0, 3);
      glReadPixels((GLint)(w / 2), (GLint)(h / 2), 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
      if (glGetError() != GL_NO_ERROR) {
         reason = "gl_read";
         goto out;
      }
      printf("GLP-DXI-ITEM name=%s face=%d dir=%.0f,%.0f,%.0f rgba=%u,%u,%u,%u expect=%u,%u,%u\n",
             name, face, glp_dxi_cube_dir[face][0], glp_dxi_cube_dir[face][1],
             glp_dxi_cube_dir[face][2], px[0], px[1], px[2], px[3], glp_dxi_cube_a[face][0],
             glp_dxi_cube_a[face][1], glp_dxi_cube_a[face][2]);
      if (!dxi_pixel_near(px, glp_dxi_cube_a[face])) {
         reason = "mismatch_d3d_to_gl";
         goto out;
      }
   }
   printf("GLP-DXI-ITEM name=%s d3d_to_gl=ok faces=6\n", name);
   glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
   s->gl.BindVertexArray(0);
   s->gl.UseProgram(0);

   for (face = 0; face < 6; face++) {
      if (!dxi_gl_attach(s, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, gcube, -1, 0)) {
         reason = "framebuffer";
         goto out;
      }
      if (!dxi_gl_clear_solid(w, h, glp_dxi_cube_b[face])) {
         reason = "gl_write";
         goto out;
      }
   }
   if (!dxi_unlock(s, obj)) {
      reason = "unlock";
      locked = 0;
      goto out;
   }
   locked = 0;

   d3dbuf = dxi_d3d_read_2d(s, tex, &w, &h, &layers);
   if (d3dbuf == NULL) {
      reason = "d3d_readback";
      goto out;
   }
   for (face = 0; face < 6; face++) {
      if (!dxi_check_solid(d3dbuf + (size_t)face * w * h * 4, w, h, glp_dxi_cube_b[face], name)) {
         reason = "mismatch_gl_to_d3d";
         goto out;
      }
   }
   printf("GLP-DXI-ITEM name=%s gl_to_d3d=ok faces=6\n", name);
   ok = 1;

out:
   if (locked)
      dxi_unlock(s, obj);
   if (prog != 0)
      s->gl.DeleteProgram(prog);
   if (vao != 0)
      s->gl.DeleteVertexArrays(1, &vao);
   if (scratch != 0)
      glDeleteTextures(1, &scratch);
   if (obj != NULL)
      dxi_unregister(s, obj);
   if (gcube != 0)
      glDeleteTextures(1, &gcube);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   free(px);
   free(d3dbuf);
   dxi_test(s, name, ok, reason);
}

/* dxi_array：四层二维数组注册为 GL_TEXTURE_2D_ARRAY，走副本，逐层比对。 */
static void
dxi_case_array(dxi_state *s)
{
   const char *name = "dxi_array";
   const char *reason = "mismatch";
   ID3D11Texture2D *tex = NULL;
   HANDLE obj = NULL;
   GLuint garr = 0;
   int ok = 0;

   printf("GLP-DXI name=%s path=copy layers=%d\n", name, GLPROBE_DXI_ARRAY_LAYERS);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   tex = dxi_make_tex2d(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, GLPROBE_DXI_ARRAY_LAYERS,
                        DXGI_FORMAT_R8G8B8A8_UNORM,
                        D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0);
   DXI_NEED(s, tex != NULL, "create_texture");
   glGenTextures(1, &garr);
   obj = dxi_register(s, tex, garr, GL_TEXTURE_2D_ARRAY, WGL_ACCESS_READ_WRITE_NV);
   DXI_NEED(s, obj != NULL, "register");

   ok = dxi_roundtrip(s, name, tex, garr, obj, GL_TEXTURE_2D_ARRAY, 1, &reason);

   dxi_unregister(s, obj);
   glDeleteTextures(1, &garr);
   tex->lpVtbl->Release(tex);
   dxi_test(s, name, ok, reason);
}

/*
 * dxi_buffer：4096 字节的 ID3D11Buffer 注册为 GL_NONE，走暂存。D3D 写图样甲，GL 经
 * glGetBufferSubData 读回比对，再用 glBufferSubData 写图样乙，解锁后 D3D 读回比对乙。
 */
static void
dxi_case_buffer(dxi_state *s)
{
   const char *name = "dxi_buffer";
   const char *reason = "mismatch";
   ID3D11Buffer *buf = NULL;
   HANDLE obj = NULL;
   GLuint gbuf = 0;
   unsigned char *glbuf = NULL;
   unsigned char *d3dbuf = NULL;
   unsigned size = GLPROBE_DXI_BUFFER_BYTES;
   unsigned i;
   int locked = 0;
   int ok = 0;

   printf("GLP-DXI name=%s path=staging bytes=%u\n", name, GLPROBE_DXI_BUFFER_BYTES);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   buf = dxi_make_buffer(s->dev, GLPROBE_DXI_BUFFER_BYTES);
   DXI_NEED(s, buf != NULL, "create_buffer");
   glbuf = malloc(GLPROBE_DXI_BUFFER_BYTES);
   DXI_NEED(s, glbuf != NULL, "out_of_memory");

   /* D3D 写图样甲。 */
   {
      unsigned char *cpu = malloc(GLPROBE_DXI_BUFFER_BYTES);

      if (cpu == NULL) {
         reason = "out_of_memory";
         goto out;
      }
      for (i = 0; i < GLPROBE_DXI_BUFFER_BYTES; i++)
         cpu[i] = dxi_buffer_byte(0, i);
      s->ctx->lpVtbl->UpdateSubresource(s->ctx, (ID3D11Resource *)buf, 0, NULL, cpu, 0, 0);
      free(cpu);
      if (!dxi_device_ok(s)) {
         reason = "d3d_fill";
         goto out;
      }
   }

   s->gl.GenBuffers(1, &gbuf);
   obj = dxi_register(s, buf, gbuf, GL_NONE, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      reason = "register";
      goto out;
   }
   if (!dxi_lock(s, obj)) {
      reason = "lock";
      goto out;
   }
   locked = 1;

   s->gl.BindBuffer(GL_ARRAY_BUFFER, gbuf);
   s->dgl.GetBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)size, glbuf);
   for (i = 0; i < size; i++) {
      if (glbuf[i] != dxi_buffer_byte(0, i)) {
         printf("GLP-DXI-ITEM name=%s mismatch_d3d_to_gl offset=%u got=%u want=%u\n", name, i,
                glbuf[i], dxi_buffer_byte(0, i));
         reason = "mismatch_d3d_to_gl";
         goto out;
      }
   }
   printf("GLP-DXI-ITEM name=%s d3d_to_gl=ok bytes=%u\n", name, size);

   for (i = 0; i < size; i++)
      glbuf[i] = dxi_buffer_byte(1, i);
   s->dgl.BufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)size, glbuf);
   s->gl.BindBuffer(GL_ARRAY_BUFFER, 0);
   if (glGetError() != GL_NO_ERROR) {
      reason = "gl_write";
      goto out;
   }
   if (!dxi_unlock(s, obj)) {
      reason = "unlock";
      locked = 0;
      goto out;
   }
   locked = 0;

   d3dbuf = dxi_d3d_read_buffer(s, buf, &size);
   if (d3dbuf == NULL) {
      reason = "d3d_readback";
      goto out;
   }
   for (i = 0; i < size; i++) {
      if (d3dbuf[i] != dxi_buffer_byte(1, i)) {
         printf("GLP-DXI-ITEM name=%s mismatch_gl_to_d3d offset=%u got=%u want=%u\n", name, i,
                d3dbuf[i], dxi_buffer_byte(1, i));
         reason = "mismatch_gl_to_d3d";
         goto out;
      }
   }
   printf("GLP-DXI-ITEM name=%s gl_to_d3d=ok bytes=%u\n", name, size);
   ok = 1;

out:
   if (locked)
      dxi_unlock(s, obj);
   if (obj != NULL)
      dxi_unregister(s, obj);
   if (gbuf != 0)
      s->gl.DeleteBuffers(1, &gbuf);
   if (buf != NULL)
      buf->lpVtbl->Release(buf);
   free(glbuf);
   free(d3dbuf);
   dxi_test(s, name, ok, reason);
}

/*
 * dxi_tex3d：16×16×4 的三维纹理注册为 GL_TEXTURE_3D，走暂存。GL 用 glGetTexImage 读回
 * 逐纹素比对，再用 glTexSubImage3D 写图样乙，解锁后 D3D 读回比对。
 */
static void
dxi_case_tex3d(dxi_state *s)
{
   const char *name = "dxi_tex3d";
   const char *reason = "mismatch";
   ID3D11Texture3D *tex = NULL;
   HANDLE obj = NULL;
   GLuint gtex = 0;
   unsigned char *glbuf = NULL;
   unsigned char *d3dbuf = NULL;
   unsigned char *cpu = NULL;
   unsigned w = GLPROBE_DXI_3D_W, h = GLPROBE_DXI_3D_H, d = GLPROBE_DXI_3D_D;
   unsigned x, y, z;
   int locked = 0;
   int ok = 0;

   printf("GLP-DXI name=%s path=staging size=%ux%ux%u\n", name, w, h, d);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   tex = dxi_make_tex3d(s->dev, w, h, d, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE);
   DXI_NEED(s, tex != NULL, "create_texture");
   glbuf = malloc((size_t)w * h * d * 4);
   DXI_NEED(s, glbuf != NULL, "out_of_memory");
   cpu = malloc((size_t)w * h * d * 4);
   DXI_NEED(s, cpu != NULL, "out_of_memory");
   if (!dxi_d3d_fill_3d(s, tex, 0)) {
      reason = "d3d_fill";
      goto out;
   }

   glGenTextures(1, &gtex);
   obj = dxi_register(s, tex, gtex, GL_TEXTURE_3D, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      reason = "register";
      goto out;
   }
   if (!dxi_lock(s, obj)) {
      reason = "lock";
      goto out;
   }
   locked = 1;

   glBindTexture(GL_TEXTURE_3D, gtex);
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   dxi_gl_clear_errors();
   glGetTexImage(GL_TEXTURE_3D, 0, GL_RGBA, GL_UNSIGNED_BYTE, glbuf);
   if (glGetError() != GL_NO_ERROR) {
      reason = "gl_read";
      goto out;
   }
   for (z = 0; z < d; z++) {
      for (y = 0; y < h; y++) {
         for (x = 0; x < w; x++) {
            unsigned char want[4];
            /* glGetTexImage 的第 0 行就是纹理的第一行，与 D3D 子资源的第一行同一行。 */
            const unsigned char *p = glbuf + (((size_t)z * h + y) * w + x) * 4;

            dxi_3d_color(0, x, y, z, want);
            if (!dxi_pixel_near(p, want)) {
               dxi_report_bad(name, x, y, p, want);
               reason = "mismatch_d3d_to_gl";
               goto out;
            }
         }
      }
   }
   printf("GLP-DXI-ITEM name=%s d3d_to_gl=ok texels=%u\n", name, w * h * d);

   for (z = 0; z < d; z++) {
      for (y = 0; y < h; y++) {
         for (x = 0; x < w; x++) {
            unsigned char c[4];
            unsigned char *p = cpu + (((size_t)z * h + y) * w + x) * 4;

            dxi_3d_color(1, x, y, z, c);
            p[0] = c[0];
            p[1] = c[1];
            p[2] = c[2];
            p[3] = c[3];
         }
      }
   }
   glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
   dxi_gl_clear_errors();
   s->dgl.TexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, (GLsizei)w, (GLsizei)h, (GLsizei)d, GL_RGBA,
                        GL_UNSIGNED_BYTE, cpu);
   glBindTexture(GL_TEXTURE_3D, 0);
   if (glGetError() != GL_NO_ERROR) {
      reason = "gl_write";
      goto out;
   }
   if (!dxi_unlock(s, obj)) {
      reason = "unlock";
      locked = 0;
      goto out;
   }
   locked = 0;

   d3dbuf = dxi_d3d_read_3d(s, tex, &w, &h, &d);
   if (d3dbuf == NULL) {
      reason = "d3d_readback";
      goto out;
   }
   for (z = 0; z < d; z++) {
      for (y = 0; y < h; y++) {
         for (x = 0; x < w; x++) {
            unsigned char want[4];
            /* D3D 的子资源行号与 GL 的纹理行号相同。 */
            const unsigned char *p =
               d3dbuf + (((size_t)z * h + y) * w + x) * 4;

            dxi_3d_color(1, x, y, z, want);
            if (!dxi_pixel_near(p, want)) {
               dxi_report_bad(name, x, y, p, want);
               reason = "mismatch_gl_to_d3d";
               goto out;
            }
         }
      }
   }
   printf("GLP-DXI-ITEM name=%s gl_to_d3d=ok texels=%u\n", name, w * h * d);
   ok = 1;

out:
   if (locked)
      dxi_unlock(s, obj);
   if (obj != NULL)
      dxi_unregister(s, obj);
   if (gtex != 0)
      glDeleteTextures(1, &gtex);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   free(glbuf);
   free(d3dbuf);
   free(cpu);
   dxi_test(s, name, ok, reason);
}

/*
 * dxi_write_discard：二维纹理按 READ_WRITE 注册，再用 wglDXObjectAccessNV 设为
 * WGL_ACCESS_WRITE_DISCARD_NV；锁定后 GL 只写左半（两个左象限），解锁后 D3D 读回左半必须
 * 是图样乙；右半的内容按规范未定义，不判。
 */
static void
dxi_case_write_discard(dxi_state *s)
{
   const char *name = "dxi_write_discard";
   const char *reason = "mismatch";
   ID3D11Texture2D *tex = NULL;
   HANDLE obj = NULL;
   GLuint gtex = 0;
   unsigned char *d3dbuf = NULL;
   unsigned w = GLPROBE_DXI_SIZE, h = GLPROBE_DXI_SIZE, layers = 0;
   unsigned x, y;
   DWORD gle;
   int locked = 0;
   int ok = 0;

   printf("GLP-DXI name=%s path=copy access=write_discard\n", name);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   tex = dxi_make_tex2d(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, 1,
                        DXGI_FORMAT_R8G8B8A8_UNORM,
                        D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0);
   DXI_NEED(s, tex != NULL, "create_texture");
   glGenTextures(1, &gtex);
   obj = dxi_register(s, tex, gtex, GL_TEXTURE_2D, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      reason = "register";
      goto out;
   }
   if (!dxi_d3d_fill_2d(s, tex, 0)) {
      reason = "d3d_fill";
      goto out;
   }

   SetLastError(0);
   if (!s->nv.ObjectAccess(obj, WGL_ACCESS_WRITE_DISCARD_NV)) {
      gle = GetLastError();
      printf("GLP-DXI-ITEM name=%s object_access access=0x%04x failed gle=%lu(%s)\n", name,
             (unsigned)WGL_ACCESS_WRITE_DISCARD_NV, (unsigned long)gle, dxi_wgl_error_text(gle));
      reason = "object_access";
      goto out;
   }
   if (!dxi_lock(s, obj)) {
      reason = "lock";
      goto out;
   }
   locked = 1;
   if (!dxi_gl_attach(s, GL_TEXTURE_2D, gtex, -1, 0)) {
      reason = "framebuffer";
      goto out;
   }
   /* 只清左半：位 0（左下）与位 2（左上）。 */
   if (!dxi_gl_clear_quadrants(w, h, 1, 0x05u)) {
      reason = "gl_write";
      goto out;
   }
   if (!dxi_unlock(s, obj)) {
      reason = "unlock";
      locked = 0;
      goto out;
   }
   locked = 0;

   d3dbuf = dxi_d3d_read_2d(s, tex, &w, &h, &layers);
   if (d3dbuf == NULL) {
      reason = "d3d_readback";
      goto out;
   }
   for (y = 0; y < h; y++) {
      for (x = 0; x < w / 2; x++) {
         const unsigned q = (y >= h / 2) ? 2u : 0u;
         const unsigned char *c = glp_dxi_pat_b[q];
         const unsigned char *p = d3dbuf + ((size_t)y * w + x) * 4;

         if (!dxi_pixel_near(p, c)) {
            dxi_report_bad(name, x, y, p, c);
            reason = "mismatch_gl_to_d3d";
            goto out;
         }
      }
   }
   printf("GLP-DXI-ITEM name=%s gl_to_d3d=ok half=left pixels=%u right=not_judged\n", name,
          (w / 2) * h);
   ok = 1;

out:
   if (locked)
      dxi_unlock(s, obj);
   if (obj != NULL)
      dxi_unregister(s, obj);
   if (gtex != 0)
      glDeleteTextures(1, &gtex);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   free(d3dbuf);
   dxi_test(s, name, ok, reason);
}

/*
 * dxi_d3d10：D3D10CreateDevice1 建的设备上带 SHARED 的二维纹理，注册为 GL_TEXTURE_2D，
 * 走零拷贝（D3D10 与 11 的共享资源用全局句柄）。D3D10 设备需要打开多线程保护。
 */
static void
dxi_case_d3d10(dxi_state *s)
{
   const char *name = "dxi_d3d10";
   const char *reason = "mismatch";
   dxi_pfn_create_device10_1 create10 = NULL;
   ID3D10Device1 *dev10 = NULL;
   ID3D10Texture2D *tex10 = NULL;
   ID3D10Texture2D *stg10 = NULL;
   ID3D10Multithread *mt10 = NULL;
   D3D10_TEXTURE2D_DESC td;
   HANDLE idev10 = NULL;
   HANDLE obj = NULL;
   GLuint gtex = 0;
   unsigned char *glbuf = NULL;
   unsigned char *d3dbuf = NULL;
   unsigned w = GLPROBE_DXI_SIZE, h = GLPROBE_DXI_SIZE;
   unsigned y;
   unsigned char *cpu = NULL;
   int locked = 0;
   int ok = 0;
   HRESULT hr;

   printf("GLP-DXI name=%s path=zero-copy handle=kmt device=d3d10\n", name);
   DXI_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   DXI_NEED(s, s->ad != NULL, "no_adapter");
   DXI_NEED(s, s->mods.d3d10_1 != NULL, "no_d3d10");
   create10 = (dxi_pfn_create_device10_1)(void *)GetProcAddress(s->mods.d3d10_1,
                                                              "D3D10CreateDevice1");
   DXI_NEED(s, create10 != NULL, "no_d3d10");

   hr = create10((IDXGIAdapter *)s->ad, D3D10_DRIVER_TYPE_HARDWARE, NULL, 0,
                 D3D10_FEATURE_LEVEL_10_0, D3D10_1_SDK_VERSION, &dev10);
   if (FAILED(hr) || dev10 == NULL) {
      printf("GLP-DXI-ITEM name=%s create_device10 hr=0x%08lx\n", name, (unsigned long)hr);
      reason = "create_d3d10_device";
      goto out;
   }
   /* 规范要求 D3D10 设备打开多线程保护。 */
   if (SUCCEEDED(dev10->lpVtbl->QueryInterface(dev10, &IID_ID3D10Multithread, (void **)&mt10)) &&
       mt10 != NULL) {
      mt10->lpVtbl->SetMultithreadProtected(mt10, TRUE);
      mt10->lpVtbl->Release(mt10);
   } else {
      printf("GLP-DXI-ITEM name=%s multithread field=IID_ID3D10Multithread hr=no_interface\n",
             name);
   }

   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D10_USAGE_DEFAULT;
   td.BindFlags = D3D10_BIND_SHADER_RESOURCE | D3D10_BIND_RENDER_TARGET;
   td.MiscFlags = D3D10_RESOURCE_MISC_SHARED;
   hr = dev10->lpVtbl->CreateTexture2D(dev10, &td, NULL, &tex10);
   if (FAILED(hr) || tex10 == NULL) {
      printf("GLP-DXI-ITEM name=%s create_texture10 hr=0x%08lx\n", name, (unsigned long)hr);
      reason = "create_texture";
      goto out;
   }

   cpu = malloc((size_t)w * h * 4);
   glbuf = malloc((size_t)w * h * 4);
   if (cpu == NULL || glbuf == NULL) {
      reason = "out_of_memory";
      goto out;
   }
   dxi_fill_quadrants(cpu, w, h, 0);
   dev10->lpVtbl->UpdateSubresource(dev10, (ID3D10Resource *)tex10, 0, NULL, cpu, w * 4, 0);
   if (FAILED(dev10->lpVtbl->GetDeviceRemovedReason(dev10))) {
      printf("GLP-DXI-ITEM name=%s device_removed=1\n", name);
      reason = "d3d_fill";
      goto out;
   }

   idev10 = s->nv.OpenDevice(dev10);
   if (idev10 == NULL) {
      DWORD gle = GetLastError();

      printf("GLP-DXI-ITEM name=%s open_device10 failed gle=%lu(%s)\n", name, (unsigned long)gle,
             dxi_wgl_error_text(gle));
      reason = "open_device";
      goto out;
   }
   glGenTextures(1, &gtex);
   SetLastError(0);
   obj = s->nv.RegisterObject(idev10, tex10, gtex, GL_TEXTURE_2D, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      DWORD gle = GetLastError();

      printf("GLP-DXI-ITEM name=%s register name=%u type=0x%04x failed gle=%lu(%s)\n", name,
             (unsigned)gtex, (unsigned)GL_TEXTURE_2D, (unsigned long)gle,
             dxi_wgl_error_text(gle));
      reason = "register";
      goto out;
   }
   {
      HANDLE objs[1];

      objs[0] = obj;
      SetLastError(0);
      if (!s->nv.LockObjects(idev10, 1, objs)) {
         DWORD gle = GetLastError();

         printf("GLP-DXI-ITEM name=%s lock failed gle=%lu(%s)\n", name, (unsigned long)gle,
                dxi_wgl_error_text(gle));
         reason = "lock";
         goto out;
      }
   }
   locked = 1;

   if (!dxi_gl_attach(s, GL_TEXTURE_2D, gtex, -1, 0)) {
      reason = "framebuffer";
      goto out;
   }
   if (!dxi_gl_read(w, h, glbuf) || !dxi_check_quadrants(glbuf, w, h, 0, name)) {
      reason = "mismatch_d3d_to_gl";
      goto out;
   }
   printf("GLP-DXI-ITEM name=%s d3d_to_gl=ok pixels=%u\n", name, w * h);
   if (!dxi_gl_clear_quadrants(w, h, 1, 0x0fu)) {
      reason = "gl_write";
      goto out;
   }
   {
      HANDLE objs[1];
      DWORD gle = 0;

      objs[0] = obj;
      SetLastError(0);
      if (!s->nv.UnlockObjects(idev10, 1, objs)) {
         gle = GetLastError();
         printf("GLP-DXI-ITEM name=%s unlock failed gle=%lu(%s)\n", name, (unsigned long)gle,
                dxi_wgl_error_text(gle));
         reason = "unlock";
         goto out;
      }
      locked = 0;
   }

   /* D3D10 读回：STAGING 纹理 + CopyResource + Map。 */
   {
      D3D10_TEXTURE2D_DESC sd = td;

      sd.Usage = D3D10_USAGE_STAGING;
      sd.BindFlags = 0;
      sd.CPUAccessFlags = D3D10_CPU_ACCESS_READ;
      sd.MiscFlags = 0;
      hr = dev10->lpVtbl->CreateTexture2D(dev10, &sd, NULL, &stg10);
      if (FAILED(hr) || stg10 == NULL) {
         printf("GLP-DXI-ITEM name=%s create_staging10 hr=0x%08lx\n", name, (unsigned long)hr);
         reason = "d3d_readback";
         goto out;
      }
      dev10->lpVtbl->CopyResource(dev10, (ID3D10Resource *)stg10, (ID3D10Resource *)tex10);
      {
         D3D10_MAPPED_TEXTURE2D m;

         memset(&m, 0, sizeof(m));
         hr = stg10->lpVtbl->Map(stg10, 0, D3D10_MAP_READ, 0, &m);
         if (FAILED(hr) || m.pData == NULL) {
            printf("GLP-DXI-ITEM name=%s map10 hr=0x%08lx\n", name, (unsigned long)hr);
            reason = "d3d_readback";
            goto out;
         }
         d3dbuf = malloc((size_t)w * h * 4);
         if (d3dbuf != NULL) {
            for (y = 0; y < h; y++)
               memcpy(d3dbuf + (size_t)y * w * 4,
                      (const unsigned char *)m.pData + (size_t)y * m.RowPitch, (size_t)w * 4);
         }
         stg10->lpVtbl->Unmap(stg10, 0);
      }
   }
   if (d3dbuf == NULL) {
      reason = "out_of_memory";
      goto out;
   }
   if (!dxi_check_quadrants(d3dbuf, w, h, 1, name)) {
      reason = "mismatch_gl_to_d3d";
      goto out;
   }
   printf("GLP-DXI-ITEM name=%s gl_to_d3d=ok pixels=%u\n", name, w * h);
   ok = 1;

out:
   if (locked) {
      HANDLE objs[1];

      objs[0] = obj;
      s->nv.UnlockObjects(idev10, 1, objs);
   }
   if (obj != NULL)
      s->nv.UnregisterObject(idev10, obj);
   if (idev10 != NULL)
      s->nv.CloseDevice(idev10);
   if (gtex != 0)
      glDeleteTextures(1, &gtex);
   if (stg10 != NULL)
      stg10->lpVtbl->Release(stg10);
   if (tex10 != NULL)
      tex10->lpVtbl->Release(tex10);
   if (dev10 != NULL)
      dev10->lpVtbl->Release(dev10);
   free(cpu);
   free(glbuf);
   free(d3dbuf);
   dxi_test(s, name, ok, reason);
}

/* ---- 建交换链 ------------------------------------------------------------------- */

/* 在隐藏窗口上建一个 64×64 的交换链并取后备缓冲。只建不 Present，屏幕不出现画面。 */
static void
dxi_make_swapchain(dxi_state *s)
{
   DXGI_SWAP_CHAIN_DESC sd;
   HRESULT hr;

   if (s->dev == NULL || s->hwnd == NULL)
      return;

   memset(&sd, 0, sizeof(sd));
   sd.BufferDesc.Width = GLPROBE_DXI_SIZE;
   sd.BufferDesc.Height = GLPROBE_DXI_SIZE;
   sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   sd.SampleDesc.Count = 1;
   sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
   sd.BufferCount = 2;
   sd.OutputWindow = s->hwnd;
   sd.Windowed = TRUE;
   sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
   hr = s->factory->lpVtbl->CreateSwapChain(s->factory, (IUnknown *)s->dev, &sd, &s->swapchain);
   if (FAILED(hr) || s->swapchain == NULL) {
      printf("GLP-DXI-ITEM create_swapchain %ux%u hr=0x%08lx\n", GLPROBE_DXI_SIZE,
             GLPROBE_DXI_SIZE, (unsigned long)hr);
      s->swapchain = NULL;
      return;
   }
   hr = s->swapchain->lpVtbl->GetBuffer(s->swapchain, 0, &IID_ID3D11Texture2D,
                                       (void **)&s->backbuffer);
   if (FAILED(hr) || s->backbuffer == NULL) {
      printf("GLP-DXI-ITEM swapchain_getbuffer hr=0x%08lx\n", (unsigned long)hr);
      s->backbuffer = NULL;
   }
}

/* ---- 入口 ----------------------------------------------------------------------- */

/*
 * -dxi 的入口。先建 GL 上下文、查扩展串、取入口，再按适配器逐个开互操作设备（第一个成功
 * 的留下），然后是交换链、环境行与十个子测试。扩展不支持或上下文建不成时整组 SKIP，
 * 环境行照打。
 */
static void
glprobe_run_dxi(HDC hdc, HWND hwnd, PFNWGLCREATECONTEXTATTRIBSARBPROC create, int *pass, int *fail)
{
   dxi_state s;
   dxi_adapter adapters[DXI_MAX_ADAPTERS];
   dxi_pfn_create_device create11 = NULL;
   dxi_pfn_create_factory1 create_factory = NULL;
   HGLRC ctx = NULL;
   const char *ext = NULL;
   int has_interop = 0;
   int has_interop2 = 0;
   int can_interop = 0;
   int n_missing_nv = 0;
   int n_missing_gl = 0;
   int chosen = -1;
   int n_adapters = 0;
   int order[DXI_MAX_ADAPTERS];
   int i;
   int major = 0, minor = 0;

   memset(&s, 0, sizeof(s));
   memset(adapters, 0, sizeof(adapters));
   s.pass = pass;
   s.fail = fail;
   s.hwnd = hwnd;

   /* ---- 运行时与 GL 上下文 ---- */
   s.mods.d3d11 = LoadLibraryA("d3d11.dll");
   s.mods.d3d10_1 = LoadLibraryA("d3d10_1.dll");
   s.mods.dxgi = LoadLibraryA("dxgi.dll");
   if (s.mods.d3d11 != NULL)
      create11 = (dxi_pfn_create_device)(void *)GetProcAddress(s.mods.d3d11, "D3D11CreateDevice");
   if (s.mods.dxgi != NULL)
      create_factory = (dxi_pfn_create_factory1)(void *)GetProcAddress(s.mods.dxgi,
                                                                      "CreateDXGIFactory1");
   if (create11 == NULL || create_factory == NULL) {
      printf("GLP-DXI reason=no_d3d11 detail=d3d11.dll=%s dxgi.dll=%s create_device=%s\n",
             s.mods.d3d11 != NULL ? "loaded" : "missing", s.mods.dxgi != NULL ? "loaded" : "missing",
             create11 != NULL ? "present" : "absent");
      dxi_skip_all("no_d3d11");
      goto out;
   }

   if (create != NULL)
      ctx = glprobe_make_context(hdc, create, &major, &minor);
   if (ctx == NULL) {
      printf("GLP-DXI reason=no_context detail=no_core_context_4_6_to_3_2\n");
   }

   ext = dxi_wgl_extensions(hdc);
   has_interop = (ext != NULL) && glprobe_has_extension(ext, "WGL_NV_DX_interop");
   has_interop2 = (ext != NULL) && glprobe_has_extension(ext, "WGL_NV_DX_interop2");
   printf("GLP-DXEXT wgl_nv_dx_interop=%d wgl_nv_dx_interop2=%d\n", has_interop, has_interop2);
   if (ext == NULL)
      printf("GLP-DXI-ITEM wgl_extensions=absent\n");

   if (ctx != NULL) {
      n_missing_gl = glprobe_gl_load(&s.gl, 0, 0);
      n_missing_gl += dxi_gl_load(&s.dgl);
      if (n_missing_gl != 0)
         printf("GLP-DXI-ITEM gl_entry_points missing=%d\n", n_missing_gl);
      printf("GLP-DXI-ITEM gl_context version=%d.%d\n", major, minor);
   }
   can_interop = (ctx != NULL) && has_interop && has_interop2 && n_missing_gl == 0;
   if (can_interop) {
      n_missing_nv = dxi_nv_load(&s.nv);
      if (n_missing_nv != 0)
         printf("GLP-DXI-ITEM interop_entry_points missing=%d\n", n_missing_nv);
   }

   /* ---- 适配器：按公共规则排次序，第一个开得成互操作设备的留下 ---- */
   {
      HRESULT hr = create_factory(&IID_IDXGIFactory1, (void **)&s.factory);

      if (FAILED(hr) || s.factory == NULL) {
         printf("GLP-DXI-ITEM create_dxgi_factory hr=0x%08lx\n", (unsigned long)hr);
         s.factory = NULL;
      }
   }
   if (s.factory != NULL) {
      n_adapters = dxi_enum_adapters(s.factory, adapters, &chosen);
      for (i = 0; i < n_adapters; i++)
         order[i] = i;
      if (chosen > 0 && chosen < n_adapters) {
         int k;

         order[0] = chosen;
         for (i = 1, k = 0; k < n_adapters; k++) {
            if (k != chosen)
               order[i++] = k;
         }
      }
   }

   for (i = 0; i < n_adapters; i++) {
      dxi_adapter *a = &adapters[order[i]];
      ID3D11DeviceContext *ctx11 = NULL;
      ID3D11Device *dev = dxi_make_device(a->ad, create11, &ctx11);
      HANDLE idev = NULL;

      if (dev == NULL)
         continue;
      if (can_interop) {
         DWORD gle;

         SetLastError(0);
         idev = s.nv.OpenDevice(dev);
         gle = GetLastError();
         if (idev == NULL) {
            printf("GLP-DXI-ITEM open_device idx=%d luid=0x%08x:0x%08x result=failed gle=%lu(%s)\n",
                   order[i], (unsigned)a->luid.HighPart, (unsigned)a->luid.LowPart, (unsigned long)gle,
                   dxi_wgl_error_text(gle));
         } else {
            printf("GLP-DXI-ITEM open_device idx=%d luid=0x%08x:0x%08x result=ok\n", order[i],
                   (unsigned)a->luid.HighPart, (unsigned)a->luid.LowPart);
         }
      }
      if (idev != NULL) {
         /* 第一个开得成互操作设备的适配器留下。 */
         if (s.dev != NULL && s.dev != dev) {
            /* 释放先前的备用设备，改用它。 */
            s.dev->lpVtbl->Release(s.dev);
            s.ctx->lpVtbl->Release(s.ctx);
         }
         s.idev = idev;
         s.dev = dev;
         s.ctx = ctx11;
         s.ad = a->ad;
         s.luid = a->luid;
         break;
      }
      if (s.dev == NULL) {
         /* 备用的第一个设备：扩展不可用时也要有设备打环境行。 */
         s.dev = dev;
         s.ctx = ctx11;
         s.ad = a->ad;
         s.luid = a->luid;
      } else {
         dev->lpVtbl->Release(dev);
         ctx11->lpVtbl->Release(ctx11);
      }
      if (idev != NULL)
         s.nv.CloseDevice(idev);
   }
   if (s.dev == NULL) {
      printf("GLP-DXI-ITEM create_device result=none adapters=%d\n", n_adapters);
   } else if (s.idev == NULL && can_interop) {
      printf("GLP-DXI-ITEM open_device result=none adapters=%d\n", n_adapters);
   }

   dxi_make_swapchain(&s);
   dxi_print_env(&s);

   /* ---- 前置条件不满足时整组按原因收尾 ---- */
   if (ctx == NULL) {
      dxi_skip_all("no_context");
      goto out;
   }
   if (!has_interop || !has_interop2) {
      dxi_skip_all("no_extension");
      goto out;
   }
   if (n_missing_gl != 0 || n_missing_nv != 0) {
      dxi_fail_all("missing_entry_point");
      goto out;
   }
   if (s.dev == NULL || s.idev == NULL) {
      dxi_fail_all("no_interop_device");
      goto out;
   }

   s.gl.GenFramebuffers(1, &s.fbo);
   if (s.fbo == 0) {
      printf("GLP-DXI-ITEM gen_framebuffers failed\n");
      dxi_fail_all("no_framebuffer");
      goto out;
   }

   dxi_case_tex_nthandle(&s);
   dxi_case_tex_kmt(&s);
   dxi_case_tex_plain(&s);
   dxi_case_rb_backbuffer(&s);
   dxi_case_cube(&s);
   dxi_case_array(&s);
   dxi_case_buffer(&s);
   dxi_case_tex3d(&s);
   dxi_case_write_discard(&s);
   dxi_case_d3d10(&s);

   s.gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

out:
   /* 释放次序：先注销与释放 D3D 资源，再关互操作设备（要 current 的 GL 上下文），
    * 最后关设备与上下文。 */
   if (s.fbo != 0 && ctx != NULL && n_missing_gl == 0)
      s.gl.DeleteFramebuffers(1, &s.fbo);
   if (s.backbuffer != NULL)
      s.backbuffer->lpVtbl->Release(s.backbuffer);
   if (s.swapchain != NULL)
      s.swapchain->lpVtbl->Release(s.swapchain);
   if (s.idev != NULL)
      s.nv.CloseDevice(s.idev);
   if (s.ctx != NULL)
      s.ctx->lpVtbl->Release(s.ctx);
   if (s.dev != NULL)
      s.dev->lpVtbl->Release(s.dev);
   if (s.factory != NULL)
      s.factory->lpVtbl->Release(s.factory);
   for (i = 0; i < n_adapters; i++) {
      if (adapters[i].ad != NULL)
         adapters[i].ad->lpVtbl->Release(adapters[i].ad);
   }
   if (ctx != NULL) {
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(ctx);
   }
   if (s.mods.d3d11 != NULL)
      FreeLibrary(s.mods.d3d11);
   if (s.mods.d3d10_1 != NULL)
      FreeLibrary(s.mods.d3d10_1);
   if (s.mods.dxgi != NULL)
      FreeLibrary(s.mods.dxgi);
}

#endif /* GLPROBE_DXI_H */
