/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_confbuild.h：一致性码流的 H.264（含二遍核对状态机）、H.265、VP9、AV1 建段。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_conffile.h 原样搬出。只经伞头 vdecprobe_conffile.h 在"建段的公用部分"之后包含，
 * 单独包含会缺前置定义；包含方照旧只包含 vdecprobe_conffile.h。
 */

#ifndef VDECPROBE_CONFBUILD_H
#define VDECPROBE_CONFBUILD_H

/* ---- H.264 建段 ------------------------------------------------------------------------------------------------ */

/* 分帧回调收集到的一张图像与它的片。 */
typedef struct {
  VCF_H264_PIC     *Pic;
  uint32_t          Count;
  uint32_t          Cap;
  VCS_SLICE_RANGE  *Slices;
  uint32_t          SliceCount;
  uint32_t          SliceCap;
  int               Failed;   /* 1 = 内存不足 */
} VCF_H264_COLLECT;

static inline int
VcfH264OnPicture (void *User, const VCS_PICTURE *Pic)
{
  VCF_H264_COLLECT *K = (VCF_H264_COLLECT *)User;
  uint32_t          I;

  if (K->Count >= K->Cap) {
    uint32_t     NewCap = (K->Cap == 0u) ? 64u : (K->Cap * 2u);
    VCF_H264_PIC *New = (VCF_H264_PIC *)realloc (K->Pic, (size_t)NewCap * sizeof (New[0]));

    if (New == NULL) {
      K->Failed = 1;
      return 0;
    }
    K->Pic = New;
    K->Cap = NewCap;
    /* realloc 可能搬动数组：已收图像的参数集指针改回各自副本。 */
    for (I = 0u; I < K->Count; I++) {
      K->Pic[I].Pic.Sps = &K->Pic[I].Sps;
      K->Pic[I].Pic.Pps = &K->Pic[I].Pps;
    }
  }
  if ((K->SliceCount + Pic->SliceCount) > K->SliceCap) {
    uint32_t         NewCap = (K->SliceCap == 0u) ? 256u : (K->SliceCap * 2u);
    VCS_SLICE_RANGE *New;

    while (NewCap < (K->SliceCount + Pic->SliceCount)) {
      NewCap *= 2u;
    }
    New = (VCS_SLICE_RANGE *)realloc (K->Slices, (size_t)NewCap * sizeof (New[0]));
    if (New == NULL) {
      K->Failed = 1;
      return 0;
    }
    K->Slices = New;
    K->SliceCap = NewCap;
  }
  memset (&K->Pic[K->Count], 0, sizeof (K->Pic[0]));
  K->Pic[K->Count].Pic        = *Pic;
  /* 参数集表按 id 存，同一 id 的再次定义覆盖同一项；这一张要用它当时的取值，存副本。 */
  K->Pic[K->Count].Sps        = *(const VPH_SPS *)Pic->Sps;
  K->Pic[K->Count].Pps        = *(const VPH_PPS *)Pic->Pps;
  K->Pic[K->Count].Pic.Sps    = &K->Pic[K->Count].Sps;
  K->Pic[K->Count].Pic.Pps    = &K->Pic[K->Count].Pps;
  K->Pic[K->Count].SliceFirst = K->SliceCount;
  for (I = 0u; I < Pic->SliceCount; I++) {
    K->Slices[K->SliceCount + I] = Pic->Slices[I];
  }
  K->SliceCount += Pic->SliceCount;
  K->Count++;
  return 1;
}

/* 段的公共头：段名取文件名去扩展名，尺寸与位深取首张图像的 SPS。 */
static inline void
VcfH264Common (VCF_H264_SEG *Seg, const char *Path, const uint8_t *Data, size_t Bytes, uint32_t FrameCount)
{
  const VPH_SPS *Sps;
  const VCF_H264_PIC *First;

  memset (&Seg->C, 0, sizeof (Seg->C));
  Seg->C.Codec = VCF_CODEC_H264;
  VdcSegmentName (Path, Seg->C.Name, sizeof (Seg->C.Name));
  First = &Seg->Pic[0];
  Sps   = (const VPH_SPS *)First->Pic.Sps;
  Seg->C.Width        = Sps->Width;
  Seg->C.Height       = Sps->Height;
  Seg->C.CodedWidth   = Sps->PicWidthInMbs * 16u;
  Seg->C.CodedHeight  = Sps->FrameHeightInMbs * 16u;
  Seg->C.BitDepth     = 8u + Sps->BitDepthLumaMinus8;
  Seg->C.FrameCount   = FrameCount;
  Seg->C.OutputCount  = 0u;
  Seg->C.SubSegments  = 1u;
  Seg->C.HasCrc       = 0u;
  Seg->C.Data         = (uint8_t *)Data;
  Seg->C.Bytes        = Bytes;
}

/*
 * 子段：IDR 处 SPS 的尺寸、位深或色度格式变化时另起一段，第一张图像总在第 0 段。调用方按图像数
 * 分配 SubStart 与 SubOf。返回 1 = 成功。
 */
static inline int
VcfH264SubSegments (VCF_H264_SEG *Seg)
{
  const VPH_SPS *Base;
  uint32_t       Count = Seg->C.FrameCount;
  uint32_t       I;

  if ((Count == 0u) || (Seg->SubStart == NULL) || (Seg->SubOf == NULL)) {
    return 0;
  }
  Base               = (const VPH_SPS *)Seg->Pic[0].Pic.Sps;
  Seg->C.SubSegments = 1u;
  Seg->SubStart[0]   = 0u;
  Seg->SubOf[0]      = 0u;
  for (I = 1u; I < Count; I++) {
    const VPH_SPS *Sps = (const VPH_SPS *)Seg->Pic[I].Pic.Sps;

    if ((Seg->Pic[I].Pic.Idr != 0u) &&
        ((Sps->Width != Base->Width) || (Sps->Height != Base->Height) ||
         (Sps->ChromaFormatIdc != Base->ChromaFormatIdc) ||
         (Sps->BitDepthLumaMinus8 != Base->BitDepthLumaMinus8) ||
         (Sps->BitDepthChromaMinus8 != Base->BitDepthChromaMinus8))) {
      Seg->SubStart[Seg->C.SubSegments] = I;
      Seg->C.SubSegments++;
      Base = Sps;
    }
    Seg->SubOf[I] = Seg->C.SubSegments - 1u;
  }
  return 1;
}

/*
 * 重解一张图像的全部片头，填 VPH_SLICE 表（新入口：MMCO 的整份命令表也读得完，本函数不用它）。
 * 扫描、-file 解码与建段的走读都经它，三处交给参考 DPB 的片头因此逐字相同。返回 VCF_PASS 或分类
 * 表的结论，失败时写一行原因（帧序号与字段、取值）。
 */
static inline uint32_t
VcfH264SliceHeaders (const VCF_H264_SEG *Seg, uint32_t Frame, uint8_t *Rbsp, size_t RbspCap,
                     VPH_SLICE *Slices, uint32_t *SliceCount, char *Why, size_t Cap)
{
  const VCS_PICTURE *Pic = &Seg->Pic[Frame].Pic;
  const VPH_SPS     *Sps = (const VPH_SPS *)Pic->Sps;
  const VPH_PPS     *Pps = (const VPH_PPS *)Pic->Pps;
  VPH_MARKING        Marking;
  uint32_t           J;

  *SliceCount = 0u;
  if (Pic->SliceCount > VPH_MAX_SLICES) {
    snprintf (Why, Cap, "frame %u has %u slice(s), at most %u are read", (unsigned)Frame,
              (unsigned)Pic->SliceCount, (unsigned)VPH_MAX_SLICES);
    return VCF_ERROR;
  }
  for (J = 0u; J < Pic->SliceCount; J++) {
    const VCS_SLICE_RANGE *R = &Pic->Slices[J];
    const uint8_t         *Nal = Seg->C.Data + R->StartCode;
    size_t                 StartBytes = (Nal[2] == 1u) ? 3u : 4u;
    int                    Rc;

    Rc = VphParseSliceHeaderNalEx (Nal + StartBytes, (size_t)R->Bytes - StartBytes, Rbsp, RbspCap, Sps,
                                   Pps, (uint32_t)R->StartCode, (uint32_t)R->Bytes, &Slices[J], &Marking);
    if (Rc != VPH_OK) {
      int Code = VcsFromH264 (Rc);

      /* VphParseSliceHeaderEx 的 UNSUPPORTED 只有一个来源：PPS 的 FMO（能力之外）。 */
      if (Code == VCS_ERR_UNSUPPORTED) {
        snprintf (Why, Cap, "frame %u slice %u: num_slice_groups_minus1=%u (VPH_ERR_UNSUPPORTED)",
                  (unsigned)Frame, (unsigned)J, (unsigned)Pps->NumSliceGroupsMinus1);
      } else {
        snprintf (Why, Cap, "frame %u slice %u: slice header returned %d", (unsigned)Frame, (unsigned)J,
                  Rc);
      }
      return VcfClassifyH264Parse (Code, "slice_header");
    }
  }
  *SliceCount = Pic->SliceCount;
  return VCF_PASS;
}

/*
 * 解码一侧的第二遍：与建段时的走读（VcfH264Walk*）同一份输入再走一遍输出 DPB，把每一步的撞出、
 * 丢弃与不存在帧数与建段表（Seg->Output、Seg->Dropped、Seg->NonExist）逐项比对。撞出与丢弃仍以
 * 建段表为准（哈希与输出序号不变），这一遍只作核对。走读在某一张停下时建段表退回解码次序
 * （Seg->OrderFallback），这种段不核。第一处不同即记 error：原因写解码序号、两边的撞出与丢弃
 * 单元号、以及两边的不存在帧数。
 *
 * 输出 DPB 要按"是否仍被参考"清帧缓冲，而这一位只能从参考 DPB 的表面号推。解码用的真实表面号会
 * 在帧还没输出时被后面的图像重用（-scan 不传 Held），拿它去推会把别的图像认成本帧；因此这一遍与
 * 走读一样自己发号（最小的、不在参考 DPB 里、也不被待输出的帧占着的号），号记在 Priv 里，供场对
 * 的第二场与"仍被参考"的推算使用。真实表面号与这一遍无关。
 */
typedef struct VCF_H264_CHECK {
  VCS_H264_OUTPUT      Out;          /* 输出 DPB，每个子段重新初始化 */
  const VCF_H264_UNIT *Units;
  uint32_t             UnitCount;
  uint32_t            *Priv;         /* 每个输出单元在这一遍里的表面号，UnitCount 项 */
  uint32_t             Avoid;        /* 本张图像自己的号：跳号取号时不能又分给不存在帧 */
  uint32_t             Surface;      /* 本张图像这一步用的号 */
  uint32_t             Map[128];     /* 真实表面号 → 这一遍的号（参考 DPB 按真实号存项） */
  const uint32_t      *Order;        /* 建段的输出次序表，OutputUnits 项 */
  uint32_t             OrderUnits;
  const uint8_t       *Dropped;      /* 建段的丢弃表，UnitCount 项 */
  const uint32_t      *NonExist;     /* 建段的每张之前的不存在帧数 */
  uint32_t             OrderSeen;    /* 已核过的次序表项数 */
  uint32_t             NonexistUnit; /* 不存在帧的单元号起点（与建段相同，从 UnitCount 起） */
  uint32_t             DropSeen;     /* 第二遍丢过的单元数，段末与丢弃表的总数比 */
  int                  Active;       /* 0 = 建段走读中途停下过，这一遍不核 */
  VCS_ERR              Err;
} VCF_H264_CHECK;

/* 把最多 4 个单元号写成 "a,b" 或 "-"，超出的写 ",..."。 */
static inline void
VcfH264CheckList (char *Text, size_t Cap, const uint32_t *Units, uint32_t Count)
{
  size_t   Used;
  uint32_t I;

  if (Cap == 0u) {
    return;
  }
  if (Count == 0u) {
    snprintf (Text, Cap, "-");
    return;
  }
  Used    = 0u;
  Text[0] = 0;
  for (I = 0u; (I < Count) && (I < 4u) && ((Used + 16u) < Cap); I++) {
    int Wrote = snprintf (Text + Used, Cap - Used, "%s%u", (I == 0u) ? "" : ",", (unsigned)Units[I]);

    if (Wrote <= 0) {
      break;
    }
    Used += (size_t)Wrote;
  }
  if ((Count > 4u) && ((Used + 4u) < Cap)) {
    snprintf (Text + Used, Cap - Used, ",...");
  }
}

/* 启动第二遍：记下建段的三张表，给每个输出单元一份号位。分配失败时只置 Active 为 0（不核）。 */
static inline uint32_t
VcfH264CheckStart (VCF_H264_CHECK *C, const VCF_H264_SEG *Seg)
{
  memset (C, 0, sizeof (*C));
  C->Units        = Seg->Units;
  C->UnitCount    = Seg->UnitCount;
  C->Order        = Seg->Output;
  C->OrderUnits   = Seg->OutputUnits;
  C->Dropped      = Seg->Dropped;
  C->NonExist     = Seg->NonExist;
  C->NonexistUnit = Seg->UnitCount;
  C->Active       = (Seg->OrderFallback == 0u) ? 1 : 0;
  VcsErrClear (&C->Err);
  if (C->Active == 0) {
    return VCF_PASS;
  }
  C->Priv = (uint32_t *)malloc (C->UnitCount * sizeof (C->Priv[0]));
  if (C->Priv == NULL) {
    return VCF_ERROR;
  }
  for (C->OrderSeen = 0u; C->OrderSeen < C->UnitCount; C->OrderSeen++) {
    C->Priv[C->OrderSeen] = VCF_NO_INDEX;
  }
  for (C->OrderSeen = 0u; C->OrderSeen < 128u; C->OrderSeen++) {
    C->Map[C->OrderSeen] = VCF_NO_INDEX;
  }
  C->OrderSeen = 0u;
  return VCF_PASS;
}

