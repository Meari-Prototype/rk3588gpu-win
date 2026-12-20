// hrx_conv.c：格式转换的实现（HRX-CAP-FDMA-CONV）。
// 文档：HRX-CAP-FDMA-CONV（frame-dma/design.md 的"格式转换"一节）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 普通 C：不用浮点，不调用内核函数；驱动与主机单测（test\run-hrx.ps1 一并编译）看到的是
// 同一份文件，/W4 /WX 两侧都编译通过。转换规则、取整与输出布局见 hrx_conv.h 的文件头注释。
// YCbCr 到 RGB32 与 RGB 到 YCbCr（BGR24 输入）的公式与系数表都在本文件实现
// （[HRX-CAP-FDMA] 的"色彩"一节）。

#include "hrx_conv.h"

// YCbCr 到 RGB 的系数：行 = 色度标准（0 BT.601、1 BT.709），列 = rV、gU、gV、bU。系数是
// 实数系数乘 256 后四舍五入（实数取值见 [HRX-CAP-FDMA] 的"色彩"一节的表）。
static const int32_t HrxConvRgbFromLimited[2][4] = {
    {  409, -100, -208, 516 },  // BT.601：1.596、-0.391、-0.813、2.018
    {  459,  -55, -136, 541 },  // BT.709：1.793、-0.213、-0.533、2.112
};
static const int32_t HrxConvRgbFromFull[2][4] = {
    {  359,  -88, -183, 454 },  // BT.601：1.402、-0.344、-0.714、1.772
    {  403,  -48, -120, 475 },  // BT.709：1.575、-0.187、-0.468、1.855
};

// 无信号帧的两个电平（[HRX-CAP-FDMA] 的"无信号帧"）。
#define HRX_CONV_BLACK_Y 16u   // NV12 与 YUY2 的 Y
#define HRX_CONV_BLACK_C 128u  // NV12 与 YUY2 的 Cb、Cr

// YCbCr 到 RGB 的一个分量：结果为负取 0，否则 min(255, 值 >> 8)（[HRX-CAP-FDMA] 的"色彩"一节的公式）。
// 值的极限约 137 000（有限范围 BT.601 的 B：298 × 239 + 516 × 127 + 128 = 136 882），
// >> 8 后超过 255 的判据是值大于 65 535。
static uint8_t HrxConvClampByte(int32_t Value)
{
    if (Value < 0) {
        return 0;
    }
    if (Value > 65535) {
        return 255;
    }
    return (uint8_t)(Value >> 8);
}

// YCbCr 的一个像素到全范围 RGB（[HRX-CAP-FDMA] 的"色彩"一节的公式与系数表）。量化范围取信号描述的
// QuantRange：FULL 按 t = 256 × Y 与"全范围"一列，其余按 t = 298 × (Y − 16) 与"有限范围"
// 一列（AVI 信息帧的 YQ 缺省即有限范围，解码也只给出有限与全范围两种）；色度标准不是
// BT.709 的按 BT.601。
static void HrxConvYcbcrPixel(uint32_t ChromaStandard, uint32_t QuantRange,
                              uint32_t Y, uint32_t Cb, uint32_t Cr,
                              uint8_t *R, uint8_t *G, uint8_t *B)
{
    const int32_t *coef;
    int32_t t;
    int32_t cb = (int32_t)Cb - 128;
    int32_t cr = (int32_t)Cr - 128;
    int32_t r;
    int32_t g;
    int32_t b;

    if (ChromaStandard == HRX_CHROMA_BT709) {
        coef = (QuantRange == HRX_RANGE_FULL) ? HrxConvRgbFromFull[1] : HrxConvRgbFromLimited[1];
    } else {
        coef = (QuantRange == HRX_RANGE_FULL) ? HrxConvRgbFromFull[0] : HrxConvRgbFromLimited[0];
    }
    t = (QuantRange == HRX_RANGE_FULL) ? (int32_t)(256u * Y) : (298 * ((int32_t)Y - 16));
    r = t + coef[0] * cr + 128;
    g = t + coef[1] * cb + coef[2] * cr + 128;
    b = t + coef[3] * cb + 128;
    *R = HrxConvClampByte(r);
    *G = HrxConvClampByte(g);
    *B = HrxConvClampByte(b);
}

// RGB 到有限范围 YCbCr 的系数表、偏置与逐像素内联函数定义在 hrx_conv.h，供标量与 NEON 共用。

