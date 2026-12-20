/*
 * gpu-win/mesa/tests/glprobe/glprobe_gl4.h：glprobe -gl4 的 OpenGL 4.0～4.6 代表功能测试。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：GL-ZINK-GL4
 *
 * 每一级两项，共 14 个子测试，偏重本项目靠模拟或靠放开上限得到的部分：
 *   4.0  gl40_cube_array        立方体数组纹理的第 2 层 +X 面
 *        gl40_sample_shading    4 倍多重采样下按 gl_SampleID 写不同值，再解析到单采样
 *   4.1  gl41_viewport_array    几何着色器把四个三角形发到四个视口
 *        gl41_tex_limits        16384×4 的二维与 2048×2×2 的三维纹理
 *   4.2  gl42_image_store       片元着色器逐像素 imageStore 并对原子计数器加一
 *        gl42_bptc              一块 BPTC 数据块（BC7 模式 6）解码后的颜色
 *   4.3  gl43_compute_ssbo      计算着色器 4×64 个调用原子加到存储缓冲
 *        gl43_texture_view      GL_RGBA8 纹理的 GL_RGBA8UI 视图
 *   4.4  gl44_buffer_storage    持久映射的顶点缓冲画三角形
 *        gl44_clear_texture     glClearTexImage 清成固定颜色
 *   4.5  gl45_cull_distance     gl_CullDistance 为负的图元被丢掉
 *        gl45_dsa                glCreateTextures 一路建纹理并采样
 *   4.6  gl46_indirect_count    glMultiDrawArraysIndirectCount 只画前两条命令
 *        gl46_polygon_offset_clamp  glPolygonOffsetClamp 把大偏移钳住
 *
 * 每个子测试自己建一个 64×64 的 GL_RGBA8 帧缓冲对象、自己清屏、自己删对象：前一项
 * 失败不影响后一项。只画进帧缓冲对象再读回，窗口一直隐藏，不调 ShowWindow、不调
 * SwapBuffers，屏上不出现任何画面。
 *
 * 上下文版本低于某一级时该级的两个子测试记 SKIP，原因写 gl_<主><次>（例如 gl_41）。
 * 一条判据要用的入口在上下文里取不到时，该项记 FAIL，原因 missing_entry_point。
 *
 * 读回判色每通道容差 ±2，计数类逐值相同。输出行：每个子测试一行 TEST，其前有
 * GLP-GL4 诊断行（读回像素、计数、纹理上限、GL 错误码）。
 *
 * GL 工具（取入口、建上下文、帧缓冲对象、编译程序、读回像素）来自 glprobe_tess.h。
 */
#ifndef GLPROBE_GL4_H
#define GLPROBE_GL4_H

#include "glprobe_tess.h"

/* -gl4 的帧缓冲边长与读回容差。 */
#define GLPROBE_GL4_SIZE 64
#define GLPROBE_GL4_TOL 2

/* gl41_viewport_array 的视口个数；视口 i 覆盖第 i 个象限。 */
#define GLPROBE_GL4_VIEWPORTS 4

/* gl46_polygon_offset_clamp 的钳值与三个深度（窗口坐标，见该子测试的注释）。 */
#define GLPROBE_GL4_CLAMP 0.25f
#define GLPROBE_GL4_DEPTH_A 0.5f
#define GLPROBE_GL4_DEPTH_B_PASS 0.4f
#define GLPROBE_GL4_DEPTH_B_FAIL 0.8f

/*
 * -gl4 用到的 4.x 入口。GL 1.1 的函数由 opengl32.lib 直接链接；GL 3.x 的函数在这里
 * 一并取；GL 4.x 的函数按上下文版本取。
 */
typedef struct {
   /* GL 3.x：纹理、渲染缓冲、帧缓冲复制、缓冲映射 */
   PFNGLACTIVETEXTUREPROC ActiveTexture;
   PFNGLTEXIMAGE3DPROC TexImage3D;
   PFNGLTEXSUBIMAGE3DPROC TexSubImage3D;
   PFNGLCOMPRESSEDTEXIMAGE2DPROC CompressedTexImage2D;
   PFNGLGENRENDERBUFFERSPROC GenRenderbuffers;
   PFNGLBINDRENDERBUFFERPROC BindRenderbuffer;
   PFNGLRENDERBUFFERSTORAGEPROC RenderbufferStorage;
   PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC RenderbufferStorageMultisample;
   PFNGLFRAMEBUFFERRENDERBUFFERPROC FramebufferRenderbuffer;
   PFNGLDELETERENDERBUFFERSPROC DeleteRenderbuffers;
   PFNGLBLITFRAMEBUFFERPROC BlitFramebuffer;
   PFNGLMAPBUFFERRANGEPROC MapBufferRange;
   PFNGLBINDBUFFERBASEPROC BindBufferBase;
   PFNGLGETBUFFERSUBDATAPROC GetBufferSubData;
   PFNGLUNIFORM1IPROC Uniform1i;
   PFNGLUNIFORM1IVPROC Uniform1iv;
   PFNGLUNIFORM2FVPROC Uniform2fv;
   PFNGLUNIFORM4FVPROC Uniform4fv;
   /* 4.0 起 */
   PFNGLMINSAMPLESHADINGPROC MinSampleShading;
   /* 4.1 起 */
   PFNGLVIEWPORTINDEXEDFPROC ViewportIndexedf;
   /* 4.2 起 */
   PFNGLBINDIMAGETEXTUREPROC BindImageTexture;
   PFNGLMEMORYBARRIERPROC MemoryBarrier;
   PFNGLTEXSTORAGE2DPROC TexStorage2D;
   /* 4.3 起 */
   PFNGLDISPATCHCOMPUTEPROC DispatchCompute;
   PFNGLTEXTUREVIEWPROC TextureView;
   /* 4.4 起 */
   PFNGLBUFFERSTORAGEPROC BufferStorage;
   PFNGLCLEARTEXIMAGEPROC ClearTexImage;
   /* 4.5 起 */
   PFNGLCREATETEXTURESPROC CreateTextures;
   PFNGLTEXTURESTORAGE2DPROC TextureStorage2D;
   PFNGLTEXTURESUBIMAGE2DPROC TextureSubImage2D;
   PFNGLBINDTEXTUREUNITPROC BindTextureUnit;
   /* 4.6 起 */
   PFNGLMULTIDRAWARRAYSINDIRECTCOUNTPROC MultiDrawArraysIndirectCount;
   PFNGLPOLYGONOFFSETCLAMPPROC PolygonOffsetClamp;
} glprobe_gl4_gl;

/*
 * 取 -gl4 用到的入口。GL 3.x 的一律取；4.x 的按上下文版本取，低版本没有的入口不取，
 * 这样不发生实际的取失败。返回取不到的个数，每个已打印一行 GLP-PROC。
 */
static int
glprobe_gl4_load(glprobe_gl4_gl *g4, int version)
{
   glprobe_gl4_gl *gl = g4;
   int missing = 0;

   memset(g4, 0, sizeof(*g4));

   GLP_GL_LOAD(PFNGLACTIVETEXTUREPROC, ActiveTexture, "glActiveTexture");
   GLP_GL_LOAD(PFNGLTEXIMAGE3DPROC, TexImage3D, "glTexImage3D");
   GLP_GL_LOAD(PFNGLTEXSUBIMAGE3DPROC, TexSubImage3D, "glTexSubImage3D");
   GLP_GL_LOAD(PFNGLCOMPRESSEDTEXIMAGE2DPROC, CompressedTexImage2D, "glCompressedTexImage2D");
   GLP_GL_LOAD(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers, "glGenRenderbuffers");
   GLP_GL_LOAD(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer, "glBindRenderbuffer");
   GLP_GL_LOAD(PFNGLRENDERBUFFERSTORAGEPROC, RenderbufferStorage, "glRenderbufferStorage");
   GLP_GL_LOAD(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC, RenderbufferStorageMultisample,
               "glRenderbufferStorageMultisample");
   GLP_GL_LOAD(PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer,
               "glFramebufferRenderbuffer");
   GLP_GL_LOAD(PFNGLDELETERENDERBUFFERSPROC, DeleteRenderbuffers, "glDeleteRenderbuffers");
   GLP_GL_LOAD(PFNGLBLITFRAMEBUFFERPROC, BlitFramebuffer, "glBlitFramebuffer");
   GLP_GL_LOAD(PFNGLMAPBUFFERRANGEPROC, MapBufferRange, "glMapBufferRange");
   GLP_GL_LOAD(PFNGLBINDBUFFERBASEPROC, BindBufferBase, "glBindBufferBase");
   GLP_GL_LOAD(PFNGLGETBUFFERSUBDATAPROC, GetBufferSubData, "glGetBufferSubData");
   GLP_GL_LOAD(PFNGLUNIFORM1IPROC, Uniform1i, "glUniform1i");
   GLP_GL_LOAD(PFNGLUNIFORM1IVPROC, Uniform1iv, "glUniform1iv");
   GLP_GL_LOAD(PFNGLUNIFORM2FVPROC, Uniform2fv, "glUniform2fv");
   GLP_GL_LOAD(PFNGLUNIFORM4FVPROC, Uniform4fv, "glUniform4fv");

   if (version >= 40)
      GLP_GL_LOAD(PFNGLMINSAMPLESHADINGPROC, MinSampleShading, "glMinSampleShading");
   if (version >= 41)
      GLP_GL_LOAD(PFNGLVIEWPORTINDEXEDFPROC, ViewportIndexedf, "glViewportIndexedf");
   if (version >= 42) {
      GLP_GL_LOAD(PFNGLBINDIMAGETEXTUREPROC, BindImageTexture, "glBindImageTexture");
      GLP_GL_LOAD(PFNGLMEMORYBARRIERPROC, MemoryBarrier, "glMemoryBarrier");
      GLP_GL_LOAD(PFNGLTEXSTORAGE2DPROC, TexStorage2D, "glTexStorage2D");
   }
   if (version >= 43) {
      GLP_GL_LOAD(PFNGLDISPATCHCOMPUTEPROC, DispatchCompute, "glDispatchCompute");
      GLP_GL_LOAD(PFNGLTEXTUREVIEWPROC, TextureView, "glTextureView");
   }
   if (version >= 44) {
      GLP_GL_LOAD(PFNGLBUFFERSTORAGEPROC, BufferStorage, "glBufferStorage");
      GLP_GL_LOAD(PFNGLCLEARTEXIMAGEPROC, ClearTexImage, "glClearTexImage");
   }
   if (version >= 45) {
      GLP_GL_LOAD(PFNGLCREATETEXTURESPROC, CreateTextures, "glCreateTextures");
      GLP_GL_LOAD(PFNGLTEXTURESTORAGE2DPROC, TextureStorage2D, "glTextureStorage2D");
      GLP_GL_LOAD(PFNGLTEXTURESUBIMAGE2DPROC, TextureSubImage2D, "glTextureSubImage2D");
      GLP_GL_LOAD(PFNGLBINDTEXTUREUNITPROC, BindTextureUnit, "glBindTextureUnit");
   }
   if (version >= 46) {
      GLP_GL_LOAD(PFNGLMULTIDRAWARRAYSINDIRECTCOUNTPROC, MultiDrawArraysIndirectCount,
                  "glMultiDrawArraysIndirectCount");
      GLP_GL_LOAD(PFNGLPOLYGONOFFSETCLAMPPROC, PolygonOffsetClamp, "glPolygonOffsetClamp");
   }

   return missing;
}