static inline void
VcfH264CheckFree (VCF_H264_CHECK *C)
{
  free (C->Priv);
  C->Priv = NULL;
}

/* 一个子段重新初始化输出 DPB（大小由该子段的 SPS 按 A.3.1 算）。 */
static inline void
VcfH264CheckDpb (VCF_H264_CHECK *C, const VPH_SPS *Sps)
{
  if (C->Active != 0) {
    VcsH264OutputInit (&C->Out, (uint32_t)VphDpbSizeFrames (Sps, NULL));
  }
}

/* 这一遍的号：最小的、既不在参考 DPB 里也不被待输出的帧占着、又不是 Avoid 的号（与走读同一规则）。 */
static inline int
VcfH264CheckFreeSurface (VCF_H264_CHECK *C, const VPH_DPB *Dpb, uint32_t *Out)
{
  uint32_t Used[VPH_MAX_DPB];
  uint32_t UsedCount = VphRefSurfaces (Dpb, Used);
  uint32_t S;
  uint32_t I;

  for (S = 0u; S < 128u; S++) {
    int Busy = (S == C->Avoid) ? 1 : 0;

    for (I = 0u; (Busy == 0) && (I < UsedCount); I++) {
      if (Used[I] == S) {
        Busy = 1;
      }
    }
    for (I = 0u; (Busy == 0) && (I < C->Out.Count); I++) {
      if (C->Out.Buf[I].Aux == S) {
        Busy = 1;
      }
    }
    if (Busy == 0) {
      *Out = S;
      return 1;
    }
  }
  return 0;
}

/*
 * 参考位按参考 DPB 现在的状态重算，与 VcfH264WalkSyncRef 同一套，只是参考 DPB 的项按真实表面号
 * 存（第 8.2.5 节），要经 Map 换成这一遍的号：真实表面号只在它离开参考 DPB 之后才会被重用，
 * 因此表里那一项就是现在占着这块表面的那一张图像。
 */
static inline void
VcfH264CheckSyncRef (VCF_H264_CHECK *C, const VPH_DPB *Dpb)
{
  uint32_t Used[VPH_MAX_DPB];
  uint32_t UsedCount = VphRefSurfaces (Dpb, Used);
  uint32_t I;
  uint32_t J;

  for (I = 0u; I < C->Out.Count; I++) {
    int InRef = 0;

    for (J = 0u; J < UsedCount; J++) {
      if ((Used[J] < 128u) && (C->Map[Used[J]] == C->Out.Buf[I].Aux)) {
        InRef = 1;
        break;
      }
    }
    C->Out.Buf[I].Ref = (InRef != 0) ? 1u : 0u;
  }
}

/* 一步的撞出与丢弃与建段表比对：撞出要等于次序表接下来的几项，丢弃的单元必须在丢弃表里。 */
static inline uint32_t
VcfH264CheckStep (VCF_H264_CHECK *C, const VCS_H264_OUT_STEP *Step, uint32_t Frame, char *Why, size_t Cap)
{
  uint32_t TableNext[4];
  uint32_t TableNextCount = 0u;
  uint32_t TableDrop[4];
  uint32_t TableDropCount = 0u;
  char     Emit[64];
  char     Drop[64];
  char     Next[64];
  char     Marked[64];
  uint32_t I;
  int      Bad = 0;

  for (I = 0u; (I < Step->EmitCount) && (Bad == 0); I++) {
    if ((C->OrderSeen + I >= C->OrderUnits) || (C->Order[C->OrderSeen + I] != Step->Emit[I])) {
      Bad = 1;
    }
  }
  for (I = 0u; I < Step->EmitCount; I++) {
    if ((C->OrderSeen + I < C->OrderUnits) && (TableNextCount < 4u)) {
      TableNext[TableNextCount] = C->Order[C->OrderSeen + I];
      TableNextCount++;
    }
  }
  for (I = 0u; I < Step->DropCount; I++) {
    uint32_t U = Step->Drop[I];

    if ((U >= C->UnitCount) || (C->Dropped[U] == 0u)) {
      Bad = 1;
    } else if (TableDropCount < 4u) {
      TableDrop[TableDropCount] = U;
      TableDropCount++;
    }
  }
  if (Bad == 0) {
    C->OrderSeen += Step->EmitCount;
    C->DropSeen  += Step->DropCount;
    return VCF_PASS;
  }
  VcfH264CheckList (Emit, sizeof (Emit), Step->Emit, Step->EmitCount);
  VcfH264CheckList (Drop, sizeof (Drop), Step->Drop, Step->DropCount);
  VcfH264CheckList (Next, sizeof (Next), TableNext, TableNextCount);
  VcfH264CheckList (Marked, sizeof (Marked), TableDrop, TableDropCount);
  snprintf (Why, Cap, "decode index %u: the second output pass emitted {%s} and dropped {%s}; the segment order "
            "table has {%s} next in the output order and marks dropped {%s}", (unsigned)Frame, Emit, Drop, Next,
            Marked);
  return VCF_ERROR;
}

/* 一张图像解码之前：定下它在这一遍里的号（场对的第二场取第一场那个号），再把它排除在跳号取号之外。 */
static inline uint32_t
VcfH264CheckBegin (VCF_H264_CHECK *C, const VCF_H264_SEG *Seg, uint32_t Frame, const VPH_DPB *Dpb, char *Why,
                   size_t Cap)
{
  uint32_t Unit;

  if (C->Active == 0) {
    return VCF_PASS;
  }
  Unit = Seg->UnitOf[Frame];
  if (C->Units[Unit].Second == Frame) {
    C->Surface = C->Priv[Unit];
    C->Avoid   = VCF_NO_INDEX;
    return VCF_PASS;
  }
  if (VcfH264CheckFreeSurface (C, Dpb, &C->Surface) == 0) {
    snprintf (Why, Cap, "decode index %u: all 128 surface number(s) of the second pass are held by the reference "
              "DPB or by frame(s) not yet output", (unsigned)Frame);
    return VCF_ERROR;
  }
  C->Priv[Unit] = C->Surface;
  C->Avoid      = C->Surface;
  return VCF_PASS;
}

/* 跳号新加的不存在帧（C.4.2）：只核它带来的撞出与丢弃，本张的不存在帧数在
   VcfH264CheckPicture 里比。 */
static inline uint32_t
VcfH264CheckNonExist (VCF_H264_CHECK *C, const VPH_DPB *Dpb, uint32_t Frame, uint32_t RealSurface,
                      char *Why, size_t Cap)
{
  VCS_H264_OUT_IN   In;
  VCS_H264_OUT_STEP Step;
  uint32_t          Surface;

  if (C->Active == 0) {
    return VCF_PASS;
  }
  if (VcfH264CheckFreeSurface (C, Dpb, &Surface) == 0) {
    snprintf (Why, Cap, "decode index %u: all 128 surface number(s) of the second pass are held by the reference "
              "DPB or by frame(s) not yet output", (unsigned)Frame);
    return VCF_ERROR;
  }
  if (RealSurface < 128u) {
    C->Map[RealSurface] = Surface;
  }
  VcfH264CheckSyncRef (C, Dpb);
  memset (&In, 0, sizeof (In));
  In.Kind = VCS_H264_OUT_KIND_NONEXIST;
  In.Unit = C->NonexistUnit;
  In.Ref  = 1u;
  In.Aux  = Surface;
  C->NonexistUnit++;
  if (VcsH264OutputStep (&C->Out, &In, &Step, &C->Err) != VCS_OK) {
    snprintf (Why, Cap, "decode index %u: the output DPB could not store a non-existing frame: %s=%u",
              (unsigned)Frame, (C->Err.Field != NULL) ? C->Err.Field : "output dpb", (unsigned)C->Err.Value);
    return VCF_ERROR;
  }
  return VcfH264CheckStep (C, &Step, Frame, Why, Cap);
}

/*
 * 一张图像（C.4.4 与 C.4.5）：先比本张之前新加的不存在帧数，再走一步输出 DPB 并比对撞出与丢弃。
 * 不存在帧数取取号回调数出来的 NewNonExist：VPH_PICTURE_INFO 的 NewNonExistingCount 与两张表都
 * 只到 VPH_MAX_DPB 项，一张图的跳号超过 16 个时它是截断的，只有回调知道真实个数。
 */
static inline uint32_t
VcfH264CheckPicture (VCF_H264_CHECK *C, const VCF_H264_SEG *Seg, uint32_t Frame, uint32_t RealSurface,
                     uint32_t NewNonExist, const VPH_PICTURE_INFO *Info, const VPH_DPB *Dpb, char *Why,
                     size_t Cap)
{
  VCS_H264_OUT_IN    In;
  VCS_H264_OUT_STEP  Step;
  const VCS_PICTURE *Pic;
  uint32_t           Unit;

  if ((C->Active == 0) || (Frame >= Seg->C.FrameCount)) {
    return VCF_PASS;
  }
  if (NewNonExist != C->NonExist[Frame]) {
    snprintf (Why, Cap, "decode index %u: %u non-existing frame(s) were counted during the build and %u now",
              (unsigned)Frame, (unsigned)C->NonExist[Frame], (unsigned)NewNonExist);
    return VCF_ERROR;
  }
  Unit = Seg->UnitOf[Frame];
  Pic  = &Seg->Pic[Frame].Pic;
  if (RealSurface < 128u) {
    C->Map[RealSurface] = C->Surface;
  }
  VcfH264CheckSyncRef (C, Dpb);
  memset (&In, 0, sizeof (In));
  In.Kind                    = VCS_H264_OUT_KIND_PICTURE;
  In.Unit                    = Unit;
  In.Ref                     = Info->RefPic;
  In.Idr                     = Info->Idr;
  In.NoOutputOfPriorPicsFlag = Info->NoOutputOfPriorPics;
  In.Mmco5                   = Info->HasMmco5;
  In.SecondField             = (C->Units[Unit].Second == Frame) ? 1u : 0u;
  In.Aux                     = C->Surface;
  if (Pic->FieldPicFlag == 0u) {
    /* 帧与互补场对的 PicOrderCnt( ) 取两场较小值（第 8.2.1 节式 8-1；含 MMCO5 的图像已归零） */
    In.Poc = (Info->TopFieldOrderCnt < Info->BottomFieldOrderCnt) ? Info->TopFieldOrderCnt
                                                                 : Info->BottomFieldOrderCnt;
  } else {
    In.Poc = (Pic->BottomFieldFlag != 0u) ? Info->BottomFieldOrderCnt : Info->TopFieldOrderCnt;
  }
  if (VcsH264OutputStep (&C->Out, &In, &Step, &C->Err) != VCS_OK) {
    snprintf (Why, Cap, "decode index %u: the output DPB could not store the picture: %s=%u", (unsigned)Frame,
              (C->Err.Field != NULL) ? C->Err.Field : "output dpb", (unsigned)C->Err.Value);
    return VCF_ERROR;
  }
  return VcfH264CheckStep (C, &Step, Frame, Why, Cap);
}

/* 子段结束：撞完再比对；Last 不为 0 时再核次序表与丢弃表是否都核过。Frame 只用于原因行。 */
static inline uint32_t
VcfH264CheckFlush (VCF_H264_CHECK *C, const VCF_H264_SEG *Seg, uint32_t Frame, uint32_t Last, char *Why,
                   size_t Cap)
{
  VCS_H264_OUT_STEP Step;
  uint32_t          Total = 0u;
  uint32_t          I;
  uint32_t          Rc;

  if (C->Active == 0) {
    return VCF_PASS;
  }
  if (VcsH264OutputFlush (&C->Out, &Step, &C->Err) != VCS_OK) {
    snprintf (Why, Cap, "decode index %u: the output DPB could not be emptied at the end of a sub-segment: %s=%u",
              (unsigned)Frame, (C->Err.Field != NULL) ? C->Err.Field : "output dpb", (unsigned)C->Err.Value);
    return VCF_ERROR;
  }
  Rc = VcfH264CheckStep (C, &Step, Frame, Why, Cap);
  if ((Rc != VCF_PASS) || (Last == 0u)) {
    return Rc;
  }
  if (C->OrderSeen != Seg->OutputUnits) {
    snprintf (Why, Cap, "decode index %u: the second output pass emitted %u of the %u output unit(s) of the "
              "segment order table", (unsigned)Frame, (unsigned)C->OrderSeen, (unsigned)Seg->OutputUnits);
    return VCF_ERROR;
  }
  for (I = 0u; I < Seg->UnitCount; I++) {
    if (Seg->Dropped[I] != 0u) {
      Total++;
    }
  }
  if (C->DropSeen != Total) {
    snprintf (Why, Cap, "decode index %u: the second output pass dropped %u output unit(s), the segment drop "
              "table marks %u", (unsigned)Frame, (unsigned)C->DropSeen, (unsigned)Total);
    return VCF_ERROR;
  }
  return VCF_PASS;
}

