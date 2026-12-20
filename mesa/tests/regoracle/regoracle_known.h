// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 已知差异表：寄存器库文档写明的、与 MPP 有意不同之处。
 *
 * 比较器只在两边取值不同之后查本表。同一单元、格式与偏移可以有几项，各管不重叠的
 * 几位：一项的掩码与这一处不同的位有交集、且它的附加条件全部成立时，放通它掩码里
 * 的位；各项放通的位（加上布局表放通的字段，见 regoracle_layout.h）盖住全部不同的
 * 位时记为已知差异，否则记为未解释的差异。表按寄存器、位与条件定义，不按段或帧开
 * 例外。
 *
 * 每一列：
 *   Unit       单元号（RKG_VID_SUB_UNIT_* 的数值：1 = VDPU381，2 = VDPU981，3 = VEPU580，
 *              4 = VDPU121，5 = rkjpegd，6 = VEPU121）
 *   Format     格式号（HEVC = 0、H.264 = 1、VP9 = 2、AV1 = 17、H.264 编码 = 0x100、
 *              HEVC 编码 = 0x101、MPEG-4 = 0x201、MPEG-2 = 0x205、MPEG-1 = 0x206、
 *              VP8 = 0x20A、JPEG = 0x300、JPEG 编码 = 0x402）；RO_KNOWN_ANY_FORMAT
 *              表示任意格式
 *   Offset     字节偏移（寄存器号 × 4），必须落在该单元的可写表里
 *   Mask       忽略位掩码：只放通文档写明的那几个位，其余位仍参与比较
 *   Flags      附加条件，RO_KNOWN_F_* 的按位或；0 表示只看掩码
 *   MppBits    RO_KNOWN_F_MPP_BITS：MPP 一侧 (值 & Mask) 必须等于它
 *   OursBits   RO_KNOWN_F_OURS_BITS：我方 (值 & Mask) 必须等于它
 *   CondOffset RO_KNOWN_F_COND：同一帧里这个偏移的值，两边都要满足
 *   CondMask   (值 & CondMask) == CondValue；两边任一方缺这个偏移时条件不成立
 *   CondValue
 *   Id         输出行 `known=<标识>` 用的短标识（英文，不含空格）
 *   Reason     一句话的英文理由，供阅读与取证；比较器的输出行只写 Id
 *   Source     文档路径与行号，指向写明这一处与 MPP 不同或这一取值选择的那一句
 *
 * 地址寄存器（`class=addr`）只认带 RO_KNOWN_F_ADDR_MPP_ZERO 或
 * RO_KNOWN_F_ADDR_MPP_NONZERO 的项。前一个方向是 MPP 写 0（或没写）而我方写了
 * 非 0 的地址，即文档写明的"这一情形下 MPP 不写地址"；后一个方向是 MPP 写了、
 * 我方写 0，即文档写明的"我方用不到这一平面或这一块、MPP 照写"。两个方向各自
 * 登记，一个方向不放通另一个方向：默认只认前一个，后一个只用在文档写明的那一个
 * 寄存器、那一种单元与格式上。两个标志互斥，也不适用于非地址寄存器。
 *
 * 地址字内的标志位（`class=addrflag`）只认带 RO_KNOWN_F_ADDR_FLAG 的项：地址寄存器
 * 的同一个字里的低位另按非地址寄存器比较（见 regoracle_cmp.c 的标志位表），掩码必须
 * 落在那几位里。两个地址类别互斥，也不适用于非地址寄存器。
 *
 * 地址偏移（RO_KNOWN_F_ADDR_OFF）只认带这一标志的项：同一个地址寄存器在两边的缓冲里
 * 的偏移按文档写明的不同（不是布局，也不是有没有写），单元、格式与偏移相同、附加条件
 * 成立时放通。这一标志与两个地址类别互斥，也不能带在非地址寄存器上；可以带
 * RO_KNOWN_F_COND。Mask 列对这一类不参与比较（偏移按整值比），写 0xFFFFFFFF。
 *
 * 规则：每一项都必须有出处，Source 指向的那一句必须确实写明了这一差异或这一
 * 选择。文档没写的不同不登记为已知差异：那要么是缺陷，要么是缺文档，由维护者
 * 决定。掩码只覆盖文档说明的位；文档写明了 MPP 的取值或差异只在某类帧上出现时，
 * 用 MppBits、OursBits 与条件把这一项收窄到文档说的那种情形，不为了让结果变绿而
 * 放宽。表为空时比较器不放通任何差异，全部不同都记为未解释。 */

#ifndef REGORACLE_KNOWN_H
#define REGORACLE_KNOWN_H

#include <stdint.h>

/* 格式号一列取"任意格式"的值：与任何格式号都不相等。 */
#define RO_KNOWN_ANY_FORMAT 0xFFFF

/* 附加条件。 */
#define RO_KNOWN_F_MPP_BITS        0x1u  /* MPP 一侧 (值 & Mask) == MppBits */
#define RO_KNOWN_F_OURS_BITS       0x2u  /* 我方 (值 & Mask) == OursBits */
#define RO_KNOWN_F_COND            0x4u  /* 两边 (CondOffset 的值 & CondMask) == CondValue */
#define RO_KNOWN_F_ADDR_MPP_ZERO   0x8u  /* 地址寄存器：MPP 为 0、我方非 0 */
#define RO_KNOWN_F_ADDR_FLAG       0x10u /* 地址字内的标志位：按掩码当值比较 */
#define RO_KNOWN_F_ADDR_OFF        0x20u /* 地址寄存器：缓冲内的偏移按文档写明的不同 */
#define RO_KNOWN_F_ADDR_MPP_NONZERO 0x40u /* 地址寄存器：MPP 非 0、我方为 0 */

typedef struct RoKnownDiff {
    int         Unit;
    int         Format;
    uint32_t    Offset;
    uint32_t    Mask;
    uint32_t    Flags;
    uint32_t    MppBits;
    uint32_t    OursBits;
    uint32_t    CondOffset;
    uint32_t    CondMask;
    uint32_t    CondValue;
    const char *Id;
    const char *Reason;
    const char *Source;
} RoKnownDiff;

/* 表为空时 RO_KNOWN_TABLE_EMPTY 为 1：C 不允许空初始化列表，数组因此不定义，
 * 比较器按项数 0 处理。填表时把这个宏改为 0，并在下面的数组里逐项填写。 */
#define RO_KNOWN_TABLE_EMPTY 0

/* 内存表的已知差异：一段字节区间里的不同是文档写明的。
 *
 * 每一列：
 *   Unit       单元号（与 RoKnownDiff 相同）
 *   Format     格式号（与 RoKnownDiff 相同）
 *   Table      表名（与 regoracle_tables.h 的表名逐字相同）
 *   Start      区间起点（表内字节偏移）
 *   Length     区间长度（字节）
 *   Id         输出行 `known=<标识>` 用的短标识（英文，不含空格）
 *   Reason     一句话的英文理由，供阅读与取证；比较器的输出行只写 Id
 *   Source     文档路径与行号，指向写明这一处与 MPP 不同或这一取值选择的那一句
 *   Flags      收窄条件，RO_KNOWN_MEM_F_* 的按位或；0 表示不加条件
 *   ByteMask   区间内每个字节只放通这些位（低 8 位）；0 表示整字节（0xFF）
 *   CondOffset RO_KNOWN_MEM_F_COND：同一帧里这个寄存器偏移的值，两边都要满足
 *   CondMask   (值 & CondMask) == CondValue，语义与 RoKnownDiff 的 RO_KNOWN_F_COND 相同；
 *   CondValue  两边任一方缺这个偏移时条件不成立。不带这一标志时三列都写 0
 *   TCondByte  RO_KNOWN_MEM_F_TCOND：同一张表里第 TCondByte 字节，两边都要满足
 *   TCondMask  (字节 & TCondMask) == TCondValue。不带这一标志时三列都写 0
 *   TCondValue
 *
 * 判定：一张表的每个不同字节先取出两边不同的位；字节落在某一项的区间里、且这一项的
 * 条件全部成立时，放通 ByteMask 里的位。RO_KNOWN_MEM_F_OURS_ZERO 按项判断，不按字节：
 * 只有我方在这一项的整个区间 [Start, Start + Length) 里全为 0 时条件才成立；区间里我方
 * 有任一非 0 字节时整项不放通，我方为 0、MPP 非 0 的字节也照样受比较。不同的位全被
 * 放通的字节才算盖住。一张表的不同字节全部盖住时记
 * mem_known，否则记 mem_unknown；MEMDIFF 行只报未被盖住的不同字节。区间必须落在该表
 * 的规格长度之内，同一张表的区间之间不重叠。表为空时（RO_KNOWN_MEM_TABLE_EMPTY 为 1）
 * 比较器按项数 0 处理。
 *
 * 收窄的用途：整段区间放通会盖住同一张表里硬件真正读的字节。字节掩码用于同一字节里
 * 只有几位是文档写明的差异；"我方为 0"用于我方整项不写、MPP 写了另一份内容的项，区间
 * 按表里的一项划（一项一个区间，不把几项并成一段），这样我方写了的那一项不会因其中
 * 几个字节为 0 而被部分放通；寄存器
 * 条件用于差异只在某类帧上出现（例如关键帧）；表内字节条件用于差异只在同一张表的另一
 * 个字段取某值时出现（例如 tile 关闭）。每一项的八个收窄列都要写全：编译器对缺列告警，
 * 不靠缺省值。不加收窄的项在末尾写 RO_KNOWN_MEM_WHOLE。 */
