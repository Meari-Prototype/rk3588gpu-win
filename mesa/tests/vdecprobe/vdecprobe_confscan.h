/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_confscan.h：-scan 设备段：逐帧过寄存器库、-regs 的四类行、旧格式、VP8 与 JPEG。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_conffile.h 原样搬出。只经伞头 vdecprobe_conffile.h 在 #ifndef VDECPROBE_CONFFILE_PURE
 * 里包含（定义 VDECPROBE_CONFFILE_PURE 时不编入），单独包含会缺前置定义。
 */

#ifndef VDECPROBE_CONFSCAN_H
#define VDECPROBE_CONFSCAN_H

#include "vcodec_mpeg2.h"    /* 旧格式一段的写表入口（-scan 逐幅图像过库） */
#include "vcodec_mpeg4.h"    /* MPEG-4 Part 2 一段的写表入口（-scan 逐个 VOP 过库） */
#include "vcodec_jpeg.h"     /* JPEG 一段的入口（-scan 逐张过库）；vdecprobe_jpeg.h 的设备段已先包含它，这里取第二次包含 */

/* 一段的扫描结论：由调用方按它写 CONF-SCAN 行，或由 VcfScanOne 直接写出。 */
typedef struct {
  uint32_t Result;
  uint32_t Decode;      /* 过库且被库接受的帧数 */
  uint32_t Output;
  uint32_t Written;     /* -regs：已写表的帧数（entries 行数）；停写之后不再增加 */
  uint32_t HaveStop;    /* -regs：StopAt 与 StopWhy 有效（第一个停写点，此后不再改写） */
  uint32_t StopAt;
  char     StopWhy[640];
  char     Reason[512];
} VCF_SCAN_OUT;

/* -scan 的写表开关，由 VcfScanOne 经 VcfScanSeg 传到四个扫描函数。 */
#define VCF_SCAN_REGS 1u   /* -regs：每个被库接受的帧写一组 DUMP 行，停写处写 DUMPSTOP */
#define VCF_SCAN_MEM  2u   /* -mem：另写 DUMPMAP 与 DUMPMEM（只与 -regs 同给） */

/* ---- -scan -regs 的四类行 -------------------------------------------------------------------------------------- */

/* 一帧的写表：一行 entries 与 n 行 entry。行形与 -dump 的 H.264 这两行逐字相同，比较器只读这两种
   行；-dump 的要点行（尺寸、POC、片位置、量化矩阵）不写。 */
static inline void
VcfScanWriteTable (const char *Name, uint32_t Frame, const RKG_VID_SUB_PRIV *Sp)
{
  uint32_t AddrCount = 0u;
  uint32_t J;

  for (J = 0u; J < Sp->Count; J++) {
    if ((Sp->Entry[J].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      AddrCount++;
    }
  }
  printf ("DUMP %s frame %u: entries=%u addresses=%u\n", Name, (unsigned)Frame, (unsigned)Sp->Count,
          (unsigned)AddrCount);
  for (J = 0u; J < Sp->Count; J++) {
    printf ("DUMP %s frame %u: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", Name, (unsigned)Frame,
            (unsigned)J, (unsigned)Sp->Entry[J].Reg, (unsigned)Sp->Entry[J].Flags, (unsigned)Sp->Entry[J].Value);
  }
}

/* 停写：记下已写表的帧数与原因。只保留第一个停写点。子段换块图与随后某一帧被拒都可能发生，
   两者都停在同一批已写表帧数上（后者之前不再写表），比较器却只收一行 DUMPSTOP；先到一个更早
   说明"从这里起没有表"，也说明停写的主因。 */
static inline void
VcfScanStop (VCF_SCAN_OUT *Out, const char *Text)
{
  if (Out->HaveStop != 0u) {
    return;
  }
  Out->HaveStop = 1u;
  Out->StopAt   = Out->Written;
  snprintf (Out->StopWhy, sizeof (Out->StopWhy), "%s", Text);
}

/* H.264 一个子段的块图：码流、私有表、行缓冲各一块，每块表面一块（数据区之后是它自己的 colmv）。
   块名、次序与 size 的取法与 -dump 的 VpDumpPlan 相同。 */
static inline void
VcfScanMapH264 (const char *Name, const VP_DUMP_BLOCK *B)
{
  char     BlockName[32];
  uint64_t ColmvOff = VpAlignUp (B->Layout.Surface.Size, VPD_SURFACE_ALIGN);
  uint32_t I;

  VpMemMap (Name, "stream", B->StreamGpu, B->Layout.StreamSize);
  VpMemMap (Name, "priv", B->PrivGpu, B->Layout.Priv.Size);
  VpMemMap (Name, "rcb", B->RcbGpu, B->Layout.RcbSize);
  for (I = 0u; I < B->SurfaceCount; I++) {
    snprintf (BlockName, sizeof (BlockName), "surface[%u]", I);
    VpMemMap (Name, BlockName, B->LumaGpu[I], ColmvOff + B->Layout.ColmvSize);
  }
}

/* HEVC 一个子段的块图：与 -dump 的 VpdhDumpSegment 相同（stream、priv、rcb 与十七块 surface）。 */
static inline void
VcfScanMapHevc (const char *Name, const VPDH_DUMP *B)
{
  char     BlockName[32];
  uint64_t ColmvOff = VpAlignUp (B->Layout.SurfaceSize, VPD_SURFACE_ALIGN);
  uint32_t I;

  VpMemMap (Name, "stream", B->StreamGpu, B->Layout.StreamSize);
  VpMemMap (Name, "priv", B->PrivGpu, B->Layout.Priv.Size);
  VpMemMap (Name, "rcb", B->RcbGpu, B->Layout.RcbSize);
  for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
    snprintf (BlockName, sizeof (BlockName), "surface[%u]", I);
    VpMemMap (Name, BlockName, B->LumaGpu[I], ColmvOff + B->Layout.ColmvSize);
  }
}

/* HEVC 一帧的三张私有表：与 -dump 的同名分支相同（地址寄存器取值非 0 的那张才写）。 */
static inline void
VcfScanMemHevc (const char *Name, uint32_t Frame, const RKG_VID_SUB_PRIV *Sp, const VPDH_DUMP *B,
                const uint8_t *PrivCpu)
{
  uint32_t Value;

  Value = VpMemRegValue (Sp, VP_MEM_REG_SPSPPS);
  if (Value != 0u) {
    VpMemTable (Name, Frame, "spspps", VP_MEM_REG_SPSPPS, Value - B->PrivGpu,
                PrivCpu + B->Layout.Priv.SpsPpsOffset, VCODEC_HEVC_PRIV_SPSPPS_SIZE);
  }
  Value = VpMemRegValue (Sp, VP_MEM_REG_RPS);
  if (Value != 0u) {
    VpMemTable (Name, Frame, "rps", VP_MEM_REG_RPS, Value - B->PrivGpu, PrivCpu + B->Layout.Priv.RpsOffset,
                VCODEC_HEVC_PRIV_RPS_SIZE);
  }
  Value = VpMemRegValue (Sp, VP_MEM_REG_SCALING);
  if (Value != 0u) {
    VpMemTable (Name, Frame, "scaling", VP_MEM_REG_SCALING, Value - B->PrivGpu,
                PrivCpu + B->Layout.Priv.ScalingOffset, VCODEC_HEVC_SCL_SIZE);
  }
}

/* 一组候选集合项：<DeltaPoc>:<UsedByCurrPic>，逗号分隔，空集写 -。 */
static inline void
VcfScanRpsItems (const int32_t *DeltaPoc, const uint32_t *Used, uint32_t Count)
{
  uint32_t I;

  if (Count == 0u) {
    printf ("-");
    return;
  }
  for (I = 0u; I < Count; I++) {
    printf ("%s%d:%u", (I == 0u) ? "" : ",", (int)DeltaPoc[I], (unsigned)Used[I]);
  }
}

/* HEVC 一帧的 DUMPRPS 行（行形见文件头）：第一个片段的片头显式给出短期集合且做帧间预测时才写，
   其余帧不写。数据全部取自探针自己的片头解析（HpheSliceParse），不取寄存器库的解析结果：对照台
   用它核对库写的表，两份独立的实现才能互相核对。 */
static inline void
VcfScanRpsHevc (const char *Name, uint32_t Frame, const HPHE_SPS *Sps, const HPHE_SLICE *Slice)
{
  uint32_t J;

  if ((Slice->ShortTermRefPicSetSpsFlag != 0u) || (Slice->InterRefPicSetPredictionFlag == 0u)) {
    return;
  }
  printf ("DUMPRPS %s frame %u: st_rps_idx=%u ref_rps_idx=%u delta_rps=%d num_delta=%u used=", Name,
          (unsigned)Frame, (unsigned)Sps->NumShortTermRps,
          (unsigned)(Sps->NumShortTermRps - (Slice->DeltaIdxMinus1 + 1u)), (int)Slice->DeltaRps,
          (unsigned)Slice->NumDeltaRef);
  for (J = 0u; J <= Slice->NumDeltaRef; J++) {
    printf ("%u", (unsigned)Slice->UsedByCurrPicFlag[J]);
  }
  printf (" use_delta=");
  for (J = 0u; J <= Slice->NumDeltaRef; J++) {
    printf ("%u", (unsigned)Slice->UseDeltaFlag[J]);
  }
  printf (" s0=");
  VcfScanRpsItems (Slice->ShortTermRps.DeltaPocS0, Slice->ShortTermRps.UsedS0,
                   Slice->ShortTermRps.NumNegative);
  printf (" s1=");
  VcfScanRpsItems (Slice->ShortTermRps.DeltaPocS1, Slice->ShortTermRps.UsedS1,
                   Slice->ShortTermRps.NumPositive);
  printf ("\n");
}

/* VP9 的块图：与 -dump 的 Vp9DumpSegment 相同（码流、上下文、段图、行缓冲、每帧块与十块表面）。 */
static inline void
VcfScanMapVp9 (const char *Name, const VPD9_DUMP *B)
{
  char     BlockName[32];
  uint64_t ColmvOff = (((B->Layout.SurfaceSize + VPD_SURFACE_ALIGN - 1u) / VPD_SURFACE_ALIGN) *
                       VPD_SURFACE_ALIGN);
  uint32_t I;

  VpMemMap (Name, "stream", B->StreamGpu, B->Layout.StreamSize);
  VpMemMap (Name, "ctx", B->CtxGpu, B->Layout.CtxSize);
  VpMemMap (Name, "segmap", B->SegMapGpu, B->Layout.SegMapSize);
  VpMemMap (Name, "rcb", B->RcbGpu, B->Layout.RcbSize);
  VpMemMap (Name, "perframe", B->PerFrameGpu, B->Layout.PerFrameSize);
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
    snprintf (BlockName, sizeof (BlockName), "surface[%u]", I);
    VpMemMap (Name, BlockName, B->LumaGpu[I], ColmvOff + B->Layout.ColmvSize);
  }
}

/* VP9 一帧的差分表：与 -dump 的同名分支相同（在每帧块的偏移 0，地址寄存器取值非 0 时才写）。 */
static inline void
VcfScanMemVp9 (const char *Name, uint32_t Frame, const RKG_VID_SUB_PRIV *Sp, const VPD9_DUMP *B,
               const uint8_t *PerFrameCpu)
{
  uint32_t Value = VpMemRegValue (Sp, VPD9_MEM_REG_DELTA);

  if (Value != 0u) {
    VpMemTable (Name, Frame, "delta", VPD9_MEM_REG_DELTA, Value - B->PerFrameGpu, PerFrameCpu,
                VCODEC_VP9_DELTA_SIZE);
  }
}

/* H.264：每个子段各建一次假地址与私有表，逐张图像重解片头、填 DXVA、排这一帧的码流，再
   调库的写表入口。库拒绝时按 VcfClassifyH264Lib 归类并停止这一段。Flags 带 VCF_SCAN_REGS 时
   每个被接受的帧写一组 DUMP 行，带 VCF_SCAN_MEM 时另写块图与三张私有表。 */
