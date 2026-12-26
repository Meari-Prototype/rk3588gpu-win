/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_conffile.h：一致性码流测试的建段、扫描与两种输出行。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 用途：把磁盘上的一段码流（Annex B、IVF、WebM）按容器认出格式，用 vdecprobe_confseq.h 的
 * 分帧与参数集表（H.264、H.265）或 WebM 拆包与超帧切分（VP9）或 IVF 帧表（AV1、VP8）或起始码
 * 走读（MPEG-1/2、MPEG-4 Part 2）建成"段"，
 * 再在电脑上逐帧过寄存器库（与 -dump 同一套从 0x20000000 起的假地址、同一条写表入口），
 * 给出这一段能否解析、库收不收、尺寸、位深、子段数、解码帧数与输出帧数。探针各格式组的
 * -file 解码与电脑上的 -scan 都用这一份；H.264 的 -file 解码用本文件的 VcfH264Prepare、H.265
 * 的用 VcfHevcPrepare 准备每一帧的 DXVA 输入，VP8 的用 vdecprobe_vp8.h 的 Vp8dFileFrame。
 * 段的结构沿用各组向量头的段结构（VDV_SEGMENT、VDVH_SEGMENT、VDV_VP9_FRAME、VPDA1_SEG
 * 的字段），另加"没有 CRC、按输出次序给 MD5"的标记（HasCrc 为 0）与输出次序表：
 *   - 子段（子段划分）：一段码流里编码尺寸、位深或色度格式在 IRAP（H.264 为 IDR）
 *     处变化时切成子段，每个子段各建一次解码缓冲；输出序号与整段 MD5 跨子段连续。
 *     VP9 的帧间变分辨率不切子段，段的宽高取全段最大值。
 *   - 输出次序：H.264 按附录 C.4 的输出过程（vdecprobe_confseq.h 的 VCS_H264_OUTPUT，由
 *     VcfH264OrderAndSplit 在建段时走一遍：参考 DPB 报出每步不再被参考的帧、输出 DPB 撞出与
 *     丢弃，得到输出单元的次序表与丢弃表）；H.265 按附录 C.5.2 的输出过程（VcsHevcOutputStep /
 *     VcsHevcOutputFlush），被跳过的 RASL 不占输出序号、也不建帧；VP9、AV1 按显示帧的解码次序。
 *   - 参数集：H.265 的 SPS、PPS 按"用到的定义"留存，同一 id 内容不同的再次定义各成一份，
 *     图像指向它激活时的那一份；H.264 是每张图像各存一份副本。段结束时释放全部留存与副本。
 *   - 段的缓冲由建段函数分配，VcfSegFree 释放；段名取文件名去掉扩展名。
 *
 * 结果分类表（每一段一个结论，写入 conformance/reference.md）：
 *   - unsupported：库或解析器因能力之外的取值拒绝（色度格式、位深、FMO、SP／SI 片、尺寸越界、
 *     profile、单色、参数集扩展、非 0 的 nuh_layer_id、使能缩放表却没有量化矩阵；VP8 的尺寸越界）。
 *   - parser：探针解析器的限制（H.264 的片数据分割与参数集缺失，H.265 的其余 UNSUPPORTED，
 *     H.265 的参考集推导与库的参考集拒绝（探针不模拟参考图像的标记），AV1 跳过增强层 OBU
 *     之后的输出帧数会少、增强层的 tile 组前面没有帧头）。
 *   - error：其余失败（码流损坏、容量不足、文件读不进来、frame_num 跳号而码流不允许、参考标记
 *     所指的图像找不到）。
 *   - fail：只在开发板上出现（输出与参照不同）；电脑上的扫描不解码，不产生 fail。
 *   每个拒绝、跳过与失败写一行原因：对象（段名）、字段与取值。
 *
 * 两种输出行（两种输出行）：
 *   CONF <名> codec=<h264|hevc|vp9|av1|mpeg1|mpeg2|mpeg4|vp8> result=<pass|fail|unsupported|parser|decoded>
 *        frames=<输出帧数>/<期望帧数或 -> first_bad=<输出序号或 -> md5=<整段>/<期望或 -> reason=<原因或 ->
 *   CONF-SCAN <名> codec=<…> result=<ok|unsupported|parser|error> size=<宽>x<高> bitdepth=<8|10>
 *        segments=<子段数> decode=<过库的帧数> output=<输出帧数> reason=<原因或 ->
 *   reason 之后到行尾都是原因，可含空格；十六进制一律小写；输出序号从 0 计；缺项写 -。
 *
 * -scan -regs 的写表行（-mem 时另有块图与表）：
 *   DUMP <段> frame <k>: entries=<条目数> addresses=<地址条目数>
 *   DUMP <段> frame <k>: entry <i> reg=0x<偏移> flags=0x<标志> value=0x<值>
 *        每个被库接受的帧一组，两种行与 -dump 的 H.264 两行逐字同形；-dump 的要点行不写。
 *        VP9 与 AV1 的 show_existing_frame 写一行 DUMP …: show_existing_frame; not submitted。
 *        HEVC 被跳过的 RASL 不写任何行（MPP 对它也不建作业）。
 *   DUMPMAP、DUMPMEM：与 -dump -mem 同形；块图只写第一个子段，表写在该帧最后一条 entry 之后。
 *   DUMPRPS <段> frame <k>: st_rps_idx=<n> ref_rps_idx=<RefRpsIdx> delta_rps=<deltaRps> num_delta=<d>
 *        used=<d+1 个 0/1> use_delta=<d+1 个 0/1> s0=<项> s1=<项>
 *        只在 -mem 的 HEVC 一支、第一个片段的片头显式给出短期集合且做帧间预测
 *        （short_term_ref_pic_set_sps_flag 为 0、inter_ref_pic_set_prediction_flag 为 1）的帧写，
 *        位于这一帧第一条 DUMPMEM 之前。取值是探针片头解析器读出的语法（7.4.8；n 是
 *        num_short_term_ref_pic_sets，两串标志按 j = 0..d 的次序），s0、s1 是探针按 SPS 原集合推出的
 *        本帧候选集合，每项 <DeltaPoc>:<UsedByCurrPic>，逗号分隔，空集写 -。对照台用它按 7.4.8
 *        核对被引用的集合。
 *   DUMPSTOP <段> at <r>: <原因>：停写处，r 是已写表的帧数（entries 行数）。扫描不是在第一个子段
 *        走完（结论不是 ok，或子段多于一个）时写，写在 CONF-SCAN 之前，此后本段不再写上面三类行。
 *
 * 边界：
 *   - 本文件是伞头：H.264、H.265、VP9、AV1 建段在 vdecprobe_confbuild.h，-scan 设备段在 vdecprobe_confscan.h
 *     （在 #ifndef VDECPROBE_CONFFILE_PURE 里），都只经本文件在原位置包含，包含方只包含本文件。
 *   - 建段与分类、两种行是纯函数（只依赖本模块的解析头与 libc），由 vdecprobe_test_conf_priv.h 单独
 *     包含（定义 VDECPROBE_CONFFILE_PURE 时编到段为止，不编过库的一段）。
 *   - 过库的一段用 vdecprobe_dump.h 的 VpDumpBlocks 与各格式的 -dump 内部函数（VpdhDumpBlocks、
 *     Vp9DumpBlocks、Vpda1DumpBlocks）与各组的写表入口，静默调用：不打印 DUMP 行、不改
 *     -dump 的输出。库的布局拒绝在调用这些函数之前自己先判一次，因此它们的失败行不会出现。
 *   - H.265 的每一帧解码前都要重解片头、推参考集、填 DXVA 两结构并排这一帧的码流：扫描与
 *     文件解码共用 VcfHevcPrepare，两者的库读数因此建立在同一套输入上。
 *   - 扫描不建设备、不提交作业、不要管理员，只读文件。
 *   - 程序输出的字符串用英文，注释用中文。
 */

#ifndef VDECPROBE_CONFFILE_H
#define VDECPROBE_CONFFILE_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vdecprobe_av1.h"       /* IVF 帧表、OBU、序列头 */
#include "vdecprobe_conf.h"      /* MD5 口径、容器嗅探、段名 */
#include "vdecprobe_confseq.h"   /* H.264、H.265 的分帧、参数集表与输出次序 */
#include "vdecprobe_hevcdpb.h"   /* H.265 的 DPB 移除与本帧参考表（与向量生成器共用） */
#include "vdecprobe_vp9.h"       /* 超帧切分、非压缩头、DXVA */
#include "vdecprobe_webm.h"      /* WebM 拆包 */
/* JPEG 的纯逻辑段：建段用 VpjFrameInfo 与 VpjFileReject（帧头概览与能力核对），过库的一段用
   VpjParse 与 VpjBuildFake。本文件的调用方要在包含它之前先包含 vdecprobe_jpeg.h：vdecprobe.c 先
   包含设备段的全文，vdecprobe_test_conf_priv.h 定义 VDECPROBE_JPEG_PURE 只包含纯逻辑段（下面这一行因此
   是取它的第二次包含，没有副作用）。 */
#include "vdecprobe_jpeg.h"

/* ---- 格式与结论 ------------------------------------------------------------------------------------------------ */

#define VCF_CODEC_H264 1u
#define VCF_CODEC_HEVC 2u
#define VCF_CODEC_VP9  3u
#define VCF_CODEC_AV1  4u
/* 旧格式：MPEG-1/2 与 MPEG-4 Part 2 的基本流。MPEG-1 与 MPEG-2 的区别在码流而不在命令行开关
   （首个序列头之后有没有序列扩展，ISO/IEC 13818-2 第 6.3.3 节），因此按码流取格式号。 */
#define VCF_CODEC_MPEG1 5u
#define VCF_CODEC_MPEG2 6u
#define VCF_CODEC_MPEG4 7u
/* VP8：libvpx 一致性码流的 .ivf 文件（fourcc VP80），逐帧的帧标记由 vdecprobe_vp8.h 走读。 */
#define VCF_CODEC_VP8   8u
/* JPEG：一份以 FF D8 起头的文件（-jpeg -file），一个文件一段一帧，帧头由 vdecprobe_jpeg.h 的
   VpjFrameInfo 走读，尺寸、分量、采样、扫描数与 SOF 由 VcfBuildJpeg 核能力。 */
#define VCF_CODEC_JPEG  9u

/* 一段的结论。与 CONF、CONF-SCAN 两种行的 result 字段一一对应：扫描不产生 fail，也不产生
   decoded（扫描不比对参照）；CONF 行的 decoded 表示两项参照都没给。 */
#define VCF_PASS        0u
#define VCF_FAIL        1u
#define VCF_UNSUPPORTED 2u
#define VCF_PARSER      3u
#define VCF_DECODED     4u
#define VCF_ERROR       5u

