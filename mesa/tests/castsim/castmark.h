/*
 * gpu-win/mesa/tests/castsim/castmark.h：投屏计数标记 castmark 的画法与解法（纯函数）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：DSP-MIRA-STACK（画面内容与安全核对见 docs/display/miracast/inbox-stack/testing.md）
 *
 * 用途：投屏链路上的每一帧带一个能从像素里读回的计数，取帧、转换、映射、编码与解码之后照样读得出来，
 * 读出的计数与写入时的计数相比，就知道这一帧是不是该来的那一帧、有没有停在旧帧上。另带两块固定灰阶
 * 核色彩转换的范围，一块慢移的小方块让每一帧都与上一帧不同（编码器与取帧不能把它当成重复帧略过）。
 *
 * 画面（以 1 倍尺寸的像素计，单位 u = CMK_UNIT_PX = 4 像素，标记原点在 (16, 16)）：
 *   - 底色 RGB 192 灰。
 *   - 标记 28u x 28u：外圈 2u 白色静区，里面 24u x 24u 的定位框（2u 黑框、2u 白隙），框内 4 x 4 格，
 *     每格 4u（16 像素），4 x 4 格合计 64 x 64 像素。格子按行优先排，前 12 格是计数的 12 位（高位在前），
 *     后 4 格是这 12 位的 CRC-4（多项式 x^4 + x + 1，初值 0）。位 1 画黑（RGB 0），位 0 画白（RGB 255）。
 *   - 两块 8u x 8u 灰阶：标记右侧 x 30u～38u，上一块 y 2u～10u 为 RGB 16，下一块 y 16u～24u 为 RGB 235。
 *     BT.709 有限范围的亮度分别是 29.74 与 217.82（取整 30 与 218）；转换误用全范围时读成 16 与 235，
 *     两者相差 14 与 17 个码值。
 *   - 慢移方块 8u x 8u（32 像素）白色，y 30u～38u，每帧右移 2 像素，到右端折返。
 *   - 计数每 CMK_PERIOD_MS（500 ms）加 1，12 位回绕（34 分钟一圈）。
 *   画面只画在离屏表面上，不上屏。
 *
 * 解法：只看亮度平面。先在左上 640 x 640 以内逐行找定位框的上边（这一行最长的暗段不短于 24 像素），
 * 由暗段长度得出水平单位，再沿左框竖向量出框高得出竖直单位；核对框是空心的（左右两条框的内侧白隙为亮），
 * 实心的暗块（例如 RGB 16 的灰阶块）因此不会被认成定位框。然后按比例取 16 个格子中心各半格见方的均值，
 * 低于门限 CMK_THRESHOLD 的是 1，核 CRC。缩放（0.5～1.5 倍）、JPEG 与 H.264 的噪声只改变边缘与均值的
 * 小幅偏差，格心半格见方的均值离门限远（黑 16、白 235、门限 126）。
 *
 * 本文件只吃普通数据（像素缓冲与尺寸），不调任何系统接口；电脑单测 castsim_test.c 与探针 castsim.c 共用。
 */
#ifndef GPUWIN_CASTMARK_H
#define GPUWIN_CASTMARK_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* 1 倍尺寸下一个单位的像素数，与标记原点 */
#define CMK_UNIT_PX       4
#define CMK_ORIGIN_PX     16

/* 标记内各段的单位数 */
#define CMK_U_QUIET       2  /* 外圈白色静区 */
#define CMK_U_RING        2  /* 定位框的黑框宽 */
#define CMK_U_GAP         2  /* 黑框内侧的白隙宽 */
#define CMK_U_CELL        4  /* 一格的边长 */
#define CMK_CELLS         4  /* 每行、每列格数 */
#define CMK_U_FRAME       (2 * CMK_U_RING + 2 * CMK_U_GAP + CMK_CELLS * CMK_U_CELL) /* 定位框外沿边长 24u */
#define CMK_U_MARK        (CMK_U_FRAME + 2 * CMK_U_QUIET)                           /* 标记边长 28u */
#define CMK_U_CELL0       (CMK_U_RING + CMK_U_GAP)                                  /* 第一格离框外沿 4u */

