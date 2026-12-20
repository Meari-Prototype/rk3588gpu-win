// hrx_conv_neon.c：BGR24 源到 NV12、YUY2、RGB32 三种输出格式的 ARM64 NEON 向量化实现。
// 文档：HRX-CAP-FDMA-CONV（frame-dma/design.md 的"色彩""性能"两节，windows-capture/README.md
// 的"ARM64 内核中使用 NEON"一节）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 不变式与约束：
// 1. ARM64 内核可直接使用 NEON 寄存器与指令，无需保存浮点上下文。
// 2. 源帧缓冲指针全程为 const uint8_t * 只读，绝不向 DMA 帧缓冲写入任何字节，保持缓存维护不变式。
// 3. 定点系数、舍入偏置、右移位数、有限范围展开及 NV12 2×2 / YUY2 2×1 色度平均取整与 hrx_conv.c
//    标量实现同源等价，对任意像素值、奇偶边界与行跨度逐字节完全一致；尾部不足 16 像素处回落标量收尾。

#include "hrx_conv.h"

#if defined(_M_ARM64)
#include <sal.h>
#include <arm64_neon.h>
#elif defined(HRX_HOSTTEST)
#include "hrx_neon_host.h"
#else
#error "hrx_conv_neon.c requires _M_ARM64 or HRX_HOSTTEST"
#endif

// 预打包的 BGR24 -> YCbCr 向量系数：Y 三项系数均为正，Cb 为 +B - |cbR|·R - |cbG|·G，
// Cr 为 +R - |crG|·G - |crB|·B；在 [0, 255] 输入下 16 位无符号累加器的中间值严格落在
// [4224, 61456]，不发生 16 位上溢或下溢，右移 8 位后与 32 位有符号定点公式逐位等价。
typedef struct {
    uint8x8_t Yr;
    uint8x8_t Yg;
    uint8x8_t Yb;
    uint8x8_t UbPos;
    uint8x8_t UrNeg;
    uint8x8_t UgNeg;
    uint8x8_t VrPos;
    uint8x8_t VgNeg;
    uint8x8_t VbNeg;
    uint16x8_t YBias;
    uint16x8_t UvBias;
    uint32_t FullRange;
} HRX_NEON_YUV_COEF;

static void HrxNeonInitCoef(const HRX_CONV_PLAN *Plan, HRX_NEON_YUV_COEF *Coef)
{
    uint32_t stdIdx = (Plan->ChromaStandard == HRX_CHROMA_BT709) ? 1u : 0u;
    const int32_t *yc = HrxConvYFromRgb[stdIdx];
    const int32_t *uc = HrxConvCbFromRgb[stdIdx];
    const int32_t *vc = HrxConvCrFromRgb[stdIdx];

    Coef->Yr = vdup_n_u8((uint8_t)yc[0]);
    Coef->Yg = vdup_n_u8((uint8_t)yc[1]);
    Coef->Yb = vdup_n_u8((uint8_t)yc[2]);
    Coef->UbPos = vdup_n_u8((uint8_t)uc[2]);
    Coef->UrNeg = vdup_n_u8((uint8_t)(-uc[0]));
    Coef->UgNeg = vdup_n_u8((uint8_t)(-uc[1]));
    Coef->VrPos = vdup_n_u8((uint8_t)vc[0]);
    Coef->VgNeg = vdup_n_u8((uint8_t)(-vc[1]));
    Coef->VbNeg = vdup_n_u8((uint8_t)(-vc[2]));
    Coef->YBias = vdupq_n_u16((uint16_t)HRX_CONV_RGB_Y_BIAS);
    Coef->UvBias = vdupq_n_u16((uint16_t)HRX_CONV_RGB_UV_BIAS);
    Coef->FullRange = (Plan->QuantRange == HRX_RANGE_FULL) ? 1u : 0u;
}

