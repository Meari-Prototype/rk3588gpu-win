/*
 * gpu-win/mesa/tests/glprobe/glprobe_glx.h：glprobe -glexport，经 wglMesaGLInterop* 导出 GL 对象。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：GL-ZINK-EXP
 *
 * 导出路径与 OpenCL 的 GL 共享相同：wglMesaGLInteropExportObject 交出一个 NT 句柄与布局
 * （修饰符、行距、缓冲的偏移与大小），调用方用 CloseHandle 关闭句柄。本组在同一进程里把句柄
 * 交给 D3D12（与二维纹理另交 D3D11）打开，读回内容与 GL 写进去的图样逐字节比对，以此证明
 * 句柄指向的内存与 GL 对象的内容相同。二维纹理报出的行距由 glx_case_tex2d 核对它与
 * glx_linear_stride 独立算出的线性行距相等。
 *
 * 子测试：
 *   glx_buf          16384 字节的 GL 缓冲，字节 i = (i*7+3) & 0xff；导出后按 D3D12 读回全部字节。
 *   glx_tex2d        64×64 GL_RGBA8 单级纹理，像素 (x,y) = (x*4, y*4, 0x80, 0xff)；导出后按报出的
 *                    行距由 D3D12 读回逐像素比对，再按 D3D11 OpenSharedResource1 打开，核描述并经
 *                    STAGING 纹理读回比对。D3D11 打不开说明导出的分配没有有效的表面描述。
 *   glx_tex_npot     60×40 与 33×7 两个 GL_RGBA8 纹理，图样同 glx_tex2d；行距 256 与 192。
 *   glx_rb           128×32 GL_RGBA8 渲染缓冲，经帧缓冲对象清成 (0.25, 0.5, 0.75, 1.0)；
 *                    读回每像素 40 80 bf ff，每通道允许差 1。
 *   glx_rebind_keep  64×64 纹理挂在帧缓冲对象上清成红再导出，读回全红；不关句柄，GL 把同一
 *                    纹理清成蓝，同一句柄再读回全蓝（导出之后 GL 的渲染落在导出的内存上）。
 *   glx_twice        同一纹理导出两次：两个句柄不同、都能打开且内容相同；关掉第一个后用第二个
 *                    再读一次。
 *   glx_array        4 层 64×64 GL_RGBA8 二维数组，层 L 填 (L*0x40, 0x10, 0x20, 0xff)。
 *   glx_3d           16×16×8 GL_RGBA8 三维纹理，片 z 填 (z*0x20, 0x30, 0x40, 0xff)。
 *   glx_formats      cl_khr_gl_sharing 格式表里的每个带位宽的颜色格式建 16×16 纹理并导出，
 *                    每个格式一行 GLX-FMT；导出成功的读回首行逐字节比对，失败的记 rejected。
 *   glx_reject       4 采样的 GL_TEXTURE_2D_MULTISAMPLE 必须导出失败；GL_DEPTH_COMPONENT24
 *                    纹理只打印返回码与读数。
 *
 * 层距与片距按 PanVK 的线性布局独立算（glx_linear_slice），与 glx_linear_stride 同出处。
 * 环境行 GLX-INFO 先于全部子测试打印：三个入口取不到（系统 OpenGL 没有本项目的 WGL 前端）时
 * 写 entry=absent，整组 SKIP reason=no_interop_entry；取到时写设备查询的返回码、版本、厂商号、
 * 设备号与设备 UUID，查询不成功时整组 FAIL。
 *
 * 同步：导出前 glFinish；导出后照 OpenCL 一侧的做法调 wglMesaGLInteropFlushObjects 取 GLsync，
 * 在 CPU 上等它完成，再让 D3D 读。
 *
 * D3D12 打开句柄得到什么对象由分配自带的运行时私有数据决定：整块内存（缓冲）打开成
 * ID3D12Heap，在偏移 0 放一个缓冲后按原始字节复制；专用于二维纹理的分配打开成
 * ID3D12Resource，按 GetCopyableFootprints 复制出来，再按报出的行距逐行排回。两种都把结果
 * 排成"行距 × 行数"的线性字节，比对按报出的行距取像素。打开成资源时 D3D 按分配上的资源描述
 * 读，排回与比对用同一个报出的行距，读回相符只证明内容相同，不证明行距与真实布局相符。
 * 打开成堆时读回的是原始字节：缓冲没有行距；二维纹理的分配被打开成堆时，按报出的行距取像素
 * 的比对同时核了行距。二维数组的专用分配同样打开成资源（DepthOrArraySize 为层数），逐层按
 * 子资源复制，排到独立算出的层距上；三维纹理的分配只写堆，打开成堆，按报出的行距与独立算出
 * 的片距从原始字节取像素，行距与片距都被核到。
 *
 * D3D12、D3D11 与 DXGI 的入口都在运行时经 LoadLibraryA 取，不链它们的导入库。适配器按
 * tests\common\adapterpick.h 的公共规则挑（开发板上是 RK3588 的 GPU 适配器），没有候选时取
 * 序号 0。
 *
 * 屏幕上不出现画面：GL 一侧只往缓冲与纹理里写数据，或经帧缓冲对象清除纹理与渲染缓冲，不画
 * 图元、不 SwapBuffers；D3D 一侧只复制与读回，不建交换链、不 Present。
 *
 * 本文件用 glprobe_dxi.h 的适配器类型查询、宽字符转换与 D3D11 入口类型，包含点必须在它之后。
 */
#ifndef GLPROBE_GLX_H
#define GLPROBE_GLX_H

#include <windows.h>

#include <initguid.h> /* 以下头的 GUID 在本文件定义，不链 uuid.lib */
#include <dxgi1_2.h>
#include <d3d11_1.h>
#include <d3d12.h>

#include <GL/gl.h>
#include <GL/wglext.h>
#include <GL/mesa_glinterop.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "glprobe_tess.h"
#include "glprobe_dxi.h"
#include "../common/adapterpick.h"

/* ---- 尺寸、图样与期望值 ---------------------------------------------------------- */

/* glx_buf 的字节数。 */
#define GLX_BUF_BYTES 16384u

/* glx_tex2d 的边长与每像素字节数（GL_RGBA8）。 */
#define GLX_TEX_W 64u
#define GLX_TEX_H 64u
#define GLX_TEX_BPP 4u

/* D3D 一侧等 GPU 的上限（毫秒）。 */
#define GLX_GPU_WAIT_MS 10000u

/* 导出后等 GLsync 的上限（纳秒）。 */
#define GLX_SYNC_WAIT_NS 10000000000ull

/* 导出的二维纹理报的修饰符：drm_fourcc.h 的 DRM_FORMAT_MOD_LINEAR。 */
#define GLX_MOD_LINEAR UINT64_C(0)

/* DXGI_FORMAT_R8G8B8A8_UNORM 的值，GL_RGBA8 在 D3D 一侧的对应格式。 */
#define GLX_DXGI_RGBA8 28u

/*
 * PanVK 线性布局的行距：ALIGN(宽 × 每像素字节, max(格式行对齐, 64))。非压缩格式在 v10 上的
 * 行对齐不超过 64，因此取 64。出处：mesa src/panfrost/lib/pan_mod.c 的
 * pan_mod_linear_init_slice_layout；导出路径报的是 vkGetImageSubresourceLayout 的结果，这里
 * 独立算一份作期望。
 */
static uint32_t
glx_linear_stride(uint32_t width, uint32_t bpp)
{
   const uint32_t row = width * bpp;

   return (row + 63u) & ~63u;
}

/*
 * PanVK 线性布局的片距：ALIGN(行距 × 高, 64)，同出处。单级 mip 时二维数组的层距是
 * ALIGN(片距 × 深, 64)，深为 1，与片距相同；三维纹理第 z 片从 z × 片距起。
 */
static uint32_t
glx_linear_slice(uint32_t stride, uint32_t height)
{
   return (stride * height + 63u) & ~63u;
}

/* 一次读回最多的层数或片数（glx_array 4 层、glx_3d 8 片）。 */
#define GLX_MAX_LAYERS 8u

/* glx_formats 的边长；glx_tex_npot、glx_rb、glx_array、glx_3d 的尺寸写在各自的子测试里。 */
#define GLX_FMT_SIZE 16u

/* glx_buf 的图样。 */
static unsigned char
glx_buf_byte(uint32_t i)
{
   return (unsigned char)((i * 7u + 3u) & 0xffu);
}

/* glx_tex2d 的图样：像素 (x,y) 的第 c 个通道。 */
static unsigned char
glx_tex_byte(uint32_t x, uint32_t y, uint32_t c)
{
   switch (c) {
   case 0:
      return (unsigned char)((x * 4u) & 0xffu);
   case 1:
      return (unsigned char)((y * 4u) & 0xffu);
   case 2:
      return 0x80u;
   default:
      return 0xffu;
   }
}

/* 子测试的名字，按执行次序；整组跳过或整组失败时按这个表逐行打印。 */
#define GLX_CASE_COUNT 10

static const char *const glp_glx_cases[GLX_CASE_COUNT] = {
   "glx_buf",   "glx_tex2d", "glx_tex_npot", "glx_rb",      "glx_rebind_keep",
   "glx_twice", "glx_array", "glx_3d",       "glx_formats", "glx_reject",
};

/* ---- 状态 ------------------------------------------------------------------------- */

typedef HRESULT(WINAPI *glx_pfn_create_device12)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);

typedef struct {
   int *pass;
   int *fail;

   /* GL 一侧 */
   HDC hdc;
   HGLRC ctx;
   glprobe_gl gl;
   PFNGLCLIENTWAITSYNCPROC ClientWaitSync;
   PFNGLDELETESYNCPROC DeleteSync;
   /* 数组、三维、渲染缓冲与多重采样纹理用到的 3.x 入口 */
   PFNGLTEXIMAGE3DPROC TexImage3D;
   PFNGLTEXIMAGE2DMULTISAMPLEPROC TexImage2DMultisample;
   PFNGLGENRENDERBUFFERSPROC GenRenderbuffers;
   PFNGLBINDRENDERBUFFERPROC BindRenderbuffer;
   PFNGLRENDERBUFFERSTORAGEPROC RenderbufferStorage;
   PFNGLFRAMEBUFFERRENDERBUFFERPROC FramebufferRenderbuffer;
   PFNGLDELETERENDERBUFFERSPROC DeleteRenderbuffers;
   PFNWGLMESAGLINTEROPQUERYDEVICEINFOPROC QueryDeviceInfo;
   PFNWGLMESAGLINTEROPEXPORTOBJECTPROC ExportObject;
   PFNWGLMESAGLINTEROPFLUSHOBJECTSPROC FlushObjects;

   /* 运行时库与适配器 */
   HMODULE d3d12_dll;
   HMODULE d3d11_dll;
   HMODULE dxgi_dll;
   IDXGIFactory1 *factory;
   IDXGIAdapter1 *adapter;

   /* D3D12：设备、直接队列、一个命令表与完成栅栏 */
   ID3D12Device *dev12;
   ID3D12CommandQueue *queue;
   ID3D12CommandAllocator *alloc;
   ID3D12GraphicsCommandList *list;
   ID3D12Fence *fence;
   HANDLE event;
   UINT64 fence_value;

   /* D3D11：按 NT 句柄打开要 ID3D11Device1 */
   ID3D11Device *dev11;
   ID3D11Device1 *dev11_1;
   ID3D11DeviceContext *ctx11;
} glx_state;

/* ---- 输出行 ----------------------------------------------------------------------- */

static void
glx_test(glx_state *s, const char *name, int ok, const char *reason)
{
   if (ok) {
      (*s->pass)++;
      printf("TEST %s PASS\n", name);
   } else {
      (*s->fail)++;
      printf("TEST %s FAIL reason=%s\n", name, reason != NULL ? reason : "mismatch");
   }
}

static void
glx_skip_one(const char *name, const char *reason)
{
   printf("TEST %s SKIP reason=%s\n", name, reason);
}

static void
glx_skip_all(const char *reason)
{
   int i;

   for (i = 0; i < GLX_CASE_COUNT; i++)
      glx_skip_one(glp_glx_cases[i], reason);
}

static void
glx_fail_all(glx_state *s, const char *reason)
{
   int i;

   for (i = 0; i < GLX_CASE_COUNT; i++)
      glx_test(s, glp_glx_cases[i], 0, reason);
}