/* 两块灰阶与慢移方块（相对标记原点，单位 u） */
#define CMK_U_PATCH_X     30
#define CMK_U_PATCH       8
#define CMK_U_PATCH0_Y    2
#define CMK_U_PATCH1_Y    16
#define CMK_U_SQUARE_Y    30
#define CMK_U_SQUARE      8
#define CMK_SQUARE_STEP   2  /* 慢移方块每帧右移的像素数 */

/* 画面要求的最小尺寸：标记、灰阶与慢移方块都在画面以内，四周再留 16 像素 */
#define CMK_MIN_WIDTH     256
#define CMK_MIN_HEIGHT    192

/* 各处的 RGB 值（R = G = B） */
#define CMK_RGB_BG        192u
#define CMK_RGB_BLACK     0u
#define CMK_RGB_WHITE     255u
#define CMK_RGB_PATCH0    16u
#define CMK_RGB_PATCH1    235u
#define CMK_RGB_SQUARE    255u

/* 计数：每 500 ms 加 1，12 位 */
#define CMK_PERIOD_MS     500u
#define CMK_COUNT_BITS    12u
#define CMK_COUNT_MASK    0xFFFu

/* 亮度门限：黑 16 与白 235 的中点取整（BT.709 有限范围） */
#define CMK_THRESHOLD     126.0

/* 定位框的上边：这一行最长的暗段至少这么长（0.5 倍时框宽 48 像素） */
#define CMK_MIN_RUN       24
/* 搜索范围：左上 640 x 640 以内（1.5 倍时标记右下角在 (192, 192)） */
#define CMK_SEARCH_MAX    640

/* 解出的结果 */
typedef struct {
  int found;            /* 找到定位框 */
  int ok;               /* CRC 相符 */
  unsigned count;       /* 前 12 位的计数（ok 为 0 时也写出读到的值） */
  unsigned bits;        /* 16 格的原始位，第 0 格在最高位 */
  double x0, y0;        /* 定位框外沿的左上角（像素） */
  double u, v;          /* 水平、竖直单位（像素） */
  double margin;        /* 16 格均值到门限的最小距离（码值） */
  double patch[2];      /* 两块灰阶的亮度均值；没找到框时为 -1 */
} cmk_read;

/* 计数在 ms 毫秒时的值 */
static inline unsigned
cmk_count_at_ms(uint64_t ms)
{
  return (unsigned)((ms / CMK_PERIOD_MS) & CMK_COUNT_MASK);
}

/* 12 位计数的 CRC-4（多项式 x^4 + x + 1，初值 0，高位先入） */
static inline unsigned
cmk_crc4(unsigned count)
{
  unsigned crc = 0u;
  int i;

  for (i = (int)CMK_COUNT_BITS - 1; i >= 0; i--) {
    unsigned in = (count >> i) & 1u;
    unsigned top = (crc >> 3) & 1u;
    crc = (crc << 1) & 0xFu;
    if (top ^ in) {
      crc ^= 0x3u;
    }
  }
  return crc;
}

/* 16 格的位：前 12 格是计数，后 4 格是 CRC-4；第 0 格在最高位 */
static inline unsigned
cmk_bits(unsigned count)
{
  count &= CMK_COUNT_MASK;
  return (count << 4) | cmk_crc4(count);
}

/* BT.709 有限范围的亮度与色度（R、G、B 为 0～255 的全范围值），返回未取整的码值 */
static inline void
cmk_bt709_limited(double r, double g, double b, double *y, double *cb, double *cr)
{
  double yn = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0;
  if (y) {
    *y = 16.0 + 219.0 * yn;
  }
  if (cb) {
    *cb = 128.0 + 224.0 * ((b / 255.0) - yn) / 1.8556;
  }
  if (cr) {
    *cr = 128.0 + 224.0 * ((r / 255.0) - yn) / 1.5748;
  }
}

/* 灰阶块的期望亮度（取整前） */
static inline double
cmk_patch_expect_y(int which)
{
  double y = 0.0;
  double v = which ? (double)CMK_RGB_PATCH1 : (double)CMK_RGB_PATCH0;
  cmk_bt709_limited(v, v, v, &y, NULL, NULL);
  return y;
}

