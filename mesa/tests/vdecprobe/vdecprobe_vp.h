/*
 * vdecprobe_vp.h：-d3d11vp 与 -d3d11e2e 两组。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 两组只在显式给出开关时运行，不进缺省组，不开窗口、不绘制。输入由初始数据给：8x8 平坦块
 * 组成的图样，块色覆盖黑、白、灰与六种饱和色（75% 色条值 191；另含灰 64）。判据：参照在
 * CPU 上按同一颜色矩阵算，逐通道误差不超过 2；只比每个块在输出里的中心像素（避开插值边缘），
 * 旋转与镜像对图样做坐标逆变换后核对块色。
 *
 * 上半是不依赖 D3D11 的纯函数：BT.601 与 BT.709、有限与全幅的 YCbCr↔RGB 矩阵（8 位与
 * P010 的 10 位入口）、图样块色、块中心的判定、坐标逆变换、半浮点与 10 位通道换算、线性光输出
 * 参照的 2.2 次幂换算、亮度与
 * 对比度滤镜。vdecprobe_test_vpp.c 定义 VDECPROBE_VP_PURE 后只包含这一部分做逐值单测。下半是
 * 两组的子测试与入口 VpRunD3d11Vp、VpRunD3d11E2e：在 vdecprobe.c 的入口段之后、
 * vdecprobe_d3d11.h 与 vdecprobe_mf.h 之后包含，复用它们的 Test/Skip、VP_D3D11、
 * VpD3d11Open、VpUnbuilt 与解码对象。
 *
 * SKIP 与 FAIL 的界线（与 -d3d11dec 同）：
 *   - 适配器或设备取不到：adapter 或 caps_device 判 FAIL，其余各项 SKIP。
 *   - 枚举器、处理器、纹理、视图建不出来，能力位没有报，VideoProcessorBlt 失败或输出读不回：
 *     不带 -anyadapter（对本驱动）判 FAIL 并写 hr；带 -anyadapter 记 SKIP（VpUnbuilt）。
 *   - 画出来但与参照不符：两种情况下都判 FAIL 并写前几处读数。带 -anyadapter 时这是电脑显卡
 *     与参照的差别，逐项的判读见 docs/video/testing/vdecprobe/design.md。
 *
 * 程序输出的字符串用英文（经 ssh 传回时中文成乱码）。
 */
#ifndef VDECPROBE_VP_H
#define VDECPROBE_VP_H

#include <math.h>
#include <stdint.h>
#include <string.h>

/* ---- 纯函数：图样与颜色矩阵（vdecprobe_test_vpp.c 共用） -------------------------------- */

#define VPP_TOL    2u          /* 逐通道误差上限 */
#define VPP_BLK    8u          /* 图样块边长 */
#define VPR_M601     0
#define VPR_M709     1
#define VPR_LIMITED  0
#define VPR_FULL     1

/* ---- 期望路径：新用例的登记表与 -expect-vphw 的换算 ------------------------------------ */

/* 一项用例由谁处理：RGA3（视频处理前端分流）或 GPU（3D 绘制）。新用例在表里登记自己的期望
   路径；起点就有的用例不在表里，不核路径。 */
#define VPR_PATH_GPU  0u
#define VPR_PATH_RGA3 1u

typedef struct {
  const char *Name;
  uint32_t    Path;
} VPR_ROUTE;

/*
 * 期望路径表的唯一来源：GPU 部分按用例名查它，vdecprobe_test_vpp.c 逐项核对。按 0xE08 的 RGA3
 * 提交计数核对路径：期望 RGA3 的用例前后计数至少加 1，期望 GPU 的不变。
 */
static const VPR_ROUTE k_vprRoute[] = {
  { "vp_rga_nv12_bgra_709_down", VPR_PATH_RGA3 },
  { "vp_rga_nv12_bgra_601_up",   VPR_PATH_RGA3 },
  { "vp_rga_nv12_bgra_601full",  VPR_PATH_RGA3 },
  { "vp_rga_nv12_nv12_scale",    VPR_PATH_RGA3 },
  { "vp_rga_bgra_nv12_709",      VPR_PATH_RGA3 },
  { "vp_rga_rgba_out",          VPR_PATH_RGA3 },
  { "vp_rga_rot90_hflip",       VPR_PATH_RGA3 },
  { "vp_rga_yuy2_rot180",       VPR_PATH_RGA3 },
  { "vp_rga_yuy2_rot90_gpu",    VPR_PATH_GPU },
  { "vp_rga_target_offset",     VPR_PATH_RGA3 },
  { "vp_rga_letterbox_gpu",     VPR_PATH_GPU },
  { "vp_rga_two_layer",         VPR_PATH_RGA3 },
  { "vp_rga_min_96",            VPR_PATH_RGA3 },
  { "d9_vp_rga_nv12_x8r8g8b8",  VPR_PATH_RGA3 },
  { "d9_vp_rga_letterbox_gpu",  VPR_PATH_GPU },
  { "d9_hd_rga_nv12_x8r8g8b8",  VPR_PATH_RGA3 },
  { "d9_hd_rga_letterbox_gpu",  VPR_PATH_GPU }
};

/* 按名字查期望路径。回 1 = 在表里且 *Path 是登记的路径；0 = 起点就有的用例，不核路径。 */
static int
VprRouteLookup (const char *Name, uint32_t *Path)
{
  size_t I;

  for (I = 0u; I < sizeof(k_vprRoute) / sizeof(k_vprRoute[0]); I++) {
    if (strcmp (Name, k_vprRoute[I].Name) == 0) {
      *Path = k_vprRoute[I].Path;
      return 1;
    }
  }
  return 0;
}

/* -expect-vphw off 时所有用例都交 GPU 处理：期望路径一律按 GPU。 */
static uint32_t
VprRouteExpect (uint32_t Path, int ExpectVpHw)
{
  return (ExpectVpHw != 0) ? Path : VPR_PATH_GPU;
}

/* 一次用例前后读到的 RGA3 提交计数按期望路径判定。 */
#define VPR_ROUTE_OK      0
#define VPR_ROUTE_NO_JOB  1     /* 期望 RGA3 而计数没动 */
#define VPR_ROUTE_JOB     2     /* 期望 GPU 而计数动了 */
static int
VprRouteVerdict (uint32_t Path, uint32_t Before, uint32_t After)
{
  if (Path == VPR_PATH_RGA3) {
    return (After > Before) ? VPR_ROUTE_OK : VPR_ROUTE_NO_JOB;
  }
  return (After == Before) ? VPR_ROUTE_OK : VPR_ROUTE_JOB;
}

/* 块色（RGB 8 位）：黑、白、灰 128、红、绿、蓝、青、洋红、黄、暗灰 64。饱和色为 75% 色条。 */
static const uint32_t k_vpbRgb[10][3] = {
  {   0,   0,   0 },
  { 255, 255, 255 },
  { 128, 128, 128 },
  { 191,   0,   0 },
  {   0, 191,   0 },
  {   0,   0, 191 },
  {   0, 191, 191 },
  { 191,   0, 191 },
  { 191, 191,   0 },
  {  64,  64,  64 }
};

/* Num/Den 四舍五入（Den 为正，Num 可负）。int64 累加：10 位路径的乘积可超 int32。 */
static int32_t
VprRdiv (int64_t Num, int64_t Den)
{
  if (Num >= 0) {
    return (int32_t)((Num * 2 + Den) / (Den * 2));
  }
  return -(int32_t)(((-Num) * 2 + Den) / (Den * 2));
}

static int32_t
VprClamp (int32_t V)
{
  if (V < 0) {
    return 0;
  }
  if (V > 255) {
    return 255;
  }
  return V;
}

/*
 * RGB 8 位 → YCbCr 8 位。矩阵系数取标准浮点值的 ×10000 整数化（601：0.299/0.587/0.114；
 * 709：0.2126/0.7152/0.0722），每项一次舍入：
 *   有限：Y = 16 + Rdiv(luma10k×219, 2550000)；
 *         Cb = 128 + Rdiv((B×10000−luma10k)×224, 510×(10000−kb))；Cr 同理用 kr；
 *   全幅：Y = Rdiv(luma10k, 10000)；Cb = 128 + Rdiv(B×10000−luma10k, 2×(10000−kb))。
 * 与浮点标准模型的逐值核验差 ≤1。
 */
static void
VprRgbToYuv (uint32_t R, uint32_t G, uint32_t B, int Matrix, int Full,
             uint8_t *Y, uint8_t *Cb, uint8_t *Cr)
{
  const int32_t kr = (Matrix == VPR_M709) ? 2126 : 2990;
  const int32_t kb = (Matrix == VPR_M709) ? 722 : 1140;
  const int32_t luma = kr * (int32_t)R + (10000 - kr - kb) * (int32_t)G + kb * (int32_t)B;
  const int32_t cbN = (int32_t)B * 10000 - luma;
  const int32_t crN = (int32_t)R * 10000 - luma;
  int32_t y, cb, cr;

  if (Full == 0) {
    y  = 16 + VprRdiv((int64_t)luma * 219, 2550000);
    cb = 128 + VprRdiv((int64_t)cbN * 224, 510 * (10000 - kb));
    cr = 128 + VprRdiv((int64_t)crN * 224, 510 * (10000 - kr));
  } else {
    y  = VprRdiv(luma, 10000);
    cb = 128 + VprRdiv(cbN, 2 * (10000 - kb));
    cr = 128 + VprRdiv(crN, 2 * (10000 - kr));
  }
  *Y = (uint8_t)VprClamp(y);
  *Cb = (uint8_t)VprClamp(cb);
  *Cr = (uint8_t)VprClamp(cr);
}

/*
 * YCbCr → RGB 参考。色度增益按 [矩阵][范围] 查表（浮点增益 ×1024）：
 *   有限：R/B 增益 = 255×2(1−Kx)/224；G 项 = 255×2Kx(1−Kx)/(224×Kg)。
 *   全幅：R/B 增益 = 2(1−Kx)；G 项 = 2Kx(1−Kx)/Kg。
 * 亮度转到同一 ×1024 域（有限范围即 Rdiv((Y−16)×261120, 219)），累加后一次舍入。
 * 表值按浮点增益 ×1024 取整；往返差 ≤1。
 */
static const int32_t k_vprGains[2][2][4] = {
  { { 1634, 2066, 401, 832 },    /* 601 有限：R、B、G-Cb、G-Cr */
    { 1436, 1815, 352, 731 } },  /* 601 全幅 */
  { { 1836, 2163, 218, 546 },    /* 709 有限 */
    { 1613, 1900, 192, 479 } }   /* 709 全幅 */
};

static void
VprYuvToRgb (uint32_t Y, uint32_t Cb, uint32_t Cr, int Matrix, int Full,
             uint8_t *R, uint8_t *G, uint8_t *B)
{
  const int32_t *c = k_vprGains[Matrix][Full];
  int32_t yb = (Full == 0) ? VprRdiv(((int32_t)Y - 16) * 261120, 219)
                           : ((int32_t)Y * 1024);
  int32_t cb2 = (int32_t)Cb - 128;
  int32_t cr2 = (int32_t)Cr - 128;

  *R = (uint8_t)VprClamp(VprRdiv(yb + c[0] * cr2, 1024));
  *G = (uint8_t)VprClamp(VprRdiv(yb - c[2] * cb2 - c[3] * cr2, 1024));
  *B = (uint8_t)VprClamp(VprRdiv(yb + c[1] * cb2, 1024));
}

/* P010 前向：10 位刻度（有限 Y 64..940、色度差域 ±448）。 */
static void
VprRgbToYuv10 (uint32_t R, uint32_t G, uint32_t B, int Matrix, int Full,
               uint32_t *Y, uint32_t *Cb, uint32_t *Cr)
{
  const int32_t kr = (Matrix == VPR_M709) ? 2126 : 2990;
  const int32_t kb = (Matrix == VPR_M709) ? 722 : 1140;
  const int32_t luma = kr * (int32_t)R + (10000 - kr - kb) * (int32_t)G + kb * (int32_t)B;
  const int32_t cbN = (int32_t)B * 10000 - luma;
  const int32_t crN = (int32_t)R * 10000 - luma;
  int32_t y, cb, cr;

  if (Full == 0) {
    y  = 64 + VprRdiv((int64_t)luma * 876, 2550000);
    cb = 512 + VprRdiv((int64_t)cbN * 896, 510 * (10000 - kb));
    cr = 512 + VprRdiv((int64_t)crN * 896, 510 * (10000 - kr));
  } else {
    y  = VprRdiv((int64_t)luma * 4, 10000);
    cb = 512 + VprRdiv((int64_t)cbN * 4, 2 * (10000 - kb));
    cr = 512 + VprRdiv((int64_t)crN * 4, 2 * (10000 - kr));
  }
  *Y = (uint32_t)((y < 0) ? 0 : ((y > 1023) ? 1023 : y));
  *Cb = (uint32_t)((cb < 0) ? 0 : ((cb > 1023) ? 1023 : cb));
  *Cr = (uint32_t)((cr < 0) ? 0 : ((cr > 1023) ? 1023 : cr));
}

/* P010 逆：10 位值按增益表在 ×4096 域累加（色度增益同 8 位表，色度差 10 位域），一次舍入。 */
static void
VprYuv10ToRgb (uint32_t Y10, uint32_t Cb10, uint32_t Cr10, int Matrix, int Full,
               uint8_t *R, uint8_t *G, uint8_t *B)
{
  const int32_t *c = k_vprGains[Matrix][Full];
  int32_t cb2 = (int32_t)Cb10 - 512;
  int32_t cr2 = (int32_t)Cr10 - 512;
  int32_t yb4 = (Full == 0) ? 4 * VprRdiv(((int32_t)Y10 - 64) * 261120, 876)
                            : ((int32_t)Y10 * 1024);

  *R = (uint8_t)VprClamp(VprRdiv(yb4 + c[0] * cr2, 4096));
  *G = (uint8_t)VprClamp(VprRdiv(yb4 - c[2] * cb2 - c[3] * cr2, 4096));
  *B = (uint8_t)VprClamp(VprRdiv(yb4 + c[1] * cb2, 4096));
}

/* 图样块色（RGB）：像素 (X,Y) 所在 8x8 块的色，块序行主序循环十色。Shift 把色序整体错开若干位：
   多路输入各用一个 Shift，叠在一起时看得出某个像素来自哪一路。 */
static void
VprBlockRgb (uint32_t X, uint32_t Y, uint32_t W, uint32_t H, uint32_t Shift,
             uint32_t *R, uint32_t *G, uint32_t *B)
{
  uint32_t cols = W / VPP_BLK;
  uint32_t bx = X / VPP_BLK;
  uint32_t by = Y / VPP_BLK;
  uint32_t i;

  (void)H;
  if (cols == 0u) {
    cols = 1u;
  }
  if (bx >= cols) {
    bx = cols - 1u;
  }
  i = (by * cols + bx + Shift) % 10u;
  *R = k_vpbRgb[i][0];
  *G = k_vpbRgb[i][1];
  *B = k_vpbRgb[i][2];
}

/*
 * 输出坐标 P（相对目标矩形的起点）在这一轴上是不是一个图样块的中心。Src、Dst 是这一轴上源与
 * 目标的长度：8 像素的块缩放后在输出里长 8×Dst/Src，中心在它的一半处。放大 2 倍时块长 16、
 * 中心是 8；缩小到 1/2 时块长 4、中心是 2。按输入的块长取"第 4 个像素"是不对的：放大 2 倍后
 * 那样会取到输出块的 1/4 与 3/4 处，后者离块边界只有 2 个输入像素，取样核比双线性宽的缩放器
 * 会把邻块的颜色带进来。块在输出里不足 2 像素时没有中心，回 0。
 */
static int
VprIsBlockCenter (uint32_t P, uint32_t Src, uint32_t Dst)
{
  uint32_t len;

  if (Src == 0u) {
    return 0;
  }
  len = VPP_BLK * Dst / Src;
  if (len < 2u) {
    return 0;
  }
  return ((P % len) == (len / 2u)) ? 1 : 0;
}

/*
 * 旋转/镜像的坐标逆变换：旋转之后的坐标 (Ox,Oy) → 源矩形的坐标。SrcW、SrcH 是源矩形的宽与高，
 * 旋转 90 与 270 把它们对调。D3D11 旋转顺时针：90° 输出 (x,y) ← 输入 (y, H−1−x)，270° ←
 * (W−1−y, x)；三者的次序是旋转、镜像、源裁剪（接口：ID3D11VideoContext1::VideoProcessorSetStreamMirror），
 * 因此先按旋转之后的宽高做镜面翻转，再按旋转的逆变换求源坐标。
 */
static void
VprMapBackRect (uint32_t Rot, int FlipH, int FlipV, uint32_t Ox, uint32_t Oy,
                uint32_t SrcW, uint32_t SrcH, uint32_t *Ix, uint32_t *Iy)
{
  const uint32_t RotW = ((Rot & 1u) != 0u) ? SrcH : SrcW;
  const uint32_t RotH = ((Rot & 1u) != 0u) ? SrcW : SrcH;
  uint32_t x = Ox, y = Oy;

  if (FlipH != 0) {
    x = RotW - 1u - x;
  }
  if (FlipV != 0) {
    y = RotH - 1u - y;
  }
  if (Rot == 1u) {
    *Ix = y;
    *Iy = SrcH - 1u - x;
  } else if (Rot == 2u) {
    *Ix = SrcW - 1u - x;
    *Iy = SrcH - 1u - y;
  } else if (Rot == 3u) {
    *Ix = SrcW - 1u - y;
    *Iy = x;
  } else {
    *Ix = x;
    *Iy = y;
  }
}

/* IEEE 754 half → 8 位无符号：值 = (1+m/1024)×2^(e−15)，乘 255 四舍五入并夹 0..255。 */
static uint32_t
VprF16To8 (uint16_t H)
{
  uint32_t e = ((uint32_t)H >> 10) & 0x1Fu;
  uint32_t m = (uint32_t)H & 0x3FFu;

  if (e == 0u) {
    return 0u;                       /* 非正规值乘 255 后都小于 0.5 */
  }
  if (e >= 25u) {
    return 255u;                     /* ≥ 2.0 */
  }
  return (uint32_t)VprClamp(VprRdiv((int64_t)255u * (int64_t)(1024u + m), (int64_t)1 << (25 - (int32_t)e)));
}

/* R10G10B10A2 的 10 位通道 → 8 位参照（线性 ×255/1023，一次舍入）。 */
static uint32_t
VprR10To8 (uint32_t V10)
{
  return (uint32_t)VprClamp(VprRdiv((int64_t)V10 * 255u, 1023));
}

/*
 * 带 2.2 次幂编码的 8 位分量 → 线性光的 8 位参照：255 × (V/255)^2.2，四舍五入。
 * 口径取本驱动的视频处理器：输出颜色空间是 2.0 版 RGB_FULL_G10_NONE_P709、输入是 2.0 版 G22 时，
 * 片元着色器按纯 2.2 次幂解码到线性光（不是 sRGB 分段曲线），浮点输出的 0～1 对应 0～255。
 */
