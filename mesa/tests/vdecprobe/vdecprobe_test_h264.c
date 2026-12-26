/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_h264.c：H.264 组：生成器前 32 字节与防竞争、读回往返、参数集解析、片头/POC/DPB/DXVA、MF 向量、短片图样与打包
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunH264 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * 现在的用例覆盖码流生成与参数集解析：两种尺寸（176x144 与 1920x1080）生成的前 32 字节
 * 与手算的值逐字节相同；防竞争字节按 H.264 的规则插入；生成器往返自检（用本文件的读位器
 * 把 SPS、PPS、片头与全部 I_PCM 样本读回来，与图样比较，P 帧的 mb_skip_run 等于宏块数）；
 * 缓冲不够时返回 VPG_ERR_SMALL 且给出需要的长度。参数集解析（vdecprobe_h264.h）覆盖
 * NAL 切分、去防竞争字节、指数哥伦布读、SPS（VUI 跳过、帧裁剪、缩放表）与 PPS（8x8
 * 变换与缩放表）：解析生成器的两种尺寸输出，并解析手写的 Main 与 High 参数集各一段；
 * 另有水平裁剪与 PPS 回退规则集 B 的直接用例。片头、POC、DPB 与 DXVA 填写（同一文件的
 * 第二部分）覆盖生成的关键帧与 P 帧的逐字段手算、B 片与 MMCO、参考场对、非参考场对、
 * 单场参考，以及 POC 类型 0 与 1 的最小流；按 DXVA 约定把一帧的片排成这一帧的码流缓冲
 * （VphPackPicture）用四段 MF 向量逐帧核对长度、位置与内容。MF 向量的源图样与按宏块比对
 * （VpgVecLuma、VpgVecLumaDiff）按定义手算取值，并用系统解码器解不出码流时的整帧输出核对。
 * 短片与测试页的显示图样（VpgClipLuma）核对与旧 -mp4 公式逐点相同，并做防闪烁统计：1280x720 与
 * 640x360 各 300 帧加循环一帧，逐像素数相邻两帧的变化与任意 1 秒内的大面积变化次数。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_vectors.h"

/* ---- 手算的前 32 字节 ------------------------------------------------------------------------------------------- */

/*
 * 176x144：SPS 的 RBSP 是 42 00 28 DA 0B 13 90（结束后 PPS 从第 12 字节起）；
 * PPS 的 RBSP 是 CE 3C 80；IDR 片头 16 位为 B8 4A，mb_type 25 占 9 位、再补 7 个对齐位，
 * 得 0D 00。第一个 I_PCM 亮度样本是 0、第二个是 1，前面已经有两个 0x00（对齐位与第一个
 * 样本），所以在第二个样本 01 之前插入 03。
 */
static const uint8_t k_first32_176[32] = {
  0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0x00, 0x28,
  0xDA, 0x0B, 0x13, 0x90, 0x00, 0x00, 0x00, 0x01,
  0x68, 0xCE, 0x3C, 0x80, 0x00, 0x00, 0x00, 0x01,
  0x65, 0xB8, 0x4A, 0x0D, 0x00, 0x00, 0x03, 0x01,
};

/*
 * 1920x1080：宽 120 个宏块、编码高 68 个宏块（1088 行），SPS 末尾裁剪低 4 个单位（8 行）。
 * SPS 的 RBSP 是 0x42 0x00 0x28 0xDA 0x01 0xE0 0x08 0x9F 0x95；PPS 与片头同 176x144。片数据从第 31 字节
 * 开始，第一个亮度样本 0 落在前 32 字节之内。
 */
static const uint8_t k_first32_1080[32] = {
  0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0x00, 0x28,
  0xDA, 0x01, 0xE0, 0x08, 0x9F, 0x95, 0x00, 0x00,
  0x00, 0x01, 0x68, 0xCE, 0x3C, 0x80, 0x00, 0x00,
  0x00, 0x01, 0x65, 0xB8, 0x4A, 0x0D, 0x00, 0x00,
};

static void
TestFirstBytes (const char *Name, uint32_t Width, uint32_t Height, const uint8_t *Want)
{
  VPG_SEQ Seq;
  uint8_t *Buf = NULL;
  size_t Need = 0;
  size_t Len = 0;
  unsigned I;
  int Ok = 1;

  g_why[0] = '\0';
  if (VpgSeqInit (&Seq, Width, Height) != VPG_OK) {
    Why ("VpgSeqInit(%u, %u) failed", (unsigned)Width, (unsigned)Height);
    Expect (Name, 0);
    return;
  }
  VpgBuildKeyframe (&Seq, NULL, 0, &Need);
  Buf = (uint8_t *)malloc (Need);
  if (Buf == NULL) {
    Why ("malloc(%u) failed", (unsigned)Need);
    Expect (Name, 0);
    return;
  }
  if (VpgBuildKeyframe (&Seq, Buf, Need, &Len) != VPG_OK) {
    Why ("generation of %ux%u failed", (unsigned)Width, (unsigned)Height);
    Ok = 0;
  } else if (Len != Need) {
    Why ("length %u != measured %u", (unsigned)Len, (unsigned)Need);
    Ok = 0;
  }
  for (I = 0; (Ok != 0) && (I < 32u); I++) {
    if (Buf[I] != Want[I]) {
      Why ("byte %u is 0x%02X, expected 0x%02X", I, (unsigned)Buf[I], (unsigned)Want[I]);
      Ok = 0;
    }
  }
  free (Buf);
  Expect (Name, Ok);
}

/* ---- 防竞争字节 ------------------------------------------------------------------------------------------------- */

static void
TestEscape (void)
{
  VPG_WRITER W;
  uint8_t Buf[64];
  static const uint8_t In[10] = { 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06 };
  static const uint8_t Want[17] = {
    0x00, 0x00, 0x00, 0x01, 0x41,             /* 起始码与 NAL 头 */
    0x00, 0x00, 0x03, 0x00, 0x00, 0x03,       /* 四个 0x00 之后是 01、02 */
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
  };
  unsigned I;
  int Ok = 1;

  g_why[0] = '\0';
  VpgInit (&W, Buf, sizeof (Buf));
  VpgBeginNal (&W, 0x41u);
  for (I = 0; I < sizeof (In) / sizeof (In[0]); I++) {
    VpgPutBits (&W, In[I], 8);
  }
  VpgEndNal (&W);
  if (W.Len != sizeof (Want)) {
    Why ("escaped length %u, expected %u", (unsigned)W.Len, (unsigned)sizeof (Want));
    Ok = 0;
  }
  for (I = 0; (Ok != 0) && (I < sizeof (Want)); I++) {
    if (Buf[I] != Want[I]) {
      Why ("escaped byte %u is 0x%02X, expected 0x%02X", I, (unsigned)Buf[I], (unsigned)Want[I]);
      Ok = 0;
    }
  }
  Expect ("gen-escape", Ok);
}

/* ---- 读回 ------------------------------------------------------------------------------------------------------- */

typedef struct {
  const uint8_t *Data;
  size_t         Bytes;
  size_t         BitPos;
  int            Err;
} RB;

static uint32_t
RbBits (RB *R, unsigned Count)
{
  uint32_t Value = 0;
  unsigned I;

  if (R->Err != 0) {
    return 0;
  }
  if ((R->BitPos + Count) > (R->Bytes * 8u)) {
    R->Err = 1;
    return 0;
  }
  for (I = 0; I < Count; I++) {
    size_t Pos = R->BitPos + I;
    Value = (Value << 1) | ((uint32_t)((R->Data[Pos >> 3] >> (7u - (unsigned)(Pos & 7u))) & 1u));
  }
  R->BitPos += Count;
  return Value;
}

static uint32_t
RbUe (RB *R)
{
  unsigned Zeros = 0;

  while ((R->Err == 0) && (RbBits (R, 1) == 0)) {
    Zeros++;
    if (Zeros > 31u) {
      R->Err = 1;
      return 0;
    }
  }
  if (R->Err != 0) {
    return 0;
  }
  return ((1u << Zeros) - 1u) + RbBits (R, Zeros);
}

static int32_t
RbSe (RB *R)
{
  uint32_t Code = RbUe (R);

  if ((Code & 1u) != 0) {
    return (int32_t)((Code + 1u) >> 1);
  }
  return -(int32_t)(Code >> 1);
}

static int
RbTrailingOk (RB *R)
{
  if (RbBits (R, 1) != 1u) {
    return 0;
  }
  while (R->BitPos < (R->Bytes * 8u)) {
    if (RbBits (R, 1) != 0u) {
      return 0;
    }
  }
  return (R->Err == 0);
}

/* 四字节起始码 00 00 00 01。片数据按规则插入了 03，因此这个四字节串只出现在 NAL 之间。 */
static int
FindStart (const uint8_t *Data, size_t Bytes, size_t From, size_t *At)
{
  size_t I;

  if (Bytes < VPG_START_CODE_BYTES) {
    return 0;
  }
  for (I = From; I <= Bytes - VPG_START_CODE_BYTES; I++) {
    if ((Data[I] == 0u) && (Data[I + 1] == 0u) && (Data[I + 2] == 0u) && (Data[I + 3] == 1u)) {
      *At = I;
      return 1;
    }
  }
  return 0;
}

static size_t
Unescape (const uint8_t *Src, size_t Bytes, uint8_t *Dst)
{
  size_t I;
  size_t Out = 0;
  unsigned Zeros = 0;

  for (I = 0; I < Bytes; I++) {
    uint8_t B = Src[I];

    if ((Zeros >= 2u) && (B == 0x03u)) {
      Zeros = 0;
      continue;
    }
    Dst[Out++] = B;
    if (B == 0u) {
      Zeros++;
    } else {
      Zeros = 0;
    }
  }
  return Out;
}

static int
ParseSps (RB *R, const VPG_SEQ *Seq)
{
  uint32_t Profile;
  uint32_t Constraint;
  uint32_t Level;
  uint32_t Id;
  uint32_t Log2;
  uint32_t PocType;
  uint32_t MaxRef;
  uint32_t Gaps;
  uint32_t MbWidth;
  uint32_t MbHeight;
  uint32_t FrameMbsOnly;
  uint32_t Direct8x8;
  uint32_t Crop;
  uint32_t Left = 0;
  uint32_t Right = 0;
  uint32_t Top = 0;
  uint32_t Bottom = 0;
  uint32_t Vui;

  Profile        = RbBits (R, 8);
  Constraint     = RbBits (R, 8);
  Level          = RbBits (R, 8);
  Id             = RbUe (R);
  Log2           = RbUe (R);
  PocType        = RbUe (R);
  MaxRef         = RbUe (R);
  Gaps           = RbBits (R, 1);
  MbWidth        = RbUe (R) + 1u;
  MbHeight       = RbUe (R) + 1u;
  FrameMbsOnly   = RbBits (R, 1);
  Direct8x8      = RbBits (R, 1);
  Crop           = RbBits (R, 1);
  if (Crop != 0u) {
    Left   = RbUe (R);
    Right  = RbUe (R);
    Top    = RbUe (R);
    Bottom = RbUe (R);
  }
  Vui = RbBits (R, 1);
  if (R->Err != 0) {
    Why ("SPS bits ended early");
    return 0;
  }
  if ((Profile != 66u) || (Constraint != 0u) || (Level != 40u) || (Id != 0u) || (Log2 != 0u) ||
      (PocType != 2u) || (MaxRef != 1u) || (Gaps != 0u) || (MbWidth != Seq->MbWidth) ||
      (MbHeight != Seq->MbHeight) || (FrameMbsOnly != 1u) || (Direct8x8 != 1u) ||
      (Crop != ((Seq->CropBottomOffset != 0u) ? 1u : 0u)) || (Left != 0u) || (Right != 0u) ||
      (Top != 0u) || (Bottom != Seq->CropBottomOffset) || (Vui != 0u)) {
    Why ("SPS profile=%u level=%u log2=%u poc=%u refs=%u mb=%ux%u crop=%u bottom=%u vui=%u frame_mbs_only=%u",
         (unsigned)Profile, (unsigned)Level, (unsigned)Log2, (unsigned)PocType, (unsigned)MaxRef,
         (unsigned)MbWidth, (unsigned)MbHeight, (unsigned)Crop, (unsigned)Bottom, (unsigned)Vui,
         (unsigned)FrameMbsOnly);
    return 0;
  }
  if (RbTrailingOk (R) == 0) {
    Why ("SPS trailing bits are not a stop bit followed by zeros");
    return 0;
  }
  return 1;
}

static int
ParsePps (RB *R)
{
  uint32_t Id;
  uint32_t SpsId;
  uint32_t Entropy;
  uint32_t BottomPresent;
  uint32_t Groups;
  uint32_t L0;
  uint32_t L1;
  uint32_t Weighted;
  uint32_t WeightedBi;
  int32_t Qp;
  int32_t Qs;
  int32_t ChromaQp;
  uint32_t DeblockPresent;
  uint32_t Constrained;
  uint32_t Redundant;

  Id              = RbUe (R);
  SpsId           = RbUe (R);
  Entropy         = RbBits (R, 1);
  BottomPresent   = RbBits (R, 1);
  Groups          = RbUe (R);
  L0              = RbUe (R);
  L1              = RbUe (R);
  Weighted        = RbBits (R, 1);
  WeightedBi      = RbBits (R, 2);
  Qp              = RbSe (R);
  Qs              = RbSe (R);
  ChromaQp        = RbSe (R);
  DeblockPresent  = RbBits (R, 1);
  Constrained     = RbBits (R, 1);
  Redundant       = RbBits (R, 1);
  if (R->Err != 0) {
    Why ("PPS bits ended early");
    return 0;
  }
  if ((Id != 0u) || (SpsId != 0u) || (Entropy != 0u) || (BottomPresent != 0u) || (Groups != 0u) ||
      (L0 != 0u) || (L1 != 0u) || (Weighted != 0u) || (WeightedBi != 0u) || (Qp != 0) || (Qs != 0) ||
      (ChromaQp != 0) || (DeblockPresent != 1u) || (Constrained != 0u) || (Redundant != 0u)) {
    Why ("PPS entropy=%u deblock_present=%u qp=%d/%d/%d", (unsigned)Entropy,
         (unsigned)DeblockPresent, (int)Qp, (int)Qs, (int)ChromaQp);
    return 0;
  }
  if (RbTrailingOk (R) == 0) {
    Why ("PPS trailing bits are not a stop bit followed by zeros");
    return 0;
  }
  return 1;
}

/* 读关键帧的全部 I_PCM 样本，逐字节与图样比较；P 帧只读片头与 mb_skip_run。 */
static int
ParseSlice (RB *R, const VPG_SEQ *Seq, int Skip)
{
  uint32_t FirstMb;
  uint32_t SliceType;
  uint32_t PpsId;
  uint32_t FrameNum;
  uint32_t Extra0 = 0;
  uint32_t Extra1 = 0;
  uint32_t Extra2 = 0;
  int32_t QpDelta;
  uint32_t Deblock;
  uint32_t Mb;
  int Ok;

  FirstMb    = RbUe (R);
  SliceType  = RbUe (R);
  PpsId      = RbUe (R);
  FrameNum   = RbBits (R, 4);
  if (Skip != 0) {
    Extra0 = RbBits (R, 1); /* num_ref_idx_active_override_flag */
    Extra1 = RbBits (R, 1); /* ref_pic_list_modification_flag_l0 */
    Extra2 = RbBits (R, 1); /* adaptive_ref_pic_marking_mode_flag */
  } else {
    Extra0 = RbUe (R);      /* idr_pic_id */
    Extra1 = RbBits (R, 1); /* no_output_of_prior_pics_flag */
    Extra2 = RbBits (R, 1); /* long_term_reference_flag */
  }
  QpDelta = RbSe (R);
  Deblock = RbUe (R);
  if (R->Err != 0) {
    Why ("slice header bits ended early");
    return 0;
  }
  if (Skip != 0) {
    Ok = (SliceType == 0u) && (FrameNum == 1u) && (FirstMb == 0u) && (PpsId == 0u) &&
         (Extra0 == 0u) && (Extra1 == 0u) && (Extra2 == 0u);
  } else {
    Ok = (SliceType == 2u) && (FrameNum == 0u) && (FirstMb == 0u) && (PpsId == 0u) &&
         (Extra0 == 0u) && (Extra1 == 0u) && (Extra2 == 0u);
  }
  if ((Ok == 0) || (QpDelta != 0) || (Deblock != 1u)) {
    Why ("slice type=%u frame_num=%u first_mb=%u pps=%u qp_delta=%d deblock=%u",
         (unsigned)SliceType, (unsigned)FrameNum, (unsigned)FirstMb, (unsigned)PpsId,
         (int)QpDelta, (unsigned)Deblock);
    return 0;
  }
  if (Skip != 0) {
    uint32_t Run = RbUe (R);
    if (Run != Seq->MbCount) {
      Why ("mb_skip_run=%u, expected %u", (unsigned)Run, (unsigned)Seq->MbCount);
      return 0;
    }
    return RbTrailingOk (R);
  }
  for (Mb = 0; Mb < Seq->MbCount; Mb++) {
    uint32_t MbType = RbUe (R);
    uint32_t MbX = Mb % Seq->MbWidth;
    uint32_t MbY = Mb / Seq->MbWidth;
    uint32_t X;
    uint32_t Y;

    if (MbType != 25u) {
      Why ("macroblock %u mb_type=%u, expected I_PCM 25", (unsigned)Mb, (unsigned)MbType);
      return 0;
    }
    while ((R->BitPos & 7u) != 0u) {
      if (RbBits (R, 1) != 0u) {
        Why ("macroblock %u pcm alignment bit is 1", (unsigned)Mb);
        return 0;
      }
    }
    for (Y = 0; Y < 16u; Y++) {
      for (X = 0; X < 16u; X++) {
        uint8_t Got = (uint8_t)RbBits (R, 8);
        uint8_t Want = VpgLumaSample (MbX * 16u + X, MbY * 16u + Y, 0u);
        if (Got != Want) {
          Why ("macroblock %u luma (%u,%u) is 0x%02X, expected 0x%02X", (unsigned)Mb, (unsigned)X,
               (unsigned)Y, (unsigned)Got, (unsigned)Want);
          return 0;
        }
      }
    }
    for (Y = 0; Y < 8u; Y++) {
      for (X = 0; X < 8u; X++) {
        uint8_t Got = (uint8_t)RbBits (R, 8);
        uint8_t Want = VpgChromaU (MbX * 8u + X, MbY * 8u + Y);
        if (Got != Want) {
          Why ("macroblock %u U (%u,%u) is 0x%02X, expected 0x%02X", (unsigned)Mb, (unsigned)X,
               (unsigned)Y, (unsigned)Got, (unsigned)Want);
          return 0;
        }
      }
    }
    for (Y = 0; Y < 8u; Y++) {
      for (X = 0; X < 8u; X++) {
        uint8_t Got = (uint8_t)RbBits (R, 8);
        uint8_t Want = VpgChromaV (MbX * 8u + X, MbY * 8u + Y);
        if (Got != Want) {
          Why ("macroblock %u V (%u,%u) is 0x%02X, expected 0x%02X", (unsigned)Mb, (unsigned)X,
               (unsigned)Y, (unsigned)Got, (unsigned)Want);
          return 0;
        }
      }
    }
  }
  if (RbTrailingOk (R) == 0) {
    Why ("slice trailing bits are not a stop bit followed by zeros");
    return 0;
  }
  return 1;
}

