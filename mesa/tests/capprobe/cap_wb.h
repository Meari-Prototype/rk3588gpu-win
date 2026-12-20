/*
 * gpu-win/mesa/tests/capprobe/cap_wb.h：画面回读方式（-method wb）的纯函数与常量。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：DSP-SCAN-WB
 *
 * 写回通道取到的帧只有 8 位 BGRA（VOP2 写回的 ARGB888），判读规则与其它方式共用 cap_judge.h 的画面
 * 颜色与容差；本文件补三件事：显示器桌面坐标到写回输出坐标的换算、场景帧的逐行与居中判定、HDR10
 * 灰阶画面的五级判读。Escape 0xE10 的发送与 QueryDisplayConfig 的查询在 cap_wb.c。
 * 只依赖 C 标准头与共享契约头 rk3588gpu_wddm.h，可以在电脑上以合成缓冲直接单测（capprobe -selftest）。
 *
 * 判读门槛与出处：
 *   - 方块中心与判读区域中心每轴相差不超过 2 像素（CAP_WB_CENTER_TOL）：探针把方块放在窗口正中，
 *     2 像素容 1/2 双线性取样与隔行丢行带来的位置误差 [推断]。这是本方式唯一新增的数值门槛。
 *   - 方块外接框内逐行的方块色像素不少于该行宽度的 90%（CAP_APP_BG_FRAC，cap_judge.h）：与 app
 *     判定的底色占比同一比例，用来查色度错行。
 *   - HDR10 的五级期望值 = d3d11probe 的 10 位 PQ 码 × 255 / 1023（写回把 10 位叠加数据截成 8 位）。
 *     10 位码取 307、520、592、668、712，对应约 10、100、200、400、600 cd/m²；每通道容差 CAP_BG_TOL
 *     （cap_judge.h 的 4），覆盖截去与四舍五入两种读法 [推断]。
 *   - HDR10 的方块边长取 200 x（输出尺寸 / 桌面尺寸），容许 5/6～7/6；像素数取外接框面积的 0.5～1.5 倍。
 *     200 与 40 的间隔取 d3d11probe -hdr10 的画面（docs/testing/board/graphics-probes/README.md）；
 *     5/6～7/6 与 0.5～1.5 是把 cap_judge.h 对 48 像素方块的门槛（40～56 边长、1152～3456 像素）按同一
 *     比例放大。
 *   - 底色像素占（判读区域减去四个外接框）的 90% 以上：CAP_APP_BG_FRAC。
 *   - 四块从左到右亮度递增：d3d11probe 由 i = 0..3 依次横排（d3d11probe.c 的 HDR10_BLOCK_NITS）。
 *
 * 程序输出全部是英文；本文件的注释是中文。
 */
#ifndef GPUWIN_CAP_WB_H
#define GPUWIN_CAP_WB_H

#include <stdint.h>

#include "cap_judge.h"
#include "rk3588gpu_wddm.h" /* Escape 0xE10 的入出参、Op 与 Step */
#include "dispout_wb.h"     /* 写回输出的几何上限与原因码 RKG_DISP_WB_*（纯头） */

/* 方块中心与判读区域中心每轴的容许差（[推断]，见文件头） */
#define CAP_WB_CENTER_TOL 2

/* HDR10 灰阶画面的五级：底与四块的 10 位 PQ 码（d3d11probe.c 的 hdr10_pq_code 对 10/100/200/400/600
 * cd/m² 取整）。期望的 8 位值按 10 位码 × 255 / 1023 算。 */
#define CAP_WB_HDR10_PQ_BG 307u
#define CAP_WB_HDR10_PQ_1 520u
#define CAP_WB_HDR10_PQ_2 592u
#define CAP_WB_HDR10_PQ_3 668u
#define CAP_WB_HDR10_PQ_4 712u
#define CAP_WB_HDR10_LEVELS 5u
#define CAP_WB_HDR10_BLOCK_PX 200u /* d3d11probe 的 HDR10_BLOCK_PX */
#define CAP_WB_HDR10_GAP_PX 40u    /* d3d11probe 的 HDR10_BLOCK_GAP */

/* 方块边长与外接框像素数的容许区：边长在 200 x 比例的 5/6～7/6，像素数在面积的 0.5～1.5 倍 */
#define CAP_WB_HDR10_SIDE_MIN (5.0 / 6.0)
#define CAP_WB_HDR10_SIDE_MAX (7.0 / 6.0)
#define CAP_WB_HDR10_PIX_MIN 0.5
#define CAP_WB_HDR10_PIX_MAX 1.5

/* 驱动取帧前把整段写回缓冲填成的字（driver/dispout_wb.c 的 RKG_DISP_WB_SENTINEL，每字节 0x5A）。写回写过的像素
 * 不会恰好四个字节都是 0x5A（alpha 也是 0x5A），所以判读区域里还有这个字，就说明写回没写到那里。 */