static uint32_t
VprGamma22ToLinear8 (uint32_t V)
{
  if (V >= 255u) {
    return 255u;
  }
  return (uint32_t)(255.0 * pow((double)V / 255.0, 2.2) + 0.5);
}

/*
 * 亮度与对比度两个滤镜在 CPU 参照里的作用，口径取本驱动的视频处理器
 * （docs/video/d3d11-video/video-processor/reference.md 的"四项滤镜进颜色矩阵"）：滤镜作用在
 * 颜色矩阵输出的 RGB 上，分量按 0..1 计；先对比度 out = c×in + 0.5×(1−c)，再亮度 out = in + b，
 * 中间不夹，最后夹到 0..1。Bright、Contrast 是实际系数，即整型 Level 乘运行时
 * GetVideoProcessorFilterRange 报的 Multiplier。V 是 8 位分量，回 8 位。
 */
static uint32_t
VprFilterRgb (uint32_t V, float Bright, float Contrast)
{
  float v = (float)V / 255.0f;

  v = Contrast * v + 0.5f * (1.0f - Contrast);
  v += Bright;
  if (v < 0.0f) {
    v = 0.0f;
  }
  if (v > 1.0f) {
    v = 1.0f;
  }
  return (uint32_t)(v * 255.0f + 0.5f);
}

/*
 * 一路输入的有效混合系数：启用流 alpha 时为平面 alpha 乘像素 alpha（As × Ap），未启用时为 1.0
 * （不混合，完全遮住下层）[参考: ext-src/ms-learn-dxva-api/nf-d3d11-id3d11videocontext-videoprocessorsetstreamalpha.md:83]。
 */
static float
VprStreamAlpha (int UseAlpha, float Alpha, int UsePixA, uint8_t PixA)
{
  if (UseAlpha == 0) {
    return 1.0f;
  }
  return Alpha * ((UsePixA != 0) ? ((float)PixA / 255.0f) : 1.0f);
}

/* 一路输入用于坐标逆变换与块中心判定的纯几何描述。 */
typedef struct {
  int      UseSrc;
  int32_t  SrcLeft, SrcTop, SrcRight, SrcBottom;
  int      UseDst;
  int32_t  DstLeft, DstTop, DstRight, DstBottom;
  uint32_t IW, IH;
  uint32_t Rot;
  int      FlipH, FlipV;
} VPR_LAYER_RECT;

/*
 * 输出像素 (X,Y) 在一路输入里的位置：返回 0 表示这一路未覆盖该像素；返回 2 表示覆盖但不在该路的
 * 块中心（仅当 CheckCenter 非 0 时返回）；返回 1 表示覆盖且可参与比对，*Ix、*Iy 为输入图样坐标。
 */
static int
VprLayerPoint (const VPR_LAYER_RECT *L, uint32_t OW, uint32_t OH, uint32_t X, uint32_t Y,
               int CheckCenter, uint32_t *Ix, uint32_t *Iy)
{
  const int32_t dl = (L->UseDst != 0) ? L->DstLeft : 0;
  const int32_t dt = (L->UseDst != 0) ? L->DstTop : 0;
  const int32_t dr = (L->UseDst != 0) ? L->DstRight : (int32_t)OW;
  const int32_t db = (L->UseDst != 0) ? L->DstBottom : (int32_t)OH;
  uint32_t px, py, dw, dh, sw, sh, rw, rh, rx, ry;

  if (((int32_t)X < dl) || ((int32_t)Y < dt) || ((int32_t)X >= dr) || ((int32_t)Y >= db)) {
    return 0;
  }
  px = (uint32_t)((int32_t)X - dl);
  py = (uint32_t)((int32_t)Y - dt);
  dw = (uint32_t)(dr - dl);
  dh = (uint32_t)(db - dt);
  sw = (L->UseSrc != 0) ? (uint32_t)(L->SrcRight - L->SrcLeft) : L->IW;
  sh = (L->UseSrc != 0) ? (uint32_t)(L->SrcBottom - L->SrcTop) : L->IH;
  if ((dw == 0u) || (dh == 0u) || (sw == 0u) || (sh == 0u)) {
    return 0;
  }
  /* 旋转 90 与 270 把源矩形的宽与高对调：输出的一轴按源的另一轴量块中心。 */
  rw = ((L->Rot & 1u) != 0u) ? sh : sw;
  rh = ((L->Rot & 1u) != 0u) ? sw : sh;
  if ((CheckCenter != 0) &&
      ((VprIsBlockCenter(px, rw, dw) == 0) || (VprIsBlockCenter(py, rh, dh) == 0))) {
    return 2;
  }
  rx = px * rw / dw;
  ry = py * rh / dh;
  VprMapBackRect(L->Rot, L->FlipH, L->FlipV, rx, ry, sw, sh, Ix, Iy);
  if (L->UseSrc != 0) {
    *Ix += (uint32_t)L->SrcLeft;
    *Iy += (uint32_t)L->SrcTop;
  }
  return 1;
}

/*
 * 多路叠层在输出像素 (X,Y) 处的块中心判定：从顶层往下逐层检查所有对输出颜色有贡献的可见层。
 * 当上层混合系数小于 1.0 时，下层按 (1 − As×Ap) 透出并参与混合；若任一可见层在该点落在块边界附近
 * （VprLayerPoint 返回 2），缩放核或 4:2:0 色度上采样会把邻块颜色混入该点，单块平坦色参照不再成立，
 * 返回 2 跳过该像素。遇到混合系数不小于 1.0 的不透明层时，更下面的层被完全遮住，停止往下检查。
 * 返回 1 表示所有可见层都落在各自块中心；返回 0 表示没有任何层覆盖该像素（纯背景）。
 */
static int
VprMultiLayerCenter (const VPR_LAYER_RECT *Layers, const float *Alphas, uint32_t NStreams,
                     uint32_t OW, uint32_t OH, uint32_t X, uint32_t Y)
{
  uint32_t s;
  int covered = 0;

  for (s = NStreams; s > 0u; s--) {
    uint32_t idx = s - 1u;
    uint32_t ix = 0u, iy = 0u;
    int r = VprLayerPoint(&Layers[idx], OW, OH, X, Y, 1, &ix, &iy);

    if (r == 0) {
      continue;
    }
    if (r == 2) {
      return 2;
    }
    covered = 1;
    if (Alphas[idx] >= 1.0f) {
      break;
    }
  }
  return covered;
}

#ifndef VDECPROBE_VP_PURE
/* =============================== GPU 部分 =============================== */

#include <d3d11_1.h>
#include <stdarg.h>

#define VPP_STREAMS 2u            /* 一个配置最多几路输入 */

/* 一项跑不下去的原因：对象或调用的说明与它的返回值，由 VpUnbuilt 写进判定。 */
typedef struct {
  HRESULT Hr;
  char    What[240];
} VPP_WHY;

/* 记下原因并回 0，供 "return VppStop(...)" 一类写法。Hr 为 S_OK 表示没有 HRESULT 可写。 */
static int
VppStop (VPP_WHY *Y, HRESULT Hr, const char *Fmt, ...)
{
  va_list ap;

  Y->Hr = Hr;
  va_start(ap, Fmt);
  vsnprintf(Y->What, sizeof(Y->What), Fmt, ap);
  va_end(ap);
  return 0;
}

static int
VppFmtIsYuv (DXGI_FORMAT Fmt)
{
  return ((Fmt == DXGI_FORMAT_NV12) || (Fmt == DXGI_FORMAT_P010) ||
          (Fmt == DXGI_FORMAT_YUY2) || (Fmt == DXGI_FORMAT_AYUV)) ? 1 : 0;
}

static const char *
VppFmtName (DXGI_FORMAT Fmt)
{
  switch (Fmt) {
  case DXGI_FORMAT_NV12: return "NV12";
  case DXGI_FORMAT_P010: return "P010";
  case DXGI_FORMAT_YUY2: return "YUY2";
  case DXGI_FORMAT_AYUV: return "AYUV";
  case DXGI_FORMAT_B8G8R8A8_UNORM: return "B8G8R8A8_UNORM";
  case DXGI_FORMAT_R8G8B8A8_UNORM: return "R8G8B8A8_UNORM";
  case DXGI_FORMAT_R10G10B10A2_UNORM: return "R10G10B10A2_UNORM";
  case DXGI_FORMAT_R16G16B16A16_FLOAT: return "R16G16B16A16_FLOAT";
  default: return "?";
  }
}

/*
 * 11.1 版颜色空间结构。Usage 是"播放 / 视频处理"的用途位，不是 YCbCr 与 RGB 的区分，一律取 0（播放）；
 * RGB 一侧各位全 0 即全范围。YCbCr 一侧：YCbCr_Matrix 0 = BT.601、1 = BT.709；Nominal_Range 1 = 16..235、
 * 2 = 0..255。
 */
static D3D11_VIDEO_PROCESSOR_COLOR_SPACE
VppColorSpace (int IsYuv, int Matrix, int Full)
{
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs;

  memset(&cs, 0, sizeof(cs));
  if (IsYuv != 0) {
    cs.YCbCr_Matrix = (Matrix == VPR_M709) ? 1u : 0u;
    cs.Nominal_Range = (Full != 0) ? 2u : 1u;
  }
  return cs;
}

/* ---- 一套处理器对象：枚举器、处理器、每路的输入纹理与输入视图、输出纹理与输出视图、读回用的暂存 ---- */

typedef struct {
  ID3D11VideoProcessorEnumerator *en;
  ID3D11VideoProcessor           *pp;
  ID3D11Texture2D                *in[VPP_STREAMS];   /* VppRigInput 建的输入纹理；视图建在外来纹理上时为 NULL */
  ID3D11VideoProcessorInputView  *iv[VPP_STREAMS];
  ID3D11Texture2D                *out;
  ID3D11VideoProcessorOutputView *ov;
  ID3D11Texture2D                *stg;               /* 与输出同格式、同尺寸的暂存 */
  UINT                            OW, OH;
} VPP_RIG;

static void
VppRigFree (VPP_RIG *R)
{
  UINT i;

  if (R->stg != NULL) { R->stg->lpVtbl->Release(R->stg); }
  if (R->ov != NULL) { R->ov->lpVtbl->Release(R->ov); }
  if (R->out != NULL) { R->out->lpVtbl->Release(R->out); }
  for (i = 0u; i < VPP_STREAMS; i++) {
    if (R->iv[i] != NULL) { R->iv[i]->lpVtbl->Release(R->iv[i]); }
    if (R->in[i] != NULL) { R->in[i]->lpVtbl->Release(R->in[i]); }
  }
  if (R->pp != NULL) { R->pp->lpVtbl->Release(R->pp); }
  if (R->en != NULL) { R->en->lpVtbl->Release(R->en); }
  memset(R, 0, sizeof(*R));
}

/* 按内容描述建枚举器与处理器。以下各 VppRig* 都是回 1 = 成，回 0 时 *Y 是原因；不论成败都用 VppRigFree 收尾。 */
static int
VppRigProc (VP_D3D11 *V, VPP_RIG *R, D3D11_VIDEO_FRAME_FORMAT FrameFormat,
            UINT IW, UINT IH, UINT OW, UINT OH, VPP_WHY *Y)
{
  D3D11_VIDEO_PROCESSOR_CONTENT_DESC cdesc;
  HRESULT hr;

  memset(&cdesc, 0, sizeof(cdesc));
  cdesc.InputFrameFormat = FrameFormat;
  cdesc.InputWidth = IW;
  cdesc.InputHeight = IH;
  cdesc.OutputWidth = OW;
  cdesc.OutputHeight = OH;
  cdesc.InputFrameRate.Numerator = 30u;
  cdesc.InputFrameRate.Denominator = 1u;
  cdesc.OutputFrameRate.Numerator = 30u;
  cdesc.OutputFrameRate.Denominator = 1u;
  cdesc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
  hr = V->videoDev->lpVtbl->CreateVideoProcessorEnumerator(V->videoDev, &cdesc, &R->en);
  if (FAILED(hr) || (R->en == NULL)) {
    return VppStop(Y, hr, "the video processor enumerator for %ux%u -> %ux%u (frame format %u) could not be created",
                   (unsigned)IW, (unsigned)IH, (unsigned)OW, (unsigned)OH, (unsigned)FrameFormat);
  }
  hr = V->videoDev->lpVtbl->CreateVideoProcessor(V->videoDev, R->en, 0u, &R->pp);
  if (FAILED(hr) || (R->pp == NULL)) {
    return VppStop(Y, hr, "the video processor for %ux%u -> %ux%u (rate conversion index 0) could not be created",
                   (unsigned)IW, (unsigned)IH, (unsigned)OW, (unsigned)OH);
  }
  return 1;
}

/* 同 VppRigProc，但按 RateIndex 建处理器：去隔行的两项（第 0 项自适应、第 1 项 bob）
   各要一套对象。下标不合法时 CreateVideoProcessor 回 E_INVALIDARG，由调用方按原因判。 */
static int
VppRigProcAt (VP_D3D11 *V, VPP_RIG *R, D3D11_VIDEO_FRAME_FORMAT FrameFormat,
              UINT IW, UINT IH, UINT OW, UINT OH, UINT RateIndex, VPP_WHY *Y)
{
  D3D11_VIDEO_PROCESSOR_CONTENT_DESC cdesc;
  HRESULT hr;

  memset(&cdesc, 0, sizeof(cdesc));
  cdesc.InputFrameFormat = FrameFormat;
  cdesc.InputWidth = IW;
  cdesc.InputHeight = IH;
  cdesc.OutputWidth = OW;
  cdesc.OutputHeight = OH;
  cdesc.InputFrameRate.Numerator = 30u;
  cdesc.InputFrameRate.Denominator = 1u;
  cdesc.OutputFrameRate.Numerator = 30u;
  cdesc.OutputFrameRate.Denominator = 1u;
  cdesc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
  hr = V->videoDev->lpVtbl->CreateVideoProcessorEnumerator(V->videoDev, &cdesc, &R->en);
  if (FAILED(hr) || (R->en == NULL)) {
    return VppStop(Y, hr, "the video processor enumerator for %ux%u -> %ux%u (frame format %u) could not be created",
                   (unsigned)IW, (unsigned)IH, (unsigned)OW, (unsigned)OH, (unsigned)FrameFormat);
  }
  hr = V->videoDev->lpVtbl->CreateVideoProcessor(V->videoDev, R->en, RateIndex, &R->pp);
  if (FAILED(hr) || (R->pp == NULL)) {
    return VppStop(Y, hr, "the video processor for %ux%u -> %ux%u (rate conversion index %u) could not be created",
                   (unsigned)IW, (unsigned)IH, (unsigned)OW, (unsigned)OH, (unsigned)RateIndex);
  }
  return 1;
}

/* 枚举器对输入、输出两种格式的回答写一行 INFO；回答成功而缺所需的方向位时回 0。 */
static int
VppRigFormats (const VPP_RIG *R, const char *Name, DXGI_FORMAT InFmt, DXGI_FORMAT OutFmt, VPP_WHY *Y)
{
  UINT fIn = 0u, fOut = 0u;
  HRESULT hIn = R->en->lpVtbl->CheckVideoProcessorFormat(R->en, InFmt, &fIn);
  HRESULT hOut = R->en->lpVtbl->CheckVideoProcessorFormat(R->en, OutFmt, &fOut);

  Info("%s: CheckVideoProcessorFormat in=0x%x hr=0x%08lx flags=0x%x, out=0x%x hr=0x%08lx flags=0x%x",
       Name, (unsigned)InFmt, (unsigned long)hIn, (unsigned)fIn,
       (unsigned)OutFmt, (unsigned long)hOut, (unsigned)fOut);
  if (FAILED(hIn) || ((fIn & (UINT)D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) == 0u)) {
    return VppStop(Y, hIn, "CheckVideoProcessorFormat does not report %s (DXGI format %u) as a video processor "
                           "input (flags=0x%x)", VppFmtName(InFmt), (unsigned)InFmt, (unsigned)fIn);
  }
  if (FAILED(hOut) || ((fOut & (UINT)D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT) == 0u)) {
    return VppStop(Y, hOut, "CheckVideoProcessorFormat does not report %s (DXGI format %u) as a video processor "
                            "output (flags=0x%x)", VppFmtName(OutFmt), (unsigned)OutFmt, (unsigned)fOut);
  }
  return 1;
}

/* 第 Idx 路的输入视图建在 Tex 的第 Slice 层上（Tex 可以是解码输出的纹理数组）；已有的视图先放掉。 */
static int
VppRigView (VP_D3D11 *V, VPP_RIG *R, UINT Idx, ID3D11Texture2D *Tex, UINT Slice, VPP_WHY *Y)
{
  D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd;
  HRESULT hr;

  if (R->iv[Idx] != NULL) {
    R->iv[Idx]->lpVtbl->Release(R->iv[Idx]);
    R->iv[Idx] = NULL;
  }
  memset(&ivd, 0, sizeof(ivd));
  ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
  ivd.Texture2D.MipSlice = 0u;
  ivd.Texture2D.ArraySlice = Slice;
  hr = V->videoDev->lpVtbl->CreateVideoProcessorInputView(V->videoDev, (ID3D11Resource *)Tex, R->en, &ivd,
                                                          &R->iv[Idx]);
  if (FAILED(hr) || (R->iv[Idx] == NULL)) {
    return VppStop(Y, hr, "the video processor input view of stream %u (array slice %u) could not be created",
                   (unsigned)Idx, (unsigned)Slice);
  }
  return 1;
}

/* 第 Idx 路的输入纹理与它的输入视图。Data 是初始数据（行距 Pitch；NV12、P010 的色度平面紧跟在亮度的
   Pitch×H 字节之后），为 NULL 时不给初始数据。 */
static int
VppRigInput (VP_D3D11 *V, VPP_RIG *R, UINT Idx, DXGI_FORMAT Fmt, UINT W, UINT H,
             const void *Data, UINT Pitch, VPP_WHY *Y)
{
  D3D11_TEXTURE2D_DESC td;
  D3D11_SUBRESOURCE_DATA sd;
  HRESULT hr;

  memset(&td, 0, sizeof(td));
  td.Width = W;
  td.Height = H;
  td.MipLevels = 1u;
  td.ArraySize = 1u;
  td.Format = Fmt;
  td.SampleDesc.Count = 1u;
  td.Usage = D3D11_USAGE_DEFAULT;
  memset(&sd, 0, sizeof(sd));
  sd.pSysMem = Data;
  sd.SysMemPitch = Pitch;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, (Data != NULL) ? &sd : NULL, &R->in[Idx]);
  if (FAILED(hr) || (R->in[Idx] == NULL)) {
    return VppStop(Y, hr, "the %ux%u %s input texture of stream %u (%s initial data) could not be created",
                   (unsigned)W, (unsigned)H, VppFmtName(Fmt), (unsigned)Idx, (Data != NULL) ? "with" : "no");
  }
  return VppRigView(V, R, Idx, R->in[Idx], 0u, Y);
}

