/*
 * vdecprobe_d3d9vp.h：-d3d9vp 与 -dxvahd 两组，经 D3D9 运行时的 DXVA2 视频处理
 * 与 DXVA-HD。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 两组只在显式给出开关时运行，不进缺省组；窗口不显示（不调用 ShowWindow），
 * 后备缓冲 1×1，屏幕上不绘制任何内容。结果经 GetRenderTargetData 读回内存比对。
 *
 * 输入是 CPU 填写的 NV12 与 YUY2 离屏表面，内容取两种：-d3d9dec 解出的第一帧
 * （H.264 的 baseline 段，与 -d3d9dec 同一条解码路径，读回成紧凑排法）与一个
 * 慢变的渐变（亮度每 4 个像素加一级，Cb 随行、Cr 随列慢变）。目标是一张离屏的 X8R8G8B8
 * 渲染目标。五项各一例：BT.601 原尺寸、BT.709 放大 2 倍、BT.601 放大 2 倍（YUY2）、
 * BT.709 原尺寸（YUY2）、一个表面 alpha 128、平面 alpha 1.0 的 A8R8G8B8 子流；两组各另有
 * 一例表面 alpha 255、平面 alpha 0.5 的子流（-d3d9vp 只写 INFO，见 VPD9VP_CASE）；-dxvahd
 * 另有一项把输出画到 CreateRenderTarget 建的普通渲染目标上。
 *
 * -d3d9vp 另有一项 d9_vp_decoded 走 DXVA2 播放的主路径：输入不经 CPU 填写，而是
 * 同一设备上解出第一帧的那张解码目标（DXVA2_VideoDecoderRenderTarget 建的 NV12 表面，
 * 解码器保持存在），直接交给 VideoProcessBlt；参照用同一张表面读回的内容在 CPU 上算。
 *
 * 两组各另有一项自适应去隔行（IEP2）：-d3d9vp 的 d9vp_deint_adaptive 用三样本 T−1、T、
 * T+1 交给驱动自定的自适应设备（设备 GUID 列表里第三个 GUID），对照取 bob 设备；
 * -dxvahd 的 hd_deint_adaptive 用过去、将来各一帧交给报自适应去隔行的处理器，对照取 bob
 * 处理器。两项的图样与判据同 -d3d11vp 的 vp_deint_adaptive（4 行周期的静止图样，只看各
 * 输出要补出的行，要求比 bob 更接近原图一半以上）。不报第三个设备或处理器时 SKIP；
 * 绘制在离屏表面，屏幕上不画。
 *
 * 判据：参照在 CPU 上按同一颜色矩阵（BT.601 或 BT.709、限范围）算，逐通道误差
 * 不超过 VPD9VP_TOL。取样点每 16 像素一个、离边缘 8 像素；放大 2 倍时取输出的
 * 偶数像素（对应源的同一个像素），渐变每 4 个像素只差一级，取样位置差半个像素
 * 带来的差不到一级。
 *
 * 上半是不依赖 D3D 的纯函数（渐变、取样、矩阵、缩放取点、叠层、容差），
 * vdecprobe_test_vpp.c 定义 VDECPROBE_D3D9VP_PURE 后只包含这一部分做逐值单测。
 * 下半是两组的入口 VpRunD3d9Vp、VpRunDxvahd：在 vdecprobe.c 的入口段、
 * vdecprobe_vp.h 与 vdecprobe_d3d9.h 之后包含，复用它们的 Test/Info/Skip、
 * VPD9、Vpd9Open、Vpd9Close、Vpd9Unbuilt、Vpd9SurfaceBuild、Vpd9DecoderBuild、
 * Vpd9Submit、Vpd9DecFree 与 VprYuvToRgb。
 *
 * 两处与别家显卡有关的做法（电脑上 NVIDIA GeForce RTX 4070 SUPER 实测）：
 *   · 视频处理的目标表面经 GetRenderTargetData 读不回来（hr=0x8876086c）：视频
 *     处理的表面不是运行时眼里的渲染目标。读回因此先 StretchRect 到一张普通的
 *     渲染目标，再 GetRenderTargetData。
 *   · DXVA-HD 的每一路要先设 DXVAHD_STREAM_STATE_D3DFORMAT，否则 VideoProcessBltHD
 *     回 E_INVALIDARG（0x80070057）。这个状态在 DDI 里没有对应值（运行时不转给
 *     驱动），本驱动的入口因此收不到它。
 *
 * SKIP 与 FAIL 的界线（与 -d3d9dec 同）：
 *   - 适配器或设备取不到：d9_adapter 或 d9_device 判 FAIL，其余各项 SKIP。
 *   - 处理器、表面、视图无法创建，某一步被拒，输出读不回来：不带 -adapter 选到
 *     本驱动时判 FAIL 并写对象与 hr；别家显卡上记 SKIP（Vpd9Unbuilt）。
 *   - 画出来但与参照不符：本驱动的适配器上判 FAIL 并写第一处不符的坐标与读数；
 *     别家显卡上记 SKIP（那是在核对探针本身）。
 *   - 解码出的第一帧只有 *_nv12_601 与 d9_vp_decoded 两项用到：-expect-h264 off 时
 *     这两项 SKIP；开关打开而解码器无法创建、解不出或读不回来时，这两项按第二条判
 *     （本驱动 FAIL、别家显卡 SKIP）并写原因。其余各项仍然运行。
 *
 * 程序输出的字符串用英文（经 ssh 传回时中文成乱码）。
 */
#ifndef VDECPROBE_D3D9VP_H
#define VDECPROBE_D3D9VP_H

#include <stdint.h>
#include <string.h>

/* ============================================================================================================
 * 纯逻辑：CPU 参照
 * ============================================================================================================ */

/* 逐通道容差。电脑上 NVIDIA GeForce RTX 4070 SUPER 实测：-d3d9vp 五项、-dxvahd 六项，
 * NV12 放大 2 倍的一项各最大偏差 2，其余九项 1（NV12 与 YUY2 的一比一、YUY2 放大 2 倍、
 * A8R8G8B8 子流、普通渲染目标作输出），取 3 留一级余量。Intel
 * UHD Graphics 770 没有接显示输出，D3D9 运行时不枚举它，未测。
 * 依据与读数见 docs/video/testing/vdecprobe/design.md 的"-d3d9vp 与 -dxvahd"一节。 */
#define VPD9VP_TOL 3u

/* 输入尺寸：取 -d3d9dec 解出的第一帧的尺寸。 */
#define VPD9VP_W 320u
#define VPD9VP_H 240u

/* 取样点：每 16 像素一个，离边缘 8 像素（避开缩放与色度的边界效应）。 */
#define VPD9VP_STEP 16u
#define VPD9VP_MARGIN 8u

/* 子流：宽 160，画在输出的右半幅，与主流一比一。 */
#define VPD9VP_SUB_W 160u

/* 一帧输入内容的最大字节数：YUY2 的 320×240 每行 640 字节。 */
#define VPD9VP_BUF_MAX (VPD9VP_W * VPD9VP_H * 2u)

/* 两种输入格式。 */
enum { VPD9VP_NV12 = 0, VPD9VP_YUY2 = 1 };

/* 渐变内容的亮度：每 4 个像素加一级（100～179）。慢变：放大 2 倍时取样位置与
 * 像素中心差半个像素，换算成 8 位分量差不到一级。 */
static uint8_t
Vpd9vpGradientY (uint32_t X)
{
  return (uint8_t)(100u + (X / 4u));
}

/* 渐变内容的色度：Cb 随行每 8 行升一级（96～125），Cr 随列每 16 列升一级
 * （88～107）。两个色度都低于 128，Cr 离 128 至少 21 级：BT.601 与 BT.709 的 G
 * 一项的两个色度系数之差（Cb 0.178、Cr 0.280）乘上色差，在每个取样点上都超过
 * 容差（vdecprobe_test_vpp.c 的 d3d9-vp-gradient-matrix 逐点核对），矩阵用错时每个
 * 取样点都看得出。Cb 与 Cr 随不同的方向变，在大部分位置不相等，YUY2 两个色度的
 * 位置互换看得出。X、Y 是该色度样本覆盖的第一个亮度像素的坐标。 */
static uint8_t
Vpd9vpGradientCb (uint32_t Y)
{
  return (uint8_t)(96u + (Y / 8u));
}

static uint8_t
Vpd9vpGradientCr (uint32_t X)
{
  return (uint8_t)(88u + (X / 16u));
}

/* 按紧凑排法生成 W×H 的渐变（排法见 Vpd9vpSampleYuv）。 */
static void
Vpd9vpGradientFill (int Fmt, uint8_t *Buf, uint32_t W, uint32_t H)
{
  uint32_t X;
  uint32_t Y;

  if (Fmt == VPD9VP_YUY2) {
    for (Y = 0u; Y < H; Y++) {
      for (X = 0u; X < W; X += 2u) {
        uint8_t *P = Buf + ((size_t)Y * W + (size_t)X) * 2u;

        P[0] = Vpd9vpGradientY (X);
        P[1] = Vpd9vpGradientCb (Y);
        P[2] = Vpd9vpGradientY (X + 1u);
        P[3] = Vpd9vpGradientCr (X);
      }
    }
    return;
  }
  for (Y = 0u; Y < H; Y++) {
    for (X = 0u; X < W; X++) {
      Buf[(size_t)Y * W + (size_t)X] = Vpd9vpGradientY (X);
    }
  }
  for (Y = 0u; Y < (H / 2u); Y++) {
    uint8_t *Uv = Buf + (size_t)W * H + (size_t)Y * W;

    for (X = 0u; X < (W / 2u); X++) {
      Uv[(size_t)X * 2u] = Vpd9vpGradientCb (Y * 2u);
      Uv[(size_t)X * 2u + 1u] = Vpd9vpGradientCr (X * 2u);
    }
  }
}

/* 子流的平坦色（R、G、B）：三个分量都取中间值，与主流混合后每一路都看得出
 * 变化。 */
static void
Vpd9vpSubRgb (uint8_t *R, uint8_t *G, uint8_t *B)
{
  *R = 32u;
  *G = 200u;
  *B = 96u;
}

/* 从紧凑排法的输入缓冲取一个像素的 Y、Cb、Cr。
 *   NV12：亮度 W×H 字节，色度平面从 W×H 起，每 2×2 一个样本（Cb、Cr 交错）；
 *   YUY2：每行 W×2 字节，每两个像素一个 4 字节组（Y0 Cb Y1 Cr），色度取组内
 *         那一个，与 D3D9 表面的排法相同。 */
static void
Vpd9vpSampleYuv (int Fmt, const uint8_t *Buf, uint32_t W, uint32_t H, uint32_t X, uint32_t Y,
                 uint8_t *Yv, uint8_t *Cb, uint8_t *Cr)
{
  if (Fmt == VPD9VP_YUY2) {
    const uint8_t *Row = Buf + (size_t)Y * (size_t)W * 2u;
    const size_t   G = (size_t)(X & ~1u) * 2u;

    *Yv = Row[(size_t)X * 2u];
    *Cb = Row[G + 1u];
    *Cr = Row[G + 3u];
    return;
  }
  {
    const uint8_t *Uv = Buf + (size_t)W * (size_t)H + (size_t)(Y / 2u) * (size_t)W +
                        (size_t)((X / 2u) * 2u);

    *Yv = Buf[(size_t)Y * (size_t)W + (size_t)X];
    *Cb = Uv[0];
    *Cr = Uv[1];
  }
}

/* 一个像素的期望 RGB：按矩阵与限范围换算（与驱动绘制层的颜色矩阵同一口径）。 */
static void
Vpd9vpExpectRgb (int Fmt, const uint8_t *Buf, uint32_t W, uint32_t H, uint32_t X, uint32_t Y, int Matrix,
                 uint8_t *R, uint8_t *G, uint8_t *B)
{
  uint8_t Yv = 0u;
  uint8_t Cb = 0u;
  uint8_t Cr = 0u;

  Vpd9vpSampleYuv (Fmt, Buf, W, H, X, Y, &Yv, &Cb, &Cr);
  VprYuvToRgb (Yv, Cb, Cr, Matrix, VPR_LIMITED, R, G, B);
}

/* 输出像素在源里的取样位置：一比一取同一个像素，放大 2 倍取 floor(输出/2)。
 * 缩放器的取样位置在输出像素中心，与这里取的源像素中心最多差半个源像素。 */
static uint32_t
Vpd9vpSrcIndex (uint32_t Out, uint32_t SrcLen, uint32_t DstLen)
{
  uint32_t V;

  if ((SrcLen == 0u) || (DstLen == 0u)) {
    return 0u;
  }
  V = (uint32_t)(((uint64_t)Out * (uint64_t)SrcLen) / (uint64_t)DstLen);
  return (V < SrcLen) ? V : (SrcLen - 1u);
}

/* 两路叠层：上层按 alpha（0～255）与下层混合，一次舍入。 */
static uint32_t
Vpd9vpBlend (uint32_t A255, uint32_t Src, uint32_t Dst)
{
  return (Src * A255 + Dst * (255u - A255) + 127u) / 255u;
}

/* 两个 8 位分量在容差之内。 */
static int
Vpd9vpWithin (uint32_t Got, uint32_t Want, uint32_t Tol)
{
  const int32_t D = (int32_t)Got - (int32_t)Want;

  return ((D >= -(int32_t)Tol) && (D <= (int32_t)Tol)) ? 1 : 0;
}

#ifndef VDECPROBE_D3D9VP_PURE

/* ============================================================================================================
 * 设备部分
 * ============================================================================================================ */

#include <d3d9.h>
#include <dxva2api.h>
#include <dxvahd.h>

/* 一组里的设备：Vpd9Open 建的 D3D9 设备与视频处理服务，以及解出第一帧的那套解码对象
 * （-d3d9vp 的 d9_vp_decoded 把其中的解码目标直接交给 VideoProcessBlt，组结束时才释放）。 */
typedef struct {
  VPD9                            V;
  IDirectXVideoProcessorService  *vps;
  VPD9_DECSET                     dec;        /* 解出第一帧的表面与解码器；decKept 为 0 时全空 */
  UINT                            decSurface; /* 第一帧所在的表面号 */
  int                             decKept;    /* 1 = dec 保留着 */
} VPD9VP_DEV;

/* 一项的配置。Content：0 = 解码出的第一帧（CPU 读回后写进输入表面），1 = 渐变，
 * 2 = 解码出的第一帧（输入就是解码目标本身，不经 CPU，只有 -d3d9vp）；SubA：0 = 没有子流，否则
 * 子流表面的 alpha（0～255，画在右半幅）；OutRt（只有 -dxvahd）：0 = 输出是
 * CreateVideoSurface 建的 VIDEO_OUTPUT 表面，1 = 输出是 CreateRenderTarget 建的普通
 * X8R8G8B8 渲染目标（DDI 文档列的三种视频处理目标之一：带 RenderTarget 位的 RGB
 * 表面）；SubP：子流的平面 alpha（0～255，255 即 1.0，128 即 0.5）；InfoOnly：1 = 比对
 * 结果只写 INFO，不判 PASS 或 FAIL；NoBlend（只有 -dxvahd）：1 = 子流的流 alpha 设 Enable = FALSE，
 * 期望子流不透明（原文：Enable 为假即不做 alpha 混合）。
 *
 * 子流的两个 alpha 都给出：表面 alpha 与平面 alpha。D3D11 与 DXVA-HD 的原文定义混合
 * 系数是两者之积，本驱动三处都这样画；DXVA2 的原文只写子流的像素 alpha 参与混合，没有
 * 写与 PlanarAlpha 怎样组合。电脑上的 NVIDIA 显卡在 DXVA2 一侧只用表面 alpha、在
 * DXVA-HD 一侧把两者相乘（实测见 docs/video/testing/vdecprobe/design.md）。因此：
 *   · 表面 128、平面 1.0：两组都判，期望 50%；
 *   · 表面 255、平面 0.5：DXVA-HD 一组判，期望 50%；DXVA2 一组只写 INFO（组合方式
 *     原文没有写，NVIDIA 在这一例不透明）；
 *   · 表面 128、平面 0.5：DXVA-HD 一组判，期望 25%（两者之积；取两者中较小的一个会得 50%，
 *     前两例都有一个因子是 1.0，分不出这两种做法）；DXVA2 一组只写 INFO；
 *   · 表面 128、Enable = FALSE（只有 DXVA-HD）：期望子流不透明。 */
