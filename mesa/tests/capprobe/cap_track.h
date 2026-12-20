/*
 * gpu-win/mesa/tests/capprobe/cap_track.h：跟踪灰块位置、判回退的纯函数。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D3D-PRES-CAPT
 *
 * 用途：capprobe -track 在开发板上用桌面复制截 vkswap 的客户区，逐帧找出灰块的横坐标，判有没有往回跳。
 * 灰块的位置由 vkswap.c 的 mark_x 按时间算（MARK_SPEED_PX_S 240 像素/秒、MARK_SIDE 48），到两端折返；
 * 往回跳只能来自较旧的一帧被显示。
 *
 * 只依赖 C 标准头，不调系统接口，所以可以在电脑上以合成缓冲直接单测（capprobe -selftest）。
 *
 * 窗口像素换成帧像素（cap_track_scale_geom）：-side 与 -speed 按 vkswap 自己的窗口像素给。capprobe 是 per-monitor
 * DPI 感知的，客户区与帧都是物理像素；vkswap 不声明 DPI 感知，dwm 把它的画面按"显示器 DPI / 窗口 DPI"拉伸
 * （开发板 Pixio 4K 缩放 150%：客户区 480x270 → 720x405，灰块 48 → 72，240 → 360 像素/秒）。下文的 side、
 * R 与 v 都是换算之后、帧里的值。
 *
 * 认灰块：
 *   - 取客户区中间的一段行：起点 (h - side) / 2 + side / 4，共 side / 2 行（vkswap 把灰块放在
 *     (h - side) / 2，取它的中间一半）。逐列求亮度和，得到 w 个列值。8 位帧取 R+G+B；FP16 帧把三个
 *     半精度分量换成浮点相加，非数、无穷与负值按 0。
 *   - 底色取列值的中位数，峰值取最大值。对比不足时判 noblock：8 位帧"峰值减底色"小于 12
 *     （cap_judge.h 每通道容差 CAP_BG_TOL 4 的三通道和），FP16 帧"峰值不到底色的 1.5 倍"
 *     （vkswap 的底色 40 尼特、灰块 80 尼特，比值 2，取 1 与 2 的中点）。
 *   - 阈值取底色与峰值的中点，高于阈值的列连成段：恰有一段且段宽在 side - 8～side + 8
 *     （cap_judge.h 方块外接框的同一容差）时，段的起点就是灰块的横坐标；否则 noblock 并给出原因
 *     （no contrast、no run、several runs、width <段宽>）。
 *
 * 判回退：输入是按时刻排好的 (t, x) 序列，x 为空表示这一帧没有认出灰块；x 是横坐标计数器，
 * 取值 0～R（R 是客户区宽减灰块边长），v 是 -speed，容差 2 像素。
 *   1. 认不出灰块的帧计 noblock，跳过，不参与比较。
 *   2. 第一帧认出的只记下位置。之后每一帧与上一个认出的帧比较，位移 d = x - x_prev。
 *   3. d = 0：计 stalls（dwm 两次合成之间灰块没动），方向不变。
 *   4. 还没有方向时，第一个非零的 d 定方向。
 *   5. d 与方向同号：正常。
 *   6. d 与方向反号：设 edge 为方向所朝的端点（方向为正时是计数器上限 R，为负时是 0）。
 *      |edge - x_prev| <= v * (t - t_prev) + 2 时是到端点折返，计 turns，方向取反，并按第 8 条
 *      等下一帧确认；否则计 backsteps，回退的像素数 |d| 取最大值记 max_back_px，第一次的时刻记
 *      first_back_us，方向不变。
 *   7. 晚认出的折返：真正的折返点落在两次截图之间时，截到的"最远一帧"已经离开端点，离端点可能超过
 *      第 6 条的余量，这一帧之后的第一个反向位移会被判为回退。所以第 6 条判回退时，上一帧离端点不超过
 *      两倍余量的，记下判它之前的回退汇总；下一个非零位移若仍是反向（灰块确实掉头了），撤回这次回退，
 *      改计 turns、方向取反，这一帧的结论是 turn。下一个非零位移回到原方向时这次回退成立。
 *      开发板实测 hdr10：折返前 638、639，之后 633、627、621；没有这一条时 633 判回退、
 *      方向没翻过来，之后往左的正常移动全被判成回退（一步 52 次）。逐帧行里那一帧已经打成 back，汇总按撤回后的数。
 *   8. 折返的下一帧确认：旧帧恰在端点附近（离端点不到一个采样间隔的行程）时也会满足第 6 条，单看
 *      前一帧分不出折返与旧帧。第 6 条判折返时记下那一帧的位置与时刻；下一个非零位移仍向新方向时
 *      折返成立，回到原方向时撤回这次折返、按旧帧那一帧改记一次回退（时刻与幅度取旧帧的），方向
 *      恢复原方向。下一帧回到原方向以后按正常移动继续判。折返之后紧跟一帧同样旧或更旧的帧时仍会
 *      确认折返，这一种分不出（见下面的限制）。
 *
 * 限制：旧帧之后紧跟一帧同样旧或更旧的帧时，第 8 条会把它们当作折返（少计一次回退、方向错一次，
 * 到下一次折返前的正常移动被判回退，与没有第 7 条时的错法相同）；位置只到端点附近时，同向的旧帧
 * 与真的折返没有可区分的信息。
 *
 * 内容时差（cap_track_lag_ms，只记录、不参与判定）：这一帧的内容比"前一帧按 v 匀速走到这一帧的时刻"
 * 落后多少毫秒，lag = (t - t_prev) - dir * (x - x_prev) / v。匀速时约为 0；stall 时等于两帧的间隔；
 * 回退 |d| 时是间隔加 |d| / v；前一帧显示了更新的内容（跳前）时为负。开发板实测的读数里
 * back 与 stall 的 lag 都约 33 ms（60 Hz 的两个刷新周期），它们是同一件事：前一帧比相邻帧超前了两帧，
 * 取帧间隔 16.7 ms 时表现为回退 6 像素，33.3 ms 时表现为 stall。所以取帧率掉到约 30 帧/秒时，同样的
 * 前后颠倒只计 stall、不计 backsteps，汇总行（cap_track_format_lag）把两种的 lag 范围一并写出。
 */
