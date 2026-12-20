/*
 * gpu-win/mesa/tests/wgltri/wgltri.c：WGL + 固定管线 OpenGL 冒烟（GL 部分）。
 * 文档：TST-BRD-PROBE
 * 直接链 opengl32.lib（不链 glew / 不加载器）：运行时经 exe 同目录的 Mesa opengl32.dll 替身（app-local，
 * opengl32 不在 KnownDLLs）→ zink → Vulkan（系统 vulkan-1.dll → PanVK ICD）；没有替身时就是系统 opengl32
 * → 本机 ICD（PC 上 NVIDIA 原生 GL）。两支 GL DLL（opengl32.dll + libgallium_wgl.dll）与 exe 同目录即可。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 流程（每步打印"时刻 步骤 ok 耗时"，失败打印原因与退出码）：
 *   打印会话号 / 窗口站（交互与否，vkswap 同款）→
 *   CreateWindowEx 隐藏窗口（256×256 客户区，不 ShowWindow；Mesa WGL 的窗口路径是 kopper →
 *   win32 surface + 交换链，zink_kopper.c 在 displaytarget_create 当场建，隐藏窗口足够）→ GetDC →
 *   ChoosePixelFormat（PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | RGBA 32 位色 | 24 位深，缺省加 PFD_DOUBLEBUFFER，
 *   -single 不加）→ SetPixelFormat → wglCreateContext → wglMakeCurrent → 打印 GL_VENDOR / GL_RENDERER / GL_VERSION
 *   （GL 版本 < 2.0 → 退出码 3）→ glClearColor 蓝 + glClear → glBegin/glEnd 画覆盖中央的红三角形
 *   （NDC (-0.95,0.9) (0.95,0.9) (0,-0.9)，中央 64×64 的四角像素中心离三条边 ≥ 12 像素、四角 8×8 在形外）
 *   → glFinish →
 *   glReadPixels 整幅（双缓冲先 glReadBuffer(GL_BACK)）→ 中央 64×64 判红（1 项）、四角各 8×8 判蓝（4 项），
 *   每通道容差 ±8/255 → 双缓冲才 SwapBuffers（判色之后；返回值与 GetLastError 只打一行 present:，不进判据）。
 * 为什么缺省双缓冲：单缓冲时 glFinish 就 present，会话 0 非交互窗口站里
 *   PanVK 的 sw WSI 用 GDI StretchBlt 呈现被拒（err 5）→ 交换链锁存 VK_ERROR_MEMORY_MAP_FAILED → zink 读前缓冲时
 *   acquire 失败 → 空指针崩溃。双缓冲在 present 之前读回，会话 0 也能判渲染正确性；呈现留 -single / 会话 1 验。
 * 判据：5 项全对 = PASS。结果行：RESULT pass=<p> fail=<f> exit=<码> renderer="<GL_RENDERER>"。
 * 退出码：0 = 全对；1 = 判色不符；2 = 窗口 / 像素格式 / WGL 失败；3 = GL 版本 < 2.0；
 *         4 = TIMEOUT（-t 超时守卫，看门狗线程直接 _exit）；10 = abort()（Mesa assert）；
 *         64 = 用法错误；0xC0000005 等 = 崩溃（先打印 CRASH 段）。
 *
 * -diag：不跑冒烟，只做"系统 opengl32 为什么没用 disp 的 OpenGL ICD"的一次性探针，恒 exit 0（崩溃除外），
 *   每项一行前缀 DIAG、末行 RESULT diag 汇总：① 会话 / 窗口站 ② 窗口 HDC →
 *   D3DKMTOpenAdapterFromHdc（HDC 归哪个适配器）③ D3DKMTEnumAdapters3（含 compute/display-only；SDK 26100 的
 *   gdi32.lib 没有该导出，照 kmtprobe.c 运行时 GetProcAddress）逐个适配器查 ADAPTERTYPE 位、KMTQAITYPE_UMOPENGLINFO
 *   （= opengl32 看到的形态）、KMTQAITYPE_UMDRIVERNAME ④ DescribePixelFormat 总数 + PFD_GENERIC_* 位（ICD
 *   格式不带 GENERIC）⑤ wglCreateContext + GL 串 + K32EnumProcessModules 列 opengl32 / libgallium_wgl / vulkan-1 /
 *   vulkan_panfrost 在不在（opengl32 自己装没装 ICD）⑥ 手工 LoadLibraryExW UMOPENGLINFO 的名字（没有用
 *   -icd 给的）+ Mesa .def 的 19 个 Drv* 导出 + DrvValidateVersion(<UMOPENGLINFO Version>) 后 FreeLibrary——放最后，
 *   手工加载会污染进程模块表。所有 D3DKMT 句柄用完即关；D3DKMT 结构 / 枚举以 SDK shared\d3dkmthk.h 为准。
 *
 * 用法：wgltri [-t <超时 ms>] [-single] [-diag] [-icd <路径>] [-h]
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX，链 opengl32.lib gdi32.lib user32.lib）。
 * 板上：包的 vulkan\ 目录里跑（GL DLL 同目录 app-local）。
 */
