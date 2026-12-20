/*
 * gpu-win/mesa/tests/glprobe/glprobe.c：OpenGL 4.x 探针（子命令 -caps、-tess、-fp64、-gl4、-dxi、-dxi9、
 * -glexport）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：GL-ZINK-GL4、GL-ZINK-DXI、GL-ZINK-EXP
 *
 * 直接链 opengl32.lib：运行时按 exe 同目录找 opengl32.dll（app-local，驱动包的
 * vulkan\ 目录里与 libgallium_wgl.dll 同放）→ zink → Vulkan；同目录没有替身时就是
 * 系统 opengl32 → 本机 ICD（电脑上是 NVIDIA 原生 GL）。
 *
 * 只建一个 256x256 的隐藏窗口：不调 ShowWindow、不调 SwapBuffers，屏幕上不出现任何
 * 画面。窗口只用来取 HDC 与像素格式。
 *
 * -caps 的做法：
 *   1. 像素格式建一个临时的旧式上下文（wglCreateContext），从它取
 *      wglCreateContextAttribsARB 与 wglGetExtensionsStringARB；
 *   2. 核心配置与兼容配置各建一次上下文：都从 (4,6) 向下试到 (3,2)，第一个成功
 *      （建成且 wglMakeCurrent 成功）的留下。每次建上下文打印 requested=<主>.<次>；
 *   3. 每个配置打印一行 GLP-CAPS（GL_VERSION、GLSL 版本、渲染器），再按
 *      glprobe_reqs.h 的版本要求表逐级核对，每一项缺口打印一行 GLP-GAP，最后打印
 *      GLP-NEXT（满足的最高级与第一个缺口的级）；
 *   4. 判据两项：caps_core 要求 GL_VERSION 的主次版本等于表算出的 reached（不等说明
 *      版本表与驱动不一致），caps_compat 只要求上下文建成。
 *
 * -tess、-fp64 与 -gl4 各建一个从 4.6 向下试到 3.2 的核心配置上下文，画进帧缓冲对象，
 * 读回后判；实现与着色器在同目录的 glprobe_tess.h、glprobe_fp64.h 与 glprobe_gl4.h。
 *
 * -dxi 另建同样的核心配置上下文，经 WGL_NV_DX_interop / WGL_NV_DX_interop2 把 D3D11 与
 * D3D10 的资源注册成 GL 对象，按三条路线（零拷贝、副本、暂存）各走一遍往返；实现与
 * 环境行在同目录的 glprobe_dxi.h。交换链只建不 Present。
 *
 * -dxi9 同样经这两个 WGL 扩展把 D3D9Ex 的渲染目标、渲染目标纹理与顶点缓冲注册成 GL
 * 对象，覆盖零拷贝与副本两条路线、暂存路线与一组错误码；实现与 D3D9Ex 的环境行在同目录
 * 的 glprobe_dxi9.h（它用 glprobe_dxi.h 的图样与比对函数，包含点必须在它之后）。
 *
 * -glexport 经 wglMesaGLInteropExportObject 把 GL 缓冲、二维纹理（含非 2 的幂）、渲染缓冲、二维
 * 数组与三维纹理导出成 NT 句柄，由 D3D12（64×64 二维纹理另由 D3D11）打开读回比对，另有同一对象
 * 导出两次、导出后 GL 再写、cl_khr_gl_sharing 格式组与拒绝组；实现在同目录的 glprobe_glx.h（它用
 * glprobe_dxi.h 的适配器工具，包含点必须在它之后）。GL 一侧只写缓冲与纹理、经帧缓冲对象清除，
 * D3D 一侧只复制与读回。
 *
 * 这六个头文件在下面包含：它们用本文件上面的 g_ext_list 与 collect_extensions，包含点必须
 * 在这些定义之后。
 *
 * 退出码：0 = 全过；1 = 有判据项失败；2 = 窗口、像素格式或旧式上下文失败；
 *         4 = TIMEOUT（-t 超时守卫，看门狗线程直接 _exit）；10 = abort()；64 = 用法错；
 *         0xC0000005 等 = 崩溃（先打印 CRASH 段）。
 *
 * 用法：glprobe -caps|-tess|-fp64|-gl4|-dxi|-dxi9|-glexport [-t <超时 ms>] [-h]
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX，
 *       链 opengl32.lib gdi32.lib user32.lib）。
 */
