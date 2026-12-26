/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_dump.h：-dump 的固定假地址写表（块表、私有表取址与写表文件）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe.c 原样搬出。只由 vdecprobe.c 在真实码流的计划之后原位包含；须在 vdecprobe_vp9dec.h
 * 之前（它用 VpAlignUp），vdecprobe_conffile.h 的 -scan 也用这里的 VpDumpBlocks。
 */

#ifndef VDECPROBE_DUMP_H
#define VDECPROBE_DUMP_H

/* ---- -dump：固定假地址、不碰 GPU ------------------------------------------------------------------------------- */

typedef struct {
  uint64_t          StreamGpu;
  uint64_t          PrivGpu;
  uint64_t          RcbGpu;
  uint32_t          LumaGpu[VPD_MAX_SURFACES];
  uint32_t          ColmvGpu[VPD_MAX_SURFACES];
  uint32_t          Stride;
  uint32_t          SurfaceCount;
  VCODEC_LAYOUT     Layout;
} VP_DUMP_BLOCK;

static uint64_t
VpAlignUp (uint64_t Value, uint64_t Align)
{
  return (Value + Align - 1u) / Align * Align;
}

/* 按库的布局给这一段分配假地址。码流、私有表、行缓冲各一块，每个表面一块（亮度与 colmv 在同一块里，
   colmv 在亮度数据之后按 128 字节对齐）。地址从 0x20000000 起，每块之间按 4 KiB 对齐。 */
static int
VpDumpBlocks (VP_PLAN *Plan, VP_DUMP_BLOCK *B, const char **Why)
{
  VCODEC_LAYOUT_ERROR Le;
  uint64_t            Cursor = VP_DUMP_BASE;
  uint64_t            ColmvOff;
  uint64_t            ByteWidth;
  uint32_t            I;

  memset(B, 0, sizeof(*B));
  /* 表面的一行字节数按位深算：8 位是编码宽，10 位按 RK 紧凑 10 位（4 个样本占 5 字节），再按
     64 对齐。与 -h264 -file 建缓冲（VpdDecInit）同一算式；库按同一口径核 OutputStride。 */
  ByteWidth = (Plan->Sps.BitDepthLumaMinus8 == 2u) ? (((uint64_t)Plan->Width * 10u + 7u) / 8u)
                                                   : (uint64_t)Plan->Width;
  B->Stride = (uint32_t)(((ByteWidth + 63u) / 64u) * 64u);
  if (vcodec_layout(Plan->Width, Plan->Height, B->Stride,
                    (Plan->Sps.FrameMbsOnlyFlag != 0u) ? 1u : 0u,
                    Plan->MaxStreamBytes, &B->Layout, &Le) != VCODEC_LAYOUT_OK) {
    VpWhy("the library refused the buffer layout: %s = %u (%s)", (Le.Field != NULL) ? Le.Field : "?",
          Le.Value, vcodec_layout_reason_name(Le.Code));
    *Why = g_why;
    return 0;
  }
  B->SurfaceCount = Plan->SurfaceCount;
  if ((B->SurfaceCount == 0u) || (B->SurfaceCount > VPD_MAX_SURFACES)) {
    VpWhy("the stream needs %u surfaces, the probe holds at most %u", B->SurfaceCount, VPD_MAX_SURFACES);
    *Why = g_why;
    return 0;
  }
  B->StreamGpu = Cursor;
  Cursor += VpAlignUp(B->Layout.StreamSize, VPD_PAGE_BYTES);
  B->PrivGpu = Cursor;
  Cursor += VpAlignUp(B->Layout.Priv.Size, VPD_PAGE_BYTES);
  B->RcbGpu = Cursor;
  Cursor += VpAlignUp(B->Layout.RcbSize, VPD_PAGE_BYTES);
  ColmvOff = VpAlignUp(B->Layout.Surface.Size, VPD_SURFACE_ALIGN);
  for (I = 0u; I < B->SurfaceCount; I++) {
    B->LumaGpu[I] = (uint32_t)Cursor;
    B->ColmvGpu[I] = (uint32_t)(Cursor + ColmvOff);
    Cursor += VpAlignUp(ColmvOff + B->Layout.ColmvSize, VPD_PAGE_BYTES);
  }
  if (Cursor >= VPD_TOP_ADDRESS) {
    *Why = "the fake addresses run past 0xFFE00000";
    return 0;
  }
  return 1;
}