/* ---- 公用 -------------------------------------------------------------------------- */

/*
 * 一个子测试的 TEST 行。reason 为 NULL 表示通过。被跳过的项不经过这里，不计 pass 与 fail。
 */
static void
glprobe_gl4_test(const char *name, int ok, const char *reason, int *pass, int *fail)
{
   if (ok) {
      (*pass)++;
      printf("TEST %s PASS\n", name);
   } else {
      (*fail)++;
      printf("TEST %s FAIL reason=%s\n", name, reason != NULL ? reason : "mismatch");
   }
}

/*
 * 子测试的入口缺失时记 FAIL 并返回。用到的子测试必须已有名为 name 的字符串、pass 与
 * fail 两个指针，且在任何分配之前调用。
 */
#define GLPROBE_GL4_NEED(ptr)                                                   \
   do {                                                                         \
      if ((ptr) == NULL) {                                                      \
         glprobe_gl4_test(name, 0, "missing_entry_point", pass, fail);          \
         return;                                                                \
      }                                                                         \
   } while (0)

/* 清掉此前留下的 GL 错误。每个子测试开头调用，判据只反映本项自己的调用。 */
static void
glprobe_gl4_clear_errors(void)
{
   while (glGetError() != GL_NO_ERROR) {
      /* 清掉此前留下的错误 */
   }
}

/*
 * 子测试的公共开头：清错误、建 64×64 的 RGBA8 帧缓冲对象、绑定共用的空顶点数组、
 * 设视口并清成 clear 色。返回帧缓冲对象名，0 表示建不成（已打印原因）。
 */
static GLuint
glprobe_gl4_begin(glprobe_gl *gl, GLuint vao, const GLfloat clear[4], GLuint *tex)
{
   GLuint fbo;

   glprobe_gl4_clear_errors();
   fbo = glprobe_make_fbo(gl, GLPROBE_GL4_SIZE, tex);
   if (fbo == 0)
      return 0;
   gl->BindVertexArray(vao);
   glViewport(0, 0, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE);
   glClearColor(clear[0], clear[1], clear[2], clear[3]);
   glClear(GL_COLOR_BUFFER_BIT);
   return fbo;
}

/* 子测试的公共收尾：解绑并删掉帧缓冲对象、颜色纹理与程序。 */
static void
glprobe_gl4_close(glprobe_gl *gl, GLuint fbo, GLuint tex, GLuint prog)
{
   gl->BindFramebuffer(GL_FRAMEBUFFER, 0);
   if (prog != 0)
      gl->DeleteProgram(prog);
   if (fbo != 0)
      gl->DeleteFramebuffers(1, &fbo);
   if (tex != 0)
      glDeleteTextures(1, &tex);
}

/* 读回一个像素并按期望颜色判，同时打印一行。返回是否在容差内。 */
static int
glprobe_gl4_check_pixel(const char *name, int x, int y, int r, int g, int b)
{
   unsigned char px[4] = {0, 0, 0, 0};

   glprobe_read_pixel(x, y, px);
   printf("GLP-GL4 name=%s pixel=(%d,%d) rgba=%u,%u,%u,%u expect=%d,%d,%d tol=%d\n", name, x, y,
          (unsigned)px[0], (unsigned)px[1], (unsigned)px[2], (unsigned)px[3], r, g, b,
          GLPROBE_GL4_TOL);
   return glprobe_color_near(px, r, g, b, GLPROBE_GL4_TOL);
}

/*
 * 整幅读回并与 want 逐字节比（每通道容差 tol）。want 按行优先、y=0 在最下一行。
 * 返回不符的字节数，并打印第一个不符的字节与总数。
 */
static int
glprobe_gl4_compare_image(const char *name, const unsigned char *want, int tol)
{
   unsigned char have[GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4];
   const int bytes = GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4;
   int bad = 0;
   int i;

   glReadPixels(0, 0, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE, GL_RGBA, GL_UNSIGNED_BYTE, have);
   for (i = 0; i < bytes; i++) {
      if (glprobe_channel_near(have[i], want[i], tol))
         continue;
      if (bad == 0) {
         const int pixel = i / 4;
         printf("GLP-GL4 name=%s first_mismatch pixel=(%d,%d) channel=%d have=%u expect=%u tol=%d\n",
                name, pixel % GLPROBE_GL4_SIZE, pixel / GLPROBE_GL4_SIZE, i % 4,
                (unsigned)have[i], want[i], tol);
      }
      bad++;
   }
   printf("GLP-GL4 name=%s image_mismatch bytes=%d of %d\n", name, bad, bytes);
   return bad;
}

/* 上下文版本不够时的原因串：gl_<主><次>。返回 buf。 */
static const char *
glprobe_gl4_skip_reason(int level, char *buf, size_t cap)
{
   snprintf(buf, cap, "gl_%d", level);
   return buf;
}

/* 覆盖整个视口的三角形，位置由 gl_VertexID 算（不建顶点缓冲），vUV 是 0..1 的纹理坐标。 */
static const char glp_gl4_vs_full[] =
   "#version 400 core\n"
   "out vec2 vUV;\n"
   "void main()\n"
   "{\n"
   "   vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
   "   vUV = p;\n"
   "   gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
   "}\n";

/* ---- 4.0 --------------------------------------------------------------------------- */

/*
 * 两个立方体组成的立方体数组纹理：第 1 层（第二个立方体）的 +X 面填绿，其余黑。
 * 按方向 (1,0,0) 分别采第 1 层与第 0 层：前者绿、后者黑，证明层号生效且面选对了。
 */
static const char glp_gl4_fs_cube_array[] =
   "#version 400 core\n"
   "uniform samplerCubeArray uCube;\n"
   "uniform float uLayer;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = texture(uCube, vec4(1.0, 0.0, 0.0, uLayer));\n"
   "}\n";

static void
gl4_cube_array(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl40_cube_array";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   const GLfloat layer[2] = {1.0f, 0.0f};
   unsigned char data[2 * 6 * 4];
   GLuint fbo, tex = 0, cube = 0, prog = 0;
   GLint loc;
   GLenum err;
   int ok = 1;
   int i;

   GLPROBE_GL4_NEED(g4->ActiveTexture);
   GLPROBE_GL4_NEED(g4->TexImage3D);
   GLPROBE_GL4_NEED(g4->Uniform1i);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   /* 面的次序是 +X、-X、+Y、-Y、+Z、-Z；第 0 层六个面全黑，第 1 层只有 +X 面绿。方向
    * (1,0,0) 采到的正是 +X 面，因此绿的那一层能同时证明层号与面的选择都对。 */
   for (i = 0; i < 2 * 6 * 4; i += 4) {
      data[i + 0] = 0;
      data[i + 1] = (i >= 6 * 4 && i < 6 * 4 + 4) ? 255 : 0;
      data[i + 2] = 0;
      data[i + 3] = 255;
   }

   glGenTextures(1, &cube);
   glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, cube);
   glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   g4->TexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY, 0, GL_RGBA8, 1, 1, 12, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                  data);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s upload_failed: target=GL_TEXTURE_CUBE_MAP_ARRAY size=1x1x12 "
             "gl_error=0x%04x\n",
             name, (unsigned)err);
      ok = 0;
   }

   prog = glprobe_make_program(gl, glp_gl4_vs_full, NULL, NULL, glp_gl4_fs_cube_array);
   if (prog == 0) {
      glprobe_gl4_close(gl, fbo, tex, prog);
      glDeleteTextures(1, &cube);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   loc = gl->GetUniformLocation(prog, "uCube");
   g4->Uniform1i(loc, 0);
   loc = gl->GetUniformLocation(prog, "uLayer");
   g4->ActiveTexture(GL_TEXTURE0);
   glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, cube);

   gl->Uniform1fv(loc, 1, &layer[0]);
   glClear(GL_COLOR_BUFFER_BIT);
   glDrawArrays(GL_TRIANGLES, 0, 3);
   ok = glprobe_gl4_check_pixel(name, 32, 32, 0, 255, 0) && ok;

   gl->Uniform1fv(loc, 1, &layer[1]);
   glClear(GL_COLOR_BUFFER_BIT);
   glDrawArrays(GL_TRIANGLES, 0, 3);
   ok = glprobe_gl4_check_pixel(name, 32, 32, 0, 0, 0) && ok;

   glprobe_gl4_close(gl, fbo, tex, prog);
   glDeleteTextures(1, &cube);
   glprobe_gl4_test(name, ok, "mismatch", pass, fail);
}

