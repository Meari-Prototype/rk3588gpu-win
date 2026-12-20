/*
 * gpu-win/mesa/tests/capprobe/capprobe.c：截屏探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D3D-PRES-CAPT、DSP-SCAN-WB
 *
 * 在会话 1 截一块显示器，逐帧按 cap_judge.h 的规则判读，打印逐帧行与汇总行。三种截法：
 *   dda  IDXGIOutput5::DuplicateOutput1（没有 IDXGIOutput5 时退 IDXGIOutput1::DuplicateOutput），
 *        只声明 B8G8R8A8_UNORM；每次 AcquireNextFrame(-every) 取一帧，拷到 STAGING、映射后整幅拷到
 *        普通内存再判读。
 *   wgc  Windows.Graphics.Capture：IGraphicsCaptureItemInterop::CreateForMonitor →
 *        Direct3D11CaptureFramePool::CreateFreeThreaded → CreateCaptureSession → StartCapture，
 *        每 -every 毫秒 TryGetNextFrame 一次，取到帧经 IDirect3DDxgiInterfaceAccess 取 ID3D11Texture2D。
 *   gdi  GetDC(NULL) + BitBlt 到 32 位自上而下的 DIB 段，作对照。
 *
 * 另有 -method rec 是录屏：Windows.Graphics.Capture 的会话与 wgc 方式共用（cap_wgc_open、cap_wgc_teardown），
 * 每 -every 毫秒取一帧，缺省按 BT.709 限幅换成 NV12，`-input gpu` 时拷进探针自己的纹理按 RGB32 表面缓冲，
 * 交给 Sink Writer 编成 H.264 写进 MP4；结束之后用 Source Reader 读回解码后的 RGB32 帧，首末两帧与写出时的
 * 帧对照，判读规则见 cap_rec.h。记录与编码在 cap_rec.c，本文件只做参数解析、会话的建立与分发。`-enum` 与
 * `-apprec` 是两条只记录的系统诊断。
 *
 * 判读区域用虚拟桌面坐标（屏幕上看到的位置），帧的 (0,0) 是所选显示器的左上角；区域裁到帧内再判。
 * 场景画面与判读规则见 cap_judge.h 的文件头。本程序不建窗口、不画任何东西，屏上内容由被截的程序决定。
 *
 * -method wb 是画面回读：按 -display 的显示器找到活动路径的目标号（即端口号），经管理级 + Level 2 的
 * Escape 0xE10 让 VOP2 写回通道取一帧，分块读回后按 scene、motion 或 hdr10 判读；判读与区域换算在
 * cap_wb.c。它不走下面的 DXGI 设备与截屏会话，也不建窗口、不画东西。
 *
 * -track <窗口类名> 是另一种用法（只与 -method dda 同用）：按类名找 vkswap 的窗口，用桌面复制截它的
 * 客户区，逐帧找出灰块的横坐标并判有没有往回跳，规则见 cap_track.h 的文件头。格式表给
 * R16G16B16A16_FLOAT 与 B8G8R8A8_UNORM 两项（HDR 桌面下桌面复制按调用方给的格式表交出其中一种，
 * 见 IDXGIOutput5::DuplicateOutput1 的说明），每帧用 CopySubresourceRegion 只把客户区拷进同尺寸的
 * STAGING 纹理再映射。帧的时刻取 LastPresentTime（非 0 时，它是 QueryPerformanceCounter 的值），
 * 否则取 AcquireNextFrame 返回时的 QueryPerformanceCounter。桌面复制截到的是 dwm 为它单独合成的
 * 一帧，看不到 dwm 合成之后的环节（扫描输出、叠加平面）。
 *
 * 输出：
 *   CAPFRAME method=<> n=<> t_ms=<> verdict=<app|black|stale|other> bg=<占比> block=<x>,<y>,<w>,<h>|none black=<占比>
 *     app 帧每 10 帧打一行（第 1、11、21…帧），其余每帧都打。占比是百分数，保留一位小数。
 *   计时行，以 capprobe timing 开头，后接 frames=<> copy_to_staging_and_map_ms=<> copy_out_ms=<> judge_ms=<>
 *     dda 与 wgc 读回各步的累计毫秒（拷到 STAGING 并映射、把映射整幅拷到普通内存、判读与存 PNG），
 *     在 TEST 行之前打印一行；gdi 不打印。
 *   capprobe capture starts, setup took <毫秒> ms / capprobe capture ends after <毫秒> ms
 *     取帧循环开始与结束各一行（dda、wgc、gdi；行首 4 个空格）。结束行在拆会话与释放之前打，
 *     capture-check.ps1 按它出现的时刻判截屏期间场景程序是否还在运行。
 *   TEST cap_<method> PASS|FAIL|SKIP frames=<> app=<> black=<> stale=<> other=<> timeouts=<> lost=<> reason=<…>
 *   RESULT pass=<n> fail=<n> skip=<n> exit=<码>
 *
 * -track 的输出：
 *   capprobe track scale window dpi <> monitor dpi <> x<倍数>: side <-side> -> <帧里> px, speed <-speed> -> <帧里> px/s,
 *        range <> px（-side、-speed 是窗口像素，按 cap_track.h 的 cap_track_scale_geom 换成帧里的像素）
 *   capprobe track window class=<> hwnd=0x<> client (l,t)-(r,b) size <w>x<h> output[<n>] '<设备名>'
 *   capprobe track frame format <格式号> (<格式名>)
 *   CAPTRACK n=<> qpc_us=<> x=<横坐标或 -> verdict=<ok|stall|turn|back|noblock> acc=<AccumulatedFrames>
 *        [prev_x=<> prev_qpc_us=<> [lag_ms=<>]] [reason=<>]
 *     prev_x、prev_qpc_us 是前一个认出帧（stall、turn、back 带），lag_ms 是内容时差（stall、back 带，
 *     定义见 cap_track.h 的文件头）；reason 只在 noblock 时带，放在最后（原因串里有空格）。
 *   capprobe track lag 后接 back=<个数> back_lag_ms=<min>..<max>|- stall=<个数> stall_lag_ms=<min>..<max>|-
 *        interval_avg_ms=<> interval_max_ms=<>（只记录，在 TEST 行之前，收到过帧时才打）
 *   TEST cap_track PASS|FAIL|SKIP frames=<> valid=<> noblock=<> stalls=<> turns=<> backsteps=<>
 *        max_back_px=<> first_back_qpc_us=<时刻或 none> format=<格式名> reason=<…>
 *   RESULT pass=<n> fail=<n> skip=<n> exit=<码>
 *
 * 退出码：0 通过；1 判读失败；2 会话或接口不可用（没有交互桌面、DuplicateOutput 回 E_ACCESSDENIED、
 * Windows.Graphics.Capture 不受支持、帧格式既不是 B8G8R8A8 也不是 R16G16B16A16_FLOAT）；4 用法错误。
 *
 * Windows.Graphics.Capture 的 ABI 头（winrt\windows.graphics.capture.h）在 C 下不能直接包含：它引入的
 * Windows.Foundation.h 与 AsyncInfo.h 要 C++。这里照 d3d11probe 的 DirectComposition 做法，按 vtable 槽位
 * 声明用到的接口的 C 视图，IID 取 windows.graphics.capture.idl 的 uuid。WinRT 接口的槽位：3～5 是
 * IInspectable 的 GetIids、GetRuntimeClassName、GetTrustLevel，6 起按 idl 的声明顺序一个方法一个槽
 * （propget、propput 各占一个）。
 */

#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <dxgi.h>
#include <dxgi1_2.h>
#include <dxgi1_5.h>
#include <d3d11.h>
#include <d3d10.h> /* ID3D10Multithread：GPU 输入的组合要打开多线程保护 */
#include <roapi.h>
#include <winstring.h>
#include <wincodec.h>
#include <inspectable.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <math.h>

#include "cap_judge.h"
#include "cap_track.h"
#include "cap_rec.h"
#include "cap_wb.h"

/* ---- 判读的纯函数（cap_judge.h 与 cap_track.h 的实现） --------------------------------------------- */

const char *
cap_track_reason_name(int reason)
{
   switch (reason) {
   case CAP_TRACK_R_NO_CONTRAST:
      return "no contrast";
   case CAP_TRACK_R_NO_RUN:
      return "no run";
   case CAP_TRACK_R_SEVERAL_RUNS:
      return "several runs";
   case CAP_TRACK_R_WIDTH:
      return "width";
   case CAP_TRACK_R_INVALID:
      return "invalid frame buffer";
   case CAP_TRACK_R_NO_MEMORY:
      return "out of memory";
   case CAP_TRACK_R_EMPTY:
      return "empty frame";
   default:
      return "none";
   }
}

const char *
cap_track_verdict_name(int verdict)
{
   switch (verdict) {
   case CAP_TRACK_V_OK:
      return "ok";
   case CAP_TRACK_V_STALL:
      return "stall";
   case CAP_TRACK_V_TURN:
      return "turn";
   case CAP_TRACK_V_BACK:
      return "back";
   default:
      return "noblock";
   }
}

const char *
cap_verdict_name(int verdict)
{
   switch (verdict) {
   case CAP_VERDICT_APP:
      return "app";
   case CAP_VERDICT_BLACK:
      return "black";
   case CAP_VERDICT_STALE:
      return "stale";
   default:
      return "other";
   }
}

int
cap_frame_updated(uint64_t last_present_time, uint32_t accumulated_frames)
{
   /* 系统只有指针位置或形状变化时把这两个字段都置 0，这一帧的桌面图像与上一帧相同 */
   return last_present_time != 0u && accumulated_frames != 0u;
}

int
cap_judge_frame(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                const cap_expect *e, cap_frame *out)
{
   int64_t cx0, cy0, cx1, cy1;
   uint32_t total;
   uint32_t bg = 0u, blk = 0u, black = 0u;
   int64_t bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
   int have_block = 0;

   if (bgra == NULL || r == NULL || e == NULL || out == NULL || w == 0u || h == 0u ||
       pitch < (uint32_t)w * 4u) {
      return 0;
   }
   memset(out, 0, sizeof(*out));
   out->verdict = CAP_VERDICT_OTHER;
   if (r->w <= 0 || r->h <= 0) {
      out->reason = "judge region is empty";
      return 1;
   }
   cx0 = r->x;
   cy0 = r->y;
   cx1 = (int64_t)r->x + r->w;
   cy1 = (int64_t)r->y + r->h;
   if (cx0 < 0) {
      cx0 = 0;
   }
   if (cy0 < 0) {
      cy0 = 0;
   }
   if (cx1 > (int64_t)w) {
      cx1 = (int64_t)w;
   }
   if (cy1 > (int64_t)h) {
      cy1 = (int64_t)h;
   }
   if (cx1 <= cx0 || cy1 <= cy0) {
      out->reason = "judge region lies outside the frame";
      return 1;
   }
   total = (uint32_t)((cx1 - cx0) * (cy1 - cy0));
   for (int64_t y = cy0; y < cy1; y++) {
      const uint8_t *row = bgra + (size_t)y * (size_t)pitch;
      for (int64_t x = cx0; x < cx1; x++) {
         const uint8_t *p = row + (size_t)x * 4u;
         const int b = p[0];
         const int g = p[1];
         const int rr = p[2];
         if (abs(rr - CAP_BLOCK_R) <= CAP_BLOCK_TOL && abs(g - CAP_BLOCK_G) <= CAP_BLOCK_TOL &&
             abs(b - CAP_BLOCK_B) <= CAP_BLOCK_TOL) {
            if (!have_block) {
               bx0 = x;
               by0 = y;
               bx1 = x;
               by1 = y;
               have_block = 1;
            } else {
               if (x < bx0) {
                  bx0 = x;
               }
               if (y < by0) {
                  by0 = y;
               }
               if (x > bx1) {
                  bx1 = x;
               }
               if (y > by1) {
                  by1 = y;
               }
            }
            blk++;
         } else if (abs(rr - CAP_BG_R) <= CAP_BG_TOL && abs(g - CAP_BG_G) <= CAP_BG_TOL &&
                    abs(b - CAP_BG_B) <= CAP_BG_TOL) {
            bg++;
         }
         if (rr <= CAP_BLACK_MAX && g <= CAP_BLACK_MAX && b <= CAP_BLACK_MAX) {
            black++;
         }
      }
   }
   out->bg_frac = (double)bg / (double)total;
   out->black_frac = (double)black / (double)total;
   if (have_block) {
      out->block_found = 1;
      out->block.x = (int32_t)bx0;
      out->block.y = (int32_t)by0;
      out->block.w = (int32_t)(bx1 - bx0 + 1);
      out->block.h = (int32_t)(by1 - by0 + 1);
   }
   if (out->black_frac >= CAP_BLACK_FRAC) {
      out->verdict = CAP_VERDICT_BLACK;
      return 1;
   }
   if (!e->scene) {
      /* 桌面内容没有固定颜色，只认黑帧 */
      out->verdict = CAP_VERDICT_OTHER;
      return 1;
   }
   if (have_block) {
      const double bbox_area = (double)out->block.w * (double)out->block.h;
      const double denom = (double)total - bbox_area;
      if (blk >= CAP_BLOCK_PIX_MIN && blk <= CAP_BLOCK_PIX_MAX && out->block.w >= CAP_BLOCK_SIDE_MIN &&
          out->block.w <= CAP_BLOCK_SIDE_MAX && out->block.h >= CAP_BLOCK_SIDE_MIN &&
          out->block.h <= CAP_BLOCK_SIDE_MAX && denom > 0.0 && (double)bg / denom >= CAP_APP_BG_FRAC) {
         out->verdict = CAP_VERDICT_APP;
         return 1;
      }
   }
   if (out->bg_frac < CAP_STALE_BG_FRAC) {
      out->verdict = CAP_VERDICT_STALE;
      return 1;
   }
   out->verdict = CAP_VERDICT_OTHER;
   return 1;
}

void
cap_run_init(cap_run *run, uint32_t min_frames, int scene)
{
   memset(run, 0, sizeof(*run));
   run->min_frames = min_frames;
   run->scene = scene;
}

void
cap_run_add(cap_run *run, int verdict)
{
   run->frames++;
   switch (verdict) {
   case CAP_VERDICT_APP:
      run->app++;
      break;
   case CAP_VERDICT_BLACK:
      run->black++;
      break;
   case CAP_VERDICT_STALE:
      run->stale++;
      break;
   default:
      run->other++;
      break;
   }
}

int
cap_run_verdict(const cap_run *run, const char **reason)
{
   *reason = "none";
   if (run->frames < run->min_frames) {
      *reason = "too few frames";
      return 0;
   }
   if (run->black != 0u) {
      *reason = "black frames present";
      return 0;
   }
   if (run->scene) {
      if (run->frames == 0u || (double)run->app / (double)run->frames < CAP_RUN_APP_FRAC) {
         *reason = "app frames below 95%";
         return 0;
      }
   }
   return 1;
}

/* ---- Windows.Graphics.Capture 的 C 视图 ------------------------------------------------------------- */

typedef struct cap_size_i32 {
   INT32 Width, Height;
} cap_size_i32;

/* IID 取 windows.graphics.capture.idl 的 uuid 与 um\Windows.Graphics.Capture.Interop.h */
DEFINE_GUID(CAP_IID_CAPTURE_ITEM_INTEROP, 0x3628e81b, 0x3cac, 0x4c60, 0xb7, 0xf4, 0x23, 0xce, 0x0e, 0x0c, 0x33, 0x56);
DEFINE_GUID(CAP_IID_CAPTURE_ITEM, 0x79c3f95b, 0x31f7, 0x4ec2, 0xa4, 0x64, 0x63, 0x2e, 0xf5, 0xd3, 0x07, 0x60);
DEFINE_GUID(CAP_IID_FRAME_POOL_STATICS2, 0x589b103f, 0x6bbc, 0x5df5, 0xa9, 0x91, 0x02, 0xe2, 0x8b, 0x3b, 0x66, 0xd5);
DEFINE_GUID(CAP_IID_CAPTURE_SESSION2, 0x2c39ae40, 0x7d2e, 0x5044, 0x80, 0x4e, 0x8b, 0x67, 0x99, 0xd4, 0xcf, 0x9e);
DEFINE_GUID(CAP_IID_CAPTURE_SESSION3, 0xf2cdd966, 0x22ae, 0x5ea1, 0x95, 0x96, 0x3a, 0x28, 0x93, 0x44, 0xc3, 0xbe);
/* um\windows.graphics.directx.direct3d11.interop.h 的 IDirect3DDxgiInterfaceAccess，只在 __cplusplus 里声明 */
DEFINE_GUID(CAP_IID_DXGI_INTERFACE_ACCESS, 0xa9b3d012, 0x3df2, 0x4ee3, 0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1);
/* winrt\windows.foundation.h 的 Windows.Foundation.IClosable，只在 __cplusplus 里声明 */
DEFINE_GUID(CAP_IID_CLOSABLE, 0x30d5a829, 0x7fa4, 0x4026, 0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e);

typedef struct cap_item cap_item;
typedef struct cap_frame_iface cap_frame_iface;
typedef struct cap_pool cap_pool;
typedef struct cap_session_iface cap_session_iface;

/* IGraphicsCaptureItemInterop：IUnknown 之后 CreateForWindow（槽 3）、CreateForMonitor（槽 4） */
typedef struct cap_item_interop_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *CreateForWindow)(void *self, HWND window, REFIID riid, void **out);
   HRESULT(STDMETHODCALLTYPE *CreateForMonitor)(void *self, HMONITOR monitor, REFIID riid, void **out);
} cap_item_interop_vtbl;
typedef struct cap_item_interop {
   const cap_item_interop_vtbl *lpVtbl;
} cap_item_interop;