#ifndef GPUWIN_CAP_TRACK_H
#define GPUWIN_CAP_TRACK_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 判回退与折返的像素容差 */
#define CAP_TRACK_TOL_PX 2
/* 8 位帧的对比下限：cap_judge.h 的 CAP_BG_TOL（4）的三通道和 */
#define CAP_TRACK_U8_CONTRAST 12.0
/* FP16 帧的对比下限：峰值至少是底色的 1.5 倍 */
#define CAP_TRACK_F16_RATIO 1.5
/* 段宽容差，与 cap_judge.h 方块外接框的容差相同 */
#define CAP_TRACK_SIDE_TOL 8

/* 认灰块失败的原因 */
enum {
   CAP_TRACK_R_NONE = 0,
   CAP_TRACK_R_NO_CONTRAST,
   CAP_TRACK_R_NO_RUN,
   CAP_TRACK_R_SEVERAL_RUNS,
   CAP_TRACK_R_WIDTH,      /* 恰有一段而段宽不对，run_width 有效 */
   CAP_TRACK_R_INVALID,    /* 缓冲或参数无效 */
   CAP_TRACK_R_NO_MEMORY,
   CAP_TRACK_R_EMPTY,
};

/* 一帧的定位结果 */
typedef struct cap_track_scan {
   int found;           /* 1 = 认出灰块，x 有效 */
   int32_t x;           /* 灰块左边界的列号（客户区内坐标） */
   int reason;          /* found 为 0 时的原因，取 CAP_TRACK_R_* */
   uint32_t run_width;  /* reason 为 CAP_TRACK_R_WIDTH 时的段宽 */
   double bg;           /* 底色：列值的中位数 */
   double peak;         /* 峰值：列值的最大值 */
} cap_track_scan;

/* 每一帧的判读结论，用于逐帧行 */
enum {
   CAP_TRACK_V_OK = 0,
   CAP_TRACK_V_STALL,
   CAP_TRACK_V_TURN,
   CAP_TRACK_V_BACK,
   CAP_TRACK_V_NOBLOCK,
};

