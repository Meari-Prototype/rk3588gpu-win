/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_vp9.h：解码探针的 VP9 纯逻辑。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件只做不依赖设备的工作，分两部分：
 *   第一部分：
 *   - 按 VP9 附录 B 拆超帧：末字节的最高 3 位是标记 0b110、位 3～4 是每帧长度字段的
 *     字节数减 1、低 3 位是帧数减 1；索引以同一个标记字节开头、以它结尾，夹在中间的
 *     每帧长度按小端整数存放。末字节没有标记时整个缓冲就是一帧。
 *   - 帧标记（两位必须是二进制 10）与 show_existing_frame（重显一个已解出的参考槽，
 *     本探针不提交这样的帧，判据按它指的表面的 CRC 算）。
 *   - 非压缩头解析：帧类型（关键帧、帧间帧、只帧内帧）、尺寸（显式或取自参考槽）、
 *     刷新位（refresh_frame_context 与 frame_parallel_decoding_mode，容错帧码流里不写、
 *     固定为 0 与 1）、三个参考号与符号偏置、interp filter（固定或可切换）、环路滤波
 *     与两组 delta、量化（含无损判定）、段（两棵概率树与四个特性）、tile 列数与行数、
 *     压缩头大小（16 位，非压缩头按字节对齐后的字节数另在 HeaderBytes 里）。
 *   第二部分：
 *   - 跨帧状态 VPP9_STATE：八个参考槽（槽号到表面号与解码尺寸，按帧头的刷新掩码轮换）、
 *     环路滤波两组 delta 与段特性的跨帧有效值（帧内帧与容错帧按规范复位）、段树与段预测
 *     两组概率的跨帧值（只在 update_map 为 1 的帧换新，任何帧都不复位）、上一帧的
 *     显示标志与尺寸、已成功填写的帧数。新帧解进没有被任何参考槽占用的表面（表面池
 *     上限 10）；只在成功时更新状态，失败时不变。
 *   - DXVA 填写 Vpp9FrameBuild：按解出的头与跨帧状态填 DXVA_PicParams_VP9 与
 *     DXVA_Slice_VPx_Short，位次与语义按 SDK 的 dxva.h（frame_refs 填表面号，与
 *     CurrPic、ref_frame_map 同一号空间，无效 127；use_prev_in_find_mv_refs 由主机算）。
 *
 * 语法与次序按 libvpx 的 vp9_decodeframe.c（read_uncompressed_header 与它调用的
 * setup_frame_size、setup_loopfilter、setup_quantization、setup_segmentation、
 * setup_tile_info 等函数）、vp9_tile_common.c（vp9_get_tile_n_bits：tile 列数的上下限）
 * 与 vp9_decoder.c（vp9_parse_superframe_index：超帧索引）；复位语义按 libvpx 的
 * vp9_entropymode.c 的 vp9_setup_past_independence。mesa 前端 va/picture_vp9.c 的同一解析只作对照，不取用
 * 代码。逐项出错的字段名与取值记在 ErrField、ErrValue 里，探针打印时原样带出。
 *
 * 尺寸取自参考槽时，纯函数不含跨帧状态，槽的尺寸由调用方经 VPP9_SLOTS 传入（第二部分
 * 的 VPP9_STATE 里带这一张表）。本文件只有纯函数：不调系统接口、不分配内存、没有全局
 * 可写状态、不建窗口；缓冲由调用方给出。探针与单测两处以 /W4 /WX 编译，函数写成
 * static inline 以免未用到时报未使用函数。
 */

#ifndef VDECPROBE_VP9_H
#define VDECPROBE_VP9_H

#include <windows.h>   /* DXVA 结构用的 UCHAR、USHORT 等基本类型 */
#include <dxva.h>      /* DXVA_PicParams_VP9、DXVA_Slice_VPx_Short（第二部分） */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../driver/rk3588gpu_wddm.h"

enum {
  VPP9_OK          = 0,
  VPP9_ERR_TRUNC   = 1, /* 比特流在语法元素中间结束 */
  VPP9_ERR_SYNTAX  = 2, /* 标记位、保留值或压缩头大小为 0 一类取值不合法 */
  VPP9_ERR_UNSUPPORTED = 3, /* 码流用了本探针不支持的取值（profile 1/3、SRGB） */
  VPP9_ERR_RANGE   = 4  /* 两个头的大小与帧长不一致，或参考槽没有尺寸 */
};

#define VPP9_MAX_FRAMES      8u   /* 一个超帧最多 8 帧（附录 B 的帧数字段只有 3 位） */
#define VPP9_FRAME_MARKER    2u   /* 帧标记的两位固定为二进制 10 */
#define VPP9_SYNC_CODE_0     0x49u
#define VPP9_SYNC_CODE_1     0x83u
#define VPP9_SYNC_CODE_2     0x42u
#define VPP9_KEY_FRAME       0u
#define VPP9_INTER_FRAME     1u
#define VPP9_INTERP_SWITCHABLE   4u  /* interp_filter 为 4 表示逐块可切换 */
#define VPP9_MAX_PROFILES    4u   /* 码流里 profile 编出的取值是 0～4；本探针只解 0 与 2 */
#define VPP9_SEG_LVL_MAX     4u   /* 段特性：0 量化、1 环路滤波、2 参考帧、3 跳过 */
#define VPP9_NO_REF          0xFFFFFFFFu /* 尺寸不来自参考槽（码流里带了显式尺寸） */

/* ---- 位读取器 ---------------------------------------------------------------------------------------------------- */

typedef struct {
  const uint8_t *Data;
  size_t         Bytes;
  size_t         BitPos; /* 下一个要读的位 */
  int            Err;
} VPP9_BITS;

static inline void
Vpp9BitsInit (VPP9_BITS *R, const uint8_t *Data, size_t Bytes)
{
  R->Data   = Data;
  R->Bytes  = Bytes;
  R->BitPos = 0;
  R->Err    = VPP9_OK;
}

/* 读 Count 位，高位在前。Count 不超过 32。出错时置 Err 并返回 0，之后的读不再前进。 */
static inline uint32_t
Vpp9ReadBits (VPP9_BITS *R, unsigned Count)
{
  uint32_t Value = 0;
  unsigned I;

  if (R->Err != VPP9_OK) {
    return 0;
  }
  if ((Count == 0u) || (Count > 32u)) {
    R->Err = VPP9_ERR_SYNTAX;
    return 0;
  }
  if ((R->BitPos + Count) > (R->Bytes * 8u)) {
    R->Err = VPP9_ERR_TRUNC;
    return 0;
  }
  for (I = 0; I < Count; I++) {
    size_t Pos = R->BitPos + I;
    Value = (Value << 1) | ((uint32_t)((R->Data[Pos >> 3] >> (7u - (unsigned)(Pos & 7u))) & 1u));
  }
  R->BitPos += Count;
  return Value;
}

/* 带符号的字段：绝对值在前、符号位在后（vp9_decodeframe.c 的 read_delta_q 等同一次序）。 */
static inline int32_t
Vpp9ReadSigned (VPP9_BITS *R, unsigned Count)
{
  uint32_t Value = Vpp9ReadBits (R, Count);
  uint32_t Sign  = Vpp9ReadBits (R, 1);

  if (R->Err != VPP9_OK) {
    return 0;
  }
  return (Sign != 0u) ? -(int32_t)Value : (int32_t)Value;
}

/* ---- 超帧切分 ---------------------------------------------------------------------------------------------------- */

typedef struct {
  uint32_t    FrameCount;               /* 1～8；整段是一帧时为 1 */
  uint32_t    Offset[VPP9_MAX_FRAMES];  /* 每帧在缓冲里的起点 */
  uint32_t    Bytes[VPP9_MAX_FRAMES];   /* 每帧的字节数，不含超帧索引 */
  uint32_t    IndexBytes;               /* 超帧索引占的字节数；整段是一帧时为 0 */
  const char *ErrField;                 /* 出错时的字段名；成功时为 NULL */
  uint32_t    ErrValue;
} VPP9_SUPERFRAME;