#define CAP_WB_SENTINEL_WORD 0x5A5A5A5Au
/* 判读失败时写出的最常见像素值的个数 */
#define CAP_WB_STATS_TOP 4u

/* 一次取帧的尺寸与判读区域换算结果。单位都是写回输出的像素。 */
typedef struct cap_wb_map {
   int32_t x, y, w, h;
} cap_wb_map;

/* HDR10 一帧的判读结果：底色的均值与像素数、四块各自的外接框、像素数与红通道均值。 */
typedef struct cap_wb_hdr10 {
   double bg_mean;
   uint32_t bg_pixels;
   int box_found[4];
   cap_block box[4];
   uint32_t box_pixels[4];
   double box_mean[4];
} cap_wb_hdr10;

/* 把桌面坐标的判读区域换成写回输出的坐标：先减显示器原点，再按 out_w/mon_w 与 out_h/mon_h 两个
 * 比例取值。起边向上取整、终边向下取整（向内收），保证结果落在输出帧内；换算后为空时回 0，*why
 * 是固定原因串。mon_w、mon_h、out_w、out_h 为 0 或 in 为空时同样回 0。 */
int cap_wb_map_region(int32_t mon_x, int32_t mon_y, uint32_t mon_w, uint32_t mon_h, uint32_t out_w, uint32_t out_h,
                      const cap_region *in, cap_wb_map *out, const char **why);

/* 方块外接框内逐行的方块色比例：每一行取外接框与判读区域的交集，方块色像素（与 CAP_BLOCK_* 各差
 * 不超过 CAP_BLOCK_TOL）占该行宽度的比例都不低于 CAP_APP_BG_FRAC。返回 1 通过、0 不通过；*worst
 * 是最低的一行比例（0～1）。外接框为空、区域在帧外或行宽为 0 时回 0。 */
int cap_wb_scene_rows(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                      const cap_block *b, double *worst);

/* 方块中心与判读区域中心每轴相差不超过 tol 像素。中心取 x + (w - 1) / 2（像素中心的整数口径）。 */
int cap_wb_center_ok(const cap_region *r, const cap_block *b, int32_t tol);

/* 连拍序列的结论。xs 与 ys 是每帧方块的横、纵坐标（写回输出坐标），没有方块时写 -1；n 是帧数。
 *   通过的条件：帧数不少于 3；每帧都认出方块；存在相邻两帧横坐标不同（移动段）；所有横坐标变化沿
 *   同一方向（不回退）；最后两帧的横、纵坐标都相同（静止段）；tol >= 0 时最后一帧的横、纵坐标与
 *   center_x、center_y 各相差不超过 tol（tol < 0 时不判居中，即没有给 -center）。
 * 返回 1 通过、0 不通过；*why 是固定原因串。*dir 是移动方向（1 右、-1 左、0 没有移动），
 * *stop_dx 与 *stop_dy 是最后两帧的横、纵坐标差（通过时都为 0）。 */
enum {
   CAP_WB_MOTION_OK = 0,
   CAP_WB_MOTION_TOO_FEW,
   CAP_WB_MOTION_NO_BLOCK,
   CAP_WB_MOTION_NO_MOVE,
   CAP_WB_MOTION_DIRECTION,
   CAP_WB_MOTION_NOT_STOPPED,
   CAP_WB_MOTION_NOT_CENTERED,
};

int cap_wb_motion_verdict(const int32_t *xs, const int32_t *ys, uint32_t n, int32_t center_x, int32_t center_y,
                          int32_t tol, int32_t *dir, int32_t *stop_dx, int32_t *stop_dy, const char **why);

/* 一次取帧的量程检查：输出宽高、行距与字节数在写回缓冲与硬件上限之内。返回 1 可以判读，0 不能。 */
int cap_wb_frame_size_ok(uint32_t out_w, uint32_t out_h, uint32_t stride, uint32_t bytes);

/* HDR10 灰阶画面的一帧判读。r 是写回输出坐标的判读区域，desk_w/desk_h 是显示器桌面尺寸，
 * out_w/out_h 是写回输出尺寸（用来算方块的期望边长）。
 *   逐级按 10 位码 × 255 / 1023 的期望值 ± CAP_BG_TOL 认像素；底色的像素占（区域减去四个外接框）
 *   的 CAP_APP_BG_FRAC 以上；四块各自认出外接框，边长与外接框像素数在文件头的容许区内；四块从左
 *   到右的均值严格递增。
 * 返回 1 通过、0 不通过；*why 是固定原因串，res 填底色与四块的读数（不通过时也可能有部分读数）。 */
int cap_wb_hdr10_judge(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                       uint32_t desk_w, uint32_t desk_h, uint32_t out_w, uint32_t out_h, cap_wb_hdr10 *res,
                       const char **why);

/* 判读区域的像素读数摘要（判读失败时写出，不参与判定）：区域像素数、仍是哨兵 CAP_WB_SENTINEL_WORD 的像素数、
 * B = G = R = 0 的像素数，以及出现最多的几个 32 位像素值（BGRA 的小端字，即 0xAARRGGBB）与各自的像素数，按
 * 像素数从多到少排。候选值按 Misra-Gries（8 个计数槽）选出，再逐个数准：占区域九分之一以上的值一定在列。 */
