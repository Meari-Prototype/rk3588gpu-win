/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_present.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -present 与 -dflip 两组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_draw.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test）、建队列（d12p_queue_create）与图形组共用的运行器（d12p_gfx_run_group：
 * 设备建在 11_0 上，换设备与 SKIP 的规则与 -draw 相同）。每帧重画方块用 -draw 的建管线状态
 * （d12p_draw_pso_create_rtv）、四边形顶点与上传（d12p_draw_quad_fill、d12p_draw_upload、
 * d12p_draw_vbv），着色器取 -gfx 的 gfx_input_vs 与 gfx_interp_ps。
 *
 * 本组的九个子测试分两类。建立类只建交换链、不上屏：
 *   present_factory  CreateDXGIFactory2，按设备所在适配器的 LUID 经 EnumAdapterByLuid
 *                    找到同一适配器；打印 DXGI_FEATURE_PRESENT_ALLOW_TEARING 的回答；
 *                    枚举该适配器的输出，打印 IDXGIOutput3::CheckOverlaySupport 与
 *                    IDXGIOutput4::CheckOverlayColorSpaceSupport 对四种格式的回答（关心的
 *                    设备先传 ID3D12Device，再传直接队列，两次都打印）。只打印，不判定，
 *                    不打 TEST 行。
 *   present_create   四种格式 × FLIP_DISCARD 与 FLIP_SEQUENTIAL × 2 与 3 个缓冲，共 16 次
 *                    CreateSwapChainForHwnd（256×256，直接队列）；建出时对每个缓冲调用
 *                    GetBuffer、GetDesc 与 GetHeapProperties，打印格式、标志、布局与堆的
 *                    属性。16 次建立与全部 GetBuffer 都返回 S_OK 为通过。
 *   present_resize0  B8G8R8A8_UNORM、FLIP_DISCARD、2 个缓冲的交换链，不呈现，
 *                    ResizeBuffers 256 → 192 → 256（宽高同改），每次之后核缓冲 0 的宽高。
 *                    两次 ResizeBuffers 都返回 S_OK 且宽高与请求相同为通过。
 *
 * 呈现类每帧整张清底色、在 y=112 清一个 32×32 的方块，再以同色在同一矩形画一次方块（一次
 * DrawInstanced，供 PIX 的 save-resource 找到绑定了渲染目标的绘制调用，像素不变），再
 * Present；录完取屏幕上的颜色
 * 核对（窗口中心与方块中心两点，每通道的差不超过容差）：
 *   present_frames   B8G8R8A8_UNORM、FLIP_DISCARD、2 个缓冲，120 帧，容差 4。
 *   present_formats  四种格式各一个 2 个缓冲的交换链，各 60 帧；FP16 的容差 8，其余 4。
 *   present_interval 3 个缓冲的交换链上，同步间隔 0、1、2 各 60 帧，打印平均帧间隔与主
 *                    显示器的刷新周期；间隔 1 落在刷新周期的 0.8～1.25 倍为通过。窗口所在
 *                    的显示器是设备所在适配器的输出时，间隔 2 落在 1.6～2.5 倍为通过；不是
 *                    时（运行时在不是窗口所在显示器的适配器上会把间隔 2 当作 1 处理）落在
 *                    0.8～2.5 倍为通过，落在 0.8～1.6 倍时打印 treated_as_1=1。间隔 0 只
 *                    打印。取不到刷新周期时整项打 SKIP。
 *   present_tearing  撕裂支持时建含 ALLOW_TEARING 标志的交换链，Present(0,
 *                    DXGI_PRESENT_ALLOW_TEARING) 60 帧都返回 S_OK 为通过；不支持时打
 *                    SKIP 与 reason=no_tearing。
 *   present_resize   呈现中把缓冲 256 → 192 → 256 改尺寸（STRETCH 缩放），每一段呈现
 *                    10 帧，判 S_OK 与窗口中心色。
 *   present_loop     建拆交换链 50 次、每次呈现 1 帧（预热 4 次不计入），打印前后的句柄数
 *                    与私有字节数，并在这两个时刻各打印一份按类型统计的句柄表与两表之差；
 *                    句柄数比循环前多出 6 个以上为不通过（x64 模拟层按线程持有的句柄，
 *                    见 `D12P_PRESENT_LOOP_SLACK`）。
 *
 * 读数：每个子测试结束时写一行 after 行（句柄数与私有字节数，口径与 present_loop 的汇总行
 * 相同）。present_loop 的测量区间取自 4 次预热之后与 50 次建拆之后，两处各写一份句柄类型表
 * （point=start 与 point=end），再写一份两表之差（只列有差的类型，没有差时写 none）。统计用
 * d3d12probe_core.c 的 d12p_handle_types：GetProcessHandleCount 取个数，句柄值从 4 起按 4 递增，
 * GetHandleInformation 判有效，有效的用 ntdll 的 NtQueryObject（ObjectTypeInformation）取
 * 类型名，ntdll 的导出经 GetProcAddress 取 [SDK: um/processthreadsapi.h、um/handleapi.h、
 * um/winternl.h]。
 *
 * -handletypes 只统计本进程的句柄类型，不建设备、不开窗口：写一行
 * "D12P-HANDLES <类型>=<个数> …" 与末行 "RESULT pass=1 fail=0 exit=0"。
 *
 * 目标适配器：本组只测拥有探针窗口所在显示器的适配器。每个适配器在 11_0 设备建出、核心级
 * 判断之后先过本组的 gate：窗口不在该适配器的输出上时（例如虚拟显示器的间接显示适配器，
 * 没有输出，在它上面建交换链被系统以与驱动无关的错误拒绝），九项各打一行 SKIP 与
 * reason=window_not_on_adapter，不建交换链；没给 -warp 且没有任何适配器拥有窗口所在的
 * 显示器时，组结束补一行 TEST present_gate FAIL。给了 -warp 时不查这条规则（电脑自测只
 * 用 WARP，WARP 没有输出）。
 *
 * 画面：组开始时开一个 256×256 的置顶无边框窗口，左上角在屏幕 (64,64)，窗口类的背景刷是
 * RGB(64,64,64)；组结束时关闭。建立类的三个子测试不呈现，交换链的缓冲不上屏，窗口保持
 * 这一种颜色；呈现类的每个子测试每帧整清 RGB(64,64,64)（10 位写 257/1023，FP16 按线性
 * 写 0.0513），再在 y=112 清一个 32×32 的方块 RGB(0,160,0)、以同色在同一矩形画一次，
 * 方块的 x 每帧右移 4 像素、
 * 越过缓冲宽度减 48 时回到 16。底色在整组运行期间不变，换格式、换交换链与改尺寸时窗口
 * 仍是同一底色；没有大面积的亮暗交替，没有红色，移动的方块不超过 48 像素见方。
 * 每次建立、改尺寸与释放交换链之后取一次屏幕上窗口中心的颜色打印出来（建立类只打印，
 * 不判定），用于核对画面没有变化。
 *
 * -dflip 另有一组（文件末尾）：无边框窗口铺满主显示器（-size <n> 时改为居中的 n×n
 * 窗口，供电脑上自测），建 FLIP_DISCARD、3 个缓冲、B8G8R8A8_UNORM 的交换链，每帧整清
 * RGB(64,64,64)、在屏幕中线上清一个 48×48 的方块 RGB(0,160,0) 并右移 4 像素、Present(1, 0)，
 * 缺省 20 秒（-seconds <n>）；每秒打印一次 IDXGISwapChainMedia::GetFrameStatisticsMedia
 * 的 CompositionMode、PresentCount 与 Present 的 hr。本组不判直接翻转。
 */
#ifndef D12PROBE_PRESENT_H
#define D12PROBE_PRESENT_H

#include <dxgi1_5.h> /* CreateDXGIFactory2、IDXGIFactory5::CheckFeatureSupport、IDXGIOutput3/4 */
#include <dwmapi.h>  /* DwmFlush：等窗口合成上屏之后再取屏幕颜色 */

static int g_present;     /* -present：交换链建立与呈现的九个子测试（11_0 设备；-warp 时测 WARP） */
static int g_handletypes; /* -handletypes：只统计本进程的句柄类型，不建设备、不开窗口 */

/* 窗口的位置、边长与底色（"探针的画面"第 1 条） */
#define D12P_PRESENT_X    64
#define D12P_PRESENT_Y    64
#define D12P_PRESENT_SIZE 256u
#define D12P_PRESENT_BG   RGB(64, 64, 64)
/* present_resize0 改到的边长 */
#define D12P_PRESENT_SMALL 192u

/* 本组的窗口；组开始时建，组结束时关。建不成时为 NULL，原因在 d12p_present_win_err。 */
static HWND d12p_present_hwnd;
static HBRUSH d12p_present_brush;
static DWORD d12p_present_win_err;
static const WCHAR d12p_present_class[] = L"d3d12probe_present";

/* 交换链缓冲的四种格式：DXGI 翻页模型交换链允许的缓冲格式 */
static const struct {
   DXGI_FORMAT fmt;
   const char *name;
   DXGI_COLOR_SPACE_TYPE cs; /* CheckOverlayColorSpaceSupport 用的颜色空间 */
   const char *cs_name;
} d12p_present_fmts[4] = {
   { DXGI_FORMAT_R8G8B8A8_UNORM, "R8G8B8A8_UNORM", DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, "G22_P709" },
   { DXGI_FORMAT_B8G8R8A8_UNORM, "B8G8R8A8_UNORM", DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, "G22_P709" },
   { DXGI_FORMAT_R10G10B10A2_UNORM, "R10G10B10A2_UNORM", DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, "G22_P709" },
   { DXGI_FORMAT_R16G16B16A16_FLOAT, "R16G16B16A16_FLOAT", DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709, "G10_P709" },
};

static LRESULT CALLBACK
d12p_present_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
   /* 擦背景由 DefWindowProcW 按窗口类的背景刷完成，本组不另外绘制 */
   return DefWindowProcW(hwnd, msg, wp, lp);
}

/* 取走本线程的全部消息。窗口长时间不取消息时系统会换上"未响应"的替身窗口，画面随之
 * 改变，因此每次建立、改尺寸与释放交换链之后都调用一次。 */
static void
d12p_present_pump(void)
{
   MSG m;

   while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
      TranslateMessage(&m);
      DispatchMessageW(&m);
   }
}

/* 等合成上屏，再取屏幕上窗口中心一点的颜色（0xRRGGBB）；取不到时返回 0xFFFFFFFF。
 * 只用于打印。 */
static unsigned
d12p_present_screen_center(void)
{
   RECT rc;
   COLORREF c;
   HDC dc;

   if (d12p_present_hwnd == NULL || !GetWindowRect(d12p_present_hwnd, &rc))
      return 0xFFFFFFFFu;
   d12p_present_pump();
   (void)DwmFlush();
   dc = GetDC(NULL);
   if (dc == NULL)
      return 0xFFFFFFFFu;
   c = GetPixel(dc, (rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2);
   ReleaseDC(NULL, dc);
   if (c == CLR_INVALID)
      return 0xFFFFFFFFu;
   return ((unsigned)GetRValue(c) << 16) | ((unsigned)GetGValue(c) << 8) | (unsigned)GetBValue(c);
}

/* 开窗口：置顶、无边框、不抢焦点、不进任务栏 */
static void
d12p_present_window_open(void)
{
   WNDCLASSEXW wc;
   const HINSTANCE inst = GetModuleHandleW(NULL);

   d12p_present_brush = CreateSolidBrush(D12P_PRESENT_BG);
   memset(&wc, 0, sizeof(wc));
   wc.cbSize = (UINT)sizeof(wc);
   wc.lpfnWndProc = d12p_present_wndproc;
   wc.hInstance = inst;
   wc.hbrBackground = d12p_present_brush;
   wc.lpszClassName = d12p_present_class;
   if (d12p_present_brush == NULL || RegisterClassExW(&wc) == 0) {
      d12p_present_win_err = GetLastError();
      printf("D12P-PRESENT window class=d3d12probe_present register failed err=%lu\n",
             (unsigned long)d12p_present_win_err);
      return;
   }
   d12p_present_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, d12p_present_class,
                                       L"d3d12probe -present", WS_POPUP, D12P_PRESENT_X, D12P_PRESENT_Y,
                                       (int)D12P_PRESENT_SIZE, (int)D12P_PRESENT_SIZE, NULL, NULL, inst, NULL);
   if (d12p_present_hwnd == NULL) {
      d12p_present_win_err = GetLastError();
      printf("D12P-PRESENT window create failed err=%lu\n", (unsigned long)d12p_present_win_err);
      return;
   }
   ShowWindow(d12p_present_hwnd, SW_SHOWNOACTIVATE);
   UpdateWindow(d12p_present_hwnd);
   printf("D12P-PRESENT window x=%d y=%d w=%u h=%u bg=0x%06x screen=0x%06x\n", D12P_PRESENT_X, D12P_PRESENT_Y,
          D12P_PRESENT_SIZE, D12P_PRESENT_SIZE, 0x404040u, d12p_present_screen_center());
}

static void
d12p_present_window_close(void)
{
   if (d12p_present_hwnd != NULL) {
      DestroyWindow(d12p_present_hwnd);
      d12p_present_hwnd = NULL;
      d12p_present_pump();
   }
   UnregisterClassW(d12p_present_class, GetModuleHandleW(NULL));
   if (d12p_present_brush != NULL) {
      DeleteObject(d12p_present_brush);
      d12p_present_brush = NULL;
   }
}

/* 子测试开始前核对窗口。没有窗口时把原因写进 why 并返回 0。 */
static int
d12p_present_need_window(char *why, size_t why_sz)
{
   if (d12p_present_hwnd != NULL)
      return 1;
   snprintf(why, why_sz, "no window: err=%lu", (unsigned long)d12p_present_win_err);
   return 0;
}

/* ---- 句柄类型表与子测试之后的读数 --------------------------------------------
 * 统计函数是 d3d12probe_core.c 的 d12p_handle_types（-gfx 的 gfx_loop 也用它）：GetProcessHandleCount
 * 取个数，句柄值从 4 起按 4 递增，GetHandleInformation 判有效，有效的用 ntdll 的
 * NtQueryObject（ObjectTypeInformation）取类型名；ntdll 的导出经 GetProcAddress 取，不加
 * 链接库 [SDK: um/processthreadsapi.h、um/handleapi.h、um/winternl.h]。类型名里的空格已在
 * 统计函数里写成下划线，一行读数按空格分字段。
 * 本组只加打印：类型表按类型名的字典序写成 "<类型>=<个数>"；差表只列有差的类型，写成
 * "<类型>=<+n|-n>"，没有差时写 "none"。
 */
