/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_conf.h：一致性码流测试的公共层。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 用途：把解出的一帧按 I420 的三个平面送进 MD5、把读到的参照与逐帧摘要对照，并认出
 * 码流的容器、取出段名。探针的 -h264|-hevc|-vp9|-av1 -file 解码、电脑上的 -scan 与
 * 以后 D3D11、D3D12 的后端都用这一份，MD5 口径与对照规则只写在这里。
 *
 * MD5 口径（与 libvpx、libaom 的逐帧清单相同，也与 JCT-VC、JVT 的参考 YUV 相同）：
 * 每个输出帧按亮度 Y、色度 U、色度 V 三个平面依次送入，平面内按行、行内按样本。
 * 色度平面取 (宽 + 1) / 2 列、(高 + 1) / 2 行。8 位每样本 1 字节；10 位每样本 2 字节
 * 小端、值为 0～1023（不左移）。整段 MD5 是同一串字节按输出次序首尾相接后的 MD5，
 * 因此一段的整段摘要等于把各输出帧的字节连起来算一次；本文件的 VDC_HASH 把每一帧的
 * 字节同时送进逐帧与整段两个上下文，不缓存帧数据、不另读一遍表面。
 *
 * 可见区由参数集给的裁剪矩形决定：调用方用 VdcCropRectHevc（HEVC 的一致性窗口）与
 * VdcCropRectH264（H.264 的帧裁剪）算出 VDC_RECT，再由 VdcFrameCrop 前移两个平面的
 * 起点。起点换算与 RK 紧凑 10 位的整字节对齐限制见这两个函数的注释。
 *
 * 三种输出布局（驱动给用户的表面）：
 *   - NV12：8 位，亮度平面宽 × 高字节，色度平面 U、V 交错（U0 V0 U1 V1 …）。
 *   - P010：16 位样本、10 位值在高端，按 16 位小端读；取 10 位值时右移 6 位。色度平面
 *     同样是 U、V 交错，每个样本 2 字节。
 *   - RK10：RK 紧凑 10 位。一行是一条低位在前的位串，第 S 个样本占第 10 × S 到
 *     10 × S + 9 位，位号 n 在第 n / 8 字节的第 n % 8 位，每 4 个样本 5 字节；色度平面
 *     的样值交错为 Cb、Cr。一行从它自己的第一个字节起算，行距由调用方给。
 * 三种布局的行距都指一行的字节数，亮度与色度两个平面共用。
 *
 * 约束：本文件只有 static inline 函数，不调系统接口、没有全局可写状态、不建窗口。缓冲与
 * 出参数组多数由调用方给出并检查容量；VdcLoadFrameList 是唯一的例外：它按清单文本的实际
 * 行数分配逐帧摘要表，调用方用完以 VdcFrameListFree 释放。函数只用一部分时不报未使用
 * 函数，所以以后由 d3d12probe 直接包含也不必全用到。程序输出的字符串由调用方写，本文件
 * 不回任何文字；拒绝与失败由调用方按回的原因码与字段写出一行原因。
 */

#ifndef VDECPROBE_CONF_H
#define VDECPROBE_CONF_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vdecprobe_av1.h" /* VPA_MD5、VPA_MD5_ENTRY、十六进制转换与 .md5 文本解析 */

/* 原因码。逐帧清单的两项与 VpaMd5TextParse 的两个原因码一一对应：VPA_ERR_MD5_TEXT
   转成 VDC_ERR_TEXT，VPA_ERR_CAPACITY 转成 VDC_ERR_CAPACITY。整段摘要的两项是本
   文件自己的：长度不是 32 位、或某一位不是十六进制。按实际行数分配摘要表失败用
   VDC_ERR_ALLOC，原因（要的项数与文件名）由 VdcLoadFrameList 写进调用方的缓冲。 */
enum {
  VDC_OK           = 0,
  VDC_ERR_TEXT     = 1, /* 逐帧清单某行不是摘要行 */
  VDC_ERR_CAPACITY = 2, /* 逐帧摘要表容纳不下清单的全部行 */
  VDC_ERR_HEX_LEN  = 3, /* 整段摘要去掉首尾空白之后不是 32 位 */
  VDC_ERR_HEX_CHAR = 4, /* 整段摘要的某一位不是十六进制字符 */
  VDC_ERR_ALLOC    = 5  /* 逐帧摘要表分配不到 */
};

/* 输出布局。写成带 u 的常量而不是枚举：与 VDC_FRAME 的 uint32_t 字段比较时没有
   有符号与无符号的混用。 */
#define VDC_LAYOUT_NV12 0u /* 8 位，色度 U、V 交错 */
#define VDC_LAYOUT_P010 1u /* 10 位值在 16 位样本的高端，按 16 位小端读 */
#define VDC_LAYOUT_RK10 2u /* RK 紧凑 10 位，低位在前连续排 */
#define VDC_LAYOUT_MONO 3u /* 8 位，只有亮度平面：单色码流没有色度，单元只写亮度 */

/* 没有位置或没有对照时的取值。 */
#define VDC_NO_INDEX 0xFFFFFFFFu

/* 一帧的两个平面。Stride 是一行的字节数，两个平面共用；Width、Height 是裁剪之后的
   可见尺寸，MD5 只算这块可见区。 */
