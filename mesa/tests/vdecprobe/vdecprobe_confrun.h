/*
 * vdecprobe_confrun.h：一致性码流经系统视频接口解码时的共用帧循环（纯逻辑）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 磁盘上的一段码流由 VcfBuild 建段之后，本头逐帧准备 DXVA 结构、经一组回调（后端接口 VCR_BACKEND）交给
 * 后端建解码对象、提交一帧、读回一个表面，再按格式裁剪、算 I420 口径的 MD5、与 -md5 的逐帧清单和
 * -md5all 的整段摘要对照，交回一行 CONF 的各字段。vdecprobe 的 D3D11 后端（-via d3d11）与 d3d12probe
 * 的 D3D12 后端（-via d3d12）都用这一份循环；直通方式（-<格式> -file 不带 -via）仍走 vdecprobe_filedec.h 里
 * 它自己的四个循环，两者调同一组建段、逐帧准备、输出过程与 MD5 函数。
 *
 * 只依赖 vdecprobe_conf.h、vdecprobe_confseq.h、vdecprobe_conffile.h 的纯逻辑区、vdecprobe_av1dec.h
 * 的纯逻辑段与它们已包含的解析头；不包含 D3D、D3DKMT 与寄存器库的头，不调 printf：INFO 与 TEST 行经
 * 后端的 Line 回调写出，CONF 行由调用方拿 VCR_OUT 的 Conf 交给 VcfWriteConf。包含之前须已包含上面
 * 几个头（vdecprobe.c 在 vdecprobe_conffile.h 之后包含；vdecprobe_test_conf_priv.h 在定义
 * VDECPROBE_CONFFILE_PURE 与 VDECPROBE_AV1DEC_PURE 并包含两头之后包含）。
 *
 * 规则（docs/video/testing/conformance/design.md 的"后端与共用的帧循环"）：
 *   - 每个子段按段内最大编码尺寸（按 2 向上取整）调一次 Open，子段的对象全部留到段末才 Close；
 *   - 表面的取号照直通方式：VP9 是没被 8 个参考槽占用的最小号（Vpp9FrameBuild），AV1 照 Vpda1Walk 给的
 *     表面号；隐藏帧提交而不读回，show_existing_frame 不提交、读回所指的表面；
 *   - 读回后按这一帧自己的宽高从左上角裁剪（VP9、AV1），VdcFrameCrop 之后 VdcHashFrame；
 *   - Open、Submit、View 回 VCF_UNSUPPORTED 或 VCF_ERROR、逐帧准备不通过时这一段停下，余下的帧不提交；
 *     结论与原因按设计的映射表，帧不符不停下。
 */

#ifndef VDECPROBE_CONFRUN_H
#define VDECPROBE_CONFRUN_H

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- profile 与输出格式 ------------------------------------------------------------------------------------------ */

/* 帧循环按建段的读数选用的解码 profile（后端把它映射到各自的 GUID）。 */
#define VCR_DXVA_NONE        0u
#define VCR_DXVA_H264        1u /* H.264 VLD，不带胶片颗粒（H264_VLD_NOFGT） */
#define VCR_DXVA_HEVC_MAIN   2u
#define VCR_DXVA_HEVC_MAIN10 3u
#define VCR_DXVA_VP9_P0      4u
#define VCR_DXVA_VP9_P2_10   5u
#define VCR_DXVA_AV1_P0      6u

/* 输出格式（后端映射到 DXGI_FORMAT_NV12 或 DXGI_FORMAT_P010）。 */
#define VCR_FMT_NV12 0u
#define VCR_FMT_P010 1u

typedef struct {
  uint32_t Dxva;   /* VCR_DXVA_* */
  uint32_t Format; /* VCR_FMT_* */
} VCR_PROFILE;

static inline const char *
VcrDxvaName (uint32_t Dxva)
{
  switch (Dxva) {
  case VCR_DXVA_H264:        return "H.264 VLD NoFGT";
  case VCR_DXVA_HEVC_MAIN:   return "HEVC Main";
  case VCR_DXVA_HEVC_MAIN10: return "HEVC Main10";
  case VCR_DXVA_VP9_P0:      return "VP9 profile 0";
  case VCR_DXVA_VP9_P2_10:   return "VP9 profile 2 10-bit";
  case VCR_DXVA_AV1_P0:      return "AV1 profile 0";
  default:                   return "none";
  }
}

static inline const char *
VcrFormatName (uint32_t Format)
{
  return (Format == VCR_FMT_P010) ? "P010" : "NV12";
}

/*
 * 按格式、profile、位深与色度格式选解码 profile 与输出格式（设计第 6 条）：
 *   H.264：8 位、chroma_format_idc 1 → H.264 VLD NoFGT 与 NV12（Profile 不看，照现有 D3D11 组的取法）；
 *   HEVC：位深 8 → Main 与 NV12，位深 10 → Main10 与 P010，chroma_format_idc 须为 1；按 SPS 的位深选，
 *         不按 general_profile_idc 选：本驱动的 Main10 只收 P010，Main10 解码器解 8 位码流时样值左移 8；
 *   VP9：profile 0（8 位）→ profile 0 与 NV12；profile 2、位深 10 → profile 2 10 位与 P010；
 *   AV1：seq_profile 0、位深 8 或 10 → profile 0 与 NV12 或 P010。
 * 其余组合回 VCF_UNSUPPORTED，Why 写格式、profile、位深与色度格式。
 */
static inline uint32_t
VcrPickProfile (uint32_t Codec, uint32_t Profile, uint32_t BitDepth, uint32_t ChromaFormatIdc, VCR_PROFILE *Out,
                char *Why, size_t Cap)
{
  Out->Dxva = VCR_DXVA_NONE;
  Out->Format = VCR_FMT_NV12;
  if (Codec == VCF_CODEC_H264) {
    if ((BitDepth == 8u) && (ChromaFormatIdc == 1u)) {
      Out->Dxva = VCR_DXVA_H264;
      return VCF_PASS;
    }
  } else if (Codec == VCF_CODEC_HEVC) {
    if ((ChromaFormatIdc == 1u) && (BitDepth == 8u)) {
      Out->Dxva = VCR_DXVA_HEVC_MAIN;
      return VCF_PASS;
    }
    if ((ChromaFormatIdc == 1u) && (BitDepth == 10u)) {
      Out->Dxva = VCR_DXVA_HEVC_MAIN10;
      Out->Format = VCR_FMT_P010;
      return VCF_PASS;
    }
  } else if (Codec == VCF_CODEC_VP9) {
    if ((Profile == 0u) && (BitDepth == 8u)) {
      Out->Dxva = VCR_DXVA_VP9_P0;
      return VCF_PASS;
    }
    if ((Profile == 2u) && (BitDepth == 10u)) {
      Out->Dxva = VCR_DXVA_VP9_P2_10;
      Out->Format = VCR_FMT_P010;
      return VCF_PASS;
    }
  } else if (Codec == VCF_CODEC_AV1) {
    if ((Profile == 0u) && (ChromaFormatIdc == 1u) && ((BitDepth == 8u) || (BitDepth == 10u))) {
      Out->Dxva = VCR_DXVA_AV1_P0;
      Out->Format = (BitDepth == 10u) ? VCR_FMT_P010 : VCR_FMT_NV12;
      return VCF_PASS;
    }
  }
  snprintf (Why, Cap, "%s profile %u, %u-bit, chroma_format_idc %u has no DXVA decode profile in this runner",
            VcfCodecName (Codec), (unsigned)Profile, (unsigned)BitDepth, (unsigned)ChromaFormatIdc);
  return VCF_UNSUPPORTED;
}

/* ---- 后端接口 ---------------------------------------------------------------------------------------------------- */

/* 一个子段要建的东西。Width、Height 是解码器与纹理的尺寸（子段内最大编码尺寸，按 2 向上取整）；
   Surfaces 是纹理数组的层数（表面号就是层号）；MaxStreamBytes 是子段内最大一帧的码流字节数；
   FirstDecode、LastDecode 是这个子段的解码序号范围（INFO 行用）。 */
typedef struct {
  uint32_t    Codec;
  uint32_t    Sub;
  VCR_PROFILE Profile;
  uint32_t    BitDepth;
  uint32_t    Width;
  uint32_t    Height;
  uint32_t    Surfaces;
  uint32_t    MaxStreamBytes;
  uint32_t    FirstDecode;
  uint32_t    LastDecode;
} VCR_SUB;

/* 一次提交。Surface 是 CurrPic 的表面号（场对的第二场与第一场相同）；Slices 是片控制（H.264、HEVC、VP9）
   或 tile 表（AV1）；MbCount 是片控制缓冲的 NumMBsInBuffer（H.264 整帧宏块数、HEVC 的 CTB 数，其余 0）。 */
typedef struct {
  uint32_t       Codec;
  uint32_t       Sub;
  uint32_t       Decode;
  uint32_t       Surface;
  const void    *Pic;
  uint32_t       PicBytes;
  const void    *Qm;
  uint32_t       QmBytes;
  const void    *Slices;
  uint32_t       SliceBytes;
  const uint8_t *Data;
  uint32_t       DataBytes;
  uint32_t       MbCount;
} VCR_SUBMIT;

/* 后端写的行：INFO 一行说明，TEST 的三种结论。 */
#define VCR_LINE_INFO 0u
#define VCR_LINE_PASS 1u
#define VCR_LINE_FAIL 2u
#define VCR_LINE_SKIP 3u

/*
 * 后端接口。Open、Submit、View 返回 VCF_PASS、VCF_UNSUPPORTED 或 VCF_ERROR，后两种把原因写进 Why（调用名与
 * hr、尺寸与读数；帧循环再加上 "sub <k>: " 或 "frame <n>: " 的前缀）。View 交出一个表面整块的 VDC_FRAME
 * （Width、Height 是纹理尺寸，Luma、Chroma 指两个平面的起点，Stride 是两个平面共用的行字节数），内容在下一次
 * View 或 Close 之前有效；Decode 是循环认为这个表面里的那一帧，后端可以用它自核。Close 拆掉全部子段的对象。
 * Line 写一行：Kind 为 VCR_LINE_INFO 时 Name 是段名、Text 是说明；TEST 三种时 Name 是用例名、Text 是原因。
 */