#include <windows.h>
#include <d3dkmthk.h>
#include <psapi.h>
#include <GL/gl.h>

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WGLTRI_VERSION "1.2 (gpu-win S6-5, 2026-10-11)"
#define WIN_W 256u
#define WIN_H 256u
#define CHECK_TOL 8 /* 每通道容差 /255 */

/* Mesa src/gallium/targets/wgl/gallium_wgl.def.in 的 19 个 Drv* 导出（opengl32 ICD 侧要求面的参照） */
static const char *const WGL_ICD_EXPORTS[] = {
   "DrvCopyContext",         "DrvCreateContext",       "DrvCreateLayerContext",  "DrvDeleteContext",
   "DrvDescribeLayerPlane",  "DrvDescribePixelFormat", "DrvGetLayerPaletteEntries", "DrvGetProcAddress",
   "DrvPresentBuffers",      "DrvRealizeLayerPalette", "DrvReleaseContext",      "DrvSetCallbackProcs",
   "DrvSetContext",          "DrvSetLayerPaletteEntries", "DrvSetPixelFormat",   "DrvShareLists",
   "DrvSwapBuffers",         "DrvSwapLayerBuffers",    "DrvValidateVersion",
};

enum {
   EXIT_PASS = 0,
   EXIT_COLOR = 1,
   EXIT_WGL = 2,
   EXIT_GL_VERSION = 3,
   EXIT_TIMEOUT = 4,
   EXIT_ABORT = 10,
   EXIT_USAGE = 64,
};

static const char *volatile g_step = "startup";
static char g_renderer[256] = "?";
static uint32_t g_timeout_ms = 10000;
static int g_pass, g_fail;
static int g_single;      /* -single：旧的单缓冲行为（glFinish 即 present，会话 1 下测呈现用） */
static int g_diag;        /* -diag：只跑诊断探针，恒 exit 0 */
static const char *g_icd_arg = NULL; /* -icd <路径>：UMOPENGLINFO 没给名字时的手工加载候选 */

/* ---- 崩溃 / abort 取证（vkgfx.c 同款的最小版） ---------------------------------------------------- */
static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   fflush(stdout);
   fprintf(stderr, "\nCRASH: exception 0x%08lx during step '%s'\nRESULT pass=? fail=? exit=crash\n",
           (unsigned long)ep->ExceptionRecord->ExceptionCode, g_step);
   fflush(stderr);
   return EXCEPTION_EXECUTE_HANDLER;
}

static void
on_abort(int sig)
{
   (void)sig;
   fflush(stdout);
   fprintf(stderr, "\nABORT: abort() during step '%s' (Mesa assert / unreachable?)\nRESULT pass=? fail=? exit=%d\n",
           g_step, EXIT_ABORT);
   fflush(stderr);
   _exit(EXIT_ABORT);
}

/* -t 超时守卫：看门狗线程睡够后直接结束进程（渲染停止响应时整套回归不能等 Invoke-Kmt 的 120 s） */
static DWORD WINAPI
watchdog(LPVOID p)
{
   (void)p;
   Sleep(g_timeout_ms);
   fflush(stdout);
   fprintf(stderr, "\nTIMEOUT: no result after %u ms (stuck in step '%s'?)\nRESULT pass=? fail=? exit=%d renderer=\"%s\"\n",
           g_timeout_ms, g_step, EXIT_TIMEOUT, g_renderer);
   fflush(stderr);
   _exit(EXIT_TIMEOUT);
   return 0;
}

/* ---- 计时与步骤（vkgfx.c 同款格式） --------------------------------------------------------------- */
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
   fflush(stdout);
}

static void
step_ok(void)
{
   printf(" ok  %9.3f ms\n", now_ms() - g_step_t0);
   fflush(stdout);
}

static int
finish(int code)
{
   printf("RESULT pass=%d fail=%d exit=%d renderer=\"%s\"\n", g_pass, g_fail, code, g_renderer);
   fflush(stdout);
   return code;
}

static void
fail_exit(int code, const char *msg)
{
   printf(" FAILED\nERROR: %s (step '%s')\n", msg, g_step);
   fflush(stdout);
   exit(finish(code));
}

static void
print_session(void)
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
   printf("session %lu, window station '%s' (%s), desktop '%s'\n", (unsigned long)sess, ws,
          (uof.dwFlags & WSF_VISIBLE) ? "interactive" : "NON-interactive", desk);
   fflush(stdout);
}

/* ---- 判色：[x0,x1)×[y0,y1) 全部等于 want（RGB 每通道 ±CHECK_TOL），打印至多 3 个不符像素 ---------------- */
static uint8_t *g_fb; /* glReadPixels 整幅，R8G8B8A8，行 0 在下 */