// 源像素 (Sx, Sy) 的色度：4:4:4 是它自己的，4:2:2 取 (x/2, y)，4:2:0 取 (x/2, y/2)；NV 平面
// 的 UV 为 Cb、Cr 交替。RGB 源的色度是它自己的，逐像素按"色彩"一节的公式由 BGR24 算出。
static void HrxConvSrcChroma(const HRX_CONV_PLAN *Plan, const uint8_t *SrcY, const uint8_t *SrcUv,
                             uint32_t Sx, uint32_t Sy, uint32_t *Cb, uint32_t *Cr)
{
    uint32_t u = Sx;
    uint32_t v = Sy;
    const uint8_t *p;

    if (Plan->SrcLayout.ColorFormat == HRX_COLOR_FMT_RGB) {
        const uint8_t *rgb = SrcY + Sy * Plan->SrcLayout.YStride + Sx * 3u;
        uint8_t y;
        uint8_t cb;
        uint8_t cr;

        HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, rgb[0], rgb[1], rgb[2],
                        &y, &cb, &cr);
        *Cb = cb;
        *Cr = cr;
        return;
    }
    if (Plan->SrcLayout.ColorFormat == HRX_COLOR_FMT_420) {
        u = Sx / 2u;
        v = Sy / 2u;
    } else if (Plan->SrcLayout.ColorFormat == HRX_COLOR_FMT_422) {
        u = Sx / 2u;
    }
    p = SrcUv + v * Plan->SrcLayout.UvStride + u * 2u;
    *Cb = p[0];
    *Cr = p[1];
}

uint32_t HrxConvPlanInit(HRX_CONV_PLAN *Plan, const HRX_SIGNAL *Sig, const HRX_FRAME_LAYOUT *SrcLayout,
                         uint32_t OutFormat, uint32_t OutWidth, uint32_t OutHeight,
                         uint32_t OutStride, uint32_t BottomUp,
                         uint32_t *MapStorage, uint32_t MapBytes)
{
    uint32_t minStride;
    uint64_t needBytes;
    uint32_t x;
    uint32_t y;

    if (Sig->Width != SrcLayout->Width || Sig->Height != SrcLayout->Height ||
        Sig->ColorFormat != SrcLayout->ColorFormat) {
        return HRX_CONV_SRC_MISMATCH;
    }
    if (Sig->ColorFormat != HRX_COLOR_FMT_RGB && Sig->ColorFormat != HRX_COLOR_FMT_420 &&
        Sig->ColorFormat != HRX_COLOR_FMT_422 && Sig->ColorFormat != HRX_COLOR_FMT_444) {
        return HRX_CONV_SRC_FORMAT;
    }
    if (OutFormat != HRX_CONV_OUT_NV12 && OutFormat != HRX_CONV_OUT_YUY2 &&
        OutFormat != HRX_CONV_OUT_RGB32) {
        return HRX_CONV_OUT_FORMAT;
    }
    if (OutWidth == 0u || OutHeight == 0u || (OutWidth & 1u) != 0u || (OutHeight & 1u) != 0u) {
        return HRX_CONV_OUT_DIMS;
    }
    switch (OutFormat) {
    case HRX_CONV_OUT_NV12:
        minStride = OutWidth;
        break;
    case HRX_CONV_OUT_YUY2:
        minStride = OutWidth * 2u;
        break;
    default:
        minStride = OutWidth * 4u;
        break;
    }
    if (OutStride < minStride) {
        return HRX_CONV_OUT_STRIDE;
    }
    needBytes = (uint64_t)OutWidth * 4ull + (uint64_t)OutHeight * 4ull;
    if (MapStorage == NULL || needBytes > (uint64_t)MapBytes) {
        return HRX_CONV_MAP_SPACE;
    }

    Plan->SrcLayout = *SrcLayout;
    Plan->SrcWidth = Sig->Width;
    Plan->SrcHeight = Sig->Height;
    Plan->ChromaStandard = Sig->ChromaStandard;
    Plan->QuantRange = Sig->QuantRange;
    Plan->OutFormat = OutFormat;
    Plan->OutWidth = OutWidth;
    Plan->OutHeight = OutHeight;
    Plan->OutStride = OutStride;
    Plan->BottomUp = (BottomUp != 0u) ? 1u : 0u;
    Plan->MapX = MapStorage;
    Plan->MapXLen = OutWidth;
    Plan->MapY = MapStorage + OutWidth;
    Plan->MapYLen = OutHeight;
    for (x = 0u; x < OutWidth; x++) {
        MapStorage[x] = (uint32_t)((uint64_t)x * (uint64_t)Sig->Width / (uint64_t)OutWidth);
    }
    for (y = 0u; y < OutHeight; y++) {
        MapStorage[OutWidth + y] = (uint32_t)((uint64_t)y * (uint64_t)Sig->Height / (uint64_t)OutHeight);
    }
    return HRX_CONV_OK;
}