/* 逐 NAL 读回一段流，要求恰好三个 NAL：SPS、PPS、一个片。 */
static int
ParseStream (const uint8_t *Data, size_t Bytes, const VPG_SEQ *Seq, int Skip)
{
  uint8_t *Rbsp;
  size_t Pos = 0;
  int Index = 0;
  int Ok = 1;

  Rbsp = (uint8_t *)malloc (Bytes);
  if (Rbsp == NULL) {
    Why ("malloc(%u) failed for the round trip", (unsigned)Bytes);
    return 0;
  }
  while (Ok != 0) {
    size_t Start;
    size_t Next;
    uint8_t Header;
    uint8_t Type;
    size_t RbspBytes;
    RB R;

    if (FindStart (Data, Bytes, Pos, &Start) == 0) {
      break;
    }
    if (FindStart (Data, Bytes, Start + VPG_START_CODE_BYTES, &Next) == 0) {
      Next = Bytes;
    }
    Header = Data[Start + VPG_START_CODE_BYTES];
    Type = Header & 0x1Fu;
    if ((Header & 0x80u) != 0u) {
      Why ("forbidden_zero_bit is 1 in NAL %d", Index);
      Ok = 0;
      break;
    }
    RbspBytes = Unescape (Data + Start + VPG_START_CODE_BYTES + 1u,
                          Next - (Start + VPG_START_CODE_BYTES + 1u), Rbsp);
    R.Data   = Rbsp;
    R.Bytes  = RbspBytes;
    R.BitPos = 0;
    R.Err    = 0;
    if (Index == 0) {
      if (Type != 7u) {
        Why ("NAL 0 has type %u, expected SPS 7", (unsigned)Type);
        Ok = 0;
      } else {
        Ok = ParseSps (&R, Seq);
      }
    } else if (Index == 1) {
      if (Type != 8u) {
        Why ("NAL 1 has type %u, expected PPS 8", (unsigned)Type);
        Ok = 0;
      } else {
        Ok = ParsePps (&R);
      }
    } else if (Index == 2) {
      uint8_t WantType = (Skip != 0) ? 1u : 5u;
      if (Type != WantType) {
        Why ("NAL 2 has type %u, expected %u", (unsigned)Type, (unsigned)WantType);
        Ok = 0;
      } else {
        Ok = ParseSlice (&R, Seq, Skip);
      }
    } else {
      Why ("unexpected extra NAL %d of type %u", Index, (unsigned)Type);
      Ok = 0;
    }
    Index++;
    Pos = Next;
  }
  if ((Ok != 0) && (Index != 3)) {
    Why ("found %d NAL units, expected 3", Index);
    Ok = 0;
  }
  free (Rbsp);
  return Ok;
}

/* ---- 往返与边界 ------------------------------------------------------------------------------------------------- */

static void
TestRoundTrip (const char *Name, uint32_t Width, uint32_t Height)
{
  VPG_SEQ Seq;
  uint8_t *Key = NULL;
  uint8_t *Skip = NULL;
  size_t KeyNeed = 0;
  size_t SkipNeed = 0;
  size_t KeyLen = 0;
  size_t SkipLen = 0;
  int Ok = 1;

  g_why[0] = '\0';
  if (VpgSeqInit (&Seq, Width, Height) != VPG_OK) {
    Why ("VpgSeqInit(%u, %u) failed", (unsigned)Width, (unsigned)Height);
    Expect (Name, 0);
    return;
  }
  VpgBuildKeyframe (&Seq, NULL, 0, &KeyNeed);
  VpgBuildSkip (&Seq, NULL, 0, &SkipNeed);
  Key = (uint8_t *)malloc (KeyNeed);
  Skip = (uint8_t *)malloc (SkipNeed);
  if ((Key == NULL) || (Skip == NULL)) {
    Why ("malloc failed: key %u skip %u", (unsigned)KeyNeed, (unsigned)SkipNeed);
    Ok = 0;
  } else {
    if (VpgBuildKeyframe (&Seq, Key, KeyNeed, &KeyLen) != VPG_OK) {
      Why ("keyframe generation failed");
      Ok = 0;
    } else if (VpgBuildSkip (&Seq, Skip, SkipNeed, &SkipLen) != VPG_OK) {
      Why ("skip frame generation failed");
      Ok = 0;
    } else if ((KeyLen != KeyNeed) || (SkipLen != SkipNeed)) {
      Why ("lengths key %u/%u skip %u/%u", (unsigned)KeyLen, (unsigned)KeyNeed,
           (unsigned)SkipLen, (unsigned)SkipNeed);
      Ok = 0;
    } else if (ParseStream (Key, KeyLen, &Seq, 0) == 0) {
      Ok = 0;
    } else if (ParseStream (Skip, SkipLen, &Seq, 1) == 0) {
      Ok = 0;
    } else if (KeyLen <= SkipLen) {
      Why ("keyframe stream %u bytes is not larger than skip stream %u bytes", (unsigned)KeyLen,
           (unsigned)SkipLen);
      Ok = 0;
    }
  }
  free (Key);
  free (Skip);
  Expect (Name, Ok);
}

static void
TestSmallBuffer (void)
{
  VPG_SEQ Seq;
  uint8_t *Buf = NULL;
  size_t Need = 0;
  size_t Len = 0;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (VpgSeqInit (&Seq, 176u, 144u) != VPG_OK) {
    Why ("VpgSeqInit(176, 144) failed");
    Expect ("gen-small-buffer", 0);
    return;
  }
  VpgBuildKeyframe (&Seq, NULL, 0, &Need);
  Buf = (uint8_t *)malloc (Need);
  if (Buf == NULL) {
    Why ("malloc(%u) failed", (unsigned)Need);
    Expect ("gen-small-buffer", 0);
    return;
  }
  Rc = VpgBuildKeyframe (&Seq, Buf, Need - 1u, &Len);
  if ((Rc != VPG_ERR_SMALL) || (Len != Need)) {
    Why ("short buffer returned %d with length %u, expected %d and %u", Rc, (unsigned)Len,
         VPG_ERR_SMALL, (unsigned)Need);
    Ok = 0;
  }
  free (Buf);
  Expect ("gen-small-buffer", Ok);
}

static void
TestBadDimensions (void)
{
  VPG_SEQ Seq;
  int Ok;

  g_why[0] = '\0';
  Ok = (VpgSeqInit (&Seq, 100u, 144u) == VPG_ERR_DIM) &&
       (VpgSeqInit (&Seq, 176u, 145u) == VPG_ERR_DIM) &&
       (VpgSeqInit (&Seq, 176u, 144u) == VPG_OK);
  if (Ok == 0) {
    Why ("dimension checks accepted a width that is not a multiple of 16 or an odd height");
  }
  Expect ("gen-dimensions", Ok);
}

/* ---- 参数集解析 ------------------------------------------------------------------------------------------------- */

/*
 * 按 Annex B 逐个 NAL 处理：类型 7 解析进 Sps，类型 8 解析进 Pps，其余只记类型。
 * Types 最多记 8 个；Count 是实际 NAL 个数。失败时写 Why 并返回 0。
 */
static int
ParseTestStream (const uint8_t *Data, size_t Bytes, VPH_SPS *Sps, VPH_PPS *Pps,
                 unsigned *Count, uint8_t *Types)
{
  uint8_t *Rbsp;
  size_t Pos = 0;
  VPH_NAL Nal;
  unsigned N = 0;
  int Ok = 1;

  Rbsp = (uint8_t *)malloc (Bytes + 1u);
  if (Rbsp == NULL) {
    Why ("malloc(%u) failed for the RBSP buffer", (unsigned)Bytes);
    return 0;
  }
  while (Ok != 0) {
    uint8_t Header;
    uint8_t Type;
    size_t RbspBytes = 0;
    int Rc;

    if (VphNextNal (Data, Bytes, &Pos, &Nal) == 0) {
      break;
    }
    if (N >= 8u) {
      Why ("more than 8 NAL units");
      Ok = 0;
      break;
    }
    Header = Data[Nal.Header];
    Type   = Header & 0x1Fu;
    if ((Header & 0x80u) != 0u) {
      Why ("NAL %u has forbidden_zero_bit set", (unsigned)N);
      Ok = 0;
      break;
    }
    Types[N] = Type;
    Rc = VphUnescape (Data + Nal.Payload, Nal.End - Nal.Payload, Rbsp, Bytes + 1u, &RbspBytes);
    if (Rc != VPH_OK) {
      Why ("NAL %u unescape returned %d", (unsigned)N, Rc);
      Ok = 0;
      break;
    }
    if (Type == 7u) {
      VPH_BITS R;
      VphBitsInit (&R, Rbsp, RbspBytes);
      Rc = VphParseSps (&R, Sps);
      if (Rc != VPH_OK) {
        Why ("SPS parse returned %d at bit %u", Rc, (unsigned)R.BitPos);
        Ok = 0;
        break;
      }
    } else if (Type == 8u) {
      VPH_BITS R;
      VphBitsInit (&R, Rbsp, RbspBytes);
      Rc = VphParsePps (&R, Sps, Pps);
      if (Rc != VPH_OK) {
        Why ("PPS parse returned %d at bit %u", Rc, (unsigned)R.BitPos);
        Ok = 0;
        break;
      }
    }
    N++;
  }
  free (Rbsp);
  *Count = N;
  return Ok;
}

/* 一张缩放表的首、中、尾：4x4 取 [0]、[7]、[15]，8x8 取 [0]、[31]、[63]。 */
static int
ExpectListSamples (const char *Field, uint32_t Index, const uint8_t *List, unsigned Size,
                   uint8_t First, uint8_t Middle, uint8_t Last)
{
  unsigned Mid = (Size == 16u) ? 7u : 31u;

  if (List[0] != First) {
    Why ("%s[%u][0] is %u, expected %u", Field, (unsigned)Index, (unsigned)List[0],
         (unsigned)First);
    return 0;
  }
  if (List[Mid] != Middle) {
    Why ("%s[%u][%u] is %u, expected %u", Field, (unsigned)Index, Mid, (unsigned)List[Mid],
         (unsigned)Middle);
    return 0;
  }
  if (List[Size - 1u] != Last) {
    Why ("%s[%u][%u] is %u, expected %u", Field, (unsigned)Index, Size - 1u,
         (unsigned)List[Size - 1u], (unsigned)Last);
    return 0;
  }
  return 1;
}

