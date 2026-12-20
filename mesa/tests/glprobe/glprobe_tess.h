/*
 * gpu-win/mesa/tests/glprobe/glprobe_tess.h：glprobe -tess 的细分测试。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：GL-ZINK-GL4
 *
 * 本文件另放 -tess 与 -fp64 共用的 GL 工具：建核心配置上下文、按名字取 4.x 的 GL 入口、
 * 建帧缓冲对象、编译程序、读回像素。glprobe_fp64.h 包含本文件。
 *
 * -tess 的做法：
 *   1. 建一个核心配置上下文（从 4.6 向下试到 3.2），再建一个 64×64 的 RGBA8 帧缓冲对象。
 *      补丁覆盖整个视口，细分求值着色器把 gl_TessCoord 映射成位置，颜色写 (u, v, 0, 1)；
 *      用 GL_PRIMITIVES_GENERATED 查询数这一次画出的图元数。
 *   2. 四个计数用例：四边形域级别 4（32 个三角形）、三角形域级别 3（13）、三角形域
 *      级别 4（24）、等值线外级别 (3, 5)（15 条线段）。四边形域那一项另读中心像素，
 *      期望 (130, 130, 0)。
 *   3. tess_primid：一次画 4 个补丁，补丁 i 映射到第 i 个象限，片元着色器写
 *      gl_PrimitiveID * 60；四个象限中心的红通道应为 0、60、120、180。
 *
 * 上下文低于 4.0 或没有 GL_ARB_tessellation_shader 时整组 SKIP，原因 no_tess：这一组
 * 是 OpenGL 4.0 起的核心功能，之前只有厂商扩展，判不了。
 *
 * 只为读回而画：画面只进帧缓冲对象，窗口一直隐藏，不调 ShowWindow、不调 SwapBuffers。
 *
 * 输出行：TEST <名> PASS|FAIL|SKIP，前面另有 GLP-CONTEXT、GLP-TESS 与 GLP-SHADER 等诊断行。
 */
#ifndef GLPROBE_TESS_H
#define GLPROBE_TESS_H

#include <windows.h>
#include <GL/gl.h>
#include <GL/wglext.h>

#include <stdio.h>
#include <string.h>

#include "glprobe_core.h"

/* 建上下文时尝试的版本，按顺序；第一个建成且 make current 成功的留下。 */
typedef struct {
   int major;
   int minor;
} glprobe_ctx_version;

static const glprobe_ctx_version glp_ctx_versions[] = {
   {4, 6}, {4, 5}, {4, 4}, {4, 3}, {4, 2}, {4, 1}, {4, 0}, {3, 3}, {3, 2},
};

#define GLPROBE_CTX_VERSION_COUNT (int)(sizeof(glp_ctx_versions) / sizeof(glp_ctx_versions[0]))

