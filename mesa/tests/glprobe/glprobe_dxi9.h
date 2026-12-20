/*
 * gpu-win/mesa/tests/glprobe/glprobe_dxi9.h：glprobe -dxi9 的 D3D9Ex 互操作测试。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：GL-ZINK-DXI
 *
 * 五个子测试覆盖 WGL_NV_DX_interop 的 D3D9Ex 两条路线与暂存路线，最后一项是一组错误码：
 *   零拷贝（zero-copy）  dxi9_rt_shared（带 pSharedHandle 的渲染目标 → GL_RENDERBUFFER）
 *                        dxi9_tex_shared（带 pSharedHandle 的渲染目标纹理 → GL_TEXTURE_2D）
 *   副本（copy）         dxi9_rt_plain（不交句柄的渲染目标 → GL_RENDERBUFFER）
 *   暂存（staging）      dxi9_vb（D3DUSAGE_DYNAMIC 的顶点缓冲 → GL_NONE）
 *   错误码（errors）     dxi_errors（13 类、14 条 item 行，D3D9Ex 与 D3D11 各一台设备）
 *
 * 图形子测试的往返：D3D 用四次 ColorFill 写四色象限图样甲 → 锁定 → GL 挂到帧缓冲对象上读回
 * 逐像素比对 → GL 用四次裁剪清屏写图样乙 → 解锁 → GetRenderTargetData 到系统内存表面读回
 * 比对。顶点缓冲用 Lock/Unlock 读写 4096 字节的逐字节图样。图样、容差与比对函数沿用 -dxi
 * 的定义（glprobe_dxi.h）；因此本文件必须包含在它之后。
 *
 * D3D 侧的行号（ColorFill 的矩形、GetRenderTargetData 的 LockRect）与 GL 侧的行号
 * （glReadPixels 的 y=0）都是资源存储的第一行，比对时不翻转。
 *
 * 环境行 GLP-DXENV 与扩展检查先于全部子测试打印，字段见 dxi9_print_env。扩展串里没有
 * WGL_NV_DX_interop 或 WGL_NV_DX_interop2 时整组 SKIP，原因 no_extension（与 -dxi 一致）。
 *
 * D3D9 的入口在运行时经 LoadLibraryA 取 d3d9.dll，不链导入库（程序的导入表只有 opengl32、
 * gdi32、user32、KERNEL32 与 UCRT）。错误码组另建一台 D3D11 设备，同样经 LoadLibraryA 取。
 *
 * 只建隐藏窗口，不调 ShowWindow，不 Present，屏幕上不出现任何画面；D3D9 设备建的 64×64
 * 后备缓冲从不交帧。
 *
 * 适配器：设备与 GL 必须在同一适配器上。探针按 tests\common\adapterpick.h 的公共规则先挑
 * （开发板上是 RK3588 的 GPU 适配器），其余适配器按序号跟在后面；逐个建 D3D9Ex 设备并调
 * wglDXOpenDeviceNV，第一个返回非空的留下。别的适配器上的设备按规范返回
 * ERROR_NOT_SUPPORTED，因此这条路同时验证了 LUID 对照。
 *
 * D3D9 运行时只列有显示输出的适配器（见 d3d9probe 的说明）：开发板上的渲染设备若不在
 * D3D9 的适配器表里，开设备的每一项都会打印原因，子测试按 no_interop_device 记 FAIL。
 */
#ifndef GLPROBE_DXI9_H
#define GLPROBE_DXI9_H

#include <d3d9.h>
#include <d3d11.h>
#include <dxgi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "glprobe_tess.h"
#include "../common/adapterpick.h"

/* 一次最多看多少个 D3D9 适配器（与公共选法的上限一致）。 */
#define DXI9_MAX_ADAPTERS ADPICK_MAX_ADAPTERS

/* 五个子测试的名字，按执行次序；整组跳过或整组失败时按这个表逐行打印。 */
#define DXI9_CASE_COUNT 5

static const char *const glp_dxi9_cases[DXI9_CASE_COUNT] = {
   "dxi9_rt_shared", "dxi9_tex_shared", "dxi9_rt_plain", "dxi9_vb", "dxi_errors",
};

/* ---- 运行时入口 ----------------------------------------------------------------- */

typedef HRESULT(WINAPI *dxi9_pfn_create9ex)(UINT, IDirect3D9Ex **);
typedef IDirect3D9 *(WINAPI *dxi9_pfn_create9)(UINT);
typedef HRESULT(WINAPI *dxi9_pfn_create11)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                           const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **,
                                           D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);

/* 一台 D3D9 适配器与它的选法信息。 */
typedef struct {
   UINT index;
   char desc[160];
   char driver[160];
   UINT vendor;
   UINT device;
   LUID luid;
   UINT type_bits;
   int type_ok;
   ULONG type_status;
} dxi9_adapter;

/* 整组共用的状态。 */
typedef struct {
   glprobe_gl gl;
   glprobe_dxi_gl dgl;
   glprobe_dxi_nv nv;
   HMODULE d3d9;
   dxi9_pfn_create9 create9;
   IDirect3D9Ex *d3d9ex;
   IDirect3DDevice9Ex *dev;
   UINT adapter;
   char desc[160];
   char driver[160];
   LUID luid;
   HANDLE idev;
   HWND hwnd;
   HDC hdc;
   HGLRC ctx;
   GLuint fbo;
   int *pass;
   int *fail;
} dxi9_state;

/* 一个子测试的 TEST 行。被跳过的项不经过这里，不计 pass 与 fail。 */
static void
dxi9_test(dxi9_state *s, const char *name, int ok, const char *reason)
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
#define DXI9_NEED(s, cond, why)                                                        \
   do {                                                                                \
      if (!(cond)) {                                                                   \
         dxi9_test((s), name, 0, (why));                                               \
         return;                                                                       \
      }                                                                                \
   } while (0)

/* 整组跳过：原因写在每行 reason= 之后，退出码不变。 */
static void
dxi9_skip_all(const char *reason)
{
   int i;

   for (i = 0; i < DXI9_CASE_COUNT; i++)
      printf("TEST %s SKIP reason=%s\n", glp_dxi9_cases[i], reason);
}

/* 整组失败：环境不够、入口缺失等，每项各一行 FAIL。 */
static void
dxi9_fail_all(const char *reason)
{
   int i;

   for (i = 0; i < DXI9_CASE_COUNT; i++)
      printf("TEST %s FAIL reason=%s\n", glp_dxi9_cases[i], reason);
}

/*
 * GetLastError 的名字。系统组件把 HRESULT 交给 SetLastError 时高位不是 0（例如
 * 0xC007006E），整值查不到名字，此时按低 16 位再查一次；判据也按低 16 位比较。
 */
static const char *
dxi9_error_text(DWORD gle)
{
   const char *t = dxi_wgl_error_text(gle);

   if (strcmp(t, "unknown") == 0)
      t = dxi_wgl_error_text(gle & 0xffffu);
   return t;
}

/* ---- 窗口与 GL 一侧 ------------------------------------------------------------- */

/* D3D9 设备要的焦点窗口：64×64，隐藏，从不 ShowWindow，也不带像素格式。 */
static HWND
dxi9_make_window(void)
{
   WNDCLASSA wc;
   RECT wr = {0, 0, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE};
   HWND hwnd;

   memset(&wc, 0, sizeof(wc));
   wc.style = CS_OWNDC;
   wc.lpfnWndProc = DefWindowProcA;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.lpszClassName = "glprobe_dxi9";
   if (RegisterClassA(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
      return NULL;
   AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
   hwnd = CreateWindowExA(0, "glprobe_dxi9", "glprobe_dxi9", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                          CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top, NULL, NULL,
                          wc.hInstance, NULL);
   return hwnd;
}

/*
 * 把一张已注册的纹理或渲染缓冲挂到共用的帧缓冲对象的颜色附件 0 上。is_rb 为 1 时按渲染
 * 缓冲挂载，否则按 GL_TEXTURE_2D 挂载。返回 1 表示帧缓冲完整。
 */
static int
dxi9_gl_attach(dxi9_state *s, GLuint name, int is_rb)
{
   GLenum status;

   dxi_gl_clear_errors();
   s->gl.BindFramebuffer(GL_FRAMEBUFFER, s->fbo);
   if (is_rb)
      s->dgl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, name);
   else
      s->gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, name, 0);
   status = s->gl.CheckFramebufferStatus(GL_FRAMEBUFFER);
   if (status != GL_FRAMEBUFFER_COMPLETE || glGetError() != GL_NO_ERROR) {
      printf("GLP-DXI9-ITEM framebuffer status=0x%04x name=%u rb=%d\n", (unsigned)status,
             (unsigned)name, is_rb);
      return 0;
   }
   return 1;
}

/* ---- 互操作入口 ----------------------------------------------------------------- */

/* 注册一个对象；失败时打印 dxObject、GL 名字、类型、访问方式与 GetLastError。 */
static HANDLE
dxi9_register(dxi9_state *s, void *dx_object, GLuint gname, GLenum type, GLenum access)
{
   HANDLE obj;
   DWORD gle;

   SetLastError(0);
   obj = s->nv.RegisterObject(s->idev, dx_object, gname, type, access);
   if (obj == NULL) {
      gle = GetLastError();
      printf("GLP-DXI9-ITEM register resource=%p name=%u type=0x%04x access=0x%04x failed "
             "gle=0x%08lx(%s)\n",
             dx_object, (unsigned)gname, (unsigned)type, (unsigned)access, (unsigned long)gle,
             dxi9_error_text(gle));
   }
   return obj;
}

/* 锁定一个互操作对象；失败时打印 GetLastError 的取值与规范里的名字。 */
static int
dxi9_lock(dxi9_state *s, HANDLE obj)
{
   HANDLE objs[1];
   DWORD gle;

   objs[0] = obj;
   SetLastError(0);
   if (!s->nv.LockObjects(s->idev, 1, objs)) {
      gle = GetLastError();
      printf("GLP-DXI9-ITEM lock object=%p failed gle=0x%08lx(%s)\n", obj, (unsigned long)gle,
             dxi9_error_text(gle));
      return 0;
   }
   return 1;
}

