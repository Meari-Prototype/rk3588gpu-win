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
 *   - 建段与分类、两种行是纯函数（只依赖本模块的解析头与 libc），由 vdecprobe_test.c 单独
 *     包含（定义 VDECPROBE_CONFFILE_PURE 时编到段为止，不编过库的一段）。
 *   - 过库的一段用 vdecprobe.c 的 VpDumpBlocks 与各格式的 -dump 内部函数（VpdhDumpBlocks、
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
   包含设备段的全文，vdecprobe_test.c 定义 VDECPROBE_JPEG_PURE 只包含纯逻辑段（下面这一行因此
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

#endif /* VDECPROBE_CONFFILE_PURE */

#endif /* VDECPROBE_CONFFILE_H */