// 全范围 BGR24 的按行范围批处理：系数在行循环外选取一次；NV12 每 2×2 像素的 Y 与色度同时算出。
// 本路径的输入分量均在 0～255，现有系数的输出均在 0～255，无须逐像素截断或范围分支。
static void HrxConvRgbFullRows(const HRX_CONV_PLAN *Plan, const uint8_t *Src, uint8_t *Dst,
                               uint32_t StartY, uint32_t EndY)
{
    uint32_t standard = (Plan->ChromaStandard == HRX_CHROMA_BT709) ? 1u : 0u;
    const int32_t *yc = HrxConvYFromRgb[standard];
    const int32_t *uc = HrxConvCbFromRgb[standard];
    const int32_t *vc = HrxConvCrFromRgb[standard];
    uint32_t x, y;

    // 宏展开同一像素的三个定点式，保留逐像素取整后再平均色度。
#define HRX_RGB_FULL(P, Y, U, V) do { \
    (Y) = (yc[0] * (P)[2] + yc[1] * (P)[1] + yc[2] * (P)[0] + HRX_CONV_RGB_Y_BIAS) >> 8; \
    (U) = (uc[0] * (P)[2] + uc[1] * (P)[1] + uc[2] * (P)[0] + HRX_CONV_RGB_UV_BIAS) >> 8; \
    (V) = (vc[0] * (P)[2] + vc[1] * (P)[1] + vc[2] * (P)[0] + HRX_CONV_RGB_UV_BIAS) >> 8; \
} while (0)

    switch (Plan->OutFormat) {
    case HRX_CONV_OUT_NV12:
        for (y = StartY; y + 1u < EndY; y += 2u) {
            const uint8_t *s0 = Src + (size_t)Plan->MapY[y] * Plan->SrcLayout.YStride;
            const uint8_t *s1 = Src + (size_t)Plan->MapY[y + 1u] * Plan->SrcLayout.YStride;
            uint8_t *d0 = Dst + (size_t)y * Plan->OutStride;
            uint8_t *d1 = d0 + Plan->OutStride;
            uint8_t *duv = Dst + (size_t)(Plan->OutHeight + y / 2u) * Plan->OutStride;

            for (x = 0u; x + 1u < Plan->OutWidth; x += 2u) {
                const uint8_t *p0 = s0 + (size_t)Plan->MapX[x] * 3u;
                const uint8_t *p1 = s0 + (size_t)Plan->MapX[x + 1u] * 3u;
                const uint8_t *p2 = s1 + (size_t)Plan->MapX[x] * 3u;
                const uint8_t *p3 = s1 + (size_t)Plan->MapX[x + 1u] * 3u;
                int32_t y0, y1, y2, y3, u0, u1, u2, u3, v0, v1, v2, v3;

                HRX_RGB_FULL(p0, y0, u0, v0);
                HRX_RGB_FULL(p1, y1, u1, v1);
                HRX_RGB_FULL(p2, y2, u2, v2);
                HRX_RGB_FULL(p3, y3, u3, v3);
                d0[x] = (uint8_t)y0;
                d0[x + 1u] = (uint8_t)y1;
                d1[x] = (uint8_t)y2;
                d1[x + 1u] = (uint8_t)y3;
                duv[x] = (uint8_t)((u0 + u1 + u2 + u3 + 2) >> 2);
                duv[x + 1u] = (uint8_t)((v0 + v1 + v2 + v3 + 2) >> 2);
            }
            if (x < Plan->OutWidth) {
                const uint8_t *p0 = s0 + (size_t)Plan->MapX[x] * 3u;
                const uint8_t *p2 = s1 + (size_t)Plan->MapX[x] * 3u;
                int32_t y0, y2, u0, u2, v0, v2;

                HRX_RGB_FULL(p0, y0, u0, v0);
                HRX_RGB_FULL(p2, y2, u2, v2);
                d0[x] = (uint8_t)y0;
                d1[x] = (uint8_t)y2;
                if (x < Plan->OutStride) {
                    duv[x] = (uint8_t)((u0 + u0 + u2 + u2 + 2) >> 2);
                }
                if (x + 1u < Plan->OutStride) {
                    duv[x + 1u] = (uint8_t)((v0 + v0 + v2 + v2 + 2) >> 2);
                }
            }
        }
        if (y < EndY) {
            const uint8_t *s0 = Src + (size_t)Plan->MapY[y] * Plan->SrcLayout.YStride;
            uint8_t *d0 = Dst + (size_t)y * Plan->OutStride;
            uint8_t *duv = Dst + (size_t)(Plan->OutHeight + y / 2u) * Plan->OutStride;

            for (x = 0u; x < Plan->OutWidth; x += 2u) {
                uint32_t hasCol1 = (x + 1u < Plan->OutWidth) ? 1u : 0u;
                uint32_t x1 = (hasCol1 != 0u) ? (x + 1u) : x;
                const uint8_t *p0 = s0 + (size_t)Plan->MapX[x] * 3u;
                const uint8_t *p1 = s0 + (size_t)Plan->MapX[x1] * 3u;
                int32_t y0, y1, u0, u1, v0, v1;

                HRX_RGB_FULL(p0, y0, u0, v0);
                HRX_RGB_FULL(p1, y1, u1, v1);
                d0[x] = (uint8_t)y0;
                if (hasCol1 != 0u) {
                    d0[x + 1u] = (uint8_t)y1;
                }
                if (x < Plan->OutStride) {
                    duv[x] = (uint8_t)((u0 + u1 + u0 + u1 + 2) >> 2);
                }
                if (x + 1u < Plan->OutStride) {
                    duv[x + 1u] = (uint8_t)((v0 + v1 + v0 + v1 + 2) >> 2);
                }
            }
        }
        break;
    case HRX_CONV_OUT_YUY2:
        for (y = StartY; y < EndY; y++) {
            const uint8_t *src = Src + (size_t)Plan->MapY[y] * Plan->SrcLayout.YStride;
            uint8_t *dst = Dst + (size_t)y * Plan->OutStride;

            for (x = 0u; x + 1u < Plan->OutWidth; x += 2u) {
                const uint8_t *p0 = src + (size_t)Plan->MapX[x] * 3u;
                const uint8_t *p1 = src + (size_t)Plan->MapX[x + 1u] * 3u;
                int32_t y0, y1, u0, u1, v0, v1;

                HRX_RGB_FULL(p0, y0, u0, v0);
                HRX_RGB_FULL(p1, y1, u1, v1);
                dst[x * 2u] = (uint8_t)y0;
                dst[x * 2u + 1u] = (uint8_t)((u0 + u1 + 1) >> 1);
                dst[x * 2u + 2u] = (uint8_t)y1;
                dst[x * 2u + 3u] = (uint8_t)((v0 + v1 + 1) >> 1);
            }
            if (x < Plan->OutWidth) {
                const uint8_t *p0 = src + (size_t)Plan->MapX[x] * 3u;
                int32_t y0, u0, v0;

                HRX_RGB_FULL(p0, y0, u0, v0);
                dst[x * 2u] = (uint8_t)y0;
                dst[x * 2u + 1u] = (uint8_t)u0;
            }
        }
        break;
    case HRX_CONV_OUT_RGB32:
        for (y = StartY; y < EndY; y++) {
            uint32_t outY = (Plan->BottomUp != 0u) ? (Plan->OutHeight - 1u - y) : y;
            const uint8_t *src = Src + (size_t)Plan->MapY[y] * Plan->SrcLayout.YStride;
            uint8_t *dst = Dst + (size_t)outY * Plan->OutStride;

            for (x = 0u; x < Plan->OutWidth; x++) {
                const uint8_t *p = src + (size_t)Plan->MapX[x] * 3u;

                dst[x * 4u] = p[0];
                dst[x * 4u + 1u] = p[1];
                dst[x * 4u + 2u] = p[2];
                dst[x * 4u + 3u] = 0xFFu;
            }
        }
        break;
    default:
        break;
    }