/* 三张私有表的地址寄存器（写表里的字节偏移）：H.264 与 HEVC 共用同一组。 */
#define VP_MEM_REG_SPSPPS  0x284u   /* reg161：SPS/PPS 格 */
#define VP_MEM_REG_RPS     0x28Cu   /* reg163：初始参考表 */
#define VP_MEM_REG_SCALING 0x2D0u   /* reg180：缩放表 */

/* -mem 的块图：一块一行，写在该段第一帧的 DUMP 行之前。Block 是块名，Gpu 是这块的假地址，
   Size 是交给库的字节数（不含按 4 KiB 取整的尾部）。各块按地址升序写，互不重叠。 */
static void
VpMemMap (const char *Seg, const char *Block, uint64_t Gpu, uint64_t Size)
{
  printf ("DUMPMAP %s: block %s gpu=0x%llX size=%llu\n", Seg, Block, (unsigned long long)Gpu,
          (unsigned long long)Size);
}

/* -mem 的一张私有表：先写表头一行，再按每行 64 字节写十六进制（最后一行可短，起点从 +0x0 起连续）。
   Reg 是指向这张表的地址寄存器的字节偏移，Off 是该寄存器的取值减去所在块的基址，Data 是表的
   内容，Bytes 是长度。CRC32 与摘要行同一算法（VpdCrcUpdate）。 */
static void
VpMemTable (const char *Seg, uint32_t Frame, const char *Table, uint32_t Reg,
            uint64_t Off, const uint8_t *Data, uint32_t Bytes)
{
  static const char k_hex[] = "0123456789ABCDEF";
  char                Hex[129];
  uint32_t            I;
  uint32_t            J;

  printf ("DUMPMEM %s frame %u: table %s reg=0x%03X off=0x%llX bytes=%u crc=0x%08X\n", Seg, Frame, Table, Reg,
          (unsigned long long)Off, Bytes, VpdCrcUpdate (0xFFFFFFFFu, Data, (size_t)Bytes) ^ 0xFFFFFFFFu);
  for (I = 0u; I < Bytes; I += 64u) {
    uint32_t N = ((Bytes - I) < 64u) ? (Bytes - I) : 64u;

    for (J = 0u; J < N; J++) {
      Hex[J * 2u] = k_hex[(Data[I + J] >> 4) & 0x0Fu];
      Hex[J * 2u + 1u] = k_hex[Data[I + J] & 0x0Fu];
    }
    Hex[N * 2u] = '\0';
    printf ("DUMPMEM %s frame %u: table %s +0x%X %s\n", Seg, Frame, Table, I, Hex);
  }
}

/* 写表里某个寄存器的取值；写表里没有这一条时给 0（这一帧不写这个寄存器，硬件不读它）。 */
static uint32_t
VpMemRegValue (const RKG_VID_SUB_PRIV *Sp, uint32_t Reg)
{
  uint32_t I;

  for (I = 0u; I < Sp->Count; I++) {
    if (Sp->Entry[I].Reg == Reg) {
      return Sp->Entry[I].Value;
    }
  }
  return 0u;
}

/* -mem：H.264 一帧的三张私有表。SpsPps、Rps 与 Scaling 各在自己的块内偏移处；地址寄存器取值
   非 0 的那张才写（地址为 0 时硬件不读这张表）。 */
