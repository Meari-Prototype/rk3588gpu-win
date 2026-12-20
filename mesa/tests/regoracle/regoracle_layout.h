// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 布局表：取值由调用方的缓冲布局决定、两边按构造就不同的寄存器字段。
 *
 * 两边的输出表面与码流缓冲出自不同的分配：MPP 一侧是 MPP 自己的帧缓冲槽与码流
 * 包，按 MPP 的对齐规则（mpp/base/mpp_sys_cfg.c 的 mpp_sys_dec_buf_chk_proc）分配，
 * 码流包含整个时间单元；我方是解码探针的假表面与码流缓冲，行距、对齐高度与 tile
 * 的位置由探针选。寄存器库只把调用方给的布局写进这些字段（行距 / 16、行距 × 对齐
 * 高度 / 16、码流长度与起始位），同一字段两边的值因此不可直接比。
 *
 * 比较器对这些字段不比数值，而按规则核对两边是否都描述了一块合用的缓冲；规则
 * 成立时这一字段的差异记入 layout 类，不成立时仍记为未解释的差异。同一寄存器的
 * 其余位仍然参与比较。规则：
 *   RO_LAYOUT_COVER  两边的字段都非 0，且我方不小于 MPP：我方的表面在这一维上
 *                    不小于 MPP 为同一帧分配的表面。用于行距、平面大小与输出缓冲
 *                    的余量。
 *   RO_LAYOUT_LEN    两边的字段都非 0，且我方不大于 MPP：MPP 的码流包另含首 tile
 *                    之前的帧头字节，长度又按 128 字节取整。用于码流与缓冲长度。
 *   RO_LAYOUT_BYTE   两边的字段都是 8 的倍数：起始位落在字节边界上，两边都按
 *                    "首 tile 偏移的低 4 位 × 8"给出。用于码流起始位。
 *   RO_LAYOUT_WINDOW 码流窗口：同一帧两边的"长度 × 8 − 起始位"（从数据起点到缓冲末尾
 *                    的位数）相等，且两边的长度都非 0、起始位都小于 64。用于长度与起始位
 *                    分在两个寄存器、两边的缓冲起点不同的格式：单看长度或起始位，两边
 *                    都可能不同，合起来才是同一段码流。同一单元同一格式恰好登记两项：
 *                    掩码含 bit0 的一项是长度（单位字节），另一项是起始位（单位位）。
 *                    比较器比到其中一项时，在同一帧里取两边的这两个寄存器按上式核对；
 *                    任一边缺其中一个寄存器时规则不成立。规则成立时只放通这两个字段。
 *
 * 每一列：
 *   Unit    单元号（1 = VDPU381，2 = VDPU981，3 = VEPU580，4 = VDPU121，5 = rkjpegd，
 *           6 = VEPU121）
 *   Format  格式号（HEVC = 0、H.264 = 1、VP9 = 2、AV1 = 17、MPEG-4 = 0x201、
 *           MPEG-2 = 0x205、MPEG-1 = 0x206、VP8 = 0x20A、JPEG = 0x300、JPEG 编码 =
 *           0x402）
 *   Offset  字节偏移，必须落在该单元的可写表里、不在地址表里
 *   Mask    字段掩码：连续的一段位；字段值 = (值 & Mask) >> 最低置位的位号
 *   Rule    上面四条规则之一
 *   Id      输出行 `layout=<标识>` 用的短标识
 *   Reason  一句话的英文理由
 *   Source  文档路径与行号，指向写明"这一字段取调用方的布局"的那一句
 *   CondOffset 条件：同一帧里这个偏移的值，两边都要满足
 *   CondMask   (值 & CondMask) == CondValue；两边任一方缺这个偏移时条件不成立。
 *   CondValue   CondMask 为 0 表示这一项不带条件，CondOffset 与 CondValue 同时写 0。
 *
 * 条件让同一字段按情形适用不同的规则：两边的取值之间的关系本来随情形变化时（例如一边
 * 在某一情形下取整块缓冲的余量、其余情形取本段的缓冲），给同一寄存器登记两项，各带
 * 一种规则与一种条件。带条件的项只在条件成立时适用，其余情形由另一项决定。
 *
 * 规则：只收文档写明由调用方给的字段；规则只放通这一字段，不放通同一寄存器的
 * 其余位。布局表与已知差异表的掩码在同一寄存器上不重叠（-selftest 的
 * known-table-wellformed 核对）。布局表内同一寄存器上掩码重叠的项必须靠条件区分：
 * 至少一项带条件，且两处的条件不同。 */

#ifndef REGORACLE_LAYOUT_H
#define REGORACLE_LAYOUT_H

#include <stdint.h>

#define RO_LAYOUT_COVER 1
#define RO_LAYOUT_LEN   2
#define RO_LAYOUT_BYTE  3
#define RO_LAYOUT_PLACE 4
#define RO_LAYOUT_WINDOW 5
#define RO_LAYOUT_SEGMAP 6
#define RO_LAYOUT_SURFACE_COLMV 7

