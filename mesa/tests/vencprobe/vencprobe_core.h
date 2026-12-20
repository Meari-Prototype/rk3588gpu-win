/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_core.h：编码探针的纯逻辑部分。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 本文件只做不依赖设备的工作，由 vencprobe_test 在电脑上单测：
 *   - 三种源图样：A 取解码探针 MF 向量的图样（vdecprobe_gen.h 的 VpgVecLuma、VpgVecCb、
 *     VpgVecCr），B 是本文件自定的确定性纹理（每像素做一步 xorshift，每帧水平平移 4 像素），
 *     用来产生残差与运动；C 是图样 A 的亮度加逐帧独立的小噪声，只用于码率组；
 *   - PSNR：同一平面上逐个像素算均方误差，两个平面相同时记 99 dB；
 *   - MD5：按 RFC 1321 自写，用于记下每一帧解码结果与码流的摘要；
 *   - 语法核对：按 Annex B 切 NAL，用 vdecprobe_h264.h 已解析出的 SPS、PPS 与片头逐字段与
 *     期望比较，不符的字段连期望值与读到的值一起列出。参数集与片头的解析不另写；
 *   - 段表：七段（尺寸、profile、QP、帧数、图样）与每帧的帧类型，由 VpcSegmentPlan 生成；按尺寸切拍
 *     （VpcPieceEnd，-h264e 的判定与 -verify 共用）；另有几个判据的换算：按图样与 QP 的 PSNR 下限、0x400C
 *     换算的平均 QP、两遍码流的第一处不同（VpcPassDiff）与帧间预测的检查（VpcInterOk）；
 *   - 语法核对的期望值：按段表与 H.264 规范推导（VpcSyntaxExpect、Table A-1 的 VpcLevelIdc），不取编码库的输出；
 *   - HEVC 一支的同样三件：六段的段表（VpcH265SegmentPlan）与几何（VpcH265Geometry：编码宽高、裁剪窗偏移、
 *     CTU 数与编码尺寸里的 8×8 块数）；语法核对（VpcCheckH265Syntax，解析用 vdecprobe_hevc.h：参数集与片头的
 *     字段、逐帧的片类型、POC 低位与片 QP，期望值由调用方填）；平均 QP 的除数按编码换成宏块数或 8×8 块数
 *     （VpcAverageQp 的入参是块数）；
 *   - 码率组（-rc）：五种配置的码率表（名字、模式、目标、峰值、缓冲）、开关值的解析、一段 270 帧的段表、
 *     累计统计（位数、帧 QP 的最小与最大、顶到上下限的帧数）、最后一个码率窗口与四个判据（CBR 最后一个窗口的
 *     ±10%、峰值 VBR 的累计上限、每帧的平均 QP 在上下限之内、低延迟的单帧上限与超限帧之后一帧的 QP 要升高），
 *     以及三种输出行的整数格式（kbps 与 err 按千分数的截断）；
 *   - -save 的 .md5 一行的写与读（VpcRecordFormat、VpcRecordParse、没有板上解码结果的写法 VpcRecordNoDecode）、
 *     -fill 的取值（VpcFillParse）、驱动日志里按片段取行（VpcLineFind）、护栏页的核对（VpcAllEqual）；
 *   - 两核组（-mcore）：两个编码上下文各连续提交时每帧的期望编码核与两核的期望启动数（VpcMcPlan，期望启动数
 *     只写进 INFO 行）、读 VIDEO_STATE 之后的前置判定（VpcMcPrecheck）、一次运行的判定（VpcMcVerdict，增量按
 *     32 位无符号相减，dispatch 按三条判：两个核的启动增量之和等于提交的作业数、两个核都至少启动过、成对启动
 *     不小于 1）、一段码流与参照的逐字节比对（VpcMcStreamDiff）、序列状态在一帧之后的推进（VpcMcSeqNext）；
 *   - 故障组（-mcorefault）：驱动日志行首时刻的解析（VpcMcStampUs）、坏帧实际落在哪个核的判定（VpcMcfLanding）
 *     与一次故障运行的四项判定（VpcMcFaultVerdict：坏帧按失败收尾、另一个核每帧与每遍都通过、页错误与复位只在
 *     一个核上、另一个核有帧落在复位期间）。
 *
 * 图样只写进调用方给的内存，不显示。所有函数都是纯函数：不分配内存、不写日志、没有全局状态。
 * 本文件以 /W4 /WX 编译，函数写成 static inline 以免未用到时报未使用函数。
 */

#ifndef VENCPROBE_CORE_H
#define VENCPROBE_CORE_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../vdecprobe/vdecprobe_gen.h"
#include "../vdecprobe/vdecprobe_h264.h"
#include "../vdecprobe/vdecprobe_hevc.h"

/* ---- 源图样 ------------------------------------------------------------------------------------------------------ */

/*
 * 图样 A、B 与 C。A 用解码探针的 MF 向量图样，覆盖平滑渐变与一块高对比的平坦区域；
 * B 用伪随机纹理，覆盖残差编码与运动搜索；C 只用于码率组（-rc）：图样 A 的亮度每个像素加一个
 * 逐帧独立的整数噪声（−4～+4），色度与图样 A 相同。三者都是确定性函数，同一帧号得到同一帧。
 */
#define VPC_PATTERN_A   0u
#define VPC_PATTERN_B   1u
#define VPC_PATTERN_C   2u

/* 图样 C 的噪声幅度：每个亮度像素加 −VPC_NOISE_C_AMP～+VPC_NOISE_C_AMP 之间的一个整数。 */
#define VPC_NOISE_C_AMP 4

/* 图样 B 每帧水平平移的像素数。 */
#define VPC_PATTERN_SHIFT 4u

/*
 * 图样 B 的一个纹理值：像素坐标与盐算出一个非零的种子，做一步 xorshift32，取高 8 位。
 * 种子按坐标散开，相邻像素的值互不相关；盐区分亮度与两个色度平面。
 */
static inline uint32_t
VpcXorShift32 (uint32_t State)
{
  State ^= State << 13;
  State ^= State >> 17;
  State ^= State << 5;
  return State;
}

static inline uint8_t
VpcTexture (uint32_t X, uint32_t Y, uint32_t Salt)
{
  uint32_t State = ((((X + 1u) * 0x9E3779B9u) ^ ((Y + 1u) * 0x85EBCA6Bu)) ^ Salt) | 1u;

  return (uint8_t)(VpcXorShift32 (State) >> 24);
}

/* 图样 B 的亮度：Frame 越大整幅纹理越向右移，移出右边的像素从左边回来。 */
static inline uint8_t
VpcLumaB (uint32_t X, uint32_t Y, uint32_t Width, uint32_t Frame)
{
  uint32_t Shift;
  uint32_t SourceX;

  if (Width == 0u) {
    return 0u;
  }
  Shift   = (VPC_PATTERN_SHIFT * Frame) % Width;
  SourceX = (X + Width - Shift) % Width;
  return VpcTexture (SourceX, Y, 0x5A17u);
}

/* 图样 B 的色度：平面宽是亮度的一半，因此每帧平移 2 像素。 */
static inline uint8_t
VpcChromaB (uint32_t X, uint32_t Y, uint32_t ChromaWidth, uint32_t Frame, uint32_t Salt)
{
  uint32_t Shift;
  uint32_t SourceX;

  if (ChromaWidth == 0u) {
    return 0u;
  }
  Shift   = ((VPC_PATTERN_SHIFT / 2u) * Frame) % ChromaWidth;
  SourceX = (X + ChromaWidth - Shift) % ChromaWidth;
  return VpcTexture (SourceX, Y, Salt);
}

/*
 * 图样 C 的噪声项：坐标与帧号散开成一个非零种子，做一步 xorshift32，取第 8～31 位对 9 取余再减 4，
 * 得 −4～+4 的整数。种子含帧号，所以每帧的噪声互不相关，帧间预测去不掉它；同一帧同一像素的值确定。
 */
static inline int32_t
VpcNoiseC (uint32_t X, uint32_t Y, uint32_t Frame)
{
  uint32_t State = (((X + 1u) * 0x9E3779B9u) ^ ((Y + 1u) * 0x85EBCA6Bu) ^ ((Frame + 1u) * 0xC2B2AE35u)) | 1u;

  return (int32_t)((VpcXorShift32 (State) >> 8) % (uint32_t)(2 * VPC_NOISE_C_AMP + 1)) - VPC_NOISE_C_AMP;
}

/* 图样 C 的亮度：图样 A 加噪声项，结果限在 0～255。 */
static inline uint8_t
VpcLumaC (uint32_t X, uint32_t Y, uint32_t Width, uint32_t Height, uint32_t Frame)
{
  int32_t Value = (int32_t)VpgVecLuma (X, Y, Width, Height, Frame) + VpcNoiseC (X, Y, Frame);

  if (Value < 0) {
    return 0u;
  }
  if (Value > 255) {
    return 255u;
  }
  return (uint8_t)Value;
}

/*
 * 亮度平面的一个像素。图样 A 与 C 取 VpgVecLuma，所以要 Width 与 Height 都不小于 2（该函数
 * 按 Width - 1、Height - 1 缩放渐变）。色度平面的坐标按半分辨率传入；图样 C 的色度与图样 A 相同。
 */
static inline uint8_t
VpcLuma (uint32_t Pattern, uint32_t X, uint32_t Y, uint32_t Width, uint32_t Height, uint32_t Frame)
{
  if (Pattern == VPC_PATTERN_B) {
    return VpcLumaB (X, Y, Width, Frame);
  }
  if (Pattern == VPC_PATTERN_C) {
    return VpcLumaC (X, Y, Width, Height, Frame);
  }
  return VpgVecLuma (X, Y, Width, Height, Frame);
}

static inline uint8_t
VpcChromaU (uint32_t Pattern, uint32_t X, uint32_t Y, uint32_t Width, uint32_t Frame)
{
  if (Pattern == VPC_PATTERN_B) {
    return VpcChromaB (X, Y, Width / 2u, Frame, 0x2B7Fu);
  }
  return VpgVecCb (Frame);
}

static inline uint8_t
VpcChromaV (uint32_t Pattern, uint32_t X, uint32_t Y, uint32_t Width, uint32_t Frame)
{
  if (Pattern == VPC_PATTERN_B) {
    return VpcChromaB (X, Y, Width / 2u, Frame, 0x71C3u);
  }
  return VpgVecCr (Frame);
}

/*
 * 写一帧 NV12：Luma 是 Width x Height 的亮度平面，Chroma 是 (Width / 2) x (Height / 2) 的
 * 交织色度平面（Cb 在前），两者各按自己的行距。宽与高须为偶数，图样 A 另须都不小于 2。
 */
static inline void
VpcFillFrame (uint32_t Pattern, uint32_t Width, uint32_t Height, uint32_t Frame, uint8_t *Luma,
              size_t LumaStride, uint8_t *Chroma, size_t ChromaStride)
{
  uint32_t X;
  uint32_t Y;

  for (Y = 0; Y < Height; Y++) {
    uint8_t *Row = Luma + ((size_t)Y * LumaStride);

    for (X = 0; X < Width; X++) {
      Row[X] = VpcLuma (Pattern, X, Y, Width, Height, Frame);
    }
  }
  for (Y = 0; Y < (Height / 2u); Y++) {
    uint8_t *Row = Chroma + ((size_t)Y * ChromaStride);

    for (X = 0; X < (Width / 2u); X++) {
      Row[2u * X]      = VpcChromaU (Pattern, X, Y, Width, Frame);
      Row[2u * X + 1u] = VpcChromaV (Pattern, X, Y, Width, Frame);
    }
  }
}

/* ---- PSNR -------------------------------------------------------------------------------------------------------- */

/* 两个平面逐像素相同时的 PSNR。相同时均方误差为 0，PSNR 没有上限，按 99 dB 记。 */
#define VPC_PSNR_SAME 99.0

/*
 * 一个平面的 PSNR：均方误差按 8 位样本算，PSNR = 10 x log10(255^2 / MSE)。两个平面相同时
 * 记 VPC_PSNR_SAME。宽或高为 0 时没有像素，也按相同处理。方向与行距可以不同。
 */
static inline double
VpcPsnr (const uint8_t *Ref, size_t RefStride, const uint8_t *Got, size_t GotStride, uint32_t Width,
         uint32_t Height)
{
  uint64_t Sum = 0;
  uint32_t X;
  uint32_t Y;
  double   Mse;

  if ((Width == 0u) || (Height == 0u)) {
    return VPC_PSNR_SAME;
  }
  for (Y = 0; Y < Height; Y++) {
    const uint8_t *RefRow = Ref + ((size_t)Y * RefStride);
    const uint8_t *GotRow = Got + ((size_t)Y * GotStride);

    for (X = 0; X < Width; X++) {
      int32_t Diff = (int32_t)RefRow[X] - (int32_t)GotRow[X];

      Sum += (uint64_t)(Diff * Diff);
    }
  }
  if (Sum == 0u) {
    return VPC_PSNR_SAME;
  }
  Mse = (double)Sum / ((double)Width * (double)Height);
  return 10.0 * log10 ((255.0 * 255.0) / Mse);
}

/* ---- 护栏页 ------------------------------------------------------------------------------------------------------ */

/*
 * Bytes 字节是否都等于 Fill。护栏页（每块分配数据区之后的一页）建分配时填满一个固定值，作业写出分配之外时这一页
 * 会变；每帧完成之后据此核对。返回 1 = 都相等；否则返回 0，*Off 是第一个不等字节的偏移。Bytes 为 0 时返回 1。
 */
static inline int
VpcAllEqual (const uint8_t *Data, size_t Bytes, uint8_t Fill, size_t *Off)
{
  size_t I;

  for (I = 0u; I < Bytes; I++) {
    if (Data[I] != Fill) {
      *Off = I;
      return 0;
    }
  }
  *Off = 0u;
  return 1;
}

/* ---- MD5（RFC 1321） --------------------------------------------------------------------------------------------- */

/*
 * MD5 的上下文。可以分多次传入数据，摘要与一次传入相同；接口只有本文件实现，按 RFC 1321 的
 * 四个状态字、64 步与填充规则写，不引用系统或第三方实现。
 */
typedef struct {
  uint32_t State[4];
  uint64_t Total;    /* 已传入入的字节数（含填充） */
  uint8_t  Block[64];
  uint32_t Used;     /* Block 里已用的字节数 */
} VPC_MD5;

static inline uint32_t
VpcRotateLeft (uint32_t Value, unsigned Bits)
{
  return (Value << Bits) | (Value >> (32u - Bits));
}

static inline uint32_t
VpcMd5F (uint32_t X, uint32_t Y, uint32_t Z)
{
  return (X & Y) | (~X & Z);
}

static inline uint32_t
VpcMd5G (uint32_t X, uint32_t Y, uint32_t Z)
{
  return (X & Z) | (Y & ~Z);
}

static inline uint32_t
VpcMd5H (uint32_t X, uint32_t Y, uint32_t Z)
{
  return X ^ Y ^ Z;
}

static inline uint32_t
VpcMd5I (uint32_t X, uint32_t Y, uint32_t Z)
{
  return Y ^ (X | ~Z);
}

/* 一轮 64 步。K 是每一步加上的常数（abs(sin(i + 1)) x 2^32 取整），S 是循环左移的位数。 */
static inline void
VpcMd5Block (VPC_MD5 *Ctx, const uint8_t *Block)
{
  static const uint32_t K[64] = {
    0xD76AA478u, 0xE8C7B756u, 0x242070DBu, 0xC1BDCEEEu, 0xF57C0FAFu, 0x4787C62Au, 0xA8304613u, 0xFD469501u,
    0x698098D8u, 0x8B44F7AFu, 0xFFFF5BB1u, 0x895CD7BEu, 0x6B901122u, 0xFD987193u, 0xA679438Eu, 0x49B40821u,
    0xF61E2562u, 0xC040B340u, 0x265E5A51u, 0xE9B6C7AAu, 0xD62F105Du, 0x02441453u, 0xD8A1E681u, 0xE7D3FBC8u,
    0x21E1CDE6u, 0xC33707D6u, 0xF4D50D87u, 0x455A14EDu, 0xA9E3E905u, 0xFCEFA3F8u, 0x676F02D9u, 0x8D2A4C8Au,
    0xFFFA3942u, 0x8771F681u, 0x6D9D6122u, 0xFDE5380Cu, 0xA4BEEA44u, 0x4BDECFA9u, 0xF6BB4B60u, 0xBEBFBC70u,
    0x289B7EC6u, 0xEAA127FAu, 0xD4EF3085u, 0x04881D05u, 0xD9D4D039u, 0xE6DB99E5u, 0x1FA27CF8u, 0xC4AC5665u,
    0xF4292244u, 0x432AFF97u, 0xAB9423A7u, 0xFC93A039u, 0x655B59C3u, 0x8F0CCC92u, 0xFFEFF47Du, 0x85845DD1u,
    0x6FA87E4Fu, 0xFE2CE6E0u, 0xA3014314u, 0x4E0811A1u, 0xF7537E82u, 0xBD3AF235u, 0x2AD7D2BBu, 0xEB86D391u,
  };
  static const unsigned S[64] = {
    7u, 12u, 17u, 22u, 7u, 12u, 17u, 22u, 7u, 12u, 17u, 22u, 7u, 12u, 17u, 22u,
    5u, 9u, 14u, 20u, 5u, 9u, 14u, 20u, 5u, 9u, 14u, 20u, 5u, 9u, 14u, 20u,
    4u, 11u, 16u, 23u, 4u, 11u, 16u, 23u, 4u, 11u, 16u, 23u, 4u, 11u, 16u, 23u,
    6u, 10u, 15u, 21u, 6u, 10u, 15u, 21u, 6u, 10u, 15u, 21u, 6u, 10u, 15u, 21u,
  };
  uint32_t M[16];
  uint32_t A = Ctx->State[0];
  uint32_t B = Ctx->State[1];
  uint32_t C = Ctx->State[2];
  uint32_t D = Ctx->State[3];
  unsigned I;

  for (I = 0; I < 16u; I++) {
    M[I] = (uint32_t)Block[4u * I] | ((uint32_t)Block[4u * I + 1u] << 8) |
           ((uint32_t)Block[4u * I + 2u] << 16) | ((uint32_t)Block[4u * I + 3u] << 24);
  }
  for (I = 0; I < 64u; I++) {
    uint32_t F;
    unsigned G;
    uint32_t Temp;

    if (I < 16u) {
      F = VpcMd5F (B, C, D);
      G = I;
    } else if (I < 32u) {
      F = VpcMd5G (B, C, D);
      G = ((5u * I) + 1u) % 16u;
    } else if (I < 48u) {
      F = VpcMd5H (B, C, D);
      G = ((3u * I) + 5u) % 16u;
    } else {
      F = VpcMd5I (B, C, D);
      G = (7u * I) % 16u;
    }
    Temp = D;
    D    = C;
    C    = B;
    B    = B + VpcRotateLeft (A + F + K[I] + M[G], S[I]);
    A    = Temp;
  }
  Ctx->State[0] += A;
  Ctx->State[1] += B;
  Ctx->State[2] += C;
  Ctx->State[3] += D;
}

static inline void
VpcMd5Init (VPC_MD5 *Ctx)
{
  Ctx->State[0] = 0x67452301u;
  Ctx->State[1] = 0xEFCDAB89u;
  Ctx->State[2] = 0x98BADCFEu;
  Ctx->State[3] = 0x10325476u;
  Ctx->Total    = 0;
  Ctx->Used     = 0;
}

static inline void
VpcMd5Update (VPC_MD5 *Ctx, const void *Data, size_t Bytes)
{
  const uint8_t *Src = (const uint8_t *)Data;

  Ctx->Total += (uint64_t)Bytes;
  while (Bytes != 0u) {
    uint32_t Take = 64u - Ctx->Used;

    if ((size_t)Take > Bytes) {
      Take = (uint32_t)Bytes;
    }
    memcpy (Ctx->Block + Ctx->Used, Src, Take);
    Ctx->Used += Take;
    Src += Take;
    Bytes -= Take;
    if (Ctx->Used == 64u) {
      VpcMd5Block (Ctx, Ctx->Block);
      Ctx->Used = 0;
    }
  }
}

/* 补 0x80、补到 56 字节的倍数、写 8 字节的小端比特数，再取四个状态字的小端字节序。 */
static inline void
VpcMd5Final (VPC_MD5 *Ctx, uint8_t Digest[16])
{
  uint64_t Bits = Ctx->Total * 8u;
  uint8_t  Pad[64];
  uint32_t PadBytes;
  unsigned I;

  PadBytes = (Ctx->Used < 56u) ? (56u - Ctx->Used) : (120u - Ctx->Used);
  memset (Pad, 0, sizeof (Pad));
  Pad[0] = 0x80u;
  VpcMd5Update (Ctx, Pad, PadBytes);
  for (I = 0; I < 8u; I++) {
    Pad[I] = (uint8_t)((Bits >> (8u * I)) & 0xFFu);
  }
  VpcMd5Update (Ctx, Pad, 8u);
  for (I = 0; I < 16u; I++) {
    Digest[I] = (uint8_t)((Ctx->State[I / 4u] >> (8u * (I % 4u))) & 0xFFu);
  }
}

static inline void
VpcMd5 (const void *Data, size_t Bytes, uint8_t Digest[16])
{
  VPC_MD5 Ctx;

  VpcMd5Init (&Ctx);
  VpcMd5Update (&Ctx, Data, Bytes);
  VpcMd5Final (&Ctx, Digest);
}

/* 摘要写成 32 个小写十六进制字符加结尾的 0；Text 至少要 33 字节。 */
static inline void
VpcMd5Hex (const uint8_t Digest[16], char *Text)
{
  static const char Hex[17] = "0123456789abcdef";
  unsigned I;

  for (I = 0; I < 16u; I++) {
    Text[2u * I]      = Hex[Digest[I] >> 4];
    Text[2u * I + 1u] = Hex[Digest[I] & 15u];
  }
  Text[32] = '\0';
}

/* ---- 语法核对 ---------------------------------------------------------------------------------------------------- */

/*
 * 核对结果。VPC_SYNTAX_OK 表示解析成功且每个字段都与期望相同；VPC_SYNTAX_MISMATCH 表示解析
 * 成功但有字段不符，不符的字段在 Diff 里；VPC_SYNTAX_BAD_STREAM 表示码流的结构或语法解析
 * 不成立，位置在 ErrField（"sps"、"pps"、"slice" 等），解析器的返回码在 Err。
 */
enum {
  VPC_SYNTAX_OK        = 0,
  VPC_SYNTAX_MISMATCH  = 1,
  VPC_SYNTAX_BAD_STREAM = 2
};

/* 参数集都不长；片头按同样的上限只取码流的前若干字节，够了。 */
#define VPC_MAX_HEADER_BYTES 1024u

/* 一次核对最多记录的不符字段数。DiffCount 仍按全部不符计数。 */
#define VPC_SYNTAX_MAX_DIFF  20u

/*
 * 期望值，语义与 H.264 同名语法元素相同。编码探针用 VpcSyntaxExpect 按段表与规范算出，不取编码库的输出。
 * frame_num 与 POC 的模数由码流自己的 SPS 决定，所以期望里只给"距上一个 IDR 的帧数"，由 VpcCheckSyntax 解析出
 * SPS 之后再按模数折算。
 */