typedef struct RoKnownMem {
    int         Unit;
    int         Format;
    const char *Table;
    uint32_t    Start;
    uint32_t    Length;
    const char *Id;
    const char *Reason;
    const char *Source;
    uint32_t    Flags;
    uint32_t    ByteMask;
    uint32_t    CondOffset;
    uint32_t    CondMask;
    uint32_t    CondValue;
    uint32_t    TCondByte;
    uint32_t    TCondMask;
    uint32_t    TCondValue;
} RoKnownMem;

/* 内存已知项的收窄条件。 */
#define RO_KNOWN_MEM_F_OURS_ZERO 0x1u /* 只在我方整个区间全为 0 时放通 */
#define RO_KNOWN_MEM_F_COND      0x2u /* 两边 (CondOffset 的值 & CondMask) == CondValue */
#define RO_KNOWN_MEM_F_TCOND     0x4u /* 两边 (表内第 TCondByte 字节 & TCondMask) == TCondValue */
#define RO_KNOWN_MEM_F_ALL       (RO_KNOWN_MEM_F_OURS_ZERO | RO_KNOWN_MEM_F_COND | RO_KNOWN_MEM_F_TCOND)

/* 不加收窄的一项的八个收窄列：无条件、整字节。 */
#define RO_KNOWN_MEM_WHOLE 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u

#define RO_KNOWN_MEM_TABLE_EMPTY 0
#if RO_KNOWN_MEM_TABLE_EMPTY
#define RO_KNOWN_MEM_COUNT 0
#define RO_KNOWN_MEM_PTR   ((const RoKnownMem *)0)
#else
/* H.264 的 SPS/PPS 格：每格 48 字节，PPS 段占整格的后 16 字节（位 256～383），其中
 * 位 56～87 是缩放表地址，即整格的第 39～42 字节。MPP 在这一格写 0，本库写缩放表
 * 的地址，因此每格的这三个字节两边不同；第 39 字节两边都是 0（地址按 256 字节对齐）。 */
#define RO_KNOWN_H264_SPSPPS_SCALING(slot)                                                     \
    { 1, 1, "spspps", (48u * (slot) + 40u), 3u, "h264-spspps-scaling-addr",                   \
      "The scaling-list address of each SPS/PPS slot is written here; MPP writes 0 in the "   \
      "slot and gives the address in reg180 instead.",                                        \
      "docs/video/decode-regs/h264/reference.md:76", RO_KNOWN_MEM_WHOLE }

/* 一次给十六格，十六次给满 256 格。 */
#define RO_KNOWN_H264_SPSPPS_SCALING_16(base)                                                  \
    RO_KNOWN_H264_SPSPPS_SCALING((base) + 0u),  RO_KNOWN_H264_SPSPPS_SCALING((base) + 1u),     \
    RO_KNOWN_H264_SPSPPS_SCALING((base) + 2u),  RO_KNOWN_H264_SPSPPS_SCALING((base) + 3u),     \
    RO_KNOWN_H264_SPSPPS_SCALING((base) + 4u),  RO_KNOWN_H264_SPSPPS_SCALING((base) + 5u),     \
    RO_KNOWN_H264_SPSPPS_SCALING((base) + 6u),  RO_KNOWN_H264_SPSPPS_SCALING((base) + 7u),     \
    RO_KNOWN_H264_SPSPPS_SCALING((base) + 8u),  RO_KNOWN_H264_SPSPPS_SCALING((base) + 9u),     \
    RO_KNOWN_H264_SPSPPS_SCALING((base) + 10u), RO_KNOWN_H264_SPSPPS_SCALING((base) + 11u),    \
    RO_KNOWN_H264_SPSPPS_SCALING((base) + 12u), RO_KNOWN_H264_SPSPPS_SCALING((base) + 13u),    \
    RO_KNOWN_H264_SPSPPS_SCALING((base) + 14u), RO_KNOWN_H264_SPSPPS_SCALING((base) + 15u)

/* HEVC 的 SPS/PPS 格：每格 112 字节，PPS 段从位 128 起；位 193
 * loop_filter_across_tiles_enabled_flag 是每格第 24 字节的 bit1，位 190 tiles_enabled_flag
 * 是第 23 字节的 bit6。tile 关闭时 DXVA 前端给 0、MPP 的解析器推断为 1；只放通这一位，
 * 且两边第 23 字节的 bit6 都为 0。 */
#define RO_KNOWN_HEVC_SPSPPS_TILES_LF(slot)                                                     \
    { 1, 0, "spspps", (112u * (slot) + 24u), 1u, "hevc-tiles-off-lf-across-tiles",              \
      "With tiles off the DXVA hosts give loop_filter_across_tiles_enabled_flag 0; MPP's "      \
      "parser infers 1 as H.265 7.4.3.3 says, and one tile has no tile edge to filter.",        \
      "docs/video/decode-regs/hevc/reference.md:225", RO_KNOWN_MEM_F_TCOND, 0x02u, 0u, 0u, 0u,  \
      (112u * (slot) + 23u), 0x40u, 0x00u }

#define RO_KNOWN_HEVC_SPSPPS_TILES_LF_16(base)                                                  \
    RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 0u),  RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 1u),    \
    RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 2u),  RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 3u),    \
    RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 4u),  RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 5u),    \
    RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 6u),  RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 7u),    \
    RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 8u),  RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 9u),    \
    RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 10u), RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 11u),   \
    RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 12u), RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 13u),   \
    RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 14u), RO_KNOWN_HEVC_SPSPPS_TILES_LF((base) + 15u)

/* HEVC 的参考集表 rps：前 128 字节是 32 个长期项（每项 4 字节：16 位 POC 低位、1 位
 * "用于本帧"、15 位 0），其后 3,072 字节是 64 个短期集合（每个 48 字节）。本库只写本帧
 * 要读的项、其余整项写 0，MPP 写 SPS 的整份清单。每项单独登记、带"我方为 0"：只有我方
 * 整项为 0 时才放通这一项；我方写了的项（本帧要读的那一项）整项受比较，写短或写错的
 * 字节即使为 0 也不被盖住。 */
#define RO_KNOWN_HEVC_RPS_LT(k)                                                                 \
    { 1, 0, "rps", (4u * (k)), 4u, "hevc-rps-sps-lt-candidates",                                \
      "Only the long-term entries the slice uses are written and the rest are 0; MPP writes the " \
      "whole SPS candidate list from fields that standard DXVA does not carry.",                \
      "docs/video/decode-regs/hevc/reference.md:479", RO_KNOWN_MEM_F_OURS_ZERO, 0u, 0u, 0u, 0u, \
      0u, 0u, 0u }
#define RO_KNOWN_HEVC_RPS_ST(i)                                                                 \
    { 1, 0, "rps", (128u + 48u * (i)), 48u, "hevc-rps-sps-st-sets",                             \
      "Only the short-term set the slice uses is written and the rest are 0; MPP writes every "  \
      "SPS set from fields that standard DXVA does not carry.",                                 \
      "docs/video/decode-regs/hevc/reference.md:479", RO_KNOWN_MEM_F_OURS_ZERO, 0u, 0u, 0u, 0u, \
      0u, 0u, 0u }

#define RO_KNOWN_HEVC_RPS_LT_16(base)                                                           \
    RO_KNOWN_HEVC_RPS_LT((base) + 0u),  RO_KNOWN_HEVC_RPS_LT((base) + 1u),                      \
    RO_KNOWN_HEVC_RPS_LT((base) + 2u),  RO_KNOWN_HEVC_RPS_LT((base) + 3u),                      \
    RO_KNOWN_HEVC_RPS_LT((base) + 4u),  RO_KNOWN_HEVC_RPS_LT((base) + 5u),                      \
    RO_KNOWN_HEVC_RPS_LT((base) + 6u),  RO_KNOWN_HEVC_RPS_LT((base) + 7u),                      \
    RO_KNOWN_HEVC_RPS_LT((base) + 8u),  RO_KNOWN_HEVC_RPS_LT((base) + 9u),                      \
    RO_KNOWN_HEVC_RPS_LT((base) + 10u), RO_KNOWN_HEVC_RPS_LT((base) + 11u),                     \
    RO_KNOWN_HEVC_RPS_LT((base) + 12u), RO_KNOWN_HEVC_RPS_LT((base) + 13u),                     \
    RO_KNOWN_HEVC_RPS_LT((base) + 14u), RO_KNOWN_HEVC_RPS_LT((base) + 15u)
#define RO_KNOWN_HEVC_RPS_ST_16(base)                                                           \
    RO_KNOWN_HEVC_RPS_ST((base) + 0u),  RO_KNOWN_HEVC_RPS_ST((base) + 1u),                      \
    RO_KNOWN_HEVC_RPS_ST((base) + 2u),  RO_KNOWN_HEVC_RPS_ST((base) + 3u),                      \
    RO_KNOWN_HEVC_RPS_ST((base) + 4u),  RO_KNOWN_HEVC_RPS_ST((base) + 5u),                      \
    RO_KNOWN_HEVC_RPS_ST((base) + 6u),  RO_KNOWN_HEVC_RPS_ST((base) + 7u),                      \
    RO_KNOWN_HEVC_RPS_ST((base) + 8u),  RO_KNOWN_HEVC_RPS_ST((base) + 9u),                      \
    RO_KNOWN_HEVC_RPS_ST((base) + 10u), RO_KNOWN_HEVC_RPS_ST((base) + 11u),                     \
    RO_KNOWN_HEVC_RPS_ST((base) + 12u), RO_KNOWN_HEVC_RPS_ST((base) + 13u),                     \
    RO_KNOWN_HEVC_RPS_ST((base) + 14u), RO_KNOWN_HEVC_RPS_ST((base) + 15u)