/*
 * 第 Idx 路的输入经 CPU 映射写入，照浏览器把软件解码的帧交给视频处理器的做法：建 D3D11_USAGE_DYNAMIC、
 * D3D11_CPU_ACCESS_WRITE、D3D11_BIND_DECODER 的 NV12，Map（WRITE_DISCARD）后亮度写在 pData、色度写在
 * pData + RowPitch × H（D3D11 的 Map 不交平面偏移，应用只能按这个口径写）。CopyToDecoder 非 0 时再建一块
 * D3D11_USAGE_DEFAULT、D3D11_BIND_DECODER 的 NV12，CopySubresourceRegion 整幅复制过去，用后者作输入。
 * Data 的排法同 VppRigInput（行距 Pitch，色度紧跟在 Pitch × H 字节之后）。
 */
static int
VppRigInputMapped (VP_D3D11 *V, VPP_RIG *R, UINT Idx, UINT W, UINT H, const uint8_t *Data, UINT Pitch,
                   int CopyToDecoder, VPP_WHY *Y)
{
  D3D11_TEXTURE2D_DESC td;
  D3D11_MAPPED_SUBRESOURCE mp;
  ID3D11Texture2D *dyn = NULL;
  HRESULT hr;
  UINT row;

  memset(&td, 0, sizeof(td));
  td.Width = W;
  td.Height = H;
  td.MipLevels = 1u;
  td.ArraySize = 1u;
  td.Format = DXGI_FORMAT_NV12;
  td.SampleDesc.Count = 1u;
  td.Usage = D3D11_USAGE_DYNAMIC;
  td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  td.BindFlags = D3D11_BIND_DECODER;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, NULL, &dyn);
  if (FAILED(hr) || (dyn == NULL)) {
    return VppStop(Y, hr, "the %ux%u NV12 input texture with D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE and "
                          "D3D11_BIND_DECODER could not be created", (unsigned)W, (unsigned)H);
  }
  hr = V->context->lpVtbl->Map(V->context, (ID3D11Resource *)dyn, 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mp);
  if (FAILED(hr) || (mp.pData == NULL)) {
    dyn->lpVtbl->Release(dyn);
    return VppStop(Y, hr, "the dynamic %ux%u NV12 input texture could not be mapped with D3D11_MAP_WRITE_DISCARD",
                   (unsigned)W, (unsigned)H);
  }
  Info("input %ux%u NV12 dynamic BIND_DECODER: Map RowPitch=%u DepthPitch=%u", (unsigned)W, (unsigned)H,
       (unsigned)mp.RowPitch, (unsigned)mp.DepthPitch);
  for (row = 0u; row < H + H / 2u; row++) {
    memcpy((uint8_t *)mp.pData + (size_t)row * mp.RowPitch, Data + (size_t)row * Pitch, W);
  }
  V->context->lpVtbl->Unmap(V->context, (ID3D11Resource *)dyn, 0u);

  if (CopyToDecoder == 0) {
    R->in[Idx] = dyn;
    return VppRigView(V, R, Idx, R->in[Idx], 0u, Y);
  }
  td.Usage = D3D11_USAGE_DEFAULT;
  td.CPUAccessFlags = 0u;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, NULL, &R->in[Idx]);
  if (FAILED(hr) || (R->in[Idx] == NULL)) {
    dyn->lpVtbl->Release(dyn);
    return VppStop(Y, hr, "the %ux%u NV12 copy target with D3D11_USAGE_DEFAULT and D3D11_BIND_DECODER could not "
                          "be created", (unsigned)W, (unsigned)H);
  }
  V->context->lpVtbl->CopySubresourceRegion(V->context, (ID3D11Resource *)R->in[Idx], 0u, 0u, 0u, 0u,
                                            (ID3D11Resource *)dyn, 0u, NULL);
  dyn->lpVtbl->Release(dyn);
  return VppRigView(V, R, Idx, R->in[Idx], 0u, Y);
}

/* 输出纹理（D3D11_BIND_RENDER_TARGET）、输出视图与读回用的暂存。 */
static int
VppRigOutput (VP_D3D11 *V, VPP_RIG *R, DXGI_FORMAT Fmt, UINT W, UINT H, VPP_WHY *Y)
{
  D3D11_TEXTURE2D_DESC td;
  D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd;
  HRESULT hr;

  R->OW = W;
  R->OH = H;
  memset(&td, 0, sizeof(td));
  td.Width = W;
  td.Height = H;
  td.MipLevels = 1u;
  td.ArraySize = 1u;
  td.Format = Fmt;
  td.SampleDesc.Count = 1u;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_RENDER_TARGET;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, NULL, &R->out);
  if (FAILED(hr) || (R->out == NULL)) {
    return VppStop(Y, hr, "the %ux%u %s output texture with D3D11_BIND_RENDER_TARGET could not be created",
                   (unsigned)W, (unsigned)H, VppFmtName(Fmt));
  }
  memset(&ovd, 0, sizeof(ovd));
  ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
  ovd.Texture2D.MipSlice = 0u;
  hr = V->videoDev->lpVtbl->CreateVideoProcessorOutputView(V->videoDev, (ID3D11Resource *)R->out, R->en, &ovd,
                                                           &R->ov);
  if (FAILED(hr) || (R->ov == NULL)) {
    return VppStop(Y, hr, "the video processor output view on the %ux%u %s texture could not be created",
                   (unsigned)W, (unsigned)H, VppFmtName(Fmt));
  }
  td.Usage = D3D11_USAGE_STAGING;
  td.BindFlags = 0u;
  td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, NULL, &R->stg);
  if (FAILED(hr) || (R->stg == NULL)) {
    return VppStop(Y, hr, "the %ux%u %s staging texture could not be created",
                   (unsigned)W, (unsigned)H, VppFmtName(Fmt));
  }
  return 1;
}

/*
 * 设一路的目标矩形。每次 VideoProcessorBlt 之前，每一路都要显式设：运行时的文档规定，一路的目标矩形
 * 没有设或没有启用时，这一路不向输出写任何数据，本驱动照此办。电脑上的 NVIDIA 显卡在没有设时画满整幅
 * 输出，漏设的程序在那里看不出问题。
 */
static void
VppDest (VP_D3D11 *V, const VPP_RIG *R, UINT Stream, LONG Left, LONG Top, LONG Right, LONG Bottom)
{
  RECT rc;

  rc.left = Left;
  rc.top = Top;
  rc.right = Right;
  rc.bottom = Bottom;
  V->videoCtx->lpVtbl->VideoProcessorSetStreamDestRect(V->videoCtx, R->pp, Stream, TRUE, &rc);
}

/* 前 Streams 路各取自己的输入视图画一次，随后 Flush。 */
static int
VppRigBlt (VP_D3D11 *V, VPP_RIG *R, UINT Streams, UINT OutputIndex, VPP_WHY *Y)
{
  D3D11_VIDEO_PROCESSOR_STREAM st[VPP_STREAMS];
  HRESULT hr;
  UINT i;

  memset(st, 0, sizeof(st));
  for (i = 0u; i < Streams; i++) {
    st[i].Enable = TRUE;
    st[i].OutputIndex = OutputIndex;
    st[i].pInputSurface = R->iv[i];
  }
  hr = V->videoCtx->lpVtbl->VideoProcessorBlt(V->videoCtx, R->pp, R->ov, 0u, Streams, st);
  if (FAILED(hr)) {
    return VppStop(Y, hr, "VideoProcessorBlt with %u stream(s), OutputIndex %u failed",
                   (unsigned)Streams, (unsigned)OutputIndex);
  }
  V->context->lpVtbl->Flush(V->context);
  return 1;
}

/* 带参考帧的一次 VideoProcessorBlt：这一路是当前帧 Cur，过去与将来各一帧（Past、Future）。
   自适应去隔行（速率转换第 0 项）按 D3D11 的要求给这两个数组；数量与判定层报的
   PastFrames、FutureFrames 一致。第 0 项报 0 帧时本函数不该被调用。 */
static int
VppRigBltRefs (VP_D3D11 *V, VPP_RIG *R, UINT OutputIndex,
               ID3D11VideoProcessorInputView *Past, ID3D11VideoProcessorInputView *Cur,
               ID3D11VideoProcessorInputView *Future, VPP_WHY *Y)
{
  D3D11_VIDEO_PROCESSOR_STREAM st;
  HRESULT hr;

  memset(&st, 0, sizeof(st));
  st.Enable = TRUE;
  st.OutputIndex = OutputIndex;
  st.PastFrames = 1u;
  st.FutureFrames = 1u;
  st.ppPastSurfaces = &Past;
  st.pInputSurface = Cur;
  st.ppFutureSurfaces = &Future;
  hr = V->videoCtx->lpVtbl->VideoProcessorBlt(V->videoCtx, R->pp, R->ov, 0u, 1u, &st);
  if (FAILED(hr)) {
    return VppStop(Y, hr, "VideoProcessorBlt with one stream and one past and one future frame, OutputIndex %u "
                   "failed", (unsigned)OutputIndex);
  }
  V->context->lpVtbl->Flush(V->context);
  return 1;
}

/* 把输出拷进暂存并映射。回映射的首地址，NULL = 映射不成。用完调 VppRigUnread。 */
static const uint8_t *
VppRigRead (VP_D3D11 *V, VPP_RIG *R, D3D11_MAPPED_SUBRESOURCE *Mp, VPP_WHY *Y)
{
  HRESULT hr;

  V->context->lpVtbl->CopyResource(V->context, (ID3D11Resource *)R->stg, (ID3D11Resource *)R->out);
  hr = V->context->lpVtbl->Map(V->context, (ID3D11Resource *)R->stg, 0u, D3D11_MAP_READ, 0u, Mp);
  if (FAILED(hr) || (Mp->pData == NULL)) {
    (void)VppStop(Y, hr, "the staging copy of the %ux%u output could not be mapped for reading",
                  (unsigned)R->OW, (unsigned)R->OH);
    return NULL;
  }
  return (const uint8_t *)Mp->pData;
}

static void
VppRigUnread (VP_D3D11 *V, VPP_RIG *R)
{
  V->context->lpVtbl->Unmap(V->context, (ID3D11Resource *)R->stg, 0u);
}

/* ---- 配置、输入图样、期望值与比对 ------------------------------------------------------------------------ */

/* 一路输入的矩形与图样。Shift 见 VprBlockRgb。InFmt、IW、IH 为 0 时取配置的 InFmt 与 IW、IH；
   两层用例的第 1 路用自己的格式与尺寸。UseAlpha、Alpha、UsePixA、PixA 只用于第 1 路起：第 0 路取
   配置的四个同名字段，起点各项与单路用例的写法不变。 */
typedef struct {
  int      UseSrc;
  RECT     Src;
  int      UseDst;              /* 0 = 目标矩形取整幅输出（同样显式设置，见 VppDest） */
  RECT     Dst;
  uint32_t Shift;
  DXGI_FORMAT InFmt;
  UINT     IW, IH;
  int      UseAlpha;
  float    Alpha;
  int      UsePixA;
  uint8_t  PixA;
} VPPSTREAM;

/* 一个配置。旋转、镜像、平面 alpha 与滤镜只作用在第 0 路；有这几项的配置都只有一路。 */
typedef struct {
  const char *Name;
  DXGI_FORMAT InFmt, OutFmt;
  UINT        IW, IH, OW, OH;
  int         Matrix, Full;     /* 输入是 YCbCr 时的矩阵与标称范围 */
  int         OutMatrix, OutFull; /* 输出是 NV12 时的矩阵与标称范围；VppCfg 缺省取 BT.601 有限范围 */
  uint32_t    Rot;              /* D3D11_VIDEO_PROCESSOR_ROTATION */
  int         FlipH, FlipV;     /* ID3D11VideoContext1::VideoProcessorSetStreamMirror */
  UINT        NStreams;
  VPPSTREAM   S[VPP_STREAMS];
  int         UseBg;            /* 设背景色（RGBA 形式）；各路目标矩形之外按它判 */
  uint8_t     BgR, BgG, BgB;
  int         UseAlpha;         /* 第 0 路启用流 alpha（Enable = TRUE），平面 alpha 取 Alpha */
  float       Alpha;
  int         UsePixA;          /* B8G8R8A8 输入的每个像素 alpha 写 PixA（缺省 255）；只在启用流 alpha 时参与混合 */
  uint8_t     PixA;
  int         UseFill;          /* 设 alpha 填充模式 FillMode（D3D11_VIDEO_PROCESSOR_ALPHA_FILL_MODE_*） */
  int         FillMode;
  int         CheckAlpha;       /* BGRA 输出时另判 A 通道等于 WantAlpha */
  uint8_t     WantAlpha;
  int         UseBright, BrightLevel;
  int         UseContrast, ContrastLevel;
  /* 两侧改用 2.0 版颜色空间（ID3D11VideoContext1 的 VideoProcessorSetStreamColorSpace1 与
     VideoProcessorSetOutputColorSpace1）。不设时两侧用 11.1 版结构（VppColorSpace）。本驱动只在两侧都是
     2.0 版时才做原色与传输特性的换算；输出取 G10 时参照另做 2.2 次幂的线性化（VppOutLinear）。 */
  int                   UseCs1;
  DXGI_COLOR_SPACE_TYPE InCs1, OutCs1;
  /* 输入纹理的建法（只用于 NV12 输入）：VPP_IN_INIT = DEFAULT 用法、初始数据给图样；VPP_IN_MAP = DYNAMIC、
     BIND_DECODER、Map 写入；VPP_IN_MAP_COPY = 同 VPP_IN_MAP，再整幅复制进 DEFAULT、BIND_DECODER 的纹理。
     见 VppRigInputMapped。 */
  int                   InPath;
} VPPCFG;

#define VPP_IN_INIT     0
#define VPP_IN_MAP      1
#define VPP_IN_MAP_COPY 2

/* 参照要不要线性化：输出颜色空间是 2.0 版的线性光一档。 */
static int
VppOutLinear (const VPPCFG *C)
{
  return ((C->UseCs1 != 0) && (C->OutCs1 == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709)) ? 1 : 0;
}

/* 两个滤镜的实际系数（Level × Multiplier）；没有启用时是中性值 0 与 1。 */
typedef struct {
  float Bright;
  float Contrast;
} VPPFILTER;

static void
VppCfg (VPPCFG *C, const char *Name, DXGI_FORMAT In, DXGI_FORMAT Out,
        UINT IW, UINT IH, UINT OW, UINT OH, int Matrix, int Full)
{
  memset(C, 0, sizeof(*C));
  C->Name = Name;
  C->InFmt = In;
  C->OutFmt = Out;
  C->IW = IW;
  C->IH = IH;
  C->OW = OW;
  C->OH = OH;
  C->Matrix = Matrix;
  C->Full = Full;
  C->OutMatrix = VPR_M601;
  C->OutFull = VPR_LIMITED;
  C->NStreams = 1u;
}

static void
VppRect (RECT *Rc, LONG Left, LONG Top, LONG Right, LONG Bottom)
{
  Rc->left = Left;
  Rc->top = Top;
  Rc->right = Right;
  Rc->bottom = Bottom;
}

static UINT
VppInPitch (DXGI_FORMAT Fmt, UINT W)
{
  switch (Fmt) {
  case DXGI_FORMAT_P010: return W * 2u;
  case DXGI_FORMAT_YUY2: return W * 2u;
  case DXGI_FORMAT_AYUV: return W * 4u;
  case DXGI_FORMAT_B8G8R8A8_UNORM: return W * 4u;
  default: return W;                 /* NV12 */
  }
}

static size_t
VppInBytesOf (DXGI_FORMAT Fmt, UINT W, UINT H)
{
  UINT pitch = VppInPitch(Fmt, W);

  if ((Fmt == DXGI_FORMAT_NV12) || (Fmt == DXGI_FORMAT_P010)) {
    return (size_t)pitch * (H + H / 2u);
  }
  return (size_t)pitch * H;
}

/* 一路输入实际用的格式、宽、高与 alpha：这一路自己给了值就用它，否则用配置的（起点各项都是后者）。 */
static DXGI_FORMAT
VppStFmt (const VPPCFG *C, UINT S)
{
  return (C->S[S].InFmt != 0) ? C->S[S].InFmt : C->InFmt;
}

static UINT
VppStW (const VPPCFG *C, UINT S)
{
  return (C->S[S].IW != 0u) ? C->S[S].IW : C->IW;
}

static UINT
VppStH (const VPPCFG *C, UINT S)
{
  return (C->S[S].IH != 0u) ? C->S[S].IH : C->IH;
}

static int
VppUseAlpha (const VPPCFG *C, UINT S)
{
  return (S == 0u) ? C->UseAlpha : C->S[S].UseAlpha;
}

static float
VppAlpha (const VPPCFG *C, UINT S)
{
  return (S == 0u) ? C->Alpha : C->S[S].Alpha;
}

static int
VppUsePixA (const VPPCFG *C, UINT S)
{
  return (S == 0u) ? C->UsePixA : C->S[S].UsePixA;
}

static uint8_t
VppPixA (const VPPCFG *C, UINT S)
{
  return (S == 0u) ? C->PixA : C->S[S].PixA;
}

/*
 * 按图样排一路输入的初始数据：格式、宽、高、颜色矩阵与像素 alpha 由调用方给出（第 1 路起可以
 * 用自己的格式与尺寸）。NV12、P010 的色度平面起点在 pitch×Height；色度取 2x2 组左上样本的颜色
 * （块是平坦的，组内四个样本同色）。
 */
static void
VppFillPlane (DXGI_FORMAT InFmt, UINT W, UINT H, int Matrix, int Full, int UsePixA, uint8_t PixA,
              uint32_t Shift, uint8_t *Buf)
{
  UINT pitch = VppInPitch(InFmt, W);
  UINT x, y;

  for (y = 0u; y < H; y++) {
    uint8_t *row = Buf + (size_t)y * pitch;
    for (x = 0u; x < W; x++) {
      uint32_t r, g, b;
      VprBlockRgb(x, y, W, H, Shift, &r, &g, &b);
      switch (InFmt) {
      case DXGI_FORMAT_NV12: {
        uint8_t Yv, Cb, Cr;
        uint8_t *uv = Buf + (size_t)H * pitch;
        VprRgbToYuv(r, g, b, Matrix, Full, &Yv, &Cb, &Cr);
        row[x] = Yv;
        if (((x & 1u) == 0u) && ((y & 1u) == 0u)) {
          uv[(size_t)(y / 2u) * pitch + x] = Cb;
          uv[(size_t)(y / 2u) * pitch + x + 1u] = Cr;
        }
        break;
      }
      case DXGI_FORMAT_P010: {
        uint32_t Yv, Cb, Cr;
        uint16_t *row16 = (uint16_t *)row;
        uint16_t *uv16 = (uint16_t *)(Buf + (size_t)H * pitch);
        VprRgbToYuv10(r, g, b, Matrix, Full, &Yv, &Cb, &Cr);
        row16[x] = (uint16_t)(Yv << 6);
        if (((x & 1u) == 0u) && ((y & 1u) == 0u)) {
          uv16[(size_t)(y / 2u) * (pitch / 2u) + x] = (uint16_t)(Cb << 6);
          uv16[(size_t)(y / 2u) * (pitch / 2u) + x + 1u] = (uint16_t)(Cr << 6);
        }
        break;
      }
      case DXGI_FORMAT_YUY2: {
        uint8_t Y0, Cb0, Cr0, Y1, Cb1, Cr1;
        if ((x & 1u) != 0u) {
          break;                       /* 宏像素在偶数列整四字节写入 */
        }
        VprRgbToYuv(r, g, b, Matrix, Full, &Y0, &Cb0, &Cr0);
        if (x + 1u < W) {
          uint32_t r1, g1, b1;
          VprBlockRgb(x + 1u, y, W, H, Shift, &r1, &g1, &b1);
          VprRgbToYuv(r1, g1, b1, Matrix, Full, &Y1, &Cb1, &Cr1);
        } else {
          Y1 = Y0; Cb1 = Cb0; Cr1 = Cr0;
        }
        row[x * 2u + 0u] = Y0;
        row[x * 2u + 1u] = (uint8_t)((Cb0 + Cb1 + 1u) / 2u);
        row[x * 2u + 2u] = Y1;
        row[x * 2u + 3u] = (uint8_t)((Cr0 + Cr1 + 1u) / 2u);
        break;
      }
      case DXGI_FORMAT_AYUV: {
        uint8_t Yv, Cb, Cr;
        uint8_t *p = row + (size_t)x * 4u;
        VprRgbToYuv(r, g, b, Matrix, Full, &Yv, &Cb, &Cr);
        p[0] = Cr;                     /* AYUV 在内存中的顺序是 V、U、Y、A（V=R8、U=G8、Y=B8、A=A8） */
        p[1] = Cb;
        p[2] = Yv;
        p[3] = 255u;
        break;
      }
      default: {                       /* B8G8R8A8_UNORM */
        uint8_t *p = row + (size_t)x * 4u;
        p[0] = (uint8_t)b; p[1] = (uint8_t)g; p[2] = (uint8_t)r; p[3] = (UsePixA != 0) ? PixA : 255u;
        break;
      }
      }
    }
  }
}