/*
 * 把一段缓冲拆成帧。末字节的最高 3 位是 0b110 时按超帧索引读：帧数、每帧长度字段的
 * 字节数都取自标记字节，索引的开头必须还是这个字节，各帧长度之和加索引必须等于缓冲
 * 长度；任何一个条件不满足都报错（探针要按帧整段提交，不能把坏索引当作一帧交下去）。
 * 末字节没有标记时整个缓冲按一帧处理。
 */
static inline int
Vpp9SplitSuperframe (const uint8_t *Data, size_t Bytes, VPP9_SUPERFRAME *Out)
{
  uint8_t  Marker;
  uint32_t Frames;
  uint32_t Mag;
  uint32_t IndexBytes;
  uint64_t Sum;
  uint32_t I;
  unsigned J;

  memset (Out, 0, sizeof (*Out));
  if (Bytes == 0u) {
    Out->ErrField = "frame data";
    Out->ErrValue = 0u;
    return VPP9_ERR_TRUNC;
  }
  Marker = Data[Bytes - 1u];
  if ((Marker & 0xE0u) != 0xC0u) {
    Out->FrameCount = 1u;
    Out->Offset[0]  = 0u;
    Out->Bytes[0]   = (uint32_t)Bytes;
    return VPP9_OK;
  }
  Frames     = (uint32_t)(Marker & 0x07u) + 1u;
  Mag        = (uint32_t)((Marker >> 3) & 0x03u) + 1u;
  IndexBytes = 2u + (Mag * Frames);
  if (Bytes < (size_t)IndexBytes) {
    Out->ErrField = "superframe index size";
    Out->ErrValue = IndexBytes;
    return VPP9_ERR_SYNTAX;
  }
  if (Data[Bytes - IndexBytes] != Marker) {
    Out->ErrField = "superframe marker";
    Out->ErrValue = Data[Bytes - IndexBytes];
    return VPP9_ERR_SYNTAX;
  }
  Sum = 0u;
  for (I = 0u; I < Frames; I++) {
    const uint8_t *P = Data + (Bytes - IndexBytes) + 1u + (I * Mag);
    uint32_t Sz = 0u;

    for (J = 0; J < Mag; J++) {
      Sz |= (uint32_t)P[J] << (J * 8u);
    }
    if (Sz == 0u) {
      Out->ErrField = "superframe frame size";
      Out->ErrValue = I;
      return VPP9_ERR_SYNTAX;
    }
    Out->Bytes[I] = Sz;
    Sum += Sz;
  }
  if ((Sum + IndexBytes) != (uint64_t)Bytes) {
    Out->ErrField = "superframe frame sizes";
    Out->ErrValue = (uint32_t)Sum;
    return VPP9_ERR_SYNTAX;
  }
  Out->FrameCount = Frames;
  Out->IndexBytes = IndexBytes;
  Out->Offset[0]  = 0u;
  for (I = 1u; I < Frames; I++) {
    Out->Offset[I] = Out->Offset[I - 1u] + Out->Bytes[I - 1u];
  }
  return VPP9_OK;
}

/* ---- 非压缩头 ---------------------------------------------------------------------------------------------------- */

/* 八个参考槽的尺寸，下标是参考槽号（帧头的参考号直接用它）。0 表示这个槽还没有尺寸。 */
typedef struct {
  uint32_t Width[8];
  uint32_t Height[8];
} VPP9_SLOTS;

typedef struct {
  uint32_t Enabled;
  uint32_t UpdateMap;
  uint32_t TreeProbs[7];         /* 码流里没写的项按 255（最大概率） */
  uint32_t TemporalUpdate;
  uint32_t PredProbs[3];         /* 同上 */
  uint32_t UpdateData;
  uint32_t AbsDelta;             /* 1 时特性数据是绝对值，0 时是相对基值的增量 */
  uint32_t FeatureEnabled[8][VPP9_SEG_LVL_MAX];
  int32_t  FeatureData[8][VPP9_SEG_LVL_MAX];
} VPP9_SEG;

typedef struct {
  uint32_t Profile;              /* 本探针只解 0（8 位）与 2（10/12 位） */
  uint32_t ShowExisting;         /* 1 时只重显 ShowExistingRef 槽，后面没有别的语法 */
  uint32_t ShowExistingRef;
  uint32_t FrameType;            /* VPP9_KEY_FRAME 或 VPP9_INTER_FRAME */
  uint32_t IntraOnly;            /* 帧间帧且不显示时才从码流读出 */
  uint32_t ShowFrame;
  uint32_t ErrorResilient;
  uint32_t ResetFrameContext;    /* 0～3；容错帧码流里不写，固定 0 */
  uint32_t RefreshFrameFlags;    /* 关键帧固定 0xFF，码流里不写 */
  uint32_t RefIdx[3];            /* LAST、GOLDEN、ALTREF 用的参考槽号 */
  uint32_t RefSignBias[3];
  uint32_t BitDepth;             /* 8、10 或 12 */
  uint32_t ColorSpace;           /* 0～6；7 是 SRGB，profile 0/2 不支持 */
  uint32_t ColorRange;           /* 0 演播室、1 全量 */
  uint32_t SubsamplingX;         /* profile 0/2 恒为 1 */
  uint32_t SubsamplingY;
  uint32_t Width;
  uint32_t Height;
  uint32_t SizeFromRef;          /* 尺寸取自第几个参考（0～2）；VPP9_NO_REF 为显式尺寸 */
  uint32_t RenderPresent;
  uint32_t RenderWidth;
  uint32_t RenderHeight;
  uint32_t AllowHighPrecisionMv;
  uint32_t InterpFilter;         /* 0～3 固定、VPP9_INTERP_SWITCHABLE 可切换 */
  uint32_t RefreshFrameContext;  /* 容错帧固定 0 */
  uint32_t FrameParallelDecoding;/* 容错帧固定 1 */
  uint32_t FrameContextIdx;

  uint32_t LoopFilterLevel;      /* 0～63 */
  uint32_t LoopFilterSharpness;  /* 0～7 */
  uint32_t LoopDeltaEnabled;
  uint32_t LoopDeltaUpdate;      /* 只在 Enabled 时读；更新前的两组 delta 按上一帧保留 */
  int32_t  RefDeltas[4];         /* 码流里没写的项在这里是 0，不是上一帧的值 */
  int32_t  ModeDeltas[2];
  uint32_t RefDeltaPresent;      /* 位 i 是 1 表示码流里写了 RefDeltas[i]；DXVA 填写据此
                                    让没写的项保留上一帧的值而不是归 0 */
  uint32_t ModeDeltaPresent;     /* 同上，两位对应 ModeDeltas[0..1] */

  uint32_t BaseQIndex;
  int32_t  YDcDeltaQ;
  int32_t  UvDcDeltaQ;
  int32_t  UvAcDeltaQ;
  uint32_t Lossless;             /* 基值与三个增量全 0 */

  VPP9_SEG  Seg;

  uint32_t Log2TileCols;         /* 列数是 2 的这个次幂 */
  uint32_t Log2TileRows;

  uint32_t HeaderBytes;          /* 非压缩头按字节对齐后的字节数，压缩数据从这里开始 */
  uint32_t FirstPartitionSize;   /* 压缩头的字节数（码流里的 16 位 header_size_in_bytes） */

  const char *ErrField;          /* 出错时的字段名；成功时为 NULL */
  uint32_t ErrValue;
} VPP9_HEADER;

/* 读位器出错时把字段名记进 H 并返回该错误；成功时返回 VPP9_OK。 */
static inline int
Vpp9Check (const VPP9_BITS *R, VPP9_HEADER *H, const char *Field)
{
  if (R->Err != VPP9_OK) {
    H->ErrField = Field;
    H->ErrValue = 0u;
    return R->Err;
  }
  return VPP9_OK;
}

/* 帧同步码：关键帧与只帧内帧各有三个字节 0x49 0x83 0x42。 */
static inline int
Vpp9ReadSyncCode (VPP9_BITS *R, VPP9_HEADER *H)
{
  uint32_t C0 = Vpp9ReadBits (R, 8);
  uint32_t C1 = Vpp9ReadBits (R, 8);
  uint32_t C2 = Vpp9ReadBits (R, 8);

  if (R->Err != VPP9_OK) {
    H->ErrField = "frame sync code";
    H->ErrValue = 0u;
    return R->Err;
  }
  if ((C0 != VPP9_SYNC_CODE_0) || (C1 != VPP9_SYNC_CODE_1) || (C2 != VPP9_SYNC_CODE_2)) {
    H->ErrField = "frame sync code";
    H->ErrValue = C0;
    return VPP9_ERR_SYNTAX;
  }
  return VPP9_OK;
}

