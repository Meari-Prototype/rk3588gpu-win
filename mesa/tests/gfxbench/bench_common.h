/*
 * gpu-win/mesa/tests/gfxbench/bench_common.h：四个图形性能基准程序共用的场景常量、
 * 校准、统计、读回核对、输出行与参数解析。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PERF
 *
 * 四个程序（d3d11bench、d3d12bench、vkbench、glbench）跑同一组五个离屏场景，
 * 场景的工作量、计时口径与像素期望都取自这里，只有各 API 的设备、管线与提交方式
 * 不同。渲染目标 1920×1080 R8G8B8A8_UNORM，坐标一律以渲染目标左上角为原点。
 *
 * 五个场景：
 *   fill  盖满渲染目标的三角形，像素着色器输出 (0.25, 0.5, 0.75, 0.5)；颜色混合
 *         SrcAlpha/InvSrcAlpha，透明度混合 One/InvSrcAlpha；清成 (0,0,0,0) 后叠 K 层。
 *         读数 Gpix/s = K×1920×1080 ÷ GPU 秒。
 *   tex   同一个三角形，双线性、重复寻址、只取第 0 级，采样 1024×1024 纹理四次
 *         （像素 (px,py) 取纹素 (px,py)、(px+1,py)、(px,py+1)、(px+1,py+1) 的中心）
 *         并取四者平均。读数 Gtexel/s = K×1920×1080×4 ÷ GPU 秒。
 *   alu   同一个三角形，像素着色器 x = (0.5, 0.25, 0.75, 1.0)，循环 256 次
 *         x = x*a + b（a = 1、b = 0 取自常量，编译器不能折叠）后输出 x。
 *         读数 GFLOPS = K×1920×1080×2048 ÷ GPU 秒（每像素 256 次 × 4 分量 × 2）。
 *   geom  不用顶点缓冲，顶点着色器按顶点序号算位置：第 t 个三角形在格子
 *         (t%1024, t/1024)，格子宽 1920/1024、高 1080/1024 像素，三个顶点为格子原点
 *         加 (0,0)、(1.5,0)、(0,1.0) 像素；1,048,576 个三角形一次绘制
 *         （3,145,728 个顶点），像素着色器输出绿。读数 Mtri/s = K×1,048,576 ÷ GPU 秒。
 *   draws 20,000 次绘制，第 i 次画格子 (i%240, (i/240)%135) 处 8×8 像素的方块，
 *         颜色 (i&255, (i>>8)&255, 85, 255)，每次经各 API "每次绘制换常量"的通常做法
 *         传入。读数 kdraws/s = 20,000 ÷ CPU 秒，另记 GPU 毫秒。
 *
 * 计时：每个场景先以 K = 1 试跑一次，按 GPU 时间用 bench_calibrate_k 把 K 调到
 * 单次提交约 target_ms；随后正式测 reps 次，读数取中位数，离散度 = (最大 - 最小) ÷
 * 中位数。GPU 时间戳不可用时退回 CPU 时间，输出行写 timer=cpu。
 *
 * 本文件只包含 static inline 函数与 static const 表：用到的留在程序里，没用的不
 * 产生"未使用函数"的告警。程序输出为英文，经 ssh 传回不乱码。
 */
#ifndef BENCH_COMMON_H
#define BENCH_COMMON_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 场景的工作量、校准或核对有任何改动时加 1：不同版本的读数不能比，比对脚本按它拒绝。 */
#define BENCH_VERSION "1"
#define BENCH_W 1920
#define BENCH_H 1080
#define TEX_SIZE 1024
#define ALU_ITERS 256
#define GEOM_TRIS 1048576
#define GEOM_CELLS 1024
#define DRAWS_COUNT 20000
#define DRAWS_CELL 8
#define DRAWS_COLS 240
#define DRAWS_ROWS 135

/* fill 的像素要叠这么多层才到收敛值；K 小于它时场景表不适用 */
#define BENCH_FILL_MIN_K 16
/* 正式测量的次数上限：bench_median_spread 在栈上排这么多项 */
#define BENCH_MAX_REPS 64
/* 未给出的序号参数（-a、-d） */
#define BENCH_UNSET 0xffffffffu