/*
 * 给不存在帧取表面号的现场（8.2.5.2 的跳号帧：不解码，但要占一块表面才能写进 RefFrameList）。
 * Held 是尚未输出的帧占着的表面（表面号 + 1），按解码序号 First～Last-1 编下标；扫描与建段的走读
 * 不输出，Held 传 NULL、First 与 Last 传 0。Avoid 是本张图像自己已经占下的号：它还没进参考 DPB，
 * 取号时不能又分给不存在帧。NewCount 与头几对（frame_num、表面号）由取号回调数出来，供调用方写
 * INFO 行；一张图像新加的帧可能多于 8 个，其后只计数。
 */
#define VCF_H264_INFO_PAIRS 8u

typedef struct {
  const VPH_DPB *Dpb;
  const uint8_t *Held;
  uint32_t       First;
  uint32_t       Last;
  uint32_t       SurfaceCount;
  uint32_t       Avoid;
  uint32_t       NewCount;
  uint32_t       NewFrameNum[VCF_H264_INFO_PAIRS];
  uint32_t       NewSurface[VCF_H264_INFO_PAIRS];
  uint32_t       Decode;                        /* 正在解的这一张的解码序号（原因行用） */
  VCF_H264_CHECK *Check;                        /* 第二遍的核对状态；NULL = 不核 */
  char           Why[256];
} VCF_H264_SURFACES;

/*
 * 给下一张图像挑一块表面，-h264 -file、-scan 与建段的走读共用：取最小的、既不在这一个子段的参考
 * DPB 里、也不被尚未输出的帧占着、也不是本张图像自己已经占下的号（Avoid；没有时传 VCF_NO_INDEX）。
 * 真实驱动不会把仍被参考的表面当输出；表面号与 DPB 里的某个参考相同时，库按"参考就是当前帧"写
 * POC 高位。找不到时返回 0 并写出原因（解码序号、DPB 项数、表面数）。
 */
static inline int
VcfH264PickSurfaceExcept (const VPH_DPB *Dpb, const uint8_t *Held, uint32_t First, uint32_t Last,
                          uint32_t Decode, uint32_t SurfaceCount, uint32_t Avoid, uint32_t *Out,
                          char *Why, size_t Cap)
{
  uint32_t S;
  uint32_t I;

  for (S = 0u; S < SurfaceCount; S++) {
    int Busy = (S == Avoid) ? 1 : 0;

    for (I = 0u; (Busy == 0) && (I < Dpb->Count); I++) {
      if (Dpb->Entry[I].SurfaceIndex == S) {
        Busy = 1;
      }
    }
    for (I = First; (Busy == 0) && (Held != NULL) && (I < Last); I++) {
      if ((I != Decode) && ((uint32_t)Held[I - First] == (S + 1u))) {
        Busy = 1;
      }
    }
    if (Busy == 0) {
      *Out = S;
      return 1;
    }
  }
  snprintf (Why, Cap, "decode index %u: all %u surface(s) are held by the reference DPB (%u entries) or by "
            "frame(s) not yet output", (unsigned)Decode, (unsigned)SurfaceCount, (unsigned)Dpb->Count);
  return 0;
}

/* 同上，不排除任何号（本张图像还没有取号时用它）。 */
static inline int
VcfH264PickSurface (const VPH_DPB *Dpb, const uint8_t *Held, uint32_t First, uint32_t Last,
                    uint32_t Decode, uint32_t SurfaceCount, uint32_t *Out, char *Why, size_t Cap)
{
  return VcfH264PickSurfaceExcept (Dpb, Held, First, Last, Decode, SurfaceCount, VCF_NO_INDEX, Out, Why,
                                   Cap);
}

/* 参考 DPB 的取号回调（VPH_PICK_SURFACE）：不存在帧按 VcfH264PickSurfaceExcept 取号并记下头几对。 */
static inline int
VcfH264PickFrame (void *User, uint32_t FrameNum, uint32_t *Surface)
{
  VCF_H264_SURFACES *K = (VCF_H264_SURFACES *)User;

  if (VcfH264PickSurfaceExcept (K->Dpb, K->Held, K->First, K->Last, FrameNum, K->SurfaceCount, K->Avoid,
                                Surface, K->Why, sizeof (K->Why)) == 0) {
    return VPH_ERR_RANGE;   /* 调用方按 K->Why 写原因 */
  }
  if (K->NewCount < VCF_H264_INFO_PAIRS) {
    K->NewFrameNum[K->NewCount] = FrameNum;
    K->NewSurface[K->NewCount]  = *Surface;
  }
  K->NewCount++;
  /* 第二遍：这张不存在帧按 C.4.2 存进输出 DPB，它的撞出与丢弃要与建段表相同 */
  if ((K->Check != NULL) &&
      (VcfH264CheckNonExist (K->Check, K->Dpb, K->Decode, *Surface, K->Why, sizeof (K->Why)) !=
       VCF_PASS)) {
    return VPH_ERR_RANGE;
  }
  return VPH_OK;
}

/* 走读的一张图像：参考 DPB 的新入口要的输入（SPS、PPS、片表、命令表）与它所属的输出单元。 */
typedef struct {
  const VPH_SPS     *Sps;
  const VPH_PPS     *Pps;
  const VPH_SLICE   *Slices;
  uint32_t           SliceCount;
  const VPH_MARKING *Marking;
  uint32_t           Unit;         /* 输出单元号：互补场对的两场同号 */
  uint32_t           SecondField;  /* 本张是互补场对的第二场（由单元表定，表面号随第一场） */
} VCF_H264_ITEM;

/*
 * 建段时的走读：参考 DPB（vdecprobe_h264.h 的新入口，第 8.2.5 节）与输出 DPB（附录 C.4）同步走一遍，
 * 得到输出单元的次序表与丢弃表。表面号用只计数的假取号回调，跳号新加的不存在帧各占一个不重复的号。
 * 表都由调用方分配，Order 的项数按图像数给（输出单元的个数不超过它）。
 */
typedef struct {
  VPH_DPB          Dpb;           /* 参考 DPB，每个子段重新初始化 */
  VCS_H264_OUTPUT  Out;           /* 输出 DPB，每个子段重新初始化 */
  VCF_H264_UNIT   *Units;         /* 输出单元表：Surface 一项写走读分到的表面号 */
  uint32_t         UnitCount;
  uint8_t         *Dropped;       /* 每个输出单元是否被丢弃 */
  uint32_t        *Order;         /* 输出次序的输出单元号 */
  uint32_t         OrderCount;
  uint32_t         OrderCap;
  uint32_t         NonexistUnit;  /* 下一个不存在帧占用的单元号，从 UnitCount 起（不占输出序号） */
  uint32_t         Avoid;         /* 本张图像已经占下的表面号：跳号取号时不能分给不存在帧 */
  uint32_t         NewCount;      /* 本张图像触发的不存在帧数 */
  int              Fail;          /* 不为 0 时 Err 是第一个失败 */
  VCS_ERR          Err;
} VCF_H264_WALK;

/* 撞出、直接输出与丢弃记进次序表与丢弃表。 */
static inline int
VcfH264WalkRecord (VCF_H264_WALK *W, const VCS_H264_OUT_STEP *Step, VCS_ERR *Err)
{
  uint32_t I;

  for (I = 0u; I < Step->EmitCount; I++) {
    if (W->OrderCount >= W->OrderCap) {
      VcsErrSet (Err, VCS_ERR_SMALL, "output order capacity", W->OrderCap);
      return VCS_ERR_SMALL;
    }
    W->Order[W->OrderCount] = Step->Emit[I];
    W->OrderCount++;
  }
  for (I = 0u; I < Step->DropCount; I++) {
    if (Step->Drop[I] < W->UnitCount) {
      W->Dropped[Step->Drop[I]] = 1u;
    }
  }
  return VCS_OK;
}

/*
 * 走读用的假表面号：取最小的、既不在参考 DPB 里也不被输出 DPB 里的单元占着的号。走的规则与 -file
 * 相同，但号不必落在表面池的 16 块之内：走读不解码、不读回，号的用途只有两条——写进 RefFrameList
 * （第 8.2.4 节的参考表），以及让参考 DPB 认出同一帧的第二场（VphDpbPairIndex 按表面号配对）。
 * 上限取 DXVA 表面号的 128（VphDecodePictureEx 的检查）。真正的取号、取不到时的 error 行留给
 * -scan 与 -file 的 VcfH264PickSurface。
 */
static inline int
VcfH264WalkFreeSurface (const VCF_H264_WALK *W, uint32_t *Out)
{
  uint32_t S;
  uint32_t I;

  for (S = 0u; S < 128u; S++) {
    int Busy = 0;

    for (I = 0u; (Busy == 0) && (I < W->Dpb.Count); I++) {
      if (W->Dpb.Entry[I].SurfaceIndex == S) {
        Busy = 1;
      }
    }
    if (S == W->Avoid) {
      continue;
    }
    for (I = 0u; (Busy == 0) && (I < W->UnitCount); I++) {
      if ((W->Units[I].Surface == S) && (VcsH264OutFind (&W->Out, I) < W->Out.Count)) {
        Busy = 1;
      }
    }
    if (Busy == 0) {
      *Out = S;
      return 1;
    }
  }
  return 0;
}

/*
 * 参考位按参考 DPB 现在的状态重算：帧缓冲的 Aux 是它占的表面号（第 8.2.5 节），表面号还在参考 DPB
 * 里就被参考，离开了就不再被参考。跳号时滑动窗口在同一张图像里连着释放好几帧（第 8.2.5.2 节），每
 * 存一个不存在帧之前都要重算一次，否则这几帧会在输出 DPB 里挂到下一次标记。
 */
static inline void
VcfH264WalkSyncRef (VCF_H264_WALK *W)
{
  uint32_t Used[VPH_MAX_DPB];
  uint32_t UsedCount = VphRefSurfaces (&W->Dpb, Used);
  uint32_t I;
  uint32_t J;

  for (I = 0u; I < W->Out.Count; I++) {
    int InRef = 0;

    for (J = 0u; J < UsedCount; J++) {
      if (Used[J] == W->Out.Buf[I].Aux) {
        InRef = 1;
        break;
      }
    }
    W->Out.Buf[I].Ref = (InRef != 0) ? 1u : 0u;
  }
}

/*
 * 只计数的假取号回调（建段走读用）：不存在帧不占真实表面池，号从 VcfH264WalkFreeSurface 取；每个
 * 不存在帧按 C.4.2 作为独立的一步存进输出 DPB，早于它所跟随的那张图像的 C.4.4 与 C.4.5。
 */
static inline int
VcfH264WalkPick (void *User, uint32_t FrameNum, uint32_t *Surface)
{
  VCF_H264_WALK     *W = (VCF_H264_WALK *)User;
  VCS_H264_OUT_IN    In;
  VCS_H264_OUT_STEP  Step;

  (void)FrameNum;
  if (VcfH264WalkFreeSurface (W, Surface) == 0) {
    VcsErrSet (&W->Err, VCS_ERR_SMALL, "surface pool", 128u);
    W->Fail = 1;
    return VPH_ERR_RANGE;
  }
  VcfH264WalkSyncRef (W);
  memset (&In, 0, sizeof (In));
  In.Kind = VCS_H264_OUT_KIND_NONEXIST;
  In.Unit = W->NonexistUnit;
  In.Poc  = 0;   /* 不存在帧不待输出，POC 不参与撞出 */
  In.Ref  = 1u;
  In.Aux  = *Surface;
  W->NonexistUnit++;
  if ((VcsH264OutputStep (&W->Out, &In, &Step, &W->Err) != VCS_OK) ||
      (VcfH264WalkRecord (W, &Step, &W->Err) != VCS_OK)) {
    W->Fail = 1;
    return VPH_ERR_RANGE;
  }
  W->NewCount++;
  return VPH_OK;
}

/*
 * 走读一张图像：参考 DPB 走一步（第 8.2.5 节；跳号新加的不存在帧同时存进输出 DPB），再按附录 C.4
 * 走输出 DPB 的一步（C.4.4 的移除与 C.4.5 的标记与存入）。返回 VCF_PASS 或分类表的结论，失败时写
 * 一行原因。NonExist[Frame] 记本张触发的不存在帧数，供解码一侧核对两遍走读是否一致。
 */
