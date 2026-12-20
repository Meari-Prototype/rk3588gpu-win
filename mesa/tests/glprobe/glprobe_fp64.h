/*
 * gpu-win/mesa/tests/glprobe/glprobe_fp64.h：glprobe -fp64 的双精度测试。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：GL-ZINK-GL4
 *
 * 两件事：
 *   1. fp64_compute（4.3 与 GL_ARB_compute_shader）：计算着色器读一个着色器存储缓冲里
 *      的 6 组 (a, b, c)，逐组写 a+b、a-b、a*b、a/b、sqrt(|a|)、fma(a,b,c)、floor(a)、
 *      fract(a) 与 floatBitsToUint(float(a))，另写 a0 + d（d 是双精度的统一变量 1e-10）
 *      与三个整数转双精度。CPU 侧按 uint64 位型比较。每组单独派发一次并打印耗时。
 *   2. fp64_vs_attrib（4.1 与 GL_ARB_vertex_attrib_64bit）：用 glVertexAttribLPointer 交
 *      一个 dvec2 位置，顶点着色器在双精度下减去只在双精度下可分辨的偏移 1e-12，再转
 *      单精度；1 像素的点精灵应落在 (40,24)，对角的 (24,40) 必须是黑的。
 *
 * 判法见 glprobe_core.h：加、减、乘、取整、取小数与单精度转换要求逐位相同；除法、平方根
 * 与 fma 允许相对误差 2^-40；期望值是次正规数的一项接受精确值或 0。
 *
 * GL 工具（取入口、建上下文、帧缓冲对象、编译程序、读回像素）来自 glprobe_tess.h。
 * 画面只进帧缓冲对象，窗口一直隐藏，不调 ShowWindow、不调 SwapBuffers。
 *
 * 输出行：TEST <名> PASS|FAIL|SKIP，前面另有 FP64（每组耗时）、GLP-FP64（读回与不符项）
 * 与 GLP-CONTEXT 等诊断行。
 */
#ifndef GLPROBE_FP64_H
#define GLPROBE_FP64_H

#include "glprobe_tess.h"

/* 结果缓冲：每组 8 项双精度结果。 */
#define GLPROBE_FP64_RES_COUNT (GLPROBE_FP64_CASE_COUNT * GLPROBE_FP64_DOUBLE_COUNT)

/* 第三块缓冲（Extras）的 C 侧布局。std430 下 a0plus 在 0、i2d 在 8、f32bits 在 32，
 * 共 56 字节；着色器里的声明顺序与这里相同。 */
typedef struct {
   uint64_t a0plus;
   uint64_t i2d[GLPROBE_FP64_INT_COUNT];
   uint32_t f32bits[GLPROBE_FP64_CASE_COUNT];
} glprobe_fp64_extras;

/* 布局对不上时编译失败，避免读回的值错位。 */
typedef char glprobe_fp64_extras_size_check[sizeof(glprobe_fp64_extras) == 56 ? 1 : -1];

/* 统一变量 d：1e-10。与 fp64_expect.py 用的是同一个双精度值。 */
static const double glp_fp64_delta = 1e-10;

