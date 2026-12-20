/*
 * gpu-win/mesa/tests/castsim/castsim_test.c：计数标记 castmark.h 与旁路探针纯逻辑 castsim_core.h 的电脑单测。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：DSP-MIRA-STACK
 *
 * 覆盖：
 *   - 12 位计数与 CRC-4 的 4096 个取值逐一画出、解出；
 *   - 1920 x 1080 整幅（开发板投屏宿主录到的尺寸）按 BT.709 有限范围换成亮度后解出计数与两块灰阶；
 *   - 640 x 480 整幅缩放 0.5、0.75、1.5 倍（双线性）、JPEG 质量 50（T.81 附录 K 表 K.1 的亮度量化表，
 *     质量 50 即原表；熵编码无损，只模拟 8 x 8 DCT 的量化与反量化），以及缩放后再 JPEG，都解出同一计数；
 *   - 改一格、空白画面、只有实心暗块时解不出或 CRC 不符；误用全范围转换时灰阶判错而标记照样解出；
 *   - 结构化错误行的原文、引号、去重与 ERRSUM；
 *   - 暂存资源映射的判定：开发板实测投屏宿主的 2048 次 DONOTWAIT 映射全部报忙（d3d10umd 日志
 *     ResourceMap #1～#2048 都是 WASSTILLDRAWING），判"永不就绪"；
 *   - 用户态驱动日志的扫描：输入开发板实测的 SharedSync 行与线程栈块行原文，以及用户态驱动现行的 skip 行写法。
 *
 * 只依赖两个纯逻辑头与 C 运行库，不调任何系统接口。失败时退出码 1。
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "castsim_core.h"

static int g_fail;
static int g_pass;

#define CHECK(cond, ...)                                     \
  do {                                                       \
    if (cond) {                                              \
      g_pass++;                                              \
    } else {                                                 \
      g_fail++;                                              \
      printf("FAIL %s:%d: ", __FILE__, __LINE__);            \
      printf(__VA_ARGS__);                                   \
      printf("\n");                                          \
    }                                                        \
  } while (0)

/* ---- 画面与亮度 ------------------------------------------------------------------------------------------------------ */

typedef struct {
  int w, h;
  uint8_t *p; /* 行距 = w */
} plane;

static plane
plane_new(int w, int h)
{
  plane p;
  p.w = w;
  p.h = h;
  p.p = (uint8_t *)calloc((size_t)w * (size_t)h, 1);
  if (!p.p) {
    printf("out of memory (%d x %d)\n", w, h);
    exit(2);
  }
  return p;
}

/* 画一幅 w x h 的标记画面，按参考转换换成亮度 */
static plane
make_luma(int w, int h, unsigned count, uint64_t frame)
{
  uint8_t *bgra = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
  plane y = plane_new(w, h);
  if (!bgra) {
    printf("out of memory (bgra %d x %d)\n", w, h);
    exit(2);
  }
  cmk_draw_full(bgra, (size_t)w * 4u, w, h, count, frame);
  cmk_bgra_to_luma(bgra, (size_t)w * 4u, w, h, y.p, (size_t)w);
  free(bgra);
  return y;
}

/* 双线性缩放，像素中心对齐（与常见的缩放器同一取法） */
static plane
scale_bilinear(plane s, double f)
{
  int w = (int)(s.w * f + 0.5), h = (int)(s.h * f + 0.5);
  plane d = plane_new(w, h);
  int x, y;

  for (y = 0; y < h; y++) {
    double sy = (y + 0.5) / f - 0.5;
    int y0 = (int)floor(sy);
    double fy = sy - y0;
    int y1 = y0 + 1;
    if (y0 < 0) { y0 = 0; fy = 0.0; }
    if (y1 > s.h - 1) y1 = s.h - 1;
    if (y0 > s.h - 1) y0 = s.h - 1;
    for (x = 0; x < w; x++) {
      double sx = (x + 0.5) / f - 0.5;
      int x0 = (int)floor(sx);
      double fx = sx - x0;
      int x1 = x0 + 1;
      double a, b, v;
      if (x0 < 0) { x0 = 0; fx = 0.0; }
      if (x1 > s.w - 1) x1 = s.w - 1;
      if (x0 > s.w - 1) x0 = s.w - 1;
      a = s.p[(size_t)y0 * s.w + x0] * (1.0 - fx) + s.p[(size_t)y0 * s.w + x1] * fx;
      b = s.p[(size_t)y1 * s.w + x0] * (1.0 - fx) + s.p[(size_t)y1 * s.w + x1] * fx;
      v = a * (1.0 - fy) + b * fy;
      d.p[(size_t)y * w + x] = (uint8_t)(v + 0.5);
    }
  }
  return d;
}

