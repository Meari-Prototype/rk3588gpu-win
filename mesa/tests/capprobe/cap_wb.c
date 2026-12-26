/*
 * gpu-win/mesa/tests/capprobe/cap_wb.c：画面回读方式（-method wb）的判读纯函数与 Escape 0xE10 的运行。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：DSP-SCAN-WB
 *
 * 写回通道（VOP2 的 writeback）把叠加之后的画面写进驱动预留的 8 MiB 缓冲，经管理级 + Level 2 的
 * Escape 0xE10 交给本程序：校准 x 缩放极性 → 取一帧 → 分块读出 → （全部帧之后）释放。判读规则见
 * cap_wb.h；驱动一侧的流程与寄存器见 docs/display/scanout/writeback/。
 * 显示器到端口：按 -display 取到的 GDI 设备名，经 QueryDisplayConfig 的活动路径找到同名源，路径的
 * 适配器 LUID 用来打开适配器，目标号即端口号（`driver/dispout_calc.h` 的 `RKG_DISP_TGT_COUNT`
 * 与 `RKG_DISP_TGT_DP`：目标号也是子设备 UID，0、1 是两个 HDMI 口、2 是 DP；`driver/dispout_state.h`
 * 的 `RKG_DISP_VRR_TARGETS` 同样按目标号索引端口）。
 * 本方式不开窗口、不画任何东西；屏上的内容由被截的场景程序决定。
 *
 * 程序输出全部是英文；本文件的注释是中文。
 */
#include <windows.h>
#include <winternl.h> /* NTSTATUS（d3dkmthk.h 用它但不定义） */
#include <d3dkmthk.h>
#include <dxgi.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "cap_wb.h"

/* ---- 判读纯函数 ------------------------------------------------------------------------------------- */

static int64_t
wb_floor_div (int64_t a, int64_t b)
{
   if (a >= 0) {
      return a / b;
   }
   return -(((-a) + b - 1) / b);
}

static int64_t
wb_ceil_div (int64_t a, int64_t b)
{
   if (a >= 0) {
      return (a + b - 1) / b;
   }
   return -((-a) / b);
}

int
cap_wb_map_region (int32_t mon_x, int32_t mon_y, uint32_t mon_w, uint32_t mon_h, uint32_t out_w,
                   uint32_t out_h, const cap_region *in, cap_wb_map *out, const char **why)
{
   int64_t x0;
   int64_t x1;
   int64_t y0;
   int64_t y1;

   if (why == NULL) {
      return 0;
   }
   *why = "none";
   if (out == NULL || in == NULL) {
      *why = "the region output or input is null";
      return 0;
   }
   out->x = 0;
   out->y = 0;
   out->w = 0;
   out->h = 0;
   if (mon_w == 0u || mon_h == 0u || out_w == 0u || out_h == 0u || in->w <= 0 || in->h <= 0) {
      *why = "the desktop or output size is zero, or the region is empty";
      return 0;
   }
   /* 起边向上取整、终边向下取整（向内收），结果落在 [0, 输出宽高] 内 */
   x0 = wb_ceil_div((int64_t)((int64_t)in->x - (int64_t)mon_x) * (int64_t)out_w, (int64_t)mon_w);
   x1 = wb_floor_div((int64_t)((int64_t)in->x + (int64_t)in->w - (int64_t)mon_x) * (int64_t)out_w,
                     (int64_t)mon_w);
   y0 = wb_ceil_div((int64_t)((int64_t)in->y - (int64_t)mon_y) * (int64_t)out_h, (int64_t)mon_h);
   y1 = wb_floor_div((int64_t)((int64_t)in->y + (int64_t)in->h - (int64_t)mon_y) * (int64_t)out_h,
                     (int64_t)mon_h);
   if (x0 < 0) {
      x0 = 0;
   }
   if (y0 < 0) {
      y0 = 0;
   }
   if (x1 > (int64_t)out_w) {
      x1 = (int64_t)out_w;
   }
   if (y1 > (int64_t)out_h) {
      y1 = (int64_t)out_h;
   }
   if (x1 <= x0 || y1 <= y0) {
      *why = "the region maps to an empty rectangle in the writeback output";
      return 0;
   }
   out->x = (int32_t)x0;
   out->y = (int32_t)y0;
   out->w = (int32_t)(x1 - x0);
   out->h = (int32_t)(y1 - y0);
   return 1;
}

static int
wb_is_block_pixel (const uint8_t *p)
{
   const int b = p[0];
   const int g = p[1];
   const int r = p[2];

   return abs(r - CAP_BLOCK_R) <= CAP_BLOCK_TOL && abs(g - CAP_BLOCK_G) <= CAP_BLOCK_TOL &&
          abs(b - CAP_BLOCK_B) <= CAP_BLOCK_TOL;
}

int
cap_wb_scene_rows (const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                   const cap_block *b, double *worst)
{
   int64_t rx0;
   int64_t ry0;
   int64_t rx1;
   int64_t ry1;
   double low = 1.0;

   if (worst != NULL) {
      *worst = 0.0;
   }
   if (bgra == NULL || r == NULL || b == NULL || w == 0u || h == 0u || b->w <= 0 || b->h <= 0 ||
       pitch < w * 4u) {
      return 0;
   }
   rx0 = r->x;
   ry0 = r->y;
   rx1 = (int64_t)r->x + r->w;
   ry1 = (int64_t)r->y + r->h;
   if (rx0 < 0) {
      rx0 = 0;
   }
   if (ry0 < 0) {
      ry0 = 0;
   }
   if (rx1 > (int64_t)w) {
      rx1 = (int64_t)w;
   }
   if (ry1 > (int64_t)h) {
      ry1 = (int64_t)h;
   }
   for (int64_t y = b->y; y < (int64_t)b->y + b->h; y++) {
      int64_t x0 = b->x;
      int64_t x1 = (int64_t)b->x + b->w;
      uint32_t run = 0u;
      uint32_t width;

      if (y < ry0 || y >= ry1) {
         continue;
      }
      if (x0 < rx0) {
         x0 = rx0;
      }
      if (x1 > rx1) {
         x1 = rx1;
      }
      width = (uint32_t)(x1 - x0);
      if (x1 <= x0) {
         return 0;
      }
      for (int64_t x = x0; x < x1; x++) {
         const uint8_t *p = bgra + (size_t)y * (size_t)pitch + (size_t)x * 4u;
         if (wb_is_block_pixel(p)) {
            run++;
         }
      }
      {
         const double frac = (double)run / (double)width;
         if (frac < low) {
            low = frac;
         }
         if (frac < CAP_APP_BG_FRAC) {
            if (worst != NULL) {
               *worst = frac;
            }
            return 0;
         }
      }
   }
   if (worst != NULL) {
      *worst = low;
   }
   return 1;
}

int
cap_wb_center_ok (const cap_region *r, const cap_block *b, int32_t tol)
{
   int32_t bx;
   int32_t by;
   int32_t rx;
   int32_t ry;

   if (r == NULL || b == NULL || r->w <= 0 || r->h <= 0 || b->w <= 0 || b->h <= 0) {
      return 0;
   }
   bx = b->x + (b->w - 1) / 2;
   by = b->y + (b->h - 1) / 2;
   rx = r->x + (r->w - 1) / 2;
   ry = r->y + (r->h - 1) / 2;
   return abs(bx - rx) <= tol && abs(by - ry) <= tol;
}

int
cap_wb_motion_verdict (const int32_t *xs, const int32_t *ys, uint32_t n, int32_t center_x, int32_t center_y,
                       int32_t tol, int32_t *dir, int32_t *stop_dx, int32_t *stop_dy, const char **why)
{
   int32_t d = 0;
   int found = 0;

   if (why == NULL) {
      return 0;
   }
   *why = "none";
   if (dir != NULL) {
      *dir = 0;
   }
   if (stop_dx != NULL) {
      *stop_dx = 0;
   }
   if (stop_dy != NULL) {
      *stop_dy = 0;
   }
   if (xs == NULL || ys == NULL) {
      *why = "the sequence is empty";
      return 0;
   }
   if (n < 3u) {
      *why = "too few frames for a moving and a still segment";
      return 0;
   }
   for (uint32_t i = 0; i < n; i++) {
      if (xs[i] < 0 || ys[i] < 0) {
         *why = "a frame has no block";
         return 0;
      }
   }
   for (uint32_t i = 0; i + 1u < n; i++) {
      if (xs[i + 1u] != xs[i]) {
         d = (xs[i + 1u] > xs[i]) ? 1 : -1;
         found = 1;
         break;
      }
   }
   if (!found) {
      *why = "the block never moved";
      return 0;
   }
   if (dir != NULL) {
      *dir = d;
   }
   for (uint32_t i = 0; i + 1u < n; i++) {
      const int32_t dx = xs[i + 1u] - xs[i];
      if (dx != 0 && ((dx > 0) ? 1 : -1) != d) {
         *why = "the block changed direction";
         return 0;
      }
   }
   if (stop_dx != NULL) {
      *stop_dx = xs[n - 1u] - xs[n - 2u];
   }
   if (stop_dy != NULL) {
      *stop_dy = ys[n - 1u] - ys[n - 2u];
   }
   if (xs[n - 1u] != xs[n - 2u] || ys[n - 1u] != ys[n - 2u]) {
      *why = "the block was still moving at the end";
      return 0;
   }
   if (tol >= 0 && (abs(xs[n - 1u] - center_x) > tol || abs(ys[n - 1u] - center_y) > tol)) {
      *why = "the last frame is not centered";
      return 0;
   }
   return 1;
}

int
cap_wb_frame_size_ok (uint32_t out_w, uint32_t out_h, uint32_t stride, uint32_t bytes)
{
   const uint64_t max_bytes = (uint64_t)RKG_DISP_WB_MAX_WIDTH * (uint64_t)RKG_DISP_WB_MAX_HEIGHT *
                              (uint64_t)RKG_DISP_WB_BYTES_PER_PIXEL;

   if (out_w == 0u || out_h == 0u || out_w > RKG_DISP_WB_MAX_WIDTH || out_h > RKG_DISP_WB_MAX_HEIGHT) {
      return 0;
   }
   if (stride != out_w * RKG_DISP_WB_BYTES_PER_PIXEL) {
      return 0;
   }
   return (uint64_t)bytes == (uint64_t)stride * (uint64_t)out_h && (uint64_t)bytes <= max_bytes;
}

/* HDR10 的期望 8 位值：10 位 PQ 码 × 255 / 1023 */
static double
wb_hdr10_expected (uint32_t code)
{
   return (double)code * 255.0 / 1023.0;
}

static int
wb_hdr10_level_pixel (const uint8_t *p, uint32_t code)
{
   const double e = wb_hdr10_expected(code);
   const double b = (double)p[0];
   const double g = (double)p[1];
   const double r = (double)p[2];

   return r >= e - (double)CAP_BG_TOL && r <= e + (double)CAP_BG_TOL && g >= e - (double)CAP_BG_TOL &&
          g <= e + (double)CAP_BG_TOL && b >= e - (double)CAP_BG_TOL && b <= e + (double)CAP_BG_TOL;
}

