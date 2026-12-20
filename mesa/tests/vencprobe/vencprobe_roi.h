/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_roi.h：编码探针的 -rdump 组（ROI 段的写表、块图与两块配置块）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 用途：不访问 GPU，按四段（H.264 相对、H.264 绝对、HEVC 相对、HEVC 绝对，都是 1920×1080、IDR 与 P 两帧、
 * 帧 QP 30）为每帧生成 ROI 的两块配置块（编码寄存器库的 venc_roi.h 的 venc_roi_size 与 venc_roi_build），
 * 再用 venc_h264.h 或 venc_h265.h 出这一帧的写表，打印配置、写表、块图与两块配置块的字节。对照台
 * （regoracle 的 -ours）按这些行与另一侧逐寄存器、逐字节比较，因此块图与配置块的行形与解码探针的
 * DUMPMAP、DUMPMEM 逐字相同。
 *
 * 约束：本文件是 vencprobe.c 的一部分（由它在 -dump 一节之后包含），不单独编译。它用 vencprobe.c 的
 * VphEncFill、Vph265EncFill、VphDumpPlaces、Vph265DumpPlaces、VphDumpEntries、VpCrc32 与 Test、Info，
 * 用 vencprobe_core.h 的段表类型与图样，用 vencprobe_kmt.h 的 VPK_PAGE_BYTES；假地址沿用 -dump 的
 * VPH_DUMP_BASE 一族（两块配置块另给两个固定地址，见 VPH_ROI_BASE_ADDR）。
 *
 * 比的是库对一张 16×16 块图（VENC_ROI 的 Map）的处理，图本身是这一组的输入：图由矩形直接生成，不调用也
 * 不抄厂商用户态 MPP 的生成函数（那边收矩形、按重叠次序写块，与这里按图写块是两件事）。
 *
 * 输出行见 docs/video/testing/vencprobe/reference.md 第 17 节；每项的判据见同目录的 testing.md。
 */

#ifndef VENCPROBE_ROI_H
#define VENCPROBE_ROI_H

/* 两块配置块的假地址：相差 128 KiB，大于最大的那一块（HEVC 的 QP 块 130,560 字节），两块因此不重叠。取在
   0x19000000 一带的理由：-dump 各块的假地址从 VPH_DUMP_BASE（0x20000000）起只向上摆，这里全部在它之下；
   编码寄存器库核对地址时用的预留区是 [0x200000, 0x10200000)（开发板实测），这里全部在它之上；8 字节对齐、
   非 0、4 GiB 以下。 */
#define VPH_ROI_BASE_ADDR   0x19000000u
#define VPH_ROI_QP_ADDR     0x19020000u

/* 四段的尺寸、帧数与八个区的 QP 上下限。上下限给足图示的取值范围（相对 -51～51、绝对 0～51 的调整量落在
   10～51 的块 QP 之内），否则硬件把调整量夹回帧 QP。 */
#define VPH_ROI_WIDTH       1920u
#define VPH_ROI_HEIGHT      1080u
#define VPH_ROI_FRAMES      2u
#define VPH_ROI_AREA_QP_MIN 10u
#define VPH_ROI_AREA_QP_MAX 51u

/* 一块图的最多项数（1920 / 16 × 1080 / 16）与两块配置块的缓冲：取两种标准的较大者，放静态区不进栈。 */
#define VPH_ROI_MAP_MAX     8160u
#define VPH_ROI_BASE_BUF    65280u
#define VPH_ROI_QP_BUF      130560u

/* 一块配置块的名字与它的地址寄存器。比较器按这两个名字把我方的表与 MPP 一侧的表配对，两种格式同名。 */
#define VPH_ROI_BASE_NAME   "roi_base"
#define VPH_ROI_QP_NAME     "roi_qp"

/* 一帧的矩形：位置与宽高按像素（四段的两个矩形都与 16 对齐），Value 是矩形内的取值。 */
typedef struct {
  int32_t X;
  int32_t Y;
  int32_t W;
  int32_t H;
  int32_t Value;
} VPH_ROI_RECT;

/* 一段：名字（TEST 名与 DUMP 行的段名）、编码标准、段表的 profile 与图样、帧 QP、模式与两帧的矩形。Absolute
   为 0 时是相对模式（矩形外取 Outside = 0，即不调整），非 0 时是绝对模式（矩形外取 Outside = 帧 QP：绝对
   模式的 0 也是一个有效的块 QP，矩形外不给 QP 的话硬件会按调整量 0 编，与本库的图不同）。 */
typedef struct {
  const char   *Name;
  uint32_t      Codec;
  uint32_t      Profile;
  uint32_t      Pattern;
  uint32_t      Qp;
  uint32_t      Absolute;
  int32_t       Outside;
  VPH_ROI_RECT  Rect[VPH_ROI_FRAMES];
} VPH_ROI_SEGMENT;

/* 四段。帧 0 的矩形 P（x 128、y 64、宽 256、高 128）与 64 对齐，帧 1 的矩形 Q（x 80、y 96、宽 112、高 48）
   只与 16 对齐：HEVC 两侧对"整个 CTU 都调整"与"CTU 里只有一部分调整"的写法不同，两种情形各占一帧。 */