typedef struct {
  const uint8_t *Luma;
  const uint8_t *Chroma;
  uint32_t       Stride;
  uint32_t       Width;
  uint32_t       Height;
  uint32_t       Layout; /* VDC_LAYOUT_* */
} VDC_FRAME;

/* 一块裁剪矩形：起点与尺寸都以亮度采样为单位。Left、Top 是可见区第一个亮样本在编码
   图像里的坐标（HEVC 的一致性窗口与 H.264 的帧裁剪都由参数集按各自的单位换算出来），
   Width、Height 是去掉四边之后的尺寸。 */
typedef struct {
  uint32_t Left;
  uint32_t Top;
  uint32_t Width;
  uint32_t Height;
} VDC_RECT;

/* 一段的两个上下文：Frame 每帧清一次、算这一帧的摘要；Stream 从第一帧起累加，
   末尾收尾得整段摘要。 */
typedef struct {
  VPA_MD5 Frame;
  VPA_MD5 Stream;
} VDC_HASH;

/* 一份摘要：16 字节与 32 位小写十六进制。 */
typedef struct {
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char    Hex[VPA_MD5_HEX_BYTES];
} VDC_DIGEST;

/* 一段的期望：逐帧摘要表（HasList 为 0 表示没给清单）与整段摘要（HasWhole 为 0
   表示没给）。Entries 指向调用方存下的表，本结构不拥有它。 */
typedef struct {
  const VPA_MD5_ENTRY *Entries;
  uint32_t             Count;
  int                  HasList;
  VDC_DIGEST           Whole;
  int                  HasWhole;
} VDC_EXPECT;

/* 一段的对照结论。OutputFrames 是送进来的输出帧数；FirstBad 是第一张与期望不同的
   输出帧的序号（从 0 计，没有时 VDC_NO_INDEX）；FirstBadInWhole 是这张帧的摘要在
   期望表里第一次出现的序号（次序线索，不改判定；没有时 VDC_NO_INDEX）。
   FramesMatch、WholeMatches 为 1 相符、0 不符、-1 没有这项参照。 */
typedef struct {
  uint32_t OutputFrames;
  uint32_t ExpectedFrames;
  uint32_t FirstBad;
  uint32_t FirstBadInWhole;
  int      FramesMatch;
  char     WholeHex[VPA_MD5_HEX_BYTES];
  int      WholeMatches;
} VDC_VERDICT;

/* 16 字节摘要写成 32 位小写十六进制加结尾的 0；调用方给 33 字节。 */
static inline void
VdcHex (const uint8_t Digest[VPA_MD5_DIGEST_BYTES], char Hex[VPA_MD5_HEX_BYTES])
{
  VpaMd5Hex (Digest, Hex);
}

/* ---- 帧哈希 ---------------------------------------------------------------------------------------------------- */

/* 两个上下文各送入同一段字节：逐帧与整段的字节串必须完全一致。 */
static inline void
VdcFeed (VPA_MD5 *Frame, VPA_MD5 *Stream, const uint8_t *Data, size_t Bytes)
{
  VpaMd5Update (Frame, Data, Bytes);
  VpaMd5Update (Stream, Data, Bytes);
}

/* 一个 10 位样值按 16 位小端送入两个上下文（值 0～1023，不左移）。 */
static inline void
VdcFeedSample (VPA_MD5 *Frame, VPA_MD5 *Stream, uint16_t Value)
{
  uint8_t B[2];

  B[0] = (uint8_t)(Value & 0xFFu);
  B[1] = (uint8_t)(Value >> 8u);
  VdcFeed (Frame, Stream, B, 2u);
}

/* P010 一行里的第 S 个样本，取右移 6 位之后的 10 位值。 */
static inline uint16_t
VdcP010Sample (const uint8_t *Row, uint32_t S)
{
  const uint8_t *Q = Row + (size_t)S * 2u;

  return (uint16_t)((((uint32_t)Q[0] | ((uint32_t)Q[1] << 8)) >> 6) & 0x3FFu);
}

/* RK 紧凑 10 位一行里的第 S 个样本，取 10 位值（不左移）。一个样本总是跨两个字节，
   第二个字节不超出这一行的字节数 ceil(样本数 × 10 / 8)。 */
static inline uint16_t
VdcRk10Sample (const uint8_t *Row, uint32_t S)
{
  size_t   Bit = (size_t)S * 10u;
  uint32_t Two = (uint32_t)Row[Bit / 8u] | ((uint32_t)Row[Bit / 8u + 1u] << 8);

  return (uint16_t)((Two >> (Bit % 8u)) & 0x3FFu);
}

/* 一种布局的样本是否按一字节一个取：8 位的 NV12 与单色是，P010 与 RK 紧凑 10 位取 10 位值
   （送进摘要与比对的是 16 位小端）。单色的色度平面不存在，只有亮度。 */
static inline int
VdcLayoutIsEightBit (uint32_t Layout)
{
  return ((Layout == VDC_LAYOUT_NV12) || (Layout == VDC_LAYOUT_MONO)) ? 1 : 0;
}