static void
check_region(const char *name, unsigned x0, unsigned y0, unsigned x1, unsigned y1, const unsigned char want[3])
{
   unsigned bad = 0, total = 0;
   for (unsigned y = y0; y < y1; y++) {
      for (unsigned x = x0; x < x1; x++) {
         const uint8_t *px = g_fb + ((size_t)y * WIN_W + x) * 4;
         const int ok = abs(px[0] - want[0]) <= CHECK_TOL && abs(px[1] - want[1]) <= CHECK_TOL &&
                        abs(px[2] - want[2]) <= CHECK_TOL;
         total++;
         if (!ok && bad < 3)
            printf("    %s: px(%u,%u) got %u,%u,%u want %u,%u,%u\n", name, x, y, px[0], px[1], px[2], want[0],
                   want[1], want[2]);
         bad += !ok;
      }
   }
   if (bad == 0) {
      g_pass++;
      printf("TEST %-10s PASS  (%u px)\n", name, total);
   } else {
      g_fail++;
      printf("TEST %-10s FAIL  (%u of %u px wrong)\n", name, bad, total);
   }
   fflush(stdout);
}

/* ---- -diag 探针 --------------------------------------------------------------------------- */
static void
w2utf8(const WCHAR *w, char *out, size_t cap)
{
   out[0] = '\0';
   if (w != NULL)
      WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
   out[cap - 1] = '\0';
}

static NTSTATUS
diag_qai(D3DKMT_HANDLE hAdapter, KMTQUERYADAPTERINFOTYPE type, void *data, UINT size)
{
   D3DKMT_QUERYADAPTERINFO q;
   memset(&q, 0, sizeof(q));
   q.hAdapter = hAdapter;
   q.Type = type;
   q.pPrivateDriverData = data;
   q.PrivateDriverDataSize = size;
   return D3DKMTQueryAdapterInfo(&q);
}

static void
print_luid(const char *tag, LUID l)
{
   printf("DIAG %s: luid=%08x:%08x", tag, (unsigned)l.HighPart, (unsigned)l.LowPart);
}

/* 隐藏窗口 + HDC（-diag 与正常流程共用：CS_OWNDC、256×256、不 ShowWindow） */
static HWND
diag_make_window(HDC *out_hdc)
{
   WNDCLASSA wc;
   memset(&wc, 0, sizeof(wc));
   wc.style = CS_OWNDC;
   wc.lpfnWndProc = DefWindowProcA;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.lpszClassName = "wgltri";
   if (RegisterClassA(&wc) == 0)
      return NULL;
   RECT wr = {0, 0, (LONG)WIN_W, (LONG)WIN_H};
   AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
   HWND hwnd = CreateWindowExA(0, "wgltri", "wgltri", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                               wr.right - wr.left, wr.bottom - wr.top, NULL, NULL, wc.hInstance, NULL);
   if (hwnd == NULL)
      return NULL;
   *out_hdc = GetDC(hwnd);
   return hwnd;
}

typedef NTSTATUS (APIENTRY *PFN_D3DKMTEnumAdapters3)(D3DKMT_ENUMADAPTERS3 *);

/* 判读依据：模块表在手工加载之前取，看到的是 opengl32 自己装进进程的。
 * 基名匹配用 ASCII 大小写不敏感的完整尾段比较（4 个观察名都是纯 ASCII）。 */
static int
ascii_ieq_tail(const char *path, const char *name)
{
   const size_t nl = strlen(name), pl = strlen(path);
   if (pl < nl)
      return 0;
   for (size_t i = 0; i < nl; i++) {
      const char a = path[pl - nl + i], b = name[i];
      if ((a >= 'A' && a <= 'Z' ? (char)(a - 'A' + 'a') : a) != (b >= 'A' && b <= 'Z' ? (char)(b - 'A' + 'a') : b))
         return 0;
   }
   return pl == nl || path[pl - nl - 1] == '\\' || path[pl - nl - 1] == '/';
}

static void
diag_modules(HANDLE proc, const char *icd_candidate)
{
   HMODULE mods[1024];
   DWORD needed = 0;
   static const char *const WATCH[] = {"opengl32.dll", "libgallium_wgl.dll", "vulkan-1.dll", "vulkan_panfrost.dll"};
   int found[4] = {0, 0, 0, 0};
   char path[MAX_PATH * 2];
   int in_proc = 0;
   if (icd_candidate != NULL) {
      const HMODULE m = GetModuleHandleA(icd_candidate);
      if (m != NULL && GetModuleFileNameA(m, path, (DWORD)sizeof(path)) != 0) {
         in_proc = 1;
         printf("DIAG modules: candidate-icd-in-process=1 path='%s'\n", path);
      }
   }
   if (!in_proc)
      printf("DIAG modules: candidate-icd-in-process=0\n");
   if (K32EnumProcessModules(proc, mods, (DWORD)sizeof(mods), &needed) == FALSE) {
      printf("DIAG modules: K32EnumProcessModules failed err=%lu\n", GetLastError());
      return;
   }
   printf("DIAG modules: count=%lu\n", (unsigned long)(needed / sizeof(HMODULE)));
   for (DWORD i = 0; i < needed / sizeof(HMODULE); i++) {
      WCHAR wpath[MAX_PATH * 2];
      char u8[MAX_PATH * 2];
      if (K32GetModuleFileNameExW(proc, mods[i], wpath, (DWORD)(sizeof(wpath) / sizeof(wpath[0]))) == 0)
         continue;
      w2utf8(wpath, u8, sizeof(u8));
      for (int k = 0; k < 4; k++) {
         if (!found[k] && ascii_ieq_tail(u8, WATCH[k])) {
            found[k] = 1;
            printf("DIAG modules: %s='%s'\n", WATCH[k], u8);
         }
      }
   }
   for (int k = 0; k < 4; k++)
      if (!found[k])
         printf("DIAG modules: %s=(not loaded)\n", WATCH[k]);
}