static void
d12p_present_type_table(const D12P_HTYPES *s, char *out, size_t cap)
{
   struct {
      const char *name;
      unsigned count;
   } e[D12P_HTYPE_MAX];
   unsigned used = 0;

   /* 按名字的字典序插入：类型数至多 D12P_HTYPE_MAX，插入排序够用 */
   for (unsigned i = 0; i < s->n; i++) {
      unsigned at = 0;

      while (at < i && strcmp(e[at].name, s->t[i].name) < 0)
         at++;
      memmove(&e[at + 1], &e[at], (i - at) * sizeof(e[0]));
      e[at].name = s->t[i].name;
      e[at].count = s->t[i].count;
   }
   out[0] = '\0';
   for (unsigned i = 0; i < s->n && used < cap; i++)
      used += (size_t)snprintf(out + used, cap - used, "%s%s=%u", i ? " " : "", e[i].name, e[i].count);
   if (out[0] == '\0')
      snprintf(out, cap, "none");
}

/* 两份读数之间按类型的差：只有一边有的类型按 0 计。只写有差的类型，没有差时写 "none" */
static void
d12p_present_type_diff(const D12P_HTYPES *a, const D12P_HTYPES *b, char *out, size_t cap)
{
   struct {
      const char *name;
      int before, after;
   } e[2 * D12P_HTYPE_MAX];
   unsigned n = 0, used = 0;

   for (unsigned i = 0; i < a->n; i++) {
      unsigned at = 0;

      while (at < n && strcmp(e[at].name, a->t[i].name) < 0)
         at++;
      memmove(&e[at + 1], &e[at], (n - at) * sizeof(e[0]));
      e[at].name = a->t[i].name;
      e[at].before = (int)a->t[i].count;
      e[at].after = 0;
      n++;
   }
   for (unsigned i = 0; i < b->n; i++) {
      unsigned at = 0;

      while (at < n && strcmp(e[at].name, b->t[i].name) < 0)
         at++;
      if (at < n && strcmp(e[at].name, b->t[i].name) == 0) {
         e[at].after = (int)b->t[i].count;
      } else {
         memmove(&e[at + 1], &e[at], (n - at) * sizeof(e[0]));
         e[at].name = b->t[i].name;
         e[at].before = 0;
         e[at].after = (int)b->t[i].count;
         n++;
      }
   }
   out[0] = '\0';
   for (unsigned i = 0; i < n && used < cap; i++) {
      const int d = e[i].after - e[i].before;

      if (d != 0)
         used += (size_t)snprintf(out + used, cap - used, "%s%s=%+d", used ? " " : "", e[i].name, d);
   }
   if (out[0] == '\0')
      snprintf(out, cap, "none");
}

static void
d12p_present_draw_drop(unsigned idx, const char *test);

/* 子测试结束时的收尾与读数：先放掉重画方块的缓存（见 D12P_PRESENT_DRAW），再取句柄数与
 * 私有字节数，口径与 present_loop 的汇总行相同。九个子测试的每一条退出路径都调用本函数。 */
static void
d12p_present_after(unsigned idx, const char *test)
{
   unsigned handles = 0;
   unsigned long long priv = 0ull;

   d12p_present_draw_drop(idx, test);
   d12p_proc_usage(&handles, &priv);
   printf("D12P-PRESENT a%u test=%s after handles=%u private_bytes=%llu\n", idx, test, handles, priv);
}

/* -handletypes：只统计本进程的句柄类型，写一行类型表；调用方随后打印 RESULT 并退出 */
static void
d12p_handletypes_run(void)
{
   D12P_HTYPES types;
   static char table[2560];

   d12p_handle_types(&types);
   d12p_present_type_table(&types, table, sizeof(table));
   printf("D12P-HANDLES %s\n", table);
}

static const char *
d12p_present_effect_name(DXGI_SWAP_EFFECT e)
{
   return e == DXGI_SWAP_EFFECT_FLIP_DISCARD ? "flip_discard" : "flip_sequential";
}

/* 建一个 w×h 的翻页模型交换链（不带标志，缩放 STRETCH，透明度 UNSPECIFIED） */
static HRESULT
d12p_present_swapchain(IDXGIFactory2 *f2, ID3D12CommandQueue *q, DXGI_FORMAT fmt, DXGI_SWAP_EFFECT effect,
                       unsigned buffers, unsigned w, unsigned h, IDXGISwapChain1 **out)
{
   DXGI_SWAP_CHAIN_DESC1 d;

   memset(&d, 0, sizeof(d));
   d.Width = w;
   d.Height = h;
   d.Format = fmt;
   d.Stereo = FALSE;
   d.SampleDesc.Count = 1;
   d.SampleDesc.Quality = 0;
   d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
   d.BufferCount = buffers;
   d.Scaling = DXGI_SCALING_STRETCH;
   d.SwapEffect = effect;
   d.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
   d.Flags = 0;
   *out = NULL;
   return f2->lpVtbl->CreateSwapChainForHwnd(f2, (IUnknown *)q, d12p_present_hwnd, &d, NULL, NULL, out);
}

/* 本组公共的准备：DXGI 工厂（IDXGIFactory2）与直接队列。失败时原因写进 why。 */
static int
d12p_present_prepare(unsigned idx, const char *test, ID3D12Device *dev, IDXGIFactory2 **f2,
                     ID3D12CommandQueue **q, char *why, size_t why_sz)
{
   HRESULT fhr, qhr;

   *f2 = NULL;
   *q = NULL;
   fhr = CreateDXGIFactory2(0, &IID_IDXGIFactory2, (void **)f2);
   qhr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, q);
   printf("D12P-PRESENT a%u test=%s factory_hr=0x%08lx queue_hr=0x%08lx\n", idx, test, (unsigned long)fhr,
          (unsigned long)qhr);
   if (FAILED(fhr) || *f2 == NULL || FAILED(qhr) || *q == NULL) {
      snprintf(why, why_sz, "factory_hr=0x%08lx queue_hr=0x%08lx", (unsigned long)fhr, (unsigned long)qhr);
      return 0;
   }
   /* 不让 DXGI 接管窗口（Alt+Enter 全屏与窗口消息的监视）：本组的窗口位置与大小固定 */
   (void)(*f2)->lpVtbl->MakeWindowAssociation(*f2, d12p_present_hwnd,
                                              DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
   return 1;
}

static void
d12p_present_release(IDXGIFactory2 *f2, ID3D12CommandQueue *q)
{
   if (q != NULL)
      q->lpVtbl->Release(q);
   if (f2 != NULL)
      f2->lpVtbl->Release(f2);
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* 一个输出对四种格式的叠加与叠加颜色空间回答。dev 与 q 各作一次关心的设备。 */
static void
d12p_present_output_lines(unsigned idx, unsigned o, IDXGIOutput *out, ID3D12Device *dev, ID3D12CommandQueue *q)
{
   IDXGIOutput3 *o3 = NULL;
   IDXGIOutput4 *o4 = NULL;
   const HRESULT q3 = out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput3, (void **)&o3);
   const HRESULT q4 = out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput4, (void **)&o4);

   /* 取不到接口时下面两种回答的 hr 写 E_NOINTERFACE，本行区分它与调用本身的返回 */
   printf("D12P-PRESENT a%u test=present_factory output=%u output3_hr=0x%08lx output4_hr=0x%08lx\n", idx, o,
          (unsigned long)q3, (unsigned long)q4);
   for (unsigned f = 0; f < 4; f++) {
      IUnknown *who[2] = { (IUnknown *)dev, (IUnknown *)q };
      static const char *const who_name[2] = { "device", "queue" };

      for (unsigned w = 0; w < 2; w++) {
         UINT ov_flags = 0, cs_flags = 0;
         HRESULT ov_hr = E_NOINTERFACE, cs_hr = E_NOINTERFACE;

         if (who[w] == NULL)
            continue;
         if (SUCCEEDED(q3) && o3 != NULL)
            ov_hr = o3->lpVtbl->CheckOverlaySupport(o3, d12p_present_fmts[f].fmt, who[w], &ov_flags);
         if (SUCCEEDED(q4) && o4 != NULL)
            cs_hr = o4->lpVtbl->CheckOverlayColorSpaceSupport(o4, d12p_present_fmts[f].fmt, d12p_present_fmts[f].cs,
                                                              who[w], &cs_flags);
         printf("D12P-PRESENT a%u test=present_factory output=%u fmt=%s concerned=%s overlay_hr=0x%08lx "
                "overlay_flags=0x%x cs=%s cs_hr=0x%08lx cs_flags=0x%x\n",
                idx, o, d12p_present_fmts[f].name, who_name[w], (unsigned long)ov_hr, (unsigned)ov_flags,
                d12p_present_fmts[f].cs_name, (unsigned long)cs_hr, (unsigned)cs_flags);
      }
   }
   if (o4 != NULL)
      o4->lpVtbl->Release(o4);
   if (o3 != NULL)
      o3->lpVtbl->Release(o3);
}

/* present_factory：只打印，不判定 */
static void
d12p_present_factory(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   DXGI_ADAPTER_DESC1 ad;
   IDXGIFactory4 *f4 = NULL;
   IDXGIFactory5 *f5 = NULL;
   IDXGIAdapter1 *a = NULL;
   ID3D12CommandQueue *q = NULL;
   BOOL tearing = FALSE;
   HRESULT dhr, fhr, ahr = E_FAIL, thr = E_NOINTERFACE, qhr;
   unsigned outputs = 0;
   HRESULT ohr = S_OK;

   memset(&ad, 0, sizeof(ad));
   dhr = ctx->dxgi->lpVtbl->GetDesc1(ctx->dxgi, &ad);
   fhr = CreateDXGIFactory2(0, &IID_IDXGIFactory4, (void **)&f4);
   if (SUCCEEDED(fhr) && f4 != NULL && SUCCEEDED(dhr))
      ahr = f4->lpVtbl->EnumAdapterByLuid(f4, ad.AdapterLuid, &IID_IDXGIAdapter1, (void **)&a);
   if (SUCCEEDED(fhr) && f4 != NULL && SUCCEEDED(f4->lpVtbl->QueryInterface(f4, &IID_IDXGIFactory5, (void **)&f5)))
      thr = f5->lpVtbl->CheckFeatureSupport(f5, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, (UINT)sizeof(tearing));
   qhr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &q);

   /* 枚举输出到 DXGI_ERROR_NOT_FOUND 为止；WARP 适配器没有输出 */
   if (a != NULL) {
      for (unsigned o = 0; o < 16; o++) {
         IDXGIOutput *out = NULL;
         DXGI_OUTPUT_DESC od;
         char name[64];

         ohr = a->lpVtbl->EnumOutputs(a, o, &out);
         if (FAILED(ohr) || out == NULL)
            break;
         outputs++;
         memset(&od, 0, sizeof(od));
         (void)out->lpVtbl->GetDesc(out, &od);
         d12p_w2u(od.DeviceName, name, sizeof(name));
         printf("D12P-PRESENT a%u test=present_factory output=%u name=\"%s\" attached=%d desktop=%ld,%ld,%ld,%ld "
                "rotation=%u\n",
                idx, o, name, (int)od.AttachedToDesktop, (long)od.DesktopCoordinates.left,
                (long)od.DesktopCoordinates.top, (long)od.DesktopCoordinates.right,
                (long)od.DesktopCoordinates.bottom, (unsigned)od.Rotation);
         d12p_present_output_lines(idx, o, out, dev, SUCCEEDED(qhr) ? q : NULL);
         out->lpVtbl->Release(out);
      }
   }
   printf("D12P-PRESENT a%u test=present_factory factory_hr=0x%08lx luid=%lx:%lx adapter_hr=0x%08lx "
          "tearing_hr=0x%08lx allow_tearing=%d queue_hr=0x%08lx outputs=%u enum_end_hr=0x%08lx\n",
          idx, (unsigned long)fhr, (unsigned long)ad.AdapterLuid.HighPart, (unsigned long)ad.AdapterLuid.LowPart,
          (unsigned long)ahr, (unsigned long)thr, (int)tearing, (unsigned long)qhr, outputs, (unsigned long)ohr);
   if (q != NULL)
      q->lpVtbl->Release(q);
   if (a != NULL)
      a->lpVtbl->Release(a);
   if (f5 != NULL)
      f5->lpVtbl->Release(f5);
   if (f4 != NULL)
      f4->lpVtbl->Release(f4);
   d12p_present_after(idx, "present_factory");
}

/* 打印一个缓冲的资源描述与堆属性。返回 GetBuffer 的结果。 */
static HRESULT
d12p_present_buffer_line(unsigned idx, const char *test, IDXGISwapChain1 *sc, unsigned b, D3D12_RESOURCE_DESC *rd)
{
   ID3D12Resource *res = NULL;
   D3D12_HEAP_PROPERTIES hp;
   D3D12_HEAP_FLAGS hf = D3D12_HEAP_FLAG_NONE;
   HRESULT hhr = E_FAIL;
   const HRESULT hr = sc->lpVtbl->GetBuffer(sc, b, &IID_ID3D12Resource, (void **)&res);

   memset(rd, 0, sizeof(*rd));
   memset(&hp, 0, sizeof(hp));
   if (SUCCEEDED(hr) && res != NULL) {
      res->lpVtbl->GetDesc(res, rd);
      hhr = res->lpVtbl->GetHeapProperties(res, &hp, &hf);
      res->lpVtbl->Release(res);
   }
   printf("D12P-PRESENT a%u test=%s buf=%u hr=0x%08lx dim=%u w=%llu h=%u depth=%u mips=%u fmt=%u samples=%u "
          "layout=%u flags=0x%x align=%llu heap_hr=0x%08lx heap_type=%u cpu_page=%u pool=%u heap_flags=0x%x\n",
          idx, test, b, (unsigned long)hr, (unsigned)rd->Dimension, (unsigned long long)rd->Width,
          (unsigned)rd->Height, (unsigned)rd->DepthOrArraySize, (unsigned)rd->MipLevels, (unsigned)rd->Format,
          (unsigned)rd->SampleDesc.Count, (unsigned)rd->Layout, (unsigned)rd->Flags,
          (unsigned long long)rd->Alignment, (unsigned long)hhr, (unsigned)hp.Type,
          (unsigned)hp.CPUPageProperty, (unsigned)hp.MemoryPoolPreference, (unsigned)hf);
   return (SUCCEEDED(hr) && res != NULL) ? S_OK : (FAILED(hr) ? hr : E_POINTER);
}