typedef struct {
  const char *Name;
  int         Fmt;
  int         Matrix;
  int         Scale;
  int         Content;
  int         SubA;
  int         OutRt;
  int         SubP;
  int         InfoOnly;
  int         NoBlend;
  /* 输入与输出的尺寸；为 0 时取起点各项的写法：输入 VPD9VP_W×VPD9VP_H，输出按 Scale 放大。
     Dst 是目标矩形（D3D11/DXVA 的 TargetRect）；为 0 时取整幅输出。两层与留边的用例只给这几项。 */
  UINT        W, H, OW, OH;
  LONG        DstL, DstT, DstR, DstB;
} VPD9VP_CASE;

/* 解码出的第一帧（NV12 紧凑排法）、一项的输入内容与子流的内容。放静态区：YUY2 的
 * 一帧与 A8R8G8B8 的子流都是 153,600 字节，不放栈上。 */
static uint8_t g_vpd9vp_frame[VPD9VP_W * VPD9VP_H * 3u / 2u];
static uint8_t g_vpd9vp_buf[VPD9VP_BUF_MAX];
static uint8_t g_vpd9vp_sub[VPD9VP_SUB_W * VPD9VP_H * 4u];

/* 子流一层的混合系数（0～255）：表面 alpha（SubA）乘平面 alpha（SubP，255 即 1.0），
 * 即 D3D11 与 DXVA-HD 原文的 As × Ap。 */
static uint32_t
Vpd9vpLayerAlpha (uint32_t SubA, uint32_t SubP)
{
  return (SubA * SubP + 127u) / 255u;
}

/* 子流的平面 alpha（0～255）换成 DXVA2 的 16.16 定点与 DXVA-HD 的浮点：255 即 1.0，
 * 其余按 1/256 一级（128 即 0.5，两边都能精确表示）。 */
static float
Vpd9vpPlanarFloat (int SubP)
{
  return (SubP >= 255) ? 1.0f : ((float)SubP / 256.0f);
}

/* 一个 16.16 定点数（DXVA2 的 PlanarAlpha 与 ProcAmp 用）。 */
static DXVA2_Fixed32
Vpd9vpFixed (int Value, unsigned Fraction)
{
  DXVA2_Fixed32 F;

  F.Value = (SHORT)Value;
  F.Fraction = (USHORT)Fraction;
  return F;
}

/* 一个 16.16 定点数的十进制值（只用于 INFO 行）。 */
static double
Vpd9vpFixedValue (DXVA2_Fixed32 F)
{
  return (double)F.Value + ((double)F.Fraction / 65536.0);
}

/* 取处理器四项 ProcAmp 的缺省值填进 *Values（与 EVR 的做法相同：对每一项调
   GetProcAmpRange，取 DefaultValue）。各项的单位与范围由驱动定，探针不自己写
   中性值：同一个 1.0 在一家驱动是缺省，在另一家是最大亮度。回 S_OK = 四项都取到；
   否则回失败的 hr，Why 写哪一项。 */
static HRESULT
Vpd9vpProcAmpDefaults (IDirectXVideoProcessor *Proc, DXVA2_ProcAmpValues *Values, char *Why, size_t Cap)
{
  static const UINT        k_cap[4] = { DXVA2_ProcAmp_Brightness, DXVA2_ProcAmp_Contrast, DXVA2_ProcAmp_Hue,
                                        DXVA2_ProcAmp_Saturation };
  static const char *const k_name[4] = { "Brightness", "Contrast", "Hue", "Saturation" };
  DXVA2_Fixed32           *Dst[4];
  UINT                     I;

  Dst[0] = &Values->Brightness;
  Dst[1] = &Values->Contrast;
  Dst[2] = &Values->Hue;
  Dst[3] = &Values->Saturation;
  for (I = 0u; I < 4u; I++) {
    DXVA2_ValueRange Range;
    HRESULT          Hr;

    memset (&Range, 0, sizeof (Range));
    Hr = Proc->lpVtbl->GetProcAmpRange (Proc, k_cap[I], &Range);
    if (Hr != S_OK) {
      snprintf (Why, Cap, "GetProcAmpRange(%s) failed", k_name[I]);
      return Hr;
    }
    *Dst[I] = Range.DefaultValue;
  }
  return S_OK;
}

/* 把紧凑排法的输入写进表面（NV12、YUY2 或 A8R8G8B8，每行 W、2W、4W 字节）。本驱动的适配器上只直接 Lock：视频格式表面按逻辑高度
 * 直接映射正是被测的路径，锁不上就是该项的失败，回 0 并写对象与 hr。别家显卡的视频
 * 处理表面不保证可锁，锁不上时写进 D3DPOOL_SYSTEMMEM 的离屏表面，再 UpdateSurface
 * 上传，写一行 INFO。逐行拷贝只有一份，写进锁到的那张表面。
 * 回 1 = 写成（Uploaded 非空时 *Uploaded = 1 表示走了上传）；0 = 失败，Why 写哪一步与 hr。 */
static int
Vpd9vpFill (VPD9 *V, IDirect3DSurface9 *Dst, D3DFORMAT Fmt, UINT W, UINT H, const uint8_t *Buf,
            int *Uploaded, char *Why, size_t Cap)
{
  const int IsNv12 = (Fmt == VPD9_FMT_NV12) ? 1 : 0;
  const UINT RowBytes = W * ((IsNv12 != 0) ? 1u : (Fmt == D3DFMT_A8R8G8B8) ? 4u : 2u);
  D3DLOCKED_RECT Lr;
  IDirect3DSurface9 *Sys = NULL;
  IDirect3DSurface9 *Locked = Dst;
  HRESULT Hr;
  UINT Row;

  if (Uploaded != NULL) {
    *Uploaded = 0;
  }
  memset (&Lr, 0, sizeof (Lr));
  Hr = Dst->lpVtbl->LockRect (Dst, &Lr, NULL, 0u);
  if ((Hr != S_OK) && (V->foreign == 0)) {
    snprintf (Why, Cap, "LockRect on the input surface (%ux%u, format 0x%08lx) failed hr=0x%08lx", (unsigned)W,
              (unsigned)H, (unsigned long)Fmt, (unsigned long)Hr);
    return 0;
  }
  if (Hr != S_OK) {
    Info ("d9_vp: LockRect on the input surface hr=0x%08lx on a foreign GPU; uploading it through a system-memory "
          "surface", (unsigned long)Hr);
    Hr = V->dev->lpVtbl->CreateOffscreenPlainSurface (V->dev, W, H, Fmt, D3DPOOL_SYSTEMMEM, &Sys, NULL);
    if ((Hr != S_OK) || (Sys == NULL)) {
      snprintf (Why, Cap, "CreateOffscreenPlainSurface(%ux%u, format 0x%08lx) for the input failed hr=0x%08lx",
                (unsigned)W, (unsigned)H, (unsigned long)Fmt, (unsigned long)Hr);
      return 0;
    }
    memset (&Lr, 0, sizeof (Lr));
    Hr = Sys->lpVtbl->LockRect (Sys, &Lr, NULL, 0u);
    if (Hr != S_OK) {
      snprintf (Why, Cap, "LockRect on the system-memory input failed hr=0x%08lx", (unsigned long)Hr);
      Sys->lpVtbl->Release (Sys);
      return 0;
    }
    Locked = Sys;
  }
  if ((Lr.pBits == NULL) || (Lr.Pitch <= 0)) {
    snprintf (Why, Cap, "the locked input surface has no bits or a pitch of %d", (int)Lr.Pitch);
    (void)Locked->lpVtbl->UnlockRect (Locked);
    if (Sys != NULL) {
      Sys->lpVtbl->Release (Sys);
    }
    return 0;
  }
  for (Row = 0u; Row < H; Row++) {
    memcpy ((uint8_t *)Lr.pBits + (size_t)Row * (size_t)Lr.Pitch, Buf + (size_t)Row * RowBytes, RowBytes);
  }
  if (IsNv12 != 0) {
    for (Row = 0u; Row < (H / 2u); Row++) {
      memcpy ((uint8_t *)Lr.pBits + (size_t)(H + Row) * (size_t)Lr.Pitch,
              Buf + (size_t)W * (size_t)H + (size_t)Row * W, W);
    }
  }
  (void)Locked->lpVtbl->UnlockRect (Locked);
  if (Sys == NULL) {
    return 1;
  }
  Hr = V->dev->lpVtbl->UpdateSurface (V->dev, Sys, NULL, Dst, NULL);
  Sys->lpVtbl->Release (Sys);
  if (Hr != S_OK) {
    snprintf (Why, Cap, "UpdateSurface to the input surface failed hr=0x%08lx", (unsigned long)Hr);
    return 0;
  }
  if (Uploaded != NULL) {
    *Uploaded = 1;
  }
  return 1;
}

/* 填子流表面：VPD9VP_SUB_W × VPD9VP_H 的 A8R8G8B8，整幅是 Vpd9vpSubRgb 的平坦色，
 * 表面 alpha 取 SubA（0～255）。DXVA2 与 DXVA-HD 两组共用。回 1 = 写成；0 = 失败，
 * Why 写哪一步与 hr（Vpd9vpFill）。 */
static int
Vpd9vpFillSub (VPD9 *V, IDirect3DSurface9 *Sub, int SubA, char *Why, size_t Cap)
{
  uint8_t Sr = 0u;
  uint8_t Sg = 0u;
  uint8_t Sb = 0u;
  int     Uploaded = 0;
  size_t  I;

  Vpd9vpSubRgb (&Sr, &Sg, &Sb);
  for (I = 0u; I < (size_t)VPD9VP_SUB_W * VPD9VP_H; I++) {
    uint8_t *P = g_vpd9vp_sub + I * 4u;

    P[0] = Sb;   /* A8R8G8B8 的排法是 B、G、R、A */
    P[1] = Sg;
    P[2] = Sr;
    P[3] = (uint8_t)SubA;
  }
  return Vpd9vpFill (V, Sub, D3DFMT_A8R8G8B8, VPD9VP_SUB_W, VPD9VP_H, g_vpd9vp_sub, &Uploaded, Why, Cap);
}

/* 读回一张 X8R8G8B8 的输出表面。视频处理的表面不是运行时眼里的渲染目标
 * （GetRenderTargetData 对它回 0x8876086c），因此先 StretchRect 到一张普通的
 * 渲染目标，再 GetRenderTargetData 拷到系统内存表面，最后 Lock 逐像素取出 RGB
 * （X8R8G8B8 的排法是 B、G、R、X）。回 1 = 读到。 */
static int
Vpd9vpReadBack (VPD9 *V, IDirect3DSurface9 *Src, UINT W, UINT H, uint32_t *Pix, char *Why, size_t Cap)
{
  IDirect3DSurface9 *Rt = NULL;
  IDirect3DSurface9 *Sys = NULL;
  D3DLOCKED_RECT Lr;
  HRESULT Hr;
  UINT X;
  UINT Y;

  Hr = V->dev->lpVtbl->CreateRenderTarget (V->dev, W, H, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0u, FALSE, &Rt, NULL);
  if ((Hr != S_OK) || (Rt == NULL)) {
    snprintf (Why, Cap, "CreateRenderTarget(%ux%u, X8R8G8B8) for the read-back failed hr=0x%08lx", (unsigned)W,
              (unsigned)H, (unsigned long)Hr);
    return 0;
  }
  Hr = V->dev->lpVtbl->StretchRect (V->dev, Src, NULL, Rt, NULL, D3DTEXF_NONE);
  if (Hr != S_OK) {
    snprintf (Why, Cap, "StretchRect from the output surface to the read-back render target failed hr=0x%08lx",
              (unsigned long)Hr);
    Rt->lpVtbl->Release (Rt);
    return 0;
  }
  Hr = V->dev->lpVtbl->CreateOffscreenPlainSurface (V->dev, W, H, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &Sys, NULL);
  if ((Hr != S_OK) || (Sys == NULL)) {
    snprintf (Why, Cap, "CreateOffscreenPlainSurface(%ux%u, X8R8G8B8) for the read-back failed hr=0x%08lx",
              (unsigned)W, (unsigned)H, (unsigned long)Hr);
    Rt->lpVtbl->Release (Rt);
    return 0;
  }
  Hr = V->dev->lpVtbl->GetRenderTargetData (V->dev, Rt, Sys);
  if (Hr != S_OK) {
    snprintf (Why, Cap, "GetRenderTargetData from the read-back render target failed hr=0x%08lx",
              (unsigned long)Hr);
    Sys->lpVtbl->Release (Sys);
    Rt->lpVtbl->Release (Rt);
    return 0;
  }
  memset (&Lr, 0, sizeof (Lr));
  Hr = Sys->lpVtbl->LockRect (Sys, &Lr, NULL, D3DLOCK_READONLY);
  if ((Hr != S_OK) || (Lr.pBits == NULL) || (Lr.Pitch <= 0)) {
    snprintf (Why, Cap, "LockRect on the read-back surface failed hr=0x%08lx", (unsigned long)Hr);
    Sys->lpVtbl->Release (Sys);
    Rt->lpVtbl->Release (Rt);
    return 0;
  }
  for (Y = 0u; Y < H; Y++) {
    const uint32_t *Row = (const uint32_t *)((const uint8_t *)Lr.pBits + (size_t)Y * (size_t)Lr.Pitch);

    for (X = 0u; X < W; X++) {
      Pix[(size_t)Y * (size_t)W + (size_t)X] = Row[X] & 0x00FFFFFFu;
    }
  }
  (void)Sys->lpVtbl->UnlockRect (Sys);
  Sys->lpVtbl->Release (Sys);
  Rt->lpVtbl->Release (Rt);
  return 1;
}

/* 读回一张 NV12 的解码目标，成紧凑排法（亮度 W×H，色度平面在之后，色度从
 * Height × 行距起；锁定见 Vpd9ReadLock）。回 1 = 读到。 */
static int
Vpd9vpReadNv12 (VPD9 *V, IDirect3DSurface9 *Src, UINT W, UINT H, uint8_t *Dst, char *Why, size_t Cap)
{
  IDirect3DSurface9 *Sys = NULL;
  D3DLOCKED_RECT Lr;
  UINT Row;

  if (Vpd9ReadLock (V, Src, W, H, VPD9_FMT_NV12, "the decoded frame", &Lr, &Sys, Why, Cap) == 0) {
    return 0;
  }
  for (Row = 0u; Row < H; Row++) {
    memcpy (Dst + (size_t)Row * W, (const uint8_t *)Lr.pBits + (size_t)Row * (size_t)Lr.Pitch, W);
  }
  for (Row = 0u; Row < (H / 2u); Row++) {
    memcpy (Dst + (size_t)W * (size_t)H + (size_t)Row * W,
            (const uint8_t *)Lr.pBits + (size_t)(H + Row) * (size_t)Lr.Pitch, W);
  }
  Vpd9ReadUnlock (Src, Sys);
  return 1;
}

/* 用与 -d3d9dec 同一条路径解出 H.264 第一段的第一帧，读回成紧凑排法的 NV12。
 * 回 1 = 读到；0 = 失败，Why 写哪一步（向量解析、表面、解码器、提交、读回）。
 * Keep 非空且读到时，整套解码对象交给 *Keep（第一帧在 *KeepSurface 号表面上），由调用方
 * 以 Vpd9DecFree 释放；否则这里释放。 */