static int
run_diag(void)
{
   HANDLE proc = GetCurrentProcess();
   g_step = "-diag";

   /* ② 隐藏窗口 + HDC → D3DKMTOpenAdapterFromHdc（HDC 对应的适配器是谁） */
   HDC hdc = NULL;
   HWND hwnd = diag_make_window(&hdc);
   LUID hdc_luid;
   if (hwnd == NULL || hdc == NULL) {
      printf("DIAG open-from-hdc: window/HDC failed err=%lu\nRESULT diag exit=0 (no window)\n", GetLastError());
      fflush(stdout);
      return 0;
   }
   D3DKMT_OPENADAPTERFROMHDC ofh;
   memset(&ofh, 0, sizeof(ofh));
   ofh.hDc = hdc;
   const NTSTATUS nt_ofh = D3DKMTOpenAdapterFromHdc(&ofh);
   hdc_luid = ofh.AdapterLuid;
   {
      char note[128];
      if (nt_ofh != 0)
         snprintf(note, sizeof(note), "nt=0x%08x (opengl32 的第一步就断了：这个 HDC 开不出适配器)", (unsigned)nt_ofh);
      else
         snprintf(note, sizeof(note), "nt=0x00000000 vidpn=%u", (unsigned)ofh.VidPnSourceId);
      print_luid("open-from-hdc", hdc_luid);
      printf(" %s\n", note);
   }
   if (nt_ofh == 0) {
      D3DKMT_CLOSEADAPTER ca;
      memset(&ca, 0, sizeof(ca));
      ca.hAdapter = ofh.hAdapter;
      D3DKMTCloseAdapter(&ca);
   }
   fflush(stdout);

   /* ③ EnumAdapters3（含 compute/display-only）逐个：类型位 + UMOPENGLINFO + UMDRIVERNAME */
   PFN_D3DKMTEnumAdapters3 enum3 =
      (PFN_D3DKMTEnumAdapters3)(void *)GetProcAddress(GetModuleHandleA("gdi32.dll"), "D3DKMTEnumAdapters3");
   D3DKMT_ADAPTERINFO adapters[MAX_ENUM_ADAPTERS];
   ULONG n_adapters = 0;
   NTSTATUS nt_enum = 0;
   memset(adapters, 0, sizeof(adapters));
   if (enum3 == NULL) {
      nt_enum = (NTSTATUS)0xC00000BBL; /* STATUS_NOT_SUPPORTED（kmtprobe.c 同法） */
      printf("DIAG enum3: gdi32 has no D3DKMTEnumAdapters3 export\n");
   } else {
      D3DKMT_ENUMADAPTERS3 e3;
      memset(&e3, 0, sizeof(e3));
      e3.Filter.IncludeComputeOnly = 1;
      e3.Filter.IncludeDisplayOnly = 1;
      e3.NumAdapters = MAX_ENUM_ADAPTERS;
      e3.pAdapters = adapters;
      nt_enum = enum3(&e3);
      if (nt_enum == 0)
         n_adapters = e3.NumAdapters;
      printf("DIAG enum3: filter=compute+display nt=0x%08x count=%lu\n", (unsigned)nt_enum, (unsigned long)n_adapters);
   }
   fflush(stdout);

   char icd_name[MAX_PATH * 2] = "";
   ULONG icd_version = 0;
   int icd_src_adapter = -1;
   NTSTATUS nt_ogl_hdc = (NTSTATUS)0xC0000001L; /* HDC 适配器的 UMOPENGLINFO NTSTATUS（枚举里没有它就保持 UNSUCCESSFUL） */
   for (ULONG i = 0; i < n_adapters; i++) {
      const int is_hdc = (nt_ofh == 0 && adapters[i].AdapterLuid.HighPart == hdc_luid.HighPart &&
                          adapters[i].AdapterLuid.LowPart == hdc_luid.LowPart);
      D3DKMT_ADAPTERTYPE ty;
      memset(&ty, 0, sizeof(ty));
      const NTSTATUS nt_ty = diag_qai(adapters[i].hAdapter, KMTQAITYPE_ADAPTERTYPE, &ty, sizeof(ty));
      printf("DIAG adapter=%lu luid=%08x:%08x hdc=%s nt-type=0x%08x type=0x%08x R=%u D=%u Sw=%u Co=%u\n",
             (unsigned long)i, (unsigned)adapters[i].AdapterLuid.HighPart, (unsigned)adapters[i].AdapterLuid.LowPart,
             is_hdc ? "match" : "no", (unsigned)nt_ty, (unsigned)ty.Value, (unsigned)ty.RenderSupported,
             (unsigned)ty.DisplaySupported, (unsigned)ty.SoftwareDevice, (unsigned)ty.ComputeOnly);
      D3DKMT_OPENGLINFO ogl;
      memset(&ogl, 0, sizeof(ogl));
      const NTSTATUS nt_ogl = diag_qai(adapters[i].hAdapter, KMTQAITYPE_UMOPENGLINFO, &ogl, sizeof(ogl));
      char nm[MAX_PATH * 2];
      w2utf8(ogl.UmdOpenGlIcdFileName, nm, sizeof(nm));
      printf("DIAG adapter=%lu umopengl: nt=0x%08x name='%s' ver=%lu flags=0x%08lx\n", (unsigned long)i,
             (unsigned)nt_ogl, nm, (unsigned long)ogl.Version, (unsigned long)ogl.Flags);
      D3DKMT_UMDFILENAMEINFO umd;
      memset(&umd, 0, sizeof(umd));
      umd.Version = KMTUMDVERSION_DX11;
      const NTSTATUS nt_umd = diag_qai(adapters[i].hAdapter, KMTQAITYPE_UMDRIVERNAME, &umd, sizeof(umd));
      w2utf8(umd.UmdFileName, nm, sizeof(nm));
      printf("DIAG adapter=%lu umdname: nt=0x%08x name='%s'\n", (unsigned long)i, (unsigned)nt_umd, nm);
      /* 候选 ICD：HDC 那个适配器的 UMOPENGLINFO 名优先，其次第一个取得名字的适配器 */
      if (is_hdc)
         nt_ogl_hdc = nt_ogl;
      if (nt_ogl == 0 && ogl.UmdOpenGlIcdFileName[0] != L'\0' && (is_hdc || icd_src_adapter < 0)) {
         w2utf8(ogl.UmdOpenGlIcdFileName, icd_name, sizeof(icd_name));
         icd_version = ogl.Version;
         icd_src_adapter = (int)i;
      }
      D3DKMT_CLOSEADAPTER ca;
      memset(&ca, 0, sizeof(ca));
      ca.hAdapter = adapters[i].hAdapter;
      D3DKMTCloseAdapter(&ca);
   }
   fflush(stdout);

   /* ④ DescribePixelFormat 总数 + PFD_GENERIC_* 位（ICD 枚举的格式不带 GENERIC） */
   PIXELFORMATDESCRIPTOR pfd;
   memset(&pfd, 0, sizeof(pfd));
   pfd.nSize = sizeof(pfd);
   pfd.nVersion = 1;
   pfd.dwFlags = PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER;
   pfd.iPixelType = PFD_TYPE_RGBA;
   pfd.cColorBits = 32;
   pfd.cDepthBits = 24;
   const int chosen = ChoosePixelFormat(hdc, &pfd);
   const int total_pf = (chosen > 0) ? DescribePixelFormat(hdc, 1, sizeof(pfd), &pfd) : 0;
   int non_generic = 0, shown = 0;
   /* 验收：计数走全量（原循环只到前 64 个，PC 上 non-generic 恰被截成 64）；逐行只打印前 64 个里的样本 */
   for (int i = 1; i <= total_pf; i++) {
      PIXELFORMATDESCRIPTOR f;
      memset(&f, 0, sizeof(f));
      f.nSize = sizeof(f);
      if (DescribePixelFormat(hdc, i, sizeof(f), &f) == 0)
         break;
      const int generic = (f.dwFlags & PFD_GENERIC_FORMAT) != 0;
      non_generic += !generic;
      if (i <= 64 && (shown < 3 || !generic)) {
         printf("DIAG pixfmt[%d]: flags=0x%08lx GENERIC=%d GENACCEL=%d color=%u depth=%u\n", i,
                (unsigned long)f.dwFlags, generic, (f.dwFlags & PFD_GENERIC_ACCELERATED) != 0, (unsigned)f.cColorBits,
                (unsigned)f.cDepthBits);
         shown++;
      }
   }
   printf("DIAG pixfmt: total=%d non-generic=%d chosen=%d\n", total_pf, non_generic, chosen);
   fflush(stdout);

   /* ⑤ wglCreateContext + wglMakeCurrent → GL 串 */
   HGLRC ctx = NULL;
   int made = 0;
   if (chosen > 0 && SetPixelFormat(hdc, chosen, &pfd) != FALSE) {
      ctx = wglCreateContext(hdc);
      made = (ctx != NULL) && wglMakeCurrent(hdc, ctx);
   }
   const char *vendor = made ? (const char *)glGetString(GL_VENDOR) : NULL;
   const char *renderer = made ? (const char *)glGetString(GL_RENDERER) : NULL;
   const char *version = made ? (const char *)glGetString(GL_VERSION) : NULL;
   if (renderer != NULL && renderer[0] != '\0') {
      strncpy(g_renderer, renderer, sizeof(g_renderer) - 1);
      g_renderer[sizeof(g_renderer) - 1] = '\0';
   }
   printf("DIAG wgl: choosefmt=%d setfmt=%d ctx=%s makecurrent=%s\n", chosen, chosen > 0, ctx ? "ok" : "fail",
          made ? "ok" : "fail");
   printf("DIAG gl: vendor='%s' renderer='%s' version='%s'\n", vendor ? vendor : "?", renderer ? renderer : "?",
          version ? version : "?");
   fflush(stdout);

   /* 模块表（手工加载前：这里看到的是 opengl32 自己装进来的） */
   diag_modules(proc, icd_name[0] ? icd_name : NULL);
   fflush(stdout);

   /* ⑥ 手工加载 UMOPENGLINFO 给的名字（没有用 -icd）：LoadLibraryExW → 19 个 Drv* 导出 → DrvValidateVersion */
   const char *candidate = icd_name[0] ? icd_name : g_icd_arg;
   int load_ok = 0, validate_ok = -1;
   DWORD load_err = 0;
   HMODULE icd = NULL;
   if (candidate == NULL) {
      printf("DIAG icd: candidate=(none: UMOPENGLINFO gave no name and no -icd given)\n");
   } else {
      WCHAR wcand[MAX_PATH * 2];
      MultiByteToWideChar(CP_UTF8, 0, candidate, -1, wcand, (int)(sizeof(wcand) / sizeof(wcand[0])));
      SetLastError(0);
      icd = LoadLibraryExW(wcand, NULL, 0);
      load_ok = icd != NULL;
      load_err = GetLastError();
      printf("DIAG icd: candidate='%s' source=%s\n", candidate, icd_name[0] ? "umopengl" : "-icd");
      printf("DIAG icd-load: ok=%d err=%lu (LoadLibraryExW, plain search path)\n", load_ok,
             (unsigned long)load_err);
      if (icd != NULL) {
         int present = 0, missing = 0;
         char miss[512] = "";
         for (size_t k = 0; k < sizeof(WGL_ICD_EXPORTS) / sizeof(WGL_ICD_EXPORTS[0]); k++) {
            const int ok = GetProcAddress(icd, WGL_ICD_EXPORTS[k]) != NULL;
            present += ok;
            if (!ok) {
               if (missing)
                  strncat(miss, ",", sizeof(miss) - strlen(miss) - 1);
               strncat(miss, WGL_ICD_EXPORTS[k], sizeof(miss) - strlen(miss) - 1);
               missing++;
            }
            printf("DIAG icd-export: %s=%c\n", WGL_ICD_EXPORTS[k], ok ? 'y' : 'n');
         }
         printf("DIAG icd-exports: present=%d missing=%d%s%s\n", present, missing, missing ? " " : "",
                missing ? miss : "");
         typedef BOOL (APIENTRY *PFN_DrvValidateVersion)(ULONG);
         const PFN_DrvValidateVersion validate = (PFN_DrvValidateVersion)(void *)GetProcAddress(icd, "DrvValidateVersion");
         if (validate != NULL) {
            SetLastError(0);
            const BOOL v = validate(icd_version);
            validate_ok = (int)v;
            printf("DIAG icd-validate: DrvValidateVersion(%lu) -> %d (opengl32 以 UMOPENGLINFO 的 Version 校验)\n",
                   (unsigned long)icd_version, (int)v);
         } else {
            validate_ok = 0;
            printf("DIAG icd-validate: DrvValidateVersion missing\n");
         }
         FreeLibrary(icd);
      }
   }
   fflush(stdout);

   /* 收尾：句柄 / 上下文 / 窗口全关；恒 exit 0 */
   if (made) {
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(ctx);
   }
   if (hdc != NULL)
      ReleaseDC(hwnd, hdc);
   if (hwnd != NULL)
      DestroyWindow(hwnd);
   printf("RESULT diag exit=0 hdc-nt=0x%08x umopengl-hdc-nt=0x%08x icd-src-adapter=%d icd-name='%s' icd-load=%d "
          "icd-load-err=%lu icd-validate=%d pixfmt-total=%d pixfmt-non-generic=%d renderer=\"%s\"\n",
          (unsigned)nt_ofh, (unsigned)nt_ogl_hdc, icd_src_adapter, candidate ? candidate : "", load_ok,
          (unsigned long)load_err, validate_ok, total_pf, non_generic, g_renderer);
   fflush(stdout);
   return 0;
}