/* present_create：16 种组合各建一次，打印每个缓冲 */
static void
d12p_present_create(unsigned idx, ID3D12Device *dev)
{
   static const DXGI_SWAP_EFFECT effects[2] = { DXGI_SWAP_EFFECT_FLIP_DISCARD, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL };
   IDXGIFactory2 *f2 = NULL;
   ID3D12CommandQueue *q = NULL;
   char why[192] = "";
   unsigned ok = 0, total = 0;

   if (!d12p_present_need_window(why, sizeof(why)) ||
       !d12p_present_prepare(idx, "present_create", dev, &f2, &q, why, sizeof(why))) {
      d12p_present_release(f2, q);
      d12p_test("present_create", 0, why);
      d12p_present_after(idx, "present_create");
      return;
   }
   for (unsigned f = 0; f < 4; f++) {
      for (unsigned e = 0; e < 2; e++) {
         for (unsigned n = 2; n <= 3; n++) {
            IDXGISwapChain1 *sc = NULL;
            const HRESULT hr = d12p_present_swapchain(f2, q, d12p_present_fmts[f].fmt, effects[e], n,
                                                      D12P_PRESENT_SIZE, D12P_PRESENT_SIZE, &sc);
            int good = SUCCEEDED(hr) && hr == S_OK && sc != NULL;

            total++;
            printf("D12P-PRESENT a%u test=present_create fmt=%s effect=%s buffers=%u hr=0x%08lx screen=0x%06x\n",
                   idx, d12p_present_fmts[f].name, d12p_present_effect_name(effects[e]), n, (unsigned long)hr,
                   d12p_present_screen_center());
            if (sc != NULL) {
               for (unsigned b = 0; b < n; b++) {
                  D3D12_RESOURCE_DESC rd;
                  const HRESULT bhr = d12p_present_buffer_line(idx, "present_create", sc, b, &rd);

                  if (bhr != S_OK) {
                     good = 0;
                     if (why[0] == '\0')
                        snprintf(why, sizeof(why), "fmt=%s effect=%s buffers=%u GetBuffer(%u) hr=0x%08lx",
                                 d12p_present_fmts[f].name, d12p_present_effect_name(effects[e]), n, b,
                                 (unsigned long)bhr);
                  }
               }
               sc->lpVtbl->Release(sc);
               d12p_present_pump();
            } else if (why[0] == '\0') {
               snprintf(why, sizeof(why), "fmt=%s effect=%s buffers=%u CreateSwapChainForHwnd hr=0x%08lx",
                        d12p_present_fmts[f].name, d12p_present_effect_name(effects[e]), n, (unsigned long)hr);
            }
            if (good)
               ok++;
            else if (why[0] == '\0')
               snprintf(why, sizeof(why), "fmt=%s effect=%s buffers=%u hr=0x%08lx", d12p_present_fmts[f].name,
                        d12p_present_effect_name(effects[e]), n, (unsigned long)hr);
         }
      }
   }
   printf("D12P-PRESENT a%u test=present_create ok=%u total=%u removed=0x%08lx\n", idx, ok, total,
          (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   d12p_present_release(f2, q);
   d12p_test("present_create", ok == total, why);
   d12p_present_after(idx, "present_create");
}

/* present_resize0 的一步：ResizeBuffers 到 w×w，核缓冲 0 的宽高 */
static int
d12p_present_resize_step(unsigned idx, IDXGISwapChain1 *sc, unsigned w, char *why, size_t why_sz)
{
   D3D12_RESOURCE_DESC rd;
   const HRESULT hr = sc->lpVtbl->ResizeBuffers(sc, 0, w, w, DXGI_FORMAT_UNKNOWN, 0);
   HRESULT bhr = E_FAIL;

   printf("D12P-PRESENT a%u test=present_resize0 resize=%u hr=0x%08lx screen=0x%06x\n", idx, w, (unsigned long)hr,
          d12p_present_screen_center());
   if (hr != S_OK) {
      snprintf(why, why_sz, "ResizeBuffers(%u) hr=0x%08lx", w, (unsigned long)hr);
      return 0;
   }
   bhr = d12p_present_buffer_line(idx, "present_resize0", sc, 0, &rd);
   if (bhr != S_OK || rd.Width != w || rd.Height != w) {
      snprintf(why, why_sz, "after ResizeBuffers(%u) GetBuffer(0) hr=0x%08lx w=%llu h=%u", w, (unsigned long)bhr,
               (unsigned long long)rd.Width, (unsigned)rd.Height);
      return 0;
   }
   return 1;
}

/* present_resize0：不呈现的 ResizeBuffers 256 → 192 → 256 */
static void
d12p_present_resize0(unsigned idx, ID3D12Device *dev)
{
   IDXGIFactory2 *f2 = NULL;
   ID3D12CommandQueue *q = NULL;
   IDXGISwapChain1 *sc = NULL;
   char why[192] = "";
   int pass = 0;
   HRESULT hr;

   if (!d12p_present_need_window(why, sizeof(why)) ||
       !d12p_present_prepare(idx, "present_resize0", dev, &f2, &q, why, sizeof(why))) {
      d12p_present_release(f2, q);
      d12p_test("present_resize0", 0, why);
      d12p_present_after(idx, "present_resize0");
      return;
   }
   hr = d12p_present_swapchain(f2, q, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_SWAP_EFFECT_FLIP_DISCARD, 2,
                               D12P_PRESENT_SIZE, D12P_PRESENT_SIZE, &sc);
   printf("D12P-PRESENT a%u test=present_resize0 fmt=B8G8R8A8_UNORM effect=flip_discard buffers=2 hr=0x%08lx\n",
          idx, (unsigned long)hr);
   if (hr != S_OK || sc == NULL) {
      snprintf(why, sizeof(why), "CreateSwapChainForHwnd hr=0x%08lx", (unsigned long)hr);
   } else {
      pass = d12p_present_resize_step(idx, sc, D12P_PRESENT_SMALL, why, sizeof(why)) &&
             d12p_present_resize_step(idx, sc, D12P_PRESENT_SIZE, why, sizeof(why));
   }
   if (sc != NULL) {
      sc->lpVtbl->Release(sc);
      d12p_present_pump();
   }
   d12p_present_release(f2, q);
   d12p_test("present_resize0", pass, why);
   d12p_present_after(idx, "present_resize0");
}

/* ---- 呈现子测试 ------------------------------------------------------------
 * 六个子测试共用一副骨架：建交换链，每帧整张清底色、在 y=112 清一个 32×32 的方块，
 * Present 之后取屏幕上的颜色核对。方块的位置只由帧号决定，画面见文件头与
 * "探针的画面"第 2 条；任何参数下都不画别的内容。
 */

/* 方块的位置与大小、"探针的画面"第 2 条：顶边 112、边长 32、每帧右移 4、起点 16，
 * 越过缓冲宽度减 48 时回到 16 */
#define D12P_PRESENT_SQ_Y     112
#define D12P_PRESENT_SQ_SIZE  32
#define D12P_PRESENT_SQ_STEP  4
#define D12P_PRESENT_SQ_X0    16
#define D12P_PRESENT_WRAP_GAP 48
/* 交换链的缓冲数上限（本组只建 2 与 3 个） */
#define D12P_PRESENT_MAX_BUFFERS 4

/* 各子测试的帧数与建拆次数 */
#define D12P_PRESENT_FRAMES        120
#define D12P_PRESENT_FMT_FRAMES    60
#define D12P_PRESENT_INT_FRAMES    60
#define D12P_PRESENT_TEAR_FRAMES   60
#define D12P_PRESENT_RESIZE_FRAMES 10
#define D12P_PRESENT_LOOP_N        50
/* 句柄数允许比循环前多的个数。开发板上 x64 的探针由系统的 x64 模拟层 `xtajit64se.dll`
 * 运行，模拟层按线程持有 3 个句柄（1 个 Thread、2 个 Event），线程退出时一并关闭，
 * 所以进程里新起一个线程就多 3 个句柄（`docs/d3d12/testing/probe-graphics/testing.md`
 * 的"x64 进程的句柄"一节，内核 ETW 实测）。系统线程池在进程里一次性扩容两个工作线程
 * （从 `ntdll.dll` 里线程池工作线程的入口起始）时，一个进程的句柄数就多 6 个，与建拆次数无关、
 * 每进程至多一次；开发板读数为 `handles=202->208`，差表 `Event +5`、`Thread +3`、
 * `ALPC_Port -2`（净 6 个，其中两个 ALPC 端口在循环里关闭）。ARM64 进程新起线程不多
 * 句柄。此外运行时在几十次呈现之间还会建一两个一次性对象，故余量取 6 个。每次建拆
 * 泄漏一个时 50 次会多 50 个，仍然判得出。 */
#define D12P_PRESENT_LOOP_SLACK 6u

/* 屏幕颜色的每通道容差：8 位与 10 位格式 4；FP16 的缓冲被合成器按线性解释，换算回
 * 8 位的误差更大，取 8 [推断] */
#define D12P_PRESENT_TOL      4u
#define D12P_PRESENT_TOL_FP16 8u

/* 两点的期望颜色（8 位 RRGGBB）：底色 RGB(64,64,64) 与方块色 RGB(0,160,0) */
#define D12P_PRESENT_BG_RGB 0x404040u
#define D12P_PRESENT_SQ_RGB 0x00a000u

/* 一种缓冲格式的两个清屏色：底色与方块色。10 位把 8 位值按 1023/255 换算（64 → 257、
 * 160 → 642）；FP16 的缓冲按线性解释（scRGB），写 8 位值对应的线性值（64 → 0.0513、
 * 160 → 0.3515），使屏上的亮度与 8 位相同。 */
static void
d12p_present_clear_colors(DXGI_FORMAT fmt, float bg[4], float sq[4])
{
   const float b8 = 64.0f / 255.0f;  /* 底色在 8 位缓冲上的值 */
   const float s8 = 160.0f / 255.0f; /* 方块色在 8 位缓冲上的值 */

   bg[0] = bg[1] = bg[2] = b8;
   bg[3] = 1.0f;
   sq[0] = 0.0f;
   sq[1] = s8;
   sq[2] = 0.0f;
   sq[3] = 1.0f;
   if (fmt == DXGI_FORMAT_R10G10B10A2_UNORM) {
      bg[0] = bg[1] = bg[2] = 257.0f / 1023.0f;
      sq[1] = 642.0f / 1023.0f;
   } else if (fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) {
      bg[0] = bg[1] = bg[2] = 0.0513f;
      sq[1] = 0.3515f;
   }
}

/* 该格式的屏幕颜色容差 */
static unsigned
d12p_present_tol(DXGI_FORMAT fmt)
{
   return fmt == DXGI_FORMAT_R16G16B16A16_FLOAT ? D12P_PRESENT_TOL_FP16 : D12P_PRESENT_TOL;
}

/* 下一帧方块的左边：右移 4 像素，越过缓冲宽度减 48 时回到 16 */
static int
d12p_present_square_next(int x, unsigned w)
{
   x += (int)D12P_PRESENT_SQ_STEP;
   if (x > (int)w - (int)D12P_PRESENT_WRAP_GAP)
      x = (int)D12P_PRESENT_SQ_X0;
   return x;
}

/* 缓冲坐标 (bx,by) 应有的屏幕颜色（0xRRGGBB）：落在方块内是方块色，其余是底色 */
static unsigned
d12p_present_expect(unsigned bx, unsigned by, int square_x)
{
   if ((int)bx >= square_x && (int)bx < square_x + (int)D12P_PRESENT_SQ_SIZE && (int)by >= D12P_PRESENT_SQ_Y &&
       (int)by < D12P_PRESENT_SQ_Y + (int)D12P_PRESENT_SQ_SIZE)
      return D12P_PRESENT_SQ_RGB;
   return D12P_PRESENT_BG_RGB;
}

/* 缓冲坐标 (bx,by) 在屏幕上的位置。缓冲比窗口小时由 dwm 把缓冲拉伸到客户区，比例取
 * 客户区的宽高。窗口没有客户区时返回 0。 */
static int
d12p_present_screen_of(unsigned bx, unsigned by, unsigned bw, unsigned bh, POINT *out)
{
   RECT cr;

   if (d12p_present_hwnd == NULL || bw == 0 || bh == 0 || !GetClientRect(d12p_present_hwnd, &cr))
      return 0;
   out->x = cr.left + (LONG)((unsigned long long)(cr.right - cr.left) * bx / bw);
   out->y = cr.top + (LONG)((unsigned long long)(cr.bottom - cr.top) * by / bh);
   return ClientToScreen(d12p_present_hwnd, out) ? 1 : 0;
}

/* 屏幕上一点的颜色（0xRRGGBB）；取不到时 0xFFFFFFFF */
static unsigned
d12p_present_screen_pixel(const POINT *p)
{
   COLORREF c;
   HDC dc;

   dc = GetDC(NULL);
   if (dc == NULL)
      return 0xFFFFFFFFu;
   c = GetPixel(dc, p->x, p->y);
   ReleaseDC(NULL, dc);
   if (c == CLR_INVALID)
      return 0xFFFFFFFFu;
   return ((unsigned)GetRValue(c) << 16) | ((unsigned)GetGValue(c) << 8) | ((unsigned)GetBValue(c));
}

/* 两个 8 位 RRGGBB 的每通道差的最大值；任一方为 0xFFFFFFFF（读不到）时返回 256 */
static unsigned
d12p_present_color_diff(unsigned got, unsigned want)
{
   unsigned d = 0;

   if (got == 0xFFFFFFFFu)
      return 256u;
   for (unsigned shift = 0; shift < 24; shift += 8) {
      const unsigned a = (got >> shift) & 0xFFu;
      const unsigned b = (want >> shift) & 0xFFu;
      const unsigned e = a > b ? a - b : b - a;

      if (e > d)
         d = e;
   }
   return d;
}

/* 最后一帧之后等合成上屏：取两次消息、DwmFlush 三次，再等 300 ms */
static void
d12p_present_settle(void)
{
   for (unsigned i = 0; i < 3; i++) {
      d12p_present_pump();
      (void)DwmFlush();
   }
   d12p_present_pump();
   Sleep(300);
   d12p_present_pump();
}

/* 主显示器的刷新周期（微秒）；取不到时返回 0 */
static unsigned long long
d12p_present_refresh_us(void)
{
   DEVMODEW dm;

   memset(&dm, 0, sizeof(dm));
   dm.dmSize = (WORD)sizeof(dm);
   if (!EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm) || dm.dmDisplayFrequency <= 1)
      return 0ull;
   return 1000000ull / (unsigned long long)dm.dmDisplayFrequency;
}

/* 一次呈现子测试用的交换链、它的 RTV 堆与每个缓冲的当前状态 */
typedef struct D12P_PRESENT_SC {
   IDXGISwapChain1 *sc;  /* 建立、Present 与 ResizeBuffers */
   IDXGISwapChain3 *sc3; /* 取当前缓冲的下标 */
   ID3D12DescriptorHeap *rtv_heap;
   unsigned buffers; /* 建出的缓冲数 */
   unsigned w, h;    /* 缓冲的宽高（改尺寸之后跟着变） */
   DXGI_FORMAT fmt;
   D3D12_RESOURCE_STATES state[D12P_PRESENT_MAX_BUFFERS];
} D12P_PRESENT_SC;

/* 按当前的缓冲建 RTV 堆，并把每个缓冲的状态记成 COMMON。改尺寸之后要重新调用。 */
static HRESULT
d12p_present_rtv_create(ID3D12Device *dev, D12P_PRESENT_SC *s)
{
   UINT inc;
   HRESULT hr;

   s->rtv_heap = NULL;
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, s->buffers, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                           &s->rtv_heap);
   if (FAILED(hr) || s->rtv_heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   for (unsigned b = 0; b < s->buffers; b++) {
      ID3D12Resource *res = NULL;

      hr = s->sc->lpVtbl->GetBuffer(s->sc, b, &IID_ID3D12Resource, (void **)&res);
      if (FAILED(hr) || res == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      dev->lpVtbl->CreateRenderTargetView(dev, res, NULL, d12p_tex_desc_slot(s->rtv_heap, b, inc));
      res->lpVtbl->Release(res);
      s->state[b] = D3D12_RESOURCE_STATE_COMMON;
   }
   return S_OK;
}

/* 放掉 RTV 堆：描述符持有缓冲的引用，ResizeBuffers 之前必须放掉 */
static void
d12p_present_rtv_drop(D12P_PRESENT_SC *s)
{
   if (s->rtv_heap != NULL) {
      s->rtv_heap->lpVtbl->Release(s->rtv_heap);
      s->rtv_heap = NULL;
   }
}

/* 建交换链（翻页模型、STRETCH 缩放、透明度 UNSPECIFIED）、它的 RTV 堆与取当前缓冲
 * 下标的接口。失败时写 why 并返回 0。 */
static int
d12p_present_sc_open(ID3D12Device *dev, IDXGIFactory2 *f2, ID3D12CommandQueue *q, unsigned idx,
                     const char *test, const char *fmt_name, DXGI_FORMAT fmt, unsigned buffers, unsigned w,
                     unsigned h, UINT flags, D12P_PRESENT_SC *s, char *why, size_t why_sz)
{
   DXGI_SWAP_CHAIN_DESC1 d;
   HRESULT hr = E_FAIL, rtv_hr = E_FAIL;

   memset(s, 0, sizeof(*s));
   s->buffers = buffers;
   s->w = w;
   s->h = h;
   s->fmt = fmt;
   memset(&d, 0, sizeof(d));
   d.Width = w;
   d.Height = h;
   d.Format = fmt;
   d.Stereo = FALSE;
   d.SampleDesc.Count = 1;
   d.SampleDesc.Quality = 0;
   d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
   d.BufferCount = buffers;
   d.Scaling = DXGI_SCALING_STRETCH;
   d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
   d.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
   d.Flags = flags;
   hr = f2->lpVtbl->CreateSwapChainForHwnd(f2, (IUnknown *)q, d12p_present_hwnd, &d, NULL, NULL, &s->sc);
   if (SUCCEEDED(hr) && s->sc != NULL) {
      hr = s->sc->lpVtbl->QueryInterface(s->sc, &IID_IDXGISwapChain3, (void **)&s->sc3);
      if (SUCCEEDED(hr) && s->sc3 != NULL)
         rtv_hr = d12p_present_rtv_create(dev, s);
      else if (SUCCEEDED(hr))
         hr = E_NOINTERFACE;
   }
   printf("D12P-PRESENT a%u test=%s fmt=%s buffers=%u size=%ux%u flags=0x%x sc_hr=0x%08lx rtv_hr=0x%08lx\n", idx,
          test, fmt_name, buffers, w, h, (unsigned)flags, (unsigned long)hr, (unsigned long)rtv_hr);
   if (FAILED(hr) || s->sc == NULL || s->sc3 == NULL) {
      snprintf(why, why_sz, "CreateSwapChainForHwnd %s %ux%u buffers=%u flags=0x%x hr=0x%08lx", fmt_name, w, h,
               buffers, (unsigned)flags, (unsigned long)hr);
      return 0;
   }
   if (FAILED(rtv_hr)) {
      snprintf(why, why_sz, "RTV heap %s buffers=%u hr=0x%08lx", fmt_name, buffers, (unsigned long)rtv_hr);
      return 0;
   }
   return 1;
}

static void
d12p_present_sc_close(D12P_PRESENT_SC *s)
{
   d12p_present_rtv_drop(s);
   if (s->sc3 != NULL)
      s->sc3->lpVtbl->Release(s->sc3);
   if (s->sc != NULL)
      s->sc->lpVtbl->Release(s->sc);
   memset(s, 0, sizeof(*s));
   d12p_present_pump();
}

/* 改尺寸：放出 RTV 堆之后 ResizeBuffers，按新缓冲重建 RTV，再核缓冲 0 的宽高 */
static int
d12p_present_resize_to(ID3D12Device *dev, D12P_PRESENT_SC *s, unsigned idx, const char *test, unsigned w,
                       unsigned h, char *why, size_t why_sz)
{
   ID3D12Resource *res = NULL;
   D3D12_RESOURCE_DESC rd;
   HRESULT hr, buf_hr = E_FAIL;

   memset(&rd, 0, sizeof(rd));
   d12p_present_rtv_drop(s);
   hr = s->sc->lpVtbl->ResizeBuffers(s->sc, 0, w, h, DXGI_FORMAT_UNKNOWN, 0);
   if (SUCCEEDED(hr)) {
      s->w = w;
      s->h = h;
      hr = d12p_present_rtv_create(dev, s);
      if (SUCCEEDED(hr)) {
         buf_hr = s->sc->lpVtbl->GetBuffer(s->sc, 0, &IID_ID3D12Resource, (void **)&res);
         memset(&rd, 0, sizeof(rd));
         if (SUCCEEDED(buf_hr) && res != NULL) {
            res->lpVtbl->GetDesc(res, &rd);
            res->lpVtbl->Release(res);
         }
      }
   }
   printf("D12P-PRESENT a%u test=%s resize=%ux%u hr=0x%08lx buf_hr=0x%08lx w=%llu h=%u\n", idx, test, w, h,
          (unsigned long)hr, (unsigned long)buf_hr, (unsigned long long)rd.Width, (unsigned)rd.Height);
   if (FAILED(hr)) {
      snprintf(why, why_sz, "ResizeBuffers(%ux%u) hr=0x%08lx", w, h, (unsigned long)hr);
      return 0;
   }
   if (buf_hr != S_OK || rd.Width != w || rd.Height != h) {
      snprintf(why, why_sz, "after ResizeBuffers(%ux%u) GetBuffer(0) hr=0x%08lx w=%llu h=%u", w, h,
               (unsigned long)buf_hr, (unsigned long long)rd.Width, (unsigned)rd.Height);
      return 0;
   }
   return 1;
}

/* 一个直接命令分配器与一张直接命令列表；队列由 d12p_present_prepare 建出。
 * 列表建成后立即关闭：分配器在有一张打开的列表时不能复位，每帧先复位分配器与列表。 */
static HRESULT
d12p_present_list_create(ID3D12Device *dev, ID3D12CommandAllocator **alloc, ID3D12GraphicsCommandList **cl)
{
   HRESULT hr;

   *alloc = NULL;
   *cl = NULL;
   hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                            (void **)alloc);
   if (FAILED(hr) || *alloc == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, *alloc, NULL,
                                       &IID_ID3D12GraphicsCommandList, (void **)cl);
   if (FAILED(hr) || *cl == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   return (*cl)->lpVtbl->Close(*cl);
}

/* 每帧在方块位置另画一次方块用的对象：一个带输入汇编标志的空根签名，按缓冲格式各一份
 * 管线状态（d12p_draw_pso_create_rtv，gfx_input_vs 与 gfx_interp_ps）与顶点缓冲。
 *
 * 用途：PIX 的 pixtool save-resource 从"绑定了渲染目标的事件"存出渲染目标（帮助原文
 * "Saves a resource from a given draw call"），只有清除没有绘制调用的一帧存不出。
 * 画法：顶点缓冲是铺满视口的四边形，z=0，TEXCOORD 恒为方块色的 (R, G)；gfx_interp_ps
 * 输出 (u, v, z, 1)，方块色的 B 是 0、A 是 1，与清除用的方块色四个分量相同。裁剪框取方块的
 * 矩形，着色的像素与清方块的矩形相同，因此画面的像素不变。
 *
 * 缓存只在一个子测试之内有效：子测试里第一次用到某格式时建出，之后各帧与各交换链共用，
 * present_loop 的建拆循环不随之建拆管线状态。每个子测试结束时由 d12p_present_after 调用
 * d12p_present_draw_drop 放掉整份，早于运行器在下一个子测试之前核对与重建设备：这些对象都挂在
 * 设备上，留到下一个子测试时，设备被移除后运行器放掉设备，引用数不归 0，"重建"拿到的仍是那台
 * 已被移除的设备（d12p_gfx_renew_device 的注释）。缓存不另外持有设备的引用；dev 只用于核对
 * 同一子测试里没有换设备。 */
typedef struct D12P_PRESENT_DRAW {
   ID3D12Device *dev;
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso[4]; /* 下标同 d12p_present_fmts */
   ID3D12Resource *vb[4];
} D12P_PRESENT_DRAW;

static D12P_PRESENT_DRAW d12p_present_draw;

/* 四边形的六个顶点，每个 20 字节（POSITION 三个浮点、TEXCOORD 两个浮点） */
#define D12P_PRESENT_DRAW_VB_BYTES (6u * 20u)

/* 放掉缓存的全部对象。放掉了对象时打一行 draw_released（个数），test 为空时不打印。 */
static void
d12p_present_draw_drop(unsigned idx, const char *test)
{
   D12P_PRESENT_DRAW *d = &d12p_present_draw;
   unsigned pso = 0, vb = 0, rs = 0;

   for (unsigned i = 0; i < 4; i++) {
      if (d->pso[i] != NULL) {
         d->pso[i]->lpVtbl->Release(d->pso[i]);
         pso++;
      }
      if (d->vb[i] != NULL) {
         d->vb[i]->lpVtbl->Release(d->vb[i]);
         vb++;
      }
   }
   if (d->rs != NULL) {
      d->rs->lpVtbl->Release(d->rs);
      rs = 1;
   }
   if (test != NULL && (pso || vb || rs))
      printf("D12P-PRESENT a%u test=%s draw_released pso=%u vb=%u rs=%u\n", idx, test, pso, vb, rs);
   memset(d, 0, sizeof(*d));
}

/* 取该设备、该格式的根签名、管线状态与顶点缓冲，没有时建出。建出时打印一行
 * draw_setup（各步的 hr）；失败时写 why 并返回 -1，成功时返回格式的下标。 */
static int
d12p_present_draw_get(ID3D12Device *dev, DXGI_FORMAT fmt, const float sq[4], char *why, size_t why_sz)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_PRESENT_DRAW *d = &d12p_present_draw;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   float verts[6][5];
   const char *stage = "";
   HRESULT rs_hr = S_OK, pso_hr = E_FAIL, vb_hr = E_FAIL;
   int fi = -1;

   for (unsigned i = 0; i < 4; i++) {
      if (d12p_present_fmts[i].fmt == fmt)
         fi = (int)i;
   }
   if (fi < 0) {
      snprintf(why, why_sz, "square draw: format %u is not in the swap chain format table", (unsigned)fmt);
      return -1;
   }
   if (d->dev != NULL && d->dev != dev) {
      snprintf(why, why_sz, "square draw: device changed within one subtest");
      return -1;
   }
   d->dev = dev;
   if (d->pso[fi] != NULL && d->vb[fi] != NULL)
      return fi;
   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps)) {
      snprintf(why, why_sz, "square draw: shader container missing");
      return -1;
   }
   if (d->rs == NULL) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &d->rs, &stage);
      if (SUCCEEDED(rs_hr) && d->rs == NULL)
         rs_hr = E_FAIL;
   }
   if (SUCCEEDED(rs_hr)) {
      pso_hr = d12p_draw_pso_create_rtv(dev, d->rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                        D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL, fmt,
                                        DXGI_FORMAT_UNKNOWN, &d->pso[fi]);
      if (SUCCEEDED(pso_hr) && d->pso[fi] == NULL)
         pso_hr = E_FAIL;
   }
   if (SUCCEEDED(pso_hr)) {
      d12p_draw_quad_fill(verts, -1.0f, -1.0f, 1.0f, 1.0f, sq[2], sq[0], sq[1]);
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &d->vb[fi]);
      if (SUCCEEDED(vb_hr) && d->vb[fi] == NULL)
         vb_hr = E_FAIL;
   }
   printf("D12P-PRESENT draw_setup fmt=%s rs_hr=0x%08lx rs_stage=%s pso_hr=0x%08lx vb_hr=0x%08lx\n",
          d12p_present_fmts[fi].name, (unsigned long)rs_hr, stage, (unsigned long)pso_hr, (unsigned long)vb_hr);
   if (FAILED(rs_hr) || FAILED(pso_hr) || FAILED(vb_hr)) {
      snprintf(why, why_sz, "square draw setup fmt=%s rs_hr=0x%08lx pso_hr=0x%08lx vb_hr=0x%08lx",
               d12p_present_fmts[fi].name, (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)vb_hr);
      return -1;
   }
   return fi;
}