static int
Vpd9vpDecodeFirst (VPD9 *V, uint8_t *Dst, UINT W, UINT H, VPD9_DECSET *Keep, UINT *KeepSurface, char *Why,
                   size_t Cap)
{
  const VDV_SEGMENT *Seg = &k_vdv_segments[0];
  VP_PLAN           *Plan = &g_plans[VP_MAX_PLANS - 1u];
  VPD9_DECSET        D;
  HRESULT            Hr = S_OK;
  const char        *Step = NULL;
  UINT               Layers;
  int                Ok = 0;

  memset (&D, 0, sizeof (D));
  if (VpVectorPrepare (Plan, Seg) == 0) {
    snprintf (Why, Cap, "the H.264 vector segment could not be parsed");
    return 0;
  }
  if ((Plan->Width != W) || (Plan->Height != H)) {
    snprintf (Why, Cap, "the H.264 vector segment is %ux%u, not %ux%u", (unsigned)Plan->Width,
              (unsigned)Plan->Height, (unsigned)W, (unsigned)H);
    VpPlanReset (Plan);
    return 0;
  }
  Layers = VpD3d11PlanLayers (Plan);
  if (Vpd9SurfaceBuild (V, &D, Plan->Width, Plan->Height, Layers, VPD9_FMT_NV12, &Hr) == 0) {
    snprintf (Why, Cap, "the NV12 decode targets could not be created hr=0x%08lx", (unsigned long)Hr);
    Vpd9DecFree (&D);
    VpPlanReset (Plan);
    return 0;
  }
  if (Vpd9DecoderBuild (V, &D, (const GUID *)k_vpd9Guid[VPD9_PROFILE_H264], 2u, "d9_vp_frame", &Hr) == 0) {
    snprintf (Why, Cap, "the H.264 decoder could not be created hr=0x%08lx", (unsigned long)Hr);
    Vpd9DecFree (&D);
    VpPlanReset (Plan);
    return 0;
  }
  {
    VP_PICTURE     *F = &Plan->Frame[0];
    const UINT      Type[4] = { DXVA2_PictureParametersBufferType, DXVA2_InverseQuantizationMatrixBufferType,
                                DXVA2_SliceControlBufferType, DXVA2_BitStreamDateBufferType };
    const void     *Src[4];
    UINT            Bytes[4];
    const UINT      Mbs = ((UINT)F->Pic.wFrameWidthInMbsMinus1 + 1u) * ((UINT)F->Pic.wFrameHeightInMbsMinus1 + 1u);
    const UINT      Surface = VpD3d11FrameLayer (F);

    Src[0] = &F->Pic;
    Src[1] = &F->Qm;
    Src[2] = F->Slices;
    Src[3] = F->Data;
    Bytes[0] = (UINT)sizeof (DXVA_PicParams_H264);
    Bytes[1] = (UINT)sizeof (DXVA_Qmatrix_H264);
    Bytes[2] = (UINT)(F->SliceCount * sizeof (DXVA_Slice_H264_Short));
    Bytes[3] = (UINT)F->Bytes;
    if (Vpd9Submit (V, &D, Surface, Type, Src, Bytes, 4u, Mbs, &Hr, &Step) == 0) {
      snprintf (Why, Cap, "the first frame of the H.264 segment was not submitted: %s (hr=0x%08lx)",
                (Step != NULL) ? Step : "?", (unsigned long)Hr);
    } else if (Vpd9vpReadNv12 (V, D.surf[Surface], Plan->Width, Plan->Height, Dst, Why, Cap) == 0) {
      /* Why 已写 */
    } else {
      Ok = 1;
      if (Keep != NULL) {
        *Keep = D;
        *KeepSurface = Surface;
        memset (&D, 0, sizeof (D));
      }
    }
  }
  Vpd9DecFree (&D);
  VpPlanReset (Plan);
  return Ok;
}

/* 一项的输入、输出尺寸与目标矩形：起点各项不给 W、H、OW、OH 与 Dst 时按 Scale 的旧写法
   （输入 VPD9VP_W×VPD9VP_H、输出按 Scale 放大、目标矩形是整幅输出）。 */
static void
Vpd9vpGeom (const VPD9VP_CASE *C, UINT *W, UINT *H, UINT *OW, UINT *OH,
            LONG *L, LONG *T, LONG *R, LONG *B)
{
  *W = (C->W != 0u) ? C->W : VPD9VP_W;
  *H = (C->H != 0u) ? C->H : VPD9VP_H;
  *OW = (C->OW != 0u) ? C->OW : (*W * (UINT)C->Scale);
  *OH = (C->OH != 0u) ? C->OH : (*H * (UINT)C->Scale);
  if ((C->DstR > C->DstL) && (C->DstB > C->DstT)) {
    *L = C->DstL;
    *T = C->DstT;
    *R = C->DstR;
    *B = C->DstB;
  } else {
    *L = 0;
    *T = 0;
    *R = (LONG)*OW;
    *B = (LONG)*OH;
  }
}

/* 一项的输入内容：渐变或解码出的第一帧。回 1 = 有内容；0 = 没有（只有取第一帧
 * 的一项会这样）。 */
static int
Vpd9vpContent (int Content, int Fmt, UINT W, UINT H, uint8_t *Buf, int FrameOk)
{
  if (Content != 1) {
    if ((FrameOk == 0) || (Fmt != VPD9VP_NV12) || (W != VPD9VP_W) || (H != VPD9VP_H)) {
      return 0;
    }
    memcpy (Buf, g_vpd9vp_frame, sizeof (g_vpd9vp_frame));
    return 1;
  }
  Vpd9vpGradientFill (Fmt, Buf, W, H);
  return 1;
}

/* 用解出的第一帧的一项、而第一帧取不到时的判定。-expect-h264 off 时驱动不报 H.264，
 * 没有可判的对象，记 SKIP；开关打开时解不出或读不回是被测路径的失败，按 Vpd9Unbuilt
 * 判（本驱动的适配器上 FAIL，别家显卡上 SKIP），说明写 FrameWhy。 */
static void
Vpd9vpNoFrame (const VPD9 *V, const char *Name, int ExpectH264, const char *FrameWhy)
{
  char Why[480];

  if (ExpectH264 == 0) {
    Skip (Name, "-expect-h264 off: the first frame of the H.264 segment is not decoded");
    return;
  }
  snprintf (Why, sizeof (Why), "the first frame of the H.264 baseline segment is not available: %s", FrameWhy);
  Vpd9Unbuilt (V, Name, S_OK, Why);
}

/* 一项的判定：读回的每个取样点与 CPU 参照比，逐通道误差不超过 VPD9VP_TOL。取样点在输出上：
   从目标矩形的左上角起每 VPD9VP_STEP 像素一个，离目标矩形的每一处边界 VPD9VP_MARGIN 像素；源位置
   按目标矩形与输入尺寸换算。第一处不符写进 Why，前五处读数写 INFO。回 1 = 全部在容差之内。 */
static int
Vpd9vpCompare (const VPD9VP_CASE *C, const uint8_t *Buf, const uint32_t *Pix,
               UINT W, UINT H, UINT OW, UINT OH, LONG L, LONG T, LONG R, LONG B,
               uint32_t *MaxDiff, char *Why, size_t Cap)
{
  UINT     X;
  UINT     Y;
  const UINT Dw = (UINT)(R - L);
  const UINT Dh = (UINT)(B - T);
  unsigned Points = 0u;
  unsigned Bad = 0u;

  (void)OH;                         /* 读回缓冲的行数由调用方核过；取样只在目标矩形之内 */
  *MaxDiff = 0u;
  for (Y = (UINT)T + VPD9VP_MARGIN; (Y + VPD9VP_MARGIN) <= (UINT)B; Y += VPD9VP_STEP) {
    for (X = (UINT)L + VPD9VP_MARGIN; (X + VPD9VP_MARGIN) <= (UINT)R; X += VPD9VP_STEP) {
      const UINT Sx = Vpd9vpSrcIndex (X - (UINT)L, W, Dw);
      const UINT Sy = Vpd9vpSrcIndex (Y - (UINT)T, H, Dh);
      uint8_t    Wr = 0u;
      uint8_t    Wg = 0u;
      uint8_t    Wb = 0u;
      const uint32_t P = Pix[(size_t)Y * OW + X];
      const uint32_t Gr = (P >> 16) & 0xFFu;
      const uint32_t Gg = (P >> 8) & 0xFFu;
      const uint32_t Gb = P & 0xFFu;
      uint32_t   D;

      Vpd9vpExpectRgb (C->Fmt, Buf, W, H, Sx, Sy, C->Matrix, &Wr, &Wg, &Wb);
      if ((C->SubA != 0) && (Sx >= VPD9VP_SUB_W)) {
        uint8_t Sr = 0u;
        uint8_t Sg = 0u;
        uint8_t Sb = 0u;

        const uint32_t A = (C->NoBlend != 0) ? 255u : Vpd9vpLayerAlpha ((uint32_t)C->SubA, (uint32_t)C->SubP);

        Vpd9vpSubRgb (&Sr, &Sg, &Sb);
        Wr = (uint8_t)Vpd9vpBlend (A, Sr, Wr);
        Wg = (uint8_t)Vpd9vpBlend (A, Sg, Wg);
        Wb = (uint8_t)Vpd9vpBlend (A, Sb, Wb);
      }
      Points++;
      D = (Gr > Wr) ? (Gr - Wr) : (Wr - Gr);
      if (D > *MaxDiff) {
        *MaxDiff = D;
      }
      D = (Gg > Wg) ? (Gg - Wg) : (Wg - Gg);
      if (D > *MaxDiff) {
        *MaxDiff = D;
      }
      D = (Gb > Wb) ? (Gb - Wb) : (Wb - Gb);
      if (D > *MaxDiff) {
        *MaxDiff = D;
      }
      if ((Vpd9vpWithin (Gr, Wr, VPD9VP_TOL) == 0) || (Vpd9vpWithin (Gg, Wg, VPD9VP_TOL) == 0) ||
          (Vpd9vpWithin (Gb, Wb, VPD9VP_TOL) == 0)) {
        if (Bad < 5u) {
          Info ("%s: pixel (%u,%u) got (%u,%u,%u) want (%u,%u,%u) tolerance %u", C->Name, (unsigned)X,
                (unsigned)Y, (unsigned)Gr, (unsigned)Gg, (unsigned)Gb, (unsigned)Wr, (unsigned)Wg,
                (unsigned)Wb, (unsigned)VPD9VP_TOL);
        }
        if (Bad == 0u) {
          snprintf (Why, Cap, "the pixel at (%u,%u) reads (%u,%u,%u), the CPU reference gives (%u,%u,%u), "
                    "tolerance %u per channel", (unsigned)X, (unsigned)Y, (unsigned)Gr, (unsigned)Gg,
                    (unsigned)Gb, (unsigned)Wr, (unsigned)Wg, (unsigned)Wb, (unsigned)VPD9VP_TOL);
        }
        Bad++;
      }
    }
  }
  if (Points == 0u) {
    snprintf (Why, Cap, "no sample point was compared");
    return 0;
  }
  return (Bad == 0u) ? 1 : 0;
}

/* 一项的收尾：读回、比对、判定。PASS 时写一行读数，别家显卡上超差记 SKIP。 */
static void
Vpd9vpJudge (VPD9 *V, const VPD9VP_CASE *C, IDirect3DSurface9 *Out, UINT W, UINT H, UINT OW, UINT OH,
             LONG L, LONG T, LONG R, LONG B, int RouteBad, const char *RouteWhy, char *Why, size_t Cap)
{
  uint32_t *Pix = NULL;
  uint32_t  MaxDiff = 0u;
  int       Ok;

  Pix = (uint32_t *)calloc ((size_t)OW * (size_t)OH, sizeof (uint32_t));
  if (Pix == NULL) {
    Vpd9Unbuilt (V, C->Name, E_OUTOFMEMORY, "the read-back buffer could not be allocated");
    return;
  }
  if (Vpd9vpReadBack (V, Out, OW, OH, Pix, Why, Cap) == 0) {
    Vpd9Unbuilt (V, C->Name, S_OK, Why);
    free (Pix);
    return;
  }
  Ok = Vpd9vpCompare (C, g_vpd9vp_buf, Pix, W, H, OW, OH, L, T, R, B, &MaxDiff, Why, Cap);
  free (Pix);
  if (C->InfoOnly != 0) {
    /* 组合方式原文没有写的一例：只记读数，不判 */
    Info ("%s: surface alpha %d/255 with planar alpha %.4f %s the product (blend factor %u/255), maximum "
          "per-channel deviation %u; not judged (DXVA2 does not define how the two alphas combine)%s%s", C->Name,
          C->SubA, (double)Vpd9vpPlanarFloat (C->SubP), (Ok != 0) ? "matches" : "does not match",
          (unsigned)Vpd9vpLayerAlpha ((uint32_t)C->SubA, (uint32_t)C->SubP), (unsigned)MaxDiff,
          (Ok != 0) ? "" : ": ", (Ok != 0) ? "" : Why);
    return;
  }
  if (Ok != 0) {
    Info ("%s: %ux%u output, %s, %s, maximum per-channel deviation %u of %u allowed", C->Name, (unsigned)OW,
          (unsigned)OH, (C->Fmt == VPD9VP_NV12) ? "NV12" : "YUY2", (C->Matrix == VPR_M709) ? "BT.709" : "BT.601",
          (unsigned)MaxDiff, (unsigned)VPD9VP_TOL);
    if (RouteBad != 0) {
      Test (C->Name, 0, RouteWhy);
      return;
    }
    Test (C->Name, 1, "");
    return;
  }
  if (V->foreign != 0) {
    Skip (C->Name, Why);
    return;
  }
  Test (C->Name, 0, Why);
  return;
}

/* 一项的输入与子流表面：按紧凑排法填好。回 1 = 建成；0 = 失败（Vpd9Unbuilt 已判）。 */
static int
Vpd9vpInputs (VPD9VP_DEV *D, const VPD9VP_CASE *C, D3DFORMAT Fmt, UINT W, UINT H, IDirect3DSurface9 **In,
              IDirect3DSurface9 **Sub)
{
  VPD9   *V = &D->V;
  HRESULT Hr;
  char    Why[400];
  int     Uploaded = 0;

  *In = NULL;
  *Sub = NULL;
  Hr = D->vps->lpVtbl->CreateSurface (D->vps, W, H, 0u, Fmt, D3DPOOL_DEFAULT, 0u,
                                      (DWORD)DXVA2_VideoProcessorRenderTarget, In, NULL);
  if ((Hr != S_OK) || (*In == NULL)) {
    Vpd9Unbuilt (V, C->Name, Hr, "the input surface could not be created");
    return 0;
  }
  Why[0] = '\0';
  if (Vpd9vpFill (V, *In, Fmt, W, H, g_vpd9vp_buf, &Uploaded, Why, sizeof (Why)) == 0) {
    Vpd9Unbuilt (V, C->Name, S_OK, Why);
    return 0;
  }
  if (Uploaded != 0) {
    Info ("%s: the input surface was filled through a system-memory surface and UpdateSurface", C->Name);
  }
  if (C->SubA == 0) {
    return 1;
  }
  Hr = D->vps->lpVtbl->CreateSurface (D->vps, VPD9VP_SUB_W, VPD9VP_H, 0u, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, 0u,
                                      (DWORD)DXVA2_VideoProcessorRenderTarget, Sub, NULL);
  if ((Hr != S_OK) || (*Sub == NULL)) {
    Vpd9Unbuilt (V, C->Name, Hr, "the A8R8G8B8 sub-stream surface could not be created");
    return 0;
  }
  if (Vpd9vpFillSub (V, *Sub, C->SubA, Why, sizeof (Why)) == 0) {
    Vpd9Unbuilt (V, C->Name, S_OK, Why);
    return 0;
  }
  return 1;
}

