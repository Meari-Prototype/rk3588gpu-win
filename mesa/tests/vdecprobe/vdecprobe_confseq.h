/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_confseq.h：一致性码流测试的分帧与输出次序。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 用途：把一段 Annex B 码流切成"图像"，并按 id 存下遇到的全部参数集，供探针的
 * -h264|-hevc -file 解码与电脑上的 -scan 使用；另把 H.265 附录 C.5.2 的输出过程与
 * H.264 的段内 POC 次序写成两个与解析无关的纯状态机，单测可以直接喂合成的图像序列。
 *
 * 分帧规则：
 *   - H.264 按第 7.4.1.2.4 节判"新的主编码图像的第一个 VCL NAL"：frame_num、
 *     pic_parameter_set_id、field_pic_flag、bottom_field_flag（两片都是场时）、
 *     nal_ref_idc（一项为 0 时不同）、pic_order_cnt_type 为 0 时的 pic_order_cnt_lsb 与
 *     delta_pic_order_cnt_bottom、类型为 1 时的两个 delta_pic_order_cnt、IdrPicFlag、
 *     两片都是 IDR 时的 idr_pic_id，任一项不同即新图像。片之前的 AUD（9）、SPS（7）、
 *     PPS（8）、SEI（6）等非 VCL NAL 也结束上一张图像（7.4.1.2.4 的 NOTE 2）。
 *   - H.265 按 first_slice_segment_in_pic_flag 为 1 开始新图像；EOS（36）与 EOB（37）
 *     记在"下一张图像紧跟 EOS"上，给第 8.1.3 节的 NoRaslOutputFlag 用。
 *   - 一张图像给出一份 VCS_PICTURE：各片 NAL 在整段码流里的位置与长度、激活的 SPS 与
 *     PPS、NAL 类型、POC、是否 IRAP/IDR、pic_output_flag、no_output_of_prior_pics_flag。
 *
 * 参数集表（id 的取值范围按 7.4.2.2）：H.264 的 SPS 32 项、PPS 256 项；H.265 的 VPS 16 项、
 * SPS 16 项、PPS 64 项。遇到即解析存入，同 id 覆盖；图像开始时按片头的 pps_id 激活，再按
 * PPS 的 sps_id 找 SPS。表很大（H.265 的一份 SPS 约 17 KB），VCS_H264_PARAMS 约 190 KB、
 * VCS_HEVC_PARAMS 约 360 KB，由调用方用 malloc 给，不放在线程栈上。分帧不再用"只取第一段
 * SPS 与第一段 PPS"的做法（那是探针原有 HpheFindParamSet 的做法）：只有一份参数集的码流
 * 两者结果相同，多份时只有按 id 存表才解得对。
 *
 * 输出次序：
 *   - H.265 照附录 C.5.2.2～C.5.2.4 写成状态机：解码前按 C.5.2.2 清空或撞出、解码后按
 *     C.5.2.3 记待输出并撞出、C.5.2.4 取待输出图像里 POC 最小的一张。撞出条件按原文：
 *     待输出数大于 sps_max_num_reorder_pics；时延开时有一张待输出图像的 PicLatencyCount
 *     不小于 SpsMaxLatencyPictures；DPB 内图像数不小于 sps_max_dec_pic_buffering_minus1 + 1
 *     （最后一条只在 C.5.2.2 里）。NoRaslOutputFlag 按第 8.1.3 节：IDR、BLA、码流第一张、
 *     紧跟 EOS 的第一张为 1；与 NoRaslOutputFlag 为 1 的 IRAP 关联的 RASL 不解码、不输出。
 *     这个标志由建段算一次、随图像交出去（VCS_OUT_PIC.NoRaslOutputFlag），状态机只读它，不按
 *     解码次序另算一份。
 *     本状态机不模拟参考标记：不输出的图像不进 DPB，输出过的图像立即离开 DPB，因此
 *     "DPB 内图像数"等于待输出图像的个数。参考标记参与的那部分撞出时机要等参考标记与
 *     输出撞出一起做。
 *   - H.264 的旧次序 VcsH264OutputOrder 只做"IDR 段内 POC 升序"：段在 IDR 处开始，排序键是
 *     （段号、POC、解码序号）。IDR 的 no_output_of_prior_pics_flag 为 1 时 POC 排序会给错
 *     结果（本该清空而不清空），这时回 VCS_ERR_PARSER 并写出字段与取值。
 *   - H.264 的附录 C.4 照 C.4.1 的四步写成状态机 VCS_H264_OUTPUT（VcsH264OutputStep 一步一
 *     张、VcsH264OutputFlush 收尾）：帧缓冲表 16 项，每项记输出单元号、PicOrderCnt( ) 与
 *     "待输出""仍被参考"两个标志；存入不存在帧按 C.4.2，移除按 C.4.4，标记与存入按 C.4.5，
 *     撞出按 C.4.5.3（取待输出帧缓冲里 POC 最小的一个，它不被参考时清空帧缓冲）。"仍被参考"
 *     由调用方按参考 DPB（vdecprobe_h264.h）每步报出，本状态机不自己推参考标记。文件建的段
 *     由 vdecprobe_conffile.h 的 VcfH264OrderAndSplit 用它排输出次序并决定丢弃。
 *
 * 参考标记与片型：H.264 的片头用新入口（VphParseSliceHeaderEx）读全 dec_ref_pic_marking() 的命令
 * 表，随图像一起交出去（VCS_PICTURE.Marking），分帧因此不再因 MMCO 停下。SP、SI 片（slice_type
 * 3、4）不在本驱动的能力之内，分帧按 VCS_ERR_UNSUPPORTED 拒绝，字段 "slice_type"、取值是码流里
 * 的原值。frame_num 跳号而 gaps_in_frame_num_value_allowed_flag 为 0 由解码一侧报 VPH_ERR_GAP，
 * 换算成 VCS_ERR_GAP。
 *
 * 边界：
 *   - H.264 的场编码码流里，一场是一次主编码图像（两场各占一个访问单元），本文件按两个
 *     图像报出；VcsH264OutputOrder 让两个场的 POC 各自参与排序，VCS_H264_OUTPUT 由调用方把
 *     场对的两场报成同一个输出单元（第二场的 SecondField 为 1，并入第一场的帧缓冲）。
 *   - H.264 的片数据分割（NAL 类型 2、3、4）与 FMO 本文件不处理，遇到时按不支持拒绝。
 *   - 本文件只有 static inline 纯函数：不调系统接口、不分配内存、不写日志、没有全局可写
 *     状态。缓冲与参数集表由调用方给并检查容量；出错时由调用方按 VCS_ERR 的字段名与
 *     取值写一行原因，本文件不回任何文字。程序输出的字符串用英文，注释用中文。
 */

#ifndef VDECPROBE_CONFSEQ_H
#define VDECPROBE_CONFSEQ_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "vdecprobe_h264.h"
#include "vdecprobe_hevc.h"

/* 原因码。前五项与两个解析器的原因码同名同义，便于两者互转。 */
enum {
  VCS_OK              = 0,
  VCS_ERR_TRUNC       = 1, /* 码流在语法元素中间结束 */
  VCS_ERR_SYNTAX      = 2, /* 语法元素取值不合法 */
  VCS_ERR_SMALL       = 3, /* 调用方给的缓冲或表项不够 */
  VCS_ERR_UNSUPPORTED = 4, /* 码流用了本文件或探针不处理的语法 */
  VCS_ERR_STATE       = 5, /* 状态与片头不一致，或回调失败、计数越界 */
  VCS_ERR_MISSING     = 6, /* 片头引用的参数集不在表里 */
  VCS_ERR_PARSER      = 7, /* 探针解析器的限制，例如 H.264 的分帧不处理片数据分割以外的语法 */
  VCS_ERR_GAP         = 8  /* H.264 的 frame_num 跳号，而 gaps_in_frame_num_value_allowed_flag 为 0 */
};

/* 出错时的字段与取值。Code 为 VCS_OK 时 Field 为 NULL。Field 是语法元素名或出错的对象
   （例如 "nal_unit_type"、"pic_parameter_set_id"、"slice_header"），Value 是它的取值；
   截断时是读不出来的那一位在去防竞争字节之后的缓冲里的位置。 */
typedef struct {
  int         Code;
  const char *Field;
  uint32_t    Value;
} VCS_ERR;

/* 一张图像的表项上限：输出次序的排序缓冲与待输出表都按它检查，超过时拒绝。 */
#define VCS_MAX_PICS 4096u

static inline void
VcsErrSet (VCS_ERR *Err, int Code, const char *Field, uint32_t Value)
{
  if (Err != NULL) {
    Err->Code  = Code;
    Err->Field = Field;
    Err->Value = Value;
  }
}

static inline void
VcsErrClear (VCS_ERR *Err)
{
  VcsErrSet (Err, VCS_OK, NULL, 0u);
}

/* 两个解析器的原因码转成本文件的。 */
static inline int
VcsFromH264 (int Code)
{
  switch (Code) {
  case VPH_OK:
    return VCS_OK;
  case VPH_ERR_TRUNC:
    return VCS_ERR_TRUNC;
  case VPH_ERR_SYNTAX:
  case VPH_ERR_RANGE:
    return VCS_ERR_SYNTAX;
  case VPH_ERR_SMALL:
    return VCS_ERR_SMALL;
  case VPH_ERR_UNSUPPORTED:
    return VCS_ERR_UNSUPPORTED;
  case VPH_ERR_GAP:
    return VCS_ERR_GAP;
  default:
    return VCS_ERR_STATE;
  }
}

static inline int
VcsFromHevc (int Code)
{
  switch (Code) {
  case HPHE_OK:
    return VCS_OK;
  case HPHE_ERR_TRUNC:
    return VCS_ERR_TRUNC;
  case HPHE_ERR_SYNTAX:
  case HPHE_ERR_RANGE:
    return VCS_ERR_SYNTAX;
  case HPHE_ERR_SMALL:
    return VCS_ERR_SMALL;
  case HPHE_ERR_UNSUPPORTED:
    return VCS_ERR_UNSUPPORTED;
  default:
    return VCS_ERR_STATE;
  }
}

/* ---- 参数集表 -------------------------------------------------------------------------------------------------- */

