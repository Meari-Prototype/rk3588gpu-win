/*
 * gpu-win/mesa/tests/capprobe/cap_rec.h：录屏方式（-method rec）的纯函数与运行入口。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D3D-PRES-CAPT
 *
 * 录屏把 Windows.Graphics.Capture 取到的帧交给 Sink Writer 编成 H.264 写进 MP4：缺省按 BT.709 限幅
 * 换成系统内存的 NV12，GPU 输入的组合（sw-gpu）则拷进探针自己的纹理、按 RGB32 的 DXGI 表面缓冲写出。
 * 之后用 Source Reader 读回解码后的 RGB32 帧，与写出时的 BGRA 帧对照。本文件只声明不依赖 Media
 * Foundation 的部分：颜色换算、首末帧判读、读回计数判定、阶段名表、组合校验、输出行的格式与 -selftest
 * 的用例。换算与判读的规则见下面各函数的说明与实现处的注释；运行流程在 cap_rec.c。
 *
 * 判读的门槛与出处：
 *   - 方块外接框中心的 x、y 各差不超过 2 像素：H.264 不移动方块，2 像素容 4:2:0 色度按 2 像素一组取样
 *     [推断]。比中心而不比左上角：压缩把方块一侧边缘压糊时，按颜色认出的外接框少掉那一侧的几列，左上角
 *     跟着挪而方块没动（开发板实测 sw-cpu：首帧读回比写出 x 大 3，方块是往左移的，帧错位
 *     只会让 x 变小）；单侧少 k 列时中心只挪 k/2。
 *   - 方块中心与两处底色的 8x8 中位数每通道差不超过 8：容差取 docs/display/mpo/yuv-planes/testing.md
 *     的判读门槛（方块颜色 8x8 中位数每通道 ±8）。
 *   - 写入帧数不少于 -minframes（缺省 10）：与 capprobe 其它方式的缺省一致。
 *   - 读回样本数等于写入帧数：hmftenc 的 READBACK samples 与写入帧数相等的同一判法。
 *
 * 程序输出全部是英文（经 ssh 传回的中文会成为乱码）；本文件的注释是中文。
 */
#ifndef GPUWIN_CAP_REC_H
#define GPUWIN_CAP_REC_H

#include <windows.h>
#include <d3d11.h>
#include <stddef.h>
#include <stdint.h>

#include "cap_judge.h"

/* 判读对照的两个门槛，出处见文件头 */
#define CAP_REC_SHIFT_MAX 2
#define CAP_REC_COLOR_MAX 8

/* 一次对照要用的采样：方块外接框（帧内坐标）、方块中心与两处底色的 8x8 中位数（BGRA 的蓝、绿、红） */
typedef struct cap_rec_sample {
   int32_t block_x, block_y, block_w, block_h;
   uint8_t block_med[3];
   uint8_t bg_lo_med[3]; /* 判读区域左上角的底色 */
   uint8_t bg_hi_med[3]; /* 判读区域右下角的底色 */
} cap_rec_sample;

/* BGRA 帧换成 NV12，按 BT.709 限幅（Y 16～235、Cb/Cr 16～240）。bgra 是自上而下的 BGRA、pitch 是行距；
 * nv12 的首 w*h 字节是 Y 平面，其后按 2x2 取样交织 Cb、Cr，nv12_pitch 是两平面的行距（须不小于 w）。
 * w 与 h 须为偶数。色度取 2x2 四个像素的平均。 */
void cap_rec_bgra_to_nv12(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, uint8_t *nv12,
                          uint32_t nv12_pitch);

/* 从一帧 BGRA 与它的判读结果取采样。r 是帧内坐标的判读区域，f 是 cap_judge_frame 的结论（须已认出方块）。
 * 方块中心取外接框中心，两处底色取判读区域左上角与右下角内侧 12 像素处，各取 8x8 中位数。
 * 返回 1 成功，0 参数无效或没有方块。 */
int cap_rec_sample_from_frame(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                              const cap_frame *f, cap_rec_sample *out);

/* 读回的一帧与写出时的同一帧对照：方块外接框中心的 x、y 各不超过 CAP_REC_SHIFT_MAX 像素（按半像素判），方块
 * 中心与两处底色的 8x8 中位数每通道不超过 CAP_REC_COLOR_MAX。dx、dy 是两者外接框中心之差（读回减写出，帧内
 * 坐标，半像素向远离 0 取整）。
 * 返回 1 通过，0 不通过，*reason 指向固定的原因串（"block moved"、"block colour differs"、
 * "top-left background differs"、"bottom-right background differs"）。 */