typedef struct RoLayoutReg {
    int         Unit;
    int         Format;
    uint32_t    Offset;
    uint32_t    Mask;
    int         Rule;
    const char *Id;
    const char *Reason;
    const char *Source;
    uint32_t    CondOffset;
    uint32_t    CondMask;
    uint32_t    CondValue;
} RoLayoutReg;

/* VDPU381 输出表面的三个字段：reg018 亮度行距、reg019 色度行距（各 16 位，单位 16
 * 字节），reg020 亮度平面大小（28 位，单位 16 字节）。三种格式各一组。 */
#define RO_LAYOUT_VDPU381_SURFACE(fmt, src)                                                      \
    { 1, (fmt), 0x048u, 0x0000FFFFu, RO_LAYOUT_COVER, "surface-y-stride",                        \
      "The luma stride is the caller's surface pitch; MPP allocates its own surface.", (src),     \
      0u, 0u, 0u },                                                                              \
    { 1, (fmt), 0x04Cu, 0x0000FFFFu, RO_LAYOUT_COVER, "surface-uv-stride",                       \
      "The chroma stride is the caller's surface pitch; MPP allocates its own surface.", (src),  \
      0u, 0u, 0u },                                                                              \
    { 1, (fmt), 0x050u, 0x0FFFFFFFu, RO_LAYOUT_COVER, "surface-y-size",                          \
      "The luma plane size is pitch times the caller's aligned height.", (src), 0u, 0u, 0u }