#undef HRX_RGB_FULL
}

void HrxConvRowsScalar(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst,
                       uint32_t StartY, uint32_t EndY)
{
    const uint8_t *srcY = (const uint8_t *)SrcY;
    const uint8_t *srcUv = (const uint8_t *)SrcUv;
    uint8_t *dst = (uint8_t *)Dst;
    const uint32_t *mapX;
    const uint32_t *mapY;
    uint32_t yStride;
    uint32_t outStride;
    uint32_t outW;
    uint32_t outH;
    uint32_t rgbSrc;
    uint32_t x;
    uint32_t y;
    uint32_t u;
    uint32_t v;

    if (Plan == NULL || srcY == NULL || dst == NULL) {
        return;
    }
    outH = Plan->OutHeight;
    if (EndY > outH) {
        EndY = outH;
    }
    if (StartY >= EndY) {
        return;
    }
    if (Plan->OutFormat == HRX_CONV_OUT_NV12 &&
        (((StartY & 1u) != 0u) || (((EndY & 1u) != 0u) && EndY != outH))) {
        return;
    }

    mapX = Plan->MapX;
    mapY = Plan->MapY;
    yStride = Plan->SrcLayout.YStride;
    outStride = Plan->OutStride;
    outW = Plan->OutWidth;
    rgbSrc = (Plan->SrcLayout.ColorFormat == HRX_COLOR_FMT_RGB) ? 1u : 0u;

    if (rgbSrc != 0u && Plan->QuantRange == HRX_RANGE_FULL) {
        HrxConvRgbFullRows(Plan, srcY, dst, StartY, EndY);
        return;
    }
    switch (Plan->OutFormat) {
    case HRX_CONV_OUT_NV12: {
        // Y 平面：NV 源的输出像素 (x, y) 取源像素 (MapX[x], MapY[y])，RGB 源逐像素计算 Y。
        // UV 平面在输出起点 + 行距 × 高，行距等于 Y 行距；每个样本覆盖 2×2 个输出像素，
        // 取它们各自映射到的源像素色度的平均（奇数边界处复用末列/末行样本）。
        uint8_t *dstY = dst;
        uint8_t *dstUv = dst + (size_t)outStride * outH;
        uint32_t uvEnd = (EndY + 1u) / 2u;
        uint32_t uvCols = (outW + 1u) / 2u;

        for (y = StartY; y < EndY; y++) {
            const uint8_t *srcRow = srcY + (size_t)mapY[y] * yStride;
            uint8_t *outRow = dstY + (size_t)y * outStride;

            if (rgbSrc != 0u) {
                for (x = 0u; x < outW; x++) {
                    const uint8_t *p = srcRow + (size_t)mapX[x] * 3u;
                    uint8_t py;
                    uint8_t cbD;
                    uint8_t crD;

                    HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, p[0], p[1], p[2],
                                    &py, &cbD, &crD);
                    outRow[x] = py;
                }
            } else {
                for (x = 0u; x < outW; x++) {
                    outRow[x] = srcRow[mapX[x]];
                }
            }
        }
        for (v = StartY / 2u; v < uvEnd; v++) {
            uint32_t sy0 = mapY[2u * v];
            uint32_t sy1 = (2u * v + 1u < EndY) ? mapY[2u * v + 1u] : sy0;
            uint8_t *outRow = dstUv + (size_t)v * outStride;

            for (u = 0u; u < uvCols; u++) {
                uint32_t sx0 = mapX[2u * u];
                uint32_t sx1 = (2u * u + 1u < outW) ? mapX[2u * u + 1u] : sx0;
                uint32_t cb0, cr0, cb1, cr1, cb2, cr2, cb3, cr3;

                HrxConvSrcChroma(Plan, srcY, srcUv, sx0, sy0, &cb0, &cr0);
                HrxConvSrcChroma(Plan, srcY, srcUv, sx1, sy0, &cb1, &cr1);
                HrxConvSrcChroma(Plan, srcY, srcUv, sx0, sy1, &cb2, &cr2);
                HrxConvSrcChroma(Plan, srcY, srcUv, sx1, sy1, &cb3, &cr3);
                if (2u * u < outStride) {
                    outRow[2u * u] = HrxConvAvg4(cb0, cb1, cb2, cb3);
                }
                if (2u * u + 1u < outStride) {
                    outRow[2u * u + 1u] = HrxConvAvg4(cr0, cr1, cr2, cr3);
                }
            }
        }
        break;
    }
    case HRX_CONV_OUT_YUY2: {
        // Y0、Cb、Y1、Cr 交织：输出的一个色度样本覆盖水平 2 个输出像素，取它们各自映射到
        // 的源像素色度的平均；Y 是 NV 源的源像素字节，RGB 源逐像素计算。
        for (y = StartY; y < EndY; y++) {
            uint32_t sy = mapY[y];
            const uint8_t *srcRow = srcY + (size_t)sy * yStride;
            uint8_t *outRow = dst + (size_t)y * outStride;

            for (u = 0u; u < outW / 2u; u++) {
                uint32_t sx0 = mapX[2u * u];
                uint32_t sx1 = mapX[2u * u + 1u];

                if (rgbSrc != 0u) {
                    const uint8_t *p0 = srcRow + (size_t)sx0 * 3u;
                    const uint8_t *p1 = srcRow + (size_t)sx1 * 3u;
                    uint8_t y0, y1;
                    uint8_t cb0, cr0;
                    uint8_t cb1, cr1;

                    HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, p0[0], p0[1], p0[2],
                                    &y0, &cb0, &cr0);
                    HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, p1[0], p1[1], p1[2],
                                    &y1, &cb1, &cr1);
                    outRow[4u * u] = y0;
                    outRow[4u * u + 1u] = HrxConvAvg2(cb0, cb1);
                    outRow[4u * u + 2u] = y1;
                    outRow[4u * u + 3u] = HrxConvAvg2(cr0, cr1);
                } else {
                    uint32_t cb0, cr0, cb1, cr1;

                    HrxConvSrcChroma(Plan, srcY, srcUv, sx0, sy, &cb0, &cr0);
                    HrxConvSrcChroma(Plan, srcY, srcUv, sx1, sy, &cb1, &cr1);
                    outRow[4u * u] = srcRow[sx0];
                    outRow[4u * u + 1u] = HrxConvAvg2(cb0, cb1);
                    outRow[4u * u + 2u] = srcRow[sx1];
                    outRow[4u * u + 3u] = HrxConvAvg2(cr0, cr1);
                }
            }
            if ((outW & 1u) != 0u) {
                uint32_t sxLast = mapX[outW - 1u];

                if (rgbSrc != 0u) {
                    const uint8_t *pLast = srcRow + (size_t)sxLast * 3u;
                    uint8_t y0, cb0, cr0;

                    HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, pLast[0], pLast[1], pLast[2],
                                    &y0, &cb0, &cr0);
                    outRow[(outW - 1u) * 2u] = y0;
                    outRow[(outW - 1u) * 2u + 1u] = cb0;
                } else {
                    uint32_t cb0, cr0;

                    HrxConvSrcChroma(Plan, srcY, srcUv, sxLast, sy, &cb0, &cr0);
                    outRow[(outW - 1u) * 2u] = srcRow[sxLast];
                    outRow[(outW - 1u) * 2u + 1u] = (uint8_t)cb0;
                }
            }
        }
        break;
    }
    case HRX_CONV_OUT_RGB32: {
        // B、G、R、0xFF；自下而上时输出第 0 行写在缓冲的最后一行。RGB 源的三个分量原样
        // （有限范围输入先展开），NV 源逐像素做 YCbCr 到 RGB。
        for (y = StartY; y < EndY; y++) {
            uint32_t sy = mapY[y];
            uint32_t outY = (Plan->BottomUp != 0u) ? (outH - 1u - y) : y;
            const uint8_t *srcRow = srcY + (size_t)sy * yStride;
            uint8_t *outRow = dst + (size_t)outY * outStride;

            if (rgbSrc != 0u) {
                for (x = 0u; x < outW; x++) {
                    const uint8_t *p = srcRow + (size_t)mapX[x] * 3u;

                    outRow[4u * x] = HrxConvRgbComponent(Plan->QuantRange, p[0]);
                    outRow[4u * x + 1u] = HrxConvRgbComponent(Plan->QuantRange, p[1]);
                    outRow[4u * x + 2u] = HrxConvRgbComponent(Plan->QuantRange, p[2]);
                    outRow[4u * x + 3u] = 0xFFu;
                }
            } else {
                for (x = 0u; x < outW; x++) {
                    uint32_t sx = mapX[x];
                    uint32_t cb, cr;
                    uint8_t r, g, b;

                    HrxConvSrcChroma(Plan, srcY, srcUv, sx, sy, &cb, &cr);
                    HrxConvYcbcrPixel(Plan->ChromaStandard, Plan->QuantRange, srcRow[sx], cb, cr, &r, &g, &b);
                    outRow[4u * x] = b;
                    outRow[4u * x + 1u] = g;
                    outRow[4u * x + 2u] = r;
                    outRow[4u * x + 3u] = 0xFFu;
                }
            }
        }
        break;
    }
    default:
        break;
    }
}