/* MESA_GLINTEROP_* 返回码的名字（取值见 include/GL/mesa_glinterop.h）。 */
static const char *
glx_rc_name(int rc)
{
   switch (rc) {
   case MESA_GLINTEROP_SUCCESS:
      return "SUCCESS";
   case MESA_GLINTEROP_OUT_OF_RESOURCES:
      return "OUT_OF_RESOURCES";
   case MESA_GLINTEROP_OUT_OF_HOST_MEMORY:
      return "OUT_OF_HOST_MEMORY";
   case MESA_GLINTEROP_INVALID_OPERATION:
      return "INVALID_OPERATION";
   case MESA_GLINTEROP_INVALID_VERSION:
      return "INVALID_VERSION";
   case MESA_GLINTEROP_INVALID_DISPLAY:
      return "INVALID_DISPLAY";
   case MESA_GLINTEROP_INVALID_CONTEXT:
      return "INVALID_CONTEXT";
   case MESA_GLINTEROP_INVALID_TARGET:
      return "INVALID_TARGET";
   case MESA_GLINTEROP_INVALID_OBJECT:
      return "INVALID_OBJECT";
   case MESA_GLINTEROP_INVALID_MIP_LEVEL:
      return "INVALID_MIP_LEVEL";
   case MESA_GLINTEROP_UNSUPPORTED:
      return "UNSUPPORTED";
   default:
      return "unknown";
   }
}

/* 清掉此前留下的 GL 错误。 */
static void
glx_clear_gl_errors(void)
{
   while (glGetError() != GL_NO_ERROR) {
      /* 逐个取走 */
   }
}

/* ---- 入口与设备信息 --------------------------------------------------------------- */

/* 取三个 wglMesaGLInterop* 入口；返回取到的个数。它们不在 opengl32 的导出表里，只能经
 * wglGetProcAddress 取，名字见 mesa src/gallium/frontends/wgl/stw_getprocaddress.c。 */
static int
glx_load_interop(glx_state *s)
{
   s->QueryDeviceInfo = (PFNWGLMESAGLINTEROPQUERYDEVICEINFOPROC)(void *)wglGetProcAddress(
      "wglMesaGLInteropQueryDeviceInfo");
   s->ExportObject =
      (PFNWGLMESAGLINTEROPEXPORTOBJECTPROC)(void *)wglGetProcAddress("wglMesaGLInteropExportObject");
   s->FlushObjects =
      (PFNWGLMESAGLINTEROPFLUSHOBJECTSPROC)(void *)wglGetProcAddress("wglMesaGLInteropFlushObjects");
   return (s->QueryDeviceInfo != NULL) + (s->ExportObject != NULL) + (s->FlushObjects != NULL);
}

/* 查设备信息并打印 GLX-INFO；返回查询的返回码。结构用第 4 版（含设备 UUID）。 */
static int
glx_query_info(glx_state *s, uint32_t *vendor_out)
{
   struct mesa_glinterop_device_info info;
   char uuid[UUID_SIZE * 2 + 1];
   int rc;
   int i;

   memset(&info, 0, sizeof(info));
   info.version = 4;
   rc = s->QueryDeviceInfo(s->hdc, s->ctx, &info);
   if (rc != MESA_GLINTEROP_SUCCESS) {
      printf("GLX-INFO entry=present rc=%d(%s)\n", rc, glx_rc_name(rc));
      return rc;
   }
   /* 被调方支持的版本低于 3 时没有 UUID 字段。 */
   if (info.version >= 3) {
      for (i = 0; i < UUID_SIZE; i++)
         snprintf(uuid + i * 2, 3, "%02x", (unsigned)(unsigned char)info.device_uuid[i]);
   } else {
      snprintf(uuid, sizeof(uuid), "none");
   }
   printf("GLX-INFO entry=present rc=%d(%s) version=%u vendor=0x%08x device=0x%08x uuid=%s\n", rc,
          glx_rc_name(rc), (unsigned)info.version, (unsigned)info.vendor_id,
          (unsigned)info.device_id, uuid);
   *vendor_out = info.vendor_id;
   return rc;
}

/* ---- D3D 一侧的环境 --------------------------------------------------------------- */

/* 枚举适配器，按公共规则挑一个；没有候选时取序号 0。每个适配器打印一行。 */
static int
glx_pick_adapter(glx_state *s)
{
   adpick_adapter in[ADPICK_MAX_ADAPTERS];
   IDXGIAdapter1 *ads[ADPICK_MAX_ADAPTERS];
   char descs[ADPICK_MAX_ADAPTERS][128];
   adpick_result res;
   int n = 0;
   int pick;
   int i;

   memset(in, 0, sizeof(in));
   memset(ads, 0, sizeof(ads));
   for (i = 0; i < ADPICK_MAX_ADAPTERS; i++) {
      DXGI_ADAPTER_DESC1 desc;
      IDXGIAdapter1 *ad = NULL;
      UINT bits = 0;
      ULONG st;
      HRESULT hr = s->factory->lpVtbl->EnumAdapters1(s->factory, (UINT)i, &ad);

      if (hr == DXGI_ERROR_NOT_FOUND)
         break;
      if (FAILED(hr) || ad == NULL) {
         printf("GLX-D3D enumerate_adapters idx=%d hr=0x%08lx\n", i, (unsigned long)hr);
         break;
      }
      memset(&desc, 0, sizeof(desc));
      if (FAILED(ad->lpVtbl->GetDesc1(ad, &desc))) {
         ad->lpVtbl->Release(ad);
         break;
      }
      ads[n] = ad;
      dxi_utf8(desc.Description, descs[n], sizeof(descs[n]));
      st = dxi_adapter_type(desc.AdapterLuid, &bits);
      in[n].desc = descs[n];
      in[n].vendor_id = desc.VendorId;
      in[n].luid_high = (uint32_t)desc.AdapterLuid.HighPart;
      in[n].luid_low = desc.AdapterLuid.LowPart;
      in[n].type_bits = bits;
      in[n].type_query_ok = (st == 0);
      in[n].type_query_status = st;
      n++;
   }
   if (n == 0) {
      printf("GLX-D3D adapters=0\n");
      return 0;
   }

   memset(&res, 0, sizeof(res));
   adpick_select(in, n, &res);
   pick = res.chosen >= 0 ? res.chosen : 0;
   for (i = 0; i < n; i++) {
      printf("GLX-D3D adapter[%d] desc=\"%s\" vendor=0x%08x luid=0x%08x:0x%08x pick=%s%s\n", i,
             descs[i], (unsigned)in[i].vendor_id, (unsigned)in[i].luid_high,
             (unsigned)in[i].luid_low, adpick_reason_text(res.reason[i], in[i].type_query_ok),
             (i == pick && res.chosen < 0) ? " used=default_first" : (i == pick ? " used=yes" : ""));
   }
   for (i = 0; i < n; i++) {
      if (i == pick)
         s->adapter = ads[i];
      else
         ads[i]->lpVtbl->Release(ads[i]);
   }
   return 1;
}

/* 建 D3D12 设备、直接队列、命令表与栅栏。失败时打印步骤与 hr，返回 0。 */
static int
glx_d3d12_init(glx_state *s)
{
   static const D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0,
                                               D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
   glx_pfn_create_device12 create;
   const char *step = "LoadLibraryA(d3d12.dll)";
   HRESULT hr = E_FAIL;

   s->d3d12_dll = LoadLibraryA("d3d12.dll");
   if (s->d3d12_dll == NULL) {
      printf("GLX-D3D d3d12 step=\"%s\" gle=%lu\n", step, (unsigned long)GetLastError());
      return 0;
   }
   create = (glx_pfn_create_device12)(void *)GetProcAddress(s->d3d12_dll, "D3D12CreateDevice");
   if (create == NULL) {
      printf("GLX-D3D d3d12 step=\"GetProcAddress(D3D12CreateDevice)\" result=absent\n");
      return 0;
   }
   step = "D3D12CreateDevice(11_0)";
   hr = create((IUnknown *)s->adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device,
               (void **)&s->dev12);
   if (SUCCEEDED(hr)) {
      step = "CreateCommandQueue";
      hr = s->dev12->lpVtbl->CreateCommandQueue(s->dev12, &qd, &IID_ID3D12CommandQueue,
                                                (void **)&s->queue);
   }
   if (SUCCEEDED(hr)) {
      step = "CreateCommandAllocator";
      hr = s->dev12->lpVtbl->CreateCommandAllocator(s->dev12, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                    &IID_ID3D12CommandAllocator,
                                                    (void **)&s->alloc);
   }
   if (SUCCEEDED(hr)) {
      step = "CreateCommandList";
      hr = s->dev12->lpVtbl->CreateCommandList(s->dev12, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                               s->alloc, NULL, &IID_ID3D12GraphicsCommandList,
                                               (void **)&s->list);
   }
   if (SUCCEEDED(hr)) {
      step = "CommandList.Close";
      hr = s->list->lpVtbl->Close(s->list);
   }
   if (SUCCEEDED(hr)) {
      step = "CreateFence";
      hr = s->dev12->lpVtbl->CreateFence(s->dev12, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence,
                                         (void **)&s->fence);
   }
   if (SUCCEEDED(hr)) {
      step = "CreateEventW";
      s->event = CreateEventW(NULL, FALSE, FALSE, NULL);
      if (s->event == NULL)
         hr = HRESULT_FROM_WIN32(GetLastError());
   }
   if (FAILED(hr)) {
      printf("GLX-D3D d3d12 step=\"%s\" hr=0x%08lx\n", step, (unsigned long)hr);
      return 0;
   }
   printf("GLX-D3D d3d12 device=ok\n");
   return 1;
}