/*
 * 位深与颜色采样（vp9_decodeframe.c 的 read_bitdepth_colorspace_sampling）：profile 2 起
 * 多一位 10/12 位的选择；profile 0/2 固定 4:2:0，子采样位只在 profile 1/3 的头里出现。
 */
static inline int
Vpp9ReadColorSampling (VPP9_BITS *R, VPP9_HEADER *H, uint32_t Profile)
{
  if (Profile >= 2u) {
    H->BitDepth = (Vpp9ReadBits (R, 1) != 0u) ? 12u : 10u;
  } else {
    H->BitDepth = 8u;
  }
  H->ColorSpace = Vpp9ReadBits (R, 3);
  if (R->Err != VPP9_OK) {
    H->ErrField = "color space";
    H->ErrValue = 0u;
    return R->Err;
  }
  if (H->ColorSpace == 7u) {
    /* SRGB 只用于 profile 1/3 的 4:4:4，profile 0/2 报不支持 */
    H->ErrField = "color space";
    H->ErrValue = H->ColorSpace;
    return VPP9_ERR_UNSUPPORTED;
  }
  H->ColorRange    = Vpp9ReadBits (R, 1);
  H->SubsamplingX  = 1u;
  H->SubsamplingY  = 1u;
  return Vpp9Check (R, H, "color range");
}

/* 显式尺寸：宽高各 16 位减 1 编码。 */
static inline int
Vpp9ReadSize (VPP9_BITS *R, VPP9_HEADER *H)
{
  H->Width  = Vpp9ReadBits (R, 16) + 1u;
  H->Height = Vpp9ReadBits (R, 16) + 1u;
  return Vpp9Check (R, H, "frame size");
}

/* 渲染尺寸：一位标记，置 1 时再读宽高。 */
static inline int
Vpp9ReadRenderSize (VPP9_BITS *R, VPP9_HEADER *H)
{
  H->RenderPresent = Vpp9ReadBits (R, 1);
  if (H->RenderPresent != 0u) {
    H->RenderWidth  = Vpp9ReadBits (R, 16) + 1u;
    H->RenderHeight = Vpp9ReadBits (R, 16) + 1u;
    return Vpp9Check (R, H, "render size");
  }
  return VPP9_OK;
}

/*
 * tile 列数与行数（vp9_decodeframe.c 的 setup_tile_info）：64×64 超块列数是 ⌈宽 / 64⌉；
 * 下限是使 64 << m 不小于超块列数的最小 m（一列 tile 至少要容得下整行），上限是使
 * 4 << k 不大于超块列数的最小 k（一列 tile 至少 256 像素宽）。码流里写的是增量位：
 * 最多 max−min 个，1 表示加一列、0 表示结束；读出后钳到 [min, max]。行数是一位，置 1
 * 时再读一位加到行数上。上限在循环后减 1，与 MPP 的 read_uncompressed_header
 * （(sb_cols >> m) >= 4 的位数减 1）和 libvpx 的 get_max_log2_tile_cols 相同：
 * 448 宽有 7 个超块列，上限 0，不读列数增量位；512 宽 8 列与 640 宽 10 列的上限都是 1，
 * 各读一位结束位 0 后列数保持 0。
 */
static inline int
Vpp9ReadTileInfo (VPP9_BITS *R, VPP9_HEADER *H)
{
  uint32_t Sb64Cols = (H->Width + 63u) / 64u;
  uint32_t MinLog2  = 0u;
  uint32_t MaxLog2  = 0u;
  uint32_t MaxOnes;
  uint32_t I;

  while ((64u << MinLog2) < Sb64Cols) {
    MinLog2++;
  }
  while ((4u << MaxLog2) <= Sb64Cols) {
    MaxLog2++;
  }
  if (MaxLog2 > 0u) {
    MaxLog2--;
  }
  MaxOnes = MaxLog2 - MinLog2;
  H->Log2TileCols = MinLog2;
  for (I = 0u; I < MaxOnes; I++) {
    if (Vpp9ReadBits (R, 1) == 0u) {
      break;
    }
    H->Log2TileCols++;
  }
  if (H->Log2TileCols > MaxLog2) {
    H->Log2TileCols = MaxLog2;
  }
  if (R->Err != VPP9_OK) {
    H->ErrField = "log2_tile_cols";
    H->ErrValue = 0u;
    return R->Err;
  }
  if (H->Log2TileCols > 6u) {
    H->ErrField = "log2_tile_cols";
    H->ErrValue = H->Log2TileCols;
    return VPP9_ERR_SYNTAX;
  }
  H->Log2TileRows = Vpp9ReadBits (R, 1);
  if (H->Log2TileRows != 0u) {
    H->Log2TileRows += Vpp9ReadBits (R, 1);
  }
  return Vpp9Check (R, H, "log2_tile_rows");
}

/*
 * 解析一帧的非压缩头。Data 从帧标记（帧的第 0 字节）起、长 Bytes；Slots 是八个参考槽
 * 的当前尺寸，只在尺寸取自参考时用到，没有时传 NULL。成功时 H 里是逐字段的取值，
 * HeaderBytes 是非压缩头的字节数、FirstPartitionSize 是压缩头的字节数；出错时返回
 * 原因码，字段名与取值在 ErrField、ErrValue 里，H 的其余内容不完整。
 */