/* 退出码，四个程序相同；与 vkperf 取相同的含义与取值 */
enum {
   BENCH_EXIT_OK = 0,
   BENCH_EXIT_FAIL = 1,
   BENCH_EXIT_SETUP = 2,
   BENCH_EXIT_NO_ADAPTER = 6,
   BENCH_EXIT_USAGE = 64
};

/* 场景编号：数组下标与 bit 位都用它，次序固定 */
enum {
   BENCH_SCENE_FILL = 0,
   BENCH_SCENE_TEX,
   BENCH_SCENE_ALU,
   BENCH_SCENE_GEOM,
   BENCH_SCENE_DRAWS,
   BENCH_SCENE_COUNT
};
#define BENCH_SCENE_BIT(s) (1u << (unsigned)(s))

static const char *const bench_scene_names[BENCH_SCENE_COUNT] = {
   "fill", "tex", "alu", "geom", "draws"
};

/* 一个核对点：渲染目标坐标与期望的 8 位 RGBA */
struct bench_pixel {
   int x;
   int y;
   unsigned char rgba[4];
};

/* 期望像素表：每通道允许差 tolerance，表只在该场景的 K 不小于 min_k 时成立 */
struct bench_expect {
   const struct bench_pixel *pixels;
   int count;
   int tolerance;
   unsigned min_k;
};

/* fill 逐层混合 8 位量化后在第 8 层收敛，下表是 K ≥ 16 时的值 */
static const struct bench_pixel bench_fill_pixels[] = {
   {    0,   0, {  63, 127, 191, 255 } },
   {  960, 540, {  63, 127, 191, 255 } }
};
static const struct bench_pixel bench_tex_pixels[] = {
   {    0,   0, {   1,   1,   0, 255 } },
   {  255,   0, { 128,   1,  64, 255 } },
   { 1023, 1023, { 128, 128, 128, 255 } },
   {  960, 540, { 193,  29, 119, 255 } },
   { 1919, 1079, { 128,  56, 224, 255 } }
};
static const struct bench_pixel bench_alu_pixels[] = {
   {    0,   0, { 128,  64, 191, 255 } },
   {  960, 540, { 128,  64, 191, 255 } },
   { 1919, 1079, { 128,  64, 191, 255 } }
};
static const struct bench_pixel bench_geom_pixels[] = {
   {    0,    0, {   0, 255,   0, 255 } },
   { 1918, 1079, {   0, 255,   0, 255 } }
};
static const struct bench_pixel bench_draws_pixels[] = {
   {   0,   0, {  0,   0,  85, 255 } },
   { 632, 664, { 31,  78,  85, 255 } }
};
static const struct bench_expect bench_expects[BENCH_SCENE_COUNT] = {
   { bench_fill_pixels,  2, 2, BENCH_FILL_MIN_K },
   { bench_tex_pixels,   5, 1, 1 },
   { bench_alu_pixels,   3, 1, 1 },
   { bench_geom_pixels,  2, 0, 1 },
   { bench_draws_pixels, 2, 0, 1 }
};

/* 场景名；编号越界时返回 "?"，调用方据此写原因 */
static inline const char *
bench_scene_name(int scene)
{
   return scene >= 0 && scene < BENCH_SCENE_COUNT ? bench_scene_names[scene] : "?";
}

/* 场景表要求的最小 K。按校准得的 K 小于它时提到它：读数按 K 与时间换算，
   与 K 的大小无关，核对因此仍然有效 */
static inline unsigned
bench_scene_min_k(int scene)
{
   return scene >= 0 && scene < BENCH_SCENE_COUNT ? bench_expects[scene].min_k : 1u;
}

/* 1024×1024 R8G8B8A8_UNORM 纹理的内容：纹素 (x,y) = (x&255, y&255,
   ((x>>2)^(y>>2))&255, 255)。纹理程序按它填上传数据，四个程序填出的字节相同 */
static inline void
bench_texel(int x, int y, unsigned char out[4])
{
   out[0] = (unsigned char)(x & 255);
   out[1] = (unsigned char)(y & 255);
   out[2] = (unsigned char)(((x >> 2) ^ (y >> 2)) & 255);
   out[3] = 255;
}

