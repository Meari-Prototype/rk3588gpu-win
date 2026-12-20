/*
 * gpu-win/mesa/tests/gfxbench/glbench.c：OpenGL 的五个离屏图形性能场景
 * （fill、tex、alu、geom、draws）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PERF
 *
 * 场景的工作量、校准、读回期望与输出行都在 bench_common.h，这里只写 WGL 上下文、
 * GL 管线与提交方式。渲染目标 1920×1080 RGBA8 放在帧缓冲对象（FBO）上：窗口只用来
 * 拿 WGL 上下文，从不显示（创建时不加 WS_VISIBLE，也不调用 ShowWindow），也不调用
 * SwapBuffers，屏幕上不出现任何内容，因此没有闪烁画面的问题。
 *
 * 上下文：先按像素格式建一个临时上下文，取到 wglCreateContextAttribsARB 后换成 3.3
 * 核心上下文。Windows SDK 的 GL.h 只有 1.1（构建用的 mesa 树 GL.h 到 1.3），2.0 以上
 * 的入口经 wglGetProcAddress 取；枚举值与原型取自 mesa 树 include/GL/glext.h 与
 * include/GL/wglext.h，在本文件里声明。程序链 opengl32.lib，用系统的 opengl32.dll，
 * 不随程序放 GL DLL，也不设 GALLIUM_DRIVER。
 *
 * 各场景的提交方式：
 *   fill  盖满渲染目标的三角形，顶点着色器按顶点序号给出三个角；像素着色器输出
 *         (0.25, 0.5, 0.75, 0.5)；颜色混合 SrcAlpha/InvSrcAlpha，透明度混合
 *         One/InvSrcAlpha；每次提交先清成 (0,0,0,0)，再叠 K 层。
 *   tex   同一个三角形，像素着色器采样四次；纹理与采样器按 bench_texel 填成
 *         1024×1024，双线性、重复寻址、最大 LOD 0。
 *   alu   同一个三角形，像素着色器 x = (0.5, 0.25, 0.75, 1.0)，循环 256 次
 *         x = x*a + b，a、b 由 glUniform4f 传入，编译器不能折叠。
 *   geom  顶点着色器按 gl_VertexID 算格子位置，1,048,576 个三角形一次绘制，
 *         像素着色器输出绿。
 *   draws 20,000 次 glDrawArrays(GL_TRIANGLE_STRIP, 4i, 4)：方块的四个顶点按
 *         bench_draw_origin 一次填进顶点缓冲，第 i 次绘制的颜色用 glUniform4f 传。
 *
 * 计时：每次提交 glBeginQuery(GL_TIME_ELAPSED) → K 次绘制 → glEndQuery → glFinish →
 * 取查询结果（纳秒）。GL_TIME_ELAPSED 不可用时该场景改用 CPU 时间，并打一行
 * NOTE api=gl scene=<场景> timer=cpu reason=<原因>，BENCH 行照常输出。
 *
 * 读回：glReadPixels 的第 0 行在下方，按左上角原点换算后再交 bench_check。着色器里
 * 的 y 也按 OpenGL 的裁剪空间（y 向上、gl_FragCoord 的 0 行在下方）翻转，场景的
 * 左上角原点与 bench_common.h 的坐标一致。
 *
 * 输出（英文，行格式见 bench_common.h）：
 *   BENCH-INFO api=gl version=… device="<GL_RENDERER>" vendor=0x0000 device_id=0x0000
 *              timer=gpu|cpu
 *   BENCH api=gl scene=… value=… unit=… gpu_ms=… cpu_ms=… k=… reps=… spread=… check=…
 *   RESULT summary pass=<p> fail=<f> api=gl device="<GL_RENDERER>"
 *
 * 退出码见 bench_common.h：0 全部通过、1 有场景失败、2 建上下文或资源失败、
 * 64 用法错误。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bench_common.h"

/* 本程序输出的 api 字段 */
#define BENCH_API "gl"

/* 窗口只用来拿 WGL 上下文，尺寸不影响 FBO 上的绘制 */
#define WIN_W 256u
#define WIN_H 256u

/* 取不到 GL 时间戳时写进 NOTE 的原因串长度上限 */
#define TIMER_REASON_MAX 128

/* ---- GL 3.3 的枚举与原型 -------------------------------------------------------------
   已有的枚举不重复定义（GL.h 的 1.x 部分与它一致）。值取自 mesa 树
   include/GL/glext.h 与 include/GL/wglext.h。 */
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_INFO_LOG_LENGTH
#define GL_INFO_LOG_LENGTH 0x8B84
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif
#ifndef GL_TIME_ELAPSED
#define GL_TIME_ELAPSED 0x88BF
#endif
#ifndef GL_QUERY_RESULT
#define GL_QUERY_RESULT 0x8866
#endif
#ifndef WGL_CONTEXT_MAJOR_VERSION_ARB
#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#endif
#ifndef WGL_CONTEXT_MINOR_VERSION_ARB
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#endif
#ifndef WGL_CONTEXT_PROFILE_MASK_ARB
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126
#endif
#ifndef WGL_CONTEXT_CORE_PROFILE_BIT_ARB
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001
#endif

/* GL.h 只到 1.3，补上 2.0 以上的基本类型；类型名与 glext.h 一致 */
typedef char GLchar;
typedef long long GLsizeiptr;
typedef unsigned long long GLuint64;

typedef HGLRC(WINAPI *PFN_WGLCREATECONTEXTATTRIBSARB)(HDC, HGLRC, const int *);

/* 2.0 以上的入口表：opengl32.dll 只导出 1.1，全部经 wglGetProcAddress 取，
   签名与 glext.h 的原型一致 */
