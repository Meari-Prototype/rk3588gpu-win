/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_jpege.h：编码探针 JPEG 各组的纯逻辑。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 用途：VEPU121 的 JPEG 编码各组（-jpege、-jpegemc、-jdump 与 -selftest 的两项）共用的纯函数：
 *   - 六种输入（venc_jpeg.h 的 VENC_JPEG_IN_*）的源图样写法（VpjFillSource）：图样 A、B 的第 0 帧
 *     按各输入的字节次序写进输入缓冲；宽与高的对齐填充区（行距补齐的右侧列与 align16 的底部行）
 *     按边缘复制填写，不论硬件读不读填充区，编出的图相同；
 *   - 参照平面（VpjRefPlanes）：四种 YUV 输入的参照就是图样的 Y、Cb、Cr 三个平面（4:2:2 两种输入
 *     的源里每两行用同一行色度，硬件怎样纵向降采样都得到同一组 4:2:0 色度）；两种 RGB 输入的亮度
 *     参照由探针写进去的 RGB 按硬件的系数算回，另给交换 R、B 的亮度参照，供"R、B 互换"的判定用；
 *     RGB 的色度参照只作 INFO 打印，不判下限；
 *   - 平面旋转（VpjRotate）：旋转用例把参照平面转到编码方向，另按反方向转一份认出方向反了；
 *   - PSNR 下限（VpjFloor）：取"理想浮点 JPEG 的每平面 PSNR 减 1 dB、上限 45 dB"；RGB 输入的亮度
 *     再减 VPJ_RGB_MARGIN；表里没有的组合返回负数，调用方按 FAIL 写"no PSNR floor"；
 *   - 标记结构核对（VpjMarkers，T.81 附录 B）与一段硬件输出的段尾核对（VpjPartTail）：两处推断
 *     （末段的 EOI 由硬件写；长度精确到字节、段末 RST 落在字节边界）的判读都在这两个函数里；
 *   - -jpege 组的用例表（VpjJpegeCaseCount、VpjJpegeCase、VpjCaseName）与输入布局（VpjCaseLayout）。
 *
 * 约束：纯函数（不调系统接口、不分配内存、不写日志、没有全局可写状态），由 vencprobe.c 与
 * vencprobe_test.c 包含，本文件不单独编译。输入格式号直接取寄存器库 venc_jpeg.h 的 VENC_JPEG_IN_*
 * （build-tests.ps1 给两个消费者都加了 src\rockchip\venc 的包含路径），本文件不另定义同义的常量；
 * "末段 EOI 由硬件写"的推断由调用方把库的 VENC_JPEG_HW_WRITES_EOI 传进 VpjPartTail 的 HwEoi 入参，
 * 旋转方向只体现在用例表的 Rot 字段，本文件不写死 0x06、FF D9 的来源或旋转字段的取值。
 *
 * 源图样沿用 vencprobe_core.h 的图样 A、B 的第 0 帧（VpcLuma、VpcChromaU、VpcChromaV），坐标与
 * 取值口径同 VpcFillFrame。所有函数以 /W4 /WX 编译，写成 static inline 以免未用到时报未使用函数。
 */

#ifndef VENCPROBE_JPEGE_H
#define VENCPROBE_JPEGE_H

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "vencprobe_core.h"
#include "venc_jpeg.h"

/* ---- 常量 -------------------------------------------------------------------------------------------------------- */

/*
 * PSNR 下限的上限。图样 A 的理想值在 49.6～68.9 dB（色度是常数，理想值为"相同"），硬件的整数变换
 * 与解码器的舍入差 1 个码值就低几 dB；45 dB 相当于均方差约 2，仍远高于段错位、平面接错、R 与 B
 * 互换一类错误（低于 25 dB）。
 */
#define VPJ_PSNR_CAP    45.0

/* RGB 输入的亮度下限在同等尺寸的 YUV 下限上再减的余量：硬件 RGB 转 YCbCr 的舍入方式没有参考。 */
#define VPJ_RGB_MARGIN  1.0

/* -jpege 的用例数：96 个编码用例（图样 × 尺寸 × Q × 六种输入）加两个旋转用例。 */
#define VPJ_CASE_COUNT  98u

/* ---- 类型 -------------------------------------------------------------------------------------------------------- */

/* -jpege 的一个用例。Width 与 Height 是输入方向的尺寸（旋转由硬件做，编码方向的宽高互换）。 */
typedef struct {
  uint32_t Pattern;                    /* vencprobe_core.h 的 VPC_PATTERN_A / VPC_PATTERN_B */
  uint32_t Width;                      /* 输入方向的宽 */
  uint32_t Height;                     /* 输入方向的高 */
  uint32_t Q;                          /* 质量 */
  uint32_t Input;                      /* 输入格式，VENC_JPEG_IN_* */
  uint32_t Rot;                        /* 0、90、270 */
} VPJ_CASE;

/* 一个用例的输入布局：行距、两个平面偏移与输入缓冲的总字节数。 */
typedef struct {
  uint32_t Stride;                     /* 输入行距（字节） */
  uint32_t Plane1Offset;               /* NV12 的色度平面、I420 的 Cb 平面；单平面格式为 0 */
  uint32_t Plane2Offset;               /* I420 的 Cr 平面；其余格式为 0 */
  uint32_t Bytes;                      /* 输入缓冲总长 */
} VPJ_LAYOUT;

