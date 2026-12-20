/*
 * gpu-win/mesa/tests/glprobe/glprobe_core.h：glprobe 的纯函数部分。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：GL-ZINK-GL4
 *
 * 版本串与 GLSL 串的解析、GL 扩展串的整词查找、纹理层级换算，以及按生成的版本
 * 要求表（glprobe_reqs.h）算出满足的最高版本与每一项缺口。这些函数只吃普通数据，
 * 不调任何系统接口，探针与电脑单测（glprobe_test.c）共用。
 *
 * 本文件还放 -tess 与 -fp64 的期望值表与比较函数：细分用例的图元数、读回像素的
 * 期望颜色，双精度每组 9 项运算的期望位型与判法。期望值由脚本算出（细分按 OpenGL
 * 4.6 第 11.2.2 节的环形结构计数，双精度按 IEEE 754 双精度就近舍入），不手工推演。
 *
 * -gl4 用的一块 BPTC 数据块与它解出的颜色也在这里，位布局与解码规则见该处的注释。
 *
 * 版本按 mesa 的记法写成整数：主版本 × 10 + 次版本，例如 4.6 为 46。4.0 以下不在
 * 生成表里，此时 reached 为 0。
 */
#ifndef GLPROBE_CORE_H
#define GLPROBE_CORE_H

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* 一次核对最多记下的缺口数。4.0～4.6 的条件总数小于这个值。 */
#define GLPROBE_MAX_GAPS 128

/* 版本判定里的常量项种类；生成表与探针的查询按这个编号对应。 */
enum glprobe_const_id {
   GLPROBE_CONST_GLSL_VERSION = 0,
   GLPROBE_CONST_MAX_TEXTURE_SIZE,
   GLPROBE_CONST_MAX_RENDERBUFFER_SIZE,
   GLPROBE_CONST_MAX_CUBE_TEXTURE_LEVELS,
   GLPROBE_CONST_MAX_3D_TEXTURE_LEVELS,
   GLPROBE_CONST_MAX_ARRAY_TEXTURE_LAYERS,
   GLPROBE_CONST_MAX_VERTEX_UNIFORM_BLOCKS,
   GLPROBE_CONST_MAX_VERTEX_ATTRIB_STRIDE,
   GLPROBE_CONST_COUNT
};

/* 一级的一项常量下限。need 是 int，与 version.c 的写法一致。 */
typedef struct {
   int level;
   enum glprobe_const_id id;
   int need;
} glprobe_const_req;

/* 一级的一项扩展条件：同一个位对应的串名有一个出现在 GL_EXTENSIONS 里即满足。 */
typedef struct {
   int level;
   const char *const *names;
   int name_count;
} glprobe_ext_req;

/* 一项缺口。常量项的 have 是换算后的实得值，扩展项恒为 0。 */
typedef struct {
   int level;
   int is_ext;
   const char *name;
   long long have;
   long long need;
} glprobe_gap;

/* 核对结果。reached 是满足的最高一级，first_missing 是第一个有缺口的级，0 表示没有。 */
typedef struct {
   int reached;
   int first_missing;
   int gap_count;
} glprobe_result;

/* "4.6 (Core Profile) Mesa 26.0.8" → 4 与 6。失败返回 0。 */
static inline int
glprobe_parse_version(const char *s, int *major, int *minor)
{
   int ma = 0, mi = 0;

   if (s == NULL || major == NULL || minor == NULL)
      return 0;
   if (sscanf(s, "%d.%d", &ma, &mi) != 2)
      return 0;
   /* GL 的次版本是一位数；"4.60" 一类写法不是 GL_VERSION，按失败处理。 */
   if (ma < 0 || mi < 0 || mi > 9)
      return 0;
   *major = ma;
   *minor = mi;
   return 1;
}

/* "4.60 NVIDIA" → 460。GLSL 的次版本写成两位，缺一位时补 0（"4.6" → 460）。 */
static inline int
glprobe_parse_glsl_version(const char *s, int *version)
{
   int ma = 0, mi = 0;

   if (s == NULL || version == NULL)
      return 0;
   if (sscanf(s, "%d.%d", &ma, &mi) != 2)
      return 0;
   if (ma < 0 || ma > 9 || mi < 0 || mi > 99)
      return 0;
   *version = ma * 100 + (mi < 10 ? mi * 10 : mi);
   return 1;
}