/* T.81 附录 K 表 K.1：亮度量化表（质量 50 时原样使用），按行优先 */
static const int kJpegLumaQ[64] = {
  16, 11, 10, 16, 24, 40, 51, 61,
  12, 12, 14, 19, 26, 58, 60, 55,
  14, 13, 16, 24, 40, 57, 69, 56,
  14, 17, 22, 29, 51, 87, 80, 62,
  18, 22, 37, 56, 68, 109, 103, 77,
  24, 35, 55, 64, 81, 104, 113, 92,
  49, 64, 78, 87, 103, 121, 120, 101,
  72, 92, 95, 98, 112, 100, 103, 99,
};

/* 8 x 8 块就地做 DCT、按质量 50 量化与反量化、再逆变换（T.81 A.3.3 的定义式，可分离计算）。
 * 画面右下不满 8 的部分按边缘像素延伸，与编码器的做法相同。 */
static void
jpeg_q50(plane *img)
{
  static double c[8][8];
  static int init;
  int bx, by, u, v, x, y;

  if (!init) {
    for (u = 0; u < 8; u++) {
      for (x = 0; x < 8; x++) {
        double cu = u ? 1.0 : sqrt(0.5);
        c[u][x] = 0.5 * cu * cos((2 * x + 1) * u * 3.14159265358979323846 / 16.0);
      }
    }
    init = 1;
  }
  for (by = 0; by < img->h; by += 8) {
    for (bx = 0; bx < img->w; bx += 8) {
      double blk[8][8], tmp[8][8], co[8][8];
      for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
          int sx = bx + x < img->w ? bx + x : img->w - 1;
          int sy = by + y < img->h ? by + y : img->h - 1;
          blk[y][x] = (double)img->p[(size_t)sy * img->w + sx] - 128.0;
        }
      }
      /* 正变换：先行后列 */
      for (y = 0; y < 8; y++) {
        for (u = 0; u < 8; u++) {
          double s = 0.0;
          for (x = 0; x < 8; x++) s += c[u][x] * blk[y][x];
          tmp[y][u] = s;
        }
      }
      for (u = 0; u < 8; u++) {
        for (v = 0; v < 8; v++) {
          double s = 0.0;
          for (y = 0; y < 8; y++) s += c[v][y] * tmp[y][u];
          /* 量化与反量化 */
          co[v][u] = floor(s / kJpegLumaQ[v * 8 + u] + 0.5) * kJpegLumaQ[v * 8 + u];
        }
      }
      /* 逆变换 */
      for (v = 0; v < 8; v++) {
        for (x = 0; x < 8; x++) {
          double s = 0.0;
          for (u = 0; u < 8; u++) s += c[u][x] * co[v][u];
          tmp[v][x] = s;
        }
      }
      for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
          double s = 0.0;
          int px = bx + x, py = by + y;
          for (v = 0; v < 8; v++) s += c[v][y] * tmp[v][x];
          s += 128.0;
          if (px >= img->w || py >= img->h) continue;
          img->p[(size_t)py * img->w + px] = (uint8_t)(s < 0.0 ? 0 : s > 255.0 ? 255 : (int)(s + 0.5));
        }
      }
    }
  }
}