/* 单元 3、格式 0x101（HEVC 编码）的 ROI 配置块：矩形只盖住 CTU 的一部分时两边的写法
 * 不同（`hevc-regs/reference.md` 第 13.3 节）。本库逐 cu16 写自己的 QP 项与调整位，cu32、
 * cu64 的子块取值相等时写自己的项、否则置该单元的分裂位；MPP 在只调整一部分的 CTU 上置
 * 全部十六个 cu16 的分裂位，并按第十六个块的取值写 cu8、cu32、cu64 的 QP 项。
 *
 * 区间由脚本按两种矩形（与 64 对齐的 P、只与 16 对齐的 Q）各生成一份两块配置块、与 MPP
 * 的生成逐字节相减得到，并与 `-ours -v` 的 MEMRANGE 行核对相同（脚本按两种矩形逐字节相减）。只与 16
 * 对齐的矩形 Q 盖住 CTU 31、32、61、62 的一部分，差异在这四个 CTU 里；基础块按不同字节
 * 合成区间，QP 块按一项 2 字节合成区间。
 *
 * QP 块的区间按 CTU 的 192 字节排（两块缓冲按每 CTU 256 字节分配、只写前 192 字节），
 * 基础块按 64 字节一项。 */

/* 基础块：一个 CTU 里分裂位与调整位所在的字节。 */
#define RO_KNOWN_HEVC_ROI_BASE(ctu, off, len)                                                  \
    { 3, 0x101, "roi_base", ((ctu) * 64u + (off)), (len), "h265-roi-partial-ctu-base",          \
      "Where the rectangle covers only part of a CTU the library writes the per-cu16 items and " \
      "the cu32/cu64 split bits it needs; MPP sets force_split on all sixteen cu16 units and "  \
      "takes the sixteenth block's value for the cu8, cu32 and cu64 units.",                    \
      "docs/video/encode/hevc-regs/reference.md:794-796", RO_KNOWN_MEM_WHOLE }

/* QP 块：一个 CTU 里各层单元的 QP 项。 */
#define RO_KNOWN_HEVC_ROI_QP(ctu, off, len)                                                    \
    { 3, 0x101, "roi_qp", ((ctu) * 192u + (off)), (len), "h265-roi-partial-ctu-qp",              \
      "Where the rectangle covers only part of a CTU MPP writes no cu8 item and takes the "     \
      "sixteenth block's value for the cu8, cu32 and cu64 items; the library writes the item "  \
      "of every block it adjusts.",                                                             \
      "docs/video/encode/hevc-regs/reference.md:794-795", RO_KNOWN_MEM_WHOLE }

static const RoKnownMem k_ro_known_mem[] = {
    RO_KNOWN_H264_SPSPPS_SCALING_16(0u),  RO_KNOWN_H264_SPSPPS_SCALING_16(16u),
    RO_KNOWN_H264_SPSPPS_SCALING_16(32u), RO_KNOWN_H264_SPSPPS_SCALING_16(48u),
    RO_KNOWN_H264_SPSPPS_SCALING_16(64u), RO_KNOWN_H264_SPSPPS_SCALING_16(80u),
    RO_KNOWN_H264_SPSPPS_SCALING_16(96u), RO_KNOWN_H264_SPSPPS_SCALING_16(112u),
    RO_KNOWN_H264_SPSPPS_SCALING_16(128u), RO_KNOWN_H264_SPSPPS_SCALING_16(144u),
    RO_KNOWN_H264_SPSPPS_SCALING_16(160u), RO_KNOWN_H264_SPSPPS_SCALING_16(176u),
    RO_KNOWN_H264_SPSPPS_SCALING_16(192u), RO_KNOWN_H264_SPSPPS_SCALING_16(208u),
    RO_KNOWN_H264_SPSPPS_SCALING_16(224u), RO_KNOWN_H264_SPSPPS_SCALING_16(240u),

    /* MPEG-1/2 的量化表是四张各 64 字节：MPP 的 256 字节缓冲只填亮度两张，色度两张
     * 不填；本库照主线写满四张。差异在后 128 字节（色度两张）。 */
    { 4, 0x205, "qtable", 128u, 128u, "mpeg2-qtable-chroma",
      "The chroma quantization tables are written here; MPP fills only the two luma tables in "
      "its 256-byte buffer.",
      "docs/video/decode-regs/legacy/design.md:58", RO_KNOWN_MEM_WHOLE },
    { 4, 0x206, "qtable", 128u, 128u, "mpeg1-qtable-chroma",
      "The chroma quantization tables are written here; MPP fills only the two luma tables in "
      "its 256-byte buffer.",
      "docs/video/decode-regs/legacy/design.md:58", RO_KNOWN_MEM_WHOLE },

    /* JPEG 的表缓冲：第三个分量的 min code 区（384 + 96 × 2 起 96 字节）与值区
     * （704 + 192 × 2 起 192 字节）。MPP 让第三个分量复用第二个分量的霍夫曼表，本库
     * 按 Cr 自己的 Td/Ta 写第三组。 */
    { 5, 0x300, "table", 576u, 96u, "jpeg-huffman-third-mincode",
      "The third component uses its own Huffman tables here; MPP reuses the chroma table for "
      "the third component.",
      "docs/video/decode-regs/jpeg/reference.md:210", RO_KNOWN_MEM_WHOLE },
    { 5, 0x300, "table", 1088u, 192u, "jpeg-huffman-third-values",
      "The third component uses its own Huffman tables here; MPP reuses the chroma table for "
      "the third component.",
      "docs/video/decode-regs/jpeg/reference.md:210", RO_KNOWN_MEM_WHOLE },

    /* HEVC 的 SPS/PPS 格第 24 字节 bit1，64 格各一项（见上面的宏）。 */
    RO_KNOWN_HEVC_SPSPPS_TILES_LF_16(0u),  RO_KNOWN_HEVC_SPSPPS_TILES_LF_16(16u),
    RO_KNOWN_HEVC_SPSPPS_TILES_LF_16(32u), RO_KNOWN_HEVC_SPSPPS_TILES_LF_16(48u),

    /* HEVC 的参考集表：32 个长期项与 64 个短期集合，每项一个区间（见上面的宏）。 */
    RO_KNOWN_HEVC_RPS_LT_16(0u),  RO_KNOWN_HEVC_RPS_LT_16(16u),
    RO_KNOWN_HEVC_RPS_ST_16(0u),  RO_KNOWN_HEVC_RPS_ST_16(16u),
    RO_KNOWN_HEVC_RPS_ST_16(32u), RO_KNOWN_HEVC_RPS_ST_16(48u),

    /* VP8 概率表第 1～3 字节（prob_intra、prob_last、prob_golden）：只在关键帧（reg057 的
     * bit14 PIC_INTER_E 为 0）放通；帧间帧硬件读这三项，两边必须相同。 */
    { 4, 0x20A, "prob", 1u, 3u, "vp8-key-frame-ref-probs",
      "Key frames carry no prob_intra, prob_last or prob_golden (RFC 6386 section 19.2) and "
      "decode no is_inter_mb; the caller gives 0 and MPP keeps the last inter frame's values.",
      "docs/video/decode-regs/legacy/reference.md:418", RO_KNOWN_MEM_F_COND, 0u, 0x0E4u,
      0x00004000u, 0x00000000u, 0u, 0u, 0u },

    /* H.264 的 RPS 段：IDR（reg013 的 bit24）上我方的 frame_num 折算值为 0，MPP 仍写上一段
     * 参考的值。区间只取实测不同的第 2、3 字节（第 1 个参考槽）。 */
    { 1, 1, "rps", 2u, 2u, "h264-idr-stale-frame-num",
      "The reference list of an IDR is empty, so the frame_num values are 0; MPP still lists the "
      "previous references because it clears its DPB only after the IDR is decoded.",
      "docs/video/decode-regs/h264/reference.md 的“POC 低位段与统计段”",
      RO_KNOWN_MEM_F_OURS_ZERO | RO_KNOWN_MEM_F_COND, 0u, 0x034u, 0x01000000u, 0x01000000u, 0u,
      0u, 0u },

    /* 单元 3、格式 0x101 的 ROI 配置块（见上面的宏）：矩形 Q 只盖住一部分的四个 CTU。 */
    RO_KNOWN_HEVC_ROI_BASE(31u, 50u, 4u), RO_KNOWN_HEVC_ROI_BASE(31u, 63u, 1u),
    RO_KNOWN_HEVC_ROI_BASE(32u, 50u, 4u), RO_KNOWN_HEVC_ROI_BASE(32u, 63u, 1u),
    RO_KNOWN_HEVC_ROI_BASE(61u, 50u, 4u), RO_KNOWN_HEVC_ROI_BASE(61u, 63u, 1u),
    RO_KNOWN_HEVC_ROI_BASE(62u, 50u, 4u), RO_KNOWN_HEVC_ROI_BASE(62u, 63u, 1u),

    RO_KNOWN_HEVC_ROI_QP(31u, 0u, 128u), RO_KNOWN_HEVC_ROI_QP(31u, 160u, 10u),
    RO_KNOWN_HEVC_ROI_QP(32u, 0u, 128u), RO_KNOWN_HEVC_ROI_QP(32u, 160u, 10u),
    RO_KNOWN_HEVC_ROI_QP(61u, 8u, 8u),   RO_KNOWN_HEVC_ROI_QP(61u, 32u, 16u),
    RO_KNOWN_HEVC_ROI_QP(61u, 160u, 4u), RO_KNOWN_HEVC_ROI_QP(61u, 168u, 2u),
    RO_KNOWN_HEVC_ROI_QP(62u, 0u, 16u),  RO_KNOWN_HEVC_ROI_QP(62u, 32u, 16u),
    RO_KNOWN_HEVC_ROI_QP(62u, 160u, 4u), RO_KNOWN_HEVC_ROI_QP(62u, 168u, 2u),
};
static const int RO_KNOWN_MEM_COUNT = (int)(sizeof(k_ro_known_mem) / sizeof(k_ro_known_mem[0]));
#define RO_KNOWN_MEM_PTR k_ro_known_mem
#endif

