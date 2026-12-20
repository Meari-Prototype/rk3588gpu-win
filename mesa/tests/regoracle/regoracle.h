// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 寄存器对照测试台的公共头：入口、自测报告与各翻译单元之间的接口。
 *
 * 本头只给本项目的类型与函数声明，不含 MPP 与 SDK 的头。原因：MPP 的语法头
 * 定义了与 SDK 的 dxva.h 同名而布局不同的结构，MPP 一侧与本项目一侧的文件
 * 必须分开，之间只传字节指针、长度与本项目自己的结构。
 *
 * 替身（mppwin\mppwin.c）、OS 层（mppwin\os_layer.c）与假平台（rofake_plat.c）
 * 也包含本头，把各自的自测检查项按同一格式汇总到入口。 */

#ifndef REGORACLE_H
#define REGORACLE_H

#include <stddef.h>
#include <stdint.h>

/* 退出码：0 成功；1 命令的判据未满足（-selftest 有失败项、-mpp-info 的芯片或
 * HAL 与期望不符）；2 工具错误（-ours 的作业数与提交帧数不符一类，比较器起
 * 使用）；64 用法错误。各命令用到哪个码写进 docs/video/testing/reg-oracle/reference.md 的退出码表。 */
#define RO_EXIT_OK       0
#define RO_EXIT_CHECK    1
#define RO_EXIT_TOOL     2
#define RO_EXIT_USAGE   64

/* 自测报告：各模块追加检查，入口按 failures 决定退出码。 */
typedef struct RoTestReport {
    int checks;
    int failures;
} RoTestReport;

/* 本程序用到的编码号，取 MPP 的 MppCodingType 数值（inc\rk_type.h）；
 * MPP 的头与 SDK 的 dxva.h 不能同处一个翻译单元，本头因此只写数值，名字见这里。
 * MPEG-1 与 MPEG-2 在 MPP 里是同一个编码号：解析器按码流里的序列头分辨两者。 */
#define RO_CODING_AVC   7            /* MPP_VIDEO_CodingAVC */
#define RO_CODING_HEVC  0x01000004   /* MPP_VIDEO_CodingHEVC */
#define RO_CODING_VP9   10           /* MPP_VIDEO_CodingVP9 */
#define RO_CODING_AV1   0x01000008   /* MPP_VIDEO_CodingAV1 */
#define RO_CODING_MPEG2 2            /* MPP_VIDEO_CodingMPEG2（MPEG-1 与 MPEG-2） */
#define RO_CODING_MPEG4 4            /* MPP_VIDEO_CodingMPEG4 */
#define RO_CODING_MJPEG 8            /* MPP_VIDEO_CodingMJPEG */
#define RO_CODING_VP8   9            /* MPP_VIDEO_CodingVP8 */

/* 记一项检查。pass 为 0 时 detail 写不通过的原因（英文），可以为 NULL。 */
void ro_check(RoTestReport *report, const char *name, int pass, const char *detail);

/* CRC32（多项式 0xEDB88320，与解码探针的 VpdCrcUpdate 同一条）：打印表的摘要
 * 与比较器核对表的内容都用它，两边的算法必须一致。 */
uint32_t ro_crc32(const uint8_t *data, size_t size);

/* 各模块的自测。都不依赖 MPP 的解码：替身与 OS 层的正确性先单独证明，
 * 接 MPP 之后跑不通时分得清是哪一边；假平台的自测只用平台与分配器的接口。 */
int mppwin_selftest(RoTestReport *report);
int os_layer_selftest(RoTestReport *report);
int rofake_plat_selftest(RoTestReport *report);

/* -mpp-info：写芯片、硬件号、四个 HAL 与支持情况，返回退出码。实现在
 * rofake_plat.c，因为要包含 MPP 的头。 */
int rofake_plat_mpp_info(void);

/* 假分配器记下的 fd 到大小；没有这个 fd 时返回 0。打印地址寄存器时用。 */
size_t rofake_fd_size(int fd);

/* 假分配器记下的 fd 到内存；没有这个 fd 时返回 NULL（Size 写 0）。取表时用：
 * 表的内容在假分配器的内存里。 */
void *rofake_fd_ptr(int fd, size_t *size);

/* 自测用：从假分配器取一块带文件号的缓冲。返回文件号，取不到时返回 -1 并把
 * Ptr 写成 NULL。释放用 rofake_fd_free。 */