int
cap_wb_hdr10_judge (const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                    uint32_t desk_w, uint32_t desk_h, uint32_t out_w, uint32_t out_h, cap_wb_hdr10 *res,
                    const char **why)
{
   static const uint32_t codes[CAP_WB_HDR10_LEVELS] = { CAP_WB_HDR10_PQ_BG, CAP_WB_HDR10_PQ_1, CAP_WB_HDR10_PQ_2,
                                                        CAP_WB_HDR10_PQ_3, CAP_WB_HDR10_PQ_4 };
   int64_t rx0;
   int64_t ry0;
   int64_t rx1;
   int64_t ry1;
   int64_t bx0[CAP_WB_HDR10_LEVELS];
   int64_t by0[CAP_WB_HDR10_LEVELS];
   int64_t bx1[CAP_WB_HDR10_LEVELS];
   int64_t by1[CAP_WB_HDR10_LEVELS];
   uint32_t count[CAP_WB_HDR10_LEVELS];
   uint64_t sum[CAP_WB_HDR10_LEVELS];
   uint64_t total;
   uint64_t boxes = 0u;
   double side_x;
   double side_y;

   if (why == NULL) {
      return 0;
   }
   *why = "none";
   if (res == NULL) {
      *why = "the result output is null";
      return 0;
   }
   memset(res, 0, sizeof(*res));
   if (bgra == NULL || r == NULL || w == 0u || h == 0u || pitch < w * 4u || desk_w == 0u || desk_h == 0u ||
       out_w == 0u || out_h == 0u || r->w <= 0 || r->h <= 0) {
      *why = "the frame, region or size is empty";
      return 0;
   }
   rx0 = r->x;
   ry0 = r->y;
   rx1 = (int64_t)r->x + r->w;
   ry1 = (int64_t)r->y + r->h;
   if (rx0 < 0) {
      rx0 = 0;
   }
   if (ry0 < 0) {
      ry0 = 0;
   }
   if (rx1 > (int64_t)w) {
      rx1 = (int64_t)w;
   }
   if (ry1 > (int64_t)h) {
      ry1 = (int64_t)h;
   }
   if (rx1 <= rx0 || ry1 <= ry0) {
      *why = "the judge region lies outside the frame";
      return 0;
   }
   total = (uint64_t)(rx1 - rx0) * (uint64_t)(ry1 - ry0);
   memset(count, 0, sizeof(count));
   memset(sum, 0, sizeof(sum));
   for (uint32_t k = 0; k < CAP_WB_HDR10_LEVELS; k++) {
      bx0[k] = (int64_t)w;
      by0[k] = (int64_t)h;
      bx1[k] = -1;
      by1[k] = -1;
   }
   for (int64_t y = ry0; y < ry1; y++) {
      const uint8_t *row = bgra + (size_t)y * (size_t)pitch;

      for (int64_t x = rx0; x < rx1; x++) {
         const uint8_t *p = row + (size_t)x * 4u;

         for (uint32_t k = 0; k < CAP_WB_HDR10_LEVELS; k++) {
            if (!wb_hdr10_level_pixel(p, codes[k])) {
               continue;
            }
            count[k]++;
            sum[k] += (uint64_t)p[2]; /* R = G = B，取红通道的均值 */
            if (x < bx0[k]) {
               bx0[k] = x;
            }
            if (y < by0[k]) {
               by0[k] = y;
            }
            if (x > bx1[k]) {
               bx1[k] = x;
            }
            if (y > by1[k]) {
               by1[k] = y;
            }
            break; /* 两级不会同时命中（相邻码的差远大于 2 × 容差）；命中第一级即止 */
         }
      }
   }
   if (count[0] == 0u) {
      *why = "the background level is missing";
      return 0;
   }
   res->bg_pixels = count[0];
   res->bg_mean = (double)sum[0] / (double)count[0];
   for (uint32_t k = 1u; k < CAP_WB_HDR10_LEVELS; k++) {
      res->box_found[k - 1u] = (count[k] != 0u) ? 1 : 0;
      res->box_pixels[k - 1u] = count[k];
      if (count[k] == 0u) {
         *why = "a block level is missing";
         return 0;
      }
      res->box[k - 1u].x = (int32_t)bx0[k];
      res->box[k - 1u].y = (int32_t)by0[k];
      res->box[k - 1u].w = (int32_t)(bx1[k] - bx0[k] + 1);
      res->box[k - 1u].h = (int32_t)(by1[k] - by0[k] + 1);
      res->box_mean[k - 1u] = (double)sum[k] / (double)count[k];
      boxes += (uint64_t)(bx1[k] - bx0[k] + 1) * (uint64_t)(by1[k] - by0[k] + 1);
   }
   side_x = (double)CAP_WB_HDR10_BLOCK_PX * (double)out_w / (double)desk_w;
   side_y = (double)CAP_WB_HDR10_BLOCK_PX * (double)out_h / (double)desk_h;
   for (uint32_t k = 0; k < 4u; k++) {
      const double bw = (double)res->box[k].w;
      const double bh = (double)res->box[k].h;
      const double area = bw * bh;

      if (bw < side_x * CAP_WB_HDR10_SIDE_MIN || bw > side_x * CAP_WB_HDR10_SIDE_MAX ||
          bh < side_y * CAP_WB_HDR10_SIDE_MIN || bh > side_y * CAP_WB_HDR10_SIDE_MAX) {
         *why = "a block side is outside the expected range";
         return 0;
      }
      if ((double)res->box_pixels[k] < area * CAP_WB_HDR10_PIX_MIN ||
          (double)res->box_pixels[k] > area * CAP_WB_HDR10_PIX_MAX) {
         *why = "a block pixel count is outside the expected range";
         return 0;
      }
   }
   if (total <= boxes) {
      *why = "the four blocks cover the whole judge region";
      return 0;
   }
   if ((double)count[0] / (double)(total - boxes) < CAP_APP_BG_FRAC) {
      *why = "the background covers less than 90% of the area outside the blocks";
      return 0;
   }
   for (uint32_t k = 1u; k < 4u; k++) {
      const int32_t c0 = res->box[k - 1u].x + res->box[k - 1u].w / 2;
      const int32_t c1 = res->box[k].x + res->box[k].w / 2;

      if (c1 <= c0) {
         *why = "the four blocks are not left to right";
         return 0;
      }
      if (res->box_mean[k - 1u] >= res->box_mean[k]) {
         *why = "the four blocks do not get brighter from left to right";
         return 0;
      }
   }
   return 1;
}

/* Misra-Gries 的计数槽数：占区域 1 / (槽数 + 1) 以上的值一定留在候选里 */
#define CAP_WB_STATS_SLOTS 8u

int
cap_wb_frame_stats (const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                    cap_wb_stats *st)
{
   uint32_t cand[CAP_WB_STATS_SLOTS];
   uint64_t cnt[CAP_WB_STATS_SLOTS];
   uint64_t exact[CAP_WB_STATS_SLOTS];
   int64_t rx0;
   int64_t ry0;
   int64_t rx1;
   int64_t ry1;

   if (st == NULL) {
      return 0;
   }
   memset(st, 0, sizeof(*st));
   if (bgra == NULL || r == NULL || w == 0u || h == 0u || pitch < w * 4u || r->w <= 0 || r->h <= 0) {
      return 0;
   }
   rx0 = (r->x < 0) ? 0 : r->x;
   ry0 = (r->y < 0) ? 0 : r->y;
   rx1 = ((int64_t)r->x + r->w > (int64_t)w) ? (int64_t)w : (int64_t)r->x + r->w;
   ry1 = ((int64_t)r->y + r->h > (int64_t)h) ? (int64_t)h : (int64_t)r->y + r->h;
   if (rx1 <= rx0 || ry1 <= ry0) {
      return 0;
   }
   memset(cand, 0, sizeof(cand));
   memset(cnt, 0, sizeof(cnt));
   memset(exact, 0, sizeof(exact));

   /* 第一遍：计数、哨兵与全零，并用 Misra-Gries 选候选值 */
   for (int64_t y = ry0; y < ry1; y++) {
      const uint8_t *row = bgra + (size_t)y * (size_t)pitch;

      for (int64_t x = rx0; x < rx1; x++) {
         const uint8_t *p = row + (size_t)x * 4u;
         uint32_t v;
         uint32_t k;
         uint32_t free_slot = CAP_WB_STATS_SLOTS;

         memcpy(&v, p, sizeof(v));
         st->pixels++;
         if (v == CAP_WB_SENTINEL_WORD) {
            st->sentinel++;
         }
         if (p[0] == 0u && p[1] == 0u && p[2] == 0u) {
            st->zero++;
         }
         for (k = 0u; k < CAP_WB_STATS_SLOTS; k++) {
            if (cnt[k] != 0u && cand[k] == v) {
               cnt[k]++;
               break;
            }
            if (cnt[k] == 0u && free_slot == CAP_WB_STATS_SLOTS) {
               free_slot = k;
            }
         }
         if (k < CAP_WB_STATS_SLOTS) {
            continue;
         }
         if (free_slot < CAP_WB_STATS_SLOTS) {
            cand[free_slot] = v;
            cnt[free_slot] = 1u;
            continue;
         }
         for (k = 0u; k < CAP_WB_STATS_SLOTS; k++) {
            cnt[k]--;
         }
      }
   }

   /* 第二遍：把还留着的候选逐个数准 */
   for (int64_t y = ry0; y < ry1; y++) {
      const uint8_t *row = bgra + (size_t)y * (size_t)pitch;

      for (int64_t x = rx0; x < rx1; x++) {
         uint32_t v;

         memcpy(&v, row + (size_t)x * 4u, sizeof(v));
         for (uint32_t k = 0u; k < CAP_WB_STATS_SLOTS; k++) {
            if (cnt[k] != 0u && cand[k] == v) {
               exact[k]++;
               break;
            }
         }
      }
   }

   /* 按像素数从多到少取前 CAP_WB_STATS_TOP 个 */
   for (uint32_t n = 0u; n < CAP_WB_STATS_TOP; n++) {
      uint32_t best = CAP_WB_STATS_SLOTS;

      for (uint32_t k = 0u; k < CAP_WB_STATS_SLOTS; k++) {
         if (exact[k] != 0u && (best == CAP_WB_STATS_SLOTS || exact[k] > exact[best])) {
            best = k;
         }
      }
      if (best == CAP_WB_STATS_SLOTS) {
         break;
      }
      st->top[n] = cand[best];
      st->top_count[n] = exact[best];
      st->ntop = n + 1u;
      exact[best] = 0u;
   }
   return 1;
}

const char *
cap_wb_unwritten_why (const cap_wb_stats *st)
{
   if (st == NULL || st->pixels == 0u || st->sentinel == 0u) {
      return NULL;
   }
   if (st->sentinel == st->pixels) {
      return "the writeback wrote nothing into the judge region (every pixel is still the 0x5A sentinel)";
   }
   return "the writeback left part of the judge region unwritten (some pixels are still the 0x5A sentinel)";
}

