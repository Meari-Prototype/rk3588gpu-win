/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_vp9dec.h：VP9 的提交路径与 -vp9 组。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件把一帧 VP9 的解码串起来。按段建解码缓冲：上下文块、段图块（两块的起点在同
 * 一块分配里）、行缓冲块、每帧块、码流块与十块的表面池（每块表面数据区之后按 128
 * 字节对齐放自己的 colmv），全部经 vdecprobe_dec.h 的 VpdBlockCreate，在建视频上下文
 * 之后映射、驻留、等分页栅栏，并用 0xE02 PT_WALK 核对第一页与护栏页（坑表第 1 行：
 * 只映射不驻留时第一个作业就在分配上出页错误），每块数据区之后一页 0xA5 护栏。建好
 * 之后 vcodec_vp9_ctx_init 在上下文块偏移 0 写缺省概率表，vcodec_vp9_state_init 与
 * Vpp9StateInit 把库与探针两份跨帧状态清成初值。
 *
 * 每帧：Vpp9FrameBuild 按解出的非压缩头填 DXVA 并轮换探针的参考槽，vcodec_vp9_build
 * 出写表、写差分表、清计数区并把码流补零到 align(帧长,16)+0x80，VidSubmit（现有
 * 64 KiB 命令缓冲），在视频上下文上把监视栅栏信号到下一个值并等 CPU 读到（5 秒），
 * 再读 Escape 0xE08 的作业计数，最后读回输出面按裁剪后的 Y 与 UV 平面依次算 CRC32，
 * 与向量头里的参照比。判据就是"真实码流的五条判据"：显示帧比 CRC32；隐藏帧不比输出，
 * 其余四条照判；show_existing_frame 的帧不提交，判据改为它所指参考槽的表面的 CRC 与
 * 参照相同（本版向量没有这种帧）。10 位的输出先把 RK 紧凑 10 位（每 4 像素 5 字节、
 * 样本按低位在前连续排、没有空隙）拆成 P010 的排法再算 CRC：参照 CRC 是对 MSVP9DEC 解出的 P010（16 位小端，
 * 样值 = 10 位值 << 6）算的，板上是硬件写紧凑 10 位，探针拆包时同样左移 6 位补成 P010
 * 的排法，两边口径一致；三段的第三段 vp9-conf-10bit-yuv420 是 profile 2，这条拆包路径
 * 是三条主路径之一。
 * 每次提交只放一帧：向量已按超帧拆好，每帧的字节里没有超帧索引（坑表第 4 行）。
 * -vp9 -load 先复用上述路径校验最大段，再按完整段持续提交；中间各遍不读输出、不读作业
 * 计数与日志、不查护栏也不逐帧打印，每帧仍建表并等自己的栅栏，最后仅核对该遍末帧的 CRC。
 *
 * 一次提交回了 STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE 时记下设备出错，下一段开始
 * 之前 VpSegmentDevice（vdecprobe.c）重建设备、上下文与命令缓冲；旧设备上的全部解码
 * 缓冲先拆掉再重建，重建之后 vcodec_vp9_ctx_init 重写缺省表、两份跨帧状态清成初值：
 * 帧上下文与段图跟着旧分配一起没了（坑表第 2 行）。
 *
 * 本文件不是纯逻辑，它调用 vdecprobe.c（含原位包含的 vdecprobe_kmt.h、vdecprobe_dump.h）与 vdecprobe_dec.h 里的公用函数与常量
 * （VpdBlockCreate、VpdFenceWait、VpdJobLine、VpdStateOk、VpdCrcUpdate、
 * VpdAfterDeviceFailure、VpdGuardCheck、VpdGuardFill、VpdReservation、VpSegmentDevice、
 * VidSubmit、VideoState、StepRead、Info、Test、VpCBytes、VP_CMD_BYTES 等），因此只能由
 * vdecprobe.c 在 vdecprobe_dec.h 与 VpSegmentDevice 之后包含；-vp9 组的参数解析与
 * 分派在 vdecprobe.c 里。诊断只写 INFO 不改判据：比对失败的帧照 H.264 的样式写出各
 * 平面的 CRC、仍是填充值的行数与参考槽的对照；每段第一帧不论成败另写一行 16 行对齐
 * 高度之下的读写数（提交前整块表面填 0xCD，非 0xCD 字节就是单元写的，它是输出纹理
 * 对齐高度选择的读数依据）；-save 给了目录时把比对失败的帧写成 NV12（10 位按 P010
 * 排法）。-file 给了一段磁盘上的 WebM 或 VP9 的 IVF 时，段由 vdecprobe_conffile.h 的
 * VcfBuildVp9 建（超帧拆好、帧头解过），解码初始化与每帧提交仍走本文件的路径；区别只在
 * 输出的比对：显示帧按 vdecprobe_conf.h 的 I420 口径算 MD5（8 位取其 NV12 排法、10 位取
 * RK 紧凑 10 位且值不左移），与 -md5 的逐帧清单、-md5all 的整段摘要对照，段末由
 * vdecprobe_filedec.h 的 RunVp9File 写一行 CONF。show_existing_frame 的帧不提交，哈希它所指的表面。-dump 的
 * VP9 部分也在本文件：假地址从 0x20000000 起按 4 KiB 排，不建设备、不提交，打印每帧的
 * DXVA 与写表（条数、地址条数与每一条）；-dump -c 另把三段的输入与库输出写成
 * vcodec_vp9_vectors_data.h（与 -c 给的文件同目录），每帧带 DXVA、帧长、码流字节、
 * 差分表、写表与库的出参，供电脑上的寄存器库单测逐字节重建（压缩头是布尔码流，
 * 重建库的输入要原始字节）。
 */

#ifndef VDECPROBE_VP9DEC_H
#define VDECPROBE_VP9DEC_H

#include "vcodec_vp9.h"            /* VP9 寄存器库：布局、缺省表、跨帧状态与写表入口 */
#include "vdecprobe_conf.h"        /* 文件建的段：I420 的 MD5 口径与逐帧、整段对照 */
#include "vdecprobe_vp9.h"         /* VP9 纯逻辑：超帧拆分、非压缩头解析与 DXVA 填写 */
#include "vdecprobe_vp9_vectors.h" /* libvpx 一致性码流解出的向量（k_vdv_vp9_segments） */

/* 分配私有数据的标签：与 vdecprobe_dec.h 的 VPD_LABEL_* 同一段（'VD'，只作诊断）。 */
#define VPD9_LABEL_CTX       0x56530006ull
#define VPD9_LABEL_SEGMAP    0x56530007ull
#define VPD9_LABEL_PERFRAME  0x56530008ull

/* 库的表面表按 Index7Bits 0～127 取，探针只填表面池的前 10 项。 */
#define VPD9_SURFACE_TABLE   128u

/* -mem：差分表的地址寄存器（写表里的字节偏移，reg160）。 */
#define VPD9_MEM_REG_DELTA   0x280u

/* 一段码流的解码缓冲。库的跨帧状态（VCODEC_VP9_STATE）与探针的参考槽状态
   （VPP9_STATE）都在这里，随这段的分配一起建、一起拆。 */
typedef struct {
  VPD_BLOCK            Stream;                 /* 码流块：整段最长的一帧加补零 */
  VPD_BLOCK            Ctx;                    /* 上下文块：缺省表加四个帧上下文 */
  VPD_BLOCK            SegMap;                 /* 段图块：两块轮换，基址给库 */
  VPD_BLOCK            Rcb;                    /* 行缓冲块 */
  VPD_BLOCK            PerFrame;               /* 每帧块：差分表加计数区（一次一帧在途，一块就够） */
  VPD_BLOCK            Surf[VPP9_MAX_SURFACES];/* 表面池：每块数据区之后是它自己的 colmv */
  VCODEC_VP9_SURFACE   Surfaces[VPD9_SURFACE_TABLE]; /* 库按 Index7Bits 取；只填前 10 项 */
  VCODEC_VP9_STATE     State;                  /* 库的跨帧状态：上下文有效位、帧号、段图轮换、上一帧信息 */
  VPP9_STATE           Vpp;                    /* 探针的跨帧状态：八个参考槽、两组 delta、段特性、上一帧显示与尺寸 */
  VCODEC_VP9_LAYOUT    Layout;                 /* 按段尺寸与最长一帧算出的布局 */
  uint32_t             Stride;                 /* 选定的行距（Vpd9Stride 的算式） */
  uint32_t             HeightAligned;          /* 选定的按 64 行对齐的高度 */
  uint32_t             BitDepth;               /* 8 或 10；段向量是 profile 2 时为 10 */
  uint32_t             Width;
  uint32_t             Height;
  uint64_t             ResvStart;
  uint64_t             ResvSize;
  UINT64               MinAddress;
  D3DKMT_HANDLE        hFence;                 /* 视频上下文上的监视栅栏，每帧信号到下一个值 */
  volatile UINT64     *FenceCpu;
  UINT64               FenceValue;
  const VDV_VP9_SEGMENT *Seg;                  /* 这段缓冲属于哪一段向量 */
  uint32_t             SegIndex;               /* 内置段的下标；文件建的段为 VDC_NO_INDEX */
  uint32_t             LayoutCode;             /* vcodec_vp9_layout 拒绝时的原因码，VCODEC_VP9_LAYOUT_OK 表示没有拒绝 */
  const char          *LayoutField;            /* 那次拒绝的字段名与取值 */
  uint32_t             LayoutValue;
} VPD9_DEC;

/* 一帧的输入。Dxva 是 Vpp9FrameBuild 填好的两个结构；码流由调用方给出，本文件把它
   拷进码流块（补零由 vcodec_vp9_build 写）。 */
typedef struct {
  const VPP9_DXVA *Dxva;
  const uint8_t   *StreamData;
  uint32_t         StreamBytes;
} VPD9_FRAME_IN;

/* 一帧的结果：设备侧的读数与五条判据（VPD_FRAME_RESULT）加上库的出参。 */
typedef struct {
  VPD_FRAME_RESULT     R;
  VCODEC_VP9_BUILD_OUT Bo;                     /* vcodec_vp9_build 成功时的出参；拒绝时为 0 */
  const char          *EarlyWhy;               /* 进库之前的失败（码流长度装不下）说明 */
} VPD9_RESULT;

/*
 * 行距与对齐高度（输出表面是本探针自己分配的，按 MPP 对 VP9 输出的取法选）：
 * 行距 = align(字节宽, 256) | 256（字节宽：8 位为宽，10 位为 ceil(宽 × 10 / 8)），
 * 对齐高度 = align(高, 64)。库核两者：行距是 16 的倍数且不小于 align(字节宽, 64)，
 * 对齐高度是 64 的倍数且不小于 align(高, 64)。
 */
static inline uint32_t
Vpd9Stride (uint32_t Width, uint32_t BitDepth)
{
  uint64_t ByteWidth = (BitDepth == VCODEC_VP9_BIT_DEPTH_10)
                           ? (((uint64_t)Width * 10u + 7u) / 8u)
                           : (uint64_t)Width;

  return (uint32_t)((((ByteWidth + 255u) / 256u) * 256u) | 256u);
}

static inline uint32_t
Vpd9HeightAligned (uint32_t Height)
{
  return (uint32_t)(((uint64_t)Height + 63u) / 64u * 64u);
}

/* 一段紧凑 10 位的行逐样本拆成 P010 的 16 位样值、按 16 位小端更新 CRC——参照 CRC 是对
   MSVP9DEC 解出的 P010 原始字节算的，这样拆两边口径一致。 */
static inline uint32_t
Vpd9CrcRow10 (uint32_t Crc, const uint8_t *Row, uint32_t Samples)
{
  uint32_t S;

  for (S = 0u; S < Samples; S++) {
    uint16_t V = Vpp9Sample10 (Row, S);
    uint8_t  B[2];

    B[0] = (uint8_t)(V & 0xFFu);
    B[1] = (uint8_t)(V >> 8);
    Crc = VpdCrcUpdate (Crc, B, 2u);
  }
  return Crc;
}

/* 一个表面的 CRC32：亮度平面的每一行与色度平面的每一行依次更新，只取裁剪后的
   尺寸（与生成向量时对裁剪后的 Y 与 UV 平面算的同一个算法）；10 位先拆成 P010。 */