/* 一张完整 JPEG 的标记结构核对结果。Ok 为 0 时 Why 写出第一处不符（标记、期望与偏移）。 */
typedef struct {
  int      Ok;                         /* 1 = 结构合格 */
  char     Why[160];                   /* 不合格的原因；合格时为空串 */
  uint32_t W;                          /* SOF0 记下的宽 */
  uint32_t H;                          /* SOF0 记下的高 */
  uint32_t Dri;                        /* DRI 段的 Ri；没有 DRI 段为 0 */
  uint32_t Rst;                        /* 熵编码段里 RST 的个数 */
  uint32_t Fill;                       /* FF FF 填充字节的个数 */
  uint32_t App0;                       /* 有 APP0 段为 1 */
  size_t   EoiAt;                      /* EOI 标记（FF）的偏移；没有 EOI 为 0 */
} VPJ_MARKERS;

/* ---- 小工具 ------------------------------------------------------------------------------------------------------ */

static inline uint32_t
VpjAlign (uint32_t V, uint32_t A)
{
  return (V + A - 1u) / A * A;
}

static inline uint32_t
VpjAlign16 (uint32_t V)
{
  return (V + 15u) & ~15u;
}

/* 每像素字节数（行距按它算）：NV12 与 I420 为 1，YUY2 与 UYVY 为 2，BGRA 与 RGBA 为 4。 */
static inline uint32_t
VpjBpp (uint32_t Input)
{
  static const uint32_t k_bpp[6] = { 1u, 1u, 2u, 2u, 4u, 4u };

  return (Input < 6u) ? k_bpp[Input] : 0u;
}

static inline uint8_t
VpjClip8 (double V)
{
  if (V < 0.0) {
    return 0u;
  }
  if (V > 255.0) {
    return 255u;
  }
  return (uint8_t)V;
}

/*
 * 图样色度（Y、Cb、Cr）换回 RGB 的写入值：BT.601 全范围的逆变换（JFIF），各取 floor(v + 0.5)
 * 再截到 0～255。Cb、Cr 由调用方按像素所在 2×2 块传入。
 */
static inline void
VpjRgbFromYcc (uint32_t Yv, uint32_t Cb, uint32_t Cr, uint8_t *R, uint8_t *G, uint8_t *B)
{
  double Fy  = (double)Yv;
  double Fcb = (double)Cb - 128.0;
  double Fcr = (double)Cr - 128.0;

  *R = VpjClip8 (floor (Fy + 1.402 * Fcr + 0.5));
  *G = VpjClip8 (floor (Fy - 0.344136 * Fcb - 0.714136 * Fcr + 0.5));
  *B = VpjClip8 (floor (Fy + 1.772 * Fcb + 0.5));
}

/* 图样一个像素的 RGB 写入值：亮度取 (x, y)，色度取所在 2×2 块的图样色度。 */
static inline void
VpjRgbOfPixel (uint32_t Pattern, uint32_t Width, uint32_t Height, uint32_t X, uint32_t Y,
               uint8_t *R, uint8_t *G, uint8_t *B)
{
  uint8_t Yv  = VpcLuma (Pattern, X, Y, Width, Height, 0u);
  uint8_t Cbv = VpcChromaU (Pattern, X / 2u, Y / 2u, Width, 0u);
  uint8_t Crv = VpcChromaV (Pattern, X / 2u, Y / 2u, Width, 0u);

  VpjRgbFromYcc (Yv, Cbv, Crv, R, G, B);
}

/*
 * RGB 写入值算回亮度参照，用硬件的转换系数 A、B、C = 19589、38443、7504（venc_jpeg_img 写进
 * 0x17C、0x180 的同一组）：Yref = (19589 R + 38443 G + 7504 B + 32768) >> 16。
 */
static inline uint32_t
VpjYrefOfRgb (uint32_t R, uint32_t G, uint32_t B)
{
  return (19589u * R + 38443u * G + 7504u * B + 32768u) >> 16;
}

/* 交换 R、B 的亮度参照：同一式中 R、B 对调，用于认出硬件把两种 RGB 输入的掩码写反。 */
static inline uint32_t
VpjYrefOfRgbSwap (uint32_t R, uint32_t G, uint32_t B)
{
  return (19589u * B + 38443u * G + 7504u * R + 32768u) >> 16;
}

/*
 * RGB 写入值算回色度参照（只作 INFO，不判下限）：Cb = 128 + (37008 (B − Yref)) / 65536、
 * Cr = 128 + (46740 (R − Yref)) / 65536（硬件的系数 E、F），四舍五入、截到 0～255；调用方再按
 * 2×2 求平均。
 */
static inline void
VpjChromaOfRgb (uint32_t R, uint32_t B, uint32_t Yref, uint8_t *CbOut, uint8_t *CrOut)
{
  double Cb = 128.0 + (37008.0 * ((double)B - (double)Yref)) / 65536.0;
  double Cr = 128.0 + (46740.0 * ((double)R - (double)Yref)) / 65536.0;

  *CbOut = VpjClip8 (floor (Cb + 0.5));
  *CrOut = VpjClip8 (floor (Cr + 0.5));
}

/* RGB 输入为 1：BGRA 与 RGBA 两种。 */
static inline int
VpjInputIsRgb (uint32_t Input)
{
  return (Input == VENC_JPEG_IN_BGRA) || (Input == VENC_JPEG_IN_RGBA);
}