/* ---- -d3d9vp：DXVA2 视频处理 ---------------------------------------------------------------- */

/* ---- 路径核对：0xE08 的 RGA3 提交计数 ---------------------------------------------------------- */

/*
 * 组入口记下 VPD9 与 -expect-vphw。别家显卡（-adapter 选到电脑显卡）上没有本驱动的 RGA3，
 * 不核路径、只比像素；本驱动的适配器上先读一次 0xE08，读到 RGA3 段才核。起点就有的项不在
 * 期望路径表里，一次也不读。
 */
typedef struct {
  int   Enabled;       /* 1 = 这一组核路径（0xE08 读得到，且带 RGA3 段） */
  int   ExpectVpHw;    /* -expect-vphw on|off */
  VPD9 *V;             /* Escape 与 KMT 句柄在它里面 */
} VPD9VP_ROUTE;

static VPD9VP_ROUTE g_vpd9vpRoute;

/* 读一次 RGA3 提交计数。回 1 = 读到；0 = 读不到，*Why 写原因（版本没有 RGA3 段，或 Escape 读不到）。 */
static int
Vpd9vpRga3Read (uint32_t *Count, char *Why, size_t Cap)
{
  uint32_t Version = 0u;

  return VideoStateRga3 (g_vpd9vpRoute.V->app, Count, &Version, Why, Cap);
}

/* 组开头调用：别家显卡上写一行 INFO 说明不核路径；本驱动的适配器上先读一次，读到 RGA3 段才核。 */
static void
Vpd9vpRouteOpen (VPD9 *V, int ExpectVpHw)
{
  char     Why[240];
  uint32_t Count = 0u;

  memset (&g_vpd9vpRoute, 0, sizeof (g_vpd9vpRoute));
  g_vpd9vpRoute.V = V;
  g_vpd9vpRoute.ExpectVpHw = ExpectVpHw;
  if (V->foreign != 0) {
    Info ("d9_vp: the adapter is not this driver's: the paths are not checked");
    return;
  }
  if (Vpd9vpRga3Read (&Count, Why, sizeof (Why)) != 0) {
    g_vpd9vpRoute.Enabled = 1;
    Info ("d9_vp: the RGA3 submit count is read from Escape 0xE08 (now %u); -expect-vphw %s", (unsigned)Count,
          (ExpectVpHw != 0) ? "on" : "off");
  } else {
    Info ("route not checked (%s)", Why);
  }
}

static void
Vpd9vpRouteClose (void)
{
  memset (&g_vpd9vpRoute, 0, sizeof (g_vpd9vpRoute));
}
/* 一项：建输入与输出表面、建处理器、画一次、读回比对。FrameOk 为 0 时 FrameWhy 是第一帧
 * 取不到的原因。 */
static void
Vpd9vpOne (VPD9VP_DEV *D, const VPD9VP_CASE *C, int FrameOk, int ExpectH264, const char *FrameWhy)
{
  VPD9              *V = &D->V;
  UINT               W = 0u, H = 0u, OW = 0u, OH = 0u;
  LONG               DL = 0, DT = 0, DR = 0, DB = 0;
  uint32_t           RoutePath = 0u, RouteBefore = 0u, RouteAfter = 0u;
  char               RouteWhy[240];
  int                RouteListed, RouteBad = 0;
  const D3DFORMAT    Fmt = (C->Fmt == VPD9VP_NV12) ? VPD9_FMT_NV12 : ((D3DFORMAT)MAKEFOURCC ('Y', 'U', 'Y', '2'));
  IDirect3DSurface9 *In = NULL;
  IDirect3DSurface9 *Sub = NULL;
  IDirect3DSurface9 *Out = NULL;
  IDirectXVideoProcessor *Proc = NULL;
  DXVA2_VideoDesc    Desc;
  DXVA2_VideoProcessBltParams Params;
  DXVA2_VideoSample  S[2];
  char               Why[400];
  HRESULT            Hr;
  UINT               Count = 1u;

  Why[0] = '\0';
  RouteWhy[0] = '\0';
  Vpd9vpGeom (C, &W, &H, &OW, &OH, &DL, &DT, &DR, &DB);
  RouteListed = VprRouteLookup (C->Name, &RoutePath);
  if (Vpd9vpContent (C->Content, C->Fmt, W, H, g_vpd9vp_buf, FrameOk) == 0) {
    Vpd9vpNoFrame (V, C->Name, ExpectH264, FrameWhy);
    return;
  }
  if (C->Content == 2) {
    /* 播放的主路径：解码目标不经 CPU 直接作输入 */
    if (D->decKept == 0) {
      Vpd9Unbuilt (V, C->Name, S_OK, "the decode target of the first frame was not kept");
      return;
    }
    In = D->dec.surf[D->decSurface];
    In->lpVtbl->AddRef (In);
    Info ("%s: the input is decode target %u of the H.264 decoder (%ux%u NV12), not filled by the CPU", C->Name,
          (unsigned)D->decSurface, (unsigned)D->dec.width, (unsigned)D->dec.height);
  } else if (Vpd9vpInputs (D, C, Fmt, W, H, &In, &Sub) == 0) {
    goto done;
  }
  if (Sub != NULL) {
    Count = 2u;
  }
  Hr = D->vps->lpVtbl->CreateSurface (D->vps, OW, OH, 0u, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, 0u,
                                     (DWORD)DXVA2_VideoProcessorRenderTarget, &Out, NULL);
  if ((Hr != S_OK) || (Out == NULL)) {
    Vpd9Unbuilt (V, C->Name, Hr, "the X8R8G8B8 output surface could not be created");
    goto done;
  }
  memset (&Desc, 0, sizeof (Desc));
  Desc.SampleWidth = W;
  Desc.SampleHeight = H;
  Desc.SampleFormat.SampleFormat = DXVA2_SampleProgressiveFrame;
  Desc.SampleFormat.VideoChromaSubsampling = DXVA2_VideoChromaSubsampling_MPEG2;
  Desc.SampleFormat.NominalRange = DXVA2_NominalRange_16_235;
  Desc.SampleFormat.VideoTransferMatrix = (C->Matrix == VPR_M709) ? DXVA2_VideoTransferMatrix_BT709
                                                                  : DXVA2_VideoTransferMatrix_BT601;
  Desc.Format = Fmt;
  Desc.InputSampleFreq.Numerator = 30u;
  Desc.InputSampleFreq.Denominator = 1u;
  Desc.OutputFrameFreq.Numerator = 30u;
  Desc.OutputFrameFreq.Denominator = 1u;
  Hr = D->vps->lpVtbl->CreateVideoProcessor (D->vps, &DXVA2_VideoProcProgressiveDevice, &Desc, D3DFMT_X8R8G8B8,
                                             Count - 1u, &Proc);
  if ((Hr != S_OK) || (Proc == NULL)) {
    Vpd9Unbuilt (V, C->Name, Hr, "CreateVideoProcessor failed");
    goto done;
  }
  memset (&Params, 0, sizeof (Params));
  Params.TargetFrame = 0;
  Params.TargetRect.left = DL;
  Params.TargetRect.top = DT;
  Params.TargetRect.right = DR;
  Params.TargetRect.bottom = DB;
  Params.BackgroundColor.Cr = 0u;
  Params.BackgroundColor.Cb = 0u;
  Params.BackgroundColor.Y = 0u;
  Params.BackgroundColor.Alpha = 0xFFFFu;
  Params.DestFormat.SampleFormat = DXVA2_SampleProgressiveFrame;
  Params.DestFormat.NominalRange = DXVA2_NominalRange_0_255;
  Hr = Vpd9vpProcAmpDefaults (Proc, &Params.ProcAmpValues, Why, sizeof (Why));
  if (Hr != S_OK) {
    Vpd9Unbuilt (V, C->Name, Hr, Why);
    goto done;
  }
  Info ("%s: ProcAmp defaults passed to VideoProcessBlt: Brightness=%.4f Contrast=%.4f Hue=%.4f Saturation=%.4f",
        C->Name, Vpd9vpFixedValue (Params.ProcAmpValues.Brightness), Vpd9vpFixedValue (Params.ProcAmpValues.Contrast),
        Vpd9vpFixedValue (Params.ProcAmpValues.Hue), Vpd9vpFixedValue (Params.ProcAmpValues.Saturation));
  Params.Alpha = Vpd9vpFixed (1, 0u);
  memset (S, 0, sizeof (S));
  S[0].Start = 0;
  S[0].End = 333333;
  S[0].SampleFormat.SampleFormat = DXVA2_SampleProgressiveFrame;
  S[0].SampleFormat.VideoChromaSubsampling = DXVA2_VideoChromaSubsampling_MPEG2;
  S[0].SampleFormat.NominalRange = DXVA2_NominalRange_16_235;
  S[0].SampleFormat.VideoTransferMatrix = (C->Matrix == VPR_M709) ? DXVA2_VideoTransferMatrix_BT709
                                                                  : DXVA2_VideoTransferMatrix_BT601;
  S[0].SrcSurface = In;
  S[0].SrcRect.left = 0;
  S[0].SrcRect.top = 0;
  S[0].SrcRect.right = (LONG)W;
  S[0].SrcRect.bottom = (LONG)H;
  S[0].DstRect = Params.TargetRect;
  S[0].PlanarAlpha = Vpd9vpFixed (1, 0u);
  if (Count == 2u) {
    S[1].Start = 0;
    S[1].End = 333333;
    S[1].SampleFormat.SampleFormat = DXVA2_SampleSubStream;
    S[1].SampleFormat.NominalRange = DXVA2_NominalRange_0_255;
    S[1].SrcSurface = Sub;
    S[1].SrcRect.left = 0;
    S[1].SrcRect.top = 0;
    S[1].SrcRect.right = (LONG)VPD9VP_SUB_W;
    S[1].SrcRect.bottom = (LONG)VPD9VP_H;
    S[1].DstRect.left = (LONG)VPD9VP_SUB_W;
    S[1].DstRect.top = 0;
    S[1].DstRect.right = (LONG)VPD9VP_W;
    S[1].DstRect.bottom = (LONG)VPD9VP_H;
    /* 平面 alpha：SubP 255 即 1.0，其余按 1/256 一级（128 即 0x8000，0.5） */
    S[1].PlanarAlpha = (C->SubP >= 255) ? Vpd9vpFixed (1, 0u) : Vpd9vpFixed (0, (unsigned)C->SubP << 8);
  }
  if ((RouteListed != 0) && (g_vpd9vpRoute.Enabled != 0)) {
    if (Vpd9vpRga3Read (&RouteBefore, RouteWhy, sizeof (RouteWhy)) == 0) {
      g_vpd9vpRoute.Enabled = 0;
      Info ("route: %s: %s; this case and the ones after are not checked", C->Name, RouteWhy);
    }
  }
  Hr = Proc->lpVtbl->VideoProcessBlt (Proc, Out, &Params, S, Count, NULL);
  if (Hr != S_OK) {
    Vpd9Unbuilt (V, C->Name, Hr, "VideoProcessBlt failed");
    goto done;
  }
  if ((RouteListed != 0) && (g_vpd9vpRoute.Enabled != 0)) {
    if (Vpd9vpRga3Read (&RouteAfter, RouteWhy, sizeof (RouteWhy)) != 0) {
      const uint32_t Want = VprRouteExpect (RoutePath, g_vpd9vpRoute.ExpectVpHw);
      const int      Verdict = VprRouteVerdict (Want, RouteBefore, RouteAfter);

      if (Verdict == VPR_ROUTE_NO_JOB) {
        RouteBad = 1;
        snprintf (RouteWhy, sizeof (RouteWhy), "the expected path is RGA3, but the RGA3 submit count of Escape 0xE08 "
                  "did not rise (before %u, after %u)", (unsigned)RouteBefore, (unsigned)RouteAfter);
      } else if (Verdict == VPR_ROUTE_JOB) {
        RouteBad = 1;
        snprintf (RouteWhy, sizeof (RouteWhy), "the expected path is the GPU, but the RGA3 submit count of Escape "
                  "0xE08 rose (before %u, after %u)", (unsigned)RouteBefore, (unsigned)RouteAfter);
      }
      Info ("route: %s expected %s: 0xE08 RGA3 submit %u -> %u", C->Name,
            (Want == VPR_PATH_RGA3) ? "RGA3" : "GPU", (unsigned)RouteBefore, (unsigned)RouteAfter);
    } else {
      g_vpd9vpRoute.Enabled = 0;
      Info ("route: %s: %s; this case and the ones after are not checked", C->Name, RouteWhy);
    }
  }
  (void)Vpd9vpJudge (V, C, Out, W, H, OW, OH, DL, DT, DR, DB, RouteBad, RouteWhy, Why, sizeof (Why));

done:
  if (Proc != NULL) {
    Proc->lpVtbl->Release (Proc);
  }
  if (Out != NULL) {
    Out->lpVtbl->Release (Out);
  }
  if (Sub != NULL) {
    Sub->lpVtbl->Release (Sub);
  }
  if (In != NULL) {
    In->lpVtbl->Release (In);
  }
}

/* ---- 自适应去隔行（IEP2）：d9vp_deint_adaptive ---------------------------------------------------- */

/*
 * 图样与判据同 -d3d11vp 的 vp_deint_adaptive：NV12 128x64 的静止图样，亮度按 4 行一个周期
 * （第 4k、4k+1 行 64，第 4k+2、4k+3 行 192，色度 128），三样本 T−1、T、T+1 内容相同。自适应
 * 设备按顶场优先连续处理 5 帧（每帧按 TargetFrame 选两场，相当于输出帧号 0、1），取第 5 帧
 * 的两次输出；bob 对照取 bob 设备处理同一帧。
 *
 * 判据只看各输出要补出的行：输出帧号 0（顶场帧）看 4k+1、4k+3 行，输出帧号 1（底场帧）看
 * 4k、4k+2 行；每行取 8 个点（x = 8 + 16j）。自适应与原值之差（RGB 三通道差之和）必须不大于
 * bob 与原值之差的一半。IEP2 在具体图样上的输出没有原文，只判"用了时间方向的信息"。
 * 绘制在离屏表面，屏幕上不画；打印预期的 IEP2 作业数（每帧一次，第二场的输出复用第一次）。
 */

#define VPD9VP_DEINT_W      128u
#define VPD9VP_DEINT_H      64u
#define VPD9VP_DEINT_FRAMES 5u
#define VPD9VP_DEINT_ROWS   32u          /* 每个输出帧要补的行数：16 个周期 × 2 行 */
#define VPD9VP_DEINT_STEP   333667       /* 一帧 30 fps 的时长（100 ns） */

/* 图样写进紧凑排法的 NV12 缓冲（亮度 128 × 64，色度平面紧跟其后）。 */
static void
Vpd9vpDeintPattern (uint8_t *Buf)
{
  UINT Row;

  for (Row = 0u; Row < VPD9VP_DEINT_H; Row++) {
    memset (Buf + (size_t)Row * VPD9VP_DEINT_W, ((Row & 3u) < 2u) ? 64u : 192u, VPD9VP_DEINT_W);
  }
  for (Row = VPD9VP_DEINT_H; Row < VPD9VP_DEINT_H + VPD9VP_DEINT_H / 2u; Row++) {
    memset (Buf + (size_t)Row * VPD9VP_DEINT_W, 128, VPD9VP_DEINT_W);
  }
}