#if RO_KNOWN_TABLE_EMPTY
#define RO_KNOWN_COUNT 0
#define RO_KNOWN_PTR   ((const RoKnownDiff *)0)
#else

/* AV1 的帧内帧：寄存器 8（偏移 0x020）的 bit16 是帧内帧标志（KEY 与 INTRA_ONLY 为
 * 1），两边对同一帧写的值相同。只在帧内帧上出现的差异用它做条件。 */
#define RO_KNOWN_AV1_INTRA_COND 0x020u, 0x00010000u, 0x00010000u

/* AV1 帧内帧（不含帧内块复制）的七个参考地址低半：本库填当前帧，MPP 不进参考段、
 * 留 0。 */
#define RO_KNOWN_AV1_INTRA_REF_ADDR(off)                                                         \
    { 2, 17, (off), 0xFFFFFFFFu, RO_KNOWN_F_ADDR_MPP_ZERO | RO_KNOWN_F_COND, 0u, 0u,             \
      RO_KNOWN_AV1_INTRA_COND, "av1-intra-ref-addr",                                             \
      "Intra frames point the seven references at the current frame; MPP skips the reference "   \
      "step on intra frames and leaves the addresses 0.",                                        \
      "docs/video/decode-regs/av1/reference.md:737" }

/* AV1 无效参考的编码宽高与缩放：本库填当前帧的宽高与 1 倍缩放，MPP 留 0。 */
#define RO_KNOWN_AV1_INVALID_REF(off, id, why)                                                   \
    { 2, 17, (off), 0xFFFFFFFFu, RO_KNOWN_F_MPP_BITS, 0u, 0u, 0u, 0u, 0u, (id), (why),           \
      "docs/video/decode-regs/av1/reference.md:733" }

/* H.264 的 IDR：reg013 的 bit24 cur_pic_is_idr 两边都按首片的 NAL 头写，用作条件。 */
#define RO_KNOWN_H264_IDR_COND 0x034u, 0x01000000u, 0x01000000u
#define RO_KNOWN_H264_IDR_REASON                                                                 \
    "The host clears the references on an IDR before filling DXVA, so the reference list is "   \
    "empty; MPP clears its DPB only after decoding the IDR and still lists the previous "       \
    "references."
#define RO_KNOWN_H264_IDR_SOURCE "docs/video/decode-regs/h264/reference.md 的“POC 低位段与统计段”"

/* IDR 上的参考 POC 与参考信息位：我方写 0。 */
#define RO_KNOWN_H264_IDR_REF(off)                                                               \
    { 1, 1, (off), 0xFFFFFFFFu, RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND, 0u, 0u,                  \
      RO_KNOWN_H264_IDR_COND, "h264-idr-stale-refs", RO_KNOWN_H264_IDR_REASON,                   \
      RO_KNOWN_H264_IDR_SOURCE }
#define RO_KNOWN_H264_IDR_REFS_4(base)                                                           \
    RO_KNOWN_H264_IDR_REF((base) + 0x00u), RO_KNOWN_H264_IDR_REF((base) + 0x04u),                \
    RO_KNOWN_H264_IDR_REF((base) + 0x08u), RO_KNOWN_H264_IDR_REF((base) + 0x0Cu)
#define RO_KNOWN_H264_IDR_REFS_16(base)                                                          \
    RO_KNOWN_H264_IDR_REFS_4((base) + 0x00u), RO_KNOWN_H264_IDR_REFS_4((base) + 0x10u),          \
    RO_KNOWN_H264_IDR_REFS_4((base) + 0x20u), RO_KNOWN_H264_IDR_REFS_4((base) + 0x30u)

/* IDR 帧图上的 POC 高位：我方十六槽都写 3，MPP 写 0。 */
#define RO_KNOWN_H264_IDR_POC_HIGH(off)                                                          \
    { 1, 1, (off), 0xFFFFFFFFu, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND,     \
      0u, 0x33333333u, RO_KNOWN_H264_IDR_COND, "h264-idr-stale-refs", RO_KNOWN_H264_IDR_REASON,  \
      RO_KNOWN_H264_IDR_SOURCE }

/* VP9 上一帧段 1～7 的 feature（reg068～074）：取值随调用方的 DXVA，本库写状态里的上一帧
 * 值。调用方（libvpx 与 FFmpeg 的取法）在关键帧、帧内帧与容错帧把段 feature 全清 0，段
 * 关闭的帧不带新值，因此复位之后那几帧的段 feature 是 0；MPP 的解析器复位时只清段 0 的
 * 四个使能，段 1～7 保留更早一帧的值。条件锁住"我方这一帧没有上一帧的段 feature"：同一
 * 帧 reg067（段 0 的四个使能与 abs_delta）两边都为 0，我方写的段 feature 于是全 0。段 0
 * （reg067）不登记：复位时两边都清 0，这项差异不会出现在段 0 上。 */
#define RO_KNOWN_VP9_PREV_SEG(off)                                                               \
    { 1, 2, (off), 0xFFFFFFFFu, RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND, 0u, 0x00000000u,         \
      0x10Cu, 0xFFFFFFFFu, 0x00000000u, "vp9-prev-seg-feature-cleared",                          \
      "The caller clears the segment feature data on key, intra-only and error-resilient "       \
      "frames, and a frame without segmentation carries no new data, so the previous frame's "   \
      "features of segments 1 to 7 are 0; MPP's parser clears only the four enables of "         \
      "segment 0 and keeps the older values of the other segments.",                             \
      "docs/video/decode-regs/vp9/reference.md:100" }