/* IGraphicsCaptureItem：DisplayName（6）、Size（7）、Closed add（8）、Closed remove（9） */
typedef struct cap_item_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(cap_item *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(cap_item *self);
   ULONG(STDMETHODCALLTYPE *Release)(cap_item *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(cap_item *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(cap_item *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(cap_item *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *get_DisplayName)(cap_item *self, HSTRING *value);
   HRESULT(STDMETHODCALLTYPE *get_Size)(cap_item *self, cap_size_i32 *value);
   void *Closed_add;
   void *Closed_remove;
} cap_item_vtbl;
struct cap_item {
   const cap_item_vtbl *lpVtbl;
};

/* IDirect3D11CaptureFrame：Surface（6）、SystemRelativeTime（7）、ContentSize（8） */
typedef struct cap_frame_iface_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(cap_frame_iface *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(cap_frame_iface *self);
   ULONG(STDMETHODCALLTYPE *Release)(cap_frame_iface *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(cap_frame_iface *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(cap_frame_iface *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(cap_frame_iface *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *get_Surface)(cap_frame_iface *self, IInspectable **value);
   void *get_SystemRelativeTime;
   HRESULT(STDMETHODCALLTYPE *get_ContentSize)(cap_frame_iface *self, cap_size_i32 *value);
} cap_frame_iface_vtbl;
struct cap_frame_iface {
   const cap_frame_iface_vtbl *lpVtbl;
};

/* IDirect3D11CaptureFramePool：Recreate（6）、TryGetNextFrame（7）、FrameArrived add / remove（8、9）、
 * CreateCaptureSession（10）、DispatcherQueue（11） */
typedef struct cap_pool_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(cap_pool *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(cap_pool *self);
   ULONG(STDMETHODCALLTYPE *Release)(cap_pool *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(cap_pool *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(cap_pool *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(cap_pool *self, TrustLevel *level);
   void *Recreate;
   HRESULT(STDMETHODCALLTYPE *TryGetNextFrame)(cap_pool *self, cap_frame_iface **result);
   void *FrameArrived_add;
   void *FrameArrived_remove;
   HRESULT(STDMETHODCALLTYPE *CreateCaptureSession)(cap_pool *self, cap_item *item, cap_session_iface **result);
   void *get_DispatcherQueue;
} cap_pool_vtbl;
struct cap_pool {
   const cap_pool_vtbl *lpVtbl;
};

/* IDirect3D11CaptureFramePoolStatics2：CreateFreeThreaded（6） */
typedef struct cap_pool_statics2_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(void *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(void *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(void *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *CreateFreeThreaded)(void *self, IInspectable *device, INT32 pixel_format,
                                                  INT32 buffers, cap_size_i32 size, cap_pool **result);
} cap_pool_statics2_vtbl;
typedef struct cap_pool_statics2 {
   const cap_pool_statics2_vtbl *lpVtbl;
} cap_pool_statics2;

/* IGraphicsCaptureSession：StartCapture（6） */
typedef struct cap_session_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(cap_session_iface *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(cap_session_iface *self);
   ULONG(STDMETHODCALLTYPE *Release)(cap_session_iface *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(cap_session_iface *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(cap_session_iface *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(cap_session_iface *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *StartCapture)(cap_session_iface *self);
} cap_session_vtbl;
struct cap_session_iface {
   const cap_session_vtbl *lpVtbl;
};

/* IGraphicsCaptureSession2：IsCursorCaptureEnabled get（6）、put（7） */
typedef struct cap_session2_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(void *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(void *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(void *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *get_IsCursorCaptureEnabled)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *put_IsCursorCaptureEnabled)(void *self, unsigned char value);
} cap_session2_vtbl;
typedef struct cap_session2 {
   const cap_session2_vtbl *lpVtbl;
} cap_session2;

/* IGraphicsCaptureSession3：IsBorderRequired get（6）、put（7） */
typedef struct cap_session3_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(void *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(void *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(void *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *get_IsBorderRequired)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *put_IsBorderRequired)(void *self, unsigned char value);
} cap_session3_vtbl;
typedef struct cap_session3 {
   const cap_session3_vtbl *lpVtbl;
} cap_session3;

/* IClosable：Close（6） */
typedef struct cap_closable_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(void *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(void *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(void *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *Close)(void *self);
} cap_closable_vtbl;
typedef struct cap_closable {
   const cap_closable_vtbl *lpVtbl;
} cap_closable;

/* IDirect3DDxgiInterfaceAccess：GetInterface（6） */
typedef struct cap_dxgi_access_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetInterface)(void *self, REFIID riid, void **out);
} cap_dxgi_access_vtbl;
typedef struct cap_dxgi_access {
   const cap_dxgi_access_vtbl *lpVtbl;
} cap_dxgi_access;

/* Windows.Graphics.DirectX.DirectXPixelFormat 的 B8G8R8A8UIntNormalized，与 DXGI_FORMAT_B8G8R8A8_UNORM 同值 */
#define CAP_WGC_B8G8R8A8 87

/* ---- 显示器、适配器与设备 ---------------------------------------------------------------------------- */

#define CAP_MAX_MONITORS 8
#define CAP_MAX_OUTPUTS 8

typedef struct cap_monitor {
   RECT rc;
   HMONITOR hmon;
   int primary;
   char dev[64]; /* GDI 设备名（\\.\DISPLAYn），-method wb 用它找活动路径与目标号 */
} cap_monitor;

typedef struct cap_monitor_list {
   cap_monitor m[CAP_MAX_MONITORS];
   unsigned n;
} cap_monitor_list;

static BOOL CALLBACK
cap_monitor_cb(HMONITOR mon, HDC dc, LPRECT rc, LPARAM lp)
{
   cap_monitor_list *list = (cap_monitor_list *)(uintptr_t)lp;
   MONITORINFOEXA mix;
   (void)dc;
   (void)rc;
   if (list->n >= CAP_MAX_MONITORS) {
      return FALSE;
   }
   memset(&mix, 0, sizeof(mix));
   mix.cbSize = sizeof(mix);
   if (!GetMonitorInfoA(mon, (LPMONITORINFO)&mix)) {
      return TRUE;
   }
   list->m[list->n].rc = mix.rcMonitor;
   list->m[list->n].hmon = mon;
   list->m[list->n].primary = (mix.dwFlags & MONITORINFOF_PRIMARY) != 0;
   list->m[list->n].dev[0] = '\0';
   strncpy(list->m[list->n].dev, mix.szDevice, sizeof(list->m[list->n].dev) - 1u);
   list->n++;
   return TRUE;
}

/* per-monitor DPI 感知。返回 2 = V2、1 = 系统级退回、0 = 失败（原因写 gle） */
static int
cap_dpi_aware(DWORD *gle)
{
   typedef BOOL(WINAPI * PFN_SETPROCESSDPIAWARENESS)(void);
   typedef BOOL(WINAPI * PFN_SETCONTEXT)(HANDLE);
   HMODULE u;
   PFN_SETCONTEXT f;

   *gle = 0;
   u = GetModuleHandleA("user32.dll");
   f = u ? (PFN_SETCONTEXT)(void *)(uintptr_t)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
   if (f != NULL && f((HANDLE)(intptr_t)-4)) { /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
      return 2;
   }
   {
      PFN_SETPROCESSDPIAWARENESS g =
         u ? (PFN_SETPROCESSDPIAWARENESS)(void *)(uintptr_t)GetProcAddress(u, "SetProcessDPIAware") : NULL;
      if (g != NULL && g()) {
         return 1;
      }
   }
   *gle = GetLastError();
   return 0;
}

static void
cap_wdesc_to_utf8(const WCHAR *in, char *out, size_t outsz)
{
   if (outsz == 0u) {
      return;
   }
   out[0] = '\0';
   if (in != NULL) {
      WideCharToMultiByte(CP_UTF8, 0, in, -1, out, (int)outsz, NULL, NULL);
   }
}

/* 拥有目标显示器的输出与它的适配器 */
typedef struct cap_pick {
   IDXGIAdapter1 *ad;
   IDXGIOutput *out;
   DXGI_OUTPUT_DESC od;
   UINT out_index;     /* 所选输出在适配器里的序号 */
   char out_name[64];  /* 所选输出的设备名（UTF-8） */
} cap_pick;

static int
cap_rect_equal(const RECT *a, const RECT *b)
{
   return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}

/* 枚举适配器与输出，选拥有目标显示器的输出。给了 luid 时只在该适配器里找。
 * 打印每个适配器与输出。返回 1 找到、0 没找到（原因已打印）。 */
static int
cap_pick_output(cap_pick *pick, const cap_monitor *mon, int have_luid, LUID luid)
{
   IDXGIFactory1 *fac = NULL;
   HRESULT hr;
   int found = 0;

   memset(pick, 0, sizeof(*pick));
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fac);
   if (FAILED(hr) || fac == NULL) {
      printf("    capprobe CreateDXGIFactory1 failed hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   for (UINT a = 0; a < CAP_MAX_OUTPUTS && !found; a++) {
      IDXGIAdapter1 *ad = NULL;
      DXGI_ADAPTER_DESC1 desc;
      char name[128];

      if (fac->lpVtbl->EnumAdapters1(fac, a, &ad) == DXGI_ERROR_NOT_FOUND || ad == NULL) {
         break;
      }
      memset(&desc, 0, sizeof(desc));
      ad->lpVtbl->GetDesc1(ad, &desc);
      cap_wdesc_to_utf8(desc.Description, name, sizeof(name));
      printf("    capprobe adapter[%u] \"%s\" luid=0x%08lx:0x%08lx vendor=0x%08lx\n", a, name,
             (unsigned long)desc.AdapterLuid.HighPart, (unsigned long)desc.AdapterLuid.LowPart,
             (unsigned long)desc.VendorId);
      if (have_luid && (desc.AdapterLuid.HighPart != luid.HighPart || desc.AdapterLuid.LowPart != luid.LowPart)) {
         ad->lpVtbl->Release(ad);
         continue;
      }
      for (UINT o = 0; o < CAP_MAX_OUTPUTS; o++) {
         IDXGIOutput *out = NULL;
         DXGI_OUTPUT_DESC od;
         char oname[64];

         if (ad->lpVtbl->EnumOutputs(ad, o, &out) == DXGI_ERROR_NOT_FOUND || out == NULL) {
            break;
         }
         memset(&od, 0, sizeof(od));
         out->lpVtbl->GetDesc(out, &od);
         cap_wdesc_to_utf8(od.DeviceName, oname, sizeof(oname));
         printf("    capprobe output[%u] \"%s\" %ldx%ld at (%ld,%ld) attached=%d\n", o, oname,
                (long)(od.DesktopCoordinates.right - od.DesktopCoordinates.left),
                (long)(od.DesktopCoordinates.bottom - od.DesktopCoordinates.top),
                (long)od.DesktopCoordinates.left, (long)od.DesktopCoordinates.top, od.AttachedToDesktop ? 1 : 0);
         if (!found && (od.Monitor == mon->hmon || cap_rect_equal(&od.DesktopCoordinates, &mon->rc))) {
            pick->ad = ad;
            pick->out = out;
            pick->od = od;
            pick->out_index = o;
            snprintf(pick->out_name, sizeof(pick->out_name), "%s", oname);
            found = 1;
            continue; /* 保留这个输出与适配器的引用 */
         }
         out->lpVtbl->Release(out);
      }
      if (!found) {
         ad->lpVtbl->Release(ad);
      }
   }
   fac->lpVtbl->Release(fac);
   if (!found) {
      printf("    capprobe no output matches the selected monitor (%ld,%ld)-(%ld,%ld)%s\n", (long)mon->rc.left,
             (long)mon->rc.top, (long)mon->rc.right, (long)mon->rc.bottom,
             have_luid ? ", with -luid the adapter has no such output" : "");
   }
   return found;
}

/* 在选中的适配器上建带 BGRA 支持的设备。逐级试 11_1、11_0、10_1、10_0，打它们各自的返回码 */
static HRESULT
cap_create_device_flags(IDXGIAdapter1 *ad, UINT extra_flags, ID3D11Device **dev, ID3D11DeviceContext **ctx,
                        D3D_FEATURE_LEVEL *got)
{
   static const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                            D3D_FEATURE_LEVEL_10_0 };
   HRESULT hr = E_FAIL;

   for (unsigned i = 0; i < sizeof(fls) / sizeof(fls[0]); i++) {
      *dev = NULL;
      *ctx = NULL;
      *got = 0;
      hr = D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL,
                             D3D11_CREATE_DEVICE_BGRA_SUPPORT | extra_flags, &fls[i], 1, D3D11_SDK_VERSION, dev, got,
                             ctx);
      if (extra_flags != 0u) {
         printf("    capprobe D3D11CreateDevice video fl=%d.%d hr=0x%08lx\n", (int)(fls[i] >> 12) & 0xf,
                (int)(fls[i] >> 8) & 0xf, (unsigned long)hr);
      } else {
         printf("    capprobe D3D11CreateDevice fl=%d.%d hr=0x%08lx\n", (int)(fls[i] >> 12) & 0xf,
                (int)(fls[i] >> 8) & 0xf, (unsigned long)hr);
      }
      if (SUCCEEDED(hr)) {
         return hr;
      }
   }
   return hr;
}

static HRESULT
cap_create_device(IDXGIAdapter1 *ad, ID3D11Device **dev, ID3D11DeviceContext **ctx, D3D_FEATURE_LEVEL *got)
{
   return cap_create_device_flags(ad, 0u, dev, ctx, got);
}

/* sw-gpu 的截屏设备：带视频支持建在显示器所在适配器上，供 WGC 帧池与 Sink Writer 的 D3D11 设备管理器
 * 共用；另打开 D3D11 的多线程保护（WGC 与编码器可能不在同一线程上用它）。*fail_call 写出失败停在哪一个
 * 调用，调用方据此按 SKIP 处理并写出原因。 */
static HRESULT
cap_create_video_device(IDXGIAdapter1 *ad, ID3D11Device **dev, ID3D11DeviceContext **ctx, D3D_FEATURE_LEVEL *got,
                        const char **fail_call)
{
   ID3D10Multithread *mt = NULL;
   HRESULT hr = cap_create_device_flags(ad, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, dev, ctx, got);

   *fail_call = "D3D11CreateDevice";
   if (FAILED(hr) || *dev == NULL) {
      return hr;
   }
   hr = (*dev)->lpVtbl->QueryInterface(*dev, &IID_ID3D10Multithread, (void **)&mt);
   if (SUCCEEDED(hr) && mt != NULL) {
      /* 返回值是打开之前的设置，不是成功与否；打开之后设备可用即可 */
      const BOOL prev = mt->lpVtbl->SetMultithreadProtected(mt, TRUE);

      printf("    capprobe multithread protected prev=%d\n", prev ? 1 : 0);
      mt->lpVtbl->Release(mt);
      return S_OK;
   }
   *fail_call = "ID3D11Device::QueryInterface(ID3D10Multithread)";
   printf("    capprobe %s failed hr=0x%08lx\n", *fail_call, (unsigned long)hr);
   return hr;
}

/* ---- 判读一次运行的上下文与逐帧处理 ---------------------------------------------------------------- */

typedef struct cap_ctx {
   const char *method;
   cap_run run;
   cap_expect expect;
   cap_region screen_region; /* 虚拟桌面坐标 */
   LONG mon_x, mon_y;
   uint32_t mon_w, mon_h;
   uint32_t frame_no;       /* 已判读帧的序号 */
   uint32_t dumped;         /* 已存 PNG 的 verdict 位掩码 */
   const char *dump_prefix;
   LARGE_INTEGER qpf;
   LARGE_INTEGER t0;
   char skip_reason[160];
   /* dda 与 wgc 的读回缓冲：帧先整幅拷出映射，再在这份普通内存上判读（原因见 cap_readback_frame） */
   uint8_t *copy;
   size_t copy_size;
   /* 各步的累计耗时（毫秒）：拷到 STAGING 并映射、拷出映射、判读（含存 PNG）。只统计 dda 与 wgc */
   double map_ms, copy_ms, judge_ms;
} cap_ctx;

static double
cap_ms_since(const cap_ctx *c, LARGE_INTEGER now)
{
   return (double)(now.QuadPart - c->t0.QuadPart) * 1000.0 / (double)c->qpf.QuadPart;
}

static double
cap_now_ms(const cap_ctx *c)
{
   LARGE_INTEGER now;
   QueryPerformanceCounter(&now);
   return cap_ms_since(c, now);
}

/* 截取时限与逐帧行的 t_ms 从取第一帧之前起算。建设备与建截屏会话的耗时不算在 -seconds 里：
 * 这段耗时随机器变化很大（开发板实测建设备加建桌面复制会话超过 1 秒），算进去时 -seconds 1 的
 * 截取在取第一帧之前就已经到期，结果是 0 帧、0 次超时。 */
static void
cap_clock_start(cap_ctx *c)
{
   LARGE_INTEGER now;

   QueryPerformanceCounter(&now);
   printf("    capprobe capture starts, setup took %.0f ms\n", cap_ms_since(c, now));
   c->t0 = now;
}

/* 取帧循环结束的一行（dda、wgc、gdi 在拆会话与释放之前打）。capture-check.ps1 按这一行出现的时刻判
 * "截屏期间场景是否已退出"：之后拆会话、释放设备与汇总都不取帧，场景程序在这期间按自己的时长退出不算
 * （开发板实测 mpo 场景的 wgc：36 帧全是 app，capprobe 退出时场景刚好退出，判了 FAIL）。
 * stdout 不缓冲（main 里的 setvbuf），这一行一写出就在输出文件里。 */
static void
cap_clock_end(const cap_ctx *c)
{
   printf("    capprobe capture ends after %.0f ms\n", cap_now_ms(c));
}

/* 存一张 PNG（WIC 编码）。pixels 是 BGRA、pitch 是行距。失败只打印一行，不判失败。
 * -method wb 的 -dump 也用这一份（原型在 cap_wb.h）。 */
void
cap_write_png(const char *path, const uint8_t *pixels, uint32_t pitch, uint32_t w, uint32_t h)
{
   static const GUID clsid_wic_factory = { 0xcacaf262u, 0x9370u, 0x4615u,
                                           { 0xa1u, 0x3bu, 0x9fu, 0x55u, 0x39u, 0xdau, 0x4cu, 0x0au } };
   static const GUID iid_wic_factory = { 0xec5ec8a9u, 0xc395u, 0x4314u,
                                         { 0x9cu, 0x77u, 0x54u, 0xd7u, 0xa9u, 0x35u, 0xffu, 0x70u } };
   static const GUID fmt_png = { 0x1b7cfaf4u, 0x713fu, 0x473cu,
                                 { 0xbbu, 0xcdu, 0x61u, 0x37u, 0x42u, 0x5fu, 0xaeu, 0xafu } };
   static const GUID fmt_bgra = { 0x6fddc324u, 0x4e03u, 0x4bfeu,
                                  { 0xb1u, 0x85u, 0x3du, 0x77u, 0x76u, 0x8du, 0xc9u, 0x08u } };
   IWICImagingFactory *fac = NULL;
   IWICStream *stream = NULL;
   IWICBitmapEncoder *enc = NULL;
   IWICBitmapFrameEncode *frame = NULL;
   WICPixelFormatGUID pf = fmt_bgra;
   WCHAR wpath[MAX_PATH];
   HRESULT hr;

   if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, (int)(sizeof(wpath) / sizeof(wpath[0]))) <= 0) {
      printf("    capprobe dump %s failed (path is not convertible, gle=%lu)\n", path, (unsigned long)GetLastError());
      return;
   }
   hr = CoCreateInstance(&clsid_wic_factory, NULL, CLSCTX_INPROC_SERVER, &iid_wic_factory, (void **)&fac);
   if (SUCCEEDED(hr) && fac != NULL) {
      hr = fac->lpVtbl->CreateStream(fac, &stream);
   }
   if (SUCCEEDED(hr) && stream != NULL) {
      hr = stream->lpVtbl->InitializeFromFilename(stream, wpath, GENERIC_WRITE);
   }
   if (SUCCEEDED(hr) && fac != NULL) {
      hr = fac->lpVtbl->CreateEncoder(fac, &fmt_png, NULL, &enc);
   }
   if (SUCCEEDED(hr) && enc != NULL) {
      hr = enc->lpVtbl->Initialize(enc, (IStream *)(void *)stream, WICBitmapEncoderNoCache);
   }
   if (SUCCEEDED(hr) && enc != NULL) {
      hr = enc->lpVtbl->CreateNewFrame(enc, &frame, NULL);
   }
   if (SUCCEEDED(hr) && frame != NULL) {
      hr = frame->lpVtbl->Initialize(frame, NULL);
   }
   if (SUCCEEDED(hr) && frame != NULL) {
      hr = frame->lpVtbl->SetSize(frame, w, h);
   }
   if (SUCCEEDED(hr) && frame != NULL) {
      hr = frame->lpVtbl->SetPixelFormat(frame, &pf);
   }
   if (SUCCEEDED(hr) && frame != NULL) {
      hr = frame->lpVtbl->WritePixels(frame, h, pitch, pitch * h, (BYTE *)(uintptr_t)pixels);
   }
   if (SUCCEEDED(hr) && frame != NULL) {
      hr = frame->lpVtbl->Commit(frame);
   }
   if (SUCCEEDED(hr) && enc != NULL) {
      hr = enc->lpVtbl->Commit(enc);
   }
   if (frame != NULL) {
      frame->lpVtbl->Release(frame);
   }
   if (enc != NULL) {
      enc->lpVtbl->Release(enc);
   }
   if (stream != NULL) {
      stream->lpVtbl->Release(stream);
   }
   if (fac != NULL) {
      fac->lpVtbl->Release(fac);
   }
   if (SUCCEEDED(hr)) {
      printf("    capprobe dump %s\n", path);
   } else {
      printf("    capprobe dump %s failed hr=0x%08lx\n", path, (unsigned long)hr);
   }
}

/* 每种结论的第一帧存成 <前缀>-<结论>.png */
static void
cap_dump_png(cap_ctx *c, int verdict, const uint8_t *pixels, uint32_t pitch, uint32_t w, uint32_t h)
{
   char path[MAX_PATH];

   if (c->dumped & (1u << verdict)) {
      return;
   }
   c->dumped |= 1u << verdict;
   snprintf(path, sizeof(path), "%s-%s.png", c->dump_prefix, cap_verdict_name(verdict));
   cap_write_png(path, pixels, pitch, w, h);
}

/* 判读并记录一帧。帧尺寸 w x h，pixels 是 BGRA、pitch 是行距 */
static void
cap_handle_frame(cap_ctx *c, const uint8_t *pixels, uint32_t pitch, uint32_t w, uint32_t h)
{
   cap_frame f;
   cap_region r = c->screen_region;

   /* 区域从虚拟桌面坐标换成帧内坐标：帧的 (0,0) 是所选显示器的左上角 */
   r.x -= (int32_t)c->mon_x;
   r.y -= (int32_t)c->mon_y;
   if (!cap_judge_frame(pixels, pitch, w, h, &r, &c->expect, &f)) {
      printf("CAPFRAME method=%s n=%u verdict=other reason=invalid frame buffer w=%u h=%u pitch=%u\n", c->method,
             c->frame_no + 1u, w, h, pitch);
      return;
   }
   c->frame_no++;
   cap_run_add(&c->run, f.verdict);
   /* app 帧每 10 帧打一行，其余每帧都打 */
   if (f.verdict != CAP_VERDICT_APP || (c->frame_no % 10u) == 1u) {
      char block[64];
      if (f.block_found) {
         snprintf(block, sizeof(block), "%ld,%ld,%ld,%ld", (long)f.block.x, (long)f.block.y, (long)f.block.w,
                  (long)f.block.h);
      } else {
         snprintf(block, sizeof(block), "none");
      }
      printf("CAPFRAME method=%s n=%u t_ms=%.0f verdict=%s bg=%.1f block=%s black=%.1f%s%s\n", c->method, c->frame_no,
             cap_now_ms(c), cap_verdict_name(f.verdict), f.bg_frac * 100.0, block, f.black_frac * 100.0,
             f.reason ? " reason=" : "", f.reason ? f.reason : "");
   }
   if (c->dump_prefix != NULL) {
      cap_dump_png(c, f.verdict, pixels, pitch, w, h);
   }
}

/* 读回一帧：把 tex 拷进同尺寸的 STAGING 再 Map。返回 Map 的指针（调用方 Unmap），失败 NULL */
typedef struct cap_staging {
   ID3D11Texture2D *tex;
   uint32_t w, h;
   DXGI_FORMAT fmt;
} cap_staging;

/* 按尺寸与格式取一块 STAGING 纹理，尺寸或格式变了就重建 */
static HRESULT
cap_staging_get_shape(cap_staging *st, ID3D11Device *dev, DXGI_FORMAT fmt, uint32_t w, uint32_t h)
{
   D3D11_TEXTURE2D_DESC d;

   if (st->tex != NULL && st->w == w && st->h == h && st->fmt == fmt) {
      return S_OK;
   }
   if (st->tex != NULL) {
      st->tex->lpVtbl->Release(st->tex);
      st->tex = NULL;
   }
   memset(&d, 0, sizeof(d));
   d.Width = w;
   d.Height = h;
   d.MipLevels = 1;
   d.ArraySize = 1;
   d.Format = fmt;
   d.SampleDesc.Count = 1;
   d.Usage = D3D11_USAGE_STAGING;
   d.BindFlags = 0;
   d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   if (FAILED(dev->lpVtbl->CreateTexture2D(dev, &d, NULL, &st->tex))) {
      st->tex = NULL;
      return E_FAIL;
   }
   st->w = w;
   st->h = h;
   st->fmt = fmt;
   return S_OK;
}

static HRESULT
cap_staging_get(cap_staging *st, ID3D11Device *dev, const D3D11_TEXTURE2D_DESC *src)
{
   return cap_staging_get_shape(st, dev, src->Format, src->Width, src->Height);
}

/* 一帧纹理：读回、判读。格式不是 B8G8R8A8 时记 skipped 并返回 0（调用方按 SKIP 处理）。
 * 判读不直接读 Map 返回的内存：这块内存可能是不经 CPU 缓存的映射，判读循环每个像素读三个字节，
 * 逐字节读这种内存很慢。开发板实测整幅 1920x1080 判读时 dda 每帧约 0.75 秒，同样整幅判读的 gdi
 * （像素在普通内存里）每帧约 0.16 秒。所以先按行整块拷到普通内存，再判读与存 PNG。
 * 各步的累计耗时由 cap_print_timing 打印，供开发板核对耗时落在哪一步。 */
static int
cap_readback_frame(cap_ctx *c, ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, cap_staging *st)
{
   D3D11_TEXTURE2D_DESC desc;
   D3D11_MAPPED_SUBRESOURCE mp;
   const double t_begin = cap_now_ms(c);
   double t_map, t_copy;
   size_t need;
   uint32_t row;

   tex->lpVtbl->GetDesc(tex, &desc);
   if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) {
      c->run.skipped++;
      snprintf(c->skip_reason, sizeof(c->skip_reason),
               "frame format is %u, not B8G8R8A8_UNORM (HDR desktop or a converted surface)", (unsigned)desc.Format);
      return 0;
   }
   if (FAILED(cap_staging_get(st, dev, &desc))) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "CreateTexture2D for the staging copy failed");
      return 0;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)st->tex, (ID3D11Resource *)tex);
   memset(&mp, 0, sizeof(mp));
   if (FAILED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)st->tex, 0, D3D11_MAP_READ, 0, &mp)) || mp.pData == NULL) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "Map(staging, READ) failed");
      return 0;
   }
   t_map = cap_now_ms(c);
   row = desc.Width * 4u;
   need = (size_t)row * (size_t)desc.Height;
   if (mp.RowPitch < row) {
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st->tex, 0);
      snprintf(c->skip_reason, sizeof(c->skip_reason), "Map(staging) row pitch %u is below width x 4 = %u",
               (unsigned)mp.RowPitch, (unsigned)row);
      return 0;
   }
   if (c->copy_size < need) {
      uint8_t *grown = (uint8_t *)realloc(c->copy, need);
      if (grown == NULL) {
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st->tex, 0);
         snprintf(c->skip_reason, sizeof(c->skip_reason), "out of memory for the %ux%u frame copy",
                  (unsigned)desc.Width, (unsigned)desc.Height);
         return 0;
      }
      c->copy = grown;
      c->copy_size = need;
   }
   for (uint32_t y = 0; y < desc.Height; y++) {
      memcpy(c->copy + (size_t)y * row, (const uint8_t *)mp.pData + (size_t)y * mp.RowPitch, row);
   }
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st->tex, 0);
   t_copy = cap_now_ms(c);
   cap_handle_frame(c, c->copy, row, desc.Width, desc.Height);
   c->map_ms += t_map - t_begin;
   c->copy_ms += t_copy - t_map;
   c->judge_ms += cap_now_ms(c) - t_copy;
   return 1;
}

/* 读回各步的累计耗时，一次运行打印一行（dda 与 wgc；gdi 不经这条读回路径，不打印）。
 * 计时从 cap_clock_start 起算，在它之前不调用。 */
static void
cap_print_timing(const cap_ctx *c)
{
   if (c->frame_no == 0u || (c->map_ms == 0.0 && c->copy_ms == 0.0 && c->judge_ms == 0.0)) {
      return;
   }
   printf("    capprobe timing frames=%u copy_to_staging_and_map_ms=%.0f copy_out_ms=%.0f judge_ms=%.0f "
          "(totals over the run)\n",
          c->frame_no, c->map_ms, c->copy_ms, c->judge_ms);
}