static const char glp_fp64_cs[] =
   "#version 430 core\n"
   "layout(local_size_x = 1) in;\n"
   "layout(std430, binding = 0) buffer InData { double inABC[]; };\n"
   "layout(std430, binding = 1) buffer OutData { double res[]; };\n"
   "layout(std430, binding = 2) buffer Extras {\n"
   "   double a0plus;\n"
   "   double i2d[3];\n"
   "   uint f32bits[6];\n"
   "};\n"
   "uniform int uGroup;\n"
   "uniform double uDelta;\n"
   "uniform int uInts[3];\n"
   "void main()\n"
   "{\n"
   "   int g = uGroup;\n"
   "   double a = inABC[g * 3 + 0];\n"
   "   double b = inABC[g * 3 + 1];\n"
   "   double c = inABC[g * 3 + 2];\n"
   "   res[g * 8 + 0] = a + b;\n"
   "   res[g * 8 + 1] = a - b;\n"
   "   res[g * 8 + 2] = a * b;\n"
   "   res[g * 8 + 3] = a / b;\n"
   "   res[g * 8 + 4] = sqrt(abs(a));\n"
   "   res[g * 8 + 5] = fma(a, b, c);\n"
   "   res[g * 8 + 6] = floor(a);\n"
   "   res[g * 8 + 7] = a - floor(a);\n"
   "   f32bits[g] = floatBitsToUint(float(a));\n"
   "   if (g == 0) a0plus = inABC[0] + uDelta;\n"
   "   i2d[0] = double(uInts[0]);\n"
   "   i2d[1] = double(uInts[1]);\n"
   "   i2d[2] = double(uInts[2]);\n"
   "}\n";

/* 64 位顶点属性：位置是 dvec2，减去偏移后转单精度，点的大小由程序给。 */
static const char glp_fp64_vs[] =
   "#version 410 core\n"
   "layout(location = 0) in dvec2 aPos;\n"
   "uniform dvec2 uOffset;\n"
   "void main()\n"
   "{\n"
   "   gl_Position = vec4(vec2(aPos - uOffset), 0.0, 1.0);\n"
   "   gl_PointSize = 1.0;\n"
   "}\n";

static const char glp_fp64_fs[] =
   "#version 410 core\n"
   "out vec4 oColor;\n"
   "void main()\n"
   "{\n"
   "   oColor = vec4(1.0);\n"
   "}\n";

/* 编译并链接一个计算着色器程序。失败时打印日志并返回 0。 */
static GLuint
glprobe_fp64_make_compute_program(glprobe_gl *gl, const char *source)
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

/* 一组里第 op 项的实际结果。前 8 项在双精度结果缓冲里，第 9 项是单精度的位型。 */
static uint64_t
glprobe_fp64_have(const uint64_t *res, const glprobe_fp64_extras *ex, int group, int op)
{
   if (op < GLPROBE_FP64_DOUBLE_COUNT)
      return res[group * GLPROBE_FP64_DOUBLE_COUNT + op];
   return (uint64_t)ex->f32bits[group];
}

/* 打印一行不符项。期望值与实得值都按 16 位十六进制写，最后一项只有低 32 位。 */
static void
glprobe_fp64_report(int group, const char *op, uint64_t expect, uint64_t have)
{
   printf("GLP-FP64 group=%d op=%s expected=0x%016llx got=0x%016llx\n", group, op,
          (unsigned long long)expect, (unsigned long long)have);
}