int rofake_fd_alloc(size_t size, void **ptr);
void rofake_fd_free(int fd, void *ptr);

/* ---- 设备替身的捕获 ------------------------------------------------------------------------------------------------ */

/* 一个字：作业里写过的寄存器。Offset 是字节偏移，按升序排列。Size 是这个字在
 * CMD_SEND 时按假分配器的 fd 表查到的大小（不是 fd 时为 0）；缓冲在作业结束后
 * 就被释放，所以大小要在捕获时记下，打印时不能再查。 */
typedef struct RoJobReg {
    uint32_t Offset;
    uint32_t Value;
    uint64_t Size;
} RoJobReg;

/* 一条 REG_OFFSET：寄存器号与缓冲内偏移。字节偏移 = RegIdx × 4。 */
typedef struct RoJobOffset {
    uint32_t RegIdx;
    uint32_t Offset;
} RoJobOffset;

/* 一条 RCB_INFO：寄存器号与行缓冲大小。 */
typedef struct RoJobRcb {
    uint32_t RegIdx;
    uint32_t Size;
} RoJobRcb;

/* 一张私有表：表规格里的一项在 MPP 缓冲里的内容（见 regoracle_tables.h）。
 *
 * 表在作业送出的时刻才完整，设备替身在 CMD_SEND 时按规格把它拷出来：Name 是表
 * 名，RegOffset 是指向它的地址寄存器的字节偏移，Fd 是那个寄存器的值（假分配器
 * 的文件号），Offset 是它在缓冲里的偏移，Length 是规格长度，Data 是拷出的字节。
 *
 * 缺表时 Missing 置 1、Data 为 NULL，Why 写原因（对象、文件号、偏移、长度与缓冲
 * 大小）。缺表是工具错误，不是差异：它说明规格长度超出 MPP 的缓冲或寄存器写的
 * 不是文件号。 */
typedef struct RoJobTable {
    const char    *Name;
    uint32_t       RegOffset;
    int            Fd;
    uint32_t       Offset;
    uint32_t       Length;
    const uint8_t *Data;
    int            Missing;
    char           Why[192];
} RoJobTable;

/* 一个作业：一次 CMD_SEND 时的寄存器快照，以及这个作业记下的偏移、行缓冲与
 * 按表规格取到的私有表。 */
typedef struct RoJob {
    int                  Client;       /* 客户端号（MPP 的 MppClientType 数值） */
    int                  RegCount;
    const RoJobReg      *Regs;
    int                  OffsetCount;
    const RoJobOffset   *Offsets;
    int                  RcbCount;
    const RoJobRcb      *Rcbs;
    int                  TableCount;
    const RoJobTable    *Tables;
} RoJob;

/* 捕获由设备替身在 CMD_SEND 时追加、在段开始前清空；内存由捕获自己管。
 * Unit 与 Format 是当前段的单元号与格式号：表规格按它们取，同一个客户端承载
 * 多种格式，按客户端取会让 H.264 与 HEVC 用同一长度。 */
void ro_capture_reset(int unit, int format);
int ro_capture_count(void);
const RoJob *ro_capture_job(int index);

/* ---- 段表与取包 ---------------------------------------------------------------------------------------------------- */

/* 编码段的一帧：尺寸与行距、帧 QP、level 与帧类型。编码探针按帧给尺寸（edge 段两种
 * 尺寸各两帧）与 QP（qp_176x144 三档各两帧），MPP 的一方也按帧改这几项。
 * Level 是送进 MPP 的取值：H.264 是 `h264:level`（level_idc），HEVC 是 `h265:level`
 * （general_level_idc，MPP 的 H265_LEVEL* 就是它）。两者对同一尺寸取同一档的规则各不相同
 * （H.264 按表 A-1 的宏块数，HEVC 按表 A.8 与 A.9 的亮度取样数），见 regoracle_streams.c。 */