int
cap_wb_hdr10_points (uint32_t desk_w, uint32_t desk_h, uint32_t out_w, uint32_t out_h,
                     int32_t xs[CAP_WB_HDR10_LEVELS], int32_t ys[CAP_WB_HDR10_LEVELS])
{
   const uint32_t bs = CAP_WB_HDR10_BLOCK_PX;
   const uint32_t gap = CAP_WB_HDR10_GAP_PX;
   const uint32_t total = 4u * bs + 3u * gap;
   uint32_t dx[CAP_WB_HDR10_LEVELS];
   uint32_t dy[CAP_WB_HDR10_LEVELS];
   uint32_t x0;
   uint32_t y0;

   if (xs == NULL || ys == NULL || desk_w == 0u || desk_h == 0u || out_w == 0u || out_h == 0u || desk_w < total ||
       desk_h < bs) {
      return 0;
   }
   /* 与 d3d11probe 的 run_hdr10 同一摆法：x0 = (w - total) / 2，y0 = (h - bs) / 2 */
   x0 = (desk_w - total) / 2u;
   y0 = (desk_h - bs) / 2u;
   dx[0] = desk_w / 2u;
   dy[0] = y0 / 2u;
   for (uint32_t k = 0u; k < 4u; k++) {
      dx[k + 1u] = x0 + k * (bs + gap) + bs / 2u;
      dy[k + 1u] = y0 + bs / 2u;
   }
   for (uint32_t k = 0u; k < CAP_WB_HDR10_LEVELS; k++) {
      uint64_t ox = (uint64_t)dx[k] * out_w / desk_w;
      uint64_t oy = (uint64_t)dy[k] * out_h / desk_h;

      xs[k] = (int32_t)((ox >= out_w) ? out_w - 1u : ox);
      ys[k] = (int32_t)((oy >= out_h) ? out_h - 1u : oy);
   }
   return 1;
}

int
cap_wb_why_kind (uint32_t why)
{
   switch (why) {
   case RKG_DISP_WB_OK:
      return CAP_WB_WHY_OK;
   case RKG_DISP_WB_POLARITY:
   case RKG_DISP_WB_CALIB_WIDE:
   case RKG_DISP_WB_SIZE:
   case RKG_DISP_WB_PORT_OFF:
   case RKG_DISP_WB_NO_LAYER:
   case RKG_DISP_WB_NOT_D0:
   case RKG_DISP_WB_MMU_NOT_READY:
   case RKG_DISP_WB_PHYS_ACCESS_OFF:
   case RKG_DISP_WB_NO_CONTEXT:
   case RKG_DISP_WB_READ_NONE:
      return CAP_WB_WHY_SKIP;
   case RKG_DISP_WB_BAD_ARG:
   case RKG_DISP_WB_BAD_PORT:
   case RKG_DISP_WB_FS_TIMEOUT:
   case RKG_DISP_WB_FIFO_FULL:
   case RKG_DISP_WB_TAIL_DIRTY:
   case RKG_DISP_WB_CALIB_BAD:
   case RKG_DISP_WB_BAD_OP:
   case RKG_DISP_WB_READ_RANGE:
   case RKG_DISP_WB_READ_SIZE:
   case RKG_DISP_WB_ALLOC:
   case RKG_DISP_WB_NOT_LATCHED:
   case RKG_DISP_WB_NO_WRITE:
   default:
      return CAP_WB_WHY_FAIL;
   }
}

const char *
cap_wb_why_name (uint32_t why)
{
   /* 与驱动 RkgDispCalcWbWhyName 的串相同（driver/dispout_calc.c），日志两处对得上 */
   switch (why) {
   case RKG_DISP_WB_OK:
      return "ok";
   case RKG_DISP_WB_BAD_ARG:
      return "the plan output is null";
   case RKG_DISP_WB_BAD_PORT:
      return "the video port number is outside the port table";
   case RKG_DISP_WB_POLARITY:
      return "x-scale polarity is not calibrated";
   case RKG_DISP_WB_CALIB_WIDE:
      return "the calibration port is wider than 1920";
   case RKG_DISP_WB_SIZE:
      return "the writeback output size is not usable";
   case RKG_DISP_WB_PORT_OFF:
      return "the port is not lit";
   case RKG_DISP_WB_NO_LAYER:
      return "the port has no open layer";
   case RKG_DISP_WB_NOT_D0:
      return "the adapter is not in D0";
   case RKG_DISP_WB_MMU_NOT_READY:
      return "vop_mmu paging is not ready";
   case RKG_DISP_WB_PHYS_ACCESS_OFF:
      return "DiagPhysAccess is not 1";
   case RKG_DISP_WB_FS_TIMEOUT:
      return "waiting for the frame start timed out";
   case RKG_DISP_WB_FIFO_FULL:
      return "the writeback FIFO was full";
   case RKG_DISP_WB_TAIL_DIRTY:
      return "the buffer tail was written past the expected size";
   case RKG_DISP_WB_NO_CONTEXT:
      return "the display context is absent";
   case RKG_DISP_WB_CALIB_BAD:
      return "the calibration saw neither polarity reading";
   case RKG_DISP_WB_BAD_OP:
      return "the operation is not one of calibrate, capture, read, release";
   case RKG_DISP_WB_READ_RANGE:
      return "the read offset and byte count are outside the frame buffer";
   case RKG_DISP_WB_READ_NONE:
      return "no capture has succeeded yet";
   case RKG_DISP_WB_READ_SIZE:
      return "the read byte count does not fit the escape buffer";
   case RKG_DISP_WB_ALLOC:
      return "the frame buffer pages or mapping are not available";
   case RKG_DISP_WB_NOT_LATCHED:
      return "the writeback address registers did not take the written values";
   case RKG_DISP_WB_NO_WRITE:
      return "the writeback wrote nothing into the frame";
   default:
      return "unknown";
   }
}

uint32_t
cap_wb_read_got (uint32_t args_size)
{
   const uint32_t fixed = (uint32_t)sizeof(rkgpu_esc_disp_wb_out);

   return (args_size >= fixed) ? args_size - fixed : 0u;
}

/* ---- Escape 0xE10 的运行 ---------------------------------------------------------------------------- */

#define CAP_WB_ESC_OP_CALIBRATE RKGPU_DISP_WB_OP_CALIBRATE
#define CAP_WB_ESC_OP_CAPTURE   RKGPU_DISP_WB_OP_CAPTURE
#define CAP_WB_ESC_OP_READ      RKGPU_DISP_WB_OP_READ
#define CAP_WB_ESC_OP_RELEASE   RKGPU_DISP_WB_OP_RELEASE

/* 读出的一块：不超过信封上限，按 8 字节对齐（信封总长要是 8 的倍数）。 */
#define CAP_WB_READ_CHUNK ((uint32_t)RKGPU_DISP_WB_READ_MAX & ~7u)

/* 信封的总长：32 字节信封头 + 96 字节固定出参 + 读出数据。 */
#define CAP_WB_ESC_BASE (RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out))

typedef struct cap_wb_dev {
   D3DKMT_HANDLE hAdapter;
   D3DKMT_HANDLE hDevice;
} cap_wb_dev;

/* 最后一次失败的原因文本，供 TEST 行使用（各发送函数在拒绝时写它） */
static const char *g_wb_last_reason = "none";
/* 信封 status 的汇总原因要点到对应的 STATUS_* 名称，这一格放格式化后的串 */
static char g_wb_status_reason[192];

/* 信封 status 的固定名字（ENVELOPE 只由本驱动回，常见值见共享头的 status 表；其余写 UNKNOWN 并保留十六进制） */
static const char *
wb_status_name (ULONG status)
{
   switch (status) {
   case 0u:
      return "STATUS_SUCCESS";
   case 0xC0000001u:
      return "STATUS_UNSUCCESSFUL";
   case 0xC000000Du:
      return "STATUS_INVALID_PARAMETER";
   case 0xC0000010u:
      return "STATUS_INVALID_DEVICE_REQUEST";
   case 0xC0000022u:
      return "STATUS_ACCESS_DENIED";
   case 0xC0000023u:
      return "STATUS_BUFFER_TOO_SMALL";
   case 0xC00000BBu:
      return "STATUS_NOT_SUPPORTED";
   default:
      return "STATUS_UNKNOWN";
   }
}

static uint32_t
wb_align8 (uint32_t v)
{
   return (v + 7u) & ~7u;
}

/* 发一笔 Escape 0xE10。payload_cap 是读出时的数据字节数（其它操作给 0）；dst 收读出的数据。
 * 返回 0 成功、1 失败、2 跳过（通道级拒绝：不是本项目驱动、没有管理员权限或没有 hDevice）。 */
static int
wb_esc_send (const cap_wb_dev *dev, uint32_t op, uint32_t port, uint32_t offset, uint32_t bytes,
             uint32_t payload_cap, uint8_t *dst, uint32_t dst_cap, rkgpu_esc_disp_wb_out *out)
{
   rkgpu_esc_hdr *hdr;
   rkgpu_esc_disp_wb_in *in;
   rkgpu_esc_disp_wb_out *out_block;
   uint8_t *buf;
   uint32_t total;
   D3DKMT_ESCAPE esc;
   NTSTATUS nt;

   if (dev == NULL || dev->hAdapter == 0u || dev->hDevice == 0u || out == NULL) {
      g_wb_last_reason = "the escape device or result buffer is null";
      return 1;
   }
   if (payload_cap > CAP_WB_READ_CHUNK) {
      g_wb_last_reason = "the read size exceeds the escape limit";
      return 1;
   }
   total = wb_align8(CAP_WB_ESC_BASE + payload_cap);
   buf = (uint8_t *)calloc(1, total);
   if (buf == NULL) {
      g_wb_last_reason = "out of memory for the escape buffer";
      return 1;
   }
   hdr = (rkgpu_esc_hdr *)buf;
   in = (rkgpu_esc_disp_wb_in *)(buf + RKGPU_ESC_ARGS_OFFSET);
   out_block = (rkgpu_esc_disp_wb_out *)(buf + RKGPU_ESC_ARGS_OFFSET);
   hdr->magic = RKGPU_ESC_MAGIC;
   hdr->abi = RKGPU_WDDM_ABI_VERSION;
   hdr->total_size = total;
   hdr->status = 0;
   hdr->code = RKGPU_ESC_DISP_WB;
   hdr->args_size = (uint32_t)sizeof(rkgpu_esc_disp_wb_in);
   in->Op = op;
   in->Port = port;
   in->Offset = offset;
   in->Bytes = bytes;

   memset(&esc, 0, sizeof(esc));
   esc.hAdapter = dev->hAdapter;
   esc.hDevice = dev->hDevice;
   esc.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
   esc.Flags.HardwareAccess = 1u; /* Level 2 码 */
   esc.pPrivateDriverData = buf;
   esc.PrivateDriverDataSize = total;
   nt = D3DKMTEscape(&esc);
   if (nt != 0) {
      printf("capprobe wb escape op=%lu nt=0x%08lx reason=the escape was refused at the channel level "
             "(not our driver, not elevated, or the code is not in its table)\n", (unsigned long)op,
             (unsigned long)(ULONG)nt);
      g_wb_last_reason = "the escape was refused at the channel level (not our driver or not elevated)";
      free(buf);
      return 2;
   }
   if (hdr->status != 0) {
      printf("capprobe wb escape op=%lu status=0x%08lx (%s) reason=the envelope was refused (buffer size, "
             "args_size or code table mismatch)\n", (unsigned long)op, (unsigned long)(ULONG)hdr->status,
             wb_status_name((ULONG)hdr->status));
      snprintf(g_wb_status_reason, sizeof(g_wb_status_reason), "the envelope status is %s (0x%08lx): the "
               "envelope was refused (buffer size, args_size or code table mismatch)",
               wb_status_name((ULONG)hdr->status), (unsigned long)(ULONG)hdr->status);
      g_wb_last_reason = g_wb_status_reason;
      free(buf);
      return 1;
   }
   *out = *out_block;
   if (op == CAP_WB_ESC_OP_READ) {
      /* args_size 不含信封头：按"信封头 + 固定部分"去减会每笔少算 32 字节、判成短缓冲（开发板实测
       * DSP-CLR-DEEP:wb-hdr1080 的 bytes=1048448 got=1048416） */
      const uint32_t got = cap_wb_read_got(hdr->args_size);

      if (got < bytes || dst == NULL || dst_cap < bytes) {
         /* 原样写出信封 args_size 与按契约期望的值（96 + bytes）：读数里分得清是驱动回短了，还是探针按信封头去减的算法
          * 少算（只有 got 一项时看不出来） */
         printf("capprobe wb read offset=%lu bytes=%lu got=%lu args_size=%lu want_args_size=%lu reason=the read "
                "returned fewer bytes than asked\n", (unsigned long)offset, (unsigned long)bytes, (unsigned long)got,
                (unsigned long)hdr->args_size, (unsigned long)(bytes + (uint32_t)sizeof(rkgpu_esc_disp_wb_out)));
         g_wb_last_reason = "the escape returned a short buffer";
         free(buf);
         return 1;
      }
      memcpy(dst, buf + CAP_WB_ESC_BASE, (size_t)bytes);
   }
   free(buf);
   return 0;
}