static inline uint32_t
VcfScanH264 (VCF_H264_SEG *Seg, VCF_SCAN_OUT *Out, uint32_t Flags)
{
  const int              Regs = ((Flags & VCF_SCAN_REGS) != 0u) ? 1 : 0;
  const int              Mem  = ((Flags & VCF_SCAN_MEM) != 0u) ? 1 : 0;
  VCODEC_H264_BUILD_IN   Bi;
  VCODEC_H264_ERROR      He;
  RKG_VID_SUB_PRIV       Sp;
  VCODEC_H264_SURFACE    Surfaces[VCODEC_H264_SURFACE_COUNT];
  VPH_SLICE              Slices[VPH_MAX_SLICES];
  DXVA_Slice_H264_Short  Short[VPH_MAX_SLICES];
  VPH_DPB                Dpb;
  VP_DUMP_BLOCK          B;
  VP_PLAN                Plan;
  VCF_H264_PREP          Prep;
  VCF_H264_SURFACES      Surf;
  VCF_H264_CHECK         Chk;
  uint8_t               *Rbsp;
  uint8_t               *PrivCpu = NULL;
  uint8_t               *StreamCpu = NULL;
  size_t                 StreamCap = 0u;
  uint32_t               MaxStream = 0u;
  uint32_t               SurfCount;
  uint32_t               NonExistTotal;
  uint32_t               I;
  uint32_t               J;
  uint32_t               Sub;

  Out->Result = VCF_PASS;
  Out->Decode = 0u;
  Out->Output = Seg->C.OutputCount;
  Out->Reason[0] = '\0';
  Rbsp = (uint8_t *)malloc (Seg->C.Bytes + 1u);
  if (Rbsp == NULL) {
    snprintf (Out->Reason, sizeof (Out->Reason), "malloc(%u) failed for the RBSP buffer",
              (unsigned)Seg->C.Bytes);
    Out->Result = VCF_ERROR;
    return VCF_ERROR;
  }
  /* 输出单元与表面号的取法与 -h264 -file 相同：单元表由建段给定，场对的第二场取第一场那块表面
     （硬件把两个场写进同一块表面，参考 DPB 才能把两场并成一项）。 */
  memset (&Surf, 0, sizeof (Surf));
  /* 解码一侧的第二遍（VcfH264Check*）：每张图像解完之后按附录 C.4 再走一步输出 DPB，与建段表
     逐项比对撞出、丢弃与不存在帧数。撞出与丢弃仍以建段表为准，这一遍只作核对。 */
  memset (&Chk, 0, sizeof (Chk));
  if (VcfH264CheckStart (&Chk, Seg) != VCF_PASS) {
    snprintf (Out->Reason, sizeof (Out->Reason), "malloc(%u) failed for the surface numbers of the second output "
              "pass", (unsigned)(Seg->UnitCount * sizeof (uint32_t)));
    Out->Result = VCF_ERROR;
    free (Rbsp);
    return VCF_ERROR;
  }
  Surf.Check = (Chk.Active != 0) ? &Chk : NULL;
  for (I = 0u, NonExistTotal = 0u; I < Seg->C.FrameCount; I++) {
    NonExistTotal += Seg->NonExist[I];
  }
  /* 码流块按"一张图像的全部片首尾相接、每片前面换成三字节起始码"的上界取，片位置的字节数
     含起始码，因此直接求和是上界。 */
  for (I = 0u; I < Seg->C.FrameCount; I++) {
    uint32_t Total = 0u;

    for (J = 0u; J < Seg->Pic[I].Pic.SliceCount; J++) {
      Total += (uint32_t)Seg->Pic[I].Pic.Slices[J].Bytes;
    }
    if (Total > MaxStream) {
      MaxStream = Total;
    }
  }
  StreamCap = ((size_t)MaxStream + 15u) & ~(size_t)15u;
  for (Sub = 0u; Sub < Seg->C.SubSegments; Sub++) {
    const VPH_SPS *Sps = (const VPH_SPS *)Seg->Pic[Seg->SubStart[Sub]].Pic.Sps;
    const char    *Why = "";
    uint32_t       First = Seg->SubStart[Sub];
    uint32_t       Last = (Sub + 1u < Seg->C.SubSegments) ? Seg->SubStart[Sub + 1u] : Seg->C.FrameCount;
    uint32_t       Frame;
    uint32_t       Rc;
    uint32_t       Surface = 0u;
    int            Write = Regs;

    /* 假地址与私有表按这个子段的编码尺寸算：硬件按 SPS 的宏块数写满整帧，表面行距不能小于
       align(编码宽, 64)（vcodec_h264_build 用 wFrameWidthInMbsMinus1 核对）；裁剪后的可见尺寸
       只用于读数行。表面号不超过 16 个（H.264 的 DPB 上限是 16），每张图用 VcfH264PickSurface
       取一个不在参考 DPB、也不被尚未输出的帧占着的号。 */
    memset (&Plan, 0, sizeof (Plan));
    snprintf (Plan.Name, sizeof (Plan.Name), "%s", Seg->C.Name);
    Plan.Width          = Sps->PicWidthInMbs * 16u;
    Plan.Height         = Sps->FrameHeightInMbs * 16u;
    Plan.Sps            = *Sps;
    Plan.MaxStreamBytes = MaxStream;
    SurfCount = (Last - First);
    if (SurfCount > VPD_MAX_SURFACES) {
      SurfCount = VPD_MAX_SURFACES;
    }
    Plan.SurfaceCount = SurfCount;
    if (VpDumpBlocks (&Plan, &B, &Why) == 0) {
      snprintf (Out->Reason, sizeof (Out->Reason), "layout refused at %s (sub-segment %u)", Why,
                (unsigned)Sub);
      Out->Result = VCF_UNSUPPORTED;
      free (Rbsp);
      return Out->Result;
    }
    /* 比较器一段只收一份块图（写在第一张表之前），而第二个子段的块图与第一个不同：从第二个子段
       起停写，扫描本身照旧走完。 */
    if (Sub > 0u) {
      Write = 0;
      if (Regs != 0) {
        char Text[128];

        snprintf (Text, sizeof (Text), "sub-segment %u starts (the block map changes)", (unsigned)Sub);
        VcfScanStop (Out, Text);
      }
    }
    if ((Mem != 0) && (Sub == 0u)) {
      VcfScanMapH264 (Seg->C.Name, &B);
    }
    PrivCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.Priv.Size);
    if (PrivCpu == NULL) {
      snprintf (Out->Reason, sizeof (Out->Reason), "calloc(%u) failed for the private table",
                (unsigned)B.Layout.Priv.Size);
      Out->Result = VCF_ERROR;
      free (Rbsp);
      return Out->Result;
    }
    if (vcodec_h264_priv_init (PrivCpu, (uint32_t)B.Layout.Priv.Size, &He) != VCODEC_H264_OK) {
      snprintf (Out->Reason, sizeof (Out->Reason), "private table refused %s=%u (%s)",
                (He.Field != NULL) ? He.Field : "?", (unsigned)He.Value, vcodec_h264_reason_name (He.Code));
      Out->Result = VCF_ERROR;
      free (PrivCpu);
      free (Rbsp);
      return Out->Result;
    }
    memset (Surfaces, 0, sizeof (Surfaces));
    for (I = 0u; I < SurfCount; I++) {
      Surfaces[I].LumaGpu    = B.LumaGpu[I];
      Surfaces[I].ColmvGpu   = B.ColmvGpu[I];
      Surfaces[I].FieldCoded = 0u;
      Surfaces[I].ColmvValid = 1u;
    }
    StreamCpu = (uint8_t *)calloc (1u, StreamCap);
    if (StreamCpu == NULL) {
      snprintf (Out->Reason, sizeof (Out->Reason), "calloc(%u) failed for the stream block",
                (unsigned)StreamCap);
      Out->Result = VCF_ERROR;
      goto Fail;
    }
    VphDpbInit (&Dpb);
    VcfH264CheckDpb (&Chk, Sps);
    for (Frame = First; Frame < Last; Frame++) {
      VCF_H264_UNIT *U = &Seg->Units[Seg->UnitOf[Frame]];

      if (U->Second == Frame) {
        Surface = U->Surface;   /* 场对的第二场写进第一场那块表面 */
      } else if (VcfH264PickSurface (&Dpb, NULL, 0u, 0u, Frame, SurfCount, &Surface, Out->Reason,
                                     sizeof (Out->Reason)) == 0) {
        Out->Result = VCF_ERROR;
        goto Fail;
      }
      if (U->Second != Frame) {
        U->Surface = Surface;
      }
      Surf.SurfaceCount = SurfCount;
      Rc = VcfH264CheckBegin (&Chk, Seg, Frame, &Dpb, Out->Reason, sizeof (Out->Reason));
      if (Rc != VCF_PASS) {
        Out->Result = VCF_ERROR;
        goto Fail;
      }
      Rc = VcfH264Prepare (Seg, Frame, &Dpb, Surface, Slices, Short, Rbsp, Seg->C.Bytes + 1u,
                           StreamCpu, StreamCap, &Prep, &Surf, Out->Reason, sizeof (Out->Reason));
      if (Rc != VCF_PASS) {
        Out->Result = Rc;
        goto Fail;
      }
      /* 走读两遍一致：这一张的撞出、丢弃与不存在帧数都要与建段表相同，否则输出次序与序号会错位 */
      Rc = VcfH264CheckPicture (&Chk, Seg, Frame, Surface, Surf.NewCount, &Prep.Info, &Dpb, Out->Reason,
                                sizeof (Out->Reason));
      if (Rc != VCF_PASS) {
        Out->Result = VCF_ERROR;
        goto Fail;
      }
      /* 表面表里本张图那一项记"这块表面按场编码"，与 -h264 -file 写法相同：库把参考的 field 位
         取自这一项（reg099～102 的 bit0）。ColmvValid 不变。 */
      Surfaces[Surface].FieldCoded = (uint8_t)((Prep.Params.field_pic_flag != 0u) ? 1u : 0u);
      memset (&Bi, 0, sizeof (Bi));
      Bi.Pic             = &Prep.Params;
      Bi.Qm              = &Prep.Qm;
      Bi.Slices          = Short;
      Bi.SliceCount      = Prep.SliceCount;
      Bi.StreamGpu       = (uint32_t)B.StreamGpu;
      Bi.StreamCpu       = StreamCpu;
      Bi.StreamLength    = Prep.PackedBytes;
      Bi.StreamCapacity  = (uint32_t)(((size_t)Prep.PackedBytes + 15u) & ~(size_t)15u);
      Bi.Surfaces        = Surfaces;
      Bi.OutputStride    = B.Layout.Surface.Stride;
      Bi.OutputHeight    = B.Layout.Surface.Height;
      Bi.PrivGpu         = (uint32_t)B.PrivGpu;
      Bi.PrivCpu         = PrivCpu;
      Bi.RcbGpu          = (uint32_t)B.RcbGpu;
      Bi.ResvStart       = VP_DUMP_RESV_START;
      Bi.ResvSize        = VP_DUMP_RESV_SIZE;
      Bi.TimeoutThreshold = 0u;
      /* 本探针不给灰色表面（上面把 Bi 整块清 0），没有可用参考时错误参考是当前帧，写表与三参数
         接口时相同；Out 报出的错误参考类别本探针不用，传 NULL */
      Rc = vcodec_h264_build (&Bi, &Sp, NULL, &He);
      if (Rc != VCODEC_H264_OK) {
        snprintf (Out->Reason, sizeof (Out->Reason), "library refused %s=%u (%s)",
                  (He.Field != NULL) ? He.Field : "?", (unsigned)He.Value, vcodec_h264_reason_name (He.Code));
        Out->Result = VcfClassifyH264Lib (Rc);
        goto Fail;
      }
      if (Write != 0) {
        VcfScanWriteTable (Seg->C.Name, Frame, &Sp);
        if (Mem != 0) {
          VpMemH264 (Seg->C.Name, Frame, &Sp, &B, PrivCpu);
        }
        Out->Written++;
      }
      Out->Decode++;
    }
    Rc = VcfH264CheckFlush (&Chk, Seg, (Last > 0u) ? (Last - 1u) : 0u,
                            (Sub + 1u == Seg->C.SubSegments) ? 1u : 0u, Out->Reason,
                            sizeof (Out->Reason));
    if (Rc != VCF_PASS) {
      Out->Result = VCF_ERROR;
      goto Fail;
    }
    free (PrivCpu);
    PrivCpu = NULL;
    free (StreamCpu);
    StreamCpu = NULL;
  }
  if (NonExistTotal != 0u) {
    printf ("INFO  h264: %s: %u non-existing frame(s) took a surface%c", Seg->C.Name,
            (unsigned)NonExistTotal, 10);
  }
  VcfH264CheckFree (&Chk);
  free (Rbsp);
  return VCF_PASS;

Fail:
  VcfH264CheckFree (&Chk);
  free (PrivCpu);
  free (StreamCpu);
  free (Rbsp);
  return Out->Result;
}