typedef struct RoEncFrame {
    int Width;
    int Height;
    int HorStride;   /* prep:hor_stride */
    int VerStride;   /* prep:ver_stride，取高按 16 向上对齐 */
    int Qp;          /* rc:qp_init（不开 ROI 的段另有四个上下限也取它） */
    int Level;       /* h264:level，按 H.264 表 A-1 取能容纳这一帧的最小一档 */
    int Intra;       /* 1 = 帧内（IDR）：段内第一帧与换尺寸的帧 */
    /* 本帧的 QP 图矩形（像素，左上角与宽高），只在开了 ROI 的段上有值：段里的两帧各一个
     * 矩形（第一帧与 CTU 对齐，第二帧只与 16x16 块对齐）。不开 ROI 的段四项都是 0。 */
    int RoiX;
    int RoiY;
    int RoiW;
    int RoiH;
    int RoiQp;       /* 矩形内的取值：相对模式是加在帧 QP 上的调整量，绝对模式是块的 QP */
} RoEncFrame;

/* 编码一段的配置，取自编码探针 -dump 的配置行（段名、profile、图样、熵编码、8x8 变换、
 * 去块与参考帧数每段一项，尺寸、QP、level 与帧类型逐帧给）。H.264 与 HEVC 的段同处这张
 * 表，按 Coding 分三支：熵编码、8x8 变换、去块与参考帧数是 H.264 的配置项，HEVC 一段只用
 * Profile（`h265:profile`）与逐帧的 Level（`h265:level`），其余几项照 H.264 的规则填、驱动
 * 不设；JPEG 一段只用 JpegQuality 与逐帧的尺寸、行距、帧类型，其余几项照 H.264 的规则填、
 * 驱动不设。 */
typedef struct RoEncSegment {
    const char      *Name;
    int              Coding;          /* RO_CODING_AVC、RO_CODING_HEVC 或 RO_CODING_MJPEG */
    int              Format;          /* 编码段的格式号：H.264 是 0x100，HEVC 是 0x101，JPEG 是 0x402 */
    int              Frames;
    int              JobsPerFrame;    /* 一帧起几个 MPP 作业：JPEG 的四段分核写 4，其余写 1 */
    int              JpegQuality;     /* JPEG 的质量（jpeg:q_factor 与两个上下限按它算），其余段的 0 不用 */
    int              Profile;         /* h264:profile；HEVC 是 h265:profile */
    int              Pattern;         /* RO_ENC_PATTERN_A / RO_ENC_PATTERN_B */
    int              Cabac;           /* h264:cabac_en */
    int              Trans8x8;        /* h264:trans8x8 */
    int              DeblockDisable;  /* h264:dblk_disable */
    int              DeblockAlpha;    /* h264:dblk_alpha */
    int              DeblockBeta;     /* h264:dblk_beta */
    int              RefNum;          /* 参考帧数（探针的 max refs） */
    int              RoiMode;         /* RO_ENC_ROI_*：0 不开 ROI，1 相对 QP 图，2 绝对 QP 图 */
    int              RoiQpMin;        /* 八个区的 QP 下限（rc:qp_min 与 rc:qp_min_i），0 = 取本帧 QP */
    int              RoiQpMax;        /* 八个区的 QP 上限（rc:qp_max 与 rc:qp_max_i），0 = 取本帧 QP */
    const char      *SkipWhy;         /* 非 NULL 时这一段不比，行里写这句原因 */
    const RoEncFrame *Frame;
} RoEncSegment;

/* 段里的 QP 图模式。相对模式：矩形内的取值是加在帧 QP 上的调整量，矩形外不调整；本库与
 * MPP 的写法相同（MPP 的 `qp_adj_mode` 0）。绝对模式：矩形内是块的最终 QP，矩形外仍是块
 * 的 QP，本库在绝对模式下每一块都要给 QP，MPP 的矩形外是"不调整"——MPP 一方因此先加一个
 * 盖满全图的区域（取值取帧 QP），再加段里登记的矩形（见 docs/video/testing/reg-oracle/design.md 的"每帧的 QP 图（ROI）"）。 */
#define RO_ENC_ROI_NONE 0
#define RO_ENC_ROI_REL  1
#define RO_ENC_ROI_ABS  2

/* 一帧的 QP 图区域：送进 MPP 的 `RoiRegionCfg`（x、y、w、h 是像素，另三项是强制帧内、
 * QP 模式与取值）。由段配置生成，顺序就是送进 `mpp_enc_roi_add_region` 的顺序。 */
typedef struct RoEncRoiRegion {
    int X;
    int Y;
    int W;
    int H;
    int ForceIntra;
    int QpMode;      /* 0 = 相对 QP，1 = 绝对 QP */
    int QpVal;
} RoEncRoiRegion;