static inline uint32_t
VcfH264WalkPicture (VCF_H264_WALK *W, const VCF_H264_ITEM *Item, uint32_t Frame, uint32_t *NonExist,
                    char *Why, size_t Cap)
{
  DXVA_PicParams_H264    Params;
  DXVA_Qmatrix_H264      Qm;
  DXVA_Slice_H264_Short  Short[VPH_MAX_SLICES];
  VPH_PICTURE_INFO       Info;
  VCS_H264_OUT_IN        In;
  VCS_H264_OUT_STEP      Step;
  uint32_t               Surface;
  int                    Rc;

  if (Item->SecondField != 0u) {
    Surface = W->Units[Item->Unit].Surface;
    W->Avoid = VCF_NO_INDEX;
  } else if (VcfH264WalkFreeSurface (W, &Surface) == 0) {
    snprintf (Why, Cap, "frame %u: all 128 surface number(s) of the walk are held by the reference DPB or "
              "by frame(s) not yet output", (unsigned)Frame);
    return VCF_ERROR;
  } else {
    W->Avoid = Surface;   /* 本张自己的号还没进参考 DPB，跳号取号时要排除它 */
  }
  W->NewCount = 0u;
  Rc = VphDecodePictureEx (&W->Dpb, Item->Sps, Item->Pps, Item->Slices, Item->SliceCount, Surface,
                          Item->Marking, VcfH264WalkPick, W, &Params, &Qm, Short, &Info);
  if (W->Fail != 0) {
    snprintf (Why, Cap, "frame %u: %s=%u (%s)", (unsigned)Frame,
              (W->Err.Field != NULL) ? W->Err.Field : "output dpb", (unsigned)W->Err.Value,
              "the output DPB could not store the picture");
    return VCF_ERROR;
  }
  if (Rc != VPH_OK) {
    if (Rc == VPH_ERR_GAP) {
      snprintf (Why, Cap, "frame %u: frame_num=%u after PrevRefFrameNum=%u "
                "(gaps_in_frame_num_value_allowed_flag=0)", (unsigned)Frame,
                (unsigned)Info.GapFrameNum, (unsigned)Info.GapPrevRefFrameNum);
    } else if ((Rc == VPH_ERR_STATE) && (Info.ErrorOp != 0u)) {
      snprintf (Why, Cap, "frame %u: memory_management_control_operation %u found no picture "
                "picNumX/LongTermPicNum=%d at frame_num=%u", (unsigned)Frame, (unsigned)Info.ErrorOp,
                (int)Info.ErrorPicNum, (unsigned)Info.ErrorFrameNum);
    } else {
      snprintf (Why, Cap, "frame %u: decode picture returned %d", (unsigned)Frame, Rc);
    }
    return VcfClassifyH264Decode (Rc, Item->Sps, Item->Pps);
  }
  /* 输出单元怎样并场对由单元表定（VcfH264Units）：非参考的两个场也是一个输出单元，而参考 DPB 的
     第二场只认参考场（第 8.2.5 节），两者不必一致。本张的表面号已按单元对齐，这里只把单元表的口径
     报给输出 DPB。 */
  W->Units[Item->Unit].Surface = Surface;
  NonExist[Frame]              = W->NewCount;

  VcfH264WalkSyncRef (W);
  memset (&In, 0, sizeof (In));
  In.Kind       = VCS_H264_OUT_KIND_PICTURE;
  In.Unit       = Item->Unit;
  In.Ref        = Info.RefPic;
  In.Idr        = Info.Idr;
  In.NoOutputOfPriorPicsFlag = Info.NoOutputOfPriorPics;
  In.Mmco5      = Info.HasMmco5;
  In.SecondField = Item->SecondField;
  In.Aux        = Surface;
  if (Item->Slices[0].FieldPicFlag == 0u) {
    /* 帧与互补场对的 PicOrderCnt( ) 取两场较小值（第 8.2.1 节式 8-1；含 MMCO5 的图像已归零） */
    In.Poc = (Info.TopFieldOrderCnt < Info.BottomFieldOrderCnt) ? Info.TopFieldOrderCnt
                                                               : Info.BottomFieldOrderCnt;
  } else {
    In.Poc = (Item->Slices[0].BottomFieldFlag != 0u) ? Info.BottomFieldOrderCnt : Info.TopFieldOrderCnt;
  }
  if ((VcsH264OutputStep (&W->Out, &In, &Step, &W->Err) != VCS_OK) ||
      (VcfH264WalkRecord (W, &Step, &W->Err) != VCS_OK)) {
    snprintf (Why, Cap, "frame %u: %s=%u (%s)", (unsigned)Frame,
              (W->Err.Field != NULL) ? W->Err.Field : "output dpb", (unsigned)W->Err.Value,
              "the output DPB could not store the picture");
    return VCF_ERROR;
  }
  return VCF_PASS;
}

/*
 * 建段时的次序表：先切子段，再把解码序的图像并成输出单元（VcfH264Units），最后按附录 C.4 走一遍
 * （VcfH264WalkPicture，每个子段重新初始化两个 DPB，切之前先把上一子段撞空）。得到 Seg->Output
 * （输出次序的单元号，OutputUnits 项）、Seg->Dropped（每个单元是否被丢弃）与 Seg->NonExist（每张
 * 图像之前新加的不存在帧数）。返回 VCF_PASS 或分类表的结论，失败时写一行原因。
 * Rbsp 的容量须不小于整段码流加 1（重解片头用）。
 */
static inline uint32_t
VcfH264OrderAndSplit (VCF_H264_SEG *Seg, uint8_t *Rbsp, size_t RbspCap, char *Why, size_t Cap)
{
  VCF_H264_FIELD  *Fields = NULL;
  VCF_H264_WALK    W;
  VCF_H264_ITEM    Item;
  VCS_H264_OUT_STEP Step;
  VPH_SLICE        Slices[VPH_MAX_SLICES];
  uint32_t         Count = Seg->C.FrameCount;
  uint32_t         Dropped = 0u;
  uint32_t         WalkFailed = 0u;
  uint32_t         Sub;
  uint32_t         Frame;
  uint32_t         I;
  uint32_t         Rc;

  Seg->SubStart = (uint32_t *)calloc (Count, sizeof (Seg->SubStart[0]));
  Seg->SubOf    = (uint32_t *)calloc (Count, sizeof (Seg->SubOf[0]));
  Seg->UnitOf   = (uint32_t *)calloc (Count, sizeof (Seg->UnitOf[0]));
  Seg->NonExist = (uint32_t *)calloc (Count, sizeof (Seg->NonExist[0]));
  Seg->Output   = (uint32_t *)calloc (Count, sizeof (Seg->Output[0]));
  Seg->Units    = (VCF_H264_UNIT *)calloc (Count, sizeof (Seg->Units[0]));
  Fields        = (VCF_H264_FIELD *)calloc (Count, sizeof (Fields[0]));
  if ((Seg->SubStart == NULL) || (Seg->SubOf == NULL) || (Seg->UnitOf == NULL) ||
      (Seg->NonExist == NULL) || (Seg->Output == NULL) || (Seg->Units == NULL) || (Fields == NULL)) {
    snprintf (Why, Cap, "malloc failed for the output, unit and sub-segment tables of %u picture(s)",
              (unsigned)Count);
    free (Fields);
    return VCF_ERROR;
  }
  if (VcfH264SubSegments (Seg) == 0) {
    snprintf (Why, Cap, "the segment has no picture or no sub-segment table");
    free (Fields);
    return VCF_ERROR;
  }
  for (Frame = 0u; Frame < Count; Frame++) {
    if (VcfH264FieldInfo (Seg, Frame, Rbsp, &Fields[Frame], Why, Cap) == 0) {
      free (Fields);
      return VCF_ERROR;
    }
  }
  Seg->UnitCount = VcfH264Units (Seg, Fields, Seg->Units, Count, Seg->UnitsNote, sizeof (Seg->UnitsNote));
  free (Fields);
  if (Seg->UnitCount == VCF_NO_INDEX) {
    snprintf (Why, Cap, "%s", Seg->UnitsNote);
    Seg->UnitCount = 0u;
    return VCF_ERROR;
  }
  Seg->Dropped = (uint8_t *)calloc (Seg->UnitCount, sizeof (Seg->Dropped[0]));
  if (Seg->Dropped == NULL) {
    snprintf (Why, Cap, "malloc failed for the drop table of %u output unit(s)", (unsigned)Seg->UnitCount);
    return VCF_ERROR;
  }
  for (I = 0u; I < Seg->UnitCount; I++) {
    Seg->UnitOf[Seg->Units[I].First] = I;
    if (Seg->Units[I].Second != VCF_NO_INDEX) {
      Seg->UnitOf[Seg->Units[I].Second] = I;
    }
    Seg->Units[I].Surface = VCF_NO_INDEX;   /* 走读时填真号，-scan 与 -file 各按自己的子段重取 */
  }

  memset (&W, 0, sizeof (W));
  W.Units       = Seg->Units;
  W.UnitCount   = Seg->UnitCount;
  W.Dropped     = Seg->Dropped;
  W.Order       = Seg->Output;
  W.OrderCap    = Count;
  W.NonexistUnit = Seg->UnitCount;
  VcsErrClear (&W.Err);
  for (Sub = 0u; Sub < Seg->C.SubSegments; Sub++) {
    const VPH_SPS *Sps = (const VPH_SPS *)Seg->Pic[Seg->SubStart[Sub]].Pic.Sps;
    uint32_t       First = Seg->SubStart[Sub];
    uint32_t       Last = (Sub + 1u < Seg->C.SubSegments) ? Seg->SubStart[Sub + 1u] : Count;

    VphDpbInit (&W.Dpb);
    VcsH264OutputInit (&W.Out, (uint32_t)VphDpbSizeFrames (Sps, NULL));
    for (Frame = First; Frame < Last; Frame++) {
      const VCS_PICTURE *Pic = &Seg->Pic[Frame].Pic;

      Item.Sps         = (const VPH_SPS *)Pic->Sps;
      Item.Pps         = (const VPH_PPS *)Pic->Pps;
      Item.Slices      = Slices;
      Item.Marking     = &Pic->Marking;
      Item.Unit        = Seg->UnitOf[Frame];
      Item.SecondField = (Seg->Units[Item.Unit].Second == Frame) ? 1u : 0u;
      Rc = VcfH264SliceHeaders (Seg, Frame, Rbsp, RbspCap, Slices, &Item.SliceCount, Why, Cap);
      if (Rc != VCF_PASS) {
        WalkFailed = 1;
        break;
      }
      Rc = VcfH264WalkPicture (&W, &Item, Frame, Seg->NonExist, Why, Cap);
      if (Rc != VCF_PASS) {
        WalkFailed = 1;
        break;
      }
    }
    if (WalkFailed != 0u) {
      break;
    }
    /* 子段结束：撞出到没有待输出的帧缓冲（尺寸变化处输出状态机重新开始，切之前先撞空） */
    if (VcsH264OutputFlush (&W.Out, &Step, &W.Err) != VCS_OK) {
      snprintf (Why, Cap, "%s=%u (%s)", (W.Err.Field != NULL) ? W.Err.Field : "output dpb",
                (unsigned)W.Err.Value, "the output DPB could not be emptied at the end of a sub-segment");
      return VCF_ERROR;
    }
    if (VcfH264WalkRecord (&W, &Step, &W.Err) != VCS_OK) {
      snprintf (Why, Cap, "%s=%u (%s)", (W.Err.Field != NULL) ? W.Err.Field : "output order",
                (unsigned)W.Err.Value, "the output order table is full");
      return VCF_ERROR;
    }
  }
  if (WalkFailed != 0u) {
    /*
     * 走读在某一张停下（码流不合规、能力之外的取值，或表面号取不到）：输出次序退回解码次序，没有
     * 丢弃，已走完的那几张之前的不存在帧数留着。解码一侧走的是同一个入口，走到同一张时会以同一行
     * 原因报出，扫描与 -file 的结论与次序因此与接进参考标记之前相同；两遍到那一张为止一致。
     */
    for (I = 0u; I < Seg->UnitCount; I++) {
      Seg->Output[I] = I;
      Seg->Dropped[I] = 0u;
      if (I >= Frame) {
        Seg->NonExist[I] = 0u;
      }
    }
    Seg->OrderFallback = 1u;
    Seg->OutputUnits   = Seg->UnitCount;
    Seg->C.OutputCount = Seg->C.FrameCount;
    Why[0] = 0;
    return VCF_PASS;
  }
  Seg->OutputUnits = W.OrderCount;
  for (I = 0u; I < Seg->UnitCount; I++) {
    if (Seg->Dropped[I] != 0u) {
      Dropped++;
    }
  }
  if ((Seg->OutputUnits + Dropped) != Seg->UnitCount) {
    snprintf (Why, Cap, "the output process left %u of %u output unit(s) in the DPB",
              (unsigned)(Seg->UnitCount - Seg->OutputUnits - Dropped), (unsigned)Seg->UnitCount);
    return VCF_ERROR;
  }
  /* CONF-SCAN 的 output= 按主编码图像计（与 decode= 同口径，场编码段的两场各算一张） */
  Seg->C.OutputCount = Count;
  return VCF_PASS;
}

/* 分帧失败时按已解析到的第一份 SPS 填尺寸与位深：CONF-SCAN 行因此也能写出这一段是什么尺寸。 */
static inline void
VcfH264FillFromParams (VCF_H264_SEG *Seg, const char *Path)
{
  uint32_t I;

  for (I = 0u; I < VCS_H264_SPS_COUNT; I++) {
    const VPH_SPS *Sps;

    if (Seg->Params->Sps[I].Valid == 0u) {
      continue;
    }
    Sps = &Seg->Params->Sps[I].Sps;
    memset (&Seg->C, 0, sizeof (Seg->C));
    Seg->C.Codec       = VCF_CODEC_H264;
    VdcSegmentName (Path, Seg->C.Name, sizeof (Seg->C.Name));
    Seg->C.Width       = Sps->Width;
    Seg->C.Height      = Sps->Height;
    Seg->C.CodedWidth  = Sps->PicWidthInMbs * 16u;
    Seg->C.CodedHeight = Sps->FrameHeightInMbs * 16u;
    Seg->C.BitDepth    = 8u + Sps->BitDepthLumaMinus8;
    return;
  }
}