/* 把 8 位 RGB 按输入格式的矩阵转成 YCbCr 再转回来：处理器拿到的是 YCbCr，参照要带上这一次往返的舍入。 */
static void
VppThroughYuv (DXGI_FORMAT InFmt, int Matrix, int Full, uint32_t R, uint32_t G, uint32_t B, uint8_t E[3])
{
  if (VppFmtIsYuv(InFmt) == 0) {
    E[0] = (uint8_t)R; E[1] = (uint8_t)G; E[2] = (uint8_t)B;
  } else if (InFmt == DXGI_FORMAT_P010) {
    uint32_t Yv, Cb, Cr;
    VprRgbToYuv10(R, G, B, Matrix, Full, &Yv, &Cb, &Cr);
    VprYuv10ToRgb(Yv, Cb, Cr, Matrix, Full, &E[0], &E[1], &E[2]);
  } else {
    uint8_t Yv, Cb, Cr;
    VprRgbToYuv(R, G, B, Matrix, Full, &Yv, &Cb, &Cr);
    VprYuvToRgb(Yv, Cb, Cr, Matrix, Full, &E[0], &E[1], &E[2]);
  }
}

static void
VppFillLayerRect (const VPPCFG *C, UINT S, VPR_LAYER_RECT *L)
{
  const VPPSTREAM *St = &C->S[S];

  memset(L, 0, sizeof(*L));
  L->UseSrc = St->UseSrc;
  L->SrcLeft = St->Src.left;
  L->SrcTop = St->Src.top;
  L->SrcRight = St->Src.right;
  L->SrcBottom = St->Src.bottom;
  L->UseDst = St->UseDst;
  L->DstLeft = St->Dst.left;
  L->DstTop = St->Dst.top;
  L->DstRight = St->Dst.right;
  L->DstBottom = St->Dst.bottom;
  L->IW = VppStW(C, S);
  L->IH = VppStH(C, S);
  L->Rot = (S == 0u) ? C->Rot : 0u;
  L->FlipH = (S == 0u) ? C->FlipH : 0;
  L->FlipV = (S == 0u) ? C->FlipV : 0;
}

/*
 * 输出像素 (X,Y) 在第 S 路里的位置：返回含义同 VprLayerPoint。旋转、镜像仅作用在第 0 路。
 */
static int
VppLayerPoint (const VPPCFG *C, UINT S, UINT X, UINT Y, int CheckCenter, uint32_t *Ix, uint32_t *Iy)
{
  VPR_LAYER_RECT lr;

  VppFillLayerRect(C, S, &lr);
  return VprLayerPoint(&lr, C->OW, C->OH, X, Y, CheckCenter, Ix, Iy);
}

/*
 * 输出像素 (X,Y) 的期望值：RGB 输出时是 R、G、B，NV12 输出时是 Y、Cb、Cr（BT.601 有限范围）。
 * 返回 0 表示该像素不参与判定：任一可见层在该点不在块中心，或落在各路目标矩形之外而未设置背景色。
 *
 * 多路叠层时经 VprMultiLayerCenter 从顶层往下检查所有可见层（直到遇到不透明层为止），全部可见层都落在
 * 各自块中心时才计算期望值。混合从底层往上叠：每路颜色按输入矩阵往返、第 0 路再作用滤镜，然后按平面 alpha
 * 乘像素 alpha 与下层混合（未启用流 alpha 时直接覆盖）；底层之下为背景色，未设置背景色时为黑。
 */
static int
VppExpect (const VPPCFG *C, const VPPFILTER *F, UINT X, UINT Y, uint8_t E[3])
{
  VPR_LAYER_RECT layers[VPP_STREAMS];
  float          alphas[VPP_STREAMS];
  uint32_t bg[3] = { 0u, 0u, 0u };
  float    acc[3] = { 0.0f, 0.0f, 0.0f };
  UINT s;
  int k, center, hit = 0;

  if (C->UseBg != 0) {
    bg[0] = C->BgR; bg[1] = C->BgG; bg[2] = C->BgB;
  }
  acc[0] = (float)bg[0]; acc[1] = (float)bg[1]; acc[2] = (float)bg[2];
  for (s = 0u; s < C->NStreams; s++) {
    VppFillLayerRect(C, s, &layers[s]);
    alphas[s] = VprStreamAlpha(VppUseAlpha(C, s), VppAlpha(C, s), VppUsePixA(C, s), VppPixA(C, s));
  }
  center = VprMultiLayerCenter(layers, alphas, C->NStreams, C->OW, C->OH, X, Y);
  if (center == 2) {
    return 0;
  }
  if (center == 0) {
    /* 背景：没有图样，沿用 8 像素的格子取点 */
    if ((C->UseBg == 0) || ((X % VPP_BLK) != (VPP_BLK / 2u)) || ((Y % VPP_BLK) != (VPP_BLK / 2u))) {
      return 0;
    }
    E[0] = (uint8_t)bg[0]; E[1] = (uint8_t)bg[1]; E[2] = (uint8_t)bg[2];
  } else {
    for (s = 0u; s < C->NStreams; s++) {
      const VPPSTREAM *St = &C->S[s];
      const DXGI_FORMAT Fmt = VppStFmt(C, s);
      uint32_t ix = 0u, iy = 0u, r, g, b;
      uint8_t  got[3];
      float    a;

      if (VppLayerPoint(C, s, X, Y, 0, &ix, &iy) == 0) {
        continue;
      }
      VprBlockRgb(ix, iy, VppStW(C, s), VppStH(C, s), St->Shift, &r, &g, &b);
      VppThroughYuv(Fmt, C->Matrix, C->Full, r, g, b, got);
      if (s == 0u) {
        for (k = 0; k < 3; k++) {
          if ((C->UseBright != 0) || (C->UseContrast != 0)) {
            got[k] = (uint8_t)VprFilterRgb(got[k], F->Bright, F->Contrast);
          }
        }
      }
      a = alphas[s];
      for (k = 0; k < 3; k++) {
        acc[k] = (float)got[k] * a + acc[k] * (1.0f - a);
      }
      hit = 1;
    }
    if (hit == 0) {
      return 0;                       /* 最上面那一路盖住而下面没有：不可能，防御性返回 */
    }
    for (k = 0; k < 3; k++) {
      float v = acc[k] + 0.5f;
      E[k] = (uint8_t)((v < 0.0f) ? 0.0f : ((v > 255.0f) ? 255.0f : v));
    }
  }
  if (VppOutLinear(C) != 0) {
    /* 线性光输出：在颜色矩阵之后按 2.2 次幂解码。带 G10 输出的配置只有一路、不设背景色与滤镜。 */
    int k;
    for (k = 0; k < 3; k++) {
      E[k] = (uint8_t)VprGamma22ToLinear8(E[k]);
    }
  }
  if (C->OutFmt == DXGI_FORMAT_NV12) {
    VprRgbToYuv(E[0], E[1], E[2], C->OutMatrix, C->OutFull, &E[0], &E[1], &E[2]);
  }
  return 1;
}

/* 输出像素解码成 8 位 RGB。回 0 = 格式不在表里。 */
static int
VppPixRgb (const uint8_t *Px, DXGI_FORMAT Fmt, uint32_t *R, uint32_t *G, uint32_t *B)
{
  switch (Fmt) {
  case DXGI_FORMAT_B8G8R8A8_UNORM:
    *B = Px[0]; *G = Px[1]; *R = Px[2];
    return 1;
  case DXGI_FORMAT_R8G8B8A8_UNORM:
    *R = Px[0]; *G = Px[1]; *B = Px[2];
    return 1;
  case DXGI_FORMAT_R10G10B10A2_UNORM: {
    uint32_t v = (uint32_t)Px[0] | ((uint32_t)Px[1] << 8) |
                 ((uint32_t)Px[2] << 16) | ((uint32_t)Px[3] << 24);
    *R = VprR10To8(v & 0x3FFu);
    *G = VprR10To8((v >> 10) & 0x3FFu);
    *B = VprR10To8((v >> 20) & 0x3FFu);
    return 1;
  }
  case DXGI_FORMAT_R16G16B16A16_FLOAT: {
    uint16_t hr = (uint16_t)((uint32_t)Px[0] | ((uint32_t)Px[1] << 8));
    uint16_t hg = (uint16_t)((uint32_t)Px[2] | ((uint32_t)Px[3] << 8));
    uint16_t hb = (uint16_t)((uint32_t)Px[4] | ((uint32_t)Px[5] << 8));
    *R = VprF16To8(hr);
    *G = VprF16To8(hg);
    *B = VprF16To8(hb);
    return 1;
  }
  default:
    return 0;
  }
}

/* 从映射的输出里取像素 (X,Y) 的三个分量（次序同 VppExpect）与 alpha（格式没有 8 位 alpha 时回 255）。
   NV12 的色度平面从第 Height 行起，取这个像素所在 2x2 组的那一对。回 0 = 格式不在表里。 */
static int
VppGot (DXGI_FORMAT Fmt, UINT Height, const D3D11_MAPPED_SUBRESOURCE *Mp, UINT X, UINT Y,
        uint32_t G[3], uint32_t *A)
{
  const uint8_t *base = (const uint8_t *)Mp->pData;
  const uint8_t *line = base + (size_t)Y * Mp->RowPitch;

  *A = 255u;
  if (Fmt == DXGI_FORMAT_NV12) {
    const uint8_t *uv = base + (size_t)(Height + Y / 2u) * Mp->RowPitch;
    G[0] = line[X];
    G[1] = uv[X & ~1u];
    G[2] = uv[(X & ~1u) + 1u];
    return 1;
  }
  if (Fmt == DXGI_FORMAT_B8G8R8A8_UNORM) {
    *A = line[(size_t)X * 4u + 3u];
  }
  return VppPixRgb(line + (size_t)X * ((Fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) ? 8u : 4u), Fmt,
                   &G[0], &G[1], &G[2]);
}

static int
VppBeyond (uint32_t Got, uint32_t Want)
{
  uint32_t d = (Got > Want) ? (Got - Want) : (Want - Got);

  return (d > VPP_TOL) ? 1 : 0;
}

/* 取一个滤镜的范围，把整型 Level 换成实际系数。能力没有报这个滤镜、范围读不到或 Level 不在范围内时回 0。 */
static int
VppFilterLevel (const VPP_RIG *R, const char *Name, D3D11_VIDEO_PROCESSOR_FILTER Filter, const char *Label,
                UINT FilterCaps, int Level, float *Actual, VPP_WHY *Y)
{
  D3D11_VIDEO_PROCESSOR_FILTER_RANGE rg;
  HRESULT hr;

  if ((FilterCaps & (1u << (UINT)Filter)) == 0u) {
    return VppStop(Y, S_OK, "GetVideoProcessorCaps does not report the %s filter (FilterCaps=0x%x)",
                   Label, (unsigned)FilterCaps);
  }
  memset(&rg, 0, sizeof(rg));
  hr = R->en->lpVtbl->GetVideoProcessorFilterRange(R->en, Filter, &rg);
  if (FAILED(hr)) {
    return VppStop(Y, hr, "GetVideoProcessorFilterRange for the %s filter failed", Label);
  }
  *Actual = (float)Level * rg.Multiplier;
  Info("%s: %s range min=%d max=%d default=%d multiplier=%f; level %d -> actual value %f",
       Name, Label, rg.Minimum, rg.Maximum, rg.Default, (double)rg.Multiplier, Level, (double)*Actual);
  if ((Level < rg.Minimum) || (Level > rg.Maximum)) {
    return VppStop(Y, S_OK, "the %s level %d of this subtest is outside the reported range %d..%d",
                   Label, Level, rg.Minimum, rg.Maximum);
  }
  return 1;
}

/*
 * 跑一个配置：建对象、设状态、画一次、读回、逐个块中心比对。
 * 回 1 = 全部相符；0 = 画出来但有超差（读数在 INFO）；-1 = 没有画成，*Y 是原因。不写 TEST 行。
 */
