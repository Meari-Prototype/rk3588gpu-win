/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_priv.h：解码探针单测各源文件共用的声明
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * vdecprobe_test.c 是骨架：g_pass/g_fail/g_why、Why 与 Expect 系断言、ext-src 目录函数与 main，main 依次调用
 * 各组入口 VdtRun*。分片 vdecprobe_test_<组>.c 各编一个 obj（build-tests.ps1 用 Get-ProbeParts 按前缀
 * vdecprobe_test_ 收），本头只放跨源文件用到的东西：标准头、只含 static inline 的纯逻辑头、骨架与分片之间的原型、
 * 跨分片的类型与各组入口。只在一个源文件里用到的保持 static，留在那个文件里。
 *
 * 各源文件另外包含的头（都在本头之后，次序照写）：
 *   vdecprobe_test_h264.c     vectors；
 *   vdecprobe_test_h264dpb.c  vectors，vdecprobe_test_conf_priv.h（它自己先包含 vp9_vectors）；
 *   vdecprobe_test_hevc.c     hevc_vectors；
 *   vdecprobe_test_probe.c    vectors、hevc_vectors，judge，d3d9(PURE)，mcore(PURE)；
 *   vdecprobe_test_vpp.c      vp(PURE)，rga3(PURE)，iep2(PURE)，d3d9vp(PURE；要用 vp.h 的 VprYuvToRgb)。
 *   vdecprobe_test_vp9.c      vp9_vectors，vdecprobe_test_conf_priv.h；
 *   vdecprobe_test_av1hdr.c   （无额外头）；
 *   vdecprobe_test_av1.c      av1_vectors、av1_layer_vectors，vdecprobe_test_conf_priv.h；
 *   vdecprobe_test_conf.c     vdecprobe_test_conf_priv.h；
 *   vdecprobe_test_confseq.c  vectors、hevc_vectors，vdecprobe_test_conf_priv.h；
 *   vdecprobe_test_confbuild.c vectors、hevc_vectors、confwin_vectors，vdecprobe_test_conf_priv.h；
 *   vdecprobe_test_legacy.c   vdecprobe_test_conf_priv.h，mpeg2es、mpeg2、mpeg4、mpeg2_vectors、mpeg4_vectors。
 * 约束：vp、d3d9、mcore、rga3、iep2、d3d9vp 的纯逻辑段与 mpeg2es.h 带非 inline 的 static 函数，只能由真正调用
 * 它们的那个源文件包含，否则 -Wunused-function 在 /WX 下编译失败；本头里的纯逻辑头全是 static inline，
 * 各源文件都包含也不告警。
 */

#ifndef VDECPROBE_TEST_PRIV_H
#define VDECPROBE_TEST_PRIV_H

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <io.h>
#include <sys/stat.h>

#include "vdecprobe_gen.h"
#include "vdecprobe_h264.h"
#include "vdecprobe_vp9.h"
#include "vdecprobe_hevc.h"
#include "vdecprobe_av1.h"
#include "vdecprobe_conf.h"
#include "vdecprobe_confseq.h"
#include "vdecprobe_webm.h"

/* ---- vdecprobe_test.c ---------------------------------------------------------------------------------------- */

extern int g_pass;
extern int g_fail;
extern char g_why[256];

void
Why (const char *Fmt, ...);

void
Expect (const char *Name, int Ok);

int
ExpectU32 (const char *Field, uint32_t Got, uint32_t Want);

int
ExpectStr (const char *Field, const char *Got, const char *Want);

int
ExpectI32 (const char *Field, int32_t Got, int32_t Want);

const char *
ExtSrcDir (char *Buf, size_t Cap, const char *Sub);

const char *
Vp9StreamDir (void);

int
ExpectAv1Str (const char *Field, const char *Got, const char *Want);

const char *
LegacyExtDir (void);

/* ---- vdecprobe_test_h264.c ----------------------------------------------------------------------------------- */

int
ParsePictureStream (const uint8_t *Data, size_t Bytes, VPH_SPS *Sps, VPH_PPS *Pps,
                    VPH_SLICE *Slices, unsigned Cap, unsigned *Count);

