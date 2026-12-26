// dispout_dpsurf.c：目标 2（DP）桌面缓冲的记录：翻页写成之后记下、点亮按扫描地址取回。
//   叶子文件：只用 Interlocked 原语，不调别的驱动源文件。写者是翻页路径（dispout_flip.c），读者是 DP 点亮
//   （dispout_vop2.c 的 RkgDispDpLightUp）与目标 2 的电源请求（dispout_dptgt.c），这几个文件都在调用大环里；
//   只要回调一个环内文件，本文件就会被拉进大环。以后不要在这里调别的驱动 .c 的函数。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：DSP-MPO-AFBC、DSP-SCAN-FLIP、DPA-OUT-TGT
//
// 声明都在 dispout.h。
#include "dispout.h"

// 目标 2 桌面缓冲的记录：写入在中断同步里的翻页路径（源 2 的翻页，或复制到目标 2 的源 0/1 的翻页），读取在
// PASSIVE 的点亮（RkgDispFlipDpSurface，声明在 dispout.h）。序号前后各加 1（奇数 = 正在写），读到奇数或前后
// 不同就不回，调用方按线性写。只有为目标 2 提供画面 的那个源写它（Tgt[2].Feed），记录不按源分开：读按扫描地址核对，
// 地址对不上就返回 0。
static volatile LONG64 RkgDispDpSurfPa;
static volatile LONG   RkgDispDpSurfSeq;
static volatile LONG   RkgDispDpSurfLayout;
static volatile LONG   RkgDispDpSurfFormat;
static volatile LONG   RkgDispDpSurfBufW;
static volatile LONG   RkgDispDpSurfBufH;
static volatile LONG   RkgDispDpSurfPitch;

_Use_decl_annotations_
VOID
RkgDispDpSurfNote (_In_ ULONG64 Pa, _In_ uint32_t Layout, _In_ uint32_t Format, _In_ uint32_t BufW,
                   _In_ uint32_t BufH, _In_ uint32_t Pitch)
{
  (VOID)InterlockedIncrement(&RkgDispDpSurfSeq);
  (VOID)InterlockedExchange(&RkgDispDpSurfLayout, (LONG)Layout);
  (VOID)InterlockedExchange(&RkgDispDpSurfFormat, (LONG)Format);
  (VOID)InterlockedExchange(&RkgDispDpSurfBufW, (LONG)BufW);
  (VOID)InterlockedExchange(&RkgDispDpSurfBufH, (LONG)BufH);
  (VOID)InterlockedExchange(&RkgDispDpSurfPitch, (LONG)Pitch);
  (VOID)InterlockedExchange64(&RkgDispDpSurfPa, (LONG64)Pa);
  (VOID)InterlockedIncrement(&RkgDispDpSurfSeq);
}

// 记录是文件静态的、只按地址核对：目标 2 不出帧期间（拔线、关输出）本源的翻页不写它，旧分配释放之后光圈地址可能分给
// 另一块布局或尺寸不同的缓冲；设备重启之后光圈从头分配，同一个地址也会再出现。目标 2 再点亮时按地址命中旧记录，
// 会把线性缓冲按 AFBC 表扫，或按旧的宽高扫过新分配的尾。两个 HDMI 口的翻页遇到记录里的地址时，按这一笔的分配
// 重写记录（同一个光圈地址同一时刻只属于一块分配，最近一次翻页的描述就是现值）；布局既不是线性也不是 AFBC 时
// 把记录作废，点亮按线性、提交模式写。写在翻页路径里，与 RkgDispDpSurfNote 同一个写者上下文。
_Use_decl_annotations_
VOID
RkgDispDpSurfRefresh (_In_ ULONG64 Pa, _In_ const RKG_DISP_DESK_BUF *Buf)
{
  if (Pa == 0u || Buf == NULL || (ULONG64)InterlockedCompareExchange64(&RkgDispDpSurfPa, 0, 0) != Pa) {
    return;
  }
  if (Buf->Layout != RKG_DISP_LAYOUT_LINEAR && Buf->Layout != RKG_DISP_LAYOUT_AFBC) {
    RkgDispDpSurfNote(0u, 0u, 0u, 0u, 0u, 0u);
    return;
  }
  RkgDispDpSurfNote(Pa, Buf->Layout, Buf->Format, Buf->BufW, Buf->BufH, Buf->Pitch);
}

uint32_t
RkgDispFlipDpSurface (uint64_t Pa, uint32_t *Layout, uint32_t *Format, uint32_t *BufW, uint32_t *BufH,
                      uint32_t *Pitch)
{
  LONG     Before;
  LONG     After;
  ULONG64  RecPa;
  uint32_t L;
  uint32_t F;
  uint32_t W;
  uint32_t H;
  uint32_t P;

  if (Layout != NULL) {
    *Layout = 0u;
  }
  if (Format != NULL) {
    *Format = 0u;
  }
  if (BufW != NULL) {
    *BufW = 0u;
  }
  if (BufH != NULL) {
    *BufH = 0u;
  }
  if (Pitch != NULL) {
    *Pitch = 0u;
  }
  if (Pa == 0u || Layout == NULL || Format == NULL || BufW == NULL || BufH == NULL || Pitch == NULL) {
    return 0u;
  }
  Before = InterlockedCompareExchange(&RkgDispDpSurfSeq, 0, 0);
  L = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfLayout, 0, 0);
  F = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfFormat, 0, 0);
  W = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfBufW, 0, 0);
  H = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfBufH, 0, 0);
  P = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfPitch, 0, 0);
  RecPa = (ULONG64)InterlockedCompareExchange64(&RkgDispDpSurfPa, 0, 0);
  After = InterlockedCompareExchange(&RkgDispDpSurfSeq, 0, 0);
  if ((Before & 1) != 0 || Before != After || RecPa != Pa) {
    return 0u;
  }
  *Layout = L;
  *Format = F;
  *BufW = W;
  *BufH = H;
  *Pitch = P;
  return 1u;
}