static inline int
Vpp9ParseHeader (const uint8_t *Data, size_t Bytes, const VPP9_SLOTS *Slots, VPP9_HEADER *H)
{
  VPP9_BITS R;
  int       Rc;
  uint32_t  Marker;
  uint32_t  Profile;
  uint32_t  I;
  uint32_t  J;

  memset (H, 0, sizeof (*H));
  H->SizeFromRef = VPP9_NO_REF;
  Vpp9BitsInit (&R, Data, Bytes);

  Marker = Vpp9ReadBits (&R, 2);
  if (R.Err != VPP9_OK) {
    H->ErrField = "frame marker";
    H->ErrValue = 0u;
    return R.Err;
  }
  if (Marker != VPP9_FRAME_MARKER) {
    H->ErrField = "frame marker";
    H->ErrValue = Marker;
    return VPP9_ERR_SYNTAX;
  }
  Profile = Vpp9ReadBits (&R, 1) | (Vpp9ReadBits (&R, 1) << 1);
  if (Profile > 2u) {
    Profile += Vpp9ReadBits (&R, 1);
  }
  if (R.Err != VPP9_OK) {
    H->ErrField = "profile";
    H->ErrValue = 0u;
    return R.Err;
  }
  H->Profile = Profile;
  if (Profile >= VPP9_MAX_PROFILES) {
    H->ErrField = "profile";
    H->ErrValue = Profile;
    return VPP9_ERR_UNSUPPORTED;
  }
  if ((Profile != 0u) && (Profile != 2u)) {
    /* 本探针只解 4:2:0 的 profile 0 与 2；profile 1/3 的头带另外的子采样语法 */
    H->ErrField = "profile";
    H->ErrValue = Profile;
    return VPP9_ERR_UNSUPPORTED;
  }
  /* profile 0 与 2 固定 4:2:0：帧间帧的头里没有颜色语法，两个子采样位先按 profile 定成
     1（关键帧与只帧内帧的颜色语法随后原样再写一遍）。 */
  H->SubsamplingX = 1u;
  H->SubsamplingY = 1u;

  H->ShowExisting = Vpp9ReadBits (&R, 1);
  if (H->ShowExisting != 0u) {
    H->ShowExistingRef = Vpp9ReadBits (&R, 3);
    if (Vpp9Check (&R, H, "show_existing_frame") != VPP9_OK) {
      return R.Err;
    }
    H->HeaderBytes = (uint32_t)((R.BitPos + 7u) / 8u);
    return VPP9_OK;
  }

  H->FrameType      = Vpp9ReadBits (&R, 1);
  H->ShowFrame      = Vpp9ReadBits (&R, 1);
  H->ErrorResilient = Vpp9ReadBits (&R, 1);
  if (Vpp9Check (&R, H, "frame flags") != VPP9_OK) {
    return R.Err;
  }

  if (H->FrameType == VPP9_KEY_FRAME) {
    Rc = Vpp9ReadSyncCode (&R, H);
    if (Rc != VPP9_OK) {
      return Rc;
    }
    Rc = Vpp9ReadColorSampling (&R, H, Profile);
    if (Rc != VPP9_OK) {
      return Rc;
    }
    /* 关键帧刷新全部八个槽，码流里没有刷新掩码 */
    H->RefreshFrameFlags = 0xFFu;
    Rc = Vpp9ReadSize (&R, H);
    if (Rc != VPP9_OK) {
      return Rc;
    }
    Rc = Vpp9ReadRenderSize (&R, H);
    if (Rc != VPP9_OK) {
      return Rc;
    }
  } else {
    H->IntraOnly = (H->ShowFrame != 0u) ? 0u : Vpp9ReadBits (&R, 1);
    H->ResetFrameContext = (H->ErrorResilient != 0u) ? 0u : Vpp9ReadBits (&R, 2);
    if (Vpp9Check (&R, H, "reset_frame_context") != VPP9_OK) {
      return R.Err;
    }
    if (H->IntraOnly != 0u) {
      Rc = Vpp9ReadSyncCode (&R, H);
      if (Rc != VPP9_OK) {
        return Rc;
      }
      if (Profile > 0u) {
        Rc = Vpp9ReadColorSampling (&R, H, Profile);
        if (Rc != VPP9_OK) {
          return Rc;
        }
      } else {
        /* profile 0 的只帧内帧头里没有颜色语法，按 vp9_decodeframe.c 用 BT.601、
           演播室范围与 4:2:0 的缺省值 */
        H->BitDepth      = 8u;
        H->ColorSpace    = 2u;
        H->ColorRange    = 0u;
        H->SubsamplingX  = 1u;
        H->SubsamplingY  = 1u;
      }
      H->RefreshFrameFlags = Vpp9ReadBits (&R, 8);
      if (Vpp9Check (&R, H, "refresh_frame_flags") != VPP9_OK) {
        return R.Err;
      }
      Rc = Vpp9ReadSize (&R, H);
      if (Rc != VPP9_OK) {
        return Rc;
      }
      Rc = Vpp9ReadRenderSize (&R, H);
      if (Rc != VPP9_OK) {
        return Rc;
      }
    } else {
      H->RefreshFrameFlags = Vpp9ReadBits (&R, 8);
      if (Vpp9Check (&R, H, "refresh_frame_flags") != VPP9_OK) {
        return R.Err;
      }
      for (I = 0u; I < 3u; I++) {
        H->RefIdx[I]      = Vpp9ReadBits (&R, 3);
        H->RefSignBias[I] = Vpp9ReadBits (&R, 1);
      }
      if (Vpp9Check (&R, H, "frame refs") != VPP9_OK) {
        return R.Err;
      }
      /* 尺寸：三个参考各一位"用它的尺寸"，第一个 1 生效；全 0 时码流里带显式尺寸 */
      for (I = 0u; I < 3u; I++) {
        if (Vpp9ReadBits (&R, 1) != 0u) {
          H->SizeFromRef = I;
          break;
        }
      }
      if (R.Err != VPP9_OK) {
        H->ErrField = "frame size flags";
        H->ErrValue = 0u;
        return R.Err;
      }
      if (H->SizeFromRef != VPP9_NO_REF) {
        uint32_t Slot = H->RefIdx[H->SizeFromRef];

        if ((Slots == NULL) || (Slots->Width[Slot] == 0u) || (Slots->Height[Slot] == 0u)) {
          /* 纯函数不含跨帧状态：槽的尺寸由调用方传入，缺了就走不到 tile 与压缩头 */
          H->ErrField = "ref slot size";
          H->ErrValue = Slot;
          return VPP9_ERR_RANGE;
        }
        H->Width  = Slots->Width[Slot];
        H->Height = Slots->Height[Slot];
      } else {
        Rc = Vpp9ReadSize (&R, H);
        if (Rc != VPP9_OK) {
          return Rc;
        }
      }
      Rc = Vpp9ReadRenderSize (&R, H);
      if (Rc != VPP9_OK) {
        return Rc;
      }
      H->AllowHighPrecisionMv = Vpp9ReadBits (&R, 1);
      if (Vpp9ReadBits (&R, 1) != 0u) {
        H->InterpFilter = VPP9_INTERP_SWITCHABLE;
      } else {
        /* 固定滤波器的 2 位索引：0 八抽头平滑、1 八抽头、2 八抽头锐利、3 双线性 */
        H->InterpFilter = Vpp9ReadBits (&R, 2);
      }
      if (Vpp9Check (&R, H, "interp filter") != VPP9_OK) {
        return R.Err;
      }
    }
  }

  if (H->ErrorResilient != 0u) {
    /* 容错帧码流里不写这两位：刷新上下文固定 0、并行解码固定 1 */
    H->RefreshFrameContext   = 0u;
    H->FrameParallelDecoding = 1u;
  } else {
    H->RefreshFrameContext   = Vpp9ReadBits (&R, 1);
    H->FrameParallelDecoding = Vpp9ReadBits (&R, 1);
    if (Vpp9Check (&R, H, "refresh frame context") != VPP9_OK) {
      return R.Err;
    }
  }
  H->FrameContextIdx = Vpp9ReadBits (&R, 2);
  if (Vpp9Check (&R, H, "frame context idx") != VPP9_OK) {
    return R.Err;
  }

  /* 环路滤波与两组 delta（ref 四项、mode 两项，更新标记后跟 6 位绝对值加符号位） */
  H->LoopFilterLevel    = Vpp9ReadBits (&R, 6);
  H->LoopFilterSharpness = Vpp9ReadBits (&R, 3);
  H->LoopDeltaEnabled   = Vpp9ReadBits (&R, 1);
  if (Vpp9Check (&R, H, "loop filter") != VPP9_OK) {
    return R.Err;
  }
  if (H->LoopDeltaEnabled != 0u) {
    H->LoopDeltaUpdate = Vpp9ReadBits (&R, 1);
    if (H->LoopDeltaUpdate != 0u) {
      for (I = 0u; I < 4u; I++) {
        if (Vpp9ReadBits (&R, 1) != 0u) {
          H->RefDeltaPresent |= 1u << I;
          H->RefDeltas[I] = Vpp9ReadSigned (&R, 6);
        }
      }
      for (I = 0u; I < 2u; I++) {
        if (Vpp9ReadBits (&R, 1) != 0u) {
          H->ModeDeltaPresent |= 1u << I;
          H->ModeDeltas[I] = Vpp9ReadSigned (&R, 6);
        }
      }
      if (Vpp9Check (&R, H, "loop filter deltas") != VPP9_OK) {
        return R.Err;
      }
    }
  }

  /* 量化：基值 8 位，三个增量各是"有无"位加 4 位绝对值加 1 位符号 */
  H->BaseQIndex = Vpp9ReadBits (&R, 8);
  if (Vpp9ReadBits (&R, 1) != 0u) {
    H->YDcDeltaQ = Vpp9ReadSigned (&R, 4);
  }
  if (Vpp9ReadBits (&R, 1) != 0u) {
    H->UvDcDeltaQ = Vpp9ReadSigned (&R, 4);
  }
  if (Vpp9ReadBits (&R, 1) != 0u) {
    H->UvAcDeltaQ = Vpp9ReadSigned (&R, 4);
  }
  if (Vpp9Check (&R, H, "quantization") != VPP9_OK) {
    return R.Err;
  }
  H->Lossless = ((H->BaseQIndex == 0u) && (H->YDcDeltaQ == 0) && (H->UvDcDeltaQ == 0) &&
                 (H->UvAcDeltaQ == 0)) ? 1u : 0u;

  /* 段：两棵概率树（每项一个"写没写"位，没写按最大概率 255）与八个段的四个特性 */
  H->Seg.Enabled = Vpp9ReadBits (&R, 1);
  if (R.Err != VPP9_OK) {
    H->ErrField = "segmentation";
    H->ErrValue = 0u;
    return R.Err;
  }
  if (H->Seg.Enabled != 0u) {
    H->Seg.UpdateMap = Vpp9ReadBits (&R, 1);
    if (H->Seg.UpdateMap != 0u) {
      for (I = 0u; I < 7u; I++) {
        H->Seg.TreeProbs[I] = (Vpp9ReadBits (&R, 1) != 0u) ? Vpp9ReadBits (&R, 8) : 255u;
      }
      H->Seg.TemporalUpdate = Vpp9ReadBits (&R, 1);
      for (I = 0u; I < 3u; I++) {
        H->Seg.PredProbs[I] = ((H->Seg.TemporalUpdate != 0u) && (Vpp9ReadBits (&R, 1) != 0u))
                              ? Vpp9ReadBits (&R, 8) : 255u;
      }
      if (Vpp9Check (&R, H, "segmentation map") != VPP9_OK) {
        return R.Err;
      }
    }
    H->Seg.UpdateData = Vpp9ReadBits (&R, 1);
    if (H->Seg.UpdateData != 0u) {
      H->Seg.AbsDelta = Vpp9ReadBits (&R, 1);
      for (I = 0u; I < 8u; I++) {
        for (J = 0u; J < VPP9_SEG_LVL_MAX; J++) {
          /* 每个特性的数据位数：量化 8、环路滤波 6、参考帧 2、跳过没有数据位；
             量化与环路滤波带符号位 */
          uint32_t Bits = (J == 0u) ? 8u : ((J == 1u) ? 6u : ((J == 2u) ? 2u : 0u));
          uint32_t Data;

          H->Seg.FeatureEnabled[I][J] = Vpp9ReadBits (&R, 1);
          if (H->Seg.FeatureEnabled[I][J] == 0u) {
            H->Seg.FeatureData[I][J] = 0;
            continue;
          }
          Data = (Bits != 0u) ? Vpp9ReadBits (&R, Bits) : 0u;
          if ((J == 0u) || (J == 1u)) {
            H->Seg.FeatureData[I][J] = (Vpp9ReadBits (&R, 1) != 0u) ? -(int32_t)Data : (int32_t)Data;
          } else {
            H->Seg.FeatureData[I][J] = (int32_t)Data;
          }
        }
      }
      if (Vpp9Check (&R, H, "segmentation data") != VPP9_OK) {
        return R.Err;
      }
    }
  }

  Rc = Vpp9ReadTileInfo (&R, H);
  if (Rc != VPP9_OK) {
    return Rc;
  }

  /* 压缩头大小：16 位；0 不合法；非压缩头按字节对齐后加它不得越过帧长 */
  H->FirstPartitionSize = Vpp9ReadBits (&R, 16);
  if (R.Err != VPP9_OK) {
    H->ErrField = "first partition size";
    H->ErrValue = 0u;
    return R.Err;
  }
  if (H->FirstPartitionSize == 0u) {
    H->ErrField = "first partition size";
    H->ErrValue = 0u;
    return VPP9_ERR_SYNTAX;
  }
  H->HeaderBytes = (uint32_t)((R.BitPos + 7u) / 8u);
  if (((uint64_t)H->HeaderBytes + (uint64_t)H->FirstPartitionSize) > (uint64_t)Bytes) {
    H->ErrField = "first partition size";
    H->ErrValue = H->FirstPartitionSize;
    return VPP9_ERR_RANGE;
  }
  return VPP9_OK;
}