#define BENCH_GL_FUNCS(X)                                                                      \
   X(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum))                              \
   X(GLuint, glCreateShader, (GLenum))                                                        \
   X(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *))              \
   X(void, glCompileShader, (GLuint))                                                          \
   X(void, glGetShaderiv, (GLuint, GLenum, GLint *))                                           \
   X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))                         \
   X(GLuint, glCreateProgram, (void))                                                          \
   X(void, glAttachShader, (GLuint, GLuint))                                                   \
   X(void, glLinkProgram, (GLuint))                                                            \
   X(void, glGetProgramiv, (GLuint, GLenum, GLint *))                                          \
   X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))                        \
   X(void, glUseProgram, (GLuint))                                                             \
   X(GLint, glGetUniformLocation, (GLuint, const GLchar *))                                    \
   X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat))                           \
   X(void, glUniform1i, (GLint, GLint))                                                        \
   X(GLint, glGetAttribLocation, (GLuint, const GLchar *))                                     \
   X(void, glGenVertexArrays, (GLsizei, GLuint *))                                             \
   X(void, glBindVertexArray, (GLuint))                                                        \
   X(void, glGenBuffers, (GLsizei, GLuint *))                                                  \
   X(void, glBindBuffer, (GLenum, GLuint))                                                     \
   X(void, glBufferData, (GLenum, GLsizeiptr, const void *, GLenum))                           \
   X(void, glEnableVertexAttribArray, (GLuint))                                                \
   X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *))   \
   X(void, glGenFramebuffers, (GLsizei, GLuint *))                                             \
   X(void, glBindFramebuffer, (GLenum, GLuint))                                                \
   X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))                    \
   X(GLenum, glCheckFramebufferStatus, (GLenum))                                               \
   X(void, glGenQueries, (GLsizei, GLuint *))                                                  \
   X(void, glBeginQuery, (GLenum, GLuint))                                                     \
   X(void, glEndQuery, (GLenum))                                                               \
   X(void, glGetQueryObjectui64v, (GLuint, GLenum, GLuint64 *))                                \
   X(void, glActiveTexture, (GLenum))

static struct {
#define BENCH_GL_DECL(ret, name, args) ret(APIENTRY *name) args;
   BENCH_GL_FUNCS(BENCH_GL_DECL)
#undef BENCH_GL_DECL
} g_gl;

/* 设备、资源与上下文：一次建好，五个场景共用 */
struct bench_gl {
   HWND hwnd;
   HDC hdc;
   HGLRC ctx;

   GLuint fbo;
   GLuint color_tex;  /* 1920×1080 RGBA8，FBO 的颜色附件 */
   GLuint tex;        /* tex 场景的 1024×1024 纹理 */
   GLuint vbo_draws;  /* draws 的 20,000 个方块顶点 */
   GLuint vao_empty;  /* 没有顶点属性的 VAO（其余场景按顶点序号算位置） */
   GLuint vao_quad;   /* draws 的顶点格式 */

   GLuint prog_fill;
   GLuint prog_tex;
   GLuint prog_alu;
   GLuint prog_geom;
   GLuint prog_draws;
   GLint loc_tex;        /* prog_tex 的 in_tex */
   GLint loc_alu_ab;     /* prog_alu 的 ab */
   GLint loc_draw_color; /* prog_draws 的 color */

   GLuint query; /* GL_TIME_ELAPSED */

   unsigned char *readback; /* 整幅读回，行 0 在下 */
};

/* 一次测量的结果。timer_ok 与 api_ok 分开：前者只说明 GL_TIME_ELAPSED 能不能用，
   后者说明绘制有没有出 GL 错误 */
struct gl_sample {
   double gpu_ms;         /* 查询给出的时间；timer_ok 为 0 时无意义 */
   double cpu_ms;         /* 从第一次绘制前到 glFinish 返回的墙钟时间 */
   int timer_ok;
   int api_ok;
   const char *fail_call; /* api_ok 为 0 时最后发出的调用名 */
   GLenum error;          /* api_ok 为 0 时的 GL 错误码 */
   GLenum timer_error;    /* GL_TIME_ELAPSED 不可用时的 GL 错误码 */
};

/* GL_TIME_ELAPSED 不可用的原因：每次测量检测到的原因写进这里，供每个场景的 NOTE 行
   使用 */
static char g_timer_reason[TIMER_REASON_MAX] = "";

/* 清掉之前留下的 GL 错误，保证本段查到的错误属于本段 */
static void
gl_drain_errors(void)
{
   unsigned guard;

   for (guard = 0; guard < 16u && glGetError() != GL_NO_ERROR; guard++)
      ;
}

static double
now_ms(void)
{
   static LARGE_INTEGER freq;
   LARGE_INTEGER counter;

   if (freq.QuadPart == 0)
      QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&counter);
   return (double)counter.QuadPart * 1000.0 / (double)freq.QuadPart;
}

/* ---- WGL 上下文 ---------------------------------------------------------------------- */

/* 建一个从不显示的窗口、取像素格式、建临时上下文，再用 wglCreateContextAttribsARB
   换成 3.3 核心上下文。失败时写出调用名与返回值，返回 0 */