/* ---- dda：桌面复制 --------------------------------------------------------------------------------- */

/* 建一次桌面复制。返回 HRESULT，成功时 *dupl 有效。
 * fmts 是 DuplicateOutput1 的格式表：DXGI 按它交出当前的扫描输出格式（表里没有时挑一项转换）。 */
static HRESULT
cap_dda_create(ID3D11Device *dev, IDXGIOutput *out, const DXGI_FORMAT *fmts, UINT nfmt,
               IDXGIOutputDuplication **dupl, const char **path)
{
   IDXGIOutput5 *o5 = NULL;
   IDXGIOutput1 *o1 = NULL;
   HRESULT hr;

   *dupl = NULL;
   *path = "IDXGIOutput5::DuplicateOutput1";
   if (SUCCEEDED(out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput5, (void **)&o5)) && o5 != NULL) {
      hr = o5->lpVtbl->DuplicateOutput1(o5, (IUnknown *)dev, 0, nfmt, fmts, dupl);
      o5->lpVtbl->Release(o5);
      return hr;
   }
   *path = "IDXGIOutput1::DuplicateOutput";
   hr = out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput1, (void **)&o1);
   if (FAILED(hr) || o1 == NULL) {
      return E_NOINTERFACE;
   }
   hr = o1->lpVtbl->DuplicateOutput(o1, (IUnknown *)dev, dupl);
   o1->lpVtbl->Release(o1);
   return hr;
}

/* 桌面复制的会话建不起来时的原因串（SKIP 行用） */
static const char *
cap_dda_reason(HRESULT hr)
{
   if (hr == E_ACCESSDENIED) {
      return "access denied: session 1 (interactive desktop) is required";
   }
   if (hr == DXGI_ERROR_SESSION_DISCONNECTED) {
      return "the desktop session is disconnected";
   }
   if (hr == DXGI_ERROR_UNSUPPORTED) {
      return "this desktop mode is not supported by desktop duplication";
   }
   if (hr == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE) {
      return "too many desktop duplication applications are running";
   }
   return "desktop duplication is not available";
}

/* 桌面复制失效（AcquireNextFrame 回 DXGI_ERROR_ACCESS_LOST）之后的重建，照微软桌面复制样例
 * （ext-src/ms-samples-dda-main/dda-DesktopDuplication.cpp 的
 * CreateDuplicationExpectedErrors 与 DYNAMIC_WAIT）：模式切换、HDR 开关、桌面切换与全屏程序进出的过程中，DuplicateOutput 回 E_ACCESSDENIED、
 * DXGI_ERROR_UNSUPPORTED 或 DXGI_ERROR_SESSION_DISCONNECTED 是切换中的预期结果，隔 250 ms 再试，最多 20 次。 */
#define CAP_DDA_RETRY_MS 250u
#define CAP_DDA_RETRIES 20u
/* 一次运行里桌面复制失效的次数上限：打开 HDR 可能连着几次模式切换，超过这个次数说明桌面一直在变，停止判读。 */
#define CAP_DDA_MAX_LOSSES 8
/* 本次运行允许的重建次数（-maxlost，0..CAP_DDA_MAX_LOSSES，缺省即上限）。开发板实测：Pixio 4K、HDR 打开时每建一次
 * 桌面复制 dwm 就拆掉并重建自己的设备，两个显示源各关一次可见性约 0.5～0.7 秒，再建复制又是一轮；重建 8 次就是
 * 9 轮、每轮约 0.77 秒，屏上反复黑屏。只读诊断用 -maxlost 0：第一次失效即停，最多一轮。 */
static unsigned g_dda_max_losses = CAP_DDA_MAX_LOSSES;

/* 第 recreated 次失效（从 1 起）之后要不要停：超过允许的重建次数即停。max_losses 为 0 时第一次失效就停。 */
static int
cap_dda_loss_stops(unsigned recreated, unsigned max_losses)
{
   return recreated > max_losses;
}

static int
cap_dda_expected(HRESULT hr)
{
   return hr == E_ACCESSDENIED || hr == DXGI_ERROR_UNSUPPORTED || hr == DXGI_ERROR_SESSION_DISCONNECTED;
}

/* 用新的 DXGI 工厂，在设备所在的适配器（按 LUID）上按设备名找输出：旧工厂枚举出的输出在模式切换之后不一定还对应
 * 当前的桌面图像，样例每次重试都重建整条 DXGI 链。找到时返回新的输出（调用方释放），找不到时返回 NULL。 */
static IDXGIOutput *
cap_dda_find_output(ID3D11Device *dev, const WCHAR *name)
{
   IDXGIDevice *dd = NULL;
   IDXGIAdapter *old = NULL;
   IDXGIFactory1 *fac = NULL;
   IDXGIOutput *found = NULL;
   DXGI_ADAPTER_DESC want;

   memset(&want, 0, sizeof(want));
   if (FAILED(dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dd)) || dd == NULL) {
      return NULL;
   }
   if (SUCCEEDED(dd->lpVtbl->GetAdapter(dd, &old)) && old != NULL) {
      old->lpVtbl->GetDesc(old, &want);
      old->lpVtbl->Release(old);
   }
   dd->lpVtbl->Release(dd);
   if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fac)) || fac == NULL) {
      return NULL;
   }
   for (UINT a = 0; a < CAP_MAX_OUTPUTS && found == NULL; a++) {
      IDXGIAdapter1 *ad = NULL;
      DXGI_ADAPTER_DESC1 desc;

      if (fac->lpVtbl->EnumAdapters1(fac, a, &ad) == DXGI_ERROR_NOT_FOUND || ad == NULL) {
         break;
      }
      memset(&desc, 0, sizeof(desc));
      ad->lpVtbl->GetDesc1(ad, &desc);
      if (desc.AdapterLuid.HighPart == want.AdapterLuid.HighPart && desc.AdapterLuid.LowPart == want.AdapterLuid.LowPart) {
         for (UINT o = 0; o < CAP_MAX_OUTPUTS && found == NULL; o++) {
            IDXGIOutput *out = NULL;
            DXGI_OUTPUT_DESC od;

            if (ad->lpVtbl->EnumOutputs(ad, o, &out) == DXGI_ERROR_NOT_FOUND || out == NULL) {
               break;
            }
            memset(&od, 0, sizeof(od));
            out->lpVtbl->GetDesc(out, &od);
            if (wcscmp(od.DeviceName, name) == 0) {
               found = out;
            } else {
               out->lpVtbl->Release(out);
            }
         }
      }
      ad->lpVtbl->Release(ad);
   }
   fac->lpVtbl->Release(fac);
   return found;
}

/* 失效之后重建桌面复制：每次先等 250 ms，再按原输出的设备名重新找输出、调 DuplicateOutput1；回预期错误时再试，
 * 别的返回码或 20 次用完时停止。*out 是调用方持有的一个引用，找到新输出时换成新输出并释放旧的。每次尝试打一行
 * 返回码。返回最后一次的 HRESULT，成功时 *dupl 有效。 */
static HRESULT
cap_dda_recreate(ID3D11Device *dev, IDXGIOutput **out, const DXGI_FORMAT *fmts, UINT nfmt,
                 IDXGIOutputDuplication **dupl, const char **path)
{
   DXGI_OUTPUT_DESC od;
   HRESULT hr = E_FAIL;

   memset(&od, 0, sizeof(od));
   (*out)->lpVtbl->GetDesc(*out, &od);
   for (unsigned i = 1u; i <= CAP_DDA_RETRIES; i++) {
      IDXGIOutput *fresh;

      Sleep(CAP_DDA_RETRY_MS);
      fresh = cap_dda_find_output(dev, od.DeviceName);
      if (fresh != NULL) {
         (*out)->lpVtbl->Release(*out);
         *out = fresh;
      }
      hr = cap_dda_create(dev, *out, fmts, nfmt, dupl, path);
      printf("    capprobe dda recreate after ACCESS_LOST try %u/%u hr=0x%08lx%s\n", i, CAP_DDA_RETRIES,
             (unsigned long)hr, fresh != NULL ? "" : " (output not found again, the old one is used)");
      if (SUCCEEDED(hr) && *dupl != NULL) {
         return hr;
      }
      if (!cap_dda_expected(hr)) {
         return hr;
      }
   }
   return hr;
}

/* 跑 dda。返回 0 正常结束、1 判读失败、2 会话或接口不可用、或帧不可判读 */
static int
cap_run_dda(cap_ctx *c, ID3D11Device *dev, ID3D11DeviceContext *ctx, IDXGIOutput *out, uint32_t every_ms,
            uint32_t seconds)
{
   IDXGIOutputDuplication *dupl = NULL;
   cap_staging st;
   const char *path = "";
   const char *why = "";
   const DXGI_FORMAT fmts[1] = { DXGI_FORMAT_B8G8R8A8_UNORM };
   HRESULT hr;
   unsigned recreated = 0;
   int status = 0;
   double deadline = (double)seconds * 1000.0;

   memset(&st, 0, sizeof(st));
   /* 重建时可能换成新找到的输出：本函数另持一个引用，结束时释放，调用方的那一个不动 */
   out->lpVtbl->AddRef(out);
   hr = cap_dda_create(dev, out, fmts, 1, &dupl, &path);
   printf("    capprobe dda session via %s hr=0x%08lx\n", path, (unsigned long)hr);
   if (FAILED(hr) || dupl == NULL) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "%s (hr=0x%08lx, %s)", cap_dda_reason(hr),
               (unsigned long)hr, path);
      out->lpVtbl->Release(out);
      return 2;
   }

   cap_clock_start(c);
   for (;;) {
      DXGI_OUTDUPL_FRAME_INFO fi;
      IDXGIResource *res = NULL;
      ID3D11Texture2D *tex = NULL;

      if (cap_now_ms(c) >= deadline) {
         break;
      }
      memset(&fi, 0, sizeof(fi));
      hr = dupl->lpVtbl->AcquireNextFrame(dupl, every_ms, &fi, &res);
      if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
         c->run.timeouts++;
         continue;
      }
      if (hr == DXGI_ERROR_ACCESS_LOST) {
         c->run.lost++;
         dupl->lpVtbl->Release(dupl);
         dupl = NULL;
         if (cap_dda_loss_stops(++recreated, g_dda_max_losses)) {
            why = "desktop duplication lost more often than the limit of recreations";
            break;
         }
         hr = cap_dda_recreate(dev, &out, fmts, 1, &dupl, &path);
         if (FAILED(hr) || dupl == NULL) {
            why = "desktop duplication lost, recreate failed";
            break;
         }
         continue;
      }
      if (FAILED(hr) || res == NULL) {
         why = "AcquireNextFrame failed";
         printf("    capprobe dda AcquireNextFrame hr=0x%08lx\n", (unsigned long)hr);
         break;
      }
      /* 只有指针更新时 LastPresentTime 与 AccumulatedFrames 都是 0，这一帧的桌面图像没有变化 */
      if (!cap_frame_updated((uint64_t)fi.LastPresentTime.QuadPart, fi.AccumulatedFrames)) {
         c->run.timeouts++;
         dupl->lpVtbl->ReleaseFrame(dupl);
         res->lpVtbl->Release(res);
         Sleep(every_ms);
         continue;
      }
      if (SUCCEEDED(res->lpVtbl->QueryInterface(res, &IID_ID3D11Texture2D, (void **)&tex)) && tex != NULL) {
         if (!cap_readback_frame(c, dev, ctx, tex, &st)) {
            /* 格式不是 B8G8R8A8 或读回失败时不判读，按 SKIP 结束；原因已由读回函数写在 skip_reason */
            tex->lpVtbl->Release(tex);
            dupl->lpVtbl->ReleaseFrame(dupl);
            res->lpVtbl->Release(res);
            status = 2;
            break;
         }
         tex->lpVtbl->Release(tex);
      } else {
         c->run.skipped++;
         snprintf(c->skip_reason, sizeof(c->skip_reason), "the duplicated frame is not an ID3D11Texture2D");
      }
      dupl->lpVtbl->ReleaseFrame(dupl);
      res->lpVtbl->Release(res);
      /* -every 既是等帧的超时，也是两帧之间的间隔：桌面刷新快时不让判读占满 CPU，
       * 开发板上被测程序与 dwm 还要用这份算力 */
      Sleep(every_ms);
   }
   cap_clock_end(c);
   if (dupl != NULL) {
      dupl->lpVtbl->Release(dupl);
   }
   out->lpVtbl->Release(out);
   if (st.tex != NULL) {
      st.tex->lpVtbl->Release(st.tex);
   }
   if (status != 0) {
      return status;
   }
   if (why[0] != '\0') {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "%s", why);
      return 1;
   }
   return 0;
}

/* ---- wgc：Windows.Graphics.Capture ------------------------------------------------------------------ */

static HRESULT
cap_hstring(const WCHAR *s, HSTRING *out)
{
   return WindowsCreateString(s, (UINT32)wcslen(s), out);
}

/* 对 WinRT 对象调 IClosable::Close，并写一行 HRESULT。
 * 会话与帧池实现 IClosable。只 Release 时，捕获何时停止、帧池缓冲何时释放由运行时在引用归零后
 * 决定，进程退出时可能仍在进行 [推断]；先 Close，使二者在探针返回前结束。
 * 取不到 IClosable 时只记录，不算失败。 */
static void
cap_wgc_close(IUnknown *obj, const char *what)
{
   cap_closable *cl = NULL;
   HRESULT hr = obj->lpVtbl->QueryInterface(obj, &CAP_IID_CLOSABLE, (void **)&cl);

   if (FAILED(hr) || cl == NULL) {
      printf("    capprobe wgc %s IClosable not available hr=0x%08lx\n", what, (unsigned long)hr);
      return;
   }
   hr = cl->lpVtbl->Close(cl);
   printf("    capprobe wgc %s Close hr=0x%08lx\n", what, (unsigned long)hr);
   cl->lpVtbl->Release(cl);
}

/* ---- wgc 与 rec 共用的 Windows.Graphics.Capture 会话 ------------------------------------------------ */

/* 会话的建立与关闭由 wgc 与 rec 两种方式共用：两者都每 -every 毫秒从帧池取一帧，区别只在取到帧之后
 * 做什么。建立时打印的行使 wgc 方式的输出与原先逐字相同；why 在 RoInitialize 失败时写出原因。 */
typedef struct cap_wgc_session {
   cap_item_interop *interop;
   cap_item *item;
   cap_pool_statics2 *statics;
   cap_pool *pool;
   cap_session_iface *session;
   IDXGIDevice *dxdev;
   IInspectable *insp;
   HSTRING cls_item, cls_pool;
   cap_size_i32 size;
   /* rec 取到的上一帧：下一次取帧或拆会话时才放，见 cap_rec_wgc_get。wgc 方式不用它 */
   cap_frame_iface *held;
   char why[192];
} cap_wgc_session;

/* 建会话并开始捕获。返回 StartCapture（或链上失败的那一步）的 HRESULT */
static HRESULT
cap_wgc_open(cap_wgc_session *w, const cap_monitor *mon, ID3D11Device *dev)
{
   HRESULT hr;

   memset(w, 0, sizeof(*w));
   hr = RoInitialize(RO_INIT_MULTITHREADED);
   if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
      snprintf(w->why, sizeof(w->why), "RoInitialize(RO_INIT_MULTITHREADED) hr=0x%08lx", (unsigned long)hr);
      return hr;
   }
   hr = cap_hstring(L"Windows.Graphics.Capture.GraphicsCaptureItem", &w->cls_item);
   if (SUCCEEDED(hr)) {
      hr = RoGetActivationFactory(w->cls_item, &CAP_IID_CAPTURE_ITEM_INTEROP, (void **)&w->interop);
   }
   if (SUCCEEDED(hr) && w->interop != NULL) {
      hr = w->interop->lpVtbl->CreateForMonitor(w->interop, mon->hmon, &CAP_IID_CAPTURE_ITEM, (void **)&w->item);
   }
   if (SUCCEEDED(hr) && w->item != NULL) {
      hr = w->item->lpVtbl->get_Size(w->item, &w->size);
   }
   printf("    capprobe wgc item %ldx%ld hr=0x%08lx\n", (long)w->size.Width, (long)w->size.Height,
          (unsigned long)hr);
   if (SUCCEEDED(hr) && w->item != NULL) {
      hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&w->dxdev);
   }
   if (SUCCEEDED(hr) && w->dxdev != NULL) {
      hr = CreateDirect3D11DeviceFromDXGIDevice(w->dxdev, &w->insp);
   }
   if (SUCCEEDED(hr)) {
      hr = cap_hstring(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", &w->cls_pool);
   }
   if (SUCCEEDED(hr)) {
      hr = RoGetActivationFactory(w->cls_pool, &CAP_IID_FRAME_POOL_STATICS2, (void **)&w->statics);
   }
   if (SUCCEEDED(hr) && w->statics != NULL && w->insp != NULL) {
      hr = w->statics->lpVtbl->CreateFreeThreaded(w->statics, w->insp, CAP_WGC_B8G8R8A8, 2, w->size, &w->pool);
   }
   if (SUCCEEDED(hr) && w->pool != NULL && w->item != NULL) {
      hr = w->pool->lpVtbl->CreateCaptureSession(w->pool, w->item, &w->session);
   }
   if (SUCCEEDED(hr) && w->session != NULL) {
      cap_session2 *s2 = NULL;
      cap_session3 *s3 = NULL;

      /* 光标不进判读区域；取不到这两个接口或设置失败只记录，不算失败 */
      if (SUCCEEDED(w->session->lpVtbl->QueryInterface(w->session, &CAP_IID_CAPTURE_SESSION2, (void **)&s2)) &&
          s2 != NULL) {
         const HRESULT sh = s2->lpVtbl->put_IsCursorCaptureEnabled(s2, 0);

         printf("    capprobe wgc IsCursorCaptureEnabled=0 hr=0x%08lx\n", (unsigned long)sh);
         s2->lpVtbl->Release(s2);
      } else {
         printf("    capprobe wgc IGraphicsCaptureSession2 not available\n");
      }
      if (SUCCEEDED(w->session->lpVtbl->QueryInterface(w->session, &CAP_IID_CAPTURE_SESSION3, (void **)&s3)) &&
          s3 != NULL) {
         const HRESULT sh = s3->lpVtbl->put_IsBorderRequired(s3, 0);

         printf("    capprobe wgc IsBorderRequired=0 hr=0x%08lx\n", (unsigned long)sh);
         s3->lpVtbl->Release(s3);
      } else {
         printf("    capprobe wgc IGraphicsCaptureSession3 not available\n");
      }
      hr = w->session->lpVtbl->StartCapture(w->session);
   }
   printf("    capprobe wgc session hr=0x%08lx\n", (unsigned long)hr);
   return hr;
}

/* 先关会话再关帧池，其余按建立的反序释放：会话向帧池送帧，先停送帧的一方 [推断] */
static void
cap_wgc_teardown(cap_wgc_session *w)
{
   if (w->held != NULL) {
      w->held->lpVtbl->Release(w->held);
      w->held = NULL;
   }
   if (w->session != NULL) {
      cap_wgc_close((IUnknown *)w->session, "session");
      w->session->lpVtbl->Release(w->session);
      w->session = NULL;
   }
   if (w->pool != NULL) {
      cap_wgc_close((IUnknown *)w->pool, "frame pool");
      w->pool->lpVtbl->Release(w->pool);
      w->pool = NULL;
   }
   if (w->statics != NULL) {
      w->statics->lpVtbl->Release(w->statics);
      w->statics = NULL;
   }
   if (w->insp != NULL) {
      w->insp->lpVtbl->Release(w->insp);
      w->insp = NULL;
   }
   if (w->dxdev != NULL) {
      w->dxdev->lpVtbl->Release(w->dxdev);
      w->dxdev = NULL;
   }
   if (w->item != NULL) {
      w->item->lpVtbl->Release(w->item);
      w->item = NULL;
   }
   if (w->interop != NULL) {
      w->interop->lpVtbl->Release(w->interop);
      w->interop = NULL;
   }
   if (w->cls_item != NULL) {
      WindowsDeleteString(w->cls_item);
      w->cls_item = NULL;
   }
   if (w->cls_pool != NULL) {
      WindowsDeleteString(w->cls_pool);
      w->cls_pool = NULL;
   }
}

/* 跑 wgc。返回 0 正常结束、1 判读失败、2 会话或接口不可用 */
static int
cap_run_wgc(cap_ctx *c, const cap_monitor *mon, ID3D11Device *dev, ID3D11DeviceContext *ctx, uint32_t every_ms,
            uint32_t seconds)
{
   cap_wgc_session w;
   cap_staging st;
   HRESULT hr;
   int status = 0;
   double deadline = (double)seconds * 1000.0;

   memset(&st, 0, sizeof(st));
   hr = cap_wgc_open(&w, mon, dev);
   if (FAILED(hr) || w.session == NULL || w.pool == NULL) {
      if (w.why[0] != '\0') {
         snprintf(c->skip_reason, sizeof(c->skip_reason), "%s", w.why);
      } else {
         snprintf(c->skip_reason, sizeof(c->skip_reason),
                  "Windows.Graphics.Capture session setup failed (hr=0x%08lx); this session or build does not support it",
                  (unsigned long)hr);
      }
      status = 2;
      goto out;
   }

   cap_clock_start(c);
   for (;;) {
      cap_frame_iface *frame = NULL;
      IInspectable *surf = NULL;
      cap_dxgi_access *access = NULL;
      ID3D11Texture2D *tex = NULL;

      if (cap_now_ms(c) >= deadline) {
         break;
      }
      hr = w.pool->lpVtbl->TryGetNextFrame(w.pool, &frame);
      if (FAILED(hr)) {
         printf("    capprobe wgc TryGetNextFrame hr=0x%08lx\n", (unsigned long)hr);
         status = 1;
         snprintf(c->skip_reason, sizeof(c->skip_reason), "TryGetNextFrame failed (hr=0x%08lx)", (unsigned long)hr);
         break;
      }
      if (frame == NULL) {
         /* 帧池里没有新帧，与桌面复制的超时同一口径 */
         c->run.timeouts++;
         Sleep(every_ms);
         continue;
      }
      hr = frame->lpVtbl->get_Surface(frame, &surf);
      if (SUCCEEDED(hr) && surf != NULL) {
         hr = surf->lpVtbl->QueryInterface(surf, &CAP_IID_DXGI_INTERFACE_ACCESS, (void **)&access);
      }
      if (SUCCEEDED(hr) && access != NULL) {
         hr = access->lpVtbl->GetInterface(access, &IID_ID3D11Texture2D, (void **)&tex);
      }
      if (SUCCEEDED(hr) && tex != NULL) {
         if (!cap_readback_frame(c, dev, ctx, tex, &st)) {
            tex->lpVtbl->Release(tex);
            if (access != NULL) {
               access->lpVtbl->Release(access);
            }
            surf->lpVtbl->Release(surf);
            frame->lpVtbl->Release(frame);
            status = 2;
            break;
         }
         tex->lpVtbl->Release(tex);
      } else {
         c->run.skipped++;
         snprintf(c->skip_reason, sizeof(c->skip_reason), "the captured frame is not an ID3D11Texture2D (hr=0x%08lx)",
                  (unsigned long)hr);
         status = 2;
      }
      if (access != NULL) {
         access->lpVtbl->Release(access);
      }
      if (surf != NULL) {
         surf->lpVtbl->Release(surf);
      }
      frame->lpVtbl->Release(frame);
      if (status != 0) {
         break;
      }
      Sleep(every_ms);
   }
   cap_clock_end(c);

out:
   if (st.tex != NULL) {
      st.tex->lpVtbl->Release(st.tex);
   }
   cap_wgc_teardown(&w);
   return status;
}