static void
usage(void)
{
   printf("wgltri %s\n"
          "usage: wgltri [-t <timeout ms>] [-single] [-diag] [-icd <path>] [-h]\n"
          "  hidden 256x256 window (never shown: nothing appears on screen; no flashing),\n"
          "  WGL + fixed-pipeline GL: clear blue, draw a red triangle over the center,\n"
          "  glFinish + glReadPixels; center 64x64 must be red, the four 8x8 corners blue (+/-8/255 per channel)\n"
          "  default: double-buffered, reads GL_BACK BEFORE SwapBuffers; the SwapBuffers result is only printed\n"
          "  (\"present: SwapBuffers -> TRUE|FALSE (err N)\") and never affects pass/fail/exit, so a rejected GDI\n"
          "  present (session 0, non-interactive window station) is not fatal\n"
          "  -single: old single-buffered path (glFinish presents the front buffer, then reads it back) - use it\n"
          "  in an interactive session to test presentation\n"
          "  -diag: diagnostic probe only (no smoke test, always exit 0), one DIAG line per fact + a RESULT diag summary;\n"
          "  probes the window HDC (OpenAdapterFromHdc), all adapters incl. display/compute-only (ADAPTERTYPE,\n"
          "  UMOPENGLINFO, UMDRIVERNAME), pixel formats' PFD_GENERIC_* bits, WGL + GL strings, the process module\n"
          "  list, then manually loads the UMOPENGLINFO name (or -icd <path>) and checks the 19 Mesa gallium_wgl.def\n"
          "  Drv* exports + DrvValidateVersion; the DIAG lines are read by their field names\n"
          "  picks up the Mesa opengl32.dll / libgallium_wgl.dll app-local (same directory) when present, else the\n"
          "  system GL; -t watchdog (%u ms default) hard-exits with code 4\n"
          "exit: 0 pass, 1 color mismatch, 2 window/WGL failure, 3 GL version < 2.0, 4 TIMEOUT, 10 abort(),\n"
          "      64 usage, 0xC00000xx crash (CRASH block)\n",
          WGLTRI_VERSION, g_timeout_ms);
}