/* -tess 与 -fp64 用到的 GL 入口。GL 1.1 的函数由 opengl32.lib 直接链接，不在这里。 */
typedef struct {
   /* 着色器与程序 */
   PFNGLCREATESHADERPROC CreateShader;
   PFNGLSHADERSOURCEPROC ShaderSource;
   PFNGLCOMPILESHADERPROC CompileShader;
   PFNGLGETSHADERIVPROC GetShaderiv;
   PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog;
   PFNGLDELETESHADERPROC DeleteShader;
   PFNGLCREATEPROGRAMPROC CreateProgram;
   PFNGLATTACHSHADERPROC AttachShader;
   PFNGLLINKPROGRAMPROC LinkProgram;
   PFNGLGETPROGRAMIVPROC GetProgramiv;
   PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog;
   PFNGLDELETEPROGRAMPROC DeleteProgram;
   PFNGLUSEPROGRAMPROC UseProgram;
   PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation;
   PFNGLUNIFORM1FVPROC Uniform1fv;
   /* 顶点数组与缓冲 */
   PFNGLGENVERTEXARRAYSPROC GenVertexArrays;
   PFNGLBINDVERTEXARRAYPROC BindVertexArray;
   PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays;
   PFNGLGENBUFFERSPROC GenBuffers;
   PFNGLBINDBUFFERPROC BindBuffer;
   PFNGLBUFFERDATAPROC BufferData;
   PFNGLDELETEBUFFERSPROC DeleteBuffers;
   PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer;
   PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray;
   /* 帧缓冲 */
   PFNGLGENFRAMEBUFFERSPROC GenFramebuffers;
   PFNGLBINDFRAMEBUFFERPROC BindFramebuffer;
   PFNGLFRAMEBUFFERTEXTURE2DPROC FramebufferTexture2D;
   PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus;
   PFNGLDELETEFRAMEBUFFERSPROC DeleteFramebuffers;
   /* 查询 */
   PFNGLGENQUERIESPROC GenQueries;
   PFNGLBEGINQUERYPROC BeginQuery;
   PFNGLENDQUERYPROC EndQuery;
   PFNGLGETQUERYOBJECTUIVPROC GetQueryObjectuiv;
   PFNGLDELETEQUERIESPROC DeleteQueries;
   /* 细分 */
   PFNGLPATCHPARAMETERIPROC PatchParameteri;
   /* 计算着色器与 64 位顶点属性（只有 -fp64 要，按需取） */
   PFNGLDISPATCHCOMPUTEPROC DispatchCompute;
   PFNGLMEMORYBARRIERPROC MemoryBarrier;
   PFNGLBINDBUFFERBASEPROC BindBufferBase;
   PFNGLGETBUFFERSUBDATAPROC GetBufferSubData;
   PFNGLUNIFORM1IPROC Uniform1i;
   PFNGLUNIFORM1IVPROC Uniform1iv;
   PFNGLUNIFORM1DPROC Uniform1d;
   PFNGLUNIFORM2DPROC Uniform2d;
   PFNGLVERTEXATTRIBLPOINTERPROC VertexAttribLPointer;
} glprobe_gl;

/*
 * 取一个 GL 入口。取不到的打印一行并计数；用到的入口缺失时调用者判 FAIL，
 * 原因写 missing_entry_point。宏用 glprobe_gl_load 的局部变量 gl 与 missing。
 */
#define GLP_GL_LOAD(type, field, name)                                              \
   do {                                                                             \
      gl->field = (type)(void *)wglGetProcAddress(name);                            \
      if (gl->field == NULL) {                                                      \
         printf("GLP-PROC missing=%s\n", name);                                     \
         missing++;                                                                 \
      }                                                                             \
   } while (0)

/*
 * 取用到的 GL 入口。want_compute 为 0 时不取计算着色器的入口，want_attrib 为 0 时
 * 不取 64 位顶点属性的入口：4.0 的驱动本来就没有它们，取不到也不该算在缺失里。
 * 返回缺失的个数（每个已打印原因）。
 */