typedef struct {
  void      *Ctx;
  uint32_t (*Open) (void *Ctx, const VCR_SUB *Sub, char *Why, size_t Cap);
  uint32_t (*Submit) (void *Ctx, const VCR_SUBMIT *S, char *Why, size_t Cap);
  uint32_t (*View) (void *Ctx, uint32_t Sub, uint32_t Surface, uint32_t Decode, VDC_FRAME *F, char *Why,
                    size_t Cap);
  void     (*Close) (void *Ctx);
  void     (*Line) (void *Ctx, uint32_t Kind, const char *Name, const char *Text);
} VCR_BACKEND;

/* 一段的输入：格式、码流路径、AV1 的 -obu 取值（0 未给）、-save 的目录（NULL 或空串不存）。 */
typedef struct {
  uint32_t    Codec;
  const char *Path;
  uint32_t    Obu;
  const char *SaveDir;
} VCR_ARGS;

/* 一段的结果：Conf 交给 VcfWriteConf，它的字符串指向本结构里的缓冲。Opens、Submits、Views 是三个回调的
   调用次数（单测用）；FailLines 是写出的逐帧 FAIL 行数，FailMore 是同类没写出的行数；LastCrop 是最后一次
   读回用的裁剪矩形，CropChanges 是相邻两次读回的裁剪尺寸不同的次数（单测用）。 */
typedef struct {
  VCF_CONF Conf;
  char     Name[128];
  char     Reason[640];
  char     Md5[VPA_MD5_HEX_BYTES];
  uint32_t Opens;
  uint32_t Submits;
  uint32_t Views;
  uint32_t FailLines;
  uint32_t FailMore;
  VDC_RECT LastCrop;
  uint32_t CropChanges;
} VCR_OUT;

/* ---- 参照的读入 -------------------------------------------------------------------------------------------------- */

/*
 * -md5 的逐帧清单与 -md5all 的整段摘要：两项都可缺（Md5Path、Md5All 为 NULL 或空串）。清单的表按文件的实际
 * 行数分配，放进 Expect，用完以 VcrExpectFree 释放。返回 0 时 Why 是读不进来、格式不对或分配不到的原因；
 * 原因串与直通方式（vdecprobe_filedec.h 的 VpConfExpect，它调本函数）逐字相同。
 */
static inline int
VcrExpectLoad (const char *Md5Path, const char *Md5All, VDC_EXPECT *Expect, char *Why, size_t Cap)
{
  uint8_t       *Text = NULL;
  size_t         Bytes = 0u;
  uint32_t       Count = 0u;
  VPA_MD5_ENTRY *Entries = NULL;
  int            Rc;

  VdcExpectInit (Expect);
  if ((Md5Path != NULL) && (Md5Path[0] != '\0')) {
    if (VcfReadFile (Md5Path, &Text, &Bytes, Why, Cap) == 0) {
      return 0;
    }
    Rc = VdcLoadFrameList ((const char *)Text, Bytes, Md5Path, &Entries, &Count, Why, Cap);
    free (Text);
    if (Rc != VDC_OK) {
      if (Rc != VDC_ERR_ALLOC) {
        snprintf (Why, Cap, "%s is not a per-frame MD5 list (%s)", Md5Path,
                  (Rc == VDC_ERR_TEXT) ? "a line is not a digest" : "more lines than the table holds");
      }
      return 0;
    }
    if (Count == 0u) {
      VdcFrameListFree (Entries);
      snprintf (Why, Cap, "%s holds no MD5 line", Md5Path);
      return 0;
    }
    Expect->Entries = Entries;
    Expect->Count = Count;
    Expect->HasList = 1;
  }
  if ((Md5All != NULL) && (Md5All[0] != '\0')) {
    size_t Pos = 0u;

    Rc = VdcParseWholeDigest (Md5All, strlen (Md5All), &Expect->Whole, &Pos);
    if (Rc != VDC_OK) {
      snprintf (Why, Cap, "-md5all \"%s\" is not a 32-digit hexadecimal digest (%s at offset %u)", Md5All,
                (Rc == VDC_ERR_HEX_LEN) ? "the length is not 32 digits" : "a digit is not hexadecimal", (unsigned)Pos);
      return 0;
    }
    Expect->HasWhole = 1;
  }
  return 1;
}

/* 释放 VcrExpectLoad 分配的逐帧清单表。 */
static inline void
VcrExpectFree (VDC_EXPECT *Expect)
{
  VdcFrameListFree (Expect->Entries);
  VdcExpectInit (Expect);
}

/* ---- 读回的字节串 ------------------------------------------------------------------------------------------------ */

/* 把一帧（已裁剪）按 VdcHashFrame 送进 MD5 的次序写成字节串：Y、U、V 三个平面，8 位一字节，10 位按 16 位
   小端（值不左移）；单色只有亮度一个平面。Out 为 NULL 时只算字节数。返回写出（或要写）的字节数。
   存错帧与单测用。 */
static inline size_t
VcrFrameBytes (const VDC_FRAME *F, uint8_t *Out)
{
  uint32_t Bps = VdcLayoutIsEightBit (F->Layout) ? 1u : 2u;
  uint32_t Cw = (F->Width + 1u) / 2u;
  uint32_t Ch = (F->Height + 1u) / 2u;
  uint32_t Planes = (F->Layout == VDC_LAYOUT_MONO) ? 0u : 2u;
  size_t   N = 0u;
  uint32_t Row;
  uint32_t S;
  uint32_t Pl;

  if (Out == NULL) {
    return ((size_t)F->Width * F->Height + (size_t)Planes * Cw * Ch) * Bps;
  }
  for (Row = 0u; Row < F->Height; Row++) {
    const uint8_t *P = F->Luma + (size_t)Row * F->Stride;

    for (S = 0u; S < F->Width; S++) {
      if (Bps == 1u) {
        Out[N++] = P[S];
      } else {
        uint16_t V = (F->Layout == VDC_LAYOUT_P010) ? VdcP010Sample (P, S) : VdcRk10Sample (P, S);

        Out[N++] = (uint8_t)(V & 0xFFu);
        Out[N++] = (uint8_t)(V >> 8u);
      }
    }
  }
  for (Pl = 0u; Pl < Planes; Pl++) {
    for (Row = 0u; Row < Ch; Row++) {
      const uint8_t *P = F->Chroma + (size_t)Row * F->Stride;

      for (S = 0u; S < Cw; S++) {
        if (Bps == 1u) {
          Out[N++] = P[(size_t)S * 2u + Pl];
        } else {
          uint16_t V = (F->Layout == VDC_LAYOUT_P010) ? VdcP010Sample (P, 2u * S + Pl)
                                                      : VdcRk10Sample (P, 2u * S + Pl);

          Out[N++] = (uint8_t)(V & 0xFFu);
          Out[N++] = (uint8_t)(V >> 8u);
        }
      }
    }
  }
  return N;
}

/* ---- 一段的运行状态 ---------------------------------------------------------------------------------------------- */

#define VCR_MAX_SUBS      64u          /* 一段最多几个子段 */
#define VCR_MAX_SURFACES  32u          /* 一个子段最多几层 */
#define VCR_FAIL_LINES    8u           /* 逐帧 FAIL 行最多写几行，其余计数 */
#define VCR_NO_DECODE     0xFFFFFFFFu  /* 表面里还没有解进帧 */

typedef struct {
  const VCR_BACKEND *B;
  const VDC_EXPECT  *Expect;
  const char        *Name;
  const char        *SaveDir;
  uint32_t           Codec;
  VDC_HASH           Hash;
  VDC_VERDICT        Verdict;
  uint32_t           FirstBad;          /* 第一处失败的输出序号 */
  char               Why[640];          /* 第一处失败的原因 */
  uint32_t           Stop;              /* 1 = 这一段停下，余下的帧不提交 */
  uint32_t           StopResult;        /* 停下时的结论 */
  uint32_t           Opens;
  uint32_t           Submits;
  uint32_t           Views;
  uint32_t           FailLines;
  uint32_t           FailMore;
  uint32_t           Decode;            /* 下一次提交的解码序号 */
  uint32_t           Saved;             /* 已存过错帧 */
  uint32_t           Subs;              /* 已 Open 的子段数 */
  VDC_RECT           LastCrop;          /* 最后一次读回的裁剪矩形 */
  uint32_t           CropChanges;       /* 相邻两次读回的裁剪尺寸不同的次数 */
  uint32_t           SurfDecode[VCR_MAX_SUBS][VCR_MAX_SURFACES];
  uint32_t           SurfWidth[VCR_MAX_SUBS][VCR_MAX_SURFACES];
  uint32_t           SurfHeight[VCR_MAX_SUBS][VCR_MAX_SURFACES];
} VCR_RUN;

/* 写一行（经后端的 Line）。 */
static inline void
VcrLinef (VCR_RUN *R, uint32_t Kind, const char *Name, const char *Fmt, ...)
{
  char    Text[1024];
  va_list Ap;

  va_start (Ap, Fmt);
  vsnprintf (Text, sizeof (Text), Fmt, Ap);
  va_end (Ap);
  if (R->B->Line != NULL) {
    R->B->Line (R->B->Ctx, Kind, Name, Text);
  }
}

/* 一项失败记进这一段的结论：只在第一处写原因。 */
static inline void
VcrFail (VCR_RUN *R, uint32_t OutIndex, const char *Why)
{
  if (R->FirstBad == VDC_NO_INDEX) {
    R->FirstBad = OutIndex;
    snprintf (R->Why, sizeof (R->Why), "%s", (Why != NULL) ? Why : "the frame failed");
  }
}

/* 这一段停下：Result 是 VCF_UNSUPPORTED（写 SKIP 行）或其余（写 FAIL 行）；原因只留第一处。 */
static inline void
VcrStop (VCR_RUN *R, uint32_t Result, const char *TestName, const char *Fmt, ...)
{
  char    Text[640];
  va_list Ap;

  va_start (Ap, Fmt);
  vsnprintf (Text, sizeof (Text), Fmt, Ap);
  va_end (Ap);
  if (R->Stop != 0u) {
    return;
  }
  R->Stop = 1u;
  R->StopResult = Result;
  snprintf (R->Why, sizeof (R->Why), "%s", Text);
  VcrLinef (R, (Result == VCF_UNSUPPORTED) ? VCR_LINE_SKIP : VCR_LINE_FAIL, TestName, "%s", Text);
}