/*
 * 4 倍多重采样的渲染缓冲里按 gl_SampleID 写 0、85、170、255，再解析到单采样纹理。
 * 四个采样的平均值是 127.5，读回 127 或 128 都算过（容差 ±2）。
 */
static const char glp_gl4_fs_sample_id[] =
   "#version 400 core\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = vec4(float(gl_SampleID) * 85.0 / 255.0, 0.0, 0.0, 1.0);\n"
   "}\n";

static void
gl4_sample_shading(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl40_sample_shading";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   GLuint fbo, tex = 0, ms_fbo = 0, rb = 0, prog = 0;
   GLint max_samples = 0;
   GLenum status;
   GLenum err;
   int ok;

   GLPROBE_GL4_NEED(g4->GenRenderbuffers);
   GLPROBE_GL4_NEED(g4->BindRenderbuffer);
   GLPROBE_GL4_NEED(g4->RenderbufferStorageMultisample);
   GLPROBE_GL4_NEED(g4->FramebufferRenderbuffer);
   GLPROBE_GL4_NEED(g4->DeleteRenderbuffers);
   GLPROBE_GL4_NEED(g4->BlitFramebuffer);
   GLPROBE_GL4_NEED(g4->MinSampleShading);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
   printf("GLP-GL4 name=%s max_samples=%d samples=4\n", name, (int)max_samples);
   if (max_samples < 4) {
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "no_4x_multisample", pass, fail);
      return;
   }

   g4->GenRenderbuffers(1, &rb);
   g4->BindRenderbuffer(GL_RENDERBUFFER, rb);
   g4->RenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, GLPROBE_GL4_SIZE,
                                      GLPROBE_GL4_SIZE);
   gl->GenFramebuffers(1, &ms_fbo);
   gl->BindFramebuffer(GL_FRAMEBUFFER, ms_fbo);
   g4->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
   status = gl->CheckFramebufferStatus(GL_FRAMEBUFFER);
   if (status != GL_FRAMEBUFFER_COMPLETE) {
      printf("GLP-GL4 name=%s multisample_fbo_incomplete: samples=4 format=GL_RGBA8 "
             "status=0x%04x\n",
             name, (unsigned)status);
      gl->BindFramebuffer(GL_FRAMEBUFFER, 0);
      gl->DeleteFramebuffers(1, &ms_fbo);
      g4->DeleteRenderbuffers(1, &rb);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "no_multisample_framebuffer", pass, fail);
      return;
   }

   prog = glprobe_make_program(gl, glp_gl4_vs_full, NULL, NULL, glp_gl4_fs_sample_id);
   if (prog == 0) {
      gl->BindFramebuffer(GL_FRAMEBUFFER, 0);
      gl->DeleteFramebuffers(1, &ms_fbo);
      g4->DeleteRenderbuffers(1, &rb);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }

   glViewport(0, 0, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE);
   glClearColor(clear[0], clear[1], clear[2], clear[3]);
   glClear(GL_COLOR_BUFFER_BIT);
   gl->UseProgram(prog);
   glEnable(GL_SAMPLE_SHADING);
   g4->MinSampleShading(1.0f);
   glDrawArrays(GL_TRIANGLES, 0, 3);
   err = glGetError();
   glDisable(GL_SAMPLE_SHADING);
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s draw_failed: samples=4 gl_error=0x%04x\n", name, (unsigned)err);
   }

   /* 解析到单采样纹理：把多重采样的渲染缓冲拷进 64×64 的 RGBA8 颜色纹理。 */
   gl->BindFramebuffer(GL_READ_FRAMEBUFFER, ms_fbo);
   gl->BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
   g4->BlitFramebuffer(0, 0, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE, 0, 0, GLPROBE_GL4_SIZE,
                       GLPROBE_GL4_SIZE, GL_COLOR_BUFFER_BIT, GL_NEAREST);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s resolve_failed: gl_error=0x%04x\n", name, (unsigned)err);
   }
   gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);

   ok = glprobe_gl4_check_pixel(name, 32, 32, 128, 0, 0) && (err == GL_NO_ERROR);

   gl->BindFramebuffer(GL_FRAMEBUFFER, 0);
   gl->DeleteFramebuffers(1, &ms_fbo);
   g4->DeleteRenderbuffers(1, &rb);
   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok, "mismatch", pass, fail);
}

/* ---- 4.1 --------------------------------------------------------------------------- */

/* 几何着色器把一个属性全由 gl_VertexID 算的三角形发到 gl_PrimitiveIDIn 号视口。 */
static const char glp_gl4_vs_screen[] =
   "#version 410 core\n"
   "void main()\n"
   "{\n"
   "   vec2 pos[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));\n"
   "   gl_Position = vec4(pos[gl_VertexID % 3], 0.0, 1.0);\n"
   "}\n";

static const char glp_gl4_gs_viewport[] =
   "#version 410 core\n"
   "layout(triangles) in;\n"
   "layout(triangle_strip, max_vertices = 3) out;\n"
   "flat out int vViewport;\n"
   "void main()\n"
   "{\n"
   "   gl_ViewportIndex = gl_PrimitiveIDIn;\n"
   "   vViewport = gl_PrimitiveIDIn;\n"
   "   for (int i = 0; i < 3; i++) {\n"
   "      gl_Position = gl_in[i].gl_Position;\n"
   "      EmitVertex();\n"
   "   }\n"
   "   EndPrimitive();\n"
   "}\n";

/* 视口号由几何着色器用 flat 变量传下来：gl_ViewportIndex 在片元着色器里要 GLSL 4.30。 */
static const char glp_gl4_fs_viewport[] =
   "#version 410 core\n"
   "flat in int vViewport;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = vec4(float(vViewport) * 60.0 / 255.0, 0.0, 0.0, 1.0);\n"
   "}\n";

/* 编译并链接一个带几何着色器的程序。失败时打印日志并返回 0。 */
static GLuint
glprobe_gl4_make_program_gs(glprobe_gl *gl, const char *vs, const char *gs, const char *fs)
{
   const struct {
      GLenum stage;
      const char *source;
   } stages[] = {
      {GL_VERTEX_SHADER, vs},
      {GL_GEOMETRY_SHADER, gs},
      {GL_FRAGMENT_SHADER, fs},
   };
   GLuint shaders[3] = {0, 0, 0};
   GLuint prog;
   GLint ok = 0;
   int i;

   for (i = 0; i < 3; i++) {
      shaders[i] = glprobe_make_shader(gl, stages[i].stage, stages[i].source);
      if (shaders[i] == 0) {
         for (int k = 0; k < 3; k++)
            if (shaders[k] != 0)
               gl->DeleteShader(shaders[k]);
         return 0;
      }
   }
   prog = gl->CreateProgram();
   for (i = 0; i < 3; i++)
      gl->AttachShader(prog, shaders[i]);
   gl->LinkProgram(prog);
   gl->GetProgramiv(prog, GL_LINK_STATUS, &ok);
   for (i = 0; i < 3; i++)
      gl->DeleteShader(shaders[i]);
   if (!ok) {
      glprobe_print_log(gl, 0, prog);
      gl->DeleteProgram(prog);
      return 0;
   }
   return prog;
}

static void
gl4_viewport_array(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl41_viewport_array";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   const int half = GLPROBE_GL4_SIZE / 2;
   GLuint fbo, tex = 0, prog = 0;
   GLint max_viewports = 0;
   int ok = 1;
   int i;

   GLPROBE_GL4_NEED(g4->ViewportIndexedf);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   glGetIntegerv(GL_MAX_VIEWPORTS, &max_viewports);
   printf("GLP-GL4 name=%s max_viewports=%d viewports=%d\n", name, (int)max_viewports,
          GLPROBE_GL4_VIEWPORTS);
   if (max_viewports < GLPROBE_GL4_VIEWPORTS) {
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "no_4_viewports", pass, fail);
      return;
   }

   prog = glprobe_gl4_make_program_gs(gl, glp_gl4_vs_screen, glp_gl4_gs_viewport,
                                     glp_gl4_fs_viewport);
   if (prog == 0) {
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }

   /* 视口 i 覆盖第 i 个象限：0 左下、1 右下、2 左上、3 右上。 */
   for (i = 0; i < GLPROBE_GL4_VIEWPORTS; i++)
      g4->ViewportIndexedf((GLuint)i, (GLfloat)((i & 1) * half), (GLfloat)((i >> 1) * half),
                           (GLfloat)half, (GLfloat)half);

   gl->UseProgram(prog);
   glDrawArrays(GL_TRIANGLES, 0, 3 * GLPROBE_GL4_VIEWPORTS);

   for (i = 0; i < GLPROBE_GL4_VIEWPORTS; i++) {
      const int x = ((i & 1) ? 3 : 1) * GLPROBE_GL4_SIZE / 4;
      const int y = ((i >> 1) ? 3 : 1) * GLPROBE_GL4_SIZE / 4;

      ok = glprobe_gl4_check_pixel(name, x, y, i * 60, 0, 0) && ok;
   }

   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok, "mismatch", pass, fail);
}

/*
 * 两个达到 4.1 常量下限的大纹理：16384×4 的二维与 2048×2×2 的三维，最后一列与最后
 * 一层填蓝，用 texelFetch 各取一次。建不成就说明驱动没放开这两个上限，失败时打印
 * 查询到的上限与 GL 错误码。
 */
static const char glp_gl4_fs_tex_limits[] =
   "#version 410 core\n"
   "uniform sampler2D uTex2D;\n"
   "uniform sampler3D uTex3D;\n"
   "uniform int uWhich;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   if (uWhich == 0)\n"
   "      oColor = texelFetch(uTex2D, ivec2(16383, 3), 0);\n"
   "   else\n"
   "      oColor = texelFetch(uTex3D, ivec3(2047, 1, 1), 0);\n"
   "}\n";