static int
glprobe_gl_load(glprobe_gl *gl, int want_compute, int want_attrib)
{
   int missing = 0;

   memset(gl, 0, sizeof(*gl));

   GLP_GL_LOAD(PFNGLCREATESHADERPROC, CreateShader, "glCreateShader");
   GLP_GL_LOAD(PFNGLSHADERSOURCEPROC, ShaderSource, "glShaderSource");
   GLP_GL_LOAD(PFNGLCOMPILESHADERPROC, CompileShader, "glCompileShader");
   GLP_GL_LOAD(PFNGLGETSHADERIVPROC, GetShaderiv, "glGetShaderiv");
   GLP_GL_LOAD(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog, "glGetShaderInfoLog");
   GLP_GL_LOAD(PFNGLDELETESHADERPROC, DeleteShader, "glDeleteShader");
   GLP_GL_LOAD(PFNGLCREATEPROGRAMPROC, CreateProgram, "glCreateProgram");
   GLP_GL_LOAD(PFNGLATTACHSHADERPROC, AttachShader, "glAttachShader");
   GLP_GL_LOAD(PFNGLLINKPROGRAMPROC, LinkProgram, "glLinkProgram");
   GLP_GL_LOAD(PFNGLGETPROGRAMIVPROC, GetProgramiv, "glGetProgramiv");
   GLP_GL_LOAD(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog, "glGetProgramInfoLog");
   GLP_GL_LOAD(PFNGLDELETEPROGRAMPROC, DeleteProgram, "glDeleteProgram");
   GLP_GL_LOAD(PFNGLUSEPROGRAMPROC, UseProgram, "glUseProgram");
   GLP_GL_LOAD(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation, "glGetUniformLocation");
   GLP_GL_LOAD(PFNGLUNIFORM1FVPROC, Uniform1fv, "glUniform1fv");
   GLP_GL_LOAD(PFNGLGENVERTEXARRAYSPROC, GenVertexArrays, "glGenVertexArrays");
   GLP_GL_LOAD(PFNGLBINDVERTEXARRAYPROC, BindVertexArray, "glBindVertexArray");
   GLP_GL_LOAD(PFNGLDELETEVERTEXARRAYSPROC, DeleteVertexArrays, "glDeleteVertexArrays");
   GLP_GL_LOAD(PFNGLGENBUFFERSPROC, GenBuffers, "glGenBuffers");
   GLP_GL_LOAD(PFNGLBINDBUFFERPROC, BindBuffer, "glBindBuffer");
   GLP_GL_LOAD(PFNGLBUFFERDATAPROC, BufferData, "glBufferData");
   GLP_GL_LOAD(PFNGLDELETEBUFFERSPROC, DeleteBuffers, "glDeleteBuffers");
   GLP_GL_LOAD(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer, "glVertexAttribPointer");
   GLP_GL_LOAD(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray,
               "glEnableVertexAttribArray");
   GLP_GL_LOAD(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers, "glGenFramebuffers");
   GLP_GL_LOAD(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer, "glBindFramebuffer");
   GLP_GL_LOAD(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D, "glFramebufferTexture2D");
   GLP_GL_LOAD(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus,
               "glCheckFramebufferStatus");
   GLP_GL_LOAD(PFNGLDELETEFRAMEBUFFERSPROC, DeleteFramebuffers, "glDeleteFramebuffers");
   GLP_GL_LOAD(PFNGLGENQUERIESPROC, GenQueries, "glGenQueries");
   GLP_GL_LOAD(PFNGLBEGINQUERYPROC, BeginQuery, "glBeginQuery");
   GLP_GL_LOAD(PFNGLENDQUERYPROC, EndQuery, "glEndQuery");
   GLP_GL_LOAD(PFNGLGETQUERYOBJECTUIVPROC, GetQueryObjectuiv, "glGetQueryObjectuiv");
   GLP_GL_LOAD(PFNGLDELETEQUERIESPROC, DeleteQueries, "glDeleteQueries");
   GLP_GL_LOAD(PFNGLPATCHPARAMETERIPROC, PatchParameteri, "glPatchParameteri");

   if (want_compute) {
      GLP_GL_LOAD(PFNGLDISPATCHCOMPUTEPROC, DispatchCompute, "glDispatchCompute");
      GLP_GL_LOAD(PFNGLMEMORYBARRIERPROC, MemoryBarrier, "glMemoryBarrier");
      GLP_GL_LOAD(PFNGLBINDBUFFERBASEPROC, BindBufferBase, "glBindBufferBase");
      GLP_GL_LOAD(PFNGLGETBUFFERSUBDATAPROC, GetBufferSubData, "glGetBufferSubData");
      GLP_GL_LOAD(PFNGLUNIFORM1IPROC, Uniform1i, "glUniform1i");
      GLP_GL_LOAD(PFNGLUNIFORM1IVPROC, Uniform1iv, "glUniform1iv");
      GLP_GL_LOAD(PFNGLUNIFORM1DPROC, Uniform1d, "glUniform1d");
      GLP_GL_LOAD(PFNGLUNIFORM2DPROC, Uniform2d, "glUniform2d");
   }
   if (want_attrib)
      GLP_GL_LOAD(PFNGLVERTEXATTRIBLPOINTERPROC, VertexAttribLPointer, "glVertexAttribLPointer");

   return missing;
}

/*
 * 建一个核心配置上下文并把 current 切过去。从 4.6 向下试到 3.2，第一个建成且
 * make current 成功的留下。返回 NULL 表示一个也没建成（已打印原因）。
 */