static int
wgl_create(struct bench_gl *b, char *out, size_t out_size)
{
   static const int attribs[] = {
      WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
      WGL_CONTEXT_MINOR_VERSION_ARB, 3,
      WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
      0
   };
   WNDCLASSA wc;
   RECT wr;
   PIXELFORMATDESCRIPTOR pfd;
   PIXELFORMATDESCRIPTOR got;
   PFN_WGLCREATECONTEXTATTRIBSARB create_attribs;
   HGLRC tmp;
   const char *renderer;
   const char *version;
   int pf;
   int major = 0;
   int minor = 0;

   memset(&wc, 0, sizeof(wc));
   wc.style = CS_OWNDC;
   wc.lpfnWndProc = DefWindowProcA;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.lpszClassName = "glbench";
   if (RegisterClassA(&wc) == 0) {
      printf("ERROR api=" BENCH_API " call=RegisterClassA err=%lu\n", (unsigned long)GetLastError());
      return 0;
   }

   /* 不加 WS_VISIBLE，之后也不调 ShowWindow：窗口从头到尾不出现 */
   wr.left = 0;
   wr.top = 0;
   wr.right = (LONG)WIN_W;
   wr.bottom = (LONG)WIN_H;
   AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
   b->hwnd = CreateWindowExA(0, "glbench", "glbench", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                             CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top, NULL, NULL,
                             wc.hInstance, NULL);
   if (b->hwnd == NULL) {
      printf("ERROR api=" BENCH_API " call=CreateWindowExA err=%lu\n", (unsigned long)GetLastError());
      return 0;
   }
   b->hdc = GetDC(b->hwnd);
   if (b->hdc == NULL) {
      printf("ERROR api=" BENCH_API " call=GetDC err=%lu\n", (unsigned long)GetLastError());
      return 0;
   }

   memset(&pfd, 0, sizeof(pfd));
   pfd.nSize = sizeof(pfd);
   pfd.nVersion = 1;
   pfd.dwFlags = PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER;
   pfd.iPixelType = PFD_TYPE_RGBA;
   pfd.cColorBits = 32;
   pfd.cDepthBits = 24;
   pf = ChoosePixelFormat(b->hdc, &pfd);
   if (pf == 0) {
      printf("ERROR api=" BENCH_API " call=ChoosePixelFormat err=%lu\n", (unsigned long)GetLastError());
      return 0;
   }
   memset(&got, 0, sizeof(got));
   got.nSize = sizeof(got);
   if (DescribePixelFormat(b->hdc, pf, sizeof(got), &got) == 0) {
      printf("ERROR api=" BENCH_API " call=DescribePixelFormat format=%d err=%lu\n", pf,
             (unsigned long)GetLastError());
      return 0;
   }
   if (SetPixelFormat(b->hdc, pf, &got) == FALSE) {
      printf("ERROR api=" BENCH_API " call=SetPixelFormat format=%d err=%lu\n", pf,
             (unsigned long)GetLastError());
      return 0;
   }

   /* 临时上下文只是拿来取扩展入口；wglGetProcAddress 要求有当前上下文 */
   tmp = wglCreateContext(b->hdc);
   if (tmp == NULL) {
      printf("ERROR api=" BENCH_API " call=wglCreateContext err=%lu\n", (unsigned long)GetLastError());
      return 0;
   }
   if (wglMakeCurrent(b->hdc, tmp) == FALSE) {
      printf("ERROR api=" BENCH_API " call=wglMakeCurrent context=temp err=%lu\n",
             (unsigned long)GetLastError());
      wglDeleteContext(tmp);
      return 0;
   }
   create_attribs =
      (PFN_WGLCREATECONTEXTATTRIBSARB)(void *)wglGetProcAddress("wglCreateContextAttribsARB");
   if (create_attribs == NULL) {
      printf("ERROR api=" BENCH_API " call=wglGetProcAddress name=wglCreateContextAttribsARB err=%lu\n",
             (unsigned long)GetLastError());
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(tmp);
      return 0;
   }
   b->ctx = create_attribs(b->hdc, NULL, attribs);
   if (b->ctx == NULL) {
      printf("ERROR api=" BENCH_API " call=wglCreateContextAttribsARB version=3.3 profile=core err=%lu\n",
             (unsigned long)GetLastError());
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(tmp);
      return 0;
   }
   wglMakeCurrent(NULL, NULL);
   wglDeleteContext(tmp);
   if (wglMakeCurrent(b->hdc, b->ctx) == FALSE) {
      printf("ERROR api=" BENCH_API " call=wglMakeCurrent context=core err=%lu\n",
             (unsigned long)GetLastError());
      return 0;
   }

   /* 版本门：后面的着色器与入口都按 3.3 核心写 */
   renderer = (const char *)glGetString(GL_RENDERER);
   version = (const char *)glGetString(GL_VERSION);
   if (renderer == NULL || renderer[0] == '\0') {
      printf("ERROR api=" BENCH_API " call=glGetString name=GL_RENDERER err=0x%04x\n",
             (unsigned)glGetError());
      return 0;
   }
   snprintf(out, out_size, "%s", renderer);
   if (version == NULL || sscanf(version, "%d.%d", &major, &minor) != 2 || major < 3 ||
       (major == 3 && minor < 3)) {
      printf("ERROR api=" BENCH_API " call=glGetString name=GL_VERSION value=\"%s\" want=3.3-core\n",
             version != NULL ? version : "?");
      return 0;
   }
   return 1;
}

/* 关上下文、窗口与读回缓冲。GL 对象随上下文一起释放，不逐个删除 */
static void
wgl_destroy(struct bench_gl *b)
{
   if (b->ctx != NULL) {
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(b->ctx);
      b->ctx = NULL;
   }
   if (b->hdc != NULL && b->hwnd != NULL) {
      ReleaseDC(b->hwnd, b->hdc);
      b->hdc = NULL;
   }
   if (b->hwnd != NULL) {
      DestroyWindow(b->hwnd);
      b->hwnd = NULL;
   }
   free(b->readback);
   b->readback = NULL;
}