/* H.265：每个子段各建一次假地址与私有表，逐张图像重解片头、按 8.3.2 推参考集、填 DXVA、
   排这一帧的码流，再调库的写表入口。被跳过的 RASL 不过库。Flags 带 VCF_SCAN_REGS 时每个被
   接受的帧写一组 DUMP 行（被跳过的 RASL 不写），带 VCF_SCAN_MEM 时另写块图与三张私有表。 */
static inline uint32_t
VcfScanHevc (VCF_HEVC_SEG *Seg, VCF_SCAN_OUT *Out, uint32_t Flags)
{
  const int              Regs = ((Flags & VCF_SCAN_REGS) != 0u) ? 1 : 0;
  const int              Mem  = ((Flags & VCF_SCAN_MEM) != 0u) ? 1 : 0;
  VCODEC_HEVC_BUILD_IN   Bi;
  VCODEC_HEVC_BUILD_OUT  Bo;
  VCODEC_HEVC_ERROR      He;
  VCODEC_LAYOUT_ERROR    Le;
  RKG_VID_SUB_PRIV       Sp;
  VCODEC_HEVC_SURFACE    Surfaces[VPDH_SURFACE_POOL];
  HPHE_SLICE            *Slices = NULL;
  HPHE_NAL              *Nals = NULL;
  HPHE_DPB               Dpb;
  HPHE_SURFACES          Pool;
  DXVA_Slice_HEVC_Short *Short = NULL;
  VDVH_SEGMENT           Seg2;
  VDVH_FRAME            *Frames = NULL;
  VPDH_DUMP              B;
  uint8_t               *Rbsp;
  uint8_t               *PrivCpu = NULL;
  uint8_t               *StreamCpu = NULL;
  uint32_t               MaxStream = 0u;
  uint32_t               Stride;
  uint32_t               HeightAligned;
  uint32_t               I;
  uint32_t               J;
  uint32_t               Sub;
  uint32_t               Evicted = 0u;   /* DPB 满而被撞出的图数（同一段只写第一次的原因） */

  Out->Result = VCF_PASS;
  Out->Decode = 0u;
  Out->Output = Seg->C.OutputCount;
  Out->Reason[0] = '\0';
  Rbsp = (uint8_t *)malloc (Seg->C.Bytes + 1u);
  Slices = (HPHE_SLICE *)calloc (HPHE_MAX_SLICES, sizeof (Slices[0]));
  Nals = (HPHE_NAL *)calloc (HPHE_MAX_SLICES, sizeof (Nals[0]));
  Short = (DXVA_Slice_HEVC_Short *)calloc (HPHE_MAX_SLICES, sizeof (Short[0]));
  Frames = (VDVH_FRAME *)calloc (Seg->C.FrameCount, sizeof (Frames[0]));
  if ((Rbsp == NULL) || (Slices == NULL) || (Nals == NULL) || (Short == NULL) || (Frames == NULL)) {
    snprintf (Out->Reason, sizeof (Out->Reason), "malloc failed for the slice, NAL or frame tables");
    Out->Result = VCF_ERROR;
    goto Fail;
  }
  /* 码流块按"一张图像的全部片段首尾相接、每片前面换成三字节起始码"的上界取。 */
  for (I = 0u; I < Seg->C.FrameCount; I++) {
    uint32_t Total = 0u;

    for (J = 0u; J < Seg->Pic[I].Pic.SliceCount; J++) {
      Total += (uint32_t)Seg->Pic[I].Pic.Slices[J].Bytes;
    }
    Frames[I].Bytes = Total;
    if (Total > MaxStream) {
      MaxStream = Total;
    }
  }
  memset (&Seg2, 0, sizeof (Seg2));
  Seg2.Name   = Seg->C.Name;
  Seg2.Frames = Frames;
  for (Sub = 0u; Sub < Seg->C.SubSegments; Sub++) {
    const HPHE_SPS *SubSps = (const HPHE_SPS *)Seg->Pic[Seg->SubStart[Sub]].Pic.Sps;
    uint32_t        First = Seg->SubStart[Sub];
    uint32_t        Last = (Sub + 1u < Seg->C.SubSegments) ? Seg->SubStart[Sub + 1u] : Seg->C.FrameCount;
    uint32_t        Frame;
    int             Write = Regs;

    /* 这个子段的编码尺寸、位深与 CTB。布局层的能力检查先做一次：库的尺寸界、位深与 CTB 都
       在这里拒，而 -dump 的取址函数在拒绝时会写一行，所以先判过它再调用。 */
    Seg2.CodedWidth  = SubSps->Width;
    Seg2.CodedHeight = SubSps->Height;
    Seg2.BitDepth    = 8u + SubSps->BitDepthLumaMinus8;
    Seg2.CtbLog2     = SubSps->Log2MinLumaCbSizeMinus3 + 3u + SubSps->Log2DiffMaxMinLumaCbSize;
    Seg2.Width       = Seg2.CodedWidth - (SubSps->ConfWinLeftOffset + SubSps->ConfWinRightOffset) * 2u;
    Seg2.Height      = Seg2.CodedHeight - (SubSps->ConfWinTopOffset + SubSps->ConfWinBottomOffset) * 2u;
    Seg2.FrameCount  = Seg->C.FrameCount;
    Stride        = VpdhStride (Seg2.CodedWidth, Seg2.BitDepth);
    HeightAligned = VpdhHeightAligned (Seg2.CodedHeight);
    if (vcodec_hevc_layout (Seg2.CodedWidth, Seg2.CodedHeight, Seg2.BitDepth, (1u << Seg2.CtbLog2),
                            Stride, HeightAligned, MaxStream, NULL, &Le) != VCODEC_HEVC_LAYOUT_OK) {
      snprintf (Out->Reason, sizeof (Out->Reason), "layout refused %s=%u (%s)",
                (Le.Field != NULL) ? Le.Field : "?", (unsigned)Le.Value,
                vcodec_hevc_layout_reason_name (Le.Code));
      Out->Result = VcfClassifyHevcLib (VCF_HEVC_LIB_LAYOUT, (uint32_t)Le.Code);
      goto Fail;
    }
    if (VpdhDumpBlocks (&Seg2, &B, &MaxStream) == 0) {
      snprintf (Out->Reason, sizeof (Out->Reason), "the fake addresses do not fit %s (sub-segment %u)",
                Seg->C.Name, (unsigned)Sub);
      Out->Result = VCF_ERROR;
      goto Fail;
    }
    /* 比较器一段只收一份块图（写在第一张表之前），而第二个子段的块图与第一个不同：从第二个子段
       起停写，扫描本身照旧走完。 */
    if (Sub > 0u) {
      Write = 0;
      if (Regs != 0) {
        char Text[128];

        snprintf (Text, sizeof (Text), "sub-segment %u starts (the block map changes)", (unsigned)Sub);
        VcfScanStop (Out, Text);
      }
    }
    if ((Mem != 0) && (Sub == 0u)) {
      VcfScanMapHevc (Seg->C.Name, &B);
    }
    PrivCpu   = (uint8_t *)calloc (1u, (size_t)B.Layout.Priv.Size);
    StreamCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.StreamSize);
    if ((PrivCpu == NULL) || (StreamCpu == NULL)) {
      snprintf (Out->Reason, sizeof (Out->Reason), "calloc failed for the private table or the stream block");
      Out->Result = VCF_ERROR;
      goto Fail;
    }
    memset (Surfaces, 0, sizeof (Surfaces));
    for (I = 0u; I < VPDH_SURFACE_POOL; I++) {
      Surfaces[I].LumaGpu       = B.LumaGpu[I];
      Surfaces[I].ColmvGpu      = B.ColmvGpu[I];
      Surfaces[I].Stride        = B.Stride;
      Surfaces[I].HeightAligned = B.HeightAligned;
      Surfaces[I].BitDepth      = B.BitDepth;
      Surfaces[I].ColmvValid    = 1u;
    }
    if (vcodec_hevc_priv_init (PrivCpu, (uint32_t)B.Layout.Priv.Size, &He) != VCODEC_HEVC_OK) {
      snprintf (Out->Reason, sizeof (Out->Reason), "private table refused %s=%u (%s)",
                (He.Field != NULL) ? He.Field : "?", (unsigned)He.Value, vcodec_hevc_reason_name (He.Code));
      Out->Result = VCF_ERROR;
      goto Fail;
    }
    memset (&Dpb, 0, sizeof (Dpb));
    HpheSurfacesClear (&Pool);
    for (Frame = First; Frame < Last; Frame++) {
      const VCS_PICTURE *Pic = &Seg->Pic[Frame].Pic;
      VCF_HEVC_PREP      Prep;
      uint32_t           Rc;

      if (Seg->Pic[Frame].Skip != 0u) {
        continue;   /* 与 NoRaslOutputFlag 为 1 的 IRAP 关联的 RASL：不解码、不建帧 */
      }
      Rc = VcfHevcPrepare (Seg, Frame, 1u, Nals, Slices, Rbsp, Seg->C.Bytes + 1u, &Dpb, &Pool, Short,
                           StreamCpu, (size_t)B.Layout.StreamSize, &Prep, Out->Reason,
                           sizeof (Out->Reason));
      if (Rc != VCF_PASS) {
        Out->Result = Rc;
        goto Fail;
      }
      memset (&Bi, 0, sizeof (Bi));
      Bi.Pic             = &Prep.Params;
      Bi.Qm              = (Prep.HaveQmatrix != 0u) ? &Prep.Qm : NULL;
      Bi.Slices          = Short;
      Bi.SliceCount      = Prep.SliceCount;
      Bi.StreamGpu       = (uint32_t)B.StreamGpu;
      Bi.StreamCpu       = StreamCpu;
      Bi.StreamLength    = Prep.PackedBytes;
      Bi.StreamCapacity  = (uint32_t)B.Layout.StreamSize;
      Bi.Surfaces        = Surfaces;
      Bi.OutputStride    = B.Stride;
      Bi.OutputHeight    = B.HeightAligned;
      Bi.PrivGpu         = (uint32_t)B.PrivGpu;
      Bi.PrivCpu         = PrivCpu;
      Bi.RcbGpu          = (uint32_t)B.RcbGpu;
      Bi.ResvStart       = VP_DUMP_RESV_START;
      Bi.ResvSize        = VP_DUMP_RESV_SIZE;
      Bi.TimeoutThreshold = 0u;
      Rc = vcodec_hevc_build (&Bi, &Sp, &Bo, &He);
      if (Rc != VCODEC_HEVC_OK) {
        snprintf (Out->Reason, sizeof (Out->Reason), "library refused %s=%u (%s)",
                  (He.Field != NULL) ? He.Field : "?", (unsigned)He.Value, vcodec_hevc_reason_name (He.Code));
        Out->Result = VcfClassifyHevcLib (Rc, 0u);
        goto Fail;
      }
      /* 当前图解完一律以短期参考进 DPB（8.1.3 第 4 步），子层非参考图（TRAIL_N 等）也一样：
         SLNR 只是不被同一子层的后续图引用，更高子层的图可以引用它（第 3 节的 NOTE）。表面
         等它离开 DPB 时释放（下一帧的 VcfHevcDpbForFrame 按本帧的参考集移出）；扫描没有输出
         一侧，不另等输出。 */
      VcfHevcDpbAddCounted (&Dpb, &Pool, Prep.Surface, Pic->Poc, Seg->C.Name, Frame, &Evicted);
      if (Write != 0) {
        VcfScanWriteTable (Seg->C.Name, Frame, &Sp);
        if (Mem != 0) {
          VcfScanRpsHevc (Seg->C.Name, Frame, (const HPHE_SPS *)Pic->Sps, &Slices[0]);
          VcfScanMemHevc (Seg->C.Name, Frame, &Sp, &B, PrivCpu);
        }
        Out->Written++;
      }
      Out->Decode++;
    }
    free (PrivCpu);
    PrivCpu = NULL;
    free (StreamCpu);
    StreamCpu = NULL;
  }
  /* DPB 满而被撞出的图：原因在第一次撞出时写过，这里补合计。合规码流不会走到这一步。 */
  if (Evicted > 1u) {
    printf ("INFO  %s: hevc: %u picture(s) were added with a full DPB%c", Seg->C.Name,
            (unsigned)Evicted, 10);
  }
  free (Rbsp);
  free (Slices);
  free (Nals);
  free (Short);
  free (Frames);
  free (PrivCpu);
  free (StreamCpu);
  return VCF_PASS;