/* 一个子段建对象。Sub->Sub 须是下一个子段号。 */
static inline int
VcrOpen (VCR_RUN *R, const VCR_SUB *Sub)
{
  char     Why[512];
  char     Test[160];
  uint32_t Rc;
  uint32_t S;

  snprintf (Test, sizeof (Test), "%s-init", R->Name);
  if ((Sub->Sub >= VCR_MAX_SUBS) || (Sub->Surfaces > VCR_MAX_SURFACES)) {
    VcrStop (R, VCF_ERROR, Test, "sub %u: the runner holds %u sub-segment(s) of at most %u surface(s), this one asks "
             "for %u", (unsigned)Sub->Sub, (unsigned)VCR_MAX_SUBS, (unsigned)VCR_MAX_SURFACES,
             (unsigned)Sub->Surfaces);
    return 0;
  }
  for (S = 0u; S < VCR_MAX_SURFACES; S++) {
    R->SurfDecode[Sub->Sub][S] = VCR_NO_DECODE;
    R->SurfWidth[Sub->Sub][S] = 0u;
    R->SurfHeight[Sub->Sub][S] = 0u;
  }
  Why[0] = '\0';
  R->Opens++;
  Rc = R->B->Open (R->B->Ctx, Sub, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    VcrStop (R, (Rc == VCF_UNSUPPORTED) ? VCF_UNSUPPORTED : VCF_ERROR, Test, "sub %u: %s", (unsigned)Sub->Sub, Why);
    return 0;
  }
  R->Subs = Sub->Sub + 1u;
  return 1;
}

/* 一次提交；成功后记下这个表面里是哪一帧与它的尺寸。 */
static inline int
VcrSubmit (VCR_RUN *R, const VCR_SUBMIT *S, uint32_t Width, uint32_t Height)
{
  char     Why[512];
  char     Test[160];
  uint32_t Rc;

  if ((S->Sub >= R->Subs) || (S->Surface >= VCR_MAX_SURFACES)) {
    snprintf (Test, sizeof (Test), "%s-%u", R->Name, (unsigned)S->Decode);
    VcrStop (R, VCF_ERROR, Test, "frame %u: surface %u of sub %u is outside the runner's table", (unsigned)S->Decode,
             (unsigned)S->Surface, (unsigned)S->Sub);
    return 0;
  }
  Why[0] = '\0';
  R->Submits++;
  Rc = R->B->Submit (R->B->Ctx, S, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    snprintf (Test, sizeof (Test), "%s-%u", R->Name, (unsigned)S->Decode);
    VcrStop (R, (Rc == VCF_UNSUPPORTED) ? VCF_UNSUPPORTED : VCF_ERROR, Test, "frame %u: %s", (unsigned)S->Decode, Why);
    return 0;
  }
  R->SurfDecode[S->Sub][S->Surface] = S->Decode;
  R->SurfWidth[S->Sub][S->Surface] = Width;
  R->SurfHeight[S->Sub][S->Surface] = Height;
  return 1;
}

/* 一帧没有算出摘要时仍按输出次序占一个序号（与直通方式相同）。 */
static inline void
VcrNoDigest (VCR_RUN *R)
{
  R->Verdict.OutputFrames++;
  if ((R->Expect != NULL) && (R->Expect->HasList != 0)) {
    R->Verdict.FramesMatch = 0;
    if (R->Verdict.FirstBad == VDC_NO_INDEX) {
      R->Verdict.FirstBad = R->Verdict.OutputFrames - 1u;
    }
  }
}

/* 第一个与清单不符的输出帧把送进 MD5 的字节写到 <目录>\<段名>-<输出序号>.yuv，写一行 INFO。 */
static inline void
VcrSave (VCR_RUN *R, const VDC_FRAME *C, uint32_t OutIndex)
{
  char     Path[600];
  size_t   N;
  uint8_t *Buf;
  FILE    *F = NULL;

  if ((R->SaveDir == NULL) || (R->SaveDir[0] == '\0') || (R->Saved != 0u)) {
    return;
  }
  R->Saved = 1u;
  snprintf (Path, sizeof (Path), "%s\\%s-%u.yuv", R->SaveDir, R->Name, (unsigned)OutIndex);
  N = VcrFrameBytes (C, NULL);
  Buf = (uint8_t *)malloc (N);
  if (Buf == NULL) {
    VcrLinef (R, VCR_LINE_INFO, R->Name, "save of output frame %u skipped: out of memory for %u bytes",
              (unsigned)OutIndex, (unsigned)N);
    return;
  }
  (void)VcrFrameBytes (C, Buf);
  if ((fopen_s (&F, Path, "wb") != 0) || (F == NULL)) {
    VcrLinef (R, VCR_LINE_INFO, R->Name, "save of output frame %u skipped: %s cannot be created", (unsigned)OutIndex,
              Path);
  } else {
    size_t W = fwrite (Buf, 1u, N, F);

    fclose (F);
    VcrLinef (R, VCR_LINE_INFO, R->Name, "output frame %u saved to %s (%u of %u bytes, I420%s)", (unsigned)OutIndex,
              Path, (unsigned)W, (unsigned)N, (C->Layout == VDC_LAYOUT_NV12) ? "" : ", 16-bit little-endian samples");
  }
  free (Buf);
}

/*
 * 一个输出帧：读回 Sub 子段的 Surface 层（循环认为里面是解码序号 Decode 的帧），按 Rect 裁剪、算 MD5、与清单
 * 对照。读回失败时这一段停下。不符时写一行 FAIL（前 VCR_FAIL_LINES 行，其余计数），给了 -save 时存第一张。
 */