/* 解锁一个互操作对象；失败时打印 GetLastError 的取值与规范里的名字。 */
static int
dxi9_unlock(dxi9_state *s, HANDLE obj)
{
   HANDLE objs[1];
   DWORD gle;

   objs[0] = obj;
   SetLastError(0);
   if (!s->nv.UnlockObjects(s->idev, 1, objs)) {
      gle = GetLastError();
      printf("GLP-DXI9-ITEM unlock object=%p failed gle=0x%08lx(%s)\n", obj, (unsigned long)gle,
             dxi9_error_text(gle));
      return 0;
   }
   return 1;
}

/* 注销一个对象；失败时打印原因（解锁后才可注销，已锁定时规范返回 ERROR_BUSY）。 */
static int
dxi9_unregister(dxi9_state *s, HANDLE obj)
{
   DWORD gle;

   SetLastError(0);
   if (!s->nv.UnregisterObject(s->idev, obj)) {
      gle = GetLastError();
      printf("GLP-DXI9-ITEM unregister object=%p failed gle=0x%08lx(%s)\n", obj,
             (unsigned long)gle, dxi9_error_text(gle));
      return 0;
   }
   return 1;
}

/* ---- 适配器与设备 --------------------------------------------------------------- */

/*
 * 枚举 D3D9 的适配器、查类型、按公共规则挑，并打印每台的理由（同一理由只写一遍，其后写
 * 计数）。返回枚举到的台数，*chosen 是公共规则选中的序号（没有候选时为 -1）。
 */
static int
dxi9_enum_adapters(IDirect3D9Ex *ex, dxi9_adapter *list, int *chosen)
{
   adpick_adapter in[ADPICK_MAX_ADAPTERS];
   adpick_result res;
   const UINT total = ex->lpVtbl->GetAdapterCount(ex);
   int n = 0;
   UINT i;

   for (i = 0; i < total && n < DXI9_MAX_ADAPTERS; i++) {
      D3DADAPTER_IDENTIFIER9 id;
      LUID luid;
      HRESULT h1;
      HRESULT h2;

      memset(&id, 0, sizeof(id));
      memset(&luid, 0, sizeof(luid));
      h1 = ex->lpVtbl->GetAdapterIdentifier(ex, i, 0, &id);
      h2 = SUCCEEDED(h1) ? ex->lpVtbl->GetAdapterLUID(ex, i, &luid) : h1;
      if (FAILED(h2)) {
         printf("GLP-DXI9-ITEM adapter[%u] get_identifier hr=0x%08lx get_luid hr=0x%08lx\n",
                (unsigned)i, (unsigned long)h1, (unsigned long)h2);
         continue;
      }
      memset(&list[n], 0, sizeof(list[n]));
      list[n].index = i;
      snprintf(list[n].desc, sizeof(list[n].desc), "%s", id.Description);
      snprintf(list[n].driver, sizeof(list[n].driver), "%s", id.Driver);
      list[n].vendor = id.VendorId;
      list[n].device = id.DeviceId;
      list[n].luid = luid;
      list[n].type_status = dxi_adapter_type(luid, &list[n].type_bits);
      list[n].type_ok = (list[n].type_status == 0);
      n++;
   }

   memset(in, 0, sizeof(in));
   for (i = 0; i < (UINT)n; i++) {
      in[i].desc = list[i].desc;
      in[i].vendor_id = list[i].vendor;
      in[i].luid_high = (uint32_t)list[i].luid.HighPart;
      in[i].luid_low = (uint32_t)list[i].luid.LowPart;
      in[i].type_bits = list[i].type_bits;
      in[i].type_query_ok = list[i].type_ok;
      in[i].type_query_status = list[i].type_status;
   }
   memset(&res, 0, sizeof(res));
   adpick_select(in, n, &res);

   for (i = 0; i < (UINT)n; i++) {
      if (res.repeat[i] == 1) {
         printf("GLP-DXI9-ITEM adapter[%u] desc=\"%s\" vendor=0x%04x device=0x%04x "
                "luid=0x%08x:0x%08x type=%s pick=%s\n",
                (unsigned)list[i].index, list[i].desc, (unsigned)list[i].vendor,
                (unsigned)list[i].device, (unsigned)list[i].luid.HighPart,
                (unsigned)list[i].luid.LowPart, list[i].type_ok ? "queried" : "unknown",
                adpick_reason_text(res.reason[i], list[i].type_ok));
      } else {
         printf("GLP-DXI9-ITEM adapter[%u] desc=\"%s\" vendor=0x%04x device=0x%04x "
                "luid=0x%08x:0x%08x type=%s pick=same_as_adapter[%u](%d)\n",
                (unsigned)list[i].index, list[i].desc, (unsigned)list[i].vendor,
                (unsigned)list[i].device, (unsigned)list[i].luid.HighPart,
                (unsigned)list[i].luid.LowPart, list[i].type_ok ? "queried" : "unknown",
                (unsigned)list[res.first_of_reason[i]].index, res.repeat[i]);
      }
      if (!list[i].type_ok) {
         printf("GLP-DXI9-ITEM adapter[%u] adapter_type_query status=0x%08lx\n",
                (unsigned)list[i].index, (unsigned long)list[i].type_status);
      }
   }

   *chosen = res.chosen;
   return n;
}

/*
 * 在一台适配器上建 D3D9Ex 设备：窗口模式、隐藏的焦点窗口、多线程保护（规范要求
 * D3DCREATE_MULTITHREADED）。失败时打印 hr 并返回 NULL。
 */
static IDirect3DDevice9Ex *
dxi9_make_device(IDirect3D9Ex *ex, UINT adapter, HWND hwnd)
{
   D3DPRESENT_PARAMETERS pp;
   const DWORD flags =
      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE | D3DCREATE_MULTITHREADED;
   IDirect3DDevice9Ex *dev = NULL;
   HRESULT hr;

   memset(&pp, 0, sizeof(pp));
   pp.Windowed = TRUE;
   pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
   pp.hDeviceWindow = hwnd;
   pp.BackBufferWidth = GLPROBE_DXI_SIZE;
   pp.BackBufferHeight = GLPROBE_DXI_SIZE;
   pp.BackBufferFormat = D3DFMT_X8R8G8B8;
   pp.BackBufferCount = 1;
   pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
   hr = ex->lpVtbl->CreateDeviceEx(ex, adapter, D3DDEVTYPE_HAL, hwnd, flags, &pp, NULL, &dev);
   if (FAILED(hr) || dev == NULL) {
      printf("GLP-DXI9-ITEM create_device adapter=%u flags=0x%08lx hr=0x%08lx\n", (unsigned)adapter,
             (unsigned long)flags, (unsigned long)hr);
      return NULL;
   }
   return dev;
}

/* ---- D3D 一侧的填充与读回 ------------------------------------------------------- */

/*
 * 用四色象限图样填一个渲染目标表面：每个象限一次 ColorFill。ColorFill 的矩形按 D3D 的
 * 行号（第 0 行在上），与图样按纹理行序定义的象限一致。返回 1 成功。
 */
static int
dxi9_fill_quadrants(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *surf, int pat)
{
   D3DSURFACE_DESC d;
   unsigned q;
   int ok = 1;

   memset(&d, 0, sizeof(d));
   if (FAILED(surf->lpVtbl->GetDesc(surf, &d))) {
      printf("GLP-DXI9-ITEM colorfill_getdesc surf=%p\n", (void *)surf);
      return 0;
   }
   for (q = 0; q < 4; q++) {
      const unsigned char *c = (pat == 0) ? glp_dxi_pat_a[q] : glp_dxi_pat_b[q];
      const D3DCOLOR color = D3DCOLOR_ARGB(255, c[0], c[1], c[2]);
      RECT r;
      HRESULT hr;

      r.left = (q & 1u) ? (LONG)(d.Width / 2) : 0;
      r.right = (q & 1u) ? (LONG)d.Width : (LONG)(d.Width / 2);
      r.top = (q & 2u) ? (LONG)(d.Height / 2) : 0;
      r.bottom = (q & 2u) ? (LONG)d.Height : (LONG)(d.Height / 2);
      hr = dev->lpVtbl->ColorFill(dev, surf, &r, color);
      if (FAILED(hr)) {
         printf("GLP-DXI9-ITEM colorfill surf=%p quadrant=%u rect=%ld,%ld,%ld,%ld hr=0x%08lx\n",
                (void *)surf, q, (long)r.left, (long)r.top, (long)r.right, (long)r.bottom,
                (unsigned long)hr);
         ok = 0;
      }
   }
   return ok;
}

/*
 * 等 D3D9 设备上的工作完成：发一个事件查询，GetData 到完成为止。解锁之后 D3D 一侧的读回
 * 要先等这一步，否则动态缓冲的读回可能取得尚未更新的存储。查询建不成时打印一行，不做
 * 等待；10 秒仍未完成时打印一行并返回，读回按实际内容判。
 */
static void
dxi9_wait_device(IDirect3DDevice9Ex *dev)
{
   IDirect3DQuery9 *ev = NULL;
   HRESULT hr;
   unsigned spins;

   hr = dev->lpVtbl->CreateQuery(dev, D3DQUERYTYPE_EVENT, &ev);
   if (FAILED(hr) || ev == NULL) {
      printf("GLP-DXI9-ITEM wait_device field=CreateQuery type=EVENT hr=0x%08lx\n",
             (unsigned long)hr);
      return;
   }
   ev->lpVtbl->Issue(ev, D3DISSUE_END);
   for (spins = 0; spins < 10000; spins++) {
      if (ev->lpVtbl->GetData(ev, NULL, 0, D3DGETDATA_FLUSH) != S_FALSE)
         break;
      Sleep(1);
   }
   if (spins == 10000)
      printf("GLP-DXI9-ITEM wait_device type=EVENT pending_ms=10000\n");
   ev->lpVtbl->Release(ev);
}