/* 一帧最多几个区域：绝对模式两个（盖满全图的与段里登记的），相对模式一个。 */
#define RO_ENC_ROI_REGION_MAX 2

/* 图样：A 是静止的渐变纹理，B 每帧水平平移 4 像素（vencprobe_core.h 的 VpcFillFrame）。 */
#define RO_ENC_PATTERN_A 0
#define RO_ENC_PATTERN_B 1

/* 一段码流的取包回调。Open 返回 1 = 有包可送；0 = 本版本没有这段的取包实现；
 * -1 = 出错。Next 返回 1 = 交出一个包（Data/Size 交出）；0 = 没有更多；-1 = 出错。
 * 出错时为什么写进 Why（英文，对象、调用与取值）。Close 释放 State，可为 NULL。
 *
 * 编码段没有取包回调：驱动按编码配置把图样填进 MPP 的缓冲送给编码器，不读码流。两类
 * 段在段表里同处一张表、由段名区分：编码段的配置在 ro_enc_segment_of 的表里（见
 * regoracle_streams.c）。RoFileSegment 之类按位置给的段结构因此不受影响。 */
typedef struct RoSegment {
    const char *Name;        /* 与 vdecprobe -dump 的段名逐字相同 */
    int         Coding;      /* RO_CODING_* */
    int         Unit;        /* 单元号（driver\rk3588gpu_wddm.h 的 RKG_VID_SUB_UNIT_*） */
    int         Format;      /* 格式号（RKG_VID_SUB_FMT_*） */
    int         Split;       /* 1 = 整段一包、由解析器分帧；0 = 每包一帧 */
    int         CommitFrames;/* 解码探针的提交帧数（有写表的帧）。按段声明的 MPP 期望作业数
                                另见 RoSegmentExpect 与 ro_segment_expect */
    int       (*Open)(const struct RoSegment *seg, void **state, char *why, size_t cap);
    int       (*Next)(void *state, const uint8_t **data, size_t *size, char *why, size_t cap);
    void      (*Close)(void *state);
} RoSegment;

extern const RoSegment k_ro_segments[];
extern const int k_ro_segment_count;

/* 按段声明的 MPP 期望，只用于 MPP 的解析器与解码探针不一一对应的段：这些段的 MPP
 * 作业数不等于提交帧数，逐个作业的写表内容也另有来历，段表本身写不下。
 * Jobs 是 MPP 必须起出的作业数（不等于这个数即工具错误）；StreamLens 是每个作业
 * 写出的 sw51（0x0CC）流长（低 24 位），为 NULL 时不核对。 */
typedef struct RoSegmentExpect {
    int             Jobs;
    const uint32_t *StreamLens;
    int             StreamLenCount;
} RoSegmentExpect;

/* 查一段的声明；没有声明时返回 NULL。实现在 regoracle_streams.c。 */
const RoSegmentExpect *ro_segment_expect(const RoSegment *seg);

/* 按段名找段，返回下标；没有时返回 -1。 */
int ro_segment_find(const char *name);

/* ---- 磁盘上的码流（-file 与 -codec） ---------------------------------------------------------------- */

/* -codec 的四种取值。 */
#define RO_FILE_H264 0
#define RO_FILE_HEVC 1
#define RO_FILE_VP9  2
#define RO_FILE_AV1  3

/* 一个动态段：码流在磁盘上，段名取文件名去掉扩展名，编码号、单元号与格式号按 -codec
 * 取，分包方式由容器决定（Annex B 整份一包、分帧模式；IVF 与 WebM 每帧或每块一包）。
 * 段结构放在最前面：驱动的取包回调只收到 &Seg，靠它反推回本结构。
 *
 * 文件在 Open 时整份读入，Open 按容器建帧表；容器按内容认，不看扩展名。失败时 Why
 * 写出文件名、容器与格式（读不进时写 errno 的文字）。Close 释放文件字节与帧表。
 * 动态段不进段表，ro_segment_find 找不到它，同一个进程只用一份。 */
typedef struct RoFileSegment {
    RoSegment Seg;
    char      Name[128];    /* 段名：文件名去掉目录与扩展名 */
    char      Path[512];    /* 码流的完整路径 */
} RoFileSegment;

