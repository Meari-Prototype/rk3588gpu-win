/*
 * mjpgtypes.h：硬件 MJPEG 解码 MFT 的输入输出媒体类型规则（纯逻辑）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 由输入的宽高与输出的子类型算输出的纹理尺寸、行距、样本字节与显示孔径，以及输出纹理池的
 * 份数。只依赖 <windows.h> 与 Media Foundation 的头文件；不分配内存、不写日志、不访问设备，
 * 因此 DLL 与单测工具可以用同一份规则。
 *
 * 规则与取值见模块文档的"类型与属性"一节 [VID-ENC-MJMFT]：
 * - 输出的宽高按 2 向上取整（NV12 与 YUY2 的纹理要求偶数尺寸）；宽或高为奇数时另设显示孔径。
 * - 系统内存样本的字节数：NV12 行距 w2、样本 w2*h2*3/2；YUY2 行距 2*w2、样本 2*w2*h2。
 * - 受理范围两个方向各 16～4096（本驱动 D3D11 一侧的受理范围）。
 * - 输出纹理池份数 N = clamp(m, 3, 32) + 2：m 取输出流属性仓的
 *   MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT_PROGRESSIVE，没有时取 MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT，
 *   两者都没有时取 4；多出的 2 份是 MFT 自己的（一份正在解码，一份解完等待取走）。
 */
#ifndef MJPGTYPES_H
#define MJPGTYPES_H

#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfobjects.h>
#include <mftransform.h>

#include <stdint.h>

/* 受理范围与样本池的限值。 */
#define MJT_SIZE_MIN 16u
#define MJT_SIZE_MAX 4096u
#define MJT_POOL_MIN 3u
#define MJT_POOL_MAX 32u
#define MJT_POOL_DEFAULT 4u

/* 一种输出类型的几何。W2 与 H2 是纹理的宽高，Stride 是系统内存样本的行距（字节），
 * SampleSize 是系统内存样本的字节数。Aperture 为 1 表示宽或高是奇数，需要设
 * MF_MT_MINIMUM_DISPLAY_APERTURE 为 ApertureWidth × ApertureHeight（即输入的宽高）。 */
typedef struct MJT_GEOM {
    uint32_t W2;
    uint32_t H2;
    uint32_t Stride;
    uint32_t SampleSize;
    int      Aperture;
    uint32_t ApertureWidth;
    uint32_t ApertureHeight;
} MJT_GEOM;

/* 宽高在本驱动的受理范围内。 */
static inline int
MjtSizeSupported(uint32_t width, uint32_t height)
{
    return width >= MJT_SIZE_MIN && width <= MJT_SIZE_MAX && height >= MJT_SIZE_MIN && height <= MJT_SIZE_MAX;
}

/* 输出子类型只有 NV12 与 YUY2 两种。 */
static inline int
MjtOutputSubtype(const GUID *subtype)
{
    return IsEqualGUID(subtype, &MFVideoFormat_NV12) || IsEqualGUID(subtype, &MFVideoFormat_YUY2);
}

/* 由输入宽高与输出子类型算几何。宽高超出受理范围或子类型不是 NV12、YUY2 时返回 0，
 * g 不写；成功返回 1。 */
static inline int
MjtOutputGeometry(uint32_t width, uint32_t height, const GUID *subtype, MJT_GEOM *g)
{
    uint32_t w2, h2;

    if (!MjtSizeSupported(width, height) || !MjtOutputSubtype(subtype)) {
        return 0;
    }
    w2 = (width + 1u) & ~1u;
    h2 = (height + 1u) & ~1u;
    g->W2 = w2;
    g->H2 = h2;
    g->Aperture = ((width & 1u) != 0u || (height & 1u) != 0u) ? 1 : 0;
    g->ApertureWidth = width;
    g->ApertureHeight = height;
    if (IsEqualGUID(subtype, &MFVideoFormat_NV12)) {
        g->Stride = w2;
        g->SampleSize = w2 * h2 * 3u / 2u;
    } else {
        g->Stride = 2u * w2;
        g->SampleSize = 2u * w2 * h2;
    }
    return 1;
}

/* 输出纹理池的份数。streamAttrs 可以为 NULL（没有输出流属性仓时按缺省的 4 张算）。
 * 读取顺序与限值见文件头。 */
static inline uint32_t
MjtPoolCount(IMFAttributes *streamAttrs)
{
    UINT32 m = MJT_POOL_DEFAULT;
    UINT32 value = 0;

    if (streamAttrs != NULL) {
        if (IMFAttributes_GetUINT32(streamAttrs, &MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT_PROGRESSIVE, &value) == S_OK) {
            m = value;
        } else if (IMFAttributes_GetUINT32(streamAttrs, &MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT, &value) == S_OK) {
            m = value;
        }
    }
    if (m < MJT_POOL_MIN) {
        m = MJT_POOL_MIN;
    } else if (m > MJT_POOL_MAX) {
        m = MJT_POOL_MAX;
    }
    return m + 2u;
}

#endif /* MJPGTYPES_H */