/* ---- rec 的取帧：两种截法共用 wgc 会话的建立，取帧由这里交给 cap_rec -------------------------------- */

/* 取下一帧给 cap_rec_run 用。返回 1 取到、0 这一轮没有新帧、-1 失败（call 与 hr 写出停在哪一步）。
 *
 * 取到的帧到下一次取帧（或 cap_wgc_teardown）才放：放掉帧之后它的缓冲回到帧池（2 个缓冲），合成器
 * 下一帧就可能写进这个缓冲。cap_rec_run 对同一纹理读两遍（sw-gpu 先拷到 STAGING 作对照，再拷进纹理池
 * 交给编码），先放帧时第二遍读到的是更新的画面，编码内容比对照新一个取帧周期（开发板实测 rec-sw-gpu：
 * dx=-51，方块 220 像素/秒，约 0.23 秒，与一个取帧周期相当）。cap_rec_run 在下一次取帧之前
 * 已放掉上一帧的纹理，这里先放上一帧再取，帧池仍有一个空缓冲接新帧。 */
static int
cap_rec_wgc_get(void *user, ID3D11Texture2D **tex, LONGLONG *relative_100ns, char *call, size_t callsz, HRESULT *hr)
{
   cap_wgc_session *w = (cap_wgc_session *)user;
   cap_frame_iface *frame = NULL;
   IInspectable *surf = NULL;
   cap_dxgi_access *access = NULL;
   ID3D11Texture2D *t = NULL;
   HRESULT h;

   if (w->held != NULL) {
      w->held->lpVtbl->Release(w->held);
      w->held = NULL;
   }
   snprintf(call, callsz, "IDirect3D11CaptureFramePool::TryGetNextFrame");
   h = w->pool->lpVtbl->TryGetNextFrame(w->pool, &frame);
   if (FAILED(h)) {
      *hr = h;
      return -1;
   }
   if (frame == NULL) {
      return 0;
   }
   snprintf(call, callsz, "IDirect3D11CaptureFrame::get_Surface");
   h = frame->lpVtbl->get_Surface(frame, &surf);
   if (SUCCEEDED(h) && surf != NULL) {
      snprintf(call, callsz, "IInspectable::QueryInterface(IDirect3DDxgiInterfaceAccess)");
      h = surf->lpVtbl->QueryInterface(surf, &CAP_IID_DXGI_INTERFACE_ACCESS, (void **)&access);
   }
   if (SUCCEEDED(h) && access != NULL) {
      snprintf(call, callsz, "IDirect3DDxgiInterfaceAccess::GetInterface");
      h = access->lpVtbl->GetInterface(access, &IID_ID3D11Texture2D, (void **)&t);
   }
   if (SUCCEEDED(h) && t != NULL) {
      /* SystemRelativeTime 是 100 纳秒的 TimeSpan；vtable 槽位按 idl 的声明顺序 */
      typedef HRESULT(STDMETHODCALLTYPE * cap_frame_time_fn)(cap_frame_iface * self, LONGLONG * value);

      ((cap_frame_time_fn)frame->lpVtbl->get_SystemRelativeTime)(frame, relative_100ns);
      *tex = t;
   } else {
      *hr = SUCCEEDED(h) ? E_NOINTERFACE : h;
   }
   if (access != NULL) {
      access->lpVtbl->Release(access);
   }
   if (surf != NULL) {
      surf->lpVtbl->Release(surf);
   }
   if (t != NULL) {
      w->held = frame;
   } else {
      frame->lpVtbl->Release(frame);
   }
   return t != NULL ? 1 : -1;
}

/* ---- gdi：屏幕 DC + BitBlt ------------------------------------------------------------------------- */

/* 跑 gdi。返回 0 正常结束、1 判读失败、2 会话或接口不可用 */
static int
cap_run_gdi(cap_ctx *c, uint32_t every_ms, uint32_t seconds)
{
   HDC sdc = NULL;
   HDC mdc = NULL;
   HBITMAP bm = NULL;
   HGDIOBJ old = NULL;
   BITMAPINFO bi;
   void *bits = NULL;
   double deadline = (double)seconds * 1000.0;
   int status = 0;

   sdc = GetDC(NULL);
   if (sdc == NULL) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "GetDC(NULL) failed, gle=%lu", (unsigned long)GetLastError());
      return 2;
   }
   memset(&bi, 0, sizeof(bi));
   bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
   bi.bmiHeader.biWidth = (LONG)c->mon_w;
   bi.bmiHeader.biHeight = -(LONG)c->mon_h; /* 负高 = 自上而下 */
   bi.bmiHeader.biPlanes = 1;
   bi.bmiHeader.biBitCount = 32;
   bi.bmiHeader.biCompression = BI_RGB;
   mdc = CreateCompatibleDC(sdc);
   bm = mdc ? CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
   if (bm == NULL || bits == NULL || mdc == NULL) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "CreateDIBSection failed, gle=%lu",
               (unsigned long)GetLastError());
      status = 2;
      goto out;
   }
   old = SelectObject(mdc, bm);
   cap_clock_start(c);
   for (;;) {
      if (cap_now_ms(c) >= deadline) {
         break;
      }
      if (!BitBlt(mdc, 0, 0, (int)c->mon_w, (int)c->mon_h, sdc, c->mon_x, c->mon_y, SRCCOPY)) {
         printf("    capprobe gdi BitBlt failed gle=%lu\n", (unsigned long)GetLastError());
         status = 1;
         snprintf(c->skip_reason, sizeof(c->skip_reason), "BitBlt from the screen DC failed, gle=%lu",
                  (unsigned long)GetLastError());
         break;
      }
      GdiFlush();
      cap_handle_frame(c, (const uint8_t *)bits, c->mon_w * 4u, c->mon_w, c->mon_h);
      Sleep(every_ms);
   }
   cap_clock_end(c);

out:
   if (old != NULL) {
      SelectObject(mdc, old);
   }
   if (bm != NULL) {
      DeleteObject(bm);
   }
   if (mdc != NULL) {
      DeleteDC(mdc);
   }
   ReleaseDC(NULL, sdc);
   return status;
}

/* ---- -track：桌面复制逐帧跟踪灰块 --------------------------------------------------------------- */

#define CAP_TRACK_CLASS_MAX 128
#define CAP_TRACK_POLL_MS 100

typedef struct cap_track_ctx {
   uint32_t side;      /* -side，灰块边长 */
   RECT client;        /* 客户区在虚拟桌面上的位置 */
   uint32_t cw, ch;    /* 客户区尺寸 */
   uint32_t range;     /* 客户区宽 - 灰块边长 */
   LONG box_l, box_t;  /* 客户区左上角在帧内的坐标 */
   cap_track_run run;
   uint32_t frames;    /* 收到的帧数，与 run.frames 相同，输出用 */
   int fp16;           /* 当前帧是 FP16 */
   DXGI_FORMAT format; /* 当前帧的格式，DXGI_FORMAT_UNKNOWN 表示还没有帧 */
   uint32_t pitch;     /* 客户区一行的字节数 */
   uint8_t *cur;       /* 当前帧的客户区像素 */
   size_t cur_size;
   uint8_t *prev;      /* 上一帧的客户区像素，-dump 用 */
   size_t prev_size;
   int prev_valid;
   int dumped;         /* 第一次回退的两张 PNG 已经存过 */
   int fp16_dump_noted;
} cap_track_ctx;

static const char *
cap_track_format_name(DXGI_FORMAT fmt)
{
   switch (fmt) {
   case DXGI_FORMAT_B8G8R8A8_UNORM:
      return "B8G8R8A8_UNORM";
   case DXGI_FORMAT_R16G16B16A16_FLOAT:
      return "R16G16B16A16_FLOAT";
   default:
      return "none";
   }
}

/* QueryPerformanceCounter 的值换成微秒。与 vkswap -trace、wsi: frame 行用同一时钟 */
static int64_t
cap_qpc_us(const cap_ctx *c, int64_t qpc)
{
   return (int64_t)((double)qpc * 1000000.0 / (double)c->qpf.QuadPart);
}

typedef struct cap_find_win {
   const char *cls;
   HWND found;
} cap_find_win;

static BOOL CALLBACK
cap_track_enum_cb(HWND hwnd, LPARAM lp)
{
   cap_find_win *f = (cap_find_win *)(uintptr_t)lp;
   char name[CAP_TRACK_CLASS_MAX];

   if (!IsWindowVisible(hwnd)) {
      return TRUE;
   }
   if (GetClassNameA(hwnd, name, (int)sizeof(name)) == 0) {
      return TRUE;
   }
   if (strcmp(name, f->cls) != 0) {
      return TRUE;
   }
   f->found = hwnd;
   return FALSE;
}

/* 在 -wait 秒内找类名相同且可见的顶层窗口（EnumWindows 只列顶层窗口）。找不到返回 NULL */
static HWND
cap_track_wait_window(const char *cls, uint32_t seconds)
{
   cap_find_win f;
   LARGE_INTEGER qpf, t0, now;

   f.cls = cls;
   QueryPerformanceFrequency(&qpf);
   QueryPerformanceCounter(&t0);
   for (;;) {
      f.found = NULL;
      EnumWindows(cap_track_enum_cb, (LPARAM)(uintptr_t)&f);
      if (f.found != NULL) {
         return f.found;
      }
      QueryPerformanceCounter(&now);
      if ((double)(now.QuadPart - t0.QuadPart) / (double)qpf.QuadPart >= (double)seconds) {
         return NULL;
      }
      Sleep(CAP_TRACK_POLL_MS);
   }
}

/* 客户区在虚拟桌面上的位置与尺寸。失败返回 0 */
static int
cap_track_client(HWND hwnd, RECT *out, uint32_t *w, uint32_t *h)
{
   RECT rc;
   POINT p;

   if (!GetClientRect(hwnd, &rc)) {
      return 0;
   }
   p.x = rc.left;
   p.y = rc.top;
   if (!ClientToScreen(hwnd, &p)) {
      return 0;
   }
   out->left = p.x;
   out->top = p.y;
   out->right = p.x + (rc.right - rc.left);
   out->bottom = p.y + (rc.bottom - rc.top);
   *w = (uint32_t)(rc.right - rc.left);
   *h = (uint32_t)(rc.bottom - rc.top);
   return *w != 0u && *h != 0u;
}

/* 被跟踪窗口的 DPI 与它所在显示器的有效 DPI，供 cap_track_scale_geom 换算。GetDpiForWindow（user32）对不感知
 * DPI 的窗口回 96、对系统级感知的回系统 DPI、对 per-monitor 感知的回显示器 DPI；GetDpiForMonitor（shcore，
 * MDT_EFFECTIVE_DPI = 0）回显示器的有效 DPI。两个都按名字取，取不到的写 0（按 1 倍换算） */
static void
cap_track_dpi(HWND hwnd, HMONITOR hmon, uint32_t *win_dpi, uint32_t *mon_dpi)
{
   typedef UINT(WINAPI * PFN_GETDPIFORWINDOW)(HWND);
   typedef HRESULT(WINAPI * PFN_GETDPIFORMONITOR)(HMONITOR, int, UINT *, UINT *);
   HMODULE u = GetModuleHandleA("user32.dll");
   HMODULE sh = LoadLibraryExA("shcore.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
   PFN_GETDPIFORWINDOW fw =
      u ? (PFN_GETDPIFORWINDOW)(void *)(uintptr_t)GetProcAddress(u, "GetDpiForWindow") : NULL;
   PFN_GETDPIFORMONITOR fm =
      sh ? (PFN_GETDPIFORMONITOR)(void *)(uintptr_t)GetProcAddress(sh, "GetDpiForMonitor") : NULL;
   UINT dx = 0, dy = 0;

   *win_dpi = fw != NULL ? (uint32_t)fw(hwnd) : 0u;
   *mon_dpi = fm != NULL && SUCCEEDED(fm(hmon, 0, &dx, &dy)) ? (uint32_t)dx : 0u;
   if (sh != NULL) {
      FreeLibrary(sh);
   }
}

/* 一帧：只拷客户区到 STAGING、映射、判读、计入汇总并打印逐帧行。acc 是这一帧的 AccumulatedFrames。
 * 返回 1 正常、0 失败（原因在 skip_reason） */
static int
cap_track_frame(cap_track_ctx *t, cap_ctx *c, ID3D11Device *dev, ID3D11DeviceContext *ctx,
                ID3D11Texture2D *tex, int64_t t_us, uint32_t acc, cap_staging *st)
{
   D3D11_TEXTURE2D_DESC desc;
   D3D11_MAPPED_SUBRESOURCE mp;
   D3D11_BOX box;
   cap_track_scan scan;
   uint32_t bpp, row;
   size_t need;
   int verdict, have_x = 0, reason = CAP_TRACK_R_NONE;
   int32_t x = 0;

   tex->lpVtbl->GetDesc(tex, &desc);
   if (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
      bpp = 4u;
      t->fp16 = 0;
   } else if (desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT) {
      bpp = 8u;
      t->fp16 = 1;
   } else {
      snprintf(c->skip_reason, sizeof(c->skip_reason),
               "frame format is %u, neither B8G8R8A8_UNORM nor R16G16B16A16_FLOAT", (unsigned)desc.Format);
      return 0;
   }
   if (t->format != desc.Format) {
      t->format = desc.Format;
      printf("capprobe track frame format %u (%s)\n", (unsigned)desc.Format, cap_track_format_name(desc.Format));
   }
   t->pitch = t->cw * bpp;
   if (FAILED(cap_staging_get_shape(st, dev, desc.Format, t->cw, t->ch))) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "CreateTexture2D for the %ux%u staging copy failed",
               (unsigned)t->cw, (unsigned)t->ch);
      return 0;
   }
   box.left = (UINT)t->box_l;
   box.top = (UINT)t->box_t;
   box.front = 0;
   box.right = (UINT)(t->box_l + (LONG)t->cw);
   box.bottom = (UINT)(t->box_t + (LONG)t->ch);
   box.back = 1;
   ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)st->tex, 0, 0, 0, 0, (ID3D11Resource *)tex, 0, &box);
   memset(&mp, 0, sizeof(mp));
   if (FAILED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)st->tex, 0, D3D11_MAP_READ, 0, &mp)) || mp.pData == NULL) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "Map(staging, READ) failed");
      return 0;
   }
   row = t->pitch;
   need = (size_t)row * (size_t)t->ch;
   if (mp.RowPitch < row) {
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st->tex, 0);
      snprintf(c->skip_reason, sizeof(c->skip_reason), "Map(staging) row pitch %u is below width x %u = %u",
               (unsigned)mp.RowPitch, (unsigned)bpp, (unsigned)row);
      return 0;
   }
   if (t->cur_size < need) {
      uint8_t *grown = (uint8_t *)realloc(t->cur, need);
      if (grown == NULL) {
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st->tex, 0);
         snprintf(c->skip_reason, sizeof(c->skip_reason), "out of memory for the %ux%u client copy",
                  (unsigned)t->cw, (unsigned)t->ch);
         return 0;
      }
      t->cur = grown;
      t->cur_size = need;
   }
   for (uint32_t y = 0; y < t->ch; y++) {
      memcpy(t->cur + (size_t)y * row, (const uint8_t *)mp.pData + (size_t)y * mp.RowPitch, row);
   }
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st->tex, 0);

   t->frames++;
   if (t->fp16) {
      if (cap_track_find_f16(t->cur, row, t->cw, t->ch, t->side, &scan) == 0) {
         reason = CAP_TRACK_R_INVALID;
      } else if (scan.found) {
         have_x = 1;
         x = scan.x;
      } else {
         reason = scan.reason;
      }
   } else {
      if (cap_track_find_u8(t->cur, row, t->cw, t->ch, t->side, &scan) == 0) {
         reason = CAP_TRACK_R_INVALID;
      } else if (scan.found) {
         have_x = 1;
         x = scan.x;
      } else {
         reason = scan.reason;
      }
   }
   verdict = cap_track_add(&t->run, t_us, have_x, x);
   /* ok 帧每 30 帧打一行（第 1、31、61…帧），其余每帧都打。stall、turn、back 另带前一个认出帧的位置与时刻
    * （对照 vkswap -trace 的 FRAME 行认出那一帧是第几帧），stall 与 back 再带内容时差 */
   if (verdict != CAP_TRACK_V_OK || (t->frames % 30u) == 1u) {
      char xs[16];
      if (have_x) {
         snprintf(xs, sizeof(xs), "%ld", (long)x);
      } else {
         snprintf(xs, sizeof(xs), "-");
      }
      printf("CAPTRACK n=%u qpc_us=%lld x=%s verdict=%s acc=%u", t->frames, (long long)t_us, xs,
             cap_track_verdict_name(verdict), (unsigned)acc);
      if (verdict != CAP_TRACK_V_OK && verdict != CAP_TRACK_V_NOBLOCK && t->run.last_has_prev) {
         printf(" prev_x=%ld prev_qpc_us=%lld", (long)t->run.last_prev_x, (long long)t->run.last_prev_us);
         if (t->run.last_has_lag) {
            printf(" lag_ms=%.1f", t->run.last_lag_ms);
         }
      }
      if (verdict == CAP_TRACK_V_NOBLOCK) {
         if (reason == CAP_TRACK_R_WIDTH) {
            printf(" reason=width %u", (unsigned)scan.run_width);
         } else {
            printf(" reason=%s", cap_track_reason_name(reason));
         }
      }
      printf("\n");
   }
   if (verdict == CAP_TRACK_V_BACK && c->dump_prefix != NULL && !t->dumped) {
      t->dumped = 1;
      if (t->fp16) {
         if (!t->fp16_dump_noted) {
            printf("    capprobe -dump: FP16 frames are not saved\n");
            t->fp16_dump_noted = 1;
         }
      } else {
         char path[MAX_PATH];
         snprintf(path, sizeof(path), "%s-back.png", c->dump_prefix);
         cap_write_png(path, t->cur, row, t->cw, t->ch);
         if (t->prev_valid) {
            snprintf(path, sizeof(path), "%s-prev.png", c->dump_prefix);
            cap_write_png(path, t->prev, t->pitch, t->cw, t->ch);
         }
      }
   }
   /* 这一帧成为下一帧的"前一帧" */
   {
      uint8_t *swap_buf = t->prev;
      const size_t swap_size = t->prev_size;
      t->prev = t->cur;
      t->prev_size = t->cur_size;
      t->cur = swap_buf;
      t->cur_size = swap_size;
   }
   t->prev_valid = 1;
   return 1;
}

/* 汇总行与末行。status：0 正常、1 判读失败、2 会话或接口不可用。返回退出码 */
static int
cap_track_report(const cap_track_ctx *t, const cap_ctx *c, int status, uint32_t min_frames)
{
   const char *why = "";
   const char *fmt = cap_track_format_name(t->format);
   char first[32];
   int ok;

   if (t->run.first_back_us < 0) {
      snprintf(first, sizeof(first), "none");
   } else {
      snprintf(first, sizeof(first), "%lld", (long long)t->run.first_back_us);
   }
   if (t->run.frames != 0u) {
      char lag[256];
      cap_track_format_lag(&t->run, lag, sizeof(lag));
      printf("%s\n", lag);
   }
   if (status == 2) {
      printf("TEST cap_track SKIP frames=%u valid=%u noblock=%u stalls=%u turns=%u backsteps=%u max_back_px=%u "
             "first_back_qpc_us=%s format=%s reason=%s\n",
             t->run.frames, t->run.valid, t->run.noblock, t->run.stalls, t->run.turns, t->run.backsteps,
             t->run.max_back_px, first, fmt, c->skip_reason[0] ? c->skip_reason : "session or API unavailable");
      printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
      return 2;
   }
   ok = cap_track_verdict(&t->run, min_frames, &why);
   if (status != 0) {
      ok = 0;
      why = c->skip_reason[0] ? c->skip_reason : why;
   }
   printf("TEST cap_track %s frames=%u valid=%u noblock=%u stalls=%u turns=%u backsteps=%u max_back_px=%u "
          "first_back_qpc_us=%s format=%s reason=%s\n",
          ok ? "PASS" : "FAIL", t->run.frames, t->run.valid, t->run.noblock, t->run.stalls, t->run.turns,
          t->run.backsteps, t->run.max_back_px, first, fmt, ok ? "none" : why);
   printf("RESULT pass=%d fail=%d skip=0 exit=%d\n", ok ? 1 : 0, ok ? 0 : 1, ok ? 0 : 1);
   return ok ? 0 : 1;
}