static inline uint32_t
Vpd9SurfaceCrc (VPD9_DEC *D, uint32_t SurfaceIndex)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu;
  uint32_t       Crc = 0xFFFFFFFFu;
  uint32_t       Row;

  for (Row = 0u; Row < D->Height; Row++) {
    const uint8_t *P = Base + (size_t)Row * D->Stride;

    Crc = (D->BitDepth == VCODEC_VP9_BIT_DEPTH_10) ? Vpd9CrcRow10 (Crc, P, D->Width)
                                                   : VpdCrcUpdate (Crc, P, D->Width);
  }
  for (Row = 0u; Row < (D->Height / 2u); Row++) {
    const uint8_t *P = Base + (size_t)D->Layout.ChromaOffset + (size_t)Row * D->Stride;

    Crc = (D->BitDepth == VCODEC_VP9_BIT_DEPTH_10) ? Vpd9CrcRow10 (Crc, P, D->Width)
                                                   : VpdCrcUpdate (Crc, P, D->Width);
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* ---- 比对失败时的诊断（照 vdecprobe_dec.h 的 H.264 诊断，按 VP9 的表面布局取数） ---------------------------------- */

/* 平面 Plane（0 = 亮度，1 = 色度）裁剪后的 CRC32；10 位按紧凑 10 位拆成 P010 的字节算，与
   Vpd9SurfaceCrc 同一算法，只是每个平面各自从初值算起。 */
static inline uint32_t
Vpd9PlaneCrc (VPD9_DEC *D, uint32_t SurfaceIndex, uint32_t Plane)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu +
                        ((Plane == 0u) ? 0u : (size_t)D->Layout.ChromaOffset);
  uint32_t       Rows = (Plane == 0u) ? D->Height : (D->Height / 2u);
  uint32_t       Crc = 0xFFFFFFFFu;
  uint32_t       Row;

  for (Row = 0u; Row < Rows; Row++) {
    const uint8_t *P = Base + (size_t)Row * D->Stride;

    Crc = (D->BitDepth == VCODEC_VP9_BIT_DEPTH_10) ? Vpd9CrcRow10 (Crc, P, D->Width)
                                                   : VpdCrcUpdate (Crc, P, D->Width);
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* 一行里数据区（10 位为紧凑 10 位的字节宽）整段都还是填充值的字节数：全部是填充值时
   这一整行没有被单元写过。 */
static inline int
Vpd9RowIsFill (VPD9_DEC *D, const uint8_t *P)
{
  uint32_t Cols = D->Layout.ByteWidth;
  uint32_t Col;

  for (Col = 0u; (Col < Cols) && (P[Col] == VPD_FILL_BYTE); Col++) {
  }
  return (Col == Cols) ? 1 : 0;
}

/* 平面 Plane（0 = 亮度，1 = 色度）里整行仍是填充值的行数（按裁剪后的图像行数算）：
   等于行数说明单元没有写这一平面，部分行说明只写了一部分区域。 */
static inline uint32_t
Vpd9FillRows (VPD9_DEC *D, uint32_t SurfaceIndex, uint32_t Plane)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu +
                        ((Plane == 0u) ? 0u : (size_t)D->Layout.ChromaOffset);
  uint32_t       Rows = (Plane == 0u) ? D->Height : (D->Height / 2u);
  uint32_t       Count = 0u;
  uint32_t       Row;

  for (Row = 0u; Row < Rows; Row++) {
    Count += (uint32_t)Vpd9RowIsFill (D, Base + (size_t)Row * D->Stride);
  }
  return Count;
}

/*
 * 16 行对齐高度之下的读数（对齐高度选择的依据）：输出表面按 64 行对齐分配，亮度平面的
 * 行数是对齐高度；纹理若只按 16 行对齐建，亮度平面只有 align16(高) 行。两者之间的行
 * （亮度 [align16(高), 对齐高度)，色度 [align16(高/2), 对齐高度/2)）被单元写过时，16 行
 * 对齐的纹理装不下单元的写入，64 行对齐就是必要的；一次都没被写过时对齐高度以后可以
 * 据此放宽。提交前整块表面填 0xCD，非 0xCD 的字节就是单元写的（10 位按紧凑 10 位的字节
 * 判）。返回被写过的行数；TotalOut 给出这一段的行数。
 */
static inline uint32_t
Vpd9RowsBelow16Written (VPD9_DEC *D, uint32_t SurfaceIndex, uint32_t Plane, uint32_t *TotalOut)
{
  uint32_t ImageRows = (Plane == 0u) ? D->Height : (D->Height / 2u);
  uint32_t First = ((ImageRows + 15u) / 16u) * 16u;
  uint32_t PlaneRows = (Plane == 0u) ? D->HeightAligned : (D->HeightAligned / 2u);
  const uint8_t *Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu +
                        ((Plane == 0u) ? 0u : (size_t)D->Layout.ChromaOffset);
  uint32_t Count = 0u;
  uint32_t Row;

  *TotalOut = (First < PlaneRows) ? (PlaneRows - First) : 0u;
  for (Row = First; Row < PlaneRows; Row++) {
    const uint8_t *P = Base + (size_t)Row * D->Stride;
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
Vpd9DiagRowsLine (VPD9_DEC *D, int HaveSurface, uint32_t SurfaceIndex, const char *Name)
{
  uint32_t Yw = 0u;
  uint32_t Yt = 0u;
  uint32_t Uw = 0u;
  uint32_t Ut = 0u;

  if (HaveSurface != 0) {
    Yw = Vpd9RowsBelow16Written (D, SurfaceIndex, 0u, &Yt);
    Uw = Vpd9RowsBelow16Written (D, SurfaceIndex, 1u, &Ut);
  } else {
    uint32_t First = ((D->Height + 15u) / 16u) * 16u;
    uint32_t FirstUv = ((D->Height / 2u + 15u) / 16u) * 16u;

    Yt = (First < D->HeightAligned) ? (D->HeightAligned - First) : 0u;
    Ut = (FirstUv < (D->HeightAligned / 2u)) ? (D->HeightAligned / 2u - FirstUv) : 0u;
  }
  Info ("%s: diag: rows written below the 16-row aligned height: y %u/%u, uv %u/%u", Name, Yw, Yt, Uw, Ut);
}

/* 打印一行数据区的前 VPD_DIAG_BYTES 个字节（十六进制，10 位为紧凑 10 位的字节），写法
   与 vdecprobe_dec.h 的 VpdDiagRow 相同。 */
static inline void
Vpd9DiagHexRow (const VPD9_DEC *D, const char *Name, const char *What, uint32_t Plane, uint32_t Row,
                const uint8_t *P)
{
  char     Hex[VPD_DIAG_BYTES * 3u + 1u];
  size_t   Pos = 0u;
  uint32_t I;
  uint32_t Cols = (D->Layout.ByteWidth < VPD_DIAG_BYTES) ? D->Layout.ByteWidth : VPD_DIAG_BYTES;

  Hex[0] = '\0';
  for (I = 0u; I < Cols; I++) {
    Pos += (size_t)snprintf (Hex + Pos, sizeof (Hex) - Pos, (I == 0u) ? "%02X" : " %02X", (unsigned)P[I]);
  }
  Info ("%s: diag: %s %s row %u: %s", Name, What, (Plane == 0u) ? "y" : "uv", Row, Hex);
}

/*
 * 输出比对失败、作业已完成时的诊断，只写 INFO，不改判据：
 *   - 码流长度、输出面两个平面各自的 CRC32 与整行仍是填充值的行数；
 *   - 每个有效参考槽（最多 VPD_DIAG_REFS 个）两个平面的 CRC32，与输出相同时写明
 *     （输出等于某个参考面：单元没有解当前帧，或参考地址指向了输出面）；
 *   - 输出面每个平面前 VPD_DIAG_BYTES 个字节。
 */
static inline void
Vpd9OutputDiag (VPD9_DEC *D, uint32_t SurfaceIndex, uint32_t StreamBytes, const char *Name)
{
  uint32_t Plane;
  uint32_t Slot;
  uint32_t Shown = 0u;

  Info ("%s: diag: stream %u byte(s); output surface[%u] crc y=0x%08X uv=0x%08X; rows still at the fill byte "
        "0x%02X: y %u/%u, uv %u/%u", Name, StreamBytes, SurfaceIndex,
        Vpd9PlaneCrc (D, SurfaceIndex, 0u), Vpd9PlaneCrc (D, SurfaceIndex, 1u), VPD_FILL_BYTE,
        Vpd9FillRows (D, SurfaceIndex, 0u), D->Height, Vpd9FillRows (D, SurfaceIndex, 1u), D->Height / 2u);
  for (Slot = 0u; (Slot < 8u) && (Shown < VPD_DIAG_REFS); Slot++) {
    uint32_t S = D->Vpp.SlotSurface[Slot];

    if ((S != VPP9_NO_SURFACE) && (S < VPP9_MAX_SURFACES)) {
      uint32_t Cy = Vpd9PlaneCrc (D, S, 0u);
      uint32_t Cu = Vpd9PlaneCrc (D, S, 1u);
      uint32_t Oy = Vpd9PlaneCrc (D, SurfaceIndex, 0u);
      uint32_t Ou = Vpd9PlaneCrc (D, SurfaceIndex, 1u);

      Info ("%s: diag: ref slot %u surface[%u] crc y=0x%08X uv=0x%08X%s", Name, Slot, S, Cy, Cu,
            ((Cy == Oy) && (Cu == Ou)) ? "; the output equals this reference" : "");
      Shown++;
    }
  }
  for (Plane = 0u; Plane < 2u; Plane++) {
    const uint8_t *Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu +
                          ((Plane == 0u) ? 0u : (size_t)D->Layout.ChromaOffset);

    Vpd9DiagHexRow (D, Name, "output", Plane, 0u, Base);
  }
}

/*
 * -save：输出比对失败的帧把当前表面按裁剪后的尺寸写成文件，路径由 -save 的目录与
 * "<段名>-<帧号>" 拼成。8 位写 NV12（亮度在前、色度在后，行距等于宽度）；10 位先按
 * Vpp9Sample10 的同一拼法把紧凑 10 位拆成 16 位样值（左移 6 位）、按小端逐样本写出
 * P010 的排法，与参照解码器解出的 P010 同口径。没有被单元写过的区域仍是提交前填的
 * 0xCD。返回 1 = 写成；0 = 打不开或写失败，调用方写一行 INFO。
 */
static inline int
Vpd9SaveSurface (APP *A, VPD9_DEC *D, uint32_t SurfaceIndex, const char *Name)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu;
  char           Path[520];
  FILE          *F;
  uint32_t       Row;
  int            Ok = 1;

  (void)snprintf (Path, sizeof (Path), "%s\\%s.%s", A->SaveDir, Name,
                  (D->BitDepth == VCODEC_VP9_BIT_DEPTH_10) ? "p010" : "nv12");
  F = fopen (Path, "wb");
  if (F == NULL) {
    Info ("vp9: cannot open %s for the failed frame", Path);
    return 0;
  }
  if (D->BitDepth == VCODEC_VP9_BIT_DEPTH_10) {
    /* P010 的排法：每行逐样本 16 位小端；亮度 Height 行、色度 Height/2 行 */
    uint32_t Plane;
    uint32_t S;

    for (Plane = 0u; (Plane < 2u) && (Ok != 0); Plane++) {
      const uint8_t *Src = Base + ((Plane == 0u) ? 0u : (size_t)D->Layout.ChromaOffset);
      uint32_t       Rows = (Plane == 0u) ? D->Height : (D->Height / 2u);

      for (Row = 0u; (Row < Rows) && (Ok != 0); Row++) {
        const uint8_t *P = Src + (size_t)Row * D->Stride;

        for (S = 0u; S < D->Width; S++) {
          uint16_t V = Vpp9Sample10 (P, S);

          if (fwrite (&V, 1u, 2u, F) != 2u) {
            Ok = 0;
            break;
          }
        }
      }
    }
  } else {
    for (Row = 0u; Row < D->Height; Row++) {
      if (fwrite (Base + (size_t)Row * D->Stride, 1u, D->Width, F) != D->Width) {
        Ok = 0;
        break;
      }
    }
    for (Row = 0u; (Ok != 0) && (Row < (D->Height / 2u)); Row++) {
      if (fwrite (Base + (size_t)D->Layout.ChromaOffset + (size_t)Row * D->Stride, 1u, D->Width, F) != D->Width) {
        Ok = 0;
      }
    }
  }
  if (fclose (F) != 0) {
    Ok = 0;
  }
  if (Ok != 0) {
    Info ("vp9: the failed frame was saved as %s in %s",
          (D->BitDepth == VCODEC_VP9_BIT_DEPTH_10) ? "P010" : "NV12", Path);
  } else {
    Info ("vp9: writing the failed frame to %s failed", Path);
  }
  return Ok;
}

static inline void
Vpd9DecDestroy (APP *A, VPD9_DEC *D)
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
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
    VpdBlockDestroy (A, &D->Surf[I]);
  }
  VpdBlockDestroy (A, &D->PerFrame);
  VpdBlockDestroy (A, &D->Rcb);
  VpdBlockDestroy (A, &D->SegMap);
  VpdBlockDestroy (A, &D->Ctx);
  VpdBlockDestroy (A, &D->Stream);
}

/*
 * 建一段的解码缓冲：算布局 → 读预留区 → 码流、上下文、段图、行缓冲、每帧块与
 * 十块表面各经 VpdBlockCreate（映射、驻留、等分页栅栏、0xE02 核对、锁住、填
 * 护栏页）→ 建监视栅栏 → vcodec_vp9_ctx_init 写缺省表 → 两份跨帧状态清成初值。
 * 任何一步失败把已建的分配拆掉并返回 0。位深取段的 profile（0 为 8 位、2 为
 * 10 位）；表面表把行距、对齐高度、位深与段的尺寸填进前 10 项。
 */
