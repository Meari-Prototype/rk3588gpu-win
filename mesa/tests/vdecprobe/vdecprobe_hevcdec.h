/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_hevcdec.h：HEVC 的提交路径与 -hevc 组。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件把一段 HEVC 向量的每一帧串起来。解码缓冲按段建：码流块、私有表块、行缓冲块与
 * 十七块表面（每块表面数据区之后按 128 字节对齐放自己的 colmv），全部经 vdecprobe_dec.h
 * 的 VpdBlockCreate，在建视频上下文之后映射、驻留、等分页栅栏，并用 0xE02 PT_WALK 核对
 * 第一页与护栏页（坑表第 1 行：只映射不驻留时第一个作业就在分配上出页错误），每块数据区
 * 之后一页 0xA5 护栏。建好之后 vcodec_hevc_priv_init 在私有表块偏移 0 生成 CABAC 表
 * （3 种 initType × 52 个 QP × 176 字节），其余三段清 0。
 *
 * 库的入口每帧再写私有表的 SPS/PPS 格、参考集表与缩放表，三段偏移取自
 * vcodec_hevc_layout。私有表只随这块分配存在：设备重建之后（下一段开始之前的
 * VpSegmentDevice）这块分配随旧设备拆掉、按同一尺寸重建，VpdhDecInit 再调一次
 * vcodec_hevc_priv_init，CABAC 表因此重新写回。
 *
 * 每帧：从向量头取出这一帧的 DXVA_PicParams_HEVC、DXVA_Qmatrix_HEVC 与片表，把这一帧
 * 的片段 NAL（三字节起始码、首尾相接）拷进码流块，当前输出面整块填 0xCD，
 * vcodec_hevc_build 出写表与私有表三段、把码流补零到 align(帧长, 16) + 64，再
 * VidSubmit（现有 64 KiB 命令缓冲），在视频上下文上把监视栅栏信号到下一个值并等 CPU
 * 读到（5 秒），接着读 Escape 0xE08 的作业计数，最后读回输出面按可见尺寸（向量的 Width
 * 与 Height，即 SPS 裁剪窗口之内）的亮度与色度平面依次算 CRC32，与向量头里的参照比。
 * 五条判据与 H.264 相同：提交返回成功、5 秒内等到栅栏、作业计数与 0x380 的读数符合完成、
 * 输出与参照的 CRC32 相同、护栏页不变。10 位的输出还要求输出面按紧凑 10 位拆成 P010 的
 * 排法，见下。
 *
 * 10 位的输出是 RK 紧凑 10 位（每 4 像素 5 字节、样本按低位在前连续排、没有空隙），不是
 * P010：探针按位取每个样本的 10 位、左移 6 位补成 P010 的 16 位小端样值再算 CRC，与生成
 * 向量时对两块显卡解出的 P010 原始字节算的口径一致。色度平面的一行是交错的 Cb、Cr 样值，
 * 排法与亮度相同。输出比对失败时另写诊断行（两个平面各自的 CRC32、仍是填充值的行数、
 * 参考表的 CRC 对照与输出首行字节），给了 -save 的目录时把该帧按同一排法写成文件
 * （8 位 `.nv12`、10 位 `.p010`）。每段第一帧不论成败另写一行 16 行对齐高度之下的读数。
 *
 * 本文件还写 -dump 的 HEVC 部分：假地址从 0x20000000 起按 4 KiB 排，不建设备、不提交，
 * 打印每帧的 DXVA 两结构、片表、私有表三段与写表；-dump -c 另把三段的输入与库的输出
 * 写成与 -c 文件同目录的 vcodec_hevc_vectors_data.h。
 *
 * -file：同一套解码缓冲与帧函数吃 vdecprobe_conffile.h 由磁盘上的 Annex B 建出的段。每张
 * 图像在撞出时按它所在表面的当前内容算 MD5（8 位 NV12、10 位 RK 紧凑 10 位、值不左移），按
 * C.5.2 的输出次序送进逐帧与整段两个上下文，与 -md5 的清单和 -md5all 对照；四条判据（库的
 * 写表、提交、栅栏与作业计数、护栏页）仍逐张判。跳过的 RASL 不提交、不占表面。取像素的
 * 范围是这一张的裁剪矩形（一致性窗口的四边偏移，由 VdcCropRectHevc 给出），-save 按同一矩形
 * 写出。
 *
 * 每次提交只放这一帧的片段：向量头的 Data 已按帧拆好，VPS、SPS、PPS、SEI 与 AUD 都不进
 * 码流块；参数集由私有表的 SPS/PPS 格给硬件，硬件从码流起点自己解析片头。
 *
 * 一段之内某帧在设备上失败时，先等驱动的复位完成一行（VpdAfterDeviceFailure），其余帧
 * 照常提交；提交回 0xC01E0200（系统已把设备置为出错）时记下设备出错，下一段开始之前由
 * VpSegmentDevice 重建设备，解码缓冲与私有表跟着重建。
 *
 * 本文件不是纯逻辑：它调用 vdecprobe.c（含原位包含的 vdecprobe_kmt.h）与 vdecprobe_dec.h 里的公用函数与常量
 * （VpdBlockCreate、VpdFenceWait、VpdJobLine、VpdStateOk、VpdCrcUpdate、
 * VpdAfterDeviceFailure、VpdGuardCheck、VpdGuardFill、VpdReservation、VpSegmentDevice、
 * VidSubmit、VideoState、StepRead、Info、Test、VP_CMD_BYTES 等），因此只能由 vdecprobe.c
 * 在 vdecprobe_dec.h、vdecprobe_hevc.h 与 VpSegmentDevice 之后包含；-hevc 组的参数解析与
 * 分派在 vdecprobe.c 里。-file 的解码循环在 vdecprobe_filedec.h 的 RunHevcFile，因为它要用
 * vdecprobe_conffile.h 的建段结果与 VcfHevcPrepare，而本文件在那一份之前包含。程序不开
 * 窗口，屏幕上不绘制任何内容。
 */

#ifndef VDECPROBE_HEVCDEC_H
#define VDECPROBE_HEVCDEC_H

#include "vcodec_hevc.h"           /* HEVC 寄存器库：布局、私有表、表面表与写表入口 */
#include "vdecprobe_conf.h"        /* 文件建的段：I420 的 MD5 口径与逐帧、整段对照 */
#include "vdecprobe_hevc.h"        /* HEVC 纯逻辑：表面池上限与图项的取值约定 */
#include "vdecprobe_hevc_vectors.h"/* 两家硬件编码器出的三段向量与两块显卡的参照 CRC */

/* 表面池与库的表面表。向量按 HPHE_SURFACE_POOL 个号分配表面，库按 Index7Bits 取 128 项。 */
#define VPDH_SURFACE_POOL    HPHE_SURFACE_POOL
#define VPDH_SURFACE_TABLE   VCODEC_HEVC_SURFACE_COUNT

/* 一段码流的解码缓冲。Layout 是按这一段的编码尺寸、位深、CTB 与最长一帧算出的布局。 */
typedef struct {
  VPD_BLOCK            Stream;                     /* 码流块：整段最长的一帧加补零 */
  VPD_BLOCK            Priv;                       /* 私有表块：CABAC、SPS/PPS、参考集、缩放表 */
  VPD_BLOCK            Rcb;                        /* 行缓冲块 */
  VPD_BLOCK            Surf[VPDH_SURFACE_POOL];    /* 表面池：每块数据区之后是它自己的 colmv */
  VCODEC_HEVC_SURFACE  Surfaces[VPDH_SURFACE_TABLE]; /* 库按 Index7Bits 取；只填前 17 项 */
  VCODEC_HEVC_LAYOUT    Layout;
  uint32_t             Width;                      /* 可见尺寸（SPS 裁剪窗口之内） */
  uint32_t             Height;
  uint32_t             BitDepth;                   /* 8 或 10 */
  uint32_t             Stride;                     /* 选定的行距（VpdhStride 的算式） */
  uint32_t             HeightAligned;              /* 选定的按 64 行对齐的高度 */
  uint64_t             ColmvOffset;                /* 表面数据区之后 colmv 的偏移 */
  uint64_t             ResvStart;
  uint64_t             ResvSize;
  UINT64               MinAddress;
  D3DKMT_HANDLE        hFence;                     /* 视频上下文上的监视栅栏，每帧信号到下一个值 */
  volatile UINT64     *FenceCpu;
  UINT64               FenceValue;
  const VDVH_SEGMENT  *Seg;                        /* 这段缓冲属于哪一段向量 */
  /* 布局层拒绝的读数：-file 用它在 CONF 行里按能力之外归类（与 -scan 的分类表同一套码）。 */
  uint32_t             LayoutCode;
  const char          *LayoutField;
  uint32_t             LayoutValue;
} VPDH_DEC;

/* 一帧的结果：设备侧的读数与五条判据（VPD_FRAME_RESULT）加上库的出参。EarlyWhy 指向
   EarlyText 里已经写好的一句说明；进库之前就放弃的帧（码流装不下、表面号越界）用它。 */
typedef struct {
  VPD_FRAME_RESULT       R;
  VCODEC_HEVC_BUILD_OUT  Bo;                       /* vcodec_hevc_build 成功时的出参；拒绝时为 0 */
  const char            *EarlyWhy;                 /* 为空时按时序往下判；否则这一帧没有提交 */
  char                   EarlyText[192];
} VPDH_RESULT;

/*
 * 行距与对齐高度（输出表面是本探针自己分配的，按 MPP 对 HEVC 输出的取法选）：行距 =
 * align(字节宽, 256) | 256（字节宽：8 位为宽，10 位为 ceil(宽 × 10 / 8)），对齐高度 =
 * align(高, 64)。库核两者：行距是 16 的倍数且不小于 align(字节宽, 64)，对齐高度是 8 的
 * 倍数且不小于 align(高, 8)。
 */
static inline uint32_t
VpdhStride (uint32_t CodedWidth, uint32_t BitDepth)
{
  uint64_t ByteWidth = (BitDepth == VCODEC_HEVC_BIT_DEPTH_10)
                           ? (((uint64_t)CodedWidth * 10u + 7u) / 8u)
                           : (uint64_t)CodedWidth;

  return (uint32_t)((((ByteWidth + 255u) / 256u) * 256u) | 256u);
}

static inline uint32_t
VpdhHeightAligned (uint32_t CodedHeight)
{
  return (uint32_t)(((uint64_t)CodedHeight + 63u) / 64u * 64u);
}

/* 取紧凑 10 位一行里的第 S 个样本，返回 P010 的 16 位样值（10 位值左移 6 位）。一行是
   一条低位在前的位串，样本一个接一个各占 10 位、中间没有空隙：第 S 个样本占第 10 × S
   到 10 × S + 9 位，位号 n 在第 n / 8 字节的第 n % 8 位，所以每 4 个样本恰好 5 字节。一个
   样本总是跨两个字节，第二个字节不超出行的字节宽 ceil(样本数 × 10 / 8)。色度平面的样值
   是交错的 Cb、Cr，按同一排法。 */
static inline uint16_t
VpdhSample10 (const uint8_t *Row, uint32_t S)
{
  size_t   Bit = (size_t)S * 10u;
  uint32_t Two = (uint32_t)Row[Bit / 8u] | ((uint32_t)Row[Bit / 8u + 1u] << 8);

  return (uint16_t)(((Two >> (Bit % 8u)) & 0x3FFu) << 6);
}

/* 一段紧凑 10 位的行逐样本拆成 P010 的 16 位样值、按 16 位小端更新 CRC：参照的 CRC 是对
   两块显卡解出的 P010 原始字节算的，这样拆两边口径一致。 */
static inline uint32_t
VpdhCrcRow10 (uint32_t Crc, const uint8_t *Row, uint32_t Samples)
{
  uint32_t S;

  for (S = 0u; S < Samples; S++) {
    uint16_t V = VpdhSample10 (Row, S);
    uint8_t  B[2];

    B[0] = (uint8_t)(V & 0xFFu);
    B[1] = (uint8_t)(V >> 8);
    Crc = VpdCrcUpdate (Crc, B, 2u);
  }
  return Crc;
}

/* 一个表面的 CRC32：亮度平面的每一行与色度平面的每一行依次更新，只取可见尺寸（与生成
   向量时对裁剪后的 Y 与 UV 平面算的同一个算法）；10 位先拆成 P010。 */