/* 跑 -track。返回退出码 */
static int
cap_run_track(cap_ctx *c, const cap_monitor_list *mons, const char *cls, uint32_t wait_s, uint32_t side,
              double speed, uint32_t every_ms, uint32_t seconds, uint32_t min_frames,
              const char *dump_prefix)
{
   cap_track_ctx t;
   const cap_monitor *mon = NULL;
   cap_pick pick;
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   D3D_FEATURE_LEVEL got = 0;
   IDXGIOutputDuplication *dupl = NULL;
   const char *path = "";
   const char *why = "";
   const DXGI_FORMAT fmts[2] = { DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_B8G8R8A8_UNORM };
   cap_staging st;
   HWND hwnd;
   HMONITOR hmon;
   POINT center;
   cap_track_geom geom;
   uint32_t win_dpi = 0, mon_dpi = 0;
   HRESULT hr;
   int status = 0;
   unsigned recreated = 0;
   int exit_code;
   double deadline = (double)seconds * 1000.0;

   memset(&t, 0, sizeof(t));
   memset(&st, 0, sizeof(st));
   memset(&pick, 0, sizeof(pick));
   t.side = side;
   t.format = DXGI_FORMAT_UNKNOWN;
   cap_track_init(&t.run, 0u, speed);

   hwnd = cap_track_wait_window(cls, wait_s);
   if (hwnd == NULL) {
      printf("capprobe track: no visible top-level window of class \"%s\" within %u s\n", cls, (unsigned)wait_s);
      snprintf(c->skip_reason, sizeof(c->skip_reason), "window not found");
      return cap_track_report(&t, c, 1, min_frames);
   }
   if (!cap_track_client(hwnd, &t.client, &t.cw, &t.ch)) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "cannot read the client area");
      return cap_track_report(&t, c, 1, min_frames);
   }

   /* 按客户区中心选输出 */
   center.x = t.client.left + (LONG)(t.cw / 2u);
   center.y = t.client.top + (LONG)(t.ch / 2u);
   hmon = MonitorFromPoint(center, MONITOR_DEFAULTTOPRIMARY);

   /* -side、-speed 是窗口像素：dwm 按显示器 DPI / 窗口 DPI 拉伸不感知 DPI 的窗口，换成帧里的像素再判 */
   cap_track_dpi(hwnd, hmon, &win_dpi, &mon_dpi);
   {
      const int geom_ok = cap_track_scale_geom(side, speed, win_dpi, mon_dpi, t.cw, t.ch, &geom);
      printf("capprobe track scale window dpi %u monitor dpi %u x%.3f: side %u -> %u px, speed %.0f -> %.0f px/s, "
             "range %u px\n",
             (unsigned)win_dpi, (unsigned)mon_dpi, geom.scale, (unsigned)side, (unsigned)geom.side_px, speed,
             geom.speed_px_s, (unsigned)geom.range_px);
      if (!geom_ok) {
         printf("capprobe track: client area %ux%u is not larger than the %u px block (or the block is below 8 px)\n",
                (unsigned)t.cw, (unsigned)t.ch, (unsigned)geom.side_px);
         snprintf(c->skip_reason, sizeof(c->skip_reason), "client area is not larger than the block");
         return cap_track_report(&t, c, 1, min_frames);
      }
   }
   t.side = geom.side_px;
   t.range = geom.range_px;
   cap_track_init(&t.run, t.range, geom.speed_px_s);
   for (unsigned i = 0; i < mons->n; i++) {
      if (mons->m[i].hmon == hmon) {
         mon = &mons->m[i];
         break;
      }
   }
   if (mon == NULL) {
      for (unsigned i = 0; i < mons->n; i++) {
         if (PtInRect(&mons->m[i].rc, center)) {
            mon = &mons->m[i];
            break;
         }
      }
   }
   if (mon == NULL && mons->n != 0u) {
      mon = &mons->m[0];
   }
   if (mon == NULL || !cap_pick_output(&pick, mon, 0, (LUID){ 0, 0 })) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "no DXGI output holds the client area");
      return cap_track_report(&t, c, 2, min_frames);
   }
   printf("capprobe track window class=%s hwnd=0x%p client (%ld,%ld)-(%ld,%ld) size %ux%u output[%u] '%s'\n", cls,
          (void *)hwnd, (long)t.client.left, (long)t.client.top, (long)t.client.right, (long)t.client.bottom,
          (unsigned)t.cw, (unsigned)t.ch, (unsigned)pick.out_index, pick.out_name);
   /* 客户区必须整个落在输出里：帧的 (0,0) 是输出的左上角 */
   if (t.client.left < pick.od.DesktopCoordinates.left || t.client.top < pick.od.DesktopCoordinates.top ||
       t.client.right > pick.od.DesktopCoordinates.right || t.client.bottom > pick.od.DesktopCoordinates.bottom) {
      printf("capprobe track: client area (%ld,%ld)-(%ld,%ld) is not inside output '%s' (%ld,%ld)-(%ld,%ld)\n",
             (long)t.client.left, (long)t.client.top, (long)t.client.right, (long)t.client.bottom, pick.out_name,
             (long)pick.od.DesktopCoordinates.left, (long)pick.od.DesktopCoordinates.top,
             (long)pick.od.DesktopCoordinates.right, (long)pick.od.DesktopCoordinates.bottom);
      snprintf(c->skip_reason, sizeof(c->skip_reason), "client area is not inside the output");
      exit_code = cap_track_report(&t, c, 1, min_frames);
      goto out;
   }
   t.box_l = t.client.left - pick.od.DesktopCoordinates.left;
   t.box_t = t.client.top - pick.od.DesktopCoordinates.top;
   c->dump_prefix = dump_prefix;

   hr = cap_create_device(pick.ad, &dev, &ctx, &got);
   if (FAILED(hr) || dev == NULL || ctx == NULL) {
      printf("capprobe track: D3D11CreateDevice failed hr=0x%08lx\n", (unsigned long)hr);
      snprintf(c->skip_reason, sizeof(c->skip_reason), "D3D11CreateDevice failed (hr=0x%08lx)", (unsigned long)hr);
      exit_code = cap_track_report(&t, c, 2, min_frames);
      goto out;
   }

   hr = cap_dda_create(dev, pick.out, fmts, 2, &dupl, &path);
   printf("    capprobe dda session via %s hr=0x%08lx\n", path, (unsigned long)hr);
   if (FAILED(hr) || dupl == NULL) {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "%s (hr=0x%08lx, %s)", cap_dda_reason(hr),
               (unsigned long)hr, path);
      exit_code = cap_track_report(&t, c, 2, min_frames);
      goto out;
   }

   cap_clock_start(c);
   for (;;) {
      DXGI_OUTDUPL_FRAME_INFO fi;
      IDXGIResource *res = NULL;
      ID3D11Texture2D *tex = NULL;
      int64_t t_now, t_us;

      if (cap_now_ms(c) >= deadline) {
         break;
      }
      memset(&fi, 0, sizeof(fi));
      hr = dupl->lpVtbl->AcquireNextFrame(dupl, every_ms, &fi, &res);
      {
         LARGE_INTEGER q;
         QueryPerformanceCounter(&q);
         t_now = cap_qpc_us(c, q.QuadPart);
      }
      if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
         c->run.timeouts++;
         continue;
      }
      if (hr == DXGI_ERROR_ACCESS_LOST) {
         RECT rc;
         uint32_t cw = 0, ch = 0;

         c->run.lost++;
         dupl->lpVtbl->Release(dupl);
         dupl = NULL;
         if (cap_dda_loss_stops(++recreated, g_dda_max_losses)) {
            why = "desktop duplication lost more often than the limit of recreations";
            break;
         }
         hr = cap_dda_recreate(dev, &pick.out, fmts, 2, &dupl, &path);
         if (FAILED(hr) || dupl == NULL) {
            why = "desktop duplication lost, recreate failed";
            break;
         }
         /* 模式切换之后输出的桌面坐标与窗口的位置都可能变：重新取两者，换算灰块在帧里的位置。客户区的大小变了时
          * 灰块的行程跟着变，前后的读数不能接着判；客户区不再整个落在输出里时帧里取不到它。两种都停止。 */
         pick.out->lpVtbl->GetDesc(pick.out, &pick.od);
         if (!cap_track_client(hwnd, &rc, &cw, &ch) || cw != t.cw || ch != t.ch) {
            why = "the client area changed size or could not be read after the desktop duplication was recreated";
            break;
         }
         if (rc.left < pick.od.DesktopCoordinates.left || rc.top < pick.od.DesktopCoordinates.top ||
             rc.right > pick.od.DesktopCoordinates.right || rc.bottom > pick.od.DesktopCoordinates.bottom) {
            why = "the client area is not inside the output after the desktop duplication was recreated";
            break;
         }
         t.client = rc;
         t.box_l = t.client.left - pick.od.DesktopCoordinates.left;
         t.box_t = t.client.top - pick.od.DesktopCoordinates.top;
         printf("    capprobe track client (%ld,%ld)-(%ld,%ld) in output (%ld,%ld)-(%ld,%ld) after recreate\n",
                (long)rc.left, (long)rc.top, (long)rc.right, (long)rc.bottom,
                (long)pick.od.DesktopCoordinates.left, (long)pick.od.DesktopCoordinates.top,
                (long)pick.od.DesktopCoordinates.right, (long)pick.od.DesktopCoordinates.bottom);
         continue;
      }
      if (FAILED(hr) || res == NULL) {
         printf("    capprobe dda AcquireNextFrame hr=0x%08lx\n", (unsigned long)hr);
         why = "AcquireNextFrame failed";
         break;
      }
      /* 帧的时刻取 LastPresentTime（它是 QueryPerformanceCounter 的值），为 0 时取取帧时的时刻 */
      t_us = fi.LastPresentTime.QuadPart != 0 ? cap_qpc_us(c, fi.LastPresentTime.QuadPart) : t_now;
      if (!cap_frame_updated((uint64_t)fi.LastPresentTime.QuadPart, fi.AccumulatedFrames)) {
         c->run.timeouts++;
         dupl->lpVtbl->ReleaseFrame(dupl);
         res->lpVtbl->Release(res);
         continue; /* -track 时 -every 只作等帧的超时，取到帧之后不睡 */
      }
      if (SUCCEEDED(res->lpVtbl->QueryInterface(res, &IID_ID3D11Texture2D, (void **)&tex)) && tex != NULL) {
         if (!cap_track_frame(&t, c, dev, ctx, tex, t_us, (uint32_t)fi.AccumulatedFrames, &st)) {
            tex->lpVtbl->Release(tex);
            dupl->lpVtbl->ReleaseFrame(dupl);
            res->lpVtbl->Release(res);
            status = 2;
            break;
         }
         tex->lpVtbl->Release(tex);
      } else {
         c->run.skipped++;
         snprintf(c->skip_reason, sizeof(c->skip_reason), "the duplicated frame is not an ID3D11Texture2D");
      }
      dupl->lpVtbl->ReleaseFrame(dupl);
      res->lpVtbl->Release(res);
   }
   if (why[0] != '\0') {
      snprintf(c->skip_reason, sizeof(c->skip_reason), "%s", why);
      if (status == 0) {
         status = 1;
      }
   }
   exit_code = cap_track_report(&t, c, status, min_frames);

out:
   if (dupl != NULL) {
      dupl->lpVtbl->Release(dupl);
   }
   if (st.tex != NULL) {
      st.tex->lpVtbl->Release(st.tex);
   }
   if (ctx != NULL) {
      ctx->lpVtbl->Release(ctx);
   }
   if (dev != NULL) {
      dev->lpVtbl->Release(dev);
   }
   if (pick.out != NULL) {
      pick.out->lpVtbl->Release(pick.out);
   }
   if (pick.ad != NULL) {
      pick.ad->lpVtbl->Release(pick.ad);
   }
   free(t.cur);
   free(t.prev);
   return exit_code;
}

/* ---- -selftest：用合成缓冲核判读函数 --------------------------------------------------------------- */

#define CAP_ST_MAX 4

static int g_st_pass, g_st_fail;

static void
cap_st(const char *name, int ok, const char *detail)
{
   if (ok) {
      g_st_pass++;
      printf("SELFTEST %s PASS\n", name);
   } else {
      g_st_fail++;
      printf("SELFTEST %s FAIL %s\n", name, detail ? detail : "");
   }
}

/* 造一帧：整帧底色 bg，方块色 blk 在 (bx,by) 处 bs x bs。pitch 由调用方给 */
static void
cap_fill(uint8_t *buf, uint32_t pitch, uint32_t w, uint32_t h, const uint8_t bg[3], const uint8_t blk[3], int bx,
         int by, int bs)
{
   for (uint32_t y = 0; y < h; y++) {
      uint8_t *row = buf + (size_t)y * pitch;
      for (uint32_t x = 0; x < w; x++) {
         uint8_t *p = row + (size_t)x * 4u;
         const int in = bs > 0 && (int)x >= bx && (int)x < bx + bs && (int)y >= by && (int)y < by + bs;
         const uint8_t *c = in ? blk : bg;
         p[0] = c[2]; /* B */
         p[1] = c[1]; /* G */
         p[2] = c[0]; /* R */
         p[3] = 255u;
      }
   }
}

/* ---- -selftest 的 -track 用例：按 vkswap 的画面造帧、按 mark_x 造序列 ------------------------------ */

/* 开发板实测的客户区尺寸与灰块边长（run.txt 的 size=480x270，vkswap.c 的 MARK_SIDE） */
#define CAP_ST_TRACK_W 480u
#define CAP_ST_TRACK_H 270u
#define CAP_ST_TRACK_SIDE 48u
#define CAP_ST_TRACK_RANGE (CAP_ST_TRACK_W - CAP_ST_TRACK_SIDE)

/* vkswap.c 的 mark_x：按毫秒在 [0, R] 里往返，按 uint32_t 截断 */
static uint32_t
cap_st_mark_x(double ms)
{
   const double p = fmod(240.0 * ms / 1000.0, 2.0 * (double)CAP_ST_TRACK_RANGE);
   return (uint32_t)(p <= (double)CAP_ST_TRACK_RANGE ? p : 2.0 * (double)CAP_ST_TRACK_RANGE - p);
}

/* 8 位帧：整帧底色 bg，列 [bx, bx+bw) 的整列是灰块色 blk */
static void
cap_st_cols_u8(uint8_t *buf, uint32_t pitch, uint32_t w, uint32_t h, uint8_t bg, uint8_t blk, int bx, int bw)
{
   for (uint32_t y = 0; y < h; y++) {
      uint8_t *row = buf + (size_t)y * pitch;
      for (uint32_t x = 0; x < w; x++) {
         uint8_t *p = row + (size_t)x * 4u;
         const int in = bw > 0 && (int)x >= bx && (int)x < bx + bw;
         const uint8_t c = in ? blk : bg;
         p[0] = c;
         p[1] = c;
         p[2] = c;
         p[3] = 255u;
      }
   }
}

/* FP16 帧：整帧底色 bg，列 [bx, bx+bw) 的整列是灰块色 blk（半精度的位型，alpha 为 1.0） */
static void
cap_st_cols_f16(uint8_t *buf, uint32_t pitch, uint32_t w, uint32_t h, uint16_t bg, uint16_t blk, int bx, int bw)
{
   for (uint32_t y = 0; y < h; y++) {
      uint8_t *row = buf + (size_t)y * pitch;
      for (uint32_t x = 0; x < w; x++) {
         uint16_t *p = (uint16_t *)(void *)(row + (size_t)x * 8u);
         const uint16_t v = bw > 0 && (int)x >= bx && (int)x < bx + bw ? blk : bg;
         p[0] = v;
         p[1] = v;
         p[2] = v;
         p[3] = 0x3c00u;
      }
   }
}

/* 8 位帧：整帧底色 bg，灰块所在列只让带内第一行的红通道多 delta，列值之差恰为 delta。
 * 用来核对比下限 11 与 12（cap_track.h 的 CAP_TRACK_U8_CONTRAST） */
static void
cap_st_delta_u8(uint8_t *buf, uint32_t pitch, uint32_t w, uint32_t h, uint8_t bg, int bx, int bw, int delta)
{
   const uint32_t row0 = (h - CAP_ST_TRACK_SIDE) / 2u + CAP_ST_TRACK_SIDE / 4u;
   uint8_t *row;

   cap_st_cols_u8(buf, pitch, w, h, bg, bg, 0, 0);
   row = buf + (size_t)row0 * (size_t)pitch;
   for (int x = bx; x < bx + bw; x++) {
      row[(size_t)x * 4u + 2u] = (uint8_t)(bg + delta); /* p[2] 是红 */
   }
}

/* 一处"这一帧显示的是较旧的一帧" */
typedef struct cap_st_stale {
   uint32_t from; /* 第 from 帧 */
   uint32_t to;   /* 换成第 to 帧的位置 */
} cap_st_stale;

/* 造一条序列并逐帧计入汇总。period_us 是帧间隔，n 是帧数，start_us 是首帧时刻；
 * stale 给出替换的帧号；noblock_every 非 0 时每这么多帧有一帧认不出灰块 */
static void
cap_st_track_seq(cap_track_run *r, double period_us, uint32_t n, double start_us, const cap_st_stale *stale,
                 int nstale, uint32_t noblock_every)
{
   cap_track_init(r, CAP_ST_TRACK_RANGE, 240.0);
   for (uint32_t k = 0; k < n; k++) {
      const double t = start_us + (double)k * period_us;
      uint32_t x = cap_st_mark_x(t / 1000.0);
      for (int i = 0; i < nstale; i++) {
         if (stale[i].from == k) {
            x = cap_st_mark_x((start_us + (double)stale[i].to * period_us) / 1000.0);
         }
      }
      if (noblock_every != 0u && (k % noblock_every) == noblock_every - 1u) {
         cap_track_add(r, (int64_t)(t + 0.5), 0, 0);
      } else {
         cap_track_add(r, (int64_t)(t + 0.5), 1, (int32_t)x);
      }
   }
}

/* ---- -selftest 的 DPI 拉伸用例：开发板实测的几何与格式 ------------------------------------- */

/* Pixio 4K、缩放 150%：vkswap 不感知 DPI（GetDpiForWindow 回 96），显示器有效 DPI 144；dwm 把 480x270 的客户区
 * 拉伸成 720x405（capprobe 读到 client (2028,143)-(2748,548)），桌面复制交 R16G16B16A16_FLOAT */
#define CAP_ST_DPI_WIN 96u
#define CAP_ST_DPI_MON 144u
#define CAP_ST_DPI_W 720u
#define CAP_ST_DPI_H 405u

/* 按 s 倍双线性拉伸之后，帧里第 X 个像素被灰块盖住的比例：像素中心对应窗口坐标 u = (X + 0.5) / s - 0.5，
 * 夹到 [0, n - 1]，在相邻两个窗口像素之间线性插值（灰块所在的 [b0, b1) 为 1，其余为 0） */
static double
cap_st_stretch_cover(uint32_t X, double s, uint32_t n, int b0, int b1)
{
   double u = ((double)X + 0.5) / s - 0.5;
   double f;
   int i0, i1, c0, c1;

   if (u < 0.0) {
      u = 0.0;
   }
   if (u > (double)(n - 1u)) {
      u = (double)(n - 1u);
   }
   i0 = (int)floor(u);
   f = u - (double)i0;
   i1 = i0 + 1 < (int)n ? i0 + 1 : i0;
   c0 = i0 >= b0 && i0 < b1;
   c1 = i1 >= b0 && i1 < b1;
   return (double)c0 * (1.0 - f) + (double)c1 * f;
}

/* 正的规格化值换成半精度位型（就近舍入）；非正数与半精度表示不了的值写 0 */
static uint16_t
cap_st_to_half(double v)
{
   int e = 0;
   long q;
   int biased;

   if (!(v > 0.0)) {
      return 0u;
   }
   q = lround((frexp(v, &e) * 2.0 - 1.0) * 1024.0); /* v = (1 + q / 1024) * 2^(e - 1) */
   if (q == 1024L) {
      q = 0L;
      e++;
   }
   biased = e - 1 + 15;
   if (biased <= 0 || biased >= 31) {
      return 0u;
   }
   return (uint16_t)(((unsigned)biased << 10) | (unsigned)q);
}

/* FP16 帧：窗口里 lw x lh 的画面（底色 bg，(bx, by) 处 side x side 的灰块 blk，都是线性浮点值）按 s 倍双线性
 * 拉伸成 w x h。矩形灰块的双线性采样可分离成列覆盖率与行覆盖率之积。返回 0 表示内存不足 */
static int
cap_st_stretch_f16(uint8_t *buf, uint32_t pitch, uint32_t w, uint32_t h, uint32_t lw, uint32_t lh, double s,
                   double bg, double blk, int bx, int by, int side)
{
   double *cx = (double *)malloc((size_t)w * sizeof(*cx));
   uint16_t *full = (uint16_t *)malloc((size_t)w * sizeof(*full)); /* 行覆盖率为 1 的一行 */
   const uint16_t hbg = cap_st_to_half(bg);

   if (cx == NULL || full == NULL) {
      free(cx);
      free(full);
      return 0;
   }
   for (uint32_t x = 0; x < w; x++) {
      cx[x] = cap_st_stretch_cover(x, s, lw, bx, bx + side);
      full[x] = cap_st_to_half(bg + (blk - bg) * cx[x]);
   }
   for (uint32_t y = 0; y < h; y++) {
      const double cy = cap_st_stretch_cover(y, s, lh, by, by + side);
      uint16_t *row = (uint16_t *)(void *)(buf + (size_t)y * pitch);
      for (uint32_t x = 0; x < w; x++) {
         const uint16_t v = cy == 0.0 ? hbg : cy == 1.0 ? full[x] : cap_st_to_half(bg + (blk - bg) * cx[x] * cy);
         row[x * 4u + 0u] = v;
         row[x * 4u + 1u] = v;
         row[x * 4u + 2u] = v;
         row[x * 4u + 3u] = 0x3c00u;
      }
   }
   free(cx);
   free(full);
   return 1;
}

/* 按开发板的几何造一条序列：每 period_us 一帧、n 帧、首帧时刻 start_us，位置按 vkswap 的 mark_x（窗口像素），
 * 逐帧拉伸成 FP16 帧、按 g 的边长认灰块、按 g 的行程与速度计入。stale 非空时第 stale->from 帧换成第 stale->to
 * 帧的位置。*miss 是认不出灰块的帧数 */
static void
cap_st_dpi_seq(cap_track_run *tr, uint8_t *fd, uint32_t dpitch, const cap_track_geom *g, double s, int by,
               double period_us, uint32_t n, double start_us, const cap_st_stale *stale, uint32_t *miss)
{
   cap_track_scan sc;

   *miss = 0u;
   cap_track_init(tr, g->range_px, g->speed_px_s);
   for (uint32_t k = 0; k < n; k++) {
      const double t = start_us + (double)k * period_us;
      const uint32_t shown = stale != NULL && stale->from == k ? stale->to : k;
      const double t_shown = start_us + (double)shown * period_us;
      cap_st_stretch_f16(fd, dpitch, CAP_ST_DPI_W, CAP_ST_DPI_H, CAP_ST_TRACK_W, CAP_ST_TRACK_H, s, 0.5, 1.0,
                         (int)cap_st_mark_x(t_shown / 1000.0), by, (int)CAP_ST_TRACK_SIDE);
      cap_track_find_f16(fd, dpitch, CAP_ST_DPI_W, CAP_ST_DPI_H, g->side_px, &sc);
      if (!sc.found) {
         (*miss)++;
      }
      cap_track_add(tr, (int64_t)(t + 0.5), sc.found, sc.x);
   }
}