/* 建 D3D11 设备并取 ID3D11Device1。失败时打印 hr，返回 0。 */
static int
glx_d3d11_init(glx_state *s)
{
   static const D3D_FEATURE_LEVEL fls[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
   dxi_pfn_create_device create;
   D3D_FEATURE_LEVEL got = 0;
   HRESULT hr;

   s->d3d11_dll = LoadLibraryA("d3d11.dll");
   if (s->d3d11_dll == NULL) {
      printf("GLX-D3D d3d11 step=\"LoadLibraryA(d3d11.dll)\" gle=%lu\n",
             (unsigned long)GetLastError());
      return 0;
   }
   create = (dxi_pfn_create_device)(void *)GetProcAddress(s->d3d11_dll, "D3D11CreateDevice");
   if (create == NULL) {
      printf("GLX-D3D d3d11 step=\"GetProcAddress(D3D11CreateDevice)\" result=absent\n");
      return 0;
   }
   hr = create((IDXGIAdapter *)s->adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, fls,
               (UINT)(sizeof(fls) / sizeof(fls[0])), D3D11_SDK_VERSION, &s->dev11, &got,
               &s->ctx11);
   if (FAILED(hr) || s->dev11 == NULL || s->ctx11 == NULL) {
      printf("GLX-D3D d3d11 step=\"D3D11CreateDevice(11_1,11_0)\" hr=0x%08lx\n",
             (unsigned long)hr);
      return 0;
   }
   hr = s->dev11->lpVtbl->QueryInterface(s->dev11, &IID_ID3D11Device1, (void **)&s->dev11_1);
   if (FAILED(hr) || s->dev11_1 == NULL) {
      printf("GLX-D3D d3d11 step=\"QueryInterface(ID3D11Device1)\" hr=0x%08lx\n",
             (unsigned long)hr);
      s->dev11_1 = NULL;
      return 0;
   }
   printf("GLX-D3D d3d11 device=ok fl=%u.%u\n", (unsigned)(got >> 12),
          (unsigned)((got >> 8) & 0xf));
   return 1;
}

/* 取 DXGI 工厂与适配器；返回 0 表示没有可用的适配器（已打印原因）。 */
static int
glx_dxgi_init(glx_state *s)
{
   dxi_pfn_create_factory1 create;
   HRESULT hr;

   s->dxgi_dll = LoadLibraryA("dxgi.dll");
   if (s->dxgi_dll == NULL) {
      printf("GLX-D3D dxgi step=\"LoadLibraryA(dxgi.dll)\" gle=%lu\n",
             (unsigned long)GetLastError());
      return 0;
   }
   create = (dxi_pfn_create_factory1)(void *)GetProcAddress(s->dxgi_dll, "CreateDXGIFactory1");
   if (create == NULL) {
      printf("GLX-D3D dxgi step=\"GetProcAddress(CreateDXGIFactory1)\" result=absent\n");
      return 0;
   }
   hr = create(&IID_IDXGIFactory1, (void **)&s->factory);
   if (FAILED(hr) || s->factory == NULL) {
      printf("GLX-D3D dxgi step=\"CreateDXGIFactory1\" hr=0x%08lx\n", (unsigned long)hr);
      s->factory = NULL;
      return 0;
   }
   return glx_pick_adapter(s);
}

static void
glx_d3d_release(glx_state *s)
{
   if (s->ctx11 != NULL)
      s->ctx11->lpVtbl->Release(s->ctx11);
   if (s->dev11_1 != NULL)
      s->dev11_1->lpVtbl->Release(s->dev11_1);
   if (s->dev11 != NULL)
      s->dev11->lpVtbl->Release(s->dev11);
   if (s->list != NULL)
      s->list->lpVtbl->Release(s->list);
   if (s->alloc != NULL)
      s->alloc->lpVtbl->Release(s->alloc);
   if (s->queue != NULL)
      s->queue->lpVtbl->Release(s->queue);
   if (s->fence != NULL)
      s->fence->lpVtbl->Release(s->fence);
   if (s->dev12 != NULL)
      s->dev12->lpVtbl->Release(s->dev12);
   if (s->event != NULL)
      CloseHandle(s->event);
   if (s->adapter != NULL)
      s->adapter->lpVtbl->Release(s->adapter);
   if (s->factory != NULL)
      s->factory->lpVtbl->Release(s->factory);
   if (s->d3d11_dll != NULL)
      FreeLibrary(s->d3d11_dll);
   if (s->d3d12_dll != NULL)
      FreeLibrary(s->d3d12_dll);
   if (s->dxgi_dll != NULL)
      FreeLibrary(s->dxgi_dll);
}

/* ---- D3D12 读回 ------------------------------------------------------------------- */

static int
glx_cmd_begin(glx_state *s, const char *name)
{
   HRESULT hr = s->alloc->lpVtbl->Reset(s->alloc);

   if (SUCCEEDED(hr))
      hr = s->list->lpVtbl->Reset(s->list, s->alloc, NULL);
   if (FAILED(hr)) {
      printf("GLX-D3D12 test=%s step=reset hr=0x%08lx\n", name, (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 关闭命令表、提交并等栅栏。 */
static int
glx_cmd_submit_wait(glx_state *s, const char *name)
{
   ID3D12CommandList *lists[1];
   HRESULT hr = s->list->lpVtbl->Close(s->list);
   UINT64 value;
   DWORD wr;

   if (FAILED(hr)) {
      printf("GLX-D3D12 test=%s step=close hr=0x%08lx\n", name, (unsigned long)hr);
      return 0;
   }
   lists[0] = (ID3D12CommandList *)s->list;
   s->queue->lpVtbl->ExecuteCommandLists(s->queue, 1, lists);
   value = ++s->fence_value;
   hr = s->queue->lpVtbl->Signal(s->queue, s->fence, value);
   if (FAILED(hr)) {
      printf("GLX-D3D12 test=%s step=signal hr=0x%08lx\n", name, (unsigned long)hr);
      return 0;
   }
   if (s->fence->lpVtbl->GetCompletedValue(s->fence) >= value)
      return 1;
   hr = s->fence->lpVtbl->SetEventOnCompletion(s->fence, value, s->event);
   wr = SUCCEEDED(hr) ? WaitForSingleObject(s->event, GLX_GPU_WAIT_MS) : WAIT_FAILED;
   if (FAILED(hr) || wr != WAIT_OBJECT_0) {
      printf("GLX-D3D12 test=%s step=wait hr=0x%08lx wait=%lu removed=0x%08lx\n", name,
             (unsigned long)hr, (unsigned long)wr,
             (unsigned long)s->dev12->lpVtbl->GetDeviceRemovedReason(s->dev12));
      return 0;
   }
   return 1;
}

static HRESULT
glx_readback_buffer(glx_state *s, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES hp;
   D3D12_RESOURCE_DESC rd;

   memset(&hp, 0, sizeof(hp));
   hp.Type = D3D12_HEAP_TYPE_READBACK;
   hp.CreationNodeMask = 1;
   hp.VisibleNodeMask = 1;
   memset(&rd, 0, sizeof(rd));
   rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   rd.Width = bytes;
   rd.Height = 1;
   rd.DepthOrArraySize = 1;
   rd.MipLevels = 1;
   rd.Format = DXGI_FORMAT_UNKNOWN;
   rd.SampleDesc.Count = 1;
   rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   *out = NULL;
   return s->dev12->lpVtbl->CreateCommittedResource(s->dev12, &hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                    D3D12_RESOURCE_STATE_COPY_DEST, NULL,
                                                    &IID_ID3D12Resource, (void **)out);
}

/*
 * 读回缓冲映射后，按 rows 行、每行 row_bytes 字节从 src_pitch 的源排到 dst_pitch 的 out。
 * 整块原始字节时 rows 为 1、row_bytes 为总长。
 *
 * 读范围只到最后一行的 row_bytes 为止：GetCopyableFootprints 报的总长在末行不补到行距
 * （例如 60×40 RGBA8：行距 256、末行 240 字节、总长 39 × 256 + 240 = 10224），读回缓冲
 * 按这个总长建，按"行距 × 行数"算的读范围会超出缓冲，D3D12 运行时让 Map 返回
 * E_INVALIDARG。ID3D12Resource::Map 的 pReadRange 是子资源内的范围。
 */
static int
glx_readback_map(glx_state *s, const char *name, ID3D12Resource *rb, UINT64 src_offset,
                 UINT64 src_pitch, uint32_t rows, uint32_t row_bytes, uint32_t dst_pitch,
                 uint8_t *out)
{
   const D3D12_RANGE all = {
      0, (SIZE_T)(rows == 0 ? src_offset : src_offset + src_pitch * (rows - 1u) + row_bytes)};
   void *map = NULL;
   HRESULT hr = rb->lpVtbl->Map(rb, 0, &all, &map);
   uint32_t y;

   (void)s;
   if (FAILED(hr) || map == NULL) {
      printf("GLX-D3D12 test=%s step=map hr=0x%08lx\n", name, (unsigned long)hr);
      return 0;
   }
   for (y = 0; y < rows; y++)
      memcpy(out + (size_t)y * dst_pitch, (const uint8_t *)map + src_offset + y * src_pitch,
             row_bytes);
   rb->lpVtbl->Unmap(rb, 0, NULL);
   return 1;
}

/* 打开成堆：核大小，在偏移 0 放一个 size 字节的缓冲，按原始字节复制出来。 */
static int
glx_read_heap(glx_state *s, const char *name, ID3D12Heap *heap, uint32_t size, uint8_t *out)
{
   D3D12_HEAP_DESC hd;
   D3D12_RESOURCE_DESC rd;
   ID3D12Resource *placed = NULL;
   ID3D12Resource *rb = NULL;
   HRESULT hr;
   int ok = 0;

   memset(&hd, 0, sizeof(hd));
   g_step = "D3D12 heap GetDesc";
   heap->lpVtbl->GetDesc(heap, &hd);
   printf("GLX-D3D12 test=%s opened_as=heap size=%llu alignment=%llu heap_type=%u flags=0x%x\n",
          name, (unsigned long long)hd.SizeInBytes, (unsigned long long)hd.Alignment,
          (unsigned)hd.Properties.Type, (unsigned)hd.Flags);
   if (hd.SizeInBytes < size) {
      printf("GLX-D3D12 test=%s heap_too_small size=%llu need=%u\n", name,
             (unsigned long long)hd.SizeInBytes, size);
      return 0;
   }
   memset(&rd, 0, sizeof(rd));
   rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   rd.Width = size;
   rd.Height = 1;
   rd.DepthOrArraySize = 1;
   rd.MipLevels = 1;
   rd.Format = DXGI_FORMAT_UNKNOWN;
   rd.SampleDesc.Count = 1;
   rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   g_step = "D3D12 CreatePlacedResource";
   hr = s->dev12->lpVtbl->CreatePlacedResource(s->dev12, heap, 0, &rd, D3D12_RESOURCE_STATE_COMMON,
                                               NULL, &IID_ID3D12Resource, (void **)&placed);
   if (FAILED(hr) || placed == NULL) {
      printf("GLX-D3D12 test=%s step=CreatePlacedResource hr=0x%08lx\n", name, (unsigned long)hr);
      return 0;
   }
   hr = glx_readback_buffer(s, size, &rb);
   if (FAILED(hr) || rb == NULL) {
      printf("GLX-D3D12 test=%s step=create_readback hr=0x%08lx\n", name, (unsigned long)hr);
      goto done;
   }
   if (!glx_cmd_begin(s, name))
      goto done;
   g_step = "D3D12 copy heap buffer and wait";
   s->list->lpVtbl->CopyBufferRegion(s->list, rb, 0, placed, 0, size);
   if (!glx_cmd_submit_wait(s, name))
      goto done;
   ok = glx_readback_map(s, name, rb, 0, size, 1, size, size, out);
done:
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   placed->lpVtbl->Release(placed);
   return ok;
}

/*
 * 打开成二维纹理（含二维数组）：按 GetCopyableFootprints 逐层复制子资源 0..layers-1（单级
 * mip，子资源号即层号），再把第 L 层按 stride 排回 out + L × layer_pitch 起的 height 行。
 * 资源的级数不是 1 或层数不是 layers 时判失败。out 由调用方按 layer_pitch × layers 字节分配。
 */
static int
glx_read_texture(glx_state *s, const char *name, ID3D12Resource *res, const D3D12_RESOURCE_DESC *rd,
                 uint32_t stride, uint32_t height, uint32_t layers, uint32_t layer_pitch,
                 uint8_t *out)
{
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[GLX_MAX_LAYERS];
   D3D12_TEXTURE_COPY_LOCATION dst, src;
   ID3D12Resource *rb = NULL;
   UINT rows[GLX_MAX_LAYERS];
   UINT64 row_bytes[GLX_MAX_LAYERS];
   UINT64 total = 0;
   HRESULT hr;
   uint32_t l;
   int ok = 0;

   if (layers == 0 || layers > GLX_MAX_LAYERS || rd->MipLevels != 1 ||
       rd->DepthOrArraySize != layers) {
      printf("GLX-D3D12 test=%s shape_mismatch mips=%u array=%u want_mips=1 want_array=%u\n", name,
             (unsigned)rd->MipLevels, (unsigned)rd->DepthOrArraySize, layers);
      return 0;
   }
   memset(fp, 0, sizeof(fp));
   memset(rows, 0, sizeof(rows));
   memset(row_bytes, 0, sizeof(row_bytes));
   g_step = "D3D12 texture copy and wait";
   s->dev12->lpVtbl->GetCopyableFootprints(s->dev12, rd, 0, layers, 0, fp, rows, row_bytes,
                                           &total);
   printf("GLX-D3D12 test=%s footprint row_pitch=%u rows=%u row_bytes=%llu subresources=%u "
          "total=%llu\n",
          name, (unsigned)fp[0].Footprint.RowPitch, (unsigned)rows[0],
          (unsigned long long)row_bytes[0], layers, (unsigned long long)total);
   for (l = 0; l < layers; l++) {
      if (rows[l] != height || row_bytes[l] > stride) {
         printf("GLX-D3D12 test=%s footprint_mismatch subresource=%u rows=%u want_rows=%u "
                "row_bytes=%llu stride=%u\n",
                name, l, (unsigned)rows[l], height, (unsigned long long)row_bytes[l], stride);
         return 0;
      }
   }
   hr = glx_readback_buffer(s, total, &rb);
   if (FAILED(hr) || rb == NULL) {
      printf("GLX-D3D12 test=%s step=create_readback hr=0x%08lx\n", name, (unsigned long)hr);
      return 0;
   }
   if (glx_cmd_begin(s, name)) {
      for (l = 0; l < layers; l++) {
         memset(&dst, 0, sizeof(dst));
         dst.pResource = rb;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         dst.PlacedFootprint = fp[l];
         memset(&src, 0, sizeof(src));
         src.pResource = res;
         src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         src.SubresourceIndex = l;
         s->list->lpVtbl->CopyTextureRegion(s->list, &dst, 0, 0, 0, &src, NULL);
      }
      if (glx_cmd_submit_wait(s, name)) {
         ok = 1;
         for (l = 0; l < layers && ok; l++)
            ok = glx_readback_map(s, name, rb, fp[l].Offset, fp[l].Footprint.RowPitch, height,
                                  (uint32_t)row_bytes[l], stride,
                                  out + (size_t)l * layer_pitch);
      }
   }
   rb->lpVtbl->Release(rb);
   return ok;
}

/*
 * 按 D3D12 打开 NT 句柄，把内容读成 size 字节的线性数据：打开成堆时取原始字节；打开成二维
 * 纹理资源时第 L 层（共 layers 层）排到 L × layer_pitch 起、行距 stride、height 行。缓冲时
 * stride 与 layer_pitch 为 size、height 与 layers 为 1。句柄不在这里关，由子测试关。失败时
 * 已打印原因，返回 0。
 */
static int
glx_read_handle(glx_state *s, const char *name, HANDLE h, uint32_t size, uint32_t stride,
                uint32_t height, uint32_t layers, uint32_t layer_pitch, uint8_t *out)
{
   IUnknown *any = NULL;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *res = NULL;
   HRESULT hr;
   int ok = 0;

   memset(out, 0, size);
   g_step = "D3D12 OpenSharedHandle";
   hr = s->dev12->lpVtbl->OpenSharedHandle(s->dev12, h, &IID_IUnknown, (void **)&any);
   if (FAILED(hr) || any == NULL) {
      printf("GLX-D3D12 test=%s step=OpenSharedHandle hr=0x%08lx\n", name, (unsigned long)hr);
      return 0;
   }
   if (SUCCEEDED(any->lpVtbl->QueryInterface(any, &IID_ID3D12Heap, (void **)&heap)) &&
       heap != NULL) {
      ok = glx_read_heap(s, name, heap, size, out);
      heap->lpVtbl->Release(heap);
   } else if (SUCCEEDED(any->lpVtbl->QueryInterface(any, &IID_ID3D12Resource, (void **)&res)) &&
              res != NULL) {
      D3D12_RESOURCE_DESC rd;

      memset(&rd, 0, sizeof(rd));
      res->lpVtbl->GetDesc(res, &rd);
      printf("GLX-D3D12 test=%s opened_as=resource dimension=%u width=%llu height=%u depth=%u "
             "mips=%u format=%u layout=%u flags=0x%x\n",
             name, (unsigned)rd.Dimension, (unsigned long long)rd.Width, (unsigned)rd.Height,
             (unsigned)rd.DepthOrArraySize, (unsigned)rd.MipLevels, (unsigned)rd.Format,
             (unsigned)rd.Layout, (unsigned)rd.Flags);
      if (rd.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D) {
         ok = glx_read_texture(s, name, res, &rd, stride, height, layers, layer_pitch, out);
      } else {
         printf("GLX-D3D12 test=%s unexpected_dimension=%u\n", name, (unsigned)rd.Dimension);
      }
      res->lpVtbl->Release(res);
   } else {
      printf("GLX-D3D12 test=%s opened_as=other (neither ID3D12Heap nor ID3D12Resource)\n", name);
   }
   any->lpVtbl->Release(any);
   return ok;
}

/* ---- GL 一侧的导出与同步 ---------------------------------------------------------- */

/* 导出一个 GL 对象（读写访问、级 0），打印 GLX-EXPORT；返回导出的返回码。 */
static int
glx_export(glx_state *s, const char *name, unsigned target, unsigned obj,
           struct mesa_glinterop_export_in *in, struct mesa_glinterop_export_out *out)
{
   int rc;

   memset(in, 0, sizeof(*in));
   memset(out, 0, sizeof(*out));
   in->version = 2;
   in->target = target;
   in->obj = obj;
   in->miplevel = 0;
   in->access = MESA_GLINTEROP_ACCESS_READ_WRITE;
   out->version = 2;
   rc = s->ExportObject(s->hdc, s->ctx, in, out);
   printf("GLX-EXPORT test=%s target=0x%04x rc=%d(%s) in_version=%u out_version=%u handle=%s "
          "internal_format=0x%04x buf_offset=%lld buf_size=%lld size=%ux%ux%u stride=%u "
          "modifier=0x%016llx\n",
          name, target, rc, glx_rc_name(rc), (unsigned)in->version, (unsigned)out->version,
          out->win32_handle != NULL ? "nonnull" : "null", out->internal_format,
          (long long)out->buf_offset, (long long)out->buf_size, (unsigned)out->width,
          (unsigned)out->height, (unsigned)out->depth, (unsigned)out->stride,
          (unsigned long long)out->modifier);
   return rc;
}

/* 照 OpenCL 一侧的做法：wglMesaGLInteropFlushObjects 取 GLsync，在 CPU 上等它完成。 */
static int
glx_flush_wait(glx_state *s, const char *name, struct mesa_glinterop_export_in *in)
{
   struct mesa_glinterop_flush_out fo;
   GLsync sync = NULL;
   GLenum wr;
   int rc;

   memset(&fo, 0, sizeof(fo));
   fo.version = 1;
   fo.sync = &sync;
   fo.fence_fd = NULL;
   rc = s->FlushObjects(s->hdc, s->ctx, 1, in, &fo);
   if (rc != MESA_GLINTEROP_SUCCESS || sync == NULL) {
      printf("GLX-SYNC test=%s flush_rc=%d(%s) sync=%s\n", name, rc, glx_rc_name(rc),
             sync != NULL ? "nonnull" : "null");
      if (sync != NULL)
         s->DeleteSync(sync);
      return 0;
   }
   wr = s->ClientWaitSync(sync, GL_SYNC_FLUSH_COMMANDS_BIT, GLX_SYNC_WAIT_NS);
   s->DeleteSync(sync);
   if (wr != GL_ALREADY_SIGNALED && wr != GL_CONDITION_SATISFIED) {
      printf("GLX-SYNC test=%s client_wait=0x%04x\n", name, (unsigned)wr);
      return 0;
   }
   return 1;
}

/* ---- 子测试 ----------------------------------------------------------------------- */

static void
glx_case_buf(glx_state *s, int have_d3d12)
{
   const char *name = "glx_buf";
   struct mesa_glinterop_export_in in;
   struct mesa_glinterop_export_out out;
   uint8_t *want = (uint8_t *)malloc(GLX_BUF_BYTES);
   uint8_t *got = (uint8_t *)malloc(GLX_BUF_BYTES);
   const char *why = NULL;
   unsigned long sum = 0;
   GLuint buf = 0;
   GLenum err;
   uint32_t i;
   int rc;

   memset(&out, 0, sizeof(out));
   if (want == NULL || got == NULL) {
      why = "out_of_memory";
      goto done;
   }
   if (!have_d3d12) {
      glx_skip_one(name, "no_d3d12");
      goto cleanup;
   }
   for (i = 0; i < GLX_BUF_BYTES; i++)
      want[i] = glx_buf_byte(i);

   glx_clear_gl_errors();
   s->gl.GenBuffers(1, &buf);
   s->gl.BindBuffer(GL_ARRAY_BUFFER, buf);
   s->gl.BufferData(GL_ARRAY_BUFFER, GLX_BUF_BYTES, want, GL_STATIC_DRAW);
   s->gl.BindBuffer(GL_ARRAY_BUFFER, 0);
   glFinish();
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLX-GL test=%s step=buffer_data gl_error=0x%04x\n", name, (unsigned)err);
      why = "gl_setup";
      goto done;
   }

   g_step = "glx_buf export";
   rc = glx_export(s, name, GL_ARRAY_BUFFER, buf, &in, &out);
   if (rc != MESA_GLINTEROP_SUCCESS) {
      why = "export_rc";
      goto done;
   }
   if (out.win32_handle == NULL) {
      why = "null_handle";
      goto done;
   }
   if (out.buf_offset != 0 || out.buf_size != (ptrdiff_t)GLX_BUF_BYTES) {
      printf("GLX-CHECK test=%s buf_offset=%lld want=0 buf_size=%lld want=%u\n", name,
             (long long)out.buf_offset, (long long)out.buf_size, GLX_BUF_BYTES);
      why = "buffer_range";
      goto done;
   }
   g_step = "glx_buf flush and wait";
   if (!glx_flush_wait(s, name, &in)) {
      why = "flush_sync";
      goto done;
   }
   g_step = "glx_buf D3D12 read";
   if (!glx_read_handle(s, name, out.win32_handle, GLX_BUF_BYTES, GLX_BUF_BYTES, 1, 1,
                        GLX_BUF_BYTES, got)) {
      why = "d3d12_read";
      goto done;
   }
   for (i = 0; i < GLX_BUF_BYTES; i++)
      sum += got[i];
   printf("GLX-READ test=%s bytes[0..7]=%02x %02x %02x %02x %02x %02x %02x %02x "
          "bytes[%u]=%02x sum=%lu\n",
          name, got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7],
          GLX_BUF_BYTES - 1u, got[GLX_BUF_BYTES - 1u], sum);
   for (i = 0; i < GLX_BUF_BYTES; i++) {
      if (got[i] != want[i]) {
         printf("GLX-MISMATCH test=%s offset=%u want=0x%02x got=0x%02x\n", name, i, want[i],
                got[i]);
         why = "d3d12_mismatch";
         goto done;
      }
   }

done:
   glx_test(s, name, why == NULL, why);
cleanup:
   if (out.win32_handle != NULL)
      CloseHandle(out.win32_handle);
   if (buf != 0)
      s->gl.DeleteBuffers(1, &buf);
   free(want);
   free(got);
}

/* 按行距 stride 逐像素比对 width×height 的 RGBA8 图样，行尾填充不比。 */
static int
glx_match_tex(const char *name, const char *side, const uint8_t *got, uint32_t stride)
{
   uint32_t x, y, c;

   for (y = 0; y < GLX_TEX_H; y++) {
      for (x = 0; x < GLX_TEX_W; x++) {
         const uint8_t *p = got + (size_t)y * stride + (size_t)x * GLX_TEX_BPP;

         for (c = 0; c < GLX_TEX_BPP; c++) {
            if (p[c] != glx_tex_byte(x, y, c)) {
               printf("GLX-MISMATCH test=%s side=%s pixel=(%u,%u) offset=%u want=%02x %02x %02x "
                      "%02x got=%02x %02x %02x %02x\n",
                      name, side, x, y, (unsigned)(y * stride + x * GLX_TEX_BPP),
                      glx_tex_byte(x, y, 0), glx_tex_byte(x, y, 1), glx_tex_byte(x, y, 2),
                      glx_tex_byte(x, y, 3), p[0], p[1], p[2], p[3]);
               return 0;
            }
         }
      }
   }
   return 1;
}

/* 打印 5 个抽样像素（与期望值表的抽样点相同）。 */
static void
glx_print_samples(const char *name, const char *side, const uint8_t *got, uint32_t stride)
{
   static const uint32_t pts[5][2] = {{0, 0}, {63, 0}, {0, 63}, {63, 63}, {17, 42}};
   int i;

   for (i = 0; i < 5; i++) {
      const uint32_t off = pts[i][1] * stride + pts[i][0] * GLX_TEX_BPP;

      printf("GLX-READ test=%s side=%s pixel(%u,%u) offset=%u = %02x %02x %02x %02x\n", name,
             side, pts[i][0], pts[i][1], off, got[off], got[off + 1], got[off + 2], got[off + 3]);
   }
}

/* 同一句柄按 D3D11 OpenSharedResource1 打开，核描述，经 STAGING 纹理读回比对。 */
static const char *
glx_tex2d_d3d11(glx_state *s, const char *name, HANDLE h)
{
   ID3D11Texture2D *tex = NULL;
   ID3D11Texture2D *staging = NULL;
   D3D11_TEXTURE2D_DESC td;
   D3D11_MAPPED_SUBRESOURCE m;
   const char *why = NULL;
   HRESULT hr;

   hr = s->dev11_1->lpVtbl->OpenSharedResource1(s->dev11_1, h, &IID_ID3D11Texture2D,
                                                 (void **)&tex);
   if (FAILED(hr) || tex == NULL) {
      printf("GLX-D3D11 test=%s step=OpenSharedResource1 hr=0x%08lx\n", name, (unsigned long)hr);
      return "d3d11_open";
   }
   memset(&td, 0, sizeof(td));
   tex->lpVtbl->GetDesc(tex, &td);
   printf("GLX-D3D11 test=%s desc=%ux%u format=%u mips=%u array=%u samples=%u usage=%u bind=0x%x "
          "misc=0x%x\n",
          name, td.Width, td.Height, (unsigned)td.Format, td.MipLevels, td.ArraySize,
          td.SampleDesc.Count, (unsigned)td.Usage, td.BindFlags, td.MiscFlags);
   if (td.Width != GLX_TEX_W || td.Height != GLX_TEX_H || td.Format != GLX_DXGI_RGBA8 ||
       td.MipLevels != 1 || td.ArraySize != 1) {
      why = "d3d11_desc";
      goto done;
   }
   td.Usage = D3D11_USAGE_STAGING;
   td.BindFlags = 0;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   td.MiscFlags = 0;
   hr = s->dev11->lpVtbl->CreateTexture2D(s->dev11, &td, NULL, &staging);
   if (FAILED(hr) || staging == NULL) {
      printf("GLX-D3D11 test=%s step=create_staging hr=0x%08lx\n", name, (unsigned long)hr);
      why = "d3d11_staging";
      goto done;
   }
   s->ctx11->lpVtbl->CopyResource(s->ctx11, (ID3D11Resource *)staging, (ID3D11Resource *)tex);
   memset(&m, 0, sizeof(m));
   hr = s->ctx11->lpVtbl->Map(s->ctx11, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(hr) || m.pData == NULL) {
      printf("GLX-D3D11 test=%s step=map hr=0x%08lx\n", name, (unsigned long)hr);
      why = "d3d11_map";
      goto done;
   }
   printf("GLX-D3D11 test=%s staging_row_pitch=%u\n", name, m.RowPitch);
   if (!glx_match_tex(name, "d3d11", (const uint8_t *)m.pData, m.RowPitch))
      why = "d3d11_mismatch";
   s->ctx11->lpVtbl->Unmap(s->ctx11, (ID3D11Resource *)staging, 0);
done:
   if (staging != NULL)
      staging->lpVtbl->Release(staging);
   tex->lpVtbl->Release(tex);
   return why;
}

static void
glx_case_tex2d(glx_state *s, int have_d3d12, int have_d3d11)
{
   const char *name = "glx_tex2d";
   const uint32_t want_stride = glx_linear_stride(GLX_TEX_W, GLX_TEX_BPP);
   struct mesa_glinterop_export_in in;
   struct mesa_glinterop_export_out out;
   uint8_t *pixels = (uint8_t *)malloc((size_t)GLX_TEX_W * GLX_TEX_H * GLX_TEX_BPP);
   uint8_t *got = NULL;
   const char *why = NULL;
   GLuint tex = 0;
   GLenum err;
   uint32_t x, y, c;
   int rc;

   memset(&out, 0, sizeof(out));
   if (pixels == NULL) {
      why = "out_of_memory";
      goto done;
   }
   if (!have_d3d12) {
      glx_skip_one(name, "no_d3d12");
      goto cleanup;
   }
   for (y = 0; y < GLX_TEX_H; y++)
      for (x = 0; x < GLX_TEX_W; x++)
         for (c = 0; c < GLX_TEX_BPP; c++)
            pixels[(y * GLX_TEX_W + x) * GLX_TEX_BPP + c] = glx_tex_byte(x, y, c);

   /* 单级纹理：MAX_LEVEL 0 与 NEAREST 使它在只有级 0 时完整（导出要求纹理完整）。 */
   glx_clear_gl_errors();
   glGenTextures(1, &tex);
   glBindTexture(GL_TEXTURE_2D, tex);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
   glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)GLX_TEX_W, (GLsizei)GLX_TEX_H, 0, GL_RGBA,
                GL_UNSIGNED_BYTE, NULL);
   glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)GLX_TEX_W, (GLsizei)GLX_TEX_H, GL_RGBA,
                   GL_UNSIGNED_BYTE, pixels);
   glBindTexture(GL_TEXTURE_2D, 0);
   glFinish();
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLX-GL test=%s step=tex_image gl_error=0x%04x\n", name, (unsigned)err);
      why = "gl_setup";
      goto done;
   }

   g_step = "glx_tex2d export";
   rc = glx_export(s, name, GL_TEXTURE_2D, tex, &in, &out);
   if (rc != MESA_GLINTEROP_SUCCESS) {
      why = "export_rc";
      goto done;
   }
   if (out.win32_handle == NULL) {
      why = "null_handle";
      goto done;
   }
   if (out.modifier != GLX_MOD_LINEAR || out.stride != want_stride) {
      printf("GLX-CHECK test=%s modifier=0x%016llx want=0x%016llx stride=%u want=%u\n", name,
             (unsigned long long)out.modifier, (unsigned long long)GLX_MOD_LINEAR,
             (unsigned)out.stride, want_stride);
      why = "layout";
      goto done;
   }
   g_step = "glx_tex2d flush and wait";
   if (!glx_flush_wait(s, name, &in)) {
      why = "flush_sync";
      goto done;
   }
   g_step = "glx_tex2d D3D12 read";
   got = (uint8_t *)malloc((size_t)out.stride * GLX_TEX_H);
   if (got == NULL) {
      why = "out_of_memory";
      goto done;
   }
   if (!glx_read_handle(s, name, out.win32_handle, out.stride * GLX_TEX_H, out.stride, GLX_TEX_H, 1,
                        out.stride * GLX_TEX_H, got)) {
      why = "d3d12_read";
      goto done;
   }
   glx_print_samples(name, "d3d12", got, out.stride);
   if (!glx_match_tex(name, "d3d12", got, out.stride)) {
      why = "d3d12_mismatch";
      goto done;
   }
   if (!have_d3d11) {
      why = "no_d3d11_device";
      goto done;
   }
   g_step = "glx_tex2d D3D11 open and read";
   why = glx_tex2d_d3d11(s, name, out.win32_handle);