static inline void
VcrEmit (VCR_RUN *R, uint32_t Sub, uint32_t Surface, uint32_t Decode, const VDC_RECT *Rect)
{
  uint32_t  OutIndex = R->Verdict.OutputFrames;
  VDC_FRAME F;
  VDC_FRAME C;
  uint8_t   Digest[VPA_MD5_DIGEST_BYTES];
  char      Hex[VPA_MD5_HEX_BYTES];
  char      Why[512];
  char      Test[160];
  uint32_t  Rc;
  int       Ok = 1;

  snprintf (Test, sizeof (Test), "%s-%u", R->Name, (unsigned)OutIndex);
  memset (&F, 0, sizeof (F));
  Why[0] = '\0';
  R->Views++;
  Rc = R->B->View (R->B->Ctx, Sub, Surface, Decode, &F, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    VcrNoDigest (R);
    VcrStop (R, (Rc == VCF_UNSUPPORTED) ? VCF_UNSUPPORTED : VCF_ERROR, Test, "frame %u: %s", (unsigned)Decode, Why);
    return;
  }
  if ((Rect->Width == 0u) || (Rect->Height == 0u) || (Rect->Left + Rect->Width > F.Width) ||
      (Rect->Top + Rect->Height > F.Height)) {
    VcrNoDigest (R);
    VcrStop (R, VCF_ERROR, Test, "frame %u: the crop %u,%u %ux%u does not fit the %ux%u surface %u of sub %u",
             (unsigned)Decode, (unsigned)Rect->Left, (unsigned)Rect->Top, (unsigned)Rect->Width,
             (unsigned)Rect->Height, (unsigned)F.Width, (unsigned)F.Height, (unsigned)Surface, (unsigned)Sub);
    return;
  }
  if ((R->Views > 1u) && ((R->LastCrop.Width != Rect->Width) || (R->LastCrop.Height != Rect->Height))) {
    R->CropChanges++;
  }
  R->LastCrop = *Rect;
  VdcFrameCrop (&F, Rect, &C);
  VdcHashFrame (&R->Hash, &C, Digest);
  VpaMd5Hex (Digest, Hex);
  if ((R->Expect != NULL) && (R->Expect->HasList != 0)) {
    if (OutIndex >= R->Expect->Count) {
      snprintf (Why, sizeof (Why), "output frame %u has md5 %s, the list holds %u line(s)", (unsigned)OutIndex, Hex,
                (unsigned)R->Expect->Count);
      Ok = 0;
    } else if (strcmp (Hex, R->Expect->Entries[OutIndex].Hex) != 0) {
      snprintf (Why, sizeof (Why), "output md5 %s differs from the expected %s", Hex,
                R->Expect->Entries[OutIndex].Hex);
      Ok = 0;
    }
  }
  VdcVerdictFrame (&R->Verdict, R->Expect, Digest);
  if ((R->Verdict.FirstBad == OutIndex) && (R->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
    VcrLinef (R, VCR_LINE_INFO, R->Name, "conf: output frame %u equals expected frame %u", (unsigned)OutIndex,
              (unsigned)R->Verdict.FirstBadInWhole);
  }
  if (Ok == 0) {
    if (R->FailLines < VCR_FAIL_LINES) {
      R->FailLines++;
      VcrLinef (R, VCR_LINE_FAIL, Test, "%s (decode %u, surface %u of sub %u)", Why, (unsigned)Decode,
                (unsigned)Surface, (unsigned)Sub);
    } else {
      R->FailMore++;
    }
    VcrSave (R, &C, OutIndex);
    VcrFail (R, OutIndex, Why);
  }
}

/* 左上角起、宽高为 W × H 的裁剪矩形（VP9、AV1）。 */
static inline VDC_RECT
VcrRectTopLeft (uint32_t Width, uint32_t Height)
{
  VDC_RECT Rc;

  Rc.Left = 0u;
  Rc.Top = 0u;
  Rc.Width = Width;
  Rc.Height = Height;
  return Rc;
}

/* 尺寸按 2 向上取整。 */
static inline uint32_t
VcrEven (uint32_t V)
{
  return (V + 1u) & ~1u;
}

/* ---- VP9 一支 ---------------------------------------------------------------------------------------------------- */

/*
 * 照直通方式的 Vpd9FileFrameTest：跨帧状态 VPP9_STATE 放在这里；一个子段，按全段最大尺寸（VCF_COMMON 的
 * Width、Height 对 VP9 就是全段最大值）建 VPP9_MAX_SURFACES 层；显示帧在提交之后按自己的宽高读回，隐藏帧
 * 只提交，show_existing_frame 不提交、读回所指参考槽的表面。
 */
static inline void
VcrRunVp9 (VCR_RUN *R, const VCF_VP9_SEG *S)
{
  VCR_SUB     Sub;
  VPP9_STATE  St;
  char        Why[512];
  char        Test[160];
  uint32_t    F;
  uint32_t    MaxBytes = 0u;
  uint32_t    Submitted = 0u;

  memset (&Sub, 0, sizeof (Sub));
  if (VcrPickProfile (VCF_CODEC_VP9, S->Profile, S->C.BitDepth, 1u, &Sub.Profile, Why, sizeof (Why)) != VCF_PASS) {
    snprintf (Test, sizeof (Test), "%s-init", R->Name);
    VcrStop (R, VCF_UNSUPPORTED, Test, "%s", Why);
    return;
  }
  for (F = 0u; F < S->C.FrameCount; F++) {
    if (S->Frames[F].ShowExisting == 0u) {
      Submitted++;
      if (S->Frames[F].Bytes > MaxBytes) {
        MaxBytes = S->Frames[F].Bytes;
      }
    }
  }
  Sub.Codec = VCF_CODEC_VP9;
  Sub.Sub = 0u;
  Sub.BitDepth = S->C.BitDepth;
  Sub.Width = VcrEven (S->C.Width);
  Sub.Height = VcrEven (S->C.Height);
  Sub.Surfaces = VPP9_MAX_SURFACES;
  Sub.MaxStreamBytes = MaxBytes;
  Sub.FirstDecode = 0u;
  Sub.LastDecode = (Submitted > 0u) ? Submitted - 1u : 0u;
  if (VcrOpen (R, &Sub) == 0) {
    return;
  }

  Vpp9StateInit (&St);
  for (F = 0u; (F < S->C.FrameCount) && (R->Stop == 0u); F++) {
    const VDV_VP9_FRAME *Vf = &S->Frames[F];
    VPP9_HEADER          H;
    int                  Rc;

    snprintf (Test, sizeof (Test), "%s-%u", R->Name, (unsigned)F);
    memset (&H, 0, sizeof (H));
    Rc = Vpp9ParseHeader (Vf->Data, Vf->Bytes, &St.Slots, &H);
    if (Rc != VPP9_OK) {
      VcrStop (R, VCF_ERROR, Test, "frame %u: the uncompressed header could not be parsed: %s = %u (error %d)",
               (unsigned)R->Decode, (H.ErrField != NULL) ? H.ErrField : "?", (unsigned)H.ErrValue, Rc);
      break;
    }
    if (Vf->ShowExisting != 0u) {
      uint32_t Ref = H.ShowExistingRef;
      uint32_t Surf;
      VDC_RECT Rect;

      if ((Ref >= 8u) || (St.SlotSurface[Ref] == VPP9_NO_SURFACE) ||
          (R->SurfDecode[0][St.SlotSurface[Ref]] == VCR_NO_DECODE)) {
        VcrStop (R, VCF_ERROR, Test, "show_existing_frame refers to slot %u, which holds no surface", (unsigned)Ref);
        break;
      }
      Surf = St.SlotSurface[Ref];
      Rect = VcrRectTopLeft (St.Slots.Width[Ref], St.Slots.Height[Ref]);
      VcrEmit (R, 0u, Surf, R->SurfDecode[0][Surf], &Rect);
      continue;
    }
    {
      VPP9_DXVA  Dx;
      VCR_SUBMIT Sm;
      uint32_t   Surf;

      if (Vpp9FrameBuild (&H, Vf->Bytes, &St, &Dx) != VPP9_OK) {
        VcrStop (R, VCF_ERROR, Test, "frame %u: the DXVA structures could not be filled (Vpp9FrameBuild)",
                 (unsigned)R->Decode);
        break;
      }
      Surf = (uint32_t)Dx.Pic.CurrPic.Index7Bits;
      memset (&Sm, 0, sizeof (Sm));
      Sm.Codec = VCF_CODEC_VP9;
      Sm.Sub = 0u;
      Sm.Decode = R->Decode;
      Sm.Surface = Surf;
      Sm.Pic = &Dx.Pic;
      Sm.PicBytes = (uint32_t)sizeof (Dx.Pic);
      Sm.Slices = &Dx.Slice;
      Sm.SliceBytes = (uint32_t)sizeof (Dx.Slice);
      Sm.Data = Vf->Data;
      Sm.DataBytes = Vf->Bytes;
      if (VcrSubmit (R, &Sm, H.Width, H.Height) == 0) {
        break;
      }
      R->Decode++;
      if (Vf->ShowFrame != 0u) {
        VDC_RECT Rect = VcrRectTopLeft (H.Width, H.Height);

        VcrEmit (R, 0u, Surf, Sm.Decode, &Rect);
      }
    }
  }
}

/* ---- AV1 一支 ---------------------------------------------------------------------------------------------------- */

/* 一个子段的预走：最大宽高、最长一帧、位深、提交帧数与显示帧数（同 Vpda1MaxPass，它不在纯逻辑段里）。 */
typedef struct {
  uint32_t MaxWidth;
  uint32_t MaxHeight;
  uint32_t MaxStream;
  uint32_t BitDepth;
  uint32_t Frames;
  uint32_t Display;
} VCR_AV1_MAX;

static int
VcrAv1MaxVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VCR_AV1_MAX *M = (VCR_AV1_MAX *)Ctx;

  if (Item->BitDepth != 0u) {
    if (M->BitDepth == 0u) {
      M->BitDepth = Item->BitDepth;
    } else if (M->BitDepth != Item->BitDepth) {
      snprintf (Why, Cap, "the segment mixes %u-bit and %u-bit frames", (unsigned)M->BitDepth,
                (unsigned)Item->BitDepth);
      return 0;
    }
  }
  if (Item->Dx.Submit != 0u) {
    if (Item->Dx.Pic.width > M->MaxWidth) {
      M->MaxWidth = Item->Dx.Pic.width;
    }
    if (Item->Dx.Pic.height > M->MaxHeight) {
      M->MaxHeight = Item->Dx.Pic.height;
    }
    if (Item->StreamBytes > M->MaxStream) {
      M->MaxStream = Item->StreamBytes;
    }
    M->Frames++;
  }
  if (Item->Display != 0u) {
    M->Display++;
  }
  return 1;
}

typedef struct {
  VCR_RUN  *R;
  uint32_t  Sub;
  uint32_t  Surfaces;
  char      Bad[512];   /* 预走里位深混用时 VcrAv1MaxVisit 回 0：Vpda1Walk 照样回 1，原因留在这里 */
} VCR_AV1_CTX;

/* 照直通方式 VpAv1FileFrameTest：提交帧交给后端，显示的提交帧按自己的宽高读回；show_existing_frame 不提交，
   读回所指的表面（宽高取那个表面最近一次解进的帧）。 */
static int
VcrAv1Visit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VCR_AV1_CTX *C = (VCR_AV1_CTX *)Ctx;
  VCR_RUN     *R = C->R;
  uint32_t     Surf = Item->Dx.Surface;
  char         Test[160];

  (void)Why;
  (void)Cap;
  if (R->Stop != 0u) {
    return 0;
  }
  snprintf (Test, sizeof (Test), "%s-%u", R->Name, (unsigned)R->Decode);
  if ((Surf >= C->Surfaces) || (Surf >= VCR_MAX_SURFACES)) {
    VcrStop (R, VCF_ERROR, Test, "frame %u: surface %u is outside the %u-layer texture", (unsigned)R->Decode,
             (unsigned)Surf, (unsigned)C->Surfaces);
    return 0;
  }
  if (Item->Dx.Submit != 0u) {
    VCR_SUBMIT Sm;

    memset (&Sm, 0, sizeof (Sm));
    Sm.Codec = VCF_CODEC_AV1;
    Sm.Sub = C->Sub;
    Sm.Decode = R->Decode;
    Sm.Surface = Surf;
    Sm.Pic = &Item->Dx.Pic;
    Sm.PicBytes = (uint32_t)sizeof (Item->Dx.Pic);
    Sm.Slices = Item->Dx.Tile;
    Sm.SliceBytes = (uint32_t)(Item->Dx.TileCount * sizeof (Item->Dx.Tile[0]));
    Sm.Data = Item->Stream;
    Sm.DataBytes = Item->StreamBytes;
    if (VcrSubmit (R, &Sm, Item->Dx.Pic.width, Item->Dx.Pic.height) == 0) {
      return 0;
    }
    R->Decode++;
    if (Item->Display != 0u) {
      VDC_RECT Rect = VcrRectTopLeft (Item->Dx.Pic.width, Item->Dx.Pic.height);

      VcrEmit (R, C->Sub, Surf, Sm.Decode, &Rect);
    }
  } else if (Item->Display != 0u) {
    VDC_RECT Rect;

    if (R->SurfDecode[C->Sub][Surf] == VCR_NO_DECODE) {
      VcrStop (R, VCF_ERROR, Test, "show_existing_frame points at surface %u, which holds no decoded frame yet",
               (unsigned)Surf);
      return 0;
    }
    Rect = VcrRectTopLeft (R->SurfWidth[C->Sub][Surf], R->SurfHeight[C->Sub][Surf]);
    VcrEmit (R, C->Sub, Surf, R->SurfDecode[C->Sub][Surf], &Rect);
  }
  return (R->Stop == 0u) ? 1 : 0;
}

/*
 * 照直通方式 RunAv1File：位深在序列之间变化时按子段走，每个子段一个 VPDA1_SEG 视图（时间单元表的一段，
 * 提交帧与输出帧接着前面的子段编号）；解码尺寸取子段内提交帧的最大 width、height（Vpda1MaxPass 的取法），
 * 层数 VPA_SURFACE_POOL。
 */