static const RoLayoutReg k_ro_layout[] = {
    RO_LAYOUT_VDPU381_SURFACE(1, "docs/video/decode-regs/common/reference.md:163"),
    RO_LAYOUT_VDPU381_SURFACE(0, "docs/video/decode-regs/common/reference.md:163"),
    RO_LAYOUT_VDPU381_SURFACE(2, "docs/video/decode-regs/vp9/reference.md:42"),

    /* VP9 三个参考的行距（reg079～084，亮度与色度各一格）与亮度平面大小（reg085～087）
     * 取参考表面自己的布局。 */
    { 1, 2, 0x13Cu, 0x0000FFFFu, RO_LAYOUT_COVER, "vp9-ref-stride",
      "Reference strides are the reference surfaces' pitches.",
      "docs/video/decode-regs/vp9/reference.md:105", 0u, 0u, 0u },
    { 1, 2, 0x140u, 0x0000FFFFu, RO_LAYOUT_COVER, "vp9-ref-stride",
      "Reference strides are the reference surfaces' pitches.",
      "docs/video/decode-regs/vp9/reference.md:105", 0u, 0u, 0u },
    { 1, 2, 0x144u, 0x0000FFFFu, RO_LAYOUT_COVER, "vp9-ref-stride",
      "Reference strides are the reference surfaces' pitches.",
      "docs/video/decode-regs/vp9/reference.md:105", 0u, 0u, 0u },
    { 1, 2, 0x148u, 0x0000FFFFu, RO_LAYOUT_COVER, "vp9-ref-stride",
      "Reference strides are the reference surfaces' pitches.",
      "docs/video/decode-regs/vp9/reference.md:105", 0u, 0u, 0u },
    { 1, 2, 0x14Cu, 0x0000FFFFu, RO_LAYOUT_COVER, "vp9-ref-stride",
      "Reference strides are the reference surfaces' pitches.",
      "docs/video/decode-regs/vp9/reference.md:105", 0u, 0u, 0u },
    { 1, 2, 0x150u, 0x0000FFFFu, RO_LAYOUT_COVER, "vp9-ref-stride",
      "Reference strides are the reference surfaces' pitches.",
      "docs/video/decode-regs/vp9/reference.md:105", 0u, 0u, 0u },
    { 1, 2, 0x154u, 0x0FFFFFFFu, RO_LAYOUT_COVER, "vp9-ref-y-size",
      "Reference plane sizes follow the reference surfaces' layout.",
      "docs/video/decode-regs/vp9/reference.md:106", 0u, 0u, 0u },
    { 1, 2, 0x158u, 0x0FFFFFFFu, RO_LAYOUT_COVER, "vp9-ref-y-size",
      "Reference plane sizes follow the reference surfaces' layout.",
      "docs/video/decode-regs/vp9/reference.md:106", 0u, 0u, 0u },
    { 1, 2, 0x15Cu, 0x0FFFFFFFu, RO_LAYOUT_COVER, "vp9-ref-y-size",
      "Reference plane sizes follow the reference surfaces' layout.",
      "docs/video/decode-regs/vp9/reference.md:106", 0u, 0u, 0u },

    /* MPEG-1/2 的码流窗口：寄存器 51 的码流长度从调用方第一片位置按 8 字节对齐的基准
     * 算到各片末尾，寄存器 122 的起始位是同一个基准窗口内的位号。MPP 从它自己的包内
     * 偏移算这两个数，窗口起点不同。 */
    { 4, 0x205, 0x0CCu, 0x00FFFFFFu, RO_LAYOUT_LEN, "mpeg2-stream-len",
      "The stream length counts from the caller's 8-byte-aligned slice base; MPP counts from its own packet position.",
      "docs/video/decode-regs/legacy/design.md:66", 0u, 0u, 0u },
    { 4, 0x205, 0x1E8u, 0xFC000000u, RO_LAYOUT_BYTE, "mpeg2-stream-start-bit",
      "The start bit is the caller's slice position inside the aligned window, given on a byte boundary.",
      "docs/video/decode-regs/legacy/reference.md:234", 0u, 0u, 0u },
    { 4, 0x206, 0x0CCu, 0x00FFFFFFu, RO_LAYOUT_LEN, "mpeg1-stream-len",
      "The stream length counts from the caller's 8-byte-aligned slice base; MPP counts from its own packet position.",
      "docs/video/decode-regs/legacy/design.md:66", 0u, 0u, 0u },
    { 4, 0x206, 0x1E8u, 0xFC000000u, RO_LAYOUT_BYTE, "mpeg1-stream-start-bit",
      "The start bit is the caller's slice position inside the aligned window, given on a byte boundary.",
      "docs/video/decode-regs/legacy/reference.md:234", 0u, 0u, 0u },

    /* MPEG-4 的码流窗口：寄存器 51 的长度（字节）与寄存器 122 的起始位（位）从调用方
     * 缓冲的 8 字节对齐基准起算。MPP 的第 0 个包从序列头起，两边的缓冲起点不同，
     * "长度 × 8 − 起始位"相同。 */
    { 4, 0x201, 0x0CCu, 0x00FFFFFFu, RO_LAYOUT_WINDOW, "mpeg4-stream-window",
      "The stream length counts from the caller's buffer base; MPP's first packet starts at the sequence header, so only length times 8 minus start bit agrees.",
      "docs/video/decode-regs/legacy/design.md:128", 0u, 0u, 0u },
    { 4, 0x201, 0x1E8u, 0xFC000000u, RO_LAYOUT_WINDOW, "mpeg4-stream-window",
      "The start bit is the macroblock-data position in the caller's aligned window; MPP's window starts at its own packet.",
      "docs/video/decode-regs/legacy/design.md:128", 0u, 0u, 0u },

    /* JPEG 的码流长度（reg008 的 bit31:4）：本库按 T.81 取到 EOI 为止，EOI 之后的字节
     * 不计入；MPP 的 jpegd 用整包长度算同一个字段，尾部的字节也参与 16 字节取整，因此
     * MPP 一侧不小于本库。只在 EOI 之后还有字节的图上两边不同。 */
    { 5, 0x300, 0x020u, 0xFFFFFFF0u, RO_LAYOUT_LEN, "jpeg-stream-len",
      "The stream length ends at the EOI marker; MPP takes the whole packet length, so bytes after EOI make its value not smaller.",
      "docs/video/decode-regs/jpeg/design.md:35", 0u, 0u, 0u },

    /* HEVC 的码流长度（reg016）：本库按 H.265 附录 B.3 取到 NAL 末尾，MPP 的 NAL 切分把下
     * 一个四字节起始码的 zero_byte 计入前一片，补齐后不小于本库。 */
    { 1, 0, 0x040u, 0xFFFFFFFFu, RO_LAYOUT_LEN, "hevc-stream-len",
      "The stream length ends each slice at its NAL end; MPP counts the next start code's zero_byte into the slice, so its aligned length is not smaller.",
      "docs/video/decode-regs/hevc/reference.md:84", 0u, 0u, 0u },

    /* AV1：码流起始位（寄存器 5 的 bit25～31）、载荷长度（寄存器 6）与缓冲长度
     * （寄存器 258）取首 tile 在码流缓冲里的位置与缓冲长度；后处理器的亮度与色度
     * 行距（寄存器 329 的高半与低半）取输出表面的行距。 */
    { 2, 17, 0x014u, 0xFE000000u, RO_LAYOUT_BYTE, "av1-stream-start-bit",
      "The start bit comes from the low four bits of the first tile offset in each side's buffer.",
      "docs/video/decode-regs/av1/reference.md:152", 0u, 0u, 0u },
    { 2, 17, 0x018u, 0xFFFFFFFFu, RO_LAYOUT_LEN, "av1-stream-len",
      "The payload length counts each side's own buffer; MPP's buffer holds the whole temporal unit and rounds to 128 bytes.",
      "docs/video/decode-regs/av1/reference.md:151", 0u, 0u, 0u },
    { 2, 17, 0x408u, 0xFFFFFFFFu, RO_LAYOUT_LEN, "av1-stream-buffer-len",
      "The buffer length is 16-byte aligned here and 128-byte aligned in MPP, over different buffers.",
      "docs/video/decode-regs/av1/reference.md:151", 0u, 0u, 0u },
    { 2, 17, 0x524u, 0xFFFF0000u, RO_LAYOUT_COVER, "av1-pp-y-stride",
      "The post-processor luma stride is the caller's output pitch.",
      "docs/video/decode-regs/av1/reference.md:73", 0u, 0u, 0u },
    { 2, 17, 0x524u, 0x0000FFFFu, RO_LAYOUT_COVER, "av1-pp-c-stride",
      "The post-processor chroma stride is the caller's output pitch.",
      "docs/video/decode-regs/av1/reference.md:73", 0u, 0u, 0u },

    /* JPEG 编码的输出缓冲余量（reg053，`0x0D4`）：从输出起点起可写的字节数取调用方给的
     * 输出缓冲容量，两边的缓冲由各自的调用方分配。MPP 的第 1～3 段取各段自己的缓冲
     * （每段约 2 字节/像素），按 `COVER` 核对：我方的容量不小于 MPP 给这一段的需要。
     * MPP 的第 0 段另取整块输出缓冲减去头长，那是整块缓冲的余量，可以比本库给一段的
     * 容量大；这一段按下一项的 `LEN` 规则核对。 */
    { 6, 0x402, 0x0D4u, 0xFFFFFFFFu, RO_LAYOUT_COVER, "jpeg-enc-buf-limit",
      "The byte limit from the output address is the capacity of the caller's output buffer; MPP counts the rest of its whole output buffer in its first part.",
      "docs/video/encode/jpeg/design.md:107", 0u, 0u, 0u },

    /* JPEG 编码的第 0 段：同一帧 `0x1AC` 的低 16 位是重启标记，两边都写 0xFFD0 加段的
     * 次序，本帧的第 0 段因此是 0xFFD0（编码库每段一个重启区间，MPP 每段记一个区间）。
     * 这一段 MPP 的 `0x0D4` 是整块输出缓冲减去头长（multi_core_start 的第 0 段），本库
     * 是调用方给这一段缓冲的容量；调用方的缓冲装得下各段，整块的余量因此不小于一段的
     * 容量，按 `LEN` 核对。判据是两边的大小关系，不是随便放过：我方更大时仍记未解释。 */
    { 6, 0x402, 0x0D4u, 0xFFFFFFFFu, RO_LAYOUT_LEN, "jpeg-enc-buf-limit-first-part",
      "MPP counts the rest of its whole output buffer from the header's byte position in its "
      "first part, and the caller's buffer holds every part, so the byte limit is not "
      "smaller than one part's capacity.",
      "docs/video/encode/jpeg/design.md:120", 0x1ACu, 0x0000FFFFu, 0x0000FFD0u },
};
static const int RO_LAYOUT_COUNT = (int)(sizeof(k_ro_layout) / sizeof(k_ro_layout[0]));