// 有限范围 RGB 16 像素展开：vqsubq_u8 处理 < 16 钳零，32 位累加避免 (255 - 16) * 298 + 128 = 71350
// 越过 16 位无符号上限，右移 8 位后经 vqmovn_u16 饱和到 255，与 HrxConvExpandLimited 逐值相等。
static uint8x16_t HrxNeonExpandLimited(uint8x16_t V)
{
    uint8x16_t d8 = vqsubq_u8(V, vdupq_n_u8((uint8_t)HRX_CONV_LIM_OFFSET));
    uint16x8_t dLo = vmovl_u8(vget_low_u8(d8));
    uint16x8_t dHi = vmovl_u8(vget_high_u8(d8));
    uint16x4_t scale = vdup_n_u16((uint16_t)HRX_CONV_LIM_SCALE);
    uint32x4_t bias = vdupq_n_u32(HRX_CONV_LIM_BIAS);
    uint32x4_t a0 = vmlal_u16(bias, vget_low_u16(dLo), scale);
    uint32x4_t a1 = vmlal_u16(bias, vget_high_u16(dLo), scale);
    uint32x4_t a2 = vmlal_u16(bias, vget_low_u16(dHi), scale);
    uint32x4_t a3 = vmlal_u16(bias, vget_high_u16(dHi), scale);
    uint16x4_t s0 = vshrn_n_u32(a0, 8);
    uint16x4_t s1 = vshrn_n_u32(a1, 8);
    uint16x4_t s2 = vshrn_n_u32(a2, 8);
    uint16x4_t s3 = vshrn_n_u32(a3, 8);
    uint16x8_t uLo = vcombine_u16(s0, s1);
    uint16x8_t uHi = vcombine_u16(s2, s3);
    uint8x8_t nLo = vqmovn_u16(uLo);
    uint8x8_t nHi = vqmovn_u16(uHi);

    return vcombine_u8(nLo, nHi);
}

// 加载 16 个 BGR24 源像素并解交织为 B/G/R 三通道：水平不缩放时直接对只读源地址执行 vld3q_u8，
// 水平缩放时先按 MapX 只读收集到栈上 48 字节临时数组再解交织，不触写源帧缓冲。
static uint8x16x3_t HrxNeonLoadBgr16(const uint8_t *SrcRow, const uint32_t *MapX,
                                     uint32_t X, uint32_t UnscaledX)
{
    if (UnscaledX != 0u) {
        const uint8_t *srcPtr = SrcRow + (size_t)X * 3u;

        return vld3q_u8(srcPtr);
    }
    {
        uint8_t gather[48];
        const uint8_t *gatherPtr = gather;
        uint32_t k;

        for (k = 0u; k < 16u; k++) {
            const uint8_t *sp = SrcRow + (size_t)MapX[X + k] * 3u;

            gather[k * 3u + 0u] = sp[0];
            gather[k * 3u + 1u] = sp[1];
            gather[k * 3u + 2u] = sp[2];
        }
        return vld3q_u8(gatherPtr);
    }
}