/* draws 场景第 i 次绘制的方块颜色与位置：格子 (i%240, (i/240)%135)，每格 8×8 像素，
   颜色 (i&255, (i>>8)&255, 85, 255)。i 越界时按 0 处理 */
static inline void
bench_draw_color(unsigned i, unsigned char out[4])
{
   out[0] = (unsigned char)(i & 255u);
   out[1] = (unsigned char)((i >> 8) & 255u);
   out[2] = 85;
   out[3] = 255;
}

/* draws 的方块颜色按 0..1 的浮点给出：四个程序的常量写法不同（常量缓冲、根常量、
   推送常量、glUniform4f），取值必须一致 */
static inline void
bench_draw_color_f(unsigned i, float out[4])
{
   out[0] = (float)(i & 255u) / 255.0f;
   out[1] = (float)((i >> 8) & 255u) / 255.0f;
   out[2] = 85.0f / 255.0f;
   out[3] = 1.0f;
}

/* draws 场景第 i 次绘制的方块左上角像素坐标。第 i 个方块按三角带画四个顶点，
   依次是 (x,y)、(x+8,y)、(x,y+8)、(x+8,y+8) 像素，顶点坐标直接是像素坐标 */
static inline void
bench_draw_origin(unsigned i, int *x, int *y)
{
   *x = (int)((i % DRAWS_COLS) * DRAWS_CELL);
   *y = (int)(((i / DRAWS_COLS) % DRAWS_ROWS) * DRAWS_CELL);
}

/* 按试跑的时间换算循环次数：结果为 K，不小于 1、取整。first_ms 为 0（计时不可用）时
   返回 1，由调用方在输出行与日志里写原因。取整向下，因此 K×first_ms 不超过
   target_ms，也就在它的 5 倍以内：试跑太短时不至于一次跳进 GPU 超时检测 */
static inline unsigned
bench_calibrate_k(double first_ms, double target_ms)
{
   double k;

   if (!(first_ms > 0.0) || !(target_ms > 0.0))
      return 1;
   k = target_ms / first_ms;
   if (k < 1.0)
      return 1;              /* 试跑已超过目标时间 */
   return (unsigned)k;
}

/* 中位数与离散度：spread = (最大 - 最小) ÷ 中位数，中位数为 0 时离散度记 0。
   次数超过 BENCH_MAX_REPS 时只用前 BENCH_MAX_REPS 项 */
static inline void
bench_median_spread(const double *v, int n, double *median, double *spread)
{
   double s[BENCH_MAX_REPS];
   int m = n > BENCH_MAX_REPS ? BENCH_MAX_REPS : n;
   int i;
   int j;

   if (m <= 0) {
      *median = 0.0;
      *spread = 0.0;
      return;
   }
   for (i = 0; i < m; i++)
      s[i] = v[i];
   /* 插入排序：项数最多 64，直接写比调用 qsort 清楚 */
   for (i = 1; i < m; i++) {
      const double t = s[i];
      for (j = i; j > 0 && s[j - 1] > t; j--)
         s[j] = s[j - 1];
      s[j] = t;
   }
   *median = (m & 1) ? s[m / 2] : 0.5 * (s[m / 2 - 1] + s[m / 2]);
   *spread = *median > 0.0 ? (s[m - 1] - s[0]) / *median : 0.0;
}

/* 读回一个像素：返回 0 表示读到了，非 0 表示这个点读失败（记为不符） */
typedef int (*bench_read_pixel_fn)(void *ctx, int x, int y, unsigned char out[4]);

/* 第一个不符的点：期望值取自场景表，got 是读回的值 */
struct bench_fail {
   int x;
   int y;
   unsigned char got[4];
   unsigned char want[4];
};

/* 逐点比期望，返回 0 = 通过，1 = 第一个不符的点已写进 *bad，2 = 表在当前 K 下
   不适用（fill 要 K ≥ BENCH_FILL_MIN_K 层才到收敛值）。调用方收到 2 时按通过处理，
   并在日志里写一行原因；收到 1 时按不符处理，该场景计失败 */