Fail:
  free (Rbsp);
  free (Slices);
  free (Nals);
  free (Short);
  free (Frames);
  free (PrivCpu);
  free (StreamCpu);
  return Out->Result;
}

/* VP9：按 -dump 的排法建一次假地址，逐帧重解非压缩头、填 DXVA、调库的写表入口。
   show_existing_frame 不提交、不过库。Flags 带 VCF_SCAN_REGS 时被库接受的帧写一组 DUMP 行，
   show_existing_frame 写一行 not submitted；带 VCF_SCAN_MEM 时另写块图与差分表。 */
static inline uint32_t
VcfScanVp9 (VCF_VP9_SEG *Seg, VCF_SCAN_OUT *Out, uint32_t Flags)
{
  const int           Regs = ((Flags & VCF_SCAN_REGS) != 0u) ? 1 : 0;
  const int           Mem  = ((Flags & VCF_SCAN_MEM) != 0u) ? 1 : 0;
  VDV_VP9_SEGMENT     Seg2;
  VPD9_DUMP           B;
  VCODEC_VP9_STATE    St;
  VPP9_STATE          Vpp;
  VCODEC_VP9_SURFACE  Surfaces[VPD9_SURFACE_TABLE];
  VCODEC_VP9_BUILD_IN Bi;
  VCODEC_VP9_BUILD_OUT Bo;
  VCODEC_VP9_ERROR    Ve;
  VCODEC_LAYOUT_ERROR Le;
  RKG_VID_SUB_PRIV    Sp;
  uint8_t            *StreamCpu = NULL;
  uint8_t            *PerFrameCpu = NULL;
  uint32_t            MaxStream = 0u;
  uint32_t            Stride;
  uint32_t            HeightAligned;
  uint32_t            BitDepth;
  uint32_t            I;
  uint32_t            Rc;

  Out->Result = VCF_PASS;
  Out->Decode = 0u;
  Out->Output = Seg->C.OutputCount;
  memset (&Vpp, 0, sizeof (Vpp));
  /* 布局层的能力检查先做一次：profile 与位深、尺寸界都在这里拒，而 -dump 的取址函数在拒绝
     时会写一行，所以先判过它再调用。 */
  BitDepth     = (Seg->Profile == 2u) ? VCODEC_VP9_BIT_DEPTH_10 : VCODEC_VP9_BIT_DEPTH_8;
  Stride       = Vpd9Stride (Seg->C.Width, BitDepth);
  HeightAligned = Vpd9HeightAligned (Seg->C.Height);
  for (I = 0u; I < Seg->C.FrameCount; I++) {
    if (Seg->Frames[I].Bytes > MaxStream) {
      MaxStream = Seg->Frames[I].Bytes;
    }
  }
  if (vcodec_vp9_layout (Seg->C.Width, Seg->C.Height, BitDepth, Stride, HeightAligned, MaxStream, NULL,
                         &Le) != VCODEC_VP9_LAYOUT_OK) {
    snprintf (Out->Reason, sizeof (Out->Reason), "layout refused %s=%u (%s)",
              (Le.Field != NULL) ? Le.Field : "?", (unsigned)Le.Value, vcodec_vp9_layout_reason_name (Le.Code));
    Out->Result = VcfClassifyVp9Lib (VCF_VP9_LIB_LAYOUT, (uint32_t)Le.Code);
    return Out->Result;
  }
  memset (&Seg2, 0, sizeof (Seg2));
  Seg2.Name         = Seg->C.Name;
  Seg2.Width        = Seg->C.Width;
  Seg2.Height       = Seg->C.Height;
  Seg2.Profile      = Seg->Profile;
  Seg2.FrameCount   = Seg->C.FrameCount;
  Seg2.DisplayCount = Seg->C.OutputCount;
  Seg2.Frames       = Seg->Frames;
  if (Vp9DumpBlocks (&Seg2, &B, &MaxStream) == 0) {
    snprintf (Out->Reason, sizeof (Out->Reason), "the fake addresses do not fit %s", Seg->C.Name);
    Out->Result = VCF_ERROR;
    return Out->Result;
  }
  if (Mem != 0) {
    VcfScanMapVp9 (Seg->C.Name, &B);
  }
  StreamCpu   = (uint8_t *)calloc (1u, (size_t)B.Layout.StreamSize);
  PerFrameCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.PerFrameSize);
  if ((StreamCpu == NULL) || (PerFrameCpu == NULL)) {
    snprintf (Out->Reason, sizeof (Out->Reason), "calloc failed for the stream or per-frame block");
    Out->Result = VCF_ERROR;
    goto Done;
  }
  memset (Surfaces, 0, sizeof (Surfaces));
  for (I = 0u; I < VPP9_MAX_SURFACES; I++) {
    Surfaces[I].YAddress      = B.LumaGpu[I];
    Surfaces[I].ColmvAddress  = B.ColmvGpu[I];
    Surfaces[I].Stride        = B.Stride;
    Surfaces[I].HeightAligned = B.HeightAligned;
    Surfaces[I].BitDepth      = B.BitDepth;
    Surfaces[I].Width         = Seg->C.Width;
    Surfaces[I].Height        = Seg->C.Height;
  }
  if (vcodec_vp9_state_init (&St) != VCODEC_VP9_STATE_OK) {
    snprintf (Out->Reason, sizeof (Out->Reason), "vcodec_vp9_state_init failed");
    Out->Result = VCF_ERROR;
    goto Done;
  }
  Vpp9StateInit (&Vpp);
  for (I = 0u; I < Seg->C.FrameCount; I++) {
    VPP9_HEADER H;
    VPP9_DXVA   Dxva;

    if (Seg->Frames[I].ShowExisting != 0u) {
      if (Regs != 0) {
        printf ("DUMP %s frame %u: show_existing_frame; not submitted\n", Seg->C.Name, (unsigned)I);
      }
      continue;   /* 不提交、不出写表 */
    }
    Rc = (uint32_t)Vpp9ParseHeader (Seg->Frames[I].Data, Seg->Frames[I].Bytes, &Vpp.Slots, &H);
    if (getenv ("VCF_DEBUG") != NULL) {
      uint32_t Z;
      fprintf (stderr, "DBG frame %u: %ux%u type=%u show=%u er=%u reset_ctx=%u intra_only=%u refresh=0x%02X "
               "refs=%u/%u/%u bias=%u/%u/%u from_ref=%d hdr=%u first=%u bytes=%u\n",
               (unsigned)I, (unsigned)H.Width, (unsigned)H.Height, (unsigned)H.FrameType,
               (unsigned)H.ShowFrame, (unsigned)H.ErrorResilient, (unsigned)H.ResetFrameContext,
               (unsigned)H.IntraOnly, (unsigned)H.RefreshFrameFlags,
               (unsigned)H.RefIdx[0], (unsigned)H.RefIdx[1], (unsigned)H.RefIdx[2],
               (unsigned)H.RefSignBias[0], (unsigned)H.RefSignBias[1], (unsigned)H.RefSignBias[2],
               (int)H.SizeFromRef, (unsigned)H.HeaderBytes, (unsigned)H.FirstPartitionSize,
               (unsigned)Seg->Frames[I].Bytes);
      fprintf (stderr, "DBG   lf=%u sharp=%u lden=%u ldupd=%u q=%u ydc=%d uvdc=%d uvac=%d seg=%u tile=%u/%u "
               "hp=%u interp=%u ctx=%u\n", (unsigned)H.LoopFilterLevel, (unsigned)H.LoopFilterSharpness,
               (unsigned)H.LoopDeltaEnabled, (unsigned)H.LoopDeltaUpdate, (unsigned)H.BaseQIndex,
               (int)H.YDcDeltaQ, (int)H.UvDcDeltaQ, (int)H.UvAcDeltaQ, (unsigned)H.Seg.Enabled,
               (unsigned)H.Log2TileCols, (unsigned)H.Log2TileRows, (unsigned)H.AllowHighPrecisionMv,
               (unsigned)H.InterpFilter, (unsigned)H.FrameContextIdx);
      fprintf (stderr, "DBG   bytes:");
      for (Z = 0u; (Z < 40u) && (Z < Seg->Frames[I].Bytes); Z++) {
        fprintf (stderr, " %02X", Seg->Frames[I].Data[Z]);
      }
      fprintf (stderr, "\n");
    }
    if (Rc != VPP9_OK) {
      snprintf (Out->Reason, sizeof (Out->Reason), "frame %u: uncompressed header failed at %s=%u",
                (unsigned)I, (H.ErrField != NULL) ? H.ErrField : "?", (unsigned)H.ErrValue);
      Out->Result = VcfClassifyVp9Parse ((int)Rc, H.ErrField);
      goto Done;
    }
    Rc = (uint32_t)Vpp9FrameBuild (&H, Seg->Frames[I].Bytes, &Vpp, &Dxva);
    if (getenv ("VCF_DEBUG2") != NULL) {
      Dxva.Pic.first_partition_size = (USHORT)atoi (getenv ("VCF_DEBUG2"));
    }
    if (Rc != VPP9_OK) {
      snprintf (Out->Reason, sizeof (Out->Reason), "frame %u: the DXVA structures could not be filled", (unsigned)I);
      Out->Result = VCF_ERROR;
      goto Done;
    }
    memset (StreamCpu, 0, (size_t)B.Layout.StreamSize);
    memcpy (StreamCpu, Seg->Frames[I].Data, Seg->Frames[I].Bytes);
    memset (&Bi, 0, sizeof (Bi));
    memset (&Bo, 0, sizeof (Bo));
    Bi.Pic            = &Dxva.Pic;
    Bi.Slices         = &Dxva.Slice;
    Bi.SliceCount     = 1u;
    Bi.StreamGpu      = (uint32_t)B.StreamGpu;
    Bi.StreamCpu      = StreamCpu;
    Bi.StreamCapacity = (uint32_t)B.Layout.StreamSize;
    Bi.Surfaces       = Surfaces;
    Bi.OutputStride   = B.Stride;
    Bi.OutputHeight   = B.HeightAligned;
    Bi.CtxGpu         = (uint32_t)B.CtxGpu;
    Bi.SegMapGpu      = (uint32_t)B.SegMapGpu;
    Bi.RcbGpu         = (uint32_t)B.RcbGpu;
    Bi.PerFrameGpu    = (uint32_t)B.PerFrameGpu;
    Bi.PerFrameCpu    = PerFrameCpu;
    Bi.ResvStart      = VP_DUMP_RESV_START;
    Bi.ResvSize       = VP_DUMP_RESV_SIZE;
    Bi.TimeoutThreshold = 0u;
    Rc = (uint32_t)vcodec_vp9_build (&Bi, &St, &Sp, &Bo, &Ve);
    if (Rc != VCODEC_VP9_OK) {
      snprintf (Out->Reason, sizeof (Out->Reason), "library refused %s=%u (%s)", (Ve.Field != NULL) ? Ve.Field : "?",
                (unsigned)Ve.Value, vcodec_vp9_reason_name (Ve.Code));
      Out->Result = VcfClassifyVp9Lib ((uint32_t)Ve.Code, 0u);
      goto Done;
    }
    if (Regs != 0) {
      VcfScanWriteTable (Seg->C.Name, I, &Sp);
      if (Mem != 0) {
        VcfScanMemVp9 (Seg->C.Name, I, &Sp, &B, PerFrameCpu);
      }
      Out->Written++;
    }
    Out->Decode++;
  }

Done:
  free (StreamCpu);
  free (PerFrameCpu);
  return Out->Result;
}

/* AV1：两次遍历，第一次取这一段的各项最大值，第二次逐帧调库的写表入口（与 -dump 的访问
   函数同一个）。show_existing_frame 不提交、不过库。每帧建表成功后与 -dump 一样推导跨帧状态、
   按"硬件没有更新 CDF"取回 CDF 副本并提交表面，下一帧的参考与 CDF 源才有效。Regs 与 Mem 是
   -scan 的写表开关；Name 是段名（写表行的第一项），表名与 -dump 相同。 */
typedef struct {
  const VPDA1_DUMP     *B;
  const char           *Name;
  VCODEC_AV1_SURFACE   *Surfaces;
  uint8_t              *StreamCpu;
  uint8_t              *DecCpu;
  uint8_t              *JobCpu;
  uint8_t             **CdfBase;
  uint8_t             **CdfCopy;
  uint32_t              Regs;
  uint32_t              Mem;
  uint32_t              Write;     /* 1 = 这一子段写表；位深变化时第二个子段起为 0 */
  uint32_t              Decode;
  uint32_t              Written;    /* -regs：已写表的帧数，收尾时交给 VcfScanAv1 的 Out */
  uint32_t              Output;
  uint32_t              Result;
  char                  Reason[512];
} VCF_AV1_RUN;