/* 录一帧：当前缓冲从原状态转到 RENDER_TARGET，整张清底色、在方块位置清方块色，再以同色
 * 在同一矩形画一次方块（见 D12P_PRESENT_DRAW），再转到 PRESENT。返回这一帧的缓冲下标；
 * 失败时返回 -1 并写 why。 */
static int
d12p_present_record(ID3D12Device *dev, D12P_PRESENT_SC *s, ID3D12GraphicsCommandList *cl, int square_x, char *why,
                    size_t why_sz)
{
   const UINT b = s->sc3->lpVtbl->GetCurrentBackBufferIndex(s->sc3);
   ID3D12Resource *res = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   D3D12_RECT sq_rect;
   float bg[4], sq[4];
   D3D12_VIEWPORT vp;
   D3D12_VERTEX_BUFFER_VIEW vbv;
   HRESULT hr;
   int fi;

   if (b >= s->buffers || b >= D12P_PRESENT_MAX_BUFFERS) {
      snprintf(why, why_sz, "back buffer index=%u buffers=%u", b, s->buffers);
      return -1;
   }
   d12p_present_clear_colors(s->fmt, bg, sq);
   fi = d12p_present_draw_get(dev, s->fmt, sq, why, why_sz);
   if (fi < 0)
      return -1;
   hr = s->sc->lpVtbl->GetBuffer(s->sc, b, &IID_ID3D12Resource, (void **)&res);
   if (FAILED(hr) || res == NULL) {
      snprintf(why, why_sz, "GetBuffer(%u) hr=0x%08lx", b, (unsigned long)hr);
      return -1;
   }
   rtv = d12p_tex_desc_slot(s->rtv_heap, b,
                            dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV));
   sq_rect.left = square_x;
   sq_rect.top = (LONG)D12P_PRESENT_SQ_Y;
   sq_rect.right = sq_rect.left + (LONG)D12P_PRESENT_SQ_SIZE;
   sq_rect.bottom = sq_rect.top + (LONG)D12P_PRESENT_SQ_SIZE;
   memset(&vp, 0, sizeof(vp));
   vp.Width = (float)s->w;
   vp.Height = (float)s->h;
   vp.MaxDepth = 1.0f;
   vbv = d12p_draw_vbv(d12p_present_draw.vb[fi], D12P_PRESENT_DRAW_VB_BYTES, 20);
   d12p_compute_transition(cl, res, s->state[b], D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, rtv, bg, 0, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, rtv, sq, 1, &sq_rect);
   /* 同色重画方块：铺满视口的四边形经裁剪框只留方块的矩形 */
   cl->lpVtbl->RSSetViewports(cl, 1, &vp);
   cl->lpVtbl->RSSetScissorRects(cl, 1, &sq_rect);
   cl->lpVtbl->SetGraphicsRootSignature(cl, d12p_present_draw.rs);
   cl->lpVtbl->SetPipelineState(cl, d12p_present_draw.pso[fi]);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
   d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
   s->state[b] = D3D12_RESOURCE_STATE_PRESENT;
   res->lpVtbl->Release(res);
   return (int)b;
}