/* 一次运行的状态与汇总 */
typedef struct cap_track_run {
   uint32_t frames;        /* 收到的帧数，含认不出灰块的帧 */
   uint32_t valid;         /* 认出灰块的帧数 */
   uint32_t noblock;
   uint32_t stalls;
   uint32_t turns;
   uint32_t backsteps;
   uint32_t max_back_px;
   int64_t first_back_us;  /* 第一次回退的时刻，-1 表示没有 */
   /* 以下为判读的内部状态 */
   uint32_t range_px;      /* R = 客户区宽 - 灰块边长 */
   double speed_px_s;
   int have_prev;
   int64_t prev_us;
   int32_t prev_x;
   int dir;                /* -1 向左、0 还没有方向、1 向右 */
   /* 第 7 条：上一次 back 可能是晚认出的折返时为 1，下面是判它之前的回退汇总（撤回时恢复） */
   int undo_armed;
   uint32_t undo_backsteps;
   uint32_t undo_max_back_px;
   int64_t undo_first_back_us;
   double undo_back_lag_min_ms, undo_back_lag_max_ms;
   /* 第 8 条：上一次按端点判的折返等下一帧确认时为 1，下面是那一帧的位置与时刻（确认新方向
    * 时清掉；下一帧回到原方向时撤回折返、按这一帧改记回退） */
   int turn_pending;
   int turn_pending_dir;
   int32_t turn_pending_x;
   int64_t turn_pending_us;
   int32_t turn_pending_prev_x;
   int64_t turn_pending_prev_us;
   /* 最近一次 cap_track_add 计入的那一帧之前的那个认出帧（逐帧行打印用）与这一帧的内容时差。
    * last_has_prev 为 0 表示这一帧是第一个认出的帧或认不出；last_has_lag 为 0 表示没有内容时差
    * （第一帧、定方向之前、折返帧） */
   int last_has_prev;
   int32_t last_prev_x;
   int64_t last_prev_us;
   int last_has_lag;
   double last_lag_ms;
   /* back 与 stall 两种结论的内容时差范围（毫秒，个数就是 backsteps 与 stalls），相邻认出帧的间隔 */
   double back_lag_min_ms, back_lag_max_ms;
   double stall_lag_min_ms, stall_lag_max_ms;
   uint32_t intervals;
   int64_t interval_sum_us;
   int64_t interval_max_us;
} cap_track_run;

const char *cap_track_reason_name(int reason);

const char *cap_track_verdict_name(int verdict);

/* 帧里的灰块边长、速度与行程 */
typedef struct cap_track_geom {
   double scale;        /* 显示器 DPI / 窗口 DPI；有一个取不到（0）时为 1 */
   uint32_t side_px;    /* -side 乘 scale，四舍五入 */
   double speed_px_s;   /* -speed 乘 scale */
   uint32_t range_px;   /* R = 客户区宽 - side_px */
} cap_track_geom;

/* -side、-speed（窗口像素）按 mon_dpi / win_dpi 换成帧里的像素；cw、ch 是客户区在帧里的尺寸（物理像素）。
 * 返回 1 成功；0 表示换算后的灰块小于 8 像素或不比客户区小（geom 仍写出，range_px 为 0） */
static int
cap_track_scale_geom(uint32_t side, double speed_px_s, uint32_t win_dpi, uint32_t mon_dpi, uint32_t cw,
                     uint32_t ch, cap_track_geom *g)
{
   const double scale = win_dpi != 0u && mon_dpi != 0u ? (double)mon_dpi / (double)win_dpi : 1.0;

   g->scale = scale;
   g->side_px = (uint32_t)((double)side * scale + 0.5);
   g->speed_px_s = speed_px_s * scale;
   g->range_px = 0u;
   if (g->side_px < 8u || cw <= g->side_px || ch <= g->side_px) {
      return 0;
   }
   g->range_px = cw - g->side_px;
   return 1;
}

