/*
 * gpu-win/mesa/tests/glprobe/glprobe_test.c：glprobe 纯函数部分（glprobe_core.h）的电脑单测。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：GL-ZINK-GL4
 *
 * 覆盖：
 *   - GL_VERSION 与 GLSL 串的解析（三种开发板实测串、电脑的 NVIDIA 串、空串与乱码）；
 *   - GL 扩展串的整词查找（前缀相同、后缀带下划线的名字不能误判）；
 *   - 纹理边长到 mip 层级数的换算（16383 → 14、512 → 10、65536 → 17）；
 *   - 按生成的版本要求表算满足的最高版本与缺口：一组常量（纹理 16383、渲染缓冲 16383、
 *     立方体 16383、三维 512，其余满足）配全部扩展时 reached=4.0、缺口 4 项；把这几个
 *     常量抬到 65536（渲染缓冲按 16384 的满足值）时 reached=4.6、缺口 0；
 *   - 同一个扩展位对应几个串名时的判定：任意一个整词出现即满足；
 *   - 细分用例的读回判法：颜色与通道容差、四个象限的中心像素、期望的图元数；
 *   - 双精度的比较函数：逐位相同、差 1 个最低位、相对误差门限、次正规数与 0、
 *     正无穷与最大有限数、单精度位型。
 *
 * 只依赖 glprobe_core.h 与 glprobe_reqs.h，不调任何系统接口，也不链导入库。
 *
 * 版本串的出处：开发板的 GL_VERSION 与 GLSL 串见 docs/opengl/zink/translation/design.md
 * 与 docs/opengl/zink/window/testing.md 的结果原文；电脑的 GLSL 串见 GL_ARB_shading_language
 * 的常见形式（NVIDIA 报 "4.60 NVIDIA"）。
 */
#include <stdio.h>
#include <string.h>

#include "glprobe_core.h"
#include "glprobe_reqs.h"

static int g_pass = 0;
static int g_fail = 0;

static void
check(int ok, const char *what)
{
   if (ok) {
      ++g_pass;
      printf("TEST %s PASS\n", what);
   } else {
      ++g_fail;
      printf("TEST %s FAIL\n", what);
   }
}

/* 把版本要求表要求的扩展全部按第一位（该位自己的名字）拼成一个串，模拟"扩展全满足"。 */
static char g_all_ext[16384];

static void
build_all_extensions(void)
{
   size_t used = 0;
   int i;

   g_all_ext[0] = '\0';
   for (i = 0; i < GLP_EXT_REQ_COUNT; i++) {
      const char *name = glp_ext_reqs[i].names[0];
      const int n = snprintf(g_all_ext + used, sizeof(g_all_ext) - used, "%s%s",
                             used > 0 ? " " : "", name);
      if (n <= 0 || (size_t)n >= sizeof(g_all_ext) - used) {
         printf("CASE build-all-extensions: buffer too small at %d\n", i);
         return;
      }
      used += (size_t)n;
   }
}

/* 一组满足 4.6 的常量值（表里的单位：GLSL 为 460，两个层级项为 mip 层级数）。 */
static void
values_satisfying(long long v[GLPROBE_CONST_COUNT])
{
   int i;

   for (i = 0; i < GLPROBE_CONST_COUNT; i++)
      v[i] = 0;
   v[GLPROBE_CONST_GLSL_VERSION] = 460;
   v[GLPROBE_CONST_MAX_TEXTURE_SIZE] = 32768;
   v[GLPROBE_CONST_MAX_RENDERBUFFER_SIZE] = 32768;
   v[GLPROBE_CONST_MAX_CUBE_TEXTURE_LEVELS] = glprobe_texture_levels(32768);
   v[GLPROBE_CONST_MAX_3D_TEXTURE_LEVELS] = glprobe_texture_levels(2048);
   v[GLPROBE_CONST_MAX_ARRAY_TEXTURE_LAYERS] = 2048;
   v[GLPROBE_CONST_MAX_VERTEX_UNIFORM_BLOCKS] = 14;
   v[GLPROBE_CONST_MAX_VERTEX_ATTRIB_STRIDE] = 2048;
}

/* 数一组缺口里某个名字出现的次数。 */
static int
count_gap_name(const glprobe_gap *gaps, int count, const char *name)
{
   int i, found = 0;

   for (i = 0; i < count; i++)
      if (strcmp(gaps[i].name, name) == 0)
         found++;
   return found;
}

/*
 * 从 128 位的 BPTC 数据块里取 len 位。块按 4 个小端 32 位字读入，位序是小端（第 0 位
 * 在第一个字节的最低位），与 BPTC 的位打包一致。
 */