/* 计算着色器一组：派发 6 次（每组一次）、计时、读回、按位型比对。 */
static void
glprobe_fp64_compute(glprobe_gl *gl, int *pass, int *fail)
{
   uint64_t input[GLPROBE_FP64_CASE_COUNT * 3];
   uint64_t res[GLPROBE_FP64_RES_COUNT];
   glprobe_fp64_extras ex;
   int ints[GLPROBE_FP64_INT_COUNT];
   GLuint buf_in = 0, buf_res = 0, buf_ex = 0;
   GLuint prog;
   GLint loc_group, loc_delta, loc_ints;
   LARGE_INTEGER freq, t0, t1;
   int bad = 0;
   int group, op, i;

   for (group = 0; group < GLPROBE_FP64_CASE_COUNT; group++)
      for (i = 0; i < 3; i++)
         input[group * 3 + i] = glp_fp64_cases[group].abc[i];
   for (i = 0; i < GLPROBE_FP64_INT_COUNT; i++)
      ints[i] = glp_fp64_ints[i].value;
   memset(res, 0, sizeof(res));
   memset(&ex, 0, sizeof(ex));

   prog = glprobe_fp64_make_compute_program(gl, glp_fp64_cs);
   if (prog == 0) {
      printf("TEST fp64_compute FAIL reason=program\n");
      (*fail)++;
      return;
   }

   gl->GenBuffers(1, &buf_in);
   gl->BindBuffer(GL_SHADER_STORAGE_BUFFER, buf_in);
   gl->BufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)sizeof(input), input, GL_STATIC_DRAW);
   gl->BindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf_in);

   gl->GenBuffers(1, &buf_res);
   gl->BindBuffer(GL_SHADER_STORAGE_BUFFER, buf_res);
   gl->BufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)sizeof(res), NULL, GL_DYNAMIC_DRAW);
   gl->BindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, buf_res);

   gl->GenBuffers(1, &buf_ex);
   gl->BindBuffer(GL_SHADER_STORAGE_BUFFER, buf_ex);
   gl->BufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)sizeof(ex), NULL, GL_DYNAMIC_DRAW);
   gl->BindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, buf_ex);

   gl->UseProgram(prog);
   loc_group = gl->GetUniformLocation(prog, "uGroup");
   loc_delta = gl->GetUniformLocation(prog, "uDelta");
   loc_ints = gl->GetUniformLocation(prog, "uInts");
   gl->Uniform1d(loc_delta, glp_fp64_delta);
   gl->Uniform1iv(loc_ints, GLPROBE_FP64_INT_COUNT, ints);

   QueryPerformanceFrequency(&freq);
   for (group = 0; group < GLPROBE_FP64_CASE_COUNT; group++) {
      double ms;

      gl->Uniform1i(loc_group, group);
      QueryPerformanceCounter(&t0);
      gl->DispatchCompute(1, 1, 1);
      gl->MemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
      glFinish();
      QueryPerformanceCounter(&t1);
      ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
      printf("FP64 group=%d ms=%.3f\n", group, ms);
   }

   gl->BindBuffer(GL_SHADER_STORAGE_BUFFER, buf_res);
   gl->GetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, (GLsizeiptr)sizeof(res), res);
   gl->BindBuffer(GL_SHADER_STORAGE_BUFFER, buf_ex);
   gl->GetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, (GLsizeiptr)sizeof(ex), &ex);

   for (group = 0; group < GLPROBE_FP64_CASE_COUNT; group++) {
      for (op = 0; op < GLPROBE_FP64_OP_COUNT; op++) {
         const uint64_t have = glprobe_fp64_have(res, &ex, group, op);

         if (!glprobe_fp64_ok(&glp_fp64_cases[group], op, have)) {
            glprobe_fp64_report(group, glp_fp64_ops[op].name, glp_fp64_cases[group].result[op],
                                have);
            bad++;
         }
      }
   }

   /* 第 0 组的 a 加统一变量 d：单精度下与 a 相同，这一项不符说明双精度被降成了单精度。 */
   if (ex.a0plus != GLPROBE_FP64_A0_PLUS_D) {
      glprobe_fp64_report(0, "a0+uDelta", GLPROBE_FP64_A0_PLUS_D, ex.a0plus);
      bad++;
   }
   for (i = 0; i < GLPROBE_FP64_INT_COUNT; i++) {
      char name[32];

      if (ex.i2d[i] == glp_fp64_ints[i].bits)
         continue;
      snprintf(name, sizeof(name), "double(int %d)", glp_fp64_ints[i].value);
      glprobe_fp64_report(0, name, glp_fp64_ints[i].bits, ex.i2d[i]);
      bad++;
   }

   gl->DeleteBuffers(1, &buf_in);
   gl->DeleteBuffers(1, &buf_res);
   gl->DeleteBuffers(1, &buf_ex);
   gl->DeleteProgram(prog);

   if (bad == 0) {
      (*pass)++;
      printf("TEST fp64_compute PASS\n");
   } else {
      (*fail)++;
      printf("TEST fp64_compute FAIL reason=differ count=%d\n", bad);
   }
}