/* 裁剪起点在一行里的位偏移：亮度是第 Left 个样本；色度平面是 U、V 交错的样本串（4:2:0 的
   三种布局一行 W/2 对），色度第 c 列的 Cb 是第 2 × c 个样本，因此裁剪左为 Left 个亮度
   样本时色度从第 Left 个交错样本起（色度第 Left / 2 列）。8 位 NV12、P010 与单色的样本都按
   整字节排，位偏移因此总是 0；RK 紧凑 10 位按 10 位排，一行从它自己的第一个字节起算，
   位偏移不一定落在字节边界上。单色没有色度平面，色度的位偏移只按同一算式给出、不被读。 */
static inline void
VdcCropBitOffset (uint32_t Layout, uint32_t Left, uint32_t *LumaBit, uint32_t *ChromaBit)
{
  if (Layout != VDC_LAYOUT_RK10) {
    *LumaBit   = 0u;
    *ChromaBit = 0u;
    return;
  }
  *LumaBit   = Left * 10u;
  *ChromaBit = Left * 10u;
}

/* 裁剪起点能不能按指针前移取像素：两个位偏移都是 8 的整数倍才行（VdcFrameCrop 与
   VdcHashFrame 按字节起点取样本）。8 位 NV12 与 P010 总是可以；RK 紧凑 10 位只有 Left
   使亮度与色度的起点都落在整字节上才可以（Left 为 4 的倍数时两个都是），否则调用方不得
   裁剪，要写出原因并判 error，不能静默取错样本。 */
static inline int
VdcCropByteAligned (uint32_t Layout, uint32_t Left, uint32_t *LumaBit, uint32_t *ChromaBit)
{
  VdcCropBitOffset (Layout, Left, LumaBit, ChromaBit);
  return (((*LumaBit % 8u) == 0u) && ((*ChromaBit % 8u) == 0u)) ? 1 : 0;
}

/* 按裁剪矩形前移一帧的两个平面起点：亮度从第 Top 行、第 Left 个样本起；色度从第 Top / 2
   行、第 Left 个交错样本起（色度第 Left / 2 列，4:2:0 的三种布局都是这样）。宽高换成矩形尺寸，
   行距与布局不变。RK 紧凑 10 位的起点由调用方先用 VdcCropByteAligned 判过整字节。单色的
   色度指针按 8 位 4:2:0 的算式前移，但摘要与比对都不读它。 */
static inline void
VdcFrameCrop (const VDC_FRAME *In, const VDC_RECT *Rect, VDC_FRAME *Out)
{
  size_t LumaOff;
  size_t ChromaOff;

  if (In->Layout == VDC_LAYOUT_RK10) {
    LumaOff   = (size_t)((Rect->Left * 10u) / 8u);
    ChromaOff = (size_t)((Rect->Left * 10u) / 8u);
  } else if (In->Layout == VDC_LAYOUT_P010) {
    LumaOff   = (size_t)Rect->Left * 2u;
    ChromaOff = (size_t)(Rect->Left / 2u) * 4u;   /* 一个色度样本是 U、V 各 2 字节 */
  } else {
    LumaOff   = (size_t)Rect->Left;
    ChromaOff = (size_t)Rect->Left;               /* U、V 交错，一个色度样本 2 字节 */
  }

  Out->Luma   = In->Luma + (size_t)Rect->Top * In->Stride + LumaOff;
  Out->Chroma = In->Chroma + (size_t)(Rect->Top / 2u) * In->Stride + ChromaOff;
  Out->Stride = In->Stride;
  Out->Width  = Rect->Width;
  Out->Height = Rect->Height;
  Out->Layout = In->Layout;
}

/* HEVC 的一致性窗口裁剪矩形：按 H.265 第 7.4.3.2.1 节，亮度横坐标从
   SubWidthC × conf_win_left_offset 到 pic_width_in_luma_samples - (SubWidthC ×
   conf_win_right_offset + 1)，纵坐标同理用 SubHeightC。SubWidthC 与 SubHeightC 由
   ChromaArrayType 决定：4:2:0 各为 2，4:2:2 为 2 与 1，4:4:4 与单色为 1；
   separate_colour_plane_flag 为 1 时按单色处理（三个平面各自是独立的 4:0:0 图像）。
   参数取自 SPS：宽高是编码尺寸。 */
static inline void
VdcCropRectHevc (uint32_t CodedWidth, uint32_t CodedHeight, uint32_t ChromaFormatIdc,
                 uint32_t SeparateColourPlane, uint32_t LeftOffset, uint32_t RightOffset,
                 uint32_t TopOffset, uint32_t BottomOffset, VDC_RECT *Rect)
{
  uint32_t SubWidthC  = 1u;
  uint32_t SubHeightC = 1u;

  if (SeparateColourPlane == 0u) {
    if (ChromaFormatIdc == 1u) {
      SubWidthC  = 2u;
      SubHeightC = 2u;
    } else if (ChromaFormatIdc == 2u) {
      SubWidthC  = 2u;
    }
  }
  Rect->Left   = SubWidthC * LeftOffset;
  Rect->Top    = SubHeightC * TopOffset;
  Rect->Width  = CodedWidth - SubWidthC * (LeftOffset + RightOffset);
  Rect->Height = CodedHeight - SubHeightC * (TopOffset + BottomOffset);
}

/* H.264 的帧裁剪矩形：按第 7.4.2.1.1 节，亮度横坐标从 CropUnitX × frame_crop_left_offset
   到 PicWidthInSamplesL - (CropUnitX × frame_crop_right_offset + 1)，纵坐标同理用
   CropUnitY。可见宽高与 CropUnitX、CropUnitY 由 SPS 解析算好（4:2:0 帧编码时两个单位各为
   2，场编码时 CropUnitY 为 4），这里只给出起点。 */