static uint32_t
bptc_bits(const uint32_t words[4], int offset, int len)
{
   const uint64_t mask = (len >= 32) ? 0xffffffffull : ((1ull << len) - 1ull);
   uint64_t v;

   if (offset / 32 >= 3)
      v = (uint64_t)words[3];
   else
      v = (uint64_t)words[offset / 32] | ((uint64_t)words[offset / 32 + 1] << 32);
   return (uint32_t)((v >> (offset % 32)) & mask);
}

int
main(void)
{
   glprobe_gap gaps[GLPROBE_MAX_GAPS];
   glprobe_result r;
   long long values[GLPROBE_CONST_COUNT];
   char vbuf[8];
   int major = 0, minor = 0, glsl = 0;
   int i;

   /* 1. 版本串解析：两个开发板实测串与一个兼容配置串 */
   check(glprobe_parse_version("4.6 (Core Profile) Mesa 26.0.8", &major, &minor) && major == 4 &&
            minor == 6,
         "gl_version_core");
   check(glprobe_parse_version("3.3 (Compatibility Profile) Mesa 26.0.8", &major, &minor) &&
            major == 3 && minor == 3,
         "gl_version_compat");
   check(glprobe_parse_version("2.1 Mesa 26.0.8 (git-837faf365e)", &major, &minor) && major == 2 &&
            minor == 1,
         "gl_version_legacy");

   /* 2. 版本串解析失败：空串与乱码 */
   check(!glprobe_parse_version("", &major, &minor), "gl_version_empty");
   check(!glprobe_parse_version("abc", &major, &minor), "gl_version_garbage");
   check(!glprobe_parse_version(NULL, &major, &minor), "gl_version_null");

   /* 3. GLSL 串解析：电脑的 "4.60 NVIDIA" 与空串 */
   check(glprobe_parse_glsl_version("4.60 NVIDIA", &glsl) && glsl == 460, "glsl_version_nvidia");
   check(glprobe_parse_glsl_version("4.50", &glsl) && glsl == 450, "glsl_version_plain");
   check(!glprobe_parse_glsl_version("", &glsl), "glsl_version_empty");
   check(!glprobe_parse_glsl_version("abc", &glsl), "glsl_version_garbage");

   /* 4. 扩展串整词查找：前后必须断词，前缀与后缀相同的名字不能误判 */
   {
      const char *list = "GL_ARB_texture_view GL_ARB_texture_view_x";
      check(glprobe_has_extension(list, "GL_ARB_texture_view"), "ext_whole_word_exact");
      check(glprobe_has_extension(list, "GL_ARB_texture_view_x"), "ext_whole_word_longer");
      check(!glprobe_has_extension(list, "GL_ARB_texture_vie"), "ext_whole_word_prefix_only");
      check(!glprobe_has_extension("GL_ARB_texture_view_x", "GL_ARB_texture_view"),
            "ext_no_prefix_match");
      check(!glprobe_has_extension("", "GL_ARB_texture_view"), "ext_empty_list");
   }

   /* 5. 纹理边长到 mip 层级数：1 + floor(log2(边长)) */
   check(glprobe_texture_levels(16383) == 14, "levels_16383");
   check(glprobe_texture_levels(16384) == 15, "levels_16384");
   check(glprobe_texture_levels(512) == 10, "levels_512");
   check(glprobe_texture_levels(2048) == 12, "levels_2048");
   check(glprobe_texture_levels(65536) == 17, "levels_65536");
   check(glprobe_texture_levels(0) == 0, "levels_zero");

   /* 6. 版本号显示名 */
   check(strcmp(glprobe_version_name(46, vbuf, sizeof(vbuf)), "4.6") == 0, "version_name_46");
   check(strcmp(glprobe_version_name(0, vbuf, sizeof(vbuf)), "none") == 0, "version_name_none");

   /* 7. 4.0 的缺口：纹理 16383、渲染缓冲 16383、立方体 16383（14 级 < 15）、三维 512
    *    （10 级 < 12），其余常量满足且全部扩展都在。最高只到 4.0，4 项缺口都在 4.1。 */
   build_all_extensions();
   values_satisfying(values);
   values[GLPROBE_CONST_MAX_TEXTURE_SIZE] = 16383;
   values[GLPROBE_CONST_MAX_RENDERBUFFER_SIZE] = 16383;
   values[GLPROBE_CONST_MAX_CUBE_TEXTURE_LEVELS] = glprobe_texture_levels(16383);
   values[GLPROBE_CONST_MAX_3D_TEXTURE_LEVELS] = glprobe_texture_levels(512);
   glprobe_evaluate(glp_levels, GLP_LEVEL_COUNT, values, g_all_ext, glp_const_reqs,
                    GLP_CONST_REQ_COUNT, glp_ext_reqs, GLP_EXT_REQ_COUNT, &r, gaps,
                    GLPROBE_MAX_GAPS);
   printf("CASE board-limits reached=%d first_missing=%d gaps=%d\n", r.reached, r.first_missing,
          r.gap_count);
   for (i = 0; i < r.gap_count && i < GLPROBE_MAX_GAPS; i++)
      printf("    gap ver=%d kind=%s name=%s have=%lld need=%lld\n", gaps[i].level,
             gaps[i].is_ext ? "ext" : "const", gaps[i].name, gaps[i].have, gaps[i].need);
   check(r.reached == 40, "evaluate_board_reached_40");
   check(r.first_missing == 41, "evaluate_board_first_missing_41");
   check(r.gap_count == 4, "evaluate_board_gap_count_4");
   check(count_gap_name(gaps, r.gap_count, "GL_MAX_TEXTURE_SIZE") == 1, "evaluate_board_gap_texture");
   check(count_gap_name(gaps, r.gap_count, "GL_MAX_RENDERBUFFER_SIZE") == 1,
         "evaluate_board_gap_renderbuffer");
   check(count_gap_name(gaps, r.gap_count, "GL_MAX_CUBE_MAP_TEXTURE_SIZE") == 1,
         "evaluate_board_gap_cube_levels");
   check(count_gap_name(gaps, r.gap_count, "GL_MAX_3D_TEXTURE_SIZE") == 1,
         "evaluate_board_gap_3d_levels");

   /* 8. 把三个上限抬到 65536（渲染缓冲按 16384 的满足值），全部扩展仍在：4.6、没有缺口 */
   values[GLPROBE_CONST_MAX_TEXTURE_SIZE] = 65536;
   values[GLPROBE_CONST_MAX_CUBE_TEXTURE_LEVELS] = glprobe_texture_levels(65536);
   values[GLPROBE_CONST_MAX_3D_TEXTURE_LEVELS] = glprobe_texture_levels(65536);
   values[GLPROBE_CONST_MAX_RENDERBUFFER_SIZE] = 16384;
   glprobe_evaluate(glp_levels, GLP_LEVEL_COUNT, values, g_all_ext, glp_const_reqs,
                    GLP_CONST_REQ_COUNT, glp_ext_reqs, GLP_EXT_REQ_COUNT, &r, gaps,
                    GLPROBE_MAX_GAPS);
   printf("CASE raised-limits reached=%d first_missing=%d gaps=%d\n", r.reached, r.first_missing,
          r.gap_count);
   check(r.reached == 46, "evaluate_raised_reached_46");
   check(r.first_missing == 0, "evaluate_raised_first_missing_none");
   check(r.gap_count == 0, "evaluate_raised_gap_count_0");

   /* 9. 同一个扩展位对应几个串名：只要有一个（这里是第二位）整词出现即满足；
    *    名字只是一部分时不算。 */
   {
      static const char *const alt_names[] = {"GL_ARB_fake", "GL_EXT_fake"};
      static const glprobe_ext_req alt_reqs[] = {{40, alt_names, 2}};
      static const int only_40[] = {40};
      int count = 0;
      static const struct {
         const char *list;
         int satisfied;
      } cases[] = {
         {"GL_ARB_fake", 1},
         {"GL_EXT_fake", 1},
         {"GL_EXT_fake_x GL_ARB_fake_y", 0},
         {"", 0},
      };

      for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++) {
         glprobe_evaluate(only_40, 1, values, cases[i].list, NULL, 0, alt_reqs, 1, &r, gaps,
                          GLPROBE_MAX_GAPS);
         printf("CASE alt-name list=\"%s\" satisfied=%d reached=%d gaps=%d\n", cases[i].list,
                cases[i].satisfied, r.reached, r.gap_count);
         if (cases[i].satisfied) {
            count += (r.reached == 40 && r.gap_count == 0);
         } else {
            count += (r.reached == 0 && r.gap_count == 1);
         }
      }
      check(count == (int)(sizeof(cases) / sizeof(cases[0])), "ext_alternative_names");
   }

   /* 10. 细分用例的读回判法：颜色与通道容差、四个象限的中心像素 */
   {
      static const unsigned char exact[4] = {130, 130, 0, 255};
      static const unsigned char off_by_tol[4] = {127, 133, 3, 255};
      static const unsigned char off_over_tol[4] = {126, 130, 0, 255};
      int qx = 0, qy = 0;
      int count = 0;

      check(glprobe_color_near(exact, GLPROBE_TESS_CENTER_R, GLPROBE_TESS_CENTER_G,
                               GLPROBE_TESS_CENTER_B, GLPROBE_TESS_CENTER_TOL),
            "tess_color_exact");
      check(glprobe_color_near(off_by_tol, GLPROBE_TESS_CENTER_R, GLPROBE_TESS_CENTER_G,
                               GLPROBE_TESS_CENTER_B, GLPROBE_TESS_CENTER_TOL),
            "tess_color_within_tol");
      check(!glprobe_color_near(off_over_tol, GLPROBE_TESS_CENTER_R, GLPROBE_TESS_CENTER_G,
                                GLPROBE_TESS_CENTER_B, GLPROBE_TESS_CENTER_TOL),
            "tess_color_over_tol");

      check(glprobe_channel_near(GLPROBE_TESS_PRIMID_STEP * 3, 180, GLPROBE_TESS_PRIMID_TOL) &&
               !glprobe_channel_near(GLPROBE_TESS_PRIMID_STEP * 3 + 2, 180,
                                     GLPROBE_TESS_PRIMID_TOL),
            "tess_primid_channel");

      /* 64×64 帧缓冲，补丁 0 左下、1 右下、2 左上、3 右上 */
      {
         static const int want[4][2] = {{16, 16}, {48, 16}, {16, 48}, {48, 48}};
         for (i = 0; i < 4; i++) {
            glprobe_tess_quadrant_center(i, GLPROBE_TESS_SIZE, &qx, &qy);
            printf("CASE tess quadrant patch=%d center=(%d,%d) expect=(%d,%d)\n", i, qx, qy,
                   want[i][0], want[i][1]);
            count += (qx == want[i][0] && qy == want[i][1]);
         }
         check(count == 4, "tess_quadrant_centers");
      }

      /* 期望的图元数与 tess_expect.py 的输出一致 */
      check(glp_tess_expect[0].primitives == 32 && glp_tess_expect[1].primitives == 13 &&
               glp_tess_expect[2].primitives == 24 && glp_tess_expect[3].primitives == 15,
            "tess_expect_table");
   }

   /* 11. 双精度比较函数：逐位相同、差 1 个最低位、次正规数与 0、无穷与最大有限数 */
   {
      /* 1.0、1.0 加 1 个最低位（2^-52）、1.0 加 2^-41、1.0 加 2^-39 */
      const uint64_t one = 0x3ff0000000000000ull;
      const uint64_t one_ulp = 0x3ff0000000000001ull;
      const uint64_t one_2_41 = 0x3ff0000000000800ull;   /* 1.0 + 2^-41 */
      const uint64_t one_2_39 = 0x3ff0000000002000ull;   /* 1.0 + 2^-39 */
      const uint64_t inf = 0x7ff0000000000000ull;
      const uint64_t max_finite = 0x7fefffffffffffffull;
      const uint64_t subnormal = 0x0008000000000000ull;

      check(glprobe_fp64_bits(one, one), "fp64_bits_equal");
      check(!glprobe_fp64_bits(one_ulp, one), "fp64_bits_one_ulp");

      /* 差 1 个最低位：除法（走相对误差）应过，加法（要求逐位）应不过 */
      check(glprobe_fp64_close(one_ulp, one, GLPROBE_FP64_REL_LIMIT), "fp64_close_one_ulp");
      check(!glprobe_fp64_ok(&glp_fp64_cases[0], 0, 0x400aaaaaaaaaaaacull),
            "fp64_ok_add_one_ulp_fails");
      check(glprobe_fp64_ok(&glp_fp64_cases[5], 3, 0x3fe0000000000001ull),
            "fp64_ok_div_one_ulp");

      /* 相对误差门限：1.0 对 1.0 + 2^-41 判过，对 1.0 + 2^-39 判不过 */
      printf("CASE fp64 rel 1+2^-41 diff=%.17g 1+2^-39 diff=%.17g limit=%.17g\n",
             (double)(1.0 + 0x1p-41) - 1.0, (double)(1.0 + 0x1p-39) - 1.0,
             GLPROBE_FP64_REL_LIMIT);
      check(glprobe_fp64_close(one_2_41, one, GLPROBE_FP64_REL_LIMIT), "fp64_close_2_41");
      check(!glprobe_fp64_close(one_2_39, one, GLPROBE_FP64_REL_LIMIT), "fp64_close_2_39_fails");

      /* 次正规数的期望值：精确值或 0 都接受（第 4 组的 a/b 是次正规数 2^-1023）。
       * 同一组的 a*b 是正规数，0 不接受。 */
      check(glprobe_fp64_is_subnormal(subnormal), "fp64_is_subnormal");
      check(!glprobe_fp64_is_subnormal(one), "fp64_normal_is_not_subnormal");
      check(glprobe_fp64_ok(&glp_fp64_cases[4], 3, subnormal), "fp64_ok_subnormal_exact");
      check(glprobe_fp64_ok(&glp_fp64_cases[4], 3, 0), "fp64_ok_subnormal_zero");
      check(!glprobe_fp64_ok(&glp_fp64_cases[4], 2, 0), "fp64_normal_rejects_zero");

      /* 正无穷：逐位相同才算过，最大有限数不算；第 1 组的 a/b 是正无穷 */
      check(glprobe_fp64_ok(&glp_fp64_cases[1], 3, inf), "fp64_ok_inf_same");
      check(!glprobe_fp64_ok(&glp_fp64_cases[1], 3, max_finite), "fp64_ok_inf_vs_max_finite");
      check(!glprobe_fp64_close(max_finite, inf, GLPROBE_FP64_REL_LIMIT), "fp64_close_inf_fails");

      /* 单精度位型：第 1 组的 float(a) 是正无穷的单精度位型 */
      check(glprobe_fp64_ok(&glp_fp64_cases[1], 8, 0x7f800000ull), "fp64_ok_float_bits");
      check(!glprobe_fp64_ok(&glp_fp64_cases[1], 8, 0x7f7fffffull), "fp64_float_bits_differ");
   }

   /* 12. BPTC 数据块（gl42_bptc 的输入）：长度 16 字节、模式 6、按注释里的位布局解出的
    *     端点 0 与索引等于 glprobe_core.h 里的期望颜色。数据块与出处见该文件。 */
   {
      uint32_t words[4];
      int mode = -1;
      int bit = 0;

      check(sizeof(glp_bptc_block) == GLPROBE_BPTC_BLOCK_BYTES && GLPROBE_BPTC_BLOCK_BYTES == 16,
            "bptc_block_length_16");

      for (i = 0; i < 4; i++)
         words[i] = (uint32_t)glp_bptc_block[i * 4 + 0] |
                    ((uint32_t)glp_bptc_block[i * 4 + 1] << 8) |
                    ((uint32_t)glp_bptc_block[i * 4 + 2] << 16) |
                    ((uint32_t)glp_bptc_block[i * 4 + 3] << 24);
      /* BPTC 的模式是首字节里最低的那个置位的位号（从 0 起算）；模式 n 占 n + 1 位。 */
      for (i = 0; i < 8; i++) {
         if ((glp_bptc_block[0] >> i) & 1u) {
            mode = i;
            break;
         }
      }

      /* 模式 6：位 7～13、21～27、35～41、49～55 是端点 0 的 RGBA 各 7 位，位 63 是它的
       * p 位；8 位值 = (7 位值 << 1) | p。索引全为 0 时解出的就是端点 0。 */
      bit = mode + 1;
      {
         const int r0 = (int)bptc_bits(words, bit + 0, 7);
         const int g0 = (int)bptc_bits(words, bit + 14, 7);
         const int b0 = (int)bptc_bits(words, bit + 28, 7);
         const int a0 = (int)bptc_bits(words, bit + 42, 7);
         const int p0 = (int)bptc_bits(words, bit + 56, 1);

         printf("CASE bptc block_bytes=%d mode=%d endpoint0_raw=%d,%d,%d,%d pbit=%d\n",
                (int)sizeof(glp_bptc_block), mode, r0, g0, b0, a0, p0);
         check(mode == 6, "bptc_block_mode_6");
         check(((r0 << 1) | p0) == GLPROBE_BPTC_R && ((g0 << 1) | p0) == GLPROBE_BPTC_G &&
                  ((b0 << 1) | p0) == GLPROBE_BPTC_B && ((a0 << 1) | p0) == GLPROBE_BPTC_A,
               "bptc_block_endpoint0_matches_expectation");
      }
      /* 位 64 是端点 1 的 p 位，位 65～127 是 16 个纹素的 4 位索引（锚点 texel 0 省掉最高
       * 位），都应为 0。 */
      check(bptc_bits(words, 64, 1) == 0 && bptc_bits(words, 65, 31) == 0 &&
               bptc_bits(words, 96, 31) == 0 && bptc_bits(words, 127, 1) == 0,
            "bptc_block_indices_zero");
   }

   printf("glprobe_test: %s (%d checks failed)\n", g_fail == 0 ? "PASS" : "FAIL", g_fail);
   return g_fail == 0 ? 0 : 1;
}