static HGLRC
glprobe_make_context(HDC hdc, PFNWGLCREATECONTEXTATTRIBSARBPROC create, int *major, int *minor)
{
   int i;

   for (i = 0; i < GLPROBE_CTX_VERSION_COUNT; i++) {
      const int attribs[] = {
         WGL_CONTEXT_MAJOR_VERSION_ARB, glp_ctx_versions[i].major,
         WGL_CONTEXT_MINOR_VERSION_ARB, glp_ctx_versions[i].minor,
         WGL_CONTEXT_PROFILE_MASK_ARB,  WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
         0,
      };
      const char *version;
      HGLRC ctx = create(hdc, NULL, attribs);

      if (ctx == NULL)
         continue;
      if (!wglMakeCurrent(hdc, ctx)) {
         wglDeleteContext(ctx);
         continue;
      }
      version = (const char *)glGetString(GL_VERSION);
      printf("GLP-CONTEXT profile=core requested=%d.%d version=\"%s\"\n",
             glp_ctx_versions[i].major, glp_ctx_versions[i].minor,
             version != NULL ? version : "(null)");
      *major = glp_ctx_versions[i].major;
      *minor = glp_ctx_versions[i].minor;
      return ctx;
   }

   printf("GLP-CONTEXT profile=core error=no_context "
          "reason=create_or_make_current_failed_for_4_6_to_3_2\n");
   return NULL;
}

/*
 * 建一个 size×size 的 RGBA8 颜色纹理并挂到新的帧缓冲对象上，绑定为读写目标。
 * 返回帧缓冲对象名，失败返回 0（已打印原因），*tex_out 为纹理名。
 */
static GLuint
glprobe_make_fbo(glprobe_gl *gl, int size, GLuint *tex_out)
{
   GLuint tex = 0;
   GLuint fbo = 0;
   GLenum err;
   GLenum status;

   while (glGetError() != GL_NO_ERROR) {
      /* 清掉此前留下的错误 */
   }
   glGenTextures(1, &tex);
   glBindTexture(GL_TEXTURE_2D, tex);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

   gl->GenFramebuffers(1, &fbo);
   gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
   gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
   status = gl->CheckFramebufferStatus(GL_FRAMEBUFFER);
   err = glGetError();
   if (status != GL_FRAMEBUFFER_COMPLETE || err != GL_NO_ERROR) {
      printf("GLP-FBO failed: object=%ux%u format=GL_RGBA8 status=0x%04x gl_error=0x%04x "
             "(framebuffer incomplete)\n",
             (unsigned)size, (unsigned)size, (unsigned)status, (unsigned)err);
      gl->DeleteFramebuffers(1, &fbo);
      glDeleteTextures(1, &tex);
      return 0;
   }
   *tex_out = tex;
   return fbo;
}

/*
 * 打印日志。stage 为 0 时打印程序的链接日志，否则打印该阶段着色器的编译日志。
 */
static void
glprobe_print_log(glprobe_gl *gl, GLenum stage, GLuint object)
{
   char log[4096] = "";
   GLint len = 0;

   if (stage == 0) {
      gl->GetProgramiv(object, GL_INFO_LOG_LENGTH, &len);
      if (len > 0)
         gl->GetProgramInfoLog(object, (GLsizei)sizeof(log), NULL, log);
      printf("GLP-LOG kind=program log=\"%s\"\n", log);
   } else {
      gl->GetShaderiv(object, GL_INFO_LOG_LENGTH, &len);
      if (len > 0)
         gl->GetShaderInfoLog(object, (GLsizei)sizeof(log), NULL, log);
      printf("GLP-LOG kind=shader stage=0x%04x log=\"%s\"\n", (unsigned)stage, log);
   }
}

/* 编译一个阶段；失败时打印日志并返回 0。 */
static GLuint
glprobe_make_shader(glprobe_gl *gl, GLenum stage, const char *source)
{
   GLuint shader = gl->CreateShader(stage);
   GLint ok = 0;

   gl->ShaderSource(shader, 1, &source, NULL);
   gl->CompileShader(shader);
   gl->GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
   if (!ok) {
      glprobe_print_log(gl, stage, shader);
      gl->DeleteShader(shader);
      return 0;
   }
   return shader;
}

/*
 * 编译并链接一个程序。四个阶段里给 NULL 的跳过。失败时打印日志与出错的阶段，
 * 返回 0。
 */