/* 生成器两种尺寸的参数集。 */
static void
TestGenerated (const char *Name, uint32_t Width, uint32_t Height)
{
  VPG_SEQ Seq;
  uint8_t *Key = NULL;
  uint8_t *Skip = NULL;
  size_t KeyNeed = 0;
  size_t SkipNeed = 0;
  size_t KeyLen = 0;
  size_t SkipLen = 0;
  VPH_SPS SpsKey;
  VPH_SPS SpsSkip;
  VPH_PPS PpsKey;
  VPH_PPS PpsSkip;
  unsigned Count = 0;
  uint8_t Types[8];
  uint32_t CodedHeight;
  uint32_t CropBottom;
  uint32_t I;
  int Ok = 1;

  g_why[0] = '\0';
  if (VpgSeqInit (&Seq, Width, Height) != VPG_OK) {
    Why ("VpgSeqInit(%u, %u) failed", (unsigned)Width, (unsigned)Height);
    Expect (Name, 0);
    return;
  }
  VpgBuildKeyframe (&Seq, NULL, 0, &KeyNeed);
  VpgBuildSkip (&Seq, NULL, 0, &SkipNeed);
  Key  = (uint8_t *)malloc (KeyNeed);
  Skip = (uint8_t *)malloc (SkipNeed);
  if ((Key == NULL) || (Skip == NULL)) {
    Why ("malloc failed: key %u skip %u", (unsigned)KeyNeed, (unsigned)SkipNeed);
    free (Key);
    free (Skip);
    Expect (Name, 0);
    return;
  }
  if (VpgBuildKeyframe (&Seq, Key, KeyNeed, &KeyLen) != VPG_OK) {
    Why ("keyframe generation failed");
    Ok = 0;
  } else if (VpgBuildSkip (&Seq, Skip, SkipNeed, &SkipLen) != VPG_OK) {
    Why ("skip frame generation failed");
    Ok = 0;
  } else if ((KeyLen != KeyNeed) || (SkipLen != SkipNeed)) {
    Why ("lengths key %u/%u skip %u/%u", (unsigned)KeyLen, (unsigned)KeyNeed,
         (unsigned)SkipLen, (unsigned)SkipNeed);
    Ok = 0;
  }

  if (Ok != 0) {
    if (ParseTestStream (Key, KeyLen, &SpsKey, &PpsKey, &Count, Types) == 0) {
      Ok = 0;
    } else if ((Count != 3u) || (Types[0] != 7u) || (Types[1] != 8u) || (Types[2] != 5u)) {
      Why ("keyframe has %u NAL units of types %u/%u/%u, expected 3 of 7/8/5", (unsigned)Count,
           (unsigned)Types[0], (unsigned)Types[1], (unsigned)Types[2]);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    if (ParseTestStream (Skip, SkipLen, &SpsSkip, &PpsSkip, &Count, Types) == 0) {
      Ok = 0;
    } else if ((Count != 3u) || (Types[0] != 7u) || (Types[1] != 8u) || (Types[2] != 1u)) {
      Why ("skip frame has %u NAL units of types %u/%u/%u, expected 3 of 7/8/1", (unsigned)Count,
           (unsigned)Types[0], (unsigned)Types[1], (unsigned)Types[2]);
      Ok = 0;
    }
  }

  CodedHeight = (Height + 15u) & ~15u;
  CropBottom  = (CodedHeight - Height) / 2u;

  Ok = Ok && ExpectU32 ("SPS profile_idc", SpsKey.ProfileIdc, 66u);
  Ok = Ok && ExpectU32 ("SPS constraint flags", SpsKey.ConstraintFlags, 0u);
  Ok = Ok && ExpectU32 ("SPS level_idc", SpsKey.LevelIdc, 40u);
  Ok = Ok && ExpectU32 ("SPS seq_parameter_set_id", SpsKey.SpsId, 0u);
  Ok = Ok && ExpectU32 ("SPS chroma_format_idc", SpsKey.ChromaFormatIdc, 1u);
  Ok = Ok && ExpectU32 ("SPS bit_depth_luma_minus8", SpsKey.BitDepthLumaMinus8, 0u);
  Ok = Ok && ExpectU32 ("SPS bit_depth_chroma_minus8", SpsKey.BitDepthChromaMinus8, 0u);
  Ok = Ok && ExpectU32 ("SPS seq_scaling_matrix_present_flag", SpsKey.ScalingMatrixPresent, 0u);
  Ok = Ok && ExpectU32 ("SPS log2_max_frame_num_minus4", SpsKey.Log2MaxFrameNumMinus4, 0u);
  Ok = Ok && ExpectU32 ("SPS pic_order_cnt_type", SpsKey.PicOrderCntType, 2u);
  Ok = Ok && ExpectU32 ("SPS max_num_ref_frames", SpsKey.MaxNumRefFrames, 1u);
  Ok = Ok && ExpectU32 ("SPS gaps_in_frame_num_value_allowed_flag",
                        SpsKey.GapsInFrameNumValueAllowedFlag, 0u);
  Ok = Ok && ExpectU32 ("SPS pic_width_in_mbs_minus1",
                        SpsKey.PicWidthInMbs, Width / 16u);
  Ok = Ok && ExpectU32 ("SPS pic_height_in_map_units_minus1",
                        SpsKey.PicHeightInMapUnits, CodedHeight / 16u);
  Ok = Ok && ExpectU32 ("SPS frame_mbs_only_flag", SpsKey.FrameMbsOnlyFlag, 1u);
  Ok = Ok && ExpectU32 ("SPS mb_adaptive_frame_field_flag",
                        SpsKey.MbAdaptiveFrameFieldFlag, 0u);
  Ok = Ok && ExpectU32 ("SPS direct_8x8_inference_flag", SpsKey.Direct8x8InferenceFlag, 1u);
  Ok = Ok && ExpectU32 ("SPS frame_cropping_flag", SpsKey.FrameCroppingFlag,
                        (CropBottom != 0u) ? 1u : 0u);
  Ok = Ok && ExpectU32 ("SPS frame_crop_left_offset", SpsKey.FrameCropLeftOffset, 0u);
  Ok = Ok && ExpectU32 ("SPS frame_crop_right_offset", SpsKey.FrameCropRightOffset, 0u);
  Ok = Ok && ExpectU32 ("SPS frame_crop_top_offset", SpsKey.FrameCropTopOffset, 0u);
  Ok = Ok && ExpectU32 ("SPS frame_crop_bottom_offset", SpsKey.FrameCropBottomOffset, CropBottom);
  Ok = Ok && ExpectU32 ("SPS CropUnitX", SpsKey.CropUnitX, 2u);
  Ok = Ok && ExpectU32 ("SPS CropUnitY", SpsKey.CropUnitY, 2u);
  Ok = Ok && ExpectU32 ("SPS FrameHeightInMbs", SpsKey.FrameHeightInMbs, CodedHeight / 16u);
  Ok = Ok && ExpectU32 ("SPS cropped width", SpsKey.Width, Width);
  Ok = Ok && ExpectU32 ("SPS cropped height", SpsKey.Height, Height);
  Ok = Ok && ExpectU32 ("SPS vui_parameters_present_flag", SpsKey.VuiPresent, 0u);

  /* seq_scaling_matrix_present_flag 为 0，缩放表全是 Flat_4x4_16、Flat_8x8_16。 */
  for (I = 0; I < 6u; I++) {
    Ok = Ok && ExpectListSamples ("SPS 4x4", I, SpsKey.ScalingList4x4[I], 16u, 16u, 16u, 16u);
  }
  for (I = 0; I < 2u; I++) {
    Ok = Ok && ExpectListSamples ("SPS 8x8", I, SpsKey.ScalingList8x8[I], 64u, 16u, 16u, 16u);
  }

  Ok = Ok && ExpectU32 ("PPS pic_parameter_set_id", PpsKey.PpsId, 0u);
  Ok = Ok && ExpectU32 ("PPS seq_parameter_set_id", PpsKey.SpsId, 0u);
  Ok = Ok && ExpectU32 ("PPS entropy_coding_mode_flag", PpsKey.EntropyCodingModeFlag, 0u);
  Ok = Ok && ExpectU32 ("PPS bottom_field_pic_order_in_frame_present_flag",
                        PpsKey.BottomFieldPicOrderInFramePresentFlag, 0u);
  Ok = Ok && ExpectU32 ("PPS num_slice_groups_minus1", PpsKey.NumSliceGroupsMinus1, 0u);
  Ok = Ok && ExpectU32 ("PPS num_ref_idx_l0_default_active_minus1",
                        PpsKey.NumRefIdxL0DefaultActiveMinus1, 0u);
  Ok = Ok && ExpectU32 ("PPS num_ref_idx_l1_default_active_minus1",
                        PpsKey.NumRefIdxL1DefaultActiveMinus1, 0u);
  Ok = Ok && ExpectU32 ("PPS weighted_pred_flag", PpsKey.WeightedPredFlag, 0u);
  Ok = Ok && ExpectU32 ("PPS weighted_bipred_idc", PpsKey.WeightedBipredIdc, 0u);
  Ok = Ok && ExpectI32 ("PPS pic_init_qp_minus26", PpsKey.PicInitQpMinus26, 0);
  Ok = Ok && ExpectI32 ("PPS pic_init_qs_minus26", PpsKey.PicInitQsMinus26, 0);
  Ok = Ok && ExpectI32 ("PPS chroma_qp_index_offset", PpsKey.ChromaQpIndexOffset, 0);
  Ok = Ok && ExpectU32 ("PPS deblocking_filter_control_present_flag",
                        PpsKey.DeblockingFilterControlPresentFlag, 1u);
  Ok = Ok && ExpectU32 ("PPS constrained_intra_pred_flag", PpsKey.ConstrainedIntraPredFlag, 0u);
  Ok = Ok && ExpectU32 ("PPS redundant_pic_cnt_present_flag",
                        PpsKey.RedundantPicCntPresentFlag, 0u);
  Ok = Ok && ExpectU32 ("PPS transform_8x8_mode_flag", PpsKey.Transform8x8ModeFlag, 0u);
  Ok = Ok && ExpectU32 ("PPS pic_scaling_matrix_present_flag",
                        PpsKey.PicScalingMatrixPresentFlag, 0u);
  Ok = Ok && ExpectI32 ("PPS second_chroma_qp_index_offset",
                        PpsKey.SecondChromaQpIndexOffset, 0);
  /* pic_scaling_matrix_present_flag 为 0，图像级表逐项等于 SPS 表（全 Flat）。 */
  for (I = 0; I < 6u; I++) {
    Ok = Ok && ExpectListSamples ("PPS 4x4", I, PpsKey.ScalingList4x4[I], 16u, 16u, 16u, 16u);
  }
  for (I = 0; I < 2u; I++) {
    Ok = Ok && ExpectListSamples ("PPS 8x8", I, PpsKey.ScalingList8x8[I], 64u, 16u, 16u, 16u);
  }

  free (Key);
  free (Skip);
  Expect (Name, Ok);
}

/* 指数哥伦布读：ue(0..7) 与 se(0,1,-1,2,-2,3,-3) 的码字拼成 8 字节。 */
static void
TestGolomb (void)
{
  static const uint8_t k_bits[] = { 0xA6, 0x42, 0x98, 0xE2, 0x29, 0x90, 0xA6, 0x38 };
  static const uint32_t k_ue[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };
  static const int32_t k_se[7] = { 0, 1, -1, 2, -2, 3, -3 };
  VPH_BITS R;
  uint32_t U[8];
  int32_t  S[7];
  unsigned I;
  int Ok = 1;

  g_why[0] = '\0';
  VphBitsInit (&R, k_bits, sizeof (k_bits));
  for (I = 0; I < 8u; I++) {
    U[I] = VphReadUe (&R);
  }
  for (I = 0; I < 7u; I++) {
    S[I] = VphReadSe (&R);
  }
  if (R.Err != VPH_OK) {
    Why ("exp-Golomb read returned %d at bit %u", R.Err, (unsigned)R.BitPos);
    Ok = 0;
  }
  for (I = 0; (Ok != 0) && (I < 8u); I++) {
    if (U[I] != k_ue[I]) {
      Why ("ue[%u] is %u, expected %u", (unsigned)I, (unsigned)U[I], (unsigned)k_ue[I]);
      Ok = 0;
    }
  }
  for (I = 0; (Ok != 0) && (I < 7u); I++) {
    if (S[I] != k_se[I]) {
      Why ("se[%u] is %d, expected %d", (unsigned)I, (int)S[I], (int)k_se[I]);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    static const uint8_t k_short[] = { 0x00 };
    VphBitsInit (&R, k_short, sizeof (k_short));
    (void)VphReadUe (&R);
    if (R.Err != VPH_ERR_TRUNC) {
      Why ("truncated ue(v) returned %d, expected %d", R.Err, VPH_ERR_TRUNC);
      Ok = 0;
    }
  }
  Expect ("h264-golomb", Ok);
}

/* NAL 切分：四字节与三字节起始码、NAL 头的位置、尾随零字节。 */
static void
TestStartCodes (void)
{
  static const uint8_t k_data[] = {
    0x00, 0x00, 0x00, 0x01, 0x09, 0xF0,
    0x00, 0x00, 0x01, 0x06, 0x05,
    0x00, 0x00,
  };
  VPH_NAL Nal;
  size_t Pos = 0;
  unsigned N = 0;
  int Ok = 1;

  g_why[0] = '\0';
  if (VphNextNal (k_data, sizeof (k_data), &Pos, &Nal) == 0) {
    Why ("first NAL was not found");
    Ok = 0;
  } else if ((Nal.StartCode != 0u) || (Nal.Header != 4u) || (Nal.Payload != 5u) || (Nal.End != 6u)) {
    Why ("first NAL is %u/%u/%u/%u, expected 0/4/5/6", (unsigned)Nal.StartCode,
         (unsigned)Nal.Header, (unsigned)Nal.Payload, (unsigned)Nal.End);
    Ok = 0;
  } else {
    N++;
  }
  if (Ok != 0) {
    if (VphNextNal (k_data, sizeof (k_data), &Pos, &Nal) == 0) {
      Why ("second NAL was not found");
      Ok = 0;
    } else if ((Nal.StartCode != 6u) || (Nal.Header != 9u) || (Nal.Payload != 10u) ||
               (Nal.End != sizeof (k_data))) {
      Why ("second NAL is %u/%u/%u/%u, expected 6/9/10/%u", (unsigned)Nal.StartCode,
           (unsigned)Nal.Header, (unsigned)Nal.Payload, (unsigned)Nal.End,
           (unsigned)sizeof (k_data));
      Ok = 0;
    } else {
      N++;
    }
  }
  if ((Ok != 0) && ((VphNextNal (k_data, sizeof (k_data), &Pos, &Nal) != 0) || (N != 2u))) {
    Why ("start code walk found %u NAL units, expected 2", (unsigned)N);
    Ok = 0;
  }
  Expect ("h264-startcode", Ok);
}

/* 去防竞争字节直接核对。 */static void
TestUnescape (void)
{
  static const uint8_t k_in[] = {
    0x00, 0x00, 0x03, 0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x02, 0x80,
  };
  static const uint8_t k_want[] = {
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x80,
  };
  uint8_t Out[sizeof (k_in)];
  size_t OutBytes = 0;
  unsigned I;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  Rc = VphUnescape (k_in, sizeof (k_in), Out, sizeof (Out), &OutBytes);
  if (Rc != VPH_OK) {
    Why ("unescape returned %d", Rc);
    Ok = 0;
  } else if (OutBytes != sizeof (k_want)) {
    Why ("unescaped length is %u, expected %u", (unsigned)OutBytes, (unsigned)sizeof (k_want));
    Ok = 0;
  }
  for (I = 0; (Ok != 0) && (I < sizeof (k_want)); I++) {
    if (Out[I] != k_want[I]) {
      Why ("unescaped byte %u is 0x%02X, expected 0x%02X", I, (unsigned)Out[I], (unsigned)k_want[I]);
      Ok = 0;
    }
  }
  Expect ("h264-unescape", Ok);
}

/*
 * 手写的 Main 参数集：SPS 77 档、1280x720、POC 类型 0、VUI 带时序信息与码流限制、
 * 没有缩放表；PPS CABAC、2 个 L0 参考、带 8x8 变换开关的语法但不打开、第二色度 QP 偏置 0。
 */
static const uint8_t k_main_stream[] = {
  0x00, 0x00, 0x00, 0x01, 0x67, 0x4D, 0x00, 0x28, 0x5B, 0x60,
  0x28, 0x02, 0xDD, 0x80, 0xB5, 0x01, 0x01, 0x01, 0x40, 0x00,
  0x00, 0xFA, 0x40, 0x00, 0x3A, 0x98, 0x26, 0x68, 0x58, 0xB6,
  0x58, 0x00, 0x00, 0x00, 0x01, 0x68, 0xAA, 0xA3, 0xC3,
};

static void
TestMain (void)
{
  VPH_SPS Sps;
  VPH_PPS Pps;
  unsigned Count = 0;
  uint8_t Types[8];
  uint32_t I;
  int Ok = 1;

  g_why[0] = '\0';
  if (ParseTestStream (k_main_stream, sizeof (k_main_stream), &Sps, &Pps, &Count, Types) == 0) {
    Expect ("h264-main", 0);
    return;
  }
  Ok = Ok && ExpectU32 ("Main SPS profile_idc", Sps.ProfileIdc, 77u);
  Ok = Ok && ExpectU32 ("Main SPS constraint flags", Sps.ConstraintFlags, 0u);
  Ok = Ok && ExpectU32 ("Main SPS level_idc", Sps.LevelIdc, 40u);
  Ok = Ok && ExpectU32 ("Main SPS seq_parameter_set_id", Sps.SpsId, 1u);
  Ok = Ok && ExpectU32 ("Main SPS chroma_format_idc", Sps.ChromaFormatIdc, 1u);
  Ok = Ok && ExpectU32 ("Main SPS seq_scaling_matrix_present_flag", Sps.ScalingMatrixPresent, 0u);
  Ok = Ok && ExpectU32 ("Main SPS log2_max_frame_num_minus4", Sps.Log2MaxFrameNumMinus4, 0u);
  Ok = Ok && ExpectU32 ("Main SPS pic_order_cnt_type", Sps.PicOrderCntType, 0u);
  Ok = Ok && ExpectU32 ("Main SPS log2_max_pic_order_cnt_lsb_minus4",
                        Sps.Log2MaxPicOrderCntLsbMinus4, 2u);
  Ok = Ok && ExpectU32 ("Main SPS max_num_ref_frames", Sps.MaxNumRefFrames, 2u);
  Ok = Ok && ExpectU32 ("Main SPS pic_width_in_mbs_minus1", Sps.PicWidthInMbs, 80u);
  Ok = Ok && ExpectU32 ("Main SPS pic_height_in_map_units_minus1", Sps.PicHeightInMapUnits, 45u);
  Ok = Ok && ExpectU32 ("Main SPS frame_mbs_only_flag", Sps.FrameMbsOnlyFlag, 1u);
  Ok = Ok && ExpectU32 ("Main SPS direct_8x8_inference_flag", Sps.Direct8x8InferenceFlag, 1u);
  Ok = Ok && ExpectU32 ("Main SPS frame_cropping_flag", Sps.FrameCroppingFlag, 0u);
  Ok = Ok && ExpectU32 ("Main SPS CropUnitX", Sps.CropUnitX, 2u);
  Ok = Ok && ExpectU32 ("Main SPS CropUnitY", Sps.CropUnitY, 2u);
  Ok = Ok && ExpectU32 ("Main SPS FrameHeightInMbs", Sps.FrameHeightInMbs, 45u);
  Ok = Ok && ExpectU32 ("Main SPS cropped width", Sps.Width, 1280u);
  Ok = Ok && ExpectU32 ("Main SPS cropped height", Sps.Height, 720u);
  Ok = Ok && ExpectU32 ("Main SPS vui_parameters_present_flag", Sps.VuiPresent, 1u);
  /* Main 档没有缩放矩阵语法，全表按 Flat_4x4_16、Flat_8x8_16 推断。 */
  for (I = 0; I < 6u; I++) {
    Ok = Ok && ExpectListSamples ("Main SPS 4x4", I, Sps.ScalingList4x4[I], 16u, 16u, 16u, 16u);
  }
  for (I = 0; I < 2u; I++) {
    Ok = Ok && ExpectListSamples ("Main SPS 8x8", I, Sps.ScalingList8x8[I], 64u, 16u, 16u, 16u);
  }

  Ok = Ok && ExpectU32 ("Main PPS pic_parameter_set_id", Pps.PpsId, 0u);
  Ok = Ok && ExpectU32 ("Main PPS seq_parameter_set_id", Pps.SpsId, 1u);
  Ok = Ok && ExpectU32 ("Main PPS entropy_coding_mode_flag", Pps.EntropyCodingModeFlag, 1u);
  Ok = Ok && ExpectU32 ("Main PPS num_ref_idx_l0_default_active_minus1",
                        Pps.NumRefIdxL0DefaultActiveMinus1, 1u);
  Ok = Ok && ExpectU32 ("Main PPS weighted_pred_flag", Pps.WeightedPredFlag, 0u);
  Ok = Ok && ExpectU32 ("Main PPS weighted_bipred_idc", Pps.WeightedBipredIdc, 0u);
  Ok = Ok && ExpectI32 ("Main PPS pic_init_qp_minus26", Pps.PicInitQpMinus26, 0);
  Ok = Ok && ExpectU32 ("Main PPS deblocking_filter_control_present_flag",
                        Pps.DeblockingFilterControlPresentFlag, 1u);
  Ok = Ok && ExpectU32 ("Main PPS transform_8x8_mode_flag", Pps.Transform8x8ModeFlag, 0u);
  Ok = Ok && ExpectU32 ("Main PPS pic_scaling_matrix_present_flag",
                        Pps.PicScalingMatrixPresentFlag, 0u);
  Ok = Ok && ExpectI32 ("Main PPS second_chroma_qp_index_offset",
                        Pps.SecondChromaQpIndexOffset, 0);
  /* pic_scaling_matrix_present_flag 为 0，图像级表逐项等于 SPS 表（全 Flat）。 */
  for (I = 0; I < 6u; I++) {
    Ok = Ok && ExpectListSamples ("Main PPS 4x4", I, Pps.ScalingList4x4[I], 16u, 16u, 16u, 16u);
  }
  for (I = 0; I < 2u; I++) {
    Ok = Ok && ExpectListSamples ("Main PPS 8x8", I, Pps.ScalingList8x8[I], 64u, 16u, 16u, 16u);
  }
  Expect ("h264-main", Ok);
}

/*
 * 手写的 High 参数集：SPS 100 档、4:2:0、1920x1080 场编码（frame_mbs_only_flag 0、
 * MBAFF 1，裁剪低 2 个单位即 8 行）、POC 类型 1、VUI 带 HRD 与码流限制、缩放表有写出
 * 也有回退；PPS CABAC、8x8 变换打开、缩放表 8 项、第二色度 QP 偏置 -2。
 */
static const uint8_t k_high_stream[] = {
  0x00, 0x00, 0x00, 0x01, 0x67, 0x64, 0x00, 0x33, 0xAD, 0x84,
  0x3F, 0xFF, 0xAB, 0xFF, 0xF8, 0x84, 0x3F, 0xFF, 0xFF, 0xFF,
  0xFF, 0xFF, 0xFF, 0xFF, 0x88, 0x85, 0xA1, 0x05, 0x01, 0xE0,
  0x11, 0x3F, 0x76, 0xB2, 0x28, 0x8C, 0x0C, 0xA0, 0x32, 0x40,
  0x66, 0x01, 0x95, 0xBD, 0xEF, 0x87, 0xE1, 0x10, 0x89, 0x4F,
  0x00, 0x00, 0x00, 0x01, 0x68, 0x27, 0x91, 0x62, 0x1D, 0x6D,
  0x2F, 0xFF, 0xF4, 0x31, 0xFF, 0xFC, 0x84, 0x3F, 0xFF, 0xFF,
  0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x8B,
};

static void
TestHigh (void)
{
  VPH_SPS Sps;
  VPH_PPS Pps;
  unsigned Count = 0;
  uint8_t Types[8];
  int Ok = 1;

  g_why[0] = '\0';
  if (ParseTestStream (k_high_stream, sizeof (k_high_stream), &Sps, &Pps, &Count, Types) == 0) {
    Expect ("h264-high", 0);
    return;
  }
  Ok = Ok && ExpectU32 ("High SPS profile_idc", Sps.ProfileIdc, 100u);
  Ok = Ok && ExpectU32 ("High SPS level_idc", Sps.LevelIdc, 51u);
  Ok = Ok && ExpectU32 ("High SPS seq_parameter_set_id", Sps.SpsId, 0u);
  Ok = Ok && ExpectU32 ("High SPS chroma_format_idc", Sps.ChromaFormatIdc, 1u);
  Ok = Ok && ExpectU32 ("High SPS separate_colour_plane_flag", Sps.SeparateColourPlaneFlag, 0u);
  Ok = Ok && ExpectU32 ("High SPS bit_depth_luma_minus8", Sps.BitDepthLumaMinus8, 0u);
  Ok = Ok && ExpectU32 ("High SPS qpprime_y_zero_transform_bypass_flag",
                        Sps.QpprimeYZeroTransformBypassFlag, 0u);
  Ok = Ok && ExpectU32 ("High SPS seq_scaling_matrix_present_flag", Sps.ScalingMatrixPresent, 1u);
  Ok = Ok && ExpectU32 ("High SPS log2_max_frame_num_minus4", Sps.Log2MaxFrameNumMinus4, 3u);
  Ok = Ok && ExpectU32 ("High SPS pic_order_cnt_type", Sps.PicOrderCntType, 1u);
  Ok = Ok && ExpectU32 ("High SPS delta_pic_order_always_zero_flag",
                        Sps.DeltaPicOrderAlwaysZeroFlag, 0u);
  Ok = Ok && ExpectI32 ("High SPS offset_for_non_ref_pic", Sps.OffsetForNonRefPic, -2);
  Ok = Ok && ExpectI32 ("High SPS offset_for_top_to_bottom_field",
                        Sps.OffsetForTopToBottomField, 0);
  Ok = Ok && ExpectU32 ("High SPS num_ref_frames_in_pic_order_cnt_cycle",
                        Sps.NumRefFramesInPicOrderCntCycle, 1u);
  Ok = Ok && ExpectI32 ("High SPS offset_for_ref_frame[0]", Sps.OffsetForRefFrame[0], 4);
  Ok = Ok && ExpectU32 ("High SPS max_num_ref_frames", Sps.MaxNumRefFrames, 4u);
  Ok = Ok && ExpectU32 ("High SPS pic_width_in_mbs_minus1", Sps.PicWidthInMbs, 120u);
  Ok = Ok && ExpectU32 ("High SPS pic_height_in_map_units_minus1",
                        Sps.PicHeightInMapUnits, 34u);
  Ok = Ok && ExpectU32 ("High SPS frame_mbs_only_flag", Sps.FrameMbsOnlyFlag, 0u);
  Ok = Ok && ExpectU32 ("High SPS mb_adaptive_frame_field_flag",
                        Sps.MbAdaptiveFrameFieldFlag, 1u);
  Ok = Ok && ExpectU32 ("High SPS direct_8x8_inference_flag", Sps.Direct8x8InferenceFlag, 1u);
  Ok = Ok && ExpectU32 ("High SPS frame_cropping_flag", Sps.FrameCroppingFlag, 1u);
  Ok = Ok && ExpectU32 ("High SPS frame_crop_bottom_offset", Sps.FrameCropBottomOffset, 2u);
  Ok = Ok && ExpectU32 ("High SPS CropUnitX", Sps.CropUnitX, 2u);
  Ok = Ok && ExpectU32 ("High SPS CropUnitY", Sps.CropUnitY, 4u);
  Ok = Ok && ExpectU32 ("High SPS FrameHeightInMbs", Sps.FrameHeightInMbs, 68u);
  Ok = Ok && ExpectU32 ("High SPS cropped width", Sps.Width, 1920u);
  Ok = Ok && ExpectU32 ("High SPS cropped height", Sps.Height, 1080u);
  Ok = Ok && ExpectU32 ("High SPS vui_parameters_present_flag", Sps.VuiPresent, 1u);
  /* SPS 有缩放矩阵：写出的表原样读入，没写出的表按回退规则集 A。 */
  Ok = Ok && ExpectListSamples ("High SPS 4x4", 0u, Sps.ScalingList4x4[0], 16u, 16u, 16u, 16u);
  Ok = Ok && ExpectListSamples ("High SPS 4x4", 1u, Sps.ScalingList4x4[1], 16u, 16u, 16u, 16u);
  Ok = Ok && ExpectListSamples ("High SPS 4x4", 2u, Sps.ScalingList4x4[2], 16u, 9u, 9u, 9u);
  Ok = Ok && ExpectListSamples ("High SPS 4x4", 3u, Sps.ScalingList4x4[3], 16u, 10u, 24u, 34u);
  Ok = Ok && ExpectListSamples ("High SPS 4x4", 4u, Sps.ScalingList4x4[4], 16u, 10u, 24u, 34u);
  Ok = Ok && ExpectListSamples ("High SPS 4x4", 5u, Sps.ScalingList4x4[5], 16u, 10u, 24u, 34u);
  Ok = Ok && ExpectListSamples ("High SPS 8x8", 0u, Sps.ScalingList8x8[0], 64u, 16u, 16u, 16u);
  Ok = Ok && ExpectListSamples ("High SPS 8x8", 1u, Sps.ScalingList8x8[1], 64u, 9u, 24u, 35u);

  Ok = Ok && ExpectU32 ("High PPS pic_parameter_set_id", Pps.PpsId, 3u);
  Ok = Ok && ExpectU32 ("High PPS seq_parameter_set_id", Pps.SpsId, 0u);
  Ok = Ok && ExpectU32 ("High PPS entropy_coding_mode_flag", Pps.EntropyCodingModeFlag, 1u);
  Ok = Ok && ExpectU32 ("High PPS bottom_field_pic_order_in_frame_present_flag",
                        Pps.BottomFieldPicOrderInFramePresentFlag, 1u);
  Ok = Ok && ExpectU32 ("High PPS num_ref_idx_l0_default_active_minus1",
                        Pps.NumRefIdxL0DefaultActiveMinus1, 3u);
  Ok = Ok && ExpectU32 ("High PPS num_ref_idx_l1_default_active_minus1",
                        Pps.NumRefIdxL1DefaultActiveMinus1, 1u);
  Ok = Ok && ExpectU32 ("High PPS weighted_pred_flag", Pps.WeightedPredFlag, 1u);
  Ok = Ok && ExpectU32 ("High PPS weighted_bipred_idc", Pps.WeightedBipredIdc, 2u);
  Ok = Ok && ExpectI32 ("High PPS pic_init_qp_minus26", Pps.PicInitQpMinus26, 2);
  Ok = Ok && ExpectI32 ("High PPS pic_init_qs_minus26", Pps.PicInitQsMinus26, -3);
  Ok = Ok && ExpectI32 ("High PPS chroma_qp_index_offset", Pps.ChromaQpIndexOffset, 1);
  Ok = Ok && ExpectU32 ("High PPS deblocking_filter_control_present_flag",
                        Pps.DeblockingFilterControlPresentFlag, 1u);
  Ok = Ok && ExpectU32 ("High PPS constrained_intra_pred_flag", Pps.ConstrainedIntraPredFlag, 1u);
  Ok = Ok && ExpectU32 ("High PPS transform_8x8_mode_flag", Pps.Transform8x8ModeFlag, 1u);
  Ok = Ok && ExpectU32 ("High PPS pic_scaling_matrix_present_flag",
                        Pps.PicScalingMatrixPresentFlag, 1u);
  Ok = Ok && ExpectI32 ("High PPS second_chroma_qp_index_offset",
                        Pps.SecondChromaQpIndexOffset, -2);
  /* PPS 有缩放矩阵：序号 0、3、6、7 取序列级表，其余取图像级前一项或前两项。 */
  Ok = Ok && ExpectListSamples ("High PPS 4x4", 0u, Pps.ScalingList4x4[0], 16u, 16u, 16u, 16u);
  Ok = Ok && ExpectListSamples ("High PPS 4x4", 1u, Pps.ScalingList4x4[1], 16u, 6u, 6u, 6u);
  Ok = Ok && ExpectListSamples ("High PPS 4x4", 2u, Pps.ScalingList4x4[2], 16u, 6u, 6u, 6u);
  Ok = Ok && ExpectListSamples ("High PPS 4x4", 3u, Pps.ScalingList4x4[3], 16u, 20u, 20u, 20u);
  Ok = Ok && ExpectListSamples ("High PPS 4x4", 4u, Pps.ScalingList4x4[4], 16u, 20u, 20u, 20u);
  Ok = Ok && ExpectListSamples ("High PPS 4x4", 5u, Pps.ScalingList4x4[5], 16u, 20u, 20u, 20u);
  Ok = Ok && ExpectListSamples ("High PPS 8x8", 0u, Pps.ScalingList8x8[0], 64u, 16u, 16u, 16u);
  Ok = Ok && ExpectListSamples ("High PPS 8x8", 1u, Pps.ScalingList8x8[1], 64u, 9u, 24u, 35u);
  Expect ("h264-high", Ok);
}

/* 手写的 Baseline SPS：左右与上下都有非 0 裁剪，亮度宽高要减去水平与垂直的裁剪量。 */
static const uint8_t k_crop_stream[] = {
  0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0x00, 0x28, 0xDA, 0x0B, 0x13, 0xDA, 0x4D,
};

static void
TestCropHorizontal (void)
{
  VPH_SPS Sps;
  VPH_PPS Pps;
  unsigned Count = 0;
  uint8_t Types[8];
  uint32_t I;
  int Ok = 1;

  g_why[0] = '\0';
  if (ParseTestStream (k_crop_stream, sizeof (k_crop_stream), &Sps, &Pps, &Count, Types) == 0) {
    Expect ("h264-crop-horizontal", 0);
    return;
  }
  Ok = Ok && ExpectU32 ("crop SPS profile_idc", Sps.ProfileIdc, 66u);
  Ok = Ok && ExpectU32 ("crop SPS pic_width_in_mbs_minus1", Sps.PicWidthInMbs, 11u);
  Ok = Ok && ExpectU32 ("crop SPS pic_height_in_map_units_minus1", Sps.PicHeightInMapUnits, 9u);
  Ok = Ok && ExpectU32 ("crop SPS frame_cropping_flag", Sps.FrameCroppingFlag, 1u);
  Ok = Ok && ExpectU32 ("crop SPS frame_crop_left_offset", Sps.FrameCropLeftOffset, 2u);
  Ok = Ok && ExpectU32 ("crop SPS frame_crop_right_offset", Sps.FrameCropRightOffset, 1u);
  Ok = Ok && ExpectU32 ("crop SPS frame_crop_top_offset", Sps.FrameCropTopOffset, 1u);
  Ok = Ok && ExpectU32 ("crop SPS frame_crop_bottom_offset", Sps.FrameCropBottomOffset, 2u);
  Ok = Ok && ExpectU32 ("crop SPS CropUnitX", Sps.CropUnitX, 2u);
  Ok = Ok && ExpectU32 ("crop SPS CropUnitY", Sps.CropUnitY, 2u);
  Ok = Ok && ExpectU32 ("crop SPS cropped width", Sps.Width, 170u);
  Ok = Ok && ExpectU32 ("crop SPS cropped height", Sps.Height, 138u);
  for (I = 0; I < 6u; I++) {
    Ok = Ok && ExpectListSamples ("crop SPS 4x4", I, Sps.ScalingList4x4[I], 16u, 16u, 16u, 16u);
  }
  for (I = 0; I < 2u; I++) {
    Ok = Ok && ExpectListSamples ("crop SPS 8x8", I, Sps.ScalingList8x8[I], 64u, 16u, 16u, 16u);
  }
  Expect ("h264-crop-horizontal", Ok);
}

/*
 * PPS 回退规则集 B 的直接单测：SPS 没有缩放矩阵时，序号 0、3、6、7 取缺省表；
 * 序号 1、2、4、5 取图像级前一项；4:4:4 的序号 8～11 取图像级前两项。
 */
static void
TestPpsFallback (void)
{
  VPH_SPS Sps;
  VPH_PPS Pps;
  uint32_t I;
  int Ok = 1;

  g_why[0] = '\0';
  memset (&Sps, 0, sizeof (Sps));
  memset (&Pps, 0, sizeof (Pps));
  Sps.ScalingMatrixPresent = 0;
  for (I = 0; I < 8u; I++) {
    VphPpsScalingFallback (&Sps, &Pps, I);
  }
  Ok = Ok && ExpectListSamples ("fallback 4x4", 0u, Pps.ScalingList4x4[0], 16u, 6u, 28u, 42u);
  Ok = Ok && ExpectListSamples ("fallback 4x4", 1u, Pps.ScalingList4x4[1], 16u, 6u, 28u, 42u);
  Ok = Ok && ExpectListSamples ("fallback 4x4", 2u, Pps.ScalingList4x4[2], 16u, 6u, 28u, 42u);
  Ok = Ok && ExpectListSamples ("fallback 4x4", 3u, Pps.ScalingList4x4[3], 16u, 10u, 24u, 34u);
  Ok = Ok && ExpectListSamples ("fallback 4x4", 4u, Pps.ScalingList4x4[4], 16u, 10u, 24u, 34u);
  Ok = Ok && ExpectListSamples ("fallback 4x4", 5u, Pps.ScalingList4x4[5], 16u, 10u, 24u, 34u);
  Ok = Ok && ExpectListSamples ("fallback 8x8", 0u, Pps.ScalingList8x8[0], 64u, 6u, 27u, 42u);
  Ok = Ok && ExpectListSamples ("fallback 8x8", 1u, Pps.ScalingList8x8[1], 64u, 9u, 24u, 35u);

  /* 4:4:4 的 8～11：前两项。此时 i=6 是 8x8[0]、i=7 是 8x8[1]。 */
  for (I = 8; I < 12u; I++) {
    VphPpsScalingFallback (&Sps, &Pps, I);
  }
  Ok = Ok && ExpectListSamples ("fallback 4:4:4 8x8", 2u, Pps.ScalingList8x8[2], 64u, 6u, 27u, 42u);
  Ok = Ok && ExpectListSamples ("fallback 4:4:4 8x8", 3u, Pps.ScalingList8x8[3], 64u, 9u, 24u, 35u);
  Ok = Ok && ExpectListSamples ("fallback 4:4:4 8x8", 4u, Pps.ScalingList8x8[4], 64u, 6u, 27u, 42u);
  Ok = Ok && ExpectListSamples ("fallback 4:4:4 8x8", 5u, Pps.ScalingList8x8[5], 64u, 9u, 24u, 35u);
  Expect ("h264-pps-fallback", Ok);
}

/* ---- 片头、POC、DPB 与 DXVA 结构 --------------------------------------------------------------------------------- */

/*
 * 按 Annex B 处理一段流：类型 7、8 解析进 Sps、Pps，类型 1～5 的片调 VphParseSliceHeader。
 * 参数集必须出现在片之前。Slices 的容量是 Cap；*Count 是本段的片数。
 */
int
ParsePictureStream (const uint8_t *Data, size_t Bytes, VPH_SPS *Sps, VPH_PPS *Pps,
                    VPH_SLICE *Slices, unsigned Cap, unsigned *Count)
{
  uint8_t *Rbsp;
  size_t Pos = 0;
  VPH_NAL Nal;
  unsigned N = 0;
  int Ok = 1;

  Rbsp = (uint8_t *)malloc (Bytes + 1u);
  if (Rbsp == NULL) {
    Why ("malloc(%u) failed for the RBSP buffer", (unsigned)Bytes);
    return 0;
  }
  while (Ok != 0) {
    uint8_t Header;
    uint8_t Type;
    size_t RbspBytes = 0;
    VPH_BITS R;
    int Rc;

    if (VphNextNal (Data, Bytes, &Pos, &Nal) == 0) {
      break;
    }
    Header = Data[Nal.Header];
    Type   = Header & 0x1Fu;
    if ((Header & 0x80u) != 0u) {
      Why ("NAL has forbidden_zero_bit set");
      Ok = 0;
      break;
    }
    Rc = VphUnescape (Data + Nal.Payload, Nal.End - Nal.Payload, Rbsp, Bytes + 1u, &RbspBytes);
    if (Rc != VPH_OK) {
      Why ("unescape returned %d", Rc);
      Ok = 0;
      break;
    }
    VphBitsInit (&R, Rbsp, RbspBytes);
    if (Type == 7u) {
      Rc = VphParseSps (&R, Sps);
    } else if (Type == 8u) {
      Rc = VphParsePps (&R, Sps, Pps);
    } else if ((Type >= 1u) && (Type <= 5u)) {
      if (N >= Cap) {
        Why ("more than %u slices", (unsigned)Cap);
        Ok = 0;
        break;
      }
      Rc = VphParseSliceHeader (&R, Sps, Pps, Header, (uint32_t)Nal.StartCode,
                                (uint32_t)(Nal.End - Nal.StartCode), &Slices[N]);
      if (Rc == VPH_OK) {
        N++;
      }
    } else {
      Rc = VPH_OK;
    }
    if (Rc != VPH_OK) {
      Why ("NAL type %u at byte %u returned %d at bit %u", (unsigned)Type, (unsigned)Nal.StartCode,
           Rc, (unsigned)R.BitPos);
      Ok = 0;
      break;
    }
  }
  free (Rbsp);
  *Count = N;
  return Ok;
}

/* 解析由 VPG_WRITER 写出的一个 NAL：起始码 4 字节、NAL 头 1 字节、其后是片数据。 */
static int
ParseBuiltSlice (const uint8_t *Nal, size_t Bytes, const VPH_SPS *Sps, const VPH_PPS *Pps,
                 VPH_SLICE *Slice)
{
  uint8_t Rbsp[512];
  size_t  RbspBytes = 0;
  VPH_BITS R;
  int Rc;

  if ((Bytes < 6u) || (Bytes > sizeof (Rbsp))) {
    Why ("built NAL length %u is out of range", (unsigned)Bytes);
    return 0;
  }
  Rc = VphUnescape (Nal + 5u, Bytes - 5u, Rbsp, sizeof (Rbsp), &RbspBytes);
  if (Rc != VPH_OK) {
    Why ("built NAL unescape returned %d", Rc);
    return 0;
  }
  VphBitsInit (&R, Rbsp, RbspBytes);
  return VphParseSliceHeader (&R, Sps, Pps, Nal[4], 0u, (uint32_t)Bytes, Slice);
}

/* 写一份测试用 SPS：只带本组用例需要的字段，参数集由 ParsePictureStream 读回。 */
static void
WriteTestSps (VPG_WRITER *W, uint32_t WidthMbs, uint32_t HeightMapUnits, uint32_t PocType,
              uint32_t Log2FrameNum, uint32_t Log2PocLsb, uint32_t DeltaAlwaysZero,
              int32_t OffsetNonRef, int32_t OffsetTopBottom, uint32_t NumCycle,
              int32_t OffsetRef, uint32_t FrameMbsOnly, uint32_t CropBottom, uint32_t MaxRef)
{
  uint32_t I;

  VpgBeginNal (W, 0x67u);
  VpgPutBits (W, 66u, 8); /* profile_idc：Baseline，走不到高档语法 */
  VpgPutBits (W, 0u, 8);
  VpgPutBits (W, 40u, 8);
  VpgPutUe (W, 0u);       /* seq_parameter_set_id */
  VpgPutUe (W, Log2FrameNum);
  VpgPutUe (W, PocType);
  if (PocType == 0u) {
    VpgPutUe (W, Log2PocLsb);
  } else if (PocType == 1u) {
    VpgPutBits (W, DeltaAlwaysZero, 1);
    VpgPutSe (W, OffsetNonRef);
    VpgPutSe (W, OffsetTopBottom);
    VpgPutUe (W, NumCycle);
    for (I = 0; I < NumCycle; I++) {
      VpgPutSe (W, OffsetRef);
    }
  }
  VpgPutUe (W, MaxRef);
  VpgPutBits (W, 0u, 1);  /* gaps_in_frame_num_value_allowed_flag */
  VpgPutUe (W, WidthMbs - 1u);
  VpgPutUe (W, HeightMapUnits - 1u);
  VpgPutBits (W, FrameMbsOnly, 1);
  if (FrameMbsOnly == 0u) {
    VpgPutBits (W, 0u, 1); /* mb_adaptive_frame_field_flag */
  }
  VpgPutBits (W, 1u, 1);  /* direct_8x8_inference_flag */
  if (CropBottom != 0u) {
    VpgPutBits (W, 1u, 1);
    VpgPutUe (W, 0u);
    VpgPutUe (W, 0u);
    VpgPutUe (W, 0u);
    VpgPutUe (W, CropBottom);
  } else {
    VpgPutBits (W, 0u, 1);
  }
  VpgPutBits (W, 0u, 1);  /* vui_parameters_present_flag */
  VpgTrailingBits (W);
  VpgEndNal (W);
}

/* 生成 SPS 与 PPS 并读回。Buf 的容量至少 512 字节。 */
int
BuildTestParams (uint8_t *Buf, size_t Cap, uint32_t WidthMbs, uint32_t HeightMapUnits,
                 uint32_t PocType, uint32_t Log2FrameNum, uint32_t Log2PocLsb,
                 uint32_t DeltaAlwaysZero, int32_t OffsetNonRef, int32_t OffsetTopBottom,
                 uint32_t NumCycle, int32_t OffsetRef, uint32_t FrameMbsOnly,
                 uint32_t CropBottom, uint32_t MaxRef, VPH_SPS *Sps, VPH_PPS *Pps)
{
  VPG_WRITER W;
  unsigned Count = 0;

  VpgInit (&W, Buf, Cap);
  WriteTestSps (&W, WidthMbs, HeightMapUnits, PocType, Log2FrameNum, Log2PocLsb,
                DeltaAlwaysZero, OffsetNonRef, OffsetTopBottom, NumCycle, OffsetRef,
                FrameMbsOnly, CropBottom, MaxRef);
  VpgWritePps (&W, NULL);
  if ((W.Overflow != 0) || (VpgEndNal (&W) != VPG_OK)) {
    Why ("test parameter sets do not fit in %u bytes", (unsigned)Cap);
    return 0;
  }
  return ParsePictureStream (Buf, W.Len, Sps, Pps, NULL, 0u, &Count);
}

/*
 * 写一个测试用片头。Header 是 NAL 头字节；其余字段按 SPS、PPS 的取值决定是否出现。
 * PocLsb 用于 POC 类型 0 与类型 2（类型 2 不读它）；Delta0、Delta1 用于 POC 类型 1，
 * 类型 0 只用 Delta1（delta_pic_order_cnt_bottom）。
 */
int
BuildTestSlice (uint8_t *Buf, size_t Cap, const VPH_SPS *Sps, const VPH_PPS *Pps,
                uint8_t Header, uint32_t SliceType, uint32_t FrameNum, uint32_t FieldPicFlag,
                uint32_t BottomFieldFlag, uint32_t IdrPicId, uint32_t PocLsb, int32_t Delta0,
                int32_t Delta1, VPH_SLICE *Slice)
{
  VPG_WRITER W;
  uint32_t Kind = VphSliceTypeKind (SliceType);
  uint32_t NalType = (uint32_t)(Header & 0x1Fu);
  uint32_t NalRefIdc = (uint32_t)((Header >> 5) & 3u);

  VpgInit (&W, Buf, Cap);
  VpgBeginNal (&W, Header);
  VpgPutUe (&W, 0u); /* first_mb_in_slice */
  VpgPutUe (&W, SliceType);
  VpgPutUe (&W, 0u); /* pic_parameter_set_id */
  VpgPutBits (&W, FrameNum, Sps->Log2MaxFrameNumMinus4 + 4u);
  if (Sps->FrameMbsOnlyFlag == 0u) {
    VpgPutBits (&W, FieldPicFlag, 1);
    if (FieldPicFlag != 0u) {
      VpgPutBits (&W, BottomFieldFlag, 1);
    }
  }
  if (NalType == 5u) {
    VpgPutUe (&W, IdrPicId);
  }
  if (Sps->PicOrderCntType == 0u) {
    VpgPutBits (&W, PocLsb, Sps->Log2MaxPicOrderCntLsbMinus4 + 4u);
    if ((Pps->BottomFieldPicOrderInFramePresentFlag != 0u) && (FieldPicFlag == 0u)) {
      VpgPutSe (&W, Delta1);
    }
  } else if ((Sps->PicOrderCntType == 1u) && (Sps->DeltaPicOrderAlwaysZeroFlag == 0u)) {
    VpgPutSe (&W, Delta0);
    if ((Pps->BottomFieldPicOrderInFramePresentFlag != 0u) && (FieldPicFlag == 0u)) {
      VpgPutSe (&W, Delta1);
    }
  }
  if (Kind == 1u) {
    VpgPutBits (&W, 1u, 1); /* direct_spatial_mv_pred_flag */
  }
  if ((Kind == 0u) || (Kind == 1u) || (Kind == 3u)) {
    VpgPutBits (&W, 0u, 1); /* num_ref_idx_active_override_flag */
    VpgPutBits (&W, 0u, 1); /* ref_pic_list_modification_flag_l0 */
    if (Kind == 1u) {
      VpgPutBits (&W, 0u, 1); /* ref_pic_list_modification_flag_l1 */
    }
  }
  if (NalType == 5u) {
    VpgPutBits (&W, 0u, 1); /* no_output_of_prior_pics_flag */
    VpgPutBits (&W, 0u, 1); /* long_term_reference_flag */
  } else if (NalRefIdc != 0u) {
    VpgPutBits (&W, 0u, 1); /* adaptive_ref_pic_marking_mode_flag */
  }
  VpgPutSe (&W, 0);  /* slice_qp_delta */
  VpgPutUe (&W, 1u); /* disable_deblocking_filter_idc */
  VpgTrailingBits (&W);
  if (VpgEndNal (&W) != VPG_OK) {
    Why ("test slice does not fit in %u bytes", (unsigned)Cap);
    return 0;
  }
  return ParseBuiltSlice (Buf, W.Len, Sps, Pps, Slice);
}

/* 内置生成器生成的 176x144 关键帧与 P 帧：片头字段、POC 类型 2、DPB 滑动窗口与三种 DXVA 结构。 */
static void
TestDxvaKeyP (void)
{
  VPG_SEQ Seq;
  uint8_t *Key = NULL;
  uint8_t *Skip = NULL;
  size_t KeyNeed = 0;
  size_t SkipNeed = 0;
  size_t KeyLen = 0;
  size_t SkipLen = 0;
  VPH_SPS SpsKey;
  VPH_SPS SpsSkip;
  VPH_PPS PpsKey;
  VPH_PPS PpsSkip;
  VPH_SLICE KeySlices[VPH_MAX_SLICES];
  VPH_SLICE PSlices[VPH_MAX_SLICES];
  unsigned KeyCount = 0;
  unsigned PCount = 0;
  VPH_DPB Dpb;
  DXVA_PicParams_H264 KeyParams;
  DXVA_PicParams_H264 PParams;
  DXVA_Qmatrix_H264 Qmatrix;
  DXVA_Slice_H264_Short KeyShort[VPH_MAX_SLICES];
  DXVA_Slice_H264_Short PShort[VPH_MAX_SLICES];
  int32_t Poc[2];
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (VpgSeqInit (&Seq, 176u, 144u) != VPG_OK) {
    Why ("VpgSeqInit(176, 144) failed");
    Expect ("h264-dxva-key-p", 0);
    return;
  }
  VpgBuildKeyframe (&Seq, NULL, 0, &KeyNeed);
  VpgBuildSkip (&Seq, NULL, 0, &SkipNeed);
  Key  = (uint8_t *)malloc (KeyNeed);
  Skip = (uint8_t *)malloc (SkipNeed);
  if ((Key == NULL) || (Skip == NULL)) {
    Why ("malloc failed: key %u skip %u", (unsigned)KeyNeed, (unsigned)SkipNeed);
    Expect ("h264-dxva-key-p", 0);
    free (Key);
    free (Skip);
    return;
  }
  VpgBuildKeyframe (&Seq, Key, KeyNeed, &KeyLen);
  VpgBuildSkip (&Seq, Skip, SkipNeed, &SkipLen);
  if (ParsePictureStream (Key, KeyLen, &SpsKey, &PpsKey, KeySlices, VPH_MAX_SLICES,
                          &KeyCount) == 0) {
    Ok = 0;
  } else if (ParsePictureStream (Skip, SkipLen, &SpsSkip, &PpsSkip, PSlices, VPH_MAX_SLICES,
                                 &PCount) == 0) {
    Ok = 0;
  } else if ((KeyCount != 1u) || (PCount != 1u)) {
    Why ("keyframe has %u slice(s), P frame has %u, expected 1 each", KeyCount, PCount);
    Ok = 0;
  }

  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("key slice first_mb_in_slice", KeySlices[0].FirstMbInSlice, 0u);
    Ok = Ok && ExpectU32 ("key slice slice_type", KeySlices[0].SliceType, 2u);
    Ok = Ok && ExpectU32 ("key slice pic_parameter_set_id", KeySlices[0].PpsId, 0u);
    Ok = Ok && ExpectU32 ("key slice frame_num", KeySlices[0].FrameNum, 0u);
    Ok = Ok && ExpectU32 ("key slice field_pic_flag", KeySlices[0].FieldPicFlag, 0u);
    Ok = Ok && ExpectU32 ("key slice idr_pic_id", KeySlices[0].IdrPicId, 0u);
    Ok = Ok && ExpectU32 ("key slice no_output_of_prior_pics_flag",
                          KeySlices[0].NoOutputOfPriorPicsFlag, 0u);
    Ok = Ok && ExpectU32 ("key slice long_term_reference_flag",
                          KeySlices[0].LongTermReferenceFlag, 0u);
    Ok = Ok && ExpectU32 ("key slice ref_pic_flag", KeySlices[0].RefPicFlag, 1u);
    Ok = Ok && ExpectI32 ("key slice slice_qp_delta", KeySlices[0].SliceQpDelta, 0);
    Ok = Ok && ExpectU32 ("key slice disable_deblocking_filter_idc",
                          KeySlices[0].DisableDeblockingFilterIdc, 1u);
    Ok = Ok && ExpectU32 ("key slice NAL offset", KeySlices[0].NalOffset, 20u);
    Ok = Ok && ExpectU32 ("key slice NAL bytes", KeySlices[0].NalBytes,
                          (uint32_t)(KeyLen - 20u));

    VphDpbInit (&Dpb);
    Rc = VphDecodePicture (&Dpb, &SpsKey, &PpsKey, KeySlices, KeyCount, 0u,
                           &KeyParams, &Qmatrix, KeyShort, Poc);
    if (Rc != VPH_OK) {
      Why ("VphDecodePicture(keyframe) returned %d", Rc);
      Ok = 0;
    } else {
      Ok = Ok && ExpectU32 ("key wFrameWidthInMbsMinus1", KeyParams.wFrameWidthInMbsMinus1, 10u);
      Ok = Ok && ExpectU32 ("key wFrameHeightInMbsMinus1", KeyParams.wFrameHeightInMbsMinus1, 8u);
      Ok = Ok && ExpectU32 ("key CurrPic.Index7Bits", KeyParams.CurrPic.Index7Bits, 0u);
      Ok = Ok && ExpectU32 ("key CurrPic.AssociatedFlag", KeyParams.CurrPic.AssociatedFlag, 0u);
      Ok = Ok && ExpectU32 ("key num_ref_frames", KeyParams.num_ref_frames, 1u);
      Ok = Ok && ExpectU32 ("key field_pic_flag", KeyParams.field_pic_flag, 0u);
      Ok = Ok && ExpectU32 ("key MbaffFrameFlag", KeyParams.MbaffFrameFlag, 0u);
      Ok = Ok && ExpectU32 ("key residual_colour_transform_flag",
                             KeyParams.residual_colour_transform_flag, 0u);
      Ok = Ok && ExpectU32 ("key sp_for_switch_flag", KeyParams.sp_for_switch_flag, 0u);
      Ok = Ok && ExpectU32 ("key chroma_format_idc", KeyParams.chroma_format_idc, 1u);
      Ok = Ok && ExpectU32 ("key RefPicFlag", KeyParams.RefPicFlag, 1u);
      Ok = Ok && ExpectU32 ("key constrained_intra_pred_flag",
                             KeyParams.constrained_intra_pred_flag, 0u);
      Ok = Ok && ExpectU32 ("key weighted_pred_flag", KeyParams.weighted_pred_flag, 0u);
      Ok = Ok && ExpectU32 ("key weighted_bipred_idc", KeyParams.weighted_bipred_idc, 0u);
      Ok = Ok && ExpectU32 ("key MbsConsecutiveFlag", KeyParams.MbsConsecutiveFlag, 1u);
      Ok = Ok && ExpectU32 ("key frame_mbs_only_flag", KeyParams.frame_mbs_only_flag, 1u);
      Ok = Ok && ExpectU32 ("key transform_8x8_mode_flag",
                             KeyParams.transform_8x8_mode_flag, 0u);
      Ok = Ok && ExpectU32 ("key MinLumaBipredSize8x8Flag",
                             KeyParams.MinLumaBipredSize8x8Flag, 1u);
      Ok = Ok && ExpectU32 ("key IntraPicFlag", KeyParams.IntraPicFlag, 1u);
      Ok = Ok && ExpectU32 ("key bit_depth_luma_minus8", KeyParams.bit_depth_luma_minus8, 0u);
      Ok = Ok && ExpectU32 ("key bit_depth_chroma_minus8", KeyParams.bit_depth_chroma_minus8, 0u);
      Ok = Ok && ExpectU32 ("key Reserved16Bits", KeyParams.Reserved16Bits, 3u);
      Ok = Ok && ExpectU32 ("key StatusReportFeedbackNumber",
                             KeyParams.StatusReportFeedbackNumber, 1u);
      Ok = Ok && ExpectI32 ("key CurrFieldOrderCnt[0]", KeyParams.CurrFieldOrderCnt[0], 0);
      Ok = Ok && ExpectI32 ("key CurrFieldOrderCnt[1]", KeyParams.CurrFieldOrderCnt[1], 0);
      Ok = Ok && ExpectU32 ("key RefFrameList[0].bPicEntry",
                             KeyParams.RefFrameList[0].bPicEntry, 0xFFu);
      Ok = Ok && ExpectU32 ("key FrameNumList[0]", KeyParams.FrameNumList[0], 0u);
      Ok = Ok && ExpectI32 ("key FieldOrderCntList[0][0]", KeyParams.FieldOrderCntList[0][0], 0);
      Ok = Ok && ExpectU32 ("key UsedForReferenceFlags", KeyParams.UsedForReferenceFlags, 0u);
      Ok = Ok && ExpectU32 ("key NonExistingFrameFlags", KeyParams.NonExistingFrameFlags, 0u);
      Ok = Ok && ExpectU32 ("key frame_num", KeyParams.frame_num, 0u);
      Ok = Ok && ExpectU32 ("key log2_max_frame_num_minus4",
                             KeyParams.log2_max_frame_num_minus4, 0u);
      Ok = Ok && ExpectU32 ("key pic_order_cnt_type", KeyParams.pic_order_cnt_type, 2u);
      Ok = Ok && ExpectU32 ("key log2_max_pic_order_cnt_lsb_minus4",
                             KeyParams.log2_max_pic_order_cnt_lsb_minus4, 0u);
      Ok = Ok && ExpectU32 ("key delta_pic_order_always_zero_flag",
                             KeyParams.delta_pic_order_always_zero_flag, 0u);
      Ok = Ok && ExpectU32 ("key direct_8x8_inference_flag",
                             KeyParams.direct_8x8_inference_flag, 1u);
      Ok = Ok && ExpectU32 ("key entropy_coding_mode_flag",
                             KeyParams.entropy_coding_mode_flag, 0u);
      Ok = Ok && ExpectU32 ("key pic_order_present_flag", KeyParams.pic_order_present_flag, 0u);
      Ok = Ok && ExpectU32 ("key num_slice_groups_minus1",
                             KeyParams.num_slice_groups_minus1, 0u);
      Ok = Ok && ExpectU32 ("key slice_group_map_type", KeyParams.slice_group_map_type, 0u);
      Ok = Ok && ExpectU32 ("key deblocking_filter_control_present_flag",
                             KeyParams.deblocking_filter_control_present_flag, 1u);
      Ok = Ok && ExpectU32 ("key redundant_pic_cnt_present_flag",
                             KeyParams.redundant_pic_cnt_present_flag, 0u);
      Ok = Ok && ExpectU32 ("key Reserved8BitsA", KeyParams.Reserved8BitsA, 0u);
      Ok = Ok && ExpectU32 ("key Reserved8BitsB", KeyParams.Reserved8BitsB, 0u);
      Ok = Ok && ExpectI32 ("key pic_init_qp_minus26", (int32_t)KeyParams.pic_init_qp_minus26, 0);
      Ok = Ok && ExpectI32 ("key pic_init_qs_minus26", (int32_t)KeyParams.pic_init_qs_minus26, 0);
      Ok = Ok && ExpectI32 ("key chroma_qp_index_offset",
                             (int32_t)KeyParams.chroma_qp_index_offset, 0);
      Ok = Ok && ExpectI32 ("key second_chroma_qp_index_offset",
                             (int32_t)KeyParams.second_chroma_qp_index_offset, 0);
      Ok = Ok && ExpectU32 ("key ContinuationFlag", KeyParams.ContinuationFlag, 1u);
      Ok = Ok && ExpectU32 ("key num_ref_idx_l0_active_minus1",
                             KeyParams.num_ref_idx_l0_active_minus1, 0u);
      Ok = Ok && ExpectU32 ("key num_ref_idx_l1_active_minus1",
                             KeyParams.num_ref_idx_l1_active_minus1, 0u);
      Ok = Ok && ExpectU32 ("key slice_group_change_rate_minus1",
                             KeyParams.slice_group_change_rate_minus1, 0u);
      Ok = Ok && ExpectU32 ("key BSNALunitDataLocation",
                             KeyShort[0].BSNALunitDataLocation, 20u);
      Ok = Ok && ExpectU32 ("key SliceBytesInBuffer", KeyShort[0].SliceBytesInBuffer,
                             (uint32_t)(KeyLen - 20u));
      Ok = Ok && ExpectU32 ("key wBadSliceChopping", KeyShort[0].wBadSliceChopping, 0u);
      Ok = Ok && ExpectU32 ("Qmatrix 4x4[0][0]", Qmatrix.bScalingLists4x4[0][0], 16u);
      Ok = Ok && ExpectU32 ("Qmatrix 4x4[0][15]", Qmatrix.bScalingLists4x4[0][15], 16u);
      Ok = Ok && ExpectU32 ("Qmatrix 4x4[1][0]", Qmatrix.bScalingLists4x4[1][0], 16u);
      Ok = Ok && ExpectU32 ("Qmatrix 4x4[3][0]", Qmatrix.bScalingLists4x4[3][0], 16u);
      Ok = Ok && ExpectU32 ("Qmatrix 4x4[3][15]", Qmatrix.bScalingLists4x4[3][15], 16u);
      Ok = Ok && ExpectU32 ("Qmatrix 8x8[0][0]", Qmatrix.bScalingLists8x8[0][0], 16u);
      Ok = Ok && ExpectU32 ("Qmatrix 8x8[0][63]", Qmatrix.bScalingLists8x8[0][63], 16u);
      Ok = Ok && ExpectU32 ("Qmatrix 8x8[1][0]", Qmatrix.bScalingLists8x8[1][0], 16u);
      Ok = Ok && ExpectU32 ("Qmatrix 8x8[1][63]", Qmatrix.bScalingLists8x8[1][63], 16u);
    }
  }

  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("p slice slice_type", PSlices[0].SliceType, 0u);
    Ok = Ok && ExpectU32 ("p slice frame_num", PSlices[0].FrameNum, 1u);
    Ok = Ok && ExpectU32 ("p slice field_pic_flag", PSlices[0].FieldPicFlag, 0u);
    Ok = Ok && ExpectU32 ("p slice ref_pic_flag", PSlices[0].RefPicFlag, 1u);
    Ok = Ok && ExpectU32 ("p slice num_ref_idx_active_override_flag result",
                          PSlices[0].NumRefIdxL0ActiveMinus1, 0u);
    Ok = Ok && ExpectU32 ("p slice ref_pic_list_modification_flag_l0",
                          PSlices[0].RefPicListModificationL0, 0u);
    Ok = Ok && ExpectU32 ("p slice adaptive_ref_pic_marking_mode_flag",
                          PSlices[0].AdaptiveRefPicMarkingModeFlag, 0u);
    Ok = Ok && ExpectU32 ("p slice NAL offset", PSlices[0].NalOffset, 20u);
    Ok = Ok && ExpectU32 ("p slice NAL bytes", PSlices[0].NalBytes,
                          (uint32_t)(SkipLen - 20u));

    Rc = VphDecodePicture (&Dpb, &SpsSkip, &PpsSkip, PSlices, PCount, 1u,
                           &PParams, &Qmatrix, PShort, Poc);
    if (Rc != VPH_OK) {
      Why ("VphDecodePicture(P frame) returned %d", Rc);
      Ok = 0;
    } else {
      Ok = Ok && ExpectU32 ("p CurrPic.Index7Bits", PParams.CurrPic.Index7Bits, 1u);
      Ok = Ok && ExpectU32 ("p CurrPic.AssociatedFlag", PParams.CurrPic.AssociatedFlag, 0u);
      Ok = Ok && ExpectU32 ("p RefPicFlag", PParams.RefPicFlag, 1u);
      Ok = Ok && ExpectU32 ("p IntraPicFlag", PParams.IntraPicFlag, 0u);
      Ok = Ok && ExpectU32 ("p StatusReportFeedbackNumber",
                             PParams.StatusReportFeedbackNumber, 2u);
      Ok = Ok && ExpectI32 ("p CurrFieldOrderCnt[0]", PParams.CurrFieldOrderCnt[0], 2);
      Ok = Ok && ExpectI32 ("p CurrFieldOrderCnt[1]", PParams.CurrFieldOrderCnt[1], 2);
      Ok = Ok && ExpectU32 ("p frame_num", PParams.frame_num, 1u);
      Ok = Ok && ExpectU32 ("p num_ref_idx_l0_active_minus1",
                             PParams.num_ref_idx_l0_active_minus1, 0u);
      Ok = Ok && ExpectU32 ("p num_ref_idx_l1_active_minus1",
                             PParams.num_ref_idx_l1_active_minus1, 0u);
      Ok = Ok && ExpectU32 ("p RefFrameList[0].Index7Bits",
                             PParams.RefFrameList[0].Index7Bits, 0u);
      Ok = Ok && ExpectU32 ("p RefFrameList[0].AssociatedFlag",
                             PParams.RefFrameList[0].AssociatedFlag, 0u);
      Ok = Ok && ExpectU32 ("p FrameNumList[0]", PParams.FrameNumList[0], 0u);
      Ok = Ok && ExpectI32 ("p FieldOrderCntList[0][0]", PParams.FieldOrderCntList[0][0], 0);
      Ok = Ok && ExpectI32 ("p FieldOrderCntList[0][1]", PParams.FieldOrderCntList[0][1], 0);
      Ok = Ok && ExpectU32 ("p RefFrameList[1].bPicEntry",
                             PParams.RefFrameList[1].bPicEntry, 0xFFu);
      Ok = Ok && ExpectU32 ("p FrameNumList[1]", PParams.FrameNumList[1], 0u);
      Ok = Ok && ExpectU32 ("p UsedForReferenceFlags", PParams.UsedForReferenceFlags, 3u);
      Ok = Ok && ExpectU32 ("p BSNALunitDataLocation",
                             PShort[0].BSNALunitDataLocation, 20u);
      Ok = Ok && ExpectU32 ("p SliceBytesInBuffer", PShort[0].SliceBytesInBuffer,
                             (uint32_t)(SkipLen - 20u));
      Ok = Ok && ExpectU32 ("p DPB count", Dpb.Count, 1u);
      Ok = Ok && ExpectU32 ("p DPB frame_num", Dpb.Entry[0].FrameNum, 1u);
      Ok = Ok && ExpectU32 ("p DPB surface", Dpb.Entry[0].SurfaceIndex, 1u);
      Ok = Ok && ExpectI32 ("p DPB top POC", Dpb.Entry[0].TopFieldOrderCnt, 2);
      Ok = Ok && ExpectU32 ("p DPB top used", Dpb.Entry[0].TopUsed, 1u);
      Ok = Ok && ExpectU32 ("p DPB bottom used", Dpb.Entry[0].BottomUsed, 1u);
    }
  }

  free (Key);
  free (Skip);
  Expect ("h264-dxva-key-p", Ok);
}