static inline void
VdcCropRectH264 (uint32_t VisibleWidth, uint32_t VisibleHeight, uint32_t CropUnitX, uint32_t CropUnitY,
                 uint32_t LeftOffset, uint32_t TopOffset, VDC_RECT *Rect)
{
  Rect->Left   = CropUnitX * LeftOffset;
  Rect->Top    = CropUnitY * TopOffset;
  Rect->Width  = VisibleWidth;
  Rect->Height = VisibleHeight;
}

/* 开始一段：整段上下文清成初值。逐帧上下文由 VdcHashFrame 每帧清一次。 */
static inline void
VdcHashInit (VDC_HASH *H)
{
  VpaMd5Init (&H->Stream);
}

/* 把一帧送进逐帧与整段两个上下文，给出这一帧的 16 字节摘要。调用方每输出一帧
   按输出次序调一次，整段摘要因此是各帧字节首尾相接。布局决定每个样本怎么取：
   NV12 一字节、P010 与 RK 紧凑 10 位取 10 位值的 16 位小端、单色只有亮度。 */
static inline void
VdcHashFrame (VDC_HASH *H, const VDC_FRAME *F, uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  uint32_t Row;
  uint32_t S;
  uint32_t ChromaWidth  = (F->Width + 1u) / 2u;
  uint32_t ChromaHeight = (F->Height + 1u) / 2u;

  VpaMd5Init (&H->Frame);

  /* 亮度。8 位一行是连续的 Width 个字节，直接送入；10 位逐样本拆成 16 位小端。 */
  for (Row = 0u; Row < F->Height; Row++) {
    const uint8_t *P = F->Luma + (size_t)Row * F->Stride;

    if (VdcLayoutIsEightBit (F->Layout)) {
      VdcFeed (&H->Frame, &H->Stream, P, F->Width);
    } else if (F->Layout == VDC_LAYOUT_P010) {
      for (S = 0u; S < F->Width; S++) {
        VdcFeedSample (&H->Frame, &H->Stream, VdcP010Sample (P, S));
      }
    } else {
      for (S = 0u; S < F->Width; S++) {
        VdcFeedSample (&H->Frame, &H->Stream, VdcRk10Sample (P, S));
      }
    }
  }

  /* 色度先 U 平面、后 V 平面。U 是每个交错对的第一个，V 是第二个。单色没有色度平面：
     单元按 YUV400 只写亮度，那一块表面里的色度字节还是提交前的填充值，送进摘要只会让
     这一段的摘要依赖探针的填充值，因此只有亮度进摘要。 */
  if (F->Layout != VDC_LAYOUT_MONO) {
    for (Row = 0u; Row < ChromaHeight; Row++) {
      const uint8_t *P = F->Chroma + (size_t)Row * F->Stride;

      for (S = 0u; S < ChromaWidth; S++) {
        if (F->Layout == VDC_LAYOUT_NV12) {
          VdcFeed (&H->Frame, &H->Stream, P + (size_t)S * 2u, 1u);
        } else if (F->Layout == VDC_LAYOUT_P010) {
          VdcFeedSample (&H->Frame, &H->Stream, VdcP010Sample (P, 2u * S));
        } else {
          VdcFeedSample (&H->Frame, &H->Stream, VdcRk10Sample (P, 2u * S));
        }
      }
    }
    for (Row = 0u; Row < ChromaHeight; Row++) {
      const uint8_t *P = F->Chroma + (size_t)Row * F->Stride;

      for (S = 0u; S < ChromaWidth; S++) {
        if (F->Layout == VDC_LAYOUT_NV12) {
          VdcFeed (&H->Frame, &H->Stream, P + (size_t)S * 2u + 1u, 1u);
        } else if (F->Layout == VDC_LAYOUT_P010) {
          VdcFeedSample (&H->Frame, &H->Stream, VdcP010Sample (P, 2u * S + 1u));
        } else {
          VdcFeedSample (&H->Frame, &H->Stream, VdcRk10Sample (P, 2u * S + 1u));
        }
      }
    }
  }

  VpaMd5Final (&H->Frame, Digest);
}

/* 收尾整段上下文，给出整段摘要。调用一次之后整段上下文不可再用。 */
static inline void
VdcHashStreamFinal (VDC_HASH *H, uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  VpaMd5Final (&H->Stream, Digest);
}

/* ---- 分块网格（-grid） ------------------------------------------------------------------------------------------ */

/* 一个平面按块切开，每块一个 16 位摘要，供电脑上与参照帧逐块比对、找出不符的位置（只作判读）。
   样值的字节与 VdcHashFrame 送进 MD5 的相同（8 位一字节；10 位为 10 位值的 16 位小端），块内按行、
   行内按列；摘要是这些字节的 32 位 FNV-1a 折成 16 位（高低两半异或）。亮度块边长从 4 起翻倍，直到
   列数 × 行数不超过 VDC_GRID_MAX_CELLS；色度块边长取亮度的一半，两种平面的格子一一对应。 */
#define VDC_GRID_MAX_CELLS 2048u