/* 填一个动态段：段名、编码号、单元号、格式号、分包方式与三个取包回调。只做这些，
 * 文件在 Open 时读，因此路径写错或容器不符时由 Open 报错。返回 0 = 成功；
 * 1 = 路径或文件名不合用（太长、没有文件名），Why 写原因。 */
int ro_file_segment_init(RoFileSegment *seg, const char *path, int codec, char *why, size_t cap);

/* 单元与格式决定地址表：1 = 这个偏移是地址寄存器。 */
int ro_seg_reg_is_address(const RoSegment *seg, uint32_t offset);

int ro_streams_selftest(RoTestReport *report);

/* ---- MPI 无线程驱动 ------------------------------------------------------------------------------------------------ */

/* 取下一包：1 = 有包；0 = 没有更多；-1 = 出错（Why 写原因）。 */
typedef int (*RoPacketNext)(void *ctx, const uint8_t **data, size_t *size, char *why, size_t cap);

/* MPP 的截断点：动态段在 mpi->decode 返回非 0 时记下已捕获的作业数与原因，不再送
 * 后面的包，送一个 EOS 空包收尾后按成功返回。AtJob 是截断前已经捕获的作业数；
 * Why 写调用与返回值（英文）。内置段不传这一项，报错即工具错误。 */
typedef struct RoMppStop {
    int  Stopped;
    int  AtJob;
    char Why[192];
} RoMppStop;

/* 用 MPP 的 MPI 无线程模式解一段。Coding 是 RO_CODING_*，Split 为 1 时整段交给
 * 解析器自己分帧；PacketBuffer 为真时每个包从 MPP 的缓冲接口取一块与包等长的缓冲、
 * 拷入包的数据再挂到包上（JPEG 的解析器与 HAL 要读包缓冲的文件号）。作业列表在
 * ro_capture_* 里，调用开始前由调用方清空（ro_capture_reset 带当前段的单元与
 * 格式）。Stop 为 NULL 时报错即工具错误；非 NULL 时 decode 报错记成截断点、不再送
 * 剩余的包。返回 0 = 成功；1 = 工具错误，Why 写对象、调用与取值。 */
int ro_mpp_run(int coding, int split, RoPacketNext next, void *ctx, int packet_buffer,
               RoMppStop *stop, char *why, size_t cap);

/* 把一块码流按 JPEG 的送包方式挂到 MPP 缓冲上，核对包记着缓冲、缓冲内容与码流逐字节
 * 相同。回 1 = 通过；0 = 不通过，Why 写原因。实现在 regoracle_mpp.c（要 MPP 的头）。 */
int ro_mpp_packet_buffer_selftest(const uint8_t *data, size_t size, char *why, size_t cap);

/* 按段表的一项运行：打开取包、驱动 MPP、关闭取包。返回值同 ro_mpp_run。 */
int ro_mpp_dump_segment(const RoSegment *seg, char *why, size_t cap);

/* 同上，另把 MPP 的截断点交给调用方：动态段用这一支，Stop 由调用方清零。
 * 内置段走上面那个入口（Stop 为 NULL，报错即工具错误）。 */
int ro_mpp_dump_segment_stop(const RoSegment *seg, RoMppStop *stop, char *why, size_t cap);

/* ---- MPI 编码驱动 -------------------------------------------------------------------------------------------------- */

/* 按段表的编码配置编一段：mpp_create、修编码配置的更新位、MPP_SET_OUTPUT_TIMEOUT 阻塞、
 * mpp_init(MPP_CTX_ENC, 段的编码)、MPP_ENC_SET_CFG、逐帧填图样送帧取包、最后一帧带
 * EOS。作业由设备替身按 CMD_SEND 次序编号，一帧一个。请求得不到满足时写一行原因并
 * 返回 1（工具错误），调用方按段记 SEGERR。实现在 regoracle_mpp.c。 */
int ro_mpp_encode_segment(const RoSegment *seg, char *why, size_t cap);

/* 编码段的表从编码探针的计划表填一次（段名与逐帧配置）。驱动与自测在用到逐帧配置
 * 之前各调一次；重复调用没有副作用。实现在 regoracle_streams.c。 */
void ro_enc_table_prepare(void);

/* 按段名取编码段的配置；不是编码段（段表里没有这段，或这段是解码段）时返回 NULL。
 * 编码段的类由这张表判定：两类段的名字不同，同一张段表里按名字各认各的。 */