static const VPH_ROI_SEGMENT k_vphRoiSegments[] = {
  { "roi_h264_rel_1920x1080", VENC_ROI_CODEC_H264, VPC_PROFILE_HIGH, VPC_PATTERN_A, 30u, 0u, 0,
    { { 128, 64, 256, 128, -6 }, { 80, 96, 112, 48, -6 } } },
  { "roi_h264_abs_1920x1080", VENC_ROI_CODEC_H264, VPC_PROFILE_HIGH, VPC_PATTERN_A, 30u, 1u, 30,
    { { 128, 64, 256, 128, 22 }, { 80, 96, 112, 48, 22 } } },
  { "roi_hevc_rel_1920x1080", VENC_ROI_CODEC_HEVC, VPC_H265_PROFILE_MAIN, VPC_PATTERN_A, 30u, 0u, 0,
    { { 128, 64, 256, 128, -6 }, { 80, 96, 112, 48, -6 } } },
  { "roi_hevc_abs_1920x1080", VENC_ROI_CODEC_HEVC, VPC_H265_PROFILE_MAIN, VPC_PATTERN_A, 30u, 1u, 30,
    { { 128, 64, 256, 128, 22 }, { 80, 96, 112, 48, 22 } } },
};

#define VPH_ROI_SEG_COUNT (sizeof (k_vphRoiSegments) / sizeof (k_vphRoiSegments[0]))

/* 两块配置块与图：静态区，四段共用。 */
static uint8_t g_vphRoiBase[VPH_ROI_BASE_BUF];
static uint8_t g_vphRoiQp[VPH_ROI_QP_BUF];
static int8_t  g_vphRoiMap[VPH_ROI_MAP_MAX];

/* 一段的段表：两帧同尺寸、同 QP，第 1 帧 IDR、第 2 帧 P（与 -dump 的段表同一套辅助函数）。 */
static void
VphRoiPlan (const VPH_ROI_SEGMENT *SegInfo, VPC_PLAN_SEGMENT *Seg)
{
  memset (Seg, 0, sizeof (*Seg));
  VpcPlanName (Seg->Name, sizeof (Seg->Name), SegInfo->Name);
  Seg->Profile = SegInfo->Profile;
  Seg->Pattern = SegInfo->Pattern;
  VpcPlanAdd (Seg, VPC_PLAN_IDR, SegInfo->Qp, VPH_ROI_WIDTH, VPH_ROI_HEIGHT);
  VpcPlanAdd (Seg, VPC_PLAN_P, SegInfo->Qp, VPH_ROI_WIDTH, VPH_ROI_HEIGHT);
}

/* 一帧的图：先整张取矩形外的取值，再把矩形盖住的 16×16 块换成矩形内的取值。矩形与 16 对齐（四段的两个矩形
   都是），因此首块是 (X / 16, Y / 16)、末块是 ((X + W) / 16 − 1, (Y + H) / 16 − 1)；图按行存，下标是
   y × MapW + x。覆盖的块数超出图时截在图内。 */
static void
VphRoiFillMap (const VPH_ROI_SEGMENT *SegInfo, uint32_t Frame, const VENC_ROI_SIZE *Size)
{
  const VPH_ROI_RECT *R = &SegInfo->Rect[Frame];
  uint32_t            X0 = (uint32_t)(R->X / 16);
  uint32_t            Y0 = (uint32_t)(R->Y / 16);
  uint32_t            X1 = (uint32_t)((R->X + R->W) / 16);
  uint32_t            Y1 = (uint32_t)((R->Y + R->H) / 16);
  uint32_t            X;
  uint32_t            Y;

  for (Y = 0u; Y < Size->MapH; Y++) {
    for (X = 0u; X < Size->MapW; X++) {
      g_vphRoiMap[Y * Size->MapW + X] = (int8_t)SegInfo->Outside;
    }
  }
  if (X1 > Size->MapW) {
    X1 = Size->MapW;
  }
  if (Y1 > Size->MapH) {
    Y1 = Size->MapH;
  }
  for (Y = Y0; Y < Y1; Y++) {
    for (X = X0; X < X1; X++) {
      g_vphRoiMap[Y * Size->MapW + X] = (int8_t)R->Value;
    }
  }
}

/* 写表里某个偏移的一条；表里没有它时返回 0。库对每个可写偏移最多写一条，因此取到第一条即可。 */
static int
VphRoiFind (const VENC_WTAB_PRIV *Priv, uint32_t Count, uint32_t Reg, uint32_t *Flags, uint32_t *Value)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if (Priv->Entry[I].Reg == Reg) {
      *Flags = Priv->Entry[I].Flags;
      *Value = Priv->Entry[I].Value;
      return 1;
    }
  }
  return 0;
}

/* 一帧的写表核对：0x02C8 与 0x02CC 两条带地址标志、取值是两个假地址；0x0300 的 bit1（roi_en）与 0x0390 的
   bit0（roi_qp_en）置起。返回 1 = 五项都成立；不符时 Why 写是哪一项与读到的取值。 */