// 计算 16 个 BGR24 像素各自的有限范围 Y、Cb、Cr（尚未做色度子采样平均）。
static void HrxNeonRgbToYuv16(const HRX_NEON_YUV_COEF *Coef, uint8x16x3_t Bgr,
                              uint8x16_t *OutY, uint8x16_t *OutU, uint8x16_t *OutV)
{
    uint8x16_t b = Bgr.val[0];
    uint8x16_t g = Bgr.val[1];
    uint8x16_t r = Bgr.val[2];
    uint8x8_t bLo, bHi, gLo, gHi, rLo, rHi;
    uint16x8_t accLo, accHi;
    uint8x8_t outLo, outHi;

    if (Coef->FullRange == 0u) {
        b = HrxNeonExpandLimited(b);
        g = HrxNeonExpandLimited(g);
        r = HrxNeonExpandLimited(r);
    }
    bLo = vget_low_u8(b);
    bHi = vget_high_u8(b);
    gLo = vget_low_u8(g);
    gHi = vget_high_u8(g);
    rLo = vget_low_u8(r);
    rHi = vget_high_u8(r);

    accLo = vmlal_u8(Coef->YBias, rLo, Coef->Yr);
    accLo = vmlal_u8(accLo, gLo, Coef->Yg);
    accLo = vmlal_u8(accLo, bLo, Coef->Yb);
    accHi = vmlal_u8(Coef->YBias, rHi, Coef->Yr);
    accHi = vmlal_u8(accHi, gHi, Coef->Yg);
    accHi = vmlal_u8(accHi, bHi, Coef->Yb);
    outLo = vshrn_n_u16(accLo, 8);
    outHi = vshrn_n_u16(accHi, 8);
    *OutY = vcombine_u8(outLo, outHi);

    accLo = vmlal_u8(Coef->UvBias, bLo, Coef->UbPos);
    accLo = vmlsl_u8(accLo, rLo, Coef->UrNeg);
    accLo = vmlsl_u8(accLo, gLo, Coef->UgNeg);
    accHi = vmlal_u8(Coef->UvBias, bHi, Coef->UbPos);
    accHi = vmlsl_u8(accHi, rHi, Coef->UrNeg);
    accHi = vmlsl_u8(accHi, gHi, Coef->UgNeg);
    outLo = vshrn_n_u16(accLo, 8);
    outHi = vshrn_n_u16(accHi, 8);
    *OutU = vcombine_u8(outLo, outHi);

    accLo = vmlal_u8(Coef->UvBias, rLo, Coef->VrPos);
    accLo = vmlsl_u8(accLo, gLo, Coef->VgNeg);
    accLo = vmlsl_u8(accLo, bLo, Coef->VbNeg);
    accHi = vmlal_u8(Coef->UvBias, rHi, Coef->VrPos);
    accHi = vmlsl_u8(accHi, gHi, Coef->VgNeg);
    accHi = vmlsl_u8(accHi, bHi, Coef->VbNeg);
    outLo = vshrn_n_u16(accLo, 8);
    outHi = vshrn_n_u16(accHi, 8);
    *OutV = vcombine_u8(outLo, outHi);
}

