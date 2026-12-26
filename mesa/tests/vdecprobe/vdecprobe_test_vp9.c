/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_vp9.c：VP9 组：位写入器与非压缩头拼装、超帧、MF 向量、DXVA 复位、段概率、寄存器文本与紧凑 10 位拆包
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunVp9 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * VP9 的用例（vdecprobe_vp9.h）覆盖超帧切分与非压缩头解析：测试里自写一个位写入器，
 * 拼出 320x240 的 profile 0 与 profile 2 关键帧头、只帧内帧头、帧间帧头（尺寸取自参考
 * 槽与显式尺寸两种）、超帧索引坏的各种情形，逐项解回核对；超帧按 2 帧与 8 帧各拼一段，
 * 每帧长度的字节数按 1 与 2 各试一遍。libvpx 一致性码流解出的三段 VP9 向量
 * （vdecprobe_vp9_vectors.h）作为真实码流输入：每帧按同一解析器解出，解出的帧类型、
 * 尺寸、profile、show 标志与 tile 列数同生成器记下的一致，帧数、显示帧数与参照 CRC 的
 * 条数互相一致；再按同一解析加跨帧状态填 DXVA（vdecprobe_vp9.h 第二部分），逐帧核对
 * CurrPic 的表面分配与轮换、ref_frame_map、frame_refs、尺寸、帧类型与两个头大小、片
 * 控制与反馈号。delta 与段参数的复位、携带与只写一项的覆盖，加上 use_prev_in_find_mv_refs
 * 与只帧内帧、容错帧的复位，用拼出的头序列逐帧核对。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_vp9_vectors.h"
#include "vdecprobe_test_conf_priv.h"

/* ---- VP9：位写入器与非压缩头拼装 -------------------------------------------------------------------------------- */

/*
 * vdecprobe_vp9.h 的单测。用下面的位写入器按语法逐位拼出帧头与超帧，再解回核对；头部
 * 的字节数按位布局手算（如 320x240 的 profile 0 关键帧头是 157 位，按字节对齐后 20 字
 * 节），手算值与本文件外的解析器互为核对。
 */

#define VP9T_ABSENT INT32_MIN /* 段特性或量化增量"没写"时的占位值 */

typedef struct {
  uint8_t *Buf;
  size_t   Cap;
  size_t   Len;
  uint32_t Acc;
  unsigned AccBits;
  int      Overflow;
} VP9W;

static void
Vp9wInit (VP9W *W, uint8_t *Buf, size_t Cap)
{
  W->Buf      = Buf;
  W->Cap      = Cap;
  W->Len      = 0;
  W->Acc      = 0;
  W->AccBits  = 0;
  W->Overflow = 0;
}

static void
Vp9wStore (VP9W *W, uint8_t B)
{
  if (W->Len < W->Cap) {
    W->Buf[W->Len] = B;
  } else {
    W->Overflow = 1;
  }
  W->Len++;
}

static void
Vp9wPutBits (VP9W *W, uint32_t Value, unsigned Count)
{
  while (Count != 0) {
    Count--;
    W->Acc = (W->Acc << 1) | ((Value >> Count) & 1u);
    W->AccBits++;
    if (W->AccBits == 8) {
      Vp9wStore (W, (uint8_t)(W->Acc & 0xFFu));
      W->Acc     = 0;
      W->AccBits = 0;
    }
  }
}

/* 绝对值在前、符号位在后，与 Vpp9ReadSigned 同一次序。 */
static void
Vp9wSigned (VP9W *W, int32_t Value, unsigned Bits)
{
  uint32_t Mag = (Value < 0) ? (uint32_t)(-Value) : (uint32_t)Value;

  Vp9wPutBits (W, Mag, Bits);
  Vp9wPutBits (W, (Value < 0) ? 1u : 0u, 1u);
}

static void
Vp9wByteAlign (VP9W *W)
{
  while (W->AccBits != 0u) {
    Vp9wPutBits (W, 0u, 1);
  }
}

/* 压缩数据的填充：除末字节外都是 0xA5。末字节写 0，因为超帧按末字节的最高三位识别，
   0xA5 落在标记区间之外，但一帧的最后一个字节是任意值时探针都要能整帧收下。 */
static void
Vp9wPayload (VP9W *W, uint32_t Bytes)
{
  uint32_t I;

  for (I = 0u; (I + 1u) < Bytes; I++) {
    Vp9wPutBits (W, 0xA5u, 8);
  }
  Vp9wPutBits (W, 0u, 8);
}

/*
 * 关键帧头的公共前缀（到 frame_context_idx 为止）。Profile 只支持 0 与 2；DepthBit 只在
 * profile 2 用（0 是 10 位、1 是 12 位）。ColorSpace 不能是 7（SRGB 的头没有范围位，拒
 * 绝用例单独写）。
 */
static void
Vp9wKeyPrefix (VP9W *W, uint32_t Profile, uint32_t DepthBit, uint32_t ColorSpace, uint32_t ColorRange,
               uint32_t Width, uint32_t Height, int Render, uint32_t RenderWidth, uint32_t RenderHeight,
               uint32_t RefreshCtx, uint32_t Parallel, uint32_t CtxIdx)
{
  Vp9wPutBits (W, 2u, 2);                     /* frame_marker：二进制 10 */
  Vp9wPutBits (W, Profile & 1u, 1);           /* profile 低位 */
  Vp9wPutBits (W, (Profile >> 1) & 1u, 1);    /* profile 高位 */
  Vp9wPutBits (W, 0u, 1);                     /* show_existing_frame */
  Vp9wPutBits (W, 0u, 1);                     /* frame_type：0 关键帧 */
  Vp9wPutBits (W, 1u, 1);                     /* show_frame */
  Vp9wPutBits (W, 0u, 1);                     /* error_resilient_mode */
  Vp9wPutBits (W, 0x49u, 8);                  /* 帧同步码 */
  Vp9wPutBits (W, 0x83u, 8);
  Vp9wPutBits (W, 0x42u, 8);
  if (Profile >= 2u) {
    Vp9wPutBits (W, DepthBit, 1);
  }
  Vp9wPutBits (W, ColorSpace, 3);
  Vp9wPutBits (W, ColorRange, 1);
  Vp9wPutBits (W, Width - 1u, 16);
  Vp9wPutBits (W, Height - 1u, 16);
  if (Render != 0) {
    Vp9wPutBits (W, 1u, 1);
    Vp9wPutBits (W, RenderWidth - 1u, 16);
    Vp9wPutBits (W, RenderHeight - 1u, 16);
  } else {
    Vp9wPutBits (W, 0u, 1);
  }
  Vp9wPutBits (W, RefreshCtx, 1);
  Vp9wPutBits (W, Parallel, 1);
  Vp9wPutBits (W, CtxIdx, 2);
}

/* 段特性：J 0 量化、1 环路滤波、2 参考帧、3 跳过。Value 为 VP9T_ABSENT 表示没写。 */
static void
Vp9wSegFeature (VP9W *W, uint32_t J, int32_t Value)
{
  static const unsigned Bits[VPP9_SEG_LVL_MAX] = { 8u, 6u, 2u, 0u };

  if (Value == VP9T_ABSENT) {
    Vp9wPutBits (W, 0u, 1);
    return;
  }
  Vp9wPutBits (W, 1u, 1);
  if (Bits[J] != 0u) {
    Vp9wPutBits (W, (uint32_t)((Value < 0) ? -(int64_t)Value : (int64_t)Value), Bits[J]);
  }
  if ((J == 0u) || (J == 1u)) {
    Vp9wPutBits (W, (Value < 0) ? 1u : 0u, 1);
  }
}

/*
 * 环路滤波与量化（语法次序在段之前）。DeltaMode 0 是关、1 是开但不更新、2 是开且带两
 * 组 delta（delta 值为 VP9T_ABSENT 的项写"没写"位）。量化增量为 VP9T_ABSENT 时只写
 * "没有"位。
 */
static void
Vp9wLfQuant (VP9W *W, uint32_t Level, uint32_t Sharpness, int DeltaMode, const int32_t *RefD,
             const int32_t *ModeD, uint32_t QIndex, int32_t YDc, int32_t UvDc, int32_t UvAc)
{
  uint32_t I;

  Vp9wPutBits (W, Level, 6);
  Vp9wPutBits (W, Sharpness, 3);
  Vp9wPutBits (W, (DeltaMode != 0) ? 1u : 0u, 1);
  if (DeltaMode != 0) {
    Vp9wPutBits (W, (DeltaMode == 2) ? 1u : 0u, 1);
    if (DeltaMode == 2) {
      for (I = 0u; I < 4u; I++) {
        if (RefD[I] == VP9T_ABSENT) {
          Vp9wPutBits (W, 0u, 1);
        } else {
          Vp9wPutBits (W, 1u, 1);
          Vp9wSigned (W, RefD[I], 6);
        }
      }
      for (I = 0u; I < 2u; I++) {
        if (ModeD[I] == VP9T_ABSENT) {
          Vp9wPutBits (W, 0u, 1);
        } else {
          Vp9wPutBits (W, 1u, 1);
          Vp9wSigned (W, ModeD[I], 6);
        }
      }
    }
  }
  Vp9wPutBits (W, QIndex, 8);
  if (YDc != VP9T_ABSENT)  { Vp9wPutBits (W, 1u, 1); Vp9wSigned (W, YDc, 4);  } else { Vp9wPutBits (W, 0u, 1); }
  if (UvDc != VP9T_ABSENT) { Vp9wPutBits (W, 1u, 1); Vp9wSigned (W, UvDc, 4); } else { Vp9wPutBits (W, 0u, 1); }
  if (UvAc != VP9T_ABSENT) { Vp9wPutBits (W, 1u, 1); Vp9wSigned (W, UvAc, 4); } else { Vp9wPutBits (W, 0u, 1); }
}

/*
 * tile 与压缩头大小（语法次序在段之后）。ColsOnes 是列数增量里写 1 的个数，ColsStop
 * 非 0 时再补一个结束的 0 位；可写的增量位个数随帧宽变（Vpp9ReadTileInfo）。RowsOnes
 * 是行数：0 写一位 0，1 写 1 加结束的 0，2 写两个 1（行数位置 1 后必再读一位）。
 */
static void
Vp9wTileSz (VP9W *W, uint32_t Width, uint32_t ColsOnes, int ColsStop, uint32_t RowsOnes, uint32_t SzValue)
{
  uint32_t Sb64Cols = (Width + 63u) / 64u;
  uint32_t MinLog2 = 0u;
  uint32_t MaxLog2 = 0u;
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
  for (I = 0u; I < ColsOnes; I++) {
    Vp9wPutBits (W, 1u, 1);
  }
  if ((ColsStop != 0) && (ColsOnes < MaxOnes)) {
    Vp9wPutBits (W, 0u, 1);
  }
  if (RowsOnes == 0u) {
    Vp9wPutBits (W, 0u, 1);
  } else {
    Vp9wPutBits (W, 1u, 1);
    Vp9wPutBits (W, (RowsOnes > 1u) ? 1u : 0u, 1);
  }
  Vp9wPutBits (W, SzValue, 16);
}

/* 320x240 的 profile 0 关键帧：头 20 字节，压缩数据 CompBytes 字节。SzOverride 非 0 时
   16 位大小字段改写这个值（0 与越界的拒绝用例）。 */
static size_t
Vp9TBuildKeyP0 (uint8_t *Buf, size_t Cap, uint32_t CompBytes, uint32_t SzOverride)
{
  static const int32_t RefD[4]  = { -2, 1, VP9T_ABSENT, -1 };
  static const int32_t ModeD[2] = { -1, VP9T_ABSENT };
  VP9W W;

  Vp9wInit (&W, Buf, Cap);
  Vp9wKeyPrefix (&W, 0u, 0u, 2u, 0u, 320u, 240u, 0, 0u, 0u, 1u, 0u, 0u);
  Vp9wLfQuant (&W, 24u, 1u, 2, RefD, ModeD, 100u, 3, -1, VP9T_ABSENT);
  Vp9wPutBits (&W, 0u, 1);  /* segmentation_enabled：段关闭 */
  Vp9wTileSz (&W, 320u, 0u, 1, 0u, (SzOverride != 0u) ? SzOverride : CompBytes);
  Vp9wByteAlign (&W);
  Vp9wPayload (&W, CompBytes);
  return W.Len;
}

/* 320x240 的 profile 2 关键帧（10 位、全量范围）：头 15 字节；基值与三个增量全 0，即无
   损帧的量化。 */