int cap_rec_judge_pair(const cap_rec_sample *readback, const cap_rec_sample *written, int32_t *dx, int32_t *dy,
                       const char **reason);

/* 读回数与写入数判定：写入不少于 min_frames、读回等于写入。返回 1 通过，0 不通过，*reason 指向
 * "too few frames written" 或 "readback count differs from written count"。 */
int cap_rec_count_verdict(uint32_t written, uint32_t readback, uint32_t min_frames, const char **reason);

/* 阶段名，按输出行的顺序排列；done 只用于收尾阶段（释放可能停在编码器里）。没有定义的阶段返回
 * "unknown" */
enum {
   CAP_REC_STAGE_SETUP = 0,
   CAP_REC_STAGE_CAPTURE,
   CAP_REC_STAGE_ENCODER_CREATE,
   CAP_REC_STAGE_WRITE,
   CAP_REC_STAGE_FINALIZE,
   CAP_REC_STAGE_READBACK,
   CAP_REC_STAGE_JUDGE,
   CAP_REC_STAGE_DONE,
   CAP_REC_STAGE_COUNT,
};
const char *cap_rec_stage_name(int stage);

/* -selftest 的报行回调：与 capprobe.c 的 cap_st 同一形状 */
typedef void (*cap_rec_st_fn)(const char *name, int ok, const char *detail);

/* 用合成缓冲核对照颜色换算、首末帧对照与读回计数判定 */
void cap_rec_selftest(cap_rec_st_fn st);

/* 四种组合的用法校验：返回 NULL 表示合法，否则是一句固定英文原因（"(-input gpu ...)"）。
 * 合法的四种：-encoder sw/-manager none、-encoder hw/-manager d3d12、-encoder sw/-input gpu/-manager
 * d3d11、-encoder hw/-input gpu/-manager d3d11。GPU 输入的组合要求 D3D11 设备管理器，D3D11 设备管理器
 * 只配 GPU 输入。 */
const char *cap_rec_combo_error(int enc_hw, int input_gpu, int manager_d3d12, int manager_d3d11);

/* 组合名：sw-cpu、sw-gpu、hw（硬件编码、系统内存输入、D3D12 设备管理器）、hw-gpu（硬件编码、RGB32 的
 * DXGI 表面输入、D3D11 设备管理器）。汇总行写成 TEST cap_rec_<组合名>。 */
const char *cap_rec_test_name(int enc_hw, int input_gpu);

/* Sink Writer 的硬件变换开关（MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS）只给硬件编码的两种组合开。这个开关
 * 放行硬件 MFT：sw-gpu 若也开，开发板打开视频编码开关时 Sink Writer 会选本项目的 HMFT（开发板实测），
 * 这一项就不再是"系统软件编码器 + DXGI 表面输入"；hw-gpu 正是这一种接法（开关 + D3D11 设备管理器 + RGB32
 * 的 GPU 输入），用来让 Sink Writer 选中本项目的 HMFT。返回 1 表示开。 */
int cap_rec_hw_transforms(int enc_hw, int input_gpu);

/* 软件编码的组合（sw-cpu、sw-gpu）选中的编码器带硬件 URL（硬件 MFT）时返回一句固定英文原因，否则 NULL；
 * 硬件编码的组合不归这里判。 */
const char *cap_rec_sw_encoder_error(int enc_hw, int has_hardware_url);

/* 变换链一行、编码器列举两行与类别名的格式化。这三条是纯函数，-selftest 用固定的 GUID 与名字核对；
 * 运行与 -selftest 共用同一套格式，输出行的字段顺序因此在两处一致。取不到的友好名或硬件 URL 写 `-`。 */
const char *cap_rec_category_name(const GUID *category);
void cap_rec_transform_line(char *out, size_t sz, unsigned index, const GUID *category, const char *name,
                            const char *url);
void cap_rec_enum_header_line(char *out, size_t sz, const char *group, unsigned count, HRESULT hr);
void cap_rec_enum_item_line(char *out, size_t sz, const char *group, unsigned index, const char *name);