static GLuint
glprobe_make_program(glprobe_gl *gl, const char *vs, const char *tcs, const char *tes,
                     const char *fs)
{
   const struct {
      GLenum stage;
      const char *source;
   } stages[] = {
      {GL_VERTEX_SHADER, vs},
      {GL_TESS_CONTROL_SHADER, tcs},
      {GL_TESS_EVALUATION_SHADER, tes},
      {GL_FRAGMENT_SHADER, fs},
   };
   GLuint shaders[4] = {0, 0, 0, 0};
   GLuint prog = 0;
   GLint ok = 0;
   int i;

   for (i = 0; i < 4; i++) {
      if (stages[i].source == NULL)
         continue;
      shaders[i] = glprobe_make_shader(gl, stages[i].stage, stages[i].source);
      if (shaders[i] == 0) {
         for (int k = 0; k < 4; k++)
            if (shaders[k] != 0)
               gl->DeleteShader(shaders[k]);
         return 0;
      }
   }

   prog = gl->CreateProgram();
   for (i = 0; i < 4; i++)
      if (shaders[i] != 0)
         gl->AttachShader(prog, shaders[i]);
   gl->LinkProgram(prog);
   gl->GetProgramiv(prog, GL_LINK_STATUS, &ok);
   for (i = 0; i < 4; i++)
      if (shaders[i] != 0)
         gl->DeleteShader(shaders[i]);
   if (!ok) {
      glprobe_print_log(gl, 0, prog);
      gl->DeleteProgram(prog);
      return 0;
   }
   return prog;
}