int
BuildTestParams (uint8_t *Buf, size_t Cap, uint32_t WidthMbs, uint32_t HeightMapUnits,
                 uint32_t PocType, uint32_t Log2FrameNum, uint32_t Log2PocLsb,
                 uint32_t DeltaAlwaysZero, int32_t OffsetNonRef, int32_t OffsetTopBottom,
                 uint32_t NumCycle, int32_t OffsetRef, uint32_t FrameMbsOnly,
                 uint32_t CropBottom, uint32_t MaxRef, VPH_SPS *Sps, VPH_PPS *Pps);

int
BuildTestSlice (uint8_t *Buf, size_t Cap, const VPH_SPS *Sps, const VPH_PPS *Pps,
                uint8_t Header, uint32_t SliceType, uint32_t FrameNum, uint32_t FieldPicFlag,
                uint32_t BottomFieldFlag, uint32_t IdrPicId, uint32_t PocLsb, int32_t Delta0,
                int32_t Delta1, VPH_SLICE *Slice);

/* ---- vdecprobe_test_h264dpb.c -------------------------------------------------------------------------------- */

void
JvtExpect (const char *Name, int Ok, int Skip);

/* ---- vdecprobe_test_hevc.c ----------------------------------------------------------------------------------- */

/* 一个 SPS 的头段取值：profile、level、色度取样、两个位深、尺寸与 POC 位数。 */
typedef struct {
  uint32_t ProfileIdc;
  uint32_t LevelIdc;
  uint32_t ChromaFormatIdc;
  uint32_t SeparateColourPlaneFlag;
  uint32_t BitDepthLumaMinus8;
  uint32_t BitDepthChromaMinus8;
  uint32_t Width;
  uint32_t Height;
  uint32_t Log2MaxPocLsbMinus4;
} HT_SPS_HEAD;

void
HtBeginNal (VPG_WRITER *W, uint32_t Type, uint32_t Layer, uint32_t Tid);

void
HtSpsBody (VPG_WRITER *W, const HT_SPS_HEAD *P);

void
HtSpsPlainTail (VPG_WRITER *W);

int
ExpectErr (const char *Name, const HPHE_ERR *Err, int Code, const char *Field, uint32_t Value);

void
HtHevcDefaults (HPHE_SPS *Sps, HPHE_PPS *Pps);

/* ---- vdecprobe_test_probe.c ---------------------------------------------------------------------------------- */

void
TestPtJudge (void);

void
TestUnmappedScan (void);

/* ---- vdecprobe_test_av1hdr.c -------------------------------------------------------------------------------- */

/* 位写入器：从高位起按位拼载荷，写完后补 5.3.4 的 trailing_bits（一个 1 加若干 0
   到字节边界，缓冲已清 0，补 1 即可），与编码器的写法一致。 */
typedef struct {
  uint8_t *Data;
  size_t   Cap;
  size_t   BitPos;
  int      Overflow;
} AV1_WRITER;

typedef struct {
  uint32_t Profile;
  uint32_t BitDepth;
  uint32_t Mono;
  uint32_t FilmGrain;
  uint32_t Timing;    /* 1：带 timing_info 与 decoder_model_info，两个操作点 */
  uint32_t Reduced;   /* 1：reduced_still_picture_header */
  uint32_t Width;
  uint32_t Height;
  uint32_t FrameIds;  /* 1：frame_id_numbers_present_flag，两个长度取最小值（idLen 3 位） */
} AV1_SEQ_SPEC;