static inline int
Vpd9DecInit (APP *A, VPD9_DEC *D, const VDV_VP9_SEGMENT *Seg)
{
  VCODEC_LAYOUT_ERROR    Le;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  uint32_t               MaxStream = 0u;
  uint64_t               ColmvOffset;
  uint32_t               I;
  NTSTATUS               Nt;

  memset (D, 0, sizeof (*D));
  D->Seg = Seg;
  D->SegIndex = VDC_NO_INDEX;
  for (I = 0u; I < VDV_VP9_SEGMENT_COUNT; I++) {
    if (&k_vdv_vp9_segments[I] == Seg) {
      D->SegIndex = I;
    }
  }
  D->Width = Seg->Width;
  D->Height = Seg->Height;
  D->BitDepth = (Seg->Profile == 2u) ? VCODEC_VP9_BIT_DEPTH_10 : VCODEC_VP9_BIT_DEPTH_8;
  D->Stride = Vpd9Stride (D->Width, D->BitDepth);
  D->HeightAligned = Vpd9HeightAligned (D->Height);
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (Seg->Frames[I].Bytes > MaxStream) {
      MaxStream = Seg->Frames[I].Bytes;
    }
  }
  if (vcodec_vp9_layout (D->Width, D->Height, D->BitDepth, D->Stride, D->HeightAligned,
                         MaxStream, &D->Layout, &Le) != VCODEC_VP9_LAYOUT_OK) {
    D->LayoutCode = Le.Code;
    D->LayoutField = Le.Field;
    D->LayoutValue = Le.Value;
    Info ("vp9: %s: the library refused the buffer layout: %s = %u (%s)", Seg->Name,
          (Le.Field != NULL) ? Le.Field : "?", Le.Value, vcodec_vp9_layout_reason_name (Le.Code));
    return 0;
  }
  D->LayoutCode = VCODEC_VP9_LAYOUT_OK;

  if (VpdReservation (A, &D->ResvStart, &D->ResvSize) == 0) {
    return 0;
  }
  D->MinAddress = (D->ResvSize != 0u) ? (D->ResvStart + D->ResvSize) : VPD_LOW_ADDRESS;
  if (D->MinAddress < VPD_LOW_ADDRESS) {
    D->MinAddress = VPD_LOW_ADDRESS;
  }
  Info ("vp9: %s: reservation [0x%llX,+0x%llX); allocations map in [0x%llX, 0x%llX) after the video context; "
        "stride %u aligned height %u bit depth %u", Seg->Name, (unsigned long long)D->ResvStart,
        (unsigned long long)D->ResvSize, (unsigned long long)D->MinAddress,
        (unsigned long long)VPD_TOP_ADDRESS, D->Stride, D->HeightAligned, D->BitDepth);

  if (VpdBlockCreate (A, D->Layout.StreamSize, D->MinAddress, VPD_LABEL_STREAM, &D->Stream, "stream") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.CtxSize, D->MinAddress, VPD9_LABEL_CTX, &D->Ctx, "context block") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.SegMapSize, D->MinAddress, VPD9_LABEL_SEGMAP, &D->SegMap, "segment map") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.RcbSize, D->MinAddress, VPD_LABEL_RCB, &D->Rcb, "row buffer") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.PerFrameSize, D->MinAddress, VPD9_LABEL_PERFRAME, &D->PerFrame,
                      "per-frame block") == 0) {
    goto Fail;
  }
  /* 表面池：每块表面自己的 colmv 放在数据区之后按 128 字节对齐处（与 H.264 的表面块
     同法），地址填进库的表面表；行距、对齐高度、位深与尺寸按这段的向量。 */
  ColmvOffset = ((uint64_t)D->Layout.SurfaceSize + VPD_SURFACE_ALIGN - 1u) / VPD_SURFACE_ALIGN * VPD_SURFACE_ALIGN;
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
    if (VpdBlockCreate (A, ColmvOffset + D->Layout.ColmvSize, D->MinAddress, VPD_LABEL_SURFACE,
                        &D->Surf[I], "surface") == 0) {
      goto Fail;
    }
    D->Surfaces[I].YAddress = D->Surf[I].Gpu;
    D->Surfaces[I].ColmvAddress = D->Surf[I].Gpu + ColmvOffset;
    D->Surfaces[I].Stride = D->Stride;
    D->Surfaces[I].HeightAligned = D->HeightAligned;
    D->Surfaces[I].BitDepth = D->BitDepth;
    D->Surfaces[I].Width = D->Width;
    D->Surfaces[I].Height = D->Height;
  }

  memset (&Cf, 0, sizeof (Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;                      /* GPU 可访问：作业完成由视频上下文信号这条栅栏 */
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2 (&Cf);
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL)) {
    Info ("vp9: %s: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X cpu=%p",
          Seg->Name, NtStr (Nt), (unsigned)Cf.hSyncObject, (void *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress);
    goto Fail;
  }
  D->hFence = Cf.hSyncObject;
  D->FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;

  if (vcodec_vp9_ctx_init (D->Ctx.Cpu, D->Layout.CtxSize, &Le) != VCODEC_VP9_CTX_OK) {
    Info ("vp9: %s: vcodec_vp9_ctx_init refused %s = %u (%s)", Seg->Name, (Le.Field != NULL) ? Le.Field : "?",
          Le.Value, vcodec_vp9_ctx_reason_name (Le.Code));
    goto Fail;
  }
  if (vcodec_vp9_state_init (&D->State) != VCODEC_VP9_STATE_OK) {
    Info ("vp9: %s: vcodec_vp9_state_init failed", Seg->Name);
    goto Fail;
  }
  Vpp9StateInit (&D->Vpp);

  Info ("vp9: %s: stream va=0x%llX size=%llu; context block va=0x%llX size=%llu (default table + 4 frame "
        "contexts); segment map va=0x%llX size=%llu (%u blocks of %u); row buffer va=0x%llX size=%llu; "
        "per-frame block va=0x%llX size=%llu", Seg->Name, (unsigned long long)D->Stream.Gpu,
        (unsigned long long)D->Stream.Bytes, (unsigned long long)D->Ctx.Gpu, (unsigned long long)D->Ctx.Bytes,
        (unsigned long long)D->SegMap.Gpu, (unsigned long long)D->SegMap.Bytes,
        (unsigned)VCODEC_VP9_SEGMAP_COUNT, (unsigned)D->Layout.SegMapBlockSize,
        (unsigned long long)D->Rcb.Gpu, (unsigned long long)D->Rcb.Bytes,
        (unsigned long long)D->PerFrame.Gpu, (unsigned long long)D->PerFrame.Bytes);
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
    Info ("vp9: %s: surface[%u] luma va=0x%llX colmv va=0x%llX; data size %llu, colmv offset %llu, colmv size %llu",
          Seg->Name, I, (unsigned long long)D->Surf[I].Gpu, (unsigned long long)D->Surfaces[I].ColmvAddress,
          (unsigned long long)D->Layout.SurfaceSize, (unsigned long long)ColmvOffset,
          (unsigned long long)D->Layout.ColmvSize);
  }
  Info ("vp9: %s: the default probability table is written by vcodec_vp9_ctx_init; each block is resident "
        "(D3DKMTMakeResident) and its first and guard page are mapped in the GPU page table (0xE02 PT_WALK)",
        Seg->Name);
  return 1;

Fail:
  Vpd9DecDestroy (A, D);
  return 0;
}

/*
 * 读入一段外部关键帧写表。文件由电脑端 MPP 对照工具生成，段号与
 * k_vdv_vp9_segments 一致；Vpp9RegsParse 负责逐条核对与地址换算。
 */
static inline int
Vpd9RegsLoad (APP *A, uint32_t Segment, const VPP9_REG_ADDRS *Addrs,
              RKG_VID_SUB_PRIV *Out, const char *Name)
{
  static char Text[65536];
  char Err[256];
  FILE *F;
  size_t Bytes;
  size_t Got;

  F = fopen (A->Vp9RegsFile, "rb");
  if (F == NULL) {
    Info ("%s: vp9-regs: cannot open %s", Name, A->Vp9RegsFile);
    return 0;
  }
  if (fseek (F, 0, SEEK_END) != 0) {
    fclose (F);
    Info ("%s: vp9-regs: cannot seek %s", Name, A->Vp9RegsFile);
    return 0;
  }
  {
    long End = ftell (F);
    if ((End < 0) || ((unsigned long)End >= sizeof (Text))) {
      fclose (F);
      Info ("%s: vp9-regs: %s is empty or larger than %u bytes", Name, A->Vp9RegsFile,
            (unsigned)sizeof (Text) - 1u);
      return 0;
    }
    Bytes = (size_t)End;
  }
  rewind (F);
  Got = fread (Text, 1u, Bytes, F);
  fclose (F);
  if (Got != Bytes) {
    Info ("%s: vp9-regs: short read on %s: %u of %u bytes", Name, A->Vp9RegsFile,
          (unsigned)Got, (unsigned)Bytes);
    return 0;
  }
  Text[Bytes] = '\0';
  Err[0] = '\0';
  if (Vpp9RegsParse (Text, Segment, Addrs, Out, Err, sizeof (Err)) == 0) {
    Info ("%s: vp9-regs: %s", Name, Err);
    return 0;
  }
  Info ("%s: vp9-regs: loaded section %u from %s; entries=%u", Name, Segment,
        A->Vp9RegsFile, Out->Count);
  return 1;
}

/*
 * 一帧：拷码流 → 当前输出面填 VPD_FILL_BYTE → vcodec_vp9_build 出写表（写差分表、
 * 清计数区、补零码流，成功时落库的跨帧状态）→ 提交 → 信号栅栏 → 等 CPU（5 秒）→
 * 读 0xE08 → 找完成行 → 查护栏 → 读回当前表面算 CRC32。返回 1 = 设备侧三条判据都
 * 满足；0 = 至少一条不满足（或库拒绝、提交没成功），读数都留在 Res 里。输出比对由
 * Vpd9FrameTest 按参照做；这里只把与设备有关的条目算出来。Load 非 0 时保留建表、提交、
 * 信号与等待栅栏，跳过作业计数、驱动日志、护栏和输出表面的诊断读回；最终输出由负载循环
 * 在最后一遍结束后单独核对。
 *
 * ReadLog 为 0 时不逐帧读内核日志，也不找完成行：完成行只为设备启动之后的前 64 个作业写，也不参与判据，
 * 逐帧读它只是把一份每帧 1 KiB 上下的日志取回来（-file 与 -md5 路径这样调）。那时只有本帧失败（栅栏没到，
 * 或提交之后的 0xE08 与 0x380 不符合完成）才回读一次日志：驱动写下的失败行、页错误行与复位行由
 * VpdAfterDeviceFailure 打到屏幕上，判据与读数不变。
 */