static inline const char *
VcfCodecName (uint32_t Codec)
{
  switch (Codec) {
  case VCF_CODEC_H264:
    return "h264";
  case VCF_CODEC_HEVC:
    return "hevc";
  case VCF_CODEC_VP9:
    return "vp9";
  case VCF_CODEC_AV1:
    return "av1";
  case VCF_CODEC_MPEG1:
    return "mpeg1";
  case VCF_CODEC_MPEG2:
    return "mpeg2";
  case VCF_CODEC_MPEG4:
    return "mpeg4";
  case VCF_CODEC_VP8:
    return "vp8";
  case VCF_CODEC_JPEG:
    return "jpeg";
  default:
    return "?";
  }
}

/* CONF 行的结论名。 */
static inline const char *
VcfResultName (uint32_t Result)
{
  switch (Result) {
  case VCF_PASS:
    return "pass";
  case VCF_FAIL:
    return "fail";
  case VCF_UNSUPPORTED:
    return "unsupported";
  case VCF_PARSER:
    return "parser";
  case VCF_DECODED:
    return "decoded";
  default:
    return "error";
  }
}

/* CONF-SCAN 行的结论名：通过记 ok，其余同名；fail 与 decoded 在扫描里不会出现，出现时按
   error 写出（扫描不解码，两者都说明这一步本身没有结论）。 */
static inline const char *
VcfScanResultName (uint32_t Result)
{
  if (Result == VCF_PASS) {
    return "ok";
  }
  if ((Result == VCF_UNSUPPORTED) || (Result == VCF_PARSER)) {
    return VcfResultName (Result);
  }
  return "error";
}

/* 旧格式的建段与 YUV 参照比较。放在这里是因为它要用上面四个格式号之后加的 VCF_CODEC_MPEG*、结论码
   VCF_*，以及 vdecprobe_conf.h 的 MD5 口径；建段本身是纯逻辑，测试与 -file、-scan 共用这一份。 */
#include "vdecprobe_conflegacy.h"

/* ---- 各库的原因码与分类 ---------------------------------------------------------------------------------------- */

/* 四个库的原因码取自 docs/video/decode-regs 下各格式的 reference.md。表里没有的码按"其余"归
   （fail 或 error），下面只列分类要用的那几个。 */

/* H.264 库（h264/reference.md 第 6 节）：判定次序是空指针、段大小、色度、两个位深、FMO。 */
#define VCF_H264_LIB_OK              0u
#define VCF_H264_LIB_CHROMA          4u
#define VCF_H264_LIB_LUMA_DEPTH      5u
#define VCF_H264_LIB_CHROMA_DEPTH    6u
#define VCF_H264_LIB_SLICE_GROUPS    7u
/* 缓冲布局拒绝了宽或高，即尺寸越界（vcodec_h264.h 的 VCODEC_H264_REJ_LAYOUT，值 16）。纯逻辑
   单测不包含库头，这里按其余几个码的做法写同值的常量；行距与对齐高度另由 REJ_STRIDE、
   REJ_HEIGHT 先核对。 */
#define VCF_H264_LIB_LAYOUT          16u

/* H.265 布局层（hevc/reference.md 第 1 节）与入口（第 9.8 节）。 */
#define VCF_HEVC_LAYOUT_OK           0u
#define VCF_HEVC_LAYOUT_SIZE_MIN     1u
#define VCF_HEVC_LAYOUT_SIZE_MAX     2u
#define VCF_HEVC_LAYOUT_BIT_DEPTH    3u
#define VCF_HEVC_LAYOUT_CTB          4u
#define VCF_HEVC_LIB_CHROMA          23u
#define VCF_HEVC_LIB_BIT_DEPTH       24u
#define VCF_HEVC_LIB_LAYOUT          25u
/* 缩放表使能却没有量化矩阵（库不做这套推导）与参考集表推不出（探针不模拟参考图像的标记）。 */
#define VCF_HEVC_LIB_SCALING         6u
#define VCF_HEVC_LIB_RPS             14u

/* VP9 布局层（vp9/reference.md 第 1 节）与入口（第 6 节）。 */
#define VCF_VP9_LAYOUT_SIZE_MIN      1u
#define VCF_VP9_LAYOUT_SIZE_MAX      2u
#define VCF_VP9_LAYOUT_BIT_DEPTH     3u
#define VCF_VP9_LIB_PROFILE          12u
#define VCF_VP9_LIB_BIT_DEPTH        13u
#define VCF_VP9_LIB_LAYOUT           21u

/* AV1 布局层（av1/reference.md 第 1 节）、入口（第 13 节）与后处理器格式。 */
#define VCF_AV1_LAYOUT_SIZE_MIN      1u
#define VCF_AV1_LAYOUT_SIZE_MAX      2u
#define VCF_AV1_LAYOUT_BIT_DEPTH     3u
#define VCF_AV1_LAYOUT_TILE_COLS     4u
#define VCF_AV1_LIB_PROFILE          3u
#define VCF_AV1_LIB_BIT_DEPTH        4u
#define VCF_AV1_LIB_CHROMA           5u
#define VCF_AV1_LIB_LAYOUT           8u
#define VCF_AV1_LIB_DECODER          21u

/* H.264 的库拒绝：色度格式、两个位深与 FMO 记为能力之外；缓冲布局拒绝宽或高是尺寸越界，
   按 conformance/reference.md 的分类表同样记 unsupported。其余（段大小、写表核对等）记 fail。 */
static inline uint32_t
VcfClassifyH264Lib (uint32_t Code)
{
  switch (Code) {
  case VCF_H264_LIB_OK:
    return VCF_PASS;
  case VCF_H264_LIB_CHROMA:
  case VCF_H264_LIB_LUMA_DEPTH:
  case VCF_H264_LIB_CHROMA_DEPTH:
  case VCF_H264_LIB_SLICE_GROUPS:
  case VCF_H264_LIB_LAYOUT:
    return VCF_UNSUPPORTED;
  default:
    return VCF_FAIL;
  }
}

/*
 * H.264 的探针解析拒绝（分帧的 VCS 码，以及扫描里经 VcsFromH264 换算的码）。判据：
 *   - 能力之外：色度格式、两个位深、FMO 与 SP／SI 片的 UNSUPPORTED 记 unsupported。片头解析在
 *     FMO 上回 UNSUPPORTED（VphParseSliceHeader，字段 "slice_header"），分帧在 SP、SI 片上回
 *     UNSUPPORTED（字段 "slice_type"）；其余字段的 UNSUPPORTED 也按能力之外的取值处理。
 *   - parser：片数据分割（NAL 类型 2、3、4，字段 "nal_unit_type"）是探针解析器的限制；片头引用
 *     的参数集不在表里也记 parser（探针不模拟参考图像的表）。
 *   - error：其余（截断、语法、范围、缓冲不足），以及 frame_num 跳号而
 *     gaps_in_frame_num_value_allowed_flag 为 0、参考标记所指的图像找不到（VCS_ERR_GAP、
 *     VCS_ERR_STATE）——一致性码流不会丢帧，出现这些说明码流不合规或探针的 DPB 与码流不一致。
 * Field 是 VCS_ERR 的字段名；Field 为 "nal_unit_type" 时按片数据分割记 parser。
 */
static inline uint32_t
VcfClassifyH264Parse (int Code, const char *Field)
{
  switch (Code) {
  case VCS_OK:
    return VCF_PASS;
  case VCS_ERR_PARSER:
  case VCS_ERR_MISSING:
    return VCF_PARSER;
  case VCS_ERR_UNSUPPORTED:
    if ((Field != NULL) && (strcmp (Field, "nal_unit_type") == 0)) {
      return VCF_PARSER;
    }
    return VCF_UNSUPPORTED;
  case VCS_ERR_GAP:
  case VCS_ERR_STATE:
    return VCF_ERROR;
  default:
    return VCF_ERROR;
  }
}

/*
 * H.264 的探针解码拒绝（VphDecodePictureEx 的返回码，不过 VcsFromH264：它是解码阶段的码，与
 * 分帧的 VCS 码不是一套）。判据：
 *   - 能力之外：色度不是 4:2:0 与 4:0:0、亮度位深不是 8 与 10、两个位深不同、单色而位深不是 8、
 *     FMO 非 0 时回 VPH_ERR_UNSUPPORTED（vdecprobe_h264.h 的 VphFormatSupported 与片组检查），
 *     记 unsupported。
 *   - 其余 UNSUPPORTED（表面号超出、SPS 与 PPS 不一致等探针自己的限制）：记 parser。
 *   - error：其余全部。其中 VPH_ERR_GAP 是 frame_num 跳号而 gaps_in_frame_num_value_allowed_flag
 *     为 0、VPH_ERR_STATE 是参考标记所指的图像找不到或长期下标不可用：一致性码流不会出现，
 *     记 error 并写出命令号、所指的图像号与 frame_num。
 */
static inline uint32_t
VcfClassifyH264Decode (int Code, const VPH_SPS *Sps, const VPH_PPS *Pps)
{
  if (Code == VPH_OK) {
    return VCF_PASS;
  }
  if (Code == VPH_ERR_UNSUPPORTED) {
    if ((VphFormatSupported (Sps) == 0) || (Pps->NumSliceGroupsMinus1 != 0u)) {
      return VCF_UNSUPPORTED;
    }
    return VCF_PARSER;
  }
  return VCF_ERROR;
}

/* VphDecodePicture 拒绝时写原因：它没有 Err 出参，能力之外的字段与取值直接从它的入参 SPS 与
   PPS 取（vdecprobe_h264.h 只在色度格式、两个位深与 FMO 非本驱动的取值上回 UNSUPPORTED）；
   其余码写返回码。字段的次序与 VphFormatSupported 的检查相同，取第一个不符的。 */
static inline void
VcfH264DecodeReason (char *Text, size_t Cap, uint32_t Frame, int Code,
                     const VPH_SPS *Sps, const VPH_PPS *Pps)
{
  const char *Field = NULL;
  uint32_t    Value = 0u;

  if (Code == VPH_ERR_UNSUPPORTED) {
    if ((Sps->ChromaFormatIdc != 0u) && (Sps->ChromaFormatIdc != 1u)) {
      Field = "chroma_format_idc";
      Value = Sps->ChromaFormatIdc;
    } else if ((Sps->BitDepthLumaMinus8 != 0u) && (Sps->BitDepthLumaMinus8 != 2u)) {
      Field = "bit_depth_luma_minus8";
      Value = Sps->BitDepthLumaMinus8;
    } else if (Sps->BitDepthChromaMinus8 != Sps->BitDepthLumaMinus8) {
      Field = "bit_depth_chroma_minus8";
      Value = Sps->BitDepthChromaMinus8;
    } else if ((Sps->ChromaFormatIdc == 0u) && (Sps->BitDepthLumaMinus8 != 0u)) {
      Field = "bit_depth_luma_minus8";
      Value = Sps->BitDepthLumaMinus8;
    } else if (Pps->NumSliceGroupsMinus1 != 0u) {
      Field = "num_slice_groups_minus1";
      Value = Pps->NumSliceGroupsMinus1;
    }
  }
  if (Field != NULL) {
    snprintf (Text, Cap, "frame %u: decode picture refused %s=%u (VPH_ERR_UNSUPPORTED)",
              (unsigned)Frame, Field, (unsigned)Value);
  } else {
    snprintf (Text, Cap, "frame %u: decode picture returned %d", (unsigned)Frame, Code);
  }
}