#include <windows.h>
#include <GL/gl.h>
#include <GL/wglext.h>

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "glprobe_core.h"
#include "glprobe_reqs.h"

#define GLPROBE_VERSION "0.1"

/* 扩展串拼成一个串再交给纯函数查找；GL 的全集远小于这个容量。 */
#define EXT_LIST_CAP (256u * 1024u)

enum {
   EXIT_PASS = 0,
   EXIT_FAIL = 1,
   EXIT_WGL = 2,
   EXIT_TIMEOUT = 4,
   EXIT_ABORT = 10,
   EXIT_USAGE = 64,
};

/* 两个配置的上下文都从最高一级向下试；顺序即尝试顺序。 */
static const int k_versions[][2] = {
   {4, 6}, {4, 5}, {4, 4}, {4, 3}, {4, 2}, {4, 1}, {4, 0}, {3, 3}, {3, 2},
};

static const char *volatile g_step = "startup";
static uint32_t g_timeout_ms = 60000;
static int g_pass, g_fail;
static char g_ext_list[EXT_LIST_CAP];

/* ---- 崩溃 / abort / 超时取证（wgltri.c 同款的最小版） -------------------------------------------- */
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

static DWORD WINAPI
watchdog(LPVOID p)
{
   (void)p;
   Sleep(g_timeout_ms);
   fflush(stdout);
   fprintf(stderr, "\nTIMEOUT: no result after %u ms (stuck in step '%s'?)\nRESULT pass=? fail=? exit=%d\n",
           g_timeout_ms, g_step, EXIT_TIMEOUT);
   fflush(stderr);
   _exit(EXIT_TIMEOUT);
   return 0;
}

static int
finish(int code)
{
   printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, code);
   fflush(stdout);
   return code;
}

static void
fail_exit(int code, const char *msg)
{
   printf("ERROR: %s (step '%s')\n", msg, g_step);
   fflush(stdout);
   exit(finish(code));
}