typedef struct {
  uint32_t Width;                    /* 裁剪后的亮度宽度 */
  uint32_t Height;                   /* 裁剪后的亮度高度 */
  uint32_t ProfileIdc;
  uint32_t ConstraintFlags;          /* constraint_set0～5 与两个保留位 */
  uint32_t LevelIdc;
  uint32_t PocOrderCntType;
  uint32_t MaxNumRefFrames;
  uint32_t FrameMbsOnlyFlag;
  uint32_t Direct8x8InferenceFlag;
  uint32_t EntropyCodingMode;        /* PPS 的 entropy_coding_mode_flag */
  uint32_t Transform8x8;             /* PPS 的 transform_8x8_mode_flag */
  uint32_t WeightedPred;             /* PPS 的 weighted_pred_flag */
  uint32_t DeblockingControlPresent; /* PPS 的 deblocking_filter_control_present_flag */
  uint32_t SliceKind;                /* 0 P、1 B、2 I；按 slice_type 去掉 +5 之后比较 */
  uint32_t IsIdr;                    /* 片头所在 NAL 的类型是否为 5 */
  uint32_t FramesSinceIdr;           /* 本帧距上一个 IDR 的帧数（IDR 为 0）；frame_num 与 POC 由它折算 */
  uint32_t IdrPicId;
  uint32_t Qp;                       /* 26 + PPS 的 pic_init_qp_minus26 + 片头 slice_qp_delta */
  uint32_t DisableDeblocking;        /* 片头的 disable_deblocking_filter_idc */
} VPC_SYNTAX_WANT;

/* 一个不符的字段。名字是英文，可直接打印；数值是读到的与期望的取值。 */
typedef struct {
  const char *Field;
  int64_t     Want;
  int64_t     Got;
} VPC_SYNTAX_DIFF;

typedef struct {
  int             Err;        /* 解析失败时的 VPH_ERR_*，成功时为 0 */
  const char     *ErrField;   /* 解析失败的位置，成功时为 NULL */
  uint32_t        NalCount;
  uint32_t        SliceCount;
  uint32_t        DiffCount;  /* 不符的字段总数 */
  uint32_t        DiffStored; /* Diff 里记下的条数，最多 VPC_SYNTAX_MAX_DIFF */
  VPC_SYNTAX_DIFF Diff[VPC_SYNTAX_MAX_DIFF];
  VPH_SPS         Sps;
  VPH_PPS         Pps;
  VPH_SLICE       Slice;      /* 第一片的片头 */
  uint32_t        SliceHeaderBits; /* 第一片的片头在 RBSP 里占的位数（NAL 头之后算起） */
  uint32_t        CabacAlignOk;    /* CABAC 时片头之后到字节边界都是 1（cabac_alignment_one_bit）；CAVLC 时恒为 1 */
} VPC_SYNTAX;

static inline void
VpcSyntaxNote (VPC_SYNTAX *Out, const char *Field, int64_t Want, int64_t Got)
{
  if (Want == Got) {
    return;
  }
  Out->DiffCount++;
  if (Out->DiffStored < VPC_SYNTAX_MAX_DIFF) {
    Out->Diff[Out->DiffStored].Field = Field;
    Out->Diff[Out->DiffStored].Want  = Want;
    Out->Diff[Out->DiffStored].Got   = Got;
    Out->DiffStored++;
  }
}

/*
 * 核对一段 Annex B 码流：切出每个 NAL，解析 SPS、PPS 与片头（都用 vdecprobe_h264.h 的实现），
 * 再逐字段与 Want 比较。一帧一片时检查的那一片就是整帧的片头；多片时只比较第一片，其数量
 * 记在 SliceCount。
 *
 * 数据末尾与片相关的零字节不属于 RBSP，先去掉。参数集整段解析；片只取前 VPC_MAX_HEADER_BYTES
 * 字节，足够读出片头字段。码流里没有 SPS、PPS 或片时按结构不成立处理。
 */
static inline int
VpcCheckSyntax (const uint8_t *Stream, size_t Bytes, const VPC_SYNTAX_WANT *Want, VPC_SYNTAX *Out)
{
  uint8_t Rbsp[VPC_MAX_HEADER_BYTES];
  size_t  Pos = 0;
  size_t  RbspBytes = 0;
  VPH_NAL Nal;
  VPH_BITS Bits;
  uint32_t HaveSps = 0;
  uint32_t HavePps = 0;
  int     Rc;

  memset (Out, 0, sizeof (*Out));
  while (VphNextNal (Stream, Bytes, &Pos, &Nal) != 0) {
    uint8_t Header       = Stream[Nal.Header];
    uint32_t Type        = (uint32_t)(Header & 0x1Fu);
    size_t  PayloadBytes = Nal.End - Nal.Payload;
    size_t  Take;

    Out->NalCount++;
    while ((PayloadBytes != 0u) && (Stream[Nal.Payload + PayloadBytes - 1u] == 0u)) {
      PayloadBytes--;
    }
    if ((Type != 7u) && (Type != 8u) && (Type != 5u) && (Type != 1u)) {
      continue;
    }
    Take = PayloadBytes;
    if (Take > VPC_MAX_HEADER_BYTES) {
      if ((Type == 7u) || (Type == 8u)) {
        Out->ErrField = (Type == 7u) ? "sps" : "pps";
        return VPC_SYNTAX_BAD_STREAM;
      }
      Take = VPC_MAX_HEADER_BYTES;
    }
    Rc = VphUnescape (Stream + Nal.Payload, Take, Rbsp, sizeof (Rbsp), &RbspBytes);
    if (Rc != VPH_OK) {
      Out->Err      = Rc;
      Out->ErrField = "nal";
      return VPC_SYNTAX_BAD_STREAM;
    }
    VphBitsInit (&Bits, Rbsp, RbspBytes);
    if (Type == 7u) {
      Rc = VphParseSps (&Bits, &Out->Sps);
      if (Rc != VPH_OK) {
        Out->Err      = Rc;
        Out->ErrField = "sps";
        return VPC_SYNTAX_BAD_STREAM;
      }
      HaveSps = 1;
    } else if (Type == 8u) {
      if (HaveSps == 0u) {
        Out->ErrField = "pps-before-sps";
        return VPC_SYNTAX_BAD_STREAM;
      }
      Rc = VphParsePps (&Bits, &Out->Sps, &Out->Pps);
      if (Rc != VPH_OK) {
        Out->Err      = Rc;
        Out->ErrField = "pps";
        return VPC_SYNTAX_BAD_STREAM;
      }
      HavePps = 1;
    } else {
      if (HavePps == 0u) {
        Out->ErrField = "slice-before-pps";
        return VPC_SYNTAX_BAD_STREAM;
      }
      if (Out->SliceCount == 0u) {
        Rc = VphParseSliceHeader (&Bits, &Out->Sps, &Out->Pps, Header, (uint32_t)Nal.StartCode,
                                  (uint32_t)(Nal.End - Nal.StartCode), &Out->Slice);
        if (Rc != VPH_OK) {
          Out->Err      = Rc;
          Out->ErrField = "slice";
          return VPC_SYNTAX_BAD_STREAM;
        }
        /* 片头的长度按规范的条件逐项读出（例如 idr_pic_id 只在 nal_unit_type 5 时有）；硬件多写或少写一项时，
           后面的字段与片数据的起点都会错位。CABAC 的片数据从字节边界起，片头之后到边界的位都是
           cabac_alignment_one_bit（7.3.4），这是片头长度的直接判据。 */
        Out->SliceHeaderBits = (uint32_t)Bits.BitPos;
        Out->CabacAlignOk    = 1u;
        if (Out->Pps.EntropyCodingModeFlag != 0u) {
          while (((Bits.BitPos & 7u) != 0u) && (Bits.Err == VPH_OK)) {
            if (VphReadBits (&Bits, 1) != 1u) {
              Out->CabacAlignOk = 0u;
            }
          }
          if (Bits.Err != VPH_OK) {
            Out->CabacAlignOk = 0u;
          }
        }
      }
      Out->SliceCount++;
    }
  }
  if ((HaveSps == 0u) || (HavePps == 0u) || (Out->SliceCount == 0u)) {
    Out->ErrField = (HaveSps == 0u) ? "no-sps" : ((HavePps == 0u) ? "no-pps" : "no-slice");
    return VPC_SYNTAX_BAD_STREAM;
  }

  VpcSyntaxNote (Out, "sps.profile_idc", (int64_t)Want->ProfileIdc, (int64_t)Out->Sps.ProfileIdc);
  VpcSyntaxNote (Out, "sps.constraint_flags", (int64_t)Want->ConstraintFlags,
                 (int64_t)Out->Sps.ConstraintFlags);
  VpcSyntaxNote (Out, "sps.level_idc", (int64_t)Want->LevelIdc, (int64_t)Out->Sps.LevelIdc);
  VpcSyntaxNote (Out, "sps.width", (int64_t)Want->Width, (int64_t)Out->Sps.Width);
  VpcSyntaxNote (Out, "sps.height", (int64_t)Want->Height, (int64_t)Out->Sps.Height);
  VpcSyntaxNote (Out, "sps.pic_order_cnt_type", (int64_t)Want->PocOrderCntType,
                 (int64_t)Out->Sps.PicOrderCntType);
  VpcSyntaxNote (Out, "sps.max_num_ref_frames", (int64_t)Want->MaxNumRefFrames,
                 (int64_t)Out->Sps.MaxNumRefFrames);
  VpcSyntaxNote (Out, "sps.frame_mbs_only_flag", (int64_t)Want->FrameMbsOnlyFlag,
                 (int64_t)Out->Sps.FrameMbsOnlyFlag);
  VpcSyntaxNote (Out, "sps.direct_8x8_inference_flag", (int64_t)Want->Direct8x8InferenceFlag,
                 (int64_t)Out->Sps.Direct8x8InferenceFlag);

  VpcSyntaxNote (Out, "pps.entropy_coding_mode_flag", (int64_t)Want->EntropyCodingMode,
                 (int64_t)Out->Pps.EntropyCodingModeFlag);
  VpcSyntaxNote (Out, "pps.transform_8x8_mode_flag", (int64_t)Want->Transform8x8,
                 (int64_t)Out->Pps.Transform8x8ModeFlag);
  VpcSyntaxNote (Out, "pps.weighted_pred_flag", (int64_t)Want->WeightedPred,
                 (int64_t)Out->Pps.WeightedPredFlag);
  VpcSyntaxNote (Out, "pps.deblocking_filter_control_present", (int64_t)Want->DeblockingControlPresent,
                 (int64_t)Out->Pps.DeblockingFilterControlPresentFlag);
  VpcSyntaxNote (Out, "pps.num_slice_groups_minus1", 0, (int64_t)Out->Pps.NumSliceGroupsMinus1);

  VpcSyntaxNote (Out, "slice.slice_type", (int64_t)Want->SliceKind,
                 (int64_t)VphSliceTypeKind (Out->Slice.SliceType));
  VpcSyntaxNote (Out, "slice.idr_pic_flag", (int64_t)Want->IsIdr, (int64_t)Out->Slice.IdrPicFlag);
  /* 每帧都是参考帧：frame_num 从 IDR 的 0 起逐帧加一，按 MaxFrameNum 回绕（7.4.3）。POC 类型 0 时
     pic_order_cnt_lsb 取 2 × 帧数、按 MaxPicOrderCntLsb 回绕（逐帧编码每帧加 2，单数留给场）；
     类型 2 的片头没有这个字段，按 0 比。 */
  VpcSyntaxNote (Out, "slice.frame_num", (int64_t)(Want->FramesSinceIdr % VphMaxFrameNum (&Out->Sps)),
                 (int64_t)Out->Slice.FrameNum);
  VpcSyntaxNote (Out, "slice.idr_pic_id", (int64_t)Want->IdrPicId, (int64_t)Out->Slice.IdrPicId);
  VpcSyntaxNote (Out, "slice.pic_order_cnt_lsb",
                 (Out->Sps.PicOrderCntType == 0u)
                   ? (int64_t)((2ull * Want->FramesSinceIdr) %
                               ((uint64_t)1u << (Out->Sps.Log2MaxPicOrderCntLsbMinus4 + 4u)))
                   : 0,
                 (int64_t)Out->Slice.PicOrderCntLsb);
  VpcSyntaxNote (Out, "slice.qp", (int64_t)Want->Qp,
                 (int64_t)(26 + Out->Pps.PicInitQpMinus26 + Out->Slice.SliceQpDelta));
  VpcSyntaxNote (Out, "slice.disable_deblocking_filter_idc", (int64_t)Want->DisableDeblocking,
                 (int64_t)Out->Slice.DisableDeblockingFilterIdc);
  VpcSyntaxNote (Out, "slice.cabac_alignment_one_bit", 1, (int64_t)Out->CabacAlignOk);

  return (Out->DiffCount != 0u) ? VPC_SYNTAX_MISMATCH : VPC_SYNTAX_OK;
}

/* ---- 段表与两个判据 ---------------------------------------------------------------------------------------------- */

/*
 * 段的帧类型。取值的来由：库的 VENC_H264_FRAME_IDR 是 0、VENC_H264_FRAME_P 是 1、VENC_H264_FRAME_I（非 IDR 的
 * 帧内帧）是 2（venc_h264.h；HEVC 一侧同值），本文件不包含库的头（vencprobe_test 不链库），因此在这里另给一份；
 * vencprobe.c 与 vencprobe_h265.h 用编译期断言锁住两边相等。
 */
#define VPC_PLAN_IDR 0u
#define VPC_PLAN_P   1u
#define VPC_PLAN_I   2u

/* 帧内帧（IDR 与非 IDR 的 I）：片类型 I、不读参考。 */
static inline int
VpcPlanIntra (uint32_t FrameType)
{
  return ((FrameType == VPC_PLAN_IDR) || (FrameType == VPC_PLAN_I)) ? 1 : 0;
}

/* 帧类型的打印名，也是 .md5 一行里的写法。 */
static inline const char *
VpcPlanTypeName (uint32_t FrameType)
{
  if (FrameType == VPC_PLAN_IDR) {
    return "IDR";
  }
  return (FrameType == VPC_PLAN_I) ? "I" : "P";
}

/* profile 的取值就是 SPS 的 profile_idc，与库的 VENC_H264_PROFILE_* 相同（同样由 vencprobe.c 锁住）。 */
#define VPC_PROFILE_BASELINE 66u
#define VPC_PROFILE_MAIN     77u
#define VPC_PROFILE_HIGH     100u

/* 每段最多的帧数（固定 QP 的段最多 30 帧，码率组的一段是 270 帧）、段数与名字的长度。 */
#define VPC_SEG_MAX_FRAMES 270u
#define VPC_SEG_MAX        7u
#define VPC_SEG_NAME_MAX   24u

/*
 * 判据的取值。图样 A 的 PSNR 下限按 QP 分三档：30 及以下 33 dB、31～40 为 26 dB、41～51 为 18 dB。图样 B 的
 * 下限按量化噪声算（VpcPsnrFloor）：图样 B 是逐像素独立的噪声，预测去不掉它，失真由量化步长决定，固定的 33 dB
 * 会把正确的码流判错。main_352x288 另要求第 30 帧与第 2 帧的 PSNR-Y 相差不超过 1.5 dB：P 帧逐帧下降说明
 * 重建漂移。
 */
#define VPC_PSNR_FLOOR_QP30 33.0
#define VPC_PSNR_FLOOR_QP40 26.0
#define VPC_PSNR_FLOOR_QP51 18.0
#define VPC_PSNR_DRIFT_MAX  1.5

/*
 * 0x400C 的 QP 和按整数宏块计，换算出的平均 QP 与设定值之间只差这份读数与宏块数的取整。容差只吸收
 * 这部分取整；超过它说明 QP 没有按设定写进片头。
 */
#define VPC_AVG_QP_TOL 0.5

/* 一段的一帧：帧类型、QP 与尺寸（edge 段两种尺寸各 2 帧，所以尺寸按帧给）。 */
typedef struct {
  uint32_t FrameType;
  uint32_t Qp;
  uint32_t Width;
  uint32_t Height;
} VPC_PLAN_FRAME;

/* 一段：名字（TEST 与 -save 的文件名）、profile（H.264 是 SPS 的 profile_idc，HEVC 是 general_profile_idc）、
   源图样、帧数与每帧的配置。H.264 与 HEVC 的段表共用这个结构，两者的段名与文件扩展名都不相同。 */
typedef struct {
  char           Name[VPC_SEG_NAME_MAX];
  uint32_t       Profile;
  uint32_t       Pattern;
  uint32_t       FrameCount;
  VPC_PLAN_FRAME Frame[VPC_SEG_MAX_FRAMES];
} VPC_PLAN_SEGMENT;

/* 一段里有没有非 IDR 的帧内帧：有时探针逐帧打印片头的读数（INFO），供核硬件写的片头。 */
static inline int
VpcPlanHasI (const VPC_PLAN_FRAME *Frame, uint32_t Count)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if (Frame[I].FrameType == VPC_PLAN_I) {
      return 1;
    }
  }
  return 0;
}

/*
 * 一段里从第 First 帧起、尺寸相同的连续帧到哪一帧之前为止（返回值是这一拍之后第一帧的帧号，First 不小于
 * Count 时返回 Count）。换尺寸的帧带自己的 SPS、PPS 与 IDR，解码要换一个解码器实例，所以判定与复核都按这样
 * 切出的一拍各解一次；同一拍里解出的第 K 帧对应段内的第 First + K 帧。
 */
static inline uint32_t
VpcPieceEnd (const VPC_PLAN_FRAME *Frame, uint32_t Count, uint32_t First)
{
  uint32_t End = First + 1u;

  if (First >= Count) {
    return Count;
  }
  while ((End < Count) && (Frame[End].Width == Frame[First].Width) && (Frame[End].Height == Frame[First].Height)) {
    End++;
  }
  return End;
}

/*
 * 图样与 QP 对应的 PSNR 下限（Y、U、V 三个平面同一值）。
 *
 * 图样 B：下限 = 10 × log10(255² / (Δ² × 7/36)) − 0.5，Δ = 2^((QP − 4) / 6) 是量化步长（H.264 与 HEVC 同一式），
 * 结果按 0.01 dB 四舍五入。Δ² × 7/36 是带 1/6 死区的取整的量化噪声方差估值（取整到最近是 Δ²/12），再减 0.5 dB
 * 留余量；QP 26 为 32.67 dB、QP 30 为 28.65 dB。下限只回答"内容对不对"：内容错时 PSNR 在 10～20 dB。推导见
 * docs/video/testing/vencprobe/design.md 的"段表与三个判据"。
 *
 * 其余图样（A，以及只用于码率组、不解码的 C）：按 QP 分三档。
 */
static inline double
VpcPsnrFloor (uint32_t Pattern, uint32_t Qp)
{
  if (Pattern == VPC_PATTERN_B) {
    double Step  = pow (2.0, ((double)Qp - 4.0) / 6.0);
    double Floor = 10.0 * log10 ((255.0 * 255.0) / (Step * Step * 7.0 / 36.0)) - 0.5;

    return floor (Floor * 100.0 + 0.5) / 100.0;
  }
  if (Qp <= 30u) {
    return VPC_PSNR_FLOOR_QP30;
  }
  if (Qp <= 40u) {
    return VPC_PSNR_FLOOR_QP40;
  }
  return VPC_PSNR_FLOOR_QP51;
}

/*
 * 平均 QP：0x400C 的 QP 和除以一帧的块数。块数由编码定：H.264 是宏块数（PicWidthInMbs × PicHeightInMbs，
 * 1920×1080 为 8160），HEVC 是编码尺寸里的 8×8 块数（(CodedWidth / 8) × (CodedHeight / 8)，1920×1080 为
 * 32400，见 VpcH265Geometry）。没有块时返回 0。
 */
static inline double
VpcAverageQp (uint32_t QpSum, uint32_t Blocks)
{
  return (Blocks != 0u) ? ((double)QpSum / (double)Blocks) : 0.0;
}

/* 固定 QP 一帧的平均 QP 判定：与设定的 QP 相差不超过 VPC_AVG_QP_TOL 时返回 1。 */
static inline int
VpcAvgQpOk (double AvgQp, uint32_t Qp)
{
  return (fabs (AvgQp - (double)Qp) <= VPC_AVG_QP_TOL) ? 1 : 0;
}

/* ---- 两遍比对与帧间预测的检查 ------------------------------------------------------------------------------------ */

/* 没有不同之处（两遍逐帧相同、或每个 P 帧都满足帧间检查）时帧号取这个值。 */
#define VPC_DIFF_NONE 0xFFFFFFFFu

/*
 * 两遍码流的第一处不同：Frame 是第一个不同的帧，BytesA、BytesB 是这一帧两遍的字节数，Offset 是这一帧里第一个
 * 不同字节的偏移（从这一帧码流的起点算；一遍是另一遍的前缀时取较短一遍的长度）。
 */
typedef struct {
  uint32_t Frame;
  uint32_t BytesA;
  uint32_t BytesB;
  uint32_t Offset;
} VPC_PASS_DIFF;

/*
 * 找两遍码流的第一处不同。StreamA、StreamB 是整段码流，FrameA、FrameB 是两遍逐帧的字节数（Count 帧，码流按
 * 帧依次相接）。返回 1 = 找到不同（*Out 写这一处）；返回 0 = 逐帧相同（Out->Frame 为 VPC_DIFF_NONE）。
 * 逐帧字节数之和超过码流长度时只比到码流末尾。
 */
static inline int
VpcPassDiff (const uint8_t *StreamA, size_t BytesA, const uint32_t *FrameA, const uint8_t *StreamB, size_t BytesB,
             const uint32_t *FrameB, uint32_t Count, VPC_PASS_DIFF *Out)
{
  size_t   PosA = 0u;
  size_t   PosB = 0u;
  uint32_t I;

  memset (Out, 0, sizeof (*Out));
  Out->Frame = VPC_DIFF_NONE;
  for (I = 0u; I < Count; I++) {
    uint32_t LenA = FrameA[I];
    uint32_t LenB = FrameB[I];
    uint32_t Min  = (LenA < LenB) ? LenA : LenB;
    uint32_t K;

    if ((PosA + Min > BytesA) || (PosB + Min > BytesB)) {
      Min = 0u;
    }
    for (K = 0u; K < Min; K++) {
      if (StreamA[PosA + K] != StreamB[PosB + K]) {
        break;
      }
    }
    if ((K < Min) || (LenA != LenB)) {
      Out->Frame  = I;
      Out->BytesA = LenA;
      Out->BytesB = LenB;
      Out->Offset = K;
      return 1;
    }
    PosA += LenA;
    PosB += LenB;
  }
  return 0;
}

/*
 * 两遍不同时 TEST 行的原因（不含 TEST 前缀）：总字节数（第二遍、第一遍）与第一处不同（帧号、该帧两遍的字节数、
 * 帧内第一个不同字节的偏移）。D 由 VpcPassDiff 给（A 是第一遍、B 是第二遍）；D->Frame 为 VPC_DIFF_NONE 时
 * （逐帧相同而总长不同，只在逐帧字节数与码流不符时发生）只写总字节数。
 */
static inline void
VpcPassDiffText (char *Dst, size_t Cap, size_t SecondBytes, size_t FirstBytes, const VPC_PASS_DIFF *D)
{
  if (D->Frame == VPC_DIFF_NONE) {
    snprintf (Dst, Cap, "the second pass gives %llu byte(s), the first %llu, and they differ (a register of the write "
              "table was not covered by the library, or the engine kept a state)", (unsigned long long)SecondBytes,
              (unsigned long long)FirstBytes);
    return;
  }
  snprintf (Dst, Cap, "the second pass gives %llu byte(s), the first %llu, and they differ first at frame %u (%u "
            "byte(s) in the first pass, %u in the second) at byte %u of that frame (a register of the write table "
            "was not covered by the library, or the engine kept a state)", (unsigned long long)SecondBytes,
            (unsigned long long)FirstBytes, D->Frame, D->BytesA, D->BytesB, D->Offset);
}

/*
 * 帧间预测的检查：每个 P 帧的字节数 × 10 不超过它所属 IDR 的字节数。用于图样 B 的段：图样 B 逐帧水平平移
 * 4 像素，运动补偿之后残差接近 0，P 帧应当远小于 IDR；运动搜索失效时 P 帧接近帧内编码的大小。
 * 返回 1 = 每个 P 帧都满足；否则返回 0，*Frame、*PBytes、*IdrBytes 写第一个不满足的 P 帧与两者的字节数。
 */