/* H.265 的探针解析拒绝：四个参数集扩展标志与非 0 的 nuh_layer_id 记 unsupported，其余
   UNSUPPORTED 记 parser；截断、语法、范围、DPB 状态记 error（DPB 状态在扫描里是解析器
   与码流不一致，仍记 error，与开发板上的 engine 判定无关）。 */
static inline uint32_t
VcfClassifyHevcParse (int Code, const char *Field)
{
  if (Code == VCS_OK) {
    return VCF_PASS;
  }
  if (Code == VCS_ERR_UNSUPPORTED) {
    if ((Field != NULL) &&
        ((strcmp (Field, "nuh_layer_id") == 0) ||
         (strcmp (Field, "sps_range_extension_flag") == 0) ||
         (strcmp (Field, "sps_multilayer_extension_flag") == 0) ||
         (strcmp (Field, "sps_3d_extension_flag") == 0) ||
         (strcmp (Field, "sps_scc_extension_flag") == 0) ||
         (strcmp (Field, "pps_range_extension_flag") == 0) ||
         (strcmp (Field, "pps_multilayer_extension_flag") == 0) ||
         (strcmp (Field, "pps_3d_extension_flag") == 0) ||
         (strcmp (Field, "pps_scc_extension_flag") == 0))) {
      return VCF_UNSUPPORTED;
    }
    return VCF_PARSER;
  }
  return VCF_ERROR;
}

/* H.265 的库拒绝：色度格式、位深、尺寸越界（布局层，含入口的 LAYOUT）与缩放表使能却没有
   量化矩阵记 unsupported；参考集表推不出记 parser（探针不模拟参考图像的标记，与驱动的
   能力无关）；其余（片表次序、码流容量、写表核对等）记 fail。LayoutCode 是布局层的原因码。 */
static inline uint32_t
VcfClassifyHevcLib (uint32_t Code, uint32_t LayoutCode)
{
  switch (Code) {
  case 0u:
    return VCF_PASS;
  case VCF_HEVC_LIB_CHROMA:
  case VCF_HEVC_LIB_BIT_DEPTH:
  case VCF_HEVC_LIB_LAYOUT:
  case VCF_HEVC_LIB_SCALING:
    return VCF_UNSUPPORTED;
  case VCF_HEVC_LIB_RPS:
    return VCF_PARSER;
  default:
    break;
  }
  switch (LayoutCode) {
  case VCF_HEVC_LAYOUT_SIZE_MIN:
  case VCF_HEVC_LAYOUT_SIZE_MAX:
  case VCF_HEVC_LAYOUT_BIT_DEPTH:
  case VCF_HEVC_LAYOUT_CTB:
    return VCF_UNSUPPORTED;
  default:
    return VCF_FAIL;
  }
}

/* VP9 的库拒绝：profile 不是 0、2，位深不是 8、10，尺寸越界记为能力之外；其余记 fail。 */
static inline uint32_t
VcfClassifyVp9Lib (uint32_t Code, uint32_t LayoutCode)
{
  switch (Code) {
  case 0u:
    return VCF_PASS;
  case VCF_VP9_LIB_PROFILE:
  case VCF_VP9_LIB_BIT_DEPTH:
  case VCF_VP9_LIB_LAYOUT:
    return VCF_UNSUPPORTED;
  default:
    break;
  }
  switch (LayoutCode) {
  case VCF_VP9_LAYOUT_SIZE_MIN:
  case VCF_VP9_LAYOUT_SIZE_MAX:
  case VCF_VP9_LAYOUT_BIT_DEPTH:
    return VCF_UNSUPPORTED;
  default:
    return VCF_FAIL;
  }
}

/* VP9 的探针解析拒绝：头里的 profile 不是 0、2 记 unsupported（Vpp9ParseHeader 的
   "profile"），其余记 error。 */
static inline uint32_t
VcfClassifyVp9Parse (int Code, const char *Field)
{
  if (Code == VPP9_OK) {
    return VCF_PASS;
  }
  if ((Code == VPP9_ERR_UNSUPPORTED) && (Field != NULL) && (strcmp (Field, "profile") == 0)) {
    return VCF_UNSUPPORTED;
  }
  return VCF_ERROR;
}

/* AV1 的库拒绝：profile 不是 0，位深不是 8、10，单色或不是 4:2:0，尺寸与 tile 列数越界
   记为能力之外；其余记 fail。 */
static inline uint32_t
VcfClassifyAv1Lib (uint32_t Code, uint32_t LayoutCode)
{
  switch (Code) {
  case 0u:
    return VCF_PASS;
  case VCF_AV1_LIB_PROFILE:
  case VCF_AV1_LIB_BIT_DEPTH:
  case VCF_AV1_LIB_CHROMA:
  case VCF_AV1_LIB_LAYOUT:
  case VCF_AV1_LIB_DECODER:
    return VCF_UNSUPPORTED;
  default:
    break;
  }
  switch (LayoutCode) {
  case VCF_AV1_LAYOUT_SIZE_MIN:
  case VCF_AV1_LAYOUT_SIZE_MAX:
  case VCF_AV1_LAYOUT_BIT_DEPTH:
  case VCF_AV1_LAYOUT_TILE_COLS:
    return VCF_UNSUPPORTED;
  default:
    return VCF_FAIL;
  }
}

/* AV1 的探针解析拒绝：序列头的 profile 不是 0、单色、不是 4:2:0 记 unsupported，其余记 error。 */
static inline uint32_t
VcfClassifyAv1Parse (int Code, const char *Field)
{
  if (Code == VPA_OK) {
    return VCF_PASS;
  }
  if (Code == VPA_ERR_PROFILE) {
    return VCF_UNSUPPORTED;
  }
  if ((Field != NULL) &&
      ((strcmp (Field, "mono_chrome") == 0) || (strcmp (Field, "subsampling_x") == 0) ||
       (strcmp (Field, "subsampling_y") == 0))) {
    return VCF_UNSUPPORTED;
  }
  return VCF_ERROR;
}

/* AV1 遍历（Vpda1Walk）的失败：序列头在能力之外（profile 不是 0、单色、不是 4:2:0）记
   unsupported，其余遍历失败（三层的长度、OBU 的次序与长度、帧头与 tile 组的语法、建帧）记
   error。 */
static inline uint32_t
VcfClassifyAv1Walk (const char *Why)
{
  if (Why == NULL) {
    return VCF_ERROR;
  }
  if (strstr (Why, "NumTiles=") != NULL) {
    return VCF_UNSUPPORTED;   /* tile 数超过库的 tile 信息块（128 项） */
  }
  if ((strstr (Why, "sequence header failed at mono_chrome") != NULL) ||
      (strstr (Why, "sequence header failed at subsampling_x") != NULL) ||
      (strstr (Why, "sequence header failed at subsampling_y") != NULL) ||
      (strstr (Why, "sequence header failed at seq_profile") != NULL)) {
    return VCF_UNSUPPORTED;
  }
  return VCF_ERROR;
}

/* ---- 两种输出行 ------------------------------------------------------------------------------------------------ */

/* CONF 行。Frames 是输出帧数，Expected 是期望帧数（HasExpected 为 0 时写 -）；FirstBad 是
   第一张错帧的输出序号（VCF_NO_INDEX 时写 -）；Md5 是算得的整段摘要（NULL 时写 -），
   ExpectedMd5 是期望的整段摘要（NULL 时写 -）；Reason 为 NULL 时写 -。 */
typedef struct {
  const char *Name;
  uint32_t    Codec;
  uint32_t    Result;
  uint32_t    Frames;
  int         HasExpected;
  uint32_t    Expected;
  uint32_t    FirstBad;
  const char *Md5;
  const char *ExpectedMd5;
  const char *Reason;
} VCF_CONF;

#define VCF_NO_INDEX 0xFFFFFFFFu

static inline void
VcfWriteConf (const VCF_CONF *C)
{
  printf ("CONF %s codec=%s result=%s frames=%u/", (C->Name != NULL) ? C->Name : "?",
          VcfCodecName (C->Codec), VcfResultName (C->Result), (unsigned)C->Frames);
  if (C->HasExpected != 0) {
    printf ("%u", (unsigned)C->Expected);
  } else {
    printf ("-");
  }
  if (C->FirstBad != VCF_NO_INDEX) {
    printf (" first_bad=%u", (unsigned)C->FirstBad);
  } else {
    printf (" first_bad=-");
  }
  printf (" md5=%s/%s reason=%s\n", (C->Md5 != NULL) ? C->Md5 : "-",
          (C->ExpectedMd5 != NULL) ? C->ExpectedMd5 : "-", (C->Reason != NULL) ? C->Reason : "-");
}

/* CONF-SCAN 行。Width、Height、BitDepth 为 0 时写 -（建段失败、还不知道尺寸）。 */
typedef struct {
  const char *Name;
  uint32_t    Codec;
  uint32_t    Result;
  uint32_t    Width;
  uint32_t    Height;
  uint32_t    BitDepth;
  uint32_t    Segments;
  uint32_t    Decode;
  uint32_t    Output;
  const char *Reason;
} VCF_SCAN_LINE;

static inline void
VcfWriteScanLine (const VCF_SCAN_LINE *L)
{
  printf ("CONF-SCAN %s codec=%s result=%s ", (L->Name != NULL) ? L->Name : "?",
          VcfCodecName (L->Codec), VcfScanResultName (L->Result));
  if ((L->Width != 0u) && (L->Height != 0u)) {
    printf ("size=%ux%u ", (unsigned)L->Width, (unsigned)L->Height);
  } else {
    printf ("size=- ");
  }
  if (L->BitDepth != 0u) {
    printf ("bitdepth=%u ", (unsigned)L->BitDepth);
  } else {
    printf ("bitdepth=- ");
  }
  printf ("segments=%u decode=%u output=%u reason=%s\n", (unsigned)L->Segments, (unsigned)L->Decode,
          (unsigned)L->Output, (L->Reason != NULL) ? L->Reason : "-");
}

/* ---- 段：公共头 ------------------------------------------------------------------------------------------------ */