static size_t
Vp9TBuildKeyP2 (uint8_t *Buf, size_t Cap, uint32_t CompBytes, uint32_t SzOverride)
{
  VP9W W;

  Vp9wInit (&W, Buf, Cap);
  Vp9wKeyPrefix (&W, 2u, 0u, 2u, 1u, 320u, 240u, 0, 0u, 0u, 0u, 1u, 2u);
  Vp9wLfQuant (&W, 0u, 0u, 0, NULL, NULL, 0u, VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
  Vp9wPutBits (&W, 0u, 1);  /* segmentation_enabled：段关闭 */
  Vp9wTileSz (&W, 320u, 0u, 1, 1u, (SzOverride != 0u) ? SzOverride : CompBytes);
  Vp9wByteAlign (&W);
  Vp9wPayload (&W, CompBytes);
  return W.Len;
}

/* 解析并要求成功；失败时写原因并返回 0，成功时 H 里是逐字段的取值。 */
static int
Vp9TParseOk (const uint8_t *Data, size_t Bytes, const VPP9_SLOTS *Slots, VPP9_HEADER *H)
{
  int Rc = Vpp9ParseHeader (Data, Bytes, Slots, H);

  if (Rc != VPP9_OK) {
    Why ("parse returned %d at %s", Rc, (H->ErrField != NULL) ? H->ErrField : "?");
    return 0;
  }
  return 1;
}

/* 解析并要求以 Code 失败，且字段名是 Field。 */
static int
Vp9TParseFail (const uint8_t *Data, size_t Bytes, int Code, const char *Field)
{
  VPP9_HEADER H;
  int         Rc = Vpp9ParseHeader (Data, Bytes, NULL, &H);

  if (Rc != Code) {
    Why ("parse returned %d (%s), expected %d at %s", Rc,
         (H.ErrField != NULL) ? H.ErrField : "?", Code, Field);
    return 0;
  }
  if ((H.ErrField == NULL) || (strcmp (H.ErrField, Field) != 0)) {
    Why ("error field is %s, expected %s", (H.ErrField != NULL) ? H.ErrField : "(null)", Field);
    return 0;
  }
  return 1;
}

/* 拆超帧并要求帧数是 Count。 */
static int
Vp9TSplitOk (const uint8_t *Data, size_t Bytes, uint32_t Count, VPP9_SUPERFRAME *Sf)
{
  int Rc = Vpp9SplitSuperframe (Data, Bytes, Sf);

  if (Rc != VPP9_OK) {
    Why ("split returned %d at %s", Rc, (Sf->ErrField != NULL) ? Sf->ErrField : "?");
    return 0;
  }
  if (Sf->FrameCount != Count) {
    Why ("split frame count %u, expected %u", (unsigned)Sf->FrameCount, (unsigned)Count);
    return 0;
  }
  return 1;
}

/* 把若干帧拼成超帧：帧数据在前，索引（标记字节、每帧长度小端、标记字节）在后；长度
   字段的字节数按最大帧长取 1～4。 */
static size_t
Vp9TBuildSuperframe (uint8_t *Dst, size_t Cap, const uint8_t *const *Frames, const size_t *Sizes,
                     uint32_t Count)
{
  VP9W   W;
  size_t Max = 0;
  unsigned Mag = 1;
  uint32_t I;
  size_t   J;
  uint8_t  Marker;

  Vp9wInit (&W, Dst, Cap);
  for (I = 0u; I < Count; I++) {
    for (J = 0; J < Sizes[I]; J++) {
      Vp9wStore (&W, Frames[I][J]);
    }
    if (Sizes[I] > Max) {
      Max = Sizes[I];
    }
  }
  while ((Mag < 4u) && ((Max >> (Mag * 8u)) != 0u)) {
    Mag++;
  }
  Marker = (uint8_t)(0xC0u | ((Mag - 1u) << 3) | (Count - 1u));
  Vp9wStore (&W, Marker);
  for (I = 0u; I < Count; I++) {
    for (J = 0; J < (size_t)Mag; J++) {
      Vp9wStore (&W, (uint8_t)((Sizes[I] >> (J * 8u)) & 0xFFu));
    }
  }
  Vp9wStore (&W, Marker);
  return W.Len;
}

/* 320x240 的 profile 0 关键帧逐字段核对；头 20 字节（156 位加 4 个对齐 0 位，六个
   delta 里有两个只写"没写"位）按 Vp9wKeyPrefix、Vp9wLfQuant 的位次手算。 */
static void
TestVp9KeyP0 (void)
{
  static uint8_t  Buf[512];
  size_t          Len;
  VPP9_HEADER     H;
  uint32_t        I;
  int             Ok;

  g_why[0] = '\0';
  Len = Vp9TBuildKeyP0 (Buf, sizeof (Buf), 37u, 0u);
  Ok = ExpectU32 ("p0 length", (uint32_t)Len, 57u);
  Ok = Ok && Vp9TParseOk (Buf, Len, NULL, &H);
  Ok = Ok && ExpectU32 ("p0 profile", H.Profile, 0u);
  Ok = Ok && ExpectU32 ("p0 frame type", H.FrameType, VPP9_KEY_FRAME);
  Ok = Ok && ExpectU32 ("p0 show frame", H.ShowFrame, 1u);
  Ok = Ok && ExpectU32 ("p0 error resilient", H.ErrorResilient, 0u);
  Ok = Ok && ExpectU32 ("p0 intra only", H.IntraOnly, 0u);
  Ok = Ok && ExpectU32 ("p0 refresh flags", H.RefreshFrameFlags, 0xFFu);
  Ok = Ok && ExpectU32 ("p0 bit depth", H.BitDepth, 8u);
  Ok = Ok && ExpectU32 ("p0 color space", H.ColorSpace, 2u);
  Ok = Ok && ExpectU32 ("p0 color range", H.ColorRange, 0u);
  Ok = Ok && ExpectU32 ("p0 subsampling x", H.SubsamplingX, 1u);
  Ok = Ok && ExpectU32 ("p0 subsampling y", H.SubsamplingY, 1u);
  Ok = Ok && ExpectU32 ("p0 width", H.Width, 320u);
  Ok = Ok && ExpectU32 ("p0 height", H.Height, 240u);
  Ok = Ok && ExpectU32 ("p0 size from ref", H.SizeFromRef, VPP9_NO_REF);
  Ok = Ok && ExpectU32 ("p0 render present", H.RenderPresent, 0u);
  Ok = Ok && ExpectU32 ("p0 refresh ctx", H.RefreshFrameContext, 1u);
  Ok = Ok && ExpectU32 ("p0 frame parallel", H.FrameParallelDecoding, 0u);
  Ok = Ok && ExpectU32 ("p0 context idx", H.FrameContextIdx, 0u);
  Ok = Ok && ExpectU32 ("p0 loop filter level", H.LoopFilterLevel, 24u);
  Ok = Ok && ExpectU32 ("p0 loop filter sharpness", H.LoopFilterSharpness, 1u);
  Ok = Ok && ExpectU32 ("p0 loop delta enabled", H.LoopDeltaEnabled, 1u);
  Ok = Ok && ExpectU32 ("p0 loop delta update", H.LoopDeltaUpdate, 1u);
  Ok = Ok && ExpectI32 ("p0 ref delta 0", H.RefDeltas[0], -2);
  Ok = Ok && ExpectI32 ("p0 ref delta 1", H.RefDeltas[1], 1);
  Ok = Ok && ExpectI32 ("p0 ref delta 2", H.RefDeltas[2], 0);
  Ok = Ok && ExpectI32 ("p0 ref delta 3", H.RefDeltas[3], -1);
  Ok = Ok && ExpectI32 ("p0 mode delta 0", H.ModeDeltas[0], -1);
  Ok = Ok && ExpectI32 ("p0 mode delta 1", H.ModeDeltas[1], 0);
  Ok = Ok && ExpectU32 ("p0 base qindex", H.BaseQIndex, 100u);
  Ok = Ok && ExpectI32 ("p0 y dc delta", H.YDcDeltaQ, 3);
  Ok = Ok && ExpectI32 ("p0 uv dc delta", H.UvDcDeltaQ, -1);
  Ok = Ok && ExpectI32 ("p0 uv ac delta", H.UvAcDeltaQ, 0);
  Ok = Ok && ExpectU32 ("p0 lossless", H.Lossless, 0u);
  Ok = Ok && ExpectU32 ("p0 seg enabled", H.Seg.Enabled, 0u);
  /* 320 宽的超块列数是 5，tile 列数上限为 0，不读列数增量位。头 156 位对齐到
     20 字节是这一事实的核对。 */
  Ok = Ok && ExpectU32 ("p0 log2 tile cols", H.Log2TileCols, 0u);
  Ok = Ok && ExpectU32 ("p0 log2 tile rows", H.Log2TileRows, 0u);
  Ok = Ok && ExpectU32 ("p0 header bytes", H.HeaderBytes, 20u);
  Ok = Ok && ExpectU32 ("p0 first partition size", H.FirstPartitionSize, 37u);
  Ok = Ok && ExpectU32 ("p0 total", H.HeaderBytes + H.FirstPartitionSize, (uint32_t)Len);
  for (I = 20u; I < Len; I++) {
    if ((I + 1u < Len) && (Buf[I] != 0xA5u)) {
      Why ("p0 payload byte %u is 0x%02X, expected 0xA5", (unsigned)I, (unsigned)Buf[I]);
      Ok = 0;
      break;
    }
  }
  Expect ("vp9-key-p0", Ok);
}

/* 320x240 的 profile 2 关键帧：多一位位深选择、少环路滤波 delta，量化全 0 即无损。 */
static void
TestVp9KeyP2 (void)
{
  static uint8_t  Buf[512];
  size_t          Len;
  VPP9_HEADER     H;
  int             Ok;

  g_why[0] = '\0';
  Len = Vp9TBuildKeyP2 (Buf, sizeof (Buf), 21u, 0u);
  Ok = ExpectU32 ("p2 length", (uint32_t)Len, 36u);
  Ok = Ok && Vp9TParseOk (Buf, Len, NULL, &H);
  Ok = Ok && ExpectU32 ("p2 profile", H.Profile, 2u);
  Ok = Ok && ExpectU32 ("p2 bit depth", H.BitDepth, 10u);
  Ok = Ok && ExpectU32 ("p2 color space", H.ColorSpace, 2u);
  Ok = Ok && ExpectU32 ("p2 color range", H.ColorRange, 1u);
  Ok = Ok && ExpectU32 ("p2 subsampling x", H.SubsamplingX, 1u);
  Ok = Ok && ExpectU32 ("p2 subsampling y", H.SubsamplingY, 1u);
  Ok = Ok && ExpectU32 ("p2 width", H.Width, 320u);
  Ok = Ok && ExpectU32 ("p2 height", H.Height, 240u);
  Ok = Ok && ExpectU32 ("p2 refresh flags", H.RefreshFrameFlags, 0xFFu);
  Ok = Ok && ExpectU32 ("p2 refresh ctx", H.RefreshFrameContext, 0u);
  Ok = Ok && ExpectU32 ("p2 frame parallel", H.FrameParallelDecoding, 1u);
  Ok = Ok && ExpectU32 ("p2 context idx", H.FrameContextIdx, 2u);
  Ok = Ok && ExpectU32 ("p2 loop filter level", H.LoopFilterLevel, 0u);
  Ok = Ok && ExpectU32 ("p2 loop delta enabled", H.LoopDeltaEnabled, 0u);
  Ok = Ok && ExpectU32 ("p2 base qindex", H.BaseQIndex, 0u);
  Ok = Ok && ExpectI32 ("p2 y dc delta", H.YDcDeltaQ, 0);
  Ok = Ok && ExpectI32 ("p2 uv dc delta", H.UvDcDeltaQ, 0);
  Ok = Ok && ExpectI32 ("p2 uv ac delta", H.UvAcDeltaQ, 0);
  Ok = Ok && ExpectU32 ("p2 lossless", H.Lossless, 1u);
  Ok = Ok && ExpectU32 ("p2 log2 tile cols", H.Log2TileCols, 0u);
  Ok = Ok && ExpectU32 ("p2 log2 tile rows", H.Log2TileRows, 1u);
  Ok = Ok && ExpectU32 ("p2 header bytes", H.HeaderBytes, 15u);
  Ok = Ok && ExpectU32 ("p2 first partition size", H.FirstPartitionSize, 21u);
  Ok = Ok && ExpectU32 ("p2 total", H.HeaderBytes + H.FirstPartitionSize, (uint32_t)Len);
  Expect ("vp9-key-p2", Ok);
}

/* 448 宽有 7 个超块列，上限为 0，不写列数增量位；512 宽有 8 列，上限为 1，写一位结束
   0（按 MPP 的算式 (4 << k) <= sb_cols，8 列比 7 列多一个可写位）。两例的列数都保持 0；
   512 宽多出的这位把压缩头大小右移一位，补到字节后头是 15 字节、总长 35，448 宽仍是
   14 字节、总长 34。 */
static void
TestVp9TileColsWidth (void)
{
  static const uint32_t k_width[2] = { 448u, 512u };
  static uint8_t        Buf[512];
  VP9W                  W;
  VPP9_HEADER           H;
  uint32_t              I;
  int                   Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; I < 2u; I++) {
    Vp9wInit (&W, Buf, sizeof (Buf));
    Vp9wKeyPrefix (&W, 0u, 0u, 2u, 0u, k_width[I], 240u, 0, 0u, 0u, 1u, 0u, 0u);
    Vp9wLfQuant (&W, 10u, 0u, 0, NULL, NULL, 128u, VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
    Vp9wPutBits (&W, 0u, 1);   /* segmentation_enabled：段关闭 */
    /* 448 宽（7 列）上限 0 不写增量位；512 宽（8 列）上限 1，Vp9wTileSz 补结束位 0。 */
    Vp9wTileSz (&W, k_width[I], 0u, 1, 0u, 20u);
    Vp9wByteAlign (&W);
    Vp9wPayload (&W, 20u);
    Ok = Ok && ExpectU32 ("tilecols length", (uint32_t)W.Len, (k_width[I] > 448u) ? 35u : 34u);
    Ok = Ok && (W.Overflow == 0);
    Ok = Ok && Vp9TParseOk (Buf, W.Len, NULL, &H);
    Ok = Ok && ExpectU32 ("tilecols width", H.Width, k_width[I]);
    Ok = Ok && ExpectU32 ("tilecols log2 tile cols", H.Log2TileCols, 0u);
    Ok = Ok && ExpectU32 ("tilecols log2 tile rows", H.Log2TileRows, 0u);
    Ok = Ok && ExpectU32 ("tilecols header bytes", H.HeaderBytes,
                          (k_width[I] > 448u) ? 15u : 14u);
    Ok = Ok && ExpectU32 ("tilecols first partition size", H.FirstPartitionSize, 20u);
    Ok = Ok && ExpectU32 ("tilecols total", H.HeaderBytes + H.FirstPartitionSize, (uint32_t)W.Len);
  }
  Expect ("vp9-tile-cols-width", Ok);
}

/* 640x480 的只帧内帧：帧间帧的类型位、不显示、只帧内位、上下文复位与显式尺寸、渲染
   尺寸都在，640 宽的列数增量最多 1 位、这里写结束位 0。 */
static void
TestVp9IntraOnly (void)
{
  static uint8_t  Buf[512];
  VP9W            W;
  VPP9_HEADER     H;
  int             Ok;

  g_why[0] = '\0';
  Vp9wInit (&W, Buf, sizeof (Buf));
  Vp9wPutBits (&W, 2u, 2);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);   /* show_existing_frame */
  Vp9wPutBits (&W, 1u, 1);   /* frame_type：帧间帧 */
  Vp9wPutBits (&W, 0u, 1);   /* show_frame：不显示 */
  Vp9wPutBits (&W, 0u, 1);   /* error_resilient_mode */
  Vp9wPutBits (&W, 1u, 1);   /* intra_only */
  Vp9wPutBits (&W, 2u, 2);   /* reset_frame_context */
  Vp9wPutBits (&W, 0x49u, 8);
  Vp9wPutBits (&W, 0x83u, 8);
  Vp9wPutBits (&W, 0x42u, 8);
  /* profile 0 的只帧内帧没有颜色语法 */
  Vp9wPutBits (&W, 0x3Cu, 8);  /* refresh_frame_flags：0x3C */
  Vp9wPutBits (&W, 639u, 16);
  Vp9wPutBits (&W, 479u, 16);
  Vp9wPutBits (&W, 1u, 1);   /* 带渲染尺寸 */
  Vp9wPutBits (&W, 799u, 16);
  Vp9wPutBits (&W, 449u, 16);
  Vp9wPutBits (&W, 1u, 1);   /* refresh_frame_context */
  Vp9wPutBits (&W, 0u, 1);   /* frame_parallel_decoding_mode */
  Vp9wPutBits (&W, 1u, 2);   /* frame_context_idx */
  Vp9wLfQuant (&W, 10u, 0u, 1, NULL, NULL, 128u, VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
  Vp9wPutBits (&W, 0u, 1);   /* segmentation_enabled：段关闭 */
  /* 640 宽的列数增量最多 1 位，这里写一个结束的 0 位（列数保持 0） */
  Vp9wTileSz (&W, 640u, 0u, 1, 0u, 40u);
  Vp9wByteAlign (&W);
  Vp9wPayload (&W, 40u);
  Ok = ExpectU32 ("intra length", (uint32_t)W.Len, 60u);
  Ok = Ok && (W.Overflow == 0);
  Ok = Ok && Vp9TParseOk (Buf, W.Len, NULL, &H);
  Ok = Ok && ExpectU32 ("intra frame type", H.FrameType, VPP9_INTER_FRAME);
  Ok = Ok && ExpectU32 ("intra intra only", H.IntraOnly, 1u);
  Ok = Ok && ExpectU32 ("intra show frame", H.ShowFrame, 0u);
  Ok = Ok && ExpectU32 ("intra reset ctx", H.ResetFrameContext, 2u);
  Ok = Ok && ExpectU32 ("intra refresh flags", H.RefreshFrameFlags, 0x3Cu);
  Ok = Ok && ExpectU32 ("intra width", H.Width, 640u);
  Ok = Ok && ExpectU32 ("intra height", H.Height, 480u);
  Ok = Ok && ExpectU32 ("intra render present", H.RenderPresent, 1u);
  Ok = Ok && ExpectU32 ("intra render width", H.RenderWidth, 800u);
  Ok = Ok && ExpectU32 ("intra render height", H.RenderHeight, 450u);
  Ok = Ok && ExpectU32 ("intra refresh ctx", H.RefreshFrameContext, 1u);
  Ok = Ok && ExpectU32 ("intra context idx", H.FrameContextIdx, 1u);
  Ok = Ok && ExpectU32 ("intra loop delta enabled", H.LoopDeltaEnabled, 1u);
  Ok = Ok && ExpectU32 ("intra loop delta update", H.LoopDeltaUpdate, 0u);
  Ok = Ok && ExpectU32 ("intra base qindex", H.BaseQIndex, 128u);
  Ok = Ok && ExpectU32 ("intra log2 tile cols", H.Log2TileCols, 0u);
  Ok = Ok && ExpectU32 ("intra log2 tile rows", H.Log2TileRows, 0u);
  Ok = Ok && ExpectU32 ("intra header bytes", H.HeaderBytes, 20u);
  Ok = Ok && ExpectU32 ("intra first partition size", H.FirstPartitionSize, 40u);
  Expect ("vp9-intra-only", Ok);
}

/* 1280x720 的帧间帧（尺寸取自参考槽 2、可切换插值滤波、段两棵树与四个特性齐全）与
   4096x2160 的帧间帧（显式尺寸、固定插值滤波、渲染尺寸、列数增量写到结束位）。另核对
   参考槽没有尺寸时的拒绝。 */
static void
TestVp9Inter (void)
{
  static uint8_t  BufA[512];
  static uint8_t  BufB[512];
  VPP9_SLOTS      Slots;
  VPP9_HEADER     H;
  VP9W            W;
  int             Ok;

  g_why[0] = '\0';
  memset (&Slots, 0, sizeof (Slots));
  Slots.Width[2]  = 1280u;
  Slots.Height[2] = 720u;
  Slots.Width[4]  = 1920u;
  Slots.Height[4] = 1080u;

  /* A：尺寸取自参考槽。头按位次手算是 272 位，对齐后 34 字节。 */
  Vp9wInit (&W, BufA, sizeof (BufA));
  Vp9wPutBits (&W, 2u, 2);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);   /* show_existing_frame */
  Vp9wPutBits (&W, 1u, 1);   /* frame_type */
  Vp9wPutBits (&W, 1u, 1);   /* show_frame */
  Vp9wPutBits (&W, 0u, 1);   /* error_resilient_mode */
  /* show_frame 为 1，头里没有 intra_only 位 */
  Vp9wPutBits (&W, 1u, 2);   /* reset_frame_context */
  Vp9wPutBits (&W, 0x04u, 8);  /* refresh_frame_flags */
  Vp9wPutBits (&W, 4u, 3); Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 7u, 3); Vp9wPutBits (&W, 1u, 1);
  Vp9wPutBits (&W, 2u, 3); Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);   /* 尺寸不取自第 0 个参考 */
  Vp9wPutBits (&W, 0u, 1);   /* 不取自第 1 个 */
  Vp9wPutBits (&W, 1u, 1);   /* 取自第 2 个（它的槽号是 RefIdx[2] = 2） */
  Vp9wPutBits (&W, 0u, 1);   /* 不带渲染尺寸 */
  Vp9wPutBits (&W, 1u, 1);   /* allow_high_precision_mv */
  Vp9wPutBits (&W, 1u, 1);   /* interp_filter：可切换 */
  Vp9wPutBits (&W, 0u, 1);   /* refresh_frame_context */
  Vp9wPutBits (&W, 1u, 1);   /* frame_parallel_decoding_mode */
  Vp9wPutBits (&W, 3u, 2);   /* frame_context_idx */
  {
    static const int32_t RefD[4]  = { -2, 1, VP9T_ABSENT, -1 };
    static const int32_t ModeD[2] = { 2, VP9T_ABSENT };
    uint32_t S;

    Vp9wLfQuant (&W, 32u, 2u, 2, RefD, ModeD, 220u, VP9T_ABSENT, 5, -3);
    /* 段：两棵概率树全写、时域更新全写、八个段里四个带特性 */
    Vp9wPutBits (&W, 1u, 1);   /* segmentation_enabled */
    Vp9wPutBits (&W, 1u, 1);   /* update_map */
    for (S = 0u; S < 7u; S++) {
      Vp9wPutBits (&W, 1u, 1);
      Vp9wPutBits (&W, 10u * (S + 1u), 8);
    }
    Vp9wPutBits (&W, 1u, 1);   /* temporal_update */
    for (S = 0u; S < 3u; S++) {
      Vp9wPutBits (&W, 1u, 1);
      Vp9wPutBits (&W, 200u + 10u * S, 8);
    }
    Vp9wPutBits (&W, 1u, 1);   /* update_data */
    Vp9wPutBits (&W, 1u, 1);   /* abs_delta：特性数据是绝对值 */
    Vp9wSegFeature (&W, 0u, 100);   /* 段 0 量化 100 */
    Vp9wSegFeature (&W, 1u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 2u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 3u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 0u, VP9T_ABSENT);  /* 段 1 全不写 */
    Vp9wSegFeature (&W, 1u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 2u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 3u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 0u, VP9T_ABSENT);  /* 段 2 环路滤波 -10 */
    Vp9wSegFeature (&W, 1u, -10);
    Vp9wSegFeature (&W, 2u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 3u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 0u, VP9T_ABSENT);  /* 段 3 全不写 */
    Vp9wSegFeature (&W, 1u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 2u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 3u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 0u, VP9T_ABSENT);  /* 段 4 全不写 */
    Vp9wSegFeature (&W, 1u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 2u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 3u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 0u, VP9T_ABSENT);  /* 段 5 参考帧 1（无符号两位） */
    Vp9wSegFeature (&W, 1u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 2u, 1);
    Vp9wSegFeature (&W, 3u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 0u, VP9T_ABSENT);  /* 段 6 全不写 */
    Vp9wSegFeature (&W, 1u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 2u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 3u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 0u, VP9T_ABSENT);  /* 段 7 跳过（没有数据位） */
    Vp9wSegFeature (&W, 1u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 2u, VP9T_ABSENT);
    Vp9wSegFeature (&W, 3u, 0);
    /* 1280 宽的列数上限为 2，写两个 1 后已经到上限，不再写结束位。 */
    Vp9wTileSz (&W, 1280u, 2u, 1, 2u, 50u);
  }
  Vp9wByteAlign (&W);
  Vp9wPayload (&W, 50u);

  Ok = ExpectU32 ("inter A length", (uint32_t)W.Len, 84u);
  Ok = Ok && (W.Overflow == 0);
  Ok = Ok && Vp9TParseOk (BufA, W.Len, &Slots, &H);
  Ok = Ok && ExpectU32 ("inter A frame type", H.FrameType, VPP9_INTER_FRAME);
  Ok = Ok && ExpectU32 ("inter A intra only", H.IntraOnly, 0u);
  Ok = Ok && ExpectU32 ("inter A reset ctx", H.ResetFrameContext, 1u);
  Ok = Ok && ExpectU32 ("inter A refresh flags", H.RefreshFrameFlags, 0x04u);
  Ok = Ok && ExpectU32 ("inter A ref idx 0", H.RefIdx[0], 4u);
  Ok = Ok && ExpectU32 ("inter A ref idx 1", H.RefIdx[1], 7u);
  Ok = Ok && ExpectU32 ("inter A ref idx 2", H.RefIdx[2], 2u);
  Ok = Ok && ExpectU32 ("inter A sign bias 0", H.RefSignBias[0], 0u);
  Ok = Ok && ExpectU32 ("inter A sign bias 1", H.RefSignBias[1], 1u);
  Ok = Ok && ExpectU32 ("inter A sign bias 2", H.RefSignBias[2], 0u);
  Ok = Ok && ExpectU32 ("inter A size from ref", H.SizeFromRef, 2u);
  Ok = Ok && ExpectU32 ("inter A width", H.Width, 1280u);
  Ok = Ok && ExpectU32 ("inter A height", H.Height, 720u);
  Ok = Ok && ExpectU32 ("inter A render present", H.RenderPresent, 0u);
  Ok = Ok && ExpectU32 ("inter A high precision mv", H.AllowHighPrecisionMv, 1u);
  Ok = Ok && ExpectU32 ("inter A interp filter", H.InterpFilter, VPP9_INTERP_SWITCHABLE);
  Ok = Ok && ExpectU32 ("inter A refresh ctx", H.RefreshFrameContext, 0u);
  Ok = Ok && ExpectU32 ("inter A frame parallel", H.FrameParallelDecoding, 1u);
  Ok = Ok && ExpectU32 ("inter A context idx", H.FrameContextIdx, 3u);
  Ok = Ok && ExpectU32 ("inter A loop filter level", H.LoopFilterLevel, 32u);
  Ok = Ok && ExpectU32 ("inter A loop filter sharpness", H.LoopFilterSharpness, 2u);
  Ok = Ok && ExpectU32 ("inter A loop delta enabled", H.LoopDeltaEnabled, 1u);
  Ok = Ok && ExpectU32 ("inter A loop delta update", H.LoopDeltaUpdate, 1u);
  Ok = Ok && ExpectI32 ("inter A ref delta 0", H.RefDeltas[0], -2);
  Ok = Ok && ExpectI32 ("inter A ref delta 1", H.RefDeltas[1], 1);
  Ok = Ok && ExpectI32 ("inter A ref delta 3", H.RefDeltas[3], -1);
  Ok = Ok && ExpectI32 ("inter A mode delta 0", H.ModeDeltas[0], 2);
  Ok = Ok && ExpectU32 ("inter A base qindex", H.BaseQIndex, 220u);
  Ok = Ok && ExpectI32 ("inter A uv dc delta", H.UvDcDeltaQ, 5);
  Ok = Ok && ExpectI32 ("inter A uv ac delta", H.UvAcDeltaQ, -3);
  Ok = Ok && ExpectU32 ("inter A seg enabled", H.Seg.Enabled, 1u);
  Ok = Ok && ExpectU32 ("inter A seg update map", H.Seg.UpdateMap, 1u);
  Ok = Ok && ExpectU32 ("inter A seg tree 0", H.Seg.TreeProbs[0], 10u);
  Ok = Ok && ExpectU32 ("inter A seg tree 6", H.Seg.TreeProbs[6], 70u);
  Ok = Ok && ExpectU32 ("inter A seg temporal", H.Seg.TemporalUpdate, 1u);
  Ok = Ok && ExpectU32 ("inter A seg pred 0", H.Seg.PredProbs[0], 200u);
  Ok = Ok && ExpectU32 ("inter A seg pred 2", H.Seg.PredProbs[2], 220u);
  Ok = Ok && ExpectU32 ("inter A seg update data", H.Seg.UpdateData, 1u);
  Ok = Ok && ExpectU32 ("inter A seg abs delta", H.Seg.AbsDelta, 1u);
  Ok = Ok && ExpectU32 ("inter A seg 0 q enabled", H.Seg.FeatureEnabled[0][0], 1u);
  Ok = Ok && ExpectI32 ("inter A seg 0 q value", H.Seg.FeatureData[0][0], 100);
  Ok = Ok && ExpectU32 ("inter A seg 2 lf enabled", H.Seg.FeatureEnabled[2][1], 1u);
  Ok = Ok && ExpectI32 ("inter A seg 2 lf value", H.Seg.FeatureData[2][1], -10);
  Ok = Ok && ExpectU32 ("inter A seg 5 ref enabled", H.Seg.FeatureEnabled[5][2], 1u);
  Ok = Ok && ExpectI32 ("inter A seg 5 ref value", H.Seg.FeatureData[5][2], 1);
  Ok = Ok && ExpectU32 ("inter A seg 7 skip enabled", H.Seg.FeatureEnabled[7][3], 1u);
  Ok = Ok && ExpectI32 ("inter A seg 7 skip value", H.Seg.FeatureData[7][3], 0);
  Ok = Ok && ExpectU32 ("inter A seg 1 q enabled", H.Seg.FeatureEnabled[1][0], 0u);
  Ok = Ok && ExpectU32 ("inter A log2 tile cols", H.Log2TileCols, 2u);
  Ok = Ok && ExpectU32 ("inter A log2 tile rows", H.Log2TileRows, 2u);
  Ok = Ok && ExpectU32 ("inter A header bytes", H.HeaderBytes, 34u);
  Ok = Ok && ExpectU32 ("inter A first partition size", H.FirstPartitionSize, 50u);
  Ok = Ok && ExpectU32 ("inter A total", H.HeaderBytes + H.FirstPartitionSize, (uint32_t)W.Len);

  /* 同一段码流换用 Vp9TParseFail（它不带槽表）：尺寸取自参考就解不下去 */
  Ok = Ok && Vp9TParseFail (BufA, W.Len, VPP9_ERR_RANGE, "ref slot size");

  /* B：显式尺寸、固定插值滤波、带渲染尺寸。 */
  Vp9wInit (&W, BufB, sizeof (BufB));
  Vp9wPutBits (&W, 2u, 2);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);   /* show_existing_frame */
  Vp9wPutBits (&W, 1u, 1);   /* frame_type */
  Vp9wPutBits (&W, 1u, 1);   /* show_frame */
  Vp9wPutBits (&W, 0u, 1);   /* error_resilient_mode */
  Vp9wPutBits (&W, 3u, 2);   /* reset_frame_context */
  Vp9wPutBits (&W, 0x40u, 8);  /* refresh_frame_flags */
  Vp9wPutBits (&W, 1u, 3); Vp9wPutBits (&W, 1u, 1);
  Vp9wPutBits (&W, 0u, 3); Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 5u, 3); Vp9wPutBits (&W, 1u, 1);
  Vp9wPutBits (&W, 0u, 1);   /* 尺寸不取自参考 */
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 4095u, 16);
  Vp9wPutBits (&W, 2159u, 16);
  Vp9wPutBits (&W, 1u, 1);   /* 带渲染尺寸 */
  Vp9wPutBits (&W, 3839u, 16);
  Vp9wPutBits (&W, 2159u, 16);
  Vp9wPutBits (&W, 0u, 1);   /* allow_high_precision_mv */
  Vp9wPutBits (&W, 0u, 1);   /* interp_filter：固定 */
  Vp9wPutBits (&W, 2u, 2);   /* 八抽头锐利 */
  Vp9wPutBits (&W, 1u, 1);   /* refresh_frame_context */
  Vp9wPutBits (&W, 0u, 1);   /* frame_parallel_decoding_mode */
  Vp9wPutBits (&W, 1u, 2);   /* frame_context_idx */
  Vp9wLfQuant (&W, 63u, 7u, 1, NULL, NULL, 255u, -8, VP9T_ABSENT, 7);
  Vp9wPutBits (&W, 0u, 1);   /* segmentation_enabled */
  /* 4096 宽（64 列）的列数上限为 4，写三个 1 后再补结束的 0 位。 */
  Vp9wTileSz (&W, 4096u, 3u, 1, 0u, 33u);
  Vp9wByteAlign (&W);
  Vp9wPayload (&W, 33u);

  Ok = Ok && Vp9TParseOk (BufB, W.Len, NULL, &H);
  Ok = Ok && ExpectU32 ("inter B reset ctx", H.ResetFrameContext, 3u);
  Ok = Ok && ExpectU32 ("inter B refresh flags", H.RefreshFrameFlags, 0x40u);
  Ok = Ok && ExpectU32 ("inter B ref idx 0", H.RefIdx[0], 1u);
  Ok = Ok && ExpectU32 ("inter B ref idx 1", H.RefIdx[1], 0u);
  Ok = Ok && ExpectU32 ("inter B ref idx 2", H.RefIdx[2], 5u);
  Ok = Ok && ExpectU32 ("inter B sign bias 0", H.RefSignBias[0], 1u);
  Ok = Ok && ExpectU32 ("inter B sign bias 2", H.RefSignBias[2], 1u);
  Ok = Ok && ExpectU32 ("inter B size from ref", H.SizeFromRef, VPP9_NO_REF);
  Ok = Ok && ExpectU32 ("inter B width", H.Width, 4096u);
  Ok = Ok && ExpectU32 ("inter B height", H.Height, 2160u);
  Ok = Ok && ExpectU32 ("inter B render present", H.RenderPresent, 1u);
  Ok = Ok && ExpectU32 ("inter B render width", H.RenderWidth, 3840u);
  Ok = Ok && ExpectU32 ("inter B render height", H.RenderHeight, 2160u);
  Ok = Ok && ExpectU32 ("inter B high precision mv", H.AllowHighPrecisionMv, 0u);
  Ok = Ok && ExpectU32 ("inter B interp filter", H.InterpFilter, 2u);
  Ok = Ok && ExpectU32 ("inter B refresh ctx", H.RefreshFrameContext, 1u);
  Ok = Ok && ExpectU32 ("inter B frame parallel", H.FrameParallelDecoding, 0u);
  Ok = Ok && ExpectU32 ("inter B context idx", H.FrameContextIdx, 1u);
  Ok = Ok && ExpectU32 ("inter B loop filter level", H.LoopFilterLevel, 63u);
  Ok = Ok && ExpectU32 ("inter B loop filter sharpness", H.LoopFilterSharpness, 7u);
  Ok = Ok && ExpectU32 ("inter B loop delta enabled", H.LoopDeltaEnabled, 1u);
  Ok = Ok && ExpectU32 ("inter B loop delta update", H.LoopDeltaUpdate, 0u);
  Ok = Ok && ExpectI32 ("inter B ref delta 0", H.RefDeltas[0], 0);
  Ok = Ok && ExpectU32 ("inter B base qindex", H.BaseQIndex, 255u);
  Ok = Ok && ExpectI32 ("inter B y dc delta", H.YDcDeltaQ, -8);
  Ok = Ok && ExpectI32 ("inter B uv ac delta", H.UvAcDeltaQ, 7);
  Ok = Ok && ExpectU32 ("inter B seg enabled", H.Seg.Enabled, 0u);
  Ok = Ok && ExpectU32 ("inter B log2 tile cols", H.Log2TileCols, 3u);
  Ok = Ok && ExpectU32 ("inter B log2 tile rows", H.Log2TileRows, 0u);
  Ok = Ok && ExpectU32 ("inter B first partition size", H.FirstPartitionSize, 33u);
  Ok = Ok && ExpectU32 ("inter B total", H.HeaderBytes + H.FirstPartitionSize, (uint32_t)W.Len);
  Expect ("vp9-inter", Ok);
}