static int
wb_open (cap_wb_dev *dev, LUID luid)
{
   D3DKMT_OPENADAPTERFROMLUID open;
   D3DKMT_CREATEDEVICE create;
   NTSTATUS nt;

   memset(dev, 0, sizeof(*dev));
   memset(&open, 0, sizeof(open));
   open.AdapterLuid = luid;
   nt = D3DKMTOpenAdapterFromLuid(&open);
   if (nt != 0) {
      printf("capprobe wb open_adapter nt=0x%08lx reason=D3DKMTOpenAdapterFromLuid failed\n",
             (unsigned long)(ULONG)nt);
      return 0;
   }
   dev->hAdapter = open.hAdapter;
   memset(&create, 0, sizeof(create));
   create.hAdapter = open.hAdapter;
   nt = D3DKMTCreateDevice(&create);
   if (nt != 0) {
      D3DKMT_CLOSEADAPTER close;

      printf("capprobe wb create_device nt=0x%08lx reason=D3DKMTCreateDevice failed (management-level "
             "escapes need an elevated process)\n", (unsigned long)(ULONG)nt);
      memset(&close, 0, sizeof(close));
      close.hAdapter = dev->hAdapter;
      D3DKMTCloseAdapter(&close);
      dev->hAdapter = 0u;
      return 0;
   }
   dev->hDevice = create.hDevice;
   return 1;
}

static void
wb_close (cap_wb_dev *dev)
{
   if (dev->hDevice != 0u) {
      D3DKMT_DESTROYDEVICE destroy;

      memset(&destroy, 0, sizeof(destroy));
      destroy.hDevice = dev->hDevice;
      (void)D3DKMTDestroyDevice(&destroy);
      dev->hDevice = 0u;
   }
   if (dev->hAdapter != 0u) {
      D3DKMT_CLOSEADAPTER close;

      memset(&close, 0, sizeof(close));
      close.hAdapter = dev->hAdapter;
      (void)D3DKMTCloseAdapter(&close);
      dev->hAdapter = 0u;
   }
}

/* 按 -display 的 GDI 设备名找活动路径：返回 1 找到，*luid 与 *target 已填；0 没有找到，*why 写原因。 */
static int
wb_find_target (const char *gdi, LUID *luid, uint32_t *target, const char **why)
{
   UINT32 path_count = 0u;
   UINT32 mode_count = 0u;
   DISPLAYCONFIG_PATH_INFO *paths;
   DISPLAYCONFIG_MODE_INFO *modes;
   WCHAR wgdi[64];
   LONG rc;

   *why = "none";
   if (gdi == NULL || gdi[0] == '\0') {
      *why = "the monitor has no GDI device name";
      return 0;
   }
   wgdi[0] = L'\0';
   if (MultiByteToWideChar(CP_ACP, 0, gdi, -1, wgdi, (int)(sizeof(wgdi) / sizeof(wgdi[0]))) <= 0) {
      *why = "the GDI device name could not be converted";
      return 0;
   }
   rc = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count);
   if (rc != ERROR_SUCCESS) {
      *why = "GetDisplayConfigBufferSizes failed";
      return 0;
   }
   paths = (DISPLAYCONFIG_PATH_INFO *)calloc(path_count, sizeof(*paths));
   modes = (DISPLAYCONFIG_MODE_INFO *)calloc(mode_count, sizeof(*modes));
   if (paths == NULL || modes == NULL) {
      free(paths);
      free(modes);
      *why = "the path buffers could not be allocated";
      return 0;
   }
   rc = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths, &mode_count, modes, NULL);
   if (rc != ERROR_SUCCESS) {
      free(paths);
      free(modes);
      *why = "QueryDisplayConfig failed";
      return 0;
   }
   for (UINT32 i = 0; i < path_count; i++) {
      DISPLAYCONFIG_SOURCE_DEVICE_NAME src;

      memset(&src, 0, sizeof(src));
      src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
      src.header.size = (UINT32)sizeof(src);
      src.header.adapterId = paths[i].sourceInfo.adapterId;
      src.header.id = paths[i].sourceInfo.id;
      if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS) {
         continue;
      }
      if (lstrcmpiW(src.viewGdiDeviceName, wgdi) == 0) {
         *luid = paths[i].sourceInfo.adapterId;
         *target = paths[i].targetInfo.id;
         free(paths);
         free(modes);
         return 1;
      }
   }
   free(paths);
   free(modes);
   *why = "no active path has the same source device name";
   return 0;
}

/* -port 直接指定时取一个适配器：优先描述里带 RK3588 或 Mali 的，其次第一个非软件适配器。 */
static int
wb_find_adapter_any (LUID *luid)
{
   IDXGIFactory1 *factory = NULL;
   HRESULT hr;
   int found = 0;

   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr) || factory == NULL) {
      printf("capprobe wb dxgi CreateDXGIFactory1 failed hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   for (UINT32 i = 0; i < 16u; i++) {
      IDXGIAdapter1 *ad = NULL;
      DXGI_ADAPTER_DESC1 desc;

      if (factory->lpVtbl->EnumAdapters1(factory, i, &ad) == DXGI_ERROR_NOT_FOUND || ad == NULL) {
         break;
      }
      memset(&desc, 0, sizeof(desc));
      ad->lpVtbl->GetDesc1(ad, &desc);
      if (wcsstr(desc.Description, L"RK3588") != NULL || wcsstr(desc.Description, L"Mali") != NULL) {
         *luid = desc.AdapterLuid;
         found = 1;
         ad->lpVtbl->Release(ad);
         break;
      }
      if (!found && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0u) {
         *luid = desc.AdapterLuid;
         found = 1;
      }
      ad->lpVtbl->Release(ad);
   }
   factory->lpVtbl->Release(factory);
   return found;
}

/* 发一笔校准并打一行；返回 0 成功、1 失败、2 跳过 */
static int
wb_calibrate (cap_wb_dev *dev, uint32_t port, rkgpu_esc_disp_wb_out *out)
{
   int rc = wb_esc_send(dev, CAP_WB_ESC_OP_CALIBRATE, port, 0u, 0u, 0u, NULL, 0u, out);

   if (rc != 0) {
      return rc;
   }
   printf("capprobe wb calibrate port=%lu vp=%lu polarity=%s reason=%s\n", (unsigned long)out->Port,
          (unsigned long)out->Vp,
          (out->Polarity == RKG_DISP_WB_POL_VENDOR) ? "vendor"
                                                     : ((out->Polarity == RKG_DISP_WB_POL_TRM) ? "trm" : "unknown"),
          cap_wb_why_name(out->Reason));
   if (out->Reason != RKG_DISP_WB_OK) {
      g_wb_last_reason = cap_wb_why_name(out->Reason);
      return (cap_wb_why_kind(out->Reason) == CAP_WB_WHY_SKIP) ? 2 : 1;
   }
   return 0;
}

/* 取一帧并打一行；返回 0 成功、1 失败、2 跳过 */
static int
wb_capture (cap_wb_dev *dev, uint32_t port, uint32_t seq, rkgpu_esc_disp_wb_out *out)
{
   int rc = wb_esc_send(dev, CAP_WB_ESC_OP_CAPTURE, port, 0u, 0u, 0u, NULL, 0u, out);

   if (rc != 0) {
      return rc;
   }
   printf("capprobe wb capture n=%lu port=%lu vp=%lu src=%lux%lu out=%lux%lu scale_x=%lu ythrow=%lu "
          "polarity=%s fs_waited=%lu us=%lu wb_raw=0x%lx/0x%lx vp_raw=0x%lx/0x%lx tail_dirty=%lu reason=%s\n",
          (unsigned long)seq, (unsigned long)out->Port, (unsigned long)out->Vp, (unsigned long)out->SrcW,
          (unsigned long)out->SrcH, (unsigned long)out->OutW, (unsigned long)out->OutH,
          (unsigned long)out->ScaleX, (unsigned long)out->YThrow,
          (out->Polarity == RKG_DISP_WB_POL_VENDOR) ? "vendor"
                                                     : ((out->Polarity == RKG_DISP_WB_POL_TRM) ? "trm" : "unknown"),
          (unsigned long)out->FsWaited, (unsigned long)out->ElapsedUs, (unsigned long)out->RawBefore,
          (unsigned long)out->RawAfter, (unsigned long)out->VpRawBefore, (unsigned long)out->VpRawAfter,
          (unsigned long)out->TailDirty, cap_wb_why_name(out->Reason));
   if (out->Reason != RKG_DISP_WB_OK) {
      g_wb_last_reason = cap_wb_why_name(out->Reason);
      return (cap_wb_why_kind(out->Reason) == CAP_WB_WHY_SKIP) ? 2 : 1;
   }
   return 0;
}