/* 复位分配器与列表，录一帧，关闭并执行到完成，再 Present(sync, flags)。返回 Present 的
 * 返回值；前面任一步失败时返回那一步的返回值（原因写进 why）。 */
static HRESULT
d12p_present_frame(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12CommandAllocator *alloc,
                   ID3D12GraphicsCommandList *cl, D12P_PRESENT_SC *s, int square_x, UINT sync, UINT flags,
                   char *why, size_t why_sz)
{
   D12P_CMD_RUN run;
   HRESULT hr;

   hr = alloc->lpVtbl->Reset(alloc);
   if (FAILED(hr)) {
      snprintf(why, why_sz, "allocator reset hr=0x%08lx", (unsigned long)hr);
      return hr;
   }
   hr = cl->lpVtbl->Reset(cl, alloc, NULL);
   if (FAILED(hr)) {
      snprintf(why, why_sz, "list reset hr=0x%08lx", (unsigned long)hr);
      return hr;
   }
   if (d12p_present_record(dev, s, cl, square_x, why, why_sz) < 0)
      return E_FAIL;
   hr = cl->lpVtbl->Close(cl);
   if (FAILED(hr)) {
      snprintf(why, why_sz, "close hr=0x%08lx", (unsigned long)hr);
      return hr;
   }
   d12p_cmd_execute_wait(dev, q, cl, &run);
   if (run.wait != WAIT_OBJECT_0) {
      d12p_cmd_run_why(&run, why, why_sz);
      return E_FAIL;
   }
   hr = s->sc->lpVtbl->Present(s->sc, sync, flags);
   d12p_present_pump();
   if (FAILED(hr))
      snprintf(why, why_sz, "Present(%u, 0x%x) hr=0x%08lx", sync, flags, (unsigned long)hr);
   return hr;
}

/* 取两点的屏幕颜色并打印：窗口中心（缓冲坐标取宽高的一半）与方块中心 */
static int
d12p_present_sample(unsigned idx, const char *test, const D12P_PRESENT_SC *s, int square_x, char *why,
                    size_t why_sz)
{
   const unsigned bx = s->w / 2, by = s->h / 2;
   const unsigned sx = (unsigned)square_x + D12P_PRESENT_SQ_SIZE / 2;
   const unsigned sy = D12P_PRESENT_SQ_Y + D12P_PRESENT_SQ_SIZE / 2;
   const unsigned want_w = d12p_present_expect(s->w / 2, s->h / 2, square_x);
   const unsigned want_s = d12p_present_expect(sx, sy, square_x);
   const unsigned tol = d12p_present_tol(s->fmt);
   POINT pw, ps;
   unsigned got_w = 0xFFFFFFFFu, got_s = 0xFFFFFFFFu;
   unsigned diff_w, diff_s;

   memset(&pw, 0, sizeof(pw));
   memset(&ps, 0, sizeof(ps));

   if (d12p_present_screen_of(bx, by, s->w, s->h, &pw))
      got_w = d12p_present_screen_pixel(&pw);
   if (d12p_present_screen_of(sx, sy, s->w, s->h, &ps))
      got_s = d12p_present_screen_pixel(&ps);
   diff_w = d12p_present_color_diff(got_w, want_w);
   diff_s = d12p_present_color_diff(got_s, want_s);
   printf("D12P-PRESENT a%u test=%s point=window bx=%u by=%u screen=%ld,%ld expect=0x%06x got=0x%06x diff=%u tol=%u\n",
          idx, test, bx, by, (long)pw.x, (long)pw.y, want_w, got_w, diff_w, tol);
   printf("D12P-PRESENT a%u test=%s point=square bx=%u by=%u screen=%ld,%ld expect=0x%06x got=0x%06x diff=%u tol=%u\n",
          idx, test, sx, sy, (long)ps.x, (long)ps.y, want_s, got_s, diff_s, tol);
   if (diff_w > tol) {
      snprintf(why, why_sz, "window center expect=0x%06x got=0x%06x diff=%u tol=%u", want_w, got_w, diff_w, tol);
      return 0;
   }
   if (diff_s > tol) {
      snprintf(why, why_sz, "square center expect=0x%06x got=0x%06x diff=%u tol=%u", want_s, got_s, diff_s, tol);
      return 0;
   }
   return 1;
}

/* present_frames：B8G8R8A8_UNORM、FLIP_DISCARD、2 个缓冲，每帧整清底色并在 y=112 清一个
 * 32×32 的方块，方块每帧右移 4 像素；120 帧之后取屏幕上窗口中心与方块中心两点核对。 */
static void
d12p_present_frames(unsigned idx, ID3D12Device *dev)
{
   IDXGIFactory2 *f2 = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   D12P_PRESENT_SC s;
   char why[192] = "";
   HRESULT hr, present_hr = S_OK;
   int square_x = (int)D12P_PRESENT_SQ_X0, last_x = (int)D12P_PRESENT_SQ_X0;
   unsigned frames = 0;
   int pass = 1;

   memset(&s, 0, sizeof(s));
   if (!d12p_present_need_window(why, sizeof(why)) ||
       !d12p_present_prepare(idx, "present_frames", dev, &f2, &q, why, sizeof(why))) {
      d12p_present_release(f2, q);
      d12p_test("present_frames", 0, why);
      d12p_present_after(idx, "present_frames");
      return;
   }
   hr = d12p_present_list_create(dev, &alloc, &cl);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "list stage hr=0x%08lx", (unsigned long)hr);
      pass = 0;
   }
   if (pass && !d12p_present_sc_open(dev, f2, q, idx, "present_frames", "B8G8R8A8_UNORM",
                                     DXGI_FORMAT_B8G8R8A8_UNORM, 2, D12P_PRESENT_SIZE, D12P_PRESENT_SIZE, 0, &s,
                                     why, sizeof(why)))
      pass = 0;
   for (unsigned f = 0; pass && f < D12P_PRESENT_FRAMES; f++) {
      last_x = square_x;
      present_hr = d12p_present_frame(dev, q, alloc, cl, &s, square_x, 1, 0, why, sizeof(why));
      if (FAILED(present_hr)) {
         pass = 0;
         break;
      }
      frames++;
      square_x = d12p_present_square_next(square_x, s.w);
   }
   if (pass) {
      d12p_present_settle();
      pass = d12p_present_sample(idx, "present_frames", &s, last_x, why, sizeof(why));
   }
   printf("D12P-PRESENT a%u test=present_frames frames=%u present_hr=0x%08lx last_x=%d removed=0x%08lx\n", idx,
          frames, (unsigned long)present_hr, last_x, (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   d12p_present_sc_close(&s);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   d12p_present_release(f2, q);
   d12p_test("present_frames", pass, pass ? "" : why);
   d12p_present_after(idx, "present_frames");
}

/* present_formats：四种格式各建一个 FLIP_DISCARD、2 个缓冲的交换链，各 60 帧，取屏幕上
 * 窗口中心一点；FP16 的容差 8，其余 4 */
static void
d12p_present_formats(unsigned idx, ID3D12Device *dev)
{
   IDXGIFactory2 *f2 = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   char why[192] = "";
   HRESULT hr;
   int pass = 1;
   unsigned good = 0;

   if (!d12p_present_need_window(why, sizeof(why)) ||
       !d12p_present_prepare(idx, "present_formats", dev, &f2, &q, why, sizeof(why))) {
      d12p_present_release(f2, q);
      d12p_test("present_formats", 0, why);
      d12p_present_after(idx, "present_formats");
      return;
   }
   hr = d12p_present_list_create(dev, &alloc, &cl);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "list stage hr=0x%08lx", (unsigned long)hr);
      pass = 0;
   }
   for (unsigned f = 0; pass && f < 4; f++) {
      D12P_PRESENT_SC s;
      int square_x = (int)D12P_PRESENT_SQ_X0, last_x = (int)D12P_PRESENT_SQ_X0;
      unsigned frames = 0;
      HRESULT present_hr = S_OK;

      memset(&s, 0, sizeof(s));
      if (!d12p_present_sc_open(dev, f2, q, idx, "present_formats", d12p_present_fmts[f].name,
                                d12p_present_fmts[f].fmt, 2, D12P_PRESENT_SIZE, D12P_PRESENT_SIZE, 0, &s, why,
                                sizeof(why))) {
         d12p_present_sc_close(&s);
         pass = 0;
         break;
      }
      for (unsigned fr = 0; fr < D12P_PRESENT_FMT_FRAMES; fr++) {
         last_x = square_x;
         present_hr = d12p_present_frame(dev, q, alloc, cl, &s, square_x, 1, 0, why, sizeof(why));
         if (FAILED(present_hr))
            break;
         frames++;
         square_x = d12p_present_square_next(square_x, s.w);
      }
      if (frames == D12P_PRESENT_FMT_FRAMES) {
         d12p_present_settle();
         if (d12p_present_sample(idx, "present_formats", &s, last_x, why, sizeof(why)))
            good++;
         else
            pass = 0;
      } else if (pass) {
         snprintf(why, sizeof(why), "fmt=%s frames=%u present_hr=0x%08lx", d12p_present_fmts[f].name, frames,
                  (unsigned long)present_hr);
         pass = 0;
      }
      d12p_present_sc_close(&s);
   }
   printf("D12P-PRESENT a%u test=present_formats ok=%u total=4 frames=%u removed=0x%08lx\n", idx, good,
          D12P_PRESENT_FMT_FRAMES, (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   d12p_present_release(f2, q);
   d12p_test("present_formats", pass, pass ? "" : why);
   d12p_present_after(idx, "present_formats");
}

/* 窗口所在的显示器是不是设备所在适配器的一个输出：按设备的 LUID 经 EnumAdapterByLuid
 * 找到适配器，逐个输出比对 DXGI_OUTPUT_DESC::Monitor 与 MonitorFromWindow 的回答。
 * 取不到适配器或输出时按"不是"回答（WARP 没有输出）。比对的结果与两个句柄打印一行，
 * 行里的 test= 取调用方给的 test（present_interval 与 present_gate 共用这一份判定）。 */
static int
d12p_present_window_on_adapter(unsigned idx, ID3D12Device *dev, IDXGIFactory2 *f2, const char *test)
{
   IDXGIFactory4 *f4 = NULL;
   IDXGIAdapter1 *a = NULL;
   HMONITOR mon = MonitorFromWindow(d12p_present_hwnd, MONITOR_DEFAULTTONEAREST);
   HRESULT fhr, ahr = E_FAIL;
   unsigned outputs = 0;
   int on = 0;
   LUID luid;

   memset(&luid, 0, sizeof(luid));
   (void)dev->lpVtbl->GetAdapterLuid(dev, &luid);
   fhr = f2->lpVtbl->QueryInterface(f2, &IID_IDXGIFactory4, (void **)&f4);
   if (SUCCEEDED(fhr) && f4 != NULL)
      ahr = f4->lpVtbl->EnumAdapterByLuid(f4, luid, &IID_IDXGIAdapter1, (void **)&a);
   for (unsigned o = 0; a != NULL && !on && o < 16; o++) {
      IDXGIOutput *out = NULL;
      DXGI_OUTPUT_DESC od;

      if (FAILED(a->lpVtbl->EnumOutputs(a, o, &out)) || out == NULL)
         break;
      outputs++;
      memset(&od, 0, sizeof(od));
      if (SUCCEEDED(out->lpVtbl->GetDesc(out, &od)) && od.Monitor == mon)
         on = 1;
      out->lpVtbl->Release(out);
   }
   printf("D12P-PRESENT a%u test=%s window_monitor=%p luid=%lx:%lx factory4_hr=0x%08lx "
          "adapter_hr=0x%08lx outputs_checked=%u window_on_adapter=%d\n",
          idx, test, (void *)mon, (unsigned long)luid.HighPart, (unsigned long)luid.LowPart, (unsigned long)fhr,
          (unsigned long)ahr, outputs, on);
   if (a != NULL)
      a->lpVtbl->Release(a);
   if (f4 != NULL)
      f4->lpVtbl->Release(f4);
   return on;
}

/* present_interval：一张 B8G8R8A8_UNORM、3 个缓冲的交换链上，同步间隔 0、1、2 各 60 帧，
 * 打印平均帧间隔与主显示器的刷新周期；间隔 1 落在刷新周期的 0.8～1.25 倍为通过。间隔 2
 * 的判据看窗口所在的显示器属于哪个适配器：属于设备所在的适配器时落在 1.6～2.5 倍为通过；
 * 不属于时运行时与合成会把间隔 2 当作 1 处理（这不在被测驱动能决定的范围内），落在
 * 0.8～2.5 倍都为通过，落在 0.8～1.6 倍时打印 treated_as_1=1。间隔 0 只打印。 */
static void
d12p_present_interval(unsigned idx, ID3D12Device *dev)
{
   static const UINT syncs[3] = { 0, 1, 2 };
   const unsigned long long refresh = d12p_present_refresh_us();
   IDXGIFactory2 *f2 = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   D12P_PRESENT_SC s;
   char why[192] = "";
   HRESULT hr;
   int pass = 1;
   int on_adapter;
   unsigned long long sync2_min;

   memset(&s, 0, sizeof(s));
   if (!d12p_present_need_window(why, sizeof(why)) ||
       !d12p_present_prepare(idx, "present_interval", dev, &f2, &q, why, sizeof(why))) {
      d12p_present_release(f2, q);
      d12p_test("present_interval", 0, why);
      d12p_present_after(idx, "present_interval");
      return;
   }
   if (refresh == 0ull) {
      printf("TEST %-12s SKIP a%u reason=no_refresh\n", "present_interval", idx);
      d12p_present_release(f2, q);
      d12p_present_after(idx, "present_interval");
      return;
   }
   on_adapter = d12p_present_window_on_adapter(idx, dev, f2, "present_interval");
   sync2_min = on_adapter ? 1600ull : 800ull;
   hr = d12p_present_list_create(dev, &alloc, &cl);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "list stage hr=0x%08lx", (unsigned long)hr);
      pass = 0;
   }
   if (pass && !d12p_present_sc_open(dev, f2, q, idx, "present_interval", "B8G8R8A8_UNORM",
                                     DXGI_FORMAT_B8G8R8A8_UNORM, 3, D12P_PRESENT_SIZE, D12P_PRESENT_SIZE, 0, &s,
                                     why, sizeof(why)))
      pass = 0;
   for (unsigned k = 0; k < 3 && pass; k++) {
      int square_x = (int)D12P_PRESENT_SQ_X0;
      unsigned frames = 0;
      unsigned long long t0, us, avg, per_mille = 0ull;
      HRESULT present_hr = S_OK;
      unsigned treated_as_1 = 0;

      t0 = d12p_ticks();
      for (unsigned f = 0; f < D12P_PRESENT_INT_FRAMES; f++) {
         present_hr = d12p_present_frame(dev, q, alloc, cl, &s, square_x, syncs[k], 0, why, sizeof(why));
         if (FAILED(present_hr))
            break;
         frames++;
         square_x = d12p_present_square_next(square_x, s.w);
      }
      us = d12p_us_since(t0);
      avg = frames != 0 ? us / frames : 0ull;
      if (refresh != 0ull)
         per_mille = avg * 1000ull / refresh;
      if (syncs[k] == 2 && !on_adapter && per_mille >= 800ull && per_mille < 1600ull)
         treated_as_1 = 1;
      printf("D12P-PRESENT a%u test=present_interval sync=%u frames=%u avg_us=%llu refresh_us=%llu "
             "ratio_per_mille=%llu present_hr=0x%08lx treated_as_1=%u\n",
             idx, syncs[k], frames, avg, refresh, per_mille, (unsigned long)present_hr, treated_as_1);
      if (frames != D12P_PRESENT_INT_FRAMES) {
         pass = 0;
         break;
      }
      if (syncs[k] == 1 && (per_mille < 800ull || per_mille > 1250ull)) {
         snprintf(why, sizeof(why), "sync=1 avg_us=%llu refresh_us=%llu ratio_per_mille=%llu", avg, refresh,
                  per_mille);
         pass = 0;
      } else if (syncs[k] == 2 && (per_mille < sync2_min || per_mille > 2500ull)) {
         snprintf(why, sizeof(why), "sync=2 avg_us=%llu refresh_us=%llu ratio_per_mille=%llu window_on_adapter=%d",
                  avg, refresh, per_mille, on_adapter);
         pass = 0;
      }
   }
   d12p_present_sc_close(&s);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   d12p_present_release(f2, q);
   d12p_test("present_interval", pass, pass ? "" : why);
   d12p_present_after(idx, "present_interval");
}