/* ---- 用例布局 ---------------------------------------------------------------------------------------------------- */

/*
 * 一个用例的输入布局：行距取 align(Width × Bpp, 256) 字节，平面偏移取 Stride × align16(Height)
 * （I420 的 Cr 再加 (Stride / 2) × align16(Height) / 2）。这组取法满足 venc_jpeg_plan 对行距与
 * 平面偏移的全部规则（对齐、下限、16 位行长寄存器），且缓冲恰好盖住硬件按 16 行宏块读的对齐区。
 * 单平面格式没有平面偏移，Bytes 是行距 × align16(Height)；NV12 加半高的色度平面，I420 加两个
 * 半高、半行距的色度平面。Input 超出六种取值时全部写 0（venc_jpeg_plan 会按格式拒绝）。
 */
static inline void
VpjCaseLayout (uint32_t Width, uint32_t Height, uint32_t Input, VPJ_LAYOUT *Out)
{
  uint32_t A16 = VpjAlign16 (Height);

  Out->Stride       = VpjAlign (Width * VpjBpp (Input), 256u);
  Out->Plane1Offset = 0u;
  Out->Plane2Offset = 0u;
  if ((Input == VENC_JPEG_IN_NV12) || (Input == VENC_JPEG_IN_I420)) {
    Out->Plane1Offset = Out->Stride * A16;
    if (Input == VENC_JPEG_IN_I420) {
      Out->Plane2Offset = Out->Plane1Offset + (Out->Stride / 2u) * (A16 / 2u);
      Out->Bytes        = Out->Plane2Offset + (Out->Stride / 2u) * (A16 / 2u);
    } else {
      Out->Bytes = Out->Plane1Offset + Out->Stride * (A16 / 2u);
    }
    return;
  }
  Out->Bytes = Out->Stride * A16;
}

/* ---- 源图样 ------------------------------------------------------------------------------------------------------ */

/*
 * 亮度平面（NV12 与 I420 共用）：内容 [0,Width) × [0,Height)，行距填充复制最后一列，
 * align16 的底部填充行复制最后一行。
 */
static inline void
VpjFillLuma (uint32_t Pattern, uint32_t Width, uint32_t Height, uint32_t Stride, uint8_t *Plane)
{
  uint32_t x;
  uint32_t y;

  for (y = 0; y < Height; y++) {
    uint8_t *Row = Plane + (size_t)y * Stride;

    for (x = 0; x < Width; x++) {
      Row[x] = VpcLuma (Pattern, x, y, Width, Height, 0u);
    }
    for (x = Width; x < Stride; x++) {
      Row[x] = Row[Width - 1u];
    }
  }
  for (y = Height; y < VpjAlign16 (Height); y++) {
    memcpy (Plane + (size_t)y * Stride, Plane + (size_t)(Height - 1u) * Stride, Stride);
  }
}

/*
 * 按输入格式把图样第 0 帧写进 Buf（布局由 VpjCaseLayout 算出）。六种输入的写法：
 *   NV12  亮度 Height 行；Plane1Offset 起 Height/2 行 Cb、Cr 交织；
 *   I420  亮度；Plane1Offset 起 Cb、Plane2Offset 起 Cr，各 Height/2 行，行距 Stride/2；
 *   YUY2  每两像素 Y(x,y), Cb(x/2,y/2), Y(x+1,y), Cr(x/2,y/2)；
 *   UYVY  同一组色度按 Cb, Y(x,y), Cr, Y(x+1,y)；
 *   BGRA  每像素 B, G, R, 255；RGBA 每像素 R, G, B, 255。
 * Width 与 Height 须为偶数且不小于 2（图样函数的坐标口径同 VpcFillFrame）。填充区按边缘复制：
 * 行距填充复制最后一个像素（交织色度复制最后一组），底部行复制最后一行。
 */