/* 慢移方块第 frame 帧的左边 x（画面宽 width），在 [0, width - 32] 之间来回 */
static inline int
cmk_square_x(uint64_t frame, int width)
{
  int span = width - CMK_U_SQUARE * CMK_UNIT_PX;
  uint64_t pos, period;

  if (span <= 0) {
    return 0;
  }
  period = 2u * (uint64_t)span;
  pos = (frame * CMK_SQUARE_STEP) % period;
  return (int)(pos <= (uint64_t)span ? pos : period - pos);
}

/* 一个矩形（像素，左上含、右下不含） */
typedef struct {
  int x0, y0, x1, y1;
} cmk_rect;

/* 相对标记原点的单位矩形换成像素矩形 */
static inline cmk_rect
cmk_unit_rect(int ux0, int uy0, int ux1, int uy1)
{
  cmk_rect r;
  r.x0 = CMK_ORIGIN_PX + ux0 * CMK_UNIT_PX;
  r.y0 = CMK_ORIGIN_PX + uy0 * CMK_UNIT_PX;
  r.x1 = CMK_ORIGIN_PX + ux1 * CMK_UNIT_PX;
  r.y1 = CMK_ORIGIN_PX + uy1 * CMK_UNIT_PX;
  return r;
}

/* 标记（含静区）的像素矩形：每帧要重画的区域之一 */
static inline cmk_rect
cmk_mark_rect(void)
{
  return cmk_unit_rect(0, 0, CMK_U_MARK, CMK_U_MARK);
}

/* 慢移方块所在的整行带（宽为整个画面）：每帧要重画的另一区域 */
static inline cmk_rect
cmk_square_band(int width)
{
  cmk_rect r = cmk_unit_rect(0, CMK_U_SQUARE_Y, 0, CMK_U_SQUARE_Y + CMK_U_SQUARE);
  r.x0 = 0;
  r.x1 = width;
  return r;
}

/* 灰阶块 which（0 = RGB 16，1 = RGB 235）的像素矩形 */
static inline cmk_rect
cmk_patch_rect(int which)
{
  int uy = which ? CMK_U_PATCH1_Y : CMK_U_PATCH0_Y;
  return cmk_unit_rect(CMK_U_PATCH_X, uy, CMK_U_PATCH_X + CMK_U_PATCH, uy + CMK_U_PATCH);
}

/* 在 BGRA 缓冲里填一个矩形（裁到画面以内） */
static inline void
cmk_fill_bgra(uint8_t *p, size_t pitch, int width, int height, cmk_rect r, unsigned v)
{
  int x, y;

  if (r.x0 < 0) r.x0 = 0;
  if (r.y0 < 0) r.y0 = 0;
  if (r.x1 > width) r.x1 = width;
  if (r.y1 > height) r.y1 = height;
  for (y = r.y0; y < r.y1; y++) {
    uint8_t *row = p + (size_t)y * pitch;
    for (x = r.x0; x < r.x1; x++) {
      row[4 * x + 0] = (uint8_t)v;
      row[4 * x + 1] = (uint8_t)v;
      row[4 * x + 2] = (uint8_t)v;
      row[4 * x + 3] = 255u;
    }
  }
}

/* 画标记与慢移方块（每帧变的部分）：先把标记矩形与方块行带铺成底色，再画框、格子与方块。
 * 灰阶块不变，只在 cmk_draw_full 里画一次。 */