/* 建一张 128x64 的 NV12 输入表面并填上图样。回 1 = 建成；0 = 失败（Why 写哪一步与 hr）。 */
static int
Vpd9vpDeintSurface (VPD9VP_DEV *D, const uint8_t *Buf, IDirect3DSurface9 **Out, char *Why, size_t Cap)
{
  HRESULT Hr;
  int     Uploaded = 0;

  *Out = NULL;
  Hr = D->vps->lpVtbl->CreateSurface (D->vps, VPD9VP_DEINT_W, VPD9VP_DEINT_H, 0u, VPD9_FMT_NV12,
                                      D3DPOOL_DEFAULT, 0u, (DWORD)DXVA2_VideoProcessorRenderTarget, Out,
                                      NULL);
  if ((Hr != S_OK) || (*Out == NULL)) {
    snprintf (Why, Cap, "the %ux%u NV12 deinterlacing input surface could not be created (hr=0x%08lx)",
              (unsigned)VPD9VP_DEINT_W, (unsigned)VPD9VP_DEINT_H, (unsigned long)Hr);
    return 0;
  }
  if (Vpd9vpFill (&D->V, *Out, VPD9_FMT_NV12, VPD9VP_DEINT_W, VPD9VP_DEINT_H, Buf, &Uploaded, Why, Cap) == 0) {
    return 0;
  }
  if (Uploaded != 0) {
    Info ("d9vp_deint_adaptive: the input surface was filled through a system-memory surface and UpdateSurface");
  }
  return 1;
}

/* 一个样本的字段：时刻区间与样本格式（交错的帧、顶场在前），矩形整幅，平面 alpha 1.0。 */
static void
Vpd9vpDeintSample (DXVA2_VideoSample *S, IDirect3DSurface9 *Surface, REFERENCE_TIME Start, REFERENCE_TIME End)
{
  memset (S, 0, sizeof (*S));
  S->Start = Start;
  S->End = End;
  S->SampleFormat.SampleFormat = DXVA2_SampleFieldInterleavedEvenFirst;
  S->SampleFormat.VideoChromaSubsampling = DXVA2_VideoChromaSubsampling_MPEG2;
  S->SampleFormat.NominalRange = DXVA2_NominalRange_16_235;
  S->SampleFormat.VideoTransferMatrix = DXVA2_VideoTransferMatrix_BT601;
  S->SrcSurface = Surface;
  S->SrcRect.left = 0;
  S->SrcRect.top = 0;
  S->SrcRect.right = (LONG)VPD9VP_DEINT_W;
  S->SrcRect.bottom = (LONG)VPD9VP_DEINT_H;
  S->DstRect = S->SrcRect;
  S->PlanarAlpha = Vpd9vpFixed (1, 0u);
}

/* 一次 VideoProcessBlt：目标整幅、黑背景、输出按逐行读（输出本身是逐行帧），然后读回。 */
static int
Vpd9vpDeintBlt (VPD9VP_DEV *D, IDirectXVideoProcessor *Proc, IDirect3DSurface9 *Out, DXVA2_VideoSample *S,
                UINT Count, REFERENCE_TIME Target, uint32_t *Pix, char *Why, size_t Cap)
{
  DXVA2_VideoProcessBltParams P;
  HRESULT                      Hr;

  memset (&P, 0, sizeof (P));
  P.TargetFrame = Target;
  P.TargetRect.left = 0;
  P.TargetRect.top = 0;
  P.TargetRect.right = (LONG)VPD9VP_DEINT_W;
  P.TargetRect.bottom = (LONG)VPD9VP_DEINT_H;
  P.BackgroundColor.Y = 0u;
  P.BackgroundColor.Cb = 0u;
  P.BackgroundColor.Cr = 0u;
  P.BackgroundColor.Alpha = 0xFFFFu;
  P.DestFormat.SampleFormat = DXVA2_SampleProgressiveFrame;
  P.DestFormat.NominalRange = DXVA2_NominalRange_0_255;
  P.Alpha = Vpd9vpFixed (1, 0u);
  Hr = Vpd9vpProcAmpDefaults (Proc, &P.ProcAmpValues, Why, Cap);
  if (Hr != S_OK) {
    return 0;
  }
  Hr = Proc->lpVtbl->VideoProcessBlt (Proc, Out, &P, S, Count, NULL);
  if (Hr != S_OK) {
    snprintf (Why, Cap, "VideoProcessBlt failed (hr=0x%08lx)", (unsigned long)Hr);
    return 0;
  }
  return Vpd9vpReadBack (&D->V, Out, VPD9VP_DEINT_W, VPD9VP_DEINT_H, Pix, Why, Cap);
}

/* 两个读数与原图的三通道差之和。 */
static uint32_t
Vpd9vpDeintDiff (const uint8_t P[3], uint8_t R, uint8_t G, uint8_t B)
{
  const uint32_t Dr = (P[0] > R) ? (uint32_t)(P[0] - R) : (uint32_t)(R - P[0]);
  const uint32_t Dg = (P[1] > G) ? (uint32_t)(P[1] - G) : (uint32_t)(G - P[1]);
  const uint32_t Db = (P[2] > B) ? (uint32_t)(P[2] - B) : (uint32_t)(B - P[2]);

  return Dr + Dg + Db;
}

/* 取一个输出要补出的行的 8 个点（RGB）。 */
static void
Vpd9vpDeintTake (const uint32_t *Pix, uint32_t Pass, uint8_t Got[VPD9VP_DEINT_ROWS][8][3])
{
  UINT k;
  UINT j;
  UINT x;
  UINT n = 0u;

  for (k = 0u; k < VPD9VP_DEINT_H / 4u; k++) {
    for (j = 0u; (j < 2u) && (n < VPD9VP_DEINT_ROWS); j++) {
      const UINT Row = k * 4u + ((Pass == 0u) ? (1u + 2u * j) : (2u * j));

      for (x = 0u; x < 8u; x++) {
        const uint32_t P = Pix[(size_t)Row * VPD9VP_DEINT_W + 8u + 16u * x];

        Got[n][x][0] = (uint8_t)((P >> 16) & 0xFFu);
        Got[n][x][1] = (uint8_t)((P >> 8) & 0xFFu);
        Got[n][x][2] = (uint8_t)(P & 0xFFu);
      }
      n++;
    }
  }
}

/* 判一个输出：每行的原值按图样算（4k、4k+1 行 64，4k+2、4k+3 行 192，色度 128，BT.601 限
   范围），自适应与原值之差必须不超过 bob 的一半。bob 离原值不到 24 的点不计（别家显卡的 bob
   读数与算式不同）。回 1 = 判过；0 = 不符（Why 写第一处）。 */
static int
Vpd9vpDeintCompare (uint32_t Pass, const uint8_t GotA[VPD9VP_DEINT_ROWS][8][3],
                    const uint8_t GotB[VPD9VP_DEINT_ROWS][8][3], int *OutJudged, int *OutBad, char *Why,
                    size_t Cap)
{
  UINT k;
  UINT j;
  UINT x;
  UINT n = 0u;

  *OutJudged = 0;
  *OutBad = 0;
  for (k = 0u; k < VPD9VP_DEINT_H / 4u; k++) {
    for (j = 0u; (j < 2u) && (n < VPD9VP_DEINT_ROWS); j++, n++) {
      const UINT Row = k * 4u + ((Pass == 0u) ? (1u + 2u * j) : (2u * j));
      uint8_t    R = 0u;
      uint8_t    G = 0u;
      uint8_t    B = 0u;

      VprYuvToRgb (((Row & 3u) < 2u) ? 64u : 192u, 128u, 128u, VPR_M601, VPR_LIMITED, &R, &G, &B);
      for (x = 0u; x < 8u; x++) {
        const uint32_t Da = Vpd9vpDeintDiff (GotA[n][x], R, G, B);
        const uint32_t Db = Vpd9vpDeintDiff (GotB[n][x], R, G, B);

        if (Db < 24u) {
          continue;
        }
        (*OutJudged)++;
        if ((Da * 2u) > Db) {
          (*OutBad)++;
          if (*OutBad == 1) {
            snprintf (Why, Cap, "output %u row %u x %u: adaptive reads (%u,%u,%u), bob reads (%u,%u,%u), the "
                      "pattern gives (%u,%u,%u) (adaptive is not closer than half of bob)", (unsigned)Pass,
                      (unsigned)Row, (unsigned)(8u + 16u * x), GotA[n][x][0], GotA[n][x][1], GotA[n][x][2],
                      GotB[n][x][0], GotB[n][x][1], GotB[n][x][2], R, G, B);
          }
        }
      }
    }
  }
  return ((*OutJudged != 0) && (*OutBad == 0)) ? 1 : 0;
}

/* 一项：查设备 GUID 列表找自适应设备，建三个参考帧的输入、自适应与 bob 两个处理器，连续画
   5 帧（每帧两次输出）取最后一帧，与 bob 的同一帧判。列表里没有第三个设备时 SKIP。 */
static void
Vpd9vpDeintAdaptive (VPD9VP_DEV *D)
{
  const char             *Name = "d9vp_deint_adaptive";
  VPD9                   *V = &D->V;
  DXVA2_VideoDesc         Desc;
  GUID                   *Guids = NULL;   /* 运行时分配，CoTaskMemFree 释放 */
  UINT                    GuidCount = 0u;
  UINT                    I;
  int                     Adaptive = -1;
  int                     BobDevice = -1;
  int                     Frame;
  int                     Pass;
  int                     Judged;
  int                     Bad;
  uint8_t                 GotA[2][VPD9VP_DEINT_ROWS][8][3];
  uint8_t                 GotB[2][VPD9VP_DEINT_ROWS][8][3];
  char                    Why[480];
  HRESULT                 Hr;
  IDirectXVideoProcessor *Proc = NULL;
  IDirectXVideoProcessor *BobProc = NULL;
  IDirect3DSurface9      *In[3];
  IDirect3DSurface9      *Out = NULL;
  DXVA2_VideoSample       S[3];
  DXVA2_VideoSample       SB[1];
  DXVA2_VideoProcessorCaps Caps;
  uint32_t               *Pix = NULL;

  Why[0] = '\0';
  memset (In, 0, sizeof (In));
  memset (GotA, 0, sizeof (GotA));
  memset (GotB, 0, sizeof (GotB));

  memset (&Desc, 0, sizeof (Desc));
  Desc.SampleWidth = VPD9VP_DEINT_W;
  Desc.SampleHeight = VPD9VP_DEINT_H;
  Desc.SampleFormat.SampleFormat = DXVA2_SampleFieldInterleavedEvenFirst;
  Desc.SampleFormat.VideoChromaSubsampling = DXVA2_VideoChromaSubsampling_MPEG2;
  Desc.SampleFormat.NominalRange = DXVA2_NominalRange_16_235;
  Desc.SampleFormat.VideoTransferMatrix = DXVA2_VideoTransferMatrix_BT601;
  Desc.Format = VPD9_FMT_NV12;
  Desc.InputSampleFreq.Numerator = 30u;
  Desc.InputSampleFreq.Denominator = 1u;
  Desc.OutputFrameFreq.Numerator = 30u;
  Desc.OutputFrameFreq.Denominator = 1u;

  /* 隔行的视频描述在 IEP2 可用时列自适应与 bob 两个设备；GUID 不是固定的逐行与 bob 的那
     一个就是自适应设备。运行时先问项数再取列表。 */
  Hr = D->vps->lpVtbl->GetVideoProcessorDeviceGuids (D->vps, &Desc, &GuidCount, NULL);
  if ((Hr != S_OK) || (GuidCount == 0u)) {
    Skip (Name, "GetVideoProcessorDeviceGuids reports no device for interlaced 128x64 NV12");
    return;
  }
  Hr = D->vps->lpVtbl->GetVideoProcessorDeviceGuids (D->vps, &Desc, &GuidCount, &Guids);
  if ((Hr != S_OK) || (Guids == NULL)) {
    Vpd9Unbuilt (V, Name, Hr, "GetVideoProcessorDeviceGuids failed");
    goto Done;
  }
  for (I = 0u; I < GuidCount; I++) {
    if (memcmp (&Guids[I], &DXVA2_VideoProcBobDevice, sizeof (GUID)) == 0) {
      BobDevice = (int)I;
    } else if ((memcmp (&Guids[I], &DXVA2_VideoProcProgressiveDevice, sizeof (GUID)) != 0) &&
               (memcmp (&Guids[I], &DXVA2_VideoProcBobDevice, sizeof (GUID)) != 0)) {
      Adaptive = (int)I;
    }
  }
  Info ("%s: GetVideoProcessorDeviceGuids for interlaced %ux%u NV12 gives %u device(s), adaptive=%d bob=%d",
        Name, (unsigned)VPD9VP_DEINT_W, (unsigned)VPD9VP_DEINT_H, (unsigned)GuidCount, Adaptive, BobDevice);
  if ((Adaptive < 0) || (BobDevice < 0)) {
    Skip (Name, "adaptive deinterlacing not reported (no driver-specific device beside the progressive and "
                "bob ones)");
    goto Done;
  }
  Hr = D->vps->lpVtbl->CreateVideoProcessor (D->vps, &Guids[Adaptive], &Desc, D3DFMT_X8R8G8B8, 0u, &Proc);
  if ((Hr != S_OK) || (Proc == NULL)) {
    Vpd9Unbuilt (V, Name, Hr, "CreateVideoProcessor on the adaptive device failed");
    goto Done;
  }
  memset (&Caps, 0, sizeof (Caps));
  Hr = Proc->lpVtbl->GetVideoProcessorCaps (Proc, &Caps);
  if (Hr != S_OK) {
    Vpd9Unbuilt (V, Name, Hr, "GetVideoProcessorCaps on the adaptive device failed");
    goto Done;
  }
  Info ("%s: adaptive device caps NumForwardRefSamples=%u NumBackwardRefSamples=%u DeinterlaceTechnology=0x%x",
        Name, (unsigned)Caps.NumForwardRefSamples, (unsigned)Caps.NumBackwardRefSamples,
        (unsigned)Caps.DeinterlaceTechnology);
  if ((Caps.NumForwardRefSamples < 1u) || (Caps.NumBackwardRefSamples < 1u) ||
      ((Caps.DeinterlaceTechnology & 0x00C0u) != 0x00C0u)) {
    Skip (Name, "the driver-specific device does not report adaptive deinterlacing with one previous and one "
                "future frame: adaptive deinterlacing not reported");
    goto Done;
  }
  Hr = D->vps->lpVtbl->CreateVideoProcessor (D->vps, &Guids[BobDevice], &Desc, D3DFMT_X8R8G8B8, 0u, &BobProc);
  if ((Hr != S_OK) || (BobProc == NULL)) {
    Vpd9Unbuilt (V, Name, Hr, "CreateVideoProcessor on the bob device failed");
    goto Done;
  }
  Vpd9vpDeintPattern (g_vpd9vp_buf);
  for (I = 0u; I < 3u; I++) {
    if (Vpd9vpDeintSurface (D, g_vpd9vp_buf, &In[I], Why, sizeof (Why)) == 0) {
      Vpd9Unbuilt (V, Name, S_OK, Why);
      goto Done;
    }
    Vpd9vpDeintSample (&S[I], In[I], (REFERENCE_TIME)(((int64_t)I - 1) * VPD9VP_DEINT_STEP),
                       (REFERENCE_TIME)((int64_t)I * VPD9VP_DEINT_STEP));
  }
  Vpd9vpDeintSample (&SB[0], In[1], (REFERENCE_TIME)0, (REFERENCE_TIME)VPD9VP_DEINT_STEP);
  Hr = D->vps->lpVtbl->CreateSurface (D->vps, VPD9VP_DEINT_W, VPD9VP_DEINT_H, 0u, D3DFMT_X8R8G8B8,
                                      D3DPOOL_DEFAULT, 0u, (DWORD)DXVA2_VideoProcessorRenderTarget, &Out, NULL);
  if ((Hr != S_OK) || (Out == NULL)) {
    Vpd9Unbuilt (V, Name, Hr, "the X8R8G8B8 output surface could not be created");
    goto Done;
  }
  Pix = (uint32_t *)calloc ((size_t)VPD9VP_DEINT_W * (size_t)VPD9VP_DEINT_H, sizeof (uint32_t));
  if (Pix == NULL) {
    Vpd9Unbuilt (V, Name, E_OUTOFMEMORY, "the read-back buffer could not be allocated");
    goto Done;
  }

  Info ("%s: expected IEP2 jobs: %u (one per frame; the second field output of a frame reuses the first)", Name,
        (unsigned)VPD9VP_DEINT_FRAMES);
  for (Frame = 0; Frame < (int)VPD9VP_DEINT_FRAMES; Frame++) {
    for (Pass = 0; Pass < 2; Pass++) {
      /* 两次输出用不同的 TargetFrame 选场（前半场与后半场），两次都落在当前样本的区间里，
         所以三帧的选取不变。 */
      const REFERENCE_TIME Target = (REFERENCE_TIME)((Pass == 0) ? 100000 : 250000);

      if (Vpd9vpDeintBlt (D, Proc, Out, S, 3u, Target, Pix, Why, sizeof (Why)) == 0) {
        Vpd9Unbuilt (V, Name, S_OK, Why);
        goto Done;
      }
      if (Frame == (int)VPD9VP_DEINT_FRAMES - 1) {
        Vpd9vpDeintTake (Pix, (uint32_t)Pass, GotA[Pass]);
      }
    }
  }
  /* bob 对照：同一张当前帧、单样本、同样两次输出。 */
  for (Pass = 0; Pass < 2; Pass++) {
    const REFERENCE_TIME Target = (REFERENCE_TIME)((Pass == 0) ? 100000 : 250000);

    if (Vpd9vpDeintBlt (D, BobProc, Out, SB, 1u, Target, Pix, Why, sizeof (Why)) == 0) {
      Vpd9Unbuilt (V, Name, S_OK, Why);
      goto Done;
    }
    Vpd9vpDeintTake (Pix, (uint32_t)Pass, GotB[Pass]);
  }

  Judged = 0;
  Bad = 0;
  Why[0] = '\0';
  for (Pass = 0; Pass < 2; Pass++) {
    int n = 0;
    int B = 0;

    if (Vpd9vpDeintCompare ((uint32_t)Pass, GotA[Pass], GotB[Pass], &n, &B, Why, sizeof (Why)) == 0) {
      if (B == 0) {
        snprintf (Why, sizeof (Why), "no sample point was judged (bob never reads more than 24 away from the "
                  "pattern)");
      }
    }
    Judged += n;
    Bad += B;
  }
  Info ("%s: %d judged point(s), %d outside half of bob; adaptive output 0 row 1 x 8: (%u,%u,%u), bob the same "
        "point: (%u,%u,%u)", Name, Judged, Bad, GotA[0][0][0][0], GotA[0][0][0][1], GotA[0][0][0][2],
        GotB[0][0][0][0], GotB[0][0][0][1], GotB[0][0][0][2]);
  if ((Judged != 0) && (Bad == 0)) {
    Test (Name, 1, "");
  } else {
    if (Why[0] == '\0') {
      snprintf (Why, sizeof (Why), "adaptive deinterlacing did not come closer to the pattern than half of bob "
                "on the rows each output has to create (readings above)");
    }
    Test (Name, 0, Why);
  }

Done:
  free (Pix);
  if (Out != NULL) {
    Out->lpVtbl->Release (Out);
  }
  for (I = 0u; I < 3u; I++) {
    if (In[I] != NULL) {
      In[I]->lpVtbl->Release (In[I]);
    }
  }
  if (BobProc != NULL) {
    BobProc->lpVtbl->Release (BobProc);
  }
  if (Proc != NULL) {
    Proc->lpVtbl->Release (Proc);
  }
  CoTaskMemFree (Guids);
}