/* 偏移布局表：地址寄存器在缓冲里的偏移由各自的分配决定、两边按构造就不同的寄存器。
 *
 * 两边的块划分不同是常态：同一个寄存器在各自缓冲里的偏移因此不能直接比，只在规则成立
 * 时放通。规则：
 *   RO_LAYOUT_COVER  两边的偏移都非 0，且我方不小于 MPP。
 *   RO_LAYOUT_PLACE  偏移由各自的分配决定（我方与亮度同一块、MPP 独立成块一类），
 *                    不比数值，规则总是成立。
 *   RO_LAYOUT_SEGMAP 不比 MPP 的偏移，只核我方的落点：我方地址落在名为 segmap 的块
 *                    里，块内偏移按 4 KiB 对齐且不超过块大小的一半。探针按段首的尺寸
 *                    把两块轮换的段图连成一块、各占一半；库按本帧尺寸算每块的大小
 *                    （按 4 KiB 取整），第二块的起点在宽高变小的帧上小于那一半。
 *                    第二块的起点等于 ALIGN(ceil(W/64) × ceil(H/64) × 32, 4096)（W、H
 *                    是本帧宽高），但写表里没有本帧宽高：硬件自己解析非压缩头；
 *                    reg018～020 是探针表面池按段首尺寸定的行距与平面大小；reg106～111
 *                    是三个参考的宽高（缺失参考写 0）；reg032 的超时只按像素数分档。
 *                    因此只核 4 KiB 对齐与不超过一半，不核等于哪一个起点。
 *   RO_LAYOUT_SURFACE_COLMV
 *                    不比 MPP 的偏移，只核我方的落点：我方地址落在名为 surface[<i>]
 *                    的块里，块内偏移等于"本帧 reg020（0x050 的低 28 位）× 16 × 3 / 2，
 *                    按 128 字节向上取整"，且小于块大小，即 4:2:0 表面数据区之后的
 *                    colmv 起点。用于单元 1 的 HEVC（格式 0）、H.264（格式 1）与 VP9
 *                    （格式 2）：三种格式的探针表面池都是"每块表面一套布局，数据区之后
 *                    按 128 字节对齐放该表面自己的 colmv"，reg020 是这套布局的亮度平面
 *                    大小。Pair 非 0 时另要求本帧我方 Pair 寄存器的地址（去掉标志位）
 *                    与 colmv 落在同一块里；Pair 寄存器本帧没写、为 0 或落在块图之外
 *                    时规则不成立。
 *
 * 后两条是落点规则：登记了落点规则的寄存器，两边的偏移相等时同样核落点，落点不成立
 * 记 addroff_unknown；只比偏移会把"指到别的块、块内偏移碰巧与 MPP 相同"放过。
 *
 * 配对（Pair）只用于 H.264 与 HEVC：寄存器库在这两种格式上恒以同一个表面取亮度与
 * colmv（当前帧的 reg130 与 reg131，参考槽 i 的 reg164+i 与 reg181+i），只核"落在某块
 * 表面的 colmv 起点"会放过"指到另一个表面的 colmv"。VP9 不配对：reg170 是上一帧的
 * colmv，没有对应的亮度寄存器；三个参考的 colmv 与亮度寄存器之间另需一张映射。
 *
 * 每一列：
 *   Unit    单元号（与 RoLayoutReg 相同）
 *   Format  格式号（与 RoLayoutReg 相同）
 *   Offset  字节偏移，必须是该单元该格式的地址寄存器
 *   Rule    上面四条规则之一
 *   Id      输出行 `layout=<标识>` 用的短标识
 *   Reason  一句话的英文理由
 *   Source  文档路径与行号，指向写明"这一偏移取调用方的布局"的那一句；同一项把自
 *           己的地址寄存器对到该格式的布局节（表名、块名或寄存器号）
 *   Pair    同一表面亮度地址寄存器的字节偏移，只用于 RO_LAYOUT_SURFACE_COLMV；0 = 不
 *           配对。非 0 时必须是同一单元同一格式的地址寄存器
 *
 * 表为空时（RO_LAYOUT_OFF_TABLE_EMPTY 为 1）比较器按项数 0 处理；填表时把这个宏改为 0，
 * 并在下面的数组里逐项填写。 */