/* 固定插值滤波的 320x240 帧间帧：2 位固定索引 0、1、3 各解回一遍（索引 2 与可切换在
   vp9-inter 里），头 15 字节按位次手算；滤波字段之后的环路滤波、量化与压缩头大小都对，
   说明滤波字段的位置没有移位。 */
static void
TestVp9InterpFixed (void)
{
  static const uint32_t k_filter[3] = { 0u, 1u, 3u };
  static uint8_t        Buf[512];
  VP9W                  W;
  VPP9_HEADER           H;
  uint32_t              F;
  int                   Ok = 1;

  g_why[0] = '\0';
  for (F = 0u; F < 3u; F++) {
    Vp9wInit (&W, Buf, sizeof (Buf));
    Vp9wPutBits (&W, 2u, 2);
    Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 0u, 1);   /* show_existing_frame */
    Vp9wPutBits (&W, 1u, 1);   /* frame_type：帧间帧 */
    Vp9wPutBits (&W, 1u, 1);   /* show_frame，头里没有 intra_only 位 */
    Vp9wPutBits (&W, 0u, 1);   /* error_resilient_mode */
    Vp9wPutBits (&W, 0u, 2);   /* reset_frame_context */
    Vp9wPutBits (&W, 0x01u, 8);  /* refresh_frame_flags */
    Vp9wPutBits (&W, 0u, 3); Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 1u, 3); Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 2u, 3); Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 0u, 1);   /* 尺寸不取自参考 */
    Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 319u, 16);
    Vp9wPutBits (&W, 239u, 16);
    Vp9wPutBits (&W, 0u, 1);   /* 不带渲染尺寸 */
    Vp9wPutBits (&W, 0u, 1);   /* allow_high_precision_mv */
    Vp9wPutBits (&W, 0u, 1);   /* interp_filter：固定 */
    Vp9wPutBits (&W, k_filter[F], 2);
    Vp9wPutBits (&W, 1u, 1);   /* refresh_frame_context */
    Vp9wPutBits (&W, 1u, 1);   /* frame_parallel_decoding_mode */
    Vp9wPutBits (&W, 3u, 2);   /* frame_context_idx */
    Vp9wLfQuant (&W, 9u, 0u, 0, NULL, NULL, 64u, VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
    Vp9wPutBits (&W, 0u, 1);   /* segmentation_enabled：段关闭 */
    Vp9wTileSz (&W, 320u, 0u, 1, 0u, 16u);
    Vp9wByteAlign (&W);
    Vp9wPayload (&W, 16u);
    Ok = Ok && Vp9TParseOk (Buf, W.Len, NULL, &H);
    Ok = Ok && ExpectU32 ("interp fixed filter", H.InterpFilter, k_filter[F]);
    Ok = Ok && ExpectU32 ("interp fixed width", H.Width, 320u);
    Ok = Ok && ExpectU32 ("interp fixed loop filter level", H.LoopFilterLevel, 9u);
    Ok = Ok && ExpectU32 ("interp fixed base qindex", H.BaseQIndex, 64u);
    Ok = Ok && ExpectU32 ("interp fixed header bytes", H.HeaderBytes, 15u);
    Ok = Ok && ExpectU32 ("interp fixed first partition size", H.FirstPartitionSize, 16u);
    Ok = Ok && ExpectU32 ("interp fixed total", H.HeaderBytes + H.FirstPartitionSize, (uint32_t)W.Len);
  }
  Expect ("vp9-interp-fixed", Ok);
}

