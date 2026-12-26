/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_vpp.c：视频处理组：-d3d9vp/-dxvahd 与 -d3d11vp 的 CPU 参照、RGA3 与 IEP2 的写表与分类
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunVpp 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * RGA3 探针的纯逻辑（vdecprobe_rga3.h）覆盖拷贝写表的生成（128x64 一张与参考脚本 [J] 第 2 节
 * 的 48 个写值逐个相等，1280x720 一张与同一字段来源参数化后的期望逐个相等，尺寸、行距与
 * 0x1BC 的边界另核）、参数越界的拒绝、提交私有数据的头与地址条目的标志位、输入图样与 [J]
 * 第 3 节的样本、读回的五类分类（含 OTHER 的首差偏移）、VIDEO_STATE 第 9 版三段的偏移表与
 * 两核段的取数、-rga3reject 的五张坏表与 -rga3fault 的肇事表（以好表为底每张只改一处，预留区
 * 地址与肇事地址用开发板实测的取值）以及两核 Reject 合计增量、肇事核与一轮故障隔离的增量判定
 * （含 32 位回绕）。
 * IEP2 探针的纯逻辑（vdecprobe_iep2.h）覆盖 60 个配置寄存器写表的生成（I1O1T 一张与参考脚本 [I]
 * 第 2 节的写值逐个相等，BYPASS 一张只有 0x040 不同；60 个偏移与单测自写的一份清单逐个相等）、参数
 * 越界的拒绝、提交私有数据的头与 18 个地址条目的标志位、两种输入图样、读回的三类分类（含 OTHER 的
 * 首差偏移与 UNCHANGED 的优先）、-iep2reject 的四张坏表与 -iep2fault 的肇事表（以好表为底每张只改
 * 一处）以及 VIDEO_STATE 第 10 版 IEP2 段的偏移表。
 */
#include "vdecprobe_test_priv.h"
/* vdecprobe_vp.h 的纯函数部分（颜色矩阵、图样、半浮点与 10 位换算）：只测这一部分，
   GPU 部分编在 vdecprobe.exe 里。手算值与系数表见该文件的注释。 */
#define VDECPROBE_VP_PURE
#include "vdecprobe_vp.h"

/* vdecprobe_rga3.h 的纯逻辑部分（拷贝写表的生成、输入图样、读回的分类与 VIDEO_STATE 第 9 版
   的偏移表）：只编入这一段，-rga3 组的设备部分编在 vdecprobe.exe 里。 */
#define VDECPROBE_RGA3_PURE
#include "vdecprobe_rga3.h"
#undef VDECPROBE_RGA3_PURE

/* vdecprobe_iep2.h 的纯逻辑部分（60 个配置寄存器写表的生成、两种输入图样、读回的分类、地址标志、
   提交私有数据的填写与四张坏表、肇事表）：只编入这一段，-iep2 三组的设备部分编在 vdecprobe.exe 里。 */
#define VDECPROBE_IEP2_PURE
#include "vdecprobe_iep2.h"
#undef VDECPROBE_IEP2_PURE

/* vdecprobe_d3d9vp.h 的纯逻辑部分（渐变、取样、颜色矩阵、缩放取点、叠层与
   容差）：只编入纯函数段，-d3d9vp 与 -dxvahd 两组编在 vdecprobe.exe 里。 */
#define VDECPROBE_D3D9VP_PURE
#include "vdecprobe_d3d9vp.h"
#undef VDECPROBE_D3D9VP_PURE

/* ---- -d3d9vp 与 -dxvahd 的 CPU 参照 ------------------------------------------------------------------------ */

/* 取样、颜色矩阵、缩放取点、叠层与容差。输入取探针实际交进 DXVA2 与 DXVA-HD 的
   值：BT.601 与 BT.709、限范围（16～235）、320×240 的 NV12 与 YUY2、一比一与放大
   2 倍；颜色矩阵的已知值取 -d3d11vp 的同一条（601 的 (65,100,212) 是 75% 红，
   709 的 (51,109,212) 也是 75% 红）。渐变与叠层的期望值按公式手算。 */
static void
TestD3d9VpReference (void)
{
  /* 一张 8×4 的 NV12：亮度按行号与列号填，色度每 2×2 一个样本。 */
  static uint8_t Nv12[8u * 4u + 8u * 2u];
  /* 一张 8×4 的 YUY2：每两个像素一个 4 字节组。 */
  static uint8_t Yuy2[8u * 4u * 2u];
  uint8_t  Yv = 0u;
  uint8_t  Cb = 0u;
  uint8_t  Cr = 0u;
  uint8_t  R = 0u;
  uint8_t  G = 0u;
  uint8_t  B = 0u;
  unsigned X;
  unsigned Y;

  memset (Nv12, 0, sizeof (Nv12));
  for (Y = 0u; Y < 4u; Y++) {
    for (X = 0u; X < 8u; X++) {
      Nv12[Y * 8u + X] = (uint8_t)(10u + Y * 8u + X);
    }
  }
  for (Y = 0u; Y < 2u; Y++) {
    for (X = 0u; X < 4u; X++) {
      Nv12[8u * 4u + Y * 8u + X * 2u] = (uint8_t)(100u + Y * 4u + X);      /* Cb */
      Nv12[8u * 4u + Y * 8u + X * 2u + 1u] = (uint8_t)(140u + Y * 4u + X);  /* Cr */
    }
  }
  Why ("NV12 luma at (5,3) is 10+3*8+5=39, chroma at (5,3) is the group (2,1): Cb=100+4+2=106 Cr=146");
  Vpd9vpSampleYuv (VPD9VP_NV12, Nv12, 8u, 4u, 5u, 3u, &Yv, &Cb, &Cr);
  Expect ("d3d9-vp-sample-nv12", (Yv == 39u) && (Cb == 106u) && (Cr == 146u));

  memset (Yuy2, 0, sizeof (Yuy2));
  for (Y = 0u; Y < 4u; Y++) {
    for (X = 0u; X < 8u; X += 2u) {
      uint8_t *P = Yuy2 + (Y * 8u + X) * 2u;

      P[0] = (uint8_t)(20u + Y * 8u + X);
      P[1] = (uint8_t)(120u + Y);
      P[2] = (uint8_t)(21u + Y * 8u + X);
      P[3] = (uint8_t)(160u + Y);
    }
  }
  Why ("YUY2 pixel (3,2) is Y=20+2*8+3=39, its group starts at x=2: Cb=122 Cr=162");
  Vpd9vpSampleYuv (VPD9VP_YUY2, Yuy2, 8u, 4u, 3u, 2u, &Yv, &Cb, &Cr);
  Expect ("d3d9-vp-sample-yuy2", (Yv == 39u) && (Cb == 122u) && (Cr == 162u));

  /* 颜色矩阵：与 -d3d11vp 的 vp-matrix-601-limited / vp-matrix-709-limited 同一组已知值。 */
  memset (Nv12, 0, sizeof (Nv12));
  Nv12[0] = 65u;
  Nv12[8u * 4u] = 100u;
  Nv12[8u * 4u + 1u] = 212u;
  Vpd9vpExpectRgb (VPD9VP_NV12, Nv12, 8u, 4u, 0u, 0u, VPR_M601, &R, &G, &B);
  Why ("601 limited (65,100,212) is 75%% red: got (%u,%u,%u)", (unsigned)R, (unsigned)G, (unsigned)B);
  Expect ("d3d9-vp-matrix-601", (R == 191u) && (G == 0u) && (B == 1u));

  memset (Nv12, 0, sizeof (Nv12));
  Nv12[0] = 51u;
  Nv12[8u * 4u] = 109u;
  Nv12[8u * 4u + 1u] = 212u;
  Vpd9vpExpectRgb (VPD9VP_NV12, Nv12, 8u, 4u, 0u, 0u, VPR_M709, &R, &G, &B);
  Why ("709 limited (51,109,212) is 75%% red: got (%u,%u,%u)", (unsigned)R, (unsigned)G, (unsigned)B);
  Expect ("d3d9-vp-matrix-709", (R == 191u) && (G == 0u) && (B == 1u));

  /* 缩放取点：一比一取同一个像素；放大 2 倍取 floor(输出/2)；缩小到 1/2 取 2×输出；
     末尾夹在最后一个像素上。 */
  Why ("1:1 320->320: out 0,159,319 map to 0,159,319");
  Expect ("d3d9-vp-src-1to1", (Vpd9vpSrcIndex (0u, 320u, 320u) == 0u) &&
                              (Vpd9vpSrcIndex (159u, 320u, 320u) == 159u) &&
                              (Vpd9vpSrcIndex (319u, 320u, 320u) == 319u));
  Why ("2x 320->640: out 0,1,2,3,638,639 map to 0,0,1,1,319,319");
  Expect ("d3d9-vp-src-2x", (Vpd9vpSrcIndex (0u, 320u, 640u) == 0u) &&
                            (Vpd9vpSrcIndex (1u, 320u, 640u) == 0u) &&
                            (Vpd9vpSrcIndex (2u, 320u, 640u) == 1u) &&
                            (Vpd9vpSrcIndex (3u, 320u, 640u) == 1u) &&
                            (Vpd9vpSrcIndex (638u, 320u, 640u) == 319u) &&
                            (Vpd9vpSrcIndex (639u, 320u, 640u) == 319u));
  Why ("1/2 320->160: out 0,1,79 map to 0,2,158; 240->120 maps out 119 to 238");
  Expect ("d3d9-vp-src-half", (Vpd9vpSrcIndex (0u, 320u, 160u) == 0u) &&
                              (Vpd9vpSrcIndex (1u, 320u, 160u) == 2u) &&
                              (Vpd9vpSrcIndex (79u, 320u, 160u) == 158u) &&
                              (Vpd9vpSrcIndex (119u, 240u, 120u) == 238u));

  /* 叠层：平面 alpha 0.5 的子流色 (32,200,96) 与黑、白混合。手算：
     (32*128+0*127+127)/255=16、(200*128+127)/255=100、(96*128+127)/255=48；
     (32*128+255*127+127)/255=143、(200*128+255*127+127)/255=227、
     (96*128+255*127+127)/255=175。alpha 0 与 255 两端原样取下层与上层。 */
  {
    uint8_t Sr = 0u;
    uint8_t Sg = 0u;
    uint8_t Sb = 0u;

    Vpd9vpSubRgb (&Sr, &Sg, &Sb);
    Why ("the sub-stream colour is (%u,%u,%u); 0.5 of it over black is (16,100,48), over white is (143,227,175)",
         (unsigned)Sr, (unsigned)Sg, (unsigned)Sb);
    Expect ("d3d9-vp-sub-rgb", (Sr == 32u) && (Sg == 200u) && (Sb == 96u));
    Expect ("d3d9-vp-blend-half", (Vpd9vpBlend (128u, Sr, 0u) == 16u) &&
                                  (Vpd9vpBlend (128u, Sg, 0u) == 100u) &&
                                  (Vpd9vpBlend (128u, Sb, 0u) == 48u) &&
                                  (Vpd9vpBlend (128u, Sr, 255u) == 143u) &&
                                  (Vpd9vpBlend (128u, Sg, 255u) == 227u) &&
                                  (Vpd9vpBlend (128u, Sb, 255u) == 175u));
  }
  Why ("alpha 0 keeps the lower layer, alpha 255 the upper one");
  Expect ("d3d9-vp-blend-ends", (Vpd9vpBlend (0u, 200u, 77u) == 77u) &&
                                (Vpd9vpBlend (255u, 200u, 77u) == 200u));

  /* 容差：电脑上 NVIDIA GeForce RTX 4070 SUPER 实测最大偏差 2（NV12 放大 2 倍的
     两项），其余九项 1；容差 3 收下 2、拒掉 4。 */
  Why ("tolerance %u: a deviation of 2 passes, 4 fails, in both directions", (unsigned)VPD9VP_TOL);
  Expect ("d3d9-vp-tolerance", (Vpd9vpWithin (102u, 100u, VPD9VP_TOL) != 0) &&
                               (Vpd9vpWithin (98u, 100u, VPD9VP_TOL) != 0) &&
                               (Vpd9vpWithin (104u, 100u, VPD9VP_TOL) == 0) &&
                               (Vpd9vpWithin (96u, 100u, VPD9VP_TOL) == 0) &&
                               (VPD9VP_TOL == 3u));

  /* 渐变：亮度每 4 个像素一级，100～179；Cb 随行每 8 行一级，96～125；Cr 随列
     每 16 列一级，88～107。 */
  Why ("gradient luma: x 0,3 -> 100, x 4 -> 101, x 319 -> 179");
  Expect ("d3d9-vp-gradient", (Vpd9vpGradientY (0u) == 100u) && (Vpd9vpGradientY (3u) == 100u) &&
                              (Vpd9vpGradientY (4u) == 101u) && (Vpd9vpGradientY (319u) == 179u));
  Why ("gradient chroma: Cb y 0,7 -> 96, y 8 -> 97, y 239 -> 125; Cr x 0,15 -> 88, x 16 -> 89, x 319 -> 107");
  Expect ("d3d9-vp-gradient-chroma", (Vpd9vpGradientCb (0u) == 96u) && (Vpd9vpGradientCb (7u) == 96u) &&
                                     (Vpd9vpGradientCb (8u) == 97u) && (Vpd9vpGradientCb (239u) == 125u) &&
                                     (Vpd9vpGradientCr (0u) == 88u) && (Vpd9vpGradientCr (15u) == 88u) &&
                                     (Vpd9vpGradientCr (16u) == 89u) && (Vpd9vpGradientCr (319u) == 107u));

  /* 两种排法生成的渐变在同一像素取回同一组 YCbCr：NV12 的色度样本 (x/2, y/2)
     与 YUY2 的组 (x & ~1) 都取覆盖该像素的第一个亮度坐标；Cb 与 Cr 不相等，
     YUY2 里两个色度的位置互换时 Cb、Cr 会对调。 */
  {
    static uint8_t GNv12[320u * 240u * 3u / 2u];
    static uint8_t GYuy2[320u * 240u * 2u];
    static const unsigned k_pt[3][2] = { { 8u, 8u }, { 201u, 121u }, { 311u, 231u } };
    unsigned       I;
    int            Same = 1;

    Vpd9vpGradientFill (VPD9VP_NV12, GNv12, 320u, 240u);
    Vpd9vpGradientFill (VPD9VP_YUY2, GYuy2, 320u, 240u);
    for (I = 0u; I < 3u; I++) {
      const unsigned Px = k_pt[I][0];
      const unsigned Py = k_pt[I][1];
      uint8_t        Y1 = 0u, Cb1 = 0u, Cr1 = 0u, Y2 = 0u, Cb2 = 0u, Cr2 = 0u;

      Vpd9vpSampleYuv (VPD9VP_NV12, GNv12, 320u, 240u, Px, Py, &Y1, &Cb1, &Cr1);
      Vpd9vpSampleYuv (VPD9VP_YUY2, GYuy2, 320u, 240u, Px, Py, &Y2, &Cb2, &Cr2);
      if ((Y1 != Vpd9vpGradientY (Px)) || (Cb1 != Vpd9vpGradientCb (Py & ~1u)) ||
          (Cr1 != Vpd9vpGradientCr (Px & ~1u)) || (Y2 != Y1) || (Cb2 != Vpd9vpGradientCb (Py)) ||
          (Cr2 != Cr1) || (Cb1 == Cr1)) {
        Same = 0;
      }
    }
    Why ("the NV12 and YUY2 gradients give Y=GradientY(x), Cb=GradientCb(y), Cr=GradientCr(x & ~1) at "
         "(8,8), (201,121), (311,231), with Cb != Cr");
    Expect ("d3d9-vp-gradient-layouts", Same != 0);
  }

  /* BT.601 与 BT.709 在渐变上给出不同的期望：遍历 Vpd9vpCompare 的全部取样点
     （每 16 像素一个、离边缘 8 像素；放大 2 倍的项取的也是这些源像素），NV12 与
     YUY2 两种排法各一遍，每一点 R 或 G 至少一个通道两套矩阵之差超过容差。左上
     (8,8) 是 Y=102、Cb=97、Cr=88；右下最后一个取样点 (296,216) 是 Y=174、Cb=123、
     Cr=106，两个色度离 128 最近，G 的差最小。色度恒 128 时两套矩阵给出同一个 RGB，核不到矩阵。 */
  {
    static uint8_t GNv12[320u * 240u * 3u / 2u];
    static uint8_t GYuy2[320u * 240u * 2u];
    unsigned       Px;
    unsigned       Py;
    unsigned       Fmt;
    unsigned       Points = 0u;
    unsigned       Bad = 0u;
    unsigned       BadX = 0u, BadY = 0u;
    unsigned       MinG = 255u;

    Vpd9vpGradientFill (VPD9VP_NV12, GNv12, 320u, 240u);
    Vpd9vpGradientFill (VPD9VP_YUY2, GYuy2, 320u, 240u);
    for (Fmt = 0u; Fmt < 2u; Fmt++) {
      const uint8_t *Buf = (Fmt == 0u) ? GNv12 : GYuy2;
      const int      F = (Fmt == 0u) ? VPD9VP_NV12 : VPD9VP_YUY2;

      for (Py = VPD9VP_MARGIN; Py < (VPD9VP_H - VPD9VP_MARGIN); Py += VPD9VP_STEP) {
        for (Px = VPD9VP_MARGIN; Px < (VPD9VP_W - VPD9VP_MARGIN); Px += VPD9VP_STEP) {
          uint8_t R6 = 0u, G6 = 0u, B6 = 0u, R7 = 0u, G7 = 0u, B7 = 0u;
          unsigned Dg;

          Vpd9vpExpectRgb (F, Buf, 320u, 240u, Px, Py, VPR_M601, &R6, &G6, &B6);
          Vpd9vpExpectRgb (F, Buf, 320u, 240u, Px, Py, VPR_M709, &R7, &G7, &B7);
          Dg = (G6 > G7) ? (unsigned)(G6 - G7) : (unsigned)(G7 - G6);
          if (Dg < MinG) {
            MinG = Dg;
          }
          Points++;
          if ((Vpd9vpWithin (R6, R7, VPD9VP_TOL) != 0) && (Vpd9vpWithin (G6, G7, VPD9VP_TOL) != 0)) {
            if (Bad == 0u) {
              BadX = Px;
              BadY = Py;
            }
            Bad++;
          }
        }
      }
    }
    Why ("gradient: %u sample points over NV12 and YUY2, %u where BT.601 and BT.709 agree within %u on both R and "
         "G (first at %u,%u); smallest G difference %u",
         Points, Bad, (unsigned)VPD9VP_TOL, BadX, BadY, MinG);
    Expect ("d3d9-vp-gradient-matrix", (Points == 2u * 19u * 14u) && (Bad == 0u));
  }
}