/* 取全部 2.0 以上的入口；缺一个就写出名字并返回 0。必须在上下文为当前时调用 */
static int
gl_load(void)
{
   int missing = 0;

#define BENCH_GL_LOAD(ret, name, args)                                                          \
   do {                                                                                         \
      g_gl.name = (ret(APIENTRY *) args)(void *)wglGetProcAddress(#name);                        \
      if (g_gl.name == NULL) {                                                                  \
         printf("ERROR api=" BENCH_API " call=wglGetProcAddress name=%s missing\n", #name);      \
         missing++;                                                                             \
      }                                                                                         \
   } while (0);
   BENCH_GL_FUNCS(BENCH_GL_LOAD)
#undef BENCH_GL_LOAD
   return missing == 0;
}

/* ---- 着色器 -------------------------------------------------------------------------- */

/* 着色器源码：与 glsl\ 下的同名文件算法相同，y 按 OpenGL 的裁剪空间与 gl_FragCoord
   翻转。数值 1024、1080、960、540、256 分别是 bench_common.h 的 TEX_SIZE、BENCH_H、
   BENCH_W/2、BENCH_H/2、ALU_ITERS */
static const char *const SRC_VS_FULL =
   "#version 330 core\n"
   "void main()\n"
   "{\n"
   "   vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
   "   gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
   "}\n";

static const char *const SRC_VS_GEOM =
   "#version 330 core\n"
   "void main()\n"
   "{\n"
   "   uint t = uint(gl_VertexID) / 3u;\n"
   "   uint k = uint(gl_VertexID) % 3u;\n"
   "   vec2 cell = vec2(float(t % 1024u), float(t / 1024u));\n"
   "   vec2 origin = cell * vec2(1920.0 / 1024.0, 1080.0 / 1024.0);\n"
   "   vec2 corner = k == 0u ? vec2(0.0, 0.0) : (k == 1u ? vec2(1.5, 0.0) : vec2(0.0, 1.0));\n"
   "   vec2 px = origin + corner;\n"
   "   gl_Position = vec4(px.x / 960.0 - 1.0, 1.0 - px.y / 540.0, 0.0, 1.0);\n"
   "}\n";

static const char *const SRC_VS_QUAD =
   "#version 330 core\n"
   "layout(location = 0) in vec2 in_px;\n"
   "void main()\n"
   "{\n"
   "   gl_Position = vec4(in_px.x / 960.0 - 1.0, 1.0 - in_px.y / 540.0, 0.0, 1.0);\n"
   "}\n";

static const char *const SRC_FS_CONST =
   "#version 330 core\n"
   "out vec4 out_color;\n"
   "void main()\n"
   "{\n"
   "   out_color = vec4(0.25, 0.5, 0.75, 0.5);\n"
   "}\n";

static const char *const SRC_FS_TEX =
   "#version 330 core\n"
   "uniform sampler2D in_tex;\n"
   "out vec4 out_color;\n"
   "void main()\n"
   "{\n"
   "   vec2 st = vec2(1.0 / 1024.0, 1.0 / 1024.0);\n"
   "   vec2 uv = vec2(gl_FragCoord.x / 1024.0, (1080.0 - gl_FragCoord.y) / 1024.0);\n"
   "   vec4 c = texture(in_tex, uv)\n"
   "          + texture(in_tex, uv + vec2(st.x, 0.0))\n"
   "          + texture(in_tex, uv + vec2(0.0, st.y))\n"
   "          + texture(in_tex, uv + st);\n"
   "   out_color = c * 0.25;\n"
   "}\n";

static const char *const SRC_FS_ALU =
   "#version 330 core\n"
   "uniform vec4 ab;\n"
   "out vec4 out_color;\n"
   "void main()\n"
   "{\n"
   "   vec4 x = vec4(0.5, 0.25, 0.75, 1.0);\n"
   "   for (uint i = 0u; i < 256u; i++)\n"
   "      x = x * ab.x + ab.y;\n"
   "   out_color = x;\n"
   "}\n";

static const char *const SRC_FS_GREEN =
   "#version 330 core\n"
   "out vec4 out_color;\n"
   "void main()\n"
   "{\n"
   "   out_color = vec4(0.0, 1.0, 0.0, 1.0);\n"
   "}\n";

static const char *const SRC_FS_COLOR =
   "#version 330 core\n"
   "uniform vec4 color;\n"
   "out vec4 out_color;\n"
   "void main()\n"
   "{\n"
   "   out_color = color;\n"
   "}\n";

/* 编一个着色器；失败时写出阶段、源码名与编译日志的前 400 字节，返回 0。
   日志是程序输出的一部分，保持英文 */
static GLuint
make_shader(GLenum type, const char *src, const char *what)
{
   GLuint s = g_gl.glCreateShader(type);
   GLint ok = 0;

   if (s == 0) {
      printf("ERROR api=" BENCH_API " call=glCreateShader shader=%s glGetError=0x%04x\n", what,
             (unsigned)glGetError());
      return 0;
   }
   g_gl.glShaderSource(s, 1, &src, NULL);
   g_gl.glCompileShader(s);
   g_gl.glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
   if (!ok) {
      char log[401];
      GLsizei len = 0;

      log[0] = '\0';
      g_gl.glGetShaderInfoLog(s, (GLsizei)(sizeof(log) - 1), &len, log);
      log[sizeof(log) - 1] = '\0';
      printf("ERROR api=" BENCH_API " call=glCompileShader shader=%s log=\"%s\"\n", what, log);
      return 0;
   }
   return s;
}

/* 建一个程序；任一步失败时写出程序名与链接日志的前 400 字节，返回 0 */
static GLuint
make_program(const char *vs_src, const char *fs_src, const char *what)
{
   GLuint vs;
   GLuint fs;
   GLuint p;
   GLint ok = 0;

   vs = make_shader(GL_VERTEX_SHADER, vs_src, what);
   if (vs == 0)
      return 0;
   fs = make_shader(GL_FRAGMENT_SHADER, fs_src, what);
   if (fs == 0)
      return 0;
   p = g_gl.glCreateProgram();
   if (p == 0) {
      printf("ERROR api=" BENCH_API " call=glCreateProgram program=%s glGetError=0x%04x\n", what,
             (unsigned)glGetError());
      return 0;
   }
   g_gl.glAttachShader(p, vs);
   g_gl.glAttachShader(p, fs);
   g_gl.glLinkProgram(p);
   g_gl.glGetProgramiv(p, GL_LINK_STATUS, &ok);
   if (!ok) {
      char log[401];
      GLsizei len = 0;

      log[0] = '\0';
      g_gl.glGetProgramInfoLog(p, (GLsizei)(sizeof(log) - 1), &len, log);
      log[sizeof(log) - 1] = '\0';
      printf("ERROR api=" BENCH_API " call=glLinkProgram program=%s log=\"%s\"\n", what, log);
      return 0;
   }
   return p;
}

/* 取一个 uniform 的位置；为 -1 时程序里没有这个 uniform，写出名字并按失败处理 */
static int
get_uniform(GLuint prog, const char *name, const char *what, GLint *out)
{
   *out = g_gl.glGetUniformLocation(prog, name);
   if (*out < 0) {
      printf("ERROR api=" BENCH_API " call=glGetUniformLocation program=%s name=%s missing\n", what, name);
      return 0;
   }
   return 1;
}

/* ---- 资源创建 ------------------------------------------------------------------------ */

/* 建 FBO 与颜色纹理、纹理与采样器、draws 的顶点缓冲与两个 VAO、五个程序与查询。
   失败时写出调用名与返回值，返回 0 */
static int
setup(struct bench_gl *b)
{
   unsigned char *texels = NULL;
   float *quads = NULL;
   GLenum status;
   GLint attr;
   unsigned x;
   unsigned y;
   unsigned i;

   b->readback = malloc((size_t)BENCH_W * (size_t)BENCH_H * 4u);
   if (b->readback == NULL) {
      printf("ERROR api=" BENCH_API " call=malloc bytes=%llu\n",
             (unsigned long long)((size_t)BENCH_W * (size_t)BENCH_H * 4u));
      return 0;
   }

   /* 渲染目标：RGBA8 纹理作 FBO 的颜色附件。双线性只为完整性，不采样它 */
   glGenTextures(1, &b->color_tex);
   glBindTexture(GL_TEXTURE_2D, b->color_tex);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)BENCH_W, (GLsizei)BENCH_H, 0, GL_RGBA,
                GL_UNSIGNED_BYTE, NULL);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   if (glGetError() != GL_NO_ERROR) {
      printf("ERROR api=" BENCH_API " call=glTexImage2D object=color width=%u height=%u format=GL_RGBA8\n",
             (unsigned)BENCH_W, (unsigned)BENCH_H);
      return 0;
   }
   g_gl.glGenFramebuffers(1, &b->fbo);
   g_gl.glBindFramebuffer(GL_FRAMEBUFFER, b->fbo);
   g_gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, b->color_tex, 0);
   status = g_gl.glCheckFramebufferStatus(GL_FRAMEBUFFER);
   if (status != GL_FRAMEBUFFER_COMPLETE) {
      printf("ERROR api=" BENCH_API " call=glCheckFramebufferStatus fbo=%u status=0x%04x want=0x%04x\n",
             b->fbo, (unsigned)status, (unsigned)GL_FRAMEBUFFER_COMPLETE);
      return 0;
   }

   /* tex 的纹理：内容按 bench_texel 填，四个程序填出的字节相同 */
   texels = malloc((size_t)TEX_SIZE * (size_t)TEX_SIZE * 4u);
   if (texels == NULL) {
      printf("ERROR api=" BENCH_API " call=malloc bytes=%llu\n",
             (unsigned long long)((size_t)TEX_SIZE * (size_t)TEX_SIZE * 4u));
      return 0;
   }
   for (y = 0; y < TEX_SIZE; y++) {
      for (x = 0; x < TEX_SIZE; x++)
         bench_texel((int)x, (int)y, texels + ((size_t)y * TEX_SIZE + x) * 4u);
   }
   glGenTextures(1, &b->tex);
   glBindTexture(GL_TEXTURE_2D, b->tex);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, TEX_SIZE, TEX_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
   free(texels);
   texels = NULL;
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
   if (glGetError() != GL_NO_ERROR) {
      printf("ERROR api=" BENCH_API " call=glTexImage2D object=tex size=%u format=GL_RGBA8\n",
             (unsigned)TEX_SIZE);
      return 0;
   }

   /* draws 的方块顶点：第 i 个方块按三角带画四个顶点，依次是 (x,y)、(x+8,y)、
      (x,y+8)、(x+8,y+8) 像素，位置由 bench_draw_origin 算 */
   quads = malloc((size_t)DRAWS_COUNT * 4u * 2u * sizeof(float));
   if (quads == NULL) {
      printf("ERROR api=" BENCH_API " call=malloc bytes=%llu\n",
             (unsigned long long)((size_t)DRAWS_COUNT * 4u * 2u * sizeof(float)));
      return 0;
   }
   for (i = 0; i < DRAWS_COUNT; i++) {
      int ox;
      int oy;
      float *q = quads + (size_t)i * 8u;

      bench_draw_origin(i, &ox, &oy);
      q[0] = (float)ox;
      q[1] = (float)oy;
      q[2] = (float)(ox + DRAWS_CELL);
      q[3] = (float)oy;
      q[4] = (float)ox;
      q[5] = (float)(oy + DRAWS_CELL);
      q[6] = (float)(ox + DRAWS_CELL);
      q[7] = (float)(oy + DRAWS_CELL);
   }

   /* 核心上下文里必须有 VAO：空 VAO 给按顶点序号算位置的两个场景用 */
   g_gl.glGenVertexArrays(1, &b->vao_empty);
   g_gl.glGenVertexArrays(1, &b->vao_quad);
   g_gl.glBindVertexArray(b->vao_quad);
   g_gl.glGenBuffers(1, &b->vbo_draws);
   g_gl.glBindBuffer(GL_ARRAY_BUFFER, b->vbo_draws);
   g_gl.glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)DRAWS_COUNT * 4u * 2u * sizeof(float)), quads,
                     GL_STATIC_DRAW);
   free(quads);
   quads = NULL;
   if (glGetError() != GL_NO_ERROR) {
      printf("ERROR api=" BENCH_API " call=glBufferData object=draws bytes=%llu\n",
             (unsigned long long)((size_t)DRAWS_COUNT * 4u * 2u * sizeof(float)));
      return 0;
   }

   b->prog_fill = make_program(SRC_VS_FULL, SRC_FS_CONST, "fill");
   b->prog_tex = make_program(SRC_VS_FULL, SRC_FS_TEX, "tex");
   b->prog_alu = make_program(SRC_VS_FULL, SRC_FS_ALU, "alu");
   b->prog_geom = make_program(SRC_VS_GEOM, SRC_FS_GREEN, "geom");
   b->prog_draws = make_program(SRC_VS_QUAD, SRC_FS_COLOR, "draws");
   if (b->prog_fill == 0 || b->prog_tex == 0 || b->prog_alu == 0 || b->prog_geom == 0 ||
       b->prog_draws == 0)
      return 0;

   attr = g_gl.glGetAttribLocation(b->prog_draws, "in_px");
   if (attr < 0) {
      printf("ERROR api=" BENCH_API " call=glGetAttribLocation program=draws name=in_px missing\n");
      return 0;
   }
   g_gl.glEnableVertexAttribArray((GLuint)attr);
   g_gl.glVertexAttribPointer((GLuint)attr, 2, GL_FLOAT, GL_FALSE, (GLsizei)(2u * sizeof(float)), NULL);
   g_gl.glBindVertexArray(0);
   g_gl.glBindBuffer(GL_ARRAY_BUFFER, 0);

   if (!get_uniform(b->prog_tex, "in_tex", "tex", &b->loc_tex) ||
       !get_uniform(b->prog_alu, "ab", "alu", &b->loc_alu_ab) ||
       !get_uniform(b->prog_draws, "color", "draws", &b->loc_draw_color))
      return 0;

   /* 纹理单元 0 由场景绑定确定；这里只把采样器固定到单元 0 */
   g_gl.glUseProgram(b->prog_tex);
   g_gl.glUniform1i(b->loc_tex, 0);
   g_gl.glUseProgram(0);
   g_gl.glActiveTexture(GL_TEXTURE0);

   g_gl.glGenQueries(1, &b->query);

   glViewport(0, 0, (GLsizei)BENCH_W, (GLsizei)BENCH_H);
   glDisable(GL_DEPTH_TEST);
   glDisable(GL_CULL_FACE);
   glDisable(GL_DITHER);

   g_gl.glBindFramebuffer(GL_FRAMEBUFFER, b->fbo);
   if (glGetError() != GL_NO_ERROR) {
      printf("ERROR api=" BENCH_API " call=glBindFramebuffer fbo=%u glGetError=0x%04x\n", b->fbo,
             (unsigned)glGetError());
      return 0;
   }
   return 1;
}