/* 一个段里最多几张图像（分帧结果的上限，与 VCS_MAX_PICS 同档）。 */
#define VCF_MAX_PICS VCS_MAX_PICS

/* 四种格式共用的段头：段名、格式、首帧的可见与编码尺寸、位深、帧数与子段数、码流的私有
   拷贝。Width、Height 是首帧裁剪后的可见尺寸（VP9、AV1 是全段最大值），CodedWidth、
   CodedHeight 是编码尺寸（H.264、H.265 按宏块或 SPS 的 pic_*_in_luma_samples）。
   HasCrc 为 0：本段没有逐帧 CRC32（文件建的段按输出次序给 MD5）。 */
typedef struct {
  uint32_t Codec;
  char     Name[128];
  uint32_t Width;
  uint32_t Height;
  uint32_t CodedWidth;
  uint32_t CodedHeight;
  uint32_t BitDepth;
  uint32_t FrameCount;   /* 解码序的图像数（VP9、AV1 是提交帧数） */
  uint32_t OutputCount;  /* 输出序的帧数 */
  uint32_t SubSegments;  /* 子段数，至少 1 */
  uint32_t HasCrc;
  uint8_t *Data;         /* 整段码流的私有拷贝，VcfSegFree 释放 */
  size_t   Bytes;
} VCF_COMMON;

/* ---- H.264 的段 ------------------------------------------------------------------------------------------------ */

/* 一张图像：分帧给出的字段，Slices 指向本段的片位置表。分帧给出的 Sps、Pps 指向按 id 存的
   参数集表，同一 id 再次定义会覆盖同一项，因此这里存这一张激活的参数集的副本；收集时把
   Pic.Sps、Pic.Pps 指回副本。 */
typedef struct {
  VCS_PICTURE Pic;       /* Slices 指向 Seg->Slices 里这一段；Sps、Pps 指向下面的副本 */
  uint32_t    SliceFirst;
  VPH_SPS     Sps;       /* 这一张激活的序列参数集 */
  VPH_PPS     Pps;       /* 这一张激活的图像参数集 */
} VCF_H264_PIC;

/* ---- H.264 的输出帧：并场对 ------------------------------------------------------------------------------------ */

/* 一张解码序图像在并场对时要看的几项。分帧给出的 VCS_PICTURE 没有 frame_num（7.4.1.2.4 的判据只在
   分帧内部用），补场对要按它判"同一帧的两场"，因此从这一张的第一片重读一次片头。 */
typedef struct {
  uint32_t FrameNum;
  uint32_t IdrPicId;
  uint32_t Field;      /* field_pic_flag */
  uint32_t Bottom;     /* bottom_field_flag */
  uint32_t Ref;        /* nal_ref_idc 不为 0 */
} VCF_H264_FIELD;

/* 一个输出帧（输出单元）：一张帧图、同一帧的两场（First 与 Second），或一个不成对的场。Poc 是输出
   次序的键（附录 C.4 的 PicOrderCnt( )）：帧图与场对都取两场 POC 的较小值，单个场取它自己的场
   POC。场对的第二场写第一场那块表面（Surface），第二场解完之后才哈希整帧。Width、Height 是这一帧
   裁剪后的可见尺寸。 */
typedef struct {
  uint32_t First;
  uint32_t Second;     /* VCF_NO_INDEX = 没有第二场 */
  uint32_t Sub;
  uint32_t Surface;
  uint32_t Width;
  uint32_t Height;
  int32_t  Poc;
  int      Have;
  int      LoneField;  /* 1 = 不成对的场，按一帧输出 */
} VCF_H264_UNIT;

typedef struct {
  VCF_COMMON        C;
  VCS_H264_PARAMS  *Params;     /* 参数集表；每张图像的 Sps、Pps 指向它 */
  VCF_H264_PIC     *Pic;        /* 解码序 */
  VCS_SLICE_RANGE  *Slices;     /* 全部图像的全部片位置 */
  uint32_t          SliceTotal;
  uint32_t         *Output;     /* 输出次序的输出单元号，OutputUnits 项 */
  uint32_t          OutputUnits; /* 输出单元的个数，也就是 Output 的项数 */
  uint32_t         *SubStart;   /* 每个子段的第一张图像，SubSegments 项 */
  uint32_t         *SubOf;      /* 每张图像的子段号，FrameCount 项 */
  VCF_H264_UNIT    *Units;      /* 输出单元表，UnitCount 项 */
  uint32_t          UnitCount;  /* 输出单元数：帧图、场对与不成对的场各一个 */
  uint32_t         *UnitOf;     /* 每张图像所属的输出单元，FrameCount 项 */
  uint8_t          *Dropped;    /* 每个输出单元是否被 C.4.4 丢弃，UnitCount 项 */
  uint32_t         *NonExist;   /* 每张图像之前新加的不存在帧数，FrameCount 项 */
  char              UnitsNote[256]; /* 不成对的场的说明，没有时为空 */
  uint32_t          OrderFallback; /* 1 = 走读中途停下过，Output 与 Dropped 退回解码次序 */
} VCF_H264_SEG;

/* 一张图像的第一片重解一次片头，取并场对要用的 frame_num 与 idr_pic_id。片头用新入口读（含 MMCO
   的片也能读全，命令表本身不需要，分帧已经交下来一份）。分帧能走完这一段时这里不会失败；失败时
   写一行原因。返回 1 = 成功。 */
static inline int
VcfH264FieldInfo (const VCF_H264_SEG *Seg, uint32_t Frame, uint8_t *Rbsp, VCF_H264_FIELD *Out,
                  char *Why, size_t Cap)
{
  const VCS_PICTURE     *Pic = &Seg->Pic[Frame].Pic;
  const VPH_SPS         *Sps = (const VPH_SPS *)Pic->Sps;
  const VPH_PPS         *Pps = (const VPH_PPS *)Pic->Pps;
  const VCS_SLICE_RANGE *R;
  const uint8_t         *Nal;
  size_t                 StartBytes;
  VPH_SLICE              Slice;
  VPH_MARKING            Marking;
  int                    Rc;

  memset (Out, 0, sizeof (*Out));
  if (Pic->SliceCount == 0u) {
    snprintf (Why, Cap, "frame %u has no slice", (unsigned)Frame);
    return 0;
  }
  R  = &Pic->Slices[0];
  Nal = Seg->C.Data + R->StartCode;
  StartBytes = (Nal[2] == 1u) ? 3u : 4u;
  Rc = VphParseSliceHeaderNalEx (Nal + StartBytes, (size_t)R->Bytes - StartBytes, Rbsp, Seg->C.Bytes + 1u,
                                 Sps, Pps, (uint32_t)R->StartCode, (uint32_t)R->Bytes, &Slice, &Marking);
  if (Rc != VPH_OK) {
    snprintf (Why, Cap, "frame %u: the first slice header returned %d", (unsigned)Frame, Rc);
    return 0;
  }
  Out->FrameNum = Slice.FrameNum;
  Out->IdrPicId = Slice.IdrPicId;
  Out->Field    = Slice.FieldPicFlag;
  Out->Bottom   = Slice.BottomFieldFlag;
  Out->Ref      = Slice.RefPicFlag;
  return 1;
}

/* 一场自己的 POC：顶场取 TopFieldOrderCnt（分帧给出的 Poc），底场取 BottomFieldOrderCnt。 */
static inline int32_t
VcfH264FieldPoc (const VCS_PICTURE *Pic, const VCF_H264_FIELD *F)
{
  return (F->Bottom != 0u) ? Pic->BottomFieldOrderCnt : Pic->Poc;
}

/* 参考标记的命令表里有没有 memory_management_control_operation 5（第 8.2.5.4.5 节：全部参考取消、
   长期下标清零，第 3.37 节据此判定同一帧不能有第二场）。 */
static inline int
VcfH264HasMmco5 (const VPH_MARKING *Marking)
{
  uint32_t I;

  for (I = 0u; I < Marking->Count; I++) {
    if (Marking->Cmd[I].Op == 5u) {
      return 1;
    }
  }
  return 0;
}

/*
 * 把解码序的图像并成输出帧：场编码的码流（field_pic_flag = 1）里，同一 frame_num、
 * 同一 PPS、同为参考或同为非参考、一顶一底、连续解码的顶/底场对并成一个输出帧（H.264 的互补场对，
 * 3.36、3.37）。第二场按定义不是 IDR 图，因此 IDR 帧的第一场是 IDR、第二场是同帧的非 IDR 场也算
 * 一对（CVPA1_TOSHIBA_B 的 IDR 帧就是这样）。第二场的参考标记里带 memory_management_control_
 * operation 5 时不并（第 3.37 节：含 MMCO5 的图像之后不能有同一帧的第二场，这样的两场不是互补
 * 参考场对）。帧 POC 取两场 POC 的较小值，第二场解完之后才哈希整帧。单个不成对的场按一帧输出，
 * LoneField 记 1，调用方写一行说明；MBAFF（帧编码内的宏块对）是帧图，按一帧处理。返回输出帧数；
 * 表装不下时写原因并回 VCF_NO_INDEX。
 */
static inline uint32_t
VcfH264Units (const VCF_H264_SEG *Seg, const VCF_H264_FIELD *F, VCF_H264_UNIT *Out, uint32_t Cap,
              char *Note, size_t NoteCap)
{
  uint32_t Count = Seg->C.FrameCount;
  uint32_t I = 0u;
  uint32_t N = 0u;
  uint32_t Lone = 0u;

  while (I < Count) {
    const VCS_PICTURE *Pic = &Seg->Pic[I].Pic;
    const VPH_SPS     *Sps = (const VPH_SPS *)Pic->Sps;

    if (N >= Cap) {
      snprintf (Note, NoteCap, "the output table holds %u frame(s) and the stream has %u", (unsigned)Cap,
                (unsigned)Count);
      return VCF_NO_INDEX;
    }
    memset (&Out[N], 0, sizeof (Out[N]));
    Out[N].First  = I;
    Out[N].Second = VCF_NO_INDEX;
    Out[N].Sub    = Seg->SubOf[I];
    Out[N].Width  = Sps->Width;
    Out[N].Height = Sps->Height;
    if (F[I].Field == 0u) {
      Out[N].Poc = Pic->Poc;
      N++;
      I++;
      continue;
    }
    if (((I + 1u) < Count) && (F[I + 1u].Field != 0u) && (F[I + 1u].FrameNum == F[I].FrameNum) &&
        (F[I + 1u].Ref == F[I].Ref) && (Seg->Pic[I + 1u].Pic.Idr == 0u) &&
        (Seg->Pic[I + 1u].Pic.PpsId == Pic->PpsId) &&
        (F[I + 1u].Bottom != F[I].Bottom) && (Seg->SubOf[I + 1u] == Seg->SubOf[I]) &&
        (VcfH264HasMmco5 (&Seg->Pic[I + 1u].Pic.Marking) == 0)) {
      int32_t Own = VcfH264FieldPoc (Pic, &F[I]);
      int32_t Next = VcfH264FieldPoc (&Seg->Pic[I + 1u].Pic, &F[I + 1u]);

      Out[N].Second = I + 1u;
      Out[N].Poc    = (Own < Next) ? Own : Next;
      N++;
      I += 2u;
      continue;
    }
    Out[N].Poc       = VcfH264FieldPoc (Pic, &F[I]);
    Out[N].LoneField = 1;
    Lone++;
    N++;
    I++;
  }
  if (Lone != 0u) {
    snprintf (Note, NoteCap, "%u field picture(s) had no complementary field of the same frame_num and PPS "
              "next in decoding order; each is output as one frame", (unsigned)Lone);
  } else {
    Note[0] = '\0';
  }
  return N;
}