static int
VphRoiCheckTable (const VENC_WTAB_PRIV *Priv, uint32_t Count, char *Why, size_t Cap)
{
  static const uint32_t k_reg[2]   = { VENC_580_REG_ADDR_ROI, VENC_580_REG_ADDR_ROI_QP };
  static const uint32_t k_want[2]  = { VPH_ROI_BASE_ADDR, VPH_ROI_QP_ADDR };
  static const char *const k_name[2] = { VPH_ROI_BASE_NAME, VPH_ROI_QP_NAME };
  uint32_t              Flags;
  uint32_t              Value;
  uint32_t              A;

  for (A = 0u; A < 2u; A++) {
    Flags = 0u;
    Value = 0u;
    if (VphRoiFind (Priv, Count, k_reg[A], &Flags, &Value) == 0) {
      snprintf (Why, Cap, "step table: the write table has no entry for the %s block (0x%03X) in %u entries", k_name[A],
                (unsigned)k_reg[A], (unsigned)Count);
      return 0;
    }
    if ((Flags & RKG_VID_REG_F_IOVA) == 0u) {
      snprintf (Why, Cap, "step table: entry 0x%03X (%s) does not carry the address flag (flags=0x%04X)",
                (unsigned)k_reg[A], k_name[A], (unsigned)Flags);
      return 0;
    }
    if (Value != k_want[A]) {
      snprintf (Why, Cap, "step table: entry 0x%03X (%s) is 0x%08X, want 0x%08X", (unsigned)k_reg[A], k_name[A],
                (unsigned)Value, (unsigned)k_want[A]);
      return 0;
    }
  }
  Flags = 0u;
  Value = 0u;
  if ((VphRoiFind (Priv, Count, VENC_580_REG_SYN, &Flags, &Value) == 0) ||
      ((Value & (VENC_580_SYN_ROI_EN_MASK << VENC_580_SYN_ROI_EN_SHIFT)) == 0u)) {
    snprintf (Why, Cap, "step table: 0x300 has no roi_en: bit%u is 0 (value=0x%08X, entries=%u)",
              (unsigned)VENC_580_SYN_ROI_EN_SHIFT, (unsigned)Value, (unsigned)Count);
    return 0;
  }
  Flags = 0u;
  Value = 0u;
  if ((VphRoiFind (Priv, Count, VENC_580_REG_ROI_EN, &Flags, &Value) == 0) ||
      ((Value & (VENC_580_ROI_EN_QP_MASK << VENC_580_ROI_EN_QP_SHIFT)) == 0u)) {
    snprintf (Why, Cap, "step table: 0x390 has no roi_qp_en: bit%u is 0 (value=0x%08X, entries=%u)",
              (unsigned)VENC_580_ROI_EN_QP_SHIFT, (unsigned)Value, (unsigned)Count);
    return 0;
  }
  return 1;
}

/* 一张配置块的表头与十六进制行，行形与解码探针的 DUMPMEM 逐字相同：先一行表头，再按每行 64 字节写十六进制
   （128 个大写字符，最后一行可短，起点从 +0x0 起连续）。每块只放一张表，Off 恒为 0。CRC32 与解码探针同一
   算法（VpCrc32：多项式 0xEDB88320，初值 0xFFFFFFFF，末尾取反）。 */
static void
VphRoiMemTable (const char *Seg, uint32_t Frame, const char *Table, uint32_t Reg, const uint8_t *Data, uint32_t Bytes)
{
  static const char k_hex[] = "0123456789ABCDEF";
  char              Hex[129];
  uint32_t          I;
  uint32_t          J;

  printf ("DUMPMEM %s frame %u: table %s reg=0x%03X off=0x0 bytes=%u crc=0x%08X\n", Seg, Frame, Table, (unsigned)Reg,
          (unsigned)Bytes, (unsigned)(VpCrc32 (0xFFFFFFFFu, Data, (size_t)Bytes) ^ 0xFFFFFFFFu));
  for (I = 0u; I < Bytes; I += 64u) {
    uint32_t N = ((Bytes - I) < 64u) ? (Bytes - I) : 64u;

    for (J = 0u; J < N; J++) {
      Hex[J * 2u]      = k_hex[(Data[I + J] >> 4) & 0x0Fu];
      Hex[J * 2u + 1u] = k_hex[Data[I + J] & 0x0Fu];
    }
    Hex[N * 2u] = '\0';
    printf ("DUMPMEM %s frame %u: table %s +0x%X %s\n", Seg, Frame, Table, (unsigned)I, Hex);
  }
}

/* 一帧的块图：两块各一行，写在段的第一帧之前（各块按地址升序，与解码探针的次序相同）。Size 是交给库的
   字节数，即 venc_roi_size 给出的大小。 */
static void
VphRoiDumpMap (const char *Seg, const VENC_ROI_SIZE *Size)
{
  printf ("DUMPMAP %s: block %s gpu=0x%X size=%u\n", Seg, VPH_ROI_BASE_NAME, (unsigned)VPH_ROI_BASE_ADDR,
          (unsigned)Size->BaseBytes);
  printf ("DUMPMAP %s: block %s gpu=0x%X size=%u\n", Seg, VPH_ROI_QP_NAME, (unsigned)VPH_ROI_QP_ADDR,
          (unsigned)Size->QpBytes);
}

/* 一帧的 ROI 配置打印：配置行（与 -dump 的配置行同形）之后接 ROI 的说明。x、y、宽、高按像素，value 是矩形内
   的取值，area qp 是八个区的上下限。 */
static void
VphRoiPrintRoi (const VPH_ROI_SEGMENT *SegInfo, uint32_t Frame)
{
  const VPH_ROI_RECT *R = &SegInfo->Rect[Frame];

  printf ("; roi %s rect %d,%d,%d,%d value %d area qp %u..%u", (SegInfo->Absolute != 0u) ? "abs" : "rel", (int)R->X,
          (int)R->Y, (int)R->W, (int)R->H, (int)R->Value, (unsigned)VPH_ROI_AREA_QP_MIN,
          (unsigned)VPH_ROI_AREA_QP_MAX);
}

/* 一帧的两块配置块：各一张表（HEVC 的 QP 块按每 CTU 256 字节分配、只写前 192 字节，后 64 字节是 0，与库给
   的大小一致）。 */