static inline int
bench_check(int scene, unsigned k, bench_read_pixel_fn read, void *ctx, struct bench_fail *bad)
{
   const struct bench_expect *e;
   int i;

   if (scene < 0 || scene >= BENCH_SCENE_COUNT)
      return 1;
   e = &bench_expects[scene];
   if (k < e->min_k)
      return 2;
   for (i = 0; i < e->count; i++) {
      unsigned char got[4] = { 0, 0, 0, 0 };
      int c;

      if (read(ctx, e->pixels[i].x, e->pixels[i].y, got) != 0) {
         got[0] = got[1] = got[2] = got[3] = 0;
      }
      for (c = 0; c < 4; c++) {
         const int d = (int)got[c] - (int)e->pixels[i].rgba[c];
         if (d > e->tolerance || -d > e->tolerance) {
            if (bad != NULL) {
               int j;
               bad->x = e->pixels[i].x;
               bad->y = e->pixels[i].y;
               for (j = 0; j < 4; j++) {
                  bad->got[j] = got[j];
                  bad->want[j] = e->pixels[i].rgba[j];
               }
            }
            return 1;
         }
      }
   }
   return 0;
}

/* BENCH-INFO 行：开头一行，device 用引号、厂商号与设备号用 4 位十六进制，
   timer 写 gpu 或 cpu（GPU 时间戳不可用时后者） */
static inline void
bench_print_info(const char *api, const char *device, unsigned vendor_id, unsigned device_id, int gpu_timer)
{
   printf("BENCH-INFO api=%s version=%s device=\"%s\" vendor=0x%04x device_id=0x%04x timer=%s\n",
          api, BENCH_VERSION, device, vendor_id & 0xffffu, device_id & 0xffffu, gpu_timer ? "gpu" : "cpu");
}

/* 计量部分：每个场景行的前半段（不含核对结果）。三个输出函数共用 */
static inline void
bench_print_measure(const char *api, const char *scene, double value, const char *unit,
                    double gpu_ms, double cpu_ms, unsigned k, unsigned reps, double spread)
{
   printf("BENCH api=%s scene=%s value=%.4f unit=%s gpu_ms=%.3f cpu_ms=%.3f k=%u reps=%u spread=%.4f",
          api, scene, value, unit, gpu_ms, cpu_ms, k, reps, spread);
}

/* 核对通过的场景行 */
static inline void
bench_print_scene(const char *api, const char *scene, double value, const char *unit,
                  double gpu_ms, double cpu_ms, unsigned k, unsigned reps, double spread)
{
   bench_print_measure(api, scene, value, unit, gpu_ms, cpu_ms, k, reps, spread);
   printf(" check=pass\n");
}

/* 核对不符的场景行：写出第一个不符的点，读回值与期望值各四个通道 */
static inline void
bench_print_fail(const char *api, const char *scene, double value, const char *unit,
                 double gpu_ms, double cpu_ms, unsigned k, unsigned reps, double spread,
                 int x, int y, const unsigned char got[4], const unsigned char want[4])
{
   bench_print_measure(api, scene, value, unit, gpu_ms, cpu_ms, k, reps, spread);
   printf(" check=fail at=%d,%d got=%u,%u,%u,%u want=%u,%u,%u,%u\n", x, y,
          (unsigned)got[0], (unsigned)got[1], (unsigned)got[2], (unsigned)got[3],
          (unsigned)want[0], (unsigned)want[1], (unsigned)want[2], (unsigned)want[3]);
}

/* API 调用失败时的行：写出调用名与返回值，该场景计失败 */
static inline void
bench_print_error(const char *api, const char *scene, const char *call, const char *status)
{
   printf("BENCH api=%s scene=%s FAILED %s %s\n", api, scene, call, status);
}

/* 末行 */
static inline void
bench_print_summary(unsigned pass, unsigned fail, const char *api, const char *device)
{
   printf("RESULT summary pass=%u fail=%u api=%s device=\"%s\"\n", pass, fail, api, device);
}

/* 用法：apiflags 是各 API 自己的参数说明（D3D 两个程序与 Vulkan 程序不同） */
static inline void
bench_usage(const char *prog, const char *apiflags)
{
   printf("usage: %s [-s fill,tex,alu,geom,draws] [-T <ms>] [-r <reps>]%s [-h]\n", prog, apiflags);
}