static void
expect_count(plane y, unsigned count, const char *what)
{
  cmk_read r;
  int ok = cmk_decode(y.p, (size_t)y.w, y.w, y.h, &r);
  CHECK(ok && r.count == count, "%s: want count %u, got found=%d ok=%d count=%u bits=0x%04X margin=%.1f", what,
        count, r.found, r.ok, r.count, r.bits, r.margin);
  if (ok) {
    /* 灰阶块：缩放与 JPEG 之后块心的均值仍在容差以内 */
    CHECK(fabs(r.patch[0] - cmk_patch_expect_y(0)) <= CSC_PATCH_TOL &&
              fabs(r.patch[1] - cmk_patch_expect_y(1)) <= CSC_PATCH_TOL,
          "%s: patches %.2f/%.2f, want %.2f/%.2f +-%.0f", what, r.patch[0], r.patch[1], cmk_patch_expect_y(0),
          cmk_patch_expect_y(1), CSC_PATCH_TOL);
    CHECK(r.margin > 40.0, "%s: cell margin %.1f is too close to the threshold", what, r.margin);
  }
}

static void
test_crc_all_counts(void)
{
  unsigned c, bad = 0;
  /* 4096 个计数各画一次 256 x 192 的最小画面再解出 */
  for (c = 0; c <= CMK_COUNT_MASK; c++) {
    plane y = make_luma(CMK_MIN_WIDTH, CMK_MIN_HEIGHT, c, c);
    cmk_read r;
    if (!cmk_decode(y.p, (size_t)y.w, y.w, y.h, &r) || r.count != c) {
      if (bad++ < 4) {
        printf("count %u decoded as %u (found=%d ok=%d)\n", c, r.count, r.found, r.ok);
      }
    }
    free(y.p);
  }
  CHECK(bad == 0, "%u of 4096 counts did not round-trip", bad);
  /* CRC-4 的已知值：0 的校验为 0；位改一位校验一定变 */
  CHECK(cmk_crc4(0) == 0, "crc4(0) = %u", cmk_crc4(0));
  for (c = 0; c < CMK_COUNT_BITS; c++) {
    CHECK(cmk_crc4(1u << c) != 0, "crc4 of a single bit %u is 0", c);
  }
}

static void
test_board_size(void)
{
  /* 开发板实测：投屏宿主的源与 NV12 都是 1920 x 1080 */
  plane y = make_luma(1920, 1080, 0x5A3, 77);
  cmk_read r;
  expect_count(y, 0x5A3, "1920x1080 x1");
  /* 1 倍时两块灰阶取整后正好是 30 与 218 */
  (void)cmk_decode(y.p, 1920, 1920, 1080, &r);
  CHECK(r.patch[0] == 30.0 && r.patch[1] == 218.0, "x1 patches %.2f/%.2f, want 30/218", r.patch[0], r.patch[1]);
  free(y.p);
}

static void
test_scale_and_jpeg(void)
{
  static const unsigned counts[] = { 0u, 1u, 0x555u, 0xAAAu, 1234u, 4095u };
  static const double scales[] = { 0.5, 0.75, 1.5 };
  size_t i, k;
  char what[96];

  for (i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
    plane y = make_luma(640, 480, counts[i], 3u * i);
    expect_count(y, counts[i], "640x480 x1");
    for (k = 0; k < sizeof(scales) / sizeof(scales[0]); k++) {
      plane s = scale_bilinear(y, scales[k]);
      snprintf(what, sizeof(what), "640x480 scale %.2f count %u", scales[k], counts[i]);
      expect_count(s, counts[i], what);
      jpeg_q50(&s);
      snprintf(what, sizeof(what), "640x480 scale %.2f + jpeg q50 count %u", scales[k], counts[i]);
      expect_count(s, counts[i], what);
      free(s.p);
    }
    jpeg_q50(&y);
    snprintf(what, sizeof(what), "640x480 jpeg q50 count %u", counts[i]);
    expect_count(y, counts[i], what);
    free(y.p);
  }
}