/* B 片：片头能解析、非参考图像不进 DPB，显示顺序的 POC 按类型 2 少 1。 */
static void
TestDxvaB (void)
{
  VPG_SEQ Seq;
  VPG_WRITER W;
  uint8_t Buf[128];
  uint8_t *Key = NULL;
  uint8_t *Skip = NULL;
  size_t KeyNeed = 0;
  size_t SkipNeed = 0;
  size_t KeyLen = 0;
  size_t SkipLen = 0;
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_SLICE KeySlices[VPH_MAX_SLICES];
  VPH_SLICE PSlices[VPH_MAX_SLICES];
  VPH_SLICE BSlice;
  unsigned KeyCount = 0;
  unsigned PCount = 0;
  VPH_DPB Dpb;
  DXVA_PicParams_H264 KeyParams;
  DXVA_PicParams_H264 PParams;
  DXVA_PicParams_H264 BParams;
  DXVA_Qmatrix_H264 Qmatrix;
  DXVA_Slice_H264_Short Short[VPH_MAX_SLICES];
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (VpgSeqInit (&Seq, 176u, 144u) != VPG_OK) {
    Why ("VpgSeqInit(176, 144) failed");
    Expect ("h264-dxva-b", 0);
    return;
  }
  VpgBuildKeyframe (&Seq, NULL, 0, &KeyNeed);
  VpgBuildSkip (&Seq, NULL, 0, &SkipNeed);
  Key  = (uint8_t *)malloc (KeyNeed);
  Skip = (uint8_t *)malloc (SkipNeed);
  if ((Key == NULL) || (Skip == NULL)) {
    Why ("malloc failed");
    Expect ("h264-dxva-b", 0);
    free (Key);
    free (Skip);
    return;
  }
  VpgBuildKeyframe (&Seq, Key, KeyNeed, &KeyLen);
  VpgBuildSkip (&Seq, Skip, SkipNeed, &SkipLen);
  if ((ParsePictureStream (Key, KeyLen, &Sps, &Pps, KeySlices, VPH_MAX_SLICES, &KeyCount) == 0) ||
      (ParsePictureStream (Skip, SkipLen, &Sps, &Pps, PSlices, VPH_MAX_SLICES, &PCount) == 0)) {
    Ok = 0;
  }
  VphDpbInit (&Dpb);
  if (Ok != 0) {
    if (VphDecodePicture (&Dpb, &Sps, &Pps, KeySlices, KeyCount, 0u,
                          &KeyParams, &Qmatrix, Short, NULL) != VPH_OK) {
      Why ("VphDecodePicture(keyframe) failed");
      Ok = 0;
    } else if (VphDecodePicture (&Dpb, &Sps, &Pps, PSlices, PCount, 1u,
                                 &PParams, &Qmatrix, Short, NULL) != VPH_OK) {
      Why ("VphDecodePicture(P frame) failed");
      Ok = 0;
    }
  }

  if (Ok != 0) {
    VpgInit (&W, Buf, sizeof (Buf));
    VpgBeginNal (&W, 0x01u); /* nal_ref_idc 0、type 1（非 IDR、非参考） */
    VpgPutUe (&W, 0u);      /* first_mb_in_slice */
    VpgPutUe (&W, 1u);      /* slice_type：B */
    VpgPutUe (&W, 0u);      /* pic_parameter_set_id */
    VpgPutBits (&W, 2u, 4); /* frame_num */
    VpgPutBits (&W, 1u, 1); /* direct_spatial_mv_pred_flag */
    VpgPutBits (&W, 0u, 1); /* num_ref_idx_active_override_flag */
    VpgPutBits (&W, 0u, 1); /* ref_pic_list_modification_flag_l0 */
    VpgPutBits (&W, 0u, 1); /* ref_pic_list_modification_flag_l1 */
    VpgPutSe (&W, 0);       /* slice_qp_delta */
    VpgPutUe (&W, 1u);      /* disable_deblocking_filter_idc */
    VpgTrailingBits (&W);
    VpgEndNal (&W);
    Rc = ParseBuiltSlice (Buf, W.Len, &Sps, &Pps, &BSlice);
    if (Rc != VPH_OK) {
      Why ("B slice parse returned %d", Rc);
      Ok = 0;
    } else {
      Ok = Ok && ExpectU32 ("b slice_type", BSlice.SliceType, 1u);
      Ok = Ok && ExpectU32 ("b frame_num", BSlice.FrameNum, 2u);
      Ok = Ok && ExpectU32 ("b field_pic_flag", BSlice.FieldPicFlag, 0u);
      Ok = Ok && ExpectU32 ("b ref_pic_flag", BSlice.RefPicFlag, 0u);
      Ok = Ok && ExpectU32 ("b direct_spatial_mv_pred_flag",
                             BSlice.DirectSpatialMvPredFlag, 1u);
      Ok = Ok && ExpectU32 ("b ref_pic_list_modification_flag_l0",
                             BSlice.RefPicListModificationL0, 0u);
      Ok = Ok && ExpectU32 ("b ref_pic_list_modification_flag_l1",
                             BSlice.RefPicListModificationL1, 0u);
      Ok = Ok && ExpectU32 ("b NAL bytes", BSlice.NalBytes, (uint32_t)W.Len);
    }
    if (Ok != 0) {
      Rc = VphDecodePicture (&Dpb, &Sps, &Pps, &BSlice, 1u, 2u, &BParams, &Qmatrix, Short, NULL);
      if (Rc != VPH_OK) {
        Why ("VphDecodePicture(B frame) returned %d", Rc);
        Ok = 0;
      } else {
        Ok = Ok && ExpectU32 ("b CurrPic.Index7Bits", BParams.CurrPic.Index7Bits, 2u);
        Ok = Ok && ExpectU32 ("b RefPicFlag", BParams.RefPicFlag, 0u);
        Ok = Ok && ExpectU32 ("b IntraPicFlag", BParams.IntraPicFlag, 0u);
        Ok = Ok && ExpectU32 ("b StatusReportFeedbackNumber",
                               BParams.StatusReportFeedbackNumber, 3u);
        Ok = Ok && ExpectI32 ("b CurrFieldOrderCnt[0]", BParams.CurrFieldOrderCnt[0], 3);
        Ok = Ok && ExpectI32 ("b CurrFieldOrderCnt[1]", BParams.CurrFieldOrderCnt[1], 3);
        Ok = Ok && ExpectU32 ("b RefFrameList[0].Index7Bits",
                               BParams.RefFrameList[0].Index7Bits, 1u);
        Ok = Ok && ExpectU32 ("b FrameNumList[0]", BParams.FrameNumList[0], 1u);
        Ok = Ok && ExpectI32 ("b FieldOrderCntList[0][0]", BParams.FieldOrderCntList[0][0], 2);
        Ok = Ok && ExpectU32 ("b UsedForReferenceFlags", BParams.UsedForReferenceFlags, 3u);
        Ok = Ok && ExpectU32 ("b DPB count", Dpb.Count, 1u);
      }
    }
  }

  free (Key);
  free (Skip);
  Expect ("h264-dxva-b", Ok);
}