static inline uint32_t
VdcGridBlock (uint32_t Width, uint32_t Height)
{
  uint32_t B = 4u;

  while (B < 4096u && ((Width + B - 1u) / B) * ((Height + B - 1u) / B) > VDC_GRID_MAX_CELLS) {
    B *= 2u;
  }
  return B;
}

/* 第 Plane（0 亮度、1 U、2 V）平面 (X, Y) 处的样值。 */
static inline uint16_t
VdcGridSample (const VDC_FRAME *F, uint32_t Plane, uint32_t X, uint32_t Y)
{
  const uint8_t *Row = (Plane == 0u) ? (F->Luma + (size_t)Y * F->Stride) : (F->Chroma + (size_t)Y * F->Stride);
  uint32_t       S = (Plane == 0u) ? X : (2u * X + (Plane - 1u));

  if (VdcLayoutIsEightBit (F->Layout)) {
    return Row[S];
  }
  if (F->Layout == VDC_LAYOUT_P010) {
    return VdcP010Sample (Row, S);
  }
  return VdcRk10Sample (Row, S);
}

/* 一个平面的网格写成一行文本：每格 4 个十六进制字符，一行格子连写，行与行之间用 "/" 隔开。
   Blk 是这个平面的块边长。返回写出的字符数（不含结尾的 0）；Cap 不够时截断并返回 0。 */
static inline size_t
VdcGridLine (const VDC_FRAME *F, uint32_t Plane, uint32_t Blk, char *Out, size_t Cap)
{
  static const char Hex[] = "0123456789abcdef";
  uint32_t W = (Plane == 0u) ? F->Width : (F->Width + 1u) / 2u;
  uint32_t H = (Plane == 0u) ? F->Height : (F->Height + 1u) / 2u;
  uint32_t Ten = VdcLayoutIsEightBit (F->Layout) ? 0u : 1u;
  size_t   Len = 0u;
  uint32_t Y0;
  uint32_t X0;

  if (Cap == 0u || Blk == 0u) {
    return 0u;
  }
  Out[0] = '\0';
  for (Y0 = 0u; Y0 < H; Y0 += Blk) {
    if (Y0 != 0u) {
      if (Len + 1u >= Cap) {
        Out[0] = '\0';
        return 0u;
      }
      Out[Len++] = '/';
    }
    for (X0 = 0u; X0 < W; X0 += Blk) {
      uint32_t Hash = 2166136261u;
      uint32_t Y;
      uint32_t X;
      uint32_t Fold;

      for (Y = Y0; Y < Y0 + Blk && Y < H; Y++) {
        for (X = X0; X < X0 + Blk && X < W; X++) {
          uint16_t V = VdcGridSample (F, Plane, X, Y);

          Hash = (Hash ^ (uint32_t)(V & 0xFFu)) * 16777619u;
          if (Ten != 0u) {
            Hash = (Hash ^ (uint32_t)(V >> 8)) * 16777619u;
          }
        }
      }
      Fold = (Hash ^ (Hash >> 16)) & 0xFFFFu;
      if (Len + 4u >= Cap) {
        Out[0] = '\0';
        return 0u;
      }
      Out[Len++] = Hex[(Fold >> 12) & 0xFu];
      Out[Len++] = Hex[(Fold >> 8) & 0xFu];
      Out[Len++] = Hex[(Fold >> 4) & 0xFu];
      Out[Len++] = Hex[Fold & 0xFu];
    }
  }
  Out[Len] = '\0';
  return Len;
}

/* ---- 矩形样值（-rect） ------------------------------------------------------------------------------------------ */

/* 某个输出帧某个平面里的一块矩形，逐行写出样值原值，供电脑上与参照帧逐样值相减，看差异是落在块边
   （环路滤波一类）还是整块（预测、重建一类）。坐标与宽高按该平面的样值计（色度是亮度的一半）。
   宽不超过 VDC_RECT_MAX_W、高不超过 VDC_RECT_MAX_H，一条命令最多 VDC_RECT_MAX 块，限住输出行数。 */
#define VDC_RECT_MAX   8u
#define VDC_RECT_MAX_W 128u
#define VDC_RECT_MAX_H 256u

typedef struct {
  uint32_t Out;   /* 输出帧序号（从 0 起）；Dec 为 1 时是解码序号 */
  uint32_t Dec;   /* 1 = 按解码序号取（提交给硬件的帧，含不显示的参考帧），串前写 "d" */
  uint32_t Plane; /* 0 亮度、1 U、2 V */
  uint32_t X;
  uint32_t Y;
  uint32_t W;
  uint32_t H;
} VDC_SAMPLE_RECT;

/* 读一个不带符号的十进制数，读到 Stop 为止（Stop 为 0 时读到串尾）；没有数字、数字后不是 Stop、
   或超过 1000000 时返回 0。 */
static inline int
VdcRectNumber (const char **S, char Stop, uint32_t *Value)
{
  const char *P = *S;
  uint32_t    V = 0u;

  if (*P < '0' || *P > '9') {
    return 0;
  }
  while (*P >= '0' && *P <= '9') {
    V = V * 10u + (uint32_t)(*P - '0');
    if (V > 1000000u) {
      return 0;
    }
    P++;
  }
  if (*P != Stop) {
    return 0;
  }
  *Value = V;
  *S = (Stop != '\0') ? P + 1 : P;
  return 1;
}