static void
gl4_tex_limits(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl41_tex_limits";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   const GLint which[2] = {0, 1};
   unsigned char column[4 * 4];
   unsigned char layer[2048 * 2 * 4];
   GLuint fbo, tex = 0, tex2d = 0, tex3d = 0, prog = 0;
   GLint max2d = 0, max3d = 0, loc;
   GLenum err = GL_NO_ERROR;
   int ok = 1;
   int i;

   GLPROBE_GL4_NEED(g4->ActiveTexture);
   GLPROBE_GL4_NEED(g4->TexImage3D);
   GLPROBE_GL4_NEED(g4->TexSubImage3D);
   GLPROBE_GL4_NEED(g4->Uniform1i);
   GLPROBE_GL4_NEED(g4->Uniform1iv);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max2d);
   glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE, &max3d);
   printf("GLP-GL4 name=%s max_texture_size=%d need=16384 max_3d_texture_size=%d need=2048\n", name,
          (int)max2d, (int)max3d);

   for (i = 0; i < 4; i++) {
      column[i * 4 + 0] = 0;
      column[i * 4 + 1] = 0;
      column[i * 4 + 2] = 255;
      column[i * 4 + 3] = 255;
   }
   for (i = 0; i < 2048 * 2; i++) {
      layer[i * 4 + 0] = 0;
      layer[i * 4 + 1] = 0;
      layer[i * 4 + 2] = 255;
      layer[i * 4 + 3] = 255;
   }

   glGenTextures(1, &tex2d);
   glBindTexture(GL_TEXTURE_2D, tex2d);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 16384, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   glTexSubImage2D(GL_TEXTURE_2D, 0, 16383, 0, 1, 4, GL_RGBA, GL_UNSIGNED_BYTE, column);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s 2d_texture_failed: size=16384x4 format=GL_RGBA8 "
             "max_texture_size=%d gl_error=0x%04x\n",
             name, (int)max2d, (unsigned)err);
      ok = 0;
   }

   glGenTextures(1, &tex3d);
   glBindTexture(GL_TEXTURE_3D, tex3d);
   g4->TexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, 2048, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
   glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   g4->TexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 1, 2048, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE, layer);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s 3d_texture_failed: size=2048x2x2 format=GL_RGBA8 "
             "max_3d_texture_size=%d gl_error=0x%04x\n",
             name, (int)max3d, (unsigned)err);
      ok = 0;
   }

   prog = glprobe_make_program(gl, glp_gl4_vs_full, NULL, NULL, glp_gl4_fs_tex_limits);
   if (prog == 0) {
      glDeleteTextures(1, &tex2d);
      glDeleteTextures(1, &tex3d);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   loc = gl->GetUniformLocation(prog, "uTex2D");
   g4->Uniform1i(loc, 0);
   loc = gl->GetUniformLocation(prog, "uTex3D");
   g4->Uniform1i(loc, 1);
   loc = gl->GetUniformLocation(prog, "uWhich");

   g4->Uniform1iv(loc, 1, &which[0]);
   g4->ActiveTexture(GL_TEXTURE0);
   glBindTexture(GL_TEXTURE_2D, tex2d);
   g4->ActiveTexture(GL_TEXTURE1);
   glBindTexture(GL_TEXTURE_3D, tex3d);
   glClear(GL_COLOR_BUFFER_BIT);
   glDrawArrays(GL_TRIANGLES, 0, 3);
   ok = glprobe_gl4_check_pixel(name, 32, 32, 0, 0, 255) && ok;

   g4->Uniform1iv(loc, 1, &which[1]);
   glClear(GL_COLOR_BUFFER_BIT);
   glDrawArrays(GL_TRIANGLES, 0, 3);
   ok = glprobe_gl4_check_pixel(name, 32, 32, 0, 0, 255) && ok;

   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s draw_failed: gl_error=0x%04x\n", name, (unsigned)err);
      ok = 0;
   }

   glDeleteTextures(1, &tex2d);
   glDeleteTextures(1, &tex3d);
   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok, "mismatch", pass, fail);
}

/* ---- 4.2 --------------------------------------------------------------------------- */

/* 片元着色器对每个像素写一次图像（uvec4 的坐标编码），同时把原子计数器加一。 */
static const char glp_gl4_fs_image[] =
   "#version 420 core\n"
   "layout(rgba32ui) writeonly uniform uimage2D uImage;\n"
   "layout(binding = 0, offset = 0) uniform atomic_uint uCount;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   ivec2 p = ivec2(gl_FragCoord.xy);\n"
   "   imageStore(uImage, p, uvec4(uint(p.x), uint(p.y), 0u, 1u));\n"
   "   atomicCounterIncrement(uCount);\n"
   "   oColor = vec4(0.0, 0.0, 0.0, 1.0);\n"
   "}\n";

static void
gl4_image_store(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl42_image_store";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   const GLuint zero = 0;
   GLuint pixels[GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4];
   GLuint fbo, tex = 0, img = 0, buf = 0, prog = 0, count = 0;
   GLint loc;
   GLenum err;
   int bad = 0;
   int x, y;

   GLPROBE_GL4_NEED(g4->BindImageTexture);
   GLPROBE_GL4_NEED(g4->BindBufferBase);
   GLPROBE_GL4_NEED(g4->GetBufferSubData);
   GLPROBE_GL4_NEED(g4->MemoryBarrier);
   GLPROBE_GL4_NEED(g4->Uniform1i);
   GLPROBE_GL4_NEED(g4->TexStorage2D);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   /* 图像的存储必须是不可变的（glTexStorage2D）。电脑上的 NVIDIA 驱动对 glTexImage2D 建的
    * 纹理绑 image unit 不报错，但 imageStore 不落地，读回是未初始化的内容。 */
   glGenTextures(1, &img);
   glBindTexture(GL_TEXTURE_2D, img);
   g4->TexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32UI, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE);
   g4->BindImageTexture(0, img, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32UI);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s bind_image_failed: unit=0 level=0 format=GL_RGBA32UI "
             "access=GL_WRITE_ONLY gl_error=0x%04x\n",
             name, (unsigned)err);
   }

   gl->GenBuffers(1, &buf);
   gl->BindBuffer(GL_ATOMIC_COUNTER_BUFFER, buf);
   gl->BufferData(GL_ATOMIC_COUNTER_BUFFER, 4, &zero, GL_DYNAMIC_COPY);
   g4->BindBufferBase(GL_ATOMIC_COUNTER_BUFFER, 0, buf);

   prog = glprobe_make_program(gl, glp_gl4_vs_full, NULL, NULL, glp_gl4_fs_image);
   if (prog == 0) {
      gl->DeleteBuffers(1, &buf);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glDeleteTextures(1, &img);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   loc = gl->GetUniformLocation(prog, "uImage");
   g4->Uniform1i(loc, 0);
   glDrawArrays(GL_TRIANGLES, 0, 3);
   err = glGetError();
   if (err != GL_NO_ERROR)
      printf("GLP-GL4 name=%s draw_failed: gl_error=0x%04x\n", name, (unsigned)err);
   g4->MemoryBarrier(GL_ALL_BARRIER_BITS);
   err = glGetError();
   if (err != GL_NO_ERROR)
      printf("GLP-GL4 name=%s barrier_failed: gl_error=0x%04x\n", name, (unsigned)err);

   gl->BindBuffer(GL_ATOMIC_COUNTER_BUFFER, buf);
   g4->GetBufferSubData(GL_ATOMIC_COUNTER_BUFFER, 0, 4, &count);

   /* 读回：把图像当整数纹理取出，逐像素与坐标编码 (x, y, 0, 1) 比。 */
   glBindTexture(GL_TEXTURE_2D, img);
   glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA_INTEGER, GL_UNSIGNED_INT, pixels);
   err = glGetError();
   if (err != GL_NO_ERROR)
      printf("GLP-GL4 name=%s readback_failed: format=GL_RGBA_INTEGER gl_error=0x%04x\n", name,
             (unsigned)err);

   for (y = 0; y < GLPROBE_GL4_SIZE; y++) {
      for (x = 0; x < GLPROBE_GL4_SIZE; x++) {
         const GLuint *p = &pixels[(y * GLPROBE_GL4_SIZE + x) * 4];

         if (p[0] == (GLuint)x && p[1] == (GLuint)y && p[2] == 0u && p[3] == 1u)
            continue;
         if (bad == 0)
            printf("GLP-GL4 name=%s first_image_mismatch pixel=(%d,%d) value=%u,%u,%u,%u "
                   "expect=%d,%d,0,1\n",
                   name, x, y, (unsigned)p[0], (unsigned)p[1], (unsigned)p[2], (unsigned)p[3],
                   x, y);
         bad++;
      }
   }
   printf("GLP-GL4 name=%s counter=%u expect=%d image_mismatch=%d\n", name, (unsigned)count,
          GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE, bad);

   gl->DeleteBuffers(1, &buf);
   glDeleteTextures(1, &img);
   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, bad == 0 && count == (GLuint)(GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE),
                    "mismatch", pass, fail);
}

/*
 * 一块 4×4 的 BPTC 数据块（GL_COMPRESSED_RGBA_BPTC_UNORM，BC7 模式 6）上传后采样。
 * 数据块与期望颜色在 glprobe_core.h，出处写在那里。
 */
static const char glp_gl4_fs_bptc[] =
   "#version 400 core\n"
   "uniform sampler2D uTex;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = texture(uTex, gl_FragCoord.xy / 64.0);\n"
   "}\n";

