// hrx_conv.h：格式转换的计划与入口——接收控制器的存储格式到应用协商的输出格式的转换、
// 最近邻缩放与无信号帧的黑帧。
// 文档：HRX-CAP-FDMA-CONV（frame-dma/design.md 的"格式转换"一节）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 纯函数头：不包含内核头，主机单测的共用头 test/hrx/hosttest_hrx.h 经 hrx_calc.h 间接取得类型后
// 包含本文件（格式转换的用例在 test/hrx/test_conv.c）；实现 hrx_conv.c 是普通 C，不用浮点、不调用内核函数，驱动与主机单测两侧编译同一份
// 文件（/W4 /WX）。
// 一条转换规则覆盖全部组合与缩放（[HRX-CAP-FDMA] 的"格式转换"一节）：
// - 输出像素 (x, y) 取源像素 (MapX[x], MapY[y])（最近邻）；
// - 输出的一个色度样本取它覆盖的输出像素各自映射到的源像素的色度的平均：NV12 输出每个样本
//   覆盖 2×2 个输出像素，YUY2 输出覆盖水平 2 个；平均的取整：2 个取 (a + b + 1) >> 1，
//   4 个取 (a + b + c + d + 2) >> 2；
// - 源像素的色度：4:4:4 与 RGB 是它自己的，4:2:2 取 (x/2, y)，4:2:0 取 (x/2, y/2)。
// 不缩放时这条规则就是 [HRX-CAP-FDMA] 的"组合"表的各项（NV12 到 NV12 原样复制，NV16 到 NV12 取上下
// 两行平均，NV24 到 NV12 取 2×2 平均）。YUV 到 YUV 不改量化范围与色度标准；YCbCr 到 RGB32
// 与 RGB 到 YCbCr（BGR24 输入）的公式与系数见 [HRX-CAP-FDMA] 的"色彩"：BGR24 到 RGB32 是 B、G、R
// 原样（有限范围输入先展开），到 NV12、YUY2 逐像素算 Y、Cb、Cr 后按上面的规则平均。
// 输出布局：NV12 为 Y 平面加 Cb、Cr 交替的 UV 平面（UV 平面起点 = 输出起点 + 行距 × 高，
// UV 行距等于 Y 行距）；YUY2 为 Y0、Cb、Y1、Cr；RGB32 为 B、G、R、0xFF，自下而上时输出
// 第 0 行写在缓冲的最后一行。输出宽高必须为偶数。

#pragma once

// NULL：hrx_calc.h 的内联函数用到它。本头文件的编译单元（hrx_conv.c）是唯一不先包含任何
// 系统头就直接包含纯函数头的——驱动一侧 ntddk.h 已定义（vcruntime.h 的定义带同样的保护，
// 不会重定义），主机单测一侧 stdio.h 已定义；都没有时在这里定义。
#ifndef NULL
#define NULL ((void *)0)
#endif

#include "hrx_calc.h"

// 输出格式（引脚协商的子类型；输出像素的字节排布见文件头注释）。
#define HRX_CONV_OUT_NV12  0u
#define HRX_CONV_OUT_YUY2  1u
#define HRX_CONV_OUT_RGB32 2u

// HrxConvPlanInit 的返回值：0 为支持，其余为不支持的原因（调用方按它写拒绝日志）。
#define HRX_CONV_OK            0u  // 计划已生成
#define HRX_CONV_SRC_FORMAT    1u  // 源存储格式不在 BGR24 与三种 NV 格式之内
#define HRX_CONV_OUT_FORMAT    2u  // 输出格式码不在三种之内
#define HRX_CONV_OUT_DIMS      3u  // 输出宽或高为 0 或奇数
#define HRX_CONV_SRC_MISMATCH  4u  // 信号描述的宽高、色彩格式与帧布局不一致（调用方的错）
#define HRX_CONV_OUT_STRIDE    5u  // 输出行距小于该格式的最小行距（NV12 为宽，YUY2 为 2×宽，
                                   // RGB32 为 4×宽）