done:
   glx_test(s, name, why == NULL, why);
cleanup:
   if (out.win32_handle != NULL)
      CloseHandle(out.win32_handle);
   if (tex != 0)
      glDeleteTextures(1, &tex);
   free(pixels);
   free(got);
}

/* ---- 第二部分的公共工具 ----------------------------------------------------------- */

/* 取一个 GL 入口，取不到时打印一行并计数。 */
static PROC
glx_proc(const char *name, int *missing)
{
   PROC p = wglGetProcAddress(name);

   if (p == NULL) {
      printf("GLP-PROC missing=%s\n", name);
      (*missing)++;
   }
   return p;
}

/* 取数组、三维、渲染缓冲与多重采样纹理用到的入口（核心配置 3.2 起都有）；返回缺失的个数。 */
static int
glx_load_gl3(glx_state *s)
{
   int missing = 0;

   s->TexImage3D = (PFNGLTEXIMAGE3DPROC)(void *)glx_proc("glTexImage3D", &missing);
   s->TexImage2DMultisample =
      (PFNGLTEXIMAGE2DMULTISAMPLEPROC)(void *)glx_proc("glTexImage2DMultisample", &missing);
   s->GenRenderbuffers =
      (PFNGLGENRENDERBUFFERSPROC)(void *)glx_proc("glGenRenderbuffers", &missing);
   s->BindRenderbuffer =
      (PFNGLBINDRENDERBUFFERPROC)(void *)glx_proc("glBindRenderbuffer", &missing);
   s->RenderbufferStorage =
      (PFNGLRENDERBUFFERSTORAGEPROC)(void *)glx_proc("glRenderbufferStorage", &missing);
   s->FramebufferRenderbuffer =
      (PFNGLFRAMEBUFFERRENDERBUFFERPROC)(void *)glx_proc("glFramebufferRenderbuffer", &missing);
   s->DeleteRenderbuffers =
      (PFNGLDELETERENDERBUFFERSPROC)(void *)glx_proc("glDeleteRenderbuffers", &missing);
   return missing;
}