static int
VppRun (VP_D3D11 *V, const VPPCFG *C, VPP_WHY *Y)
{
  VPP_RIG R;
  VPPFILTER F;
  D3D11_VIDEO_PROCESSOR_CAPS caps;
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs;
  D3D11_MAPPED_SUBRESOURCE mp;
  ID3D11VideoContext1 *vc1 = NULL;
  const int nv12Out = (C->OutFmt == DXGI_FORMAT_NV12) ? 1 : 0;
  uint32_t bad = 0u, checked = 0u;
  int verdict = -1;
  HRESULT hr;
  UINT s, x, y;

  memset(&R, 0, sizeof(R));
  F.Bright = 0.0f;
  F.Contrast = 1.0f;
  if (VppRigProc(V, &R, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE, C->IW, C->IH, C->OW, C->OH, Y) == 0) {
    goto Cleanup;
  }
  if (VppRigFormats(&R, C->Name, C->InFmt, C->OutFmt, Y) == 0) {
    goto Cleanup;
  }
  memset(&caps, 0, sizeof(caps));
  hr = R.en->lpVtbl->GetVideoProcessorCaps(R.en, &caps);
  if (FAILED(hr)) {
    (void)VppStop(Y, hr, "GetVideoProcessorCaps failed");
    goto Cleanup;
  }
  if (C->NStreams > caps.MaxInputStreams) {
    (void)VppStop(Y, S_OK, "GetVideoProcessorCaps reports MaxInputStreams=%u, this subtest needs %u",
                  (unsigned)caps.MaxInputStreams, (unsigned)C->NStreams);
    goto Cleanup;
  }
  if ((C->UseBright != 0) &&
      (VppFilterLevel(&R, C->Name, D3D11_VIDEO_PROCESSOR_FILTER_BRIGHTNESS, "brightness", caps.FilterCaps,
                      C->BrightLevel, &F.Bright, Y) == 0)) {
    goto Cleanup;
  }
  if ((C->UseContrast != 0) &&
      (VppFilterLevel(&R, C->Name, D3D11_VIDEO_PROCESSOR_FILTER_CONTRAST, "contrast", caps.FilterCaps,
                      C->ContrastLevel, &F.Contrast, Y) == 0)) {
    goto Cleanup;
  }

  for (s = 0u; s < C->NStreams; s++) {
    const DXGI_FORMAT Fmt = VppStFmt(C, s);
    const UINT W = VppStW(C, s), H = VppStH(C, s);
    size_t bytes = VppInBytesOf(Fmt, W, H);
    uint8_t *buf = (uint8_t *)malloc(bytes);
    int ok;

    if (buf == NULL) {
      (void)VppStop(Y, S_OK, "malloc(%u bytes) for the input pattern of stream %u failed", (unsigned)bytes,
                    (unsigned)s);
      goto Cleanup;
    }
    memset(buf, 0, bytes);
    VppFillPlane(Fmt, W, H, C->Matrix, C->Full, VppUsePixA(C, s), VppPixA(C, s), C->S[s].Shift, buf);
    if (C->InPath == VPP_IN_INIT) {
      ok = VppRigInput(V, &R, s, Fmt, W, H, buf, VppInPitch(Fmt, W), Y);
    } else if (Fmt != DXGI_FORMAT_NV12) {
      free(buf);
      (void)VppStop(Y, S_OK, "stream %u has format %s: the mapped input paths need NV12", (unsigned)s,
                    VppFmtName(Fmt));
      goto Cleanup;
    } else {
      ok = VppRigInputMapped(V, &R, s, W, H, buf, VppInPitch(Fmt, W),
                             (C->InPath == VPP_IN_MAP_COPY) ? 1 : 0, Y);
    }
    free(buf);
    if (ok == 0) {
      goto Cleanup;
    }
  }
  if (VppRigOutput(V, &R, C->OutFmt, C->OW, C->OH, Y) == 0) {
    goto Cleanup;
  }

  /* 镜像与 2.0 版颜色空间都是 ID3D11VideoContext1 的方法，用到其一时取一次 */
  if ((C->UseCs1 != 0) || (C->FlipH != 0) || (C->FlipV != 0)) {
    hr = V->videoCtx->lpVtbl->QueryInterface(V->videoCtx, &IID_ID3D11VideoContext1, (void **)&vc1);
    if (FAILED(hr) || (vc1 == NULL)) {
      (void)VppStop(Y, hr, "the video context does not expose ID3D11VideoContext1, which the %s needs",
                    (C->UseCs1 != 0) ? "2.0 color-space calls" : "mirror state");
      goto Cleanup;
    }
  }
  for (s = 0u; s < C->NStreams; s++) {
    const VPPSTREAM *St = &C->S[s];
    RECT rc;
    const D3D11_VIDEO_PROCESSOR_COLOR_SPACE csSt = VppColorSpace(VppFmtIsYuv(VppStFmt(C, s)), C->Matrix, C->Full);

    if (C->UseCs1 != 0) {
      vc1->lpVtbl->VideoProcessorSetStreamColorSpace1(vc1, R.pp, s, C->InCs1);
    } else {
      V->videoCtx->lpVtbl->VideoProcessorSetStreamColorSpace(V->videoCtx, R.pp, s, &csSt);
    }
    /* 每一路都显式设源矩形：不给时取这一路的整幅输入（与 D3D9 一侧的写法相同；电脑显卡对 NV12
       输入缩放时的缺省源矩形与驱动不一致） */
    if (St->UseSrc != 0) {
      rc = St->Src;
    } else {
      rc.left = 0;
      rc.top = 0;
      rc.right = (LONG)VppStW(C, s);
      rc.bottom = (LONG)VppStH(C, s);
    }
    V->videoCtx->lpVtbl->VideoProcessorSetStreamSourceRect(V->videoCtx, R.pp, s, TRUE, &rc);
    if (St->UseDst != 0) {
      VppDest(V, &R, s, St->Dst.left, St->Dst.top, St->Dst.right, St->Dst.bottom);
    } else {
      VppDest(V, &R, s, 0, 0, (LONG)C->OW, (LONG)C->OH);
    }
  }
  if (C->UseCs1 != 0) {
    vc1->lpVtbl->VideoProcessorSetOutputColorSpace1(vc1, R.pp, C->OutCs1);
  } else {
    cs = VppColorSpace(nv12Out, C->OutMatrix, C->OutFull);
    V->videoCtx->lpVtbl->VideoProcessorSetOutputColorSpace(V->videoCtx, R.pp, &cs);
  }
  if (C->UseBg != 0) {
    D3D11_VIDEO_COLOR bk;

    /* 第三个参数 YCbCr 取 FALSE：下面填的是 RGBA 形式。取 TRUE 时同样的四个数会被当成 Y、Cb、Cr、A。 */
    memset(&bk, 0, sizeof(bk));
    bk.RGBA.R = (float)C->BgR / 255.0f;
    bk.RGBA.G = (float)C->BgG / 255.0f;
    bk.RGBA.B = (float)C->BgB / 255.0f;
    bk.RGBA.A = 1.0f;
    V->videoCtx->lpVtbl->VideoProcessorSetOutputBackgroundColor(V->videoCtx, R.pp, FALSE, &bk);
  }
  if (C->Rot != 0u) {
    V->videoCtx->lpVtbl->VideoProcessorSetStreamRotation(V->videoCtx, R.pp, 0u, TRUE,
             (D3D11_VIDEO_PROCESSOR_ROTATION)C->Rot);
  }
  if ((C->FlipH != 0) || (C->FlipV != 0)) {
    vc1->lpVtbl->VideoProcessorSetStreamMirror(vc1, R.pp, 0u, TRUE,
              (C->FlipH != 0) ? TRUE : FALSE, (C->FlipV != 0) ? TRUE : FALSE);
  }
  for (s = 0u; s < C->NStreams; s++) {
    if (VppUseAlpha(C, s) != 0) {
      V->videoCtx->lpVtbl->VideoProcessorSetStreamAlpha(V->videoCtx, R.pp, s, TRUE, VppAlpha(C, s));
    }
  }
  if (C->UseFill != 0) {
    V->videoCtx->lpVtbl->VideoProcessorSetOutputAlphaFillMode(V->videoCtx, R.pp,
              (D3D11_VIDEO_PROCESSOR_ALPHA_FILL_MODE)C->FillMode, 0u);
  }
  if (C->UseBright != 0) {
    V->videoCtx->lpVtbl->VideoProcessorSetStreamFilter(V->videoCtx, R.pp, 0u,
              D3D11_VIDEO_PROCESSOR_FILTER_BRIGHTNESS, TRUE, C->BrightLevel);
  }
  if (C->UseContrast != 0) {
    V->videoCtx->lpVtbl->VideoProcessorSetStreamFilter(V->videoCtx, R.pp, 0u,
              D3D11_VIDEO_PROCESSOR_FILTER_CONTRAST, TRUE, C->ContrastLevel);
  }

  if (VppRigBlt(V, &R, C->NStreams, 0u, Y) == 0) {
    goto Cleanup;
  }
  if (VppRigRead(V, &R, &mp, Y) == NULL) {
    goto Cleanup;
  }
  for (y = 0u; y < C->OH; y++) {
    for (x = 0u; x < C->OW; x++) {
      uint8_t want[3];
      uint32_t got[3], gotA = 255u;
      int missA;

      if (VppExpect(C, &F, x, y, want) == 0) {
        continue;
      }
      if (VppGot(C->OutFmt, C->OH, &mp, x, y, got, &gotA) == 0) {
        VppRigUnread(V, &R);
        (void)VppStop(Y, S_OK, "the output format %s cannot be decoded by the probe", VppFmtName(C->OutFmt));
        goto Cleanup;
      }
      checked++;
      missA = ((C->CheckAlpha != 0) && (VppBeyond(gotA, C->WantAlpha) != 0)) ? 1 : 0;
      if ((VppBeyond(got[0], want[0]) != 0) || (VppBeyond(got[1], want[1]) != 0) ||
          (VppBeyond(got[2], want[2]) != 0) || (missA != 0)) {
        if (bad < 5u) {
          Info("%s: %s %u,%u want %u,%u,%u got %u,%u,%u (diff %+d,%+d,%+d)", C->Name,
               (nv12Out != 0) ? "yuv" : "px", (unsigned)x, (unsigned)y,
               (unsigned)want[0], (unsigned)want[1], (unsigned)want[2],
               (unsigned)got[0], (unsigned)got[1], (unsigned)got[2],
               (int)got[0] - (int)want[0], (int)got[1] - (int)want[1], (int)got[2] - (int)want[2]);
          if (missA != 0) {
            Info("%s: px %u,%u alpha want %u got %u", C->Name, (unsigned)x, (unsigned)y,
                 (unsigned)C->WantAlpha, (unsigned)gotA);
          }
        }
        bad++;
      }
    }
  }
  VppRigUnread(V, &R);
  if (checked == 0u) {
    Info("%s: no block-center pixel was compared (a defect of this subtest's configuration)", C->Name);
    verdict = 0;
  } else if (bad != 0u) {
    Info("%s: %u of %u compared block center(s) beyond tolerance %u", C->Name,
         (unsigned)bad, (unsigned)checked, (unsigned)VPP_TOL);
    verdict = 0;
  } else {
    verdict = 1;
  }

Cleanup:
  if (vc1 != NULL) { vc1->lpVtbl->Release(vc1); }
  VppRigFree(&R);
  return verdict;
}

/* ---- 路径核对：0xE08 的 RGA3 提交计数 ---------------------------------------------------------- */

/*
 * 组入口记下 APP 与开关。起点就有的用例不查表，一次也不读 0xE08；新用例只有登记表里有的
 * 名字才核。带 -anyadapter 时别家显卡上没有本驱动的 RGA3，不核路径、只比像素。
 */
typedef struct {
  int      Enabled;       /* 1 = 这一组核路径（0xE08 读得到，且带 RGA3 段） */
  int      ExpectVpHw;    /* -expect-vphw on|off */
  APP     *App;           /* 发 Escape 用的 APP，组入口记下 */
} VPP_ROUTE_CHECK;

static VPP_ROUTE_CHECK g_vppRoute;

/* 读一次 RGA3 提交计数。回 1 = 读到；0 = 读不到，*Why 写原因（VIDEO_STATE 的版本与长度、NT 码）。 */
static int
VppRga3Read (uint32_t *Count, char *Why, size_t Cap)
{
  uint32_t Version = 0u;

  return VideoStateRga3(g_vppRoute.App, Count, &Version, Why, Cap);
}

/* 组开头调用：带 -anyadapter 时写一行 INFO 说明不核路径；否则先读一次，读到 RGA3 段才核，
   没有这一段（内核的 RGA3 内核段还没并入）时写一行 INFO 并只比像素。 */
static void
VppRouteOpen (APP *A, int AnyAdapter, int ExpectVpHw)
{
  char     Why[240];
  uint32_t Count = 0u;

  memset(&g_vppRoute, 0, sizeof(g_vppRoute));
  g_vppRoute.App = A;
  g_vppRoute.ExpectVpHw = ExpectVpHw;
  if (AnyAdapter != 0) {
    Info("vp: -anyadapter: the paths are not checked (the device is not this driver's adapter)");
    return;
  }
  if (VppRga3Read(&Count, Why, sizeof(Why)) != 0) {
    g_vppRoute.Enabled = 1;
    Info("vp: the RGA3 submit count is read from Escape 0xE08 (now %u); -expect-vphw %s", (unsigned)Count,
         (ExpectVpHw != 0) ? "on" : "off");
  } else {
    Info("route not checked (%s)", Why);
  }
}

/* 组结束调用：清掉状态，同一进程里后面的组（-d3d11e2e）不核路径。 */
static void
VppRouteClose (void)
{
  memset(&g_vppRoute, 0, sizeof(g_vppRoute));
}

/*
 * 一项的判定，N 个配置合成一行 TEST（vp_rotate 三个角、vp_mirror 两个方向、vp_alpha 八种、vp_procamp 两个
 * 滤镜；其余各项 N = 1）。有一个配置画出来但超差判 FAIL；否则有一个没有画成按 VpUnbuilt 判，写第一个没有
 * 画成的原因；全部相符判 PASS。N 大于 1 时每个配置另写一行 INFO，配置的 Name 以 ".<后缀>" 区分。
 *
 * 名字在期望路径表里的项另按 0xE08 的 RGA3 提交计数核对路径：画得成而路径不符判 FAIL，原因写
 * 期望的路径与前后读数。
 */
static void
VppJudge (VP_D3D11 *V, const char *Name, const VPPCFG *Cs, int N)
{
  VPP_WHY  y, first;
  uint32_t path = 0u, before = 0u, after = 0u;
  char     routeWhy[240];
  int      i, r, fails = 0, stops = 0, listed, routeBad = 0;

  memset(&first, 0, sizeof(first));
  routeWhy[0] = '\0';
  listed = VprRouteLookup(Name, &path);
  if ((listed != 0) && (g_vppRoute.Enabled != 0)) {
    if (VppRga3Read(&before, routeWhy, sizeof(routeWhy)) == 0) {
      g_vppRoute.Enabled = 0;
      Info("route: %s: %s; the paths of this case and the ones after are not checked", Name, routeWhy);
      listed = 0;
    }
  }
  for (i = 0; i < N; i++) {
    memset(&y, 0, sizeof(y));
    r = VppRun(V, &Cs[i], &y);
    if (N > 1) {
      Info("%s: %s -> %s", Name, Cs[i].Name, (r == 1) ? "matches" : ((r == 0) ? "differs" : "not drawn"));
    }
    if (r == 0) {
      fails++;
    } else if (r < 0) {
      if (stops == 0) {
        first.Hr = y.Hr;
        if (N > 1) {
          snprintf(first.What, sizeof(first.What), "%.60s: %.170s", Cs[i].Name, y.What);
        } else {
          first = y;
        }
      }
      stops++;
    }
  }
  if ((listed != 0) && (g_vppRoute.Enabled != 0)) {
    if (VppRga3Read(&after, routeWhy, sizeof(routeWhy)) != 0) {
      const uint32_t want = VprRouteExpect(path, g_vppRoute.ExpectVpHw);
      const int      verdict = VprRouteVerdict(want, before, after);

      if (verdict == VPR_ROUTE_NO_JOB) {
        routeBad = 1;
        snprintf(routeWhy, sizeof(routeWhy), "the expected path is RGA3, but the RGA3 submit count of Escape 0xE08 "
                 "did not rise (before %u, after %u)", (unsigned)before, (unsigned)after);
      } else if (verdict == VPR_ROUTE_JOB) {
        routeBad = 1;
        snprintf(routeWhy, sizeof(routeWhy), "the expected path is the GPU, but the RGA3 submit count of Escape "
                 "0xE08 rose (before %u, after %u)", (unsigned)before, (unsigned)after);
      }
      Info("route: %s expected %s: 0xE08 RGA3 submit %u -> %u", Name,
           (want == VPR_PATH_RGA3) ? "RGA3" : "GPU", (unsigned)before, (unsigned)after);
    } else {
      g_vppRoute.Enabled = 0;
      Info("route: %s: %s; the paths of this case and the ones after are not checked", Name, routeWhy);
    }
  }
  if (fails != 0) {
    Test(Name, 0, "the output differs from the CPU reference beyond the per-channel tolerance of 2 (readings above)");
  } else if (stops != 0) {
    VpUnbuilt(V, Name, first.Hr, first.What);
  } else if (routeBad != 0) {
    Test(Name, 0, routeWhy);
  } else {
    Test(Name, 1, "");
  }
}

/*
 * vp_mirror 实际走的那条路：只写一行 INFO，不参与判定、不进 k_vprRoute（那张表只给新用例核路径）。
 * 读数取前端已有的那一份：Escape 0xE08 的 RGA3 提交计数在这一例前后各读一次，升了是 RGA3、没升是
 * GPU。带 -anyadapter（别家显卡上没有本驱动的 RGA3）或读不到时写 unknown 与原因，不猜。
 * 这一行的用途是从下一次上板的原文里直接看出这一例走的是 GPU 还是 RGA3：64×64 的层低于 RGA3 的写
 * 侧最小宽度（RGA3_IN_MIN_W 68），按代码推断应走 GPU，推断要靠这一行变成读数。
 */
static void
VppMirrorRouteLine (const VPPCFG *C, int AnyAdapter, int ReadBefore, uint32_t Before, const char *WhyBefore)
{
  uint32_t After = 0u;
  char     Why[240];

  if (AnyAdapter != 0) {
    Info("VP-PATTERN mirror %ux%u: route unknown (the device is not this driver's adapter)",
         (unsigned)C->IW, (unsigned)C->IH);
    return;
  }
  if (ReadBefore == 0) {
    Info("VP-PATTERN mirror %ux%u: route unknown (before the case: %s)",
         (unsigned)C->IW, (unsigned)C->IH, WhyBefore);
    return;
  }
  Why[0] = '\0';
  if (VppRga3Read(&After, Why, sizeof(Why)) == 0) {
    Info("VP-PATTERN mirror %ux%u: route unknown (after the case: %s)",
         (unsigned)C->IW, (unsigned)C->IH, Why);
    return;
  }
  Info("VP-PATTERN mirror %ux%u: route %s (0xE08 RGA3 submit %u -> %u)", (unsigned)C->IW,
       (unsigned)C->IH, (After != Before) ? "RGA3" : "GPU", (unsigned)Before, (unsigned)After);
}

/*
 * 半浮点输出的两项：两侧都用 2.0 版颜色空间，只差输出的传输特性。输入取 YCBCR_STUDIO_G22_LEFT_P601：本驱动
 * 把 P601 的原色记作 SMPTE170M，换算时按 BT.709 取，与输出的 P709 算同一组有效原色，两项都不做原色换算，
 * 输入矩阵仍是 BT.601 有限范围（与其余各项的参照相同）。vp_fp16_out 输出 G22，两侧传输特性相同，不换算，
 * 参照不线性化；vp_fp16_out_g10 输出 G10，驱动按 2.2 次幂解码到线性光，参照同样线性化。
 * 取不到 ID3D11VideoContext1 时两项都记 SKIP（reason=no_video_context1），不判 FAIL。
 */
static void
VppRunFp16 (VP_D3D11 *V)
{
  static const struct {
    const char           *Name;
    DXGI_COLOR_SPACE_TYPE OutCs;
  } k_fp16[2] = {
    { "vp_fp16_out", DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 },
    { "vp_fp16_out_g10", DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 }
  };
  ID3D11VideoContext1 *vc1 = NULL;
  VPPCFG c;
  HRESULT hr;
  int i;

  hr = V->videoCtx->lpVtbl->QueryInterface(V->videoCtx, &IID_ID3D11VideoContext1, (void **)&vc1);
  if (FAILED(hr) || (vc1 == NULL)) {
    char why[200];

    snprintf(why, sizeof(why), "reason=no_video_context1 (QueryInterface(ID3D11VideoContext1) hr=0x%08lx; "
             "the 2.0 color-space calls need it)", (unsigned long)hr);
    for (i = 0; i < 2; i++) {
      Skip(k_fp16[i].Name, why);
    }
    return;
  }
  vc1->lpVtbl->Release(vc1);
  for (i = 0; i < 2; i++) {
    VppCfg(&c, k_fp16[i].Name, DXGI_FORMAT_NV12, DXGI_FORMAT_R16G16B16A16_FLOAT, 64u, 64u, 64u, 64u,
           VPR_M601, VPR_LIMITED);
    c.UseCs1 = 1;
    c.InCs1 = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
    c.OutCs1 = k_fp16[i].OutCs;
    VppJudge(V, c.Name, &c, 1);
  }
}

/*
 * 高度不是 64 倍数的 NV12 输入，转成同尺寸的 BGRA（不缩放：缩放器的取样核会把 8 像素块的边缘混进块中心），
 * 判据同 vp_nv12_bgra_601。宽 1280 与 640 时每行的块数是 10 的倍数，图样上下相邻的块同色，色度整体错开
 * 本身看不出；错开后最后几行色度读到写入区之外的 0，这些行的块中心呈绿色，判 FAIL。
 *   vp_nv12_h720：DEFAULT 用法、初始数据给图样，1280x720。
 *   vp_nv12_map_dec_h720、vp_nv12_map_dec_h360：DYNAMIC、BIND_DECODER、Map 写入（浏览器交软件解码帧的做法），
 *     1280x720 与 640x360。驱动若把这种纹理的色度放在 行距 × align(H, 64)，按 pData + RowPitch × H 写进的
 *     色度会整体错开，底部几行读到 0 呈绿色。
 *   vp_nv12_map_copy_dec_h720：同上写入后整幅复制进 DEFAULT、BIND_DECODER 的纹理，再作输入。
 */
static void
VppRunTallNv12 (VP_D3D11 *V)
{
  static const struct {
    const char *Name;
    UINT        W, H;
    int         InPath;
  } k_tall[4] = {
    { "vp_nv12_h720", 1280u, 720u, VPP_IN_INIT },
    { "vp_nv12_map_dec_h720", 1280u, 720u, VPP_IN_MAP },
    { "vp_nv12_map_dec_h360", 640u, 360u, VPP_IN_MAP },
    { "vp_nv12_map_copy_dec_h720", 1280u, 720u, VPP_IN_MAP_COPY }
  };
  VPPCFG c;
  int i;

  for (i = 0; i < 4; i++) {
    VppCfg(&c, k_tall[i].Name, DXGI_FORMAT_NV12, DXGI_FORMAT_B8G8R8A8_UNORM, k_tall[i].W, k_tall[i].H,
           k_tall[i].W, k_tall[i].H, VPR_M601, VPR_LIMITED);
    c.InPath = k_tall[i].InPath;
    VppJudge(V, c.Name, &c, 1);
  }
}

/*
 * 新增的十三项：期望路径登记在 k_vprRoute 里。尺寸都不小于 96（RGA3 的尺寸下限），图样与判据
 * 沿用 VppCfg：8x8 平坦块、只比块中心、容差 2。输出是 B8G8R8A8 的几项在本驱动上缺省是 AFBC，
 * 期望 RGA3 依赖执行层第一次交 RGA3 时把它转成线性（见 docs/video/d3d11-video/rga-iep/design.md）。
 */