/*
 * 把一个渲染目标表面整张读回：建同样尺寸的 SYSTEMMEM 系统内存表面，GetRenderTargetData
 * 进去，再 LockRect 拷成紧凑的 R,G,B,A 缓冲（第 0 行是表面的第一行）。失败返回 NULL 并
 * 打印原因。
 */
static unsigned char *
dxi9_read_surface(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *surf, unsigned *w, unsigned *h)
{
   D3DSURFACE_DESC d;
   IDirect3DSurface9 *mem = NULL;
   D3DLOCKED_RECT lr;
   unsigned char *img = NULL;
   HRESULT hr;
   unsigned x, y;

   memset(&d, 0, sizeof(d));
   if (FAILED(surf->lpVtbl->GetDesc(surf, &d))) {
      printf("GLP-DXI9-ITEM read_getdesc surf=%p\n", (void *)surf);
      return NULL;
   }
   *w = d.Width;
   *h = d.Height;
   if (d.Format != D3DFMT_A8R8G8B8 && d.Format != D3DFMT_X8R8G8B8) {
      printf("GLP-DXI9-ITEM read_format format=0x%08lx expect=A8R8G8B8_or_X8R8G8B8\n",
             (unsigned long)d.Format);
      return NULL;
   }
   dxi9_wait_device(dev);
   hr = dev->lpVtbl->CreateOffscreenPlainSurface(dev, d.Width, d.Height, d.Format,
                                                D3DPOOL_SYSTEMMEM, &mem, NULL);
   if (FAILED(hr) || mem == NULL) {
      printf("GLP-DXI9-ITEM read_create_surface %ux%u hr=0x%08lx\n", (unsigned)d.Width,
             (unsigned)d.Height, (unsigned long)hr);
      return NULL;
   }
   hr = dev->lpVtbl->GetRenderTargetData(dev, surf, mem);
   if (FAILED(hr)) {
      printf("GLP-DXI9-ITEM get_rendertarget_data surf=%p hr=0x%08lx\n", (void *)surf,
             (unsigned long)hr);
      mem->lpVtbl->Release(mem);
      return NULL;
   }
   memset(&lr, 0, sizeof(lr));
   hr = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
   if (FAILED(hr) || lr.pBits == NULL) {
      printf("GLP-DXI9-ITEM read_lock hr=0x%08lx\n", (unsigned long)hr);
      mem->lpVtbl->Release(mem);
      return NULL;
   }
   img = malloc((size_t)d.Width * d.Height * 4);
   if (img != NULL) {
      for (y = 0; y < d.Height; y++) {
         const unsigned char *row = (const unsigned char *)lr.pBits + (size_t)y * (size_t)lr.Pitch;

         for (x = 0; x < d.Width; x++) {
            /* A8R8G8B8/X8R8G8B8 的小端字节序是 B,G,R,A；比对用的缓冲是 R,G,B,A。 */
            unsigned char *p = img + ((size_t)y * d.Width + x) * 4;

            p[0] = row[x * 4 + 2];
            p[1] = row[x * 4 + 1];
            p[2] = row[x * 4 + 0];
            p[3] = row[x * 4 + 3];
         }
      }
   }
   mem->lpVtbl->UnlockRect(mem);
   mem->lpVtbl->Release(mem);
   if (img == NULL)
      printf("GLP-DXI9-ITEM read_out_of_memory bytes=%u\n", (unsigned)(d.Width * d.Height * 4));
   return img;
}

/*
 * 一个图形子测试的完整往返：D3D 写图样甲 → 锁定 → GL 读回逐像素比对甲 → GL 写图样乙 →
 * 解锁 → D3D 读回逐像素比对乙。is_rb 为 1 时按渲染缓冲挂载，否则按 GL_TEXTURE_2D。
 * 返回 1 表示两步都对；失败时 *reason 是原因，明细已打印。
 */