/* 同上，按 H.265 的 SPS。可见尺寸取一致性窗口之内的部分。 */
static inline void
VcfHevcFillFromParams (VCF_HEVC_SEG *Seg, const char *Path)
{
  uint32_t I;

  for (I = 0u; I < VCS_HEVC_SPS_COUNT; I++) {
    const HPHE_SPS *Sps;

    if (Seg->Params->Sps[I].Valid == 0u) {
      continue;
    }
    Sps = &Seg->Params->Sps[I].Sps;
    memset (&Seg->C, 0, sizeof (Seg->C));
    Seg->C.Codec       = VCF_CODEC_HEVC;
    VdcSegmentName (Path, Seg->C.Name, sizeof (Seg->C.Name));
    Seg->C.Width       = Sps->Width - (Sps->ConfWinLeftOffset + Sps->ConfWinRightOffset) * 2u;
    Seg->C.Height      = Sps->Height - (Sps->ConfWinTopOffset + Sps->ConfWinBottomOffset) * 2u;
    Seg->C.CodedWidth  = Sps->Width;
    Seg->C.CodedHeight = Sps->Height;
    Seg->C.BitDepth    = 8u + Sps->BitDepthLumaMinus8;
    Seg->CtbLog2       = Sps->Log2MinLumaCbSizeMinus3 + 3u + Sps->Log2DiffMaxMinLumaCbSize;
    Seg->ProfileIdc    = Sps->ProfileIdc;
    return;
  }
}

/* 由文件建 H.264 的段。返回 VCF_PASS / VCF_UNSUPPORTED / VCF_PARSER / VCF_ERROR；失败时 Why
   写一行原因，段里已分配的部分由调用方 VcfSegFree 释放。 */
static inline uint32_t
VcfBuildH264 (const char *Path, VCF_H264_SEG *Seg, char *Why, size_t Cap)
{
  VCF_H264_COLLECT  K;
  VCS_ERR           Err;
  uint8_t          *Data = NULL;
  size_t            Bytes = 0u;
  uint8_t          *Rbsp = NULL;
  uint32_t          Count = 0u;
  uint32_t          I;
  uint32_t          Rc;
  uint32_t          Result;

  memset (Seg, 0, sizeof (*Seg));
  if (VcfReadFile (Path, &Data, &Bytes, Why, Cap) == 0) {
    return VCF_ERROR;
  }
  if (VcfContainerForCodec (VCF_CODEC_H264, Data, Bytes, Why, Cap) == VDC_CONTAINER_UNKNOWN) {
    free (Data);
    return VCF_ERROR;
  }
  Seg->Params = (VCS_H264_PARAMS *)malloc (sizeof (Seg->Params[0]));
  Rbsp        = (uint8_t *)malloc (Bytes + 1u);
  if ((Seg->Params == NULL) || (Rbsp == NULL)) {
    snprintf (Why, Cap, "malloc failed for the parameter set table or the RBSP buffer");
    free (Rbsp);
    free (Data);
    return VCF_ERROR;
  }
  VcsH264ParamsClear (Seg->Params);
  memset (&K, 0, sizeof (K));
  VcsErrClear (&Err);
  Rc = (uint32_t)VcsH264Split (Data, Bytes, Seg->Params, Rbsp, Bytes + 1u, VcfH264OnPicture, &K,
                               &Count, &Err);
  Seg->Pic        = K.Pic;
  Seg->Slices     = K.Slices;
  Seg->SliceTotal = K.SliceCount;
  if ((Rc != VCS_OK) || (K.Failed != 0)) {
    Result = (K.Failed != 0) ? VCF_ERROR : VcfClassifyH264Parse ((int)Rc, Err.Field);
    VcfH264FillFromParams (Seg, Path);
    if (K.Failed != 0) {
      snprintf (Why, Cap, "malloc failed while collecting the pictures of %s", Path);
    } else {
      snprintf (Why, Cap, "%s=%u at decode index %u (parser code %u)", (Err.Field != NULL) ? Err.Field : "stream",
                (unsigned)Err.Value, (unsigned)Seg->C.FrameCount, (unsigned)Rc);
    }
    free (Rbsp);
    free (Data);
    return Result;
  }
  if (Count == 0u) {
    snprintf (Why, Cap, "%s has no coded picture", Path);
    free (Rbsp);
    free (Data);
    return VCF_ERROR;
  }
  for (I = 0u; I < Count; I++) {
    Seg->Pic[I].Pic.Slices = &Seg->Slices[Seg->Pic[I].SliceFirst];
  }
  VcfH264Common (Seg, Path, Data, Bytes, Count);
  /* 子段、输出单元、输出次序与丢弃都在这里定下；Rbsp 留给重解片头用 */
  Result = VcfH264OrderAndSplit (Seg, Rbsp, Bytes + 1u, Why, Cap);
  free (Rbsp);
  if (Result != VCF_PASS) {
    return Result;
  }
  return VCF_PASS;
}

static inline void
VcfH264Free (VCF_H264_SEG *Seg)
{
  free (Seg->Params);
  free (Seg->Pic);
  free (Seg->Slices);
  free (Seg->Output);
  free (Seg->SubStart);
  free (Seg->SubOf);
  free (Seg->Units);
  free (Seg->UnitOf);
  free (Seg->Dropped);
  free (Seg->NonExist);
  free (Seg->C.Data);
  memset (Seg, 0, sizeof (*Seg));
}


/*
 * 一个输出帧在表面上的 NV12 视图：亮度在表面起点，色度在 ChromaOffset，行距取布局；宽高是 SPS 帧
 * 裁剪之后的可见尺寸。场对的两个场写在同一块表面上（上、下场按行交错成一帧），因此第二场解完之后
 * 整块按 NV12 读就是参考 YUV 里的一帧。
 */
static inline void
VcfH264View (const uint8_t *Base, uint32_t ChromaOffset, uint32_t Stride, uint32_t Width, uint32_t Height,
             VDC_FRAME *F)
{
  F->Luma   = Base;
  F->Chroma = Base + (size_t)ChromaOffset;
  F->Stride = Stride;
  F->Width  = Width;
  F->Height = Height;
  F->Layout = VDC_LAYOUT_NV12;
}

/* ---- H.265 建段 ------------------------------------------------------------------------------------------------ */

typedef struct {
  VCF_HEVC_PIC     *Pic;
  uint32_t          Count;
  uint32_t          Cap;
  VCS_SLICE_RANGE  *Slices;
  uint32_t          SliceCount;
  uint32_t          SliceCap;
  VCF_HEVC_SPS_DEF *SpsDefs;
  uint32_t          SpsDefCount;
  uint32_t          SpsDefCap;
  VCF_HEVC_PPS_DEF *PpsDefs;
  uint32_t          PpsDefCount;
  uint32_t          PpsDefCap;
  uint32_t          SpsLast[VCS_HEVC_SPS_COUNT]; /* 这个 id 最近一份留存定义的下标加一；0 = 没有 */
  uint32_t          PpsLast[VCS_HEVC_PPS_COUNT];
  int               Failed;
} VCF_HEVC_COLLECT;

/*
 * 把这一张图像激活的 SPS 记为一个留存定义。与同一 id 上一份留存定义的内容相同时复用那一份，
 * 不同时追加一份；返回这一张要指向的 SPS，内存不足时返回 NULL，Index 写它在 SpsDefs 里的
 * 下标。整份结构逐字节比较：解析器先把结构清成 0 再填，同样的参数集字节得到同样的结构。
 * 按"用到的定义"留存，码流里从未被图像激活的定义不占内存。
 */
static inline const HPHE_SPS *
VcfHevcSpsRetain (VCF_HEVC_COLLECT *K, const HPHE_SPS *Sps, uint32_t *Index)
{
  const HPHE_SPS *Def;
  HPHE_SPS       *Slot;
  uint32_t        I;

  if (K->SpsLast[Sps->SpsId] != 0u) {
    Def = &K->SpsDefs[K->SpsLast[Sps->SpsId] - 1u].Sps;
    if (memcmp (Def, Sps, sizeof (*Sps)) == 0) {
      *Index = K->SpsLast[Sps->SpsId] - 1u;
      return Def;
    }
  }
  if (K->SpsDefCount >= K->SpsDefCap) {
    uint32_t          NewCap = (K->SpsDefCap == 0u) ? 4u : (K->SpsDefCap * 2u);
    VCF_HEVC_SPS_DEF *New = (VCF_HEVC_SPS_DEF *)realloc (K->SpsDefs,
                                                        (size_t)NewCap * sizeof (New[0]));

    if (New == NULL) {
      return NULL;
    }
    K->SpsDefs   = New;
    K->SpsDefCap = NewCap;
    /* realloc 可能搬动数组：已收图像按各自的下标改回新地址。 */
    for (I = 0u; I < K->Count; I++) {
      K->Pic[I].Pic.Sps = &K->SpsDefs[K->Pic[I].SpsDef].Sps;
    }
  }
  Slot  = &K->SpsDefs[K->SpsDefCount].Sps;
  *Slot = *Sps;
  K->SpsLast[Sps->SpsId] = K->SpsDefCount + 1u;
  *Index = K->SpsDefCount;
  K->SpsDefCount++;
  return Slot;
}

/* 同上，PPS。 */
static inline const HPHE_PPS *
VcfHevcPpsRetain (VCF_HEVC_COLLECT *K, const HPHE_PPS *Pps, uint32_t *Index)
{
  const HPHE_PPS *Def;
  HPHE_PPS       *Slot;
  uint32_t        I;

  if (K->PpsLast[Pps->PpsId] != 0u) {
    Def = &K->PpsDefs[K->PpsLast[Pps->PpsId] - 1u].Pps;
    if (memcmp (Def, Pps, sizeof (*Pps)) == 0) {
      *Index = K->PpsLast[Pps->PpsId] - 1u;
      return Def;
    }
  }
  if (K->PpsDefCount >= K->PpsDefCap) {
    uint32_t          NewCap = (K->PpsDefCap == 0u) ? 4u : (K->PpsDefCap * 2u);
    VCF_HEVC_PPS_DEF *New = (VCF_HEVC_PPS_DEF *)realloc (K->PpsDefs,
                                                        (size_t)NewCap * sizeof (New[0]));

    if (New == NULL) {
      return NULL;
    }
    K->PpsDefs   = New;
    K->PpsDefCap = NewCap;
    /* realloc 可能搬动数组：已收图像按各自的下标改回新地址。 */
    for (I = 0u; I < K->Count; I++) {
      K->Pic[I].Pic.Pps = &K->PpsDefs[K->Pic[I].PpsDef].Pps;
    }
  }
  Slot  = &K->PpsDefs[K->PpsDefCount].Pps;
  *Slot = *Pps;
  K->PpsLast[Pps->PpsId] = K->PpsDefCount + 1u;
  *Index = K->PpsDefCount;
  K->PpsDefCount++;
  return Slot;
}

static inline int
VcfHevcOnPicture (void *User, const VCS_PICTURE *Pic)
{
  VCF_HEVC_COLLECT *K = (VCF_HEVC_COLLECT *)User;
  const HPHE_SPS   *Sps;
  const HPHE_PPS   *Pps;
  uint32_t          I;

  if (K->Count >= K->Cap) {
    uint32_t      NewCap = (K->Cap == 0u) ? 64u : (K->Cap * 2u);
    VCF_HEVC_PIC *New = (VCF_HEVC_PIC *)realloc (K->Pic, (size_t)NewCap * sizeof (New[0]));

    if (New == NULL) {
      K->Failed = 1;
      return 0;
    }
    K->Pic = New;
    K->Cap = NewCap;
  }
  if ((K->SliceCount + Pic->SliceCount) > K->SliceCap) {
    uint32_t         NewCap = (K->SliceCap == 0u) ? 256u : (K->SliceCap * 2u);
    VCS_SLICE_RANGE *New;

    while (NewCap < (K->SliceCount + Pic->SliceCount)) {
      NewCap *= 2u;
    }
    New = (VCS_SLICE_RANGE *)realloc (K->Slices, (size_t)NewCap * sizeof (New[0]));
    if (New == NULL) {
      K->Failed = 1;
      return 0;
    }
    K->Slices = New;
    K->SliceCap = NewCap;
  }
  memset (&K->Pic[K->Count], 0, sizeof (K->Pic[0]));
  K->Pic[K->Count].Pic        = *Pic;
  /* 参数集表按 id 覆盖：这一张记下它激活的两份定义，同一 id 内容不同时各成一份。 */
  Sps = VcfHevcSpsRetain (K, (const HPHE_SPS *)Pic->Sps, &K->Pic[K->Count].SpsDef);
  Pps = VcfHevcPpsRetain (K, (const HPHE_PPS *)Pic->Pps, &K->Pic[K->Count].PpsDef);
  if ((Sps == NULL) || (Pps == NULL)) {
    K->Failed = 1;
    return 0;
  }
  K->Pic[K->Count].Pic.Sps    = Sps;
  K->Pic[K->Count].Pic.Pps    = Pps;
  K->Pic[K->Count].SliceFirst = K->SliceCount;
  for (I = 0u; I < Pic->SliceCount; I++) {
    K->Slices[K->SliceCount + I] = Pic->Slices[I];
  }
  K->SliceCount += Pic->SliceCount;
  K->Count++;
  return 1;
}

/*
 * 一张参考图像进 DPB。DPB 满（HPHE_MAX_DPB 的 16 项）时撞出 POC 最小的一张、释放它的表面，
 * 再放进新的：合规码流不会走到这里——每帧过库之前已按本帧的 RPS 把不再引用的图移走
 * （VcfHevcDpbForFrame），留下的至多 sps_max_dec_pic_buffering_minus1（至多 15）张，加上
 * 刚解完的这一张不超过 16 张。
 *
 * Name 与 Decode 是撞出时那行 INFO 用的段名与解码序号；Name 为 NULL 时不写（单测直接调本
 * 函数，不产生输出）。同一段里只写第一次撞出的原因，此后只加 *Evicted 的计数，段末由调用方
 * 写合计。Evicted 为 NULL 时不计数。
 */
