// hrx_neon_host.h：主机 x64 单元测试编译 hrx_conv_neon.c 时使用的轻量级 ARM64 NEON 同语义内联兼容头。
// 文档：HRX-CAP-FDMA-CONV（frame-dma/design.md 的"性能"、frame-dma/testing.md）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 约束：仅在 !defined(_M_ARM64) && defined(HRX_HOSTTEST) 时启用，内核驱动（_M_ARM64）不引用本文件，
// 直接使用 WDK 提供的 <arm64_neon.h>。本文件仅实现 hrx_conv_neon.c 用到的向量类型与逐通道内联原语，
// 无符号/有符号位宽、饱和截断、配对累加与舍入右移均严格遵循 ARMv8-A Advanced SIMD 指令语义，
// 使主机单测能够原样编译 hrx_conv_neon.c 并与标量 C 实现逐字节比对。

#pragma once

#if defined(_M_ARM64) || !defined(HRX_HOSTTEST)
#error "hrx_neon_host.h is only for non-ARM64 HRX_HOSTTEST builds"
#endif

#include <stdint.h>

typedef struct { uint8_t  lane[8];  } uint8x8_t;
typedef struct { uint8x8_t val[2];  } uint8x8x2_t;
typedef struct { uint8x8_t val[4];  } uint8x8x4_t;
typedef struct { uint8_t  lane[16]; } uint8x16_t;
typedef struct { uint8x16_t val[3]; } uint8x16x3_t;
typedef struct { uint8x16_t val[4]; } uint8x16x4_t;
typedef struct { uint16_t lane[4];  } uint16x4_t;
typedef struct { uint16_t lane[8];  } uint16x8_t;
typedef struct { uint32_t lane[4];  } uint32x4_t;

static __inline uint8x16x3_t vld3q_u8(const uint8_t *Src)
{
    uint8x16x3_t r;
    uint32_t i;

    for (i = 0u; i < 16u; i++) {
        r.val[0].lane[i] = Src[i * 3u + 0u];
        r.val[1].lane[i] = Src[i * 3u + 1u];
        r.val[2].lane[i] = Src[i * 3u + 2u];
    }
    return r;
}

static __inline void vst1q_u8(uint8_t *Dst, uint8x16_t V)
{
    uint32_t i;

    for (i = 0u; i < 16u; i++) {
        Dst[i] = V.lane[i];
    }
}

static __inline void vst2_u8(uint8_t *Dst, uint8x8x2_t V)
{
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        Dst[i * 2u + 0u] = V.val[0].lane[i];
        Dst[i * 2u + 1u] = V.val[1].lane[i];
    }
}

static __inline void vst4_u8(uint8_t *Dst, uint8x8x4_t V)
{
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        Dst[i * 4u + 0u] = V.val[0].lane[i];
        Dst[i * 4u + 1u] = V.val[1].lane[i];
        Dst[i * 4u + 2u] = V.val[2].lane[i];
        Dst[i * 4u + 3u] = V.val[3].lane[i];
    }
}

static __inline void vst4q_u8(uint8_t *Dst, uint8x16x4_t V)
{
    uint32_t i;

    for (i = 0u; i < 16u; i++) {
        Dst[i * 4u + 0u] = V.val[0].lane[i];
        Dst[i * 4u + 1u] = V.val[1].lane[i];
        Dst[i * 4u + 2u] = V.val[2].lane[i];
        Dst[i * 4u + 3u] = V.val[3].lane[i];
    }
}

static __inline uint8x8_t vdup_n_u8(uint8_t X)
{
    uint8x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = X;
    }
    return r;
}

static __inline uint8x16_t vdupq_n_u8(uint8_t X)
{
    uint8x16_t r;
    uint32_t i;

    for (i = 0u; i < 16u; i++) {
        r.lane[i] = X;
    }
    return r;
}

static __inline uint16x4_t vdup_n_u16(uint16_t X)
{
    uint16x4_t r;
    uint32_t i;

    for (i = 0u; i < 4u; i++) {
        r.lane[i] = X;
    }
    return r;
}

static __inline uint16x8_t vdupq_n_u16(uint16_t X)
{
    uint16x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = X;
    }
    return r;
}

static __inline uint32x4_t vdupq_n_u32(uint32_t X)
{
    uint32x4_t r;
    uint32_t i;

    for (i = 0u; i < 4u; i++) {
        r.lane[i] = X;
    }
    return r;
}

static __inline uint8x8_t vget_low_u8(uint8x16_t V)
{
    uint8x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = V.lane[i];
    }
    return r;
}

static __inline uint8x8_t vget_high_u8(uint8x16_t V)
{
    uint8x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = V.lane[i + 8u];
    }
    return r;
}

static __inline uint8x16_t vcombine_u8(uint8x8_t Lo, uint8x8_t Hi)
{
    uint8x16_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = Lo.lane[i];
        r.lane[i + 8u] = Hi.lane[i];
    }
    return r;
}

static __inline uint16x4_t vget_low_u16(uint16x8_t V)
{
    uint16x4_t r;
    uint32_t i;

    for (i = 0u; i < 4u; i++) {
        r.lane[i] = V.lane[i];
    }
    return r;
}

static __inline uint16x4_t vget_high_u16(uint16x8_t V)
{
    uint16x4_t r;
    uint32_t i;

    for (i = 0u; i < 4u; i++) {
        r.lane[i] = V.lane[i + 4u];
    }
    return r;
}