/* ---- 跨帧状态与 DXVA 填写（第二部分）------------------------------------------------------------------------------ */

/*
 * 探针每帧一次：解出的非压缩头加上跨帧状态，按标准 DXVA 语义填 DXVA_PicParams_VP9 与
 * DXVA_Slice_VPx_Short，成功后更新跨帧状态。位次与字段语义按 SDK 的 dxva.h，不按 MPP
 * 内部的 vp9d_syntax.h；frame_refs 三个项填参考槽里记下的表面号，与 CurrPic、
 * ref_frame_map 的 Index7Bits 同一号空间，槽空时填 127（标准 DXVA 对无效表面的取值）。
 *
 * 跨帧状态 VPP9_STATE 由调用方保存（每个码流一份；设备重建之后清成初值）：
 *   - 八个参考槽：槽号到表面号与解码尺寸，按帧头的刷新掩码轮换（关键帧固定刷全八个槽）；
 *     解析尺寸取自参考槽的帧间帧时，槽的尺寸经 Slots 传给 Vpp9ParseHeader。
 *   - 环路滤波两组 delta 与段特性：码流只在写了更新位时带新值，其余帧沿用上一帧的；
 *     关键帧、只帧内帧与容错帧按规范复位（libvpx 的 vp9_setup_past_independence：ref
 *     四项复位为 1、0、−1、−1，mode 两项为 0，段特性全关、数据归 0、abs_delta 归 0）。
 *   - 段树概率（7 个）与段预测概率（3 个）：码流只在段功能打开且 update_map 为 1 的帧带
 *     新值（temporal_update 为 0 时预测概率取 255），其余帧沿用最近一次带的值，填进 DXVA
 *     的 stVP9Segments.tree_probs、pred_probs。关键帧、只帧内帧与容错帧也不复位：libvpx 把
 *     两组存在跨帧的 cm->seg 里，只在 update_map 为 1 时改写，vp9_setup_past_independence
 *     只清段特性、不动它们；FFmpeg 与 MPP 的解析器同样跨帧保留后原样填 DXVA。初值 0，与
 *     三者清零分配的解码上下文相同（码流第一次带值之前段功能关着或 update_map 为 0，这时
 *     硬件不按这两组解段号，取值不影响解码）。
 *   - 上一帧的显示标志与尺寸，供 use_prev_in_find_mv_refs 按主机算式取值。
 *   - 表面池上限 10：新帧解进没有被任何参考槽占用的最小号表面；八个槽最多占住八个
 *     表面，池里总有余量，分配不会失败。
 *
 * 只在成功时更新跨帧状态；失败时 State 不变（提交失败的收尾由调用方处理）。show_existing
 * 的帧不提交，传入时返回 VPP9_ERR_UNSUPPORTED。
 */

#define VPP9_MAX_SURFACES  10u  /* 表面池上限 */
#define VPP9_NO_SURFACE    255u /* 参考槽空（还没有解进表面） */
#define VPP9_INVALID_ENTRY 127u /* DXVA 的 Index7Bits 对无效表面的取值 */

typedef struct {
  VPP9_SLOTS Slots;                      /* 槽的解码尺寸；Width 为 0 表示槽空 */
  uint8_t    SlotSurface[8];             /* 槽号到表面号；VPP9_NO_SURFACE 表示槽空 */
  int32_t    RefDeltas[4];               /* 两组环路滤波 delta 的跨帧有效值 */
  int32_t    ModeDeltas[2];
  uint32_t   SegFeatureEnabled[8][VPP9_SEG_LVL_MAX]; /* 段特性的跨帧有效值 */
  int32_t    SegFeatureData[8][VPP9_SEG_LVL_MAX];
  uint32_t   SegAbsDelta;                /* 特性数据是绝对值（1）还是增量（0） */
  uint32_t   SegTreeProbs[7];            /* 段树概率的跨帧值：最近一次 update_map 为 1 的帧带的 */
  uint32_t   SegPredProbs[3];            /* 段预测概率的跨帧值：同上，那一帧 temporal_update 为 0 时是 255 */
  uint32_t   PrevShowFrame;              /* 上一帧的显示标志与尺寸 */
  uint32_t   PrevWidth;
  uint32_t   PrevHeight;
  uint32_t   BitDepth;                   /* 当前码流的位深：关键帧与只帧内帧的头里带，
                                            帧间帧的头里没有，沿用上一帧的值 */
  uint32_t   FrameNumber;                /* 已成功填写的帧数；StatusReportFeedbackNumber 用 */
} VPP9_STATE;

typedef struct {
  DXVA_PicParams_VP9   Pic;   /* 图像参数 */
  DXVA_Slice_VPx_Short Slice; /* 片控制：一项，码流缓冲放整帧 */
} VPP9_DXVA;