/* GL_EXTENSIONS 串里的整词查找：名字前后必须是串首尾或空白。 */
static inline int
glprobe_has_extension(const char *list, const char *name)
{
   size_t len;
   const char *p;

   if (list == NULL || name == NULL || name[0] == '\0')
      return 0;
   len = strlen(name);
   for (p = list; (p = strstr(p, name)) != NULL; p += len) {
      const int left_ok = (p == list) || (p[-1] == ' ' || p[-1] == '\t');
      const int right_ok = (p[len] == '\0' || p[len] == ' ' || p[len] == '\t');
      if (left_ok && right_ok)
         return 1;
   }
   return 0;
}

/* 纹理边长换算成 mip 层级数：1 + floor(log2(边长))。0 与负数返回 0。 */
static inline int
glprobe_texture_levels(long long size)
{
   int levels = 0;

   if (size <= 0)
      return 0;
   while (size > 1) {
      size >>= 1;
      levels++;
   }
   return levels + 1;
}

/* 版本号的显示名："46" → "4.6"；0 → "none"。返回 buf。 */
static inline const char *
glprobe_version_name(int level, char *buf, size_t cap)
{
   if (buf == NULL || cap == 0)
      return "?";
   if (level <= 0)
      snprintf(buf, cap, "none");
   else
      snprintf(buf, cap, "%d.%d", level / 10, level % 10);
   return buf;
}

/* 缺口行里的常量名：写探针实际查询的那个 GL 常量。 */
static inline const char *
glprobe_const_name(enum glprobe_const_id id)
{
   switch (id) {
   case GLPROBE_CONST_GLSL_VERSION:
      return "GL_SHADING_LANGUAGE_VERSION";
   case GLPROBE_CONST_MAX_TEXTURE_SIZE:
      return "GL_MAX_TEXTURE_SIZE";
   case GLPROBE_CONST_MAX_RENDERBUFFER_SIZE:
      return "GL_MAX_RENDERBUFFER_SIZE";
   case GLPROBE_CONST_MAX_CUBE_TEXTURE_LEVELS:
      return "GL_MAX_CUBE_MAP_TEXTURE_SIZE";
   case GLPROBE_CONST_MAX_3D_TEXTURE_LEVELS:
      return "GL_MAX_3D_TEXTURE_SIZE";
   case GLPROBE_CONST_MAX_ARRAY_TEXTURE_LAYERS:
      return "GL_MAX_ARRAY_TEXTURE_LAYERS";
   case GLPROBE_CONST_MAX_VERTEX_UNIFORM_BLOCKS:
      return "GL_MAX_VERTEX_UNIFORM_BLOCKS";
   case GLPROBE_CONST_MAX_VERTEX_ATTRIB_STRIDE:
      return "GL_MAX_VERTEX_ATTRIB_STRIDE";
   case GLPROBE_CONST_COUNT:
      break;
   }
   return "?";
}

/*
 * 按生成表算满足的最高版本与每一项缺口。
 *
 * levels 升序，只查这些级；某一级的条件全部满足、且此前每一级也都满足时 succeeded
 * 前进到该级（与 compute_version 的逐级累加一致）。所有级的缺口都记下，便于一次
 * 看到全部不符项；gaps 最多写 gap_cap 项，gap_count 是实际找到的项数。
 */
static inline void
glprobe_evaluate(const int *levels, int level_count,
                 const long long values[GLPROBE_CONST_COUNT],
                 const char *extensions,
                 const glprobe_const_req *consts, int const_count,
                 const glprobe_ext_req *exts, int ext_count,
                 glprobe_result *result, glprobe_gap *gaps, int gap_cap)
{
   int blocked = 0;
   int li, i, k;

   result->reached = 0;
   result->first_missing = 0;
   result->gap_count = 0;

   for (li = 0; li < level_count; li++) {
      const int level = levels[li];
      int ok = 1;

      for (i = 0; i < const_count; i++) {
         if (consts[i].level != level)
            continue;
         if (values[consts[i].id] >= consts[i].need)
            continue;
         ok = 0;
         if (result->gap_count < gap_cap && gaps != NULL) {
            glprobe_gap *g = &gaps[result->gap_count];
            g->level = level;
            g->is_ext = 0;
            g->name = glprobe_const_name(consts[i].id);
            g->have = values[consts[i].id];
            g->need = consts[i].need;
         }
         result->gap_count++;
      }

      for (i = 0; i < ext_count; i++) {
         int found = 0;
         if (exts[i].level != level)
            continue;
         for (k = 0; k < exts[i].name_count; k++) {
            if (glprobe_has_extension(extensions, exts[i].names[k])) {
               found = 1;
               break;
            }
         }
         if (found)
            continue;
         ok = 0;
         if (result->gap_count < gap_cap && gaps != NULL) {
            glprobe_gap *g = &gaps[result->gap_count];
            g->level = level;
            g->is_ext = 1;
            g->name = (exts[i].name_count > 0) ? exts[i].names[0] : "?";
            g->have = 0;
            g->need = 0;
         }
         result->gap_count++;
      }

      if (!ok) {
         if (result->first_missing == 0)
            result->first_missing = level;
         blocked = 1;
      } else if (!blocked) {
         result->reached = level;
      }
   }
}