static void
test_negative(void)
{
  plane y = make_luma(640, 480, 0x123, 0);
  plane blank = plane_new(640, 480);
  cmk_read r;
  int ok;
  cmk_rect cell;

  /* 改一格（第 0 格，计数最高位）：框照样找到，CRC 不符 */
  cell = cmk_unit_rect(CMK_U_QUIET + CMK_U_CELL0, CMK_U_QUIET + CMK_U_CELL0, CMK_U_QUIET + CMK_U_CELL0 + CMK_U_CELL,
                       CMK_U_QUIET + CMK_U_CELL0 + CMK_U_CELL);
  {
    int xx, yy;
    uint8_t v = y.p[(size_t)(cell.y0 + 4) * 640 + cell.x0 + 4] < 126 ? 235 : 16;
    for (yy = cell.y0; yy < cell.y1; yy++)
      for (xx = cell.x0; xx < cell.x1; xx++) y.p[(size_t)yy * 640 + xx] = v;
  }
  ok = cmk_decode(y.p, 640, 640, 480, &r);
  CHECK(!ok && r.found && !r.ok, "one flipped cell: want found=1 ok=0, got found=%d ok=%d", r.found, r.ok);

  /* 空白（全 180）：找不到框 */
  memset(blank.p, 180, (size_t)640 * 480);
  ok = cmk_decode(blank.p, 640, 640, 480, &r);
  CHECK(!ok && !r.found, "blank: want found=0, got found=%d", r.found);

  /* 只有实心暗块（与灰阶块同样大小、更大的各一块）：空心核对拦下，不认成定位框 */
  {
    int xx, yy;
    for (yy = 40; yy < 72; yy++)
      for (xx = 40; xx < 72; xx++) blank.p[(size_t)yy * 640 + xx] = 30;
    for (yy = 100; yy < 196; yy++)
      for (xx = 100; xx < 196; xx++) blank.p[(size_t)yy * 640 + xx] = 16;
  }
  ok = cmk_decode(blank.p, 640, 640, 480, &r);
  CHECK(!ok && !r.found, "solid dark blocks: want found=0, got found=%d", r.found);
  free(y.p);
  free(blank.p);
}

/* 误用全范围（Y = 0.2126R + 0.7152G + 0.0722B，不压到 16～235）：标记仍解出，灰阶判错 */
static void
test_full_range_is_caught(void)
{
  int w = 640, h = 480, i, j;
  uint8_t *bgra = (uint8_t *)malloc((size_t)w * h * 4u);
  plane y = plane_new(w, h);
  uint8_t *uv = (uint8_t *)malloc((size_t)w * h / 2u);
  csc_frame_check fc;

  if (!bgra || !uv) {
    exit(2);
  }
  cmk_draw_full(bgra, (size_t)w * 4u, w, h, 42u, 0);
  for (j = 0; j < h; j++) {
    for (i = 0; i < w; i++) {
      const uint8_t *px = bgra + ((size_t)j * w + i) * 4u;
      double v = 0.2126 * px[2] + 0.7152 * px[1] + 0.0722 * px[0];
      y.p[(size_t)j * w + i] = (uint8_t)(v + 0.5);
    }
  }
  memset(uv, 128, (size_t)w * h / 2u);
  (void)csc_check_nv12(y.p, (size_t)w, uv, (size_t)w, w, h, &fc);
  CHECK(fc.marker_ok && fc.count == 42u && !fc.patch_ok,
        "full-range luma: want marker ok and patches rejected, got marker=%d count=%u patch_ok=%d y=%.1f/%.1f",
        fc.marker_ok, fc.count, fc.patch_ok, fc.y[0], fc.y[1]);

  /* 同一幅按有限范围换：两项都对 */
  cmk_bgra_to_luma(bgra, (size_t)w * 4u, w, h, y.p, (size_t)w);
  CHECK(csc_check_nv12(y.p, (size_t)w, uv, (size_t)w, w, h, &fc) && fc.count == 42u,
        "limited-range luma: want ok, got marker=%d patch_ok=%d y=%.1f/%.1f cb=%.1f", fc.marker_ok, fc.patch_ok,
        fc.y[0], fc.y[1], fc.cb[0]);
  /* 色度偏了（例如 Cb、Cr 次序或范围错）：灰阶判错 */
  memset(uv, 100, (size_t)w * h / 2u);
  CHECK(!csc_check_nv12(y.p, (size_t)w, uv, (size_t)w, w, h, &fc) && fc.marker_ok && !fc.patch_ok,
        "chroma 100: want patches rejected, got patch_ok=%d", fc.patch_ok);
  free(bgra);
  free(uv);
  free(y.p);
}