/* 单级纹理的取样参数：MAX_LEVEL 0 与 NEAREST 使它只有级 0 时也完整（导出要求纹理完整；整数
 * 格式只在 NEAREST 下完整）。 */
static void
glx_tex_params(GLenum target)
{
   glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, 0);
}

/* 取完 GL 命令后 glFinish 并查错；有错时打印步骤与错误码，返回 0。 */
static int
glx_gl_ok(const char *name, const char *step)
{
   GLenum err;

   glFinish();
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLX-GL test=%s step=%s gl_error=0x%04x\n", name, step, (unsigned)err);
      return 0;
   }
   return 1;
}

/* 建单级二维纹理并上传 data（NULL 时只分配）。纹理名写进 *tex，失败时也由调用方删。 */
static int
glx_make_tex2d(const char *name, GLuint *tex, GLenum internal_format, uint32_t w, uint32_t h,
               GLenum format, GLenum type, const void *data)
{
   glx_clear_gl_errors();
   glGenTextures(1, tex);
   glBindTexture(GL_TEXTURE_2D, *tex);
   glx_tex_params(GL_TEXTURE_2D);
   glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
   glTexImage2D(GL_TEXTURE_2D, 0, (GLint)internal_format, (GLsizei)w, (GLsizei)h, 0, format, type,
                data);
   glBindTexture(GL_TEXTURE_2D, 0);
   return glx_gl_ok(name, "tex_image_2d");
}

/* 建单级 GL_RGBA8 的二维数组或三维纹理（target 二选一），n 为层数或深度。 */
static int
glx_make_tex3d(glx_state *s, const char *name, GLuint *tex, GLenum target, uint32_t w, uint32_t h,
               uint32_t n, const void *data)
{
   glx_clear_gl_errors();
   glGenTextures(1, tex);
   glBindTexture(target, *tex);
   glx_tex_params(target);
   glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
   s->TexImage3D(target, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, (GLsizei)n, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, data);
   glBindTexture(target, 0);
   return glx_gl_ok(name, "tex_image_3d");
}

/* 建帧缓冲对象并绑上，把纹理（attach_target 为 GL_TEXTURE_2D）或渲染缓冲（GL_RENDERBUFFER）
 * 挂到颜色附件 0；不完整时打印状态返回 0。返回后帧缓冲对象保持绑定。 */
static int
glx_fbo_attach(glx_state *s, const char *name, GLuint *fbo, GLenum attach_target, GLuint obj)
{
   GLenum status;

   s->gl.GenFramebuffers(1, fbo);
   s->gl.BindFramebuffer(GL_FRAMEBUFFER, *fbo);
   if (attach_target == GL_RENDERBUFFER)
      s->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, obj);
   else
      s->gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, obj, 0);
   status = s->gl.CheckFramebufferStatus(GL_FRAMEBUFFER);
   if (status != GL_FRAMEBUFFER_COMPLETE) {
      printf("GLX-GL test=%s step=framebuffer status=0x%04x\n", name, (unsigned)status);
      return 0;
   }
   return 1;
}

/* 清当前绑定的帧缓冲对象的颜色附件。只清不画，屏幕上没有画面。 */
static void
glx_clear(float r, float g, float b, float a)
{
   glClearColor(r, g, b, a);
   glClear(GL_COLOR_BUFFER_BIT);
}

/* 紧排的 w×h RGBA8 期望图样，同 glx_tex2d。 */
static void
glx_fill_tex(uint8_t *want, uint32_t w, uint32_t h)
{
   uint32_t x, y, c;

   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
         for (c = 0; c < GLX_TEX_BPP; c++)
            want[((size_t)y * w + x) * GLX_TEX_BPP + c] = glx_tex_byte(x, y, c);
}

/* 紧排的 n 层（或片）w×h RGBA8 期望图样：第 l 层每像素 (l × step, g, b, 0xff)。 */
static void
glx_fill_layers(uint8_t *want, uint32_t w, uint32_t h, uint32_t n, uint32_t step, uint8_t g,
                uint8_t b)
{
   const size_t px = (size_t)w * h;
   uint32_t l;
   size_t i;

   for (l = 0; l < n; l++) {
      for (i = 0; i < px; i++) {
         uint8_t *p = want + ((size_t)l * px + i) * GLX_TEX_BPP;

         p[0] = (uint8_t)((l * step) & 0xffu);
         p[1] = g;
         p[2] = b;
         p[3] = 0xffu;
      }
   }
}

/* 紧排的 n 个像素都填同一个 RGBA8 值。 */
static void
glx_fill_solid(uint8_t *want, size_t n, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
   size_t i;

   for (i = 0; i < n; i++) {
      want[i * 4 + 0] = r;
      want[i * 4 + 1] = g;
      want[i * 4 + 2] = b;
      want[i * 4 + 3] = a;
   }
}

/*
 * 按行距 stride、层距 pitch 比对 n 层 w×h 的 RGBA8 读数与紧排的期望 want，每通道允许差 tol；
 * 行尾与层尾的填充不比。第一处不符打印一行，返回 0。
 */