/* ---- -tess 的期望值 ---------------------------------------------------------------- */

/* 四个计数用例：名字与期望的图元数。等间距、整数级别；四边形域与三角形域按环形
 * 结构计数，等值线是"线数 × 每线的段数"。tess_primid 不计数，读四个象限的像素。 */
typedef struct {
   const char *name;
   int primitives;
} glprobe_tess_expect;

#define GLPROBE_TESS_CASE_COUNT 4

static const glprobe_tess_expect glp_tess_expect[GLPROBE_TESS_CASE_COUNT] = {
   {"tess_quads_4", 32},
   {"tess_tri_3", 13},
   {"tess_tri_4", 24},
   {"tess_iso_3x5", 15},
};

/* 帧缓冲的边长。补丁覆盖整个视口，像素与纹理坐标一一对应。 */
#define GLPROBE_TESS_SIZE 64

/* tess_quads_4 读回的像素与期望颜色。颜色是 (u, v, 0)，像素中心 32.5/64 = 0.5078
 * 换成 8 位是 129.5，按 ±3 覆盖取整与驱动之间的舍入差。 */
#define GLPROBE_TESS_CENTER_X 32
#define GLPROBE_TESS_CENTER_Y 32
#define GLPROBE_TESS_CENTER_R 130
#define GLPROBE_TESS_CENTER_G 130
#define GLPROBE_TESS_CENTER_B 0
#define GLPROBE_TESS_CENTER_TOL 3

/* tess_primid 的四个象限里，红通道的期望值是补丁号 × 60（片元着色器写
 * gl_PrimitiveID * 60），容差 ±1。 */
#define GLPROBE_TESS_PRIMID_STEP 60
#define GLPROBE_TESS_PRIMID_TOL 1

/* 两个 8 位通道的差是否在容差内。 */
static inline int
glprobe_channel_near(int have, int need, int tol)
{
   return abs(have - need) <= tol;
}

/* 读回的 RGBA 像素的前三个通道是否与期望颜色逐通道相符。 */
static inline int
glprobe_color_near(const unsigned char have[4], int r, int g, int b, int tol)
{
   return glprobe_channel_near(have[0], r, tol) && glprobe_channel_near(have[1], g, tol) &&
          glprobe_channel_near(have[2], b, tol);
}

/* 补丁 patch 所在象限的中心像素。帧缓冲的左下是补丁 0，右下 1，左上 2，右上 3。 */
static inline void
glprobe_tess_quadrant_center(int patch, int size, int *x, int *y)
{
   *x = (patch & 1) ? (size * 3) / 4 : size / 4;
   *y = (patch & 2) ? (size * 3) / 4 : size / 4;
}

/* ---- -fp64 的期望值与判法 ---------------------------------------------------------- */

/* 一项运算的判法。加、减、乘、取整、取小数与单精度转换要求逐位相同；除法、平方根
 * 与 fma 可以差一点点：软件实现的倒数与平方根走迭代逼近，不保证逐位相同。 */
enum glprobe_fp64_rule {
   GLPROBE_FP64_EXACT = 0,
   GLPROBE_FP64_CLOSE,
   GLPROBE_FP64_FLOAT_BITS,
};

typedef struct {
   const char *name;
   enum glprobe_fp64_rule rule;
} glprobe_fp64_op;

/* 每组的 9 项运算，顺序即着色器写出的顺序：前 8 项是双精度结果，第 9 项是
 * floatBitsToUint(float(a)) 的 32 位位型。 */
#define GLPROBE_FP64_OP_COUNT 9
#define GLPROBE_FP64_DOUBLE_COUNT 8

static const glprobe_fp64_op glp_fp64_ops[GLPROBE_FP64_OP_COUNT] = {
   {"a+b", GLPROBE_FP64_EXACT},
   {"a-b", GLPROBE_FP64_EXACT},
   {"a*b", GLPROBE_FP64_EXACT},
   {"a/b", GLPROBE_FP64_CLOSE},
   {"sqrt(|a|)", GLPROBE_FP64_CLOSE},
   {"fma(a,b,c)", GLPROBE_FP64_CLOSE},
   {"floor(a)", GLPROBE_FP64_EXACT},
   {"fract(a)", GLPROBE_FP64_EXACT},
   {"float(a)", GLPROBE_FP64_FLOAT_BITS},
};

