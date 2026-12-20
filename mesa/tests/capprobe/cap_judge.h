/*
 * gpu-win/mesa/tests/capprobe/cap_judge.h：截屏判读的纯函数。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D3D-PRES-CAPT
 *
 * 输入是一帧 BGRA 像素、判读区域与期望，输出这一帧属于哪一类（底色与方块、黑、陈旧或其它），
 * 以及底色、黑像素的占比与方块的外接框。一次运行的汇总（帧数、各类计数、通过与否）也在这里。
 * 只依赖 C 标准头，不调系统接口，所以可以在电脑上以合成缓冲直接单测（capprobe -selftest）。
 *
 * 判读规则与阈值：
 *   - 画面是 d3d11probe 的固定深灰底 0.10,0.10,0.12 与一个 48x48 青绿方块 0.00,0.80,0.70。
 *     8 位取值 26,26,31 与 0,204,179 由 D3D11 功能规范 3.2.3.6 的 float -> UNORM 换算得出
 *     （c*255+0.5 后截断，容许 0.6 ULP）
 *     [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:736-750]。
 *   - 底色像素：三通道与 26,26,31 各差不超过 4；方块像素：三通道与 0,204,179 各差不超过 6；
 *     黑像素：三通道都不超过 4。三种颜色互不重叠，判读时先认方块、再认底色，黑像素单独计数。
 *   - 跨越 YUV 路径（叠加、合成、视频处理器）后颜色有往返误差，两种容差据此取 4 与 6：
 *     8 位量化误差不超过 1（3.2.3.6 的 c*255+0.5 与 0.6 ULP），BT.709 限幅 YUV 往返后再量化
 *     也不超过 1，故取这两个值留余量 [推断]。
 *   - black：黑像素占判读区域 99% 以上。
 *   - app：底色像素占（区域减方块外接框）的 90% 以上，方块像素 1152～3456 个（48x48 = 2304 的
 *     0.5～1.5 倍），外接框两边各在 40～56 像素之间（48 加减 8）。
 *   - stale：底色像素不到区域的 10%，且不是 black（截到的是桌面或别的窗口，不是场景画面）。
 *   - other：其余情形。判读区域在帧外、区域为空也给 other，并在 reason 写出固定原因串。
 *   - 期望为桌面（scene = 0）时只判 black，其余帧一律 other：桌面内容没有固定的颜色，按颜色分类
 *     没有意义，汇总只要求帧数够、black 为 0。
 *   - 一次运行通过：判读帧不少于 min_frames、black 为 0、app 占判读帧的 95% 以上（期望为桌面时
 *     不判 app 占比）。
 */
#ifndef GPUWIN_CAP_JUDGE_H
#define GPUWIN_CAP_JUDGE_H

#include <stdint.h>

/* 画面两种颜色（8 位，BGRA 的蓝、绿、红分量）与判读阈值，来源见文件头的说明 */
#define CAP_BG_R 26
#define CAP_BG_G 26
#define CAP_BG_B 31
#define CAP_BLOCK_R 0
#define CAP_BLOCK_G 204
#define CAP_BLOCK_B 179
#define CAP_BG_TOL 4
#define CAP_BLOCK_TOL 6
#define CAP_BLACK_MAX 4
#define CAP_BLACK_FRAC 0.99
#define CAP_APP_BG_FRAC 0.90
#define CAP_STALE_BG_FRAC 0.10
#define CAP_BLOCK_PIX_MIN 1152u
#define CAP_BLOCK_PIX_MAX 3456u
#define CAP_BLOCK_SIDE_MIN 40
#define CAP_BLOCK_SIDE_MAX 56
#define CAP_RUN_APP_FRAC 0.95

/* 判读区域，单位是帧内像素。区域可以先超出帧，判读时裁到帧内 */
typedef struct cap_region {
   int32_t x, y, w, h;
} cap_region;

/* 方块像素的外接框 */
typedef struct cap_block {
   int32_t x, y, w, h;
} cap_block;

enum {
   CAP_VERDICT_APP = 0,   /* 场景画面：底色加方块 */
   CAP_VERDICT_BLACK = 1, /* 黑帧 */
   CAP_VERDICT_STALE = 2, /* 不是场景画面（桌面或别的窗口） */
   CAP_VERDICT_OTHER = 3, /* 其余，含判读区域在帧外 */
};

/* 一帧的判读结果。bg_frac 与 black_frac 是占整个判读区域（裁剪后）的比例，0～1 */
typedef struct cap_frame {
   int verdict;
   double bg_frac;
   double black_frac;
   int block_found;      /* 1 = 有方块像素，block 有效 */
   cap_block block;
   const char *reason;   /* verdict 为 other 时的固定原因串；其余为 NULL */
} cap_frame;

/* 一次运行的期望：scene = 1 判场景颜色，0 只判帧数与黑帧；min_frames 是要求的判读帧数 */
typedef struct cap_expect {
   int scene;
   uint32_t min_frames;
} cap_expect;

/* 逐帧判读的结论名（app、black、stale、other），用于输出行 */
const char *cap_verdict_name(int verdict);

/* 桌面复制的一帧是否带桌面图像的更新。LastPresentTime 与 AccumulatedFrames 都为非 0 才算更新：
 * 只有指针位置或形状变化时，系统把这两个字段都置 0，这一帧的桌面图像与上一帧相同 */
int cap_frame_updated(uint64_t last_present_time, uint32_t accumulated_frames);

/* 判读一帧：bgra 是自上而下的 BGRA 像素，pitch 是行距（字节），w / h 是帧尺寸。
 * 返回 1 表示已判读（out 有效），0 表示参数无效（空指针、零宽、pitch 小于 w*4）。 */
int cap_judge_frame(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                    const cap_expect *e, cap_frame *out);

/* 一次运行的汇总 */
typedef struct cap_run {
   uint32_t frames;    /* 判读过的帧数，不含超时、丢帧与跳过的帧 */
   uint32_t app;
   uint32_t black;
   uint32_t stale;
   uint32_t other;
   uint32_t timeouts;  /* 等帧超时或没有新的桌面图像 */
   uint32_t lost;      /* 桌面复制会话失效的次数 */
   uint32_t skipped;   /* 因格式不是 B8G8R8A8 未判读的帧 */
   uint32_t min_frames;
   int scene;
} cap_run;

void cap_run_init(cap_run *run, uint32_t min_frames, int scene);

/* 计入一帧。verdict 取 CAP_VERDICT_*，计数的同时 frames 加一 */
void cap_run_add(cap_run *run, int verdict);

/* 汇总判据。返回 1 通过、0 失败，失败时 *reason 指向固定的原因串：
 * "too few frames"、"black frames present"、"app frames below 95%" */
int cap_run_verdict(const cap_run *run, const char **reason);

#endif /* GPUWIN_CAP_JUDGE_H */