/* 半精度浮点换成双精度：非数、无穷与负值按 0，判亮度只认有限的非负值 */
static double
cap_track_half(uint16_t h)
{
   const uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
   const uint32_t e = ((uint32_t)h >> 10) & 0x1fu;
   uint32_t m = (uint32_t)h & 0x3ffu;
   uint32_t bits;
   float f;
   double v;

   if (e == 0u) {
      if (m == 0u) {
         bits = sign;
      } else {
         /* 非规格化：左移到 10 位隐含位，指数按移位数减小 */
         uint32_t shift = 0u;
         while ((m & 0x400u) == 0u) {
            m <<= 1;
            shift++;
         }
         m &= 0x3ffu;
         bits = sign | ((113u - shift) << 23) | (m << 13);
      }
   } else if (e == 0x1fu) {
      bits = sign | 0x7f800000u | (m << 13);
   } else {
      bits = sign | ((e + 112u) << 23) | (m << 13);
   }
   memcpy(&f, &bits, sizeof(f));
   v = (double)f;
   if (!(v > 0.0) || !(v < 1.0e30)) {
      return 0.0;
   }
   return v;
}

/* 列值的中位数（偶数个取中间两个的平均）与最大值，再按上面的规则找段 */
static int
cap_track_cmp_double(const void *a, const void *b)
{
   const double x = *(const double *)a;
   const double y = *(const double *)b;

   if (x < y) {
      return -1;
   }
   if (x > y) {
      return 1;
   }
   return 0;
}

static int
cap_track_from_columns(const double *col, double *sorted, uint32_t w, uint32_t side, int fp16,
                       cap_track_scan *out)
{
   double bg, peak, threshold;
   uint32_t i, runs = 0u, run_start = 0u, run_len = 0u, only_start = 0u, only_len = 0u;
   int in_run = 0;

   if (out == NULL) {
      return 0;
   }
   memset(out, 0, sizeof(*out));
   out->x = -1;
   out->reason = CAP_TRACK_R_NONE;
   if (col == NULL || sorted == NULL || w == 0u) {
      out->reason = CAP_TRACK_R_EMPTY;
      return 1;
   }
   memcpy(sorted, col, (size_t)w * sizeof(*sorted));
   qsort(sorted, (size_t)w, sizeof(*sorted), cap_track_cmp_double);
   bg = (w & 1u) != 0u ? sorted[w / 2u] : 0.5 * (sorted[w / 2u - 1u] + sorted[w / 2u]);
   peak = sorted[w - 1u];
   out->bg = bg;
   out->peak = peak;
   if (fp16) {
      if (peak < CAP_TRACK_F16_RATIO * bg) {
         out->reason = CAP_TRACK_R_NO_CONTRAST;
         return 1;
      }
   } else if (peak - bg < CAP_TRACK_U8_CONTRAST) {
      out->reason = CAP_TRACK_R_NO_CONTRAST;
      return 1;
   }
   threshold = 0.5 * (bg + peak);
   for (i = 0u; i < w; i++) {
      if (col[i] > threshold) {
         if (!in_run) {
            in_run = 1;
            run_start = i;
            run_len = 0u;
         }
         run_len++;
      } else if (in_run) {
         in_run = 0;
         runs++;
         only_start = run_start;
         only_len = run_len;
         if (runs > 1u) {
            break;
         }
      }
   }
   if (in_run) {
      runs++;
      only_start = run_start;
      only_len = run_len;
   }
   if (runs == 0u) {
      out->reason = CAP_TRACK_R_NO_RUN;
      return 1;
   }
   if (runs > 1u) {
      out->reason = CAP_TRACK_R_SEVERAL_RUNS;
      return 1;
   }
   if (only_len + CAP_TRACK_SIDE_TOL < side || only_len > side + CAP_TRACK_SIDE_TOL) {
      out->reason = CAP_TRACK_R_WIDTH;
      out->run_width = only_len;
      return 1;
   }
   out->found = 1;
   out->x = (int32_t)only_start;
   return 1;
}

/* 8 位 BGRA 帧（自上而下，pitch 是行距）：逐列求 R+G+B 之和后找段。
 * 返回 1 表示已判读（out 有效，found 说明认没认出），0 表示参数无效。 */