/* ---- 提交 ---------------------------------------------------------------------------- */

/* 按场景设好管线状态并清渲染目标。状态都在计时区间之外设好，清屏也在查询之前 */
static void
scene_bind(struct bench_gl *b, int scene)
{
   g_gl.glBindFramebuffer(GL_FRAMEBUFFER, b->fbo);
   glViewport(0, 0, (GLsizei)BENCH_W, (GLsizei)BENCH_H);

   /* fill 要 SrcAlpha/InvSrcAlpha（颜色）与 One/InvSrcAlpha（透明度），其余场景不混合 */
   if (scene == BENCH_SCENE_FILL) {
      glEnable(GL_BLEND);
      g_gl.glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
   } else {
      glDisable(GL_BLEND);
   }
   glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
   glClear(GL_COLOR_BUFFER_BIT);

   switch (scene) {
   case BENCH_SCENE_FILL:
      g_gl.glUseProgram(b->prog_fill);
      g_gl.glBindVertexArray(b->vao_empty);
      break;
   case BENCH_SCENE_TEX:
      g_gl.glUseProgram(b->prog_tex);
      g_gl.glBindVertexArray(b->vao_empty);
      glBindTexture(GL_TEXTURE_2D, b->tex);
      break;
   case BENCH_SCENE_ALU:
      g_gl.glUseProgram(b->prog_alu);
      g_gl.glBindVertexArray(b->vao_empty);
      /* a = 1、b = 0：编译器不能把循环折掉，取值与其它三个程序相同 */
      g_gl.glUniform4f(b->loc_alu_ab, 1.0f, 0.0f, 0.0f, 0.0f);
      break;
   case BENCH_SCENE_GEOM:
      g_gl.glUseProgram(b->prog_geom);
      g_gl.glBindVertexArray(b->vao_empty);
      break;
   default: /* BENCH_SCENE_DRAWS */
      g_gl.glUseProgram(b->prog_draws);
      g_gl.glBindVertexArray(b->vao_quad);
      break;
   }
}