/* AV1 一帧的四张私有表：与 -dump 的同名分支相同（地址寄存器取值非 0 的那张才写）。CDF 表在
   每作业块的 CDF 输入区，其余三张在解码器级块；内容由库建表时写进调用方给的那两块内存。 */
static inline void
VcfScanMemAv1 (const VCF_AV1_RUN *Run, uint32_t Frame, const RKG_VID_SUB_PRIV *Sp)
{
  const VPDA1_DUMP *B = Run->B;
  uint32_t          Value;

  Value = VpMemRegValue (Sp, VDPU981_ADDR_CDF_IN_LO);
  if (Value != 0u) {
    VpMemTable (Run->Name, Frame, "cdf", VDPU981_ADDR_CDF_IN_LO, Value - B->JobGpu,
                Run->JobCpu + B->Layout.Job.CdfIn.Offset, VCODEC_AV1_CDF_TABLE_SIZE);
  }
  Value = VpMemRegValue (Sp, VDPU981_ADDR_GRAIN_LO);
  if (Value != 0u) {
    VpMemTable (Run->Name, Frame, "film-grain", VDPU981_ADDR_GRAIN_LO, Value - B->DecGpu,
                Run->DecCpu + B->Layout.Dec.FilmGrain.Offset, VCODEC_AV1_FG_DATA_SIZE);
  }
  Value = VpMemRegValue (Sp, VDPU981_ADDR_GLOBAL_MODEL_LO);
  if (Value != 0u) {
    VpMemTable (Run->Name, Frame, "global-model", VDPU981_ADDR_GLOBAL_MODEL_LO, Value - B->DecGpu,
                Run->DecCpu + B->Layout.Dec.GlobalModel.Offset, 7u * VCODEC_AV1_GM_ENTRY_SIZE);
  }
  Value = VpMemRegValue (Sp, VDPU981_ADDR_TILE_INFO_LO);
  if (Value != 0u) {
    VpMemTable (Run->Name, Frame, "tile-info", VDPU981_ADDR_TILE_INFO_LO, Value - B->DecGpu,
                Run->DecCpu + B->Layout.Dec.TileInfo.Offset, VCODEC_AV1_TILE_INFO_SIZE);
  }
}

/* AV1 的块图：与 -dump 的 Vpda1DumpSegment 相同（码流、解码器级块、每作业块与两种十块表面）。 */
static inline void
VcfScanMapAv1 (const char *Name, const VPDA1_DUMP *B)
{
  char     BlockName[32];
  uint32_t I;

  VpMemMap (Name, "stream", B->StreamGpu, B->Layout.StreamSize);
  VpMemMap (Name, "dec", B->DecGpu, B->Layout.Dec.Size);
  VpMemMap (Name, "job", B->JobGpu, B->Layout.Job.Size);
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    snprintf (BlockName, sizeof (BlockName), "ref[%u]", I);
    VpMemMap (Name, BlockName, B->LumaGpu[I], B->Layout.Ref.Size);
  }
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    snprintf (BlockName, sizeof (BlockName), "output[%u]", I);
    VpMemMap (Name, BlockName, B->OutputGpu[I], B->Layout.Pp.Size);
  }
}

static inline int
VcfAv1MaxVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VPDA1_MAX *M = (VPDA1_MAX *)Ctx;

  (void)Why;
  (void)Cap;
  if (Item->Dx.Submit != 0u) {
    if (Item->Dx.Pic.width > M->MaxWidth) {
      M->MaxWidth = Item->Dx.Pic.width;
    }
    if (Item->Dx.Pic.height > M->MaxHeight) {
      M->MaxHeight = Item->Dx.Pic.height;
    }
    if (Item->Dx.Pic.tiles.cols > M->MaxTileCols) {
      M->MaxTileCols = Item->Dx.Pic.tiles.cols;
    }
    if (Item->StreamBytes > M->MaxStream) {
      M->MaxStream = Item->StreamBytes;
    }
    M->BitDepth = Item->BitDepth;
    M->Frames++;
  }
  if (Item->Display != 0u) {
    M->Display++;
  }
  return 1;
}

/* 写表里某个字节偏移的取值；这一帧的写表里没有这一条时返回 -1（取值本身可以是 0，
   所以不能用 0 表示"没有"）。 */
static inline long
VcfAv1EntryValue (const RKG_VID_SUB_PRIV *Sp, uint32_t Reg)
{
  uint32_t I;

  for (I = 0u; I < (uint32_t)Sp->Count; I++) {
    if ((uint32_t)Sp->Entry[I].Reg == Reg) {
      return (long)(uint32_t)Sp->Entry[I].Value;
    }
  }
  return -1;
}

/* 一个取值或地址的显示形式：写表里没有这一条写 "-"，否则 0x 加八个十六进制位。 */
static inline void
VcfAv1FmtValue (char *Buf, size_t Cap, long Value)
{
  if (Value < 0) {
    snprintf (Buf, Cap, "-");
  } else {
    snprintf (Buf, Cap, "0x%08X", (unsigned)(uint32_t)Value);
  }
}

/* 帧间帧那两条线的逐帧读数：CDF 的来源（默认表还是 primary ref 那一帧的
   副本，副本是哪一个槽的哪一个纹理号）、两张 CDF 表与段图的地址、运动场（colmv）的写回
   地址与七个参考的读取地址、表面表里这七个参考自己的 mv 区地址（写表应当与它逐项相同）、
   三组投影的开关字与寄存器 9（三组参考类型、参考 4～6 的符号位、缩放分母），以及寄存器 4
   的低 4 位——本帧的参考帧数：帧内帧（不用参考）是 0，帧间帧是七个参考用到的不同帧缓冲数。
   例外是帧内块复制帧（intrabc）：库按 `vcodec_av1_refs.c` 的 `Intrabc` 分支写 1，所以帧内帧上
   读到 `refs=1` 不算异常；本单的两段码流没有这种帧。
   地址、槽号与开关都取自同一份写表与表面表，所以电脑上的转储、板上这一包的转储、MPP 的
   转储可以逐帧逐项对齐。帧内帧也照样打一行（七个参考写的是当前帧、投影全 0），它的
   `colmv-surface-read` 因此与写表不同、`refs=0`，两处一起看就知道这一帧没有用参考。 */
static inline void
VcfAv1BufferLine (const char *Name, uint32_t Index, const DXVA_PicParams_AV1 *Pic,
                  const RKG_VID_SUB_PRIV *Sp, const VCODEC_AV1_BUILD_OUT *Bo,
                  const VCODEC_AV1_SURFACE *Surfaces)
{
  char     CdfIn[16], CdfOut[16], SegMap[16], CurMv[16], Proj[16], Refs[16];
  char     Cur[20], Write[16 * VCODEC_AV1_REFS_PER_FRAME], Table[16 * VCODEC_AV1_REFS_PER_FRAME];
  char     Src[24];
  char     RefCnt[8];
  uint32_t Prf = (uint32_t)Pic->primary_ref_frame;
  uint32_t PrfSlot = VCODEC_AV1_NUM_REF_FRAMES;
  uint32_t Curr = (uint32_t)Pic->CurrPicTextureIndex;
  size_t   WPos = 0u;
  size_t   TPos = 0u;
  uint32_t I;

  if ((Prf < VCODEC_AV1_REFS_PER_FRAME) && ((uint32_t)Pic->frame_refs[Prf].Index < VCODEC_AV1_NUM_REF_FRAMES)) {
    PrfSlot = (uint32_t)Pic->frame_refs[Prf].Index;
  }
  if (Bo->DefaultCdf != 0u) {
    snprintf (Src, sizeof (Src), "default");
  } else {
    snprintf (Src, sizeof (Src), "tex=%u", (unsigned)Bo->PrimaryRefTexture);
  }
  VcfAv1FmtValue (CdfIn, sizeof (CdfIn), VcfAv1EntryValue (Sp, 0x2B4u));
  VcfAv1FmtValue (CdfOut, sizeof (CdfOut), VcfAv1EntryValue (Sp, 0x2ACu));
  VcfAv1FmtValue (SegMap, sizeof (SegMap), VcfAv1EntryValue (Sp, 0x144u));
  VcfAv1FmtValue (CurMv, sizeof (CurMv), VcfAv1EntryValue (Sp, 0x214u));
  VcfAv1FmtValue (Proj, sizeof (Proj), VcfAv1EntryValue (Sp, 0x02Cu));
  VcfAv1FmtValue (Refs, sizeof (Refs), VcfAv1EntryValue (Sp, 0x024u));
  VcfAv1FmtValue (Cur, sizeof (Cur), (Curr < VPDA1_SURFACE_POOL) ? (long)Surfaces[Curr].MvAddr : -1L);
  {
    long Count = VcfAv1EntryValue (Sp, 0x010u);   /* 寄存器 4 的 bit0～3：参考帧数 */

    if (Count < 0) {
      snprintf (RefCnt, sizeof (RefCnt), "-");
    } else {
      snprintf (RefCnt, sizeof (RefCnt), "%u", (unsigned)((uint32_t)Count & 0xFu));
    }
  }
  Write[0] = '\0';
  Table[0] = '\0';
  for (I = 0u; I < VCODEC_AV1_REFS_PER_FRAME; I++) {
    char     Fmt[16];
    uint32_t Slot = (uint32_t)Pic->frame_refs[I].Index;
    uint32_t Tex = (Slot < VCODEC_AV1_NUM_REF_FRAMES) ? (uint32_t)Pic->RefFrameMapTextureIndex[Slot]
                                                     : VPDA1_SURFACE_POOL;

    VcfAv1FmtValue (Fmt, sizeof (Fmt), VcfAv1EntryValue (Sp, 0x21Cu + I * 8u));
    WPos += (size_t)snprintf (Write + WPos, sizeof (Write) - WPos, "%sr%u:%s", (I == 0u) ? "" : " ", (unsigned)I, Fmt);
    VcfAv1FmtValue (Fmt, sizeof (Fmt), (Tex < VPDA1_SURFACE_POOL) ? (long)Surfaces[Tex].MvAddr : -1L);
    TPos += (size_t)snprintf (Table + TPos, sizeof (Table) - TPos, "%sr%u:%s", (I == 0u) ? "" : " ", (unsigned)I, Fmt);
  }
  printf ("DUMP %s frame %u: buffers: cdf-src=%s primary-ref=%u/%u refs=%s cdf-in=%s cdf-out=%s segmap=%s "
          "colmv-write=%s colmv-surface-write=%s colmv-read=[%s] colmv-surface-read=[%s] mvproj=%s reg9=%s\n",
          Name, (unsigned)Index, Src, (unsigned)Prf,
          (PrfSlot < VCODEC_AV1_NUM_REF_FRAMES) ? (unsigned)PrfSlot : 0xFFu, RefCnt, CdfIn, CdfOut, SegMap,
          CurMv, Cur, Write, Table, Proj, Refs);
}