static int
glx_match_rgba8(const char *name, const uint8_t *got, uint32_t stride, uint32_t pitch,
                const uint8_t *want, uint32_t w, uint32_t h, uint32_t n, int tol)
{
   uint32_t l, x, y, c;

   for (l = 0; l < n; l++) {
      for (y = 0; y < h; y++) {
         for (x = 0; x < w; x++) {
            const size_t off = (size_t)l * pitch + (size_t)y * stride + (size_t)x * GLX_TEX_BPP;
            const uint8_t *p = got + off;
            const uint8_t *q = want + (((size_t)l * h + y) * w + x) * GLX_TEX_BPP;

            for (c = 0; c < GLX_TEX_BPP; c++) {
               const int d = (int)p[c] - (int)q[c];

               if (d > tol || d < -tol) {
                  printf("GLX-MISMATCH test=%s side=d3d12 layer=%u pixel=(%u,%u) offset=%u "
                         "want=%02x %02x %02x %02x got=%02x %02x %02x %02x tol=%d\n",
                         name, l, x, y, (unsigned)off, q[0], q[1], q[2], q[3], p[0], p[1], p[2],
                         p[3], tol);
                  return 0;
               }
            }
         }
      }
   }
   return 1;
}

/* 打印一个读回像素：第 l 层 (x,y)，偏移按行距与层距算。 */
static void
glx_print_pixel(const char *name, const char *tag, const uint8_t *got, uint32_t stride,
                uint32_t pitch, uint32_t l, uint32_t x, uint32_t y)
{
   const size_t off = (size_t)l * pitch + (size_t)y * stride + (size_t)x * GLX_TEX_BPP;

   printf("GLX-READ test=%s %s layer=%u pixel(%u,%u) offset=%u = %02x %02x %02x %02x\n", name, tag,
          l, x, y, (unsigned)off, got[off], got[off + 1], got[off + 2], got[off + 3]);
}

/*
 * 导出一个纹理或渲染缓冲并核布局：返回 SUCCESS、句柄非空、修饰符为 DRM_FORMAT_MOD_LINEAR、
 * 行距等于独立算出的线性行距（宽 width、每像素 bpp 字节）；再照 OpenCL 一侧的做法同步。
 * 返回失败原因，成功时返回 NULL。句柄（若有）留在 out 里，由调用方关。
 */
static const char *
glx_export_image(glx_state *s, const char *name, GLenum target, GLuint obj, uint32_t width,
                 uint32_t bpp, struct mesa_glinterop_export_in *in,
                 struct mesa_glinterop_export_out *out)
{
   const uint32_t want_stride = glx_linear_stride(width, bpp);

   g_step = "glx export";
   if (glx_export(s, name, target, obj, in, out) != MESA_GLINTEROP_SUCCESS)
      return "export_rc";
   if (out->win32_handle == NULL)
      return "null_handle";
   if (out->modifier != GLX_MOD_LINEAR || out->stride != want_stride) {
      printf("GLX-CHECK test=%s modifier=0x%016llx want=0x%016llx stride=%u want=%u\n", name,
             (unsigned long long)out->modifier, (unsigned long long)GLX_MOD_LINEAR,
             (unsigned)out->stride, want_stride);
      return "layout";
   }
   g_step = "glx flush and wait";
   if (!glx_flush_wait(s, name, in))
      return "flush_sync";
   return NULL;
}

/*
 * 按 D3D12 读回 n 层（或片），每层 height 行、行距 stride，层距取独立算出的线性片距。
 * *got 由本函数分配，调用方释放。返回失败原因，成功时返回 NULL。
 */
static const char *
glx_read_image(glx_state *s, const char *name, HANDLE h, uint32_t stride, uint32_t height,
               uint32_t n, uint8_t **got)
{
   const uint32_t pitch = glx_linear_slice(stride, height);

   *got = (uint8_t *)malloc((size_t)pitch * n);
   if (*got == NULL)
      return "out_of_memory";
   g_step = "glx D3D12 read";
   if (!glx_read_handle(s, name, h, pitch * n, stride, height, n, pitch, *got))
      return "d3d12_read";
   return NULL;
}

/* ---- 第二部分的子测试 ------------------------------------------------------------- */

/* 一个 w×h GL_RGBA8 纹理（图样同 glx_tex2d）导出、读回、逐像素比对；返回失败原因或 NULL。 */
static const char *
glx_tex_roundtrip(glx_state *s, const char *name, uint32_t w, uint32_t h)
{
   struct mesa_glinterop_export_in in;
   struct mesa_glinterop_export_out out;
   uint8_t *want = (uint8_t *)malloc((size_t)w * h * GLX_TEX_BPP);
   uint8_t *got = NULL;
   const char *why = NULL;
   char tag[32];
   GLuint tex = 0;

   memset(&out, 0, sizeof(out));
   if (want == NULL)
      return "out_of_memory";
   glx_fill_tex(want, w, h);
   snprintf(tag, sizeof(tag), "size=%ux%u", w, h);
   if (!glx_make_tex2d(name, &tex, GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, want))
      why = "gl_setup";
   if (why == NULL)
      why = glx_export_image(s, name, GL_TEXTURE_2D, tex, w, GLX_TEX_BPP, &in, &out);
   if (why == NULL)
      why = glx_read_image(s, name, out.win32_handle, out.stride, h, 1, &got);
   if (why == NULL) {
      glx_print_pixel(name, tag, got, out.stride, 0, 0, 0, 0);
      glx_print_pixel(name, tag, got, out.stride, 0, 0, w - 1, h - 1);
      if (!glx_match_rgba8(name, got, out.stride, 0, want, w, h, 1, 0))
         why = "d3d12_mismatch";
   }
   if (out.win32_handle != NULL)
      CloseHandle(out.win32_handle);
   if (tex != 0)
      glDeleteTextures(1, &tex);
   free(want);
   free(got);
   return why;
}

/* 非 2 的幂：60×40 期望行距 256，33×7 期望行距 192。 */
static void
glx_case_tex_npot(glx_state *s, int have_d3d12)
{
   static const uint32_t sizes[2][2] = {{60, 40}, {33, 7}};
   const char *name = "glx_tex_npot";
   const char *why = NULL;
   int i;

   if (!have_d3d12) {
      glx_skip_one(name, "no_d3d12");
      return;
   }
   for (i = 0; i < 2 && why == NULL; i++)
      why = glx_tex_roundtrip(s, name, sizes[i][0], sizes[i][1]);
   glx_test(s, name, why == NULL, why);
}

/* 渲染缓冲：128×32 GL_RGBA8 清成 (0.25, 0.5, 0.75, 1.0)，读回每像素 40 80 bf ff，每通道允许
 * 差 1（浮点到 8 位归一化整数的换算，0.5 × 255 = 127.5 落在两个整数中间）。 */
static void
glx_case_rb(glx_state *s, int have_d3d12)
{
   const char *name = "glx_rb";
   const uint32_t w = 128, h = 32;
   struct mesa_glinterop_export_in in;
   struct mesa_glinterop_export_out out;
   uint8_t *want = NULL;
   uint8_t *got = NULL;
   const char *why = NULL;
   GLuint rb = 0, fbo = 0;

   memset(&out, 0, sizeof(out));
   if (!have_d3d12) {
      glx_skip_one(name, "no_d3d12");
      return;
   }
   want = (uint8_t *)malloc((size_t)w * h * GLX_TEX_BPP);
   if (want == NULL) {
      why = "out_of_memory";
      goto done;
   }
   glx_fill_solid(want, (size_t)w * h, 0x40, 0x80, 0xbf, 0xff);

   glx_clear_gl_errors();
   s->GenRenderbuffers(1, &rb);
   s->BindRenderbuffer(GL_RENDERBUFFER, rb);
   s->RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, (GLsizei)w, (GLsizei)h);
   s->BindRenderbuffer(GL_RENDERBUFFER, 0);
   if (!glx_fbo_attach(s, name, &fbo, GL_RENDERBUFFER, rb)) {
      why = "gl_setup";
      goto done;
   }
   glx_clear(0.25f, 0.5f, 0.75f, 1.0f);
   s->gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
   if (!glx_gl_ok(name, "clear_renderbuffer")) {
      why = "gl_setup";
      goto done;
   }

   why = glx_export_image(s, name, GL_RENDERBUFFER, rb, w, GLX_TEX_BPP, &in, &out);
   if (why == NULL)
      why = glx_read_image(s, name, out.win32_handle, out.stride, h, 1, &got);
   if (why == NULL) {
      glx_print_pixel(name, "clear", got, out.stride, 0, 0, 0, 0);
      glx_print_pixel(name, "clear", got, out.stride, 0, 0, w - 1, h - 1);
      if (!glx_match_rgba8(name, got, out.stride, 0, want, w, h, 1, 1))
         why = "d3d12_mismatch";
   }

done:
   glx_test(s, name, why == NULL, why);
   if (out.win32_handle != NULL)
      CloseHandle(out.win32_handle);
   s->gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
   if (fbo != 0)
      s->gl.DeleteFramebuffers(1, &fbo);
   if (rb != 0)
      s->DeleteRenderbuffers(1, &rb);
   free(want);
   free(got);
}

/*
 * 导出后 GL 再写：纹理挂在帧缓冲对象上清成红再导出（导出时换成可导出的后备对象，内容要被
 * 复制过去），读回全红；帧缓冲对象保持绑定、句柄不关，再清成蓝，同步后用同一句柄读回全蓝
 * （帧缓冲对象重新取到了新的后备对象，GL 的渲染落在导出的内存上）。
 */
static void
glx_case_rebind_keep(glx_state *s, int have_d3d12)
{
   const char *name = "glx_rebind_keep";
   struct mesa_glinterop_export_in in;
   struct mesa_glinterop_export_out out;
   const size_t px = (size_t)GLX_TEX_W * GLX_TEX_H;
   uint8_t *red = NULL;
   uint8_t *blue = NULL;
   uint8_t *got = NULL;
   const char *why = NULL;
   GLuint tex = 0, fbo = 0;

   memset(&out, 0, sizeof(out));
   if (!have_d3d12) {
      glx_skip_one(name, "no_d3d12");
      return;
   }
   red = (uint8_t *)malloc(px * GLX_TEX_BPP);
   blue = (uint8_t *)malloc(px * GLX_TEX_BPP);
   if (red == NULL || blue == NULL) {
      why = "out_of_memory";
      goto done;
   }
   glx_fill_solid(red, px, 0xff, 0x00, 0x00, 0xff);
   glx_fill_solid(blue, px, 0x00, 0x00, 0xff, 0xff);

   if (!glx_make_tex2d(name, &tex, GL_RGBA8, GLX_TEX_W, GLX_TEX_H, GL_RGBA, GL_UNSIGNED_BYTE,
                       NULL) ||
       !glx_fbo_attach(s, name, &fbo, GL_TEXTURE_2D, tex)) {
      why = "gl_setup";
      goto done;
   }
   glx_clear(1.0f, 0.0f, 0.0f, 1.0f);
   if (!glx_gl_ok(name, "clear_red")) {
      why = "gl_setup";
      goto done;
   }

   why = glx_export_image(s, name, GL_TEXTURE_2D, tex, GLX_TEX_W, GLX_TEX_BPP, &in, &out);
   if (why == NULL)
      why = glx_read_image(s, name, out.win32_handle, out.stride, GLX_TEX_H, 1, &got);
   if (why != NULL)
      goto done;
   glx_print_pixel(name, "phase=before", got, out.stride, 0, 0, 0, 0);
   if (!glx_match_rgba8(name, got, out.stride, 0, red, GLX_TEX_W, GLX_TEX_H, 1, 0)) {
      why = "content_not_copied";
      goto done;
   }
   free(got);
   got = NULL;

   /* 帧缓冲对象一直绑定着：清除要落在导出时换上的后备对象上。 */
   g_step = "glx_rebind_keep clear after export";
   glx_clear(0.0f, 0.0f, 1.0f, 1.0f);
   if (!glx_gl_ok(name, "clear_blue")) {
      why = "gl_setup";
      goto done;
   }
   g_step = "glx_rebind_keep flush and wait";
   if (!glx_flush_wait(s, name, &in)) {
      why = "flush_sync";
      goto done;
   }
   why = glx_read_image(s, name, out.win32_handle, out.stride, GLX_TEX_H, 1, &got);
   if (why != NULL)
      goto done;
   glx_print_pixel(name, "phase=after", got, out.stride, 0, 0, 0, 0);
   if (!glx_match_rgba8(name, got, out.stride, 0, blue, GLX_TEX_W, GLX_TEX_H, 1, 0))
      why = "write_after_export_lost";

done:
   glx_test(s, name, why == NULL, why);
   if (out.win32_handle != NULL)
      CloseHandle(out.win32_handle);
   s->gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
   if (fbo != 0)
      s->gl.DeleteFramebuffers(1, &fbo);
   if (tex != 0)
      glDeleteTextures(1, &tex);
   free(red);
   free(blue);
   free(got);
}