/* "-rect" 的值："[d]<帧>:<y|u|v>:<x>,<y>,<宽>,<高>"：帧号前不带 d 是输出序号，带 d 是解码序号（不显示的参考帧
   也有）。宽高为 0 或超过上限时返回 0。 */
static inline int
VdcRectParse (const char *Spec, VDC_SAMPLE_RECT *R)
{
  const char *P = Spec;
  VDC_SAMPLE_RECT    T;

  if (Spec == NULL || R == NULL) {
    return 0;
  }
  memset (&T, 0, sizeof (T));
  if (P[0] == 'd') {
    T.Dec = 1u;
    P++;
  }
  if (VdcRectNumber (&P, ':', &T.Out) == 0) {
    return 0;
  }
  if (P[0] == 'y') {
    T.Plane = 0u;
  } else if (P[0] == 'u') {
    T.Plane = 1u;
  } else if (P[0] == 'v') {
    T.Plane = 2u;
  } else {
    return 0;
  }
  if (P[1] != ':') {
    return 0;
  }
  P += 2;
  if (VdcRectNumber (&P, ',', &T.X) == 0 || VdcRectNumber (&P, ',', &T.Y) == 0 || VdcRectNumber (&P, ',', &T.W) == 0 ||
      VdcRectNumber (&P, '\0', &T.H) == 0) {
    return 0;
  }
  if (T.W == 0u || T.H == 0u || T.W > VDC_RECT_MAX_W || T.H > VDC_RECT_MAX_H) {
    return 0;
  }
  *R = T;
  return 1;
}

/* 第 Plane 平面第 Y 行从 X 起的 W 个样值写成一行：每个样值三位十六进制（10 位也装得下），用一个空格隔开。
   超出平面的部分不写。返回写出的字符数；(X, Y) 在平面外、或 Cap 不够时返回 0。 */
static inline size_t
VdcRectLine (const VDC_FRAME *F, uint32_t Plane, uint32_t X, uint32_t Y, uint32_t W, char *Out, size_t Cap)
{
  static const char Hex[] = "0123456789abcdef";
  uint32_t PW = (Plane == 0u) ? F->Width : (F->Width + 1u) / 2u;
  uint32_t PH = (Plane == 0u) ? F->Height : (F->Height + 1u) / 2u;
  size_t   Len = 0u;
  uint32_t I;

  if (Cap == 0u) {
    return 0u;
  }
  Out[0] = '\0';
  if (X >= PW || Y >= PH || W == 0u) {
    return 0u;
  }
  if (W > PW - X) {
    W = PW - X;
  }
  if ((size_t)W * 4u > Cap) {
    return 0u;
  }
  for (I = 0u; I < W; I++) {
    uint16_t V = (uint16_t)(VdcGridSample (F, Plane, X + I, Y) & 0xFFFu);

    if (I != 0u) {
      Out[Len++] = ' ';
    }
    Out[Len++] = Hex[(V >> 8) & 0xFu];
    Out[Len++] = Hex[(V >> 4) & 0xFu];
    Out[Len++] = Hex[V & 0xFu];
  }
  Out[Len] = '\0';
  return Len;
}

/* ---- 期望 ------------------------------------------------------------------------------------------------------ */

/* 期望结构清成「两项参照都没有」。 */
static inline void
VdcExpectInit (VDC_EXPECT *E)
{
  memset (E, 0, sizeof (*E));
}

/* 读逐帧清单文本：行形与空行规则同 VpaMd5TextParse（摘要加文件名、摘要加星号加
   文件名、每行只有摘要）。原因码转成 VDC_ERR_TEXT 与 VDC_ERR_CAPACITY。 */
static inline int
VdcParseFrameList (const char *Text, size_t Bytes, VPA_MD5_ENTRY *Entries,
                   uint32_t Capacity, uint32_t *Count)
{
  int Rc = VpaMd5TextParse (Text, Bytes, Entries, Capacity, Count);

  if (Rc == VPA_ERR_MD5_TEXT) {
    return VDC_ERR_TEXT;
  }
  if (Rc == VPA_ERR_CAPACITY) {
    return VDC_ERR_CAPACITY;
  }
  return VDC_OK;
}

/* 数清单文本里的非空行。规则与 VpaMd5TextParse 跳过空行相同：按换行切开，去掉首尾的
   回车、空格与制表之后长度不为 0 的行算一条。一致性码流的帧数从几帧到数百帧，表按这个
   数分配，不设固定上限。 */
static inline size_t
VdcCountFrameLines (const char *Text, size_t Bytes)
{
  size_t Pos = 0u;
  size_t Lines = 0u;

  while (Pos < Bytes) {
    size_t End = Pos;
    size_t Line;
    size_t Len;

    while ((End < Bytes) && (Text[End] != '\n')) {
      End++;
    }
    Line = Pos;
    Len  = End - Line;
    Pos  = (End < Bytes) ? (End + 1u) : End;
    while ((Len != 0u) && ((Text[Line] == '\r') || (Text[Line] == ' ') || (Text[Line] == '\t'))) {
      Line++;
      Len--;
    }
    while ((Len != 0u) && ((Text[Line + Len - 1u] == '\r') || (Text[Line + Len - 1u] == ' ') ||
                           (Text[Line + Len - 1u] == '\t'))) {
      Len--;
    }
    if (Len != 0u) {
      Lines++;
    }
  }
  return Lines;
}