/* 64 位顶点属性：一个 dvec2 的位置，点精灵落在 (40,24)，对角的 (24,40) 必须是黑的。 */
static void
glprobe_fp64_attrib(glprobe_gl *gl, int *pass, int *fail)
{
   const double offset = GLPROBE_FP64_ATTRIB_OFFSET;
   double pos[2];
   GLuint fbo = 0;
   GLuint tex = 0;
   GLuint vao = 0;
   GLuint vbo = 0;
   GLuint prog;
   GLint loc;
   unsigned char px[4] = {0, 0, 0, 0};
   GLenum err;
   int ok;

   /* 位置取 (40,24) 的像素中心再加偏移：点正好落在像素边界时，由各实现的填充规则
    * 决定归属，取中心才能保证读回的就是这个像素。 */
   pos[0] = glprobe_pixel_center_ndc(GLPROBE_FP64_ATTRIB_X, GLPROBE_TESS_SIZE) + offset;
   pos[1] = glprobe_pixel_center_ndc(GLPROBE_FP64_ATTRIB_Y, GLPROBE_TESS_SIZE) + offset;

   fbo = glprobe_make_fbo(gl, GLPROBE_TESS_SIZE, &tex);
   if (fbo == 0) {
      printf("TEST fp64_vs_attrib FAIL reason=no_framebuffer\n");
      (*fail)++;
      return;
   }
   prog = glprobe_make_program(gl, glp_fp64_vs, NULL, NULL, glp_fp64_fs);
   if (prog == 0) {
      printf("TEST fp64_vs_attrib FAIL reason=program\n");
      (*fail)++;
      gl->DeleteFramebuffers(1, &fbo);
      glDeleteTextures(1, &tex);
      return;
   }

   gl->GenVertexArrays(1, &vao);
   gl->BindVertexArray(vao);
   gl->GenBuffers(1, &vbo);
   gl->BindBuffer(GL_ARRAY_BUFFER, vbo);
   gl->BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(pos), pos, GL_STATIC_DRAW);
   gl->VertexAttribLPointer(0, 2, GL_DOUBLE, (GLsizei)sizeof(pos), NULL);
   gl->EnableVertexAttribArray(0);

   gl->UseProgram(prog);
   loc = gl->GetUniformLocation(prog, "uOffset");
   gl->Uniform2d(loc, offset, offset);
   glEnable(GL_PROGRAM_POINT_SIZE);

   glViewport(0, 0, GLPROBE_TESS_SIZE, GLPROBE_TESS_SIZE);
   glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
   glClear(GL_COLOR_BUFFER_BIT);
   glDrawArrays(GL_POINTS, 0, 1);
   err = glGetError();
   if (err != GL_NO_ERROR)
      printf("GLP-FP64 name=fp64_vs_attrib draw_failed: points=1 gl_error=0x%04x\n",
             (unsigned)err);

   glprobe_read_pixel(GLPROBE_FP64_ATTRIB_X, GLPROBE_FP64_ATTRIB_Y, px);
   printf("GLP-FP64 name=fp64_vs_attrib pixel=(%d,%d) rgba=%u,%u,%u,%u expect=white\n",
          GLPROBE_FP64_ATTRIB_X, GLPROBE_FP64_ATTRIB_Y, (unsigned)px[0], (unsigned)px[1],
          (unsigned)px[2], (unsigned)px[3]);
   ok = glprobe_color_near(px, 255, 255, 255, 2);

   glprobe_read_pixel(GLPROBE_FP64_ATTRIB_MIRROR_X, GLPROBE_FP64_ATTRIB_MIRROR_Y, px);
   printf("GLP-FP64 name=fp64_vs_attrib pixel=(%d,%d) rgba=%u,%u,%u,%u expect=black\n",
          GLPROBE_FP64_ATTRIB_MIRROR_X, GLPROBE_FP64_ATTRIB_MIRROR_Y, (unsigned)px[0],
          (unsigned)px[1], (unsigned)px[2], (unsigned)px[3]);
   ok = ok && glprobe_color_near(px, 0, 0, 0, 2);

   gl->DeleteProgram(prog);
   gl->DeleteBuffers(1, &vbo);
   gl->DeleteVertexArrays(1, &vao);
   gl->DeleteFramebuffers(1, &fbo);
   glDeleteTextures(1, &tex);

   if (ok) {
      (*pass)++;
      printf("TEST fp64_vs_attrib PASS\n");
   } else {
      (*fail)++;
      printf("TEST fp64_vs_attrib FAIL reason=mismatch\n");
   }
}