/* 自适应参考标记遇到 MMCO：返回 VPH_ERR_MMCO，命令写进 Mmco。 */
static void
TestMmco (void)
{
  VPG_SEQ Seq;
  VPG_WRITER W;
  uint8_t Buf[128];
  uint8_t *Key = NULL;
  size_t KeyNeed = 0;
  size_t KeyLen = 0;
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_SLICE Slices[VPH_MAX_SLICES];
  VPH_SLICE Slice;
  unsigned Count = 0;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (VpgSeqInit (&Seq, 176u, 144u) != VPG_OK) {
    Why ("VpgSeqInit(176, 144) failed");
    Expect ("h264-mmco", 0);
    return;
  }
  VpgBuildKeyframe (&Seq, NULL, 0, &KeyNeed);
  Key = (uint8_t *)malloc (KeyNeed);
  if (Key == NULL) {
    Why ("malloc(%u) failed", (unsigned)KeyNeed);
    Expect ("h264-mmco", 0);
    return;
  }
  VpgBuildKeyframe (&Seq, Key, KeyNeed, &KeyLen);
  if (ParsePictureStream (Key, KeyLen, &Sps, &Pps, Slices, VPH_MAX_SLICES, &Count) == 0) {
    Ok = 0;
  }

  if (Ok != 0) {
    VpgInit (&W, Buf, sizeof (Buf));
    VpgBeginNal (&W, 0x41u); /* nal_ref_idc 2、type 1 */
    VpgPutUe (&W, 0u);       /* first_mb_in_slice */
    VpgPutUe (&W, 0u);       /* slice_type：P */
    VpgPutUe (&W, 0u);       /* pic_parameter_set_id */
    VpgPutBits (&W, 1u, 4);  /* frame_num */
    VpgPutBits (&W, 0u, 1);  /* num_ref_idx_active_override_flag */
    VpgPutBits (&W, 0u, 1);  /* ref_pic_list_modification_flag_l0 */
    VpgPutBits (&W, 1u, 1);  /* adaptive_ref_pic_marking_mode_flag */
    VpgPutUe (&W, 1u);       /* MMCO：把短期参考帧标记为长期 */
    VpgPutUe (&W, 0u);       /* difference_of_pic_nums_minus1 */
    VpgPutUe (&W, 0u);       /* long_term_frame_idx */
    VpgPutUe (&W, 0u);       /* MMCO 0：结束 */
    VpgPutSe (&W, 0);        /* slice_qp_delta */
    VpgPutUe (&W, 1u);       /* disable_deblocking_filter_idc */
    VpgTrailingBits (&W);
    VpgEndNal (&W);
    Rc = ParseBuiltSlice (Buf, W.Len, &Sps, &Pps, &Slice);
    if (Rc != VPH_ERR_MMCO) {
      Why ("MMCO slice parse returned %d, expected %d", Rc, VPH_ERR_MMCO);
      Ok = 0;
    } else if (Slice.Mmco != 1u) {
      Why ("MMCO command is %u, expected 1", Slice.Mmco);
      Ok = 0;
    }
  }

  free (Key);
  Expect ("h264-mmco", Ok);
}