/* 相对误差门限 2^-40。规范只要求双精度至少与单精度一样好（OpenGL 4.6 第 7.12 节
 * 的精度下限是单精度的 2^-23），2^-40 远严于它，既能放过软件实现的迭代误差，又能
 * 认出"被降成单精度"。 */
#define GLPROBE_FP64_REL_LIMIT (1.0 / 1099511627776.0)

typedef struct {
   uint64_t abc[3];
   uint64_t result[GLPROBE_FP64_OP_COUNT];
} glprobe_fp64_case;

#define GLPROBE_FP64_CASE_COUNT 6

/* 六组输入与期望结果（以 uint64 写出的 IEEE 754 双精度位型）。第 9 项只有低 32 位
 * 有意义：它是把 a 转成单精度后的位型。 */
static const glprobe_fp64_case glp_fp64_cases[GLPROBE_FP64_CASE_COUNT] = {
   {{0x3fd5555555555555ull, 0x4008000000000000ull, 0x3fc2492492492492ull},
    {0x400aaaaaaaaaaaabull, 0xc005555555555555ull, 0x3ff0000000000000ull,
     0x3fbc71c71c71c71cull, 0x3fe279a74590331cull, 0x3ff2492492492492ull,
     0x0000000000000000ull, 0x3fd5555555555555ull, 0x3eaaaaabull}},
   {{0x7e37e43c8800759cull, 0x01a56e1fc2f8f359ull, 0xfe37e43c8800759cull},
    {0x7e37e43c8800759cull, 0x7e37e43c8800759cull, 0x3ff0000000000000ull,
     0x7ff0000000000000ull, 0x5f138d352e5096afull, 0xfe37e43c8800759cull,
     0x7e37e43c8800759cull, 0x0000000000000000ull, 0x7f800000ull}},
   {{0xc004000000000000ull, 0x3fe8000000000000ull, 0x4010000000000000ull},
    {0xbffc000000000000ull, 0xc00a000000000000ull, 0xbffe000000000000ull,
     0xc00aaaaaaaaaaaabull, 0x3ff94c583ada5b53ull, 0x4001000000000000ull,
     0xc008000000000000ull, 0x3fe0000000000000ull, 0xc0200000ull}},
   {{0x419d6f34547e6b75ull, 0x41cd6f3458fe6b75ull, 0xbff0000000000000ull},
    {0x41d08e8d71c71c72ull, 0xc1c9c14dce6e9e06ull, 0x437b131150a886a3ull,
     0x3fbffffffb1b9669ull, 0x40c5b38e376a1175ull, 0x437b131150a886a3ull,
     0x419d6f3454000000ull, 0x3fbf9add40000000ull, 0x4ceb79a3ull}},
   {{0x0010000000000000ull, 0x4000000000000000ull, 0x0010000000000000ull},
    {0x4000000000000000ull, 0xc000000000000000ull, 0x0020000000000000ull,
     0x0008000000000000ull, 0x2000000000000000ull, 0x0028000000000000ull,
     0x0000000000000000ull, 0x0010000000000000ull, 0x00000000ull}},
   {{0x3fb999999999999aull, 0x3fc999999999999aull, 0x3fd3333333333333ull},
    {0x3fd3333333333334ull, 0xbfb999999999999aull, 0x3f947ae147ae147cull,
     0x3fe0000000000000ull, 0x3fd43d136248490full, 0x3fd47ae147ae147bull,
     0x0000000000000000ull, 0x3fb999999999999aull, 0x3dcccccdull}},
};

/* 第 0 组的 a 加统一变量 1e-10。单精度下与 a 相同，用来认出"被降成单精度"。 */
#define GLPROBE_FP64_A0_PLUS_D 0x3fd555555570d235ull

/* 三个整数转双精度。取 int 的上下界与 2^24 + 1（单精度表示不了的第一个整数）。 */
#define GLPROBE_FP64_INT_COUNT 3

static const struct {
   int value;
   uint64_t bits;
} glp_fp64_ints[GLPROBE_FP64_INT_COUNT] = {
   {INT32_MAX, 0x41dfffffffc00000ull},
   {INT32_MIN, 0xc1e0000000000000ull},
   {16777217, 0x4170000010000000ull},
};

/* fp64_vs_attrib：点精灵落在 (40,24)，对角的 (24,40) 必须是黑的；属性值与统一变量
 * 的偏移只差 1e-12，这个差只有双精度分辨得出。 */