/* 清成初值：八个槽全空、两组 delta、段特性与两组段概率全 0、没有上一帧信息。 */
static inline void
Vpp9StateInit (VPP9_STATE *State)
{
  uint32_t I;

  memset (State, 0, sizeof (*State));
  for (I = 0u; I < 8u; I++) {
    State->SlotSurface[I] = VPP9_NO_SURFACE;
  }
}

/*
 * 按解出的头与跨帧状态填一帧的 DXVA 结构。FrameBytes 是这一帧的字节数（不含超帧索引），
 * 进片控制的 SliceBytesInBuffer。成功时 Out 里是两个结构、State 换成这一帧之后的跨帧
 * 值；失败时（现在只有 show_existing 一条）State 不变。CurrPic 取没有被任何槽占用的
 * 最小表面号；参照的槽空时不拒绝，按"库的接口"的约定把 frame_refs 填 127，尺寸填 0，
 * 由库把无效参考换成当前帧。
 */
static inline int
Vpp9FrameBuild (const VPP9_HEADER *H, size_t FrameBytes, VPP9_STATE *State, VPP9_DXVA *Out)
{
  uint32_t Used;    /* 表面占用位图：位 s 是表面 s 被某个槽占住 */
  uint32_t Surface;
  int32_t  RefDeltas[4];
  int32_t  ModeDeltas[2];
  uint32_t SegEnabled[8][VPP9_SEG_LVL_MAX];
  int32_t  SegData[8][VPP9_SEG_LVL_MAX];
  uint32_t SegAbs;
  uint32_t SegTree[7];
  uint32_t SegPred[3];
  uint32_t Depth;
  uint32_t I;
  uint32_t J;
  int      Intra;
  int      Reset;
  int      UsePrev;

  if (H->ShowExisting != 0u) {
    return VPP9_ERR_UNSUPPORTED;
  }

  Used = 0u;
  for (I = 0u; I < 8u; I++) {
    if (State->SlotSurface[I] != VPP9_NO_SURFACE) {
      Used |= 1u << State->SlotSurface[I];
    }
  }
  Surface = 0u;
  while ((Surface < VPP9_MAX_SURFACES) && ((Used & (1u << Surface)) != 0u)) {
    Surface++;
  }
  if (Surface >= VPP9_MAX_SURFACES) {
    return VPP9_ERR_RANGE; /* 按构造到不了：八个槽占不满十个表面 */
  }

  /*
   * 两组 delta 与段特性的本帧有效值：帧内帧（关键帧或只帧内帧）与容错帧按规范复位，
   * 其余帧沿用上一帧；带了更新位的项再按码流覆盖（没写的项保留上一帧的值，不是归 0）。
   */
  Intra = (H->FrameType == VPP9_KEY_FRAME) || (H->IntraOnly != 0u);
  Reset = Intra || (H->ErrorResilient != 0u);
  if (Reset != 0) {
    RefDeltas[0]  = 1;
    RefDeltas[1]  = 0;
    RefDeltas[2]  = -1;
    RefDeltas[3]  = -1;
    ModeDeltas[0] = 0;
    ModeDeltas[1] = 0;
    SegAbs        = 0u;
    for (I = 0u; I < 8u; I++) {
      for (J = 0u; J < VPP9_SEG_LVL_MAX; J++) {
        SegEnabled[I][J] = 0u;
        SegData[I][J]    = 0;
      }
    }
  } else {
    for (I = 0u; I < 4u; I++) {
      RefDeltas[I] = State->RefDeltas[I];
    }
    for (I = 0u; I < 2u; I++) {
      ModeDeltas[I] = State->ModeDeltas[I];
    }
    SegAbs = State->SegAbsDelta;
    for (I = 0u; I < 8u; I++) {
      for (J = 0u; J < VPP9_SEG_LVL_MAX; J++) {
        SegEnabled[I][J] = State->SegFeatureEnabled[I][J];
        SegData[I][J]    = State->SegFeatureData[I][J];
      }
    }
  }
  if (H->LoopDeltaUpdate != 0u) {
    for (I = 0u; I < 4u; I++) {
      if ((H->RefDeltaPresent & (1u << I)) != 0u) {
        RefDeltas[I] = H->RefDeltas[I];
      }
    }
    for (I = 0u; I < 2u; I++) {
      if ((H->ModeDeltaPresent & (1u << I)) != 0u) {
        ModeDeltas[I] = H->ModeDeltas[I];
      }
    }
  }
  if (H->Seg.UpdateData != 0u) {
    SegAbs = H->Seg.AbsDelta;
    for (I = 0u; I < 8u; I++) {
      for (J = 0u; J < VPP9_SEG_LVL_MAX; J++) {
        SegEnabled[I][J] = H->Seg.FeatureEnabled[I][J];
        SegData[I][J]    = H->Seg.FeatureData[I][J];
      }
    }
  }

  /*
   * 段树与段预测概率：段功能打开且 update_map 为 1 时取本帧解出的值（解析器在
   * temporal_update 为 0 时已把预测概率填成 255），否则沿用跨帧值；帧内帧与容错帧不复位。
   */
  for (I = 0u; I < 7u; I++) {
    SegTree[I] = State->SegTreeProbs[I];
  }
  for (I = 0u; I < 3u; I++) {
    SegPred[I] = State->SegPredProbs[I];
  }
  if ((H->Seg.Enabled != 0u) && (H->Seg.UpdateMap != 0u)) {
    for (I = 0u; I < 7u; I++) {
      SegTree[I] = H->Seg.TreeProbs[I];
    }
    for (I = 0u; I < 3u; I++) {
      SegPred[I] = H->Seg.PredProbs[I];
    }
  }

  /*
   * use_prev_in_find_mv_refs 按主机算式：非容错、非帧内（关键帧与只帧内帧都不是）、
   * 上一帧显示且尺寸与本帧相同。
   */
  UsePrev = (H->ErrorResilient == 0u) && (Intra == 0) && (State->PrevShowFrame != 0u) &&
            (H->Width == State->PrevWidth) && (H->Height == State->PrevHeight);

  memset (Out, 0, sizeof (*Out));
  Out->Pic.CurrPic.Index7Bits     = (UCHAR)Surface;
  Out->Pic.CurrPic.AssociatedFlag = 0;
  Out->Pic.profile = (UCHAR)H->Profile;
  /*
   * 位深：关键帧与只帧内帧的头里带颜色语法（H->BitDepth 在那里读出），帧间帧的头里
   * 没有，沿用跨帧状态里的值；还没有关键帧时按 profile 的缺省（profile 0 为 8 位、
   * profile 2 为 10 位）。DXVA 的 BitDepthMinus8Luma/Chroma 两项对帧间帧同样有意义，
   * 库按 profile 核对它们。
   */
  Depth = (H->BitDepth != 0u) ? H->BitDepth
                              : ((State->BitDepth != 0u) ? State->BitDepth
                                                         : ((H->Profile == 2u) ? 10u : 8u));
  /* 位次按 SDK 的 union：位 5 是 extra_plane（探针不用，保持 0），位 14～15 保留。 */
  Out->Pic.wFormatAndPictureInfoFlags = (USHORT)(
      ((H->FrameType != 0u)             ? 1u : 0u) |
      (((H->ShowFrame != 0u)            ? 1u : 0u) <<  1) |
      (((H->ErrorResilient != 0u)       ? 1u : 0u) <<  2) |
      (((H->SubsamplingX != 0u)         ? 1u : 0u) <<  3) |
      (((H->SubsamplingY != 0u)         ? 1u : 0u) <<  4) |
      (((H->RefreshFrameContext != 0u)  ? 1u : 0u) <<  6) |
      (((H->FrameParallelDecoding != 0u) ? 1u : 0u) << 7) |
      (((H->IntraOnly != 0u)            ? 1u : 0u) <<  8) |
      ((H->FrameContextIdx & 3u)                   <<  9) |
      ((H->ResetFrameContext & 3u)                 << 11) |
      (((H->AllowHighPrecisionMv != 0u) ? 1u : 0u) << 13));
  Out->Pic.width  = H->Width;
  Out->Pic.height = H->Height;
  Out->Pic.BitDepthMinus8Luma   = (UCHAR)(Depth - 8u);
  Out->Pic.BitDepthMinus8Chroma = (UCHAR)(Depth - 8u);
  /* DXVA 的 interp_filter 是规范的滤波器类型（0 八抽头、1 平滑、2 锐利、3 双线性、
     4 逐块可切换），头里存的是 2 位原值；帧间帧按规范 literal_to_type 换算（原值 0 与 1
     互换）。帧内帧的头里没有这一项，保持 0。 */
  Out->Pic.interp_filter = (UCHAR)(((Intra == 0) && (H->InterpFilter <= 1u)) ? (H->InterpFilter ^ 1u)
                                                                            : H->InterpFilter);

  /* 八个参考槽与尺寸一一对应；空槽的表面号是 127、尺寸是 0。 */
  for (I = 0u; I < 8u; I++) {
    if (State->SlotSurface[I] == VPP9_NO_SURFACE) {
      Out->Pic.ref_frame_map[I].Index7Bits     = VPP9_INVALID_ENTRY;
      Out->Pic.ref_frame_map[I].AssociatedFlag = 0;
      Out->Pic.ref_frame_coded_width[I]        = 0u;
      Out->Pic.ref_frame_coded_height[I]       = 0u;
    } else {
      Out->Pic.ref_frame_map[I].Index7Bits     = State->SlotSurface[I];
      Out->Pic.ref_frame_map[I].AssociatedFlag = 0;
      Out->Pic.ref_frame_coded_width[I]        = State->Slots.Width[I];
      Out->Pic.ref_frame_coded_height[I]       = State->Slots.Height[I];
    }
  }
  /* LAST、GOLDEN、ALTREF 三个名字参考给槽里记下的表面号；槽空时 127。 */
  for (I = 0u; I < 3u; I++) {
    uint32_t Surf = State->SlotSurface[H->RefIdx[I]];

    Out->Pic.frame_refs[I].Index7Bits =
        (Surf == VPP9_NO_SURFACE) ? (UCHAR)VPP9_INVALID_ENTRY : (UCHAR)Surf;
    Out->Pic.frame_refs[I].AssociatedFlag = 0;
  }
  /* 符号偏置只用下标 1～3（下标 0 在 DXVA 里没有对应的参考，保持 0）。 */
  Out->Pic.ref_frame_sign_bias[1] = (CHAR)H->RefSignBias[0];
  Out->Pic.ref_frame_sign_bias[2] = (CHAR)H->RefSignBias[1];
  Out->Pic.ref_frame_sign_bias[3] = (CHAR)H->RefSignBias[2];
  Out->Pic.filter_level    = (CHAR)H->LoopFilterLevel;
  Out->Pic.sharpness_level = (CHAR)H->LoopFilterSharpness;
  Out->Pic.wControlInfoFlags = (UCHAR)(
      (((H->LoopDeltaEnabled != 0u) ? 1u : 0u) << 0) |
      (((H->LoopDeltaUpdate != 0u)  ? 1u : 0u) << 1) |
      (((UsePrev != 0)              ? 1u : 0u) << 2));
  for (I = 0u; I < 4u; I++) {
    Out->Pic.ref_deltas[I] = (CHAR)RefDeltas[I];
  }
  for (I = 0u; I < 2u; I++) {
    Out->Pic.mode_deltas[I] = (CHAR)ModeDeltas[I];
  }
  Out->Pic.base_qindex   = (SHORT)H->BaseQIndex;
  Out->Pic.y_dc_delta_q  = (CHAR)H->YDcDeltaQ;
  Out->Pic.uv_dc_delta_q = (CHAR)H->UvDcDeltaQ;
  Out->Pic.uv_ac_delta_q = (CHAR)H->UvAcDeltaQ;
  Out->Pic.stVP9Segments.wSegmentInfoFlags = (UCHAR)(
      (((H->Seg.Enabled != 0u)        ? 1u : 0u) << 0) |
      (((H->Seg.UpdateMap != 0u)      ? 1u : 0u) << 1) |
      (((H->Seg.TemporalUpdate != 0u) ? 1u : 0u) << 2) |
      (((SegAbs != 0u)                ? 1u : 0u) << 3));
  /* 两组段概率填跨帧有效值：段功能关闭或 update_map 为 0 的帧填最近一次带的值。 */
  for (I = 0u; I < 7u; I++) {
    Out->Pic.stVP9Segments.tree_probs[I] = (UCHAR)SegTree[I];
  }
  for (I = 0u; I < 3u; I++) {
    Out->Pic.stVP9Segments.pred_probs[I] = (UCHAR)SegPred[I];
  }
  /* 特性掩码的位 0～3 依次是量化、环路滤波、参考帧、跳过。 */
  for (I = 0u; I < 8u; I++) {
    Out->Pic.stVP9Segments.feature_mask[I] = (UCHAR)(
        (((SegEnabled[I][0] != 0u) ? 1u : 0u) << 0) |
        (((SegEnabled[I][1] != 0u) ? 1u : 0u) << 1) |
        (((SegEnabled[I][2] != 0u) ? 1u : 0u) << 2) |
        (((SegEnabled[I][3] != 0u) ? 1u : 0u) << 3));
    for (J = 0u; J < VPP9_SEG_LVL_MAX; J++) {
      Out->Pic.stVP9Segments.feature_data[I][J] = (SHORT)SegData[I][J];
    }
  }
  Out->Pic.log2_tile_cols = (UCHAR)H->Log2TileCols;
  Out->Pic.log2_tile_rows = (UCHAR)H->Log2TileRows;
  Out->Pic.uncompressed_header_size_byte_aligned = (USHORT)H->HeaderBytes;
  Out->Pic.first_partition_size = (USHORT)H->FirstPartitionSize;
  Out->Pic.StatusReportFeedbackNumber = State->FrameNumber + 1u;

  /* 片控制一项：码流缓冲放整帧，从帧标记起，没有跨缓冲的片。 */
  Out->Slice.BSNALunitDataLocation = 0u;
  Out->Slice.SliceBytesInBuffer    = (UINT)FrameBytes;
  Out->Slice.wBadSliceChopping     = 0u;

  /* 成功：按刷新掩码把当前表面轮换进参考槽，其余跨帧值换成这一帧的有效值。 */
  for (I = 0u; I < 8u; I++) {
    if ((H->RefreshFrameFlags & (1u << I)) != 0u) {
      State->SlotSurface[I]  = (uint8_t)Surface;
      State->Slots.Width[I]  = H->Width;
      State->Slots.Height[I] = H->Height;
    }
  }
  for (I = 0u; I < 4u; I++) {
    State->RefDeltas[I] = RefDeltas[I];
  }
  for (I = 0u; I < 2u; I++) {
    State->ModeDeltas[I] = ModeDeltas[I];
  }
  State->SegAbsDelta = SegAbs;
  for (I = 0u; I < 8u; I++) {
    for (J = 0u; J < VPP9_SEG_LVL_MAX; J++) {
      State->SegFeatureEnabled[I][J] = SegEnabled[I][J];
      State->SegFeatureData[I][J]    = SegData[I][J];
    }
  }
  for (I = 0u; I < 7u; I++) {
    State->SegTreeProbs[I] = SegTree[I];
  }
  for (I = 0u; I < 3u; I++) {
    State->SegPredProbs[I] = SegPred[I];
  }
  State->PrevShowFrame = H->ShowFrame;
  State->PrevWidth     = H->Width;
  State->PrevHeight    = H->Height;
  State->BitDepth      = Depth;
  State->FrameNumber++;
  return VPP9_OK;
}