/* ---- H.265 的段 ------------------------------------------------------------------------------------------------ */

/* 一张图像：分帧给出的字段，Slices 指向本段的片位置表。Pic.Sps 与 Pic.Pps 指向本段留存的
   定义，SpsDef、PpsDef 是它们在 SpsDefs、PpsDefs 里的下标，不是分帧参数集表里的项。 */
typedef struct {
  VCS_PICTURE       Pic;
  uint32_t          SliceFirst;
  uint32_t          Skip;       /* 1 = 与 NoRaslOutputFlag 为 1 的 IRAP 关联的 RASL，不解码 */
  uint32_t          SpsDef;     /* 这一张的 SPS 在 SpsDefs 里的下标 */
  uint32_t          PpsDef;     /* 这一张的 PPS 在 PpsDefs 里的下标 */
} VCF_HEVC_PIC;

/* 一份留存的 H.265 参数集定义。分帧的参数集表按 id 存，同一 id 再次定义会覆盖同一项；内容
   不同的再次定义另存一份，图像指向它激活时的那一份。VPS 的取值不影响解码，表里只有 id，
   不需要留存。 */
typedef struct {
  HPHE_SPS Sps;
} VCF_HEVC_SPS_DEF;

typedef struct {
  HPHE_PPS Pps;
} VCF_HEVC_PPS_DEF;

typedef struct {
  VCF_COMMON        C;
  VCS_HEVC_PARAMS  *Params;
  VCF_HEVC_PIC     *Pic;
  VCF_HEVC_SPS_DEF *SpsDefs;    /* 各 id 留存的定义，VcfHevcFree 释放 */
  uint32_t          SpsDefCount;
  VCF_HEVC_PPS_DEF *PpsDefs;
  uint32_t          PpsDefCount;
  VCS_SLICE_RANGE  *Slices;
  uint32_t          SliceTotal;
  uint32_t         *Output;
  uint32_t         *SubStart;
  uint32_t         *SubOf;
  uint32_t          CtbLog2;
  uint32_t          ProfileIdc;
} VCF_HEVC_SEG;

/* ---- VP9 的段 -------------------------------------------------------------------------------------------------- */

/* 沿用向量头的帧结构：Data 指向 C.Data，ShowExisting、ShowFrame 说明这一帧显示与否。 */
typedef struct {
  VCF_COMMON          C;
  VDV_VP9_FRAME      *Frames;   /* 解码序 */
  uint32_t            Profile;
} VCF_VP9_SEG;

/* ---- AV1 的段 -------------------------------------------------------------------------------------------------- */

/* -obu 给出的 OBU 封装取值与 VPA_UNIT_KIND 相同：未给出时为 0（VPA_UNIT_IVF），按文件头认
   IVF 与 Matroska；VPA_UNIT_ANNEXB 与 VPA_UNIT_SECTION5 由参数给出。 */
typedef struct {
  VCF_COMMON        C;
  VPA_TIME_UNIT    *Units;          /* 时间单元表：建段时一次切好 */
  uint32_t          UnitCount;      /* 时间单元数 */
  uint32_t          UnitKind;       /* VPA_UNIT_IVF、VPA_UNIT_ANNEXB、VPA_UNIT_SECTION5、VPA_UNIT_MATROSKA */
  uint32_t          DisplayCount;   /* 显示帧数，等于 .md5 的条数（没有参照时为解析得出的数） */
  uint32_t         *SubStart;       /* 子段表：SubCount + 1 项，各项是本子段第一个时间单元的下标 */
  uint32_t         *SubBitDepth;    /* 各子段第一个序列头的位深 */
  uint32_t         *SubFrames;      /* 各子段提交的帧数 */
  uint32_t         *SubDisplay;     /* 各子段输出的帧数 */
  uint32_t          SubCount;       /* 子段数：序列头之间的位深变化时切 */
  uint32_t          Dropped;        /* 按操作点 0 丢弃的 OBU 个数 */
} VCF_AV1_SEG;

/* ---- 旧格式的段（MPEG-1/2 与 MPEG-4 Part 2 的基本流） ------------------------------------------------------- */

/* 公共头加建段结果。码流的私有拷贝放在公共头的 Data，VcfSegFree 释放；C.Codec 是码流的格式号
   （mpeg1、mpeg2 或 mpeg4），前两个不是命令行开关决定的那个，MPEG-4 恒为 mpeg4。M2 与 M4 两份只有
   按 C.Codec 指明的那一份有效（MPEG-1/2 建 M2，MPEG-4 Part 2 建 M4）。 */
typedef struct {
  VCF_COMMON C;
  VCL_M2_SEG M2;
  VCL_M4_SEG M4;
} VCF_MPEG_SEG;

/* VP8 的段：公共头加 vdecprobe_vp8.h 的逐帧表与子段表（VP8H_FILE_SEG）。码流的私有拷贝放在
   公共头的 Data，VcfSegFree 释放；V8.Ivf 指回它。 */
typedef struct {
  VCF_COMMON    C;
  VP8H_FILE_SEG V8;
} VCF_VP8_SEG;

/* JPEG 的段：公共头加 vdecprobe_jpeg.h 的帧头概览（VPJ_FRAME_INFO）。一个文件一段一帧，没有子段表；
   码流的私有拷贝放在公共头的 Data，VcfSegFree 释放。段的宽高取 SOF 的显示尺寸，编码尺寸按 16 取整
   （硬件按 align16 写输出）。 */
typedef struct {
  VCF_COMMON    C;
  VPJ_FRAME_INFO Frame;
} VCF_JPEG_SEG;

/* 七种段共用一次分配：只有 Codec 指明的那一份有效。 */
typedef struct {
  uint32_t     Codec;
  VCF_H264_SEG H264;
  VCF_HEVC_SEG Hevc;
  VCF_VP9_SEG  Vp9;
  VCF_AV1_SEG  Av1;
  VCF_MPEG_SEG Mpeg;
  VCF_VP8_SEG  Vp8;
  VCF_JPEG_SEG Jpeg;
} VCF_SEG;

/* ---- 建段的公用部分 -------------------------------------------------------------------------------------------- */

/* 读一个文件到新分配的缓冲（上限 256 MiB）。失败时写一行原因并返回 0。 */
static inline int
VcfReadFile (const char *Path, uint8_t **DataOut, size_t *BytesOut, char *Why, size_t Cap)
{
  FILE *Fp;
  long  Len;

  *DataOut  = NULL;
  *BytesOut = 0u;
  if ((Path == NULL) || (Path[0] == '\0')) {
    snprintf (Why, Cap, "no input file");
    return 0;
  }
  Fp = fopen (Path, "rb");
  if (Fp == NULL) {
    snprintf (Why, Cap, "cannot open %s", Path);
    return 0;
  }
  if ((fseek (Fp, 0, SEEK_END) != 0) || ((Len = ftell (Fp)) <= 0) ||
      (Len > (256L * 1024L * 1024L)) || (fseek (Fp, 0, SEEK_SET) != 0)) {
    fclose (Fp);
    snprintf (Why, Cap, "%s is empty, larger than 256 MiB or not seekable", Path);
    return 0;
  }
  *DataOut = (uint8_t *)malloc ((size_t)Len);
  if (*DataOut == NULL) {
    fclose (Fp);
    snprintf (Why, Cap, "malloc(%ld) failed for %s", Len, Path);
    return 0;
  }
  if (fread (*DataOut, 1u, (size_t)Len, Fp) != (size_t)Len) {
    fclose (Fp);
    free (*DataOut);
    *DataOut = NULL;
    snprintf (Why, Cap, "reading %s failed", Path);
    return 0;
  }
  fclose (Fp);
  *BytesOut = (size_t)Len;
  return 1;
}

/* 容器与格式是否相符。H.264、H.265 与旧格式（MPEG-1/2、MPEG-4 Part 2 的基本流）只收 Annex B；VP9 收
   WebM 与 fourcc 为 VP90 的 IVF；VP8 收 fourcc 为 VP80 的 IVF；AV1 收 fourcc 为 AV01 的 IVF 与 Matroska，
   其余容器要 -obu 说明 OBU 的封装（见 VcfBuildAv1）；JPEG 只收以 FF D8 起头的文件。MPEG-4 Part 2 的 VOS
   起始码 00 00 01 B0 与 MPEG-1/2 的序列头一样以 00 00 01 开头，因此在同一条 Annex B 上读，VOS、VO、VOL、
   GOV 与 VOP 由 VclM4Build 按起始码切。
   返回 VDC_CONTAINER_*，不符时写原因并返回 VDC_CONTAINER_UNKNOWN。 */