/* 帧头前半的测试用规格。字段为 0 时按规范写 0；builder 只写本段读到的语法。 */
typedef struct {
  uint32_t ShowExisting;
  uint32_t FrameToShowMapIdx;
  uint32_t FrameType;
  uint32_t ShowFrame;
  uint32_t Showable;
  uint32_t ErrorResilient;
  uint32_t DisableCdfUpdate;
  uint32_t AllowScreenContentTools;
  uint32_t ForceIntegerMv;
  uint32_t CurrentFrameId;
  uint32_t FrameSizeOverride;
  uint32_t OrderHint;
  uint32_t PrimaryRefFrame;
  uint32_t BufferRemovalTimePresent;
  uint32_t BufferRemovalTime[VPA_MAX_OPERATING_POINTS];
  uint32_t RefreshFrameFlags;
  uint32_t RefOrderHint[VPA_NUM_REF_FRAMES];
  uint32_t FrameRefsShortSignaling;
  uint32_t LastFrameIdx;
  uint32_t GoldFrameIdx;
  uint32_t RefFrameIdx[VPA_REFS_PER_FRAME];
  uint32_t DeltaFrameId[VPA_REFS_PER_FRAME];
  uint32_t FrameWidth;
  uint32_t FrameHeight;
  uint32_t RenderAndFrameSizeDifferent;
  uint32_t RenderWidth;
  uint32_t RenderHeight;
  uint32_t UseSuperres;
  uint32_t CodedDenom;
  uint32_t AllowIntrabc;
  uint32_t AllowHighPrecisionMv;
  uint32_t IsFilterSwitchable;
  uint32_t InterpolationFilter;
  uint32_t FoundRef;
} AV1_FRAME_SPEC;

/* 帧头后半的测试用规格。字段为 0 时按规范写 0；builder 只写本段读到的语法。
   全局运动的 GmParam 是期望的 gm_params 值，builder 按 Prev 反算位。 */
typedef struct {
  uint32_t DisableFrameEndUpdateCdf;
  uint32_t IsMotionModeSwitchable;
  uint32_t UseRefFrameMvs;

  uint32_t UniformTileSpacing;
  uint32_t TileColsLog2;
  uint32_t TileRowsLog2;
  uint32_t WidthInSbsMinus1[VPA_MAX_TILE_COLS];
  uint32_t HeightInSbsMinus1[VPA_MAX_TILE_ROWS];
  uint32_t ContextUpdateTileId;
  uint32_t TileSizeBytesMinus1;

  uint32_t BaseQIdx;
  int32_t  DeltaQYDc;
  int32_t  DeltaQUDc;
  int32_t  DeltaQUAc;
  int32_t  DeltaQVDc;
  int32_t  DeltaQVAc;
  uint32_t DiffUvDelta;
  uint32_t UsingQmatrix;
  uint32_t QmY;
  uint32_t QmU;
  uint32_t QmV;

  uint32_t SegEnabled;
  uint32_t SegUpdateMap;
  uint32_t SegTemporalUpdate;
  uint32_t SegUpdateData;
  uint32_t SegFeatureEnabled[VPA_MAX_SEGMENTS][VPA_SEG_LVL_MAX];
  int32_t  SegFeatureData[VPA_MAX_SEGMENTS][VPA_SEG_LVL_MAX];

  uint32_t DeltaQPresent;
  uint32_t DeltaQRes;
  uint32_t DeltaLfPresent;
  uint32_t DeltaLfRes;
  uint32_t DeltaLfMulti;

  uint32_t LfLevel[4];
  uint32_t LfSharpness;
  uint32_t LfDeltaEnabled;
  uint32_t LfDeltaUpdate;
  uint32_t LfUpdateRef[VPA_TOTAL_REFS_PER_FRAME];
  int32_t  LfRefDelta[VPA_TOTAL_REFS_PER_FRAME];
  uint32_t LfUpdateMode[2];
  int32_t  LfModeDelta[2];

  uint32_t CdefDampingMinus3;
  uint32_t CdefBits;
  uint32_t CdefYPri[VPA_CDEF_STRENGTHS];
  uint32_t CdefYSec[VPA_CDEF_STRENGTHS];
  uint32_t CdefUvPri[VPA_CDEF_STRENGTHS];
  uint32_t CdefUvSec[VPA_CDEF_STRENGTHS];

  uint32_t LrType[3];
  uint32_t LrUnitShift;
  uint32_t LrUnitExtraShift;
  uint32_t LrUvShift;

  uint32_t TxModeSelect;
  uint32_t ReferenceSelect;
  uint32_t SkipModePresent;
  uint32_t AllowWarpedMotion;
  uint32_t ReducedTxSet;

  uint32_t GmIsGlobal[VPA_REFS_PER_FRAME];
  uint32_t GmIsRotZoom[VPA_REFS_PER_FRAME];
  uint32_t GmIsTranslation[VPA_REFS_PER_FRAME];
  int32_t  GmParam[VPA_REFS_PER_FRAME][6];

  uint32_t ApplyGrain;
  uint32_t UpdateGrain;
  uint32_t GrainRefIdx;
  uint32_t GrainSeed;
  uint32_t ChromaScalingFromLuma;
  uint32_t NumYPoints;
  uint32_t PointYValue[VPA_MAX_GRAIN_Y_POINTS];
  uint32_t PointYScaling[VPA_MAX_GRAIN_Y_POINTS];
  uint32_t NumCbPoints;
  uint32_t PointCbValue[VPA_MAX_GRAIN_CB_POINTS];
  uint32_t PointCbScaling[VPA_MAX_GRAIN_CB_POINTS];
  uint32_t NumCrPoints;
  uint32_t PointCrValue[VPA_MAX_GRAIN_CR_POINTS];
  uint32_t PointCrScaling[VPA_MAX_GRAIN_CR_POINTS];
  uint32_t GrainScalingMinus8;
  uint32_t ArCoeffLag;
  uint32_t ArCoeffsYPlus128[VPA_MAX_AR_COEFFS_Y];
  uint32_t ArCoeffsCbPlus128[VPA_MAX_AR_COEFFS_CHROMA];
  uint32_t ArCoeffsCrPlus128[VPA_MAX_AR_COEFFS_CHROMA];
  uint32_t ArCoeffShiftMinus6;
  uint32_t GrainScaleShift;
  uint32_t CbMult;
  uint32_t CbLumaMult;
  uint32_t CbOffset;
  uint32_t CrMult;
  uint32_t CrLumaMult;
  uint32_t CrOffset;
  uint32_t OverlapFlag;
  uint32_t ClipToRestrictedRange;
} AV1_TAIL;