/* ---- 错误行 ---------------------------------------------------------------------------------------------------------- */

typedef struct {
  char text[4096];
  int lines;
} sink_buf;

static void
sink_to_buf(void *user, const char *line)
{
  sink_buf *b = (sink_buf *)user;
  size_t n = strlen(b->text);
  snprintf(b->text + n, sizeof(b->text) - n, "%s\n", line);
  b->lines++;
}

static void
test_error_lines(void)
{
  sink_buf b;
  pe_log l;
  char rc[48];

  memset(&b, 0, sizeof(b));
  pe_init(&l, "castsim", sink_to_buf, &b);
  /* 开发板实测：2048 次 DONOTWAIT 映射全部报忙 */
  CHECK(pe_err(&l, "map", "staging-nv12", "DONOTWAIT", "ready<=2000ms", "busy(2048/2048)",
               pe_rc(rc, sizeof(rc), 0x887A000Au, "DXGI_ERROR_WAS_STILL_DRAWING"), CSC_MAP_DEADLINE_BASIS,
               "fmt=NV12,1920x1080,bind=0x0,misc=0x0") == 1,
        "first ERR not written");
  CHECK(pe_err(&l, "map", "staging-nv12", "DONOTWAIT", "ready<=2000ms", "busy(9/9)", NULL, NULL, NULL) == 0,
        "repeated ERR written");
  CHECK(pe_err(&l, "map", "staging-nv12", "content", "count=7", "count=6", NULL, NULL, NULL) == 1,
        "different field not written");
  CHECK(pe_env(&l, "adapter", "dxgi", "RK3588", "present", "absent", "adapters=3") == 1, "ENV not written");
  CHECK(pe_skip(&l, "encode", "mft", "hardware-encoder", ">=1", "0", NULL) == 1, "SKIP not written");
  pe_errsum(&l);
  CHECK(strcmp(b.text,
               "ERR castsim case=map obj=staging-nv12 field=DONOTWAIT want=\"ready<=2000ms\" got=busy(2048/2048) "
               "rc=0x887A000A(DXGI_ERROR_WAS_STILL_DRAWING) "
               "basis=\"submit-to-complete-p90=264ms,max-job=266ms(board)\" "
               "ctx=\"fmt=NV12,1920x1080,bind=0x0,misc=0x0\"\n"
               "ERR castsim case=map obj=staging-nv12 field=content want=\"count=7\" got=\"count=6\"\n"
               "ENV castsim case=adapter obj=dxgi field=RK3588 want=present got=absent ctx=\"adapters=3\"\n"
               "SKIP castsim case=encode obj=mft field=hardware-encoder want=\">=1\" got=0\n"
               "ERRSUM castsim err=2 env=1 skip=1 repeats=1\n") == 0,
        "error lines differ:\n%s", b.text);

  /* 值的写法：空写 -，含空格与引号加引号并转义 */
  {
    char v[64];
    CHECK(strcmp(pe_value(v, sizeof(v), NULL), "-") == 0, "NULL -> %s", v);
    CHECK(strcmp(pe_value(v, sizeof(v), ""), "-") == 0, "empty -> %s", v);
    CHECK(strcmp(pe_value(v, sizeof(v), "a b"), "\"a b\"") == 0, "space -> %s", v);
    CHECK(strcmp(pe_value(v, sizeof(v), "say \"hi\""), "\"say \\\"hi\\\"\"") == 0, "quote -> %s", v);
    CHECK(strcmp(pe_value(v, sizeof(v), "absent"), "absent") == 0, "plain -> %s", v);
  }
  /* 并入子进程的计数 */
  pe_add_counts(&l, 1, 0, 2, 3);
  memset(&b, 0, sizeof(b));
  pe_errsum(&l);
  CHECK(strcmp(b.text, "ERRSUM castsim err=3 env=1 skip=3 repeats=4\n") == 0, "errsum after add: %s", b.text);
}