/* ---- MF 向量 ---------------------------------------------------------------------------------------------------- */

/*
 * 按 Annex B 切 NAL，用码流解析与 DPB 推出每帧的 POC、片数与片类型。返回值 0 表示失败；
 * 失败原因写进 g_why。只保存前 8 帧，向量头里的段都不超过这个数。
 */
typedef struct {
  uint32_t  FrameCount;
  int32_t   Poc[8];
  uint16_t  Slices[8];
  uint32_t  Kind[8];
  VPH_SPS   Sps;
  VPH_PPS   Pps;
  DXVA_Slice_H264_Short Short[8][VPH_MAX_SLICES];  /* 每帧的片表，位置按整段码流计 */
} VEC_PARSE;

static int
ParseVectorStream (const uint8_t *Data, size_t Bytes, VEC_PARSE *Out)
{
  uint8_t *Rbsp;
  size_t Pos = 0u;
  VPH_NAL Nal;
  VPH_DPB Dpb;
  VPH_SLICE Slices[VPH_MAX_SLICES];
  DXVA_PicParams_H264 PicParams;
  DXVA_Qmatrix_H264 Qmatrix;
  DXVA_Slice_H264_Short SliceShort[VPH_MAX_SLICES];
  uint32_t SliceCount = 0u;
  uint32_t FrameIndex = 0u;
  int HaveSps = 0;
  int HavePps = 0;
  int Ok = 1;

  memset (Out, 0, sizeof (*Out));
  VphDpbInit (&Dpb);
  Rbsp = (uint8_t *)malloc (Bytes + 1u);
  if (Rbsp == NULL) {
    Why ("malloc(%u) failed for the vector RBSP buffer", (unsigned)Bytes);
    return 0;
  }
  while (Ok != 0) {
    uint8_t Header;
    uint32_t Type;
    size_t RbspBytes = 0u;
    VPH_BITS Bits;

    if (VphNextNal (Data, Bytes, &Pos, &Nal) == 0) {
      break;
    }
    Header = Data[Nal.Header];
    Type   = (uint32_t)(Header & 0x1Fu);
    if (VphUnescape (Data + Nal.Payload, Nal.End - Nal.Payload, Rbsp, Bytes + 1u,
                     &RbspBytes) != VPH_OK) {
      Why ("vector NAL type %u unescape failed", (unsigned)Type);
      Ok = 0;
      break;
    }
    VphBitsInit (&Bits, Rbsp, RbspBytes);
    if (Type == 7u) {
      if (VphParseSps (&Bits, &Out->Sps) != VPH_OK) {
        Why ("vector SPS parse returned %d", Bits.Err);
        Ok = 0;
      } else {
        HaveSps = 1;
      }
    } else if (Type == 8u) {
      if ((HaveSps == 0) || (VphParsePps (&Bits, &Out->Sps, &Out->Pps) != VPH_OK)) {
        Why ("vector PPS parse returned %d", Bits.Err);
        Ok = 0;
      } else {
        HavePps = 1;
      }
    } else if ((Type == 5u) || (Type == 1u)) {
      VPH_SLICE Slice;
      if ((HaveSps == 0) || (HavePps == 0)) {
        Why ("vector slice before SPS/PPS");
        Ok = 0;
        break;
      }
      if (VphParseSliceHeader (&Bits, &Out->Sps, &Out->Pps, Header,
                               (uint32_t)Nal.StartCode,
                               (uint32_t)(Nal.End - Nal.StartCode), &Slice) != VPH_OK) {
        Why ("vector slice header parse returned %d", Bits.Err);
        Ok = 0;
        break;
      }
      if ((Slice.FirstMbInSlice == 0u) && (SliceCount > 0u)) {
        if (FrameIndex >= 8u) {
          Why ("vector has more than 8 frames");
          Ok = 0;
          break;
        }
        if (VphDecodePicture (&Dpb, &Out->Sps, &Out->Pps, Slices, SliceCount, FrameIndex,
                              &PicParams, &Qmatrix, SliceShort, NULL) != VPH_OK) {
          Why ("vector frame %u decode returned an error", (unsigned)FrameIndex);
          Ok = 0;
          break;
        }
        Out->Poc[FrameIndex]    = VphCurrPicPoc (&PicParams);
        Out->Slices[FrameIndex] = (uint16_t)SliceCount;
        Out->Kind[FrameIndex]   = VphSliceTypeKind (Slices[0].SliceType);
        memcpy (Out->Short[FrameIndex], SliceShort, SliceCount * sizeof (SliceShort[0]));
        FrameIndex++;
        SliceCount = 0u;
        Slices[SliceCount++] = Slice;
      } else if (SliceCount >= VPH_MAX_SLICES) {
        Why ("vector frame %u has more than %u slices", (unsigned)FrameIndex,
             (unsigned)VPH_MAX_SLICES);
        Ok = 0;
        break;
      } else {
        Slices[SliceCount++] = Slice;
      }
    }
  }
  free (Rbsp);
  if ((Ok == 0) || (SliceCount == 0u) || (FrameIndex >= 8u)) {
    return 0;
  }
  if (VphDecodePicture (&Dpb, &Out->Sps, &Out->Pps, Slices, SliceCount, FrameIndex,
                        &PicParams, &Qmatrix, SliceShort, NULL) != VPH_OK) {
    Why ("vector last frame decode returned an error");
    return 0;
  }
  Out->Poc[FrameIndex]    = VphCurrPicPoc (&PicParams);
  Out->Slices[FrameIndex] = (uint16_t)SliceCount;
  Out->Kind[FrameIndex]   = VphSliceTypeKind (Slices[0].SliceType);
  memcpy (Out->Short[FrameIndex], SliceShort, SliceCount * sizeof (SliceShort[0]));
  Out->FrameCount = FrameIndex + 1u;
  return 1;
}