static void
VpMemH264 (const char *Seg, uint32_t Frame, const RKG_VID_SUB_PRIV *Sp, const VP_DUMP_BLOCK *B,
            const uint8_t *PrivCpu)
{
  uint32_t Value;

  Value = VpMemRegValue (Sp, VP_MEM_REG_SPSPPS);
  if (Value != 0u) {
    VpMemTable (Seg, Frame, "spspps", VP_MEM_REG_SPSPPS, Value - B->PrivGpu,
                PrivCpu + B->Layout.Priv.SpsPpsOffset, VCODEC_LAYOUT_SPSPPS_SIZE);
  }
  Value = VpMemRegValue (Sp, VP_MEM_REG_RPS);
  if (Value != 0u) {
    VpMemTable (Seg, Frame, "rps", VP_MEM_REG_RPS, Value - B->PrivGpu, PrivCpu + B->Layout.Priv.RpsOffset,
                VCODEC_LAYOUT_RPS_SIZE);
  }
  Value = VpMemRegValue (Sp, VP_MEM_REG_SCALING);
  if (Value != 0u) {
    VpMemTable (Seg, Frame, "scaling", VP_MEM_REG_SCALING, Value - B->PrivGpu,
                PrivCpu + B->Layout.Priv.ScalingOffset, VCODEC_LAYOUT_SCALING_SIZE);
  }
}

/* C 数组里的十六进制字节。每行 16 个。 */
static void
VpCBytes (FILE *F, const uint8_t *Data, size_t Bytes, const char *Indent)
{
  size_t I;

  for (I = 0u; I < Bytes; I++) {
    if ((I % 16u) == 0u) {
      fprintf(F, "%s", Indent);
    }
    fprintf(F, "0x%02X%s", (unsigned)Data[I], (I + 1u == Bytes) ? "" : ",");
    if (((I + 1u) % 16u) == 0u) {
      fprintf(F, "\n");
    }
  }
  if ((Bytes % 16u) != 0u) {
    fprintf(F, "\n");
  }
}