static void
usage(void)
{
   printf("glprobe %s\n"
          "usage: glprobe -caps|-tess|-fp64|-gl4|-dxi|-dxi9|-glexport [-t <timeout ms>] [-h]\n"
          "  -caps: for a core and a compatibility context (each requested 4.6 down to 3.2),\n"
          "  print GLP-CAPS (GL_VERSION, GLSL version, renderer) and check every extension and\n"
          "  constant that mesa requires for OpenGL 4.0 .. 4.6, one GLP-GAP line per missing\n"
          "  item and one GLP-NEXT line per profile (highest level reached, first gap)\n"
          "  -tess: tessellation (needs 4.0 and GL_ARB_tessellation_shader): count the\n"
          "  primitives of a quad patch at level 4, a triangle patch at level 3 and 4 and an\n"
          "  isoline patch with outer levels (3, 5), read the centre pixel colour of the quad\n"
          "  patch, and read the patch number in each quadrant of one draw of four patches;\n"
          "  skips everything with reason=no_tess on older contexts. Each group prints its\n"
          "  GLP-TESS line with the count and the expectation\n"
          "  -fp64: doubles (needs 4.3 and GL_ARB_compute_shader for the compute part, 4.1 and\n"
          "  GL_ARB_vertex_attrib_64bit for the attribute part): a compute shader writes add,\n"
          "  subtract, multiply, divide, sqrt, fma, floor, fract and the float bits of six\n"
          "  groups, one dispatch per group with its time in milliseconds; the results are\n"
          "  compared as IEEE bit patterns. A dvec2 vertex attribute moves a one-pixel point\n"
          "  to pixel (40,24); the opposite pixel (24,40) must stay black\n"
          "  -gl4: two representative features of each level from 4.0 to 4.6 (cube map array,\n"
          "  sample shading, viewport array, 16384-wide 2D and 2048x2x2 3D textures, image\n"
          "  store with an atomic counter, a BPTC block, a compute shader adding into a\n"
          "  storage buffer, an integer texture view, a persistently mapped vertex buffer,\n"
          "  glClearTexImage, cull distance, direct state access, indirect count draws and\n"
          "  the polygon offset clamp). A level above the context version is skipped with\n"
          "  reason=gl_<major><minor>. Every group prints its GLP-GL4 line with the values\n"
          "  read back and the expectation\n"
          "  -dxi: D3D11 interop (needs WGL_NV_DX_interop and WGL_NV_DX_interop2): print the\n"
          "  GLP-DXENV environment line, then ten cases; nine of them do a full round trip:\n"
          "  write a pattern with D3D, lock, read it back in GL, write another pattern in GL,\n"
          "  unlock and read it back with D3D. The WRITE_DISCARD case writes a pattern with\n"
          "  D3D, clears only the left half in GL and reads back only the left half with D3D;\n"
          "  it does no D3D-to-GL read back. The cases: SHARED_NTHANDLE and SHARED 2D\n"
          "  textures (zero copy), a plain 2D texture, the swap chain back buffer as a\n"
          "  render buffer, a cube map, a four-layer 2D array, a 4096-byte buffer and a\n"
          "  16x16x4 3D texture (staging), a WRITE_DISCARD lock that writes only the left\n"
          "  half, and a D3D10 device. Without the extension the whole group is skipped\n"
          "  with reason=no_extension\n"
          "  -dxi9: D3D9Ex interop (needs WGL_NV_DX_interop and WGL_NV_DX_interop2): print the\n"
          "  GLP-DXENV environment line, then four cases that do a full round trip (D3D\n"
          "  writes a four-quadrant pattern, lock, read it back in GL, write another pattern\n"
          "  in GL, unlock, read it back with D3D through GetRenderTargetData; the vertex\n"
          "  buffer uses Lock and a byte pattern): a render target created with a share\n"
          "  handle and registered as a render buffer (zero copy), a render target texture\n"
          "  created with a share handle and registered as GL_TEXTURE_2D (zero copy), a\n"
          "  render target without a share handle (copy), and a D3DUSAGE_DYNAMIC vertex\n"
          "  buffer registered as GL_NONE (staging); the fifth case dxi_errors checks 13\n"
          "  error codes of the extension on a D3D9Ex and a D3D11 device and prints the\n"
          "  return value and GetLastError of each. Without the extension the whole group is\n"
          "  skipped with reason=no_extension\n"
          "  -glexport: export GL objects with wglMesaGLInteropExportObject (needs this\n"
          "  project's OpenGL library with the three wglMesaGLInterop* entry points, and the\n"
          "  D3D12 user-mode driver): print the GLX-INFO line (device query return code,\n"
          "  version, vendor, device, device UUID), then export GL objects as NT handles, open\n"
          "  each handle with D3D12 and compare the bytes with the GL pattern at the reported\n"
          "  stride: a 16384-byte buffer (glx_buf), a 64x64 RGBA8 texture also opened with\n"
          "  D3D11 OpenSharedResource1 (glx_tex2d), 60x40 and 33x7 textures (glx_tex_npot), a\n"
          "  cleared 128x32 render buffer (glx_rb), a texture cleared red, exported, then\n"
          "  cleared blue and read again through the same handle (glx_rebind_keep), one\n"
          "  texture exported twice (glx_twice), a four-layer 2D array (glx_array), a 16x16x8\n"
          "  3D texture (glx_3d), one 16x16 texture per sized colour format of the\n"
          "  cl_khr_gl_sharing table with one GLX-FMT line each (glx_formats), and a 4x\n"
          "  multisample texture that must be rejected plus a depth texture (glx_reject).\n"
          "  Without the entry points the whole group is skipped with\n"
          "  reason=no_interop_entry. It only writes data into buffers and textures and clears\n"
          "  framebuffer objects, and copies on the D3D side: nothing is drawn or shown\n"
          "  all modes create one hidden 256x256 window and never show it: nothing appears on\n"
          "  the screen, no SwapBuffers; -tess, -fp64 and -gl4 draw only into a hidden 64x64\n"
          "  framebuffer object and read it back; -dxi draws only into framebuffer objects and\n"
          "  offscreen textures and never presents its swap chain; -dxi9 uses its own hidden\n"
          "  64x64 window for the D3D9Ex device and never presents; -h prints this text only\n"
          "  run from the driver package's vulkan\\ directory (next to opengl32.dll and\n"
          "  libgallium_wgl.dll) to use this project's OpenGL; otherwise the system opengl32\n"
          "  -t watchdog (%u ms default) hard-exits with code 4\n"
          "exit: 0 pass, 1 test failed, 2 window/WGL failure, 4 TIMEOUT, 10 abort(),\n"
          "      64 usage, 0xC00000xx crash (CRASH block)\n",
          GLPROBE_VERSION, g_timeout_ms);
}