static inline void
VcfHevcDpbAddCounted (HPHE_DPB *Dpb, HPHE_SURFACES *Pool, uint32_t Surface, int32_t Poc,
                      const char *Name, uint32_t Decode, uint32_t *Evicted)
{
  uint32_t Used = 0u;
  uint32_t I;

  for (I = 0u; I < Dpb->Count; I++) {
    Used += (Dpb->Pic[I].Valid != 0u) ? 1u : 0u;
  }
  /* 16 项都有图时才撞出；撞出的项变成空项，新图随后由 HpheDpbAdd 填进去。找最小 POC 时只看
     有效项：空项的 POC 字段没有意义（清成 0），不能当作候选。 */
  if (Used >= HPHE_MAX_DPB) {
    uint32_t Best = HPHE_MAX_DPB;

    for (I = 0u; I < Dpb->Count; I++) {
      if ((Dpb->Pic[I].Valid != 0u) &&
          ((Best == HPHE_MAX_DPB) || (Dpb->Pic[I].Poc < Dpb->Pic[Best].Poc))) {
        Best = I;
      }
    }
    if ((Name != NULL) && ((Evicted == NULL) || (*Evicted == 0u))) {
      printf ("INFO  %s: hevc: decode index %u: DPB full, evicted POC %d%c", Name,
              (unsigned)Decode, (int)Dpb->Pic[Best].Poc, 10);
    }
    if (Evicted != NULL) {
      (*Evicted)++;
    }
    HpheSurfaceRelease (Pool, Dpb->Pic[Best].Surface);
    memset (&Dpb->Pic[Best], 0, sizeof (Dpb->Pic[Best]));
  }
  (void)HpheDpbAdd (Dpb, Surface, Poc, 0u, NULL);
}

/* 不写日志、不计数的同名入口：单测与只关心表内容的调用方用它。 */
static inline void
VcfHevcDpbAdd (HPHE_DPB *Dpb, HPHE_SURFACES *Pool, uint32_t Surface, int32_t Poc)
{
  VcfHevcDpbAddCounted (Dpb, Pool, Surface, Poc, NULL, 0u, NULL);
}

/* 输出过程按最高子层的三个值配置：待输出数的上限、DPB 上限与 C.5.2 的时延开关。 */
static inline void
VcfHevcOutputCfg (const HPHE_SPS *Sps, VCS_HEVC_DPB_CFG *Cfg)
{
  memset (Cfg, 0, sizeof (*Cfg));
  Cfg->MaxNumReorderPics = Sps->MaxNumReorderPics;
  Cfg->MaxDecPicBuffering = Sps->MaxDecPicBufferingMinus1 + 1u;
  Cfg->LatencyEnabled     = (Sps->MaxLatencyIncreasePlus1 != 0u) ? 1u : 0u;
  /* 式 7-9：SpsMaxLatencyPictures = reorder + increase - 1。 */
  if (Cfg->LatencyEnabled != 0u) {
    Cfg->SpsMaxLatencyPictures = Sps->MaxNumReorderPics + Sps->MaxLatencyIncreasePlus1 - 1u;
  }
}

/* 按 C.5.2 排输出次序，并记下被跳过的 RASL；再把 IRAP 处尺寸、位深或色度格式变化的码流
   切成子段。 */
static inline int
VcfHevcOrderAndSplit (VCF_HEVC_SEG *Seg, VCS_ERR *Err)
{
  VCS_HEVC_OUTPUT  *State = NULL;
  VCS_HEVC_STEP    *Step = NULL;
  VCS_OUT_PIC      *Out = NULL;
  uint32_t         *Order = NULL;
  uint32_t          I;
  uint32_t          J;
  uint32_t          Count = Seg->C.FrameCount;
  uint32_t          Written = 0u;
  const HPHE_SPS   *First = (const HPHE_SPS *)Seg->Pic[0].Pic.Sps;
  VCS_HEVC_DPB_CFG  Cfg;
  int               Rc = VCS_OK;

  State = (VCS_HEVC_OUTPUT *)malloc (sizeof (State[0]));
  Step  = (VCS_HEVC_STEP *)malloc (sizeof (Step[0]));
  Out   = (VCS_OUT_PIC *)calloc (Count, sizeof (Out[0]));
  Order = (uint32_t *)calloc (Count, sizeof (Order[0]));
  Seg->SubStart = (uint32_t *)calloc (Count, sizeof (Seg->SubStart[0]));
  Seg->SubOf    = (uint32_t *)calloc (Count, sizeof (Seg->SubOf[0]));
  if ((State == NULL) || (Step == NULL) || (Out == NULL) || (Order == NULL) ||
      (Seg->SubStart == NULL) || (Seg->SubOf == NULL)) {
    VcsErrSet (Err, VCS_ERR_SMALL, "segment buffers", Count);
    Rc = VCS_ERR_SMALL;
    goto Done;
  }
  VcfHevcOutputCfg (First, &Cfg);
  VcsHevcOutputInit (State, &Cfg);
  for (I = 0u; I < Count; I++) {
    VcsHevcOutFromPicture (&Seg->Pic[I].Pic, &Out[I]);
  }
  for (I = 0u; (I < Count) && (Rc == VCS_OK); I++) {
    Rc = VcsHevcOutputStep (State, &Out[I], I, Step, Err);
    if (Rc != VCS_OK) {
      break;
    }
    Seg->Pic[I].Skip = Step->Skip;
    for (J = 0u; J < Step->EmitCount; J++) {
      Order[Written] = Step->Emit[J];
      Written++;
    }
  }
  if (Rc == VCS_OK) {
    Rc = VcsHevcOutputFlush (State, Step, Err);
    for (J = 0u; (J < Step->EmitCount) && (Rc == VCS_OK); J++) {
      Order[Written] = Step->Emit[J];
      Written++;
    }
  }
  if (Rc != VCS_OK) {
    goto Done;
  }
  Seg->Output         = Order;
  Seg->C.OutputCount  = Written;
  Order               = NULL;

  /* 子段：IRAP（IDR、CRA、BLA）处编码尺寸、位深或色度格式变化时另起一段。 */
  Seg->C.SubSegments = 1u;
  Seg->SubStart[0]   = 0u;
  Seg->SubOf[0]      = 0u;
  {
    const HPHE_SPS *Base = First;

    for (I = 1u; I < Count; I++) {
      const HPHE_SPS *Sps = (const HPHE_SPS *)Seg->Pic[I].Pic.Sps;

      if ((Seg->Pic[I].Pic.Irap != 0u) &&
          ((Sps->Width != Base->Width) || (Sps->Height != Base->Height) ||
           (Sps->ChromaFormatIdc != Base->ChromaFormatIdc) ||
           (Sps->BitDepthLumaMinus8 != Base->BitDepthLumaMinus8) ||
           (Sps->BitDepthChromaMinus8 != Base->BitDepthChromaMinus8))) {
        Seg->SubStart[Seg->C.SubSegments] = I;
        Seg->C.SubSegments++;
        Base = Sps;
      }
      Seg->SubOf[I] = Seg->C.SubSegments - 1u;
    }
  }

Done:
  free (State);
  free (Step);
  free (Out);
  free (Order);
  return Rc;
}

/* 由文件建 H.265 的段。可见尺寸取一致性窗口之内的部分。 */
static inline uint32_t
VcfBuildHevc (const char *Path, VCF_HEVC_SEG *Seg, char *Why, size_t Cap)
{
  VCF_HEVC_COLLECT  K;
  VCS_ERR           Err;
  uint8_t          *Data = NULL;
  size_t            Bytes = 0u;
  uint8_t          *Rbsp = NULL;
  const HPHE_SPS   *Sps;
  uint32_t          Count = 0u;
  uint32_t          I;
  uint32_t          Rc;
  uint32_t          Result;

  memset (Seg, 0, sizeof (*Seg));
  if (VcfReadFile (Path, &Data, &Bytes, Why, Cap) == 0) {
    return VCF_ERROR;
  }
  if (VcfContainerForCodec (VCF_CODEC_HEVC, Data, Bytes, Why, Cap) == VDC_CONTAINER_UNKNOWN) {
    free (Data);
    return VCF_ERROR;
  }
  Seg->Params = (VCS_HEVC_PARAMS *)malloc (sizeof (Seg->Params[0]));
  Rbsp        = (uint8_t *)malloc (Bytes + 1u);
  if ((Seg->Params == NULL) || (Rbsp == NULL)) {
    snprintf (Why, Cap, "malloc failed for the parameter set table or the RBSP buffer");
    free (Rbsp);
    free (Data);
    return VCF_ERROR;
  }
  VcsHevcParamsClear (Seg->Params);
  memset (&K, 0, sizeof (K));
  VcsErrClear (&Err);
  Rc = (uint32_t)VcsHevcSplit (Data, Bytes, Seg->Params, Rbsp, Bytes + 1u, VcfHevcOnPicture, &K,
                               &Count, &Err);
  free (Rbsp);
  Seg->Pic         = K.Pic;
  Seg->Slices      = K.Slices;
  Seg->SliceTotal  = K.SliceCount;
  Seg->SpsDefs     = K.SpsDefs;
  Seg->SpsDefCount = K.SpsDefCount;
  Seg->PpsDefs     = K.PpsDefs;
  Seg->PpsDefCount = K.PpsDefCount;
  if ((Rc != VCS_OK) || (K.Failed != 0)) {
    VcfHevcFillFromParams (Seg, Path);
    if (K.Failed != 0) {
      snprintf (Why, Cap, "malloc failed while collecting the pictures of %s", Path);
      Result = VCF_ERROR;
    } else {
      snprintf (Why, Cap, "%s=%u at decode index %u (parser code %u)", (Err.Field != NULL) ? Err.Field : "stream",
                (unsigned)Err.Value, (unsigned)Count, (unsigned)Rc);
      Result = VcfClassifyHevcParse ((int)Rc, Err.Field);
    }
    free (Data);
    return Result;
  }
  if (Count == 0u) {
    snprintf (Why, Cap, "%s has no coded picture", Path);
    free (Data);
    return VCF_ERROR;
  }
  for (I = 0u; I < Count; I++) {
    Seg->Pic[I].Pic.Slices = &Seg->Slices[Seg->Pic[I].SliceFirst];
  }
  Sps = (const HPHE_SPS *)Seg->Pic[0].Pic.Sps;
  memset (&Seg->C, 0, sizeof (Seg->C));
  Seg->C.Codec = VCF_CODEC_HEVC;
  VdcSegmentName (Path, Seg->C.Name, sizeof (Seg->C.Name));
  Seg->C.Width       = Sps->Width - (Sps->ConfWinLeftOffset + Sps->ConfWinRightOffset) * 2u;
  Seg->C.Height      = Sps->Height - (Sps->ConfWinTopOffset + Sps->ConfWinBottomOffset) * 2u;
  Seg->C.CodedWidth  = Sps->Width;
  Seg->C.CodedHeight = Sps->Height;
  Seg->C.BitDepth    = 8u + Sps->BitDepthLumaMinus8;
  Seg->C.FrameCount  = Count;
  Seg->C.SubSegments = 1u;
  Seg->C.HasCrc      = 0u;
  Seg->C.Data        = (uint8_t *)Data;
  Seg->C.Bytes       = Bytes;
  Seg->CtbLog2       = Sps->Log2MinLumaCbSizeMinus3 + 3u + Sps->Log2DiffMaxMinLumaCbSize;
  Seg->ProfileIdc    = Sps->ProfileIdc;
  Rc = (uint32_t)VcfHevcOrderAndSplit (Seg, &Err);
  if (Rc != VCS_OK) {
    snprintf (Why, Cap, "output process failed at %s=%u", (Err.Field != NULL) ? Err.Field : "?",
              (unsigned)Err.Value);
    return VCF_ERROR;
  }
  return VCF_PASS;
}

static inline void
VcfHevcFree (VCF_HEVC_SEG *Seg)
{
  free (Seg->Params);
  free (Seg->Pic);
  free (Seg->SpsDefs);
  free (Seg->PpsDefs);
  free (Seg->Slices);
  free (Seg->Output);
  free (Seg->SubStart);
  free (Seg->SubOf);
  free (Seg->C.Data);
  memset (Seg, 0, sizeof (*Seg));
}

/* ---- VP9 建段 -------------------------------------------------------------------------------------------------- */

/* 一段 VP9 的最多帧数：WebM 拆出的块经超帧（最多 8 帧一组）展开之后的帧数，按文件长度给；
   这里按 1024 取，本机的一致性码流远小于它。WebM 拆包的块表与帧表本身按文件里的实际数目
   分配（见 vdecprobe_webm.h），与本值无关。 */
#define VCF_VP9_MAX_FRAMES 1024u

/* 由文件建 VP9 的段：WebM 或 IVF 拆成帧，每帧再按超帧索引切分。段的宽高取全段最大值，
   Profile 取首个关键帧头的取值。 */