/* -d3d9vp 的入口：选适配器、建设备、取视频处理服务、解出第一帧、逐项画一次。 */
void
VpRunD3d9Vp (APP *A, int AdapterIndex, int ExpectH264)
{
  static const VPD9VP_CASE k_cases[] = {
    { "d9_vp_nv12_601", VPD9VP_NV12, VPR_M601, 1, 0, 0, 0, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_vp_nv12_709", VPD9VP_NV12, VPR_M709, 2, 1, 0, 0, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_vp_yuy2_601", VPD9VP_YUY2, VPR_M601, 2, 1, 0, 0, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_vp_yuy2_709", VPD9VP_YUY2, VPR_M709, 1, 1, 0, 0, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_vp_alpha",    VPD9VP_NV12, VPR_M601, 1, 1, 128, 0, 255, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_vp_decoded",  VPD9VP_NV12, VPR_M601, 1, 2, 0, 0, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_vp_alpha_planar", VPD9VP_NV12, VPR_M601, 1, 1, 255, 0, 128, 1, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_vp_alpha_product", VPD9VP_NV12, VPR_M601, 1, 1, 128, 0, 128, 1, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    /* 256x256 缩到 128x128（期望 RGA3）；目标矩形 (0,32)-(256,224)、上下留边（期望 GPU） */
    { "d9_vp_rga_nv12_x8r8g8b8", VPD9VP_NV12, VPR_M601, 1, 1, 0, 0, 0, 0, 0,
      256u, 256u, 128u, 128u, 0, 0, 0, 0 },
    { "d9_vp_rga_letterbox_gpu", VPD9VP_NV12, VPR_M601, 1, 1, 0, 0, 0, 0, 0,
      256u, 256u, 256u, 256u, 0, 32, 256, 224 },
  };
  VPD9VP_DEV D;
  const char *Why = NULL;
  char        FrameWhy[400];
  HRESULT     Hr;
  int         FrameOk = 0;
  uint32_t    I;

  memset (&D, 0, sizeof (D));
  if (Vpd9Open (&D.V, A, AdapterIndex, &Why) == 0) {
    for (I = 0u; I < (uint32_t)(sizeof (k_cases) / sizeof (k_cases[0])); I++) {
      Skip (k_cases[I].Name, Why);
    }
    Skip ("d9vp_deint_adaptive", Why);
    Vpd9Close (&D.V);
    return;
  }
  Hr = DXVA2CreateVideoService ((IDirect3DDevice9 *)D.V.dev, &IID_IDirectXVideoProcessorService, (void **)&D.vps);
  if ((Hr != S_OK) || (D.vps == NULL)) {
    Vpd9Unbuilt (&D.V, k_cases[0].Name, Hr, "DXVA2CreateVideoService(IDirectXVideoProcessorService) failed");
    for (I = 1u; I < (uint32_t)(sizeof (k_cases) / sizeof (k_cases[0])); I++) {
      Skip (k_cases[I].Name, "the video processor service is not available (see the first item)");
    }
    Skip ("d9vp_deint_adaptive", "the video processor service is not available (see the first item)");
    Vpd9Close (&D.V);
    return;
  }
  FrameWhy[0] = '\0';
  /* 读 0xE08 的 KMT 设备与路径核对：别家显卡上 Vpd9KmtOpen 不开、Vpd9vpRouteOpen 只写一行 INFO */
  Vpd9KmtOpen (&D.V);
  Vpd9vpRouteOpen (&D.V, A->ExpectVpHw);
  if (ExpectH264 == 0) {
    Info ("d9_vp: -expect-h264 off: the first frame of the H.264 segment is not decoded, the item that uses it "
          "prints SKIP");
  } else {
    FrameOk = Vpd9vpDecodeFirst (&D.V, g_vpd9vp_frame, VPD9VP_W, VPD9VP_H, &D.dec, &D.decSurface, FrameWhy,
                                 sizeof (FrameWhy));
    if (FrameOk != 0) {
      D.decKept = 1;
      Info ("d9_vp_frame: the first frame of the H.264 baseline segment was decoded and read back (%ux%u NV12)",
            (unsigned)VPD9VP_W, (unsigned)VPD9VP_H);
    } else {
      Info ("d9_vp_frame: %s; the items that use the decoded frame are judged as unbuilt", FrameWhy);
    }
  }
  for (I = 0u; I < (uint32_t)(sizeof (k_cases) / sizeof (k_cases[0])); I++) {
    Vpd9vpOne (&D, &k_cases[I], FrameOk, ExpectH264, FrameWhy);
  }
  Vpd9vpDeintAdaptive (&D);
  if (D.decKept != 0) {
    Vpd9DecFree (&D.dec);
  }
  Vpd9vpRouteClose ();
  Vpd9KmtClose (&D.V);
  D.vps->lpVtbl->Release (D.vps);
  Vpd9Close (&D.V);
}

/* ---- -dxvahd：DXVA-HD --------------------------------------------------------------- */

/* 一项：建 DXVA-HD 设备、处理器与表面，设 blt 与流状态，画一次，读回比对。FrameOk 与
 * FrameWhy 同 Vpd9vpOne。 */
static void
Vpd9hdOne (VPD9VP_DEV *D, const VPD9VP_CASE *C, int FrameOk, int ExpectH264, const char *FrameWhy)
{
  VPD9              *V = &D->V;
  UINT               W = 0u, H = 0u, OW = 0u, OH = 0u;
  LONG               DL = 0, DT = 0, DR = 0, DB = 0;
  uint32_t           RoutePath = 0u, RouteBefore = 0u, RouteAfter = 0u;
  char               RouteWhy[240];
  int                RouteListed, RouteBad = 0;
  const D3DFORMAT    Fmt = (C->Fmt == VPD9VP_NV12) ? VPD9_FMT_NV12 : ((D3DFORMAT)MAKEFOURCC ('Y', 'U', 'Y', '2'));
  IDXVAHD_Device    *Hd = NULL;
  IDXVAHD_VideoProcessor *Proc = NULL;
  IDirect3DSurface9 *In = NULL;
  IDirect3DSurface9 *Sub = NULL;
  IDirect3DSurface9 *Out = NULL;
  DXVAHD_CONTENT_DESC Content;
  DXVAHD_VPDEVCAPS  DevCaps;
  DXVAHD_VPCAPS    *VpCaps = NULL;
  DXVAHD_STREAM_DATA Sd[2];
  char               Why[400];
  HRESULT            Hr;
  UINT               Count = 1u;
  UINT               I;

  Why[0] = '\0';
  RouteWhy[0] = '\0';
  Vpd9vpGeom (C, &W, &H, &OW, &OH, &DL, &DT, &DR, &DB);
  RouteListed = VprRouteLookup (C->Name, &RoutePath);
  if (Vpd9vpContent (C->Content, C->Fmt, W, H, g_vpd9vp_buf, FrameOk) == 0) {
    Vpd9vpNoFrame (V, C->Name, ExpectH264, FrameWhy);
    return;
  }
  memset (&Content, 0, sizeof (Content));
  Content.InputFrameFormat = DXVAHD_FRAME_FORMAT_PROGRESSIVE;
  Content.InputFrameRate.Numerator = 30u;
  Content.InputFrameRate.Denominator = 1u;
  Content.InputWidth = W;
  Content.InputHeight = H;
  Content.OutputFrameRate.Numerator = 30u;
  Content.OutputFrameRate.Denominator = 1u;
  Content.OutputWidth = OW;
  Content.OutputHeight = OH;
  Hr = DXVAHD_CreateDevice (D->V.dev, &Content, DXVAHD_DEVICE_USAGE_PLAYBACK_NORMAL, NULL, &Hd);
  if ((Hr != S_OK) || (Hd == NULL)) {
    Vpd9Unbuilt (V, C->Name, Hr, "DXVAHD_CreateDevice failed (the adapter does not report D3DCAPS3_DXVAHD)");
    return;
  }
  memset (&DevCaps, 0, sizeof (DevCaps));
  Hr = Hd->lpVtbl->GetVideoProcessorDeviceCaps (Hd, &DevCaps);
  if ((Hr != S_OK) || (DevCaps.VideoProcessorCount == 0u)) {
    Vpd9Unbuilt (V, C->Name, Hr, "GetVideoProcessorDeviceCaps failed or reports no video processor");
    goto done;
  }
  VpCaps = (DXVAHD_VPCAPS *)calloc (DevCaps.VideoProcessorCount, sizeof (DXVAHD_VPCAPS));
  if (VpCaps == NULL) {
    Vpd9Unbuilt (V, C->Name, E_OUTOFMEMORY, "the video processor caps buffer could not be allocated");
    goto done;
  }
  Hr = Hd->lpVtbl->GetVideoProcessorCaps (Hd, DevCaps.VideoProcessorCount, VpCaps);
  if (Hr != S_OK) {
    Vpd9Unbuilt (V, C->Name, Hr, "GetVideoProcessorCaps failed");
    goto done;
  }
  Info ("%s: DXVA-HD device caps DeviceCaps=0x%x FeatureCaps=0x%x FilterCaps=0x%x MaxInputStreams=%u "
        "MaxStreamStates=%u VideoProcessorCount=%u; processor[0] ProcessorCaps=0x%x PastFrames=%u FutureFrames=%u",
        C->Name, (unsigned)DevCaps.DeviceCaps, (unsigned)DevCaps.FeatureCaps, (unsigned)DevCaps.FilterCaps,
        (unsigned)DevCaps.MaxInputStreams, (unsigned)DevCaps.MaxStreamStates, (unsigned)DevCaps.VideoProcessorCount,
        (unsigned)VpCaps[0].ProcessorCaps, (unsigned)VpCaps[0].PastFrames, (unsigned)VpCaps[0].FutureFrames);
  Hr = Hd->lpVtbl->CreateVideoSurface (Hd, W, H, Fmt, D3DPOOL_DEFAULT, 0u,
                                       DXVAHD_SURFACE_TYPE_VIDEO_INPUT, 1u, &In, NULL);
  if ((Hr != S_OK) || (In == NULL)) {
    Vpd9Unbuilt (V, C->Name, Hr, "CreateVideoSurface for the input failed");
    goto done;
  }
  {
    int Uploaded = 0;

    if (Vpd9vpFill (V, In, Fmt, W, H, g_vpd9vp_buf, &Uploaded, Why, sizeof (Why)) == 0) {
      Vpd9Unbuilt (V, C->Name, S_OK, Why);
      goto done;
    }
    if (Uploaded != 0) {
      Info ("%s: the input surface was filled through a system-memory surface and UpdateSurface", C->Name);
    }
  }
  if (C->SubA != 0) {
    Hr = Hd->lpVtbl->CreateVideoSurface (Hd, VPD9VP_SUB_W, VPD9VP_H, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, 0u,
                                         DXVAHD_SURFACE_TYPE_VIDEO_INPUT, 1u, &Sub, NULL);
    if ((Hr != S_OK) || (Sub == NULL)) {
      Vpd9Unbuilt (V, C->Name, Hr, "CreateVideoSurface for the A8R8G8B8 sub-stream failed");
      goto done;
    }
    if (Vpd9vpFillSub (V, Sub, C->SubA, Why, sizeof (Why)) == 0) {
      Vpd9Unbuilt (V, C->Name, S_OK, Why);
      goto done;
    }
    Count = 2u;
  }
  if (C->OutRt != 0) {
    Hr = V->dev->lpVtbl->CreateRenderTarget (V->dev, OW, OH, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0u, FALSE, &Out,
                                             NULL);
    if ((Hr != S_OK) || (Out == NULL)) {
      Vpd9Unbuilt (V, C->Name, Hr, "CreateRenderTarget(X8R8G8B8) for the output failed");
      goto done;
    }
  } else {
    Hr = Hd->lpVtbl->CreateVideoSurface (Hd, OW, OH, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, 0u,
                                         DXVAHD_SURFACE_TYPE_VIDEO_OUTPUT, 1u, &Out, NULL);
    if ((Hr != S_OK) || (Out == NULL)) {
      Vpd9Unbuilt (V, C->Name, Hr, "CreateVideoSurface for the output failed");
      goto done;
    }
  }
  Hr = Hd->lpVtbl->CreateVideoProcessor (Hd, &VpCaps[0].VPGuid, &Proc);
  if ((Hr != S_OK) || (Proc == NULL)) {
    Vpd9Unbuilt (V, C->Name, Hr, "CreateVideoProcessor failed");
    goto done;
  }
  {
    DXVAHD_BLT_STATE_TARGET_RECT_DATA Target;
    DXVAHD_BLT_STATE_BACKGROUND_COLOR_DATA Background;
    DXVAHD_BLT_STATE_OUTPUT_COLOR_SPACE_DATA OutputSpace;

    memset (&Target, 0, sizeof (Target));
    Target.Enable = TRUE;
    Target.TargetRect.left = DL;
    Target.TargetRect.top = DT;
    Target.TargetRect.right = DR;
    Target.TargetRect.bottom = DB;
    memset (&Background, 0, sizeof (Background));
    Background.YCbCr = FALSE;
    Background.BackgroundColor.RGB.R = 0.0f;
    Background.BackgroundColor.RGB.G = 0.0f;
    Background.BackgroundColor.RGB.B = 0.0f;
    Background.BackgroundColor.RGB.A = 1.0f;
    memset (&OutputSpace, 0, sizeof (OutputSpace));
    OutputSpace.Value = 0u;   /* RGB、全范围 */
    Hr = Proc->lpVtbl->SetVideoProcessBltState (Proc, DXVAHD_BLT_STATE_TARGET_RECT, sizeof (Target), &Target);
    if (Hr == S_OK) {
      Hr = Proc->lpVtbl->SetVideoProcessBltState (Proc, DXVAHD_BLT_STATE_BACKGROUND_COLOR, sizeof (Background),
                                                  &Background);
    }
    if (Hr == S_OK) {
      Hr = Proc->lpVtbl->SetVideoProcessBltState (Proc, DXVAHD_BLT_STATE_OUTPUT_COLOR_SPACE, sizeof (OutputSpace),
                                                  &OutputSpace);
    }
    if (Hr != S_OK) {
      Vpd9Unbuilt (V, C->Name, Hr, "SetVideoProcessBltState failed");
      goto done;
    }
  }
  for (I = 0u; I < Count; I++) {
    DXVAHD_STREAM_STATE_D3DFORMAT_DATA StreamFormat;
    DXVAHD_STREAM_STATE_FRAME_FORMAT_DATA FrameFormat;
    DXVAHD_STREAM_STATE_INPUT_COLOR_SPACE_DATA InputSpace;
    DXVAHD_STREAM_STATE_SOURCE_RECT_DATA Source;
    DXVAHD_STREAM_STATE_DESTINATION_RECT_DATA Dest;
    DXVAHD_STREAM_STATE_ALPHA_DATA Alpha;

    memset (&StreamFormat, 0, sizeof (StreamFormat));
    StreamFormat.Format = (I == 0u) ? Fmt : D3DFMT_A8R8G8B8;
    memset (&FrameFormat, 0, sizeof (FrameFormat));
    FrameFormat.FrameFormat = DXVAHD_FRAME_FORMAT_PROGRESSIVE;
    memset (&InputSpace, 0, sizeof (InputSpace));
    memset (&Source, 0, sizeof (Source));
    Source.Enable = TRUE;
    memset (&Dest, 0, sizeof (Dest));
    Dest.Enable = TRUE;
    memset (&Alpha, 0, sizeof (Alpha));
    if (I == 0u) {
      InputSpace.Type = 0u;   /* YCbCr */
      InputSpace.YCbCr_Matrix = (C->Matrix == VPR_M709) ? 1u : 0u;
      Source.SourceRect.left = 0;
      Source.SourceRect.top = 0;
      Source.SourceRect.right = (LONG)W;
      Source.SourceRect.bottom = (LONG)H;
      Dest.DestinationRect = Source.SourceRect;
      Dest.DestinationRect.left = DL;
      Dest.DestinationRect.top = DT;
      Dest.DestinationRect.right = DR;
      Dest.DestinationRect.bottom = DB;
      Alpha.Enable = FALSE;
      Alpha.Alpha = 1.0f;
    } else {
      InputSpace.Type = 1u;   /* RGB */
      InputSpace.RGB_Range = 0u;
      Source.SourceRect.left = 0;
      Source.SourceRect.top = 0;
      Source.SourceRect.right = (LONG)VPD9VP_SUB_W;
      Source.SourceRect.bottom = (LONG)VPD9VP_H;
      Dest.DestinationRect.left = (LONG)VPD9VP_SUB_W;
      Dest.DestinationRect.top = 0;
      Dest.DestinationRect.right = (LONG)VPD9VP_W;
      Dest.DestinationRect.bottom = (LONG)VPD9VP_H;
      /* 表面 alpha 只在启用流 alpha 时参与混合（原文：Enable 即是否做 alpha 混合）；NoBlend 一例不启用 */
      Alpha.Enable = (C->NoBlend != 0) ? FALSE : TRUE;
      Alpha.Alpha = Vpd9vpPlanarFloat (C->SubP);
    }
    Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, I, DXVAHD_STREAM_STATE_D3DFORMAT, sizeof (StreamFormat),
                                                   &StreamFormat);
    if (Hr == S_OK) {
      Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, I, DXVAHD_STREAM_STATE_FRAME_FORMAT, sizeof (FrameFormat),
                                                     &FrameFormat);
    }
    if (Hr == S_OK) {
      Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, I, DXVAHD_STREAM_STATE_INPUT_COLOR_SPACE,
                                                     sizeof (InputSpace), &InputSpace);
    }
    if (Hr == S_OK) {
      Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, I, DXVAHD_STREAM_STATE_SOURCE_RECT, sizeof (Source),
                                                     &Source);
    }
    if (Hr == S_OK) {
      Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, I, DXVAHD_STREAM_STATE_DESTINATION_RECT, sizeof (Dest),
                                                     &Dest);
    }
    if (Hr == S_OK) {
      Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, I, DXVAHD_STREAM_STATE_ALPHA, sizeof (Alpha), &Alpha);
    }
    if (Hr != S_OK) {
      Vpd9Unbuilt (V, C->Name, Hr, "SetVideoProcessStreamState failed");
      goto done;
    }
  }
  memset (Sd, 0, sizeof (Sd));
  Sd[0].Enable = TRUE;
  Sd[0].OutputIndex = 0u;
  Sd[0].InputFrameOrField = 0u;
  Sd[0].pInputSurface = In;
  if (Count == 2u) {
    Sd[1].Enable = TRUE;
    Sd[1].OutputIndex = 0u;
    Sd[1].InputFrameOrField = 0u;
    Sd[1].pInputSurface = Sub;
  }
  if ((RouteListed != 0) && (g_vpd9vpRoute.Enabled != 0)) {
    if (Vpd9vpRga3Read (&RouteBefore, RouteWhy, sizeof (RouteWhy)) == 0) {
      g_vpd9vpRoute.Enabled = 0;
      Info ("route: %s: %s; this case and the ones after are not checked", C->Name, RouteWhy);
    }
  }
  Hr = Proc->lpVtbl->VideoProcessBltHD (Proc, Out, 0u, Count, Sd);
  if (Hr != S_OK) {
    Vpd9Unbuilt (V, C->Name, Hr, "VideoProcessBltHD failed");
    goto done;
  }
  if ((RouteListed != 0) && (g_vpd9vpRoute.Enabled != 0)) {
    if (Vpd9vpRga3Read (&RouteAfter, RouteWhy, sizeof (RouteWhy)) != 0) {
      const uint32_t Want = VprRouteExpect (RoutePath, g_vpd9vpRoute.ExpectVpHw);
      const int      Verdict = VprRouteVerdict (Want, RouteBefore, RouteAfter);

      if (Verdict == VPR_ROUTE_NO_JOB) {
        RouteBad = 1;
        snprintf (RouteWhy, sizeof (RouteWhy), "the expected path is RGA3, but the RGA3 submit count of Escape 0xE08 "
                  "did not rise (before %u, after %u)", (unsigned)RouteBefore, (unsigned)RouteAfter);
      } else if (Verdict == VPR_ROUTE_JOB) {
        RouteBad = 1;
        snprintf (RouteWhy, sizeof (RouteWhy), "the expected path is the GPU, but the RGA3 submit count of Escape "
                  "0xE08 rose (before %u, after %u)", (unsigned)RouteBefore, (unsigned)RouteAfter);
      }
      Info ("route: %s expected %s: 0xE08 RGA3 submit %u -> %u", C->Name,
            (Want == VPR_PATH_RGA3) ? "RGA3" : "GPU", (unsigned)RouteBefore, (unsigned)RouteAfter);
    } else {
      g_vpd9vpRoute.Enabled = 0;
      Info ("route: %s: %s; this case and the ones after are not checked", C->Name, RouteWhy);
    }
  }
  (void)Vpd9vpJudge (V, C, Out, W, H, OW, OH, DL, DT, DR, DB, RouteBad, RouteWhy, Why, sizeof (Why));