static void
gl4_bptc(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl42_bptc";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   unsigned char px[4] = {0, 0, 0, 0};
   GLuint fbo, tex = 0, bptc = 0, prog = 0;
   GLint loc;
   GLenum err;
   int ok;

   GLPROBE_GL4_NEED(g4->ActiveTexture);
   GLPROBE_GL4_NEED(g4->CompressedTexImage2D);
   GLPROBE_GL4_NEED(g4->Uniform1i);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   glGenTextures(1, &bptc);
   glBindTexture(GL_TEXTURE_2D, bptc);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   g4->CompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_BPTC_UNORM, 4, 4, 0,
                           GLPROBE_BPTC_BLOCK_BYTES, glp_bptc_block);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s upload_failed: target=GL_TEXTURE_2D size=4x4 "
             "format=GL_COMPRESSED_RGBA_BPTC_UNORM bytes=%d gl_error=0x%04x\n",
             name, GLPROBE_BPTC_BLOCK_BYTES, (unsigned)err);
      glDeleteTextures(1, &bptc);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "upload_failed", pass, fail);
      return;
   }
   /* 驱动自己的解码：把压缩纹理读回成 RGBA8，打印第一个纹素，与采样的结果对照。 */
   {
      unsigned char decoded[4 * 4 * 4];

      glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, decoded);
      printf("GLP-GL4 name=%s decoded_texel0=%u,%u,%u,%u\n", name, (unsigned)decoded[0],
             (unsigned)decoded[1], (unsigned)decoded[2], (unsigned)decoded[3]);
   }

   prog = glprobe_make_program(gl, glp_gl4_vs_full, NULL, NULL, glp_gl4_fs_bptc);
   if (prog == 0) {
      glDeleteTextures(1, &bptc);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   loc = gl->GetUniformLocation(prog, "uTex");
   g4->Uniform1i(loc, 0);
   g4->ActiveTexture(GL_TEXTURE0);
   glBindTexture(GL_TEXTURE_2D, bptc);

   glDrawArrays(GL_TRIANGLES, 0, 3);
   glprobe_read_pixel(GLPROBE_GL4_SIZE / 2, GLPROBE_GL4_SIZE / 2, px);
   printf("GLP-GL4 name=%s pixel=(%d,%d) rgba=%u,%u,%u,%u expect=%d,%d,%d,%d tol=%d\n", name,
          GLPROBE_GL4_SIZE / 2, GLPROBE_GL4_SIZE / 2, (unsigned)px[0], (unsigned)px[1],
          (unsigned)px[2], (unsigned)px[3], GLPROBE_BPTC_R, GLPROBE_BPTC_G, GLPROBE_BPTC_B,
          GLPROBE_BPTC_A, GLPROBE_GL4_TOL);
   ok = glprobe_color_near(px, GLPROBE_BPTC_R, GLPROBE_BPTC_G, GLPROBE_BPTC_B, GLPROBE_GL4_TOL) &&
        glprobe_channel_near(px[3], GLPROBE_BPTC_A, GLPROBE_GL4_TOL);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s draw_failed: gl_error=0x%04x\n", name, (unsigned)err);
      ok = 0;
   }

   glDeleteTextures(1, &bptc);
   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok, "mismatch", pass, fail);
}

/* ---- 4.3 --------------------------------------------------------------------------- */

/* 编译并链接一个计算着色器程序。失败时打印日志并返回 0。 */
static GLuint
glprobe_gl4_make_compute_program(glprobe_gl *gl, const char *source)
{
   GLuint shader = glprobe_make_shader(gl, GL_COMPUTE_SHADER, source);
   GLuint prog;
   GLint ok = 0;

   if (shader == 0)
      return 0;
   prog = gl->CreateProgram();
   gl->AttachShader(prog, shader);
   gl->LinkProgram(prog);
   gl->GetProgramiv(prog, GL_LINK_STATUS, &ok);
   gl->DeleteShader(shader);
   if (!ok) {
      glprobe_print_log(gl, 0, prog);
      gl->DeleteProgram(prog);
      return 0;
   }
   return prog;
}

static const char glp_gl4_cs_atomic[] =
   "#version 430 core\n"
   "layout(local_size_x = 64) in;\n"
   "layout(std430, binding = 0) buffer OutData { uint sum; };\n"
   "void main()\n"
   "{\n"
   "   atomicAdd(sum, gl_GlobalInvocationID.x);\n"
   "}\n";

static void
gl4_compute_ssbo(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl43_compute_ssbo";
   const GLuint zero = 0;
   const long long expect = 32640; /* 0 + 1 + … + 255 */
   GLuint buf = 0, prog, sum = 0;
   GLenum err;

   (void)vao;
   GLPROBE_GL4_NEED(g4->DispatchCompute);
   GLPROBE_GL4_NEED(g4->BindBufferBase);
   GLPROBE_GL4_NEED(g4->GetBufferSubData);
   GLPROBE_GL4_NEED(g4->MemoryBarrier);

   glprobe_gl4_clear_errors();

   gl->GenBuffers(1, &buf);
   gl->BindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
   gl->BufferData(GL_SHADER_STORAGE_BUFFER, 4, &zero, GL_DYNAMIC_COPY);
   g4->BindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);

   prog = glprobe_gl4_make_compute_program(gl, glp_gl4_cs_atomic);
   if (prog == 0) {
      gl->DeleteBuffers(1, &buf);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   g4->DispatchCompute(4, 1, 1);
   g4->MemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
   gl->BindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
   g4->GetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, 4, &sum);
   err = glGetError();

   printf("GLP-GL4 name=%s sum=%u expect=%lld gl_error=0x%04x\n", name, (unsigned)sum, expect,
          (unsigned)err);

   gl->DeleteBuffers(1, &buf);
   gl->DeleteProgram(prog);
   glprobe_gl4_test(name, (long long)sum == expect && err == GL_NO_ERROR, "mismatch", pass, fail);
}

/* 采样 uvec4 的图像视图：texelFetch 取整数再除以 255 写到 RGBA8 目标。 */
static const char glp_gl4_fs_texture_view[] =
   "#version 430 core\n"
   "uniform usampler2D uTex;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = vec4(texelFetch(uTex, ivec2(gl_FragCoord.xy), 0)) / 255.0;\n"
   "}\n";

/* 整数读回（RGBA_INTEGER、UNSIGNED_INT）与原数据逐像素比，打印第一处不符，返回不符的
 * 像素数。what 是读数行的名字。 */
static int
glp_gl4_count_raw_mismatch(const char *name, const char *what, const GLuint *raw,
                           const unsigned char *want_all)
{
   int bad = 0;
   int x, y;

   for (y = 0; y < GLPROBE_GL4_SIZE; y++) {
      for (x = 0; x < GLPROBE_GL4_SIZE; x++) {
         const GLuint *p = &raw[(y * GLPROBE_GL4_SIZE + x) * 4];
         const unsigned char *want = &want_all[(y * GLPROBE_GL4_SIZE + x) * 4];

         if (p[0] == want[0] && p[1] == want[1] && p[2] == want[2] && p[3] == want[3])
            continue;
         if (bad == 0)
            printf("GLP-GL4 name=%s first_%s pixel=(%d,%d) value=%u,%u,%u,%u "
                   "expect=%u,%u,%u,%u\n",
                   name, what, x, y, (unsigned)p[0], (unsigned)p[1], (unsigned)p[2],
                   (unsigned)p[3], (unsigned)want[0], (unsigned)want[1], (unsigned)want[2],
                   (unsigned)want[3]);
         bad++;
      }
   }
   printf("GLP-GL4 name=%s %s=%d of %d\n", name, what, bad, GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE);
   return bad;
}

/* 按原格式（RGBA、UNSIGNED_BYTE）读回 tex 并与原数据逐字节比，打印第一处不符，返回不符的
 * 字节数。 */
static int
glp_gl4_count_base_mismatch(const char *name, const char *what, GLuint tex,
                            const unsigned char *data)
{
   unsigned char back[GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4];
   const int bytes = GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4;
   int bad = 0;
   int i;

   memset(back, 0, sizeof(back));
   glBindTexture(GL_TEXTURE_2D, tex);
   glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, back);
   for (i = 0; i < bytes; i++) {
      if (back[i] == data[i])
         continue;
      if (bad == 0)
         printf("GLP-GL4 name=%s first_%s pixel=(%d,%d) channel=%d have=%u expect=%u\n", name,
                what, (i / 4) % GLPROBE_GL4_SIZE, (i / 4) / GLPROBE_GL4_SIZE, i % 4,
                (unsigned)back[i], (unsigned)data[i]);
      bad++;
   }
   printf("GLP-GL4 name=%s %s bytes=%d of %d\n", name, what, bad, bytes);
   return bad;
}

/* 建 GL_RGBA8 的不可变纹理、写入 data，再建它的 GL_RGBA8UI 视图，视图设 NEAREST。
 * 成功回 1，*base 与 *view 是两个纹理名。 */
static int
glp_gl4_make_rgba8_with_uint_view(const char *name, glprobe_gl4_gl *g4, const unsigned char *data,
                                  GLuint *base, GLuint *view)
{
   GLenum err;

   glGenTextures(1, base);
   glBindTexture(GL_TEXTURE_2D, *base);
   /* 纹理视图要求原纹理是不可变存储（glTexStorage2D 一类建的）：glTexImage2D 建的纹理调
    * glTextureView 会报 GL_INVALID_OPERATION。 */
   g4->TexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE);
   glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE, GL_RGBA,
                   GL_UNSIGNED_BYTE, data);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

   glGenTextures(1, view);
   g4->TextureView(*view, GL_TEXTURE_2D, *base, GL_RGBA8UI, 0, 1, 0, 1);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s view_failed: orig=GL_RGBA8 view=GL_RGBA8UI gl_error=0x%04x\n", name,
             (unsigned)err);
      return 0;
   }
   /* 视图是新的纹理对象，过滤参数取缺省值（缩小 NEAREST_MIPMAP_LINEAR、放大 LINEAR），
    * 不继承原纹理（OpenGL 4.6 第 8.18 节只列出视图更新的几项参数）。整数格式的纹理
    * 在过滤方式不是 NEAREST 时不完整（第 8.17 节），对不完整纹理的 texelFetch 结果
    * 未定义（第 11.1.3.2 节），所以视图本身要设成 NEAREST。 */
   glBindTexture(GL_TEXTURE_2D, *view);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   return 1;
}