void HrxConvFrameScalar(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst)
{
    if (Plan == NULL) {
        return;
    }
    HrxConvRowsScalar(Plan, SrcY, SrcUv, Dst, 0u, Plan->OutHeight);
}

void HrxConvRows(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst,
                 uint32_t StartY, uint32_t EndY)
{
#if defined(_M_ARM64)
    if (Plan != NULL && Plan->SrcLayout.ColorFormat == HRX_COLOR_FMT_RGB) {
        HrxConvRowsNeon(Plan, SrcY, SrcUv, Dst, StartY, EndY);
        return;
    }
#endif
    HrxConvRowsScalar(Plan, SrcY, SrcUv, Dst, StartY, EndY);
}

void HrxConvFrame(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst)
{
    if (Plan == NULL) {
        return;
    }
    HrxConvRows(Plan, SrcY, SrcUv, Dst, 0u, Plan->OutHeight);
}

uint32_t HrxConvBandRange(uint32_t OutHeight, uint32_t Bands, uint32_t Index,
                          uint32_t *StartY, uint32_t *EndY)
{
    uint32_t start;
    uint32_t end;

    if (StartY == NULL || EndY == NULL) {
        return HRX_CONV_BAND_INVALID;
    }
    *StartY = 0u;
    *EndY = 0u;
    if (Bands == 0u || Index >= Bands) {
        return HRX_CONV_BAND_INVALID;
    }
    // 乘积按 64 位算，任意输入都不会在 32 位下溢出。
    start = (uint32_t)(((uint64_t)OutHeight * Index) / Bands) & ~1u;
    if (Index + 1u == Bands) {
        end = OutHeight;
    } else {
        end = (uint32_t)(((uint64_t)OutHeight * (Index + 1u)) / Bands) & ~1u;
    }
    *StartY = start;
    *EndY = end;
    return HRX_CONV_BAND_OK;
}