const RoEncSegment *ro_enc_segment_of(const RoSegment *seg);

/* 编码段的描述：段数、按下标取一段（RoSegment，H.264 与 HEVC 是单元 3、格式号 0x100 或
 * 0x101，JPEG 是单元 6、格式号 0x402）、按名字找下标。编码段不在 k_ro_segments 里（理由见
 * regoracle_streams.c 的说明）。 */
int ro_enc_segment_count(void);
const RoSegment *ro_enc_segment_at(int index);
int ro_enc_segment_find(const char *name);

/* 按名字在两类段里查一次：解码段取段表那一项，编码段取编码表那一项；都没有时 NULL。 */
const RoSegment *ro_segment_lookup(const char *name);

/* 按段的图样与段内帧号写一帧 NV12 到 Dst（亮度在前、色度紧随其后，行距取段的配置）。
 * Size 是缓冲的字节数，不够时写原因并返回 1。实现在 regoracle_streams.c：图样函数只能
 * 在不含 MPP 头的翻译单元里调用。 */
int ro_enc_fill_frame(const RoSegment *seg, int frame, void *dst, size_t size, char *why,
                      size_t cap);

/* 由段配置与段内帧号生成这一帧要送进 MPP 的 QP 图区域，写在 Out 里（最多 Max 项）。
 * 返回区域数；不开 ROI 的段、帧号越界、Out 装不下或段配置不全时返回 -1 并写原因。
 * 相对模式一个区域（矩形，取值 −6），绝对模式两个区域（先盖满全图的帧 QP，再段里登记的
 * 矩形；MPP 按加入的次序写，后加的盖住先加的，见 gen_vepu54x_roi）。实现在
 * regoracle_streams.c，驱动与自测共用。 */
int ro_enc_roi_regions(const RoEncSegment *enc, int frame, RoEncRoiRegion *out, int max,
                       char *why, size_t cap);

/* 编码配置的自测：更新位重算后的位置与一份配置的往返读写。不跑 MPP 的编码。 */
int ro_mpp_enc_selftest(RoTestReport *report);

int rofake_dev_selftest(RoTestReport *report);

/* 编码作业回填的两个取值：码流长度（状态段的 0x4000）与统计字。缺省 256 与 0。
 * 只供 -mpp-dump -enc 的核对开关用（把回填值换成别的取值，核对它是否进写表），
 * 正式运行不调。 */
void ro_dev_enc_fill_override(uint32_t bs_len, uint32_t stat);

/* 编码作业回填的 QP 和（状态段的 0x400C）的偏差：缺省 0，回填时加上这个数。
 * 只供 -mpp-dump -enc 的核对开关用，用来证明前一帧的 QP 和不进后一帧的写表；
 * 正式运行不调。开了 ROI 以后硬件的 QP 和是各块调整后 QP 的和，设备替身仍按
 * "块数 × 帧 QP" 算（见 docs/video/testing/reg-oracle/design.md 的"设备替身与捕获"一节）。 */
void ro_dev_enc_qpsum_bias(uint32_t bias);

/* ---- 比较器（regoracle_cmp.c） ------------------------------------------------------------------------------------- */

/* -ours：读 vdecprobe 的文本，对文件里出现、且在段表里的每一段运行 MPP，按比较口径
 * 逐帧逐寄存器比较。Selected 是要比较的段在 k_ro_segments 里的下标；ExplicitList 为 0
 * 时比较文件里出现的全部段。返回退出码（0、1、2、64）。
 *
 * File 非 NULL 时是带 -file 的一支：只比输入里与这个动态段同名的那一段，按 DUMPSTOP
 * 与 MPP 的截断点配对，H.264 与 HEVC 另核对帧标识；输入里别的段写 SKIP，段表不查。
 * Codec 是 RO_FILE_*，决定是否核对帧标识（h264、hevc 核对，vp9、av1 不核对）。 */
int ro_cmp_run(const char *dump_path, const int *selected, int selected_count, int explicit_list,
               const RoFileSegment *file, int codec, int verbose);

/* 比较器的自测：合成的 -dump 文本与合成的捕获，不跑 MPP 的解码。 */
int ro_cmp_selftest(RoTestReport *report);

#endif /* REGORACLE_H */