static int
cap_selftest(void)
{
   static const uint8_t bg[3] = { CAP_BG_R, CAP_BG_G, CAP_BG_B };
   static const uint8_t blk[3] = { CAP_BLOCK_R, CAP_BLOCK_G, CAP_BLOCK_B };
   const uint32_t w = 1920u, h = 1080u;
   const uint32_t pitch = w * 4u;
   const uint32_t u8_pitch = CAP_ST_TRACK_W * 4u;
   const uint32_t f16_pitch = CAP_ST_TRACK_W * 8u;
   uint8_t *buf;
   uint8_t *u8;
   uint8_t *f16;
   cap_expect scene;
   cap_frame f;
   cap_region r;
   cap_run run;
   const char *why = "";
   char detail[128];

   memset(&scene, 0, sizeof(scene));
   scene.scene = 1;
   scene.min_frames = 10u;

   buf = (uint8_t *)malloc((size_t)pitch * (size_t)h);
   u8 = (uint8_t *)malloc((size_t)u8_pitch * (size_t)CAP_ST_TRACK_H);
   f16 = (uint8_t *)malloc((size_t)f16_pitch * (size_t)CAP_ST_TRACK_H);
   if (buf == NULL || u8 == NULL || f16 == NULL) {
      printf("SELFTEST alloc FAIL out of memory\n");
      free(buf);
      free(u8);
      free(f16);
      return 1;
   }

   /* 1. 标准场景：1920x1080 全底色，方块在 (100,500) 48x48 */
   cap_fill(buf, pitch, w, h, bg, blk, 100, 500, 48);
   r.x = 0;
   r.y = 0;
   r.w = (int32_t)w;
   r.h = (int32_t)h;
   cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
   snprintf(detail, sizeof(detail), "verdict=%s block=%ld,%ld,%ld,%ld", cap_verdict_name(f.verdict), (long)f.block.x,
            (long)f.block.y, (long)f.block.w, (long)f.block.h);
   cap_st("scene-app", f.verdict == CAP_VERDICT_APP && f.block_found && f.block.x == 100 && f.block.y == 500 &&
                          f.block.w == 48 && f.block.h == 48, detail);

   /* 2. 底色取容许值的两端、方块取 0,204,178，仍 app */
   {
      static const uint8_t bg25[3] = { 25, 25, 30 };
      static const uint8_t bg27[3] = { 27, 27, 32 };
      static const uint8_t blk178[3] = { 0, 204, 178 };
      cap_fill(buf, pitch, w, h, bg25, blk178, 100, 500, 48);
      cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
      cap_st("bg-25-25-30", f.verdict == CAP_VERDICT_APP, cap_verdict_name(f.verdict));
      cap_fill(buf, pitch, w, h, bg27, blk178, 100, 500, 48);
      cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
      cap_st("bg-27-27-32", f.verdict == CAP_VERDICT_APP, cap_verdict_name(f.verdict));
   }

   /* 3. 底色差 5（31,31,36，超出容许 4）不是 app */
   {
      static const uint8_t bg31[3] = { 31, 31, 36 };
      cap_fill(buf, pitch, w, h, bg31, blk, 100, 500, 48);
      cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
      cap_st("bg-31-31-36-not-app", f.verdict != CAP_VERDICT_APP, cap_verdict_name(f.verdict));
   }

   /* 4. 全 0 与全 4,4,4 是 black；全 5,5,5 不是 */
   {
      static const uint8_t c0[3] = { 0, 0, 0 };
      static const uint8_t c4[3] = { 4, 4, 4 };
      static const uint8_t c5[3] = { 5, 5, 5 };
      cap_fill(buf, pitch, w, h, c0, c0, 0, 0, 0);
      cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
      cap_st("all-zero-black", f.verdict == CAP_VERDICT_BLACK, cap_verdict_name(f.verdict));
      cap_fill(buf, pitch, w, h, c4, c4, 0, 0, 0);
      cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
      cap_st("all-4-black", f.verdict == CAP_VERDICT_BLACK, cap_verdict_name(f.verdict));
      cap_fill(buf, pitch, w, h, c5, c5, 0, 0, 0);
      cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
      cap_st("all-5-not-black", f.verdict != CAP_VERDICT_BLACK, cap_verdict_name(f.verdict));
   }

   /* 5. 桌面色 0,120,215 占满：stale */
   {
      static const uint8_t deskc[3] = { 0, 120, 215 };
      cap_fill(buf, pitch, w, h, deskc, deskc, 0, 0, 0);
      cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
      cap_st("desktop-color-stale", f.verdict == CAP_VERDICT_STALE, cap_verdict_name(f.verdict));
   }

   /* 6. 方块 24x24 与 80x80 不是 app */
   cap_fill(buf, pitch, w, h, bg, blk, 100, 500, 24);
   cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
   cap_st("block-24-not-app", f.verdict != CAP_VERDICT_APP, cap_verdict_name(f.verdict));
   cap_fill(buf, pitch, w, h, bg, blk, 100, 500, 80);
   cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
   cap_st("block-80-not-app", f.verdict != CAP_VERDICT_APP, cap_verdict_name(f.verdict));

   /* 7. 判读区域：方块在区域外不是 app；区域部分超出帧裁剪后照判；区域全在帧外是 other */
   cap_fill(buf, pitch, w, h, bg, blk, 100, 500, 48);
   r.x = 480;
   r.y = 270;
   r.w = 960;
   r.h = 540;
   cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
   cap_st("block-outside-region-not-app", f.verdict != CAP_VERDICT_APP, cap_verdict_name(f.verdict));
   r.x = -100;
   r.y = 400;
   r.w = 1100;
   r.h = 300;
   cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
   snprintf(detail, sizeof(detail), "verdict=%s block=%ld,%ld,%ld,%ld", cap_verdict_name(f.verdict), (long)f.block.x,
            (long)f.block.y, (long)f.block.w, (long)f.block.h);
   cap_st("region-clipped-app", f.verdict == CAP_VERDICT_APP && f.block.x == 100 && f.block.y == 500, detail);
   r.x = 5000;
   r.y = 5000;
   r.w = 100;
   r.h = 100;
   cap_judge_frame(buf, pitch, w, h, &r, &scene, &f);
   cap_st("region-outside-other", f.verdict == CAP_VERDICT_OTHER && f.reason != NULL &&
                                     strcmp(f.reason, "judge region lies outside the frame") == 0,
          f.reason ? f.reason : "");

   /* 8. 行距大于宽 x 4（1920 宽、行距 7936）：结果与紧凑行距相同 */
   {
      const uint32_t wide_pitch = 7936u;
      uint8_t *wide = (uint8_t *)malloc((size_t)wide_pitch * (size_t)h);
      if (wide != NULL) {
         cap_fill(wide, wide_pitch, w, h, bg, blk, 100, 500, 48);
         r.x = 0;
         r.y = 0;
         r.w = (int32_t)w;
         r.h = (int32_t)h;
         cap_judge_frame(wide, wide_pitch, w, h, &r, &scene, &f);
         cap_st("wide-pitch-app", f.verdict == CAP_VERDICT_APP && f.block_found && f.block.x == 100 && f.block.y == 500,
                cap_verdict_name(f.verdict));
         free(wide);
      } else {
         cap_st("wide-pitch-app", 0, "out of memory");
      }
   }

   /* 9. 汇总：10 帧中 9 app 1 other 不满足 95%；20 帧 19 app 通过；含 1 帧 black 失败；9 帧太少 */
   {
      cap_run_init(&run, 10u, 1);
      for (int i = 0; i < 10; i++) {
         cap_run_add(&run, i == 0 ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      cap_st("run-9of10-fail", cap_run_verdict(&run, &why) == 0 && strcmp(why, "app frames below 95%") == 0, why);

      cap_run_init(&run, 10u, 1);
      for (int i = 0; i < 20; i++) {
         cap_run_add(&run, i == 0 ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      cap_st("run-19of20-pass", cap_run_verdict(&run, &why) == 1, why);

      cap_run_init(&run, 10u, 1);
      for (int i = 0; i < 12; i++) {
         cap_run_add(&run, i == 0 ? CAP_VERDICT_BLACK : CAP_VERDICT_APP);
      }
      cap_st("run-black-fail", cap_run_verdict(&run, &why) == 0 && strcmp(why, "black frames present") == 0, why);

      cap_run_init(&run, 10u, 1);
      for (int i = 0; i < 9; i++) {
         cap_run_add(&run, CAP_VERDICT_APP);
      }
      cap_st("run-too-few-fail", cap_run_verdict(&run, &why) == 0 && strcmp(why, "too few frames") == 0, why);

      /* 期望为桌面：不判 app 占比，只判帧数与黑帧 */
      cap_run_init(&run, 10u, 0);
      for (int i = 0; i < 10; i++) {
         cap_run_add(&run, CAP_VERDICT_OTHER);
      }
      cap_st("run-desktop-pass", cap_run_verdict(&run, &why) == 1, why);
   }

   /* 10. 真实输入：SDK 的"桌面图像没有更新"取值。LastPresentTime 与 AccumulatedFrames 都为 0 时
    * 这一帧只有指针更新，不进判读；两个字段各为 0 一次也各不判 */
   cap_st("frame-info-no-update", cap_frame_updated(0u, 0u) == 0, "LastPresentTime=0 AccumulatedFrames=0");
   cap_st("frame-info-last-present-zero", cap_frame_updated(0u, 1u) == 0, "LastPresentTime=0 AccumulatedFrames=1");
   cap_st("frame-info-accumulated-zero", cap_frame_updated(1234567u, 0u) == 0, "LastPresentTime=1234567 AccumulatedFrames=0");
   cap_st("frame-info-updated", cap_frame_updated(1234567u, 1u) == 1, "LastPresentTime=1234567 AccumulatedFrames=1");

   /* 11. -track 判回退的九个用例。R = 480 - 48 = 432，速度 240 像素/秒（理想 60 Hz 时一帧约 4 像素），
    * 位置按 vkswap.c 的 mark_x 生成；期望值由同一套规则算出 */
   {
      cap_track_run tr;
      const char *why2 = "";
      static const cap_st_stale s100_98[] = { { 100u, 98u } };
      static const cap_st_stale s100_97[] = { { 100u, 97u } };
      static const cap_st_stale s108_106[] = { { 108u, 106u } };
      static const cap_st_stale s100_200[] = { { 100u, 98u }, { 200u, 198u } };
      const double f60 = 1000000.0 / 60.0;

      cap_st_track_seq(&tr, f60, 480u, 0.0, NULL, 0, 0u);
      snprintf(detail, sizeof(detail), "frames=%u valid=%u turns=%u backsteps=%u stalls=%u", tr.frames, tr.valid,
               tr.turns, tr.backsteps, tr.stalls);
      cap_st("track-ideal-60hz-8s",
             tr.frames == 480u && tr.valid == 480u && tr.noblock == 0u && tr.stalls == 0u && tr.turns == 4u &&
                tr.backsteps == 0u && cap_track_verdict(&tr, 10u, &why2) == 1,
             detail);

      /* 第 100 帧换成第 98 帧的位置（392，前一帧 396）：回退 4 像素，时刻 100/60 s 取整 1666667 */
      cap_st_track_seq(&tr, f60, 480u, 0.0, s100_98, 1, 0u);
      snprintf(detail, sizeof(detail), "backsteps=%u max_back_px=%u first_back_us=%lld", tr.backsteps,
               tr.max_back_px, (long long)tr.first_back_us);
      cap_st("track-stale-k100-shows-k98",
             tr.backsteps == 1u && tr.max_back_px == 4u && tr.first_back_us == 1666667 && tr.turns == 4u, detail);

      /* 第 100 帧换成第 97 帧：回退 8 像素 */
      cap_st_track_seq(&tr, f60, 480u, 0.0, s100_97, 1, 0u);
      snprintf(detail, sizeof(detail), "backsteps=%u max_back_px=%u", tr.backsteps, tr.max_back_px);
      cap_st("track-stale-k100-shows-k97", tr.backsteps == 1u && tr.max_back_px == 8u, detail);

      /* 端点附近（第 108 帧，端点 432）的旧帧：它先满足折返的端点条件，下一帧回到原方向（第 109
       * 帧 428）时第 8 条撤回折返、按第 108 帧改记一次回退，时刻取第 108 帧的 1800000 */
      cap_st_track_seq(&tr, f60, 480u, 0.0, s108_106, 1, 0u);
      snprintf(detail, sizeof(detail), "backsteps=%u max_back_px=%u turns=%u first_back_us=%lld", tr.backsteps,
               tr.max_back_px, tr.turns, (long long)tr.first_back_us);
      cap_st("track-stale-near-edge-k108-shows-k106",
             tr.backsteps == 1u && tr.max_back_px == 4u && tr.turns == 4u && tr.first_back_us == 1800000, detail);

      /* 板上时间线的形状（hdr10、R=648、v=360、60 Hz）：折返前 638、639，之后 633、627、621。
       * 633 离端点 9 像素、超过余量 8，先判回退；627 仍是反向，第 7 条撤回这次回退、改计折返；
       * 621 在新方向上正常。汇总为 1 次折返、0 次回退。 */
      {
         static const int32_t board_x[5] = { 638, 639, 633, 627, 621 };
         uint32_t k;

         cap_track_init(&tr, 648u, 360.0);
         for (k = 0; k < 5u; k++) {
            cap_track_add(&tr, (int64_t)(1000000.0 / 60.0 * (double)k + 0.5), 1, board_x[k]);
         }
         snprintf(detail, sizeof(detail), "turns=%u backsteps=%u max_back_px=%u", tr.turns, tr.backsteps,
                  tr.max_back_px);
         cap_st("track-board-late-turn", tr.turns == 1u && tr.backsteps == 0u && tr.max_back_px == 0u, detail);
      }

      /* 两处旧帧 */
      cap_st_track_seq(&tr, f60, 480u, 0.0, s100_200, 2, 0u);
      snprintf(detail, sizeof(detail), "backsteps=%u", tr.backsteps);
      cap_st("track-two-stale-k100-k200", tr.backsteps == 2u, detail);

      /* 每 100 ms 一帧、80 帧 */
      cap_st_track_seq(&tr, 100000.0, 80u, 0.0, NULL, 0, 0u);
      snprintf(detail, sizeof(detail), "frames=%u turns=%u backsteps=%u", tr.frames, tr.turns, tr.backsteps);
      cap_st("track-sub-100ms-8s", tr.frames == 80u && tr.turns == 4u && tr.backsteps == 0u, detail);

      /* 每 70 ms 一帧、115 帧 */
      cap_st_track_seq(&tr, 70000.0, 115u, 0.0, NULL, 0, 0u);
      snprintf(detail, sizeof(detail), "frames=%u turns=%u backsteps=%u", tr.frames, tr.turns, tr.backsteps);
      cap_st("track-sub-70ms-8s", tr.frames == 115u && tr.turns == 4u && tr.backsteps == 0u, detail);

      /* 每 33.333 ms 一帧、从 250 ms 起、240 帧，首个位置 60 */
      cap_st_track_seq(&tr, 33333.0, 240u, 250000.0, NULL, 0, 0u);
      snprintf(detail, sizeof(detail), "frames=%u turns=%u backsteps=%u first_x=%ld", tr.frames, tr.turns,
               tr.backsteps, (long)tr.prev_x);
      cap_st("track-sub-33ms-start-250ms",
             tr.frames == 240u && tr.turns == 4u && tr.backsteps == 0u && cap_st_mark_x(250.0) == 60u, detail);

      /* 每 10 帧有一帧认不出灰块：认出 432 帧、48 帧 noblock */
      cap_st_track_seq(&tr, f60, 480u, 0.0, NULL, 0, 10u);
      snprintf(detail, sizeof(detail), "valid=%u noblock=%u backsteps=%u", tr.valid, tr.noblock, tr.backsteps);
      cap_st("track-noblock-every-10th",
             tr.valid == 432u && tr.noblock == 48u && tr.backsteps == 0u && tr.turns == 4u, detail);
   }

   /* 12. 认灰块：8 位帧底色 64、灰块 144（vkswap 的 SDR 取值 0x40 与 0x90），灰块在 0、200、432 */
   {
      static const int xs[3] = { 0, 200, (int)CAP_ST_TRACK_RANGE };
      for (int i = 0; i < 3; i++) {
         cap_track_scan s;
         char name[64];
         cap_st_cols_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x40u, 0x90u, xs[i], (int)CAP_ST_TRACK_SIDE);
         cap_track_find_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
         snprintf(name, sizeof(name), "track-find-u8-x%d", xs[i]);
         snprintf(detail, sizeof(detail), "found=%d x=%ld reason=%s bg=%.0f peak=%.0f", s.found, (long)s.x,
                  cap_track_reason_name(s.reason), s.bg, s.peak);
         cap_st(name, s.found == 1 && s.x == xs[i], detail);
      }
   }

   /* 13. 认灰块：FP16 帧底色 0.5、灰块 1.0（scRGB 取值），同样三处 */
   {
      static const int xs[3] = { 0, 200, (int)CAP_ST_TRACK_RANGE };
      for (int i = 0; i < 3; i++) {
         cap_track_scan s;
         char name[64];
         cap_st_cols_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x3800u, 0x3c00u, xs[i],
                         (int)CAP_ST_TRACK_SIDE);
         cap_track_find_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
         snprintf(name, sizeof(name), "track-find-f16-x%d", xs[i]);
         snprintf(detail, sizeof(detail), "found=%d x=%ld reason=%s bg=%.2f peak=%.2f", s.found, (long)s.x,
                  cap_track_reason_name(s.reason), s.bg, s.peak);
         cap_st(name, s.found == 1 && s.x == xs[i], detail);
      }
   }

   /* 14. 对比不足：8 位帧列值之差 11 判 noblock、12 能认出；FP16 帧比值 1.49 判 noblock、1.50 能认出 */
   {
      cap_track_scan s;

      cap_st_delta_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x40u, 200, (int)CAP_ST_TRACK_SIDE, 11);
      cap_track_find_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
      snprintf(detail, sizeof(detail), "found=%d reason=%s peak-bg=%.0f", s.found, cap_track_reason_name(s.reason),
               s.peak - s.bg);
      cap_st("track-contrast-u8-11-noblock", s.found == 0 && s.reason == CAP_TRACK_R_NO_CONTRAST, detail);

      cap_st_delta_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x40u, 200, (int)CAP_ST_TRACK_SIDE, 12);
      cap_track_find_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
      snprintf(detail, sizeof(detail), "found=%d x=%ld reason=%s peak-bg=%.0f", s.found, (long)s.x,
               cap_track_reason_name(s.reason), s.peak - s.bg);
      cap_st("track-contrast-u8-12-found", s.found == 1 && s.x == 200, detail);

      /* 0.7451171875 = 1.49 x 0.5（半精度位型 0x39f6），0.75 = 1.5 x 0.5（0x3a00） */
      cap_st_cols_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x3800u, 0x39f6u, 200,
                      (int)CAP_ST_TRACK_SIDE);
      cap_track_find_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
      snprintf(detail, sizeof(detail), "found=%d reason=%s peak/bg=%.4f", s.found,
               cap_track_reason_name(s.reason), s.bg > 0.0 ? s.peak / s.bg : 0.0);
      cap_st("track-contrast-f16-1.49-noblock", s.found == 0 && s.reason == CAP_TRACK_R_NO_CONTRAST, detail);

      cap_st_cols_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x3800u, 0x3a00u, 200,
                      (int)CAP_ST_TRACK_SIDE);
      cap_track_find_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
      snprintf(detail, sizeof(detail), "found=%d x=%ld reason=%s peak/bg=%.4f", s.found, (long)s.x,
               cap_track_reason_name(s.reason), s.bg > 0.0 ? s.peak / s.bg : 0.0);
      cap_st("track-contrast-f16-1.50-found", s.found == 1 && s.x == 200, detail);
   }

   /* 15. 两段、段宽 39 与 57 */
   {
      cap_track_scan s;

      cap_st_cols_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x40u, 0x90u, 0, 0);
      for (int i = 0; i < 2; i++) {
         const int bx = i == 0 ? 100 : 300;
         for (uint32_t y = 0; y < CAP_ST_TRACK_H; y++) {
            uint8_t *row = u8 + (size_t)y * u8_pitch;
            for (int x = bx; x < bx + (int)CAP_ST_TRACK_SIDE; x++) {
               memset(row + (size_t)x * 4u, 0x90, 3u);
            }
         }
      }
      cap_track_find_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
      cap_st("track-several-runs-noblock", s.found == 0 && s.reason == CAP_TRACK_R_SEVERAL_RUNS,
             cap_track_reason_name(s.reason));

      cap_st_cols_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x40u, 0x90u, 200, 39);
      cap_track_find_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
      snprintf(detail, sizeof(detail), "found=%d reason=%s run_width=%u", s.found, cap_track_reason_name(s.reason),
               s.run_width);
      cap_st("track-width-39-noblock",
             s.found == 0 && s.reason == CAP_TRACK_R_WIDTH && s.run_width == 39u, detail);

      cap_st_cols_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x40u, 0x90u, 200, 57);
      cap_track_find_u8(u8, u8_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
      snprintf(detail, sizeof(detail), "found=%d reason=%s run_width=%u", s.found, cap_track_reason_name(s.reason),
               s.run_width);
      cap_st("track-width-57-noblock",
             s.found == 0 && s.reason == CAP_TRACK_R_WIDTH && s.run_width == 57u, detail);
   }

   /* 16. FP16 的非数与负值按 0：带内的非数、负值与无穷不改变灰块的位置；整帧非数时认不出 */
   {
      cap_track_scan s;
      const uint32_t row0 = (CAP_ST_TRACK_H - CAP_ST_TRACK_SIDE) / 2u + CAP_ST_TRACK_SIDE / 4u;
      uint8_t *row;

      cap_st_cols_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x3800u, 0x3c00u, 200,
                      (int)CAP_ST_TRACK_SIDE);
      row = f16 + (size_t)row0 * f16_pitch;
      ((uint16_t *)(void *)(row + 0u))[0] = 0x7e00u;      /* 非数 */
      ((uint16_t *)(void *)(row + 8u))[0] = 0xbc00u;      /* -1.0 */
      ((uint16_t *)(void *)(row + (size_t)(CAP_ST_TRACK_W - 1u) * 8u))[1] = 0x7c00u; /* +无穷 */
      cap_track_find_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
      snprintf(detail, sizeof(detail), "found=%d x=%ld reason=%s", s.found, (long)s.x,
               cap_track_reason_name(s.reason));
      if (s.found != 1 || s.x != 200) {
         cap_st("track-f16-nan-negative", 0, detail);
      } else {
         cap_st_cols_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, 0x7e00u, 0x7e00u, 0, 0);
         cap_track_find_f16(f16, f16_pitch, CAP_ST_TRACK_W, CAP_ST_TRACK_H, CAP_ST_TRACK_SIDE, &s);
         snprintf(detail, sizeof(detail), "all-NaN found=%d reason=%s", s.found,
                  cap_track_reason_name(s.reason));
         cap_st("track-f16-nan-negative", s.found == 0 && s.reason == CAP_TRACK_R_NO_RUN, detail);
      }
   }

   /* 17. DPI 拉伸。开发板实测三步都是 TEST cap_track FAIL … noblock=<全部>
    * format=R16G16B16A16_FLOAT reason=no block in any frame，逐帧 reason=width 71 或 72：Pixio 4K 缩放 150%，
    * vkswap 不感知 DPI，dwm 把 480x270 的客户区拉伸成 720x405，灰块 48 变 72。帧按这套几何造（scRGB 底色 0.5、
    * 灰块 1.0，双线性 1.5 倍）。-side 48 不换算时段宽 72 判 noblock（板上的读数）；按 144 / 96 换成 72 像素、
    * 360 像素/秒、R = 648 之后逐帧认出，8 秒的序列 4 次折返、没有回退 */
   {
      const uint32_t dpitch = CAP_ST_DPI_W * 8u;
      uint8_t *fd = (uint8_t *)malloc((size_t)dpitch * (size_t)CAP_ST_DPI_H);
      const double s = (double)CAP_ST_DPI_MON / (double)CAP_ST_DPI_WIN;
      const int by = (int)(CAP_ST_TRACK_H - CAP_ST_TRACK_SIDE) / 2; /* vkswap 把灰块放在 (h - side) / 2 */
      cap_track_geom g, g100, gna;
      int ok;

      ok = cap_track_scale_geom(CAP_ST_TRACK_SIDE, 240.0, CAP_ST_DPI_WIN, CAP_ST_DPI_MON, CAP_ST_DPI_W, CAP_ST_DPI_H,
                                &g);
      snprintf(detail, sizeof(detail), "ok=%d scale=%.3f side=%u speed=%.1f range=%u", ok, g.scale, g.side_px,
               g.speed_px_s, g.range_px);
      cap_st("track-dpi150-geom",
             ok == 1 && g.side_px == 72u && g.speed_px_s == 360.0 && g.range_px == 648u, detail);
      ok = cap_track_scale_geom(CAP_ST_TRACK_SIDE, 240.0, 96u, 96u, CAP_ST_TRACK_W, CAP_ST_TRACK_H, &g100) &&
           cap_track_scale_geom(CAP_ST_TRACK_SIDE, 240.0, 0u, 144u, CAP_ST_TRACK_W, CAP_ST_TRACK_H, &gna);
      snprintf(detail, sizeof(detail), "100%%: side=%u speed=%.1f range=%u; dpi n/a: side=%u range=%u", g100.side_px,
               g100.speed_px_s, g100.range_px, gna.side_px, gna.range_px);
      cap_st("track-dpi100-and-unknown-geom",
             ok == 1 && g100.side_px == 48u && g100.speed_px_s == 240.0 && g100.range_px == CAP_ST_TRACK_RANGE &&
                gna.side_px == 48u && gna.range_px == CAP_ST_TRACK_RANGE,
             detail);

      if (fd == NULL) {
         cap_st("track-dpi150-f16", 0, "out of memory");
      } else {
         static const int xs[3] = { 0, 200, (int)CAP_ST_TRACK_RANGE };
         cap_track_scan sc;

         /* 板上的读数：不换算的 -side 48 认不出，段宽 72 */
         cap_st_stretch_f16(fd, dpitch, CAP_ST_DPI_W, CAP_ST_DPI_H, CAP_ST_TRACK_W, CAP_ST_TRACK_H, s, 0.5, 1.0, 200,
                            by, (int)CAP_ST_TRACK_SIDE);
         cap_track_find_f16(fd, dpitch, CAP_ST_DPI_W, CAP_ST_DPI_H, CAP_ST_TRACK_SIDE, &sc);
         snprintf(detail, sizeof(detail), "found=%d reason=%s run_width=%u", sc.found, cap_track_reason_name(sc.reason),
                  sc.run_width);
         cap_st("track-dpi150-f16-unscaled-width72",
                sc.found == 0 && sc.reason == CAP_TRACK_R_WIDTH && sc.run_width == 72u, detail);

         /* 换算之后：窗口里 0、200、432 在帧里是 0、300、648 */
         for (int i = 0; i < 3; i++) {
            char name[64];
            cap_st_stretch_f16(fd, dpitch, CAP_ST_DPI_W, CAP_ST_DPI_H, CAP_ST_TRACK_W, CAP_ST_TRACK_H, s, 0.5, 1.0,
                               xs[i], by, (int)CAP_ST_TRACK_SIDE);
            cap_track_find_f16(fd, dpitch, CAP_ST_DPI_W, CAP_ST_DPI_H, g.side_px, &sc);
            snprintf(name, sizeof(name), "track-dpi150-f16-x%d", xs[i]);
            snprintf(detail, sizeof(detail), "found=%d x=%ld reason=%s run_width=%u side=%u", sc.found, (long)sc.x,
                     cap_track_reason_name(sc.reason), sc.run_width, g.side_px);
            cap_st(name, sc.found == 1 && sc.x == xs[i] * 3 / 2, detail);
         }

         /* 每 33.333 ms 一帧、从 250 ms 起、240 帧（8 秒）：4 次折返、没有回退，判 PASS */
         {
            cap_track_run tr;
            const char *why2 = "";
            uint32_t miss = 0u;

            cap_st_dpi_seq(&tr, fd, dpitch, &g, s, by, 33333.0, 240u, 250000.0, NULL, &miss);
            snprintf(detail, sizeof(detail), "frames=%u valid=%u noblock=%u turns=%u backsteps=%u max_back_px=%u",
                     tr.frames, tr.valid, tr.noblock, tr.turns, tr.backsteps, tr.max_back_px);
            cap_st("track-dpi150-f16-seq-33ms",
                   miss == 0u && tr.valid == 240u && tr.turns == 4u && tr.backsteps == 0u &&
                      cap_track_verdict(&tr, 10u, &why2) == 1,
                   detail);
         }

         /* 同一序列第 30 帧显示第 28 帧（本单要量的回退）：窗口里 291 → 283 退 8 像素，帧里 437 → 425 退 12 像素，
          * 时刻 250000 + 30 x 33333 = 1249990 */
         {
            static const cap_st_stale s30_28 = { 30u, 28u };
            cap_track_run tr;
            const char *why2 = "";
            uint32_t miss = 0u;
            int pass;

            cap_st_dpi_seq(&tr, fd, dpitch, &g, s, by, 33333.0, 240u, 250000.0, &s30_28, &miss);
            pass = cap_track_verdict(&tr, 10u, &why2);
            snprintf(detail, sizeof(detail), "valid=%u backsteps=%u max_back_px=%u first_back_us=%lld turns=%u why=%s",
                     tr.valid, tr.backsteps, tr.max_back_px, (long long)tr.first_back_us, tr.turns, why2);
            cap_st("track-dpi150-f16-stale-k30-shows-k28",
                   miss == 0u && tr.valid == 240u && tr.backsteps == 1u && tr.max_back_px == 12u &&
                      tr.first_back_us == 1249990 && tr.turns == 4u && pass == 0,
                   detail);
         }
         free(fd);
      }
   }

   /* 18. 内容时差。开发板实测（Pixio 4K 150%，R = 648、360 像素/秒）三步都是
    * TEST cap_track FAIL … max_back_px=6 reason=backsteps。逐帧行按"位置 = 360 x (qpc_us - 常数)"拟合：back 帧与
    * stall 帧都落在同一条线上（偏差 ≤ 1 像素），它们前一帧超前 12 像素（两帧）。真实读数三组：
    *   scRGB n=87、90、91、92：(2271210876, 540)、(2271260985, 558)、(2271278191, 576)、(2271294457, 570)：
    *     第 87、90 两帧定方向，第 91 帧 17.2 ms 跳前 18 像素（lag 约 -33 ms），第 92 帧 16.3 ms 回退 6 像素
    *     （lag 约 33 ms）；
    *   HDR10 n=28、31、32：(2295160387, 93)、(2295210139, 123)、(2295243434, 123)：第 31 帧超前两帧，
    *     第 32 帧与它相隔 33.3 ms、位置相同，计 stall（lag 约 33 ms）。
    * 另按同一套几何造两条"缓冲两帧之后的内容提前出现"的序列：60 Hz 取帧判回退 6 像素；30 Hz 取帧同一事件只计 stall、
    * 判 PASS，lag 仍约 33 ms（判据对取帧率的局限，汇总的 lag 行把它写出来）。 */
   {
      cap_track_run tr;
      const char *why2 = "";
      char lag[256];
      int v1, v2, v3;
      double l91;

      /* 纯函数：匀速 0、停住等于间隔、回退加 |d| / v，方向为负时同样 */
      {
         const double a = cap_track_lag_ms(0, 100, 16667, 106, 1, 360.0);
         const double b = cap_track_lag_ms(0, 100, 33333, 100, 1, 360.0);
         const double c2 = cap_track_lag_ms(0, 100, 16667, 94, 1, 360.0);
         const double d2 = cap_track_lag_ms(0, 100, 16667, 106, -1, 360.0);
         const double e = cap_track_lag_ms(0, 100, 16667, 106, 0, 0.0);
         snprintf(detail, sizeof(detail), "uniform=%.2f stall=%.2f back=%.2f back-left=%.2f no-speed=%.2f", a, b, c2,
                  d2, e);
         cap_st("track-lag-fn",
                a > -0.05 && a < 0.05 && b > 33.3 && b < 33.4 && c2 > 33.3 && c2 < 33.4 && d2 > 33.3 && d2 < 33.4 &&
                   e == 0.0,
                detail);
      }

      cap_track_init(&tr, 648u, 360.0);
      cap_track_add(&tr, 2271210876, 1, 540);
      v1 = cap_track_add(&tr, 2271260985, 1, 558);
      v2 = cap_track_add(&tr, 2271278191, 1, 576);
      l91 = tr.last_lag_ms;
      v3 = cap_track_add(&tr, 2271294457, 1, 570);
      snprintf(detail, sizeof(detail),
               "verdicts=%s,%s,%s backsteps=%u max_back_px=%u first_back_us=%lld lag91=%.1f lag92=%.1f prev=%ld@%lld",
               cap_track_verdict_name(v1), cap_track_verdict_name(v2), cap_track_verdict_name(v3), tr.backsteps,
               tr.max_back_px, (long long)tr.first_back_us, l91, tr.last_lag_ms, (long)tr.last_prev_x,
               (long long)tr.last_prev_us);
      cap_st("track-board-1239-scrgb-n90-92",
             v1 == CAP_TRACK_V_OK && v2 == CAP_TRACK_V_OK && v3 == CAP_TRACK_V_BACK && tr.backsteps == 1u &&
                tr.max_back_px == 6u && tr.first_back_us == 2271294457 && tr.last_has_prev && tr.last_prev_x == 576 &&
                tr.last_prev_us == 2271278191 && tr.last_has_lag && tr.last_lag_ms > 31.0 && tr.last_lag_ms < 35.0 &&
                l91 > -36.0 && l91 < -30.0 && tr.back_lag_min_ms == tr.last_lag_ms &&
                tr.back_lag_max_ms == tr.last_lag_ms && cap_track_verdict(&tr, 1u, &why2) == 0,
             detail);

      cap_track_init(&tr, 648u, 360.0);
      v1 = cap_track_add(&tr, 2295160387, 1, 93);
      v2 = cap_track_add(&tr, 2295210139, 1, 123);
      v3 = cap_track_add(&tr, 2295243434, 1, 123);
      cap_track_format_lag(&tr, lag, sizeof(lag));
      snprintf(detail, sizeof(detail), "verdicts=%s,%s,%s stalls=%u backsteps=%u lag=%.1f | %s",
               cap_track_verdict_name(v1), cap_track_verdict_name(v2), cap_track_verdict_name(v3), tr.stalls,
               tr.backsteps, tr.last_lag_ms, lag);
      cap_st("track-board-1239-hdr10-n28-32-stall",
             v1 == CAP_TRACK_V_OK && v2 == CAP_TRACK_V_OK && v3 == CAP_TRACK_V_STALL && tr.stalls == 1u &&
                tr.backsteps == 0u && tr.last_lag_ms > 33.0 && tr.last_lag_ms < 33.6 &&
                strcmp(lag, "capprobe track lag back=0 back_lag_ms=- stall=1 stall_lag_ms=33.3..33.3 "
                            "interval_avg_ms=41.5 interval_max_ms=49.8") == 0,
             detail);

      /* 模型：每 16.667 ms 一帧、位置 75 + 6k（帧里的像素），第 10 帧显示第 12 帧的内容 */
      {
         uint32_t backs60, stalls60, backs30, stalls30;
         double lag60 = 0.0, lag30 = 0.0;
         int pass30;

         cap_track_init(&tr, 648u, 360.0);
         for (uint32_t k = 0; k < 60u; k++) {
            const uint32_t shown = k == 10u ? 12u : k;
            cap_track_add(&tr, (int64_t)(1000000.0 + (double)k * 1000000.0 / 60.0 + 0.5), 1,
                          (int32_t)(75u + 6u * shown));
         }
         backs60 = tr.backsteps;
         stalls60 = tr.stalls;
         lag60 = tr.back_lag_max_ms;
         snprintf(detail, sizeof(detail), "backsteps=%u max_back_px=%u stalls=%u back_lag=%.1f..%.1f", backs60,
                  tr.max_back_px, stalls60, tr.back_lag_min_ms, lag60);
         cap_st("track-ring2-ahead-60hz-back6",
                backs60 == 1u && tr.max_back_px == 6u && stalls60 == 0u && tr.back_lag_min_ms > 33.0 &&
                   lag60 < 33.6,
                detail);

         /* 同一画面每隔一帧取一次（30 Hz）：第 10 帧（超前两帧）之后取到的是第 12 帧，位置相同 */
         cap_track_init(&tr, 648u, 360.0);
         for (uint32_t k = 0; k < 60u; k += 2u) {
            const uint32_t shown = k == 10u ? 12u : k;
            cap_track_add(&tr, (int64_t)(1000000.0 + (double)k * 1000000.0 / 60.0 + 0.5), 1,
                          (int32_t)(75u + 6u * shown));
         }
         backs30 = tr.backsteps;
         stalls30 = tr.stalls;
         lag30 = tr.stall_lag_max_ms;
         pass30 = cap_track_verdict(&tr, 10u, &why2);
         cap_track_format_lag(&tr, lag, sizeof(lag));
         snprintf(detail, sizeof(detail), "backsteps=%u stalls=%u stall_lag=%.1f pass=%d | %s", backs30, stalls30,
                  lag30, pass30, lag);
         cap_st("track-ring2-ahead-30hz-shows-as-stall",
                backs30 == 0u && stalls30 == 1u && tr.stall_lag_min_ms > 33.0 && lag30 < 33.6 && pass30 == 1 &&
                   strstr(lag, " stall=1 stall_lag_ms=33.3..33.3 ") != NULL,
                detail);
      }

      /* 晚认出的折返（cap_track.h 第 7 条）。开发板实测 hdr10：折返点在 639 与 633 两次截图之间，
       * 之后 627、621；621 之后的 627 是往左走时的一帧旧帧（真回退），614 是往右走时的真回退，566 只用来定方向。只用第 6 条时 633 起
       * 往左的每一帧都判回退。 */
      {
         static const struct {
            int64_t t;
            int32_t x;
         } seq[] = {
            { 91935645106, 566 }, { 91935762189, 620 }, { 91935778566, 614 }, { 91935813886, 638 }, { 91935845331, 638 },
            { 91935862829, 639 }, { 91935879280, 633 }, { 91935896225, 627 }, { 91935912801, 621 },
            { 91935929493, 627 }, { 91935961432, 615 }, { 91935979211, 597 }, { 91935995808, 591 },
            { 91936013027, 585 },
         };
         int v[sizeof(seq) / sizeof(seq[0])];
         char vs[160];
         size_t used = 0;

         cap_track_init(&tr, 648u, 360.0);
         for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
            v[i] = cap_track_add(&tr, seq[i].t, 1, seq[i].x);
            used += (size_t)snprintf(vs + used, sizeof(vs) - used, "%s%c", cap_track_verdict_name(v[i]),
                                     i + 1 < sizeof(seq) / sizeof(seq[0]) ? ',' : ' ');
         }
         snprintf(detail, sizeof(detail), "%sbacksteps=%u turns=%u max_back_px=%u first_back_us=%lld dir=%d", vs,
                  tr.backsteps, tr.turns, tr.max_back_px, (long long)tr.first_back_us, tr.dir);
         cap_st("track-board-1331-hdr10-late-turn",
                v[2] == CAP_TRACK_V_BACK && v[6] == CAP_TRACK_V_BACK && v[7] == CAP_TRACK_V_TURN &&
                   v[8] == CAP_TRACK_V_OK && v[9] == CAP_TRACK_V_BACK && v[10] == CAP_TRACK_V_OK &&
                   v[13] == CAP_TRACK_V_OK && tr.backsteps == 2u && tr.turns == 1u && tr.max_back_px == 6u &&
                   tr.first_back_us == 91935778566 && tr.dir == -1,
                detail);

         /* 设想值：离端点不到两倍余量的一帧旧帧，下一帧回到原方向：回退成立；之后到端点照常折返 */
         cap_track_init(&tr, 648u, 360.0);
         for (uint32_t k = 0; k < 6u; k++) {
            static const int32_t xs[6] = { 624, 630, 636, 630, 642, 648 };
            cap_track_add(&tr, (int64_t)(1000000.0 + (double)k * 1000000.0 / 60.0 + 0.5), 1, xs[k]);
         }
         v[0] = cap_track_add(&tr, (int64_t)(1000000.0 + 6.0 * 1000000.0 / 60.0 + 0.5), 1, 642);
         snprintf(detail, sizeof(detail), "last=%s backsteps=%u turns=%u dir=%d", cap_track_verdict_name(v[0]),
                  tr.backsteps, tr.turns, tr.dir);
         cap_st("track-near-edge-stale-kept",
                v[0] == CAP_TRACK_V_TURN && tr.backsteps == 1u && tr.turns == 1u && tr.dir == -1, detail);
      }
   }

   /* 桌面复制重建时哪些返回码再试。开发板实测：Pixio 换 4K、打开 HDR 之后，失效后立即重建的 DuplicateOutput1 回
    * 0x80070005（E_ACCESSDENIED），要再试；样例列的另两个预期错误同样再试。成功、ACCESS_LOST 本身、设备移除
    * （样例要重建设备，这里不重建）与参数错误不再试。 */
   {
      static const struct {
         HRESULT hr;
         int retry;
      } cases[] = {
         { (HRESULT)0x80070005L, 1 },       /* 开发板实测 */
         { DXGI_ERROR_UNSUPPORTED, 1 },
         { DXGI_ERROR_SESSION_DISCONNECTED, 1 },
         { S_OK, 0 },
         { DXGI_ERROR_ACCESS_LOST, 0 },
         { DXGI_ERROR_DEVICE_REMOVED, 0 },
         { E_INVALIDARG, 0 },
      };
      int ok = 1;

      detail[0] = '\0';
      for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
         if (cap_dda_expected(cases[i].hr) != cases[i].retry) {
            snprintf(detail, sizeof(detail), "hr=0x%08lx want retry=%d", (unsigned long)cases[i].hr, cases[i].retry);
            ok = 0;
            break;
         }
      }
      cap_st("dda-recreate-expected", ok, ok ? "7 codes" : detail);
   }

   /* -maxlost：第几次失效之后停。0 表示第一次失效即停（只读诊断，最多一轮 dwm 重建）；缺省 8 允许重建 8 次、
    * 第 9 次失效才停。 */
   {
      static const struct {
         unsigned recreated, max_losses;
         int stop;
      } cases[] = {
         { 1u, 0u, 1 },
         { 1u, 1u, 0 },
         { 2u, 1u, 1 },
         { 8u, CAP_DDA_MAX_LOSSES, 0 },
         { 9u, CAP_DDA_MAX_LOSSES, 1 },
      };
      int ok = 1;

      detail[0] = '\0';
      for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
         if (cap_dda_loss_stops(cases[i].recreated, cases[i].max_losses) != cases[i].stop) {
            snprintf(detail, sizeof(detail), "loss %u with -maxlost %u want stop=%d", cases[i].recreated,
                     cases[i].max_losses, cases[i].stop);
            ok = 0;
            break;
         }
      }
      cap_st("dda-maxlost", ok, ok ? "5 cases" : detail);
   }

   /* 录屏方式的纯函数：BGRA -> NV12 的四个颜色、首末帧对照的三种位移、读回计数的三种组合 */
   cap_rec_selftest(cap_st);

   /* 画面回读方式的纯函数：区域换算、逐行判定、居中、连拍、HDR10 与原因码映射 */
   cap_wb_selftest(cap_st);

   free(u8);
   free(f16);
   free(buf);
   printf("RESULT pass=%d fail=%d skip=0 exit=%d\n", g_st_pass, g_st_fail, g_st_fail ? 1 : 0);
   return g_st_fail ? 1 : 0;
}