/* DXVA 的 interp_filter 填滤波器类型（规范 literal_to_type）：帧间帧的 2 位原值 0、1、2、3
   依次填 1、0、2、3，可切换填 4；关键帧与只帧内帧的头里没有这一项，填 0。原值直接照抄
   时原值 1（八抽头）会被当成平滑滤波，固定滤波的帧间帧在电脑显卡上解错。 */
static void
TestVp9InterpDxva (void)
{
  static const struct {
    const char *Name;
    uint32_t    FrameType;
    uint32_t    IntraOnly;
    uint32_t    Raw;
    uint32_t    Want;
  } k_cases[] = {
    { "inter raw 0 smooth",    VPP9_INTER_FRAME, 0u, 0u,                     1u },
    { "inter raw 1 regular",   VPP9_INTER_FRAME, 0u, 1u,                     0u },
    { "inter raw 2 sharp",     VPP9_INTER_FRAME, 0u, 2u,                     2u },
    { "inter raw 3 bilinear",  VPP9_INTER_FRAME, 0u, 3u,                     3u },
    { "inter switchable",      VPP9_INTER_FRAME, 0u, VPP9_INTERP_SWITCHABLE, 4u },
    { "key frame",             VPP9_KEY_FRAME,   0u, 0u,                     0u },
    { "intra-only frame",      VPP9_INTER_FRAME, 1u, 0u,                     0u },
  };
  VPP9_HEADER H;
  VPP9_STATE  State;
  VPP9_DXVA   Dx;
  uint32_t    C;
  int         Ok = 1;

  for (C = 0u; C < sizeof (k_cases) / sizeof (k_cases[0]); C++) {
    memset (&H, 0, sizeof (H));
    H.Profile      = 0u;
    H.FrameType    = k_cases[C].FrameType;
    H.IntraOnly    = k_cases[C].IntraOnly;
    H.ShowFrame    = 1u;
    H.Width        = 320u;
    H.Height       = 240u;
    H.SubsamplingX = 1u;
    H.SubsamplingY = 1u;
    H.InterpFilter = k_cases[C].Raw;
    Vpp9StateInit (&State);
    memset (&Dx, 0xFF, sizeof (Dx));
    Ok = Ok && ExpectU32 (k_cases[C].Name, (uint32_t)Vpp9FrameBuild (&H, 64u, &State, &Dx), (uint32_t)VPP9_OK);
    Ok = Ok && ExpectU32 (k_cases[C].Name, Dx.Pic.interp_filter, k_cases[C].Want);
  }
  Expect ("vp9-interp-dxva", Ok);
}

/* 容错帧（error_resilient 为 1）的 320x240 帧间帧：show_frame 为 1，码流里没有
   intra_only 位，容错又使 reset_frame_context 两位不写，头按位次手算是 14 字节；
   RefreshFrameContext 强制 0、FrameParallelDecoding 强制 1，frame_context_idx 照常
   写 2 且按 0 的复位值用；环路滤波到压缩头大小整条路径都解回。 */
static void
TestVp9ErrorResilient (void)
{
  static uint8_t Buf[512];
  VP9W           W;
  VPP9_HEADER    H;
  int            Ok;

  g_why[0] = '\0';
  Vp9wInit (&W, Buf, sizeof (Buf));
  Vp9wPutBits (&W, 2u, 2);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);   /* show_existing_frame */
  Vp9wPutBits (&W, 1u, 1);   /* frame_type：帧间帧 */
  Vp9wPutBits (&W, 1u, 1);   /* show_frame，头里没有 intra_only 位 */
  Vp9wPutBits (&W, 1u, 1);   /* error_resilient_mode */
  /* 容错帧码流里没有 reset_frame_context 两位 */
  Vp9wPutBits (&W, 0x81u, 8);  /* refresh_frame_flags */
  Vp9wPutBits (&W, 0u, 3); Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 3u, 3); Vp9wPutBits (&W, 1u, 1);
  Vp9wPutBits (&W, 4u, 3); Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);   /* 尺寸不取自参考 */
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 319u, 16);
  Vp9wPutBits (&W, 239u, 16);
  Vp9wPutBits (&W, 0u, 1);   /* 不带渲染尺寸 */
  Vp9wPutBits (&W, 1u, 1);   /* allow_high_precision_mv */
  Vp9wPutBits (&W, 0u, 1);   /* interp_filter：固定 */
  Vp9wPutBits (&W, 0u, 2);   /* 双线性 */
  /* 容错帧码流里没有 refresh_frame_context 与 frame_parallel 两位 */
  Vp9wPutBits (&W, 2u, 2);   /* frame_context_idx */
  Vp9wLfQuant (&W, 15u, 4u, 0, NULL, NULL, 100u, VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
  Vp9wPutBits (&W, 0u, 1);   /* segmentation_enabled：段关闭 */
  Vp9wTileSz (&W, 320u, 0u, 1, 0u, 16u);
  Vp9wByteAlign (&W);
  Vp9wPayload (&W, 16u);
  Ok = ExpectU32 ("er length", (uint32_t)W.Len, 30u);
  Ok = Ok && (W.Overflow == 0);
  Ok = Ok && Vp9TParseOk (Buf, W.Len, NULL, &H);
  Ok = Ok && ExpectU32 ("er frame type", H.FrameType, VPP9_INTER_FRAME);
  Ok = Ok && ExpectU32 ("er show frame", H.ShowFrame, 1u);
  Ok = Ok && ExpectU32 ("er error resilient", H.ErrorResilient, 1u);
  Ok = Ok && ExpectU32 ("er intra only", H.IntraOnly, 0u);
  Ok = Ok && ExpectU32 ("er reset ctx", H.ResetFrameContext, 0u);
  Ok = Ok && ExpectU32 ("er refresh flags", H.RefreshFrameFlags, 0x81u);
  Ok = Ok && ExpectU32 ("er ref idx 1", H.RefIdx[1], 3u);
  Ok = Ok && ExpectU32 ("er sign bias 1", H.RefSignBias[1], 1u);
  Ok = Ok && ExpectU32 ("er size from ref", H.SizeFromRef, VPP9_NO_REF);
  Ok = Ok && ExpectU32 ("er width", H.Width, 320u);
  Ok = Ok && ExpectU32 ("er height", H.Height, 240u);
  Ok = Ok && ExpectU32 ("er high precision mv", H.AllowHighPrecisionMv, 1u);
  Ok = Ok && ExpectU32 ("er interp filter", H.InterpFilter, 0u);
  Ok = Ok && ExpectU32 ("er refresh ctx", H.RefreshFrameContext, 0u);
  Ok = Ok && ExpectU32 ("er frame parallel", H.FrameParallelDecoding, 1u);
  Ok = Ok && ExpectU32 ("er context idx", H.FrameContextIdx, 2u);
  Ok = Ok && ExpectU32 ("er loop filter level", H.LoopFilterLevel, 15u);
  Ok = Ok && ExpectU32 ("er loop filter sharpness", H.LoopFilterSharpness, 4u);
  Ok = Ok && ExpectU32 ("er loop delta enabled", H.LoopDeltaEnabled, 0u);
  Ok = Ok && ExpectU32 ("er base qindex", H.BaseQIndex, 100u);
  Ok = Ok && ExpectU32 ("er lossless", H.Lossless, 0u);
  Ok = Ok && ExpectU32 ("er seg enabled", H.Seg.Enabled, 0u);
  Ok = Ok && ExpectU32 ("er log2 tile cols", H.Log2TileCols, 0u);
  Ok = Ok && ExpectU32 ("er log2 tile rows", H.Log2TileRows, 0u);
  Ok = Ok && ExpectU32 ("er header bytes", H.HeaderBytes, 14u);
  Ok = Ok && ExpectU32 ("er first partition size", H.FirstPartitionSize, 16u);
  Ok = Ok && ExpectU32 ("er total", H.HeaderBytes + H.FirstPartitionSize, (uint32_t)W.Len);
  Expect ("vp9-error-resilient", Ok);
}

/* show_existing_frame：一个字节就是整个头（重显参考槽 5），没有压缩头。 */
static void
TestVp9ShowExisting (void)
{
  static const uint8_t Buf[1] = { 0x8Du }; /* 10 00 1 101：标记、profile 0、重显槽 5 */
  VPP9_HEADER          H;
  int                  Ok;

  g_why[0] = '\0';
  Ok = Vp9TParseOk (Buf, sizeof (Buf), NULL, &H);
  Ok = Ok && ExpectU32 ("existing show", H.ShowExisting, 1u);
  Ok = Ok && ExpectU32 ("existing ref", H.ShowExistingRef, 5u);
  Ok = Ok && ExpectU32 ("existing profile", H.Profile, 0u);
  Ok = Ok && ExpectU32 ("existing header bytes", H.HeaderBytes, 1u);
  Ok = Ok && ExpectU32 ("existing first partition size", H.FirstPartitionSize, 0u);
  Expect ("vp9-show-existing", Ok);
}

/* 帧标记：两位必须是二进制 10，其余三个值都拒绝且字段名相同。 */
static void
TestVp9FrameMarker (void)
{
  static uint8_t Buf[1];
  VP9W           W;
  uint32_t       M;
  int            Ok = 1;

  g_why[0] = '\0';
  for (M = 0u; M < 4u; M++) {
    if (M == VPP9_FRAME_MARKER) {
      continue;
    }
    Vp9wInit (&W, Buf, sizeof (Buf));
    Vp9wPutBits (&W, M, 2);
    Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 0u, 2);
    Vp9wPutBits (&W, 0u, 3);
    Ok = Ok && ExpectU32 ("marker value", M & 3u, M);
    Ok = Ok && Vp9TParseFail (Buf, W.Len, VPP9_ERR_SYNTAX, "frame marker");
  }
  Expect ("vp9-frame-marker", Ok);
}

/* 帧同步码：关键帧头里三个字节不是 0x49 0x83 0x42 时拒绝。 */
static void
TestVp9SyncCode (void)
{
  static uint8_t Buf[8];
  VP9W           W;
  int            Ok;

  g_why[0] = '\0';
  Vp9wInit (&W, Buf, sizeof (Buf));
  Vp9wPutBits (&W, 2u, 2);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 1u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0x49u, 8);
  Vp9wPutBits (&W, 0x83u, 8);
  Vp9wPutBits (&W, 0x84u, 8);  /* 第三个字节写错 */
  Ok = Vp9TParseFail (Buf, W.Len, VPP9_ERR_SYNTAX, "frame sync code");
  Expect ("vp9-sync-code", Ok);
}

/* 两帧的超帧：帧长超过 255，长度字段两个字节；两帧各自解回核对。 */
static void
TestVp9Superframe2 (void)
{
  static uint8_t F0[512];
  static uint8_t F1[512];
  static uint8_t Buf[1024];
  size_t         Len0;
  size_t         Len1;
  size_t         Len;
  VPP9_SUPERFRAME Sf;
  VPP9_HEADER    H;
  int            Ok;

  g_why[0] = '\0';
  Len0 = Vp9TBuildKeyP0 (F0, sizeof (F0), 300u, 0u);
  Len1 = Vp9TBuildKeyP2 (F1, sizeof (F1), 21u, 0u);
  {
    const uint8_t *Frames[2];
    size_t         Sizes[2];

    Frames[0] = F0;
    Frames[1] = F1;
    Sizes[0]  = Len0;
    Sizes[1]  = Len1;
    Len = Vp9TBuildSuperframe (Buf, sizeof (Buf), Frames, Sizes, 2u);
  }
  Ok = ExpectU32 ("sf2 total", (uint32_t)Len, (uint32_t)(Len0 + Len1 + 6u));
  Ok = Ok && Vp9TSplitOk (Buf, Len, 2u, &Sf);
  Ok = Ok && ExpectU32 ("sf2 index bytes", Sf.IndexBytes, 6u);
  Ok = Ok && ExpectU32 ("sf2 offset 0", Sf.Offset[0], 0u);
  Ok = Ok && ExpectU32 ("sf2 bytes 0", Sf.Bytes[0], (uint32_t)Len0);
  Ok = Ok && ExpectU32 ("sf2 offset 1", Sf.Offset[1], (uint32_t)Len0);
  Ok = Ok && ExpectU32 ("sf2 bytes 1", Sf.Bytes[1], (uint32_t)Len1);
  Ok = Ok && Vp9TParseOk (Buf + Sf.Offset[0], Sf.Bytes[0], NULL, &H);
  Ok = Ok && ExpectU32 ("sf2 frame 0 profile", H.Profile, 0u);
  Ok = Ok && ExpectU32 ("sf2 frame 0 size", H.FirstPartitionSize, 300u);
  Ok = Ok && Vp9TParseOk (Buf + Sf.Offset[1], Sf.Bytes[1], NULL, &H);
  Ok = Ok && ExpectU32 ("sf2 frame 1 profile", H.Profile, 2u);
  Ok = Ok && ExpectU32 ("sf2 frame 1 bit depth", H.BitDepth, 10u);
  Expect ("vp9-superframe-2", Ok);
}

/* 八帧的超帧：同一帧拼八份，长度字段一个字节，逐帧的偏移按长度累加，首尾两帧都能解。 */
static void
TestVp9Superframe8 (void)
{
  static uint8_t  F[512];
  static uint8_t  Buf[1024];
  static uint8_t *Frames[8];
  static size_t   Sizes[8];
  size_t          LenF;
  size_t          Len;
  uint32_t        I;
  VPP9_SUPERFRAME Sf;
  VPP9_HEADER     H;
  int             Ok;

  g_why[0] = '\0';
  LenF = Vp9TBuildKeyP2 (F, sizeof (F), 21u, 0u);
  for (I = 0u; I < 8u; I++) {
    Frames[I] = F;
    Sizes[I]  = LenF;
  }
  Len = Vp9TBuildSuperframe (Buf, sizeof (Buf), (const uint8_t *const *)Frames, Sizes, 8u);
  Ok = ExpectU32 ("sf8 total", (uint32_t)Len, (uint32_t)(LenF * 8u + 10u));
  Ok = Ok && Vp9TSplitOk (Buf, Len, 8u, &Sf);
  Ok = Ok && ExpectU32 ("sf8 index bytes", Sf.IndexBytes, 10u);
  for (I = 0u; I < 8u; I++) {
    if ((Sf.Bytes[I] != (uint32_t)LenF) || (Sf.Offset[I] != I * (uint32_t)LenF)) {
      Why ("sf8 frame %u is %u bytes at %u, expected %u at %u", (unsigned)I,
           (unsigned)Sf.Bytes[I], (unsigned)Sf.Offset[I], (unsigned)LenF,
           (unsigned)(I * LenF));
      Ok = 0;
      break;
    }
  }
  Ok = Ok && Vp9TParseOk (Buf + Sf.Offset[0], Sf.Bytes[0], NULL, &H);
  Ok = Ok && ExpectU32 ("sf8 first profile", H.Profile, 2u);
  Ok = Ok && Vp9TParseOk (Buf + Sf.Offset[7], Sf.Bytes[7], NULL, &H);
  Ok = Ok && ExpectU32 ("sf8 last profile", H.Profile, 2u);
  Expect ("vp9-superframe-8", Ok);
}

/* 拆超帧并要求以 Code 失败，且字段名是 Field。 */
static int
Vp9TSplitFail (const uint8_t *Data, size_t Bytes, int Code, const char *Field)
{
  VPP9_SUPERFRAME Sf;
  int             Rc = Vpp9SplitSuperframe (Data, Bytes, &Sf);

  if (Rc != Code) {
    Why ("split returned %d (%s), expected %d at %s", Rc,
         (Sf.ErrField != NULL) ? Sf.ErrField : "?", Code, Field);
    return 0;
  }
  if ((Sf.ErrField == NULL) || (strcmp (Sf.ErrField, Field) != 0)) {
    Why ("error field is %s, expected %s", (Sf.ErrField != NULL) ? Sf.ErrField : "(null)", Field);
    return 0;
  }
  return 1;
}