/* 7.4.2.2 的 id 取值范围：H.264 的 SPS 32、PPS 256；H.265 的 VPS 16、SPS 16、PPS 64。 */
#define VCS_H264_SPS_COUNT 32u
#define VCS_H264_PPS_COUNT 256u
#define VCS_HEVC_VPS_COUNT 16u
#define VCS_HEVC_SPS_COUNT 16u
#define VCS_HEVC_PPS_COUNT 64u

typedef struct {
  uint32_t Valid;
  VPH_SPS  Sps;
} VCS_H264_SPS_ENTRY;

typedef struct {
  uint32_t Valid;
  VPH_PPS  Pps;
} VCS_H264_PPS_ENTRY;

/* H.264 的参数集表。SpsCount、PpsCount 是存下的不同 id 的个数，供调用方写诊断。 */
typedef struct {
  VCS_H264_SPS_ENTRY Sps[VCS_H264_SPS_COUNT];
  VCS_H264_PPS_ENTRY Pps[VCS_H264_PPS_COUNT];
  uint32_t           SpsCount;
  uint32_t           PpsCount;
} VCS_H264_PARAMS;

/* VPS 只记 id 与有无：本探针不解析 VPS 的内容（它的取值解码不用）。 */
typedef struct {
  uint32_t Valid;
  uint32_t VpsId;
} VCS_HEVC_VPS_ENTRY;

typedef struct {
  uint32_t Valid;
  HPHE_SPS Sps;
} VCS_HEVC_SPS_ENTRY;

typedef struct {
  uint32_t Valid;
  HPHE_PPS Pps;
} VCS_HEVC_PPS_ENTRY;

typedef struct {
  VCS_HEVC_VPS_ENTRY Vps[VCS_HEVC_VPS_COUNT];
  VCS_HEVC_SPS_ENTRY Sps[VCS_HEVC_SPS_COUNT];
  VCS_HEVC_PPS_ENTRY Pps[VCS_HEVC_PPS_COUNT];
  uint32_t           VpsCount;
  uint32_t           SpsCount;
  uint32_t           PpsCount;
} VCS_HEVC_PARAMS;

static inline void
VcsH264ParamsClear (VCS_H264_PARAMS *Params)
{
  if (Params != NULL) {
    memset (Params, 0, sizeof (*Params));
  }
}

static inline void
VcsHevcParamsClear (VCS_HEVC_PARAMS *Params)
{
  if (Params != NULL) {
    memset (Params, 0, sizeof (*Params));
  }
}

/* ---- 一张图像 -------------------------------------------------------------------------------------------------- */

/* 一片 NAL 在整段码流里的位置：StartCode 是起始码第一个字节，Bytes 从起始码算到 NAL 末尾。 */
typedef struct {
  size_t StartCode;
  size_t Bytes;
} VCS_SLICE_RANGE;

/*
 * 一张主编码图像。Slices 指向分帧函数里的临时数组，只在回调期间有效，要留下时由调用方
 * 拷走。Sps、Pps 指向参数集表里的那一项（H.264 是 VPH_SPS 与 VPH_PPS，H.265 是 HPHE_SPS
 * 与 HPHE_PPS），是这张图像激活的那一份。
 *
 * Segment 是 IDR 开的段号：H.264 在 IDR 处加一，第一张图像属于第 0 段；H.265 的编码尺寸
 * 子段由建段函数按参数集变化切，本字段记 0。Rasl 是 H.265 的 NAL 类型 8、9；H.264 记 0。
 * NoRaslOutputFlag 是 H.265 的第 8.1.3 节那个变量（IRAP 才可能为 1；"紧跟 EOS/EOB"已经算进
 * 这个标志里，图像不再另记一项），其余格式记 0。
 */
typedef struct {
  uint32_t               DecodeIndex;   /* 解码序号，从 0 计 */
  uint32_t               Segment;
  uint32_t               NalType;       /* 第一片的 NAL 类型 */
  uint32_t               SpsId;
  uint32_t               PpsId;
  uint32_t               Idr;
  uint32_t               Irap;
  uint32_t               Rasl;
  uint32_t               PicOutputFlag;
  uint32_t               NoOutputOfPriorPicsFlag;
  uint32_t               NoRaslOutputFlag;
  uint32_t               FieldPicFlag;
  uint32_t               BottomFieldFlag; /* field_pic_flag 为 1 时是顶场还是底场（与 FieldPicFlag 同源） */
  int32_t                Poc;           /* H.264 是 TopFieldOrderCnt，H.265 是 CurrPicOrderCntVal */
  int32_t                BottomFieldOrderCnt;
  uint32_t               SliceCount;
  const VCS_SLICE_RANGE *Slices;
  const void            *Sps;
  const void            *Pps;
  /*
   * H.264 的参考标记：这一张图像第一片的 dec_ref_pic_marking() 命令表（VphParseSliceHeaderEx 读出的
   * 那一份，第 7.4.3.3 节；同一图像各片的标记相同）。建段与解码都要按它做第 8.2.5.4 节的标记，分帧
   * 之后再看码流就拿不到了。H.265 的这一项全为 0。
   */
  VPH_MARKING            Marking;
} VCS_PICTURE;

/* 每切出一张图像调一次。返回 0 表示调用方处理失败：分帧就此停止并回 VCS_ERR_STATE。 */
typedef int (*VCS_PIC_FN) (void *User, const VCS_PICTURE *Pic);

/* ---- H.264 分帧 ------------------------------------------------------------------------------------------------ */

/* 按 id 找参数集要先读片头的前三项：first_mb_in_slice、slice_type、pic_parameter_set_id。 */
static inline int
VcsH264SliceHead (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                  uint32_t *FirstMbInSlice, uint32_t *SliceType, uint32_t *PpsId, VCS_ERR *Err)
{
  size_t   RbspBytes = 0u;
  VPH_BITS R;
  int      Rc;
  int      Code;

  VcsErrClear (Err);
  if ((Data == NULL) || (Bytes < 2u)) {
    VcsErrSet (Err, VCS_ERR_TRUNC, "slice_header", (uint32_t)Bytes);
    return VCS_ERR_TRUNC;
  }
  Rc = VphUnescape (Data + 1u, Bytes - 1u, Rbsp, RbspCap, &RbspBytes);
  if (Rc != VPH_OK) {
    Code = VcsFromH264 (Rc);
    VcsErrSet (Err, Code, "slice_header", (uint32_t)Bytes);
    return Code;
  }
  VphBitsInit (&R, Rbsp, RbspBytes);
  *FirstMbInSlice = VphReadUe (&R);
  *SliceType      = VphReadUe (&R);
  *PpsId          = VphReadUe (&R);
  if (R.Err != VPH_OK) {
    Code = VcsFromH264 (R.Err);
    VcsErrSet (Err, Code, "slice_header", (uint32_t)R.BitPos);
    return Code;
  }
  return VCS_OK;
}

/* PPS 的前两项 pps_id 与 sps_id：要先知道 sps_id 才能取回它的 SPS（缩放表回退要用）。 */
static inline int
VcsH264PpsHead (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                uint32_t *PpsId, uint32_t *SpsId, VCS_ERR *Err)
{
  size_t   RbspBytes = 0u;
  VPH_BITS R;
  int      Rc;
  int      Code;

  VcsErrClear (Err);
  if ((Data == NULL) || (Bytes < 2u)) {
    VcsErrSet (Err, VCS_ERR_TRUNC, "pic_parameter_set_rbsp", (uint32_t)Bytes);
    return VCS_ERR_TRUNC;
  }
  Rc = VphUnescape (Data + 1u, Bytes - 1u, Rbsp, RbspCap, &RbspBytes);
  if (Rc != VPH_OK) {
    Code = VcsFromH264 (Rc);
    VcsErrSet (Err, Code, "pic_parameter_set_rbsp", (uint32_t)Bytes);
    return Code;
  }
  VphBitsInit (&R, Rbsp, RbspBytes);
  *PpsId = VphReadUe (&R);
  *SpsId = VphReadUe (&R);
  if (R.Err != VPH_OK) {
    Code = VcsFromH264 (R.Err);
    VcsErrSet (Err, Code, "pic_parameter_set_rbsp", (uint32_t)R.BitPos);
    return Code;
  }
  return VCS_OK;
}

/*
 * 7.4.1.2.4 的九个条件：Cur 是不是新的一张主编码图像的第一个 VCL NAL。CurSps 与 FirstSps
 * 是两片各自激活的 SPS（pic_order_cnt_type 由它给）。第 5 条"nal_ref_idc 不同且其中一个是
 * 0"与两片的 RefPicFlag 不同等价。
 */
static inline int
VcsH264NewPicture (const VPH_SLICE *Cur, const VPH_SPS *CurSps,
                   const VPH_SLICE *First, const VPH_SPS *FirstSps)
{
  if (Cur->FrameNum != First->FrameNum) {
    return 1;
  }
  if (Cur->PpsId != First->PpsId) {
    return 1;
  }
  if (Cur->FieldPicFlag != First->FieldPicFlag) {
    return 1;
  }
  if ((Cur->FieldPicFlag != 0u) && (First->FieldPicFlag != 0u) &&
      (Cur->BottomFieldFlag != First->BottomFieldFlag)) {
    return 1;
  }
  if (Cur->RefPicFlag != First->RefPicFlag) {
    return 1;
  }
  if ((CurSps->PicOrderCntType == 0u) && (FirstSps->PicOrderCntType == 0u) &&
      ((Cur->PicOrderCntLsb != First->PicOrderCntLsb) ||
       (Cur->DeltaPicOrderCnt[1] != First->DeltaPicOrderCnt[1]))) {
    return 1;
  }
  if ((CurSps->PicOrderCntType == 1u) && (FirstSps->PicOrderCntType == 1u) &&
      ((Cur->DeltaPicOrderCnt[0] != First->DeltaPicOrderCnt[0]) ||
       (Cur->DeltaPicOrderCnt[1] != First->DeltaPicOrderCnt[1]))) {
    return 1;
  }
  if (Cur->IdrPicFlag != First->IdrPicFlag) {
    return 1;
  }
  if ((Cur->IdrPicFlag != 0u) && (First->IdrPicFlag != 0u) &&
      (Cur->IdrPicId != First->IdrPicId)) {
    return 1;
  }
  return 0;
}