/* present_tearing：撕裂支持时建含 ALLOW_TEARING 标志的交换链，Present(0, ALLOW_TEARING)
 * 60 帧判 S_OK；不支持时打 SKIP 与 reason=no_tearing。 */
static void
d12p_present_tearing(unsigned idx, ID3D12Device *dev)
{
   IDXGIFactory2 *f2 = NULL;
   IDXGIFactory5 *f5 = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   BOOL tearing = FALSE;
   D12P_PRESENT_SC s;
   char why[192] = "";
   HRESULT hr, thr = E_NOINTERFACE;
   int pass = 1;

   memset(&s, 0, sizeof(s));
   if (!d12p_present_need_window(why, sizeof(why)) ||
       !d12p_present_prepare(idx, "present_tearing", dev, &f2, &q, why, sizeof(why))) {
      d12p_present_release(f2, q);
      d12p_test("present_tearing", 0, why);
      d12p_present_after(idx, "present_tearing");
      return;
   }
   thr = f2->lpVtbl->QueryInterface(f2, &IID_IDXGIFactory5, (void **)&f5);
   if (SUCCEEDED(thr) && f5 != NULL) {
      thr = f5->lpVtbl->CheckFeatureSupport(f5, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, (UINT)sizeof(tearing));
      f5->lpVtbl->Release(f5);
   } else if (SUCCEEDED(thr)) {
      thr = E_NOINTERFACE;
   }
   if (FAILED(thr) || !tearing) {
      printf("TEST %-12s SKIP a%u reason=no_tearing tearing_hr=0x%08lx allow_tearing=%d\n", "present_tearing", idx,
             (unsigned long)thr, (int)tearing);
      d12p_present_release(f2, q);
      d12p_present_after(idx, "present_tearing");
      return;
   }
   hr = d12p_present_list_create(dev, &alloc, &cl);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "list stage hr=0x%08lx", (unsigned long)hr);
      pass = 0;
   }
   if (pass && !d12p_present_sc_open(dev, f2, q, idx, "present_tearing", "B8G8R8A8_UNORM",
                                     DXGI_FORMAT_B8G8R8A8_UNORM, 2, D12P_PRESENT_SIZE, D12P_PRESENT_SIZE,
                                     DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING, &s, why, sizeof(why)))
      pass = 0;
   if (pass) {
      int square_x = (int)D12P_PRESENT_SQ_X0;
      unsigned frames = 0;
      HRESULT present_hr = S_OK;

      for (unsigned f = 0; f < D12P_PRESENT_TEAR_FRAMES; f++) {
         present_hr = d12p_present_frame(dev, q, alloc, cl, &s, square_x, 0, DXGI_PRESENT_ALLOW_TEARING, why,
                                         sizeof(why));
         if (FAILED(present_hr))
            break;
         frames++;
         square_x = d12p_present_square_next(square_x, s.w);
      }
      printf("D12P-PRESENT a%u test=present_tearing frames=%u present_hr=0x%08lx tearing=1\n", idx, frames,
             (unsigned long)present_hr);
      if (frames != D12P_PRESENT_TEAR_FRAMES)
         pass = 0;
   }
   d12p_present_sc_close(&s);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   d12p_present_release(f2, q);
   d12p_test("present_tearing", pass, pass ? "" : why);
   d12p_present_after(idx, "present_tearing");
}

/* present_resize：呈现中把缓冲 256 → 192 → 256 改尺寸（STRETCH 缩放），每一段之后呈现
 * 10 帧，判每次 Present 为 S_OK 与窗口中心色。 */
static void
d12p_present_resize(unsigned idx, ID3D12Device *dev)
{
   IDXGIFactory2 *f2 = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   D12P_PRESENT_SC s;
   char why[192] = "";
   HRESULT hr;
   int pass = 1;

   memset(&s, 0, sizeof(s));
   if (!d12p_present_need_window(why, sizeof(why)) ||
       !d12p_present_prepare(idx, "present_resize", dev, &f2, &q, why, sizeof(why))) {
      d12p_present_release(f2, q);
      d12p_test("present_resize", 0, why);
      d12p_present_after(idx, "present_resize");
      return;
   }
   hr = d12p_present_list_create(dev, &alloc, &cl);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "list stage hr=0x%08lx", (unsigned long)hr);
      pass = 0;
   }
   if (pass && !d12p_present_sc_open(dev, f2, q, idx, "present_resize", "B8G8R8A8_UNORM",
                                     DXGI_FORMAT_B8G8R8A8_UNORM, 2, D12P_PRESENT_SIZE, D12P_PRESENT_SIZE, 0, &s,
                                     why, sizeof(why)))
      pass = 0;
   for (unsigned step = 0; step < 3 && pass; step++) {
      int square_x = (int)D12P_PRESENT_SQ_X0, last_x = (int)D12P_PRESENT_SQ_X0;
      unsigned frames = 0;
      HRESULT present_hr = S_OK;

      if (step == 1 && !d12p_present_resize_to(dev, &s, idx, "present_resize", D12P_PRESENT_SMALL, D12P_PRESENT_SMALL,
                                               why, sizeof(why))) {
         pass = 0;
         break;
      }
      if (step == 2 && !d12p_present_resize_to(dev, &s, idx, "present_resize", D12P_PRESENT_SIZE, D12P_PRESENT_SIZE,
                                               why, sizeof(why))) {
         pass = 0;
         break;
      }
      for (unsigned f = 0; f < D12P_PRESENT_RESIZE_FRAMES; f++) {
         last_x = square_x;
         present_hr = d12p_present_frame(dev, q, alloc, cl, &s, square_x, 1, 0, why, sizeof(why));
         if (FAILED(present_hr))
            break;
         frames++;
         square_x = d12p_present_square_next(square_x, s.w);
      }
      if (frames != D12P_PRESENT_RESIZE_FRAMES) {
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "size=%ux%u frames=%u present_hr=0x%08lx", s.w, s.h, frames,
                     (unsigned long)present_hr);
         pass = 0;
         break;
      }
      d12p_present_settle();
      if (!d12p_present_sample(idx, "present_resize", &s, last_x, why, sizeof(why)))
         pass = 0;
   }
   d12p_present_sc_close(&s);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   d12p_present_release(f2, q);
   d12p_test("present_resize", pass, pass ? "" : why);
   d12p_present_after(idx, "present_resize");
}

/* present_loop：建拆交换链 50 次，每次呈现 1 帧，打印前后的句柄数与私有字节数；每次
 * 都建成、都呈现成功且句柄数不比循环前多出 6 个以上为通过。x64 模拟层按线程持有的句柄
 * 加上合成器在几十次呈现之间建的一两个一次性对象占去这 6 个余量（`D12P_PRESENT_LOOP_SLACK`）。 */
static void
d12p_present_loop(unsigned idx, ID3D12Device *dev)
{
   IDXGIFactory2 *f2 = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   D12P_HTYPES types0, types1;
   static char table0[2560], table1[2560], diff[4096];
   char why[192] = "";
   HRESULT hr, present_hr = S_OK;
   unsigned handles0 = 0, handles1 = 0, ok = 0;
   unsigned long long priv0 = 0ull, priv1 = 0ull;
   int pass = 1;

   if (!d12p_present_need_window(why, sizeof(why)) ||
       !d12p_present_prepare(idx, "present_loop", dev, &f2, &q, why, sizeof(why))) {
      d12p_present_release(f2, q);
      d12p_test("present_loop", 0, why);
      d12p_present_after(idx, "present_loop");
      return;
   }
   hr = d12p_present_list_create(dev, &alloc, &cl);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "list stage hr=0x%08lx", (unsigned long)hr);
      pass = 0;
   }
   /* 预热：建拆 4 次交换链并各呈现一帧，不计入 ok，用量也取自它们之后。DXGI 与合成器
    * 的前几次呈现会建立一次性对象（帧等待句柄与合成面），不计入循环的用量。 */
   for (unsigned i = 0; pass && i < 4; i++) {
      D12P_PRESENT_SC s;

      memset(&s, 0, sizeof(s));
      if (!d12p_present_sc_open(dev, f2, q, idx, "present_loop", "B8G8R8A8_UNORM", DXGI_FORMAT_B8G8R8A8_UNORM, 2,
                                D12P_PRESENT_SIZE, D12P_PRESENT_SIZE, 0, &s, why, sizeof(why))) {
         d12p_present_sc_close(&s);
         pass = 0;
         break;
      }
      present_hr = d12p_present_frame(dev, q, alloc, cl, &s, (int)D12P_PRESENT_SQ_X0, 1, 0, why, sizeof(why));
      d12p_present_sc_close(&s);
      if (FAILED(present_hr)) {
         pass = 0;
         break;
      }
   }
   d12p_handle_types(&types0);
   d12p_proc_usage(&handles0, &priv0);
   d12p_present_type_table(&types0, table0, sizeof(table0));
   printf("D12P-PRESENT a%u test=present_loop handle_types point=start %s\n", idx, table0);
   for (unsigned i = 0; pass && i < D12P_PRESENT_LOOP_N; i++) {
      D12P_PRESENT_SC s;

      memset(&s, 0, sizeof(s));
      if (!d12p_present_sc_open(dev, f2, q, idx, "present_loop", "B8G8R8A8_UNORM", DXGI_FORMAT_B8G8R8A8_UNORM, 2,
                                D12P_PRESENT_SIZE, D12P_PRESENT_SIZE, 0, &s, why, sizeof(why))) {
         d12p_present_sc_close(&s);
         pass = 0;
         break;
      }
      present_hr = d12p_present_frame(dev, q, alloc, cl, &s, (int)D12P_PRESENT_SQ_X0, 1, 0, why, sizeof(why));
      d12p_present_sc_close(&s);
      if (FAILED(present_hr)) {
         pass = 0;
         break;
      }
      ok++;
   }
   d12p_handle_types(&types1);
   d12p_proc_usage(&handles1, &priv1);
   d12p_present_type_table(&types1, table1, sizeof(table1));
   printf("D12P-PRESENT a%u test=present_loop handle_types point=end %s\n", idx, table1);
   d12p_present_type_diff(&types0, &types1, diff, sizeof(diff));
   printf("D12P-PRESENT a%u test=present_loop handle_types diff %s\n", idx, diff);
   printf("D12P-PRESENT a%u test=present_loop n=%u ok=%u handles=%u->%u private_bytes=%llu->%llu "
          "present_hr=0x%08lx\n",
          idx, D12P_PRESENT_LOOP_N, ok, handles0, handles1, priv0, priv1, (unsigned long)present_hr);
   if (pass && ok != D12P_PRESENT_LOOP_N) {
      snprintf(why, sizeof(why), "ok=%u n=%u", ok, D12P_PRESENT_LOOP_N);
      pass = 0;
   }
   if (pass && handles1 > handles0 + D12P_PRESENT_LOOP_SLACK) {
      snprintf(why, sizeof(why), "handles=%u->%u allowed=%u", handles0, handles1, handles0 + D12P_PRESENT_LOOP_SLACK);
      pass = 0;
   }
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   d12p_present_release(f2, q);
   d12p_test("present_loop", pass, pass ? "" : why);
   d12p_present_after(idx, "present_loop");
}