static inline uint32_t
VcfBuildVp9 (const char *Path, VCF_VP9_SEG *Seg, char *Why, size_t Cap)
{
  uint8_t        *Data = NULL;
  size_t          Bytes = 0u;
  int             Container;
  VDV_WEBM        Webm;
  VPA_IVF         Head;
  VPA_IVF_FRAME  *Units = NULL;
  uint32_t        UnitCount = 0u;
  VPP9_STATE      State;
  uint32_t        U;
  uint32_t        Profile = 0u;
  uint32_t        BitDepth = 8u;
  uint32_t        MaxWidth = 0u;
  uint32_t        MaxHeight = 0u;
  uint32_t        Display = 0u;
  uint32_t        Count = 0u;
  uint32_t        Cap2 = 0u;
  VDV_VP9_FRAME  *Frames = NULL;
  uint32_t        Rc;
  int             HaveProfile = 0;
  char            Name[128];

  memset (Seg, 0, sizeof (*Seg));
  VdcSegmentName (Path, Name, sizeof (Name));
  if (VcfReadFile (Path, &Data, &Bytes, Why, Cap) == 0) {
    return VCF_ERROR;
  }
  Container = VcfContainerForCodec (VCF_CODEC_VP9, Data, Bytes, Why, Cap);
  if (Container == VDC_CONTAINER_UNKNOWN) {
    free (Data);
    return VCF_ERROR;
  }
  memset (&Webm, 0, sizeof (Webm));
  memset (&Head, 0, sizeof (Head));
  memset (&State, 0, sizeof (State));
  Vpp9StateInit (&State);
  if (Container == VDC_CONTAINER_WEBM) {
    Webm.Data  = Data;
    Webm.Bytes = Bytes;
    if (VdwWebmParse (&Webm, Name) == 0) {
      snprintf (Why, Cap, "the WebM demux of %s failed (see the line above)", Path);
      free (Data);
      return VCF_ERROR;
    }
    UnitCount = Webm.FrameCount;
  } else {
    /* IVF：fourcc 已在容器核对里验过是 VP90。 */
    Units = (VPA_IVF_FRAME *)calloc (VCF_VP9_MAX_FRAMES, sizeof (Units[0]));
    if (Units == NULL) {
      snprintf (Why, Cap, "calloc failed for the IVF frame table of %s", Path);
      free (Data);
      return VCF_ERROR;
    }
    Rc = (uint32_t)VpaIvfParseFramesFourCc (Data, Bytes, (const uint8_t *)"VP90", &Head, Units,
                                            VCF_VP9_MAX_FRAMES, &UnitCount);
    if (Rc != VPA_OK) {
      snprintf (Why, Cap, "the IVF frame table of %s failed at %s=%d", Path,
                (Head.Err.Field != NULL) ? Head.Err.Field : "?", (int)Head.Err.Value);
      free (Units);
      free (Data);
      return VCF_ERROR;
    }
  }
  if (UnitCount == 0u) {
    snprintf (Why, Cap, "%s has no frame", Path);
    VdwWebmFree (&Webm);
    free (Units);
    free (Data);
    return VCF_ERROR;
  }
  for (U = 0u; U < UnitCount; U++) {
    const uint8_t     *Src = (Container == VDC_CONTAINER_WEBM) ? Webm.Frame[U] : Units[U].Data;
    uint32_t           SrcBytes = (Container == VDC_CONTAINER_WEBM) ? Webm.FrameBytes[U] : Units[U].Bytes;
    VPP9_SUPERFRAME    Sf;
    uint32_t           F;

    Rc = (uint32_t)Vpp9SplitSuperframe (Src, SrcBytes, &Sf);
    if (Rc != VPP9_OK) {
      snprintf (Why, Cap, "%s: superframe index failed at %s=%u", Path,
                (Sf.ErrField != NULL) ? Sf.ErrField : "?", (unsigned)Sf.ErrValue);
      VdwWebmFree (&Webm);
      free (Frames);
      free (Units);
      free (Data);
      return VCF_ERROR;
    }
    for (F = 0u; F < Sf.FrameCount; F++) {
      VPP9_HEADER H;
      const uint8_t *FrameData = Src + Sf.Offset[F];
      uint32_t       FrameBytes = Sf.Bytes[F];

      if (Count >= VCF_VP9_MAX_FRAMES) {
        snprintf (Why, Cap, "%s has more than %u frame(s)", Path, (unsigned)VCF_VP9_MAX_FRAMES);
        VdwWebmFree (&Webm);
        free (Frames);
        free (Units);
        free (Data);
        return VCF_ERROR;
      }
      Rc = (uint32_t)Vpp9ParseHeader (FrameData, FrameBytes, &State.Slots, &H);
      if (Rc != VPP9_OK) {
        uint32_t Result = VcfClassifyVp9Parse ((int)Rc, H.ErrField);

        snprintf (Why, Cap, "%s: uncompressed header failed at %s=%u (code %u)", Path,
                  (H.ErrField != NULL) ? H.ErrField : "?", (unsigned)H.ErrValue, (unsigned)Rc);
        VdwWebmFree (&Webm);
        free (Frames);
        free (Units);
        free (Data);
        Seg->C.BitDepth = BitDepth;
        return Result;
      }
      if (Count >= Cap2) {
        uint32_t        NewCap = (Cap2 == 0u) ? 32u : (Cap2 * 2u);
        VDV_VP9_FRAME  *New = (VDV_VP9_FRAME *)realloc (Frames, (size_t)NewCap * sizeof (New[0]));

        if (New == NULL) {
          snprintf (Why, Cap, "malloc failed for the frames of %s", Path);
          VdwWebmFree (&Webm);
          free (Frames);
          free (Units);
          free (Data);
          return VCF_ERROR;
        }
        Frames = New;
        Cap2   = NewCap;
      }
      memset (&Frames[Count], 0, sizeof (Frames[0]));
      Frames[Count].Data       = FrameData;
      Frames[Count].Bytes      = FrameBytes;
      Frames[Count].Width      = H.Width;
      Frames[Count].Height     = H.Height;
      Frames[Count].Profile    = H.Profile;
      Frames[Count].FrameType  = H.FrameType;
      Frames[Count].ShowFrame  = H.ShowFrame;
      Frames[Count].ShowExisting = H.ShowExisting;
      Frames[Count].Log2TileCols = H.Log2TileCols;
      if (H.ShowExisting != 0u) {
        /* show_existing_frame 按显示帧收：它指的那一帧已经在先前显示过，参考 CRC 由开发板
           上按所指表面算；这里只记它显示。 */
        Frames[Count].DisplayIndex = Display;
        Frames[Count].ShowFrame    = 1u;
        Display++;
      } else if (H.ShowFrame != 0u) {
        Frames[Count].DisplayIndex = Display;
        Display++;
      } else {
        Frames[Count].DisplayIndex = VCF_NO_INDEX;
      }
      if (HaveProfile == 0) {
        Profile     = H.Profile;
        BitDepth    = H.BitDepth;
        HaveProfile = 1;
      }
      if (H.Width > MaxWidth) {
        MaxWidth = H.Width;
      }
      if (H.Height > MaxHeight) {
        MaxHeight = H.Height;
      }
      /* 解码状态跟着走一帧，下一帧的帧头才能从参考槽取尺寸：DXVA 的填写在扫描时重做，
         这里只要跨帧状态里的槽尺寸。 */
      {
        VPP9_DXVA Dxva;

        (void)Vpp9FrameBuild (&H, FrameBytes, &State, &Dxva);
      }
      Count++;
    }
  }
  free (Units);
  memset (&Seg->C, 0, sizeof (Seg->C));
  Seg->C.Codec       = VCF_CODEC_VP9;
  snprintf (Seg->C.Name, sizeof (Seg->C.Name), "%s", Name);
  Seg->C.Width       = MaxWidth;
  Seg->C.Height      = MaxHeight;
  Seg->C.CodedWidth  = MaxWidth;
  Seg->C.CodedHeight = MaxHeight;
  Seg->C.BitDepth    = BitDepth;
  Seg->C.FrameCount  = Count;
  Seg->C.OutputCount = Display;
  Seg->C.SubSegments = 1u;
  Seg->C.HasCrc      = 0u;
  Seg->C.Data        = Data;
  Seg->C.Bytes       = Bytes;
  Seg->Frames        = Frames;
  Seg->Profile       = Profile;
  VdwWebmFree (&Webm);
  return VCF_PASS;
}

static inline void
VcfVp9Free (VCF_VP9_SEG *Seg)
{
  free (Seg->Frames);
  free (Seg->C.Data);
  memset (Seg, 0, sizeof (*Seg));
}

/* ---- AV1 建段 -------------------------------------------------------------------------------------------------- */

/* 遍历时数提交帧、输出帧、各时间单元的位深与最大帧尺寸。位深取一个单元里第一个帧的取值：
   序列头之间的位深变化从有时间单元起切子段，所以每个单元只有一个位深。 */
typedef struct {
  uint32_t  Frames;
  uint32_t  Display;
  uint32_t  Width;
  uint32_t  Height;
  uint32_t  Units;
  uint32_t *UnitDepth;
  uint32_t *UnitFrames;
  uint32_t *UnitOutput;
} VCF_AV1_COUNT;

static inline int
VcfAv1CountVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VCF_AV1_COUNT *C = (VCF_AV1_COUNT *)Ctx;

  (void)Why;
  (void)Cap;
  if (Item->Unit >= C->Units) {
    return 0;
  }
  if (C->UnitDepth[Item->Unit] == 0u) {
    C->UnitDepth[Item->Unit] = Item->BitDepth;
  }
  if (Item->Dx.Submit != 0u) {
    C->Frames++;
    C->UnitFrames[Item->Unit]++;
    if (Item->Dx.Pic.width > C->Width) {
      C->Width = Item->Dx.Pic.width;
    }
    if (Item->Dx.Pic.height > C->Height) {
      C->Height = Item->Dx.Pic.height;
    }
  }
  if (Item->Display != 0u) {
    C->Display++;
    C->UnitOutput[Item->Unit]++;
  }
  return 1;
}

/* 按封装把一段码流切成时间单元，个数写进 Count；Units 为 NULL 时只数。IVF 的帧表由
   VpaIvfParseFrames 给，不走这里。返回 VCF_PASS 或 VCF_ERROR，失败时写原因。 */
static inline uint32_t
VcfAv1Slice (uint32_t Kind, const uint8_t *Data, size_t Bytes, const VDV_WEBM *Webm,
             VPA_TIME_UNIT *Units, uint32_t *Count, char *Why, size_t Cap)
{
  uint32_t N = 0u;

  *Count = 0u;
  if (Kind == VPA_UNIT_MATROSKA) {
    uint32_t I;

    for (I = 0u; I < Webm->FrameCount; I++) {
      if (Units != NULL) {
        Units[N].Data  = Webm->Frame[I];
        Units[N].Bytes = (size_t)Webm->FrameBytes[I];
      }
      N++;
    }
    *Count = N;
    return VCF_PASS;
  }
  if (Kind == VPA_UNIT_ANNEXB) {
    /* 附录 B.2：temporal_unit_size 之后是这个时间单元的字节。 */
    size_t Pos = 0u;

    while (Pos < Bytes) {
      uint64_t Size = 0u;
      size_t   At   = Pos;

      if (VpaLeb128Read (Data, Bytes, &Pos, &Size) == 0) {
        snprintf (Why, Cap, "the temporal_unit_size at byte %u is not readable", (unsigned)At);
        return VCF_ERROR;
      }
      if ((Size == 0u) || (Size > (uint64_t)(Bytes - Pos))) {
        snprintf (Why, Cap, "the temporal_unit_size %llu at byte %u does not fit the %u byte(s) left",
                  (unsigned long long)Size, (unsigned)At, (unsigned)(Bytes - Pos));
        return VCF_ERROR;
      }
      if (Units != NULL) {
        Units[N].Data  = Data + Pos;
        Units[N].Bytes = (size_t)Size;
      }
      N++;
      Pos += (size_t)Size;
    }
    *Count = N;
    return VCF_PASS;
  }
  /* 低开销格式（规范 5.2）：以时间分隔符为界，每个 OBU 必须带 obu_size。开头的时间分隔符
     之前没有字节时第一个单元从它开始。 */
  {
    size_t Pos   = 0u;
    size_t Start = 0u;

    while (Pos < Bytes) {
      VPA_OBU Obu;
      size_t  Next = 0u;

      if (((Data[Pos] >> 1) & 1u) == 0u) {
        snprintf (Why, Cap, "obu_has_size_field=0 in a low-overhead stream at byte %u", (unsigned)Pos);
        return VCF_ERROR;
      }
      if (VpaObuNextLen (Data, Bytes, Pos, 0u, &Obu, &Next) != VPA_OK) {
        snprintf (Why, Cap, "the OBU at byte %u failed at %s (%u)", (unsigned)Pos,
                  (Obu.Err.Field != NULL) ? Obu.Err.Field : "?", (unsigned)Obu.Err.Value);
        return VCF_ERROR;
      }
      if ((Obu.Type == VPA_OBU_TEMPORAL_DELIMITER) && (Pos > Start)) {
        if (Units != NULL) {
          Units[N].Data  = Data + Start;
          Units[N].Bytes = Pos - Start;
        }
        N++;
        Start = Pos;
      }
      Pos = Next;
    }
    if (Start < Bytes) {
      if (Units != NULL) {
        Units[N].Data  = Data + Start;
        Units[N].Bytes = Bytes - Start;
      }
      N++;
    }
    *Count = N;
    return VCF_PASS;
  }
}