/* ---- 映射判定 -------------------------------------------------------------------------------------------------------- */

static void
test_map_judge(void)
{
  csc_map_stats s;
  int i, crossed = 0;

  /* 开发板实测：投屏宿主 2048 次 DONOTWAIT 映射全部报忙（ResourceMap #1～#2048），一次都没映射成功 */
  memset(&s, 0, sizeof(s));
  for (i = 0; i < 2048; i++) {
    (void)csc_map_try(&s, 1, 1.0);
  }
  CHECK(csc_map_judge(&s) == CSC_MAP_NEVER && s.busy == 2048 && s.longest_run == 2048,
        "board 2048/2048 busy: want never-ready, got %s busy=%u run=%u", csc_map_verdict_name(csc_map_judge(&s)),
        s.busy, s.longest_run);

  /* 探针的走法：每拍 16 ms 试一次，过了截止改用阻塞映射。每一帧都要走到阻塞映射（宿主只出第一帧时的情形）：判"永不就绪" */
  memset(&s, 0, sizeof(s));
  for (i = 1; i <= 200 && !crossed; i++) {
    crossed = csc_map_try(&s, 1, 16.0 * i);
  }
  CHECK(crossed && i - 1 == 126, "deadline crossed at try %d (want 126 at 16 ms per try)", i - 1);
  csc_map_after_block(&s, 1, 2100.0);
  CHECK(csc_map_judge(&s) == CSC_MAP_NEVER, "every frame through the blocking map: want never-ready, got %s",
        csc_map_verdict_name(csc_map_judge(&s)));

  /* 正常：多数一次就绪，偶有忙两三拍 */
  memset(&s, 0, sizeof(s));
  for (i = 0; i < 600; i++) {
    if (i % 50 == 0) {
      (void)csc_map_try(&s, 1, 16.0);
      (void)csc_map_try(&s, 1, 32.0);
      (void)csc_map_try(&s, 0, 48.0);
    } else {
      (void)csc_map_try(&s, 0, 16.0);
    }
  }
  CHECK(csc_map_judge(&s) == CSC_MAP_OK && s.ok == 600 && s.busy == 24 && s.longest_run == 2 && s.longest_ms == 48.0,
        "normal: got %s ok=%u busy=%u run=%u ms=%.0f", csc_map_verdict_name(csc_map_judge(&s)), s.ok, s.busy,
        s.longest_run, s.longest_ms);

  /* 正常帧之间有一帧超时：判超时 */
  (void)csc_map_try(&s, 1, 2500.0);
  csc_map_after_block(&s, 1, 2600.0);
  CHECK(csc_map_judge(&s) == CSC_MAP_TIMEOUT, "one late frame: want timeout, got %s",
        csc_map_verdict_name(csc_map_judge(&s)));
  memset(&s, 0, sizeof(s));
  CHECK(csc_map_judge(&s) == CSC_MAP_NONE, "no tries: want none");
}

/* ---- 日志扫描 -------------------------------------------------------------------------------------------------------- */