/* 读回一个像素的 RGBA。 */
static void
glprobe_read_pixel(int x, int y, unsigned char rgba[4])
{
   glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

/* 画一次 GL_PATCHES 并取 GL_PRIMITIVES_GENERATED 的计数。查询失败返回 -1。 */
static long long
glprobe_count_primitives(glprobe_gl *gl, GLsizei vertices)
{
   GLuint query = 0;
   GLuint count = 0;
   GLenum err;

   while (glGetError() != GL_NO_ERROR) {
      /* 清掉此前留下的错误 */
   }
   gl->GenQueries(1, &query);
   gl->BeginQuery(GL_PRIMITIVES_GENERATED, query);
   glDrawArrays(GL_PATCHES, 0, vertices);
   gl->EndQuery(GL_PRIMITIVES_GENERATED);
   gl->GetQueryObjectuiv(query, GL_QUERY_RESULT, &count);
   err = glGetError();
   gl->DeleteQueries(1, &query);
   if (err != GL_NO_ERROR) {
      printf("GLP-QUERY failed: name=GL_PRIMITIVES_GENERATED gl_error=0x%04x value=unreliable\n",
             (unsigned)err);
      return -1;
   }
   return (long long)count;
}

/* ---- 着色器 ------------------------------------------------------------------------ */

/* 顶点着色器：补丁的四个控制点只占位，位置由细分求值着色器按 gl_TessCoord 算。 */
static const char glp_vs_patch[] =
   "#version 400 core\n"
   "layout(location = 0) in vec2 aPos;\n"
   "void main()\n"
   "{\n"
   "   gl_Position = vec4(aPos, 0.0, 1.0);\n"
   "}\n";

/* 细分控制着色器：级别由统一变量给，四个用例与 tess_primid 共用。 */
static const char glp_tcs_levels[] =
   "#version 400 core\n"
   "layout(vertices = 4) out;\n"
   "uniform float uOuter[4];\n"
   "uniform float uInner[2];\n"
   "void main()\n"
   "{\n"
   "   if (gl_InvocationID == 0) {\n"
   "      for (int i = 0; i < 4; i++) gl_TessLevelOuter[i] = uOuter[i];\n"
   "      for (int i = 0; i < 2; i++) gl_TessLevelInner[i] = uInner[i];\n"
   "   }\n"
   "   gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;\n"
   "}\n";

/* 四边形域：TessCoord 就是 (u, v)，颜色写 (u, v, 0, 1)。 */
static const char glp_tes_quads[] =
   "#version 400 core\n"
   "layout(quads, equal_spacing, ccw) in;\n"
   "out vec4 vColor;\n"
   "void main()\n"
   "{\n"
   "   vec2 uv = gl_TessCoord.xy;\n"
   "   gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);\n"
   "   vColor = vec4(uv, 0.0, 1.0);\n"
   "}\n";

/* 三角形域：TessCoord 是重心坐标，前两个分量当位置用。 */
static const char glp_tes_tri[] =
   "#version 400 core\n"
   "layout(triangles, equal_spacing, ccw) in;\n"
   "out vec4 vColor;\n"
   "void main()\n"
   "{\n"
   "   vec3 b = gl_TessCoord;\n"
   "   gl_Position = vec4(b.x * 2.0 - 1.0, b.y * 2.0 - 1.0, 0.0, 1.0);\n"
   "   vColor = vec4(b.x, b.y, 0.0, 1.0);\n"
   "}\n";

/* 等值线：TessCoord.x 沿线方向，TessCoord.y 跨线方向。 */
static const char glp_tes_iso[] =
   "#version 400 core\n"
   "layout(isolines, equal_spacing) in;\n"
   "out vec4 vColor;\n"
   "void main()\n"
   "{\n"
   "   vec2 uv = gl_TessCoord.xy;\n"
   "   gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);\n"
   "   vColor = vec4(uv, 0.0, 1.0);\n"
   "}\n";

static const char glp_fs_uv[] =
   "#version 400 core\n"
   "in vec4 vColor;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = vColor;\n"
   "}\n";

/* tess_primid 的求值着色器：补丁号经 gl_PrimitiveID 取，把补丁 i 平移到第 i 个象限。 */
static const char glp_tes_pid[] =
   "#version 400 core\n"
   "layout(quads, equal_spacing, ccw) in;\n"
   "void main()\n"
   "{\n"
   "   vec2 off = vec2(float(gl_PrimitiveID & 1), float((gl_PrimitiveID >> 1) & 1));\n"
   "   gl_Position = vec4(gl_TessCoord.xy + off - 1.0, 0.0, 1.0);\n"
   "}\n";

/* 片元着色器写 gl_PrimitiveID * 60：没有几何着色器时它是补丁号。 */
static const char glp_fs_pid[] =
   "#version 400 core\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = vec4(float(gl_PrimitiveID) * 60.0 / 255.0, 0.0, 0.0, 1.0);\n"
   "}\n";

/* ---- 用例与判据 -------------------------------------------------------------------- */

/* 一个计数用例的程序、细分级别与补丁顶点数。名字与期望图元数按同一顺序取自
 * glp_tess_expect。 */
typedef struct {
   const char *vs;
   const char *tcs;
   const char *tes;
   const char *fs;
   GLfloat outer[4];
   GLfloat inner[2];
   GLsizei vertices;
   int check_center;
} glprobe_tess_case;

/*
 * 四个计数用例。级别按各域用到的槽位填：四边形域四个外级别与两个内级别都用，
 * 三角形域用到外级别 [0]～[2] 与内级别 [0]，等值线用到外级别 [0]（线数）与 [1]
 * （每线的段数）。用不到的槽位填同一个值而不是 0：规范说这些槽位被忽略，但个别
 * 实现会对 0 做检查。
 */
static const glprobe_tess_case glp_tess_cases[GLPROBE_TESS_CASE_COUNT] = {
   {glp_vs_patch, glp_tcs_levels, glp_tes_quads, glp_fs_uv, {4.0f, 4.0f, 4.0f, 4.0f},
    {4.0f, 4.0f}, 4, 1},
   {glp_vs_patch, glp_tcs_levels, glp_tes_tri, glp_fs_uv, {3.0f, 3.0f, 3.0f, 3.0f},
    {3.0f, 3.0f}, 4, 0},
   {glp_vs_patch, glp_tcs_levels, glp_tes_tri, glp_fs_uv, {4.0f, 4.0f, 4.0f, 4.0f},
    {4.0f, 4.0f}, 4, 0},
   {glp_vs_patch, glp_tcs_levels, glp_tes_iso, glp_fs_uv, {3.0f, 5.0f, 1.0f, 1.0f},
    {1.0f, 1.0f}, 4, 0},
};

/* 整组跳过：每个子测试一行 SKIP，同一个原因。 */
static void
glprobe_tess_skip_all(const char *reason)
{
   int i;

   for (i = 0; i < GLPROBE_TESS_CASE_COUNT; i++)
      printf("TEST %s SKIP reason=%s\n", glp_tess_expect[i].name, reason);
   printf("TEST tess_primid SKIP reason=%s\n", reason);
}

/* 整组失败：每个子测试一行 FAIL，同一个原因。 */
static void
glprobe_tess_fail_all(const char *reason, int *fail)
{
   int i;

   for (i = 0; i < GLPROBE_TESS_CASE_COUNT; i++) {
      printf("TEST %s FAIL reason=%s\n", glp_tess_expect[i].name, reason);
      (*fail)++;
   }
   printf("TEST tess_primid FAIL reason=%s\n", reason);
   (*fail)++;
}

/* tess_primid：四个象限的像素与期望的红通道。 */
static void
glprobe_tess_primid_check(glprobe_gl *gl, int *pass, int *fail)
{
   const GLfloat outer[4] = {4.0f, 4.0f, 4.0f, 4.0f};
   const GLfloat inner[2] = {4.0f, 4.0f};
   GLuint prog;
   GLint loc;
   GLenum err;
   int ok = 1;
   int patch;

   prog = glprobe_make_program(gl, glp_vs_patch, glp_tcs_levels, glp_tes_pid, glp_fs_pid);
   if (prog == 0) {
      (*fail)++;
      printf("TEST tess_primid FAIL reason=program\n");
      return;
   }
   gl->UseProgram(prog);
   loc = gl->GetUniformLocation(prog, "uOuter");
   gl->Uniform1fv(loc, 4, outer);
   loc = gl->GetUniformLocation(prog, "uInner");
   gl->Uniform1fv(loc, 2, inner);
   gl->PatchParameteri(GL_PATCH_VERTICES, 4);

   glViewport(0, 0, GLPROBE_TESS_SIZE, GLPROBE_TESS_SIZE);
   glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
   glClear(GL_COLOR_BUFFER_BIT);
   glDrawArrays(GL_PATCHES, 0, 4 * 4);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-TESS name=tess_primid draw_failed: patches=4 gl_error=0x%04x\n", (unsigned)err);
      ok = 0;
   }

   for (patch = 0; patch < 4; patch++) {
      const int want = patch * GLPROBE_TESS_PRIMID_STEP;
      unsigned char px[4] = {0, 0, 0, 0};
      int x = 0, y = 0;

      glprobe_tess_quadrant_center(patch, GLPROBE_TESS_SIZE, &x, &y);
      glprobe_read_pixel(x, y, px);
      printf("GLP-TESS name=tess_primid patch=%d pixel=(%d,%d) rgba=%u,%u,%u,%u "
             "expect_r=%d tol=%d\n",
             patch, x, y, (unsigned)px[0], (unsigned)px[1], (unsigned)px[2], (unsigned)px[3],
             want, GLPROBE_TESS_PRIMID_TOL);
      if (!glprobe_channel_near(px[0], want, GLPROBE_TESS_PRIMID_TOL))
         ok = 0;
   }

   gl->DeleteProgram(prog);
   if (ok) {
      (*pass)++;
      printf("TEST tess_primid PASS\n");
   } else {
      (*fail)++;
      printf("TEST tess_primid FAIL reason=mismatch\n");
   }
}