/* ---- -d3d11vp 的 CPU 参照与图样 ---------------------------------------------------- */

/*
 * 手算锚点（手算锚点）。有限范围逆变换 yb = round((Y−16)×255/219)（0.5 上取），
 * 消色差时 Cb=Cr=128，色差项为 0，R=G=B=yb：
 *   黑 Y=16 → 0；白 Y=235 → round(219×255/219) = 255；75% 灰条 Y=180 → round(164×255/219)
 *   = round(191.10) = 191。
 * 75% 红条（R=191,G=B=0）正变换（601）：luma = 0.299×191 = 57.109 → Y = 16 + round(49.55) = 65；
 *   Cb = 128 + round((0−57.109)×224/255×(2×0.886 倒数))——按整数式 Rdiv(−571090×224, 4518600)
 *   = −28 → 100；Cr = +84 → 212。逆变换（×1024 定点）：yb4=Rdiv(49×261120,219)=58424，
 *   R=(58424+1634×84)/1024=191；G=(58424+401×28−832×84)/1024=−236/1024→0；B=576/1024→1。
 * 709 同法：正变换 (191,0,0) → (51,109,212)（luma10k=406066：Y=16+35，Cb=128−19，Cr=128+84）；
 *   逆变换 yb4=Rdiv(35×261120,219)=41732 → R=(41732+1836×84)/1024=191；G=(41732+218×19−546×84)/1024=10/1024→0；
 *   B=(41732−2163×19)/1024=635/1024→1。
 */