static void
test_umd_scan(void)
{
  /* 开发板实测（投屏宿主只出第一帧时的 d3d10umd 日志原文）：线程栈块两行、ResourceMap 屏障三行、日志另有的 CopyEntry 与
   * ResourceMap 忙行（不计入） */
  static const char board[] =
      "MESA: info: panfrost: batch #1: thread local storage block created: 1584 bytes per thread requested, batch stack "
      "1584 bytes per thread, 79691776 bytes in all (0x4c00000); #1 of this kind\r\n"
      "MESA: info: panfrost: batch #2: thread local storage block created: 1600 bytes per thread requested, batch stack "
      "1600 bytes per thread, 79691776 bytes in all (0x4c00000); #2 of this kind\r\n"
      "CopyEntry #1: ResourceCopyRegion dst=0000020DF47FCAB0 alloc=0x80000540 sub=0 at=(0,0,0) 1920x1080x1 "
      "PIPE_FORMAT_R8_UNORM | src=0000020DF4AE17B0 alloc=0x40001fc0 sub=0 box=whole 1920x1080x1 PIPE_FORMAT_R8_UNORM\r\n"
      "SharedSync #1 (ResourceMap): hAllocation=0x80000540 barrier on group=1 fence=0x40002340 value=1 -> ret=-138 "
      "wait=7.271 ms (ctx vm point=9 completed=5) | n=1 blocked(>=0.5ms)=0 timeouts=1 errors=0 nosys=0 max=0.000 ms\r\n"
      "ResourceMap #1: DONOTWAIT and the resource is still in use (shared barrier not yet satisfied), reporting "
      "DXGI_DDI_ERR_WASSTILLDRAWING\r\n"
      "SharedSync #1024 (ResourceMap): hAllocation=0x80000540 barrier on group=1 fence=0x40002340 value=1024 -> "
      "ret=-138 wait=0.958 ms (ctx vm point=875 completed=871) | n=1024 blocked(>=0.5ms)=0 timeouts=1024 errors=0 "
      "nosys=0 max=0.000 ms\r\n"
      "MESA: info: panfrost: batch #1282: thread local storage block created: 1600 bytes per thread requested, batch "
      "stack 1600 bytes per thread, 79691776 bytes in all (0x4c00000); #1280 of this kind\r\n";
  /* 现行的写法（mesa 树 SharedSync.cpp 的两个格式串）：本进程自建的 NV12 暂存资源记 skip，打开来的共享资源
   * 照常屏障并带 opened=1。取值按开发板实测的暂存资源（hAllocation=0x80000540，bind 0、misc 0）填。 */
  static const char fixed[] =
      "SharedSync skip #1 (ResourceMap): hAllocation=0x80000540 MiscFlags=0x0 BindFlags=0x0 opened=0: created by this "
      "process without MISC_SHARED/SHARED_KEYEDMUTEX/BIND_PRESENT, not shared across processes; no context barrier, the "
      "access waits on this resource's own GPU work\n"
      "SharedSync #1 (ResourceUpdateSubResourceUP): hAllocation=0x40002b40 MiscFlags=0x2 BindFlags=0x28 opened=1 "
      "barrier on group=1 fence=0x40002340 value=1 -> ret=0 wait=0.120 ms (ctx vm point=3 completed=3) | n=1 "
      "blocked(>=0.5ms)=0 timeouts=0 errors=0 nosys=0 max=0.120 ms\n"
      "=== log capped at 1048576 bytes\n";
  csc_umd_scan s;

  csc_umd_init(&s);
  csc_umd_text(&s, board, sizeof(board) - 1);
  CHECK(s.lines == 7, "board lines %u", s.lines);
  CHECK(s.barrier_map == 2 && s.barrier_update == 0 && s.skip_map == 0 && s.timeouts_max == 1024,
        "board: barrier_map=%u update=%u skip=%u timeouts=%u", s.barrier_map, s.barrier_update, s.skip_map,
        s.timeouts_max);
  CHECK(s.barrier_opened == 0, "board: opened=%u (the old format has no opened field)", s.barrier_opened);
  CHECK(s.tls_created == 3 && s.tls_large == 3 && s.tls_kind_max == 1280 && s.tls_per_thread_max == 1600,
        "board tls: created=%u large=%u kind=%u per_thread=%u", s.tls_created, s.tls_large, s.tls_kind_max,
        s.tls_per_thread_max);
  CHECK(strncmp(s.first_barrier_map, "SharedSync #1 (ResourceMap): hAllocation=0x80000540", 51) == 0,
        "first barrier line: %s", s.first_barrier_map);

  csc_umd_init(&s);
  csc_umd_text(&s, fixed, sizeof(fixed) - 1);
  CHECK(s.skip_map == 1 && s.barrier_map == 0 && s.barrier_update == 1 && s.barrier_opened == 1 && s.capped == 1,
        "fixed: skip_map=%u barrier_map=%u update=%u opened=%u capped=%u", s.skip_map, s.barrier_map,
        s.barrier_update, s.barrier_opened, s.capped);

  /* 似是而非的行不计入 */
  csc_umd_init(&s);
  csc_umd_line(&s, "SharedSync stats: n=3");
  csc_umd_line(&s, "SharedSync #x (ResourceMap): bad");
  csc_umd_line(&s, "PresentSync #1: hContext=0000 group=1 vm fence=0x1");
  CHECK(s.barrier_map == 0 && s.skip_map == 0, "lookalike lines counted: %u/%u", s.barrier_map, s.skip_map);
}