/* 第 index 个写入样本的时刻（100 纳秒）：index 乘一帧的时长（60 帧每秒）。样本按写入序号连续排，
 * 不用取帧时的系统时刻，原因见 cap_rec.c 的文件头。 */
LONGLONG cap_rec_sample_time(uint32_t index);

/* REC-HWTRY 的结论行：failed_step 为 NULL 时 "REC-HWTRY result=accepted"，否则
 * "REC-HWTRY result=rejected step=<failed_step> hr=0x<hr>"（十六进制 8 位大写）。 */
void cap_rec_hwtry_result_line(char *out, size_t sz, const char *failed_step, HRESULT hr);

/* 判读一对帧的方块外接框行："REC pair=<pair> written=<x>,<y> <w>x<h> readback=<x>,<y> <w>x<h>"，x、y 是外接框
 * 左上角、w、h 是宽高；written 是写出时的帧、readback 是读回后的帧（cap_rec_sample_from_frame 的结果）。 */
void cap_rec_pair_line(char *out, size_t sz, const char *pair, const cap_rec_sample *written,
                       const cap_rec_sample *readback);

/* 读回视频的逐帧判读：每一帧按 cap_judge_frame 归类计数，记下第一帧与最后一帧不是场景画面（app）的序号。
 * 首末两帧另与写出时的同一帧对照（cap_rec_judge_pair）；这里管中间帧：编码器在首帧之前读到没写完的输入、
 * 排空时编了旧缓冲、或每一帧都读错时，各自落在不同的帧上。 */
#define CAP_REC_NO_FRAME 0xFFFFFFFFu

/* 编码器起步段的上界：硬件编码器建好之后头几帧是起步段（Sink Writer 交来的头几帧经过视频处理器的
 * 色彩转换、HMFT 的码率控制在头一个 GOP 里还没收敛，48x48 的方块被量化糊到认不出外接框）。开发板
 * 实测（包 30.26.1213.1544，同一 dflip 场景、同一 HMFT）：开关 VideoEncodeH264Ltr=1 时坏帧到第 15 帧
 * （7 帧 other）、上一次同开关到第 14 帧（3 帧 other）、开关关时到第 5 帧（4 帧 other），三次都不超过
 * 16 帧；窗口内的坏帧一律是 other（底色对、方块糊），没有一帧黑帧或 stale。因此判读只看前 16 帧来定
 * 起步段的边界，两个切片（record-hwenc 与 record-hwenc-h264ltr）走同一个函数，口径一致。
 *
 * 边界本身不按固定帧数取，而是取"第一帧读回的探针画面"：前 16 帧里最后一帧不是探针画面的帧之后
 * 那一帧（前 16 帧全是探针画面时边界是第 0 帧，一帧也不跳）。这样起步段到哪儿结束由读回的画面自己
 * 说话，不再假设固定 16 帧：`record-hwenc-h264ltr` 那次 129 帧里坏 7 帧落在第 3～15 帧，边界是第 16
 * 帧，之后 113 帧全是探针画面；`record-hwenc` 那次坏帧到第 5 帧，边界是第 6 帧。
 *
 * 前 16 帧只是"窗口给出上限"，不是边界本身：包 30.26.1214.2325 上两片的读数里起步糊都越过了第 15 帧
 * （`record-hwenc` 最后一帧坏帧是第 19 帧、`record-hwenc-h264ltr` 是第 16 帧），而旧代码把边界硬截在
 * 窗口末尾（`warm_last_bad + 1`），边界那一帧自己还在糊里，首帧对照于是必然 FAIL。现在边界顺着读回
 * 画面往后走：窗口里最后一帧不是探针画面时，从它之后那一帧起继续往后看，第一帧探针画面才定下边界，
 * 边界之前连着的那几帧一并跳过。上限是 CAP_REC_START_MAX（前 CAP_REC_START_MAX 帧里一帧探针画面都
 * 没有就判 FAIL 并给出专门的原因串），因此跳过的帧数有界，判读段里的坏帧照旧按 95% 判。 */
#define CAP_REC_WARMUP_FRAMES 16u