static inline int
VcfAv1ScanVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VCF_AV1_RUN      *Run = (VCF_AV1_RUN *)Ctx;
  const VPDA1_DUMP *B = Run->B;
  VCODEC_AV1_BUILD_IN  Bi;
  VCODEC_AV1_BUILD_OUT Bo;
  VCODEC_AV1_ERROR     Be;
  VCODEC_AV1_FRAME     Frame;
  VCODEC_LAYOUT_ERROR  Le;
  RKG_VID_SUB_PRIV     Sp;
  DXVA_PicParams_AV1   Pic;
  const uint8_t       *SrcCdf;
  uint8_t             *CdfIn;
  uint8_t             *CdfOut;
  uint32_t             Curr;
  uint32_t             Ret;

  if (Item->Dx.Submit == 0u) {
    if (Run->Write != 0u) {
      printf ("DUMP %s frame %u: show_existing_frame; not submitted\n", Run->Name, (unsigned)Item->Index);
    }
    return 1;
  }
  memcpy (&Pic, &Item->Dx.Pic, sizeof (Pic));
  Curr = (uint32_t)Pic.CurrPicTextureIndex;
  if (Curr >= VPDA1_SURFACE_POOL) {
    snprintf (Run->Reason, sizeof (Run->Reason), "CurrPicTextureIndex %u is outside 0..%u", (unsigned)Curr,
              (unsigned)(VPDA1_SURFACE_POOL - 1u));
    Run->Result = VCF_ERROR;
    return 0;
  }
  if ((Item->StreamBytes == 0u) || ((uint64_t)Item->StreamBytes > B->Layout.StreamSize)) {
    snprintf (Run->Reason, sizeof (Run->Reason), "the frame has %u byte(s), the stream block holds %llu",
              (unsigned)Item->StreamBytes, (unsigned long long)B->Layout.StreamSize);
    Run->Result = VCF_ERROR;
    return 0;
  }
  CdfIn = (uint8_t *)(Run->JobCpu + B->Layout.Job.CdfIn.Offset);
  CdfOut = (uint8_t *)(Run->JobCpu + B->Layout.Job.CdfOut.Offset);
  memset (Run->StreamCpu, 0, (size_t)B->Layout.StreamSize);
  memcpy (Run->StreamCpu, Item->Stream, Item->StreamBytes);
  memset (Run->DecCpu, 0, (size_t)B->Layout.Dec.Size);
  memset (Run->JobCpu, 0, (size_t)B->Layout.Job.Size);
  /* CDF 源要在本帧提交表面之前取：当前纹理号可能正是 primary ref 用过的号。 */
  SrcCdf = Vpda1CdfSource (&Pic, Run->Surfaces);
  vcodec_av1_cdf_prepare (&Pic, SrcCdf, CdfIn);
  memset (&Bi, 0, sizeof (Bi));
  memset (&Bo, 0, sizeof (Bo));
  Bi.Pp                 = &Pic;
  Bi.Tiles              = Item->Dx.Tile;
  Bi.TileCount          = Item->Dx.TileCount;
  Bi.StreamGpu          = (uint32_t)B->StreamGpu;
  Bi.StreamCpu          = Run->StreamCpu;
  Bi.StreamLength       = Item->StreamBytes;
  Bi.StreamCapacity     = (uint32_t)B->Layout.StreamSize;
  Bi.Surfaces           = Run->Surfaces;
  Bi.OutputAddr         = B->OutputGpu[Curr];
  Bi.OutputStride       = B->Stride;
  Bi.OutputHeightAligned = B->HeightAligned;
  Bi.OutputFormat       = (B->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? VCODEC_AV1_PP_FORMAT_P010
                                                                  : VCODEC_AV1_PP_FORMAT_NV12;
  Bi.DecGpu             = B->DecGpu;
  Bi.DecCpu             = Run->DecCpu;
  Bi.CdfInGpu           = B->CdfInGpu;
  Bi.CdfOutGpu          = B->CdfOutGpu;
  Bi.Priv               = &Sp;
  Bi.ResvStart          = VP_DUMP_RESV_START;
  Bi.ResvSize           = VP_DUMP_RESV_SIZE;
  Bi.TimeoutThreshold   = 0u;
  Bi.DecoderLayout      = &B->Layout;
  Ret = vcodec_av1_build_ex (&Bi, &Bo, &Be);
  if (Ret != VCODEC_AV1_BUILD_OK) {
    snprintf (Run->Reason, sizeof (Run->Reason), "library refused %s=%u (%s)", (Be.Field != NULL) ? Be.Field : "?",
              (unsigned)Be.Value, vcodec_av1_build_reason_name (Ret));
    Run->Result = VcfClassifyAv1Lib (Ret, 0u);
    return 0;
  }
  /* 建表成功之后与 -dump 的 Vpda1DumpVisit 同一次序：推导本帧的跨帧状态，CDF 输出表按输入表
     原样填（电脑上不解码，相当于硬件没有更新 CDF，与对照台替身对 MPP 的做法相同），按 finish
     的规则取回本帧表面的 CDF 副本，再提交本帧表面。不做这几步时表面表一直无效，后续帧的七个
     参考都按不可用处理，CDF 也每帧取默认表。建表失败的帧在上面已返回，表面保持无效。 */
  memset (&Frame, 0, sizeof (Frame));
  memset (&Le, 0, sizeof (Le));
  Ret = vcodec_av1_state_derive (&Pic, Run->Surfaces, &Frame, &Le);
  if (Ret != VCODEC_AV1_STATE_OK) {
    snprintf (Run->Reason, sizeof (Run->Reason), "vcodec_av1_state_derive refused frame %u: %s=%u (%s, code %u)",
              (unsigned)Item->Index, (Le.Field != NULL) ? Le.Field : "?", (unsigned)Le.Value,
              vcodec_av1_state_reason_name (Ret), (unsigned)Ret);
    Run->Result = VCF_ERROR;
    return 0;
  }
  memcpy (CdfOut, CdfIn, VCODEC_AV1_CDF_TABLE_SIZE);
  vcodec_av1_cdf_finish (&Pic, SrcCdf, CdfOut, Run->Surfaces[Curr].Cdf);
  vcodec_av1_surface_commit (&Pic, Run->Surfaces, &Frame, Run->Surfaces[Curr].LumaAddr,
                             Run->Surfaces[Curr].ChromaAddr, Run->Surfaces[Curr].MvAddr,
                             Run->Surfaces[Curr].Cdf);
  Run->Decode++;
  if (Run->Write != 0u) {
    VcfScanWriteTable (Run->Name, Item->Index, &Sp);
    VcfAv1BufferLine (Run->Name, Item->Index, &Pic, &Sp, &Bo, Run->Surfaces);
    if (Run->Mem != 0u) {
      VcfScanMemAv1 (Run, Item->Index, &Sp);
    }
    Run->Written++;
  }
  (void)Why;
  (void)Cap;
  return 1;
}

/* AV1 的扫描：按子段各走一遍。每个子段先取这一段的各项最大值，再逐帧调库的写表入口（与
   -dump 的访问函数同一个）；位深在序列之间变化时子段的块图不同，从第二个子段起停写（比较器
   一段只收一份块图），扫描本身照旧走完。show_existing_frame 不提交、不过库。每帧建表成功后
   与 -dump 一样推导跨帧状态、按"硬件没有更新 CDF"取回 CDF 副本并提交表面，下一帧的参考与
   CDF 源才有效。 */
static inline uint32_t
VcfScanAv1 (VCF_AV1_SEG *Seg, VCF_SCAN_OUT *Out, uint32_t Flags)
{
  VPDA1_SEG      View;
  VPDA1_MAX      M;
  VPDA1_DUMP     B;
  VCF_AV1_RUN    Run;
  uint32_t       Sub;
  uint32_t       Base = 0u;    /* 前面子段已经提交的帧数，接在后面编解码序号 */
  uint32_t       Shown = 0u;   /* 前面子段已经输出的帧数，接在后面编显示序号 */
  char           Why[640];

  Out->Result  = VCF_PASS;
  Out->Decode  = 0u;
  Out->Output  = Seg->C.OutputCount;
  Out->Written = 0u;
  memset (&Run, 0, sizeof (Run));
  Run.Name   = Seg->C.Name;
  Run.Regs   = ((Flags & VCF_SCAN_REGS) != 0u) ? 1u : 0u;
  Run.Mem    = ((Flags & VCF_SCAN_MEM) != 0u) ? 1u : 0u;
  Run.Result = VCF_PASS;
  for (Sub = 0u; Sub < Seg->SubCount; Sub++) {
    uint32_t I;

    memset (&View, 0, sizeof (View));
    View.Name         = Seg->C.Name;
    View.BitDepth     = Seg->SubBitDepth[Sub];
    View.DisplayCount = Seg->SubDisplay[Sub];
    View.Units        = Seg->Units;
    View.UnitFirst    = Seg->SubStart[Sub];
    View.UnitCount    = Seg->SubStart[Sub + 1u] - Seg->SubStart[Sub];
    View.UnitKind     = Seg->UnitKind;
    View.IndexBase    = Base;
    View.DisplayBase  = Shown;
    memset (&M, 0, sizeof (M));
    if (Vpda1Walk (&View, VcfAv1MaxVisit, &M, Why, sizeof (Why)) == 0) {
      snprintf (Out->Reason, sizeof (Out->Reason), "%s", Why);
      Out->Result = VcfClassifyAv1Walk (Why);
      return Out->Result;
    }
    if ((M.Frames == 0u) || (M.MaxWidth == 0u) || (M.MaxHeight == 0u) || (M.MaxTileCols == 0u) ||
        (M.MaxStream == 0u)) {
      snprintf (Out->Reason, sizeof (Out->Reason),
                "%s%u submitted frame(s), %ux%u, %u tile column(s)",
                (Seg->SubCount > 1u) ? "the sub-segment has " : "the segment has ",
                (unsigned)M.Frames, (unsigned)M.MaxWidth, (unsigned)M.MaxHeight,
                (unsigned)M.MaxTileCols);
      Out->Result = VCF_ERROR;
      return Out->Result;
    }
    memset (&B, 0, sizeof (B));
    if (Vpda1DumpBlocks (&View, &M, &B, Why, sizeof (Why)) == 0) {
      /* 只有一个子段时原因与加时间单元表之前逐字相同：-scan 的 CONF-SCAN 不变。 */
      if (Seg->SubCount > 1u) {
        snprintf (Out->Reason, sizeof (Out->Reason), "sub-segment %u: %s", (unsigned)Sub, Why);
      } else {
        snprintf (Out->Reason, sizeof (Out->Reason), "%s", Why);
      }
      Out->Result = VcfClassifyAv1Lib (VCF_AV1_LIB_LAYOUT, 0u);
      return Out->Result;
    }
    Run.Write = Run.Regs;
    if (Sub > 0u) {
      Run.Write = 0u;
      if (Run.Regs != 0u) {
        char Text[128];

        snprintf (Text, sizeof (Text), "sub-segment %u starts (the block map changes)", (unsigned)Sub);
        VcfScanStop (Out, Text);
      }
    }
    if ((Run.Mem != 0u) && (Sub == 0u)) {
      VcfScanMapAv1 (Seg->C.Name, &B);
    }
    Run.B         = &B;
    Run.StreamCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.StreamSize);
    Run.DecCpu    = (uint8_t *)calloc (1u, (size_t)B.Layout.Dec.Size);
    Run.JobCpu    = (uint8_t *)calloc (1u, (size_t)B.Layout.Job.Size);
    /* 表面表按库的 128 个纹理号分配（与 -dump 相同）：库按纹理号查表，只核对它小于 128。 */
    Run.Surfaces = (VCODEC_AV1_SURFACE *)calloc (VCODEC_AV1_SURFACE_COUNT, sizeof (Run.Surfaces[0]));
    Run.CdfBase  = (uint8_t **)calloc (VPDA1_SURFACE_POOL, sizeof (Run.CdfBase[0]));
    Run.CdfCopy  = (uint8_t **)calloc (VPDA1_SURFACE_POOL, sizeof (Run.CdfCopy[0]));
    if ((Run.StreamCpu == NULL) || (Run.DecCpu == NULL) || (Run.JobCpu == NULL) ||
        (Run.Surfaces == NULL) || (Run.CdfBase == NULL) || (Run.CdfCopy == NULL)) {
      snprintf (Out->Reason, sizeof (Out->Reason),
                "calloc failed for the stream, decoder, job or surface tables");
      Out->Result = VCF_ERROR;
      goto Done;
    }
    for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
      Run.CdfBase[I] = (uint8_t *)malloc ((size_t)VCODEC_AV1_CDF_COPY_SIZE + 63u);
      if (Run.CdfBase[I] == NULL) {
        snprintf (Out->Reason, sizeof (Out->Reason), "malloc(%u) failed for CDF copy %u",
                  (unsigned)VCODEC_AV1_CDF_COPY_SIZE, (unsigned)I);
        Out->Result = VCF_ERROR;
        goto Done;
      }
      Run.CdfCopy[I] = (uint8_t *)(((uintptr_t)Run.CdfBase[I] + 63u) & ~(uintptr_t)63u);
      memset (Run.CdfCopy[I], 0, VCODEC_AV1_CDF_COPY_SIZE);
      Run.Surfaces[I].LumaAddr   = B.LumaGpu[I];
      Run.Surfaces[I].ChromaAddr = B.ChromaGpu[I];
      Run.Surfaces[I].MvAddr     = B.MvGpu[I];
      Run.Surfaces[I].Cdf        = Run.CdfCopy[I];
      Run.Surfaces[I].Valid      = 0u;
    }
    if (Vpda1Walk (&View, VcfAv1ScanVisit, &Run, Why, sizeof (Why)) == 0) {
      snprintf (Out->Reason, sizeof (Out->Reason), "%s", Why);
      Out->Result = VcfClassifyAv1Walk (Why);
      goto Done;
    }
    if (Run.Result != VCF_PASS) {
      snprintf (Out->Reason, sizeof (Out->Reason), "%s", Run.Reason);
      Out->Result = Run.Result;
      goto Done;
    }
    Base  += Seg->SubFrames[Sub];
    Shown += Seg->SubDisplay[Sub];
    /* 本子段的缓冲走完就还：下一个子段按它自己的位深与尺寸重新分配。 */
    for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
      free (Run.CdfBase[I]);
    }
    free (Run.CdfBase);
    free (Run.CdfCopy);
    free (Run.Surfaces);
    free (Run.StreamCpu);
    free (Run.DecCpu);
    free (Run.JobCpu);
    Run.CdfBase   = NULL;
    Run.CdfCopy   = NULL;
    Run.Surfaces  = NULL;
    Run.StreamCpu = NULL;
    Run.DecCpu    = NULL;
    Run.JobCpu    = NULL;
  }
  Out->Decode  = Run.Decode;
  Out->Written = Run.Written;
  return Out->Result;