#define GLPROBE_FP64_ATTRIB_X 40
#define GLPROBE_FP64_ATTRIB_Y 24
#define GLPROBE_FP64_ATTRIB_MIRROR_X 24
#define GLPROBE_FP64_ATTRIB_MIRROR_Y 40
#define GLPROBE_FP64_ATTRIB_OFFSET 1e-12

/*
 * 像素中心的窗口坐标换算成 NDC。1 像素的点精灵盖住以它为中心的 1×1 方块，位置放在
 * 像素中心时正好只盖住这个像素；放在像素边界上时，归属由实现的填充规则决定。
 */
static inline double
glprobe_pixel_center_ndc(int pixel, int size)
{
   return ((double)pixel + 0.5) / (double)size * 2.0 - 1.0;
}

/* ---- -gl4 的 BPTC 数据块 ------------------------------------------------------------- */

/* gl42_bptc 上传的 4×4 数据块：一块 GL_COMPRESSED_RGBA_BPTC_UNORM（BC7 模式 6）。16 个
 * 纹素的索引全为 0，解出的颜色就是端点 0；端点 0 的四个分量取 (254, 0, 128, 254)。
 * 出处：OpenGL 4.6 核心规范附录 D.2 只把 GL 的 BPTC 格式映射到 Khronos Data Format
 * Specification 1.1 的 "BPTC2 Compressed Texture Image Formats" 一章（表 D.2），模式 6 的
 * 位布局（7 位模式指示、RGBA 各 7 位端点、每端点 1 个 p 位、每个纹素 4 位索引、锚点省掉
 * 一位）与解码规则在该规范；实现参照 mesa 的
 * src/util/format/texcompress_bptc_tmp.h（bptc_unorm_modes[6] 与 interpolate）。位位置
 * 逐个用电脑上的驱动核对过：R/G/B/A 的端点分别从位 7、21、35、49 起，p 位在位 63 与 64。 */
#define GLPROBE_BPTC_BLOCK_BYTES 16

static const unsigned char glp_bptc_block[GLPROBE_BPTC_BLOCK_BYTES] = {
   0xc0, 0x3f, 0x00, 0x00, 0x00, 0x02, 0xfe, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

/* 该数据块解出的颜色（RGBA，每通道 8 位）。 */
#define GLPROBE_BPTC_R 254
#define GLPROBE_BPTC_G 0
#define GLPROBE_BPTC_B 128
#define GLPROBE_BPTC_A 254

/* 位型是不是次正规数（指数为 0、尾数不为 0）。 */
static inline int
glprobe_fp64_is_subnormal(uint64_t bits)
{
   return ((bits >> 52) & 0x7ffu) == 0 && (bits & 0xfffffffffffffull) != 0;
}

/* 两个双精度位型是否逐位相同。 */
static inline int
glprobe_fp64_bits(uint64_t have, uint64_t need)
{
   return have == need;
}

/*
 * 两个双精度位型的相对误差是否不超过 limit，或逐位相同。
 *
 * 任一侧不是有限数、期望值为 0 或是次正规数时，相对误差没有意义（无穷与 NaN 之间
 * 算不出比例），这几类要求逐位相同。次正规数的期望值另由 glprobe_fp64_ok 允许
 * 冲刷成 0。
 */
static inline int
glprobe_fp64_close(uint64_t have, uint64_t need, double limit)
{
   double h, n;

   if (have == need)
      return 1;
   memcpy(&h, &have, sizeof(h));
   memcpy(&n, &need, sizeof(n));
   if (!isfinite(h) || !isfinite(n))
      return 0;
   if (n == 0.0 || fabs(n) < DBL_MIN)
      return 0;
   return fabs(h - n) <= limit * fabs(n);
}

/*
 * 一组里第 op 项的结果是否可接受。期望值是次正规数的一项，精确值或 0 都接受：
 * 规范允许实现把次正规数冲刷成 0。
 */
static inline int
glprobe_fp64_ok(const glprobe_fp64_case *c, int op, uint64_t have)
{
   const uint64_t need = c->result[op];

   if (glp_fp64_ops[op].rule == GLPROBE_FP64_FLOAT_BITS)
      return (uint32_t)have == (uint32_t)need;
   if (have == need)
      return 1;
   if (glp_fp64_ops[op].rule == GLPROBE_FP64_CLOSE &&
       glprobe_fp64_close(have, need, GLPROBE_FP64_REL_LIMIT))
      return 1;
   return glprobe_fp64_is_subnormal(need) && have == 0;
}

#endif /* GLPROBE_CORE_H */