static inline int
Vpd9Frame (APP *A, VPD9_DEC *D, const VPD9_FRAME_IN *In, VPD9_RESULT *Res, int Load, int ReadLog)
{
  VCODEC_VP9_BUILD_IN        Bi;
  VCODEC_VP9_ERROR           Ve;
  RKG_VID_SUB_PRIV           Sp;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  VPD_FRAME_RESULT          *R = &Res->R;
  NTSTATUS                   Nt;
  NTSTATUS                   SigNt;
  NTSTATUS                   E08Nt = 0;
  int32_t                    E08Status = 0;
  UINT                       PrivSize = 0u;
  uint32_t                   I;
  int                        OkCore;
  int                        LogRead = 0;

  memset (Res, 0, sizeof (*Res));
  R->GuardOk = 1;
  R->E08Ok = 1;
  if ((In->StreamBytes == 0u) || ((uint64_t)In->StreamBytes > D->Stream.Bytes)) {
    Res->EarlyWhy = "the frame's bytes do not fit the stream block";
    Info ("vp9: the frame has %u byte(s), the stream block holds %llu", In->StreamBytes,
          (unsigned long long)D->Stream.Bytes);
    return 0;
  }
  memset (D->Stream.Cpu, 0, (size_t)D->Stream.Bytes);
  memcpy (D->Stream.Cpu, In->StreamData, In->StreamBytes);
  VpdGuardFill (&D->Stream);
  /* 当前输出面先填 VPD_FILL_BYTE；CurrPic 总是没有任何参考槽占用的新表面，填它不碰参考 */
  if ((uint32_t)In->Dxva->Pic.CurrPic.Index7Bits < VPP9_MAX_SURFACES) {
    memset (D->Surf[In->Dxva->Pic.CurrPic.Index7Bits].Cpu, VPD_FILL_BYTE, (size_t)D->Layout.SurfaceSize);
  }

  memset (&Bi, 0, sizeof (Bi));
  Bi.Pic = &In->Dxva->Pic;
  Bi.Slices = &In->Dxva->Slice;
  Bi.SliceCount = 1u;
  Bi.StreamGpu = (uint32_t)D->Stream.Gpu;
  Bi.StreamCpu = (uint8_t *)D->Stream.Cpu;
  Bi.StreamCapacity = (uint32_t)D->Stream.Bytes;
  Bi.Surfaces = D->Surfaces;
  Bi.OutputStride = D->Stride;
  Bi.OutputHeight = D->HeightAligned;
  Bi.CtxGpu = (uint32_t)D->Ctx.Gpu;
  Bi.SegMapGpu = (uint32_t)D->SegMap.Gpu;
  Bi.RcbGpu = (uint32_t)D->Rcb.Gpu;
  Bi.PerFrameGpu = (uint32_t)D->PerFrame.Gpu;
  Bi.PerFrameCpu = (uint8_t *)D->PerFrame.Cpu;
  Bi.ResvStart = D->ResvStart;
  Bi.ResvSize = D->ResvSize;
  Bi.TimeoutThreshold = 0u;
  if (vcodec_vp9_build (&Bi, &D->State, &Sp, &Res->Bo, &Ve) != VCODEC_VP9_OK) {
    R->BuildCode = Ve.Code;
    R->Field = Ve.Field;
    R->FieldValue = Ve.Value;
    Info ("vp9: vcodec_vp9_build refused %s = %u (%s)", (Ve.Field != NULL) ? Ve.Field : "?", Ve.Value,
          vcodec_vp9_reason_name (Ve.Code));
    return 0;
  }
  if ((A->Vp9RegsFile[0] != '\0') && (D->SegIndex != VDC_NO_INDEX) && (In->Dxva->Pic.frame_type == 0u)) {
    VPP9_REG_ADDRS Ra;

    memset (&Ra, 0, sizeof (Ra));
    Ra.StreamGpu = (uint32_t)D->Stream.Gpu;
    Ra.CtxGpu = (uint32_t)D->Ctx.Gpu;
    Ra.SegMapGpu = (uint32_t)D->SegMap.Gpu;
    Ra.SegBlockBytes = D->Layout.SegMapBlockSize;
    Ra.RcbGpu = (uint32_t)D->Rcb.Gpu;
    Ra.PerFrameGpu = (uint32_t)D->PerFrame.Gpu;
    Ra.LumaGpu = D->Surfaces[In->Dxva->Pic.CurrPic.Index7Bits].YAddress;
    Ra.ColmvGpu = D->Surfaces[In->Dxva->Pic.CurrPic.Index7Bits].ColmvAddress;
    Ra.ResvStart = D->ResvStart;
    Ra.ResvSize = D->ResvSize;
    if (Vpd9RegsLoad (A, D->SegIndex, &Ra, &Sp, "vp9") == 0) {
      Res->EarlyWhy = "the external VP9 register table was rejected";
      return 0;
    }
  }
  R->Entries = Sp.Count;
  R->AddrEntries = 0u;
  for (I = 0u; I < Sp.Count; I++) {
    if ((Sp.Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      R->AddrEntries++;
    }
  }
  R->SurfaceIndex = (uint32_t)In->Dxva->Pic.CurrPic.Index7Bits;
  R->SurfaceIndexOk = (R->SurfaceIndex < VPP9_MAX_SURFACES) ? 1 : 0;
  if ((Load == 0) && (Res->Bo.MissingMask != 0u)) {
    Info ("vp9: the library filled the missing reference(s) of mask 0x%02X with the current frame (LAST, GOLDEN "
          "and ALTREF are bits 0, 1 and 2)", Res->Bo.MissingMask);
  }
  if ((Load == 0) && (Res->Bo.RefDimMask != 0u)) {
    Info ("vp9: reference(s) of mask 0x%02X outside the 2x/16x scaling range use the missing-reference fallback "
          "(LAST, GOLDEN and ALTREF are bits 0, 1 and 2)", Res->Bo.RefDimMask);
  }

  /* 每帧的 0xE08 只在逐帧读日志的组里读（-vp9、-mcore 与 -load）。-file 与 -md5 路径（ReadLog 为 0）
     每帧两次往返占去 1.2～1.5 s 里的绝大部分（解码本身不到 1 ms），而这两次读数只用来判"作业计数"
     这一条；逐帧 PASS/FAIL 由显示帧的 MD5 决定，作业计数另由 -vp9 等组与 0xE08 单读的组覆盖。
     栅栏没到时仍回读一次作诊断（见下面的失败分支）。 */
  if ((Load == 0) && (ReadLog != 0) && (VideoState (A, &R->Before, &E08Nt, &E08Status) == 0)) {
    R->E08Ok = 0;
    R->E08Stage = "before the submission";
    R->E08Nt = E08Nt;
    R->E08Status = E08Status;
    Info ("vp9: Escape 0xE08 VIDEO_STATE is not readable before the submission: nt=%s status=0x%08lX; the job "
          "counters cannot be compared", NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
  }
  A->StepLen = 0u;
  A->Step[0] = '\0';
  Nt = VidSubmit (A, &Sp, VP_CMD_BYTES, &PrivSize);
  R->SubmitNt = Nt;
  R->SubmitOk = (Nt == 0) ? 1 : 0;
  if (R->SubmitOk == 0) {
    Info ("vp9: the submission returned %s%s; the write table has %u entries and %u of them are addresses",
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
    Info ("vp9: D3DKMTSignalSynchronizationObjectFromGpu(fence %llu) failed: nt=%s",
          (unsigned long long)R->FenceValue, NtStr (SigNt));
  }
  R->FenceOk = VpdFenceWait (A, D->hFence, R->FenceValue, &R->FenceMs);
  if (Load != 0) {
    R->StateOk = 1;
    return ((SigNt == 0) && (R->FenceOk != 0)) ? 1 : 0;
  }
  /* 读日志的组每帧读一次；-file 与 -md5 路径（ReadLog 为 0）只在栅栏没到时回读，其余帧不读 */
  if ((ReadLog != 0) || (R->FenceOk == 0)) {
    (void)StepRead (A);
    LogRead = 1;
  }
  if (ReadLog != 0) {
    if (VideoState (A, &R->After, &E08Nt, &E08Status) == 0) {
      R->E08Ok = 0;
      if (R->E08Stage == NULL) {
        R->E08Stage = "after the submission";
        R->E08Nt = E08Nt;
        R->E08Status = E08Status;
      }
      Info ("vp9: Escape 0xE08 VIDEO_STATE is not readable after the submission: nt=%s status=0x%08lX; the job "
            "counters cannot be judged", NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
    }
    R->Last = R->After.Last;
    if (LogRead != 0) {
      VpdJobLine (A, R);
    }
    R->StateOk = VpdStateOk (R);
    /* 组路径在状态不符时补读一次日志：失败行与页错误行由 VpdAfterDeviceFailure 打出 */
    if ((LogRead == 0) && (R->StateOk == 0)) {
      (void)StepRead (A);
      LogRead = 1;
    }
  } else {
    /* -file 与 -md5：作业计数这一条不判（上面两次 0xE08 不读），StateOk 因此为 1；栅栏没到或输出不符时
       才回读一次 0xE08 与驱动日志，把失败行、页错误行与计数打进诊断，判据仍是栅栏、护栏与 MD5。 */
    R->StateOk = 1;
    if (R->FenceOk == 0) {
      if (VideoState (A, &R->After, &E08Nt, &E08Status) != 0) {
        R->Last = R->After.Last;
      }
      (void)StepRead (A);
      LogRead = 1;
    }
  }

  R->GuardOk = VpdGuardCheck (&D->Stream, "stream", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->Ctx, "context block", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->SegMap, "segment map", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->Rcb, "row buffer", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->PerFrame, "per-frame block", 0xFFFFFFFFu, R);
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
    R->GuardOk = R->GuardOk & VpdGuardCheck (&D->Surf[I], "surface", I, R);
  }

  if (R->SurfaceIndexOk != 0) {
    R->Crc32 = Vpd9SurfaceCrc (D, R->SurfaceIndex);
  }

  OkCore = R->FenceOk && R->StateOk && R->GuardOk;
  return OkCore;
}

/*
 * 一帧的输出行与收尾：五条判据里第一条不满足的说明写进 Why，随后打一行 TEST 与几行
 * INFO。OutputOk 是输出比对（内置段比 CRC32、-file 比逐帧 MD5）的结论，OutputWhy 是它
 * 不满足时的说明，两个来源各写自己的比较对象。FAIL 行写哪条不符与读数：库拒绝写字段名
 * 与取值，提交失败写 nt 与条数，栅栏失败写栅栏值与毫秒数，状态失败写 fail、timeout 与
 * Last，输出失败写 OutputWhy，护栏失败写块名、序号与字节。输出比对失败时另写几行 diag
 * 诊断（只作判读，不参与判据），-save 给了目录时把该帧写成 NV12 或 P010。First 非 0
 * （每段的第一帧）时不论成败再写一行 16 行对齐高度之下的读数。栅栏或状态失败之后等
 * 驱动的复位完成一行（VpdAfterDeviceFailure），下一帧不落在复位进行中的那一段里。
 * 返回 1 = 五条判据都满足。
 */
static inline int
Vpd9FrameReport (APP *A, VPD9_DEC *D, const VPD9_RESULT *Res, uint32_t StreamBytes, const char *Name,
                 int OutputOk, const char *OutputWhy, int First, char *Why, size_t WhyCap)
{
  VPD_FRAME_RESULT R = Res->R;
  VPD_FRAME_RESULT R2 = R;
  int              Ok;

  Ok = ((R.BuildCode == 0u) && (Res->EarlyWhy == NULL) && R.SubmitOk && R.FenceOk && R.StateOk && OutputOk &&
        R.GuardOk) ? 1 : 0;

  Why[0] = '\0';
  if (Res->EarlyWhy != NULL) {
    snprintf (Why, WhyCap, "%s (%u byte(s), the stream block holds %llu)", Res->EarlyWhy, StreamBytes,
              (unsigned long long)D->Stream.Bytes);
  } else if (R.BuildCode != 0u) {
    snprintf (Why, WhyCap, "library refused %s = %u (%s)", (R.Field != NULL) ? R.Field : "?", R.FieldValue,
              vcodec_vp9_reason_name (R.BuildCode));
  } else if (R.SubmitOk == 0) {
    snprintf (Why, WhyCap, "submit returned %s (entries %u, addresses %u)%s", NtStr (R.SubmitNt), R2.Entries,
              R2.AddrEntries, VpdNtMeaning (R.SubmitNt));
  } else if (R.FenceOk == 0) {
    snprintf (Why, WhyCap, "fence %llu not reached within %u ms (signal nt=%s, wait after %lu ms)",
              (unsigned long long)R2.FenceValue, VPD_FRAME_MS, NtStr (R2.SignalNt), (unsigned long)R2.FenceMs);
  } else if (R.StateOk == 0) {
    if (R2.E08Ok == 0) {
      snprintf (Why, WhyCap, "Escape 0xE08 VIDEO_STATE is not readable %s: nt=%s status=0x%08lX; the job "
                "counters cannot be judged", (R2.E08Stage != NULL) ? R2.E08Stage : "", NtStr (R2.E08Nt),
                (unsigned long)(ULONG)R2.E08Status);
    } else {
      snprintf (Why, WhyCap, "state: fail %u->%u, timeout %u->%u, last=0x%08X (want bit2 set and bits "
                "3,4,5,7 clear)%s", R2.Before.Fail, R2.After.Fail, R2.Before.Timeout, R2.After.Timeout, R2.Last,
                (R2.JobNotExecuted != 0) ? "; the driver did not execute this frame (its completion line says "
                "\"not executed\": it was submitted while the video engine was being reset)" : "");
    }
  } else if (OutputOk == 0) {
    snprintf (Why, WhyCap, "%s", (OutputWhy != NULL) ? OutputWhy : "the output differs");
  } else if (R.GuardOk == 0) {
    if (R2.GuardBlock != NULL) {
      if (R2.GuardIndex != 0xFFFFFFFFu) {
        snprintf (Why, WhyCap, "the guard page of %s %u changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardIndex, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      } else {
        snprintf (Why, WhyCap, "the guard page of %s changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      }
    } else {
      snprintf (Why, WhyCap, "a guard page changed, but the failing block was not recorded");
    }
  }
  Test (Name, Ok, Why);
  if (Res->EarlyWhy == NULL && R.BuildCode == 0u) {
    Info ("%s: entries=%u addresses=%u; ctx=%u read %s; seg_rotate=%u; missing_refs=0x%X ref_dim_invalid=0x%X", Name,
          R2.Entries, R2.AddrEntries, (unsigned)Res->Bo.Ctx, (Res->Bo.CtxValid != 0u) ? "context" : "the default table",
          Res->Bo.SegRotate, Res->Bo.MissingMask, Res->Bo.RefDimMask);
  }
  Info ("%s: stream va=0x%llX size=%llu; context block va=0x%llX size=%llu; segment map va=0x%llX size=%llu; "
        "row buffer va=0x%llX size=%llu; per-frame block va=0x%llX size=%llu; surface count %u", Name,
        (unsigned long long)D->Stream.Gpu, (unsigned long long)D->Stream.Bytes, (unsigned long long)D->Ctx.Gpu,
        (unsigned long long)D->Ctx.Bytes, (unsigned long long)D->SegMap.Gpu, (unsigned long long)D->SegMap.Bytes,
        (unsigned long long)D->Rcb.Gpu, (unsigned long long)D->Rcb.Bytes, (unsigned long long)D->PerFrame.Gpu,
        (unsigned long long)D->PerFrame.Bytes, (unsigned)VPP9_MAX_SURFACES);
  if (R2.SurfaceIndexOk != 0) {
    Info ("%s: surface[%u] luma va=0x%llX colmv va=0x%llX; stride %u aligned height %u bit depth %u; crc 0x%08X",
          Name, R2.SurfaceIndex, (unsigned long long)D->Surf[R2.SurfaceIndex].Gpu,
          (unsigned long long)D->Surfaces[R2.SurfaceIndex].ColmvAddress, D->Stride, D->HeightAligned,
          D->BitDepth, R2.Crc32);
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
      (OutputOk == 0)) {
    Vpd9OutputDiag (D, R.SurfaceIndex, StreamBytes, Name);
  }
  if ((OutputOk == 0) && (R.SurfaceIndexOk != 0) && (A->SaveDir[0] != '\0')) {
    (void)Vpd9SaveSurface (A, D, R.SurfaceIndex, Name);
  }
  if (First != 0) {
    Vpd9DiagRowsLine (D, R.SurfaceIndexOk, R.SurfaceIndex, Name);
  }
  if ((R.BuildCode == 0u) && (R.SubmitOk != 0) && ((R.FenceOk == 0) || (R.StateOk == 0))) {
    VpdAfterDeviceFailure (A, Name);
  }
  return Ok;
}

/*
 * 一帧并判（内置段）：调 Vpd9Frame，显示帧把读回的 CRC32 与向量头里的参照比，隐藏帧不比
 * 输出；其余四条判据与输出行由 Vpd9FrameReport 写。
 */
static inline void
Vpd9FrameTest (APP *A, VPD9_DEC *D, const VPD9_FRAME_IN *In, const char *Name,
               uint32_t ExpectCrc, int HaveCrc, int First)
{
  VPD9_RESULT      Res;
  VPD_FRAME_RESULT R;
  char             Why[512];
  char             OutputWhy[512];
  int              OutputOk;

  memset (&Res, 0, sizeof (Res));
  (void)Vpd9Frame (A, D, In, &Res, 0, 1);
  R = Res.R;
  OutputOk = 1;                       /* 隐藏帧不比输出；显示帧在下面比 CRC32 */
  if (HaveCrc != 0) {
    if (R.SurfaceIndexOk == 0) {
      OutputOk = 0;
    } else {
      OutputOk = (R.Crc32 == ExpectCrc) ? 1 : 0;
    }
  }
  R.HaveExpectedCrc = HaveCrc;
  R.ExpectedCrc = ExpectCrc;
  R.HaveCrcCheck = HaveCrc;
  R.OutputOk = OutputOk;
  Res.R = R;
  OutputWhy[0] = '\0';
  if (OutputOk == 0) {
    if (R.SurfaceIndexOk == 0) {
      snprintf (OutputWhy, sizeof (OutputWhy), "surface index %u out of range (the pool holds %u)", R.SurfaceIndex,
                (unsigned)VPP9_MAX_SURFACES);
    } else {
      snprintf (OutputWhy, sizeof (OutputWhy), "output crc 0x%08X differs from the expected 0x%08X (stride %u, "
                "aligned height %u)", R.Crc32, R.ExpectedCrc, D->Stride, D->HeightAligned);
    }
  }
  (void)Vpd9FrameReport (A, D, &Res, In->StreamBytes, Name, OutputOk, OutputWhy, First, Why, sizeof (Why));
}

/* ---- -vp9 组 ---------------------------------------------------------------------------------------------------- */

/*
 * show_existing_frame 的帧：不提交，判据是它所指参考槽的表面的 CRC32 与向量头里的
 * 参照相同。槽与表面从解出的头与探针的跨帧状态取（这一帧不动状态）。
 */
static inline int
Vpd9ShowExistingFrame (VPD9_DEC *D, const VDV_VP9_FRAME *Vf, const char *Name)
{
  VPP9_HEADER H;
  int         Rc;
  uint32_t    Surface;
  uint32_t    Crc;
  char        Why[256];

  Rc = Vpp9ParseHeader (Vf->Data, Vf->Bytes, &D->Vpp.Slots, &H);
  if (Rc != VPP9_OK) {
    snprintf (Why, sizeof (Why), "the uncompressed header could not be parsed: %s = %u (error %d)",
              (H.ErrField != NULL) ? H.ErrField : "?", H.ErrValue, Rc);
    Test (Name, 0, Why);
    return 0;
  }
  if (H.ShowExistingRef >= 8u || D->Vpp.SlotSurface[H.ShowExistingRef] == VPP9_NO_SURFACE) {
    snprintf (Why, sizeof (Why), "show_existing_frame refers to slot %u, which holds no surface",
              (unsigned)H.ShowExistingRef);
    Test (Name, 0, Why);
    return 0;
  }
  Surface = D->Vpp.SlotSurface[H.ShowExistingRef];
  Crc = Vpd9SurfaceCrc (D, Surface);
  snprintf (Why, sizeof (Why), "output crc 0x%08X differs from the expected 0x%08X (slot %u, surface %u)",
            Crc, Vf->Crc32, (unsigned)H.ShowExistingRef, Surface);
  Test (Name, (Crc == Vf->Crc32) ? 1 : 0, (Crc == Vf->Crc32) ? "" : Why);
  Info ("%s: show_existing_frame: slot %u holds surface %u; crc 0x%08X (want 0x%08X); the frame is not submitted",
        Name, (unsigned)H.ShowExistingRef, Surface, Crc, Vf->Crc32);
  return (Crc == Vf->Crc32) ? 1 : 0;
}

/* 按普通 -vp9 的逐帧判据解完一段。正常组与持续负载的初始校验共用这一条路径。 */
static int
Vpd9ValidateSegment (APP *A, VPD9_DEC *D, const VDV_VP9_SEGMENT *Seg)
{
  int      FailBefore = g_fail;
  uint32_t F;

  for (F = 0u; F < Seg->FrameCount; F++) {
    const VDV_VP9_FRAME *Vf = &Seg->Frames[F];
    VPP9_HEADER          H;
    VPP9_DXVA            Dxva;
    VPD9_FRAME_IN        In;
    char                 Name[128];
    int                  Hidden;
    int                  First = (F == 0u);

    snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, F);
    if (Vf->ShowExisting != 0u) {
      /* 不提交：判据是它所指表面的 CRC 与参照相同 */
      (void)Vpd9ShowExistingFrame (D, Vf, Name);
      if (First != 0) {
        Vpd9DiagRowsLine (D, 0, 0u, Name);   /* 这一帧没有提交，表面没有按本帧填 0xCD */
      }
      continue;
    }
    if (Vpp9ParseHeader (Vf->Data, Vf->Bytes, &D->Vpp.Slots, &H) != VPP9_OK) {
      Test (Name, 0, "the uncompressed header could not be parsed (see the INFO lines above)");
      Info ("%s: Vpp9ParseHeader failed: %s = %u", Name, (H.ErrField != NULL) ? H.ErrField : "?", H.ErrValue);
      if (First != 0) {
        Vpd9DiagRowsLine (D, 0, 0u, Name);
      }
      continue;
    }
    if (Vpp9FrameBuild (&H, Vf->Bytes, &D->Vpp, &Dxva) != VPP9_OK) {
      Test (Name, 0, "the DXVA structures could not be filled (see the INFO lines above)");
      if (First != 0) {
        Vpd9DiagRowsLine (D, 0, 0u, Name);
      }
      continue;
    }
    Hidden = (Vf->ShowFrame == 0u);
    memset (&In, 0, sizeof (In));
    In.Dxva = &Dxva;
    In.StreamData = Vf->Data;
    In.StreamBytes = Vf->Bytes;
    Vpd9FrameTest (A, D, &In, Name, Vf->Crc32, (Hidden != 0) ? 0 : 1, First);
  }
  return (g_fail == FailBefore) ? 1 : 0;
}

/* ---- -file：由文件建的段 ---------------------------------------------------------------------------------------- */

/* 一段的结论。Hash 同时算逐帧与整段的 MD5；Verdict 按输出次序与 -md5 的清单对照（没有
   清单时只数输出帧）；FirstBad 是第一张不符的输出帧（隐藏帧取下一个输出序号，从 0 计），
   Why 是第一处失败的原因。 */
typedef struct {
  VDC_HASH          Hash;
  VDC_VERDICT       Verdict;
  const VDC_EXPECT *Expect;   /* -md5 与 -md5all 两项参照；两项都没有时 Verdict 记 decoded */
  const char       *Name;     /* 段名，次序线索行用 */
  uint32_t          FirstBad;
  char              Why[512];
} VPD9_FILE_RUN;

/* 一段的开始：整段 MD5 上下文清成初值，对照按参照的有无起步。 */
static inline void
Vpd9FileBegin (VPD9_FILE_RUN *Run, const VDC_EXPECT *Expect, const char *Name)
{
  memset (Run, 0, sizeof (*Run));
  Run->Expect = Expect;
  Run->Name = Name;
  Run->FirstBad = VDC_NO_INDEX;
  VdcHashInit (&Run->Hash);
  VdcVerdictBegin (&Run->Verdict, Expect);
}

/* 一项的失败记进这一段的结论：只在第一处写原因。 */
static inline void
Vpd9FileFail (VPD9_FILE_RUN *Run, uint32_t OutIndex, const char *Why)
{
  if (Run->FirstBad == VDC_NO_INDEX) {
    Run->FirstBad = OutIndex;
    snprintf (Run->Why, sizeof (Run->Why), "%s", (Why != NULL) ? Why : "the frame failed");
  }
}

/* 一个表面的 I420 视图：亮度在表面起点，色度在 ChromaOffset；8 位是 NV12（U、V 交错），
   10 位是 RK 紧凑 10 位（每样本 10 位、低位在前、值不左移）。宽高取这一帧的可见尺寸：
   帧间变分辨率时表面按段的最大尺寸分配，每帧只哈希自己的可见区。 */
static inline void
Vpd9FileView (VPD9_DEC *D, uint32_t Surface, uint32_t Width, uint32_t Height, VDC_FRAME *F)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[Surface].Cpu;

  F->Luma = Base;
  F->Chroma = Base + (size_t)D->Layout.ChromaOffset;
  F->Stride = D->Stride;
  F->Width = Width;
  F->Height = Height;
  F->Layout = (D->BitDepth == VCODEC_VP9_BIT_DEPTH_10) ? VDC_LAYOUT_RK10 : VDC_LAYOUT_NV12;
}

/* 一帧的摘要与清单同序号的一项对照。返回 1 = 相符或没有清单；不符时把说明写进 Why。 */
static inline int
Vpd9FileCompare (const VPD9_FILE_RUN *Run, uint32_t Index, const char *Hex, char *Why, size_t Cap)
{
  if ((Run->Expect == NULL) || (Run->Expect->HasList == 0)) {
    return 1;
  }
  if (Index >= Run->Expect->Count) {
    snprintf (Why, Cap, "output frame %u has md5 %s, the list holds %u line(s)", (unsigned)Index, Hex,
              (unsigned)Run->Expect->Count);
    return 0;
  }
  if (strcmp (Hex, Run->Expect->Entries[Index].Hex) != 0) {
    snprintf (Why, Cap, "output md5 %s differs from the expected %s", Hex, Run->Expect->Entries[Index].Hex);
    return 0;
  }
  return 1;
}

/* 一帧没有算出摘要（表面号越界、参考槽空、帧头解不开）时仍按输出次序占一个序号：有清单
   时按不符记，没有清单时只数输出帧。 */
static inline void
Vpd9FileNoDigest (VPD9_FILE_RUN *Run)
{
  Run->Verdict.OutputFrames++;
  if ((Run->Expect != NULL) && (Run->Expect->HasList != 0)) {
    Run->Verdict.FramesMatch = 0;
    if (Run->Verdict.FirstBad == VDC_NO_INDEX) {
      Run->Verdict.FirstBad = Run->Verdict.OutputFrames - 1u;
    }
  }
}

/*
 * 一帧并判（-file）：显示帧按 I420 口径算 MD5，送进逐帧与整段两个上下文并与清单对照；
 * 隐藏帧不比输出；show_existing_frame 不提交，哈希它所指参考槽的表面。其余四条判据与
 * 输出行由 Vpd9FrameReport 写。First 非 0 时是这一段的第一帧（写 16 行对齐的读数）。
 */
static inline void
Vpd9FileFrameTest (APP *A, VPD9_DEC *D, const VDV_VP9_FRAME *Vf, const char *Name, VPD9_FILE_RUN *Run,
                   int First)
{
  uint32_t OutIndex = Run->Verdict.OutputFrames;
  char     Why[512];
  char     OutputWhy[512];
  char     Hex[VPA_MD5_HEX_BYTES];
  uint8_t  Digest[VPA_MD5_DIGEST_BYTES];
  VDC_FRAME View;
  int      OutputOk = 1;
  int      Ok;

  if (Vf->ShowExisting != 0u) {
    VPP9_HEADER H;
    int         Rc = Vpp9ParseHeader (Vf->Data, Vf->Bytes, &D->Vpp.Slots, &H);

    if (Rc != VPP9_OK) {
      snprintf (Why, sizeof (Why), "the uncompressed header could not be parsed: %s = %u (error %d)",
                (H.ErrField != NULL) ? H.ErrField : "?", H.ErrValue, Rc);
      Test (Name, 0, Why);
      Vpd9FileNoDigest (Run);
      Vpd9FileFail (Run, OutIndex, Why);
      return;
    }
    if ((H.ShowExistingRef >= 8u) || (D->Vpp.SlotSurface[H.ShowExistingRef] == VPP9_NO_SURFACE)) {
      snprintf (Why, sizeof (Why), "show_existing_frame refers to slot %u, which holds no surface",
                (unsigned)H.ShowExistingRef);
      Test (Name, 0, Why);
      Vpd9FileNoDigest (Run);
      Vpd9FileFail (Run, OutIndex, Why);
      return;
    }
    Vpd9FileView (D, D->Vpp.SlotSurface[H.ShowExistingRef], D->Vpp.Slots.Width[H.ShowExistingRef],
                  D->Vpp.Slots.Height[H.ShowExistingRef], &View);
    VdcHashFrame (&Run->Hash, &View, Digest);
    VpaMd5Hex (Digest, Hex);
    OutputOk = Vpd9FileCompare (Run, OutIndex, Hex, OutputWhy, sizeof (OutputWhy));
    VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
    if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
      Info ("%s: conf: output frame %u equals expected frame %u", Run->Name, (unsigned)OutIndex,
            (unsigned)Run->Verdict.FirstBadInWhole);
    }
    Test (Name, OutputOk, (OutputOk != 0) ? "" : OutputWhy);
    Info ("%s: show_existing_frame: slot %u holds surface %u, output md5 %s; the frame is not submitted", Name,
          (unsigned)H.ShowExistingRef, (unsigned)D->Vpp.SlotSurface[H.ShowExistingRef], Hex);
    if (OutputOk == 0) {
      Vpd9OutputDiag (D, D->Vpp.SlotSurface[H.ShowExistingRef], Vf->Bytes, Name);
      if (A->SaveDir[0] != '\0') {
        (void)Vpd9SaveSurface (A, D, D->Vpp.SlotSurface[H.ShowExistingRef], Name);
      }
      Vpd9FileFail (Run, OutIndex, OutputWhy);
    }
    if (First != 0) {
      Vpd9DiagRowsLine (D, 0, 0u, Name);   /* 这一帧没有提交，表面没有按本帧填 0xCD */
    }
    return;
  }

  {
    VPP9_HEADER   H;
    VPP9_DXVA     Dxva;
    VPD9_FRAME_IN In;
    VPD9_RESULT   Res;
    int           Hidden;

    if (Vpp9ParseHeader (Vf->Data, Vf->Bytes, &D->Vpp.Slots, &H) != VPP9_OK) {
      Test (Name, 0, "the uncompressed header could not be parsed (see the INFO lines above)");
      Info ("%s: Vpp9ParseHeader failed: %s = %u", Name, (H.ErrField != NULL) ? H.ErrField : "?", H.ErrValue);
      if (Vf->ShowFrame != 0u) {
        Vpd9FileNoDigest (Run);
      }
      Vpd9FileFail (Run, OutIndex, "the uncompressed header could not be parsed (see the INFO lines above)");
      if (First != 0) {
        Vpd9DiagRowsLine (D, 0, 0u, Name);
      }
      return;
    }
    if (Vpp9FrameBuild (&H, Vf->Bytes, &D->Vpp, &Dxva) != VPP9_OK) {
      Test (Name, 0, "the DXVA structures could not be filled (see the INFO lines above)");
      if (Vf->ShowFrame != 0u) {
        Vpd9FileNoDigest (Run);
      }
      Vpd9FileFail (Run, OutIndex, "the DXVA structures could not be filled (see the INFO lines above)");
      if (First != 0) {
        Vpd9DiagRowsLine (D, 0, 0u, Name);
      }
      return;
    }
    Hidden = (Vf->ShowFrame == 0u);
    memset (&In, 0, sizeof (In));
    In.Dxva = &Dxva;
    In.StreamData = Vf->Data;
    In.StreamBytes = Vf->Bytes;
    memset (&Res, 0, sizeof (Res));
    (void)Vpd9Frame (A, D, &In, &Res, 0, 0);    /* -file 与 -md5：不逐帧读内核日志，失败时回读一次 */

    OutputWhy[0] = '\0';
    if (Hidden == 0) {
      if (Res.R.SurfaceIndexOk != 0) {
        Vpd9FileView (D, Res.R.SurfaceIndex, H.Width, H.Height, &View);
        VdcHashFrame (&Run->Hash, &View, Digest);
        VpaMd5Hex (Digest, Hex);
        OutputOk = Vpd9FileCompare (Run, OutIndex, Hex, OutputWhy, sizeof (OutputWhy));
        VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
        if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
          Info ("%s: conf: output frame %u equals expected frame %u", Run->Name, (unsigned)OutIndex,
                (unsigned)Run->Verdict.FirstBadInWhole);
        }
      } else {
        OutputOk = 0;
        Vpd9FileNoDigest (Run);
        snprintf (OutputWhy, sizeof (OutputWhy), "surface index %u out of range (the pool holds %u)",
                  Res.R.SurfaceIndex, (unsigned)VPP9_MAX_SURFACES);
      }
    }
    Ok = Vpd9FrameReport (A, D, &Res, Vf->Bytes, Name, OutputOk, OutputWhy, First, Why, sizeof (Why));
    if (Ok == 0) {
      Vpd9FileFail (Run, OutIndex, Why);
    }
  }
}

/* 一段逐帧解完：TEST 名与内置段相同（"<段名>-<帧号>"，帧号是解码序）。 */
static inline void
Vpd9FileRunSeg (APP *A, VPD9_DEC *D, const VDV_VP9_SEGMENT *Seg, VPD9_FILE_RUN *Run)
{
  uint32_t F;

  for (F = 0u; F < Seg->FrameCount; F++) {
    char Name[128];

    snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, F);
    Vpd9FileFrameTest (A, D, &Seg->Frames[F], Name, Run, (F == 0u) ? 1 : 0);
  }
}

/* 一段收尾：整段上下文收尾，并按整段 MD5 判"设计总述"第 5 条第 4 项。 */
static inline void
Vpd9FileRunEnd (VPD9_FILE_RUN *Run, uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  VdcHashStreamFinal (&Run->Hash, Digest);
  VdcVerdictEnd (&Run->Verdict, Run->Expect, Digest);
}

/*
 * -vp9 组：三段向量逐段、逐帧。每段开始之前上一次提交回了 0xC01E0200 时重建设备
 * （VpSegmentDevice），拆掉旧缓冲重建一段的解码缓冲、重写缺省表、两份跨帧状态清成
 * 初值；段内的帧仍按原设备提交。TEST 名是 "<段名>-<帧号>"（段名自带 vp9- 前缀）。
 */
static void
RunVp9Group (APP *A)
{
  uint32_t S;

  for (S = 0u; S < VDV_VP9_SEGMENT_COUNT; S++) {
    const VDV_VP9_SEGMENT *Seg = &k_vdv_vp9_segments[S];
    VPD9_DEC               D;
    char                   Tag[96];
    uint32_t               F;
    int                    InitOk;

    snprintf (Tag, sizeof (Tag), "%s", Seg->Name);
    if (VpSegmentDevice (A, Tag) == 0) {
      Info ("%s: the device could not be rebuilt", Tag);
      for (F = 0u; F < Seg->FrameCount; F++) {
        char Name[128];

        snprintf (Name, sizeof (Name), "%s-%u", Tag, F);
        Test (Name, 0, "the device was in error after an earlier frame and could not be rebuilt "
              "(see the INFO lines above)");
      }
      continue;
    }
    InitOk = Vpd9DecInit (A, &D, Seg);
    if (InitOk == 0) {
      Info ("%s: the decode buffers could not be created", Tag);
      for (F = 0u; F < Seg->FrameCount; F++) {
        char Name[128];

        snprintf (Name, sizeof (Name), "%s-%u", Tag, F);
        Test (Name, 0, "the decode buffers could not be created (see the INFO lines above)");
      }
      continue;
    }
    (void)Vpd9ValidateSegment (A, &D, Seg);
    Vpd9DecDestroy (A, &D);
  }
}

/* 持续负载只选像素数最多的一段。初始校验之后按完整段循环；最后一遍的输出表面保留到
 * 循环结束，仅对这遍的最后一帧读回并计算 CRC。 */
static void
RunVp9Load (APP *A, uint32_t Seconds)
{
  const VDV_VP9_SEGMENT *Seg = &k_vdv_vp9_segments[0];
  const VDV_VP9_FRAME   *LastVf;
  VPD9_DEC               D;
  ULONGLONG              Start;
  ULONGLONG              ElapsedMs;
  uint64_t               Frames = 0u;
  uint64_t               Passes = 0u;
  uint64_t               FenceTotal = 0u;
  DWORD                  FenceMax = 0u;
  uint32_t               FinalSurface = 0u;
  char                   Why[512];
  uint32_t               S;
  int                    Ok = 1;

  for (S = 1u; S < VDV_VP9_SEGMENT_COUNT; S++) {
    const VDV_VP9_SEGMENT *Candidate = &k_vdv_vp9_segments[S];
    uint64_t               Pixels = (uint64_t)Candidate->Width * Candidate->Height;
    uint64_t               Selected = (uint64_t)Seg->Width * Seg->Height;

    if (Pixels > Selected) {
      Seg = Candidate;
    }
  }
  LastVf = &Seg->Frames[Seg->FrameCount - 1u];
  Why[0] = '\0';
  printf ("INFO load: vp9 segment %s %ux%u, %u s, pid %lu\n", Seg->Name, (unsigned)Seg->Width,
          (unsigned)Seg->Height, (unsigned)Seconds, (unsigned long)GetCurrentProcessId ());
  if (VpSegmentDevice (A, Seg->Name) == 0) {
    Test ("load_vp9", 0, "the device could not be prepared for the load segment (see the INFO lines above)");
    return;
  }
  if (Vpd9DecInit (A, &D, Seg) == 0) {
    Test ("load_vp9", 0, "the decode buffers could not be created (see the INFO lines above)");
    return;
  }
  if (Vpd9ValidateSegment (A, &D, Seg) == 0) {
    Test ("load_vp9", 0, "the initial validation failed (the first reason is in the FAIL lines above)");
    Vpd9DecDestroy (A, &D);
    return;
  }

  Start = GetTickCount64 ();
  for (;;) {
    uint32_t F;

    for (F = 0u; F < Seg->FrameCount; F++) {
      const VDV_VP9_FRAME *Vf = &Seg->Frames[F];
      VPP9_HEADER          H;
      VPP9_DXVA            Dxva;
      VPD9_FRAME_IN        In;
      VPD9_RESULT          Res;
      int                  FrameOk;
      int                  Rc;

      if (Vf->ShowExisting != 0u) {
        snprintf (Why, sizeof (Why), "frame %u is show_existing_frame; the load loop requires submitted frames", F);
        Ok = 0;
        goto Done;
      }
      Rc = Vpp9ParseHeader (Vf->Data, Vf->Bytes, &D.Vpp.Slots, &H);
      if (Rc != VPP9_OK) {
        snprintf (Why, sizeof (Why), "frame %u header parse failed: %s = %u (error %d)", F,
                  (H.ErrField != NULL) ? H.ErrField : "?", H.ErrValue, Rc);
        Ok = 0;
        goto Done;
      }
      Rc = Vpp9FrameBuild (&H, Vf->Bytes, &D.Vpp, &Dxva);
      if (Rc != VPP9_OK) {
        snprintf (Why, sizeof (Why), "frame %u DXVA build failed (error %d)", F, Rc);
        Ok = 0;
        goto Done;
      }
      memset (&In, 0, sizeof (In));
      In.Dxva = &Dxva;
      In.StreamData = Vf->Data;
      In.StreamBytes = Vf->Bytes;
      FrameOk = Vpd9Frame (A, &D, &In, &Res, 1, 1);
      FenceTotal += Res.R.FenceMs;
      if (Res.R.FenceMs > FenceMax) {
        FenceMax = Res.R.FenceMs;
      }
      if (FrameOk == 0) {
        if (Res.EarlyWhy != NULL) {
          snprintf (Why, sizeof (Why), "frame %u: %s", F, Res.EarlyWhy);
        } else if (Res.R.BuildCode != 0u) {
          snprintf (Why, sizeof (Why), "frame %u: library refused %s = %u (%s)", F,
                    (Res.R.Field != NULL) ? Res.R.Field : "?", Res.R.FieldValue,
                    vcodec_vp9_reason_name (Res.R.BuildCode));
        } else if (Res.R.SubmitOk == 0) {
          snprintf (Why, sizeof (Why), "frame %u submit failed nt=%s (entries %u, addresses %u)", F,
                    NtStr (Res.R.SubmitNt), Res.R.Entries, Res.R.AddrEntries);
        } else {
          snprintf (Why, sizeof (Why), "frame %u fence %llu wait failed after %lu ms (signal nt=%s)", F,
                    (unsigned long long)Res.R.FenceValue, (unsigned long)Res.R.FenceMs, NtStr (Res.R.SignalNt));
        }
        Ok = 0;
        goto Done;
      }
      Frames++;
      if (F == (Seg->FrameCount - 1u)) {
        FinalSurface = Res.R.SurfaceIndex;
      }
    }
    Passes++;
    if ((GetTickCount64 () - Start) >= ((ULONGLONG)Seconds * 1000u)) {
      break;
    }
  }

Done:
  ElapsedMs = GetTickCount64 () - Start;
  if (Ok != 0) {
    uint32_t Crc;

    if (FinalSurface >= VPP9_MAX_SURFACES) {
      snprintf (Why, sizeof (Why), "final frame %u surface index %u is out of range", Seg->FrameCount - 1u,
                FinalSurface);
      Ok = 0;
    } else {
      Crc = Vpd9SurfaceCrc (&D, FinalSurface);
      if (Crc != LastVf->Crc32) {
        snprintf (Why, sizeof (Why), "final frame %u crc 0x%08X differs from expected 0x%08X",
                  Seg->FrameCount - 1u, Crc, LastVf->Crc32);
        Ok = 0;
      }
    }
  }
  printf ("INFO load: %llu frames in %llu ms (%.3f fps), fence wait %llu ms total, max %lu ms, passes %llu\n",
          (unsigned long long)Frames, (unsigned long long)ElapsedMs,
          (ElapsedMs != 0u) ? ((double)Frames * 1000.0 / (double)ElapsedMs) : 0.0,
          (unsigned long long)FenceTotal, (unsigned long)FenceMax, (unsigned long long)Passes);
  Test ("load_vp9", Ok, (Ok != 0) ? "" : Why);
  Vpd9DecDestroy (A, &D);
}

/* ---- -dump：固定假地址、不碰 GPU -------------------------------------------------------------------------------- */

/* 一段在假地址上的排法：码流、上下文、段图、行缓冲、每帧块各一段，每个表面一段
   （数据区之后按 128 字节对齐放 colmv）。地址从 0x20000000 起，每块之间按 4 KiB 对齐。 */
typedef struct {
  uint64_t          StreamGpu;
  uint64_t          CtxGpu;
  uint64_t          SegMapGpu;
  uint64_t          RcbGpu;
  uint64_t          PerFrameGpu;
  uint32_t          LumaGpu[VPP9_MAX_SURFACES];
  uint32_t          ColmvGpu[VPP9_MAX_SURFACES];
  VCODEC_VP9_LAYOUT Layout;
  uint32_t          Stride;
  uint32_t          HeightAligned;
  uint32_t          BitDepth;
} VPD9_DUMP;

/* 按库的布局给这一段分配假地址。返回 1 = 成功，越出 0xFFE00000 时失败。 */
static inline int
Vp9DumpBlocks (const VDV_VP9_SEGMENT *Seg, VPD9_DUMP *B, uint32_t *MaxStreamOut)
{
  uint64_t Cursor = VP_DUMP_BASE;
  uint64_t ColmvOff;
  uint32_t MaxStream = 0u;
  uint32_t I;

  memset (B, 0, sizeof (*B));
  B->BitDepth = (Seg->Profile == 2u) ? VCODEC_VP9_BIT_DEPTH_10 : VCODEC_VP9_BIT_DEPTH_8;
  B->Stride = Vpd9Stride (Seg->Width, B->BitDepth);
  B->HeightAligned = Vpd9HeightAligned (Seg->Height);
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (Seg->Frames[I].Bytes > MaxStream) {
      MaxStream = Seg->Frames[I].Bytes;
    }
  }
  *MaxStreamOut = MaxStream;
  if (vcodec_vp9_layout (Seg->Width, Seg->Height, B->BitDepth, B->Stride, B->HeightAligned,
                         MaxStream, &B->Layout, NULL) != VCODEC_VP9_LAYOUT_OK) {
    Info ("dump: %s: the library refused the buffer layout", Seg->Name);
    return 0;
  }
  B->StreamGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.StreamSize, VPD_PAGE_BYTES);
  B->CtxGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.CtxSize, VPD_PAGE_BYTES);
  B->SegMapGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.SegMapSize, VPD_PAGE_BYTES);
  B->RcbGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.RcbSize, VPD_PAGE_BYTES);
  B->PerFrameGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.PerFrameSize, VPD_PAGE_BYTES);
  ColmvOff = ((B->Layout.SurfaceSize + VPD_SURFACE_ALIGN - 1u) / VPD_SURFACE_ALIGN) * VPD_SURFACE_ALIGN;
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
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