static inline void
VpjFillSource (uint32_t Pattern, uint32_t Width, uint32_t Height, uint32_t Input,
               const VPJ_LAYOUT *L, uint8_t *Buf)
{
  uint32_t A16    = VpjAlign16 (Height);
  uint32_t Crows  = A16 / 2u;
  uint32_t Stride = L->Stride;
  uint32_t x;
  uint32_t y;

  if ((Input == VENC_JPEG_IN_NV12) || (Input == VENC_JPEG_IN_I420)) {
    VpjFillLuma (Pattern, Width, Height, Stride, Buf);
    if (Input == VENC_JPEG_IN_NV12) {
      uint8_t *Chroma = Buf + L->Plane1Offset;

      for (y = 0; y < Height / 2u; y++) {
        uint8_t *Row = Chroma + (size_t)y * Stride;

        for (x = 0; x < Width / 2u; x++) {
          Row[2u * x]      = VpcChromaU (Pattern, x, y, Width, 0u);
          Row[2u * x + 1u] = VpcChromaV (Pattern, x, y, Width, 0u);
        }
        for (x = Width; x < Stride; x++) {
          Row[x] = Row[Width - 2u + ((x - Width) & 1u)];
        }
      }
      for (y = Height / 2u; y < Crows; y++) {
        memcpy (Chroma + (size_t)y * Stride, Chroma + (size_t)(Height / 2u - 1u) * Stride, Stride);
      }
      return;
    }
    {
      uint8_t *Planes[2];
      uint32_t p;

      Planes[0] = Buf + L->Plane1Offset;
      Planes[1] = Buf + L->Plane2Offset;
      for (p = 0; p < 2u; p++) {
        for (y = 0; y < Height / 2u; y++) {
          uint8_t *Row = Planes[p] + (size_t)y * (Stride / 2u);

          for (x = 0; x < Width / 2u; x++) {
            Row[x] = (p == 0u) ? VpcChromaU (Pattern, x, y, Width, 0u)
                               : VpcChromaV (Pattern, x, y, Width, 0u);
          }
          for (x = Width / 2u; x < Stride / 2u; x++) {
            Row[x] = Row[Width / 2u - 1u];
          }
        }
        for (y = Height / 2u; y < Crows; y++) {
          memcpy (Planes[p] + (size_t)y * (Stride / 2u),
                  Planes[p] + (size_t)(Height / 2u - 1u) * (Stride / 2u), Stride / 2u);
        }
      }
    }
    return;
  }
  if ((Input == VENC_JPEG_IN_YUY2) || (Input == VENC_JPEG_IN_UYVY)) {
    int Yuy2 = (Input == VENC_JPEG_IN_YUY2);

    for (y = 0; y < Height; y++) {
      uint8_t *Row = Buf + (size_t)y * Stride;

      for (x = 0; x < Width / 2u; x++) {
        uint8_t Y0 = VpcLuma (Pattern, 2u * x, y, Width, Height, 0u);
        uint8_t Y1 = VpcLuma (Pattern, 2u * x + 1u, y, Width, Height, 0u);
        uint8_t Cb = VpcChromaU (Pattern, x, y / 2u, Width, 0u);
        uint8_t Cr = VpcChromaV (Pattern, x, y / 2u, Width, 0u);

        if (Yuy2) {
          Row[4u * x]      = Y0;
          Row[4u * x + 1u] = Cb;
          Row[4u * x + 2u] = Y1;
          Row[4u * x + 3u] = Cr;
        } else {
          Row[4u * x]      = Cb;
          Row[4u * x + 1u] = Y0;
          Row[4u * x + 2u] = Cr;
          Row[4u * x + 3u] = Y1;
        }
      }
      /* 行距填充：亮度复制最后一个像素，色度按字节对里的位置复制最后一组色度。 */
      for (x = Width; x < Stride / 2u; x++) {
        if (Yuy2) {
          Row[2u * x]      = Row[2u * Width - 2u];
          Row[2u * x + 1u] = Row[2u * Width - ((x & 1u) ? 1u : 3u)];
        } else {
          Row[2u * x]      = Row[2u * Width - ((x & 1u) ? 2u : 4u)];
          Row[2u * x + 1u] = Row[2u * Width - 1u];
        }
      }
    }
    for (y = Height; y < A16; y++) {
      memcpy (Buf + (size_t)y * Stride, Buf + (size_t)(Height - 1u) * Stride, Stride);
    }
    return;
  }
  if (VpjInputIsRgb (Input)) {
    for (y = 0; y < Height; y++) {
      uint8_t *Row = Buf + (size_t)y * Stride;

      for (x = 0; x < Width; x++) {
        uint8_t R;
        uint8_t G;
        uint8_t B;

        VpjRgbOfPixel (Pattern, Width, Height, x, y, &R, &G, &B);
        if (Input == VENC_JPEG_IN_BGRA) {
          Row[4u * x]      = B;
          Row[4u * x + 1u] = G;
          Row[4u * x + 2u] = R;
        } else {
          Row[4u * x]      = R;
          Row[4u * x + 1u] = G;
          Row[4u * x + 2u] = B;
        }
        Row[4u * x + 3u] = 0xFFu;
      }
      for (x = Width; x < Stride / 4u; x++) {
        memcpy (Row + 4u * x, Row + 4u * (Width - 1u), 4u);
      }
    }
    for (y = Height; y < A16; y++) {
      memcpy (Buf + (size_t)y * Stride, Buf + (size_t)(Height - 1u) * Stride, Stride);
    }
  }
}

/* ---- 参照平面与旋转 ---------------------------------------------------------------------------------------------- */

/*
 * 参照的 Y、Cb、Cr 三个平面（各自行距等于自己的宽度，4:2:0：色度是 ceil(W/2) × ceil(H/2)）。
 * 四种 YUV 输入直接取图样（第 0 帧）；两种 RGB 输入的亮度取写入 RGB 的 Yref，YSwapRB 非空时另写
 * 交换 R、B 的亮度参照（RGB 输入之外不写）；色度参照逐像素算出后按 2×2 平均（四舍五入），
 * 只作 INFO 不判下限。
 */