void HrxConvRowsNeon(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst,
                     uint32_t StartY, uint32_t EndY)
{
    const uint8_t *src = (const uint8_t *)SrcY;
    uint8_t *dst = (uint8_t *)Dst;
    const uint32_t *mapX;
    const uint32_t *mapY;
    uint32_t yStride;
    uint32_t outStride;
    uint32_t outW;
    uint32_t outH;
    uint32_t unscaledX;
    uint32_t x;
    uint32_t y;

    if (Plan == NULL || src == NULL || dst == NULL) {
        return;
    }
    if (Plan->SrcLayout.ColorFormat != HRX_COLOR_FMT_RGB) {
        HrxConvRowsScalar(Plan, SrcY, SrcUv, Dst, StartY, EndY);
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
    unscaledX = (Plan->SrcWidth == outW) ? 1u : 0u;
    if (unscaledX != 0u) {
        for (x = 0u; x < outW; x++) {
            if (mapX[x] != x) {
                unscaledX = 0u;
                break;
            }
        }
    }

    switch (Plan->OutFormat) {
    case HRX_CONV_OUT_NV12: {
        HRX_NEON_YUV_COEF coef;

        HrxNeonInitCoef(Plan, &coef);
        for (y = StartY; y < EndY; y += 2u) {
            uint32_t hasRow1 = (y + 1u < EndY) ? 1u : 0u;
            const uint8_t *s0 = src + (size_t)mapY[y] * yStride;
            const uint8_t *s1 = (hasRow1 != 0u) ? (src + (size_t)mapY[y + 1u] * yStride) : s0;
            uint8_t *d0 = dst + (size_t)y * outStride;
            uint8_t *d1 = d0 + outStride;
            uint8_t *duv = dst + (size_t)(outH + y / 2u) * outStride;

            for (x = 0u; x + 16u <= outW; x += 16u) {
                uint8x16x3_t bgr0 = HrxNeonLoadBgr16(s0, mapX, x, unscaledX);
                uint8x16_t y0, u0, v0, y1, u1, v1;
                uint16x8_t uSum, vSum;
                uint8x8x2_t uvPair;
                uint8_t *pD0 = d0 + x;
                uint8_t *pDuv = duv + x;

                HrxNeonRgbToYuv16(&coef, bgr0, &y0, &u0, &v0);
                if (hasRow1 != 0u) {
                    uint8x16x3_t bgr1 = HrxNeonLoadBgr16(s1, mapX, x, unscaledX);
                    uint8_t *pD1 = d1 + x;

                    HrxNeonRgbToYuv16(&coef, bgr1, &y1, &u1, &v1);
                    vst1q_u8(pD1, y1);
                } else {
                    u1 = u0;
                    v1 = v0;
                }
                vst1q_u8(pD0, y0);
                uSum = vpadalq_u8(vpaddlq_u8(u0), u1);
                vSum = vpadalq_u8(vpaddlq_u8(v0), v1);
                uvPair.val[0] = vrshrn_n_u16(uSum, 2);
                uvPair.val[1] = vrshrn_n_u16(vSum, 2);
                vst2_u8(pDuv, uvPair);
            }
            for (; x < outW; x += 2u) {
                uint32_t hasCol1 = (x + 1u < outW) ? 1u : 0u;
                uint32_t x1 = (hasCol1 != 0u) ? (x + 1u) : x;
                const uint8_t *p0 = s0 + (size_t)mapX[x] * 3u;
                const uint8_t *p1 = s0 + (size_t)mapX[x1] * 3u;
                const uint8_t *p2 = s1 + (size_t)mapX[x] * 3u;
                const uint8_t *p3 = s1 + (size_t)mapX[x1] * 3u;
                uint8_t y0, cb0, cr0, y1, cb1, cr1, y2, cb2, cr2, y3, cb3, cr3;

                HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, p0[0], p0[1], p0[2], &y0, &cb0, &cr0);
                HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, p1[0], p1[1], p1[2], &y1, &cb1, &cr1);
                HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, p2[0], p2[1], p2[2], &y2, &cb2, &cr2);
                HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, p3[0], p3[1], p3[2], &y3, &cb3, &cr3);
                d0[x] = y0;
                if (hasCol1 != 0u) {
                    d0[x + 1u] = y1;
                }
                if (hasRow1 != 0u) {
                    d1[x] = y2;
                    if (hasCol1 != 0u) {
                        d1[x + 1u] = y3;
                    }
                }
                if (x < outStride) {
                    duv[x] = HrxConvAvg4(cb0, cb1, cb2, cb3);
                }
                if (x + 1u < outStride) {
                    duv[x + 1u] = HrxConvAvg4(cr0, cr1, cr2, cr3);
                }
            }
        }
        break;
    }
    case HRX_CONV_OUT_YUY2: {
        HRX_NEON_YUV_COEF coef;

        HrxNeonInitCoef(Plan, &coef);
        for (y = StartY; y < EndY; y++) {
            const uint8_t *s0 = src + (size_t)mapY[y] * yStride;
            uint8_t *outRow = dst + (size_t)y * outStride;

            for (x = 0u; x + 16u <= outW; x += 16u) {
                uint8x16x3_t bgr = HrxNeonLoadBgr16(s0, mapX, x, unscaledX);
                uint8x16_t yv, uv, vv;
                uint8x8_t yLo, yHi;
                uint8x8x2_t ySplit;
                uint8x8x4_t yuy2;
                uint8_t *pOut = outRow + (size_t)x * 2u;

                HrxNeonRgbToYuv16(&coef, bgr, &yv, &uv, &vv);
                yLo = vget_low_u8(yv);
                yHi = vget_high_u8(yv);
                ySplit = vuzp_u8(yLo, yHi);
                yuy2.val[0] = ySplit.val[0];
                yuy2.val[1] = vrshrn_n_u16(vpaddlq_u8(uv), 1);
                yuy2.val[2] = ySplit.val[1];
                yuy2.val[3] = vrshrn_n_u16(vpaddlq_u8(vv), 1);
                vst4_u8(pOut, yuy2);
            }
            for (; x < outW; x += 2u) {
                const uint8_t *p0 = s0 + (size_t)mapX[x] * 3u;
                uint8_t y0, cb0, cr0;

                HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, p0[0], p0[1], p0[2], &y0, &cb0, &cr0);
                if (x + 1u < outW) {
                    const uint8_t *p1 = s0 + (size_t)mapX[x + 1u] * 3u;
                    uint8_t y1, cb1, cr1;

                    HrxConvRgbPixel(Plan->ChromaStandard, Plan->QuantRange, p1[0], p1[1], p1[2], &y1, &cb1, &cr1);
                    outRow[x * 2u] = y0;
                    outRow[x * 2u + 1u] = HrxConvAvg2(cb0, cb1);
                    outRow[x * 2u + 2u] = y1;
                    outRow[x * 2u + 3u] = HrxConvAvg2(cr0, cr1);
                } else {
                    outRow[x * 2u] = y0;
                    outRow[x * 2u + 1u] = cb0;
                }
            }
        }
        break;
    }
    case HRX_CONV_OUT_RGB32: {
        uint8x16_t alpha = vdupq_n_u8(0xFFu);
        uint32_t fullRange = (Plan->QuantRange == HRX_RANGE_FULL) ? 1u : 0u;

        for (y = StartY; y < EndY; y++) {
            uint32_t outY = (Plan->BottomUp != 0u) ? (outH - 1u - y) : y;
            const uint8_t *s0 = src + (size_t)mapY[y] * yStride;
            uint8_t *outRow = dst + (size_t)outY * outStride;

            for (x = 0u; x + 16u <= outW; x += 16u) {
                uint8x16x3_t bgr = HrxNeonLoadBgr16(s0, mapX, x, unscaledX);
                uint8x16x4_t bgra;
                uint8_t *pOut = outRow + (size_t)x * 4u;

                if (fullRange != 0u) {
                    bgra.val[0] = bgr.val[0];
                    bgra.val[1] = bgr.val[1];
                    bgra.val[2] = bgr.val[2];
                } else {
                    bgra.val[0] = HrxNeonExpandLimited(bgr.val[0]);
                    bgra.val[1] = HrxNeonExpandLimited(bgr.val[1]);
                    bgra.val[2] = HrxNeonExpandLimited(bgr.val[2]);
                }
                bgra.val[3] = alpha;
                vst4q_u8(pOut, bgra);
            }
            for (; x < outW; x++) {
                const uint8_t *p = s0 + (size_t)mapX[x] * 3u;

                outRow[x * 4u] = HrxConvRgbComponent(Plan->QuantRange, p[0]);
                outRow[x * 4u + 1u] = HrxConvRgbComponent(Plan->QuantRange, p[1]);
                outRow[x * 4u + 2u] = HrxConvRgbComponent(Plan->QuantRange, p[2]);
                outRow[x * 4u + 3u] = 0xFFu;
            }
        }
        break;
    }
    default:
        break;
    }
}

void HrxConvFrameNeon(const HRX_CONV_PLAN *Plan, const void *SrcY, const void *SrcUv, void *Dst)
{
    if (Plan == NULL) {
        return;
    }
    HrxConvRowsNeon(Plan, SrcY, SrcUv, Dst, 0u, Plan->OutHeight);
}