/* 分块读出整帧（不超过信封上限）。返回 0 成功、1 失败、2 跳过 */
static int
wb_read_frame (cap_wb_dev *dev, uint32_t port, uint32_t bytes, uint8_t *dst)
{
   uint32_t off = 0u;

   while (off < bytes) {
      rkgpu_esc_disp_wb_out out;
      uint32_t chunk = bytes - off;

      if (chunk > CAP_WB_READ_CHUNK) {
         chunk = CAP_WB_READ_CHUNK;
      }
      {
         const int rc = wb_esc_send(dev, CAP_WB_ESC_OP_READ, port, off, chunk, chunk, dst + off, chunk, &out);

         if (rc != 0) {
            return rc;
         }
         if (out.Reason != RKG_DISP_WB_OK) {
            printf("capprobe wb read offset=%lu bytes=%lu reason=%s\n", (unsigned long)off,
                   (unsigned long)chunk, cap_wb_why_name(out.Reason));
            g_wb_last_reason = cap_wb_why_name(out.Reason);
            return (cap_wb_why_kind(out.Reason) == CAP_WB_WHY_SKIP) ? 2 : 1;
         }
      }
      off += chunk;
   }
   return 0;
}

static void
wb_print_hdr10 (const cap_wb_hdr10 *res)
{
   printf("capprobe wb hdr10 bg=%.1f levels=%.1f,%.1f,%.1f,%.1f boxes=%ld,%ld,%ld,%ld;%ld,%ld,%ld,%ld;"
          "%ld,%ld,%ld,%ld;%ld,%ld,%ld,%ld\n",
          res->bg_mean, res->box_mean[0], res->box_mean[1], res->box_mean[2], res->box_mean[3],
          (long)res->box[0].x, (long)res->box[0].y, (long)res->box[0].w, (long)res->box[0].h,
          (long)res->box[1].x, (long)res->box[1].y, (long)res->box[1].w, (long)res->box[1].h,
          (long)res->box[2].x, (long)res->box[2].y, (long)res->box[2].w, (long)res->box[2].h,
          (long)res->box[3].x, (long)res->box[3].y, (long)res->box[3].w, (long)res->box[3].h);
}

/* HDR10 判读失败时的读数：判读区域的摘要（像素数、仍是哨兵的、全零的、最常见的几个 0xAARRGGBB 值与像素数），
 * 以及底色与四块五个取样点的实测 RGBA，各点后面跟期望的 8 位值（10 位 PQ 码 × 255 / 1023）。
 * 只写读数，不改判定。 */
static void
wb_print_hdr10_read (const uint8_t *frame, uint32_t pitch, uint32_t out_w, uint32_t out_h, uint32_t desk_w,
                     uint32_t desk_h, const cap_wb_stats *st)
{
   static const uint32_t codes[CAP_WB_HDR10_LEVELS] = { CAP_WB_HDR10_PQ_BG, CAP_WB_HDR10_PQ_1, CAP_WB_HDR10_PQ_2,
                                                        CAP_WB_HDR10_PQ_3, CAP_WB_HDR10_PQ_4 };
   static const char *const names[CAP_WB_HDR10_LEVELS] = { "bg", "l1", "l2", "l3", "l4" };
   int32_t xs[CAP_WB_HDR10_LEVELS];
   int32_t ys[CAP_WB_HDR10_LEVELS];

   printf("capprobe wb hdr10-read pixels=%llu sentinel=%llu zero=%llu top=", (unsigned long long)st->pixels,
          (unsigned long long)st->sentinel, (unsigned long long)st->zero);
   if (st->ntop == 0u) {
      printf("none");
   }
   for (uint32_t n = 0u; n < st->ntop; n++) {
      printf("%s0x%08lX:%llu", (n != 0u) ? "," : "", (unsigned long)st->top[n], (unsigned long long)st->top_count[n]);
   }
   if (frame != NULL && pitch >= out_w * 4u && cap_wb_hdr10_points(desk_w, desk_h, out_w, out_h, xs, ys)) {
      for (uint32_t k = 0u; k < CAP_WB_HDR10_LEVELS; k++) {
         const uint8_t *p = frame + (size_t)ys[k] * pitch + (size_t)xs[k] * 4u;

         printf(" %s@%ld,%ld rgba=%u,%u,%u,%u want=%.1f", names[k], (long)xs[k], (long)ys[k], (unsigned)p[2],
                (unsigned)p[1], (unsigned)p[0], (unsigned)p[3], wb_hdr10_expected(codes[k]));
      }
   } else {
      printf(" points=none");
   }
   printf("\n");
}

/* 按 -method wb 的选项取一帧并判读：由 -display 或 -port 定出端口，经 Escape 0xE10 校准极性、
 * 取帧、分块读回，再按 -expect 判 scene、motion 或 hdr10，打印逐帧行与汇总行。
 * 只在主流程选中 wb 时调用，o 不能为空。返回 0 通过、1 失败、2 跳过（退出码同返回值）。 */