/* -present 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_present_tests[] = {
   { "present_factory", NULL, d12p_present_factory },
   { "present_create", d12p_present_create, NULL },
   { "present_resize0", d12p_present_resize0, NULL },
   { "present_frames", d12p_present_frames, NULL },
   { "present_formats", d12p_present_formats, NULL },
   { "present_interval", d12p_present_interval, NULL },
   { "present_tearing", d12p_present_tearing, NULL },
   { "present_resize", d12p_present_resize, NULL },
   { "present_loop", d12p_present_loop, NULL },
};
/* 本组的 gate：d12p_gfx_run_group 建出 11_0 设备、核心级判断之后调用。本组只测拥有探针
 * 窗口所在显示器的适配器：窗口不在本适配器的输出上时（例如虚拟显示器的间接显示适配器，
 * 没有输出，在它上面建交换链被系统以与驱动无关的错误拒绝），九项各打一行 SKIP 并写
 * reason=window_not_on_adapter，返回 0，运行器释放设备、不运行本组。给了 -warp 时不查
 * （电脑自测只用 WARP，WARP 没有输出，恒按不跳过处理）。工厂建不成时按"不跳过"处理并
 * 写一行原因：不因探针自身的问题跳过被测适配器。 */
static int
d12p_present_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx);

static const D12P_GROUP d12p_present_group = {
   d12p_present_tests, (unsigned)(sizeof(d12p_present_tests) / sizeof(d12p_present_tests[0])), d12p_present_gate,
};

static int
d12p_present_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   IDXGIFactory2 *f2 = NULL;
   HRESULT fhr;
   int on;

   (void)ctx;
   if (g_warp)
      return 1;
   fhr = CreateDXGIFactory2(0, &IID_IDXGIFactory2, (void **)&f2);
   if (FAILED(fhr) || f2 == NULL) {
      printf("D12P-PRESENT a%u test=present_gate factory_hr=0x%08lx reason=factory_failed keep_adapter=1\n", idx,
             (unsigned long)fhr);
      return 1;
   }
   on = d12p_present_window_on_adapter(idx, dev, f2, "present_gate");
   f2->lpVtbl->Release(f2);
   if (on)
      return 1;
   printf("D12P-PRESENT a%u test=present_gate window_on_adapter=0 reason=window_not_on_adapter\n", idx);
   d12p_gfx_skip_all(idx, 0, "reason=window_not_on_adapter", &d12p_present_group);
   return 0;
}

/* 运行 -present：开窗口，经图形组的运行器跑九个子测试，关窗口。没给 -warp 且没有任何
 * 适配器拥有探针窗口所在的显示器时（九项全被 gate 跳过），补一行 present_gate 的 FAIL，
 * 让运行结果反映出探针窗口落在了没有目标适配器接管的显示器上。 */
static void
d12p_present_run(PfnD3D12CreateDevice create12)
{
   int ran;

   d12p_present_window_open();
   ran = d12p_gfx_run_group(create12, &d12p_present_group);
   d12p_present_draw_drop(0, NULL); /* 各子测试结束时已放掉；这里只兜底 */
   d12p_present_window_close();
   if (!g_warp && !ran)
      d12p_test("present_gate", 0, "no target adapter owns the monitor of the probe window");
}

/* ---- -dflip ----------------------------------------------------------------
 * 本组只有一个子测试 dflip_run，铺满屏幕呈现：无边框窗口铺满主显示器（给 -size <n>
 * 时改为居中的 n×n 窗口，供电脑上自测），在它上面建 FLIP_DISCARD、3 个缓冲、
 * B8G8R8A8_UNORM 的交换链；每帧整张清 RGB(64,64,64)、在屏幕中线上清一个 48×48 的
 * 方块 RGB(0,160,0)，方块每帧右移 4 像素，再 Present(1, 0)。缺省运行 20 秒，给
 * -seconds <n> 时按它。每秒打印一次 IDXGISwapChainMedia::GetFrameStatisticsMedia 的
 * CompositionMode、PresentCount 与这一秒里 Present 的 hr。
 *
 * 本组不判直接翻转：直接翻转由 dwm 询问、内核选段与翻页核对决定，探针这一侧只送
 * 画面。开发板上由人工按内核的呈现计数与 tools\board\dflip-trace.ps1 采到的事件
 * 判读（docs\d3d12\testing\probe-graphics\）。
 *
 * 只跑第一个目标适配器：全屏窗口只在开始时进入一次、结束时退出一次，运行时长就是
 * -seconds 指定的时长；各目标适配器各跑一遍会把全屏时间成倍拉长。
 */

/* 方块的边长、每帧右移的像素数与起点（"探针的画面"第 3 条）：边长 48、每帧右移 4、
 * 起点 16，越过缓冲宽度减 48 时回到 16 */
#define D12P_DFLIP_SQ_SIZE 48
#define D12P_DFLIP_SQ_STEP 4
#define D12P_DFLIP_SQ_X0   16
/* 交换链的缓冲数与缺省运行时长（秒） */
#define D12P_DFLIP_BUFFERS        3u
#define D12P_DFLIP_SECONDS_DEFAULT 20u
/* 帧数上限：只防时钟取不到时死循环，按 60 帧/秒算约一小时 */
#define D12P_DFLIP_MAX_FRAMES 220000u

static int g_dflip;          /* -dflip：铺满屏幕的一组（11_0 设备；-warp 时测 WARP） */
static unsigned g_dflip_seconds = D12P_DFLIP_SECONDS_DEFAULT; /* -seconds <n>，1～3600 */
static unsigned g_dflip_size; /* -size <n>：非 0 时窗口改为 n×n（电脑上自测） */

/* 本组的窗口：铺满主显示器或 n×n；组开始时建，组结束时关 */
static HWND d12p_dflip_hwnd;
static HBRUSH d12p_dflip_brush;
static DWORD d12p_dflip_win_err;
static unsigned d12p_dflip_w, d12p_dflip_h;
static const WCHAR d12p_dflip_class[] = L"d3d12probe_dflip";

/* 开窗口：无边框、置顶、不抢焦点、不进任务栏。不给 -size 时铺满主显示器（主显示器
 * 的左上角在屏幕 (0,0)），给 -size <n> 时是主显示器正中 n×n 的窗口。 */
static void
d12p_dflip_window_open(void)
{
   WNDCLASSEXW wc;
   const HINSTANCE inst = GetModuleHandleW(NULL);
   POINT center;
   int x = 0, y = 0;
   unsigned w, h;

   if (g_dflip_size != 0) {
      w = h = g_dflip_size;
      x = (GetSystemMetrics(SM_CXSCREEN) - (int)w) / 2;
      y = (GetSystemMetrics(SM_CYSCREEN) - (int)h) / 2;
      if (x < 0)
         x = 0;
      if (y < 0)
         y = 0;
   } else {
      w = (unsigned)GetSystemMetrics(SM_CXSCREEN);
      h = (unsigned)GetSystemMetrics(SM_CYSCREEN);
   }
   /* 取不到显示器的尺寸（没有桌面会话）时退到 64×64 的窗口：建不出窗口时本组记失败。 */
   if (w < 64u)
      w = 64u;
   if (h < 64u)
      h = 64u;
   d12p_dflip_w = w;
   d12p_dflip_h = h;

   d12p_dflip_brush = CreateSolidBrush(D12P_PRESENT_BG);
   memset(&wc, 0, sizeof(wc));
   wc.cbSize = (UINT)sizeof(wc);
   wc.lpfnWndProc = d12p_present_wndproc;
   wc.hInstance = inst;
   wc.hbrBackground = d12p_dflip_brush;
   wc.lpszClassName = d12p_dflip_class;
   if (d12p_dflip_brush == NULL || RegisterClassExW(&wc) == 0) {
      d12p_dflip_win_err = GetLastError();
      printf("D12P-DFLIP window class=d3d12probe_dflip register failed err=%lu\n",
             (unsigned long)d12p_dflip_win_err);
      return;
   }
   d12p_dflip_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, d12p_dflip_class,
                                     L"d3d12probe -dflip", WS_POPUP, x, y, (int)w, (int)h, NULL, NULL, inst,
                                     NULL);
   if (d12p_dflip_hwnd == NULL) {
      d12p_dflip_win_err = GetLastError();
      printf("D12P-DFLIP window create failed err=%lu\n", (unsigned long)d12p_dflip_win_err);
      return;
   }
   ShowWindow(d12p_dflip_hwnd, SW_SHOWNOACTIVATE);
   UpdateWindow(d12p_dflip_hwnd);
   /* 等合成把窗口送上屏，再取屏幕中心一点的颜色核对底色；只打印，不判定 */
   d12p_present_pump();
   (void)DwmFlush();
   center.x = x + (LONG)(w / 2u);
   center.y = y + (LONG)(h / 2u);
   printf("D12P-DFLIP window x=%d y=%d w=%u h=%u bg=0x%06x fullscreen=%d screen=0x%06x\n", x, y, w, h, 0x404040u,
          g_dflip_size == 0 ? 1 : 0, d12p_present_screen_pixel(&center));
}

static void
d12p_dflip_window_close(void)
{
   if (d12p_dflip_hwnd != NULL) {
      DestroyWindow(d12p_dflip_hwnd);
      d12p_dflip_hwnd = NULL;
      d12p_present_pump();
   }
   UnregisterClassW(d12p_dflip_class, GetModuleHandleW(NULL));
   if (d12p_dflip_brush != NULL) {
      DeleteObject(d12p_dflip_brush);
      d12p_dflip_brush = NULL;
   }
}

/* 子测试开始前核对窗口。没有窗口时把原因写进 why 并返回 0。 */
static int
d12p_dflip_need_window(char *why, size_t why_sz)
{
   if (d12p_dflip_hwnd != NULL)
      return 1;
   snprintf(why, why_sz, "no window: err=%lu", (unsigned long)d12p_dflip_win_err);
   return 0;
}

/* 一次 -dflip 用的交换链、它的 RTV 堆与每个缓冲的当前状态 */
typedef struct D12P_DFLIP_SC {
   IDXGISwapChain1 *sc;         /* 建立与 Present */
   IDXGISwapChain3 *sc3;        /* 取当前缓冲的下标 */
   IDXGISwapChainMedia *media;  /* 每秒取媒体帧统计；取不到时为 NULL，原因在 media_hr */
   HRESULT media_hr;            /* QueryInterface(IID_IDXGISwapChainMedia) 的返回值 */
   ID3D12DescriptorHeap *rtv_heap;
   unsigned buffers;            /* 建出的缓冲数 */
   unsigned w, h;               /* 缓冲的宽高 */
   D3D12_RESOURCE_STATES state[D12P_PRESENT_MAX_BUFFERS];
} D12P_DFLIP_SC;