/* 参数：四个程序相同的部分放在这里，各 API 自己的参数由程序取出后使用。
   -a 是 DXGI 适配器序号、-d 是 Vulkan 设备序号，未给时都是 BENCH_UNSET */
struct bench_args {
   unsigned scenes;      /* 场景位掩码，缺省全部 */
   unsigned target_ms;   /* 单次提交的目标时间，缺省 200 */
   unsigned reps;        /* 正式测量的次数，缺省 5 */
   unsigned adapter;     /* -a */
   unsigned device;      /* -d */
   int warp;             /* -warp：D3D 两个程序用 WARP */
   int have_luid;        /* -luid 给了 */
   uint64_t luid;        /* -luid <高>:<低> */
   int help;             /* -h */
};

/* 解析一个无符号数（十进制或 0x 十六进制），整串都要是数字 */
static inline int
bench_parse_uint(const char *s, unsigned *out)
{
   char *end = NULL;
   unsigned long v;

   if (s == NULL || *s == '\0')
      return 0;
   v = strtoul(s, &end, 0);
   if (end == s || *end != '\0' || v > 0xffffffffUL)
      return 0;
   *out = (unsigned)v;
   return 1;
}

/* 解析 <高>:<低> 形式的 LUID，两段都是 32 位。LUID 平时按十六进制写出（板上抓到的是
   `0:97d3`），所以一段先按十进制或 0x 前缀解析，不成就按十六进制解析 */
static inline int
bench_parse_luid_part(const char *s, unsigned *out)
{
   char *end = NULL;
   unsigned long v;

   if (s == NULL || *s == '\0')
      return 0;
   v = strtoul(s, &end, 0);
   if (end != s && *end == '\0' && v <= 0xffffffffUL) {
      *out = (unsigned)v;
      return 1;
   }
   end = NULL;
   v = strtoul(s, &end, 16);
   if (end != s && *end == '\0' && v <= 0xffffffffUL) {
      *out = (unsigned)v;
      return 1;
   }
   return 0;
}

static inline int
bench_parse_luid(const char *s, uint64_t *out)
{
   char buf[64];
   char *colon;
   unsigned hi = 0;
   unsigned lo = 0;
   size_t n;

   if (s == NULL)
      return 0;
   n = strlen(s);
   if (n == 0 || n >= sizeof(buf))
      return 0;
   memcpy(buf, s, n + 1);
   colon = strchr(buf, ':');
   if (colon == NULL)
      return 0;
   *colon = '\0';
   if (!bench_parse_luid_part(buf, &hi) || !bench_parse_luid_part(colon + 1, &lo))
      return 0;
   *out = ((uint64_t)hi << 32) | (uint64_t)lo;
   return 1;
}

/* 把 -s 的列表（逗号或加号分隔）并进场景位掩码。返回 1 = 全部认识；0 = 有不认识的
   名字，那个名字留在 *bad（调用方写进错误行）；-1 = 列表为空或超过 255 字节，
   *bad 写成 "(empty)" 或 "(too long)" */
static inline int
bench_add_scenes(const char *list, unsigned *mask, char *bad, size_t bad_size)
{
   char buf[256];
   char *p;
   size_t n = strlen(list);

   if (n == 0 || n >= sizeof(buf)) {
      if (bad != NULL && bad_size > 0) {
         const char *what = n == 0 ? "(empty)" : "(too long)";
         const size_t len = strlen(what) < bad_size - 1 ? strlen(what) : bad_size - 1;
         memcpy(bad, what, len);
         bad[len] = '\0';
      }
      return -1;
   }
   memcpy(buf, list, n + 1);
   p = buf;
   while (*p != '\0') {
      char *sep = p;
      int s;

      while (*sep != '\0' && *sep != ',' && *sep != '+')
         sep++;
      if (*sep != '\0')
         *sep++ = '\0';
      if (*p != '\0') {
         for (s = 0; s < BENCH_SCENE_COUNT; s++) {
            if (strcmp(p, bench_scene_names[s]) == 0)
               break;
         }
         if (s == BENCH_SCENE_COUNT) {
            if (bad != NULL && bad_size > 0) {
               const size_t len = strlen(p) < bad_size - 1 ? strlen(p) : bad_size - 1;
               memcpy(bad, p, len);
               bad[len] = '\0';
            }
            return 0;
         }
         *mask |= BENCH_SCENE_BIT(s);
      }
      p = sep;
   }
   return 1;
}