int
cap_wb_run (const cap_wb_opts *o)
{
   cap_wb_dev dev;
   LUID luid;
   uint32_t target = 0u;
   uint32_t port = 0u;
   const char *why = "none";
   rkgpu_esc_disp_wb_out out;
   cap_region desktop;
   cap_wb_map region;
   uint8_t *frame = NULL;
   uint32_t frame_bytes = 0u;
   uint32_t frames = 0u;
   uint32_t pass = 0u;
   int32_t *xs = NULL;
   int32_t *ys = NULL;
   int32_t dir = 0;
   int32_t stop_dx = 0;
   int32_t stop_dy = 0;
   double speed = 0.0;
   const char *fail_reason = "none";
   int result = 0; /* 0 通过、1 失败、2 跳过 */

   if (o == NULL) {
      return 1;
   }
   memset(&dev, 0, sizeof(dev));
   memset(&luid, 0, sizeof(luid));
   memset(&out, 0, sizeof(out));

   if (o->display_no > 0) {
      if (!wb_find_target(o->gdi, &luid, &target, &why)) {
         printf("capprobe wb display %d gdi=%s failed: %s\n", o->display_no, o->gdi ? o->gdi : "-", why);
         printf("TEST cap_wb SKIP frames=0 reason=%s\n", why);
         printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
         return 2;
      }
      port = (o->port >= 0) ? (uint32_t)o->port : target;
      printf("capprobe wb display %d gdi=%s luid=%08lx:%08lx target=%lu port=%lu\n", o->display_no, o->gdi,
             (unsigned long)(ULONG)luid.HighPart, (unsigned long)(ULONG)luid.LowPart, (unsigned long)target,
             (unsigned long)port);
   } else {
      if (o->port < 0) {
         printf("capprobe wb: -display or -port is required (the display number picks the port through "
                "QueryDisplayConfig)\n");
         printf("TEST cap_wb SKIP frames=0 reason=no port selected\n");
         printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
         return 2;
      }
      port = (uint32_t)o->port;
      if (!wb_find_adapter_any(&luid)) {
         printf("capprobe wb port %lu failed: no adapter to open\n", (unsigned long)port);
         printf("TEST cap_wb SKIP frames=0 reason=no adapter to open\n");
         printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
         return 2;
      }
      printf("capprobe wb port %lu direct=1 luid=%08lx:%08lx\n", (unsigned long)port,
             (unsigned long)(ULONG)luid.HighPart, (unsigned long)(ULONG)luid.LowPart);
   }

   if (!wb_open(&dev, luid)) {
      printf("TEST cap_wb SKIP frames=0 reason=the adapter or device could not be opened\n");
      printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
      return 2;
   }

   result = wb_calibrate(&dev, port, &out);
   if (result != 0) {
      rkgpu_esc_disp_wb_out rel;

      (void)wb_esc_send(&dev, CAP_WB_ESC_OP_RELEASE, port, 0u, 0u, 0u, NULL, 0u, &rel);
      printf("TEST cap_wb %s frames=0 reason=%s\n", (result == 2) ? "SKIP" : "FAIL", g_wb_last_reason);
      if (result == 2) {
         printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
      } else {
         printf("RESULT pass=0 fail=1 skip=0 exit=1\n");
      }
      wb_close(&dev);
      return result;
   }

   xs = (int32_t *)calloc(o->count, sizeof(*xs));
   ys = (int32_t *)calloc(o->count, sizeof(*ys));
   if (xs == NULL || ys == NULL) {
      free(xs);
      free(ys);
      printf("TEST cap_wb FAIL frames=0 reason=out of memory\n");
      printf("RESULT pass=0 fail=1 skip=0 exit=1\n");
      wb_close(&dev);
      return 1;
   }

   for (uint32_t i = 0u; i < o->count; i++) {
      int rc = wb_capture(&dev, port, i + 1u, &out);

      if (rc != 0) {
         result = rc;
         fail_reason = g_wb_last_reason;
         break;
      }
      {
         const uint64_t fb = (uint64_t)out.Stride * (uint64_t)out.OutH;

         if (fb > 0xFFFFFFFFu || !cap_wb_frame_size_ok(out.OutW, out.OutH, out.Stride, (uint32_t)fb)) {
            printf("capprobe wb capture n=%lu geometry out=%lux%lu stride=%lu reason=the capture geometry is "
                   "not usable\n", (unsigned long)(i + 1u), (unsigned long)out.OutW, (unsigned long)out.OutH,
                   (unsigned long)out.Stride);
            result = 1;
            fail_reason = "the capture geometry is not usable";
            break;
         }
         if (frame == NULL || frame_bytes != (uint32_t)fb) {
            free(frame);
            frame = (uint8_t *)malloc((size_t)fb);
            frame_bytes = (uint32_t)fb;
            if (frame == NULL) {
               result = 1;
               fail_reason = "out of memory for the frame buffer";
               break;
            }
         }
      }
      rc = wb_read_frame(&dev, port, frame_bytes, frame);
      if (rc != 0) {
         result = rc;
         fail_reason = g_wb_last_reason;
         break;
      }

      desktop.x = (int32_t)o->mon_x;
      desktop.y = (int32_t)o->mon_y;
      desktop.w = (int32_t)o->mon_w;
      desktop.h = (int32_t)o->mon_h;
      if (o->have_region) {
         desktop.x = (int32_t)o->region_x;
         desktop.y = (int32_t)o->region_y;
         desktop.w = (int32_t)o->region_w;
         desktop.h = (int32_t)o->region_h;
      }
      if (!cap_wb_map_region((int32_t)o->mon_x, (int32_t)o->mon_y, o->mon_w, o->mon_h, out.OutW, out.OutH,
                             &desktop, &region, &why)) {
         printf("capprobe wb map desktop=%lux%lu out=%lux%lu region=empty reason=%s\n",
                (unsigned long)o->mon_w, (unsigned long)o->mon_h, (unsigned long)out.OutW,
                (unsigned long)out.OutH, why);
         result = 1;
         fail_reason = why;
         break;
      }
      printf("capprobe wb map desktop=%lux%lu out=%lux%lu region=%ld,%ld,%ld,%ld\n", (unsigned long)o->mon_w,
             (unsigned long)o->mon_h, (unsigned long)out.OutW, (unsigned long)out.OutH, (long)region.x,
             (long)region.y, (long)region.w, (long)region.h);

      if (o->dump_prefix != NULL) {
         char path[MAX_PATH];

         snprintf(path, sizeof(path), "%s-%lu.png", o->dump_prefix, (unsigned long)(i + 1u));
         cap_write_png(path, frame, out.Stride, out.OutW, out.OutH);
      }

      if (o->expect == CAP_WB_EXPECT_HDR10) {
         cap_wb_hdr10 hres;
         const char *jwhy = "none";

         if (!cap_wb_hdr10_judge(frame, out.Stride, out.OutW, out.OutH, &(cap_region){ region.x, region.y,
                                   region.w, region.h }, o->mon_w, o->mon_h, out.OutW, out.OutH, &hres, &jwhy)) {
            cap_wb_stats wst;
            const char *uw;

            wb_print_hdr10(&hres);
            /* 判读只说哪一级没认出，看不出像素实际是什么：另写区域摘要与五个取样点的实测值。区域里还有驱动填的
             * 哨兵时，失败原因改写成“写回没写（或只写了一部分）”，与“电平不对”分开（门槛不变，仍判失败） */
            (void)cap_wb_frame_stats(frame, out.Stride, out.OutW, out.OutH,
                                     &(cap_region){ region.x, region.y, region.w, region.h }, &wst);
            wb_print_hdr10_read(frame, out.Stride, out.OutW, out.OutH, o->mon_w, o->mon_h, &wst);
            uw = cap_wb_unwritten_why(&wst);
            if (uw != NULL) {
               jwhy = uw;
            }
            printf("capprobe wb frame n=%lu verdict=hdr10-fail reason=%s\n", (unsigned long)(i + 1u), jwhy);
            result = 1;
            fail_reason = jwhy;
            break;
         }
         wb_print_hdr10(&hres);
         frames++;
         pass++;
      } else if (o->expect == CAP_WB_EXPECT_SCENE || o->expect == CAP_WB_EXPECT_MOTION) {
         cap_expect expect;
         cap_frame judged;
         cap_region jr = { region.x, region.y, region.w, region.h };
         int row_ok;
         double worst = 0.0;

         memset(&expect, 0, sizeof(expect));
         expect.scene = 1;
         if (!cap_judge_frame(frame, out.Stride, out.OutW, out.OutH, &jr, &expect, &judged)) {
            printf("capprobe wb frame n=%lu verdict=other reason=invalid frame buffer\n", (unsigned long)(i + 1u));
            result = 1;
            fail_reason = "invalid frame buffer";
            break;
         }
         if (judged.verdict != CAP_VERDICT_APP) {
            printf("capprobe wb frame n=%lu verdict=%s bg=%.1f block=none reason=%s\n", (unsigned long)(i + 1u),
                   cap_verdict_name(judged.verdict), judged.bg_frac * 100.0,
                   judged.reason ? judged.reason : "not the probe picture");
            result = 1;
            fail_reason = "the frame is not the probe picture";
            break;
         }
         row_ok = cap_wb_scene_rows(frame, out.Stride, out.OutW, out.OutH, &jr, &judged.block, &worst);
         printf("capprobe wb frame n=%lu verdict=app block=%ld,%ld,%ld,%ld bg=%.1f row_min=%.2f\n",
                (unsigned long)(i + 1u), (long)judged.block.x, (long)judged.block.y, (long)judged.block.w,
                (long)judged.block.h, judged.bg_frac * 100.0, worst);
         if (!row_ok) {
            printf("capprobe wb frame n=%lu verdict=app row=%0.2f reason=the block colour is missing on a line\n",
                   (unsigned long)(i + 1u), worst);
            result = 1;
            fail_reason = "the block colour is missing on a line";
            break;
         }
         if (o->expect == CAP_WB_EXPECT_MOTION) {
            xs[i] = judged.block.x + judged.block.w / 2;
            ys[i] = judged.block.y + judged.block.h / 2;
         } else if (o->center && !cap_wb_center_ok(&jr, &judged.block, CAP_WB_CENTER_TOL)) {
            printf("capprobe wb frame n=%lu block_center=%ld,%ld region_center=%ld,%ld reason=the block is not "
                   "centered\n", (unsigned long)(i + 1u), (long)(judged.block.x + judged.block.w / 2),
                   (long)(judged.block.y + judged.block.h / 2), (long)(jr.x + jr.w / 2), (long)(jr.y + jr.h / 2));
            result = 1;
            fail_reason = "the block is not centered";
            break;
         }
         frames++;
         pass++;
      } else {
         frames++;
         pass++;
      }

      if (i + 1u < o->count && o->every_ms != 0u) {
         Sleep(o->every_ms);
      }
   }

   if (o->expect == CAP_WB_EXPECT_MOTION && result == 0) {
      const char *mwhy = "none";
      const int32_t center_x = region.x + (region.w - 1) / 2;
      const int32_t center_y = region.y + (region.h - 1) / 2;

      if (!cap_wb_motion_verdict(xs, ys, o->count, center_x, center_y, o->center ? CAP_WB_CENTER_TOL : -1,
                                 &dir, &stop_dx, &stop_dy, &mwhy)) {
         printf("capprobe wb motion frames=%lu moved=%ld stop_dx=%ld stop_dy=%ld reason=%s\n",
                (unsigned long)o->count, (long)dir, (long)stop_dx, (long)stop_dy, mwhy);
         result = 1;
         fail_reason = mwhy;
      } else {
         /* 速度只记录：移动段第一对到最后一对的距离与时间（-every 毫秒的标称间隔）。 */
         uint32_t first = 0u;
         uint32_t last = 0u;
         int have_pair = 0;

         for (uint32_t i = 0u; i + 1u < o->count; i++) {
            if (xs[i + 1u] != xs[i]) {
               if (!have_pair) {
                  first = i;
                  have_pair = 1;
               }
               last = i;
            }
         }
         if (have_pair && last > first) {
            const double dist = (double)abs(xs[last + 1u] - xs[first]);
            const double ms = (double)(last + 1u - first) * (double)o->every_ms;

            speed = (ms > 0.0) ? dist * 1000.0 / ms : 0.0;
         }
         printf("capprobe wb motion frames=%lu dir=%ld stop_dx=%ld stop_dy=%ld speed=%.1f px/s center=%d\n",
                (unsigned long)o->count, (long)dir, (long)stop_dx, (long)stop_dy, speed, o->center);
      }
   }

   /* 释放取帧缓冲：成功与失败路径都做（取帧本身已经结束，释放只是放页）。 */
   {
      rkgpu_esc_disp_wb_out rel;

      (void)wb_esc_send(&dev, CAP_WB_ESC_OP_RELEASE, port, 0u, 0u, 0u, NULL, 0u, &rel);
   }
   wb_close(&dev);
   free(xs);
   free(ys);
   free(frame);

   if (result == 2) {
      printf("TEST cap_wb SKIP frames=%lu reason=%s\n", (unsigned long)frames,
             (fail_reason[0] != '\0') ? fail_reason : "a precondition is not met");
      printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
      return 2;
   }
   if (result != 0) {
      printf("TEST cap_wb FAIL frames=%lu reason=%s\n", (unsigned long)frames, fail_reason);
      printf("RESULT pass=0 fail=1 skip=0 exit=1\n");
      return 1;
   }
   printf("TEST cap_wb PASS frames=%lu judged=%lu reason=none\n", (unsigned long)frames, (unsigned long)pass);
   printf("RESULT pass=1 fail=0 skip=0 exit=0\n");
   return 0;
}

/* ---- -selftest ------------------------------------------------------------------------------------- */

/* 造一帧 BGRA：整帧底色 bg（R,G,B 三通道），在 (bx,by) 处一个 bs x bs 的方块 blk。 */
static void
wb_st_fill (uint8_t *buf, uint32_t pitch, uint32_t w, uint32_t h, const uint8_t bg[3], const uint8_t blk[3],
            int bx, int by, int bs)
{
   for (uint32_t y = 0u; y < h; y++) {
      uint8_t *row = buf + (size_t)y * pitch;

      for (uint32_t x = 0u; x < w; x++) {
         uint8_t *p = row + (size_t)x * 4u;
         const int in = bs > 0 && (int)x >= bx && (int)x < bx + bs && (int)y >= by && (int)y < by + bs;
         const uint8_t *c = in ? blk : bg;

         p[0] = c[2]; /* B */
         p[1] = c[1]; /* G */
         p[2] = c[0]; /* R */
         p[3] = 255u;
      }
   }
}

/* 在 (bx,by) 处画一个 bw x bh 的纯色矩形（不碰矩形之外的像素）。 */
static void
wb_st_rect (uint8_t *buf, uint32_t pitch, uint32_t w, uint32_t h, const uint8_t blk[3], int bx, int by, int bw,
            int bh)
{
   for (int y = by; y < by + bh; y++) {
      uint8_t *row;

      if (y < 0 || (uint32_t)y >= h) {
         continue;
      }
      row = buf + (size_t)y * pitch;
      for (int x = bx; x < bx + bw; x++) {
         uint8_t *p;

         if (x < 0 || (uint32_t)x >= w) {
            continue;
         }
         p = row + (size_t)x * 4u;
         p[0] = blk[2]; /* B */
         p[1] = blk[1]; /* G */
         p[2] = blk[0]; /* R */
         p[3] = 255u;
      }
   }
}

/* HDR10 合成帧：底为灰阶 bg，四块 200x200 在 y=440，横排居中、间隔 40；reversed 时亮度顺序左右颠倒。 */
static void
wb_st_hdr10 (uint8_t *buf, uint32_t pitch, uint32_t w, uint32_t h, uint8_t bg, const uint8_t level[4], int reversed)
{
   const uint32_t total = CAP_WB_HDR10_BLOCK_PX * 4u + CAP_WB_HDR10_GAP_PX * 3u;
   const int x0 = (int)((w - total) / 2u);
   const int y0 = 440;
   const uint8_t bg3[3] = { bg, bg, bg };

   wb_st_fill(buf, pitch, w, h, bg3, bg3, 0, 0, 0);
   for (int i = 0; i < 4; i++) {
      const int idx = reversed ? 3 - i : i;
      const int bx = x0 + i * ((int)CAP_WB_HDR10_BLOCK_PX + (int)CAP_WB_HDR10_GAP_PX);
      const uint8_t lv = level[idx];
      const uint8_t lv3[3] = { lv, lv, lv };

      wb_st_rect(buf, pitch, w, h, lv3, bx, y0, (int)CAP_WB_HDR10_BLOCK_PX, (int)CAP_WB_HDR10_BLOCK_PX);
   }
}