/* 坏的超帧索引：缓冲比索引短、开头标记字节不同、各帧长度之和不等于缓冲、帧长为 0。 */
static void
TestVp9SuperframeBad (void)
{
  static const uint8_t TooShort[3]  = { 0x01u, 0x02u, 0xC1u };
  static const uint8_t BadMarker[5] = { 0xAAu, 0x0Fu, 0x00u, 0x1Eu, 0xC1u };
  static const uint8_t BadSum[10] = { 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
                                      0xC0u, 0x04u, 0xC0u };
  static const uint8_t ZeroSize[4] = { 0x55u, 0xC0u, 0x00u, 0xC0u };
  int                  Ok = 1;

  g_why[0] = '\0';
  /* 末字节 0xC1：两帧、每帧长度一个字节，索引要 4 字节，缓冲只有 3 字节 */
  Ok = Ok && Vp9TSplitFail (TooShort, sizeof (TooShort), VPP9_ERR_SYNTAX,
                            "superframe index size");
  /* 索引开头的字节 0xAA 与末字节 0xC1 不同 */
  Ok = Ok && Vp9TSplitFail (BadMarker, sizeof (BadMarker), VPP9_ERR_SYNTAX,
                            "superframe marker");
  /* 一帧、长度字段写 4，帧数据有 7 字节：长度之和加索引是 7，缓冲是 10 */
  Ok = Ok && Vp9TSplitFail (BadSum, sizeof (BadSum), VPP9_ERR_SYNTAX,
                            "superframe frame sizes");
  /* 一帧、长度字段写 0 */
  Ok = Ok && Vp9TSplitFail (ZeroSize, sizeof (ZeroSize), VPP9_ERR_SYNTAX,
                            "superframe frame size");
  Expect ("vp9-superframe-bad", Ok);
}

/* 压缩头大小的两个边界与三个不支持的取值：大小为 0、大小越过帧长、SRGB、profile 1。 */
static void
TestVp9HdrSize (void)
{
  static uint8_t Buf[512];
  VPP9_HEADER    H;
  size_t         Len;
  VP9W           W;
  int            Ok = 1;

  g_why[0] = '\0';
  Len = Vp9TBuildKeyP0 (Buf, sizeof (Buf), 37u, 0u);
  Ok = Ok && Vp9TParseOk (Buf, Len, NULL, &H);
  /* CompBytes 0：大小字段写 0 */
  Len = Vp9TBuildKeyP0 (Buf, sizeof (Buf), 0u, 0u);
  Ok = Ok && Vp9TParseFail (Buf, Len, VPP9_ERR_SYNTAX, "first partition size");
  Len = Vp9TBuildKeyP0 (Buf, sizeof (Buf), 37u, 0xFFFFu);
  Ok = Ok && Vp9TParseFail (Buf, Len, VPP9_ERR_RANGE, "first partition size");

  /* SRGB 的头没有范围位，写在颜色空间三位之后直接拒绝 */
  Vp9wInit (&W, Buf, sizeof (Buf));
  Vp9wPutBits (&W, 2u, 2);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 1u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0x49u, 8);
  Vp9wPutBits (&W, 0x83u, 8);
  Vp9wPutBits (&W, 0x42u, 8);
  Vp9wPutBits (&W, 7u, 3);
  Vp9wPutBits (&W, 0xFFFFu, 16);
  Vp9wByteAlign (&W);
  Ok = Ok && Vp9TParseFail (Buf, W.Len, VPP9_ERR_UNSUPPORTED, "color space");

  /* profile 1 在读出两位后就拒绝 */
  Vp9wInit (&W, Buf, sizeof (Buf));
  Vp9wPutBits (&W, 2u, 2);
  Vp9wPutBits (&W, 1u, 1);
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 6);
  Vp9wByteAlign (&W);
  Ok = Ok && Vp9TParseFail (Buf, W.Len, VPP9_ERR_UNSUPPORTED, "profile");

  Expect ("vp9-hdr-size", Ok);
}

/* profile 3 与 4 的头：profile 两位编出 11（大于 2）后再多读一位，第三位 0 是 3、1 是
   4。本探针只解 4:2:0 的 profile 0 与 2，两个取值都在 profile 字段拒绝；拒绝发生在位深
   与颜色采样之前，profile 1/3 同走 4:4:4 的子采样语法与 SRGB 只许 profile 1 的限制都轮
   不上。 */
static void
TestVp9Profile3 (void)
{
  static uint8_t Buf[1];
  VP9W           W;
  VPP9_HEADER    H;
  uint32_t       Extra;
  uint32_t       Profile;
  int            Ok = 1;

  g_why[0] = '\0';
  for (Extra = 0u; Extra < 2u; Extra++) {
    Profile = 3u + Extra;
    Vp9wInit (&W, Buf, sizeof (Buf));
    Vp9wPutBits (&W, 2u, 2);
    Vp9wPutBits (&W, 1u, 1);
    Vp9wPutBits (&W, 1u, 1);
    Vp9wPutBits (&W, Extra, 1);   /* profile 第三位：3 或 4 */
    Vp9wPutBits (&W, 0u, 3);   /* 拒绝发生在 profile 字段，余位是填充 */
    Vp9wByteAlign (&W);
    Ok = Ok && Vp9TParseFail (Buf, W.Len, VPP9_ERR_UNSUPPORTED, "profile");
    /* 单独再解一遍核对拒绝值就是编出的 profile（上一步已核对原因码） */
    Vpp9ParseHeader (Buf, W.Len, NULL, &H);
    Ok = Ok && ExpectU32 ("profile err value", H.ErrValue, Profile);
  }
  Expect ("vp9-profile-3", Ok);
}

/* ---- VP9：MF 向量 -------------------------------------------------------------------------------------------- */

/*
 * vdecvecgen -vp9 生成并提交的三段向量（vdecprobe_vp9_vectors.h，libvpx 一致性码流解出）
 * 是真实码流输入：每帧单独拆超帧（拆包出的每块按超帧切过，向量里存的是单个帧）并按
 * vdecprobe_vp9.h 解非压缩头，解出的 profile、帧类型、尺寸、show 标志与 tile 列数同生成
 * 器记下的一致；参考槽尺寸按刷新掩码跨帧维护，尺寸取自参考槽的帧间帧也要能解出。
 * 每段第一帧是关键帧（设备重建之后从这里重新同步）；帧数与 frames 数组的长度一致；显示
 * 帧数与参照 CRC 的条数一致，显示序号在解码顺序里从 0 起递增，隐藏帧没有序号、CRC 为 0。
 * 再按第二部分填 DXVA：首帧关键帧解进表面 0，其后 CurrPic 取没有被参考槽占用的最小表面。
 * 两组 delta 与段参数按真实码流走复位、沿用与只写一项的覆盖——期望值在测试里按同一规则
 * 组合：帧内帧（关键帧或只帧内帧）与容错帧复位为 1、0、−1、−1 与 0、0，带了更新位的项按
 * 码流覆盖，其余沿用上一帧的 DXVA 值。
 */
/* VP9 规范 literal_to_type：非压缩头的 2 位原值换成滤波器类型（0 八抽头、1 平滑、2 锐利、3 双线性）。 */
static const uint32_t k_vp9LiteralToType[4] = { 1u, 0u, 2u, 3u };

static void
TestVp9Vectors (void)
{
  static const struct {
    const char          *Name;
    const VDV_VP9_FRAME *Frames;
    uint32_t             ArrayLen;
    uint32_t             Width;
    uint32_t             Height;
    uint32_t             Profile;
  } k_want[3] = {
    { "vp9-conf-lf-deltas", k_vdv_vp9_vp9_conf_lf_deltas_frames,
      (uint32_t)(sizeof (k_vdv_vp9_vp9_conf_lf_deltas_frames) / sizeof (k_vdv_vp9_vp9_conf_lf_deltas_frames[0])),
      352u, 240u, 0u },
    { "vp9-conf-size-66x66", k_vdv_vp9_vp9_conf_size_66x66_frames,
      (uint32_t)(sizeof (k_vdv_vp9_vp9_conf_size_66x66_frames) / sizeof (k_vdv_vp9_vp9_conf_size_66x66_frames[0])),
      66u, 66u, 0u },
    { "vp9-conf-10bit-yuv420", k_vdv_vp9_vp9_conf_10bit_yuv420_frames,
      (uint32_t)(sizeof (k_vdv_vp9_vp9_conf_10bit_yuv420_frames) / sizeof (k_vdv_vp9_vp9_conf_10bit_yuv420_frames[0])),
      160u, 90u, 2u },
  };
  uint32_t I;
  int Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; (I < VDV_VP9_SEGMENT_COUNT) && (I < 3u); I++) {
    const VDV_VP9_SEGMENT *Seg = &k_vdv_vp9_segments[I];
    VPP9_STATE State;
    uint32_t   J;
    uint32_t   Display = 0u;   /* 解码顺序里已见到的显示帧数 */
    uint32_t   CrcCount = 0u; /* 参照 CRC 的条数（带 CRC 的显示帧数） */
    uint32_t   PrevShow = 0u; /* 上一帧的显示标志（首帧按 0） */
    int32_t    PrevRef[4] = { 1, 0, -1, -1 };  /* 上一帧 DXVA 的两组 delta（关键帧会先复位） */
    int32_t    PrevMode[2] = { 0, 0 };
    uint32_t   WantPred[3] = { 0u, 0u, 0u }; /* 段预测概率的跨帧值：初值 0，update_map 为 1 的帧换新 */
    int        SegOk = 1;
    int        PerFrameOk = 1;

    Vpp9StateInit (&State);
    if (strcmp (Seg->Name, k_want[I].Name) != 0) {
      Why ("segment %u is %s, expected %s", (unsigned)I, Seg->Name, k_want[I].Name);
      SegOk = 0;
    }
    SegOk = SegOk && ExpectU32 ("vp9-vec segment width", Seg->Width, k_want[I].Width);
    SegOk = SegOk && ExpectU32 ("vp9-vec segment height", Seg->Height, k_want[I].Height);
    SegOk = SegOk && ExpectU32 ("vp9-vec segment profile", Seg->Profile, k_want[I].Profile);
    SegOk = SegOk && ExpectU32 ("vp9-vec frames in array", Seg->FrameCount, k_want[I].ArrayLen);
    SegOk = SegOk && ExpectU32 ("vp9-vec first frame is key",
                                (Seg->FrameCount > 0u) ? Seg->Frames[0].FrameType : 1u, VPP9_KEY_FRAME);
    for (J = 0u; (J < Seg->FrameCount) && PerFrameOk; J++) {
      const VDV_VP9_FRAME *F = &Seg->Frames[J];
      VPP9_SUPERFRAME Sf;
      VPP9_HEADER     H;
      VPP9_DXVA       Dx;
      uint8_t         SlotsBefore[8];
      uint32_t        Slot;
      uint32_t        K;
      int             Rc;

      /* 每帧的字节单独是一个编码样本：不带索引时拆出 1 帧。 */
      PerFrameOk = PerFrameOk && Vp9TSplitOk (F->Data, F->Bytes, 1u, &Sf);
      PerFrameOk = PerFrameOk && Vp9TParseOk (F->Data, F->Bytes, &State.Slots, &H);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec bytes nonzero", (F->Bytes != 0u) ? 1u : 0u, 1u);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec profile", H.Profile, F->Profile);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec show frame", H.ShowFrame, F->ShowFrame);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec show existing", H.ShowExisting, F->ShowExisting);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec log2_tile_cols", H.Log2TileCols, F->Log2TileCols);
      if (H.ShowExisting == 0u) {
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec width", H.Width, F->Width);
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec height", H.Height, F->Height);
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec frame type", H.FrameType, F->FrameType);
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec recorded size", F->Width, k_want[I].Width);
      }

      /* DXVA 填写（第二部分）：真实码流逐帧过跨帧状态。 */
      memcpy (SlotsBefore, State.SlotSurface, sizeof (SlotsBefore));
      Rc = Vpp9FrameBuild (&H, F->Bytes, &State, &Dx);
      if (Rc != VPP9_OK) {
        /* 失败时结构未填，清 0 让后面的断言落在这个原因上，避免读未初始化的值。 */
        memset (&Dx, 0, sizeof (Dx));
      }
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva build", (uint32_t)Rc, (uint32_t)VPP9_OK);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva feedback number",
                                            Dx.Pic.StatusReportFeedbackNumber, J + 1u);
      /* 表面分配：首帧取 0；第二帧时八个槽都被关键帧占住，取 1；之后取没有槽占用的号。 */
      if (J == 0u) {
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva currpic first",
                                              Dx.Pic.CurrPic.Index7Bits, 0u);
      } else if (J == 1u) {
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva currpic second",
                                              Dx.Pic.CurrPic.Index7Bits, 1u);
      } else {
        uint32_t Used = 0u;

        for (Slot = 0u; Slot < 8u; Slot++) {
          if (SlotsBefore[Slot] != VPP9_NO_SURFACE) {
            Used |= 1u << SlotsBefore[Slot];
          }
        }
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva currpic free",
                                              ((Dx.Pic.CurrPic.Index7Bits < VPP9_MAX_SURFACES) &&
                                               ((Used & (1u << Dx.Pic.CurrPic.Index7Bits)) == 0u)) ? 1u : 0u,
                                              1u);
      }
      /* 轮换：刷新掩码里的槽换成当前表面，其余槽保持。 */
      for (Slot = 0u; Slot < 8u; Slot++) {
        if ((H.RefreshFrameFlags & (1u << Slot)) != 0u) {
          PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva slot refreshed",
                                                State.SlotSurface[Slot], Dx.Pic.CurrPic.Index7Bits);
        } else {
          PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva slot kept",
                                                State.SlotSurface[Slot], SlotsBefore[Slot]);
        }
      }
      /* 图像参数：尺寸、类型与刷新位按解析的值，4:2:0 的两个子采样位都为 1。 */
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva width", Dx.Pic.width, F->Width);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva height", Dx.Pic.height, F->Height);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva profile", Dx.Pic.profile, F->Profile);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva frame type",
                                            Dx.Pic.wFormatAndPictureInfoFlags & 1u, F->FrameType);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva show frame",
                                            (Dx.Pic.wFormatAndPictureInfoFlags >> 1) & 1u, F->ShowFrame);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva subsampling",
                                            (Dx.Pic.wFormatAndPictureInfoFlags >> 3) & 3u, 3u);
      /* DXVA 填滤波器类型：帧间帧的原值 0～3 按规范 literal_to_type 换成 1、0、2、3，可切换
         仍是 4；帧内帧的头里没有这一项，保持解析值。 */
      PerFrameOk = PerFrameOk &&
                   ExpectU32 ("vp9-vec dxva interp filter", Dx.Pic.interp_filter,
                              ((H.FrameType != VPP9_KEY_FRAME) && (H.IntraOnly == 0u) && (H.InterpFilter < 4u))
                                  ? k_vp9LiteralToType[H.InterpFilter]
                                  : H.InterpFilter);
      /* 两个头的大小与解析一致，且合计不越过这一帧的字节数。 */
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva header bytes",
                                            Dx.Pic.uncompressed_header_size_byte_aligned, H.HeaderBytes);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva first partition",
                                            Dx.Pic.first_partition_size, H.FirstPartitionSize);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva sizes nonzero",
                                            ((H.HeaderBytes != 0u) && (H.FirstPartitionSize != 0u)) ? 1u : 0u,
                                            1u);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva sizes within frame",
                                            (((uint32_t)H.HeaderBytes + (uint32_t)H.FirstPartitionSize) <=
                                             F->Bytes) ? 1u : 0u, 1u);
      /* ref_frame_map 与表面号一一对应，尺寸跟槽的解码尺寸。 */
      for (Slot = 0u; Slot < 8u; Slot++) {
        if (SlotsBefore[Slot] == VPP9_NO_SURFACE) {
          PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva map empty",
                                                Dx.Pic.ref_frame_map[Slot].Index7Bits, VPP9_INVALID_ENTRY);
          PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva map empty width",
                                                Dx.Pic.ref_frame_coded_width[Slot], 0u);
        } else {
          PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva map surface",
                                                Dx.Pic.ref_frame_map[Slot].Index7Bits, SlotsBefore[Slot]);
          PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva map width",
                                                Dx.Pic.ref_frame_coded_width[Slot], k_want[I].Width);
        }
      }
      /* frame_refs 给参考槽里的表面号；首帧的槽全空，三个项都是 127。 */
      for (K = 0u; K < 3u; K++) {
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva frame ref",
                                              Dx.Pic.frame_refs[K].Index7Bits,
                                              (SlotsBefore[H.RefIdx[K]] == VPP9_NO_SURFACE)
                                                  ? VPP9_INVALID_ENTRY : SlotsBefore[H.RefIdx[K]]);
      }
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva bias 0",
                                            (uint32_t)Dx.Pic.ref_frame_sign_bias[0], 0u);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva bias 1",
                                            (uint32_t)Dx.Pic.ref_frame_sign_bias[1], H.RefSignBias[0]);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva bias 2",
                                            (uint32_t)Dx.Pic.ref_frame_sign_bias[2], H.RefSignBias[1]);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva bias 3",
                                            (uint32_t)Dx.Pic.ref_frame_sign_bias[3], H.RefSignBias[2]);
      /*
       * 两组 delta 按同一规则组合期望值：帧内帧（关键帧或只帧内帧）与容错帧复位为
       * 1、0、−1、−1 与 0、0，其余帧沿用上一帧的 DXVA 值；带了更新位的项按码流覆盖
       * （lf_deltas 段的帧间帧真的会更新这两组）。帧号状态在循环外从复位值起。
       */
      {
        int32_t RefWant[4];
        int32_t ModeWant[2];
        uint32_t Dl;

        if ((H.FrameType == VPP9_KEY_FRAME) || (H.IntraOnly != 0u) || (H.ErrorResilient != 0u)) {
          RefWant[0] = 1;
          RefWant[1] = 0;
          RefWant[2] = -1;
          RefWant[3] = -1;
          ModeWant[0] = 0;
          ModeWant[1] = 0;
        } else {
          for (Dl = 0u; Dl < 4u; Dl++) {
            RefWant[Dl] = PrevRef[Dl];
          }
          for (Dl = 0u; Dl < 2u; Dl++) {
            ModeWant[Dl] = PrevMode[Dl];
          }
        }
        if (H.LoopDeltaUpdate != 0u) {
          for (Dl = 0u; Dl < 4u; Dl++) {
            if ((H.RefDeltaPresent & (1u << Dl)) != 0u) {
              RefWant[Dl] = H.RefDeltas[Dl];
            }
          }
          for (Dl = 0u; Dl < 2u; Dl++) {
            if ((H.ModeDeltaPresent & (1u << Dl)) != 0u) {
              ModeWant[Dl] = H.ModeDeltas[Dl];
            }
          }
        }
        for (Dl = 0u; Dl < 4u; Dl++) {
          PerFrameOk = PerFrameOk && ExpectI32 ("vp9-vec dxva ref delta",
                                                Dx.Pic.ref_deltas[Dl], RefWant[Dl]);
          PrevRef[Dl] = Dx.Pic.ref_deltas[Dl];
        }
        for (Dl = 0u; Dl < 2u; Dl++) {
          PerFrameOk = PerFrameOk && ExpectI32 ("vp9-vec dxva mode delta",
                                                Dx.Pic.mode_deltas[Dl], ModeWant[Dl]);
          PrevMode[Dl] = Dx.Pic.mode_deltas[Dl];
        }
      }
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva delta enabled",
                                            Dx.Pic.wControlInfoFlags & 1u, H.LoopDeltaEnabled);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva delta update",
                                            (Dx.Pic.wControlInfoFlags >> 1) & 1u, H.LoopDeltaUpdate);
      /* use_prev_in_find_mv_refs：上一帧显示且尺寸相同（三段每帧同尺寸）的非容错帧间帧为 1。 */
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva use prev",
                                            (Dx.Pic.wControlInfoFlags >> 2) & 1u,
                                            ((H.ErrorResilient == 0u) && (H.FrameType != VPP9_KEY_FRAME) &&
                                             (H.IntraOnly == 0u) && (PrevShow != 0u)) ? 1u : 0u);
      /* 段：预测概率在段功能打开且 update_map 为 1 的帧取本帧解析结果，其余帧沿用最近一次的值。 */
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva seg enabled",
                                            Dx.Pic.stVP9Segments.wSegmentInfoFlags & 1u, H.Seg.Enabled);
      if ((Rc == VPP9_OK) && (H.Seg.Enabled != 0u) && (H.Seg.UpdateMap != 0u)) {
        for (K = 0u; K < 3u; K++) {
          WantPred[K] = H.Seg.PredProbs[K];
        }
      }
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva pred probs",
                                            ((Dx.Pic.stVP9Segments.pred_probs[0] == WantPred[0]) &&
                                             (Dx.Pic.stVP9Segments.pred_probs[1] == WantPred[1]) &&
                                             (Dx.Pic.stVP9Segments.pred_probs[2] == WantPred[2])) ? 1u : 0u,
                                            1u);
      /* 片控制一项：码流缓冲放整帧。 */
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva slice location",
                                            Dx.Slice.BSNALunitDataLocation, 0u);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva slice bytes",
                                            Dx.Slice.SliceBytesInBuffer, F->Bytes);
      PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec dxva slice chopping",
                                            Dx.Slice.wBadSliceChopping, 0u);
      if ((F->ShowFrame != 0u) || (F->ShowExisting != 0u)) {
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec display index", F->DisplayIndex, Display);
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec crc present", (F->Crc32 != 0u) ? 1u : 0u, 1u);
        Display++;
        CrcCount++;
      } else {
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec hidden has no index",
                                              F->DisplayIndex, VDV_VP9_HIDDEN);
        PerFrameOk = PerFrameOk && ExpectU32 ("vp9-vec hidden has no crc", F->Crc32, 0u);
      }
      PrevShow = F->ShowFrame;
    }
    SegOk = SegOk && PerFrameOk;
    SegOk = SegOk && ExpectU32 ("vp9-vec display count", Seg->DisplayCount, Display);
    SegOk = SegOk && ExpectU32 ("vp9-vec crc entries", CrcCount, Seg->DisplayCount);
    Ok = Ok && SegOk;
  }
  Expect ("vp9-vectors", Ok);
}