static void
VppRunRga3 (VP_D3D11 *V)
{
  const DXGI_FORMAT nv12 = DXGI_FORMAT_NV12, bgra = DXGI_FORMAT_B8G8R8A8_UNORM;
  const DXGI_FORMAT rgba = DXGI_FORMAT_R8G8B8A8_UNORM, yuy2 = DXGI_FORMAT_YUY2;
  VPPCFG c;

  VppCfg(&c, "vp_rga_nv12_bgra_709_down", nv12, bgra, 256u, 256u, 128u, 128u, VPR_M709, VPR_LIMITED);
  VppJudge(V, c.Name, &c, 1);
  VppCfg(&c, "vp_rga_nv12_bgra_601_up", nv12, bgra, 128u, 128u, 256u, 256u, VPR_M601, VPR_LIMITED);
  VppJudge(V, c.Name, &c, 1);
  VppCfg(&c, "vp_rga_nv12_bgra_601full", nv12, bgra, 256u, 256u, 256u, 256u, VPR_M601, VPR_FULL);
  VppJudge(V, c.Name, &c, 1);
  /* 两侧都是 BT.709 有限范围：输入的矩阵按下，输出的矩阵由 SetOutputColorSpace 给出 */
  VppCfg(&c, "vp_rga_nv12_nv12_scale", nv12, nv12, 256u, 256u, 128u, 128u, VPR_M709, VPR_LIMITED);
  c.OutMatrix = VPR_M709;
  VppJudge(V, c.Name, &c, 1);
  VppCfg(&c, "vp_rga_bgra_nv12_709", bgra, nv12, 256u, 256u, 256u, 256u, VPR_M601, VPR_LIMITED);
  c.OutMatrix = VPR_M709;
  VppJudge(V, c.Name, &c, 1);
  VppCfg(&c, "vp_rga_rgba_out", nv12, rgba, 256u, 256u, 256u, 256u, VPR_M601, VPR_LIMITED);
  VppJudge(V, c.Name, &c, 1);
  /* 旋转后的宽高与源对调：256x128 转 90 度输出 128x256；同时水平镜像 */
  VppCfg(&c, "vp_rga_rot90_hflip", nv12, bgra, 256u, 128u, 128u, 256u, VPR_M601, VPR_LIMITED);
  c.Rot = 1u;
  c.FlipH = 1;
  VppJudge(V, c.Name, &c, 1);
  VppCfg(&c, "vp_rga_yuy2_rot180", yuy2, bgra, 256u, 256u, 256u, 256u, VPR_M601, VPR_LIMITED);
  c.Rot = 2u;
  VppJudge(V, c.Name, &c, 1);
  /* 交 GPU 的一项：库里 YUY2 的 90 度旋转不在能力之内（lib-rotation） */
  VppCfg(&c, "vp_rga_yuy2_rot90_gpu", yuy2, bgra, 256u, 128u, 128u, 256u, VPR_M601, VPR_LIMITED);
  c.Rot = 1u;
  VppJudge(V, c.Name, &c, 1);
  /* 目标矩形 (16,8)-(272,264)，输出 288x272；矩形之外不判 */
  VppCfg(&c, "vp_rga_target_offset", nv12, nv12, 256u, 256u, 288u, 272u, VPR_M709, VPR_LIMITED);
  c.S[0].UseDst = 1;
  VppRect(&c.S[0].Dst, 16, 8, 272, 264);
  VppJudge(V, c.Name, &c, 1);
  /* 目标矩形 (0,32)-(256,224)：上下留边、背景可见，交 GPU（background） */
  VppCfg(&c, "vp_rga_letterbox_gpu", nv12, bgra, 256u, 256u, 256u, 256u, VPR_M601, VPR_LIMITED);
  c.S[0].UseDst = 1;
  VppRect(&c.S[0].Dst, 0, 32, 256, 224);
  VppJudge(V, c.Name, &c, 1);
  /* 两层：第 0 路 256x256 NV12 整幅（8x8 块中心在 8k+4）；第 1 路 64x64 B8G8R8A8 放大 2 倍到 128x128
     （输出块长 16，块中心相对目标起点偏移 +8），平面 alpha 0.5、像素 alpha 128（下层权重 191/255）。
     目标矩形起点取 (36,36) 使第 1 路的 64 个块中心 (44+16m, 44+16n) 恰好落在第 0 路的块中心上，避开
     第 0 路 NV12 4:2:0 色度在块边界 (8k) 处的跨块插值。平面 alpha 在 RGA3 上按 8 位量化成 128/255，差在容差之内 */
  VppCfg(&c, "vp_rga_two_layer", nv12, bgra, 256u, 256u, 256u, 256u, VPR_M709, VPR_LIMITED);
  c.NStreams = 2u;
  c.S[1].Shift = 1u;
  c.S[1].InFmt = bgra;
  c.S[1].IW = 64u;
  c.S[1].IH = 64u;
  c.S[1].UseDst = 1;
  VppRect(&c.S[1].Dst, 36, 36, 164, 164);
  c.S[1].UseAlpha = 1;
  c.S[1].Alpha = 0.5f;
  c.S[1].UsePixA = 1;
  c.S[1].PixA = 128u;
  VppJudge(V, c.Name, &c, 1);
  VppCfg(&c, "vp_rga_min_96", nv12, bgra, 96u, 96u, 192u, 192u, VPR_M601, VPR_LIMITED);
  VppJudge(V, c.Name, &c, 1);
}

/* 自适应去隔行的两项（-d3d11vp）。两项都只在速率转换第 0 项报 ADAPTIVE 时执行，否则 SKIP：
   没有 IEP2 的适配器（电脑上的别家显卡、本驱动在没有 IEP2 节点时）只报 bob。图样与判据见
   两项各自的注释；绘制只在离屏纹理里，屏上不画。 */

/* 建 n（1～3）张内容相同的 NV12 纹理与各自的输入视图：Data 按行距 Pitch 排，色度紧跟在
   亮度 Pitch×H 字节之后（与 VppRigInput 同一口径）。成功回 1；失败时已建的留在数组里，
   由调用方的收尾放掉，*Y 是原因。 */
static int
VppDeintInputs (VP_D3D11 *V, VPP_RIG *R, UINT W, UINT H, const uint8_t *Data,
                UINT Pitch, UINT N, ID3D11Texture2D *Tex[3],
                ID3D11VideoProcessorInputView *Iv[3], VPP_WHY *Y)
{
  UINT k;

  for (k = 0u; k < N; k++) {
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA sd;
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd;
    HRESULT hr;

    memset(&td, 0, sizeof(td));
    td.Width = W;
    td.Height = H;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_NV12;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = Data;
    sd.SysMemPitch = Pitch;
    hr = V->device->lpVtbl->CreateTexture2D(V->device, &td, &sd, &Tex[k]);
    if (FAILED(hr) || (Tex[k] == NULL)) {
      return VppStop(Y, hr, "the %ux%u NV12 deinterlacing input texture %u could not be created",
                     (unsigned)W, (unsigned)H, (unsigned)k);
    }
    memset(&ivd, 0, sizeof(ivd));
    ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    ivd.Texture2D.MipSlice = 0u;
    ivd.Texture2D.ArraySlice = 0u;
    hr = V->videoDev->lpVtbl->CreateVideoProcessorInputView(V->videoDev, (ID3D11Resource *)Tex[k],
                                                            R->en, &ivd, &Iv[k]);
    if (FAILED(hr) || (Iv[k] == NULL)) {
      return VppStop(Y, hr, "the video processor input view on deinterlacing texture %u could not be created",
                     (unsigned)k);
    }
  }
  return 1;
}

/*
 * vp_deint_adaptive：静止的 4 行周期图样，亮度第 4k、4k+1 行 64，第 4k+2、4k+3 行 192，色度 128；
 * 128x64 的 NV12 三张（内容相同）分别作上一、当前、下一帧。先在速率转换第 0 项（自适应）上按顶场
 * 优先连续处理 5 帧（每帧输出帧号 0、1），取第 5 帧的两次输出；再在第 1 项（bob）上处理同一帧。
 *
 * 判据只看各输出要补出的行：输出帧号 0 是顶场帧，顶场行（4k、4k+2）保留，补出的是 4k+1、4k+3；
 * 输出帧号 1 是底场帧，补出的是 4k、4k+2。每行取 8 个点（x = 8 + 16j）。自适应读数与原值之差
 * 必须不大于 bob 读数与原值之差的一半：本驱动的 bob 把同场相邻两行平均（64 与 192 之间），
 * 这些行的读数都是 128，与原值差 64，所以门限是 32。只判"用了时间方向信息"（比 bob 更近原值），
 * 不判绝对期望（IEP2 在具体图样上的输出没有原文，绝对期望只能上板测）。
 */