static const RoKnownDiff k_ro_known[] = {
    /* 硬件超时阈值 reg032：整寄存器就是阈值字段，按主线分四档；MPP 三种格式都写
     * 固定的 0x3FFFF、不分档。 */
    { 1, 1, 0x080u, 0xFFFFFFFFu, RO_KNOWN_F_MPP_BITS, 0x0003FFFFu, 0u, 0u, 0u, 0u,
      "timeout-tier-h264",
      "The timeout threshold takes the pixel-count tier (0xEFFFFF, 0x2CFFFFF, 0x4FFFFFF or 0xFFFFFFFF); MPP writes the fixed 0x3FFFF.",
      "docs/video/decode-regs/common/reference.md:71" },
    { 1, 0, 0x080u, 0xFFFFFFFFu, RO_KNOWN_F_MPP_BITS, 0x0003FFFFu, 0u, 0u, 0u, 0u,
      "timeout-tier-hevc",
      "The timeout threshold takes the pixel-count tier; MPP writes the fixed 0x3FFFF for HEVC too.",
      "docs/video/decode-regs/common/reference.md:71" },
    { 1, 2, 0x080u, 0xFFFFFFFFu, RO_KNOWN_F_MPP_BITS, 0x0003FFFFu, 0u, 0u, 0u, 0u,
      "timeout-tier-vp9",
      "The timeout threshold takes the same four pixel-count tiers as H.264; MPP writes the constant 0x3FFFF.",
      "docs/video/decode-regs/vp9/design.md:111" },

    /* VP9 上一帧段 1～7 的 feature：项与条件的说明见上面 RO_KNOWN_VP9_PREV_SEG。 */
    RO_KNOWN_VP9_PREV_SEG(0x110u), RO_KNOWN_VP9_PREV_SEG(0x114u), RO_KNOWN_VP9_PREV_SEG(0x118u),
    RO_KNOWN_VP9_PREV_SEG(0x11Cu), RO_KNOWN_VP9_PREV_SEG(0x120u), RO_KNOWN_VP9_PREV_SEG(0x124u),
    RO_KNOWN_VP9_PREV_SEG(0x128u),

    /* H.264 错误参考的帧内模式（reg021 的 bit1）：本库每帧按错误参考与
     * weighted_pred_flag 重判；MPP 只在初始化时置 1，清 0 后不再恢复。 */
    { 1, 1, 0x054u, 0x00000002u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS, 0x00000000u,
      0x00000002u, 0u, 0u, 0u,
      "h264-error-intra-mode",
      "The intra error mode is decided again on every frame; MPP sets it at init and never "
      "restores it after clearing, so it stays 0.",
      "docs/video/decode-regs/h264/reference.md 的“地址段”" },

    /* H.264 缩放表基址 reg180：本库恒写私有表里缩放表段的地址；MPP 只在缩放表
     * 打开时写，关着时写 0。 */
    { 1, 1, 0x2D0u, 0xFFFFFFFFu, RO_KNOWN_F_ADDR_MPP_ZERO, 0u, 0u, 0u, 0u, 0u,
      "h264-scaling-list-addr",
      "The scaling-list base is always written; MPP writes it only when the scaling lists are enabled.",
      "docs/video/decode-regs/h264/reference.md 的“地址段”" },

    /* H.264 的 IDR（reg013 的 bit24 cur_pic_is_idr，两边都按首片的 NAL 头写）：DXVA 前端
     * 在 IDR 上先清参考，本库的参考 POC（reg067～098）与参考信息位（reg099～102）写 0、
     * 帧图的 POC 高位（reg200～203）十六槽写 3；MPP 在 IDR 解码之后才清 DPB，这一帧仍写
     * 上一段的参考、POC 高位写 0。 */
    RO_KNOWN_H264_IDR_REFS_16(0x10Cu), RO_KNOWN_H264_IDR_REFS_16(0x14Cu),
    RO_KNOWN_H264_IDR_REFS_4(0x18Cu),
    RO_KNOWN_H264_IDR_POC_HIGH(0x320u), RO_KNOWN_H264_IDR_POC_HIGH(0x324u),
    RO_KNOWN_H264_IDR_POC_HIGH(0x328u), RO_KNOWN_H264_IDR_POC_HIGH(0x32Cu),

    /* HEVC 参考的 POC 高位（reg201 是参考 8～15）：空槽与第十六格写 0，MPP 给空槽
     * 写 3。 */
    { 1, 0, 0x324u, 0xFFFFFFFFu, 0u, 0u, 0u, 0u, 0u, 0u,
      "hevc-poc-high-empty-slot",
      "Empty reference slots carry POC high 0; MPP writes 3 into empty slots, including the sixteenth one.",
      "docs/video/decode-regs/hevc/reference.md:538" },

    /* AV1 参考缩放的开关（reg005 的 bit0）：七个参考都不缩放时写 0；MPP 恒写 1。 */
    { 2, 17, 0x014u, 0x00000001u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS, 0x00000001u, 0u,
      0u, 0u, 0u,
      "av1-ref-scale-enable",
      "The reference-scaling flag is 0 when no reference is scaled; the MPP HAL always writes 1.",
      "docs/video/decode-regs/av1/reference.md:717" },

    /* AV1 整数运动矢量（reg005 的 bit3）：帧内帧按规范写 1；MPP 的解析器不对帧内帧
     * 强制，写 0。 */
    { 2, 17, 0x014u, 0x00000008u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND,
      0u, 0x00000008u, RO_KNOWN_AV1_INTRA_COND,
      "av1-intra-force-integer-mv",
      "Intra frames force integer motion vectors as the specification says; MPP's parser leaves the flag 0.",
      "docs/video/decode-regs/av1/reference.md:331" },

    /* AV1 施加颗粒（reg007 的 bit7）：本库按 apply_grain 写；MPP 的 HAL 不置这一位。 */
    { 2, 17, 0x01Cu, 0x00000080u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS, 0u, 0x00000080u,
      0u, 0u, 0u,
      "av1-film-grain-apply",
      "Film grain is applied when apply_grain is set; the MPP HAL never sets the apply bit.",
      "docs/video/decode-regs/av1/reference.md:1043" },

    /* AV1 帧内帧的三组投影参考类型（reg009 的 bit5～13）：本库三组都不选、写 7；
     * MPP 不进参考段、留 0。 */
    { 2, 17, 0x024u, 0x00003FE0u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND,
      0u, 0x00003FE0u, RO_KNOWN_AV1_INTRA_COND,
      "av1-intra-mf-types",
      "Intra frames select no projection group and write type 7; MPP skips the reference step and leaves 0.",
      "docs/video/decode-regs/av1/reference.md:803" },

    /* AV1 无效参考的编码宽高（reg033～035、reg043～046：高在低半、宽在高半）。 */
    RO_KNOWN_AV1_INVALID_REF(0x084u, "av1-invalid-ref-size",
        "Invalid references carry the current frame's coded size; MPP leaves the reference size registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x088u, "av1-invalid-ref-size",
        "Invalid references carry the current frame's coded size; MPP leaves the reference size registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x08Cu, "av1-invalid-ref-size",
        "Invalid references carry the current frame's coded size; MPP leaves the reference size registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x0ACu, "av1-invalid-ref-size",
        "Invalid references carry the current frame's coded size; MPP leaves the reference size registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x0B0u, "av1-invalid-ref-size",
        "Invalid references carry the current frame's coded size; MPP leaves the reference size registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x0B4u, "av1-invalid-ref-size",
        "Invalid references carry the current frame's coded size; MPP leaves the reference size registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x0B8u, "av1-invalid-ref-size",
        "Invalid references carry the current frame's coded size; MPP leaves the reference size registers 0."),

    /* AV1 无效参考的缩放（reg036～042：竖直在低半、水平在高半）：本库写 1 倍
     * （16384），MPP 留 0。 */
    RO_KNOWN_AV1_INVALID_REF(0x090u, "av1-invalid-ref-scale",
        "Invalid references carry 1x scaling (16384 in both 14-bit fields); MPP leaves the scaling registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x094u, "av1-invalid-ref-scale",
        "Invalid references carry 1x scaling (16384 in both 14-bit fields); MPP leaves the scaling registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x098u, "av1-invalid-ref-scale",
        "Invalid references carry 1x scaling (16384 in both 14-bit fields); MPP leaves the scaling registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x09Cu, "av1-invalid-ref-scale",
        "Invalid references carry 1x scaling (16384 in both 14-bit fields); MPP leaves the scaling registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x0A0u, "av1-invalid-ref-scale",
        "Invalid references carry 1x scaling (16384 in both 14-bit fields); MPP leaves the scaling registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x0A4u, "av1-invalid-ref-scale",
        "Invalid references carry 1x scaling (16384 in both 14-bit fields); MPP leaves the scaling registers 0."),
    RO_KNOWN_AV1_INVALID_REF(0x0A8u, "av1-invalid-ref-scale",
        "Invalid references carry 1x scaling (16384 in both 14-bit fields); MPP leaves the scaling registers 0."),

    /* AV1 帧内帧七个参考的亮度、色度与 mv 地址低半（寄存器 67 + 2i、101 + 2i、
     * 135 + 2i）。 */
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x10Cu), RO_KNOWN_AV1_INTRA_REF_ADDR(0x114u),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x11Cu), RO_KNOWN_AV1_INTRA_REF_ADDR(0x124u),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x12Cu), RO_KNOWN_AV1_INTRA_REF_ADDR(0x134u),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x13Cu),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x194u), RO_KNOWN_AV1_INTRA_REF_ADDR(0x19Cu),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x1A4u), RO_KNOWN_AV1_INTRA_REF_ADDR(0x1ACu),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x1B4u), RO_KNOWN_AV1_INTRA_REF_ADDR(0x1BCu),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x1C4u),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x21Cu), RO_KNOWN_AV1_INTRA_REF_ADDR(0x224u),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x22Cu), RO_KNOWN_AV1_INTRA_REF_ADDR(0x234u),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x23Cu), RO_KNOWN_AV1_INTRA_REF_ADDR(0x244u),
    RO_KNOWN_AV1_INTRA_REF_ADDR(0x24Cu),

    /* AV1 后处理器的输出格式（reg322 的 bit18～22）：10 位帧本库按 P010 写 1；MPP 写
     * 0（按码流位深输出紧凑 10 位）。8 位帧两边都写 3，不经过本项。 */
    { 2, 17, 0x508u, 0x007C0000u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS, 0u, 0x00040000u,
      0u, 0u, 0u,
      "av1-pp-format-p010",
      "10-bit frames go out as P010 (format 1); MPP outputs compact 10-bit (format 0).",
      "docs/video/decode-regs/av1/reference.md:101" },

    /* VDPU121 的启动位（reg057 的 bit0）：启动位由内核在写完其余寄存器之后最后写，库
     * 写 0；MPP 自己的写表里置这一位。四种格式共用一份映像，因此不限格式。 */
    { 4, RO_KNOWN_ANY_FORMAT, 0x0E4u, 0x00000001u,
      RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS, 0x00000001u, 0x00000000u, 0u, 0u, 0u,
      "vdpu121-start-bit",
      "The kernel writes the start bit after the rest of the table; the library leaves it 0 and MPP sets DEC_E.",
      "docs/video/decode-regs/legacy/design.md:85" },

    /* VDPU121 的隔行标志（reg057 的 bit17）：DXVA 不给 progressive_sequence，MPP 与主线
     * 按 !progressive_sequence 写；库按 progressive_frame（PCE 的 bit3）与场图写，两者
     * 对同一幅图可以不同。 */
    { 4, 0x205, 0x0E4u, 0x00020000u, 0u, 0u, 0u, 0u, 0u, 0u,
      "vdpu121-pic-interlace",
      "The interlace flag is inferred from progressive_frame and the picture structure; MPP derives it from progressive_sequence.",
      "docs/video/decode-regs/legacy/design.md:72" },

    /* MPEG-2 场图的场序位（reg120 的 bit5）：本库按场对的次序写（顶场先的两支写 1、
     * 底场先的两支写 0）；MPP 写它按场计数推出的那一个，同一段码流里是常数。条件是
     * reg057 的 bit16 PIC_FIELDMODE_E（场图）；帧图两边都取码流原值，不漏这一条。 */
    { 4, 0x205, 0x1E0u, 0x00000020u,
      RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND, 0x00000020u, 0x00000000u,
      0x0E4u, 0x00010000u, 0x00010000u,
      "mpeg2-field-tff",
      "The library writes the field-pair order (1 for a pair whose first field is the top field, 0 otherwise); MPP writes the order it infers from field counts, which is constant over a stream. The two agree where the inferred order matches the pair.",
      "docs/video/decode-regs/legacy/design.md:81" },

    /* MPEG-1 不用方向的 f_code（reg136）：前向两格（bit11～18）只在 I 图（reg057 的
     * bit14 PIC_INTER_E 为 0）、后向两格（bit3～10）只在非 B 图（bit15 PIC_B_E 为 0）
     * 放通；我方锁为 0xF，用到的方向漏填时仍记未解释。 */
    { 4, 0x206, 0x220u, 0x0007F800u, RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND, 0u, 0x0007F800u,
      0x0E4u, 0x00004000u, 0x00000000u,
      "mpeg1-fcode-fwd-unused",
      "I pictures carry no forward f_code; the caller gives 0xF and the hardware reads none, while MPP leaves 0 or the previous picture's value.",
      "docs/video/decode-regs/legacy/design.md:79" },
    { 4, 0x206, 0x220u, 0x000007F8u, RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND, 0u, 0x000007F8u,
      0x0E4u, 0x00008000u, 0x00000000u,
      "mpeg1-fcode-bwd-unused",
      "Only B pictures carry a backward f_code; the caller gives 0xF and the hardware reads none, while MPP leaves 0 or the previous B picture's value.",
      "docs/video/decode-regs/legacy/design.md:79" },

    /* rkjpegd 的启动位（reg001 的 bit0）：同上，库写 0，MPP 置位。 */
    { 5, 0x300, 0x004u, 0x00000001u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS,
      0x00000001u, 0x00000000u, 0u, 0u, 0u,
      "rkjpegd-start-bit",
      "The kernel writes the start bit last; the library leaves it 0 and MPP sets DEC_E.",
      "docs/video/decode-regs/jpeg/reference.md:230" },

    /* JPEG 的输出转换（reg002 的 bit29～27）：库只出光栅 NV12 与 YUY2，4:2:2 与 4:4:4 都
     * 请硬件转 NV12（写 3）；MPP 不转换，写 0（不转换）。 */
    { 5, 0x300, 0x008u, 0x38000000u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS,
      0x00000000u, 0x18000000u, 0u, 0u, 0u,
      "jpeg-yuv-out-format",
      "The library outputs NV12 and has the hardware convert 4:2:2 and 4:4:4; MPP keeps the native sampling format.",
      "docs/video/decode-regs/jpeg/reference.md:250" },

    /* JPEG 转 NV12 的补齐位（reg002 的 bit24 FILL_DOWN_E）：4:2:2（reg004 的 JPEG_MODE
     * 为 3）转 NV12 时本库按 MPP 对 NV12 的规则置 1；MPP 不转换，写 fill_bottom。 */
    { 5, 0x300, 0x008u, 0x01000000u,
      RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND, 0x00000000u, 0x01000000u,
      0x010u, 0x00000007u, 0x00000003u,
      "jpeg-nv12-fill-down",
      "Converting 4:2:2 to NV12 forces FILL_DOWN_E as MPP does for NV12 output; MPP keeps the native format here and writes fill_bottom.",
      "docs/video/decode-regs/jpeg/design.md:43" },

    /* JPEG 转 NV12 的色度行距（reg005 的高 16 位）：4:4:4（JPEG_MODE 为 5）转 NV12 后
     * 色度行距等于亮度行距；MPP 不转换，按 4:4:4 半平面写两倍。亮度行距（低 16 位）
     * 不在掩码里，仍受比较。 */
    { 5, 0x300, 0x014u, 0xFFFF0000u, RO_KNOWN_F_COND, 0u, 0u, 0x010u, 0x00000007u, 0x00000005u,
      "jpeg-nv12-uv-stride",
      "Converting 4:4:4 to NV12 makes the chroma stride equal the luma stride; MPP keeps 4:4:4 semi-planar output with a chroma stride twice the luma stride.",
      "docs/video/decode-regs/jpeg/design.md:43" },

    /* 量化表的组数（reg004 的 bit9～8）：三分量一律写 3；MPP 在码流只有一张 DQT 时写
     * 2。 */
    { 5, 0x300, 0x010u, 0x00000300u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS,
      0x00000200u, 0x00000300u, 0u, 0u, 0u,
      "jpeg-qtables-sel",
      "Three components always select three quantization tables; MPP selects two when the stream carries one DQT.",
      "docs/video/decode-regs/jpeg/design.md:69" },

    /* 霍夫曼表的组数（reg004 的 bit13～12）：Cr 与 Cb 的表号相同时写 2、不同时写 3；MPP
     * 让第三个分量复用第二个分量的表，三分量总写 2。 */
    { 5, 0x300, 0x010u, 0x00003000u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS,
      0x00002000u, 0x00003000u, 0u, 0u, 0u,
      "jpeg-htables-sel",
      "The third component uses its own Huffman table when its selectors differ and selects three tables; MPP reuses the chroma table and selects two.",
      "docs/video/decode-regs/jpeg/design.md:70" },

    /* 三个表长（reg007 的低 5 位、bit12～8、bit21～16）：都由表的组数按 组数 × 8 − 1、
     * × 6 − 1、× 12 − 1 算出，组数不同时三个长度跟着不同。 */
    { 5, 0x300, 0x01Cu, 0x0000001Fu, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS,
      0x0000000Fu, 0x00000017u, 0u, 0u, 0u,
      "jpeg-qtbl-len",
      "The quantization table length follows the three-table selection (23); the two-table selection gives 15.",
      "docs/video/decode-regs/jpeg/design.md:69" },
    { 5, 0x300, 0x01Cu, 0x00001F00u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS,
      0x00000B00u, 0x00001100u, 0u, 0u, 0u,
      "jpeg-htbl-mincode-len",
      "The min-code table length follows the three-table selection (17); the two-table selection gives 11.",
      "docs/video/decode-regs/jpeg/design.md:70" },
    { 5, 0x300, 0x01Cu, 0x003F0000u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS,
      0x00170000u, 0x00230000u, 0u, 0u, 0u,
      "jpeg-htbl-value-len",
      "The Huffman value table length follows the three-table selection (35); the two-table selection gives 23.",
      "docs/video/decode-regs/jpeg/design.md:70" },

    /* MPEG-1/2 的码流基址（寄存器 64）：本库取第一片位置按 8 字节对齐的基准，MPP 取
     * 它包内片起点的偏移，两边的缓冲内偏移因此不同。 */
    { 4, 0x205, 0x100u, 0xFFFFFFFFu, RO_KNOWN_F_ADDR_OFF, 0u, 0u, 0u, 0u, 0u,
      "mpeg2-stream-base",
      "The stream base is the caller's 8-byte-aligned slice base; MPP points it at the slice start inside its own packet.",
      "docs/video/decode-regs/legacy/design.md:85" },
    { 4, 0x206, 0x100u, 0xFFFFFFFFu, RO_KNOWN_F_ADDR_OFF, 0u, 0u, 0u, 0u, 0u,
      "mpeg1-stream-base",
      "The stream base is the caller's 8-byte-aligned slice base; MPP points it at the slice start inside its own packet.",
      "docs/video/decode-regs/legacy/design.md:85" },

    /* MPEG-4 的码流基址（寄存器 64）：与 MPEG-1/2 同一处，MPP 的偏移由解析器消耗的
     * 位数算出，本库按 DXVA_SliceInfo 的通用语义取宏块数据的绝对位号。 */
    { 4, 0x201, 0x100u, 0xFFFFFFFFu, RO_KNOWN_F_ADDR_OFF, 0u, 0u, 0u, 0u, 0u,
      "mpeg4-stream-base",
      "The stream base is the caller's 8-byte-aligned macroblock-data base; MPP derives the offset from the bits its parser consumed.",
      "docs/video/decode-regs/legacy/design.md:128" },

    /* VP8 关键帧的三个参考寄存器之一（寄存器 131）：本库写当前帧，MPP 写"当前帧 +
     * 宏块数"，两边的缓冲内偏移因此不同。 */
    { 4, 0x20A, 0x20Cu, 0xFFFFFFFFu, RO_KNOWN_F_ADDR_OFF, 0u, 0u, 0u, 0u, 0u,
      "vp8-key-frame-ref",
      "On key frames the library writes the current frame; MPP writes the current frame plus the macroblock count.",
      "docs/video/decode-regs/legacy/design.md:203" },

    /* 编码（单元 3、格式 0x100）的片头语法与看门狗：本库按规范与宿主参数集写定值，
     * MPP 取自己 SPS/PPS 与片头结构的字段，两边按构造不同。掩码只覆盖文档写明的那
     * 几位（看门狗是整寄存器）；看门狗以外的各项，我方的取值由 OursBits 锁住。 */

    /* 看门狗 0x038：整寄存器就是时限，本库按一帧 16 对齐后的像素数分 50、100、200、
     * 400 毫秒四档，每毫秒 2320 个计数；MPP 每帧写同一个常量。 */
    { 3, 0x100, 0x038u, 0xFFFFFFFFu, 0u, 0u, 0u, 0u, 0u, 0u,
      "h264-enc-watchdog-tier",
      "The watchdog threshold is the frame's time limit (50, 100, 200 or 400 ms by pixel count) times 2320 counts per ms; MPP writes one constant for every frame.",
      "docs/video/encode/h264-regs/design.md:119" },

    /* 0x3B0 的 nal_ref_idc（bit0～1）：作参考的帧写 3；MPP 取它的片头字段，P 帧为 2。 */
    { 3, 0x100, 0x3B0u, 0x00000003u, RO_KNOWN_F_OURS_BITS, 0u, 0x00000003u, 0u, 0u, 0u,
      "h264-enc-nal-ref-idc",
      "Reference frames carry nal_ref_idc 3 in the slice NAL header; MPP copies the priority of its own slice field, which is 2 for P frames.",
      "docs/video/encode/h264-regs/reference.md:241" },

    /* 0x3B4 的 direct_8x8_inference_flag（bit4）：H.264 A.3.2 的 c) 要求为 1；MPP 取
     * 它 SPS 里的同名字段，该字段跟 transform_8x8_mode 走，Baseline 与 Main 为 0。 */
    { 3, 0x100, 0x3B4u, 0x00000010u, RO_KNOWN_F_OURS_BITS, 0u, 0x00000010u, 0u, 0u, 0u,
      "h264-enc-direct-8x8",
      "direct_8x8_inference_flag is 1 as H.264 A.3.2 c) requires; MPP copies its SPS field, which follows transform_8x8_mode and is 0 for Baseline and Main profiles.",
      "docs/video/encode/h264-regs/reference.md:159" },

    /* 0x3B8 的两个色度 QP 偏移（bit13～17 与 bit18～22）：宿主按 D3D12 规范写 0，本库
     * 写同一份参数集字段；MPP 取它自己 PPS 的两个偏移，缺省都是 -6。 */
    { 3, 0x100, 0x3B8u, 0x007FE000u, RO_KNOWN_F_OURS_BITS, 0u, 0u, 0u, 0u, 0u,
      "h264-enc-pps-chroma-qp",
      "Both chroma QP offsets are 0 as the D3D12 host writes them; MPP copies its own PPS offsets, which default to -6.",
      "docs/video/encode/h264-regs/reference.md:166" },

    /* 0x3BC 的 cabac_init_idc（bit12～13）：本库写 0；MPP 在熵编码关闭时把它置 -1，两位
     * 读出来是 3。只在 CAVLC 时放通（同一帧 0x3B8 的 entropy_coding_mode_flag 两边都为
     * 0）：那时片头没有这个字段，码流相同；CABAC 的帧两边写的都是真实的上下文初值，
     * 不同仍记未解释。 */
    { 3, 0x100, 0x3BCu, 0x00003000u,
      RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS | RO_KNOWN_F_COND, 0x00003000u, 0u,
      0x3B8u, 0x00000001u, 0u,
      "h264-enc-cavlc-cabac-init-idc",
      "A CAVLC slice header has no cabac_init_idc (H.264 7.3.3), so the library writes 0 and MPP writes -1 (3 in two bits); the bitstreams are the same.",
      "docs/video/encode/h264-regs/reference.md:250" },

    /* 编码（单元 3、格式 0x101）的 HEVC 一侧：四处都与格式 0x100 的写法无关，取值由 HEVC
     * 编码寄存器库的文档写明。看门狗与读通道判定位在控制段（两格式共用的写法），另两处
     * 在运动搜索与码率段。掩码只覆盖文档说明的那几位；文档写明 MPP 一侧取值的用
     * MppBits 或只锁我方的 OursBits 收窄到文档说的情形。 */

    /* 看门狗 0x038：整寄存器就是时限，本库按编码宽高（8 对齐）分 50、100、200、400 毫秒
     * 四档，每毫秒 2320 个计数；MPP 的 HEVC 每帧写同一个负载阈值 0x1fffff，不是超时计数。 */
    { 3, 0x101, 0x038u, 0xFFFFFFFFu, 0u, 0u, 0u, 0u, 0u, 0u,
      "h265-enc-watchdog-tier",
      "The watchdog threshold is the frame's time limit (50, 100, 200 or 400 ms by the 8-aligned coded width and height) times 2320 counts per ms; MPP writes the load threshold 0x1fffff for every frame.",
      "docs/video/encode/hevc-regs/design.md:139" },

    /* 0x034 的读通道未完成事务的判定位（bit7）：控制段与 H.264 共用一份写法，本库两帧都
     * 写 1；MPP 的 HEVC 只在 P 帧写这一位，IDR 帧写 0。 */
    { 3, 0x101, 0x034u, 0x00000080u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS, 0u, 0x00000080u, 0u, 0u, 0u,
      "h265-enc-read-decision",
      "The read-channel outstanding-transaction flag is 1 on every frame as the shared control segment writes it; MPP's HEVC writes it only on P frames.",
      "docs/video/encode/hevc-regs/reference.md:492" },

    /* 0x374 的预测运动矢量横纵范围（bit0～7 与 bit8～15）：本库 P 帧写 5 × 5、帧内帧写 0；
     * MPP 两帧都写 5 × 5。矢量上限与候选数两位不在掩码之内。 */
    { 3, 0x101, 0x374u, 0x0000FFFFu, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS, 0x00000505u, 0u, 0u, 0u, 0u,
      "h265-enc-pmv-range-intra",
      "The prediction vector range is 5 x 5 on P frames and 0 on intra frames; MPP writes 5 x 5 on both frame types.",
      "docs/video/encode/hevc-regs/reference.md:509" },

    /* 0x103C 的 ROI 的 QP 图模式（bit30～31）：本库只在开 ROI 时写 1，固定 QP 不开 ROI 时
     * 写 0；MPP 的 HEVC 取配置的 qpmap_mode，缺省 1。 */
    { 3, 0x101, 0x103Cu, 0xC0000000u, RO_KNOWN_F_OURS_BITS, 0u, 0u, 0u, 0u, 0u,
      "h265-enc-roi-qpmap-mode",
      "The ROI QP map mode is 1 only when ROI is enabled and 0 otherwise; MPP's HEVC writes the configured qpmap mode, which defaults to 1.",
      "docs/video/encode/hevc-regs/reference.md:523" },

    /* 编码（单元 6、格式 0x402）的 JPEG：本库把 JPEG 头写进输出缓冲的开头并补到 8 字节的
     * 倍数、熵编码段从 8 字节对齐处写，因此没有"头余字节"；MPP 不补齐，头与码流的分界
     * 不在 8 字节边界上时，整 8 字节块里分界之前的字节经 0x0CC、0x0D0 交给硬件，分界在
     * 块内的位号写进 0x0F0 的起始位偏移。掩码只覆盖这几处：0x0CC、0x0D0 整寄存器，0x0F0
     * 只取位 21～16；0x0F0 的右侧与底部填充（位 5～0）两边的取法相同，仍受比较。 */

    /* 0x0C8（第三个输入平面的地址）：本库按输入格式只用得到的平面，用不到的写 0
     * （设计选择的第 8 条，照主线的 set_buffers 按平面数写地址）；MPP 的三个平面地址
     * 都填输入缓冲的文件号（hal_jpege_vepu2_gen_regs 的三行）。按反方向的地址项登记，
     * 只放通这一个寄存器、这一种单元与格式。 */
    { 6, 0x402, 0x0C8u, 0xFFFFFFFFu, RO_KNOWN_F_ADDR_MPP_NONZERO, 0u, 0u, 0u, 0u, 0u,
      "jpeg-enc-unused-plane-addr",
      "Unused input planes carry address 0 here, as the mainline driver writes the addresses of "
      "the planes the format uses; MPP fills all three plane addresses with the input buffer's "
      "file handle.",
      "docs/video/encode/jpeg/design.md:200" },

    /* 0x0CC 与 0x0D0（输出起点之前头余字节的高、低 32 位）：本库写 0。 */
    { 6, 0x402, 0x0CCu, 0xFFFFFFFFu, RO_KNOWN_F_OURS_BITS, 0u, 0x00000000u, 0u, 0u, 0u,
      "jpeg-enc-header-remainder-high",
      "The header ends on an 8-byte boundary, so the stream starts there and the bytes before it are zero; MPP hands the unaligned header tail over in these registers.",
      "docs/video/encode/jpeg/design.md:193" },
    { 6, 0x402, 0x0D0u, 0xFFFFFFFFu, RO_KNOWN_F_OURS_BITS, 0u, 0x00000000u, 0u, 0u, 0u,
      "jpeg-enc-header-remainder-low",
      "The header ends on an 8-byte boundary, so the stream starts there and the bytes before it are zero; MPP hands the unaligned header tail over in these registers.",
      "docs/video/encode/jpeg/design.md:193" },

    /* 0x0F0 的起始位偏移（bit21～16）：本库写 0（输出起点 8 字节对齐，见上两项）。 */
    { 6, 0x402, 0x0F0u, 0x003F0000u, RO_KNOWN_F_OURS_BITS, 0u, 0x00000000u, 0u, 0u, 0u,
      "jpeg-enc-stream-start-bit",
      "The stream starts at an 8-byte boundary, so the start bit offset is 0; MPP gives the bit offset of the first byte after the header.",
      "docs/video/encode/jpeg/design.md:193" },

    /* 0x19C 的启动位（bit0）：启动位由内核在写完其余寄存器之后最后写，库写 0；MPP 自己
     * 的写表里置这一位。 */
    { 6, 0x402, 0x19Cu, 0x00000001u, RO_KNOWN_F_MPP_BITS | RO_KNOWN_F_OURS_BITS,
      0x00000001u, 0x00000000u, 0u, 0u, 0u,
      "jpeg-enc-start-bit",
      "The kernel writes the start bit after the rest of the table; the library leaves it 0 and MPP sets the encoder start bit.",
      "docs/video/encode/jpeg/design.md:115" },

    /* 0x1B4 的片完成中断使能（bit16）：本库只在非末段开，末段不开（作业校验要求这一位与
     * 0x1AC 的 bit24 一致，内核才不会在帧中途按片完成报完成）；MPP 分段时每段都开。 */
    { 6, 0x402, 0x1B4u, 0x00010000u, RO_KNOWN_F_OURS_BITS, 0u, 0x00010000u, 0u, 0u, 0u,
      "jpeg-enc-part-done-int",
      "The part-done interrupt is enabled on the non-last parts only, as the job check requires it to follow 0x1AC bit24; MPP enables it on every part when it splits a picture.",
      "docs/video/encode/jpeg/design.md:198" },
};
static const int RO_KNOWN_COUNT = (int)(sizeof(k_ro_known) / sizeof(k_ro_known[0]));
#define RO_KNOWN_PTR k_ro_known
#endif