typedef struct RoLayoutOffset {
    int         Unit;
    int         Format;
    uint32_t    Offset;
    int         Rule;
    const char *Id;
    const char *Reason;
    const char *Source;
    uint32_t    Pair;
} RoLayoutOffset;

#define RO_LAYOUT_OFF_TABLE_EMPTY 0
#if RO_LAYOUT_OFF_TABLE_EMPTY
#define RO_LAYOUT_OFF_COUNT 0
#define RO_LAYOUT_OFF_PTR   ((const RoLayoutOffset *)0)
#else
/* H.264 与 HEVC 的 colmv：我方在每块表面数据区之后按 128 字节对齐处（探针的表面池，
 * 见规则 RO_LAYOUT_SURFACE_COLMV），并与 pair 寄存器的亮度地址同一块表面（库以同一个
 * 表面取亮度与 colmv）；MPP 另有一块。 */
#define RO_LAYOUT_OFF_PAIRED_COLMV(unit, fmt, off, pair, id, src)                              \
    { (unit), (fmt), (off), RO_LAYOUT_SURFACE_COLMV, (id),                                     \
      "The colmv is the caller's surface block after its 4:2:0 data at 128-byte alignment, "   \
      "in the same surface as the paired luma address; MPP keeps the colmv in a buffer of "    \
      "its own.",                                                                              \
      (src), (pair) }

/* 十六个参考的 colmv（reg181～196，偏移 0x2D4～0x310，步长 4），第 i 项配参考槽 i 的
 * 亮度（reg164+i，偏移 0x290 + 4i）。 */
#define RO_LAYOUT_OFF_REF_COLMV(unit, fmt, i, id, src)                                         \
    RO_LAYOUT_OFF_PAIRED_COLMV((unit), (fmt), 0x2D4u + 4u * (i), 0x290u + 4u * (i), (id), (src))
#define RO_LAYOUT_OFF_REF_COLMV16(unit, fmt, id, src)                                          \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 0u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 1u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 2u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 3u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 4u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 5u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 6u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 7u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 8u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 9u, (id), (src)),                                   \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 10u, (id), (src)),                                  \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 11u, (id), (src)),                                  \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 12u, (id), (src)),                                  \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 13u, (id), (src)),                                  \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 14u, (id), (src)),                                  \
    RO_LAYOUT_OFF_REF_COLMV((unit), (fmt), 15u, (id), (src))