static int
dxi9_roundtrip_surface(dxi9_state *s, const char *name, IDirect3DSurface9 *surf, GLuint gname,
                       HANDLE obj, int is_rb, const char **reason)
{
   unsigned char *glbuf = NULL;
   unsigned char *d3dbuf = NULL;
   unsigned w = GLPROBE_DXI_SIZE, h = GLPROBE_DXI_SIZE;
   int locked = 0;
   int ok = 0;

   glbuf = malloc((size_t)w * h * 4);
   if (glbuf == NULL) {
      *reason = "out_of_memory";
      return 0;
   }
   if (!dxi9_fill_quadrants(s->dev, surf, 0)) {
      *reason = "d3d_fill";
      goto out;
   }
   if (!dxi9_lock(s, obj)) {
      *reason = "lock";
      goto out;
   }
   locked = 1;
   if (!dxi9_gl_attach(s, gname, is_rb)) {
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
   printf("GLP-DXI9-ITEM name=%s d3d_to_gl=ok pixels=%u\n", name, w * h);

   if (!dxi_gl_clear_quadrants(w, h, 1, 0x0fu)) {
      *reason = "gl_write";
      goto out;
   }
   if (!dxi9_unlock(s, obj)) {
      *reason = "unlock";
      locked = 0;
      goto out;
   }
   locked = 0;

   d3dbuf = dxi9_read_surface(s->dev, surf, &w, &h);
   if (d3dbuf == NULL) {
      *reason = "d3d_readback";
      goto out;
   }
   if (!dxi_check_quadrants(d3dbuf, w, h, 1, name)) {
      *reason = "mismatch_gl_to_d3d";
      goto out;
   }
   printf("GLP-DXI9-ITEM name=%s gl_to_d3d=ok pixels=%u\n", name, w * h);
   ok = 1;

out:
   if (locked)
      dxi9_unlock(s, obj);
   free(glbuf);
   free(d3dbuf);
   return ok;
}

/* ---- 环境行 --------------------------------------------------------------------- */

/* 一个 hr 字段的打印文本：没尝试过时写 none，尝试过写 0x…。返回 buf。 */
static const char *
dxi9_hr_text(char *buf, size_t cap, int attempted, HRESULT hr)
{
   if (attempted)
      snprintf(buf, cap, "0x%08lx", (unsigned long)hr);
   else
      snprintf(buf, cap, "none");
   return buf;
}

/*
 * 打印环境行 GLP-DXENV 与它的明细行。字段按 D3D9Ex 的一侧取：
 *   rt_shared_hr      CreateRenderTarget(..., pSharedHandle) 的 hr，未尝试时 none
 *   rt_handle         同一渲染目标的共享句柄：nonempty / empty / none（没建成）
 *   tex_shared_hr     CreateTexture(..., D3DUSAGE_RENDERTARGET, pSharedHandle) 的 hr
 *   stretch_from_tex  StretchRect 从渲染目标纹理的第 0 级表面到同尺寸的渲染目标：1 成功，
 *                     0 失败（另打一行 GLP-DXENV-ITEM 写 hr），未尝试时 none
 * 取不到的每一项另打一行 GLP-DXENV-ITEM 写明对象、字段与 hr（拒绝要写原因）。
 */
static void
dxi9_print_env(dxi9_state *s)
{
   IDirect3DSurface9 *rt_shared = NULL;
   IDirect3DSurface9 *rt_dst = NULL;
   IDirect3DSurface9 *tex_surf = NULL;
   IDirect3DTexture9 *tex_shared = NULL;
   HANDLE rt_handle = NULL;
   HANDLE tex_handle = NULL;
   HRESULT hr_rt = E_FAIL;
   HRESULT hr_tex = E_FAIL;
   HRESULT hr_stretch = E_FAIL;
   int rt_attempted = 0;
   int tex_attempted = 0;
   int stretch_attempted = 0;
   int rt_state = 0; /* 0 = 没建成，1 = 句柄为空，2 = 句柄非空 */
   char br[24], bt[24];

   if (s->dev != NULL) {
      hr_rt = s->dev->lpVtbl->CreateRenderTarget(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE,
                                                 D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                                 &rt_shared, &rt_handle);
      rt_attempted = 1;
      if (FAILED(hr_rt) || rt_shared == NULL) {
         printf("GLP-DXENV-ITEM name=rt_shared field=CreateRenderTarget pSharedHandle=1 "
                "hr=0x%08lx\n",
                (unsigned long)hr_rt);
         rt_shared = NULL;
      } else {
         rt_state = (rt_handle != NULL) ? 2 : 1;
      }

      hr_tex = s->dev->lpVtbl->CreateTexture(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, 1,
                                             D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                             D3DPOOL_DEFAULT, &tex_shared, &tex_handle);
      tex_attempted = 1;
      if (FAILED(hr_tex) || tex_shared == NULL) {
         printf("GLP-DXENV-ITEM name=tex_shared field=CreateTexture usage=RENDERTARGET "
                "pSharedHandle=1 hr=0x%08lx\n",
                (unsigned long)hr_tex);
         tex_shared = NULL;
      } else if (tex_handle == NULL) {
         printf("GLP-DXENV-ITEM name=tex_shared field=pSharedHandle value=empty\n");
      }
   }

   if (tex_shared != NULL) {
      if (FAILED(tex_shared->lpVtbl->GetSurfaceLevel(tex_shared, 0, &tex_surf)) ||
          tex_surf == NULL) {
         printf("GLP-DXENV-ITEM name=tex_shared field=GetSurfaceLevel level=0 result=failed\n");
         tex_surf = NULL;
      }
   }
   if (tex_surf != NULL && s->dev != NULL) {
      if (FAILED(s->dev->lpVtbl->CreateRenderTarget(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE,
                                                    D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0,
                                                    FALSE, &rt_dst, NULL)) ||
          rt_dst == NULL) {
         printf("GLP-DXENV-ITEM name=stretch_from_tex field=CreateRenderTarget result=failed\n");
      } else {
         hr_stretch = s->dev->lpVtbl->StretchRect(s->dev, tex_surf, NULL, rt_dst, NULL,
                                                  D3DTEXF_NONE);
         stretch_attempted = 1;
         if (FAILED(hr_stretch))
            printf("GLP-DXENV-ITEM name=stretch_from_tex field=StretchRect from=RT_texture "
                   "to=RT filter=NONE hr=0x%08lx\n",
                   (unsigned long)hr_stretch);
      }
   }

   /* 共享句柄是旧式全局句柄：不是真句柄，不能 CloseHandle，也不能 DuplicateHandle。 */
   printf("GLP-DXENV d3d9ex rt_shared_hr=%s rt_handle=%s tex_shared_hr=%s stretch_from_tex=%s\n",
          dxi9_hr_text(br, sizeof(br), rt_attempted, hr_rt),
          rt_state == 2 ? "nonempty" : (rt_state == 1 ? "empty" : "none"),
          dxi9_hr_text(bt, sizeof(bt), tex_attempted, hr_tex),
          stretch_attempted ? (SUCCEEDED(hr_stretch) ? "1" : "0") : "none");
   if (s->dev != NULL) {
      printf("GLP-DXENV-ITEM name=d3d9ex_device adapter=%u luid=0x%08x:0x%08x desc=\"%s\" "
             "driver=\"%s\"\n",
             (unsigned)s->adapter, (unsigned)s->luid.HighPart, (unsigned)s->luid.LowPart, s->desc,
             s->driver);
   }

   if (tex_surf != NULL)
      tex_surf->lpVtbl->Release(tex_surf);
   if (rt_dst != NULL)
      rt_dst->lpVtbl->Release(rt_dst);
   if (tex_shared != NULL)
      tex_shared->lpVtbl->Release(tex_shared);
   if (rt_shared != NULL)
      rt_shared->lpVtbl->Release(rt_shared);
}

/* ---- 图形子测试 ----------------------------------------------------------------- */

/*
 * dxi9_rt_shared：带 pSharedHandle 的渲染目标，用 wglDXSetResourceShareHandleNV 交句柄后
 * 注册为 GL_RENDERBUFFER，走零拷贝。
 *
 * 注册失败记 SKIP 而不是 FAIL：扩展规范允许驱动拒绝一条资源，电脑上的 NVIDIA 驱动就可能
 * 拒绝。失败的对象、类型、访问方式与 GetLastError 已由 dxi9_register 打印。
 */
static void
dxi9_case_rt_shared(dxi9_state *s)
{
   const char *name = "dxi9_rt_shared";
   const char *reason = "mismatch";
   IDirect3DSurface9 *rt = NULL;
   HANDLE share = NULL;
   HANDLE obj = NULL;
   GLuint grb = 0;
   HRESULT hr;
   DWORD gle;
   int ok = 0;
   int skipped = 0;

   printf("GLP-DXI9 name=%s path=zero-copy handle=kmt type=GL_RENDERBUFFER\n", name);
   DXI9_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   hr = s->dev->lpVtbl->CreateRenderTarget(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE,
                                           D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt,
                                           &share);
   if (FAILED(hr) || rt == NULL) {
      printf("GLP-DXI9-ITEM name=%s create_render_target hr=0x%08lx pSharedHandle=1\n", name,
             (unsigned long)hr);
      dxi9_test(s, name, 0, "create_render_target");
      return;
   }
   if (share == NULL)
      printf("GLP-DXI9-ITEM name=%s create_render_target pSharedHandle=empty\n", name);

   s->dgl.GenRenderbuffers(1, &grb);
   if (grb == 0) {
      reason = "gen_renderbuffer";
      goto out;
   }
   SetLastError(0);
   if (!s->nv.SetResourceShareHandle(rt, share)) {
      gle = GetLastError();
      printf("GLP-DXI9-ITEM name=%s set_share_handle handle=%p failed gle=0x%08lx(%s)\n", name,
             (void *)share, (unsigned long)gle, dxi9_error_text(gle));
      reason = "share_handle";
      goto out;
   }
   obj = dxi9_register(s, rt, grb, GL_RENDERBUFFER, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      skipped = 1;
      goto out;
   }
   ok = dxi9_roundtrip_surface(s, name, rt, grb, obj, 1, &reason);

out:
   if (obj != NULL)
      dxi9_unregister(s, obj);
   if (grb != 0)
      s->dgl.DeleteRenderbuffers(1, &grb);
   if (rt != NULL)
      rt->lpVtbl->Release(rt);
   if (skipped)
      printf("TEST %s SKIP reason=register_failed\n", name);
   else
      dxi9_test(s, name, ok, reason);
}

/*
 * dxi9_tex_shared：带 pSharedHandle 的渲染目标纹理，交句柄后注册为 GL_TEXTURE_2D，走
 * 零拷贝。注册失败同样记 SKIP，原因 register_failed。
 */
static void
dxi9_case_tex_shared(dxi9_state *s)
{
   const char *name = "dxi9_tex_shared";
   const char *reason = "mismatch";
   IDirect3DTexture9 *tex = NULL;
   IDirect3DSurface9 *surf = NULL;
   HANDLE share = NULL;
   HANDLE obj = NULL;
   GLuint gtex = 0;
   HRESULT hr;
   DWORD gle;
   int ok = 0;
   int skipped = 0;

   printf("GLP-DXI9 name=%s path=zero-copy handle=kmt type=GL_TEXTURE_2D\n", name);
   DXI9_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   hr = s->dev->lpVtbl->CreateTexture(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE, 1,
                                      D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex,
                                      &share);
   if (FAILED(hr) || tex == NULL) {
      printf("GLP-DXI9-ITEM name=%s create_texture hr=0x%08lx usage=RENDERTARGET pSharedHandle=1\n",
             name, (unsigned long)hr);
      dxi9_test(s, name, 0, "create_texture");
      return;
   }
   if (share == NULL)
      printf("GLP-DXI9-ITEM name=%s create_texture pSharedHandle=empty\n", name);
   hr = tex->lpVtbl->GetSurfaceLevel(tex, 0, &surf);
   if (FAILED(hr) || surf == NULL) {
      printf("GLP-DXI9-ITEM name=%s get_surface_level level=0 hr=0x%08lx\n", name,
             (unsigned long)hr);
      dxi9_test(s, name, 0, "get_surface_level");
      return;
   }

   glGenTextures(1, &gtex);
   SetLastError(0);
   if (!s->nv.SetResourceShareHandle(tex, share)) {
      gle = GetLastError();
      printf("GLP-DXI9-ITEM name=%s set_share_handle handle=%p failed gle=0x%08lx(%s)\n", name,
             (void *)share, (unsigned long)gle, dxi9_error_text(gle));
      reason = "share_handle";
      goto out;
   }
   obj = dxi9_register(s, tex, gtex, GL_TEXTURE_2D, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      skipped = 1;
      goto out;
   }
   ok = dxi9_roundtrip_surface(s, name, surf, gtex, obj, 0, &reason);

out:
   if (obj != NULL)
      dxi9_unregister(s, obj);
   if (gtex != 0)
      glDeleteTextures(1, &gtex);
   if (surf != NULL)
      surf->lpVtbl->Release(surf);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   if (skipped)
      printf("TEST %s SKIP reason=register_failed\n", name);
   else
      dxi9_test(s, name, ok, reason);
}

/* dxi9_rt_plain：不交句柄的渲染目标，注册为 GL_RENDERBUFFER，走副本。 */
static void
dxi9_case_rt_plain(dxi9_state *s)
{
   const char *name = "dxi9_rt_plain";
   const char *reason = "mismatch";
   IDirect3DSurface9 *rt = NULL;
   HANDLE obj = NULL;
   GLuint grb = 0;
   HRESULT hr;
   int ok = 0;

   printf("GLP-DXI9 name=%s path=copy type=GL_RENDERBUFFER\n", name);
   DXI9_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   hr = s->dev->lpVtbl->CreateRenderTarget(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE,
                                           D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt,
                                           NULL);
   if (FAILED(hr) || rt == NULL) {
      printf("GLP-DXI9-ITEM name=%s create_render_target hr=0x%08lx pSharedHandle=0\n", name,
             (unsigned long)hr);
      dxi9_test(s, name, 0, "create_render_target");
      return;
   }
   s->dgl.GenRenderbuffers(1, &grb);
   if (grb == 0) {
      reason = "gen_renderbuffer";
      goto out;
   }
   obj = dxi9_register(s, rt, grb, GL_RENDERBUFFER, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      reason = "register";
      goto out;
   }
   ok = dxi9_roundtrip_surface(s, name, rt, grb, obj, 1, &reason);

out:
   if (obj != NULL)
      dxi9_unregister(s, obj);
   if (grb != 0)
      s->dgl.DeleteRenderbuffers(1, &grb);
   if (rt != NULL)
      rt->lpVtbl->Release(rt);
   dxi9_test(s, name, ok, reason);
}

/* 顶点缓冲的逐字节图样：甲按序号取低 8 位，乙把它按位取反再异或 0xa5。 */
static unsigned char
dxi9_buffer_byte(int pat, unsigned i)
{
   const unsigned b = i & 0xffu;

   return (unsigned char)(pat == 0 ? b : (0xa5u ^ (b ^ 0xffu)));
}

/*
 * dxi9_vb：D3DUSAGE_DYNAMIC 的 4096 字节顶点缓冲注册为 GL_NONE，走暂存。D3D 用 Lock 写
 * 图样甲，GL 经 glGetBufferSubData 读回比对，再用 glBufferSubData 写图样乙，解锁后 D3D
 * 用 Lock(D3DLOCK_READONLY) 读回比对乙。
 */
static void
dxi9_case_vb(dxi9_state *s)
{
   const char *name = "dxi9_vb";
   const char *reason = "mismatch";
   IDirect3DVertexBuffer9 *vb = NULL;
   HANDLE obj = NULL;
   GLuint gbuf = 0;
   unsigned char *glbuf = NULL;
   void *d3dbits = NULL;
   const unsigned size = GLPROBE_DXI_BUFFER_BYTES;
   unsigned i;
   HRESULT hr;
   int d3d_locked = 0;
   int locked = 0;
   int ok = 0;

   printf("GLP-DXI9 name=%s path=staging bytes=%u usage=DYNAMIC\n", name, size);
   DXI9_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");
   hr = s->dev->lpVtbl->CreateVertexBuffer(s->dev, size, D3DUSAGE_DYNAMIC, 0, D3DPOOL_DEFAULT, &vb,
                                           NULL);
   if (FAILED(hr) || vb == NULL) {
      printf("GLP-DXI9-ITEM name=%s create_vertex_buffer bytes=%u usage=DYNAMIC hr=0x%08lx\n", name,
             size, (unsigned long)hr);
      dxi9_test(s, name, 0, "create_vertex_buffer");
      return;
   }
   glbuf = malloc(size);
   if (glbuf == NULL) {
      reason = "out_of_memory";
      goto out;
   }

   /* D3D 写图样甲。 */
   hr = vb->lpVtbl->Lock(vb, 0, size, &d3dbits, 0);
   if (FAILED(hr) || d3dbits == NULL) {
      printf("GLP-DXI9-ITEM name=%s lock_write hr=0x%08lx\n", name, (unsigned long)hr);
      reason = "d3d_fill";
      goto out;
   }
   for (i = 0; i < size; i++)
      ((unsigned char *)d3dbits)[i] = dxi9_buffer_byte(0, i);
   vb->lpVtbl->Unlock(vb);
   d3dbits = NULL;

   s->gl.GenBuffers(1, &gbuf);
   obj = dxi9_register(s, vb, gbuf, GL_NONE, WGL_ACCESS_READ_WRITE_NV);
   if (obj == NULL) {
      reason = "register";
      goto out;
   }
   if (!dxi9_lock(s, obj)) {
      reason = "lock";
      goto out;
   }
   locked = 1;

   s->gl.BindBuffer(GL_ARRAY_BUFFER, gbuf);
   s->dgl.GetBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)size, glbuf);
   for (i = 0; i < size; i++) {
      if (glbuf[i] != dxi9_buffer_byte(0, i)) {
         printf("GLP-DXI9-ITEM name=%s mismatch_d3d_to_gl offset=%u got=%u want=%u\n", name, i,
                glbuf[i], dxi9_buffer_byte(0, i));
         reason = "mismatch_d3d_to_gl";
         goto out;
      }
   }
   printf("GLP-DXI9-ITEM name=%s d3d_to_gl=ok bytes=%u\n", name, size);

   for (i = 0; i < size; i++)
      glbuf[i] = dxi9_buffer_byte(1, i);
   s->dgl.BufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)size, glbuf);
   s->gl.BindBuffer(GL_ARRAY_BUFFER, 0);
   if (glGetError() != GL_NO_ERROR) {
      reason = "gl_write";
      goto out;
   }
   if (!dxi9_unlock(s, obj)) {
      reason = "unlock";
      locked = 0;
      goto out;
   }
   locked = 0;

   /* D3D 读回：先等设备上的工作完成，再 Lock 整份缓冲。 */
   dxi9_wait_device(s->dev);
   hr = vb->lpVtbl->Lock(vb, 0, size, &d3dbits, D3DLOCK_READONLY);
   if (FAILED(hr) || d3dbits == NULL) {
      printf("GLP-DXI9-ITEM name=%s lock_read hr=0x%08lx\n", name, (unsigned long)hr);
      d3dbits = NULL;
      reason = "d3d_readback";
      goto out;
   }
   d3d_locked = 1;
   for (i = 0; i < size; i++) {
      if (((const unsigned char *)d3dbits)[i] != dxi9_buffer_byte(1, i)) {
         printf("GLP-DXI9-ITEM name=%s mismatch_gl_to_d3d offset=%u got=%u want=%u\n", name, i,
                ((const unsigned char *)d3dbits)[i], dxi9_buffer_byte(1, i));
         reason = "mismatch_gl_to_d3d";
         goto out;
      }
   }
   printf("GLP-DXI9-ITEM name=%s gl_to_d3d=ok bytes=%u\n", name, size);
   ok = 1;