/* -dump 的一段在 -c 数据文件里的一帧：库成功出表之后存下这四样加出参，段的循环结束
   之后按数组写出。Delta 是每帧块写出的差分表（偏移 0 起 8192 字节），Table 是整张
   RKG_VID_SUB_PRIV。 */
typedef struct {
  DXVA_PicParams_VP9   Pic;
  DXVA_Slice_VPx_Short Slice;
  const uint8_t       *Stream;   /* 这一帧的码流字节：库的单测重建码流缓冲去解压缩头 */
  uint32_t             Bytes;    /* 码流长度，与向量头里这一帧的 Bytes 相同 */
  uint8_t              Delta[VCODEC_VP9_DELTA_SIZE];
  uint8_t              Table[RKG_VID_SUB_PRIV_SIZE];
  VCODEC_VP9_BUILD_OUT Out;
  uint32_t             FrameNo;
} VPD9_DUMP_FRAME;

/* 段名转 C 标识符：'-' 换 '_'，其余原样（段名只有小写字母、数字与 '-'）。 */
static void
Vp9DumpCTag (const char *Name, char *Out, size_t Cap)
{
  size_t I;

  for (I = 0u; (I + 1u < Cap) && (Name[I] != '\0'); I++) {
    Out[I] = (Name[I] == '-') ? '_' : Name[I];
  }
  Out[I] = '\0';
}