/* 解析并填写一帧的 DXVA，要求两步都成功；失败时清 0 结构，让后面的断言落在这个原因上。 */
static int
Vp9TBuildOk (const uint8_t *Data, size_t Bytes, VPP9_STATE *State, VPP9_HEADER *H, VPP9_DXVA *Dx)
{
  int Rc;

  if (Vp9TParseOk (Data, Bytes, &State->Slots, H) == 0) {
    memset (Dx, 0, sizeof (*Dx));
    return 0;
  }
  Rc = Vpp9FrameBuild (H, Bytes, State, Dx);
  if (Rc != VPP9_OK) {
    Why ("build returned %d", Rc);
    memset (Dx, 0, sizeof (*Dx));
    return 0;
  }
  return 1;
}

/*
 * 复位用例的 320x240 帧间帧（IntraOnly 非 0 时是只帧内帧，Show 为 0）。显式尺寸、不带
 * 渲染尺寸、三个参考固定取槽 0、1、2 且偏置全 0、尺寸不取自参考、固定插值滤波 0、段
 * 关闭。容错帧按语法不写 reset_frame_context、refresh_frame_context 与
 * frame_parallel_decoding_mode；只帧内帧按语法在刷新掩码之前带帧同步码。
 */
static size_t
Vp9TBuildInter (uint8_t *Buf, size_t Cap, uint32_t Show, uint32_t ErrorRes, uint32_t IntraOnly,
                uint32_t Refresh, uint32_t CtxIdx, uint32_t HpMv, uint32_t Level, uint32_t QIndex,
                int DeltaMode, const int32_t *RefD, const int32_t *ModeD, uint32_t CompBytes)
{
  VP9W W;

  Vp9wInit (&W, Buf, Cap);
  Vp9wPutBits (&W, 2u, 2);
  Vp9wPutBits (&W, 0u, 1);   /* profile 0 */
  Vp9wPutBits (&W, 0u, 1);
  Vp9wPutBits (&W, 0u, 1);   /* show_existing_frame */
  Vp9wPutBits (&W, 1u, 1);   /* frame_type：帧间帧 */
  Vp9wPutBits (&W, (Show != 0u) ? 1u : 0u, 1);
  Vp9wPutBits (&W, (ErrorRes != 0u) ? 1u : 0u, 1);
  if (Show == 0u) {
    Vp9wPutBits (&W, (IntraOnly != 0u) ? 1u : 0u, 1);
  }
  if (ErrorRes == 0u) {
    Vp9wPutBits (&W, 0u, 2);   /* reset_frame_context */
  }
  if (IntraOnly != 0u) {
    Vp9wPutBits (&W, 0x49u, 8);   /* 帧同步码 */
    Vp9wPutBits (&W, 0x83u, 8);
    Vp9wPutBits (&W, 0x42u, 8);
    Vp9wPutBits (&W, Refresh, 8);
    Vp9wPutBits (&W, 319u, 16);
    Vp9wPutBits (&W, 239u, 16);
    Vp9wPutBits (&W, 0u, 1);   /* 不带渲染尺寸 */
  } else {
    Vp9wPutBits (&W, Refresh, 8);
    Vp9wPutBits (&W, 0u, 3); Vp9wPutBits (&W, 0u, 1);   /* LAST：槽 0，偏置 0 */
    Vp9wPutBits (&W, 1u, 3); Vp9wPutBits (&W, 0u, 1);   /* GOLDEN：槽 1 */
    Vp9wPutBits (&W, 2u, 3); Vp9wPutBits (&W, 0u, 1);   /* ALTREF：槽 2 */
    Vp9wPutBits (&W, 0u, 1);   /* 尺寸不取自参考 */
    Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 0u, 1);
    Vp9wPutBits (&W, 319u, 16);
    Vp9wPutBits (&W, 239u, 16);
    Vp9wPutBits (&W, 0u, 1);   /* 不带渲染尺寸 */
    Vp9wPutBits (&W, (HpMv != 0u) ? 1u : 0u, 1);
    Vp9wPutBits (&W, 0u, 1);   /* interp_filter：固定 */
    Vp9wPutBits (&W, 0u, 2);
  }
  if (ErrorRes == 0u) {
    Vp9wPutBits (&W, 0u, 1);   /* refresh_frame_context */
    Vp9wPutBits (&W, 1u, 1);   /* frame_parallel_decoding_mode */
  }
  Vp9wPutBits (&W, CtxIdx, 2);
  Vp9wLfQuant (&W, Level, 0u, DeltaMode, RefD, ModeD, QIndex,
               VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
  Vp9wPutBits (&W, 0u, 1);   /* segmentation_enabled：段关闭 */
  Vp9wTileSz (&W, 320u, 0u, 1, 0u, CompBytes);
  Vp9wByteAlign (&W);
  Vp9wPayload (&W, CompBytes);
  return W.Len;
}

/*
 * delta 与段参数的复位、携带与只写一项的覆盖，加上 use_prev_in_find_mv_refs、表面轮转
 * 与 show_existing 的拒绝：用拼出的头走一遍 关键帧（带段特性）→ 帧间帧（沿用）→ 帧间帧
 * （带更新位，只写一项）→ 只帧内帧（复位）→ 帧间帧（只写一项）→ 容错帧（复位）→ 帧间帧
 * （沿用复位值）。每帧的期望值写在断言旁边的注释里。
 */