#define HRX_CONV_MAP_SPACE     6u  // 映射表内存不足（需要 4 × (输出宽 + 输出高) 字节）

// 一次转换的全部参数。生成后只读；映射表由调用方提供内存（驱动在引脚 ACQUIRE 时从非分页池
// 分配，单测用栈或静态数组），生成时按最近邻规则填好：
// MapX[x] = floor(x × 源宽 ÷ 输出宽)，MapY[y] = floor(y × 源高 ÷ 输出高)。
typedef struct {
    HRX_FRAME_LAYOUT SrcLayout; // 源布局（hrx_calc.h 的 HrxFrameLayoutCompute 的输出）
    uint32_t SrcWidth;          // 源有效宽（与 SrcLayout.Width 一致，生成时核对）
    uint32_t SrcHeight;         // 源有效高，隔行时是帧高（两场交织存放，按逐行帧转换）
    uint32_t ChromaStandard;    // 源色度标准（HRX_CHROMA_*）：YCbCr 到 RGB 的系数表按它选
    uint32_t QuantRange;        // 源量化范围（HRX_RANGE_*）：YCbCr 到 RGB 的公式按它选
    uint32_t OutFormat;         // 输出格式（HRX_CONV_OUT_*）
    uint32_t OutWidth;          // 输出宽（偶数）
    uint32_t OutHeight;         // 输出高（偶数）
    uint32_t OutStride;         // 输出行距（字节）
    uint32_t BottomUp;          // 1 = RGB32 自下而上：输出第 0 行写在缓冲的最后一行（NV12、
                                // YUY2 不用，按 0 传）
    const uint32_t *MapX;       // 列映射表（长度 MapXLen = OutWidth）
    uint32_t MapXLen;
    const uint32_t *MapY;       // 行映射表（长度 MapYLen = OutHeight）
    uint32_t MapYLen;
} HRX_CONV_PLAN;

// 生成转换计划（映射表由调用方提供内存：MapStorage 的前 OutWidth 项给 MapX，其后 OutHeight
// 项给 MapY，需要 4 × (输出宽 + 输出高) 字节）。失败时 *Plan 不填，返回 HRX_CONV_* 原因码。
// Sig 与 SrcLayout 必须是同一次 HrxFrameLayoutCompute 的输入与输出（宽、高、色彩格式一致）。
uint32_t HrxConvPlanInit(HRX_CONV_PLAN *Plan, const HRX_SIGNAL *Sig, const HRX_FRAME_LAYOUT *SrcLayout,
                         uint32_t OutFormat, uint32_t OutWidth, uint32_t OutHeight,
                         uint32_t OutStride, uint32_t BottomUp,
                         uint32_t *MapStorage, uint32_t MapBytes);

// 按输出行范围 [StartY, EndY) 转换：把 SrcY（源 Y 平面；RGB 源时是 BGR24 平面）与 SrcUv
// （源 UV 平面的起点，= 块起点 + SrcLayout.UvOffset，RGB 源没有 UV 平面不使用）按计划写入 Dst。
// EndY 超过 OutHeight 时截断到 OutHeight；StartY >= EndY 时不写入。NV12 输出每两行共用一行 UV
// 色度，分段切片的 StartY 与非帧尾 EndY 须为偶数（奇数时不写入）。只写各行可见的字节，不修改行距填充。
void HrxConvRows(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst,
                 uint32_t StartY, uint32_t EndY);

// 纯标量 C 行范围与整帧转换（驱动非 BGR24 源的回退路径，以及主机单测与 NEON 逐字节对照的基准）。
void HrxConvRowsScalar(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst,
                       uint32_t StartY, uint32_t EndY);
void HrxConvFrameScalar(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst);