/*
 * -tess 的入口：建上下文、帧缓冲对象与顶点缓冲，跑四个计数用例与 tess_primid。
 * 每个子测试经 pass 与 fail 累计；跳过时不计数。
 */
static void
glprobe_run_tess(HDC hdc, PFNWGLCREATECONTEXTATTRIBSARBPROC create, int *pass, int *fail)
{
   glprobe_gl gl;
   HGLRC ctx;
   GLuint fbo = 0;
   GLuint tex = 0;
   GLuint vao = 0;
   GLuint vbo = 0;
   float vertices[16 * 2];
   int major = 0, minor = 0;
   int i;

   if (create == NULL) {
      printf("GLP-TESS reason=no_tess detail=wglCreateContextAttribsARB_absent\n");
      glprobe_tess_skip_all("no_tess");
      return;
   }

   ctx = glprobe_make_context(hdc, create, &major, &minor);
   if (ctx == NULL) {
      printf("GLP-TESS reason=no_tess detail=no_context_4_6_to_3_2\n");
      glprobe_tess_skip_all("no_tess");
      return;
   }

   {
      const char *version = (const char *)glGetString(GL_VERSION);

      if (version == NULL || !glprobe_parse_version(version, &major, &minor) ||
          major * 10 + minor < 40) {
         printf("GLP-TESS reason=no_tess detail=version_below_4_0 version=\"%s\"\n",
                version != NULL ? version : "(null)");
         glprobe_tess_skip_all("no_tess");
         wglMakeCurrent(NULL, NULL);
         wglDeleteContext(ctx);
         return;
      }
   }

   if (collect_extensions() < 0 ||
       !glprobe_has_extension(g_ext_list, "GL_ARB_tessellation_shader")) {
      printf("GLP-TESS reason=no_tess detail=no_GL_ARB_tessellation_shader\n");
      glprobe_tess_skip_all("no_tess");
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(ctx);
      return;
   }

   if (glprobe_gl_load(&gl, 0, 0) != 0) {
      glprobe_tess_fail_all("missing_entry_point", fail);
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(ctx);
      return;
   }

   fbo = glprobe_make_fbo(&gl, GLPROBE_TESS_SIZE, &tex);
   if (fbo == 0) {
      glprobe_tess_fail_all("no_framebuffer", fail);
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(ctx);
      return;
   }

   /* 补丁的控制点只占位，位置由求值着色器给；最多四点一个补丁 × 4 个补丁。 */
   for (i = 0; i < 16 * 2; i++)
      vertices[i] = 0.0f;
   gl.GenVertexArrays(1, &vao);
   gl.BindVertexArray(vao);
   gl.GenBuffers(1, &vbo);
   gl.BindBuffer(GL_ARRAY_BUFFER, vbo);
   gl.BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(vertices), vertices, GL_STATIC_DRAW);
   gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * (GLsizei)sizeof(float), NULL);
   gl.EnableVertexAttribArray(0);

   for (i = 0; i < GLPROBE_TESS_CASE_COUNT; i++) {
      const glprobe_tess_case *c = &glp_tess_cases[i];
      const char *name = glp_tess_expect[i].name;
      const int expect = glp_tess_expect[i].primitives;
      GLuint prog = glprobe_make_program(&gl, c->vs, c->tcs, c->tes, c->fs);
      GLint loc;
      long long count;
      int ok;

      if (prog == 0) {
         (*fail)++;
         printf("TEST %s FAIL reason=program\n", name);
         continue;
      }
      gl.UseProgram(prog);
      loc = gl.GetUniformLocation(prog, "uOuter");
      gl.Uniform1fv(loc, 4, c->outer);
      loc = gl.GetUniformLocation(prog, "uInner");
      gl.Uniform1fv(loc, 2, c->inner);
      gl.PatchParameteri(GL_PATCH_VERTICES, c->vertices);

      glViewport(0, 0, GLPROBE_TESS_SIZE, GLPROBE_TESS_SIZE);
      glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);

      count = glprobe_count_primitives(&gl, c->vertices);
      printf("GLP-TESS name=%s primitives=%lld expect=%d\n", name, count, expect);
      ok = (count == (long long)expect);

      if (c->check_center) {
         unsigned char px[4] = {0, 0, 0, 0};

         glprobe_read_pixel(GLPROBE_TESS_CENTER_X, GLPROBE_TESS_CENTER_Y, px);
         printf("GLP-TESS name=%s pixel=(%d,%d) rgba=%u,%u,%u,%u expect=%d,%d,%d tol=%d\n", name,
                GLPROBE_TESS_CENTER_X, GLPROBE_TESS_CENTER_Y, (unsigned)px[0], (unsigned)px[1],
                (unsigned)px[2], (unsigned)px[3], GLPROBE_TESS_CENTER_R, GLPROBE_TESS_CENTER_G,
                GLPROBE_TESS_CENTER_B, GLPROBE_TESS_CENTER_TOL);
         ok = ok && glprobe_color_near(px, GLPROBE_TESS_CENTER_R, GLPROBE_TESS_CENTER_G,
                                       GLPROBE_TESS_CENTER_B, GLPROBE_TESS_CENTER_TOL);
      }

      gl.DeleteProgram(prog);
      if (ok) {
         (*pass)++;
         printf("TEST %s PASS\n", name);
      } else {
         (*fail)++;
         printf("TEST %s FAIL reason=%s\n", name, count < 0 ? "query_failed" : "mismatch");
      }
   }

   glprobe_tess_primid_check(&gl, pass, fail);

   gl.DeleteFramebuffers(1, &fbo);
   gl.DeleteBuffers(1, &vbo);
   gl.DeleteVertexArrays(1, &vao);
   glDeleteTextures(1, &tex);
   wglMakeCurrent(NULL, NULL);
   wglDeleteContext(ctx);
}

#endif /* GLPROBE_TESS_H */