/* 读逐帧清单文本：先数非空行，按行数分配表，再按 VdcParseFrameList 的规则解析。成功时
   *Entries 是 malloc 得到的表（清单为空时为 NULL）、*Count 是条数，调用方用完以
   VdcFrameListFree 释放。失败时 *Entries 为 NULL、*Count 为 0，回 VDC_ERR_ALLOC 时
   Why 写 "cannot allocate <n> entries for <Path>"，回 VDC_ERR_TEXT 时由调用方写原因。 */
static inline int
VdcLoadFrameList (const char *Text, size_t Bytes, const char *Path, VPA_MD5_ENTRY **Entries,
                  uint32_t *Count, char *Why, size_t Cap)
{
  size_t         Lines = VdcCountFrameLines (Text, Bytes);
  VPA_MD5_ENTRY *Table = NULL;
  int            Rc;

  *Entries = NULL;
  *Count   = 0u;
  if (Lines != 0u) {
    Table = (VPA_MD5_ENTRY *)malloc (Lines * sizeof (Table[0]));
    if (Table == NULL) {
      snprintf (Why, Cap, "cannot allocate %u entries for %s", (unsigned)Lines, Path);
      return VDC_ERR_ALLOC;
    }
  }
  Rc = VdcParseFrameList (Text, Bytes, Table, (uint32_t)Lines, Count);
  if (Rc != VDC_OK) {
    free (Table);
    return Rc;
  }
  *Entries = Table;
  return VDC_OK;
}

/* 释放 VdcLoadFrameList 分配的表。 */
static inline void
VdcFrameListFree (const VPA_MD5_ENTRY *Entries)
{
  free ((void *)Entries);
}

/* 读整段摘要：去掉首尾空白（空格、制表、回车、换行）之后必须是 32 位十六进制，
   大小写都收，统一写成小写。长度不对时报 VDC_ERR_HEX_LEN、某一位不是十六进制时报
   VDC_ERR_HEX_CHAR；两种情况都把出错处在 Text 里的偏移（从 0 计）写进 Pos。 */
static inline int
VdcParseWholeDigest (const char *Text, size_t Bytes, VDC_DIGEST *Out, size_t *Pos)
{
  size_t Beg = 0u;
  size_t End = Bytes;
  size_t I;
  int    Hi;
  int    Lo;

  if (Pos != NULL) {
    *Pos = 0u;
  }
  while ((Beg < End) && ((Text[Beg] == ' ') || (Text[Beg] == '\t') ||
                         (Text[Beg] == '\r') || (Text[Beg] == '\n'))) {
    Beg++;
  }
  while ((End > Beg) && ((Text[End - 1u] == ' ') || (Text[End - 1u] == '\t') ||
                         (Text[End - 1u] == '\r') || (Text[End - 1u] == '\n'))) {
    End--;
  }
  if ((End - Beg) != 2u * VPA_MD5_DIGEST_BYTES) {
    if (Pos != NULL) {
      *Pos = Beg;
    }
    return VDC_ERR_HEX_LEN;
  }
  for (I = 0u; I < VPA_MD5_DIGEST_BYTES; I++) {
    Hi = VpaHexValue (Text[Beg + 2u * I]);
    Lo = VpaHexValue (Text[Beg + 2u * I + 1u]);
    if (Hi < 0) {
      if (Pos != NULL) {
        *Pos = Beg + 2u * I;
      }
      return VDC_ERR_HEX_CHAR;
    }
    if (Lo < 0) {
      if (Pos != NULL) {
        *Pos = Beg + 2u * I + 1u;
      }
      return VDC_ERR_HEX_CHAR;
    }
    Out->Digest[I] = (uint8_t)((Hi << 4) | Lo);
  }
  VpaMd5Hex (Out->Digest, Out->Hex);
  return VDC_OK;
}

/* ---- 对照 ------------------------------------------------------------------------------------------------------ */

/* 开始对照：清结论，记下期望帧数，两项参照的有无各记 -1（没有）或 1（有）。 */
static inline void
VdcVerdictBegin (VDC_VERDICT *V, const VDC_EXPECT *E)
{
  memset (V, 0, sizeof (*V));
  V->FirstBad        = VDC_NO_INDEX;
  V->FirstBadInWhole = VDC_NO_INDEX;
  V->ExpectedFrames  = ((E != NULL) && (E->HasList != 0)) ? E->Count : 0u;
  V->FramesMatch     = ((E != NULL) && (E->HasList != 0)) ? 1 : -1;
  V->WholeMatches    = ((E != NULL) && (E->HasWhole != 0)) ? 1 : -1;
}

/* 送入一帧的摘要，按输出次序每帧调一次。这一帧与期望表同序号的一项不同、或输出帧
   比期望表多时记第一张错帧，并把这张帧的摘要在期望表里第一次出现的序号记作次序
   线索（只作提示，不改判定）。 */
static inline void
VdcVerdictFrame (VDC_VERDICT *V, const VDC_EXPECT *E, const uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  char     Hex[VPA_MD5_HEX_BYTES];
  uint32_t Index = V->OutputFrames;
  uint32_t I;

  V->OutputFrames++;
  if ((E == NULL) || (E->HasList == 0)) {
    return;
  }
  VpaMd5Hex (Digest, Hex);
  if ((Index < E->Count) && (strcmp (E->Entries[Index].Hex, Hex) == 0)) {
    return;
  }
  V->FramesMatch = 0;
  if (V->FirstBad != VDC_NO_INDEX) {
    return;
  }
  V->FirstBad = Index;
  for (I = 0u; I < E->Count; I++) {
    if (strcmp (E->Entries[I].Hex, Hex) == 0) {
      V->FirstBadInWhole = I;
      break;
    }
  }
}