/* 发出这个场景的绘制：前四个场景每次提交画 k 遍，draws 固定 20,000 次。
   返回 1 = 没有 GL 错误；失败时把调用名写进 *call、错误码写进 *err */
static int
scene_draw(struct bench_gl *b, int scene, unsigned k, const char **call, GLenum *err)
{
   unsigned n;
   unsigned i;

   switch (scene) {
   case BENCH_SCENE_FILL:
   case BENCH_SCENE_TEX:
   case BENCH_SCENE_ALU:
      *call = "glDrawArrays(full)";
      for (n = 0; n < k; n++)
         glDrawArrays(GL_TRIANGLES, 0, 3);
      break;
   case BENCH_SCENE_GEOM:
      *call = "glDrawArrays(geom)";
      for (n = 0; n < k; n++)
         glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(GEOM_TRIS * 3u));
      break;
   default: /* BENCH_SCENE_DRAWS */
      *call = "glDrawArrays(draws)";
      for (i = 0; i < DRAWS_COUNT; i++) {
         float color[4];

         bench_draw_color_f(i, color);
         g_gl.glUniform4f(b->loc_draw_color, color[0], color[1], color[2], color[3]);
         /* 第 i 个方块的四个顶点从 4i 开始 */
         glDrawArrays(GL_TRIANGLE_STRIP, (GLint)(4u * i), 4);
      }
      break;
   }
   *err = glGetError();
   return *err == GL_NO_ERROR;
}

/* 一次提交：设状态、清屏、GL_TIME_ELAPSED 查询、绘制、glFinish、取结果。
   want_ts 为 0 时不用查询，只测 CPU 时间 */