static void
test_size(void)
{
  int w = 0, h = 0;
  CHECK(!csc_fix_size(&w, &h) && w == 1920 && h == 1080, "default size %dx%d", w, h);
  w = 1366; h = 767;
  CHECK(!csc_fix_size(&w, &h) && w == 1366 && h == 766, "odd height %dx%d", w, h);
  w = 100; h = 100;
  CHECK(!csc_fix_size(&w, &h) && w == CMK_MIN_WIDTH && h == CMK_MIN_HEIGHT, "small %dx%d", w, h);
  w = 3840; h = 2160;
  CHECK(csc_fix_size(&w, &h) && w == 3840 && h == 2160, "4k %dx%d", w, h);
  /* 慢移方块在两端折返，不出画面 */
  CHECK(cmk_square_x(0, 256) == 0 && cmk_square_x(112, 256) == 224 && cmk_square_x(113, 256) == 222,
        "square x %d %d %d", cmk_square_x(0, 256), cmk_square_x(112, 256), cmk_square_x(113, 256));
  /* 计数每 500 ms 加 1，12 位回绕 */
  CHECK(cmk_count_at_ms(0) == 0 && cmk_count_at_ms(499) == 0 && cmk_count_at_ms(500) == 1 &&
            cmk_count_at_ms(4096ull * 500u) == 0,
        "count at ms");
}

/* ---- 视频处理核对的节拍 ---------------------------------------------------------------------------------------------- */

/* 开发板实测：castsim -seconds 10 只跑了 27 帧（STAT 行 t_ms=1243 时 3 帧、10245 时 27 帧，约每 370 ms 一帧），按帧号
 * "第 30、90…帧"的节拍一次都没做，vpblt 判 FAIL（blt=0）。按时间的节拍在同样的帧间隔下 10 s 做 9 次以上；
 * 60 帧每秒时约每秒一次。 */
static void
test_vp_cadence(void)
{
  double next = CSC_VP_FIRST_MS;
  unsigned due = 0, old = 0, f;

  for (f = 0; f < 27u; f++) {
    const double now = (double)f * 10245.0 / 27.0;
    due += (unsigned)csc_vp_due(now, &next);
    old += (f % 60u == 30u) ? 1u : 0u;
  }
  CHECK(old == 0u && due >= 9u, "board cadence (27 frames in 10 s): old rule %u, time rule %u (want 0 and >= 9)", old,
        due);

  next = CSC_VP_FIRST_MS;
  due = 0;
  for (f = 0; f < 600u; f++) due += (unsigned)csc_vp_due((double)f * 1000.0 / 60.0, &next);
  CHECK(due >= 9u && due <= 10u, "60 fps for 10 s: time rule %u (want 9..10, about one a second)", due);

  next = CSC_VP_FIRST_MS;
  CHECK(!csc_vp_due(499.9, &next) && csc_vp_due(500.0, &next) && next == 1500.0 && !csc_vp_due(1499.0, &next),
        "first at %.0f ms, then every %.0f ms (next=%.1f)", CSC_VP_FIRST_MS, CSC_VP_PERIOD_MS, next);
}

int
main(void)
{
  test_crc_all_counts();
  test_board_size();
  test_scale_and_jpeg();
  test_negative();
  test_full_range_is_caught();
  test_error_lines();
  test_map_judge();
  test_umd_scan();
  test_size();
  test_vp_cadence();
  printf("castsim_test: %s (pass=%d fail=%d)\n", g_fail ? "FAIL" : "PASS", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