static inline void
VpjRefPlanes (uint32_t Pattern, uint32_t Width, uint32_t Height, uint32_t Input,
              uint8_t *Y, uint8_t *Cb, uint8_t *Cr, uint8_t *YSwapRB)
{
  uint32_t Cw = (Width + 1u) / 2u;
  uint32_t Ch = (Height + 1u) / 2u;
  uint32_t x;
  uint32_t y;

  if (VpjInputIsRgb (Input)) {
    for (y = 0; y < Height; y++) {
      for (x = 0; x < Width; x++) {
        uint8_t  R;
        uint8_t  G;
        uint8_t  B;
        uint32_t Yref;

        VpjRgbOfPixel (Pattern, Width, Height, x, y, &R, &G, &B);
        Yref                   = VpjYrefOfRgb (R, G, B);
        Y[(size_t)y * Width + x] = (uint8_t)Yref;
        if (YSwapRB != NULL) {
          YSwapRB[(size_t)y * Width + x] = (uint8_t)VpjYrefOfRgbSwap (R, G, B);
        }
      }
    }
    if ((Cb != NULL) && (Cr != NULL)) {
      uint32_t cx;
      uint32_t cy;

      for (cy = 0; cy < Ch; cy++) {
        for (cx = 0; cx < Cw; cx++) {
          uint32_t SumCb = 0u;
          uint32_t SumCr = 0u;
          uint32_t N     = 0u;
          uint32_t Dy;
          uint32_t Dx;

          for (Dy = 0; Dy < 2u; Dy++) {
            for (Dx = 0; Dx < 2u; Dx++) {
              uint32_t Px = 2u * cx + Dx;
              uint32_t Py = 2u * cy + Dy;
              uint8_t  R;
              uint8_t  G;
              uint8_t  B;
              uint8_t  CbP;
              uint8_t  CrP;
              uint32_t Yref;

              if ((Px >= Width) || (Py >= Height)) {
                continue;
              }
              VpjRgbOfPixel (Pattern, Width, Height, Px, Py, &R, &G, &B);
              Yref = VpjYrefOfRgb (R, G, B);
              VpjChromaOfRgb (R, B, Yref, &CbP, &CrP);
              SumCb += CbP;
              SumCr += CrP;
              N++;
            }
          }
          if (N > 0u) {
            Cb[(size_t)cy * Cw + cx] = VpjClip8 (floor ((double)SumCb / (double)N + 0.5));
            Cr[(size_t)cy * Cw + cx] = VpjClip8 (floor ((double)SumCr / (double)N + 0.5));
          }
        }
      }
    }
    return;
  }
  for (y = 0; y < Height; y++) {
    for (x = 0; x < Width; x++) {
      Y[(size_t)y * Width + x] = VpcLuma (Pattern, x, y, Width, Height, 0u);
    }
  }
  {
    uint32_t cx;
    uint32_t cy;

    for (cy = 0; cy < Ch; cy++) {
      for (cx = 0; cx < Cw; cx++) {
        Cb[(size_t)cy * Cw + cx] = VpcChromaU (Pattern, cx, cy, Width, 0u);
        Cr[(size_t)cy * Cw + cx] = VpcChromaV (Pattern, cx, cy, Width, 0u);
      }
    }
  }
}

/*
 * 一个平面转 90°：宽 w、高 h 的源平（行距 w）转到宽 h、高 w 的目的平（行距 h）。顺时针
 * dst[y'][x'] = src[h − 1 − x'][y']，逆时针 dst[y'][x'] = src[x'][w − 1 − y']。Clockwise 为 0
 * 表示逆时针。
 */
static inline void
VpjRotate (const uint8_t *Src, uint32_t W, uint32_t H, int Clockwise, uint8_t *Dst)
{
  uint32_t x;
  uint32_t y;

  for (y = 0; y < W; y++) {
    for (x = 0; x < H; x++) {
      if (Clockwise) {
        Dst[(size_t)y * H + x] = Src[(size_t)(H - 1u - x) * W + y];
      } else {
        Dst[(size_t)y * H + x] = Src[(size_t)x * W + (W - 1u - y)];
      }
    }
  }
}

/* ---- PSNR 下限 --------------------------------------------------------------------------------------------------- */

/*
 * 图样 B 各组合的下限（"理想浮点 JPEG 的每平面 PSNR 减 1 dB、向下取到 0.1"），Y、Cb、Cr 三列。
 * 图样 A 全部组合取上限 VPJ_PSNR_CAP；理想值见 docs/video/testing/vencprobe/design.md。
 */
static const struct {
  uint32_t Width;
  uint32_t Height;
  uint32_t Q;
  double   Floor[3];
} k_vpjFloorB[] = {
  { 640u,  480u,  50u, { 21.9, 19.5, 19.5 } },
  { 640u,  480u,  90u, { 35.4, 32.8, 32.8 } },
  { 1280u, 720u,  50u, { 21.9, 19.5, 19.5 } },
  { 1280u, 720u,  90u, { 35.4, 32.8, 32.8 } },
  { 1916u, 1076u, 50u, { 21.9, 19.5, 19.5 } },
  { 1916u, 1076u, 90u, { 35.4, 32.8, 32.8 } },
  { 96u,   32u,   50u, { 22.1, 20.3, 19.7 } },
  { 96u,   32u,   90u, { 35.4, 33.0, 33.0 } },
  { 1920u, 1080u, 90u, { 35.4, 32.8, 32.8 } },
  { 3840u, 2160u, 90u, { 35.4, 32.8, 32.8 } },
  { 136u,  72u,   90u, { 35.3, 32.7, 32.8 } }
};

/*
 * 一个平面的 PSNR 下限。Plane 取 0（Y）、1（Cb）、2（Cr）；Rgb 非 0 表示 RGB 输入（BGRA、RGBA）：
 * 亮度取同等尺寸的 YUV 下限再减 VPJ_RGB_MARGIN，色度没有参考、不判。没有表项时返回负数
 * （调用方按 FAIL 写"no PSNR floor"）。
 */