Done:
  Out->Written = Run.Written;
  Out->Decode  = Run.Decode;
  if (Run.CdfBase != NULL) {
    for (Sub = 0u; Sub < VPDA1_SURFACE_POOL; Sub++) {
      free (Run.CdfBase[Sub]);
    }
  }
  free (Run.CdfBase);
  free (Run.CdfCopy);
  free (Run.Surfaces);
  free (Run.StreamCpu);
  free (Run.DecCpu);
  free (Run.JobCpu);
  return Out->Result;
}


/* ---- -scan：旧格式逐幅图像过库 --------------------------------------------------------------------------------- */

/* 假地址：码流 0x20000000、辅助块（量化表在偏移 0）0x20100000、原生缓冲从 0x20200000 起每块 4 MiB，
   MPEG-4 另有直接模式运动矢量缓冲 0x21200000。与 -dump 的 MPEG 部分同一组取值，两种入口因此给库同一份
   输入（比对两者的写表才有意义）。 */
#define VCF_SCAN_MPEG_STREAM    0x20000000u
#define VCF_SCAN_MPEG_AUX       0x20100000u
#define VCF_SCAN_MPEG_NATIVE    0x20200000u
#define VCF_SCAN_MPEG_NATIVE_SZ 0x00400000u
#define VCF_SCAN_MPEG_DIRECTMV  0x21200000u

/*
 * MPEG-1/2 的一段：逐幅图像按同一套输入过 vcodec_mpeg2_build（与 -dump、直接提交同一入口），第一个被拒的
 * 图像决定结论。库的原因码 SIZE（宽或帧高在 48～1920 × 48～1088 之外）与 CHROMA（色度格式不是 4:2:0）
 * 记 unsupported；其余（片位置、表面号、写表核对）记 fail，扫描里按 error 写出。跳过的 B 帧（不封闭 GOP
 * 开头没有前向参考）不起作业，与参照解码器跳过它相同。
 *
 * Decode 是过库且被库接受的图像数，Output 是建段时算好的输出帧数。子段之间重新初始化走读与量化的跨帧
 * 状态（每个子段另分配缓冲，与解码一侧相同）。-regs 对旧格式不输出写表（命令行就拒绝）。
 */