out:
   if (d3d_locked)
      vb->lpVtbl->Unlock(vb);
   if (locked)
      dxi9_unlock(s, obj);
   if (obj != NULL)
      dxi9_unregister(s, obj);
   if (gbuf != 0)
      s->gl.DeleteBuffers(1, &gbuf);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   free(glbuf);
   dxi9_test(s, name, ok, reason);
}

/* ---- 错误码组 ------------------------------------------------------------------- */

/*
 * 错误码组的一项：打印返回值与 GetLastError，并与规范期望的取值比较。
 * expect_result 是 "NULL"、"TRUE" 或 "FALSE"；expect_error 为 NULL 时不判错误码
 * （规范没有为这一项定错误码）。GetLastError 按低 16 位与期望的错误码名比较，原因见
 * dxi9_error_text。返回 1 表示这一项符合期望。
 */
static int
dxi9_error_item(const char *item, const char *call, const char *result, DWORD gle,
                const char *expect_result, const char *expect_error)
{
   const char *name = dxi9_error_text(gle);
   int ok_result = strcmp(result, expect_result) == 0;
   int ok_error = 1;

   if (expect_error != NULL)
      ok_error = (strcmp(name, expect_error) == 0);
   printf("GLP-DXI9-ITEM errors item=%s call=%s result=%s gle=0x%08lx(%s) "
          "expect=result=%s%s%s verdict=%s\n",
          item, call, result, (unsigned long)gle, name, expect_result,
          expect_error != NULL ? ",error=" : "", expect_error != NULL ? expect_error : "",
          (ok_result && ok_error) ? "ok" : "bad");
   return ok_result && ok_error;
}

/* 建一个不交句柄的 64×64 渲染目标（错误码组的各项共用）。失败时打印 hr 并返回 NULL。 */
static IDirect3DSurface9 *
dxi9_error_rt(dxi9_state *s, const char *item)
{
   IDirect3DSurface9 *rt = NULL;
   HRESULT hr = s->dev->lpVtbl->CreateRenderTarget(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE,
                                                   D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                                   &rt, NULL);

   if (FAILED(hr) || rt == NULL) {
      printf("GLP-DXI9-ITEM errors item=%s create_render_target hr=0x%08lx\n", item,
             (unsigned long)hr);
      return NULL;
   }
   return rt;
}

/* 错误码组里带一个 GL 渲染缓冲名的项：渲染目标、GL 名字与互操作对象。 */
typedef struct {
   IDirect3DSurface9 *rt;
   HANDLE obj;
   GLuint grb;
} dxi9_err_obj;

/* 建渲染目标、取 GL 渲染缓冲名、按给定的类型与访问方式注册。失败时返回 0（原因已打印）。 */
static int
dxi9_error_make(dxi9_state *s, dxi9_err_obj *o, const char *item, GLenum type, GLenum access)
{
   memset(o, 0, sizeof(*o));
   o->rt = dxi9_error_rt(s, item);
   if (o->rt == NULL)
      return 0;
   s->dgl.GenRenderbuffers(1, &o->grb);
   if (o->grb == 0)
      return 0;
   o->obj = dxi9_register(s, o->rt, o->grb, type, access);
   return o->obj != NULL;
}

/* 注销并释放一个 dxi9_err_obj（对象已注销过时 obj 为 NULL）。 */
static void
dxi9_error_free(dxi9_state *s, dxi9_err_obj *o)
{
   if (o->obj != NULL) {
      dxi9_unregister(s, o->obj);
      o->obj = NULL;
   }
   if (o->grb != 0) {
      s->dgl.DeleteRenderbuffers(1, &o->grb);
      o->grb = 0;
   }
   if (o->rt != NULL) {
      o->rt->lpVtbl->Release(o->rt);
      o->rt = NULL;
   }
}

/* 一台 D3D11 设备与它的模块句柄（只给错误码组的一项用）。 */
typedef struct {
   HMODULE lib;
   ID3D11Device *dev;
} dxi9_dev11;

/* 建一台 D3D11 硬件设备（FL 11_0 → 10_0）。失败时打印原因并返回 0。 */
static int
dxi9_open_d3d11(dxi9_dev11 *d)
{
   static const D3D_FEATURE_LEVEL fls[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
   dxi9_pfn_create11 create = NULL;
   D3D_FEATURE_LEVEL got = 0;
   HRESULT hr = E_FAIL;
   size_t i;

   memset(d, 0, sizeof(*d));
   d->lib = LoadLibraryA("d3d11.dll");
   if (d->lib == NULL) {
      const DWORD gle = GetLastError();

      printf("GLP-DXI9-ITEM errors item=d3d11_device field=LoadLibraryA name=d3d11.dll "
             "gle=0x%08lx(%s)\n",
             (unsigned long)gle, dxi9_error_text(gle));
      return 0;
   }
   create = (dxi9_pfn_create11)(void *)GetProcAddress(d->lib, "D3D11CreateDevice");
   if (create == NULL) {
      printf("GLP-DXI9-ITEM errors item=d3d11_device field=GetProcAddress "
             "name=D3D11CreateDevice result=absent\n");
      FreeLibrary(d->lib);
      d->lib = NULL;
      return 0;
   }
   for (i = 0; i < sizeof(fls) / sizeof(fls[0]); i++) {
      d->dev = NULL;
      hr = create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &fls[i], 1, D3D11_SDK_VERSION, &d->dev,
                  &got, NULL);
      if (SUCCEEDED(hr) && d->dev != NULL)
         return 1;
      if (d->dev != NULL) {
         d->dev->lpVtbl->Release(d->dev);
         d->dev = NULL;
      }
   }
   printf("GLP-DXI9-ITEM errors item=d3d11_device field=D3D11CreateDevice "
          "driver=HARDWARE hr=0x%08lx\n",
          (unsigned long)hr);
   FreeLibrary(d->lib);
   d->lib = NULL;
   return 0;
}

/* 释放 dxi9_dev11：先放设备，再放模块。 */
static void
dxi9_close_d3d11(dxi9_dev11 *d)
{
   if (d->dev != NULL) {
      d->dev->lpVtbl->Release(d->dev);
      d->dev = NULL;
   }
   if (d->lib != NULL) {
      FreeLibrary(d->lib);
      d->lib = NULL;
   }
}