static int
cap_track_find_u8(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, uint32_t side,
                  cap_track_scan *out)
{
   double *col, *sorted;
   uint32_t row0, rows, y, x;
   int r;

   if (bgra == NULL || out == NULL || w == 0u || h <= side || side < 8u || pitch < w * 4u) {
      return 0;
   }
   col = (double *)calloc((size_t)w, sizeof(*col));
   sorted = (double *)malloc((size_t)w * sizeof(*sorted));
   if (col == NULL || sorted == NULL) {
      free(col);
      free(sorted);
      memset(out, 0, sizeof(*out));
      out->x = -1;
      out->reason = CAP_TRACK_R_NO_MEMORY;
      return 1;
   }
   row0 = (h - side) / 2u + side / 4u;
   rows = side / 2u;
   for (y = row0; y < row0 + rows; y++) {
      const uint8_t *row = bgra + (size_t)y * (size_t)pitch;
      for (x = 0u; x < w; x++) {
         const uint8_t *p = row + (size_t)x * 4u;
         col[x] += (double)p[0] + (double)p[1] + (double)p[2];
      }
   }
   r = cap_track_from_columns(col, sorted, w, side, 0, out);
   free(col);
   free(sorted);
   return r;
}

/* FP16 帧（R16G16B16A16_FLOAT，自上而下，pitch 是行距）：取前三个半精度分量相加 */
static int
cap_track_find_f16(const uint8_t *rgba16f, uint32_t pitch, uint32_t w, uint32_t h, uint32_t side,
                   cap_track_scan *out)
{
   double *col, *sorted;
   uint32_t row0, rows, y, x;
   int r;

   if (rgba16f == NULL || out == NULL || w == 0u || h <= side || side < 8u || pitch < w * 8u) {
      return 0;
   }
   col = (double *)calloc((size_t)w, sizeof(*col));
   sorted = (double *)malloc((size_t)w * sizeof(*sorted));
   if (col == NULL || sorted == NULL) {
      free(col);
      free(sorted);
      memset(out, 0, sizeof(*out));
      out->x = -1;
      out->reason = CAP_TRACK_R_NO_MEMORY;
      return 1;
   }
   row0 = (h - side) / 2u + side / 4u;
   rows = side / 2u;
   for (y = row0; y < row0 + rows; y++) {
      const uint8_t *row = rgba16f + (size_t)y * (size_t)pitch;
      for (x = 0u; x < w; x++) {
         const uint8_t *p = row + (size_t)x * 8u;
         uint16_t c[3];
         memcpy(c, p, sizeof(c));
         col[x] += cap_track_half(c[0]) + cap_track_half(c[1]) + cap_track_half(c[2]);
      }
   }
   r = cap_track_from_columns(col, sorted, w, side, 1, out);
   free(col);
   free(sorted);
   return r;
}

static void
cap_track_init(cap_track_run *r, uint32_t range_px, double speed_px_s)
{
   memset(r, 0, sizeof(*r));
   r->range_px = range_px;
   r->speed_px_s = speed_px_s;
   r->first_back_us = -1;
}

/* 内容时差（毫秒）：lag = (t - t_prev) - dir * (x - x_prev) / speed。dir 为 0 时按 1（x 增大的方向）。
 * speed 不大于 0 时回 0 */
static double
cap_track_lag_ms(int64_t prev_us, int32_t prev_x, int64_t t_us, int32_t x, int dir, double speed_px_s)
{
   const double dt_ms = (double)(t_us - prev_us) / 1000.0;
   const double moved_px = (double)((int)x - (int)prev_x) * (dir < 0 ? -1.0 : 1.0);

   if (!(speed_px_s > 0.0)) {
      return 0.0;
   }
   return dt_ms - moved_px * 1000.0 / speed_px_s;
}

/* 把一次 back 或 stall 的内容时差并进范围；n 是并入之前的个数 */
static void
cap_track_lag_range(double *lo, double *hi, uint32_t n, double lag_ms)
{
   if (n == 0u || lag_ms < *lo) {
      *lo = lag_ms;
   }
   if (n == 0u || lag_ms > *hi) {
      *hi = lag_ms;
   }
}