#define VPC_INTER_RATIO 10u

static inline int
VpcInterOk (const VPC_PLAN_FRAME *Plan, const uint32_t *FrameBytes, uint32_t Count, uint32_t *Frame, uint32_t *PBytes,
            uint32_t *IdrBytes)
{
  uint32_t Idr = 0u;
  uint32_t I;

  *Frame    = VPC_DIFF_NONE;
  *PBytes   = 0u;
  *IdrBytes = 0u;
  for (I = 0u; I < Count; I++) {
    if (Plan[I].FrameType == VPC_PLAN_IDR) {
      Idr = FrameBytes[I];
      continue;
    }
    if (Plan[I].FrameType != VPC_PLAN_P) {
      continue;
    }
    if ((uint64_t)FrameBytes[I] * VPC_INTER_RATIO > (uint64_t)Idr) {
      *Frame    = I;
      *PBytes   = FrameBytes[I];
      *IdrBytes = Idr;
      return 0;
    }
  }
  return 1;
}

/* 帧间检查失败时 TEST 行的原因：帧号、P 帧与 IDR 的字节数与比例（千分数向下截断，按 x.x% 打印）。 */
static inline void
VpcInterText (char *Dst, size_t Cap, uint32_t Frame, uint32_t PBytes, uint32_t IdrBytes)
{
  uint64_t Pm = (IdrBytes != 0u) ? ((uint64_t)PBytes * 1000u / IdrBytes) : 0u;

  snprintf (Dst, Cap, "frame %u: the P frame has %u byte(s), the IDR %u (%llu.%llu%%; a P frame of this moving "
            "pattern must be at most 1/%u of the IDR, so the motion search found no match)", Frame, PBytes, IdrBytes,
            (unsigned long long)(Pm / 10u), (unsigned long long)(Pm % 10u), VPC_INTER_RATIO);
}

/* 把 Src 复制进 Dst（最多 Cap - 1 字节，带结尾的 0）。名字都是短的常量串。 */
static inline void
VpcPlanName (char *Dst, size_t Cap, const char *Src)
{
  size_t I;

  if ((Dst == NULL) || (Cap == 0u)) {
    return;
  }
  for (I = 0u; (I + 1u < Cap) && (Src[I] != '\0'); I++) {
    Dst[I] = Src[I];
  }
  Dst[I] = '\0';
}

/* 往一段追加一帧。表满时不追加（段表的帧数都在 VPC_SEG_MAX_FRAMES 之内）。 */
static inline void
VpcPlanAdd (VPC_PLAN_SEGMENT *Seg, uint32_t FrameType, uint32_t Qp, uint32_t Width, uint32_t Height)
{
  VPC_PLAN_FRAME *F;

  if (Seg->FrameCount >= VPC_SEG_MAX_FRAMES) {
    return;
  }
  F = &Seg->Frame[Seg->FrameCount];
  F->FrameType = FrameType;
  F->Qp        = Qp;
  F->Width     = Width;
  F->Height    = Height;
  Seg->FrameCount++;
}

/* 同一尺寸、同一 QP 的连续 Count 帧：第 1 帧 IDR，其余 P。 */
static inline void
VpcPlanRun (VPC_PLAN_SEGMENT *Seg, uint32_t Count, uint32_t Qp, uint32_t Width, uint32_t Height)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    VpcPlanAdd (Seg, (I == 0u) ? VPC_PLAN_IDR : VPC_PLAN_P, Qp, Width, Height);
  }
}

/*
 * 段表的六段，填进 Segs（容量 Cap 段），返回段数。Cap 不够时返回 0、不写。六段合起来覆盖三种 profile（两种
 * 熵编码、有无 8x8 变换）、最小与最大尺寸、带裁剪的尺寸与三档 QP：
 *
 *   base_176x144   Baseline（CAVLC）、QP 30、10 帧、图样 A
 *   main_352x288   Main（CABAC）、QP 30、30 帧、图样 B（看 P 帧有没有逐帧下降）
 *   high_1280x720  High（CABAC、8x8 变换）、QP 26、10 帧、图样 B
 *   high_1920x1080 High、QP 26、10 帧、图样 A（裁剪 8 行）
 *   qp_176x144     Main、QP 10、40、51 各 2 帧（帧 1 是 IDR）、图样 A
 *   edge           Main、64×64 与 4096×2304 各 2 帧、图样 A、QP 30（PSNR 下限随之为 33 dB）；每种尺寸的
 *                  第 1 帧是 IDR，换尺寸要有新的 SPS 与 PPS
 *   intra_352x288  Main（CABAC）、QP 30、4 帧、图样 A：IDR、I、I、P。两帧是非 IDR 的帧内帧（nal_unit_type 1、
 *                  片类型 I），最后的 P 帧参考第二个 I 帧
 *
 * 除 intra_352x288 之外，每段第 1 帧是 IDR、其余是 P。edge 段是唯一在段内换尺寸的：换尺寸的帧按 IDR 编，
 * 否则 P 帧会继续用前一种尺寸的 SPS，码流不成立。intra_352x288 一段核硬件对非 IDR 帧内帧写的片头：片头
 * 由硬件按寄存器写，哪一个寄存器决定写不写 idr_pic_id 与 dec_ref_pic_marking 的 IDR 一支，芯片手册与厂商
 * 驱动都没有说明（厂商驱动只把 IDR 编成帧内帧），语法核对按规范逐项读片头，CABAC 另核片头之后的
 * cabac_alignment_one_bit，硬件多写或少写一项时都核得出。
 */
static inline uint32_t
VpcSegmentPlan (VPC_PLAN_SEGMENT *Segs, uint32_t Cap)
{
  VPC_PLAN_SEGMENT *S;
  uint32_t          I;

  if ((Segs == NULL) || (Cap < VPC_SEG_MAX)) {
    return 0u;
  }
  memset (Segs, 0, sizeof (VPC_PLAN_SEGMENT) * VPC_SEG_MAX);

  /* base_176x144 */
  S = &Segs[0];
  VpcPlanName (S->Name, sizeof (S->Name), "base_176x144");
  S->Profile = VPC_PROFILE_BASELINE;
  S->Pattern = VPC_PATTERN_A;
  VpcPlanRun (S, 10u, 30u, 176u, 144u);

  /* main_352x288 */
  S = &Segs[1];
  VpcPlanName (S->Name, sizeof (S->Name), "main_352x288");
  S->Profile = VPC_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_B;
  VpcPlanRun (S, 30u, 30u, 352u, 288u);

  /* high_1280x720 */
  S = &Segs[2];
  VpcPlanName (S->Name, sizeof (S->Name), "high_1280x720");
  S->Profile = VPC_PROFILE_HIGH;
  S->Pattern = VPC_PATTERN_B;
  VpcPlanRun (S, 10u, 26u, 1280u, 720u);

  /* high_1920x1080：高 1080 不是 16 的倍数，SPS 带裁剪 8 行 */
  S = &Segs[3];
  VpcPlanName (S->Name, sizeof (S->Name), "high_1920x1080");
  S->Profile = VPC_PROFILE_HIGH;
  S->Pattern = VPC_PATTERN_A;
  VpcPlanRun (S, 10u, 26u, 1920u, 1080u);

  /* qp_176x144：QP 10、40、51 各 2 帧 */
  S = &Segs[4];
  VpcPlanName (S->Name, sizeof (S->Name), "qp_176x144");
  S->Profile = VPC_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_A;
  for (I = 0u; I < 3u; I++) {
    uint32_t Qp = (I == 0u) ? 10u : ((I == 1u) ? 40u : 51u);

    VpcPlanAdd (S, (S->FrameCount == 0u) ? VPC_PLAN_IDR : VPC_PLAN_P, Qp, 176u, 144u);
    VpcPlanAdd (S, VPC_PLAN_P, Qp, 176u, 144u);
  }

  /* edge：64×64 与 4096×2304 各 2 帧 */
  S = &Segs[5];
  VpcPlanName (S->Name, sizeof (S->Name), "edge");
  S->Profile = VPC_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_A;
  VpcPlanRun (S, 2u, 30u, 64u, 64u);
  VpcPlanRun (S, 2u, 30u, 4096u, 2304u);

  /* intra_352x288：IDR、I、I、P */
  S = &Segs[6];
  VpcPlanName (S->Name, sizeof (S->Name), "intra_352x288");
  S->Profile = VPC_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_A;
  VpcPlanAdd (S, VPC_PLAN_IDR, 30u, 352u, 288u);
  VpcPlanAdd (S, VPC_PLAN_I, 30u, 352u, 288u);
  VpcPlanAdd (S, VPC_PLAN_I, 30u, 352u, 288u);
  VpcPlanAdd (S, VPC_PLAN_P, 30u, 352u, 288u);

  return VPC_SEG_MAX;
}

/* ---- -save 的 .md5 行 -------------------------------------------------------------------------------------------- */

/* .md5 一行里除帧配置（VPC_PLAN_FRAME）之外的读数：本帧码流的字节数、平均 QP、三个 PSNR 与解码结果的 MD5。 */
typedef struct {
  uint32_t Bytes;
  double   AvgQp;
  double   PsnrY;
  double   PsnrU;
  double   PsnrV;
  char     Md5[33];
} VPC_READING;

/*
 * 写 .md5 的一行（含结尾的换行）：
 *   frame <帧号> <宽>x<高> <IDR|P> qp <QP> bytes <字节数> avg_qp <x.xx> psnr_y <x.xx> psnr_u <x.xx> psnr_v <x.xx> md5 <32 位>
 * -h264e -save 写、-verify 用 VpcRecordParse 读，两处是同一个格式。返回写出的字符数；Cap 不够时返回 0。
 */
static inline size_t
VpcRecordFormat (char *Line, size_t Cap, uint32_t Index, const VPC_PLAN_FRAME *F, const VPC_READING *R)
{
  int N = snprintf (Line, Cap, "frame %u %ux%u %s qp %u bytes %u avg_qp %.2f psnr_y %.2f psnr_u %.2f psnr_v %.2f md5 %s\n",
                    Index, F->Width, F->Height, VpcPlanTypeName (F->FrameType), F->Qp, R->Bytes,
                    R->AvgQp, R->PsnrY, R->PsnrU, R->PsnrV, R->Md5);

  return ((N > 0) && ((size_t)N < Cap)) ? (size_t)N : 0u;
}

/*
 * 记录里"没有板上解码结果"的写法：md5 是 32 个 0、三个 PSNR 是 0.00。板上没有解码器（-h265e 从不解码；-h264e
 * 在没有 MF 的 H.264 解码器时）就这样写，-verify 读到它时按 .yuv 源图样算 PSNR、与下限比，不拿记录比。
 */
static inline void
VpcRecordNoDecode (VPC_READING *R)
{
  R->PsnrY = 0.0;
  R->PsnrU = 0.0;
  R->PsnrV = 0.0;
  memset (R->Md5, '0', 32u);
  R->Md5[32] = '\0';
}

/* 记录里有没有板上解码结果：md5 是 32 个 0 时没有（VpcRecordNoDecode 的写法）。返回 1 = 有。 */
static inline int
VpcRecordDecoded (const VPC_READING *R)
{
  uint32_t I;

  for (I = 0u; I < 32u; I++) {
    if (R->Md5[I] != '0') {
      return 1;
    }
  }
  return 0;
}

/*
 * 读 .md5 的一行。返回 1 = 格式成立、帧号等于 Want、MD5 是 32 个字符；否则返回 0，*F 与 *R 清零。
 * 兼容没有板上解码结果的记录：`md5` 之后写空串时按"没有板上解码结果"读回
 * （md5 换成 32 个 0），已存的证据因此仍能复核。
 */
static inline int
VpcRecordParse (const char *Line, uint32_t Want, VPC_PLAN_FRAME *F, VPC_READING *R)
{
  char        Type[8];
  char        Md5[64];
  unsigned    Frame = 0u;
  unsigned    W = 0u;
  unsigned    H = 0u;
  unsigned    Qp = 0u;
  unsigned    Bytes = 0u;
  int         Fields;
  const char *Tail;

  memset (Type, 0, sizeof (Type));
  memset (Md5, 0, sizeof (Md5));
  memset (F, 0, sizeof (*F));
  memset (R, 0, sizeof (*R));
  Fields = sscanf (Line, "frame %u %ux%u %7s qp %u bytes %u avg_qp %lf psnr_y %lf psnr_u %lf psnr_v %lf md5 %63s",
                   &Frame, &W, &H, Type, &Qp, &Bytes, &R->AvgQp, &R->PsnrY, &R->PsnrU, &R->PsnrV, Md5);
  if (Fields == 10) {
    /* `md5` 之后只剩空白 */
    Tail = strstr (Line, " md5");
    if (Tail != NULL) {
      Tail += 4;
      while ((*Tail == ' ') || (*Tail == '\t') || (*Tail == '\r') || (*Tail == '\n')) {
        Tail++;
      }
    }
    if ((Tail == NULL) || (*Tail != '\0')) {
      memset (R, 0, sizeof (*R));
      return 0;
    }
    memset (Md5, '0', 32u);
    Fields = 11;
  }
  if (Fields != 11) {
    memset (R, 0, sizeof (*R));
    return 0;
  }
  if ((Frame != Want) || (strlen (Md5) != 32u) ||
      ((strcmp (Type, "IDR") != 0) && (strcmp (Type, "P") != 0) && (strcmp (Type, "I") != 0))) {
    memset (R, 0, sizeof (*R));
    return 0;
  }
  F->Width     = W;
  F->Height    = H;
  F->FrameType = (strcmp (Type, "IDR") == 0) ? VPC_PLAN_IDR : ((strcmp (Type, "I") == 0) ? VPC_PLAN_I : VPC_PLAN_P);
  F->Qp        = Qp;
  R->Bytes     = Bytes;
  memcpy (R->Md5, Md5, 33u);
  return 1;
}

/* ---- 驱动日志里按片段取行 ---------------------------------------------------------------------------------------- */

/*
 * 在多行日志 Text 里找同时含 Head 与 Tail 片段、并且（Tag 不为 NULL 时）含 Tag 的行，返回该行的行首；没有时返回
 * NULL。Last 为 0 取第一条，非 0 取最后一条。日志是同一个环，别的模块也写 ") failed:" 一类的片段，判定因此按行做。
 * 每行只看前 511 个字符。
 */
static inline const char *
VpcLineFind (const char *Text, const char *Head, const char *Tail, const char *Tag, int Last)
{
  const char *P = Text;
  const char *Hit = NULL;

  while ((P != NULL) && (*P != '\0')) {
    const char *End = strchr (P, '\n');
    size_t      Len = (End != NULL) ? (size_t)(End - P) : strlen (P);
    char        Buf[512];
    size_t      N = (Len < sizeof (Buf) - 1u) ? Len : sizeof (Buf) - 1u;

    memcpy (Buf, P, N);
    Buf[N] = '\0';
    if ((strstr (Buf, Head) != NULL) && (strstr (Buf, Tail) != NULL) && ((Tag == NULL) || (strstr (Buf, Tag) != NULL))) {
      Hit = P;
      if (Last == 0) {
        break;
      }
    }
    if (End == NULL) {
      break;
    }
    P = End + 1;
  }
  return Hit;
}

/* ---- 语法核对的期望值 -------------------------------------------------------------------------------------------- */

/*
 * level 按 H.264 Table A-1 取：能容纳这一帧的最小一档。条件是宏块数不超过 MaxFS、宏块数乘帧率不超过 MaxMBPS，
 * 以及 A.3.1 f)、g)：宽与高的宏块数各自的平方不超过 8 × MaxFS。帧率取 VPC_LEVEL_FPS（编码配置的帧率，
 * vencprobe.c 用编译期断言锁住它与库的取值相同）。1b 档不选：它与 level 1.0 同上限，只是另一种写法。
 * 表照规范 Table A-1 另写一份，不取库的表；超出最高一档时返回 0（任何 level_idc 都不等于它，核对报不符）。
 */
#define VPC_LEVEL_FPS 30u

static inline uint32_t
VpcLevelIdc (uint32_t Width, uint32_t Height)
{
  static const struct {
    uint32_t Idc;
    uint32_t MaxMbps;
    uint32_t MaxFs;
  } Levels[] = {
    { 10u, 1485u, 99u },       { 11u, 3000u, 396u },      { 12u, 6000u, 396u },     { 13u, 11880u, 396u },
    { 20u, 11880u, 396u },     { 21u, 19800u, 792u },     { 22u, 20250u, 1620u },   { 30u, 40500u, 1620u },
    { 31u, 108000u, 3600u },   { 32u, 216000u, 5120u },   { 40u, 245760u, 8192u },  { 41u, 245760u, 8192u },
    { 42u, 522240u, 8704u },   { 50u, 589824u, 22080u },  { 51u, 983040u, 36864u }, { 52u, 2073600u, 36864u },
    { 60u, 4177920u, 139264u }, { 61u, 8355840u, 139264u }, { 62u, 16711680u, 139264u },
  };
  uint64_t MbsW = ((uint64_t)Width + 15u) / 16u;
  uint64_t MbsH = ((uint64_t)Height + 15u) / 16u;
  uint64_t Mbs  = MbsW * MbsH;
  size_t   I;

  for (I = 0u; I < (sizeof (Levels) / sizeof (Levels[0])); I++) {
    uint64_t MaxFs8 = (uint64_t)Levels[I].MaxFs * 8u;

    if ((Mbs <= Levels[I].MaxFs) && (Mbs * VPC_LEVEL_FPS <= Levels[I].MaxMbps) && (MbsW * MbsW <= MaxFs8) &&
        (MbsH * MbsH <= MaxFs8)) {
      return Levels[I].Idc;
    }
  }
  return 0u;
}

/*
 * 第 Index 帧在段里的位置：*SinceIdr 是距本段上一个 IDR 的帧数（IDR 自己为 0），*IdrIndex 是本帧所属的 IDR
 * 是本段的第几个（从 0 起）。序列状态每段从头开始，所以只看本段的帧类型。
 */
static inline void
VpcPlanPosition (const VPC_PLAN_SEGMENT *Seg, uint32_t Index, uint32_t *SinceIdr, uint32_t *IdrIndex)
{
  uint32_t I;
  uint32_t Since = 0u;
  uint32_t Idrs = 0u;

  for (I = 0u; (I <= Index) && (I < Seg->FrameCount); I++) {
    if (Seg->Frame[I].FrameType == VPC_PLAN_IDR) {
      Since = 0u;
      Idrs++;
    } else {
      Since++;
    }
  }
  *SinceIdr = Since;
  *IdrIndex = (Idrs != 0u) ? (Idrs - 1u) : 0u;
}

/*
 * 第 Index 帧的语法期望，按段表与规范推导：
 *   - SPS：profile 取段表；Baseline 另置 constraint_set1_flag（0x40：码流同时满足 Main 的约束，不用 FMO、ASO 与
 *     冗余片）；level 按 VpcLevelIdc；POC 类型 0；只有 P 帧、只参考前一帧，参考帧数 1；逐帧编码
 *     （frame_mbs_only_flag 1）；direct_8x8_inference_flag 1（A.3.3 c) 要求 Main、High 在 level 3 及以上为 1，
 *     逐帧编码在任何 level 都可以为 1）。
 *   - PPS：CABAC 只在 Main 与 High（profile ≥ 77，Baseline 只有 CAVLC）；8x8 变换只在 High；没有加权预测；
 *     去块控制在片头（deblocking_filter_control_present_flag 1）。
 *   - 片头：IDR 与非 IDR 的帧内帧为 I 片、P 帧为 P 片，只有 IDR 的 NAL 类型是 5；frame_num 与 POC 由距上一个
 *     IDR 的帧数折算（见 VpcCheckSyntax；帧内帧也作参考，frame_num 正常加一）；idr_pic_id 从本段第一个 IDR 的
 *     0 起在 0 与 1 之间交替（7.4.3：相邻两个 IDR 的 idr_pic_id 必须不同），非 IDR 帧没有这个字段，按 0 比；
 *     QP 取段表；去块全开（disable_deblocking_filter_idc 0）。
 */
static inline void
VpcSyntaxExpect (const VPC_PLAN_SEGMENT *Seg, uint32_t Index, VPC_SYNTAX_WANT *Want)
{
  const VPC_PLAN_FRAME *F = &Seg->Frame[Index];
  uint32_t              SinceIdr = 0u;
  uint32_t              IdrIndex = 0u;

  VpcPlanPosition (Seg, Index, &SinceIdr, &IdrIndex);
  memset (Want, 0, sizeof (*Want));
  Want->Width                    = F->Width;
  Want->Height                   = F->Height;
  Want->ProfileIdc               = Seg->Profile;
  Want->ConstraintFlags          = (Seg->Profile == VPC_PROFILE_BASELINE) ? 0x40u : 0u;
  Want->LevelIdc                 = VpcLevelIdc (F->Width, F->Height);
  Want->PocOrderCntType          = 0u;
  Want->MaxNumRefFrames          = 1u;
  Want->FrameMbsOnlyFlag         = 1u;
  Want->Direct8x8InferenceFlag   = 1u;
  Want->EntropyCodingMode        = (Seg->Profile >= VPC_PROFILE_MAIN) ? 1u : 0u;
  Want->Transform8x8             = (Seg->Profile == VPC_PROFILE_HIGH) ? 1u : 0u;
  Want->WeightedPred             = 0u;
  Want->DeblockingControlPresent = 1u;
  Want->SliceKind                = (VpcPlanIntra (F->FrameType) != 0) ? 2u : 0u;
  Want->IsIdr                    = (F->FrameType == VPC_PLAN_IDR) ? 1u : 0u;
  Want->FramesSinceIdr           = SinceIdr;
  Want->IdrPicId                 = (F->FrameType == VPC_PLAN_IDR) ? (IdrIndex % 2u) : 0u;
  Want->Qp                       = F->Qp;
  Want->DisableDeblocking        = 0u;
}

/* ---- HEVC：几何、段表、8×8 块数与语法核对 ------------------------------------------------------------------------- */

/*
 * 期望里的"不核"取值。解码探针的 HEVC 向量来自别家编码器（有 B 帧、SPS 里带短期参考集），它证明的是解析
 * 路径本身对，因此三件编码器约定与片 QP 只能核在本程序编出的码流上；向量的期望里这几项写 VPC_H265_NOCARE。
 */
#define VPC_H265_NOCARE 0xFFFFFFFFu

/* 不符的字段不属于某一帧（参数集、NAL 的次序与帧数）。 */
#define VPC_H265_FRAME_NONE 0xFFFFFFFFu

/* general_profile_idc：本库只编 Main（与库的 VENC_H265_PROFILE_MAIN 相同，vencprobe.c 用编译期断言锁住）。 */
#define VPC_H265_PROFILE_MAIN 1u

/* 编码宽高按最小 CU（8×8）向上对齐，CTU 是 64×64：与库的 venc_h265_layout 同一口径（H.265 7.4.3.2.1 要求
   pic_width/height_in_luma_samples 是 MinCbSizeY 的倍数，CTU 数按 CTB 向上取整）。 */
#define VPC_H265_MIN_CB_SIZE   8u
#define VPC_H265_CTB_SIZE      64u

/*
 * 一个尺寸的 HEVC 几何。Width、Height 是裁剪后的亮度尺寸（段表配置的尺寸）；CodedWidth、CodedHeight 是参数集
 * 里的 pic_width_in_luma_samples 与 pic_height_in_luma_samples（按 8 向上对齐）；ConfWinRight、ConfWinBottom 是
 * conf_win_right_offset 与 conf_win_bottom_offset，按 7.4.3.2.1 以色度样点为单位（4:2:0 时 SubWidthC 与
 * SubHeightC 都是 2）；CtuCount 是两个方向的 64×64 CTU 数之积（缓冲布局按 CTU 对齐）；Blocks 是平均 QP 的
 * 除数，即编码尺寸里的 8×8 块数 (CodedWidth / 8) × (CodedHeight / 8)：硬件的 QP 和（0x400C）只累加编码尺寸
 * 里的 8×8 块，不含 CTU 对齐多出的部分（开发板实测：176×144 QP 26 读数 10296 = 26 × 396）。
 *
 * 裁剪窗只向右、向下扩展：多出来的部分按 8 对齐补在右边与下边。宽高为 0 时各字段都是 0。
 */