static inline uint32_t
VpdhSurfaceCrc (VPDH_DEC *D, uint32_t SurfaceIndex)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu;
  uint32_t       Crc = 0xFFFFFFFFu;
  uint32_t       Row;

  for (Row = 0u; Row < D->Height; Row++) {
    const uint8_t *P = Base + (size_t)Row * D->Stride;

    Crc = (D->BitDepth == VCODEC_HEVC_BIT_DEPTH_10) ? VpdhCrcRow10 (Crc, P, D->Width)
                                                    : VpdCrcUpdate (Crc, P, D->Width);
  }
  for (Row = 0u; Row < (D->Height / 2u); Row++) {
    const uint8_t *P = Base + (size_t)D->Layout.ChromaOffset + (size_t)Row * D->Stride;

    Crc = (D->BitDepth == VCODEC_HEVC_BIT_DEPTH_10) ? VpdhCrcRow10 (Crc, P, D->Width)
                                                    : VpdCrcUpdate (Crc, P, D->Width);
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* 平面 Plane（0 = 亮度，1 = 色度）第 Row 行的起点；色度从色度起点起算，行距与亮度相同。 */
static inline const uint8_t *
VpdhPlaneRow (VPDH_DEC *D, uint32_t SurfaceIndex, uint32_t Plane, uint32_t Row)
{
  size_t Off = (Plane == 0u) ? 0u : (size_t)D->Layout.ChromaOffset;

  return (const uint8_t *)D->Surf[SurfaceIndex].Cpu + Off + (size_t)Row * D->Stride;
}

/* 一个平面裁剪后的行数：亮度为图像高度，色度为一半。 */
static inline uint32_t
VpdhPlaneRows (const VPDH_DEC *D, uint32_t Plane)
{
  return (Plane == 0u) ? D->Height : (D->Height / 2u);
}

/* 一个平面裁剪后的 CRC32：每个平面从初值单独算起，10 位按拆成 P010 的字节算。 */
static inline uint32_t
VpdhPlaneCrc (VPDH_DEC *D, uint32_t SurfaceIndex, uint32_t Plane)
{
  uint32_t Crc = 0xFFFFFFFFu;
  uint32_t Row;

  for (Row = 0u; Row < VpdhPlaneRows (D, Plane); Row++) {
    const uint8_t *P = VpdhPlaneRow (D, SurfaceIndex, Plane, Row);

    Crc = (D->BitDepth == VCODEC_HEVC_BIT_DEPTH_10) ? VpdhCrcRow10 (Crc, P, D->Width)
                                                    : VpdCrcUpdate (Crc, P, D->Width);
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* 一个平面里整行仍是 VPD_FILL_BYTE 的行数：这些行在这一帧里没有被单元写过。10 位的列数是
   紧凑 10 位一行的字节数 ceil(宽 × 10 / 8)。 */
static inline uint32_t
VpdhFillRows (VPDH_DEC *D, uint32_t SurfaceIndex, uint32_t Plane)
{
  uint32_t Cols = (D->BitDepth == VCODEC_HEVC_BIT_DEPTH_10) ? D->Layout.ByteWidth : D->Width;
  uint32_t Rows = VpdhPlaneRows (D, Plane);
  uint32_t Count = 0u;
  uint32_t Row;
  uint32_t Col;

  for (Row = 0u; Row < Rows; Row++) {
    const uint8_t *P = VpdhPlaneRow (D, SurfaceIndex, Plane, Row);

    for (Col = 0u; (Col < Cols) && (P[Col] == VPD_FILL_BYTE); Col++) {
    }
    if (Col == Cols) {
      Count++;
    }
  }
  return Count;
}

/* 平面 Plane 里按 16 行对齐的高度之下、对齐高度之上的行中，被单元写过的行数（有任何一个
   非 VPD_FILL_BYTE 的字节就算写过；10 位按紧凑 10 位的字节判）。TotalOut 给出这一段的行数。
   这一项回答"单元写没写 16 行对齐高度之下的填充行"：读数全 0 时对齐高度以后可以放宽。 */
static inline uint32_t
VpdhRowsBelow16Written (VPDH_DEC *D, uint32_t SurfaceIndex, uint32_t Plane, uint32_t *TotalOut)
{
  uint32_t ImageRows = VpdhPlaneRows (D, Plane);
  uint32_t First = ((ImageRows + 15u) / 16u) * 16u;
  uint32_t PlaneRows = (Plane == 0u) ? D->HeightAligned : (D->HeightAligned / 2u);
  uint32_t Count = 0u;
  uint32_t Row;

  *TotalOut = (First < PlaneRows) ? (PlaneRows - First) : 0u;
  for (Row = First; Row < PlaneRows; Row++) {
    const uint8_t *P = VpdhPlaneRow (D, SurfaceIndex, Plane, Row);
    uint32_t       Col;

    for (Col = 0u; Col < D->Stride; Col++) {
      if (P[Col] != VPD_FILL_BYTE) {
        Count++;
        break;
      }
    }
  }
  return Count;
}

/* 每段第一帧的读数行（不论成败都写）：这一行只作记录，不参与判据。 */
static inline void
VpdhDiagRowsLine (VPDH_DEC *D, int HaveSurface, uint32_t SurfaceIndex, const char *Name)
{
  uint32_t Yw = 0u;
  uint32_t Yt = 0u;
  uint32_t Uw = 0u;
  uint32_t Ut = 0u;

  if (HaveSurface != 0) {
    Yw = VpdhRowsBelow16Written (D, SurfaceIndex, 0u, &Yt);
    Uw = VpdhRowsBelow16Written (D, SurfaceIndex, 1u, &Ut);
  } else {
    uint32_t First = ((D->Height + 15u) / 16u) * 16u;
    uint32_t FirstUv = ((D->Height / 2u + 15u) / 16u) * 16u;

    Yt = (First < D->HeightAligned) ? (D->HeightAligned - First) : 0u;
    Ut = (FirstUv < (D->HeightAligned / 2u)) ? (D->HeightAligned / 2u - FirstUv) : 0u;
  }
  Info ("%s: diag: rows written below the 16-row aligned height: y %u/%u, uv %u/%u", Name, Yw, Yt, Uw, Ut);
}

/*
 * 输出比对失败、作业已完成时的诊断，只写 INFO，不改判据：
 *   - 码流长度、片数与第一片的位置；输出面两个平面各自的 CRC32 与整行仍是填充值的行数；
 *   - 参考表里每个有效参考（最多 VPD_DIAG_REFS 个）两个平面的 CRC32，与输出相同时写明
 *     （输出等于某个参考面：单元没有解当前帧，或参考地址指向了输出面）；
 *   - 输出面两个平面第一行数据区的前 VPD_DIAG_BYTES 个字节（10 位为紧凑 10 位的字节）。
 */
static inline void
VpdhOutputDiag (VPDH_DEC *D, const DXVA_PicParams_HEVC *Pic, uint32_t SurfaceIndex, uint32_t StreamBytes,
                const DXVA_Slice_HEVC_Short *Slices, uint32_t SliceCount, const char *Name)
{
  uint32_t Oy = VpdhPlaneCrc (D, SurfaceIndex, 0u);
  uint32_t Ou = VpdhPlaneCrc (D, SurfaceIndex, 1u);
  uint32_t Shown = 0u;
  uint32_t I;
  uint32_t Plane;

  Info ("%s: diag: stream %u byte(s) in %u slice(s), slice[0] at %u; output surface[%u] crc y=0x%08X uv=0x%08X; "
        "rows still at the fill byte 0x%02X: y %u/%u, uv %u/%u", Name, StreamBytes, SliceCount,
        (Slices != NULL) ? (unsigned)Slices[0].BSNALunitDataLocation : 0u, SurfaceIndex, Oy, Ou, VPD_FILL_BYTE,
        VpdhFillRows (D, SurfaceIndex, 0u), VpdhPlaneRows (D, 0u), VpdhFillRows (D, SurfaceIndex, 1u),
        VpdhPlaneRows (D, 1u));
  for (I = 0u; (I < VCODEC_HEVC_REF_LIST_COUNT) && (Shown < VPD_DIAG_REFS); I++) {
    uint32_t S;

    if (HphePicEntryValid (Pic->RefPicList[I].bPicEntry) == 0) {
      continue;
    }
    S = (uint32_t)Pic->RefPicList[I].Index7Bits;
    if (S >= VPDH_SURFACE_POOL) {
      Info ("%s: diag: ref[%u] surface index %u is outside the pool of %u", Name, I, S, (unsigned)VPDH_SURFACE_POOL);
    } else {
      uint32_t Cy = VpdhPlaneCrc (D, S, 0u);
      uint32_t Cu = VpdhPlaneCrc (D, S, 1u);

      Info ("%s: diag: ref[%u] surface[%u] crc y=0x%08X uv=0x%08X%s", Name, I, S, Cy, Cu,
            ((Cy == Oy) && (Cu == Ou)) ? "; the output equals this reference" : "");
    }
    Shown++;
  }
  if (Shown == 0u) {
    Info ("%s: diag: RefPicList has no valid reference; only the output rows are printed", Name);
  }
  for (Plane = 0u; Plane < 2u; Plane++) {
    char What[48];

    snprintf (What, sizeof (What), "output surface[%u]", SurfaceIndex);
    VpdDiagRow (Name, What, Plane, 0u, VpdhPlaneRow (D, SurfaceIndex, Plane, 0u), D->Width);
  }
}

/*
 * -save：输出比对失败的帧把当前表面按裁剪之后的尺寸写成文件，路径由 -save 的目录与
 * "<段名>-<帧号>" 拼成。起点与尺寸取这一帧的裁剪矩形（Rect）：亮度从 (Left, Top)、色度从
 * (Left / 2, Top / 2) 起，宽高是矩形尺寸。8 位写 NV12（亮度在前、色度在后，行距等于宽度）；
 * 10 位先按 VpdhSample10 的同一拼法把紧凑 10 位拆成 16 位样值（左移 6 位）、按小端逐样本写出
 * P010 的排法，与参照解码器解出的 P010 同口径。10 位按样本号取，起点不要求落在整字节上。
 * 没有被单元写过的区域仍是提交前填的 0xCD。返回 1 = 写成；0 = 打不开或写失败，调用方写一行
 * INFO。
 */
static inline int
VpdhSaveSurfaceRect (APP *A, VPDH_DEC *D, uint32_t SurfaceIndex, const VDC_RECT *Rect, const char *Name)
{
  char     Path[520];
  FILE    *F;
  uint32_t Row;
  int      Ok = 1;

  (void)snprintf (Path, sizeof (Path), "%s\\%s.%s", A->SaveDir, Name,
                  (D->BitDepth == VCODEC_HEVC_BIT_DEPTH_10) ? "p010" : "nv12");
  F = fopen (Path, "wb");
  if (F == NULL) {
    Info ("hevc: cannot open %s for the failed frame", Path);
    return 0;
  }
  if (D->BitDepth == VCODEC_HEVC_BIT_DEPTH_10) {
    uint32_t Plane;
    uint32_t S;

    for (Plane = 0u; (Plane < 2u) && (Ok != 0); Plane++) {
      uint32_t Rows = (Plane == 0u) ? Rect->Height : (Rect->Height / 2u);
      uint32_t FirstRow = (Plane == 0u) ? Rect->Top : (Rect->Top / 2u);

      for (Row = 0u; (Row < Rows) && (Ok != 0); Row++) {
        const uint8_t *P = VpdhPlaneRow (D, SurfaceIndex, Plane, FirstRow + Row);

        for (S = 0u; S < Rect->Width; S++) {
          uint16_t V = VpdhSample10 (P, Rect->Left + S);

          if (fwrite (&V, 1u, 2u, F) != 2u) {
            Ok = 0;
            break;
          }
        }
      }
    }
  } else {
    for (Row = 0u; Row < Rect->Height; Row++) {
      const uint8_t *P = VpdhPlaneRow (D, SurfaceIndex, 0u, Rect->Top + Row) + Rect->Left;

      if (fwrite (P, 1u, Rect->Width, F) != Rect->Width) {
        Ok = 0;
        break;
      }
    }
    for (Row = 0u; (Ok != 0) && (Row < (Rect->Height / 2u)); Row++) {
      const uint8_t *P = VpdhPlaneRow (D, SurfaceIndex, 1u, (Rect->Top / 2u) + Row) + Rect->Left;

      if (fwrite (P, 1u, Rect->Width, F) != Rect->Width) {
        Ok = 0;
      }
    }
  }
  if (fclose (F) != 0) {
    Ok = 0;
  }
  if (Ok != 0) {
    Info ("hevc: the failed frame was saved as %s in %s",
          (D->BitDepth == VCODEC_HEVC_BIT_DEPTH_10) ? "P010" : "NV12", Path);
  } else {
    Info ("hevc: writing the failed frame to %s failed", Path);
  }
  return Ok;
}

/* 从表面起点写出整段可见区（起点为 (0, 0)）：没有裁剪偏移的组（内置向量、故障组）用这一条。 */
static inline int
VpdhSaveSurface (APP *A, VPDH_DEC *D, uint32_t SurfaceIndex, const char *Name)
{
  VDC_RECT Rect;

  Rect.Left   = 0u;
  Rect.Top    = 0u;
  Rect.Width  = D->Width;
  Rect.Height = D->Height;
  return VpdhSaveSurfaceRect (A, D, SurfaceIndex, &Rect, Name);
}

/* 图像的编码尺寸、CTB 边长与位深，算式与库的入口取 PicParams 的方式相同：宽、高是
   PicWidthInMinCbsY、PicHeightInMinCbsY 乘最小编码块，CTB 再加
   log2_diff_max_min_luma_coding_block_size，位深是 bit_depth_luma_minus8 加 8。 */
static inline void
VpdhGeometry (const DXVA_PicParams_HEVC *Pic, uint32_t *Width, uint32_t *Height,
              uint32_t *CtbSize, uint32_t *BitDepth)
{
  uint32_t MinLog2 = (uint32_t)Pic->log2_min_luma_coding_block_size_minus3 + 3u;
  uint32_t CtbLog2 = MinLog2 + (uint32_t)Pic->log2_diff_max_min_luma_coding_block_size;
  uint64_t MinCb = (uint64_t)1u << MinLog2;
  uint64_t W = (uint64_t)Pic->PicWidthInMinCbsY * MinCb;
  uint64_t H = (uint64_t)Pic->PicHeightInMinCbsY * MinCb;

  *Width = (W > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)W;
  *Height = (H > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)H;
  *CtbSize = (CtbLog2 >= 32u) ? 0u : (1u << CtbLog2);
  *BitDepth = (uint32_t)Pic->bit_depth_luma_minus8 + 8u;
}

static inline void
VpdhDecDestroy (APP *A, VPDH_DEC *D)
{
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;
  uint32_t I;

  if (D->hFence != 0) {
    memset (&Ds, 0, sizeof (Ds));
    Ds.hSyncObject = D->hFence;
    (void)D3DKMTDestroySynchronizationObject (&Ds);
    D->hFence = 0;
    D->FenceCpu = NULL;
  }
  for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
    VpdBlockDestroy (A, &D->Surf[I]);
  }
  VpdBlockDestroy (A, &D->Rcb);
  VpdBlockDestroy (A, &D->Priv);
  VpdBlockDestroy (A, &D->Stream);
}

/*
 * 建一段的解码缓冲：从第一帧的 PicParams 取编码尺寸、CTB 与位深 → 算布局 → 读预留区 →
 * 码流、私有表、行缓冲与十七块表面各经 VpdBlockCreate（映射、驻留、等分页栅栏、0xE02
 * 核对、锁住、填护栏页）→ 建监视栅栏 → vcodec_hevc_priv_init 写 CABAC 表并清其余三段 →
 * 填库的表面表。任何一步失败把已建的分配拆掉并返回 0。设备重建之后走的就是这里，私有表
 * 因此重写。
 */
static inline int
VpdhDecInit (APP *A, VPDH_DEC *D, const VDVH_SEGMENT *Seg)
{
  VCODEC_LAYOUT_ERROR              Le;
  VCODEC_HEVC_ERROR                He;
  DXVA_PicParams_HEVC              Pic;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  uint32_t                         MaxStream = 0u;
  uint32_t                         W = 0u;
  uint32_t                         H = 0u;
  uint32_t                         Ctb = 0u;
  uint32_t                         Bits = 0u;
  uint32_t                         I;
  NTSTATUS                         Nt;

  memset (D, 0, sizeof (*D));
  D->Seg = Seg;
  D->Width = Seg->Width;
  D->Height = Seg->Height;
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (Seg->Frames[I].Bytes > MaxStream) {
      MaxStream = (uint32_t)Seg->Frames[I].Bytes;
    }
  }
  memset (&Pic, 0, sizeof (Pic));
  memcpy (&Pic, Seg->Frames[0].PicParams, sizeof (Pic));
  VpdhGeometry (&Pic, &W, &H, &Ctb, &Bits);
  if ((W != Seg->CodedWidth) || (H != Seg->CodedHeight) || (Bits != Seg->BitDepth)) {
    Info ("hevc: %s: the first frame's PicParams give %ux%u, CTB %u, %u bit(s); the vector header says %ux%u, "
          "%u bit(s): the surface layout cannot be derived", Seg->Name, W, H, Ctb, Bits, Seg->CodedWidth,
          Seg->CodedHeight, Seg->BitDepth);
    return 0;
  }
  if ((W < D->Width) || (H < D->Height)) {
    Info ("hevc: %s: coded size %ux%u is smaller than the visible %ux%u", Seg->Name, W, H, D->Width, D->Height);
    return 0;
  }
  D->BitDepth = Bits;
  D->Stride = VpdhStride (W, Bits);
  D->HeightAligned = VpdhHeightAligned (H);
  if (vcodec_hevc_layout (W, H, Bits, Ctb, D->Stride, D->HeightAligned, MaxStream, &D->Layout, &Le)
      != VCODEC_HEVC_LAYOUT_OK) {
    D->LayoutCode  = (uint32_t)Le.Code;
    D->LayoutField = Le.Field;
    D->LayoutValue = Le.Value;
    Info ("hevc: %s: the library refused the buffer layout: %s = %u (%s)", Seg->Name,
          (Le.Field != NULL) ? Le.Field : "?", Le.Value, vcodec_hevc_layout_reason_name (Le.Code));
    return 0;
  }

  if (VpdReservation (A, &D->ResvStart, &D->ResvSize) == 0) {
    return 0;
  }
  D->MinAddress = (D->ResvSize != 0u) ? (D->ResvStart + D->ResvSize) : VPD_LOW_ADDRESS;
  if (D->MinAddress < VPD_LOW_ADDRESS) {
    D->MinAddress = VPD_LOW_ADDRESS;
  }
  Info ("hevc: %s: reservation [0x%llX,+0x%llX); allocations map in [0x%llX, 0x%llX) after the video context; "
        "coded %ux%u visible %ux%u CTB %u bit depth %u; stride %u aligned height %u", Seg->Name,
        (unsigned long long)D->ResvStart, (unsigned long long)D->ResvSize, (unsigned long long)D->MinAddress,
        (unsigned long long)VPD_TOP_ADDRESS, W, H, D->Width, D->Height, Ctb, Bits, D->Stride, D->HeightAligned);

  if (VpdBlockCreate (A, D->Layout.StreamSize, D->MinAddress, VPD_LABEL_STREAM, &D->Stream, "stream") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.Priv.Size, D->MinAddress, VPD_LABEL_PRIV, &D->Priv, "private table") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.RcbSize, D->MinAddress, VPD_LABEL_RCB, &D->Rcb, "row buffer") == 0) {
    goto Fail;
  }
  D->ColmvOffset = ((uint64_t)D->Layout.SurfaceSize + VPD_SURFACE_ALIGN - 1u) / VPD_SURFACE_ALIGN * VPD_SURFACE_ALIGN;
  for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
    if (VpdBlockCreate (A, D->ColmvOffset + D->Layout.ColmvSize, D->MinAddress, VPD_LABEL_SURFACE,
                        &D->Surf[I], "surface") == 0) {
      goto Fail;
    }
    /* 每号一块同尺寸的表面与 colmv；向量只把已经解过的表面列进 RefPicList，因此表里每项
       都标成 colmv 有效。 */
    D->Surfaces[I].LumaGpu = (uint32_t)D->Surf[I].Gpu;
    D->Surfaces[I].ColmvGpu = (uint32_t)(D->Surf[I].Gpu + D->ColmvOffset);
    D->Surfaces[I].Stride = D->Stride;
    D->Surfaces[I].HeightAligned = D->HeightAligned;
    D->Surfaces[I].BitDepth = D->BitDepth;
    D->Surfaces[I].ColmvValid = 1u;
  }

  memset (&Cf, 0, sizeof (Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;                      /* GPU 可访问：作业完成由视频上下文信号这条栅栏 */
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2 (&Cf);
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL)) {
    Info ("hevc: %s: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X cpu=%p",
          Seg->Name, NtStr (Nt), (unsigned)Cf.hSyncObject, (void *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress);
    goto Fail;
  }
  D->hFence = Cf.hSyncObject;
  D->FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;

  if (vcodec_hevc_priv_init (D->Priv.Cpu, (uint32_t)D->Priv.Bytes, &He) != VCODEC_HEVC_OK) {
    Info ("hevc: %s: vcodec_hevc_priv_init refused %s = %u (%s)", Seg->Name, (He.Field != NULL) ? He.Field : "?",
          He.Value, vcodec_hevc_reason_name (He.Code));
    goto Fail;
  }

  Info ("hevc: %s: stream va=0x%llX size=%llu; private table va=0x%llX size=%llu (CABAC at 0, SPS/PPS at %u, "
        "reference sets at %u, scaling at %u); row buffer va=0x%llX size=%llu", Seg->Name,
        (unsigned long long)D->Stream.Gpu, (unsigned long long)D->Stream.Bytes,
        (unsigned long long)D->Priv.Gpu, (unsigned long long)D->Priv.Bytes,
        (unsigned)VCODEC_HEVC_PRIV_SPSPPS_OFFSET, (unsigned)VCODEC_HEVC_PRIV_RPS_OFFSET,
        (unsigned)VCODEC_HEVC_PRIV_SCALING_OFFSET, (unsigned long long)D->Rcb.Gpu,
        (unsigned long long)D->Rcb.Bytes);
  for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
    Info ("hevc: %s: surface[%u] luma va=0x%llX colmv va=0x%llX; data size %llu, colmv offset %llu, colmv size %llu",
          Seg->Name, I, (unsigned long long)D->Surf[I].Gpu, (unsigned long long)D->Surfaces[I].ColmvGpu,
          (unsigned long long)D->Layout.SurfaceSize, (unsigned long long)D->ColmvOffset,
          (unsigned long long)D->Layout.ColmvSize);
  }
  Info ("hevc: %s: vcodec_hevc_priv_init wrote the CABAC table and cleared the other three sections; each block is "
        "resident (D3DKMTMakeResident) and its first and guard page are mapped in the GPU page table (0xE02 PT_WALK)",
        Seg->Name);
  return 1;