static inline double
VpjFloor (uint32_t Pattern, uint32_t Width, uint32_t Height, uint32_t Q, uint32_t Plane, int Rgb)
{
  size_t i;

  if (Plane > 2u) {
    return -1.0;
  }
  if (Pattern == VPC_PATTERN_A) {
    if (Rgb && (Plane != 0u)) {
      return -1.0;
    }
    return Rgb ? (VPJ_PSNR_CAP - VPJ_RGB_MARGIN) : VPJ_PSNR_CAP;
  }
  if (Pattern != VPC_PATTERN_B) {
    return -1.0;
  }
  for (i = 0; i < sizeof (k_vpjFloorB) / sizeof (k_vpjFloorB[0]); i++) {
    if ((k_vpjFloorB[i].Width == Width) && (k_vpjFloorB[i].Height == Height) &&
        (k_vpjFloorB[i].Q == Q)) {
      if (Rgb) {
        if (Plane != 0u) {
          return -1.0;
        }
        return k_vpjFloorB[i].Floor[0] - VPJ_RGB_MARGIN;
      }
      return k_vpjFloorB[i].Floor[Plane];
    }
  }
  return -1.0;
}

/*
 * 判定的平面是否全部不低于下限（下限按输入方向的尺寸与质量取）。先把三个平面的 Floor[0..2] 全部填完
 * （Rgb 非 0 时后两个平面由 VpjFloor 填为 -1.0；Rgb 为 0 时填齐三个平面的下限，避免平面 0 低于下限时后两个平面留下
 * 未填的 -1.0），再核对待判平面（Rgb 非 0 时仅平面 0，否则全部三个平面）。待判平面的 Floor 为负数（表里没有该组合）
 * 时 *NoFloor 置 1 并返回 0；待判平面的 Psnr 低于 Floor 时返回 0；全部不低于下限时返回 1。
 */
static inline int
VpjPsnrOk (uint32_t Pattern, uint32_t W, uint32_t H, uint32_t Q, int Rgb, const double Psnr[3],
           double Floor[3], int *NoFloor)
{
  uint32_t I;
  uint32_t To   = Rgb ? 1u : 3u;
  int      Pass = 1;

  *NoFloor = 0;
  for (I = 0u; I < 3u; I++) {
    Floor[I] = VpjFloor (Pattern, W, H, Q, I, Rgb);
  }
  for (I = 0u; I < To; I++) {
    if (Floor[I] < 0.0) {
      *NoFloor = 1;
      Pass     = 0;
    } else if (Psnr[I] < Floor[I]) {
      Pass = 0;
    }
  }
  return Pass;
}

/* ---- 标记结构核对 ------------------------------------------------------------------------------------------------- */

static inline int
VpjMarkersFail (VPJ_MARKERS *Out, const char *Fmt, ...)
{
  va_list Ap;

  va_start (Ap, Fmt);
  vsnprintf (Out->Why, sizeof (Out->Why), Fmt, Ap);
  va_end (Ap);
  return 0;
}

/*
 * 核一张完整 JPEG 的标记结构（T.81 附录 B），只看结构、不解码；内容由 WIC 解码与 PSNR 判
 * （结构错——RST 次序、EOI 之后多字节——时解码器可能仍能解出，PSNR 看不出拼接问题）。规则：
 * 第一个标记是 SOI；SOS 之前只认 APP0、DQT、SOF0、DRI、DHT、COM；SOF0 要求 P 8、三个分量、
 * 采样 22 11 11；SOS 之后 FF 00 是填充的数据字节，FF D0～FF D7 是 RST 且必须依次为
 * RST0、RST1……（模 8），FF FF 是填充字节（计入 Fill、不判不合格），FF D9 必须恰好是最后
 * 两个字节，其它 FF xx 判不合格并写出偏移。
 */