static void
gl4_texture_view(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl43_texture_view";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   unsigned char data[GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4];
   GLuint raw[GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4];
   GLuint fbo, tex = 0, base = 0, view = 0, prog = 0;
   GLuint first_base = 0, first_view = 0;
   GLint loc;
   int ok = 1;
   int x, y;

   GLPROBE_GL4_NEED(g4->ActiveTexture);
   GLPROBE_GL4_NEED(g4->TextureView);
   GLPROBE_GL4_NEED(g4->TexStorage2D);
   GLPROBE_GL4_NEED(g4->Uniform1i);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   /* 每个通道都取 4 的倍数：这些值换成浮点再换回 8 位不会落到别的值上。 */
   for (y = 0; y < GLPROBE_GL4_SIZE; y++) {
      for (x = 0; x < GLPROBE_GL4_SIZE; x++) {
         unsigned char *p = &data[(y * GLPROBE_GL4_SIZE + x) * 4];

         p[0] = (unsigned char)(x * 4);
         p[1] = (unsigned char)(y * 4);
         p[2] = 128;
         p[3] = 255;
      }
   }

   /* 零、建好视图后不经采样、先整数读回视图，再按原格式读回原纹理。OpenGL 4.6 第
    * 8.11.4 节的读回与纹理完整性、采样状态无关，先读后采样必须得到同样的数据。
    * 这个次序下 zink 在读回的 blit 里第一次见到整数格式，就地把原纹理换成可变格式的
    * 图像并拷贝内容；采样在前时换图发生在绑定采样视图时。两种次序各测一次。 */
   if (glp_gl4_make_rgba8_with_uint_view(name, g4, data, &first_base, &first_view)) {
      memset(raw, 0, sizeof(raw));
      glBindTexture(GL_TEXTURE_2D, first_view);
      glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA_INTEGER, GL_UNSIGNED_INT, raw);
      ok = glp_gl4_count_raw_mismatch(name, "raw_first_mismatch", raw, data) == 0 && ok;
      ok = glp_gl4_count_base_mismatch(name, "raw_first_base_mismatch", first_base, data) == 0 &&
           ok;
   } else {
      ok = 0;
   }
   glDeleteTextures(1, &first_base);
   glDeleteTextures(1, &first_view);

   if (!glp_gl4_make_rgba8_with_uint_view(name, g4, data, &base, &view))
      ok = 0;

   prog = glprobe_make_program(gl, glp_gl4_vs_full, NULL, NULL, glp_gl4_fs_texture_view);
   if (prog == 0) {
      glDeleteTextures(1, &base);
      glDeleteTextures(1, &view);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   loc = gl->GetUniformLocation(prog, "uTex");
   g4->Uniform1i(loc, 0);
   g4->ActiveTexture(GL_TEXTURE0);
   glBindTexture(GL_TEXTURE_2D, view);
   glDrawArrays(GL_TRIANGLES, 0, 3);

   /* 一、通过视图采样：整幅逐字节比原数据。 */
   ok = glprobe_gl4_compare_image(name, data, 0) == 0 && ok;

   /* 二、整数读回视图本身：不带浮点转换，逐字节相同。 */
   glBindTexture(GL_TEXTURE_2D, view);
   memset(raw, 0, sizeof(raw));
   glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA_INTEGER, GL_UNSIGNED_INT, raw);
   ok = glp_gl4_count_raw_mismatch(name, "raw_mismatch", raw, data) == 0 && ok;

   /* 三、按原格式读回原纹理：两者共用同一份数据（第 8.18 节），用过视图之后原纹理
    * 仍须与原数据逐字节相同。这一项与第二项一起区分"数据丢了"与"整数视图读错了"。 */
   ok = glp_gl4_count_base_mismatch(name, "base_mismatch", base, data) == 0 && ok;

   glDeleteTextures(1, &base);
   glDeleteTextures(1, &view);
   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok, "mismatch", pass, fail);
}

/* ---- 4.4 --------------------------------------------------------------------------- */

static const char glp_gl4_vs_tri[] =
   "#version 400 core\n"
   "layout(location = 0) in vec2 aPos;\n"
   "void main()\n"
   "{\n"
   "   gl_Position = vec4(aPos, 0.0, 1.0);\n"
   "}\n";

static const char glp_gl4_fs_solid[] =
   "#version 400 core\n"
   "uniform vec4 uColor;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = uColor;\n"
   "}\n";

/* 持久映射的顶点缓冲：glBufferStorage 建存储，映射后写三角形顶点，再画一次。 */
static void
gl4_buffer_storage(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl44_buffer_storage";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   const GLfloat verts[6] = {-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f};
   const GLfloat color[4] = {0.0f, 200.0f / 255.0f, 100.0f / 255.0f, 1.0f};
   GLuint fbo, tex = 0, buf = 0, local_vao = 0, prog = 0;
   GLint loc;
   GLenum err;
   GLfloat *map;
   int ok;

   GLPROBE_GL4_NEED(g4->BufferStorage);
   GLPROBE_GL4_NEED(g4->MapBufferRange);
   GLPROBE_GL4_NEED(g4->MemoryBarrier);
   GLPROBE_GL4_NEED(g4->Uniform4fv);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   gl->GenBuffers(1, &buf);
   gl->BindBuffer(GL_ARRAY_BUFFER, buf);
   g4->BufferStorage(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(verts), NULL,
                     GL_MAP_PERSISTENT_BIT | GL_MAP_WRITE_BIT | GL_DYNAMIC_STORAGE_BIT);
   map = (GLfloat *)g4->MapBufferRange(GL_ARRAY_BUFFER, 0, (GLsizeiptr)sizeof(verts),
                                       GL_MAP_PERSISTENT_BIT | GL_MAP_WRITE_BIT);
   err = glGetError();
   if (map == NULL) {
      printf("GLP-GL4 name=%s map_failed: size=%d access=GL_MAP_PERSISTENT_BIT|GL_MAP_WRITE_BIT "
             "gl_error=0x%04x\n",
             name, (int)sizeof(verts), (unsigned)err);
      gl->DeleteBuffers(1, &buf);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "map_failed", pass, fail);
      return;
   }
   memcpy(map, verts, sizeof(verts));
   g4->MemoryBarrier(GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT);

   gl->GenVertexArrays(1, &local_vao);
   gl->BindVertexArray(local_vao);
   gl->VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * (GLsizei)sizeof(GLfloat), NULL);
   gl->EnableVertexAttribArray(0);

   prog = glprobe_make_program(gl, glp_gl4_vs_tri, NULL, NULL, glp_gl4_fs_solid);
   if (prog == 0) {
      gl->BindVertexArray(0);
      gl->DeleteVertexArrays(1, &local_vao);
      gl->DeleteBuffers(1, &buf);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   loc = gl->GetUniformLocation(prog, "uColor");
   g4->Uniform4fv(loc, 1, color);
   glDrawArrays(GL_TRIANGLES, 0, 3);

   ok = glprobe_gl4_check_pixel(name, GLPROBE_GL4_SIZE / 2, GLPROBE_GL4_SIZE / 2, 0, 200, 100);
   ok = glprobe_gl4_check_pixel(name, 2, 2, 0, 0, 0) && ok;

   gl->BindVertexArray(0);
   gl->DeleteVertexArrays(1, &local_vao);
   gl->DeleteBuffers(1, &buf);
   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok, "mismatch", pass, fail);
}

/* glClearTexImage 把整幅清成 (10,20,30,40)，逐字节读回。 */
static void
gl4_clear_texture(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl44_clear_texture";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   const unsigned char want4[4] = {10, 20, 30, 40};
   unsigned char have[GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4];
   GLuint fbo, tex = 0, target = 0;
   GLenum err;
   int bad = 0;
   int i;

   GLPROBE_GL4_NEED(g4->ClearTexImage);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   glGenTextures(1, &target);
   glBindTexture(GL_TEXTURE_2D, target);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE, 0, GL_RGBA,
                GL_UNSIGNED_BYTE, NULL);
   g4->ClearTexImage(target, 0, GL_RGBA, GL_UNSIGNED_BYTE, want4);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s clear_failed: size=%dx%d format=GL_RGBA8 value=10,20,30,40 "
             "gl_error=0x%04x\n",
             name, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE, (unsigned)err);
   }

   glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, have);
   for (i = 0; i < GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4; i++) {
      if (have[i] == want4[i % 4])
         continue;
      if (bad == 0) {
         const int pixel = i / 4;

         printf("GLP-GL4 name=%s first_mismatch pixel=(%d,%d) channel=%d have=%u expect=%u\n", name,
                pixel % GLPROBE_GL4_SIZE, pixel / GLPROBE_GL4_SIZE, i % 4, (unsigned)have[i],
                want4[i % 4]);
      }
      bad++;
   }
   printf("GLP-GL4 name=%s image_mismatch=%d of %d\n", name, bad,
          GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4);

   glDeleteTextures(1, &target);
   glprobe_gl4_close(gl, fbo, tex, 0);
   glprobe_gl4_test(name, bad == 0 && err == GL_NO_ERROR, "mismatch", pass, fail);
}

/* ---- 4.5 --------------------------------------------------------------------------- */

/* 顶点着色器写 gl_CullDistance[0]：负值时整图元被丢掉。 */
static const char glp_gl4_vs_cull[] =
   "#version 450 core\n"
   "out float gl_CullDistance[1];\n"
   "uniform vec2 uShift;\n"
   "uniform float uCull;\n"
   "void main()\n"
   "{\n"
   "   vec2 pos[3] = vec2[3](vec2(-0.5, -0.5), vec2(0.5, -0.5), vec2(-0.5, 0.5));\n"
   "   gl_Position = vec4(pos[gl_VertexID % 3] + uShift, 0.0, 1.0);\n"
   "   gl_CullDistance[0] = uCull;\n"
   "}\n";