static inline void VcfAv1Free (VCF_AV1_SEG *Seg);

/* 由文件建 AV1 的段。读法与封装：IVF（fourcc AV01）与 Matroska 按文件头认；其余 .obu 的
   附录 B 与低开销格式扩展名相同、没有各自的文件头，由 -obu 给出（Obu 为 VPA_UNIT_ANNEXB
   或 VPA_UNIT_SECTION5，为 0 时按文件头认）。段存码流的私有拷贝与时间单元表；位深取序列头；
   提交帧数、输出帧数、按操作点丢弃的 OBU 个数与子段表由一次遍历得出。序列头之间位深变化时
   按时间单元切子段（尺寸上限变化不切：布局按子段内的最大尺寸建）。单色、profile 不是 0 或
   服从规范的拒绝时整段记 unsupported 或 error，原因里带时间单元号。 */
static inline uint32_t
VcfBuildAv1 (const char *Path, uint32_t Obu, VCF_AV1_SEG *Seg, char *Why, size_t Cap)
{
  uint8_t         *Data = NULL;
  size_t           Bytes = 0u;
  VDV_WEBM         Webm;
  VPA_IVF          Head;
  VPA_IVF_FRAME   *Frames = NULL;
  uint32_t         FrameCount = 0u;
  VPDA1_SEG        View;
  VPDA1_STAT       Stat;
  VCF_AV1_COUNT    Count;
  uint32_t         Kind = VPA_UNIT_IVF;
  uint32_t         I;
  uint32_t         Rc;

  memset (Seg, 0, sizeof (*Seg));
  memset (&Webm, 0, sizeof (Webm));
  memset (&Head, 0, sizeof (Head));
  memset (&Count, 0, sizeof (Count));
  VdcSegmentName (Path, Seg->C.Name, sizeof (Seg->C.Name));
  if (VcfReadFile (Path, &Data, &Bytes, Why, Cap) == 0) {
    return VCF_ERROR;
  }
  if (Obu == VPA_UNIT_IVF) {
    int Container = VcfContainerForCodec (VCF_CODEC_AV1, Data, Bytes, Why, Cap);

    if (Container == VDC_CONTAINER_UNKNOWN) {
      free (Data);
      return VCF_ERROR;
    }
    Kind = (Container == VDC_CONTAINER_WEBM) ? VPA_UNIT_MATROSKA : VPA_UNIT_IVF;
  } else {
    int Container = VdcSniffContainer (Data, Bytes);

    if ((Container == VDC_CONTAINER_IVF) || (Container == VDC_CONTAINER_WEBM)) {
      snprintf (Why, Cap, "-obu reads an OBU stream, this file is %s",
                (Container == VDC_CONTAINER_IVF) ? "IVF" : "Matroska");
      free (Data);
      return VCF_ERROR;
    }
    Kind = Obu;
  }
  if (Kind == VPA_UNIT_MATROSKA) {
    Webm.Data  = Data;
    Webm.Bytes = Bytes;
    if (VdwWebmParse (&Webm, Seg->C.Name) == 0) {
      snprintf (Why, Cap, "the Matroska demux of %s failed (see the line above)", Path);
      free (Data);
      return VCF_ERROR;
    }
    if (Webm.FrameCount == 0u) {
      snprintf (Why, Cap, "%s has no block on the selected track", Path);
      VdwWebmFree (&Webm);
      free (Data);
      return VCF_ERROR;
    }
  }
  /* 时间单元表：先数个数，按实际个数分配，再切一遍写进去。 */
  if (Kind == VPA_UNIT_IVF) {
    if (VpaIvfParseFourCc (Data, Bytes, (const uint8_t *)VPA_IVF_FOURCC, &Head) != VPA_OK) {
      snprintf (Why, Cap, "the IVF header of %s failed at %s=%d", Path,
                (Head.Err.Field != NULL) ? Head.Err.Field : "?", (int)Head.Err.Value);
      free (Data);
      return VCF_ERROR;
    }
    if (Head.FrameCount == 0u) {
      snprintf (Why, Cap, "%s has no frame", Path);
      free (Data);
      return VCF_ERROR;
    }
    Frames     = (VPA_IVF_FRAME *)calloc ((size_t)Head.FrameCount, sizeof (Frames[0]));
    Seg->Units = (VPA_TIME_UNIT *)calloc ((size_t)Head.FrameCount, sizeof (Seg->Units[0]));
    if ((Frames == NULL) || (Seg->Units == NULL)) {
      snprintf (Why, Cap, "calloc failed for the %u IVF frame(s) of %s", (unsigned)Head.FrameCount, Path);
      free (Frames);
      free (Seg->Units);
      Seg->Units = NULL;
      free (Data);
      return VCF_ERROR;
    }
    if (VpaIvfParseFrames (Data, Bytes, &Head, Frames, Head.FrameCount, &FrameCount) != VPA_OK) {
      snprintf (Why, Cap, "the IVF frame table of %s failed at %s=%d", Path,
                (Head.Err.Field != NULL) ? Head.Err.Field : "?", (int)Head.Err.Value);
      free (Frames);
      free (Seg->Units);
      Seg->Units = NULL;
      free (Data);
      return VCF_ERROR;
    }
    for (I = 0u; I < FrameCount; I++) {
      Seg->Units[I].Data  = Frames[I].Data;
      Seg->Units[I].Bytes = (size_t)Frames[I].Bytes;
    }
    free (Frames);
    Frames         = NULL;
    Seg->UnitCount = FrameCount;
  } else {
    if (VcfAv1Slice (Kind, Data, Bytes, &Webm, NULL, &Seg->UnitCount, Why, Cap) != VCF_PASS) {
      VdwWebmFree (&Webm);
      free (Data);
      return VCF_ERROR;
    }
    if (Seg->UnitCount == 0u) {
      snprintf (Why, Cap, "%s has no time unit", Path);
      VdwWebmFree (&Webm);
      free (Data);
      return VCF_ERROR;
    }
    Seg->Units = (VPA_TIME_UNIT *)calloc ((size_t)Seg->UnitCount, sizeof (Seg->Units[0]));
    if (Seg->Units == NULL) {
      snprintf (Why, Cap, "calloc failed for the %u time unit(s) of %s", (unsigned)Seg->UnitCount, Path);
      VdwWebmFree (&Webm);
      free (Data);
      return VCF_ERROR;
    }
    if (VcfAv1Slice (Kind, Data, Bytes, &Webm, Seg->Units, &FrameCount, Why, Cap) != VCF_PASS) {
      VdwWebmFree (&Webm);
      VcfAv1Free (Seg);
      free (Data);
      return VCF_ERROR;
    }
    if (FrameCount != Seg->UnitCount) {
      snprintf (Why, Cap, "the time unit count of %s is not stable: %u then %u", Path,
                (unsigned)Seg->UnitCount, (unsigned)FrameCount);
      VdwWebmFree (&Webm);
      VcfAv1Free (Seg);
      free (Data);
      return VCF_ERROR;
    }
  }
  VdwWebmFree (&Webm);
  Seg->UnitKind = Kind;
  /* 一次遍历：提交帧数、输出帧数、各时间单元的位深与最大帧尺寸。 */
  Count.Units      = Seg->UnitCount;
  Count.UnitDepth  = (uint32_t *)calloc ((size_t)Seg->UnitCount, sizeof (Count.UnitDepth[0]));
  Count.UnitFrames = (uint32_t *)calloc ((size_t)Seg->UnitCount, sizeof (Count.UnitFrames[0]));
  Count.UnitOutput = (uint32_t *)calloc ((size_t)Seg->UnitCount, sizeof (Count.UnitOutput[0]));
  Seg->SubStart    = (uint32_t *)calloc ((size_t)Seg->UnitCount + 1u, sizeof (Seg->SubStart[0]));
  Seg->SubBitDepth = (uint32_t *)calloc ((size_t)Seg->UnitCount + 1u, sizeof (Seg->SubBitDepth[0]));
  Seg->SubFrames   = (uint32_t *)calloc ((size_t)Seg->UnitCount + 1u, sizeof (Seg->SubFrames[0]));
  Seg->SubDisplay  = (uint32_t *)calloc ((size_t)Seg->UnitCount + 1u, sizeof (Seg->SubDisplay[0]));
  if ((Count.UnitDepth == NULL) || (Count.UnitFrames == NULL) || (Count.UnitOutput == NULL) ||
      (Seg->SubStart == NULL) || (Seg->SubBitDepth == NULL) || (Seg->SubFrames == NULL) ||
      (Seg->SubDisplay == NULL)) {
    snprintf (Why, Cap, "calloc failed for the %u unit table(s) of %s", (unsigned)Seg->UnitCount, Path);
    free (Count.UnitDepth);
    free (Count.UnitFrames);
    free (Count.UnitOutput);
    VcfAv1Free (Seg);
    free (Data);
    return VCF_ERROR;
  }
  memset (&View, 0, sizeof (View));
  memset (&Stat, 0, sizeof (Stat));
  View.Name      = Seg->C.Name;
  View.Units     = Seg->Units;
  View.UnitCount = Seg->UnitCount;
  View.UnitKind  = Kind;
  if (Vpda1WalkEx (&View, VcfAv1CountVisit, &Count, Why, Cap, &Stat) == 0) {
    char Text[640];

    Rc = VcfClassifyAv1Walk (Why);
    /* 序列头在能力之外的原句与加时间单元表之前逐字相同（以路径开头、字段写成
       field=value）：-scan -regs 的 DUMPSTOP 与 CONF-SCAN 因此不变。 */
    snprintf (Text, sizeof (Text), "%s", Why);
    {
      const char *At = strstr (Text, ": sequence header failed at ");

      if ((strncmp (Text, "temporal unit ", 14) == 0) && (At != NULL)) {
        snprintf (Why, Cap, "%s%s", Path, At);
      }
    }
    free (Count.UnitDepth);
    free (Count.UnitFrames);
    free (Count.UnitOutput);
    VcfAv1Free (Seg);
    free (Data);
    return Rc;
  }
  Seg->Dropped = Stat.Dropped;
  if (Stat.Dropped != 0u) {
    printf ("INFO  av1: %s: operating point 0 idc=0x%x, %u OBU(s) dropped\n", Seg->C.Name,
            (unsigned)Stat.Idc, (unsigned)Stat.Dropped);
  }
  /* 子段：序列头之间的位深变化时切（新的编码视频序列从显示的关键帧开始，不跨子段引用）。
     切点是新位深第一个有帧的单元之前、最近一个带序列头的单元（不早于上一子段的起点之后）：
     新序列头所在单元的帧可能都被新操作点丢掉，子段从它开始才读得到这个序列头。切点前移时
     移过的单元没有帧（有帧就会先按位深切），各子段的帧数与输出数不变。 */
  {
    uint32_t Sub = 0u;

    Seg->SubStart[0]    = 0u;
    Seg->SubBitDepth[0] = 0u;
    for (I = 0u; I < Seg->UnitCount; I++) {
      uint32_t Depth = Count.UnitDepth[I];

      if ((Depth != 0u) && (Depth != Seg->SubBitDepth[Sub])) {
        if (Seg->SubBitDepth[Sub] == 0u) {
          Seg->SubBitDepth[Sub] = Depth;   /* 第一个有帧的单元：这几个单元归入第一段 */
        } else {
          uint32_t Start = I;

          while ((Start > Seg->SubStart[Sub] + 1u) && (Vpda1UnitHasSeq (&Seg->Units[Start], Kind) == 0) &&
                 (Count.UnitFrames[Start - 1u] == 0u)) {
            Start--;
          }
          Sub++;
          Seg->SubStart[Sub]    = Start;
          Seg->SubBitDepth[Sub] = Depth;
        }
      }
      Seg->SubFrames[Sub]  += Count.UnitFrames[I];
      Seg->SubDisplay[Sub] += Count.UnitOutput[I];
    }
    Seg->SubCount = Sub + 1u;
    Seg->SubStart[Seg->SubCount] = Seg->UnitCount;
  }
  free (Count.UnitDepth);
  free (Count.UnitFrames);
  free (Count.UnitOutput);
  Seg->C.Codec       = VCF_CODEC_AV1;
  /* 段宽高：IVF 取文件头，其余取最大帧尺寸（没有文件头）。 */
  Seg->C.Width       = (Kind == VPA_UNIT_IVF) ? (uint32_t)Head.Width : Count.Width;
  Seg->C.Height      = (Kind == VPA_UNIT_IVF) ? (uint32_t)Head.Height : Count.Height;
  Seg->C.CodedWidth  = Seg->C.Width;
  Seg->C.CodedHeight = Seg->C.Height;
  Seg->C.BitDepth    = Seg->SubBitDepth[0];
  Seg->C.FrameCount  = Count.Frames;
  Seg->C.OutputCount = Count.Display;
  Seg->C.SubSegments = Seg->SubCount;
  Seg->C.HasCrc      = 0u;
  Seg->C.Data        = Data;
  Seg->C.Bytes       = Bytes;
  Seg->DisplayCount  = Count.Display;
  return VCF_PASS;
}

static inline void
VcfAv1Free (VCF_AV1_SEG *Seg)
{
  free (Seg->Units);
  free (Seg->SubStart);
  free (Seg->SubBitDepth);
  free (Seg->SubFrames);
  free (Seg->SubDisplay);
  free (Seg->C.Data);
  memset (Seg, 0, sizeof (*Seg));
}

#endif /* VDECPROBE_CONFBUILD_H */