typedef struct {
  uint32_t Width;
  uint32_t Height;
  uint32_t CodedWidth;
  uint32_t CodedHeight;
  uint32_t ConfWinRight;
  uint32_t ConfWinBottom;
  uint32_t CtuCount;
  uint32_t Blocks;
} VPC_H265_GEOMETRY;

/* Value 向上对齐到 Align 的倍数（Align 是 2 的幂）。 */
static inline uint32_t
VpcAlignUp (uint32_t Value, uint32_t Align)
{
  return ((Value + Align - 1u) / Align) * Align;
}

/* 按配置的宽高填一份几何，八项的含义与来由见 VPC_H265_GEOMETRY 的说明。Out 不能省。 */
static inline void
VpcH265Geometry (uint32_t Width, uint32_t Height, VPC_H265_GEOMETRY *Out)
{
  uint32_t CodedW = VpcAlignUp (Width, VPC_H265_MIN_CB_SIZE);
  uint32_t CodedH = VpcAlignUp (Height, VPC_H265_MIN_CB_SIZE);

  Out->Width         = Width;
  Out->Height        = Height;
  Out->CodedWidth    = CodedW;
  Out->CodedHeight   = CodedH;
  Out->ConfWinRight  = (CodedW - Width) / 2u;
  Out->ConfWinBottom = (CodedH - Height) / 2u;
  Out->CtuCount      = (VpcAlignUp (Width, VPC_H265_CTB_SIZE) / VPC_H265_CTB_SIZE) *
                       (VpcAlignUp (Height, VPC_H265_CTB_SIZE) / VPC_H265_CTB_SIZE);
  Out->Blocks        = (CodedW / VPC_H265_MIN_CB_SIZE) * (CodedH / VPC_H265_MIN_CB_SIZE);
}

/* HEVC 段表的段数。 */
#define VPC_H265_SEG_MAX 6u

/*
 * HEVC 的段表，填进 Segs（容量 Cap 段），返回段数。Cap 不够时返回 0、不写。六段都是 Main（8 位 4:2:0），除
 * hevc_intra_352x288 之外每段第 0 帧 IDR、其余 P，一帧一片：
 *
 *   hevc_176x144   176×144、10 帧、QP 26、图样 A（照 H.264 段表里同尺寸那一段）
 *   hevc_1280x720  1280×720、10 帧、QP 30、图样 B（同上：H.264 段表里同尺寸那一段是图样 B）
 *   hevc_1920x1080 1920×1080、10 帧、QP 30、图样 A
 *   hevc_1918x1078 1918×1078、10 帧、QP 30、图样 A（编码尺寸 1920×1080，SPS 带裁剪窗：右 1、下 1）
 *   hevc_4096x2304 4096×2304、2 帧、QP 30、图样 A（level 6.0）
 *   hevc_intra_352x288 352×288、4 帧、QP 30、图样 A：IDR、I、I、P。两帧非 IDR 的帧内帧按 D3D12 视频编码规范为
 *                  HEVC 的 I 帧给出的取值写 CRA_NUT，片头有 no_output_of_prior_pics_flag、POC 低位与空的短期
 *                  参考集（7.3.6.1），最后的 P 帧参考第二个 CRA。片头由硬件按寄存器写，哪一个寄存器决定写不写
 *                  这三项，芯片手册与厂商驱动都没有说明（厂商驱动只把 IDR 编成帧内帧），语法核对按规范逐项读
 *                  片头并核片头末尾的 byte_alignment()
 *
 * 尺寸取编码一包的判据：最宽 4096（再宽要开 tile，本库不做 tile）、最高 2304；带裁剪的一段与 H.264 的
 * high_1920x1080 同一用途（配置的宽高不是 8 的倍数时由 SPS 的裁剪窗说回可见尺寸）。Profile 填
 * general_profile_idc，只有 VPC_H265_PROFILE_MAIN。
 */
static inline uint32_t
VpcH265SegmentPlan (VPC_PLAN_SEGMENT *Segs, uint32_t Cap)
{
  VPC_PLAN_SEGMENT *S;

  if ((Segs == NULL) || (Cap < VPC_H265_SEG_MAX)) {
    return 0u;
  }
  memset (Segs, 0, sizeof (VPC_PLAN_SEGMENT) * VPC_H265_SEG_MAX);

  /* hevc_176x144 */
  S = &Segs[0];
  VpcPlanName (S->Name, sizeof (S->Name), "hevc_176x144");
  S->Profile = VPC_H265_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_A;
  VpcPlanRun (S, 10u, 26u, 176u, 144u);

  /* hevc_1280x720 */
  S = &Segs[1];
  VpcPlanName (S->Name, sizeof (S->Name), "hevc_1280x720");
  S->Profile = VPC_H265_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_B;
  VpcPlanRun (S, 10u, 30u, 1280u, 720u);

  /* hevc_1920x1080 */
  S = &Segs[2];
  VpcPlanName (S->Name, sizeof (S->Name), "hevc_1920x1080");
  S->Profile = VPC_H265_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_A;
  VpcPlanRun (S, 10u, 30u, 1920u, 1080u);

  /* hevc_1918x1078：宽、高都不是 8 的倍数，编码尺寸是 1920×1080 */
  S = &Segs[3];
  VpcPlanName (S->Name, sizeof (S->Name), "hevc_1918x1078");
  S->Profile = VPC_H265_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_A;
  VpcPlanRun (S, 10u, 30u, 1918u, 1078u);

  /* hevc_4096x2304 */
  S = &Segs[4];
  VpcPlanName (S->Name, sizeof (S->Name), "hevc_4096x2304");
  S->Profile = VPC_H265_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_A;
  VpcPlanRun (S, 2u, 30u, 4096u, 2304u);

  /* hevc_intra_352x288：IDR、I、I、P */
  S = &Segs[5];
  VpcPlanName (S->Name, sizeof (S->Name), "hevc_intra_352x288");
  S->Profile = VPC_H265_PROFILE_MAIN;
  S->Pattern = VPC_PATTERN_A;
  VpcPlanAdd (S, VPC_PLAN_IDR, 30u, 352u, 288u);
  VpcPlanAdd (S, VPC_PLAN_I, 30u, 352u, 288u);
  VpcPlanAdd (S, VPC_PLAN_I, 30u, 352u, 288u);
  VpcPlanAdd (S, VPC_PLAN_P, 30u, 352u, 288u);

  return VPC_H265_SEG_MAX;
}

/*
 * 色度取样相对亮度的比例（H.265 Table 6-1 的 SubWidthC 与 SubHeightC）。裁剪窗的偏移按色度样点数，换回亮度
 * 样点数要乘这两个值。色度格式 0 = 单色（没有色度平面，比例取 1）、1 = 4:2:0、2 = 4:2:2、3 = 4:4:4。
 */
static inline void
VpcH265SubC (uint32_t ChromaFormatIdc, uint32_t *SubWidthC, uint32_t *SubHeightC)
{
  *SubWidthC  = ((ChromaFormatIdc == 1u) || (ChromaFormatIdc == 2u)) ? 2u : 1u;
  *SubHeightC = (ChromaFormatIdc == 1u) ? 2u : 1u;
}

/*
 * HEVC 语法核对的期望值，由调用方填：编码一组从库的参数集输出与段表填，单测从解码探针的向量与库写出的
 * 参数集填。
 * 每一项在码流里对应同名的语法元素；不核的项写 VPC_H265_NOCARE。
 *
 * Width、Height 是裁剪后的亮度尺寸（= CodedWidth − (left + right) × SubWidthC），CodedWidth、CodedHeight 是
 * 参数集的 pic_width/height_in_luma_samples；ConfWinRight、ConfWinBottom 是 conf_win_right/bottom_offset
 * （色度样点单位），本库的 left 与 top 都是 0，不单列。
 *
 * NumShortTermRps、TemporalMvp、DeblockingOverride 是三件编码器约定：SPS 不带短期参考集（片头显式写参考集）、
 * sps_temporal_mvp_enabled_flag 为 0、PPS 的 deblocking_filter_override_enabled_flag 为 0。
 */
typedef struct {
  uint32_t ProfileIdc;
  uint32_t LevelIdc;
  uint32_t ChromaFormatIdc;
  uint32_t BitDepthLumaMinus8;
  uint32_t BitDepthChromaMinus8;
  uint32_t Width;
  uint32_t Height;
  uint32_t CodedWidth;
  uint32_t CodedHeight;
  uint32_t ConfWinRight;
  uint32_t ConfWinBottom;
  uint32_t Log2MaxPocLsbMinus4;
  uint32_t NumShortTermRps;
  uint32_t TemporalMvp;
  uint32_t DeblockingOverride;
} VPC_H265_EXPECT;

/* 按段表的一帧填期望里的几何六项（其余字段由调用方填）。 */
static inline void
VpcH265ExpectGeometry (const VPC_PLAN_FRAME *F, VPC_H265_EXPECT *Want)
{
  VPC_H265_GEOMETRY G;

  VpcH265Geometry (F->Width, F->Height, &G);
  Want->Width         = G.Width;
  Want->Height        = G.Height;
  Want->CodedWidth    = G.CodedWidth;
  Want->CodedHeight   = G.CodedHeight;
  Want->ConfWinRight  = G.ConfWinRight;
  Want->ConfWinBottom = G.ConfWinBottom;
}

/* 一帧的片头期望。SliceType 取 HPHE_SLICE_B、HPHE_SLICE_P 或 HPHE_SLICE_I；PocLsb 是 IDR 的 0 与其后的序列；
   Qp 是 SliceQpY = 26 + PPS 的 init_qp_minus26 + 片头的 slice_qp_delta；NalType 是片 NAL 的 nal_unit_type；
   RpsCount 是片头短期参考集的项数（NumNegativePics + NumPositivePics，IDR 的片头没有参考集，按 0 比）。后三项
   不核时写 VPC_H265_NOCARE。Qp 不写 NOCARE 时另核片头末尾的 byte_alignment()（字段名 slice.byte_alignment）：
   片头按规范逐项读完之后，下一位是 1、其后到字节边界都是 0。 */
typedef struct {
  uint32_t SliceType;
  uint32_t PocLsb;
  uint32_t Qp;
  uint32_t NalType;
  uint32_t RpsCount;
} VPC_H265_FRAME_WANT;

/* 逐帧片头读数记下的帧数：只供打印，前 VPC_H265_HDR_FRAMES 帧。 */
#define VPC_H265_HDR_FRAMES 8u

/* 一帧片头的读数（核对通过与否都记，供 INFO 行）：NAL 类型、no_output_of_prior_pics_flag（不是 IRAP 时没有这一项，
   记 VPC_H265_NOCARE）、片类型、POC 低位（IDR 没有，记 0）、短期参考集的项数与 byte_alignment() 是否成立（片 QP
   不核时不读到片头末尾，记 VPC_H265_NOCARE）。 */
typedef struct {
  uint32_t NalType;
  uint32_t NoOutputOfPriorPics;
  uint32_t SliceType;
  uint32_t PocLsb;
  uint32_t RpsCount;
  uint32_t AlignOk;
} VPC_H265_HDR;

/*
 * 一次核对的结果。第一处不符即返回，因此只留一处：Mismatch 为 1 时 Field、Want、Got 与 Frame 是这一处的。
 * Err 与 ErrField 是解析失败时的 HPHE_ERR 取值与解析器报出的字段名，ErrPlace 指出失败在"nal"、"sps"、
 * "pps" 还是 "slice"；Sps、Pps 与 Slice 是核过的那一份（Slice 是第一片）。
 */
typedef struct {
  int          Err;
  const char  *ErrPlace;
  const char  *ErrField;
  uint32_t     ErrValue;
  uint32_t     NalCount;
  uint32_t     SliceCount;
  uint32_t     PictureCount;
  int          Mismatch;
  const char  *Field;
  int64_t      Want;
  int64_t      Got;
  uint32_t     Frame;
  HPHE_SPS     Sps;
  HPHE_PPS     Pps;
  HPHE_SLICE   Slice;
  uint32_t     HdrCount;                    /* Hdr 里记下的帧数 */
  VPC_H265_HDR Hdr[VPC_H265_HDR_FRAMES];
} VPC_H265_SYNTAX;

/* 一段最多几个 NAL：三个参数集加六十帧各一片，留到 64。超过时按结构不成立处理。 */
#define VPC_H265_MAX_NALS 64u

/*
 * 比较一项：相符返回 0；不符时写好出参（字段名、期望值、读到的值与帧号）并返回 1。期望写 VPC_H265_NOCARE
 * 的一项不核，按相符算。
 */
static inline int
VpcH265Note (VPC_H265_SYNTAX *Out, const char *Field, int64_t Want, int64_t Got, uint32_t Frame)
{
  if ((Want == (int64_t)VPC_H265_NOCARE) || (Want == Got)) {
    return 0;
  }
  Out->Mismatch = 1;
  Out->Field    = Field;
  Out->Want     = Want;
  Out->Got      = Got;
  Out->Frame    = Frame;
  return 1;
}

/*
 * 解析一片的片头。HpheSliceParse 另要两个 DXVA 读数（参考集项数 ucNumDeltaPocsOfRefRpsIdx 与短期参考集位数
 * wNumBitsForShortTermRPSInSlice），它们是解码器按码流计算的读数、不是码流的字段：先按 0 试解，解析器报这两项
 * 之一不符时用第一遍读出的值再解一遍。三种参考集写法各最多多解一遍，四次足够；真的不符时返回解析器的报错。
 */
static inline int
VpcH265ParseSlice (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap, const HPHE_SPS *Sps,
                   const HPHE_PPS *Pps, HPHE_SLICE *Slice, HPHE_ERR *Err)
{
  uint32_t Delta = 0u;
  uint32_t Bits  = 0u;
  unsigned Attempt;
  int      Rc = HPHE_OK;

  for (Attempt = 0u; Attempt < 4u; Attempt++) {
    uint32_t PrevDelta = Delta;
    uint32_t PrevBits  = Bits;

    Rc = HpheSliceParse (Data, Bytes, Rbsp, RbspCap, Sps, Pps, Delta, Bits, Slice, Err);
    if (Rc == HPHE_OK) {
      return HPHE_OK;
    }
    if ((Err == NULL) || (Err->Field == NULL)) {
      return Rc;
    }
    if (strcmp (Err->Field, "ucNumDeltaPocsOfRefRpsIdx") == 0) {
      Delta = Slice->NumDeltaRef;
    } else if (strcmp (Err->Field, "wNumBitsForShortTermRPSInSlice") == 0) {
      Bits = Slice->StRpsBits;
    } else {
      return Rc;
    }
    if ((Delta == PrevDelta) && (Bits == PrevBits)) {
      return Rc;
    }
  }
  return Rc;
}

/*
 * 一片的片 QP 偏移（片头的 slice_qp_delta）。HpheSliceParse 只读到 slice_temporal_mvp_enabled_flag，而
 * slice_qp_delta 在它之后：本函数按 H.265 7.3.7.1 的次序把片头走过一遍。前面各项的取值都已由
 * HpheSliceParse 解出（短期参考集的位数在 StRpsBits、长期参考的项数与下标在 Slice 里），这里按位数走过，
 * 只在两类长度不定的语法元素上重新读（长期参考的 ue(v) 与 num_ref_idx 的覆盖）。
 *
 * 只支持本库编出的码流的片头结构：加权预测（pred_weight_table）出现的码流按 HPHE_ERR_UNSUPPORTED 拒绝并写出
 * 字段名——本库的 PPS 不写加权预测；解码探针的向量一侧片 QP 不核，不走这里。依赖片段沿用同一帧第一个片段的
 * QP，也没有 slice_qp_delta，同样按不支持拒绝并写出。
 *
 * Data 从 NAL 头第一个字节起；调用方只给片头够用的前若干字节即可（Bytes 至少覆盖片头），Rbsp 是调用方的临时
 * 缓冲。片头的扩展（slice_segment_header_extension）在 slice_qp_delta 之后，不影响这一项。
 */
static inline int
VpcH265SliceQp (const uint8_t *Data, size_t Bytes, const HPHE_SPS *Sps, const HPHE_PPS *Pps,
                const HPHE_SLICE *Sl, int32_t *QpDelta, uint32_t *AlignOk, HPHE_ERR *Err)
{
  uint8_t  Rbsp[VPC_MAX_HEADER_BYTES];
  size_t   RbspBytes = 0u;
  HPHE_BITS R;
  uint32_t NalType;
  uint32_t Layer;
  uint32_t Tid;
  uint32_t I;
  uint32_t SaoLuma = 0u;
  uint32_t SaoChroma = 0u;
  uint32_t DeblockOff;
  int      Rc;

  HpheErrClear (Err);
  if (AlignOk != NULL) {
    *AlignOk = 0u;
  }
  if (Bytes < 2u) {
    HpheErrSet (Err, HPHE_ERR_TRUNC, "nal_unit", (uint32_t)Bytes);
    return HPHE_ERR_TRUNC;
  }
  Rc = HpheNalHeader (Data, Bytes, &NalType, &Layer, &Tid, Err);
  if (Rc != HPHE_OK) {
    return Rc;
  }
  Rc = HpheUnescape (Data + 2u, Bytes - 2u, Rbsp, sizeof (Rbsp), &RbspBytes, Err);
  if (Rc != HPHE_OK) {
    return Rc;
  }
  HpheBitsInit (&R, Rbsp, RbspBytes);

  HpheSkipBits (&R, "first_slice_segment_in_pic_flag", 1u);
  if (Sl->IrapPicFlag != 0u) {
    HpheSkipBits (&R, "no_output_of_prior_pics_flag", 1u);
  }
  (void)HpheReadUe (&R, "slice_pic_parameter_set_id");
  if (Sl->FirstSliceSegmentInPicFlag == 0u) {
    if (Pps->DependentSliceSegmentsEnabled != 0u) {
      HpheSkipBits (&R, "dependent_slice_segment_flag", 1u);
    }
    HpheSkipBits (&R, "slice_segment_address", HpheSliceAddressBits (Sps));
  }
  if (Sl->DependentSliceSegment != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "dependent_slice_segment", Sl->SliceSegmentAddress);
    return HPHE_ERR_UNSUPPORTED;
  }
  HpheSkipBits (&R, "slice_reserved_flag", Pps->NumExtraSliceHeaderBits);
  (void)HpheReadUe (&R, "slice_type");
  if (Pps->OutputFlagPresent != 0u) {
    HpheSkipBits (&R, "pic_output_flag", 1u);
  }
  if (Sps->SeparateColourPlaneFlag != 0u) {
    HpheSkipBits (&R, "colour_plane_id", 2u);
  }
  if (Sl->IdrPicFlag == 0u) {
    uint32_t NumLongTerm = 0u;

    HpheSkipBits (&R, "slice_pic_order_cnt_lsb", Sps->Log2MaxPocLsbMinus4 + 4u);
    HpheSkipBits (&R, "short_term_ref_pic_set_sps_flag", 1u);
    HpheSkipBits (&R, "short_term_ref_pic_set", Sl->StRpsBits);
    if (Sps->LongTermPicsPresent != 0u) {
      if (Sps->NumLongTermSps > 0u) {
        NumLongTerm = HpheReadUe (&R, "num_long_term_sps");
      }
      NumLongTerm += HpheReadUe (&R, "num_long_term_pics");
      if (NumLongTerm > HPHE_MAX_LT_PICS) {
        HpheBitsErr (&R, HPHE_ERR_RANGE, "num_long_term_sps + num_long_term_pics", NumLongTerm);
      }
      for (I = 0u; (I < NumLongTerm) && (I < HPHE_MAX_LT_PICS) && (R.Err == HPHE_OK); I++) {
        if (I < Sl->NumLongTermSps) {
          if (Sps->NumLongTermSps > 1u) {
            HpheSkipBits (&R, "lt_idx_sps", HpheCeilLog2 (Sps->NumLongTermSps));
          }
        } else {
          HpheSkipBits (&R, "poc_lsb_lt", Sps->Log2MaxPocLsbMinus4 + 4u);
          HpheSkipBits (&R, "used_by_curr_pic_lt_flag", 1u);
        }
        if (HpheReadBits (&R, "delta_poc_msb_present_flag", 1u) != 0u) {
          (void)HpheReadUe (&R, "delta_poc_msb_cycle_lt");
        }
      }
    }
    if (Sps->TemporalMvpEnabled != 0u) {
      HpheSkipBits (&R, "slice_temporal_mvp_enabled_flag", 1u);
    }
  }

  /* SAO 的两个标志排在 P、B 片那一组之前（7.3.7.1：先 slice_sao_*，再 num_ref_idx_active_override_flag）。 */
  if (Sps->SaoEnabled != 0u) {
    SaoLuma = HpheReadBits (&R, "slice_sao_luma_flag", 1u);
    if (Sps->ChromaFormatIdc != 0u) {
      SaoChroma = HpheReadBits (&R, "slice_sao_chroma_flag", 1u);
    }
  }

  if ((Sl->SliceType == HPHE_SLICE_P) || (Sl->SliceType == HPHE_SLICE_B)) {
    uint32_t NbL0 = Pps->NumRefIdxL0DefaultActiveMinus1 + 1u;
    uint32_t NbL1 = Pps->NumRefIdxL1DefaultActiveMinus1 + 1u;
    uint32_t Collocated = 0u;
    uint32_t Total = 0u;

    if (HpheReadBits (&R, "num_ref_idx_active_override_flag", 1u) != 0u) {
      NbL0 = HpheReadUe (&R, "num_ref_idx_l0_active_minus1") + 1u;
      if (Sl->SliceType == HPHE_SLICE_B) {
        NbL1 = HpheReadUe (&R, "num_ref_idx_l1_active_minus1") + 1u;
      }
    }
    /* NumPicTotalCurr（7.4.7.2）：参考集里 used 的项数加长期参考里 used 的项数，最多 16 个参考。 */
    for (I = 0u; I < Sl->ShortTermRps.NumNegative; I++) {
      Total += Sl->ShortTermRps.UsedS0[I];
    }
    for (I = 0u; I < Sl->ShortTermRps.NumPositive; I++) {
      Total += Sl->ShortTermRps.UsedS1[I];
    }
    for (I = 0u; (I < (Sl->NumLongTermSps + Sl->NumLongTermPics)) && (I < HPHE_MAX_LT_PICS); I++) {
      Total += Sl->UsedByCurrPicLt[I];
    }
    if ((NbL0 > 16u) || (NbL1 > 16u)) {
      HpheBitsErr (&R, HPHE_ERR_RANGE, "num_ref_idx_active_override_flag", (NbL0 > NbL1) ? NbL0 : NbL1);
    }
    if ((Pps->ListsModificationPresent != 0u) && (Total > 1u)) {
      if (HpheReadBits (&R, "ref_pic_list_modification_flag_l0", 1u) != 0u) {
        for (I = 0u; (I < NbL0) && (R.Err == HPHE_OK); I++) {
          HpheSkipBits (&R, "list_entry_l0", HpheCeilLog2 (Total));
        }
      }
      if (Sl->SliceType == HPHE_SLICE_B) {
        if (HpheReadBits (&R, "ref_pic_list_modification_flag_l1", 1u) != 0u) {
          for (I = 0u; (I < NbL1) && (R.Err == HPHE_OK); I++) {
            HpheSkipBits (&R, "list_entry_l1", HpheCeilLog2 (Total));
          }
        }
      }
    }
    if (Sl->SliceType == HPHE_SLICE_B) {
      HpheSkipBits (&R, "mvd_l1_zero_flag", 1u);
    }
    if (Pps->CabacInitPresent != 0u) {
      HpheSkipBits (&R, "cabac_init_flag", 1u);
    }
    if (Sl->TemporalMvpEnabledFlag != 0u) {
      if (Sl->SliceType == HPHE_SLICE_B) {
        Collocated = (HpheReadBits (&R, "collocated_from_l0_flag", 1u) != 0u) ? 0u : 1u;
      }
      if (((Collocated == 0u) ? NbL0 : NbL1) > 1u) {
        (void)HpheReadUe (&R, "collocated_ref_idx");
      }
    }
    if (((Pps->WeightedPred != 0u) && (Sl->SliceType == HPHE_SLICE_P)) ||
        ((Pps->WeightedBipred != 0u) && (Sl->SliceType == HPHE_SLICE_B))) {
      HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "pred_weight_table", Pps->WeightedPred);
      return HPHE_ERR_UNSUPPORTED;
    }
    (void)HpheReadUe (&R, "five_minus_max_num_merge_cand");
  }

  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  *QpDelta = HpheReadSe (&R, "slice_qp_delta");
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if (AlignOk == NULL) {
    return HPHE_OK;
  }

  /* 片头的其余部分（7.3.6.1，slice_qp_delta 之后）到 byte_alignment()。PPS 的范围扩展会在这里多出
     cu_chroma_qp_offset_enabled_flag，本库的 PPS 不写扩展，遇到时按不支持拒绝。 */
  if (Pps->RangeExtensionFlag != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "pps_range_extension_flag", Pps->RangeExtensionFlag);
    return HPHE_ERR_UNSUPPORTED;
  }
  if (Pps->SliceChromaQpOffsetsPresent != 0u) {
    (void)HpheReadSe (&R, "slice_cb_qp_offset");
    (void)HpheReadSe (&R, "slice_cr_qp_offset");
  }
  DeblockOff = Pps->DeblockingFilterDisabled;
  if (Pps->DeblockingFilterOverrideEnabled != 0u) {
    if (HpheReadBits (&R, "deblocking_filter_override_flag", 1u) != 0u) {
      DeblockOff = HpheReadBits (&R, "slice_deblocking_filter_disabled_flag", 1u);
      if (DeblockOff == 0u) {
        (void)HpheReadSe (&R, "slice_beta_offset_div2");
        (void)HpheReadSe (&R, "slice_tc_offset_div2");
      }
    }
  }
  if ((Pps->LoopFilterAcrossSlicesEnabled != 0u) && ((SaoLuma != 0u) || (SaoChroma != 0u) || (DeblockOff == 0u))) {
    HpheSkipBits (&R, "slice_loop_filter_across_slices_enabled_flag", 1u);
  }
  if ((Pps->TilesEnabled != 0u) || (Pps->EntropyCodingSyncEnabled != 0u)) {
    uint32_t Count = HpheReadUe (&R, "num_entry_point_offsets");

    if ((R.Err == HPHE_OK) && (Count != 0u)) {
      uint32_t Bits = HpheReadUe (&R, "offset_len_minus1") + 1u;

      for (I = 0u; (I < Count) && (R.Err == HPHE_OK); I++) {
        HpheSkipBits (&R, "entry_point_offset_minus1", Bits);
      }
    }
  }
  if (Pps->SliceSegmentHeaderExtensionPresent != 0u) {
    uint32_t Len = HpheReadUe (&R, "slice_segment_header_extension_length");

    for (I = 0u; (I < Len) && (R.Err == HPHE_OK); I++) {
      HpheSkipBits (&R, "slice_segment_header_extension_data_byte", 8u);
    }
  }
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  /* byte_alignment()：alignment_bit_equal_to_one，其后到字节边界都是 alignment_bit_equal_to_zero。 */
  *AlignOk = (HpheReadBits (&R, "alignment_bit_equal_to_one", 1u) == 1u) ? 1u : 0u;
  while (((R.BitPos & 7u) != 0u) && (R.Err == HPHE_OK)) {
    if (HpheReadBits (&R, "alignment_bit_equal_to_zero", 1u) != 0u) {
      *AlignOk = 0u;
    }
  }
  if (R.Err != HPHE_OK) {
    *AlignOk = 0u;
  }
  return HPHE_OK;
}