/* 地址落点的已知差异：文档写明我方的地址寄存器在某类帧上有意指向另一块缓冲（或
 * 另一个寄存器所指的同一处），与 MPP 不同。
 *
 * 上面的 RO_KNOWN_F_ADDR_OFF 一类只放通"偏移的取值不同"，不核我方地址落在哪一块；
 * 有意改指别的块时，只放通偏移会把"指错块"一并放过。本表的一项因此同时锁住我方
 * 地址的落点：落在名为 Block 的块里、块内偏移等于 BlockOffset，或等于同一帧我方
 * SameAs 寄存器的地址，二者至少写一种；再加两边都要满足的寄存器条件。
 *
 * 寄存器条件写成"或"连接的至多 RO_PLACE_ALTS 组，每组是"且"连接的至多 RO_PLACE_TERMS
 * 条：一条是同一帧里一个偏移的值满足 (值 & Mask) == Value，两边都满足才成立，任一方
 * 缺这个偏移时不成立。Mask 为 0 的条是空位；第一条为空位的组是空组，不参与"或"。
 * 一项至少写一个非空组。
 *
 * 每一列：
 *   Unit        单元号（与 RoKnownDiff 相同）
 *   Format      格式号（与 RoKnownDiff 相同，不收 RO_KNOWN_ANY_FORMAT）
 *   Offset      地址寄存器的字节偏移
 *   Block       我方地址必须落在的块名（与 DUMPMAP 的块名逐字相同）；NULL 表示不核块
 *   BlockOffset Block 非 NULL 时，块内偏移必须等于它
 *   SameAs      非 0 时，我方地址（去掉地址字内的标志位）必须等于同一帧我方这个
 *               地址寄存器的地址；0 表示不核
 *   Any         寄存器条件的各组，任一组成立即成立。本表的项都必须写条件：这类差异
 *               只在某类帧上出现
 *   Id         输出行 `known=<标识>` 用的短标识（英文，不含空格）
 *   Reason      一句话的英文理由
 *   Source      文档路径与行号，指向写明这一处与 MPP 不同、以及它出现在哪类帧上的那一句
 *
 * 判定：比较器比地址偏移时，先查 RoKnownDiff 的地址偏移项，再查本表；一项的落点与
 * 条件全部成立时记 addroff_known。条件写不出文档所说的那类帧时，取写表里能看到的、
 * 在那类帧上必然成立的最窄条件，并在注释里写明它比文档宽在哪里。 */