static inline uint32_t
VcfScanMpeg2 (VCF_MPEG_SEG *Seg, VCF_SCAN_OUT *Out)
{
  static VLM2_PIC         Pic;
  static RKG_VID_SUB_PRIV Sp;
  VCODEC_VDPU121_SURFACE  Surf[VCODEC_VDPU121_MAX_SURFACES];
  VCODEC_MPEG2_STATE      St;
  uint8_t                 Qt[VCODEC_MPEG2_QTABLE_SIZE];
  uint32_t                Sub;
  uint32_t                I;

  memset (Surf, 0, sizeof (Surf));
  for (I = 0u; (I < VLM_SURFACES) && (I < VCODEC_VDPU121_MAX_SURFACES); I++) {
    Surf[I].Luma = VCF_SCAN_MPEG_NATIVE + I * VCF_SCAN_MPEG_NATIVE_SZ;
  }
  Out->Output = Seg->M2.Frames;
  Out->Result = VCF_PASS;
  for (Sub = 0u; Sub < Seg->M2.SubSegments; Sub++) {
    const VCL_M2_SUB *S = &Seg->M2.Sub[Sub];
    VLM2_WALK         W;
    char              Why[400];
    uint32_t          Seen = 0u;
    int               Rc;

    Vlm2WalkInit (&W, Seg->M2.Es + S->Start, (uint32_t)(Seg->M2.EsBytes - S->Start));
    vcodec_mpeg2_state_init (&St);
    Why[0] = '\0';
    while (Seen < S->Pictures) {
      VCODEC_MPEG2_BUILD_IN In;
      VCODEC_MPEG2_ERROR    Err;

      Rc = Vlm2Next (&W, &Pic, Why, sizeof (Why));
      if (Rc != 1) {
        Out->Result = VCF_ERROR;
        snprintf (Out->Reason, sizeof (Out->Reason), "picture %u: %s", (unsigned)Seen,
                  (Rc == 0) ? "the walk stopped before the picture table did" : Why);
        return Out->Result;
      }
      Seen++;
      if (Pic.Skip != 0u) {
        continue;
      }
      memset (&In, 0, sizeof (In));
      In.Pp = &Pic.Pp;
      In.Qm = &Pic.Qm;
      In.Slices = Pic.Slices;
      In.SliceCount = Pic.SliceCount;
      In.Mode = (Pic.Mpeg1 != 0u) ? VCODEC_MPEG2_MODE_MPEG1 : VCODEC_MPEG2_MODE_MPEG2;
      In.StreamGpu = VCF_SCAN_MPEG_STREAM;
      In.StreamLength = Pic.StreamBytes;
      In.Surfaces = Surf;
      In.QtableGpu = VCF_SCAN_MPEG_AUX;
      In.QtableCpu = Qt;
      if (vcodec_mpeg2_build (&In, &St, &Sp, &Err) != VCODEC_MPEG2_OK) {
        Out->Result = ((Err.Code == VCODEC_MPEG2_REJ_SIZE) || (Err.Code == VCODEC_MPEG2_REJ_CHROMA))
                      ? VCF_UNSUPPORTED : VCF_FAIL;
        snprintf (Out->Reason, sizeof (Out->Reason), "picture %u: vcodec_mpeg2_build refused %s = %u (%s)",
                  (unsigned)(Pic.Index), (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value,
                  vcodec_mpeg2_reason_name (Err.Code));
        return Out->Result;
      }
      Out->Decode++;
    }
  }
  return Out->Result;
}

/*
 * MPEG-4 Part 2 的一段：逐个 VOP 按同一套输入过 vcodec_mpeg4_build（与 -dump、直接提交同一入口），第一个
 * 被拒的 VOP 决定结论。库的原因码 SIZE（宽或高越出 48～1920 × 48～1088）、TOOL（sprite、数据分割、RVLC、
 * 降分辨率）与 VOP_TYPE（S-VOP）记 unsupported，其余（片位置、量化矩阵、B-VOP 的三个比值、表面号、写表
 * 核对）记 fail，扫描里按 error 写出。
 *
 * Decode 是过库且被库接受的 VOP 数，Output 是建段时算好的输出帧数。vop_coded 为 0 的 VOP 与没有两张参考
 * 的 B-VOP 不起作业（与解码一侧相同），不计数。子段之间重新初始化走读与表面表的 VopType。-regs 对旧格式
 * 不输出写表（命令行就拒绝），Flags 因此不读。
 */
static inline uint32_t
VcfScanMpeg4 (VCF_MPEG_SEG *Seg, VCF_SCAN_OUT *Out)
{
  static RKG_VID_SUB_PRIV Sp;
  VCODEC_VDPU121_SURFACE  Surf[VCODEC_VDPU121_MAX_SURFACES];
  uint8_t                 Qt[VCODEC_MPEG4_QTABLE_SIZE];
  uint32_t                Sub;
  uint32_t                I;

  memset (Surf, 0, sizeof (Surf));
  for (I = 0u; (I < VLM_SURFACES) && (I < VCODEC_VDPU121_MAX_SURFACES); I++) {
    Surf[I].Luma = VCF_SCAN_MPEG_NATIVE + I * VCF_SCAN_MPEG_NATIVE_SZ;
  }
  Out->Output = Seg->M4.Frames;
  Out->Result = VCF_PASS;
  for (Sub = 0u; Sub < Seg->M4.SubSegments; Sub++) {
    const VCL_M4_SUB *S = &Seg->M4.Sub[Sub];
    VLM4_WALK         W;
    VLM4_VOP          V;
    char              Why[400];
    uint32_t          Seen = 0u;
    int               Rc;

    Vlm4WalkInit (&W, Seg->M4.Es + S->Start, (uint32_t)(Seg->M4.EsBytes - S->Start));
    for (I = 0u; I < VCODEC_VDPU121_MAX_SURFACES; I++) {
      Surf[I].VopType = 0u;
    }
    Why[0] = '\0';
    while (Seen < S->Vops) {
      VCODEC_MPEG4_BUILD_IN  In;
      VCODEC_MPEG4_BUILD_OUT Bo;
      VCODEC_MPEG4_ERROR     Err;

      Rc = Vlm4Next (&W, &V, Why, sizeof (Why));
      if (Rc != 1) {
        Out->Result = VCF_ERROR;
        snprintf (Out->Reason, sizeof (Out->Reason), "VOP %u: %s", (unsigned)Seen,
                  (Rc == 0) ? "the walk stopped before the VOP table did" : Why);
        return Out->Result;
      }
      Seen++;
      if ((V.Coded == 0u) || (V.Skip != 0u)) {
        continue;
      }
      memset (&In, 0, sizeof (In));
      In.Pp = &V.Pp;
      In.Qm = (V.HaveQm != 0u) ? &V.Qm : NULL;
      In.Slices = &V.Slice;
      In.SliceCount = 1u;
      In.StreamGpu = VCF_SCAN_MPEG_STREAM;
      In.StreamLength = V.VopBytes;
      In.Surfaces = Surf;
      In.QtableGpu = VCF_SCAN_MPEG_AUX;
      In.QtableCpu = Qt;
      In.DirectMvGpu = VCF_SCAN_MPEG_DIRECTMV;
      if (vcodec_mpeg4_build (&In, &Sp, &Bo, &Err) != VCODEC_MPEG4_OK) {
        Out->Result = ((Err.Code == VCODEC_MPEG4_REJ_SIZE) || (Err.Code == VCODEC_MPEG4_REJ_TOOL) ||
                       (Err.Code == VCODEC_MPEG4_REJ_VOP_TYPE))
                      ? VCF_UNSUPPORTED : VCF_FAIL;
        snprintf (Out->Reason, sizeof (Out->Reason), "VOP %u: vcodec_mpeg4_build refused %s = %u (%s)",
                  (unsigned)V.Index, (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value,
                  vcodec_mpeg4_reason_name (Err.Code));
        return Out->Result;
      }
      Surf[V.Surface].VopType = Bo.VopType;   /* 提交成功之后记到当前表面号，下一帧的寄存器 136 读它 */
      Out->Decode++;
    }
  }
  return Out->Result;
}

/* 旧格式一段的扫描入口：按建段时定下的格式号分派（MPEG-4 用 VOP 表，MPEG-1/2 用图像表）。 */
static inline uint32_t
VcfScanMpeg (VCF_MPEG_SEG *Seg, VCF_SCAN_OUT *Out, uint32_t Flags)
{
  (void)Flags;
  if (Seg->C.Codec == VCF_CODEC_MPEG4) {
    return VcfScanMpeg4 (Seg, Out);
  }
  return VcfScanMpeg2 (Seg, Out);
}

/* ---- -scan：VP8 逐帧过库 --------------------------------------------------------------------------------------- */

/* 假地址：与 -dump 的 VP8 部分同一组取值（码流 0x20000000、概率表 0x20100000、分段图 0x20200000、原生缓冲
   从 0x21000000 起每块 4 MiB），两种入口因此给库同一份输入。 */
#define VCF_SCAN_VP8_STREAM  0x20000000u
#define VCF_SCAN_VP8_AUX     0x20100000u
#define VCF_SCAN_VP8_SEGMAP  0x20200000u
#define VCF_SCAN_VP8_SURF    0x21000000u
#define VCF_SCAN_VP8_SURF_SZ 0x00400000u

/*
 * VP8 的一段：每个子段先按子段的显示尺寸取原生布局（尺寸越界在布局一层就拒），再逐帧按同一套输入过
 * vcodec_vp8_build（与 -dump、直接提交同一入口），第一个被拒的帧决定结论。库的原因码 SIZE 记 unsupported，
 * 其余（帧标记、分区、表面号、写表核对）记 fail，扫描里按 error 写出。show_frame 为 0 的帧同样过库、不
 * 另计：Decode 是过库且被库接受的帧数，Output 是建段时算好的显示帧数。
 *
 * 子段的原生缓冲表按 DXVA 表面号给假地址：四个表面号各一块，地址按 4 MiB 递进。-regs 对 VP8 不输出写表
 * （命令行就拒绝），Flags 因此不读。
 */
static inline uint32_t
VcfScanVp8 (VCF_VP8_SEG *Seg, VCF_SCAN_OUT *Out)
{
  static RKG_VID_SUB_PRIV Sp;
  VCODEC_VDPU121_SURFACE  Surf[VCODEC_VDPU121_MAX_SURFACES];
  VCODEC_VDPU121_LAYOUT   L;
  VP8H_STATE              S;
  uint8_t                 Prob[VCODEC_VP8_PROBS_SIZE];
  uint8_t                *Segmap = NULL;
  uint32_t                Sub;
  uint32_t                I;
  uint32_t                Code;

  memset (Surf, 0, sizeof (Surf));
  for (I = 0u; (I < VP8H_SURFACES) && (I < VCODEC_VDPU121_MAX_SURFACES); I++) {
    Surf[I].Luma = VCF_SCAN_VP8_SURF + I * VCF_SCAN_VP8_SURF_SZ;
  }
  memset (Prob, 0, sizeof (Prob));
  Out->Output = Seg->V8.Output;
  Out->Result = VCF_PASS;
  Vp8hStateInit (&S);
  for (Sub = 0u; Sub < Seg->V8.SubSegments; Sub++) {
    const VP8H_FILE_SUB *S8 = &Seg->V8.Sub[Sub];

    Code = vcodec_vdpu121_layout (S8->Width, S8->Height, &L);
    if (Code != VCODEC_VDPU121_OK) {
      snprintf (Out->Reason, sizeof (Out->Reason), "sub-segment %u: vcodec_vdpu121_layout refused %ux%u (%s)",
                (unsigned)Sub, (unsigned)S8->Width, (unsigned)S8->Height, vcodec_vdpu121_reason_name (Code));
      Out->Result = VCF_UNSUPPORTED;
      return Out->Result;
    }
    Segmap = (uint8_t *)calloc (1u, (size_t)L.SegmapSize);
    if (Segmap == NULL) {
      snprintf (Out->Reason, sizeof (Out->Reason), "calloc failed for the %u-byte segment map of sub-segment %u",
                (unsigned)L.SegmapSize, (unsigned)Sub);
      Out->Result = VCF_ERROR;
      return Out->Result;
    }
    for (I = S8->First; I < S8->First + S8->Frames; I++) {
      const VP8H_FILE_FRAME *F = &Seg->V8.Frame[I];
      const uint8_t         *Frame = Seg->V8.Ivf + F->Offset;
      VP8H_FRAME             Fr;
      VCODEC_VP8_BUILD_IN    In;
      VCODEC_VP8_BUILD_OUT   Bo;
      VCODEC_VP8_ERROR       Err;
      char                   Why[400];

      Why[0] = '\0';
      if (Vp8hParse (&S, Frame, F->Bytes, I, &Fr, Why, sizeof (Why)) == 0) {
        snprintf (Out->Reason, sizeof (Out->Reason), "frame %u: %s", (unsigned)I, Why);
        Out->Result = VCF_ERROR;
        free (Segmap);
        return Out->Result;
      }
      memset (&In, 0, sizeof (In));
      In.Pp           = &Fr.Pic;
      In.Slice        = &Fr.Slice;
      In.StreamGpu    = VCF_SCAN_VP8_STREAM;
      In.StreamCpu    = Frame;
      In.StreamLength = F->Bytes;
      In.Surfaces     = Surf;
      In.ProbGpu      = VCF_SCAN_VP8_AUX;
      In.ProbCpu      = Prob;
      In.SegmapGpu    = VCF_SCAN_VP8_SEGMAP;
      In.SegmapCpu    = Segmap;
      In.SegmapSize   = L.SegmapSize;
      memset (&Bo, 0, sizeof (Bo));
      memset (&Err, 0, sizeof (Err));
      memset (&Sp, 0, sizeof (Sp));
      if (vcodec_vp8_build (&In, &Sp, &Bo, &Err) != VCODEC_VP8_OK) {
        snprintf (Out->Reason, sizeof (Out->Reason), "frame %u: vcodec_vp8_build refused %s = %u (%s)",
                  (unsigned)I, (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value,
                  vcodec_vp8_reason_name (Err.Code));
        Out->Result = (Err.Code == VCODEC_VP8_REJ_SIZE) ? VCF_UNSUPPORTED : VCF_FAIL;
        free (Segmap);
        return Out->Result;
      }
      Out->Decode++;
      Vp8hFinish (&S, &Fr);   /* 三个参考与概率按本帧推进，下一帧的索引才与解码一侧相同 */
    }
    free (Segmap);
    Segmap = NULL;
  }
  return Out->Result;
}

/* ---- -scan：JPEG 过库 ----------------------------------------------------------------------------------------- */

/*
 * JPEG 的一段：一份文件一段一帧。先用 VpjParse 走一遍（与解码一侧同一个入口，走到 SOS），再按 -dump
 * 的假地址调一次 vcodec_jpeg_build，看库接受与否。库拒绝时按原因码分类：分量数、位深、尺寸、采样、
 * 扫描数与 SOF 属于能力之外（建段已按同一组条件拒过，走到这里是帧头概览与库的看法不一致）；其余
 * （SOS 的参数、量化表、霍夫曼表、码流尾、写表核对）记 fail，扫描里按 error 写出。
 * -regs 对 JPEG 不输出写表（命令行就拒绝），Flags 因此不读。
 */
static inline uint32_t
VcfScanJpeg (VCF_JPEG_SEG *Seg, VCF_SCAN_OUT *Out)
{
  VCODEC_JPEG_BUILD_OUT Bo;
  VCODEC_JPEG_ERROR     Err;
  RKG_VID_SUB_PRIV      Sp;
  uint8_t               Table[VCODEC_JPEG_TABLE_SIZE];
  VPJ_PARSE             P;
  char                  Why[400];
  uint32_t              Code;

  Out->Output = Seg->C.OutputCount;
  Out->Result = VCF_PASS;
  memset (Table, 0, sizeof (Table));
  Why[0] = '\0';
  if (VpjParse (Seg->C.Data, (uint32_t)Seg->C.Bytes, &P, Why, sizeof (Why)) == 0) {
    snprintf (Out->Reason, sizeof (Out->Reason), "frame 0: %s", Why);
    Out->Result = VCF_ERROR;
    return Out->Result;
  }
  Code = VpjBuildFake (&P, Seg->C.Data, (uint32_t)Seg->C.Bytes, &Sp, &Bo, &Err, Table);
  if (Code != VCODEC_JPEG_OK) {
    VpjLibWhy (&Err, Out->Reason, sizeof (Out->Reason));
    switch (Code) {
    case VCODEC_JPEG_REJ_COMPONENTS:
    case VCODEC_JPEG_REJ_BIT_DEPTH:
    case VCODEC_JPEG_REJ_SIZE:
    case VCODEC_JPEG_REJ_SAMPLING:
    case VCODEC_JPEG_REJ_MULTI_SCAN:
    case VCODEC_JPEG_REJ_SOF:
      Out->Result = VCF_UNSUPPORTED;
      break;
    default:
      Out->Result = VCF_FAIL;
      break;
    }
    return Out->Result;
  }
  Out->Decode = 1u;
  return Out->Result;
}

/* 逐帧过库的入口。段已经建好；返回结论并填 Out（Out 的 Output 与 Reason 也由这里写）。
   Flags 是 -scan 的写表开关（VCF_SCAN_REGS、VCF_SCAN_MEM）。 */
static inline uint32_t
VcfScanSeg (VCF_SEG *Seg, VCF_SCAN_OUT *Out, uint32_t Flags)
{
  memset (Out, 0, sizeof (*Out));
  switch (Seg->Codec) {
  case VCF_CODEC_H264:
    return VcfScanH264 (&Seg->H264, Out, Flags);
  case VCF_CODEC_HEVC:
    return VcfScanHevc (&Seg->Hevc, Out, Flags);
  case VCF_CODEC_VP9:
    return VcfScanVp9 (&Seg->Vp9, Out, Flags);
  case VCF_CODEC_AV1:
    return VcfScanAv1 (&Seg->Av1, Out, Flags);
  case VCF_CODEC_MPEG1:
  case VCF_CODEC_MPEG2:
  case VCF_CODEC_MPEG4:
    return VcfScanMpeg (&Seg->Mpeg, Out, Flags);
  case VCF_CODEC_VP8:
    return VcfScanVp8 (&Seg->Vp8, Out);
  case VCF_CODEC_JPEG:
    return VcfScanJpeg (&Seg->Jpeg, Out);
  default:
    snprintf (Out->Reason, sizeof (Out->Reason), "unknown codec %u", (unsigned)Seg->Codec);
    Out->Result = VCF_ERROR;
    return Out->Result;
  }
}

/* -scan 的一段：建段、逐帧过库、写一行 CONF-SCAN，返回结论。段名在建段之前先从文件名取，
   建段失败时这一行也有段名。Flags 带 VCF_SCAN_REGS 时在 CONF-SCAN 之前写 DUMPSTOP：扫描
   在第一个子段没有走完（结论不是 ok，或子段多于一个）时才有这一行。 */
static inline uint32_t
VcfScanOne (uint32_t Codec, const char *Path, uint32_t Obu, uint32_t Flags)
{
  VCF_SEG       Seg;
  VCF_SCAN_OUT  Out;
  VCF_SCAN_LINE Line;
  char          Name[128];
  char          Why[640];
  uint32_t      Rc;

  Why[0] = '\0';
  VdcSegmentName (Path, Name, sizeof (Name));
  memset (&Seg, 0, sizeof (Seg));
  memset (&Out, 0, sizeof (Out));
  Rc = VcfBuild (Codec, Path, Obu, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    Out.Result     = Rc;
    Out.Decode     = 0u;
    Out.Output     = 0u;
    snprintf (Out.Reason, sizeof (Out.Reason), "%s", Why);
  } else {
    (void)VcfScanSeg (&Seg, &Out, Flags);
  }
  if (((Flags & VCF_SCAN_REGS) != 0u) && (Out.Result != VCF_PASS)) {
    /* 结论不是 ok 时扫描停在 Out.Written 处：每一张过库的帧都写过表，所以已写表的帧数就是
       停下之前接受的帧数。子段换块图已经记过停写点时不再改写（两处停在同一帧数上）。 */
    char Text[640];

    snprintf (Text, sizeof (Text), "%s %s", VcfScanResultName (Out.Result),
              (Out.Reason[0] != '\0') ? Out.Reason : "-");
    VcfScanStop (&Out, Text);
  }
  {
    const VCF_COMMON *C = VcfSegCommon (&Seg);

    memset (&Line, 0, sizeof (Line));
    Line.Name     = Name;
    /* 建段成功时用段自己的格式号：旧格式的两个语法由码流定，与命令行开关无关。建段在填格式号
       之前就失败时（段结构清空、Codec 为 0）用命令行给的格式号，这一行才写得出 codec 的名字。 */
    Line.Codec    = ((C != NULL) && (C->Codec != 0u)) ? C->Codec : Codec;
    Line.Result   = Out.Result;
    Line.Segments = (C != NULL) ? C->SubSegments : 0u;
    Line.Decode   = Out.Decode;
    Line.Output   = Out.Output;
    Line.Reason   = (Out.Reason[0] != '\0') ? Out.Reason : NULL;
    if (C != NULL) {
      Line.Width    = C->Width;
      Line.Height   = C->Height;
      Line.BitDepth = C->BitDepth;
    }
    if (Out.HaveStop != 0u) {
      printf ("DUMPSTOP %s at %u: %s\n", Name, (unsigned)Out.StopAt, Out.StopWhy);
    }
    VcfWriteScanLine (&Line);
  }
  VcfSegFree (&Seg);
  return Out.Result;
}

#endif /* VDECPROBE_CONFSCAN_H */