static void
TestVp9DxvaReset (void)
{
  /* 更新位只写两项：ref[1] = 5、mode[1] = 3，其余项不带更新位（保留上一帧的值）。 */
  static const int32_t k_ref_upd[4]  = { VP9T_ABSENT, 5, VP9T_ABSENT, VP9T_ABSENT };
  static const int32_t k_mode_upd[2] = { VP9T_ABSENT, 3 };
  static uint8_t Buf[512];
  VPP9_STATE     State;
  VPP9_HEADER    H;
  VPP9_DXVA      Dx;
  size_t         Len;
  uint32_t       S;
  uint32_t       J;
  uint32_t       Slot;
  int            Ok = 1;

  g_why[0] = '\0';
  Vpp9StateInit (&State);

  /* 帧 1：关键帧，段开（update_map、时域更新、abs_delta、四个特性各占一段），delta
     开但不更新。复位给出 ref 1/0/−1/−1、mode 0/0；CurrPic 是表面 0，刷新掩码 0xFF
     把八个槽全换到它。 */
  {
    VP9W W;

    Vp9wInit (&W, Buf, sizeof (Buf));
    Vp9wKeyPrefix (&W, 0u, 0u, 2u, 0u, 320u, 240u, 0, 0u, 0u, 1u, 0u, 0u);
    Vp9wLfQuant (&W, 20u, 0u, 0, NULL, NULL, 100u, VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
    Vp9wPutBits (&W, 1u, 1);   /* segmentation_enabled */
    Vp9wPutBits (&W, 1u, 1);   /* update_map：七棵树概率全不写（按 255） */
    for (S = 0u; S < 7u; S++) {
      Vp9wPutBits (&W, 0u, 1);
    }
    Vp9wPutBits (&W, 1u, 1);   /* temporal_update：三个预测概率全不写（按 255） */
    for (S = 0u; S < 3u; S++) {
      Vp9wPutBits (&W, 0u, 1);
    }
    Vp9wPutBits (&W, 1u, 1);   /* update_data */
    Vp9wPutBits (&W, 1u, 1);   /* abs_delta：特性数据是绝对值 */
    for (S = 0u; S < 8u; S++) {
      for (J = 0u; J < 4u; J++) {
        int32_t Value = VP9T_ABSENT;

        if ((S == 0u) && (J == 0u)) {
          Value = 100;   /* 段 0 量化 100 */
        }
        if ((S == 2u) && (J == 1u)) {
          Value = -10;   /* 段 2 环路滤波 −10 */
        }
        if ((S == 5u) && (J == 2u)) {
          Value = 1;     /* 段 5 参考帧 1 */
        }
        if ((S == 7u) && (J == 3u)) {
          Value = 0;     /* 段 7 跳过（没有数据位） */
        }
        Vp9wSegFeature (&W, J, Value);
      }
    }
    Vp9wTileSz (&W, 320u, 0u, 1, 0u, 24u);
    Vp9wByteAlign (&W);
    Vp9wPayload (&W, 24u);
    Len = W.Len;
  }
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && ExpectU32 ("dxva-reset key currpic", Dx.Pic.CurrPic.Index7Bits, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset key feedback", Dx.Pic.StatusReportFeedbackNumber, 1u);
  Ok = Ok && ExpectI32 ("dxva-reset key ref delta 0", Dx.Pic.ref_deltas[0], 1);
  Ok = Ok && ExpectI32 ("dxva-reset key ref delta 1", Dx.Pic.ref_deltas[1], 0);
  Ok = Ok && ExpectI32 ("dxva-reset key ref delta 2", Dx.Pic.ref_deltas[2], -1);
  Ok = Ok && ExpectI32 ("dxva-reset key ref delta 3", Dx.Pic.ref_deltas[3], -1);
  Ok = Ok && ExpectI32 ("dxva-reset key mode delta 0", Dx.Pic.mode_deltas[0], 0);
  Ok = Ok && ExpectI32 ("dxva-reset key mode delta 1", Dx.Pic.mode_deltas[1], 0);
  /* 段：四个标志位全 1，四个段带特性，其余段的掩码为 0。 */
  Ok = Ok && ExpectU32 ("dxva-reset key seg flags", Dx.Pic.stVP9Segments.wSegmentInfoFlags, 0x0Fu);
  Ok = Ok && ExpectU32 ("dxva-reset key seg mask 0", Dx.Pic.stVP9Segments.feature_mask[0], 1u);
  Ok = Ok && ExpectI32 ("dxva-reset key seg q 0", Dx.Pic.stVP9Segments.feature_data[0][0], 100);
  Ok = Ok && ExpectU32 ("dxva-reset key seg mask 2", Dx.Pic.stVP9Segments.feature_mask[2], 2u);
  Ok = Ok && ExpectI32 ("dxva-reset key seg lf 2", Dx.Pic.stVP9Segments.feature_data[2][1], -10);
  Ok = Ok && ExpectU32 ("dxva-reset key seg mask 5", Dx.Pic.stVP9Segments.feature_mask[5], 4u);
  Ok = Ok && ExpectI32 ("dxva-reset key seg ref 5", Dx.Pic.stVP9Segments.feature_data[5][2], 1);
  Ok = Ok && ExpectU32 ("dxva-reset key seg mask 7", Dx.Pic.stVP9Segments.feature_mask[7], 8u);
  Ok = Ok && ExpectI32 ("dxva-reset key seg skip 7", Dx.Pic.stVP9Segments.feature_data[7][3], 0);
  Ok = Ok && ExpectU32 ("dxva-reset key seg mask 1", Dx.Pic.stVP9Segments.feature_mask[1], 0u);
  Ok = Ok && ExpectU32 ("dxva-reset key seg mask 6", Dx.Pic.stVP9Segments.feature_mask[6], 0u);
  Ok = Ok && ExpectU32 ("dxva-reset key tree probs",
                        ((Dx.Pic.stVP9Segments.tree_probs[0] == 255u) &&
                         (Dx.Pic.stVP9Segments.tree_probs[6] == 255u)) ? 1u : 0u, 1u);
  for (Slot = 0u; Slot < 8u; Slot++) {
    Ok = Ok && ExpectU32 ("dxva-reset key slots", State.SlotSurface[Slot], 0u);
    Ok = Ok && ExpectU32 ("dxva-reset key slot width", State.Slots.Width[Slot], 320u);
  }

  /* 帧 2：帧间帧（显示、刷新槽 1），delta 开但不更新，段关。两组 delta 沿用关键帧的；
     段特性沿用（更新位没写），abs_delta 位保持 1；上一帧显示、尺寸相同，use_prev 为 1。 */
  Len = Vp9TBuildInter (Buf, sizeof (Buf), 1u, 0u, 0u, 0x02u, 0u, 0u, 10u, 64u, 1, NULL, NULL, 20u);
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && ExpectU32 ("dxva-reset i1 currpic", Dx.Pic.CurrPic.Index7Bits, 1u);
  Ok = Ok && ExpectU32 ("dxva-reset i1 feedback", Dx.Pic.StatusReportFeedbackNumber, 2u);
  Ok = Ok && ExpectI32 ("dxva-reset i1 ref delta 0", Dx.Pic.ref_deltas[0], 1);
  Ok = Ok && ExpectI32 ("dxva-reset i1 ref delta 1", Dx.Pic.ref_deltas[1], 0);
  Ok = Ok && ExpectI32 ("dxva-reset i1 mode delta 1", Dx.Pic.mode_deltas[1], 0);
  Ok = Ok && ExpectU32 ("dxva-reset i1 control flags", Dx.Pic.wControlInfoFlags, 0x05u);
  Ok = Ok && ExpectU32 ("dxva-reset i1 seg flags", Dx.Pic.stVP9Segments.wSegmentInfoFlags, 0x08u);
  Ok = Ok && ExpectU32 ("dxva-reset i1 seg mask 0", Dx.Pic.stVP9Segments.feature_mask[0], 1u);
  Ok = Ok && ExpectI32 ("dxva-reset i1 seg q 0", Dx.Pic.stVP9Segments.feature_data[0][0], 100);
  Ok = Ok && ExpectU32 ("dxva-reset i1 frame ref 0", Dx.Pic.frame_refs[0].Index7Bits, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset i1 frame ref 1", Dx.Pic.frame_refs[1].Index7Bits, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset i1 frame ref 2", Dx.Pic.frame_refs[2].Index7Bits, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset i1 slot 1", State.SlotSurface[1], 1u);
  Ok = Ok && ExpectU32 ("dxva-reset i1 slot 0", State.SlotSurface[0], 0u);

  /* 帧 3：帧间帧带更新位（只写 ref[1] = 5 与 mode[1] = 3），刷新槽 2。没写的项保留
     上一帧的值，不是归 0。 */
  Len = Vp9TBuildInter (Buf, sizeof (Buf), 1u, 0u, 0u, 0x04u, 1u, 0u, 12u, 70u, 2,
                        k_ref_upd, k_mode_upd, 20u);
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && ExpectU32 ("dxva-reset i2 currpic", Dx.Pic.CurrPic.Index7Bits, 2u);
  Ok = Ok && ExpectI32 ("dxva-reset i2 ref delta 0", Dx.Pic.ref_deltas[0], 1);
  Ok = Ok && ExpectI32 ("dxva-reset i2 ref delta 1", Dx.Pic.ref_deltas[1], 5);
  Ok = Ok && ExpectI32 ("dxva-reset i2 ref delta 2", Dx.Pic.ref_deltas[2], -1);
  Ok = Ok && ExpectI32 ("dxva-reset i2 ref delta 3", Dx.Pic.ref_deltas[3], -1);
  Ok = Ok && ExpectI32 ("dxva-reset i2 mode delta 0", Dx.Pic.mode_deltas[0], 0);
  Ok = Ok && ExpectI32 ("dxva-reset i2 mode delta 1", Dx.Pic.mode_deltas[1], 3);
  Ok = Ok && ExpectU32 ("dxva-reset i2 control flags", Dx.Pic.wControlInfoFlags, 0x07u);
  Ok = Ok && ExpectU32 ("dxva-reset i2 frame ref 0", Dx.Pic.frame_refs[0].Index7Bits, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset i2 frame ref 1", Dx.Pic.frame_refs[1].Index7Bits, 1u);
  Ok = Ok && ExpectU32 ("dxva-reset i2 frame ref 2", Dx.Pic.frame_refs[2].Index7Bits, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset i2 slot 2", State.SlotSurface[2], 2u);

  /* 帧 4：只帧内帧（不显示、刷新槽 2～5）。帧内帧复位：ref[1] 回 0、mode[1] 回 0、
     段特性全关、abs_delta 位回 0；use_prev 为 0。三个槽被占住之后 CurrPic 是表面 3。 */
  Len = Vp9TBuildInter (Buf, sizeof (Buf), 0u, 0u, 1u, 0x3Cu, 2u, 0u, 8u, 60u, 0, NULL, NULL, 20u);
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && ExpectU32 ("dxva-reset intra parse", H.IntraOnly, 1u);
  Ok = Ok && ExpectU32 ("dxva-reset intra currpic", Dx.Pic.CurrPic.Index7Bits, 3u);
  Ok = Ok && ExpectI32 ("dxva-reset intra ref delta 1", Dx.Pic.ref_deltas[1], 0);
  Ok = Ok && ExpectI32 ("dxva-reset intra ref delta 0", Dx.Pic.ref_deltas[0], 1);
  Ok = Ok && ExpectI32 ("dxva-reset intra mode delta 1", Dx.Pic.mode_deltas[1], 0);
  Ok = Ok && ExpectU32 ("dxva-reset intra control flags", Dx.Pic.wControlInfoFlags, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset intra seg flags", Dx.Pic.stVP9Segments.wSegmentInfoFlags, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset intra seg mask 0", Dx.Pic.stVP9Segments.feature_mask[0], 0u);
  Ok = Ok && ExpectU32 ("dxva-reset intra seg mask 7", Dx.Pic.stVP9Segments.feature_mask[7], 0u);
  Ok = Ok && ExpectU32 ("dxva-reset intra intra only bit",
                        (Dx.Pic.wFormatAndPictureInfoFlags >> 8) & 1u, 1u);
  Ok = Ok && ExpectU32 ("dxva-reset intra show bit",
                        (Dx.Pic.wFormatAndPictureInfoFlags >> 1) & 1u, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset intra slot 2", State.SlotSurface[2], 3u);
  Ok = Ok && ExpectU32 ("dxva-reset intra slot 5", State.SlotSurface[5], 3u);
  Ok = Ok && ExpectU32 ("dxva-reset intra slot 0", State.SlotSurface[0], 0u);

  /* 帧 5：帧间帧再带更新位（ref[1] = 5、mode[1] = 3），刷新槽 1。上一帧不显示，use_prev
     为 0；尺寸取自状态里槽 2 的新尺寸也成立（帧 4 换过）。 */
  Len = Vp9TBuildInter (Buf, sizeof (Buf), 1u, 0u, 0u, 0x02u, 3u, 0u, 14u, 80u, 2,
                        k_ref_upd, k_mode_upd, 20u);
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && ExpectU32 ("dxva-reset i3 currpic", Dx.Pic.CurrPic.Index7Bits, 2u);
  Ok = Ok && ExpectI32 ("dxva-reset i3 ref delta 1", Dx.Pic.ref_deltas[1], 5);
  Ok = Ok && ExpectI32 ("dxva-reset i3 mode delta 1", Dx.Pic.mode_deltas[1], 3);
  Ok = Ok && ExpectU32 ("dxva-reset i3 control flags", Dx.Pic.wControlInfoFlags, 0x03u);
  Ok = Ok && ExpectU32 ("dxva-reset i3 frame ref 2", Dx.Pic.frame_refs[2].Index7Bits, 3u);
  Ok = Ok && ExpectU32 ("dxva-reset i3 slot 1", State.SlotSurface[1], 2u);

  /* 帧 6：容错帧（显示、刷新槽 6）。容错帧复位：ref[1] 回 0、mode[1] 回 0；刷新与并行
     两位按强制值进 DXVA（refresh 0、parallel 1），use_prev 为 0。 */
  Len = Vp9TBuildInter (Buf, sizeof (Buf), 1u, 1u, 0u, 0x40u, 1u, 0u, 16u, 90u, 0, NULL, NULL, 20u);
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && ExpectU32 ("dxva-reset er parse parallel", H.FrameParallelDecoding, 1u);
  Ok = Ok && ExpectU32 ("dxva-reset er currpic", Dx.Pic.CurrPic.Index7Bits, 1u);
  Ok = Ok && ExpectI32 ("dxva-reset er ref delta 1", Dx.Pic.ref_deltas[1], 0);
  Ok = Ok && ExpectI32 ("dxva-reset er ref delta 2", Dx.Pic.ref_deltas[2], -1);
  Ok = Ok && ExpectI32 ("dxva-reset er mode delta 1", Dx.Pic.mode_deltas[1], 0);
  Ok = Ok && ExpectU32 ("dxva-reset er control flags", Dx.Pic.wControlInfoFlags, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset er seg flags", Dx.Pic.stVP9Segments.wSegmentInfoFlags, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset er refresh ctx bit",
                        (Dx.Pic.wFormatAndPictureInfoFlags >> 6) & 1u, 0u);
  Ok = Ok && ExpectU32 ("dxva-reset er parallel bit",
                        (Dx.Pic.wFormatAndPictureInfoFlags >> 7) & 1u, 1u);
  Ok = Ok && ExpectU32 ("dxva-reset er error resilient bit",
                        (Dx.Pic.wFormatAndPictureInfoFlags >> 2) & 1u, 1u);
  Ok = Ok && ExpectU32 ("dxva-reset er slot 6", State.SlotSurface[6], 1u);

  /* 帧 7：普通帧间帧（刷新槽 7）。沿用容错帧复位后的值；上一帧显示且尺寸相同，use_prev
     为 1。四个表面被占住之后 CurrPic 是表面 4。 */
  Len = Vp9TBuildInter (Buf, sizeof (Buf), 1u, 0u, 0u, 0x80u, 0u, 0u, 18u, 96u, 1, NULL, NULL, 20u);
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && ExpectU32 ("dxva-reset i4 currpic", Dx.Pic.CurrPic.Index7Bits, 4u);
  Ok = Ok && ExpectI32 ("dxva-reset i4 ref delta 1", Dx.Pic.ref_deltas[1], 0);
  Ok = Ok && ExpectI32 ("dxva-reset i4 ref delta 3", Dx.Pic.ref_deltas[3], -1);
  Ok = Ok && ExpectU32 ("dxva-reset i4 control flags", Dx.Pic.wControlInfoFlags, 0x05u);
  Ok = Ok && ExpectU32 ("dxva-reset i4 slot 7", State.SlotSurface[7], 4u);

  /* show_existing 的帧不提交：传进 Vpp9FrameBuild 按不支持拒绝，状态（含反馈号）不变。 */
  {
    VP9W W2;

    Vp9wInit (&W2, Buf, sizeof (Buf));
    Vp9wPutBits (&W2, 2u, 2);
    Vp9wPutBits (&W2, 0u, 1);
    Vp9wPutBits (&W2, 0u, 1);
    Vp9wPutBits (&W2, 1u, 1);   /* show_existing_frame */
    Vp9wPutBits (&W2, 3u, 3);   /* 重显槽 3 */
    Vp9wByteAlign (&W2);
    Ok = Ok && Vp9TParseOk (Buf, W2.Len, &State.Slots, &H);
    Ok = Ok && ExpectU32 ("dxva-reset show existing parse", H.ShowExisting, 1u);
    Ok = Ok && ExpectU32 ("dxva-reset show existing reject",
                          (uint32_t)Vpp9FrameBuild (&H, W2.Len, &State, &Dx),
                          (uint32_t)VPP9_ERR_UNSUPPORTED);
    Ok = Ok && ExpectU32 ("dxva-reset show existing feedback unchanged",
                          State.FrameNumber, 7u);
    Ok = Ok && ExpectU32 ("dxva-reset show existing slots unchanged",
                          State.SlotSurface[3], 3u);
  }
  Expect ("vp9-dxva-reset", Ok);
}

/* 外部关键帧写表：用真实板址做 164 条往返，并逐项拒绝坏输入。 */
static void
Vp9TRegTextLine (char *Text, size_t Cap, size_t *Used, uint32_t Reg, uint32_t Flags,
                 uint32_t Value, const char *Tag, uint32_t Offset)
{
  int N = snprintf (Text + *Used, Cap - *Used, "REG %u %u 0x%08X %s 0x%X\n",
                    Reg, Flags, Value, Tag, Offset);
  if (N < 0 || (size_t)N >= Cap - *Used) {
    *Used = Cap - 1u;
  } else {
    *Used += (size_t)N;
  }
}

static uint64_t
Vp9TRegBase (const char *Tag, const VPP9_REG_ADDRS *A)
{
  if (strcmp (Tag, "stream") == 0) return A->StreamGpu;
  if (strcmp (Tag, "surface") == 0) return A->LumaGpu;
  if (strcmp (Tag, "colmv") == 0) return A->ColmvGpu;
  if (strcmp (Tag, "ctx") == 0) return A->CtxGpu;
  if (strcmp (Tag, "perframe") == 0) return A->PerFrameGpu;
  if (strcmp (Tag, "rcb") == 0) return A->RcbGpu;
  if (strcmp (Tag, "seg0") == 0) return A->SegMapGpu;
  if (strcmp (Tag, "seg1") == 0) return (uint64_t)A->SegMapGpu + A->SegBlockBytes;
  return 0u;
}

static void
Vp9TMakeRegsText (const VPP9_REG_ADDRS *A, char *Text, size_t Cap, RKG_VID_SUB_PRIV *Expected)
{
  static const struct { uint32_t First, Last; } k_ranges[] = {
    { 8u, 32u }, { 64u, 112u }, { 128u, 197u }, { 200u, 204u }, { 256u, 277u }
  };
  size_t Used = 0u;
  uint32_t Count = 0u;
  uint32_t Range;

  snprintf (Text, Cap, "SECTION 0\n");
  Used = strlen (Text);
  memset (Expected, 0, sizeof (*Expected));
  for (Range = 0u; Range < sizeof (k_ranges) / sizeof (k_ranges[0]); Range++) {
    uint32_t Reg;
    for (Reg = k_ranges[Range].First; Reg <= k_ranges[Range].Last; Reg++) {
      uint32_t Byte = Reg * 4u;
      uint32_t Flags;
      uint32_t Value;
      uint32_t Offset = 0u;
      const char *Tag = "value";

      if (Vpp9RegsKernelOwned (Byte)) {
        continue;
      }
      Flags = Vpp9RegsAddressAllowed (Byte) ? RKG_VID_REG_F_IOVA : 0u;
      Value = (Reg == 32u) ? 0x0003FFFFu : (Reg == 270u ? 0x311300FFu : Reg * 0x101u);
      if (Flags != 0u) {
        Tag = "zero";
        if (Reg == 128u || Reg == 129u) Tag = "stream";
        else if (Reg == 130u) Tag = "surface";
        else if (Reg == 131u) Tag = "colmv";
        else if (Reg >= 133u && Reg <= 142u) { Tag = "rcb"; Offset = (Reg - 133u) * 0x100u; }
        else if (Reg == 160u) Tag = "perframe";
        else if (Reg == 162u) Tag = "ctx";
        else if (Reg >= 164u && Reg <= 166u) Tag = "surface";
        else if (Reg == 167u) { Tag = "perframe"; Offset = 0x2000u; }
        else if (Reg == 168u) Tag = "seg0";
        else if (Reg == 169u) Tag = "seg1";
        else if (Reg == 170u) Tag = "colmv";
        else if (Reg == 172u) { Tag = "ctx"; Offset = 0x2000u; }
        else if (Reg >= 181u && Reg <= 183u) Tag = "colmv";
        Value = 0x20000000u + Byte;
      }
      Vp9TRegTextLine (Text, Cap, &Used, Reg, Flags, Value, Tag, Offset);
      Expected->Entry[Count].Reg = (uint16_t)Byte;
      Expected->Entry[Count].Flags = (uint16_t)Flags;
      Expected->Entry[Count].Value = (Flags == 0u) ? Value : (uint32_t)(Vp9TRegBase (Tag, A) + Offset);
      Count++;
    }
  }
  Expected->Count = Count;
}

/* 一帧 DXVA 的两组段概率与期望逐项比较；不同时写帧号、字段、下标与两边取值。 */
static int
Vp9TSegProbsOk (uint32_t Frame, const VPP9_DXVA *Dx, const uint8_t WantTree[7], const uint8_t WantPred[3])
{
  uint32_t I;

  for (I = 0u; I < 7u; I++) {
    if (Dx->Pic.stVP9Segments.tree_probs[I] != WantTree[I]) {
      Why ("frame %u: tree_probs[%u] = %u, expected %u", (unsigned)Frame, (unsigned)I,
           (unsigned)Dx->Pic.stVP9Segments.tree_probs[I], (unsigned)WantTree[I]);
      return 0;
    }
  }
  for (I = 0u; I < 3u; I++) {
    if (Dx->Pic.stVP9Segments.pred_probs[I] != WantPred[I]) {
      Why ("frame %u: pred_probs[%u] = %u, expected %u", (unsigned)Frame, (unsigned)I,
           (unsigned)Dx->Pic.stVP9Segments.pred_probs[I], (unsigned)WantPred[I]);
      return 0;
    }
  }
  return 1;
}

/*
 * vp90-2-09-aq2 前三帧的段树与段预测概率（真实输入：libvpx 一致性码流）。期望取自对这份码流的
 * 逐帧头解析与 MPP 的实测：第 0 帧关键帧 update_map 1、temporal_update 0，tree 取本帧值、pred
 * 取 255；第 1 帧 update_map 1、temporal_update 1，两组取本帧值；第 2 帧 update_map 0，两组沿用
 * 第 1 帧的值。第 2 帧两组按 pred、tree 的次序排开就是 MPP 在这一帧差分表第 368～377 字节写的
 * FD 51 01 | FF D9 80 47 FF 80 80（库把两组原样直写进这 10 字节，测试程序不链寄存器库，按 DXVA 比）。
 */
static void
TestVp9SegProbsAq2 (void)
{
  static const uint8_t k_tree[3][7] = {
    { 255u, 255u, 128u, 234u, 128u, 128u, 128u },
    { 255u, 217u, 128u,  71u, 255u, 128u, 128u },
    { 255u, 217u, 128u,  71u, 255u, 128u, 128u },
  };
  static const uint8_t k_pred[3][3] = {
    { 255u, 255u, 255u },
    { 253u,  81u,   1u },
    { 253u,  81u,   1u },
  };
  static const uint32_t k_update_map[3] = { 1u, 1u, 0u };
  static const uint8_t  k_delta[10] = { 0xFDu, 0x51u, 0x01u, 0xFFu, 0xD9u, 0x80u, 0x47u, 0xFFu, 0x80u, 0x80u };
  uint8_t               Delta[10];
  VCF_VP9_SEG           Seg;
  VPP9_STATE            State;
  VPP9_HEADER           H;
  VPP9_DXVA             Dx;
  char                  Path[512];
  char                  BuildWhy[512];
  struct _stat          St;
  uint32_t              I;
  uint32_t              Rc;
  int                   Ok = 1;

  g_why[0] = '\0';
  snprintf (Path, sizeof (Path), "%s/vp90-2-09-aq2.webm", Vp9StreamDir ());
  if (_stat (Path, &St) != 0) {
    printf ("TEST vp9-seg-probs-aq2 SKIP  stream not found: %s (set VDECPROBE_VP9_STREAMS to the libvpx "
            "conformance directory)\n", Path);
    return;
  }
  memset (&Seg, 0, sizeof (Seg));
  BuildWhy[0] = '\0';
  Rc = VcfBuildVp9 (Path, &Seg, BuildWhy, sizeof (BuildWhy));
  if (Rc != VCF_PASS) {
    Why ("%s: build returned %u (%s)", Path, (unsigned)Rc, BuildWhy);
    VcfVp9Free (&Seg);
    Expect ("vp9-seg-probs-aq2", 0);
    return;
  }
  Ok = Ok && ExpectU32 ("aq2 frames", (Seg.C.FrameCount >= 3u) ? 1u : 0u, 1u);
  Vpp9StateInit (&State);
  for (I = 0u; Ok && (I < 3u); I++) {
    Ok = Ok && Vp9TParseOk (Seg.Frames[I].Data, Seg.Frames[I].Bytes, &State.Slots, &H);
    Ok = Ok && ExpectU32 ("aq2 frame type", H.FrameType, (I == 0u) ? VPP9_KEY_FRAME : 1u);
    Ok = Ok && ExpectU32 ("aq2 seg enabled", H.Seg.Enabled, 1u);
    Ok = Ok && ExpectU32 ("aq2 update_map", H.Seg.UpdateMap, k_update_map[I]);
    Ok = Ok && ExpectU32 ("aq2 dxva build", (uint32_t)Vpp9FrameBuild (&H, Seg.Frames[I].Bytes, &State, &Dx),
                          (uint32_t)VPP9_OK);
    Ok = Ok && Vp9TSegProbsOk (I, &Dx, k_tree[I], k_pred[I]);
  }
  /* 第 2 帧（帧间帧）：DXVA 的两组按差分表的次序（预测 3 字节、树 7 字节）与 MPP 的 10 字节比。 */
  if (Ok) {
    for (I = 0u; I < 3u; I++) {
      Delta[I] = Dx.Pic.stVP9Segments.pred_probs[I];
    }
    for (I = 0u; I < 7u; I++) {
      Delta[3u + I] = Dx.Pic.stVP9Segments.tree_probs[I];
    }
    for (I = 0u; Ok && (I < 10u); I++) {
      if (Delta[I] != k_delta[I]) {
        Why ("frame 2: delta byte %u = 0x%02X, expected 0x%02X", (unsigned)(368u + I), (unsigned)Delta[I],
             (unsigned)k_delta[I]);
        Ok = 0;
      }
    }
  }
  VcfVp9Free (&Seg);
  Expect ("vp9-seg-probs-aq2", Ok);
}

/*
 * 段概率的跨帧规则（设想值，手拼码流）：初值 0；update_map 为 1 的关键帧带值后，段关闭的帧
 * 与容错帧沿用这一组，不复位。
 */
static void
TestVp9SegProbsKeep (void)
{
  static uint8_t Buf[512];
  static const uint8_t k_zero7[7] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u };
  static const uint8_t k_zero3[3] = { 0u, 0u, 0u };
  static const uint8_t k_tree[7]  = { 10u, 20u, 30u, 255u, 50u, 60u, 70u };
  static const uint8_t k_pred[3]  = { 255u, 255u, 255u };
  VPP9_STATE  State;
  VPP9_HEADER H;
  VPP9_DXVA   Dx;
  size_t      Len;
  uint32_t    S;
  int         Ok = 1;

  g_why[0] = '\0';
  Vpp9StateInit (&State);

  /* 帧 1：关键帧，段关。两组取初值 0。 */
  {
    VP9W W;

    Vp9wInit (&W, Buf, sizeof (Buf));
    Vp9wKeyPrefix (&W, 0u, 0u, 2u, 0u, 320u, 240u, 0, 0u, 0u, 1u, 0u, 0u);
    Vp9wLfQuant (&W, 20u, 0u, 0, NULL, NULL, 100u, VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
    Vp9wPutBits (&W, 0u, 1);   /* segmentation_enabled */
    Vp9wTileSz (&W, 320u, 0u, 1, 0u, 24u);
    Vp9wByteAlign (&W);
    Vp9wPayload (&W, 24u);
    Len = W.Len;
  }
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && Vp9TSegProbsOk (1u, &Dx, k_zero7, k_zero3);

  /* 帧 2：关键帧，段开、update_map 1：树概率第 3 项不写（255），其余写值；temporal_update 0，
     预测概率取 255。 */
  {
    VP9W W;

    Vp9wInit (&W, Buf, sizeof (Buf));
    Vp9wKeyPrefix (&W, 0u, 0u, 2u, 0u, 320u, 240u, 0, 0u, 0u, 1u, 0u, 0u);
    Vp9wLfQuant (&W, 20u, 0u, 0, NULL, NULL, 100u, VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
    Vp9wPutBits (&W, 1u, 1);   /* segmentation_enabled */
    Vp9wPutBits (&W, 1u, 1);   /* update_map */
    for (S = 0u; S < 7u; S++) {
      if (k_tree[S] == 255u) {
        Vp9wPutBits (&W, 0u, 1);
      } else {
        Vp9wPutBits (&W, 1u, 1);
        Vp9wPutBits (&W, k_tree[S], 8);
      }
    }
    Vp9wPutBits (&W, 0u, 1);   /* temporal_update */
    Vp9wPutBits (&W, 0u, 1);   /* update_data */
    Vp9wTileSz (&W, 320u, 0u, 1, 0u, 24u);
    Vp9wByteAlign (&W);
    Vp9wPayload (&W, 24u);
    Len = W.Len;
  }
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && Vp9TSegProbsOk (2u, &Dx, k_tree, k_pred);

  /* 帧 3：容错的帧间帧，段关：容错帧复位段特性，不复位两组概率，沿用帧 2 的两组。 */
  Len = Vp9TBuildInter (Buf, sizeof (Buf), 1u, 1u, 0u, 0x02u, 0u, 0u, 10u, 64u, 1, NULL, NULL, 20u);
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && Vp9TSegProbsOk (3u, &Dx, k_tree, k_pred);

  /* 帧 4：关键帧，段关（关键帧复位段特性，不复位两组概率）：仍沿用帧 2 的两组。 */
  {
    VP9W W;

    Vp9wInit (&W, Buf, sizeof (Buf));
    Vp9wKeyPrefix (&W, 0u, 0u, 2u, 0u, 320u, 240u, 0, 0u, 0u, 1u, 0u, 0u);
    Vp9wLfQuant (&W, 20u, 0u, 0, NULL, NULL, 100u, VP9T_ABSENT, VP9T_ABSENT, VP9T_ABSENT);
    Vp9wPutBits (&W, 0u, 1);   /* segmentation_enabled */
    Vp9wTileSz (&W, 320u, 0u, 1, 0u, 24u);
    Vp9wByteAlign (&W);
    Vp9wPayload (&W, 24u);
    Len = W.Len;
  }
  Ok = Ok && Vp9TBuildOk (Buf, Len, &State, &H, &Dx);
  Ok = Ok && Vp9TSegProbsOk (4u, &Dx, k_tree, k_pred);
  Expect ("vp9-seg-probs-keep", Ok);
}

static uint32_t
Vp9TRegValue (const RKG_VID_SUB_PRIV *T, uint32_t Byte)
{
  uint32_t I;
  for (I = 0u; I < T->Count; I++) {
    if (T->Entry[I].Reg == Byte) return T->Entry[I].Value;
  }
  return 0xFFFFFFFFu;
}

static void
TestVp9RegsText (void)
{
  static char Text[65536];
  static char Bad[65536];
  VPP9_REG_ADDRS A;
  RKG_VID_SUB_PRIV Expected, Got;
  char Err[256];
  int Ok = 1;

  memset (&A, 0, sizeof (A));
  A.StreamGpu = 0x10200000u;
  A.CtxGpu = 0x10208000u;
  A.SegMapGpu = 0x10213000u;
  A.SegBlockBytes = 0x1000u;
  A.RcbGpu = 0x10216000u;
  A.PerFrameGpu = 0x10221000u;
  A.LumaGpu = 0x10228000u;
  A.ColmvGpu = 0x1022A000u;
  A.ResvStart = 0x200000ull;
  A.ResvSize = 0x10000000ull;
  Vp9TMakeRegsText (&A, Text, sizeof (Text), &Expected);
  Err[0] = '\0';
  Ok = Ok && ExpectU32 ("regs parse", Vpp9RegsParse (Text, 0u, &A, &Got, Err, sizeof (Err)), 1u);
  Ok = Ok && ExpectU32 ("regs count", Got.Count, 164u);
  Ok = Ok && ExpectU32 ("regs header", (Got.Magic == RKG_VID_SUB_PRIV_MAGIC &&
                        Got.Version == RKG_VID_SUB_PRIV_VERSION && Got.Unit == RKG_VID_SUB_UNIT_VDPU381 &&
                        Got.Format == 2u) ? 1u : 0u, 1u);
  Ok = Ok && ExpectU32 ("regs entries", memcmp (Got.Entry, Expected.Entry,
                        Expected.Count * sizeof (Expected.Entry[0])), 0u);
  Ok = Ok && ExpectU32 ("regs MPP timeout", Vp9TRegValue (&Got, 32u * 4u), 0x0003FFFFu);
  Ok = Ok && ExpectU32 ("regs MPP error ref", Vp9TRegValue (&Got, 132u * 4u), 0u);
  Ok = Ok && ExpectU32 ("regs MPP seg last", Vp9TRegValue (&Got, 168u * 4u), A.SegMapGpu);
  Ok = Ok && ExpectU32 ("regs MPP seg cur", Vp9TRegValue (&Got, 169u * 4u), A.SegMapGpu + 0x1000u);
  Ok = Ok && ExpectU32 ("regs MPP qos", Vp9TRegValue (&Got, 270u * 4u), 0x311300FFu);

  strcpy (Bad, Text);
  {
    char *P = strstr (Bad, "stream");
    if (P != NULL) memcpy (P, "bogus", 5u);
    Ok = Ok && ExpectU32 ("regs bad tag", Vpp9RegsParse (Bad, 0u, &A, &Got, Err, sizeof (Err)), 0u);
    Ok = Ok && ExpectU32 ("regs bad tag reason", strstr (Err, "unknown address tag") != NULL, 1u);
  }
  strcpy (Bad, Text);
  {
    char *P = strstr (Bad, "REG 8 ");
    if (P != NULL) {
      memmove (P + 5, P + 4, strlen (P + 4) + 1u);
      P[4] = '1';
      P[5] = '0';
    }
    Ok = Ok && ExpectU32 ("regs kernel owned", Vpp9RegsParse (Bad, 0u, &A, &Got, Err, sizeof (Err)), 0u);
    Ok = Ok && ExpectU32 ("regs kernel reason", strstr (Err, "kernel-owned") != NULL, 1u);
  }
  strcpy (Bad, Text);
  {
    char *P = strstr (Bad, "REG 277 ");
    if (P != NULL) *P = '#';
    Ok = Ok && ExpectU32 ("regs short table", Vpp9RegsParse (Bad, 0u, &A, &Got, Err, sizeof (Err)), 0u);
    Ok = Ok && ExpectU32 ("regs short reason", strstr (Err, "expected 164") != NULL, 1u);
  }
  A.StreamGpu = 0x200000u;
  Ok = Ok && ExpectU32 ("regs reserved address", Vpp9RegsParse (Text, 0u, &A, &Got, Err, sizeof (Err)), 0u);
  Ok = Ok && ExpectU32 ("regs reserved reason", strstr (Err, "reserved range") != NULL, 1u);
  Expect ("vp9-regs-text", Ok);
}

/*
 * 紧凑 10 位的拆包（Vpp9Sample10）。
 *   - 设想值：8 个样本 0x3FF、0、0x155、0x2AA、1、0x200、0x3FF、0x3FF 按低位在前的连续
 *     10 位手排成 10 字节（样本 0 占第 0～9 位：0xFF 与下一字节的低 2 位；样本 1 全 0；
 *     样本 2 从第 20 位起，依此类推）。
 *   - 开发板实测：vp9-conf-10bit-yuv420 关键帧输出面亮度第 0 行与色度第 0 行的前 32 字节
 *     （硬件写出的原样字节，32 字节装 25 个完整样本）。期望样值是参照解码器 MSVP9DEC 对
 *     同一帧解出的 P010 第 0 行前 25 个样本右移 6 位的值；期望 CRC 是这 25 个 P010 样本
 *     50 字节的 CRC32。
 */
static void
TestVp9Unpack10 (void)
{
  static const uint8_t  k_made[10] = { 0xFFu, 0x03u, 0x50u, 0x95u, 0xAAu, 0x01u, 0x00u, 0xF8u, 0xFFu, 0xFFu };
  static const uint16_t k_made_want[8] = { 0x3FFu, 0u, 0x155u, 0x2AAu, 1u, 0x200u, 0x3FFu, 0x3FFu };
  static const uint8_t  k_board_y[32] = {
    0xB6u, 0x11u, 0x69u, 0xE9u, 0x6Du, 0x64u, 0x65u, 0x67u, 0xABu, 0xCBu, 0x06u, 0x57u, 0x7Bu, 0x9Cu, 0x28u, 0x94u,
    0x38u, 0x52u, 0x88u, 0x1Fu, 0x78u, 0xD0u, 0xF1u, 0x06u, 0x1Bu, 0x6Cu, 0xBCu, 0x41u, 0x87u, 0x1Cu, 0x6Au, 0x94u
  };
  static const uint8_t  k_board_uv[32] = {
    0x53u, 0xCDu, 0x27u, 0x15u, 0x79u, 0x5Au, 0x91u, 0x87u, 0x54u, 0x7Cu, 0x49u, 0xE1u, 0x07u, 0x19u, 0x7Fu, 0xEAu,
    0x15u, 0x88u, 0x1Eu, 0x82u, 0xF1u, 0x19u, 0x18u, 0x1Fu, 0x81u, 0xF1u, 0x11u, 0x18u, 0x1Fu, 0x81u, 0xF1u, 0x11u
  };
  static const uint16_t k_ref_y[25] = {
    438u, 580u, 662u, 439u, 356u, 473u, 694u, 814u, 774u, 725u, 455u, 162u, 148u,
    142u, 133u, 126u, 120u, 116u, 111u, 108u, 108u, 111u, 116u, 114u, 106u
  };
  static const uint16_t k_ref_uv[25] = {
    339u, 499u, 338u, 484u, 346u, 484u, 328u, 497u, 329u, 504u, 400u, 508u, 490u,
    517u, 488u, 520u, 497u, 518u, 497u, 516u, 497u, 516u, 497u, 516u, 497u
  };
  uint32_t S;
  int      Ok = 1;

  for (S = 0u; S < 8u; S++) {
    Ok = Ok && ExpectU32 ("made sample", Vpp9Sample10 (k_made, S), (uint32_t)k_made_want[S] << 6);
  }
  for (S = 0u; S < 25u; S++) {
    Ok = Ok && ExpectU32 ("board y sample", Vpp9Sample10 (k_board_y, S), (uint32_t)k_ref_y[S] << 6);
    Ok = Ok && ExpectU32 ("board uv sample", Vpp9Sample10 (k_board_uv, S), (uint32_t)k_ref_uv[S] << 6);
  }
  Expect ("vp9-unpack10", Ok);
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunVp9 (void)
{
  TestVp9KeyP0 ();
  TestVp9KeyP2 ();
  TestVp9TileColsWidth ();
  TestVp9IntraOnly ();
  TestVp9Inter ();
  TestVp9InterpFixed ();
  TestVp9InterpDxva ();
  TestVp9ErrorResilient ();
  TestVp9ShowExisting ();
  TestVp9FrameMarker ();
  TestVp9SyncCode ();
  TestVp9Superframe2 ();
  TestVp9Superframe8 ();
  TestVp9SuperframeBad ();
  TestVp9HdrSize ();
  TestVp9Profile3 ();
  TestVp9Vectors ();
  TestVp9DxvaReset ();
  TestVp9SegProbsAq2 ();
  TestVp9SegProbsKeep ();
  TestVp9RegsText ();
  TestVp9Unpack10 ();
}