/*
 * 同一纹理导出两次：两个句柄都非空且不同，各自按 D3D12 打开读到同样的图样；先关第一个，
 * 第二个仍能打开、内容不变（交给调用方的是各自独立的副本）。
 */
static void
glx_case_twice(glx_state *s, int have_d3d12)
{
   const char *name = "glx_twice";
   struct mesa_glinterop_export_in in1, in2;
   struct mesa_glinterop_export_out out1, out2;
   uint8_t *want = NULL;
   uint8_t *got = NULL;
   const char *why = NULL;
   GLuint tex = 0;
   int round;

   memset(&out1, 0, sizeof(out1));
   memset(&out2, 0, sizeof(out2));
   if (!have_d3d12) {
      glx_skip_one(name, "no_d3d12");
      return;
   }
   want = (uint8_t *)malloc((size_t)GLX_TEX_W * GLX_TEX_H * GLX_TEX_BPP);
   if (want == NULL) {
      why = "out_of_memory";
      goto done;
   }
   glx_fill_tex(want, GLX_TEX_W, GLX_TEX_H);
   if (!glx_make_tex2d(name, &tex, GL_RGBA8, GLX_TEX_W, GLX_TEX_H, GL_RGBA, GL_UNSIGNED_BYTE,
                       want)) {
      why = "gl_setup";
      goto done;
   }
   why = glx_export_image(s, name, GL_TEXTURE_2D, tex, GLX_TEX_W, GLX_TEX_BPP, &in1, &out1);
   if (why == NULL)
      why = glx_export_image(s, name, GL_TEXTURE_2D, tex, GLX_TEX_W, GLX_TEX_BPP, &in2, &out2);
   if (why != NULL)
      goto done;
   printf("GLX-TWICE test=%s handle1=%p handle2=%p distinct=%d\n", name, out1.win32_handle,
          out2.win32_handle, out1.win32_handle != out2.win32_handle);
   if (out1.win32_handle == out2.win32_handle) {
      why = "same_handle";
      goto done;
   }

   /* round 0 用第一个句柄读，round 1 用第二个句柄读；round 2 先关第一个句柄，再用第二个读。 */
   for (round = 0; round < 3 && why == NULL; round++) {
      HANDLE h = round == 0 ? out1.win32_handle : out2.win32_handle;
      char tag[16];

      if (round == 2) {
         CloseHandle(out1.win32_handle);
         out1.win32_handle = NULL;
      }
      snprintf(tag, sizeof(tag), "round=%d", round);
      why = glx_read_image(s, name, h, out2.stride, GLX_TEX_H, 1, &got);
      if (why == NULL) {
         glx_print_pixel(name, tag, got, out2.stride, 0, 0, 17, 42);
         if (!glx_match_rgba8(name, got, out2.stride, 0, want, GLX_TEX_W, GLX_TEX_H, 1, 0))
            why = "d3d12_mismatch";
      }
      free(got);
      got = NULL;
   }

done:
   glx_test(s, name, why == NULL, why);
   if (out1.win32_handle != NULL)
      CloseHandle(out1.win32_handle);
   if (out2.win32_handle != NULL)
      CloseHandle(out2.win32_handle);
   if (tex != 0)
      glDeleteTextures(1, &tex);
   free(want);
   free(got);
}

/*
 * 二维数组（GL_TEXTURE_2D_ARRAY，n 层）或三维纹理（GL_TEXTURE_3D，n 片）：w×h GL_RGBA8 单级，
 * 第 l 层（片）每像素 (l × step, g, b, 0xff)。导出后读回 n × 片距字节，第 l 层从 l × 片距起
 * 逐像素比对；打印 print 列出的各层的首像素。
 */
static void
glx_case_layered(glx_state *s, int have_d3d12, const char *name, GLenum target, uint32_t w,
                 uint32_t h, uint32_t n, uint32_t step, uint8_t g, uint8_t b,
                 const uint32_t *print, int print_count)
{
   struct mesa_glinterop_export_in in;
   struct mesa_glinterop_export_out out;
   uint8_t *want = NULL;
   uint8_t *got = NULL;
   const char *why = NULL;
   GLuint tex = 0;
   int i;

   memset(&out, 0, sizeof(out));
   if (!have_d3d12) {
      glx_skip_one(name, "no_d3d12");
      return;
   }
   want = (uint8_t *)malloc((size_t)w * h * n * GLX_TEX_BPP);
   if (want == NULL) {
      why = "out_of_memory";
      goto done;
   }
   glx_fill_layers(want, w, h, n, step, g, b);
   if (!glx_make_tex3d(s, name, &tex, target, w, h, n, want)) {
      why = "gl_setup";
      goto done;
   }
   why = glx_export_image(s, name, target, tex, w, GLX_TEX_BPP, &in, &out);
   if (why == NULL)
      why = glx_read_image(s, name, out.win32_handle, out.stride, h, n, &got);
   if (why == NULL) {
      const uint32_t pitch = glx_linear_slice(out.stride, h);

      printf("GLX-LAYOUT test=%s stride=%u slice_pitch=%u count=%u bytes=%u\n", name,
             (unsigned)out.stride, pitch, n, pitch * n);
      for (i = 0; i < print_count; i++)
         glx_print_pixel(name, "first", got, out.stride, pitch, print[i], 0, 0);
      if (!glx_match_rgba8(name, got, out.stride, pitch, want, w, h, n, 0))
         why = "d3d12_mismatch";
   }

done:
   glx_test(s, name, why == NULL, why);
   if (out.win32_handle != NULL)
      CloseHandle(out.win32_handle);
   if (tex != 0)
      glDeleteTextures(1, &tex);
   free(want);
   free(got);
}

/* 4 层 64×64 二维数组：期望行距 256、层距 16384、共 65536 字节。 */
static void
glx_case_array(glx_state *s, int have_d3d12)
{
   static const uint32_t print[4] = {0, 1, 2, 3};

   glx_case_layered(s, have_d3d12, "glx_array", GL_TEXTURE_2D_ARRAY, 64, 64, 4, 0x40, 0x10, 0x20,
                    print, 4);
}

/* 16×16×8 三维纹理：期望行距 64、片距 1024、共 8192 字节。 */
static void
glx_case_3d(glx_state *s, int have_d3d12)
{
   static const uint32_t print[3] = {0, 1, 7};

   glx_case_layered(s, have_d3d12, "glx_3d", GL_TEXTURE_3D, 16, 16, 8, 0x20, 0x30, 0x40, print, 3);
}

/*
 * cl_khr_gl_sharing 的 GL 格式表（OpenCL 运行时规范"Image Formats for OpenGL Texture and
 * Renderbuffer Sharing"一节）里带位宽的颜色格式。表里另有两行按"非带位宽格式 + 像素类型"写的
 * GL_RGBA 与 GL_BGRA（GL_UNSIGNED_INT_8_8_8_8_REV），它们不是内部格式名，GL_RGBA 一行落到
 * GL_RGBA8；深度格式属于 cl_khr_gl_depth_images，不在本表。format 与 type 是上传用的像素格式
 * 与类型，按它们上传时每个纹素的字节原样进入纹理。
 */
typedef struct {
   const char *name;
   GLenum internal_format;
   GLenum format;
   GLenum type;
   uint32_t bpp;
} glx_fmt;

#define GLX_FMT(f, fmt, type, bpp) {#f, f, fmt, type, bpp}

static const glx_fmt glx_fmts[] = {
   GLX_FMT(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4),
   GLX_FMT(GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4),
   GLX_FMT(GL_RGBA8I, GL_RGBA_INTEGER, GL_BYTE, 4),
   GLX_FMT(GL_RGBA16I, GL_RGBA_INTEGER, GL_SHORT, 8),
   GLX_FMT(GL_RGBA32I, GL_RGBA_INTEGER, GL_INT, 16),
   GLX_FMT(GL_RGBA8UI, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, 4),
   GLX_FMT(GL_RGBA16UI, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, 8),
   GLX_FMT(GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT, 16),
   GLX_FMT(GL_RGBA8_SNORM, GL_RGBA, GL_BYTE, 4),
   GLX_FMT(GL_RGBA16, GL_RGBA, GL_UNSIGNED_SHORT, 8),
   GLX_FMT(GL_RGBA16_SNORM, GL_RGBA, GL_SHORT, 8),
   GLX_FMT(GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, 8),
   GLX_FMT(GL_RGBA32F, GL_RGBA, GL_FLOAT, 16),
   GLX_FMT(GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1),
   GLX_FMT(GL_R8_SNORM, GL_RED, GL_BYTE, 1),
   GLX_FMT(GL_R16, GL_RED, GL_UNSIGNED_SHORT, 2),
   GLX_FMT(GL_R16_SNORM, GL_RED, GL_SHORT, 2),
   GLX_FMT(GL_R16F, GL_RED, GL_HALF_FLOAT, 2),
   GLX_FMT(GL_R32F, GL_RED, GL_FLOAT, 4),
   GLX_FMT(GL_R8I, GL_RED_INTEGER, GL_BYTE, 1),
   GLX_FMT(GL_R16I, GL_RED_INTEGER, GL_SHORT, 2),
   GLX_FMT(GL_R32I, GL_RED_INTEGER, GL_INT, 4),
   GLX_FMT(GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, 1),
   GLX_FMT(GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 2),
   GLX_FMT(GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, 4),
   GLX_FMT(GL_RG8, GL_RG, GL_UNSIGNED_BYTE, 2),
   GLX_FMT(GL_RG8_SNORM, GL_RG, GL_BYTE, 2),
   GLX_FMT(GL_RG16, GL_RG, GL_UNSIGNED_SHORT, 4),
   GLX_FMT(GL_RG16_SNORM, GL_RG, GL_SHORT, 4),
   GLX_FMT(GL_RG16F, GL_RG, GL_HALF_FLOAT, 4),
   GLX_FMT(GL_RG32F, GL_RG, GL_FLOAT, 8),
   GLX_FMT(GL_RG8I, GL_RG_INTEGER, GL_BYTE, 2),
   GLX_FMT(GL_RG16I, GL_RG_INTEGER, GL_SHORT, 4),
   GLX_FMT(GL_RG32I, GL_RG_INTEGER, GL_INT, 8),
   GLX_FMT(GL_RG8UI, GL_RG_INTEGER, GL_UNSIGNED_BYTE, 2),
   GLX_FMT(GL_RG16UI, GL_RG_INTEGER, GL_UNSIGNED_SHORT, 4),
   GLX_FMT(GL_RG32UI, GL_RG_INTEGER, GL_UNSIGNED_INT, 8),
};

#define GLX_FMT_COUNT (int)(sizeof(glx_fmts) / sizeof(glx_fmts[0]))

/*
 * glx_formats 上传的字节：都落在 0x10～0x3f。这样每种像素类型的值都能原样存进纹理：有符号
 * 整数与 SNORM 都是正数（不出现 -128、-32768，SNORM 会把它们换成 -1.0 再存成 -127）；半精度的
 * 高字节在此范围内时指数为 4～15，单精度的指数为 0x20～0x7e，都是规格化数（没有非规格化数、
 * 无穷与 NaN，上传时不会被规整）。
 */
static uint8_t
glx_fmt_byte(uint32_t i)
{
   return (uint8_t)(0x10u + (i * 7u + 3u) % 0x30u);
}

/* 一个格式：建 16×16 纹理并导出；成功时核布局、读回首行逐字节比对。返回结果名：
 * exported、rejected（导出失败）、not_created（GL 无法创建这种纹理），其余是失败原因。 */