/* 判读起点能挪到的最远帧号：起步窗口 16 帧之外再给 16 帧余量（包 30.26.1214.2325 两片实测的最后一帧
 * 坏帧是第 19 帧与第 16 帧，都在这个上限之内），起步糊再长就不放过——前 32 帧里一帧探针画面都没有时
 * 判 FAIL，原因串见 cap_rec_frames_verdict。改这个值要同时改那条原因串里的数字（-selftest 的 rec-frames
 * 核着两者）。 */
#define CAP_REC_START_MAX (CAP_REC_WARMUP_FRAMES * 2u)

typedef struct cap_rec_frames {
   uint32_t judged;
   uint32_t app, black, stale, other;
   uint32_t first_bad, last_bad; /* 没有时为 CAP_REC_NO_FRAME */
   int first_bad_verdict;
   int last_bad_verdict;
   /* 起步段（前 CAP_REC_WARMUP_FRAMES 个判过的帧）与之后的分开计数：起步段里只容忍 other，
    * stale 与 black 一帧也不容忍；判读从第一帧读回的探针画面起按 CAP_RUN_APP_FRAC 判。
    * warm_last_bad 是起步段里最后一帧不是探针画面的帧号（没有时 CAP_REC_NO_FRAME），判读起点
    * 从它加一开始，再顺着读回画面往后挪到第一帧探针画面（见 cap_rec_frames_start）。
    * tail_judged/tail_app/tail_stale 只记起步窗口之外的帧；窗口里排在起点之后的帧由
    * cap_rec_frames_start 与 warm 计数算进判读段（窗口里起点之后按构造都是探针画面）。 */
   uint32_t warm_judged, warm_app, warm_other, warm_stale;
   uint32_t warm_last_bad;
   uint32_t tail_judged, tail_app, tail_stale;
   /* 起步窗口之外、判读起点之前的 stale 帧数：这一段是起点跟着读回画面往后挪出来的，里面的 stale
    * 与窗口里的 stale 一样不容忍（cap_rec_frames_verdict 用专门的原因串判 FAIL） */
   uint32_t pre_stale;
   /* 判读起点：start_fixed 为 1 时 start 就是起点帧号；为 0 时起点还在往后找（起步窗口最后一帧
    * 仍是坏帧），start_lost 为 1 说明前 CAP_REC_START_MAX 帧里一帧探针画面都没有 */
   uint32_t start;
   int start_fixed;
   int start_lost;
} cap_rec_frames;

void cap_rec_frames_init(cap_rec_frames *f);

/* 计入第 index 帧（从 0 起，按读回次序）的判读结论 verdict（CAP_VERDICT_*） */
void cap_rec_frames_add(cap_rec_frames *f, uint32_t index, int verdict);

/* 判读起点的帧号：第一帧读回的探针画面。起步段里没有坏帧时为 0；起步段最后一帧仍是坏帧时顺着
 * 读回的帧往后看，越过起步窗口之后的第一帧探针画面才是起点（起点跟着读回画面走，窗口只给出上限），
 * 最大 CAP_REC_START_MAX。首帧对照（cap_rec_judge_pair 与 REC color=first）取读回的这一帧与写出时
 * 同一帧号的那一帧对照：起点之前是编码器起步的量化糊，逐帧比例不计，首帧对照也不拿它们比。起点帧
 * 本身就是探针画面，因此首帧对照不会再撞进糊里（包 30.26.1214.2325 两片 FAIL 的原因就是旧代码把
 * 起点截在起步窗口末尾、落在糊里）。 */
uint32_t cap_rec_frames_start(const cap_rec_frames *f);

/* 读回视频的逐帧判定：至少判过 1 帧、没有黑帧（黑帧是全程计数，起点之前的一帧也判 FAIL）、起步段
 * （前 CAP_REC_WARMUP_FRAMES 帧）里没有 stale、判读起点之前（窗口外到起点前那一帧）也没有 stale、
 * 前 CAP_REC_START_MAX 帧里有一帧探针画面（起步糊不收敛时不放过）、从第一帧读回的探针画面（
 * cap_rec_frames_start）起，场景画面占其后判过帧数的 CAP_RUN_APP_FRAC 以上（与截屏方式的汇总同一
 * 门槛，cap_judge.h）。起点之前的 other 是编码器起步几帧的量化糊，不计入比例；起点之后一帧 other
 * 就计入，因此中段丢帧或画面糊照旧报 FAIL（-selftest 的 rec-frames 用合成序列逐例核过）。起点之后
 * 的 stale 也按这条比例判（算作非场景画面），起步窗口里与起点之前的 stale 则各有一条专门的原因串。
 * 返回 1 通过，0 不通过，*reason 指向 "no read back frame was judged"、
 * "black frames in the read back video"、"stale frames in the encoder start-up window"、
 * "stale frame before the read back judging start"、"no probe scene frame after the encoder start-up"、
 * "no probe scene frame within the first 32 frames of the read back video" 或
 * "read back frames below 95% probe scene after the encoder start-up" */