#if defined(_M_ARM64) || defined(HRX_HOSTTEST)
// BGR24 -> NV12 / YUY2 / RGB32 的 ARM64 NEON 行范围与整帧转换（hdmirx/hrx_conv_neon.c；
// 驱动在 _M_ARM64 下默认调用，主机单测在 HRX_HOSTTEST 下经同语义兼容头编译同一份源码逐字节比对）。
void HrxConvRowsNeon(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst,
                     uint32_t StartY, uint32_t EndY);
void HrxConvFrameNeon(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst);
#endif

// 转换整帧：直接调用全行范围 [0, OutHeight) 的 HrxConvRows。任何 IRQL 可调用（纯内存读改写），
// 按设计仅在引脚处理函数（PASSIVE_LEVEL）中使用。
void HrxConvFrame(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst);

// HrxConvBandRange 的返回值。
#define HRX_CONV_BAND_OK      0u  // 条带范围已写出（可能为空：*StartY == *EndY）
#define HRX_CONV_BAND_INVALID 1u  // Bands 为 0 或 Index >= Bands，出参置 0

// 分带并行转换的条带切分（[HRX-CAP-FDMA] 的"性能"一节）：输出高 OutHeight 分成 Bands 条，
// 第 Index 条为输出行 [*StartY, *EndY)。起点 = floor(OutHeight × Index ÷ Bands) 向下取偶数；
// 终点：最后一条为 OutHeight，其余为 floor(OutHeight × (Index + 1) ÷ Bands) 向下取偶数。
// 各条带首尾相接、覆盖 [0, OutHeight)，非末条的起点与终点都是偶数——NV12 输出每两行共用一行
// UV，偶数边界使各条带写的 UV 行互不重叠（HrxConvRows 的要求）。起点等于终点的条带为空，
// 调用方不派发。
uint32_t HrxConvBandRange(uint32_t OutHeight, uint32_t Bands, uint32_t Index,
                          uint32_t *StartY, uint32_t *EndY);

// ---- 标量与 NEON 共用的定点色彩系数、偏置与逐像素内联函数（确保两端公式完全同源）----

#define HRX_CONV_LIM_OFFSET   16u     // 有限范围 RGB 起点
#define HRX_CONV_LIM_SCALE    298u    // 有限范围展开系数 round(255 / 219 * 256)
#define HRX_CONV_LIM_BIAS     128u    // 8 位定点四舍五入偏置
#define HRX_CONV_RGB_Y_BIAS   4224    // 16 * 256 + 128（有限范围 Y 偏置与定点舍入合并）
#define HRX_CONV_RGB_UV_BIAS  32896   // 128 * 256 + 128（有限范围 Cb/Cr 偏置与定点舍入合并）

// RGB 到有限范围 YCbCr 的系数：行 = 色度标准（0 BT.601、1 BT.709），列 = R、G、B。系数是
// 实数系数乘 256 后四舍五入的整数；色度两行的 G 系数取"0 减另两个系数"，使灰色的 Cb、Cr 恰为 128。
// 放在头文件中供标量与 NEON 两侧直接内联与常量折叠，保证两侧读取同一套定点系数。
static const int32_t HrxConvYFromRgb[2][3] = {
    {  66, 129,  25 },  // BT.601
    {  47, 157,  16 },  // BT.709
};
static const int32_t HrxConvCbFromRgb[2][3] = {
    { -38, -74, 112 },  // BT.601
    { -26, -86, 112 },  // BT.709
};
static const int32_t HrxConvCrFromRgb[2][3] = {
    { 112,  -94, -18 }, // BT.601
    { 112, -102, -10 }, // BT.709
};

// 已移位完成的值截断到 0～255。
static __inline uint8_t HrxConvClamp255(int32_t Value)
{
    if (Value < 0) {
        return 0;
    }
    if (Value > 255) {
        return 255;
    }
    return (uint8_t)Value;
}