/*
 * 一帧的码流按 DXVA 约定排好（VphPackPicture）：每片 00 00 01 开头，片 0 在偏移 0，各片首尾相接，NAL 内容与
 * 整段码流里的同一片逐字节相同。WantBytes 是每帧排好的长度，按 vdecprobe_vectors.h 里各片 NAL 的边界手算：
 * 每片 3 字节起始码加"NAL 头到下一个起始码"的字节数（向量里每个 NAL 前都是四字节起始码 00 00 00 01）。
 * WantOffsets 非空时另核对第 0 帧各片在新缓冲里的位置。
 */
static void
TestPackSegment (const VDV_SEGMENT *Seg, const uint32_t *WantBytes, const uint32_t *WantOffsets)
{
  static VEC_PARSE P;
  char             Name[64];
  uint32_t         F;
  int              Ok = 1;

  (void)snprintf (Name, sizeof (Name), "h264-pack-%s", Seg->Name);
  g_why[0] = '\0';
  if (ParseVectorStream (Seg->Data, Seg->Bytes, &P) == 0) {
    Expect (Name, 0);
    return;
  }
  for (F = 0u; (Ok != 0) && (F < P.FrameCount); F++) {
    DXVA_Slice_H264_Short S[VPH_MAX_SLICES];
    uint8_t              *Out;
    size_t                Need = 0u;
    size_t                Got = 0u;
    size_t                Pos = 0u;
    uint32_t              N = P.Slices[F];
    uint32_t              I;

    memcpy (S, P.Short[F], N * sizeof (S[0]));
    if (VphPackPicture (Seg->Data, Seg->Bytes, S, N, NULL, 0u, &Need) != VPH_OK) {
      Why ("frame %u: VphPackPicture could not size the stream", (unsigned)F);
      Ok = 0;
      break;
    }
    Ok = Ok && ExpectU32 ("packed stream bytes", (uint32_t)Need, WantBytes[F]);
    Out = (uint8_t *)malloc (Need);
    if ((Ok == 0) || (Out == NULL)) {
      free (Out);
      Ok = 0;
      break;
    }
    if ((VphPackPicture (Seg->Data, Seg->Bytes, S, N, Out, Need, &Got) != VPH_OK) || (Got != Need)) {
      Why ("frame %u: VphPackPicture wrote %u of %u byte(s)", (unsigned)F, (unsigned)Got, (unsigned)Need);
      Ok = 0;
    }
    for (I = 0u; (Ok != 0) && (I < N); I++) {
      size_t Src = P.Short[F][I].BSNALunitDataLocation;
      size_t SrcEnd = Src + P.Short[F][I].SliceBytesInBuffer;
      size_t Header = Src + ((Seg->Data[Src + 2u] == 1u) ? 3u : 4u);
      size_t Loc = S[I].BSNALunitDataLocation;

      if ((Loc != Pos) || (S[I].SliceBytesInBuffer != (UINT)(3u + (SrcEnd - Header))) ||
          (Out[Loc] != 0u) || (Out[Loc + 1u] != 0u) || (Out[Loc + 2u] != 1u) ||
          (memcmp (Out + Loc + 3u, Seg->Data + Header, SrcEnd - Header) != 0)) {
        Why ("frame %u slice %u: packed at %u (%u bytes), want %u; the start code or the NAL bytes differ",
             (unsigned)F, (unsigned)I, (unsigned)Loc, (unsigned)S[I].SliceBytesInBuffer, (unsigned)Pos);
        Ok = 0;
      }
      if ((Ok != 0) && (F == 0u) && (WantOffsets != NULL)) {
        Ok = ExpectU32 ("packed slice offset", (uint32_t)Loc, WantOffsets[I]);
      }
      Pos += S[I].SliceBytesInBuffer;
    }
    free (Out);
  }
  Expect (Name, Ok);
}

/* 第 0 片用四字节起始码、第 1 片用三字节起始码，排好后都是 3 + 3 字节。出错的三种输入：容量不够、片的位置
   不是起始码、片超出码流；失败时片表与输出都不改。 */
static void
TestPackErrors (void)
{
  static const uint8_t k_two[] = { 0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x80, 0x00, 0x00, 0x01, 0x65, 0xB8, 0x80 };
  DXVA_Slice_H264_Short S[2];
  uint8_t  Out[16];
  size_t   Need = 0u;
  int      Ok = 1;

  memset (S, 0, sizeof (S));
  memset (Out, 0xEE, sizeof (Out));
  S[0].BSNALunitDataLocation = 0u;
  S[0].SliceBytesInBuffer = 7u;
  S[1].BSNALunitDataLocation = 7u;
  S[1].SliceBytesInBuffer = 6u;
  g_why[0] = '\0';
  if ((VphPackPicture (k_two, sizeof (k_two), S, 2u, NULL, 0u, &Need) != VPH_OK) || (Need != 12u)) {
    Why ("two slices: need %u, want 12 (3+3 and 3+3)", (unsigned)Need);
    Ok = 0;
  }
  if (Ok && (VphPackPicture (k_two, sizeof (k_two), S, 2u, Out, 11u, &Need) != VPH_ERR_SMALL)) {
    Why ("capacity 11 of 12 was accepted");
    Ok = 0;
  }
  if (Ok && ((S[1].BSNALunitDataLocation != 7u) || (Out[0] != 0xEEu))) {
    Why ("a failed call changed the slice table or the output");
    Ok = 0;
  }
  S[1].BSNALunitDataLocation = 5u;
  S[1].SliceBytesInBuffer = 8u;
  if (Ok && (VphPackPicture (k_two, sizeof (k_two), S, 2u, Out, sizeof (Out), &Need) != VPH_ERR_SYNTAX)) {
    Why ("slice 1 at a non-start-code offset was accepted");
    Ok = 0;
  }
  S[1].BSNALunitDataLocation = 7u;
  S[1].SliceBytesInBuffer = 7u;
  if (Ok && (VphPackPicture (k_two, sizeof (k_two), S, 2u, Out, sizeof (Out), &Need) != VPH_ERR_SYNTAX)) {
    Why ("slice 1 past the end of the stream was accepted");
    Ok = 0;
  }
  Expect ("h264-pack-errors", Ok);
}

static void
TestVectorSegment (const VDV_SEGMENT *Seg, int WantB, uint32_t WantSlicesPerFrame)
{
  char Name[64];
  VEC_PARSE P;
  uint32_t I;
  int Ok = 1;

  (void)snprintf (Name, sizeof (Name), "vectors-%s", Seg->Name);
  g_why[0] = '\0';
  if (ParseVectorStream (Seg->Data, Seg->Bytes, &P) == 0) {
    Expect (Name, 0);
    return;
  }
  Ok = Ok && ExpectU32 ("vector profile_idc", P.Sps.ProfileIdc, Seg->ProfileIdc);
  Ok = Ok && ExpectU32 ("vector width", P.Sps.Width, Seg->Width);
  Ok = Ok && ExpectU32 ("vector height", P.Sps.Height, Seg->Height);
  Ok = Ok && ExpectU32 ("vector frame count", P.FrameCount, Seg->FrameCount);
  if (P.FrameCount != Seg->FrameCount) {
    Ok = 0;
  }
  for (I = 0u; (I < P.FrameCount) && (I < Seg->FrameCount); I++) {
    Ok = Ok && ExpectI32 ("vector frame POC", P.Poc[I], Seg->DecodePoc[I]);
    Ok = Ok && ExpectU32 ("vector slices per frame", P.Slices[I], WantSlicesPerFrame);
    if (P.Slices[I] != Seg->SlicesPerFrame[I]) {
      Why ("vector frame %u has %u slice(s), header says %u", (unsigned)I,
           (unsigned)P.Slices[I], (unsigned)Seg->SlicesPerFrame[I]);
      Ok = 0;
    }
    {
      uint32_t WantKind;

      if (WantB != 0) {
        /* main-b 的解码顺序是 I、P、B、P。 */
        static const uint32_t k_main_b_kinds[4] = {2u, 0u, 1u, 0u};
        WantKind = (I < 4u) ? k_main_b_kinds[I] : 0u;
      } else {
        WantKind = (I == 0u) ? 2u : 0u;
      }
      if (P.Kind[I] != WantKind) {
        Why ("vector frame %u slice type is %u, expected %u", (unsigned)I,
             (unsigned)P.Kind[I], (unsigned)WantKind);
        Ok = 0;
      }
    }
  }
  if (WantB != 0) {
    uint32_t B = 0u;
    for (I = 1u; I < P.FrameCount; I++) {
      if (P.Kind[I] == 1u) {
        B++;
      }
    }
    Ok = Ok && ExpectU32 ("vector B frame count", B, (uint32_t)WantB);
    /* 显示顺序按 POC 升序；每项的 DecodeIndex 指向解码顺序里同 POC 的帧。 */
    for (I = 0u; I < Seg->FrameCount; I++) {
      uint32_t Idx = Seg->Frames[I].DecodeIndex;
      if ((Idx >= Seg->FrameCount) || (Seg->DecodePoc[Idx] != Seg->Frames[I].Poc)) {
        Why ("vector display frame %u maps to decode frame %u with another POC",
             (unsigned)I, (unsigned)Idx);
        Ok = 0;
      }
    }
  }
  /* Baseline 与 High 是 CAVLC，Main 是 CABAC；High 的 PPS 打开 8x8 变换。High 用 CAVLC 的原因见
     vdecvecgen.c 的文件头：这一版系统编码器打开 8x8 变换时，CABAC 码流连系统解码器也解不出来。 */
  if ((Seg->ProfileIdc == 66u) || (Seg->ProfileIdc == 100u)) {
    Ok = Ok && ExpectU32 ("vector entropy_coding_mode_flag", P.Pps.EntropyCodingModeFlag, 0u);
  } else {
    Ok = Ok && ExpectU32 ("vector entropy_coding_mode_flag", P.Pps.EntropyCodingModeFlag, 1u);
  }
  if (Seg->ProfileIdc == 100u) {
    Ok = Ok && ExpectU32 ("vector transform_8x8_mode_flag", P.Pps.Transform8x8ModeFlag, 1u);
  }
  Expect (Name, Ok);
}