/* VP9 的 colmv：我方在每块表面数据区之后按 128 字节对齐处（探针的表面池，见规则
 * RO_LAYOUT_SURFACE_COLMV），MPP 另有一块。不配对（见文件头"配对"一段）。 */
#define RO_LAYOUT_OFF_VP9_COLMV(off, id, src)                                                  \
    { 1, 2, (off), RO_LAYOUT_SURFACE_COLMV, (id),                                              \
      "The colmv is the caller's surface block after its 4:2:0 data at 128-byte alignment; "   \
      "MPP keeps the colmv in a buffer of its own.",                                           \
      (src), 0u }

/* 解码器级块里的段：地址取块的起点加块内偏移，块内偏移由本库自定，MPP 另有安排
 * （AV1 的接口第 1.3 节）。 */
#define RO_LAYOUT_OFF_BLOCK(off, id, why, src)                                                 \
    { 2, 17, (off), RO_LAYOUT_PLACE, (id), (why), (src), 0u }

/* 内部参考表面里的 mv 区：亮度在偏移 0、色度紧接亮度、mv 区在两者之后（AV1 的接口
 * 第 1.1 节），我方三段同一块，MPP 另有安排。 */
#define RO_LAYOUT_OFF_AV1_MV(off, id, src)                                                    \
    { 2, 17, (off), RO_LAYOUT_PLACE, (id),                                                      \
      "The mv address is inside the internal reference surface, whose luma, chroma and mv "    \
      "areas this library lays out in one block; MPP lays its own reference surface out "     \
      "differently.", (src), 0u }

/* HEVC 的行缓冲十类（reg133～142）：十类按基础系数排进一块，MPP 另按位深、tile 数与
 * CTB 细化每类的大小（hevc/reference.md 第 1.4 节）。 */
#define RO_LAYOUT_OFF_HEVC_RCB(off)                                                           \
    { 1, 0, (off), RO_LAYOUT_PLACE, "hevc-rcb-class-place",                                    \
      "The ten row-buffer classes are laid out in one block by the base coefficients; MPP "    \
      "refines each class size by bit depth, tile count and CTB, so the offsets differ.",     \
      "docs/video/decode-regs/hevc/reference.md:78,80", 0u }