Fail:
  VpdhDecDestroy (A, D);
  return 0;
}

/*
 * 一帧的准备一半：取 DXVA 两结构 → 拷码流 → 当前输出面填 VPD_FILL_BYTE → vcodec_hevc_build 出
 * 写表与私有表三段（补零码流）。写表经 Table 交给调用方保存：两核组准备完两个上下文的全部帧之后
 * 连续提交，先手的每一遍重复提交同一份写表。本一半不提交、不信号栅栏，也不读 0xE08。A 只是为了让
 * 准备与提交的调用形状相同，本一半不用它。
 * 返回 1 = 写好了，可以交给 VpdhFrameSend；0 = 这一帧没有准备（码流越界、表面号越界或库拒绝），
 * 读数留在 Res 里，VpdhFrameSend 与 VpdhFrameComplete 都不再调用。
 */
static inline int
VpdhFramePrep (APP *A, VPDH_DEC *D, const VDVH_FRAME *F, VPDH_RESULT *Res, RKG_VID_SUB_PRIV *Table)
{
  DXVA_PicParams_HEVC                Pic;
  DXVA_Qmatrix_HEVC                  Qm;
  VCODEC_HEVC_BUILD_IN               Bi;
  VCODEC_HEVC_ERROR                  He;
  VPD_FRAME_RESULT                  *R = &Res->R;
  uint32_t                           Curr;
  uint32_t                           I;

  (void)A;
  memset (Res, 0, sizeof (*Res));
  R->GuardOk = 1;
  R->E08Ok = 1;
  memset (&Pic, 0, sizeof (Pic));
  memcpy (&Pic, F->PicParams, sizeof (Pic));
  memset (&Qm, 0, sizeof (Qm));
  if (F->Qmatrix != NULL) {
    memcpy (&Qm, F->Qmatrix, sizeof (Qm));
  }
  if ((F->Bytes == 0u) || (F->Bytes > D->Stream.Bytes)) {
    snprintf (Res->EarlyText, sizeof (Res->EarlyText),
              "the frame has %llu byte(s), the stream block holds %llu", (unsigned long long)F->Bytes,
              (unsigned long long)D->Stream.Bytes);
    Res->EarlyWhy = Res->EarlyText;
    Info ("hevc: %s", Res->EarlyText);
    return 0;
  }

  /* 表面号先核范围：库直接用 In->Surfaces[Curr]，越界的号得到 0 地址，作业会以页错误或
     拒绝结束，报不出是哪一帧的哪个号。这里写一条带读数的说明并不提交这一帧。 */
  Curr = (uint32_t)Pic.CurrPic.Index7Bits;
  R->SurfaceIndex = Curr;
  R->SurfaceIndexOk = (Curr < VPDH_SURFACE_POOL) ? 1 : 0;
  if (R->SurfaceIndexOk == 0) {
    snprintf (Res->EarlyText, sizeof (Res->EarlyText),
              "CurrPic.Index7Bits %u is outside 0..%u (the surface pool holds %u); the frame was not submitted",
              Curr, (unsigned)(VPDH_SURFACE_POOL - 1u), (unsigned)VPDH_SURFACE_POOL);
    Res->EarlyWhy = Res->EarlyText;
    Info ("hevc: %s", Res->EarlyText);
    return 0;
  }
  memset (D->Stream.Cpu, 0, (size_t)D->Stream.Bytes);
  memcpy (D->Stream.Cpu, F->Data, F->Bytes);
  VpdGuardFill (&D->Stream);

  /* 当前输出面先填 VPD_FILL_BYTE；它不能同时是这一帧的参考，否则只填不报会把参考面写坏 */
  {
    int IsRef = 0;

    for (I = 0u; I < VCODEC_HEVC_REF_LIST_COUNT; I++) {
      if ((HphePicEntryValid (Pic.RefPicList[I].bPicEntry) != 0) && (Pic.RefPicList[I].Index7Bits == Curr)) {
        IsRef = 1;
      }
    }
    if (IsRef != 0) {
      Info ("hevc: surface[%u] is the current frame and also in RefPicList; it was not filled with 0x%02X",
            Curr, (unsigned)VPD_FILL_BYTE);
    } else {
      memset (D->Surf[Curr].Cpu, VPD_FILL_BYTE, (size_t)D->Layout.SurfaceSize);
    }
  }

  memset (&Bi, 0, sizeof (Bi));
  Bi.Pic = &Pic;
  Bi.Qm = (F->Qmatrix != NULL) ? &Qm : NULL;
  Bi.Slices = F->Slices;
  Bi.SliceCount = F->SliceCount;
  Bi.StreamGpu = (uint32_t)D->Stream.Gpu;
  Bi.StreamCpu = (uint8_t *)D->Stream.Cpu;
  Bi.StreamLength = (uint32_t)F->Bytes;
  Bi.StreamCapacity = (uint32_t)D->Stream.Bytes;
  Bi.Surfaces = D->Surfaces;
  Bi.OutputStride = D->Stride;
  Bi.OutputHeight = D->HeightAligned;
  Bi.PrivGpu = (uint32_t)D->Priv.Gpu;
  Bi.PrivCpu = (uint8_t *)D->Priv.Cpu;
  Bi.RcbGpu = (uint32_t)D->Rcb.Gpu;
  Bi.ResvStart = D->ResvStart;
  Bi.ResvSize = D->ResvSize;
  Bi.TimeoutThreshold = 0u;
  if (vcodec_hevc_build (&Bi, Table, &Res->Bo, &He) != VCODEC_HEVC_OK) {
    R->BuildCode = He.Code;
    R->Field = He.Field;
    R->FieldValue = He.Value;
    Info ("hevc: vcodec_hevc_build refused %s = %u (%s)", (He.Field != NULL) ? He.Field : "?", He.Value,
          vcodec_hevc_reason_name (He.Code));
    return 0;
  }
  R->Entries = Table->Count;
  R->AddrEntries = 0u;
  for (I = 0u; I < Table->Count; I++) {
    if ((Table->Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      R->AddrEntries++;
    }
  }
  if (Res->Bo.MissingRefs != 0u) {
    Info ("hevc: the library filled the missing reference(s) of mask 0x%04X with the error reference", Res->Bo.MissingRefs);
  }
  return 1;
}

/*
 * 一帧的提交一半：提交准备好的写表 → 把监视栅栏信号到下一个值。
 * 返回 1 = 提交成功、栅栏已排入；0 = 提交失败（读数留在 Res 里；系统已把设备置为出错时置 A->DeviceLost）。
 * VpdhFrameComplete 在返回 0 时不再做任何事。
 */
static inline int
VpdhFrameSend (APP *A, VPDH_DEC *D, const RKG_VID_SUB_PRIV *Table, VPDH_RESULT *Res)
{
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  VPD_FRAME_RESULT                  *R = &Res->R;
  NTSTATUS                           Nt;
  NTSTATUS                           SigNt;
  UINT                               PrivSize = 0u;

  Nt = VidSubmit (A, Table, VP_CMD_BYTES, &PrivSize);
  R->SubmitNt = Nt;
  R->SubmitOk = (Nt == 0) ? 1 : 0;
  if (R->SubmitOk == 0) {
    Info ("hevc: the submission returned %s%s; the write table has %u entries and %u of them are addresses",
          NtStr (Nt), VpdNtMeaning (Nt), R->Entries, R->AddrEntries);
    if (Nt == VPD_NT_GPU_EXCEPTION) {
      A->DeviceLost = 1;                 /* 下一段开始之前重建设备（VpSegmentDevice） */
    }
    return 0;
  }

  D->FenceValue++;
  R->FenceValue = D->FenceValue;
  memset (&Sg, 0, sizeof (Sg));
  Sg.hContext = A->hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &D->hFence;
  Sg.MonitoredFenceValueArray = &R->FenceValue;
  SigNt = D3DKMTSignalSynchronizationObjectFromGpu (&Sg);
  R->SignalNt = SigNt;
  if (SigNt != 0) {
    Info ("hevc: D3DKMTSignalSynchronizationObjectFromGpu(fence %llu) failed: nt=%s",
          (unsigned long long)R->FenceValue, NtStr (SigNt));
  }
  return 1;
}

/*
 * 一帧的提交一半：准备（取 DXVA 两结构、拷码流、出写表）→ 按帧读 0xE08 → 提交 → 信号栅栏。
 * PerFrameCounters 为 1 时照现有的 -hevc 组在提交之前读一次 0xE08 并把本步的日志段清零；为 0 时
 * 这两件都不做（两核组）。返回 1 = 提交成功、栅栏已排入；0 = 这一帧没有提交（码流越界、表面号
 * 越界、库拒绝或提交失败），读数留在 Res 里。VpdhFrameComplete 在返回 0 时不再做任何事。
 */
static inline int
VpdhFrameBegin (APP *A, VPDH_DEC *D, const VDVH_FRAME *F, VPDH_RESULT *Res, int PerFrameCounters)
{
  RKG_VID_SUB_PRIV Sp;
  NTSTATUS         E08Nt = 0;
  int32_t          E08Status = 0;
  VPD_FRAME_RESULT *R = &Res->R;

  if (VpdhFramePrep (A, D, F, Res, &Sp) == 0) {
    return 0;
  }

  if (PerFrameCounters != 0) {
    if (VideoState (A, &R->Before, &E08Nt, &E08Status) == 0) {
      R->E08Ok = 0;
      R->E08Stage = "before the submission";
      R->E08Nt = E08Nt;
      R->E08Status = E08Status;
      Info ("hevc: Escape 0xE08 VIDEO_STATE is not readable before the submission: nt=%s status=0x%08lX; the job "
            "counters cannot be compared", NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
    }
    A->StepLen = 0u;
    A->Step[0] = '\0';
  }
  return VpdhFrameSend (A, D, &Sp, Res);
}

/*
 * 一帧的完成一半：等 CPU 上的栅栏 → 读日志、读 0xE08 → 找完成行 → 判作业计数 → 查护栏 →
 * 读回当前表面算 CRC32。PerFrameCounters 为 0 时（两核组）0xE08、完成行与 VpdStateOk 三件都不做，
 * R->StateOk 置 1，只判栅栏、护栏与输出（输出由调用方按参照比）。
 * 返回 1 = 栅栏到点、护栏未变，且按帧时作业计数与 0x380 的读数符合；0 = 至少一条不满足，或提交
 * 一半没有提交成功。
 */
static inline int
VpdhFrameComplete (APP *A, VPDH_DEC *D, const VDVH_FRAME *F, VPDH_RESULT *Res, int PerFrameCounters)
{
  VPD_FRAME_RESULT *R = &Res->R;
  NTSTATUS          E08Nt = 0;
  int32_t           E08Status = 0;
  uint32_t          I;
  int               OkCore;

  (void)F;
  if (R->SubmitOk == 0) {
    return 0;
  }
  R->FenceOk = VpdFenceWait (A, D->hFence, R->FenceValue, &R->FenceMs);
  if (PerFrameCounters != 0) {
    (void)StepRead (A);
    if (VideoState (A, &R->After, &E08Nt, &E08Status) == 0) {
      R->E08Ok = 0;
      if (R->E08Stage == NULL) {
        R->E08Stage = "after the submission";
        R->E08Nt = E08Nt;
        R->E08Status = E08Status;
      }
      Info ("hevc: Escape 0xE08 VIDEO_STATE is not readable after the submission: nt=%s status=0x%08lX; the job "
            "counters cannot be judged", NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
    }
    R->Last = R->After.Last;
    VpdJobLine (A, R);
    R->StateOk = VpdStateOk (R);
  } else {
    R->StateOk = 1;
  }

  R->GuardOk = VpdGuardCheck (&D->Stream, "stream", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->Priv, "private table", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->Rcb, "row buffer", 0xFFFFFFFFu, R);
  for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
    R->GuardOk = R->GuardOk & VpdGuardCheck (&D->Surf[I], "surface", I, R);
  }

  if (R->SurfaceIndexOk != 0) {
    R->Crc32 = VpdhSurfaceCrc (D, R->SurfaceIndex);
  }

  OkCore = R->FenceOk && R->StateOk && R->GuardOk;
  return OkCore;
}

/* 一帧：两半依次调用、按帧判计数。现有的 -hevc 组走这一份；两核组用上面两半，标志为 0。 */
static inline int
VpdhFrame (APP *A, VPDH_DEC *D, const VDVH_FRAME *F, VPDH_RESULT *Res)
{
  (void)VpdhFrameBegin (A, D, F, Res, 1);
  return VpdhFrameComplete (A, D, F, Res, 1);
}

/*
 * 一帧并判：调两半，显示帧把读回的 CRC32 与向量头里的参照比，隐藏帧不比输出，其余
 * 四条照判，打一行 TEST 与几行 INFO。FAIL 行写哪条不符与读数：库拒绝写字段名与取值，提交
 * 失败写 nt 与条数，栅栏失败写栅栏值与毫秒数，状态失败写 fail、timeout 与 Last，输出失败
 * 写两个 CRC，护栏失败写块名、序号与字节。输出比对失败时另写几行 diag 诊断（只作判读，
 * 不参与判据），-save 给了目录时把该帧写成 NV12 或 P010。First 非 0（每段的第一帧）时
 * 不论成败再写一行 16 行对齐高度之下的读数。栅栏或状态失败之后等驱动的复位完成一行
 * （VpdAfterDeviceFailure），下一帧不落在复位进行中的那一段里。
 */
static inline void
VpdhFrameTest (APP *A, VPDH_DEC *D, const VDVH_FRAME *F, const char *Name, int First)
{
  VPDH_RESULT      Res;
  VPD_FRAME_RESULT R;
  VPD_FRAME_RESULT R2;
  char             Why[512];
  int              Ok;
  int              OutputOk;
  int              HaveCrc;

  memset (&Res, 0, sizeof (Res));
  (void)VpdhFrameBegin (A, D, F, &Res, 1);
  (void)VpdhFrameComplete (A, D, F, &Res, 1);
  R = Res.R;
  HaveCrc = (F->Display != 0u) ? 1 : 0;
  OutputOk = 1;                       /* 隐藏帧不比输出；显示帧在下面比 CRC32 */
  if (HaveCrc != 0) {
    OutputOk = ((R.SurfaceIndexOk != 0) && (R.Crc32 == F->Crc32)) ? 1 : 0;
  }
  R.HaveExpectedCrc = HaveCrc;
  R.ExpectedCrc = F->Crc32;
  R.HaveCrcCheck = HaveCrc;
  R.OutputOk = OutputOk;
  R2 = R;
  Ok = ((R.BuildCode == 0u) && (Res.EarlyWhy == NULL) && R.SubmitOk && R.FenceOk && R.StateOk && OutputOk &&
        R.GuardOk) ? 1 : 0;

  Why[0] = '\0';
  if (Res.EarlyWhy != NULL) {
    snprintf (Why, sizeof (Why), "%s", Res.EarlyWhy);
  } else if (R.BuildCode != 0u) {
    snprintf (Why, sizeof (Why), "library refused %s = %u (%s)", (R.Field != NULL) ? R.Field : "?", R.FieldValue,
              vcodec_hevc_reason_name (R.BuildCode));
  } else if (R.SubmitOk == 0) {
    snprintf (Why, sizeof (Why), "submit returned %s (entries %u, addresses %u)%s", NtStr (R.SubmitNt),
              R2.Entries, R2.AddrEntries, VpdNtMeaning (R.SubmitNt));
  } else if (R.FenceOk == 0) {
    snprintf (Why, sizeof (Why), "fence %llu not reached within %u ms (signal nt=%s, wait after %lu ms)",
              (unsigned long long)R2.FenceValue, VPD_FRAME_MS, NtStr (R2.SignalNt), (unsigned long)R2.FenceMs);
  } else if (R.StateOk == 0) {
    if (R2.E08Ok == 0) {
      snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE is not readable %s: nt=%s status=0x%08lX; the job "
                "counters cannot be judged", (R2.E08Stage != NULL) ? R2.E08Stage : "", NtStr (R2.E08Nt),
                (unsigned long)(ULONG)R2.E08Status);
    } else {
      snprintf (Why, sizeof (Why), "state: fail %u->%u, timeout %u->%u, last=0x%08X (want bit2 set and bits "
                "3,4,5,7 clear)%s", R2.Before.Fail, R2.After.Fail, R2.Before.Timeout, R2.After.Timeout, R2.Last,
                (R2.JobNotExecuted != 0) ? "; the driver did not execute this frame (its completion line says "
                "\"not executed\": it was submitted while the video engine was being reset)" : "");
    }
  } else if (OutputOk == 0) {
    if (R2.SurfaceIndexOk == 0) {
      snprintf (Why, sizeof (Why), "surface index %u out of range (the pool holds %u)", R2.SurfaceIndex,
                (unsigned)VPDH_SURFACE_POOL);
    } else {
      snprintf (Why, sizeof (Why), "output crc 0x%08X differs from the expected 0x%08X (stride %u, aligned "
                "height %u, bit depth %u)", R2.Crc32, R2.ExpectedCrc, D->Stride, D->HeightAligned, D->BitDepth);
    }
  } else if (R.GuardOk == 0) {
    if (R2.GuardBlock != NULL) {
      if (R2.GuardIndex != 0xFFFFFFFFu) {
        snprintf (Why, sizeof (Why), "the guard page of %s %u changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardIndex, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      } else {
        snprintf (Why, sizeof (Why), "the guard page of %s changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      }
    } else {
      snprintf (Why, sizeof (Why), "a guard page changed, but the failing block was not recorded");
    }
  }
  Test (Name, Ok, Why);
  if ((Res.EarlyWhy == NULL) && (R.BuildCode == 0u)) {
    Info ("%s: entries=%u addresses=%u; pps_id=%u; st_ref_set=%d; lt_ref_sets=%u; ref_rps_idx=%u; missing_refs=0x%04X; "
          "slices=%u", Name, R2.Entries, R2.AddrEntries, Res.Bo.PpsId,
          (Res.Bo.StWritten == VCODEC_HEVC_RPS_NO_INDEX) ? -1 : (int)Res.Bo.StWritten, Res.Bo.LtWritten,
          Res.Bo.RefRpsIdx, Res.Bo.MissingRefs, Res.Bo.SliceCount);
  }
  Info ("%s: stream va=0x%llX size=%llu; private table va=0x%llX size=%llu; row buffer va=0x%llX size=%llu; "
        "surface pool %u", Name, (unsigned long long)D->Stream.Gpu, (unsigned long long)D->Stream.Bytes,
        (unsigned long long)D->Priv.Gpu, (unsigned long long)D->Priv.Bytes, (unsigned long long)D->Rcb.Gpu,
        (unsigned long long)D->Rcb.Bytes, (unsigned)VPDH_SURFACE_POOL);
  if (R2.SurfaceIndexOk != 0) {
    Info ("%s: surface[%u] luma va=0x%llX colmv va=0x%llX; stride %u aligned height %u bit depth %u; crc 0x%08X",
          Name, R2.SurfaceIndex, (unsigned long long)D->Surf[R2.SurfaceIndex].Gpu,
          (unsigned long long)D->Surfaces[R2.SurfaceIndex].ColmvGpu, D->Stride, D->HeightAligned, D->BitDepth,
          R2.Crc32);
  }
  Info ("%s: fence %llu in %lu ms; state fail %u->%u timeout %u->%u last=0x%08X%s%s", Name,
        (unsigned long long)R2.FenceValue, (unsigned long)R2.FenceMs, R2.Before.Fail, R2.After.Fail,
        R2.Before.Timeout, R2.After.Timeout, R2.Last, (R2.E08Ok != 0) ? "" : " (0xE08 not read)",
        VpJobNote (R2.JobFound, R2.JobSearched));
  if (R2.JobFound != 0) {
    Info ("%s: log: job done (%s) in %llu us%s%s", Name, R2.JobVerdict, R2.JobUs,
          (R2.JobNotExecuted != 0) ? ", not executed" : "", R2.JobDecoder);
  }
  if ((R.BuildCode == 0u) && (R.SubmitOk != 0) && (R.FenceOk != 0) && (R.SurfaceIndexOk != 0) &&
      (R.OutputOk == 0)) {
    DXVA_PicParams_HEVC Pic;

    memcpy (&Pic, F->PicParams, sizeof (Pic));
    VpdhOutputDiag (D, &Pic, R.SurfaceIndex, (uint32_t)F->Bytes, F->Slices, F->SliceCount, Name);
  }
  if ((R.OutputOk == 0) && (R.SurfaceIndexOk != 0) && (A->SaveDir[0] != '\0')) {
    (void)VpdhSaveSurface (A, D, R.SurfaceIndex, Name);
  }
  if (First != 0) {
    VpdhDiagRowsLine (D, R.SurfaceIndexOk, R.SurfaceIndex, Name);
  }
  if ((R.BuildCode == 0u) && (R.SubmitOk != 0) && ((R.FenceOk == 0) || (R.StateOk == 0))) {
    VpdAfterDeviceFailure (A, Name);
  }
}

/* ---- -file：由文件建的段 ---------------------------------------------------------------------------------------- */

/* 一张解码序图像落在哪一块表面上、可见区是编码图像里的哪一块：撞出时按它哈希。Have 为
   0 表示这一张没有提交成功（表面号越界、库拒绝、提交失败），撞出时仍占一个输出序号。
   Sub 是子段号，决定从哪一份解码缓冲读表面；Rect 是这一张的一致性窗口裁剪矩形。 */
typedef struct {
  uint32_t Surface;
  uint32_t Sub;
  VDC_RECT Rect;
  uint32_t BitDepth;
  int      Have;
} VPDH_FILE_PIC;

/* 一段的结论。Hash 同时算逐帧与整段的 MD5；Verdict 按输出次序与 -md5 的清单对照（没有
   清单时只数输出帧）；FirstBad 是第一张不符的输出帧（从 0 计），Why 是第一处失败的原因。 */
typedef struct {
  VDC_HASH          Hash;
  VDC_VERDICT       Verdict;
  const VDC_EXPECT *Expect;
  const char       *Name;
  VPDH_FILE_PIC    *Pic;      /* 解码序的表面落点，项数由调用方给 */
  uint32_t          PicCount;
  uint32_t          FirstBad;
  int               Stop;     /* 这一帧被拒（进库之前放弃、库拒绝）：这一段余下的帧不提交 */
  char              Why[512];
} VPDH_FILE_RUN;

/* 一段的开始：整段 MD5 上下文清成初值，对照按参照的有无起步。 */
static inline void
VpdhFileBegin (VPDH_FILE_RUN *Run, const VDC_EXPECT *Expect, const char *Name, VPDH_FILE_PIC *Pic,
               uint32_t PicCount)
{
  memset (Run, 0, sizeof (*Run));
  Run->Expect   = Expect;
  Run->Name     = Name;
  Run->Pic      = Pic;
  Run->PicCount = PicCount;
  Run->FirstBad = VDC_NO_INDEX;
  VdcHashInit (&Run->Hash);
  VdcVerdictBegin (&Run->Verdict, Expect);
}

/* 一项的失败记进这一段的结论：只在第一处写原因。 */
static inline void
VpdhFileFail (VPDH_FILE_RUN *Run, uint32_t OutIndex, const char *Why)
{
  if (Run->FirstBad == VDC_NO_INDEX) {
    Run->FirstBad = OutIndex;
    snprintf (Run->Why, sizeof (Run->Why), "%s", (Why != NULL) ? Why : "the frame failed");
  }
}

/* 一项没有算出摘要（这一张没有提交成功、表面号越界）时仍按输出次序占一个序号：有清单时
   按不符记，没有清单时只数输出帧。 */
static inline void
VpdhFileNoDigest (VPDH_FILE_RUN *Run)
{
  Run->Verdict.OutputFrames++;
  if ((Run->Expect != NULL) && (Run->Expect->HasList != 0)) {
    Run->Verdict.FramesMatch = 0;
    if (Run->Verdict.FirstBad == VDC_NO_INDEX) {
      Run->Verdict.FirstBad = Run->Verdict.OutputFrames - 1u;
    }
  }
}

/* 一张撞出的图像在表面上的 I420 视图：亮度在表面起点，色度在 ChromaOffset，行距与亮度
   相同；8 位是 NV12（U、V 交错），10 位是 RK 紧凑 10 位（值不左移）。宽高与起点取这一张
   自己的裁剪矩形（一致性窗口之内），子段之间可以不同。 */
static inline void
VpdhFileView (const VPDH_DEC *D, const VPDH_FILE_PIC *P, VDC_FRAME *F)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[P->Surface].Cpu;
  VDC_FRAME      Whole;

  Whole.Luma   = Base;
  Whole.Chroma = Base + (size_t)D->Layout.ChromaOffset;
  Whole.Stride = D->Stride;
  Whole.Width  = D->Width;
  Whole.Height = D->Height;
  Whole.Layout = (P->BitDepth == VCODEC_HEVC_BIT_DEPTH_10) ? VDC_LAYOUT_RK10 : VDC_LAYOUT_NV12;
  VdcFrameCrop (&Whole, &P->Rect, F);
}

/* 一张解码序图像交出表面之后记下它的落点与裁剪矩形，撞出时按它读回。没有提交成功的帧不记。 */
static inline void
VpdhFileRecord (VPDH_FILE_RUN *Run, uint32_t Decode, uint32_t Surface, uint32_t Sub,
                const VDC_RECT *Rect, uint32_t BitDepth)
{
  if ((Run->Pic == NULL) || (Decode >= Run->PicCount)) {
    return;
  }
  Run->Pic[Decode].Surface  = Surface;
  Run->Pic[Decode].Sub      = Sub;
  Run->Pic[Decode].Rect     = *Rect;
  Run->Pic[Decode].BitDepth = BitDepth;
  Run->Pic[Decode].Have     = 1;
}

/* 一个输出帧的摘要与清单同序号的一项对照。返回 1 = 相符或没有清单；不符时把说明写进 Why。 */
static inline int
VpdhFileCompare (const VPDH_FILE_RUN *Run, uint32_t Index, const char *Hex, char *Why, size_t Cap)
{
  if ((Run->Expect == NULL) || (Run->Expect->HasList == 0)) {
    return 1;
  }
  if (Index >= Run->Expect->Count) {
    snprintf (Why, Cap, "output frame %u has md5 %s, the -md5 list holds %u line(s)", (unsigned)Index, Hex,
              (unsigned)Run->Expect->Count);
    return 0;
  }
  if (strcmp (Hex, Run->Expect->Entries[Index].Hex) != 0) {
    snprintf (Why, Cap, "output md5 %s differs from the expected %s", Hex, Run->Expect->Entries[Index].Hex);
    return 0;
  }
  return 1;
}

/* 一帧在 -file 路径上的结果类别（与一致性测试的 VCF_* 分开：本文件不依赖建段的头）。
   LibCode 出参是库的拒绝码，由调用方按能力之外的分类表定性。 */
#define VPDH_FILE_PASS     0u  /* 四条判据全过 */
#define VPDH_FILE_EARLY    1u  /* 进库之前就放弃（码流装不下、表面号越界） */
#define VPDH_FILE_LIB      2u  /* 库拒绝了这一帧 */
#define VPDH_FILE_CRITERIA 3u  /* 提交、栅栏、作业计数或护栏页不符 */

/*
 * 一帧并判（-file）：提交这一张图像、记下表面落点，判四条判据（库的写表、提交返回、栅栏
 * 与作业计数、护栏页）并写一行 TEST 与读数行。输出比对在撞出时由 VpdhFileEmit 做，因此
 * 这里不比 CRC32。First 非 0 时是这一段的第一帧（另写 16 行对齐的读数）。
 * 返回 VPDH_FILE_*；原因写进 Why（调用方在定稿 CONF 的 reason= 时补上这一帧的解码序号），
 * 也写进那一行 TEST，并记在 Run 的第一处失败里。进库之前放弃与库拒绝的帧把 Run->Stop 置 1：
 * 这一段余下的帧不再提交。
 */
static inline uint32_t
VpdhFileFrameTest (APP *A, VPDH_DEC *D, const VDVH_FRAME *F, const char *Name, VPDH_FILE_RUN *Run,
                   uint32_t Decode, uint32_t Sub, const VDC_RECT *Rect, uint32_t BitDepth,
                   int First, uint32_t *LibCode, char *Why, size_t Cap)
{
  VPDH_RESULT      Res;
  VPD_FRAME_RESULT R;
  VPD_FRAME_RESULT R2;
  uint32_t         Rc;

  if (LibCode != NULL) {
    *LibCode = 0u;
  }
  memset (&Res, 0, sizeof (Res));
  (void)VpdhFrameBegin (A, D, F, &Res, 1);
  (void)VpdhFrameComplete (A, D, F, &Res, 1);
  R  = Res.R;
  R2 = R;

  Why[0] = '\0';
  if (Res.EarlyWhy != NULL) {
    snprintf (Why, Cap, "%s", Res.EarlyWhy);
    Rc = VPDH_FILE_EARLY;
    Run->Stop = 1;
  } else if (R.BuildCode != 0u) {
    snprintf (Why, Cap, "library refused %s = %u (%s)", (R.Field != NULL) ? R.Field : "?", R.FieldValue,
              vcodec_hevc_reason_name (R.BuildCode));
    Rc = VPDH_FILE_LIB;
    if (LibCode != NULL) {
      *LibCode = R.BuildCode;
    }
    Run->Stop = 1;   /* 这一张没解：余下的帧多半引用它，继续只会产生连锁失败 */
  } else if (R.SubmitOk == 0) {
    snprintf (Why, Cap, "submit returned %s (entries %u, addresses %u)%s", NtStr (R.SubmitNt),
              R2.Entries, R2.AddrEntries, VpdNtMeaning (R.SubmitNt));
    Rc = VPDH_FILE_CRITERIA;
  } else if (R.FenceOk == 0) {
    snprintf (Why, Cap, "fence %llu not reached within %u ms (signal nt=%s, wait after %lu ms)",
              (unsigned long long)R2.FenceValue, VPD_FRAME_MS, NtStr (R2.SignalNt), (unsigned long)R2.FenceMs);
    Rc = VPDH_FILE_CRITERIA;
  } else if (R.StateOk == 0) {
    if (R2.E08Ok == 0) {
      snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE is not readable %s: nt=%s status=0x%08lX; the job "
                "counters cannot be judged", (R2.E08Stage != NULL) ? R2.E08Stage : "", NtStr (R2.E08Nt),
                (unsigned long)(ULONG)R2.E08Status);
    } else {
      snprintf (Why, Cap, "state: fail %u->%u, timeout %u->%u, last=0x%08X (want bit2 set and bits "
                "3,4,5,7 clear)%s", R2.Before.Fail, R2.After.Fail, R2.Before.Timeout, R2.After.Timeout, R2.Last,
                (R2.JobNotExecuted != 0) ? "; the driver did not execute this frame (its completion line says "
                "\"not executed\": it was submitted while the video engine was being reset)" : "");
    }
    Rc = VPDH_FILE_CRITERIA;
  } else if (R.GuardOk == 0) {
    if (R2.GuardBlock != NULL) {
      if (R2.GuardIndex != 0xFFFFFFFFu) {
        snprintf (Why, Cap, "the guard page of %s %u changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardIndex, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      } else {
        snprintf (Why, Cap, "the guard page of %s changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      }
    } else {
      snprintf (Why, Cap, "a guard page changed, but the failing block was not recorded");
    }
    Rc = VPDH_FILE_CRITERIA;
  } else {
    Rc = VPDH_FILE_PASS;
  }
  Test (Name, (Rc == VPDH_FILE_PASS) ? 1 : 0, Why);
  if (Rc != VPDH_FILE_PASS) {
    VpdhFileFail (Run, Run->Verdict.OutputFrames, Why);
  }
  if ((Res.EarlyWhy == NULL) && (R.BuildCode == 0u)) {
    Info ("%s: entries=%u addresses=%u; pps_id=%u; st_ref_set=%d; lt_ref_sets=%u; ref_rps_idx=%u; missing_refs=0x%04X; "
          "slices=%u", Name, R2.Entries, R2.AddrEntries, Res.Bo.PpsId,
          (Res.Bo.StWritten == VCODEC_HEVC_RPS_NO_INDEX) ? -1 : (int)Res.Bo.StWritten, Res.Bo.LtWritten,
          Res.Bo.RefRpsIdx, Res.Bo.MissingRefs, Res.Bo.SliceCount);
  }
  if (R2.SurfaceIndexOk != 0) {
    Info ("%s: decode index %u surface[%u] sub-segment %u; visible %ux%u at (%u, %u), bit depth %u; stride %u aligned height %u",
          Name, (unsigned)Decode, R2.SurfaceIndex, (unsigned)Sub, (unsigned)Rect->Width,
          (unsigned)Rect->Height, (unsigned)Rect->Left, (unsigned)Rect->Top, (unsigned)BitDepth,
          D->Stride, D->HeightAligned);
  }
  Info ("%s: fence %llu in %lu ms; state fail %u->%u timeout %u->%u last=0x%08X%s%s", Name,
        (unsigned long long)R2.FenceValue, (unsigned long)R2.FenceMs, R2.Before.Fail, R2.After.Fail,
        R2.Before.Timeout, R2.After.Timeout, R2.Last, (R2.E08Ok != 0) ? "" : " (0xE08 not read)",
        VpJobNote (R2.JobFound, R2.JobSearched));
  if (R2.JobFound != 0) {
    Info ("%s: log: job done (%s) in %llu us%s%s", Name, R2.JobVerdict, R2.JobUs,
          (R2.JobNotExecuted != 0) ? ", not executed" : "", R2.JobDecoder);
  }
  /* 这一张的表面留给撞出时读：进了库就记下，不论作业是否完整（不完整的帧撞出时照样占一个
     输出序号，摘要按表面当时的内容算，定性已经由上面记过一次失败）。 */
  if ((R.BuildCode == 0u) && (Res.EarlyWhy == NULL) && (R.SubmitOk != 0) && (R.SurfaceIndexOk != 0)) {
    VpdhFileRecord (Run, Decode, R.SurfaceIndex, Sub, Rect, BitDepth);
  }
  if (First != 0) {
    VpdhDiagRowsLine (D, R.SurfaceIndexOk, R.SurfaceIndex, Name);
  }
  if ((Res.EarlyWhy == NULL) && (R.BuildCode == 0u) && (R.SubmitOk != 0) &&
      ((R.FenceOk == 0) || (R.StateOk == 0))) {
    VpdAfterDeviceFailure (A, Name);
  }
  return Rc;
}

/*
 * 撞出的图像逐个哈希：按输出次序送进逐帧与整段两个上下文、与 -md5 的清单对照，写一行
 * INFO；不符时写一行 TEST 与两平面读数的诊断，给了 -save 的目录时把那块表面写成文件。
 * Emit 是这一撞出的解码序号表（C.5.2.4 的次序），Decs 是各子段的解码缓冲。
 * 这一张没有表面（没有提交成功）时仍占一个输出序号。
 */
static inline void
VpdhFileEmit (APP *A, VPDH_FILE_RUN *Run, VPDH_DEC *Decs, uint32_t DecCount, const uint32_t *Emit,
              uint32_t EmitCount)
{
  uint32_t I;

  for (I = 0u; I < EmitCount; I++) {
    uint32_t  Decode   = Emit[I];
    uint32_t  OutIndex = Run->Verdict.OutputFrames;
    char      Name[160];
    char      Hex[VPA_MD5_HEX_BYTES];
    char      Why[640];
    uint8_t   Digest[VPA_MD5_DIGEST_BYTES];
    VDC_FRAME View;
    VPDH_DEC *D;
    int       Ok = 1;

    snprintf (Name, sizeof (Name), "%s-out%u", Run->Name, (unsigned)OutIndex);
    if ((Decode >= Run->PicCount) || (Run->Pic[Decode].Have == 0)) {
      snprintf (Why, sizeof (Why), "output frame %u is decode index %u, which has no surface: the frame was not "
                "submitted", (unsigned)OutIndex, (unsigned)Decode);
      Test (Name, 0, Why);
      VpdhFileNoDigest (Run);
      VpdhFileFail (Run, OutIndex, Why);
      continue;
    }
    if (Run->Pic[Decode].Sub >= DecCount) {
      snprintf (Why, sizeof (Why), "output frame %u is decode index %u of sub-segment %u, but only %u sub-segment(s) "
                "have a decode buffer", (unsigned)OutIndex, (unsigned)Decode, (unsigned)Run->Pic[Decode].Sub,
                (unsigned)DecCount);
      Test (Name, 0, Why);
      VpdhFileNoDigest (Run);
      VpdhFileFail (Run, OutIndex, Why);
      continue;
    }
    D = &Decs[Run->Pic[Decode].Sub];
    VpdhFileView (D, &Run->Pic[Decode], &View);
    VdcHashFrame (&Run->Hash, &View, Digest);
    VpaMd5Hex (Digest, Hex);
    Ok = VpdhFileCompare (Run, OutIndex, Hex, Why, sizeof (Why));
    VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
    if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
      Info ("%s: conf: output frame %u equals expected frame %u", Run->Name, (unsigned)OutIndex,
            (unsigned)Run->Verdict.FirstBadInWhole);
    }
    Info ("%s: output frame %u: decode index %u surface[%u], output md5 %s%s%s", Name, (unsigned)OutIndex,
          (unsigned)Decode, (unsigned)Run->Pic[Decode].Surface, Hex, (Ok != 0) ? "" : ": ",
          (Ok != 0) ? "" : Why);
    if (Ok == 0) {
      Test (Name, 0, Why);
      Info ("%s: diag: surface[%u] plane crc y=0x%08X uv=0x%08X; rows still at the fill byte 0x%02X: y %u/%u, "
            "uv %u/%u", Name, (unsigned)Run->Pic[Decode].Surface, VpdhPlaneCrc (D, Run->Pic[Decode].Surface, 0u),
            VpdhPlaneCrc (D, Run->Pic[Decode].Surface, 1u), VPD_FILL_BYTE,
            VpdhFillRows (D, Run->Pic[Decode].Surface, 0u), VpdhPlaneRows (D, 0u),
            VpdhFillRows (D, Run->Pic[Decode].Surface, 1u), VpdhPlaneRows (D, 1u));
      if (A->SaveDir[0] != '\0') {
        (void)VpdhSaveSurfaceRect (A, D, Run->Pic[Decode].Surface, &Run->Pic[Decode].Rect, Name);
      }
      VpdhFileFail (Run, OutIndex, Why);
    }
  }
}

/* 一段收尾：整段上下文收尾，并按整段 MD5 判整段摘要一项。 */
static inline void
VpdhFileEnd (VPDH_FILE_RUN *Run, uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  VdcHashStreamFinal (&Run->Hash, Digest);
  VdcVerdictEnd (&Run->Verdict, Run->Expect, Digest);
}

/* ---- -dump：固定假地址、不碰 GPU -------------------------------------------------------------------------------- */

/* 一帧的片段数上限：与 D3D11 视频接口的片控制缓冲同档（600 与 CTB 数取小）。 */
#define VPDH_DUMP_SLICES 600u

/* 一段在假地址上的排法：码流、私有表、行缓冲各一段，表面池每块一段（数据区之后按
   128 字节对齐放 colmv）。地址从 0x20000000 起，每块之间按 4 KiB 对齐。 */
typedef struct {
  uint64_t           StreamGpu;
  uint64_t           PrivGpu;
  uint64_t           RcbGpu;
  uint32_t           LumaGpu[VPDH_SURFACE_POOL];
  uint32_t           ColmvGpu[VPDH_SURFACE_POOL];
  VCODEC_HEVC_LAYOUT Layout;
  uint32_t           Stride;
  uint32_t           HeightAligned;
  uint32_t           BitDepth;
  uint32_t           Width;          /* 可见尺寸（SPS 裁剪窗口之内） */
  uint32_t           Height;
  uint32_t           CodedWidth;
  uint32_t           CodedHeight;
  uint32_t           CtbSize;
} VPDH_DUMP;

/* -dump 的一段在 -c 数据文件里的一帧：库成功出表之后存下 DXVA 两结构、码流、私有表
   三段、整张写表与出参，段的循环结束之后按数组写出。 */
typedef struct {
  DXVA_PicParams_HEVC   Pic;
  DXVA_Qmatrix_HEVC     Qm;
  uint32_t              QmPresent;
  const uint8_t        *Stream;      /* 这一帧的码流字节，库的单测重建码流缓冲用 */
  uint32_t              Bytes;
  DXVA_Slice_HEVC_Short Slices[VPDH_DUMP_SLICES];
  uint32_t              SliceCount;
  uint8_t               SpsPps[VCODEC_HEVC_PRIV_SPSPPS_SIZE];
  uint8_t               Rps[VCODEC_HEVC_PRIV_RPS_SIZE];
  uint8_t               Scaling[VCODEC_HEVC_PRIV_SCALING_SIZE];
  uint8_t               Table[RKG_VID_SUB_PRIV_SIZE];
  VCODEC_HEVC_BUILD_OUT Out;
  uint32_t              FrameNo;
} VPDH_DUMP_FRAME;

/* 按库的布局给这一段分配假地址。返回 1 = 成功，越出 0xFFE00000 时失败。 */
static inline int
VpdhDumpBlocks (const VDVH_SEGMENT *Seg, VPDH_DUMP *B, uint32_t *MaxStreamOut)
{
  VCODEC_LAYOUT_ERROR Le;
  uint64_t            Cursor = VP_DUMP_BASE;
  uint64_t            ColmvOff;
  uint32_t            MaxStream = 0u;
  uint32_t            I;

  memset (B, 0, sizeof (*B));
  B->Width = Seg->Width;
  B->Height = Seg->Height;
  B->BitDepth = Seg->BitDepth;
  B->CodedWidth = Seg->CodedWidth;
  B->CodedHeight = Seg->CodedHeight;
  B->CtbSize = (Seg->CtbLog2 < 32u) ? (1u << Seg->CtbLog2) : 0u;
  B->Stride = VpdhStride (Seg->CodedWidth, B->BitDepth);
  B->HeightAligned = VpdhHeightAligned (Seg->CodedHeight);
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (Seg->Frames[I].Bytes > MaxStream) {
      MaxStream = (uint32_t)Seg->Frames[I].Bytes;
    }
  }
  *MaxStreamOut = MaxStream;
  if (vcodec_hevc_layout (Seg->CodedWidth, Seg->CodedHeight, B->BitDepth, B->CtbSize, B->Stride,
                          B->HeightAligned, MaxStream, &B->Layout, &Le) != VCODEC_HEVC_LAYOUT_OK) {
    Info ("dump: %s: the library refused the buffer layout: %s = %u (%s)", Seg->Name,
          (Le.Field != NULL) ? Le.Field : "?", Le.Value, vcodec_hevc_layout_reason_name (Le.Code));
    return 0;
  }
  B->StreamGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.StreamSize, VPD_PAGE_BYTES);
  B->PrivGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.Priv.Size, VPD_PAGE_BYTES);
  B->RcbGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.RcbSize, VPD_PAGE_BYTES);
  ColmvOff = VpAlignUp (B->Layout.SurfaceSize, VPD_SURFACE_ALIGN);
  for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
    B->LumaGpu[I] = (uint32_t)Cursor;
    B->ColmvGpu[I] = (uint32_t)(Cursor + ColmvOff);
    Cursor += VpAlignUp (ColmvOff + B->Layout.ColmvSize, VPD_PAGE_BYTES);
  }
  if (Cursor >= VPD_TOP_ADDRESS) {
    Info ("dump: %s: the fake addresses run past 0xFFE00000", Seg->Name);
    return 0;
  }
  return 1;
}