static inline int
VcfContainerForCodec (uint32_t Codec, const uint8_t *Data, size_t Bytes, char *Why, size_t Cap)
{
  int Container = VdcSniffContainer (Data, Bytes);

  if ((Codec == VCF_CODEC_JPEG) && (Container != VDC_CONTAINER_JPEG)) {
    snprintf (Why, Cap, "a -jpeg stream is one JPEG file starting with FF D8; the container here is %s",
              VdcContainerName (Container));
    return VDC_CONTAINER_UNKNOWN;
  }
  if (Container == VDC_CONTAINER_JPEG) {
    if (Codec == VCF_CODEC_JPEG) {
      return Container;
    }
    snprintf (Why, Cap, "a JPEG file (FF D8) is not read as %s", VcfCodecName (Codec));
    return VDC_CONTAINER_UNKNOWN;
  }
  if (Container == VDC_CONTAINER_IVF) {
    if (Bytes < 12u) {
      snprintf (Why, Cap, "the IVF header is shorter than 12 byte(s)");
      return VDC_CONTAINER_UNKNOWN;
    }
    if (Codec == VCF_CODEC_VP9) {
      if (memcmp (Data + 8u, "VP90", 4u) == 0) {
        return Container;
      }
      snprintf (Why, Cap, "the IVF fourcc is %.4s, a -vp9 stream needs VP90", (const char *)(Data + 8u));
      return VDC_CONTAINER_UNKNOWN;
    }
    if (Codec == VCF_CODEC_AV1) {
      if (memcmp (Data + 8u, "AV01", 4u) == 0) {
        return Container;
      }
      snprintf (Why, Cap, "the IVF fourcc is %.4s, an -av1 stream needs AV01", (const char *)(Data + 8u));
      return VDC_CONTAINER_UNKNOWN;
    }
    if (Codec == VCF_CODEC_VP8) {
      if (memcmp (Data + 8u, "VP80", 4u) == 0) {
        return Container;
      }
      snprintf (Why, Cap, "the IVF fourcc is %.4s, a -vp8 stream needs VP80", (const char *)(Data + 8u));
      return VDC_CONTAINER_UNKNOWN;
    }
    snprintf (Why, Cap, "an IVF file is not read as %s", VcfCodecName (Codec));
    return VDC_CONTAINER_UNKNOWN;
  }
  if (Container == VDC_CONTAINER_WEBM) {
    if ((Codec == VCF_CODEC_VP9) || (Codec == VCF_CODEC_AV1)) {
      return Container;   /* AV1 的 Matroska 码流（-av1 -file）按文件头认 */
    }
    snprintf (Why, Cap, "a WebM file is not read as %s", VcfCodecName (Codec));
    return VDC_CONTAINER_UNKNOWN;
  }
  if (Codec == VCF_CODEC_AV1) {
    /* 附录 B 与低开销格式的扩展名相同、都没有文件头：读法只能由 -obu 给出。 */
    snprintf (Why, Cap, "an AV1 stream that is neither IVF nor Matroska needs -obu annexb or -obu section5");
    return VDC_CONTAINER_UNKNOWN;
  }
  if (Container == VDC_CONTAINER_ANNEXB) {
    /* MPEG-4 Part 2 与 MPEG-1/2 同读 Annex B：两者的 VOS 与序列头都以 00 00 01 起始码开头，读法由码流定。 */
    if ((Codec == VCF_CODEC_H264) || (Codec == VCF_CODEC_HEVC) || (Codec == VCF_CODEC_MPEG1) ||
        (Codec == VCF_CODEC_MPEG2) || (Codec == VCF_CODEC_MPEG4)) {
      return Container;
    }
    snprintf (Why, Cap, "an Annex B stream is not read as %s", VcfCodecName (Codec));
    return VDC_CONTAINER_UNKNOWN;
  }
  snprintf (Why, Cap, "the container of the file is not recognised (not DKIF, 1A 45 DF A3, FF D8 or 00 00 01)");
  return VDC_CONTAINER_UNKNOWN;
}

#include "vdecprobe_confbuild.h"   /* H.264、H.265、VP9、AV1 建段 */

/* ---- 建段与释放的入口 ------------------------------------------------------------------------------------------ */

/*
 * 旧格式的一段：读文件、认容器（MPEG-1/2 与 MPEG-4 Part 2 的基本流与 .mpg 一类的系统层封装都只收
 * Annex B，即前 64 字节内有起始码）、按走读建段，再把段的读数填进公共头。码流字节交给公共头的 Data，
 * 由调用方经 VcfSegFree 释放；公共头的 Codec 按码流取 mpeg1 或 mpeg2，MPEG-4 Part 2 恒为 mpeg4。
 *
 * MPEG-1/2 与 MPEG-4 Part 2 走两条建段：VclM2Build 走图像与片（MPEG-1/2），VclM4Build 走 VOS、VO、
 * VOL、GOV 与 VOP（MPEG-4 Part 2），两份都在 vdecprobe_conflegacy.h。Codec 为 VCF_CODEC_MPEG4 时按
 * 后者建段，段里留 VOP 表与子段表（VCF_MPEG_SEG 的 M4）；其余按前者（M2）。
 *
 * 系统层封装的起始码（pack header、系统头）落在图像之间时被走读跳过，因此 .mpg 一类的文件同样能读：
 * 图像层以上的语法仍由宿主解析，系统层不另拆。
 */
static inline uint32_t
VcfBuildMpeg (uint32_t Codec, const char *Path, VCF_MPEG_SEG *Seg, char *Why, size_t Cap)
{
  uint8_t *Data = NULL;
  size_t   Bytes = 0u;
  uint32_t Rc;

  if (VcfReadFile (Path, &Data, &Bytes, Why, Cap) == 0) {
    return VCF_ERROR;
  }
  if (VcfContainerForCodec (Codec, Data, Bytes, Why, Cap) == VDC_CONTAINER_UNKNOWN) {
    free (Data);
    return VCF_ERROR;
  }
  if (Codec == VCF_CODEC_MPEG4) {
    VdcSegmentName (Path, Seg->M4.Name, sizeof (Seg->M4.Name));
    Rc = VclM4Build (Seg->M4.Name, Data, Bytes, &Seg->M4, Why, Cap);
    if (Rc != VCF_PASS) {
      free (Data);
      return Rc;
    }
    Seg->C.Codec       = VCF_CODEC_MPEG4;
    Seg->C.Width       = Seg->M4.Width;
    Seg->C.Height      = Seg->M4.Height;
    Seg->C.CodedWidth  = Seg->M4.Sub[0].MbWidth * 16u;
    Seg->C.CodedHeight = Seg->M4.Sub[0].MbHeight * 16u;
    Seg->C.BitDepth    = 8u;
    Seg->C.FrameCount  = Seg->M4.Vops;
    Seg->C.OutputCount = Seg->M4.Frames;
    Seg->C.SubSegments = Seg->M4.SubSegments;
    Seg->C.HasCrc      = 0u;
    Seg->C.Data        = Data;
    Seg->C.Bytes       = Bytes;
    Seg->M4.Es         = Data;
    Seg->M4.EsBytes    = Bytes;
    return VCF_PASS;
  }
  VdcSegmentName (Path, Seg->M2.Name, sizeof (Seg->M2.Name));
  Rc = VclM2Build (Seg->M2.Name, Data, Bytes, &Seg->M2, Why, Cap);
  if (Rc != VCF_PASS) {
    free (Data);
    return Rc;
  }
  Seg->C.Codec       = (Seg->M2.Mpeg1 != 0u) ? VCF_CODEC_MPEG1 : VCF_CODEC_MPEG2;
  Seg->C.Width       = Seg->M2.Width;
  Seg->C.Height      = Seg->M2.Height;
  Seg->C.CodedWidth  = Seg->M2.Sub[0].MbWidth * 16u;
  Seg->C.CodedHeight = Seg->M2.Sub[0].MbHeight * 16u;
  Seg->C.BitDepth    = 8u;
  Seg->C.FrameCount  = Seg->M2.Pictures;
  Seg->C.OutputCount = Seg->M2.Frames;
  Seg->C.SubSegments = Seg->M2.SubSegments;
  Seg->C.HasCrc      = 0u;
  Seg->C.Data        = Data;
  Seg->C.Bytes       = Bytes;
  Seg->M2.Es         = Data;
  Seg->M2.EsBytes    = Bytes;
  return VCF_PASS;
}

/*
 * VP8 的一段：读文件、认容器（只能是以 DKIF 开头、fourcc 为 VP80 的 IVF），按 VclV8Build
 * （vdecprobe_conflegacy.h）拆帧建段，再把段的读数填进公共头。码流字节交给公共头的 Data，由调用方经
 * VcfSegFree 释放；VP8H_FILE_SEG 的 Ivf 指回同一份字节。段的宽高取 IVF 文件头声明的尺寸，子段的尺寸另
 * 取关键帧头（CONF 与 CONF-SCAN 的 size 用段的宽高）。
 */
static inline uint32_t
VcfBuildVp8 (const char *Path, VCF_VP8_SEG *Seg, char *Why, size_t Cap)
{
  uint8_t *Data = NULL;
  size_t   Bytes = 0u;
  uint32_t Rc;

  if (VcfReadFile (Path, &Data, &Bytes, Why, Cap) == 0) {
    return VCF_ERROR;
  }
  if (VcfContainerForCodec (VCF_CODEC_VP8, Data, Bytes, Why, Cap) == VDC_CONTAINER_UNKNOWN) {
    free (Data);
    return VCF_ERROR;
  }
  VdcSegmentName (Path, Seg->C.Name, sizeof (Seg->C.Name));
  Rc = VclV8Build (Seg->C.Name, Data, Bytes, &Seg->V8, Why, Cap);
  if (Rc != VCF_PASS) {
    free (Data);
    return Rc;
  }
  Seg->C.Codec       = VCF_CODEC_VP8;
  Seg->C.Width       = Seg->V8.Width;
  Seg->C.Height      = Seg->V8.Height;
  Seg->C.CodedWidth  = Seg->V8.Width;
  Seg->C.CodedHeight = Seg->V8.Height;
  Seg->C.BitDepth    = 8u;
  Seg->C.FrameCount  = Seg->V8.Frames;
  Seg->C.OutputCount = Seg->V8.Output;
  Seg->C.SubSegments = Seg->V8.SubSegments;
  Seg->C.HasCrc      = 0u;
  Seg->C.Data        = Data;
  Seg->C.Bytes       = Bytes;
  return VCF_PASS;
}

/*
 * JPEG 的一段：读文件、认容器（以 FF D8 起头）、用 VpjFrameInfo（vdecprobe_jpeg.h）走一遍标记段取帧头
 * 概览，再用 VpjFileReject 按库的判定次序核能力，最后把读数填进公共头。一个文件一段一帧，没有子段。
 *
 * 挑在帧头概览上核能力（而不是过库）的理由：建段在找适配器之前，电脑上没有设备也要能判出结论；条件
 * 与库的入口逐项相同（分量数、位深、尺寸、采样、扫描数、SOF 标记），因此 -jpeg -file 与 -scan 报出的
 * 第一项原因与库报出的一致。码流字节交给公共头的 Data，由调用方经 VcfSegFree 释放。
 */