static void
print_session(void)
{
   DWORD sess = (DWORD)-1;
   char ws[64] = "?", desk[64] = "?";
   USEROBJECTFLAGS uof;
   HWINSTA hws = GetProcessWindowStation();
   memset(&uof, 0, sizeof(uof));
   ProcessIdToSessionId(GetCurrentProcessId(), &sess);
   GetUserObjectInformationA(hws, UOI_NAME, ws, (DWORD)sizeof(ws), NULL);
   GetUserObjectInformationA(hws, UOI_FLAGS, &uof, (DWORD)sizeof(uof), NULL);
   GetUserObjectInformationA(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, desk, (DWORD)sizeof(desk), NULL);
   printf("session %lu, window station '%s' (%s), desktop '%s'\n", (unsigned long)sess, ws,
          (uof.dwFlags & WSF_VISIBLE) ? "interactive" : "NON-interactive", desk);
   fflush(stdout);
}

/* 隐藏窗口 + HDC。类名与 wgltri 分开，避免同一进程里重复注册同一个类。 */
static HWND
make_window(HDC *out_hdc)
{
   WNDCLASSA wc;
   RECT wr = {0, 0, 256, 256};
   HWND hwnd;

   memset(&wc, 0, sizeof(wc));
   wc.style = CS_OWNDC;
   wc.lpfnWndProc = DefWindowProcA;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.lpszClassName = "glprobe";
   if (RegisterClassA(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
      return NULL;
   AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
   hwnd = CreateWindowExA(0, "glprobe", "glprobe", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                          wr.right - wr.left, wr.bottom - wr.top, NULL, NULL, wc.hInstance, NULL);
   if (hwnd == NULL)
      return NULL;
   *out_hdc = GetDC(hwnd);
   return hwnd;
}

/* 查一个整型常量。先清掉此前的 GL 错误，查询有错时返回 -1 并给出错误码。 */
static long long
query_int(GLenum pname, GLenum *err_out)
{
   GLint v = 0;

   while (glGetError() != GL_NO_ERROR) {
      /* 清掉此前留下的错误 */
   }
   glGetIntegerv(pname, &v);
   *err_out = glGetError();
   return (*err_out == GL_NO_ERROR) ? (long long)v : -1;
}

/* 把当前上下文的扩展串拼进 g_ext_list（空白分隔）；返回名字个数，失败返回 -1。 */
static int
collect_extensions(void)
{
   const char *version = (const char *)glGetString(GL_VERSION);
   int major = 0, minor = 0;
   size_t used = 0;
   int count = 0;

   g_ext_list[0] = '\0';
   if (version == NULL || !glprobe_parse_version(version, &major, &minor))
      return -1;
   if (major * 10 + minor >= 30) {
      /* 3.0 起 GL_EXTENSIONS 只用 glGetStringi 取；glGetStringi 不在 opengl32 的导出表里。 */
      PFNGLGETSTRINGIPROC get_string_i = (PFNGLGETSTRINGIPROC)(void *)wglGetProcAddress("glGetStringi");
      GLint n = 0;
      GLint i;

      if (get_string_i == NULL)
         return -1;
      while (glGetError() != GL_NO_ERROR) {
         /* 清掉此前留下的错误 */
      }
      glGetIntegerv(GL_NUM_EXTENSIONS, &n);
      if (glGetError() != GL_NO_ERROR)
         return -1;
      for (i = 0; i < n; i++) {
         const GLubyte *name = get_string_i(GL_EXTENSIONS, (GLuint)i);
         const size_t len = (name != NULL) ? strlen((const char *)name) : 0;
         if (len == 0)
            continue;
         if (used + len + 2 > sizeof(g_ext_list)) {
            g_ext_list[0] = '\0';
            return -1;
         }
         if (used > 0)
            g_ext_list[used++] = ' ';
         memcpy(g_ext_list + used, name, len);
         used += len;
         g_ext_list[used] = '\0';
         count++;
      }
      return count;
   }
   {
      const char *all = (const char *)glGetString(GL_EXTENSIONS);
      const size_t len = (all != NULL) ? strlen(all) : 0;
      if (len == 0 || len + 1 > sizeof(g_ext_list))
         return -1;
      memcpy(g_ext_list, all, len + 1);
      return 1;
   }
}

/* 读版本要求表用到的全部常量，换算成表里的单位（层级数由边长换算）。 */
static void
read_constants(long long values[GLPROBE_CONST_COUNT], const char *glsl){
   GLenum err = GL_NO_ERROR;
   long long v;
   int glsl_version = 0;
   int i;

   for (i = 0; i < GLPROBE_CONST_COUNT; i++)
      values[i] = 0;

   if (glsl == NULL || !glprobe_parse_glsl_version(glsl, &glsl_version)) {
      printf("GLP-CONST name=GL_SHADING_LANGUAGE_VERSION have=0 error=parse_failed glsl=\"%s\"\n",
             glsl != NULL ? glsl : "(null)");
      values[GLPROBE_CONST_GLSL_VERSION] = 0;
   } else {
      values[GLPROBE_CONST_GLSL_VERSION] = glsl_version;
   }

   v = query_int(GL_MAX_TEXTURE_SIZE, &err);
   if (v < 0)
      printf("GLP-CONST name=GL_MAX_TEXTURE_SIZE query_failed gl_error=0x%04x\n", (unsigned)err);
   values[GLPROBE_CONST_MAX_TEXTURE_SIZE] = v;

   v = query_int(GL_MAX_RENDERBUFFER_SIZE, &err);
   if (v < 0)
      printf("GLP-CONST name=GL_MAX_RENDERBUFFER_SIZE query_failed gl_error=0x%04x\n", (unsigned)err);
   values[GLPROBE_CONST_MAX_RENDERBUFFER_SIZE] = v;

   v = query_int(GL_MAX_CUBE_MAP_TEXTURE_SIZE, &err);
   if (v < 0)
      printf("GLP-CONST name=GL_MAX_CUBE_MAP_TEXTURE_SIZE query_failed gl_error=0x%04x\n", (unsigned)err);
   values[GLPROBE_CONST_MAX_CUBE_TEXTURE_LEVELS] = glprobe_texture_levels(v);

   v = query_int(GL_MAX_3D_TEXTURE_SIZE, &err);
   if (v < 0)
      printf("GLP-CONST name=GL_MAX_3D_TEXTURE_SIZE query_failed gl_error=0x%04x\n", (unsigned)err);
   values[GLPROBE_CONST_MAX_3D_TEXTURE_LEVELS] = glprobe_texture_levels(v);

   v = query_int(GL_MAX_ARRAY_TEXTURE_LAYERS, &err);
   if (v < 0)
      printf("GLP-CONST name=GL_MAX_ARRAY_TEXTURE_LAYERS query_failed gl_error=0x%04x\n", (unsigned)err);
   values[GLPROBE_CONST_MAX_ARRAY_TEXTURE_LAYERS] = v;

   v = query_int(GL_MAX_VERTEX_UNIFORM_BLOCKS, &err);
   if (v < 0)
      printf("GLP-CONST name=GL_MAX_VERTEX_UNIFORM_BLOCKS query_failed gl_error=0x%04x\n", (unsigned)err);
   values[GLPROBE_CONST_MAX_VERTEX_UNIFORM_BLOCKS] = v;

   v = query_int(GL_MAX_VERTEX_ATTRIB_STRIDE, &err);
   if (v < 0)
      printf("GLP-CONST name=GL_MAX_VERTEX_ATTRIB_STRIDE query_failed gl_error=0x%04x\n", (unsigned)err);
   values[GLPROBE_CONST_MAX_VERTEX_ATTRIB_STRIDE] = v;
}

/*
 * 打印一个配置的 GLP-CAPS、GLP-GAP 与 GLP-NEXT，并给出该配置的 GL 版本号（主×10+次）
 * 与表算出的 reached。上下文必须已经 current。GL_VERSION 解析失败时返回 0。
 */
static int
print_profile(const char *profile, int req_major, int req_minor, int *version_out, int *reached_out)
{
   const char *version_s = (const char *)glGetString(GL_VERSION);
   const char *glsl_s = (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION);
   const char *renderer_s = (const char *)glGetString(GL_RENDERER);
   long long values[GLPROBE_CONST_COUNT];
   glprobe_gap gaps[GLPROBE_MAX_GAPS];
   glprobe_result result;
   char vbuf[8], vbuf2[8];
   int major = 0, minor = 0;
   int i;

   if (!glprobe_parse_version(version_s, &major, &minor)) {
      printf("GLP-CAPS profile=%s version=\"%s\" glsl=\"%s\" renderer=\"%s\" requested=%d.%d\n",
             profile, version_s != NULL ? version_s : "(null)", glsl_s != NULL ? glsl_s : "(null)",
             renderer_s != NULL ? renderer_s : "(null)", req_major, req_minor);
      printf("GLP-ERROR profile=%s field=GL_VERSION value=\"%s\" reason=parse_failed\n", profile,
             version_s != NULL ? version_s : "(null)");
      *version_out = 0;
      *reached_out = 0;
      return 0;
   }

   printf("GLP-CAPS profile=%s version=\"%s\" glsl=\"%s\" renderer=\"%s\" requested=%d.%d\n", profile,
          version_s, glsl_s != NULL ? glsl_s : "(null)", renderer_s != NULL ? renderer_s : "(null)",
          req_major, req_minor);

   if (collect_extensions() < 0) {
      printf("GLP-ERROR profile=%s field=GL_EXTENSIONS reason=query_failed_or_too_long\n", profile);
   }
   read_constants(values, glsl_s);

   glprobe_evaluate(glp_levels, GLP_LEVEL_COUNT, values, g_ext_list, glp_const_reqs,
                    GLP_CONST_REQ_COUNT, glp_ext_reqs, GLP_EXT_REQ_COUNT, &result, gaps,
                    GLPROBE_MAX_GAPS);

   i = result.gap_count < GLPROBE_MAX_GAPS ? result.gap_count : GLPROBE_MAX_GAPS;
   for (int g = 0; g < i; g++) {
      glprobe_version_name(gaps[g].level, vbuf, sizeof(vbuf));
      if (gaps[g].is_ext)
         printf("GLP-GAP profile=%s ver=%s kind=ext name=%s have=absent need=present\n", profile, vbuf,
                gaps[g].name);
      else
         printf("GLP-GAP profile=%s ver=%s kind=const name=%s have=%lld need=%lld\n", profile, vbuf,
                gaps[g].name, gaps[g].have, gaps[g].need);
   }
   if (result.gap_count > i)
      printf("GLP-GAP profile=%s truncated=%d\n", profile, result.gap_count - i);

   printf("GLP-NEXT profile=%s reached=%s first_missing=%s\n", profile,
          glprobe_version_name(result.reached, vbuf, sizeof(vbuf)),
          glprobe_version_name(result.first_missing, vbuf2, sizeof(vbuf2)));

   *version_out = major * 10 + minor;
   *reached_out = result.reached;
   return 1;
}

/* 一种配置：从 4.6 向下试到 3.2，第一个建成且能 make current 的上下文拿去核对。 */
static void
run_caps_profile(HDC hdc, PFNWGLCREATECONTEXTATTRIBSARBPROC create, const char *profile, int profile_mask)
{
   char test_name[32];
   HGLRC ctx = NULL;
   int req_major = 0, req_minor = 0;
   int version = 0, reached = 0;
   size_t i;

   snprintf(test_name, sizeof(test_name), "caps_%s", profile);
   if (create == NULL) {
      printf("GLP-CAPS profile=%s error=no_context reason=wglCreateContextAttribsARB_absent\n", profile);
      g_fail++;
      printf("TEST %s FAIL reason=no_create_context_attribs\n", test_name);
      return;
   }

   for (i = 0; i < sizeof(k_versions) / sizeof(k_versions[0]); i++) {
      const int attribs[] = {
         WGL_CONTEXT_MAJOR_VERSION_ARB, k_versions[i][0],
         WGL_CONTEXT_MINOR_VERSION_ARB, k_versions[i][1],
         WGL_CONTEXT_PROFILE_MASK_ARB, profile_mask,
         0,
      };
      HGLRC c = create(hdc, NULL, attribs);
      if (c == NULL)
         continue;
      if (!wglMakeCurrent(hdc, c)) {
         wglDeleteContext(c);
         continue;
      }
      ctx = c;
      req_major = k_versions[i][0];
      req_minor = k_versions[i][1];
      break;
   }

   if (ctx == NULL) {
      printf("GLP-CAPS profile=%s error=no_context reason=create_or_make_current_failed_for_4_6_to_3_2\n",
             profile);
      g_fail++;
      printf("TEST %s FAIL reason=no_context\n", test_name);
      return;
   }

   print_profile(profile, req_major, req_minor, &version, &reached);

   if (version == 0) {
      g_fail++;
      printf("TEST %s FAIL reason=gl_version_unparsable\n", test_name);
   } else if (strcmp(profile, "core") == 0) {
      if (version == reached) {
         g_pass++;
         printf("TEST %s PASS\n", test_name);
      } else {
         char vbuf[8], vbuf2[8];
         g_fail++;
         printf("GLP-CAPS-MISMATCH profile=%s gl_version=%s table_reached=%s\n", profile,
                glprobe_version_name(version, vbuf, sizeof(vbuf)),
                glprobe_version_name(reached, vbuf2, sizeof(vbuf2)));
         printf("TEST %s FAIL reason=table_mismatch\n", test_name);
      }
   } else {
      /* 兼容配置只要求上下文建成。 */
      g_pass++;
      printf("TEST %s PASS\n", test_name);
   }

   wglMakeCurrent(NULL, NULL);
   wglDeleteContext(ctx);
}

static int
run_caps(HDC hdc, PFNWGLCREATECONTEXTATTRIBSARBPROC create)
{
   run_caps_profile(hdc, create, "core", WGL_CONTEXT_CORE_PROFILE_BIT_ARB);
   run_caps_profile(hdc, create, "compat", WGL_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB);
   return g_fail == 0 ? EXIT_PASS : EXIT_FAIL;
}

/* -tess、-fp64、-gl4、-dxi、-dxi9 与 -glexport 的实现：用上面定义的 g_ext_list 与 collect_extensions
 * 查扩展。 */
#include "glprobe_tess.h"
#include "glprobe_fp64.h"
#include "glprobe_gl4.h"
#include "glprobe_dxi.h"
#include "glprobe_dxi9.h"
#include "glprobe_glx.h"

int
main(int argc, char **argv)
{
   const char *mode = NULL;
   HWND hwnd = NULL;
   HDC hdc = NULL;
   HGLRC legacy = NULL;
   PFNWGLCREATECONTEXTATTRIBSARBPROC create = NULL;
   int rc = EXIT_PASS;
   int i;

   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
   SetUnhandledExceptionFilter(crash_filter);
   signal(SIGABRT, on_abort);

   for (i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-t") == 0 && i + 1 < argc) {
         char *end = NULL;
         const unsigned long v = strtoul(argv[++i], &end, 0);
         if (end == argv[i] || *end != '\0' || v == 0 || v > 3600000ul) {
            usage();
            return EXIT_USAGE;
         }
         g_timeout_ms = (uint32_t)v;
      } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0 || strcmp(a, "/?") == 0) {
         usage();
         return 0;
      } else if ((strcmp(a, "-caps") == 0 || strcmp(a, "-tess") == 0 || strcmp(a, "-fp64") == 0 ||
                  strcmp(a, "-gl4") == 0 || strcmp(a, "-dxi") == 0 ||
                  strcmp(a, "-dxi9") == 0 || strcmp(a, "-glexport") == 0) &&
                 mode == NULL) {
         mode = a;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }
   if (mode == NULL) {
      usage();
      return EXIT_USAGE;
   }

   CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));
   printf("glprobe %s, timeout %u ms, mode=%s\n", GLPROBE_VERSION, g_timeout_ms, mode);
   print_session();

   /* ---- 隐藏窗口 + 像素格式 + 旧式上下文（只用来取 WGL 入口） ---- */
   g_step = "CreateWindowEx (hidden)";
   hwnd = make_window(&hdc);
   if (hwnd == NULL || hdc == NULL)
      fail_exit(EXIT_WGL, hwnd == NULL ? "CreateWindowExA failed (session 0 can create hidden windows)"
                                       : "GetDC failed");

   g_step = "pixel format + legacy context";
   {
      PIXELFORMATDESCRIPTOR pfd;
      PIXELFORMATDESCRIPTOR got;
      int pf;
      const char *version;

      memset(&pfd, 0, sizeof(pfd));
      pfd.nSize = sizeof(pfd);
      pfd.nVersion = 1;
      pfd.dwFlags = PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER;
      pfd.iPixelType = PFD_TYPE_RGBA;
      pfd.cColorBits = 32;
      pfd.cDepthBits = 24;
      pf = ChoosePixelFormat(hdc, &pfd);
      if (pf == 0)
         fail_exit(EXIT_WGL, "ChoosePixelFormat returned 0");
      memset(&got, 0, sizeof(got));
      got.nSize = sizeof(got);
      DescribePixelFormat(hdc, pf, sizeof(got), &got);
      if (SetPixelFormat(hdc, pf, &got) == FALSE)
         fail_exit(EXIT_WGL, "SetPixelFormat failed");
      legacy = wglCreateContext(hdc);
      if (legacy == NULL)
         fail_exit(EXIT_WGL, "wglCreateContext failed");
      if (wglMakeCurrent(hdc, legacy) == FALSE)
         fail_exit(EXIT_WGL, "wglMakeCurrent failed");

      create = (PFNWGLCREATECONTEXTATTRIBSARBPROC)(void *)wglGetProcAddress("wglCreateContextAttribsARB");
      version = (const char *)glGetString(GL_VERSION);
      printf("GLP-WGL legacy_version=\"%s\" create_context_attribs=%s\n",
             version != NULL ? version : "(null)", create != NULL ? "present" : "absent");
      fflush(stdout);
   }

   g_step = mode;
   if (strcmp(mode, "-caps") == 0) {
      rc = run_caps(hdc, create);
   } else {
      if (strcmp(mode, "-tess") == 0)
         glprobe_run_tess(hdc, create, &g_pass, &g_fail);
      else if (strcmp(mode, "-fp64") == 0)
         glprobe_run_fp64(hdc, create, &g_pass, &g_fail);
      else if (strcmp(mode, "-gl4") == 0)
         glprobe_run_gl4(hdc, create, &g_pass, &g_fail);
      else if (strcmp(mode, "-dxi") == 0)
         glprobe_run_dxi(hdc, hwnd, create, &g_pass, &g_fail);
      else if (strcmp(mode, "-glexport") == 0)
         glprobe_run_glexport(hdc, create, &g_pass, &g_fail);
      else
         glprobe_run_dxi9(hdc, create, &g_pass, &g_fail);
      rc = g_fail == 0 ? EXIT_PASS : EXIT_FAIL;
   }

   g_step = "teardown";
   wglMakeCurrent(NULL, NULL);
   if (legacy != NULL)
      wglDeleteContext(legacy);
   ReleaseDC(hwnd, hdc);
   DestroyWindow(hwnd);
   return finish(rc);
}