static inline void
VcrRunAv1 (VCR_RUN *R, const VCF_AV1_SEG *S)
{
  uint32_t Sub;
  uint32_t Base = 0u;
  uint32_t Shown = 0u;
  char     Why[640];
  char     Test[160];

  snprintf (Test, sizeof (Test), "%s-init", R->Name);
  for (Sub = 0u; (Sub < S->SubCount) && (R->Stop == 0u); Sub++) {
    VPDA1_SEG   V;
    VCR_AV1_MAX M;
    VCR_SUB     Sb;
    VCR_AV1_CTX C;

    memset (&V, 0, sizeof (V));
    V.Name = S->C.Name;
    V.Width = S->C.Width;
    V.Height = S->C.Height;
    V.BitDepth = S->SubBitDepth[Sub];
    V.FrameCount = S->SubStart[Sub + 1u] - S->SubStart[Sub];
    V.DisplayCount = S->SubDisplay[Sub];
    V.Ivf = S->C.Data;
    V.IvfBytes = S->C.Bytes;
    V.Units = S->Units;
    V.UnitFirst = S->SubStart[Sub];
    V.UnitCount = V.FrameCount;
    V.UnitKind = S->UnitKind;
    V.IndexBase = Base;
    V.DisplayBase = Shown;

    memset (&M, 0, sizeof (M));
    Why[0] = '\0';
    if ((Vpda1Walk (&V, VcrAv1MaxVisit, &M, Why, sizeof (Why)) == 0) || (Why[0] != '\0')) {
      VcrStop (R, VCF_ERROR, Test, "sub %u: %s", (unsigned)Sub, Why);
      break;
    }
    if ((M.Frames == 0u) || (M.MaxWidth == 0u) || (M.MaxHeight == 0u) || (M.MaxStream == 0u)) {
      VcrStop (R, VCF_ERROR, Test, "sub %u: the segment has %u submitted frame(s), %ux%u, %u stream byte(s)",
               (unsigned)Sub, (unsigned)M.Frames, (unsigned)M.MaxWidth, (unsigned)M.MaxHeight,
               (unsigned)M.MaxStream);
      break;
    }
    if ((M.Display != V.DisplayCount) || (M.BitDepth != V.BitDepth)) {
      VcrStop (R, VCF_ERROR, Test, "sub %u: the walk gives %u display frame(s) at %u bits, the segment table says %u "
               "at %u bits", (unsigned)Sub, (unsigned)M.Display, (unsigned)M.BitDepth, (unsigned)V.DisplayCount,
               (unsigned)V.BitDepth);
      break;
    }

    memset (&Sb, 0, sizeof (Sb));
    if (VcrPickProfile (VCF_CODEC_AV1, 0u, M.BitDepth, 1u, &Sb.Profile, Why, sizeof (Why)) != VCF_PASS) {
      VcrStop (R, VCF_UNSUPPORTED, Test, "sub %u: %s", (unsigned)Sub, Why);
      break;
    }
    Sb.Codec = VCF_CODEC_AV1;
    Sb.Sub = Sub;
    Sb.BitDepth = M.BitDepth;
    Sb.Width = VcrEven (M.MaxWidth);
    Sb.Height = VcrEven (M.MaxHeight);
    Sb.Surfaces = VPA_SURFACE_POOL;
    Sb.MaxStreamBytes = M.MaxStream;
    Sb.FirstDecode = R->Decode;
    Sb.LastDecode = R->Decode + M.Frames - 1u;
    if (VcrOpen (R, &Sb) == 0) {
      break;
    }

    memset (&C, 0, sizeof (C));
    C.R = R;
    C.Sub = Sub;
    C.Surfaces = Sb.Surfaces;
    Why[0] = '\0';
    if (Vpda1Walk (&V, VcrAv1Visit, &C, Why, sizeof (Why)) == 0) {
      VcrStop (R, VCF_ERROR, Test, "sub %u: %s", (unsigned)Sub, Why);
      break;
    }
    Base += S->SubFrames[Sub];
    Shown += S->SubDisplay[Sub];
  }
}

/* ---- H.264 一支 -------------------------------------------------------------------------------------------------- */

/* H.264 一个子段的表面数上限：与直通方式的 VPD_MAX_SURFACES 相同（H.264 的 DPB 上限）。 */
#define VCR_H264_MAX_SURFACES 16u

/* 一段 H.264 的表与缓冲（按段内图像数分配）。 */
typedef struct {
  uint32_t              *SlotSurface;   /* 每张解码序图像落在哪块表面 */
  uint32_t              *SlotSub;       /* 与哪个子段 */
  uint8_t               *SlotHave;      /* 1 = 提交成功 */
  uint8_t               *Held;          /* 尚未输出的图像占着的表面号 + 1，按子段内的解码序号编下标 */
  uint8_t               *Released;      /* 被 C.4.4 丢弃的输出单元已释放 */
  VPH_DPB               *Dpbs;          /* 每个子段的参考 DPB */
  VDC_RECT              *SubRects;      /* 每个子段的帧裁剪矩形 */
  VPH_SLICE             *Slices;
  DXVA_Slice_H264_Short *Short;
  uint8_t               *Rbsp;
  uint8_t               *StreamCpu;
  size_t                 StreamCap;
  uint32_t               NextOut;       /* 下一个要输出的位置（输出次序表的下标） */
  uint32_t               DecCount;      /* 已 Open 的子段数 */
} VCR_H264;

/* 一个输出单元的两张图都提交成功才算可以输出（场对的第二场还没解出来时等它）。 */
static inline void
VcrH264UpdateHave (VCF_H264_UNIT *U, const VCR_H264 *H)
{
  U->Have = ((H->SlotHave[U->First] != 0u) &&
             ((U->Second == VCF_NO_INDEX) || (H->SlotHave[U->Second] != 0u))) ? 1 : 0;
}

/* 被 C.4.4 丢弃的输出单元（IDR 的 no_output_of_prior_pics_flag 为 1）解完即释放表面：不读回、不占输出序号。 */
static inline void
VcrH264DropReady (VCR_RUN *R, VCF_H264_SEG *S, VCR_H264 *H, uint32_t HeldFirst)
{
  uint32_t U;

  for (U = 0u; (S->Dropped != NULL) && (U < S->UnitCount); U++) {
    VCF_H264_UNIT *Unit = &S->Units[U];

    if ((S->Dropped[U] == 0u) || (H->Released[U] != 0u) || (Unit->Have == 0)) {
      continue;
    }
    H->Released[U] = 1u;
    if (Unit->First >= HeldFirst) {
      H->Held[Unit->First - HeldFirst] = 0u;
    }
    if ((Unit->Second != VCF_NO_INDEX) && (Unit->Second >= HeldFirst)) {
      H->Held[Unit->Second - HeldFirst] = 0u;
    }
    VcrLinef (R, VCR_LINE_INFO, R->Name, "h264: output unit of decode index %u dropped (no_output_of_prior_pics_flag=1)",
              (unsigned)Unit->First);
  }
}

/* 输出次序轮到的输出单元逐个读回（建段的 Output 是附录 C.4 走出来的次序）；前面的单元还没解出来时停下等它。
   场对读回第二场解完之后的整帧，View 的解码序号写第二场的（表面里最后写进的那一张）。 */
static inline void
VcrH264EmitReady (VCR_RUN *R, VCF_H264_SEG *S, VCR_H264 *H, uint32_t HeldFirst)
{
  while ((H->NextOut < S->OutputUnits) && (R->Stop == 0u)) {
    VCF_H264_UNIT *U = &S->Units[S->Output[H->NextOut]];
    uint32_t       OutIndex = R->Verdict.OutputFrames;
    char           Why[512];
    char           Test[160];

    if (U->Have == 0) {
      break;
    }
    snprintf (Test, sizeof (Test), "%s-%u", R->Name, (unsigned)OutIndex);
    if ((H->SlotHave[U->First] == 0u) || (H->SlotSub[U->First] >= H->DecCount)) {
      snprintf (Why, sizeof (Why), "output frame %u is decode index %u, which has no surface: the frame was not "
                "submitted", (unsigned)OutIndex, (unsigned)U->First);
      VcrLinef (R, VCR_LINE_FAIL, Test, "%s", Why);
      VcrNoDigest (R);
      VcrFail (R, OutIndex, Why);
    } else if ((U->Second != VCF_NO_INDEX) && ((H->SlotHave[U->Second] == 0u) ||
                                               (H->SlotSurface[U->Second] != H->SlotSurface[U->First]))) {
      snprintf (Why, sizeof (Why), "output frame %u: the two fields of the pair (decode indices %u and %u) did not "
                "reach the same surface", (unsigned)OutIndex, (unsigned)U->First, (unsigned)U->Second);
      VcrLinef (R, VCR_LINE_FAIL, Test, "%s", Why);
      VcrNoDigest (R);
      VcrFail (R, OutIndex, Why);
    } else {
      uint32_t Last = (U->Second != VCF_NO_INDEX) ? U->Second : U->First;

      VcrEmit (R, H->SlotSub[U->First], H->SlotSurface[U->First], Last, &H->SubRects[H->SlotSub[U->First]]);
    }
    if (U->First >= HeldFirst) {
      H->Held[U->First - HeldFirst] = 0u;
      if ((U->Second != VCF_NO_INDEX) && (U->Second >= HeldFirst)) {
        H->Held[U->Second - HeldFirst] = 0u;
      }
    }
    H->NextOut++;
  }
}

/*
 * 照直通方式 RunH264File：每个子段按 SPS 的 PicWidthInMbs × 16 与 FrameHeightInMbs × 16 建一次，层数取子段帧数
 * 与 16 的小者；表面取"不在参考 DPB、也不被尚未输出的帧占着"的最小号（VcfH264PickSurface），场对的第二场写
 * 第一场的表面；逐帧准备 VcfH264Prepare（跳号的不存在帧经 VCF_H264_SURFACES 取号）；第二遍走读核对
 * （VCF_H264_CHECK）与直通方式相同；输出按建段的 Output、Units 与 Dropped。
 */