static inline void
cmk_draw_dynamic(uint8_t *p, size_t pitch, int width, int height, unsigned count, uint64_t frame)
{
  unsigned bits = cmk_bits(count);
  cmk_rect band = cmk_square_band(width);
  int i, sx;

  /* 静区与白隙：整块标记先铺白，再画黑框 */
  cmk_fill_bgra(p, pitch, width, height, cmk_mark_rect(), CMK_RGB_WHITE);
  cmk_fill_bgra(p, pitch, width, height,
                cmk_unit_rect(CMK_U_QUIET, CMK_U_QUIET, CMK_U_QUIET + CMK_U_FRAME, CMK_U_QUIET + CMK_U_FRAME),
                CMK_RGB_BLACK);
  cmk_fill_bgra(p, pitch, width, height,
                cmk_unit_rect(CMK_U_QUIET + CMK_U_RING, CMK_U_QUIET + CMK_U_RING,
                              CMK_U_QUIET + CMK_U_FRAME - CMK_U_RING, CMK_U_QUIET + CMK_U_FRAME - CMK_U_RING),
                CMK_RGB_WHITE);
  for (i = 0; i < CMK_CELLS * CMK_CELLS; i++) {
    int r = i / CMK_CELLS, c = i % CMK_CELLS;
    int ux = CMK_U_QUIET + CMK_U_CELL0 + c * CMK_U_CELL;
    int uy = CMK_U_QUIET + CMK_U_CELL0 + r * CMK_U_CELL;
    unsigned bit = (bits >> (15 - i)) & 1u;
    cmk_fill_bgra(p, pitch, width, height, cmk_unit_rect(ux, uy, ux + CMK_U_CELL, uy + CMK_U_CELL),
                  bit ? CMK_RGB_BLACK : CMK_RGB_WHITE);
  }
  /* 慢移方块 */
  cmk_fill_bgra(p, pitch, width, height, band, CMK_RGB_BG);
  sx = cmk_square_x(frame, width);
  band.x0 = sx;
  band.x1 = sx + CMK_U_SQUARE * CMK_UNIT_PX;
  cmk_fill_bgra(p, pitch, width, height, band, CMK_RGB_SQUARE);
}

/* 画整幅：底色、两块灰阶，再画每帧变的部分 */
static inline void
cmk_draw_full(uint8_t *p, size_t pitch, int width, int height, unsigned count, uint64_t frame)
{
  cmk_rect all = { 0, 0, width, height };
  cmk_fill_bgra(p, pitch, width, height, all, CMK_RGB_BG);
  cmk_fill_bgra(p, pitch, width, height, cmk_patch_rect(0), CMK_RGB_PATCH0);
  cmk_fill_bgra(p, pitch, width, height, cmk_patch_rect(1), CMK_RGB_PATCH1);
  cmk_draw_dynamic(p, pitch, width, height, count, frame);
}

/* BGRA 换成 BT.709 有限范围的亮度平面（参考转换，四舍五入）：单测用它代替 GPU 的转换 */
static inline void
cmk_bgra_to_luma(const uint8_t *p, size_t pitch, int width, int height, uint8_t *y, size_t ypitch)
{
  int i, j;

  for (j = 0; j < height; j++) {
    const uint8_t *row = p + (size_t)j * pitch;
    for (i = 0; i < width; i++) {
      double v = 0.0;
      cmk_bt709_limited(row[4 * i + 2], row[4 * i + 1], row[4 * i + 0], &v, NULL, NULL);
      y[(size_t)j * ypitch + (size_t)i] = (uint8_t)(v + 0.5);
    }
  }
}

/* 取 (fx, fy) 为中心、半宽 hx、半高 hy 的矩形里像素的均值（裁到画面以内）；矩形为空时返回 -1 */
static inline double
cmk_mean(const uint8_t *y, size_t pitch, int width, int height, double fx, double fy, double hx, double hy)
{
  int x0 = (int)floor(fx - hx + 0.5), x1 = (int)floor(fx + hx + 0.5);
  int y0 = (int)floor(fy - hy + 0.5), y1 = (int)floor(fy + hy + 0.5);
  double sum = 0.0;
  long n = 0;
  int i, j;

  if (x1 <= x0) x1 = x0 + 1;
  if (y1 <= y0) y1 = y0 + 1;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > width) x1 = width;
  if (y1 > height) y1 = height;
  for (j = y0; j < y1; j++) {
    for (i = x0; i < x1; i++) {
      sum += y[(size_t)j * pitch + (size_t)i];
      n++;
    }
  }
  return n ? sum / (double)n : -1.0;
}

static inline int
cmk_dark(const uint8_t *y, size_t pitch, int x, int yy)
{
  return (double)y[(size_t)yy * pitch + (size_t)x] < CMK_THRESHOLD;
}