/* 计入一帧。have_x 为 0 表示这一帧没有认出灰块（x 不看）。返回这一帧的结论，取 CAP_TRACK_V_* */
static int
cap_track_add(cap_track_run *r, int64_t t_us, int have_x, int32_t x)
{
   int d, verdict;

   r->frames++;
   r->last_has_prev = 0;
   r->last_has_lag = 0;
   r->last_lag_ms = 0.0;
   if (!have_x) {
      r->noblock++;
      return CAP_TRACK_V_NOBLOCK;
   }
   r->valid++;
   if (!r->have_prev) {
      r->have_prev = 1;
      r->prev_us = t_us;
      r->prev_x = x;
      return CAP_TRACK_V_OK;
   }
   r->last_has_prev = 1;
   r->last_prev_x = r->prev_x;
   r->last_prev_us = r->prev_us;
   r->intervals++;
   r->interval_sum_us += t_us - r->prev_us;
   if (t_us - r->prev_us > r->interval_max_us) {
      r->interval_max_us = t_us - r->prev_us;
   }
   d = (int)x - (int)r->prev_x;
   verdict = CAP_TRACK_V_OK;
   if (d == 0) {
      r->last_has_lag = 1;
      r->last_lag_ms = cap_track_lag_ms(r->prev_us, r->prev_x, t_us, x, r->dir, r->speed_px_s);
      cap_track_lag_range(&r->stall_lag_min_ms, &r->stall_lag_max_ms, r->stalls, r->last_lag_ms);
      r->stalls++;
      verdict = CAP_TRACK_V_STALL;
   } else if (r->dir == 0) {
      r->dir = d > 0 ? 1 : -1;
   } else if (r->turn_pending) {
      if ((d > 0) == (r->dir > 0)) {
         /* 第 8 条：新方向上继续走，上一次折返成立 */
         r->turn_pending = 0;
         r->last_has_lag = 1;
         r->last_lag_ms = cap_track_lag_ms(r->prev_us, r->prev_x, t_us, x, r->dir, r->speed_px_s);
      } else {
         /* 第 8 条：下一帧回到原方向，上一次折返其实是旧帧：撤回折返，按那一帧改记回退
          * （回退的时刻与幅度取那一帧的，不是这一帧的） */
         const int back = r->turn_pending_x >= r->turn_pending_prev_x
                             ? (int)(r->turn_pending_x - r->turn_pending_prev_x)
                             : (int)(r->turn_pending_prev_x - r->turn_pending_x);
         const double lag = cap_track_lag_ms(r->turn_pending_prev_us, r->turn_pending_prev_x,
                                             r->turn_pending_us, r->turn_pending_x,
                                             r->turn_pending_dir, r->speed_px_s);

         r->turns--;
         r->dir = r->turn_pending_dir;
         r->turn_pending = 0;
         r->undo_armed = 0;
         cap_track_lag_range(&r->back_lag_min_ms, &r->back_lag_max_ms, r->backsteps, lag);
         r->backsteps++;
         if ((uint32_t)back > r->max_back_px) {
            r->max_back_px = (uint32_t)back;
         }
         if (r->first_back_us < 0) {
            r->first_back_us = r->turn_pending_us;
         }
         r->last_has_lag = 1;
         r->last_lag_ms = cap_track_lag_ms(r->prev_us, r->prev_x, t_us, x, r->dir, r->speed_px_s);
      }
   } else if ((d > 0) == (r->dir > 0)) {
      /* 与方向同号：正常；上一次 back 若挂着第 7 条，回到原方向说明它是真的回退 */
      r->undo_armed = 0;
      r->last_has_lag = 1;
      r->last_lag_ms = cap_track_lag_ms(r->prev_us, r->prev_x, t_us, x, r->dir, r->speed_px_s);
   } else if (r->undo_armed) {
      /* 第 7 条：上一帧判了回退，这一帧仍是反向，灰块已经掉头：撤回那次回退，记一次折返 */
      r->backsteps = r->undo_backsteps;
      r->max_back_px = r->undo_max_back_px;
      r->first_back_us = r->undo_first_back_us;
      r->back_lag_min_ms = r->undo_back_lag_min_ms;
      r->back_lag_max_ms = r->undo_back_lag_max_ms;
      r->undo_armed = 0;
      r->turns++;
      r->dir = -r->dir;
      verdict = CAP_TRACK_V_TURN;
   } else {
      const int edge = r->dir > 0 ? (int)r->range_px : 0;
      const double margin =
         r->speed_px_s * (double)(t_us - r->prev_us) / 1000000.0 + (double)CAP_TRACK_TOL_PX;
      const int away = edge - (int)r->prev_x;
      const double dist = away < 0 ? -(double)away : (double)away;
      if (dist <= margin) {
         /* 第 8 条：端点附近的折返先记下，下一帧仍向新方向才确认 */
         r->turns++;
         r->turn_pending = 1;
         r->turn_pending_dir = r->dir;
         r->turn_pending_prev_us = r->prev_us;
         r->turn_pending_prev_x = r->prev_x;
         r->turn_pending_us = t_us;
         r->turn_pending_x = x;
         r->dir = -r->dir;
         verdict = CAP_TRACK_V_TURN;
      } else {
         const int back = d < 0 ? -d : d;
         r->undo_armed = dist <= 2.0 * margin;
         r->undo_backsteps = r->backsteps;
         r->undo_max_back_px = r->max_back_px;
         r->undo_first_back_us = r->first_back_us;
         r->undo_back_lag_min_ms = r->back_lag_min_ms;
         r->undo_back_lag_max_ms = r->back_lag_max_ms;
         r->last_has_lag = 1;
         r->last_lag_ms = cap_track_lag_ms(r->prev_us, r->prev_x, t_us, x, r->dir, r->speed_px_s);
         cap_track_lag_range(&r->back_lag_min_ms, &r->back_lag_max_ms, r->backsteps, r->last_lag_ms);
         r->backsteps++;
         if ((uint32_t)back > r->max_back_px) {
            r->max_back_px = (uint32_t)back;
         }
         if (r->first_back_us < 0) {
            r->first_back_us = t_us;
         }
         verdict = CAP_TRACK_V_BACK;
      }
   }
   r->prev_us = t_us;
   r->prev_x = x;
   return verdict;
}