/* ---- 用法与主流程 ---------------------------------------------------------------------------------- */

static void
cap_usage(void)
{
   printf("capprobe - capture a monitor with desktop duplication, Windows.Graphics.Capture or GDI\n"
          "\n"
          "usage:\n"
          "  capprobe -method dda|wgc|gdi [-display N] [-seconds S] [-every MS] [-region x,y,w,h]\n"
          "           [-expect scene|none] [-minframes N] [-dump <prefix>] [-luid <hi>:<lo>]\n"
          "           [-maxlost N] (dda only)\n"
          "  capprobe -method rec [-encoder sw|hw] [-input cpu|gpu] [-manager none|d3d12|d3d11]\n"
          "           [-seconds S] [-every MS] [-display N] [-region x,y,w,h] [-minframes N]\n"
          "           [-save <file>] [-enum] [-apprec]\n"
          "  capprobe -method dda -track <window class> [-wait S] [-speed PX_S] [-side PX]\n"
          "           [-seconds S] [-every MS] [-minframes N] [-dump <prefix>] [-maxlost N]\n"
          "  capprobe -method wb (-display N | -port P) [-expect scene|none|motion|hdr10]\n"
          "           [-count K] [-every MS] [-region x,y,w,h] [-center] [-dump <prefix>]\n"
          "  capprobe -selftest\n"
          "  capprobe -h\n"
          "\n"
          "  -method     capture path: dda (IDXGIOutput5::DuplicateOutput1), wgc\n"
          "              (Windows.Graphics.Capture), gdi (BitBlt from the screen DC), rec (wgc\n"
          "              frames encoded to H.264 in an MP4 and read back) or wb (the VOP2 writeback\n"
          "              channel through escape 0xE10; no window, no drawing)\n"
          "  -display    monitor number, 1..8 as printed by the program; default the primary monitor.\n"
          "              With wb it also gives the port: the display's active path target id is the port\n"
          "  -seconds    how long to capture, 1..3600, default 5 (rec: 10); counted from the first frame\n"
          "              request, device and session setup are not included; wb ignores it\n"
          "  -every      milliseconds between two frames, 1..10000, default 100 (rec: 16); with -track\n"
          "              only the AcquireNextFrame timeout, no sleep after a frame; with wb the sleep\n"
          "              between two captures\n"
          "  -region     judge region in virtual desktop pixels x,y,w,h; default the whole monitor\n"
          "  -expect     scene (default) judges the probe picture; none judges only frames and black;\n"
          "              with wb: motion (a moving then still block) and hdr10 (five PQ grey levels)\n"
          "  -minframes  least judged frames for PASS, default 10 (with -track: least frames with a block)\n"
          "  -dump       save the first frame of each verdict as <prefix>-<verdict>.png;\n"
          "              with wb every capture as <prefix>-<capture number>.png\n"
          "  -luid       use the adapter with this LUID (hex hi:lo), dda and wgc only\n"
          "  -maxlost    dda only: how many times the desktop duplication is recreated after\n"
          "              DXGI_ERROR_ACCESS_LOST, 0..8, default 8; 0 stops at the first loss\n"
          "  -port       wb only: use this port directly instead of the display's target id (0..1)\n"
          "  -count      wb only: number of captures in one run, 1..1000, default 1\n"
          "  -center     wb only: require the block centre to be within 2 pixels of the judge region\n"
          "              centre in both x and y (scene and motion)\n"
          "  -track      dda only: find the visible top-level window of this class, duplicate its client\n"
          "              area and follow the vkswap gray block frame by frame; fails when the block steps\n"
          "              back (cap_track.h); the format table asks for R16G16B16A16_FLOAT and\n"
          "              B8G8R8A8_UNORM, only the client area is copied, and -dump saves the first\n"
          "              backstep and the frame before it as <prefix>-back.png and <prefix>-prev.png\n"
          "  -wait       seconds to wait for the -track window, 1..120, default 20\n"
          "  -speed      block speed in window pixels per second for the -track judgement, 1..10000,\n"
          "              default 240 (vkswap.c MARK_SPEED_PX_S)\n"
          "  -side       block side in window pixels for the -track judgement, 8..1024, default 48\n"
          "              (vkswap.c MARK_SIDE); -side and -speed are multiplied by monitor DPI /\n"
          "              window DPI, the factor dwm stretches a DPI-unaware window by\n"
          "  -encoder    rec only: sw (system software H.264 encoder, default) or hw (the\n"
          "              Microsoft AVC DX12 Encoder HMFT)\n"
          "  -input      rec only: cpu (default) hands NV12 system memory samples to Sink Writer;\n"
          "              gpu copies each WGC frame into the probe's own texture and writes RGB32\n"
          "              DXGI surface buffers (needs -manager d3d11; with -encoder hw the sink\n"
          "              writer also gets the hardware transforms switch)\n"
          "  -manager    rec only: none, d3d12 or d3d11 (default none with -encoder sw, d3d12 with\n"
          "              -encoder hw, d3d11 with -input gpu)\n"
          "  -save       rec only: MP4 path; default %%TEMP%%\\capprobe-rec-<process id>.mp4, deleted\n"
          "              at the end of the run\n"
          "  -enum       rec only: list the hardware and software H.264 encoders, recording only\n"
          "  -apprec     rec only: read Windows.Media.AppRecording status, recording only\n"
          "  -selftest   run the judging functions on synthetic buffers, no capture\n"
          "\n"
          "exit: 0 pass, 1 judging failed, 2 session or API unavailable, 4 usage error\n");
}

static int
cap_parse_u32(const char *s, uint32_t lo, uint32_t hi, uint32_t *out)
{
   char *end = NULL;
   unsigned long v;

   if (s == NULL || *s == '\0') {
      return 0;
   }
   v = strtoul(s, &end, 10);
   if (end == s || *end != '\0' || v < lo || v > hi) {
      return 0;
   }
   *out = (uint32_t)v;
   return 1;
}