/* ---- 外部 VP9 关键帧写表（只解析文本，不读写文件） ------------------------------------------------------------- */

#define VPP9_REG_TEXT_COUNT 164u
#define VPP9_REG_IOVA_LIMIT 0xFFE00000ull

typedef struct {
  uint32_t StreamGpu;
  uint32_t CtxGpu;
  uint32_t SegMapGpu;
  uint32_t SegBlockBytes;
  uint32_t RcbGpu;
  uint32_t PerFrameGpu;
  uint32_t LumaGpu;
  uint32_t ColmvGpu;
  uint64_t ResvStart;
  uint64_t ResvSize;
} VPP9_REG_ADDRS;

static inline int
Vpp9RegsFail (char *Err, size_t ErrCap, uint32_t Segment, uint32_t Entry,
              uint32_t Reg, const char *Tag, const char *Why)
{
  if ((Err != NULL) && (ErrCap != 0u)) {
    snprintf (Err, ErrCap, "section %u entry %u reg %u tag %s: %s", Segment, Entry, Reg,
              (Tag != NULL) ? Tag : "?", Why);
  }
  return 0;
}

static inline int
Vpp9RegsKernelOwned (uint32_t Reg)
{
  return (Reg == 0u) || (Reg == 0x028u) || (Reg == 0x02Cu) || (Reg == 0x380u) ||
         (Reg == 0x41Cu) || ((Reg >= 0x424u) && (Reg <= 0x430u));
}