/* 把这一段的地址、各块大小与每帧的 DXVA、帧长、差分表、写表与出参写成 C 数组。数组以
   段名加前缀命名，字节按每行 16 个写出；测试按 sizeof 重组成结构。stream_bytes 与
   show_existing 按全部帧各占一位（show_existing 的帧不提交，其余数组只含提交的帧）。 */
static void
Vp9DumpWriteC (FILE *C, const VDV_VP9_SEGMENT *Seg, const VPD9_DUMP *B,
               const VPD9_DUMP_FRAME *Fr, uint32_t FrameCount)
{
  char     CTag[64];
  uint32_t I;
  uint32_t Submitted = 0u;

  Vp9DumpCTag (Seg->Name, CTag, sizeof (CTag));
  for (I = 0u; I < Seg->FrameCount; I++) {
    Submitted += (Seg->Frames[I].ShowExisting != 0u) ? 0u : 1u;
  }
  fprintf (C, "\n/* %s：%ux%u，%u 帧（提交 %u 帧），地址从 0x%llX 起；每帧的码流长度见 stream_bytes。 */\n",
           Seg->Name, Seg->Width, Seg->Height, Seg->FrameCount, Submitted, (unsigned long long)VP_DUMP_BASE);
  fprintf (C, "static const uint32_t k_dump_%s_stream_gpu = 0x%08llXu;\n", CTag,
           (unsigned long long)B->StreamGpu);
  fprintf (C, "static const uint32_t k_dump_%s_ctx_gpu = 0x%08llXu;\n", CTag, (unsigned long long)B->CtxGpu);
  fprintf (C, "static const uint32_t k_dump_%s_segmap_gpu = 0x%08llXu;\n", CTag, (unsigned long long)B->SegMapGpu);
  fprintf (C, "static const uint32_t k_dump_%s_rcb_gpu = 0x%08llXu;\n", CTag, (unsigned long long)B->RcbGpu);
  fprintf (C, "static const uint32_t k_dump_%s_perframe_gpu = 0x%08llXu;\n", CTag,
           (unsigned long long)B->PerFrameGpu);
  fprintf (C, "static const uint32_t k_dump_%s_stride = %uu;\n", CTag, B->Stride);
  fprintf (C, "static const uint32_t k_dump_%s_height_aligned = %uu;\n", CTag, B->HeightAligned);
  fprintf (C, "static const uint32_t k_dump_%s_bit_depth = %uu;\n", CTag, B->BitDepth);
  fprintf (C, "static const uint32_t k_dump_%s_width = %uu;\n", CTag, Seg->Width);
  fprintf (C, "static const uint32_t k_dump_%s_height = %uu;\n", CTag, Seg->Height);
  fprintf (C, "static const uint32_t k_dump_%s_luma_gpu[%uu] = {", CTag, (unsigned)VPP9_MAX_SURFACES);
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
    fprintf (C, " 0x%08Xu%s", B->LumaGpu[I], (I + 1u == VPP9_MAX_SURFACES) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_colmv_gpu[%uu] = {", CTag, (unsigned)VPP9_MAX_SURFACES);
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
    fprintf (C, " 0x%08Xu%s", B->ColmvGpu[I], (I + 1u == VPP9_MAX_SURFACES) ? "" : ",");
  }
  fprintf (C, " };\n");
  /* 各块的大小（字节），由库的 vcodec_vp9_layout 按上面的宽、高、行距与对齐高度算出 */
  fprintf (C, "static const uint32_t k_dump_%s_stream_size = %uu;\n", CTag, (unsigned)B->Layout.StreamSize);
  fprintf (C, "static const uint32_t k_dump_%s_ctx_size = %uu;\n", CTag, (unsigned)B->Layout.CtxSize);
  fprintf (C, "static const uint32_t k_dump_%s_segmap_size = %uu;\n", CTag, (unsigned)B->Layout.SegMapSize);
  fprintf (C, "static const uint32_t k_dump_%s_rcb_size = %uu;\n", CTag, (unsigned)B->Layout.RcbSize);
  fprintf (C, "static const uint32_t k_dump_%s_perframe_size = %uu;\n", CTag, (unsigned)B->Layout.PerFrameSize);
  fprintf (C, "static const uint32_t k_dump_%s_surface_size = %uu;\n", CTag, (unsigned)B->Layout.SurfaceSize);
  fprintf (C, "static const uint32_t k_dump_%s_colmv_size = %uu;\n", CTag, (unsigned)B->Layout.ColmvSize);
  fprintf (C, "static const uint32_t k_dump_%s_stream_bytes[] = {", CTag);
  for (I = 0u; I < Seg->FrameCount; I++) {
    fprintf (C, " %uu%s", Seg->Frames[I].Bytes, (I + 1u == Seg->FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_show_existing[] = {", CTag);
  for (I = 0u; I < Seg->FrameCount; I++) {
    fprintf (C, " %uu%s", (Seg->Frames[I].ShowExisting != 0u) ? 1u : 0u, (I + 1u == Seg->FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  /* 每帧的码流字节：stream_data 把提交帧的原始码流按提交顺序首尾相接排成一份，
     stream_off 的第 i 项是第 i 帧在 data 里的起点、第 FrameCount 项是总长（帧数加一
     项）。压缩头是布尔码流，库的单测要原始字节才能重建库的输入，帧长数组只有长度
     不够。帧号在注释里，与 pic、slice、delta、table 同一排法。 */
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
      /* VpCBytes 在每帧的最后一个字节后不写逗号（它是给 2D 数组用的），平铺
         数组在帧与帧之间自己补一个，逗号另起一行 */
      fprintf (C, "  ,\n");
    }
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint8_t k_dump_%s_pic[][sizeof (DXVA_PicParams_VP9)] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, (const uint8_t *)&Fr[I].Pic, sizeof (Fr[I].Pic), "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint8_t k_dump_%s_slice[][sizeof (DXVA_Slice_VPx_Short)] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, (const uint8_t *)&Fr[I].Slice, sizeof (Fr[I].Slice), "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  /* 每帧块写出的差分表：vcodec_vp9_build 写进 PerFrameCpu 偏移 0 起的 8192 字节 */
  fprintf (C, "\nstatic const uint8_t k_dump_%s_delta[][VCODEC_VP9_DELTA_SIZE] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].FrameNo);
    VpCBytes (C, Fr[I].Delta, VCODEC_VP9_DELTA_SIZE, "    ");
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

  fprintf (C, "\nstatic const uint32_t k_dump_%s_out_ctx[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.Ctx, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_ctx_valid[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.CtxValid, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_seg_rotate[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.SegRotate, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_missing_mask[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " 0x%Xu%s", Fr[I].Out.MissingMask, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
}

/* -dump -c 的 VP9 数据文件路径：与 -c 给的 H.264 数据文件同目录，固定名
   vcodec_vp9_vectors_data.h。-c 没给目录成分时落在当前目录。 */
static void
Vp9DumpDataPath (const char *DumpFile, char *Out, size_t Cap)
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
  snprintf (Out, Cap, "%.*svcodec_vp9_vectors_data.h", (int)I, DumpFile);
}

/* -dump -c 的 VP9 部分：打开数据文件（与 -c 的文件同目录的 vcodec_vp9_vectors_data.h），
   写文件头与三段；C 为空时只打印。返回 1 = 全部成功。 */
static int Vp9DumpSegment (APP *A, const VDV_VP9_SEGMENT *Seg, FILE *C);

static int
Vp9DumpOpen (APP *A)
{
  FILE    *C = NULL;
  char     Path[520];
  uint32_t S;
  int      Ok = 1;

  if (A->DumpFile[0] != '\0') {
    Vp9DumpDataPath (A->DumpFile, Path, sizeof (Path));
    C = fopen (Path, "wb");
    if (C == NULL) {
      Info ("dump: cannot open %s for writing", Path);
      return 0;
    }
    /* 生成命令写固定形式（与向量头同一写法）：不把调用给的路径抄进头文件，换机器、换工作树
       或加 -mem 时头文件内容不变。 */
    fprintf (C, "/*\n"
                " * Copyright © 2026 Meari\n"
                " * SPDX-License-Identifier: MIT AND BSD-3-Clause\n"
                " *\n"
                " * 码流部分：Copyright (c) 2010, The WebM Project authors（BSD-3-Clause）\n"
                " */\n\n"
                "/*\n"
                " * 由 vdecprobe -dump -c 生成，不要手改；原样覆盖 mesa 树的\n"
                " * src/rockchip/vcodec/vcodec_vp9_vectors_data.h（vcodec_vp9_vectors_test.c 按这些数组\n"
                " * 重建同一份输入，再逐帧与库的输出核对）。\n"
                " * 生成命令：mesa\\tests\\out\\x64\\vdecprobe.exe -dump -c <vcodec_h264_vectors_data.h>\n"
                " * 向量：libvpx v1.17.0 一致性码流（vp90-2-09-lf_deltas、vp90-2-02-size-66x66、\n"
                " * vp92-2-20-10bit-yuv420）；写表由 vcodec_vp9 出表，头的 magic 与版本是\n"
                " * RKG_VID_SUB_PRIV_MAGIC 与 RKG_VID_SUB_PRIV_VERSION。地址从 0x%llX 起，每块之间按\n"
                " * 4 KiB 对齐。数组按段名加前缀命名（k_dump_<段名>_*），以字节写出，测试按 sizeof\n"
                " * 重组成结构，不依赖编译器的字段次序。每帧一行，帧号在注释里；每帧带\n"
                " * DXVA_PicParams_VP9 与 DXVA_Slice_VPx_Short（pic、slice）、这一帧的码流字节\n"
                " * （stream_data 按提交顺序首尾相接，起点在 stream_off）、帧长（stream_bytes，全部\n"
                " * 帧各占一位）、每帧块写出的差分表（delta）与整张写表（table），以及库的出参\n"
                " * （out_ctx、out_ctx_valid、out_seg_rotate、out_missing_mask）。show_existing_frame 的\n"
                " * 帧不提交、不出写表，只有 stream_bytes 与 show_existing 里有它。\n"
                " */\n\n"
                "#ifndef VCODEC_VP9_VECTORS_DATA_H\n"
                "#define VCODEC_VP9_VECTORS_DATA_H\n\n"
                "#include <stdint.h>\n"
                "#include <windows.h>\n"
                "#include <dxva.h>\n"
                "#include <rk3588gpu_wddm.h>\n"
                "#include <vcodec_vp9.h>\n\n", (unsigned long long)VP_DUMP_BASE);
  }
  for (S = 0u; S < VDV_VP9_SEGMENT_COUNT; S++) {
    if (Vp9DumpSegment (A, &k_vdv_vp9_segments[S], C) == 0) {
      Ok = 0;
    }
  }
  if (C != NULL) {
    fprintf (C, "#endif /* VCODEC_VP9_VECTORS_DATA_H */\n");
    if (fclose (C) != 0) {
      Info ("dump: writing %s failed", Path);
      Ok = 0;
    } else if (Ok != 0) {
      Info ("dump: the VP9 data file was written to %s", Path);
    }
  }
  return Ok;
}

/* -dump 的一段：假地址上调用库出写表，打印每帧的 DXVA 与写表；C 非 NULL 时把这一段的
   输入与库的输出存进数据文件（帧先暂存，段的循环结束后按数组写出）。返回 1 = 全部
   成功。不建设备、不提交。 */
static int
Vp9DumpSegment (APP *A, const VDV_VP9_SEGMENT *Seg, FILE *C)
{
  VPD9_DUMP          B;
  VCODEC_VP9_STATE   St;
  VPP9_STATE         Vpp;
  VCODEC_VP9_SURFACE Surfaces[VPD9_SURFACE_TABLE];
  VCODEC_VP9_BUILD_IN Bi;
  VCODEC_VP9_ERROR   Ve;
  VPD9_DUMP_FRAME   *Fr = NULL;
  uint32_t           FrameCount = 0u;
  uint8_t           *StreamCpu;
  uint8_t           *PerFrameCpu;
  char               Name[96];
  uint32_t           MaxStream = 0u;
  uint32_t           I;
  uint32_t           J;
  uint32_t           AddrCount;
  int                Ok = 1;

  snprintf (Name, sizeof (Name), "%s", Seg->Name);   /* 段名自带 vp9- 前缀（vp9-conf-…） */
  if (Vp9DumpBlocks (Seg, &B, &MaxStream) == 0) {
    for (I = 0u; I < Seg->FrameCount; I++) {
      char T[128];

      snprintf (T, sizeof (T), "dump-%s-%u", Name, I);
      Test (T, 0, "the fake addresses or the buffer layout do not fit (see the INFO lines above)");
    }
    return 0;
  }
  StreamCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.StreamSize);
  PerFrameCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.PerFrameSize);
  if ((StreamCpu == NULL) || (PerFrameCpu == NULL)) {
    Info ("dump: %s: calloc failed for the stream or per-frame buffer", Name);
    free (StreamCpu);
    free (PerFrameCpu);
    for (I = 0u; I < Seg->FrameCount; I++) {
      char T[128];

      snprintf (T, sizeof (T), "dump-%s-%u", Name, I);
      Test (T, 0, "calloc failed for the dump buffers");
    }
    return 0;
  }
  memset (Surfaces, 0, sizeof (Surfaces));
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
    Surfaces[I].YAddress = B.LumaGpu[I];
    Surfaces[I].ColmvAddress = B.ColmvGpu[I];
    Surfaces[I].Stride = B.Stride;
    Surfaces[I].HeightAligned = B.HeightAligned;
    Surfaces[I].BitDepth = B.BitDepth;
    Surfaces[I].Width = Seg->Width;
    Surfaces[I].Height = Seg->Height;
  }
  if (vcodec_vp9_state_init (&St) != VCODEC_VP9_STATE_OK) {
    Info ("dump: %s: vcodec_vp9_state_init failed", Name);
    free (StreamCpu);
    free (PerFrameCpu);
    return 0;
  }
  Vpp9StateInit (&Vpp);
  Info ("dump: %s: %u frame(s), %ux%u bit depth %u; fake addresses from 0x%llX: stream 0x%llX, context 0x%llX, "
        "segment map 0x%llX, row buffer 0x%llX, per-frame 0x%llX, surfaces from 0x%08X (colmv at +%llu)",
        Name, Seg->FrameCount, Seg->Width, Seg->Height, B.BitDepth, (unsigned long long)VP_DUMP_BASE,
        (unsigned long long)B.StreamGpu, (unsigned long long)B.CtxGpu, (unsigned long long)B.SegMapGpu,
        (unsigned long long)B.RcbGpu, (unsigned long long)B.PerFrameGpu, B.LumaGpu[0],
        (unsigned long long)(((B.Layout.SurfaceSize + VPD_SURFACE_ALIGN - 1u) / VPD_SURFACE_ALIGN) *
                             VPD_SURFACE_ALIGN));
  if (A->DumpMem != 0) {
    /* 块图：码流、上下文、段图、行缓冲、每帧块各一块，十块表面各一块（数据区之后是它自己的 colmv）。 */
    char     BlockName[32];
    uint64_t ColmvOff = (((B.Layout.SurfaceSize + VPD_SURFACE_ALIGN - 1u) / VPD_SURFACE_ALIGN) *
                          VPD_SURFACE_ALIGN);

    VpMemMap (Name, "stream", B.StreamGpu, B.Layout.StreamSize);
    VpMemMap (Name, "ctx", B.CtxGpu, B.Layout.CtxSize);
    VpMemMap (Name, "segmap", B.SegMapGpu, B.Layout.SegMapSize);
    VpMemMap (Name, "rcb", B.RcbGpu, B.Layout.RcbSize);
    VpMemMap (Name, "perframe", B.PerFrameGpu, B.Layout.PerFrameSize);
    for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
      snprintf (BlockName, sizeof (BlockName), "surface[%u]", I);
      VpMemMap (Name, BlockName, B.LumaGpu[I], ColmvOff + B.Layout.ColmvSize);
    }
  }
  /* 每段第一帧的读数行（不论成败都写）。-dump 不解码，表面没有数据：写数是 0，这一行
     在电脑上固定格式；板上由 -vp9 组按真实解码后的表面读数（Vpd9DiagRowsLine）。 */
  {
    uint32_t First = ((Seg->Height + 15u) / 16u) * 16u;
    uint32_t FirstUv = ((Seg->Height / 2u + 15u) / 16u) * 16u;
    uint32_t Yt = (First < B.HeightAligned) ? (B.HeightAligned - First) : 0u;
    uint32_t Ut = (FirstUv < (B.HeightAligned / 2u)) ? (B.HeightAligned / 2u - FirstUv) : 0u;

    Info ("dump: %s: frame 0: diag: rows written below the 16-row aligned height: y 0/%u, uv 0/%u "
          "(nothing is decoded here; the -vp9 group reads the counts after a real decode)", Name, Yt, Ut);
  }
  if (C != NULL) {
    Fr = (VPD9_DUMP_FRAME *)calloc ((size_t)Seg->FrameCount, sizeof (VPD9_DUMP_FRAME));
    if (Fr == NULL) {
      Info ("dump: %s: calloc failed for the frame store of the data file", Name);
      Ok = 0;
    }
  }

  for (I = 0u; I < Seg->FrameCount; I++) {
    const VDV_VP9_FRAME *Vf = &Seg->Frames[I];
    VPP9_HEADER          H;
    VPP9_DXVA            Dxva;
    RKG_VID_SUB_PRIV     Sp;
    VCODEC_VP9_BUILD_OUT Bo;
    char                 T[128];

    snprintf (T, sizeof (T), "dump-%s-%u", Name, I);
    if (Vf->ShowExisting != 0u) {
      /* 不提交、不出写表：判据在 -vp9 组按它所指表面的 CRC 算（生成的向量没有这种帧） */
      Info ("dump: %s frame %u: show_existing_frame is not submitted, no write table", Name, I);
      continue;
    }
    if (Vpp9ParseHeader (Vf->Data, Vf->Bytes, &Vpp.Slots, &H) != VPP9_OK) {
      Info ("dump: %s frame %u: Vpp9ParseHeader failed: %s = %u", Name, I,
            (H.ErrField != NULL) ? H.ErrField : "?", H.ErrValue);
      Test (T, 0, "the uncompressed header could not be parsed (see the INFO lines above)");
      Ok = 0;
      continue;
    }
    if (Vpp9FrameBuild (&H, Vf->Bytes, &Vpp, &Dxva) != VPP9_OK) {
      Info ("dump: %s frame %u: Vpp9FrameBuild failed", Name, I);
      Test (T, 0, "the DXVA structures could not be filled (see the INFO lines above)");
      Ok = 0;
      continue;
    }
    memset (StreamCpu, 0, (size_t)B.Layout.StreamSize);
    memcpy (StreamCpu, Vf->Data, Vf->Bytes);
    memset (&Bi, 0, sizeof (Bi));
    memset (&Bo, 0, sizeof (Bo));
    Bi.Pic = &Dxva.Pic;
    Bi.Slices = &Dxva.Slice;
    Bi.SliceCount = 1u;
    Bi.StreamGpu = (uint32_t)B.StreamGpu;
    Bi.StreamCpu = StreamCpu;
    Bi.StreamCapacity = (uint32_t)B.Layout.StreamSize;
    Bi.Surfaces = Surfaces;
    Bi.OutputStride = B.Stride;
    Bi.OutputHeight = B.HeightAligned;
    Bi.CtxGpu = (uint32_t)B.CtxGpu;
    Bi.SegMapGpu = (uint32_t)B.SegMapGpu;
    Bi.RcbGpu = (uint32_t)B.RcbGpu;
    Bi.PerFrameGpu = (uint32_t)B.PerFrameGpu;
    Bi.PerFrameCpu = PerFrameCpu;
    Bi.ResvStart = VP_DUMP_RESV_START;
    Bi.ResvSize = VP_DUMP_RESV_SIZE;
    Bi.TimeoutThreshold = 0u;
    if (vcodec_vp9_build (&Bi, &St, &Sp, &Bo, &Ve) != VCODEC_VP9_OK) {
      char Why[512];

      snprintf (Why, sizeof (Why), "library refused %s = %u (%s)", (Ve.Field != NULL) ? Ve.Field : "?", Ve.Value,
                vcodec_vp9_reason_name (Ve.Code));
      Test (T, 0, Why);
      Ok = 0;
      continue;
    }
    if (A->Vp9RegsFile[0] != '\0' && Dxva.Pic.frame_type == 0u) {
      VPP9_REG_ADDRS Ra;
      uint32_t Curr = Dxva.Pic.CurrPic.Index7Bits;

      memset (&Ra, 0, sizeof (Ra));
      Ra.StreamGpu = (uint32_t)B.StreamGpu;
      Ra.CtxGpu = (uint32_t)B.CtxGpu;
      Ra.SegMapGpu = (uint32_t)B.SegMapGpu;
      Ra.SegBlockBytes = B.Layout.SegMapBlockSize;
      Ra.RcbGpu = (uint32_t)B.RcbGpu;
      Ra.PerFrameGpu = (uint32_t)B.PerFrameGpu;
      Ra.LumaGpu = B.LumaGpu[Curr];
      Ra.ColmvGpu = B.ColmvGpu[Curr];
      Ra.ResvStart = VP_DUMP_RESV_START;
      Ra.ResvSize = VP_DUMP_RESV_SIZE;
      if (Vpd9RegsLoad (A, (uint32_t)(Seg - k_vdv_vp9_segments), &Ra, &Sp, Name) == 0) {
        Test (T, 0, "the external VP9 register table was rejected (see the INFO lines above)");
        Ok = 0;
        continue;
      }
    }
    AddrCount = 0u;
    for (J = 0u; J < Sp.Count; J++) {
      if ((Sp.Entry[J].Flags & RKG_VID_REG_F_IOVA) != 0u) {
        AddrCount++;
      }
    }
    printf ("DUMP %s frame %u: %ux%u profile=%u %s show=%u intra_only=%u error_resilient=%u; ctx_idx=%u "
            "refresh_ctx=%u parallel=%u reset=%u; tile_cols=%u tile_rows=%u hdr=%u first_part=%u feedback=%u\n",
            Name, I, Dxva.Pic.width, Dxva.Pic.height, (unsigned)Dxva.Pic.profile,
            (Dxva.Pic.wFormatAndPictureInfoFlags & 1u) ? "inter" : "key",
            (unsigned)((Dxva.Pic.wFormatAndPictureInfoFlags >> 1) & 1u),
            (unsigned)((Dxva.Pic.wFormatAndPictureInfoFlags >> 8) & 1u),
            (unsigned)((Dxva.Pic.wFormatAndPictureInfoFlags >> 2) & 1u),
            (unsigned)((Dxva.Pic.wFormatAndPictureInfoFlags >> 9) & 3u),
            (unsigned)((Dxva.Pic.wFormatAndPictureInfoFlags >> 6) & 1u),
            (unsigned)((Dxva.Pic.wFormatAndPictureInfoFlags >> 7) & 1u),
            (unsigned)((Dxva.Pic.wFormatAndPictureInfoFlags >> 11) & 3u),
            (unsigned)Dxva.Pic.log2_tile_cols, (unsigned)Dxva.Pic.log2_tile_rows,
            (unsigned)Dxva.Pic.uncompressed_header_size_byte_aligned, (unsigned)Dxva.Pic.first_partition_size,
            (unsigned)Dxva.Pic.StatusReportFeedbackNumber);
    printf ("DUMP %s frame %u: curr index=%u; refs LAST=%u GOLDEN=%u ALTREF=%u sign_bias=%u/%u/%u; "
            "missing=0x%X seg_rotate=%u read %s\n",
            Name, I, (unsigned)Dxva.Pic.CurrPic.Index7Bits, (unsigned)Dxva.Pic.frame_refs[0].Index7Bits,
            (unsigned)Dxva.Pic.frame_refs[1].Index7Bits, (unsigned)Dxva.Pic.frame_refs[2].Index7Bits,
            (unsigned)Dxva.Pic.ref_frame_sign_bias[1], (unsigned)Dxva.Pic.ref_frame_sign_bias[2],
            (unsigned)Dxva.Pic.ref_frame_sign_bias[3], Bo.MissingMask, Bo.SegRotate,
            (Bo.CtxValid != 0u) ? "context" : "the default table");
    printf ("DUMP %s frame %u: ref_map=%u/%u/%u/%u/%u/%u/%u/%u sizes=", Name, I,
            (unsigned)Dxva.Pic.ref_frame_map[0].Index7Bits, (unsigned)Dxva.Pic.ref_frame_map[1].Index7Bits,
            (unsigned)Dxva.Pic.ref_frame_map[2].Index7Bits, (unsigned)Dxva.Pic.ref_frame_map[3].Index7Bits,
            (unsigned)Dxva.Pic.ref_frame_map[4].Index7Bits, (unsigned)Dxva.Pic.ref_frame_map[5].Index7Bits,
            (unsigned)Dxva.Pic.ref_frame_map[6].Index7Bits, (unsigned)Dxva.Pic.ref_frame_map[7].Index7Bits);
    for (J = 0u; J < 8u; J++) {
      printf ("%ux%u%s", (unsigned)Dxva.Pic.ref_frame_coded_width[J], (unsigned)Dxva.Pic.ref_frame_coded_height[J],
              (J + 1u < 8u) ? "," : "\n");
    }
    printf ("DUMP %s frame %u: qindex=%u ydc=%d uvdc=%d uvac=%d lf=%d sharp=%d delta_en=%u delta_upd=%u "
            "interp=%u hp_mv=%u use_prev=%u; seg enabled=%u update_map=%u temporal=%u abs=%u\n",
            Name, I, (unsigned)Dxva.Pic.base_qindex, (int)Dxva.Pic.y_dc_delta_q, (int)Dxva.Pic.uv_dc_delta_q,
            (int)Dxva.Pic.uv_ac_delta_q, (int)Dxva.Pic.filter_level, (int)Dxva.Pic.sharpness_level,
            (unsigned)(Dxva.Pic.wControlInfoFlags & 1u), (unsigned)((Dxva.Pic.wControlInfoFlags >> 1) & 1u),
            (unsigned)Dxva.Pic.interp_filter, (unsigned)((Dxva.Pic.wFormatAndPictureInfoFlags >> 13) & 1u),
            (unsigned)((Dxva.Pic.wControlInfoFlags >> 2) & 1u),
            (unsigned)(Dxva.Pic.stVP9Segments.wSegmentInfoFlags & 1u),
            (unsigned)((Dxva.Pic.stVP9Segments.wSegmentInfoFlags >> 1) & 1u),
            (unsigned)((Dxva.Pic.stVP9Segments.wSegmentInfoFlags >> 2) & 1u),
            (unsigned)((Dxva.Pic.stVP9Segments.wSegmentInfoFlags >> 3) & 1u));
    printf ("DUMP %s frame %u: slice[0] offset=%u bytes=%u bad_chopping=%u; stream_gpu=0x%08X padded=%llu\n",
            Name, I, (unsigned)Dxva.Slice.BSNALunitDataLocation, (unsigned)Dxva.Slice.SliceBytesInBuffer,
            (unsigned)Dxva.Slice.wBadSliceChopping, (unsigned)B.StreamGpu,
            (unsigned long long)(vcodec_layout_stream_size (Dxva.Slice.SliceBytesInBuffer) + 0x80u));
    printf ("DUMP %s frame %u: entries=%u addresses=%u\n", Name, I, (unsigned)Sp.Count, AddrCount);
    for (J = 0u; J < Sp.Count; J++) {
      printf ("DUMP %s frame %u: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", Name, I, J,
              (unsigned)Sp.Entry[J].Reg, (unsigned)Sp.Entry[J].Flags, (unsigned)Sp.Entry[J].Value);
    }
    if (A->DumpMem != 0) {
      /* 差分表在每帧块的偏移 0；地址寄存器取值非 0 时才写。 */
      uint32_t Value = VpMemRegValue (&Sp, VPD9_MEM_REG_DELTA);

      if (Value != 0u) {
        VpMemTable (Name, I, "delta", VPD9_MEM_REG_DELTA, Value - B.PerFrameGpu, PerFrameCpu,
                    VCODEC_VP9_DELTA_SIZE);
      }
    }
    if ((C != NULL) && (Fr != NULL)) {
      memcpy (&Fr[FrameCount].Pic, &Dxva.Pic, sizeof (DXVA_PicParams_VP9));
      memcpy (&Fr[FrameCount].Slice, &Dxva.Slice, sizeof (DXVA_Slice_VPx_Short));
      Fr[FrameCount].Stream = Vf->Data;
      Fr[FrameCount].Bytes = Vf->Bytes;
      memcpy (Fr[FrameCount].Delta, PerFrameCpu, VCODEC_VP9_DELTA_SIZE);
      memcpy (Fr[FrameCount].Table, &Sp, RKG_VID_SUB_PRIV_SIZE);
      Fr[FrameCount].Out = Bo;
      Fr[FrameCount].FrameNo = I;
      FrameCount++;
    }
    Test (T, 1, "");
  }
  if ((C != NULL) && (Fr != NULL)) {
    Vp9DumpWriteC (C, Seg, &B, Fr, FrameCount);
  }
  free (Fr);
  free (StreamCpu);
  free (PerFrameCpu);
  return Ok;
}

#endif /* VDECPROBE_VP9DEC_H */