/*
 * 核对一段 Annex B 的 HEVC 码流，返回 VPC_SYNTAX_OK、VPC_SYNTAX_MISMATCH 或 VPC_SYNTAX_BAD_STREAM（三个取值
 * 与 H.264 的核对共用）。判定次序：拆 NAL → 第一个 NAL 是 VPS、其后是 SPS 与 PPS → SPS 的各项 → PPS 的各项 →
 * 逐帧的片头 → 帧数。第一处不符就返回，出参写字段名、期望值、读到的值与帧号。
 *
 * 参数集用 vdecprobe_hevc.h 的 HpheParseSpsNal 与 HpheParsePpsNal 解析，片头用 HpheSliceParse（它自己的
 * 参数集查找跳过 VPS，所以 VPS 的存在与次序由本函数按 NAL 头核）。片头只取前 VPC_MAX_HEADER_BYTES 字节，片头
 * 在 NAL 的开头，够用；参数集整段解析。每帧一片：一帧的额外片段只解析、不核对期望。
 *
 * FrameCount 是期望的帧数（按解码次序），Frames 是每一帧的片头期望；FrameCount 为 0 时只核参数集，此时
 * Frames 可以给 NULL（库写出的参数集单独核时这样用）。码流里出现片而 FrameCount 为 0 时判帧数不符。
 */