#define RO_PLACE_TERMS 2
#define RO_PLACE_ALTS  3

/* 寄存器条件的一条：两边 (Offset 的值 & Mask) == Value。Mask 为 0 表示空位。 */
typedef struct RoPlaceTerm {
    uint32_t Offset;
    uint32_t Mask;
    uint32_t Value;
} RoPlaceTerm;

/* 寄存器条件的一组：非空的各条全部成立。RequiresEr 为 1 时另要求这一帧的帧头
 * error_resilient_mode 为 1（从解码探针 -dump 的帧头行读，比较器按它放行）。 */
typedef struct RoPlaceAlt {
    int         RequiresEr;
    RoPlaceTerm All[RO_PLACE_TERMS];
} RoPlaceAlt;

typedef struct RoKnownPlace {
    int         Unit;
    int         Format;
    uint32_t    Offset;
    const char *Block;
    uint32_t    BlockOffset;
    uint32_t    SameAs;
    RoPlaceAlt  Any[RO_PLACE_ALTS];
    const char *Id;
    const char *Reason;
    const char *Source;
} RoKnownPlace;

/* VP9 两项地址落点的寄存器条件。写表里与本库判定一一对应的位（vcodec_vp9.c 的
 * write_param，取值来自 vcodec_vp9_state.c）：
 * - reg103（0x19C）bit23 `intra_only`：本库写 Intra，即关键帧或 intra_only 帧，恰是
 *   帧内帧。MPP 同样写"关键帧或 intra_only"。
 * - reg103 bit21 `refresh_en`、bit22 `prob_save_en`：容错帧上本库强制 frame_parallel
 *   为 1、refresh_frame_context 为 0（与 MPP 解析器相同），两位都写 0。两位为 0 只是
 *   容错帧的必要条件：非容错帧在 frame_parallel_decoding_mode 为 1 且
 *   refresh_frame_context 为 0 时也是 0。容错位本身由硬件从码流解析，写表里没有。
 * - reg075（0x12C）bit15 `segment_id_update`：段使能且 update_map、宽高变化、帧内帧、
 *   容错帧四种帧上为 1（docs/video/decode-regs/vp9/design.md 的容错帧说明），容错帧上必然为 1。
 * - reg075 bit19 `size_match`：本帧宽高与上一次解码的帧相同时为 1，为 0 恰是宽高变化
 *   的帧，与 SegLastZero 判定里的宽高一项相同。
 *
 * 帧内帧一组没有偏宽。容错帧一组（bit15 为 1、bit21 与 bit22 为 0）只用于帧头
 * error_resilient_mode 为 1 的帧：那两位只是容错帧的必要条件，比较器另按 -dump 帧头行
 * 读出的容错位收窄，非容错帧上同样的两位不再放行。宽高变化一组没有偏宽。 */