/* 段名转 C 标识符：'-' 换 '_'，其余原样（段名只有小写字母、数字与 '-'）。 */
static inline void
VpdhDumpCTag (const char *Name, char *Out, size_t Cap)
{
  size_t I;

  for (I = 0u; (I + 1u < Cap) && (Name[I] != '\0'); I++) {
    Out[I] = (Name[I] == '-') ? '_' : Name[I];
  }
  Out[I] = '\0';
}

/* 一段字节的 CRC32：打印私有表三段的读数用，与单测的整表 CRC 同口径。 */
static inline uint32_t
VpdhCrcRegion (const uint8_t *Data, size_t Bytes)
{
  return VpdCrcUpdate (0xFFFFFFFFu, Data, Bytes) ^ 0xFFFFFFFFu;
}

/* 把这一段的地址、各块大小与每帧的 DXVA、码流、私有表三段、写表与出参写成 C 数组。
   数组以段名加前缀命名，字节按每行 16 个写出；测试按 sizeof 重组成结构。 */
static inline void
VpdhDumpWriteC (FILE *C, const VDVH_SEGMENT *Seg, const VPDH_DUMP *B,
                const VPDH_DUMP_FRAME *Fr, uint32_t FrameCount)
{
  char     CTag[64];
  uint32_t MaxSlices = 1u;
  uint32_t I;
  uint32_t J;

  VpdhDumpCTag (Seg->Name, CTag, sizeof (CTag));
  for (I = 0u; I < FrameCount; I++) {
    if (Fr[I].SliceCount > MaxSlices) {
      MaxSlices = Fr[I].SliceCount;
    }
  }
  fprintf (C, "\n/* %s：%ux%u 可见、%ux%u 编码，CTB %u，位深 %u，%u 帧，地址从 0x%llX 起；每帧的码流长度见 "
              "stream_bytes。 */\n", Seg->Name, Seg->Width, Seg->Height, Seg->CodedWidth, Seg->CodedHeight,
           B->CtbSize, B->BitDepth, FrameCount, (unsigned long long)VP_DUMP_BASE);
  fprintf (C, "static const uint32_t k_dump_%s_stream_gpu = 0x%08Xu;\n", CTag, (unsigned)B->StreamGpu);
  fprintf (C, "static const uint32_t k_dump_%s_priv_gpu = 0x%08Xu;\n", CTag, (unsigned)B->PrivGpu);
  fprintf (C, "static const uint32_t k_dump_%s_rcb_gpu = 0x%08Xu;\n", CTag, (unsigned)B->RcbGpu);
  fprintf (C, "static const uint32_t k_dump_%s_stride = %uu;\n", CTag, B->Stride);
  fprintf (C, "static const uint32_t k_dump_%s_height_aligned = %uu;\n", CTag, B->HeightAligned);
  fprintf (C, "static const uint32_t k_dump_%s_bit_depth = %uu;\n", CTag, B->BitDepth);
  fprintf (C, "static const uint32_t k_dump_%s_width = %uu;\n", CTag, B->Width);
  fprintf (C, "static const uint32_t k_dump_%s_height = %uu;\n", CTag, B->Height);
  fprintf (C, "static const uint32_t k_dump_%s_coded_width = %uu;\n", CTag, B->CodedWidth);
  fprintf (C, "static const uint32_t k_dump_%s_coded_height = %uu;\n", CTag, B->CodedHeight);
  fprintf (C, "static const uint32_t k_dump_%s_ctb_size = %uu;\n", CTag, B->CtbSize);
  fprintf (C, "static const uint32_t k_dump_%s_surface_count = %uu;\n", CTag, (unsigned)VPDH_SURFACE_POOL);
  fprintf (C, "static const uint32_t k_dump_%s_luma_gpu[%uu] = {", CTag, (unsigned)VPDH_SURFACE_POOL);
  for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
    fprintf (C, " 0x%08Xu%s", B->LumaGpu[I], (I + 1u == VPDH_SURFACE_POOL) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_colmv_gpu[%uu] = {", CTag, (unsigned)VPDH_SURFACE_POOL);
  for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
    fprintf (C, " 0x%08Xu%s", B->ColmvGpu[I], (I + 1u == VPDH_SURFACE_POOL) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_stream_size = %uu;\n", CTag, (unsigned)B->Layout.StreamSize);
  fprintf (C, "static const uint32_t k_dump_%s_priv_size = %uu;\n", CTag, (unsigned)B->Layout.Priv.Size);
  fprintf (C, "static const uint32_t k_dump_%s_rcb_size = %uu;\n", CTag, (unsigned)B->Layout.RcbSize);
  fprintf (C, "static const uint32_t k_dump_%s_surface_size = %uu;\n", CTag, (unsigned)B->Layout.SurfaceSize);
  fprintf (C, "static const uint32_t k_dump_%s_colmv_size = %uu;\n", CTag, (unsigned)B->Layout.ColmvSize);
  fprintf (C, "static const uint32_t k_dump_%s_stream_bytes[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Bytes, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");

  /* 每帧的原始码流：stream_off 的第 i 项是第 i 帧在 stream_data 里的起点、第 FrameCount 项
     是总长（帧数加一项）；库的单测要原始字节才能重建码流缓冲。 */
  fprintf (C, "\nstatic const uint32_t k_dump_%s_stream_off[] = {", CTag);
  {
    uint32_t Off = 0u;

    for (I = 0u; I <= FrameCount; I++) {
      fprintf (C, " %uu%s", Off, (I == FrameCount) ? " };\n" : ",");
      if (I < FrameCount) {
        Off += Fr[I].Bytes;
      }
    }
  }
  fprintf (C, "\nstatic const uint8_t k_dump_%s_stream_data[] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, Fr[I].Stream, Fr[I].Bytes, "  ");
    if (I + 1u < FrameCount) {
      fprintf (C, "  ,\n");
    }
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint8_t k_dump_%s_pic[][sizeof (DXVA_PicParams_HEVC)] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, (const uint8_t *)&Fr[I].Pic, sizeof (Fr[I].Pic), "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint8_t k_dump_%s_qm[][sizeof (DXVA_Qmatrix_HEVC)] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, (const uint8_t *)&Fr[I].Qm, sizeof (Fr[I].Qm), "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");
  fprintf (C, "static const uint32_t k_dump_%s_qm_present[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].QmPresent, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");

  fprintf (C, "static const uint32_t k_dump_%s_slice_count[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].SliceCount, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");

  fprintf (C, "\nstatic const uint8_t k_dump_%s_slices[][%u][sizeof (DXVA_Slice_HEVC_Short)] = {\n", CTag, MaxSlices);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    for (J = 0u; J < Fr[I].SliceCount; J++) {
      fprintf (C, "    { /* slice %u */\n", J);
      VpCBytes (C, (const uint8_t *)&Fr[I].Slices[J], sizeof (Fr[I].Slices[J]), "      ");
      fprintf (C, "    },\n");
    }
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  /* 私有表的三段：每帧库写进去的字节。CABAC 表由 vcodec_hevc_priv_init 写一次，不随帧
     改变，这里不重复。 */
  fprintf (C, "\nstatic const uint8_t k_dump_%s_spspps[][VCODEC_HEVC_PRIV_SPSPPS_SIZE] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, Fr[I].SpsPps, VCODEC_HEVC_PRIV_SPSPPS_SIZE, "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");
  fprintf (C, "\nstatic const uint8_t k_dump_%s_rps[][VCODEC_HEVC_PRIV_RPS_SIZE] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, Fr[I].Rps, VCODEC_HEVC_PRIV_RPS_SIZE, "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");
  fprintf (C, "\nstatic const uint8_t k_dump_%s_scaling[][VCODEC_HEVC_SCL_SIZE] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, Fr[I].Scaling, VCODEC_HEVC_SCL_SIZE, "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint8_t k_dump_%s_table[][RKG_VID_SUB_PRIV_SIZE] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, Fr[I].Table, RKG_VID_SUB_PRIV_SIZE, "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint32_t k_dump_%s_out_pps_id[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.PpsId, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_st_written[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.StWritten, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_lt_written[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.LtWritten, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_lt_index[][%uu] = {\n", CTag, (unsigned)VCODEC_HEVC_RPS_LT_ENTRIES);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */", Fr[I].FrameNo);
    for (J = 0u; J < VCODEC_HEVC_RPS_LT_ENTRIES; J++) {
      fprintf (C, " %uu%s", Fr[I].Out.LtIndex[J],
               (J + 1u == VCODEC_HEVC_RPS_LT_ENTRIES) ? " },\n" : ",");
    }
  }
  fprintf (C, "};\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_ref_rps_idx[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.RefRpsIdx, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_missing_refs[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " 0x%Xu%s", Fr[I].Out.MissingRefs, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_slice_count[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.SliceCount, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
}

/* -dump -c 的 HEVC 数据文件路径：与 -c 给的 H.264 数据文件同目录，固定名
   vcodec_hevc_vectors_data.h。-c 没给目录成分时落在当前目录。 */
static inline void
VpdhDumpDataPath (const char *DumpFile, char *Out, size_t Cap)
{
  const char *Slash = NULL;
  const char *P;
  size_t      I;

  for (P = DumpFile; *P != '\0'; P++) {
    if ((*P == '\\') || (*P == '/')) {
      Slash = P;
    }
  }
  I = 0u;
  if ((Slash != NULL) && (Slash != DumpFile)) {
    I = (size_t)(Slash - DumpFile) + 1u;
  }
  snprintf (Out, Cap, "%.*svcodec_hevc_vectors_data.h", (int)I, DumpFile);
}

static inline int VpdhDumpSegment (const VDVH_SEGMENT *Seg, FILE *C, int Mem);

/* -dump -c 的 HEVC 部分：打开数据文件（与 -c 的文件同目录的 vcodec_hevc_vectors_data.h），
   写文件头与三段；C 为空时只打印。返回 1 = 全部成功。 */
static inline int
VpdhDumpOpen (APP *A)
{
  FILE    *C = NULL;
  char     Path[520];
  uint32_t S;
  int      Ok = 1;

  if (A->DumpFile[0] != '\0') {
    VpdhDumpDataPath (A->DumpFile, Path, sizeof (Path));
    C = fopen (Path, "wb");
    if (C == NULL) {
      Info ("dump: cannot open %s for writing", Path);
      return 0;
    }
    /* 生成命令写固定形式（与向量头同一写法）：不把调用给的路径抄进头文件，换机器、换工作树
       或加 -mem 时头文件内容不变。 */
    fprintf (C, "/*\n"
                " * Copyright © 2026 Meari\n"
                " * SPDX-License-Identifier: MIT\n"
                " */\n\n"
                "/*\n"
                " * 由 vdecprobe -dump -c 生成，不要手改；原样覆盖 mesa 树的\n"
                " * src/rockchip/vcodec/vcodec_hevc_vectors_data.h（vcodec_hevc_vectors_test.c 按这些数组\n"
                " * 重建同一份输入，再逐帧与库的输出核对）。\n"
                " * 生成命令：mesa\\tests\\out\\x64\\vdecprobe.exe -dump -c <vcodec_h264_vectors_data.h>\n"
                " * 向量：本机两家硬件 HEVC 编码器出的 hevc-main-320x240、hevc-main-1280x720 与\n"
                " * hevc-main10-320x240；写表由 vcodec_hevc 出表，头的 magic 与版本是\n"
                " * RKG_VID_SUB_PRIV_MAGIC 与 RKG_VID_SUB_PRIV_VERSION。地址从 0x%llX 起，每块之间按\n"
                " * 4 KiB 对齐。数组按段名加前缀命名（k_dump_<段名>_*），以字节写出，测试按 sizeof\n"
                " * 重组成结构，不依赖编译器的字段次序。每帧一行，帧号在注释里；每帧带\n"
                " * DXVA_PicParams_HEVC 与 DXVA_Qmatrix_HEVC（qm 恒写出，qm_present 说明这一帧有没有\n"
                " * 量化矩阵）、这一帧的码流字节（stream_data 按提交顺序首尾相接，起点在 stream_off）、\n"
                " * 帧长（stream_bytes）、片控制（slices 与 slice_count）、私有表三段（spspps、rps、\n"
                " * scaling）、整张写表（table）与库的出参（out_*）。\n"
                " */\n\n"
                "#ifndef VCODEC_HEVC_VECTORS_DATA_H\n"
                "#define VCODEC_HEVC_VECTORS_DATA_H\n\n"
                "#include <stdint.h>\n"
                "#include <windows.h>\n"
                "#include <dxva.h>\n"
                "#include <rk3588gpu_wddm.h>\n"
                "#include <vcodec_hevc.h>\n\n", (unsigned long long)VP_DUMP_BASE);
  }
  for (S = 0u; S < VDVH_SEGMENT_COUNT; S++) {
    if (VpdhDumpSegment (&k_vdvh_segments[S], C, A->DumpMem) == 0) {
      Ok = 0;
    }
  }
  if (C != NULL) {
    fprintf (C, "#endif /* VCODEC_HEVC_VECTORS_DATA_H */\n");
    if (fclose (C) != 0) {
      Info ("dump: writing %s failed", Path);
      Ok = 0;
    } else if (Ok != 0) {
      Info ("dump: the HEVC data file was written to %s", Path);
    }
  }
  return Ok;
}

/* -dump 的一段：假地址上调用库出写表，打印每帧的 DXVA 两结构、片表、私有表三段与写表；
   C 非 NULL 时把这一段的输入与库的输出存进数据文件；Mem 非 0 时另写块图与三张私有表。
   返回 1 = 全部成功。不建设备、不提交。 */
static inline int
VpdhDumpSegment (const VDVH_SEGMENT *Seg, FILE *C, int Mem)
{
  VPDH_DUMP           B;
  VCODEC_HEVC_SURFACE Surfaces[VPDH_SURFACE_TABLE];
  VCODEC_HEVC_ERROR   He;
  VPDH_DUMP_FRAME    *Fr = NULL;
  uint32_t            FrameCount = 0u;
  uint8_t            *StreamCpu;
  uint8_t            *PrivCpu;
  char                Name[96];
  uint32_t            MaxStream = 0u;
  uint32_t            I;
  uint32_t            J;
  uint32_t            AddrCount;
  int                 Ok = 1;

  snprintf (Name, sizeof (Name), "%s", Seg->Name);
  if (VpdhDumpBlocks (Seg, &B, &MaxStream) == 0) {
    for (I = 0u; I < Seg->FrameCount; I++) {
      char T[128];

      snprintf (T, sizeof (T), "dump-%s-%u", Name, I);
      Test (T, 0, "the fake addresses or the buffer layout do not fit (see the INFO lines above)");
    }
    return 0;
  }
  StreamCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.StreamSize);
  PrivCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.Priv.Size);
  if ((StreamCpu == NULL) || (PrivCpu == NULL)) {
    Info ("dump: %s: calloc failed for the stream or the private table", Name);
    free (StreamCpu);
    free (PrivCpu);
    for (I = 0u; I < Seg->FrameCount; I++) {
      char T[128];

      snprintf (T, sizeof (T), "dump-%s-%u", Name, I);
      Test (T, 0, "calloc failed for the dump buffers");
    }
    return 0;
  }
  memset (Surfaces, 0, sizeof (Surfaces));
  for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
    Surfaces[I].LumaGpu = B.LumaGpu[I];
    Surfaces[I].ColmvGpu = B.ColmvGpu[I];
    Surfaces[I].Stride = B.Stride;
    Surfaces[I].HeightAligned = B.HeightAligned;
    Surfaces[I].BitDepth = B.BitDepth;
    Surfaces[I].ColmvValid = 1u;
  }
  if (vcodec_hevc_priv_init (PrivCpu, (uint32_t)B.Layout.Priv.Size, &He) != VCODEC_HEVC_OK) {
    Info ("dump: %s: vcodec_hevc_priv_init refused %s = %u (%s)", Name, (He.Field != NULL) ? He.Field : "?",
          He.Value, vcodec_hevc_reason_name (He.Code));
    free (StreamCpu);
    free (PrivCpu);
    for (I = 0u; I < Seg->FrameCount; I++) {
      char T[128];

      snprintf (T, sizeof (T), "dump-%s-%u", Name, I);
      Test (T, 0, "vcodec_hevc_priv_init failed (see the INFO lines above)");
    }
    return 0;
  }
  Info ("dump: %s: %u frame(s), %ux%u visible %ux%u coded, CTB %u, bit depth %u; fake addresses from 0x%llX: "
        "stream 0x%llX, private table 0x%llX (CABAC at 0, SPS/PPS at %u, reference sets at %u, scaling at %u), "
        "row buffer 0x%llX, surfaces from 0x%08X (colmv at +%llu)", Name, Seg->FrameCount, Seg->Width, Seg->Height,
        Seg->CodedWidth, Seg->CodedHeight, B.CtbSize, B.BitDepth, (unsigned long long)VP_DUMP_BASE,
        (unsigned long long)B.StreamGpu, (unsigned long long)B.PrivGpu, (unsigned)VCODEC_HEVC_PRIV_SPSPPS_OFFSET,
        (unsigned)VCODEC_HEVC_PRIV_RPS_OFFSET, (unsigned)VCODEC_HEVC_PRIV_SCALING_OFFSET,
        (unsigned long long)B.RcbGpu, B.LumaGpu[0],
        (unsigned long long)VpAlignUp (B.Layout.SurfaceSize, VPD_SURFACE_ALIGN));
  if (Mem != 0) {
    /* 块图：码流、私有表、行缓冲各一块，十七块表面各一块（亮度与色度之后是它自己的 colmv）。 */
    char     BlockName[32];
    uint64_t ColmvOff = VpAlignUp (B.Layout.SurfaceSize, VPD_SURFACE_ALIGN);

    VpMemMap (Name, "stream", B.StreamGpu, B.Layout.StreamSize);
    VpMemMap (Name, "priv", B.PrivGpu, B.Layout.Priv.Size);
    VpMemMap (Name, "rcb", B.RcbGpu, B.Layout.RcbSize);
    for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
      snprintf (BlockName, sizeof (BlockName), "surface[%u]", I);
      VpMemMap (Name, BlockName, B.LumaGpu[I], ColmvOff + B.Layout.ColmvSize);
    }
  }
  /* 每段第一帧的读数行（不论成败都写）：-dump 不解码，表面没有数据，写数为 0；板上由
     -hevc 组按真实解码后的表面读数（VpdhDiagRowsLine）。 */
  {
    uint32_t First = ((Seg->Height + 15u) / 16u) * 16u;
    uint32_t FirstUv = ((Seg->Height / 2u + 15u) / 16u) * 16u;
    uint32_t Yt = (First < B.HeightAligned) ? (B.HeightAligned - First) : 0u;
    uint32_t Ut = (FirstUv < (B.HeightAligned / 2u)) ? (B.HeightAligned / 2u - FirstUv) : 0u;

    Info ("dump: %s: frame 0: diag: rows written below the 16-row aligned height: y 0/%u, uv 0/%u "
          "(nothing is decoded here; the -hevc group reads the counts after a real decode)", Name, Yt, Ut);
  }
  if (C != NULL) {
    Fr = (VPDH_DUMP_FRAME *)calloc ((size_t)Seg->FrameCount, sizeof (VPDH_DUMP_FRAME));
    if (Fr == NULL) {
      Info ("dump: %s: calloc failed for the frame store of the data file", Name);
      Ok = 0;
    }
  }

  for (I = 0u; I < Seg->FrameCount; I++) {
    const VDVH_FRAME  *Vf = &Seg->Frames[I];
    VCODEC_HEVC_BUILD_IN Bi;
    RKG_VID_SUB_PRIV  Sp;
    VCODEC_HEVC_BUILD_OUT Bo;
    DXVA_PicParams_HEVC Pic;
    DXVA_Qmatrix_HEVC   Qm;
    char                T[128];

    snprintf (T, sizeof (T), "dump-%s-%u", Name, I);
    memset (&Pic, 0, sizeof (Pic));
    memcpy (&Pic, Vf->PicParams, sizeof (Pic));
    memset (&Qm, 0, sizeof (Qm));
    if (Vf->Qmatrix != NULL) {
      memcpy (&Qm, Vf->Qmatrix, sizeof (Qm));
    }
    memset (StreamCpu, 0, (size_t)B.Layout.StreamSize);
    memcpy (StreamCpu, Vf->Data, Vf->Bytes);
    memset (&Bi, 0, sizeof (Bi));
    memset (&Bo, 0, sizeof (Bo));
    memset (&Sp, 0, sizeof (Sp));
    Bi.Pic = &Pic;
    Bi.Qm = (Vf->Qmatrix != NULL) ? &Qm : NULL;
    Bi.Slices = Vf->Slices;
    Bi.SliceCount = Vf->SliceCount;
    Bi.StreamGpu = (uint32_t)B.StreamGpu;
    Bi.StreamCpu = StreamCpu;
    Bi.StreamLength = (uint32_t)Vf->Bytes;
    Bi.StreamCapacity = (uint32_t)B.Layout.StreamSize;
    Bi.Surfaces = Surfaces;
    Bi.OutputStride = B.Stride;
    Bi.OutputHeight = B.HeightAligned;
    Bi.PrivGpu = (uint32_t)B.PrivGpu;
    Bi.PrivCpu = PrivCpu;
    Bi.RcbGpu = (uint32_t)B.RcbGpu;
    Bi.ResvStart = VP_DUMP_RESV_START;
    Bi.ResvSize = VP_DUMP_RESV_SIZE;
    Bi.TimeoutThreshold = 0u;
    if (vcodec_hevc_build (&Bi, &Sp, &Bo, &He) != VCODEC_HEVC_OK) {
      char Why[512];

      snprintf (Why, sizeof (Why), "library refused %s = %u (%s)", (He.Field != NULL) ? He.Field : "?", He.Value,
                vcodec_hevc_reason_name (He.Code));
      Test (T, 0, Why);
      Ok = 0;
      continue;
    }
    AddrCount = 0u;
    for (J = 0u; J < Sp.Count; J++) {
      if ((Sp.Entry[J].Flags & RKG_VID_REG_F_IOVA) != 0u) {
        AddrCount++;
      }
    }
    if ((C != NULL) && (Fr != NULL)) {
      memcpy (&Fr[FrameCount].Pic, &Pic, sizeof (Pic));
      memcpy (&Fr[FrameCount].Qm, &Qm, sizeof (Qm));
      Fr[FrameCount].QmPresent = (Vf->Qmatrix != NULL) ? 1u : 0u;
      Fr[FrameCount].Stream = Vf->Data;
      Fr[FrameCount].Bytes = (uint32_t)Vf->Bytes;
      if (Vf->SliceCount <= VPDH_DUMP_SLICES) {
        memcpy (Fr[FrameCount].Slices, Vf->Slices, Vf->SliceCount * sizeof (Vf->Slices[0]));
        Fr[FrameCount].SliceCount = Vf->SliceCount;
      } else {
        Fr[FrameCount].SliceCount = 0u;   /* 超出一帧的上限时不进数据文件，TEST 行已判失败 */
        Ok = 0;
      }
      memcpy (Fr[FrameCount].SpsPps, PrivCpu + B.Layout.Priv.SpsPpsOffset, VCODEC_HEVC_PRIV_SPSPPS_SIZE);
      memcpy (Fr[FrameCount].Rps, PrivCpu + B.Layout.Priv.RpsOffset, VCODEC_HEVC_PRIV_RPS_SIZE);
      memcpy (Fr[FrameCount].Scaling, PrivCpu + B.Layout.Priv.ScalingOffset, VCODEC_HEVC_SCL_SIZE);
      memcpy (Fr[FrameCount].Table, &Sp, RKG_VID_SUB_PRIV_SIZE);
      Fr[FrameCount].Out = Bo;
      Fr[FrameCount].FrameNo = I;
      FrameCount++;
    }
    printf ("DUMP %s frame %u: %ux%u visible, %ux%u coded, CTB %u, bit depth %u, chroma %u, separate=%u; "
            "slices=%u; idr=%u irap=%u intra=%u\n", Name, I, Seg->Width, Seg->Height, Seg->CodedWidth,
            Seg->CodedHeight, B.CtbSize, B.BitDepth, (unsigned)Pic.chroma_format_idc,
            (unsigned)Pic.separate_colour_plane_flag, Vf->SliceCount, (unsigned)Pic.IdrPicFlag,
            (unsigned)Pic.IrapPicFlag, (unsigned)Pic.IntraPicFlag);
    printf ("DUMP %s frame %u: curr index=%u associated=%u; poc=%d; st_sets=%u lt_sps=%u; scaling=%u amp=%u sao=%u "
            "pcm=%u tiles=%u wpp=%u; qp=%d; dpb=%u min_cb_log2=%u diff_cb_log2=%u; rps_bits=%u delta_pocs=%u\n", Name,
            I, (unsigned)Pic.CurrPic.Index7Bits, (unsigned)Pic.CurrPic.AssociatedFlag,
            (int)Pic.CurrPicOrderCntVal, (unsigned)Pic.num_short_term_ref_pic_sets,
            (unsigned)Pic.num_long_term_ref_pics_sps, (unsigned)Pic.scaling_list_enabled_flag,
            (unsigned)Pic.amp_enabled_flag, (unsigned)Pic.sample_adaptive_offset_enabled_flag,
            (unsigned)Pic.pcm_enabled_flag, (unsigned)Pic.tiles_enabled_flag,
            (unsigned)Pic.entropy_coding_sync_enabled_flag, (int)Pic.init_qp_minus26,
            (unsigned)Pic.sps_max_dec_pic_buffering_minus1,
            (unsigned)Pic.log2_min_luma_coding_block_size_minus3,
            (unsigned)Pic.log2_diff_max_min_luma_coding_block_size,
            (unsigned)Pic.wNumBitsForShortTermRPSInSlice, (unsigned)Pic.ucNumDeltaPocsOfRefRpsIdx);
    for (J = 0u; J < VCODEC_HEVC_REF_LIST_COUNT; J++) {
      if (HphePicEntryValid (Pic.RefPicList[J].bPicEntry) != 0) {
        printf ("DUMP %s frame %u: ref[%u] index=%u long=%u poc=%d\n", Name, I, J,
                (unsigned)Pic.RefPicList[J].Index7Bits, (unsigned)Pic.RefPicList[J].AssociatedFlag,
                (int)Pic.PicOrderCntValList[J]);
      }
    }
    for (J = 0u; (Vf->Qmatrix != NULL) && (J < 6u); J++) {
      uint32_t K;

      printf ("DUMP %s frame %u: qmatrix 4x4[%u]=", Name, I, J);
      for (K = 0u; K < 16u; K++) {
        printf (" %u", (unsigned)Qm.ucScalingLists0[J][K]);
      }
      printf ("\n");
    }
    for (J = 0u; (Vf->Qmatrix != NULL) && (J < 6u); J++) {
      uint32_t K;

      printf ("DUMP %s frame %u: qmatrix 8x8[%u]=", Name, I, J);
      for (K = 0u; K < 64u; K++) {
        printf (" %u", (unsigned)Qm.ucScalingLists1[J][K]);
      }
      printf ("\n");
    }
    for (J = 0u; (Vf->Qmatrix != NULL) && (J < 6u); J++) {
      uint32_t K;

      printf ("DUMP %s frame %u: qmatrix 16x16[%u]=", Name, I, J);
      for (K = 0u; K < 64u; K++) {
        printf (" %u", (unsigned)Qm.ucScalingLists2[J][K]);
      }
      printf ("\n");
    }
    for (J = 0u; (Vf->Qmatrix != NULL) && (J < 2u); J++) {
      uint32_t K;

      printf ("DUMP %s frame %u: qmatrix 32x32[%u]=", Name, I, J);
      for (K = 0u; K < 64u; K++) {
        printf (" %u", (unsigned)Qm.ucScalingLists3[J][K]);
      }
      printf ("\n");
    }
    if (Vf->Qmatrix != NULL) {
      printf ("DUMP %s frame %u: qmatrix dc16=", Name, I);
      for (J = 0u; J < 6u; J++) {
        printf (" %u", (unsigned)Qm.ucScalingListDCCoefSizeID2[J]);
      }
      printf ("\nDUMP %s frame %u: qmatrix dc32=", Name, I);
      for (J = 0u; J < 2u; J++) {
        printf (" %u", (unsigned)Qm.ucScalingListDCCoefSizeID3[J]);
      }
      printf ("\n");
    }
    for (J = 0u; J < Vf->SliceCount; J++) {
      printf ("DUMP %s frame %u: slice[%u] offset=%u bytes=%u bad_chopping=%u\n", Name, I, J,
              (unsigned)Vf->Slices[J].BSNALunitDataLocation, (unsigned)Vf->Slices[J].SliceBytesInBuffer,
              (unsigned)Vf->Slices[J].wBadSliceChopping);
    }
    printf ("DUMP %s frame %u: entries=%u addresses=%u; pps_id=%u; st_ref_set=%d; lt_ref_sets=%u; ref_rps_idx=%u; "
            "missing_refs=0x%04X\n", Name, I, (unsigned)Sp.Count, AddrCount, Bo.PpsId,
            (Bo.StWritten == VCODEC_HEVC_RPS_NO_INDEX) ? -1 : (int)Bo.StWritten, Bo.LtWritten, Bo.RefRpsIdx,
            Bo.MissingRefs);
    for (J = 0u; J < Sp.Count; J++) {
      printf ("DUMP %s frame %u: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", Name, I, J,
              (unsigned)Sp.Entry[J].Reg, (unsigned)Sp.Entry[J].Flags, (unsigned)Sp.Entry[J].Value);
    }
    printf ("DUMP %s frame %u: priv spspps %u byte(s) crc=0x%08X; rps %u byte(s) crc=0x%08X; scaling %u byte(s) "
            "crc=0x%08X\n", Name, I, (unsigned)VCODEC_HEVC_PRIV_SPSPPS_SIZE,
            VpdhCrcRegion (PrivCpu + B.Layout.Priv.SpsPpsOffset, VCODEC_HEVC_PRIV_SPSPPS_SIZE),
            (unsigned)VCODEC_HEVC_PRIV_RPS_SIZE,
            VpdhCrcRegion (PrivCpu + B.Layout.Priv.RpsOffset, VCODEC_HEVC_PRIV_RPS_SIZE),
            (unsigned)VCODEC_HEVC_SCL_SIZE,
            VpdhCrcRegion (PrivCpu + B.Layout.Priv.ScalingOffset, VCODEC_HEVC_SCL_SIZE));
    if (Mem != 0) {
      /* 三张私有表各在自己的块内偏移处；地址寄存器取值非 0 的那张才写。 */
      uint32_t Value;

      Value = VpMemRegValue (&Sp, VP_MEM_REG_SPSPPS);
      if (Value != 0u) {
        VpMemTable (Name, I, "spspps", VP_MEM_REG_SPSPPS, Value - B.PrivGpu,
                    PrivCpu + B.Layout.Priv.SpsPpsOffset, VCODEC_HEVC_PRIV_SPSPPS_SIZE);
      }
      Value = VpMemRegValue (&Sp, VP_MEM_REG_RPS);
      if (Value != 0u) {
        VpMemTable (Name, I, "rps", VP_MEM_REG_RPS, Value - B.PrivGpu, PrivCpu + B.Layout.Priv.RpsOffset,
                    VCODEC_HEVC_PRIV_RPS_SIZE);
      }
      Value = VpMemRegValue (&Sp, VP_MEM_REG_SCALING);
      if (Value != 0u) {
        VpMemTable (Name, I, "scaling", VP_MEM_REG_SCALING, Value - B.PrivGpu,
                    PrivCpu + B.Layout.Priv.ScalingOffset, VCODEC_HEVC_SCL_SIZE);
      }
    }
    Test (T, 1, "");
  }
  if ((C != NULL) && (Fr != NULL)) {
    VpdhDumpWriteC (C, Seg, &B, Fr, FrameCount);
  }
  free (Fr);
  free (StreamCpu);
  free (PrivCpu);
  return Ok;
}

/* ---- -hevc 组 ---------------------------------------------------------------------------------------------------- */

/*
 * -hevc 组：三段向量逐段、逐帧。每段开始之前上一次提交回了 0xC01E0200 时重建设备
 * （VpSegmentDevice），拆掉旧缓冲重建一段的解码缓冲、重写私有表；段内的帧仍按原设备提交。
 * TEST 名是 "<段名>-<帧号>"（段名自带 hevc- 前缀）。
 */
static void
RunHevcGroup (APP *A)
{
  uint32_t S;

  for (S = 0u; S < VDVH_SEGMENT_COUNT; S++) {
    const VDVH_SEGMENT *Seg = &k_vdvh_segments[S];
    VPDH_DEC            D;
    char                Tag[96];
    uint32_t            F;
    int                 InitOk;

    snprintf (Tag, sizeof (Tag), "%s", Seg->Name);
    /* 各段第一帧的读数行在失败路径上也要有：先把可见尺寸与对齐高度放好，解码缓冲建不起来时
       仍能算出 16 行对齐高度之下的行数 */
    memset (&D, 0, sizeof (D));
    D.Width = Seg->Width;
    D.Height = Seg->Height;
    D.HeightAligned = VpdhHeightAligned (Seg->CodedHeight);
    if (VpSegmentDevice (A, Tag) == 0) {
      Info ("%s: the device could not be rebuilt", Tag);
      for (F = 0u; F < Seg->FrameCount; F++) {
        char Name[128];

        snprintf (Name, sizeof (Name), "%s-%u", Tag, F);
        Test (Name, 0, "the device was in error after an earlier frame and could not be rebuilt "
              "(see the INFO lines above)");
        if (F == 0u) {
          VpdhDiagRowsLine (&D, 0, 0u, Name);
        }
      }
      continue;
    }
    InitOk = VpdhDecInit (A, &D, Seg);
    if (InitOk == 0) {
      Info ("%s: the decode buffers could not be created", Tag);
      D.HeightAligned = VpdhHeightAligned (Seg->CodedHeight);   /* 建块失败时 VpdhDecInit 没有设它 */
      for (F = 0u; F < Seg->FrameCount; F++) {
        char Name[128];

        snprintf (Name, sizeof (Name), "%s-%u", Tag, F);
        Test (Name, 0, "the decode buffers could not be created (see the INFO lines above)");
        if (F == 0u) {
          VpdhDiagRowsLine (&D, 0, 0u, Name);
        }
      }
      continue;
    }
    for (F = 0u; F < Seg->FrameCount; F++) {
      char Name[128];

      snprintf (Name, sizeof (Name), "%s-%u", Tag, F);
      VpdhFrameTest (A, &D, &Seg->Frames[F], Name, (F == 0u) ? 1 : 0);
    }
    VpdhDecDestroy (A, &D);
  }
}

#endif /* VDECPROBE_HEVCDEC_H */