typedef struct cap_wb_stats {
   uint64_t pixels;
   uint64_t sentinel;
   uint64_t zero;
   uint32_t ntop;
   uint32_t top[CAP_WB_STATS_TOP];
   uint64_t top_count[CAP_WB_STATS_TOP];
} cap_wb_stats;

/* 回 1 成功；缓冲、区域或结果为空，或区域与帧没有交集时回 0（st 清零）。区域先按帧裁剪，与判读同一口径。 */
int cap_wb_frame_stats(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                       cap_wb_stats *st);

/* 写回没写满时的失败原因：区域里没有哨兵像素时回 NULL（失败原因照旧由判读给）；全部是哨兵时回“一笔没写”，
 * 部分是哨兵时回“只写了一部分”。两句都是固定串。 */
const char *cap_wb_unwritten_why(const cap_wb_stats *st);

/* HDR10 画面的五个取样点（写回输出坐标，下标 0 是底色，1～4 是从左到右的四块）。摆法与 d3d11probe 的 -hdr10
 * 相同：窗口盖满显示器（desk_w × desk_h），四块与三个间隔整排水平居中、垂直居中。底色取四块上方的正中
 * （x = desk_w / 2，y = 方块顶边的一半），四块取各自中心；按 out_w / desk_w 与 out_h / desk_h 换算并夹在帧内。
 * 回 1 成功；尺寸为 0、或显示器放不下四块（d3d11probe 这时会缩小方块，点位不再可知）时回 0。 */
int cap_wb_hdr10_points(uint32_t desk_w, uint32_t desk_h, uint32_t out_w, uint32_t out_h,
                        int32_t xs[CAP_WB_HDR10_LEVELS], int32_t ys[CAP_WB_HDR10_LEVELS]);

/* 驱动原因码的处置：0 = 成功，1 = SKIP（开关、未点亮、未就绪），2 = FAIL（超时、FIFO 满、尾段被写、
 * 两种极性都不是与工具自身的用法错误）。名字与驱动 RkgDispCalcWbWhyName 的串相同。 */
enum {
   CAP_WB_WHY_OK = 0,
   CAP_WB_WHY_SKIP = 1,
   CAP_WB_WHY_FAIL = 2,
};

int cap_wb_why_kind(uint32_t why);
const char *cap_wb_why_name(uint32_t why);

/* 读出（Op 3）一笔实际带回的数据字节数。0xE10 是第 0 段风格的码：信封 status 成功时 args_size = 实际写出的出参
 * 字节数，不含 32 字节信封头（见 rk3588gpu_wddm.h 对 args_size 的说明）；读出时出参是 96 字节固定部分加数据，所以数据字节数是
 * args_size 减 96。args_size 不到 96 时回 0。 */
uint32_t cap_wb_read_got(uint32_t args_size);

/* -selftest 的报行回调：与 capprobe.c 的 cap_st 同一形状 */
typedef void (*cap_wb_st_fn)(const char *name, int ok, const char *detail);

/* 用合成缓冲核区域换算、逐行判定、居中、连拍、HDR10 与原因码映射 */
void cap_wb_selftest(cap_wb_st_fn st);

/* -method wb 的运行参数（全部是普通整数与字符串，本头不引 Windows 类型） */
typedef struct cap_wb_opts {
   int display_no;       /* -display 的序号，0 = 没有给（用主显示器） */
   int port;             /* -port 直接指定的端口号，-1 = 没有给 */
   const char *gdi;      /* 选中显示器的 GDI 设备名（\\.\DISPLAYn） */
   long mon_x, mon_y;    /* 显示器在虚拟桌面里的左上角 */
   uint32_t mon_w, mon_h;/* 显示器桌面尺寸 */
   int expect;           /* CAP_WB_EXPECT_* */
   uint32_t count;       /* 连拍帧数 */
   uint32_t every_ms;    /* 两帧之间的间隔 */
   int have_region;      /* 1 = 给了 -region（桌面坐标） */
   long region_x, region_y;
   uint32_t region_w, region_h;
   int center;           /* 1 = 加了 -center */
   const char *dump_prefix;
} cap_wb_opts;

enum {
   CAP_WB_EXPECT_SCENE = 0,
   CAP_WB_EXPECT_NONE,
   CAP_WB_EXPECT_MOTION,
   CAP_WB_EXPECT_HDR10,
};

/* 跑 -method wb。返回退出码：0 通过、1 失败、2 跳过。 */
int cap_wb_run(const cap_wb_opts *o);

/* 存一张 PNG（WIC 编码，实现在 capprobe.c；-dump 用） */
void cap_write_png(const char *path, const uint8_t *pixels, uint32_t pitch, uint32_t w, uint32_t h);

#endif /* GPUWIN_CAP_WB_H */