/* 解析命令行。返回 0 = 成功（此时 a->help 可能为 1，调用方打印用法后按 0 退出），
   1 = 用法错误（原因已写进 stderr）。不认识的参数、缺值、越界的数值都写出它本身 */
static inline int
bench_parse_args(int argc, char **argv, struct bench_args *a)
{
   int i;

   a->scenes = (BENCH_SCENE_BIT(BENCH_SCENE_COUNT) - 1u);
   a->target_ms = 200;
   a->reps = 5;
   a->adapter = BENCH_UNSET;
   a->device = BENCH_UNSET;
   a->warp = 0;
   a->have_luid = 0;
   a->luid = 0;
   a->help = 0;

   for (i = 1; i < argc; i++) {
      const char *opt = argv[i];
      const char *val = i + 1 < argc ? argv[i + 1] : NULL;
      unsigned v;

      if (strcmp(opt, "-h") == 0 || strcmp(opt, "--help") == 0) {
         a->help = 1;
      } else if (strcmp(opt, "-warp") == 0) {
         a->warp = 1;
      } else if (strcmp(opt, "-s") == 0) {
         char bad[64] = "";
         unsigned mask = 0;
         int r;
         if (val == NULL) {
            fprintf(stderr, "error: option -s needs a scene list\n");
            return 1;
         }
         r = bench_add_scenes(val, &mask, bad, sizeof(bad));
         if (r <= 0) {
            if (r == 0) {
               fprintf(stderr, "error: option -s has unknown scene \"%s\"; known: fill, tex, alu, geom, draws\n", bad);
            } else {
               fprintf(stderr, "error: option -s list is %s; known: fill, tex, alu, geom, draws\n", bad);
            }
            return 1;
         }
         a->scenes = mask;
         i++;
      } else if (strcmp(opt, "-T") == 0) {
         if (!bench_parse_uint(val, &v) || v < 1 || v > 1000) {
            fprintf(stderr, "error: option -T has value \"%s\"; want 1..1000 ms\n", val != NULL ? val : "");
            return 1;
         }
         a->target_ms = v;
         i++;
      } else if (strcmp(opt, "-r") == 0) {
         if (!bench_parse_uint(val, &v) || v < 1 || v > BENCH_MAX_REPS) {
            fprintf(stderr, "error: option -r has value \"%s\"; want 1..%u\n", val != NULL ? val : "",
                    (unsigned)BENCH_MAX_REPS);
            return 1;
         }
         a->reps = v;
         i++;
      } else if (strcmp(opt, "-a") == 0) {
         if (!bench_parse_uint(val, &v)) {
            fprintf(stderr, "error: option -a has value \"%s\"; want an adapter index\n", val != NULL ? val : "");
            return 1;
         }
         a->adapter = v;
         i++;
      } else if (strcmp(opt, "-d") == 0) {
         if (!bench_parse_uint(val, &v)) {
            fprintf(stderr, "error: option -d has value \"%s\"; want a device index\n", val != NULL ? val : "");
            return 1;
         }
         a->device = v;
         i++;
      } else if (strcmp(opt, "-luid") == 0) {
         if (!bench_parse_luid(val, &a->luid)) {
            fprintf(stderr, "error: option -luid has value \"%s\"; want <high>:<low>\n", val != NULL ? val : "");
            return 1;
         }
         a->have_luid = 1;
         i++;
      } else {
         fprintf(stderr, "error: unknown option \"%s\"\n", opt);
         return 1;
      }
   }
   if (a->scenes == 0) {
      fprintf(stderr, "error: option -s selected no scene\n");
      return 1;
   }
   return 0;
}

/* 各编译器的着色器容器表项：入口名、容器全文、字节数。生成的头文件里用这张表，
   程序按入口名取用，不按数组次序 */
struct bench_shader_entry {
   const char *entry;
   const unsigned char *bytes;
   unsigned size;
};

#endif /* BENCH_COMMON_H */