static inline void
VcrRunH264 (VCR_RUN *R, VCF_H264_SEG *S)
{
  VCR_H264          H;
  VCF_H264_CHECK    Chk;
  VCF_H264_SURFACES Surf;
  char              Why[640];
  char              Test[160];
  uint32_t          Count = S->C.FrameCount;
  uint32_t          Sub;
  uint32_t          Frame = 0u;
  uint32_t          HeldFirst = 0u;
  uint32_t          NonExist = 0u;
  uint32_t          Mixed = 0u;
  uint32_t          J;
  uint32_t          Rc;

  memset (&H, 0, sizeof (H));
  memset (&Chk, 0, sizeof (Chk));
  snprintf (Test, sizeof (Test), "%s-init", R->Name);
  H.SlotSurface = (uint32_t *)calloc (Count + 1u, sizeof (uint32_t));
  H.SlotSub     = (uint32_t *)calloc (Count + 1u, sizeof (uint32_t));
  H.SlotHave    = (uint8_t *)calloc (Count + 1u, 1u);
  H.Held        = (uint8_t *)calloc (Count + 1u, 1u);
  H.Released    = (uint8_t *)calloc (S->UnitCount + 1u, 1u);
  H.Dpbs        = (VPH_DPB *)calloc (S->C.SubSegments, sizeof (VPH_DPB));
  H.SubRects    = (VDC_RECT *)calloc (S->C.SubSegments, sizeof (VDC_RECT));
  H.Slices      = (VPH_SLICE *)calloc (VPH_MAX_SLICES, sizeof (VPH_SLICE));
  H.Short       = (DXVA_Slice_H264_Short *)calloc (VPH_MAX_SLICES, sizeof (DXVA_Slice_H264_Short));
  H.Rbsp        = (uint8_t *)malloc (S->C.Bytes + 1u);
  if ((H.SlotSurface == NULL) || (H.SlotSub == NULL) || (H.SlotHave == NULL) || (H.Held == NULL) ||
      (H.Released == NULL) || (H.Dpbs == NULL) || (H.SubRects == NULL) || (H.Slices == NULL) || (H.Short == NULL) ||
      (H.Rbsp == NULL)) {
    VcrStop (R, VCF_ERROR, Test, "malloc failed for the frame, surface and output tables of %u picture(s)",
             (unsigned)Count);
    goto Done;
  }
  if (VcfH264CheckStart (&Chk, S) != VCF_PASS) {
    VcrStop (R, VCF_ERROR, Test, "malloc(%u) failed for the surface numbers of the second output pass",
             (unsigned)(S->UnitCount * sizeof (uint32_t)));
    goto Done;
  }
  for (J = 0u; J < S->UnitCount; J++) {
    if (S->Units[J].LoneField != 0) {
      VcrLinef (R, VCR_LINE_INFO, R->Name, "h264: decode index %u is a field picture (field_pic_flag=1) with no "
                "complementary field of the same frame_num and PPS next in decoding order; it is output as one frame",
                (unsigned)S->Units[J].First);
    }
  }

  for (Sub = 0u; (Sub < S->C.SubSegments) && (R->Stop == 0u); Sub++) {
    const VPH_SPS *Sps = (const VPH_SPS *)S->Pic[S->SubStart[Sub]].Pic.Sps;
    uint32_t       First = S->SubStart[Sub];
    uint32_t       Last = (Sub + 1u < S->C.SubSegments) ? S->SubStart[Sub + 1u] : Count;
    uint32_t       SurfaceCount = Last - First;
    uint32_t       MaxStream = 0u;
    VCR_SUB        Sb;

    VdcCropRectH264 (Sps->Width, Sps->Height, Sps->CropUnitX, Sps->CropUnitY, Sps->FrameCropLeftOffset,
                     Sps->FrameCropTopOffset, &H.SubRects[Sub]);
    for (Frame = First; Frame < Last; Frame++) {
      uint32_t Total = 0u;

      for (J = 0u; J < S->Pic[Frame].Pic.SliceCount; J++) {
        Total += (uint32_t)S->Pic[Frame].Pic.Slices[J].Bytes;
      }
      if (Total > MaxStream) {
        MaxStream = Total;
      }
    }
    H.StreamCap = ((size_t)MaxStream + 64u + 15u) & ~(size_t)15u;
    free (H.StreamCpu);
    H.StreamCpu = (uint8_t *)calloc (1u, H.StreamCap);
    if (H.StreamCpu == NULL) {
      VcrStop (R, VCF_ERROR, Test, "calloc(%u) failed for the stream block of sub-segment %u", (unsigned)H.StreamCap,
               (unsigned)Sub);
      break;
    }
    if (SurfaceCount > VCR_H264_MAX_SURFACES) {
      SurfaceCount = VCR_H264_MAX_SURFACES;
    }
    memset (&Sb, 0, sizeof (Sb));
    if (VcrPickProfile (VCF_CODEC_H264, Sps->ProfileIdc, 8u + Sps->BitDepthLumaMinus8, Sps->ChromaFormatIdc,
                        &Sb.Profile, Why, sizeof (Why)) != VCF_PASS) {
      VcrStop (R, VCF_UNSUPPORTED, Test, "sub %u: %s", (unsigned)Sub, Why);
      break;
    }
    Sb.Codec = VCF_CODEC_H264;
    Sb.Sub = Sub;
    Sb.BitDepth = 8u + Sps->BitDepthLumaMinus8;
    Sb.Width = Sps->PicWidthInMbs * 16u;
    Sb.Height = Sps->FrameHeightInMbs * 16u;
    Sb.Surfaces = SurfaceCount;
    Sb.MaxStreamBytes = (uint32_t)H.StreamCap;
    Sb.FirstDecode = First;
    Sb.LastDecode = (Last > First) ? Last - 1u : First;
    if (VcrOpen (R, &Sb) == 0) {
      break;
    }
    H.DecCount = Sub + 1u;
    HeldFirst = First;
    VphDpbInit (&H.Dpbs[Sub]);
    VcfH264CheckDpb (&Chk, Sps);
    memset (H.Held, 0, Count + 1u);
    memset (&Surf, 0, sizeof (Surf));
    Surf.SurfaceCount = SurfaceCount;
    Surf.Check = (Chk.Active != 0) ? &Chk : NULL;

    for (Frame = First; (Frame < Last) && (R->Stop == 0u); Frame++) {
      const VCS_PICTURE *Pic = &S->Pic[Frame].Pic;
      VCF_H264_UNIT     *U = &S->Units[S->UnitOf[Frame]];
      VCF_H264_PREP      Prep;
      VCR_SUBMIT         Sm;
      char               FrameTest[160];
      char               CheckWhy[640];
      uint32_t           Surface = 0u;
      int                Second = (U->Second == Frame) ? 1 : 0;

      snprintf (FrameTest, sizeof (FrameTest), "%s-%u", R->Name, (unsigned)Frame);
      if (Second != 0) {
        Surface = U->Surface;   /* 场对的第二场写进第一场那块表面 */
      } else if (VcfH264PickSurface (&H.Dpbs[Sub], H.Held, First, Last, Frame, SurfaceCount, &Surface, Why,
                                     sizeof (Why)) == 0) {
        VcrStop (R, VCF_ERROR, FrameTest, "frame %u: %s", (unsigned)Frame, Why);
        break;
      }
      Surf.SurfaceCount = SurfaceCount;
      Rc = VcfH264CheckBegin (&Chk, S, Frame, &H.Dpbs[Sub], CheckWhy, sizeof (CheckWhy));
      if (Rc != VCF_PASS) {
        VcrStop (R, VCF_ERROR, FrameTest, "%s", CheckWhy);
        break;
      }
      Rc = VcfH264Prepare (S, Frame, &H.Dpbs[Sub], Surface, H.Slices, H.Short, H.Rbsp, S->C.Bytes + 1u,
                           H.StreamCpu, H.StreamCap, &Prep, &Surf, Why, sizeof (Why));
      if (Rc != VCF_PASS) {
        /* Why 由 VcfH264Prepare 写好，以 "frame <解码序号>:" 开头，与 -scan 与直通方式逐字相同 */
        VcrStop (R, Rc, FrameTest, "%s", Why);
        break;
      }
      if (Second == 0) {
        U->Surface = Surface;
      }
      Rc = VcfH264CheckPicture (&Chk, S, Frame, Surface, Surf.NewCount, &Prep.Info, &H.Dpbs[Sub], CheckWhy,
                                sizeof (CheckWhy));
      if (Rc != VCF_PASS) {
        VcrStop (R, VCF_ERROR, FrameTest, "%s", CheckWhy);
        break;
      }
      NonExist += Surf.NewCount;
      Mixed += Prep.Info.MixedCount;

      memset (&Sm, 0, sizeof (Sm));
      Sm.Codec = VCF_CODEC_H264;
      Sm.Sub = Sub;
      Sm.Decode = Frame;
      Sm.Surface = Surface;
      Sm.Pic = &Prep.Params;
      Sm.PicBytes = (uint32_t)sizeof (Prep.Params);
      Sm.Qm = &Prep.Qm;
      Sm.QmBytes = (uint32_t)sizeof (Prep.Qm);
      Sm.Slices = H.Short;
      Sm.SliceBytes = (uint32_t)(Prep.SliceCount * sizeof (H.Short[0]));
      Sm.Data = H.StreamCpu;
      Sm.DataBytes = Prep.PackedBytes;
      Sm.MbCount = (Sps->PicWidthInMbs * Sps->FrameHeightInMbs) >> ((Pic->FieldPicFlag != 0u) ? 1u : 0u);
      if (VcrSubmit (R, &Sm, Sb.Width, Sb.Height) == 0) {
        break;
      }
      H.SlotSurface[Frame] = Surface;
      H.SlotSub[Frame] = Sub;
      H.SlotHave[Frame] = 1u;
      H.Held[Frame - First] = (uint8_t)(Surface + 1u);
      VcrH264UpdateHave (U, &H);
      VcrH264DropReady (R, S, &H, First);
      VcrH264EmitReady (R, S, &H, First);
    }
    if (R->Stop == 0u) {
      char CheckWhy[640];

      Rc = VcfH264CheckFlush (&Chk, S, (Last > 0u) ? (Last - 1u) : 0u, (Sub + 1u == S->C.SubSegments) ? 1u : 0u,
                              CheckWhy, sizeof (CheckWhy));
      if (Rc != VCF_PASS) {
        VcrStop (R, VCF_ERROR, Test, "%s", CheckWhy);
        break;
      }
    }
  }
  if (R->Stop == 0u) {
    VcrH264EmitReady (R, S, &H, HeldFirst);
  } else if (Count > 0u) {
    VcrLinef (R, VCR_LINE_INFO, R->Name, "h264: the segment was stopped at decode index %u; the remaining frame(s) "
              "were not submitted", (unsigned)((Frame < Count) ? Frame : Count - 1u));
  }
  if (NonExist != 0u) {
    VcrLinef (R, VCR_LINE_INFO, R->Name, "h264: %u non-existing frame(s) took a surface", (unsigned)NonExist);
  }
  if (Mixed != 0u) {
    VcrLinef (R, VCR_LINE_INFO, R->Name, "h264: %u frame(s) had one long-term and one short-term field",
              (unsigned)Mixed);
  }

Done:
  VcfH264CheckFree (&Chk);
  free (H.SlotSurface);
  free (H.SlotSub);
  free (H.SlotHave);
  free (H.Held);
  free (H.Released);
  free (H.Dpbs);
  free (H.SubRects);
  free (H.Slices);
  free (H.Short);
  free (H.Rbsp);
  free (H.StreamCpu);
}

/* ---- HEVC 一支 --------------------------------------------------------------------------------------------------- */

/* 一段 HEVC 的表与缓冲。 */
typedef struct {
  HPHE_DPB              *Dpb;          /* 每个子段的参考 DPB */
  HPHE_SURFACES         *Pool;         /* 每个子段的表面池 */
  VDC_RECT              *SubRects;     /* 每个子段的一致性窗口裁剪矩形 */
  uint32_t              *PicSurface;   /* 每张解码序图像的表面号 */
  uint32_t              *PicSub;
  uint8_t               *PicHave;
  uint8_t               *Held;         /* 1 = 这一张还占着表面 */
  HPHE_SLICE            *Slices;
  HPHE_NAL              *Nals;
  DXVA_Slice_HEVC_Short *Short;
  uint8_t               *Rbsp;
  uint8_t               *StreamCpu;
  size_t                 StreamCap;
  VCS_HEVC_OUTPUT       *State;
  VCS_HEVC_STEP         *Step;
  VCS_OUT_PIC           *Out;
  uint32_t               DecCount;
} VCR_HEVC;