/*
 * -fp64 的入口：建上下文，按版本与扩展决定两项跑还是跳过。
 * 每个子测试经 pass 与 fail 累计；跳过时不计数。
 */
static void
glprobe_run_fp64(HDC hdc, PFNWGLCREATECONTEXTATTRIBSARBPROC create, int *pass, int *fail)
{
   glprobe_gl gl;
   HGLRC ctx;
   int major = 0, minor = 0;
   int version = 0;
   int has_compute = 0;
   int has_attrib = 0;
   int have_ext = 0;

   if (create == NULL) {
      printf("GLP-FP64 reason=no_context detail=wglCreateContextAttribsARB_absent\n");
      printf("TEST fp64_compute SKIP reason=no_compute\n");
      printf("TEST fp64_vs_attrib SKIP reason=no_vertex_attrib_64bit\n");
      return;
   }

   ctx = glprobe_make_context(hdc, create, &major, &minor);
   if (ctx == NULL) {
      printf("GLP-FP64 reason=no_context detail=no_context_4_6_to_3_2\n");
      printf("TEST fp64_compute SKIP reason=no_compute\n");
      printf("TEST fp64_vs_attrib SKIP reason=no_vertex_attrib_64bit\n");
      return;
   }

   {
      const char *version_s = (const char *)glGetString(GL_VERSION);

      if (version_s != NULL && glprobe_parse_version(version_s, &major, &minor))
         version = major * 10 + minor;
   }
   have_ext = collect_extensions() >= 0;
   has_compute = version >= 43 && have_ext &&
                 glprobe_has_extension(g_ext_list, "GL_ARB_compute_shader");
   has_attrib = version >= 41 && have_ext &&
                glprobe_has_extension(g_ext_list, "GL_ARB_vertex_attrib_64bit");

   if (glprobe_gl_load(&gl, has_compute, has_attrib) != 0) {
      if (has_compute) {
         (*fail)++;
         printf("TEST fp64_compute FAIL reason=missing_entry_point\n");
      } else {
         printf("TEST fp64_compute SKIP reason=no_compute\n");
      }
      if (has_attrib) {
         (*fail)++;
         printf("TEST fp64_vs_attrib FAIL reason=missing_entry_point\n");
      } else {
         printf("TEST fp64_vs_attrib SKIP reason=no_vertex_attrib_64bit\n");
      }
      wglMakeCurrent(NULL, NULL);
      wglDeleteContext(ctx);
      return;
   }

   if (has_compute) {
      glprobe_fp64_compute(&gl, pass, fail);
   } else {
      printf("GLP-FP64 name=fp64_compute reason=no_compute version=%d detail=needs_4_3_and_"
             "GL_ARB_compute_shader\n",
             version);
      printf("TEST fp64_compute SKIP reason=no_compute\n");
   }

   if (has_attrib) {
      glprobe_fp64_attrib(&gl, pass, fail);
   } else {
      printf("GLP-FP64 name=fp64_vs_attrib reason=no_vertex_attrib_64bit version=%d "
             "detail=needs_4_1_and_GL_ARB_vertex_attrib_64bit\n",
             version);
      printf("TEST fp64_vs_attrib SKIP reason=no_vertex_attrib_64bit\n");
   }

   wglMakeCurrent(NULL, NULL);
   wglDeleteContext(ctx);
}

#endif /* GLPROBE_FP64_H */