static void
VppDeintAdaptive (VP_D3D11 *V)
{
  const char *Name = "vp_deint_adaptive";
  const UINT W = 128u, H = 64u;
  const UINT Frames = 5u;
  const UINT Rows = 32u;              /* 每个输出帧要补的行数：16 个周期 × 2 行 */
  D3D11_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS rc;
  D3D11_VIDEO_PROCESSOR_CAPS vpc;
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs;
  VPP_RIG R, B;
  VPP_WHY y;
  ID3D11Texture2D *Tex[3];
  ID3D11VideoProcessorInputView *Iv[3];
  uint8_t *buf = NULL;
  uint8_t gotA[2][32][8];             /* [输出帧号][要补的行][8 点] 的亮度 */
  uint8_t gotB[2][32][8];             /* bob 的同一些点 */
  UINT nrows[2];
  UINT frame, pass, k, j;
  int judged = 0, badA = 0, badB = 0;
  char why[224];
  HRESULT hr;

  memset(&R, 0, sizeof(R));
  memset(&B, 0, sizeof(B));
  memset(&y, 0, sizeof(y));
  memset(Tex, 0, sizeof(Tex));
  memset(Iv, 0, sizeof(Iv));
  memset(gotA, 0, sizeof(gotA));
  memset(gotB, 0, sizeof(gotB));

  if (VppRigProcAt(V, &R, D3D11_VIDEO_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST, W, H, W, H, 0u,
                   &y) == 0) {
    goto Done;
  }
  /* 第 0 项报不报 ADAPTIVE 决定这项跑不跑：报的是 bob 的适配器与本驱动没有 IEP2 的情形
     只报 bob，按 SKIP 判（不是失败）。 */
  memset(&rc, 0, sizeof(rc));
  hr = R.en->lpVtbl->GetVideoProcessorRateConversionCaps(R.en, 0u, &rc);
  Info("%s: GetVideoProcessorRateConversionCaps(0) hr=0x%08lx ProcessorCaps=0x%x PastFrames=%u "
       "FutureFrames=%u", Name, (unsigned long)hr, (unsigned)rc.ProcessorCaps,
       (unsigned)rc.PastFrames, (unsigned)rc.FutureFrames);
  if (FAILED(hr) ||
      ((rc.ProcessorCaps & (UINT)D3D11_VIDEO_PROCESSOR_PROCESSOR_CAPS_DEINTERLACE_ADAPTIVE) == 0u) ||
      (rc.PastFrames < 1u) || (rc.FutureFrames < 1u)) {
    snprintf(why, sizeof(why), "rate conversion item 0 does not report adaptive deinterlacing with one "
             "previous and one future frame (ProcessorCaps=0x%x PastFrames=%u FutureFrames=%u): "
             "adaptive deinterlacing not reported", (unsigned)rc.ProcessorCaps,
             (unsigned)rc.PastFrames, (unsigned)rc.FutureFrames);
    goto SkipIt;
  }
  /* 对照要第 1 项（bob）的处理器：只有一项的适配器分不出"用了时间方向信息"与"只在场内插值"，
     记 SKIP 并把项数写进原因（不是失败）。 */
  memset(&vpc, 0, sizeof(vpc));
  hr = R.en->lpVtbl->GetVideoProcessorCaps(R.en, &vpc);
  if (FAILED(hr) || (vpc.RateConversionCapsCount < 2u)) {
    snprintf(why, sizeof(why), "rate conversion item 1 (bob) is not reported "
             "(RateConversionCapsCount=%u): adaptive deinterlacing not judged",
             (unsigned)vpc.RateConversionCapsCount);
    goto SkipIt;
  }
  if ((VppRigFormats(&R, Name, DXGI_FORMAT_NV12, DXGI_FORMAT_NV12, &y) == 0) ||
      (VppRigOutput(V, &R, DXGI_FORMAT_NV12, W, H, &y) == 0)) {
    goto Done;
  }
  buf = (uint8_t *)malloc((size_t)W * (H + H / 2u));
  if (buf == NULL) {
    (void)VppStop(&y, S_OK, "malloc for the deinterlacing input pattern failed");
    goto Done;
  }
  /* 图样：4 行一个周期，前两行 64、后两行 192；色度 128（中性） */
  for (k = 0u; k < H + H / 2u; k++) {
    size_t row = (size_t)k;

    if (k < H) {
      memset(buf + row * W, ((k & 3u) < 2u) ? 64u : 192u, W);
    } else {
      memset(buf + row * W, 128, W);
    }
  }
  if (VppDeintInputs(V, &R, W, H, buf, W, 3u, Tex, Iv, &y) == 0) {
    goto Done;
  }
  free(buf);
  buf = NULL;
  /* 输入的格式与颜色空间：601 有限范围；输出也设成 601 有限范围，NV12 进 NV12 出的亮度因此
     原样通过（判据比的就是亮度值） */
  cs = VppColorSpace(1, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetStreamColorSpace(V->videoCtx, R.pp, 0u, &cs);
  cs = VppColorSpace(0, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetOutputColorSpace(V->videoCtx, R.pp, &cs);
  V->videoCtx->lpVtbl->VideoProcessorSetStreamFrameFormat(V->videoCtx, R.pp, 0u,
             D3D11_VIDEO_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST);
  VppDest(V, &R, 0u, 0, 0, (LONG)W, (LONG)H);

  Info("%s: expected IEP2 jobs: %u (one per frame; the second field output of a frame reuses the first)",
       Name, (unsigned)Frames);
  /* 连续 5 帧，每帧输出帧号 0、1；第 5 帧（下标 Frames-1）的输出读回判 */
  for (frame = 0u; frame < Frames; frame++) {
    for (pass = 0u; pass < 2u; pass++) {
      D3D11_MAPPED_SUBRESOURCE m;
      const uint8_t *p;

      if ((VppRigBltRefs(V, &R, pass, Iv[0], Iv[1], Iv[2], &y) == 0) ||
          (VppRigRead(V, &R, &m, &y) == NULL)) {
        goto Done;
      }
      p = (const uint8_t *)m.pData;
      if (frame == Frames - 1u) {
        UINT n = 0u, base;

        /* 输出 0 补 4k+1、4k+3 行；输出 1 补 4k、4k+2 行 */
        for (k = 0u; k < H / 4u; k++) {
          base = k * 4u;
          for (j = 0u; (j < 2u) && (n < Rows); j++, n++) {
            UINT row = base + ((pass == 0u) ? (1u + 2u * j) : (2u * j));
            UINT x;

            for (x = 0u; x < 8u; x++) {
              gotA[pass][n][x] = p[(size_t)row * m.RowPitch + 8u + 16u * x];
            }
          }
        }
        nrows[pass] = n;
      }
      VppRigUnread(V, &R);
    }
  }

  /* bob 对照：第 1 项（bob）的处理器，同一帧、同样两次输出（不带参考帧） */
  if (VppRigProcAt(V, &B, D3D11_VIDEO_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST, W, H, W, H, 1u,
                   &y) == 0) {
    goto Done;
  }
  if ((VppRigView(V, &B, 0u, Tex[1], 0u, &y) == 0) ||
      (VppRigOutput(V, &B, DXGI_FORMAT_NV12, W, H, &y) == 0)) {
    goto Done;
  }
  cs = VppColorSpace(1, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetStreamColorSpace(V->videoCtx, B.pp, 0u, &cs);
  cs = VppColorSpace(0, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetOutputColorSpace(V->videoCtx, B.pp, &cs);
  V->videoCtx->lpVtbl->VideoProcessorSetStreamFrameFormat(V->videoCtx, B.pp, 0u,
             D3D11_VIDEO_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST);
  VppDest(V, &B, 0u, 0, 0, (LONG)W, (LONG)H);
  for (pass = 0u; pass < 2u; pass++) {
    D3D11_MAPPED_SUBRESOURCE m;
    const uint8_t *p;
    UINT n = 0u;

    if ((VppRigBlt(V, &B, 1u, pass, &y) == 0) || (VppRigRead(V, &B, &m, &y) == NULL)) {
      goto Done;
    }
    p = (const uint8_t *)m.pData;
    for (k = 0u; k < H / 4u; k++) {
      UINT base = k * 4u;

      for (j = 0u; (j < 2u) && (n < Rows); j++, n++) {
        UINT row = base + ((pass == 0u) ? (1u + 2u * j) : (2u * j));
        UINT x;

        for (x = 0u; x < 8u; x++) {
          gotB[pass][n][x] = p[(size_t)row * m.RowPitch + 8u + 16u * x];
        }
      }
    }
    nrows[pass] = n;
    VppRigUnread(V, &B);
  }

  /* 判据：自适应与原值之差的两倍不大于 bob 与原值之差（即不超过一半）。原值按行号算：
     4k、4k+1 行 64；4k+2、4k+3 行 192。bob 读数与本驱动的算式不符（差小于 16）的点不计。 */
  for (pass = 0u; pass < 2u; pass++) {
    UINT n = 0u, base;

    for (k = 0u; k < H / 4u; k++) {
      base = k * 4u;
      for (j = 0u; (j < 2u) && (n < nrows[pass]); j++, n++) {
        UINT row = base + ((pass == 0u) ? (1u + 2u * j) : (2u * j));
        uint32_t orig = ((row & 3u) < 2u) ? 64u : 192u;
        UINT x;

        for (x = 0u; x < 8u; x++) {
          uint32_t a = gotA[pass][n][x], b = gotB[pass][n][x];
          uint32_t da = (a > orig) ? (a - orig) : (orig - a);
          uint32_t db = (b > orig) ? (b - orig) : (orig - b);

          if (db < 16u) {
            badB++;
            continue;
          }
          judged++;
          if ((da * 2u) > db) {
            if (badA < 6) {
              Info("%s: OutputIndex=%u row %u x %u: adaptive %u, bob %u, original %u (adaptive is not "
                   "closer than half of bob)", Name, (unsigned)pass, (unsigned)row,
                   (unsigned)(8u + 16u * x), (unsigned)a, (unsigned)b, (unsigned)orig);
            }
            badA++;
          }
        }
      }
    }
  }
  Info("%s: %d judged point(s), %d outside half of bob, %d point(s) where bob is not 64 away from the "
       "original; adaptive sample OutputIndex 0 row 1: %u,%u,%u,%u,%u,%u,%u,%u (original 64), bob same "
       "row: %u,%u,%u,%u,%u,%u,%u,%u", Name, judged, badA, badB,
       (unsigned)gotA[0][0][0], (unsigned)gotA[0][0][1], (unsigned)gotA[0][0][2],
       (unsigned)gotA[0][0][3], (unsigned)gotA[0][0][4], (unsigned)gotA[0][0][5],
       (unsigned)gotA[0][0][6], (unsigned)gotA[0][0][7],
       (unsigned)gotB[0][0][0], (unsigned)gotB[0][0][1], (unsigned)gotB[0][0][2],
       (unsigned)gotB[0][0][3], (unsigned)gotB[0][0][4], (unsigned)gotB[0][0][5],
       (unsigned)gotB[0][0][6], (unsigned)gotB[0][0][7]);

Done:
  free(buf);
  VppRigFree(&B);
  VppRigFree(&R);
  for (k = 0u; k < 3u; k++) {
    if (Iv[k] != NULL) { Iv[k]->lpVtbl->Release(Iv[k]); }
    if (Tex[k] != NULL) { Tex[k]->lpVtbl->Release(Tex[k]); }
  }
  if (y.What[0] != '\0') {
    VpUnbuilt(V, Name, y.Hr, y.What);
  } else if ((judged != 0) && (badA == 0)) {
    Test(Name, 1, "");
  } else {
    Test(Name, 0, "adaptive deinterlacing did not come closer to the original than half of bob on the "
                  "rows each output has to create (readings above)");
  }
  return;

SkipIt:
  VppRigFree(&R);
  Skip(Name, why);
}

/*
 * vp_deint_adaptive_order：128x64 NV12，灰底（亮度 64，色度 128）上一个 16x16 的亮块（亮度 192）。
 * 第 k 帧顶场的块在 x = 8 + 16k（第 24～38 的偶数行）、底场的块在 x = 16 + 16k（第 25～39 的奇数
 * 行），连续 5 帧。每帧以它的上一帧作过去、下一帧作将来（首尾帧取自己）交 IEP2，每帧输出帧号
 * 0、1。判第 3 帧的两个输出：输出帧号 0（顶场帧）亮块的横向质心在 8 + 16×3 + 8 = 64 ± 2，
 * 输出帧号 1（底场帧）在 16 + 16×3 + 8 = 72 ± 2。静止内容两个输出相同、分不出场序，移动的小块
 * 才能判 dst0、dst1 没有取反；每帧只移动一个 16x16 的块，不闪烁，也不在屏上画。
 */
static void
VppDeintAdaptiveOrder (VP_D3D11 *V)
{
  const char *Name = "vp_deint_adaptive_order";
  const UINT W = 128u, H = 64u;
  const UINT Frames = 5u;
  const UINT Judged = 3u;
  const UINT TopY = 24u;              /* 亮块覆盖的 16 行（顶场取其中偶数行、底场取奇数行） */
  D3D11_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS rc;
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs;
  VPP_RIG R;
  VPP_WHY y;
  ID3D11Texture2D *Tex[5];
  ID3D11VideoProcessorInputView *Iv[5];
  uint8_t *buf = NULL;
  uint32_t center[2] = { 0u, 0u };
  uint32_t pixels[2] = { 0u, 0u };
  uint32_t top_x = 0u, bottom_x = 0u;
  UINT frame, pass, k, j;
  char why[224];
  HRESULT hr;

  memset(&R, 0, sizeof(R));
  memset(&y, 0, sizeof(y));
  memset(Tex, 0, sizeof(Tex));
  memset(Iv, 0, sizeof(Iv));

  if (VppRigProcAt(V, &R, D3D11_VIDEO_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST, W, H, W, H, 0u,
                   &y) == 0) {
    goto Done;
  }
  memset(&rc, 0, sizeof(rc));
  hr = R.en->lpVtbl->GetVideoProcessorRateConversionCaps(R.en, 0u, &rc);
  Info("%s: GetVideoProcessorRateConversionCaps(0) hr=0x%08lx ProcessorCaps=0x%x PastFrames=%u "
       "FutureFrames=%u", Name, (unsigned long)hr, (unsigned)rc.ProcessorCaps,
       (unsigned)rc.PastFrames, (unsigned)rc.FutureFrames);
  if (FAILED(hr) ||
      ((rc.ProcessorCaps & (UINT)D3D11_VIDEO_PROCESSOR_PROCESSOR_CAPS_DEINTERLACE_ADAPTIVE) == 0u) ||
      (rc.PastFrames < 1u) || (rc.FutureFrames < 1u)) {
    snprintf(why, sizeof(why), "rate conversion item 0 does not report adaptive deinterlacing with one "
             "previous and one future frame (ProcessorCaps=0x%x PastFrames=%u FutureFrames=%u): "
             "adaptive deinterlacing not reported", (unsigned)rc.ProcessorCaps,
             (unsigned)rc.PastFrames, (unsigned)rc.FutureFrames);
    goto SkipIt;
  }
  if ((VppRigFormats(&R, Name, DXGI_FORMAT_NV12, DXGI_FORMAT_NV12, &y) == 0) ||
      (VppRigOutput(V, &R, DXGI_FORMAT_NV12, W, H, &y) == 0)) {
    goto Done;
  }
  buf = (uint8_t *)malloc((size_t)W * (H + H / 2u));
  if (buf == NULL) {
    (void)VppStop(&y, S_OK, "malloc for the moving-block pattern failed");
    goto Done;
  }
  for (frame = 0u; frame < Frames; frame++) {
    uint32_t xt = 8u + 16u * frame;
    uint32_t xb = 16u + 16u * frame;
    UINT row, x;

    for (row = 0u; row < H + H / 2u; row++) {
      if (row < H) {
        memset(buf + (size_t)row * W, 64, W);
      } else {
        memset(buf + (size_t)row * W, 128, W);
      }
    }
    for (row = TopY; row < TopY + 16u; row++) {
      uint32_t base = ((row & 1u) == 0u) ? xt : xb;

      for (x = 0u; x < 16u; x++) {
        buf[(size_t)row * W + base + x] = 192;
      }
    }
    if (VppDeintInputs(V, &R, W, H, buf, W, 1u, &Tex[frame], &Iv[frame], &y) == 0) {
      goto Done;
    }
  }
  free(buf);
  buf = NULL;
  cs = VppColorSpace(1, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetStreamColorSpace(V->videoCtx, R.pp, 0u, &cs);
  cs = VppColorSpace(0, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetOutputColorSpace(V->videoCtx, R.pp, &cs);
  V->videoCtx->lpVtbl->VideoProcessorSetStreamFrameFormat(V->videoCtx, R.pp, 0u,
             D3D11_VIDEO_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST);
  VppDest(V, &R, 0u, 0, 0, (LONG)W, (LONG)H);

  Info("%s: expected IEP2 jobs: %u (one per frame; the second field output of a frame reuses the first)",
       Name, (unsigned)Frames);
  for (frame = 0u; frame < Frames; frame++) {
    UINT past = (frame > 0u) ? frame - 1u : 0u;
    UINT future = (frame + 1u < Frames) ? frame + 1u : Frames - 1u;

    for (pass = 0u; pass < 2u; pass++) {
      D3D11_MAPPED_SUBRESOURCE m;
      const uint8_t *p;

      if ((VppRigBltRefs(V, &R, pass, Iv[past], Iv[frame], Iv[future], &y) == 0) ||
          (VppRigRead(V, &R, &m, &y) == NULL)) {
        goto Done;
      }
      if (frame == Judged) {
        uint64_t sum = 0u;
        uint32_t n = 0u;

        p = (const uint8_t *)m.pData;
        for (k = 0u; k < H; k++) {
          for (j = 0u; j < W; j++) {
            if (p[(size_t)k * m.RowPitch + j] >= 128u) {
              sum += j;
              n++;
            }
          }
        }
        pixels[pass] = n;
        center[pass] = (n != 0u) ? (uint32_t)(sum / n) : 0u;
      }
      VppRigUnread(V, &R);
    }
  }
  top_x = 8u + 16u * Judged + 8u;
  bottom_x = 16u + 16u * Judged + 8u;
  Info("%s: frame %u OutputIndex 0: centroid x=%u over %u px (want %u +-2); OutputIndex 1: centroid "
       "x=%u over %u px (want %u +-2)", Name, (unsigned)Judged, (unsigned)center[0],
       (unsigned)pixels[0], (unsigned)top_x, (unsigned)center[1], (unsigned)pixels[1],
       (unsigned)bottom_x);

Done:
  free(buf);
  VppRigFree(&R);
  for (k = 0u; k < 5u; k++) {
    if (Iv[k] != NULL) { Iv[k]->lpVtbl->Release(Iv[k]); }
    if (Tex[k] != NULL) { Tex[k]->lpVtbl->Release(Tex[k]); }
  }
  if (y.What[0] != '\0') {
    VpUnbuilt(V, Name, y.Hr, y.What);
  } else if ((pixels[0] != 0u) && (pixels[1] != 0u) &&
             ((center[0] + 2u >= top_x) && (center[0] <= top_x + 2u) &&
              (center[1] + 2u >= bottom_x) && (center[1] <= bottom_x + 2u))) {
    Test(Name, 1, "");
  } else {
    Test(Name, 0, "the bright block of the two outputs is not centered on the field each output carries "
                  "(readings above)"); 
  }
  return;

SkipIt:
  VppRigFree(&R);
  Skip(Name, why);
}

/* -d3d11vp 主入口：选适配器、建设备、跑三十五项。 */
void
VpRunD3d11Vp (APP *A, int anyAdapter, int expectOn)
{
  static const char *k_all[35] = {
    "vp_nv12_bgra_601", "vp_nv12_bgra_709", "vp_full_range", "vp_scale_down", "vp_scale_up",
    "vp_rotate", "vp_mirror", "vp_src_dst_rect", "vp_background", "vp_p010_in",
    "vp_yuy2_in", "vp_ayuv_in", "vp_rgb_in", "vp_rgb10_out", "vp_fp16_out", "vp_fp16_out_g10",
    "vp_nv12_h720", "vp_nv12_map_dec_h720", "vp_nv12_map_dec_h360", "vp_nv12_map_copy_dec_h720",
    "vp_rga_nv12_bgra_709_down", "vp_rga_nv12_bgra_601_up", "vp_rga_nv12_bgra_601full",
    "vp_rga_nv12_nv12_scale", "vp_rga_bgra_nv12_709", "vp_rga_rgba_out", "vp_rga_rot90_hflip",
    "vp_rga_yuy2_rot180", "vp_rga_yuy2_rot90_gpu", "vp_rga_target_offset", "vp_rga_letterbox_gpu",
    "vp_rga_two_layer", "vp_rga_min_96", "vp_deint_adaptive", "vp_deint_adaptive_order"
  };
  static const char *k_rot[3] = { "vp_rotate.90", "vp_rotate.180", "vp_rotate.270" };
  static const char *k_mir[2] = { "vp_mirror.h", "vp_mirror.v" };
  const DXGI_FORMAT nv12 = DXGI_FORMAT_NV12, bgra = DXGI_FORMAT_B8G8R8A8_UNORM;
  VP_D3D11 V;
  VPPCFG c, crot[3], cmir[2];
  const char *Why = NULL;
  uint32_t mirBefore;
  char     mirWhyBefore[240];
  int      mirReadBefore;
  int i;

  memset(&V, 0, sizeof(V));
  V.expectOn = expectOn;
  V.anyAdapter = anyAdapter;
  if (VpD3d11Open(&V, "-d3d11vp", &Why) == 0) {
    for (i = 0; i < (int)(sizeof(k_all) / sizeof(k_all[0])); i++) {
      Skip(k_all[i], Why);
    }
    VpD3d11Close(&V);
    return;
  }
  /* 读 0xE08 的 KMT 设备：带 -anyadapter 时 VpKmtOpen 不开（别家显卡） */
  VpKmtOpen(A, &V);
  VppRouteOpen(A, anyAdapter, A->ExpectVpHw);

  VppCfg(&c, "vp_nv12_bgra_601", nv12, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);
  VppCfg(&c, "vp_nv12_bgra_709", nv12, bgra, 64u, 64u, 64u, 64u, VPR_M709, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);
  /* 全幅的一项矩阵取 709 */
  VppCfg(&c, "vp_full_range", nv12, bgra, 64u, 64u, 64u, 64u, VPR_M709, VPR_FULL);
  VppJudge(&V, c.Name, &c, 1);
  VppCfg(&c, "vp_scale_down", nv12, bgra, 64u, 64u, 32u, 32u, VPR_M601, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);
  VppCfg(&c, "vp_scale_up", nv12, bgra, 64u, 64u, 128u, 128u, VPR_M601, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);
  for (i = 0; i < 3; i++) {
    VppCfg(&crot[i], k_rot[i], nv12, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
    crot[i].Rot = (uint32_t)(i + 1);
  }
  VppJudge(&V, "vp_rotate", crot, 3);
  for (i = 0; i < 2; i++) {
    VppCfg(&cmir[i], k_mir[i], nv12, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
    cmir[i].FlipH = (i == 0) ? 1 : 0;
    cmir[i].FlipV = (i == 1) ? 1 : 0;
  }
  /* 这一例实际走哪条路只多写一行 INFO（VppMirrorRouteLine），不参与判定：前后各读一次 0xE08 的
     RGA3 提交计数，升了是 RGA3、没升是 GPU；读不到时写 unknown 与原因。 */
  mirReadBefore = 0;
  mirBefore = 0u;
  mirWhyBefore[0] = '\0';
  if (anyAdapter == 0) {
    mirReadBefore = VppRga3Read(&mirBefore, mirWhyBefore, sizeof(mirWhyBefore));
  }
  VppJudge(&V, "vp_mirror", cmir, 2);
  VppMirrorRouteLine(&cmir[0], anyAdapter, mirReadBefore, mirBefore, mirWhyBefore);
  /* 源矩形 (0,0)-(32,32) → 目标矩形 (16,16)-(48,48)：平移不缩放；矩形之外没有设背景色，不判 */
  VppCfg(&c, "vp_src_dst_rect", nv12, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  c.S[0].UseSrc = 1;
  VppRect(&c.S[0].Src, 0, 0, 32, 32);
  c.S[0].UseDst = 1;
  VppRect(&c.S[0].Dst, 16, 16, 48, 48);
  VppJudge(&V, c.Name, &c, 1);
  /* 目标矩形 (16,16)-(48,48)、源整帧（缩到 1/2 放在中间）；矩形之外是背景色 (128,0,128) */
  VppCfg(&c, "vp_background", nv12, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  c.S[0].UseDst = 1;
  VppRect(&c.S[0].Dst, 16, 16, 48, 48);
  c.UseBg = 1; c.BgR = 128u; c.BgG = 0u; c.BgB = 128u;
  VppJudge(&V, c.Name, &c, 1);
  VppCfg(&c, "vp_p010_in", DXGI_FORMAT_P010, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);
  VppCfg(&c, "vp_yuy2_in", DXGI_FORMAT_YUY2, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);
  VppCfg(&c, "vp_ayuv_in", DXGI_FORMAT_AYUV, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);
  VppCfg(&c, "vp_rgb_in", bgra, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);
  VppCfg(&c, "vp_rgb10_out", nv12, DXGI_FORMAT_R10G10B10A2_UNORM, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);
  VppRunFp16(&V);
  VppRunTallNv12(&V);
  VppRunRga3(&V);
  VppDeintAdaptive(&V);
  VppDeintAdaptiveOrder(&V);

  VppRouteClose();
  VpKmtClose(A, &V);
  VpD3d11Close(&V);
}

/* ==========================================================================================
 * -d3d11e2e：H.264 解码后经处理器转 BGRA 的端到端一项，与其余六个视频处理项。
 *
 * e2e_h264_bgra：-d3d11dec 的一段 MF 向量逐帧解码，每帧经处理器转 BGRA，与 CPU 按同一份读回的 NV12
 * 换算的结果比。vp_nv12_out：RGB 转 NV12。vp_alpha：平面 alpha 0.5、四种 alpha 填充与 B8G8R8A8 输入的像素 alpha 三种。vp_multi_stream：
 * 两路叠层。vp_deint_bob：两场内容不同的隔行帧，两次 OutputIndex 各取一场。vp_procamp：亮度与对比度
 * 各一值。vp_loop：建、画、拆 50 次，只打印读数。
 *
 * vp_nv12_out、vp_alpha、vp_multi_stream、vp_procamp 是 VppRun 的配置，判据与 -d3d11vp 相同。
 * ========================================================================================== */

/* e2e_h264_bgra：解一段 MF 向量的前几帧进 NV12 纹理数组（每帧一层），逐帧用处理器把那一层转 BGRA，
   与 CPU 按读回的 NV12 换算的结果比。 */
static void
VpE2eH264Bgra (VP_D3D11 *V)
{
  const char *Name = "e2e_h264_bgra";
  const VDV_SEGMENT *Seg = &k_vdv_segments[0];
  VP_PLAN *Plan = &g_plans[VP_MAX_PLANS - 1u];
  VP_DECSET S;                    /* 解码器、NV12 纹理数组、每层一个输出视图与暂存（vdecprobe_d3d11.h） */
  VPP_RIG R;
  VPP_WHY y;
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs;
  const char *what = NULL;
  uint8_t *nv12 = NULL;
  HRESULT hr = S_OK;
  UINT Frame, total, checked = 0u, bad = 0u;
  int drawn = 0;

  if (V->haveH264 == 0) {
    /* 没有 H.264 profile 就建不出解码器。界线同 -d3d11dec。 */
    if ((V->anyAdapter == 0) && (V->expectOn != 0)) {
      Test(Name, 0, "no H.264 decode profile is reported, so no decoder can be built (the H.264 switch is off or "
                    "the driver does not report the profile; with the switch off pass -expect-h264 off)");
    } else {
      Skip(Name, "no H.264 decode profile is reported on this GPU: no decoder can be built");
    }
    return;
  }
  if (VpVectorPrepare(Plan, Seg) == 0) {
    Test(Name, 0, "the vector segment could not be parsed");
    return;
  }
  memset(&S, 0, sizeof(S));
  memset(&R, 0, sizeof(R));
  memset(&y, 0, sizeof(y));
  /* 每帧解进它的表面号那一层（VpD3d11FrameLayer），处理器的输入视图也取那一层 */
  what = VpDecSetBuild(V, &S, Seg->Width, Seg->Height, VpD3d11PlanLayers(Plan), 0, &hr);
  if (what != NULL) {
    (void)VppStop(&y, hr, "%s", what);
    goto Done;
  }
  if ((VppRigProc(V, &R, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE, Seg->Width, Seg->Height, Seg->Width, Seg->Height,
                  &y) == 0) ||
      (VppRigOutput(V, &R, DXGI_FORMAT_B8G8R8A8_UNORM, Seg->Width, Seg->Height, &y) == 0)) {
    goto Done;
  }
  /* 输入按 BT.601 有限范围解读：CPU 一侧用同一个矩阵换算读回的 NV12，两边比的只是处理器的换算 */
  cs = VppColorSpace(1, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetStreamColorSpace(V->videoCtx, R.pp, 0u, &cs);
  cs = VppColorSpace(0, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetOutputColorSpace(V->videoCtx, R.pp, &cs);

  total = Plan->FrameCount;
  if (total > 4u) {
    total = 4u;                   /* 每帧都解码、转换、读回两次，前 4 帧含关键帧与参考它的帧 */
  }
  for (Frame = 0u; Frame < total; Frame++) {
    D3D11_MAPPED_SUBRESOURCE m;
    const uint8_t *p;
    size_t pitch;
    UINT Layer = VpD3d11FrameLayer(&Plan->Frame[Frame]);
    UINT px, py;

    if (Layer >= S.layers) {
      (void)VppStop(&y, S_OK, "frame %u wants layer %u of a %u-layer decode texture", (unsigned)Frame,
                    (unsigned)Layer, (unsigned)S.layers);
      goto Done;
    }
    if (VpD3d11DecodeFrame(V, S.dec, S.view[Layer], &Plan->Frame[Frame], &hr, &what) == 0) {
      (void)VppStop(&y, hr, "frame %u: %s", (unsigned)Frame, (what != NULL) ? what : "the decoder did not accept it");
      goto Done;
    }
    p = VpD3d11CopyMapRead(V, S.tex, Layer, S.staging, &m, &hr);
    if (p == NULL) {
      (void)VppStop(&y, hr, "frame %u: layer %u of the decoded NV12 could not be copied and mapped back",
                    (unsigned)Frame, (unsigned)Layer);
      goto Done;
    }
    /* 留一份读回的 NV12：下面 BGRA 的映射用另一块暂存，这一块要先解除映射 */
    pitch = (size_t)m.RowPitch;
    if (nv12 == NULL) {
      nv12 = (uint8_t *)malloc(pitch * (Seg->Height + Seg->Height / 2u));
    }
    if (nv12 == NULL) {
      V->context->lpVtbl->Unmap(V->context, (ID3D11Resource *)S.staging, 0u);
      (void)VppStop(&y, S_OK, "malloc for the read-back NV12 failed");
      goto Done;
    }
    memcpy(nv12, p, pitch * (Seg->Height + Seg->Height / 2u));
    V->context->lpVtbl->Unmap(V->context, (ID3D11Resource *)S.staging, 0u);

    if (VppRigView(V, &R, 0u, S.tex, Layer, &y) == 0) {
      goto Done;
    }
    VppDest(V, &R, 0u, 0, 0, (LONG)Seg->Width, (LONG)Seg->Height);
    if ((VppRigBlt(V, &R, 1u, 0u, &y) == 0) || (VppRigRead(V, &R, &m, &y) == NULL)) {
      goto Done;
    }
    drawn = 1;
    /* 一比一：每 8 像素取一点，色度取这一点所在 2x2 组的那一对 */
    for (py = VPP_BLK / 2u; py < Seg->Height; py += VPP_BLK) {
      for (px = VPP_BLK / 2u; px < Seg->Width; px += VPP_BLK) {
        uint8_t Yv = nv12[(size_t)py * pitch + px];
        uint8_t Cb = nv12[(size_t)(Seg->Height + py / 2u) * pitch + (px & ~1u)];
        uint8_t Cr = nv12[(size_t)(Seg->Height + py / 2u) * pitch + (px & ~1u) + 1u];
        uint8_t want[3];
        uint32_t got[3], gotA;

        VprYuvToRgb(Yv, Cb, Cr, VPR_M601, VPR_LIMITED, &want[0], &want[1], &want[2]);
        (void)VppGot(DXGI_FORMAT_B8G8R8A8_UNORM, Seg->Height, &m, px, py, got, &gotA);
        checked++;
        if ((VppBeyond(got[0], want[0]) != 0) || (VppBeyond(got[1], want[1]) != 0) ||
            (VppBeyond(got[2], want[2]) != 0)) {
          if (bad < 5u) {
            Info("%s: frame %u layer %u px %u,%u nv12 %u,%u,%u want %u,%u,%u got %u,%u,%u", Name, (unsigned)Frame,
                 (unsigned)Layer, (unsigned)px, (unsigned)py, (unsigned)Yv, (unsigned)Cb, (unsigned)Cr,
                 (unsigned)want[0], (unsigned)want[1], (unsigned)want[2],
                 (unsigned)got[0], (unsigned)got[1], (unsigned)got[2]);
          }
          bad++;
        }
      }
    }
    VppRigUnread(V, &R);
  }
  Info("%s: %u frame(s), %u of %u compared pixel(s) beyond tolerance %u", Name, (unsigned)total, (unsigned)bad,
       (unsigned)checked, (unsigned)VPP_TOL);

Done:
  if (nv12 != NULL) { free(nv12); }
  VppRigFree(&R);
  VpDecSetFree(&S);
  VpPlanReset(Plan);
  if (y.What[0] != '\0') {
    VpUnbuilt(V, Name, y.Hr, y.What);
  } else if ((drawn == 0) || (checked == 0u)) {
    Test(Name, 0, "no frame was decoded and compared");
  } else if (bad != 0u) {
    Test(Name, 0, "the video processor BGRA differs from the CPU conversion of the read-back NV12 beyond "
                  "tolerance 2 (readings above)");
  } else {
    Test(Name, 1, "");
  }
}

/*
 * vp_deint_bob：一帧隔行的 NV12，两场内容不同；两次 VideoProcessorBlt 的 OutputIndex 取 0、1，各应得到一场。
 *
 * 图样按 8 行一条带：带 b 里顶场的行（偶数行）是第 2b 号块色，底场的行（奇数行）是第 2b+1 号块色。色度按
 * 隔行 4:2:0 排：色度第 c 行属于第 c&1 场，对应亮度的带是 c/4。这样同一条带里同一场的各行同色，bob 在场内
 * 补行时用到的行都在带里，带中心那一行的期望值与补行的算法无关。帧格式是顶场优先：OutputIndex 0 应是顶场
 * 的颜色，1 应是底场的颜色。把两场混在一起的实现，两次得到的都是两种颜色的平均。
 */
static void
VpE2eDeint (VP_D3D11 *V)
{
  const char *Name = "vp_deint_bob";
  const UINT W = 64u, H = 64u;
  D3D11_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS rc;
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs;
  VPP_RIG R;
  VPP_WHY y;
  uint8_t *buf = NULL;
  uint32_t first[2][3];
  int own[2] = { 0, 0 };          /* 第 pass 次输出里与"这一次该得到的那一场"相符的点数 */
  int other[2] = { 0, 0 };        /* 与另一场相符的点数 */
  int points = 0;
  int pass, ok;
  HRESULT hr;
  UINT row, x;

  memset(&R, 0, sizeof(R));
  memset(&y, 0, sizeof(y));
  memset(first, 0, sizeof(first));
  if (VppRigProc(V, &R, D3D11_VIDEO_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST, W, H, W, H, &y) == 0) {
    goto Done;
  }
  /* bob 去隔行报在速率转换能力的 ProcessorCaps 里，不在 GetVideoProcessorCaps 的 FeatureCaps 里 */
  memset(&rc, 0, sizeof(rc));
  hr = R.en->lpVtbl->GetVideoProcessorRateConversionCaps(R.en, 0u, &rc);
  Info("%s: GetVideoProcessorRateConversionCaps(0) hr=0x%08lx ProcessorCaps=0x%x PastFrames=%u FutureFrames=%u",
       Name, (unsigned long)hr, (unsigned)rc.ProcessorCaps, (unsigned)rc.PastFrames, (unsigned)rc.FutureFrames);
  if (FAILED(hr) || ((rc.ProcessorCaps & (UINT)D3D11_VIDEO_PROCESSOR_PROCESSOR_CAPS_DEINTERLACE_BOB) == 0u)) {
    (void)VppStop(&y, hr, "GetVideoProcessorRateConversionCaps(0) does not report DEINTERLACE_BOB "
                          "(ProcessorCaps=0x%x)", (unsigned)rc.ProcessorCaps);
    goto Done;
  }
  buf = (uint8_t *)malloc((size_t)W * (H + H / 2u));
  if (buf == NULL) {
    (void)VppStop(&y, S_OK, "malloc for the interlaced input pattern failed");
    goto Done;
  }
  for (row = 0u; row < H; row++) {
    uint32_t idx = ((row / VPP_BLK) * 2u + (row & 1u)) % 10u;
    uint8_t Yv, Cb, Cr;

    VprRgbToYuv(k_vpbRgb[idx][0], k_vpbRgb[idx][1], k_vpbRgb[idx][2], VPR_M601, VPR_LIMITED, &Yv, &Cb, &Cr);
    memset(buf + (size_t)row * W, Yv, W);
  }
  for (row = 0u; row < H / 2u; row++) {
    uint32_t idx = ((row / (VPP_BLK / 2u)) * 2u + (row & 1u)) % 10u;
    uint8_t Yv, Cb, Cr;

    VprRgbToYuv(k_vpbRgb[idx][0], k_vpbRgb[idx][1], k_vpbRgb[idx][2], VPR_M601, VPR_LIMITED, &Yv, &Cb, &Cr);
    for (x = 0u; x < W; x += 2u) {
      buf[(size_t)(H + row) * W + x] = Cb;
      buf[(size_t)(H + row) * W + x + 1u] = Cr;
    }
  }
  ok = VppRigInput(V, &R, 0u, DXGI_FORMAT_NV12, W, H, buf, W, &y);
  free(buf);
  if ((ok == 0) || (VppRigOutput(V, &R, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, &y) == 0)) {
    goto Done;
  }
  cs = VppColorSpace(1, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetStreamColorSpace(V->videoCtx, R.pp, 0u, &cs);
  cs = VppColorSpace(0, VPR_M601, VPR_LIMITED);
  V->videoCtx->lpVtbl->VideoProcessorSetOutputColorSpace(V->videoCtx, R.pp, &cs);
  V->videoCtx->lpVtbl->VideoProcessorSetStreamFrameFormat(V->videoCtx, R.pp, 0u,
             D3D11_VIDEO_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST);
  VppDest(V, &R, 0u, 0, 0, (LONG)W, (LONG)H);

  for (pass = 0; pass < 2; pass++) {
    D3D11_MAPPED_SUBRESOURCE m;

    if ((VppRigBlt(V, &R, 1u, (UINT)pass, &y) == 0) || (VppRigRead(V, &R, &m, &y) == NULL)) {
      goto Done;
    }
    points = 0;
    for (row = VPP_BLK / 2u; row < H; row += VPP_BLK) {
      for (x = VPP_BLK / 2u; x < W; x += VPP_BLK) {
        uint32_t band = row / VPP_BLK;
        uint32_t got[3], gotA;
        int f;

        (void)VppGot(DXGI_FORMAT_B8G8R8A8_UNORM, H, &m, x, row, got, &gotA);
        if (points == 0) {
          first[pass][0] = got[0]; first[pass][1] = got[1]; first[pass][2] = got[2];
        }
        points++;
        for (f = 0; f < 2; f++) {
          uint32_t idx = (band * 2u + (uint32_t)f) % 10u;
          uint8_t want[3];

          VppThroughYuv(DXGI_FORMAT_NV12, VPR_M601, VPR_LIMITED, k_vpbRgb[idx][0], k_vpbRgb[idx][1],
                        k_vpbRgb[idx][2], want);
          if ((VppBeyond(got[0], want[0]) == 0) && (VppBeyond(got[1], want[1]) == 0) &&
              (VppBeyond(got[2], want[2]) == 0)) {
            if (f == pass) {
              own[pass]++;
            } else {
              other[pass]++;
            }
          }
        }
      }
    }
    VppRigUnread(V, &R);
    /* 第 0 条带：顶场是黑 (0,0,0)，底场是白 (255,255,255) */
    Info("%s: OutputIndex=%d (%s field): %d band center(s), %d match that field, %d match the other field; "
         "px 4,4 got %u,%u,%u (top field 0,0,0, bottom field 255,255,255)", Name, pass,
         (pass == 0) ? "top" : "bottom", points, own[pass], other[pass],
         (unsigned)first[pass][0], (unsigned)first[pass][1], (unsigned)first[pass][2]);
  }

Done:
  VppRigFree(&R);
  if (y.What[0] != '\0') {
    VpUnbuilt(V, Name, y.Hr, y.What);
  } else if ((points != 0) && (own[0] == points) && (own[1] == points)) {
    Test(Name, 1, "");
  } else if ((own[0] == points) && (other[1] == points)) {
    Test(Name, 0, "OutputIndex 1 gives the same field as OutputIndex 0: the second field is not selected "
                  "(readings above)");
  } else {
    Test(Name, 0, "OutputIndex 0 and 1 do not give the top and the bottom field of the interlaced frame "
                  "(readings above)");
  }
}

/* vp_loop：建一套处理器对象、画一帧、拆掉，50 次。每轮打印纹理与视图的引用数、本进程的私有字节数与句柄数。
   每轮都建得出来、画得成时只打印读数，不计 pass 也不计 fail；否则按 VpUnbuilt 判。 */
static void
VpE2eLoop (VP_D3D11 *V)
{
  const char *Name = "vp_loop";
  const UINT W = 64u, H = 64u;
  VPP_WHY y;
  unsigned long long priv0 = 0ull, priv = 0ull;
  unsigned long handles0 = 0ul, handles = 0ul;
  int round, ok = 1;

  memset(&y, 0, sizeof(y));
  VpProcReading(&priv0, &handles0);
  Info("%s: create/draw/destroy x50, %ux%u NV12 -> BGRA; prints readings only, no pass/fail when every round "
       "draws (before: private bytes %llu, handles %lu)", Name, (unsigned)W, (unsigned)H, priv0, handles0);
  for (round = 0; (round < 50) && (ok != 0); round++) {
    VPP_RIG R;

    memset(&R, 0, sizeof(R));
    ok = VppRigProc(V, &R, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE, W, H, W, H, &y);
    ok = (ok != 0) && (VppRigInput(V, &R, 0u, DXGI_FORMAT_NV12, W, H, NULL, 0u, &y) != 0);
    ok = (ok != 0) && (VppRigOutput(V, &R, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, &y) != 0);
    if (ok != 0) {
      VppDest(V, &R, 0u, 0, 0, (LONG)W, (LONG)H);
      ok = VppRigBlt(V, &R, 1u, 0u, &y);
    }
    if (ok != 0) {
      ULONG rcTex, rcView;

      rcTex = R.in[0]->lpVtbl->AddRef(R.in[0]);       /* AddRef 回增后的引用数；随即 Release 抵消 */
      (void)R.in[0]->lpVtbl->Release(R.in[0]);
      rcView = R.iv[0]->lpVtbl->AddRef(R.iv[0]);
      (void)R.iv[0]->lpVtbl->Release(R.iv[0]);
      VpProcReading(&priv, &handles);
      Info("%s: round %d refcount tex=%lu view=%lu private bytes %llu handles %lu", Name, round,
           (unsigned long)rcTex, (unsigned long)rcView, priv, handles);
    } else {
      Info("%s: stopped in round %d", Name, round);
    }
    VppRigFree(&R);
  }
  if (ok == 0) {
    VpUnbuilt(V, Name, y.Hr, y.What);
    return;
  }
  V->context->lpVtbl->Flush(V->context);
  VpProcReading(&priv, &handles);
  Info("%s: 50 rounds completed; private bytes %llu -> %llu (%+lld), handles %lu -> %lu", Name, priv0, priv,
       (long long)(priv - priv0), handles0, handles);
}

/* -d3d11e2e 主入口：选适配器、建设备、取 H.264 profile、跑七项。 */
void
VpRunD3d11E2e (APP *A, int anyAdapter, int expectOn)
{
  static const char *k_all[7] = { "e2e_h264_bgra", "vp_nv12_out", "vp_alpha", "vp_multi_stream",
                                  "vp_deint_bob", "vp_procamp", "vp_loop" };
  static const char *k_alpha[5] = { "vp_alpha.plane-0.5", "vp_alpha.fill-opaque", "vp_alpha.fill-background",
                                    "vp_alpha.fill-destination", "vp_alpha.fill-source-stream" };
  static const char *k_pixa[3] = { "vp_alpha.pixel-0.5", "vp_alpha.pixel-plane", "vp_alpha.pixel-disabled" };
  static const int k_fill[5] = { 0, D3D11_VIDEO_PROCESSOR_ALPHA_FILL_MODE_OPAQUE,
                                 D3D11_VIDEO_PROCESSOR_ALPHA_FILL_MODE_BACKGROUND,
                                 D3D11_VIDEO_PROCESSOR_ALPHA_FILL_MODE_DESTINATION,
                                 D3D11_VIDEO_PROCESSOR_ALPHA_FILL_MODE_SOURCE_STREAM };
  const DXGI_FORMAT nv12 = DXGI_FORMAT_NV12, bgra = DXGI_FORMAT_B8G8R8A8_UNORM;
  VP_D3D11 V;
  VPPCFG c, calpha[8], camp[2];
  const char *Why = NULL;
  int i;

  (void)A;
  memset(&V, 0, sizeof(V));
  V.expectOn = expectOn;
  V.anyAdapter = anyAdapter;
  if (VpD3d11Open(&V, "-d3d11e2e", &Why) == 0) {
    for (i = 0; i < 7; i++) {
      Skip(k_all[i], Why);
    }
    VpD3d11Close(&V);
    return;
  }
  (void)VpD3d11GrabH264(&V);

  VpE2eH264Bgra(&V);

  VppCfg(&c, "vp_nv12_out", bgra, nv12, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  VppJudge(&V, c.Name, &c, 1);

  /* 平面 alpha 0.5 一次：与黑色背景混合，RGB 减半。四种 alpha 填充各一次：RGB 不变；OPAQUE 另判输出的
     A 通道是 255。 */
  for (i = 0; i < 5; i++) {
    VppCfg(&calpha[i], k_alpha[i], nv12, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
    if (i == 0) {
      calpha[i].UseAlpha = 1;
      calpha[i].Alpha = 0.5f;
    } else {
      calpha[i].UseFill = 1;
      calpha[i].FillMode = k_fill[i];
    }
  }
  calpha[1].CheckAlpha = 1;
  calpha[1].WantAlpha = 255u;
  /* B8G8R8A8 输入、每个像素 alpha 128 的三次：平面 alpha 1.0 期望 50%；平面 alpha 0.5 期望 25%（两者之积，
     取较小的一个会得 50%）；不启用流 alpha 时不混合，RGB 不变。 */
  for (i = 0; i < 3; i++) {
    VppCfg(&calpha[5 + i], k_pixa[i], bgra, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
    calpha[5 + i].UsePixA = 1;
    calpha[5 + i].PixA = 128u;
    calpha[5 + i].UseAlpha = (i < 2) ? 1 : 0;
    calpha[5 + i].Alpha = (i == 1) ? 0.5f : 1.0f;
  }
  VppJudge(&V, "vp_alpha", calpha, 8);

  /* 两路：第 0 路铺满整幅；第 1 路的块色错一位，只把自己的右半幅画到输出的右半幅。左半幅应是第 0 路，
     右半幅应是第 1 路；只画出其中一路时有一半对不上。 */
  VppCfg(&c, "vp_multi_stream", nv12, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  c.NStreams = 2u;
  c.S[1].Shift = 1u;
  c.S[1].UseSrc = 1;
  VppRect(&c.S[1].Src, 32, 0, 64, 64);
  c.S[1].UseDst = 1;
  VppRect(&c.S[1].Dst, 32, 0, 64, 64);
  VppJudge(&V, c.Name, &c, 1);

  VpE2eDeint(&V);

  VppCfg(&camp[0], "vp_procamp.brightness", nv12, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  camp[0].UseBright = 1;
  camp[0].BrightLevel = 32;
  VppCfg(&camp[1], "vp_procamp.contrast", nv12, bgra, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
  camp[1].UseContrast = 1;
  camp[1].ContrastLevel = 160;
  VppJudge(&V, "vp_procamp", camp, 2);

  VpE2eLoop(&V);

  VpD3d11Close(&V);
}

#endif /* VDECPROBE_VP_PURE */
#endif /* VDECPROBE_VP_H */