static inline int
VpjMarkers (const uint8_t *Jpg, size_t Bytes, VPJ_MARKERS *Out)
{
  size_t   p;
  uint32_t Len = 0u;
  uint8_t  m;

  Out->Ok    = 0;
  Out->Why[0] = '\0';
  Out->W     = 0u;
  Out->H     = 0u;
  Out->Dri   = 0u;
  Out->Rst   = 0u;
  Out->Fill  = 0u;
  Out->App0  = 0u;
  Out->EoiAt = 0u;
  if (Bytes < 4u) {
    return VpjMarkersFail (Out, "stream is %u byte(s), too short for SOI and one marker",
                           (unsigned)Bytes);
  }
  if ((Jpg[0] != 0xFFu) || (Jpg[1] != 0xD8u)) {
    return VpjMarkersFail (Out, "first marker is 0x%02X, expected SOI (FF D8)",
                           (unsigned)Jpg[1]);
  }
  p = 2u;
  /* SOS 之前：段标记逐个读，段长出界或标记不在认过的清单里判不合格。 */
  for (;;) {
    if (p + 2u > Bytes) {
      return VpjMarkersFail (Out, "no SOS (stream ends at offset %u)", (unsigned)p);
    }
    if (Jpg[p] != 0xFFu) {
      return VpjMarkersFail (Out, "expected a marker (FF) at offset %u, found 0x%02X",
                             (unsigned)p, (unsigned)Jpg[p]);
    }
    m = Jpg[p + 1u];
    if (m == 0xFFu) {
      Out->Fill++;
      p++;
      continue;
    }
    if (m == 0xD9u) {
      return VpjMarkersFail (Out, "EOI (FF D9) before SOS at offset %u", (unsigned)p);
    }
    if (p + 4u > Bytes) {
      return VpjMarkersFail (Out, "segment 0x%02X at offset %u truncated", (unsigned)m,
                             (unsigned)p);
    }
    Len = ((uint32_t)Jpg[p + 2u] << 8) | (uint32_t)Jpg[p + 3u];
    if ((Len < 2u) || (p + 2u + Len > Bytes)) {
      return VpjMarkersFail (Out, "segment 0x%02X at offset %u: length %u out of range",
                             (unsigned)m, (unsigned)p, (unsigned)Len);
    }
    if (m == 0xE0u) {
      Out->App0 = 1u;
    } else if (m == 0xDDu) {
      if (Len != 4u) {
        return VpjMarkersFail (Out, "DRI at offset %u: length %u, expected 4",
                               (unsigned)p, (unsigned)Len);
      }
      Out->Dri = ((uint32_t)Jpg[p + 4u] << 8) | (uint32_t)Jpg[p + 5u];
    } else if (m == 0xC0u) {
      uint32_t N;

      if (Len < 8u + 3u * 3u) {
        return VpjMarkersFail (Out, "SOF0 at offset %u: length %u too small for 3 components",
                               (unsigned)p, (unsigned)Len);
      }
      if (Jpg[p + 4u] != 8u) {
        return VpjMarkersFail (Out, "SOF0 at offset %u: sample precision %u, expected 8",
                               (unsigned)p, (unsigned)Jpg[p + 4u]);
      }
      Out->H = ((uint32_t)Jpg[p + 5u] << 8) | (uint32_t)Jpg[p + 6u];
      Out->W = ((uint32_t)Jpg[p + 7u] << 8) | (uint32_t)Jpg[p + 8u];
      N      = (uint32_t)Jpg[p + 9u];
      if (N != 3u) {
        return VpjMarkersFail (Out, "SOF0 at offset %u: %u components, expected 3",
                               (unsigned)p, (unsigned)N);
      }
      if ((Jpg[p + 11u] != 0x22u) || (Jpg[p + 14u] != 0x11u) || (Jpg[p + 17u] != 0x11u)) {
        return VpjMarkersFail (Out, "SOF0 at offset %u: sampling %02X %02X %02X, expected 22 11 11",
                               (unsigned)p, (unsigned)Jpg[p + 11u], (unsigned)Jpg[p + 14u],
                               (unsigned)Jpg[p + 17u]);
      }
    } else if ((m != 0xDBu) && (m != 0xC4u) && (m != 0xFEu) && (m != 0xDAu)) {
      return VpjMarkersFail (Out, "marker 0x%02X at offset %u is not allowed before SOS",
                             (unsigned)m, (unsigned)p);
    }
    if (m == 0xDAu) {
      break;
    }
    p += 2u + Len;
  }
  /* 熵编码段：SOS 头之后逐字节扫到 EOI。 */
  p += 2u + Len;
  while (p < Bytes) {
    uint8_t n;

    if (Jpg[p] != 0xFFu) {
      p++;
      continue;
    }
    if (p + 1u >= Bytes) {
      return VpjMarkersFail (Out, "entropy data ends with a bare FF at offset %u", (unsigned)p);
    }
    n = Jpg[p + 1u];
    if (n == 0x00u) {
      p += 2u;
      continue;
    }
    if (n == 0xFFu) {
      Out->Fill++;
      p++;
      continue;
    }
    if ((n >= 0xD0u) && (n <= 0xD7u)) {
      if (n != 0xD0u + (Out->Rst % 8u)) {
        return VpjMarkersFail (Out, "expected RST%u, found RST%u at offset %u",
                               (unsigned)(Out->Rst % 8u), (unsigned)(n - 0xD0u), (unsigned)p);
      }
      Out->Rst++;
      p += 2u;
      continue;
    }
    if (n == 0xD9u) {
      if (p + 2u != Bytes) {
        return VpjMarkersFail (Out, "%u byte(s) after EOI", (unsigned)(Bytes - p - 2u));
      }
      Out->Ok    = 1;
      Out->EoiAt = p;
      return 1;
    }
    return VpjMarkersFail (Out, "unexpected marker 0x%02X in entropy data at offset %u",
                           (unsigned)n, (unsigned)p);
  }
  return VpjMarkersFail (Out, "no EOI (stream ends at %u bytes)", (unsigned)Bytes);
}

/* ---- 段尾核对 ----------------------------------------------------------------------------------------------------- */

static inline int
VpjTailFail (char *Why, size_t Cap, const char *Fmt, ...)
{
  va_list Ap;

  if ((Why != NULL) && (Cap > 0u)) {
    va_start (Ap, Fmt);
    vsnprintf (Why, Cap, Fmt, Ap);
    va_end (Ap);
  }
  return 0;
}

/*
 * 核一段硬件输出的尾部。非末段在 BsBytes 之内的最后两个字节应是 FF D0 + K（0x1AC 写的标记）；
 * 末段按 HwEoi 期望 FF D9（库的 VENC_JPEG_HW_WRITES_EOI 为 1）或不期望（为 0）。0x0D4 换算的
 * 字节数按 8 的倍数有少量余量，因此期望的标记允许出现在最后 8 字节之内：从末尾向前找最后一次
 * 出现，恰好以它结尾才算通过，其后还有字节时 Why 写"<n> byte(s) after EOI"或
 * "<n> byte(s) after RST<K>"（长度换算不精确到字节的证据）；末段找不到 FF D9 时写
 * "hardware did not write EOI"（两处推断之一不成立的证据）。
 */