/* 汇总判据。返回 1 通过、0 失败，失败时 *reason 指向固定的原因串：
 * "too few frames"、"no block in any frame"、"backsteps"。回退的次数与幅度在同一行里另给 */
static int
cap_track_verdict(const cap_track_run *r, uint32_t min_frames, const char **reason)
{
   *reason = "none";
   if (r->valid == 0u && r->frames != 0u) {
      *reason = "no block in any frame";
      return 0;
   }
   if (r->valid < min_frames) {
      *reason = "too few frames";
      return 0;
   }
   if (r->backsteps != 0u) {
      *reason = "backsteps";
      return 0;
   }
   return 1;
}

/* 汇总的内容时差行（只记录，不参与判定），写在 TEST 行之前：
 *   capprobe track lag 后接 back=<个数> back_lag_ms=<min>..<max>|- stall=<个数> stall_lag_ms=<min>..<max>|-
 *        interval_avg_ms=<>|- interval_max_ms=<>|-
 * 返回 snprintf 的值 */
static int
cap_track_format_lag(const cap_track_run *r, char *buf, size_t size)
{
   char back[48], stall[48], avg[24], max[24];

   if (r->backsteps != 0u) {
      snprintf(back, sizeof(back), "%.1f..%.1f", r->back_lag_min_ms, r->back_lag_max_ms);
   } else {
      snprintf(back, sizeof(back), "-");
   }
   if (r->stalls != 0u) {
      snprintf(stall, sizeof(stall), "%.1f..%.1f", r->stall_lag_min_ms, r->stall_lag_max_ms);
   } else {
      snprintf(stall, sizeof(stall), "-");
   }
   if (r->intervals != 0u) {
      snprintf(avg, sizeof(avg), "%.1f", (double)r->interval_sum_us / (double)r->intervals / 1000.0);
      snprintf(max, sizeof(max), "%.1f", (double)r->interval_max_us / 1000.0);
   } else {
      snprintf(avg, sizeof(avg), "-");
      snprintf(max, sizeof(max), "-");
   }
   return snprintf(buf, size,
                   "capprobe track lag back=%u back_lag_ms=%s stall=%u stall_lag_ms=%s interval_avg_ms=%s "
                   "interval_max_ms=%s",
                   r->backsteps, back, r->stalls, stall, avg, max);
}

#endif /* GPUWIN_CAP_TRACK_H */