/* 结束对照：写出整段算得的摘要，帧数与清单条数不同也算不符，整段摘要与期望不同
   记 WholeMatches 为 0。 */
static inline void
VdcVerdictEnd (VDC_VERDICT *V, const VDC_EXPECT *E, const uint8_t StreamDigest[VPA_MD5_DIGEST_BYTES])
{
  VpaMd5Hex (StreamDigest, V->WholeHex);
  if ((E != NULL) && (E->HasList != 0) && (V->OutputFrames != E->Count)) {
    V->FramesMatch = 0;
  }
  if ((E != NULL) && (E->HasWhole != 0)) {
    V->WholeMatches = (memcmp (E->Whole.Digest, StreamDigest, VPA_MD5_DIGEST_BYTES) == 0) ? 1 : 0;
  }
}

/* 对照的结论：1 = 全部相符（pass），0 = 有不符（fail），-1 = 一项参照都没有
   （decoded）。调用方按它写 CONF 行的 result 字段。 */
static inline int
VdcVerdictResult (const VDC_VERDICT *V)
{
  if ((V->FramesMatch == 0) || (V->WholeMatches == 0)) {
    return 0;
  }
  if ((V->FramesMatch == 1) || (V->WholeMatches == 1)) {
    return 1;
  }
  return -1;
}

/* ---- 容器与段名 ------------------------------------------------------------------------------------------------ */

enum {
  VDC_CONTAINER_UNKNOWN = 0,
  VDC_CONTAINER_IVF     = 1, /* 开头 DKIF */
  VDC_CONTAINER_WEBM    = 2, /* 开头 1A 45 DF A3（EBML 头） */
  VDC_CONTAINER_ANNEXB  = 3, /* 前 64 字节内有 00 00 01 起始码 */
  VDC_CONTAINER_JPEG    = 4  /* 开头 FF D8（SOI） */
};

/* 按内容认容器：开头四字节 DKIF 为 IVF（fourcc 另由调用方按格式核），开头
   1A 45 DF A3 为 WebM，开头 FF D8 为 JPEG（T.81 的 SOI 标记），前 64 字节内出现
   00 00 01 起始码（三个字节都落在这 64 字节之内）为 Annex B。其余认不出。
   JPEG 先判：一幅图的量化表或熵编码段里可能出现 00 00 01，先认 SOI 才不会把它当成
   Annex B。 */
static inline int
VdcSniffContainer (const uint8_t *Data, size_t Bytes)
{
  size_t Limit;
  size_t I;

  if ((Bytes >= 4u) && (memcmp (Data, "DKIF", 4u) == 0)) {
    return VDC_CONTAINER_IVF;
  }
  if ((Bytes >= 4u) && (Data[0] == 0x1Au) && (Data[1] == 0x45u) &&
      (Data[2] == 0xDFu) && (Data[3] == 0xA3u)) {
    return VDC_CONTAINER_WEBM;
  }
  if ((Bytes >= 2u) && (Data[0] == 0xFFu) && (Data[1] == 0xD8u)) {
    return VDC_CONTAINER_JPEG;
  }
  Limit = (Bytes < 64u) ? Bytes : 64u;
  for (I = 0u; I + 3u <= Limit; I++) {
    if ((Data[I] == 0u) && (Data[I + 1u] == 0u) && (Data[I + 2u] == 1u)) {
      return VDC_CONTAINER_ANNEXB;
    }
  }
  return VDC_CONTAINER_UNKNOWN;
}

/* 容器名，写原因行用。 */
static inline const char *
VdcContainerName (int Container)
{
  if (Container == VDC_CONTAINER_IVF) {
    return "ivf";
  }
  if (Container == VDC_CONTAINER_WEBM) {
    return "webm";
  }
  if (Container == VDC_CONTAINER_ANNEXB) {
    return "annexb";
  }
  if (Container == VDC_CONTAINER_JPEG) {
    return "jpeg";
  }
  return "unknown";
}

/* 段名取文件名去掉扩展名：先取最后一个目录分隔符之后的部分，再截到最后一个点。
   与探针的 -av1 -file 取段名的做法相同。Cap 是输出缓冲的字节数（含结尾的 0）。 */
static inline void
VdcSegmentName (const char *Path, char *Name, size_t Cap)
{
  const char *Base = Path;
  const char *Slash;
  char       *Dot;

  if ((Path == NULL) || (Name == NULL) || (Cap == 0u)) {
    return;
  }
  Slash = strrchr (Path, '\\');
  if (Slash != NULL) {
    Base = Slash + 1;
  }
  Slash = strrchr (Path, '/');
  if ((Slash != NULL) && (Slash >= Base)) {
    Base = Slash + 1;
  }
  snprintf (Name, Cap, "%s", Base);
  Dot = strrchr (Name, '.');
  if (Dot != NULL) {
    *Dot = '\0';
  }
}

#endif /* VDECPROBE_CONF_H */