int
main(int argc, char **argv)
{
   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
   SetUnhandledExceptionFilter(crash_filter);
   signal(SIGABRT, on_abort);
   QueryPerformanceFrequency(&g_qpf);
   QueryPerformanceCounter(&g_qpc0);

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-t") == 0 && i + 1 < argc) {
         char *end = NULL;
         const unsigned long v = strtoul(argv[++i], &end, 0);
         if (end == argv[i] || *end != '\0' || v == 0 || v > 3600000ul) {
            usage();
            return EXIT_USAGE;
         }
         g_timeout_ms = (uint32_t)v;
      } else if (strcmp(a, "-single") == 0) {
         g_single = 1;
      } else if (strcmp(a, "-diag") == 0) {
         g_diag = 1;
      } else if (strcmp(a, "-icd") == 0 && i + 1 < argc) {
         g_icd_arg = argv[++i];
      } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0 || strcmp(a, "/?") == 0) {
         usage();
         return 0;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }
   CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));

   printf("wgltri %s, timeout %u ms, %s\n", WGLTRI_VERSION, g_timeout_ms,
          g_diag ? "-diag (probe only, always exit 0)"
                 : (g_single ? "single-buffered (-single: glFinish presents the front buffer)"
                             : "double-buffered (read GL_BACK, then SwapBuffers)"));
   /* 会话 / 窗口站（vkswap 同款）：ssh 进来是会话 0 的非交互窗口站 Service-0x0-…$，GDI 呈现在那里被拒（err 5） */
   print_session();

   if (g_diag)
      return run_diag();

   /* ---- 隐藏窗口 + WGL 上下文 ---- */
   step_begin("CreateWindowEx (hidden)");
   HDC hdc = NULL;
   HWND hwnd = diag_make_window(&hdc);
   if (hwnd == NULL || hdc == NULL)
      fail_exit(EXIT_WGL, hwnd == NULL ? "CreateWindowExA failed (session 0 can create hidden windows)"
                                       : "GetDC failed");
   RECT cli;
   GetClientRect(hwnd, &cli);
   if ((unsigned)(cli.right - cli.left) != WIN_W || (unsigned)(cli.bottom - cli.top) != WIN_H)
      fail_exit(EXIT_WGL, "client area is not 256x256");
   step_ok();

   step_begin("pixel format + wglCreateContext");
   PIXELFORMATDESCRIPTOR pfd;
   memset(&pfd, 0, sizeof(pfd));
   pfd.nSize = sizeof(pfd);
   pfd.nVersion = 1;
   pfd.dwFlags = PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | (g_single ? 0 : PFD_DOUBLEBUFFER);
   pfd.iPixelType = PFD_TYPE_RGBA;
   pfd.cColorBits = 32;
   pfd.cDepthBits = 24;
   int pf = ChoosePixelFormat(hdc, &pfd);
   if (pf == 0)
      fail_exit(EXIT_WGL, "ChoosePixelFormat returned 0");
   PIXELFORMATDESCRIPTOR got;
   memset(&got, 0, sizeof(got));
   got.nSize = sizeof(got);
   DescribePixelFormat(hdc, pf, sizeof(got), &got);
   if (!g_single && !(got.dwFlags & PFD_DOUBLEBUFFER))
      fail_exit(EXIT_WGL, "ChoosePixelFormat gave no double-buffered format (try -single)");
   if (SetPixelFormat(hdc, pf, &got) == FALSE)
      fail_exit(EXIT_WGL, "SetPixelFormat failed");
   HGLRC ctx = wglCreateContext(hdc);
   if (ctx == NULL)
      fail_exit(EXIT_WGL, "wglCreateContext failed");
   if (wglMakeCurrent(hdc, ctx) == FALSE)
      fail_exit(EXIT_WGL, "wglMakeCurrent failed");
   printf("\n    pixel format %d: color %d depth %d %s\n", pf, got.cColorBits, got.cDepthBits,
          (got.dwFlags & PFD_DOUBLEBUFFER) ? "double-buffered" : "single-buffered");
   step_ok();

   /* ---- GL 信息与版本门 ---- */
   step_begin("GL strings");
   const char *vendor = (const char *)glGetString(GL_VENDOR);
   const char *renderer = (const char *)glGetString(GL_RENDERER);
   const char *version = (const char *)glGetString(GL_VERSION);
   if (renderer != NULL && renderer[0] != '\0') {
      strncpy(g_renderer, renderer, sizeof(g_renderer) - 1);
      g_renderer[sizeof(g_renderer) - 1] = '\0';
   }
   printf("\n    GL_VENDOR   %s\n    GL_RENDERER %s\n    GL_VERSION  %s\n", vendor ? vendor : "?",
          renderer ? renderer : "?", version ? version : "?");
   int maj = 0, min = 0;
   if (version == NULL || sscanf(version, "%d.%d", &maj, &min) != 2 || maj < 2) {
      printf(" FAILED\nERROR: GL_VERSION %s: need >= 2.0 for the fixed-pipeline smoke (step '%s')\n",
             version ? version : "?", g_step);
      fflush(stdout);
      wglMakeCurrent(NULL, NULL);
      exit(finish(EXIT_GL_VERSION));
   }
   step_ok();

   /* ---- 画：清蓝 + 中央红三角（NDC，固定管线） ----
    * 画面生成处：窗口一直隐藏，屏幕上什么也不显示；只画一帧，用 glReadPixels 读回判色。以后若让窗口可见，
    * 也只能画静止画面，禁止改为按帧换色等频闪画面（光敏性癫痫，P0 安全规则），见 docs/testing/display-safety.md */
   step_begin("draw (clear + triangle)");
   glViewport(0, 0, WIN_W, WIN_H);
   glDisable(GL_DITHER);
   glClearColor(0.0f, 0.0f, 1.0f, 1.0f);
   glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
   glBegin(GL_TRIANGLES);
   glColor3f(1.0f, 0.0f, 0.0f);
   glVertex2f(-0.95f, 0.9f);
   glVertex2f(0.95f, 0.9f);
   glVertex2f(0.0f, -0.9f);
   glEnd();
   glFinish();
   step_ok();

   /* ---- 读回与判色（容差 ±8；四角/中央的几何依据见文件头）；双缓冲读 GL_BACK，此时还没 present ---- */
   step_begin(g_single ? "glReadPixels(front) + checks" : "glReadPixels(GL_BACK) + checks");
   g_fb = (uint8_t *)malloc((size_t)WIN_W * WIN_H * 4);
   if (g_fb == NULL)
      fail_exit(EXIT_WGL, "out of memory for the readback buffer");
   if (!g_single)
      glReadBuffer(GL_BACK);
   glReadPixels(0, 0, WIN_W, WIN_H, GL_RGBA, GL_UNSIGNED_BYTE, g_fb);
   const unsigned char RED[3] = {255, 0, 0};
   const unsigned char BLUE[3] = {0, 0, 255};
   check_region("center-red", WIN_W / 2 - 32, WIN_H / 2 - 32, WIN_W / 2 + 32, WIN_H / 2 + 32, RED);
   check_region("corner-tl", 4, WIN_H - 12, 12, WIN_H - 4, BLUE);
   check_region("corner-tr", WIN_W - 12, WIN_H - 12, WIN_W - 4, WIN_H - 4, BLUE);
   check_region("corner-bl", 4, 4, 12, 12, BLUE);
   check_region("corner-br", WIN_W - 12, 4, WIN_W - 4, 12, BLUE);
   step_ok();

   /* ---- 呈现：判色之后才 SwapBuffers；返回值与 GetLastError 只记录，不进 pass / fail / exit ---- */
   if (!g_single) {
      g_step = "SwapBuffers (present, not judged)";
      const double t0 = now_ms();
      SetLastError(0);
      const BOOL swapped = SwapBuffers(hdc);
      const DWORD err = GetLastError();
      printf("present: SwapBuffers -> %s (err %lu)  %.3f ms, recorded only\n", swapped ? "TRUE" : "FALSE",
             (unsigned long)err, now_ms() - t0);
   } else {
      printf("present: no SwapBuffers (-single: glFinish already presented the front buffer)\n");
   }
   fflush(stdout);

   g_step = "teardown";
   free(g_fb);
   wglMakeCurrent(NULL, NULL);
   wglDeleteContext(ctx);
   ReleaseDC(hwnd, hdc);
   DestroyWindow(hwnd);
   return finish(g_fail == 0 ? EXIT_PASS : EXIT_COLOR);
}