static void
TestVpMatrix601Limited (void)
{
  uint8_t r, g, b;
  uint8_t Y, Cb, Cr;
  int Ok = 1;

  g_why[0] = '\0';
  VprYuvToRgb (16u, 128u, 128u, VPR_M601, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("601 black R", r, 0u);
  Ok = Ok && ExpectU32 ("601 black G", g, 0u);
  Ok = Ok && ExpectU32 ("601 black B", b, 0u);
  VprYuvToRgb (235u, 128u, 128u, VPR_M601, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("601 white R", r, 255u);
  Ok = Ok && ExpectU32 ("601 white G", g, 255u);
  Ok = Ok && ExpectU32 ("601 white B", b, 255u);
  VprYuvToRgb (180u, 128u, 128u, VPR_M601, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("601 gray75 R", r, 191u);
  Ok = Ok && ExpectU32 ("601 gray75 G", g, 191u);
  Ok = Ok && ExpectU32 ("601 gray75 B", b, 191u);
  VprRgbToYuv (191u, 0u, 0u, VPR_M601, VPR_LIMITED, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("601 red75 Y", Y, 65u);
  Ok = Ok && ExpectU32 ("601 red75 Cb", Cb, 100u);
  Ok = Ok && ExpectU32 ("601 red75 Cr", Cr, 212u);
  VprYuvToRgb (65u, 100u, 212u, VPR_M601, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("601 red75 back R", r, 191u);
  Ok = Ok && ExpectU32 ("601 red75 back G", g, 0u);
  Ok = Ok && ExpectU32 ("601 red75 back B", b, 1u);
  VprRgbToYuv (0u, 0u, 191u, VPR_M601, VPR_LIMITED, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("601 blue75 Y", Y, 35u);
  Ok = Ok && ExpectU32 ("601 blue75 Cb", Cb, 212u);
  Ok = Ok && ExpectU32 ("601 blue75 Cr", Cr, 114u);
  Expect ("vp-matrix-601-limited", Ok);
}

static void
TestVpMatrix709Limited (void)
{
  uint8_t r, g, b;
  uint8_t Y, Cb, Cr;
  int Ok = 1;

  g_why[0] = '\0';
  VprYuvToRgb (16u, 128u, 128u, VPR_M709, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("709 black R", r, 0u);
  Ok = Ok && ExpectU32 ("709 black G", g, 0u);
  Ok = Ok && ExpectU32 ("709 black B", b, 0u);
  VprYuvToRgb (235u, 128u, 128u, VPR_M709, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("709 white R", r, 255u);
  Ok = Ok && ExpectU32 ("709 white G", g, 255u);
  Ok = Ok && ExpectU32 ("709 white B", b, 255u);
  VprYuvToRgb (180u, 128u, 128u, VPR_M709, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("709 gray75 R", r, 191u);
  Ok = Ok && ExpectU32 ("709 gray75 G", g, 191u);
  Ok = Ok && ExpectU32 ("709 gray75 B", b, 191u);
  VprRgbToYuv (191u, 0u, 0u, VPR_M709, VPR_LIMITED, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("709 red75 Y", Y, 51u);
  Ok = Ok && ExpectU32 ("709 red75 Cb", Cb, 109u);
  Ok = Ok && ExpectU32 ("709 red75 Cr", Cr, 212u);
  VprYuvToRgb (51u, 109u, 212u, VPR_M709, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("709 red75 back R", r, 191u);
  Ok = Ok && ExpectU32 ("709 red75 back G", g, 0u);
  Ok = Ok && ExpectU32 ("709 red75 back B", b, 1u);
  Expect ("vp-matrix-709-limited", Ok);
}

static void
TestVpMatrixFullRange (void)
{
  uint8_t r, g, b;
  uint8_t Y, Cb, Cr;
  int Ok = 1;

  g_why[0] = '\0';
  /* 全幅消色差：Y 即 luma，色度 128；往返应还原（黑、白、灰 128）。 */
  VprRgbToYuv (0u, 0u, 0u, VPR_M601, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("full black Y", Y, 0u);
  Ok = Ok && ExpectU32 ("full black Cb", Cb, 128u);
  Ok = Ok && ExpectU32 ("full black Cr", Cr, 128u);
  VprRgbToYuv (255u, 255u, 255u, VPR_M601, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("full white Y", Y, 255u);
  VprRgbToYuv (128u, 128u, 128u, VPR_M601, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("full gray Y", Y, 128u);
  Ok = Ok && ExpectU32 ("full gray Cb", Cb, 128u);
  VprYuvToRgb (0u, 128u, 128u, VPR_M601, VPR_FULL, &r, &g, &b);
  Ok = Ok && ExpectU32 ("full black back", r, 0u);
  VprYuvToRgb (255u, 128u, 128u, VPR_M601, VPR_FULL, &r, &g, &b);
  Ok = Ok && ExpectU32 ("full white back", r, 255u);
  Expect ("vp-matrix-full-range", Ok);
}

/* 十种块色在四种矩阵/范围组合下往返，逐通道差 ≤2（GPU 比对就依赖这一性质）。 */
static void
TestVpRoundTrip (void)
{
  uint32_t mi, ci, ri;
  int Ok = 1;

  g_why[0] = '\0';
  for (mi = 0u; mi < 2u; mi++) {
    for (ci = 0u; ci < 2u; ci++) {
      uint32_t m = (mi != 0u) ? VPR_M709 : VPR_M601;
      uint32_t f = (ci != 0u) ? VPR_FULL : VPR_LIMITED;
      for (ri = 0u; ri < 10u; ri++) {
        uint8_t Y, Cb, Cr, r2, g2, b2;
        uint32_t R = k_vpbRgb[ri][0], G = k_vpbRgb[ri][1], B = k_vpbRgb[ri][2];
        int32_t dr, dg, db;
        VprRgbToYuv (R, G, B, (int)m, (int)f, &Y, &Cb, &Cr);
        VprYuvToRgb (Y, Cb, Cr, (int)m, (int)f, &r2, &g2, &b2);
        dr = (int32_t)r2 - (int32_t)R;
        dg = (int32_t)g2 - (int32_t)G;
        db = (int32_t)b2 - (int32_t)B;
        if (dr < -2 || dr > 2 || dg < -2 || dg > 2 || db < -2 || db > 2) {
          Why ("matrix %u range %u color %u round trip: want %u,%u,%u got %u,%u,%u",
               (unsigned)m, (unsigned)f, (unsigned)ri,
               (unsigned)R, (unsigned)G, (unsigned)B, (unsigned)r2, (unsigned)g2, (unsigned)b2);
          Ok = 0;
        }
      }
    }
  }
  Expect ("vp-roundtrip", Ok);
}

/* P010：黑 (64,512,512)、白 (940,512,512) 手算；往返（存储口径 <<6）逐通道差 ≤2。 */
static void
TestVpP010 (void)
{
  uint32_t Y, Cb, Cr;
  uint8_t r, g, b;
  int Ok = 1;
  uint32_t ci, m;

  g_why[0] = '\0';
  VprRgbToYuv10 (0u, 0u, 0u, VPR_M601, VPR_LIMITED, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("p010 black Y", Y, 64u);
  Ok = Ok && ExpectU32 ("p010 black Cb", Cb, 512u);
  Ok = Ok && ExpectU32 ("p010 black Cr", Cr, 512u);
  VprRgbToYuv10 (255u, 255u, 255u, VPR_M601, VPR_LIMITED, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("p010 white Y", Y, 940u);
  VprYuv10ToRgb (64u, 512u, 512u, VPR_M601, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("p010 black back", r, 0u);
  VprYuv10ToRgb (940u, 512u, 512u, VPR_M601, VPR_LIMITED, &r, &g, &b);
  Ok = Ok && ExpectU32 ("p010 white back", r, 255u);
  for (m = 0u; m < 2u; m++) {
    for (ci = 0u; ci < 10u; ci++) {
      uint8_t r2, g2, b2;
      int32_t dr, dg, db;
      uint32_t R = k_vpbRgb[ci][0], G = k_vpbRgb[ci][1], B = k_vpbRgb[ci][2];
      VprRgbToYuv10 (R, G, B, (int)m, VPR_LIMITED, &Y, &Cb, &Cr);
      VprYuv10ToRgb (Y, Cb, Cr, (int)m, VPR_LIMITED, &r2, &g2, &b2);
      dr = (int32_t)r2 - (int32_t)R;
      dg = (int32_t)g2 - (int32_t)G;
      db = (int32_t)b2 - (int32_t)B;
      if (dr < -2 || dr > 2 || dg < -2 || dg > 2 || db < -2 || db > 2) {
        Why ("p010 matrix %u color %u round trip: want %u,%u,%u got %u,%u,%u",
             (unsigned)m, (unsigned)ci, (unsigned)R, (unsigned)G, (unsigned)B,
             (unsigned)r2, (unsigned)g2, (unsigned)b2);
        Ok = 0;
      }
    }
  }
  Expect ("vp-p010", Ok);
}

/* 图样块色与旋转/镜像逆变换。 */
static void
TestVpPattern (void)
{
  uint32_t r, g, b, ix, iy;
  int Ok = 1;

  g_why[0] = '\0';
  VprBlockRgb (0u, 0u, 64u, 64u, 0u, &r, &g, &b);
  Ok = Ok && ExpectU32 ("block (0,0) R", r, 0u);
  VprBlockRgb (12u, 4u, 64u, 64u, 0u, &r, &g, &b);
  Ok = Ok && ExpectU32 ("block (12,4) R", r, 255u);
  Ok = Ok && ExpectU32 ("block (12,4) G", g, 255u);
  VprBlockRgb (60u, 4u, 64u, 64u, 0u, &r, &g, &b);
  Ok = Ok && ExpectU32 ("block (60,4) R", r, 191u);
  Ok = Ok && ExpectU32 ("block (60,4) B", b, 191u);
  /* (4,12) 落在第 9 个块（行主序 idx=8），色 {191,191,0}：R、G 均 191，B 为 0。 */
  VprBlockRgb (4u, 12u, 64u, 64u, 0u, &r, &g, &b);
  Ok = Ok && ExpectU32 ("block (4,12) R", r, 191u);
  Ok = Ok && ExpectU32 ("block (4,12) B", b, 0u);
  /* 90° 顺时针：输出左上 ← 输入左下 (0,63)。 */
  VprMapBackRect (1u, 0, 0, 0u, 0u, 64u, 64u, &ix, &iy);
  Ok = Ok && ExpectU32 ("rot90 (0,0)->x", ix, 0u);
  Ok = Ok && ExpectU32 ("rot90 (0,0)->y", iy, 63u);
  VprMapBackRect (2u, 0, 0, 0u, 0u, 64u, 64u, &ix, &iy);
  Ok = Ok && ExpectU32 ("rot180 (0,0)->x", ix, 63u);
  Ok = Ok && ExpectU32 ("rot180 (0,0)->y", iy, 63u);
  VprMapBackRect (3u, 0, 0, 0u, 0u, 64u, 64u, &ix, &iy);
  Ok = Ok && ExpectU32 ("rot270 (0,0)->x", ix, 63u);
  Ok = Ok && ExpectU32 ("rot270 (0,0)->y", iy, 0u);
  VprMapBackRect (0u, 1, 0, 0u, 30u, 64u, 64u, &ix, &iy);
  Ok = Ok && ExpectU32 ("flipH (0,30)->x", ix, 63u);
  Ok = Ok && ExpectU32 ("flipH (0,30)->y", iy, 30u);
  VprMapBackRect (0u, 0, 1, 30u, 0u, 64u, 64u, &ix, &iy);
  Ok = Ok && ExpectU32 ("flipV (30,0)->x", ix, 30u);
  Ok = Ok && ExpectU32 ("flipV (30,0)->y", iy, 63u);
  /* 两个方向同时翻转：两轴各按输出长取反。 */
  VprMapBackRect (0u, 1, 1, 4u, 30u, 64u, 64u, &ix, &iy);
  Ok = Ok && ExpectU32 ("flipHV (4,30)->x", ix, 59u);
  Ok = Ok && ExpectU32 ("flipHV (4,30)->y", iy, 33u);
  /* 90° 加水平翻转：翻转在旋转之后的坐标里做，换轴到输入的另一轴。 */
  VprMapBackRect (1u, 1, 0, 0u, 0u, 64u, 128u, &ix, &iy);
  Ok = Ok && ExpectU32 ("rot90 flipH (0,0)->x", ix, 0u);
  Ok = Ok && ExpectU32 ("rot90 flipH (0,0)->y", iy, 0u);

  /* -d3d11vp 的 vp_mirror 两项各自的逆变换（探针那一项的几何：64×64 NV12 整幅、同尺寸的
     目标、旋转为 0，只开一个方向的镜像）。VprLayerPoint 按块中心判定并用同一组逆变换
     求输入坐标，块中心判定与坐标两处都核：输出 (4,4) 在 8×8 的块里是第 0 行第 0 块的
     中心，水平镜像落到输入第 7 块（x = 63 − 4 = 59）、垂直镜像落到输入第 7 行
     （y = 63 − 4 = 59）。开发板的读数是按这里的逆变换算出的期望（`want 191,0,192` 等），
     所以这几条就是板上判据的参照本身。 */
  {
    VPR_LAYER_RECT L;
    uint32_t px = 0u, py = 0u;
    int hit;

    memset (&L, 0, sizeof (L));
    L.IW = 64u;
    L.IH = 64u;

    L.FlipH = 1;
    hit = VprLayerPoint (&L, 64u, 64u, 4u, 4u, 1, &px, &py);
    Ok = Ok && ExpectU32 ("vp_mirror.h (4,4) hit", (uint32_t)hit, 1u);
    Ok = Ok && ExpectU32 ("vp_mirror.h (4,4)->x", px, 59u);
    Ok = Ok && ExpectU32 ("vp_mirror.h (4,4)->y", py, 4u);
    hit = VprLayerPoint (&L, 64u, 64u, 60u, 4u, 1, &px, &py);
    Ok = Ok && ExpectU32 ("vp_mirror.h (60,4) hit", (uint32_t)hit, 1u);
    Ok = Ok && ExpectU32 ("vp_mirror.h (60,4)->x", px, 3u);
    /* 中间一列落在块边界上，不是块中心：不参与比较（否则缩放核会把邻块带进来）。 */
    hit = VprLayerPoint (&L, 64u, 64u, 32u, 4u, 1, &px, &py);
    Ok = Ok && ExpectU32 ("vp_mirror.h (32,4) not a center", (uint32_t)hit, 2u);

    L.FlipH = 0;
    L.FlipV = 1;
    hit = VprLayerPoint (&L, 64u, 64u, 4u, 4u, 1, &px, &py);
    Ok = Ok && ExpectU32 ("vp_mirror.v (4,4) hit", (uint32_t)hit, 1u);
    Ok = Ok && ExpectU32 ("vp_mirror.v (4,4)->x", px, 4u);
    Ok = Ok && ExpectU32 ("vp_mirror.v (4,4)->y", py, 59u);
    hit = VprLayerPoint (&L, 64u, 64u, 4u, 60u, 1, &px, &py);
    Ok = Ok && ExpectU32 ("vp_mirror.v (4,60) hit", (uint32_t)hit, 1u);
    Ok = Ok && ExpectU32 ("vp_mirror.v (4,60)->y", py, 3u);
  }
  Expect ("vp-pattern-mapback", Ok);
}

/* FP16 与 R10 换算的手算锚点。 */
static void
TestVpF16R10 (void)
{
  int Ok = 1;

  g_why[0] = '\0';
  Ok = Ok && ExpectU32 ("f16 +0", VprF16To8 (0x0000u), 0u);
  Ok = Ok && ExpectU32 ("f16 1.0", VprF16To8 (0x3C00u), 255u);
  /* 16/255：1.00390625×2^−4 → e=11、m=4；(1024+4)×255/4096 = 64.000976×? 在 ×1024 上 16.0002 → 16。 */
  Ok = Ok && ExpectU32 ("f16 16", VprF16To8 (0x2C04u), 16u);
  /* 64/255：1.00390625×2^−2 → e=13、m=4。 */
  Ok = Ok && ExpectU32 ("f16 64", VprF16To8 (0x3404u), 64u);
  Ok = Ok && ExpectU32 ("r10 0", VprR10To8 (0u), 0u);
  Ok = Ok && ExpectU32 ("r10 1023", VprR10To8 (1023u), 255u);
  Ok = Ok && ExpectU32 ("r10 512", VprR10To8 (512u), 128u);
  Ok = Ok && ExpectU32 ("r10 64", VprR10To8 (64u), 16u);
  Expect ("vp-f16-r10", Ok);
}

/* vp_fp16_out_g10 的参照：8 位参照按纯 2.2 次幂换成线性光的 8 位。期望值由脚本算 255 × (V/255)^2.2：
   128 → 55.98、191 → 135.03、64 → 12.18。128 与 191 两行是开发板实测：驱动收到 2.0 版 G10 输出颜色空间时
   读到 56、135（sRGB 分段曲线会是 55、133）。 */
static void
TestVpGamma22Linear (void)
{
  int Ok = 1;

  g_why[0] = '\0';
  Ok = Ok && ExpectU32 ("g22->linear 128 (board reading 56)", VprGamma22ToLinear8 (128u), 56u);
  Ok = Ok && ExpectU32 ("g22->linear 191 (board reading 135)", VprGamma22ToLinear8 (191u), 135u);
  Ok = Ok && ExpectU32 ("g22->linear 0", VprGamma22ToLinear8 (0u), 0u);
  Ok = Ok && ExpectU32 ("g22->linear 255", VprGamma22ToLinear8 (255u), 255u);
  Ok = Ok && ExpectU32 ("g22->linear 64", VprGamma22ToLinear8 (64u), 12u);
  Expect ("vp-gamma22-linear", Ok);
}

static void
TestVpMatrix601Full (void)
{
  uint8_t r, g, b;
  uint8_t Y, Cb, Cr;
  int Ok = 1;

  g_why[0] = '\0';
  VprRgbToYuv (0u, 0u, 0u, VPR_M601, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("601 full black Y", Y, 0u);
  Ok = Ok && ExpectU32 ("601 full black Cb", Cb, 128u);
  Ok = Ok && ExpectU32 ("601 full black Cr", Cr, 128u);
  VprRgbToYuv (255u, 255u, 255u, VPR_M601, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("601 full white Y", Y, 255u);
  VprRgbToYuv (191u, 191u, 191u, VPR_M601, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("601 full gray Y", Y, 191u);
  Ok = Ok && ExpectU32 ("601 full gray Cb", Cb, 128u);
  Ok = Ok && ExpectU32 ("601 full gray Cr", Cr, 128u);
  VprRgbToYuv (191u, 0u, 0u, VPR_M601, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("601 full red Y", Y, 57u);
  Ok = Ok && ExpectU32 ("601 full red Cb", Cb, 96u);
  Ok = Ok && ExpectU32 ("601 full red Cr", Cr, 224u);
  VprYuvToRgb (57u, 96u, 224u, VPR_M601, VPR_FULL, &r, &g, &b);
  /* 反算回红：定点增益表使 R 取 192（比输入 191 大 1，在容差内），G、B 归 0。 */
  Ok = Ok && ExpectU32 ("601 full red back R", r, 192u);
  Ok = Ok && ExpectU32 ("601 full red back G", g, 0u);
  Ok = Ok && ExpectU32 ("601 full red back B", b, 0u);
  VprRgbToYuv (0u, 191u, 0u, VPR_M601, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("601 full green Y", Y, 112u);
  Ok = Ok && ExpectU32 ("601 full green Cb", Cb, 65u);
  Ok = Ok && ExpectU32 ("601 full green Cr", Cr, 48u);
  VprYuvToRgb (112u, 65u, 48u, VPR_M601, VPR_FULL, &r, &g, &b);
  Ok = Ok && ExpectU32 ("601 full green back R", r, 0u);
  Ok = Ok && ExpectU32 ("601 full green back G", g, 191u);
  Ok = Ok && ExpectU32 ("601 full green back B", b, 0u);
  Expect ("vp-matrix-601-full", Ok);
}

static void
TestVpMatrix709Full (void)
{
  uint8_t r, g, b;
  uint8_t Y, Cb, Cr;
  int Ok = 1;

  g_why[0] = '\0';
  VprRgbToYuv (0u, 0u, 0u, VPR_M709, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("709 full black Y", Y, 0u);
  Ok = Ok && ExpectU32 ("709 full black Cb", Cb, 128u);
  VprRgbToYuv (255u, 255u, 255u, VPR_M709, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("709 full white Y", Y, 255u);
  VprRgbToYuv (191u, 191u, 191u, VPR_M709, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("709 full gray Y", Y, 191u);
  VprRgbToYuv (191u, 0u, 0u, VPR_M709, VPR_FULL, &Y, &Cb, &Cr);
  Ok = Ok && ExpectU32 ("709 full red Y", Y, 41u);
  Ok = Ok && ExpectU32 ("709 full red Cb", Cb, 106u);
  Ok = Ok && ExpectU32 ("709 full red Cr", Cr, 224u);
  VprYuvToRgb (41u, 106u, 224u, VPR_M709, VPR_FULL, &r, &g, &b);
  Ok = Ok && ExpectU32 ("709 full red back R", r, 192u);
  Ok = Ok && ExpectU32 ("709 full red back G", g, 0u);
  Ok = Ok && ExpectU32 ("709 full red back B", b, 0u);
  Expect ("vp-matrix-709-full", Ok);
}

static void
TestVpFilterRgb (void)
{
  int Ok = 1;

  g_why[0] = '\0';
  /* 滤镜作用在 RGB 上、分量按 0..1：先对比度绕 0.5 缩放，再加亮度，最后夹到 0..1（vp_procamp 的 CPU 模型，
     口径取本驱动视频处理器的"四项滤镜进颜色矩阵"）。期望值手算：204/255 = 0.8，0.8×0.5 + 0.25 = 0.65，
     0.65×255 = 165.75。 */
  Ok = Ok && ExpectU32 ("filter neutral", VprFilterRgb (200u, 0.0f, 1.0f), 200u);
  Ok = Ok && ExpectU32 ("filter bright +0.32 on black", VprFilterRgb (0u, 0.32f, 1.0f), 82u);
  Ok = Ok && ExpectU32 ("filter bright -0.2", VprFilterRgb (102u, -0.2f, 1.0f), 51u);
  Ok = Ok && ExpectU32 ("filter bright clamps high", VprFilterRgb (191u, 0.32f, 1.0f), 255u);
  Ok = Ok && ExpectU32 ("filter contrast x0.5 from 204", VprFilterRgb (204u, 0.0f, 0.5f), 166u);
  Ok = Ok && ExpectU32 ("filter contrast x0.5 from 102", VprFilterRgb (102u, 0.0f, 0.5f), 115u);
  Ok = Ok && ExpectU32 ("filter contrast x2 black clamps", VprFilterRgb (0u, 0.0f, 2.0f), 0u);
  Ok = Ok && ExpectU32 ("filter contrast x2 white clamps", VprFilterRgb (255u, 0.0f, 2.0f), 255u);
  Ok = Ok && ExpectU32 ("filter contrast x1.6 from 191", VprFilterRgb (191u, 0.0f, 1.6f), 229u);
  /* 中间不夹：白经对比度 2 得 1.5，再减 0.5 得 1.0；先夹再减会得 0.5 */
  Ok = Ok && ExpectU32 ("filter contrast then bright, no clamp between", VprFilterRgb (255u, -0.5f, 2.0f), 255u);
  Expect ("vp-filter-rgb", Ok);
}

static void
TestVpBlockCenter (void)
{
  uint32_t r, g, b;
  uint32_t P;
  int Ok = 1;

  g_why[0] = '\0';
  /* 一比一：块长 8，中心是每块的第 4 个像素 */
  Ok = Ok && ExpectU32 ("center 1:1 at 4", (uint32_t)VprIsBlockCenter (4u, 64u, 64u), 1u);
  Ok = Ok && ExpectU32 ("center 1:1 at 12", (uint32_t)VprIsBlockCenter (12u, 64u, 64u), 1u);
  Ok = Ok && ExpectU32 ("center 1:1 at 8", (uint32_t)VprIsBlockCenter (8u, 64u, 64u), 0u);
  /* 放大 2 倍：块长 16，中心是 8、24；4 与 12 是块的 1/4 与 3/4 处，不取 */
  Ok = Ok && ExpectU32 ("center x2 at 8", (uint32_t)VprIsBlockCenter (8u, 64u, 128u), 1u);
  Ok = Ok && ExpectU32 ("center x2 at 24", (uint32_t)VprIsBlockCenter (24u, 64u, 128u), 1u);
  Ok = Ok && ExpectU32 ("center x2 at 4", (uint32_t)VprIsBlockCenter (4u, 64u, 128u), 0u);
  Ok = Ok && ExpectU32 ("center x2 at 12", (uint32_t)VprIsBlockCenter (12u, 64u, 128u), 0u);
  /* 缩小到 1/2：块长 4，中心是 2、6 */
  Ok = Ok && ExpectU32 ("center /2 at 2", (uint32_t)VprIsBlockCenter (2u, 64u, 32u), 1u);
  Ok = Ok && ExpectU32 ("center /2 at 6", (uint32_t)VprIsBlockCenter (6u, 64u, 32u), 1u);
  Ok = Ok && ExpectU32 ("center /2 at 4", (uint32_t)VprIsBlockCenter (4u, 64u, 32u), 0u);
  /* 块不足 2 像素、源长为 0：没有中心 */
  Ok = Ok && ExpectU32 ("center /8", (uint32_t)VprIsBlockCenter (0u, 64u, 8u), 0u);
  Ok = Ok && ExpectU32 ("center src 0", (uint32_t)VprIsBlockCenter (4u, 0u, 64u), 0u);
  /* 每 64 个输出像素里的中心个数：一比一 8 个，放大 2 倍 4 个 */
  r = 0u;
  g = 0u;
  for (P = 0u; P < 64u; P++) {
    r += (uint32_t)VprIsBlockCenter (P, 64u, 64u);
    g += (uint32_t)VprIsBlockCenter (P, 64u, 128u);
  }
  Ok = Ok && ExpectU32 ("centers per 64 at 1:1", r, 8u);
  Ok = Ok && ExpectU32 ("centers per 64 at x2", g, 4u);
  /* 色序错位：错 1 位时第 0 块是第 1 号色（白），第 9 块回到第 0 号色（黑）；错 0 位即原色序 */
  VprBlockRgb (0u, 0u, 64u, 64u, 1u, &r, &g, &b);
  Ok = Ok && ExpectU32 ("shift 1 block 0 R", r, 255u);
  Ok = Ok && ExpectU32 ("shift 1 block 0 B", b, 255u);
  VprBlockRgb (12u, 8u, 64u, 64u, 1u, &r, &g, &b);
  Ok = Ok && ExpectU32 ("shift 1 block 9 R", r, 0u);
  Ok = Ok && ExpectU32 ("shift 1 block 9 G", g, 0u);
  VprBlockRgb (28u, 4u, 64u, 64u, 0u, &r, &g, &b);
  Ok = Ok && ExpectU32 ("shift 0 block 3 R", r, 191u);
  Ok = Ok && ExpectU32 ("shift 0 block 3 G", g, 0u);
  Expect ("vp-block-center", Ok);
}

/* 新增用例的期望路径表：逐项核对登记的名字与路径，以及 -expect-vphw 两个取值的换算。 */
static void
TestVpRoute (void)
{
  uint32_t Path = 0u;
  size_t   I;
  int      Ok;

  for (I = 0u; I < sizeof (k_vprRoute) / sizeof (k_vprRoute[0]); I++) {
    char Name[96];

    g_why[0] = '\0';
    snprintf (Name, sizeof (Name), "vp-route-%s", k_vprRoute[I].Name);
    Ok = VprRouteLookup (k_vprRoute[I].Name, &Path);
    if (Ok == 0) {
      Why ("\"%s\" is not in the route table", k_vprRoute[I].Name);
    } else if (Path != k_vprRoute[I].Path) {
      Why ("\"%s\" was looked up as path %u, the table says %u", k_vprRoute[I].Name, (unsigned)Path,
           (unsigned)k_vprRoute[I].Path);
      Ok = 0;
    } else if (VprRouteExpect (Path, 1) != Path) {
      Why ("-expect-vphw on changes the path of \"%s\"", k_vprRoute[I].Name);
      Ok = 0;
    } else if (VprRouteExpect (Path, 0) != VPR_PATH_GPU) {
      Why ("-expect-vphw off does not make \"%s\" expect the GPU", k_vprRoute[I].Name);
      Ok = 0;
    }
    Expect (Name, Ok);
  }
  /* 起点就有的用例不在表里：不核路径，一次也不读 0xE08 */
  g_why[0] = '\0';
  Ok = (VprRouteLookup ("vp_nv12_bgra_601", &Path) == 0) ? 1 : 0;
  if (Ok == 0) {
    Why ("a case that exists at the start is in the route table");
  }
  Expect ("vp-route-existing-not-listed", Ok);
  /* 读数判定：期望 RGA3 时至少加 1，期望 GPU 时不动 */
  g_why[0] = '\0';
  Ok = ((VprRouteVerdict (VPR_PATH_RGA3, 3u, 4u) == VPR_ROUTE_OK) &&
        (VprRouteVerdict (VPR_PATH_RGA3, 3u, 3u) == VPR_ROUTE_NO_JOB) &&
        (VprRouteVerdict (VPR_PATH_RGA3, 3u, 2u) == VPR_ROUTE_NO_JOB) &&
        (VprRouteVerdict (VPR_PATH_GPU, 3u, 3u) == VPR_ROUTE_OK) &&
        (VprRouteVerdict (VPR_PATH_GPU, 3u, 4u) == VPR_ROUTE_JOB) &&
        (VprRouteVerdict (VPR_PATH_GPU, 4u, 3u) == VPR_ROUTE_JOB)) ? 1 : 0;
  if (Ok == 0) {
    Why ("the route verdict on the counter readings differs from the rule");
  }
  Expect ("vp-route-verdict", Ok);
}

/* 旋转/镜像的逆变换在非方形源上的取值：90 度把源的宽高对调，镜像在旋转之后按对调后的宽高翻转。 */
static void
TestVpMapBackRect (void)
{
  uint32_t Ix = 0u, Iy = 0u;
  int      Ok = 1;

  g_why[0] = '\0';
  VprMapBackRect (1u, 0, 0, 0u, 0u, 256u, 128u, &Ix, &Iy);
  Ok = Ok && ExpectU32 ("rot90 256x128 (0,0) x", Ix, 0u);
  Ok = Ok && ExpectU32 ("rot90 256x128 (0,0) y", Iy, 127u);
  VprMapBackRect (1u, 0, 0, 127u, 0u, 256u, 128u, &Ix, &Iy);
  Ok = Ok && ExpectU32 ("rot90 256x128 (127,0) x", Ix, 0u);
  Ok = Ok && ExpectU32 ("rot90 256x128 (127,0) y", Iy, 0u);
  VprMapBackRect (1u, 0, 0, 0u, 255u, 256u, 128u, &Ix, &Iy);
  Ok = Ok && ExpectU32 ("rot90 256x128 (0,255) x", Ix, 255u);
  Ok = Ok && ExpectU32 ("rot90 256x128 (0,255) y", Iy, 127u);
  VprMapBackRect (1u, 1, 0, 0u, 0u, 256u, 128u, &Ix, &Iy);
  Ok = Ok && ExpectU32 ("rot90+hflip 256x128 (0,0) x", Ix, 0u);
  Ok = Ok && ExpectU32 ("rot90+hflip 256x128 (0,0) y", Iy, 0u);
  VprMapBackRect (1u, 1, 0, 127u, 0u, 256u, 128u, &Ix, &Iy);
  Ok = Ok && ExpectU32 ("rot90+hflip 256x128 (127,0) x", Ix, 0u);
  Ok = Ok && ExpectU32 ("rot90+hflip 256x128 (127,0) y", Iy, 127u);
  VprMapBackRect (2u, 0, 0, 0u, 0u, 256u, 128u, &Ix, &Iy);
  Ok = Ok && ExpectU32 ("rot180 256x128 (0,0) x", Ix, 255u);
  Ok = Ok && ExpectU32 ("rot180 256x128 (0,0) y", Iy, 127u);
  VprMapBackRect (3u, 0, 0, 0u, 0u, 256u, 128u, &Ix, &Iy);
  Ok = Ok && ExpectU32 ("rot270 256x128 (0,0) x", Ix, 255u);
  Ok = Ok && ExpectU32 ("rot270 256x128 (0,0) y", Iy, 0u);
  Expect ("vp-mapback-rect", Ok);
}

/*
 * 两层叠层的块中心与可见层判定：开发板实测配置（第 0 路 256x256 NV12 整幅，第 1 路 64x64 BGRA
 * 放大 2 倍，平面 alpha 0.5、像素 alpha 128）。目标矩形取 (32,32)-(160,160) 时第 1 路的块中心
 * (40,40) 落在第 0 路的块边界 (40%8=0)，半透明时下层可见，VprMultiLayerCenter 返回 2 跳过；
 * 目标矩形改为 (36,36)-(164,164) 后两层的 64 个块中心重合在 (44+16m, 44+16n)，连同外围 768 个单层
 * 块中心共比对 832 点；上层不透明时下层被完全遮住，(32,32)-(160,160) 内的 64 个上层块中心照判。
 */
static void
TestVpTwoLayerCenter (void)
{
  VPR_LAYER_RECT L[2];
  float          A[2];
  uint32_t       Ix = 0u, Iy = 0u, X, Y, SingleCnt, OverlayCnt;
  int            Ok = 1;

  g_why[0] = '\0';
  memset (L, 0, sizeof (L));
  L[0].IW = 256u;
  L[0].IH = 256u;
  L[1].IW = 64u;
  L[1].IH = 64u;
  L[1].UseDst = 1;
  L[1].DstLeft = 32;
  L[1].DstTop = 32;
  L[1].DstRight = 160;
  L[1].DstBottom = 160;

  A[0] = VprStreamAlpha (0, 1.0f, 0, 255u);
  A[1] = VprStreamAlpha (1, 0.5f, 1, 128u);
  Ok = Ok && ExpectU32 ("alpha0 opaque", (A[0] == 1.0f) ? 1u : 0u, 1u);
  Ok = Ok && ExpectU32 ("alpha1 64/255", (uint32_t)(A[1] * 510.0f + 0.5f), 128u);

  /* (32,32)-(160,160) 的 (40,40)：第 1 路为块中心 (4,4)，第 0 路落在块边界 (r=2)，半透明叠层返回 2 */
  Ok = Ok && ExpectU32 ("s1 (40,40) center", (uint32_t)VprLayerPoint (&L[1], 256u, 256u, 40u, 40u, 1, &Ix, &Iy), 1u);
  Ok = Ok && ExpectU32 ("s1 (40,40) ix", Ix, 4u);
  Ok = Ok && ExpectU32 ("s1 (40,40) iy", Iy, 4u);
  Ok = Ok && ExpectU32 ("s0 (40,40) edge", (uint32_t)VprLayerPoint (&L[0], 256u, 256u, 40u, 40u, 1, &Ix, &Iy), 2u);
  Ok = Ok && ExpectU32 ("disjoint (40,40) skipped", (uint32_t)VprMultiLayerCenter (L, A, 2u, 256u, 256u, 40u, 40u), 2u);

  OverlayCnt = 0u;
  for (Y = 32u; Y < 160u; Y++) {
    for (X = 32u; X < 160u; X++) {
      if (VprMultiLayerCenter (L, A, 2u, 256u, 256u, X, Y) == 1) {
        OverlayCnt++;
      }
    }
  }
  Ok = Ok && ExpectU32 ("disjoint dst overlay centers", OverlayCnt, 0u);

  /* 上层不透明时下层被遮住，(32,32)-(160,160) 内 64 个上层块中心全部参与判定 */
  A[1] = VprStreamAlpha (0, 0.5f, 1, 128u);
  Ok = Ok && ExpectU32 ("opaque (40,40) accepted", (uint32_t)VprMultiLayerCenter (L, A, 2u, 256u, 256u, 40u, 40u), 1u);

  /* 对齐后的 (36,36)-(164,164)：(44,44) 同时是第 1 路 (4,4) 与第 0 路 (44,44) 的块中心，整帧共 768+64=832 点 */
  L[1].DstLeft = 36;
  L[1].DstTop = 36;
  L[1].DstRight = 164;
  L[1].DstBottom = 164;
  A[1] = VprStreamAlpha (1, 0.5f, 1, 128u);
  Ok = Ok && ExpectU32 ("aligned s1 (44,44) center", (uint32_t)VprLayerPoint (&L[1], 256u, 256u, 44u, 44u, 1, &Ix, &Iy), 1u);
  Ok = Ok && ExpectU32 ("aligned s1 (44,44) ix", Ix, 4u);
  Ok = Ok && ExpectU32 ("aligned s0 (44,44) center", (uint32_t)VprLayerPoint (&L[0], 256u, 256u, 44u, 44u, 1, &Ix, &Iy), 1u);
  Ok = Ok && ExpectU32 ("aligned s0 (44,44) ix", Ix, 44u);
  SingleCnt = 0u;
  OverlayCnt = 0u;
  for (Y = 0u; Y < 256u; Y++) {
    for (X = 0u; X < 256u; X++) {
      if (VprMultiLayerCenter (L, A, 2u, 256u, 256u, X, Y) == 1) {
        if ((X >= 36u) && (X < 164u) && (Y >= 36u) && (Y < 164u)) {
          OverlayCnt++;
        } else {
          SingleCnt++;
        }
      }
    }
  }
  Ok = Ok && ExpectU32 ("aligned single-layer centers", SingleCnt, 768u);
  Ok = Ok && ExpectU32 ("aligned two-layer centers", OverlayCnt, 64u);
  Ok = Ok && ExpectU32 ("aligned total centers", SingleCnt + OverlayCnt, 832u);
  Expect ("vp-two-layer-center", Ok);
}

/* ============================================================================================================
 * RGA3 探针的纯函数（vdecprobe_rga3.h）
 * ============================================================================================================ */

/* [J]（参考脚本 rga3_job_ref.py）第 2 节的写表：128x64、行距 512、
   0x10000000 -> 0x10400000。这是探针 copy 项生成的那张表的期望（真实输入）。 */
static const uint32_t k_vprga3_copy128[48] = {
  0x00500681u, 0x00000000u, 0x00000000u, 0x00000000u,   /* 0x100..0x10C */
  0x10000000u, 0x10002000u, 0x10002800u, 0x00000080u,   /* 0x110..0x11C */
  0x00000000u, 0x00400080u, 0x00000000u, 0x00400080u,   /* 0x120..0x12C */
  0x00400080u, 0x00000000u, 0x00000080u, 0x00000000u,   /* 0x130..0x13C */
  0x00500680u, 0x00000000u, 0x00000000u, 0x00000000u,   /* 0x140..0x14C */
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,   /* 0x150..0x15C */
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,   /* 0x160..0x16C */
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,   /* 0x170..0x17C */
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,   /* 0x180..0x18C */
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000014u,   /* 0x190..0x19C */
  0x0001F664u, 0x00000000u, 0x00000080u, 0x00000020u,   /* 0x1A0..0x1AC */
  0x10400000u, 0x10402000u, 0x10402800u, 0x00000000u,   /* 0x1B0..0x1BC */
};

/* dual 项的期望：1280x720、行距 5120、0x20000000 -> 0x21000000（参考脚本 rga3_table_1280.py
   按 [J] 第 2 节的同一字段来源计算）。 */
static const uint32_t k_vprga3_dual1280[48] = {
  0x00500681u, 0x00000000u, 0x00000000u, 0x00000000u,
  0x20000000u, 0x200E1000u, 0x20119400u, 0x00000500u,
  0x00000000u, 0x02D00500u, 0x00000000u, 0x02D00500u,
  0x02D00500u, 0x00000000u, 0x00000500u, 0x00000000u,
  0x00500680u, 0x00000000u, 0x00000000u, 0x00000000u,
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000014u,
  0x0001F664u, 0x00000000u, 0x00000500u, 0x00000140u,
  0x21000000u, 0x210E1000u, 0x21119400u, 0x00000000u,
};

/* copy 项的表：48 个写值与 [J] 第 2 节逐个相等；0x1BC 为 0。 */
static void
TestRga3TableCopy (void)
{
  uint32_t T[VP_RGA3_REG_COUNT];
  int      Ok;
  uint32_t I;

  g_why[0] = '\0';
  memset (T, 0xAA, sizeof (T));
  Ok = ExpectU32 ("VpRga3CopyTable(128, 64, 512, 0x10000000, 0x10400000)",
                  (uint32_t)VpRga3CopyTable (128u, 64u, 512u, 0x10000000u, 0x10400000u, T), 1u);
  for (I = 0u; Ok && (I < VP_RGA3_REG_COUNT); I++) {
    char Field[32];

    snprintf (Field, sizeof (Field), "0x%03X", (unsigned)(VP_RGA3_REG_FIRST + I * 4u));
    Ok = Ok && ExpectU32 (Field, T[I], k_vprga3_copy128[I]);
  }
  Expect ("rga3-table-copy-128", Ok);
}

/* dual 项的表：尺寸字段 (720<<16)|1280、行距字段 0x500、三对像素地址字段是两个基址与它们的
   YUV 派生偏移；其余 47（或 48）条里只另有控制字与 0x1BC 的 0。 */
static void
TestRga3TableDual (void)
{
  uint32_t T[VP_RGA3_REG_COUNT];
  int      Ok;
  uint32_t I;

  g_why[0] = '\0';
  Ok = ExpectU32 ("VpRga3CopyTable(1280, 720, 5120, 0x20000000, 0x21000000)",
                  (uint32_t)VpRga3CopyTable (1280u, 720u, 5120u, 0x20000000u, 0x21000000u, T), 1u);
  for (I = 0u; Ok && (I < VP_RGA3_REG_COUNT); I++) {
    char Field[32];

    snprintf (Field, sizeof (Field), "0x%03X", (unsigned)(VP_RGA3_REG_FIRST + I * 4u));
    Ok = Ok && ExpectU32 (Field, T[I], k_vprga3_dual1280[I]);
  }
  /* 小单点名的三处：尺寸字段 (720 << 16) | 1280 一类、行距字段 0x500、像素地址字段为两个基址。 */
  Ok = Ok && ExpectU32 ("0x124 is (720 << 16) | 1280", T[9], (720u << 16) | 1280u);
  Ok = Ok && ExpectU32 ("0x11C stride word", T[7], 0x500u);
  Ok = Ok && ExpectU32 ("0x110 src base", T[4], 0x20000000u);
  Ok = Ok && ExpectU32 ("0x1B0 dst base", T[44], 0x21000000u);
  Expect ("rga3-table-dual-1280", Ok);
}

/* 参数越界不生成：行距不是 4 的倍数、行距小于宽度的 4 倍、宽或高为 0 或超上限、Out 为空；
   拒绝时 48 个值全部清 0。 */
static void
TestRga3TableRefused (void)
{
  static const struct {
    const char *Name;
    uint32_t    W;
    uint32_t    H;
    uint32_t    Stride;
  } k_cases[] = {
    { "rga3-refused-stride-510",   128u,  64u,  510u },
    { "rga3-refused-stride-short", 128u,  64u,  508u },
    { "rga3-refused-w0",           0u,    64u,  512u },
    { "rga3-refused-h0",           128u,  0u,   512u },
    { "rga3-refused-w-too-big",    8177u, 64u,  8177u * 4u },
    { "rga3-refused-h-too-big",    128u,  8177u, 512u },
  };
  unsigned C;
  int      Ok = 1;
  uint32_t I;

  g_why[0] = '\0';
  for (C = 0u; C < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); C++) {
    uint32_t T[VP_RGA3_REG_COUNT];

    memset (T, 0xAA, sizeof (T));
    Ok = Ok && ExpectI32 ("refused",
                          VpRga3CopyTable (k_cases[C].W, k_cases[C].H, k_cases[C].Stride,
                                           0x10000000u, 0x10400000u, T), 0);
    for (I = 0u; I < VP_RGA3_REG_COUNT; I++) {
      Ok = Ok && ExpectU32 ("cleared", T[I], 0u);
    }
  }
  Ok = Ok && ExpectI32 ("null out", VpRga3CopyTable (128u, 64u, 512u, 0x10000000u, 0x10400000u, NULL), 0);
  Expect ("rga3-table-refused", Ok);
}

/* 提交私有数据的整表填写：头是单元 7 与格式 0x500、48 条按偏移升序；地址条目的标志只在
   地址表内且取值非 0 的六条上（win0 与写出的 Y、U、V），win1 的三条取值为 0、不带标志。 */
static void
TestRga3Priv (void)
{
  uint32_t         T[VP_RGA3_REG_COUNT];
  RKG_VID_SUB_PRIV Sp;
  int              Ok;
  uint32_t         I;
  uint32_t         Flagged = 0u;

  g_why[0] = '\0';
  (void)VpRga3CopyTable (128u, 64u, 512u, 0x10000000u, 0x10400000u, T);
  VpRga3PrivInit (&Sp, T);
  Ok = ExpectU32 ("sizeof(RKG_VID_SUB_PRIV)", (uint32_t)sizeof (Sp), RKG_VID_SUB_PRIV_SIZE);
  Ok = Ok && ExpectU32 ("Magic", Sp.Magic, RKG_VID_SUB_PRIV_MAGIC);
  Ok = Ok && ExpectU32 ("Version", Sp.Version, RKG_VID_SUB_PRIV_VERSION);
  Ok = Ok && ExpectU32 ("Unit", Sp.Unit, RKG_VID_SUB_UNIT_RGA3);
  Ok = Ok && ExpectU32 ("Format", Sp.Format, RKG_VID_SUB_FMT_RGA3);
  Ok = Ok && ExpectU32 ("Count", Sp.Count, 48u);
  Ok = Ok && ExpectU32 ("Flags", Sp.Flags, 0u);
  for (I = 0u; I < 48u; I++) {
    char Field[32];

    snprintf (Field, sizeof (Field), "entry %u reg", I);
    Ok = Ok && ExpectU32 (Field, Sp.Entry[I].Reg, (uint32_t)(VP_RGA3_REG_FIRST + I * 4u));
    snprintf (Field, sizeof (Field), "entry %u flags", I);
    Ok = Ok && ExpectU32 (Field, Sp.Entry[I].Flags, VpRga3AddrFlag (Sp.Entry[I].Reg, Sp.Entry[I].Value));
    if (Sp.Entry[I].Flags != 0u) {
      Flagged++;
    }
  }
  Ok = Ok && ExpectU32 ("flagged entries", Flagged, 6u);
  /* 标志的边界：地址表内取值非 0 才置位；表外的 0x120（WIN0_FBC_OFF，相对偏移不是地址）与
     0x1BC 都不置位；win1 的 0x150 取值非 0 时是地址、照置位。 */
  Ok = Ok && ExpectU32 ("flag 0x110 nonzero", VpRga3AddrFlag (0x110u, 0x10000000u), RKG_VID_REG_F_IOVA);
  Ok = Ok && ExpectU32 ("flag 0x150 nonzero", VpRga3AddrFlag (0x150u, 0x1234u), RKG_VID_REG_F_IOVA);
  Ok = Ok && ExpectU32 ("flag 0x150 zero", VpRga3AddrFlag (0x150u, 0u), 0u);
  Ok = Ok && ExpectU32 ("flag 0x120 nonzero", VpRga3AddrFlag (0x120u, 0x1234u), 0u);
  Ok = Ok && ExpectU32 ("flag 0x1BC", VpRga3AddrFlag (0x1BCu, 0x1234u), 0u);
  Expect ("rga3-priv-flags", Ok);
}

/* 输入图样与 [J] 第 3 节的样本逐字节相同：前四个像素与最后一个像素 (127,63) 的四个字节
   （FE FC 40 FF）。 */
static void
TestRga3Pattern (void)
{
  static uint8_t Buf[512u * 64u];                  /* 128x64、行距 512：32 KiB，静态区 */
  int            Ok = 1;
  uint32_t       I;
  uint32_t       V;

  g_why[0] = '\0';
  VpRga3FillPattern (Buf, 128u, 64u, 512u);
  /* [J] 第 3 节：(x,y) 的四个字节位于 y*512 + x*4。 */
  V = ((uint32_t)Buf[0] << 24) | ((uint32_t)Buf[1] << 16) | ((uint32_t)Buf[2] << 8) | Buf[3];
  Ok = Ok && ExpectU32 ("pixel (0,0) bytes", V, 0x000000FFu);
  V = ((uint32_t)Buf[4] << 24) | ((uint32_t)Buf[5] << 16) | ((uint32_t)Buf[6] << 8) | Buf[7];
  Ok = Ok && ExpectU32 ("pixel (1,0) bytes", V, 0x020001FFu);
  V = ((uint32_t)Buf[8] << 24) | ((uint32_t)Buf[9] << 16) | ((uint32_t)Buf[10] << 8) | Buf[11];
  Ok = Ok && ExpectU32 ("pixel (2,0) bytes", V, 0x040002FFu);
  V = ((uint32_t)Buf[12] << 24) | ((uint32_t)Buf[13] << 16) | ((uint32_t)Buf[14] << 8) | Buf[15];
  Ok = Ok && ExpectU32 ("pixel (3,0) bytes", V, 0x060003FFu);
  I = 63u * 512u + 127u * 4u;
  V = ((uint32_t)Buf[I] << 24) | ((uint32_t)Buf[I + 1u] << 16) | ((uint32_t)Buf[I + 2u] << 8) | Buf[I + 3u];
  Ok = Ok && ExpectU32 ("pixel (127,63) bytes", V, 0xFEFC40FFu);
  Expect ("rga3-pattern", Ok);
}

/* 读回的分类：相同 / 全 0xCD / R、B 互换 / A 为 0 / 第 100 字节不同，五类各判一次，OTHER 另核
   偏移。图像 64x2、行距 256：偏移 100 落在第 0 行第 25 个像素的首字节。 */
static void
TestRga3Classify (void)
{
  static uint8_t Expect2[256u * 2u];
  static uint8_t Got[256u * 2u];
  uint32_t       Off;
  int            Cmp;

  g_why[0] = '\0';
  VpRga3FillPattern (Expect2, 64u, 2u, 256u);

  /* 相同。 */
  memcpy (Got, Expect2, sizeof (Got));
  Off = 0xFFFFFFFFu;
  Cmp = VpRga3Classify (Expect2, Got, 64u, 2u, 256u, &Off);
  Expect ("rga3-classify-identical", (Cmp == VP_RGA3_CMP_OK) && (Off == 0xFFFFFFFFu));

  /* 全 0xCD：作业没有写出。 */
  memset (Got, VP_RGA3_FILL_BYTE, sizeof (Got));
  Cmp = VpRga3Classify (Expect2, Got, 64u, 2u, 256u, &Off);
  Expect ("rga3-classify-unchanged", Cmp == VP_RGA3_CMP_UNCHANGED);

  /* R、B 互换，G 与 A 原样（两行的全部像素）。 */
  memcpy (Got, Expect2, sizeof (Got));
  for (Off = 0u; Off < sizeof (Got); Off += 4u) {
    uint8_t Tmp = Got[Off];

    Got[Off] = Got[Off + 2u];
    Got[Off + 2u] = Tmp;
  }
  Cmp = VpRga3Classify (Expect2, Got, 64u, 2u, 256u, &Off);
  Expect ("rga3-classify-rb-swapped", Cmp == VP_RGA3_CMP_RB_SWAPPED);

  /* 只有 A 为 0。 */
  memcpy (Got, Expect2, sizeof (Got));
  for (Off = 3u; Off < sizeof (Got); Off += 4u) {
    Got[Off] = 0u;
  }
  Cmp = VpRga3Classify (Expect2, Got, 64u, 2u, 256u, &Off);
  Expect ("rga3-classify-alpha-zero", Cmp == VP_RGA3_CMP_ALPHA_ZERO);

  /* 第 100 字节不同：OTHER 且偏移 100。 */
  memcpy (Got, Expect2, sizeof (Got));
  Got[100] = (uint8_t)(Got[100] ^ 0x55u);
  Off = 0xFFFFFFFFu;
  Cmp = VpRga3Classify (Expect2, Got, 64u, 2u, 256u, &Off);
  Expect ("rga3-classify-other", (Cmp == VP_RGA3_CMP_OTHER) && (Off == 100u));

  /* 读回像素在源图里的位置：输入取开发板实测的两次 copy 读回（-rga3 与 -rga3fault 各一次，字节见下面两个数组），
     图样 128×64、行距 512。期望坐标由图样的定义反解：R = 2x、G = 4y、B = x ^ y，即 (76,56) 与 (0,32)；填充值
     CD CD CD CD 与图样之外的值找不到。 */
  {
    static uint8_t Src[512u * 64u];
    static const uint8_t Board1[4] = { 0x98u, 0xE0u, 0x74u, 0xFFu };
    static const uint8_t Board2[4] = { 0x00u, 0x80u, 0x20u, 0xFFu };
    static const uint8_t Fill[4] = { VP_RGA3_FILL_BYTE, VP_RGA3_FILL_BYTE, VP_RGA3_FILL_BYTE, VP_RGA3_FILL_BYTE };
    static const uint8_t Alpha0[4] = { 0x00u, 0x00u, 0x00u, 0x00u };
    uint32_t X = 0xFFFFFFFFu;
    uint32_t Y = 0xFFFFFFFFu;
    int      F1;
    int      F2;

    VpRga3FillPattern (Src, 128u, 64u, 512u);
    F1 = VpRga3FindSrcPixel (Src, 128u, 64u, 512u, Board1, &X, &Y);
    Expect ("rga3-find-src-board-rga3", (F1 == 1) && (X == 76u) && (Y == 56u) && ((Y * 512u + X * 4u) == 28976u));
    X = 0xFFFFFFFFu;
    Y = 0xFFFFFFFFu;
    F2 = VpRga3FindSrcPixel (Src, 128u, 64u, 512u, Board2, &X, &Y);
    Expect ("rga3-find-src-board-rga3fault", (F2 == 1) && (X == 0u) && (Y == 32u) && ((Y * 512u + X * 4u) == 16384u));
    Expect ("rga3-find-src-none",
            (VpRga3FindSrcPixel (Src, 128u, 64u, 512u, Fill, &X, &Y) == 0) &&
            (VpRga3FindSrcPixel (Src, 128u, 64u, 512u, Alpha0, &X, &Y) == 0) &&
            (VpRga3FindSrcPixel (Src, 128u, 64u, 512u, NULL, &X, &Y) == 0) &&
            (VpRga3FindSrcPixel (NULL, 128u, 64u, 512u, Board1, &X, &Y) == 0));
  }

  /* 分类的名字。 */
  {
    int Ok = (strcmp (VpRga3CmpName (VP_RGA3_CMP_OK), "identical") == 0) &&
             (strcmp (VpRga3CmpName (VP_RGA3_CMP_UNCHANGED), "UNCHANGED") == 0) &&
             (strcmp (VpRga3CmpName (VP_RGA3_CMP_RB_SWAPPED), "RB_SWAPPED") == 0) &&
             (strcmp (VpRga3CmpName (VP_RGA3_CMP_ALPHA_ZERO), "ALPHA_ZERO") == 0) &&
             (strcmp (VpRga3CmpName (VP_RGA3_CMP_OTHER), "OTHER") == 0);

    Expect ("rga3-classify-names", Ok);
  }
}

/* VIDEO_STATE 第 9 版的偏移表：本组按偏移读 RGA3 三段，偏移要照第 9 版的口径（第 8 版
   1240 字节之后：Rg0 段 12 个字段、Rg1 段 12 个字段、RgMc 段 4 个字段，共 1352 字节）。
   结构的总长跟随共享头的当前版本（第 10 版 1400 字节，第 9 版 1352，更老的共享头是 1240；
   本组读的偏移都在第 9 版的 1352 字节之内，不随更高的版本变）。 */
static void
TestRga3StateLayout (void)
{
  int Ok = 1;

  g_why[0] = '\0';
#if defined(RKGPU_VIDEO_STATE_SIZE_V10)
  Ok = Ok && ExpectU32 ("sizeof(rkgpu_video_state)", (uint32_t)sizeof (rkgpu_video_state),
                        RKGPU_VIDEO_STATE_SIZE_V10);
#elif defined(RKGPU_VIDEO_STATE_SIZE_V9)
  Ok = Ok && ExpectU32 ("sizeof(rkgpu_video_state)", (uint32_t)sizeof (rkgpu_video_state),
                        RKGPU_VIDEO_STATE_SIZE_V9);
#else
  Ok = Ok && ExpectU32 ("sizeof(rkgpu_video_state)", (uint32_t)sizeof (rkgpu_video_state),
                        RKGPU_VIDEO_STATE_SIZE_V8);
#endif
  Ok = Ok && ExpectU32 ("V9 size", VP_RGA3_STATE_V9_SIZE, 1352u);
  Ok = Ok && ExpectU32 ("Rg0Submit offset", VP_RGA3_STATE_V9_RG0_SUBMIT, 1240u);
  Ok = Ok && ExpectU32 ("Rg0Start offset", VP_RGA3_STATE_V9_RG0_START, 1248u);
  Ok = Ok && ExpectU32 ("Rg0Fail offset", VP_RGA3_STATE_V9_RG0_FAIL, 1256u);
  Ok = Ok && ExpectU32 ("Rg0Reset offset", VP_RGA3_STATE_V9_RG0_RESET, 1264u);
  Ok = Ok && ExpectU32 ("Rg0Reject offset", VP_RGA3_STATE_V9_RG0_REJECT, 1268u);
  Ok = Ok && ExpectU32 ("Rg0Fault offset", VP_RGA3_STATE_V9_RG0_FAULT, 1272u);
  Ok = Ok && ExpectU32 ("Rg0Node offset", VP_RGA3_STATE_V9_RG0_NODE, 1280u);
  Ok = Ok && ExpectU32 ("Rg1Submit offset", VP_RGA3_STATE_V9_RG1_SUBMIT, 1288u);
  Ok = Ok && ExpectU32 ("Rg1Start offset", VP_RGA3_STATE_V9_RG1_START, 1296u);
  Ok = Ok && ExpectU32 ("Rg1Fail offset", VP_RGA3_STATE_V9_RG1_FAIL, 1304u);
  Ok = Ok && ExpectU32 ("Rg1Reset offset", VP_RGA3_STATE_V9_RG1_RESET, 1312u);
  Ok = Ok && ExpectU32 ("Rg1Reject offset", VP_RGA3_STATE_V9_RG1_REJECT, 1316u);
  Ok = Ok && ExpectU32 ("Rg1Fault offset", VP_RGA3_STATE_V9_RG1_FAULT, 1320u);
  Ok = Ok && ExpectU32 ("Rg1Node offset", VP_RGA3_STATE_V9_RG1_NODE, 1328u);
  Ok = Ok && ExpectU32 ("Rg1InflightMax offset", VP_RGA3_STATE_V9_RG1_INFLIGHTMAX, 1332u);
  Ok = Ok && ExpectU32 ("RgMcNodeInflightMax offset", VP_RGA3_STATE_V9_RGMC_NODE_INFLIGHT, 1336u);
  Ok = Ok && ExpectU32 ("RgMcPairStart offset", VP_RGA3_STATE_V9_RGMC_PAIR, 1340u);
  Expect ("rga3-state-layout", Ok);
}

/* VpRga3StateCoresGet：在 1352 字节的出参缓冲里按第 9 版的偏移放读数，读出的两核段逐项相同
   （取数的偏移与 rga3-state-layout 核过的常量是同一批）。 */
static void
TestRga3StateCoresGet (void)
{
  static uint8_t Buf[VP_RGA3_STATE_V9_SIZE];
  VP_RGA3_CORES  C;
  int            Ok = 1;

  g_why[0] = '\0';
  memset (Buf, 0, sizeof (Buf));
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG0_START)  = 11u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG0_FAIL)   = 12u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG0_RESET)  = 13u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG0_REJECT) = 14u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG0_FAULT)  = 15u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG0_NODE)   = 16u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG1_START)  = 21u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG1_FAIL)   = 22u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG1_RESET)  = 23u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG1_REJECT) = 24u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG1_FAULT)  = 25u;
  *(uint32_t *)(void *)(Buf + VP_RGA3_STATE_V9_RG1_NODE)   = 26u;
  memset (&C, 0, sizeof (C));
  VpRga3StateCoresGet (Buf, &C);
  Ok = ExpectU32 ("core0 Start", C.Start[0], 11u);
  Ok = Ok && ExpectU32 ("core0 Fail", C.Fail[0], 12u);
  Ok = Ok && ExpectU32 ("core0 Reset", C.Reset[0], 13u);
  Ok = Ok && ExpectU32 ("core0 Reject", C.Reject[0], 14u);
  Ok = Ok && ExpectU32 ("core0 Fault", C.Fault[0], 15u);
  Ok = Ok && ExpectU32 ("core0 Node", C.Node[0], 16u);
  Ok = Ok && ExpectU32 ("core1 Start", C.Start[1], 21u);
  Ok = Ok && ExpectU32 ("core1 Fail", C.Fail[1], 22u);
  Ok = Ok && ExpectU32 ("core1 Reset", C.Reset[1], 23u);
  Ok = Ok && ExpectU32 ("core1 Reject", C.Reject[1], 24u);
  Ok = Ok && ExpectU32 ("core1 Fault", C.Fault[1], 25u);
  Ok = Ok && ExpectU32 ("core1 Node", C.Node[1], 26u);
  Expect ("rga3-state-cores", Ok);
}

/* -rga3reject 的五张坏表与 -rga3fault 的肇事表：以 copy 项的好表（128x64 的表装进提交
   私有数据）为底，每张只改一处，其余条目与头的其它字段都和好表相同。坏表期望的原因码与字段名
   照单元 7 的校验（driver/video_wtab.h）；预留区区间是开发板实测的 [0x200000, 0x10200000)
   （起点 0x200000 见 driver/paging.c 建进程一段注释的“实测起点 0x200000”，长度 256 MiB 见
   driver/render.h 的 RKG_RESV_SIZE）；输入取该区间的中段 0x08200000，中段本身不是板测值，按算式与探针
   VpRunRga3Reject 的 ResvVa（ResvStart + ResvSize/2）同值；肇事地址取开发板实测的页错误
   地址 0xFFC00000：2026-11-08 那次的页错误行 “E vdec: page fault group 1 addr 0xffc00000
   write”，2026-11-19 那次的内核日志里另有 venc 的同地址一行。 */
static void
TestRga3Bad (void)
{
  uint32_t         T[VP_RGA3_REG_COUNT];
  RKG_VID_SUB_PRIV Good;
  RKG_VID_SUB_PRIV Bad;
  int              Ok = 1;
  uint32_t         I;
  uint32_t         K;

  g_why[0] = '\0';
  (void)VpRga3CopyTable (128u, 64u, 512u, 0x10000000u, 0x10400000u, T);
  VpRga3PrivInit (&Good, T);

  for (K = 0u; K < VP_RGA3_BAD_COUNT; K++) {
    Ok = Ok && ExpectI32 ("built", VpRga3BadBuild (K, &Good, 0x08200000u, &Bad), 1);
    /* 头与条目逐项核：Magic、Version、Flags 与全部条目的 Reg、Flags 除被改的那一处外都与好表
       相同；Count、Unit、Format 与被改条目的 Value 按种类单独核。 */
    Ok = Ok && ExpectU32 ("Magic", Bad.Magic, Good.Magic);
    Ok = Ok && ExpectU32 ("Version", Bad.Version, Good.Version);
    Ok = Ok && ExpectU32 ("Flags", Bad.Flags, Good.Flags);
    for (I = 0u; I < 48u; I++) {
      char Field[48];

      if ((K == VP_RGA3_BAD_DROP_1BC) && (I >= 47u)) {
        continue;                                /* 删去的第 48 条不再核对 */
      }
      snprintf (Field, sizeof (Field), "kind %u entry %u reg", (unsigned)K, (unsigned)I);
      Ok = Ok && ExpectU32 (Field, Bad.Entry[I].Reg, Good.Entry[I].Reg);
      snprintf (Field, sizeof (Field), "kind %u entry %u flags", (unsigned)K, (unsigned)I);
      Ok = Ok && ExpectU32 (Field, Bad.Entry[I].Flags, Good.Entry[I].Flags);
      if (((K == VP_RGA3_BAD_RSVD_1BC) && (I == 47u)) ||
          ((K == VP_RGA3_BAD_IOVA_RESV) && (I == VP_RGA3_ENTRY_WR_Y))) {
        continue;                                /* 被改的取值按种类单独核 */
      }
      snprintf (Field, sizeof (Field), "kind %u entry %u value", (unsigned)K, (unsigned)I);
      Ok = Ok && ExpectU32 (Field, Bad.Entry[I].Value, Good.Entry[I].Value);
    }
    if (K == VP_RGA3_BAD_DROP_1BC) {
      Ok = Ok && ExpectU32 ("drop-1bc Count", Bad.Count, 47u);
      Ok = Ok && ExpectU32 ("drop-1bc Unit", Bad.Unit, Good.Unit);
      Ok = Ok && ExpectU32 ("drop-1bc Format", Bad.Format, Good.Format);
      Ok = Ok && ExpectU32 ("drop-1bc 0x1B8 kept", Bad.Entry[46u].Value, Good.Entry[46u].Value);
    } else {
      Ok = Ok && ExpectU32 ("Count", Bad.Count, 48u);
      if (K == VP_RGA3_BAD_RSVD_1BC) {
        Ok = Ok && ExpectU32 ("rsvd-1bc value", Bad.Entry[47u].Value, 1u);
        Ok = Ok && ExpectU32 ("rsvd-1bc Unit", Bad.Unit, Good.Unit);
        Ok = Ok && ExpectU32 ("rsvd-1bc Format", Bad.Format, Good.Format);
      } else if (K == VP_RGA3_BAD_FMT_501) {
        Ok = Ok && ExpectU32 ("fmt-0x501 Format", Bad.Format, RKG_VID_SUB_FMT_RGA3 + 1u);
        Ok = Ok && ExpectU32 ("fmt-0x501 Unit", Bad.Unit, Good.Unit);
      } else if (K == VP_RGA3_BAD_UNIT_6) {
        Ok = Ok && ExpectU32 ("unit-6 Unit", Bad.Unit, RKG_VID_SUB_UNIT_VEPU121);
        Ok = Ok && ExpectU32 ("unit-6 Format", Bad.Format, Good.Format);
      } else if (K == VP_RGA3_BAD_IOVA_RESV) {
        Ok = Ok && ExpectU32 ("iova-resv value", Bad.Entry[VP_RGA3_ENTRY_WR_Y].Value, 0x08200000u);
        Ok = Ok && ExpectU32 ("iova-resv flags", Bad.Entry[VP_RGA3_ENTRY_WR_Y].Flags, RKG_VID_REG_F_IOVA);
      }
    }
  }

  /* 生成不出的输入：Kind 越界、IOVA_RESV 没有预留区地址、Out 为空；肇事表的地址为 0 或 Out
     为空。 */
  Ok = Ok && ExpectI32 ("kind refused", VpRga3BadBuild (VP_RGA3_BAD_COUNT, &Good, 0x08200000u, &Bad), 0);
  Ok = Ok && ExpectI32 ("no-resv refused",
                        VpRga3BadBuild (VP_RGA3_BAD_IOVA_RESV, &Good, VP_RGA3_BAD_NO_RESV, &Bad), 0);
  Ok = Ok && ExpectI32 ("null out refused", VpRga3BadBuild (0u, &Good, 0x08200000u, NULL), 0);
  Ok = Ok && ExpectI32 ("fault built", VpRga3FaultBuild (&Good, 0xFFC00000u, &Bad), 1);
  Ok = Ok && ExpectU32 ("fault value", Bad.Entry[VP_RGA3_ENTRY_WR_Y].Value, 0xFFC00000u);
  Ok = Ok && ExpectU32 ("fault flags", Bad.Entry[VP_RGA3_ENTRY_WR_Y].Flags, RKG_VID_REG_F_IOVA);
  Ok = Ok && ExpectU32 ("fault Unit", Bad.Unit, Good.Unit);
  Ok = Ok && ExpectU32 ("fault Format", Bad.Format, Good.Format);
  Ok = Ok && ExpectU32 ("fault src kept", Bad.Entry[4u].Value, Good.Entry[4u].Value);
  Ok = Ok && ExpectI32 ("fault zero refused", VpRga3FaultBuild (&Good, 0u, &Bad), 0);
  Ok = Ok && ExpectI32 ("fault null refused", VpRga3FaultBuild (&Good, 0xFFC00000u, NULL), 0);
  Expect ("rga3-bad-tables", Ok);
}

/* 增量判定（-rga3reject 与 -rga3fault 的判据输入）：两核 Reject 的合计增量等于被拒的条数；
   肇事核只有一核的 Fault 加 1（两核都加或都不加时分不出）；一轮隔离判肇事核 Fault 与 Reset
   各加 1、另一核 Fail、Fault、Reset 三项不变；32 位回绕由无符号减法吸收。 */
static void
TestRga3Delta (void)
{
  VP_RGA3_CORES B;
  VP_RGA3_CORES A;
  int           Ok = 1;

  g_why[0] = '\0';
  memset (&B, 0, sizeof (B));
  memset (&A, 0, sizeof (A));

  Ok = Ok && ExpectI32 ("reject +1 on core 0", VpRga3RejectDelta (5u, 7u, 6u, 7u, 1u), 1);
  Ok = Ok && ExpectI32 ("reject +1 on core 1", VpRga3RejectDelta (5u, 7u, 5u, 8u, 1u), 1);
  Ok = Ok && ExpectI32 ("reject +0 want 0", VpRga3RejectDelta (5u, 7u, 5u, 7u, 0u), 1);
  Ok = Ok && ExpectI32 ("reject +2 not 1", VpRga3RejectDelta (5u, 7u, 6u, 8u, 1u), 0);
  Ok = Ok && ExpectI32 ("reject wrap", VpRga3RejectDelta (0xFFFFFFFFu, 0u, 0u, 0u, 1u), 1);

  Ok = Ok && ExpectI32 ("fault core 0", VpRga3FaultCoreOf (1u, 2u, 5u, 5u), 0);
  Ok = Ok && ExpectI32 ("fault core 1", VpRga3FaultCoreOf (1u, 1u, 5u, 6u), 1);
  Ok = Ok && ExpectI32 ("fault none", VpRga3FaultCoreOf (1u, 1u, 5u, 5u), -1);
  Ok = Ok && ExpectI32 ("fault both", VpRga3FaultCoreOf (1u, 2u, 5u, 6u), -1);
  Ok = Ok && ExpectI32 ("fault wrap", VpRga3FaultCoreOf (0xFFFFFFFFu, 0u, 5u, 5u), 0);

  /* 一轮隔离：核 0 肇事（Fault 与 Reset 各加 1），成立。 */
  B.Fault[0] = 1u;
  B.Reset[0] = 3u;
  B.Fail[0] = 2u;
  B.Fault[1] = 5u;
  B.Reset[1] = 0u;
  B.Fail[1] = 0u;
  A = B;
  A.Fault[0] = 2u;
  A.Reset[0] = 4u;
  Ok = Ok && ExpectI32 ("round core 0 fault", VpRga3FaultCoreOf (B.Fault[0], A.Fault[0], B.Fault[1], A.Fault[1]), 0);
  Ok = Ok && ExpectI32 ("round core 0 ok", VpRga3RoundOk (0, &B, &A), 1);

  /* Reset 没有加 1 或加了 2：判不成立。 */
  A.Reset[0] = 3u;
  Ok = Ok && ExpectI32 ("round reset missing", VpRga3RoundOk (0, &B, &A), 0);
  A.Reset[0] = 5u;
  Ok = Ok && ExpectI32 ("round reset +2", VpRga3RoundOk (0, &B, &A), 0);

  /* 另一核的 Fault、Reset、Fail 各变一次：各判不成立。 */
  A.Reset[0] = 4u;
  A.Fault[1] = 6u;
  Ok = Ok && ExpectI32 ("round other fault", VpRga3RoundOk (0, &B, &A), 0);
  A.Fault[1] = 5u;
  A.Reset[1] = 1u;
  Ok = Ok && ExpectI32 ("round other reset", VpRga3RoundOk (0, &B, &A), 0);
  A.Reset[1] = 0u;
  A.Fail[1] = 1u;
  Ok = Ok && ExpectI32 ("round other fail", VpRga3RoundOk (0, &B, &A), 0);
  A.Fail[1] = 0u;

  /* 分不出肇事核（-1）：判不成立。 */
  Ok = Ok && ExpectI32 ("round no core", VpRga3RoundOk (-1, &B, &A), 0);

  /* 核 1 肇事的一轮。 */
  A = B;
  A.Fault[1] = 6u;
  A.Reset[1] = 1u;
  Ok = Ok && ExpectI32 ("round core 1 ok", VpRga3RoundOk (1, &B, &A), 1);
  Expect ("rga3-fault-delta", Ok);
}

static void
TestRga3 (void)
{
  TestRga3TableCopy ();
  TestRga3TableDual ();
  TestRga3TableRefused ();
  TestRga3Priv ();
  TestRga3Pattern ();
  TestRga3Classify ();
  TestRga3StateLayout ();
  TestRga3StateCoresGet ();
  TestRga3Bad ();
  TestRga3Delta ();
}

/* ============================================================================================================
 * IEP2 探针的纯函数（vdecprobe_iep2.h）
 * ============================================================================================================ */

/* [I]（参考脚本 iep2_job_ref.py）第 2 节的写表：64x64 个像素、行距 64 字节的 I1O1T，输入 0x10000000、
   输出顶场 0x10100000、运动检测 0x10200000、运动向量 0x10400000。探针另给 ROI 与底场两块真实缓冲
   （0x10500000 与 0x10600000），因此 0x08C、0x0B4、0x0BC 三条与 [I] 的两处 0 不同，其余 57 条逐字节
   相同（真实输入）。 */
static const uint32_t k_vpiep2_i1o1t[VP_IEP2_REG_COUNT] = {
  0x00010303u, 0x00100010u, 0x00000010u, 0x003F003Fu, 0x0002FF05u,   /* 0x004..0x040 */
  0x10000000u, 0x10000000u, 0x10000000u, 0x10001000u, 0x10001400u,   /* 0x060..0x070 */
  0x10001000u, 0x10001400u, 0x10001000u, 0x10001400u, 0x10200000u,   /* 0x074..0x084 */
  0x10400000u, 0x10500000u,                                           /* 0x088..0x08C */
  0x10100000u, 0x10600000u, 0x10101000u, 0x10601000u, 0x10200000u,   /* 0x0B0..0x0C0 */
  0x10400000u,                                                       /* 0x0C4 */
  0x00000164u, 0x3C3C001Eu,                                           /* 0x0E0..0x0E4 */
  0x00000000u, 0x00000000u, 0x00000000u, 0x0002000Du,                 /* 0x0F0..0x0FC */
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,                 /* 0x100..0x10C */
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,                 /* 0x110..0x11C */
  0x001444A5u, 0x00001B24u, 0x00000000u, 0x00000000u, 0x0000000Cu,   /* 0x120..0x130 */
  0x00000001u, 0x001004FFu,                                           /* 0x134..0x138 */
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,                 /* 0x140..0x14C */
  0x01010000u, 0x06050302u, 0x0F0D0A08u, 0x1C191512u,                 /* 0x150..0x15C */
  0x2B282420u, 0x3634312Eu, 0x3D3C3A38u, 0x40403F3Eu,                 /* 0x160..0x16C */
  0x40404040u, 0x40404040u, 0x40404040u, 0x40404040u                  /* 0x170..0x17C */
};

/* 探针给 18 个地址的取值：次序同 VP_IEP2_A_*。 */
static void
Vpiep2Addrs (uint32_t *Addr)
{
  Addr[VP_IEP2_A_SRC_CURY]  = 0x10000000u;
  Addr[VP_IEP2_A_SRC_NXTY]  = 0x10000000u;
  Addr[VP_IEP2_A_SRC_PREY]  = 0x10000000u;
  Addr[VP_IEP2_A_SRC_CURUV] = 0x10001000u;
  Addr[VP_IEP2_A_SRC_CURV]  = 0x10001400u;
  Addr[VP_IEP2_A_SRC_NXTUV] = 0x10001000u;
  Addr[VP_IEP2_A_SRC_NXTV]  = 0x10001400u;
  Addr[VP_IEP2_A_SRC_PREUV] = 0x10001000u;
  Addr[VP_IEP2_A_SRC_PREV]  = 0x10001400u;
  Addr[VP_IEP2_A_SRC_MD]    = 0x10200000u;
  Addr[VP_IEP2_A_SRC_MV]    = 0x10400000u;
  Addr[VP_IEP2_A_ROI]       = 0x10500000u;
  Addr[VP_IEP2_A_DST_TOPY]  = 0x10100000u;
  Addr[VP_IEP2_A_DST_BOTY]  = 0x10600000u;
  Addr[VP_IEP2_A_DST_TOPC]  = 0x10101000u;
  Addr[VP_IEP2_A_DST_BOTC]  = 0x10601000u;
  Addr[VP_IEP2_A_DST_MD]    = 0x10200000u;
  Addr[VP_IEP2_A_DST_MV]    = 0x10400000u;
}

/* 单元 8 的 60 个可写偏移（升序）。单测自己写一份：与头里的 k_vpIep2Regs 独立，
   任何一方的偏移改错都会在这里比出来。 */
static const uint16_t k_vpiep2_offsets[VP_IEP2_REG_COUNT] = {
  0x004u, 0x030u, 0x034u, 0x038u, 0x040u,
  0x060u, 0x064u, 0x068u, 0x06Cu, 0x070u, 0x074u, 0x078u, 0x07Cu, 0x080u, 0x084u, 0x088u, 0x08Cu,
  0x0B0u, 0x0B4u, 0x0B8u, 0x0BCu, 0x0C0u, 0x0C4u,
  0x0E0u, 0x0E4u,
  0x0F0u, 0x0F4u, 0x0F8u, 0x0FCu,
  0x100u, 0x104u, 0x108u, 0x10Cu, 0x110u, 0x114u, 0x118u, 0x11Cu,
  0x120u, 0x124u, 0x128u, 0x12Cu, 0x130u, 0x134u, 0x138u,
  0x140u, 0x144u, 0x148u, 0x14Cu, 0x150u, 0x154u, 0x158u, 0x15Cu,
  0x160u, 0x164u, 0x168u, 0x16Cu, 0x170u, 0x174u, 0x178u, 0x17Cu
};

/* i1o1t 的表：60 个写值与 [I] 第 2 节逐个相等（三个地址条目按真实缓冲），条数 60、偏移与无
   单测自写的清单逐个相等。 */
static void
TestIep2TableI1O1T (void)
{
  uint32_t T[VP_IEP2_REG_COUNT];
  uint32_t Addr[VP_IEP2_ADDR_COUNT];
  int      Ok;
  uint32_t I;

  g_why[0] = '\0';
  memset (T, 0xAA, sizeof (T));
  Vpiep2Addrs (Addr);
  Ok = ExpectI32 ("VpIep2Table(I1O1T, 64, 64)", VpIep2Table (VP_IEP2_MODE_I1O1T, 64u, 64u, Addr, T), 1);
  for (I = 0u; Ok && (I < VP_IEP2_REG_COUNT); I++) {
    char Field[32];

    snprintf (Field, sizeof (Field), "reg[%u] (0x%03X)", (unsigned)I, (unsigned)k_vpIep2Regs[I]);
    Ok = Ok && ExpectU32 (Field, T[I], k_vpiep2_i1o1t[I]);
  }
  Ok = Ok && ExpectU32 ("count", (uint32_t)VP_IEP2_REG_COUNT, 60u);
  for (I = 0u; Ok && (I < VP_IEP2_REG_COUNT); I++) {
    char Field[32];

    snprintf (Field, sizeof (Field), "offset[%u]", (unsigned)I);
    Ok = Ok && ExpectU32 (Field, (uint32_t)k_vpIep2Regs[I], (uint32_t)k_vpiep2_offsets[I]);
  }
  /* 地址条目的下标连续：0x060 在 5、0x0C4 在 22（VpIep2PrivInit 与 VpIep2Table 共用这条次序）。 */
  Ok = Ok && ExpectU32 ("addr 0x060 at 5", k_vpIep2Regs[5], 0x060u);
  Ok = Ok && ExpectU32 ("addr 0x0C4 at 22", k_vpIep2Regs[22], 0x0C4u);
  Ok = Ok && ExpectU32 ("0x004 at 0", k_vpIep2Regs[VP_IEP2_ENTRY_CONFIG0], 0x004u);
  Ok = Ok && ExpectU32 ("0x0B0 at 17", k_vpIep2Regs[VP_IEP2_ENTRY_DST_TOPY], 0x0B0u);
  Ok = Ok && ExpectU32 ("0x17C at 59", k_vpIep2Regs[VP_IEP2_ENTRY_MTN15], 0x17Cu);
  Expect ("iep2-table-i1o1t", Ok);
}

/* BYPASS 的表：只有 0x040（DIL_CONFIG0）不同，值 0x0002FF08（模式 8），其余 59 条与 i1o1t 相同。 */
static void
TestIep2TableBypass (void)
{
  uint32_t T[VP_IEP2_REG_COUNT];
  uint32_t Addr[VP_IEP2_ADDR_COUNT];
  int      Ok;
  uint32_t I;
  uint32_t Diff = 0u;

  g_why[0] = '\0';
  Vpiep2Addrs (Addr);
  Ok = ExpectI32 ("VpIep2Table(BYPASS, 64, 64)", VpIep2Table (VP_IEP2_MODE_BYPASS, 64u, 64u, Addr, T), 1);
  Ok = Ok && ExpectU32 ("0x040 DIL_CONFIG0", T[4], 0x0002FF08u);
  for (I = 0u; I < VP_IEP2_REG_COUNT; I++) {
    if (T[I] != k_vpiep2_i1o1t[I]) {
      Diff++;
      Ok = Ok && ExpectU32 ("the only differing entry is 0x040", k_vpIep2Regs[I], 0x040u);
    }
  }
  Ok = Ok && ExpectU32 ("differing entries", Diff, 1u);
  Expect ("iep2-table-bypass", Ok);
}

/* 参数越界不生成：宽或高为 0、宽不是 4 的倍数、宽高超上限、模式不是两个之一、Addr 或 Out 为空；
   拒绝时 60 个值全部清 0。 */
static void
TestIep2TableRefused (void)
{
  static const struct {
    const char *Name;
    uint32_t    Mode;
    uint32_t    W;
    uint32_t    H;
  } k_cases[] = {
    { "iep2-refused-w0",       VP_IEP2_MODE_I1O1T, 0u,    64u },
    { "iep2-refused-h0",       VP_IEP2_MODE_I1O1T, 64u,   0u },
    { "iep2-refused-w-odd",    VP_IEP2_MODE_I1O1T, 66u,   64u },
    { "iep2-refused-w-big",    VP_IEP2_MODE_I1O1T, 2052u, 64u },
    { "iep2-refused-h-big",    VP_IEP2_MODE_I1O1T, 64u,   2052u },
    { "iep2-refused-mode-6",   6u,                 64u,   64u },
  };
  uint32_t Addr[VP_IEP2_ADDR_COUNT];
  unsigned C;
  int      Ok = 1;
  uint32_t I;

  g_why[0] = '\0';
  Vpiep2Addrs (Addr);
  for (C = 0u; C < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); C++) {
    uint32_t T[VP_IEP2_REG_COUNT];

    memset (T, 0xAA, sizeof (T));
    Ok = Ok && ExpectI32 ("refused", VpIep2Table (k_cases[C].Mode, k_cases[C].W, k_cases[C].H, Addr, T), 0);
    for (I = 0u; I < VP_IEP2_REG_COUNT; I++) {
      Ok = Ok && ExpectU32 ("cleared", T[I], 0u);
    }
  }
  Ok = Ok && ExpectI32 ("null addrs", VpIep2Table (VP_IEP2_MODE_I1O1T, 64u, 64u, NULL, Addr), 0);
  Ok = Ok && ExpectI32 ("null out", VpIep2Table (VP_IEP2_MODE_I1O1T, 64u, 64u, Addr, NULL), 0);
  Expect ("iep2-table-refused", Ok);
}

/* 提交私有数据的整表填写：头是单元 8 与格式 0x600、60 条按偏移升序、用户序号写在 16400；
   地址条目的标志只在地址表内且取值非 0 的条目上（本项 18 条全是真实缓冲、都带标志）。 */
static void
TestIep2Priv (void)
{
  uint32_t             T[VP_IEP2_REG_COUNT];
  uint32_t             Addr[VP_IEP2_ADDR_COUNT];
  RKG_VID_SUB_ENC_PRIV Sp;
  int                  Ok;
  uint32_t             I;
  uint32_t             Flagged = 0u;

  g_why[0] = '\0';
  Vpiep2Addrs (Addr);
  (void)VpIep2Table (VP_IEP2_MODE_I1O1T, 64u, 64u, Addr, T);
  VpIep2PrivInit (&Sp, T, 7u);
  Ok = ExpectU32 ("sizeof(RKG_VID_SUB_ENC_PRIV)", (uint32_t)sizeof (Sp), RKG_VID_SUB_ENC_PRIV_SIZE);
  Ok = Ok && ExpectU32 ("Magic", Sp.Table.Magic, RKG_VID_SUB_PRIV_MAGIC);
  Ok = Ok && ExpectU32 ("Version", Sp.Table.Version, RKG_VID_SUB_PRIV_VERSION);
  Ok = Ok && ExpectU32 ("Unit", Sp.Table.Unit, RKG_VID_SUB_UNIT_IEP2);
  Ok = Ok && ExpectU32 ("Format", Sp.Table.Format, RKG_VID_SUB_FMT_IEP2);
  Ok = Ok && ExpectU32 ("Count", Sp.Table.Count, 60u);
  Ok = Ok && ExpectU32 ("Flags", Sp.Table.Flags, 0u);
  Ok = Ok && ExpectU32 ("UserSeq", (uint32_t)Sp.UserSeq, 7u);
  Ok = Ok && ExpectU32 ("UserSeq offset", (uint32_t)RKGPU_W_OFFSETOF (RKG_VID_SUB_ENC_PRIV, UserSeq), 16400u);
  for (I = 0u; I < VP_IEP2_REG_COUNT; I++) {
    char Field[40];

    snprintf (Field, sizeof (Field), "entry %u reg", (unsigned)I);
    Ok = Ok && ExpectU32 (Field, Sp.Table.Entry[I].Reg, (uint32_t)k_vpIep2Regs[I]);
    snprintf (Field, sizeof (Field), "entry %u flags", (unsigned)I);
    Ok = Ok && ExpectU32 (Field, Sp.Table.Entry[I].Flags,
                          VpIep2AddrFlag (Sp.Table.Entry[I].Reg, Sp.Table.Entry[I].Value));
    snprintf (Field, sizeof (Field), "entry %u value", (unsigned)I);
    Ok = Ok && ExpectU32 (Field, Sp.Table.Entry[I].Value, T[I]);
    if (Sp.Table.Entry[I].Flags != 0u) {
      Flagged++;
    }
  }
  Ok = Ok && ExpectU32 ("flagged entries", Flagged, 18u);
  /* 标志的边界：地址表内取值非 0 才置位；表外的 0x030、0x0E0、0x17C 不置位。 */
  Ok = Ok && ExpectU32 ("flag 0x060 nonzero", VpIep2AddrFlag (0x060u, 0x10000000u), RKG_VID_REG_F_IOVA);
  Ok = Ok && ExpectU32 ("flag 0x08C nonzero", VpIep2AddrFlag (0x08Cu, 0x10500000u), RKG_VID_REG_F_IOVA);
  Ok = Ok && ExpectU32 ("flag 0x0C4 nonzero", VpIep2AddrFlag (0x0C4u, 0x10400000u), RKG_VID_REG_F_IOVA);
  Ok = Ok && ExpectU32 ("flag 0x08C zero", VpIep2AddrFlag (0x08Cu, 0u), 0u);
  Ok = Ok && ExpectU32 ("flag 0x030", VpIep2AddrFlag (0x030u, 0x00100010u), 0u);
  Ok = Ok && ExpectU32 ("flag 0x0E0", VpIep2AddrFlag (0x0E0u, 0x164u), 0u);
  Ok = Ok && ExpectU32 ("flag 0x17C", VpIep2AddrFlag (0x17Cu, 0x40404040u), 0u);
  Expect ("iep2-priv-flags", Ok);
}

/* 两种输入图样：均匀灰的 Y 全 0x5A、UV 与缓冲其余部分全 0x80；BYPASS 的图样按住标生成，取四个角与
   两个 UV 样本核对。 */
static void
TestIep2Pattern (void)
{
  static uint8_t Buf[VP_IEP2_IN_BYTES];
  int            Ok = 1;

  g_why[0] = '\0';
  VpIep2FillUniform (Buf, (uint32_t)sizeof (Buf));
  Ok = Ok && ExpectU32 ("uniform Y[0]", Buf[0], VP_IEP2_GRAY_Y);
  Ok = Ok && ExpectU32 ("uniform Y[last of the plane]", Buf[VP_IEP2_Y_BYTES - 1u], VP_IEP2_GRAY_Y);
  Ok = Ok && ExpectU32 ("uniform UV[0]", Buf[VP_IEP2_Y_BYTES], VP_IEP2_GRAY_UV);
  Ok = Ok && ExpectU32 ("uniform UV[last of the frame]", Buf[VP_IEP2_FRAME_BYTES - 1u], VP_IEP2_GRAY_UV);
  Ok = Ok && ExpectU32 ("uniform margin[frame]", Buf[VP_IEP2_FRAME_BYTES], VP_IEP2_GRAY_UV);
  Ok = Ok && ExpectU32 ("uniform margin[last]", Buf[sizeof (Buf) - 1u], VP_IEP2_GRAY_UV);

  memset (Buf, 0x00, sizeof (Buf));
  VpIep2FillPattern (Buf, VP_IEP2_W, VP_IEP2_H, VP_IEP2_STRIDE);
  Ok = Ok && ExpectU32 ("pattern Y(0,0)", Buf[0], 0u);
  Ok = Ok && ExpectU32 ("pattern Y(1,0)", Buf[1], 4u);
  Ok = Ok && ExpectU32 ("pattern Y(0,1)", Buf[VP_IEP2_STRIDE], 1u);
  Ok = Ok && ExpectU32 ("pattern Y(63,63)", Buf[(63u * VP_IEP2_STRIDE) + 63u], (63u * 4u + 63u) & 0xFFu);
  Ok = Ok && ExpectU32 ("pattern UV(0,0)", Buf[VP_IEP2_Y_BYTES], 0u);
  Ok = Ok && ExpectU32 ("pattern UV(1,0)", Buf[VP_IEP2_Y_BYTES + 1u], 2u);
  Ok = Ok && ExpectU32 ("pattern UV(0,1)", Buf[VP_IEP2_Y_BYTES + VP_IEP2_STRIDE], 1u);
  Ok = Ok && ExpectU32 ("pattern UV(63,31)", Buf[VP_IEP2_Y_BYTES + (31u * VP_IEP2_STRIDE) + 63u],
                        ((63u * 2u) ^ 31u) & 0xFFu);
  Expect ("iep2-pattern", Ok);
}

/* 均匀灰判定：全等回 OK；一个字节不同回 OTHER 并写第一个不同的偏移；整块仍是 0xCC 回 UNCHANGED
   （哪怕它同时也不等于期望）；分类的英文名。 */
static void
TestIep2Classify (void)
{
  static uint8_t Want[VP_IEP2_FRAME_BYTES];
  static uint8_t Got[VP_IEP2_FRAME_BYTES];
  uint32_t       Off = 0xFFFFFFFFu;
  int            Ok = 1;

  g_why[0] = '\0';
  VpIep2FillUniform (Want, (uint32_t)sizeof (Want));
  memcpy (Got, Want, sizeof (Got));
  Ok = Ok && ExpectI32 ("classify identical", VpIep2Classify (Want, Got, VP_IEP2_FRAME_BYTES, &Off),
                        VP_IEP2_CMP_OK);

  /* 一个字节不同：偏移写到那个字节。两处不同时写第一个。 */
  Got[1000] = 0x00u;
  Got[2000] = 0x01u;
  Off = 0xFFFFFFFFu;
  Ok = Ok && ExpectI32 ("classify other", VpIep2Classify (Want, Got, VP_IEP2_FRAME_BYTES, &Off),
                        VP_IEP2_CMP_OTHER);
  Ok = Ok && ExpectU32 ("classify other offset", Off, 1000u);

  /* 整块是哨兵：UNCHANGED，与期望无关。 */
  memset (Got, (int)VP_IEP2_FILL_BYTE, sizeof (Got));
  Off = 0xFFFFFFFFu;
  Ok = Ok && ExpectI32 ("classify unchanged", VpIep2Classify (Want, Got, VP_IEP2_FRAME_BYTES, &Off),
                        VP_IEP2_CMP_UNCHANGED);

  /* 首字节不是哨兵、其余全等：OK（不是 UNCHANGED）。 */
  memcpy (Got, Want, sizeof (Got));
  Ok = Ok && ExpectI32 ("classify first byte equal", VpIep2Classify (Want, Got, VP_IEP2_FRAME_BYTES, NULL),
                        VP_IEP2_CMP_OK);
  Ok = Ok && (strcmp (VpIep2CmpName (VP_IEP2_CMP_OK), "identical") == 0) &&
       (strcmp (VpIep2CmpName (VP_IEP2_CMP_UNCHANGED), "UNCHANGED") == 0) &&
       (strcmp (VpIep2CmpName (VP_IEP2_CMP_OTHER), "OTHER") == 0);
  Expect ("iep2-classify", Ok);
}

/* 四张坏表与肇事表：每张只改一处，其余条目、头的其它字段与用户序号都和好表相同。 */
static void
TestIep2Bad (void)
{
  uint32_t             T[VP_IEP2_REG_COUNT];
  uint32_t             Addr[VP_IEP2_ADDR_COUNT];
  RKG_VID_SUB_ENC_PRIV Good;
  RKG_VID_SUB_ENC_PRIV Bad;
  RKG_VID_SUB_ENC_PRIV Fault;
  int                  Ok = 1;
  uint32_t             I;

  g_why[0] = '\0';
  Vpiep2Addrs (Addr);
  (void)VpIep2Table (VP_IEP2_MODE_I1O1T, 64u, 64u, Addr, T);
  VpIep2PrivInit (&Good, T, 3u);

  /* 删去 0x17C 一条：59 条，最后一条是 0x178。 */
  memset (&Bad, 0xAA, sizeof (Bad));
  Ok = Ok && ExpectI32 ("bad drop-17c built", VpIep2BadBuild (VP_IEP2_BAD_DROP_17C, &Good, 0u, &Bad), 1);
  Ok = Ok && ExpectU32 ("bad drop-17c count", Bad.Table.Count, 59u);
  Ok = Ok && ExpectU32 ("bad drop-17c last reg", Bad.Table.Entry[58].Reg, 0x178u);
  Ok = Ok && ExpectU32 ("bad drop-17c keeps 0x004", Bad.Table.Entry[0].Value, 0x00010303u);

  /* 0x004 置 bit21：值 0x00210303，其余条目不变。 */
  Ok = Ok && ExpectI32 ("bad reset built", VpIep2BadBuild (VP_IEP2_BAD_RESET_21, &Good, 0u, &Bad), 1);
  Ok = Ok && ExpectU32 ("bad reset 0x004", Bad.Table.Entry[0].Value, 0x00210303u);
  Ok = Ok && ExpectU32 ("bad reset keeps 0x040", Bad.Table.Entry[4].Value, 0x0002FF05u);
  Ok = Ok && ExpectU32 ("bad reset keeps 0x17C", Bad.Table.Entry[59].Value, 0x40404040u);

  /* 头的格式改 0x601，单元仍是 8。 */
  Ok = Ok && ExpectI32 ("bad fmt built", VpIep2BadBuild (VP_IEP2_BAD_FMT_601, &Good, 0u, &Bad), 1);
  Ok = Ok && ExpectU32 ("bad fmt format", Bad.Table.Format, 0x601u);
  Ok = Ok && ExpectU32 ("bad fmt unit", Bad.Table.Unit, RKG_VID_SUB_UNIT_IEP2);

  /* 0x060 指到预留区：其余 17 个地址条目与全部非地址条目不变。 */
  Ok = Ok && ExpectI32 ("bad iova built", VpIep2BadBuild (VP_IEP2_BAD_IOVA_RESV, &Good, 0x48000000u, &Bad), 1);
  Ok = Ok && ExpectU32 ("bad iova 0x060", Bad.Table.Entry[5].Value, 0x48000000u);
  Ok = Ok && ExpectU32 ("bad iova 0x060 flags", Bad.Table.Entry[5].Flags, RKG_VID_REG_F_IOVA);
  for (I = 0u; I < VP_IEP2_REG_COUNT; I++) {
    if (I != VP_IEP2_ENTRY_CURY) {
      Ok = Ok && ExpectU32 ("bad iova keeps the entries", Bad.Table.Entry[I].Value, Good.Table.Entry[I].Value);
    }
  }
  Ok = Ok && ExpectI32 ("bad iova without reservation", VpIep2BadBuild (VP_IEP2_BAD_IOVA_RESV, &Good,
                                                                       VP_IEP2_BAD_NO_RESV, &Bad), 0);
  Ok = Ok && ExpectI32 ("bad kind out of range", VpIep2BadBuild (VP_IEP2_BAD_COUNT, &Good, 0u, &Bad), 0);
  Ok = Ok && ExpectI32 ("bad null out", VpIep2BadBuild (VP_IEP2_BAD_DROP_17C, &Good, 0u, NULL), 0);

  /* 肇事表：只有 0x0B0 换成没有映射的地址，用户序号不动。 */
  Ok = Ok && ExpectI32 ("fault built", VpIep2FaultBuild (&Good, 0xFFC00000u, &Fault), 1);
  Ok = Ok && ExpectU32 ("fault 0x0B0", Fault.Table.Entry[VP_IEP2_ENTRY_DST_TOPY].Value, 0xFFC00000u);
  Ok = Ok && ExpectU32 ("fault keeps 0x0B8", Fault.Table.Entry[19].Value, 0x10101000u);
  Ok = Ok && ExpectU32 ("fault keeps the user sequence", (uint32_t)Fault.UserSeq, 3u);
  for (I = 0u; I < VP_IEP2_REG_COUNT; I++) {
    if (I != VP_IEP2_ENTRY_DST_TOPY) {
      Ok = Ok && ExpectU32 ("fault keeps the entries", Fault.Table.Entry[I].Value, Good.Table.Entry[I].Value);
    }
  }
  Ok = Ok && ExpectI32 ("fault address 0", VpIep2FaultBuild (&Good, 0u, &Fault), 0);
  Expect ("iep2-bad", Ok);
}

/* VIDEO_STATE 第 10 版的 IEP2 段偏移：第 9 版的 1352 字节之后 12 个字段，IepReset 1376、IepReject 1380、
   IepFault 1384、IepNode 1392。结构的总长跟随共享头的当前版本（第 10 版 1400 字节）。 */
static void
TestIep2StateLayout (void)
{
  int Ok = 1;

  g_why[0] = '\0';
#if defined(RKGPU_VIDEO_STATE_SIZE_V10)
  Ok = Ok && ExpectU32 ("sizeof(rkgpu_video_state)", (uint32_t)sizeof (rkgpu_video_state),
                        RKGPU_VIDEO_STATE_SIZE_V10);
#else
  Ok = Ok && ExpectU32 ("sizeof(rkgpu_video_state)", (uint32_t)sizeof (rkgpu_video_state),
                        RKGPU_VIDEO_STATE_SIZE_V9);
#endif
  Ok = Ok && ExpectU32 ("V10 size", VP_IEP2_STATE_V10_SIZE, 1400u);
  Ok = Ok && ExpectU32 ("IepSubmit offset", VP_IEP2_STATE_V10_SUBMIT, 1352u);
  Ok = Ok && ExpectU32 ("IepStart offset", VP_IEP2_STATE_V10_START, 1360u);
  Ok = Ok && ExpectU32 ("IepDone offset", VP_IEP2_STATE_V10_DONE, 1364u);
  Ok = Ok && ExpectU32 ("IepReset offset", VP_IEP2_STATE_V10_RESET, 1376u);
  Ok = Ok && ExpectU32 ("IepReject offset", VP_IEP2_STATE_V10_REJECT, 1380u);
  Ok = Ok && ExpectU32 ("IepFault offset", VP_IEP2_STATE_V10_FAULT, 1384u);
  Ok = Ok && ExpectU32 ("IepNode offset", VP_IEP2_STATE_V10_NODE, 1392u);
#ifdef RKGPU_VIDEO_STATE_SIZE_V10
  Ok = Ok && ExpectU32 ("IepReset in the struct",
                        (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, IepReset), 1376u);
  Ok = Ok && ExpectU32 ("IepFault in the struct",
                        (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, IepFault), 1384u);
  Ok = Ok && ExpectU32 ("IepReject in the struct",
                        (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, IepReject), 1380u);
#endif
  Expect ("iep2-state-layout", Ok);
}

static void
TestIep2 (void)
{
  TestIep2TableI1O1T ();
  TestIep2TableBypass ();
  TestIep2TableRefused ();
  TestIep2Priv ();
  TestIep2Pattern ();
  TestIep2Classify ();
  TestIep2Bad ();
  TestIep2StateLayout ();
  TestPtJudge ();
  TestUnmappedScan ();
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunVpp (void)
{
  TestD3d9VpReference ();
  TestVpMatrix601Limited ();
  TestVpMatrix709Limited ();
  TestVpMatrixFullRange ();
  TestVpRoundTrip ();
  TestVpP010 ();
  TestVpPattern ();
  TestVpF16R10 ();
  TestVpGamma22Linear ();
  TestVpMatrix601Full ();
  TestVpMatrix709Full ();
  TestVpFilterRgb ();
  TestVpBlockCenter ();
  TestVpRoute ();
  TestVpMapBackRect ();
  TestVpTwoLayerCenter ();
  TestRga3 ();
  TestIep2 ();
}