static inline uint32_t
VcfBuildJpeg (const char *Path, VCF_JPEG_SEG *Seg, char *Why, size_t Cap)
{
  uint8_t *Data = NULL;
  size_t   Bytes = 0u;

  if (VcfReadFile (Path, &Data, &Bytes, Why, Cap) == 0) {
    return VCF_ERROR;
  }
  if (VcfContainerForCodec (VCF_CODEC_JPEG, Data, Bytes, Why, Cap) == VDC_CONTAINER_UNKNOWN) {
    free (Data);
    return VCF_ERROR;
  }
  VdcSegmentName (Path, Seg->C.Name, sizeof (Seg->C.Name));
  if (VpjFrameInfo (Data, (uint32_t)Bytes, &Seg->Frame, Why, Cap) == 0) {
    free (Data);
    return VCF_ERROR;
  }
  if (VpjFileReject (&Seg->Frame, Why, Cap) != 0) {
    free (Data);
    return VCF_UNSUPPORTED;
  }
  Seg->C.Codec       = VCF_CODEC_JPEG;
  Seg->C.Width       = Seg->Frame.Width;
  Seg->C.Height      = Seg->Frame.Height;
  Seg->C.CodedWidth  = (Seg->Frame.Width + 15u) & ~15u;
  Seg->C.CodedHeight = (Seg->Frame.Height + 15u) & ~15u;
  Seg->C.BitDepth    = 8u;
  Seg->C.FrameCount  = 1u;
  Seg->C.OutputCount = 1u;
  Seg->C.SubSegments = 1u;
  Seg->C.HasCrc      = 0u;
  Seg->C.Data        = Data;
  Seg->C.Bytes       = Bytes;
  return VCF_PASS;
}

/* 按格式建段。Container 只由文件内容决定，格式与容器不符时记 VCF_ERROR。Obu 是 -obu 给出的
   AV1 的 OBU 封装（VPA_UNIT_ANNEXB、VPA_UNIT_SECTION5），未给出时为 0，只对 AV1 有效。 */
static inline uint32_t
VcfBuild (uint32_t Codec, const char *Path, uint32_t Obu, VCF_SEG *Seg, char *Why, size_t Cap)
{
  memset (Seg, 0, sizeof (*Seg));
  Seg->Codec = Codec;
  switch (Codec) {
  case VCF_CODEC_H264:
    return VcfBuildH264 (Path, &Seg->H264, Why, Cap);
  case VCF_CODEC_HEVC:
    return VcfBuildHevc (Path, &Seg->Hevc, Why, Cap);
  case VCF_CODEC_VP9:
    return VcfBuildVp9 (Path, &Seg->Vp9, Why, Cap);
  case VCF_CODEC_AV1:
    return VcfBuildAv1 (Path, Obu, &Seg->Av1, Why, Cap);
  case VCF_CODEC_MPEG1:
  case VCF_CODEC_MPEG2:
  case VCF_CODEC_MPEG4:
    return VcfBuildMpeg (Codec, Path, &Seg->Mpeg, Why, Cap);
  case VCF_CODEC_VP8:
    return VcfBuildVp8 (Path, &Seg->Vp8, Why, Cap);
  case VCF_CODEC_JPEG:
    return VcfBuildJpeg (Path, &Seg->Jpeg, Why, Cap);
  default:
    snprintf (Why, Cap, "unknown codec %u", (unsigned)Codec);
    return VCF_ERROR;
  }
}

static inline void
VcfSegFree (VCF_SEG *Seg)
{
  switch (Seg->Codec) {
  case VCF_CODEC_H264:
    VcfH264Free (&Seg->H264);
    break;
  case VCF_CODEC_HEVC:
    VcfHevcFree (&Seg->Hevc);
    break;
  case VCF_CODEC_VP9:
    VcfVp9Free (&Seg->Vp9);
    break;
  case VCF_CODEC_AV1:
    VcfAv1Free (&Seg->Av1);
    break;
  case VCF_CODEC_MPEG1:
  case VCF_CODEC_MPEG2:
  case VCF_CODEC_MPEG4:
    /* 两份建段表按公共头的格式号释放：MPEG-4 用 M4，MPEG-1/2 用 M2；建段在填格式号之前就失败时
       两份都是清空的，释放哪一个都只是 free(NULL)。 */
    if (Seg->Mpeg.C.Codec == VCF_CODEC_MPEG4) {
      VclM4Free (&Seg->Mpeg.M4);
    } else {
      VclM2Free (&Seg->Mpeg.M2);
    }
    free (Seg->Mpeg.C.Data);
    memset (&Seg->Mpeg, 0, sizeof (Seg->Mpeg));
    break;
  case VCF_CODEC_VP8:
    VclV8Free (&Seg->Vp8.V8);
    free (Seg->Vp8.C.Data);
    memset (&Seg->Vp8, 0, sizeof (Seg->Vp8));
    break;
  case VCF_CODEC_JPEG:
    /* 一段只有公共头持有的码流字节（帧头概览没有分配）。 */
    free (Seg->Jpeg.C.Data);
    memset (&Seg->Jpeg, 0, sizeof (Seg->Jpeg));
    break;
  default:
    break;
  }
  Seg->Codec = 0u;
}

/* 段的公共头（不论哪一种格式）。建段失败时可能只有一部分填好。 */
static inline const VCF_COMMON *
VcfSegCommon (const VCF_SEG *Seg)
{
  switch (Seg->Codec) {
  case VCF_CODEC_H264:
    return &Seg->H264.C;
  case VCF_CODEC_HEVC:
    return &Seg->Hevc.C;
  case VCF_CODEC_VP9:
    return &Seg->Vp9.C;
  case VCF_CODEC_AV1:
    return &Seg->Av1.C;
  case VCF_CODEC_MPEG1:
  case VCF_CODEC_MPEG2:
  case VCF_CODEC_MPEG4:
    return &Seg->Mpeg.C;
  case VCF_CODEC_VP8:
    return &Seg->Vp8.C;
  case VCF_CODEC_JPEG:
    return &Seg->Jpeg.C;
  default:
    return NULL;
  }
}

/* 一张 H.264 图像解码前准备出来的东西：填好的 DXVA 两结构、片数、排好的这一帧码流的长度，以及
   参考 DPB 这一步报出的信息（归零之后的 POC、是否第二场、新加的不存在帧、不再被参考的表面号）。 */
typedef struct {
  DXVA_PicParams_H264   Params;
  DXVA_Qmatrix_H264     Qm;
  VPH_PICTURE_INFO      Info;
  uint32_t              SliceCount;
  uint32_t              PackedBytes;
} VCF_H264_PREP;

/*
 * 一张图像解码前的准备工作，扫描与 -file 解码共用：重解这一张的全部片头、按第 8.2.1 节推 POC 与
 * 参考集填 DXVA 两结构、按第 8.2.5 节做参考标记（命令表取自分帧交下来的 Pic->Marking）、把这一帧的
 * 片段按三字节起始码排进 StreamCpu。Dpb 由调用方按子段维护，VphDecodePictureEx 会更新它（IDR 清空、
 * 跳号新加不存在帧、滑动窗口、MMCO、场对的第二场并入第一场那一项）。Surface 是这一张分到的表面号：
 * 场对的第二场要与第一场同一个号，硬件把两个场写进同一块表面。Surf 给不存在帧取号（第 8.2.5.2 节），
 * 它的 Dpb 成员须指向本函数的 Dpb、Avoid 指向本张自己的表面号。返回 VCF_PASS 或分类表的结论，Why
 * 写帧序号与字段、取值。
 */
static inline uint32_t
VcfH264Prepare (const VCF_H264_SEG *Seg, uint32_t Frame, VPH_DPB *Dpb, uint32_t Surface,
                VPH_SLICE *Slices, DXVA_Slice_H264_Short *Short, uint8_t *Rbsp, size_t RbspCap,
                uint8_t *StreamCpu, size_t StreamCap, VCF_H264_PREP *Prep, VCF_H264_SURFACES *Surf,
                char *Why, size_t Cap)
{
  const VCS_PICTURE *Pic = &Seg->Pic[Frame].Pic;
  const VPH_SPS     *Sps = (const VPH_SPS *)Pic->Sps;
  const VPH_PPS     *Pps = (const VPH_PPS *)Pic->Pps;
  size_t             Need = 0u;
  uint32_t           Rc;

  memset (Prep, 0, sizeof (*Prep));
  Rc = VcfH264SliceHeaders (Seg, Frame, Rbsp, RbspCap, Slices, &Prep->SliceCount, Why, Cap);
  if (Rc != VCF_PASS) {
    return Rc;
  }
  if (Surf != NULL) {
    Surf->Dpb        = Dpb;
    Surf->Avoid      = Surface;
    Surf->Decode     = Frame;
    Surf->NewCount   = 0u;
    Surf->Why[0]     = 0;
  }
  Rc = (uint32_t)VphDecodePictureEx (Dpb, Sps, Pps, Slices, Prep->SliceCount, Surface, &Pic->Marking,
                                     (Surf != NULL) ? VcfH264PickFrame : NULL, Surf, &Prep->Params,
                                     &Prep->Qm, Short, &Prep->Info);
  if (Rc != VPH_OK) {
    /* 取不到表面号时 VphDecodePictureEx 回 VPH_ERR_RANGE，原因已在取号现场写好 */
    if ((Surf != NULL) && (Surf->Why[0] != 0)) {
      snprintf (Why, Cap, "frame %u: %s", (unsigned)Frame, Surf->Why);
      return VCF_ERROR;
    }
    if (Rc == VPH_ERR_GAP) {
      snprintf (Why, Cap, "frame %u: frame_num=%u after PrevRefFrameNum=%u "
                "(gaps_in_frame_num_value_allowed_flag=0)", (unsigned)Frame,
                (unsigned)Prep->Info.GapFrameNum, (unsigned)Prep->Info.GapPrevRefFrameNum);
      return VcfClassifyH264Decode ((int)Rc, Sps, Pps);
    }
    if ((Rc == VPH_ERR_STATE) && (Prep->Info.ErrorOp != 0u)) {
      snprintf (Why, Cap, "frame %u: memory_management_control_operation %u found no picture "
                "picNumX/LongTermPicNum=%d at frame_num=%u", (unsigned)Frame,
                (unsigned)Prep->Info.ErrorOp, (int)Prep->Info.ErrorPicNum,
                (unsigned)Prep->Info.ErrorFrameNum);
      return VcfClassifyH264Decode ((int)Rc, Sps, Pps);
    }
    VcfH264DecodeReason (Why, Cap, Frame, (int)Rc, Sps, Pps);
    return VcfClassifyH264Decode ((int)Rc, Sps, Pps);
  }
  Rc = (uint32_t)VphPackPicture (Seg->C.Data, Seg->C.Bytes, Short, Prep->SliceCount, NULL, 0u, &Need);
  if (Rc != VPH_OK) {
    snprintf (Why, Cap, "frame %u: packing the slices returned %u", (unsigned)Frame, (unsigned)Rc);
    return VCF_ERROR;
  }
  /* 库核对 [长度, align(长度, 16)) 全为 0，块尾先清掉上一帧留下的字节 */
  if (((Need + 15u) & ~(size_t)15u) > StreamCap) {
    snprintf (Why, Cap, "frame %u: %u byte(s) of slices do not fit in the %u-byte stream block",
              (unsigned)Frame, (unsigned)Need, (unsigned)StreamCap);
    return VCF_ERROR;
  }
  memset (StreamCpu, 0, (Need + 15u) & ~(size_t)15u);
  Rc = (uint32_t)VphPackPicture (Seg->C.Data, Seg->C.Bytes, Short, Prep->SliceCount, StreamCpu, Need, &Need);
  if (Rc != VPH_OK) {
    snprintf (Why, Cap, "frame %u: writing %u byte(s) of slices returned %u", (unsigned)Frame,
              (unsigned)Need, (unsigned)Rc);
    return VCF_ERROR;
  }
  Prep->PackedBytes = (uint32_t)Need;
  return VCF_PASS;
}