static void
gl4_cull_distance(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl45_cull_distance";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   const GLfloat no_shift[2] = {0.0f, 0.0f};
   const GLfloat right_shift[2] = {0.5f, 0.0f};
   const GLfloat cull[2] = {1.0f, -1.0f};
   const GLfloat keep_color[4] = {0.0f, 200.0f / 255.0f, 0.0f, 1.0f};
   const GLfloat cull_color[4] = {0.0f, 0.0f, 200.0f / 255.0f, 1.0f};
   GLuint fbo, tex = 0, prog = 0;
   GLint loc_shift, loc_cull, loc_color;
   GLint max_cull = 0;
   GLenum err;
   int ok;

   GLPROBE_GL4_NEED(g4->Uniform2fv);
   GLPROBE_GL4_NEED(g4->Uniform4fv);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   glGetIntegerv(GL_MAX_CULL_DISTANCES, &max_cull);
   printf("GLP-GL4 name=%s max_cull_distances=%d used=1\n", name, (int)max_cull);

   prog = glprobe_make_program(gl, glp_gl4_vs_cull, NULL, NULL, glp_gl4_fs_solid);
   if (prog == 0) {
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
    }
   gl->UseProgram(prog);
   loc_shift = gl->GetUniformLocation(prog, "uShift");
   loc_cull = gl->GetUniformLocation(prog, "uCull");
   loc_color = gl->GetUniformLocation(prog, "uColor");

   /* 第一个三角形在左下象限，保留；第二个平移到右下象限，剔除距离为 -1。 */
   g4->Uniform2fv(loc_shift, 1, no_shift);
   gl->Uniform1fv(loc_cull, 1, &cull[0]);
   g4->Uniform4fv(loc_color, 1, keep_color);
   glDrawArrays(GL_TRIANGLES, 0, 3);

   g4->Uniform2fv(loc_shift, 1, right_shift);
   gl->Uniform1fv(loc_cull, 1, &cull[1]);
   g4->Uniform4fv(loc_color, 1, cull_color);
   glDrawArrays(GL_TRIANGLES, 0, 3);

   err = glGetError();
   if (err != GL_NO_ERROR)
      printf("GLP-GL4 name=%s draw_failed: gl_error=0x%04x\n", name, (unsigned)err);

   ok = glprobe_gl4_check_pixel(name, 16, 16, 0, 200, 0);
   ok = glprobe_gl4_check_pixel(name, 48, 16, 0, 0, 0) && ok;

   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok && err == GL_NO_ERROR, "mismatch", pass, fail);
}

/* glCreateTextures → glTextureStorage2D → glTextureSubImage2D → glBindTextureUnit，再采样。 */
static const char glp_gl4_fs_sample2d[] =
   "#version 400 core\n"
   "uniform sampler2D uTex;\n"
   "in vec2 vUV;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = texture(uTex, vUV);\n"
   "}\n";

static void
gl4_dsa(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl45_dsa";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   unsigned char data[GLPROBE_GL4_SIZE * GLPROBE_GL4_SIZE * 4];
   GLuint fbo, tex = 0, dsa_tex = 0, prog = 0;
   GLint loc;
   GLenum err;
   int ok;
   int x, y;

   GLPROBE_GL4_NEED(g4->CreateTextures);
   GLPROBE_GL4_NEED(g4->TextureStorage2D);
   GLPROBE_GL4_NEED(g4->TextureSubImage2D);
   GLPROBE_GL4_NEED(g4->BindTextureUnit);
   GLPROBE_GL4_NEED(g4->Uniform1i);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   for (y = 0; y < GLPROBE_GL4_SIZE; y++) {
      for (x = 0; x < GLPROBE_GL4_SIZE; x++) {
         unsigned char *p = &data[(y * GLPROBE_GL4_SIZE + x) * 4];

         p[0] = (unsigned char)(x * 4);
         p[1] = (unsigned char)(y * 4);
         p[2] = (unsigned char)((x ^ y) * 4);
         p[3] = 255;
      }
   }

   g4->CreateTextures(GL_TEXTURE_2D, 1, &dsa_tex);
   g4->TextureStorage2D(dsa_tex, 1, GL_RGBA8, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE);
   g4->TextureSubImage2D(dsa_tex, 0, 0, 0, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE, GL_RGBA,
                         GL_UNSIGNED_BYTE, data);
   glBindTexture(GL_TEXTURE_2D, dsa_tex);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   err = glGetError();

   prog = glprobe_make_program(gl, glp_gl4_vs_full, NULL, NULL, glp_gl4_fs_sample2d);
   if (prog == 0) {
      glDeleteTextures(1, &dsa_tex);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   loc = gl->GetUniformLocation(prog, "uTex");
   g4->Uniform1i(loc, 0);
   g4->BindTextureUnit(0, dsa_tex);
   glDrawArrays(GL_TRIANGLES, 0, 3);

   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s texture_setup_failed: size=%dx%d format=GL_RGBA8 gl_error=0x%04x\n",
             name, GLPROBE_GL4_SIZE, GLPROBE_GL4_SIZE, (unsigned)err);
   }
   ok = glprobe_gl4_compare_image(name, data, GLPROBE_GL4_TOL) == 0 && err == GL_NO_ERROR;

   glDeleteTextures(1, &dsa_tex);
   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok, "mismatch", pass, fail);
}

/* ---- 4.6 --------------------------------------------------------------------------- */

/* 每次画到 gl_DrawID 号象限，颜色由 gl_DrawID 定；第 3 条命令不该执行。 */
static const char glp_gl4_vs_indirect[] =
   "#version 460 core\n"
   "out vec3 vColor;\n"
   "void main()\n"
   "{\n"
   "   vec2 pos[3] = vec2[3](vec2(-0.5, -0.5), vec2(0.5, -0.5), vec2(-0.5, 0.5));\n"
   "   vec2 off = vec2(float(gl_DrawID & 1) * 0.5, float((gl_DrawID >> 1) & 1) * 0.5);\n"
   "   gl_Position = vec4(pos[gl_VertexID % 3] + off, 0.0, 1.0);\n"
   "   vColor = vec3(float(gl_DrawID) * 60.0 / 255.0, 128.0 / 255.0, 0.0);\n"
   "}\n";

static const char glp_gl4_fs_vcolor[] =
   "#version 460 core\n"
   "in vec3 vColor;\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = vec4(vColor, 1.0);\n"
   "}\n";

static void
gl4_indirect_count(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl46_indirect_count";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   const GLuint commands[3 * 4] = {3, 1, 0, 0, 3, 1, 0, 0, 3, 1, 0, 0};
   const GLuint draw_count = 2;
   GLuint fbo, tex = 0, cmds = 0, counts = 0, prog = 0;
   GLenum err;
   int ok;

   GLPROBE_GL4_NEED(g4->MultiDrawArraysIndirectCount);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   gl->GenBuffers(1, &cmds);
   gl->BindBuffer(GL_DRAW_INDIRECT_BUFFER, cmds);
   gl->BufferData(GL_DRAW_INDIRECT_BUFFER, (GLsizeiptr)sizeof(commands), commands, GL_STATIC_DRAW);
   gl->GenBuffers(1, &counts);
   gl->BindBuffer(GL_PARAMETER_BUFFER, counts);
   gl->BufferData(GL_PARAMETER_BUFFER, 4, &draw_count, GL_STATIC_DRAW);

   prog = glprobe_make_program(gl, glp_gl4_vs_indirect, NULL, NULL, glp_gl4_fs_vcolor);
   if (prog == 0) {
      gl->DeleteBuffers(1, &cmds);
      gl->DeleteBuffers(1, &counts);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   gl->BindBuffer(GL_DRAW_INDIRECT_BUFFER, cmds);
   g4->MultiDrawArraysIndirectCount(GL_TRIANGLES, NULL, 0, 3, 0);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s draw_failed: maxdrawcount=3 drawcount=2 stride=0 gl_error=0x%04x\n",
             name, (unsigned)err);
   }

   ok = glprobe_gl4_check_pixel(name, 16, 16, 0, 128, 0);
   ok = glprobe_gl4_check_pixel(name, 48, 16, 60, 128, 0) && ok;
   ok = glprobe_gl4_check_pixel(name, 16, 48, 0, 0, 0) && ok;
   ok = glprobe_gl4_check_pixel(name, 48, 48, 0, 0, 0) && ok;

   gl->DeleteBuffers(1, &cmds);
   gl->DeleteBuffers(1, &counts);
   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok && err == GL_NO_ERROR, "mismatch", pass, fail);
}

/*
 * 深度偏移的钳值：整幅方片的深度先按 0.5 画，打开 GL_POLYGON_OFFSET_FILL、偏移量取
 * 极大（units = 1e9，深度斜率 0，偏移量远超钳值）并钳到 0.25，写进深度的就是 0.75。
 * 之后不带偏移画下半幅（深度 0.4，通过）与上半幅（深度 0.8，不通过）：上半幅应仍是
 * 第一幅的颜色。不钳时第一幅的深度会到 1.0，上半幅就通过了。
 */
static const char glp_gl4_vs_depth[] =
   "#version 460 core\n"
   "uniform float uDepth;\n"
   "uniform vec4 uXform;\n"
   "void main()\n"
   "{\n"
   "   vec2 pos[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));\n"
   "   gl_Position = vec4(pos[gl_VertexID % 3] * uXform.xy + uXform.zw, uDepth, 1.0);\n"
   "}\n";