// 有限范围 RGB 的一个分量展开到全范围：小于 16 取 0，否则 min(255, ((v - 16) * 298 + 128) >> 8)。
static __inline uint8_t HrxConvExpandLimited(uint32_t V)
{
    uint32_t v;

    if (V < HRX_CONV_LIM_OFFSET) {
        return 0;
    }
    v = ((V - HRX_CONV_LIM_OFFSET) * HRX_CONV_LIM_SCALE + HRX_CONV_LIM_BIAS) >> 8;
    return (v > 255u) ? 255u : (uint8_t)v;
}

// RGB32 输出取 RGB 源的一个分量：全范围原样，有限范围（与缺省）先展开到全范围。
static __inline uint8_t HrxConvRgbComponent(uint32_t QuantRange, uint32_t V)
{
    return (QuantRange == HRX_RANGE_FULL) ? (uint8_t)V : HrxConvExpandLimited(V);
}

// 色度的平均取整：2 个取 (a + b + 1) >> 1，4 个取 (a + b + c + d + 2) >> 2。
static __inline uint8_t HrxConvAvg2(uint32_t A, uint32_t B)
{
    return (uint8_t)((A + B + 1u) >> 1);
}

static __inline uint8_t HrxConvAvg4(uint32_t A, uint32_t B, uint32_t C, uint32_t D)
{
    return (uint8_t)((A + B + C + D + 2u) >> 2);
}

// RGB 的一个像素到有限范围 YCbCr（与 NEON 实现读取同一组系数表和偏置）。
static __inline void HrxConvRgbPixel(uint32_t ChromaStandard, uint32_t QuantRange,
                                     uint32_t B, uint32_t G, uint32_t R,
                                     uint8_t *Y, uint8_t *Cb, uint8_t *Cr)
{
    uint32_t stdIdx = (ChromaStandard == HRX_CHROMA_BT709) ? 1u : 0u;
    const int32_t *ycoef = HrxConvYFromRgb[stdIdx];
    const int32_t *cbcoef = HrxConvCbFromRgb[stdIdx];
    const int32_t *crcoef = HrxConvCrFromRgb[stdIdx];
    int32_t b = (QuantRange == HRX_RANGE_FULL) ? (int32_t)B : (int32_t)HrxConvExpandLimited(B);
    int32_t g = (QuantRange == HRX_RANGE_FULL) ? (int32_t)G : (int32_t)HrxConvExpandLimited(G);
    int32_t r = (QuantRange == HRX_RANGE_FULL) ? (int32_t)R : (int32_t)HrxConvExpandLimited(R);
    int32_t y = (ycoef[0] * r + ycoef[1] * g + ycoef[2] * b + HRX_CONV_RGB_Y_BIAS) >> 8;
    int32_t cb = (cbcoef[0] * r + cbcoef[1] * g + cbcoef[2] * b + HRX_CONV_RGB_UV_BIAS) >> 8;
    int32_t cr = (crcoef[0] * r + crcoef[1] * g + crcoef[2] * b + HRX_CONV_RGB_UV_BIAS) >> 8;

    *Y = HrxConvClamp255(y);
    *Cb = HrxConvClamp255(cb);
    *Cr = HrxConvClamp255(cr);
}

// 无信号帧：整帧黑色。NV12 为 Y = 16、UV 平面 = 128；YUY2 为每像素 Y = 16、Cb = Cr = 128；
// RGB32 为 0、0、0、0xFF。BottomUp 的含义同 HRX_CONV_PLAN.BottomUp。只写各行可见的字节。
// Dst 为 NULL 时不写任何字节。
// 画面不得闪烁由调用方保证（信号连续锁定 1 秒以上才从黑色切到输入画面，[HRX-CAP-FDMA]
// 的"无信号帧"）。
void HrxConvFillBlack(uint32_t Format, uint32_t W, uint32_t H, uint32_t Stride,
                      uint32_t BottomUp, void *Dst);