/* 按当前的缓冲建 RTV 堆，并把每个缓冲的状态记成 COMMON */
static HRESULT
d12p_dflip_rtv_create(ID3D12Device *dev, D12P_DFLIP_SC *s)
{
   UINT inc;
   HRESULT hr;

   s->rtv_heap = NULL;
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, s->buffers, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                           &s->rtv_heap);
   if (FAILED(hr) || s->rtv_heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   for (unsigned b = 0; b < s->buffers; b++) {
      ID3D12Resource *res = NULL;

      hr = s->sc->lpVtbl->GetBuffer(s->sc, b, &IID_ID3D12Resource, (void **)&res);
      if (FAILED(hr) || res == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      dev->lpVtbl->CreateRenderTargetView(dev, res, NULL, d12p_tex_desc_slot(s->rtv_heap, b, inc));
      res->lpVtbl->Release(res);
      s->state[b] = D3D12_RESOURCE_STATE_COMMON;
   }
   return S_OK;
}

/* 建交换链（FLIP_DISCARD、3 个缓冲、B8G8R8A8_UNORM、STRETCH 缩放、透明度
 * UNSPECIFIED、不带标志）、取 IDXGISwapChain3 与 IDXGISwapChainMedia、建 RTV 堆。
 * 取不到媒体接口时不判失败：本组的统计行照常打印，字段写 stats_hr。 */
static int
d12p_dflip_sc_open(ID3D12Device *dev, IDXGIFactory2 *f2, ID3D12CommandQueue *q, unsigned idx, D12P_DFLIP_SC *s,
                   char *why, size_t why_sz)
{
   DXGI_SWAP_CHAIN_DESC1 d;
   HRESULT hr = E_FAIL, rtv_hr = E_FAIL;

   memset(s, 0, sizeof(*s));
   s->media_hr = E_NOINTERFACE;
   s->buffers = D12P_DFLIP_BUFFERS;
   s->w = d12p_dflip_w;
   s->h = d12p_dflip_h;
   memset(&d, 0, sizeof(d));
   d.Width = s->w;
   d.Height = s->h;
   d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   d.Stereo = FALSE;
   d.SampleDesc.Count = 1;
   d.SampleDesc.Quality = 0;
   d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
   d.BufferCount = s->buffers;
   d.Scaling = DXGI_SCALING_STRETCH;
   d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
   d.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
   d.Flags = 0;
   hr = f2->lpVtbl->CreateSwapChainForHwnd(f2, (IUnknown *)q, d12p_dflip_hwnd, &d, NULL, NULL, &s->sc);
   if (SUCCEEDED(hr) && s->sc != NULL) {
      hr = s->sc->lpVtbl->QueryInterface(s->sc, &IID_IDXGISwapChain3, (void **)&s->sc3);
      if (SUCCEEDED(hr) && s->sc3 != NULL) {
         s->media_hr = s->sc->lpVtbl->QueryInterface(s->sc, &IID_IDXGISwapChainMedia, (void **)&s->media);
         if (FAILED(s->media_hr))
            s->media = NULL;
         rtv_hr = d12p_dflip_rtv_create(dev, s);
      } else if (SUCCEEDED(hr)) {
         hr = E_NOINTERFACE;
      }
   }
   printf("D12P-DFLIP a%u test=dflip_run fmt=B8G8R8A8_UNORM effect=flip_discard buffers=%u size=%ux%u "
          "flags=0x0 sc_hr=0x%08lx media_hr=0x%08lx rtv_hr=0x%08lx\n",
          idx, s->buffers, s->w, s->h, (unsigned long)hr, (unsigned long)s->media_hr, (unsigned long)rtv_hr);
   if (FAILED(hr) || s->sc == NULL || s->sc3 == NULL) {
      snprintf(why, why_sz, "CreateSwapChainForHwnd %ux%u buffers=%u hr=0x%08lx", s->w, s->h, s->buffers,
               (unsigned long)hr);
      return 0;
   }
   if (FAILED(rtv_hr)) {
      snprintf(why, why_sz, "RTV heap buffers=%u hr=0x%08lx", s->buffers, (unsigned long)rtv_hr);
      return 0;
   }
   return 1;
}

static void
d12p_dflip_sc_close(D12P_DFLIP_SC *s)
{
   if (s->rtv_heap != NULL)
      s->rtv_heap->lpVtbl->Release(s->rtv_heap);
   if (s->media != NULL)
      s->media->lpVtbl->Release(s->media);
   if (s->sc3 != NULL)
      s->sc3->lpVtbl->Release(s->sc3);
   if (s->sc != NULL)
      s->sc->lpVtbl->Release(s->sc);
   memset(s, 0, sizeof(*s));
   d12p_present_pump();
}

/* 下一帧方块的左边：右移 4 像素，越过缓冲宽度减 48 时回到 16 */
static int
d12p_dflip_square_next(int x, unsigned w)
{
   x += (int)D12P_DFLIP_SQ_STEP;
   if (x > (int)w - (int)D12P_DFLIP_SQ_SIZE)
      x = (int)D12P_DFLIP_SQ_X0;
   return x;
}

/* 录一帧：当前缓冲从原状态转到 RENDER_TARGET，整张清底色、在屏幕中线上清一个 48×48
 * 的方块，再转到 PRESENT。返回这一帧的缓冲下标；失败时返回 -1 并写 why。 */
static int
d12p_dflip_record(ID3D12Device *dev, D12P_DFLIP_SC *s, ID3D12GraphicsCommandList *cl, int square_x, char *why,
                  size_t why_sz)
{
   const UINT b = s->sc3->lpVtbl->GetCurrentBackBufferIndex(s->sc3);
   const float c8 = 1.0f / 255.0f;
   ID3D12Resource *res = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   D3D12_RECT sq_rect;
   float bg[4], sq[4];
   HRESULT hr;

   if (b >= s->buffers || b >= D12P_PRESENT_MAX_BUFFERS) {
      snprintf(why, why_sz, "back buffer index=%u buffers=%u", b, s->buffers);
      return -1;
   }
   hr = s->sc->lpVtbl->GetBuffer(s->sc, b, &IID_ID3D12Resource, (void **)&res);
   if (FAILED(hr) || res == NULL) {
      snprintf(why, why_sz, "GetBuffer(%u) hr=0x%08lx", b, (unsigned long)hr);
      return -1;
   }
   rtv = d12p_tex_desc_slot(s->rtv_heap, b,
                            dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV));
   /* 方块在屏幕中线上：上下各留一半 */
   sq_rect.left = square_x;
   sq_rect.top = ((LONG)s->h - (LONG)D12P_DFLIP_SQ_SIZE) / 2;
   sq_rect.right = sq_rect.left + (LONG)D12P_DFLIP_SQ_SIZE;
   sq_rect.bottom = sq_rect.top + (LONG)D12P_DFLIP_SQ_SIZE;
   /* B8G8R8A8_UNORM 的两个清屏色：底色 RGB(64,64,64) 与方块色 RGB(0,160,0) */
   bg[0] = bg[1] = bg[2] = 64.0f * c8;
   bg[3] = 1.0f;
   sq[0] = 0.0f;
   sq[1] = 160.0f * c8;
   sq[2] = 0.0f;
   sq[3] = 1.0f;
   d12p_compute_transition(cl, res, s->state[b], D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, rtv, bg, 0, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, rtv, sq, 1, &sq_rect);
   d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
   s->state[b] = D3D12_RESOURCE_STATE_PRESENT;
   res->lpVtbl->Release(res);
   return (int)b;
}

/* 复位分配器与列表，录一帧，关闭并执行到完成，再 Present(1, 0)。返回 Present 的
 * 返回值；前面任一步失败时返回那一步的返回值（原因写进 why）。 */
static HRESULT
d12p_dflip_frame(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12CommandAllocator *alloc,
                 ID3D12GraphicsCommandList *cl, D12P_DFLIP_SC *s, int square_x, char *why, size_t why_sz)
{
   D12P_CMD_RUN run;
   HRESULT hr;

   hr = alloc->lpVtbl->Reset(alloc);
   if (FAILED(hr)) {
      snprintf(why, why_sz, "allocator reset hr=0x%08lx", (unsigned long)hr);
      return hr;
   }
   hr = cl->lpVtbl->Reset(cl, alloc, NULL);
   if (FAILED(hr)) {
      snprintf(why, why_sz, "list reset hr=0x%08lx", (unsigned long)hr);
      return hr;
   }
   if (d12p_dflip_record(dev, s, cl, square_x, why, why_sz) < 0)
      return E_FAIL;
   hr = cl->lpVtbl->Close(cl);
   if (FAILED(hr)) {
      snprintf(why, why_sz, "close hr=0x%08lx", (unsigned long)hr);
      return hr;
   }
   d12p_cmd_execute_wait(dev, q, cl, &run);
   if (run.wait != WAIT_OBJECT_0) {
      d12p_cmd_run_why(&run, why, why_sz);
      return E_FAIL;
   }
   hr = s->sc->lpVtbl->Present(s->sc, 1, 0);
   d12p_present_pump();
   if (FAILED(hr))
      snprintf(why, why_sz, "Present(1, 0) hr=0x%08lx", (unsigned long)hr);
   return hr;
}

/* CompositionMode 的名字；只用于打印 */
static const char *
d12p_dflip_mode_name(DXGI_FRAME_PRESENTATION_MODE mode)
{
   switch (mode) {
   case DXGI_FRAME_PRESENTATION_MODE_COMPOSED:
      return "composed";
   case DXGI_FRAME_PRESENTATION_MODE_OVERLAY:
      return "overlay";
   case DXGI_FRAME_PRESENTATION_MODE_NONE:
      return "none";
   case DXGI_FRAME_PRESENTATION_MODE_COMPOSITION_FAILURE:
      return "composition_failure";
   default:
      return "unknown";
   }
}

/* 一次每秒的统计行：取 IDXGISwapChainMedia::GetFrameStatisticsMedia，打印
 * CompositionMode、PresentCount 与这一秒里 Present 的 hr。取不到统计接口或调用失败时
 * 只写 stats_hr，不写字段（失败时接口可能未写入结构，写了会把垃圾当成结果），也不判
 * 失败：直接翻转与合成模式由人工按内核计数与事件判读。 */
static void
d12p_dflip_stats_line(unsigned idx, const D12P_DFLIP_SC *s, unsigned second, unsigned long long elapsed_us,
                      unsigned frames, HRESULT present_hr)
{
   DXGI_FRAME_STATISTICS_MEDIA st;
   HRESULT shr = s->media_hr;

   memset(&st, 0, sizeof(st));
   if (s->media != NULL)
      shr = s->media->lpVtbl->GetFrameStatisticsMedia(s->media, &st);
   if (SUCCEEDED(shr))
      printf("D12P-DFLIP a%u test=dflip_run second=%u elapsed_us=%llu frames=%u present_hr=0x%08lx "
             "stats_hr=0x%08lx mode=%s present_count=%u\n",
             idx, second, elapsed_us, frames, (unsigned long)present_hr, (unsigned long)shr,
             d12p_dflip_mode_name(st.CompositionMode), st.PresentCount);
   else
      printf("D12P-DFLIP a%u test=dflip_run second=%u elapsed_us=%llu frames=%u present_hr=0x%08lx "
             "stats_hr=0x%08lx mode=- present_count=-\n",
             idx, second, elapsed_us, frames, (unsigned long)present_hr, (unsigned long)shr);
}

/* dflip_run：铺满屏幕的呈现，缺省 20 秒。判据只有这一项：交换链、RTV 堆、队列、分配器
 * 与列表都建出，每一帧的 Present(1, 0) 都返回 S_OK，帧数够撑满 -seconds 的时长。统计行
 * 与媒体接口的返回值只打印，不判定。 */
static void
d12p_dflip_subtest(unsigned idx, ID3D12Device *dev)
{
   IDXGIFactory2 *f2 = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   D12P_DFLIP_SC s;
   HRESULT fhr = E_FAIL, qhr = E_FAIL, hr;
   HRESULT present_hr = S_OK;
   char why[192] = "";
   int square_x = (int)D12P_DFLIP_SQ_X0, last_x = square_x;
   unsigned frames = 0, seconds_printed = 0;
   unsigned long long t0, elapsed = 0ull;
   const unsigned long long limit_us = (unsigned long long)g_dflip_seconds * 1000000ull;
   int pass = 1;

   memset(&s, 0, sizeof(s));
   if (!d12p_dflip_need_window(why, sizeof(why))) {
      d12p_test("dflip_run", 0, why);
      return;
   }
   fhr = CreateDXGIFactory2(0, &IID_IDXGIFactory2, (void **)&f2);
   qhr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &q);
   printf("D12P-DFLIP a%u test=dflip_run seconds=%u factory_hr=0x%08lx queue_hr=0x%08lx\n", idx, g_dflip_seconds,
          (unsigned long)fhr, (unsigned long)qhr);
   if (FAILED(fhr) || f2 == NULL || FAILED(qhr) || q == NULL) {
      snprintf(why, sizeof(why), "factory_hr=0x%08lx queue_hr=0x%08lx", (unsigned long)fhr, (unsigned long)qhr);
      d12p_present_release(f2, q);
      d12p_test("dflip_run", 0, why);
      return;
   }
   /* 不让 DXGI 接管窗口（Alt+Enter 全屏与窗口消息的监视）：本组自己决定窗口的位置与大小 */
   (void)f2->lpVtbl->MakeWindowAssociation(f2, d12p_dflip_hwnd,
                                           DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
   hr = d12p_present_list_create(dev, &alloc, &cl);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "list stage hr=0x%08lx", (unsigned long)hr);
      pass = 0;
   }
   if (pass && !d12p_dflip_sc_open(dev, f2, q, idx, &s, why, sizeof(why)))
      pass = 0;
   /* 每帧右移 4 像素，撑满 -seconds 为止；每跨过一个整秒打印一次统计行。Present(1, 0)
    * 等垂直同步，因此一秒里约 60 帧。 */
   t0 = d12p_ticks();
   while (pass && frames < D12P_DFLIP_MAX_FRAMES) {
      last_x = square_x;
      present_hr = d12p_dflip_frame(dev, q, alloc, cl, &s, square_x, why, sizeof(why));
      if (FAILED(present_hr)) {
         pass = 0;
         break;
      }
      frames++;
      square_x = d12p_dflip_square_next(square_x, s.w);
      elapsed = d12p_us_since(t0);
      while (pass && elapsed / 1000000ull > seconds_printed && seconds_printed < g_dflip_seconds) {
         seconds_printed++;
         d12p_dflip_stats_line(idx, &s, seconds_printed, elapsed, frames, present_hr);
      }
      if (elapsed >= limit_us)
         break;
   }
   printf("D12P-DFLIP a%u test=dflip_run seconds=%u frames=%u elapsed_us=%llu last_x=%d present_hr=0x%08lx "
          "media_hr=0x%08lx removed=0x%08lx\n",
          idx, g_dflip_seconds, frames, elapsed, last_x, (unsigned long)present_hr, (unsigned long)s.media_hr,
          (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   d12p_dflip_sc_close(&s);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   d12p_present_release(f2, q);
   if (pass && elapsed < limit_us) {
      snprintf(why, sizeof(why), "elapsed_us=%llu limit_us=%llu frames=%u", elapsed, limit_us, frames);
      pass = 0;
   }
   d12p_test("dflip_run", pass, pass ? "" : why);
}

/* -dflip 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_dflip_tests[] = {
   { "dflip_run", d12p_dflip_subtest, NULL },
};
static const D12P_GROUP d12p_dflip_group = {
   d12p_dflip_tests, (unsigned)(sizeof(d12p_dflip_tests) / sizeof(d12p_dflip_tests[0])), NULL,
};

/* 运行 -dflip：铺满屏幕的窗口只开一次，只跑第一个目标适配器，跑完关窗口。设备建不成
 * 时按 -gfx 与 -draw 的做法区分核心级：整组一行 SKIP，不判定。 */
static void
d12p_dflip_run(PfnD3D12CreateDevice create12)
{
   D12P_DLLNOTES notes;
   ID3D12Device *dev = NULL;
   unsigned long long us = 0ull;
   char lb[1024], ub[1024];
   HRESULT hr;

   d12p_dflip_window_open();
   if (g_nad > 0) {
      hr = d12p_create12(create12, (IUnknown *)g_ad[0].dxgi, D3D_FEATURE_LEVEL_11_0, &notes, &dev, &us);
      printf("D12P-CREATE a1 via=dxgi fl=11_0 hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", (unsigned long)hr,
             d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      if (dev == NULL) {
         /* 11_0 设备建不成：另建一台 1_0_CORE 设备查最高等级，区分核心级与别的原因 */
         D12P_DLLNOTES core_notes;
         D12P_DEVCAPS core_caps;
         ID3D12Device *core_dev = NULL;
         int core_level;

         memset(&core_caps, 0, sizeof(core_caps));
         (void)d12p_create12(create12, (IUnknown *)g_ad[0].dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &core_notes,
                             &core_dev, NULL);
         if (core_dev != NULL) {
            d12p_devcaps(core_dev, &core_caps);
            core_dev->lpVtbl->Release(core_dev);
         }
         core_level = d12p_caps_core_only(&core_caps);
         d12p_gfx_skip_all(1u, (unsigned long)hr, core_level ? "reason=core_level" : NULL, &d12p_dflip_group);
      } else {
         D12P_CTX ctx;

         memset(&ctx, 0, sizeof(ctx));
         ctx.dxgi = g_ad[0].dxgi;
         d12p_devcaps(dev, &ctx.caps);
         printf("D12P-DFLIP a1 test=feature_levels hr=0x%08lx max=0x%x\n", (unsigned long)ctx.caps.fl_hr,
                ctx.caps.max_fl);
         d12p_caps_line(1u, &ctx.caps);
         /* 图形与交换链只能在 11_0 及以上的设备上建：适配器最高只到核心级或给了 -core 时
          * 整组打 SKIP 并写原因。 */
         if (d12p_caps_core_only(&ctx.caps))
            d12p_gfx_skip_all(1u, (unsigned long)hr, "reason=core_level", &d12p_dflip_group);
         else
            d12p_dflip_subtest(1u, dev);
         dev->lpVtbl->Release(dev);
      }
   }
   d12p_dflip_window_close();
}

#endif