static void
gl4_polygon_offset_clamp(glprobe_gl *gl, glprobe_gl4_gl *g4, GLuint vao, int *pass, int *fail)
{
   const char *name = "gl46_polygon_offset_clamp";
   const GLfloat clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
   const GLfloat full[4] = {1.0f, 1.0f, 0.0f, 0.0f};
   const GLfloat lower[4] = {1.0f, 0.5f, 0.0f, -0.5f};
   const GLfloat upper[4] = {1.0f, 0.5f, 0.0f, 0.5f};
   const GLfloat color_a[4] = {200.0f / 255.0f, 0.0f, 0.0f, 1.0f};
   const GLfloat color_b[4] = {0.0f, 0.0f, 200.0f / 255.0f, 1.0f};
   const GLfloat depth_a = GLPROBE_GL4_DEPTH_A * 2.0f - 1.0f;       /* 0.5 → NDC 0 */
   const GLfloat depth_pass = GLPROBE_GL4_DEPTH_B_PASS * 2.0f - 1.0f; /* 0.4 → NDC -0.2 */
   const GLfloat depth_fail = GLPROBE_GL4_DEPTH_B_FAIL * 2.0f - 1.0f; /* 0.8 → NDC 0.6 */
   GLuint fbo, tex = 0, rb = 0, prog = 0;
   GLint loc_depth, loc_xform, loc_color;
   GLenum status;
   GLenum err = GL_NO_ERROR;
   int ok;

   GLPROBE_GL4_NEED(g4->GenRenderbuffers);
   GLPROBE_GL4_NEED(g4->BindRenderbuffer);
   GLPROBE_GL4_NEED(g4->RenderbufferStorage);
   GLPROBE_GL4_NEED(g4->FramebufferRenderbuffer);
   GLPROBE_GL4_NEED(g4->DeleteRenderbuffers);
   GLPROBE_GL4_NEED(g4->PolygonOffsetClamp);
   GLPROBE_GL4_NEED(g4->Uniform4fv);

   fbo = glprobe_gl4_begin(gl, vao, clear, &tex);
   if (fbo == 0) {
      glprobe_gl4_test(name, 0, "no_framebuffer", pass, fail);
      return;
   }

   g4->GenRenderbuffers(1, &rb);
   g4->BindRenderbuffer(GL_RENDERBUFFER, rb);
   g4->RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, GLPROBE_GL4_SIZE,
                           GLPROBE_GL4_SIZE);
   g4->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb);
   status = gl->CheckFramebufferStatus(GL_FRAMEBUFFER);
   if (status != GL_FRAMEBUFFER_COMPLETE) {
      printf("GLP-GL4 name=%s depth_fbo_incomplete: format=GL_DEPTH_COMPONENT24 status=0x%04x\n",
             name, (unsigned)status);
      gl->BindFramebuffer(GL_FRAMEBUFFER, 0);
      g4->DeleteRenderbuffers(1, &rb);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "no_depth_framebuffer", pass, fail);
      return;
   }

   prog = glprobe_make_program(gl, glp_gl4_vs_depth, NULL, NULL, glp_gl4_fs_solid);
   if (prog == 0) {
      gl->BindFramebuffer(GL_FRAMEBUFFER, 0);
      g4->DeleteRenderbuffers(1, &rb);
      glprobe_gl4_close(gl, fbo, tex, 0);
      glprobe_gl4_test(name, 0, "program", pass, fail);
      return;
   }
   gl->UseProgram(prog);
   loc_depth = gl->GetUniformLocation(prog, "uDepth");
   loc_xform = gl->GetUniformLocation(prog, "uXform");
   loc_color = gl->GetUniformLocation(prog, "uColor");

   glEnable(GL_DEPTH_TEST);
   glDepthFunc(GL_LESS);
   glClearDepth(1.0);
   glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

   /* 第一幅：整幅，深度 0.5，偏移钳到 +0.25。 */
   glEnable(GL_POLYGON_OFFSET_FILL);
   g4->PolygonOffsetClamp(0.0f, 1.0e9f, GLPROBE_GL4_CLAMP);
   err = glGetError();
   if (err != GL_NO_ERROR) {
      printf("GLP-GL4 name=%s polygon_offset_clamp_failed: factor=0 units=1e9 clamp=%.2f "
             "gl_error=0x%04x\n",
             name, (double)GLPROBE_GL4_CLAMP, (unsigned)err);
   }
   gl->Uniform1fv(loc_depth, 1, &depth_a);
   g4->Uniform4fv(loc_xform, 1, full);
   g4->Uniform4fv(loc_color, 1, color_a);
   glDrawArrays(GL_TRIANGLES, 0, 3);
   glDisable(GL_POLYGON_OFFSET_FILL);

   /* 第二幅：下半幅，深度 0.4，应通过。 */
   gl->Uniform1fv(loc_depth, 1, &depth_pass);
   g4->Uniform4fv(loc_xform, 1, lower);
   g4->Uniform4fv(loc_color, 1, color_b);
   glDrawArrays(GL_TRIANGLES, 0, 3);

   /* 第三幅：上半幅，深度 0.8，应不通过。 */
   gl->Uniform1fv(loc_depth, 1, &depth_fail);
   g4->Uniform4fv(loc_xform, 1, upper);
   g4->Uniform4fv(loc_color, 1, color_b);
   glDrawArrays(GL_TRIANGLES, 0, 3);

   printf("GLP-GL4 name=%s depths a=%.2f+clamp=%.2f b_pass=%.2f b_fail=%.2f\n", name,
          (double)GLPROBE_GL4_DEPTH_A, (double)(GLPROBE_GL4_DEPTH_A + GLPROBE_GL4_CLAMP),
          (double)GLPROBE_GL4_DEPTH_B_PASS, (double)GLPROBE_GL4_DEPTH_B_FAIL);

   ok = glprobe_gl4_check_pixel(name, 32, 16, 0, 0, 200);
   ok = glprobe_gl4_check_pixel(name, 32, 48, 200, 0, 0) && ok;

   glDisable(GL_DEPTH_TEST);
   gl->BindFramebuffer(GL_FRAMEBUFFER, 0);
   g4->DeleteRenderbuffers(1, &rb);
   glprobe_gl4_close(gl, fbo, tex, prog);
   glprobe_gl4_test(name, ok && err == GL_NO_ERROR, "mismatch", pass, fail);
}

/* ---- 子测试表与入口 ----------------------------------------------------------------- */

typedef void (*glprobe_gl4_fn)(glprobe_gl *, glprobe_gl4_gl *, GLuint, int *, int *);

typedef struct {
   const char *name;
   int level;
   glprobe_gl4_fn run;
} glprobe_gl4_case;

#define GLPROBE_GL4_CASE_COUNT 14

static const glprobe_gl4_case glp_gl4_cases[GLPROBE_GL4_CASE_COUNT] = {
   {"gl40_cube_array", 40, gl4_cube_array},
   {"gl40_sample_shading", 40, gl4_sample_shading},
   {"gl41_viewport_array", 41, gl4_viewport_array},
   {"gl41_tex_limits", 41, gl4_tex_limits},
   {"gl42_image_store", 42, gl4_image_store},
   {"gl42_bptc", 42, gl4_bptc},
   {"gl43_compute_ssbo", 43, gl4_compute_ssbo},
   {"gl43_texture_view", 43, gl4_texture_view},
   {"gl44_buffer_storage", 44, gl4_buffer_storage},
   {"gl44_clear_texture", 44, gl4_clear_texture},
   {"gl45_cull_distance", 45, gl4_cull_distance},
   {"gl45_dsa", 45, gl4_dsa},
   {"gl46_indirect_count", 46, gl4_indirect_count},
   {"gl46_polygon_offset_clamp", 46, gl4_polygon_offset_clamp},
};

/*
 * -gl4 的入口：建核心配置上下文，按 GL_VERSION 逐项跑或跳过。
 * 跳过的子测试只打一行 SKIP，不计 pass 与 fail。
 */
static void
glprobe_run_gl4(HDC hdc, PFNWGLCREATECONTEXTATTRIBSARBPROC create, int *pass, int *fail)
{
   const char *version_s;
   glprobe_gl4_gl g4;
   glprobe_gl gl;
   HGLRC ctx;
   GLuint vao = 0;
   int major = 0, minor = 0;
   int version = 0;
   char reason[16];
   int i;

   if (create == NULL) {
      printf("GLP-GL4 reason=no_context detail=wglCreateContextAttribsARB_absent\n");
      for (i = 0; i < GLPROBE_GL4_CASE_COUNT; i++)
         printf("TEST %s SKIP reason=no_context\n", glp_gl4_cases[i].name);
      return;
   }

   ctx = glprobe_make_context(hdc, create, &major, &minor);
   if (ctx == NULL) {
      printf("GLP-GL4 reason=no_context detail=no_context_4_6_to_3_2\n");
      for (i = 0; i < GLPROBE_GL4_CASE_COUNT; i++)
         printf("TEST %s SKIP reason=no_context\n", glp_gl4_cases[i].name);
      return;
   }

   version_s = (const char *)glGetString(GL_VERSION);
   if (version_s != NULL && glprobe_parse_version(version_s, &major, &minor))
      version = major * 10 + minor;
   printf("GLP-GL4 version=\"%s\" cases=%d\n", version_s != NULL ? version_s : "(null)",
          GLPROBE_GL4_CASE_COUNT);

   if (version == 0) {
      printf("GLP-GL4 reason=gl_version_unparsable version=\"%s\"\n",
             version_s != NULL ? version_s : "(null)");
      for (i = 0; i < GLPROBE_GL4_CASE_COUNT; i++)
         printf("TEST %s SKIP reason=gl_version_unparsable\n", glp_gl4_cases[i].name);
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(ctx);
      return;
   }

   if (glprobe_gl_load(&gl, 0, 0) != 0) {
      printf("GLP-GL4 reason=no_entry_points\n");
      for (i = 0; i < GLPROBE_GL4_CASE_COUNT; i++) {
         if (version >= glp_gl4_cases[i].level) {
            (*fail)++;
            printf("TEST %s FAIL reason=missing_entry_point\n", glp_gl4_cases[i].name);
         } else {
            printf("TEST %s SKIP reason=%s\n", glp_gl4_cases[i].name,
                   glprobe_gl4_skip_reason(glp_gl4_cases[i].level, reason, sizeof(reason)));
         }
      }
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(ctx);
      return;
   }

   glprobe_gl4_load(&g4, version);
   gl.GenVertexArrays(1, &vao);
   gl.BindVertexArray(vao);

   for (i = 0; i < GLPROBE_GL4_CASE_COUNT; i++) {
      if (version < glp_gl4_cases[i].level) {
         printf("TEST %s SKIP reason=%s\n", glp_gl4_cases[i].name,
                glprobe_gl4_skip_reason(glp_gl4_cases[i].level, reason, sizeof(reason)));
         continue;
      }
      glp_gl4_cases[i].run(&gl, &g4, vao, pass, fail);
   }

   gl.BindVertexArray(0);
   gl.DeleteVertexArrays(1, &vao);
   wglMakeCurrent(NULL, NULL);
   wglDeleteContext(ctx);
}

#endif /* GLPROBE_GL4_H */