/* H.264 分帧的现场：正在拼的一张图像与已交出的张数。片数组由调用方给。Marking 是正在拼的这一张
   第一片的参考标记命令表，随图像一起交出去。 */
typedef struct {
  VCS_PIC_FN       OnPicture;
  void            *User;
  VCS_SLICE_RANGE *Slices;
  uint32_t         SliceCount;
  uint32_t         Pictures;    /* 已交出的张数，也是下一张的解码序号 */
  uint32_t         Segment;
  uint32_t         HavePicture;
  uint32_t         CurNalType;
  VPH_SLICE        First;
  VPH_MARKING      Marking;
  const VPH_SPS   *FirstSps;
  const VPH_PPS   *FirstPps;
} VCS_H264_CTX;

/* 结束并交出一张图像：推 POC（8.2.1；DPB 只用来带上一条图像的 POC 与帧号状态），再调回调。 */
static inline int
VcsH264ClosePicture (VCS_H264_CTX *C, VPH_DPB *Dpb, VCS_ERR *Err)
{
  VCS_PICTURE Pic;
  int32_t     Top = 0;
  int32_t     Bottom = 0;
  int         Rc;
  int         Code;

  if (C->HavePicture == 0u) {
    return VCS_OK;
  }
  Rc = VphComputePoc (Dpb, C->FirstSps, &C->First, &Top, &Bottom);
  if (Rc != VPH_OK) {
    Code = VcsFromH264 (Rc);
    VcsErrSet (Err, Code, "pic_order_cnt", C->Pictures);
    return Code;
  }
  memset (&Pic, 0, sizeof (Pic));
  Pic.DecodeIndex             = C->Pictures;
  Pic.Segment                 = C->Segment;
  Pic.NalType                 = C->CurNalType;
  Pic.SpsId                   = C->FirstSps->SpsId;
  Pic.PpsId                   = C->FirstPps->PpsId;
  Pic.Idr                     = C->First.IdrPicFlag;
  Pic.Irap                    = C->First.IdrPicFlag;
  Pic.PicOutputFlag           = 1u; /* H.264 没有 pic_output_flag，每张图像都要输出 */
  Pic.NoOutputOfPriorPicsFlag = C->First.NoOutputOfPriorPicsFlag;
  Pic.FieldPicFlag            = C->First.FieldPicFlag;
  Pic.BottomFieldFlag         = C->First.BottomFieldFlag;
  Pic.Poc                     = Top;
  Pic.BottomFieldOrderCnt     = Bottom;
  Pic.SliceCount              = C->SliceCount;
  Pic.Slices                  = C->Slices;
  Pic.Sps                     = C->FirstSps;
  Pic.Pps                     = C->FirstPps;
  Pic.Marking                 = C->Marking;
  C->Pictures++;
  C->HavePicture = 0u;
  C->SliceCount  = 0u;
  if ((C->OnPicture != NULL) && (C->OnPicture (C->User, &Pic) == 0)) {
    VcsErrSet (Err, VCS_ERR_STATE, "picture callback", Pic.DecodeIndex);
    return VCS_ERR_STATE;
  }
  return VCS_OK;
}

/*
 * 按 Annex B 切 NAL 分帧，参数集遇到即解析存入表中。Rbsp 是去防竞争字节的临时缓冲，容量
 * 须不小于整段码流的长度。PictureCount 可缺，给出交出的图像张数。
 */