void
cap_wb_selftest (cap_wb_st_fn st)
{
   const uint32_t w = 1920u;
   const uint32_t h = 1080u;
   const uint32_t pitch = w * 4u;
   uint8_t *buf;
   cap_region in;
   cap_wb_map map;
   const char *why = "none";
   char detail[160];

   buf = (uint8_t *)malloc((size_t)pitch * (size_t)h);
   if (buf == NULL) {
      st("wb-alloc", 0, "out of memory");
      return;
   }

   /* 1. 区域换算：1920 桌面到 1920 输出、3840 桌面到 1920 输出、带原点的副屏、向内取整 */
   in.x = 0;
   in.y = 0;
   in.w = 1920;
   in.h = 1080;
   cap_wb_map_region(0, 0, 1920u, 1080u, 1920u, 1080u, &in, &map, &why);
   snprintf(detail, sizeof(detail), "%ld,%ld,%ld,%ld", (long)map.x, (long)map.y, (long)map.w, (long)map.h);
   st("wb-map-1920-to-1920", map.x == 0 && map.y == 0 && map.w == 1920 && map.h == 1080, detail);
   in.w = 3840;
   in.h = 2160;
   cap_wb_map_region(0, 0, 3840u, 2160u, 1920u, 1080u, &in, &map, &why);
   snprintf(detail, sizeof(detail), "%ld,%ld,%ld,%ld", (long)map.x, (long)map.y, (long)map.w, (long)map.h);
   st("wb-map-3840-to-1920", map.x == 0 && map.y == 0 && map.w == 1920 && map.h == 1080, detail);
   in.x = 1920 + 480;
   in.y = 270;
   in.w = 960;
   in.h = 540;
   cap_wb_map_region(1920, 0, 1920u, 1080u, 1920u, 1080u, &in, &map, &why);
   snprintf(detail, sizeof(detail), "%ld,%ld,%ld,%ld", (long)map.x, (long)map.y, (long)map.w, (long)map.h);
   st("wb-map-offset-monitor", map.x == 480 && map.y == 270 && map.w == 960 && map.h == 540, detail);
   in.x = 101;
   in.y = 101;
   in.w = 200;
   in.h = 200;
   cap_wb_map_region(0, 0, 3840u, 2160u, 1920u, 1080u, &in, &map, &why);
   snprintf(detail, sizeof(detail), "%ld,%ld,%ld,%ld", (long)map.x, (long)map.y, (long)map.w, (long)map.h);
   st("wb-map-inward", map.x == 51 && map.y == 51 && map.w == 99 && map.h == 99, detail);
   st("wb-map-null-why", cap_wb_map_region(0, 0, 1920u, 1080u, 1920u, 1080u, &in, &map, NULL) == 0,
      "NULL reason pointer");
   st("wb-map-null-out", cap_wb_map_region(0, 0, 1920u, 1080u, 1920u, 1080u, &in, NULL, &why) == 0,
      "NULL output pointer");

   /* 2. 逐行判定：正常方块通过；一条、两条横线被底色覆盖时失败 */
   {
      static const uint8_t bg[3] = { CAP_BG_R, CAP_BG_G, CAP_BG_B };
      static const uint8_t blk[3] = { CAP_BLOCK_R, CAP_BLOCK_G, CAP_BLOCK_B };
      cap_block b;
      double worst = 0.0;
      uint8_t *row;

      wb_st_fill(buf, pitch, w, h, bg, blk, 100, 500, 48);
      memset(&b, 0, sizeof(b));
      b.x = 100;
      b.y = 500;
      b.w = 48;
      b.h = 48;
      in.x = 0;
      in.y = 0;
      in.w = 1920;
      in.h = 1080;
      st("wb-scene-rows-pass", cap_wb_scene_rows(buf, pitch, w, h, &in, &b, &worst) == 1 && worst >= 0.9,
         "48 rows of the block colour");
      /* 第 520 行整行换成底色：该行比例 0 */
      row = buf + (size_t)520 * pitch;
      for (int x = 100; x < 148; x++) {
         uint8_t *p = row + (size_t)x * 4u;
         p[0] = bg[2];
         p[1] = bg[1];
         p[2] = bg[0];
      }
      st("wb-scene-rows-1line-fail", cap_wb_scene_rows(buf, pitch, w, h, &in, &b, &worst) == 0 && worst < 0.9,
         "one line of the block colour is replaced");
      /* 再换第 521 行：两条都错 */
      row = buf + (size_t)521 * pitch;
      for (int x = 100; x < 148; x++) {
         uint8_t *p = row + (size_t)x * 4u;
         p[0] = bg[2];
         p[1] = bg[1];
         p[2] = bg[0];
      }
      st("wb-scene-rows-2line-fail", cap_wb_scene_rows(buf, pitch, w, h, &in, &b, &worst) == 0, "");
   }

   /* 3. 居中：方块中心与判读区域中心相差 0 与 3 像素 */
   {
      cap_region r;
      cap_block b;

      r.x = 480;
      r.y = 270;
      r.w = 960;
      r.h = 540;
      b.x = 480 + (960 - 48) / 2;
      b.y = 270 + (540 - 48) / 2;
      b.w = 48;
      b.h = 48;
      st("wb-center-in", cap_wb_center_ok(&r, &b, CAP_WB_CENTER_TOL) == 1, "the block is centered");
      b.x += 3;
      st("wb-center-off3", cap_wb_center_ok(&r, &b, CAP_WB_CENTER_TOL) == 0, "the block is 3 pixels to the right");
   }

   /* 4. 连拍：先动后停通过；一直不动失败；一直在动失败；来回动一次失败；纵坐标在末两帧变化失败；
    * 纵坐标偏中心 3 像素失败；还有 NULL 入参的防御 */
   {
      static const int32_t seq_ok_x[6] = { 100, 110, 120, 120, 120, 120 };
      static const int32_t seq_ok_y[6] = { 100, 100, 100, 100, 100, 100 };
      static const int32_t seq_still_x[4] = { 480, 480, 480, 480 };
      static const int32_t seq_still_y[4] = { 270, 270, 270, 270 };
      static const int32_t seq_move_x[6] = { 100, 110, 120, 130, 140, 150 };
      static const int32_t seq_move_y[6] = { 100, 100, 100, 100, 100, 100 };
      static const int32_t seq_turn_x[5] = { 100, 110, 120, 115, 115 };
      static const int32_t seq_turn_y[5] = { 100, 100, 100, 100, 100 };
      static const int32_t seq_y_end_x[5] = { 100, 110, 120, 120, 120 };
      static const int32_t seq_y_end_y[5] = { 100, 100, 100, 100, 103 };
      static const int32_t seq_y_center_x[4] = { 100, 110, 120, 120 };
      static const int32_t seq_y_center_y[4] = { 100, 100, 103, 103 };
      int32_t dir = 0;
      int32_t stop = 0;
      int32_t stop_y = 0;
      const char *mwhy = "none";

      st("wb-motion-stop-pass",
         cap_wb_motion_verdict(seq_ok_x, seq_ok_y, 6u, 120, 100, CAP_WB_CENTER_TOL, &dir, &stop, &stop_y,
                               &mwhy) == 1 && dir == 1 && stop == 0 && stop_y == 0,
         "the block moves then stops at 120,100");
      mwhy = "none";
      st("wb-motion-still-fail",
         cap_wb_motion_verdict(seq_still_x, seq_still_y, 4u, 480, 270, CAP_WB_CENTER_TOL, &dir, &stop, &stop_y,
                               &mwhy) == 0 && strcmp(mwhy, "the block never moved") == 0, mwhy);
      mwhy = "none";
      st("wb-motion-still-move-fail",
         cap_wb_motion_verdict(seq_move_x, seq_move_y, 6u, 150, 100, CAP_WB_CENTER_TOL, &dir, &stop, &stop_y,
                               &mwhy) == 0 && strcmp(mwhy, "the block was still moving at the end") == 0, mwhy);
      mwhy = "none";
      st("wb-motion-turn-fail",
         cap_wb_motion_verdict(seq_turn_x, seq_turn_y, 5u, 115, 100, CAP_WB_CENTER_TOL, &dir, &stop, &stop_y,
                               &mwhy) == 0 && strcmp(mwhy, "the block changed direction") == 0, mwhy);
      mwhy = "none";
      st("wb-motion-y-end-fail",
         cap_wb_motion_verdict(seq_y_end_x, seq_y_end_y, 5u, 120, 100, CAP_WB_CENTER_TOL, &dir, &stop, &stop_y,
                               &mwhy) == 0 && strcmp(mwhy, "the block was still moving at the end") == 0 &&
            stop_y == 3, mwhy);
      mwhy = "none";
      st("wb-motion-y-center-fail",
         cap_wb_motion_verdict(seq_y_center_x, seq_y_center_y, 4u, 120, 100, CAP_WB_CENTER_TOL, &dir, &stop,
                               &stop_y, &mwhy) == 0 && strcmp(mwhy, "the last frame is not centered") == 0, mwhy);
      st("wb-motion-null-why", cap_wb_motion_verdict(seq_ok_x, seq_ok_y, 6u, 120, 100, CAP_WB_CENTER_TOL, &dir,
                                                      &stop, &stop_y, NULL) == 0, "NULL reason pointer");
   }

   /* 5. HDR10 合成帧：正确；底为 sRGB 26 失败；四块顺序颠倒失败；码值整体偏 5 失败 */
   {
      static const uint8_t good[4] = { 130, 148, 167, 177 };
      static const uint8_t shifted[4] = { 135, 153, 172, 182 };
      cap_wb_hdr10 hres;
      const char *jwhy = "none";

      wb_st_hdr10(buf, pitch, w, h, 77, good, 0);
      in.x = 0;
      in.y = 0;
      in.w = 1920;
      in.h = 1080;
      st("wb-hdr10-pass",
         cap_wb_hdr10_judge(buf, pitch, w, h, &in, 1920u, 1080u, 1920u, 1080u, &hres, &jwhy) == 1 &&
            hres.box_found[0] && hres.box_found[3], jwhy);
      wb_st_hdr10(buf, pitch, w, h, 26, good, 0);
      jwhy = "none";
      st("wb-hdr10-bg-srgb26-fail",
         cap_wb_hdr10_judge(buf, pitch, w, h, &in, 1920u, 1080u, 1920u, 1080u, &hres, &jwhy) == 0 &&
            strcmp(jwhy, "the background level is missing") == 0, jwhy);
      wb_st_hdr10(buf, pitch, w, h, 77, good, 1);
      jwhy = "none";
      st("wb-hdr10-order-fail",
         cap_wb_hdr10_judge(buf, pitch, w, h, &in, 1920u, 1080u, 1920u, 1080u, &hres, &jwhy) == 0, jwhy);
      wb_st_hdr10(buf, pitch, w, h, 82, shifted, 0);
      jwhy = "none";
      st("wb-hdr10-plus5-fail",
         cap_wb_hdr10_judge(buf, pitch, w, h, &in, 1920u, 1080u, 1920u, 1080u, &hres, &jwhy) == 0, jwhy);
      st("wb-hdr10-null-why",
         cap_wb_hdr10_judge(buf, pitch, w, h, &in, 1920u, 1080u, 1920u, 1080u, &hres, NULL) == 0,
         "NULL reason pointer");
      st("wb-hdr10-null-res",
         cap_wb_hdr10_judge(buf, pitch, w, h, &in, 1920u, 1080u, 1920u, 1080u, NULL, &jwhy) == 0,
         "NULL result pointer");
   }

   /* 6. 取帧几何：1920x1080 通过；宽高上限、行距与字节数不符时拒绝 */
   {
      static const uint32_t ok_w = 1920u, ok_h = 1080u;
      const uint32_t ok_stride = ok_w * 4u;
      const uint32_t ok_bytes = ok_stride * ok_h;

      st("wb-size-ok", cap_wb_frame_size_ok(ok_w, ok_h, ok_stride, ok_bytes) == 1, "1920x1080 ARGB888");
      st("wb-size-wide", cap_wb_frame_size_ok(3840u, 1080u, 3840u * 4u, 3840u * 4u * 1080u) == 0,
         "3840 wide is refused");
      st("wb-size-stride", cap_wb_frame_size_ok(ok_w, ok_h, ok_stride + 4u, (ok_stride + 4u) * ok_h) == 0,
         "stride is not 4 bytes per pixel");
   }

   /* 7. 原因码的处置与名字：开关、未点亮、未就绪判 SKIP；超时、FIFO 满、尾段被写、两种极性都不是判 FAIL */
   {
      struct {
         const char *name;
         uint32_t why;
         int want;
      } cases[] = {
         { "wb-why-phys-off-skip", RKG_DISP_WB_PHYS_ACCESS_OFF, CAP_WB_WHY_SKIP },
         { "wb-why-port-off-skip", RKG_DISP_WB_PORT_OFF, CAP_WB_WHY_SKIP },
         { "wb-why-polarity-skip", RKG_DISP_WB_POLARITY, CAP_WB_WHY_SKIP },
         { "wb-why-mmu-skip", RKG_DISP_WB_MMU_NOT_READY, CAP_WB_WHY_SKIP },
         { "wb-why-timeout-fail", RKG_DISP_WB_FS_TIMEOUT, CAP_WB_WHY_FAIL },
         { "wb-why-fifo-fail", RKG_DISP_WB_FIFO_FULL, CAP_WB_WHY_FAIL },
         { "wb-why-tail-fail", RKG_DISP_WB_TAIL_DIRTY, CAP_WB_WHY_FAIL },
         { "wb-why-calib-bad-fail", RKG_DISP_WB_CALIB_BAD, CAP_WB_WHY_FAIL },
         { "wb-why-read-range-fail", RKG_DISP_WB_READ_RANGE, CAP_WB_WHY_FAIL },
         { "wb-why-not-latched-fail", RKG_DISP_WB_NOT_LATCHED, CAP_WB_WHY_FAIL },
         { "wb-why-no-write-fail", RKG_DISP_WB_NO_WRITE, CAP_WB_WHY_FAIL },
         { "wb-why-unknown-fail", 0xFFFFFFFFu, CAP_WB_WHY_FAIL },
      };

      for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
         snprintf(detail, sizeof(detail), "%s -> %s", cases[i].name, cap_wb_why_name(cases[i].why));
         st(cases[i].name, cap_wb_why_kind(cases[i].why) == cases[i].want, detail);
      }
      st("wb-why-name-ok", strcmp(cap_wb_why_name(RKG_DISP_WB_OK), "ok") == 0, cap_wb_why_name(RKG_DISP_WB_OK));
      st("wb-why-name-unknown", strcmp(cap_wb_why_name(0xFFFFFFFFu), "unknown") == 0,
         cap_wb_why_name(0xFFFFFFFFu));
   }

   /* 8. 读出带回的字节数：args_size 是出参字节数（96 字节固定部分 + 数据），不含信封头。开发板实测的一整块读出
    *    （CAP_WB_READ_CHUNK = 1048448 字节）回 args_size 1048544，数据要算成 1048448，按信封头去减会算成 1048416 */
   {
      const uint32_t fixed = (uint32_t)sizeof(rkgpu_esc_disp_wb_out);
      const uint32_t chunk = CAP_WB_READ_CHUNK;

      snprintf(detail, sizeof(detail), "args_size %lu -> %lu, want %lu", (unsigned long)(fixed + chunk),
               (unsigned long)cap_wb_read_got(fixed + chunk), (unsigned long)chunk);
      st("wb-read-got-chunk", cap_wb_read_got(fixed + chunk) == chunk, detail);
      st("wb-read-got-small", cap_wb_read_got(fixed + 64u) == 64u, "96 + 64 -> 64");
      st("wb-read-got-fixed-only", cap_wb_read_got(fixed) == 0u, "96 -> 0");
      st("wb-read-got-short", cap_wb_read_got(fixed - 1u) == 0u && cap_wb_read_got(0u) == 0u, "95 and 0 -> 0");
      /* 一整块读出连信封头正好装进 1 MiB 信封：块长 + 固定部分 + 信封头不超过上限 */
      snprintf(detail, sizeof(detail), "%lu + %lu + %lu <= %lu", (unsigned long)chunk, (unsigned long)fixed,
               (unsigned long)RKGPU_ESC_ARGS_OFFSET, (unsigned long)RKGPU_ESC_MAX_SIZE);
      st("wb-read-chunk-fits", chunk + fixed + RKGPU_ESC_ARGS_OFFSET <= RKGPU_ESC_MAX_SIZE, detail);
   }

   /* 9. HDR10 判读失败时的读数：开发板实测只报 "the background level is missing"、各级读数全 0，
    *    看不出写回出来的像素是什么。整帧仍是驱动的 0x5A 哨兵时判读同样只说缺底色，读数摘要要把它认成“一笔没写”；
    *    写了一半时认成“只写了一部分”；正确的画面里没有哨兵，最常见的值是底色；五个取样点落在底色与四块上。 */
   {
      static const uint8_t good[4] = { 130, 148, 167, 177 };
      const cap_region whole = { 0, 0, 1920, 1080 };
      cap_wb_stats wst;
      cap_wb_hdr10 hres;
      const char *jwhy = "none";
      const char *uw;
      int32_t xs[CAP_WB_HDR10_LEVELS];
      int32_t ys[CAP_WB_HDR10_LEVELS];
      uint32_t bg_word = 0u;
      int pts_ok;
      int lv_ok = 1;

      memset(buf, 0x5A, (size_t)pitch * (size_t)h);
      (void)cap_wb_hdr10_judge(buf, pitch, w, h, &whole, 1920u, 1080u, 1920u, 1080u, &hres, &jwhy);
      uw = (cap_wb_frame_stats(buf, pitch, w, h, &whole, &wst) == 1) ? cap_wb_unwritten_why(&wst) : NULL;
      snprintf(detail, sizeof(detail), "judge '%s'; pixels %llu sentinel %llu top 0x%08lX:%llu; why '%s'", jwhy,
               (unsigned long long)wst.pixels, (unsigned long long)wst.sentinel, (unsigned long)wst.top[0],
               (unsigned long long)wst.top_count[0], (uw != NULL) ? uw : "null");
      st("wb-read-sentinel-unwritten",
         strcmp(jwhy, "the background level is missing") == 0 && wst.pixels == (uint64_t)w * h &&
            wst.sentinel == wst.pixels && wst.ntop == 1u && wst.top[0] == CAP_WB_SENTINEL_WORD &&
            wst.top_count[0] == wst.pixels && uw != NULL &&
            strcmp(uw, "the writeback wrote nothing into the judge region (every pixel is still the 0x5A sentinel)") == 0,
         detail);

      wb_st_hdr10(buf, pitch, w, h, 77, good, 0);
      memset(buf + (size_t)pitch * (h / 2u), 0x5A, (size_t)pitch * (h - h / 2u));
      uw = (cap_wb_frame_stats(buf, pitch, w, h, &whole, &wst) == 1) ? cap_wb_unwritten_why(&wst) : NULL;
      snprintf(detail, sizeof(detail), "sentinel %llu of %llu; why '%s'", (unsigned long long)wst.sentinel,
               (unsigned long long)wst.pixels, (uw != NULL) ? uw : "null");
      st("wb-read-half-unwritten",
         wst.sentinel == (uint64_t)w * (h - h / 2u) && uw != NULL &&
            strcmp(uw, "the writeback left part of the judge region unwritten (some pixels are still the 0x5A "
                       "sentinel)") == 0,
         detail);

      wb_st_hdr10(buf, pitch, w, h, 77, good, 0);
      memcpy(&bg_word, buf, sizeof(bg_word));
      uw = (cap_wb_frame_stats(buf, pitch, w, h, &whole, &wst) == 1) ? cap_wb_unwritten_why(&wst) : NULL;
      snprintf(detail, sizeof(detail), "sentinel %llu zero %llu ntop %lu top 0x%08lX:%llu (bg 0x%08lX)",
               (unsigned long long)wst.sentinel, (unsigned long long)wst.zero, (unsigned long)wst.ntop,
               (unsigned long)wst.top[0], (unsigned long long)wst.top_count[0], (unsigned long)bg_word);
      st("wb-read-good-frame", uw == NULL && wst.sentinel == 0u && wst.zero == 0u && wst.ntop == CAP_WB_STATS_TOP &&
                                  wst.top[0] == bg_word &&
                                  wst.top_count[0] == (uint64_t)w * h - 4u * CAP_WB_HDR10_BLOCK_PX * CAP_WB_HDR10_BLOCK_PX,
         detail);

      pts_ok = cap_wb_hdr10_points(1920u, 1080u, 1920u, 1080u, xs, ys);
      for (uint32_t k = 0u; pts_ok && k < CAP_WB_HDR10_LEVELS; k++) {
         const uint8_t *p = buf + (size_t)ys[k] * pitch + (size_t)xs[k] * 4u;
         const uint8_t want = (k == 0u) ? 77u : good[k - 1u];

         lv_ok = lv_ok && p[0] == want && p[1] == want && p[2] == want;
      }
      snprintf(detail, sizeof(detail), "%ld,%ld %ld,%ld %ld,%ld %ld,%ld %ld,%ld", (long)xs[0], (long)ys[0],
               (long)xs[1], (long)ys[1], (long)xs[2], (long)ys[2], (long)xs[3], (long)ys[3], (long)xs[4], (long)ys[4]);
      st("wb-read-points-1080", pts_ok && lv_ok && xs[0] == 960 && ys[0] == 220 && xs[1] == 600 && ys[1] == 540 &&
                                   xs[2] == 840 && xs[3] == 1080 && xs[4] == 1320 && ys[4] == 540,
         detail);
      /* 3840x2160 的桌面缩成 1920x1080 的写回输出：桌面点 (1920,490) 与 (1560,1080) 各减半 */
      pts_ok = cap_wb_hdr10_points(3840u, 2160u, 1920u, 1080u, xs, ys);
      snprintf(detail, sizeof(detail), "bg %ld,%ld l1 %ld,%ld", (long)xs[0], (long)ys[0], (long)xs[1], (long)ys[1]);
      st("wb-read-points-4k-half", pts_ok && xs[0] == 960 && ys[0] == 245 && xs[1] == 780 && ys[1] == 540, detail);
      st("wb-read-points-narrow", cap_wb_hdr10_points(800u, 600u, 800u, 600u, xs, ys) == 0,
         "800 wide cannot hold the four blocks");
      st("wb-read-stats-null", cap_wb_frame_stats(NULL, pitch, w, h, &whole, &wst) == 0 && wst.pixels == 0u &&
                                  cap_wb_unwritten_why(&wst) == NULL && cap_wb_unwritten_why(NULL) == NULL,
         "null frame");
   }

   free(buf);
}