static const RoLayoutOffset k_ro_layout_off[] = {
    /* H.264：当前帧的 colmv（reg131，配 reg130 的输出表面）与十六个参考的 colmv
     * （reg181+i，配 reg164+i）。探针每块表面在数据区之后放自己的 colmv（vdecprobe 的
     * -dump 一节）；库以同一个表面取当前帧的输出与 colmv、参考槽的亮度与 colmv
     * （h264/reference.md 第 8.4 节）。 */
    RO_LAYOUT_OFF_PAIRED_COLMV(1, 1, 0x20Cu, 0x208u, "h264-colmv-place",
                               "docs/video/decode-regs/h264/reference.md 的“地址段”"),
    RO_LAYOUT_OFF_REF_COLMV16(1, 1, "h264-ref-colmv-place",
                              "docs/video/decode-regs/h264/reference.md 的“地址段”"),

    /* H.264 行缓冲的 INTER_COL 与 FILT_COL 起点（reg138、reg142）：列类按帧高算；MPP 按
     * map unit 的高算，场与 MBAFF 时只有一半，起点比本库靠前。我方不小于 MPP。 */
    { 1, 1, 0x228u, RO_LAYOUT_COVER, "h264-rcb-col-height",
      "The column row-buffer classes use the frame height; MPP uses the map-unit height, which is half of it for field and MBAFF streams.",
      "docs/video/decode-regs/common/reference.md:197", 0u },
    { 1, 1, 0x238u, RO_LAYOUT_COVER, "h264-rcb-col-height",
      "The column row-buffer classes use the frame height; MPP uses the map-unit height, which is half of it for field and MBAFF streams.",
      "docs/video/decode-regs/common/reference.md:197", 0u },

    /* HEVC：当前帧的 colmv（reg131，配 reg130）与十六个参考的 colmv（reg181+i，配
     * reg164+i）。探针每块表面在数据区之后放自己的 colmv（vdecprobe 的 -dump 一节）；
     * 库的当前帧输出与 colmv 同一表面（hevc/reference.md 第 1.2 节与地址段表），参考槽
     * 的亮度与 colmv 取同一项，缺失与空槽换成错误参考的亮度与 colmv（第 8 节）。 */
    RO_LAYOUT_OFF_PAIRED_COLMV(1, 0, 0x20Cu, 0x208u, "hevc-colmv-place",
                               "docs/video/decode-regs/hevc/reference.md 的“地址段”"),
    RO_LAYOUT_OFF_REF_COLMV16(1, 0, "hevc-ref-colmv-place",
                              "docs/video/decode-regs/hevc/reference.md 的“地址段”"),

    /* HEVC 的行缓冲十类（reg133～142，偏移 0x214～0x238）：十类按基础系数排进一块，
     * MPP 另按位深、tile 数与 CTB 细化每类的大小，两边的块内偏移因此不同
     * （hevc/reference.md 第 1.4 节）。 */
    RO_LAYOUT_OFF_HEVC_RCB(0x214u), RO_LAYOUT_OFF_HEVC_RCB(0x218u),
    RO_LAYOUT_OFF_HEVC_RCB(0x21Cu), RO_LAYOUT_OFF_HEVC_RCB(0x220u),
    RO_LAYOUT_OFF_HEVC_RCB(0x224u), RO_LAYOUT_OFF_HEVC_RCB(0x228u),
    RO_LAYOUT_OFF_HEVC_RCB(0x22Cu), RO_LAYOUT_OFF_HEVC_RCB(0x230u),
    RO_LAYOUT_OFF_HEVC_RCB(0x234u), RO_LAYOUT_OFF_HEVC_RCB(0x238u),

    /* VP9：当前帧的 colmv、参考 colmv、概率表与段图块（缓冲由调用方按布局函数给的数
     * 分配，见 vp9/reference.md 第 1 节；地址段见第 2.3 节）。colmv 与段图用落点规则：
     * 我方的 colmv 必须是某块表面数据区之后的 colmv，段图必须是段图块的两半之一；
     * reg168 在与过去独立的帧上改指上下文块的全 0 区，登记在 regoracle_known.h 的
     * k_ro_known_place。 */
    RO_LAYOUT_OFF_VP9_COLMV(0x20Cu, "vp9-colmv-place",
                            "docs/video/decode-regs/vp9/reference.md:38,139；"
                            "docs/video/testing/vdecprobe/design.md:451"),
    RO_LAYOUT_OFF_VP9_COLMV(0x2A8u, "vp9-ref-colmv-place",
                            "docs/video/decode-regs/vp9/reference.md:38,150；"
                            "docs/video/testing/vdecprobe/design.md:451"),
    RO_LAYOUT_OFF_VP9_COLMV(0x2D4u, "vp9-ref-colmv-place",
                            "docs/video/decode-regs/vp9/reference.md:38,155；"
                            "docs/video/testing/vdecprobe/design.md:451"),
    RO_LAYOUT_OFF_VP9_COLMV(0x2D8u, "vp9-ref-colmv-place",
                            "docs/video/decode-regs/vp9/reference.md:38,155；"
                            "docs/video/testing/vdecprobe/design.md:451"),
    RO_LAYOUT_OFF_VP9_COLMV(0x2DCu, "vp9-ref-colmv-place",
                            "docs/video/decode-regs/vp9/reference.md:38,155；"
                            "docs/video/testing/vdecprobe/design.md:451"),
    { 1, 2, 0x288u, RO_LAYOUT_PLACE, "vp9-prob-table-place",
      "The probability table address is the caller's context block plus an offset; MPP keeps "
      "the context and the tables in its own blocks.",
      "docs/video/decode-regs/vp9/reference.md:7,133", 0u },
    { 1, 2, 0x2A0u, RO_LAYOUT_SEGMAP, "vp9-segmap-place",
      "The segment map is one half of the caller's two-block segment map; MPP keeps the "
      "segment map in its own buffer.",
      "docs/video/decode-regs/vp9/reference.md:54,149", 0u },
    { 1, 2, 0x2A4u, RO_LAYOUT_SEGMAP, "vp9-segmap-place",
      "The segment map is one half of the caller's two-block segment map; MPP keeps the "
      "segment map in its own buffer.",
      "docs/video/decode-regs/vp9/reference.md:54,149", 0u },
    { 1, 2, 0x2B0u, RO_LAYOUT_PLACE, "vp9-prob-writeback-place",
      "The probability write-back table address is the caller's context block plus an offset; "
      "MPP keeps it in its own buffer.",
      "docs/video/decode-regs/vp9/reference.md:7,140", 0u },

    /* AV1：解码器级块里的五类行缓冲、全局运动、tile 信息、颗粒、MC 同步与去块控制；
     * 各段按 4 KiB 对齐，块内偏移由本库自定（av1/reference.md 第 1.3 节）。 */
    RO_LAYOUT_OFF_BLOCK(0x14Cu, "av1-global-model-place",
        "The global motion buffer is a segment of the decoder block, whose segment offsets "
        "this library picks; MPP keeps its own buffer.",
        "docs/video/decode-regs/av1/reference.md:113"),
    RO_LAYOUT_OFF_BLOCK(0x154u, "av1-cdef-place",
        "The CDEF row buffer is a segment of the decoder block, whose segment offsets this "
        "library picks; MPP keeps its own buffer.",
        "docs/video/decode-regs/av1/reference.md:113"),
    RO_LAYOUT_OFF_BLOCK(0x164u, "av1-sr-place",
        "The super-resolution row buffer is a segment of the decoder block, whose segment "
        "offsets this library picks; MPP keeps its own buffer.",
        "docs/video/decode-regs/av1/reference.md:113"),
    RO_LAYOUT_OFF_BLOCK(0x16Cu, "av1-lr-place",
        "The loop-restoration row buffer is a segment of the decoder block, whose segment "
        "offsets this library picks; MPP keeps its own buffer.",
        "docs/video/decode-regs/av1/reference.md:113"),
    RO_LAYOUT_OFF_BLOCK(0x17Cu, "av1-film-grain-place",
        "The film grain buffer is a segment of the decoder block, whose segment offsets this "
        "library picks; MPP keeps its own buffer.",
        "docs/video/decode-regs/av1/reference.md:113"),
    RO_LAYOUT_OFF_BLOCK(0x29Cu, "av1-tile-info-place",
        "The tile information buffer is a segment of the decoder block, whose segment offsets "
        "this library picks; MPP keeps its own buffer.",
        "docs/video/decode-regs/av1/reference.md:113"),
    RO_LAYOUT_OFF_BLOCK(0x2A4u, "av1-stream-place",
        "The stream address is the caller's buffer plus the aligned first tile offset; MPP "
        "points it at its own packet.",
        "docs/video/decode-regs/av1/reference.md 的“码流地址”"),
    RO_LAYOUT_OFF_BLOCK(0x2ACu, "av1-cdf-out-place",
        "The CDF output table is the second segment of the per-job block; MPP keeps its own "
        "buffer.",
        "docs/video/decode-regs/av1/reference.md:139,144"),
    RO_LAYOUT_OFF_BLOCK(0x2BCu, "av1-mc-sync-place",
        "The MC synchronisation buffers are a segment of the decoder block; MPP keeps its own "
        "buffer.",
        "docs/video/decode-regs/av1/reference.md:113"),
    RO_LAYOUT_OFF_BLOCK(0x2C4u, "av1-mc-sync-place",
        "The MC synchronisation buffers are a segment of the decoder block; MPP keeps its own "
        "buffer.",
        "docs/video/decode-regs/av1/reference.md:113"),
    RO_LAYOUT_OFF_BLOCK(0x2DCu, "av1-db-control-place",
        "The deblocking control buffer is a segment of the decoder block; MPP keeps its own "
        "buffer.",
        "docs/video/decode-regs/av1/reference.md:113,178"),

    /* AV1：内部参考表面里的 mv 区（当前帧与七个参考），三段的位置与调用方的分配见
     * av1/reference.md 第 1.1 节。 */
    RO_LAYOUT_OFF_AV1_MV(0x214u, "av1-mv-place",
                         "docs/video/decode-regs/av1/reference.md:47,54,63"),
    RO_LAYOUT_OFF_AV1_MV(0x21Cu, "av1-ref-mv-place",
                         "docs/video/decode-regs/av1/reference.md:47,54,63"),
    RO_LAYOUT_OFF_AV1_MV(0x224u, "av1-ref-mv-place",
                         "docs/video/decode-regs/av1/reference.md:47,54,63"),
    RO_LAYOUT_OFF_AV1_MV(0x22Cu, "av1-ref-mv-place",
                         "docs/video/decode-regs/av1/reference.md:47,54,63"),
    RO_LAYOUT_OFF_AV1_MV(0x234u, "av1-ref-mv-place",
                         "docs/video/decode-regs/av1/reference.md:47,54,63"),
    RO_LAYOUT_OFF_AV1_MV(0x23Cu, "av1-ref-mv-place",
                         "docs/video/decode-regs/av1/reference.md:47,54,63"),
    RO_LAYOUT_OFF_AV1_MV(0x244u, "av1-ref-mv-place",
                         "docs/video/decode-regs/av1/reference.md:47,54,63"),
    RO_LAYOUT_OFF_AV1_MV(0x24Cu, "av1-ref-mv-place",
                         "docs/video/decode-regs/av1/reference.md:47,54,63"),

    /* AV1：后处理器输出的色度地址是亮度地址加色度偏移（av1/reference.md 第 1.2 节），
     * MPP 自己的输出表面另有排法。 */
    { 2, 17, 0x520u, RO_LAYOUT_PLACE, "av1-pp-chroma-place",
      "The post-processor chroma address is the caller's output address plus the chroma "
      "offset; MPP lays its own output surface out differently.",
      "docs/video/decode-regs/av1/reference.md:106", 0u },
};
static const int RO_LAYOUT_OFF_COUNT = (int)(sizeof(k_ro_layout_off) / sizeof(k_ro_layout_off[0]));
#define RO_LAYOUT_OFF_PTR k_ro_layout_off
#endif

#endif /* REGORACLE_LAYOUT_H */