void
Av1WInitAt (AV1_WRITER *W, uint8_t *Data, size_t Cap, size_t BitPos);

void
Av1WPutBits (AV1_WRITER *W, uint32_t Value, unsigned N);

void
Av1SeqBase (VPA_SEQ_HEADER *Seq);

size_t
Av1SeqBuild (uint8_t *Buf, size_t Cap, const AV1_SEQ_SPEC *S);

size_t
Av1FrameBuild (uint8_t *Buf, size_t Cap, const VPA_SEQ_HEADER *Seq,
               const AV1_FRAME_SPEC *S);

size_t
Av1FrameTailBuild (uint8_t *Buf, size_t Cap, const VPA_SEQ_HEADER *Seq,
                   const VPA_FRAME_HEADER *Fh, const VPA_REF_STATE *Refs,
                   const AV1_TAIL *T);

size_t
Av1TileGroupBuild (uint8_t *Buf, size_t Cap, const VPA_TILE_INFO *Tile,
                   uint32_t StartEndPresent, uint32_t TgStart, uint32_t TgEnd,
                   const size_t *Sizes);

/* ---- vdecprobe_test_av1.c ----------------------------------------------------------------------------------- */

void
Av1Put16 (uint8_t *P, uint16_t V);

void
Av1Put32 (uint8_t *P, uint32_t V);

size_t
Av1IvfBuild (uint8_t *Buf, size_t Cap, uint32_t HeaderLen, uint32_t FrameCount);

/* ---- vdecprobe_test_confseq.c ------------------------------------------------------------------------------- */

void
ConfSeqFill (const char *Kinds, const int32_t *Poc, const char *OutFlags, const char *NoPrior,
             const char *NoRasl, uint32_t Count, VCS_OUT_PIC *Pics);

/* ---- vdecprobe_test_confbuild.c ----------------------------------------------------------------------------- */

int
ConfWriteTemp (const char *Name, const uint8_t *Data, size_t Bytes, char *Path, size_t Cap);

/* ---- 组入口（定义在各分片文件末尾） ---------------------------------------------------------------------- */

void
VdtRunH264 (void);

void
VdtRunH264Dpb (void);

void
VdtRunHevc (void);

void
VdtRunProbe (void);

void
VdtRunVpp (void);

void
VdtRunVp9 (void);

void
VdtRunAv1Hdr (void);

void
VdtRunAv1 (void);

void
VdtRunConf (void);

void
VdtRunConfSeq (void);

void
VdtRunConfBuild (void);

void
VdtRunLegacy (void);

#endif /* VDECPROBE_TEST_PRIV_H */