/* 在亮度平面上找定位框并读出计数。返回 1 表示找到框且 CRC 相符。 */
static inline int
cmk_decode(const uint8_t *y, size_t pitch, int width, int height, cmk_read *out)
{
  int xmax = width < CMK_SEARCH_MAX ? width : CMK_SEARCH_MAX;
  int ymax = height < CMK_SEARCH_MAX ? height : CMK_SEARCH_MAX;
  int row;

  memset(out, 0, sizeof(*out));
  out->patch[0] = out->patch[1] = -1.0;
  for (row = 0; row < ymax; row++) {
    int x, best = 0, bestx = 0, run = 0;
    double u, v, mid;
    int cx, vl;

    /* 这一行最长的暗段 */
    for (x = 0; x < xmax; x++) {
      if (cmk_dark(y, pitch, x, row)) {
        if (++run > best) {
          best = run;
          bestx = x - run + 1;
        }
      } else {
        run = 0;
      }
    }
    if (best < CMK_MIN_RUN) {
      continue;
    }
    u = (double)best / CMK_U_FRAME;
    /* 沿左框中线往下量框高 */
    cx = bestx + (int)(u * CMK_U_RING / 2.0);
    for (vl = 0; row + vl < height && cmk_dark(y, pitch, cx, row + vl); vl++) {
    }
    if (vl * 2 < best || vl > best * 2) {
      continue;
    }
    v = (double)vl / CMK_U_FRAME;
    mid = row + v * CMK_U_FRAME / 2.0;
    /* 空心：左右两条框暗、其内侧白隙亮；上下两条框暗、其内侧白隙亮 */
    if (cmk_mean(y, pitch, width, height, bestx + u * CMK_U_RING / 2.0, mid, u / 2.0, v) >= CMK_THRESHOLD ||
        cmk_mean(y, pitch, width, height, bestx + u * (CMK_U_RING + CMK_U_GAP / 2.0), mid, u / 2.0, v) < CMK_THRESHOLD ||
        cmk_mean(y, pitch, width, height, bestx + u * (CMK_U_FRAME - CMK_U_RING / 2.0), mid, u / 2.0, v) >= CMK_THRESHOLD ||
        cmk_mean(y, pitch, width, height, bestx + u * (CMK_U_FRAME - CMK_U_RING - CMK_U_GAP / 2.0), mid, u / 2.0, v) <
            CMK_THRESHOLD ||
        cmk_mean(y, pitch, width, height, bestx + u * CMK_U_FRAME / 2.0, row + v * (CMK_U_RING + CMK_U_GAP / 2.0),
                 u, v / 2.0) < CMK_THRESHOLD) {
      continue;
    }
    out->found = 1;
    out->x0 = bestx;
    out->y0 = row;
    out->u = u;
    out->v = v;
    out->margin = 1e9;
    {
      int i;
      unsigned bits = 0u;
      for (i = 0; i < CMK_CELLS * CMK_CELLS; i++) {
        int r = i / CMK_CELLS, c = i % CMK_CELLS;
        double fx = bestx + u * (CMK_U_CELL0 + c * CMK_U_CELL + CMK_U_CELL / 2.0);
        double fy = row + v * (CMK_U_CELL0 + r * CMK_U_CELL + CMK_U_CELL / 2.0);
        double m = cmk_mean(y, pitch, width, height, fx, fy, u * CMK_U_CELL / 4.0, v * CMK_U_CELL / 4.0);
        double d = fabs(m - CMK_THRESHOLD);
        bits = (bits << 1) | (m < CMK_THRESHOLD ? 1u : 0u);
        if (d < out->margin) {
          out->margin = d;
        }
      }
      out->bits = bits;
      out->count = (bits >> 4) & CMK_COUNT_MASK;
      out->ok = (cmk_crc4(out->count) == (bits & 0xFu));
    }
    /* 两块灰阶：相对框外沿的位置（灰阶块的单位数减去静区），取块心 4u 见方的均值 */
    {
      int k;
      for (k = 0; k < 2; k++) {
        double py = (k ? CMK_U_PATCH1_Y : CMK_U_PATCH0_Y) - CMK_U_QUIET + CMK_U_PATCH / 2.0;
        double px = CMK_U_PATCH_X - CMK_U_QUIET + CMK_U_PATCH / 2.0;
        out->patch[k] = cmk_mean(y, pitch, width, height, bestx + u * px, row + v * py, u * 2.0, v * 2.0);
      }
    }
    return out->ok;
  }
  return 0;
}

#endif /* GPUWIN_CASTMARK_H */