/* CRC32（多项式 0xEDB88320，初值与终值异或 0xFFFFFFFF），与 vdecvecgen 的参照 CRC 同一算法。 */
static uint32_t
VecCrc (uint32_t Crc, const uint8_t *Data, size_t Bytes)
{
  size_t   I;
  unsigned Bit;

  for (I = 0u; I < Bytes; I++) {
    Crc ^= Data[I];
    for (Bit = 0u; Bit < 8u; Bit++) {
      Crc = (Crc >> 1) ^ (((Crc & 1u) != 0u) ? 0xEDB88320u : 0u);
    }
  }
  return Crc;
}

/*
 * MF 向量的源图样与按宏块比对（vdecprobe_gen.h 的 VpgVecLuma、VpgVecLumaDiff），320x240：
 *   - 图样取值按定义手算：(0,0) 为 32；(319,239) 为 32 + 160 + 48 = 240；第 0 帧方块左上角 (32,96) 为 235；
 *     方块左边一列 (31,96) 为 32 + 31×160/319（15）+ 96×48/239（19）= 66；第 1 帧方块右移 8，(40,96) 为 235，
 *     (39,96) 为 32 + 19 + 19 = 70。
 *   - 第 1 帧与自己比：300 个宏块全部为 0。与第 0 帧的图样比：方块移动 8 列，只有宏块列 2 与 4、宏块行 6 与 7
 *     的四个宏块（122、124、142、144）超限，最大差 82 在宏块 122（8 列 × 16 行差约 160，合 20480 / 256）。
 *   - 真实输入：系统解码器解不出 CABAC 加 8x8 变换的旧 High 段时输出整帧亮度 16、色度 128（vdecvecgen 在
 *     电脑上实测）。这样一帧的 CRC32 是 0xD73B6B29，正是旧向量头里 High 第 0 帧的参照 CRC；与第 0 帧图样
 *     比，300 个宏块全部超限，第一个是宏块 0。
 */
#define VT_W 320u
#define VT_H 240u

static void
TestVecPattern (void)
{
  static uint8_t Y[VT_W * VT_H];
  static uint8_t Uv[VT_W * (VT_H / 2u)];
  VPG_VEC_DIFF   D;
  uint32_t       X;
  uint32_t       Row;
  uint32_t       Crc;
  int            Ok = 1;

  g_why[0] = '\0';
  Ok = Ok && ExpectU32 ("pattern (0,0)", VpgVecLuma (0u, 0u, VT_W, VT_H, 0u), 32u);
  Ok = Ok && ExpectU32 ("pattern (319,239)", VpgVecLuma (319u, 239u, VT_W, VT_H, 0u), 240u);
  Ok = Ok && ExpectU32 ("pattern (32,96) frame 0", VpgVecLuma (32u, 96u, VT_W, VT_H, 0u), 235u);
  Ok = Ok && ExpectU32 ("pattern (31,96) frame 0", VpgVecLuma (31u, 96u, VT_W, VT_H, 0u), 66u);
  Ok = Ok && ExpectU32 ("pattern (40,96) frame 1", VpgVecLuma (40u, 96u, VT_W, VT_H, 1u), 235u);
  Ok = Ok && ExpectU32 ("pattern (39,96) frame 1", VpgVecLuma (39u, 96u, VT_W, VT_H, 1u), 70u);
  Ok = Ok && ExpectU32 ("pattern cb frame 1", VpgVecCb (1u), 100u);
  Ok = Ok && ExpectU32 ("pattern cr frame 1", VpgVecCr (1u), 156u);

  for (Row = 0u; Row < VT_H; Row++) {
    for (X = 0u; X < VT_W; X++) {
      Y[Row * VT_W + X] = VpgVecLuma (X, Row, VT_W, VT_H, 1u);
    }
  }
  VpgVecLumaDiff (Y, VT_W, VT_W, VT_H, 1u, VPG_VEC_MB_LIMIT, &D);
  Ok = Ok && ExpectU32 ("self mb count", D.MbCount, 300u);
  Ok = Ok && ExpectU32 ("self bad", D.Bad, 0u);
  Ok = Ok && ExpectU32 ("self worst", D.Worst, 0u);
  Ok = Ok && ExpectU32 ("self first bad", D.FirstBad, 0xFFFFFFFFu);
  VpgVecLumaDiff (Y, VT_W, VT_W, VT_H, 0u, VPG_VEC_MB_LIMIT, &D);
  Ok = Ok && ExpectU32 ("moved bad", D.Bad, 4u);
  Ok = Ok && ExpectU32 ("moved first bad", D.FirstBad, 122u);
  Ok = Ok && ExpectU32 ("moved last bad", D.LastBad, 144u);
  Ok = Ok && ExpectU32 ("moved worst", D.Worst, 82u);
  Ok = Ok && ExpectU32 ("moved worst mb", D.WorstMb, 122u);

  memset (Y, 0x10, sizeof (Y));
  memset (Uv, 0x80, sizeof (Uv));
  Crc = VecCrc (VecCrc (0xFFFFFFFFu, Y, sizeof (Y)), Uv, sizeof (Uv)) ^ 0xFFFFFFFFu;
  Ok = Ok && ExpectU32 ("flat frame crc", Crc, 0xD73B6B29u);
  VpgVecLumaDiff (Y, VT_W, VT_W, VT_H, 0u, VPG_VEC_MB_LIMIT, &D);
  Ok = Ok && ExpectU32 ("flat bad", D.Bad, 300u);
  Ok = Ok && ExpectU32 ("flat first bad", D.FirstBad, 0u);
  Ok = Ok && ExpectU32 ("flat last bad", D.LastBad, 299u);

  VpgVecLumaDiff (Y, VT_W, 100u, VT_H, 0u, VPG_VEC_MB_LIMIT, &D);
  Ok = Ok && ExpectU32 ("width 100 mb count", D.MbCount, 0u);
  Expect ("vec-pattern", Ok);
}

/*
 * 短片与测试页的显示图样（vdecprobe_gen.h 的 VpgClipLuma）的防闪烁统计。逐像素数相邻两帧亮度不同的点：Frames 帧
 * 再加循环回第 0 帧的一次，共 Frames 次变化。一次变化超过 64×64 = 4096 个像素记作一次大面积变化
 * （docs/testing/display-safety.md：边长超过 64 像素的区域都按大面积算），统计任意 Fps 帧（1 秒）窗口里的次数。
 * 期望值取自参考脚本 apps_ref.py 第 1 节（与本统计同一公式、同一口径）：
 *   1280x720，方块 32、y=96、每帧 8 像素：平移时每帧 512，回绕与循环 2048，任意 1 秒 0 次，回绕周期 152 帧，
 *   方块与背景的最小亮度差 35；
 *   640x360，方块 32、y=48、每帧 4 像素：平移时每帧 256，回绕与循环 2048，任意 1 秒 0 次，回绕周期 144 帧，
 *   最小亮度差 33。
 */
#define VT_CLIP_LARGE (64u * 64u)

static void
TestClipPattern (const char *Name, uint32_t W, uint32_t H, uint32_t Block, uint32_t BlockY, uint32_t Step,
                 uint32_t Fps, uint32_t Frames, uint32_t WantNormal, uint32_t WantMax, uint32_t WantPeriod,
                 uint32_t WantContrast)
{
  uint8_t  *Prev = (uint8_t *)malloc ((size_t)W * H);
  uint8_t  *Cur = (uint8_t *)malloc ((size_t)W * H);
  uint8_t  *Large = (uint8_t *)calloc (Frames, 1u);
  uint32_t  MinChange = 0xFFFFFFFFu;
  uint32_t  MaxChange = 0u;
  uint32_t  WorstWindow = 0u;
  uint32_t  Contrast = 0xFFFFFFFFu;
  uint32_t  Period = 0u;
  uint32_t  F;
  uint32_t  X;
  uint32_t  Y;
  int       Ok = 1;

  g_why[0] = '\0';
  if ((Prev == NULL) || (Cur == NULL) || (Large == NULL)) {
    Why ("out of memory for %ux%u frames", (unsigned)W, (unsigned)H);
    free (Prev);
    free (Cur);
    free (Large);
    Expect (Name, 0);
    return;
  }
  for (Y = 0u; Y < H; Y++) {
    for (X = 0u; X < W; X++) {
      Prev[(size_t)Y * W + X] = VpgClipLuma (X, Y, 0u, W, H, Block, BlockY, Step);
    }
  }
  /* 第 F 次变化是第 F 帧到第 F+1 帧；最后一次是最后一帧回到第 0 帧（短片循环播放、页面循环绘制）。 */
  for (F = 0u; F < Frames; F++) {
    uint32_t Next = (F + 1u) % Frames;
    uint32_t Changed = 0u;
    uint8_t *T;

    for (Y = 0u; Y < H; Y++) {
      for (X = 0u; X < W; X++) {
        uint8_t V = VpgClipLuma (X, Y, Next, W, H, Block, BlockY, Step);

        Cur[(size_t)Y * W + X] = V;
        Changed += (V != Prev[(size_t)Y * W + X]) ? 1u : 0u;
      }
    }
    MinChange = (Changed < MinChange) ? Changed : MinChange;
    MaxChange = (Changed > MaxChange) ? Changed : MaxChange;
    Large[F] = (Changed > VT_CLIP_LARGE) ? 1u : 0u;
    if ((Period == 0u) && (Next != 0u) &&
        (VpgClipBlockX (Next, W, Block, Step) < VpgClipBlockX (F, W, Block, Step))) {
      Period = Next;
    }
    T = Prev;
    Prev = Cur;
    Cur = T;
  }
  for (F = 0u; (F + Fps) <= Frames; F++) {
    uint32_t Sum = 0u;
    uint32_t K;

    for (K = 0u; K < Fps; K++) {
      Sum += Large[F + K];
    }
    WorstWindow = (Sum > WorstWindow) ? Sum : WorstWindow;
  }
  /* 方块所在各行的背景都比方块暗：方块在任何位置都看得出，且两者之差就是这些点每帧的跳变幅度。 */
  for (Y = BlockY; Y < BlockY + Block; Y++) {
    for (X = 0u; X < W; X++) {
      uint32_t Bg = VpgClipBackground (X, Y, W, H);
      uint32_t Diff = (Bg < VPG_CLIP_BLOCK_LUMA) ? (VPG_CLIP_BLOCK_LUMA - Bg) : 0u;

      Contrast = (Diff < Contrast) ? Diff : Contrast;
    }
  }
  free (Prev);
  free (Cur);
  free (Large);

  Ok = Ok && ExpectU32 ("changed pixels per frame (normal)", MinChange, WantNormal);
  Ok = Ok && ExpectU32 ("changed pixels per frame (max)", MaxChange, WantMax);
  Ok = Ok && ExpectU32 ("large changes in any 1 s window", WorstWindow, 0u);
  Ok = Ok && ExpectU32 ("wrap period (frames)", Period, WantPeriod);
  Ok = Ok && ExpectU32 ("min block-vs-background luma", Contrast, WantContrast);
  Expect (Name, Ok);
}

/*
 * VpgClipLuma 与改写之前 vdecvecgen.c 的 Mp4FillNv12 公式在 1280x720 上逐点相同（不给 -codec 时短片必须逐字节
 * 不变）。旧公式照原文写在下面；取 4 个角、方块的四个内角与紧挨着的外侧各点，帧号取第 0 帧、回绕前后
 * （151、152）与最后一帧 299。另核两处手算值：(0,0) 为 32；(31,96) 为 32 + 31×160/1279（3）+ 96×48/719（6）= 41。
 */
static uint8_t
OldMp4Luma (uint32_t X, uint32_t Y, uint32_t Frame)
{
  uint32_t Span = 1280u - 2u * 32u;
  uint32_t BlockX = 32u + (Frame * 8u) % Span;
  uint8_t  G = (uint8_t)((32u + (X * 160u) / (1280u - 1u) + (Y * 48u) / (720u - 1u)) & 0xFFu);

  return ((X >= BlockX) && (X < BlockX + 32u) && (Y >= 96u) && (Y < 96u + 32u)) ? (uint8_t)235u : G;
}

static void
TestClipFormula (void)
{
  static const uint32_t k_frames[4] = { 0u, 151u, 152u, 299u };
  uint32_t I;
  int      Ok = 1;

  g_why[0] = '\0';
  Ok = Ok && ExpectU32 ("clip (0,0)", VpgClipLuma (0u, 0u, 0u, 1280u, 720u, 32u, 96u, 8u), 32u);
  Ok = Ok && ExpectU32 ("clip (1279,719)", VpgClipLuma (1279u, 719u, 0u, 1280u, 720u, 32u, 96u, 8u), 240u);
  Ok = Ok && ExpectU32 ("clip (31,96)", VpgClipLuma (31u, 96u, 0u, 1280u, 720u, 32u, 96u, 8u), 41u);
  Ok = Ok && ExpectU32 ("clip block x frame 151", VpgClipBlockX (151u, 1280u, 32u, 8u), 1240u);
  Ok = Ok && ExpectU32 ("clip block x frame 152", VpgClipBlockX (152u, 1280u, 32u, 8u), 32u);
  for (I = 0u; Ok && (I < 4u); I++) {
    uint32_t F = k_frames[I];
    uint32_t Bx = VpgClipBlockX (F, 1280u, 32u, 8u);
    const uint32_t Pts[16][2] = {
      { 0u, 0u }, { 1279u, 0u }, { 0u, 719u }, { 1279u, 719u },
      { Bx, 96u }, { Bx + 31u, 96u }, { Bx, 127u }, { Bx + 31u, 127u },
      { Bx - 1u, 96u }, { Bx + 32u, 96u }, { Bx, 95u }, { Bx, 128u },
      { Bx - 1u, 127u }, { Bx + 32u, 127u }, { Bx + 31u, 95u }, { Bx + 31u, 128u },
    };
    uint32_t P;

    for (P = 0u; Ok && (P < 16u); P++) {
      char Field[64];

      (void)snprintf (Field, sizeof (Field), "frame %u (%u,%u)", (unsigned)F, (unsigned)Pts[P][0],
                      (unsigned)Pts[P][1]);
      Ok = ExpectU32 (Field, VpgClipLuma (Pts[P][0], Pts[P][1], F, 1280u, 720u, 32u, 96u, 8u),
                      OldMp4Luma (Pts[P][0], Pts[P][1], F));
    }
  }
  Expect ("clip-pattern-formula", Ok);
}

static void
TestVectors (void)
{
  uint32_t I;

  for (I = 0u; I < VDV_SEGMENT_COUNT; I++) {
    const VDV_SEGMENT *Seg = &k_vdv_segments[I];
    int WantB = (strcmp (Seg->Name, "main-b") == 0) ? 1 : 0;
    uint32_t WantSlices = (strcmp (Seg->Name, "high") == 0) ? 4u : 1u;
    TestVectorSegment (Seg, WantB, WantSlices);
  }
}

/* 四段向量每帧排好的码流长度（手算方法见 TestPackSegment），High 第 0 帧另核对四个片的位置。 */
static void
TestPack (void)
{
  static const uint32_t k_baseline[3] = { 561u, 1032u, 1020u };
  static const uint32_t k_main[3] = { 298u, 261u, 247u };
  static const uint32_t k_high[3] = { 1806u, 1016u, 1183u };
  static const uint32_t k_high_offsets[4] = { 0u, 444u, 869u, 1353u };
  static const uint32_t k_main_b[4] = { 346u, 398u, 27u, 263u };
  uint32_t I;

  for (I = 0u; I < VDV_SEGMENT_COUNT; I++) {
    const VDV_SEGMENT *Seg = &k_vdv_segments[I];

    if (strcmp (Seg->Name, "baseline") == 0) {
      TestPackSegment (Seg, k_baseline, NULL);
    } else if (strcmp (Seg->Name, "main") == 0) {
      TestPackSegment (Seg, k_main, NULL);
    } else if (strcmp (Seg->Name, "high") == 0) {
      TestPackSegment (Seg, k_high, k_high_offsets);
    } else if (strcmp (Seg->Name, "main-b") == 0) {
      TestPackSegment (Seg, k_main_b, NULL);
    } else {
      Why ("vector segment %s has no packed lengths in this test", Seg->Name);
      Expect ("h264-pack", 0);
    }
  }
  TestPackErrors ();
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunH264 (void)
{
  TestFirstBytes ("gen-first32-176", 176u, 144u, k_first32_176);
  TestFirstBytes ("gen-first32-1080", 1920u, 1080u, k_first32_1080);
  TestEscape ();
  TestRoundTrip ("gen-roundtrip-176", 176u, 144u);
  TestRoundTrip ("gen-roundtrip-1080", 1920u, 1080u);
  TestSmallBuffer ();
  TestBadDimensions ();
  TestGolomb ();
  TestStartCodes ();
  TestUnescape ();
  TestGenerated ("h264-gen-176", 176u, 144u);
  TestGenerated ("h264-gen-1080", 1920u, 1080u);
  TestMain ();
  TestHigh ();
  TestCropHorizontal ();
  TestPpsFallback ();
  TestDxvaKeyP ();
  TestDxvaB ();
  TestMmco ();
  TestVecPattern ();
  TestClipFormula ();
  TestClipPattern ("clip-pattern-720p", 1280u, 720u, 32u, 96u, 8u, 30u, 300u, 512u, 2048u, 152u, 35u);
  TestClipPattern ("clip-pattern-360p", 640u, 360u, 32u, 48u, 4u, 30u, 300u, 256u, 2048u, 144u, 33u);
  TestVectors ();
  TestPack ();
}