static inline int
VcsH264Split (const uint8_t *Data, size_t Bytes, VCS_H264_PARAMS *Params, uint8_t *Rbsp,
              size_t RbspCap, VCS_PIC_FN OnPicture, void *User, uint32_t *PictureCount,
              VCS_ERR *Err)
{
  size_t          Pos = 0u;
  VPH_NAL         Nal;
  VPH_DPB         Dpb;
  VCS_SLICE_RANGE Slices[VPH_MAX_SLICES];
  VCS_H264_CTX    C;
  VPH_SPS         Scratch;
  VPH_MARKING     Marking;
  int             Rc;
  int             Code;

  VcsErrClear (Err);
  if (PictureCount != NULL) {
    *PictureCount = 0u;
  }
  if ((Data == NULL) || (Params == NULL) || (Rbsp == NULL)) {
    VcsErrSet (Err, VCS_ERR_STATE, "split buffer", 0u);
    return VCS_ERR_STATE;
  }
  memset (&C, 0, sizeof (C));
  memset (&Scratch, 0, sizeof (Scratch));
  memset (&Marking, 0, sizeof (Marking));
  C.OnPicture = OnPicture;
  C.User      = User;
  C.Slices    = Slices;
  VphDpbInit (&Dpb);

  while (VphNextNal (Data, Bytes, &Pos, &Nal) != 0) {
    uint32_t NalType = (uint32_t)(Data[Nal.Header] & 0x1Fu);

    if (NalType == 7u) {
      Rc = VcsH264ClosePicture (&C, &Dpb, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      Rc = VphParseSpsNal (Data + Nal.Header, Nal.End - Nal.Header, Rbsp, RbspCap, &Scratch);
      if (Rc != VPH_OK) {
        Code = VcsFromH264 (Rc);
        VcsErrSet (Err, Code, "seq_parameter_set_rbsp", (uint32_t)Nal.StartCode);
        return Code;
      }
      if (Params->Sps[Scratch.SpsId].Valid == 0u) {
        Params->SpsCount++;
      }
      Params->Sps[Scratch.SpsId].Valid = 1u;
      Params->Sps[Scratch.SpsId].Sps   = Scratch;
      continue;
    }
    if (NalType == 8u) {
      uint32_t PpsId = 0u;
      uint32_t SpsId = 0u;
      VPH_PPS  Pps;

      Rc = VcsH264ClosePicture (&C, &Dpb, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      Rc = VcsH264PpsHead (Data + Nal.Header, Nal.End - Nal.Header, Rbsp, RbspCap, &PpsId, &SpsId,
                           Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      if ((SpsId >= VCS_H264_SPS_COUNT) || (Params->Sps[SpsId].Valid == 0u)) {
        VcsErrSet (Err, VCS_ERR_MISSING, "seq_parameter_set_id", SpsId);
        return VCS_ERR_MISSING;
      }
      Rc = VphParsePpsNal (Data + Nal.Header, Nal.End - Nal.Header, Rbsp, RbspCap,
                           &Params->Sps[SpsId].Sps, &Pps);
      if (Rc != VPH_OK) {
        Code = VcsFromH264 (Rc);
        VcsErrSet (Err, Code, "pic_parameter_set_rbsp", (uint32_t)Nal.StartCode);
        return Code;
      }
      if (Params->Pps[Pps.PpsId].Valid == 0u) {
        Params->PpsCount++;
      }
      Params->Pps[Pps.PpsId].Valid = 1u;
      Params->Pps[Pps.PpsId].Pps   = Pps;
      continue;
    }
    if ((NalType == 2u) || (NalType == 3u) || (NalType == 4u)) {
      VcsErrSet (Err, VCS_ERR_UNSUPPORTED, "nal_unit_type", NalType);
      return VCS_ERR_UNSUPPORTED;
    }
    if ((NalType != 1u) && (NalType != 5u)) {
      /* AUD、SEI、序列与码流结束、填充、扩展：都结束上一张图像（7.4.1.2.4 的 NOTE 2）。 */
      Rc = VcsH264ClosePicture (&C, &Dpb, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      continue;
    }
    {
      VPH_SLICE      Slice;
      const VPH_SPS *Sps;
      const VPH_PPS *Pps;
      uint32_t       FirstMb = 0u;
      uint32_t       SliceType = 0u;
      uint32_t       PpsId = 0u;

      Rc = VcsH264SliceHead (Data + Nal.Header, Nal.End - Nal.Header, Rbsp, RbspCap, &FirstMb,
                             &SliceType, &PpsId, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      if ((PpsId >= VCS_H264_PPS_COUNT) || (Params->Pps[PpsId].Valid == 0u)) {
        VcsErrSet (Err, VCS_ERR_MISSING, "pic_parameter_set_id", PpsId);
        return VCS_ERR_MISSING;
      }
      Pps = &Params->Pps[PpsId].Pps;
      if ((Pps->SpsId >= VCS_H264_SPS_COUNT) || (Params->Sps[Pps->SpsId].Valid == 0u)) {
        VcsErrSet (Err, VCS_ERR_MISSING, "seq_parameter_set_id", Pps->SpsId);
        return VCS_ERR_MISSING;
      }
      Sps = &Params->Sps[Pps->SpsId].Sps;
      Rc = VphParseSliceHeaderNalEx (Data + Nal.Header, Nal.End - Nal.Header, Rbsp, RbspCap, Sps, Pps,
                                     (uint32_t)Nal.StartCode, (uint32_t)(Nal.End - Nal.StartCode),
                                     &Slice, &Marking);
      if (Rc != VPH_OK) {
        Code = VcsFromH264 (Rc);
        VcsErrSet (Err, Code, "slice_header", (uint32_t)Nal.StartCode);
        return Code;
      }
      /* SP、SI 片（slice_type 3、4）不在本驱动的能力之内：驱动只做 P、B、I 片的切换语义，写表里没有
         切换片的字段（h264d_slice.c 第 480～483 行对这两种片型拒绝，读出 slice_type 之后不读余下的片头）。在第一张这样的图像处报出。 */
      if (VphSliceTypeKind (Slice.SliceType) >= 3u) {
        VcsErrSet (Err, VCS_ERR_UNSUPPORTED, "slice_type", Slice.SliceType);
        return VCS_ERR_UNSUPPORTED;
      }
      if ((C.HavePicture != 0u) && (VcsH264NewPicture (&Slice, Sps, &C.First, C.FirstSps) == 0)) {
        if (C.SliceCount >= VPH_MAX_SLICES) {
          VcsErrSet (Err, VCS_ERR_SMALL, "slice count", C.SliceCount + 1u);
          return VCS_ERR_SMALL;
        }
        C.Slices[C.SliceCount].StartCode = Nal.StartCode;
        C.Slices[C.SliceCount].Bytes     = Nal.End - Nal.StartCode;
        C.SliceCount++;
        continue;
      }
      Rc = VcsH264ClosePicture (&C, &Dpb, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      if ((Slice.IdrPicFlag != 0u) && (C.Pictures != 0u)) {
        C.Segment++;
      }
      C.First       = Slice;
      C.Marking     = Marking;
      C.FirstSps    = Sps;
      C.FirstPps    = Pps;
      C.CurNalType  = NalType;
      C.HavePicture = 1u;
      C.Slices[0].StartCode = Nal.StartCode;
      C.Slices[0].Bytes     = Nal.End - Nal.StartCode;
      C.SliceCount = 1u;
    }
  }
  Rc = VcsH264ClosePicture (&C, &Dpb, Err);
  if (Rc != VCS_OK) {
    return Rc;
  }
  if (PictureCount != NULL) {
    *PictureCount = C.Pictures;
  }
  return VCS_OK;
}

/* ---- H.265 分帧 ------------------------------------------------------------------------------------------------ */

/* 片头的前几项：按 id 找参数集要先知道 slice_pic_parameter_set_id，它前面只有两个标志。 */
static inline int
VcsHevcSliceHead (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                  uint32_t *PpsId, VCS_ERR *Err)
{
  HPHE_ERR HErr;
  HPHE_BITS R;
  size_t   RbspBytes = 0u;
  uint32_t Type = 0u;
  uint32_t Layer = 0u;
  uint32_t Tid = 0u;
  int      Rc;
  int      Code;

  VcsErrClear (Err);
  Rc = HpheNalHeader (Data, Bytes, &Type, &Layer, &Tid, &HErr);
  if (Rc != HPHE_OK) {
    Code = VcsFromHevc (Rc);
    VcsErrSet (Err, Code, HErr.Field, HErr.Value);
    return Code;
  }
  if ((Type > 9u) && ((Type < 16u) || (Type > 21u))) {
    VcsErrSet (Err, VCS_ERR_SYNTAX, "nal_unit_type", Type);
    return VCS_ERR_SYNTAX;
  }
  if (Layer != 0u) {
    VcsErrSet (Err, VCS_ERR_UNSUPPORTED, "nuh_layer_id", Layer);
    return VCS_ERR_UNSUPPORTED;
  }
  Rc = HpheUnescape (Data + 2u, Bytes - 2u, Rbsp, RbspCap, &RbspBytes, &HErr);
  if (Rc != HPHE_OK) {
    Code = VcsFromHevc (Rc);
    VcsErrSet (Err, Code, HErr.Field, HErr.Value);
    return Code;
  }
  HpheBitsInit (&R, Rbsp, RbspBytes);
  (void)HpheReadBits (&R, "first_slice_segment_in_pic_flag", 1);
  if ((Type >= 16u) && (Type <= 23u)) {
    (void)HpheReadBits (&R, "no_output_of_prior_pics_flag", 1);
  }
  *PpsId = HpheReadUe (&R, "slice_pic_parameter_set_id");
  if (R.Err != HPHE_OK) {
    Code = VcsFromHevc (R.Err);
    VcsErrSet (Err, Code, R.ErrField, R.ErrValue);
    return Code;
  }
  return VCS_OK;
}

/*
 * 解析一个片段 NAL 的片头。显式参考集要先知道位数与参考集合项数（DXVA 的两项核对），
 * 与生成器等长的做法相同：按解析结果重试，最多三次。
 */
static inline int
VcsHevcParseSlice (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                   const HPHE_SPS *Sps, const HPHE_PPS *Pps, HPHE_SLICE *Slice, VCS_ERR *Err)
{
  uint32_t NumDelta = 0u;
  uint32_t Bits = 0u;
  HPHE_ERR HErr;
  int      Try;

  VcsErrClear (Err);
  for (Try = 0; Try < 3; Try++) {
    int Rc = HpheSliceParse (Data, Bytes, Rbsp, RbspCap, Sps, Pps, NumDelta, Bits, Slice, &HErr);

    if (Rc == HPHE_OK) {
      return VCS_OK;
    }
    if ((HErr.Code == HPHE_ERR_SYNTAX) && (HErr.Field != NULL) &&
        (strcmp (HErr.Field, "ucNumDeltaPocsOfRefRpsIdx") == 0) &&
        (NumDelta != Slice->NumDeltaRef)) {
      NumDelta = Slice->NumDeltaRef;
      continue;
    }
    if ((HErr.Code == HPHE_ERR_SYNTAX) && (HErr.Field != NULL) &&
        (strcmp (HErr.Field, "wNumBitsForShortTermRPSInSlice") == 0) &&
        (Bits != Slice->StRpsBits)) {
      Bits = Slice->StRpsBits;
      if ((NumDelta == 0u) && (Slice->InterRefPicSetPredictionFlag != 0u)) {
        NumDelta = Slice->NumDeltaRef;
      }
      continue;
    }
    VcsErrSet (Err, VcsFromHevc (Rc), HErr.Field, HErr.Value);
    return VcsFromHevc (Rc);
  }
  VcsErrSet (Err, VCS_ERR_SYNTAX, "short_term_ref_pic_set", 3u);
  return VCS_ERR_SYNTAX;
}

/* H.265 分帧的现场。 */
typedef struct {
  VCS_PIC_FN       OnPicture;
  void            *User;
  VCS_SLICE_RANGE *Slices;
  uint32_t         SliceCount;
  uint32_t         Pictures;
  uint32_t         HavePicture;
  uint32_t         AfterEos;    /* 上一张图像之后出现过 EOS/EOB */
  uint32_t         CurAfterEos;
  uint32_t         CurNalType;
  HPHE_SLICE       First;
  const HPHE_SPS  *FirstSps;
  const HPHE_PPS  *FirstPps;
} VCS_HEVC_CTX;

/*
 * 本张图像的 NoRaslOutputFlag（8.1.3）：IRAP 图里 IDR（19、20）与 BLA（16～18）为 1；CRA（21）
 * 在"这一段的第一张图"或"紧跟 EOS/EOB"时为 1，否则为 0（本探针不接 HandleCraAsBlaFlag 一类
 * 外部手段）。非 IRAP 图不用这个值，记 0。全程序只在这里算一次：结果存进
 * VCS_PICTURE.NoRaslOutputFlag，输出过程（VcsHevcOutputStep）读图像上的这一个，不按次序另算。
 */
static inline uint32_t
VcsHevcNoRaslOutputFlag (const VCS_HEVC_CTX *C)
{
  if (C->First.IrapPicFlag == 0u) {
    return 0u;
  }
  if ((C->CurNalType == 19u) || (C->CurNalType == 20u)) {
    return 1u; /* IDR */
  }
  if ((C->CurNalType >= 16u) && (C->CurNalType <= 18u)) {
    return 1u; /* BLA */
  }
  return ((C->Pictures == 0u) || (C->CurAfterEos != 0u)) ? 1u : 0u;
}

/* 结束并交出一张图像：推 POC（8.3.1）并更新 prevTid0Pic，再调回调。 */
static inline int
VcsHevcClosePicture (VCS_HEVC_CTX *C, HPHE_POC_STATE *PocState, VCS_ERR *Err)
{
  VCS_PICTURE Pic;
  int32_t     Poc = 0;
  uint32_t    NoRasl;
  HPHE_ERR    HErr;
  int         Rc;
  int         Code;

  if (C->HavePicture == 0u) {
    return VCS_OK;
  }
  NoRasl = VcsHevcNoRaslOutputFlag (C);
  Rc = HphePocDeriveEx (C->FirstSps, &C->First, NoRasl, PocState, &Poc, &HErr);
  if (Rc != HPHE_OK) {
    Code = VcsFromHevc (Rc);
    VcsErrSet (Err, Code, HErr.Field, HErr.Value);
    return Code;
  }
  HphePocUpdateEx (PocState, &C->First, Poc);
  memset (&Pic, 0, sizeof (Pic));
  Pic.DecodeIndex             = C->Pictures;
  Pic.Segment                 = 0u;
  Pic.NalType                 = C->CurNalType;
  Pic.SpsId                   = C->FirstSps->SpsId;
  Pic.PpsId                   = C->FirstPps->PpsId;
  Pic.Idr                     = C->First.IdrPicFlag;
  Pic.Irap                    = C->First.IrapPicFlag;
  Pic.Rasl                    = ((C->CurNalType == 8u) || (C->CurNalType == 9u)) ? 1u : 0u;
  Pic.PicOutputFlag           = C->First.PicOutputFlag;
  Pic.NoOutputOfPriorPicsFlag = C->First.NoOutputOfPriorPicsFlag;
  Pic.NoRaslOutputFlag        = NoRasl;
  Pic.FieldPicFlag            = 0u;
  Pic.Poc                     = Poc;
  Pic.BottomFieldOrderCnt     = Poc;
  Pic.SliceCount              = C->SliceCount;
  Pic.Slices                  = C->Slices;
  Pic.Sps                     = C->FirstSps;
  Pic.Pps                     = C->FirstPps;
  C->Pictures++;
  C->HavePicture = 0u;
  C->SliceCount  = 0u;
  C->CurAfterEos = 0u;
  if ((C->OnPicture != NULL) && (C->OnPicture (C->User, &Pic) == 0)) {
    VcsErrSet (Err, VCS_ERR_STATE, "picture callback", Pic.DecodeIndex);
    return VCS_ERR_STATE;
  }
  return VCS_OK;
}

/*
 * 按 Annex B 切 NAL 分帧，参数集遇到即解析存入表中。位置规则与 HpheSplitAnnexB 相同
 * （第一个起始码之前只允许零字节，NAL 头两字节必须完整），只是不把 NAL 表存下来：整段
 * 码流的 NAL 个数由码流决定，不预设上限。
 */
static inline int
VcsHevcSplit (const uint8_t *Data, size_t Bytes, VCS_HEVC_PARAMS *Params, uint8_t *Rbsp,
              size_t RbspCap, VCS_PIC_FN OnPicture, void *User, uint32_t *PictureCount,
              VCS_ERR *Err)
{
  size_t         Pos = 0u;
  size_t         Start = 0u;
  size_t         Header;
  size_t         Next;
  VCS_SLICE_RANGE Slices[HPHE_MAX_SLICES];
  VCS_HEVC_CTX   C;
  HPHE_POC_STATE PocState;
  HPHE_ERR       HErr;
  int            Rc;
  int            Code;

  VcsErrClear (Err);
  if (PictureCount != NULL) {
    *PictureCount = 0u;
  }
  if ((Data == NULL) || (Params == NULL) || (Rbsp == NULL)) {
    VcsErrSet (Err, VCS_ERR_STATE, "split buffer", 0u);
    return VCS_ERR_STATE;
  }
  memset (&C, 0, sizeof (C));
  memset (&PocState, 0, sizeof (PocState));
  C.OnPicture = OnPicture;
  C.User      = User;
  C.Slices    = Slices;

  if (HpheFindStartCode (Data, Bytes, 0u, &Start) == 0) {
    VcsErrSet (Err, VCS_ERR_SYNTAX, "start code", 0u);
    return VCS_ERR_SYNTAX;
  }
  while (HpheFindStartCode (Data, Bytes, Pos, &Start) != 0) {
    uint32_t Type = 0u;
    uint32_t Layer = 0u;
    uint32_t Tid = 0u;

    Header = Start + ((Data[Start + 2u] == 1u) ? 3u : 4u);
    if ((Header + 2u) > Bytes) {
      VcsErrSet (Err, VCS_ERR_TRUNC, "nal_unit_header", (uint32_t)Header);
      return VCS_ERR_TRUNC;
    }
    if (HpheFindStartCode (Data, Bytes, Header + 1u, &Next) == 0) {
      Next = Bytes;
    }
    Rc = HpheNalHeader (Data + Header, Next - Header, &Type, &Layer, &Tid, &HErr);
    if (Rc != HPHE_OK) {
      Code = VcsFromHevc (Rc);
      VcsErrSet (Err, Code, HErr.Field, HErr.Value);
      return Code;
    }
    Pos = Next;
    if (Layer != 0u) {
      VcsErrSet (Err, VCS_ERR_UNSUPPORTED, "nuh_layer_id", Layer);
      return VCS_ERR_UNSUPPORTED;
    }
    if (Type == HPHE_NAL_VPS) {
      HPHE_BITS V;
      size_t    RbspBytes = 0u;

      Rc = VcsHevcClosePicture (&C, &PocState, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      Rc = HpheUnescape (Data + Header + 2u, Next - Header - 2u, Rbsp, RbspCap, &RbspBytes, &HErr);
      if (Rc != HPHE_OK) {
        Code = VcsFromHevc (Rc);
        VcsErrSet (Err, Code, HErr.Field, HErr.Value);
        return Code;
      }
      HpheBitsInit (&V, Rbsp, RbspBytes);
      {
        uint32_t VpsId = HpheReadBits (&V, "vps_video_parameter_set_id", 4);

        if (V.Err != HPHE_OK) {
          Code = VcsFromHevc (V.Err);
          VcsErrSet (Err, Code, V.ErrField, V.ErrValue);
          return Code;
        }
        if (VpsId >= VCS_HEVC_VPS_COUNT) {
          VcsErrSet (Err, VCS_ERR_SYNTAX, "vps_video_parameter_set_id", VpsId);
          return VCS_ERR_SYNTAX;
        }
        if (Params->Vps[VpsId].Valid == 0u) {
          Params->VpsCount++;
        }
        Params->Vps[VpsId].Valid = 1u;
        Params->Vps[VpsId].VpsId = VpsId;
      }
      continue;
    }
    if (Type == HPHE_NAL_SPS) {
      HPHE_SPS Sps;

      Rc = VcsHevcClosePicture (&C, &PocState, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      Rc = HpheParseSpsNal (Data + Header, Next - Header, Rbsp, RbspCap, &Sps, &HErr);
      if (Rc != HPHE_OK) {
        Code = VcsFromHevc (Rc);
        VcsErrSet (Err, Code, HErr.Field, HErr.Value);
        return Code;
      }
      if (Sps.SpsId >= VCS_HEVC_SPS_COUNT) {
        VcsErrSet (Err, VCS_ERR_SYNTAX, "sps_seq_parameter_set_id", Sps.SpsId);
        return VCS_ERR_SYNTAX;
      }
      if (Params->Sps[Sps.SpsId].Valid == 0u) {
        Params->SpsCount++;
      }
      Params->Sps[Sps.SpsId].Valid = 1u;
      Params->Sps[Sps.SpsId].Sps   = Sps;
      continue;
    }
    if (Type == HPHE_NAL_PPS) {
      HPHE_PPS Pps;

      Rc = VcsHevcClosePicture (&C, &PocState, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      Rc = HpheParsePpsNal (Data + Header, Next - Header, Rbsp, RbspCap, &Pps, &HErr);
      if (Rc != HPHE_OK) {
        Code = VcsFromHevc (Rc);
        VcsErrSet (Err, Code, HErr.Field, HErr.Value);
        return Code;
      }
      if (Pps.PpsId >= VCS_HEVC_PPS_COUNT) {
        VcsErrSet (Err, VCS_ERR_SYNTAX, "pps_pic_parameter_set_id", Pps.PpsId);
        return VCS_ERR_SYNTAX;
      }
      if (Params->Pps[Pps.PpsId].Valid == 0u) {
        Params->PpsCount++;
      }
      Params->Pps[Pps.PpsId].Valid = 1u;
      Params->Pps[Pps.PpsId].Pps   = Pps;
      continue;
    }
    if ((Type == HPHE_NAL_EOS) || (Type == HPHE_NAL_EOB)) {
      /* 下一张图像紧跟 EOS：NoRaslOutputFlag 为 1（8.1.3）。 */
      Rc = VcsHevcClosePicture (&C, &PocState, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      C.AfterEos = 1u;
      continue;
    }
    if ((Type > 9u) && ((Type < 16u) || (Type > 21u))) {
      /* AUD、SEI、填充等非 VCL NAL：结束上一张图像。 */
      Rc = VcsHevcClosePicture (&C, &PocState, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      continue;
    }
    {
      HPHE_SLICE     Slice;
      const HPHE_SPS *Sps;
      const HPHE_PPS *Pps;
      uint32_t       PpsId = 0u;

      Rc = VcsHevcSliceHead (Data + Header, Next - Header, Rbsp, RbspCap, &PpsId, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      if ((PpsId >= VCS_HEVC_PPS_COUNT) || (Params->Pps[PpsId].Valid == 0u)) {
        VcsErrSet (Err, VCS_ERR_MISSING, "slice_pic_parameter_set_id", PpsId);
        return VCS_ERR_MISSING;
      }
      Pps = &Params->Pps[PpsId].Pps;
      if ((Pps->SpsId >= VCS_HEVC_SPS_COUNT) || (Params->Sps[Pps->SpsId].Valid == 0u)) {
        VcsErrSet (Err, VCS_ERR_MISSING, "pps_seq_parameter_set_id", Pps->SpsId);
        return VCS_ERR_MISSING;
      }
      Sps = &Params->Sps[Pps->SpsId].Sps;
      Rc = VcsHevcParseSlice (Data + Header, Next - Header, Rbsp, RbspCap, Sps, Pps, &Slice, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      if ((C.HavePicture != 0u) && (Slice.FirstSliceSegmentInPicFlag == 0u)) {
        if (C.SliceCount >= HPHE_MAX_SLICES) {
          VcsErrSet (Err, VCS_ERR_SMALL, "slice count", C.SliceCount + 1u);
          return VCS_ERR_SMALL;
        }
        C.Slices[C.SliceCount].StartCode = Start;
        C.Slices[C.SliceCount].Bytes     = Next - Start;
        C.SliceCount++;
        continue;
      }
      Rc = VcsHevcClosePicture (&C, &PocState, Err);
      if (Rc != VCS_OK) {
        return Rc;
      }
      C.First       = Slice;
      C.FirstSps    = Sps;
      C.FirstPps    = Pps;
      C.CurNalType  = Type;
      C.CurAfterEos = C.AfterEos;
      C.AfterEos    = 0u;
      C.HavePicture = 1u;
      C.Slices[0].StartCode = Start;
      C.Slices[0].Bytes     = Next - Start;
      C.SliceCount = 1u;
    }
  }
  Rc = VcsHevcClosePicture (&C, &PocState, Err);
  if (Rc != VCS_OK) {
    return Rc;
  }
  if (PictureCount != NULL) {
    *PictureCount = C.Pictures;
  }
  return VCS_OK;
}

/* ---- 输出次序 -------------------------------------------------------------------------------------------------- */

/* 输出次序状态机的输入项。Kind 见下面的 VCS_PIC_KIND_*。 */
#define VCS_PIC_KIND_TRAIL 0u
#define VCS_PIC_KIND_IDR   1u
#define VCS_PIC_KIND_CRA   2u
#define VCS_PIC_KIND_BLA   3u
#define VCS_PIC_KIND_RASL  4u
#define VCS_PIC_KIND_EOS   5u /* 只占一个位置：EOS/EOB，不是图像 */

typedef struct {
  uint32_t Kind;
  int32_t  Poc;
  uint32_t PicOutputFlag;
  uint32_t NoOutputOfPriorPicsFlag;
  uint32_t NoRaslOutputFlag; /* 第 8.1.3 节的标志，取自分帧结果；状态机只用它，不按次序自己算 */
} VCS_OUT_PIC;

/* 把 H.265 的分帧结果换成次序状态机的输入项：IRAP 按 NAL 类型分成 IDR、CRA、BLA。 */
static inline void
VcsHevcOutFromPicture (const VCS_PICTURE *Pic, VCS_OUT_PIC *Out)
{
  if ((Pic == NULL) || (Out == NULL)) {
    return;
  }
  memset (Out, 0, sizeof (*Out));
  if (Pic->Idr != 0u) {
    Out->Kind = VCS_PIC_KIND_IDR;
  } else if (Pic->Rasl != 0u) {
    Out->Kind = VCS_PIC_KIND_RASL;
  } else if ((Pic->Irap != 0u) && ((Pic->NalType == 21u) || (Pic->NalType == 22u) ||
                                   (Pic->NalType == 23u))) {
    Out->Kind = VCS_PIC_KIND_CRA;
  } else if ((Pic->Irap != 0u) && ((Pic->NalType == 16u) || (Pic->NalType == 17u) ||
                                   (Pic->NalType == 18u))) {
    Out->Kind = VCS_PIC_KIND_BLA;
  } else {
    Out->Kind = VCS_PIC_KIND_TRAIL;
  }
  Out->Poc                     = Pic->Poc;
  Out->PicOutputFlag           = Pic->PicOutputFlag;
  Out->NoOutputOfPriorPicsFlag = Pic->NoOutputOfPriorPicsFlag;
  Out->NoRaslOutputFlag        = Pic->NoRaslOutputFlag;
}

/* 输出过程的三个参数：最高子层的 sps_max_num_reorder_pics、sps_max_dec_pic_buffering_minus1
   加一、SpsMaxLatencyPictures（式 7-9）与它的开关（sps_max_latency_increase_plus1 不为 0）。 */
typedef struct {
  uint32_t MaxNumReorderPics;
  uint32_t MaxDecPicBuffering;
  uint32_t SpsMaxLatencyPictures;
  uint32_t LatencyEnabled;
} VCS_HEVC_DPB_CFG;

/* 一张待输出图像：输入表里的序号、POC 与 PicLatencyCount。 */
typedef struct {
  uint32_t Index;
  int32_t  Poc;
  uint32_t LatencyCount;
} VCS_HEVC_DPB_ENTRY;

typedef struct {
  VCS_HEVC_DPB_CFG   Cfg;
  VCS_HEVC_DPB_ENTRY Pending[VCS_MAX_PICS];
  uint32_t           PendingCount;
  uint32_t           HasPicture; /* 已经解过一张图像 */
  uint32_t           SkipRasl;   /* 当前 CVS 由 NoRaslOutputFlag 为 1 的 IRAP 起头 */
} VCS_HEVC_OUTPUT;

/* 一步的结果：Skip 为 1 表示这一张不解码、不输出（RASL）；Emit 是这一步撞出的图像序号。 */
typedef struct {
  uint32_t Skip;
  uint32_t EmitCount;
  uint32_t Emit[VCS_MAX_PICS];
} VCS_HEVC_STEP;

/*
 * VCS_HEVC_OUTPUT 与 VCS_HEVC_STEP 各含一张 4096 项的待输出表（约 50 KB 与 16 KB），
 * 由调用方用 malloc 给，不放在线程栈上。
 */

static inline void
VcsHevcOutputInit (VCS_HEVC_OUTPUT *S, const VCS_HEVC_DPB_CFG *Cfg)
{
  memset (S, 0, sizeof (*S));
  if (Cfg != NULL) {
    S->Cfg = *Cfg;
  }
}

/* 撞出一张（C.5.2.4 的第 1、2 步）：取待输出图像里 POC 最小的一张，记进 Emit。 */
static inline int
VcsHevcBump (VCS_HEVC_OUTPUT *S, VCS_HEVC_STEP *Step)
{
  uint32_t Best = 0u;
  uint32_t I;

  if (S->PendingCount == 0u) {
    return VCS_ERR_STATE;
  }
  for (I = 1u; I < S->PendingCount; I++) {
    if (S->Pending[I].Poc < S->Pending[Best].Poc) {
      Best = I;
    }
  }
  if (Step->EmitCount >= VCS_MAX_PICS) {
    return VCS_ERR_SMALL;
  }
  Step->Emit[Step->EmitCount] = S->Pending[Best].Index;
  Step->EmitCount++;
  if ((Best + 1u) < S->PendingCount) {
    memmove (&S->Pending[Best], &S->Pending[Best + 1u],
             (size_t)(S->PendingCount - Best - 1u) * sizeof (S->Pending[0]));
  }
  S->PendingCount--;
  return VCS_OK;
}

/* 三个撞出条件是否成立。PreDecode 为 1 表示在 C.5.2.2（解码前）里判，多一条 DPB 满。 */
static inline int
VcsHevcNeedBump (const VCS_HEVC_OUTPUT *S, uint32_t PreDecode)
{
  uint32_t I;

  if (S->PendingCount > S->Cfg.MaxNumReorderPics) {
    return 1;
  }
  if (S->Cfg.LatencyEnabled != 0u) {
    for (I = 0u; I < S->PendingCount; I++) {
      if (S->Pending[I].LatencyCount >= S->Cfg.SpsMaxLatencyPictures) {
        return 1;
      }
    }
  }
  if ((PreDecode != 0u) && (S->PendingCount >= S->Cfg.MaxDecPicBuffering)) {
    return 1;
  }
  return 0;
}

/* 条件仍成立时反复撞出，直到都不成立。 */
static inline int
VcsHevcBumpWhile (VCS_HEVC_OUTPUT *S, VCS_HEVC_STEP *Step, uint32_t PreDecode)
{
  while (VcsHevcNeedBump (S, PreDecode) != 0) {
    int Rc = VcsHevcBump (S, Step);

    if (Rc != VCS_OK) {
      return Rc;
    }
  }
  return VCS_OK;
}

/* 撞出全部待输出图像：C.5.2.2 的 NoOutputOfPriorPicsFlag 为 0 的一支与码流结束时用。 */
static inline int
VcsHevcBumpAll (VCS_HEVC_OUTPUT *S, VCS_HEVC_STEP *Step)
{
  while (S->PendingCount != 0u) {
    int Rc = VcsHevcBump (S, Step);

    if (Rc != VCS_OK) {
      return Rc;
    }
  }
  return VCS_OK;
}

/*
 * 一张图像的输出过程：Index 是它在输入表里的序号。解码前按 C.5.2.2，解码后按 C.5.2.3，
 * 撞出按 C.5.2.4。Skip 为 1 时这一张不解码、不输出，DPB 与其余状态都不变。
 *
 * 本张的 NoRaslOutputFlag 取 Pic->NoRaslOutputFlag：那个值由建段（VcsHevcClosePicture）按
 * 8.1.3 算一次，这里不再按解码次序自己推一遍，两处因此不会给出不同的结论。调用方直接喂
 * 合成的图像序列时要自己按 8.1.3 填这个字段，不能不填。
 */
static inline int
VcsHevcOutputStep (VCS_HEVC_OUTPUT *S, const VCS_OUT_PIC *Pic, uint32_t Index,
                   VCS_HEVC_STEP *Step, VCS_ERR *Err)
{
  uint32_t Irap;
  int      Rc;

  VcsErrClear (Err);
  memset (Step, 0, sizeof (*Step));
  if (Index >= VCS_MAX_PICS) {
    VcsErrSet (Err, VCS_ERR_SMALL, "picture index", Index);
    return VCS_ERR_SMALL;
  }
  if (Pic->Kind == VCS_PIC_KIND_EOS) {
    /* EOS/EOB 不是图像：这一项只占一个位置，紧跟它的那张图像带着自己的标志来。 */
    return VCS_OK;
  }
  Irap = ((Pic->Kind == VCS_PIC_KIND_IDR) || (Pic->Kind == VCS_PIC_KIND_CRA) ||
          (Pic->Kind == VCS_PIC_KIND_BLA)) ? 1u : 0u;

  if (Irap != 0u) {
    uint32_t NoRasl = Pic->NoRaslOutputFlag;

    S->SkipRasl = NoRasl;
    if ((NoRasl != 0u) && (S->HasPicture != 0u)) {
      /* C.5.2.2：CRA 的 NoOutputOfPriorPicsFlag 一律为 1，其余按片头的标志。 */
      uint32_t Flag = (Pic->Kind == VCS_PIC_KIND_CRA) ? 1u : Pic->NoOutputOfPriorPicsFlag;

      if (Flag != 0u) {
        S->PendingCount = 0u; /* 清空，不输出 */
      } else {
        Rc = VcsHevcBumpAll (S, Step);
        if (Rc != VCS_OK) {
          VcsErrSet (Err, Rc, "bumping", Index);
          return Rc;
        }
      }
    }
  } else if ((Pic->Kind == VCS_PIC_KIND_RASL) && (S->SkipRasl != 0u)) {
    /* 8.3.3.1 的 NOTE：与 NoRaslOutputFlag 为 1 的 IRAP 关联的 RASL 不解码、不输出。 */
    Step->Skip = 1u;
    return VCS_OK;
  }
  /* SkipRasl 留到下一个 IRAP 再改：与 IRAP 关联的 RASL 是"解码次序在它之后、输出次序在它之前"
     的图，中间可以夹着 RADL 等非 RASL 的图（`NUT_A_ericsson_5` 的 BLA_W_LP 之后先有两张
     RADL，再是两张 RASL）。按非 RASL 图清掉它会让那两张 RASL 照常解码、照常输出。 */
  S->HasPicture = 1u;

  /* C.5.2.2：解码前。 */
  Rc = VcsHevcBumpWhile (S, Step, 1u);
  if (Rc != VCS_OK) {
    VcsErrSet (Err, Rc, "bumping", Index);
    return Rc;
  }

  /* C.5.2.3：解码后。 */
  if (Pic->PicOutputFlag != 0u) {
    uint32_t I;

    for (I = 0u; I < S->PendingCount; I++) {
      if (S->Pending[I].Poc > Pic->Poc) {
        S->Pending[I].LatencyCount++;
      }
    }
    if (S->PendingCount >= VCS_MAX_PICS) {
      VcsErrSet (Err, VCS_ERR_SMALL, "DPB count", S->PendingCount + 1u);
      return VCS_ERR_SMALL;
    }
    S->Pending[S->PendingCount].Index        = Index;
    S->Pending[S->PendingCount].Poc          = Pic->Poc;
    S->Pending[S->PendingCount].LatencyCount = 0u;
    S->PendingCount++;
  }
  Rc = VcsHevcBumpWhile (S, Step, 0u);
  if (Rc != VCS_OK) {
    VcsErrSet (Err, Rc, "bumping", Index);
    return Rc;
  }
  return VCS_OK;
}

/* 码流结束：撞出全部待输出图像。 */
static inline int
VcsHevcOutputFlush (VCS_HEVC_OUTPUT *S, VCS_HEVC_STEP *Step, VCS_ERR *Err)
{
  int Rc;

  VcsErrClear (Err);
  memset (Step, 0, sizeof (*Step));
  Rc = VcsHevcBumpAll (S, Step);
  if (Rc != VCS_OK) {
    VcsErrSet (Err, Rc, "bumping", 0u);
    return Rc;
  }
  return VCS_OK;
}

/*
 * 一次走完一段的次序：逐张调 VcsHevcOutputStep、末尾 VcsHevcOutputFlush，把撞出的序号按
 * 次序写进 Order（Cap 是它的项数）。跳过的 RASL 不占项。S 由调用方给（先调
 * VcsHevcOutputInit），同一步的中间结果写进 Step。
 */
static inline int
VcsHevcOutputOrder (VCS_HEVC_OUTPUT *S, VCS_HEVC_STEP *Step, const VCS_OUT_PIC *Pics,
                    uint32_t Count, uint32_t *Order, uint32_t Cap, uint32_t *OrderCount,
                    VCS_ERR *Err)
{
  uint32_t Out = 0u;
  uint32_t I;
  int      Rc = VCS_OK;

  VcsErrClear (Err);
  if (OrderCount != NULL) {
    *OrderCount = 0u;
  }
  if ((S == NULL) || (Step == NULL) || (Pics == NULL) || (Order == NULL)) {
    VcsErrSet (Err, VCS_ERR_STATE, "output order buffer", 0u);
    return VCS_ERR_STATE;
  }
  for (I = 0u; (I < Count) && (Rc == VCS_OK); I++) {
    uint32_t J;

    Rc = VcsHevcOutputStep (S, &Pics[I], I, Step, Err);
    for (J = 0u; (J < Step->EmitCount) && (Rc == VCS_OK); J++) {
      if (Out >= Cap) {
        VcsErrSet (Err, VCS_ERR_SMALL, "output order capacity", Cap);
        Rc = VCS_ERR_SMALL;
        break;
      }
      Order[Out] = Step->Emit[J];
      Out++;
    }
  }
  if (Rc == VCS_OK) {
    uint32_t J;

    Rc = VcsHevcOutputFlush (S, Step, Err);
    for (J = 0u; (J < Step->EmitCount) && (Rc == VCS_OK); J++) {
      if (Out >= Cap) {
        VcsErrSet (Err, VCS_ERR_SMALL, "output order capacity", Cap);
        Rc = VCS_ERR_SMALL;
        break;
      }
      Order[Out] = Step->Emit[J];
      Out++;
    }
  }
  if (OrderCount != NULL) {
    *OrderCount = Out;
  }
  return Rc;
}

/*
 * H.264 的段内 POC 输出次序：段在 IDR 处开始，排序键是（段号、POC、解码序号）。Order 写下
 * 解码序号，Cap 是它的项数；Seg 是调用方给的同长临时数组（存每张的段号）。第一张以外任一
 * IDR 的 no_output_of_prior_pics_flag 为 1 时回 VCS_ERR_PARSER（字段
 * "no_output_of_prior_pics_flag"、取值 1），不排序、OrderCount 为 0。
 */
static inline int
VcsH264OutputOrder (const VCS_OUT_PIC *Pics, uint32_t Count, uint32_t *Seg, uint32_t *Order,
                    uint32_t Cap, uint32_t *OrderCount, VCS_ERR *Err)
{
  uint32_t Segment = 0u;
  uint32_t I;
  int      First = 1;

  VcsErrClear (Err);
  if (OrderCount != NULL) {
    *OrderCount = 0u;
  }
  if ((Pics == NULL) || (Seg == NULL) || (Order == NULL)) {
    VcsErrSet (Err, VCS_ERR_STATE, "output order buffer", 0u);
    return VCS_ERR_STATE;
  }
  if ((Count > Cap) || (Count > VCS_MAX_PICS)) {
    VcsErrSet (Err, VCS_ERR_SMALL, "output order capacity", Cap);
    return VCS_ERR_SMALL;
  }
  for (I = 0u; I < Count; I++) {
    if (Pics[I].Kind == VCS_PIC_KIND_EOS) {
      Seg[I] = Segment;
      continue;
    }
    if (Pics[I].Kind == VCS_PIC_KIND_IDR) {
      if (First == 0) {
        if (Pics[I].NoOutputOfPriorPicsFlag != 0u) {
          VcsErrSet (Err, VCS_ERR_PARSER, "no_output_of_prior_pics_flag", 1u);
          return VCS_ERR_PARSER;
        }
        Segment++;
      }
      First = 0;
    }
    Seg[I] = Segment;
  }
  for (I = 0u; I < Count; I++) {
    Order[I] = I;
  }
  /* 插入排序：段号、POC 依次升序，POC 相同时按解码次序。 */
  for (I = 1u; I < Count; I++) {
    uint32_t Key = Order[I];
    uint32_t J = I;

    while (J > 0u) {
      uint32_t Prev = Order[J - 1u];
      int      Greater;

      if (Seg[Prev] != Seg[Key]) {
        Greater = (Seg[Prev] > Seg[Key]) ? 1 : 0;
      } else if (Pics[Prev].Poc != Pics[Key].Poc) {
        Greater = (Pics[Prev].Poc > Pics[Key].Poc) ? 1 : 0;
      } else {
        Greater = (Prev > Key) ? 1 : 0;
      }
      if (Greater == 0) {
        break;
      }
      Order[J] = Prev;
      J--;
    }
    Order[J] = Key;
  }
  if (OrderCount != NULL) {
    *OrderCount = Count;
  }
  return VCS_OK;
}

/* ---- H.264 的输出 DPB（附录 C.4） ------------------------------------------------------------------------------ */

/*
 * 帧缓冲数与一步里报出的单元数上限。H.264 的 DPB 大小不超过 16（表 A-1 的 MaxDpbMbs 为
 * 110400 以上的 level 取 16），等于表面池的块数；一步里撞出的单元不超过帧缓冲数，再多一个
 * "非参考图直接输出"的当前图像。
 */
#define VCS_H264_OUT_BUFS  16u
#define VCS_H264_OUT_UNITS (VCS_H264_OUT_BUFS + 1u)

/* 这一步的种类：不存在帧（C.4.2 的存入）或图像。 */
#define VCS_H264_OUT_KIND_PICTURE  0u
#define VCS_H264_OUT_KIND_NONEXIST 1u

/* 一个帧缓冲（C.4.1 的 frame buffer）：输出单元号、PicOrderCnt( )、两个标志与调用方挂的一项。
   Aux 由调用方定义与解释，本状态机只原样保存（文件建的段挂表面号，用来按参考 DPB 重算 Ref）。 */
typedef struct {
  uint32_t Unit; /* 输出单元号：调用方给，互补场对的两场同号 */
  int32_t  Poc;  /* 归零之后的 PicOrderCnt( )；帧与互补场对取两场较小值 */
  uint32_t Out;  /* 待输出（needed for output） */
  uint32_t Ref;  /* 仍被参考（unused for reference 的反） */
  uint32_t Aux;  /* 调用方挂的一项，本状态机不解释 */
} VCS_H264_OUT_BUF;

/* 输出 DPB。Buf[0..Count-1] 用着，Count 就是 DPB fullness；Init 时 Size 截到 1～16。 */
typedef struct {
  uint32_t         Size;
  uint32_t         Count;
  VCS_H264_OUT_BUF Buf[VCS_H264_OUT_BUFS];
} VCS_H264_OUTPUT;

/* 一步的输入。Unref 是"这一步之后不再被参考的单元号"表：调用方按参考 DPB 在标记（第 8.2.5
   节）之后报出，本状态机在 C.4.4 之前先清掉这些单元的参考位——标记在 C.4.4 与 C.4.5 之前做，
   所以同一步里就能把失去参考的帧缓冲清掉。 */
typedef struct {
  uint32_t        Kind; /* VCS_H264_OUT_KIND_* */
  uint32_t        Unit;
  int32_t         Poc;
  uint32_t        Ref; /* 本张是参考图 */
  uint32_t        Idr;
  uint32_t        NoOutputOfPriorPicsFlag;
  uint32_t        Mmco5;       /* 本张含 memory_management_control_operation 5 */
  uint32_t        SecondField; /* 本张是互补场对的第二场 */
  uint32_t        Aux;         /* 存进帧缓冲的一项，本状态机不解释 */
  const uint32_t *Unref;
  uint32_t        UnrefCount;
} VCS_H264_OUT_IN;

/* 一步的结果：撞出与直接输出的单元（按输出次序）、被丢弃的单元。 */
typedef struct {
  uint32_t EmitCount;
  uint32_t Emit[VCS_H264_OUT_UNITS];
  uint32_t DropCount;
  uint32_t Drop[VCS_H264_OUT_UNITS];
} VCS_H264_OUT_STEP;

static inline void
VcsH264OutputInit (VCS_H264_OUTPUT *S, uint32_t Size)
{
  memset (S, 0, sizeof (*S));
  if (Size == 0u) {
    Size = 1u;
  } else if (Size > VCS_H264_OUT_BUFS) {
    Size = VCS_H264_OUT_BUFS;
  }
  S->Size = Size;
}

/* 清掉「不待输出且不被参考」的帧缓冲（C.4.4 首段、C.4.2 的前一步），不输出。 */
static inline void
VcsH264OutPurge (VCS_H264_OUTPUT *S)
{
  uint32_t I = 0u;

  while (I < S->Count) {
    if ((S->Buf[I].Out == 0u) && (S->Buf[I].Ref == 0u)) {
      if ((I + 1u) < S->Count) {
        memmove (&S->Buf[I], &S->Buf[I + 1u], (size_t)(S->Count - I - 1u) * sizeof (S->Buf[0]));
      }
      S->Count--;
      continue;
    }
    I++;
  }
}

/* 取单元所在的帧缓冲；没有时回 Count。 */
static inline uint32_t
VcsH264OutFind (const VCS_H264_OUTPUT *S, uint32_t Unit)
{
  uint32_t I;

  for (I = 0u; I < S->Count; I++) {
    if (S->Buf[I].Unit == Unit) {
      return I;
    }
  }
  return S->Count;
}

/* 待输出帧缓冲里 PicOrderCnt( ) 最小的一个；没有待输出的帧缓冲时回 Count。 */
static inline uint32_t
VcsH264OutSmallest (const VCS_H264_OUTPUT *S)
{
  uint32_t Best = S->Count;
  uint32_t I;

  for (I = 0u; I < S->Count; I++) {
    if (S->Buf[I].Out == 0u) {
      continue;
    }
    if ((Best == S->Count) || (S->Buf[I].Poc < S->Buf[Best].Poc)) {
      Best = I;
    }
  }
  return Best;
}

static inline int
VcsH264OutEmit (VCS_H264_OUT_STEP *Step, uint32_t Unit)
{
  if (Step->EmitCount >= VCS_H264_OUT_UNITS) {
    return VCS_ERR_SMALL;
  }
  Step->Emit[Step->EmitCount] = Unit;
  Step->EmitCount++;
  return VCS_OK;
}

static inline int
VcsH264OutDrop (VCS_H264_OUT_STEP *Step, uint32_t Unit)
{
  if (Step->DropCount >= VCS_H264_OUT_UNITS) {
    return VCS_ERR_SMALL;
  }
  Step->Drop[Step->DropCount] = Unit;
  Step->DropCount++;
  return VCS_OK;
}

/*
 * 撞出一张（C.4.5.3）：取待输出帧缓冲里 PicOrderCnt( ) 最小的一个输出、记「不待输出」；它不
 * 被参考时清空这个帧缓冲。POC 相同时取缓冲表里靠前的一个（合规码流上不会相同）。没有待输出
 * 的帧缓冲时回 VCS_ERR_STATE：非参考图那一支在待输出撞空后直接输出，走不到这里；能走到的是
 * 参考图与不存在帧两款——它们经 VcsH264OutRoom 要一个空帧缓冲，而 DPB 已满、全部帧缓冲仍被
 * 参考且不待输出（调用方给的参考状态与输出状态不一致）。
 */
static inline int
VcsH264OutBump (VCS_H264_OUTPUT *S, VCS_H264_OUT_STEP *Step)
{
  uint32_t Best = VcsH264OutSmallest (S);
  int      Rc;

  if (Best >= S->Count) {
    return VCS_ERR_STATE;
  }
  Rc = VcsH264OutEmit (Step, S->Buf[Best].Unit);
  if (Rc != VCS_OK) {
    return Rc;
  }
  S->Buf[Best].Out = 0u;
  if (S->Buf[Best].Ref == 0u) {
    if ((Best + 1u) < S->Count) {
      memmove (&S->Buf[Best], &S->Buf[Best + 1u],
               (size_t)(S->Count - Best - 1u) * sizeof (S->Buf[0]));
    }
    S->Count--;
  }
  return VCS_OK;
}

/* 没有空帧缓冲时反复撞出（C.4.5.1、C.4.2）。 */
static inline int
VcsH264OutRoom (VCS_H264_OUTPUT *S, VCS_H264_OUT_STEP *Step)
{
  while (S->Count >= S->Size) {
    int Rc = VcsH264OutBump (S, Step);

    if (Rc != VCS_OK) {
      return Rc;
    }
  }
  return VCS_OK;
}

static inline int
VcsH264OutStore (VCS_H264_OUTPUT *S, uint32_t Unit, int32_t Poc, uint32_t Out, uint32_t Ref,
                 uint32_t Aux)
{
  if (S->Count >= VCS_H264_OUT_BUFS) {
    return VCS_ERR_SMALL;
  }
  S->Buf[S->Count].Unit = Unit;
  S->Buf[S->Count].Poc  = Poc;
  S->Buf[S->Count].Out  = Out;
  S->Buf[S->Count].Ref  = Ref;
  S->Buf[S->Count].Aux  = Aux;
  S->Count++;
  return VCS_OK;
}

/*
 * 一张图像（或一张不存在帧）的输出过程，次序按 C.4.1：C.4.2 的存入不存在帧、C.4.4 的移除、
 * C.4.5 的标记与存入。不存在帧由调用方按 C.4.2 逐个作为独立的一步喂进来（Kind 为 NONEXIST，
 * 在它所跟随的那张图像的那一步之前）。Err 的字段写对象名，取值写单元号或计数。
 */
static inline int
VcsH264OutputStep (VCS_H264_OUTPUT *S, const VCS_H264_OUT_IN *In, VCS_H264_OUT_STEP *Step,
                   VCS_ERR *Err)
{
  uint32_t I;
  int      Rc;

  VcsErrClear (Err);
  if (Step != NULL) {
    memset (Step, 0, sizeof (*Step));
  }
  if ((S == NULL) || (In == NULL) || (Step == NULL)) {
    VcsErrSet (Err, VCS_ERR_STATE, "output dpb", 0u);
    return VCS_ERR_STATE;
  }
  /* 标记（8.2.5）在 C.4.4 之前：这一步不再被参考的单元先清掉参考位。 */
  for (I = 0u; I < In->UnrefCount; I++) {
    uint32_t Buf = VcsH264OutFind (S, In->Unref[I]);

    if (Buf < S->Count) {
      S->Buf[Buf].Ref = 0u;
    }
  }

  if (In->Kind == VCS_H264_OUT_KIND_NONEXIST) {
    /* C.4.2：清掉不待输出且不被参考的帧缓冲，没有空帧缓冲时反复撞出，再存入。 */
    VcsH264OutPurge (S);
    Rc = VcsH264OutRoom (S, Step);
    if (Rc != VCS_OK) {
      VcsErrSet (Err, Rc, "bumping", In->Unit);
      return Rc;
    }
    Rc = VcsH264OutStore (S, In->Unit, In->Poc, 0u, 1u, In->Aux);
    if (Rc != VCS_OK) {
      VcsErrSet (Err, Rc, "DPB fullness", S->Count);
      return Rc;
    }
    return VCS_OK;
  }

  /* C.4.4：IDR 或含 MMCO5 时清空 DPB，其余只清掉不待输出且不被参考的帧缓冲。 */
  if ((In->Idr != 0u) || (In->Mmco5 != 0u)) {
    if ((In->Idr != 0u) && (In->NoOutputOfPriorPicsFlag != 0u)) {
      /* 全部清空，其中待输出的记为丢弃（不输出）。 */
      for (I = 0u; I < S->Count; I++) {
        if (S->Buf[I].Out == 0u) {
          continue;
        }
        Rc = VcsH264OutDrop (Step, S->Buf[I].Unit);
        if (Rc != VCS_OK) {
          VcsErrSet (Err, Rc, "dropped pictures", Step->DropCount);
          return Rc;
        }
      }
      S->Count = 0u;
    } else {
      VcsH264OutPurge (S);
      /* 反复撞出直到清空。标记已把参考全部取消（8.2.5.1 的 IDR 一支与命令 5），剩下的都是
         待输出的帧缓冲；仍被参考的（调用方报得不全）留在表里，不输出也不丢弃。 */
      while (VcsH264OutSmallest (S) < S->Count) {
        Rc = VcsH264OutBump (S, Step);
        if (Rc != VCS_OK) {
          VcsErrSet (Err, Rc, "bumping", In->Unit);
          return Rc;
        }
      }
      VcsH264OutPurge (S);
    }
  } else {
    VcsH264OutPurge (S);
  }

  /* C.4.5.1、C.4.5.2 首款：互补场对的第二场并入第一场的帧缓冲，帧缓冲的 POC 取两场较小值。
     并入之后这一对是「待输出」（首款对应的一支把整对记成待输出）：第一场那一项若已被撞出
     （待输出为 0）而仍被参考，并入时把待输出重新置上，否则这一对再也不会输出。 */
  if (In->SecondField != 0u) {
    uint32_t Buf = VcsH264OutFind (S, In->Unit);

    if (Buf < S->Count) {
      if (In->Ref != 0u) {
        S->Buf[Buf].Ref = 1u;
      }
      S->Buf[Buf].Out = 1u;
      if (In->Poc < S->Buf[Buf].Poc) {
        S->Buf[Buf].Poc = In->Poc;
      }
      return VCS_OK;
    }
  }

  if (In->Ref != 0u) {
    /* C.4.5.1：参考图，没有空帧缓冲时反复撞出，再存入并记待输出。 */
    Rc = VcsH264OutRoom (S, Step);
    if (Rc != VCS_OK) {
      VcsErrSet (Err, Rc, "bumping", In->Unit);
      return Rc;
    }
    Rc = VcsH264OutStore (S, In->Unit, In->Poc, 1u, 1u, In->Aux);
  } else {
    /* C.4.5.2：非参考图。有空帧缓冲时存入并记待输出；没有时，本张的 POC 小于全部待输出图像
       则直接输出（不占帧缓冲），否则撞出一张后重复本款。待输出的图像一个也没有时「小于全部
       待输出图像」空真成立，本张直接输出——这是 DPB 满、待输出却已撞空时唯一的出口。 */
    for (;;) {
      uint32_t Best;

      if (S->Count < S->Size) {
        Rc = VcsH264OutStore (S, In->Unit, In->Poc, 1u, 0u, In->Aux);
        break;
      }
      Best = VcsH264OutSmallest (S);
      if ((Best >= S->Count) || (In->Poc < S->Buf[Best].Poc)) {
        Rc = VcsH264OutEmit (Step, In->Unit);
        break;
      }
      Rc = VcsH264OutBump (S, Step);
      if (Rc != VCS_OK) {
        break;
      }
    }
  }
  if (Rc != VCS_OK) {
    VcsErrSet (Err, Rc, (Rc == VCS_ERR_SMALL) ? "DPB fullness" : "bumping", In->Unit);
    return Rc;
  }
  return VCS_OK;
}

/* 码流（或子段）结束：反复撞出直到没有待输出的帧缓冲。 */
static inline int
VcsH264OutputFlush (VCS_H264_OUTPUT *S, VCS_H264_OUT_STEP *Step, VCS_ERR *Err)
{
  VcsErrClear (Err);
  if (Step != NULL) {
    memset (Step, 0, sizeof (*Step));
  }
  if ((S == NULL) || (Step == NULL)) {
    VcsErrSet (Err, VCS_ERR_STATE, "output dpb", 0u);
    return VCS_ERR_STATE;
  }
  VcsH264OutPurge (S);
  while (VcsH264OutSmallest (S) < S->Count) {
    int Rc = VcsH264OutBump (S, Step);

    if (Rc != VCS_OK) {
      VcsErrSet (Err, Rc, "bumping", 0u);
      return Rc;
    }
  }
  return VCS_OK;
}

#endif /* VDECPROBE_CONFSEQ_H */