static void
VphRoiPrintMems (const char *Seg, uint32_t Frame, const VENC_ROI_SIZE *Size)
{
  VphRoiMemTable (Seg, Frame, VPH_ROI_BASE_NAME, VENC_580_REG_ADDR_ROI, g_vphRoiBase, Size->BaseBytes);
  VphRoiMemTable (Seg, Frame, VPH_ROI_QP_NAME, VENC_580_REG_ADDR_ROI_QP, g_vphRoiQp, Size->QpBytes);
}

/*
 * 一帧 H.264 的两层写表。库的带自写参数集的入口（venc_h264_build，它收 VENC_H264_ENCODE）没有 Roi 字段，
 * 带 ROI 的每帧入口是收 VENC_H264_FRAME 的两层入口（控制段与基础段、调优段，两者都读 Frame->Roi）；因此本组
 * 先按同一帧的输入调一次 venc_h264_build（拿参数集长度、序列状态的推进与写表条数），再按同一组字段带 Roi 走
 * 这两层入口并排序核对。两层入口与 venc_h264_build 内部用的是同一对函数，写表因此只差 ROI 的几项：0x02C8 与
 * 0x02CC 换带地址标志的取值、0x0300 的 bit1、0x0390 的 bit0 与八个区的 QP 上下限。返回 1 = 通过；失败时 Why
 * 写是哪一层与字段取值。
 */