/*
 * dxi_errors：规范列出的错误码，13 类、14 条 item 行（交句柄两次占两条）。每项打印返回值
 * 与 GetLastError，与规范期望比较；全部符合时这一项 PASS。用 D3D9Ex 与 D3D11 各一台设备：
 * D3D9Ex 的设备已在入口建好，D3D11 的设备给"给 D3D11 资源交句柄"与"注册 USAGE_DYNAMIC
 * 的二维纹理"两项用。某一项做不成时记 skipped 并打印原因，不计入 bad。
 */
static void
dxi_errors(dxi9_state *s)
{
   const char *name = "dxi_errors";
   int bad = 0;
   int skipped = 0;

   printf("GLP-DXI9 name=%s kinds=13\n", name);
   DXI9_NEED(s, s->dev != NULL && s->idev != NULL, "no_interop_device");

   /* 1) 非 Ex 的 IDirect3DDevice9 打开互操作设备：规范说 WDDM 上不能用。 */
   if (s->create9 == NULL) {
      printf("GLP-DXI9-ITEM errors item=d3d9_device call=Direct3DCreate9 result=absent "
             "reason=no_entry_point\n");
      skipped++;
   } else {
      IDirect3D9 *d3d9 = s->create9(D3D_SDK_VERSION);

      if (d3d9 == NULL) {
         printf("GLP-DXI9-ITEM errors item=d3d9_device call=Direct3DCreate9 result=NULL\n");
         skipped++;
      } else {
         D3DPRESENT_PARAMETERS pp;
         const DWORD flags = D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE |
                             D3DCREATE_MULTITHREADED;
         IDirect3DDevice9 *dev9 = NULL;
         HRESULT hr;

         memset(&pp, 0, sizeof(pp));
         pp.Windowed = TRUE;
         pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
         pp.hDeviceWindow = s->hwnd;
         pp.BackBufferWidth = GLPROBE_DXI_SIZE;
         pp.BackBufferHeight = GLPROBE_DXI_SIZE;
         pp.BackBufferFormat = D3DFMT_X8R8G8B8;
         pp.BackBufferCount = 1;
         hr = d3d9->lpVtbl->CreateDevice(d3d9, s->adapter, D3DDEVTYPE_HAL, s->hwnd, flags, &pp,
                                         &dev9);
         if (FAILED(hr) || dev9 == NULL) {
            printf("GLP-DXI9-ITEM errors item=d3d9_device call=CreateDevice adapter=%u "
                   "hr=0x%08lx\n",
                   (unsigned)s->adapter, (unsigned long)hr);
            skipped++;
         } else {
            HANDLE idev9;
            DWORD gle;

            SetLastError(0);
            idev9 = s->nv.OpenDevice(dev9);
            gle = GetLastError();
            if (!dxi9_error_item("d3d9_device", "wglDXOpenDeviceNV",
                                 idev9 == NULL ? "NULL" : "non-NULL", gle, "NULL",
                                 "ERROR_NOT_SUPPORTED"))
               bad++;
            if (idev9 != NULL)
               s->nv.CloseDevice(idev9);
            dev9->lpVtbl->Release(dev9);
         }
         d3d9->lpVtbl->Release(d3d9);
      }
   }

   /* 2) 没有当前上下文时注册：ERROR_INVALID_HANDLE。 */
   {
      IDirect3DSurface9 *rt = dxi9_error_rt(s, "no_context");

      if (rt == NULL) {
         skipped++;
      } else {
         GLuint grb = 0;
         HANDLE obj;
         DWORD gle;

         s->dgl.GenRenderbuffers(1, &grb);
         /* 先放开上下文，注册完再换回来；此后的 GL 调用都要求上下文是 current。 */
         wglMakeCurrent(NULL, NULL);
         SetLastError(0);
         obj = s->nv.RegisterObject(s->idev, rt, grb, GL_RENDERBUFFER,
                                    WGL_ACCESS_READ_WRITE_NV);
         gle = GetLastError();
         wglMakeCurrent(s->hdc, s->ctx);
         if (!dxi9_error_item("no_context", "wglDXRegisterObjectNV",
                              obj == NULL ? "NULL" : "non-NULL", gle, "NULL",
                              "ERROR_INVALID_HANDLE"))
            bad++;
         if (obj != NULL)
            s->nv.UnregisterObject(s->idev, obj);
         if (grb != 0)
            s->dgl.DeleteRenderbuffers(1, &grb);
         rt->lpVtbl->Release(rt);
      }
   }

   /* 3) access 为 3（三个取值之外）：ERROR_INVALID_DATA。 */
   {
      IDirect3DSurface9 *rt = dxi9_error_rt(s, "access3");

      if (rt == NULL) {
         skipped++;
      } else {
         GLuint grb = 0;
         HANDLE obj;
         DWORD gle;

         s->dgl.GenRenderbuffers(1, &grb);
         SetLastError(0);
         obj = s->nv.RegisterObject(s->idev, rt, grb, GL_RENDERBUFFER, (GLenum)3);
         gle = GetLastError();
         if (!dxi9_error_item("access3", "wglDXRegisterObjectNV",
                              obj == NULL ? "NULL" : "non-NULL", gle, "NULL",
                              "ERROR_INVALID_DATA"))
            bad++;
         if (obj != NULL)
            s->nv.UnregisterObject(s->idev, obj);
         if (grb != 0)
            s->dgl.DeleteRenderbuffers(1, &grb);
         rt->lpVtbl->Release(rt);
      }
   }

   /* 4) GL_TEXTURE_3D 注册二维纹理：ERROR_INVALID_DATA。 */
   {
      IDirect3DSurface9 *rt = dxi9_error_rt(s, "texture3d");

      if (rt == NULL) {
         skipped++;
      } else {
         GLuint grb = 0;
         HANDLE obj;
         DWORD gle;

         s->dgl.GenRenderbuffers(1, &grb);
         SetLastError(0);
         obj = s->nv.RegisterObject(s->idev, rt, grb, GL_TEXTURE_3D, WGL_ACCESS_READ_WRITE_NV);
         gle = GetLastError();
         if (!dxi9_error_item("texture3d", "wglDXRegisterObjectNV",
                              obj == NULL ? "NULL" : "non-NULL", gle, "NULL",
                              "ERROR_INVALID_DATA"))
            bad++;
         if (obj != NULL)
            s->nv.UnregisterObject(s->idev, obj);
         if (grb != 0)
            s->dgl.DeleteRenderbuffers(1, &grb);
         rt->lpVtbl->Release(rt);
      }
   }

   /* 5) 同一对象锁两次：第二次 ERROR_BUSY。
    * 8) 锁定中改访问方式：ERROR_BUSY。
    * 7) 锁定中注销：ERROR_BUSY。
    * 三项用同一个对象。驱动若在注销时与规范不符（返回 TRUE），对象已经不在了，后面不再
    * 解锁或注销它。 */
   {
      dxi9_err_obj o;
      DWORD gle;

      memset(&o, 0, sizeof(o));
      if (dxi9_error_make(s, &o, "lock_twice", GL_RENDERBUFFER, WGL_ACCESS_READ_WRITE_NV)) {
         HANDLE objs[1];

         objs[0] = o.obj;
         SetLastError(0);
         if (!s->nv.LockObjects(s->idev, 1, objs)) {
            gle = GetLastError();
            printf("GLP-DXI9-ITEM errors item=lock_twice call=wglDXLockObjectsNV first "
                   "result=FALSE gle=0x%08lx(%s) unexpected=first_lock_failed\n",
                   (unsigned long)gle, dxi9_error_text(gle));
            bad++;
         } else {
            BOOL again;
            BOOL acc;
            BOOL unreg;

            SetLastError(0);
            again = s->nv.LockObjects(s->idev, 1, objs);
            gle = GetLastError();
            if (!dxi9_error_item("lock_twice", "wglDXLockObjectsNV", again ? "TRUE" : "FALSE",
                                 gle, "FALSE", "ERROR_BUSY"))
               bad++;

            SetLastError(0);
            acc = s->nv.ObjectAccess(o.obj, WGL_ACCESS_WRITE_DISCARD_NV);
            gle = GetLastError();
            if (!dxi9_error_item("access_while_locked", "wglDXObjectAccessNV",
                                 acc ? "TRUE" : "FALSE", gle, "FALSE", "ERROR_BUSY"))
               bad++;

            SetLastError(0);
            unreg = s->nv.UnregisterObject(s->idev, o.obj);
            gle = GetLastError();
            if (!dxi9_error_item("unregister_while_locked", "wglDXUnregisterObjectNV",
                                 unreg ? "TRUE" : "FALSE", gle, "FALSE", "ERROR_BUSY"))
               bad++;
            if (unreg) {
               /* 对象已被注销：句柄不再有效，后面不再解锁或注销它。 */
               o.obj = NULL;
               printf("GLP-DXI9-ITEM errors item=unregister_while_locked "
                      "note=object_destroyed_while_locked\n");
            } else {
               SetLastError(0);
               if (!s->nv.UnlockObjects(s->idev, 1, objs)) {
                  gle = GetLastError();
                  printf("GLP-DXI9-ITEM errors item=lock_twice call=wglDXUnlockObjectsNV "
                         "result=FALSE gle=0x%08lx(%s) unexpected=unlock_failed\n",
                         (unsigned long)gle, dxi9_error_text(gle));
                  bad++;
               }
            }
         }
         dxi9_error_free(s, &o);
      } else {
         skipped++;
      }
   }

   /* 6) 未锁定解锁：ERROR_NOT_LOCKED。用另一个从未锁定的对象。 */
   {
      dxi9_err_obj o;
      DWORD gle;

      memset(&o, 0, sizeof(o));
      if (dxi9_error_make(s, &o, "unlock_not_locked", GL_RENDERBUFFER, WGL_ACCESS_READ_WRITE_NV)) {
         HANDLE objs[1];
         BOOL un;

         objs[0] = o.obj;
         SetLastError(0);
         un = s->nv.UnlockObjects(s->idev, 1, objs);
         gle = GetLastError();
         if (!dxi9_error_item("unlock_not_locked", "wglDXUnlockObjectsNV", un ? "TRUE" : "FALSE",
                              gle, "FALSE", "ERROR_NOT_LOCKED"))
            bad++;
         dxi9_error_free(s, &o);
      } else {
         skipped++;
      }
   }

   /* 9) 对象交给另一台互操作设备锁定：ERROR_INVALID_DATA。 */
   {
      dxi9_err_obj o;
      DWORD gle;

      memset(&o, 0, sizeof(o));
      if (dxi9_error_make(s, &o, "other_device", GL_RENDERBUFFER, WGL_ACCESS_READ_WRITE_NV)) {
         HANDLE idev2;

         SetLastError(0);
         idev2 = s->nv.OpenDevice(s->dev);
         gle = GetLastError();
         if (idev2 == NULL) {
            printf("GLP-DXI9-ITEM errors item=other_device call=wglDXOpenDeviceNV second "
                   "result=NULL gle=0x%08lx(%s) reason=no_second_interop_device\n",
                   (unsigned long)gle, dxi9_error_text(gle));
            skipped++;
         } else {
            HANDLE objs[1];
            BOOL locked;

            objs[0] = o.obj;
            SetLastError(0);
            locked = s->nv.LockObjects(idev2, 1, objs);
            gle = GetLastError();
            if (!dxi9_error_item("other_device", "wglDXLockObjectsNV",
                                 locked ? "TRUE" : "FALSE", gle, "FALSE", "ERROR_INVALID_DATA"))
               bad++;
            s->nv.CloseDevice(idev2);
         }
         dxi9_error_free(s, &o);
      } else {
         skipped++;
      }
   }

   /* 10) 同一 D3D9 资源交两次句柄：第二次 FALSE（规范没有为这一项定错误码）。 */
   {
      IDirect3DSurface9 *rt = NULL;
      HANDLE share = NULL;
      HRESULT hr = s->dev->lpVtbl->CreateRenderTarget(s->dev, GLPROBE_DXI_SIZE, GLPROBE_DXI_SIZE,
                                                      D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0,
                                                      FALSE, &rt, &share);

      if (FAILED(hr) || rt == NULL) {
         printf("GLP-DXI9-ITEM errors item=share_twice create_render_target hr=0x%08lx\n",
                (unsigned long)hr);
         skipped++;
      } else {
         DWORD gle;
         BOOL first;
         BOOL second;

         SetLastError(0);
         first = s->nv.SetResourceShareHandle(rt, share);
         gle = GetLastError();
         if (!dxi9_error_item("share_twice_first", "wglDXSetResourceShareHandleNV",
                              first ? "TRUE" : "FALSE", gle, "TRUE", NULL))
            bad++;
         SetLastError(0);
         second = s->nv.SetResourceShareHandle(rt, share);
         gle = GetLastError();
         if (!dxi9_error_item("share_twice_second", "wglDXSetResourceShareHandleNV",
                              second ? "TRUE" : "FALSE", gle, "FALSE", NULL))
            bad++;
         rt->lpVtbl->Release(rt);
      }
   }

   /* 11) D3D11 资源交句柄：TRUE（interop2：不是错误，没有作用）。
    * 12) D3D11 USAGE_DYNAMIC 的二维纹理注册：interop2 要求 D3D11 资源的用法是
    * USAGE_DEFAULT，本包的判定同样拒绝可锁定的资源，注册返回 ERROR_OPEN_FAILED。
    * 两项都要一台 D3D11 设备，合在一个块里建一次；12 用开在该设备上的互操作设备注册。 */
   {
      dxi9_dev11 d11;

      if (!dxi9_open_d3d11(&d11)) {
         skipped += 2;
      } else {
         DWORD gle;

         /* 11) D3D11 资源交句柄：TRUE。 */
         {
            D3D11_TEXTURE2D_DESC td;
            ID3D11Texture2D *tex11 = NULL;
            IDXGIResource *res = NULL;
            HANDLE share = NULL;
            HRESULT hr;

            memset(&td, 0, sizeof(td));
            td.Width = GLPROBE_DXI_SIZE;
            td.Height = GLPROBE_DXI_SIZE;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
            hr = d11.dev->lpVtbl->CreateTexture2D(d11.dev, &td, NULL, &tex11);
            if (FAILED(hr) || tex11 == NULL) {
               printf("GLP-DXI9-ITEM errors item=set_handle_d3d11 create_texture2d hr=0x%08lx\n",
                      (unsigned long)hr);
               skipped++;
            } else {
               hr = tex11->lpVtbl->QueryInterface(tex11, &IID_IDXGIResource, (void **)&res);
               if (FAILED(hr) || res == NULL) {
                  printf("GLP-DXI9-ITEM errors item=set_handle_d3d11 query_interface "
                         "iid=IDXGIResource hr=0x%08lx\n",
                         (unsigned long)hr);
                  skipped++;
               } else {
                  hr = res->lpVtbl->GetSharedHandle(res, &share);
                  if (FAILED(hr) || share == NULL) {
                     printf("GLP-DXI9-ITEM errors item=set_handle_d3d11 get_shared_handle "
                            "hr=0x%08lx\n",
                            (unsigned long)hr);
                     skipped++;
                  } else {
                     BOOL r;

                     SetLastError(0);
                     r = s->nv.SetResourceShareHandle(tex11, share);
                     gle = GetLastError();
                     if (!dxi9_error_item("set_handle_d3d11", "wglDXSetResourceShareHandleNV",
                                          r ? "TRUE" : "FALSE", gle, "TRUE", NULL))
                        bad++;
                  }
               }
            }
            if (res != NULL)
               res->lpVtbl->Release(res);
            if (tex11 != NULL)
               tex11->lpVtbl->Release(tex11);
         }

         /* 12) D3D11 USAGE_DYNAMIC 的二维纹理注册：NULL、ERROR_OPEN_FAILED。 */
         {
            HANDLE idev11;

            SetLastError(0);
            idev11 = s->nv.OpenDevice(d11.dev);
            gle = GetLastError();
            if (idev11 == NULL) {
               printf("GLP-DXI9-ITEM errors item=dynamic_texture call=wglDXOpenDeviceNV "
                      "result=NULL gle=0x%08lx(%s) reason=no_interop_device_for_d3d11\n",
                      (unsigned long)gle, dxi9_error_text(gle));
               skipped++;
            } else {
               D3D11_TEXTURE2D_DESC td;
               ID3D11Texture2D *tex11 = NULL;
               GLuint gtex = 0;
               HANDLE obj;
               HRESULT hr;

               memset(&td, 0, sizeof(td));
               td.Width = GLPROBE_DXI_SIZE;
               td.Height = GLPROBE_DXI_SIZE;
               td.MipLevels = 1;
               td.ArraySize = 1;
               td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
               td.SampleDesc.Count = 1;
               td.Usage = D3D11_USAGE_DYNAMIC;
               td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
               td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
               hr = d11.dev->lpVtbl->CreateTexture2D(d11.dev, &td, NULL, &tex11);
               if (FAILED(hr) || tex11 == NULL) {
                  printf("GLP-DXI9-ITEM errors item=dynamic_texture create_texture2d "
                         "usage=DYNAMIC hr=0x%08lx\n",
                         (unsigned long)hr);
                  skipped++;
               } else {
                  glGenTextures(1, &gtex);
                  SetLastError(0);
                  obj = s->nv.RegisterObject(idev11, tex11, gtex, GL_TEXTURE_2D,
                                             WGL_ACCESS_READ_WRITE_NV);
                  gle = GetLastError();
                  if (!dxi9_error_item("dynamic_texture", "wglDXRegisterObjectNV",
                                       obj == NULL ? "NULL" : "non-NULL", gle, "NULL",
                                       "ERROR_OPEN_FAILED"))
                     bad++;
                  if (obj != NULL)
                     s->nv.UnregisterObject(idev11, obj);
                  glDeleteTextures(1, &gtex);
                  tex11->lpVtbl->Release(tex11);
               }
               s->nv.CloseDevice(idev11);
            }
         }
         dxi9_close_d3d11(&d11);
      }
   }

   /* 13) 一次锁定多个对象、其中一个已锁：FALSE、ERROR_BUSY，其余仍未锁定。 */
   {
      dxi9_err_obj o[3];
      int made = 0;
      int i;

      memset(o, 0, sizeof(o));
      for (i = 0; i < 3; i++) {
         if (!dxi9_error_make(s, &o[i], "multi_lock", GL_RENDERBUFFER, WGL_ACCESS_READ_WRITE_NV))
            break;
         made++;
      }
      if (made < 3) {
         skipped++;
      } else {
         HANDLE objs[3];
         DWORD gle;
         int others_ok = 1;

         objs[0] = o[0].obj;
         objs[1] = o[1].obj;
         objs[2] = o[2].obj;
         SetLastError(0);
         if (!s->nv.LockObjects(s->idev, 1, &objs[1])) {
            gle = GetLastError();
            printf("GLP-DXI9-ITEM errors item=multi_lock call=wglDXLockObjectsNV first "
                   "result=FALSE gle=0x%08lx(%s) unexpected=first_lock_failed\n",
                   (unsigned long)gle, dxi9_error_text(gle));
            bad++;
         } else {
            BOOL all;

            SetLastError(0);
            all = s->nv.LockObjects(s->idev, 3, objs);
            gle = GetLastError();
            if (!dxi9_error_item("multi_lock", "wglDXLockObjectsNV", all ? "TRUE" : "FALSE", gle,
                                 "FALSE", "ERROR_BUSY"))
               bad++;
            /* 另外两个必须仍未锁定：各自单独再锁一次应当成功。 */
            for (i = 0; i < 3; i++) {
               HANDLE one[1];
               BOOL locked;

               if (i == 1)
                  continue;
               one[0] = objs[i];
               SetLastError(0);
               locked = s->nv.LockObjects(s->idev, 1, one);
               if (!locked) {
                  gle = GetLastError();
                  printf("GLP-DXI9-ITEM errors item=multi_lock_relock index=%d "
                         "call=wglDXLockObjectsNV result=FALSE gle=0x%08lx(%s)\n",
                         i, (unsigned long)gle, dxi9_error_text(gle));
                  others_ok = 0;
               } else {
                  s->nv.UnlockObjects(s->idev, 1, one);
               }
            }
            printf("GLP-DXI9-ITEM errors item=multi_lock_relock others_unlocked=%d verdict=%s\n",
                   others_ok, others_ok ? "ok" : "bad");
            if (!others_ok)
               bad++;
            s->nv.UnlockObjects(s->idev, 1, &objs[1]);
         }
      }
      for (i = 0; i < made; i++)
         dxi9_error_free(s, &o[i]);
   }

   printf("GLP-DXI9-ITEM errors kinds=13 items=14 bad=%d skipped=%d\n", bad, skipped);
   dxi9_test(s, name, bad == 0, "error_code_mismatch");
}