done:
  if (VpCaps != NULL) {
    free (VpCaps);
  }
  if (Proc != NULL) {
    Proc->lpVtbl->Release (Proc);
  }
  if (Out != NULL) {
    Out->lpVtbl->Release (Out);
  }
  if (Sub != NULL) {
    Sub->lpVtbl->Release (Sub);
  }
  if (In != NULL) {
    In->lpVtbl->Release (In);
  }
  if (Hd != NULL) {
    Hd->lpVtbl->Release (Hd);
  }
}

/* ---- 自适应去隔行（IEP2）：hd_deint_adaptive ------------------------------------------------- */

/*
 * 与 d9vp_deint_adaptive 同一图样与判据（NV12 128x64 的 4 行周期图样），只是走 DXVA-HD：
 * 过去帧与将来帧各一帧（PastFrames 1、FutureFrames 1），对照取 bob 处理器。处理器项数不是
 * 3、或列表里没有报自适应去隔行的处理器时 SKIP。绘制在离屏表面，屏幕上不画；打印预期的
 * IEP2 作业数（每帧一次，第二场的输出复用第一次）。
 */

/* 一个 DXVA-HD 处理器的 blt 状态：目标整幅、黑背景、输出颜色空间全 0（RGB、全范围）。 */
static HRESULT
Vpd9hdDeintBltStates (IDXVAHD_VideoProcessor *Proc)
{
  DXVAHD_BLT_STATE_TARGET_RECT_DATA     Target;
  DXVAHD_BLT_STATE_BACKGROUND_COLOR_DATA Background;
  DXVAHD_BLT_STATE_OUTPUT_COLOR_SPACE_DATA OutputSpace;
  HRESULT Hr;

  memset (&Target, 0, sizeof (Target));
  Target.Enable = TRUE;
  Target.TargetRect.left = 0;
  Target.TargetRect.top = 0;
  Target.TargetRect.right = (LONG)VPD9VP_DEINT_W;
  Target.TargetRect.bottom = (LONG)VPD9VP_DEINT_H;
  memset (&Background, 0, sizeof (Background));
  Background.YCbCr = FALSE;
  Background.BackgroundColor.RGB.R = 0.0f;
  Background.BackgroundColor.RGB.G = 0.0f;
  Background.BackgroundColor.RGB.B = 0.0f;
  Background.BackgroundColor.RGB.A = 1.0f;
  memset (&OutputSpace, 0, sizeof (OutputSpace));
  OutputSpace.Value = 0u;
  Hr = Proc->lpVtbl->SetVideoProcessBltState (Proc, DXVAHD_BLT_STATE_TARGET_RECT, sizeof (Target), &Target);
  if (Hr == S_OK) {
    Hr = Proc->lpVtbl->SetVideoProcessBltState (Proc, DXVAHD_BLT_STATE_BACKGROUND_COLOR, sizeof (Background),
                                                &Background);
  }
  if (Hr == S_OK) {
    Hr = Proc->lpVtbl->SetVideoProcessBltState (Proc, DXVAHD_BLT_STATE_OUTPUT_COLOR_SPACE, sizeof (OutputSpace),
                                                &OutputSpace);
  }
  return Hr;
}

/* 0 号流的流状态：NV12、隔行的帧格式（顶场在前）、BT.601 的 YCbCr 输入、整幅的源与目标
   矩形、不启用流 alpha。D3DFORMAT 在 DDI 里没有对应的状态，运行时不转给驱动，但电脑上的
   NVIDIA 实测必须设（见文件头）。 */
static HRESULT
Vpd9hdDeintStreamStates (IDXVAHD_VideoProcessor *Proc)
{
  DXVAHD_STREAM_STATE_D3DFORMAT_DATA       StreamFormat;
  DXVAHD_STREAM_STATE_FRAME_FORMAT_DATA    FrameFormat;
  DXVAHD_STREAM_STATE_INPUT_COLOR_SPACE_DATA InputSpace;
  DXVAHD_STREAM_STATE_SOURCE_RECT_DATA     Source;
  DXVAHD_STREAM_STATE_DESTINATION_RECT_DATA Dest;
  DXVAHD_STREAM_STATE_ALPHA_DATA           Alpha;
  HRESULT Hr;

  memset (&StreamFormat, 0, sizeof (StreamFormat));
  StreamFormat.Format = VPD9_FMT_NV12;
  memset (&FrameFormat, 0, sizeof (FrameFormat));
  FrameFormat.FrameFormat = DXVAHD_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST;
  memset (&InputSpace, 0, sizeof (InputSpace));
  InputSpace.Type = 0u;   /* YCbCr */
  InputSpace.YCbCr_Matrix = 0u;   /* BT.601 */
  memset (&Source, 0, sizeof (Source));
  Source.Enable = TRUE;
  Source.SourceRect.left = 0;
  Source.SourceRect.top = 0;
  Source.SourceRect.right = (LONG)VPD9VP_DEINT_W;
  Source.SourceRect.bottom = (LONG)VPD9VP_DEINT_H;
  memset (&Dest, 0, sizeof (Dest));
  Dest.Enable = TRUE;
  Dest.DestinationRect = Source.SourceRect;
  memset (&Alpha, 0, sizeof (Alpha));
  Alpha.Enable = FALSE;
  Alpha.Alpha = 1.0f;
  Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, 0u, DXVAHD_STREAM_STATE_D3DFORMAT, sizeof (StreamFormat),
                                                 &StreamFormat);
  if (Hr == S_OK) {
    Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, 0u, DXVAHD_STREAM_STATE_FRAME_FORMAT, sizeof (FrameFormat),
                                                    &FrameFormat);
  }
  if (Hr == S_OK) {
    Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, 0u, DXVAHD_STREAM_STATE_INPUT_COLOR_SPACE,
                                                    sizeof (InputSpace), &InputSpace);
  }
  if (Hr == S_OK) {
    Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, 0u, DXVAHD_STREAM_STATE_SOURCE_RECT, sizeof (Source),
                                                    &Source);
  }
  if (Hr == S_OK) {
    Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, 0u, DXVAHD_STREAM_STATE_DESTINATION_RECT, sizeof (Dest),
                                                    &Dest);
  }
  if (Hr == S_OK) {
    Hr = Proc->lpVtbl->SetVideoProcessStreamState (Proc, 0u, DXVAHD_STREAM_STATE_ALPHA, sizeof (Alpha), &Alpha);
  }
  return Hr;
}

/* 一项：建 DXVA-HD 设备与三个输入表面，找自适应与 bob 两个处理器，连续画 5 帧（每帧两次
   输出）取最后一帧，与 bob 的同一帧判。 */