static const char *
glx_format_one(glx_state *s, const glx_fmt *f, const uint8_t *data, int *rc_out,
               uint32_t *stride_out)
{
   const char *name = "glx_formats";
   const uint32_t row = GLX_FMT_SIZE * f->bpp;
   const uint32_t want_stride = glx_linear_stride(GLX_FMT_SIZE, f->bpp);
   struct mesa_glinterop_export_in in;
   struct mesa_glinterop_export_out out;
   uint8_t *got = NULL;
   const char *res = NULL;
   GLuint tex = 0;
   uint32_t i;

   memset(&out, 0, sizeof(out));
   *rc_out = 0;
   *stride_out = 0;
   if (!glx_make_tex2d(f->name, &tex, f->internal_format, GLX_FMT_SIZE, GLX_FMT_SIZE, f->format,
                       f->type, data)) {
      res = "not_created";
      goto done;
   }
   g_step = "glx_formats export";
   *rc_out = glx_export(s, f->name, GL_TEXTURE_2D, tex, &in, &out);
   *stride_out = out.stride;
   if (*rc_out != MESA_GLINTEROP_SUCCESS) {
      res = "rejected";
      goto done;
   }
   if (out.win32_handle == NULL) {
      res = "null_handle";
      goto done;
   }
   if (out.modifier != GLX_MOD_LINEAR || out.stride != want_stride) {
      printf("GLX-CHECK test=%s format=%s modifier=0x%016llx want=0x%016llx stride=%u want=%u\n",
             name, f->name, (unsigned long long)out.modifier, (unsigned long long)GLX_MOD_LINEAR,
             (unsigned)out.stride, want_stride);
      res = "layout";
      goto done;
   }
   g_step = "glx_formats flush and wait";
   if (!glx_flush_wait(s, f->name, &in)) {
      res = "flush_sync";
      goto done;
   }
   res = glx_read_image(s, f->name, out.win32_handle, out.stride, GLX_FMT_SIZE, 1, &got);
   if (res != NULL)
      goto done;
   for (i = 0; i < row; i++) {
      if (got[i] != data[i]) {
         printf("GLX-MISMATCH test=%s format=%s row=0 offset=%u want=0x%02x got=0x%02x\n", name,
                f->name, i, data[i], got[i]);
         res = "d3d12_mismatch";
         goto done;
      }
   }
   res = "exported";

done:
   if (out.win32_handle != NULL)
      CloseHandle(out.win32_handle);
   if (tex != 0)
      glDeleteTextures(1, &tex);
   free(got);
   return res;
}

/*
 * 格式组：每个格式一行 GLX-FMT。只有导出成功而布局或内容不符（含成功后打不开、读不出）时
 * 记失败；导出失败（格式没有线性能力一类，驱动写原因）记 rejected，GL 无法创建纹理记
 * not_created，两者都不算失败，最后一行 GLX-FMT-SUMMARY 汇总。
 */
static void
glx_case_formats(glx_state *s, int have_d3d12)
{
   const char *name = "glx_formats";
   const size_t bytes = (size_t)GLX_FMT_SIZE * GLX_FMT_SIZE * 16u;
   uint8_t *data = NULL;
   int exported = 0, rejected = 0, not_created = 0, failed = 0;
   size_t i;
   int k;

   if (!have_d3d12) {
      glx_skip_one(name, "no_d3d12");
      return;
   }
   data = (uint8_t *)malloc(bytes);
   if (data == NULL) {
      glx_test(s, name, 0, "out_of_memory");
      return;
   }
   for (i = 0; i < bytes; i++)
      data[i] = glx_fmt_byte((uint32_t)i);

   for (k = 0; k < GLX_FMT_COUNT; k++) {
      const glx_fmt *f = &glx_fmts[k];
      uint32_t stride = 0;
      int rc = 0;
      const char *res = glx_format_one(s, f, data, &rc, &stride);

      printf("GLX-FMT %s rc=%d(%s) bpp=%u stride=%u want_stride=%u result=%s\n", f->name, rc,
             glx_rc_name(rc), f->bpp, stride, glx_linear_stride(GLX_FMT_SIZE, f->bpp), res);
      fflush(stdout);
      if (strcmp(res, "exported") == 0)
         exported++;
      else if (strcmp(res, "rejected") == 0)
         rejected++;
      else if (strcmp(res, "not_created") == 0)
         not_created++;
      else
         failed++;
   }
   printf("GLX-FMT-SUMMARY formats=%d exported=%d rejected=%d not_created=%d failed=%d\n",
          GLX_FMT_COUNT, exported, rejected, not_created, failed);
   glx_test(s, name, failed == 0, "format_mismatch");
   free(data);
}

/*
 * 拒绝组：4 采样的 64×64 GL_RGBA8 GL_TEXTURE_2D_MULTISAMPLE 导出必须失败（线性图像只能单采样，
 * 驱动按 multisample 拒绝）；16×16 GL_DEPTH_COMPONENT24 纹理只打印返回码，成功时打印行距并
 * 读回首行打印原始字节（深度的存储位宽由驱动选，没有可比的期望字节）。驱动一侧的拒绝行在
 * 驱动日志里对照。
 */
static void
glx_case_reject(glx_state *s, int have_d3d12)
{
   const char *name = "glx_reject";
   struct mesa_glinterop_export_in in;
   struct mesa_glinterop_export_out out;
   uint32_t depth[GLX_FMT_SIZE * GLX_FMT_SIZE];
   uint8_t *got = NULL;
   const char *why = NULL;
   GLuint tex = 0;
   int rc;
   int i;

   memset(&out, 0, sizeof(out));

   /* 多重采样 */
   glx_clear_gl_errors();
   glGenTextures(1, &tex);
   glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, tex);
   s->TexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, 4, GL_RGBA8, (GLsizei)GLX_TEX_W,
                            (GLsizei)GLX_TEX_H, GL_TRUE);
   glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, 0);
   if (!glx_gl_ok(name, "tex_image_2d_multisample")) {
      why = "gl_setup";
      goto done;
   }
   g_step = "glx_reject multisample export";
   rc = glx_export(s, name, GL_TEXTURE_2D_MULTISAMPLE, tex, &in, &out);
   printf("GLX-REJECT test=%s object=multisample_4x rc=%d(%s) result=%s\n", name, rc,
          glx_rc_name(rc), rc == MESA_GLINTEROP_SUCCESS ? "exported" : "rejected");
   if (rc == MESA_GLINTEROP_SUCCESS) {
      why = "multisample_exported";
      goto done;
   }
   if (out.win32_handle != NULL) {
      CloseHandle(out.win32_handle);
      out.win32_handle = NULL;
   }
   glDeleteTextures(1, &tex);
   tex = 0;

   /* 深度：只打印 */
   for (i = 0; i < (int)(GLX_FMT_SIZE * GLX_FMT_SIZE); i++)
      depth[i] = 0x80000000u;
   if (!glx_make_tex2d(name, &tex, GL_DEPTH_COMPONENT24, GLX_FMT_SIZE, GLX_FMT_SIZE,
                       GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, depth)) {
      why = "gl_setup";
      goto done;
   }
   g_step = "glx_reject depth export";
   rc = glx_export(s, name, GL_TEXTURE_2D, tex, &in, &out);
   printf("GLX-REJECT test=%s object=depth_component24 rc=%d(%s) result=%s\n", name, rc,
          glx_rc_name(rc), rc == MESA_GLINTEROP_SUCCESS ? "exported" : "rejected");
   if (rc != MESA_GLINTEROP_SUCCESS)
      goto done;
   if (out.win32_handle == NULL) {
      why = "null_handle";
      goto done;
   }
   if (!have_d3d12) {
      printf("GLX-REJECT test=%s object=depth_component24 read=skipped reason=no_d3d12\n", name);
      goto done;
   }
   if (out.stride == 0) {
      why = "layout";
      goto done;
   }
   g_step = "glx_reject depth flush and wait";
   if (!glx_flush_wait(s, name, &in)) {
      why = "flush_sync";
      goto done;
   }
   why = glx_read_image(s, name, out.win32_handle, out.stride, GLX_FMT_SIZE, 1, &got);
   if (why == NULL)
      printf("GLX-REJECT test=%s object=depth_component24 stride=%u bytes[0..7]=%02x %02x %02x "
             "%02x %02x %02x %02x %02x\n",
             name, (unsigned)out.stride, got[0], got[1], got[2], got[3], got[4], got[5], got[6],
             got[7]);

done:
   glx_test(s, name, why == NULL, why);
   if (out.win32_handle != NULL)
      CloseHandle(out.win32_handle);
   if (tex != 0)
      glDeleteTextures(1, &tex);
   free(got);
}

/* ---- 入口 ------------------------------------------------------------------------- */

/*
 * -glexport 的入口：建核心配置上下文，取三个互操作入口并查设备信息（GLX-INFO），再建 D3D12
 * 与 D3D11 设备，依次运行子测试。入口取不到时整组 SKIP；查询不成功时整组 FAIL。
 */
static void
glprobe_run_glexport(HDC hdc, PFNWGLCREATECONTEXTATTRIBSARBPROC create, int *pass, int *fail)
{
   glx_state s;
   uint32_t gl_vendor = 0;
   int major = 0, minor = 0;
   int have_d3d12 = 0, have_d3d11 = 0;
   int n_entries;
   int rc;

   memset(&s, 0, sizeof(s));
   s.pass = pass;
   s.fail = fail;
   s.hdc = hdc;

   if (create != NULL)
      s.ctx = glprobe_make_context(hdc, create, &major, &minor);
   if (s.ctx == NULL) {
      printf("GLX-INFO entry=unknown reason=no_core_context_4_6_to_3_2\n");
      glx_skip_all("no_context");
      return;
   }

   n_entries = glx_load_interop(&s);
   if (n_entries != 3) {
      printf("GLX-INFO entry=absent query=%s export=%s flush=%s\n",
             s.QueryDeviceInfo != NULL ? "present" : "absent",
             s.ExportObject != NULL ? "present" : "absent",
             s.FlushObjects != NULL ? "present" : "absent");
      glx_skip_all("no_interop_entry");
      goto out;
   }

   rc = glx_query_info(&s, &gl_vendor);
   if (rc != MESA_GLINTEROP_SUCCESS) {
      glx_fail_all(&s, "query_device_info");
      goto out;
   }

   if (glprobe_gl_load(&s.gl, 0, 0) != 0) {
      glx_fail_all(&s, "missing_entry_point");
      goto out;
   }
   s.ClientWaitSync = (PFNGLCLIENTWAITSYNCPROC)(void *)wglGetProcAddress("glClientWaitSync");
   s.DeleteSync = (PFNGLDELETESYNCPROC)(void *)wglGetProcAddress("glDeleteSync");
   if (s.ClientWaitSync == NULL || s.DeleteSync == NULL) {
      printf("GLP-PROC missing=%s\n", s.ClientWaitSync == NULL ? "glClientWaitSync" : "glDeleteSync");
      glx_fail_all(&s, "missing_entry_point");
      goto out;
   }
   if (glx_load_gl3(&s) != 0) {
      glx_fail_all(&s, "missing_entry_point");
      goto out;
   }

   if (glx_dxgi_init(&s)) {
      have_d3d12 = glx_d3d12_init(&s);
      have_d3d11 = glx_d3d11_init(&s);
   }
   if (s.adapter != NULL) {
      DXGI_ADAPTER_DESC1 desc;

      memset(&desc, 0, sizeof(desc));
      s.adapter->lpVtbl->GetDesc1(s.adapter, &desc);
      printf("GLX-D3D gl_vendor=0x%08x dxgi_vendor=0x%08x vendor_match=%d\n", (unsigned)gl_vendor,
             (unsigned)desc.VendorId, gl_vendor == desc.VendorId);
   }
   fflush(stdout);

   glx_case_buf(&s, have_d3d12);
   fflush(stdout);
   glx_case_tex2d(&s, have_d3d12, have_d3d11);
   fflush(stdout);
   glx_case_tex_npot(&s, have_d3d12);
   fflush(stdout);
   glx_case_rb(&s, have_d3d12);
   fflush(stdout);
   glx_case_rebind_keep(&s, have_d3d12);
   fflush(stdout);
   glx_case_twice(&s, have_d3d12);
   fflush(stdout);
   glx_case_array(&s, have_d3d12);
   fflush(stdout);
   glx_case_3d(&s, have_d3d12);
   fflush(stdout);
   glx_case_formats(&s, have_d3d12);
   fflush(stdout);
   glx_case_reject(&s, have_d3d12);

out:
   glx_d3d_release(&s);
   wglMakeCurrent(NULL, NULL);
   wglDeleteContext(s.ctx);
}

#endif /* GLPROBE_GLX_H */