static void
submit_once(struct bench_gl *b, int scene, unsigned k, int want_ts, struct gl_sample *s)
{
   const char *call = NULL;
   double c0;

   memset(s, 0, sizeof(*s));
   s->api_ok = 1;

   gl_drain_errors();
   scene_bind(b, scene);
   s->error = glGetError();
   if (s->error != GL_NO_ERROR) {
      s->api_ok = 0;
      s->fail_call = "scene state";
      return;
   }

   if (want_ts) {
      g_gl.glBeginQuery(GL_TIME_ELAPSED, b->query);
      s->timer_error = glGetError();
      if (s->timer_error != GL_NO_ERROR)
         want_ts = 0;
   }

   c0 = now_ms();
   if (!scene_draw(b, scene, k, &call, &s->error)) {
      s->api_ok = 0;
      s->fail_call = call;
   }
   if (want_ts)
      g_gl.glEndQuery(GL_TIME_ELAPSED);
   glFinish();
   s->cpu_ms = now_ms() - c0;

   if (want_ts && s->api_ok) {
      GLuint64 ns = 0;

      g_gl.glGetQueryObjectui64v(b->query, GL_QUERY_RESULT, &ns);
      s->timer_error = glGetError();
      if (s->timer_error == GL_NO_ERROR) {
         s->gpu_ms = (double)ns / 1e6;
         s->timer_ok = 1;
      }
   }
}

/* 正式测 reps 次：GL_TIME_ELAPSED 连续三次不可用时这个场景改用 CPU 时间并从头重测，
   写明原因。返回收集到的次数；失败时写 FAILED 行并返回 0 */
static unsigned
measure_reps(struct bench_gl *b, int scene, unsigned k, unsigned reps, int *use_gpu, double *gpu_ms,
             double *cpu_ms)
{
   const char *name = bench_scene_name(scene);
   unsigned n = 0;
   int streak = 0;
   int attempts;
   const int limit = (int)reps * 4 + 8;

   for (attempts = 0; n < reps && attempts < limit; attempts++) {
      struct gl_sample s;

      submit_once(b, scene, k, *use_gpu, &s);
      if (!s.api_ok) {
         char status[80];

         snprintf(status, sizeof(status), "glGetError=0x%04x", (unsigned)s.error);
         bench_print_error(BENCH_API, name, s.fail_call != NULL ? s.fail_call : "glDrawArrays", status);
         return 0;
      }
      if (!*use_gpu) {
         gpu_ms[n] = 0.0;
         cpu_ms[n] = s.cpu_ms;
         n++;
      } else if (s.timer_ok) {
         gpu_ms[n] = s.gpu_ms;
         cpu_ms[n] = s.cpu_ms;
         n++;
         streak = 0;
      } else if (++streak >= 3) {
         /* 连续三次的 GL_TIME_ELAPSED 都用不了：这个场景改用 CPU 时间，前面的几次一起重测 */
         snprintf(g_timer_reason, sizeof(g_timer_reason), "GL_TIME_ELAPSED glGetError=0x%04x",
                  (unsigned)s.timer_error);
         printf("NOTE api=" BENCH_API " scene=%s timer=cpu reason=%s\n", name, g_timer_reason);
         *use_gpu = 0;
         streak = 0;
         n = 0;
      }
   }
   if (n < reps) {
      printf("BENCH api=" BENCH_API " scene=%s FAILED glGetQueryObjectui64v attempts=%d\n", name, attempts);
      return 0;
   }
   return n;
}

/* ---- 读数与核对 ---------------------------------------------------------------------- */

/* 场景的读数：单位见 bench_common.h 的场景表。seconds 为一段提交的秒数 */
static double
scene_value(int scene, unsigned k, double seconds)
{
   if (!(seconds > 0.0))
      return 0.0;
   switch (scene) {
   case BENCH_SCENE_FILL:
      return (double)k * BENCH_W * BENCH_H / 1e9 / seconds;
   case BENCH_SCENE_TEX:
      return (double)k * BENCH_W * BENCH_H * 4.0 / 1e9 / seconds;
   case BENCH_SCENE_ALU:
      return (double)k * BENCH_W * BENCH_H * 2048.0 / 1e9 / seconds;
   case BENCH_SCENE_GEOM:
      return (double)k * (double)GEOM_TRIS / 1e6 / seconds;
   default: /* BENCH_SCENE_DRAWS */
      return (double)DRAWS_COUNT / 1e3 / seconds;
   }
}

static const char *
scene_unit(int scene)
{
   switch (scene) {
   case BENCH_SCENE_FILL:
      return "Gpix/s";
   case BENCH_SCENE_TEX:
      return "Gtexel/s";
   case BENCH_SCENE_ALU:
      return "GFLOPS";
   case BENCH_SCENE_GEOM:
      return "Mtri/s";
   default:
      return "kdraws/s";
   }
}

/* 读回一个像素：glReadPixels 的第 0 行在下方，按左上角原点换算 */
struct readback {
   const unsigned char *base;
};

static int
readback_pixel(void *p, int x, int y, unsigned char out[4])
{
   const struct readback *r = p;
   const unsigned char *px;

   if (x < 0 || x >= BENCH_W || y < 0 || y >= BENCH_H)
      return 1;
   px = r->base + ((size_t)(BENCH_H - 1 - y) * (size_t)BENCH_W + (size_t)x) * 4u;
   out[0] = px[0];
   out[1] = px[1];
   out[2] = px[2];
   out[3] = px[3];
   return 0;
}

/* 读回渲染目标并按场景表核对：0 = 通过，1 = 不符，2 = 表在当前 K 下不适用，
   -1 = 读回本身失败（错误码写进 *err） */
static int
readback_check(struct bench_gl *b, int scene, unsigned k, struct bench_fail *bad, GLenum *err)
{
   struct readback r;

   g_gl.glBindFramebuffer(GL_FRAMEBUFFER, b->fbo);
   glReadPixels(0, 0, (GLsizei)BENCH_W, (GLsizei)BENCH_H, GL_RGBA, GL_UNSIGNED_BYTE, b->readback);
   *err = glGetError();
   if (*err != GL_NO_ERROR)
      return -1;
   r.base = b->readback;
   return bench_check(scene, k, readback_pixel, &r, bad);
}