static inline int
VpcCheckH265Syntax (const uint8_t *Stream, size_t Bytes, const VPC_H265_EXPECT *Want,
                    const VPC_H265_FRAME_WANT *Frames, uint32_t FrameCount, VPC_H265_SYNTAX *Out)
{
  static const char *const NalFields[3] = { "nal[0].nal_unit_type", "nal[1].nal_unit_type",
                                            "nal[2].nal_unit_type" };
  HPHE_NAL  Nals[VPC_H265_MAX_NALS];
  HPHE_ERR  Err;
  uint8_t   Rbsp[VPC_MAX_HEADER_BYTES];
  uint32_t  Count = 0u;
  uint32_t  I;
  uint32_t  Picture = 0u;
  uint32_t  SubWidthC = 2u;
  uint32_t  SubHeightC = 2u;
  size_t    NalBytes;
  int       Rc;

  memset (Out, 0, sizeof (*Out));
  Out->Frame = VPC_H265_FRAME_NONE;
  HpheErrClear (&Err);
  if ((Frames == NULL) && (FrameCount != 0u)) {
    Out->Err      = HPHE_ERR_SYNTAX;
    Out->ErrPlace = "frames";
    return VPC_SYNTAX_BAD_STREAM;
  }
  Rc = HpheSplitAnnexB (Stream, Bytes, Nals, VPC_H265_MAX_NALS, &Count, &Err);
  if (Rc != HPHE_OK) {
    Out->Err      = Err.Code;
    Out->ErrPlace = "nal";
    Out->ErrField = Err.Field;
    Out->ErrValue = Err.Value;
    return VPC_SYNTAX_BAD_STREAM;
  }
  Out->NalCount = Count;

  /* IDR 访问单元以 VPS、SPS、PPS 开头（7.4.2.4.4）。 */
  for (I = 0u; I < 3u; I++) {
    int64_t GotType = (I < Count) ? (int64_t)Nals[I].Type : 0;

    if (VpcH265Note (Out, NalFields[I], (int64_t)(HPHE_NAL_VPS + I), GotType, VPC_H265_FRAME_NONE) != 0) {
      return VPC_SYNTAX_MISMATCH;
    }
  }

  NalBytes = Nals[1].End - Nals[1].Header;
  if (NalBytes > sizeof (Rbsp)) {
    Out->Err      = HPHE_ERR_SMALL;
    Out->ErrPlace = "sps";
    Out->ErrValue = (uint32_t)NalBytes;
    return VPC_SYNTAX_BAD_STREAM;
  }
  Rc = HpheParseSpsNal (Stream + Nals[1].Header, NalBytes, Rbsp, sizeof (Rbsp), &Out->Sps, &Err);
  if (Rc != HPHE_OK) {
    Out->Err      = Err.Code;
    Out->ErrPlace = "sps";
    Out->ErrField = Err.Field;
    Out->ErrValue = Err.Value;
    return VPC_SYNTAX_BAD_STREAM;
  }
  NalBytes = Nals[2].End - Nals[2].Header;
  if (NalBytes > sizeof (Rbsp)) {
    Out->Err      = HPHE_ERR_SMALL;
    Out->ErrPlace = "pps";
    Out->ErrValue = (uint32_t)NalBytes;
    return VPC_SYNTAX_BAD_STREAM;
  }
  Rc = HpheParsePpsNal (Stream + Nals[2].Header, NalBytes, Rbsp, sizeof (Rbsp), &Out->Pps, &Err);
  if (Rc != HPHE_OK) {
    Out->Err      = Err.Code;
    Out->ErrPlace = "pps";
    Out->ErrField = Err.Field;
    Out->ErrValue = Err.Value;
    return VPC_SYNTAX_BAD_STREAM;
  }

  /* SPS。裁剪后的宽高由编码宽高减两个方向的裁剪算回（7.4.3.2.1）。 */
  VpcH265SubC (Out->Sps.ChromaFormatIdc, &SubWidthC, &SubHeightC);
  if (VpcH265Note (Out, "sps.general_profile_idc", (int64_t)Want->ProfileIdc, (int64_t)Out->Sps.ProfileIdc,
                   VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.general_level_idc", (int64_t)Want->LevelIdc, (int64_t)Out->Sps.LevelIdc,
                   VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.chroma_format_idc", (int64_t)Want->ChromaFormatIdc,
                   (int64_t)Out->Sps.ChromaFormatIdc, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.bit_depth_luma_minus8", (int64_t)Want->BitDepthLumaMinus8,
                   (int64_t)Out->Sps.BitDepthLumaMinus8, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.bit_depth_chroma_minus8", (int64_t)Want->BitDepthChromaMinus8,
                   (int64_t)Out->Sps.BitDepthChromaMinus8, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.pic_width_in_luma_samples", (int64_t)Want->CodedWidth, (int64_t)Out->Sps.Width,
                   VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.pic_height_in_luma_samples", (int64_t)Want->CodedHeight, (int64_t)Out->Sps.Height,
                   VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.conf_win_right_offset", (int64_t)Want->ConfWinRight,
                   (int64_t)Out->Sps.ConfWinRightOffset, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.conf_win_bottom_offset", (int64_t)Want->ConfWinBottom,
                   (int64_t)Out->Sps.ConfWinBottomOffset, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.width",
                   (int64_t)Want->Width,
                   (int64_t)(Out->Sps.Width -
                             ((Out->Sps.ConfWinLeftOffset + Out->Sps.ConfWinRightOffset) * SubWidthC)),
                   VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.height",
                   (int64_t)Want->Height,
                   (int64_t)(Out->Sps.Height -
                             ((Out->Sps.ConfWinTopOffset + Out->Sps.ConfWinBottomOffset) * SubHeightC)),
                   VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.log2_max_pic_order_cnt_lsb_minus4", (int64_t)Want->Log2MaxPocLsbMinus4,
                   (int64_t)Out->Sps.Log2MaxPocLsbMinus4, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.num_short_term_ref_pic_sets", (int64_t)Want->NumShortTermRps,
                   (int64_t)Out->Sps.NumShortTermRps, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  if (VpcH265Note (Out, "sps.sps_temporal_mvp_enabled_flag", (int64_t)Want->TemporalMvp,
                   (int64_t)Out->Sps.TemporalMvpEnabled, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }

  /* PPS：三件约定里的去块覆盖位。 */
  if (VpcH265Note (Out, "pps.deblocking_filter_override_enabled_flag", (int64_t)Want->DeblockingOverride,
                   (int64_t)Out->Pps.DeblockingFilterOverrideEnabled, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }

  /* 逐帧的片头。片 NAL 是 0～9 与 16～21（7.4.2.2 表 7-1 的 VCL 类型），其余类型的 NAL 跳过。 */
  for (I = 3u; I < Count; I++) {
    const HPHE_NAL *Nal = &Nals[I];
    HPHE_SLICE      Slice;
    size_t          Take;
    uint32_t        Frame;

    if ((Nal->Type > 9u) && ((Nal->Type < 16u) || (Nal->Type > 21u))) {
      continue;
    }
    NalBytes = Nal->End - Nal->Header;
    Take = (NalBytes < (size_t)VPC_MAX_HEADER_BYTES) ? NalBytes : (size_t)VPC_MAX_HEADER_BYTES;
    Rc = VpcH265ParseSlice (Stream + Nal->Header, Take, Rbsp, sizeof (Rbsp), &Out->Sps, &Out->Pps, &Slice, &Err);
    if (Rc != HPHE_OK) {
      Out->Err      = Err.Code;
      Out->ErrPlace = "slice";
      Out->ErrField = Err.Field;
      Out->ErrValue = Err.Value;
      return VPC_SYNTAX_BAD_STREAM;
    }
    Out->SliceCount++;
    if (Out->SliceCount == 1u) {
      Out->Slice = Slice;
    }
    if (Slice.FirstSliceSegmentInPicFlag == 0u) {
      /* 同一帧的后续片段：片类型、POC 与 QP 与第一片相同，只解析不核对。 */
      continue;
    }
    Frame = Picture;
    Picture++;
    if (Frame >= FrameCount) {
      if (VpcH265Note (Out, "picture_count", (int64_t)FrameCount, (int64_t)(Frame + 1u),
                       VPC_H265_FRAME_NONE) != 0) {
        return VPC_SYNTAX_MISMATCH;
      }
      continue;
    }
    if (Frame < VPC_H265_HDR_FRAMES) {
      VPC_H265_HDR *H = &Out->Hdr[Frame];

      H->NalType             = Slice.NalType;
      H->NoOutputOfPriorPics = (Slice.IrapPicFlag != 0u) ? Slice.NoOutputOfPriorPicsFlag : VPC_H265_NOCARE;
      H->SliceType           = Slice.SliceType;
      H->PocLsb              = Slice.SlicePicOrderCntLsb;
      H->RpsCount            = Slice.ShortTermRps.NumNegative + Slice.ShortTermRps.NumPositive;
      H->AlignOk             = VPC_H265_NOCARE;
      Out->HdrCount          = Frame + 1u;
    }
    if (VpcH265Note (Out, "slice.slice_type", (int64_t)Frames[Frame].SliceType, (int64_t)Slice.SliceType, Frame) !=
        0) {
      return VPC_SYNTAX_MISMATCH;
    }
    if (VpcH265Note (Out, "slice.slice_pic_order_cnt_lsb", (int64_t)Frames[Frame].PocLsb,
                     (int64_t)Slice.SlicePicOrderCntLsb, Frame) != 0) {
      return VPC_SYNTAX_MISMATCH;
    }
    if (VpcH265Note (Out, "slice.nal_unit_type", (int64_t)Frames[Frame].NalType, (int64_t)Slice.NalType, Frame) !=
        0) {
      return VPC_SYNTAX_MISMATCH;
    }
    if (VpcH265Note (Out, "slice.short_term_ref_pic_set.num_pics", (int64_t)Frames[Frame].RpsCount,
                     (int64_t)(Slice.ShortTermRps.NumNegative + Slice.ShortTermRps.NumPositive), Frame) != 0) {
      return VPC_SYNTAX_MISMATCH;
    }
    if (Frames[Frame].Qp != VPC_H265_NOCARE) {
      int32_t  Delta = 0;
      uint32_t AlignOk = 0u;

      Rc = VpcH265SliceQp (Stream + Nal->Header, Take, &Out->Sps, &Out->Pps, &Slice, &Delta, &AlignOk, &Err);
      if (Rc != HPHE_OK) {
        Out->Err      = Err.Code;
        Out->ErrPlace = "slice";
        Out->ErrField = Err.Field;
        Out->ErrValue = Err.Value;
        return VPC_SYNTAX_BAD_STREAM;
      }
      if (VpcH265Note (Out, "slice.slice_qp", (int64_t)Frames[Frame].Qp,
                       (int64_t)(26 + Out->Pps.InitQpMinus26 + Delta), Frame) != 0) {
        return VPC_SYNTAX_MISMATCH;
      }
      if (Frame < VPC_H265_HDR_FRAMES) {
        Out->Hdr[Frame].AlignOk = AlignOk;
      }
      if (VpcH265Note (Out, "slice.byte_alignment", 1, (int64_t)AlignOk, Frame) != 0) {
        return VPC_SYNTAX_MISMATCH;
      }
    }
  }

  if (VpcH265Note (Out, "picture_count", (int64_t)FrameCount, (int64_t)Picture, VPC_H265_FRAME_NONE) != 0) {
    return VPC_SYNTAX_MISMATCH;
  }
  Out->PictureCount = Picture;
  return VPC_SYNTAX_OK;
}

/* ---- 码率组：五种配置、累计统计与四个判据 ------------------------------------------------------------------------ */

/*
 * 五种码率配置（名字本文件定）。序列都是 1920×1080、30 帧/秒、
 * GOP 60、270 帧（3 个码率窗口）；CBR 三种给目标码率，峰值受限 VBR 给平均与峰值，低延迟 VBR 给峰值与缓冲
 * 毫秒（没有平均目标，表里的 TargetBps 因此是 0）。
 *
 * 其余配置字段取编码库序列用例的缺省配置（venc_rc_test.c 的 cfg_default，本文件不包含库的头，因此把
 * 取值写成下面的常量）：起始 QP 自动、I 帧与 P 帧的宏块 QP 上下限都 10～51、I 帧比 P 帧低 2、GOP 60、
 * 帧率 30/1、1920×1080、缓冲 0（低延迟一档 100）。模式编号与库的 VENC_RC_MODE_* 相同，由 vencprobe.c 用
 * 编译期断言锁住。
 *
 * 判定全部用整数式：CBR 只判最后一个码率窗口，|窗口实际 − 窗口目标| × 10 ≤ 窗口目标；峰值 VBR 判整段，
 * 实际 ≤ 峰值 × 帧数 / 帧率（270 帧、30 帧/秒时是峰值的 9 倍）；平均 QP 是 QpMin × 块数 ≤ QpSum ≤ QpMax × 块数；
 * 低延迟的单帧上限是 峰值 × 缓冲毫秒 / 1000（2 Mbit/s、100 ms 时 200000）。浮点只用于打印。
 *
 * CBR 只判最后一个窗口的理由：码率模型按 3 秒的窗口定义码率（码率窗口的格数是 FpsNum × 3 / FpsDen），
 * 不重编码时第 0 帧的目标与实际相差很大，每帧的 QP 修正量又有上限，冷启动的偏差约一个窗口才消掉；前两个
 * 窗口是收敛过程。整段的累计误差仍写在累计行里，只打印、不判。
 */
#define VPC_RC_CFG_MAX      5u
#define VPC_RC_NAME_MAX     12u

/* 一段的帧率、帧数与尺寸：五种配置共用。码率窗口的帧数按码率模型的定义由帧率算（3 秒），一段编 3 个窗口。 */
#define VPC_RC_FPS_NUM      30u
#define VPC_RC_FPS_DEN      1u
#define VPC_RC_WINDOW_SEC   3u
#define VPC_RC_WINDOW_FRAMES (VPC_RC_WINDOW_SEC * VPC_RC_FPS_NUM / VPC_RC_FPS_DEN)
#define VPC_RC_WINDOWS      3u
#define VPC_RC_FRAMES       (VPC_RC_WINDOWS * VPC_RC_WINDOW_FRAMES)
#define VPC_RC_WIDTH        1920u
#define VPC_RC_HEIGHT       1080u
#define VPC_RC_GOP_LEN      60u

/* 缺省配置的 QP 三项：I 帧与 P 帧的上下限 10～51，I 帧比 P 帧低 2。 */
#define VPC_RC_QP_MIN       10u
#define VPC_RC_QP_MAX       51u
#define VPC_RC_QP_DELTA_IP  2u

/* 模式编号（与库的 VENC_RC_MODE_* 逐个相同）。 */
#define VPC_RC_MODE_CBR           0u
#define VPC_RC_MODE_PEAK_VBR      1u
#define VPC_RC_MODE_LOW_DELAY_VBR 4u

/* 判据的两个常数：CBR 的容差是目标的十分之一；低延迟超限那一帧的目标位数取上限的 15/16（187500）。 */
#define VPC_RC_CBR_TOL_DIV  10u
#define VPC_RC_LD_CUT_DIV   16u

/* 没有某一帧（累计行的判据不指向某帧）时的帧号。 */
#define VPC_RC_FRAME_NONE   0xFFFFFFFFu

_Static_assert (VPC_RC_FRAMES <= VPC_SEG_MAX_FRAMES, "the rate-control segment fits the plan's frame array");

/* 一份配置：名字（-rc 的取值与 TEST 行的后一段）、模式、目标码率与峰值码率（bit/s）、低延迟的缓冲毫秒。 */
typedef struct {
  char     Name[VPC_RC_NAME_MAX];
  uint32_t Mode;
  uint32_t TargetBps;
  uint32_t PeakBps;
  uint32_t BufferMs;
} VPC_RC_CONFIG;

/* 五种配置，按 -rc 列表与 TEST 行的次序填进 Cfgs（容量 Cap 个），返回种数。Cap 不够时返回 0、不写。 */
static inline uint32_t
VpcRcConfigs (VPC_RC_CONFIG *Cfgs, uint32_t Cap)
{
  static const struct {
    const char *Name;
    uint32_t    Mode;
    uint32_t    TargetBps;
    uint32_t    PeakBps;
    uint32_t    BufferMs;
  } Table[VPC_RC_CFG_MAX] = {
    { "cbr1",   VPC_RC_MODE_CBR,           1000000u, 0u,       0u   },
    { "cbr2",   VPC_RC_MODE_CBR,           2000000u, 0u,       0u   },
    { "cbr4",   VPC_RC_MODE_CBR,           4000000u, 0u,       0u   },
    { "vbr2p3", VPC_RC_MODE_PEAK_VBR,      2000000u, 3000000u, 0u   },
    { "ldvbr2", VPC_RC_MODE_LOW_DELAY_VBR, 0u,       2000000u, 100u },
  };
  uint32_t I;

  if ((Cfgs == NULL) || (Cap < VPC_RC_CFG_MAX)) {
    return 0u;
  }
  memset (Cfgs, 0, sizeof (VPC_RC_CONFIG) * VPC_RC_CFG_MAX);
  for (I = 0u; I < VPC_RC_CFG_MAX; I++) {
    VpcPlanName (Cfgs[I].Name, sizeof (Cfgs[I].Name), Table[I].Name);
    Cfgs[I].Mode      = Table[I].Mode;
    Cfgs[I].TargetBps = Table[I].TargetBps;
    Cfgs[I].PeakBps   = Table[I].PeakBps;
    Cfgs[I].BufferMs  = Table[I].BufferMs;
  }
  return VPC_RC_CFG_MAX;
}

/*
 * 解析 -rc 的取值：逗号分隔的配置名，或单独一个 all（也接受列表里的 all）。*Mask 是选中的位（第 I 位对应
 * VpcRcConfigs 的第 I 个），*Bad 写第一个不认识的那一项（空的一项写空串）。返回 1 = 至少选中一种。
 */
static inline int
VpcRcParse (const char *Text, uint32_t *Mask, char *Bad, size_t BadCap)
{
  VPC_RC_CONFIG Cfgs[VPC_RC_CFG_MAX];
  uint32_t      Count;
  uint32_t      Bits = 0u;
  size_t        Pos = 0u;

  if ((Bad != NULL) && (BadCap != 0u)) {
    Bad[0] = '\0';
  }
  if (Mask == NULL) {
    return 0;
  }
  *Mask = 0u;
  if ((Text == NULL) || (Text[0] == '\0')) {
    return 0;
  }
  Count = VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  for (;;) {
    size_t   Start = Pos;
    size_t   Len;
    uint32_t I;
    int      Found = 0;

    while ((Text[Pos] != '\0') && (Text[Pos] != ',')) {
      Pos++;
    }
    Len = Pos - Start;
    if (Len == 0u) {
      return 0;
    }
    for (I = 0u; I < Count; I++) {
      if ((strlen (Cfgs[I].Name) == Len) && (strncmp (Text + Start, Cfgs[I].Name, Len) == 0)) {
        Bits |= 1u << I;
        Found = 1;
        break;
      }
    }
    if ((Found == 0) && (Len == 3u) && (strncmp (Text + Start, "all", Len) == 0)) {
      for (I = 0u; I < Count; I++) {
        Bits |= 1u << I;
      }
      Found = 1;
    }
    if (Found == 0) {
      if ((Bad != NULL) && (BadCap > 1u)) {
        size_t N = (Len < BadCap - 1u) ? Len : BadCap - 1u;

        memcpy (Bad, Text + Start, N);
        Bad[N] = '\0';
      }
      return 0;
    }
    if (Text[Pos] == '\0') {
      break;
    }
    Pos++;
    if (Text[Pos] == '\0') {
      return 0;
    }
  }
  *Mask = Bits;
  return 1;
}

/* 序列的目标位数：码率 × 帧数 × 帧率分母 / 帧率分子。 */
static inline uint64_t
VpcRcSeqTargetBits (uint32_t Bps, uint32_t Frames, uint32_t FpsNum, uint32_t FpsDen)
{
  if ((FpsNum == 0u) || (FpsDen == 0u)) {
    return 0u;
  }
  return (uint64_t)Bps * (uint64_t)Frames * (uint64_t)FpsDen / (uint64_t)FpsNum;
}

/* 低延迟的单帧上限：峰值 × 缓冲毫秒 / 1000。 */
static inline uint64_t
VpcRcFrameCap (uint32_t PeakBps, uint32_t BufferMs)
{
  return (uint64_t)PeakBps * (uint64_t)BufferMs / 1000u;
}

/* 超过单帧上限的那一帧的目标位数：上限减上限的 1/16（200000 时为 187500）。 */
static inline uint64_t
VpcRcFrameCut (uint64_t Cap)
{
  return Cap - Cap / VPC_RC_LD_CUT_DIV;
}

/* 码率窗口的帧数：3 × FpsNum / FpsDen，向下取整（30/1 为 90、30000/1001 为 89、25/1 为 75）。 */
static inline uint32_t
VpcRcWindowFrames (uint32_t FpsNum, uint32_t FpsDen)
{
  if (FpsDen == 0u) {
    return 0u;
  }
  return (uint32_t)((uint64_t)VPC_RC_WINDOW_SEC * FpsNum / FpsDen);
}

/* CBR 的判据：|实际 − 目标| × 10 ≤ 目标（±10%，取到等号）。 */
static inline int
VpcRcCbrOk (uint64_t Actual, uint64_t Target)
{
  uint64_t Diff = (Actual >= Target) ? (Actual - Target) : (Target - Actual);

  return (Diff * VPC_RC_CBR_TOL_DIV <= Target) ? 1 : 0;
}

/* 峰值受限 VBR 的累计上限：峰值 × 帧数 × 帧率分母 / 帧率分子（270 帧、30 帧/秒时是峰值的 9 倍）。 */
static inline uint64_t
VpcRcPeakLimit (uint32_t PeakBps, uint32_t Frames, uint32_t FpsNum, uint32_t FpsDen)
{
  if ((FpsNum == 0u) || (FpsDen == 0u)) {
    return 0u;
  }
  return (uint64_t)PeakBps * (uint64_t)Frames * (uint64_t)FpsDen / (uint64_t)FpsNum;
}

/* 峰值受限 VBR 的判据：累计位数不超过 VpcRcPeakLimit。 */
static inline int
VpcRcPeakOk (uint64_t Actual, uint32_t PeakBps, uint32_t Frames, uint32_t FpsNum, uint32_t FpsDen)
{
  return (Actual <= VpcRcPeakLimit (PeakBps, Frames, FpsNum, FpsDen)) ? 1 : 0;
}

/* 平均 QP 的判据：QpMin × 块数 ≤ QpSum ≤ QpMax × 块数（除法不取整；块数见 VPC_RC_FRAME_READING）。 */
static inline int
VpcRcQpOk (uint32_t QpSum, uint32_t Blocks, uint32_t QpMin, uint32_t QpMax)
{
  return (((uint64_t)QpMin * Blocks <= (uint64_t)QpSum) && ((uint64_t)QpSum <= (uint64_t)QpMax * Blocks)) ? 1 : 0;
}

/* 一帧的读数：码率控制给的帧 QP、宏块 QP 的上下限与本帧的目标位数，编码结果的实际位数，库交回的 QP 和，
   判定用的块数 Blocks 与库交回的块数 LibBlocks（venc_h264_rc_result / venc_h265_rc_result 填）。H.264 两者
   都是库给的宏块数；HEVC 的 Blocks 由探针按编码尺寸里的 8×8 块数自算（VpcH265Geometry），LibBlocks 只打印。 */
typedef struct {
  uint32_t FrameType;    /* VPC_PLAN_IDR 或 VPC_PLAN_P */
  uint32_t Qp;
  uint32_t QpMin;
  uint32_t QpMax;
  uint32_t QpSum;
  uint32_t Blocks;
  uint32_t LibBlocks;
  uint64_t TargetBits;
  uint64_t Bits;
} VPC_RC_FRAME_READING;

/* 累计读数：帧数、累计位数、帧 QP 的最小与最大、顶到下限与上限的帧数。 */
typedef struct {
  uint32_t Frames;
  uint64_t Bits;
  uint32_t QpMin;
  uint32_t QpMax;
  uint32_t AtQpMin;
  uint32_t AtQpMax;
} VPC_RC_TOTAL;

/* 累计读数。没有帧时全 0。 */
static inline void
VpcRcTotal (const VPC_RC_FRAME_READING *Frames, uint32_t Count, VPC_RC_TOTAL *Out)
{
  uint32_t I;

  memset (Out, 0, sizeof (*Out));
  if ((Frames == NULL) || (Count == 0u)) {
    return;
  }
  Out->QpMin = Frames[0].Qp;
  Out->QpMax = Frames[0].Qp;
  for (I = 0u; I < Count; I++) {
    const VPC_RC_FRAME_READING *R = &Frames[I];

    Out->Frames++;
    Out->Bits += R->Bits;
    if (R->Qp < Out->QpMin) {
      Out->QpMin = R->Qp;
    }
    if (R->Qp > Out->QpMax) {
      Out->QpMax = R->Qp;
    }
    if (R->Qp == R->QpMin) {
      Out->AtQpMin++;
    }
    if (R->Qp == R->QpMax) {
      Out->AtQpMax++;
    }
  }
}

/* 最后一个码率窗口：First 是窗口的第一帧，Frames 是窗口的帧数（段比一个窗口短时取整段），Bits 是窗口里的
   实际位数，Target 是窗口的目标位数（码率 × 窗口帧数 / 帧率）。 */
typedef struct {
  uint32_t First;
  uint32_t Frames;
  uint64_t Bits;
  uint64_t Target;
} VPC_RC_WINDOW;

/* 算最后一个码率窗口。Bps 是目标码率（VpcRcRefBps）。没有帧时全 0。 */
static inline void
VpcRcLastWindow (const VPC_RC_FRAME_READING *Frames, uint32_t Count, uint32_t Bps, uint32_t FpsNum, uint32_t FpsDen,
                 VPC_RC_WINDOW *Out)
{
  uint32_t W = VpcRcWindowFrames (FpsNum, FpsDen);
  uint32_t I;

  memset (Out, 0, sizeof (*Out));
  if ((Frames == NULL) || (Count == 0u)) {
    return;
  }
  if ((W == 0u) || (W > Count)) {
    W = Count;
  }
  Out->First  = Count - W;
  Out->Frames = W;
  for (I = Out->First; I < Count; I++) {
    Out->Bits += Frames[I].Bits;
  }
  Out->Target = VpcRcSeqTargetBits (Bps, W, FpsNum, FpsDen);
}

/* 一个十倍值的 "整数.一位" 形式（四舍五入已经由调用方做在 ValueX10 里）。 */
static inline void
VpcRcDecimal (char *Dst, size_t Cap, uint64_t ValueX10)
{
  snprintf (Dst, Cap, "%llu.%llu", (unsigned long long)(ValueX10 / 10u), (unsigned long long)(ValueX10 % 10u));
}

/* 累计码率换成 kbps：位数 × 帧率 / 帧数 / 1000，一位小数、四舍五入（vencprobe2_ref.py 的 kbps_text）。 */
static inline void
VpcRcKbpsText (char *Dst, size_t Cap, uint64_t Bits, uint32_t Frames, uint32_t FpsNum, uint32_t FpsDen)
{
  uint64_t Num;
  uint64_t Den;
  uint64_t Q;
  uint64_t R;

  if ((Frames == 0u) || (FpsNum == 0u) || (FpsDen == 0u)) {
    VpcRcDecimal (Dst, Cap, 0u);
    return;
  }
  Num = Bits * (uint64_t)FpsNum * 10u;
  Den = (uint64_t)Frames * (uint64_t)FpsDen * 1000u;
  Q   = Num / Den;
  R   = Num % Den;
  if ((2u * R) >= Den) {
    Q++;
  }
  VpcRcDecimal (Dst, Cap, Q);
}

/* 码率（bit/s）换成 kbps，一位小数、四舍五入。 */
static inline void
VpcRcBpsText (char *Dst, size_t Cap, uint32_t Bps)
{
  uint64_t Num = (uint64_t)Bps * 10u;
  uint64_t Q   = Num / 1000u;

  if ((2u * (Num % 1000u)) >= 1000u) {
    Q++;
  }
  VpcRcDecimal (Dst, Cap, Q);
}

/* 累计码率的误差：(实际 − 目标) × 1000 / 目标 的千分数（向零截断），按 ±x.x% 打印。 */
static inline void
VpcRcErrText (char *Dst, size_t Cap, uint64_t Actual, uint64_t Target)
{
  int64_t Delta;
  int64_t Pm;

  if (Target == 0u) {
    snprintf (Dst, Cap, "+0.0%%");
    return;
  }
  Delta = (int64_t)Actual - (int64_t)Target;
  Pm    = (Delta * 1000) / (int64_t)Target;
  if (Pm < 0) {
    Pm = -Pm;
    snprintf (Dst, Cap, "-%lld.%lld%%", (long long)(Pm / 10), (long long)(Pm % 10));
    return;
  }
  snprintf (Dst, Cap, "+%lld.%lld%%", (long long)(Pm / 10), (long long)(Pm % 10));
}

/* 输出行里 target_kbps 与 err 的基准码率：低延迟写峰值（低延迟一档没有平均目标），其余写目标码率。 */
static inline uint32_t
VpcRcRefBps (const VPC_RC_CONFIG *Cfg)
{
  return (Cfg->Mode == VPC_RC_MODE_LOW_DELAY_VBR) ? Cfg->PeakBps : Cfg->TargetBps;
}

/* 判定结果码。Frame 是所指的帧（VPC_RC_FRAME_NONE = 不指向某帧），Want 与 Got 是判据的界与读数。 */
#define VPC_RC_JUDGE_OK    0u
#define VPC_RC_JUDGE_EMPTY 1u   /* 一帧都没有 */
#define VPC_RC_JUDGE_QP    2u   /* 某帧的 QP 和不在上下限之内 */
#define VPC_RC_JUDGE_CAP   3u   /* 某帧的目标位数超过低延迟的单帧上限 */
#define VPC_RC_JUDGE_RISE  4u   /* 超限帧之后那一帧的帧 QP 没有升高 */
#define VPC_RC_JUDGE_CBR   5u   /* 累计位数偏出目标 ±10% */
#define VPC_RC_JUDGE_PEAK  6u   /* 累计位数超过峰值的上限 */

typedef struct {
  VPC_RC_TOTAL Total;
  uint32_t     Code;
  uint32_t     Frame;
  uint64_t     Want;
  uint64_t     Got;
} VPC_RC_JUDGE;

/*
 * 判一段的码率结果，次序与 TEST 行的判定次序相同（码率配置与库的判定由调用方先判）：先逐帧核平均 QP 的
 * 上下限，再按模式核码率——低延迟先核每帧目标位数的上限、再核超限帧之后一帧的帧 QP 要更高（之后一帧是 IDR 时不核），CBR 核最后
 * 一个码率窗口（VpcRcLastWindow）的位数在目标的 ±10% 之内，峰值受限 VBR 核整段的累计位数不超过峰值的上限。
 * 第一处不符就写 *Out 与 Why 并返回。
 */
static inline uint32_t
VpcRcJudge (const VPC_RC_CONFIG *Cfg, const VPC_RC_FRAME_READING *Frames, uint32_t Count,
            uint32_t FpsNum, uint32_t FpsDen, VPC_RC_JUDGE *Out, char *Why, size_t Cap)
{
  uint64_t Cap2;
  uint32_t I;

  memset (Out, 0, sizeof (*Out));
  Out->Frame = VPC_RC_FRAME_NONE;
  VpcRcTotal (Frames, Count, &Out->Total);
  if ((Cfg == NULL) || (Frames == NULL) || (Count == 0u)) {
    Out->Code = VPC_RC_JUDGE_EMPTY;
    snprintf (Why, Cap, "no frame was encoded");
    return Out->Code;
  }

  /* 每帧平均 QP 的上下限（H.264 1080p 是 8160 个宏块、HEVC 是编码尺寸里的 32400 个 8×8 块）。 */
  for (I = 0u; I < Count; I++) {
    if (VpcRcQpOk (Frames[I].QpSum, Frames[I].Blocks, Frames[I].QpMin, Frames[I].QpMax) == 0) {
      Out->Code  = VPC_RC_JUDGE_QP;
      Out->Frame = I;
      Out->Want  = (uint64_t)Frames[I].QpMin * Frames[I].Blocks;
      Out->Got   = Frames[I].QpSum;
      snprintf (Why, Cap, "frame %u: qp sum %u over %u block(s) is outside [%llu, %llu] (qp %u..%u)", I,
                Frames[I].QpSum, Frames[I].Blocks, (unsigned long long)Out->Want,
                (unsigned long long)((uint64_t)Frames[I].QpMax * Frames[I].Blocks), Frames[I].QpMin,
                Frames[I].QpMax);
      return Out->Code;
    }
  }

  if (Cfg->Mode == VPC_RC_MODE_LOW_DELAY_VBR) {
    Cap2 = VpcRcFrameCap (Cfg->PeakBps, Cfg->BufferMs);
    Out->Want = Cap2;
    for (I = 0u; I < Count; I++) {
      if (Frames[I].TargetBits > Cap2) {
        Out->Code  = VPC_RC_JUDGE_CAP;
        Out->Frame = I;
        Out->Got   = Frames[I].TargetBits;
        snprintf (Why, Cap, "frame %u: the target of %llu bit(s) is over the single-frame cap of %llu bit(s) "
                  "(peak %u bit/s over %u ms)", I, (unsigned long long)Frames[I].TargetBits,
                  (unsigned long long)Cap2, Cfg->PeakBps, Cfg->BufferMs);
        return Out->Code;
      }
    }
    /* 下一帧是 IDR 时跳过这一对：码率模型按 I 帧给 IDR 的 QP，与上一 P 帧的 QP 不可比，
       QP 不升高不说明码率控制没有响应超限。 */
    for (I = 0u; (I + 1u) < Count; I++) {
      if ((Frames[I].Bits > Cap2) && (Frames[I + 1u].FrameType != VPC_PLAN_IDR)) {
        if (Frames[I + 1u].Qp <= Frames[I].Qp) {
          Out->Code  = VPC_RC_JUDGE_RISE;
          Out->Frame = I;
          Out->Want  = (uint64_t)Frames[I].Qp + 1u;
          Out->Got   = Frames[I + 1u].Qp;
          snprintf (Why, Cap, "frame %u spends %llu bit(s) over the cap of %llu, but the next frame has qp %u, "
                    "not above %u", I, (unsigned long long)Frames[I].Bits, (unsigned long long)Cap2,
                    Frames[I + 1u].Qp, Frames[I].Qp);
          return Out->Code;
        }
      }
    }
    return VPC_RC_JUDGE_OK;
  }

  if (Cfg->Mode == VPC_RC_MODE_CBR) {
    VPC_RC_WINDOW Win;
    char          Err[32];

    VpcRcLastWindow (Frames, Count, Cfg->TargetBps, FpsNum, FpsDen, &Win);
    Out->Want = Win.Target;
    Out->Got  = Win.Bits;
    if (VpcRcCbrOk (Win.Bits, Win.Target) == 0) {
      VpcRcErrText (Err, sizeof (Err), Win.Bits, Win.Target);
      Out->Code  = VPC_RC_JUDGE_CBR;
      Out->Frame = Win.First;
      snprintf (Why, Cap, "the last rate window, frames %u..%u, holds %llu bit(s) against a target of %llu bit(s) "
                "(err %s; the limit is +/-10%%)", Win.First, Count - 1u, (unsigned long long)Win.Bits,
                (unsigned long long)Win.Target, Err);
      return Out->Code;
    }
    return VPC_RC_JUDGE_OK;
  }

  if (Cfg->Mode == VPC_RC_MODE_PEAK_VBR) {
    Out->Want = VpcRcPeakLimit (Cfg->PeakBps, Count, FpsNum, FpsDen);
    Out->Got  = Out->Total.Bits;
    if (Out->Total.Bits > Out->Want) {
      Out->Code = VPC_RC_JUDGE_PEAK;
      snprintf (Why, Cap, "the %u frame(s) hold %llu bit(s), over the %llu bit(s) that the peak of %u bit/s "
                "allows", Count, (unsigned long long)Out->Total.Bits, (unsigned long long)Out->Want, Cfg->PeakBps);
      return Out->Code;
    }
    return VPC_RC_JUDGE_OK;
  }

  /* 表里没有别的模式；走到这里说明配置表与本函数不一致，按没有判据处理。 */
  Out->Code = VPC_RC_JUDGE_EMPTY;
  snprintf (Why, Cap, "no rate judgement for mode %u", Cfg->Mode);
  return Out->Code;
}

/*
 * 逐帧行（不含 "INFO  " 前缀，见 reference.md 的 -rc 一节）：
 *   rc <h264|h265> <配置> frame <n> type <I|P> qp <帧QP> mbqp <下限>..<上限> target <位数> actual <位数>
 *   qpsum <QpSum> avgqp <x.xx> blocks <块数> lib_blocks <库给的块数>
 * avgqp 是 QpSum 除以判定用的块数（VpcAverageQp），与固定 QP 各组的平均 QP 同一换算；blocks 与 lib_blocks
 * 见 VPC_RC_FRAME_READING（HEVC 两者不同时说明库的块数口径与硬件的 QP 和不一致）。
 */
static inline void
VpcRcFrameLine (char *Dst, size_t Cap, const char *Codec, const char *Name, uint32_t Index,
                const VPC_RC_FRAME_READING *R)
{
  snprintf (Dst, Cap, "rc %s %s frame %u type %s qp %u mbqp %u..%u target %llu actual %llu qpsum %u avgqp %.2f "
            "blocks %u lib_blocks %u", Codec, Name, Index, (R->FrameType == VPC_PLAN_IDR) ? "I" : "P", R->Qp,
            R->QpMin, R->QpMax, (unsigned long long)R->TargetBits, (unsigned long long)R->Bits, R->QpSum,
            VpcAverageQp (R->QpSum, R->Blocks), R->Blocks, R->LibBlocks);
}

/*
 * 最后一个码率窗口的一行（不含 "INFO  " 前缀）：
 *   rc <h264|h265> <配置> window frames <首帧>..<末帧> bits <位数> target <位数> err <±x.x>%
 * 目标取 VpcRcRefBps 按窗口帧数算；CBR 按这一行的读数判，其余模式只打印。
 */
static inline void
VpcRcWindowLine (char *Dst, size_t Cap, const char *Codec, const char *Name, const VPC_RC_WINDOW *W)
{
  char Err[32];

  VpcRcErrText (Err, sizeof (Err), W->Bits, W->Target);
  snprintf (Dst, Cap, "rc %s %s window frames %u..%u bits %llu target %llu err %s", Codec, Name, W->First,
            (W->Frames != 0u) ? (W->First + W->Frames - 1u) : W->First, (unsigned long long)W->Bits,
            (unsigned long long)W->Target, Err);
}

/*
 * 累计行（不含 "INFO  " 前缀）：
 *   rc <h264|h265> <配置> total frames <n> bits <位数> kbps <x.x> target_kbps <x.x> err <±x.x>% qp <最小帧QP>..
 *   <最大帧QP> at_qpmin <n> at_qpmax <n>
 * kbps 按累计位数算，target_kbps 与 err 的基准取 VpcRcRefBps；err 只打印、不判。
 */
static inline void
VpcRcTotalLine (char *Dst, size_t Cap, const char *Codec, const char *Name, const VPC_RC_CONFIG *Cfg,
                const VPC_RC_TOTAL *T, uint32_t FpsNum, uint32_t FpsDen)
{
  char     Kbps[32];
  char     Target[32];
  char     Err[32];
  uint32_t Ref = VpcRcRefBps (Cfg);

  VpcRcKbpsText (Kbps, sizeof (Kbps), T->Bits, T->Frames, FpsNum, FpsDen);
  VpcRcBpsText (Target, sizeof (Target), Ref);
  VpcRcErrText (Err, sizeof (Err), T->Bits, VpcRcSeqTargetBits (Ref, T->Frames, FpsNum, FpsDen));
  snprintf (Dst, Cap, "rc %s %s total frames %u bits %llu kbps %s target_kbps %s err %s qp %u..%u at_qpmin %u "
            "at_qpmax %u", Codec, Name, T->Frames, (unsigned long long)T->Bits, Kbps, Target, Err, T->QpMin,
            T->QpMax, T->AtQpMin, T->AtQpMax);
}

/*
 * 码率组的一段：1920×1080、VPC_RC_FRAMES 帧（GOP 60：第 0、60、120… 帧是 IDR，其余 P）。图样由调用方给
 * （码率组用图样 C），profile 按编码给（H.264 是 100、HEVC 是 1）。段表的帧 QP 不由段表定：每帧的帧 QP 来自
 * 码率控制，调用方在填库的入参之前把它写进段表。
 */
static inline void
VpcRcSegment (uint32_t Profile, uint32_t Pattern, VPC_PLAN_SEGMENT *Seg)
{
  uint32_t I;

  memset (Seg, 0, sizeof (*Seg));
  VpcPlanName (Seg->Name, sizeof (Seg->Name), "rc_1920x1080");
  Seg->Profile = Profile;
  Seg->Pattern = Pattern;
  /* 码率模型按 GopLen 给每个 GOP 的首帧分 I 帧的预算，所以段表的 IDR 与 GOP 对齐 */
  for (I = 0u; I < VPC_RC_FRAMES; I++) {
    VpcPlanAdd (Seg, ((I % VPC_RC_GOP_LEN) == 0u) ? VPC_PLAN_IDR : VPC_PLAN_P, 0u, VPC_RC_WIDTH, VPC_RC_HEIGHT);
  }
}

/* ---- -fill 的取值 ------------------------------------------------------------------------------------------------ */

/*
 * 解析 -fill 的取值：一到两位十六进制数字（不带 0x，大小写都认），即一个字节。返回 1 = 成立，*Byte 写这个字节；
 * 其余（空串、三位以上、非十六进制字符）返回 0。
 */
static inline int
VpcFillParse (const char *Text, uint8_t *Byte)
{
  uint32_t Value = 0u;
  size_t   I;

  if ((Text == NULL) || (Byte == NULL)) {
    return 0;
  }
  for (I = 0u; Text[I] != '\0'; I++) {
    char     C = Text[I];
    uint32_t Digit;

    if (I >= 2u) {
      return 0;
    }
    if ((C >= '0') && (C <= '9')) {
      Digit = (uint32_t)(C - '0');
    } else if ((C >= 'a') && (C <= 'f')) {
      Digit = (uint32_t)(C - 'a') + 10u;
    } else if ((C >= 'A') && (C <= 'F')) {
      Digit = (uint32_t)(C - 'A') + 10u;
    } else {
      return 0;
    }
    Value = (Value << 4) | Digit;
  }
  if (I == 0u) {
    return 0;
  }
  *Byte = (uint8_t)Value;
  return 1;
}

/* ---- 两核组的计划与判定 ------------------------------------------------------------------------------------------ */

/*
 * 两核组的调度：一个进程两台设备，每台一个编码上下文（A、B），单线程提交。每次运行先把先手的全部帧连续提交，
 * 再把后手的全部帧连续提交，最后才逐帧等结果：先手的作业依次进编码核 0，后手的作业排在先手之后上报、一直算在途，
 * 因此进编码核 1。每一帧与两段的第几帧对应（下表 Engine 的"轮"）仍按帧号给：先手的第 n 帧与后手的第 n 帧是同一轮。
 *
 * 这一段是预期值：实际执行在哪个核由内核按上面的规则分派，探针只核对计数（两个核的启动数）。
 */

/* 这一轮这个上下文没有帧。 */
#define VPC_MC_ENGINE_NONE 2u

/* 一轮里一个上下文的帧数不超过段表的帧数上限。 */
#define VPC_MC_ROUNDS_MAX VPC_SEG_MAX_FRAMES

/* 两核组的一次运行：两个段各有若干帧，次序给出每轮先提交哪个上下文。 */
typedef struct {
  uint32_t Rounds;                              /* 轮数：两段帧数的较大者 */
  uint32_t Frames[2];                           /* 上下文的帧数：0 = A、1 = B */
  uint32_t First;                               /* 每轮先提交的上下文：0 = A、1 = B */
  uint32_t Engine[2][VPC_MC_ROUNDS_MAX];        /* 每轮每个上下文的期望编码核；VPC_MC_ENGINE_NONE = 这一轮没有它的帧 */
  uint32_t Starts[2];                           /* 两个编码核的期望启动数（只写进 INFO 行，不参与判定） */
  uint32_t Pairs;                               /* 两个上下文都有帧的轮数，即"另一引擎正在执行时启动"的期望下限 */
} VPC_MC_PLAN;

/*
 * 按两段的帧数与次序算出计划。返回 1 = 成功；帧数超过 VPC_MC_ROUNDS_MAX 时返回 0、不写。帧数为 0 或 1 的段也成立。
 * FirstB 非 0 时次序是 BA（B 先提交），否则 AB。
 */
static inline int
VpcMcPlan (VPC_MC_PLAN *Plan, uint32_t FramesA, uint32_t FramesB, int FirstB)
{
  uint32_t Order[2];
  uint32_t R;
  uint32_t C;

  if ((Plan == NULL) || (FramesA > VPC_MC_ROUNDS_MAX) || (FramesB > VPC_MC_ROUNDS_MAX)) {
    return 0;
  }
  memset (Plan, 0, sizeof (*Plan));
  Plan->Frames[0] = FramesA;
  Plan->Frames[1] = FramesB;
  Plan->First      = (FirstB != 0) ? 1u : 0u;
  Plan->Rounds     = (FramesA > FramesB) ? FramesA : FramesB;
  Order[0] = Plan->First;
  Order[1] = 1u - Plan->First;

  for (R = 0u; R < Plan->Rounds; R++) {
    uint32_t Depth[2] = { 0u, 0u };
    uint32_t Both     = 1u;

    for (C = 0u; C < 2u; C++) {
      uint32_t Which = Order[C];

      Plan->Engine[Which][R] = VPC_MC_ENGINE_NONE;
      if (R >= Plan->Frames[Which]) {
        Both = 0u;
        continue;
      }
      /* 两个核一样空闲时取编码核 0：两个都可用，按深度较小者分派（同深度取较小编号） */
      Plan->Engine[Which][R] = (Depth[0] <= Depth[1]) ? 0u : 1u;
      Depth[Plan->Engine[Which][R]]++;
      Plan->Starts[Plan->Engine[Which][R]]++;
    }
    if (Both != 0u) {
      Plan->Pairs++;
    }
  }
  return 1;
}

/* ---- 两核组：序列状态的推进 -------------------------------------------------------------------------------------- */

/*
 * 一帧之后的序列状态，与编码库 venc_h264_finish 的推进同一规则：换到另一份重建帧；IDR 帧之后 frame_num 1、
 * POC 低位 2、idr_pic_id 在 0 与 1 之间交替、序列里有可参考的帧；P 帧之后 frame_num 加一按 MaxFrameNum 取模、
 * POC 低位加二按 MaxPocLsb 取模。推进只由帧类型与参数集的两个上限决定，不看硬件结果。
 *
 * 本文件不包含编码库的头（hmftenc 与 d3d12probe 也包含本文件，它们的包含路径里没有库头），因此用与库的
 * VENC_H264_SEQ 同构的五个 uint32_t：两边都是 FrameNum、PocLsb、IdrPicId、RecnIndex、HaveIdr。
 */
typedef struct {
  uint32_t FrameNum;
  uint32_t PocLsb;
  uint32_t IdrPicId;
  uint32_t RecnIndex;
  uint32_t HaveIdr;
} VPC_MC_SEQ;

static inline void
VpcMcSeqNext (const VPC_MC_SEQ *In, uint32_t IsIdr, uint32_t MaxFrameNum, uint32_t MaxPocLsb, VPC_MC_SEQ *Out)
{
  *Out = *In;
  Out->RecnIndex ^= 1u;
  if (IsIdr != 0u) {
    Out->FrameNum  = 1u;
    Out->PocLsb    = 2u;
    Out->IdrPicId  = (In->IdrPicId == 0u) ? 1u : 0u;
    Out->HaveIdr   = 1u;
  } else {
    Out->FrameNum = (In->FrameNum + 1u) % MaxFrameNum;
    Out->PocLsb   = (In->PocLsb + 2u) % MaxPocLsb;
  }
}

/* ---- 两核组：读 VIDEO_STATE 之后的判定 --------------------------------------------------------------------------- */

/* 前置判定的结论。RUN 表示可以运行；SKIP 表示整组不运行；FAIL 表示读到的东西互相矛盾。 */
#define VPC_MC_RUN  0u
#define VPC_MC_SKIP 1u
#define VPC_MC_FAIL 2u

/* 前置判定用到的 VIDEO_STATE 字段，按共享头的字段名传入（rkgpu_video_state 的 Size、Version、EncNode、Ve1Node）。 */
static inline uint32_t
VpcMcPrecheck (uint32_t Size, uint32_t Version, uint32_t EncNode, uint32_t Ve1Node, char *Why, size_t Cap)
{
  if (Why != NULL) {
    Why[0] = '\0';
  }
  if ((Version < 6u) || (Size < 392u)) {
    if (Why != NULL) {
      snprintf (Why, Cap, "VIDEO_STATE version %u (%u bytes); version 6 (392 bytes) is needed", Version, Size);
    }
    return VPC_MC_SKIP;
  }
  if (Ve1Node == 0u) {
    if (Why != NULL) {
      snprintf (Why, Cap, "Ve1Node is 0: the second encoder engine is not running (VideoEnc1 is not 1, or encoder "
                "core 1 did not come up)");
    }
    return VPC_MC_SKIP;
  }
  if (Ve1Node != EncNode) {
    if (Why != NULL) {
      snprintf (Why, Cap, "Ve1Node %u differs from EncNode %u", Ve1Node, EncNode);
    }
    return VPC_MC_FAIL;
  }
  return VPC_MC_RUN;
}

/* 一次运行用到的计数增量：运行后与运行前各读一次 VIDEO_STATE，两次按 32 位无符号相减。 */
typedef struct {
  uint32_t EncFail;
  uint32_t EncTimeout;
  uint32_t EncFault;
  uint32_t EncReset;
  uint32_t Ve1Fail;
  uint32_t Ve1Timeout;
  uint32_t Ve1Fault;
  uint32_t Ve1Reset;
  uint32_t EncStart;
  uint32_t Ve1Start;
  uint32_t EncMcPairStart;
} VPC_MC_DELTA;

/* 一次运行的三项判定，次序固定：errors → dispatch → pair。通过的一项 Why 为空串。 */
#define VPC_MC_ITEM_ERRORS   0u
#define VPC_MC_ITEM_DISPATCH 1u
#define VPC_MC_ITEM_PAIR     2u
#define VPC_MC_ITEM_MAX      3u

/* 一项的原因最多这么多字节：errors 一项要把八项增加的错误计数都写出来。 */
#define VPC_MC_WHY_BYTES 256u

typedef struct {
  uint32_t Pass[VPC_MC_ITEM_MAX];
  char     Why[VPC_MC_ITEM_MAX][VPC_MC_WHY_BYTES];
} VPC_MC_VERDICT;

/* 累计计数的增量：运行后的读数减去运行前的读数，按 32 位无符号（计数回绕之后仍然得到实际增量）。 */
static inline uint32_t
VpcMcDelta (uint32_t After, uint32_t Before)
{
  return After - Before;
}

/*
 * 一次运行的判定。D 是这一次运行里各计数的增量，Submitted 是这一次运行提交的作业数（两个上下文实际提交成功
 * 的帧数之和）。三项的结果与原因写进 Out：errors 要求八项错误计数都没有增加；dispatch 按三条判——两个编码核的
 * 启动增量之和等于提交的作业数、两个核都至少启动过一次，哪一条不成立就写出那一条与两个核各自的增量；pair 要求
 * "另一引擎正在执行时启动"至少一次。
 *
 * 两个核各自分到多少个作业由内核的分派规则在运行时决定（上下文的在途数不为 0 时不换引擎，为 0 时进队列较浅
 * 的引擎；系统交给一个视频节点的在途作业最多 2 个，探针一次交出几十个作业，两个上下文用哪个核因此会互换），
 * 探针看不到每个作业落在哪个核，按核计数的精确值不由驱动决定；计划给出的期望启动数（VpcMcPlan 的 Starts）
 * 只写进 INFO 行，不参与判定。
 */
static inline void
VpcMcVerdict (const VPC_MC_DELTA *D, uint32_t Submitted, VPC_MC_VERDICT *Out)
{
  static const char *const Names[8] = { "EncFail", "EncTimeout", "EncFault", "EncReset", "Ve1Fail", "Ve1Timeout",
                                       "Ve1Fault", "Ve1Reset" };
  uint32_t                  Values[8];
  uint32_t                  I;
  int                       Bad = 0;
  size_t                    At  = 0u;

  memset (Out, 0, sizeof (*Out));
  Values[0] = D->EncFail;
  Values[1] = D->EncTimeout;
  Values[2] = D->EncFault;
  Values[3] = D->EncReset;
  Values[4] = D->Ve1Fail;
  Values[5] = D->Ve1Timeout;
  Values[6] = D->Ve1Fault;
  Values[7] = D->Ve1Reset;

  for (I = 0u; I < 8u; I++) {
    size_t Room;
    int    N;

    if (Values[I] == 0u) {
      continue;
    }
    Bad = 1;
    Room = sizeof (Out->Why[VPC_MC_ITEM_ERRORS]) - At;
    if (Room < 2u) {
      continue;
    }
    /* 放不下时只接到容量减一为止：原因仍以结尾的 0 结束 */
    N = snprintf (Out->Why[VPC_MC_ITEM_ERRORS] + At, Room, "%s%s +%u", (At != 0u) ? ", " : "", Names[I], Values[I]);
    if (N < 0) {
      continue;
    }
    At += ((size_t)N < Room) ? (size_t)N : (Room - 1u);
  }
  Out->Pass[VPC_MC_ITEM_ERRORS] = (Bad == 0) ? 1u : 0u;
  if ((Bad != 0) && (Out->Why[VPC_MC_ITEM_ERRORS][0] == '\0')) {
    /* 容量不足时上面的循环一项也写不进：仍要写出这一项判失败的原因 */
    snprintf (Out->Why[VPC_MC_ITEM_ERRORS], sizeof (Out->Why[0]), "the encoder error counters increased (the list "
              "does not fit the reason buffer)");
  }

  Bad = 0;
  /* 三条按次序判，第一条不成立即停并写该条。 */
  if (D->EncStart + D->Ve1Start != Submitted) {
    /* 第一条：两个核的启动增量之和等于提交的作业数。 */
    snprintf (Out->Why[VPC_MC_ITEM_DISPATCH], sizeof (Out->Why[0]), "sum %u, but %u job(s) were submitted "
              "(EncStart +%u, Ve1Start +%u)", D->EncStart + D->Ve1Start, Submitted, D->EncStart, D->Ve1Start);
  } else if ((D->EncStart == 0u) || (D->Ve1Start == 0u)) {
    /* 第二条：两个核都至少启动过一次（和已等于提交数时某个核为 0 即另一核拿了全部）。 */
    snprintf (Out->Why[VPC_MC_ITEM_DISPATCH], sizeof (Out->Why[0]), "one engine started no job: EncStart +%u, "
              "Ve1Start +%u", D->EncStart, D->Ve1Start);
  } else if (D->EncMcPairStart == 0u) {
    /* 第三条：至少有一个作业在"另一引擎正在执行时启动"（与 pair 一项同一个计数，两项都判它）。 */
    snprintf (Out->Why[VPC_MC_ITEM_DISPATCH], sizeof (Out->Why[0]), "no job started while the other engine was "
              "busy: EncStart +%u, Ve1Start +%u, EncMcPairStart +0", D->EncStart, D->Ve1Start);
  } else {
    Bad = 1;
  }
  Out->Pass[VPC_MC_ITEM_DISPATCH] = (Bad != 0) ? 1u : 0u;

  /* pair 一项保持不变：判"另一引擎正在执行时启动"至少一次。 */
  Bad = (D->EncMcPairStart >= 1u);
  Out->Pass[VPC_MC_ITEM_PAIR] = (Bad != 0) ? 1u : 0u;
  if (Bad == 0) {
    snprintf (Out->Why[VPC_MC_ITEM_PAIR], sizeof (Out->Why[0]), "EncMcPairStart +0 (EncStart +%u, Ve1Start +%u)",
              D->EncStart, D->Ve1Start);
  }
}

/*
 * 一段码流与参照的第一处不同。两段逐字节相同（长度也相同）时返回 1，Out 全 0；不同时返回 0：Offset 是第一处
 * 不同的偏移，Ref、Got 是两段在这一偏移的字节；长度不同而共同的前缀相同时 Offset 是较短一段的长度、Ref 与 Got
 * 为 0、LengthDiff 为 1。两段的长度总是写进 RefBytes、GotBytes。
 */
typedef struct {
  size_t  Offset;
  size_t  RefBytes;
  size_t  GotBytes;
  uint8_t Ref;
  uint8_t Got;
  int     LengthDiff;
} VPC_MC_DIFF;

static inline int
VpcMcStreamDiff (const uint8_t *Ref, size_t RefBytes, const uint8_t *Got, size_t GotBytes, VPC_MC_DIFF *Out)
{
  size_t Min = (RefBytes < GotBytes) ? RefBytes : GotBytes;
  size_t I;

  memset (Out, 0, sizeof (*Out));
  Out->RefBytes = RefBytes;
  Out->GotBytes = GotBytes;
  for (I = 0u; I < Min; I++) {
    if (Ref[I] != Got[I]) {
      Out->Offset = I;
      Out->Ref    = Ref[I];
      Out->Got    = Got[I];
      Out->LengthDiff = (RefBytes != GotBytes) ? 1 : 0;
      return 0;
    }
  }
  if (RefBytes != GotBytes) {
    Out->Offset     = Min;
    Out->LengthDiff = 1;
    return 0;
  }
  return 1;
}

/* 上面那处不同的一段文字（不带 TEST 前缀）：段名、偏移、两边的字节；长度不同时写两段的长度与相同的前缀长度。 */
static inline void
VpcMcStreamText (char *Dst, size_t Cap, const char *Name, const VPC_MC_DIFF *D)
{
  if (D->LengthDiff != 0) {
    if ((D->Offset < D->RefBytes) && (D->Offset < D->GotBytes)) {
      snprintf (Dst, Cap, "%s: the reference has %llu byte(s), this run %llu, and they differ first at byte %llu "
                "(the reference 0x%02X, this run 0x%02X)", Name, (unsigned long long)D->RefBytes,
                (unsigned long long)D->GotBytes, (unsigned long long)D->Offset, (unsigned)D->Ref, (unsigned)D->Got);
    } else {
      snprintf (Dst, Cap, "%s: the reference has %llu byte(s), this run %llu; the first %llu byte(s) are the same",
                Name, (unsigned long long)D->RefBytes, (unsigned long long)D->GotBytes, (unsigned long long)D->Offset);
    }
    return;
  }
  if (D->Offset >= D->RefBytes) {
    snprintf (Dst, Cap, "%s: the two streams have equal lengths and differ nowhere", Name);
    return;
  }
  snprintf (Dst, Cap, "%s: the two streams differ first at byte %llu (the reference 0x%02X, this run 0x%02X)", Name,
            (unsigned long long)D->Offset, (unsigned)D->Ref, (unsigned)D->Got);
}

/* ---- 故障组：一次故障运行的四项判定 ------------------------------------------------------------------------------ */

/*
 * 行首的 [sssss.uuuuuu]（秒.微秒，方括号内可有前导空格）换算成微秒数。成功回 1；方括号、整数部分、小数点后恰好六位
 * 微秒有一处不符时回 0（*Us 写 0）。内核日志的行首时刻由 KeQueryInterruptTimePrecise 写，同一台机器上两次读数之差
 * 就是经过的微秒数；本函数只看两行的行首，不与探针自己的时钟比较。
 */
static inline int
VpcMcStampUs (const char *Line, uint64_t *Us)
{
  uint64_t    Sec = 0u;
  uint64_t    Frac = 0u;
  uint32_t    Digits;
  const char *P = Line;

  *Us = 0u;
  if (P == NULL) {
    return 0;
  }
  while ((*P == ' ') || (*P == '\t')) {
    P++;
  }
  if (*P != '[') {
    return 0;
  }
  P++;
  while (*P == ' ') {
    P++;
  }
  if ((*P < '0') || (*P > '9')) {
    return 0;
  }
  while ((*P >= '0') && (*P <= '9')) {
    Sec = Sec * 10u + (uint64_t)(*P - '0');
    if (Sec > 1000000000u) {
      return 0;
    }
    P++;
  }
  if (*P != '.') {
    return 0;
  }
  P++;
  for (Digits = 0u; Digits < 6u; Digits++) {
    if ((*P < '0') || (*P > '9')) {
      return 0;
    }
    Frac = Frac * 10u + (uint64_t)(*P - '0');
    P++;
  }
  if (*P != ']') {
    return 0;
  }
  *Us = Sec * 1000000u + Frac;
  return 1;
}

/* 一次故障运行的四项判定，次序固定：bad → other → isolation → overlap。 */
#define VPC_MCF_ITEM_BAD       0u
#define VPC_MCF_ITEM_OTHER     1u
#define VPC_MCF_ITEM_ISOLATION 2u
#define VPC_MCF_ITEM_OVERLAP   3u
#define VPC_MCF_ITEM_MAX       4u

/* 一项的结论：通过、失败、没有可核对的对象（复位比另一个上下文的一帧还短，不可能有帧落在其中）。 */
#define VPC_MCF_PASS 1u
#define VPC_MCF_FAIL 0u
#define VPC_MCF_SKIP 2u

/* 一次运行的五项与整组的十一项：参照 1 项 + 两次运行各 5 项（bad、other、isolation、overlap、recovery）。 */
#define VPC_MCF_RUN_ITEMS  5u
#define VPC_MCF_TEST_ITEMS 11u

/*
 * 故障组一项的名字。Index 0 是参照 mcorefault-ref；1～5 是 venc0 的 bad、other、isolation、overlap、recovery；
 * 6～10 是 venc1 的同五项；Index 超出 0～10 时写空串。参照失败时只写 1～10 这十项（参照那一项已经写成 FAIL 或
 * SKIP，不重复写）。
 */
static inline void
VpcMcFaultItemName (uint32_t Index, char *Name, size_t Cap)
{
  static const char *const Items[VPC_MCF_RUN_ITEMS] = { "bad", "other", "isolation", "overlap", "recovery" };

  if ((Name == NULL) || (Cap == 0u)) {
    return;
  }
  Name[0] = '\0';
  if (Index == 0u) {
    snprintf (Name, Cap, "mcorefault-ref");
    return;
  }
  if (Index >= VPC_MCF_TEST_ITEMS) {
    return;
  }
  Index--;
  snprintf (Name, Cap, "mcorefault-%s-%s", (Index < VPC_MCF_RUN_ITEMS) ? "venc0" : "venc1",
            Items[Index % VPC_MCF_RUN_ITEMS]);
}

/*
 * 恢复运行的第一处失败。FramesOk 为 0 时某一帧已经失败、两次 VIDEO_STATE 读数因此没有尝试，原因用 FrameWhy；否则只把
 * 真正试过而没读到的那一次读数写成 Escape 行（BeforeTried/AfterTried 说明试过没有，BeforeOk/AfterOk 是返回 1 还是 0）。
 * 返回 1 = 没有失败；0 = 原因写进 Why。
 */
static inline int
VpcMcRecoveryFail (uint32_t FramesOk, const char *FrameWhy, uint32_t BeforeTried, uint32_t BeforeOk, uint32_t AfterTried,
                   uint32_t AfterOk, const char *NtText, uint32_t Status, char *Why, size_t Cap)
{
  if (FramesOk == 0u) {
    snprintf (Why, Cap, "%s",
              ((FrameWhy != NULL) && (FrameWhy[0] != '\0')) ? FrameWhy : "a frame of the recovery run failed");
    return 0;
  }
  if (((BeforeTried != 0u) && (BeforeOk == 0u)) || ((AfterTried != 0u) && (AfterOk == 0u))) {
    snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE could not be read %s: nt=%s status 0x%08X",
              ((BeforeTried != 0u) && (BeforeOk == 0u)) ? "before this run" : "after this run",
              (NtText != NULL) ? NtText : "?", Status);
    return 0;
  }
  return 1;
}

/*
 * 一次故障运行的输入。Core 是坏帧所在的编码核（0 或 1）。坏帧的事实：提交被受理（BadSubmitted，拒绝时 SubmitText
 * 是返回码的写法）、栅栏在时限内到点（BadFenceOk）、完成一半整体成功（BadFinishOk；取不到结果时 BadFinishText 是
 * 那一处的原因，与栅栏超时分开写）、结果环里的判定（BadDone 为 1 表示判为"完成"，BadVerdict 是取值）、日志段里有核
 * X 的页错误行（带本进程的 pid）、日志段里有核 X 的"engine reset (...) done"行；BadRefuseLine 是日志段里有本进程的
 * "refused: ... has no mapping in the process's" 行（提交入口拒收，原因码 12）。提交入口拒收时没有页错误行与复位行，
 * 第二次起日志还会被驱动按进程与原因去重，只能看核 X 的 Reject 计数增量与页错误、超时计数是否不动。
 *
 * 另一个上下文（B）：试过的帧数、失败的帧数与第一处原因、与参照不同的遍数与第一处不同的一段文字、有没有一次提交回
 * STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE。两个核的 Fault、Reset、Fail、Timeout、Reject 在运行前后的读数（下标 0 是
 * 编码核 0、1 是编码核 1）；日志段里另一个核的页错误行与复位行的条数；落在核 X 复位期间的帧数、B 最短一帧的时长与从两行
 * 行首时刻算出的复位时长（0 = 两行没凑齐，ResetStartLine 与 ResetDoneLine 说明缺哪一行）。
 */
typedef struct {
  uint32_t    Core;
  uint32_t    BadSubmitted;
  const char *SubmitText;
  uint32_t    BadFenceOk;
  uint32_t    TimeoutMs;
  uint32_t    BadFinishOk;
  const char *BadFinishText;
  uint32_t    BadDone;
  uint32_t    BadVerdict;
  uint32_t    BadFaultLine;
  uint32_t    BadResetDoneLine;
  uint32_t    BadRefuseLine;
  uint32_t    OtherFrames;
  uint32_t    OtherFailedFrames;
  const char *OtherFirstWhy;
  uint32_t    OtherPassDiffs;
  const char *OtherPassWhy;
  uint32_t    OtherDeviceLost;
  uint32_t    BeforeFault[2];
  uint32_t    AfterFault[2];
  uint32_t    BeforeReset[2];
  uint32_t    AfterReset[2];
  uint32_t    BeforeFail[2];
  uint32_t    AfterFail[2];
  uint32_t    BeforeTimeout[2];
  uint32_t    AfterTimeout[2];
  uint32_t    BeforeReject[2];
  uint32_t    AfterReject[2];
  uint32_t    OtherFaultLines;
  uint32_t    OtherResetLines;
  uint32_t    OverlapFrames;
  uint32_t    ResetStartLine;
  uint32_t    ResetDoneLine;
  uint64_t    ResetUs;
  uint64_t    OtherMinUs;
} VPC_MCF_IN;

/*
 * 坏帧是不是在提交入口被拒收（原因码 12，RKG_VID_REJ_IOVA_MAP）。RefuseLine 是本进程的拒绝行；FaultLine 是核 X
 * 的页错误行（有页错误行就是真的执行了，不算入口拒收）。日志行读不到时（同进程同原因第 2 次起被去重，或环被写满），
 * 核 X 的 Reject 计数递增且 Fault、Timeout 计数都不动也判入口拒收。纯判定，mcorefault 的等待与 VpcMcFaultVerdict
 * 共用这一份实现；单测在 vencprobe_test.c。
 */
static inline int
VpcMcFaultRefused (uint32_t RefuseLine, uint32_t FaultLine, uint32_t RejectBefore, uint32_t RejectAfter,
                   uint32_t FaultBefore, uint32_t FaultAfter, uint32_t TimeoutBefore, uint32_t TimeoutAfter)
{
  if (FaultLine != 0u) {
    return 0;
  }
  if (RefuseLine != 0u) {
    return 1;
  }
  if ((VpcMcDelta (RejectAfter, RejectBefore) == 0u) || (VpcMcDelta (FaultAfter, FaultBefore) != 0u) ||
      (VpcMcDelta (TimeoutAfter, TimeoutBefore) != 0u)) {
    return 0;
  }
  return 1;
}

typedef struct {
  uint32_t Result[VPC_MCF_ITEM_MAX];
  char     Why[VPC_MCF_ITEM_MAX][VPC_MC_WHY_BYTES];
} VPC_MCF_VERDICT;

/* 结论与原因写进一项：Reason 为空串或 NULL 时通过，跳过另有结论值。 */
static inline void
VpcMcFaultItem (VPC_MCF_VERDICT *Out, uint32_t Item, uint32_t Result, const char *Reason)
{
  Out->Result[Item] = Result;
  Out->Why[Item][0] = '\0';
  if ((Result != VPC_MCF_PASS) && (Reason != NULL)) {
    snprintf (Out->Why[Item], sizeof (Out->Why[Item]), "%s", Reason);
  }
}

/*
 * 一次故障运行的四项判定。In 见 VPC_MCF_IN；四项按次序给出结论与原因，原因写对象、字段与取值（通过的一项没有原因）。
 *
 * bad：坏帧提交被受理、栅栏在时限内到点、结果不是"完成"、日志段里有核 X 的页错误行与复位完成行。
 * other：另一个上下文至少编了一帧、每帧都通过、每一遍与参照逐字节相同、提交没有被系统置为出错。
 * isolation：核 X 的 Fault 与 Reset 增量各为 1，另一个核的 Fault、Reset、Fail、Timeout 增量都为 0，日志段里另一个核
 *   没有页错误行与复位行。增量按 32 位无符号相减。
 * overlap：至少一帧整个落在核 X 的复位期间；复位比另一个上下文最短的一帧还短时跳过（没有帧可能落在其中）；两行的行首
 *   时刻凑不齐时失败。
 */
static inline void
VpcMcFaultVerdict (const VPC_MCF_IN *In, VPC_MCF_VERDICT *Out)
{
  uint32_t X = (In->Core != 0u) ? 1u : 0u;
  uint32_t Y = 1u - X;
  uint32_t Delta;
  char     Why[VPC_MC_WHY_BYTES];
  int      IsRefused;

  memset (Out, 0, sizeof (*Out));
  /* 入口拒收：没有页错误行、也没有复位完成行，日志有 refused: 行，或核 X 的 Reject 增了而 Fault 与 Timeout 没动。 */
  IsRefused = ((In->BadResetDoneLine == 0u) &&
               (VpcMcFaultRefused (In->BadRefuseLine, In->BadFaultLine, In->BeforeReject[X], In->AfterReject[X],
                                   In->BeforeFault[X], In->AfterFault[X], In->BeforeTimeout[X], In->AfterTimeout[X]) != 0))
                ? 1 : 0;

  /* bad */
  if (In->BadSubmitted == 0u) {
    snprintf (Why, sizeof (Why), "core %u bad frame: D3DKMTSubmitCommand returned %s; the job must be accepted", X,
              (In->SubmitText != NULL) ? In->SubmitText : "?");
  } else if (In->BadFenceOk == 0u) {
    snprintf (Why, sizeof (Why), "core %u bad frame: the completion fence did not arrive within %u ms", X, In->TimeoutMs);
  } else if (In->BadFinishOk == 0u) {
    snprintf (Why, sizeof (Why), "core %u bad frame: the failed job's result could not be taken: %s", X,
              ((In->BadFinishText != NULL) && (In->BadFinishText[0] != '\0')) ? In->BadFinishText : "no reason was recorded");
  } else if (In->BadDone != 0u) {
    snprintf (Why, sizeof (Why), "core %u bad frame: the result was judged %u (done), want any verdict other than done", X,
              In->BadVerdict);
  } else if (IsRefused != 0) {
    Why[0] = '\0';
  } else if (In->BadFaultLine == 0u) {
    snprintf (Why, sizeof (Why), "core %u bad frame: no \"video: %s page fault group ...\" line with the pid of this "
              "process appeared in this step", X, (X == 0u) ? "venc" : "venc1");
  } else if (In->BadResetDoneLine == 0u) {
    snprintf (Why, sizeof (Why), "core %u bad frame: no \"video: %s engine reset (...) done\" line appeared in this step", X,
              (X == 0u) ? "venc" : "venc1");
  } else {
    Why[0] = '\0';
  }
  VpcMcFaultItem (Out, VPC_MCF_ITEM_BAD, (Why[0] == '\0') ? VPC_MCF_PASS : VPC_MCF_FAIL, Why);

  /* other：先写失败的帧（第一帧就失败时帧数为 0，仍要写出那一帧的原因） */
  if (In->OtherFailedFrames != 0u) {
    uint32_t Total = (In->OtherFrames > In->OtherFailedFrames) ? In->OtherFrames : In->OtherFailedFrames;

    snprintf (Why, sizeof (Why), "%u of %u frame(s) of the second context failed: %s", In->OtherFailedFrames, Total,
              (In->OtherFirstWhy != NULL) ? In->OtherFirstWhy : "no reason was recorded");
  } else if (In->OtherFrames == 0u) {
    snprintf (Why, sizeof (Why), "the second context encoded no frame");
  } else if (In->OtherPassDiffs != 0u) {
    snprintf (Why, sizeof (Why), "%u pass(es) of the second context differ from the reference: %s", In->OtherPassDiffs,
              (In->OtherPassWhy != NULL) ? In->OtherPassWhy : "no reason was recorded");
  } else if (In->OtherDeviceLost != 0u) {
    snprintf (Why, sizeof (Why), "a submission of the second context returned STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE: "
              "the system put its device into the error state");
  } else {
    Why[0] = '\0';
  }
  VpcMcFaultItem (Out, VPC_MCF_ITEM_OTHER, (Why[0] == '\0') ? VPC_MCF_PASS : VPC_MCF_FAIL, Why);

  /* isolation：先核坏的核，再核另一个核的四个计数与日志行；入口拒收时坏的核没有页错误也没有复位，Fault 与 Reset
     增量都要是 0（另一个核的要求不变，仍要求没有被中断）。 */
  if (IsRefused != 0) {
    if ((Delta = VpcMcDelta (In->AfterFault[X], In->BeforeFault[X])) != 0u) {
      snprintf (Why, sizeof (Why), "core %u fault delta %u, want 0 (the bad frame was refused at the submit check)", X,
                Delta);
    } else if ((Delta = VpcMcDelta (In->AfterReset[X], In->BeforeReset[X])) != 0u) {
      snprintf (Why, sizeof (Why), "core %u reset delta %u, want 0 (the bad frame was refused at the submit check)", X,
                Delta);
    } else {
      Why[0] = '\0';
    }
  } else if ((Delta = VpcMcDelta (In->AfterFault[X], In->BeforeFault[X])) != 1u) {
    snprintf (Why, sizeof (Why), "core %u fault delta %u, want 1", X, Delta);
  } else if ((Delta = VpcMcDelta (In->AfterReset[X], In->BeforeReset[X])) != 1u) {
    snprintf (Why, sizeof (Why), "core %u reset delta %u, want 1", X, Delta);
  } else {
    Why[0] = '\0';
  }
  if (Why[0] == '\0') {
    if ((Delta = VpcMcDelta (In->AfterFault[Y], In->BeforeFault[Y])) != 0u) {
      snprintf (Why, sizeof (Why), "core %u fault delta %u, want 0", Y, Delta);
    } else if ((Delta = VpcMcDelta (In->AfterReset[Y], In->BeforeReset[Y])) != 0u) {
      snprintf (Why, sizeof (Why), "core %u reset delta %u, want 0", Y, Delta);
    } else if ((Delta = VpcMcDelta (In->AfterFail[Y], In->BeforeFail[Y])) != 0u) {
      snprintf (Why, sizeof (Why), "core %u fail delta %u, want 0", Y, Delta);
    } else if ((Delta = VpcMcDelta (In->AfterTimeout[Y], In->BeforeTimeout[Y])) != 0u) {
      snprintf (Why, sizeof (Why), "core %u timeout delta %u, want 0", Y, Delta);
    } else if ((IsRefused != 0) && ((Delta = VpcMcDelta (In->AfterReject[Y], In->BeforeReject[Y])) != 0u)) {
      snprintf (Why, sizeof (Why), "core %u reject delta %u, want 0", Y, Delta);
    } else if (In->OtherFaultLines != 0u) {
      snprintf (Why, sizeof (Why), "the run's log holds %u \"video: %s page fault group\" line(s) of core %u, want 0",
                In->OtherFaultLines, (Y == 0u) ? "venc" : "venc1", Y);
    } else if (In->OtherResetLines != 0u) {
      snprintf (Why, sizeof (Why), "the run's log holds %u \"video: %s engine reset (\" line(s) of core %u, want 0",
                In->OtherResetLines, (Y == 0u) ? "venc" : "venc1", Y);
    }
  }
  VpcMcFaultItem (Out, VPC_MCF_ITEM_ISOLATION, (Why[0] == '\0') ? VPC_MCF_PASS : VPC_MCF_FAIL, Why);

  /* overlap：入口拒收的坏帧没有执行，核 X 没有复位，不存在可以落在其中的复位窗口。 */
  if (IsRefused != 0) {
    VpcMcFaultItem (Out, VPC_MCF_ITEM_OVERLAP, VPC_MCF_PASS, NULL);
    return;
  }
  if (In->OverlapFrames != 0u) {
    VpcMcFaultItem (Out, VPC_MCF_ITEM_OVERLAP, VPC_MCF_PASS, NULL);
    return;
  }
  if ((In->ResetStartLine == 0u) || (In->ResetDoneLine == 0u) || (In->ResetUs == 0u)) {
    if (In->ResetStartLine == 0u) {
      snprintf (Why, sizeof (Why), "this step's log has no \"video: %s reset start (running ...)\" line of core %u",
                (X == 0u) ? "venc" : "venc1", X);
    } else if (In->ResetDoneLine == 0u) {
      snprintf (Why, sizeof (Why), "this step's log has no \"video: %s reset done: ...\" line of core %u",
                (X == 0u) ? "venc" : "venc1", X);
    } else {
      snprintf (Why, sizeof (Why), "the two reset lines of core %u give no duration (start and done read 0 us)", X);
    }
    VpcMcFaultItem (Out, VPC_MCF_ITEM_OVERLAP, VPC_MCF_FAIL, Why);
    return;
  }
  if (In->ResetUs < In->OtherMinUs) {
    snprintf (Why, sizeof (Why), "the reset of core %u lasted %llu us, shorter than the shortest frame of the second "
              "context (%llu us): no frame can lie inside it", X, (unsigned long long)In->ResetUs,
              (unsigned long long)In->OtherMinUs);
    VpcMcFaultItem (Out, VPC_MCF_ITEM_OVERLAP, VPC_MCF_SKIP, Why);
    return;
  }
  snprintf (Why, sizeof (Why), "0 of %u frame(s) of the second context lie inside the reset of core %u; the reset "
            "lasted %llu us and the shortest frame %llu us", In->OtherFrames, X, (unsigned long long)In->ResetUs,
            (unsigned long long)In->OtherMinUs);
  VpcMcFaultItem (Out, VPC_MCF_ITEM_OVERLAP, VPC_MCF_FAIL, Why);
}

/* ---- 故障组：坏帧实际落在哪个核 ----------------------------------------------------------------------------------- */

/* 落核判定的结论。 */
#define VPC_MCF_LAND_OK    0u   /* 恰有一个核报了页错误，就是预期的核 */
#define VPC_MCF_LAND_WRONG 1u   /* 恰有一个核报了页错误，但不是预期的核（Landed 给实际的核） */
#define VPC_MCF_LAND_UNDEF 2u   /* 两个核都报了或都没报，判不出落核 */

/*
 * 坏帧实际落在哪个核。DeltaFault0 与 DeltaFault1 是两个编码核的页错误计数（EncFault、Ve1Fault）在这一次运行
 * 里的增量，WantCore 是坏帧预期落在的核。恰有一个核的增量不为 0 时，那个核就是实际落核：与 WantCore 相同回
 * VPC_MCF_LAND_OK，不同回 VPC_MCF_LAND_WRONG（*Landed 写实际落核）。两个核都有增量（一次故障运行不该有两个核
 * 页错误）或都没有（坏帧没有页错误）时回 VPC_MCF_LAND_UNDEF：判不出落核，原因交给四项判定去写。
 */
static inline uint32_t
VpcMcfLanding (uint32_t DeltaFault0, uint32_t DeltaFault1, uint32_t WantCore, uint32_t *Landed)
{
  if (Landed != NULL) {
    *Landed = 0u;
  }
  if ((DeltaFault0 != 0u) && (DeltaFault1 == 0u)) {
    if (Landed != NULL) {
      *Landed = 0u;
    }
    return (WantCore == 0u) ? VPC_MCF_LAND_OK : VPC_MCF_LAND_WRONG;
  }
  if ((DeltaFault0 == 0u) && (DeltaFault1 != 0u)) {
    if (Landed != NULL) {
      *Landed = 1u;
    }
    return (WantCore == 1u) ? VPC_MCF_LAND_OK : VPC_MCF_LAND_WRONG;
  }
  return VPC_MCF_LAND_UNDEF;
}

/* ---- -fault：失败作业之后编码核的复位走了哪条路 ------------------------------------------------------------------ */

/*
 * 编码核判为失败或硬件超时的作业，驱动按两条路之一复位（docs/video/engine/engine-reset/design.md 的"失败作业的
 * 同步软复位"）：
 *   - 同步软复位：DPC 里、上报完成之前做完软复位表，成功时不排复位工作项。日志里没有复位开始行与完成行，两个编码核的
 *     复位计数（VIDEO_STATE 的 EncReset、Ve1Reset，"开始过的复位次数"）不变。
 *   - 复位工作项：同步软复位没有做或不成功时排一次。工作项开始时复位计数加一、写开始行
 *     （"video: venc engine reset (<原因>): <n> step(s), …"），做完写 "… engine reset (<原因>) done: …"，失败写
 *     "… engine reset (<原因>) failed …"；编码核 1 的行首是 "video: venc1 engine reset ("。
 * 两条路都先写这一帧的失败行 "video: venc job <栅栏号> failed (<判定名>): pid <pid>, …"（编码核 1 写 "video: venc1 job"）。
 * 排上复位工作项之后，本引擎的提交留在队列里不启动，直到工作项写过开始行、做完复位才启动。所以失败一帧之后的下一帧
 * 完成时，日志里既没有复位开始行、复位计数也没有增加，就说明没有排复位工作项、走的是同步软复位。
 */
typedef struct {
  int FailLine;    /* 这一帧（栅栏号与本进程的 pid）的失败行 */
  int StartLine;   /* 编码核的复位开始行 */
  int DoneLine;    /* 编码核的复位完成行 */
  int FailedLine;  /* 编码核的复位失败行 */
} VPC_FAIL_RST_SCAN;

/* 在 Text（失败一帧提交以来的日志）里找上面四种行。Fence 是失败一帧的栅栏号，PidTag 是 "pid <16 位十六进制>"。 */
static inline void
VpcFailRstScan (const char *Text, uint32_t Fence, const char *PidTag, VPC_FAIL_RST_SCAN *Out)
{
  static const char *const Rst[2] = { "video: venc engine reset (", "video: venc1 engine reset (" };
  char     Head[2][64];
  uint32_t C;

  memset (Out, 0, sizeof (*Out));
  if (Text == NULL) {
    return;
  }
  snprintf (Head[0], sizeof (Head[0]), "video: venc job %u failed (", (unsigned)Fence);
  snprintf (Head[1], sizeof (Head[1]), "video: venc1 job %u failed (", (unsigned)Fence);
  for (C = 0u; C < 2u; C++) {
    if (VpcLineFind (Text, Head[C], "", PidTag, 0) != NULL) {
      Out->FailLine = 1;
    }
    if (VpcLineFind (Text, Rst[C], " step(s), ", NULL, 0) != NULL) {
      Out->StartLine = 1;
    }
    if (VpcLineFind (Text, Rst[C], ") done: ", NULL, 0) != NULL) {
      Out->DoneLine = 1;
    }
    if (VpcLineFind (Text, Rst[C], ") failed", NULL, 0) != NULL) {
      Out->FailedLine = 1;
    }
  }
}

/* 等日志时要不要再读一次：返回 1 = 不必再等（复位已有结论，或有了失败行而复位工作项没有开始，可以编下一帧），
   0 = 再读（还没有失败行，或复位工作项已开始而没有做完）。 */
static inline int
VpcFailRstSettled (const VPC_FAIL_RST_SCAN *S)
{
  if ((S->FailedLine != 0) || (S->DoneLine != 0)) {
    return 1;
  }
  if (S->FailLine == 0) {
    return 0;
  }
  return (S->StartLine == 0) ? 1 : 0;
}

#define VPC_FRST_BAD      0u  /* 判不通过，原因在 Why */
#define VPC_FRST_SYNC     1u  /* 同步软复位 */
#define VPC_FRST_WORKITEM 2u  /* 复位工作项做完 */

/*
 * 失败一帧之后下一帧已经编完时的判定。S 是失败一帧提交以来（含下一帧）的日志里找到的行；StateOk 为 1 表示失败一帧提交
 * 之前与下一帧完成之后两次都读到 VIDEO_STATE，ResetDelta 是两个编码核复位计数之和的增量；WaitMs 是等日志的上限
 * （只写进原因）。判定次序：没有失败行、复位失败、复位做完、复位开始而没有做完、读不到计数、计数增加而日志里没有
 * 复位行，最后才是同步软复位。Why 写不通过的原因或通过时的说明。
 */
static inline uint32_t
VpcFailRstVerdict (const VPC_FAIL_RST_SCAN *S, uint32_t Fence, int StateOk, uint32_t ResetDelta, uint32_t WaitMs,
                   char *Why, size_t Cap)
{
  if (S->FailLine == 0) {
    snprintf (Why, Cap, "no \"video: venc job %u failed (...)\" line (or \"video: venc1 job %u failed\") for this process "
              "appeared within %u ms: the driver did not report the failed job", (unsigned)Fence, (unsigned)Fence,
              (unsigned)WaitMs);
    return VPC_FRST_BAD;
  }
  if (S->FailedLine != 0) {
    snprintf (Why, Cap, "the encoder reset after the failed job (fence %u) failed: an \"engine reset (...) failed\" line "
              "appeared", (unsigned)Fence);
    return VPC_FRST_BAD;
  }
  if (S->DoneLine != 0) {
    snprintf (Why, Cap, "the encoder was reset by the reset work item after the failed job (fence %u): an \"engine reset "
              "(...) done\" line appeared", (unsigned)Fence);
    return VPC_FRST_WORKITEM;
  }
  if (S->StartLine != 0) {
    snprintf (Why, Cap, "the encoder reset work item started after the failed job (fence %u) but wrote no \"engine reset "
              "(...) done\" line within %u ms", (unsigned)Fence, (unsigned)WaitMs);
    return VPC_FRST_BAD;
  }
  if (StateOk == 0) {
    snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE was not readable before the failed job or after the next frame, so it "
              "cannot be told whether a reset work item ran (the log has no reset line)");
    return VPC_FRST_BAD;
  }
  if (ResetDelta != 0u) {
    snprintf (Why, Cap, "the encoder reset counters (EncReset + Ve1Reset) went up by %u after the failed job (fence %u), "
              "but the log has no \"engine reset (...)\" line for it", (unsigned)ResetDelta, (unsigned)Fence);
    return VPC_FRST_BAD;
  }
  snprintf (Why, Cap, "the driver reset the encoder synchronously before it reported the failed job (fence %u): the next "
            "frame ran with no reset work item before it (no \"engine reset (...)\" line, reset counters unchanged)",
            (unsigned)Fence);
  return VPC_FRST_SYNC;
}

/* ---- -fault 项别与"提交入口是否拒收"判该等哪一种收尾行 ------------------------------------------------ */

/* 项别。 */
enum {
  VPH_FAULT_BADADDR = 0,
  VPH_FAULT_HWTIMEOUT = 1
};

/* 一项故意失败的作业之后等哪一种收尾行。提交入口拒收（Refused != 0）时这一笔没有执行：没有页错误行、没有复位
   工作项，也没有本帧的失败行，什么都不等；页错误的作业等驱动的复位完成行；判为硬件超时的作业等这一帧的失败行。 */
enum {
  VPH_FAULT_WAIT_NONE  = 0,
  VPH_FAULT_WAIT_RESET = 1,
  VPH_FAULT_WAIT_FAIL  = 2
};

/* 按项别与"提交入口是否拒收"判该等哪一种收尾行（见 VPH_FAULT_WAIT_*）。纯判定，只读两个入参；vencprobe.c 的
   VpRunFault 与 vencprobe_test.c 的 TestFaultWait 共用这一份实现。 */
static inline int
VphFaultWaitKind (int Kind, int Refused)
{
  if (Refused != 0) {
    return VPH_FAULT_WAIT_NONE;
  }
  return (Kind == VPH_FAULT_HWTIMEOUT) ? VPH_FAULT_WAIT_FAIL : VPH_FAULT_WAIT_RESET;
}

#endif /* VENCPROBE_CORE_H */