/* 一张图像的表面在两件事都成立时才释放：不在本子段的参考 DPB 里、也不在输出过程的待输出表里（与直通方式的
   VpHevcFileRelease 相同）。 */
static inline void
VcrHevcRelease (VCR_HEVC *H, const VCF_HEVC_SEG *S, uint32_t Decode)
{
  uint32_t Sub;
  uint32_t I;

  if (H->Held[Decode] == 0u) {
    return;
  }
  Sub = H->PicSub[Decode];
  for (I = 0u; I < H->Dpb[Sub].Count; I++) {
    if ((H->Dpb[Sub].Pic[I].Valid != 0u) && (H->Dpb[Sub].Pic[I].Poc == S->Pic[Decode].Pic.Poc)) {
      return;
    }
  }
  for (I = 0u; I < H->State->PendingCount; I++) {
    if (H->State->Pending[I].Index == Decode) {
      return;
    }
  }
  HpheSurfaceRelease (&H->Pool[Sub], H->PicSurface[Decode]);
  H->Held[Decode] = 0u;
}

/* C.5.2 撞出的图像逐个读回；没有提交成功的图像仍占一个输出序号。 */
static inline void
VcrHevcEmit (VCR_RUN *R, VCR_HEVC *H, uint32_t Count, const uint32_t *Emit, uint32_t EmitCount)
{
  uint32_t I;

  for (I = 0u; (I < EmitCount) && (R->Stop == 0u); I++) {
    uint32_t Decode = Emit[I];
    uint32_t OutIndex = R->Verdict.OutputFrames;
    char     Why[512];
    char     Test[160];

    snprintf (Test, sizeof (Test), "%s-%u", R->Name, (unsigned)OutIndex);
    if ((Decode >= Count) || (H->PicHave[Decode] == 0u) || (H->PicSub[Decode] >= H->DecCount)) {
      snprintf (Why, sizeof (Why), "output frame %u is decode index %u, which has no surface: the frame was not "
                "submitted", (unsigned)OutIndex, (unsigned)Decode);
      VcrLinef (R, VCR_LINE_FAIL, Test, "%s", Why);
      VcrNoDigest (R);
      VcrFail (R, OutIndex, Why);
      continue;
    }
    VcrEmit (R, H->PicSub[Decode], H->PicSurface[Decode], Decode, &H->SubRects[H->PicSub[Decode]]);
  }
}

/*
 * 照直通方式 RunHevcFile：逐帧准备 VcfHevcPrepare（表面由子段的池分配，表面数 HPHE_SURFACE_POOL），跳过的
 * RASL 不提交、不占表面；当前图解完以短期参考进 DPB；C.5.2 的输出过程 VcsHevcOutputStep 每帧一步、段末
 * VcsHevcOutputFlush；表面的两个释放条件。子段按 SPS 的编码尺寸与位深 Open，旧子段的对象留到段末（撞出可以
 * 跨子段读旧子段的表面）。
 */
static inline void
VcrRunHevc (VCR_RUN *R, const VCF_HEVC_SEG *S)
{
  VCR_HEVC         H;
  VCS_HEVC_DPB_CFG Cfg;
  VCF_HEVC_PREP    Prep;
  char             Why[640];
  char             Test[160];
  uint32_t         Count = S->C.FrameCount;
  uint32_t         Sub;
  uint32_t         Frame = 0u;
  uint32_t         MaxStream = 0u;
  uint32_t         J;
  uint32_t         Rc;

  memset (&H, 0, sizeof (H));
  snprintf (Test, sizeof (Test), "%s-init", R->Name);
  for (Frame = 0u; Frame < Count; Frame++) {
    uint32_t Total = 0u;

    for (J = 0u; J < S->Pic[Frame].Pic.SliceCount; J++) {
      Total += (uint32_t)S->Pic[Frame].Pic.Slices[J].Bytes;
    }
    if (Total > MaxStream) {
      MaxStream = Total;
    }
  }
  H.StreamCap = (size_t)MaxStream + 64u;
  H.Dpb        = (HPHE_DPB *)calloc (S->C.SubSegments, sizeof (HPHE_DPB));
  H.Pool       = (HPHE_SURFACES *)calloc (S->C.SubSegments, sizeof (HPHE_SURFACES));
  H.SubRects   = (VDC_RECT *)calloc (S->C.SubSegments, sizeof (VDC_RECT));
  H.PicSurface = (uint32_t *)calloc (Count + 1u, sizeof (uint32_t));
  H.PicSub     = (uint32_t *)calloc (Count + 1u, sizeof (uint32_t));
  H.PicHave    = (uint8_t *)calloc (Count + 1u, 1u);
  H.Held       = (uint8_t *)calloc (Count + 1u, 1u);
  H.Slices     = (HPHE_SLICE *)calloc (HPHE_MAX_SLICES, sizeof (HPHE_SLICE));
  H.Nals       = (HPHE_NAL *)calloc (HPHE_MAX_SLICES, sizeof (HPHE_NAL));
  H.Short      = (DXVA_Slice_HEVC_Short *)calloc (HPHE_MAX_SLICES, sizeof (DXVA_Slice_HEVC_Short));
  H.Rbsp       = (uint8_t *)malloc (S->C.Bytes + 1u);
  H.StreamCpu  = (uint8_t *)calloc (1u, H.StreamCap);
  H.State      = (VCS_HEVC_OUTPUT *)malloc (sizeof (VCS_HEVC_OUTPUT));
  H.Step       = (VCS_HEVC_STEP *)malloc (sizeof (VCS_HEVC_STEP));
  H.Out        = (VCS_OUT_PIC *)calloc (Count + 1u, sizeof (VCS_OUT_PIC));
  if ((H.Dpb == NULL) || (H.Pool == NULL) || (H.SubRects == NULL) || (H.PicSurface == NULL) || (H.PicSub == NULL) ||
      (H.PicHave == NULL) || (H.Held == NULL) || (H.Slices == NULL) || (H.Nals == NULL) || (H.Short == NULL) ||
      (H.Rbsp == NULL) || (H.StreamCpu == NULL) || (H.State == NULL) || (H.Step == NULL) || (H.Out == NULL)) {
    VcrStop (R, VCF_ERROR, Test, "malloc failed for the slice, NAL, surface, stream and output tables of %u "
             "picture(s)", (unsigned)Count);
    goto Done;
  }
  VcfHevcOutputCfg ((const HPHE_SPS *)S->Pic[0].Pic.Sps, &Cfg);
  VcsHevcOutputInit (H.State, &Cfg);
  for (Frame = 0u; Frame < Count; Frame++) {
    VcsHevcOutFromPicture (&S->Pic[Frame].Pic, &H.Out[Frame]);
  }

  for (Sub = 0u; (Sub < S->C.SubSegments) && (R->Stop == 0u); Sub++) {
    const HPHE_SPS *Sps = (const HPHE_SPS *)S->Pic[S->SubStart[Sub]].Pic.Sps;
    uint32_t        First = S->SubStart[Sub];
    uint32_t        Last = (Sub + 1u < S->C.SubSegments) ? S->SubStart[Sub + 1u] : Count;
    uint32_t        BitDepth = 8u + Sps->BitDepthLumaMinus8;
    uint32_t        CtbLog2 = Sps->Log2MinLumaCbSizeMinus3 + 3u + Sps->Log2DiffMaxMinLumaCbSize;
    uint32_t        Ctb = 1u << CtbLog2;
    uint32_t        Ctbs = ((Sps->Width + Ctb - 1u) >> CtbLog2) * ((Sps->Height + Ctb - 1u) >> CtbLog2);
    VCR_SUB         Sb;

    VdcCropRectHevc (Sps->Width, Sps->Height, Sps->ChromaFormatIdc, Sps->SeparateColourPlaneFlag,
                     Sps->ConfWinLeftOffset, Sps->ConfWinRightOffset, Sps->ConfWinTopOffset,
                     Sps->ConfWinBottomOffset, &H.SubRects[Sub]);
    memset (&Sb, 0, sizeof (Sb));
    if (VcrPickProfile (VCF_CODEC_HEVC, S->ProfileIdc, BitDepth, Sps->ChromaFormatIdc, &Sb.Profile, Why,
                        sizeof (Why)) != VCF_PASS) {
      VcrStop (R, VCF_UNSUPPORTED, Test, "sub %u: %s", (unsigned)Sub, Why);
      break;
    }
    Sb.Codec = VCF_CODEC_HEVC;
    Sb.Sub = Sub;
    Sb.BitDepth = BitDepth;
    Sb.Width = VcrEven (Sps->Width);
    Sb.Height = VcrEven (Sps->Height);
    Sb.Surfaces = HPHE_SURFACE_POOL;
    Sb.MaxStreamBytes = (uint32_t)H.StreamCap;
    Sb.FirstDecode = First;
    Sb.LastDecode = (Last > First) ? Last - 1u : First;
    if (VcrOpen (R, &Sb) == 0) {
      break;
    }
    H.DecCount = Sub + 1u;
    memset (&H.Dpb[Sub], 0, sizeof (H.Dpb[Sub]));
    HpheSurfacesClear (&H.Pool[Sub]);

    for (Frame = First; (Frame < Last) && (R->Stop == 0u); Frame++) {
      const VCF_HEVC_PIC *P = &S->Pic[Frame];
      char                FrameTest[160];

      snprintf (FrameTest, sizeof (FrameTest), "%s-%u", R->Name, (unsigned)Frame);
      if (P->Skip != 0u) {
        VcrLinef (R, VCR_LINE_INFO, R->Name, "hevc: decode index %u is a RASL picture associated with an IRAP picture "
                  "that has NoRaslOutputFlag equal to 1; it is not decoded, not output and takes no surface",
                  (unsigned)Frame);
      } else {
        VCR_SUBMIT Sm;
        HPHE_ERR   HErr;

        Rc = VcfHevcPrepare (S, Frame, 0u, H.Nals, H.Slices, H.Rbsp, S->C.Bytes + 1u, &H.Dpb[Sub], &H.Pool[Sub],
                             H.Short, H.StreamCpu, H.StreamCap, &Prep, Why, sizeof (Why));
        if (Rc != VCF_PASS) {
          /* Why 由 VcfHevcPrepare 写好，以 "frame <解码序号>:" 开头，与 -scan 与直通方式逐字相同 */
          VcrStop (R, Rc, FrameTest, "%s", Why);
          break;
        }
        memset (&Sm, 0, sizeof (Sm));
        Sm.Codec = VCF_CODEC_HEVC;
        Sm.Sub = Sub;
        Sm.Decode = Frame;
        Sm.Surface = Prep.Surface;
        Sm.Pic = &Prep.Params;
        Sm.PicBytes = (uint32_t)sizeof (Prep.Params);
        Sm.Qm = (Prep.HaveQmatrix != 0u) ? &Prep.Qm : NULL;
        Sm.QmBytes = (Prep.HaveQmatrix != 0u) ? (uint32_t)sizeof (Prep.Qm) : 0u;
        Sm.Slices = H.Short;
        Sm.SliceBytes = (uint32_t)(Prep.SliceCount * sizeof (H.Short[0]));
        Sm.Data = H.StreamCpu;
        Sm.DataBytes = Prep.PackedBytes;
        Sm.MbCount = Ctbs;
        if (VcrSubmit (R, &Sm, Sb.Width, Sb.Height) == 0) {
          break;
        }
        H.PicSurface[Frame] = Prep.Surface;
        H.PicSub[Frame] = Sub;
        H.PicHave[Frame] = 1u;
        H.Held[Frame] = 1u;
        /* 当前图解完一律以短期参考进 DPB（8.1.3 第 4 步） */
        if (HpheDpbAdd (&H.Dpb[Sub], Prep.Surface, P->Pic.Poc, 0u, &HErr) != HPHE_OK) {
          VcrStop (R, VCF_ERROR, FrameTest, "frame %u: the reference list already holds %u picture(s) (%s=%u)",
                   (unsigned)Frame, (unsigned)H.Dpb[Sub].Count, (HErr.Field != NULL) ? HErr.Field : "?",
                   (unsigned)HErr.Value);
          break;
        }
      }
      {
        VCS_ERR OErr;

        if (VcsHevcOutputStep (H.State, &H.Out[Frame], Frame, H.Step, &OErr) != VCS_OK) {
          VcrStop (R, VCF_ERROR, FrameTest, "frame %u: the output process failed at %s=%u", (unsigned)Frame,
                   (OErr.Field != NULL) ? OErr.Field : "?", (unsigned)OErr.Value);
          break;
        }
      }
      VcrHevcEmit (R, &H, Count, H.Step->Emit, H.Step->EmitCount);
      for (J = 0u; J < Count; J++) {
        VcrHevcRelease (&H, S, J);
      }
    }
  }
  if (R->Stop == 0u) {
    VCS_ERR OErr;

    if (VcsHevcOutputFlush (H.State, H.Step, &OErr) != VCS_OK) {
      VcrStop (R, VCF_ERROR, Test, "the output process failed at the end of the stream: %s=%u",
               (OErr.Field != NULL) ? OErr.Field : "?", (unsigned)OErr.Value);
    } else {
      VcrHevcEmit (R, &H, Count, H.Step->Emit, H.Step->EmitCount);
    }
  } else if (Count > 0u) {
    VcrLinef (R, VCR_LINE_INFO, R->Name, "hevc: the segment was stopped at decode index %u; the remaining frame(s) "
              "were not submitted", (unsigned)((Frame < Count) ? Frame : Count - 1u));
  }

Done:
  free (H.Dpb);
  free (H.Pool);
  free (H.SubRects);
  free (H.PicSurface);
  free (H.PicSub);
  free (H.PicHave);
  free (H.Held);
  free (H.Slices);
  free (H.Nals);
  free (H.Short);
  free (H.Rbsp);
  free (H.StreamCpu);
  free (H.State);
  free (H.Step);
  free (H.Out);
}