/* ---- 入口 ----------------------------------------------------------------------- */

/*
 * -dxi9 的入口。先取 d3d9.dll 的入口、建 GL 上下文、查扩展串、取入口，再按适配器逐个建
 * D3D9Ex 设备并开互操作设备（第一个成功的留下），然后是环境行与五个子测试。扩展不支持或
 * 上下文建不成时整组 SKIP，环境行照打。
 */
static void
glprobe_run_dxi9(HDC hdc, PFNWGLCREATECONTEXTATTRIBSARBPROC create, int *pass, int *fail)
{
   dxi9_state s;
   dxi9_adapter adapters[DXI9_MAX_ADAPTERS];
   dxi9_pfn_create9ex create9ex = NULL;
   HGLRC ctx = NULL;
   const char *ext = NULL;
   int has_interop = 0;
   int has_interop2 = 0;
   int can_interop = 0;
   int n_missing_nv = 0;
   int n_missing_gl = 0;
   int chosen = -1;
   int n_adapters = 0;
   int order[DXI9_MAX_ADAPTERS];
   int i;
   int major = 0, minor = 0;

   memset(&s, 0, sizeof(s));
   memset(adapters, 0, sizeof(adapters));
   s.pass = pass;
   s.fail = fail;
   s.hdc = hdc;

   /* D3D9 的焦点窗口与 GL 的窗口分开：GL 的窗口设过像素格式，D3D9 用自己的一个。 */
   s.hwnd = dxi9_make_window();
   if (s.hwnd == NULL) {
      printf("GLP-DXI9 reason=no_window detail=CreateWindowExA gle=0x%08lx(%s)\n",
             (unsigned long)GetLastError(), dxi9_error_text(GetLastError()));
      dxi9_skip_all("no_window");
      goto out;
   }

   /* ---- 运行时与 GL 上下文 ---- */
   s.d3d9 = LoadLibraryA("d3d9.dll");
   if (s.d3d9 != NULL) {
      create9ex = (dxi9_pfn_create9ex)(void *)GetProcAddress(s.d3d9, "Direct3DCreate9Ex");
      s.create9 = (dxi9_pfn_create9)(void *)GetProcAddress(s.d3d9, "Direct3DCreate9");
   }
   if (create9ex == NULL) {
      printf("GLP-DXI9 reason=no_d3d9ex detail=d3d9.dll=%s create9ex=%s\n",
             s.d3d9 != NULL ? "loaded" : "missing", create9ex != NULL ? "present" : "absent");
      dxi9_skip_all("no_d3d9ex");
      goto out;
   }
   {
      HRESULT hr = create9ex(D3D_SDK_VERSION, &s.d3d9ex);

      if (FAILED(hr) || s.d3d9ex == NULL) {
         printf("GLP-DXI9 reason=no_d3d9ex detail=Direct3DCreate9Ex hr=0x%08lx\n",
                (unsigned long)hr);
         s.d3d9ex = NULL;
         dxi9_skip_all("no_d3d9ex");
         goto out;
      }
   }

   if (create != NULL)
      ctx = glprobe_make_context(hdc, create, &major, &minor);
   if (ctx == NULL)
      printf("GLP-DXI9 reason=no_context detail=no_core_context_4_6_to_3_2\n");
   s.ctx = ctx;

   ext = dxi_wgl_extensions(hdc);
   has_interop = (ext != NULL) && glprobe_has_extension(ext, "WGL_NV_DX_interop");
   has_interop2 = (ext != NULL) && glprobe_has_extension(ext, "WGL_NV_DX_interop2");
   printf("GLP-DXEXT wgl_nv_dx_interop=%d wgl_nv_dx_interop2=%d\n", has_interop, has_interop2);
   if (ext == NULL)
      printf("GLP-DXI9-ITEM wgl_extensions=absent\n");

   if (ctx != NULL) {
      n_missing_gl = glprobe_gl_load(&s.gl, 0, 0);
      n_missing_gl += dxi_gl_load(&s.dgl);
      if (n_missing_gl != 0)
         printf("GLP-DXI9-ITEM gl_entry_points missing=%d\n", n_missing_gl);
      printf("GLP-DXI9-ITEM gl_context version=%d.%d\n", major, minor);
   }
   can_interop = (ctx != NULL) && has_interop && has_interop2 && n_missing_gl == 0;
   if (can_interop) {
      n_missing_nv = dxi_nv_load(&s.nv);
      if (n_missing_nv != 0)
         printf("GLP-DXI9-ITEM interop_entry_points missing=%d\n", n_missing_nv);
   }

   /* ---- 适配器：按公共规则排次序，第一个开得成互操作设备的留下 ---- */
   n_adapters = dxi9_enum_adapters(s.d3d9ex, adapters, &chosen);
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
   if (n_adapters == 0)
      printf("GLP-DXI9-ITEM adapters=none (the D3D9 runtime lists only adapters with a display "
             "output)\n");

   for (i = 0; i < n_adapters; i++) {
      dxi9_adapter *a = &adapters[order[i]];
      IDirect3DDevice9Ex *dev = dxi9_make_device(s.d3d9ex, a->index, s.hwnd);
      HANDLE idev = NULL;

      if (dev == NULL)
         continue;
      if (can_interop) {
         DWORD gle;

         SetLastError(0);
         idev = s.nv.OpenDevice(dev);
         gle = GetLastError();
         if (idev == NULL) {
            printf("GLP-DXI9-ITEM open_device adapter=%u luid=0x%08x:0x%08x result=failed "
                   "gle=0x%08lx(%s)\n",
                   (unsigned)a->index, (unsigned)a->luid.HighPart, (unsigned)a->luid.LowPart,
                   (unsigned long)gle, dxi9_error_text(gle));
         } else {
            printf("GLP-DXI9-ITEM open_device adapter=%u luid=0x%08x:0x%08x result=ok\n",
                   (unsigned)a->index, (unsigned)a->luid.HighPart, (unsigned)a->luid.LowPart);
         }
      }
      if (idev != NULL) {
         /* 第一个开得成互操作设备的适配器留下。 */
         if (s.dev != NULL)
            s.dev->lpVtbl->Release(s.dev);
         s.idev = idev;
         s.dev = dev;
         s.adapter = a->index;
         s.luid = a->luid;
         snprintf(s.desc, sizeof(s.desc), "%s", a->desc);
         snprintf(s.driver, sizeof(s.driver), "%s", a->driver);
         break;
      }
      if (s.dev == NULL) {
         /* 备用的第一个设备：扩展不可用时也要有设备打环境行。 */
         s.dev = dev;
         s.adapter = a->index;
         s.luid = a->luid;
         snprintf(s.desc, sizeof(s.desc), "%s", a->desc);
         snprintf(s.driver, sizeof(s.driver), "%s", a->driver);
      } else {
         dev->lpVtbl->Release(dev);
      }
   }
   if (s.dev == NULL)
      printf("GLP-DXI9-ITEM create_device result=none adapters=%d\n", n_adapters);
   else if (s.idev == NULL && can_interop)
      printf("GLP-DXI9-ITEM open_device result=none adapters=%d\n", n_adapters);

   dxi9_print_env(&s);

   /* ---- 前置条件不满足时整组按原因收尾 ---- */
   if (ctx == NULL) {
      dxi9_skip_all("no_context");
      goto out;
   }
   if (!has_interop || !has_interop2) {
      dxi9_skip_all("no_extension");
      goto out;
   }
   if (n_missing_gl != 0 || n_missing_nv != 0) {
      dxi9_fail_all("missing_entry_point");
      goto out;
   }
   if (s.dev == NULL || s.idev == NULL) {
      dxi9_fail_all("no_interop_device");
      goto out;
   }

   s.gl.GenFramebuffers(1, &s.fbo);
   if (s.fbo == 0) {
      printf("GLP-DXI9-ITEM gen_framebuffers failed\n");
      dxi9_fail_all("no_framebuffer");
      goto out;
   }

   dxi9_case_rt_shared(&s);
   dxi9_case_tex_shared(&s);
   dxi9_case_rt_plain(&s);
   dxi9_case_vb(&s);
   dxi_errors(&s);

   s.gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

out:
   /* 释放次序：先释放 GL 名字，再关互操作设备（要 current 的 GL 上下文），最后关设备与运行时。 */
   if (s.fbo != 0 && ctx != NULL && n_missing_gl == 0)
      s.gl.DeleteFramebuffers(1, &s.fbo);
   if (s.idev != NULL)
      s.nv.CloseDevice(s.idev);
   if (s.dev != NULL)
      s.dev->lpVtbl->Release(s.dev);
   if (s.d3d9ex != NULL)
      s.d3d9ex->lpVtbl->Release(s.d3d9ex);
   if (ctx != NULL) {
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(ctx);
   }
   if (s.d3d9 != NULL)
      FreeLibrary(s.d3d9);
   if (s.hwnd != NULL)
      DestroyWindow(s.hwnd);
}

#endif /* GLPROBE_DXI9_H */