/* 只填 VpdhDecInit 取几何要用的那几项：编码尺寸的编码块数、最小编码块与 CTB 的对数、位深。
   文件建的段在建解码缓冲之前还没有填好的 DXVA_PicParams_HEVC，用它给一个子段的几何。 */
static inline void
VcfHevcGeometry (const HPHE_SPS *Sps, DXVA_PicParams_HEVC *Pic)
{
  uint32_t Log2MinCb = Sps->Log2MinLumaCbSizeMinus3 + 3u;

  memset (Pic, 0, sizeof (*Pic));
  Pic->PicWidthInMinCbsY = (USHORT)(Sps->Width >> Log2MinCb);
  Pic->PicHeightInMinCbsY = (USHORT)(Sps->Height >> Log2MinCb);
  Pic->log2_min_luma_coding_block_size_minus3 = (UCHAR)Sps->Log2MinLumaCbSizeMinus3;
  Pic->log2_diff_max_min_luma_coding_block_size = (UCHAR)Sps->Log2DiffMaxMinLumaCbSize;
  Pic->bit_depth_luma_minus8 = (USHORT)Sps->BitDepthLumaMinus8;
}

/* 一张图像解码前准备出来的东西：填好的 DXVA 两结构、它分到的表面号、片数与排好的码流长度。
   HaveQmatrix 为 0 时这一帧没有缩放表。 */
typedef struct {
  DXVA_PicParams_HEVC   Params;
  DXVA_Qmatrix_HEVC     Qm;
  HPHE_REF_SET          Set;
  uint32_t              HaveQmatrix;
  uint32_t              Surface;
  uint32_t              SliceCount;
  uint32_t              PackedBytes;
} VCF_HEVC_PREP;

/* 一张图像解码前的准备工作，扫描与 -file 解码共用：重解这一张的全部片头、按 8.3.2 标长期
   参考并按 8.3.3 把本帧的 RPS 不再引用的图移出 Dpb（Release 为 0 时只移表）、分配一个表面、按 8.3.2 推参考集、
   填 DXVA 两结构、把这一帧的片段按三字节起始码排进 StreamCpu。Dpb 与 Pool 由调用方按子段
   维护；Nals、Slices、Short、Rbsp、StreamCpu 是调用方给的这块内存。
   返回 VCF_PASS 或分类之后的原因（VcfClassifyHevcParse 的一套），原因写进 Why。 */
static inline uint32_t
VcfHevcPrepare (const VCF_HEVC_SEG *Seg, uint32_t Frame, uint32_t Release, HPHE_NAL *Nals,
                HPHE_SLICE *Slices, uint8_t *Rbsp, size_t RbspCap, HPHE_DPB *Dpb,
                HPHE_SURFACES *Pool, DXVA_Slice_HEVC_Short *Short, uint8_t *StreamCpu,
                size_t StreamCap, VCF_HEVC_PREP *Prep, char *Why, size_t Cap)
{
  const VCS_PICTURE *Pic = &Seg->Pic[Frame].Pic;
  const HPHE_SPS    *Sps = (const HPHE_SPS *)Pic->Sps;
  const HPHE_PPS    *Pps = (const HPHE_PPS *)Pic->Pps;
  HPHE_ERR           HErr;
  VCS_ERR            VErr;
  HPHE_DPB           RefDpb;
  HPHE_SCALING       Scaling;
  uint32_t           Packed;
  size_t             PackedBytes = 0u;
  uint32_t           Rc;
  uint32_t           J;

  memset (Prep, 0, sizeof (*Prep));
  if (Pic->SliceCount > HPHE_MAX_SLICES) {
    snprintf (Why, Cap, "frame %u has %u slice segment(s), at most %u are read",
              (unsigned)Frame, (unsigned)Pic->SliceCount, (unsigned)HPHE_MAX_SLICES);
    return VCF_ERROR;
  }
  for (J = 0u; J < Pic->SliceCount; J++) {
    const VCS_SLICE_RANGE *R = &Pic->Slices[J];
    size_t                 Start = R->StartCode;
    size_t                 Header = Start + ((Seg->C.Data[Start + 2u] == 1u) ? 3u : 4u);

    Nals[J].StartCode = Start;
    Nals[J].Header    = Header;
    Nals[J].Payload   = Header + 2u;
    Nals[J].End       = Start + R->Bytes;
    Nals[J].Type      = (uint32_t)(Seg->C.Data[Header] >> 1u) & 0x3Fu;
    Nals[J].Layer     = (uint32_t)(((Seg->C.Data[Header] & 0x01u) << 5u) |
                                   (Seg->C.Data[Header + 1u] >> 3u));
    Nals[J].Tid       = (uint32_t)(Seg->C.Data[Header + 1u] & 0x07u);
    Rc = (uint32_t)VcsHevcParseSlice (Seg->C.Data + Header, Nals[J].End - Header, Rbsp,
                                      RbspCap, Sps, Pps, &Slices[J], &VErr);
    if (Rc != VCS_OK) {
      snprintf (Why, Cap, "frame %u slice %u: %s=%u (parser code %u)",
                (unsigned)Frame, (unsigned)J, (VErr.Field != NULL) ? VErr.Field : "?", (unsigned)VErr.Value,
                (unsigned)Rc);
      return VcfClassifyHevcParse ((int)Rc, VErr.Field);
    }
  }
  /* 8.3.2：按这一帧的 RPS 在 DPB 里找图、标长期参考；8.3.3：五组之外的图移出 DPB（Release
     不为 0 时表面一并释放；文件解码的表面还可能被一张待输出的图像占着，由调用方在它离开
     待输出表之后释放）。DXVA 的参考表只放"用于本帧"的项，留给后续帧的项留在 DPB 里等后帧
     取用。"用于本帧"的图找不到时记 parser：一致性码流本身符合规范，找不到说明探针模拟的
     DPB 与码流不一致，不是库或硬件拒绝；不带 MSB 的长期项按低位找到多于一张违反 7.4.7.1，
     记 error。 */
  if (VcfHevcDpbForFrame (Sps, &Slices[0], Pic->Poc, Dpb, Pool, Release, &RefDpb, &HErr) != HPHE_OK) {
    snprintf (Why, Cap, "frame %u: reference set failed at %s=%u",
              (unsigned)Frame, (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
    return (HErr.Code == HPHE_ERR_STATE) ? VCF_PARSER : VCF_ERROR;
  }
  if (HpheSurfaceAlloc (Pool, Dpb, &Prep->Surface, &HErr) != HPHE_OK) {
    snprintf (Why, Cap, "frame %u: no free surface (%s=%u)", (unsigned)Frame,
              (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
    return VCF_ERROR;
  }
  if (HpheRpsDerive (Sps, &Slices[0], Pic->Poc, &RefDpb, &Prep->Set, &HErr) != HPHE_OK) {
    snprintf (Why, Cap, "frame %u: reference set failed at %s=%u",
              (unsigned)Frame, (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
    /* RefDpb 已由 VcfHevcDpbForFrame 按同一组规则找齐，这里推不出时是探针内部不一致，
       同样记 parser，不是库或硬件拒绝。 */
    return VCF_PARSER;
  }
  if (HpheFillPicParams (Sps, Pps, &Slices[0], Prep->Surface, &Prep->Set, Pic->Poc, 0u,
                         &Prep->Params, &HErr) != HPHE_OK) {
    snprintf (Why, Cap, "frame %u: DXVA parameters failed at %s=%u",
              (unsigned)Frame, (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
    return VCF_ERROR;
  }
  Prep->Params.wNumBitsForShortTermRPSInSlice =
      (USHORT)((Slices[0].ShortTermRefPicSetSpsFlag != 0u) ? HpheCeilLog2 (Sps->NumShortTermRps)
                                                           : Slices[0].StRpsBits);
  Prep->Params.ucNumDeltaPocsOfRefRpsIdx =
      (UCHAR)((Slices[0].InterRefPicSetPredictionFlag != 0u) ? Slices[0].NumDeltaRef : 0u);
  Prep->HaveQmatrix = (HpheScalingSelect (Sps, Pps, &Scaling) != NULL) ? 1u : 0u;
  memset (&Prep->Qm, 0, sizeof (Prep->Qm));
  if (Prep->HaveQmatrix != 0u) {
    HpheFillQmatrix (Sps, Pps, &Prep->Qm);
  }
  /* 先排一次拿到这一帧的字节数；块里还留着上一帧的内容，正式排之前清成 0（提交时块尾必须
     为零），再排一次。第一次的字节数与第二次相同，容量不足在第一次就报出来。 */
  if (HphePackSlices (Seg->C.Data, Seg->C.Bytes, Nals, Pic->SliceCount, StreamCpu, StreamCap,
                      Short, HPHE_MAX_SLICES, &PackedBytes, &HErr) != HPHE_OK) {
    snprintf (Why, Cap, "frame %u: packing the slices failed at %s=%u",
              (unsigned)Frame, (HErr.Field != NULL) ? HErr.Field : "?", (unsigned)HErr.Value);
    return VCF_ERROR;
  }
  Packed = (uint32_t)PackedBytes;
  memset (StreamCpu, 0, StreamCap);
  if (HphePackSlices (Seg->C.Data, Seg->C.Bytes, Nals, Pic->SliceCount, StreamCpu, StreamCap,
                      Short, HPHE_MAX_SLICES, &PackedBytes, &HErr) != HPHE_OK) {
    snprintf (Why, Cap, "frame %u: writing %u byte(s) of slices failed at %s=%u",
              (unsigned)Frame, (unsigned)Packed, (HErr.Field != NULL) ? HErr.Field : "?",
              (unsigned)HErr.Value);
    return VCF_ERROR;
  }
  Prep->SliceCount  = Pic->SliceCount;
  Prep->PackedBytes = Packed;
  return VCF_PASS;
}

/* ---- -scan：逐帧过寄存器库------------------------------------------------------------------------------------- */

#ifndef VDECPROBE_CONFFILE_PURE

#include "vdecprobe_confscan.h"    /* -scan 设备段 */

#endif /* VDECPROBE_CONFFILE_PURE */

#endif /* VDECPROBE_CONFFILE_H */