int
main(int argc, char **argv)
{
   const char *method = NULL;
   int display = 0;
   uint32_t seconds = 5u;
   uint32_t every_ms = 100u;
   uint32_t min_frames = 10u;
   int expect_scene = 1;
   int expect_given = 0;
   int expect_wb = CAP_WB_EXPECT_SCENE; /* wb 的 -expect，其它方式只接受 scene/none */
   int wb_count = 1;
   int wb_count_given = 0;
   int wb_port = -1;
   int wb_port_given = 0;
   int wb_center = 0;
   int region_given = 0;
   cap_region region;
   const char *dump_prefix = NULL;
   int have_luid = 0;
   LUID want_luid;
   const char *track_cls = NULL;
   uint32_t track_wait = 20u;
   uint32_t track_side = 48u;
   uint32_t track_speed = 240u;
   int wait_given = 0, side_given = 0, speed_given = 0;
   int seconds_given = 0, every_given = 0;
   int enc_hw = 0;
   int enc_given = 0;
   int mgr_d3d12 = 0;
   int mgr_d3d11 = 0;
   int mgr_given = 0;
   int input_gpu = 0;
   int input_given = 0;
   int enum_encoders = 0;
   int apprec = 0;
   const char *save_path = NULL;
   int rec_return = 0;
   int selftest = 0;
   int maxlost_given = 0;
   cap_monitor_list mons;
   int mon_idx = -1;
   const cap_monitor *mon;
   cap_ctx c;
   cap_pick pick;
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   D3D_FEATURE_LEVEL got = 0;
   HRESULT hr;
   int status;
   int exit_code;
   const char *device_call = "D3D11CreateDevice";

   /* 标准输出不缓冲：重定向到文件或接管道时 CRT 缺省整块缓冲，进程退出时若被加载的模块以
    * ExitProcess/TerminateProcess 结束，缓冲里的行全部丢失，输出文件为 0 字节、只剩退出码。
    * 不缓冲时每次 printf 立即写出，输出停在哪一行就说明进程走到哪一步。标准错误本就不缓冲，
    * 这里显式写出，避免改用别的 CRT 时变化。 */
   setvbuf(stdout, NULL, _IONBF, 0);
   setvbuf(stderr, NULL, _IONBF, 0);
   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
   memset(&mons, 0, sizeof(mons));
   memset(&region, 0, sizeof(region));
   memset(&want_luid, 0, sizeof(want_luid));

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0 || strcmp(a, "-help") == 0) {
         cap_usage();
         return 0;
      } else if (strcmp(a, "-selftest") == 0) {
         selftest = 1;
      } else if (strcmp(a, "-method") == 0 && i + 1 < argc) {
         method = argv[++i];
         if (strcmp(method, "dda") != 0 && strcmp(method, "wgc") != 0 && strcmp(method, "gdi") != 0 &&
             strcmp(method, "rec") != 0 && strcmp(method, "wb") != 0) {
            printf("ERROR: unknown -method \"%s\" (dda, wgc, gdi, rec or wb)\n", method);
            cap_usage();
            return 4;
         }
      } else if (strcmp(a, "-display") == 0 && i + 1 < argc) {
         uint32_t v = 0;
         if (!cap_parse_u32(argv[++i], 1u, 8u, &v)) {
            printf("ERROR: -display takes 1..8\n");
            cap_usage();
            return 4;
         }
         display = (int)v;
      } else if (strcmp(a, "-seconds") == 0 && i + 1 < argc) {
         if (!cap_parse_u32(argv[++i], 1u, 3600u, &seconds)) {
            printf("ERROR: -seconds takes 1..3600\n");
            cap_usage();
            return 4;
         }
         seconds_given = 1;
      } else if (strcmp(a, "-every") == 0 && i + 1 < argc) {
         if (!cap_parse_u32(argv[++i], 1u, 10000u, &every_ms)) {
            printf("ERROR: -every takes 1..10000 milliseconds\n");
            cap_usage();
            return 4;
         }
         every_given = 1;
      } else if (strcmp(a, "-region") == 0 && i + 1 < argc) {
         if (sscanf(argv[++i], "%d,%d,%d,%d", &region.x, &region.y, &region.w, &region.h) != 4 || region.w <= 0 ||
             region.h <= 0) {
            printf("ERROR: -region takes x,y,w,h with positive w and h\n");
            cap_usage();
            return 4;
         }
         region_given = 1;
      } else if (strcmp(a, "-expect") == 0 && i + 1 < argc) {
         const char *v = argv[++i];
         if (strcmp(v, "scene") == 0) {
            expect_scene = 1;
            expect_wb = CAP_WB_EXPECT_SCENE;
         } else if (strcmp(v, "none") == 0) {
            expect_scene = 0;
            expect_wb = CAP_WB_EXPECT_NONE;
         } else if (strcmp(v, "motion") == 0) {
            expect_wb = CAP_WB_EXPECT_MOTION;
         } else if (strcmp(v, "hdr10") == 0) {
            expect_wb = CAP_WB_EXPECT_HDR10;
         } else {
            printf("ERROR: -expect takes scene, none, motion or hdr10 (motion and hdr10 are wb only)\n");
            cap_usage();
            return 4;
         }
         expect_given = 1;
      } else if (strcmp(a, "-count") == 0 && i + 1 < argc) {
         uint32_t v = 0;

         if (!cap_parse_u32(argv[++i], 1u, 1000u, &v)) {
            printf("ERROR: -count takes 1..1000\n");
            cap_usage();
            return 4;
         }
         wb_count = (int)v;
         wb_count_given = 1;
      } else if (strcmp(a, "-port") == 0 && i + 1 < argc) {
         uint32_t v = 0;

         if (!cap_parse_u32(argv[++i], 0u, 1u, &v)) {
            printf("ERROR: -port takes 0..1\n");
            cap_usage();
            return 4;
         }
         wb_port = (int)v;
         wb_port_given = 1;
      } else if (strcmp(a, "-center") == 0) {
         wb_center = 1;
      } else if (strcmp(a, "-minframes") == 0 && i + 1 < argc) {
         if (!cap_parse_u32(argv[++i], 0u, 100000u, &min_frames)) {
            printf("ERROR: -minframes takes 0..100000\n");
            cap_usage();
            return 4;
         }
      } else if (strcmp(a, "-dump") == 0 && i + 1 < argc) {
         dump_prefix = argv[++i];
      } else if (strcmp(a, "-track") == 0 && i + 1 < argc) {
         track_cls = argv[++i];
         if (track_cls[0] == '\0') {
            printf("ERROR: -track takes a window class name\n");
            cap_usage();
            return 4;
         }
      } else if (strcmp(a, "-wait") == 0 && i + 1 < argc) {
         if (!cap_parse_u32(argv[++i], 1u, 120u, &track_wait)) {
            printf("ERROR: -wait takes 1..120 seconds\n");
            cap_usage();
            return 4;
         }
         wait_given = 1;
      } else if (strcmp(a, "-speed") == 0 && i + 1 < argc) {
         if (!cap_parse_u32(argv[++i], 1u, 10000u, &track_speed)) {
            printf("ERROR: -speed takes 1..10000 pixels per second\n");
            cap_usage();
            return 4;
         }
         speed_given = 1;
      } else if (strcmp(a, "-side") == 0 && i + 1 < argc) {
         if (!cap_parse_u32(argv[++i], 8u, 1024u, &track_side)) {
            printf("ERROR: -side takes 8..1024 pixels\n");
            cap_usage();
            return 4;
         }
         side_given = 1;
      } else if (strcmp(a, "-encoder") == 0 && i + 1 < argc) {
         const char *v = argv[++i];

         if (strcmp(v, "sw") == 0) {
            enc_hw = 0;
         } else if (strcmp(v, "hw") == 0) {
            enc_hw = 1;
         } else {
            printf("ERROR: -encoder takes sw or hw\n");
            cap_usage();
            return 4;
         }
         enc_given = 1;
      } else if (strcmp(a, "-manager") == 0 && i + 1 < argc) {
         const char *v = argv[++i];

         mgr_d3d12 = 0;
         mgr_d3d11 = 0;
         if (strcmp(v, "none") == 0) {
            /* 两个管理器都不给 */
         } else if (strcmp(v, "d3d12") == 0) {
            mgr_d3d12 = 1;
         } else if (strcmp(v, "d3d11") == 0) {
            mgr_d3d11 = 1;
         } else {
            printf("ERROR: -manager takes none, d3d12 or d3d11\n");
            cap_usage();
            return 4;
         }
         mgr_given = 1;
      } else if (strcmp(a, "-input") == 0 && i + 1 < argc) {
         const char *v = argv[++i];

         if (strcmp(v, "gpu") == 0) {
            input_gpu = 1;
         } else if (strcmp(v, "cpu") == 0) {
            input_gpu = 0;
         } else {
            printf("ERROR: -input takes cpu or gpu\n");
            cap_usage();
            return 4;
         }
         input_given = 1;
      } else if (strcmp(a, "-enum") == 0) {
         enum_encoders = 1;
      } else if (strcmp(a, "-apprec") == 0) {
         apprec = 1;
      } else if (strcmp(a, "-save") == 0 && i + 1 < argc) {
         save_path = argv[++i];
         if (save_path[0] == '\0') {
            printf("ERROR: -save takes a file path\n");
            cap_usage();
            return 4;
         }
      } else if (strcmp(a, "-maxlost") == 0 && i + 1 < argc) {
         uint32_t v = 0;

         if (!cap_parse_u32(argv[++i], 0u, CAP_DDA_MAX_LOSSES, &v)) {
            printf("ERROR: -maxlost takes 0..%d\n", CAP_DDA_MAX_LOSSES);
            cap_usage();
            return 4;
         }
         g_dda_max_losses = (unsigned)v;
         maxlost_given = 1;
      } else if (strcmp(a, "-luid") == 0 && i + 1 < argc) {
         unsigned long long hi = 0, lo = 0;
         if (sscanf(argv[++i], "%llx:%llx", &hi, &lo) != 2) {
            printf("ERROR: -luid takes <hi>:<lo> in hex\n");
            cap_usage();
            return 4;
         }
         want_luid.HighPart = (LONG)hi;
         want_luid.LowPart = (DWORD)lo;
         have_luid = 1;
      } else {
         printf("ERROR: unknown argument \"%s\"\n", a);
         cap_usage();
         return 4;
      }
   }

   if (selftest) {
      return cap_selftest();
   }
   if (track_cls == NULL && (wait_given || side_given || speed_given)) {
      printf("ERROR: -wait, -speed and -side only apply to -track\n");
      cap_usage();
      return 4;
   }
   if (track_cls != NULL) {
      if (method == NULL || strcmp(method, "dda") != 0) {
         printf("ERROR: -track needs -method dda\n");
         cap_usage();
         return 4;
      }
      if (region_given || expect_given || display >= 1 || have_luid || wb_count_given || wb_port_given ||
          wb_center) {
         printf("ERROR: -track takes the client area and its output from the window; it cannot be combined "
                "with -region, -expect, -display, -luid, -count, -port or -center\n");
         cap_usage();
         return 4;
      }
   }
   if (method == NULL) {
      printf("ERROR: -method is required\n");
      cap_usage();
      return 4;
   }
   if (maxlost_given && strcmp(method, "dda") != 0) {
      printf("ERROR: -maxlost only applies to -method dda\n");
      cap_usage();
      return 4;
   }
   if (strcmp(method, "rec") == 0) {
      /* rec 的缺省值与其它方式不同：录 10 秒、每 16 毫秒取一帧；hw 缺省用 D3D12 设备管理器，GPU
       * 输入缺省用 D3D11 设备管理器 */
      if (!seconds_given) {
         seconds = 10u;
      }
      if (!every_given) {
         every_ms = 16u;
      }
      if (!mgr_given) {
         mgr_d3d12 = enc_hw && !input_gpu;
         mgr_d3d11 = input_gpu;
      }
      if (expect_given || dump_prefix != NULL || have_luid) {
         printf("ERROR: -method rec judges the first and last read back frames against the captured frames; it "
                "takes -display, -region, -minframes and -save, not -expect, -dump or -luid\n");
         cap_usage();
         return 4;
      }
      {
         const char *combo = cap_rec_combo_error(enc_hw, input_gpu, mgr_d3d12, mgr_d3d11);

         if (combo != NULL) {
            printf("ERROR: %s\n", combo);
            cap_usage();
            return 4;
         }
      }
   } else if (enc_given || mgr_given || input_given || enum_encoders || apprec || save_path != NULL) {
      printf("ERROR: -encoder, -manager, -input, -save, -enum and -apprec only apply to -method rec\n");
      cap_usage();
      return 4;
   }
   if (strcmp(method, "wb") == 0) {
      if (display < 1 && !wb_port_given) {
         printf("ERROR: -method wb needs -display N (the display's target id is the port) or -port P\n");
         cap_usage();
         return 4;
      }
      if (have_luid) {
         printf("ERROR: -luid does not apply to -method wb; the adapter comes from the display's active path\n");
         cap_usage();
         return 4;
      }
      if (wb_count < 1 || (expect_wb == CAP_WB_EXPECT_MOTION && wb_count < 3)) {
         printf("ERROR: -expect motion needs at least 3 captures (-count K)\n");
         cap_usage();
         return 4;
      }
   } else {
      if (expect_wb == CAP_WB_EXPECT_MOTION || expect_wb == CAP_WB_EXPECT_HDR10) {
         printf("ERROR: -expect motion and hdr10 only apply to -method wb\n");
         cap_usage();
         return 4;
      }
      if (wb_count_given || wb_port_given || wb_center) {
         printf("ERROR: -count, -port and -center only apply to -method wb\n");
         cap_usage();
         return 4;
      }
   }

   CoInitializeEx(NULL, COINIT_MULTITHREADED); /* WIC 编码与 WinRT 都用 COM；失败不影响 gdi */

   {
      DWORD gle = 0;
      const int lvl = cap_dpi_aware(&gle);
      if (lvl == 2) {
         printf("    capprobe dpi per-monitor aware\n");
      } else if (lvl == 1) {
         printf("    capprobe dpi system aware (fallback)\n");
      } else {
         printf("    capprobe dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   EnumDisplayMonitors(NULL, NULL, cap_monitor_cb, (LPARAM)&mons);
   for (unsigned i = 0; i < mons.n; i++) {
      printf("    capprobe monitor[%u] %ldx%ld at (%ld,%ld) primary=%d\n", i + 1,
             (long)(mons.m[i].rc.right - mons.m[i].rc.left), (long)(mons.m[i].rc.bottom - mons.m[i].rc.top),
             (long)mons.m[i].rc.left, (long)mons.m[i].rc.top, mons.m[i].primary);
   }
   if (mons.n == 0u) {
      printf("capprobe: EnumDisplayMonitors found no monitor (no interactive desktop?)\n");
      printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
      return 2;
   }
   if (track_cls != NULL) {
      /* -track：输出与判读区域都从窗口取，不走下面的 -display/-region 一条路 */
      memset(&c, 0, sizeof(c));
      c.method = "track";
      QueryPerformanceFrequency(&c.qpf);
      QueryPerformanceCounter(&c.t0);
      return cap_run_track(&c, &mons, track_cls, track_wait, track_side, (double)track_speed, every_ms, seconds,
                           min_frames, dump_prefix);
   }
   if (display >= 1) {
      if ((unsigned)display > mons.n) {
         printf("ERROR: -display %d out of range: %u monitor(s) found\n", display, mons.n);
         return 4;
      }
      mon_idx = display - 1;
   } else {
      for (unsigned i = 0; i < mons.n; i++) {
         if (mons.m[i].primary) {
            mon_idx = (int)i;
            break;
         }
      }
      if (mon_idx < 0) {
         mon_idx = 0;
      }
   }
   mon = &mons.m[mon_idx];
   memset(&c, 0, sizeof(c));
   c.method = method;
   cap_run_init(&c.run, min_frames, expect_scene);
   c.expect.scene = expect_scene;
   c.expect.min_frames = min_frames;
   c.mon_x = mon->rc.left;
   c.mon_y = mon->rc.top;
   c.mon_w = (uint32_t)(mon->rc.right - mon->rc.left);
   c.mon_h = (uint32_t)(mon->rc.bottom - mon->rc.top);
   c.dump_prefix = dump_prefix;
   QueryPerformanceFrequency(&c.qpf);
   QueryPerformanceCounter(&c.t0);
   if (region_given) {
      c.screen_region = region;
   } else {
      c.screen_region.x = mon->rc.left;
      c.screen_region.y = mon->rc.top;
      c.screen_region.w = (int32_t)c.mon_w;
      c.screen_region.h = (int32_t)c.mon_h;
   }
   if (strcmp(method, "wb") == 0) {
      /* 写回方式不走 DXGI 设备与截屏会话：Escape 0xE10 只经 gdi32 的 D3DKMT*，判读区域按
       * 桌面坐标换到写回输出坐标。显示器序号与其它方式相同，取 GDI 设备名与显示器的桌面矩形。 */
      cap_wb_opts wo;

      memset(&wo, 0, sizeof(wo));
      wo.display_no = display;
      wo.port = wb_port_given ? wb_port : -1;
      wo.gdi = mon->dev;
      wo.mon_x = (long)mon->rc.left;
      wo.mon_y = (long)mon->rc.top;
      wo.mon_w = c.mon_w;
      wo.mon_h = c.mon_h;
      wo.expect = expect_wb;
      wo.count = (uint32_t)wb_count;
      wo.every_ms = every_ms;
      wo.have_region = region_given;
      wo.region_x = (long)region.x;
      wo.region_y = (long)region.y;
      wo.region_w = (uint32_t)((region_given) ? region.w : 0);
      wo.region_h = (uint32_t)((region_given) ? region.h : 0);
      wo.center = wb_center;
      wo.dump_prefix = dump_prefix;
      return cap_wb_run(&wo);
   }
   printf("    capprobe mode method=%s monitor[%d] %ux%u region=%ld,%ld,%ld,%ld expect=%s minframes=%u\n", method,
          mon_idx + 1, c.mon_w, c.mon_h, (long)c.screen_region.x, (long)c.screen_region.y, (long)c.screen_region.w,
          (long)c.screen_region.h, expect_scene ? "scene" : "none", min_frames);
   if (c.mon_w == 0u || c.mon_h == 0u) {
      printf("capprobe: selected monitor reports an empty rectangle\n");
      printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
      return 2;
   }

   if (strcmp(method, "gdi") == 0) {
      status = cap_run_gdi(&c, every_ms, seconds);
   } else {
      memset(&pick, 0, sizeof(pick));
      if (!cap_pick_output(&pick, mon, have_luid, want_luid)) {
         printf("capprobe: no DXGI output for the selected monitor, cannot build a D3D11 device on its adapter\n");
         printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
         return 2;
      }
      /* GPU 输入（sw-gpu、hw-gpu）的截屏设备要带视频支持并打开多线程保护；其余方式只用 BGRA 支持 */
      if (strcmp(method, "rec") == 0 && input_gpu) {
         hr = cap_create_video_device(pick.ad, &dev, &ctx, &got, &device_call);
      } else {
         hr = cap_create_device(pick.ad, &dev, &ctx, &got);
      }
      if (FAILED(hr) || dev == NULL || ctx == NULL) {
         printf("capprobe: %s failed hr=0x%08lx\n", device_call, (unsigned long)hr);
         if (strcmp(method, "rec") == 0) {
            printf("TEST cap_rec_%s SKIP written=0 readback=0 reason=%s failed hr=0x%08lx\n",
                   cap_rec_test_name(enc_hw, input_gpu), device_call, (unsigned long)hr);
         }
         printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
         if (ctx != NULL) {
            ctx->lpVtbl->Release(ctx);
         }
         if (dev != NULL) {
            dev->lpVtbl->Release(dev);
         }
         if (pick.out != NULL) {
            pick.out->lpVtbl->Release(pick.out);
         }
         if (pick.ad != NULL) {
            pick.ad->lpVtbl->Release(pick.ad);
         }
         return 2;
      }
      if (strcmp(method, "dda") == 0) {
         status = cap_run_dda(&c, dev, ctx, pick.out, every_ms, seconds);
      } else if (strcmp(method, "rec") == 0) {
         /* 录屏用同一个 Windows.Graphics.Capture 会话（与 wgc 方式共用的建立与关闭），
          * 记录与编码在 cap_rec.c；汇总行与 RESULT 行由它打印 */
         cap_wgc_session wgc;
         cap_rec_opts ro;
         const char *test_name = cap_rec_test_name(enc_hw, input_gpu);

         memset(&wgc, 0, sizeof(wgc));
         hr = cap_wgc_open(&wgc, mon, dev);
         if (FAILED(hr) || wgc.session == NULL || wgc.pool == NULL) {
            printf("REC stage=setup FAIL call=Windows.Graphics.Capture hr=0x%08lx\n", (unsigned long)hr);
            printf("TEST cap_rec_%s SKIP written=0 readback=0 reason=%s\n", test_name,
                   wgc.why[0] ? wgc.why : "Windows.Graphics.Capture session setup failed");
            printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
            status = 2;
         } else {
            memset(&ro, 0, sizeof(ro));
            ro.hw = enc_hw;
            ro.input_gpu = input_gpu;
            ro.manager_d3d12 = mgr_d3d12;
            ro.manager_d3d11 = mgr_d3d11;
            ro.enum_encoders = enum_encoders;
            ro.apprec = apprec;
            ro.seconds = seconds;
            ro.every_ms = every_ms;
            ro.min_frames = min_frames;
            ro.save = save_path;
            status = cap_rec_run(&ro, dev, ctx, cap_rec_wgc_get, &wgc, c.mon_w, c.mon_h, c.mon_x, c.mon_y,
                                 &c.screen_region, c.skip_reason, sizeof(c.skip_reason));
         }
         cap_wgc_teardown(&wgc);
         rec_return = 1;
      } else {
         status = cap_run_wgc(&c, mon, dev, ctx, every_ms, seconds);
      }
      if (ctx != NULL) {
         ctx->lpVtbl->Release(ctx);
      }
      if (dev != NULL) {
         dev->lpVtbl->Release(dev);
      }
      if (pick.out != NULL) {
         pick.out->lpVtbl->Release(pick.out);
      }
      if (pick.ad != NULL) {
         pick.ad->lpVtbl->Release(pick.ad);
      }
   }

   if (rec_return) {
      /* cap_rec_run 已打印自己的 TEST 与 RESULT 行与阶段耗时 */
      return status;
   }

   cap_print_timing(&c);
   free(c.copy);
   c.copy = NULL;
   {
      const char *why = "";
      const int ok = cap_run_verdict(&c.run, &why);
      if (status == 2) {
         printf("TEST cap_%s SKIP frames=%u app=%u black=%u stale=%u other=%u timeouts=%u lost=%u reason=%s\n", method,
                c.run.frames, c.run.app, c.run.black, c.run.stale, c.run.other, c.run.timeouts, c.run.lost,
                c.skip_reason[0] ? c.skip_reason : "session or API unavailable");
         printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
         return 2;
      }
      if (ok && status == 0) {
         printf("TEST cap_%s PASS frames=%u app=%u black=%u stale=%u other=%u timeouts=%u lost=%u reason=none\n", method,
                c.run.frames, c.run.app, c.run.black, c.run.stale, c.run.other, c.run.timeouts, c.run.lost);
         printf("RESULT pass=1 fail=0 skip=0 exit=0\n");
         return 0;
      }
      printf("TEST cap_%s FAIL frames=%u app=%u black=%u stale=%u other=%u timeouts=%u lost=%u reason=%s\n", method,
             c.run.frames, c.run.app, c.run.black, c.run.stale, c.run.other, c.run.timeouts, c.run.lost,
             status == 1 && c.skip_reason[0] ? c.skip_reason : why);
      exit_code = 1;
      printf("RESULT pass=0 fail=1 skip=0 exit=%d\n", exit_code);
      return exit_code;
   }
}