/* 跑一个场景：试跑定 K、正式测、读回核对、打结果行。返回 1 = 通过 */
static int
run_scene(struct bench_gl *b, int scene, const struct bench_args *a, int *use_gpu)
{
   const char *name = bench_scene_name(scene);
   struct bench_fail bad;
   double values[BENCH_MAX_REPS];
   double gpu_ms[BENCH_MAX_REPS];
   double cpu_ms[BENCH_MAX_REPS];
   double value = 0.0;
   double spread = 0.0;
   double gpu_med = 0.0;
   double cpu_med = 0.0;
   double dummy = 0.0;
   unsigned k = 1;
   unsigned n;
   unsigned i;
   GLenum err = GL_NO_ERROR;
   int rc;

   if (!*use_gpu)
      printf("NOTE api=" BENCH_API " scene=%s timer=cpu reason=%s\n", name, g_timer_reason);

   /* 试跑一次定 K：draws 固定 20,000 次绘制，不校准。试跑用的时间只影响 K 的大小 */
   if (scene != BENCH_SCENE_DRAWS) {
      struct gl_sample s;

      submit_once(b, scene, 1, *use_gpu, &s);
      if (!s.api_ok) {
         char status[80];

         snprintf(status, sizeof(status), "glGetError=0x%04x", (unsigned)s.error);
         bench_print_error(BENCH_API, name, s.fail_call != NULL ? s.fail_call : "glDrawArrays", status);
         return 0;
      }
      k = bench_calibrate_k(s.timer_ok ? s.gpu_ms : s.cpu_ms, (double)a->target_ms);
      if (k < bench_scene_min_k(scene))
         k = bench_scene_min_k(scene);
      if (k < 1)
         k = 1;
   }

   n = measure_reps(b, scene, k, a->reps, use_gpu, gpu_ms, cpu_ms);
   if (n == 0)
      return 0;

   /* draws 的读数是 CPU 秒；其余四个用 GPU 秒（没有查询结果时用 CPU 秒） */
   for (i = 0; i < n; i++) {
      const double ms = (scene == BENCH_SCENE_DRAWS || !*use_gpu) ? cpu_ms[i] : gpu_ms[i];

      values[i] = scene_value(scene, k, ms / 1000.0);
   }
   bench_median_spread(values, (int)n, &value, &spread);
   bench_median_spread(gpu_ms, (int)n, &gpu_med, &dummy);
   if (!*use_gpu)
      gpu_med = 0.0;
   bench_median_spread(cpu_ms, (int)n, &cpu_med, &dummy);

   rc = readback_check(b, scene, k, &bad, &err);
   if (rc < 0) {
      char status[80];

      snprintf(status, sizeof(status), "glGetError=0x%04x", (unsigned)err);
      bench_print_error(BENCH_API, name, "glReadPixels", status);
      return 0;
   }
   if (rc == 2) {
      /* 核对表在这个 K 下不成立：按 bench_common.h 的约定按通过处理，写明原因 */
      printf("NOTE api=" BENCH_API " scene=%s check skipped k=%u below table minimum %u\n", name, k,
             bench_scene_min_k(scene));
   }
   if (rc == 1) {
      bench_print_fail(BENCH_API, name, value, scene_unit(scene), gpu_med, cpu_med, k, n, spread, bad.x,
                       bad.y, bad.got, bad.want);
      return 0;
   }
   bench_print_scene(BENCH_API, name, value, scene_unit(scene), gpu_med, cpu_med, k, n, spread);
   return 1;
}

/* ---- 主程序 -------------------------------------------------------------------------- */

int
main(int argc, char **argv)
{
   struct bench_args a;
   struct bench_gl b;
   char renderer[256] = "?";
   int use_gpu = 1;
   unsigned pass = 0;
   unsigned fail = 0;
   unsigned scene;

   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
   if (bench_parse_args(argc, argv, &a) != 0)
      return BENCH_EXIT_USAGE;
   if (a.help) {
      bench_usage(argv[0], "");
      return BENCH_EXIT_OK;
   }

   memset(&b, 0, sizeof(b));
   if (!wgl_create(&b, renderer, sizeof(renderer))) {
      wgl_destroy(&b);
      return BENCH_EXIT_SETUP;
   }
   if (!gl_load()) {
      wgl_destroy(&b);
      return BENCH_EXIT_SETUP;
   }
   if (!setup(&b)) {
      printf("ERROR api=" BENCH_API " setup failed, renderer=\"%s\"\n", renderer);
      wgl_destroy(&b);
      return BENCH_EXIT_SETUP;
   }

   /* 试跑一次以判断 GL_TIME_ELAPSED 是否可用。用不了时整个程序按 CPU 时间，
     原因写进每个场景的 NOTE 行 */
   {
      struct gl_sample s;

      submit_once(&b, BENCH_SCENE_FILL, 1, 1, &s);
      use_gpu = s.timer_ok;
      if (!use_gpu) {
         if (s.timer_error != GL_NO_ERROR) {
            snprintf(g_timer_reason, sizeof(g_timer_reason), "GL_TIME_ELAPSED glGetError=0x%04x",
                     (unsigned)s.timer_error);
         } else if (!s.api_ok) {
            snprintf(g_timer_reason, sizeof(g_timer_reason), "%s glGetError=0x%04x",
                     s.fail_call != NULL ? s.fail_call : "glDrawArrays", (unsigned)s.error);
         } else {
            snprintf(g_timer_reason, sizeof(g_timer_reason), "GL_TIME_ELAPSED query result not usable");
         }
      }
   }
   bench_print_info(BENCH_API, renderer, 0, 0, use_gpu);
   if (!use_gpu)
      printf("NOTE api=" BENCH_API " timer=cpu reason=%s\n", g_timer_reason);

   for (scene = 0; scene < BENCH_SCENE_COUNT; scene++) {
      if ((a.scenes & BENCH_SCENE_BIT(scene)) == 0)
         continue;
      if (run_scene(&b, (int)scene, &a, &use_gpu))
         pass++;
      else
         fail++;
   }

   bench_print_summary(pass, fail, BENCH_API, renderer);
   wgl_destroy(&b);
   return fail != 0 ? BENCH_EXIT_FAIL : BENCH_EXIT_OK;
}