static __inline uint16x8_t vcombine_u16(uint16x4_t Lo, uint16x4_t Hi)
{
    uint16x8_t r;
    uint32_t i;

    for (i = 0u; i < 4u; i++) {
        r.lane[i] = Lo.lane[i];
        r.lane[i + 4u] = Hi.lane[i];
    }
    return r;
}

// UQSUB Vd.16B, Vn.16B, Vm.16B：无符号饱和减法。
static __inline uint8x16_t vqsubq_u8(uint8x16_t A, uint8x16_t B)
{
    uint8x16_t r;
    uint32_t i;

    for (i = 0u; i < 16u; i++) {
        r.lane[i] = (A.lane[i] > B.lane[i]) ? (uint8_t)(A.lane[i] - B.lane[i]) : 0u;
    }
    return r;
}

// USHLL Vd.8H, Vn.8B, #0：8 位无符号零扩展到 16 位。
static __inline uint16x8_t vmovl_u8(uint8x8_t A)
{
    uint16x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = (uint16_t)A.lane[i];
    }
    return r;
}

// UMLAL Vd.8H, Vn.8B, Vm.8B：8 位无符号相乘并累加进 16 位无符号通道。
static __inline uint16x8_t vmlal_u8(uint16x8_t Acc, uint8x8_t A, uint8x8_t B)
{
    uint16x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = (uint16_t)(Acc.lane[i] + (uint16_t)A.lane[i] * (uint16_t)B.lane[i]);
    }
    return r;
}

// UMLSL Vd.8H, Vn.8B, Vm.8B：8 位无符号相乘并从 16 位无符号通道中减去。
static __inline uint16x8_t vmlsl_u8(uint16x8_t Acc, uint8x8_t A, uint8x8_t B)
{
    uint16x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = (uint16_t)(Acc.lane[i] - (uint16_t)A.lane[i] * (uint16_t)B.lane[i]);
    }
    return r;
}

// UMLAL Vd.4S, Vn.4H, Vm.4H：16 位无符号相乘并累加进 32 位无符号通道。
static __inline uint32x4_t vmlal_u16(uint32x4_t Acc, uint16x4_t A, uint16x4_t B)
{
    uint32x4_t r;
    uint32_t i;

    for (i = 0u; i < 4u; i++) {
        r.lane[i] = Acc.lane[i] + (uint32_t)A.lane[i] * (uint32_t)B.lane[i];
    }
    return r;
}

// SHRN Vd.8B, Vn.8H, #N：16 位无符号逻辑右移 N 位后截断低 8 位。
static __inline uint8x8_t vshrn_n_u16(uint16x8_t A, int N)
{
    uint8x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = (uint8_t)(A.lane[i] >> N);
    }
    return r;
}

// SHRN Vd.4H, Vn.4S, #N：32 位无符号逻辑右移 N 位后截断低 16 位。
static __inline uint16x4_t vshrn_n_u32(uint32x4_t A, int N)
{
    uint16x4_t r;
    uint32_t i;

    for (i = 0u; i < 4u; i++) {
        r.lane[i] = (uint16_t)(A.lane[i] >> N);
    }
    return r;
}

// RSHRN Vd.8B, Vn.8H, #N：带舍入偏置 (1 << (N - 1)) 的右移收窄。
static __inline uint8x8_t vrshrn_n_u16(uint16x8_t A, int N)
{
    uint8x8_t r;
    uint32_t bias = 1u << (N - 1);
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = (uint8_t)(((uint32_t)A.lane[i] + bias) >> N);
    }
    return r;
}

// UQXTN Vd.8B, Vn.8H：16 位无符号饱和收窄到 8 位无符号（大于 255 取 255）。
static __inline uint8x8_t vqmovn_u16(uint16x8_t A)
{
    uint8x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = (A.lane[i] > 255u) ? 255u : (uint8_t)A.lane[i];
    }
    return r;
}

// UADDLP Vd.8H, Vn.16B：相邻偶奇字节配对零扩展相加。
static __inline uint16x8_t vpaddlq_u8(uint8x16_t A)
{
    uint16x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = (uint16_t)A.lane[i * 2u] + (uint16_t)A.lane[i * 2u + 1u];
    }
    return r;
}

// UADALP Vd.8H, Vn.16B：相邻偶奇字节配对零扩展相加并累加进 16 位通道。
static __inline uint16x8_t vpadalq_u8(uint16x8_t Acc, uint8x16_t A)
{
    uint16x8_t r;
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        r.lane[i] = (uint16_t)(Acc.lane[i] + (uint16_t)A.lane[i * 2u] + (uint16_t)A.lane[i * 2u + 1u]);
    }
    return r;
}

// UZP1/UZP2 Vd.8B, Vn.8B, Vm.8B：拼接两个 8 字节向量后拆分为偶下标通道与奇下标通道。
static __inline uint8x8x2_t vuzp_u8(uint8x8_t A, uint8x8_t B)
{
    uint8x8x2_t r;
    uint8_t tmp[16];
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        tmp[i] = A.lane[i];
        tmp[i + 8u] = B.lane[i];
    }
    for (i = 0u; i < 8u; i++) {
        r.val[0].lane[i] = tmp[i * 2u];
        r.val[1].lane[i] = tmp[i * 2u + 1u];
    }
    return r;
}