/* ---- 一段 -------------------------------------------------------------------------------------------------------- */

/*
 * 一段：建段 → 按子段 Open → 逐帧准备与 Submit → 按输出过程 View、裁剪、哈希、对照 → 填 CONF 的各字段 → Close。
 * Expect 是调用方读好的参照（VcrExpectLoad；读不进时调用方自己写 error 的 CONF，不进本函数）。返回结论。
 * 结论：建段不是 pass 时原样；停下时是停下的结论（unsupported 或 error）；全部解完时按 VdcVerdictResult
 * 得 pass、fail 或 decoded，与直通方式相同。
 */
static inline uint32_t
VcrRunFile (const VCR_ARGS *A, const VDC_EXPECT *Expect, const VCR_BACKEND *B, VCR_OUT *Out)
{
  VCF_SEG  Seg;
  VCR_RUN *R;
  uint8_t  Digest[VPA_MD5_DIGEST_BYTES];
  char     Why[640];
  char     Test[160];
  uint32_t Rc;
  int      Verdict;

  memset (Out, 0, sizeof (*Out));
  VdcSegmentName (A->Path, Out->Name, sizeof (Out->Name));
  Out->Conf.Name = Out->Name;
  Out->Conf.Codec = A->Codec;
  Out->Conf.FirstBad = VCF_NO_INDEX;
  snprintf (Test, sizeof (Test), "%s-init", Out->Name);

  R = (VCR_RUN *)calloc (1u, sizeof (VCR_RUN));
  if (R == NULL) {
    snprintf (Out->Reason, sizeof (Out->Reason), "out of memory for %u bytes of runner state",
              (unsigned)sizeof (VCR_RUN));
    Out->Conf.Result = VCF_ERROR;
    Out->Conf.Reason = Out->Reason;
    if (B->Line != NULL) {
      B->Line (B->Ctx, VCR_LINE_FAIL, Test, Out->Reason);
    }
    return VCF_ERROR;
  }
  R->B = B;
  R->Expect = Expect;
  R->Name = Out->Name;
  R->SaveDir = A->SaveDir;
  R->Codec = A->Codec;
  R->FirstBad = VDC_NO_INDEX;

  memset (&Seg, 0, sizeof (Seg));
  Why[0] = '\0';
  Rc = VcfBuild (A->Codec, A->Path, A->Obu, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    VcrLinef (R, ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) ? VCR_LINE_SKIP : VCR_LINE_FAIL, Test, "%s", Why);
    snprintf (Out->Reason, sizeof (Out->Reason), "%s", Why);
    Out->Conf.Result = Rc;
    Out->Conf.Reason = Out->Reason;
    VcfSegFree (&Seg);
    free (R);
    return Rc;
  }

  VdcHashInit (&R->Hash);
  VdcVerdictBegin (&R->Verdict, Expect);
  switch (A->Codec) {
  case VCF_CODEC_H264: VcrRunH264 (R, &Seg.H264); break;
  case VCF_CODEC_HEVC: VcrRunHevc (R, &Seg.Hevc); break;
  case VCF_CODEC_VP9:  VcrRunVp9 (R, &Seg.Vp9); break;
  case VCF_CODEC_AV1:  VcrRunAv1 (R, &Seg.Av1); break;
  default:
    VcrStop (R, VCF_ERROR, Test, "%s has no frame loop in this runner", VcfCodecName (A->Codec));
    break;
  }
  if (R->Opens > 0u) {
    B->Close (B->Ctx);
  }
  VdcHashStreamFinal (&R->Hash, Digest);
  VdcVerdictEnd (&R->Verdict, Expect, Digest);
  if (R->FailMore > 0u) {
    VcrLinef (R, VCR_LINE_INFO, R->Name, "%u more output frame(s) differ; only the first %u are listed",
              (unsigned)R->FailMore, (unsigned)VCR_FAIL_LINES);
  }

  Out->Opens = R->Opens;
  Out->Submits = R->Submits;
  Out->Views = R->Views;
  Out->FailLines = R->FailLines;
  Out->FailMore = R->FailMore;
  Out->LastCrop = R->LastCrop;
  Out->CropChanges = R->CropChanges;
  Out->Conf.Frames = R->Verdict.OutputFrames;
  Out->Conf.HasExpected = (Expect != NULL) && (Expect->HasList != 0);
  Out->Conf.Expected = (Expect != NULL) ? Expect->Count : 0u;
  Out->Conf.FirstBad = R->FirstBad;
  if (R->Stop != 0u) {
    Out->Conf.Result = R->StopResult;
    snprintf (Out->Reason, sizeof (Out->Reason), "%s", R->Why);
    Out->Conf.Reason = Out->Reason;
    Out->Conf.Md5 = NULL;
    Out->Conf.ExpectedMd5 = ((Expect != NULL) && (Expect->HasWhole != 0)) ? Expect->Whole.Hex : NULL;
  } else {
    Verdict = VdcVerdictResult (&R->Verdict);
    if ((R->FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
      Out->Conf.Result = VCF_FAIL;
    } else if (Verdict > 0) {
      Out->Conf.Result = VCF_PASS;
    } else {
      Out->Conf.Result = VCF_DECODED;
    }
    if (R->Why[0] != '\0') {
      snprintf (Out->Reason, sizeof (Out->Reason), "%s", R->Why);
    } else if (Out->Conf.Result == VCF_FAIL) {
      if (R->Verdict.FramesMatch == 0) {
        snprintf (Out->Reason, sizeof (Out->Reason), "the output has %u frame(s), the -md5 list holds %u line(s)",
                  (unsigned)R->Verdict.OutputFrames, (unsigned)Expect->Count);
      } else {
        snprintf (Out->Reason, sizeof (Out->Reason), "the whole-stream md5 %s differs from the expected %s",
                  R->Verdict.WholeHex, Expect->Whole.Hex);
      }
    }
    Out->Conf.Reason = (Out->Reason[0] != '\0') ? Out->Reason : NULL;
    snprintf (Out->Md5, sizeof (Out->Md5), "%s", R->Verdict.WholeHex);
    Out->Conf.Md5 = Out->Md5;
    Out->Conf.ExpectedMd5 = ((Expect != NULL) && (Expect->HasWhole != 0)) ? Expect->Whole.Hex : NULL;
    /* 整段不符而逐帧都没有写 FAIL（帧数或整段摘要不符）：补一行，让程序的失败计数随之加一。 */
    if ((Out->Conf.Result == VCF_FAIL) && (R->FailLines == 0u)) {
      snprintf (Test, sizeof (Test), "%s-whole", Out->Name);
      VcrLinef (R, VCR_LINE_FAIL, Test, "%s", Out->Reason);
    }
  }
  VcfSegFree (&Seg);
  free (R);
  return Out->Conf.Result;
}

#endif /* VDECPROBE_CONFRUN_H */