static int
VphRoiTable264 (VENC_WTAB_PRIV *Priv, const VENC_H264_FRAME *Frame, uint32_t *Entries, uint32_t *Addresses,
                char *Why, size_t Cap)
{
  VENC_H264_FRAME_ERROR FErr;
  VENC_H264_TUNE_ERROR  TErr;
  VENC_WTAB_ERROR       WErr;
  uint32_t              Missing = 0u;
  uint32_t              Count;
  uint32_t              Addr = 0u;
  uint32_t              Code;
  uint32_t              J;

  venc_wtab_init (Priv, VENC_WTAB_FMT_H264E);
  Code = venc_h264_frame_wtab (Frame, Priv, &FErr);
  if (Code != VENC_H264_FRAME_OK) {
    snprintf (Why, Cap, "step venc_h264_frame_wtab: %s = %u (%s)", (FErr.Field != NULL) ? FErr.Field : "?",
              (unsigned)FErr.Value, venc_h264_frame_reason_name (Code));
    return 0;
  }
  Code = venc_h264_tune_wtab (Frame, Priv, &TErr);
  if (Code != VENC_H264_TUNE_OK) {
    snprintf (Why, Cap, "step venc_h264_tune_wtab: %s = %u (%s)", (TErr.Field != NULL) ? TErr.Field : "?",
              (unsigned)TErr.Value, venc_h264_tune_reason_name (Code));
    return 0;
  }
  Code = venc_wtab_finish (Priv, VPH_DUMP_RESV_START, VPH_DUMP_RESV_SIZE, &WErr);
  if (Code != VENC_WTAB_OK) {
    snprintf (Why, Cap, "step venc_wtab_finish: %s = %u (%s), register 0x%X", (WErr.Field != NULL) ? WErr.Field : "?",
              (unsigned)WErr.Value, venc_wtab_reason_name (Code), (unsigned)WErr.Reg);
    return 0;
  }
  if (venc_wtab_complete (Priv, &Missing) == 0u) {
    snprintf (Why, Cap, "step venc_wtab_complete: the write table has %u entries and misses the offset 0x%X",
              (unsigned)Priv->Count, (unsigned)Missing);
    return 0;
  }
  Count = Priv->Count;
  for (J = 0u; J < Count; J++) {
    if ((Priv->Entry[J].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      Addr++;
    }
  }
  *Entries   = Count;
  *Addresses = Addr;
  return 1;
}

/* 一帧 HEVC 的两层写表：与 H.264 一支同一条路（venc_h265_frame_wtab 与 venc_h265_tune_wtab 收
   VENC_H265_FRAME，它有 Roi 字段）。 */
static int
VphRoiTable265 (VENC_WTAB_PRIV *Priv, const VENC_H265_FRAME *Frame, uint32_t *Entries, uint32_t *Addresses,
                char *Why, size_t Cap)
{
  VENC_H265_FRAME_ERROR FErr;
  VENC_H265_TUNE_ERROR  TErr;
  VENC_WTAB_ERROR       WErr;
  uint32_t              Missing = 0u;
  uint32_t              Count;
  uint32_t              Addr = 0u;
  uint32_t              Code;
  uint32_t              J;

  venc_wtab_init (Priv, VENC_WTAB_FMT_H265E);
  Code = venc_h265_frame_wtab (Frame, Priv, &FErr);
  if (Code != VENC_H265_FRAME_OK) {
    snprintf (Why, Cap, "step venc_h265_frame_wtab: %s = %u (%s)", (FErr.Field != NULL) ? FErr.Field : "?",
              (unsigned)FErr.Value, venc_h265_frame_reason_name (Code));
    return 0;
  }
  Code = venc_h265_tune_wtab (Frame, Priv, &TErr);
  if (Code != VENC_H265_TUNE_OK) {
    snprintf (Why, Cap, "step venc_h265_tune_wtab: %s = %u (%s)", (TErr.Field != NULL) ? TErr.Field : "?",
              (unsigned)TErr.Value, venc_h265_tune_reason_name (Code));
    return 0;
  }
  Code = venc_wtab_finish (Priv, VPH_DUMP_RESV_START, VPH_DUMP_RESV_SIZE, &WErr);
  if (Code != VENC_WTAB_OK) {
    snprintf (Why, Cap, "step venc_wtab_finish: %s = %u (%s), register 0x%X", (WErr.Field != NULL) ? WErr.Field : "?",
              (unsigned)WErr.Value, venc_wtab_reason_name (Code), (unsigned)WErr.Reg);
    return 0;
  }
  if (venc_wtab_complete (Priv, &Missing) == 0u) {
    snprintf (Why, Cap, "step venc_wtab_complete: the write table has %u entries and misses the offset 0x%X",
              (unsigned)Priv->Count, (unsigned)Missing);
    return 0;
  }
  Count = Priv->Count;
  for (J = 0u; J < Count; J++) {
    if ((Priv->Entry[J].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      Addr++;
    }
  }
  *Entries   = Count;
  *Addresses = Addr;
  return 1;
}

/* 一帧 H.264 的 VENC_H264_FRAME：字段按同一帧的 venc_h264_build 入参（VphEncFill 填的那一份）与库算出的参数集
   长度、序列状态填，只多一项 Roi。IDR 帧的 frame_num 与 POC 低位都是 0（7.4.3）。 */
static void
VphRoiFrame264 (const VENC_H264_ENCODE *Enc, const VENC_H264_OUT *Out, const VENC_H264_PS *Ps,
                const VENC_H264_SEQ *SeqIn, uint32_t FrameType, uint32_t Qp, const VENC_ROI *Roi,
                VENC_H264_SEQ *Seq, VENC_H264_FRAME *Frame)
{
  *Seq = *SeqIn;
  if (FrameType == VENC_H264_FRAME_IDR) {
    Seq->FrameNum = 0u;
    Seq->PocLsb   = 0u;
  }
  memset (Frame, 0, sizeof (*Frame));
  Frame->FrameType    = FrameType;
  Frame->Qp           = Qp;
  Frame->DeblockIdc   = Enc->DeblockIdc;
  Frame->DeblockBeta  = Enc->DeblockBeta;
  Frame->DeblockAlpha = Enc->DeblockAlpha;
  Frame->Layout       = Enc->Layout;
  Frame->Ps           = Ps;
  Frame->Seq          = Seq;
  Frame->SrcLuma      = Enc->SrcLuma;
  Frame->SrcChroma    = Enc->SrcChroma;
  Frame->Recn[0]      = Enc->Recn[0];
  Frame->Recn[1]      = Enc->Recn[1];
  Frame->Thumb[0]     = Enc->Thumb[0];
  Frame->Thumb[1]     = Enc->Thumb[1];
  Frame->Stream       = Enc->Stream;
  Frame->StreamCap    = Enc->StreamCap;
  Frame->HeaderLen    = Out->HeaderLen;
  Frame->Roi          = Roi;
  /* 固定 QP：两层入口的 Rc 留 NULL（VENC_H264_ENCODE 的 Rc 是码率控制的决定，本组不给）；NonRef 留 0，
     库的自写参数集入口不设它，写表因此与 -dump 的同一帧相同。 */
}

/* 一段的 H.264 两帧：布局与假地址按 -dump 的同一套（VphSegLayouts、VphSegSizes、VphDumpPlaces），每帧由矩形
   生成图、生成两块配置块、带 Roi 出写表，打印配置、写表、块图与两块配置块并判定。返回时 *Ok 为 0 表示有一
   帧没有通过。 */
static void
VphRoiRunH264 (const VPH_ROI_SEGMENT *SegInfo, int *Ok)
{
  VPC_PLAN_SEGMENT  Seg;
  VENC_H264_LAYOUT  Layout[VPH_ROI_FRAMES];
  VPH_BLOCKS        Sizes;
  VPH_STATE        *S = &g_vphState;
  VENC_ROI_SIZE     Size;
  VENC_ROI_ERROR    RErr;
  VENC_ROI          Roi;
  char              Why[640];
  char              Name[96];
  uint8_t          *StreamCpu = NULL;
  VPH_PLACES        P;
  uint32_t          I;

  VphRoiPlan (SegInfo, &Seg);
  memset (&Size, 0, sizeof (Size));
  memset (&RErr, 0, sizeof (RErr));
  memset (&Sizes, 0, sizeof (Sizes));
  if (venc_roi_size (VENC_ROI_CODEC_H264, VPH_ROI_WIDTH, VPH_ROI_HEIGHT, &Size, &RErr) != VENC_ROI_OK) {
    for (I = 0u; I < VPH_ROI_FRAMES; I++) {
      snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
      snprintf (Why, sizeof (Why), "step venc_roi_size: %s = %d (%s)", (RErr.Field != NULL) ? RErr.Field : "?",
                (int)RErr.Value, venc_roi_reason_name (RErr.Code));
      Test (Name, 0, Why);
    }
    *Ok = 0;
    return;
  }
  if ((Size.BaseBytes > VPH_ROI_BASE_BUF) || (Size.QpBytes > VPH_ROI_QP_BUF) ||
      ((Size.MapW * Size.MapH) > VPH_ROI_MAP_MAX)) {
    for (I = 0u; I < VPH_ROI_FRAMES; I++) {
      snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
      snprintf (Why, sizeof (Why), "step venc_roi_size: %u + %u byte(s) and %u block(s) do not fit the probe's "
                "%u + %u byte(s) and %u block(s)", (unsigned)Size.BaseBytes, (unsigned)Size.QpBytes,
                (unsigned)(Size.MapW * Size.MapH), (unsigned)VPH_ROI_BASE_BUF, (unsigned)VPH_ROI_QP_BUF,
                (unsigned)VPH_ROI_MAP_MAX);
      Test (Name, 0, Why);
    }
    *Ok = 0;
    return;
  }
  if (VphSegLayouts (&Seg, Layout, Why, sizeof (Why)) == 0) {
    for (I = 0u; I < VPH_ROI_FRAMES; I++) {
      snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
      Test (Name, 0, Why);
    }
    *Ok = 0;
    return;
  }
  VphSegSizes (&Seg, Layout, &Sizes);
  if (VphDumpPlaces (&Seg, &Sizes, &P, &StreamCpu, Why, sizeof (Why)) == 0) {
    for (I = 0u; I < VPH_ROI_FRAMES; I++) {
      snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
      Test (Name, 0, Why);
    }
    *Ok = 0;
    return;
  }
  VphRoiDumpMap (SegInfo->Name, &Size);
  memset (&S->Seq, 0, sizeof (S->Seq));
  for (I = 0u; I < Seg.FrameCount; I++) {
    const VPC_PLAN_FRAME *F = &Seg.Frame[I];
    VENC_H264_ENCODE      Enc;
    VENC_H264_BUILD_ERROR BErr;
    VENC_H264_STATUS      St;
    VENC_H264_FINISH_ERROR FErr;
    VENC_H264_SEQ         Seq;
    VENC_H264_FRAME       Frame;
    uint32_t              Entries = 0u;
    uint32_t              Addresses = 0u;
    uint32_t              Code;

    snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
    VphRoiFillMap (SegInfo, I, &Size);
    Code = venc_roi_build (VENC_ROI_CODEC_H264, VPH_ROI_WIDTH, VPH_ROI_HEIGHT, g_vphRoiMap,
                           Size.MapW * Size.MapH, SegInfo->Absolute, g_vphRoiBase, Size.BaseBytes, g_vphRoiQp,
                           Size.QpBytes, &RErr);
    if (Code != VENC_ROI_OK) {
      snprintf (Why, sizeof (Why), "step venc_roi_build: %s = %d (%s), block %u", (RErr.Field != NULL) ? RErr.Field : "?",
                (int)RErr.Value, venc_roi_reason_name (RErr.Code), (unsigned)RErr.Index);
      Test (Name, 0, Why);
      *Ok = 0;
      continue;
    }
    Roi.BaseAddr  = VPH_ROI_BASE_ADDR;
    Roi.QpAddr    = VPH_ROI_QP_ADDR;
    Roi.AreaQpMin = VPH_ROI_AREA_QP_MIN;
    Roi.AreaQpMax = VPH_ROI_AREA_QP_MAX;
    VphEncFill (&Seg, F, &P, &Layout[I], S, VPH_DUMP_RESV_START, VPH_DUMP_RESV_SIZE, &Enc);
    if (venc_h264_build (&Enc, &S->Out, &BErr) != VENC_H264_BUILD_OK) {
      snprintf (Why, sizeof (Why), "step venc_h264_build: %s = %u (%s), register 0x%X",
                (BErr.Field != NULL) ? BErr.Field : "?", (unsigned)BErr.Value, venc_h264_build_reason_name (BErr.Code),
                (unsigned)BErr.Detail);
      Test (Name, 0, Why);
      *Ok = 0;
      continue;
    }
    VphRoiFrame264 (&Enc, &S->Out, &S->Ps, &S->Seq, F->FrameType, F->Qp, &Roi, &Seq, &Frame);
    if (VphRoiTable264 (&S->Priv, &Frame, &Entries, &Addresses, Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      *Ok = 0;
      continue;
    }
    printf ("DUMP %s frame %u: %ux%u profile %u qp %u %s pattern %s stride %u; input %llu, stream %u, recn %llu, "
            "thumb %llu byte(s)", SegInfo->Name, I, (unsigned)F->Width, (unsigned)F->Height, (unsigned)Seg.Profile,
            (unsigned)F->Qp, VpcPlanTypeName (F->FrameType), (Seg.Pattern == VPC_PATTERN_A) ? "A" : "B",
            (unsigned)Layout[I].StrideY, (unsigned long long)Layout[I].InputSize, (unsigned)P.StreamCap,
            (unsigned long long)Layout[I].RecnSize, (unsigned long long)Layout[I].ThumbSize);
    VphRoiPrintRoi (SegInfo, I);
    printf ("\n");
    printf ("DUMP %s frame %u: entries %u addresses %u\n", SegInfo->Name, I, (unsigned)Entries, (unsigned)Addresses);
    VphDumpEntries (SegInfo->Name, I, S->Priv.Entry, Entries);
    VphRoiPrintMems (SegInfo->Name, I, &Size);
    if (VphRoiCheckTable (&S->Priv, Entries, Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      *Ok = 0;
    } else {
      Test (Name, 1, "");
    }

    /* 序列状态按判定推进（与 -dump 同一条路）：本组不读状态段，用完成位与非 0 的长度代替。 */
    St.Status      = 1u;
    St.StreamBytes = 1u;
    St.WritePtr    = 0u;
    St.StreamCap   = P.StreamCap;
    if (venc_h264_finish (&St, &S->Out, &S->Seq, &FErr) != VENC_H264_FINISH_OK) {
      Info ("rdump: %s frame %u: the library rejected the state readings: %s", SegInfo->Name, (unsigned)I,
            venc_h264_finish_reason_name (FErr.Code));
      *Ok = 0;
    }
  }
  free (StreamCpu);
}

/* 一段的 HEVC 两帧：与 H.264 一支同一步骤，换 HEVC 的布局、假地址、库入口与条数行（条数行同样带 0x3B4 与
   0x3B8 两个语法寄存器的读数）。 */
static void
VphRoiRunH265 (const VPH_ROI_SEGMENT *SegInfo, int *Ok)
{
  VPC_PLAN_SEGMENT   Seg;
  VENC_H265_LAYOUT   Layout[VPH_ROI_FRAMES];
  VPH265_BLOCKS      Sizes;
  VPH265_STATE      *S = &g_vph265State;
  VENC_ROI_SIZE      Size;
  VENC_ROI_ERROR     RErr;
  VENC_ROI           Roi;
  char               Why[640];
  char               Name[96];
  uint8_t           *StreamCpu = NULL;
  VPH265_PLACES      P;
  uint32_t           I;

  VphRoiPlan (SegInfo, &Seg);
  memset (&Size, 0, sizeof (Size));
  memset (&RErr, 0, sizeof (RErr));
  memset (&Sizes, 0, sizeof (Sizes));
  if (venc_roi_size (VENC_ROI_CODEC_HEVC, VPH_ROI_WIDTH, VPH_ROI_HEIGHT, &Size, &RErr) != VENC_ROI_OK) {
    for (I = 0u; I < VPH_ROI_FRAMES; I++) {
      snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
      snprintf (Why, sizeof (Why), "step venc_roi_size: %s = %d (%s)", (RErr.Field != NULL) ? RErr.Field : "?",
                (int)RErr.Value, venc_roi_reason_name (RErr.Code));
      Test (Name, 0, Why);
    }
    *Ok = 0;
    return;
  }
  if ((Size.BaseBytes > VPH_ROI_BASE_BUF) || (Size.QpBytes > VPH_ROI_QP_BUF) ||
      ((Size.MapW * Size.MapH) > VPH_ROI_MAP_MAX)) {
    for (I = 0u; I < VPH_ROI_FRAMES; I++) {
      snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
      snprintf (Why, sizeof (Why), "step venc_roi_size: %u + %u byte(s) and %u block(s) do not fit the probe's "
                "%u + %u byte(s) and %u block(s)", (unsigned)Size.BaseBytes, (unsigned)Size.QpBytes,
                (unsigned)(Size.MapW * Size.MapH), (unsigned)VPH_ROI_BASE_BUF, (unsigned)VPH_ROI_QP_BUF,
                (unsigned)VPH_ROI_MAP_MAX);
      Test (Name, 0, Why);
    }
    *Ok = 0;
    return;
  }
  if (Vph265SegLayouts (&Seg, Layout, Why, sizeof (Why)) == 0) {
    for (I = 0u; I < VPH_ROI_FRAMES; I++) {
      snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
      Test (Name, 0, Why);
    }
    *Ok = 0;
    return;
  }
  Vph265SegSizes (&Seg, Layout, &Sizes);
  if (Vph265DumpPlaces (&Seg, &Sizes, &P, &StreamCpu, Why, sizeof (Why)) == 0) {
    for (I = 0u; I < VPH_ROI_FRAMES; I++) {
      snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
      Test (Name, 0, Why);
    }
    *Ok = 0;
    return;
  }
  VphRoiDumpMap (SegInfo->Name, &Size);
  memset (&S->Seq, 0, sizeof (S->Seq));
  for (I = 0u; I < Seg.FrameCount; I++) {
    const VPC_PLAN_FRAME  *F = &Seg.Frame[I];
    VENC_H265_ENCODE       Enc;
    VENC_H265_BUILD_ERROR  BErr;
    VENC_H265_PS_REGS      Regs;
    VENC_H265_STATUS       St;
    VENC_H265_FINISH_ERROR FErr;
    VENC_H265_FRAME        Frame;
    uint32_t               Entries = 0u;
    uint32_t               Addresses = 0u;
    uint32_t               Code;

    snprintf (Name, sizeof (Name), "rdump-%s-%u", SegInfo->Name, I);
    VphRoiFillMap (SegInfo, I, &Size);
    Code = venc_roi_build (VENC_ROI_CODEC_HEVC, VPH_ROI_WIDTH, VPH_ROI_HEIGHT, g_vphRoiMap,
                           Size.MapW * Size.MapH, SegInfo->Absolute, g_vphRoiBase, Size.BaseBytes, g_vphRoiQp,
                           Size.QpBytes, &RErr);
    if (Code != VENC_ROI_OK) {
      snprintf (Why, sizeof (Why), "step venc_roi_build: %s = %d (%s), block %u", (RErr.Field != NULL) ? RErr.Field : "?",
                (int)RErr.Value, venc_roi_reason_name (RErr.Code), (unsigned)RErr.Index);
      Test (Name, 0, Why);
      *Ok = 0;
      continue;
    }
    Roi.BaseAddr  = VPH_ROI_BASE_ADDR;
    Roi.QpAddr    = VPH_ROI_QP_ADDR;
    Roi.AreaQpMin = VPH_ROI_AREA_QP_MIN;
    Roi.AreaQpMax = VPH_ROI_AREA_QP_MAX;
    Vph265EncFill (&Seg, F, &P, &Layout[I], S, VPH_DUMP_RESV_START, VPH_DUMP_RESV_SIZE, NULL, &Enc);
    if (venc_h265_build (&Enc, &S->Out, &BErr) != VENC_H265_BUILD_OK) {
      snprintf (Why, sizeof (Why), "step venc_h265_build: %s = %u (%s), register 0x%X",
                (BErr.Field != NULL) ? BErr.Field : "?", (unsigned)BErr.Value, venc_h265_build_reason_name (BErr.Code),
                (unsigned)BErr.Detail);
      Test (Name, 0, Why);
      *Ok = 0;
      continue;
    }
    /* 两层入口的输入：字段按同一帧的 venc_h265_build 入参与库算出的参数集长度、POC 填，只多一项 Roi。 */
    memset (&Frame, 0, sizeof (Frame));
    Frame.FrameType  = F->FrameType;
    Frame.Qp         = F->Qp;
    Frame.Layout     = &Layout[I];
    Frame.Ps         = &S->Ps;
    Frame.Poc        = (F->FrameType == VENC_H265_FRAME_IDR) ? 0u : S->Seq.Poc;
    Frame.RecnIndex  = S->Seq.RecnIndex;
    Frame.SrcLuma    = Enc.SrcLuma;
    Frame.SrcChroma  = Enc.SrcChroma;
    Frame.Recn[0]    = Enc.Recn[0];
    Frame.Recn[1]    = Enc.Recn[1];
    Frame.Thumb[0]   = Enc.Thumb[0];
    Frame.Thumb[1]   = Enc.Thumb[1];
    Frame.Cmv[0]     = Enc.Cmv[0];
    Frame.Cmv[1]     = Enc.Cmv[1];
    Frame.Stream     = Enc.Stream;
    Frame.StreamCap  = Enc.StreamCap;
    Frame.HeaderLen  = S->Out.HeaderLen;
    Frame.Roi        = &Roi;
    if (VphRoiTable265 (&S->Priv, &Frame, &Entries, &Addresses, Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      *Ok = 0;
      continue;
    }
    venc_h265_ps_regs (&S->Ps, &Regs);
    printf ("DUMP %s frame %u: %ux%u profile %u qp %u %s pattern %s stride %u; input %llu, stream %u, recn %llu, "
            "thumb %llu, cmv %llu byte(s)", SegInfo->Name, I, (unsigned)F->Width, (unsigned)F->Height,
            (unsigned)Seg.Profile, (unsigned)F->Qp, VpcPlanTypeName (F->FrameType),
            (Seg.Pattern == VPC_PATTERN_A) ? "A" : "B", (unsigned)Layout[I].StrideY,
            (unsigned long long)Layout[I].InputSize, (unsigned)P.StreamCap, (unsigned long long)Layout[I].RecnSize,
            (unsigned long long)Layout[I].ThumbSize, (unsigned long long)Layout[I].CmvSize);
    VphRoiPrintRoi (SegInfo, I);
    printf ("\n");
    printf ("DUMP %s frame %u: entries %u addresses %u, 0x3B4 0x%08X, 0x3B8 0x%08X\n", SegInfo->Name, I,
            (unsigned)Entries, (unsigned)Addresses, (unsigned)Regs.Sps, (unsigned)Regs.Pps);
    VphDumpEntries (SegInfo->Name, I, S->Priv.Entry, Entries);
    VphRoiPrintMems (SegInfo->Name, I, &Size);
    if (VphRoiCheckTable (&S->Priv, Entries, Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      *Ok = 0;
    } else {
      Test (Name, 1, "");
    }

    /* 序列状态按判定推进，与 -dump 的 HEVC 段相同。 */
    St.Status      = 1u;
    St.StreamBytes = 1u;
    St.WritePtr    = 0u;
    St.StreamCap   = P.StreamCap;
    if (venc_h265_finish (&St, &S->Out, &S->Seq, &FErr) != VENC_H265_FINISH_OK) {
      Info ("rdump: %s frame %u: the library rejected the state readings: %s", SegInfo->Name, (unsigned)I,
            venc_h265_finish_reason_name (FErr.Code));
      *Ok = 0;
    }
  }
  free (StreamCpu);
}

/*
 * 一整组 -rdump：四段依次出写表、块图与两块配置块，每帧一项 TEST rdump-<段名>-<帧号>。一次全写（不设 -regs、
 * -mem 一类的子开关）：本组只有对照一个用途，没有"不带写表的短输出"的读者。这一组不访问 GPU，不比对的段
 * （不开 ROI）也不在这里：不开 ROI 的写表由 -dump 打印。
 */
static void
VpRunRdump (void)
{
  uint32_t I;
  int      Ok = 1;

  memset (&g_vphState, 0, sizeof (g_vphState));
  memset (&g_vph265State, 0, sizeof (g_vph265State));
  memset (g_vphRoiBase, 0, sizeof (g_vphRoiBase));
  memset (g_vphRoiQp, 0, sizeof (g_vphRoiQp));
  memset (g_vphRoiMap, 0, sizeof (g_vphRoiMap));
  for (I = 0u; I < VPH_ROI_SEG_COUNT; I++) {
    const VPH_ROI_SEGMENT *SegInfo = &k_vphRoiSegments[I];

    if (SegInfo->Codec == VENC_ROI_CODEC_H264) {
      VphRoiRunH264 (SegInfo, &Ok);
    } else {
      VphRoiRunH265 (SegInfo, &Ok);
    }
  }
  if (Ok == 0) {
    Info ("rdump: the ROI segments above did not all build; the FAIL lines name the step and the reading");
  }
}

#endif /* VENCPROBE_ROI_H */