#define RO_KNOWN_VP9_INTRA     { 0, { { 0x19Cu, 0x00800000u, 0x00800000u }, { 0u, 0u, 0u } } }
#define RO_KNOWN_VP9_ER_NEED   { 1, { { 0x12Cu, 0x00008000u, 0x00008000u },                                                       { 0x19Cu, 0x00600000u, 0x00000000u } } }
#define RO_KNOWN_VP9_RESIZED   { 0, { { 0x12Cu, 0x00080000u, 0x00000000u }, { 0u, 0u, 0u } } }
#define RO_KNOWN_VP9_NO_ALT    { 0, { { 0u, 0u, 0u }, { 0u, 0u, 0u } } }

static const RoKnownPlace k_ro_known_place[] = {
    /* reg168：帧内帧、容错帧与宽高变化的帧读上下文块里偏移 40960 的全 0 段图区，MPP
     * 仍指轮换出的上一块段图。条件取帧内帧、容错帧与宽高变化三组；容错帧一组另要求
     * 帧头 error_resilient_mode 为 1，比容错帧那两位（bit15 为 1、bit21 与 bit22 为 0）
     * 更窄。 */
    { 1, 2, 0x2A0u, "ctx", 40960u, 0u,
      { RO_KNOWN_VP9_INTRA, RO_KNOWN_VP9_ER_NEED, RO_KNOWN_VP9_RESIZED },
      "vp9-segmap-last-zero",
      "Intra, error-resilient and resized frames read the all-zero segment map area of the "
      "context block; MPP keeps the rotated segment map.",
      "docs/video/decode-regs/vp9/design.md:70,90" },
    /* reg170：帧内帧与容错帧指本帧输出面自己的 colmv（与当前帧 colmv 的 reg131 同一
     * 地址），MPP 指最近一次非容错显示帧之后的参考 colmv。宽高变化而不容错的帧仍取上一
     * 帧的 colmv（docs/video/decode-regs/vp9/design.md 的容错帧说明），因此不取宽高变化一组。容错帧一组
     * 另要求帧头 error_resilient_mode 为 1，比容错帧那两位（bit15 为 1、reg103 bit21
     * 与 bit22 为 0）更窄。 */
    { 1, 2, 0x2A8u, NULL, 0u, 0x20Cu,
      { RO_KNOWN_VP9_INTRA, RO_KNOWN_VP9_ER_NEED, RO_KNOWN_VP9_NO_ALT },
      "vp9-prev-colmv-self",
      "Intra and error-resilient frames point the previous colmv at the frame's own colmv, "
      "as Linux mainline does; MPP keeps an older colmv.",
      "docs/video/decode-regs/vp9/design.md:70,91" },
};
static const int RO_KNOWN_PLACE_COUNT = (int)(sizeof(k_ro_known_place) / sizeof(k_ro_known_place[0]));

/* HEVC 与 H.264 的参考槽按 POC 配对（regoracle_cmp.c 的 ro_ref_slot_map）：同一帧两边有效
 * 参考的 POC 多重集相同、只是槽的次序不同时，按配对后的槽比较相等的寄存器记 known，输出行
 * 的标识与出处取这两个常量。这不是表项：它不按寄存器与位放通，只把我方的槽换到 MPP 里 POC
 * 相同的槽上再比。H.264 另把按参考槽编号的私有表位域按同一组映射换算：spspps 表里每格的
 * 长期参考位图按参考槽的映射换算，rps 表里三张初始参考表按 DPB 下标的映射换算。 */
#define RO_KNOWN_HEVC_REF_SLOT_ORDER_ID     "hevc-ref-slot-order"
#define RO_KNOWN_HEVC_REF_SLOT_ORDER_SOURCE "docs/video/decode-regs/hevc/reference.md:544"
#define RO_KNOWN_H264_REF_SLOT_ORDER_ID     "h264-ref-slot-order"
#define RO_KNOWN_H264_REF_SLOT_ORDER_SOURCE "docs/video/decode-regs/h264/reference.md:234"

#endif /* REGORACLE_KNOWN_H */