void HrxConvFillBlack(uint32_t Format, uint32_t W, uint32_t H, uint32_t Stride,
                      uint32_t BottomUp, void *Dst)
{
    uint8_t *dst = (uint8_t *)Dst;
    uint32_t y;
    uint32_t j;

    if (dst == NULL) {
        return;                    // 没有输出缓冲：不写（与转换的逐行入口同一约定）
    }
    switch (Format) {
    case HRX_CONV_OUT_NV12:
        // Y 平面（H 行）与 UV 平面（输出起点 + 行距 × 高，H ÷ 2 行，行距同 Y）。
        for (y = 0u; y < H; y++) {
            uint8_t *outRow = dst + y * Stride;

            for (j = 0u; j < W; j++) {
                outRow[j] = (uint8_t)HRX_CONV_BLACK_Y;
            }
        }
        for (y = 0u; y < H / 2u; y++) {
            uint8_t *outRow = dst + (H + y) * Stride;

            for (j = 0u; j < W; j++) {
                outRow[j] = (uint8_t)HRX_CONV_BLACK_C;
            }
        }
        break;
    case HRX_CONV_OUT_YUY2:
        // 每像素 Y0、Cb、Y1、Cr：偶数字节是 Y = 16，奇数字节是 Cb、Cr = 128。
        for (y = 0u; y < H; y++) {
            uint8_t *outRow = dst + y * Stride;

            for (j = 0u; j < 2u * W; j++) {
                outRow[j] = ((j & 1u) == 0u) ? (uint8_t)HRX_CONV_BLACK_Y : (uint8_t)HRX_CONV_BLACK_C;
            }
        }
        break;
    case HRX_CONV_OUT_RGB32:
        // 每像素 B、G、R、0xFF；自下而上时输出第 0 行写在缓冲的最后一行。
        for (y = 0u; y < H; y++) {
            uint32_t row = (BottomUp != 0u) ? (H - 1u - y) : y;
            uint8_t *outRow = dst + row * Stride;

            for (j = 0u; j < 4u * W; j++) {
                outRow[j] = ((j & 3u) == 3u) ? 0xFFu : 0u;
            }
        }
        break;
    default:
        break;
    }
}