static inline int
Vpp9RegsAddressAllowed (uint32_t Reg)
{
  return ((Reg >= 0x200u) && (Reg <= 0x238u)) || (Reg == 0x280u) || (Reg == 0x288u) ||
         ((Reg >= 0x290u) && (Reg <= 0x2B0u)) || ((Reg >= 0x2D0u) && (Reg <= 0x314u));
}

/*
 * 解析一段外部写表。文本按 SECTION <段号> 分组，每个选中段有 164 行：
 * REG <寄存器号> <标志> <原始值> <地址标签> <标签偏移>。
 * value 标签保留普通值；zero 是带地址标志的 0；其余标签换成 Addrs 里本探针的
 * 地址。只读入 Text，不执行文件或系统接口。错误写出段号、条号、寄存器与标签。
 */
static inline int
Vpp9RegsParse (const char *Text, uint32_t Segment, const VPP9_REG_ADDRS *Addrs,
               RKG_VID_SUB_PRIV *Out, char *Err, size_t ErrCap)
{
  const char *Pos = Text;
  uint32_t Count = 0u;
  uint32_t LastReg = 0xFFFFFFFFu;
  int Selected = 0;

  if ((Text == NULL) || (Addrs == NULL) || (Out == NULL)) {
    return Vpp9RegsFail (Err, ErrCap, Segment, 0u, 0u, "argument", "null input");
  }
  memset (Out, 0, sizeof (*Out));
  Out->Magic = RKG_VID_SUB_PRIV_MAGIC;
  Out->Version = RKG_VID_SUB_PRIV_VERSION;
  Out->Unit = RKG_VID_SUB_UNIT_VDPU381;
  Out->Format = 2u;

  while (*Pos != '\0') {
    const char *End = strchr (Pos, '\n');
    size_t Len = (End != NULL) ? (size_t)(End - Pos) : strlen (Pos);
    char Line[192];
    char RegS[16], FlagS[16], ValueS[16], Tag[16], OffS[16];

    if (Len >= sizeof (Line)) {
      return Vpp9RegsFail (Err, ErrCap, Segment, Count, 0u, "line", "line is too long");
    }
    memcpy (Line, Pos, Len);
    Line[Len] = '\0';
    Pos = (End != NULL) ? End + 1 : Pos + Len;
    if ((Line[0] == '\0') || (Line[0] == '#')) {
      continue;
    }
    if (sscanf (Line, "SECTION %15s", RegS) == 1) {
      uint32_t Value = (uint32_t)strtoul (RegS, NULL, 0);
      Selected = (Value == Segment) ? 1 : 0;
      continue;
    }
    if (sscanf (Line, "REG %15s %15s %15s %15s %15s", RegS, FlagS, ValueS, Tag, OffS) != 5) {
      return Vpp9RegsFail (Err, ErrCap, Segment, Count, 0u, "syntax", "expected five REG fields");
    }
    if (Selected == 0) {
      continue;
    }
    {
      uint32_t RegIndex = (uint32_t)strtoul (RegS, NULL, 0);
      uint32_t Reg = RegIndex * 4u;
      uint32_t Flags = (uint32_t)strtoul (FlagS, NULL, 0);
      uint32_t Original = (uint32_t)strtoul (ValueS, NULL, 0);
      uint32_t Offset = (uint32_t)strtoul (OffS, NULL, 0);
      uint64_t Base = 0ull;
      uint64_t Mapped = Original;
      uint32_t EntryIndex;

      if (Count >= VPP9_REG_TEXT_COUNT) {
        return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "too many entries");
      }
      if (RegIndex > RKG_VID_REG_LIMIT / 4u || (Reg & 3u) != 0u || Reg > RKG_VID_REG_LIMIT) {
        return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "register alignment or range");
      }
      if (Vpp9RegsKernelOwned (Reg)) {
        return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "kernel-owned register");
      }
      if ((LastReg != 0xFFFFFFFFu) && (Reg <= LastReg)) {
        return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "duplicate or unsorted register");
      }
      if ((Flags != 0u) && (Flags != RKG_VID_REG_F_IOVA)) {
        return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "reserved flag bits");
      }
      if ((Flags == 0u) != (strcmp (Tag, "value") == 0)) {
        return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "flag and address tag disagree");
      }
      if ((Flags & RKG_VID_REG_F_IOVA) != 0u) {
        if (!Vpp9RegsAddressAllowed (Reg)) {
          return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "not a VP9 address register");
        }
        if (strcmp (Tag, "stream") == 0) {
          Base = Addrs->StreamGpu;
        } else if (strcmp (Tag, "surface") == 0) {
          Base = Addrs->LumaGpu;
        } else if (strcmp (Tag, "colmv") == 0) {
          Base = Addrs->ColmvGpu;
        } else if (strcmp (Tag, "ctx") == 0) {
          Base = Addrs->CtxGpu;
        } else if (strcmp (Tag, "perframe") == 0) {
          Base = Addrs->PerFrameGpu;
        } else if (strcmp (Tag, "rcb") == 0) {
          Base = Addrs->RcbGpu;
        } else if (strcmp (Tag, "seg0") == 0) {
          Base = Addrs->SegMapGpu;
        } else if (strcmp (Tag, "seg1") == 0) {
          Base = (uint64_t)Addrs->SegMapGpu + Addrs->SegBlockBytes;
        } else if (strcmp (Tag, "zero") != 0) {
          return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "unknown address tag");
        }
        Mapped = Base + Offset;
        if (Mapped >= VPP9_REG_IOVA_LIMIT) {
          return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "address is above the IOVA limit");
        }
        if ((Mapped >= Addrs->ResvStart) && (Mapped - Addrs->ResvStart < Addrs->ResvSize)) {
          return Vpp9RegsFail (Err, ErrCap, Segment, Count, Reg, Tag, "address is in the reserved range");
        }
      }
      EntryIndex = Count++;
      Out->Entry[EntryIndex].Reg = (uint16_t)Reg;
      Out->Entry[EntryIndex].Flags = (uint16_t)Flags;
      Out->Entry[EntryIndex].Value = (uint32_t)Mapped;
      LastReg = Reg;
    }
  }
  Out->Count = Count;
  if (Count != VPP9_REG_TEXT_COUNT) {
    return Vpp9RegsFail (Err, ErrCap, Segment, Count, 0u, "count", "expected 164 entries");
  }
  return 1;
}

/* 取紧凑 10 位一行里的第 S 个样本，返回 P010 的 16 位样值（10 位值左移 6 位）。
   紧凑 10 位把一行看成一条低位在前的位串，样本一个接一个各占 10 位、中间没有空隙：
   第 S 个样本占第 10 × S 到 10 × S + 9 位，位号 n 在第 n / 8 字节的第 n % 8 位，所以
   每 4 个样本恰好 5 字节。一个样本总是跨两个字节，第二个字节不超出行的字节宽
   ceil(样本数 × 10 / 8)。排法与 MPP 写 MPP_FMT_YUV420SP_10BIT 帧时的拆法相同
   （utils.c 的 rearrange_pix），开发板实测按它拆出的每个样本与参照解码器相同。 */
static inline uint16_t
Vpp9Sample10 (const uint8_t *Row, uint32_t S)
{
  size_t   Bit = (size_t)S * 10u;
  uint32_t Two = (uint32_t)Row[Bit / 8u] | ((uint32_t)Row[Bit / 8u + 1u] << 8);

  return (uint16_t)(((Two >> (Bit % 8u)) & 0x3FFu) << 6);
}

#endif /* VDECPROBE_VP9_H */