/* 把这一段的地址与每帧的 DXVA、写表写成 C 数组。主机单测按这些数组重建库的输入。 */
static void
VpDumpWriteC (FILE *F, VP_PLAN *Plan, const VP_DUMP_BLOCK *B)
{
  uint32_t I;
  uint32_t J;
  uint32_t MaxSlices = 1u;

  for (I = 0u; I < Plan->FrameCount; I++) {
    if (Plan->Frame[I].SliceCount > MaxSlices) {
      MaxSlices = Plan->Frame[I].SliceCount;
    }
  }
  fprintf(F, "/* %s：%ux%u，%u 帧，地址从 0x%llX 起；每帧的码流长度见 stream_bytes。 */\n",
          Plan->Name, Plan->Width, Plan->Height, Plan->FrameCount, (unsigned long long)VP_DUMP_BASE);
  fprintf(F, "static const uint32_t k_dump_%s_stream_gpu = 0x%08Xu;\n", Plan->CTag, (unsigned)B->StreamGpu);
  fprintf(F, "static const uint32_t k_dump_%s_priv_gpu = 0x%08Xu;\n", Plan->CTag, (unsigned)B->PrivGpu);
  fprintf(F, "static const uint32_t k_dump_%s_rcb_gpu = 0x%08Xu;\n", Plan->CTag, (unsigned)B->RcbGpu);
  fprintf(F, "static const uint32_t k_dump_%s_stride = %uu;\n", Plan->CTag, B->Stride);
  fprintf(F, "static const uint32_t k_dump_%s_output_height = %uu;\n", Plan->CTag, B->Layout.Surface.Height);
  fprintf(F, "static const uint32_t k_dump_%s_priv_size = %uu;\n", Plan->CTag, (unsigned)B->Layout.Priv.Size);
  fprintf(F, "static const uint32_t k_dump_%s_rcb_size = %uu;\n", Plan->CTag, (unsigned)B->Layout.RcbSize);
  fprintf(F, "static const uint32_t k_dump_%s_surface_count = %uu;\n", Plan->CTag, B->SurfaceCount);
  fprintf(F, "static const uint32_t k_dump_%s_luma_gpu[] = {", Plan->CTag);
  for (I = 0u; I < B->SurfaceCount; I++) {
    fprintf(F, " 0x%08Xu%s", (unsigned)B->LumaGpu[I], (I + 1u == B->SurfaceCount) ? "" : ",");
  }
  fprintf(F, " };\n");
  fprintf(F, "static const uint32_t k_dump_%s_colmv_gpu[] = {", Plan->CTag);
  for (I = 0u; I < B->SurfaceCount; I++) {
    fprintf(F, " 0x%08Xu%s", (unsigned)B->ColmvGpu[I], (I + 1u == B->SurfaceCount) ? "" : ",");
  }
  fprintf(F, " };\n");
  fprintf(F, "static const uint32_t k_dump_%s_stream_bytes[] = {", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, " %uu%s", Plan->Frame[I].Bytes, (I + 1u == Plan->FrameCount) ? "" : ",");
  }
  fprintf(F, " };\n");
  fprintf(F, "static const uint16_t k_dump_%s_slice_count[] = {", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, " %uu%s", Plan->Frame[I].SliceCount, (I + 1u == Plan->FrameCount) ? "" : ",");
  }
  fprintf(F, " };\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_pic[][sizeof (DXVA_PicParams_H264)] = {\n", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    VpCBytes(F, (const uint8_t *)&Plan->Frame[I].Pic, sizeof(Plan->Frame[I].Pic), "    ");
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_qm[][sizeof (DXVA_Qmatrix_H264)] = {\n", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    VpCBytes(F, (const uint8_t *)&Plan->Frame[I].Qm, sizeof(Plan->Frame[I].Qm), "    ");
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_slices[][%u][sizeof (DXVA_Slice_H264_Short)] = {\n", Plan->CTag,
          MaxSlices);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    for (J = 0u; J < Plan->Frame[I].SliceCount; J++) {
      fprintf(F, "    { /* slice %u */\n", J);
      VpCBytes(F, (const uint8_t *)&Plan->Frame[I].Slices[J], sizeof(Plan->Frame[I].Slices[J]), "      ");
      fprintf(F, "    },\n");
    }
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_table[][RKG_VID_SUB_PRIV_SIZE] = {\n", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    VpCBytes(F, Plan->Frame[I].Table, RKG_VID_SUB_PRIV_SIZE, "    ");
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_spspps[][VCODEC_H264_SPSPPS_CELL_SIZE] = {\n", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    VpCBytes(F, Plan->Frame[I].SpsPps, VCODEC_H264_SPSPPS_CELL_SIZE, "    ");
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n\n");
}

/* -dump 的一段：假地址上调用库出写表，打印每帧的 DXVA 与写表；C 非空时另写成数组；Mem 非 0 时
   另写块图与三张私有表。返回 1 = 全部成功 */
static int
VpDumpPlan (VP_PLAN *Plan, FILE *C, int Mem)
{
  VP_DUMP_BLOCK              B;
  VCODEC_H264_BUILD_IN       Bi;
  VCODEC_H264_ERROR          He;
  RKG_VID_SUB_PRIV           Sp;
  VCODEC_H264_SURFACE        Surfaces[VCODEC_H264_SURFACE_COUNT];
  uint8_t                   *PrivCpu;
  const char                *Why = "";
  char                       Name[96];
  uint32_t                   I;
  uint32_t                   J;
  uint32_t                   AddrCount;
  int                        Ok = 1;

  if (VpDumpBlocks(Plan, &B, &Why) == 0) {
    Info("dump: %s: %s", Plan->Name, Why);
    return 0;
  }
  if (Mem != 0) {
    /* 块图：码流、私有表、行缓冲各一块，每块表面一块（亮度与色度之后是它自己的 colmv）。 */
    char     BlockName[32];
    uint64_t ColmvOff = VpAlignUp(B.Layout.Surface.Size, VPD_SURFACE_ALIGN);

    VpMemMap(Plan->Name, "stream", B.StreamGpu, B.Layout.StreamSize);
    VpMemMap(Plan->Name, "priv", B.PrivGpu, B.Layout.Priv.Size);
    VpMemMap(Plan->Name, "rcb", B.RcbGpu, B.Layout.RcbSize);
    for (I = 0u; I < B.SurfaceCount; I++) {
      snprintf(BlockName, sizeof(BlockName), "surface[%u]", I);
      VpMemMap(Plan->Name, BlockName, B.LumaGpu[I], ColmvOff + B.Layout.ColmvSize);
    }
  }
  PrivCpu = (uint8_t *)calloc(1u, (size_t)B.Layout.Priv.Size);
  if (PrivCpu == NULL) {
    Info("dump: %s: calloc(%u) failed for the private table", Plan->Name, (unsigned)B.Layout.Priv.Size);
    return 0;
  }
  if (vcodec_h264_priv_init(PrivCpu, (uint32_t)B.Layout.Priv.Size, &He) != VCODEC_H264_OK) {
    Info("dump: %s: vcodec_h264_priv_init refused %s = %u (%s)", Plan->Name,
         (He.Field != NULL) ? He.Field : "?", He.Value, vcodec_h264_reason_name(He.Code));
    free(PrivCpu);
    return 0;
  }
  memset(Surfaces, 0, sizeof(Surfaces));
  for (I = 0u; I < B.SurfaceCount; I++) {
    Surfaces[I].LumaGpu = B.LumaGpu[I];
    Surfaces[I].ColmvGpu = B.ColmvGpu[I];
    Surfaces[I].FieldCoded = 0u;
    Surfaces[I].ColmvValid = 1u;
  }
  for (I = 0u; I < Plan->FrameCount; I++) {
    VP_PICTURE *P = &Plan->Frame[I];

    memset(&Bi, 0, sizeof(Bi));
    Bi.Pic = &P->Pic;
    Bi.Qm = &P->Qm;
    Bi.Slices = P->Slices;
    Bi.SliceCount = P->SliceCount;
    Bi.StreamGpu = (uint32_t)B.StreamGpu;
    Bi.StreamCpu = P->Data;
    Bi.StreamLength = P->Bytes;
    Bi.StreamCapacity = (P->Bytes + 15u) & ~15u;  /* VpStorePicture 按 16 字节取整分配 */
    Bi.Surfaces = Surfaces;
    Bi.OutputStride = B.Layout.Surface.Stride;
    Bi.OutputHeight = B.Layout.Surface.Height;
    Bi.PrivGpu = (uint32_t)B.PrivGpu;
    Bi.PrivCpu = PrivCpu;
    Bi.RcbGpu = (uint32_t)B.RcbGpu;
    Bi.ResvStart = VP_DUMP_RESV_START;
    Bi.ResvSize = VP_DUMP_RESV_SIZE;
    Bi.TimeoutThreshold = 0u;
    snprintf(Name, sizeof(Name), "dump-%s-%u", Plan->Name, I);
    /* 本探针不给灰色表面（上面把 Bi 整块清 0），没有可用参考时错误参考是当前帧，写表与三参数
       接口时相同；Out 报出的错误参考类别本探针不用，传 NULL */
    if (vcodec_h264_build(&Bi, &Sp, NULL, &He) != VCODEC_H264_OK) {
      char Why2[512];
      snprintf(Why2, sizeof(Why2), "library refused %s = %u (%s)", (He.Field != NULL) ? He.Field : "?", He.Value,
               vcodec_h264_reason_name(He.Code));
      Test(Name, 0, Why2);
      Ok = 0;
      continue;
    }
    memcpy(P->Table, &Sp, RKG_VID_SUB_PRIV_SIZE);
    memcpy(P->SpsPps, PrivCpu + B.Layout.Priv.SpsPpsOffset, VCODEC_H264_SPSPPS_CELL_SIZE);
    AddrCount = 0u;
    for (J = 0u; J < Sp.Count; J++) {
      if ((Sp.Entry[J].Flags & RKG_VID_REG_F_IOVA) != 0u) {
        AddrCount++;
      }
    }
    printf("DUMP %s frame %u: %ux%u frame_num=%u poc=%d idr=%u slice_type=%u slices=%u; "
           "frame_mbs_only=%u entropy=%u transform_8x8=%u chroma=%u bit_depth=%u/%u\n",
           Plan->Name, I, Plan->Width, Plan->Height, (unsigned)P->Pic.frame_num, P->Poc, P->Idr, P->Kind,
           P->SliceCount,
           (unsigned)P->Pic.frame_mbs_only_flag, (unsigned)P->Pic.entropy_coding_mode_flag,
           (unsigned)P->Pic.transform_8x8_mode_flag, (unsigned)P->Pic.chroma_format_idc,
           (unsigned)P->Pic.bit_depth_luma_minus8, (unsigned)P->Pic.bit_depth_chroma_minus8);
    printf("DUMP %s frame %u: curr index=%u associated=%u, field=%u mbaff=%u ref_pic=%u qp=%d; "
           "curr_field_order_cnt=%d/%d, num_ref_frames=%u\n",
           Plan->Name, I, (unsigned)P->Pic.CurrPic.Index7Bits, (unsigned)P->Pic.CurrPic.AssociatedFlag,
           (unsigned)P->Pic.field_pic_flag, (unsigned)P->Pic.MbaffFrameFlag, (unsigned)P->Pic.RefPicFlag,
           (int)P->Pic.pic_init_qp_minus26, P->Pic.CurrFieldOrderCnt[0], P->Pic.CurrFieldOrderCnt[1],
           (unsigned)P->Pic.num_ref_frames);
    for (J = 0u; J < 16u; J++) {
      if (P->Pic.RefFrameList[J].bPicEntry != 0xFFu) {
        printf("DUMP %s frame %u: ref[%u] index=%u long=%u frame_num=%u poc=%d/%d\n", Plan->Name, I, J,
               (unsigned)P->Pic.RefFrameList[J].Index7Bits, (unsigned)P->Pic.RefFrameList[J].AssociatedFlag,
               (unsigned)P->Pic.FrameNumList[J], P->Pic.FieldOrderCntList[J][0], P->Pic.FieldOrderCntList[J][1]);
      }
    }
    printf("DUMP %s frame %u: used_ref_flags=0x%08X\n", Plan->Name, I, (unsigned)P->Pic.UsedForReferenceFlags);
    for (J = 0u; J < 6u; J++) {
      uint32_t K;
      printf("DUMP %s frame %u: qmatrix 4x4[%u]=", Plan->Name, I, J);
      for (K = 0u; K < 16u; K++) {
        printf(" %u", (unsigned)P->Qm.bScalingLists4x4[J][K]);
      }
      printf("\n");
    }
    for (J = 0u; J < 2u; J++) {
      uint32_t K;
      printf("DUMP %s frame %u: qmatrix 8x8[%u]=", Plan->Name, I, J);
      for (K = 0u; K < 64u; K++) {
        printf(" %u", (unsigned)P->Qm.bScalingLists8x8[J][K]);
      }
      printf("\n");
    }
    for (J = 0u; J < P->SliceCount; J++) {
      printf("DUMP %s frame %u: slice[%u] offset=%u bytes=%u bad_chopping=%u\n", Plan->Name, I, J,
             (unsigned)P->Slices[J].BSNALunitDataLocation, (unsigned)P->Slices[J].SliceBytesInBuffer,
             (unsigned)P->Slices[J].wBadSliceChopping);
    }
    printf("DUMP %s frame %u: entries=%u addresses=%u\n", Plan->Name, I, (unsigned)Sp.Count, AddrCount);
    for (J = 0u; J < Sp.Count; J++) {
      printf("DUMP %s frame %u: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", Plan->Name, I, J,
             (unsigned)Sp.Entry[J].Reg, (unsigned)Sp.Entry[J].Flags, (unsigned)Sp.Entry[J].Value);
    }
    if (Mem != 0) {
      VpMemH264(Plan->Name, I, &Sp, &B, PrivCpu);
    }
    Test(Name, 1, "");
  }
  free(PrivCpu);
  if ((C != NULL) && (Ok != 0)) {
    VpDumpWriteC(C, Plan, &B);
  }
  return Ok;
}

#endif /* VDECPROBE_DUMP_H */