int cap_rec_frames_verdict(const cap_rec_frames *f, const char **reason);

/* "REC frames judged=<n> app=<n> black=<n> stale=<n> other=<n> first_bad=<i>:<结论>|- last_bad=<i>:<结论>|-
 * warm=<n> warm_app=<n> tail=<n> tail_app=<n> tail_stale=<n> skip=<n>"（warm 是起步段里判过的帧数，
 * tail 是判读起点之后判过的帧数、tail_app 与 tail_stale 是其中场景画面与 stale 的帧数，skip 是起点
 * 之前跳过的帧数） */
void cap_rec_frames_line(char *out, size_t sz, const cap_rec_frames *f);

/* 首末两帧的颜色行："REC color=<pair> written=<b>,<g>,<r> readback=<b>,<g>,<r> readback_verdict=<结论>
 * readback_bg=<百分比> readback_black=<百分比>"。written、readback 是判读区域左上角内侧 12 像素处的 8x8
 * 中位数（BGRA 的蓝、绿、红），rb 是读回帧的判读结果。用来分开三种读错：编码器读到全 0 的 NV12（读回
 * 是绿色）、色彩范围或矩阵不符（底色整体偏移几个到十几个单位）、读到旧帧（颜色对而方块位置不对）。 */
void cap_rec_color_line(char *out, size_t sz, const char *pair, const uint8_t written[3], const uint8_t readback[3],
                        const cap_frame *rb);

/* 录屏运行的参数。hw 为 1 时要求选中的编码器是本项目的 Microsoft AVC DX12 Encoder HMFT；input_gpu 为
 * 1 时是 GPU 输入的组合（sw-gpu、hw-gpu）：WGC 帧拷进探针自己的纹理池、包成 DXGI 表面缓冲，D3D11 设备
 * 管理器交给 Sink Writer。manager_d3d12 与 manager_d3d11 二选一（都取 0 时不交设备管理器）。enum_encoders
 * 与 apprec 是两条只记录的系统诊断，失败不改变汇总结论。 */
typedef struct cap_rec_opts {
   int hw;
   int input_gpu;
   int manager_d3d12;
   int manager_d3d11;
   int enum_encoders;
   int apprec;
   uint32_t seconds;
   uint32_t every_ms;
   uint32_t min_frames;
   const char *save; /* NULL 时写到 %TEMP%\capprobe-rec-<进程号>.mp4，结束删除 */
} cap_rec_opts;

/* 取下一帧：user 是截法自己的会话，*tex 是取到的纹理（调用方用完释放），*relative_100ns 是这一帧的
 * 系统相对时刻（100 纳秒）。返回 1 取到、0 这一轮没有新帧、-1 失败；失败时写出 call（调用的名字）与 hr。 */
typedef int (*cap_rec_frame_fn)(void *user, ID3D11Texture2D **tex, LONGLONG *relative_100ns, char *call, size_t callsz,
                                HRESULT *hr);

/* 跑一次录屏。dev、ctx 是截屏设备，get、user 是取帧的来源；win、hin 是所选显示器的尺寸（输出宽高
 * 向下取偶数）。region 是虚拟桌面坐标的判读区域，mon_x、mon_y 是所选显示器的左上角（区域按它换成帧内
 * 坐标）。skip_reason 写出 SKIP 的原因。
 * 输出行、汇总行与 RESULT 行都由本函数打印；返回退出码：0 通过、1 失败、2 接口或硬件不可用。 */
int cap_rec_run(const cap_rec_opts *o, ID3D11Device *dev, ID3D11DeviceContext *ctx, cap_rec_frame_fn get, void *user,
                uint32_t win, uint32_t hin, int32_t mon_x, int32_t mon_y, const cap_region *region,
                char *skip_reason, size_t skip_sz);

#endif /* GPUWIN_CAP_REC_H */