static inline int
VpjPartTail (const uint8_t *Part, size_t Bytes, uint32_t K, int Last, int HwEoi, char *Why,
             size_t Cap)
{
  uint8_t Expected = Last ? 0xD9u : (uint8_t)(0xD0u + (K & 7u));
  size_t  Start    = (Bytes >= 8u) ? (Bytes - 8u) : 0u;
  size_t  i;

  if ((Why != NULL) && (Cap > 0u)) {
    Why[0] = '\0';
  }
  if (Bytes < 2u) {
    return VpjTailFail (Why, Cap, "part is %u byte(s), shorter than the 2-byte marker",
                        (unsigned)Bytes);
  }
  if (Last && (HwEoi == 0)) {
    /* 不期望 EOI：末尾出现 FF D9 说明库的常量与硬件行为相反。 */
    if ((Part[Bytes - 2u] == 0xFFu) && (Part[Bytes - 1u] == 0xD9u)) {
      return VpjTailFail (Why, Cap, "hardware wrote EOI while VENC_JPEG_HW_WRITES_EOI is 0");
    }
    return 1;
  }
  i = Bytes - 2u;
  for (;;) {
    if ((Part[i] == 0xFFu) && (Part[i + 1u] == Expected)) {
      size_t After = Bytes - (i + 2u);

      if (After == 0u) {
        return 1;
      }
      if (Last) {
        return VpjTailFail (Why, Cap, "%u byte(s) after EOI", (unsigned)After);
      }
      return VpjTailFail (Why, Cap, "%u byte(s) after RST%u", (unsigned)After,
                          (unsigned)(K & 7u));
    }
    if (i == Start) {
      break;
    }
    i--;
  }
  if (Last) {
    return VpjTailFail (Why, Cap, "hardware did not write EOI (last two bytes are %02X %02X)",
                        (unsigned)Part[Bytes - 2u], (unsigned)Part[Bytes - 1u]);
  }
  return VpjTailFail (Why, Cap, "expected RST%u (FF %02X) at the end, not found within the last 8 bytes",
                      (unsigned)(K & 7u), (unsigned)Expected);
}

/* ---- -jpege 的用例表 ---------------------------------------------------------------------------------------------- */

/* 用例的四种尺寸与两档 Q：外层先变图样，读结果时一眼看出是不是某个图样整体有问题。 */
static const uint32_t k_vpjCaseSize[4][2] = {
  { 640u, 480u }, { 1280u, 720u }, { 1916u, 1076u }, { 96u, 32u }
};
static const uint32_t k_vpjCaseQ[2] = { 50u, 90u };

static const char *const k_vpjInputName[6] = { "nv12", "i420", "yuy2", "uyvy", "bgra", "rgba" };

static inline uint32_t
VpjJpegeCaseCount (void)
{
  return VPJ_CASE_COUNT;
}

/*
 * 取第 Index 个用例：下标 0～95 按 图样（A、B）→ 尺寸 → Q（50、90）→ 输入（NV12、I420、YUY2、
 * UYVY、BGRA、RGBA）展开；96、97 是图样 A、640×480、NV12、Q90 的旋转用例（90°、270°）。
 * 返回 0 表示下标越界（Out 不写）。
 */
static inline int
VpjJpegeCase (uint32_t Index, VPJ_CASE *Out)
{
  if ((Out == NULL) || (Index >= VPJ_CASE_COUNT)) {
    return 0;
  }
  if (Index < 96u) {
    Out->Pattern = ((Index / 48u) != 0u) ? VPC_PATTERN_B : VPC_PATTERN_A;
    Out->Width   = k_vpjCaseSize[(Index / 12u) % 4u][0];
    Out->Height  = k_vpjCaseSize[(Index / 12u) % 4u][1];
    Out->Q       = k_vpjCaseQ[(Index / 6u) % 2u];
    Out->Input   = Index % 6u;
    Out->Rot     = 0u;
    return 1;
  }
  Out->Pattern = VPC_PATTERN_A;
  Out->Width   = k_vpjCaseSize[0][0];
  Out->Height  = k_vpjCaseSize[0][1];
  Out->Q       = k_vpjCaseQ[1];
  Out->Input   = VENC_JPEG_IN_NV12;
  Out->Rot     = (Index == 96u) ? 90u : 270u;
  return 1;
}

/* 用例的名字：jpege-<A|B>-<宽>x<高>-<输入>-q<Q>，旋转用例再加 -rot90 / -rot270。 */
static inline void
VpjCaseName (const VPJ_CASE *C, char *Buf, size_t Cap)
{
  const char *In = (C->Input < 6u) ? k_vpjInputName[C->Input] : "?";

  snprintf (Buf, Cap, "jpege-%s-%ux%u-%s-q%u%s",
            (C->Pattern == VPC_PATTERN_B) ? "B" : "A", C->Width, C->Height, In, C->Q,
            (C->Rot == 90u) ? "-rot90" : ((C->Rot == 270u) ? "-rot270" : ""));
}

#endif /* VENCPROBE_JPEGE_H */