static void
Vpd9hdDeintAdaptive (VPD9VP_DEV *D)
{
  const char                    *Name = "hd_deint_adaptive";
  VPD9                          *V = &D->V;
  DXVAHD_CONTENT_DESC            Content;
  DXVAHD_VPDEVCAPS               DevCaps;
  DXVAHD_VPCAPS                 *VpCaps = NULL;
  IDXVAHD_Device                *Hd = NULL;
  IDXVAHD_VideoProcessor        *Proc = NULL;
  IDXVAHD_VideoProcessor        *BobProc = NULL;
  IDirect3DSurface9             *In[3];
  IDirect3DSurface9             *Out = NULL;
  IDirect3DSurface9             *PastSurf[1];
  IDirect3DSurface9             *FutureSurf[1];
  DXVAHD_STREAM_DATA             Sd;
  uint32_t                      *Pix = NULL;
  uint8_t                        GotA[2][VPD9VP_DEINT_ROWS][8][3];
  uint8_t                        GotB[2][VPD9VP_DEINT_ROWS][8][3];
  UINT                           I;
  UINT                           Adaptive = 0u;
  UINT                           Bob = 0u;
  int                            HasAdaptive = 0;
  int                            HasBob = 0;
  int                            Frame;
  int                            Pass;
  int                            Judged;
  int                            Bad;
  char                           Why[480];
  HRESULT                        Hr;

  Why[0] = '\0';
  memset (In, 0, sizeof (In));
  memset (GotA, 0, sizeof (GotA));
  memset (GotB, 0, sizeof (GotB));

  memset (&Content, 0, sizeof (Content));
  Content.InputFrameFormat = DXVAHD_FRAME_FORMAT_INTERLACED_TOP_FIELD_FIRST;
  Content.InputFrameRate.Numerator = 30u;
  Content.InputFrameRate.Denominator = 1u;
  Content.InputWidth = VPD9VP_DEINT_W;
  Content.InputHeight = VPD9VP_DEINT_H;
  Content.OutputFrameRate.Numerator = 30u;
  Content.OutputFrameRate.Denominator = 1u;
  Content.OutputWidth = VPD9VP_DEINT_W;
  Content.OutputHeight = VPD9VP_DEINT_H;
  Hr = DXVAHD_CreateDevice (V->dev, &Content, DXVAHD_DEVICE_USAGE_PLAYBACK_NORMAL, NULL, &Hd);
  if ((Hr != S_OK) || (Hd == NULL)) {
    Vpd9Unbuilt (V, Name, Hr, "DXVAHD_CreateDevice failed (the adapter does not report D3DCAPS3_DXVAHD)");
    return;
  }
  memset (&DevCaps, 0, sizeof (DevCaps));
  Hr = Hd->lpVtbl->GetVideoProcessorDeviceCaps (Hd, &DevCaps);
  if ((Hr != S_OK) || (DevCaps.VideoProcessorCount == 0u)) {
    Vpd9Unbuilt (V, Name, Hr, "GetVideoProcessorDeviceCaps failed or reports no video processor");
    goto Done;
  }
  VpCaps = (DXVAHD_VPCAPS *)calloc (DevCaps.VideoProcessorCount, sizeof (DXVAHD_VPCAPS));
  if (VpCaps == NULL) {
    Vpd9Unbuilt (V, Name, E_OUTOFMEMORY, "the video processor caps buffer could not be allocated");
    goto Done;
  }
  Hr = Hd->lpVtbl->GetVideoProcessorCaps (Hd, DevCaps.VideoProcessorCount, VpCaps);
  if (Hr != S_OK) {
    Vpd9Unbuilt (V, Name, Hr, "GetVideoProcessorCaps failed");
    goto Done;
  }
  for (I = 0u; I < DevCaps.VideoProcessorCount; I++) {
    Info ("%s: processor[%u] ProcessorCaps=0x%x PastFrames=%u FutureFrames=%u", Name, (unsigned)I,
          (unsigned)VpCaps[I].ProcessorCaps, (unsigned)VpCaps[I].PastFrames, (unsigned)VpCaps[I].FutureFrames);
    if ((VpCaps[I].ProcessorCaps & 0x0004u) != 0u && (VpCaps[I].PastFrames >= 1u) &&
        (VpCaps[I].FutureFrames >= 1u)) {
      HasAdaptive = 1;
      Adaptive = I;
    } else if ((VpCaps[I].ProcessorCaps & 0x0002u) != 0u && (VpCaps[I].PastFrames == 0u) &&
               (VpCaps[I].FutureFrames == 0u)) {
      HasBob = 1;
      Bob = I;
    }
  }
  Info ("%s: VideoProcessorCount=%u, adaptive=%d bob=%d", Name, (unsigned)DevCaps.VideoProcessorCount,
        HasAdaptive, HasBob);
  if ((HasAdaptive == 0) || (HasBob == 0)) {
    Skip (Name, "adaptive deinterlacing not reported (no processor reports adaptive with one previous and one "
                "future frame beside a bob processor)");
    goto Done;
  }
  Hr = Hd->lpVtbl->CreateVideoProcessor (Hd, &VpCaps[Adaptive].VPGuid, &Proc);
  if ((Hr != S_OK) || (Proc == NULL)) {
    Vpd9Unbuilt (V, Name, Hr, "CreateVideoProcessor on the adaptive processor failed");
    goto Done;
  }
  Hr = Hd->lpVtbl->CreateVideoProcessor (Hd, &VpCaps[Bob].VPGuid, &BobProc);
  if ((Hr != S_OK) || (BobProc == NULL)) {
    Vpd9Unbuilt (V, Name, Hr, "CreateVideoProcessor on the bob processor failed");
    goto Done;
  }
  Vpd9vpDeintPattern (g_vpd9vp_buf);
  for (I = 0u; I < 3u; I++) {
    int Uploaded = 0;

    Hr = Hd->lpVtbl->CreateVideoSurface (Hd, VPD9VP_DEINT_W, VPD9VP_DEINT_H, VPD9_FMT_NV12, D3DPOOL_DEFAULT, 0u,
                                         DXVAHD_SURFACE_TYPE_VIDEO_INPUT, 1u, &In[I], NULL);
    if ((Hr != S_OK) || (In[I] == NULL)) {
      Vpd9Unbuilt (V, Name, Hr, "CreateVideoSurface for a deinterlacing input failed");
      goto Done;
    }
    if (Vpd9vpFill (V, In[I], VPD9_FMT_NV12, VPD9VP_DEINT_W, VPD9VP_DEINT_H, g_vpd9vp_buf, &Uploaded, Why,
                    sizeof (Why)) == 0) {
      Vpd9Unbuilt (V, Name, S_OK, Why);
      goto Done;
    }
  }
  Hr = Hd->lpVtbl->CreateVideoSurface (Hd, VPD9VP_DEINT_W, VPD9VP_DEINT_H, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, 0u,
                                        DXVAHD_SURFACE_TYPE_VIDEO_OUTPUT, 1u, &Out, NULL);
  if ((Hr != S_OK) || (Out == NULL)) {
    Vpd9Unbuilt (V, Name, Hr, "CreateVideoSurface for the output failed");
    goto Done;
  }
  Hr = Vpd9hdDeintBltStates (Proc);
  if (Hr == S_OK) {
    Hr = Vpd9hdDeintBltStates (BobProc);
  }
  if (Hr == S_OK) {
    Hr = Vpd9hdDeintStreamStates (Proc);
  }
  if (Hr == S_OK) {
    Hr = Vpd9hdDeintStreamStates (BobProc);
  }
  if (Hr != S_OK) {
    Vpd9Unbuilt (V, Name, Hr, "SetVideoProcessBltState or SetVideoProcessStreamState failed");
    goto Done;
  }
  Pix = (uint32_t *)calloc ((size_t)VPD9VP_DEINT_W * (size_t)VPD9VP_DEINT_H, sizeof (uint32_t));
  if (Pix == NULL) {
    Vpd9Unbuilt (V, Name, E_OUTOFMEMORY, "the read-back buffer could not be allocated");
    goto Done;
  }
  PastSurf[0] = In[0];
  FutureSurf[0] = In[2];

  Info ("%s: expected IEP2 jobs: %u (one per frame; the second field output of a frame reuses the first)", Name,
        (unsigned)VPD9VP_DEINT_FRAMES);
  /* 自适应处理器：每帧两次输出（OutputIndex 0、1），过去与将来各一帧。 */
  for (Frame = 0; Frame < (int)VPD9VP_DEINT_FRAMES; Frame++) {
    for (Pass = 0; Pass < 2; Pass++) {
      memset (&Sd, 0, sizeof (Sd));
      Sd.Enable = TRUE;
      Sd.OutputIndex = (UINT)Pass;
      Sd.InputFrameOrField = 0u;
      Sd.PastFrames = 1u;
      Sd.ppPastSurfaces = PastSurf;
      Sd.pInputSurface = In[1];
      Sd.FutureFrames = 1u;
      Sd.ppFutureSurfaces = FutureSurf;
      Hr = Proc->lpVtbl->VideoProcessBltHD (Proc, Out, 0u, 1u, &Sd);
      if (Hr != S_OK) {
        Vpd9Unbuilt (V, Name, Hr, "VideoProcessBltHD on the adaptive processor failed");
        goto Done;
      }
      if (Frame == (int)VPD9VP_DEINT_FRAMES - 1) {
        if (Vpd9vpReadBack (V, Out, VPD9VP_DEINT_W, VPD9VP_DEINT_H, Pix, Why, sizeof (Why)) == 0) {
          Vpd9Unbuilt (V, Name, S_OK, Why);
          goto Done;
        }
        Vpd9vpDeintTake (Pix, (uint32_t)Pass, GotA[Pass]);
      }
    }
  }
  /* bob 对照：同一张当前帧、不带参考帧、同样两次输出。 */
  for (Pass = 0; Pass < 2; Pass++) {
    memset (&Sd, 0, sizeof (Sd));
    Sd.Enable = TRUE;
    Sd.OutputIndex = (UINT)Pass;
    Sd.InputFrameOrField = 0u;
    Sd.PastFrames = 0u;
    Sd.ppPastSurfaces = NULL;
    Sd.pInputSurface = In[1];
    Sd.FutureFrames = 0u;
    Sd.ppFutureSurfaces = NULL;
    Hr = BobProc->lpVtbl->VideoProcessBltHD (BobProc, Out, 0u, 1u, &Sd);
    if (Hr != S_OK) {
      Vpd9Unbuilt (V, Name, Hr, "VideoProcessBltHD on the bob processor failed");
      goto Done;
    }
    if (Vpd9vpReadBack (V, Out, VPD9VP_DEINT_W, VPD9VP_DEINT_H, Pix, Why, sizeof (Why)) == 0) {
      Vpd9Unbuilt (V, Name, S_OK, Why);
      goto Done;
    }
    Vpd9vpDeintTake (Pix, (uint32_t)Pass, GotB[Pass]);
  }

  Judged = 0;
  Bad = 0;
  Why[0] = '\0';
  for (Pass = 0; Pass < 2; Pass++) {
    int n = 0;
    int B = 0;

    if (Vpd9vpDeintCompare ((uint32_t)Pass, GotA[Pass], GotB[Pass], &n, &B, Why, sizeof (Why)) == 0) {
      if (B == 0) {
        snprintf (Why, sizeof (Why), "no sample point was judged (bob never reads more than 24 away from the "
                  "pattern)");
      }
    }
    Judged += n;
    Bad += B;
  }
  Info ("%s: %d judged point(s), %d outside half of bob; adaptive output 0 row 1 x 8: (%u,%u,%u), bob the same "
        "point: (%u,%u,%u)", Name, Judged, Bad, GotA[0][0][0][0], GotA[0][0][0][1], GotA[0][0][0][2],
        GotB[0][0][0][0], GotB[0][0][0][1], GotB[0][0][0][2]);
  if ((Judged != 0) && (Bad == 0)) {
    Test (Name, 1, "");
  } else {
    if (Why[0] == '\0') {
      snprintf (Why, sizeof (Why), "adaptive deinterlacing did not come closer to the pattern than half of bob "
                "on the rows each output has to create (readings above)");
    }
    Test (Name, 0, Why);
  }

Done:
  free (Pix);
  free (VpCaps);
  if (Out != NULL) {
    Out->lpVtbl->Release (Out);
  }
  for (I = 0u; I < 3u; I++) {
    if (In[I] != NULL) {
      In[I]->lpVtbl->Release (In[I]);
    }
  }
  if (BobProc != NULL) {
    BobProc->lpVtbl->Release (BobProc);
  }
  if (Proc != NULL) {
    Proc->lpVtbl->Release (Proc);
  }
  if (Hd != NULL) {
    Hd->lpVtbl->Release (Hd);
  }
}

/* -dxvahd 的入口：选适配器、建设备、解出第一帧、逐项画一次。 */
void
VpRunDxvahd (APP *A, int AdapterIndex, int ExpectH264)
{
  static const VPD9VP_CASE k_cases[] = {
    { "d9_hd_nv12_601", VPD9VP_NV12, VPR_M601, 1, 0, 0, 0, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_hd_nv12_709", VPD9VP_NV12, VPR_M709, 2, 1, 0, 0, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_hd_yuy2_601", VPD9VP_YUY2, VPR_M601, 2, 1, 0, 0, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_hd_yuy2_709", VPD9VP_YUY2, VPR_M709, 1, 1, 0, 0, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_hd_alpha",    VPD9VP_NV12, VPR_M601, 1, 1, 128, 0, 255, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_hd_rt_output", VPD9VP_NV12, VPR_M601, 1, 1, 0, 1, 0, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_hd_alpha_planar", VPD9VP_NV12, VPR_M601, 1, 1, 255, 0, 128, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_hd_alpha_product", VPD9VP_NV12, VPR_M601, 1, 1, 128, 0, 128, 0, 0, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_hd_alpha_off", VPD9VP_NV12, VPR_M601, 1, 1, 128, 0, 255, 0, 1, 0u, 0u, 0u, 0u, 0, 0, 0, 0 },
    { "d9_hd_rga_nv12_x8r8g8b8", VPD9VP_NV12, VPR_M601, 1, 1, 0, 0, 0, 0, 0,
      256u, 256u, 128u, 128u, 0, 0, 0, 0 },
    { "d9_hd_rga_letterbox_gpu", VPD9VP_NV12, VPR_M601, 1, 1, 0, 0, 0, 0, 0,
      256u, 256u, 256u, 256u, 0, 32, 256, 224 },
  };
  VPD9VP_DEV D;
  const char *Why = NULL;
  char        FrameWhy[400];
  int         FrameOk = 0;
  uint32_t    I;

  memset (&D, 0, sizeof (D));
  if (Vpd9Open (&D.V, A, AdapterIndex, &Why) == 0) {
    for (I = 0u; I < (uint32_t)(sizeof (k_cases) / sizeof (k_cases[0])); I++) {
      Skip (k_cases[I].Name, Why);
    }
    Skip ("hd_deint_adaptive", Why);
    Vpd9Close (&D.V);
    return;
  }
  FrameWhy[0] = '\0';
  Vpd9KmtOpen (&D.V);
  Vpd9vpRouteOpen (&D.V, A->ExpectVpHw);
  if (ExpectH264 == 0) {
    Info ("d9_hd: -expect-h264 off: the first frame of the H.264 segment is not decoded, the item that uses it "
          "prints SKIP");
  } else {
    FrameOk = Vpd9vpDecodeFirst (&D.V, g_vpd9vp_frame, VPD9VP_W, VPD9VP_H, NULL, NULL, FrameWhy, sizeof (FrameWhy));
    if (FrameOk != 0) {
      Info ("d9_hd_frame: the first frame of the H.264 baseline segment was decoded and read back (%ux%u NV12)",
            (unsigned)VPD9VP_W, (unsigned)VPD9VP_H);
    } else {
      Info ("d9_hd_frame: %s; the item that uses the decoded frame is judged as unbuilt", FrameWhy);
    }
  }
  for (I = 0u; I < (uint32_t)(sizeof (k_cases) / sizeof (k_cases[0])); I++) {
    Vpd9hdOne (&D, &k_cases[I], FrameOk, ExpectH264, FrameWhy);
  }
  Vpd9hdDeintAdaptive (&D);
  Vpd9vpRouteClose ();
  Vpd9KmtClose (&D.V);
  Vpd9Close (&D.V);
}

#endif /* VDECPROBE_D3D9VP_PURE */

#endif /* VDECPROBE_D3D9VP_H */
