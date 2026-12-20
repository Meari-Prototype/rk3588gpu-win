/* 比较器：读 vdecprobe -dump 或 vencprobe -dump -regs 的文本，对文件里出现且在段表里的
 * 每一段运行 MPP，按六类布局（RO_CMP_LAYOUT）逐帧逐寄存器比较，写出每处差异、每段汇总与末行
 * RESULT。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-ORCL
 *
 * 本翻译单元只包含本项目的头与 driver/video_wtab.h（单元可写表与地址表），不含
 * MPP 的语法头。MPP 一侧的值来自设备替身在 CMD_SEND 时的捕获，两边之间只传字节
 * 偏移与 32 位取值，所以这里不需要 MPP 的任何类型。
 *
 * 编码段的合成输入取编码探针的数据头（vencprobe_dump_data.h）：那里的写表与探针
 * -dump -regs 的逐条行出自同一份写表，自测因此不必再写一份条目。
 *
 * 比较口径见 docs/video/testing/reg-oracle/design.md 的"比较口径"一节；输出行形与退出码见 docs/video/testing/reg-oracle/reference.md。 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../driver/video_wtab.h"

#include "regoracle.h"
#include "regoracle_known.h"
#include "regoracle_layout.h"
#include "regoracle_tables.h"
#include "../vencprobe/vencprobe_dump_data.h"

/* 一帧的条目上限：单元 1 每帧 164 条、单元 2 218 条；单元 3 的编码写表每帧 1,341 条
 * （H.264）或 1,419 条（HEVC），取 2,048 与设备的条目上限相同。 */
#define RO_CMP_MAX_ENTRIES 2048

/* 写表条目的 flags bit0：这个值是 IOVA（地址寄存器）而不是寄存器取值。编码探针的条数行
 * 的 addresses 就是这个位在这个帧的逐条行里置起的条数。 */
#define RO_CMP_FLAG_IOVA 0x0001u

/* -seg 的段数上限：段表 20 段，留出余量。作业数与图像数不设上限，按实际数分配：
 * 清单里 300 帧的码流与它起的 300 个作业都要装下。 */
#define RO_CMP_MAX_SEGS 256

/* 一个寄存器的六类归属（互斥；都不属于时不参与比较）。 */
#define RO_CMP_EQUAL       0
#define RO_CMP_ABSENT_ZERO 1
#define RO_CMP_ADDR_OK     2
#define RO_CMP_KNOWN       3
#define RO_CMP_UNKNOWN     4
#define RO_CMP_LAYOUT      5

/* 一次比较对象的三种类别：非地址寄存器、地址寄存器（只比有没有写），以及地址字里的
 * 标志位。已知差异表的项按自己的标志只适用于其中一类。 */
#define RO_CMP_CAT_VALUE    0
#define RO_CMP_CAT_ADDR     1
#define RO_CMP_CAT_ADDRFLAG 2

/* 地址字内标志位：同一个地址寄存器里的低位是标志，比较时按掩码当值比。
 * 单元 4 的 VP8 地址表里 0x220（寄存器 136）与 0x224（137）的 bit0 是黄金帧与替代帧
 * 的符号偏置，0x254（149）的 bit0、bit1 是分段使能与段图更新，这几位跟地址写在同一
 * 个字里（`driver/video_wtab.h` 的单元 4 地址表注释）。MPEG 系的 0x220 是整字地址
 * 寄存器，不在表里。 */
typedef struct RoCmpAddrFlag {
    int      Unit;
    int      Format;
    uint32_t Offset;
    uint32_t Mask;
} RoCmpAddrFlag;

static const RoCmpAddrFlag k_ro_addr_flags[] = {
    { 4, 0x20Au, 0x220u, 0x1u }, /* RKG_VID_SUB_FMT_VP8 */
    { 4, 0x20Au, 0x224u, 0x1u },
    { 4, 0x20Au, 0x254u, 0x3u },
};

/* -dump 的一个写表条目。Flags 只供核对，不参与分类。 */
typedef struct RoDumpEntry {
    uint32_t Offset;
    uint32_t Value;
    uint32_t Flags;
} RoDumpEntry;

/* -dump 的一块：DUMPMAP 的一行（块名、假地址与字节数）。 */
typedef struct RoDumpBlock {
    char     Name[48];
    uint64_t Gpu;
    uint64_t Size;
} RoDumpBlock;

/* -dump 的一张表：DUMPMEM 的表头一行与它后面的十六进制行。
 *
 * Bytes 与 Crc 是表头写的值；DataLen 与 Data 是十六进制行里的字节。HasHeader 非 0
 * 时表头行读到过。HexBad 非 0 时十六进制行不连续或有非法字符，BadWhy 写原因。 */
typedef struct RoDumpTable {
    char      Name[48];
    uint32_t  Reg;
    uint32_t  Off;
    uint32_t  Bytes;
    uint32_t  Crc;
    uint32_t  DataLen;
    uint8_t  *Data;
    int       HasHeader;
    int       HexBad;
    char      BadWhy[128];
} RoDumpTable;

/* HEVC 的一个候选短期参考集（H.265 7.4.8 的 NumNegativePics、NumPositivePics 与每项的
 * DeltaPoc、UsedByCurrPic）。项数上限 16：一个集合的项数不超过 DPB 的 16 项。 */
#define RO_RPS_MAX_PICS 16u

typedef struct RoRpsSet {
    uint32_t NumNeg;
    uint32_t NumPos;
    int32_t  DeltaS0[RO_RPS_MAX_PICS];
    int32_t  DeltaS1[RO_RPS_MAX_PICS];
    uint8_t  UsedS0[RO_RPS_MAX_PICS];
    uint8_t  UsedS1[RO_RPS_MAX_PICS];
} RoRpsSet;

/* -scan -regs -mem 的一行 DUMPRPS：探针片头解析器读出的帧间预测语法（7.4.8）与它按 SPS
 * 原集合推出的本帧候选集合。Used 与 UseDelta 按 j = 0..NumDelta 存。 */
typedef struct RoDumpRps {
    uint32_t StRpsIdx;
    uint32_t RefRpsIdx;
    int32_t  DeltaRps;
    uint32_t NumDelta;
    uint8_t  Used[RO_RPS_MAX_PICS];
    uint8_t  UseDelta[RO_RPS_MAX_PICS];
    RoRpsSet Set;
} RoDumpRps;

/* -dump 的一帧：写表条目，以及 entries= 与 addresses= 两行写下的条数。 */
typedef struct RoDumpFrame {
    int          Label;           /* -dump 里的帧号（含不提交的项） */
    int          NotSubmitted;    /* 1 = 这一帧写了 not submitted */
    int          StatedEntries;   /* entries= 的数；没有这行时为 -1 */
    int          StatedAddresses; /* addresses= 的数；没有这行时为 -1 */
    int          EncCount;        /* 1 = 条数行是编码探针的 `entries <n> addresses <m>`（没有等号） */
    int          Count;           /* 读到的写表条目数 */
    int          Cap;             /* Entries 的容量 */
    RoDumpEntry *Entries;
    int          TableCount;      /* 这一帧的 DUMPMEM 表数 */
    int          TableCap;
    RoDumpTable *Tables;
    int          HasRps;          /* 1 = 这一帧有一行 DUMPRPS */
    RoDumpRps    Rps;
    int          HasEr;           /* 1 = 帧头行写出了 error_resilient */
    int          ErrorResilient;  /* 帧头 error_resilient_mode 的取值 */
} RoDumpFrame;

typedef struct RoDumpSeg {
    char         Name[80];
    int          Count;
    int          Cap;
    RoDumpFrame *Frames;
    int          BlockCount;      /* 这一段的 DUMPMAP 块数 */
    int          BlockCap;
    RoDumpBlock *Blocks;
    int          TableSeen;       /* 1 = 这一段已经出现过 DUMPMEM 表 */
    int          MapAfterTable;   /* 1 = 块图写在这一段的第一张表之后 */
    int          HasStop;         /* 1 = 这一段有一行 DUMPSTOP */
    int          StopAt;          /* 停写点：已经写表的帧数 */
    char         StopWhy[192];    /* DUMPSTOP 行写的原因（英文） */
} RoDumpSeg;

typedef struct RoDumpDoc {
    int        Count;
    int        Cap;
    RoDumpSeg *Segs;
    int        MapCount;          /* 文件里 DUMPMAP 行的总数 */
} RoDumpDoc;

/* 一幅图像：-dump 里的图像号与这一幅有没有写表。只有要点行、不起作业的图像也在
 * 其中，供"作业数等于图像数"这一种对齐计数。 */
typedef struct RoCmpPicture {
    int Label;
    int HasTable;
} RoCmpPicture;

/* 一次比较的单位：一对写表帧与 MPP 作业。Frame 为 NULL 时我方没有这张写表，MPP 的
 * 这个作业写一行 MPPONLY、不比较。 */
typedef struct RoCmpPair {
    const RoDumpFrame *Frame;
    int                JobIndex;
    int                Label;
} RoCmpPair;

/* 动态段（-ours … -file）比较时 MPP 一侧的读数。Stopped 为 1 时 AtJob 是 MPP 的截断
 * 点（decode 报错之前已经捕获的作业数），Why 是那一次调用的原因；StepCheck 为 1 时
 * 逐对核对帧标识（0x104 与 0x108 的或值，H.264 与 HEVC），每一对我方都有两个不同的 POC
 * 时整段跳过核对并写一行 STEPNA。内置段传 NULL：不读 DUMPSTOP，也不核对帧标识，读数与
 * 不带 -file 时逐字节相同。 */
typedef struct RoCmpDynamic {
    int  Stopped;
    int  AtJob;
    char Why[192];
    int  StepCheck;
} RoCmpDynamic;

/* 一段（或全部段之和）的统计；Compared 等于后六项之和，MppOnly 不在其中。内存表的
 * 四项另计：MemTables 等于 MemEqual、MemKnown 与 MemUnknown 之和。地址偏移的四项
 * 另计：AddroffOk 等于其余三项之和。 */
typedef struct RoCmpStats {
    int       Frames;
    int       MppOnly;
    long long Compared;
    long long Equal;
    long long AbsentZero;
    long long AddrOk;
    long long Known;
    long long Layout;
    long long Unknown;
    long long MemTables;
    long long MemEqual;
    long long MemKnown;
    long long MemUnknown;
    long long AddroffOk;
    long long AddroffKnown;
    long long AddroffLayout;
    long long AddroffUnknown;
} RoCmpStats;

/* 一个寄存器的判定：类别，以及放通它的已知差异与布局两组标识（多项以 + 连接）。 */
typedef struct RoCmpJudge {
    int  Class;
    char Known[192];
    char Layout[192];
} RoCmpJudge;

/* 比较器写 SEG 以外的行（DIFF、MPPONLY、SKIP）的去处：正式运行写标准输出，自测写进
 * 缓冲区。为 NULL 时不写。 */
typedef struct RoCmpSink {
    FILE  *Out;
    char  *Buffer;
    size_t Cap;
    size_t Len;
} RoCmpSink;

static void ro_cmp_why(char *why, size_t cap, const char *fmt, ...);

static void ro_cmp_why(char *why, size_t cap, const char *fmt, ...)
{
    va_list args;

    if (!why || cap == 0)
        return;
    va_start(args, fmt);
    vsnprintf(why, cap, fmt, args);
    va_end(args);
}

/* ---- 读入 -dump 的文本 -------------------------------------------------------------------------------------------- */

/* 读十进制整数；没有数字时返回 0。 */
static int ro_cmp_dec(const char **p, uint32_t *value)
{
    uint32_t v = 0;
    int digits = 0;

    while (**p >= '0' && **p <= '9') {
        v = v * 10u + (uint32_t)(**p - '0');
        (*p)++;
        digits++;
    }
    if (!digits)
        return 0;
    *value = v;
    return 1;
}

/* 读十六进制整数（0x 前缀由调用方跳过）；没有数字时返回 0。 */
static int ro_cmp_hex(const char **p, uint32_t *value)
{
    uint32_t v = 0;
    int digits = 0;

    for (;;) {
        uint32_t d;
        char c = **p;

        if (c >= '0' && c <= '9')
            d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            d = (uint32_t)(c - 'A' + 10);
        else
            break;
        v = (v << 4) | d;
        (*p)++;
        digits++;
    }
    if (!digits)
        return 0;
    *value = v;
    return 1;
}

static RoDumpSeg *ro_dump_seg_get(RoDumpDoc *doc, const char *name, char *why, size_t cap)
{
    RoDumpSeg *grown;
    RoDumpSeg *seg;
    int i;

    for (i = 0; i < doc->Count; i++) {
        if (strcmp(doc->Segs[i].Name, name) == 0)
            return &doc->Segs[i];
    }

    if (doc->Count >= RO_CMP_MAX_SEGS) {
        ro_cmp_why(why, cap, "the dump names more than %d segments", RO_CMP_MAX_SEGS);
        return NULL;
    }
    if (doc->Count == doc->Cap) {
        int new_cap = doc->Cap ? doc->Cap * 2 : 8;

        grown = (RoDumpSeg *)realloc(doc->Segs, (size_t)new_cap * sizeof(*grown));
        if (!grown) {
            ro_cmp_why(why, cap, "out of memory for %d dump segments", new_cap);
            return NULL;
        }
        doc->Segs = grown;
        doc->Cap = new_cap;
    }

    seg = &doc->Segs[doc->Count++];
    memset(seg, 0, sizeof(*seg));
    snprintf(seg->Name, sizeof(seg->Name), "%s", name);
    return seg;
}

static RoDumpFrame *ro_dump_frame_get(RoDumpDoc *doc, const char *name, uint32_t label,
                                      char *why, size_t cap)
{
    RoDumpSeg *seg;
    RoDumpFrame *grown;
    RoDumpFrame *frame;
    int i;

    seg = ro_dump_seg_get(doc, name, why, cap);
    if (!seg)
        return NULL;

    for (i = 0; i < seg->Count; i++) {
        if (seg->Frames[i].Label == (int)label)
            return &seg->Frames[i];
    }

    if (seg->Count == seg->Cap) {
        int new_cap = seg->Cap ? seg->Cap * 2 : 16;

        grown = (RoDumpFrame *)realloc(seg->Frames, (size_t)new_cap * sizeof(*grown));
        if (!grown) {
            ro_cmp_why(why, cap, "out of memory for %d dump frames of %s", new_cap, name);
            return NULL;
        }
        seg->Frames = grown;
        seg->Cap = new_cap;
    }

    frame = &seg->Frames[seg->Count++];
    memset(frame, 0, sizeof(*frame));
    frame->Label = (int)label;
    frame->StatedEntries = -1;
    frame->StatedAddresses = -1;
    return frame;
}

static int ro_dump_add_entry(RoDumpFrame *frame, uint32_t offset, uint32_t flags, uint32_t value,
                             char *why, size_t cap)
{
    RoDumpEntry *grown;

    if (frame->Count >= RO_CMP_MAX_ENTRIES) {
        ro_cmp_why(why, cap, "frame %d has more than %d entries", frame->Label, RO_CMP_MAX_ENTRIES);
        return 0;
    }
    if (frame->Count == frame->Cap) {
        int new_cap = frame->Cap ? frame->Cap * 2 : 32;

        grown = (RoDumpEntry *)realloc(frame->Entries, (size_t)new_cap * sizeof(*grown));
        if (!grown) {
            ro_cmp_why(why, cap, "out of memory for %d entries of frame %d", new_cap, frame->Label);
            return 0;
        }
        frame->Entries = grown;
        frame->Cap = new_cap;
    }

    frame->Entries[frame->Count].Offset = offset;
    frame->Entries[frame->Count].Value = value;
    frame->Entries[frame->Count].Flags = flags;
    frame->Count++;
    return 1;
}

/* 一段的一块：DUMPMAP 的一行。 */
static RoDumpBlock *ro_dump_block_get(RoDumpSeg *seg, char *why, size_t cap)
{
    RoDumpBlock *grown;
    RoDumpBlock *block;

    if (seg->BlockCount == seg->BlockCap) {
        int new_cap = seg->BlockCap ? seg->BlockCap * 2 : 8;

        grown = (RoDumpBlock *)realloc(seg->Blocks, (size_t)new_cap * sizeof(*grown));
        if (!grown) {
            ro_cmp_why(why, cap, "out of memory for %d dump blocks of %s", new_cap, seg->Name);
            return NULL;
        }
        seg->Blocks = grown;
        seg->BlockCap = new_cap;
    }

    block = &seg->Blocks[seg->BlockCount++];
    memset(block, 0, sizeof(*block));
    return block;
}

/* 一帧的一张表：按表名找，没有时新建。 */
static RoDumpTable *ro_dump_table_get(RoDumpFrame *frame, const char *name, char *why, size_t cap)
{
    RoDumpTable *grown;
    RoDumpTable *table;
    int i;

    for (i = 0; i < frame->TableCount; i++) {
        if (strcmp(frame->Tables[i].Name, name) == 0)
            return &frame->Tables[i];
    }

    if (frame->TableCount == frame->TableCap) {
        int new_cap = frame->TableCap ? frame->TableCap * 2 : 8;

        grown = (RoDumpTable *)realloc(frame->Tables, (size_t)new_cap * sizeof(*grown));
        if (!grown) {
            ro_cmp_why(why, cap, "out of memory for %d dump tables of frame %d", new_cap,
                       frame->Label);
            return NULL;
        }
        frame->Tables = grown;
        frame->TableCap = new_cap;
    }

    table = &frame->Tables[frame->TableCount++];
    memset(table, 0, sizeof(*table));
    snprintf(table->Name, sizeof(table->Name), "%s", name);
    return table;
}

/* 一个十六进制数字的值；不是十六进制数字时返回 -1。 */
static int ro_cmp_hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* 读一行 DUMPMAP：块名、假地址与字节数。
 *
 * 行形：DUMPMAP <段>: block <名> gpu=0x<基址> size=<字节>。行形认得而内容解析不出来
 * 时按读入错误返回 0。 */
static int ro_dump_parse_map(const char *text, RoDumpDoc *doc, char *why, size_t cap)
{
    char name[80];
    char block[48];
    const char *p = text + 8;
    const char *colon = strchr(p, ':');
    const char *space;
    const char *q;
    size_t len;
    uint32_t gpu;
    uint32_t size;
    RoDumpSeg *seg;
    RoDumpBlock *entry;

    if (!colon) {
        ro_cmp_why(why, cap, "dump map line without a segment name: %.160s", text);
        return 0;
    }
    len = (size_t)(colon - p);
    if (len == 0 || len >= sizeof(name)) {
        ro_cmp_why(why, cap, "dump map line with an unusable segment name: %.160s", text);
        return 0;
    }
    memcpy(name, p, len);
    name[len] = '\0';

    p = colon + 1;
    while (*p == ' ')
        p++;
    if (strncmp(p, "block ", 6) != 0) {
        ro_cmp_why(why, cap, "dump map line without a block: %.160s", text);
        return 0;
    }
    p += 6;
    space = strchr(p, ' ');
    if (!space) {
        ro_cmp_why(why, cap, "dump map line without a block name: %.160s", text);
        return 0;
    }
    len = (size_t)(space - p);
    if (len == 0 || len >= sizeof(block)) {
        ro_cmp_why(why, cap, "dump map line with an unusable block name: %.160s", text);
        return 0;
    }
    memcpy(block, p, len);
    block[len] = '\0';

    q = space + 1;
    if (strncmp(q, "gpu=0x", 6) != 0) {
        ro_cmp_why(why, cap, "dump map line without a gpu address: %.160s", text);
        return 0;
    }
    q += 6;
    if (!ro_cmp_hex(&q, &gpu)) {
        ro_cmp_why(why, cap, "dump map line without a gpu address: %.160s", text);
        return 0;
    }
    if (strncmp(q, " size=", 6) != 0) {
        ro_cmp_why(why, cap, "dump map line without a size: %.160s", text);
        return 0;
    }
    q += 6;
    if (!ro_cmp_dec(&q, &size)) {
        ro_cmp_why(why, cap, "dump map line without a size: %.160s", text);
        return 0;
    }

    seg = ro_dump_seg_get(doc, name, why, cap);
    if (!seg)
        return 0;
    /* 块图要写在这一段的第一张表之前：晚到的块图记下来，比的时候整段记工具错误。 */
    if (seg->TableSeen)
        seg->MapAfterTable = 1;
    entry = ro_dump_block_get(seg, why, cap);
    if (!entry)
        return 0;
    snprintf(entry->Name, sizeof(entry->Name), "%s", block);
    entry->Gpu = (uint64_t)gpu;
    entry->Size = (uint64_t)size;
    doc->MapCount++;
    return 1;
}

/* 读一行 DUMPMEM：表头一行（table <名> reg=… off=… bytes=… crc=…）或十六进制行
 * （table <名> +0x<起点> <十六进制>）。
 *
 * 十六进制行的起点必须接在前面的字节之后；不接时记下原因，整段在比的时候记工具
 * 错误。行形认得而内容解析不出来时按读入错误返回 0。 */
static int ro_dump_parse_mem(const char *text, RoDumpDoc *doc, char *why, size_t cap)
{
    char name[80];
    char table[48];
    const char *p = text + 8;
    const char *space;
    const char *q;
    size_t len;
    uint32_t label;
    RoDumpSeg *seg;
    RoDumpFrame *frame;
    RoDumpTable *entry;

    space = strchr(p, ' ');
    if (!space) {
        ro_cmp_why(why, cap, "dump mem line without a segment name: %.160s", text);
        return 0;
    }
    len = (size_t)(space - p);
    if (len == 0 || len >= sizeof(name)) {
        ro_cmp_why(why, cap, "dump mem line with an unusable segment name: %.160s", text);
        return 0;
    }
    memcpy(name, p, len);
    name[len] = '\0';

    p = space + 1;
    if (strncmp(p, "frame ", 6) != 0) {
        ro_cmp_why(why, cap, "dump mem line without a frame number: %.160s", text);
        return 0;
    }
    p += 6;
    if (!ro_cmp_dec(&p, &label) || *p != ':') {
        ro_cmp_why(why, cap, "dump mem line without a frame number: %.160s", text);
        return 0;
    }
    p++;
    while (*p == ' ')
        p++;
    if (strncmp(p, "table ", 6) != 0) {
        ro_cmp_why(why, cap, "dump mem line without a table: %.160s", text);
        return 0;
    }
    p += 6;
    space = strchr(p, ' ');
    if (!space) {
        ro_cmp_why(why, cap, "dump mem line without a table name: %.160s", text);
        return 0;
    }
    len = (size_t)(space - p);
    if (len == 0 || len >= sizeof(table)) {
        ro_cmp_why(why, cap, "dump mem line with an unusable table name: %.160s", text);
        return 0;
    }
    memcpy(table, p, len);
    table[len] = '\0';
    q = space + 1;

    seg = ro_dump_seg_get(doc, name, why, cap);
    if (!seg)
        return 0;
    frame = ro_dump_frame_get(doc, name, label, why, cap);
    if (!frame)
        return 0;

    if (strncmp(q, "reg=0x", 6) == 0) {
        uint32_t reg;
        uint32_t off;
        uint32_t bytes;
        uint32_t crc;

        q += 6;
        if (!ro_cmp_hex(&q, &reg) || strncmp(q, " off=0x", 7) != 0) {
            ro_cmp_why(why, cap, "dump mem header line without a register: %.160s", text);
            return 0;
        }
        q += 7;
        if (!ro_cmp_hex(&q, &off) || strncmp(q, " bytes=", 7) != 0) {
            ro_cmp_why(why, cap, "dump mem header line without a size: %.160s", text);
            return 0;
        }
        q += 7;
        if (!ro_cmp_dec(&q, &bytes) || strncmp(q, " crc=0x", 7) != 0) {
            ro_cmp_why(why, cap, "dump mem header line without a crc: %.160s", text);
            return 0;
        }
        q += 7;
        if (!ro_cmp_hex(&q, &crc)) {
            ro_cmp_why(why, cap, "dump mem header line without a crc: %.160s", text);
            return 0;
        }
        entry = ro_dump_table_get(frame, table, why, cap);
        if (!entry)
            return 0;
        if (entry->HasHeader) {
            ro_cmp_why(why, cap, "dump mem header line twice for table %s in frame %d", table,
                       frame->Label);
            return 0;
        }
        entry->HasHeader = 1;
        entry->Reg = reg;
        entry->Off = off;
        entry->Bytes = bytes;
        entry->Crc = crc;
        seg->TableSeen = 1;
        return 1;
    }

    if (strncmp(q, "+0x", 3) == 0) {
        uint8_t bytes[128];
        uint32_t start;
        size_t hexlen;
        size_t count;
        size_t i;

        q += 3;
        if (!ro_cmp_hex(&q, &start) || *q != ' ') {
            ro_cmp_why(why, cap, "dump mem hex line without an offset: %.160s", text);
            return 0;
        }
        q++;
        hexlen = strlen(q);
        count = hexlen / 2u;
        if (count > sizeof(bytes))
            count = sizeof(bytes);

        entry = ro_dump_table_get(frame, table, why, cap);
        if (!entry)
            return 0;
        if (!entry->HasHeader) {
            ro_cmp_why(why, cap, "dump mem hex line before the header of table %s in frame %d",
                       table, frame->Label);
            return 0;
        }
        if (hexlen == 0u || (hexlen % 2u) != 0u) {
            if (!entry->HexBad) {
                entry->HexBad = 1;
                snprintf(entry->BadWhy, sizeof(entry->BadWhy),
                         "the hex line at +0x%X has %u digits", (unsigned)start,
                         (unsigned)hexlen);
            }
            return 1;
        }
        for (i = 0; i < count; i++) {
            int hi = ro_cmp_hex_digit(q[i * 2u]);
            int lo = ro_cmp_hex_digit(q[i * 2u + 1u]);

            if (hi < 0 || lo < 0) {
                if (!entry->HexBad) {
                    entry->HexBad = 1;
                    snprintf(entry->BadWhy, sizeof(entry->BadWhy),
                             "the hex line at +0x%X has a character that is not a hexadecimal digit",
                             (unsigned)start);
                }
                return 1;
            }
            bytes[i] = (uint8_t)((hi << 4) | lo);
        }
        if (start != entry->DataLen) {
            if (!entry->HexBad) {
                entry->HexBad = 1;
                snprintf(entry->BadWhy, sizeof(entry->BadWhy),
                         "the hex lines are not contiguous: +0x%X follows %u bytes", (unsigned)start,
                         (unsigned)entry->DataLen);
            }
            return 1;
        }
        {
            uint8_t *grown =
                (uint8_t *)realloc(entry->Data, (size_t)entry->DataLen + count);

            if (!grown) {
                ro_cmp_why(why, cap, "out of memory for %u bytes of table %s in frame %d",
                           (unsigned)(entry->DataLen + count), table, frame->Label);
                return 0;
            }
            entry->Data = grown;
            memcpy(entry->Data + entry->DataLen, bytes, count);
            entry->DataLen += (uint32_t)count;
        }
        return 1;
    }

    ro_cmp_why(why, cap, "dump mem line with an unexpected shape: %.160s", text);
    return 0;
}

/* 读一行 DUMPSTOP：我方停写的位置与原因。
 *
 * 行形：DUMPSTOP <段> at <r>: <原因>，r 是已经写表的帧数（`entries=` 行的条数）。行形
 * 认得而内容解析不出来、或同一段出现两行 DUMPSTOP 时按读入错误返回 0：停写点不止一个
 * 时不知道该按哪一个配对。r 大于该段的写表帧数在 ro_dump_parse 的收尾核对里判，那时
 * 这一段的行都读完了。 */
static int ro_dump_parse_stop(const char *text, RoDumpDoc *doc, char *why, size_t cap)
{
    char name[80];
    const char *p = text + 9;
    const char *space;
    size_t len;
    uint32_t at;
    RoDumpSeg *seg;

    space = strchr(p, ' ');
    if (!space) {
        ro_cmp_why(why, cap, "dump stop line without a segment name: %.160s", text);
        return 0;
    }
    len = (size_t)(space - p);
    if (len == 0 || len >= sizeof(name)) {
        ro_cmp_why(why, cap, "dump stop line with an unusable segment name: %.160s", text);
        return 0;
    }
    memcpy(name, p, len);
    name[len] = '\0';

    p = space;
    if (strncmp(p, " at ", 4) != 0) {
        ro_cmp_why(why, cap, "dump stop line without a cut point: %.160s", text);
        return 0;
    }
    p += 4;
    if (!ro_cmp_dec(&p, &at) || *p != ':') {
        ro_cmp_why(why, cap, "dump stop line without a decimal cut point: %.160s", text);
        return 0;
    }
    p++;
    while (*p == ' ')
        p++;

    seg = ro_dump_seg_get(doc, name, why, cap);
    if (!seg)
        return 0;
    if (seg->HasStop) {
        ro_cmp_why(why, cap, "dump stop line twice for segment %s", name);
        return 0;
    }
    seg->HasStop = 1;
    seg->StopAt = (int)at;
    snprintf(seg->StopWhy, sizeof(seg->StopWhy), "%s", p);
    return 1;
}

/* 读带可选负号的十进制整数，至多 6 位数字（集合项与 deltaRps 的绝对值不超过 2^16）。
 * 没有数字或位数过多时返回 0。 */
static int ro_cmp_sdec(const char **p, int32_t *value)
{
    const char *q = *p;
    int32_t v = 0;
    int neg = 0;
    int digits = 0;

    if (*q == '-') {
        neg = 1;
        q++;
    }
    while (*q >= '0' && *q <= '9') {
        if (++digits > 6)
            return 0;
        v = v * 10 + (int32_t)(*q - '0');
        q++;
    }
    if (!digits)
        return 0;
    *value = neg ? -v : v;
    *p = q;
    return 1;
}

/* 读一串 0/1 标志，到空格或行尾为止。多于 RO_RPS_MAX_PICS 个、为空或有别的字符时返回 0。 */
static int ro_rps_parse_flags(const char **p, uint8_t *flags, uint32_t *count)
{
    uint32_t n = 0;

    while (**p == '0' || **p == '1') {
        if (n >= RO_RPS_MAX_PICS)
            return 0;
        flags[n++] = (uint8_t)(**p - '0');
        (*p)++;
    }
    if (n == 0 || (**p != ' ' && **p != '\0'))
        return 0;
    *count = n;
    return 1;
}

/* 读一组集合项：<DeltaPoc>:<0|1>，逗号分隔，空集写 -；到空格或行尾为止。项数多于
 * RO_RPS_MAX_PICS 或行形不符时返回 0。 */
static int ro_rps_parse_items(const char **p, int32_t *delta, uint8_t *used, uint32_t *count)
{
    uint32_t n = 0;

    if ((*p)[0] == '-' && ((*p)[1] == ' ' || (*p)[1] == '\0')) {
        (*p)++;
        *count = 0;
        return 1;
    }
    for (;;) {
        int32_t d;

        if (n >= RO_RPS_MAX_PICS || !ro_cmp_sdec(p, &d) || **p != ':')
            return 0;
        (*p)++;
        if (**p != '0' && **p != '1')
            return 0;
        delta[n] = d;
        used[n] = (uint8_t)(**p - '0');
        n++;
        (*p)++;
        if (**p != ',')
            break;
        (*p)++;
    }
    if (**p != ' ' && **p != '\0')
        return 0;
    *count = n;
    return 1;
}

/* 读一行 DUMPRPS（行形见 docs/video/testing/reg-oracle/reference.md 的"-scan -regs -mem 的帧间预测行"）。
 *
 * 帧必须已由这一段的 DUMP 行建立：这一行只给已有的帧补数据，不新建帧，否则帧号会与写表帧
 * 对不上而不报。行形不符、字段越界（ref_rps_idx 不小于 64 或不小于 st_rps_idx、num_delta
 * 大于 15、两串标志的长度不等于 num_delta + 1、两组集合合计多于 16 项、deltaRps 为 0 或
 * 绝对值大于 2^15）或同一帧出现两行时按读入错误返回 0，原因写那一行或段名与帧号。 */
static int ro_dump_parse_rps(const char *text, RoDumpDoc *doc, char *why, size_t cap)
{
    char name[80];
    const char *p = text + 8;
    const char *space;
    size_t len;
    uint32_t label;
    uint32_t used_count = 0;
    uint32_t use_delta_count = 0;
    RoDumpRps rps;
    RoDumpFrame *frame = NULL;
    int i;

    memset(&rps, 0, sizeof(rps));
    space = strchr(p, ' ');
    if (!space || space == p || (size_t)(space - p) >= sizeof(name)) {
        ro_cmp_why(why, cap, "dump rps line without a usable segment name: %.200s", text);
        return 0;
    }
    len = (size_t)(space - p);
    memcpy(name, p, len);
    name[len] = '\0';
    p = space;
    if (strncmp(p, " frame ", 7) != 0) {
        ro_cmp_why(why, cap, "dump rps line without a frame number: %.200s", text);
        return 0;
    }
    p += 7;
    if (!ro_cmp_dec(&p, &label) || strncmp(p, ": st_rps_idx=", 13) != 0) {
        ro_cmp_why(why, cap, "dump rps line without st_rps_idx: %.200s", text);
        return 0;
    }
    p += 13;
    if (!ro_cmp_dec(&p, &rps.StRpsIdx) || strncmp(p, " ref_rps_idx=", 13) != 0) {
        ro_cmp_why(why, cap, "dump rps line without ref_rps_idx: %.200s", text);
        return 0;
    }
    p += 13;
    if (!ro_cmp_dec(&p, &rps.RefRpsIdx) || strncmp(p, " delta_rps=", 11) != 0) {
        ro_cmp_why(why, cap, "dump rps line without delta_rps: %.200s", text);
        return 0;
    }
    p += 11;
    if (!ro_cmp_sdec(&p, &rps.DeltaRps) || strncmp(p, " num_delta=", 11) != 0) {
        ro_cmp_why(why, cap, "dump rps line without num_delta: %.200s", text);
        return 0;
    }
    p += 11;
    if (!ro_cmp_dec(&p, &rps.NumDelta) || strncmp(p, " used=", 6) != 0) {
        ro_cmp_why(why, cap, "dump rps line without used: %.200s", text);
        return 0;
    }
    p += 6;
    if (!ro_rps_parse_flags(&p, rps.Used, &used_count) || strncmp(p, " use_delta=", 11) != 0) {
        ro_cmp_why(why, cap, "dump rps line with unusable used flags: %.200s", text);
        return 0;
    }
    p += 11;
    if (!ro_rps_parse_flags(&p, rps.UseDelta, &use_delta_count) || strncmp(p, " s0=", 4) != 0) {
        ro_cmp_why(why, cap, "dump rps line with unusable use_delta flags: %.200s", text);
        return 0;
    }
    p += 4;
    if (!ro_rps_parse_items(&p, rps.Set.DeltaS0, rps.Set.UsedS0, &rps.Set.NumNeg) ||
        strncmp(p, " s1=", 4) != 0) {
        ro_cmp_why(why, cap, "dump rps line with an unusable s0: %.200s", text);
        return 0;
    }
    p += 4;
    if (!ro_rps_parse_items(&p, rps.Set.DeltaS1, rps.Set.UsedS1, &rps.Set.NumPos) || *p != '\0') {
        ro_cmp_why(why, cap, "dump rps line with an unusable s1: %.200s", text);
        return 0;
    }

    if (rps.RefRpsIdx >= 64u || rps.RefRpsIdx >= rps.StRpsIdx) {
        ro_cmp_why(why, cap, "dump rps line with ref_rps_idx=%u out of range (st_rps_idx=%u): %.200s",
                   (unsigned)rps.RefRpsIdx, (unsigned)rps.StRpsIdx, text);
        return 0;
    }
    if (rps.NumDelta > 15u) {
        ro_cmp_why(why, cap, "dump rps line with num_delta=%u above 15: %.200s",
                   (unsigned)rps.NumDelta, text);
        return 0;
    }
    if (used_count != rps.NumDelta + 1u || use_delta_count != rps.NumDelta + 1u) {
        ro_cmp_why(why, cap,
                   "dump rps line with %u used and %u use_delta flags, num_delta=%u needs %u: %.200s",
                   (unsigned)used_count, (unsigned)use_delta_count, (unsigned)rps.NumDelta,
                   (unsigned)(rps.NumDelta + 1u), text);
        return 0;
    }
    if (rps.Set.NumNeg + rps.Set.NumPos > RO_RPS_MAX_PICS) {
        ro_cmp_why(why, cap, "dump rps line with %u set items, at most %u: %.200s",
                   (unsigned)(rps.Set.NumNeg + rps.Set.NumPos), (unsigned)RO_RPS_MAX_PICS, text);
        return 0;
    }
    if (rps.DeltaRps == 0 || rps.DeltaRps > 32768 || rps.DeltaRps < -32768) {
        ro_cmp_why(why, cap, "dump rps line with delta_rps=%d out of range: %.200s",
                   (int)rps.DeltaRps, text);
        return 0;
    }

    for (i = 0; i < doc->Count && !frame; i++) {
        RoDumpSeg *seg = &doc->Segs[i];
        int f;

        if (strcmp(seg->Name, name) != 0)
            continue;
        for (f = 0; f < seg->Count; f++) {
            if (seg->Frames[f].Label == (int)label) {
                frame = &seg->Frames[f];
                break;
            }
        }
    }
    if (!frame) {
        ro_cmp_why(why, cap, "dump rps line for %s frame %u, which has no DUMP lines before it", name,
                   (unsigned)label);
        return 0;
    }
    if (frame->HasRps) {
        ro_cmp_why(why, cap, "dump rps line twice for %s frame %u", name, (unsigned)label);
        return 0;
    }
    frame->HasRps = 1;
    frame->Rps = rps;
    return 1;
}

/* 读 DUMP 帧头行里的 error_resilient=<0|1>（VP9 的 -dump 第 1 行，见
 * docs/video/testing/vdecprobe/reference.md 的"-dump 的 VP9 部分"）。这一行其余的字段不参与
 * 比较，因此只找这一个记号；没有这个记号的行（别的编码、别的 DUMP 行）原样跳过。同一帧
 * 写出两次 error_resilient 或取值不是 0/1 时按读入错误返回 0：取值不明时不能按容错放行。 */
static int ro_dump_parse_er(const char *p, RoDumpFrame *frame, char *why, size_t cap)
{
    const char *q = strstr(p, "error_resilient=");

    if (!q)
        return 1;
    q += 16;
    if ((*q != '0' && *q != '1') || (q[1] != '\0' && q[1] != ' ' && q[1] != ';')) {
        ro_cmp_why(why, cap, "dump frame %d has an unusable error_resilient field: %.160s",
                   frame->Label, p);
        return 0;
    }
    if (frame->HasEr) {
        ro_cmp_why(why, cap, "dump frame %d states error_resilient twice: %.160s", frame->Label, p);
        return 0;
    }
    frame->HasEr = 1;
    frame->ErrorResilient = *q == '1';
    return 1;
}

/* 读一行 DUMP。只认三种行：写表条目、entries= 与 addresses=、not submitted；
 * 其余 DUMP 行（DXVA 字段、量化表、片表）不参与比较，直接跳过。行形认得而内容
 * 解析不出来时按读入错误返回 0：静默跳过会让段对齐错位而不报。
 *
 * ` frame <k>:` 一出现就记下图像号，即使这一行只是要点行：不起作业的图像只有要点
 * 行、没有写表条目，按图像号对齐时要数到它们。 */
static int ro_dump_parse_line(const char *line, size_t len, RoDumpDoc *doc, char *why, size_t cap)
{
    char text[512];
    char name[80];
    const char *p;
    const char *space;
    size_t name_len;
    uint32_t label;
    RoDumpFrame *frame;

    /* DUMPRPS 行逐字段解析到行尾，截短后会被读成另一组取值：超长时按读入错误返回。 */
    if (len >= sizeof(text) && strncmp(line, "DUMPRPS ", 8) == 0) {
        ro_cmp_why(why, cap, "dump rps line longer than %u characters: %.160s",
                   (unsigned)(sizeof(text) - 1), line);
        return 0;
    }
    if (len >= sizeof(text))
        len = sizeof(text) - 1;
    memcpy(text, line, len);
    text[len] = '\0';

    if (strncmp(text, "DUMPRPS ", 8) == 0)
        return ro_dump_parse_rps(text, doc, why, cap);
    if (strncmp(text, "DUMPMAP ", 8) == 0)
        return ro_dump_parse_map(text, doc, why, cap);
    if (strncmp(text, "DUMPMEM ", 8) == 0)
        return ro_dump_parse_mem(text, doc, why, cap);
    if (strncmp(text, "DUMPSTOP ", 9) == 0)
        return ro_dump_parse_stop(text, doc, why, cap);
    if (strncmp(text, "DUMP ", 5) != 0)
        return 1;
    p = text + 5;
    space = strchr(p, ' ');
    if (!space)
        return 1;
    name_len = (size_t)(space - p);
    if (name_len == 0 || name_len >= sizeof(name)) {
        ro_cmp_why(why, cap, "dump line with an unusable segment name: %.160s", text);
        return 0;
    }
    memcpy(name, p, name_len);
    name[name_len] = '\0';

    if (strncmp(space, " frame ", 7) != 0)
        return 1;
    p = space + 7;
    if (!ro_cmp_dec(&p, &label) || *p != ':')
        return 1;
    p++;
    if (*p == ' ')
        p++;

    frame = ro_dump_frame_get(doc, name, label, why, cap);
    if (!frame)
        return 0;
    if (*p == '\0')
        return 1;
    if (!ro_dump_parse_er(p, frame, why, cap))
        return 0;

    if (strncmp(p, "entry ", 6) == 0) {
        uint32_t index;
        uint32_t offset;
        uint32_t flags;
        uint32_t value;

        p += 6;
        if (!ro_cmp_dec(&p, &index) || strncmp(p, " reg=0x", 7) != 0) {
            ro_cmp_why(why, cap, "dump entry line with an unexpected shape: %.160s", text);
            return 0;
        }
        p += 7;
        if (!ro_cmp_hex(&p, &offset) || strncmp(p, " flags=0x", 9) != 0) {
            ro_cmp_why(why, cap, "dump entry line without an offset: %.160s", text);
            return 0;
        }
        p += 9;
        if (!ro_cmp_hex(&p, &flags) || strncmp(p, " value=0x", 9) != 0) {
            ro_cmp_why(why, cap, "dump entry line without flags: %.160s", text);
            return 0;
        }
        p += 9;
        if (!ro_cmp_hex(&p, &value)) {
            ro_cmp_why(why, cap, "dump entry line without a value: %.160s", text);
            return 0;
        }
        (void)index;

        return ro_dump_add_entry(frame, offset, flags, value, why, cap);
    }

    if (strncmp(p, "entries=", 8) == 0) {
        uint32_t entries;
        uint32_t addresses;

        p += 8;
        if (!ro_cmp_dec(&p, &entries) || strncmp(p, " addresses=", 11) != 0) {
            ro_cmp_why(why, cap, "dump entries line with an unexpected shape: %.160s", text);
            return 0;
        }
        p += 11;
        if (!ro_cmp_dec(&p, &addresses)) {
            ro_cmp_why(why, cap, "dump entries line without the address count: %.160s", text);
            return 0;
        }
        frame->StatedEntries = (int)entries;
        frame->StatedAddresses = (int)addresses;
        return 1;
    }

    /* 编码探针的条数行没有等号：`entries <n> addresses <m>`。HEVC 的条数行尾另写两个
     * 读数（`, 0x3B4 0x001C0001, 0x3B8 0x00222D40`，语法寄存器与 SPS 的取值）：只核对
     * 行形，两个读数不参与比较，这两个寄存器本身按写表里的条目比。 */
    if (strncmp(p, "entries ", 8) == 0) {
        uint32_t entries;
        uint32_t addresses;
        uint32_t reading;

        p += 8;
        if (!ro_cmp_dec(&p, &entries) || strncmp(p, " addresses ", 11) != 0) {
            ro_cmp_why(why, cap, "dump entries line with an unexpected shape: %.160s", text);
            return 0;
        }
        p += 11;
        if (!ro_cmp_dec(&p, &addresses)) {
            ro_cmp_why(why, cap, "dump entries line without the address count: %.160s", text);
            return 0;
        }
        frame->StatedEntries = (int)entries;
        frame->StatedAddresses = (int)addresses;
        frame->EncCount = 1;
        if (*p == '\0')
            return 1;
        if (strncmp(p, ", 0x3B4 0x", 10) != 0)
            goto bad_tail;
        p += 10;
        if (!ro_cmp_hex(&p, &reading) || strncmp(p, ", 0x3B8 0x", 10) != 0)
            goto bad_tail;
        p += 10;
        if (!ro_cmp_hex(&p, &reading) || *p != '\0')
            goto bad_tail;
        return 1;
    bad_tail:
        ro_cmp_why(why, cap, "dump entries line with an unexpected tail: %.160s", text);
        return 0;
    }

    if (strstr(p, "not submitted") != NULL)
        frame->NotSubmitted = 1;
    return 1;
}

/* 读整份文本；不提交的帧不应有写表条目，出现时按读入错误返回 0。DUMPSTOP 的停写点
 * 不能超过这一段的写表帧数：超过说明输入的两处不一致，按读入错误返回 0，原因写两个数。 */
static int ro_dump_parse(const char *text, RoDumpDoc *doc, char *why, size_t cap)
{
    const char *p = text;
    int s;
    int f;

    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);

        if (len && p[len - 1] == '\r')
            len--;
        if (!ro_dump_parse_line(p, len, doc, why, cap))
            return 0;
        if (!eol)
            break;
        p = eol + 1;
    }

    for (s = 0; s < doc->Count; s++) {
        int written = 0;

        for (f = 0; f < doc->Segs[s].Count; f++) {
            const RoDumpFrame *frame = &doc->Segs[s].Frames[f];

            if (frame->NotSubmitted && frame->Count > 0) {
                ro_cmp_why(why, cap, "%s frame %d is not submitted but has %d entries",
                           doc->Segs[s].Name, frame->Label, frame->Count);
                return 0;
            }
            if (frame->Count > 0 && !frame->NotSubmitted)
                written++;
        }
        if (doc->Segs[s].HasStop && doc->Segs[s].StopAt > written) {
            ro_cmp_why(why, cap, "the dump stop of %s at %d is beyond its %d write-table frames",
                       doc->Segs[s].Name, doc->Segs[s].StopAt, written);
            return 0;
        }
    }
    return 1;
}

static void ro_dump_free(RoDumpDoc *doc)
{
    int s;
    int f;
    int t;

    for (s = 0; s < doc->Count; s++) {
        for (f = 0; f < doc->Segs[s].Count; f++) {
            for (t = 0; t < doc->Segs[s].Frames[f].TableCount; t++)
                free(doc->Segs[s].Frames[f].Tables[t].Data);
            free(doc->Segs[s].Frames[f].Tables);
            free(doc->Segs[s].Frames[f].Entries);
        }
        free(doc->Segs[s].Frames);
        free(doc->Segs[s].Blocks);
    }
    free(doc->Segs);
    memset(doc, 0, sizeof(*doc));
}

/* 读文件到内存；失败时 Why 写原因。 */
static int ro_cmp_read_file(const char *path, char **text, char *why, size_t cap)
{
    FILE *fp;
    long size;
    char *buffer;

    fp = fopen(path, "rb");
    if (!fp) {
        ro_cmp_why(why, cap, "cannot open the dump file: %s", path);
        return 0;
    }
    if (fseek(fp, 0, SEEK_END) != 0 || (size = ftell(fp)) < 0 || fseek(fp, 0, SEEK_SET) != 0) {
        ro_cmp_why(why, cap, "cannot size the dump file: %s", path);
        fclose(fp);
        return 0;
    }
    if (size == 0) {
        ro_cmp_why(why, cap, "the dump file is empty: %s", path);
        fclose(fp);
        return 0;
    }

    buffer = (char *)malloc((size_t)size + 1u);
    if (!buffer) {
        ro_cmp_why(why, cap, "out of memory for %ld bytes of the dump file: %s", size, path);
        fclose(fp);
        return 0;
    }
    if (fread(buffer, 1, (size_t)size, fp) != (size_t)size) {
        ro_cmp_why(why, cap, "short read of the dump file: %s", path);
        free(buffer);
        fclose(fp);
        return 0;
    }
    fclose(fp);
    buffer[size] = '\0';
    *text = buffer;
    return 1;
}

/* ---- 比较 --------------------------------------------------------------------------------------------------------- */

/* 一帧里有写表条目的项（同一偏移出现多次时取最后一次，与硬件以最后一次写为准一致）。 */
static int ro_dump_value(const RoDumpFrame *frame, uint32_t offset, uint32_t *value)
{
    int found = 0;
    int i;

    for (i = 0; i < frame->Count; i++) {
        if (frame->Entries[i].Offset == offset) {
            *value = frame->Entries[i].Value;
            found = 1;
        }
    }
    return found;
}

static int ro_job_value(const RoJob *job, uint32_t offset, uint32_t *value)
{
    int i;

    if (!job)
        return 0;
    for (i = 0; i < job->RegCount; i++) {
        if (job->Regs[i].Offset == offset) {
            *value = job->Regs[i].Value;
            return 1;
        }
    }
    return 0;
}

/* 帧标识的两个 POC 寄存器：0x104 是顶场、0x108 是底场。场图像上 MPP 只写当前场的那
 * 一个，另一个为 0；我方两处都写当前 POC。取两者的或值做同一幅图像的判据：只要两边
 * 的或值相同，就是同一个 POC，不管写在一处还是两处。 */
static const uint32_t k_ro_step_regs[2] = { 0x104u, 0x108u };

/* 一帧写表的两个 POC 值的或值。 */
static uint32_t ro_frame_step_or(const RoDumpFrame *frame)
{
    uint32_t or_value = 0u;
    unsigned s;

    for (s = 0; s < sizeof(k_ro_step_regs) / sizeof(k_ro_step_regs[0]); s++) {
        uint32_t value = 0u;

        (void)ro_dump_value(frame, k_ro_step_regs[s], &value);
        or_value |= value;
    }
    return or_value;
}

/* 一个作业的两个 POC 值的或值。 */
static uint32_t ro_job_step_or(const RoJob *job)
{
    uint32_t or_value = 0u;
    unsigned s;

    for (s = 0; s < sizeof(k_ro_step_regs) / sizeof(k_ro_step_regs[0]); s++) {
        uint32_t value = 0u;

        (void)ro_job_value(job, k_ro_step_regs[s], &value);
        or_value |= value;
    }
    return or_value;
}

/* 一帧写表的两个 POC 值是否不同：不同说明这一幅是场对，顶场与底场各有一个 POC。 */
static int ro_frame_step_is_pair(const RoDumpFrame *frame)
{
    uint32_t top = 0u;
    uint32_t bot = 0u;

    (void)ro_dump_value(frame, k_ro_step_regs[0], &top);
    (void)ro_dump_value(frame, k_ro_step_regs[1], &bot);
    return top != bot;
}

/* 往以 + 连接的标识串末尾追加一个标识；串里已有同名标识时不重复追加。 */
static void ro_cmp_ids_add(char *ids, size_t cap, const char *id)
{
    size_t len = strlen(ids);
    size_t idlen = strlen(id);
    const char *p = ids;

    while ((p = strstr(p, id)) != NULL) {
        if ((p == ids || p[-1] == '+') && (p[idlen] == '\0' || p[idlen] == '+'))
            return;
        p += idlen;
    }
    snprintf(ids + len, cap - len, "%s%s", len ? "+" : "", id);
}

/* 寄存器条件：同一帧里 offset 的值，两边都满足 (值 & mask) == value。任一方缺这个
 * 偏移时不成立。已知差异表与内存已知表的条件共用。 */
static int ro_reg_cond(uint32_t offset, uint32_t mask, uint32_t value, const RoDumpFrame *frame,
                       const RoJob *job)
{
    uint32_t mpp = 0u;
    uint32_t ours = 0u;

    if (!frame || !job)
        return 0;
    if (!ro_job_value(job, offset, &mpp) || !ro_dump_value(frame, offset, &ours))
        return 0;
    return (mpp & mask) == value && (ours & mask) == value;
}

/* 已知差异表一项的条件（RO_KNOWN_F_COND）。 */
static int ro_known_cond(const RoKnownDiff *known, const RoDumpFrame *frame, const RoJob *job)
{
    return ro_reg_cond(known->CondOffset, known->CondMask, known->CondValue, frame, job);
}

/* 已知差异表的一项是否放通这一次比较：单元、格式与偏移相同；类别相符（地址寄存器
 * 只认带 RO_KNOWN_F_ADDR_MPP_ZERO 或 RO_KNOWN_F_ADDR_MPP_NONZERO 的项，前者要求
 * MPP 为 0、我方非 0，后者要求 MPP 非 0、我方为 0；地址字里的标志位只认带
 * RO_KNOWN_F_ADDR_FLAG 的项，非地址寄存器只认都不带的项且要求掩码与不同的位有交集）；
 * 附加条件全部成立。a、b 是两边的取值（缺按 0）。 */
static int ro_known_applies(const RoKnownDiff *known, int unit, int format, uint32_t offset,
                            int category, uint32_t a, uint32_t b, const RoDumpFrame *frame,
                            const RoJob *job)
{
    int item_category;
    uint32_t addr_flags = known->Flags & (RO_KNOWN_F_ADDR_MPP_ZERO | RO_KNOWN_F_ADDR_MPP_NONZERO);

    /* 两个地址方向互斥，也不与地址字内的标志位一类混用。 */
    if (addr_flags != 0u && (known->Flags & RO_KNOWN_F_ADDR_FLAG))
        return 0;
    if (addr_flags == (RO_KNOWN_F_ADDR_MPP_ZERO | RO_KNOWN_F_ADDR_MPP_NONZERO))
        return 0;
    if (addr_flags != 0u)
        item_category = RO_CMP_CAT_ADDR;
    else if (known->Flags & RO_KNOWN_F_ADDR_FLAG)
        item_category = RO_CMP_CAT_ADDRFLAG;
    else
        item_category = RO_CMP_CAT_VALUE;

    /* 地址偏移一类的项只用于偏移比较，不参与取值、地址与标志位的比较。 */
    if (known->Flags & RO_KNOWN_F_ADDR_OFF)
        return 0;

    if (known->Unit != unit || known->Offset != offset)
        return 0;
    if (known->Format != RO_KNOWN_ANY_FORMAT && known->Format != format)
        return 0;
    if (category != item_category)
        return 0;
    if (category == RO_CMP_CAT_ADDR) {
        /* 两个方向各按自己的标志判：默认方向要求 MPP 为 0、我方非 0，反方向反过来。 */
        if (known->Flags & RO_KNOWN_F_ADDR_MPP_NONZERO) {
            if (a == 0u || b != 0u)
                return 0;
        } else if (a != 0u || b == 0u) {
            return 0;
        }
    } else {
        if (((a ^ b) & known->Mask) == 0u)
            return 0;
        if ((known->Flags & RO_KNOWN_F_MPP_BITS) && (a & known->Mask) != known->MppBits)
            return 0;
        if ((known->Flags & RO_KNOWN_F_OURS_BITS) && (b & known->Mask) != known->OursBits)
            return 0;
    }
    if ((known->Flags & RO_KNOWN_F_COND) && !ro_known_cond(known, frame, job))
        return 0;
    return 1;
}

/* 布局表一项的字段值：掩码是连续的一段位，右移到最低位。 */
static uint32_t ro_layout_field(uint32_t value, uint32_t mask)
{
    uint32_t low = mask & (~mask + 1u);

    return low ? (value & mask) / low : 0u;
}

/* 布局表一项的条件（见 regoracle_layout.h 的 CondOffset 三列）：同一帧里两边这个偏移
 * 的值都满足 (值 & CondMask) == CondValue。不带条件（CondMask 为 0）时成立；任一方缺
 * 这个偏移时条件不成立。 */
static int ro_layout_cond_holds(const RoLayoutReg *layout, const RoDumpFrame *frame,
                                const RoJob *job)
{
    if (layout->CondMask == 0u)
        return 1;
    return ro_reg_cond(layout->CondOffset, layout->CondMask, layout->CondValue, frame, job);
}

/* 布局表一项的规则对两边的取值是否成立（规则见 regoracle_layout.h）。 */
static int ro_layout_holds(const RoLayoutReg *layout, uint32_t a, uint32_t b)
{
    uint32_t mpp = ro_layout_field(a, layout->Mask);
    uint32_t ours = ro_layout_field(b, layout->Mask);

    switch (layout->Rule) {
    case RO_LAYOUT_COVER:
        return mpp != 0u && ours != 0u && ours >= mpp;
    case RO_LAYOUT_LEN:
        return mpp != 0u && ours != 0u && ours <= mpp;
    case RO_LAYOUT_BYTE:
        return (mpp % 8u) == 0u && (ours % 8u) == 0u;
    default:
        return 0;
    }
}

/* 码流窗口一对里的两项：同一单元同一格式的 RO_LAYOUT_WINDOW 项，掩码含 bit0 的是长度，
 * 另一项是起始位。两项都恰好一个时返回 1。 */
static int ro_layout_window_pair(const RoLayoutReg *layout, int count, int unit, int format,
                                 const RoLayoutReg **len_item, const RoLayoutReg **bit_item)
{
    int lens = 0;
    int bits = 0;
    int i;

    *len_item = NULL;
    *bit_item = NULL;
    for (i = 0; layout && i < count; i++) {
        const RoLayoutReg *l = &layout[i];

        if (l->Rule != RO_LAYOUT_WINDOW || l->Unit != unit || l->Format != format)
            continue;
        if (l->Mask & 1u) {
            *len_item = l;
            lens++;
        } else {
            *bit_item = l;
            bits++;
        }
    }
    return lens == 1 && bits == 1;
}

/* RO_LAYOUT_WINDOW 的规则：同一帧两边各取长度与起始位两个字段，两边的长度都非 0、
 * 起始位都小于 64，且"长度 × 8 − 起始位"相等。任一边缺其中一个寄存器时不成立。 */
static int ro_layout_window_holds(const RoLayoutReg *item, const RoLayoutReg *layout, int count,
                                  const RoDumpFrame *frame, const RoJob *job)
{
    const RoLayoutReg *len_item;
    const RoLayoutReg *bit_item;
    uint32_t mpp_len = 0u;
    uint32_t mpp_bit = 0u;
    uint32_t ours_len = 0u;
    uint32_t ours_bit = 0u;

    if (!frame || !job ||
        !ro_layout_window_pair(layout, count, item->Unit, item->Format, &len_item, &bit_item))
        return 0;
    if (!ro_job_value(job, len_item->Offset, &mpp_len) ||
        !ro_job_value(job, bit_item->Offset, &mpp_bit) ||
        !ro_dump_value(frame, len_item->Offset, &ours_len) ||
        !ro_dump_value(frame, bit_item->Offset, &ours_bit))
        return 0;
    mpp_len = ro_layout_field(mpp_len, len_item->Mask);
    ours_len = ro_layout_field(ours_len, len_item->Mask);
    mpp_bit = ro_layout_field(mpp_bit, bit_item->Mask);
    ours_bit = ro_layout_field(ours_bit, bit_item->Mask);
    if (mpp_len == 0u || ours_len == 0u || mpp_bit >= 64u || ours_bit >= 64u)
        return 0;
    return (uint64_t)mpp_len * 8u - mpp_bit == (uint64_t)ours_len * 8u - ours_bit;
}

/* 一个寄存器的分类。地址寄存器只比两边是否都写非 0，不同时查已知差异表里的地址项。
 * 其余寄存器一方缺按 0 比：一方缺且另一方为 0 记 absent_zero，取值相同记 equal；
 * 不同时，适用的已知差异项放通各自掩码里的位，规则成立的布局项放通各自的字段；
 * 放通的位盖住全部不同的位时，有已知差异的位参与就记 known，否则记 layout；盖不住
 * 记 unknown。category 是这次比较的类别（RO_CMP_CAT_ADDR 或 RO_CMP_CAT_VALUE）；
 * frame 与 job 只供已知差异项的条件取同一帧的其它寄存器。 */
static void ro_cmp_judge(int unit, int format, uint32_t offset, int category, int mpp_has,
                         uint32_t mpp, int ours_has, uint32_t ours, const RoDumpFrame *frame,
                         const RoJob *job, const RoKnownDiff *known, int known_count,
                         const RoLayoutReg *layout, int layout_count, RoCmpJudge *judge)
{
    uint32_t a = mpp_has ? mpp : 0u;
    uint32_t b = ours_has ? ours : 0u;
    uint32_t diff = a ^ b;
    uint32_t known_bits = 0u;
    uint32_t layout_bits = 0u;
    int i;

    judge->Known[0] = '\0';
    judge->Layout[0] = '\0';

    if (category == RO_CMP_CAT_ADDR) {
        if ((a == 0u) == (b == 0u)) {
            judge->Class = RO_CMP_ADDR_OK;
            return;
        }
        for (i = 0; known && i < known_count; i++) {
            if (ro_known_applies(&known[i], unit, format, offset, RO_CMP_CAT_ADDR, a, b, frame,
                                 job)) {
                ro_cmp_ids_add(judge->Known, sizeof(judge->Known), known[i].Id);
                judge->Class = RO_CMP_KNOWN;
                return;
            }
        }
        judge->Class = RO_CMP_UNKNOWN;
        return;
    }
    if ((!mpp_has || !ours_has) && a == 0u && b == 0u) {
        judge->Class = RO_CMP_ABSENT_ZERO;
        return;
    }
    if (mpp_has && ours_has && a == b) {
        judge->Class = RO_CMP_EQUAL;
        return;
    }

    for (i = 0; known && i < known_count; i++) {
        if (ro_known_applies(&known[i], unit, format, offset, RO_CMP_CAT_VALUE, a, b, frame, job)) {
            known_bits |= known[i].Mask;
            ro_cmp_ids_add(judge->Known, sizeof(judge->Known), known[i].Id);
        }
    }
    for (i = 0; layout && i < layout_count; i++) {
        const RoLayoutReg *item = &layout[i];

        if (item->Unit != unit || item->Format != format || item->Offset != offset)
            continue;
        if ((diff & item->Mask) == 0u)
            continue;
        if (!ro_layout_cond_holds(item, frame, job))
            continue;
        if (item->Rule == RO_LAYOUT_WINDOW
                ? !ro_layout_window_holds(item, layout, layout_count, frame, job)
                : !ro_layout_holds(item, a, b))
            continue;
        layout_bits |= item->Mask;
        ro_cmp_ids_add(judge->Layout, sizeof(judge->Layout), item->Id);
    }

    if ((diff & ~(known_bits | layout_bits)) != 0u) {
        judge->Class = RO_CMP_UNKNOWN;
        judge->Known[0] = '\0';
        judge->Layout[0] = '\0';
        return;
    }
    judge->Class = (diff & known_bits) ? RO_CMP_KNOWN : RO_CMP_LAYOUT;
}

/* 写一行 DIFF。取值缺失的一边写 absent；xor 是两边取值（缺按 0）的异或，不先去掉掩码。
 * class_name 是 value、addr 或 addrflag。known_ids、layout_ids 非空时行尾依次加
 * known=<标识> 与 layout=<标识>。 */
static void ro_cmp_diff_line(char *line, size_t cap, const char *name, int frame, uint32_t offset,
                             const char *class_name, int mpp_has, uint32_t mpp, int ours_has,
                             uint32_t ours, const char *known_ids, const char *layout_ids)
{
    char mpp_text[16];
    char ours_text[16];

    if (mpp_has)
        snprintf(mpp_text, sizeof(mpp_text), "0x%08X", (unsigned)mpp);
    else
        snprintf(mpp_text, sizeof(mpp_text), "absent");
    if (ours_has)
        snprintf(ours_text, sizeof(ours_text), "0x%08X", (unsigned)ours);
    else
        snprintf(ours_text, sizeof(ours_text), "absent");

    snprintf(line, cap, "DIFF %s frame %d reg=0x%03X class=%s mpp=%s ours=%s xor=0x%08X",
             name, frame, (unsigned)offset, class_name, mpp_text, ours_text,
             (unsigned)((mpp_has ? mpp : 0u) ^ (ours_has ? ours : 0u)));
    if (known_ids && known_ids[0])
        snprintf(line + strlen(line), cap - strlen(line), " known=%s", known_ids);
    if (layout_ids && layout_ids[0])
        snprintf(line + strlen(line), cap - strlen(line), " layout=%s", layout_ids);
}

/* 一行 SKIP：按段声明 0 个作业的段不进比较，写一行说明。 */
static void ro_cmp_skip_line(char *line, size_t cap, const char *name, int jobs, int declared)
{
    snprintf(line, cap, "SKIP %s: mpp jobs %d (declared %d)", name, jobs, declared);
}

/* 写一行：Sink 是正式输出时写文件，是缓冲区时追加一行。Sink 为 NULL 时不写。 */
static void ro_cmp_sink_line(RoCmpSink *sink, const char *line)
{
    size_t len;

    if (!sink)
        return;
    if (sink->Buffer) {
        len = strlen(line);
        if (sink->Len + len + 2u > sink->Cap)
            return;
        memcpy(sink->Buffer + sink->Len, line, len);
        sink->Len += len;
        sink->Buffer[sink->Len++] = '\n';
        sink->Buffer[sink->Len] = '\0';
        return;
    }
    if (sink->Out)
        fprintf(sink->Out, "%s\n", line);
}

/* 一行 MPPONLY：MPP 对我方没有写表的图像起了作业。 */
static void ro_cmp_mpponly_line(char *line, size_t cap, const char *name, int label)
{
    snprintf(line, cap, "MPPONLY %s picture %d: no write table in the dump", name, label);
}

/* 地址字内标志位的掩码；这个单元、格式与偏移没有标志位时返回 0。 */
static uint32_t ro_cmp_addr_flag_mask(int unit, int format, uint32_t offset)
{
    unsigned i;

    for (i = 0; i < sizeof(k_ro_addr_flags) / sizeof(k_ro_addr_flags[0]); i++) {
        if (k_ro_addr_flags[i].Unit == unit && k_ro_addr_flags[i].Format == format &&
            k_ro_addr_flags[i].Offset == offset)
            return k_ro_addr_flags[i].Mask;
    }
    return 0u;
}

/* MPP 一侧的标志位：只取它交给设备的寄存器增量。地址寄存器里存的是假分配器的文件号，
 * 低几位是分配器的编号，不是地址的低位，不能当标志位比；真机上的地址是页对齐的，增量
 * 落进同一个字就是按位或（`driver/video_wtab.h` 的单元 4 地址表注释），内核写寄存器时
 * 做 reg[index] += offset，替身把增量与取值分开记。 */
static uint32_t ro_cmp_mpp_flags(const RoJob *job, uint32_t offset, uint32_t mask)
{
    uint32_t flags = 0u;
    int i;

    for (i = 0; job && i < job->OffsetCount; i++) {
        if (job->Offsets[i].RegIdx * 4u == offset)
            flags |= job->Offsets[i].Offset & mask;
    }
    return flags;
}

/* 地址字内标志位的分类：两边相同记 equal；不同时查已知差异表里的 addrflag 项，放通
 * 全部不同的位记 known，否则记 unknown。布局表不用于标志位。 */
static void ro_cmp_flags_judge(int unit, int format, uint32_t offset, uint32_t mpp, uint32_t ours,
                               const RoDumpFrame *frame, const RoJob *job,
                               const RoKnownDiff *known, int known_count, RoCmpJudge *judge)
{
    uint32_t diff = mpp ^ ours;
    int i;

    judge->Known[0] = '\0';
    judge->Layout[0] = '\0';

    if (diff == 0u) {
        judge->Class = RO_CMP_EQUAL;
        return;
    }

    judge->Class = RO_CMP_UNKNOWN;
    for (i = 0; known && i < known_count; i++) {
        if (ro_known_applies(&known[i], unit, format, offset, RO_CMP_CAT_ADDRFLAG, mpp, ours,
                             frame, job)) {
            ro_cmp_ids_add(judge->Known, sizeof(judge->Known), known[i].Id);
            judge->Class = RO_CMP_KNOWN;
            return;
        }
    }
}

/* 作业里记下的这个寄存器的缓冲内偏移：没有记下时为 0。字节偏移 = 寄存器号 × 4。 */
static uint32_t ro_cmp_job_offset(const RoJob *job, uint32_t offset)
{
    int i;

    for (i = 0; job && i < job->OffsetCount; i++) {
        if (job->Offsets[i].RegIdx * 4u == offset)
            return job->Offsets[i].Offset;
    }
    return 0u;
}

/* 我方地址落在本段哪一块：偏移是地址减去块的基址。落在任何一块之外时返回 0，原因写进
 * why（工具错误：块图不全，偏移不可信）。 */
static int ro_cmp_ours_offset(const RoDumpSeg *dumped, uint64_t addr, uint32_t *offset,
                               const char **block, uint64_t *block_size, char *why, size_t cap)
{
    int i;

    for (i = 0; i < dumped->BlockCount; i++) {
        const RoDumpBlock *b = &dumped->Blocks[i];

        if (addr >= b->Gpu && addr - b->Gpu < b->Size) {
            *offset = (uint32_t)(addr - b->Gpu);
            *block = b->Name;
            *block_size = b->Size;
            return 1;
        }
    }
    ro_cmp_why(why, cap, "address 0x%llX is outside every DUMPMAP block",
               (unsigned long long)addr);
    return 0;
}

/* 已知差异表里带地址偏移标志的项是否放通这一次偏移比较：单元、格式与偏移相同，附加条件
 * 成立。地址偏移一类的项不参与取值、地址与标志位的比较（见 ro_known_applies）。 */
static int ro_known_off_applies(const RoKnownDiff *known, int unit, int format, uint32_t offset,
                                const RoDumpFrame *frame, const RoJob *job)
{
    if (!(known->Flags & RO_KNOWN_F_ADDR_OFF))
        return 0;
    if (known->Unit != unit || known->Offset != offset)
        return 0;
    if (known->Format != RO_KNOWN_ANY_FORMAT && known->Format != format)
        return 0;
    if ((known->Flags & RO_KNOWN_F_COND) && !ro_known_cond(known, frame, job))
        return 0;
    return 1;
}

/* 我方地址所在块的名字与大小，供落点规则核对。 */
typedef struct RoAddrPlace {
    const char *Block;
    uint64_t    BlockSize;
} RoAddrPlace;

/* 偏移布局表一项是不是落点规则（RO_LAYOUT_SEGMAP、RO_LAYOUT_SURFACE_COLMV）：这类规则
 * 只核我方地址的落点，两边的偏移相等时也核。 */
static int ro_layout_off_is_place(const RoLayoutOffset *item)
{
    return item->Rule == RO_LAYOUT_SEGMAP || item->Rule == RO_LAYOUT_SURFACE_COLMV;
}

/* 这个寄存器在偏移布局表里有没有落点规则。 */
static int ro_layout_off_placed(const RoLayoutOffset *off_layout, int off_layout_count, int unit,
                                int format, uint32_t reg)
{
    int i;

    for (i = 0; off_layout && i < off_layout_count; i++) {
        const RoLayoutOffset *item = &off_layout[i];

        if (item->Unit == unit && item->Format == format && item->Offset == reg &&
            ro_layout_off_is_place(item))
            return 1;
    }
    return 0;
}

/* 块名是不是 surface[<十进制号>]。 */
static int ro_block_is_surface(const char *name)
{
    const char *p;

    if (strncmp(name, "surface[", 8) != 0)
        return 0;
    p = name + 8;
    if (*p < '0' || *p > '9')
        return 0;
    while (*p >= '0' && *p <= '9')
        p++;
    return p[0] == ']' && p[1] == '\0';
}

/* VDPU381 单元 1（HEVC、H.264、VP9）的探针表面数据区之后 colmv 的块内偏移：亮度平面
 * 大小取本帧我方 reg020（0x050 的低 28 位，单位 16 字节），4:2:0 的数据区是它的 3/2，
 * colmv 起点按 128 字节向上取整。三种格式的 reg020 都写亮度平面大小 / 16，探针的表面
 * 块都按这一布局分配。本帧没有 reg020 或它为 0 时返回 0（规则不成立）。 */
static uint32_t ro_surface_colmv_offset(const RoDumpFrame *frame)
{
    uint32_t reg020 = 0u;
    uint64_t y_size;
    uint64_t data;

    if (!frame || !ro_dump_value(frame, 0x050u, &reg020))
        return 0u;
    y_size = (uint64_t)(reg020 & 0x0FFFFFFFu) * 16u;
    if (y_size == 0u)
        return 0u;
    data = y_size + y_size / 2u;
    return (uint32_t)((data + 127u) / 128u * 128u);
}

/* 偏移布局表一项的配对寄存器（Pair）在本帧我方地址所在块的名字：Pair 寄存器的地址
 * 去掉地址字内标志位后查块图。Pair 为 0、本帧没写这个寄存器、地址为 0 或落在块图之外
 * 时返回 NULL。 */
static const char *ro_layout_pair_block(const RoLayoutOffset *item, const RoDumpFrame *frame,
                                        const RoDumpSeg *dumped)
{
    uint32_t value = 0u;
    uint32_t addr;
    uint32_t off = 0u;
    const char *block = NULL;
    uint64_t size = 0u;
    char why[160];

    if (item->Pair == 0u || !frame || !dumped || !ro_dump_value(frame, item->Pair, &value))
        return NULL;
    addr = value & ~ro_cmp_addr_flag_mask(item->Unit, item->Format, item->Pair);
    if (addr == 0u || !ro_cmp_ours_offset(dumped, addr, &off, &block, &size, why, sizeof(why)))
        return NULL;
    return block;
}

/* 偏移布局表一项的规则对两边的偏移是否成立：COVER 要两边都非 0 且我方不小于 MPP；PLACE
 * 不比数值（偏移由各自的分配决定），规则总是成立；SEGMAP 与 SURFACE_COLMV 只核我方的
 * 落点（块名与块内偏移，见 regoracle_layout.h）；SURFACE_COLMV 的 Pair 非 0 时另要求
 * Pair 寄存器的我方地址与 colmv 同一块。dumped 是本段的块图，供查 Pair 寄存器的块。 */
static int ro_layout_off_holds(const RoLayoutOffset *item, uint32_t mpp_off, uint32_t ours_off,
                               const RoAddrPlace *place, const RoDumpFrame *frame,
                               const RoDumpSeg *dumped)
{
    switch (item->Rule) {
    case RO_LAYOUT_COVER:
        return mpp_off != 0u && ours_off != 0u && ours_off >= mpp_off;
    case RO_LAYOUT_PLACE:
        return 1;
    case RO_LAYOUT_SEGMAP:
        /* 第二块的起点是本帧尺寸的段图块大小（按 4 KiB 取整）；宽高变小的帧上它小于
         * 按段首尺寸分配的那一半，因此只要求 4 KiB 对齐且不超过一半。 */
        return place && place->Block && strcmp(place->Block, "segmap") == 0 &&
               ours_off % 4096u == 0u && (uint64_t)ours_off * 2u <= place->BlockSize;
    case RO_LAYOUT_SURFACE_COLMV: {
        uint32_t colmv = ro_surface_colmv_offset(frame);
        const char *pair_block;

        if (!place || !place->Block || !ro_block_is_surface(place->Block) || colmv == 0u ||
            ours_off != colmv || (uint64_t)colmv >= place->BlockSize)
            return 0;
        if (item->Pair == 0u)
            return 1;
        pair_block = ro_layout_pair_block(item, frame, dumped);
        return pair_block && strcmp(pair_block, place->Block) == 0;
    }
    default:
        return 0;
    }
}

/* 地址落点的寄存器条件（RoKnownPlace 的 Any）：非空的组里任一组的非空各条两边都成立。
 * 没有非空组时不成立。 */
static int ro_place_cond(const RoPlaceAlt *any, const RoDumpFrame *frame, const RoJob *job)
{
    int a;
    int t;

    for (a = 0; a < RO_PLACE_ALTS; a++) {
        int holds = any[a].All[0].Mask != 0u;

        if (holds && any[a].RequiresEr && !(frame && frame->ErrorResilient))
            holds = 0;
        for (t = 0; holds && t < RO_PLACE_TERMS; t++) {
            const RoPlaceTerm *term = &any[a].All[t];

            if (term->Mask != 0u &&
                !ro_reg_cond(term->Offset, term->Mask, term->Value, frame, job))
                holds = 0;
        }
        if (holds)
            return 1;
    }
    return 0;
}

/* 地址落点的已知差异一项（regoracle_known.h 的 RoKnownPlace）是否放通这一次比较：单元、
 * 格式与偏移相同；块名与块内偏移、或与 SameAs 寄存器同址的落点成立；寄存器条件两边都
 * 成立。our_addr 是我方去掉地址字内标志位的地址。 */
static int ro_known_place_applies(const RoKnownPlace *item, int unit, int format, uint32_t reg,
                                  uint32_t our_addr, uint32_t ours_off, const RoAddrPlace *place,
                                  const RoDumpFrame *frame, const RoJob *job)
{
    if (item->Unit != unit || item->Format != format || item->Offset != reg)
        return 0;
    if (item->Block) {
        if (!place || !place->Block || strcmp(place->Block, item->Block) != 0 ||
            ours_off != item->BlockOffset)
            return 0;
    }
    if (item->SameAs) {
        uint32_t other = 0u;
        uint32_t mask = ro_cmp_addr_flag_mask(unit, format, item->SameAs);

        if (!frame || !ro_dump_value(frame, item->SameAs, &other) ||
            (other & ~mask) != our_addr)
            return 0;
    }
    return ro_place_cond(item->Any, frame, job);
}

/* 一行 ADDROFF：两边的缓冲内偏移与我方地址所在的块。known 非空时行尾加 known=<标识>，
 * layout 非空时行尾加 layout=<标识>。 */
static void ro_cmp_addroff_line(char *line, size_t cap, const char *name, int frame,
                                uint32_t reg, uint32_t mpp_off, uint32_t ours_off,
                                const char *block, const char *known, const char *layout)
{
    snprintf(line, cap, "ADDROFF %s frame %d reg=0x%03X mpp_off=0x%X ours_off=0x%X ours_block=%s",
             name, frame, (unsigned)reg, (unsigned)mpp_off, (unsigned)ours_off, block);
    if (known && known[0])
        snprintf(line + strlen(line), cap - strlen(line), " known=%s", known);
    if (layout && layout[0])
        snprintf(line + strlen(line), cap - strlen(line), " layout=%s", layout);
}

/* 一个地址寄存器在缓冲里的偏移的比较。
 *
 * 这个寄存器在偏移布局表里没有落点规则时：先相等记 addroff_ok；再查已知差异表里带地址
 * 偏移标志的项与地址落点的已知差异表，记 addroff_known；再查偏移布局表，记
 * addroff_layout；否则记 addroff_unknown 并写一行 ADDROFF。
 *
 * 有落点规则时（RO_LAYOUT_SEGMAP、RO_LAYOUT_SURFACE_COLMV），两边的偏移相等也不直接放过：
 * 先查两张已知差异表，记 addroff_known；再要求落点规则成立，偏移相等记 addroff_ok、不等
 * 记 addroff_layout；落点不成立记 addroff_unknown。
 *
 * -v 时解释掉的两类也写行，行尾带 known= 与 layout= 的标识（多项以 + 连接）。our_addr 是
 * 我方去掉标志位的地址，block_size 是它所在块的字节数，dumped 是本段的块图（落点规则查
 * 配对寄存器的块用）。落点规则带配对寄存器而记 addroff_unknown 时，ADDROFF 行尾另写
 * pair=<偏移> pair_block=<块名>（配对寄存器本帧没有可查的地址时块名写 -）。
 *
 * 返回 1 = 完成。 */
static int ro_cmp_addroff_reg(int unit, int format, const char *seg_name, int frame_no,
                              uint32_t reg, uint32_t mpp_off, uint32_t ours_off,
                              uint32_t our_addr, const char *block, uint64_t block_size,
                              const RoDumpFrame *frame, const RoDumpSeg *dumped, const RoJob *job,
                              const RoKnownDiff *known, int known_count,
                              const RoLayoutOffset *off_layout, int off_layout_count, int verbose,
                              RoCmpSink *out, RoCmpStats *stats)
{
    char line[512];
    char known_ids[192];
    char layout_ids[192];
    RoAddrPlace place;
    int placed = 0;
    int i;

    place.Block = block;
    place.BlockSize = block_size;
    placed = ro_layout_off_placed(off_layout, off_layout_count, unit, format, reg);

    if (mpp_off == ours_off && !placed) {
        stats->AddroffOk++;
        return 1;
    }

    known_ids[0] = '\0';
    for (i = 0; known && i < known_count && mpp_off != ours_off; i++) {
        if (ro_known_off_applies(&known[i], unit, format, reg, frame, job))
            ro_cmp_ids_add(known_ids, sizeof(known_ids), known[i].Id);
    }
    for (i = 0; i < RO_KNOWN_PLACE_COUNT; i++) {
        if (ro_known_place_applies(&k_ro_known_place[i], unit, format, reg, our_addr, ours_off,
                                   &place, frame, job))
            ro_cmp_ids_add(known_ids, sizeof(known_ids), k_ro_known_place[i].Id);
    }
    if (known_ids[0]) {
        stats->AddroffKnown++;
        if (verbose && out) {
            ro_cmp_addroff_line(line, sizeof(line), seg_name, frame_no, reg, mpp_off, ours_off,
                                block, known_ids, NULL);
            ro_cmp_sink_line(out, line);
        }
        return 1;
    }

    layout_ids[0] = '\0';
    for (i = 0; off_layout && i < off_layout_count; i++) {
        const RoLayoutOffset *item = &off_layout[i];

        if (item->Unit != unit || item->Format != format || item->Offset != reg)
            continue;
        if (placed && !ro_layout_off_is_place(item))
            continue;
        if (!ro_layout_off_holds(item, mpp_off, ours_off, &place, frame, dumped))
            continue;
        ro_cmp_ids_add(layout_ids, sizeof(layout_ids), item->Id);
    }
    if (layout_ids[0] && mpp_off == ours_off) {
        stats->AddroffOk++;
        return 1;
    }
    if (layout_ids[0]) {
        stats->AddroffLayout++;
        if (verbose && out) {
            ro_cmp_addroff_line(line, sizeof(line), seg_name, frame_no, reg, mpp_off, ours_off,
                                block, NULL, layout_ids);
            ro_cmp_sink_line(out, line);
        }
        return 1;
    }

    stats->AddroffUnknown++;
    ro_cmp_addroff_line(line, sizeof(line), seg_name, frame_no, reg, mpp_off, ours_off, block, NULL,
                        NULL);
    for (i = 0; off_layout && i < off_layout_count; i++) {
        const RoLayoutOffset *item = &off_layout[i];
        const char *pair_block;

        if (item->Unit != unit || item->Format != format || item->Offset != reg ||
            item->Rule != RO_LAYOUT_SURFACE_COLMV || item->Pair == 0u)
            continue;
        pair_block = ro_layout_pair_block(item, frame, dumped);
        snprintf(line + strlen(line), sizeof(line) - strlen(line), " pair=0x%03X pair_block=%s",
                 (unsigned)item->Pair, pair_block ? pair_block : "-");
        break;
    }
    ro_cmp_sink_line(out, line);
    return 1;
}

/* ---- 参考槽按 POC 配对（H.264 与 HEVC） ---------------------------------------------------------------------------- */

/* 单元 1 的参考槽寄存器，偏移与位序照 vdpu381_regs.h、vdpu381_hevc_regs.h 与 H.264 的接口
 * 文档第 8.3、8.4、8.5 节。槽 i 的这几项都取 DXVA 的 RefPicList[i]：硬件按 POC 找参考，
 * 槽的次序由主机的 DPB 决定（HEVC 见 hevc/reference.md 第 8.1 节，H.264 见 h264/reference.md
 * 第 7 节的三张初始参考表）。
 *
 * HEVC（格式 0）：reg067～082 是十六个参考的 POC（0x10C 起，每格一个字）；reg099 是十五个
 * 参考的有效位（0x18C，每四位一组、组后四位留 0）；reg164～179 是参考帧地址（0x290 起），
 * reg181～196 是参考 colmv 地址（0x2D4 起）；reg200、reg201 是参考 0～15 的 POC 高位
 * （0x320 起，每格 4 位、每个寄存器 8 格）。第十六格（下标 15）没有有效位，不是参考，始终
 * 对应自己。
 *
 * H.264（格式 1）：reg067～098 是十六个参考的顶场与底场 POC（0x10C 起，每槽两个字、顶场在
 * 前）；reg099～102 是每槽 8 位的参考信息（0x18C 起，bit0 场编码、bit1 顶场使用、bit2 底场
 * 使用、bit3 colmv 有效），空槽这 8 位全写 0，因此非 0 即有效；地址寄存器与 HEVC 同一组；
 * reg200～203 是参考 0～15 顶底两场的 POC 高位（0x320 起，每格 4 位，第 2i 位是第 i 个参考
 * 的顶场）。 */
#define RO_REF_SLOTS             16u
#define RO_REF_REG_BASE          0x290u
#define RO_REF_REG_COLMV         0x2D4u
#define RO_HEVC_REF_VALID_SLOTS  15u
#define RO_HEVC_REG_REF_POC      0x10Cu
#define RO_HEVC_REG_REF_VALID    0x18Cu
#define RO_HEVC_REG_POC_HIGH     0x320u
#define RO_HEVC_POC_HIGH_REGS    2u
#define RO_H264_REG_REF_POC      0x10Cu
#define RO_H264_REG_REF_INFO     0x18Cu
#define RO_H264_REF_INFO_REGS    4u
#define RO_H264_REG_POC_HIGH     0x320u
#define RO_H264_POC_HIGH_REGS    4u
#define RO_POC_HIGH_PER_REG      8u

/* 一帧的槽映射：我方槽 i 对应 MPP 的槽 Map[i]。Active 为 1 时映射不恒等，参考槽寄存器与按
 * 参考槽编号的私有表位域按映射比较；为 0 时照旧逐槽比较。Format 是映射的格式号（0 = HEVC、
 * 1 = H.264），决定槽内寄存器与位域取哪一组。 */
typedef struct RoRefSlotMap {
    int      Active;
    int      Format;
    uint32_t OursValid;              /* 我方的有效槽：bit i = 槽 i */
    uint32_t Map[RO_REF_SLOTS];
} RoRefSlotMap;

/* 一边的有效槽：按 (键, 槽号) 升序排列的槽号与键。键是这一槽引用的参考图的 POC：HEVC 是
 * 一个 POC，H.264 是顶场与底场两个 POC 拼成一个 64 位值（高 32 位顶场）。 */
typedef struct RoRefSlotSide {
    uint32_t Valid;
    int      Count;
    uint32_t Slot[RO_REF_SLOTS];
    uint64_t Key[RO_REF_SLOTS];
} RoRefSlotSide;

/* reg099 里槽 slot 的有效位的位号（HEVC）。 */
static uint32_t ro_hevc_valid_shift(uint32_t slot)
{
    return (slot / 4u) * 8u + slot % 4u;
}

/* 一边的一个寄存器：frame 非 NULL 时取我方写表，否则取 MPP 的作业。 */
static int ro_ref_side_value(const RoDumpFrame *frame, const RoJob *job, uint32_t offset,
                             uint32_t *value)
{
    return frame ? ro_dump_value(frame, offset, value) : ro_job_value(job, offset, value);
}

/* 把 (键, 槽号) 按升序插进一边的列表；同键的槽保持槽号先后。 */
static void ro_ref_side_add(RoRefSlotSide *side, uint32_t slot, uint64_t key)
{
    int j = side->Count;

    while (j > 0 && side->Key[j - 1] > key) {
        side->Key[j] = side->Key[j - 1];
        side->Slot[j] = side->Slot[j - 1];
        j--;
    }
    side->Key[j] = key;
    side->Slot[j] = slot;
    side->Count++;
}

/* HEVC 一边的有效槽。缺 reg099、或缺某个有效槽的 POC 寄存器时返回 0（不配对）。写表里没有
 * 长期参考的位（MPP 与本库都只写 POC、地址与有效位），多重集的键因此只有 POC。 */
static int ro_hevc_ref_side(const RoDumpFrame *frame, const RoJob *job, RoRefSlotSide *side)
{
    uint32_t valid = 0u;
    uint32_t i;

    memset(side, 0, sizeof(*side));
    if (!ro_ref_side_value(frame, job, RO_HEVC_REG_REF_VALID, &valid))
        return 0;
    for (i = 0u; i < RO_HEVC_REF_VALID_SLOTS; i++) {
        uint32_t poc = 0u;

        if (((valid >> ro_hevc_valid_shift(i)) & 1u) == 0u)
            continue;
        if (!ro_ref_side_value(frame, job, RO_HEVC_REG_REF_POC + i * 4u, &poc))
            return 0;
        side->Valid |= 1u << i;
        ro_ref_side_add(side, i, (uint64_t)poc);
    }
    return 1;
}

/* H.264 一边的有效槽。reg099～102 的每槽 8 位全为 0 时是空槽（H.264 的接口文档第 8.3 节），
 * 因此非 0 即有效；缺这四个寄存器、或缺某个有效槽的两个 POC 寄存器时返回 0（不配对）。 */
static int ro_h264_ref_side(const RoDumpFrame *frame, const RoJob *job, RoRefSlotSide *side)
{
    uint32_t info[RO_H264_REF_INFO_REGS];
    uint32_t i;

    memset(side, 0, sizeof(*side));
    for (i = 0u; i < RO_H264_REF_INFO_REGS; i++) {
        if (!ro_ref_side_value(frame, job, RO_H264_REG_REF_INFO + i * 4u, &info[i]))
            return 0;
    }
    for (i = 0u; i < RO_REF_SLOTS; i++) {
        uint32_t top = 0u;
        uint32_t bottom = 0u;

        if (((info[i / 4u] >> ((i % 4u) * 8u)) & 0xFFu) == 0u)
            continue;
        if (!ro_ref_side_value(frame, job, RO_H264_REG_REF_POC + i * 8u, &top) ||
            !ro_ref_side_value(frame, job, RO_H264_REG_REF_POC + i * 8u + 4u, &bottom))
            return 0;
        side->Valid |= 1u << i;
        ro_ref_side_add(side, i, ((uint64_t)top << 32) | (uint64_t)bottom);
    }
    return 1;
}

/* 建一帧的槽映射：两边有效参考的 POC 多重集相同时，按 POC（同 POC 按槽号先后）把我方的有效
 * 槽对到 MPP 的有效槽，两边的空槽按槽号先后对齐。返回 1 = 映射不恒等（map->Active 为 1）；
 * 多重集不同、任一边缺这些寄存器、映射恒等、或不是单元 1 的 HEVC 与 H.264 时返回 0，照旧
 * 逐槽比较。 */
static int ro_ref_slot_map(int unit, int format, const RoDumpFrame *frame, const RoJob *job,
                           RoRefSlotMap *map)
{
    RoRefSlotSide ours;
    RoRefSlotSide mpp;
    uint32_t next = 0u;
    uint32_t i;
    int k;
    int ok;

    memset(map, 0, sizeof(*map));
    map->Format = format;
    for (i = 0u; i < RO_REF_SLOTS; i++)
        map->Map[i] = i;
    if (unit != 1 || (format != 0 && format != 1) || !frame || !job)
        return 0;
    if (format == 0)
        ok = ro_hevc_ref_side(frame, NULL, &ours) && ro_hevc_ref_side(NULL, job, &mpp);
    else
        ok = ro_h264_ref_side(frame, NULL, &ours) && ro_h264_ref_side(NULL, job, &mpp);
    if (!ok)
        return 0;
    if (ours.Count != mpp.Count)
        return 0;
    for (k = 0; k < ours.Count; k++) {
        if (ours.Key[k] != mpp.Key[k])
            return 0;
    }
    for (k = 0; k < ours.Count; k++)
        map->Map[ours.Slot[k]] = mpp.Slot[k];
    for (i = 0u; i < RO_REF_SLOTS; i++) {
        if (ours.Valid & (1u << i))
            continue;
        while (mpp.Valid & (1u << next))
            next++;
        map->Map[i] = next++;
    }
    map->OursValid = ours.Valid;
    for (i = 0u; i < RO_REF_SLOTS; i++) {
        if (map->Map[i] != i)
            map->Active = 1;
    }
    return map->Active;
}

/* 参考槽寄存器经映射后的 MPP 一侧：我方的 reg 在 MPP 一侧对应的寄存器（整字一槽的 POC 与
 * 地址两类）与取值（按位、按格拼的参考信息与 POC 高位，取 MPP 里对应槽的位与格）。reg 不是
 * 参考槽寄存器时返回 0。 */
static int ro_ref_slot_mapped(const RoRefSlotMap *map, const RoJob *job, uint32_t reg,
                              uint32_t *mpp_reg, int *has, uint32_t *value)
{
    uint32_t raw = 0u;
    uint32_t out = 0u;
    uint32_t i;
    unsigned b;

    /* POC 与两类地址：HEVC 的 POC 每槽一个字，H.264 的 POC 每槽顶底两个字。 */
    for (b = 0; b < 3u; b++) {
        uint32_t base;
        uint32_t per = 1u;

        if (b == 0) {
            base = (map->Format == 0) ? RO_HEVC_REG_REF_POC : RO_H264_REG_REF_POC;
            per = (map->Format == 0) ? 1u : 2u;
        } else if (b == 1) {
            base = RO_REF_REG_BASE;
        } else {
            base = RO_REF_REG_COLMV;
        }
        if (reg < base || reg >= base + RO_REF_SLOTS * per * 4u || (reg - base) % 4u != 0u)
            continue;
        *mpp_reg = base + (map->Map[(reg - base) / (4u * per)] * per +
                           ((reg - base) / 4u) % per) * 4u;
        *value = 0u;
        *has = ro_job_value(job, *mpp_reg, value);
        return 1;
    }

    if (map->Format == 0 && reg == RO_HEVC_REG_REF_VALID) {
        *mpp_reg = reg;
        *has = ro_job_value(job, reg, &raw);
        out = raw;
        for (i = 0u; i < RO_HEVC_REF_VALID_SLOTS; i++) {
            out &= ~(1u << ro_hevc_valid_shift(i));
            out |= ((raw >> ro_hevc_valid_shift(map->Map[i])) & 1u) << ro_hevc_valid_shift(i);
        }
        *value = out;
        return 1;
    }

    /* H.264 的参考信息：每槽 8 位、每寄存器四个槽。MPP 一侧的字节可以在另一个寄存器里，
     * 因此四个寄存器都读。 */
    if (map->Format == 1 && reg >= RO_H264_REG_REF_INFO &&
        reg < RO_H264_REG_REF_INFO + RO_H264_REF_INFO_REGS * 4u &&
        (reg - RO_H264_REG_REF_INFO) % 4u == 0u) {
        uint32_t info[RO_H264_REF_INFO_REGS];
        uint32_t first = (reg - RO_H264_REG_REF_INFO) / 4u * 4u;

        for (i = 0u; i < RO_H264_REF_INFO_REGS; i++)
            (void)ro_job_value(job, RO_H264_REG_REF_INFO + i * 4u, &info[i]);
        *mpp_reg = reg;
        *has = ro_job_value(job, reg, &raw);
        out = raw;
        for (i = 0u; i < 4u; i++) {
            uint32_t from = map->Map[first + i];

            out &= ~(0xFFu << (i * 8u));
            out |= ((info[from / 4u] >> ((from % 4u) * 8u)) & 0xFFu) << (i * 8u);
        }
        *value = out;
        return 1;
    }

    /* POC 高位：每格 4 位，HEVC 十六格（每槽一格）、H.264 三十二格（每槽顶底两格）。 */
    {
        uint32_t base = (map->Format == 0) ? RO_HEVC_REG_POC_HIGH : RO_H264_REG_POC_HIGH;
        uint32_t regs = (map->Format == 0) ? RO_HEVC_POC_HIGH_REGS : RO_H264_POC_HIGH_REGS;
        uint32_t per = (map->Format == 0) ? 1u : 2u;

        if (reg >= base && reg < base + regs * 4u && (reg - base) % 4u == 0u) {
            uint32_t high[RO_H264_POC_HIGH_REGS] = { 0u, 0u, 0u, 0u };
            uint32_t first = (reg - base) / 4u * RO_POC_HIGH_PER_REG;
            uint32_t r;

            for (r = 0u; r < regs; r++)
                (void)ro_job_value(job, base + r * 4u, &high[r]);
            *mpp_reg = reg;
            *has = ro_job_value(job, reg, &raw);
            for (i = 0u; i < RO_POC_HIGH_PER_REG; i++) {
                uint32_t nib = first + i;
                uint32_t slot = nib / per;
                uint32_t from = map->Map[slot] * per + nib % per;

                out |= ((high[from / RO_POC_HIGH_PER_REG] >>
                         ((from % RO_POC_HIGH_PER_REG) * 4u)) & 0xFu) << (i * 4u);
            }
            *value = out;
            return 1;
        }
    }
    return 0;
}

/* 一行里的槽配对表：按我方槽号升序列出每个有效槽对到的 MPP 槽，空字符串表示没有有效槽。
 * REFMAP 与 REFLT 两行的这一段由同一个函数写，两行因此逐字相同。 */
static void ro_ref_slot_pairs(char *buf, size_t cap, const RoRefSlotMap *map)
{
    size_t len;
    uint32_t i;
    int first = 1;

    buf[0] = '\0';
    for (i = 0u; i < RO_REF_SLOTS; i++) {
        if (!(map->OursValid & (1u << i)))
            continue;
        len = strlen(buf);
        snprintf(buf + len, cap - len, "%s%u->%u", first ? "" : ",", (unsigned)i,
                 (unsigned)map->Map[i]);
        first = 0;
    }
}

/* 一行 REFMAP（只在 -v 写）：这一帧按 POC 配对后的槽，列出我方每个有效槽对到的 MPP 槽。 */
static void ro_refmap_line(char *line, size_t cap, const char *name, int frame,
                           const RoRefSlotMap *map)
{
    size_t len;

    snprintf(line, cap, "REFMAP %s frame %d ours->mpp=", name, frame);
    len = strlen(line);
    ro_ref_slot_pairs(line + len, cap - len, map);
}

/* 参考槽配对的标识：寄存器侧与按参考槽编号的私有表位域共用。 */
static const char *ro_ref_slot_id(const RoRefSlotMap *map)
{
    return map->Format == 0 ? RO_KNOWN_HEVC_REF_SLOT_ORDER_ID : RO_KNOWN_H264_REF_SLOT_ORDER_ID;
}

/* 判定类别是否是"相同"的三类之一。 */
static int ro_cmp_class_same(int cls)
{
    return cls == RO_CMP_EQUAL || cls == RO_CMP_ABSENT_ZERO || cls == RO_CMP_ADDR_OK;
}

/* 一帧里提交帧的个数：有写表条目的帧，跳过 not submitted 的项。 */
static int ro_dump_submitted(const RoDumpSeg *seg)
{
    int count = 0;
    int i;

    for (i = 0; i < seg->Count; i++) {
        if (seg->Frames[i].Count > 0 && !seg->Frames[i].NotSubmitted)
            count++;
    }
    return count;
}

/* 一段出现过的图像号，按升序；含只有要点行、没有写表的图像。返回幅数。 */
static int ro_dump_pictures(const RoDumpSeg *seg, RoCmpPicture *pictures, int cap)
{
    int count = 0;
    int i;
    int j;

    for (i = 0; i < seg->Count && count < cap; i++) {
        RoCmpPicture one;

        one.Label = seg->Frames[i].Label;
        one.HasTable = (seg->Frames[i].Count > 0 && !seg->Frames[i].NotSubmitted) ? 1 : 0;
        for (j = count; j > 0 && pictures[j - 1].Label > one.Label; j--)
            pictures[j] = pictures[j - 1];
        pictures[j] = one;
        count++;
    }
    return count;
}

/* 图像号对应的那一帧；没有时返回 NULL。 */
static const RoDumpFrame *ro_dump_picture_frame(const RoDumpSeg *seg, int label)
{
    int i;

    for (i = 0; i < seg->Count; i++) {
        if (seg->Frames[i].Label == label)
            return &seg->Frames[i];
    }
    return NULL;
}

/* 一处比较结果按六类计数；已知差异与布局差异只在 -v 时写 DIFF 行，未解释的差异总是
 * 写。class_name 是 value、addr 或 addrflag。 */
static void ro_cmp_record(RoCmpStats *stats, const RoCmpJudge *judge, const char *name,
                          int frame_no, uint32_t offset, const char *class_name, int mpp_has,
                          uint32_t mpp, int ours_has, uint32_t ours, int verbose, RoCmpSink *out)
{
    char line[768];

    stats->Compared++;
    switch (judge->Class) {
    case RO_CMP_EQUAL:
        stats->Equal++;
        return;
    case RO_CMP_ABSENT_ZERO:
        stats->AbsentZero++;
        return;
    case RO_CMP_ADDR_OK:
        stats->AddrOk++;
        return;
    case RO_CMP_KNOWN:
        stats->Known++;
        break;
    case RO_CMP_LAYOUT:
        stats->Layout++;
        break;
    default:
        stats->Unknown++;
        break;
    }

    if (judge->Class != RO_CMP_UNKNOWN && (!verbose || !out))
        return;
    ro_cmp_diff_line(line, sizeof(line), name, frame_no, offset, class_name, mpp_has, mpp,
                     ours_has, ours, judge->Known, judge->Layout);
    ro_cmp_sink_line(out, line);
}

/* 表规格里的一项：按单元、格式与表名找；没有时返回 NULL。 */
static const RoTableSpec *ro_table_spec(int unit, int format, const char *name)
{
    int i;

    for (i = 0; i < RO_TABLE_SPEC_COUNT; i++) {
        const RoTableSpec *spec = &k_ro_table_specs[i];

        if (spec->Unit == unit && spec->Format == format && strcmp(spec->Name, name) == 0)
            return spec;
    }
    return NULL;
}

/* 一个作业的捕获里的一张表：按表名找；没有时返回 NULL。 */
static const RoJobTable *ro_job_table(const RoJob *job, const char *name)
{
    int i;

    if (!job)
        return NULL;
    for (i = 0; i < job->TableCount; i++) {
        if (job->Tables[i].Name && strcmp(job->Tables[i].Name, name) == 0)
            return &job->Tables[i];
    }
    return NULL;
}

/* 已知内存差异表里盖住这个字节的一项：单元、格式与表名相同，字节落在区间之内。
 * 没有时返回 NULL。 */
static const RoKnownMem *ro_known_mem_cover(const RoKnownMem *known, int count, int unit,
                                             int format, const char *table, uint32_t offset)
{
    int i;

    for (i = 0; known && i < count; i++) {
        const RoKnownMem *item = &known[i];

        if (item->Unit != unit || item->Format != format || !item->Table ||
            strcmp(item->Table, table) != 0)
            continue;
        if (!item->Id || !item->Id[0])
            continue;
        if (offset < item->Start || offset - item->Start >= item->Length)
            continue;
        return item;
    }
    return NULL;
}

/* 我方在一项的整个区间里是否全为 0。区间越出 length 时按不成立处理。 */
static int ro_known_mem_ours_zero(const RoKnownMem *item, const uint8_t *ours, uint32_t length)
{
    uint32_t k;

    if (item->Start > length || item->Length > length - item->Start)
        return 0;
    for (k = 0; k < item->Length; k++) {
        if (ours[item->Start + k] != 0u)
            return 0;
    }
    return 1;
}

/* 内存已知项对区间里一个字节放通的位：条件全部成立时是字节掩码（0 按 0xFF），否则 0。
 * 条件：带 RO_KNOWN_MEM_F_OURS_ZERO 时我方在这一项的整个区间里全为 0（按项判断，不按
 * 字节：我方写了这一项、只是有几个字节为 0 时，整项仍受比较，写短的集合不被盖住）；
 * 带 RO_KNOWN_MEM_F_COND 时同一帧两边的寄存器满足条件；带 RO_KNOWN_MEM_F_TCOND 时同一
 * 张表第 TCondByte 字节两边都满足条件（字节在 length 之外时不成立）。带未定义的标志位
 * 时不放通。 */
static uint32_t ro_known_mem_allow(const RoKnownMem *item, const uint8_t *mpp, const uint8_t *ours,
                                   uint32_t length, const RoDumpFrame *frame, const RoJob *job)
{
    if (item->Flags & ~RO_KNOWN_MEM_F_ALL)
        return 0u;
    if ((item->Flags & RO_KNOWN_MEM_F_OURS_ZERO) && !ro_known_mem_ours_zero(item, ours, length))
        return 0u;
    if ((item->Flags & RO_KNOWN_MEM_F_COND) &&
        !ro_reg_cond(item->CondOffset, item->CondMask, item->CondValue, frame, job))
        return 0u;
    if (item->Flags & RO_KNOWN_MEM_F_TCOND) {
        uint32_t t = item->TCondByte;

        if (t >= length || (mpp[t] & item->TCondMask) != item->TCondValue ||
            (ours[t] & item->TCondMask) != item->TCondValue)
            return 0u;
    }
    return item->ByteMask ? (item->ByteMask & 0xFFu) : 0xFFu;
}

/* 核对一段的内存表输入：块图写在这一段的第一张表之前、块不重叠；每张表的十六进制
 * 行连续、字节数等于表头写的字节数、CRC32 等于表头写的值。
 *
 * 返回 1 = 通过；0 = 工具错误（Why 写原因）。原因里的帧号用 -dump 里的帧号（标签），
 * 便于在输入文件里定位；比较结果行里的帧号用比较序号（与 DIFF 行相同）。 */
static int ro_cmp_mem_input(const RoDumpSeg *dumped, char *why, size_t cap)
{
    int i;
    int j;
    int f;

    if (dumped->MapAfterTable) {
        ro_cmp_why(why, cap, "the block map comes after the first table of the segment");
        return 0;
    }
    for (i = 0; i < dumped->BlockCount; i++) {
        for (j = i + 1; j < dumped->BlockCount; j++) {
            uint64_t a0 = dumped->Blocks[i].Gpu;
            uint64_t a1 = a0 + dumped->Blocks[i].Size;
            uint64_t b0 = dumped->Blocks[j].Gpu;
            uint64_t b1 = b0 + dumped->Blocks[j].Size;

            if (a0 < b1 && b0 < a1) {
                ro_cmp_why(why, cap, "blocks %s and %s overlap", dumped->Blocks[i].Name,
                           dumped->Blocks[j].Name);
                return 0;
            }
        }
    }
    for (f = 0; f < dumped->Count; f++) {
        const RoDumpFrame *frame = &dumped->Frames[f];

        for (i = 0; i < frame->TableCount; i++) {
            const RoDumpTable *table = &frame->Tables[i];
            uint32_t crc;

            if (table->HexBad) {
                ro_cmp_why(why, cap, "frame %d table %s: %s", frame->Label, table->Name,
                           table->BadWhy);
                return 0;
            }
            if (!table->HasHeader) {
                ro_cmp_why(why, cap, "frame %d table %s: the table has no header line",
                           frame->Label, table->Name);
                return 0;
            }
            if (table->DataLen != table->Bytes) {
                ro_cmp_why(why, cap, "frame %d table %s: %u bytes in the hex lines, header says %u",
                           frame->Label, table->Name, (unsigned)table->DataLen,
                           (unsigned)table->Bytes);
                return 0;
            }
            crc = ro_crc32(table->Data, table->DataLen);
            if (crc != table->Crc) {
                ro_cmp_why(why, cap,
                           "frame %d table %s: crc 0x%08X in the header, 0x%08X over the hex lines",
                           frame->Label, table->Name, (unsigned)table->Crc, (unsigned)crc);
                return 0;
            }
        }
    }
    return 1;
}

/* 十六进制字节串：大写，每字节两位。 */
static void ro_cmp_mem_hex(char *out, size_t cap, const uint8_t *data, uint32_t from, uint32_t count)
{
    size_t len = 0;
    uint32_t i;

    for (i = 0; i < count && len + 3u < cap; i++)
        len += (size_t)snprintf(out + len, cap - len, "%02X", (unsigned)data[from + i]);
    if (cap > 0)
        out[len] = '\0';
}

/* 一行 MEMDIFF：first 是首个不同的字节，count 是不同的字节数，mpp= 与 ours= 是两边
 * 从 first 起的 16 个字节（到表尾为止）。known 非空时行尾加 known=<标识>。 */
static void ro_cmp_mem_diff_line(char *line, size_t cap, const char *name, int frame,
                                 const char *table, uint32_t first, uint32_t count,
                                 const uint8_t *mpp, const uint8_t *ours, uint32_t length,
                                 const char *known)
{
    char mpp_text[64];
    char ours_text[64];
    uint32_t n = length - first;

    if (n > 16u)
        n = 16u;
    ro_cmp_mem_hex(mpp_text, sizeof(mpp_text), mpp, first, n);
    ro_cmp_mem_hex(ours_text, sizeof(ours_text), ours, first, n);

    snprintf(line, cap, "MEMDIFF %s frame %d table %s first=0x%X bytes=%u mpp=%s ours=%s", name,
             frame, table, (unsigned)first, (unsigned)count, mpp_text, ours_text);
    if (known && known[0])
        snprintf(line + strlen(line), cap - strlen(line), " known=%s", known);
}

/* 一行 MEMRANGE：一段连续不同的字节。 */
static void ro_cmp_mem_range_line(char *line, size_t cap, const char *name, int frame,
                                  const char *table, uint32_t start, uint32_t count)
{
    snprintf(line, cap, "MEMRANGE %s frame %d table %s +0x%X len=%u", name, frame, table,
             (unsigned)start, (unsigned)count);
}

/* 一行 MEMSKIP：只有一边有这张表。side 是 mpp 或 ours。 */
static void ro_cmp_mem_skip_line(char *line, size_t cap, const char *name, int frame,
                                 const char *table, const char *side)
{
    snprintf(line, cap, "MEMSKIP %s frame %d table %s: %s only", name, frame, table, side);
}

/* 没有块图与表时写的一行原因。 */
static void ro_cmp_nomem_line(char *line, size_t cap)
{
    snprintf(line, cap,
             "NOMEM: the dump has no DUMPMAP/DUMPMEM lines; tables and offsets are not compared");
}

/* ---- HEVC 片头帧间预测的参考集（rps 表的 st[RefRpsIdx]） ---------------------------------------------------- */

/* rps 表里第 0 个短期集合的起点与每个集合的字节数（hevc/reference.md 第 7.1 节：32 个 4 字节的
 * 长期项之后是 64 个 48 字节的短期集合）。 */
#define RO_RPS_ST_BASE  128u
#define RO_RPS_ST_BYTES 48u
#define RO_RPS_ST_SETS  64u

/* 规则的判定结果；RPSPRED 行的 result= 取 k_ro_rps_result_names 里同一下标的名字。 */
#define RO_RPS_SAME    0
#define RO_RPS_COUNT   1  /* 条件 1：一边的负数项数加正数项数不等于 num_delta */
#define RO_RPS_PADDING 2  /* 条件 1：一边第 num_delta 组之后的位不全为 0 */
#define RO_RPS_DIFFER  3  /* 条件 3：两边推出的集合不同 */
#define RO_RPS_DUMP    4  /* 条件 4：推出的集合与 DUMPRPS 的 s0、s1 不同 */

static const char *const k_ro_rps_result_names[] = { "same", "count", "padding", "differ", "dump" };

/* 从一个集合的 48 字节里取第 pos 位起的 n 位（n 不超过 16）：位从字节的低位数起。 */
static uint32_t ro_rps_bits(const uint8_t *set, uint32_t pos, uint32_t n)
{
    uint32_t v = 0;
    uint32_t i;

    for (i = 0; i < n; i++)
        v |= (uint32_t)((set[(pos + i) / 8u] >> ((pos + i) % 8u)) & 1u) << i;
    return v;
}

/* 按 hevc/reference.md 第 7.1 节解开一个短期集合：第 0～3 位负数项数、第 4～7 位正数项数，
 * 之后 15 组"16 位有符号 delta POC + 1 位用于本帧"，负数项在前。项数之和不等于 num_delta 时
 * 返回 RO_RPS_COUNT；第 num_delta 组之后的各组与第 263～383 位（对齐与补位）不全为 0 时返回
 * RO_RPS_PADDING；否则返回 RO_RPS_SAME，集合写进 out。 */
static int ro_rps_unpack(const uint8_t *set, uint32_t num_delta, RoRpsSet *out)
{
    uint32_t pos;
    uint32_t i;

    memset(out, 0, sizeof(*out));
    out->NumNeg = ro_rps_bits(set, 0u, 4u);
    out->NumPos = ro_rps_bits(set, 4u, 4u);
    if (out->NumNeg + out->NumPos != num_delta)
        return RO_RPS_COUNT;
    for (i = 0; i < num_delta; i++) {
        uint32_t raw = ro_rps_bits(set, 8u + 17u * i, 16u);
        int32_t delta = (raw & 0x8000u) ? (int32_t)raw - 0x10000 : (int32_t)raw;
        uint8_t used = (uint8_t)ro_rps_bits(set, 8u + 17u * i + 16u, 1u);

        if (i < out->NumNeg) {
            out->DeltaS0[i] = delta;
            out->UsedS0[i] = used;
        } else {
            out->DeltaS1[i - out->NumNeg] = delta;
            out->UsedS1[i - out->NumNeg] = used;
        }
    }
    for (pos = 8u + 17u * num_delta; pos < RO_RPS_ST_BYTES * 8u; pos++) {
        if (ro_rps_bits(set, pos, 1u))
            return RO_RPS_PADDING;
    }
    return RO_RPS_SAME;
}

/* H.265 式 (7-61)(7-62)：由源集合 ref
 * （RefRpsIdx 的候选集合）、deltaRps 与 j = 0..NumDeltaPocs[RefRpsIdx] 的 used_by_curr_pic_flag、
 * use_delta_flag 推出本帧的候选集合 out。六段循环逐段照规范原文写，不调用探针的同名推导：
 * 两份独立的实现互相核对。项数不超过 NumDeltaPocs + 1（不超过 16）。 */
static void ro_rps_predict(const RoRpsSet *ref, int32_t delta_rps, const uint8_t *used,
                           const uint8_t *use_delta, RoRpsSet *out)
{
    uint32_t num_delta = ref->NumNeg + ref->NumPos;  /* NumDeltaPocs[ RefRpsIdx ] */
    uint32_t i;
    int j;

    memset(out, 0, sizeof(*out));
    /* (7-61) 第 1 段：j = NumPositivePics[RefRpsIdx] - 1 .. 0，dPoc = DeltaPocS1[RefRpsIdx][j] + deltaRps。 */
    i = 0;
    for (j = (int)ref->NumPos - 1; j >= 0; j--) {
        int32_t dpoc = ref->DeltaS1[j] + delta_rps;

        if (dpoc < 0 && use_delta[ref->NumNeg + (uint32_t)j]) {
            out->DeltaS0[i] = dpoc;
            out->UsedS0[i++] = used[ref->NumNeg + (uint32_t)j];
        }
    }
    /* (7-61) 第 2 段：deltaRps < 0 且 use_delta_flag[NumDeltaPocs[RefRpsIdx]] 时取 deltaRps 本身。 */
    if (delta_rps < 0 && use_delta[num_delta]) {
        out->DeltaS0[i] = delta_rps;
        out->UsedS0[i++] = used[num_delta];
    }
    /* (7-61) 第 3 段：j = 0 .. NumNegativePics[RefRpsIdx] - 1，dPoc = DeltaPocS0[RefRpsIdx][j] + deltaRps。 */
    for (j = 0; j < (int)ref->NumNeg; j++) {
        int32_t dpoc = ref->DeltaS0[j] + delta_rps;

        if (dpoc < 0 && use_delta[j]) {
            out->DeltaS0[i] = dpoc;
            out->UsedS0[i++] = used[j];
        }
    }
    out->NumNeg = i;
    /* (7-62) 第 1 段：j = NumNegativePics[RefRpsIdx] - 1 .. 0，dPoc = DeltaPocS0[RefRpsIdx][j] + deltaRps。 */
    i = 0;
    for (j = (int)ref->NumNeg - 1; j >= 0; j--) {
        int32_t dpoc = ref->DeltaS0[j] + delta_rps;

        if (dpoc > 0 && use_delta[j]) {
            out->DeltaS1[i] = dpoc;
            out->UsedS1[i++] = used[j];
        }
    }
    /* (7-62) 第 2 段：deltaRps > 0 且 use_delta_flag[NumDeltaPocs[RefRpsIdx]] 时取 deltaRps 本身。 */
    if (delta_rps > 0 && use_delta[num_delta]) {
        out->DeltaS1[i] = delta_rps;
        out->UsedS1[i++] = used[num_delta];
    }
    /* (7-62) 第 3 段：j = 0 .. NumPositivePics[RefRpsIdx] - 1，dPoc = DeltaPocS1[RefRpsIdx][j] + deltaRps。 */
    for (j = 0; j < (int)ref->NumPos; j++) {
        int32_t dpoc = ref->DeltaS1[j] + delta_rps;

        if (dpoc > 0 && use_delta[ref->NumNeg + (uint32_t)j]) {
            out->DeltaS1[i] = dpoc;
            out->UsedS1[i++] = used[ref->NumNeg + (uint32_t)j];
        }
    }
    out->NumPos = i;
}

/* 两个候选集合逐项相同：两个方向的项数、次序与每项的 DeltaPoc 与 UsedByCurrPic。 */
static int ro_rps_set_equal(const RoRpsSet *a, const RoRpsSet *b)
{
    uint32_t i;

    if (a->NumNeg != b->NumNeg || a->NumPos != b->NumPos)
        return 0;
    for (i = 0; i < a->NumNeg; i++) {
        if (a->DeltaS0[i] != b->DeltaS0[i] || a->UsedS0[i] != b->UsedS0[i])
            return 0;
    }
    for (i = 0; i < a->NumPos; i++) {
        if (a->DeltaS1[i] != b->DeltaS1[i] || a->UsedS1[i] != b->UsedS1[i])
            return 0;
    }
    return 1;
}

/* 集合的文字：<s0>/<s1>，每半与 DUMPRPS 的 s0=、s1= 同形（<DeltaPoc>:<UsedByCurrPic>，逗号分隔，
 * 空集写 -）；set 为 NULL（这一边的表解不开）时写 ?。 */
static void ro_rps_set_text(char *out, size_t cap, const RoRpsSet *set)
{
    size_t len = 0;
    uint32_t i;

    out[0] = '\0';
    if (!set) {
        snprintf(out, cap, "?");
        return;
    }
    if (set->NumNeg == 0)
        len += (size_t)snprintf(out + len, cap - len, "-");
    for (i = 0; i < set->NumNeg && len < cap; i++)
        len += (size_t)snprintf(out + len, cap - len, "%s%d:%u", i ? "," : "", (int)set->DeltaS0[i],
                                (unsigned)set->UsedS0[i]);
    if (len < cap)
        len += (size_t)snprintf(out + len, cap - len, "/");
    if (set->NumPos == 0 && len < cap)
        len += (size_t)snprintf(out + len, cap - len, "-");
    for (i = 0; i < set->NumPos && len < cap; i++)
        len += (size_t)snprintf(out + len, cap - len, "%s%d:%u", i ? "," : "", (int)set->DeltaS1[i],
                                (unsigned)set->UsedS1[i]);
}

/* 帧间预测参考集一条规则的四个条件（docs/video/testing/reg-oracle/design.md 的"HEVC 片头帧间预测的参考集"）：两边的
 * st[RefRpsIdx] 都按第 7.1 节解得开（条件 1）；两边各按 7.4.8 推出本帧候选集合（条件 2），两者
 * 逐项相同（条件 3），且与探针的 DUMPRPS 集合逐项相同（条件 4）。按次序返回第一个不成立的条件
 * （RO_RPS_COUNT 等），全部成立时返回 RO_RPS_SAME。line 非 NULL 时写一行 RPSPRED。 */
static int ro_rps_pred_judge(const RoDumpRps *rps, const uint8_t *mpp_set, const uint8_t *ours_set,
                             const char *seg_name, int frame_no, char *line, size_t cap)
{
    RoRpsSet mpp_ref;
    RoRpsSet ours_ref;
    RoRpsSet mpp_out;
    RoRpsSet ours_out;
    int mpp_rc = ro_rps_unpack(mpp_set, rps->NumDelta, &mpp_ref);
    int ours_rc = ro_rps_unpack(ours_set, rps->NumDelta, &ours_ref);
    int result;

    if (mpp_rc == RO_RPS_SAME)
        ro_rps_predict(&mpp_ref, rps->DeltaRps, rps->Used, rps->UseDelta, &mpp_out);
    if (ours_rc == RO_RPS_SAME)
        ro_rps_predict(&ours_ref, rps->DeltaRps, rps->Used, rps->UseDelta, &ours_out);

    if (mpp_rc == RO_RPS_COUNT || ours_rc == RO_RPS_COUNT)
        result = RO_RPS_COUNT;
    else if (mpp_rc != RO_RPS_SAME || ours_rc != RO_RPS_SAME)
        result = RO_RPS_PADDING;
    else if (!ro_rps_set_equal(&mpp_out, &ours_out))
        result = RO_RPS_DIFFER;
    else if (!ro_rps_set_equal(&mpp_out, &rps->Set))
        result = RO_RPS_DUMP;
    else
        result = RO_RPS_SAME;

    if (line) {
        char mpp_text[192];
        char ours_text[192];
        char dump_text[192];

        ro_rps_set_text(mpp_text, sizeof(mpp_text), mpp_rc == RO_RPS_SAME ? &mpp_out : NULL);
        ro_rps_set_text(ours_text, sizeof(ours_text), ours_rc == RO_RPS_SAME ? &ours_out : NULL);
        ro_rps_set_text(dump_text, sizeof(dump_text), &rps->Set);
        snprintf(line, cap, "RPSPRED %s frame %d: ref_rps_idx=%u result=%s mpp=%s ours=%s dump=%s",
                 seg_name, frame_no, (unsigned)rps->RefRpsIdx, k_ro_rps_result_names[result],
                 mpp_text, ours_text, dump_text);
    }
    return result;
}

/* ---- HEVC 片头用 SPS 下标时 st[idx] 的 Foll 项（rps 表里我方唯一一组非 0 的 st[k]） ------------------------ */

/* 规则的判定结果；RPSFOLL 行的 result= 取 k_ro_foll_result_names 里同一下标的名字。 */
#define RO_FOLL_SAME    0
#define RO_FOLL_SINGLE  1  /* 条件 1：我方 st[0..63] 不是恰有一组非 0 */
#define RO_FOLL_PADDING 2  /* 条件 2：一边的项数之和大于 15，或项之后的位不全为 0 */
#define RO_FOLL_DIFFER  3  /* 条件 3：我方的 S0、S1 不是 MPP 的 S0、S1 的保序子序列 */
#define RO_FOLL_USED    4  /* 条件 4：MPP 没有配上的项里有"用于本帧"的项 */

static const char *const k_ro_foll_result_names[] = { "same", "single", "padding", "differ", "used" };

/* 按集合自己的负数项数与正数项数解开 48 字节：项数之和大于 15（表只有 15 组）时返回
 * RO_RPS_PADDING，否则返回 ro_rps_unpack 的结果。 */
static int ro_rps_unpack_own(const uint8_t *set, RoRpsSet *out)
{
    uint32_t num = ro_rps_bits(set, 0u, 4u) + ro_rps_bits(set, 4u, 4u);

    if (num > RO_RPS_MAX_PICS - 1u) {
        memset(out, 0, sizeof(*out));
        return RO_RPS_PADDING;
    }
    return ro_rps_unpack(set, num, out);
}

/* 一个方向上 ours 的各项是 mpp 的保序子序列（配上的项 DeltaPoc 与 UsedByCurrPic 都相同），并且
 * mpp 里没有配上的项"用于本帧"位全为 0。不是子序列时返回 RO_FOLL_DIFFER，没配上的项里有用于本帧
 * 的项时返回 RO_FOLL_USED，否则返回 RO_FOLL_SAME。各集合里的 DeltaPoc 严格单调，按次序取第一个
 * 相同的项配对即可。 */
static int ro_rps_foll_half(const int32_t *mpp_delta, const uint8_t *mpp_used, uint32_t mpp_count,
                            const int32_t *ours_delta, const uint8_t *ours_used, uint32_t ours_count)
{
    uint32_t i;
    uint32_t j = 0;
    int used_left = 0;

    for (i = 0; i < mpp_count; i++) {
        if (j < ours_count && mpp_delta[i] == ours_delta[j] && mpp_used[i] == ours_used[j])
            j++;
        else if (mpp_used[i])
            used_left = 1;
    }
    if (j != ours_count)
        return RO_FOLL_DIFFER;
    return used_left ? RO_FOLL_USED : RO_FOLL_SAME;
}

/* 我方 rps 表的 st[k] 整组不全为 0。 */
static int ro_rps_st_nonzero(const uint8_t *ours, uint32_t k)
{
    const uint8_t *set = ours + RO_RPS_ST_BASE + RO_RPS_ST_BYTES * k;
    uint32_t b;

    for (b = 0; b < RO_RPS_ST_BYTES; b++) {
        if (set[b])
            return 1;
    }
    return 0;
}

/* SPS 下标集合的 Foll 项一条规则的四个条件（design.md 的"HEVC 片头用 SPS 下标时的 Foll 项"；
 * 判定的依据是 docs/video/decode-regs/hevc/reference.md 第 7.3 节"片头用 SPS 下标"一条：st[idx]
 * 只需用于本帧的项）：我方 st[0..63] 恰有一组非 0（条件 1）；两边这一组都按第 7.1 节解得开
 * （条件 2）；我方的 S0、S1 是 MPP 的 S0、S1 的保序子序列（条件 3）；MPP 没有配上的项都不用于
 * 本帧（条件 4）。按次序返回第一个不成立的条件，全部成立时返回 RO_FOLL_SAME。两张表都至少有
 * 64 个短期集合（3,200 字节）。line 非 NULL 时写一行 RPSFOLL：st= 是我方第一组非 0 的下标
 * （没有时为 64），两边的集合按 ro_rps_set_text 的写法，解不开或条件 1 不成立时写 ?。 */
static int ro_rps_foll_judge(const uint8_t *mpp, const uint8_t *ours, const char *seg_name,
                             int frame_no, char *line, size_t cap)
{
    RoRpsSet mpp_set;
    RoRpsSet ours_set;
    uint32_t nonzero = 0;
    uint32_t first = RO_RPS_ST_SETS;
    uint32_t k;
    int mpp_rc = RO_RPS_PADDING;
    int ours_rc = RO_RPS_PADDING;
    int result;

    for (k = 0; k < RO_RPS_ST_SETS; k++) {
        if (ro_rps_st_nonzero(ours, k)) {
            if (!nonzero)
                first = k;
            nonzero++;
        }
    }

    if (nonzero == 1u) {
        uint32_t start = RO_RPS_ST_BASE + RO_RPS_ST_BYTES * first;

        mpp_rc = ro_rps_unpack_own(mpp + start, &mpp_set);
        ours_rc = ro_rps_unpack_own(ours + start, &ours_set);
    }
    if (nonzero != 1u) {
        result = RO_FOLL_SINGLE;
    } else if (mpp_rc != RO_RPS_SAME || ours_rc != RO_RPS_SAME) {
        result = RO_FOLL_PADDING;
    } else {
        int s0 = ro_rps_foll_half(mpp_set.DeltaS0, mpp_set.UsedS0, mpp_set.NumNeg,
                                  ours_set.DeltaS0, ours_set.UsedS0, ours_set.NumNeg);
        int s1 = ro_rps_foll_half(mpp_set.DeltaS1, mpp_set.UsedS1, mpp_set.NumPos,
                                  ours_set.DeltaS1, ours_set.UsedS1, ours_set.NumPos);

        /* 条件 3 先于条件 4：两个方向任一不是子序列都按 differ。 */
        if (s0 == RO_FOLL_DIFFER || s1 == RO_FOLL_DIFFER)
            result = RO_FOLL_DIFFER;
        else if (s0 == RO_FOLL_USED || s1 == RO_FOLL_USED)
            result = RO_FOLL_USED;
        else
            result = RO_FOLL_SAME;
    }

    if (line) {
        char mpp_text[192];
        char ours_text[192];

        ro_rps_set_text(mpp_text, sizeof(mpp_text), mpp_rc == RO_RPS_SAME ? &mpp_set : NULL);
        ro_rps_set_text(ours_text, sizeof(ours_text), ours_rc == RO_RPS_SAME ? &ours_set : NULL);
        snprintf(line, cap, "RPSFOLL %s frame %d: st=%u result=%s mpp=%s ours=%s", seg_name,
                 frame_no, (unsigned)first, k_ro_foll_result_names[result], mpp_text, ours_text);
    }
    return result;
}

/* ---- H.264 两张私有表按参考槽编号的位域 ---------------------------------------------------------------------------- */

/* rps 表的打包（H.264 的接口文档第 7.1 节）：位 0～255 是十六个 DPB 下标的 frame_num 折算值
 * （每格 16 位），位 256～287 是两个 16 位的 0，位 288～959 是 P、B0、B1 三张初始参考表（每张
 * 32 项、每项 7 位：bit0～3 DPB 下标、bit4 有效、bit5 底场、bit6 层号），位 960～1023 补齐为
 * 0。整份打包 120 字节、补齐到 128 字节，段里其后的字节不写。
 *
 * 两边给同一张图编的 DPB 下标可以不同（我方是解码探针的定位置 DPB，MPP 是自己的 DPB 数组），
 * 而三张表的项按 H.264 8.2.4.2 排的是同一组参考、同一层次序。比较器因此按项的位置把两边的
 * DPB 下标对起来，再把 MPP 的整张表换算到我方的下标空间：位 0～255 按对上的下标搬，三张表的
 * 每一项把下标换成我方的下标。 */
#define RO_H264_RPS_PACKED_BYTES   128u
#define RO_H264_RPS_LIST_BITS      288u
#define RO_H264_RPS_LIST_SETS      3u
#define RO_H264_RPS_LIST_ITEMS     32u
#define RO_H264_RPS_ITEM_BITS      7u
#define RO_H264_RPS_ITEM_VALID     0x10u
#define RO_H264_RPS_ITEM_BOTTOM    0x20u
#define RO_H264_RPS_ITEM_LAYER     0x40u
#define RO_H264_RPS_ITEM_INDEX     0x0Fu
#define RO_H264_RPS_FRAME_NUM_BITS 16u

/* spspps 表（H.264 的接口文档第 1、3 节）：256 格、每格 48 字节，PPS 的位 88～103 是十六个
 * 参考槽的长期参考位图（第 i 位对 RefFrameList[i]），落在每格的第 43、44 字节。 */
#define RO_H264_SPSPPS_GRID_BYTES  48u
#define RO_H264_SPSPPS_GRID_COUNT  256u
#define RO_H264_SPSPPS_LT_OFFSET   43u
#define RO_H264_SPSPPS_LT_BITS     16u

/* 从 buf 的位 start 起取 width 位：位从首字节的 bit0 数起，与 H.264 的打包一致。 */
static uint32_t ro_h264_get_bits(const uint8_t *buf, uint32_t start, uint32_t width)
{
    uint32_t value = 0u;
    uint32_t i;

    for (i = 0u; i < width; i++) {
        uint32_t bit = start + i;

        value |= (uint32_t)((buf[bit / 8u] >> (bit % 8u)) & 1u) << i;
    }
    return value;
}

/* 把 value 的低 width 位写回 buf 的位 start 起。 */
static void ro_h264_put_bits(uint8_t *buf, uint32_t start, uint32_t width, uint32_t value)
{
    uint32_t i;

    for (i = 0u; i < width; i++) {
        uint32_t bit = start + i;
        uint8_t mask = (uint8_t)(1u << (bit % 8u));

        if (((value >> i) & 1u) != 0u)
            buf[bit / 8u] |= mask;
        else
            buf[bit / 8u] &= (uint8_t)~mask;
    }
}

/* 一边的 rps 表解开的内容：十六个 DPB 下标的 frame_num 折算值，三张初始参考表的项数与每一项
 * 的七个位。 */
typedef struct RoH264RpsSide {
    uint32_t FrameNum[RO_REF_SLOTS];
    uint32_t Count[RO_H264_RPS_LIST_SETS];
    uint32_t Item[RO_H264_RPS_LIST_SETS][RO_H264_RPS_LIST_ITEMS];
} RoH264RpsSide;

/* 解一边的 rps 表。下面任一条成立时返回 0（不换算，照旧逐字节比）：少于 128 字节、位 256～287
 * 不为 0、位 960～1023 不为 0、有效位为 0 的项不全为 0、某项的下标不小于 16。 */
static int ro_h264_rps_decode(const uint8_t *buf, uint32_t length, RoH264RpsSide *side)
{
    uint32_t set;
    uint32_t k;
    uint32_t i;

    memset(side, 0, sizeof(*side));
    if (length < RO_H264_RPS_PACKED_BYTES)
        return 0;
    if (ro_h264_get_bits(buf, 256u, 16u) != 0u || ro_h264_get_bits(buf, 272u, 16u) != 0u)
        return 0;
    for (i = RO_H264_RPS_PACKED_BYTES - 8u; i < RO_H264_RPS_PACKED_BYTES; i++) {
        if (buf[i] != 0u)
            return 0;
    }
    for (i = 0u; i < RO_REF_SLOTS; i++)
        side->FrameNum[i] = ro_h264_get_bits(buf, i * RO_H264_RPS_FRAME_NUM_BITS,
                                            RO_H264_RPS_FRAME_NUM_BITS);
    for (set = 0u; set < RO_H264_RPS_LIST_SETS; set++) {
        uint32_t base = RO_H264_RPS_LIST_BITS +
                        set * RO_H264_RPS_LIST_ITEMS * RO_H264_RPS_ITEM_BITS;

        for (k = 0u; k < RO_H264_RPS_LIST_ITEMS; k++) {
            uint32_t item = ro_h264_get_bits(buf, base + k * RO_H264_RPS_ITEM_BITS,
                                             RO_H264_RPS_ITEM_BITS);

            if ((item & RO_H264_RPS_ITEM_VALID) == 0u) {
                if (item != 0u)
                    return 0;
                continue;
            }
            if ((item & RO_H264_RPS_ITEM_INDEX) >= RO_REF_SLOTS)
                return 0;
            side->Item[set][side->Count[set]] = item;
            side->Count[set]++;
        }
    }
    return 1;
}

/* 一行 REFDPB（只在 -v 写）：这一帧 rps 表的 DPB 下标配对，列出我方每个对上的下标对到的
 * MPP 下标；map[i] 不小于 16 表示我方下标 i 没有对上。 */
static void ro_refdpb_line(char *line, size_t cap, const char *name, int frame,
                           const uint32_t *map)
{
    size_t len;
    uint32_t i;
    int first = 1;

    snprintf(line, cap, "REFDPB %s frame %d ours->mpp=", name, frame);
    for (i = 0u; i < RO_REF_SLOTS; i++) {
        if (map[i] >= RO_REF_SLOTS)
            continue;
        len = strlen(line);
        snprintf(line + len, cap - len, "%s%u->%u", first ? "" : ",", (unsigned)i,
                 (unsigned)map[i]);
        first = 0;
    }
}

/* H.264 rps 表的 DPB 下标换算：三张初始参考表逐项都是同一张图（项的位置相同、底场位与层号
 * 相同），只是两边给同一张图编的 DPB 下标不同。按项的位置把我方的下标对到 MPP 的下标，再把
 * MPP 的整张表换算到我方的下标空间写进 mapped（首 128 字节），-v 的 REFDPB 行写进 line。
 *
 * 下面任一条不成立时返回 0，这张表照旧逐字节比：两边解不开、三张表的项数不同、同一位置的
 * 底场位或层号不同、下标的对应有冲突（我方一个下标对到两个 MPP 下标或反之）、映射恒等、没有
 * 对上的 DPB 下标有一边不为 0（那一格不可比）、或对上的下标两边的 frame_num 折算值不同。 */
static int ro_h264_rps_map(const uint8_t *mpp, const uint8_t *ours, uint32_t length,
                           const char *seg_name, int frame_no, uint8_t *mapped, char *line,
                           size_t cap)
{
    RoH264RpsSide mpp_side;
    RoH264RpsSide ours_side;
    uint32_t to_mpp[RO_REF_SLOTS];
    uint32_t from_mpp[RO_REF_SLOTS];
    uint32_t set;
    uint32_t k;
    uint32_t i;
    int nonident = 0;

    if (!ro_h264_rps_decode(ours, length, &ours_side) ||
        !ro_h264_rps_decode(mpp, length, &mpp_side))
        return 0;
    for (i = 0u; i < RO_REF_SLOTS; i++) {
        to_mpp[i] = RO_REF_SLOTS;
        from_mpp[i] = RO_REF_SLOTS;
    }
    for (set = 0u; set < RO_H264_RPS_LIST_SETS; set++) {
        if (ours_side.Count[set] != mpp_side.Count[set])
            return 0;
        for (k = 0u; k < ours_side.Count[set]; k++) {
            uint32_t a = ours_side.Item[set][k];
            uint32_t b = mpp_side.Item[set][k];
            uint32_t ia = a & RO_H264_RPS_ITEM_INDEX;
            uint32_t ib = b & RO_H264_RPS_ITEM_INDEX;

            if ((a & (RO_H264_RPS_ITEM_BOTTOM | RO_H264_RPS_ITEM_LAYER)) !=
                (b & (RO_H264_RPS_ITEM_BOTTOM | RO_H264_RPS_ITEM_LAYER)))
                return 0;
            if (to_mpp[ia] != RO_REF_SLOTS && to_mpp[ia] != ib)
                return 0;
            if (from_mpp[ib] != RO_REF_SLOTS && from_mpp[ib] != ia)
                return 0;
            to_mpp[ia] = ib;
            from_mpp[ib] = ia;
        }
    }
    for (i = 0u; i < RO_REF_SLOTS; i++) {
        if (to_mpp[i] >= RO_REF_SLOTS) {
            /* 没有对上的 DPB 下标：两边这一格都必须为空（frame_num 折算值 0）。 */
            if (ours_side.FrameNum[i] != 0u || mpp_side.FrameNum[i] != 0u)
                return 0;
            continue;
        }
        if (ours_side.FrameNum[i] != mpp_side.FrameNum[to_mpp[i]])
            return 0;
        if (to_mpp[i] != i)
            nonident = 1;
    }
    if (!nonident)
        return 0;

    memcpy(mapped, mpp, RO_H264_RPS_PACKED_BYTES);
    for (i = 0u; i < RO_REF_SLOTS; i++) {
        ro_h264_put_bits(mapped, i * RO_H264_RPS_FRAME_NUM_BITS, RO_H264_RPS_FRAME_NUM_BITS,
                         to_mpp[i] < RO_REF_SLOTS ? mpp_side.FrameNum[to_mpp[i]] : 0u);
    }
    for (set = 0u; set < RO_H264_RPS_LIST_SETS; set++) {
        uint32_t base = RO_H264_RPS_LIST_BITS +
                        set * RO_H264_RPS_LIST_ITEMS * RO_H264_RPS_ITEM_BITS;

        for (k = 0u; k < mpp_side.Count[set]; k++) {
            uint32_t item = mpp_side.Item[set][k] & ~RO_H264_RPS_ITEM_INDEX;

            item |= from_mpp[mpp_side.Item[set][k] & RO_H264_RPS_ITEM_INDEX];
            ro_h264_put_bits(mapped, base + k * RO_H264_RPS_ITEM_BITS, RO_H264_RPS_ITEM_BITS,
                             item);
        }
    }
    if (line)
        ro_refdpb_line(line, cap, seg_name, frame_no, to_mpp);
    return 1;
}

/* H.264 spspps 表的一格第 43、44 字节（长期参考位图）换算到我方槽号后的取值：我方槽 i 取
 * MPP 槽 Map[i] 的位。which 是格内偏移（43 或 44）。 */
static uint8_t ro_h264_spspps_lt_byte(const uint8_t *mpp, uint32_t grid, uint32_t which,
                                      const RoRefSlotMap *map)
{
    uint32_t value = (uint32_t)mpp[grid + RO_H264_SPSPPS_LT_OFFSET] |
                     ((uint32_t)mpp[grid + RO_H264_SPSPPS_LT_OFFSET + 1u] << 8);
    uint32_t out = 0u;
    uint32_t i;

    for (i = 0u; i < RO_REF_SLOTS; i++) {
        if (((value >> map->Map[i]) & 1u) != 0u)
            out |= 1u << i;
    }
    return which == RO_H264_SPSPPS_LT_OFFSET ? (uint8_t)(out & 0xFFu) : (uint8_t)(out >> 8);
}

/* 一帧的内存表比较。
 *
 * 我方这一帧的表与 MPP 这一作业的表按表名配对：两边都有表时比规格长度；只有一边有
 * 表时不比、不计数，写一行 MEMSKIP。表头、字节数与 CRC 不符的表由 ro_cmp_mem_input
 * 挡住，这里不再重复核对。
 *
 * Refmap 是这一帧的参考槽映射（ro_ref_slot_map）：H.264 的 spspps 表里按参考槽编号的长期
 * 参考位图按它换算，为 NULL 或映射恒等时不换算。H.264 的 rps 表另按 DPB 下标自己算一次映射
 * （ro_h264_rps_map），与 Refmap 无关。
 *
 * 返回 1 = 完成；0 = 工具错误（Why 写原因）。 */
static int ro_cmp_mem_frame(int unit, int format, const char *seg_name, int frame_no,
                             const RoDumpFrame *frame, const RoJob *job,
                             const RoRefSlotMap *refmap,
                             const RoKnownMem *known, int known_count, int verbose,
                             RoCmpSink *out, RoCmpStats *stats, char *why, size_t cap)
{
    char line[512];
    int i;
    int j;

    for (i = 0; i < frame->TableCount; i++) {
        const RoDumpTable *ours = &frame->Tables[i];
        const RoTableSpec *spec = ro_table_spec(unit, format, ours->Name);
        const RoJobTable *theirs;
        uint32_t length;
        uint32_t diff = 0;
        uint32_t open = 0;
        uint32_t first_diff = 0;
        uint32_t first_open = 0;
        char ids[192];
        char rps_line[640];
        uint32_t rps_start;
        int rps_rule;
        int rps_consulted;
        int rps_result;
        char foll_line[512];
        int foll_rule;
        int foll_consulted;
        int foll_result;
        uint8_t h264_rps[RO_H264_RPS_PACKED_BYTES];
        char h264_rps_line[320];
        int h264_rps_rule;
        int h264_rps_consulted;
        int h264_lt_rule;
        int h264_lt_consulted;
        uint32_t k;

        if (!spec) {
            ro_cmp_why(why, cap, "frame %d table %s: the table is not in the table specification",
                       frame->Label, ours->Name);
            return 0;
        }
        length = spec->Length;
        if (ours->DataLen < length) {
            ro_cmp_why(why, cap, "frame %d table %s: dump has %u bytes, spec needs %u",
                       frame->Label, ours->Name, (unsigned)ours->DataLen, (unsigned)length);
            return 0;
        }
        theirs = ro_job_table(job, ours->Name);
        if (!theirs) {
            /* 只有我方有这张表：不比、不计数。 */
            if (verbose && out) {
                ro_cmp_mem_skip_line(line, sizeof(line), seg_name, frame_no, ours->Name, "ours");
                ro_cmp_sink_line(out, line);
            }
            continue;
        }
        if (theirs->Missing) {
            ro_cmp_why(why, cap, "frame %d table %s: the MPP side is missing: %s", frame->Label,
                       ours->Name, theirs->Why[0] ? theirs->Why : "no reason given");
            return 0;
        }
        if (!theirs->Data || theirs->Length < length) {
            ro_cmp_why(why, cap, "frame %d table %s: the MPP side has %u bytes, spec needs %u",
                       frame->Label, ours->Name, (unsigned)theirs->Length, (unsigned)length);
            return 0;
        }

        /* HEVC 片头帧间预测的参考集：只对单元 1、格式 0 的 rps 表、带 DUMPRPS 的帧，只看
         * st[RefRpsIdx] 的 48 字节；四个条件在比字节之前判一次（ro_rps_pred_judge）。 */
        rps_rule = 0;
        rps_consulted = 0;
        rps_result = RO_RPS_SAME;
        rps_start = 0;
        rps_line[0] = '\0';
        if (unit == 1 && format == 0 && strcmp(ours->Name, "rps") == 0 && frame->HasRps &&
            frame->Rps.RefRpsIdx < RO_RPS_ST_SETS) {
            rps_start = RO_RPS_ST_BASE + RO_RPS_ST_BYTES * frame->Rps.RefRpsIdx;
            if (rps_start + RO_RPS_ST_BYTES <= length) {
                rps_rule = 1;
                rps_result = ro_rps_pred_judge(&frame->Rps, theirs->Data + rps_start,
                                               ours->Data + rps_start, seg_name, frame_no,
                                               rps_line, sizeof(rps_line));
            }
        }

        /* HEVC 片头用 SPS 下标时 st[idx] 的 Foll 项：只对单元 1、格式 0 的 rps 表、没有 DUMPRPS
         * 的帧，只看我方非 0 的 st[k]；四个条件在比字节之前判一次（ro_rps_foll_judge）。带
         * DUMPRPS 的帧由上一条规则处理，两条规则不同时用于一张表。 */
        foll_rule = 0;
        foll_consulted = 0;
        foll_result = RO_FOLL_SAME;
        foll_line[0] = '\0';
        if (unit == 1 && format == 0 && strcmp(ours->Name, "rps") == 0 && !frame->HasRps &&
            length >= RO_RPS_ST_BASE + RO_RPS_ST_BYTES * RO_RPS_ST_SETS) {
            foll_rule = 1;
            foll_result = ro_rps_foll_judge(theirs->Data, ours->Data, seg_name, frame_no, foll_line,
                                            sizeof(foll_line));
        }

        /* H.264 的 rps 表：三张初始参考表逐项是同一张图、只是 DPB 的下标不同时，把 MPP 的
         * 整张表换算到我方的下标空间再比（ro_h264_rps_map）。 */
        h264_rps_rule = 0;
        h264_rps_consulted = 0;
        h264_rps_line[0] = '\0';
        if (unit == 1 && format == 1 && strcmp(ours->Name, "rps") == 0) {
            h264_rps_rule = ro_h264_rps_map(theirs->Data, ours->Data, length, seg_name, frame_no,
                                            h264_rps, h264_rps_line, sizeof(h264_rps_line));
        }

        /* H.264 的 spspps 表：每格的长期参考位图按参考槽的映射换算（ro_h264_spspps_lt_byte）。 */
        h264_lt_rule = 0;
        h264_lt_consulted = 0;
        if (unit == 1 && format == 1 && strcmp(ours->Name, "spspps") == 0 && refmap != NULL &&
            refmap->Active &&
            length >= RO_H264_SPSPPS_GRID_BYTES * RO_H264_SPSPPS_GRID_COUNT) {
            h264_lt_rule = 1;
        }

        ids[0] = '\0';
        for (k = 0; k < length; k++) {
            const RoKnownMem *cover;
            uint32_t raw = (uint32_t)(theirs->Data[k] ^ ours->Data[k]);
            uint32_t bits = raw;
            int rps_cover = 0;
            int foll_cover = 0;

            /* 换算了槽号的字节：H.264 的 rps 表与 spspps 表的长期参考位图。换算后相同而原字节
             * 不同的，记参考槽次序这一项。 */
            if (raw && h264_rps_rule && k < RO_H264_RPS_PACKED_BYTES) {
                h264_rps_consulted = 1;
                bits = (uint32_t)(h264_rps[k] ^ ours->Data[k]);
            } else if (raw && h264_lt_rule &&
                       k < RO_H264_SPSPPS_GRID_BYTES * RO_H264_SPSPPS_GRID_COUNT &&
                       k % RO_H264_SPSPPS_GRID_BYTES >= RO_H264_SPSPPS_LT_OFFSET &&
                       k % RO_H264_SPSPPS_GRID_BYTES < RO_H264_SPSPPS_LT_OFFSET + 2u) {
                uint32_t in_grid = k % RO_H264_SPSPPS_GRID_BYTES;

                h264_lt_consulted = 1;
                bits = (uint32_t)(ro_h264_spspps_lt_byte(theirs->Data, k - in_grid, in_grid,
                                                         refmap) ^ ours->Data[k]);
            }
            if (!raw)
                continue;
            if (!diff)
                first_diff = k;
            diff++;
            /* 区间里的一项只放通条件成立时字节掩码里的位；不同的位全被放通才算盖住。 */
            cover = ro_known_mem_cover(known, known_count, unit, format, ours->Name, k);
            if (cover && (bits & ~ro_known_mem_allow(cover, theirs->Data, ours->Data, length,
                                                     frame, job)) != 0u)
                cover = NULL;
            /* 已知表盖不住、落在 st[RefRpsIdx] 里的字节：四个条件全成立时整字节放通。 */
            if (!cover && rps_rule && k >= rps_start && k - rps_start < RO_RPS_ST_BYTES) {
                rps_consulted = 1;
                rps_cover = rps_result == RO_RPS_SAME;
            }
            /* 已知表盖不住、落在我方非 0 的 st[k] 里的字节：四个条件全成立时整字节放通。 */
            if (!cover && foll_rule && k >= RO_RPS_ST_BASE &&
                k - RO_RPS_ST_BASE < RO_RPS_ST_BYTES * RO_RPS_ST_SETS &&
                ro_rps_st_nonzero(ours->Data, (k - RO_RPS_ST_BASE) / RO_RPS_ST_BYTES)) {
                foll_consulted = 1;
                foll_cover = foll_result == RO_FOLL_SAME;
            }
            if (!bits) {
                /* 换算槽号后相同：记参考槽次序这一项。 */
                ro_cmp_ids_add(ids, sizeof(ids), RO_KNOWN_H264_REF_SLOT_ORDER_ID);
            } else if (cover) {
                ro_cmp_ids_add(ids, sizeof(ids), cover->Id);
            } else if (rps_cover) {
                ro_cmp_ids_add(ids, sizeof(ids), "hevc-rps-inter-pred-set");
            } else if (foll_cover) {
                ro_cmp_ids_add(ids, sizeof(ids), "hevc-rps-sps-foll-omitted");
            } else {
                if (!open)
                    first_open = k;
                open++;
            }
        }

        /* -v 时在这张表的 MEMDIFF 之前写规则的判定（只在规则被用到时写）。 */
        if (rps_consulted && verbose && out)
            ro_cmp_sink_line(out, rps_line);
        if (foll_consulted && verbose && out)
            ro_cmp_sink_line(out, foll_line);
        if (h264_rps_consulted && verbose && out)
            ro_cmp_sink_line(out, h264_rps_line);
        if (h264_lt_consulted && verbose && out) {
            size_t len;

            /* 与同一帧的 REFMAP 行同样的槽配对表：换算了哪几个槽，读这一行即知。 */
            snprintf(line, sizeof(line), "REFLT %s frame %d table %s ours->mpp=", seg_name,
                     frame_no, ours->Name);
            len = strlen(line);
            ro_ref_slot_pairs(line + len, sizeof(line) - len, refmap);
            ro_cmp_sink_line(out, line);
        }

        stats->MemTables++;
        if (!diff) {
            stats->MemEqual++;
            continue;
        }
        if (!open) {
            /* 不同的字节全在已知区间里：记 known，行尾写放通它的标识。 */
            stats->MemKnown++;
            if (!verbose || !out)
                continue;
            ro_cmp_mem_diff_line(line, sizeof(line), seg_name, frame_no, ours->Name, first_diff,
                                 diff, theirs->Data, ours->Data, length, ids);
            ro_cmp_sink_line(out, line);
        } else {
            /* 有不同的字节不在已知区间里：记 unknown，只报那些字节。 */
            stats->MemUnknown++;
            ro_cmp_mem_diff_line(line, sizeof(line), seg_name, frame_no, ours->Name, first_open,
                                 open, theirs->Data, ours->Data, length, NULL);
            ro_cmp_sink_line(out, line);
        }
        /* -v 时对每段连续不同的字节写一行 MEMRANGE（含已知区间盖住的）。 */
        if (verbose && out) {
            uint32_t start = 0;
            int inside = 0;

            for (k = 0; k <= length; k++) {
                int differs = (k < length) && (theirs->Data[k] != ours->Data[k]);

                if (differs && !inside) {
                    start = k;
                    inside = 1;
                } else if (!differs && inside) {
                    ro_cmp_mem_range_line(line, sizeof(line), seg_name, frame_no, ours->Name, start,
                                          k - start);
                    ro_cmp_sink_line(out, line);
                    inside = 0;
                }
            }
        }
    }

    /* MPP 有、我方没有的表：不比、不计数。 */
    for (j = 0; job && j < job->TableCount; j++) {
        const RoJobTable *tab = &job->Tables[j];
        int found = 0;

        for (i = 0; i < frame->TableCount; i++) {
            if (tab->Name && strcmp(frame->Tables[i].Name, tab->Name) == 0) {
                found = 1;
                break;
            }
        }
        if (found || !verbose || !out)
            continue;
        ro_cmp_mem_skip_line(line, sizeof(line), seg_name, frame_no, tab->Name, "mpp");
        ro_cmp_sink_line(out, line);
    }
    return 1;
}

/* 比一段：先按段声明的作业数、两边的计数或截断点决定对齐方式，不符时整段记工具错误、
 * 不比；否则逐帧逐寄存器比较。对齐的计数、截断与帧标识核对见 docs/video/testing/reg-oracle/design.md 的"比较口径"。
 * Dyn 非 NULL 时是 -file 的动态段：读 DUMPSTOP、按截断点配对，H.264 与 HEVC 另核对帧
 * 标识；内置段传 NULL，读数与不带 -file 时逐字节相同。
 * 返回 1 = 比较完成（统计有效，声明 0 的段除外：该段写一行 SKIP、0 次比较）；
 * 0 = 工具错误（Why 写原因）。 */
static int ro_cmp_segment(const RoSegment *seg, const RoDumpSeg *dumped, const RoJob *const *jobs,
                          int job_count, const RoCmpDynamic *dyn, const RoKnownDiff *known,
                          int known_count, const RoKnownMem *known_mem, int known_mem_count,
                          const RoLayoutReg *layout, int layout_count,
                          const RoLayoutOffset *off_layout, int off_layout_count, int verbose,
                          RoCmpSink *out, RoCmpStats *stats, char *why, size_t cap)
{
    const RKG_VID_VALID_UNIT *unit;
    const RoSegmentExpect *expect;
    RoCmpPicture *pictures;
    RoCmpPair *pairs;
    int alloc;
    int picture_count;
    int pair_count = 0;
    int submitted;
    int limit = 0;
    int by_picture = 0;
    int by_cut = 0;
    int result = 0;
    int enc_seg;
    int frame_no;
    int i;

    memset(stats, 0, sizeof(*stats));

    unit = RkgVidValidUnitOf((uint32_t)seg->Unit);
    if (!unit) {
        ro_cmp_why(why, cap, "unit %d has no entry in the register validation table", seg->Unit);
        return 0;
    }

    /* 段按类别分两支比地址偏移：编码段（编码表里的段）的块图只有私有表的配置块，其余地址
     * 是固定的假地址；解码段的块图是解码探针的整份假缓冲。类别由段表判定，不看单元号，
     * 也不看输入里有没有某一块（见 docs/video/testing/reg-oracle/design.md 的"地址偏移"一节）。 */
    enc_seg = ro_enc_segment_of(seg) != NULL;

    /* 内存表的输入先核对：表头、字节数、CRC32 与块图不对时，后面的比出来的字节不可信。 */
    if (!ro_cmp_mem_input(dumped, why, cap))
        return 0;

    submitted = ro_dump_submitted(dumped);
    stats->Frames = submitted;

    /* 上限按实际数分配：清单里 300 帧的段与它起的作业都要装下。图像数不超过这一段的行数
     * （一帧一个标签），配对数不超过图像数与作业数的较大者。 */
    alloc = dumped->Count > job_count ? dumped->Count : job_count;
    if (alloc < 1)
        alloc = 1;
    pictures = (RoCmpPicture *)malloc((size_t)alloc * sizeof(*pictures));
    pairs = (RoCmpPair *)malloc((size_t)alloc * sizeof(*pairs));
    if (!pictures || !pairs) {
        ro_cmp_why(why, cap, "out of memory for %d pictures and %d pairs (%llu bytes)", alloc, alloc,
                   (unsigned long long)((size_t)alloc * (sizeof(*pictures) + sizeof(*pairs))));
        free(pictures);
        free(pairs);
        return 0;
    }
    picture_count = ro_dump_pictures(dumped, pictures, alloc);

    /* 动态段用的段名不在段表里，段声明的期望作业数也就不适用于它。 */
    expect = dyn ? NULL : ro_segment_expect(seg);

    if (dyn) {
        /* 动态段：截断点取我方的 r（DUMPSTOP，没有时取提交帧数）与 MPP 的 m（decode
         * 报错时已捕获的作业数，没有时报作业数）。有截断时只配对前 L = min(r, m) 对，
         * 不套用图像号对齐：截断后的作业数不是整段的计数，套用会把错位当作 MPPONLY
         * 放过。r = m 时写我方那一行；两者都有时只写较小者。 */
        int r = dumped->HasStop ? dumped->StopAt : submitted;
        int m = dyn->Stopped ? dyn->AtJob : job_count;

        if (dumped->HasStop || dyn->Stopped) {
            char line[512];
            /* MPP 一侧必须到达的作业数：MPP 报错且停在我方之前时是它的截断点，否则是我方
             * 的截断点。MPP 没有报错而作业数少于我方停写点，说明它静默跳过了任务，记
             * 工具错误：两边的作业对不上，截断之后的比较没有意义。 */
            int bound = (dyn->Stopped && m < r) ? m : r;

            limit = r < m ? r : m;
            by_cut = 1;
            if (dumped->HasStop && limit == r)
                snprintf(line, sizeof(line), "TRUNC %s at %d: %s", seg->Name, r, dumped->StopWhy);
            else if (dyn->Stopped && m < r)
                snprintf(line, sizeof(line), "TRUNC %s at %d: mpp %s", seg->Name, m, dyn->Why);
            else
                line[0] = '\0';
            if (line[0])
                ro_cmp_sink_line(out, line);
            if (job_count < bound) {
                ro_cmp_why(why, cap, "mpp jobs %d are fewer than the cut point %d", job_count,
                           bound);
                goto out;
            }
            stats->Frames = limit;
        }
    }

    if (!by_cut) {
        if (expect) {
            /* 按段声明的段：实际作业数必须是声明值，少了多了都算工具错误。 */
            if (job_count != expect->Jobs) {
                ro_cmp_why(why, cap, "mpp jobs %d, declared %d", job_count, expect->Jobs);
                goto out;
            }
            if (expect->Jobs == 0) {
                if (out) {
                    char line[256];

                    ro_cmp_skip_line(line, sizeof(line), seg->Name, job_count, expect->Jobs);
                    ro_cmp_sink_line(out, line);
                }
                result = 1;
                goto out;
            }
            if (submitted < job_count) {
                ro_cmp_why(why, cap, "mpp jobs %d need %d write tables, the dump has %d", job_count,
                           job_count, submitted);
                goto out;
            }
            limit = job_count;
        } else if (job_count == submitted) {
            limit = job_count;
        } else if (job_count == picture_count && picture_count > submitted) {
            by_picture = 1;
        } else {
            ro_cmp_why(why, cap, "mpp jobs %d, dump frames %d, dump pictures %d", job_count,
                       submitted, picture_count);
            goto out;
        }
    }

    if (by_picture) {
        /* MPP 对每幅图像都起了作业：第 i 个作业对应升序的第 i 幅图像。 */
        for (i = 0; i < picture_count; i++) {
            const RoDumpFrame *frame = ro_dump_picture_frame(dumped, pictures[i].Label);

            if (pictures[i].HasTable && !frame) {
                ro_cmp_why(why, cap, "picture %d has a write table but no frame in the dump",
                           pictures[i].Label);
                goto out;
            }
            pairs[pair_count].Frame = pictures[i].HasTable ? frame : NULL;
            pairs[pair_count].JobIndex = i;
            pairs[pair_count].Label = pictures[i].Label;
            pair_count++;
        }
    } else {
        /* 按出现次序与有写表的帧一一对应，取前 limit 帧（截断时 limit 是前 L 对）。 */
        for (i = 0; i < dumped->Count && pair_count < limit; i++) {
            const RoDumpFrame *frame = &dumped->Frames[i];

            if (frame->Count == 0 || frame->NotSubmitted)
                continue;
            pairs[pair_count].Frame = frame;
            pairs[pair_count].JobIndex = pair_count;
            pairs[pair_count].Label = frame->Label;
            pair_count++;
        }
        if (pair_count != limit) {
            ro_cmp_why(why, cap, "mpp jobs %d need %d write tables, the dump has %d", limit, limit,
                       pair_count);
            goto out;
        }
    }

    /* 帧标识核对：动态段的 H.264（格式 1）与 HEVC（格式 0）用 0x104、0x108 两个 POC
     * 寄存器判断一对是不是同一幅图像。场图像上 MPP 只写当前场的那一个、另一个为 0，我方
     * 两处都写，因此逐对比两边的或值（见 ro_frame_step_or）。
     * 一幅图像的顶场与底场各有一个 POC 时（场对），或值不是一个 POC，MPP 又只写当前场，
     * 这两个寄存器就不能当帧标识：整段跳过这项核对，写一行 STEPNA 说明，比较仍按计数
     * 对齐。判断按整段做，不逐帧切换：每一对我方都有两个不同的 POC 时整段跳过。 */
    if (dyn && dyn->StepCheck) {
        int any = 0;
        int all = 1;

        for (i = 0; i < pair_count; i++) {
            if (!pairs[i].Frame)
                continue;
            any = 1;
            if (!ro_frame_step_is_pair(pairs[i].Frame))
                all = 0;
        }
        if (any && all) {
            if (out) {
                char line[256];

                snprintf(line, sizeof(line),
                         "STEPNA %s: the POC registers differ within a picture (field pair);"
                         " frame identity is not checked", seg->Name);
                ro_cmp_sink_line(out, line);
            }
        } else {
            for (i = 0; i < pair_count; i++) {
                const RoDumpFrame *frame = pairs[i].Frame;
                uint32_t mpp;
                uint32_t ours;

                if (!frame)
                    continue;
                mpp = ro_job_step_or(jobs[pairs[i].JobIndex]);
                ours = ro_frame_step_or(frame);
                if (mpp != ours) {
                    ro_cmp_why(why, cap,
                               "job %d is out of step: reg=0x104|0x108 mpp=0x%08X ours=0x%08X", i,
                               (unsigned)mpp, (unsigned)ours);
                    goto out;
                }
            }
        }
    }

    /* 条目数与 entries= 核对；不符时整段记工具错误（否则偏移集合不可信）。编码段的条数行
     * 另给 addresses：与这一帧 flags bit0 置起的条数不符时同样整段记工具错误（否则不知道
     * 哪些偏移是地址寄存器）。 */
    frame_no = 0;
    for (i = 0; i < pair_count; i++) {
        const RoDumpFrame *frame = pairs[i].Frame;

        if (!frame)
            continue;
        if (frame->StatedEntries < 0) {
            ro_cmp_why(why, cap, "frame %d has %d entries but no entries= line", frame_no,
                       frame->Count);
            goto out;
        }
        if (frame->Count != frame->StatedEntries) {
            ro_cmp_why(why, cap, "frame %d has %d entries, entries= says %d", frame_no,
                       frame->Count, frame->StatedEntries);
            goto out;
        }
        if (frame->EncCount && frame->StatedAddresses >= 0) {
            int addresses = 0;
            int e;

            for (e = 0; e < frame->Count; e++) {
                if ((frame->Entries[e].Flags & RO_CMP_FLAG_IOVA) != 0u)
                    addresses++;
            }
            if (addresses != frame->StatedAddresses) {
                ro_cmp_why(why, cap, "frame %d has %d address entries, addresses says %d", frame_no,
                           addresses, frame->StatedAddresses);
                goto out;
            }
        }
        frame_no++;
    }

    frame_no = 0;
    for (i = 0; i < pair_count; i++) {
        const RoDumpFrame *frame = pairs[i].Frame;
        const RoJob *job;
        RoRefSlotMap refmap;
        uint32_t reg;

        if (!frame) {
            /* MPP 对我方没有写表的图像起了作业：单列一行，不比较、不计 compared。 */
            char line[256];

            stats->MppOnly++;
            if (out) {
                ro_cmp_mpponly_line(line, sizeof(line), seg->Name, pairs[i].Label);
                ro_cmp_sink_line(out, line);
            }
            continue;
        }
        job = jobs[pairs[i].JobIndex];
        if (!job) {
            ro_cmp_why(why, cap, "the capture has no job for frame %d", frame_no);
            goto out;
        }

        /* 参考槽（H.264 与 HEVC）：两边有效参考的 POC 多重集相同而槽的次序不同时，参考槽
         * 寄存器与按参考槽编号的私有表位域按 POC 配对后的槽比较（见 ro_ref_slot_map）；
         * 其余情形 refmap.Active 为 0。 */
        memset(&refmap, 0, sizeof(refmap));
        if (ro_ref_slot_map((int)unit->Unit, seg->Format, frame, job, &refmap) && verbose && out) {
            char line[256];

            ro_refmap_line(line, sizeof(line), seg->Name, frame_no, &refmap);
            ro_cmp_sink_line(out, line);
        }

        for (reg = unit->RegFirst; reg <= unit->RegLast; reg += 4u) {
            uint32_t kind = 0;
            uint32_t mpp = 0u;
            uint32_t ours = 0u;
            uint32_t flag_mask;
            uint32_t map_reg;
            uint32_t map_value;
            RoCmpJudge judge;
            int mpp_has;
            int map_has;
            int ours_has;
            int address;

            /* 偏移集合取单元可写表；表外的偏移（内核自管的一类）不比、不计。 */
            if (!unit->Writable((uint32_t)seg->Format, reg, &kind))
                continue;

            mpp_has = ro_job_value(job, reg, &mpp);
            ours_has = ro_dump_value(frame, reg, &ours);
            if (!mpp_has && !ours_has)
                continue;

            address = unit->Address ? (unit->Address((uint32_t)seg->Format, reg) != 0u) : 0;
            ro_cmp_judge((int)unit->Unit, seg->Format, reg,
                         address ? RO_CMP_CAT_ADDR : RO_CMP_CAT_VALUE, mpp_has, mpp, ours_has,
                         ours, frame, job, known, known_count, layout, layout_count, &judge);

            /* 参考槽寄存器按映射后的槽重判：映射后相同而逐槽不同的记 known（槽次序），
             * 映射后仍不同的取映射后的判定；DIFF 行照旧写两边这一偏移的原值。 */
            map_reg = reg;
            map_has = mpp_has;
            map_value = mpp;
            if (refmap.Active &&
                ro_ref_slot_mapped(&refmap, job, reg, &map_reg, &map_has, &map_value)) {
                RoCmpJudge mapped;

                ro_cmp_judge((int)unit->Unit, seg->Format, reg,
                             address ? RO_CMP_CAT_ADDR : RO_CMP_CAT_VALUE, map_has, map_value,
                             ours_has, ours, frame, job, known, known_count, layout, layout_count,
                             &mapped);
                if (ro_cmp_class_same(mapped.Class) && !ro_cmp_class_same(judge.Class)) {
                    judge.Class = RO_CMP_KNOWN;
                    snprintf(judge.Known, sizeof(judge.Known), "%s", ro_ref_slot_id(&refmap));
                    judge.Layout[0] = '\0';
                } else if (!ro_cmp_class_same(mapped.Class)) {
                    judge = mapped;
                }
            }
            ro_cmp_record(stats, &judge, seg->Name, frame_no, reg, address ? "addr" : "value",
                          mpp_has, mpp, ours_has, ours, verbose, out);

            /* 地址字内的标志位：同一个字里的低位另按非地址寄存器比较，类别 addrflag。 */
            flag_mask = address ? ro_cmp_addr_flag_mask((int)unit->Unit, seg->Format, reg) : 0u;
            if (flag_mask) {
                uint32_t mpp_flags = ro_cmp_mpp_flags(job, reg, flag_mask);
                uint32_t ours_flags = (ours_has ? ours : 0u) & flag_mask;

                ro_cmp_flags_judge((int)unit->Unit, seg->Format, reg, mpp_flags, ours_flags, frame,
                                   job, known, known_count, &judge);
                ro_cmp_record(stats, &judge, seg->Name, frame_no, reg, "addrflag", mpp_has,
                              mpp_flags, ours_has, ours_flags, verbose, out);
            }

            /* 地址寄存器：两边都写了非 0 地址时比缓冲内的偏移。我方偏移是地址减去所在块
             * 的基址，MPP 偏移是这个作业记下的缓冲内偏移；两边都先去掉地址字内的标志位。
             *
             * 编码段只为私有表写块图（配置块），输入、码流与重建帧一类地址是固定的假地址，
             * 按缓冲布局排不上（编码探针的设计见 vencprobe 的"`-dump`：固定假地址与 C 数组"），
             * 偏移没有可比的含义：这类地址不落在任何一块里时只比有没有写（上面的判定已计入
             * addr_ok），不记工具错误。解码段的同一情形仍是真的输入错误，规则不变。 */
            if (address && dumped->BlockCount) {
                uint32_t addr_mask = ro_cmp_addr_flag_mask((int)unit->Unit, seg->Format, reg);
                uint32_t our_addr = (ours_has ? ours : 0u) & ~addr_mask;

                if (our_addr != 0u) {
                    uint32_t ours_off = 0u;
                    const char *block = "";
                    uint64_t block_size = 0u;
                    char detail[160];
                    int in_block;

                    in_block = ro_cmp_ours_offset(dumped, our_addr, &ours_off, &block, &block_size,
                                                  detail, sizeof(detail));
                    if (!in_block && !enc_seg) {
                        ro_cmp_why(why, cap, "frame %d reg=0x%03X: %s", frame_no, (unsigned)reg,
                                   detail);
                        goto out;
                    }
                    /* 参考槽寄存器取映射后的 MPP 槽（map_reg）的取值与偏移；映射后相等而逐槽
                     * 不等的记 addroff_known（槽次序）。登记了落点规则的寄存器（参考 colmv）
                     * 不用这一条：偏移相等时同样要核落点，交给 ro_cmp_addroff_reg。 */
                    if (in_block && map_has && map_value != 0u) {
                        uint32_t mpp_off = ro_cmp_job_offset(job, map_reg) & ~addr_mask;
                        uint32_t slot_off = ro_cmp_job_offset(job, reg) & ~addr_mask;

                        if (map_reg != reg && mpp_off == ours_off &&
                            !ro_layout_off_placed(off_layout, off_layout_count, (int)unit->Unit,
                                                  seg->Format, reg) &&
                            (!mpp_has || mpp == 0u || slot_off != ours_off)) {
                            stats->AddroffKnown++;
                            if (verbose && out) {
                                char line[512];

                                ro_cmp_addroff_line(line, sizeof(line), seg->Name, frame_no, reg,
                                                    slot_off, ours_off, block,
                                                    ro_ref_slot_id(&refmap), NULL);
                                ro_cmp_sink_line(out, line);
                            }
                        } else {
                            ro_cmp_addroff_reg((int)unit->Unit, seg->Format, seg->Name, frame_no,
                                               reg, mpp_off, ours_off, our_addr, block,
                                               block_size, frame, dumped, job, known,
                                               known_count, off_layout, off_layout_count, verbose,
                                               out, stats);
                        }
                    }
                }
            }
        }

        /* 内存表：这一帧的表与这一作业的表按表名配对，逐字节比规格长度。 */
        if (!ro_cmp_mem_frame((int)unit->Unit, seg->Format, seg->Name, frame_no, frame, job,
                              &refmap, known_mem, known_mem_count, verbose, out, stats, why,
                              cap))
            goto out;
        frame_no++;
    }
    result = 1;

out:
    free(pictures);
    free(pairs);
    return result;
}

/* 退出码：有工具错误 2；有未解释的差异 1；否则 0。内存表与地址偏移里未解释的差异同样
 * 各算一处。 */
static int ro_cmp_exit_code(int segerr, long long unknown, long long mem_unknown,
                            long long addroff_unknown)
{
    if (segerr)
        return RO_EXIT_TOOL;
    return (unknown || mem_unknown || addroff_unknown) ? RO_EXIT_CHECK : RO_EXIT_OK;
}

/* 这个段号在 -seg 的列表里？ */
static int ro_cmp_selected(const int *selected, int count, int index)
{
    int i;

    for (i = 0; i < count; i++) {
        if (selected[i] == index)
            return 1;
    }
    return 0;
}

/* 捕获里的作业指针数组：按实际作业数分配，调用方用完释放。分配失败时返回 NULL，Why
 * 写作业数与字节数。 */
static const RoJob **ro_cmp_collect_jobs(int job_count, char *why, size_t cap)
{
    const RoJob **jobs;
    int j;

    if (job_count < 0) {
        ro_cmp_why(why, cap, "the capture has %d jobs", job_count);
        return NULL;
    }
    jobs = (const RoJob **)malloc((size_t)(job_count ? job_count : 1) * sizeof(*jobs));
    if (!jobs) {
        ro_cmp_why(why, cap, "out of memory for %d jobs (%llu bytes)", job_count,
                   (unsigned long long)((size_t)(job_count ? job_count : 1) * sizeof(*jobs)));
        return NULL;
    }
    for (j = 0; j < job_count; j++)
        jobs[j] = ro_capture_job(j);
    return jobs;
}

/* 一段在 -ours 里不比的理由；返回 NULL 时这一段参与比较。理由只有一处来源：编码段在
 * 编码表里登记的那一句（`intra_352x288` 与 `hevc_intra_352x288`，见 docs/video/testing/reg-oracle/design.md 的"编码段的表"）。H.264 与 HEVC 的其余编码段都按段表登记的单元与格式号取表比较，不按行形整段跳过。
 * 段表与编码表里都没有的段返回 NULL，由调用方写"not in the oracle segment table"。 */
static const char *ro_cmp_seg_skip_why(const RoSegment *seg)
{
    const RoEncSegment *enc = seg ? ro_enc_segment_of(seg) : NULL;

    return enc ? enc->SkipWhy : NULL;
}

/* 一段不比时写一行 SKIP 与原因并返回 1；参与比较时返回 0。入口按返回值跳过这一段，
 * 因此不比的段不计入 segments=、frames= 与 compared。 */
static int ro_cmp_skip_segment(RoCmpSink *out, const RoDumpSeg *dumped, const RoSegment *seg)
{
    const char *why = ro_cmp_seg_skip_why(seg);
    char line[512];

    if (!why)
        return 0;
    snprintf(line, sizeof(line), "SKIP %s: %s", dumped->Name, why);
    ro_cmp_sink_line(out, line);
    return 1;
}

int ro_cmp_run(const char *dump_path, const int *selected, int selected_count, int explicit_list,
               const RoFileSegment *file, int codec, int verbose)
{
    char why[512];
    char *text = NULL;
    RoDumpDoc doc;
    RoCmpStats stats;
    RoCmpStats total;
    RoCmpSink sink;
    RoMppStop stop;
    int present[RO_CMP_MAX_SEGS];
    int file_seen = 0;
    int segments = 0;
    int segerr = 0;
    int code;
    int i;

    memset(&doc, 0, sizeof(doc));
    memset(&total, 0, sizeof(total));
    memset(&sink, 0, sizeof(sink));
    sink.Out = stdout;
    memset(present, 0, sizeof(present));

    if (!ro_cmp_read_file(dump_path, &text, why, sizeof(why))) {
        printf("regoracle: %s\n", why);
        return RO_EXIT_USAGE;
    }
    if (!ro_dump_parse(text, &doc, why, sizeof(why))) {
        printf("regoracle: %s\n", why);
        printf("RESULT segments=0 frames=0 compared=0 equal=0 absent_zero=0 addr_ok=0 known=0 layout=0"
               " unknown=0 mpp_only=0 mem_tables=0 mem_equal=0 mem_known=0 mem_unknown=0"
               " addroff_ok=0 addroff_known=0 addroff_layout=0 addroff_unknown=0 segerr=1"
               " exit=%d\n", RO_EXIT_TOOL);
        free(text);
        ro_dump_free(&doc);
        return RO_EXIT_TOOL;
    }
    free(text);
    text = NULL;

    if (doc.Count == 0) {
        printf("regoracle: no DUMP segment in %s\n", dump_path);
        printf("RESULT segments=0 frames=0 compared=0 equal=0 absent_zero=0 addr_ok=0 known=0 layout=0"
               " unknown=0 mpp_only=0 mem_tables=0 mem_equal=0 mem_known=0 mem_unknown=0"
               " addroff_ok=0 addroff_known=0 addroff_layout=0 addroff_unknown=0 segerr=1"
               " exit=%d\n", RO_EXIT_TOOL);
        ro_dump_free(&doc);
        return RO_EXIT_TOOL;
    }

    for (i = 0; i < doc.Count; i++) {
        const RoDumpSeg *dumped = &doc.Segs[i];
        const RoSegment *seg;
        const RoJob **jobs;
        RoCmpDynamic dyn_one;
        const RoCmpDynamic *dyn = NULL;
        int index = -1;
        int job_count;
        int failed;

        if (file) {
            /* 动态段：只比输入里与它同名的那一段。别的段写一行 SKIP，不查段表：磁盘码流的
             * 段名可能与内置段同名，按名查会取到内置段的取包。 */
            if (strcmp(dumped->Name, file->Seg.Name) != 0) {
                printf("SKIP %s: not the -file segment\n", dumped->Name);
                continue;
            }
            file_seen = 1;
            seg = &file->Seg;
            memset(&stop, 0, sizeof(stop));
            failed = ro_mpp_dump_segment_stop(seg, &stop, why, sizeof(why));
            memset(&dyn_one, 0, sizeof(dyn_one));
            dyn_one.Stopped = stop.Stopped;
            dyn_one.AtJob = stop.AtJob;
            snprintf(dyn_one.Why, sizeof(dyn_one.Why), "%s", stop.Why);
            /* 帧标识只对 H.264 与 HEVC 核对：VP9、AV1 每包一帧，作业数不同时按截断判。 */
            dyn_one.StepCheck = (codec == RO_FILE_H264 || codec == RO_FILE_HEVC) ? 1 : 0;
            dyn = &dyn_one;
        } else {
            /* 两类段按名字各查一次：解码段取段表，编码段取编码表（`ro_segment_lookup`）。
             * 编码段不在 `k_ro_segments` 里，单元与格式仍由段结构给，比较走同一段循环。 */
            seg = ro_segment_lookup(dumped->Name);
            index = ro_segment_find(dumped->Name);
            if (explicit_list) {
                /* `-seg` 只收解码段名（选项解析时按段表查），编码段与段表外的段不点名就不跑。 */
                if (index < 0 || !ro_cmp_selected(selected, selected_count, index))
                    continue;
                /* 这个段在输入里出现过：-seg 点名而文件里没有的段在循环之后写原因行。 */
                present[index] = 1;
            }
            /* 不比的段：写一行 SKIP 与原因，不计入 segments= 与 frames=，不是工具错误。 */
            if (ro_cmp_skip_segment(&sink, dumped, seg))
                continue;
            if (!seg) {
                printf("SKIP %s: not in the oracle segment table\n", dumped->Name);
                continue;
            }

            if (ro_enc_segment_of(seg))
                failed = ro_mpp_encode_segment(seg, why, sizeof(why));
            else if (!seg->Open) {
                printf("SEGERR %s: no packet source in this build\n", seg->Name);
                segerr++;
                continue;
            } else
                failed = ro_mpp_dump_segment(seg, why, sizeof(why));
        }
        if (failed) {
            printf("SEGERR %s: %s\n", seg->Name, why);
            segerr++;
            continue;
        }

        job_count = ro_capture_count();
        jobs = ro_cmp_collect_jobs(job_count, why, sizeof(why));
        if (!jobs) {
            printf("SEGERR %s: %s\n", seg->Name, why);
            segerr++;
            continue;
        }

        if (!ro_cmp_segment(seg, dumped, jobs, job_count, dyn, RO_KNOWN_PTR, RO_KNOWN_COUNT,
                            RO_KNOWN_MEM_PTR, RO_KNOWN_MEM_COUNT, k_ro_layout, RO_LAYOUT_COUNT,
                            RO_LAYOUT_OFF_PTR, RO_LAYOUT_OFF_COUNT, verbose, &sink, &stats, why,
                            sizeof(why))) {
            printf("SEGERR %s: %s\n", seg->Name, why);
            segerr++;
            free(jobs);
            continue;
        }
        free(jobs);

        printf("SEG %s frames=%d compared=%lld equal=%lld absent_zero=%lld addr_ok=%lld known=%lld"
               " layout=%lld unknown=%lld mpp_only=%d mem_tables=%lld mem_equal=%lld mem_known=%lld"
               " mem_unknown=%lld addroff_ok=%lld addroff_known=%lld addroff_layout=%lld"
               " addroff_unknown=%lld\n", seg->Name, stats.Frames, stats.Compared, stats.Equal,
               stats.AbsentZero, stats.AddrOk, stats.Known, stats.Layout, stats.Unknown,
               stats.MppOnly, stats.MemTables, stats.MemEqual, stats.MemKnown, stats.MemUnknown,
               stats.AddroffOk, stats.AddroffKnown, stats.AddroffLayout, stats.AddroffUnknown);
        segments++;
        total.Frames += stats.Frames;
        total.MppOnly += stats.MppOnly;
        total.Compared += stats.Compared;
        total.Equal += stats.Equal;
        total.AbsentZero += stats.AbsentZero;
        total.AddrOk += stats.AddrOk;
        total.Known += stats.Known;
        total.Layout += stats.Layout;
        total.Unknown += stats.Unknown;
        total.MemTables += stats.MemTables;
        total.MemEqual += stats.MemEqual;
        total.MemKnown += stats.MemKnown;
        total.MemUnknown += stats.MemUnknown;
        total.AddroffOk += stats.AddroffOk;
        total.AddroffKnown += stats.AddroffKnown;
        total.AddroffLayout += stats.AddroffLayout;
        total.AddroffUnknown += stats.AddroffUnknown;
    }

    /* 动态段不在输入里（探针在建段前就停了、或文件名不同）：写一行原因，一个作业不比。 */
    if (file && !file_seen) {
        printf("SEGERR %s: the input has no DUMP lines for this segment\n", file->Seg.Name);
        segerr++;
    }

    /* -seg 点名而输入里没有的段：写一行原因，每段只写一次；跳过方式与计数口径不变。 */
    if (explicit_list) {
        for (i = 0; i < selected_count; i++) {
            int index = selected[i];

            if (index < 0 || index >= RO_CMP_MAX_SEGS || present[index])
                continue;
            printf("SKIP %s: not present in the input dump\n", k_ro_segments[index].Name);
            present[index] = 1;
        }
    }

    code = ro_cmp_exit_code(segerr, total.Unknown, total.MemUnknown, total.AddroffUnknown);
    /* 输入里没有块图与表时写一行原因：这一轮没有比表与偏移。 */
    if (!doc.MapCount) {
        char nomem[160];

        ro_cmp_nomem_line(nomem, sizeof(nomem));
        printf("%s\n", nomem);
    }
    printf("RESULT segments=%d frames=%d compared=%lld equal=%lld absent_zero=%lld addr_ok=%lld"
           " known=%lld layout=%lld unknown=%lld mpp_only=%d mem_tables=%lld mem_equal=%lld"
           " mem_known=%lld mem_unknown=%lld addroff_ok=%lld addroff_known=%lld"
           " addroff_layout=%lld addroff_unknown=%lld segerr=%d exit=%d\n", segments, total.Frames,
           total.Compared, total.Equal, total.AbsentZero, total.AddrOk, total.Known, total.Layout,
           total.Unknown, total.MppOnly, total.MemTables, total.MemEqual, total.MemKnown,
           total.MemUnknown, total.AddroffOk, total.AddroffKnown, total.AddroffLayout,
           total.AddroffUnknown, segerr, code);

    ro_dump_free(&doc);
    return code;
}

/* ---- 自测 -------------------------------------------------------------------------------------------------------- */

/* 自测用段表第一段（pcm-176x144：单元 1、格式 1、H.264）。合成的帧与作业只放自测
 * 要用的偏移，其余可写偏移两边都缺，不参与比较。 */

static void ro_test_frame(RoDumpFrame *frame, RoDumpEntry *entries, int count)
{
    memset(frame, 0, sizeof(*frame));
    frame->Label = 0;
    frame->StatedEntries = count;
    frame->Count = count;
    frame->Cap = count;
    frame->Entries = entries;
}

static void ro_test_job(RoJob *job, RoJobReg *regs, int count)
{
    memset(job, 0, sizeof(*job));
    job->Client = 9;
    job->RegCount = count;
    job->Regs = regs;
}

/* 合成三幅图像：第 0、2 幅各一条写表（同一偏移与取值），第 1 幅只有要点行、没有
 * 写表与 entries= 行。ent 要有 2 条。 */
static void ro_test_three_pictures(RoDumpEntry *ent, RoDumpFrame *frames, uint32_t value)
{
    memset(ent, 0, 2u * sizeof(*ent));
    ent[0].Offset = 0x0D4u;
    ent[0].Value = value;
    ent[1].Offset = 0x0D4u;
    ent[1].Value = value;

    ro_test_frame(&frames[0], &ent[0], 1);
    frames[0].Label = 0;
    ro_test_frame(&frames[1], NULL, 0);
    frames[1].Label = 1;
    frames[1].StatedEntries = -1; /* 没有 entries= 行 */
    ro_test_frame(&frames[2], &ent[1], 1);
    frames[2].Label = 2;
}

/* 用一个指定的段比一个合成的段；返回 ro_cmp_segment 的结果。lines 非 NULL 时把 DIFF、
 * MPPONLY、SKIP 三种行收进它（一行一条，行尾带换行）。 */
static int ro_test_compare_seg(const RoSegment *seg, RoDumpFrame *frames, int frame_count,
                               const RoJob *const *jobs, int job_count, const RoKnownDiff *known,
                               int known_count, const RoLayoutReg *layout, int layout_count,
                               RoCmpStats *stats, char *lines, size_t lines_cap, char *why,
                               size_t cap)
{
    RoDumpSeg dumped;
    RoCmpSink sink;

    memset(&dumped, 0, sizeof(dumped));
    snprintf(dumped.Name, sizeof(dumped.Name), "%s", seg->Name);
    dumped.Count = frame_count;
    dumped.Cap = frame_count;
    dumped.Frames = frames;

    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    if (lines && lines_cap)
        lines[0] = '\0';
    return ro_cmp_segment(seg, &dumped, jobs, job_count, NULL, known, known_count, NULL, 0, layout,
                          layout_count, NULL, 0, 0, lines ? &sink : NULL, stats, why, cap);
}

/* 动态段自测用的段：名字不在段表里，单元 1、格式 1（H.264），整段一包，提交帧数 3。
 * 帧标识寄存器 0x104、0x108 是单元 1 格式 1 的可写值寄存器。 */
static const RoSegment k_ro_test_dyn = {
    "t31-h264", RO_CODING_AVC, 1, 1, 1, 3, NULL, NULL, NULL
};

/* 动态段自测的公共输入：3 帧、3 个作业，每帧 0x104 与 0x108 两条，取值取内置段
 * h264-main 第 0～2 帧的真实值（0x0、0x2、0x4；起点的 dump-mem 与 mpp-dump 两份读数
 * 在这三帧上相同）。 */
static void ro_test_t31_input(RoDumpEntry *ent, RoDumpFrame *frames, RoJobReg *regs, RoJob *jobs,
                              const RoJob **job_ptrs)
{
    static const uint32_t k_poc[3] = { 0x00000000u, 0x00000002u, 0x00000004u };
    int i;

    for (i = 0; i < 3; i++) {
        ent[i * 2].Offset = 0x104u;
        ent[i * 2].Value = k_poc[i];
        ent[i * 2].Flags = 0u;
        ent[i * 2 + 1].Offset = 0x108u;
        ent[i * 2 + 1].Value = k_poc[i];
        ent[i * 2 + 1].Flags = 0u;
        ro_test_frame(&frames[i], &ent[i * 2], 2);
        frames[i].Label = i;
        regs[i * 2].Offset = 0x104u;
        regs[i * 2].Value = k_poc[i];
        regs[i * 2].Size = 0u;
        regs[i * 2 + 1].Offset = 0x108u;
        regs[i * 2 + 1].Value = k_poc[i];
        regs[i * 2 + 1].Size = 0u;
        ro_test_job(&jobs[i], &regs[i * 2], 2);
        job_ptrs[i] = &jobs[i];
    }
}

/* 动态段自测的帧标识输入：ours 与 mpp 各给出每一对的顶场、底场 POC，其余寄存器两边
 * 相同。每一帧写 0x104 与 0x108 两条，与真值读数同形。 */
static void ro_test_t31_steps(const uint32_t (*ours)[2], const uint32_t (*mpp)[2], int count,
                              RoDumpEntry *ent, RoDumpFrame *frames, RoJobReg *regs, RoJob *jobs,
                              const RoJob **job_ptrs)
{
    int i;

    for (i = 0; i < count; i++) {
        ent[i * 2].Offset = 0x104u;
        ent[i * 2].Value = ours[i][0];
        ent[i * 2].Flags = 0u;
        ent[i * 2 + 1].Offset = 0x108u;
        ent[i * 2 + 1].Value = ours[i][1];
        ent[i * 2 + 1].Flags = 0u;
        ro_test_frame(&frames[i], &ent[i * 2], 2);
        frames[i].Label = i;
        regs[i * 2].Offset = 0x104u;
        regs[i * 2].Value = mpp[i][0];
        regs[i * 2].Size = 0u;
        regs[i * 2 + 1].Offset = 0x108u;
        regs[i * 2 + 1].Value = mpp[i][1];
        regs[i * 2 + 1].Size = 0u;
        ro_test_job(&jobs[i], &regs[i * 2], 2);
        job_ptrs[i] = &jobs[i];
    }
}

/* 动态段的自测：同 ro_test_compare_seg，另带一行 DUMPSTOP（stop_at < 0 表示没有）与
 * MPP 一侧的读数。返回 ro_cmp_segment 的结果。 */
static int ro_test_compare_cut(const RoSegment *seg, RoDumpFrame *frames, int frame_count,
                               int stop_at, const char *stop_why, const RoJob *const *jobs,
                               int job_count, const RoCmpDynamic *dyn, RoCmpStats *stats,
                               char *lines, size_t lines_cap, char *why, size_t cap)
{
    RoDumpSeg dumped;
    RoCmpSink sink;

    memset(&dumped, 0, sizeof(dumped));
    snprintf(dumped.Name, sizeof(dumped.Name), "%s", seg->Name);
    dumped.Count = frame_count;
    dumped.Cap = frame_count;
    dumped.Frames = frames;
    if (stop_at >= 0) {
        dumped.HasStop = 1;
        dumped.StopAt = stop_at;
        snprintf(dumped.StopWhy, sizeof(dumped.StopWhy), "%s", stop_why);
    }

    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    if (lines && lines_cap)
        lines[0] = '\0';
    return ro_cmp_segment(seg, &dumped, jobs, job_count, dyn, NULL, 0, NULL, 0, NULL, 0, NULL, 0, 0,
                          lines ? &sink : NULL, stats, why, cap);
}

/* 内存表的自测：把一段 -dump 文本读进来，与一个合成的捕获比。text 是合成的一段的
 * 文本（帧号 0），job 是合成的作业。返回 ro_cmp_segment 的结果。 */
static int ro_test_compare_mem(const char *text, const RoJob *job, const RoKnownMem *known_mem,
                               int known_mem_count, int verbose, RoCmpStats *stats, char *lines,
                               size_t lines_cap, char *why, size_t cap)
{
    const RoSegment *seg = &k_ro_segments[ro_segment_find("hevc-main-320x240")];
    const RoJob *jobs[1];
    RoDumpDoc doc;
    RoCmpSink sink;
    int result;

    memset(&doc, 0, sizeof(doc));
    if (!ro_dump_parse(text, &doc, why, cap)) {
        ro_dump_free(&doc);
        return 0;
    }
    if (doc.Count != 1) {
        ro_cmp_why(why, cap, "the test dump has %d segments", doc.Count);
        ro_dump_free(&doc);
        return 0;
    }
    jobs[0] = job;

    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    if (lines && lines_cap)
        lines[0] = '\0';
    result = ro_cmp_segment(seg, &doc.Segs[0], jobs, 1, NULL, NULL, 0, known_mem, known_mem_count,
                            NULL, 0, NULL, 0, verbose, lines ? &sink : NULL, stats, why, cap);
    ro_dump_free(&doc);
    return result;
}

/* 一个地址偏移的自测输入：一块块图、一个地址寄存器、我方写的地址、MPP 写的值与记下的
 * 缓冲内偏移。NoMap 非 0 时这一段没有块图。 */
typedef struct RoTestAddr {
    const char *block_name;
    uint64_t    gpu;
    uint64_t    size;
    uint32_t    reg;
    uint32_t    ours;       /* 我方写的地址 */
    uint32_t    mpp_value;  /* MPP 写的值（假分配器的文件号）：0 表示没写 */
    int         has_offset; /* MPP 记下了缓冲内偏移 */
    uint32_t    mpp_offset;
    int         no_map;     /* 1 = 这一段没有块图 */
} RoTestAddr;

/* 一个地址偏移的自测：合成一段（一帧一条写表、一块块图）与一个作业，比一次。返回
 * ro_cmp_segment 的结果；lines 非 NULL 时把写出的行收进它（一行一条，行尾带换行）。 */
static int ro_test_compare_addr(const RoSegment *seg, const RoTestAddr *c,
                                 const RoKnownDiff *known, int known_count,
                                 const RoLayoutOffset *off_layout, int off_layout_count,
                                 int verbose, RoCmpStats *stats, char *lines, size_t lines_cap,
                                 char *why, size_t cap)
{
    RoDumpEntry ent[1];
    RoDumpFrame frames[1];
    RoDumpBlock blocks[1];
    RoJobReg regs[1];
    RoJobOffset offsets[1];
    RoJob job;
    const RoJob *jobs[1];
    RoDumpSeg dumped;
    RoCmpSink sink;

    memset(&dumped, 0, sizeof(dumped));
    snprintf(dumped.Name, sizeof(dumped.Name), "%s", seg->Name);
    dumped.Count = 1;
    dumped.Cap = 1;
    dumped.Frames = frames;
    if (!c->no_map) {
        memset(blocks, 0, sizeof(blocks));
        snprintf(blocks[0].Name, sizeof(blocks[0].Name), "%s", c->block_name);
        blocks[0].Gpu = c->gpu;
        blocks[0].Size = c->size;
        dumped.BlockCount = 1;
        dumped.BlockCap = 1;
        dumped.Blocks = blocks;
    }

    ent[0].Offset = c->reg;
    ent[0].Value = c->ours;
    ent[0].Flags = 0x0001u;
    ro_test_frame(&frames[0], ent, 1);
    regs[0].Offset = c->reg;
    regs[0].Value = c->mpp_value;
    regs[0].Size = 0u;
    ro_test_job(&job, regs, 1);
    if (c->has_offset) {
        offsets[0].RegIdx = c->reg / 4u;
        offsets[0].Offset = c->mpp_offset;
        job.OffsetCount = 1;
        job.Offsets = offsets;
    }
    jobs[0] = &job;

    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    if (lines && lines_cap)
        lines[0] = '\0';
    return ro_cmp_segment(seg, &dumped, jobs, 1, NULL, known, known_count, NULL, 0, NULL, 0,
                          off_layout, off_layout_count, verbose, lines ? &sink : NULL, stats, why,
                          cap);
}

/* 用段表第一段比一个合成的段，带布局表；返回 ro_cmp_segment 的结果。 */
static int ro_test_compare_layout(RoDumpFrame *frames, int frame_count, const RoJob *const *jobs,
                                  int job_count, const RoKnownDiff *known, int known_count,
                                  const RoLayoutReg *layout, int layout_count, RoCmpStats *stats,
                                  char *why, size_t cap)
{
    return ro_test_compare_seg(&k_ro_segments[0], frames, frame_count, jobs, job_count, known,
                               known_count, layout, layout_count, stats, NULL, 0, why, cap);
}

/* 同上，不带布局表。 */
static int ro_test_compare(RoDumpFrame *frames, int frame_count, const RoJob *const *jobs,
                           int job_count, const RoKnownDiff *known, int known_count,
                           RoCmpStats *stats, char *why, size_t cap)
{
    return ro_test_compare_layout(frames, frame_count, jobs, job_count, known, known_count, NULL, 0,
                                  stats, why, cap);
}

/* 一帧一个作业的合成比较：我方与 MPP 各给 count 个偏移与取值。供下面的已知差异与
 * 布局用例共用；返回 ro_cmp_segment 的结果，统计写进 stats。 */
static int ro_test_one(const uint32_t *offsets, const uint32_t *mpp, const uint32_t *ours, int count,
                       const RoKnownDiff *known, int known_count, const RoLayoutReg *layout,
                       int layout_count, RoCmpStats *stats)
{
    RoDumpEntry ent[8];
    RoJobReg regs[8];
    RoDumpFrame frames[1];
    RoJob job;
    const RoJob *jobs[1];
    char why[256];
    int i;

    if (count > 8)
        return 0;
    for (i = 0; i < count; i++) {
        ent[i].Offset = offsets[i];
        ent[i].Value = ours[i];
        ent[i].Flags = 0u;
        regs[i].Offset = offsets[i];
        regs[i].Value = mpp[i];
        regs[i].Size = 0u;
    }
    ro_test_frame(&frames[0], ent, count);
    ro_test_job(&job, regs, count);
    jobs[0] = &job;
    return ro_test_compare_layout(frames, 1, jobs, 1, known, known_count, layout, layout_count,
                                  stats, why, sizeof(why));
}

/* 两个非地址项（已知差异或布局）是否落在同一单元、格式与偏移上且掩码重叠。 */
static int ro_tables_overlap(int unit_a, int format_a, uint32_t offset_a, uint32_t mask_a,
                             int unit_b, int format_b, uint32_t offset_b, uint32_t mask_b)
{
    if (unit_a != unit_b || offset_a != offset_b || (mask_a & mask_b) == 0u)
        return 0;
    return format_a == format_b || format_a == RO_KNOWN_ANY_FORMAT ||
           format_b == RO_KNOWN_ANY_FORMAT;
}

/* 地址落点的已知差异表的核对：Id 与 Source 不空、Id 不含空格；单元有核对表、格式不是
 * 任意格式；偏移与 SameAs（非 0 时）都是该单元该格式的地址寄存器；Block 与 SameAs 至少
 * 写一种，Block 写了时不空；寄存器条件至少有一个非空组，空组的各条都是空位，每条非空
 * 的条件值落在掩码里、条件偏移可写；RequiresEr 为 1 的组同样要有非空条件（容错位来自
 * 帧头，不是可写寄存器）。通过返回 1；不通过返回 0，Why 写第一处问题。 */
static int ro_known_place_check(const RoKnownPlace *items, int count, char *why, size_t cap)
{
    int i;

    for (i = 0; items && i < count; i++) {
        const RoKnownPlace *k = &items[i];
        const RKG_VID_VALID_UNIT *unit = RkgVidValidUnitOf((uint32_t)k->Unit);
        uint32_t kind = 0;

        if (!k->Id || !k->Id[0] || strchr(k->Id, ' ') || !k->Source || !k->Source[0]) {
            ro_cmp_why(why, cap, "place item %d at 0x%03X has an empty id or source", i,
                       (unsigned)k->Offset);
            return 0;
        }
        if (!unit || k->Format == RO_KNOWN_ANY_FORMAT || !unit->Address ||
            !unit->Writable((uint32_t)k->Format, k->Offset, &kind) ||
            !unit->Address((uint32_t)k->Format, k->Offset)) {
            ro_cmp_why(why, cap, "place item %s: offset 0x%03X is not a writable address register"
                       " of unit %d format %d", k->Id, (unsigned)k->Offset, k->Unit, k->Format);
            return 0;
        }
        if (k->SameAs && (!unit->Writable((uint32_t)k->Format, k->SameAs, &kind) ||
                          !unit->Address((uint32_t)k->Format, k->SameAs))) {
            ro_cmp_why(why, cap, "place item %s: same-as offset 0x%03X is not an address register",
                       k->Id, (unsigned)k->SameAs);
            return 0;
        }
        if ((!k->Block && !k->SameAs) || (k->Block && !k->Block[0])) {
            ro_cmp_why(why, cap, "place item %s names neither a block nor a same-as register",
                       k->Id);
            return 0;
        }
        {
            int groups = 0;
            int a;
            int t;

            for (a = 0; a < RO_PLACE_ALTS; a++) {
                const RoPlaceAlt *alt = &k->Any[a];

                for (t = 0; t < RO_PLACE_TERMS; t++) {
                    const RoPlaceTerm *term = &alt->All[t];

                    if (term->Mask == 0u) {
                        if (term->Offset || term->Value) {
                            ro_cmp_why(why, cap, "place item %s: condition group %d term %d has"
                                       " no mask but offset 0x%03X value 0x%08X", k->Id, a, t,
                                       (unsigned)term->Offset, (unsigned)term->Value);
                            return 0;
                        }
                        continue;
                    }
                    if (alt->All[0].Mask == 0u) {
                        ro_cmp_why(why, cap, "place item %s: condition group %d has an empty"
                                   " first term but a non-empty term %d", k->Id, a, t);
                        return 0;
                    }
                    if ((term->Value & ~term->Mask) != 0u ||
                        !unit->Writable((uint32_t)k->Format, term->Offset, &kind)) {
                        ro_cmp_why(why, cap, "place item %s: condition group %d term %d at 0x%03X"
                                   " mask 0x%08X value 0x%08X is outside the mask or not"
                                   " writable", k->Id, a, t, (unsigned)term->Offset,
                                   (unsigned)term->Mask, (unsigned)term->Value);
                        return 0;
                    }
                }
                if (alt->All[0].Mask != 0u)
                    groups++;
            }
            if (groups == 0) {
                ro_cmp_why(why, cap, "place item %s has no condition group", k->Id);
                return 0;
            }
        }
    }
    return 1;
}

/* 核对已知差异表与布局表：每项的单元有作业校验表、偏移在可写表里、地址类别与标志
 * 相符（任意格式的项不核这两条，两个地址方向互斥）；掩码非 0，MppBits、OursBits 不
 * 越出掩码；条件偏移在可写表里；布局项的掩码是连续的一段、规则有效，条件偏移可写、取值
 * 落在掩码里，不带条件时条件两列为 0，码流窗口项在同一单元格式里恰好一项长度、一项起始位；
 * Id 与 Source 不空、Id 不含空格；
 * 同一寄存器上的非地址项（两张表合起来）掩码不重叠；布局表内掩码重叠的两项靠条件区分。
 * 地址偏移一类的已知差异另核：三个地址类别互斥、偏移是地址寄存器。
 * 偏移布局表另核：偏移是地址寄存器、规则是四条之一、
 * SURFACE_COLMV 只在单元 1 的格式 0～2、配对寄存器只用于 SURFACE_COLMV 且是同一单元同一
 * 格式的地址寄存器。内存一类的已知差异另核：单元、格式与表名在表规格里、区间落在规格长度之内、
 * 同表的区间不重叠、出处不空；收窄列只用已定义的标志位、字节掩码不超过一字节，寄存器
 * 条件的偏移在可写表里，表内字节条件的字节在规格长度之内，不带对应标志时条件列为 0。
 * 通过返回 1；不通过返回 0，Why 写第一处问题。 */
static int ro_tables_check(const RoKnownDiff *known, int known_count, const RoKnownMem *known_mem,
                           int known_mem_count, const RoLayoutReg *layout, int layout_count,
                           const RoLayoutOffset *off_layout, int off_layout_count, char *why,
                           size_t cap)
{
    int i;
    int j;

    ro_cmp_why(why, cap, "the tables are consistent");
    for (i = 0; known && i < known_count; i++) {
        const RoKnownDiff *k = &known[i];
        const RKG_VID_VALID_UNIT *unit = RkgVidValidUnitOf((uint32_t)k->Unit);
        uint32_t addr_flags = k->Flags & (RO_KNOWN_F_ADDR_MPP_ZERO | RO_KNOWN_F_ADDR_MPP_NONZERO);
        int addr_item = addr_flags != 0u;
        int flag_item = (k->Flags & RO_KNOWN_F_ADDR_FLAG) != 0u;
        int off_item = (k->Flags & RO_KNOWN_F_ADDR_OFF) != 0u;
        uint32_t kind = 0;

        if (!k->Id || !k->Id[0] || strchr(k->Id, ' ') || !k->Source || !k->Source[0]) {
            ro_cmp_why(why, cap, "known item %d at 0x%03X has an empty id or source", i,
                       (unsigned)k->Offset);
            return 0;
        }
        if (!unit) {
            ro_cmp_why(why, cap, "known item %s names unit %d without a validation table", k->Id,
                       k->Unit);
            return 0;
        }
        if (addr_item && flag_item) {
            ro_cmp_why(why, cap, "known item %s carries both address categories", k->Id);
            return 0;
        }
        if (addr_flags == (RO_KNOWN_F_ADDR_MPP_ZERO | RO_KNOWN_F_ADDR_MPP_NONZERO)) {
            ro_cmp_why(why, cap, "known item %s carries both address directions", k->Id);
            return 0;
        }
        if (off_item && (addr_item || flag_item)) {
            ro_cmp_why(why, cap, "known item %s carries the address-offset flag with another"
                       " address category", k->Id);
            return 0;
        }
        if (k->Mask == 0u || (k->MppBits & ~k->Mask) || (k->OursBits & ~k->Mask)) {
            ro_cmp_why(why, cap, "known item %s at 0x%03X has mask 0x%08X with bits 0x%08X/0x%08X"
                       " outside it", k->Id, (unsigned)k->Offset, (unsigned)k->Mask,
                       (unsigned)k->MppBits, (unsigned)k->OursBits);
            return 0;
        }
        if (k->Format == RO_KNOWN_ANY_FORMAT)
            continue;
        if (!unit->Writable((uint32_t)k->Format, k->Offset, &kind)) {
            ro_cmp_why(why, cap, "known item %s: offset 0x%03X is not writable for format %d",
                       k->Id, (unsigned)k->Offset, k->Format);
            return 0;
        }
        if (flag_item) {
            /* 标志位项：必须落在地址寄存器里带标志的那几位上。 */
            uint32_t flag_mask = ro_cmp_addr_flag_mask(k->Unit, k->Format, k->Offset);

            if (!flag_mask || !unit->Address ||
                !unit->Address((uint32_t)k->Format, k->Offset)) {
                ro_cmp_why(why, cap, "known item %s: offset 0x%03X has no address flag bits",
                           k->Id, (unsigned)k->Offset);
                return 0;
            }
            if ((k->Mask & ~flag_mask) != 0u) {
                ro_cmp_why(why, cap, "known item %s: mask 0x%08X is outside the flag bits 0x%08X",
                           k->Id, (unsigned)k->Mask, (unsigned)flag_mask);
                return 0;
            }
        } else if (off_item) {
            /* 地址偏移项：偏移必须是这个单元这个格式的地址寄存器。 */
            if (!unit->Address || !unit->Address((uint32_t)k->Format, k->Offset)) {
                ro_cmp_why(why, cap, "known item %s: offset 0x%03X is not an address register",
                           k->Id, (unsigned)k->Offset);
                return 0;
            }
        } else if (addr_item !=
                   (unit->Address && unit->Address((uint32_t)k->Format, k->Offset) != 0u)) {
            ro_cmp_why(why, cap, "known item %s: the address flag does not match offset 0x%03X",
                       k->Id, (unsigned)k->Offset);
            return 0;
        }
        if ((k->Flags & RO_KNOWN_F_COND) &&
            !unit->Writable((uint32_t)k->Format, k->CondOffset, &kind)) {
            ro_cmp_why(why, cap, "known item %s: condition offset 0x%03X is not writable", k->Id,
                       (unsigned)k->CondOffset);
            return 0;
        }
    }
    for (i = 0; layout && i < layout_count; i++) {
        const RoLayoutReg *l = &layout[i];
        const RKG_VID_VALID_UNIT *unit = RkgVidValidUnitOf((uint32_t)l->Unit);
        uint32_t low = l->Mask & (~l->Mask + 1u);
        uint32_t run = low ? l->Mask / low : 0u;
        uint32_t kind = 0;

        if (!l->Id || !l->Id[0] || strchr(l->Id, ' ') || !l->Source || !l->Source[0]) {
            ro_cmp_why(why, cap, "layout item %d at 0x%03X has an empty id or source", i,
                       (unsigned)l->Offset);
            return 0;
        }
        if (!unit || !unit->Writable((uint32_t)l->Format, l->Offset, &kind) ||
            (unit->Address && unit->Address((uint32_t)l->Format, l->Offset) != 0u)) {
            ro_cmp_why(why, cap, "layout item %s: offset 0x%03X is not a writable value register",
                       l->Id, (unsigned)l->Offset);
            return 0;
        }
        if (run == 0u || (run & (run + 1u)) != 0u ||
            (l->Rule != RO_LAYOUT_COVER && l->Rule != RO_LAYOUT_LEN && l->Rule != RO_LAYOUT_BYTE &&
             l->Rule != RO_LAYOUT_WINDOW)) {
            ro_cmp_why(why, cap, "layout item %s: mask 0x%08X is not one run of bits or rule %d is"
                       " unknown", l->Id, (unsigned)l->Mask, l->Rule);
            return 0;
        }
        if (l->CondMask == 0u) {
            /* 不带条件：条件两列也写 0。 */
            if (l->CondOffset != 0u || l->CondValue != 0u) {
                ro_cmp_why(why, cap, "layout item %s: condition offset 0x%03X or value 0x%08X is"
                           " set without a condition mask", l->Id, (unsigned)l->CondOffset,
                           (unsigned)l->CondValue);
                return 0;
            }
        } else if (!unit->Writable((uint32_t)l->Format, l->CondOffset, &kind) ||
                   (l->CondValue & ~l->CondMask) != 0u) {
            /* 带条件：条件偏移可写，取值落在掩码里。 */
            ro_cmp_why(why, cap, "layout item %s: condition offset 0x%03X is not writable or"
                       " mask 0x%08X and value 0x%08X do not agree", l->Id,
                       (unsigned)l->CondOffset, (unsigned)l->CondMask,
                       (unsigned)l->CondValue);
            return 0;
        }
        if (l->Rule == RO_LAYOUT_WINDOW) {
            /* 码流窗口：同一单元同一格式恰好一项长度（掩码含 bit0）、一项起始位。 */
            const RoLayoutReg *len_item;
            const RoLayoutReg *bit_item;

            if (!ro_layout_window_pair(layout, layout_count, l->Unit, l->Format, &len_item,
                                       &bit_item)) {
                ro_cmp_why(why, cap, "layout item %s: unit %d format %d needs exactly one window"
                           " length item (mask with bit 0) and one window start-bit item", l->Id,
                           l->Unit, l->Format);
                return 0;
            }
        }
    }
    /* 偏移布局表：偏移是该单元该格式的地址寄存器，规则是四条之一；SURFACE_COLMV 只用于
     * 单元 1 的 HEVC、H.264 与 VP9（格式 0、1、2），它读的 reg020 是这三种格式的亮度平面
     * 大小；Pair 只用于 SURFACE_COLMV，非 0 时是同一单元同一格式的地址寄存器。 */
    for (i = 0; off_layout && i < off_layout_count; i++) {
        const RoLayoutOffset *l = &off_layout[i];
        const RKG_VID_VALID_UNIT *unit = RkgVidValidUnitOf((uint32_t)l->Unit);
        uint32_t kind = 0;

        if (!l->Id || !l->Id[0] || strchr(l->Id, ' ') || !l->Source || !l->Source[0]) {
            ro_cmp_why(why, cap, "offset layout item %d at 0x%03X has an empty id or source", i,
                       (unsigned)l->Offset);
            return 0;
        }
        if (!unit || !unit->Writable((uint32_t)l->Format, l->Offset, &kind) || !unit->Address ||
            !unit->Address((uint32_t)l->Format, l->Offset)) {
            ro_cmp_why(why, cap, "offset layout item %s: offset 0x%03X is not a writable address"
                       " register", l->Id, (unsigned)l->Offset);
            return 0;
        }
        if (l->Rule != RO_LAYOUT_COVER && l->Rule != RO_LAYOUT_PLACE &&
            l->Rule != RO_LAYOUT_SEGMAP && l->Rule != RO_LAYOUT_SURFACE_COLMV) {
            ro_cmp_why(why, cap, "offset layout item %s: rule %d is unknown", l->Id, l->Rule);
            return 0;
        }
        if (l->Rule == RO_LAYOUT_SURFACE_COLMV &&
            (l->Unit != 1 || l->Format < 0 || l->Format > 2)) {
            ro_cmp_why(why, cap, "offset layout item %s: the surface colmv rule reads the reg020"
                       " of unit 1 formats 0..2, not unit %d format %d", l->Id, l->Unit,
                       l->Format);
            return 0;
        }
        if (l->Pair != 0u && l->Rule != RO_LAYOUT_SURFACE_COLMV) {
            ro_cmp_why(why, cap, "offset layout item %s: pair 0x%03X is set on rule %d; only the"
                       " surface colmv rule reads it", l->Id, (unsigned)l->Pair, l->Rule);
            return 0;
        }
        if (l->Pair != 0u &&
            (!unit->Writable((uint32_t)l->Format, l->Pair, &kind) ||
             !unit->Address((uint32_t)l->Format, l->Pair))) {
            ro_cmp_why(why, cap, "offset layout item %s: pair 0x%03X is not a writable address"
                       " register of unit %d format %d", l->Id, (unsigned)l->Pair, l->Unit,
                       l->Format);
            return 0;
        }
    }
    for (i = 0; known && i < known_count; i++) {
        const RoKnownDiff *a = &known[i];

        /* 地址类的项（两个方向的地址项与地址偏移）不参与取值的掩码比较。 */
        if ((a->Flags & (RO_KNOWN_F_ADDR_MPP_ZERO | RO_KNOWN_F_ADDR_MPP_NONZERO)) ||
            (a->Flags & RO_KNOWN_F_ADDR_OFF))
            continue;
        for (j = i + 1; j < known_count; j++) {
            const RoKnownDiff *b = &known[j];

            if (!(b->Flags & (RO_KNOWN_F_ADDR_MPP_ZERO | RO_KNOWN_F_ADDR_MPP_NONZERO)) &&
                !(b->Flags & RO_KNOWN_F_ADDR_OFF) &&
                ro_tables_overlap(a->Unit, a->Format, a->Offset, a->Mask, b->Unit, b->Format,
                                  b->Offset, b->Mask)) {
                ro_cmp_why(why, cap, "known items %s and %s overlap at 0x%03X", a->Id, b->Id,
                           (unsigned)a->Offset);
                return 0;
            }
        }
        for (j = 0; layout && j < layout_count; j++) {
            const RoLayoutReg *b = &layout[j];

            if (ro_tables_overlap(a->Unit, a->Format, a->Offset, a->Mask, b->Unit, b->Format,
                                  b->Offset, b->Mask)) {
                ro_cmp_why(why, cap, "known item %s and layout item %s overlap at 0x%03X", a->Id,
                           b->Id, (unsigned)a->Offset);
                return 0;
            }
        }
    }
    for (i = 0; layout && i < layout_count; i++) {
        for (j = i + 1; j < layout_count; j++) {
            const RoLayoutReg *a = &layout[i];
            const RoLayoutReg *b = &layout[j];

            if (!ro_tables_overlap(a->Unit, a->Format, a->Offset, a->Mask, b->Unit, b->Format,
                                   b->Offset, b->Mask))
                continue;
            /* 掩码重叠的两项必须靠条件区分：至少一项带条件，且两处的条件不同，否则两项对
             * 同一情形给出两种规则。 */
            if (a->CondMask == 0u && b->CondMask == 0u) {
                ro_cmp_why(why, cap, "layout items %s and %s overlap at 0x%03X", a->Id, b->Id,
                           (unsigned)a->Offset);
                return 0;
            }
            if (a->CondOffset == b->CondOffset && a->CondMask == b->CondMask &&
                a->CondValue == b->CondValue) {
                ro_cmp_why(why, cap, "layout items %s and %s overlap at 0x%03X with the same"
                           " condition", a->Id, b->Id, (unsigned)a->Offset);
                return 0;
            }
        }
    }
    /* 内存一类的已知差异：表名在规格里、区间在规格长度之内、同表的区间不重叠。 */
    for (i = 0; known_mem && i < known_mem_count; i++) {
        const RoKnownMem *m = &known_mem[i];
        const RoTableSpec *spec;

        if (!m->Id || !m->Id[0] || strchr(m->Id, ' ') || !m->Source || !m->Source[0]) {
            ro_cmp_why(why, cap, "known memory item %d has an empty id or source", i);
            return 0;
        }
        if (!m->Table || !m->Table[0]) {
            ro_cmp_why(why, cap, "known memory item %s has an empty table name", m->Id);
            return 0;
        }
        spec = ro_table_spec(m->Unit, m->Format, m->Table);
        if (!spec) {
            ro_cmp_why(why, cap, "known memory item %s: the table is not in the table specification",
                       m->Id);
            return 0;
        }
        if (m->Length == 0u || m->Start > spec->Length || m->Length > spec->Length - m->Start) {
            ro_cmp_why(why, cap, "known memory item %s: the range +0x%X len=%u is outside the"
                       " %u-byte table", m->Id, (unsigned)m->Start, (unsigned)m->Length,
                       (unsigned)spec->Length);
            return 0;
        }
        if ((m->Flags & ~RO_KNOWN_MEM_F_ALL) != 0u || m->ByteMask > 0xFFu) {
            ro_cmp_why(why, cap, "known memory item %s: flags 0x%X carry an undefined bit or byte"
                       " mask 0x%X is wider than a byte", m->Id, (unsigned)m->Flags,
                       (unsigned)m->ByteMask);
            return 0;
        }
        if (m->Flags & RO_KNOWN_MEM_F_COND) {
            /* 寄存器条件：偏移在该单元该格式的可写表里，掩码非 0，取值不越出掩码。 */
            const RKG_VID_VALID_UNIT *unit = RkgVidValidUnitOf((uint32_t)m->Unit);
            uint32_t kind = 0;

            if (!unit || !unit->Writable((uint32_t)m->Format, m->CondOffset, &kind) ||
                m->CondMask == 0u || (m->CondValue & ~m->CondMask) != 0u) {
                ro_cmp_why(why, cap, "known memory item %s: condition offset 0x%03X is not writable"
                           " or mask 0x%08X and value 0x%08X do not agree", m->Id,
                           (unsigned)m->CondOffset, (unsigned)m->CondMask,
                           (unsigned)m->CondValue);
                return 0;
            }
        } else if (m->CondOffset || m->CondMask || m->CondValue) {
            ro_cmp_why(why, cap, "known memory item %s: condition columns are set without"
                       " RO_KNOWN_MEM_F_COND", m->Id);
            return 0;
        }
        if (m->Flags & RO_KNOWN_MEM_F_TCOND) {
            /* 表内字节条件：字节落在规格长度之内，掩码是一字节内的非 0 值，取值不越出掩码。 */
            if (m->TCondByte >= spec->Length || m->TCondMask == 0u || m->TCondMask > 0xFFu ||
                (m->TCondValue & ~m->TCondMask) != 0u) {
                ro_cmp_why(why, cap, "known memory item %s: table condition byte 0x%X is outside the"
                           " %u-byte table or mask 0x%X and value 0x%X do not agree", m->Id,
                           (unsigned)m->TCondByte, (unsigned)spec->Length,
                           (unsigned)m->TCondMask, (unsigned)m->TCondValue);
                return 0;
            }
        } else if (m->TCondByte || m->TCondMask || m->TCondValue) {
            ro_cmp_why(why, cap, "known memory item %s: table condition columns are set without"
                       " RO_KNOWN_MEM_F_TCOND", m->Id);
            return 0;
        }
        for (j = i + 1; j < known_mem_count; j++) {
            const RoKnownMem *n = &known_mem[j];

            if (n->Unit != m->Unit || n->Format != m->Format || strcmp(n->Table, m->Table) != 0)
                continue;
            if (m->Start < n->Start + n->Length && n->Start < m->Start + m->Length) {
                ro_cmp_why(why, cap, "known memory items %s and %s overlap in table %s", m->Id,
                           n->Id, m->Table);
                return 0;
            }
        }
    }
    return 1;
}

/* 核对表规格：每项的寄存器是该单元该格式的地址寄存器、表名在同一单元格式内唯一、
 * 长度大于 0；段表里每个单元格式至少一项。
 *
 * 返回 1 = 通过；0 = 不通过，Why 写第一处问题。 */
static int ro_tables_spec_check(const RoTableSpec *specs, int count, char *why, size_t cap)
{
    int i;
    int j;

    ro_cmp_why(why, cap, "the table specification is consistent");
    for (i = 0; specs && i < count; i++) {
        const RoTableSpec *spec = &specs[i];
        const RKG_VID_VALID_UNIT *unit = RkgVidValidUnitOf((uint32_t)spec->Unit);

        if (!spec->Name || !spec->Name[0]) {
            ro_cmp_why(why, cap, "table specification item %d has an empty name", i);
            return 0;
        }
        if (!unit) {
            ro_cmp_why(why, cap, "table %s: unit %d has no validation table", spec->Name,
                       spec->Unit);
            return 0;
        }
        if (!unit->Address || !unit->Address((uint32_t)spec->Format, spec->RegOffset)) {
            ro_cmp_why(why, cap, "table %s: register 0x%03X is not an address register of unit %d"
                       " for format %d", spec->Name, (unsigned)spec->RegOffset, spec->Unit,
                       spec->Format);
            return 0;
        }
        if (spec->Length == 0u) {
            ro_cmp_why(why, cap, "table %s: the length is 0", spec->Name);
            return 0;
        }
        for (j = 0; j < i; j++) {
            if (specs[j].Unit != spec->Unit || specs[j].Format != spec->Format)
                continue;
            if (strcmp(specs[j].Name, spec->Name) == 0) {
                ro_cmp_why(why, cap, "table %s: the name is used twice for unit %d format %d",
                           spec->Name, spec->Unit, spec->Format);
                return 0;
            }
        }
    }
    /* 段表里每个单元格式至少一项：这一段要比的表在规格里。 */
    for (i = 0; i < k_ro_segment_count; i++) {
        const RoSegment *seg = &k_ro_segments[i];
        int found = 0;

        for (j = 0; specs && j < count; j++) {
            if (specs[j].Unit == seg->Unit && specs[j].Format == seg->Format) {
                found = 1;
                break;
            }
        }
        if (!found) {
            ro_cmp_why(why, cap, "segment %s: unit %d format %d has no table in the specification",
                       seg->Name, seg->Unit, seg->Format);
            return 0;
        }
    }
    return 1;
}

/* 合成的 -dump 文本：三条写表条目、一行 entries=、一帧不提交的项，末尾有一行 TEST
 * （应跳过）。 */
static const char k_ro_test_dump[] =
    "DUMP testseg frame 0: entry 0 reg=0x030 flags=0x0000 value=0x00000001\n"
    "DUMP testseg frame 0: entry 1 reg=0x034 flags=0x0000 value=0x00000002\n"
    "DUMP testseg frame 0: entry 2 reg=0x200 flags=0x0001 value=0x30000000\n"
    "DUMP testseg frame 0: entries=3 addresses=1\n"
    "DUMP testseg frame 5: show_existing_frame surface[1]; not submitted\n"
    "TEST dump-testseg-0 PASS\n";

/* ---- 内存表的自测输入 ------------------------------------------------------------------------------------------------ */

/* 自测用的 HEVC spspps 表：一格 112 字节的真实字节（与设备替身的自测用同一组），
 * 64 格内容相同，整块 7,168 字节的 CRC32 是 0x11A71F1B。 */
static const uint8_t k_ro_test_cell[112] = {
    0x00,0x01,0x05,0x00,0x04,0x20,0x22,0xA7,0x37,0x03,0x00,0x04,0x00,0x00,0x02,0xFF,
    0x00,0x00,0x00,0x8C,0x00,0xB8,0x00,0x00,0x01,0x40,0x00,0x00,0xFC,0xFF,0xFF,0xFF,
    0x09,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x07,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xC0,0xFF,0xFF,0xFF,0xFF,
};

/* 自测用的一张表：7,168 字节（64 格）与改过三个字节的那一份。 */
#define RO_TEST_TABLE_BYTES 7168u
#define RO_TEST_CELL_BYTES  112u

static uint8_t g_ro_test_table[RO_TEST_TABLE_BYTES];
static uint8_t g_ro_test_table_diff[RO_TEST_TABLE_BYTES];

/* 把一格真实字节铺满 len 字节。 */
static void ro_test_table_bytes(uint8_t *out, uint32_t len)
{
    uint32_t i;

    for (i = 0; i < len; i++)
        out[i] = k_ro_test_cell[i % RO_TEST_CELL_BYTES];
}

/* 往缓冲区末尾追加一段文字（不越界）；返回新的长度。 */
static size_t ro_test_append(char *out, size_t cap, size_t n, const char *text)
{
    size_t len = strlen(text);

    if (n >= cap)
        return cap;
    if (n + len >= cap)
        len = cap - n - 1u;
    memcpy(out + n, text, len);
    n += len;
    out[n] = '\0';
    return n;
}

/* 往缓冲区末尾追加一行格式化后的文字（不越界）；返回新的长度。 */
static size_t ro_test_appendf(char *out, size_t cap, size_t n, const char *fmt, ...)
{
    char buf[256];
    va_list args;

    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    return ro_test_append(out, cap, n, buf);
}

/* 合成一段 -dump 文本：块图一行、写表条目两行，DUMPMEM 表头一行与十六进制行。
 *
 * data 是表的字节，hex_bytes 是十六进制行里写的字节数，header_bytes 是表头写的
 * bytes=，crc 是表头写的 crc=。with_map 为 0 时不写 DUMPMAP 行，with_mem 为 0 时
 * 不写 DUMPMEM 行。 */
static size_t ro_test_dump_text(char *out, size_t cap, const uint8_t *data, uint32_t hex_bytes,
                                uint32_t header_bytes, uint32_t crc, int with_map, int with_mem)
{
    static const char k_hex[] = "0123456789ABCDEF";
    size_t n = 0;
    uint32_t i;

    if (with_map)
        n = ro_test_append(out, cap, n,
                           "DUMPMAP hevc-main-320x240: block priv gpu=0x20001000 size=45056\n");
    n = ro_test_append(out, cap, n,
                       "DUMP hevc-main-320x240 frame 0: entry 0 reg=0x284 flags=0x0001"
                       " value=0x20008000\n"
                       "DUMP hevc-main-320x240 frame 0: entries=1 addresses=1\n");
    if (!with_mem)
        return n;
    n = ro_test_appendf(out, cap, n,
                        "DUMPMEM hevc-main-320x240 frame 0: table spspps reg=0x284 off=0x7000"
                        " bytes=%u crc=0x%08X\n",
                        (unsigned)header_bytes, (unsigned)crc);
    for (i = 0; i < hex_bytes; i += 64u) {
        uint32_t chunk = hex_bytes - i;
        uint32_t j;

        if (chunk > 64u)
            chunk = 64u;
        n = ro_test_appendf(out, cap, n,
                            "DUMPMEM hevc-main-320x240 frame 0: table spspps +0x%X ", (unsigned)i);
        for (j = 0; j < chunk && n + 2u < cap; j++) {
            out[n++] = k_hex[data[i + j] >> 4];
            out[n++] = k_hex[data[i + j] & 0x0Fu];
        }
        out[n] = '\0';
        n = ro_test_append(out, cap, n, "\n");
    }
    return n;
}

/* 地址落点自测的一帧：我方写表、块图与 MPP 的作业都由调用方给，段取内置段 seg_name
 * （单元与格式随段），帧头 error_resilient_mode 取 er；比较时带随程序编进来的偏移布局
 * 表与地址落点的已知差异表，不带已知差异表与布局表。返回 ro_cmp_segment 的结果；行收进
 * lines。 */
static int ro_test_place_seg(const char *seg_name, RoDumpEntry *ents, int ent_count,
                             RoDumpBlock *blocks, int block_count, RoJobReg *regs, int reg_count,
                             RoJobOffset *offsets, int offset_count, int er, RoCmpStats *stats,
                             char *lines, size_t lines_cap, char *why, size_t cap)
{
    const RoSegment *seg = &k_ro_segments[ro_segment_find(seg_name)];
    RoDumpFrame frames[1];
    RoDumpSeg dumped;
    RoJob job;
    const RoJob *jobs[1];
    RoCmpSink sink;

    memset(&dumped, 0, sizeof(dumped));
    snprintf(dumped.Name, sizeof(dumped.Name), "%s", seg->Name);
    dumped.Count = 1;
    dumped.Cap = 1;
    dumped.Frames = frames;
    dumped.BlockCount = block_count;
    dumped.BlockCap = block_count;
    dumped.Blocks = blocks;
    ro_test_frame(&frames[0], ents, ent_count);
    frames[0].HasEr = 1;
    frames[0].ErrorResilient = er;
    ro_test_job(&job, regs, reg_count);
    job.OffsetCount = offset_count;
    job.Offsets = offsets;
    jobs[0] = &job;

    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    lines[0] = '\0';
    return ro_cmp_segment(seg, &dumped, jobs, 1, NULL, NULL, 0, NULL, 0, NULL, 0,
                          RO_LAYOUT_OFF_PTR, RO_LAYOUT_OFF_COUNT, 1, &sink, stats, why, cap);
}

/* 一块块图。 */
static RoDumpBlock ro_test_block(const char *name, uint64_t gpu, uint64_t size)
{
    RoDumpBlock b;

    memset(&b, 0, sizeof(b));
    snprintf(b.Name, sizeof(b.Name), "%s", name);
    b.Gpu = gpu;
    b.Size = size;
    return b;
}

/* 一帧七个寄存器的写表与作业：reg020、reg075、reg103、reg131、reg168、reg169、reg170。
 * 我方取 ours[]，MPP 的三个值寄存器与我方相同，四个地址寄存器写非 0 的文件号；四块块图
 * 取 names[]、gpus[]、sizes[]。MPP 的偏移由调用方另给。 */
static void ro_test_vp9_frame(RoDumpEntry *ent, RoJobReg *regs, RoDumpBlock *blocks,
                              const uint32_t ours[7], const char *const names[4],
                              const uint64_t gpus[4], const uint64_t sizes[4])
{
    static const uint32_t offsets[7] = { 0x050u, 0x12Cu, 0x19Cu, 0x20Cu, 0x2A0u, 0x2A4u, 0x2A8u };
    int i;

    for (i = 0; i < 7; i++) {
        ent[i].Offset = offsets[i];
        ent[i].Value = ours[i];
        ent[i].Flags = (i >= 3) ? 0x0001u : 0u;
        regs[i].Offset = offsets[i];
        regs[i].Value = (i >= 3) ? 0x40u + (uint32_t)i : ours[i];
        regs[i].Size = 0u;
    }
    for (i = 0; i < 4; i++)
        blocks[i] = ro_test_block(names[i], gpus[i], sizes[i]);
}

/* 一帧比较的返回值、四个统计数与可选的两行是否都符合期望：line_a、line_b 为 NULL 时不核。 */
static int ro_test_vp9_place_is(int ret, const RoCmpStats *stats, int ok, int known, int layout,
                                int unknown, const char *lines, const char *line_a,
                                const char *line_b)
{
    return ret && stats->AddroffOk == (uint32_t)ok && stats->AddroffKnown == (uint32_t)known &&
           stats->AddroffLayout == (uint32_t)layout &&
           stats->AddroffUnknown == (uint32_t)unknown &&
           (!line_a || strstr(lines, line_a) != NULL) && (!line_b || strstr(lines, line_b) != NULL);
}

/* VP9 的段图与 colmv 落点：偏移布局表的 RO_LAYOUT_SEGMAP、RO_LAYOUT_SURFACE_COLMV 与地址
 * 落点的已知差异 vp9-segmap-last-zero、vp9-prev-colmv-self 的正反两例，以及落点表的核对
 * 拒绝坏项。两项已知差异的条件分三组（regoracle_known.h）：帧内帧（reg103 bit23 为 1）、
 * 容错帧（帧头 error_resilient_mode 为 1，且 reg075 bit15 为 1、reg103 bit21 与 bit22
 * 为 0）、宽高变化（reg075 bit19 为 0，只用于 reg168）；每组各有成立与不成立的例子，
 * 容错帧一组另有一例写表相同而帧头容错位为 0。
 *
 * 输入取解码探针 -scan -regs -mem 与 -dump -mem 对下面几帧的读数（MPP 的偏移取对照台
 * -v 对同一帧的 ADDROFF 行）：
 * - 容错帧：vp90-2-21-resize_inter_320x180_5_1-2 第 1 帧，reg020 0x2400、reg075
 *   0x000E8000（bit15 为 1）、reg103 0x4F100000（bit21～23 为 0）、reg131 与 reg170 都是
 *   0x200D0000（surface[1] 0x2009A000 加 0x36000）、reg168 0x2000C000（ctx 0x20002000
 *   加 0xA000）、reg169 0x20050000（segmap 起点）；MPP 的偏移 reg168 为 0、reg169 为
 *   0x48000、两个 colmv 为 0。
 * - 不轮换帧：vp9-conf-lf-deltas 第 1 帧，reg020 0x3000、reg075 0x000E0000（bit15 为 0）、
 *   reg103 0x7F700000、reg131 0x200FE000（surface[1] 0x200B6000 加 0x48000）、reg168
 *   0x20056000（segmap 0x20055000 加 0x1000）、reg169 0x20055000、reg170 0x200AF000
 *   （surface[0] 0x20067000 加 0x48000）；MPP 的偏移都为 0。
 * - 段图更新的非容错帧：vp90-2-09-aq2 第 1 帧，reg075 0x000F8000（bit15 为 1）、reg103
 *   0x7F700000（bit21、bit22 为 1），reg020 0x3000，块图与其余地址取上一帧的布局。
 * - 不容错的 intra_only 帧：vp90-2-16-intra-only 第 1 帧，reg020 0x3C00、reg075
 *   0x000C8000、reg103 0x4EF00000（bit23 为 1，bit21、bit22 为 1）、reg131 与 reg170 都是
 *   0x20128000（surface[1] 0x200CE000 加 0x5A000）、reg168 0x20015000（ctx 0x2000B000 加
 *   0xA000）、reg169 0x20059000（segmap 起点）。这一码流 MPP 一侧没有作业，MPP 的偏移
 *   取其它帧上同一组寄存器的读数（reg169 为 0x48000，其余为 0）。
 * - 宽高变化的非容错帧：vp90-2-05-resize 第 3 帧，reg020 0x3C00、reg075 0x00028000
 *   （bit19 为 0、bit15 为 1）、reg103 0x2F700000（bit21、bit22 为 1）、reg131 0x2011E000
 *   （surface[1] 0x200C4000 加 0x5A000）、reg168 0x2000B000（ctx 0x20001000 加 0xA000）、
 *   reg169 0x2004F000（segmap 起点）、reg170 0x20180000（surface[2] 0x20126000 加
 *   0x5A000）；MPP 的偏移 reg169 为 0x48000，其余为 0。 */
static void ro_cmp_place_selftest(RoTestReport *report)
{
    static char lines[8192];
    static const char *const resize_names[4] = { "ctx", "segmap", "surface[1]", "surface[2]" };
    static const uint64_t resize_gpus[4] = { 0x20002000ull, 0x20050000ull, 0x2009A000ull,
                                             0x200D4000ull };
    static const uint64_t resize_sizes[4] = { 319488ull, 8192ull, 236672ull, 236672ull };
    static const uint32_t resize_ours[7] = { 0x2400u, 0x000E8000u, 0x4F100000u, 0x200D0000u,
                                             0x2000C000u, 0x20050000u, 0x200D0000u };
    static const char *const lf_names[4] = { "ctx", "segmap", "surface[0]", "surface[1]" };
    static const uint64_t lf_gpus[4] = { 0x20007000ull, 0x20055000ull, 0x20067000ull,
                                         0x200B6000ull };
    static const uint64_t lf_sizes[4] = { 319488ull, 8192ull, 319616ull, 319616ull };
    static const uint32_t lf_ours[7] = { 0x3000u, 0x000E0000u, 0x7F700000u, 0x200FE000u,
                                         0x20056000u, 0x20055000u, 0x200AF000u };
    static const char *const io_names[4] = { "ctx", "segmap", "surface[1]", "surface[2]" };
    static const uint64_t io_gpus[4] = { 0x2000B000ull, 0x20059000ull, 0x200CE000ull,
                                         0x20130000ull };
    static const uint64_t io_sizes[4] = { 319488ull, 8192ull, 399488ull, 399488ull };
    static const uint32_t io_ours[7] = { 0x3C00u, 0x000C8000u, 0x4EF00000u, 0x20128000u,
                                         0x20015000u, 0x20059000u, 0x20128000u };
    static const char *const rs_names[4] = { "ctx", "segmap", "surface[1]", "surface[2]" };
    static const uint64_t rs_gpus[4] = { 0x20001000ull, 0x2004F000ull, 0x200C4000ull,
                                         0x20126000ull };
    static const uint64_t rs_sizes[4] = { 319488ull, 8192ull, 399488ull, 399488ull };
    static const uint32_t rs_ours[7] = { 0x3C00u, 0x00028000u, 0x2F700000u, 0x2011E000u,
                                         0x2000B000u, 0x2004F000u, 0x20180000u };
    char why[256];
    RoCmpStats stats;
    RoDumpEntry ent[7];
    RoDumpBlock blocks[4];
    RoJobReg regs[7];
    RoJobOffset offs[4];
    uint32_t ours[7];
    int ret;
    int pass;

    offs[0].RegIdx = 0x20Cu / 4u;
    offs[0].Offset = 0u;
    offs[1].RegIdx = 0x2A0u / 4u;
    offs[1].Offset = 0u;
    offs[2].RegIdx = 0x2A4u / 4u;
    offs[2].Offset = 0x48000u;
    offs[3].RegIdx = 0x2A8u / 4u;
    offs[3].Offset = 0u;

    /* 一帧的写表、块图、MPP 偏移与帧头容错位交给比较器，返回 ro_test_place_seg 的结果。 */
#define RO_TEST_VP9_RUN(o, names, gpus, sizes, off, off_count, er)                               \
    (ro_test_vp9_frame(ent, regs, blocks, (o), (names), (gpus), (sizes)),                      \
     ro_test_place_seg("vp9-conf-lf-deltas", ent, 7, blocks, 4, regs, 7, (off), (off_count),    \
                       (er), &stats, lines, sizeof(lines), why, sizeof(why)))

    /* 容错帧一组成立：容错帧上 reg168 指 ctx 的全 0 区、reg170 与 reg131 同址：两项记
     * addroff_known；reg131 与 reg169 按落点规则记 addroff_layout。 */
    ret = RO_TEST_VP9_RUN(resize_ours, resize_names, resize_gpus, resize_sizes, offs, 4, 1);
    pass = ro_test_vp9_place_is(ret, &stats, 0, 2, 2, 0, lines,
                                "reg=0x2A0 mpp_off=0x0 ours_off=0xA000 ours_block=ctx"
                                " known=vp9-segmap-last-zero",
                                "reg=0x2A8 mpp_off=0x0 ours_off=0x36000 ours_block=surface[1]"
                                " known=vp9-prev-colmv-self") &&
           strstr(lines, "reg=0x2A4 mpp_off=0x48000 ours_off=0x0 ours_block=segmap"
                         " layout=vp9-segmap-place") != NULL;
    ro_check(report, "cmp-vp9-place-rotate", pass,
             "the zero segment map and the own colmv of an error-resilient frame were not two"
             " addroff_known with the segment map and colmv placement as addroff_layout");

    /* 容错帧一组不成立（bit15 为 0）：同一帧把 reg075 的 bit15 改为 0，帧内帧与宽高变化
     * 两组也不成立：reg168 指 ctx 不是段图块，记 addroff_unknown；reg170 不再记 known，
     * 按 colmv 落点记 addroff_layout。 */
    memcpy(ours, resize_ours, sizeof(ours));
    ours[1] = 0x000E0000u;
    ret = RO_TEST_VP9_RUN(ours, resize_names, resize_gpus, resize_sizes, offs, 4, 1);
    pass = ro_test_vp9_place_is(ret, &stats, 0, 0, 3, 1, lines,
                                "ADDROFF vp9-conf-lf-deltas frame 0 reg=0x2A0 mpp_off=0x0"
                                " ours_off=0xA000 ours_block=ctx\n",
                                "reg=0x2A8 mpp_off=0x0 ours_off=0x36000 ours_block=surface[1]"
                                " layout=vp9-ref-colmv-place");
    ro_check(report, "cmp-vp9-place-no-rotate-zero", pass,
             "the zero segment map on a frame without segment map rotation was not unknown, or"
             " the own colmv stayed known without the condition");

    /* 容错帧一组不成立（帧头 error_resilient_mode 为 0）：同一帧的写表仍满足 bit15 为 1、
     * reg103 bit21 与 bit22 为 0，只有帧头的容错位为 0。两项已知差异都不放行：reg168 记
     * addroff_unknown，reg170 按 colmv 落点记 addroff_layout；帧内帧与宽高变化两组也不
     * 成立。 */
    ret = RO_TEST_VP9_RUN(resize_ours, resize_names, resize_gpus, resize_sizes, offs, 4, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 0, 0, 3, 1, lines,
                                "ADDROFF vp9-conf-lf-deltas frame 0 reg=0x2A0 mpp_off=0x0"
                                " ours_off=0xA000 ours_block=ctx\n",
                                "reg=0x2A8 mpp_off=0x0 ours_off=0x36000 ours_block=surface[1]"
                                " layout=vp9-ref-colmv-place");
    ro_check(report, "cmp-vp9-place-er-off", pass,
             "the zero segment map or the own colmv was accepted on a frame whose header says"
             " error_resilient_mode is 0");

    /* 容错帧一组不成立（bit21 或 bit22 为 1）：段图更新的非容错帧 vp90-2-09-aq2 第 1 帧
     * （bit15 为 1，reg103 0x7F700000），把 reg168 改指 ctx 的全 0 区、reg170 改与 reg131
     * 同址：reg168 记 addroff_unknown，reg170 按 colmv 落点记 addroff_layout（reg169 两边
     * 的偏移都为 0，记 addroff_ok）。容错帧的 reg103 只把 bit21 或只把 bit22 改为 1 时
     * 同样不放通。 */
    {
        static const uint32_t er_bits[2] = { 0x4F300000u, 0x4F500000u };
        int k;

        memcpy(ours, lf_ours, sizeof(ours));
        ours[1] = 0x000F8000u;
        ours[4] = 0x20011000u;
        ours[6] = ours[3];
        ret = RO_TEST_VP9_RUN(ours, lf_names, lf_gpus, lf_sizes, NULL, 0, 0);
        pass = ro_test_vp9_place_is(ret, &stats, 1, 0, 2, 1, lines,
                                    "reg=0x2A0 mpp_off=0x0 ours_off=0xA000 ours_block=ctx\n",
                                    "reg=0x2A8 mpp_off=0x0 ours_off=0x48000"
                                    " ours_block=surface[1] layout=vp9-ref-colmv-place");
        for (k = 0; k < 2; k++) {
            memcpy(ours, resize_ours, sizeof(ours));
            ours[2] = er_bits[k];
            ret = RO_TEST_VP9_RUN(ours, resize_names, resize_gpus, resize_sizes, offs, 4, 1);
            pass = pass && ro_test_vp9_place_is(ret, &stats, 0, 0, 3, 1, lines,
                                                "reg=0x2A0 mpp_off=0x0 ours_off=0xA000"
                                                " ours_block=ctx\n", NULL);
        }
        ro_check(report, "cmp-vp9-place-refresh-not-er", pass,
                 "a frame that refreshes or saves the context was taken as error-resilient for"
                 " the zero segment map or the own colmv");
    }

    /* 帧内帧一组成立：不容错的 intra_only 帧（reg103 bit21、bit22 为 1，容错帧一组不成立）
     * 上 reg168 指 ctx 的全 0 区、reg170 与 reg131 同址，两项记 addroff_known。 */
    ret = RO_TEST_VP9_RUN(io_ours, io_names, io_gpus, io_sizes, offs, 4, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 0, 2, 2, 0, lines,
                                "reg=0x2A0 mpp_off=0x0 ours_off=0xA000 ours_block=ctx"
                                " known=vp9-segmap-last-zero",
                                "reg=0x2A8 mpp_off=0x0 ours_off=0x5A000 ours_block=surface[1]"
                                " known=vp9-prev-colmv-self");
    ro_check(report, "cmp-vp9-place-intra-only", pass,
             "the zero segment map and the own colmv of a non-error-resilient intra-only frame"
             " were not two addroff_known");

    /* 帧内帧一组不成立：同一帧把 reg103 的 bit23 改为 0（0x4E700000），其余两组也不成立：
     * reg168 记 addroff_unknown，reg170 按 colmv 落点记 addroff_layout。 */
    memcpy(ours, io_ours, sizeof(ours));
    ours[2] = 0x4E700000u;
    ret = RO_TEST_VP9_RUN(ours, io_names, io_gpus, io_sizes, offs, 4, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 0, 0, 3, 1, lines,
                                "reg=0x2A0 mpp_off=0x0 ours_off=0xA000 ours_block=ctx\n",
                                "reg=0x2A8 mpp_off=0x0 ours_off=0x5A000 ours_block=surface[1]"
                                " layout=vp9-ref-colmv-place");
    ro_check(report, "cmp-vp9-place-intra-only-off", pass,
             "the zero segment map or the own colmv was accepted on an inter frame that is"
             " neither error-resilient nor resized");

    /* 宽高变化一组成立：宽高变化的非容错帧上 reg168 指 ctx 的全 0 区，记 addroff_known；
     * reg170 指上一帧的 colmv（surface[2]），按 colmv 落点记 addroff_layout。 */
    ret = RO_TEST_VP9_RUN(rs_ours, rs_names, rs_gpus, rs_sizes, offs, 4, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 0, 1, 3, 0, lines,
                                "reg=0x2A0 mpp_off=0x0 ours_off=0xA000 ours_block=ctx"
                                " known=vp9-segmap-last-zero",
                                "reg=0x2A8 mpp_off=0x0 ours_off=0x5A000 ours_block=surface[2]"
                                " layout=vp9-ref-colmv-place");
    ro_check(report, "cmp-vp9-place-resized", pass,
             "the zero segment map of a resized frame was not addroff_known, or its previous"
             " colmv was not placed as a colmv");

    /* 宽高变化一组不成立：同一帧把 reg075 的 bit19 改为 1（0x000A8000），reg168 记
     * addroff_unknown。宽高变化一组不用于 reg170：把 reg170 改与 reg131 同址，它不记
     * known，按 colmv 落点记 addroff_layout。 */
    memcpy(ours, rs_ours, sizeof(ours));
    ours[1] = 0x000A8000u;
    ret = RO_TEST_VP9_RUN(ours, rs_names, rs_gpus, rs_sizes, offs, 4, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 0, 0, 3, 1, lines,
                                "reg=0x2A0 mpp_off=0x0 ours_off=0xA000 ours_block=ctx\n", NULL);
    memcpy(ours, rs_ours, sizeof(ours));
    ours[6] = ours[3];
    ret = RO_TEST_VP9_RUN(ours, rs_names, rs_gpus, rs_sizes, offs, 4, 0);
    pass = pass && ro_test_vp9_place_is(ret, &stats, 0, 1, 3, 0, lines,
                                        "known=vp9-segmap-last-zero",
                                        "reg=0x2A8 mpp_off=0x0 ours_off=0x5A000"
                                        " ours_block=surface[1] layout=vp9-ref-colmv-place");
    ro_check(report, "cmp-vp9-place-resized-off", pass,
             "the zero segment map was accepted on a frame of unchanged size, or the own colmv"
             " was accepted on a resized frame that is not error-resilient");

    /* 宽高不变的不轮换帧上段图两半与两块表面的 colmv：reg169 两边的偏移都为 0、落点成立，
     * 记 addroff_ok；其余三处记 addroff_layout。 */
    ret = RO_TEST_VP9_RUN(lf_ours, lf_names, lf_gpus, lf_sizes, NULL, 0, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 1, 0, 3, 0, lines, NULL, NULL);
    ro_check(report, "cmp-vp9-place-plain", pass,
             "the segment map halves and the surface colmv of a plain inter frame were not one"
             " addroff_ok and three addroff_layout");

    /* 宽高变小的帧：vp90-2-21-resize_inter_1280x720_5_1-2 的段图块按段首 1280x720 分配为
     * 16384 字节，第 10 帧起（640x360）reg169 指块内 0x1000，不到一半，落点成立；块内
     * 0x3000 超过一半，不成立。 */
    {
        static const uint64_t big_sizes[4] = { 319488ull, 16384ull, 319616ull, 319616ull };

        memcpy(ours, lf_ours, sizeof(ours));
        ours[5] = 0x20056000u;
        ret = RO_TEST_VP9_RUN(ours, lf_names, lf_gpus, big_sizes, NULL, 0, 0);
        pass = ro_test_vp9_place_is(ret, &stats, 0, 0, 4, 0, lines, NULL, NULL);
        ours[5] = 0x20058000u;
        ret = RO_TEST_VP9_RUN(ours, lf_names, lf_gpus, big_sizes, NULL, 0, 0);
        pass = pass && ro_test_vp9_place_is(ret, &stats, 0, 0, 3, 1, lines,
                                            "reg=0x2A4 mpp_off=0x0 ours_off=0x3000"
                                            " ours_block=segmap\n", NULL);
        ro_check(report, "cmp-vp9-place-segmap-shrunk", pass,
                 "the second segment map of a shrunk frame was not placed inside the first half,"
                 " or an offset past the half was accepted");
    }

    /* 反例：reg170 指 surface[0] 的亮度（块内偏移 0，与 MPP 的偏移 0 相等）、reg169 指 ctx
     * 的起点、reg168 指段图块里不是两半之一的 0x800：三处都记 addroff_unknown；只比偏移时
     * 前两处会记 addroff_ok。 */
    memcpy(ours, lf_ours, sizeof(ours));
    ours[4] = 0x20055800u;
    ours[5] = 0x20007000u;
    ours[6] = 0x20067000u;
    ret = RO_TEST_VP9_RUN(ours, lf_names, lf_gpus, lf_sizes, NULL, 0, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 0, 0, 1, 3, lines,
                                "reg=0x2A0 mpp_off=0x0 ours_off=0x800 ours_block=segmap\n",
                                "reg=0x2A4 mpp_off=0x0 ours_off=0x0 ours_block=ctx\n") &&
           strstr(lines, "reg=0x2A8 mpp_off=0x0 ours_off=0x0 ours_block=surface[0]\n") != NULL;
    ro_check(report, "cmp-vp9-place-wrong-block", pass,
             "a colmv at a surface's luma, a segment map in the context block or off the two"
             " halves was not unknown");

    /* 反例：容错帧上 reg168 指 ctx 的另一处（0xB000）、reg170 指另一块表面的 colmv：前者
     * 落点不成立记 addroff_unknown；后者不与 reg131 同址，按 colmv 落点记 addroff_layout。 */
    memcpy(ours, resize_ours, sizeof(ours));
    ours[4] = 0x2000D000u;
    ours[6] = 0x2010A000u;
    ret = RO_TEST_VP9_RUN(ours, resize_names, resize_gpus, resize_sizes, offs, 4, 1);
    pass = ro_test_vp9_place_is(ret, &stats, 0, 0, 3, 1, lines,
                                "ADDROFF vp9-conf-lf-deltas frame 0 reg=0x2A0 mpp_off=0x0"
                                " ours_off=0xB000 ours_block=ctx\n",
                                "reg=0x2A8 mpp_off=0x0 ours_off=0x36000 ours_block=surface[2]"
                                " layout=vp9-ref-colmv-place");
    ro_check(report, "cmp-vp9-place-rotate-wrong", pass,
             "a segment map address off the zero area was not unknown on a rotation frame, or"
             " another surface's colmv was taken as the own colmv");
#undef RO_TEST_VP9_RUN

    /* 落点表的核对：既不写块名也不写 SameAs 的项、没有非空条件组的项、条件组首条为空而
     * 次条不空的项、偏移不是地址寄存器的项都被拒绝，原因写项的标识或偏移。 */
    {
        static const RoKnownPlace bad_target[1] = {
            { 1, 2, 0x2A0u, NULL, 0u, 0u,
              { RO_KNOWN_VP9_INTRA, RO_KNOWN_VP9_NO_ALT, RO_KNOWN_VP9_NO_ALT },
              "test-no-target", "test", "this file" }
        };
        static const RoKnownPlace bad_cond[1] = {
            { 1, 2, 0x2A0u, "ctx", 0u, 0u,
              { RO_KNOWN_VP9_NO_ALT, RO_KNOWN_VP9_NO_ALT, RO_KNOWN_VP9_NO_ALT },
              "test-no-cond", "test", "this file" }
        };
        static const RoKnownPlace bad_group[1] = {
            { 1, 2, 0x2A0u, "ctx", 0u, 0u,
              { { 0, { { 0u, 0u, 0u }, { 0x12Cu, 0x8000u, 0x8000u } } }, RO_KNOWN_VP9_INTRA,
                RO_KNOWN_VP9_NO_ALT },
              "test-hollow-group", "test", "this file" }
        };
        static const RoKnownPlace bad_reg[1] = {
            { 1, 2, 0x12Cu, "ctx", 0u, 0u,
              { RO_KNOWN_VP9_INTRA, RO_KNOWN_VP9_NO_ALT, RO_KNOWN_VP9_NO_ALT },
              "test-value-reg", "test", "this file" }
        };
        char why_t[256];
        char why_c[256];
        char why_g[256];
        char why_r[256];

        pass = !ro_known_place_check(bad_target, 1, why_t, sizeof(why_t)) &&
               strstr(why_t, "test-no-target") != NULL &&
               !ro_known_place_check(bad_cond, 1, why_c, sizeof(why_c)) &&
               strstr(why_c, "test-no-cond has no condition group") != NULL &&
               !ro_known_place_check(bad_group, 1, why_g, sizeof(why_g)) &&
               strstr(why_g, "test-hollow-group: condition group 0") != NULL &&
               !ro_known_place_check(bad_reg, 1, why_r, sizeof(why_r)) &&
               strstr(why_r, "0x12C") != NULL;
        ro_check(report, "known-place-wellformed-rejects", pass,
                 "a place item without a target, without a condition group, with a hollow"
                 " condition group or on a value register was accepted");
    }

    /* 帧头行里的容错位：两条 -dump 帧头行分别写 error_resilient=1 与 0，读回的比特与
     * 帧号对得上；取值不是 0/1 时按读入错误拒绝（不知容错位时不能放行）。 */
    {
        static const char er_one[] =
            "DUMP vp9-conf-lf-deltas frame 0: 320x180 profile=0 key show=1 intra_only=0"
            " error_resilient=1; ctx_idx=0 refresh_ctx=0 parallel=1 reset=0 tile_cols=1"
            " tile_rows=1 header 14 + 0, feedback 0\n";
        static const char er_zero[] =
            "DUMP vp9-conf-lf-deltas frame 0: 320x180 profile=0 key show=1 intra_only=0"
            " error_resilient=0; ctx_idx=0 refresh_ctx=0 parallel=1 reset=0 tile_cols=1"
            " tile_rows=1 header 14 + 0, feedback 0\n";
        static const char er_bad[] =
            "DUMP vp9-conf-lf-deltas frame 0: 320x180 profile=0 key show=1 intra_only=0"
            " error_resilient=2; ctx_idx=0 refresh_ctx=0 parallel=1 reset=0 tile_cols=1"
            " tile_rows=1 header 14 + 0, feedback 0\n";
        RoDumpDoc one;
        RoDumpDoc zero;
        RoDumpDoc bad;
        int ok_one;
        int ok_zero;
        int ok_bad;

        memset(&one, 0, sizeof(one));
        memset(&zero, 0, sizeof(zero));
        memset(&bad, 0, sizeof(bad));
        ok_one = ro_dump_parse(er_one, &one, why, sizeof(why)) && one.Count == 1 &&
                 one.Segs[0].Count == 1 && one.Segs[0].Frames[0].HasEr &&
                 one.Segs[0].Frames[0].ErrorResilient == 1;
        ok_zero = ro_dump_parse(er_zero, &zero, why, sizeof(why)) && zero.Count == 1 &&
                  zero.Segs[0].Count == 1 && zero.Segs[0].Frames[0].HasEr &&
                  zero.Segs[0].Frames[0].ErrorResilient == 0;
        ok_bad = !ro_dump_parse(er_bad, &bad, why, sizeof(why)) &&
                 strstr(why, "error_resilient") != NULL;
        ro_check(report, "dump-parse-vp9-er", ok_one && ok_zero && ok_bad,
                 "the VP9 dump error_resilient field did not read back as 1 and 0, or an"
                 " unusable value was accepted");
        ro_dump_free(&one);
        ro_dump_free(&zero);
        ro_dump_free(&bad);
    }
}

/* H.264 与 HEVC 一帧七个寄存器的写表与作业：reg020（0x050）、reg130（0x208）、reg131
 * （0x20C）、reg164、reg165（0x290、0x294）、reg181、reg182（0x2D4、0x2D8）。我方取
 * ours[]，MPP 的 reg020 与我方相同，六个地址寄存器写非 0 的文件号、不记缓冲内偏移；
 * 三块表面 surface[0..2] 取 gpus[] 与同一个 size。skip 是 0～6 时我方写表不写 ours[skip]
 * 那一项（MPP 一侧照写），为 -1 时七项都写。返回我方写表的条数。 */
static int ro_test_colmv_frame(RoDumpEntry *ent, RoJobReg *regs, RoDumpBlock *blocks,
                               const uint32_t ours[7], const uint64_t gpus[3], uint64_t size,
                               int skip)
{
    static const uint32_t offsets[7] = { 0x050u, 0x208u, 0x20Cu, 0x290u, 0x294u, 0x2D4u, 0x2D8u };
    static const char *const names[3] = { "surface[0]", "surface[1]", "surface[2]" };
    int n = 0;
    int i;

    for (i = 0; i < 7; i++) {
        regs[i].Offset = offsets[i];
        regs[i].Value = (i >= 1) ? 0x40u + (uint32_t)i : ours[i];
        regs[i].Size = 0u;
        if (i == skip)
            continue;
        ent[n].Offset = offsets[i];
        ent[n].Value = ours[i];
        ent[n].Flags = (i >= 1) ? 0x0001u : 0u;
        n++;
    }
    for (i = 0; i < 3; i++)
        blocks[i] = ro_test_block(names[i], gpus[i], size);
    return n;
}

/* H.264 与 HEVC 的 colmv 落点与配对：偏移布局表的 RO_LAYOUT_SURFACE_COLMV 用于 reg131
 * （配 reg130）与 reg181～196（配 reg164～179）的正反例，以及表核对拒绝坏的配对项。
 *
 * 输入取解码探针 -dump -mem 对内置段的读数（块图取 DUMPMAP 的 surface[0..2]）：
 * - h264-main-b 第 2 帧：reg020 0x12C0（colmv 起点 0x1C200）、reg130 0x20073000
 *   （surface[2]）、reg131 0x2008F200（surface[2] 加 0x1C200）、reg164 0x20011000
 *   （surface[0]）、reg165 0x20042000（surface[1]）、reg181 0x2002D200（surface[0] 加
 *   0x1C200）、reg182 0x2005E200（surface[1] 加 0x1C200）；三块表面 0x20011000、
 *   0x20042000、0x20073000，各 197376 字节。
 * - hevc-main-1280x720 第 2 帧：reg020 0xF000（colmv 起点 0x168000）、reg130 0x2031C000
 *   （surface[2]）、reg131 0x20484000、reg164 0x2002C000、reg165 0x201A4000、reg181
 *   0x20194000、reg182 0x2030C000；三块表面 0x2002C000、0x201A4000、0x2031C000，各
 *   1536256 字节。
 * - hevc-main10-320x240 第 2 帧（10 位）：reg020 0x3000（colmv 起点 0x48000）、reg130
 *   0x200AB000（surface[2]）、reg131 0x200F3000、reg164 与 reg165 0x20060000
 *   （surface[1]）、reg181 与 reg182 0x200A8000；三块表面 0x20015000、0x20060000、
 *   0x200AB000，各 303232 字节。
 * MPP 的偏移不记（取 0），与 MPP 把 colmv 放在自己的缓冲里一致；改动的值标"设想值"。 */
static void ro_cmp_colmv_pair_selftest(RoTestReport *report)
{
    static char lines[8192];
    static const uint32_t h264_ours[7] = { 0x12C0u, 0x20073000u, 0x2008F200u, 0x20011000u,
                                           0x20042000u, 0x2002D200u, 0x2005E200u };
    static const uint64_t h264_gpus[3] = { 0x20011000ull, 0x20042000ull, 0x20073000ull };
    static const uint32_t hevc_ours[7] = { 0xF000u, 0x2031C000u, 0x20484000u, 0x2002C000u,
                                           0x201A4000u, 0x20194000u, 0x2030C000u };
    static const uint64_t hevc_gpus[3] = { 0x2002C000ull, 0x201A4000ull, 0x2031C000ull };
    static const uint32_t hevc10_ours[7] = { 0x3000u, 0x200AB000u, 0x200F3000u, 0x20060000u,
                                             0x20060000u, 0x200A8000u, 0x200A8000u };
    static const uint64_t hevc10_gpus[3] = { 0x20015000ull, 0x20060000ull, 0x200AB000ull };
    char why[256];
    RoCmpStats stats;
    RoDumpEntry ent[7];
    RoDumpBlock blocks[3];
    RoJobReg regs[7];
    RoJobOffset offs[1];
    uint32_t ours[7];
    int count;
    int ret;
    int pass;

    /* 一帧的写表、块图与 MPP 偏移交给比较器，返回 ro_test_place_seg 的结果。 */
#define RO_TEST_COLMV_RUN(seg, o, gpus, size, skip, off, off_count)                             \
    (count = ro_test_colmv_frame(ent, regs, blocks, (o), (gpus), (size), (skip)),              \
     ro_test_place_seg((seg), ent, count, blocks, 3, regs, 7, (off), (off_count), 0, &stats,    \
                       lines, sizeof(lines), why, sizeof(why)))

    /* 正例（H.264）：reg131 与 reg181、reg182 落在各自表面的 colmv 起点、与 reg130、
     * reg164、reg165 同块，记 addroff_layout；三个亮度地址两边的偏移都为 0，记 addroff_ok。
     * MPP 的 reg131 偏移取设想值 0x1C200（与我方相等）时同样核落点，记 addroff_ok。 */
    ret = RO_TEST_COLMV_RUN("h264-main-b", h264_ours, h264_gpus, 197376ull, -1, NULL, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 3, 0, 3, 0, lines,
                                "reg=0x20C mpp_off=0x0 ours_off=0x1C200 ours_block=surface[2]"
                                " layout=h264-colmv-place",
                                "reg=0x2D4 mpp_off=0x0 ours_off=0x1C200 ours_block=surface[0]"
                                " layout=h264-ref-colmv-place");
    offs[0].RegIdx = 0x20Cu / 4u;
    offs[0].Offset = 0x1C200u;
    ret = RO_TEST_COLMV_RUN("h264-main-b", h264_ours, h264_gpus, 197376ull, -1, offs, 1);
    pass = pass && ro_test_vp9_place_is(ret, &stats, 4, 0, 2, 0, lines, NULL, NULL);
    ro_check(report, "cmp-colmv-h264-place", pass,
             "the H.264 current and reference colmv at their own surfaces' colmv start were not"
             " placed as addroff_layout (or addroff_ok with equal offsets)");

    /* 正例（HEVC 8 位与 10 位）：同上。 */
    ret = RO_TEST_COLMV_RUN("hevc-main-1280x720", hevc_ours, hevc_gpus, 1536256ull, -1, NULL, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 3, 0, 3, 0, lines,
                                "reg=0x20C mpp_off=0x0 ours_off=0x168000 ours_block=surface[2]"
                                " layout=hevc-colmv-place",
                                "reg=0x2D4 mpp_off=0x0 ours_off=0x168000 ours_block=surface[0]"
                                " layout=hevc-ref-colmv-place");
    ret = RO_TEST_COLMV_RUN("hevc-main10-320x240", hevc10_ours, hevc10_gpus, 303232ull, -1, NULL,
                            0);
    pass = pass && ro_test_vp9_place_is(ret, &stats, 3, 0, 3, 0, lines,
                                        "reg=0x20C mpp_off=0x0 ours_off=0x48000"
                                        " ours_block=surface[2] layout=hevc-colmv-place",
                                        "reg=0x2D8 mpp_off=0x0 ours_off=0x48000"
                                        " ours_block=surface[1] layout=hevc-ref-colmv-place");
    ro_check(report, "cmp-colmv-hevc-place", pass,
             "the HEVC current and reference colmv (8-bit and 10-bit) at their own surfaces'"
             " colmv start were not placed as addroff_layout");

    /* 反例（指到亮度起点，设想值）：H.264 reg131 改为 surface[2] 的基址 0x20073000，块内
     * 偏移 0 与 MPP 的 0 相等，只比偏移时会记 addroff_ok；落点不成立，记 addroff_unknown。 */
    memcpy(ours, h264_ours, sizeof(ours));
    ours[2] = 0x20073000u;
    ret = RO_TEST_COLMV_RUN("h264-main-b", ours, h264_gpus, 197376ull, -1, NULL, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 3, 0, 2, 1, lines,
                                "ADDROFF h264-main-b frame 0 reg=0x20C mpp_off=0x0 ours_off=0x0"
                                " ours_block=surface[2] pair=0x208 pair_block=surface[2]\n",
                                NULL);
    ro_check(report, "cmp-colmv-luma-start", pass,
             "an H.264 current colmv at the luma start of its surface was not addroff_unknown");

    /* 反例（指到另一表面的 colmv，设想值）：HEVC reg181 改为 surface[1] 的 colmv 起点
     * 0x2030C000（块内偏移与正例相同），reg164 仍是 surface[0]：配对不成立，记
     * addroff_unknown，行尾写配对寄存器与它的块。 */
    memcpy(ours, hevc_ours, sizeof(ours));
    ours[5] = 0x2030C000u;
    ret = RO_TEST_COLMV_RUN("hevc-main-1280x720", ours, hevc_gpus, 1536256ull, -1, NULL, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 3, 0, 2, 1, lines,
                                "ADDROFF hevc-main-1280x720 frame 0 reg=0x2D4 mpp_off=0x0"
                                " ours_off=0x168000 ours_block=surface[1] pair=0x290"
                                " pair_block=surface[0]\n", NULL);
    ro_check(report, "cmp-colmv-other-surface", pass,
             "an HEVC reference colmv at another surface's colmv start was not addroff_unknown");

    /* 反例（偏移错一个对齐单位，设想值）：H.264 reg182 加 128（0x2005E280）。 */
    memcpy(ours, h264_ours, sizeof(ours));
    ours[6] = 0x2005E280u;
    ret = RO_TEST_COLMV_RUN("h264-main-b", ours, h264_gpus, 197376ull, -1, NULL, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 3, 0, 2, 1, lines,
                                "ADDROFF h264-main-b frame 0 reg=0x2D8 mpp_off=0x0"
                                " ours_off=0x1C280 ours_block=surface[1] pair=0x294"
                                " pair_block=surface[1]\n", NULL);
    ro_check(report, "cmp-colmv-off-by-align", pass,
             "an H.264 reference colmv 128 bytes past the colmv start was not addroff_unknown");

    /* 反例（配对寄存器缺失，设想值）：本帧去掉我方的 reg130，reg131 的配对不成立，记
     * addroff_unknown，行尾的 pair_block 写 -。reg130 两边的取值另记一处取值差异，不在
     * 地址偏移的计数里。 */
    ret = RO_TEST_COLMV_RUN("h264-main-b", h264_ours, h264_gpus, 197376ull, 1, NULL, 0);
    pass = ro_test_vp9_place_is(ret, &stats, 2, 0, 2, 1, lines,
                                "ADDROFF h264-main-b frame 0 reg=0x20C mpp_off=0x0"
                                " ours_off=0x1C200 ours_block=surface[2] pair=0x208"
                                " pair_block=-\n", NULL);
    ro_check(report, "cmp-colmv-pair-missing", pass,
             "an H.264 current colmv without the paired output address was not addroff_unknown");
#undef RO_TEST_COLMV_RUN

    /* 表核对：SURFACE_COLMV 用于单元 2、配对寄存器不是地址寄存器、配对寄存器用在 PLACE
     * 规则上的项都被拒绝，原因写项的标识；同一单元同一格式的地址寄存器配对通过。 */
    {
        static const RoLayoutOffset good[1] = {
            { 1, 1, 0x20Cu, RO_LAYOUT_SURFACE_COLMV, "test-pair-good", "test", "this file",
              0x208u }
        };
        static const RoLayoutOffset bad_unit[1] = {
            { 2, 17, 0x214u, RO_LAYOUT_SURFACE_COLMV, "test-colmv-av1", "test", "this file", 0u }
        };
        static const RoLayoutOffset bad_pair[1] = {
            { 1, 1, 0x20Cu, RO_LAYOUT_SURFACE_COLMV, "test-pair-value", "test", "this file",
              0x050u }
        };
        static const RoLayoutOffset bad_rule[1] = {
            { 1, 1, 0x20Cu, RO_LAYOUT_PLACE, "test-pair-place", "test", "this file", 0x208u }
        };
        char why_u[256];
        char why_p[256];
        char why_r[256];

        pass = ro_tables_check(NULL, 0, NULL, 0, NULL, 0, good, 1, why, sizeof(why)) &&
               !ro_tables_check(NULL, 0, NULL, 0, NULL, 0, bad_unit, 1, why_u, sizeof(why_u)) &&
               strstr(why_u, "test-colmv-av1") != NULL &&
               !ro_tables_check(NULL, 0, NULL, 0, NULL, 0, bad_pair, 1, why_p, sizeof(why_p)) &&
               strstr(why_p, "test-pair-value: pair 0x050") != NULL &&
               !ro_tables_check(NULL, 0, NULL, 0, NULL, 0, bad_rule, 1, why_r, sizeof(why_r)) &&
               strstr(why_r, "test-pair-place: pair 0x208") != NULL;
        ro_check(report, "layout-off-pair-wellformed", pass,
                 "a surface colmv item outside unit 1 formats 0..2, a pair on a value register or"
                 " a pair on another rule was accepted, or a valid pair was rejected");
    }
}

/* 内存表的自测。
 *
 * 公共输入是一段 hevc-main-320x240（单元 1、格式 0）的第 0 帧：MPP 一侧的 spspps
 * 是 64 格真实字节组成的 7,168 字节（CRC32 0x11A71F1B），我方一侧的 DUMPMEM 文本
 * 由同一字节数组生成。 */
static void ro_cmp_mem_selftest(RoTestReport *report)
{
    static char text[32768];
    static char lines[4096];
    char why[256];
    char spec_why[256];
    RoCmpStats stats;
    RoDumpEntry ent[1];
    RoDumpFrame frames[1];
    RoJobReg regs[1];
    RoJob job;
    RoJobTable tables[1];
    uint32_t base_crc;
    uint32_t diff_crc;
    int pass;

    ro_test_table_bytes(g_ro_test_table, RO_TEST_TABLE_BYTES);
    memcpy(g_ro_test_table_diff, g_ro_test_table, RO_TEST_TABLE_BYTES);
    g_ro_test_table_diff[0x155] ^= 0x01u;
    g_ro_test_table_diff[0x156] ^= 0x01u;
    g_ro_test_table_diff[0x1000] ^= 0x01u;
    base_crc = ro_crc32(g_ro_test_table, RO_TEST_TABLE_BYTES);
    diff_crc = ro_crc32(g_ro_test_table_diff, RO_TEST_TABLE_BYTES);

    ent[0].Offset = 0x284u;
    ent[0].Value = 0x20008000u;
    ent[0].Flags = 0x0001u;
    ro_test_frame(&frames[0], ent, 1);
    regs[0].Offset = 0x284u;
    regs[0].Value = 0x20008000u;
    regs[0].Size = 0u;
    ro_test_job(&job, regs, 1);
    memset(tables, 0, sizeof(tables));
    tables[0].Name = "spspps";
    tables[0].RegOffset = 0x284u;
    tables[0].Fd = 3;
    tables[0].Offset = 0x7000u;
    tables[0].Length = RO_TEST_TABLE_BYTES;
    tables[0].Data = g_ro_test_table;
    job.TableCount = 1;
    job.Tables = tables;

    /* 读入：一段一帧一张表、一块；字节与 CRC 一致。 */
    {
        RoDumpDoc doc;
        const RoDumpTable *table = NULL;

        memset(&doc, 0, sizeof(doc));
        ro_test_dump_text(text, sizeof(text), g_ro_test_table, RO_TEST_TABLE_BYTES,
                          RO_TEST_TABLE_BYTES, base_crc, 1, 1);
        pass = ro_dump_parse(text, &doc, why, sizeof(why));
        pass = pass && doc.Count == 1 && doc.MapCount == 1 && doc.Segs[0].Count == 1 &&
               doc.Segs[0].BlockCount == 1 && doc.Segs[0].Frames[0].TableCount == 1;
        if (pass) {
            table = &doc.Segs[0].Frames[0].Tables[0];
            pass = strcmp(doc.Segs[0].Blocks[0].Name, "priv") == 0 &&
                   strcmp(table->Name, "spspps") == 0 && table->HasHeader &&
                   table->Bytes == RO_TEST_TABLE_BYTES && table->Crc == base_crc &&
                   table->DataLen == RO_TEST_TABLE_BYTES &&
                   ro_crc32(table->Data, table->DataLen) == base_crc &&
                   base_crc == 0x11A71F1Bu;
        }
        ro_check(report, "dump-parse-mem", pass,
                 "the block map, the table header and the hex lines did not read back as one table"
                 " of 7168 bytes whose crc is 0x11A71F1B");
        ro_dump_free(&doc);
    }

    /* 两边相同：mem_tables=1 mem_equal=1，没有 MEMDIFF 行。 */
    {
        ro_test_dump_text(text, sizeof(text), g_ro_test_table, RO_TEST_TABLE_BYTES,
                          RO_TEST_TABLE_BYTES, base_crc, 1, 1);
        pass = ro_test_compare_mem(text, &job, NULL, 0, 0, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.MemTables == 1 && stats.MemEqual == 1 && stats.MemKnown == 0 &&
               stats.MemUnknown == 0;
        pass = pass && strstr(lines, "MEMDIFF") == NULL && strstr(lines, "MEMSKIP") == NULL;
        ro_check(report, "cmp-mem-equal", pass,
                 "two identical tables were not counted as one equal table with no memory line");
    }

    /* 改三个字节：一行 MEMDIFF，mem_unknown=1，退出码 1。 */
    {
        ro_test_dump_text(text, sizeof(text), g_ro_test_table_diff, RO_TEST_TABLE_BYTES,
                          RO_TEST_TABLE_BYTES, diff_crc, 1, 1);
        pass = ro_test_compare_mem(text, &job, NULL, 0, 0, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.MemTables == 1 && stats.MemEqual == 0 && stats.MemKnown == 0 &&
               stats.MemUnknown == 1;
        pass = pass && strstr(lines, "MEMDIFF hevc-main-320x240 frame 0 table spspps first=0x155"
                                    " bytes=3 mpp=2022A737030004000002FF0000008C00"
                                    " ours=2123A737030004000002FF0000008C00") != NULL;
        pass = pass && ro_cmp_exit_code(0, 0, stats.MemUnknown, 0) == RO_EXIT_CHECK;
        ro_check(report, "cmp-mem-diff", pass,
                 "three changed bytes were not reported as one memory difference with the first"
                 " offset, the count, both sides and exit code 1");
    }

    /* 同上，-v：另有两行 MEMRANGE。 */
    {
        ro_test_dump_text(text, sizeof(text), g_ro_test_table_diff, RO_TEST_TABLE_BYTES,
                          RO_TEST_TABLE_BYTES, diff_crc, 1, 1);
        pass = ro_test_compare_mem(text, &job, NULL, 0, 1, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.MemUnknown == 1;
        pass = pass && strstr(lines, "MEMRANGE hevc-main-320x240 frame 0 table spspps +0x155 len=2")
                      != NULL;
        pass = pass && strstr(lines, "MEMRANGE hevc-main-320x240 frame 0 table spspps +0x1000"
                                    " len=1") != NULL;
        ro_check(report, "cmp-mem-diff-verbose", pass,
                 "the verbose run did not write one memory range per run of changed bytes");
    }

    /* 已知区间只盖住一处：仍记 unknown，MEMDIFF 只报区间外的字节。 */
    {
        static const RoKnownMem known_mem[1] = {
            { 1, 0, "spspps", 0x150u, 0x10u, "test-mem-range",
              "the test covers the bytes 0x150 to 0x15F", "this file", RO_KNOWN_MEM_WHOLE }
        };

        ro_test_dump_text(text, sizeof(text), g_ro_test_table_diff, RO_TEST_TABLE_BYTES,
                          RO_TEST_TABLE_BYTES, diff_crc, 1, 1);
        pass = ro_test_compare_mem(text, &job, known_mem, 1, 0, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.MemTables == 1 && stats.MemKnown == 0 && stats.MemUnknown == 1;
        pass = pass && strstr(lines, "MEMDIFF hevc-main-320x240 frame 0 table spspps first=0x1000"
                                    " bytes=1 mpp=00000000000000000000000000000000"
                                    " ours=01000000000000000000000000000000") != NULL;
        ro_check(report, "cmp-mem-known-partial", pass,
                 "a known range that covers only part of the difference was not left unknown with"
                 " the uncovered byte alone reported");
    }

    /* 已知区间盖住全部：记 known，不带 -v 没有 MEMDIFF 行，退出码 0。 */
    {
        static const RoKnownMem known_mem[2] = {
            { 1, 0, "spspps", 0x150u, 0x10u, "test-mem-range",
              "the test covers the bytes 0x150 to 0x15F", "this file", RO_KNOWN_MEM_WHOLE },
            { 1, 0, "spspps", 0x1000u, 1u, "test-mem-byte",
              "the test covers the byte 0x1000", "this file", RO_KNOWN_MEM_WHOLE }
        };

        ro_test_dump_text(text, sizeof(text), g_ro_test_table_diff, RO_TEST_TABLE_BYTES,
                          RO_TEST_TABLE_BYTES, diff_crc, 1, 1);
        pass = ro_test_compare_mem(text, &job, known_mem, 2, 0, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.MemTables == 1 && stats.MemKnown == 1 && stats.MemUnknown == 0 &&
               stats.MemEqual == 0;
        pass = pass && strstr(lines, "MEMDIFF") == NULL;
        pass = pass && ro_cmp_exit_code(0, 0, stats.MemUnknown, 0) == RO_EXIT_OK;
        ro_check(report, "cmp-mem-known-full", pass,
                 "a difference the known ranges cover completely was not counted as known with no"
                 " memory line and exit code 0");
    }

    /* 表头的 CRC 与十六进制算出的不符：工具错误，原因写两个数，退出码 2。 */
    {
        ro_test_dump_text(text, sizeof(text), g_ro_test_table, RO_TEST_TABLE_BYTES,
                          RO_TEST_TABLE_BYTES, 0x11A71F1Au, 1, 1);
        pass = !ro_test_compare_mem(text, &job, NULL, 0, 0, &stats, lines, sizeof(lines), why,
                                    sizeof(why));
        pass = pass && strcmp(why, "frame 0 table spspps: crc 0x11A71F1A in the header,"
                            " 0x11A71F1B over the hex lines") == 0;
        pass = pass && ro_cmp_exit_code(1, 0, 0, 0) == RO_EXIT_TOOL;
        ro_check(report, "cmp-mem-crc-mismatch", pass,
                 "a header crc that does not match the hex lines was not reported as a tool error"
                 " with both values and exit code 2");
    }

    /* 删去最后一行十六进制：工具错误，原因写两个数。 */
    {
        ro_test_dump_text(text, sizeof(text), g_ro_test_table, 7104u, RO_TEST_TABLE_BYTES,
                          base_crc, 1, 1);
        pass = !ro_test_compare_mem(text, &job, NULL, 0, 0, &stats, lines, sizeof(lines), why,
                                    sizeof(why));
        pass = pass && strstr(why, "7104 bytes in the hex lines, header says 7168") != NULL;
        ro_check(report, "cmp-mem-bytes-mismatch", pass,
                 "the hex lines holding fewer bytes than the header was not reported as a tool"
                 " error with both counts");
    }

    /* 我方只写了前 3,584 字节：工具错误，原因写两个数。 */
    {
        ro_test_dump_text(text, sizeof(text), g_ro_test_table, 3584u, 3584u,
                          ro_crc32(g_ro_test_table, 3584u), 1, 1);
        pass = !ro_test_compare_mem(text, &job, NULL, 0, 0, &stats, lines, sizeof(lines), why,
                                    sizeof(why));
        pass = pass && strstr(why, "dump has 3584 bytes, spec needs 7168") != NULL;
        ro_check(report, "cmp-mem-short", pass,
                 "a table shorter than the specification was not reported as a tool error with the"
                 " dump length and the needed length");
    }

    /* 只有 MPP 一侧有表：不比、不计数；-v 时一行 MEMSKIP。 */
    {
        ro_test_dump_text(text, sizeof(text), g_ro_test_table, RO_TEST_TABLE_BYTES,
                          RO_TEST_TABLE_BYTES, base_crc, 1, 0);
        pass = ro_test_compare_mem(text, &job, NULL, 0, 1, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.MemTables == 0 && stats.MemEqual == 0 && stats.MemKnown == 0 &&
               stats.MemUnknown == 0;
        pass = pass && strstr(lines, "MEMSKIP hevc-main-320x240 frame 0 table spspps: mpp only") !=
               NULL;
        ro_check(report, "cmp-mem-one-side", pass,
                 "a table only the MPP side has was not skipped with one memory skip line and no"
                 " table counted");
    }

    /* 文本里没有块图与表：四项都是 0，写一行 NOMEM，其余各项不变。 */
    {
        char nomem[160];
        long long compared;
        long long addr_ok;

        ro_test_dump_text(text, sizeof(text), g_ro_test_table, RO_TEST_TABLE_BYTES,
                          RO_TEST_TABLE_BYTES, base_crc, 0, 0);
        pass = ro_test_compare_mem(text, &job, NULL, 0, 0, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        compared = stats.Compared;
        addr_ok = stats.AddrOk;
        pass = pass && stats.MemTables == 0 && stats.MemEqual == 0 && stats.MemKnown == 0 &&
               stats.MemUnknown == 0;
        pass = pass && compared == 1 && addr_ok == 1 && stats.Unknown == 0;
        ro_cmp_nomem_line(nomem, sizeof(nomem));
        pass = pass && strcmp(nomem, "NOMEM: the dump has no DUMPMAP/DUMPMEM lines; tables and"
                              " offsets are not compared") == 0;
        ro_check(report, "cmp-mem-nomap", pass,
                 "a dump without a block map and without tables was not left with four zero memory"
                 " counts, one nomem line and the other counts unchanged");
    }

    /* 表规格本身：每项的寄存器是该单元该格式的地址寄存器、表名唯一、长度大于 0、
     * 段表里每个格式至少一项；一张合成的坏规格要能报出。 */
    {
        static const RoTableSpec bad[1] = {
            { RO_TBL_UNIT_VDPU381, RO_TBL_FMT_HEVC, 0x030u, "bad", 16u, "this file", 16u, 16u }
        };

        pass = ro_tables_spec_check(k_ro_table_specs, RO_TABLE_SPEC_COUNT, spec_why,
                                    sizeof(spec_why));
        pass = pass && !ro_tables_spec_check(bad, 1, why, sizeof(why)) &&
               strstr(why, "0x030") != NULL;
        ro_check(report, "tables-spec-wellformed", pass, pass ? spec_why : why);
    }
}

/* ---- 内存已知表的收窄与码流窗口的自测输入 ------------------------------------------------------------------------ */

/* 收窄自测的两张表：按表规格的最大长度（H.264 的 spspps，12,416 字节）开。 */
#define RO_TEST_NARROW_BYTES 12416u

static uint8_t g_ro_test_narrow_mpp[RO_TEST_NARROW_BYTES];
static uint8_t g_ro_test_narrow_ours[RO_TEST_NARROW_BYTES];

/* 一格 HEVC spspps 的真实字节：一致性码流 AMP_A_Samsung_7 第 0 帧我方表的第 0 格（112
 * 字节；64 格内容相同）。第 23 字节是 00（位 190 tiles_enabled_flag 为 0），第 24 字节
 * 是 01（位 193 loop_filter_across_tiles_enabled_flag 为 0）；MPP 同一表的第 24 字节是 03。 */
static const uint8_t k_ro_test_amp_cell[112] = {
    0x00,0x01,0x28,0x00,0x19,0x20,0x22,0xA9,0x25,0x03,0x00,0x30,0x00,0x03,0x08,0xFF,
    0x00,0x00,0x00,0x16,0x01,0xC8,0x00,0x00,0x01,0x40,0x00,0x00,0xFC,0xFF,0xFF,0xFF,
    0x27,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xC0,0xFF,0xFF,0xFF,0xFF,
};

/* 一段真实字节：从 At 起的十六进制串。 */
typedef struct RoTestRun {
    uint32_t    At;
    const char *Hex;
} RoTestRun;

/* LTRPSPS_A_Qualcomm_1 第 1 帧 MPP 的 rps 表（3,200 字节）的全部非 0 字节：第 0～127
 * 字节是 SPS 的长期候选，第 128 字节起是 SPS 的短期集合 st[0]～st[10]（每个 48 字节）。
 * 我方同一帧的表只有 st[8]（第 512 字节起）的 01F8FF01，其余为 0。 */
static const RoTestRun k_ro_test_ltr_mpp_rps[] = {
    { 0x000u, "C0000000400001008000010080" }, { 0x014u, "40000000C0000100000001" },
    { 0x080u, "04F8FFEDFFD3FF87FF0F" },       { 0x0B0u, "12FCFFF5FF130004" },
    { 0x0E0u, "22FEFFF9FF0B00340008" },       { 0x110u, "31FFFF03000E003C0008" },
    { 0x140u, "22FFFFFBFF07002C0008" },       { 0x170u, "13FEFFF9FFEBFF170008" },
    { 0x1A0u, "22FFFFF7FF07001C0008" },       { 0x1D0u, "13FFFFFBFFE7FF0F0008" },
    { 0x200u, "01F8FF01" },                   { 0x230u, "11FCFF090002" },
    { 0x260u, "21FEFF05001A0004" },
};

/* RAP_A_docomo_6 第 81 帧（MPP 作业号；码流第 88 幅）MPP 的 rps 表的全部非 0 字节：长期段
 * 全 0，短期段是 SPS 的 st[0]～st[10]。这一帧的片头显式给出集合、按 st[0] 做帧间预测，
 * 我方只写反推的 st[0]（第 128 字节起 22F8FFECFF050010，其余为 0）。st[0] 里两边有 7 个
 * 字节不同，其中第 0x86、0x88、0x89 字节我方为 0、MPP 非 0。 */
static const RoTestRun k_ro_test_rapa_mpp_rps[] = {
    { 0x080u, "04F8FFEDFFD3FF87FF0F" }, { 0x0B0u, "12FCFFF5FF130004" },
    { 0x0E0u, "22FEFFF9FF0B00340008" }, { 0x110u, "31FFFF03000E003C0008" },
    { 0x140u, "22FFFFFBFF07002C0008" }, { 0x170u, "13FEFFF9FFEBFF170008" },
    { 0x1A0u, "22FFFFF7FF07001C0008" }, { 0x1D0u, "13FFFFFBFFE7FF0F0008" },
    { 0x200u, "01F8FF01" },             { 0x230u, "11FCFF090002" },
    { 0x260u, "21FEFF05001A0004" },
};

/* vp8-comprehensive-002 第 2 帧（关键帧）我方 prob 表的前 64 字节；MPP 同一表只在第 1～3
 * 字节不同（14 FF 80，上一帧间帧的 prob_intra、prob_last、prob_golden）。 */
static const char k_ro_test_vp8_prob_ours[] =
    "C7000000FFFFFF0070568C25A265CC00A2A48080FEFEFEFE8081844B91B2CEEF8"
    "082824A94B4CBECE192AC93D6279C00CCAA77EB8CE6E4008080808080808080";

/* h264-baseline 第 0 帧我方 spspps 表第 0 格（48 字节）：第 40～42 字节 70 00 20 是缩放
 * 表地址的高三字节，MPP 在这一格写 0。 */
static const char k_ro_test_h264_cell_ours[] =
    "FF3F000501053C40070000000000000000000000000000000000000000000000"
    "FF1F0000004000007000200000000000";

/* 把十六进制串写进 out 的 at 起（串长为偶数、全是十六进制字符，由调用方保证）。 */
static void ro_test_put_hex(uint8_t *out, uint32_t at, const char *hex)
{
    uint32_t i;

    for (i = 0; hex[2u * i] && hex[2u * i + 1u]; i++)
        out[at + i] = (uint8_t)((ro_cmp_hex_digit(hex[2u * i]) << 4) |
                                ro_cmp_hex_digit(hex[2u * i + 1u]));
}

/* 收窄自测的一次内存比较：一帧一张表，两边各给表的字节与写表条目，只比这一帧的表。
 * 统计写进 stats（先清 0），MEMDIFF 行收进 lines。返回 ro_cmp_mem_frame 的结果。Map 是这一帧
 * 的参考槽映射，H.264 的 spspps 表用它换算长期参考位图；不需要时传 NULL。 */
static int ro_test_mem_map(int unit, int format, const char *table, uint32_t length,
                           RoJobReg *regs, int reg_count, RoDumpEntry *ent, int ent_count,
                           const RoRefSlotMap *map, const RoKnownMem *known, int known_count,
                           int verbose, RoCmpStats *stats, char *lines, size_t lines_cap)
{
    RoDumpTable ours_table;
    RoJobTable mpp_table;
    RoDumpFrame frame;
    RoJob job;
    RoCmpSink sink;
    char why[256];

    memset(&ours_table, 0, sizeof(ours_table));
    snprintf(ours_table.Name, sizeof(ours_table.Name), "%s", table);
    ours_table.Bytes = length;
    ours_table.DataLen = length;
    ours_table.Data = g_ro_test_narrow_ours;
    ours_table.HasHeader = 1;
    memset(&mpp_table, 0, sizeof(mpp_table));
    mpp_table.Name = table;
    mpp_table.Length = length;
    mpp_table.Data = g_ro_test_narrow_mpp;

    ro_test_frame(&frame, ent, ent_count);
    frame.TableCount = 1;
    frame.TableCap = 1;
    frame.Tables = &ours_table;
    ro_test_job(&job, regs, reg_count);
    job.TableCount = 1;
    job.Tables = &mpp_table;

    memset(stats, 0, sizeof(*stats));
    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    lines[0] = '\0';
    return ro_cmp_mem_frame(unit, format, "t-narrow", 0, &frame, &job, map, known, known_count,
                            verbose, &sink, stats, why, sizeof(why));
}

/* 同上，参考槽映射为 NULL（不需要换算槽号的表）。 */
static int ro_test_mem_one(int unit, int format, const char *table, uint32_t length,
                           RoJobReg *regs, int reg_count, RoDumpEntry *ent, int ent_count,
                           const RoKnownMem *known, int known_count, RoCmpStats *stats,
                           char *lines, size_t lines_cap)
{
    return ro_test_mem_map(unit, format, table, length, regs, reg_count, ent, ent_count, NULL,
                           known, known_count, 0, stats, lines, lines_cap);
}

/* 内存已知表的四种收窄与码流窗口规则的自测：每种都有条件成立时放通、条件不成立或方向
 * 相反时仍记未解释的两类用例；已有项（不带收窄）照旧放通整字节。 */
static void ro_cmp_narrow_selftest(RoTestReport *report)
{
    static RoKnownMem lf_items[64];
    char lines[2048];
    char why[256];
    RoCmpStats stats;
    int pass;
    uint32_t i;

    /* 字节掩码与表内字节条件：HEVC spspps 64 格各一项，第 24 字节只放通 bit1（位 193），
     * 条件是同一格第 23 字节 bit6（位 190 tiles_enabled_flag）两边都为 0。输入取
     * AMP_A_Samsung_7 第 0 帧：每格第 23 字节两边 00，第 24 字节 MPP 03、我方 01。 */
    {
        int ok_known;
        int ok_tiles;
        int ok_other_bit;

        for (i = 0; i < 64u; i++) {
            RoKnownMem item = { 1, 0, "spspps", 112u * i + 24u, 1u, "test-hevc-lf-tiles",
                                "bit 193 differs only while tiles are off", "this file",
                                RO_KNOWN_MEM_F_TCOND, 0x02u, 0u, 0u, 0u, 112u * i + 23u, 0x40u,
                                0x00u };

            lf_items[i] = item;
        }
        pass = ro_tables_check(NULL, 0, lf_items, 64, NULL, 0, NULL, 0, why, sizeof(why));

        for (i = 0; i < 64u; i++) {
            memcpy(g_ro_test_narrow_ours + 112u * i, k_ro_test_amp_cell, 112u);
            memcpy(g_ro_test_narrow_mpp + 112u * i, k_ro_test_amp_cell, 112u);
            g_ro_test_narrow_mpp[112u * i + 24u] = 0x03u;
        }
        ok_known = ro_test_mem_one(1, 0, "spspps", 7168u, NULL, 0, NULL, 0, lf_items, 64, &stats,
                                   lines, sizeof(lines)) &&
                   stats.MemKnown == 1 && stats.MemUnknown == 0;

        /* tile 打开（第 23 字节两边 40）：第 24 字节 MPP 43、我方 41 不放通。 */
        for (i = 0; i < 64u; i++) {
            g_ro_test_narrow_ours[112u * i + 23u] = 0x40u;
            g_ro_test_narrow_mpp[112u * i + 23u] = 0x40u;
            g_ro_test_narrow_ours[112u * i + 24u] = 0x41u;
            g_ro_test_narrow_mpp[112u * i + 24u] = 0x43u;
        }
        ok_tiles = ro_test_mem_one(1, 0, "spspps", 7168u, NULL, 0, NULL, 0, lf_items, 64, &stats,
                                   lines, sizeof(lines)) &&
                   stats.MemKnown == 0 && stats.MemUnknown == 1 &&
                   strstr(lines, "MEMDIFF t-narrow frame 0 table spspps first=0x18 bytes=64 ") !=
                       NULL;

        /* tile 关闭，但第 0 格第 24 字节我方 00（与 MPP 03 差两位）：bit0 不在掩码里。 */
        for (i = 0; i < 64u; i++) {
            memcpy(g_ro_test_narrow_ours + 112u * i, k_ro_test_amp_cell, 112u);
            memcpy(g_ro_test_narrow_mpp + 112u * i, k_ro_test_amp_cell, 112u);
            g_ro_test_narrow_mpp[112u * i + 24u] = 0x03u;
        }
        g_ro_test_narrow_ours[24] = 0x00u;
        ok_other_bit = ro_test_mem_one(1, 0, "spspps", 7168u, NULL, 0, NULL, 0, lf_items, 64,
                                       &stats, lines, sizeof(lines)) &&
                       stats.MemKnown == 0 && stats.MemUnknown == 1 &&
                       strstr(lines, "MEMDIFF t-narrow frame 0 table spspps first=0x18 bytes=1 ") !=
                           NULL;
        pass = pass && ok_known && ok_tiles && ok_other_bit;
        ro_check(report, "cmp-mem-byte-mask-table-cond", pass,
                 "byte 24 of each HEVC spspps cell (MPP 03, ours 01, byte 23 00 on both sides) was"
                 " not known, or it was known with byte 23 40 (tiles on) or with ours 00");
    }

    /* 我方为 0（按项）：随程序编进来的表里 HEVC rps 的 96 项（32 个长期项各 4 字节、64 个
     * 短期集合各 48 字节），只有我方整项为 0 时放通这一项。输入取两份一致性码流两边的表：
     * LTRPSPS_A_Qualcomm_1 第 1 帧（MPP 写 SPS 的整份清单，我方只写 st[8]，两边的 st[8]
     * 相同）与 RAP_A_docomo_6 第 81 帧（我方只写反推的 st[0]，与 MPP 的 st[0] 有 7 个字节
     * 不同，其中 3 个字节我方为 0）。 */
    {
        int lt_items = 0;
        int st_items = 0;
        int other_items = 0;
        int ok_layout;
        int ok_known;
        int ok_ours;
        int ok_partial;
        int n;

        for (n = 0; n < RO_KNOWN_MEM_COUNT; n++) {
            const RoKnownMem *item = &RO_KNOWN_MEM_PTR[n];

            if (item->Unit != 1 || item->Format != 0 || strcmp(item->Table, "rps") != 0)
                continue;
            if (item->Flags == RO_KNOWN_MEM_F_OURS_ZERO && item->Length == 4u &&
                item->Start < 128u && item->Start % 4u == 0u)
                lt_items++;
            else if (item->Flags == RO_KNOWN_MEM_F_OURS_ZERO && item->Length == 48u &&
                     item->Start >= 128u && (item->Start - 128u) % 48u == 0u &&
                     item->Start + 48u <= 3200u)
                st_items++;
            else
                other_items++;
        }
        ok_layout = lt_items == 32 && st_items == 64 && other_items == 0;

        memset(g_ro_test_narrow_mpp, 0, 3200u);
        memset(g_ro_test_narrow_ours, 0, 3200u);
        for (i = 0; i < sizeof(k_ro_test_ltr_mpp_rps) / sizeof(k_ro_test_ltr_mpp_rps[0]); i++)
            ro_test_put_hex(g_ro_test_narrow_mpp, k_ro_test_ltr_mpp_rps[i].At,
                            k_ro_test_ltr_mpp_rps[i].Hex);
        ro_test_put_hex(g_ro_test_narrow_ours, 0x200u, "01F8FF01");
        ok_known = ro_test_mem_one(1, 0, "rps", 3200u, NULL, 0, NULL, 0, RO_KNOWN_MEM_PTR,
                                   RO_KNOWN_MEM_COUNT, &stats, lines, sizeof(lines)) &&
                   stats.MemKnown == 1 && stats.MemUnknown == 0;

        /* 我方 st[8] 第一字节改为 02（MPP 01）：我方这一项不为 0，不放通。 */
        g_ro_test_narrow_ours[0x200] = 0x02u;
        ok_ours = ro_test_mem_one(1, 0, "rps", 3200u, NULL, 0, NULL, 0, RO_KNOWN_MEM_PTR,
                                  RO_KNOWN_MEM_COUNT, &stats, lines, sizeof(lines)) &&
                  stats.MemKnown == 0 && stats.MemUnknown == 1 &&
                  strstr(lines, "MEMDIFF t-narrow frame 0 table rps first=0x200 bytes=1 ") != NULL;

        /* RAP_A_docomo_6 第 81 帧：我方 st[0] 部分非 0。按项判断时 st[0] 整项受比较，7 个
         * 不同字节全部未解释（按字节判断会放通我方为 0 的 0x86、0x88、0x89，只剩 4 个）；
         * st[1]～st[10] 我方整项为 0，照旧放通。 */
        memset(g_ro_test_narrow_mpp, 0, 3200u);
        memset(g_ro_test_narrow_ours, 0, 3200u);
        for (i = 0; i < sizeof(k_ro_test_rapa_mpp_rps) / sizeof(k_ro_test_rapa_mpp_rps[0]); i++)
            ro_test_put_hex(g_ro_test_narrow_mpp, k_ro_test_rapa_mpp_rps[i].At,
                            k_ro_test_rapa_mpp_rps[i].Hex);
        ro_test_put_hex(g_ro_test_narrow_ours, 0x080u, "22F8FFECFF050010");
        ok_partial = ro_test_mem_one(1, 0, "rps", 3200u, NULL, 0, NULL, 0, RO_KNOWN_MEM_PTR,
                                     RO_KNOWN_MEM_COUNT, &stats, lines, sizeof(lines)) &&
                     stats.MemKnown == 0 && stats.MemUnknown == 1 &&
                     strstr(lines, "MEMDIFF t-narrow frame 0 table rps first=0x80 bytes=7 ") !=
                         NULL;
        pass = ok_layout && ok_known && ok_ours && ok_partial;
        ro_check(report, "cmp-mem-ours-zero", pass,
                 "the HEVC rps items are not 32 long-term items of 4 bytes and 64 short-term items"
                 " of 48 bytes, or the SPS sets MPP writes where our item is all 0 were not known,"
                 " or st[8] ours 02 against MPP 01 was known, or the RAP_A_docomo_6 frame 81 st[0]"
                 " (ours partly non-0) did not leave all 7 differing bytes unknown");
    }

    /* 寄存器条件：VP8 prob 第 1～3 字节，条件 0x0E4 & 0x00004000 == 0（PIC_INTER_E 为 0，
     * 关键帧）。输入取 vp8-comprehensive-002 第 2 帧：两边 0x0E4 = 0x00000030。 */
    {
        static const RoKnownMem prob_items[1] = {
            { 4, 0x20A, "prob", 1u, 3u, "test-vp8-key-ref-probs",
              "key frames carry no reference probabilities", "this file", RO_KNOWN_MEM_F_COND, 0u,
              0x0E4u, 0x00004000u, 0x00000000u, 0u, 0u, 0u },
        };
        RoJobReg regs[1];
        RoDumpEntry ent[1];
        int ok_key;
        int ok_inter;
        int ok_absent;

        pass = ro_tables_check(NULL, 0, prob_items, 1, NULL, 0, NULL, 0, why, sizeof(why));
        memset(g_ro_test_narrow_mpp, 0, 1208u);
        memset(g_ro_test_narrow_ours, 0, 1208u);
        ro_test_put_hex(g_ro_test_narrow_ours, 0u, k_ro_test_vp8_prob_ours);
        ro_test_put_hex(g_ro_test_narrow_mpp, 0u, k_ro_test_vp8_prob_ours);
        ro_test_put_hex(g_ro_test_narrow_mpp, 1u, "14FF80");
        regs[0].Offset = 0x0E4u;
        regs[0].Value = 0x00000030u;
        regs[0].Size = 0u;
        ent[0].Offset = 0x0E4u;
        ent[0].Value = 0x00000030u;
        ent[0].Flags = 0u;
        ok_key = ro_test_mem_one(4, 0x20A, "prob", 1208u, regs, 1, ent, 1, prob_items, 1, &stats,
                                 lines, sizeof(lines)) &&
                 stats.MemKnown == 1 && stats.MemUnknown == 0;

        /* 帧间帧（两边 bit14 为 1）：不放通。 */
        regs[0].Value = 0x00004030u;
        ent[0].Value = 0x00004030u;
        ok_inter = ro_test_mem_one(4, 0x20A, "prob", 1208u, regs, 1, ent, 1, prob_items, 1, &stats,
                                   lines, sizeof(lines)) &&
                   stats.MemKnown == 0 && stats.MemUnknown == 1 &&
                   strstr(lines, "MEMDIFF t-narrow frame 0 table prob first=0x1 bytes=3 ") != NULL;

        /* 我方缺 0x0E4：条件不成立，不放通。 */
        regs[0].Value = 0x00000030u;
        ok_absent = ro_test_mem_one(4, 0x20A, "prob", 1208u, regs, 1, ent, 0, prob_items, 1,
                                    &stats, lines, sizeof(lines)) &&
                    stats.MemKnown == 0 && stats.MemUnknown == 1;
        pass = pass && ok_key && ok_inter && ok_absent;
        ro_check(report, "cmp-mem-reg-cond", pass,
                 "VP8 prob bytes 1..3 were not known on a key frame (0x0E4 = 0x30 on both sides), or"
                 " were known on an inter frame or with 0x0E4 absent on our side");
    }

    /* 已有项不带收窄：H.264 spspps 第 0 格第 40～42 字节（随程序编进来的表里的
     * h264-spspps-scaling-addr）照旧放通整字节；同一格第 43 字节不同仍记未解释。输入取
     * h264-baseline 第 0 帧我方的第 0 格，MPP 在这三字节写 0。 */
    {
        int ok_known;
        int ok_outside;

        memset(g_ro_test_narrow_mpp, 0, RO_TEST_NARROW_BYTES);
        memset(g_ro_test_narrow_ours, 0, RO_TEST_NARROW_BYTES);
        ro_test_put_hex(g_ro_test_narrow_ours, 0u, k_ro_test_h264_cell_ours);
        ro_test_put_hex(g_ro_test_narrow_mpp, 0u, k_ro_test_h264_cell_ours);
        ro_test_put_hex(g_ro_test_narrow_mpp, 40u, "000000");
        ok_known = ro_test_mem_one(1, 1, "spspps", 12416u, NULL, 0, NULL, 0, RO_KNOWN_MEM_PTR,
                                   RO_KNOWN_MEM_COUNT, &stats, lines, sizeof(lines)) &&
                   stats.MemKnown == 1 && stats.MemUnknown == 0;
        g_ro_test_narrow_ours[43] = 0x01u;
        ok_outside = ro_test_mem_one(1, 1, "spspps", 12416u, NULL, 0, NULL, 0, RO_KNOWN_MEM_PTR,
                                     RO_KNOWN_MEM_COUNT, &stats, lines, sizeof(lines)) &&
                     stats.MemKnown == 0 && stats.MemUnknown == 1 &&
                     strstr(lines, "MEMDIFF t-narrow frame 0 table spspps first=0x2B bytes=1 ") !=
                         NULL;
        pass = ok_known && ok_outside;
        ro_check(report, "cmp-mem-whole-byte", pass,
                 "the built-in h264-spspps-scaling-addr item did not pass bytes 40..42 whole, or"
                 " passed byte 43 outside it");
    }

    /* 收窄列的自洽核对：未定义的标志位、表内字节越出规格长度、条件偏移不可写、不带标志
     * 却写了条件列，都由 known-table-wellformed 的同一核对报出。 */
    {
        static const RoKnownMem bad_flag[1] = {
            { 1, 0, "rps", 0u, 128u, "test-bad-flag", "an undefined flag", "this file", 0x8u, 0u,
              0u, 0u, 0u, 0u, 0u, 0u },
        };
        static const RoKnownMem bad_tcond[1] = {
            { 1, 0, "spspps", 24u, 1u, "test-bad-tcond", "a table byte outside the table",
              "this file", RO_KNOWN_MEM_F_TCOND, 0x02u, 0u, 0u, 0u, 7168u, 0x40u, 0u },
        };
        static const RoKnownMem bad_cond[1] = {
            { 4, 0x20A, "prob", 1u, 3u, "test-bad-cond", "a condition offset not writable",
              "this file", RO_KNOWN_MEM_F_COND, 0u, 0xFFCu, 0x00004000u, 0u, 0u, 0u, 0u },
        };
        static const RoKnownMem bad_cols[1] = {
            { 4, 0x20A, "prob", 1u, 3u, "test-bad-cols", "condition columns without the flag",
              "this file", 0u, 0u, 0x0E4u, 0x00004000u, 0u, 0u, 0u, 0u },
        };
        char why_flag[256];
        char why_tcond[256];
        char why_cond[256];
        char why_cols[256];

        pass = !ro_tables_check(NULL, 0, bad_flag, 1, NULL, 0, NULL, 0, why_flag, sizeof(why_flag)) &&
               strstr(why_flag, "test-bad-flag") != NULL;
        pass = pass &&
               !ro_tables_check(NULL, 0, bad_tcond, 1, NULL, 0, NULL, 0, why_tcond,
                                sizeof(why_tcond)) &&
               strstr(why_tcond, "0x1C00") != NULL;
        pass = pass &&
               !ro_tables_check(NULL, 0, bad_cond, 1, NULL, 0, NULL, 0, why_cond, sizeof(why_cond)) &&
               strstr(why_cond, "0xFFC") != NULL;
        pass = pass &&
               !ro_tables_check(NULL, 0, bad_cols, 1, NULL, 0, NULL, 0, why_cols, sizeof(why_cols)) &&
               strstr(why_cols, "without RO_KNOWN_MEM_F_COND") != NULL;
        ro_check(report, "known-mem-narrow-wellformed", pass,
                 "a known memory item with an undefined flag, a table byte outside the table, an"
                 " unwritable condition offset or condition columns without the flag was accepted");
    }

    /* 码流窗口：mpeg4-packed 第 0 帧，MPP 0x0CC = 0x0800243E、0x1E8 = 0x36007530（长度
     * 9278、起始位 13），我方 0x08002444、0xF6007530（长度 9284、起始位 61）。两边
     * 9278 × 8 − 13 = 9284 × 8 − 61 = 74,211，两个字段都记 layout。 */
    {
        static const RoLayoutReg win[2] = {
            { 4, 0x201, 0x0CCu, 0x00FFFFFFu, RO_LAYOUT_WINDOW, "test-window", "the stream length",
              "this file", 0u, 0u, 0u },
            { 4, 0x201, 0x1E8u, 0xFC000000u, RO_LAYOUT_WINDOW, "test-window", "the start bit",
              "this file", 0u, 0u, 0u },
        };
        const RoSegment *seg = &k_ro_segments[ro_segment_find("mpeg4-packed")];
        RoDumpEntry ent[2];
        RoJobReg regs[2];
        RoDumpFrame frames[1];
        RoJob job;
        const RoJob *jobs[1];
        int ok_pass;
        int ok_longer;
        int ok_bit;
        int ok_absent;
        int ok_other;

        pass = ro_tables_check(NULL, 0, NULL, 0, win, 2, NULL, 0, why, sizeof(why));
        pass = pass && !ro_tables_check(NULL, 0, NULL, 0, win, 1, NULL, 0, why, sizeof(why)) &&
               strstr(why, "exactly one window length item") != NULL;

        ent[0].Offset = 0x0CCu; ent[0].Value = 0x08002444u; ent[0].Flags = 0u;
        ent[1].Offset = 0x1E8u; ent[1].Value = 0xF6007530u; ent[1].Flags = 0u;
        regs[0].Offset = 0x0CCu; regs[0].Value = 0x0800243Eu; regs[0].Size = 0u;
        regs[1].Offset = 0x1E8u; regs[1].Value = 0x36007530u; regs[1].Size = 0u;
        ro_test_frame(&frames[0], ent, 2);
        ro_test_job(&job, regs, 2);
        jobs[0] = &job;
        ok_pass = ro_test_compare_seg(seg, frames, 1, jobs, 1, NULL, 0, win, 2, &stats, NULL, 0,
                                      why, sizeof(why)) &&
                  stats.Layout == 2 && stats.Unknown == 0;

        /* 我方长度多 1 字节：两个字段都不放通。 */
        ent[0].Value = 0x08002445u;
        ok_longer = ro_test_compare_seg(seg, frames, 1, jobs, 1, NULL, 0, win, 2, &stats, NULL, 0,
                                        why, sizeof(why)) &&
                    stats.Layout == 0 && stats.Unknown == 2;

        /* 我方起始位 60：两个字段都不放通。 */
        ent[0].Value = 0x08002444u;
        ent[1].Value = 0xF2007530u;
        ok_bit = ro_test_compare_seg(seg, frames, 1, jobs, 1, NULL, 0, win, 2, &stats, NULL, 0,
                                     why, sizeof(why)) &&
                 stats.Layout == 0 && stats.Unknown == 2;

        /* 我方缺 0x1E8：规则不成立，两处都记未解释。 */
        ent[1].Value = 0xF6007530u;
        ro_test_frame(&frames[0], ent, 1);
        ok_absent = ro_test_compare_seg(seg, frames, 1, jobs, 1, NULL, 0, win, 2, &stats, NULL, 0,
                                        why, sizeof(why)) &&
                    stats.Layout == 0 && stats.Unknown == 2;

        /* 0x0CC 字段之外的位（bit31:24）我方改为 0x0E：0x0CC 记未解释，0x1E8 照旧 layout。 */
        ro_test_frame(&frames[0], ent, 2);
        ent[0].Value = 0x0E002444u;
        ok_other = ro_test_compare_seg(seg, frames, 1, jobs, 1, NULL, 0, win, 2, &stats, NULL, 0,
                                       why, sizeof(why)) &&
                   stats.Layout == 1 && stats.Unknown == 1;
        pass = pass && ok_pass && ok_longer && ok_bit && ok_absent && ok_other;
        ro_check(report, "cmp-layout-window", pass,
                 "the mpeg4-packed frame 0 window (74211 bits on both sides) was not two layout"
                 " fields, or a longer length, start bit 60, an absent 0x1E8 or other bits of"
                 " 0x0CC were passed");
    }
}

/* 帧间预测参考集规则的一次比较：一帧一张 rps 表（单元 1、格式 0，3,200 字节，两边取
 * g_ro_test_narrow_mpp 与 g_ro_test_narrow_ours），按真实的内存已知表与 -v 比。rps_line 非 NULL
 * 时先把"DUMP 一行 + 这一行 DUMPRPS"读进来，用读到的 DUMPRPS 数据；为 NULL 时这一帧没有
 * DUMPRPS。读入失败时返回 0。统计写进 stats，输出行收进 lines。 */
static int ro_test_rps_one(const char *rps_line, RoCmpStats *stats, char *lines, size_t lines_cap)
{
    char text[640];
    char why[256];
    RoDumpTable ours_table;
    RoJobTable mpp_table;
    RoDumpFrame frame;
    RoJob job;
    RoCmpSink sink;

    ro_test_frame(&frame, NULL, 0);
    if (rps_line) {
        RoDumpDoc doc;

        snprintf(text, sizeof(text), "DUMP t-rps frame 0: entries=0 addresses=0\n%s\n", rps_line);
        memset(&doc, 0, sizeof(doc));
        if (!ro_dump_parse(text, &doc, why, sizeof(why)) || doc.Count != 1 ||
            doc.Segs[0].Count != 1 || !doc.Segs[0].Frames[0].HasRps) {
            ro_dump_free(&doc);
            return 0;
        }
        frame.HasRps = 1;
        frame.Rps = doc.Segs[0].Frames[0].Rps;
        ro_dump_free(&doc);
    }

    memset(&ours_table, 0, sizeof(ours_table));
    snprintf(ours_table.Name, sizeof(ours_table.Name), "rps");
    ours_table.Bytes = 3200u;
    ours_table.DataLen = 3200u;
    ours_table.Data = g_ro_test_narrow_ours;
    ours_table.HasHeader = 1;
    memset(&mpp_table, 0, sizeof(mpp_table));
    mpp_table.Name = "rps";
    mpp_table.Length = 3200u;
    mpp_table.Data = g_ro_test_narrow_mpp;
    frame.TableCount = 1;
    frame.TableCap = 1;
    frame.Tables = &ours_table;
    ro_test_job(&job, NULL, 0);
    job.TableCount = 1;
    job.Tables = &mpp_table;

    memset(stats, 0, sizeof(*stats));
    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    lines[0] = '\0';
    return ro_cmp_mem_frame(1, 0, "t-rps", 0, &frame, &job, NULL, RO_KNOWN_MEM_PTR,
                            RO_KNOWN_MEM_COUNT, 1,
                            &sink, stats, why, sizeof(why));
}

/* 两张 rps 表清 0，再在 st[ref] 的起点（第 128 + 48 × ref 字节）写两边各自的真实字节。 */
static void ro_test_rps_tables(uint32_t ref, const char *mpp_hex, const char *ours_hex)
{
    memset(g_ro_test_narrow_mpp, 0, 3200u);
    memset(g_ro_test_narrow_ours, 0, 3200u);
    ro_test_put_hex(g_ro_test_narrow_mpp, 128u + 48u * ref, mpp_hex);
    ro_test_put_hex(g_ro_test_narrow_ours, 128u + 48u * ref, ours_hex);
}

/* HEVC 片头帧间预测参考集的规则（docs/video/testing/reg-oracle/design.md 的"HEVC 片头帧间预测的参考集"）：四个条件都成立
 * 时 st[RefRpsIdx] 的不同字节记 mem_known，任一条件不成立、没有 DUMPRPS 或字节在区间外时照旧
 * 记未解释；DUMPRPS 行形不符时按读入错误。输入是一致性码流 RAP_A_docomo_6 第 88、90、91 幅的
 * 片头语法与两边 rps 表的真实字节（每张表其余字节两边都为 0）；另加的设想值逐条标明。 */
static void ro_cmp_rpspred_selftest(RoTestReport *report)
{
    /* 第 88 幅：RefRpsIdx 0、deltaRps 4；MPP 写 SPS 的 st[0]（S0 -8,-10,-12,-16），我方写反推的
     * st[0]（S0 -8,-10、S1 1,2）。 */
    static const char k_rps88[] =
        "DUMPRPS t-rps frame 0: st_rps_idx=11 ref_rps_idx=0 delta_rps=4 num_delta=4 used=11000"
        " use_delta=11000 s0=-4:1,-6:1 s1=-";
    static const char k_mpp88[] = "04F8FFEDFFD3FF87FF0F0000";
    static const char k_ours88[] = "22F8FFECFF050010";
    char lines[4096];
    char why[256];
    RoCmpStats stats;
    int pass;

    /* 正例：第 88 幅，四个条件都成立。 */
    ro_test_rps_tables(0u, k_mpp88, k_ours88);
    pass = ro_test_rps_one(k_rps88, &stats, lines, sizeof(lines)) && stats.MemKnown == 1 &&
           stats.MemUnknown == 0 &&
           strstr(lines, "RPSPRED t-rps frame 0: ref_rps_idx=0 result=same mpp=-4:1,-6:1/-"
                         " ours=-4:1,-6:1/- dump=-4:1,-6:1/-\n") != NULL &&
           strstr(lines, "MEMDIFF t-rps frame 0 table rps first=0x80 bytes=7 ") != NULL &&
           strstr(lines, " known=hevc-rps-inter-pred-set\n") != NULL;
    ro_check(report, "cmp-rpspred-same", pass,
             "RAP_A_docomo_6 picture 88 (st[0], deltaRps 4) was not mem_known with result=same and"
             " known=hevc-rps-inter-pred-set");

    /* 正例：第 91 幅，deltaRps 为负（RefRpsIdx 3，第 272 字节起）。 */
    ro_test_rps_tables(3u, "31FFFF03000E003C00080000", "31FFFF02000C0020");
    pass = ro_test_rps_one("DUMPRPS t-rps frame 0: st_rps_idx=11 ref_rps_idx=3 delta_rps=-2"
                           " num_delta=4 used=11100 use_delta=11100 s0=-1:1,-3:1 s1=1:1",
                           &stats, lines, sizeof(lines)) &&
           stats.MemKnown == 1 && stats.MemUnknown == 0 &&
           strstr(lines, "RPSPRED t-rps frame 0: ref_rps_idx=3 result=same mpp=-1:1,-3:1/1:1"
                         " ours=-1:1,-3:1/1:1 dump=-1:1,-3:1/1:1\n") != NULL;
    ro_check(report, "cmp-rpspred-negative", pass,
             "RAP_A_docomo_6 picture 91 (st[3], deltaRps -2) was not mem_known with result=same");

    /* 反例：第 88 幅我方用到的槽 1 取 -12（设想值；真实值 -10），推出 S0 第二项为 -8。 */
    ro_test_rps_tables(0u, k_mpp88, "22F8FFE8FF050010");
    pass = ro_test_rps_one(k_rps88, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "RPSPRED t-rps frame 0: ref_rps_idx=0 result=differ mpp=-4:1,-6:1/-"
                         " ours=-4:1,-8:1/- dump=-4:1,-6:1/-\n") != NULL;
    ro_check(report, "cmp-rpspred-differ", pass,
             "a derived set -4,-8 against MPP's -4,-6 was not mem_unknown with result=differ");

    /* 反例：我方 2 负 1 正共 3 项（设想值），num_delta 为 4。 */
    ro_test_rps_tables(0u, k_mpp88, "12F8FFECFF050000");
    pass = ro_test_rps_one(k_rps88, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "RPSPRED t-rps frame 0: ref_rps_idx=0 result=count mpp=-4:1,-6:1/-"
                         " ours=? dump=-4:1,-6:1/-\n") != NULL;
    ro_check(report, "cmp-rpspred-count", pass,
             "a set of 3 items against num_delta 4 was not mem_unknown with result=count");

    /* 反例：我方 st[0] 第 11 字节写 01（设想值；第 88 位在第 4 组结束的第 76 位之后），补位不为 0。 */
    ro_test_rps_tables(0u, k_mpp88, "22F8FFECFF05001000000001");
    pass = ro_test_rps_one(k_rps88, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "RPSPRED t-rps frame 0: ref_rps_idx=0 result=padding") != NULL;
    ro_check(report, "cmp-rpspred-padding", pass,
             "a set with a bit set after group num_delta was not mem_unknown with result=padding");

    /* 反例：第 90 幅（RefRpsIdx 2、deltaRps 1、used 10101），use_delta 取设想值 11101：MPP 推出
     * S0 (-1,1)(-3,0)、S1 (1,1)(3,1)，我方推出 S0 (-1,1)、S1 (1,1)(2,0)(3,1)，Foll 项不同。 */
    ro_test_rps_tables(2u, "22FEFFF9FF0B003400080000", "31FEFF0200080018");
    pass = ro_test_rps_one("DUMPRPS t-rps frame 0: st_rps_idx=11 ref_rps_idx=2 delta_rps=1"
                           " num_delta=4 used=10101 use_delta=11101 s0=-1:1,-3:0 s1=1:1,3:1",
                           &stats, lines, sizeof(lines)) &&
           stats.MemKnown == 0 && stats.MemUnknown == 1 &&
           strstr(lines, "RPSPRED t-rps frame 0: ref_rps_idx=2 result=differ mpp=-1:1,-3:0/1:1,3:1"
                         " ours=-1:1/1:1,2:0,3:1 dump=-1:1,-3:0/1:1,3:1\n") != NULL;
    ro_check(report, "cmp-rpspred-foll", pass,
             "picture 90 with use_delta 11101 (sets that differ only in Foll items) was not"
             " mem_unknown with result=differ");

    /* 反例：第 88 幅的 DUMPRPS 的 s0 取 -4:1,-8:1（设想值），与两边推出的集合不同。 */
    ro_test_rps_tables(0u, k_mpp88, k_ours88);
    pass = ro_test_rps_one("DUMPRPS t-rps frame 0: st_rps_idx=11 ref_rps_idx=0 delta_rps=4"
                           " num_delta=4 used=11000 use_delta=11000 s0=-4:1,-8:1 s1=-",
                           &stats, lines, sizeof(lines)) &&
           stats.MemKnown == 0 && stats.MemUnknown == 1 &&
           strstr(lines, "RPSPRED t-rps frame 0: ref_rps_idx=0 result=dump mpp=-4:1,-6:1/-"
                         " ours=-4:1,-6:1/- dump=-4:1,-8:1/-\n") != NULL;
    ro_check(report, "cmp-rpspred-dump", pass,
             "a DUMPRPS set that differs from both derived sets was not mem_unknown with"
             " result=dump");

    /* 反例：第 88 幅没有 DUMPRPS：规则不适用，没有 RPSPRED 行。 */
    pass = ro_test_rps_one(NULL, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 && strstr(lines, "RPSPRED") == NULL &&
           strstr(lines, "MEMDIFF t-rps frame 0 table rps first=0x80 bytes=7 ") != NULL;
    ro_check(report, "cmp-rpspred-absent", pass,
             "picture 88 without a DUMPRPS line was not mem_unknown, or wrote an RPSPRED line");

    /* 反例：第 88 幅另在 st[1]（第 176 字节）放一个我方 12、MPP 0 的字节（设想值）：st[0] 照旧
     * 放通，st[1] 的这一字节未解释，MEMDIFF 的 first 指向它。 */
    ro_test_rps_tables(0u, k_mpp88, k_ours88);
    g_ro_test_narrow_ours[0xB0] = 0x12u;
    pass = ro_test_rps_one(k_rps88, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "MEMDIFF t-rps frame 0 table rps first=0xB0 bytes=1 ") != NULL;
    ro_check(report, "cmp-rpspred-outside", pass,
             "a differing byte in st[1] was not left unknown with first=0xB0 while st[0] was known");

    /* 读入错误：DUMPRPS 指向没有 DUMP 行的帧、used 串长度不符、同一帧两行。 */
    {
        static const char k_no_frame[] =
            "DUMP t-rps frame 0: entries=0 addresses=0\n"
            "DUMPRPS t-rps frame 5: st_rps_idx=11 ref_rps_idx=0 delta_rps=4 num_delta=4 used=11000"
            " use_delta=11000 s0=-4:1,-6:1 s1=-\n";
        static const char k_short_used[] =
            "DUMP t-rps frame 0: entries=0 addresses=0\n"
            "DUMPRPS t-rps frame 0: st_rps_idx=11 ref_rps_idx=0 delta_rps=4 num_delta=4 used=1100"
            " use_delta=11000 s0=-4:1,-6:1 s1=-\n";
        static const char k_twice[] =
            "DUMP t-rps frame 0: entries=0 addresses=0\n"
            "DUMPRPS t-rps frame 0: st_rps_idx=11 ref_rps_idx=0 delta_rps=4 num_delta=4 used=11000"
            " use_delta=11000 s0=-4:1,-6:1 s1=-\n"
            "DUMPRPS t-rps frame 0: st_rps_idx=11 ref_rps_idx=0 delta_rps=4 num_delta=4 used=11000"
            " use_delta=11000 s0=-4:1,-6:1 s1=-\n";
        RoDumpDoc doc;
        int ok_frame;
        int ok_used;
        int ok_twice;

        memset(&doc, 0, sizeof(doc));
        ok_frame = !ro_dump_parse(k_no_frame, &doc, why, sizeof(why)) &&
                   strcmp(why, "dump rps line for t-rps frame 5, which has no DUMP lines before it") == 0;
        ro_dump_free(&doc);
        ok_used = !ro_dump_parse(k_short_used, &doc, why, sizeof(why)) &&
                  strstr(why, "4 used and 5 use_delta flags, num_delta=4 needs 5") != NULL;
        ro_dump_free(&doc);
        ok_twice = !ro_dump_parse(k_twice, &doc, why, sizeof(why)) &&
                   strcmp(why, "dump rps line twice for t-rps frame 0") == 0;
        ro_dump_free(&doc);
        ro_check(report, "dump-parse-rps-errors", ok_frame && ok_used && ok_twice,
                 "a DUMPRPS line for a frame without DUMP lines, with a used string of the wrong"
                 " length, or twice for one frame was not a read error with its reason");
    }
}

/* HEVC 片头用 SPS 下标时 Foll 项的规则（docs/video/testing/reg-oracle/design.md 的"HEVC 片头用 SPS 下标时的 Foll 项"）：
 * 没有 DUMPRPS 的帧，我方唯一一组非 0 的 st[k] 与 MPP 的同一组只差"不用于本帧"的项时，这一组的
 * 不同字节记 mem_known；任一条件不成立、帧带 DUMPRPS 或字节在区间外时照旧记未解释。输入是
 * 一致性码流 RPS_D_ericsson_6 第 6 幅（片头 short_term_ref_pic_set_idx 1）与第 16 幅（idx 2）
 * 两边 st[idx] 的真实 48 字节（其后各字节两边都为 0，每张表其余字节两边都为 0）；另加的
 * 设想值逐条标明。 */
static void ro_cmp_rpsfoll_selftest(RoTestReport *report)
{
    /* 第 6 幅：MPP 写 SPS 的 st[1]（S0 (-10,0)(-30,1)），我方写还原的集合（S0 (-30,1)）。 */
    static const char k_mpp6[] = "02F6FFC4FF03";
    static const char k_ours6[] = "01E2FF01";
    char lines[4096];
    RoCmpStats stats;
    int pass;

    /* 正例：第 6 幅，四个条件都成立。 */
    ro_test_rps_tables(1u, k_mpp6, k_ours6);
    pass = ro_test_rps_one(NULL, &stats, lines, sizeof(lines)) && stats.MemKnown == 1 &&
           stats.MemUnknown == 0 &&
           strstr(lines, "RPSFOLL t-rps frame 0: st=1 result=same mpp=-10:0,-30:1/- ours=-30:1/-\n") !=
               NULL &&
           strstr(lines, "MEMDIFF t-rps frame 0 table rps first=0xB0 bytes=5 ") != NULL &&
           strstr(lines, " known=hevc-rps-sps-foll-omitted\n") != NULL;
    ro_check(report, "cmp-rpsfoll-same", pass,
             "RPS_D_ericsson_6 picture 6 (st[1], ours lacks the Foll item -10:0) was not mem_known"
             " with result=same and known=hevc-rps-sps-foll-omitted");

    /* 正例：第 16 幅，MPP 的 st[2] 五项（只有 -10 用于本帧），我方只写 (-10,1)。 */
    ro_test_rps_tables(2u, "05F6FFD9FF89FFD3FD67FA0F", "01F6FF01");
    pass = ro_test_rps_one(NULL, &stats, lines, sizeof(lines)) && stats.MemKnown == 1 &&
           stats.MemUnknown == 0 &&
           strstr(lines, "RPSFOLL t-rps frame 0: st=2 result=same"
                         " mpp=-10:1,-20:0,-30:0,-70:0,-90:0/- ours=-10:1/-\n") != NULL &&
           strstr(lines, " known=hevc-rps-sps-foll-omitted\n") != NULL;
    ro_check(report, "cmp-rpsfoll-five", pass,
             "RPS_D_ericsson_6 picture 16 (st[2], four Foll items missing on our side) was not"
             " mem_known with result=same");

    /* 反例：第 6 幅的 MPP 改为 (-10,1)(-30,1)（设想值）：我方少了一项用于本帧的项。 */
    ro_test_rps_tables(1u, "02F6FFC5FF03", k_ours6);
    pass = ro_test_rps_one(NULL, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "RPSFOLL t-rps frame 0: st=1 result=used mpp=-10:1,-30:1/- ours=-30:1/-\n") !=
               NULL;
    ro_check(report, "cmp-rpsfoll-used", pass,
             "a missing item that is used by the current picture was not mem_unknown with"
             " result=used");

    /* 反例：第 6 幅的我方改为 (-31,1)（设想值）：项不同。 */
    ro_test_rps_tables(1u, k_mpp6, "01E1FF01");
    pass = ro_test_rps_one(NULL, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "RPSFOLL t-rps frame 0: st=1 result=differ mpp=-10:0,-30:1/- ours=-31:1/-\n") !=
               NULL;
    ro_check(report, "cmp-rpsfoll-differ", pass,
             "our item -31:1 against MPP's -10:0,-30:1 was not mem_unknown with result=differ");

    /* 反例：第 6 幅的我方改为 (-30,1)(-40,0)（设想值）：我方多出一项。 */
    ro_test_rps_tables(1u, k_mpp6, "02E2FFB1FF01");
    pass = ro_test_rps_one(NULL, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "RPSFOLL t-rps frame 0: st=1 result=differ mpp=-10:0,-30:1/-"
                         " ours=-30:1,-40:0/-\n") != NULL;
    ro_check(report, "cmp-rpsfoll-extra", pass,
             "an extra item on our side was not mem_unknown with result=differ");

    /* 反例：第 6 幅另在两边的 st[0] 写同一组 (-10,1)（设想值，取 SPS 的 st[0]）：我方有两组
     * 非 0，st[1] 的不同字节不放通。 */
    ro_test_rps_tables(1u, k_mpp6, k_ours6);
    ro_test_put_hex(g_ro_test_narrow_mpp, 128u, "01F6FF01");
    ro_test_put_hex(g_ro_test_narrow_ours, 128u, "01F6FF01");
    pass = ro_test_rps_one(NULL, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "RPSFOLL t-rps frame 0: st=0 result=single mpp=? ours=?\n") != NULL &&
           strstr(lines, "MEMDIFF t-rps frame 0 table rps first=0xB0 bytes=5 ") != NULL;
    ro_check(report, "cmp-rpsfoll-single", pass,
             "two non-zero short-term sets on our side were not mem_unknown with result=single");

    /* 反例：正例 1 的帧带 DUMPRPS（cmp-rpspred-same 的行，ref_rps_idx 0 指向两边都为 0 的
     * st[0]）：本规则不适用，st[1] 的不同字节未解释，没有 RPSFOLL 行。 */
    ro_test_rps_tables(1u, k_mpp6, k_ours6);
    pass = ro_test_rps_one("DUMPRPS t-rps frame 0: st_rps_idx=11 ref_rps_idx=0 delta_rps=4"
                           " num_delta=4 used=11000 use_delta=11000 s0=-4:1,-6:1 s1=-",
                           &stats, lines, sizeof(lines)) &&
           stats.MemKnown == 0 && stats.MemUnknown == 1 && strstr(lines, "RPSFOLL") == NULL &&
           strstr(lines, "MEMDIFF t-rps frame 0 table rps first=0xB0 bytes=5 ") != NULL;
    ro_check(report, "cmp-rpsfoll-dumprps", pass,
             "picture 6 with a DUMPRPS line was not left mem_unknown, or wrote an RPSFOLL line");

    /* 反例：正例 1 另在第 0 个长期项（第 2 字节）放一个我方 12、MPP 0 的字节（设想值；我方
     * 不为 0，"我方为 0"的长期项盖不住）：st[1] 照旧放通，MEMDIFF 的 first 指向第 2 字节。 */
    ro_test_rps_tables(1u, k_mpp6, k_ours6);
    g_ro_test_narrow_ours[2] = 0x12u;
    pass = ro_test_rps_one(NULL, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "RPSFOLL t-rps frame 0: st=1 result=same") != NULL &&
           strstr(lines, "MEMDIFF t-rps frame 0 table rps first=0x2 bytes=1 ") != NULL;
    ro_check(report, "cmp-rpsfoll-outside", pass,
             "a differing byte in long-term entry 0 was not left unknown with first=0x2 while st[1]"
             " was known");

    /* 反例：正例 1 的我方 st[1] 第 33 字节写 01（设想值；第 264 位，在第 263 位之后）。 */
    ro_test_rps_tables(1u, k_mpp6, k_ours6);
    g_ro_test_narrow_ours[128u + 48u + 33u] = 0x01u;
    pass = ro_test_rps_one(NULL, &stats, lines, sizeof(lines)) && stats.MemKnown == 0 &&
           stats.MemUnknown == 1 &&
           strstr(lines, "RPSFOLL t-rps frame 0: st=1 result=padding mpp=-10:0,-30:1/- ours=?\n") !=
               NULL;
    ro_check(report, "cmp-rpsfoll-padding", pass,
             "a set bit after bit 263 on our side was not mem_unknown with result=padding");
}

/* HEVC 参考槽配对的自测输入：一帧一个作业，count 个偏移两边都写。blocks 非 NULL 时这一段
 * 带块图（比地址偏移），offs 是 MPP 一侧记下的缓冲内偏移。 */
#define RO_TEST_REFMAP_MAX 12

static int ro_test_refmap_run(const uint32_t *offsets, const uint32_t *mpp, const uint32_t *ours,
                              int count, RoDumpBlock *blocks, int block_count,
                              const RoJobOffset *offs, int off_count, int verbose,
                              RoCmpStats *stats, char *lines, size_t lines_cap)
{
    const RoSegment *seg = &k_ro_segments[ro_segment_find("hevc-main-320x240")];
    RoDumpEntry ent[RO_TEST_REFMAP_MAX];
    RoJobReg regs[RO_TEST_REFMAP_MAX];
    RoDumpFrame frames[1];
    RoJob job;
    const RoJob *jobs[1];
    RoDumpSeg dumped;
    RoCmpSink sink;
    char why[256];
    int i;

    if (count > RO_TEST_REFMAP_MAX)
        return 0;
    for (i = 0; i < count; i++) {
        ent[i].Offset = offsets[i];
        ent[i].Value = ours[i];
        ent[i].Flags = 0u;
        regs[i].Offset = offsets[i];
        regs[i].Value = mpp[i];
        regs[i].Size = 0u;
    }
    ro_test_frame(&frames[0], ent, count);
    ro_test_job(&job, regs, count);
    job.OffsetCount = off_count;
    job.Offsets = offs;
    jobs[0] = &job;

    memset(&dumped, 0, sizeof(dumped));
    snprintf(dumped.Name, sizeof(dumped.Name), "%s", seg->Name);
    dumped.Count = 1;
    dumped.Cap = 1;
    dumped.Frames = frames;
    dumped.BlockCount = block_count;
    dumped.BlockCap = block_count;
    dumped.Blocks = blocks;

    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    if (lines && lines_cap)
        lines[0] = '\0';
    return ro_cmp_segment(seg, &dumped, jobs, 1, NULL, NULL, 0, NULL, 0, NULL, 0, NULL, 0, verbose,
                          lines ? &sink : NULL, stats, why, sizeof(why));
}

/* HEVC 参考槽按 POC 配对。输入取 RAP_A_docomo_6 的对照第 2 帧（当前 POC 0x44）两边的
 * 真实读数：MPP 槽 0 = POC 0x48、槽 1 = POC 0x40，参考帧地址 0x290/0x294 是文件号 0x47、
 * 0x42，colmv 0x2D4/0x2D8 是 0x48、0x43；我方槽 0 = POC 0x40、槽 1 = POC 0x48，地址
 * 0x20019000、0x20064000，colmv 0x20061000、0x200AC000；两边 reg099 都是 0x3，POC 高位
 * 0x320、0x324 都是 0（同一次对照第 2 帧的两边真实读数）。地址偏移与有效位换槽的两例是设想值，各自标明。 */
static void ro_cmp_refmap_selftest(RoTestReport *report)
{
    static const uint32_t k_off[10] = {
        0x10Cu, 0x110u, 0x114u, 0x18Cu, 0x290u, 0x294u, 0x2D4u, 0x2D8u, 0x320u, 0x324u
    };
    static const uint32_t k_mpp[10] = {
        0x48u, 0x40u, 0x0u, 0x3u, 0x47u, 0x42u, 0x48u, 0x43u, 0x0u, 0x0u
    };
    static const uint32_t k_ours[10] = {
        0x40u, 0x48u, 0x0u, 0x3u, 0x20019000u, 0x20064000u, 0x20061000u, 0x200AC000u, 0x0u, 0x0u
    };
    uint32_t ours[10];
    char lines[2048];
    RoCmpStats stats;
    int pass;

    /* 1. 只次序不同：两个 POC 寄存器按映射后相等，记 known，没有未解释；-v 写 REFMAP 行。 */
    pass = ro_test_refmap_run(k_off, k_mpp, k_ours, 10, NULL, 0, NULL, 0, 1, &stats, lines,
                              sizeof(lines)) &&
           stats.Known == 2 && stats.Unknown == 0 && stats.AddrOk == 4 &&
           strstr(lines, "REFMAP hevc-main-320x240 frame 0 ours->mpp=0->1,1->0") != NULL &&
           strstr(lines, "reg=0x10C class=value mpp=0x00000048 ours=0x00000040 xor=0x00000008"
                         " known=hevc-ref-slot-order") != NULL &&
           strstr(lines, "reg=0x110") != NULL;
    ro_check(report, "cmp-hevc-ref-slot-order", pass,
             "RAP_A_docomo_6 frame 2 (POC 0x48,0x40 against 0x40,0x48, reg099 0x3 on both sides)"
             " was not two known registers with one REFMAP line and no unknown");

    /* 2. 我方 0x110 写 0x4A：多重集不同，逐槽比较，两个 POC 寄存器都未解释。 */
    memcpy(ours, k_ours, sizeof(ours));
    ours[1] = 0x4Au;
    pass = ro_test_refmap_run(k_off, k_mpp, ours, 10, NULL, 0, NULL, 0, 1, &stats, lines,
                              sizeof(lines)) &&
           stats.Known == 0 && stats.Unknown == 2 && strstr(lines, "REFMAP") == NULL;
    ro_check(report, "cmp-hevc-ref-set-differs", pass,
             "POC 0x40,0x4A against 0x48,0x40 was paired instead of two unknown slot registers");

    /* 3. 次序相同（我方照 MPP 的次序）：与逐槽比较相同，全部 equal 或 addr_ok。 */
    memcpy(ours, k_ours, sizeof(ours));
    ours[0] = 0x48u;
    ours[1] = 0x40u;
    pass = ro_test_refmap_run(k_off, k_mpp, ours, 10, NULL, 0, NULL, 0, 1, &stats, lines,
                              sizeof(lines)) &&
           stats.Known == 0 && stats.Unknown == 0 && stats.Equal == 6 && stats.AddrOk == 4 &&
           strstr(lines, "REFMAP") == NULL;
    ro_check(report, "cmp-hevc-ref-same-order", pass,
             "the same slot order was not six equal and four addr_ok registers without REFMAP");

    /* 4. 有效位条数不同（我方 reg099 = 0x1）：逐槽比较，两个 POC 与 reg099 都未解释。 */
    memcpy(ours, k_ours, sizeof(ours));
    ours[3] = 0x1u;
    pass = ro_test_refmap_run(k_off, k_mpp, ours, 10, NULL, 0, NULL, 0, 0, &stats, lines,
                              sizeof(lines)) &&
           stats.Known == 0 && stats.Unknown == 3;
    ro_check(report, "cmp-hevc-ref-valid-count", pass,
             "one valid slot against two was paired instead of three unknown registers");

    /* 5. 一边缺 reg099（MPP 没写）：不配对，逐槽比较，两个 POC 未解释。 */
    {
        static const uint32_t k_off9[9] = {
            0x10Cu, 0x110u, 0x114u, 0x290u, 0x294u, 0x2D4u, 0x2D8u, 0x320u, 0x324u
        };
        static const uint32_t k_mpp9[9] = {
            0x48u, 0x40u, 0x0u, 0x47u, 0x42u, 0x48u, 0x43u, 0x0u, 0x0u
        };
        static const uint32_t k_ours9[9] = {
            0x40u, 0x48u, 0x0u, 0x20019000u, 0x20064000u, 0x20061000u, 0x200AC000u, 0x0u, 0x0u
        };

        pass = ro_test_refmap_run(k_off9, k_mpp9, k_ours9, 9, NULL, 0, NULL, 0, 0, &stats, lines,
                                  sizeof(lines)) &&
               stats.Known == 0 && stats.Unknown == 2;
        ro_check(report, "cmp-hevc-ref-valid-absent", pass,
                 "the slots were paired although neither side's reg099 is in the comparison");
    }

    /* 6. 有效位与 POC 高位换槽（设想值）：MPP 用槽 0、2（POC 0x48、0x40，reg099 0x5，
     *    槽 2 的 POC 高位 3），我方用槽 0、1（POC 0x40、0x48，reg099 0x3，槽 0 的 POC 高位
     *    3）。映射 0->2、1->0，空槽 2 对 MPP 的空槽 1：reg099、0x320 与三个 POC 寄存器都按
     *    映射相等，记 known。槽 2 的地址两边都写（空槽填错误参考），仍是 addr_ok。 */
    {
        static const uint32_t k_off12[12] = {
            0x10Cu, 0x110u, 0x114u, 0x18Cu, 0x290u, 0x294u, 0x298u, 0x2D4u, 0x2D8u, 0x2DCu,
            0x320u, 0x324u
        };
        static const uint32_t k_mpp12[12] = {
            0x48u, 0x0u, 0x40u, 0x5u, 0x47u, 0x47u, 0x42u, 0x48u, 0x48u, 0x43u, 0x00000300u, 0x0u
        };
        uint32_t ours12[12] = {
            0x40u, 0x48u, 0x0u, 0x3u, 0x20019000u, 0x20064000u, 0x20019000u, 0x20061000u,
            0x200AC000u, 0x20061000u, 0x00000003u, 0x0u
        };

        pass = ro_test_refmap_run(k_off12, k_mpp12, ours12, 12, NULL, 0, NULL, 0, 1, &stats,
                                  lines, sizeof(lines)) &&
               stats.Known == 5 && stats.Unknown == 0 && stats.AddrOk == 6 &&
               strstr(lines, "ours->mpp=0->2,1->0") != NULL;
        /* 同一输入里我方槽 0 的 POC 高位改为 0：映射后与 MPP 的槽 2（3）不同，0x320 未解释。 */
        ours12[10] = 0x0u;
        pass = pass &&
               ro_test_refmap_run(k_off12, k_mpp12, ours12, 12, NULL, 0, NULL, 0, 0, &stats,
                                  lines, sizeof(lines)) &&
               stats.Known == 4 && stats.Unknown == 1 && strstr(lines, "reg=0x320") != NULL;
    }
    ro_check(report, "cmp-hevc-ref-valid-high-mapped", pass,
             "reg099 0x5 against 0x3 and POC high slot 2 against slot 0 were not paired, or a"
             " POC high that differs after pairing was passed");

    /* 7. 地址偏移按映射后的槽比（设想值：真实读数里 MPP 的参考没有记下偏移）：MPP 槽 0 记
     *    偏移 0x100、槽 1 为 0，我方槽 1 的地址在 surface[1] 内偏移 0x100、槽 0 偏移 0。
     *    映射后两处都相等，记 addroff_known；次序相同的同一输入逐槽比，两处都未解释。 */
    {
        static const RoJobOffset k_offs[1] = { { 0x290u / 4u, 0x100u } };
        RoDumpBlock blocks[2];

        memset(blocks, 0, sizeof(blocks));
        snprintf(blocks[0].Name, sizeof(blocks[0].Name), "surface[0]");
        blocks[0].Gpu = 0x20019000u;
        blocks[0].Size = 303232u;
        snprintf(blocks[1].Name, sizeof(blocks[1].Name), "surface[1]");
        blocks[1].Gpu = 0x20064000u;
        blocks[1].Size = 303232u;
        memcpy(ours, k_ours, sizeof(ours));
        ours[5] = 0x20064100u;
        ours[6] = 0x20019000u; /* colmv 也放在块首，偏移 0，与 MPP 相等 */
        ours[7] = 0x20064000u;
        pass = ro_test_refmap_run(k_off, k_mpp, ours, 10, blocks, 2, k_offs, 1, 1, &stats, lines,
                                  sizeof(lines)) &&
               stats.Unknown == 0 && stats.AddroffKnown == 2 && stats.AddroffUnknown == 0 &&
               strstr(lines, "ADDROFF hevc-main-320x240 frame 0 reg=0x290 mpp_off=0x100"
                             " ours_off=0x0 ours_block=surface[0] known=hevc-ref-slot-order") !=
                   NULL;
        ours[0] = 0x48u;
        ours[1] = 0x40u;
        pass = pass &&
               ro_test_refmap_run(k_off, k_mpp, ours, 10, blocks, 2, k_offs, 1, 0, &stats, lines,
                                  sizeof(lines)) &&
               stats.AddroffKnown == 0 && stats.AddroffUnknown == 2;
        ro_check(report, "cmp-hevc-ref-addroff-mapped", pass,
                 "reference offsets 0x100 and 0 in swapped slots were not two addroff_known, or"
                 " the same offsets in the same slot order were passed");
    }
}

/* H.264 参考槽配对的自测输入：一帧一个作业，count 个偏移两边都写。段取内置的 h264-main
 * （单元 1、格式 1），一帧的写表与作业里都只放测试给的寄存器。 */
#define RO_TEST_H264_REFMAP_MAX 20

static int ro_test_h264_refmap_run(const uint32_t *offsets, const uint32_t *mpp,
                                   const uint32_t *ours, int count, int verbose, RoCmpStats *stats,
                                   char *lines, size_t lines_cap)
{
    const RoSegment *seg = &k_ro_segments[ro_segment_find("h264-main")];
    RoDumpEntry ent[RO_TEST_H264_REFMAP_MAX];
    RoJobReg regs[RO_TEST_H264_REFMAP_MAX];
    RoDumpFrame frames[1];
    RoJob job;
    const RoJob *jobs[1];
    RoDumpSeg dumped;
    RoCmpSink sink;
    char why[256];
    int i;

    if (count > RO_TEST_H264_REFMAP_MAX)
        return 0;
    for (i = 0; i < count; i++) {
        ent[i].Offset = offsets[i];
        ent[i].Value = ours[i];
        ent[i].Flags = 0u;
        regs[i].Offset = offsets[i];
        regs[i].Value = mpp[i];
        regs[i].Size = 0u;
    }
    ro_test_frame(&frames[0], ent, count);
    ro_test_job(&job, regs, count);
    jobs[0] = &job;

    memset(&dumped, 0, sizeof(dumped));
    snprintf(dumped.Name, sizeof(dumped.Name), "%s", seg->Name);
    dumped.Count = 1;
    dumped.Cap = 1;
    dumped.Frames = frames;

    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    if (lines && lines_cap)
        lines[0] = '\0';
    return ro_cmp_segment(seg, &dumped, jobs, 1, NULL, NULL, 0, NULL, 0, NULL, 0, NULL, 0, verbose,
                          lines ? &sink : NULL, stats, why, sizeof(why));
}

/* H.264 参考槽按 POC 配对，以及两张私有表里按参考槽编号的位域。寄存器、rps 表的前 128 字节
 * 与 spspps 表第 0 格都取 MR1_BT_A 第 61 帧两边的读数。两边的读数都在电脑上对同一份码流算出，
 * 不是开发板的寄存器转储：我方取自解码探针 `-scan -regs -mem` 写出的 DUMP 与 DUMPMEM 行，
 * MPP 取自对照台 `-mpp-dump -file MR1_BT_A.h264 -codec h264` 的 MPP 行（MPP 的解析器与 HAL
 * 在进程内解码，设备替身收写表）：
 *
 *   POC 0x10C～0x140：MPP 0x2F,0x2F,0x37,0x37,0x39,0x39,0x3B,0x3B,0x3C,0x3C,0x28,0x28,
 *   0x32,0x32；我方 0x28,0x28,0x2F,0x2F,0x32,0x32,0x37,0x37,0x39,0x39,0x3B,0x3B,0x3C,0x3C。
 *   参考信息位 0x18C、0x190 两边都是 0x0E0E0E0E 与 0x000E0E0E（七个有效参考）。
 *   rps 表：两边三张初始参考表都是七项，DPB 下标 MPP 4,3,2,1,0,6,5、我方 6,5,4,3,1,2,0。
 *   spspps 表第 0 格第 43 字节：长期参考位图 MPP 0x60（槽 5、6）、我方 0x05（槽 0、2）。
 *
 * 两张表除上面这些字节外两边都是 0；其余用例的输入是设想值，各自标明。 */
static void ro_cmp_h264_refmap_selftest(RoTestReport *report)
{
    static const uint32_t k_off[18] = {
        0x10Cu, 0x110u, 0x114u, 0x118u, 0x11Cu, 0x120u, 0x124u, 0x128u, 0x12Cu,
        0x130u, 0x134u, 0x138u, 0x13Cu, 0x140u, 0x18Cu, 0x190u, 0x194u, 0x198u
    };
    static const uint32_t k_mpp[18] = {
        0x2Fu, 0x2Fu, 0x37u, 0x37u, 0x39u, 0x39u, 0x3Bu, 0x3Bu, 0x3Cu,
        0x3Cu, 0x28u, 0x28u, 0x32u, 0x32u, 0x0E0E0E0Eu, 0x000E0E0Eu, 0x0u, 0x0u
    };
    static const uint32_t k_ours[18] = {
        0x28u, 0x28u, 0x2Fu, 0x2Fu, 0x32u, 0x32u, 0x37u, 0x37u, 0x39u,
        0x39u, 0x3Bu, 0x3Bu, 0x3Cu, 0x3Cu, 0x0E0E0E0Eu, 0x000E0E0Eu, 0x0u, 0x0u
    };
    /* MR1_BT_A 第 61 帧的 rps 表前 128 字节：十六个 DPB 下标的 frame_num 折算值、两个 0 与
     * P、B0、B1 三张初始参考表（每张 32 项、7 位一项）。 */
    static const char k_rps_mpp[] =
        "0F00170019001B001C0001000000000000000000000000000000000000000000"
        "0000000094892402B15400000000000000000000000000000000000000000000"
        "94892402B15400000000000000000000000000000000000000000000138A2402"
        "B154000000000000000000000000000000000000000000000000000000000000";
    static const char k_rps_ours[] =
        "01000F000000170019001B001C00000000000000000000000000000000000000"
        "00000000960A6512914000000000000000000000000000000000000000000000"
        "960A6512914000000000000000000000000000000000000000000000150B6512"
        "9140000000000000000000000000000000000000000000000000000000000000";
    /* MR1_BT_A 第 61 帧的 spspps 表第 0 格：第 40～42 字节是缩放表地址（已知差异
     * h264-spspps-scaling-addr），第 43、44 字节是长期参考位图。 */
    static const char k_spspps_mpp[] =
        "FF3F409CE0022440070000000000000000000000000000000000000000000000"
        "FF1F0300000000000000006000000000";
    static const char k_spspps_ours[] =
        "FF3F409CE0022440070000000000000000000000000000000000000000000000"
        "FF1F0300000000009000200500000000";
    static const uint32_t k_map[16] = {
        5u, 0u, 6u, 1u, 2u, 3u, 4u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u
    };
    uint32_t ours[18];
    char lines[2048];
    RoCmpStats stats;
    RoRefSlotMap map;
    RoDumpEntry ent[1];
    RoJobReg regs[1];
    RoDumpFrame frame;
    RoJob job;
    int pass;

    /* 1. 只次序不同：十四处 POC 按映射后相等，记 known，没有未解释；-v 的 REFMAP 行排出七
     *    个槽的配对。 */
    pass = ro_test_h264_refmap_run(k_off, k_mpp, k_ours, 18, 1, &stats, lines, sizeof(lines)) &&
           stats.Known == 14 && stats.Unknown == 0 && stats.Equal == 4 &&
           strstr(lines, "REFMAP h264-main frame 0 ours->mpp=0->5,1->0,2->6,3->1,4->2,5->3,6->4") !=
               NULL &&
           strstr(lines, "reg=0x10C class=value mpp=0x0000002F ours=0x00000028 xor=0x00000007"
                         " known=h264-ref-slot-order") != NULL;
    ro_check(report, "cmp-h264-ref-slot-order", pass,
             "MR1_BT_A frame 61 (POC 0x28..0x3C against 0x2F..0x32, ref info 0x0E on seven"
             " slots) was not fourteen known registers with one REFMAP line and no unknown");

    /* 2. 参考集合不同（设想值：我方槽 6 的底场 POC 改为 0x3D）：多重集不同，逐槽比较，十四
     *    处 POC 都未解释，没有 REFMAP 行。 */
    memcpy(ours, k_ours, sizeof(ours));
    ours[13] = 0x3Du;
    pass = ro_test_h264_refmap_run(k_off, k_mpp, ours, 18, 1, &stats, lines, sizeof(lines)) &&
           stats.Known == 0 && stats.Unknown == 14 && strstr(lines, "REFMAP") == NULL;
    ro_check(report, "cmp-h264-ref-set-differs", pass,
             "POC 0x28..0x3C with the bottom field of slot 6 at 0x3D was paired instead of"
             " fourteen unknown slot registers");

    /* 3. 次序相同（我方照 MPP 的次序）：与逐槽比较相同，十六处 equal，没有 known 与 REFMAP。 */
    memcpy(ours, k_ours, sizeof(ours));
    memcpy(ours, k_mpp, sizeof(k_mpp));
    pass = ro_test_h264_refmap_run(k_off, k_mpp, ours, 18, 1, &stats, lines, sizeof(lines)) &&
           stats.Known == 0 && stats.Unknown == 0 && stats.Equal == 18 &&
           strstr(lines, "REFMAP") == NULL;
    ro_check(report, "cmp-h264-ref-same-order", pass,
             "the same slot order was not sixteen equal registers without REFMAP");

    /* 4. 两边都没有参考信息寄存器：不配对，两处 POC 未解释。 */
    {
        static const uint32_t k_off4[4] = { 0x10Cu, 0x110u, 0x114u, 0x118u };
        static const uint32_t k_mpp4[4] = { 0x30u, 0x30u, 0x40u, 0x40u };
        static const uint32_t k_ours4[4] = { 0x40u, 0x40u, 0x30u, 0x30u };

        pass = ro_test_h264_refmap_run(k_off4, k_mpp4, k_ours4, 4, 0, &stats, lines,
                                      sizeof(lines)) &&
               stats.Known == 0 && stats.Unknown == 4 && strstr(lines, "REFMAP") == NULL;
        ro_check(report, "cmp-h264-ref-valid-absent", pass,
                 "two swapped POC pairs without the ref info registers were paired instead of"
                 " four unknown registers");
    }

    /* 5. rps 表：三张初始参考表的项数、底场位与项的位置都相同，只是 DPB 的下标不同；换到我方
     *    的下标空间后整张表逐字节相同，记 mem_known，-v 的 REFDPB 行列出七个下标的配对。 */
    memset(g_ro_test_narrow_mpp, 0, 384u);
    memset(g_ro_test_narrow_ours, 0, 384u);
    ro_test_put_hex(g_ro_test_narrow_mpp, 0u, k_rps_mpp);
    ro_test_put_hex(g_ro_test_narrow_ours, 0u, k_rps_ours);
    pass = ro_test_mem_map(1, 1, "rps", 384u, NULL, 0, NULL, 0, NULL, RO_KNOWN_MEM_PTR,
                           RO_KNOWN_MEM_COUNT, 1, &stats, lines, sizeof(lines)) &&
           stats.MemTables == 1 && stats.MemKnown == 1 && stats.MemUnknown == 0 &&
           strstr(lines, "REFDPB t-narrow frame 0 ours->mpp=0->5,1->0,2->6,3->1,4->2,5->3,6->4") !=
               NULL &&
           strstr(lines, "MEMDIFF t-narrow frame 0 table rps first=0x0 bytes=25"
                         " mpp=0F00170019001B001C00010000000000"
                         " ours=01000F000000170019001B001C000000") != NULL &&
           strstr(lines, "known=h264-ref-slot-order") != NULL;
    ro_check(report, "cmp-h264-rps-dpb-map", pass,
             "MR1_BT_A frame 61 rps table (seven references on both sides, DPB indices 0..6"
             " against MPP 6,5,4,3,1,2,0) was not mem_known with one REFDPB line");

    /* 反例（设想值）：我方的 P 表第 0 项下标由 6 改为 5，与第 1 项的 5 冲突，映射不成立，
     * 照旧逐字节比，记 mem_unknown。 */
    memset(g_ro_test_narrow_ours, 0, 384u);
    ro_test_put_hex(g_ro_test_narrow_ours, 0u, k_rps_ours);
    g_ro_test_narrow_ours[0x24u] = 0x95u;
    pass = ro_test_mem_map(1, 1, "rps", 384u, NULL, 0, NULL, 0, NULL, RO_KNOWN_MEM_PTR,
                           RO_KNOWN_MEM_COUNT, 1, &stats, lines, sizeof(lines)) &&
           stats.MemKnown == 0 && stats.MemUnknown == 1 && strstr(lines, "REFDPB") == NULL;
    ro_check(report, "cmp-h264-rps-dpb-conflict", pass,
             "a P list whose first item repeats the second item's DPB index was remapped"
             " instead of mem_unknown");

    /* 反例（设想值）：我方 DPB 下标 0 的 frame_num 折算值由 1 改为 2，对上的两格不同，映射
     * 不成立。 */
    memset(g_ro_test_narrow_ours, 0, 384u);
    ro_test_put_hex(g_ro_test_narrow_ours, 0u, k_rps_ours);
    g_ro_test_narrow_ours[0] = 0x02u;
    pass = ro_test_mem_map(1, 1, "rps", 384u, NULL, 0, NULL, 0, NULL, RO_KNOWN_MEM_PTR,
                           RO_KNOWN_MEM_COUNT, 1, &stats, lines, sizeof(lines)) &&
           stats.MemKnown == 0 && stats.MemUnknown == 1;
    ro_check(report, "cmp-h264-rps-frame-num", pass,
             "frame_num 2 against 1 on the paired DPB index was remapped instead of"
             " mem_unknown");

    /* 6. spspps 表：每格第 43 字节是十六个参考槽的长期参考位图（我方槽 0、2 长期，MPP 槽 5、
     *    6 长期，正是同一组参考换到 MPP 的槽号），按参考槽的映射换算后相同；第 40、42 字节由
     *    已知差异 h264-spspps-scaling-addr 放通，整格记 mem_known。-v 的 REFLT 行整行核对：
     *    行尾按我方槽号升序列出这一帧七个有效槽的配对，与同一帧的 REFMAP 行相同，行尾没有别
     *    的内容。 */
    memset(g_ro_test_narrow_mpp, 0, 12416u);
    memset(g_ro_test_narrow_ours, 0, 12416u);
    ro_test_put_hex(g_ro_test_narrow_mpp, 0u, k_spspps_mpp);
    ro_test_put_hex(g_ro_test_narrow_ours, 0u, k_spspps_ours);
    memset(&map, 0, sizeof(map));
    map.Active = 1;
    map.Format = 1;
    map.OursValid = 0x7Fu;
    memcpy(map.Map, k_map, sizeof(k_map));
    pass = ro_test_mem_map(1, 1, "spspps", 12416u, NULL, 0, NULL, 0, &map, RO_KNOWN_MEM_PTR,
                           RO_KNOWN_MEM_COUNT, 1, &stats, lines, sizeof(lines)) &&
           stats.MemTables == 1 && stats.MemKnown == 1 && stats.MemUnknown == 0 &&
           strstr(lines, "known=h264-spspps-scaling-addr+h264-ref-slot-order") != NULL &&
           strstr(lines, "REFLT t-narrow frame 0 table spspps ours->mpp="
                         "0->5,1->0,2->6,3->1,4->2,5->3,6->4\n") != NULL;
    ro_check(report, "cmp-h264-spspps-lt-map", pass,
             "MR1_BT_A frame 61 spspps cell 0 (long-term bitmap 0x05 on our side, 0x60 on MPP"
             " with slots 0,2 against 5,6) was not mem_known with both known ids");

    /* 反例：映射恒等（没有配对）：第 43 字节照旧未解释。 */
    memset(&map, 0, sizeof(map));
    pass = ro_test_mem_map(1, 1, "spspps", 12416u, NULL, 0, NULL, 0, &map, RO_KNOWN_MEM_PTR,
                           RO_KNOWN_MEM_COUNT, 1, &stats, lines, sizeof(lines)) &&
           stats.MemKnown == 0 && stats.MemUnknown == 1 && strstr(lines, "REFLT") == NULL;
    ro_check(report, "cmp-h264-spspps-lt-ident", pass,
             "the long-term bitmap with an identity slot map was remapped instead of"
             " mem_unknown");

    /* 7. 空写表与空作业：不给出映射。 */
    memset(ent, 0, sizeof(ent));
    memset(regs, 0, sizeof(regs));
    ro_test_frame(&frame, ent, 0);
    ro_test_job(&job, regs, 0);
    pass = !ro_ref_slot_map(1, 1, &frame, &job, &map) && !ro_ref_slot_map(1, 0, &frame, &job, &map);
    ro_check(report, "cmp-h264-ref-map-empty", pass,
             "an empty write table was paired instead of leaving the slots unpaired");
}

/* ---- 编码段：条数行的读入、不比的段与逐寄存器比较 ---------------------------------------------------------- */

/* 合成 -dump 文本的容量：base_176x144 第 0 帧的 1,341 条写表行约 104 KiB。 */
#define RO_TEST_ENC_TEXT_BYTES 131072u

/* 无符号小端整数：vencprobe_dump_data.h 的一格写表是 8 字节的 { Reg, Flags, Value }。 */
static uint32_t ro_test_le16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t ro_test_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* `base_176x144` 第 0 帧的合成 -dump 文本：三行 DUMP（取自编码探针 -dump 的真实行）与
 * 逐条写表。条目取 vencprobe_dump_data.h 的 k_venc_dump_table[0]：那份私表与探针
 * -dump -regs 的逐条行出自同一份写表。Entries 是要写的条目数（从 0 起），
 * ClearFirstAddr 非 0 时把第一条地址条目的 flags bit0 清零。返回 1 = 写好；
 * 0 = 缓冲区不够。 */
static int ro_test_enc_text(char *out, size_t cap, int entries, int clear_first_addr)
{
    static const char k_head[] =
        "DUMP base_176x144 frame 0: 176x144 profile 66 qp 30 IDR pattern A stride 176;"
        " input 38016, stream 103552, recn 54272, thumb 8192 byte(s)\n"
        "DUMP base_176x144 frame 0: sps 13 + pps 8 byte(s), level 11, entropy 0,"
        " transform_8x8 0, deblock present 1, max refs 1; slice qp 30 deb p 0 a 0,"
        " frame_num 0, idr_pic_id 0, poc_lsb 0\n"
        "DUMP base_176x144 frame 0: entries 1341 addresses 13\n";
    size_t len = sizeof(k_head) - 1u;
    int cleared = 0;
    int i;

    if (len >= cap)
        return 0;
    memcpy(out, k_head, len + 1u);
    for (i = 0; i < entries; i++) {
        const uint8_t *rec = &k_venc_dump_table[0][16u + (size_t)i * 8u];
        uint32_t offset = ro_test_le16(rec);
        uint32_t flags = ro_test_le16(rec + 2);
        uint32_t value = ro_test_le32(rec + 4);
        int n;

        if (clear_first_addr && !cleared && (flags & RO_CMP_FLAG_IOVA) != 0u) {
            flags &= ~RO_CMP_FLAG_IOVA;
            cleared = 1;
        }
        n = snprintf(out + len, cap - len,
                     "DUMP base_176x144 frame 0: entry %d reg=0x%03X flags=0x%04X value=0x%08X\n",
                     i, (unsigned)offset, (unsigned)flags, (unsigned)value);
        if (n < 0 || (size_t)n >= cap - len)
            return 0;
        len += (size_t)n;
    }
    return 1;
}

/* ---- hevc_176x144 第 0 帧的真实写表：合成 HEVC 的 -dump 文本用 -------------------------------------- */

/* 一条写表：偏移、条目的 flags 与取值，次序同编码探针 -dump -regs 的逐条行。 */
typedef struct RoTestEncRow {
    uint32_t Offset;
    uint32_t Flags;
    uint32_t Value;
} RoTestEncRow;

/* HEVC 合成文本的容量：hevc_176x144 第 0 帧的 1,419 条写表行约 112 KiB。 */
#define RO_TEST_HEVC_TEXT_BYTES 147456u

/* hevc_176x144 第 0 帧的写表，1,419 条，取自编码探针 -dump -regs 的这一帧（编码库把格式
 * 0x101 的每个可写偏移都写出一条，这份数据因此与 driver\video_wtab.h 的
 * RkgVidValidVepu580H265Writable 的 1,419 个偏移逐一对上）。自测按它拼出合成的 -dump 文本，
 * MPP 一侧的作业取同一份条目：这样比出的差异只来自比较口径，不是两边各写一份数据。 */
static const RoTestEncRow k_hevc_frame0[] = {
    { 0x030u, 0x0000u, 0x08007000u }, { 0x034u, 0x0000u, 0x00000080u },
    { 0x038u, 0x0000u, 0x0001C520u }, { 0x03Cu, 0x0000u, 0x00000000u },
    { 0x040u, 0x0000u, 0x00000000u }, { 0x044u, 0x0000u, 0x00000000u },
    { 0x048u, 0x0000u, 0x00000000u }, { 0x04Cu, 0x0000u, 0x00000000u },
    { 0x050u, 0x0000u, 0x00000000u }, { 0x054u, 0x0000u, 0x00000007u },
    { 0x058u, 0x0000u, 0x00000000u }, { 0x05Cu, 0x0000u, 0x00000000u },
    { 0x280u, 0x0001u, 0x20000000u }, { 0x284u, 0x0001u, 0x20006300u },
    { 0x288u, 0x0001u, 0x20006300u }, { 0x28Cu, 0x0001u, 0x20024000u },
    { 0x290u, 0x0001u, 0x20026000u }, { 0x294u, 0x0001u, 0x20024000u },
    { 0x298u, 0x0001u, 0x20026000u }, { 0x29Cu, 0x0001u, 0x2004E000u },
    { 0x2A0u, 0x0001u, 0x2004E000u }, { 0x2A4u, 0x0001u, 0x2004C000u },
    { 0x2A8u, 0x0001u, 0x2004C000u }, { 0x2ACu, 0x0000u, 0x00000000u },
    { 0x2B0u, 0x0001u, 0x2002347Fu }, { 0x2B4u, 0x0001u, 0x2000A000u },
    { 0x2B8u, 0x0001u, 0x2000A000u }, { 0x2BCu, 0x0001u, 0x2000A046u },
    { 0x2C0u, 0x0000u, 0x00000000u }, { 0x2C4u, 0x0000u, 0x00000000u },
    { 0x2C8u, 0x0000u, 0x00000000u }, { 0x2CCu, 0x0000u, 0x00000000u },
    { 0x2D0u, 0x0000u, 0x00000000u }, { 0x2D4u, 0x0000u, 0x00000000u },
    { 0x2D8u, 0x0000u, 0x00000000u }, { 0x2DCu, 0x0000u, 0x00000000u },
    { 0x300u, 0x0000u, 0x00201A15u }, { 0x310u, 0x0000u, 0x00110015u },
    { 0x314u, 0x0000u, 0x00000000u }, { 0x318u, 0x0000u, 0x000000D8u },
    { 0x31Cu, 0x0000u, 0x00000000u }, { 0x320u, 0x0000u, 0x00000000u },
    { 0x324u, 0x0000u, 0x00000000u }, { 0x328u, 0x0000u, 0x00000000u },
    { 0x32Cu, 0x0000u, 0x20000000u }, { 0x330u, 0x0000u, 0x00000000u },
    { 0x334u, 0x0000u, 0x000000B0u }, { 0x338u, 0x0000u, 0x000000B0u },
    { 0x350u, 0x0000u, 0x00000000u }, { 0x354u, 0x0000u, 0x69A00000u },
    { 0x358u, 0x0000u, 0x00000000u }, { 0x360u, 0x0000u, 0x00000000u },
    { 0x364u, 0x0000u, 0x00000000u }, { 0x368u, 0x0000u, 0x00000000u },
    { 0x370u, 0x0000u, 0x00012F22u }, { 0x374u, 0x0000u, 0x00080000u },
    { 0x378u, 0x0000u, 0x000C4006u }, { 0x380u, 0x0000u, 0x00000000u },
    { 0x390u, 0x0000u, 0x00000000u }, { 0x3A0u, 0x0000u, 0x00F836DCu },
    { 0x3A4u, 0x0000u, 0x00000000u }, { 0x3B0u, 0x0000u, 0x00000013u },
    { 0x3B4u, 0x0000u, 0x001C0001u }, { 0x3B8u, 0x0000u, 0x00222D40u },
    { 0x3BCu, 0x0000u, 0x00015C0Du }, { 0x3C0u, 0x0000u, 0x049A0000u },
    { 0x3C4u, 0x0000u, 0x00000000u }, { 0x3C8u, 0x0000u, 0x00000000u },
    { 0x3CCu, 0x0000u, 0x00000000u }, { 0x3D0u, 0x0000u, 0x00000000u },
    { 0x3D4u, 0x0000u, 0x00000000u }, { 0x3D8u, 0x0000u, 0x00000000u },
    { 0x3DCu, 0x0000u, 0x00000000u }, { 0x3F0u, 0x0000u, 0x00000000u },
    { 0x3F4u, 0x0000u, 0x00000000u }, { 0x1000u, 0x0000u, 0x00000000u },
    { 0x1004u, 0x0000u, 0x00000000u }, { 0x1008u, 0x0000u, 0x00000000u },
    { 0x100Cu, 0x0000u, 0x00000000u }, { 0x1010u, 0x0000u, 0x00000000u },
    { 0x1014u, 0x0000u, 0x00000000u }, { 0x1018u, 0x0000u, 0x00000000u },
    { 0x101Cu, 0x0000u, 0x00000000u }, { 0x1020u, 0x0000u, 0x00000000u },
    { 0x1024u, 0x0000u, 0x00000000u }, { 0x1028u, 0x0000u, 0x00000000u },
    { 0x1030u, 0x0000u, 0x1A69A69Au }, { 0x1034u, 0x0000u, 0x1A69A69Au },
    { 0x1038u, 0x0000u, 0x1A69A69Au }, { 0x103Cu, 0x0000u, 0x0000001Au },
    { 0x1040u, 0x0000u, 0x00190000u }, { 0x1044u, 0x0000u, 0x00000000u },
    { 0x1048u, 0x0000u, 0x05050303u }, { 0x104Cu, 0x0000u, 0x0F080808u },
    { 0x1050u, 0x0000u, 0x2319140Fu }, { 0x1054u, 0x0000u, 0x3B3A3938u },
    { 0x1058u, 0x0000u, 0x3F3E3D3Cu }, { 0x105Cu, 0x0000u, 0x03020100u },
    { 0x1060u, 0x0000u, 0x09080705u }, { 0x1070u, 0x0000u, 0x00190F07u },
    { 0x1074u, 0x0000u, 0x000F0904u }, { 0x1080u, 0x0000u, 0x00000000u },
    { 0x1084u, 0x0000u, 0x50800080u }, { 0x1088u, 0x0000u, 0x00330000u },
    { 0x108Cu, 0x0000u, 0xA1000100u }, { 0x1090u, 0x0000u, 0x00660000u },
    { 0x1094u, 0x0000u, 0x42000200u }, { 0x1098u, 0x0000u, 0x00CC0001u },
    { 0x109Cu, 0x0000u, 0x84000400u }, { 0x10A0u, 0x0000u, 0x01980002u },
    { 0x10A4u, 0x0000u, 0x08000800u }, { 0x10A8u, 0x0000u, 0x03300005u },
    { 0x10ACu, 0x0000u, 0x10001000u }, { 0x10B0u, 0x0000u, 0x0660000Au },
    { 0x10B4u, 0x0000u, 0x20002000u }, { 0x10B8u, 0x0000u, 0x0CC00014u },
    { 0x10BCu, 0x0000u, 0x40004000u }, { 0x10C0u, 0x0000u, 0x19800028u },
    { 0x10C4u, 0x0000u, 0x80008000u }, { 0x10C8u, 0x0000u, 0x33000050u },
    { 0x10CCu, 0x0000u, 0x00010000u }, { 0x10D0u, 0x0000u, 0x660000A1u },
    { 0x10D4u, 0x0000u, 0x00020000u }, { 0x10D8u, 0x0000u, 0xCC000142u },
    { 0x10DCu, 0x0000u, 0xFF83FFFFu }, { 0x10E0u, 0x0000u, 0x000001FFu },
    { 0x1700u, 0x0000u, 0x00060002u }, { 0x1704u, 0x0000u, 0x00240010u },
    { 0x1708u, 0x0000u, 0x00060002u }, { 0x170Cu, 0x0000u, 0x00240010u },
    { 0x171Cu, 0x0000u, 0x11121314u }, { 0x1720u, 0x0000u, 0x00161513u },
    { 0x1724u, 0x0000u, 0x11121314u }, { 0x1728u, 0x0000u, 0x00161513u },
    { 0x1730u, 0x0000u, 0x00015480u }, { 0x1760u, 0x0000u, 0x00000304u },
    { 0x1764u, 0x0000u, 0x08014020u }, { 0x1768u, 0x0000u, 0x00080004u },
    { 0x176Cu, 0x0000u, 0x00180018u }, { 0x1770u, 0x0000u, 0x08030000u },
    { 0x1774u, 0x0000u, 0x08008004u }, { 0x1778u, 0x0000u, 0x00000000u },
    { 0x177Cu, 0x0000u, 0x00010000u }, { 0x1800u, 0x0000u, 0x00000183u },
    { 0x1804u, 0x0000u, 0x000001B2u }, { 0x1808u, 0x0000u, 0x000001E7u },
    { 0x180Cu, 0x0000u, 0x00000223u }, { 0x1810u, 0x0000u, 0x00000266u },
    { 0x1814u, 0x0000u, 0x000002B1u }, { 0x1818u, 0x0000u, 0x00000305u },
    { 0x181Cu, 0x0000u, 0x00000364u }, { 0x1820u, 0x0000u, 0x000003CEu },
    { 0x1824u, 0x0000u, 0x00000445u }, { 0x1828u, 0x0000u, 0x000004CBu },
    { 0x182Cu, 0x0000u, 0x00000562u }, { 0x1830u, 0x0000u, 0x0000060Au },
    { 0x1834u, 0x0000u, 0x000006C8u }, { 0x1838u, 0x0000u, 0x0000079Cu },
    { 0x183Cu, 0x0000u, 0x0000088Bu }, { 0x1840u, 0x0000u, 0x00000996u },
    { 0x1844u, 0x0000u, 0x00000AC3u }, { 0x1848u, 0x0000u, 0x00000C14u },
    { 0x184Cu, 0x0000u, 0x00000D8Fu }, { 0x1850u, 0x0000u, 0x00000F38u },
    { 0x1854u, 0x0000u, 0x00001115u }, { 0x1858u, 0x0000u, 0x0000132Du },
    { 0x185Cu, 0x0000u, 0x00001586u }, { 0x1860u, 0x0000u, 0x00001829u },
    { 0x1864u, 0x0000u, 0x00001B1Eu }, { 0x1868u, 0x0000u, 0x00001E70u },
    { 0x186Cu, 0x0000u, 0x0000222Bu }, { 0x1870u, 0x0000u, 0x0000265Au },
    { 0x1874u, 0x0000u, 0x00002B0Cu }, { 0x1878u, 0x0000u, 0x00003052u },
    { 0x187Cu, 0x0000u, 0x0000363Cu }, { 0x1880u, 0x0000u, 0x00003CE1u },
    { 0x1884u, 0x0000u, 0x00004455u }, { 0x1888u, 0x0000u, 0x00004CB4u },
    { 0x188Cu, 0x0000u, 0x00005618u }, { 0x1890u, 0x0000u, 0x000060A3u },
    { 0x1894u, 0x0000u, 0x00006C79u }, { 0x1898u, 0x0000u, 0x000079C2u },
    { 0x189Cu, 0x0000u, 0x000088ABu }, { 0x18A0u, 0x0000u, 0x00009967u },
    { 0x18A4u, 0x0000u, 0x0000AC30u }, { 0x18A8u, 0x0000u, 0x0000C147u },
    { 0x18ACu, 0x0000u, 0x0000D8F2u }, { 0x18B0u, 0x0000u, 0x0000F383u },
    { 0x18B4u, 0x0000u, 0x00011155u }, { 0x18B8u, 0x0000u, 0x000132CEu },
    { 0x18BCu, 0x0000u, 0x00015861u }, { 0x18C0u, 0x0000u, 0x0001828Du },
    { 0x18C4u, 0x0000u, 0x0001B1E4u }, { 0x18C8u, 0x0000u, 0x0001E706u },
    { 0x18CCu, 0x0000u, 0x000222ABu }, { 0x1900u, 0x0000u, 0x00000049u },
    { 0x1904u, 0x0000u, 0x0000005Cu }, { 0x1908u, 0x0000u, 0x00000074u },
    { 0x190Cu, 0x0000u, 0x00000092u }, { 0x1910u, 0x0000u, 0x000000B8u },
    { 0x1914u, 0x0000u, 0x000000E8u }, { 0x1918u, 0x0000u, 0x00000124u },
    { 0x191Cu, 0x0000u, 0x00000170u }, { 0x1920u, 0x0000u, 0x000001CFu },
    { 0x1924u, 0x0000u, 0x00000248u }, { 0x1928u, 0x0000u, 0x000002DFu },
    { 0x192Cu, 0x0000u, 0x0000039Fu }, { 0x1930u, 0x0000u, 0x0000048Fu },
    { 0x1934u, 0x0000u, 0x000005BFu }, { 0x1938u, 0x0000u, 0x0000073Du },
    { 0x193Cu, 0x0000u, 0x0000091Fu }, { 0x1940u, 0x0000u, 0x00000B7Eu },
    { 0x1944u, 0x0000u, 0x00000E7Au }, { 0x1948u, 0x0000u, 0x0000123Du },
    { 0x194Cu, 0x0000u, 0x000016FBu }, { 0x1950u, 0x0000u, 0x00001CF4u },
    { 0x1954u, 0x0000u, 0x0000247Bu }, { 0x1958u, 0x0000u, 0x00002DF6u },
    { 0x195Cu, 0x0000u, 0x000039E9u }, { 0x1960u, 0x0000u, 0x000048F6u },
    { 0x1964u, 0x0000u, 0x00005BEDu }, { 0x1968u, 0x0000u, 0x000073D1u },
    { 0x196Cu, 0x0000u, 0x000091ECu }, { 0x1970u, 0x0000u, 0x0000B7D9u },
    { 0x1974u, 0x0000u, 0x0000E7A2u }, { 0x1978u, 0x0000u, 0x000123D7u },
    { 0x197Cu, 0x0000u, 0x00016FB2u }, { 0x1980u, 0x0000u, 0x0001CF44u },
    { 0x1984u, 0x0000u, 0x000247AEu }, { 0x1988u, 0x0000u, 0x0002DF64u },
    { 0x198Cu, 0x0000u, 0x00039E89u }, { 0x1990u, 0x0000u, 0x00048F5Cu },
    { 0x1994u, 0x0000u, 0x0005BEC8u }, { 0x1998u, 0x0000u, 0x00073D12u },
    { 0x199Cu, 0x0000u, 0x00091EB8u }, { 0x19A0u, 0x0000u, 0x000B7D90u },
    { 0x19A4u, 0x0000u, 0x000E7A23u }, { 0x19A8u, 0x0000u, 0x00123D71u },
    { 0x19ACu, 0x0000u, 0x0016FB20u }, { 0x19B0u, 0x0000u, 0x001CF446u },
    { 0x19B4u, 0x0000u, 0x00247AE1u }, { 0x19B8u, 0x0000u, 0x002DF640u },
    { 0x19BCu, 0x0000u, 0x0039E88Cu }, { 0x19C0u, 0x0000u, 0x0048F5C3u },
    { 0x19C4u, 0x0000u, 0x005BEC81u }, { 0x19C8u, 0x0000u, 0x0073D119u },
    { 0x19CCu, 0x0000u, 0x0091EB85u }, { 0x1B00u, 0x0000u, 0x0E34C2CAu },
    { 0x1B04u, 0x0000u, 0x074083C9u }, { 0x1B08u, 0x0000u, 0x061C824Au },
    { 0x1B0Cu, 0x0000u, 0x0D10C14Bu }, { 0x1B10u, 0x0000u, 0x0E3D0452u },
    { 0x1B14u, 0x0000u, 0x15314353u }, { 0x1B18u, 0x0000u, 0x165544D2u },
    { 0x1B1Cu, 0x0000u, 0x0F6105D1u }, { 0x1B20u, 0x0000u, 0x165D8699u },
    { 0x1B24u, 0x0000u, 0x1D51C55Bu }, { 0x1B28u, 0x0000u, 0x1E75C69Bu },
    { 0x1B2Cu, 0x0000u, 0x178187D9u }, { 0x1B30u, 0x0000u, 0x1E7E0862u },
    { 0x1B34u, 0x0000u, 0x04703742u }, { 0x1B38u, 0x0000u, 0x051030A2u },
    { 0x1B3Cu, 0x0000u, 0x1F1E01A1u }, { 0x1B40u, 0x0000u, 0x0689268Au },
    { 0x1B44u, 0x0000u, 0x1809E58Eu }, { 0x1B48u, 0x0000u, 0x00000000u },
    { 0x1B4Cu, 0x0000u, 0x00000000u }, { 0x1B50u, 0x0000u, 0x00000000u },
    { 0x1B54u, 0x0000u, 0x00000000u }, { 0x1B58u, 0x0000u, 0x00000000u },
    { 0x1B5Cu, 0x0000u, 0x00000000u }, { 0x1B60u, 0x0000u, 0x00000000u },
    { 0x1B64u, 0x0000u, 0x00000000u }, { 0x1B68u, 0x0000u, 0x00000000u },
    { 0x1B6Cu, 0x0000u, 0x00000000u }, { 0x1B70u, 0x0000u, 0x00000000u },
    { 0x1B74u, 0x0000u, 0x00000000u }, { 0x1B78u, 0x0000u, 0x00000000u },
    { 0x1B7Cu, 0x0000u, 0x00000000u }, { 0x1B80u, 0x0000u, 0x00000000u },
    { 0x1B84u, 0x0000u, 0x00000000u }, { 0x1C00u, 0x0000u, 0x00C80040u },
    { 0x1C04u, 0x0000u, 0x10410410u }, { 0x1C08u, 0x0000u, 0x00410410u },
    { 0x1C0Cu, 0x0000u, 0x00000000u }, { 0x1C10u, 0x0000u, 0x00000000u },
    { 0x1C14u, 0x0000u, 0x00000000u }, { 0x1C18u, 0x0000u, 0x00000000u },
    { 0x1C1Cu, 0x0000u, 0x00000000u }, { 0x1C20u, 0x0000u, 0x10410410u },
    { 0x1C24u, 0x0000u, 0x00410410u }, { 0x1C28u, 0x0000u, 0x00000000u },
    { 0x1C2Cu, 0x0000u, 0x00000000u }, { 0x1C30u, 0x0000u, 0x00000000u },
    { 0x1C34u, 0x0000u, 0x00000000u }, { 0x1C38u, 0x0000u, 0x00000000u },
    { 0x1C3Cu, 0x0000u, 0x00004E20u }, { 0x1C40u, 0x0000u, 0x00000000u },
    { 0x1C44u, 0x0000u, 0x00004E20u }, { 0x1C48u, 0x0000u, 0x00000000u },
    { 0x1C4Cu, 0x0000u, 0x00004E20u }, { 0x1C50u, 0x0000u, 0x00000000u },
    { 0x1C54u, 0x0000u, 0x00004E20u }, { 0x1C58u, 0x0000u, 0x00000000u },
    { 0x1C5Cu, 0x0000u, 0x00004E20u }, { 0x1C60u, 0x0000u, 0x00000000u },
    { 0x1C64u, 0x0000u, 0x00004E20u }, { 0x1C68u, 0x0000u, 0x00000000u },
    { 0x1C6Cu, 0x0000u, 0x00004E20u }, { 0x1C70u, 0x0000u, 0x00000000u },
    { 0x1C74u, 0x0000u, 0x00004E20u }, { 0x1C78u, 0x0000u, 0x00000000u },
    { 0x1C7Cu, 0x0000u, 0x00004E20u }, { 0x1C80u, 0x0000u, 0x00000000u },
    { 0x1C84u, 0x0000u, 0x01900040u }, { 0x1C88u, 0x0000u, 0x00000008u },
    { 0x1C8Cu, 0x0000u, 0x00640064u }, { 0x1C90u, 0x0000u, 0x10410410u },
    { 0x1C94u, 0x0000u, 0x00000000u }, { 0x1C98u, 0x0000u, 0x00000000u },
    { 0x1C9Cu, 0x0000u, 0x00000000u }, { 0x1CA0u, 0x0000u, 0x10410410u },
    { 0x1CA4u, 0x0000u, 0x00000000u }, { 0x1CA8u, 0x0000u, 0x00000000u },
    { 0x1CACu, 0x0000u, 0x00000000u }, { 0x1CB0u, 0x0000u, 0x00004E20u },
    { 0x1CB4u, 0x0000u, 0x00000000u }, { 0x1CB8u, 0x0000u, 0x00004E20u },
    { 0x1CBCu, 0x0000u, 0x00000000u }, { 0x1CC0u, 0x0000u, 0x00004E20u },
    { 0x1CC4u, 0x0000u, 0x00000000u }, { 0x1CC8u, 0x0000u, 0x00004E20u },
    { 0x1CCCu, 0x0000u, 0x00000000u }, { 0x1CD0u, 0x0000u, 0x00004E20u },
    { 0x1CD4u, 0x0000u, 0x00000000u }, { 0x2000u, 0x0000u, 0x00000003u },
    { 0x2004u, 0x0000u, 0x00900020u }, { 0x2008u, 0x0000u, 0x0000012Cu },
    { 0x200Cu, 0x0000u, 0x0190001Fu }, { 0x2010u, 0x0000u, 0x0190001Fu },
    { 0x2014u, 0x0000u, 0x0190001Fu }, { 0x2018u, 0x0000u, 0x0190001Fu },
    { 0x201Cu, 0x0000u, 0x00101010u }, { 0x2020u, 0x0000u, 0x00101010u },
    { 0x2024u, 0x0000u, 0x00101010u }, { 0x2028u, 0x0000u, 0x00101010u },
    { 0x202Cu, 0x0000u, 0x00020001u }, { 0x2030u, 0x0000u, 0x00060004u },
    { 0x2034u, 0x0000u, 0x0190001Fu }, { 0x2038u, 0x0000u, 0x0190001Fu },
    { 0x203Cu, 0x0000u, 0x0190001Fu }, { 0x2040u, 0x0000u, 0x0190001Fu },
    { 0x2044u, 0x0000u, 0x100F0E10u }, { 0x2048u, 0x0000u, 0x000F0E0Eu },
    { 0x204Cu, 0x0000u, 0x00100F0Fu }, { 0x2050u, 0x0000u, 0x00101010u },
    { 0x2054u, 0x0000u, 0x00300018u }, { 0x2058u, 0x0000u, 0x00000040u },
    { 0x205Cu, 0x0000u, 0x0190001Fu }, { 0x2060u, 0x0000u, 0x0190001Fu },
    { 0x2064u, 0x0000u, 0x0190001Fu }, { 0x2068u, 0x0000u, 0x0190001Fu },
    { 0x206Cu, 0x0000u, 0x00121314u }, { 0x2070u, 0x0000u, 0x00111213u },
    { 0x2074u, 0x0000u, 0x00111112u }, { 0x2078u, 0x0000u, 0x00101010u },
    { 0x207Cu, 0x0000u, 0x00900020u }, { 0x2080u, 0x0000u, 0x0000012Cu },
    { 0x2084u, 0x0000u, 0x0190001Fu }, { 0x2088u, 0x0000u, 0x0190001Fu },
    { 0x208Cu, 0x0000u, 0x0190001Fu }, { 0x2090u, 0x0000u, 0x0190001Fu },
    { 0x2094u, 0x0000u, 0x00101010u }, { 0x2098u, 0x0000u, 0x00101010u },
    { 0x209Cu, 0x0000u, 0x00101010u }, { 0x20A0u, 0x0000u, 0x00101010u },
    { 0x20A4u, 0x0000u, 0x00020001u }, { 0x20A8u, 0x0000u, 0x00060004u },
    { 0x20ACu, 0x0000u, 0x0190001Fu }, { 0x20B0u, 0x0000u, 0x0190001Fu },
    { 0x20B4u, 0x0000u, 0x0190001Fu }, { 0x20B8u, 0x0000u, 0x0190001Fu },
    { 0x20BCu, 0x0000u, 0x0F0E0E12u }, { 0x20C0u, 0x0000u, 0x000F0E0Eu },
    { 0x20C4u, 0x0000u, 0x00100F0Fu }, { 0x20C8u, 0x0000u, 0x00101010u },
    { 0x20CCu, 0x0000u, 0x00300018u }, { 0x20D0u, 0x0000u, 0x00000040u },
    { 0x20D4u, 0x0000u, 0x0190001Fu }, { 0x20D8u, 0x0000u, 0x0190001Fu },
    { 0x20DCu, 0x0000u, 0x0190001Fu }, { 0x20E0u, 0x0000u, 0x0190001Fu },
    { 0x20E4u, 0x0000u, 0x00121314u }, { 0x20E8u, 0x0000u, 0x00111213u },
    { 0x20ECu, 0x0000u, 0x00111112u }, { 0x20F0u, 0x0000u, 0x00101010u },
    { 0x20F4u, 0x0000u, 0x00900020u }, { 0x20F8u, 0x0000u, 0x0000012Cu },
    { 0x20FCu, 0x0000u, 0x0190001Fu }, { 0x2100u, 0x0000u, 0x0190001Fu },
    { 0x2104u, 0x0000u, 0x0190001Fu }, { 0x2108u, 0x0000u, 0x0190001Fu },
    { 0x210Cu, 0x0000u, 0x00101010u }, { 0x2110u, 0x0000u, 0x00101010u },
    { 0x2114u, 0x0000u, 0x00101010u }, { 0x2118u, 0x0000u, 0x00101010u },
    { 0x211Cu, 0x0000u, 0x00020001u }, { 0x2120u, 0x0000u, 0x00060004u },
    { 0x2124u, 0x0000u, 0x0190001Fu }, { 0x2128u, 0x0000u, 0x0190001Fu },
    { 0x212Cu, 0x0000u, 0x0190001Fu }, { 0x2130u, 0x0000u, 0x0190001Fu },
    { 0x2134u, 0x0000u, 0x10101010u }, { 0x2138u, 0x0000u, 0x00101010u },
    { 0x213Cu, 0x0000u, 0x00101010u }, { 0x2140u, 0x0000u, 0x00101010u },
    { 0x2144u, 0x0000u, 0x00300018u }, { 0x2148u, 0x0000u, 0x00000040u },
    { 0x214Cu, 0x0000u, 0x0190001Fu }, { 0x2150u, 0x0000u, 0x0190001Fu },
    { 0x2154u, 0x0000u, 0x0190001Fu }, { 0x2158u, 0x0000u, 0x0190001Fu },
    { 0x215Cu, 0x0000u, 0x00121314u }, { 0x2160u, 0x0000u, 0x00111213u },
    { 0x2164u, 0x0000u, 0x00111112u }, { 0x2168u, 0x0000u, 0x00101010u },
    { 0x216Cu, 0x0000u, 0x00900020u }, { 0x2170u, 0x0000u, 0x0000012Cu },
    { 0x2174u, 0x0000u, 0x0190001Fu }, { 0x2178u, 0x0000u, 0x0190001Fu },
    { 0x217Cu, 0x0000u, 0x0190001Fu }, { 0x2180u, 0x0000u, 0x0190001Fu },
    { 0x2184u, 0x0000u, 0x00101010u }, { 0x2188u, 0x0000u, 0x00101010u },
    { 0x218Cu, 0x0000u, 0x00101010u }, { 0x2190u, 0x0000u, 0x00101010u },
    { 0x2194u, 0x0000u, 0x00020001u }, { 0x2198u, 0x0000u, 0x00060004u },
    { 0x219Cu, 0x0000u, 0x0190001Fu }, { 0x21A0u, 0x0000u, 0x0190001Fu },
    { 0x21A4u, 0x0000u, 0x0190001Fu }, { 0x21A8u, 0x0000u, 0x0190001Fu },
    { 0x21ACu, 0x0000u, 0x10101010u }, { 0x21B0u, 0x0000u, 0x00101010u },
    { 0x21B4u, 0x0000u, 0x00101010u }, { 0x21B8u, 0x0000u, 0x00101010u },
    { 0x21BCu, 0x0000u, 0x006000A0u }, { 0x21C0u, 0x0000u, 0xB410001Eu },
    { 0x21C4u, 0x0000u, 0x006000A0u }, { 0x21C8u, 0x0000u, 0x3210001Eu },
    { 0x21CCu, 0x0000u, 0x00061616u }, { 0x21D0u, 0x0000u, 0x00200040u },
    { 0x21D4u, 0x0000u, 0x00400024u }, { 0x21D8u, 0x0000u, 0xA0040009u },
    { 0x21DCu, 0x0000u, 0x001E001Fu }, { 0x21E0u, 0x0000u, 0xA0040009u },
    { 0x21E4u, 0x0000u, 0x001E001Fu }, { 0x2200u, 0x0000u, 0x10001000u },
    { 0x2204u, 0x0000u, 0x10001000u }, { 0x2208u, 0x0000u, 0x0E390F0Fu },
    { 0x220Cu, 0x0000u, 0x0AAB0C31u }, { 0x2210u, 0x0000u, 0x10001000u },
    { 0x2214u, 0x0000u, 0x10001000u }, { 0x2218u, 0x0000u, 0x0D790F0Fu },
    { 0x221Cu, 0x0000u, 0x0A3D0BA3u }, { 0x2220u, 0x0000u, 0x10001000u },
    { 0x2224u, 0x0000u, 0x0E390F0Fu }, { 0x2228u, 0x0000u, 0x0BA30CCDu },
    { 0x222Cu, 0x0000u, 0x08D40A3Du }, { 0x2230u, 0x0000u, 0x10001000u },
    { 0x2234u, 0x0000u, 0x0C310E39u }, { 0x2238u, 0x0000u, 0x097B0AABu },
    { 0x223Cu, 0x0000u, 0x071C0842u }, { 0x2240u, 0x0000u, 0x0F0F0F0Fu },
    { 0x2244u, 0x0000u, 0x0AAB0CCDu }, { 0x2248u, 0x0000u, 0x07500889u },
    { 0x224Cu, 0x0000u, 0x0572063Eu }, { 0x2250u, 0x0000u, 0x0D790E39u },
    { 0x2254u, 0x0000u, 0x097B0BA3u }, { 0x2258u, 0x0000u, 0x05D10750u },
    { 0x225Cu, 0x0000u, 0x03F004BEu }, { 0x2260u, 0x0000u, 0x0BA30C31u },
    { 0x2264u, 0x0000u, 0x08420A3Du }, { 0x2268u, 0x0000u, 0x04BE063Eu },
    { 0x226Cu, 0x0000u, 0x02E903A8u }, { 0x2270u, 0x0000u, 0x0A3D0AABu },
    { 0x2274u, 0x0000u, 0x071C08D4u }, { 0x2278u, 0x0000u, 0x03F00572u },
    { 0x227Cu, 0x0000u, 0x023A02E9u }, { 0x2280u, 0x0000u, 0x10001000u },
    { 0x2284u, 0x0000u, 0x10001000u }, { 0x2288u, 0x0000u, 0x0E390F0Fu },
    { 0x228Cu, 0x0000u, 0x0AAB0C31u }, { 0x2290u, 0x0000u, 0x10001000u },
    { 0x2294u, 0x0000u, 0x10001000u }, { 0x2298u, 0x0000u, 0x0D790F0Fu },
    { 0x229Cu, 0x0000u, 0x0A3D0BA3u }, { 0x22A0u, 0x0000u, 0x10001000u },
    { 0x22A4u, 0x0000u, 0x0E390F0Fu }, { 0x22A8u, 0x0000u, 0x0BA30CCDu },
    { 0x22ACu, 0x0000u, 0x08D40A3Du }, { 0x22B0u, 0x0000u, 0x10001000u },
    { 0x22B4u, 0x0000u, 0x0C310E39u }, { 0x22B8u, 0x0000u, 0x097B0AABu },
    { 0x22BCu, 0x0000u, 0x071C0842u }, { 0x22C0u, 0x0000u, 0x0F0F0F0Fu },
    { 0x22C4u, 0x0000u, 0x0AAB0CCDu }, { 0x22C8u, 0x0000u, 0x07500889u },
    { 0x22CCu, 0x0000u, 0x0572063Eu }, { 0x22D0u, 0x0000u, 0x0D790E39u },
    { 0x22D4u, 0x0000u, 0x097B0BA3u }, { 0x22D8u, 0x0000u, 0x05D10750u },
    { 0x22DCu, 0x0000u, 0x03F004BEu }, { 0x22E0u, 0x0000u, 0x0BA30C31u },
    { 0x22E4u, 0x0000u, 0x08420A3Du }, { 0x22E8u, 0x0000u, 0x04BE063Eu },
    { 0x22ECu, 0x0000u, 0x02E903A8u }, { 0x22F0u, 0x0000u, 0x0A3D0AABu },
    { 0x22F4u, 0x0000u, 0x071C08D4u }, { 0x22F8u, 0x0000u, 0x03F00572u },
    { 0x22FCu, 0x0000u, 0x023A02E9u }, { 0x2300u, 0x0000u, 0x10001000u },
    { 0x2304u, 0x0000u, 0x10001000u }, { 0x2308u, 0x0000u, 0x0E390F0Fu },
    { 0x230Cu, 0x0000u, 0x0AAB0C31u }, { 0x2310u, 0x0000u, 0x10001000u },
    { 0x2314u, 0x0000u, 0x10001000u }, { 0x2318u, 0x0000u, 0x0D790F0Fu },
    { 0x231Cu, 0x0000u, 0x0A3D0BA3u }, { 0x2320u, 0x0000u, 0x10001000u },
    { 0x2324u, 0x0000u, 0x0E390F0Fu }, { 0x2328u, 0x0000u, 0x0BA30CCDu },
    { 0x232Cu, 0x0000u, 0x08D40A3Du }, { 0x2330u, 0x0000u, 0x10001000u },
    { 0x2334u, 0x0000u, 0x0C310E39u }, { 0x2338u, 0x0000u, 0x097B0AABu },
    { 0x233Cu, 0x0000u, 0x071C0842u }, { 0x2340u, 0x0000u, 0x0F0F0F0Fu },
    { 0x2344u, 0x0000u, 0x0AAB0CCDu }, { 0x2348u, 0x0000u, 0x07500889u },
    { 0x234Cu, 0x0000u, 0x0572063Eu }, { 0x2350u, 0x0000u, 0x0D790E39u },
    { 0x2354u, 0x0000u, 0x097B0BA3u }, { 0x2358u, 0x0000u, 0x05D10750u },
    { 0x235Cu, 0x0000u, 0x03F004BEu }, { 0x2360u, 0x0000u, 0x0BA30C31u },
    { 0x2364u, 0x0000u, 0x08420A3Du }, { 0x2368u, 0x0000u, 0x04BE063Eu },
    { 0x236Cu, 0x0000u, 0x02E903A8u }, { 0x2370u, 0x0000u, 0x0A3D0AABu },
    { 0x2374u, 0x0000u, 0x071C08D4u }, { 0x2378u, 0x0000u, 0x03F00572u },
    { 0x237Cu, 0x0000u, 0x023A02E9u }, { 0x2380u, 0x0000u, 0x10001000u },
    { 0x2384u, 0x0000u, 0x10001000u }, { 0x2388u, 0x0000u, 0x0E390F0Fu },
    { 0x238Cu, 0x0000u, 0x0AAB0CCDu }, { 0x2390u, 0x0000u, 0x10001000u },
    { 0x2394u, 0x0000u, 0x0F0F1000u }, { 0x2398u, 0x0000u, 0x0CCD0E39u },
    { 0x239Cu, 0x0000u, 0x0A3D0AABu }, { 0x23A0u, 0x0000u, 0x10001000u },
    { 0x23A4u, 0x0000u, 0x0E390F0Fu }, { 0x23A8u, 0x0000u, 0x0AAB0CCDu },
    { 0x23ACu, 0x0000u, 0x09250A3Du }, { 0x23B0u, 0x0000u, 0x0F0F1000u },
    { 0x23B4u, 0x0000u, 0x0CCD0E39u }, { 0x23B8u, 0x0000u, 0x0A3D0AABu },
    { 0x23BCu, 0x0000u, 0x07C20925u }, { 0x23C0u, 0x0000u, 0x0E390F0Fu },
    { 0x23C4u, 0x0000u, 0x0AAB0CCDu }, { 0x23C8u, 0x0000u, 0x09250A3Du },
    { 0x23CCu, 0x0000u, 0x063E07C2u }, { 0x23D0u, 0x0000u, 0x0CCD0E39u },
    { 0x23D4u, 0x0000u, 0x0A3D0AABu }, { 0x23D8u, 0x0000u, 0x07C20925u },
    { 0x23DCu, 0x0000u, 0x04BE063Eu }, { 0x23E0u, 0x0000u, 0x0AAB0CCDu },
    { 0x23E4u, 0x0000u, 0x09250A3Du }, { 0x23E8u, 0x0000u, 0x063E07C2u },
    { 0x23ECu, 0x0000u, 0x039B04BEu }, { 0x23F0u, 0x0000u, 0x0A3D0AABu },
    { 0x23F4u, 0x0000u, 0x07C20925u }, { 0x23F8u, 0x0000u, 0x04BE063Eu },
    { 0x23FCu, 0x0000u, 0x02D0039Bu }, { 0x2400u, 0x0000u, 0x10001000u },
    { 0x2404u, 0x0000u, 0x10001000u }, { 0x2408u, 0x0000u, 0x0E390F0Fu },
    { 0x240Cu, 0x0000u, 0x0AAB0CCDu }, { 0x2410u, 0x0000u, 0x10001000u },
    { 0x2414u, 0x0000u, 0x0F0F1000u }, { 0x2418u, 0x0000u, 0x0CCD0E39u },
    { 0x241Cu, 0x0000u, 0x0A3D0AABu }, { 0x2420u, 0x0000u, 0x10001000u },
    { 0x2424u, 0x0000u, 0x0E390F0Fu }, { 0x2428u, 0x0000u, 0x0AAB0CCDu },
    { 0x242Cu, 0x0000u, 0x09250A3Du }, { 0x2430u, 0x0000u, 0x0F0F1000u },
    { 0x2434u, 0x0000u, 0x0CCD0E39u }, { 0x2438u, 0x0000u, 0x0A3D0AABu },
    { 0x243Cu, 0x0000u, 0x07C20925u }, { 0x2440u, 0x0000u, 0x0E390F0Fu },
    { 0x2444u, 0x0000u, 0x0AAB0CCDu }, { 0x2448u, 0x0000u, 0x09250A3Du },
    { 0x244Cu, 0x0000u, 0x063E07C2u }, { 0x2450u, 0x0000u, 0x0CCD0E39u },
    { 0x2454u, 0x0000u, 0x0A3D0AABu }, { 0x2458u, 0x0000u, 0x07C20925u },
    { 0x245Cu, 0x0000u, 0x04BE063Eu }, { 0x2460u, 0x0000u, 0x0AAB0CCDu },
    { 0x2464u, 0x0000u, 0x09250A3Du }, { 0x2468u, 0x0000u, 0x063E07C2u },
    { 0x246Cu, 0x0000u, 0x039B04BEu }, { 0x2470u, 0x0000u, 0x0A3D0AABu },
    { 0x2474u, 0x0000u, 0x07C20925u }, { 0x2478u, 0x0000u, 0x04BE063Eu },
    { 0x247Cu, 0x0000u, 0x02D0039Bu }, { 0x2480u, 0x0000u, 0x10001000u },
    { 0x2484u, 0x0000u, 0x10001000u }, { 0x2488u, 0x0000u, 0x0E390F0Fu },
    { 0x248Cu, 0x0000u, 0x0AAB0CCDu }, { 0x2490u, 0x0000u, 0x10001000u },
    { 0x2494u, 0x0000u, 0x0F0F1000u }, { 0x2498u, 0x0000u, 0x0CCD0E39u },
    { 0x249Cu, 0x0000u, 0x0A3D0AABu }, { 0x24A0u, 0x0000u, 0x10001000u },
    { 0x24A4u, 0x0000u, 0x0E390F0Fu }, { 0x24A8u, 0x0000u, 0x0AAB0CCDu },
    { 0x24ACu, 0x0000u, 0x09250A3Du }, { 0x24B0u, 0x0000u, 0x0F0F1000u },
    { 0x24B4u, 0x0000u, 0x0CCD0E39u }, { 0x24B8u, 0x0000u, 0x0A3D0AABu },
    { 0x24BCu, 0x0000u, 0x07C20925u }, { 0x24C0u, 0x0000u, 0x0E390F0Fu },
    { 0x24C4u, 0x0000u, 0x0AAB0CCDu }, { 0x24C8u, 0x0000u, 0x09250A3Du },
    { 0x24CCu, 0x0000u, 0x063E07C2u }, { 0x24D0u, 0x0000u, 0x0CCD0E39u },
    { 0x24D4u, 0x0000u, 0x0A3D0AABu }, { 0x24D8u, 0x0000u, 0x07C20925u },
    { 0x24DCu, 0x0000u, 0x04BE063Eu }, { 0x24E0u, 0x0000u, 0x0AAB0CCDu },
    { 0x24E4u, 0x0000u, 0x09250A3Du }, { 0x24E8u, 0x0000u, 0x063E07C2u },
    { 0x24ECu, 0x0000u, 0x039B04BEu }, { 0x24F0u, 0x0000u, 0x0A3D0AABu },
    { 0x24F4u, 0x0000u, 0x07C20925u }, { 0x24F8u, 0x0000u, 0x04BE063Eu },
    { 0x24FCu, 0x0000u, 0x02D0039Bu }, { 0x2500u, 0x0000u, 0x10001000u },
    { 0x2504u, 0x0000u, 0x10001000u }, { 0x2508u, 0x0000u, 0x10001000u },
    { 0x250Cu, 0x0000u, 0x10101010u }, { 0x2510u, 0x0000u, 0x0E390F0Fu },
    { 0x2514u, 0x0000u, 0x0AAB0C31u }, { 0x2518u, 0x0000u, 0x10001000u },
    { 0x251Cu, 0x0000u, 0x18151211u }, { 0x2520u, 0x0000u, 0x10001000u },
    { 0x2524u, 0x0000u, 0x10001000u }, { 0x2528u, 0x0000u, 0x0E390F0Fu },
    { 0x252Cu, 0x0000u, 0x10101010u }, { 0x2530u, 0x0000u, 0x0D790F0Fu },
    { 0x2534u, 0x0000u, 0x0A3D0BA3u }, { 0x2538u, 0x0000u, 0x0AAB0C31u },
    { 0x253Cu, 0x0000u, 0x19161311u }, { 0x2540u, 0x0000u, 0x10001000u },
    { 0x2544u, 0x0000u, 0x0E390F0Fu }, { 0x2548u, 0x0000u, 0x10001000u },
    { 0x254Cu, 0x0000u, 0x12111010u }, { 0x2550u, 0x0000u, 0x0BA30CCDu },
    { 0x2554u, 0x0000u, 0x08D40A3Du }, { 0x2558u, 0x0000u, 0x10001000u },
    { 0x255Cu, 0x0000u, 0x1D191614u }, { 0x2560u, 0x0000u, 0x10001000u },
    { 0x2564u, 0x0000u, 0x0C310E39u }, { 0x2568u, 0x0000u, 0x0D790F0Fu },
    { 0x256Cu, 0x0000u, 0x15121010u }, { 0x2570u, 0x0000u, 0x097B0AABu },
    { 0x2574u, 0x0000u, 0x071C0842u }, { 0x2578u, 0x0000u, 0x0A3D0BA3u },
    { 0x257Cu, 0x0000u, 0x241F1B18u }, { 0x2580u, 0x0000u, 0x0F0F0F0Fu },
    { 0x2584u, 0x0000u, 0x0AAB0CCDu }, { 0x2588u, 0x0000u, 0x10001000u },
    { 0x258Cu, 0x0000u, 0x18141111u }, { 0x2590u, 0x0000u, 0x07500889u },
    { 0x2594u, 0x0000u, 0x0572063Eu }, { 0x2598u, 0x0000u, 0x0E390F0Fu },
    { 0x259Cu, 0x0000u, 0x2F29231Eu }, { 0x25A0u, 0x0000u, 0x0D790E39u },
    { 0x25A4u, 0x0000u, 0x097B0BA3u }, { 0x25A8u, 0x0000u, 0x0BA30CCDu },
    { 0x25ACu, 0x0000u, 0x1B161312u }, { 0x25B0u, 0x0000u, 0x05D10750u },
    { 0x25B4u, 0x0000u, 0x03F004BEu }, { 0x25B8u, 0x0000u, 0x08D40A3Du },
    { 0x25BCu, 0x0000u, 0x41362C23u }, { 0x25C0u, 0x0000u, 0x0BA30C31u },
    { 0x25C4u, 0x0000u, 0x08420A3Du }, { 0x25C8u, 0x0000u, 0x10001000u },
    { 0x25CCu, 0x0000u, 0x1F191615u }, { 0x25D0u, 0x0000u, 0x04BE063Eu },
    { 0x25D4u, 0x0000u, 0x02E903A8u }, { 0x25D8u, 0x0000u, 0x0C310E39u },
    { 0x25DCu, 0x0000u, 0x58463629u }, { 0x25E0u, 0x0000u, 0x0A3D0AABu },
    { 0x25E4u, 0x0000u, 0x071C08D4u }, { 0x25E8u, 0x0000u, 0x097B0AABu },
    { 0x25ECu, 0x0000u, 0x241D1918u }, { 0x25F0u, 0x0000u, 0x03F00572u },
    { 0x25F4u, 0x0000u, 0x023A02E9u }, { 0x25F8u, 0x0000u, 0x071C0842u },
    { 0x25FCu, 0x0000u, 0x7358412Fu }, { 0x2600u, 0x0000u, 0x10001000u },
    { 0x2604u, 0x0000u, 0x10001000u }, { 0x2608u, 0x0000u, 0x0F0F0F0Fu },
    { 0x260Cu, 0x0000u, 0x10101010u }, { 0x2610u, 0x0000u, 0x0E390F0Fu },
    { 0x2614u, 0x0000u, 0x0AAB0C31u }, { 0x2618u, 0x0000u, 0x0AAB0CCDu },
    { 0x261Cu, 0x0000u, 0x18151211u }, { 0x2620u, 0x0000u, 0x10001000u },
    { 0x2624u, 0x0000u, 0x10001000u }, { 0x2628u, 0x0000u, 0x07500889u },
    { 0x262Cu, 0x0000u, 0x10101010u }, { 0x2630u, 0x0000u, 0x0D790F0Fu },
    { 0x2634u, 0x0000u, 0x0A3D0BA3u }, { 0x2638u, 0x0000u, 0x0572063Eu },
    { 0x263Cu, 0x0000u, 0x19161311u }, { 0x2640u, 0x0000u, 0x10001000u },
    { 0x2644u, 0x0000u, 0x0E390F0Fu }, { 0x2648u, 0x0000u, 0x0D790E39u },
    { 0x264Cu, 0x0000u, 0x12111010u }, { 0x2650u, 0x0000u, 0x0BA30CCDu },
    { 0x2654u, 0x0000u, 0x08D40A3Du }, { 0x2658u, 0x0000u, 0x097B0BA3u },
    { 0x265Cu, 0x0000u, 0x1D191614u }, { 0x2660u, 0x0000u, 0x10001000u },
    { 0x2664u, 0x0000u, 0x0C310E39u }, { 0x2668u, 0x0000u, 0x05D10750u },
    { 0x266Cu, 0x0000u, 0x15121010u }, { 0x2670u, 0x0000u, 0x097B0AABu },
    { 0x2674u, 0x0000u, 0x071C0842u }, { 0x2678u, 0x0000u, 0x03F004BEu },
    { 0x267Cu, 0x0000u, 0x241F1B18u }, { 0x2680u, 0x0000u, 0x0F0F0F0Fu },
    { 0x2684u, 0x0000u, 0x0AAB0CCDu }, { 0x2688u, 0x0000u, 0x0BA30C31u },
    { 0x268Cu, 0x0000u, 0x18141111u }, { 0x2690u, 0x0000u, 0x07500889u },
    { 0x2694u, 0x0000u, 0x0572063Eu }, { 0x2698u, 0x0000u, 0x08420A3Du },
    { 0x269Cu, 0x0000u, 0x2F29231Eu }, { 0x26A0u, 0x0000u, 0x0D790E39u },
    { 0x26A4u, 0x0000u, 0x097B0BA3u }, { 0x26A8u, 0x0000u, 0x04BE063Eu },
    { 0x26ACu, 0x0000u, 0x1B161312u }, { 0x26B0u, 0x0000u, 0x05D10750u },
    { 0x26B4u, 0x0000u, 0x03F004BEu }, { 0x26B8u, 0x0000u, 0x02E903A8u },
    { 0x26BCu, 0x0000u, 0x41362C23u }, { 0x26C0u, 0x0000u, 0x0BA30C31u },
    { 0x26C4u, 0x0000u, 0x08420A3Du }, { 0x26C8u, 0x0000u, 0x0A3D0AABu },
    { 0x26CCu, 0x0000u, 0x1F191615u }, { 0x26D0u, 0x0000u, 0x04BE063Eu },
    { 0x26D4u, 0x0000u, 0x02E903A8u }, { 0x26D8u, 0x0000u, 0x071C08D4u },
    { 0x26DCu, 0x0000u, 0x58463629u }, { 0x26E0u, 0x0000u, 0x0A3D0AABu },
    { 0x26E4u, 0x0000u, 0x071C08D4u }, { 0x26E8u, 0x0000u, 0x03F00572u },
    { 0x26ECu, 0x0000u, 0x241D1918u }, { 0x26F0u, 0x0000u, 0x03F00572u },
    { 0x26F4u, 0x0000u, 0x023A02E9u }, { 0x26F8u, 0x0000u, 0x023A02E9u },
    { 0x26FCu, 0x0000u, 0x7358412Fu }, { 0x2700u, 0x0000u, 0x10001000u },
    { 0x2704u, 0x0000u, 0x10001000u }, { 0x2708u, 0x0000u, 0x10001000u },
    { 0x270Cu, 0x0000u, 0x10101010u }, { 0x2710u, 0x0000u, 0x0E390F0Fu },
    { 0x2714u, 0x0000u, 0x0AAB0C31u }, { 0x2718u, 0x0000u, 0x10001000u },
    { 0x271Cu, 0x0000u, 0x18151211u }, { 0x2720u, 0x0000u, 0x10001000u },
    { 0x2724u, 0x0000u, 0x10001000u }, { 0x2728u, 0x0000u, 0x0E390F0Fu },
    { 0x272Cu, 0x0000u, 0x10101010u }, { 0x2730u, 0x0000u, 0x0D790F0Fu },
    { 0x2734u, 0x0000u, 0x0A3D0BA3u }, { 0x2738u, 0x0000u, 0x0AAB0CCDu },
    { 0x273Cu, 0x0000u, 0x19161311u }, { 0x2740u, 0x0000u, 0x10001000u },
    { 0x2744u, 0x0000u, 0x0E390F0Fu }, { 0x2748u, 0x0000u, 0x10001000u },
    { 0x274Cu, 0x0000u, 0x12111010u }, { 0x2750u, 0x0000u, 0x0BA30CCDu },
    { 0x2754u, 0x0000u, 0x08D40A3Du }, { 0x2758u, 0x0000u, 0x0F0F1000u },
    { 0x275Cu, 0x0000u, 0x1D191614u }, { 0x2760u, 0x0000u, 0x10001000u },
    { 0x2764u, 0x0000u, 0x0C310E39u }, { 0x2768u, 0x0000u, 0x0CCD0E39u },
    { 0x276Cu, 0x0000u, 0x15121010u }, { 0x2770u, 0x0000u, 0x097B0AABu },
    { 0x2774u, 0x0000u, 0x071C0842u }, { 0x2778u, 0x0000u, 0x0A3D0AABu },
    { 0x277Cu, 0x0000u, 0x241F1B18u }, { 0x2780u, 0x0000u, 0x0F0F0F0Fu },
    { 0x2784u, 0x0000u, 0x0AAB0CCDu }, { 0x2788u, 0x0000u, 0x10001000u },
    { 0x278Cu, 0x0000u, 0x18141111u }, { 0x2790u, 0x0000u, 0x07500889u },
    { 0x2794u, 0x0000u, 0x0572063Eu }, { 0x2798u, 0x0000u, 0x0E390F0Fu },
    { 0x279Cu, 0x0000u, 0x2F29231Eu }, { 0x27A0u, 0x0000u, 0x0D790E39u },
    { 0x27A4u, 0x0000u, 0x097B0BA3u }, { 0x27A8u, 0x0000u, 0x0AAB0CCDu },
    { 0x27ACu, 0x0000u, 0x1B161312u }, { 0x27B0u, 0x0000u, 0x05D10750u },
    { 0x27B4u, 0x0000u, 0x03F004BEu }, { 0x27B8u, 0x0000u, 0x09250A3Du },
    { 0x27BCu, 0x0000u, 0x41362C23u }, { 0x27C0u, 0x0000u, 0x0BA30C31u },
    { 0x27C4u, 0x0000u, 0x08420A3Du }, { 0x27C8u, 0x0000u, 0x0F0F1000u },
    { 0x27CCu, 0x0000u, 0x1F191615u }, { 0x27D0u, 0x0000u, 0x04BE063Eu },
    { 0x27D4u, 0x0000u, 0x02E903A8u }, { 0x27D8u, 0x0000u, 0x0CCD0E39u },
    { 0x27DCu, 0x0000u, 0x58463629u }, { 0x27E0u, 0x0000u, 0x0A3D0AABu },
    { 0x27E4u, 0x0000u, 0x071C08D4u }, { 0x27E8u, 0x0000u, 0x0A3D0AABu },
    { 0x27ECu, 0x0000u, 0x241D1918u }, { 0x27F0u, 0x0000u, 0x03F00572u },
    { 0x27F4u, 0x0000u, 0x023A02E9u }, { 0x27F8u, 0x0000u, 0x07C20925u },
    { 0x27FCu, 0x0000u, 0x7358412Fu }, { 0x2800u, 0x0000u, 0x10001000u },
    { 0x2804u, 0x0000u, 0x10001000u }, { 0x2808u, 0x0000u, 0x0E390F0Fu },
    { 0x280Cu, 0x0000u, 0x10101010u }, { 0x2810u, 0x0000u, 0x0E390F0Fu },
    { 0x2814u, 0x0000u, 0x0AAB0CCDu }, { 0x2818u, 0x0000u, 0x0AAB0CCDu },
    { 0x281Cu, 0x0000u, 0x18141211u }, { 0x2820u, 0x0000u, 0x10001000u },
    { 0x2824u, 0x0000u, 0x0F0F1000u }, { 0x2828u, 0x0000u, 0x09250A3Du },
    { 0x282Cu, 0x0000u, 0x11101010u }, { 0x2830u, 0x0000u, 0x0CCD0E39u },
    { 0x2834u, 0x0000u, 0x0A3D0AABu }, { 0x2838u, 0x0000u, 0x063E07C2u },
    { 0x283Cu, 0x0000u, 0x19181412u }, { 0x2840u, 0x0000u, 0x10001000u },
    { 0x2844u, 0x0000u, 0x0E390F0Fu }, { 0x2848u, 0x0000u, 0x0CCD0E39u },
    { 0x284Cu, 0x0000u, 0x12111010u }, { 0x2850u, 0x0000u, 0x0AAB0CCDu },
    { 0x2854u, 0x0000u, 0x09250A3Du }, { 0x2858u, 0x0000u, 0x0A3D0AABu },
    { 0x285Cu, 0x0000u, 0x1C191814u }, { 0x2860u, 0x0000u, 0x0F0F1000u },
    { 0x2864u, 0x0000u, 0x0CCD0E39u }, { 0x2868u, 0x0000u, 0x07C20925u },
    { 0x286Cu, 0x0000u, 0x14121110u }, { 0x2870u, 0x0000u, 0x0A3D0AABu },
    { 0x2874u, 0x0000u, 0x07C20925u }, { 0x2878u, 0x0000u, 0x04BE063Eu },
    { 0x287Cu, 0x0000u, 0x211C1918u }, { 0x2880u, 0x0000u, 0x0E390F0Fu },
    { 0x2884u, 0x0000u, 0x0AAB0CCDu }, { 0x2888u, 0x0000u, 0x0AAB0CCDu },
    { 0x288Cu, 0x0000u, 0x18141211u }, { 0x2890u, 0x0000u, 0x09250A3Du },
    { 0x2894u, 0x0000u, 0x063E07C2u }, { 0x2898u, 0x0000u, 0x09250A3Du },
    { 0x289Cu, 0x0000u, 0x29211C19u }, { 0x28A0u, 0x0000u, 0x0CCD0E39u },
    { 0x28A4u, 0x0000u, 0x0A3D0AABu }, { 0x28A8u, 0x0000u, 0x063E07C2u },
    { 0x28ACu, 0x0000u, 0x19181412u }, { 0x28B0u, 0x0000u, 0x07C20925u },
    { 0x28B4u, 0x0000u, 0x04BE063Eu }, { 0x28B8u, 0x0000u, 0x039B04BEu },
    { 0x28BCu, 0x0000u, 0x3629211Cu }, { 0x28C0u, 0x0000u, 0x0AAB0CCDu },
    { 0x28C4u, 0x0000u, 0x09250A3Du }, { 0x28C8u, 0x0000u, 0x0A3D0AABu },
    { 0x28CCu, 0x0000u, 0x1C191814u }, { 0x28D0u, 0x0000u, 0x063E07C2u },
    { 0x28D4u, 0x0000u, 0x039B04BEu }, { 0x28D8u, 0x0000u, 0x07C20925u },
    { 0x28DCu, 0x0000u, 0x47362921u }, { 0x28E0u, 0x0000u, 0x0A3D0AABu },
    { 0x28E4u, 0x0000u, 0x07C20925u }, { 0x28E8u, 0x0000u, 0x04BE063Eu },
    { 0x28ECu, 0x0000u, 0x211C1918u }, { 0x28F0u, 0x0000u, 0x04BE063Eu },
    { 0x28F4u, 0x0000u, 0x02D0039Bu }, { 0x28F8u, 0x0000u, 0x02D0039Bu },
    { 0x28FCu, 0x0000u, 0x5B473629u }, { 0x2900u, 0x0000u, 0x10001000u },
    { 0x2904u, 0x0000u, 0x10001000u }, { 0x2908u, 0x0000u, 0x10101010u },
    { 0x290Cu, 0x0000u, 0x10101010u }, { 0x2910u, 0x0000u, 0x0E390F0Fu },
    { 0x2914u, 0x0000u, 0x0AAB0CCDu }, { 0x2918u, 0x0000u, 0x10101010u },
    { 0x291Cu, 0x0000u, 0x18141211u }, { 0x2920u, 0x0000u, 0x10001000u },
    { 0x2924u, 0x0000u, 0x0F0F1000u }, { 0x2928u, 0x0000u, 0x12111211u },
    { 0x292Cu, 0x0000u, 0x11101010u }, { 0x2930u, 0x0000u, 0x0CCD0E39u },
    { 0x2934u, 0x0000u, 0x0A3D0AABu }, { 0x2938u, 0x0000u, 0x18141815u },
    { 0x293Cu, 0x0000u, 0x19181412u }, { 0x2940u, 0x0000u, 0x10001000u },
    { 0x2944u, 0x0000u, 0x0E390F0Fu }, { 0x2948u, 0x0000u, 0x10101010u },
    { 0x294Cu, 0x0000u, 0x12111010u }, { 0x2950u, 0x0000u, 0x0AAB0CCDu },
    { 0x2954u, 0x0000u, 0x09250A3Du }, { 0x2958u, 0x0000u, 0x11101010u },
    { 0x295Cu, 0x0000u, 0x1C191814u }, { 0x2960u, 0x0000u, 0x0F0F1000u },
    { 0x2964u, 0x0000u, 0x0CCD0E39u }, { 0x2968u, 0x0000u, 0x14121311u },
    { 0x296Cu, 0x0000u, 0x14121110u }, { 0x2970u, 0x0000u, 0x0A3D0AABu },
    { 0x2974u, 0x0000u, 0x07C20925u }, { 0x2978u, 0x0000u, 0x19181916u },
    { 0x297Cu, 0x0000u, 0x211C1918u }, { 0x2980u, 0x0000u, 0x0E390F0Fu },
    { 0x2984u, 0x0000u, 0x0AAB0CCDu }, { 0x2988u, 0x0000u, 0x10101010u },
    { 0x298Cu, 0x0000u, 0x18141211u }, { 0x2990u, 0x0000u, 0x09250A3Du },
    { 0x2994u, 0x0000u, 0x063E07C2u }, { 0x2998u, 0x0000u, 0x12111211u },
    { 0x299Cu, 0x0000u, 0x29211C19u }, { 0x29A0u, 0x0000u, 0x0CCD0E39u },
    { 0x29A4u, 0x0000u, 0x0A3D0AABu }, { 0x29A8u, 0x0000u, 0x18141614u },
    { 0x29ACu, 0x0000u, 0x19181412u }, { 0x29B0u, 0x0000u, 0x07C20925u },
    { 0x29B4u, 0x0000u, 0x04BE063Eu }, { 0x29B8u, 0x0000u, 0x1C191D19u },
    { 0x29BCu, 0x0000u, 0x3629211Cu }, { 0x29C0u, 0x0000u, 0x0AAB0CCDu },
    { 0x29C4u, 0x0000u, 0x09250A3Du }, { 0x29C8u, 0x0000u, 0x11101010u },
    { 0x29CCu, 0x0000u, 0x1C191814u }, { 0x29D0u, 0x0000u, 0x063E07C2u },
    { 0x29D4u, 0x0000u, 0x039B04BEu }, { 0x29D8u, 0x0000u, 0x14121512u },
    { 0x29DCu, 0x0000u, 0x47362921u }, { 0x29E0u, 0x0000u, 0x0A3D0AABu },
    { 0x29E4u, 0x0000u, 0x07C20925u }, { 0x29E8u, 0x0000u, 0x19181B18u },
    { 0x29ECu, 0x0000u, 0x211C1918u }, { 0x29F0u, 0x0000u, 0x04BE063Eu },
    { 0x29F4u, 0x0000u, 0x02D0039Bu }, { 0x29F8u, 0x0000u, 0x211C241Fu },
    { 0x29FCu, 0x0000u, 0x5B473629u }, { 0x2A00u, 0x0000u, 0x10001000u },
    { 0x2A04u, 0x0000u, 0x10001000u }, { 0x2A08u, 0x0000u, 0x12111111u },
    { 0x2A0Cu, 0x0000u, 0x10101010u }, { 0x2A10u, 0x0000u, 0x0E390F0Fu },
    { 0x2A14u, 0x0000u, 0x0AAB0CCDu }, { 0x2A18u, 0x0000u, 0x18141814u },
    { 0x2A1Cu, 0x0000u, 0x18141211u }, { 0x2A20u, 0x0000u, 0x10001000u },
    { 0x2A24u, 0x0000u, 0x0F0F1000u }, { 0x2A28u, 0x0000u, 0x1C19231Eu },
    { 0x2A2Cu, 0x0000u, 0x11101010u }, { 0x2A30u, 0x0000u, 0x0CCD0E39u },
    { 0x2A34u, 0x0000u, 0x0A3D0AABu }, { 0x2A38u, 0x0000u, 0x29212F29u },
    { 0x2A3Cu, 0x0000u, 0x19181412u }, { 0x2A40u, 0x0000u, 0x10001000u },
    { 0x2A44u, 0x0000u, 0x0E390F0Fu }, { 0x2A48u, 0x0000u, 0x14121312u },
    { 0x2A4Cu, 0x0000u, 0x12111010u }, { 0x2A50u, 0x0000u, 0x0AAB0CCDu },
    { 0x2A54u, 0x0000u, 0x09250A3Du }, { 0x2A58u, 0x0000u, 0x19181B16u },
    { 0x2A5Cu, 0x0000u, 0x1C191814u }, { 0x2A60u, 0x0000u, 0x0F0F1000u },
    { 0x2A64u, 0x0000u, 0x0CCD0E39u }, { 0x2A68u, 0x0000u, 0x211C2C23u },
    { 0x2A6Cu, 0x0000u, 0x14121110u }, { 0x2A70u, 0x0000u, 0x0A3D0AABu },
    { 0x2A74u, 0x0000u, 0x07C20925u }, { 0x2A78u, 0x0000u, 0x36294136u },
    { 0x2A7Cu, 0x0000u, 0x211C1918u }, { 0x2A80u, 0x0000u, 0x0E390F0Fu },
    { 0x2A84u, 0x0000u, 0x0AAB0CCDu }, { 0x2A88u, 0x0000u, 0x18141615u },
    { 0x2A8Cu, 0x0000u, 0x18141211u }, { 0x2A90u, 0x0000u, 0x09250A3Du },
    { 0x2A94u, 0x0000u, 0x063E07C2u }, { 0x2A98u, 0x0000u, 0x1C191F19u },
    { 0x2A9Cu, 0x0000u, 0x29211C19u }, { 0x2AA0u, 0x0000u, 0x0CCD0E39u },
    { 0x2AA4u, 0x0000u, 0x0A3D0AABu }, { 0x2AA8u, 0x0000u, 0x29213629u },
    { 0x2AACu, 0x0000u, 0x19181412u }, { 0x2AB0u, 0x0000u, 0x07C20925u },
    { 0x2AB4u, 0x0000u, 0x04BE063Eu }, { 0x2AB8u, 0x0000u, 0x47365846u },
    { 0x2ABCu, 0x0000u, 0x3629211Cu }, { 0x2AC0u, 0x0000u, 0x0AAB0CCDu },
    { 0x2AC4u, 0x0000u, 0x09250A3Du }, { 0x2AC8u, 0x0000u, 0x19181918u },
    { 0x2ACCu, 0x0000u, 0x1C191814u }, { 0x2AD0u, 0x0000u, 0x063E07C2u },
    { 0x2AD4u, 0x0000u, 0x039B04BEu }, { 0x2AD8u, 0x0000u, 0x211C241Du },
    { 0x2ADCu, 0x0000u, 0x47362921u }, { 0x2AE0u, 0x0000u, 0x0A3D0AABu },
    { 0x2AE4u, 0x0000u, 0x07C20925u }, { 0x2AE8u, 0x0000u, 0x3629412Fu },
    { 0x2AECu, 0x0000u, 0x211C1918u }, { 0x2AF0u, 0x0000u, 0x04BE063Eu },
    { 0x2AF4u, 0x0000u, 0x02D0039Bu }, { 0x2AF8u, 0x0000u, 0x5B477358u },
    { 0x2AFCu, 0x0000u, 0x5B473629u }, { 0x2B00u, 0x0000u, 0x10101010u },
    { 0x2B04u, 0x0000u, 0x18151211u }, { 0x2B08u, 0x0000u, 0x10101010u },
    { 0x2B0Cu, 0x0000u, 0x18141211u }, { 0x2B10u, 0x0000u, 0x10101010u },
    { 0x2B14u, 0x0000u, 0x19161311u }, { 0x2B18u, 0x0000u, 0x11101010u },
    { 0x2B1Cu, 0x0000u, 0x19181412u }, { 0x2B20u, 0x0000u, 0x12111010u },
    { 0x2B24u, 0x0000u, 0x1D191614u }, { 0x2B28u, 0x0000u, 0x12111010u },
    { 0x2B2Cu, 0x0000u, 0x1C191814u }, { 0x2B30u, 0x0000u, 0x15121010u },
    { 0x2B34u, 0x0000u, 0x241F1B18u }, { 0x2B38u, 0x0000u, 0x14121110u },
    { 0x2B3Cu, 0x0000u, 0x211C1918u }, { 0x2B40u, 0x0000u, 0x18141111u },
    { 0x2B44u, 0x0000u, 0x2F29231Eu }, { 0x2B48u, 0x0000u, 0x18141211u },
    { 0x2B4Cu, 0x0000u, 0x29211C19u }, { 0x2B50u, 0x0000u, 0x1B161312u },
    { 0x2B54u, 0x0000u, 0x41362C23u }, { 0x2B58u, 0x0000u, 0x19181412u },
    { 0x2B5Cu, 0x0000u, 0x3629211Cu }, { 0x2B60u, 0x0000u, 0x1F191615u },
    { 0x2B64u, 0x0000u, 0x58463629u }, { 0x2B68u, 0x0000u, 0x1C191814u },
    { 0x2B6Cu, 0x0000u, 0x47362921u }, { 0x2B70u, 0x0000u, 0x241D1918u },
    { 0x2B74u, 0x0000u, 0x7358412Fu }, { 0x2B78u, 0x0000u, 0x211C1918u },
    { 0x2B7Cu, 0x0000u, 0x5B473629u }, { 0x2B80u, 0x0000u, 0x10101010u },
    { 0x2B84u, 0x0000u, 0x18151211u }, { 0x2B88u, 0x0000u, 0x10101010u },
    { 0x2B8Cu, 0x0000u, 0x18141211u }, { 0x2B90u, 0x0000u, 0x10101010u },
    { 0x2B94u, 0x0000u, 0x19161311u }, { 0x2B98u, 0x0000u, 0x11101010u },
    { 0x2B9Cu, 0x0000u, 0x19181412u }, { 0x2BA0u, 0x0000u, 0x12111010u },
    { 0x2BA4u, 0x0000u, 0x1D191614u }, { 0x2BA8u, 0x0000u, 0x12111010u },
    { 0x2BACu, 0x0000u, 0x1C191814u }, { 0x2BB0u, 0x0000u, 0x15121010u },
    { 0x2BB4u, 0x0000u, 0x241F1B18u }, { 0x2BB8u, 0x0000u, 0x14121110u },
    { 0x2BBCu, 0x0000u, 0x211C1918u }, { 0x2BC0u, 0x0000u, 0x18141111u },
    { 0x2BC4u, 0x0000u, 0x2F29231Eu }, { 0x2BC8u, 0x0000u, 0x18141211u },
    { 0x2BCCu, 0x0000u, 0x29211C19u }, { 0x2BD0u, 0x0000u, 0x1B161312u },
    { 0x2BD4u, 0x0000u, 0x41362C23u }, { 0x2BD8u, 0x0000u, 0x19181412u },
    { 0x2BDCu, 0x0000u, 0x3629211Cu }, { 0x2BE0u, 0x0000u, 0x1F191615u },
    { 0x2BE4u, 0x0000u, 0x58463629u }, { 0x2BE8u, 0x0000u, 0x1C191814u },
    { 0x2BECu, 0x0000u, 0x47362921u }, { 0x2BF0u, 0x0000u, 0x241D1918u },
    { 0x2BF4u, 0x0000u, 0x7358412Fu }, { 0x2BF8u, 0x0000u, 0x211C1918u },
    { 0x2BFCu, 0x0000u, 0x5B473629u }, { 0x2C00u, 0x0000u, 0x10101010u },
    { 0x2C04u, 0x0000u, 0x18151211u }, { 0x2C08u, 0x0000u, 0x10101010u },
    { 0x2C0Cu, 0x0000u, 0x18141211u }, { 0x2C10u, 0x0000u, 0x10101010u },
    { 0x2C14u, 0x0000u, 0x19161311u }, { 0x2C18u, 0x0000u, 0x11101010u },
    { 0x2C1Cu, 0x0000u, 0x19181412u }, { 0x2C20u, 0x0000u, 0x12111010u },
    { 0x2C24u, 0x0000u, 0x1D191614u }, { 0x2C28u, 0x0000u, 0x12111010u },
    { 0x2C2Cu, 0x0000u, 0x1C191814u }, { 0x2C30u, 0x0000u, 0x15121010u },
    { 0x2C34u, 0x0000u, 0x241F1B18u }, { 0x2C38u, 0x0000u, 0x14121110u },
    { 0x2C3Cu, 0x0000u, 0x211C1918u }, { 0x2C40u, 0x0000u, 0x18141111u },
    { 0x2C44u, 0x0000u, 0x2F29231Eu }, { 0x2C48u, 0x0000u, 0x18141211u },
    { 0x2C4Cu, 0x0000u, 0x29211C19u }, { 0x2C50u, 0x0000u, 0x1B161312u },
    { 0x2C54u, 0x0000u, 0x41362C23u }, { 0x2C58u, 0x0000u, 0x19181412u },
    { 0x2C5Cu, 0x0000u, 0x3629211Cu }, { 0x2C60u, 0x0000u, 0x1F191615u },
    { 0x2C64u, 0x0000u, 0x58463629u }, { 0x2C68u, 0x0000u, 0x1C191814u },
    { 0x2C6Cu, 0x0000u, 0x47362921u }, { 0x2C70u, 0x0000u, 0x241D1918u },
    { 0x2C74u, 0x0000u, 0x7358412Fu }, { 0x2C78u, 0x0000u, 0x211C1918u },
    { 0x2C7Cu, 0x0000u, 0x5B473629u }, { 0x2C80u, 0x0000u, 0x10001000u },
    { 0x2C84u, 0x0000u, 0x10001000u }, { 0x2C88u, 0x0000u, 0x10001000u },
    { 0x2C8Cu, 0x0000u, 0x10001000u }, { 0x2C90u, 0x0000u, 0x10101010u },
    { 0x2C94u, 0x0000u, 0x10101010u }, { 0x2C98u, 0x0000u, 0x00000000u },
    { 0x3000u, 0x0000u, 0x00000000u }, { 0x3004u, 0x0000u, 0x00000000u },
    { 0x3008u, 0x0000u, 0x00000000u }, { 0x3010u, 0x0000u, 0x00000000u },
    { 0x3014u, 0x0000u, 0x00000000u }, { 0x3018u, 0x0000u, 0x00000000u },
    { 0x301Cu, 0x0000u, 0x00000000u }, { 0x3020u, 0x0000u, 0x00000000u },
    { 0x3024u, 0x0000u, 0x00000000u }, { 0x3028u, 0x0000u, 0x00000000u },
    { 0x302Cu, 0x0000u, 0x00000000u }, { 0x3030u, 0x0000u, 0x00000000u },
    { 0x3034u, 0x0000u, 0x00000000u }, { 0x3038u, 0x0000u, 0x00000000u },
    { 0x303Cu, 0x0000u, 0x00000000u }, { 0x3040u, 0x0000u, 0x00000000u },
    { 0x3044u, 0x0000u, 0x00000000u }, { 0x3048u, 0x0000u, 0x00000000u },
    { 0x304Cu, 0x0000u, 0x00000000u }, { 0x3050u, 0x0000u, 0x00000000u },
    { 0x3054u, 0x0000u, 0x00000000u }, { 0x3058u, 0x0000u, 0x00000000u },
    { 0x305Cu, 0x0000u, 0x00000000u }, { 0x3060u, 0x0000u, 0x00000000u },
    { 0x3064u, 0x0000u, 0x00000000u }, { 0x3068u, 0x0000u, 0x00000000u },
    { 0x306Cu, 0x0000u, 0x00000000u }, { 0x3080u, 0x0000u, 0x00000000u },
    { 0x3084u, 0x0000u, 0x00000000u }, { 0x3088u, 0x0000u, 0x00000000u },
    { 0x308Cu, 0x0000u, 0x00000000u }, { 0x3090u, 0x0000u, 0x00000000u },
    { 0x3094u, 0x0000u, 0x00000000u }, { 0x3098u, 0x0000u, 0x00000000u },
    { 0x309Cu, 0x0000u, 0x00000000u }, { 0x30A0u, 0x0000u, 0x00000000u },
    { 0x30A4u, 0x0000u, 0x00000000u }, { 0x30A8u, 0x0000u, 0x00000000u },
    { 0x30ACu, 0x0000u, 0x00000000u }, { 0x30B0u, 0x0000u, 0x00000000u },
    { 0x30B4u, 0x0000u, 0x00000000u }, { 0x30B8u, 0x0000u, 0x00000000u },
    { 0x30BCu, 0x0000u, 0x00000000u }, { 0x30C0u, 0x0000u, 0x00000000u },
    { 0x30C4u, 0x0000u, 0x00000000u }, { 0x30C8u, 0x0000u, 0x00000000u },
    { 0x30CCu, 0x0000u, 0x00000000u }, { 0x30D0u, 0x0000u, 0x00000000u },
    { 0x30D4u, 0x0000u, 0x00000000u }, { 0x30D8u, 0x0000u, 0x00000000u },
    { 0x30DCu, 0x0000u, 0x00000000u }, { 0x30E0u, 0x0000u, 0x00000000u },
    { 0x30E4u, 0x0000u, 0x00000000u }, { 0x30E8u, 0x0000u, 0x00000000u },
    { 0x30ECu, 0x0000u, 0x00000000u }, { 0x30F0u, 0x0000u, 0x00000000u },
    { 0x30F4u, 0x0000u, 0x00000000u }, { 0x30F8u, 0x0000u, 0x00000000u },
    { 0x30FCu, 0x0000u, 0x00000000u }, { 0x3100u, 0x0000u, 0x00000000u },
    { 0x3104u, 0x0000u, 0x00000000u }, { 0x3108u, 0x0000u, 0x00000000u },
    { 0x310Cu, 0x0000u, 0x00000000u }, { 0x3110u, 0x0000u, 0x00000000u },
    { 0x3114u, 0x0000u, 0x00000000u }, { 0x3118u, 0x0000u, 0x00000000u },
    { 0x311Cu, 0x0000u, 0x00000000u }, { 0x3120u, 0x0000u, 0x00000000u },
    { 0x3124u, 0x0000u, 0x00000000u }, { 0x3128u, 0x0000u, 0x00000000u },
    { 0x312Cu, 0x0000u, 0x00000000u }, { 0x3130u, 0x0000u, 0x00000000u },
    { 0x3134u, 0x0000u, 0x00000000u }, { 0x3138u, 0x0000u, 0x00000000u },
    { 0x313Cu, 0x0000u, 0x00000000u }, { 0x3140u, 0x0000u, 0x00000000u },
    { 0x3144u, 0x0000u, 0x00000000u }, { 0x3148u, 0x0000u, 0x00000000u },
    { 0x314Cu, 0x0000u, 0x00000000u }, { 0x3150u, 0x0000u, 0x00000000u },
    { 0x3154u, 0x0000u, 0x00000000u }, { 0x3158u, 0x0000u, 0x00000000u },
    { 0x315Cu, 0x0000u, 0x00000000u }, { 0x3160u, 0x0000u, 0x00000000u },
    { 0x3164u, 0x0000u, 0x00000000u }, { 0x3168u, 0x0000u, 0x00000000u },
    { 0x316Cu, 0x0000u, 0x00000000u }, { 0x3170u, 0x0000u, 0x00000000u },
    { 0x3174u, 0x0000u, 0x00000000u }, { 0x3178u, 0x0000u, 0x00000000u },
    { 0x317Cu, 0x0000u, 0x00000000u }, { 0x3180u, 0x0000u, 0x00000000u },
    { 0x3184u, 0x0000u, 0x00000000u }, { 0x3188u, 0x0000u, 0x00000000u },
    { 0x318Cu, 0x0000u, 0x00000000u }, { 0x3190u, 0x0000u, 0x00000000u },
    { 0x3194u, 0x0000u, 0x00000000u }, { 0x3198u, 0x0000u, 0x00000000u },
    { 0x319Cu, 0x0000u, 0x00000000u }, { 0x31A0u, 0x0000u, 0x00000000u },
    { 0x31A4u, 0x0000u, 0x00000000u }, { 0x31A8u, 0x0000u, 0x00000000u },
    { 0x31ACu, 0x0000u, 0x00000000u }, { 0x31B0u, 0x0000u, 0x00000000u },
    { 0x31B4u, 0x0000u, 0x00000000u }, { 0x31B8u, 0x0000u, 0x00000000u },
    { 0x31BCu, 0x0000u, 0x00000000u }, { 0x31C0u, 0x0000u, 0x00000000u },
    { 0x31C4u, 0x0000u, 0x00000000u }, { 0x31C8u, 0x0000u, 0x00000000u },
    { 0x31CCu, 0x0000u, 0x00000000u }, { 0x31D0u, 0x0000u, 0x00000000u },
    { 0x31D4u, 0x0000u, 0x00000000u }, { 0x31D8u, 0x0000u, 0x00000000u },
    { 0x31DCu, 0x0000u, 0x00000000u }, { 0x31E0u, 0x0000u, 0x00000000u },
    { 0x31E4u, 0x0000u, 0x00000000u }, { 0x31E8u, 0x0000u, 0x00000000u },
    { 0x31ECu, 0x0000u, 0x00000000u }, { 0x31F0u, 0x0000u, 0x00000000u },
    { 0x31F4u, 0x0000u, 0x00000000u }, { 0x31F8u, 0x0000u, 0x00000000u },
    { 0x31FCu, 0x0000u, 0x00000000u }, { 0x3200u, 0x0000u, 0x00000000u },
    { 0x3204u, 0x0000u, 0x00000000u }, { 0x3208u, 0x0000u, 0x00000000u },
    { 0x320Cu, 0x0000u, 0x00000000u }, { 0x3210u, 0x0000u, 0x00000000u },
    { 0x3214u, 0x0000u, 0x00000000u }, { 0x3218u, 0x0000u, 0x00000000u },
    { 0x321Cu, 0x0000u, 0x00000000u }, { 0x3220u, 0x0000u, 0x00000000u },
    { 0x3224u, 0x0000u, 0x00000000u }, { 0x3228u, 0x0000u, 0x00000000u },
    { 0x322Cu, 0x0000u, 0x00000000u }, { 0x3230u, 0x0000u, 0x00000000u },
    { 0x3234u, 0x0000u, 0x00000000u }, { 0x3238u, 0x0000u, 0x00000000u },
    { 0x323Cu, 0x0000u, 0x00000000u }, { 0x3240u, 0x0000u, 0x00000000u },
    { 0x3244u, 0x0000u, 0x00000000u }, { 0x3248u, 0x0000u, 0x00000000u },
    { 0x324Cu, 0x0000u, 0x00000000u }, { 0x3250u, 0x0000u, 0x00000000u },
    { 0x3254u, 0x0000u, 0x00000000u }, { 0x3258u, 0x0000u, 0x00000000u },
    { 0x325Cu, 0x0000u, 0x00000000u }, { 0x3260u, 0x0000u, 0x00000000u },
    { 0x3264u, 0x0000u, 0x00000000u }, { 0x3268u, 0x0000u, 0x00000000u },
    { 0x326Cu, 0x0000u, 0x00000000u }, { 0x3270u, 0x0000u, 0x00000000u },
    { 0x3274u, 0x0000u, 0x00000000u }, { 0x3278u, 0x0000u, 0x00000000u },
    { 0x327Cu, 0x0000u, 0x00000000u }, { 0x3280u, 0x0000u, 0x00000000u },
    { 0x3284u, 0x0000u, 0x00000000u }, { 0x3288u, 0x0000u, 0x00000000u },
    { 0x328Cu, 0x0000u, 0x00000000u }, { 0x3290u, 0x0000u, 0x00000000u },
    { 0x3294u, 0x0000u, 0x00000000u }, { 0x3298u, 0x0000u, 0x00000000u },
    { 0x329Cu, 0x0000u, 0x00000000u }, { 0x32A0u, 0x0000u, 0x00000000u },
    { 0x32A4u, 0x0000u, 0x00000000u }, { 0x32A8u, 0x0000u, 0x00000000u },
    { 0x32ACu, 0x0000u, 0x00000000u }, { 0x32B0u, 0x0000u, 0x00000000u },
    { 0x32B4u, 0x0000u, 0x00000000u }, { 0x32B8u, 0x0000u, 0x00000000u },
    { 0x32BCu, 0x0000u, 0x00000000u }, { 0x32C0u, 0x0000u, 0x00000000u },
    { 0x32C4u, 0x0000u, 0x00000000u }, { 0x32C8u, 0x0000u, 0x00000000u },
    { 0x32CCu, 0x0000u, 0x00000000u }, { 0x32D0u, 0x0000u, 0x00000000u },
    { 0x32D4u, 0x0000u, 0x00000000u }, { 0x32D8u, 0x0000u, 0x00000000u },
    { 0x32DCu, 0x0000u, 0x00000000u }, { 0x32E0u, 0x0000u, 0x00000000u },
    { 0x32E4u, 0x0000u, 0x00000000u }, { 0x32E8u, 0x0000u, 0x00000000u },
    { 0x32ECu, 0x0000u, 0x00000000u }, { 0x32F0u, 0x0000u, 0x00000000u },
    { 0x32F4u, 0x0000u, 0x00000000u }, { 0x32F8u, 0x0000u, 0x00000000u },
    { 0x32FCu, 0x0000u, 0x00000000u }, { 0x3300u, 0x0000u, 0x00000000u },
    { 0x3304u, 0x0000u, 0x00000000u }, { 0x3308u, 0x0000u, 0x00000000u },
    { 0x330Cu, 0x0000u, 0x00000000u }, { 0x3310u, 0x0000u, 0x00000000u },
    { 0x3314u, 0x0000u, 0x00000000u }, { 0x3318u, 0x0000u, 0x00000000u },
    { 0x331Cu, 0x0000u, 0x00000000u }, { 0x3320u, 0x0000u, 0x00000000u },
    { 0x3324u, 0x0000u, 0x00000000u }, { 0x3328u, 0x0000u, 0x00000000u },
    { 0x332Cu, 0x0000u, 0x00000000u }, { 0x3330u, 0x0000u, 0x00000000u },
    { 0x3334u, 0x0000u, 0x00000000u }, { 0x3338u, 0x0000u, 0x00000000u },
    { 0x333Cu, 0x0000u, 0x00000000u }, { 0x3340u, 0x0000u, 0x00000000u },
    { 0x3344u, 0x0000u, 0x00000000u }, { 0x3348u, 0x0000u, 0x00000000u },
    { 0x334Cu, 0x0000u, 0x00000000u }, { 0x3350u, 0x0000u, 0x00000000u },
    { 0x3354u, 0x0000u, 0x00000000u }, { 0x3358u, 0x0000u, 0x00000000u },
    { 0x335Cu, 0x0000u, 0x00000000u }, { 0x3360u, 0x0000u, 0x00000000u },
    { 0x3364u, 0x0000u, 0x00000000u }, { 0x3368u, 0x0000u, 0x00000000u },
    { 0x336Cu, 0x0000u, 0x00000000u }, { 0x3370u, 0x0000u, 0x00000000u },
    { 0x3374u, 0x0000u, 0x00000000u }, { 0x3378u, 0x0000u, 0x00000000u },
    { 0x337Cu, 0x0000u, 0x00000000u }, { 0x3380u, 0x0000u, 0x00000000u },
    { 0x3384u, 0x0000u, 0x00000000u }, { 0x3388u, 0x0000u, 0x00000000u },
    { 0x338Cu, 0x0000u, 0x00000000u }, { 0x3390u, 0x0000u, 0x00000000u },
    { 0x3394u, 0x0000u, 0x00000000u }, { 0x3398u, 0x0000u, 0x00000000u },
    { 0x339Cu, 0x0000u, 0x00000000u }, { 0x33A0u, 0x0000u, 0x00000000u },
    { 0x33A4u, 0x0000u, 0x00000000u }, { 0x33A8u, 0x0000u, 0x00000000u },
    { 0x33ACu, 0x0000u, 0x00000000u }, { 0x33B0u, 0x0000u, 0x00000000u },
    { 0x33B4u, 0x0000u, 0x00000000u }, { 0x33B8u, 0x0000u, 0x00000000u },
    { 0x33BCu, 0x0000u, 0x00000000u }, { 0x33C0u, 0x0000u, 0x00000000u },
    { 0x33C4u, 0x0000u, 0x00000000u }, { 0x33C8u, 0x0000u, 0x00000000u },
    { 0x33CCu, 0x0000u, 0x00000000u }, { 0x33D0u, 0x0000u, 0x00000000u },
    { 0x33D4u, 0x0000u, 0x00000000u }, { 0x33D8u, 0x0000u, 0x00000000u },
    { 0x33DCu, 0x0000u, 0x00000000u }, { 0x33E0u, 0x0000u, 0x00000000u },
    { 0x33E4u, 0x0000u, 0x00000000u }, { 0x33E8u, 0x0000u, 0x00000000u },
    { 0x33ECu, 0x0000u, 0x00000000u }, { 0x33F0u, 0x0000u, 0x00000000u },
    { 0x33F4u, 0x0000u, 0x00000000u }, { 0x33F8u, 0x0000u, 0x00000000u },
    { 0x33FCu, 0x0000u, 0x00000000u }, { 0x3400u, 0x0000u, 0x00000000u },
    { 0x3404u, 0x0000u, 0x00000000u }, { 0x3408u, 0x0000u, 0x00000000u },
    { 0x340Cu, 0x0000u, 0x00000000u }, { 0x3410u, 0x0000u, 0x00000000u },
    { 0x3414u, 0x0000u, 0x00000000u }, { 0x3418u, 0x0000u, 0x00000000u },
    { 0x341Cu, 0x0000u, 0x00000000u }, { 0x3420u, 0x0000u, 0x00000000u },
    { 0x3424u, 0x0000u, 0x00000000u }, { 0x3428u, 0x0000u, 0x00000000u },
    { 0x342Cu, 0x0000u, 0x00000000u }, { 0x3430u, 0x0000u, 0x00000000u },
    { 0x3434u, 0x0000u, 0x00000000u }, { 0x3438u, 0x0000u, 0x00000000u },
    { 0x343Cu, 0x0000u, 0x00000000u }, { 0x3440u, 0x0000u, 0x00000000u },
    { 0x3444u, 0x0000u, 0x00000000u }, { 0x3448u, 0x0000u, 0x00000000u },
    { 0x344Cu, 0x0000u, 0x00000000u }, { 0x3450u, 0x0000u, 0x00000000u },
    { 0x3454u, 0x0000u, 0x00000000u }, { 0x3458u, 0x0000u, 0x00000000u },
    { 0x345Cu, 0x0000u, 0x00000000u }, { 0x3460u, 0x0000u, 0x00000000u },
    { 0x3464u, 0x0000u, 0x00000000u }, { 0x3468u, 0x0000u, 0x00000000u },
    { 0x346Cu, 0x0000u, 0x00000000u }, { 0x3470u, 0x0000u, 0x00000000u },
    { 0x3474u, 0x0000u, 0x00000000u }, { 0x3478u, 0x0000u, 0x00000000u },
    { 0x347Cu, 0x0000u, 0x00000000u },
};

/* `hevc_176x144` 第 0 帧的合成 -dump 文本：三行 DUMP 取编码探针 -dump 的真实行（条数行尾
 * 带 `, 0x3B4 0x001C0001, 0x3B8 0x00222D40` 两个读数，读入时略过），逐条写表取
 * k_hevc_frame0。Entries 是要写的条目数（从 0 起）。返回 1 = 写好；0 = 缓冲区不够或条目数
 * 超出这份数据。 */
static int ro_test_hevc_text(char *out, size_t cap, int entries)
{
    static const char k_head[] =
        "DUMP hevc_176x144 frame 0: 176x144 profile 1 qp 26 IDR pattern A stride 176;"
        " input 38016, stream 103552, recn 81920, thumb 3072, cmv 1280 byte(s)\n"
        "DUMP hevc_176x144 frame 0: vps 27 + sps 32 + pps 11 byte(s), level 60, poc 0,"
        " nal 19, slice type 2, slice qp 26; coded 176x144 conf win right 0 bottom 0\n"
        "DUMP hevc_176x144 frame 0: entries 1419 addresses 15, 0x3B4 0x001C0001,"
        " 0x3B8 0x00222D40\n";
    size_t len = sizeof(k_head) - 1u;
    size_t count = sizeof(k_hevc_frame0) / sizeof(k_hevc_frame0[0]);
    int i;

    if (len >= cap || entries < 0 || (size_t)entries > count)
        return 0;
    memcpy(out, k_head, len + 1u);
    for (i = 0; i < entries; i++) {
        const RoTestEncRow *row = &k_hevc_frame0[i];
        int n = snprintf(out + len, cap - len,
                         "DUMP hevc_176x144 frame 0: entry %d reg=0x%03X flags=0x%04X"
                         " value=0x%08X\n",
                         i, (unsigned)row->Offset, (unsigned)row->Flags, (unsigned)row->Value);

        if (n < 0 || (size_t)n >= cap - len)
            return 0;
        len += (size_t)n;
    }
    return 1;
}

/* ---- jpege_small_1280x720 第 0 帧的真实写表：合成 JPEG 的 -jdump 文本用 ---------------------------- */

/* JPEG 合成文本的容量：这一帧的 184 条写表行约 15 KiB，另有条数行与前后几行 INFO 与 TEST。 */
#define RO_TEST_JPEG_TEXT_BYTES 32768u

/* jpege_small_1280x720 第 0 帧的写表，184 条，取自编码探针 -jdump -regs 的这一帧（编码库把
 * 单元 6 格式 0x402 的每个可写偏移都写出一条，这份数据因此与 driver\video_wtab.h 的
 * RkgVidValidWrVepu121 的 184 个偏移逐一对上）。自测按它拼出合成的 -jdump 文本，MPP 一侧的
 * 作业取同一份条目：这样比出的差异只来自比较口径，不是两边各写一份数据。 */
static const RoTestEncRow k_jpeg_frame0[] = {
    { 0x000u, 0x0000u, 0x03020303u }, { 0x004u, 0x0000u, 0x02020303u },
    { 0x008u, 0x0000u, 0x04050A0Eu }, { 0x00Cu, 0x0000u, 0x04070D12u },
    { 0x010u, 0x0000u, 0x02030304u }, { 0x014u, 0x0000u, 0x03040506u },
    { 0x018u, 0x0000u, 0x070B1013u }, { 0x01Cu, 0x0000u, 0x0B0D1114u },
    { 0x020u, 0x0000u, 0x0505080Au }, { 0x024u, 0x0000u, 0x080C0B11u },
    { 0x028u, 0x0000u, 0x0E101516u }, { 0x02Cu, 0x0000u, 0x16151814u },
    { 0x030u, 0x0000u, 0x0A0C0E10u }, { 0x034u, 0x0000u, 0x0C0B0B0Cu },
    { 0x038u, 0x0000u, 0x15171815u }, { 0x03Cu, 0x0000u, 0x0F121414u },
    { 0x040u, 0x0000u, 0x03040509u }, { 0x044u, 0x0000u, 0x0404050Du },
    { 0x048u, 0x0000u, 0x14141414u }, { 0x04Cu, 0x0000u, 0x14141414u },
    { 0x050u, 0x0000u, 0x05050B14u }, { 0x054u, 0x0000u, 0x090D1414u },
    { 0x058u, 0x0000u, 0x14141414u }, { 0x05Cu, 0x0000u, 0x14141414u },
    { 0x060u, 0x0000u, 0x14141414u }, { 0x064u, 0x0000u, 0x14141414u },
    { 0x068u, 0x0000u, 0x14141414u }, { 0x06Cu, 0x0000u, 0x14141414u },
    { 0x070u, 0x0000u, 0x14141414u }, { 0x074u, 0x0000u, 0x14141414u },
    { 0x078u, 0x0000u, 0x14141414u }, { 0x07Cu, 0x0000u, 0x14141414u },
    { 0x080u, 0x0000u, 0x00000000u }, { 0x084u, 0x0000u, 0x00000000u },
    { 0x088u, 0x0000u, 0x00000000u }, { 0x08Cu, 0x0000u, 0x00000000u },
    { 0x090u, 0x0000u, 0x00000000u }, { 0x094u, 0x0000u, 0x00000000u },
    { 0x098u, 0x0000u, 0x00000000u }, { 0x09Cu, 0x0000u, 0x00000000u },
    { 0x0A0u, 0x0000u, 0x00000000u }, { 0x0A4u, 0x0000u, 0x00000000u },
    { 0x0A8u, 0x0000u, 0x00000000u }, { 0x0ACu, 0x0000u, 0x00000000u },
    { 0x0B0u, 0x0000u, 0x00000000u }, { 0x0B4u, 0x0000u, 0x00000000u },
    { 0x0B8u, 0x0000u, 0x00000000u }, { 0x0BCu, 0x0000u, 0x00000000u },
    { 0x0C0u, 0x0001u, 0x10000000u }, { 0x0C4u, 0x0001u, 0x100E1000u },
    { 0x0C8u, 0x0000u, 0x00000000u }, { 0x0CCu, 0x0000u, 0x00000000u },
    { 0x0D0u, 0x0000u, 0x00000000u }, { 0x0D4u, 0x0000u, 0x003FFD90u },
    { 0x0D8u, 0x0000u, 0x00001000u }, { 0x0DCu, 0x0000u, 0x00000000u },
    { 0x0E0u, 0x0000u, 0x00000000u }, { 0x0E4u, 0x0000u, 0x00000000u },
    { 0x0E8u, 0x0000u, 0x00000000u }, { 0x0ECu, 0x0000u, 0x00000000u },
    { 0x0F0u, 0x0000u, 0x00000000u }, { 0x0F4u, 0x0000u, 0x00000500u },
    { 0x0F8u, 0x0000u, 0x00000000u }, { 0x0FCu, 0x0000u, 0x00000000u },
    { 0x100u, 0x0000u, 0x00000000u }, { 0x104u, 0x0000u, 0x00000000u },
    { 0x108u, 0x0000u, 0x00000000u }, { 0x10Cu, 0x0000u, 0x00000000u },
    { 0x110u, 0x0000u, 0x00000000u }, { 0x114u, 0x0000u, 0x00000000u },
    { 0x118u, 0x0000u, 0x00000000u }, { 0x11Cu, 0x0000u, 0x00000000u },
    { 0x120u, 0x0000u, 0x00000000u }, { 0x124u, 0x0000u, 0x00000000u },
    { 0x128u, 0x0000u, 0x00000010u }, { 0x12Cu, 0x0000u, 0x00000000u },
    { 0x130u, 0x0000u, 0x00000000u }, { 0x134u, 0x0001u, 0x20000270u },
    { 0x138u, 0x0000u, 0x00000000u }, { 0x13Cu, 0x0000u, 0x00000000u },
    { 0x140u, 0x0000u, 0x00000000u }, { 0x144u, 0x0000u, 0x00000000u },
    { 0x148u, 0x0000u, 0x00000000u }, { 0x14Cu, 0x0000u, 0x00000000u },
    { 0x150u, 0x0000u, 0x00000000u }, { 0x154u, 0x0000u, 0x00000000u },
    { 0x158u, 0x0000u, 0x00000000u }, { 0x15Cu, 0x0000u, 0x00000000u },
    { 0x160u, 0x0000u, 0x00000000u }, { 0x164u, 0x0000u, 0x00000000u },
    { 0x168u, 0x0000u, 0x00000000u }, { 0x16Cu, 0x0000u, 0x00000000u },
    { 0x170u, 0x0000u, 0x00000000u }, { 0x174u, 0x0000u, 0x00000000u },
    { 0x178u, 0x0000u, 0x00000000u }, { 0x17Cu, 0x0000u, 0x962B4C85u },
    { 0x180u, 0x0000u, 0x90901D50u }, { 0x184u, 0x0000u, 0x0000B694u },
    { 0x188u, 0x0000u, 0x00000000u }, { 0x18Cu, 0x0000u, 0x00000000u },
    { 0x190u, 0x0000u, 0x00000000u }, { 0x194u, 0x0000u, 0x00000000u },
    { 0x198u, 0x0000u, 0x00000000u }, { 0x19Cu, 0x0000u, 0x02D05060u },
    { 0x1A0u, 0x0000u, 0x00000000u }, { 0x1A4u, 0x0000u, 0xFC000000u },
    { 0x1A8u, 0x0000u, 0x00000000u }, { 0x1ACu, 0x0000u, 0x0000FFD0u },
    { 0x1B0u, 0x0000u, 0x00000000u }, { 0x1B4u, 0x0000u, 0x00001400u },
    { 0x1B8u, 0x0000u, 0x00000000u }, { 0x1BCu, 0x0000u, 0x00000000u },
    { 0x1C0u, 0x0000u, 0x00000000u }, { 0x1C4u, 0x0000u, 0x00000000u },
    { 0x1C8u, 0x0000u, 0x00000000u }, { 0x1CCu, 0x0000u, 0x00000000u },
    { 0x1D0u, 0x0000u, 0x00000000u }, { 0x1D4u, 0x0000u, 0x00000000u },
    { 0x1D8u, 0x0000u, 0x00000000u }, { 0x1DCu, 0x0000u, 0x00000000u },
    { 0x1E0u, 0x0000u, 0x00000000u }, { 0x1E4u, 0x0000u, 0x00000000u },
    { 0x1E8u, 0x0000u, 0x00000000u }, { 0x1ECu, 0x0000u, 0x00000000u },
    { 0x1F0u, 0x0000u, 0x00000000u }, { 0x1F4u, 0x0000u, 0x00000000u },
    { 0x1F8u, 0x0000u, 0x00000000u }, { 0x1FCu, 0x0000u, 0x00000000u },
    { 0x200u, 0x0000u, 0x00000000u }, { 0x204u, 0x0000u, 0x00000000u },
    { 0x208u, 0x0000u, 0x00000000u }, { 0x20Cu, 0x0000u, 0x00000000u },
    { 0x210u, 0x0000u, 0x00000000u }, { 0x214u, 0x0000u, 0x00000000u },
    { 0x218u, 0x0000u, 0x00000000u }, { 0x21Cu, 0x0000u, 0x00000000u },
    { 0x220u, 0x0000u, 0x00000000u }, { 0x224u, 0x0000u, 0x00000000u },
    { 0x228u, 0x0000u, 0x00000000u }, { 0x22Cu, 0x0000u, 0x00000000u },
    { 0x230u, 0x0000u, 0x00000000u }, { 0x234u, 0x0000u, 0x00000000u },
    { 0x238u, 0x0000u, 0x00000000u }, { 0x23Cu, 0x0000u, 0x00000000u },
    { 0x240u, 0x0000u, 0x00000000u }, { 0x244u, 0x0000u, 0x00000000u },
    { 0x248u, 0x0000u, 0x00000000u }, { 0x24Cu, 0x0000u, 0x00000000u },
    { 0x250u, 0x0000u, 0x00000000u }, { 0x254u, 0x0000u, 0x00000000u },
    { 0x258u, 0x0000u, 0x00000000u }, { 0x25Cu, 0x0000u, 0x00000000u },
    { 0x260u, 0x0000u, 0x00000000u }, { 0x264u, 0x0000u, 0x00000000u },
    { 0x268u, 0x0000u, 0x00000000u }, { 0x26Cu, 0x0000u, 0x00000000u },
    { 0x270u, 0x0000u, 0x00000000u }, { 0x274u, 0x0000u, 0x00000000u },
    { 0x278u, 0x0000u, 0x00000000u }, { 0x27Cu, 0x0000u, 0x00000000u },
    { 0x280u, 0x0000u, 0x00000000u }, { 0x284u, 0x0000u, 0x00000000u },
    { 0x288u, 0x0000u, 0x00000000u }, { 0x28Cu, 0x0000u, 0x00000000u },
    { 0x290u, 0x0000u, 0x00000000u }, { 0x294u, 0x0000u, 0x00000000u },
    { 0x298u, 0x0000u, 0x00000000u }, { 0x29Cu, 0x0000u, 0x00000000u },
    { 0x2A0u, 0x0000u, 0x00000000u }, { 0x2A4u, 0x0000u, 0x00000000u },
    { 0x2A8u, 0x0000u, 0x00000000u }, { 0x2ACu, 0x0000u, 0x00000000u },
    { 0x2B0u, 0x0000u, 0x00000000u }, { 0x2B4u, 0x0000u, 0x00000000u },
    { 0x2B8u, 0x0000u, 0x00000000u }, { 0x2BCu, 0x0000u, 0x00000000u },
    { 0x2C0u, 0x0000u, 0x00000000u }, { 0x2C4u, 0x0000u, 0x00000000u },
    { 0x2C8u, 0x0000u, 0x00000000u }, { 0x2CCu, 0x0000u, 0x00000000u },
    { 0x2D0u, 0x0000u, 0x00000000u }, { 0x2D4u, 0x0000u, 0x00000000u },
    { 0x2D8u, 0x0000u, 0x00000000u }, { 0x2DCu, 0x0000u, 0x00000000u },
};

/* `jpege_small_1280x720` 第 0 帧的合成 -jdump 文本：条数行与三行 INFO、TEST 取编码探针
 * -jdump -regs 的真实行，逐条写表取 k_jpeg_frame0。条数行前后的 INFO 与 TEST 行不属于
 * 写表，读入时跳过。Entries 是要写的条目数（从 0 起）。返回 1 = 写好；0 = 缓冲区不够或条目数
 * 超出这份数据。 */
static int ro_test_jpeg_text(char *out, size_t cap, int entries)
{
    static const char k_head[] =
        "INFO  jdump small: plan: mbw 80 mbh 45 parts 1, rows 45\n"
        "INFO  jdump small part 0: img ok, emit ok: entries 184, addresses 3; 0x0C0 0x10000000,"
        " 0x0C4 0x100E1000, 0x0F0 0x00000000, 0x134 0x20000270, 0x19C 0x02D05060,"
        " 0x1AC 0x0000FFD0, 0x1B4 0x00001400\n"
        "TEST jdump-parts4 PASS\n"
        "DUMP jpege_small_1280x720 frame 0: entries 184 addresses 3\n";
    static const char k_tail[] = "TEST jdump-small PASS\n";
    size_t len = sizeof(k_head) - 1u;
    size_t count = sizeof(k_jpeg_frame0) / sizeof(k_jpeg_frame0[0]);
    int i;

    if (len >= cap || entries < 0 || (size_t)entries > count)
        return 0;
    memcpy(out, k_head, len + 1u);
    for (i = 0; i < entries; i++) {
        const RoTestEncRow *row = &k_jpeg_frame0[i];
        int n = snprintf(out + len, cap - len,
                         "DUMP jpege_small_1280x720 frame 0: entry %d reg=0x%03X flags=0x%04X"
                         " value=0x%08X\n",
                         i, (unsigned)row->Offset, (unsigned)row->Flags, (unsigned)row->Value);

        if (n < 0 || (size_t)n >= cap - len)
            return 0;
        len += (size_t)n;
    }
    if (cap - len <= sizeof(k_tail) - 1u)
        return 0;
    memcpy(out + len, k_tail, sizeof(k_tail));
    return 1;
}

/* 把一段合成文本读成一段，再用同一份写表当 MPP 的作业比较一次。ChangeOffset 非 0 时把
 * 那个偏移的 MPP 取值换成 ChangeValue；Client 是这个作业的客户端号（比较器不读它，按真实
 * 捕获填，读日志时看得出这一项是哪一种编码）。返回 ro_cmp_segment 的结果（1 = 比完，
 * 0 = 工具错误）；文本读入失败或内存不够时返回 -1，原因在 why。 */
static int ro_test_enc_compare_client(const char *text, uint32_t change_offset,
                                      uint32_t change_value, int client, RoCmpStats *stats,
                                      char *lines, size_t lines_cap, char *why, size_t cap)
{
    RoDumpDoc doc;
    RoJobReg *regs = NULL;
    RoJob job;
    const RoJob *jobs[1];
    const RoSegment *seg;
    int result = -1;
    int i;

    memset(&doc, 0, sizeof(doc));
    if (!ro_dump_parse(text, &doc, why, cap))
        goto out;
    if (doc.Count != 1 || doc.Segs[0].Count != 1) {
        ro_cmp_why(why, cap, "the encoder test text did not read back as one frame");
        goto out;
    }
    seg = ro_segment_lookup(doc.Segs[0].Name);
    if (!seg) {
        ro_cmp_why(why, cap, "the encoder test text names a segment that no table has");
        goto out;
    }
    regs = (RoJobReg *)malloc((size_t)doc.Segs[0].Frames[0].Count * sizeof(*regs));
    if (!regs) {
        ro_cmp_why(why, cap, "out of memory for %d job registers",
                   doc.Segs[0].Frames[0].Count);
        goto out;
    }
    for (i = 0; i < doc.Segs[0].Frames[0].Count; i++) {
        const RoDumpEntry *entry = &doc.Segs[0].Frames[0].Entries[i];

        regs[i].Offset = entry->Offset;
        regs[i].Value = (change_offset && entry->Offset == change_offset) ? change_value
                                                                         : entry->Value;
        regs[i].Size = 0u;
    }
    ro_test_job(&job, regs, doc.Segs[0].Frames[0].Count);
    job.Client = client;
    jobs[0] = &job;
    result = ro_test_compare_seg(seg, doc.Segs[0].Frames, doc.Segs[0].Count, jobs, 1, NULL, 0,
                                 NULL, 0, stats, lines, lines_cap, why, cap);
out:
    free(regs);
    ro_dump_free(&doc);
    return result;
}

/* 同上，客户端号取 H.264 与 HEVC 编码作业的 VPU_CLIENT_RKVENC（16）。 */
static int ro_test_enc_compare(const char *text, uint32_t change_offset, uint32_t change_value,
                               RoCmpStats *stats, char *lines, size_t lines_cap, char *why,
                               size_t cap)
{
    return ro_test_enc_compare_client(text, change_offset, change_value, 16, stats, lines,
                                      lines_cap, why, cap);
}

/* ---- roi_h264_rel_1920x1080 第 0 帧的真实写表与两块配置块 --------------------------- */

/* 一帧 -rdump 文本的容量：1,341 条写表行约 104 KiB，65,280 与 16,320 字节的两张表的
 * 十六进制行约 326 KiB。 */
#define RO_TEST_ROI_TEXT_BYTES 524288u

/* roi_h264_rel_1920x1080 第 0 帧的写表，1,341 条，取自 vencprobe -rdump 的这一帧（每条是
 * 偏移、flags 与取值，与 ro_test_enc_text 用的 base_176x144 同一写法）。这一帧是 1920×1080、
 * 相对 QP 图、矩形 P（x 128、y 64、宽 256、高 128）、取值 −6，两块配置块写地址标志。 */
static const RoTestEncRow k_roi_frame0[] = {
    { 0x030u, 0x0000u, 0x08007000u }, { 0x034u, 0x0000u, 0x00000080u }, { 0x038u, 0x0000u, 0x0001C520u },
    { 0x03Cu, 0x0000u, 0x00000000u }, { 0x040u, 0x0000u, 0x00000000u }, { 0x044u, 0x0000u, 0x00000000u },
    { 0x048u, 0x0000u, 0x00000000u }, { 0x04Cu, 0x0000u, 0x00000000u }, { 0x050u, 0x0000u, 0x00000000u },
    { 0x054u, 0x0000u, 0x00000007u }, { 0x058u, 0x0000u, 0x00000000u }, { 0x05Cu, 0x0000u, 0x00000000u },
    { 0x280u, 0x0001u, 0x20000000u }, { 0x284u, 0x0001u, 0x201FE000u }, { 0x288u, 0x0001u, 0x201FE000u },
    { 0x28Cu, 0x0001u, 0x20605000u }, { 0x290u, 0x0001u, 0x2060F000u }, { 0x294u, 0x0001u, 0x20605000u },
    { 0x298u, 0x0001u, 0x2060F000u }, { 0x29Cu, 0x0000u, 0x00000000u }, { 0x2A0u, 0x0000u, 0x00000000u },
    { 0x2A4u, 0x0001u, 0x20C2B000u }, { 0x2A8u, 0x0001u, 0x20C2B000u }, { 0x2ACu, 0x0000u, 0x00000000u },
    { 0x2B0u, 0x0001u, 0x206045FFu }, { 0x2B4u, 0x0001u, 0x202FD000u }, { 0x2B8u, 0x0001u, 0x202FD000u },
    { 0x2BCu, 0x0001u, 0x202FD019u }, { 0x2C0u, 0x0000u, 0x00000000u }, { 0x2C4u, 0x0000u, 0x00000000u },
    { 0x2C8u, 0x0001u, 0x19000000u }, { 0x2CCu, 0x0001u, 0x19020000u }, { 0x2D0u, 0x0000u, 0x00000000u },
    { 0x2D4u, 0x0000u, 0x00000000u }, { 0x2D8u, 0x0000u, 0x00000000u }, { 0x2DCu, 0x0000u, 0x00000000u },
    { 0x300u, 0x0000u, 0x00001E16u }, { 0x310u, 0x0000u, 0x008700EFu }, { 0x314u, 0x0000u, 0x00080000u },
    { 0x318u, 0x0000u, 0x000000D8u }, { 0x31Cu, 0x0000u, 0x00000000u }, { 0x320u, 0x0000u, 0x00000000u },
    { 0x324u, 0x0000u, 0x00000000u }, { 0x328u, 0x0000u, 0x00000000u }, { 0x32Cu, 0x0000u, 0x00000000u },
    { 0x330u, 0x0000u, 0x00000000u }, { 0x334u, 0x0000u, 0x00000780u }, { 0x338u, 0x0000u, 0x00000780u },
    { 0x350u, 0x0000u, 0x00000000u }, { 0x354u, 0x0000u, 0x79E00000u }, { 0x358u, 0x0000u, 0x00000000u },
    { 0x360u, 0x0000u, 0x00000000u }, { 0x364u, 0x0000u, 0x00000000u }, { 0x368u, 0x0000u, 0x00000000u },
    { 0x370u, 0x0000u, 0x00002F7Bu }, { 0x374u, 0x0000u, 0x000A0000u }, { 0x378u, 0x0000u, 0x007879ABu },
    { 0x380u, 0x0000u, 0x00000000u }, { 0x390u, 0x0000u, 0x00000001u }, { 0x3A0u, 0x0000u, 0x0008A012u },
    { 0x3A4u, 0x0000u, 0x003F0009u }, { 0x3B0u, 0x0000u, 0x00000017u }, { 0x3B4u, 0x0000u, 0x0000019Cu },
    { 0x3B8u, 0x0000u, 0x01000D03u }, { 0x3BCu, 0x0000u, 0x00000002u }, { 0x3C0u, 0x0000u, 0x00000000u },
    { 0x3C4u, 0x0000u, 0x00000000u }, { 0x3C8u, 0x0000u, 0x00000000u }, { 0x3CCu, 0x0000u, 0x00000000u },
    { 0x3D0u, 0x0000u, 0x00000000u }, { 0x3D4u, 0x0000u, 0x00000000u }, { 0x3D8u, 0x0000u, 0x00000000u },
    { 0x3DCu, 0x0000u, 0x00000000u }, { 0x3F0u, 0x0000u, 0x80000000u }, { 0x3F4u, 0x0000u, 0x00000000u },
    { 0x1000u, 0x0000u, 0x00000000u }, { 0x1004u, 0x0000u, 0x00000000u }, { 0x1008u, 0x0000u, 0x00000000u },
    { 0x100Cu, 0x0000u, 0x00000000u }, { 0x1010u, 0x0000u, 0x00000000u }, { 0x1014u, 0x0000u, 0x00000000u },
    { 0x1018u, 0x0000u, 0x00000000u }, { 0x101Cu, 0x0000u, 0x00000000u }, { 0x1020u, 0x0000u, 0x00000000u },
    { 0x1024u, 0x0000u, 0x00000000u }, { 0x1028u, 0x0000u, 0x00000000u }, { 0x1030u, 0x0000u, 0x0ACCACCAu },
    { 0x1034u, 0x0000u, 0x332B32B3u }, { 0x1038u, 0x0000u, 0x0ACCACCAu }, { 0x103Cu, 0x0000u, 0x40000033u },
    { 0x1040u, 0x0000u, 0x00190000u }, { 0x1044u, 0x0000u, 0x00000000u }, { 0x1048u, 0x0000u, 0x05050303u },
    { 0x104Cu, 0x0000u, 0x0F080808u }, { 0x1050u, 0x0000u, 0x2319140Fu }, { 0x1054u, 0x0000u, 0x3B3A3938u },
    { 0x1058u, 0x0000u, 0x3F3E3D3Cu }, { 0x105Cu, 0x0000u, 0x03020100u }, { 0x1060u, 0x0000u, 0x08060504u },
    { 0x1070u, 0x0000u, 0x000F0904u }, { 0x1074u, 0x0000u, 0x000F0904u }, { 0x1080u, 0x0000u, 0x00000000u },
    { 0x1084u, 0x0000u, 0x0A000010u }, { 0x1088u, 0x0000u, 0x00064000u }, { 0x108Cu, 0x0000u, 0x14000020u },
    { 0x1090u, 0x0000u, 0x000C8000u }, { 0x1094u, 0x0000u, 0x28000040u }, { 0x1098u, 0x0000u, 0x00194000u },
    { 0x109Cu, 0x0000u, 0x50800080u }, { 0x10A0u, 0x0000u, 0x0032C000u }, { 0x10A4u, 0x0000u, 0xA1000100u },
    { 0x10A8u, 0x0000u, 0x00658000u }, { 0x10ACu, 0x0000u, 0x42800200u }, { 0x10B0u, 0x0000u, 0x00CB0001u },
    { 0x10B4u, 0x0000u, 0x85000400u }, { 0x10B8u, 0x0000u, 0x01964002u }, { 0x10BCu, 0x0000u, 0x0A000800u },
    { 0x10C0u, 0x0000u, 0x032C8005u }, { 0x10C4u, 0x0000u, 0x14001000u }, { 0x10C8u, 0x0000u, 0x0659400Au },
    { 0x10CCu, 0x0000u, 0x28802000u }, { 0x10D0u, 0x0000u, 0x0CB2C014u }, { 0x10D4u, 0x0000u, 0x51004000u },
    { 0x10D8u, 0x0000u, 0x1965C028u }, { 0x10DCu, 0x0000u, 0xA2808000u }, { 0x10E0u, 0x0000u, 0x32CBC050u },
    { 0x1700u, 0x0000u, 0x00040001u }, { 0x1704u, 0x0000u, 0x00240009u }, { 0x1708u, 0x0000u, 0x00040001u },
    { 0x170Cu, 0x0000u, 0x00240009u }, { 0x1710u, 0x0000u, 0x00040001u }, { 0x1714u, 0x0000u, 0x00240009u },
    { 0x1718u, 0x0000u, 0x00000000u }, { 0x171Cu, 0x0000u, 0x30283C30u }, { 0x1720u, 0x0000u, 0x30283C30u },
    { 0x1724u, 0x0000u, 0x30283C30u }, { 0x1728u, 0x0000u, 0x201C2A24u }, { 0x1730u, 0x0000u, 0x0002AEABu },
    { 0x1740u, 0x0000u, 0x00040001u }, { 0x1744u, 0x0000u, 0x002D0024u }, { 0x1748u, 0x0000u, 0x00000000u },
    { 0x174Cu, 0x0000u, 0x00000000u }, { 0x1750u, 0x0000u, 0x00101010u }, { 0x1754u, 0x0000u, 0x00141516u },
    { 0x1758u, 0x0000u, 0x00101214u }, { 0x1760u, 0x0000u, 0x00000306u }, { 0x1764u, 0x0000u, 0x08014020u },
    { 0x1768u, 0x0000u, 0x00070004u }, { 0x176Cu, 0x0000u, 0x00140014u }, { 0x1770u, 0x0000u, 0x08030032u },
    { 0x1774u, 0x0000u, 0x04004004u }, { 0x1778u, 0x0000u, 0x00000002u }, { 0x177Cu, 0x0000u, 0x00010000u },
    { 0x1800u, 0x0000u, 0x00000000u }, { 0x1804u, 0x0000u, 0x00000000u }, { 0x1808u, 0x0000u, 0x00000000u },
    { 0x180Cu, 0x0000u, 0x00000000u }, { 0x1810u, 0x0000u, 0x00000000u }, { 0x1814u, 0x0000u, 0x00000000u },
    { 0x1818u, 0x0000u, 0x00000000u }, { 0x181Cu, 0x0000u, 0x00000000u }, { 0x1820u, 0x0000u, 0x00000000u },
    { 0x1824u, 0x0000u, 0x00000000u }, { 0x1828u, 0x0000u, 0x00000000u }, { 0x182Cu, 0x0000u, 0x00000000u },
    { 0x1830u, 0x0000u, 0x00000000u }, { 0x1834u, 0x0000u, 0x00000000u }, { 0x1838u, 0x0000u, 0x00000000u },
    { 0x183Cu, 0x0000u, 0x00000000u }, { 0x1840u, 0x0000u, 0x00000000u }, { 0x1844u, 0x0000u, 0x00000000u },
    { 0x1848u, 0x0000u, 0x00000000u }, { 0x184Cu, 0x0000u, 0x00000000u }, { 0x1850u, 0x0000u, 0x00000000u },
    { 0x1854u, 0x0000u, 0x00000000u }, { 0x1858u, 0x0000u, 0x00000000u }, { 0x185Cu, 0x0000u, 0x00000000u },
    { 0x1860u, 0x0000u, 0x00000000u }, { 0x1864u, 0x0000u, 0x00000000u }, { 0x1868u, 0x0000u, 0x00000000u },
    { 0x186Cu, 0x0000u, 0x00000000u }, { 0x1870u, 0x0000u, 0x00000000u }, { 0x1874u, 0x0000u, 0x00000000u },
    { 0x1878u, 0x0000u, 0x00000000u }, { 0x187Cu, 0x0000u, 0x00000000u }, { 0x1880u, 0x0000u, 0x00000000u },
    { 0x1884u, 0x0000u, 0x00000000u }, { 0x1888u, 0x0000u, 0x00000000u }, { 0x188Cu, 0x0000u, 0x00000000u },
    { 0x1890u, 0x0000u, 0x00000000u }, { 0x1894u, 0x0000u, 0x00000000u }, { 0x1898u, 0x0000u, 0x00000000u },
    { 0x189Cu, 0x0000u, 0x00000000u }, { 0x18A0u, 0x0000u, 0x00000000u }, { 0x18A4u, 0x0000u, 0x00000000u },
    { 0x18A8u, 0x0000u, 0x00000000u }, { 0x18ACu, 0x0000u, 0x00000000u }, { 0x18B0u, 0x0000u, 0x00000000u },
    { 0x18B4u, 0x0000u, 0x00000000u }, { 0x18B8u, 0x0000u, 0x00000000u }, { 0x18BCu, 0x0000u, 0x00000000u },
    { 0x18C0u, 0x0000u, 0x00000000u }, { 0x18C4u, 0x0000u, 0x00000000u }, { 0x18C8u, 0x0000u, 0x00000000u },
    { 0x18CCu, 0x0000u, 0x00000000u }, { 0x1900u, 0x0000u, 0x0000000Eu }, { 0x1904u, 0x0000u, 0x00000012u },
    { 0x1908u, 0x0000u, 0x00000016u }, { 0x190Cu, 0x0000u, 0x0000001Cu }, { 0x1910u, 0x0000u, 0x00000024u },
    { 0x1914u, 0x0000u, 0x0000002Du }, { 0x1918u, 0x0000u, 0x00000039u }, { 0x191Cu, 0x0000u, 0x00000048u },
    { 0x1920u, 0x0000u, 0x0000005Bu }, { 0x1924u, 0x0000u, 0x00000073u }, { 0x1928u, 0x0000u, 0x00000091u },
    { 0x192Cu, 0x0000u, 0x000000B6u }, { 0x1930u, 0x0000u, 0x000000E6u }, { 0x1934u, 0x0000u, 0x00000122u },
    { 0x1938u, 0x0000u, 0x0000016Du }, { 0x193Cu, 0x0000u, 0x000001CCu }, { 0x1940u, 0x0000u, 0x00000244u },
    { 0x1944u, 0x0000u, 0x000002DBu }, { 0x1948u, 0x0000u, 0x00000399u }, { 0x194Cu, 0x0000u, 0x00000489u },
    { 0x1950u, 0x0000u, 0x000005B6u }, { 0x1954u, 0x0000u, 0x00000733u }, { 0x1958u, 0x0000u, 0x00000912u },
    { 0x195Cu, 0x0000u, 0x00000B6Du }, { 0x1960u, 0x0000u, 0x00000E66u }, { 0x1964u, 0x0000u, 0x00001224u },
    { 0x1968u, 0x0000u, 0x000016DBu }, { 0x196Cu, 0x0000u, 0x00001CCCu }, { 0x1970u, 0x0000u, 0x00002449u },
    { 0x1974u, 0x0000u, 0x00002DB7u }, { 0x1978u, 0x0000u, 0x00003999u }, { 0x197Cu, 0x0000u, 0x00004892u },
    { 0x1980u, 0x0000u, 0x00005B6Fu }, { 0x1984u, 0x0000u, 0x00007333u }, { 0x1988u, 0x0000u, 0x00009124u },
    { 0x198Cu, 0x0000u, 0x0000B6DEu }, { 0x1990u, 0x0000u, 0x0000E666u }, { 0x1994u, 0x0000u, 0x00012249u },
    { 0x1998u, 0x0000u, 0x00016DBCu }, { 0x199Cu, 0x0000u, 0x0001CCCCu }, { 0x19A0u, 0x0000u, 0x00024492u },
    { 0x19A4u, 0x0000u, 0x0002DB79u }, { 0x19A8u, 0x0000u, 0x00039999u }, { 0x19ACu, 0x0000u, 0x00048924u },
    { 0x19B0u, 0x0000u, 0x0005B6F2u }, { 0x19B4u, 0x0000u, 0x00073333u }, { 0x19B8u, 0x0000u, 0x00091249u },
    { 0x19BCu, 0x0000u, 0x000B6DE5u }, { 0x19C0u, 0x0000u, 0x000E6666u }, { 0x19C4u, 0x0000u, 0x00122492u },
    { 0x19C8u, 0x0000u, 0x0016DBCBu }, { 0x19CCu, 0x0000u, 0x001CCCCCu }, { 0x2000u, 0x0000u, 0x00000001u },
    { 0x2004u, 0x0000u, 0x00000000u }, { 0x2008u, 0x0000u, 0x00000000u }, { 0x200Cu, 0x0000u, 0x00000000u },
    { 0x2010u, 0x0000u, 0x00000000u }, { 0x2014u, 0x0000u, 0x00000000u }, { 0x2018u, 0x0000u, 0x00000000u },
    { 0x201Cu, 0x0000u, 0x00000000u }, { 0x2020u, 0x0000u, 0x00000000u }, { 0x2024u, 0x0000u, 0x00000000u },
    { 0x2028u, 0x0000u, 0x00000000u }, { 0x202Cu, 0x0000u, 0x00000000u }, { 0x2030u, 0x0000u, 0x00000000u },
    { 0x2034u, 0x0000u, 0x00000000u }, { 0x2038u, 0x0000u, 0x00000000u }, { 0x203Cu, 0x0000u, 0x00000000u },
    { 0x2040u, 0x0000u, 0x00000000u }, { 0x2044u, 0x0000u, 0x00000000u }, { 0x2048u, 0x0000u, 0x00000000u },
    { 0x204Cu, 0x0000u, 0x00000000u }, { 0x2050u, 0x0000u, 0x00000000u }, { 0x2054u, 0x0000u, 0x00000000u },
    { 0x2058u, 0x0000u, 0x00000000u }, { 0x205Cu, 0x0000u, 0x00000000u }, { 0x2060u, 0x0000u, 0x00000000u },
    { 0x2064u, 0x0000u, 0x00000000u }, { 0x2068u, 0x0000u, 0x00000000u }, { 0x206Cu, 0x0000u, 0x00000000u },
    { 0x2070u, 0x0000u, 0x00000000u }, { 0x2074u, 0x0000u, 0x00000000u }, { 0x2078u, 0x0000u, 0x00000000u },
    { 0x207Cu, 0x0000u, 0x00000000u }, { 0x2080u, 0x0000u, 0x00000000u }, { 0x2084u, 0x0000u, 0x00000000u },
    { 0x2088u, 0x0000u, 0x00000000u }, { 0x208Cu, 0x0000u, 0x00000000u }, { 0x2090u, 0x0000u, 0x00000000u },
    { 0x2094u, 0x0000u, 0x00000000u }, { 0x2098u, 0x0000u, 0x00000000u }, { 0x209Cu, 0x0000u, 0x00000000u },
    { 0x20A0u, 0x0000u, 0x00000000u }, { 0x20A4u, 0x0000u, 0x00000000u }, { 0x20A8u, 0x0000u, 0x00000000u },
    { 0x20ACu, 0x0000u, 0x00000000u }, { 0x20B0u, 0x0000u, 0x00000000u }, { 0x20B4u, 0x0000u, 0x00000000u },
    { 0x20B8u, 0x0000u, 0x00000000u }, { 0x20BCu, 0x0000u, 0x00000000u }, { 0x20C0u, 0x0000u, 0x00000000u },
    { 0x20C4u, 0x0000u, 0x00000000u }, { 0x20C8u, 0x0000u, 0x00000000u }, { 0x20CCu, 0x0000u, 0x002C001Cu },
    { 0x20D0u, 0x0000u, 0x00000048u }, { 0x20D4u, 0x0000u, 0x00400019u }, { 0x20D8u, 0x0000u, 0x00400019u },
    { 0x20DCu, 0x0000u, 0x00640046u }, { 0x20E0u, 0x0000u, 0x00640046u }, { 0x20E4u, 0x0000u, 0x00141516u },
    { 0x20E8u, 0x0000u, 0x00131415u }, { 0x20ECu, 0x0000u, 0x00121314u }, { 0x20F0u, 0x0000u, 0x00101010u },
    { 0x20F4u, 0x0000u, 0x00000000u }, { 0x20F8u, 0x0000u, 0x00000000u }, { 0x20FCu, 0x0000u, 0x00000000u },
    { 0x2100u, 0x0000u, 0x00000000u }, { 0x2104u, 0x0000u, 0x00000000u }, { 0x2108u, 0x0000u, 0x00000000u },
    { 0x210Cu, 0x0000u, 0x00000000u }, { 0x2110u, 0x0000u, 0x00000000u }, { 0x2114u, 0x0000u, 0x00000000u },
    { 0x2118u, 0x0000u, 0x00000000u }, { 0x211Cu, 0x0000u, 0x0008000Au }, { 0x2120u, 0x0000u, 0x0019000Fu },
    { 0x2124u, 0x0000u, 0x00280019u }, { 0x2128u, 0x0000u, 0x00280019u }, { 0x212Cu, 0x0000u, 0x00640046u },
    { 0x2130u, 0x0000u, 0x00640046u }, { 0x2134u, 0x0000u, 0x10101010u }, { 0x2138u, 0x0000u, 0x00101010u },
    { 0x213Cu, 0x0000u, 0x00101010u }, { 0x2140u, 0x0000u, 0x00101010u }, { 0x2144u, 0x0000u, 0x00000000u },
    { 0x2148u, 0x0000u, 0x00000000u }, { 0x214Cu, 0x0000u, 0x00000000u }, { 0x2150u, 0x0000u, 0x00000000u },
    { 0x2154u, 0x0000u, 0x00000000u }, { 0x2158u, 0x0000u, 0x00000000u }, { 0x215Cu, 0x0000u, 0x00000000u },
    { 0x2160u, 0x0000u, 0x00000000u }, { 0x2164u, 0x0000u, 0x00000000u }, { 0x2168u, 0x0000u, 0x00000000u },
    { 0x216Cu, 0x0000u, 0x00000000u }, { 0x2170u, 0x0000u, 0x00000000u }, { 0x2174u, 0x0000u, 0x00000000u },
    { 0x2178u, 0x0000u, 0x00000000u }, { 0x217Cu, 0x0000u, 0x00000000u }, { 0x2180u, 0x0000u, 0x00000000u },
    { 0x2184u, 0x0000u, 0x00000000u }, { 0x2188u, 0x0000u, 0x00000000u }, { 0x218Cu, 0x0000u, 0x00000000u },
    { 0x2190u, 0x0000u, 0x00000000u }, { 0x2194u, 0x0000u, 0x00000000u }, { 0x2198u, 0x0000u, 0x00000000u },
    { 0x219Cu, 0x0000u, 0x00000000u }, { 0x21A0u, 0x0000u, 0x00000000u }, { 0x21A4u, 0x0000u, 0x00000000u },
    { 0x21A8u, 0x0000u, 0x00000000u }, { 0x21ACu, 0x0000u, 0x00000000u }, { 0x21B0u, 0x0000u, 0x00000000u },
    { 0x21B4u, 0x0000u, 0x00000000u }, { 0x21B8u, 0x0000u, 0x00000000u }, { 0x21BCu, 0x0000u, 0x00000000u },
    { 0x21C0u, 0x0000u, 0x00000000u }, { 0x21C4u, 0x0000u, 0x00000000u }, { 0x21C8u, 0x0000u, 0x00000000u },
    { 0x21CCu, 0x0000u, 0x00000000u }, { 0x21D0u, 0x0000u, 0x00000000u }, { 0x21D4u, 0x0000u, 0x00000000u },
    { 0x21D8u, 0x0000u, 0x00000000u }, { 0x21DCu, 0x0000u, 0x00000000u }, { 0x21E0u, 0x0000u, 0x00000000u },
    { 0x21E4u, 0x0000u, 0x00000000u }, { 0x2200u, 0x0000u, 0x2FBE3333u }, { 0x2204u, 0x0000u, 0x2FBE4189u },
    { 0x2208u, 0x0000u, 0x2FBE3333u }, { 0x220Cu, 0x0000u, 0x2FBE4189u }, { 0x2210u, 0x0000u, 0x2CA42FBEu },
    { 0x2214u, 0x0000u, 0x2CA43C79u }, { 0x2218u, 0x0000u, 0x2CA42FBEu }, { 0x221Cu, 0x0000u, 0x2CA43C79u },
    { 0x2220u, 0x0000u, 0x3C794189u }, { 0x2224u, 0x0000u, 0x3C7951ECu }, { 0x2228u, 0x0000u, 0x3C794189u },
    { 0x222Cu, 0x0000u, 0x3C7951ECu }, { 0x2230u, 0x0000u, 0x2CA42FBEu }, { 0x2234u, 0x0000u, 0x2CA43C79u },
    { 0x2238u, 0x0000u, 0x2CA42FBEu }, { 0x223Cu, 0x0000u, 0x2CA43C79u }, { 0x2240u, 0x0000u, 0x2FBE3333u },
    { 0x2244u, 0x0000u, 0x2FBE4189u }, { 0x2248u, 0x0000u, 0x2FBE3333u }, { 0x224Cu, 0x0000u, 0x2FBE4189u },
    { 0x2250u, 0x0000u, 0x2CA42FBEu }, { 0x2254u, 0x0000u, 0x2CA43C79u }, { 0x2258u, 0x0000u, 0x2CA42FBEu },
    { 0x225Cu, 0x0000u, 0x2CA43C79u }, { 0x2260u, 0x0000u, 0x3C794189u }, { 0x2264u, 0x0000u, 0x3C7951ECu },
    { 0x2268u, 0x0000u, 0x3C794189u }, { 0x226Cu, 0x0000u, 0x3C7951ECu }, { 0x2270u, 0x0000u, 0x2CA42FBEu },
    { 0x2274u, 0x0000u, 0x2CA43C79u }, { 0x2278u, 0x0000u, 0x2CA42FBEu }, { 0x227Cu, 0x0000u, 0x2CA43C79u },
    { 0x2280u, 0x0000u, 0x2B322E8Cu }, { 0x2284u, 0x0000u, 0x2B323A84u }, { 0x2288u, 0x0000u, 0x2B322E8Cu },
    { 0x228Cu, 0x0000u, 0x2B323A84u }, { 0x2290u, 0x0000u, 0x2A4A2B32u }, { 0x2294u, 0x0000u, 0x2A4A37D2u },
    { 0x2298u, 0x0000u, 0x2A4A2B32u }, { 0x229Cu, 0x0000u, 0x2A4A37D2u }, { 0x22A0u, 0x0000u, 0x37D23A84u },
    { 0x22A4u, 0x0000u, 0x37D24AE6u }, { 0x22A8u, 0x0000u, 0x37D23A84u }, { 0x22ACu, 0x0000u, 0x37D24AE6u },
    { 0x22B0u, 0x0000u, 0x2A4A2B32u }, { 0x22B4u, 0x0000u, 0x2A4A37D2u }, { 0x22B8u, 0x0000u, 0x2A4A2B32u },
    { 0x22BCu, 0x0000u, 0x2A4A37D2u }, { 0x22C0u, 0x0000u, 0x2B322E8Cu }, { 0x22C4u, 0x0000u, 0x2B323A84u },
    { 0x22C8u, 0x0000u, 0x2B322E8Cu }, { 0x22CCu, 0x0000u, 0x2B323A84u }, { 0x22D0u, 0x0000u, 0x2A4A2B32u },
    { 0x22D4u, 0x0000u, 0x2A4A37D2u }, { 0x22D8u, 0x0000u, 0x2A4A2B32u }, { 0x22DCu, 0x0000u, 0x2A4A37D2u },
    { 0x22E0u, 0x0000u, 0x37D23A84u }, { 0x22E4u, 0x0000u, 0x37D24AE6u }, { 0x22E8u, 0x0000u, 0x37D23A84u },
    { 0x22ECu, 0x0000u, 0x37D24AE6u }, { 0x22F0u, 0x0000u, 0x2A4A2B32u }, { 0x22F4u, 0x0000u, 0x2A4A37D2u },
    { 0x22F8u, 0x0000u, 0x2A4A2B32u }, { 0x22FCu, 0x0000u, 0x2A4A37D2u }, { 0x2300u, 0x0000u, 0x25CB2762u },
    { 0x2304u, 0x0000u, 0x25CB31A6u }, { 0x2308u, 0x0000u, 0x25CB2762u }, { 0x230Cu, 0x0000u, 0x25CB31A6u },
    { 0x2310u, 0x0000u, 0x22EF25CBu }, { 0x2314u, 0x0000u, 0x22EF2ED1u }, { 0x2318u, 0x0000u, 0x22EF25CBu },
    { 0x231Cu, 0x0000u, 0x22EF2ED1u }, { 0x2320u, 0x0000u, 0x2ED131A6u }, { 0x2324u, 0x0000u, 0x2ED13E6Au },
    { 0x2328u, 0x0000u, 0x2ED131A6u }, { 0x232Cu, 0x0000u, 0x2ED13E6Au }, { 0x2330u, 0x0000u, 0x22EF25CBu },
    { 0x2334u, 0x0000u, 0x22EF2ED1u }, { 0x2338u, 0x0000u, 0x22EF25CBu }, { 0x233Cu, 0x0000u, 0x22EF2ED1u },
    { 0x2340u, 0x0000u, 0x25CB2762u }, { 0x2344u, 0x0000u, 0x25CB31A6u }, { 0x2348u, 0x0000u, 0x25CB2762u },
    { 0x234Cu, 0x0000u, 0x25CB31A6u }, { 0x2350u, 0x0000u, 0x22EF25CBu }, { 0x2354u, 0x0000u, 0x22EF2ED1u },
    { 0x2358u, 0x0000u, 0x22EF25CBu }, { 0x235Cu, 0x0000u, 0x22EF2ED1u }, { 0x2360u, 0x0000u, 0x2ED131A6u },
    { 0x2364u, 0x0000u, 0x2ED13E6Au }, { 0x2368u, 0x0000u, 0x2ED131A6u }, { 0x236Cu, 0x0000u, 0x2ED13E6Au },
    { 0x2370u, 0x0000u, 0x22EF25CBu }, { 0x2374u, 0x0000u, 0x22EF2ED1u }, { 0x2378u, 0x0000u, 0x22EF25CBu },
    { 0x237Cu, 0x0000u, 0x22EF2ED1u }, { 0x2380u, 0x0000u, 0x22E32492u }, { 0x2384u, 0x0000u, 0x22E32ED0u },
    { 0x2388u, 0x0000u, 0x22E32492u }, { 0x238Cu, 0x0000u, 0x22E32ED0u }, { 0x2390u, 0x0000u, 0x202422E3u },
    { 0x2394u, 0x0000u, 0x20242BFBu }, { 0x2398u, 0x0000u, 0x202422E3u }, { 0x239Cu, 0x0000u, 0x20242BFBu },
    { 0x23A0u, 0x0000u, 0x2BFB2ED0u }, { 0x23A4u, 0x0000u, 0x2BFB3A41u }, { 0x23A8u, 0x0000u, 0x2BFB2ED0u },
    { 0x23ACu, 0x0000u, 0x2BFB3A41u }, { 0x23B0u, 0x0000u, 0x202422E3u }, { 0x23B4u, 0x0000u, 0x20242BFBu },
    { 0x23B8u, 0x0000u, 0x202422E3u }, { 0x23BCu, 0x0000u, 0x20242BFBu }, { 0x23C0u, 0x0000u, 0x22E32492u },
    { 0x23C4u, 0x0000u, 0x22E32ED0u }, { 0x23C8u, 0x0000u, 0x22E32492u }, { 0x23CCu, 0x0000u, 0x22E32ED0u },
    { 0x23D0u, 0x0000u, 0x202422E3u }, { 0x23D4u, 0x0000u, 0x20242BFBu }, { 0x23D8u, 0x0000u, 0x202422E3u },
    { 0x23DCu, 0x0000u, 0x20242BFBu }, { 0x23E0u, 0x0000u, 0x2BFB2ED0u }, { 0x23E4u, 0x0000u, 0x2BFB3A41u },
    { 0x23E8u, 0x0000u, 0x2BFB2ED0u }, { 0x23ECu, 0x0000u, 0x2BFB3A41u }, { 0x23F0u, 0x0000u, 0x202422E3u },
    { 0x23F4u, 0x0000u, 0x20242BFBu }, { 0x23F8u, 0x0000u, 0x202422E3u }, { 0x23FCu, 0x0000u, 0x20242BFBu },
    { 0x2400u, 0x0000u, 0x1E3C2000u }, { 0x2404u, 0x0000u, 0x1E3C28F6u }, { 0x2408u, 0x0000u, 0x1E3C2000u },
    { 0x240Cu, 0x0000u, 0x1E3C28F6u }, { 0x2410u, 0x0000u, 0x1CB21E3Cu }, { 0x2414u, 0x0000u, 0x1CB22631u },
    { 0x2418u, 0x0000u, 0x1CB21E3Cu }, { 0x241Cu, 0x0000u, 0x1CB22631u }, { 0x2420u, 0x0000u, 0x263128F6u },
    { 0x2424u, 0x0000u, 0x26313367u }, { 0x2428u, 0x0000u, 0x263128F6u }, { 0x242Cu, 0x0000u, 0x26313367u },
    { 0x2430u, 0x0000u, 0x1CB21E3Cu }, { 0x2434u, 0x0000u, 0x1CB22631u }, { 0x2438u, 0x0000u, 0x1CB21E3Cu },
    { 0x243Cu, 0x0000u, 0x1CB22631u }, { 0x2440u, 0x0000u, 0x1E3C2000u }, { 0x2444u, 0x0000u, 0x1E3C28F6u },
    { 0x2448u, 0x0000u, 0x1E3C2000u }, { 0x244Cu, 0x0000u, 0x1E3C28F6u }, { 0x2450u, 0x0000u, 0x1CB21E3Cu },
    { 0x2454u, 0x0000u, 0x1CB22631u }, { 0x2458u, 0x0000u, 0x1CB21E3Cu }, { 0x245Cu, 0x0000u, 0x1CB22631u },
    { 0x2460u, 0x0000u, 0x263128F6u }, { 0x2464u, 0x0000u, 0x26313367u }, { 0x2468u, 0x0000u, 0x263128F6u },
    { 0x246Cu, 0x0000u, 0x26313367u }, { 0x2470u, 0x0000u, 0x1CB21E3Cu }, { 0x2474u, 0x0000u, 0x1CB22631u },
    { 0x2478u, 0x0000u, 0x1CB21E3Cu }, { 0x247Cu, 0x0000u, 0x1CB22631u }, { 0x2480u, 0x0000u, 0x1AAE1C72u },
    { 0x2484u, 0x0000u, 0x1AAE239Eu }, { 0x2488u, 0x0000u, 0x1AAE1C72u }, { 0x248Cu, 0x0000u, 0x1AAE239Eu },
    { 0x2490u, 0x0000u, 0x191C1AAEu }, { 0x2494u, 0x0000u, 0x191C21C0u }, { 0x2498u, 0x0000u, 0x191C1AAEu },
    { 0x249Cu, 0x0000u, 0x191C21C0u }, { 0x24A0u, 0x0000u, 0x21C0239Eu }, { 0x24A4u, 0x0000u, 0x21C02D32u },
    { 0x24A8u, 0x0000u, 0x21C0239Eu }, { 0x24ACu, 0x0000u, 0x21C02D32u }, { 0x24B0u, 0x0000u, 0x191C1AAEu },
    { 0x24B4u, 0x0000u, 0x191C21C0u }, { 0x24B8u, 0x0000u, 0x191C1AAEu }, { 0x24BCu, 0x0000u, 0x191C21C0u },
    { 0x24C0u, 0x0000u, 0x1AAE1C72u }, { 0x24C4u, 0x0000u, 0x1AAE239Eu }, { 0x24C8u, 0x0000u, 0x1AAE1C72u },
    { 0x24CCu, 0x0000u, 0x1AAE239Eu }, { 0x24D0u, 0x0000u, 0x191C1AAEu }, { 0x24D4u, 0x0000u, 0x191C21C0u },
    { 0x24D8u, 0x0000u, 0x191C1AAEu }, { 0x24DCu, 0x0000u, 0x191C21C0u }, { 0x24E0u, 0x0000u, 0x21C0239Eu },
    { 0x24E4u, 0x0000u, 0x21C02D32u }, { 0x24E8u, 0x0000u, 0x21C0239Eu }, { 0x24ECu, 0x0000u, 0x21C02D32u },
    { 0x24F0u, 0x0000u, 0x191C1AAEu }, { 0x24F4u, 0x0000u, 0x191C21C0u }, { 0x24F8u, 0x0000u, 0x191C1AAEu },
    { 0x24FCu, 0x0000u, 0x191C21C0u }, { 0x2500u, 0x0000u, 0x00BE0033u }, { 0x2504u, 0x0000u, 0x00BE0089u },
    { 0x2508u, 0x0000u, 0x00BE0033u }, { 0x250Cu, 0x0000u, 0x00BE0089u }, { 0x2510u, 0x0000u, 0x00A400BEu },
    { 0x2514u, 0x0000u, 0x00A40079u }, { 0x2518u, 0x0000u, 0x00A400BEu }, { 0x251Cu, 0x0000u, 0x00A40079u },
    { 0x2520u, 0x0000u, 0x00790089u }, { 0x2524u, 0x0000u, 0x007900ECu }, { 0x2528u, 0x0000u, 0x00790089u },
    { 0x252Cu, 0x0000u, 0x007900ECu }, { 0x2530u, 0x0000u, 0x00A400BEu }, { 0x2534u, 0x0000u, 0x00A40079u },
    { 0x2538u, 0x0000u, 0x00A400BEu }, { 0x253Cu, 0x0000u, 0x00A40079u }, { 0x2540u, 0x0000u, 0x00BE0033u },
    { 0x2544u, 0x0000u, 0x00BE0089u }, { 0x2548u, 0x0000u, 0x00BE0033u }, { 0x254Cu, 0x0000u, 0x00BE0089u },
    { 0x2550u, 0x0000u, 0x00A400BEu }, { 0x2554u, 0x0000u, 0x00A40079u }, { 0x2558u, 0x0000u, 0x00A400BEu },
    { 0x255Cu, 0x0000u, 0x00A40079u }, { 0x2560u, 0x0000u, 0x00790089u }, { 0x2564u, 0x0000u, 0x007900ECu },
    { 0x2568u, 0x0000u, 0x00790089u }, { 0x256Cu, 0x0000u, 0x007900ECu }, { 0x2570u, 0x0000u, 0x00A400BEu },
    { 0x2574u, 0x0000u, 0x00A40079u }, { 0x2578u, 0x0000u, 0x00A400BEu }, { 0x257Cu, 0x0000u, 0x00A40079u },
    { 0x2580u, 0x0000u, 0x0032008Cu }, { 0x2584u, 0x0000u, 0x00320084u }, { 0x2588u, 0x0000u, 0x0032008Cu },
    { 0x258Cu, 0x0000u, 0x00320084u }, { 0x2590u, 0x0000u, 0x004A0032u }, { 0x2594u, 0x0000u, 0x004A00D2u },
    { 0x2598u, 0x0000u, 0x004A0032u }, { 0x259Cu, 0x0000u, 0x004A00D2u }, { 0x25A0u, 0x0000u, 0x00D20084u },
    { 0x25A4u, 0x0000u, 0x00D200E6u }, { 0x25A8u, 0x0000u, 0x00D20084u }, { 0x25ACu, 0x0000u, 0x00D200E6u },
    { 0x25B0u, 0x0000u, 0x004A0032u }, { 0x25B4u, 0x0000u, 0x004A00D2u }, { 0x25B8u, 0x0000u, 0x004A0032u },
    { 0x25BCu, 0x0000u, 0x004A00D2u }, { 0x25C0u, 0x0000u, 0x0032008Cu }, { 0x25C4u, 0x0000u, 0x00320084u },
    { 0x25C8u, 0x0000u, 0x0032008Cu }, { 0x25CCu, 0x0000u, 0x00320084u }, { 0x25D0u, 0x0000u, 0x004A0032u },
    { 0x25D4u, 0x0000u, 0x004A00D2u }, { 0x25D8u, 0x0000u, 0x004A0032u }, { 0x25DCu, 0x0000u, 0x004A00D2u },
    { 0x25E0u, 0x0000u, 0x00D20084u }, { 0x25E4u, 0x0000u, 0x00D200E6u }, { 0x25E8u, 0x0000u, 0x00D20084u },
    { 0x25ECu, 0x0000u, 0x00D200E6u }, { 0x25F0u, 0x0000u, 0x004A0032u }, { 0x25F4u, 0x0000u, 0x004A00D2u },
    { 0x25F8u, 0x0000u, 0x004A0032u }, { 0x25FCu, 0x0000u, 0x004A00D2u }, { 0x2600u, 0x0000u, 0x00CB0062u },
    { 0x2604u, 0x0000u, 0x00CB00A6u }, { 0x2608u, 0x0000u, 0x00CB0062u }, { 0x260Cu, 0x0000u, 0x00CB00A6u },
    { 0x2610u, 0x0000u, 0x00EF00CBu }, { 0x2614u, 0x0000u, 0x00EF00D1u }, { 0x2618u, 0x0000u, 0x00EF00CBu },
    { 0x261Cu, 0x0000u, 0x00EF00D1u }, { 0x2620u, 0x0000u, 0x00D100A6u }, { 0x2624u, 0x0000u, 0x00D1006Au },
    { 0x2628u, 0x0000u, 0x00D100A6u }, { 0x262Cu, 0x0000u, 0x00D1006Au }, { 0x2630u, 0x0000u, 0x00EF00CBu },
    { 0x2634u, 0x0000u, 0x00EF00D1u }, { 0x2638u, 0x0000u, 0x00EF00CBu }, { 0x263Cu, 0x0000u, 0x00EF00D1u },
    { 0x2640u, 0x0000u, 0x00CB0062u }, { 0x2644u, 0x0000u, 0x00CB00A6u }, { 0x2648u, 0x0000u, 0x00CB0062u },
    { 0x264Cu, 0x0000u, 0x00CB00A6u }, { 0x2650u, 0x0000u, 0x00EF00CBu }, { 0x2654u, 0x0000u, 0x00EF00D1u },
    { 0x2658u, 0x0000u, 0x00EF00CBu }, { 0x265Cu, 0x0000u, 0x00EF00D1u }, { 0x2660u, 0x0000u, 0x00D100A6u },
    { 0x2664u, 0x0000u, 0x00D1006Au }, { 0x2668u, 0x0000u, 0x00D100A6u }, { 0x266Cu, 0x0000u, 0x00D1006Au },
    { 0x2670u, 0x0000u, 0x00EF00CBu }, { 0x2674u, 0x0000u, 0x00EF00D1u }, { 0x2678u, 0x0000u, 0x00EF00CBu },
    { 0x267Cu, 0x0000u, 0x00EF00D1u }, { 0x2680u, 0x0000u, 0x00E30092u }, { 0x2684u, 0x0000u, 0x00E300D0u },
    { 0x2688u, 0x0000u, 0x00E30092u }, { 0x268Cu, 0x0000u, 0x00E300D0u }, { 0x2690u, 0x0000u, 0x002400E3u },
    { 0x2694u, 0x0000u, 0x002400FBu }, { 0x2698u, 0x0000u, 0x002400E3u }, { 0x269Cu, 0x0000u, 0x002400FBu },
    { 0x26A0u, 0x0000u, 0x00FB00D0u }, { 0x26A4u, 0x0000u, 0x00FB0041u }, { 0x26A8u, 0x0000u, 0x00FB00D0u },
    { 0x26ACu, 0x0000u, 0x00FB0041u }, { 0x26B0u, 0x0000u, 0x002400E3u }, { 0x26B4u, 0x0000u, 0x002400FBu },
    { 0x26B8u, 0x0000u, 0x002400E3u }, { 0x26BCu, 0x0000u, 0x002400FBu }, { 0x26C0u, 0x0000u, 0x00E30092u },
    { 0x26C4u, 0x0000u, 0x00E300D0u }, { 0x26C8u, 0x0000u, 0x00E30092u }, { 0x26CCu, 0x0000u, 0x00E300D0u },
    { 0x26D0u, 0x0000u, 0x002400E3u }, { 0x26D4u, 0x0000u, 0x002400FBu }, { 0x26D8u, 0x0000u, 0x002400E3u },
    { 0x26DCu, 0x0000u, 0x002400FBu }, { 0x26E0u, 0x0000u, 0x00FB00D0u }, { 0x26E4u, 0x0000u, 0x00FB0041u },
    { 0x26E8u, 0x0000u, 0x00FB00D0u }, { 0x26ECu, 0x0000u, 0x00FB0041u }, { 0x26F0u, 0x0000u, 0x002400E3u },
    { 0x26F4u, 0x0000u, 0x002400FBu }, { 0x26F8u, 0x0000u, 0x002400E3u }, { 0x26FCu, 0x0000u, 0x002400FBu },
    { 0x2700u, 0x0000u, 0x003C0000u }, { 0x2704u, 0x0000u, 0x003C00F6u }, { 0x2708u, 0x0000u, 0x003C0000u },
    { 0x270Cu, 0x0000u, 0x003C00F6u }, { 0x2710u, 0x0000u, 0x00B2003Cu }, { 0x2714u, 0x0000u, 0x00B20031u },
    { 0x2718u, 0x0000u, 0x00B2003Cu }, { 0x271Cu, 0x0000u, 0x00B20031u }, { 0x2720u, 0x0000u, 0x003100F6u },
    { 0x2724u, 0x0000u, 0x00310067u }, { 0x2728u, 0x0000u, 0x003100F6u }, { 0x272Cu, 0x0000u, 0x00310067u },
    { 0x2730u, 0x0000u, 0x00B2003Cu }, { 0x2734u, 0x0000u, 0x00B20031u }, { 0x2738u, 0x0000u, 0x00B2003Cu },
    { 0x273Cu, 0x0000u, 0x00B20031u }, { 0x2740u, 0x0000u, 0x003C0000u }, { 0x2744u, 0x0000u, 0x003C00F6u },
    { 0x2748u, 0x0000u, 0x003C0000u }, { 0x274Cu, 0x0000u, 0x003C00F6u }, { 0x2750u, 0x0000u, 0x00B2003Cu },
    { 0x2754u, 0x0000u, 0x00B20031u }, { 0x2758u, 0x0000u, 0x00B2003Cu }, { 0x275Cu, 0x0000u, 0x00B20031u },
    { 0x2760u, 0x0000u, 0x003100F6u }, { 0x2764u, 0x0000u, 0x00310067u }, { 0x2768u, 0x0000u, 0x003100F6u },
    { 0x276Cu, 0x0000u, 0x00310067u }, { 0x2770u, 0x0000u, 0x00B2003Cu }, { 0x2774u, 0x0000u, 0x00B20031u },
    { 0x2778u, 0x0000u, 0x00B2003Cu }, { 0x277Cu, 0x0000u, 0x00B20031u }, { 0x2780u, 0x0000u, 0x00AE0072u },
    { 0x2784u, 0x0000u, 0x00AE009Eu }, { 0x2788u, 0x0000u, 0x00AE0072u }, { 0x278Cu, 0x0000u, 0x00AE009Eu },
    { 0x2790u, 0x0000u, 0x001C00AEu }, { 0x2794u, 0x0000u, 0x001C00C0u }, { 0x2798u, 0x0000u, 0x001C00AEu },
    { 0x279Cu, 0x0000u, 0x001C00C0u }, { 0x27A0u, 0x0000u, 0x00C0009Eu }, { 0x27A4u, 0x0000u, 0x00C00032u },
    { 0x27A8u, 0x0000u, 0x00C0009Eu }, { 0x27ACu, 0x0000u, 0x00C00032u }, { 0x27B0u, 0x0000u, 0x001C00AEu },
    { 0x27B4u, 0x0000u, 0x001C00C0u }, { 0x27B8u, 0x0000u, 0x001C00AEu }, { 0x27BCu, 0x0000u, 0x001C00C0u },
    { 0x27C0u, 0x0000u, 0x00AE0072u }, { 0x27C4u, 0x0000u, 0x00AE009Eu }, { 0x27C8u, 0x0000u, 0x00AE0072u },
    { 0x27CCu, 0x0000u, 0x00AE009Eu }, { 0x27D0u, 0x0000u, 0x001C00AEu }, { 0x27D4u, 0x0000u, 0x001C00C0u },
    { 0x27D8u, 0x0000u, 0x001C00AEu }, { 0x27DCu, 0x0000u, 0x001C00C0u }, { 0x27E0u, 0x0000u, 0x00C0009Eu },
    { 0x27E4u, 0x0000u, 0x00C00032u }, { 0x27E8u, 0x0000u, 0x00C0009Eu }, { 0x27ECu, 0x0000u, 0x00C00032u },
    { 0x27F0u, 0x0000u, 0x001C00AEu }, { 0x27F4u, 0x0000u, 0x001C00C0u }, { 0x27F8u, 0x0000u, 0x001C00AEu },
    { 0x27FCu, 0x0000u, 0x001C00C0u }, { 0x2800u, 0x0000u, 0x002F0033u }, { 0x2804u, 0x0000u, 0x002F0041u },
    { 0x2808u, 0x0000u, 0x002F0033u }, { 0x280Cu, 0x0000u, 0x002F0041u }, { 0x2810u, 0x0000u, 0x002C002Fu },
    { 0x2814u, 0x0000u, 0x002C003Cu }, { 0x2818u, 0x0000u, 0x002C002Fu }, { 0x281Cu, 0x0000u, 0x002C003Cu },
    { 0x2820u, 0x0000u, 0x003C0041u }, { 0x2824u, 0x0000u, 0x003C0051u }, { 0x2828u, 0x0000u, 0x003C0041u },
    { 0x282Cu, 0x0000u, 0x003C0051u }, { 0x2830u, 0x0000u, 0x002C002Fu }, { 0x2834u, 0x0000u, 0x002C003Cu },
    { 0x2838u, 0x0000u, 0x002C002Fu }, { 0x283Cu, 0x0000u, 0x002C003Cu }, { 0x2840u, 0x0000u, 0x002F0033u },
    { 0x2844u, 0x0000u, 0x002F0041u }, { 0x2848u, 0x0000u, 0x002F0033u }, { 0x284Cu, 0x0000u, 0x002F0041u },
    { 0x2850u, 0x0000u, 0x002C002Fu }, { 0x2854u, 0x0000u, 0x002C003Cu }, { 0x2858u, 0x0000u, 0x002C002Fu },
    { 0x285Cu, 0x0000u, 0x002C003Cu }, { 0x2860u, 0x0000u, 0x003C0041u }, { 0x2864u, 0x0000u, 0x003C0051u },
    { 0x2868u, 0x0000u, 0x003C0041u }, { 0x286Cu, 0x0000u, 0x003C0051u }, { 0x2870u, 0x0000u, 0x002C002Fu },
    { 0x2874u, 0x0000u, 0x002C003Cu }, { 0x2878u, 0x0000u, 0x002C002Fu }, { 0x287Cu, 0x0000u, 0x002C003Cu },
    { 0x2880u, 0x0000u, 0x002B002Eu }, { 0x2884u, 0x0000u, 0x002B003Au }, { 0x2888u, 0x0000u, 0x002B002Eu },
    { 0x288Cu, 0x0000u, 0x002B003Au }, { 0x2890u, 0x0000u, 0x002A002Bu }, { 0x2894u, 0x0000u, 0x002A0037u },
    { 0x2898u, 0x0000u, 0x002A002Bu }, { 0x289Cu, 0x0000u, 0x002A0037u }, { 0x28A0u, 0x0000u, 0x0037003Au },
    { 0x28A4u, 0x0000u, 0x0037004Au }, { 0x28A8u, 0x0000u, 0x0037003Au }, { 0x28ACu, 0x0000u, 0x0037004Au },
    { 0x28B0u, 0x0000u, 0x002A002Bu }, { 0x28B4u, 0x0000u, 0x002A0037u }, { 0x28B8u, 0x0000u, 0x002A002Bu },
    { 0x28BCu, 0x0000u, 0x002A0037u }, { 0x28C0u, 0x0000u, 0x002B002Eu }, { 0x28C4u, 0x0000u, 0x002B003Au },
    { 0x28C8u, 0x0000u, 0x002B002Eu }, { 0x28CCu, 0x0000u, 0x002B003Au }, { 0x28D0u, 0x0000u, 0x002A002Bu },
    { 0x28D4u, 0x0000u, 0x002A0037u }, { 0x28D8u, 0x0000u, 0x002A002Bu }, { 0x28DCu, 0x0000u, 0x002A0037u },
    { 0x28E0u, 0x0000u, 0x0037003Au }, { 0x28E4u, 0x0000u, 0x0037004Au }, { 0x28E8u, 0x0000u, 0x0037003Au },
    { 0x28ECu, 0x0000u, 0x0037004Au }, { 0x28F0u, 0x0000u, 0x002A002Bu }, { 0x28F4u, 0x0000u, 0x002A0037u },
    { 0x28F8u, 0x0000u, 0x002A002Bu }, { 0x28FCu, 0x0000u, 0x002A0037u }, { 0x2900u, 0x0000u, 0x01250127u },
    { 0x2904u, 0x0000u, 0x01250131u }, { 0x2908u, 0x0000u, 0x01250127u }, { 0x290Cu, 0x0000u, 0x01250131u },
    { 0x2910u, 0x0000u, 0x01220125u }, { 0x2914u, 0x0000u, 0x0122012Eu }, { 0x2918u, 0x0000u, 0x01220125u },
    { 0x291Cu, 0x0000u, 0x0122012Eu }, { 0x2920u, 0x0000u, 0x012E0131u }, { 0x2924u, 0x0000u, 0x012E013Eu },
    { 0x2928u, 0x0000u, 0x012E0131u }, { 0x292Cu, 0x0000u, 0x012E013Eu }, { 0x2930u, 0x0000u, 0x01220125u },
    { 0x2934u, 0x0000u, 0x0122012Eu }, { 0x2938u, 0x0000u, 0x01220125u }, { 0x293Cu, 0x0000u, 0x0122012Eu },
    { 0x2940u, 0x0000u, 0x01250127u }, { 0x2944u, 0x0000u, 0x01250131u }, { 0x2948u, 0x0000u, 0x01250127u },
    { 0x294Cu, 0x0000u, 0x01250131u }, { 0x2950u, 0x0000u, 0x01220125u }, { 0x2954u, 0x0000u, 0x0122012Eu },
    { 0x2958u, 0x0000u, 0x01220125u }, { 0x295Cu, 0x0000u, 0x0122012Eu }, { 0x2960u, 0x0000u, 0x012E0131u },
    { 0x2964u, 0x0000u, 0x012E013Eu }, { 0x2968u, 0x0000u, 0x012E0131u }, { 0x296Cu, 0x0000u, 0x012E013Eu },
    { 0x2970u, 0x0000u, 0x01220125u }, { 0x2974u, 0x0000u, 0x0122012Eu }, { 0x2978u, 0x0000u, 0x01220125u },
    { 0x297Cu, 0x0000u, 0x0122012Eu }, { 0x2980u, 0x0000u, 0x01220124u }, { 0x2984u, 0x0000u, 0x0122012Eu },
    { 0x2988u, 0x0000u, 0x01220124u }, { 0x298Cu, 0x0000u, 0x0122012Eu }, { 0x2990u, 0x0000u, 0x01200122u },
    { 0x2994u, 0x0000u, 0x0120012Bu }, { 0x2998u, 0x0000u, 0x01200122u }, { 0x299Cu, 0x0000u, 0x0120012Bu },
    { 0x29A0u, 0x0000u, 0x012B012Eu }, { 0x29A4u, 0x0000u, 0x012B013Au }, { 0x29A8u, 0x0000u, 0x012B012Eu },
    { 0x29ACu, 0x0000u, 0x012B013Au }, { 0x29B0u, 0x0000u, 0x01200122u }, { 0x29B4u, 0x0000u, 0x0120012Bu },
    { 0x29B8u, 0x0000u, 0x01200122u }, { 0x29BCu, 0x0000u, 0x0120012Bu }, { 0x29C0u, 0x0000u, 0x01220124u },
    { 0x29C4u, 0x0000u, 0x0122012Eu }, { 0x29C8u, 0x0000u, 0x01220124u }, { 0x29CCu, 0x0000u, 0x0122012Eu },
    { 0x29D0u, 0x0000u, 0x01200122u }, { 0x29D4u, 0x0000u, 0x0120012Bu }, { 0x29D8u, 0x0000u, 0x01200122u },
    { 0x29DCu, 0x0000u, 0x0120012Bu }, { 0x29E0u, 0x0000u, 0x012B012Eu }, { 0x29E4u, 0x0000u, 0x012B013Au },
    { 0x29E8u, 0x0000u, 0x012B012Eu }, { 0x29ECu, 0x0000u, 0x012B013Au }, { 0x29F0u, 0x0000u, 0x01200122u },
    { 0x29F4u, 0x0000u, 0x0120012Bu }, { 0x29F8u, 0x0000u, 0x01200122u }, { 0x29FCu, 0x0000u, 0x0120012Bu },
    { 0x2A00u, 0x0000u, 0x001E0020u }, { 0x2A04u, 0x0000u, 0x001E0028u }, { 0x2A08u, 0x0000u, 0x001E0020u },
    { 0x2A0Cu, 0x0000u, 0x001E0028u }, { 0x2A10u, 0x0000u, 0x001C001Eu }, { 0x2A14u, 0x0000u, 0x001C0026u },
    { 0x2A18u, 0x0000u, 0x001C001Eu }, { 0x2A1Cu, 0x0000u, 0x001C0026u }, { 0x2A20u, 0x0000u, 0x00260028u },
    { 0x2A24u, 0x0000u, 0x00260033u }, { 0x2A28u, 0x0000u, 0x00260028u }, { 0x2A2Cu, 0x0000u, 0x00260033u },
    { 0x2A30u, 0x0000u, 0x001C001Eu }, { 0x2A34u, 0x0000u, 0x001C0026u }, { 0x2A38u, 0x0000u, 0x001C001Eu },
    { 0x2A3Cu, 0x0000u, 0x001C0026u }, { 0x2A40u, 0x0000u, 0x001E0020u }, { 0x2A44u, 0x0000u, 0x001E0028u },
    { 0x2A48u, 0x0000u, 0x001E0020u }, { 0x2A4Cu, 0x0000u, 0x001E0028u }, { 0x2A50u, 0x0000u, 0x001C001Eu },
    { 0x2A54u, 0x0000u, 0x001C0026u }, { 0x2A58u, 0x0000u, 0x001C001Eu }, { 0x2A5Cu, 0x0000u, 0x001C0026u },
    { 0x2A60u, 0x0000u, 0x00260028u }, { 0x2A64u, 0x0000u, 0x00260033u }, { 0x2A68u, 0x0000u, 0x00260028u },
    { 0x2A6Cu, 0x0000u, 0x00260033u }, { 0x2A70u, 0x0000u, 0x001C001Eu }, { 0x2A74u, 0x0000u, 0x001C0026u },
    { 0x2A78u, 0x0000u, 0x001C001Eu }, { 0x2A7Cu, 0x0000u, 0x001C0026u }, { 0x2A80u, 0x0000u, 0x001A001Cu },
    { 0x2A84u, 0x0000u, 0x001A0023u }, { 0x2A88u, 0x0000u, 0x001A001Cu }, { 0x2A8Cu, 0x0000u, 0x001A0023u },
    { 0x2A90u, 0x0000u, 0x0019001Au }, { 0x2A94u, 0x0000u, 0x00190021u }, { 0x2A98u, 0x0000u, 0x0019001Au },
    { 0x2A9Cu, 0x0000u, 0x00190021u }, { 0x2AA0u, 0x0000u, 0x00210023u }, { 0x2AA4u, 0x0000u, 0x0021002Du },
    { 0x2AA8u, 0x0000u, 0x00210023u }, { 0x2AACu, 0x0000u, 0x0021002Du }, { 0x2AB0u, 0x0000u, 0x0019001Au },
    { 0x2AB4u, 0x0000u, 0x00190021u }, { 0x2AB8u, 0x0000u, 0x0019001Au }, { 0x2ABCu, 0x0000u, 0x00190021u },
    { 0x2AC0u, 0x0000u, 0x001A001Cu }, { 0x2AC4u, 0x0000u, 0x001A0023u }, { 0x2AC8u, 0x0000u, 0x001A001Cu },
    { 0x2ACCu, 0x0000u, 0x001A0023u }, { 0x2AD0u, 0x0000u, 0x0019001Au }, { 0x2AD4u, 0x0000u, 0x00190021u },
    { 0x2AD8u, 0x0000u, 0x0019001Au }, { 0x2ADCu, 0x0000u, 0x00190021u }, { 0x2AE0u, 0x0000u, 0x00210023u },
    { 0x2AE4u, 0x0000u, 0x0021002Du }, { 0x2AE8u, 0x0000u, 0x00210023u }, { 0x2AECu, 0x0000u, 0x0021002Du },
    { 0x2AF0u, 0x0000u, 0x0019001Au }, { 0x2AF4u, 0x0000u, 0x00190021u }, { 0x2AF8u, 0x0000u, 0x0019001Au },
    { 0x2AFCu, 0x0000u, 0x00190021u }, { 0x2B00u, 0x0000u, 0x00000000u }, { 0x2B04u, 0x0000u, 0x00000000u },
    { 0x2B08u, 0x0000u, 0x00000000u }, { 0x2B0Cu, 0x0000u, 0x00000000u }, { 0x2B10u, 0x0000u, 0x00000000u },
    { 0x2B14u, 0x0000u, 0x00000000u }, { 0x2B18u, 0x0000u, 0x00000000u }, { 0x2B1Cu, 0x0000u, 0x00000000u },
    { 0x2B20u, 0x0000u, 0x00000000u }, { 0x2B24u, 0x0000u, 0x00000000u }, { 0x2B28u, 0x0000u, 0x00000000u },
    { 0x2B2Cu, 0x0000u, 0x00000000u }, { 0x2B30u, 0x0000u, 0x00000000u }, { 0x2B34u, 0x0000u, 0x00000000u },
    { 0x2B38u, 0x0000u, 0x00000000u }, { 0x2B3Cu, 0x0000u, 0x00000000u }, { 0x2B40u, 0x0000u, 0x00000000u },
    { 0x2B44u, 0x0000u, 0x00000000u }, { 0x2B48u, 0x0000u, 0x00000000u }, { 0x2B4Cu, 0x0000u, 0x00000000u },
    { 0x2B50u, 0x0000u, 0x00000000u }, { 0x2B54u, 0x0000u, 0x00000000u }, { 0x2B58u, 0x0000u, 0x00000000u },
    { 0x2B5Cu, 0x0000u, 0x00000000u }, { 0x2B60u, 0x0000u, 0x00000000u }, { 0x2B64u, 0x0000u, 0x00000000u },
    { 0x2B68u, 0x0000u, 0x00000000u }, { 0x2B6Cu, 0x0000u, 0x00000000u }, { 0x2B70u, 0x0000u, 0x00000000u },
    { 0x2B74u, 0x0000u, 0x00000000u }, { 0x2B78u, 0x0000u, 0x00000000u }, { 0x2B7Cu, 0x0000u, 0x00000000u },
    { 0x2B80u, 0x0000u, 0x00000000u }, { 0x2B84u, 0x0000u, 0x00000000u }, { 0x2B88u, 0x0000u, 0x00000000u },
    { 0x2B8Cu, 0x0000u, 0x00000000u }, { 0x2B90u, 0x0000u, 0x00000000u }, { 0x2B94u, 0x0000u, 0x00000000u },
    { 0x2B98u, 0x0000u, 0x00000000u }, { 0x2B9Cu, 0x0000u, 0x00000000u }, { 0x2BA0u, 0x0000u, 0x00000000u },
    { 0x2BA4u, 0x0000u, 0x00000000u }, { 0x2BA8u, 0x0000u, 0x00000000u }, { 0x2BACu, 0x0000u, 0x00000000u },
    { 0x2BB0u, 0x0000u, 0x00000000u }, { 0x2BB4u, 0x0000u, 0x00000000u }, { 0x2BB8u, 0x0000u, 0x00000000u },
    { 0x2BBCu, 0x0000u, 0x00000000u }, { 0x2BC0u, 0x0000u, 0x00000000u }, { 0x2BC4u, 0x0000u, 0x00000000u },
    { 0x2BC8u, 0x0000u, 0x00000000u }, { 0x2BCCu, 0x0000u, 0x00000000u }, { 0x2BD0u, 0x0000u, 0x00000000u },
    { 0x2BD4u, 0x0000u, 0x00000000u }, { 0x2BD8u, 0x0000u, 0x00000000u }, { 0x2BDCu, 0x0000u, 0x00000000u },
    { 0x2BE0u, 0x0000u, 0x00000000u }, { 0x2BE4u, 0x0000u, 0x00000000u }, { 0x2BE8u, 0x0000u, 0x00000000u },
    { 0x2BECu, 0x0000u, 0x00000000u }, { 0x2BF0u, 0x0000u, 0x00000000u }, { 0x2BF4u, 0x0000u, 0x00000000u },
    { 0x2BF8u, 0x0000u, 0x00000000u }, { 0x2BFCu, 0x0000u, 0x00000000u }, { 0x2C00u, 0x0000u, 0x00000000u },
    { 0x2C04u, 0x0000u, 0x00000000u }, { 0x2C08u, 0x0000u, 0x00000000u }, { 0x2C0Cu, 0x0000u, 0x00000000u },
    { 0x2C10u, 0x0000u, 0x00000000u }, { 0x2C14u, 0x0000u, 0x00000000u }, { 0x2C18u, 0x0000u, 0x00000000u },
    { 0x2C1Cu, 0x0000u, 0x00000000u }, { 0x2C20u, 0x0000u, 0x00000000u }, { 0x2C24u, 0x0000u, 0x00000000u },
    { 0x2C28u, 0x0000u, 0x00000000u }, { 0x2C2Cu, 0x0000u, 0x00000000u }, { 0x2C30u, 0x0000u, 0x00000000u },
    { 0x2C34u, 0x0000u, 0x00000000u }, { 0x2C38u, 0x0000u, 0x00000000u }, { 0x2C3Cu, 0x0000u, 0x00000000u },
    { 0x2C40u, 0x0000u, 0x00000000u }, { 0x2C44u, 0x0000u, 0x00000000u }, { 0x2C48u, 0x0000u, 0x00000000u },
    { 0x2C4Cu, 0x0000u, 0x00000000u }, { 0x2C50u, 0x0000u, 0x00000000u }, { 0x2C54u, 0x0000u, 0x00000000u },
    { 0x2C58u, 0x0000u, 0x00000000u }, { 0x2C5Cu, 0x0000u, 0x00000000u }, { 0x2C60u, 0x0000u, 0x00000000u },
    { 0x2C64u, 0x0000u, 0x00000000u }, { 0x2C68u, 0x0000u, 0x00000000u }, { 0x2C6Cu, 0x0000u, 0x00000000u },
    { 0x2C70u, 0x0000u, 0x00000000u }, { 0x2C74u, 0x0000u, 0x00000000u }, { 0x2C78u, 0x0000u, 0x00000000u },
    { 0x2C7Cu, 0x0000u, 0x00000000u }, { 0x2C80u, 0x0000u, 0x00000000u }, { 0x2C84u, 0x0000u, 0x00000000u },
    { 0x2C88u, 0x0000u, 0x00000000u }, { 0x2C8Cu, 0x0000u, 0x00000000u }, { 0x2C90u, 0x0000u, 0x00000000u },
    { 0x2C94u, 0x0000u, 0x00000000u }, { 0x2C98u, 0x0000u, 0x00000000u }, { 0x3000u, 0x0000u, 0x00000000u },
    { 0x3004u, 0x0000u, 0x00000000u }, { 0x3008u, 0x0000u, 0x00000000u }, { 0x3010u, 0x0000u, 0x00000000u },
    { 0x3014u, 0x0000u, 0x00000000u }, { 0x3018u, 0x0000u, 0x00000000u }, { 0x301Cu, 0x0000u, 0x00000000u },
    { 0x3020u, 0x0000u, 0x00000000u }, { 0x3024u, 0x0000u, 0x00000000u }, { 0x3028u, 0x0000u, 0x00000000u },
    { 0x302Cu, 0x0000u, 0x00000000u }, { 0x3030u, 0x0000u, 0x00000000u }, { 0x3034u, 0x0000u, 0x00000000u },
    { 0x3038u, 0x0000u, 0x00000000u }, { 0x303Cu, 0x0000u, 0x00000000u }, { 0x3040u, 0x0000u, 0x00000000u },
    { 0x3044u, 0x0000u, 0x00000000u }, { 0x3048u, 0x0000u, 0x00000000u }, { 0x304Cu, 0x0000u, 0x00000000u },
    { 0x3050u, 0x0000u, 0x00000000u }, { 0x3054u, 0x0000u, 0x00000000u }, { 0x3058u, 0x0000u, 0x00000000u },
    { 0x305Cu, 0x0000u, 0x00000000u }, { 0x3060u, 0x0000u, 0x00000000u }, { 0x3064u, 0x0000u, 0x00000000u },
    { 0x3068u, 0x0000u, 0x00000000u }, { 0x306Cu, 0x0000u, 0x00000000u }, { 0x3080u, 0x0000u, 0x00000000u },
    { 0x3084u, 0x0000u, 0x00000000u }, { 0x3088u, 0x0000u, 0x00000000u }, { 0x308Cu, 0x0000u, 0x00000000u },
    { 0x3090u, 0x0000u, 0x00000000u }, { 0x3094u, 0x0000u, 0x00000000u }, { 0x3098u, 0x0000u, 0x00000000u },
    { 0x309Cu, 0x0000u, 0x00000000u }, { 0x30A0u, 0x0000u, 0x00000000u }, { 0x30A4u, 0x0000u, 0x00000000u },
    { 0x30A8u, 0x0000u, 0x00000000u }, { 0x30ACu, 0x0000u, 0x00000000u }, { 0x30B0u, 0x0000u, 0x00000000u },
    { 0x30B4u, 0x0000u, 0x00000000u }, { 0x30B8u, 0x0000u, 0x00000000u }, { 0x30BCu, 0x0000u, 0x00000000u },
    { 0x30C0u, 0x0000u, 0x00000000u }, { 0x30C4u, 0x0000u, 0x00000000u }, { 0x30C8u, 0x0000u, 0x00000000u },
    { 0x30CCu, 0x0000u, 0x00000000u }, { 0x30D0u, 0x0000u, 0x00000000u }, { 0x30D4u, 0x0000u, 0x00000000u },
    { 0x30D8u, 0x0000u, 0x00000000u }, { 0x30DCu, 0x0000u, 0x00000000u }, { 0x30E0u, 0x0000u, 0x00000000u },
    { 0x30E4u, 0x0000u, 0x00000000u }, { 0x30E8u, 0x0000u, 0x00000000u }, { 0x30ECu, 0x0000u, 0x00000000u },
    { 0x30F0u, 0x0000u, 0x00000000u }, { 0x30F4u, 0x0000u, 0x00000000u }, { 0x30F8u, 0x0000u, 0x00000000u },
    { 0x30FCu, 0x0000u, 0x00000000u }, { 0x3100u, 0x0000u, 0x00000000u }, { 0x3104u, 0x0000u, 0x00000000u },
    { 0x3108u, 0x0000u, 0x00000000u }, { 0x310Cu, 0x0000u, 0x00000000u }, { 0x3110u, 0x0000u, 0x00000000u },
    { 0x3114u, 0x0000u, 0x00000000u }, { 0x3118u, 0x0000u, 0x00000000u }, { 0x311Cu, 0x0000u, 0x00000000u },
    { 0x3120u, 0x0000u, 0x00000000u }, { 0x3124u, 0x0000u, 0x00000000u }, { 0x3128u, 0x0000u, 0x00000000u },
    { 0x312Cu, 0x0000u, 0x00000000u }, { 0x3130u, 0x0000u, 0x00000000u }, { 0x3134u, 0x0000u, 0x00000000u },
    { 0x3138u, 0x0000u, 0x00000000u }, { 0x313Cu, 0x0000u, 0x00000000u }, { 0x3140u, 0x0000u, 0x00000000u },
    { 0x3144u, 0x0000u, 0x00000000u }, { 0x3148u, 0x0000u, 0x00000000u }, { 0x314Cu, 0x0000u, 0x00000000u },
    { 0x3150u, 0x0000u, 0x00000000u }, { 0x3154u, 0x0000u, 0x00000000u }, { 0x3158u, 0x0000u, 0x00000000u },
    { 0x315Cu, 0x0000u, 0x00000000u }, { 0x3160u, 0x0000u, 0x00000000u }, { 0x3164u, 0x0000u, 0x00000000u },
    { 0x3168u, 0x0000u, 0x00000000u }, { 0x316Cu, 0x0000u, 0x00000000u }, { 0x3170u, 0x0000u, 0x00000000u },
    { 0x3174u, 0x0000u, 0x00000000u }, { 0x3178u, 0x0000u, 0x00000000u }, { 0x317Cu, 0x0000u, 0x00000000u },
    { 0x3180u, 0x0000u, 0x00000000u }, { 0x3184u, 0x0000u, 0x00000000u }, { 0x3188u, 0x0000u, 0x00000000u },
    { 0x318Cu, 0x0000u, 0x00000000u }, { 0x3190u, 0x0000u, 0x00000000u }, { 0x3194u, 0x0000u, 0x00000000u },
    { 0x3198u, 0x0000u, 0x00000000u }, { 0x319Cu, 0x0000u, 0x00000000u }, { 0x31A0u, 0x0000u, 0x00000000u },
    { 0x31A4u, 0x0000u, 0x00000000u }, { 0x31A8u, 0x0000u, 0x00000000u }, { 0x31ACu, 0x0000u, 0x00000000u },
    { 0x31B0u, 0x0000u, 0x00000000u }, { 0x31B4u, 0x0000u, 0x00000000u }, { 0x31B8u, 0x0000u, 0x00000000u },
    { 0x31BCu, 0x0000u, 0x00000000u }, { 0x31C0u, 0x0000u, 0x00000000u }, { 0x31C4u, 0x0000u, 0x00000000u },
    { 0x31C8u, 0x0000u, 0x00000000u }, { 0x31CCu, 0x0000u, 0x00000000u }, { 0x31D0u, 0x0000u, 0x00000000u },
    { 0x31D4u, 0x0000u, 0x00000000u }, { 0x31D8u, 0x0000u, 0x00000000u }, { 0x31DCu, 0x0000u, 0x00000000u },
    { 0x31E0u, 0x0000u, 0x00000000u }, { 0x31E4u, 0x0000u, 0x00000000u }, { 0x31E8u, 0x0000u, 0x00000000u },
    { 0x31ECu, 0x0000u, 0x00000000u }, { 0x31F0u, 0x0000u, 0x00000000u }, { 0x31F4u, 0x0000u, 0x00000000u },
    { 0x31F8u, 0x0000u, 0x00000000u }, { 0x31FCu, 0x0000u, 0x00000000u }, { 0x3200u, 0x0000u, 0x00000000u },
    { 0x3204u, 0x0000u, 0x00000000u }, { 0x3208u, 0x0000u, 0x00000000u }, { 0x320Cu, 0x0000u, 0x00000000u },
    { 0x3210u, 0x0000u, 0x00000000u }, { 0x3214u, 0x0000u, 0x00000000u }, { 0x3218u, 0x0000u, 0x00000000u },
    { 0x321Cu, 0x0000u, 0x00000000u }, { 0x3220u, 0x0000u, 0x00000000u }, { 0x3224u, 0x0000u, 0x00000000u },
    { 0x3228u, 0x0000u, 0x00000000u }, { 0x322Cu, 0x0000u, 0x00000000u }, { 0x3230u, 0x0000u, 0x00000000u },
    { 0x3234u, 0x0000u, 0x00000000u }, { 0x3238u, 0x0000u, 0x00000000u }, { 0x323Cu, 0x0000u, 0x00000000u },
    { 0x3240u, 0x0000u, 0x00000000u }, { 0x3244u, 0x0000u, 0x00000000u }, { 0x3248u, 0x0000u, 0x00000000u },
    { 0x324Cu, 0x0000u, 0x00000000u }, { 0x3250u, 0x0000u, 0x00000000u }, { 0x3254u, 0x0000u, 0x00000000u },
    { 0x3258u, 0x0000u, 0x00000000u }, { 0x325Cu, 0x0000u, 0x00000000u }, { 0x3260u, 0x0000u, 0x00000000u },
    { 0x3264u, 0x0000u, 0x00000000u }, { 0x3268u, 0x0000u, 0x00000000u }, { 0x326Cu, 0x0000u, 0x00000000u },
    { 0x3270u, 0x0000u, 0x00000000u }, { 0x3274u, 0x0000u, 0x00000000u }, { 0x3278u, 0x0000u, 0x00000000u },
    { 0x327Cu, 0x0000u, 0x00000000u }, { 0x3280u, 0x0000u, 0x00000000u }, { 0x3284u, 0x0000u, 0x00000000u },
    { 0x3288u, 0x0000u, 0x00000000u }, { 0x328Cu, 0x0000u, 0x00000000u }, { 0x3290u, 0x0000u, 0x00000000u },
    { 0x3294u, 0x0000u, 0x00000000u }, { 0x3298u, 0x0000u, 0x00000000u }, { 0x329Cu, 0x0000u, 0x00000000u },
    { 0x32A0u, 0x0000u, 0x00000000u }, { 0x32A4u, 0x0000u, 0x00000000u }, { 0x32A8u, 0x0000u, 0x00000000u },
    { 0x32ACu, 0x0000u, 0x00000000u }, { 0x32B0u, 0x0000u, 0x00000000u }, { 0x32B4u, 0x0000u, 0x00000000u },
    { 0x32B8u, 0x0000u, 0x00000000u }, { 0x32BCu, 0x0000u, 0x00000000u }, { 0x32C0u, 0x0000u, 0x00000000u },
    { 0x32C4u, 0x0000u, 0x00000000u }, { 0x32C8u, 0x0000u, 0x00000000u }, { 0x32CCu, 0x0000u, 0x00000000u },
    { 0x32D0u, 0x0000u, 0x00000000u }, { 0x32D4u, 0x0000u, 0x00000000u }, { 0x32D8u, 0x0000u, 0x00000000u },
    { 0x32DCu, 0x0000u, 0x00000000u }, { 0x32E0u, 0x0000u, 0x00000000u }, { 0x32E4u, 0x0000u, 0x00000000u },
    { 0x32E8u, 0x0000u, 0x00000000u }, { 0x32ECu, 0x0000u, 0x00000000u }, { 0x32F0u, 0x0000u, 0x00000000u },
    { 0x32F4u, 0x0000u, 0x00000000u }, { 0x32F8u, 0x0000u, 0x00000000u }, { 0x32FCu, 0x0000u, 0x00000000u },
    { 0x3300u, 0x0000u, 0x00000000u }, { 0x3304u, 0x0000u, 0x00000000u }, { 0x3308u, 0x0000u, 0x00000000u },
    { 0x330Cu, 0x0000u, 0x00000000u }, { 0x3310u, 0x0000u, 0x00000000u }, { 0x3314u, 0x0000u, 0x00000000u },
    { 0x3318u, 0x0000u, 0x00000000u }, { 0x331Cu, 0x0000u, 0x00000000u }, { 0x3320u, 0x0000u, 0x00000000u },
    { 0x3324u, 0x0000u, 0x00000000u }, { 0x3328u, 0x0000u, 0x00000000u }, { 0x332Cu, 0x0000u, 0x00000000u },
    { 0x3330u, 0x0000u, 0x00000000u }, { 0x3334u, 0x0000u, 0x00000000u }, { 0x3338u, 0x0000u, 0x00000000u },
    { 0x333Cu, 0x0000u, 0x00000000u }, { 0x3340u, 0x0000u, 0x00000000u }, { 0x3344u, 0x0000u, 0x00000000u },
    { 0x3348u, 0x0000u, 0x00000000u }, { 0x334Cu, 0x0000u, 0x00000000u }, { 0x3350u, 0x0000u, 0x00000000u },
    { 0x3354u, 0x0000u, 0x00000000u }, { 0x3358u, 0x0000u, 0x00000000u }, { 0x335Cu, 0x0000u, 0x00000000u },
    { 0x3360u, 0x0000u, 0x00000000u }, { 0x3364u, 0x0000u, 0x00000000u }, { 0x3368u, 0x0000u, 0x00000000u },
    { 0x336Cu, 0x0000u, 0x00000000u }, { 0x3370u, 0x0000u, 0x00000000u }, { 0x3374u, 0x0000u, 0x00000000u },
    { 0x3378u, 0x0000u, 0x00000000u }, { 0x337Cu, 0x0000u, 0x00000000u }, { 0x3380u, 0x0000u, 0x00000000u },
    { 0x3384u, 0x0000u, 0x00000000u }, { 0x3388u, 0x0000u, 0x00000000u }, { 0x338Cu, 0x0000u, 0x00000000u },
    { 0x3390u, 0x0000u, 0x00000000u }, { 0x3394u, 0x0000u, 0x00000000u }, { 0x3398u, 0x0000u, 0x00000000u },
    { 0x339Cu, 0x0000u, 0x00000000u }, { 0x33A0u, 0x0000u, 0x00000000u }, { 0x33A4u, 0x0000u, 0x00000000u },
    { 0x33A8u, 0x0000u, 0x00000000u }, { 0x33ACu, 0x0000u, 0x00000000u }, { 0x33B0u, 0x0000u, 0x00000000u },
    { 0x33B4u, 0x0000u, 0x00000000u }, { 0x33B8u, 0x0000u, 0x00000000u }, { 0x33BCu, 0x0000u, 0x00000000u },
    { 0x33C0u, 0x0000u, 0x00000000u }, { 0x33C4u, 0x0000u, 0x00000000u }, { 0x33C8u, 0x0000u, 0x00000000u },
    { 0x33CCu, 0x0000u, 0x00000000u }, { 0x33D0u, 0x0000u, 0x00000000u }, { 0x33D4u, 0x0000u, 0x00000000u },
    { 0x33D8u, 0x0000u, 0x00000000u }, { 0x33DCu, 0x0000u, 0x00000000u }, { 0x33E0u, 0x0000u, 0x00000000u },
    { 0x33E4u, 0x0000u, 0x00000000u }, { 0x33E8u, 0x0000u, 0x00000000u }, { 0x33ECu, 0x0000u, 0x00000000u },
    { 0x33F0u, 0x0000u, 0x00000000u }, { 0x33F4u, 0x0000u, 0x00000000u }, { 0x33F8u, 0x0000u, 0x00000000u },
    { 0x33FCu, 0x0000u, 0x00000000u }, { 0x3400u, 0x0000u, 0x00000000u }, { 0x3404u, 0x0000u, 0x00000000u },
    { 0x3408u, 0x0000u, 0x00000000u }, { 0x340Cu, 0x0000u, 0x00000000u }, { 0x3410u, 0x0000u, 0x00000000u },
    { 0x3414u, 0x0000u, 0x00000000u }, { 0x3418u, 0x0000u, 0x00000000u }, { 0x341Cu, 0x0000u, 0x00000000u },
    { 0x3420u, 0x0000u, 0x00000000u }, { 0x3424u, 0x0000u, 0x00000000u }, { 0x3428u, 0x0000u, 0x00000000u },
    { 0x342Cu, 0x0000u, 0x00000000u }, { 0x3430u, 0x0000u, 0x00000000u }, { 0x3434u, 0x0000u, 0x00000000u },
    { 0x3438u, 0x0000u, 0x00000000u }, { 0x343Cu, 0x0000u, 0x00000000u }, { 0x3440u, 0x0000u, 0x00000000u },
    { 0x3444u, 0x0000u, 0x00000000u }, { 0x3448u, 0x0000u, 0x00000000u }, { 0x344Cu, 0x0000u, 0x00000000u },
    { 0x3450u, 0x0000u, 0x00000000u }, { 0x3454u, 0x0000u, 0x00000000u }, { 0x3458u, 0x0000u, 0x00000000u },
    { 0x345Cu, 0x0000u, 0x00000000u }, { 0x3460u, 0x0000u, 0x00000000u }, { 0x3464u, 0x0000u, 0x00000000u },
    { 0x3468u, 0x0000u, 0x00000000u }, { 0x346Cu, 0x0000u, 0x00000000u }, { 0x3470u, 0x0000u, 0x00000000u },
    { 0x3474u, 0x0000u, 0x00000000u }, { 0x3478u, 0x0000u, 0x00000000u }, { 0x347Cu, 0x0000u, 0x00000000u },
};

/* 两块配置块：65,280 与 16,320 字节。表的 CRC32 取 -rdump 该帧表头的 crc=：生成见
 * ro_test_roi_tables，与探针打出的字节相同。 */
#define RO_TEST_ROI_BASE_BYTES 65280u
#define RO_TEST_ROI_QP_BYTES   16320u
#define RO_TEST_ROI_BASE_CRC   0xBAF6414Bu
#define RO_TEST_ROI_QP_CRC     0x084C7FE5u

static uint8_t g_ro_test_roi_base[RO_TEST_ROI_BASE_BYTES];
static uint8_t g_ro_test_roi_qp[RO_TEST_ROI_QP_BYTES];

/* 按段里的矩形重新生成两块配置块：H.264 1920×1080 的宏块 120×68、行距 120×68，矩形 P 盖住
 * 第 8～23 列与第 4～11 行，矩形内取 −6、其余不调整（`h264-regs/reference.md` 第 10 节：
 * 基础项的 bit62 是 qp_adj_en，QP 项的 bit8～14 是 7 位补码的调整量，项按小端存放）。 */
static void ro_test_roi_tables(void)
{
    uint32_t x;
    uint32_t y;

    memset(g_ro_test_roi_base, 0, sizeof(g_ro_test_roi_base));
    memset(g_ro_test_roi_qp, 0, sizeof(g_ro_test_roi_qp));
    for (y = 4u; y < 12u; y++) {
        for (x = 8u; x < 24u; x++) {
            uint32_t index = y * 120u + x;

            g_ro_test_roi_base[index * 8u + 7u] = 0x40u;
            g_ro_test_roi_qp[index * 2u + 1u] = 0x7Au;
        }
    }
}

/* 往缓冲区末尾追加一张 DUMPMEM 表：表头一行与十六进制行（每行 64 字节，与 -rdump 的行形
 * 相同）；返回新的长度。 */
static size_t ro_test_roi_mem(char *out, size_t cap, size_t n, const char *table, uint32_t reg,
                              const uint8_t *data, uint32_t length, uint32_t crc)
{
    static const char k_hex[] = "0123456789ABCDEF";
    uint32_t i;

    n = ro_test_appendf(out, cap, n,
                        "DUMPMEM roi_h264_rel_1920x1080 frame 0: table %s reg=0x%X off=0x0"
                        " bytes=%u crc=0x%08X\n",
                        table, (unsigned)reg, (unsigned)length, (unsigned)crc);
    for (i = 0; i < length; i += 64u) {
        uint32_t chunk = length - i;
        uint32_t j;

        if (chunk > 64u)
            chunk = 64u;
        n = ro_test_appendf(out, cap, n,
                            "DUMPMEM roi_h264_rel_1920x1080 frame 0: table %s +0x%X ", table,
                            (unsigned)i);
        for (j = 0; j < chunk && n + 2u < cap; j++) {
            out[n++] = k_hex[data[i + j] >> 4];
            out[n++] = k_hex[data[i + j] & 0x0Fu];
        }
        if (n < cap)
            out[n] = '\0';
        n = ro_test_append(out, cap, n, "\n");
    }
    return n;
}

/* roi_h264_rel_1920x1080 第 0 帧的合成 -rdump 文本：两行块图、条数行、1,341 条写表与两张
 * 表。返回 1 = 写好；0 = 缓冲区不够。 */
static int ro_test_roi_text(char *out, size_t cap)
{
    size_t n;
    int i;

    if (cap < 1024u)
        return 0;
    out[0] = '\0';
    n = ro_test_append(out, cap, 0u,
                       "DUMPMAP roi_h264_rel_1920x1080: block roi_base gpu=0x19000000"
                       " size=65280\n"
                       "DUMPMAP roi_h264_rel_1920x1080: block roi_qp gpu=0x19020000"
                       " size=16320\n"
                       "DUMP roi_h264_rel_1920x1080 frame 0: entries 1341 addresses 15\n");
    for (i = 0; i < (int)(sizeof(k_roi_frame0) / sizeof(k_roi_frame0[0])); i++) {
        n = ro_test_appendf(out, cap, n,
                            "DUMP roi_h264_rel_1920x1080 frame 0: entry %d reg=0x%03X"
                            " flags=0x%04X value=0x%08X\n",
                            i, (unsigned)k_roi_frame0[i].Offset,
                            (unsigned)k_roi_frame0[i].Flags,
                            (unsigned)k_roi_frame0[i].Value);
    }
    n = ro_test_roi_mem(out, cap, n, "roi_base", 0x2C8u, g_ro_test_roi_base,
                        RO_TEST_ROI_BASE_BYTES, RO_TEST_ROI_BASE_CRC);
    n = ro_test_roi_mem(out, cap, n, "roi_qp", 0x2CCu, g_ro_test_roi_qp, RO_TEST_ROI_QP_BYTES,
                        RO_TEST_ROI_QP_CRC);
    return n + 1u < cap;
}

/* roi_h264_rel_1920x1080 的一帧与一个合成的作业比：写表两边取输入里的同一份条目，两张表
 * 取基础块与调用方给的 QP 块，两块缓冲内偏移都是 0。verbose 非 0 时把写出的行收进 lines。
 * 返回 ro_cmp_segment 的结果。 */
static int ro_test_roi_compare(const char *text, const uint8_t *mpp_qp, int verbose,
                               RoCmpStats *stats, char *lines, size_t lines_cap, char *why,
                               size_t cap)
{
    RoDumpDoc doc;
    RoJobReg *regs = NULL;
    RoJobTable tables[2];
    RoJobOffset offsets[2];
    RoJob job;
    const RoJob *jobs[1];
    const RoSegment *seg;
    RoCmpSink sink;
    int result = -1;
    int i;

    memset(&doc, 0, sizeof(doc));
    if (!ro_dump_parse(text, &doc, why, cap))
        goto out;
    if (doc.Count != 1 || doc.Segs[0].Count != 1) {
        ro_cmp_why(why, cap, "the roi test text did not read back as one frame");
        goto out;
    }
    seg = ro_segment_lookup(doc.Segs[0].Name);
    if (!seg) {
        ro_cmp_why(why, cap, "the roi test text names a segment that no table has");
        goto out;
    }
    regs = (RoJobReg *)malloc((size_t)doc.Segs[0].Frames[0].Count * sizeof(*regs));
    if (!regs) {
        ro_cmp_why(why, cap, "out of memory for %d job registers",
                   doc.Segs[0].Frames[0].Count);
        goto out;
    }
    for (i = 0; i < doc.Segs[0].Frames[0].Count; i++) {
        const RoDumpEntry *entry = &doc.Segs[0].Frames[0].Entries[i];

        regs[i].Offset = entry->Offset;
        regs[i].Value = entry->Value;
        regs[i].Size = 0u;
    }
    memset(tables, 0, sizeof(tables));
    tables[0].Name = "roi_base";
    tables[0].RegOffset = 0x2C8u;
    tables[0].Length = RO_TEST_ROI_BASE_BYTES;
    tables[0].Data = g_ro_test_roi_base;
    tables[1].Name = "roi_qp";
    tables[1].RegOffset = 0x2CCu;
    tables[1].Length = RO_TEST_ROI_QP_BYTES;
    tables[1].Data = mpp_qp;
    offsets[0].RegIdx = 0x2C8u / 4u;
    offsets[0].Offset = 0u;
    offsets[1].RegIdx = 0x2CCu / 4u;
    offsets[1].Offset = 0u;
    ro_test_job(&job, regs, doc.Segs[0].Frames[0].Count);
    job.Client = 16;
    job.TableCount = 2;
    job.Tables = tables;
    job.OffsetCount = 2;
    job.Offsets = offsets;
    jobs[0] = &job;

    memset(&sink, 0, sizeof(sink));
    sink.Buffer = lines;
    sink.Cap = lines_cap;
    if (lines && lines_cap)
        lines[0] = '\0';
    result = ro_cmp_segment(seg, &doc.Segs[0], jobs, 1, NULL, NULL, 0, RO_KNOWN_MEM_PTR,
                            RO_KNOWN_MEM_COUNT, NULL, 0, NULL, 0, verbose, lines ? &sink : NULL,
                            stats, why, cap);
out:
    free(regs);
    ro_dump_free(&doc);
    return result;
}


/* 编码段的读入、比较与不比的段三组自测。输入是源码里的合成文本，条目取真实写表：H.264 取
 * vencprobe_dump_data.h 的 base_176x144 第 0 帧，HEVC 取 k_hevc_frame0（hevc_176x144 第 0
 * 帧），JPEG 取 k_jpeg_frame0（jpege_small_1280x720 第 0 帧）。比较照真实捕获的客户端号造
 * 作业：H.264 与 HEVC 是 VPU_CLIENT_RKVENC（16），JPEG 是 VPU_CLIENT_VEPU2_JPEG（19）。 */
static void ro_cmp_enc_selftest(RoTestReport *report)
{
    static char text[RO_TEST_ENC_TEXT_BYTES];
    static char hevc_text[RO_TEST_HEVC_TEXT_BYTES];
    static char jpeg_text[RO_TEST_JPEG_TEXT_BYTES];
    static const char k_hevc_intra_dump[] =
        "DUMP hevc_intra_352x288 frame 0: 352x288 profile 1 qp 30 IDR pattern A stride 352;"
        " input 152064, stream 217600, recn 229376, thumb 9216, cmv 3584 byte(s)\n"
        "DUMP hevc_intra_352x288 frame 0: vps 27 + sps 32 + pps 11 byte(s), level 60, poc 0,"
        " nal 19, slice type 2, slice qp 30; coded 352x288 conf win right 0 bottom 0\n"
        "DUMP hevc_intra_352x288 frame 0: entries 1419 addresses 15, 0x3B4 0x001C0001,"
        " 0x3B8 0x00222D40\n"
        "DUMP hevc_intra_352x288 frame 0: entry 0 reg=0x030 flags=0x0000 value=0x08007000\n";
    static const char k_intra_dump[] =
        "DUMP intra_352x288 frame 0: 352x288 profile 77 qp 30 IDR pattern A stride 352;"
        " input 152064, stream 217600, recn 183296, thumb 8192 byte(s)\n"
        "DUMP intra_352x288 frame 0: sps 14 + pps 8 byte(s), level 13, entropy 1,"
        " transform_8x8 0, deblock present 1, max refs 1; slice qp 30 deb p 0 a 0,"
        " frame_num 0, idr_pic_id 0, poc_lsb 0\n"
        "DUMP intra_352x288 frame 0: entries 1341 addresses 13\n"
        "DUMP intra_352x288 frame 0: entry 0 reg=0x030 flags=0x0000 value=0x08007000\n";
    char why[256];
    char lines[4096];
    RoCmpStats stats;
    int pass;

    memset(lines, 0, sizeof(lines));

    /* 读入：三行 DUMP 与 1,341 行写表 → 一段一帧、1,341 条、13 条地址；另两行 DUMP
     * （段的配置与参数集）不参与比较，仍是这一帧的前两行。 */
    {
        RoDumpDoc doc;

        memset(&doc, 0, sizeof(doc));
        pass = ro_test_enc_text(text, sizeof(text), 1341, 0) &&
               ro_dump_parse(text, &doc, why, sizeof(why)) && doc.Count == 1 &&
               strcmp(doc.Segs[0].Name, "base_176x144") == 0 && doc.Segs[0].Count == 1 &&
               doc.Segs[0].Frames[0].Label == 0 && doc.Segs[0].Frames[0].Count == 1341 &&
               doc.Segs[0].Frames[0].StatedEntries == 1341 &&
               doc.Segs[0].Frames[0].StatedAddresses == 13 &&
               doc.Segs[0].Frames[0].EncCount == 1 && doc.MapCount == 0;
        if (pass) {
            int addresses = 0;
            int e;

            for (e = 0; e < doc.Segs[0].Frames[0].Count; e++) {
                if ((doc.Segs[0].Frames[0].Entries[e].Flags & RO_CMP_FLAG_IOVA) != 0u)
                    addresses++;
            }
            pass = addresses == 13;
        }
        ro_check(report, "dump-parse-enc", pass,
                 "the three DUMP lines and 1341 entry lines did not read back as one frame of"
                 " base_176x144 with 1341 entries and 13 addresses");
        ro_dump_free(&doc);
    }

    /* 条目数不足：条数行写 1,341、写了 1,340 行 → 整段工具错误，原因写两数。 */
    {
        pass = ro_test_enc_text(text, sizeof(text), 1340, 0) &&
               ro_test_enc_compare(text, 0u, 0u, &stats, lines, sizeof(lines), why, sizeof(why)) ==
                   0;
        pass = pass && stats.Compared == 0 && strstr(why, "1340") != NULL &&
               strstr(why, "1341") != NULL;
        ro_check(report, "dump-parse-enc-count", pass,
                 "1340 entry lines under an entries line of 1341 were not reported as a tool error"
                 " with both counts and no comparison");
    }

    /* 地址条数不足：清掉第一条地址条目的 flags bit0（13 条变 12 条）→ 整段工具错误，
     * 原因写两数。 */
    {
        pass = ro_test_enc_text(text, sizeof(text), 1341, 1) &&
               ro_test_enc_compare(text, 0u, 0u, &stats, lines, sizeof(lines), why, sizeof(why)) ==
                   0;
        pass = pass && stats.Compared == 0 && strstr(why, "12 address entries") != NULL &&
               strstr(why, "addresses says 13") != NULL;
        ro_check(report, "dump-parse-enc-addr-count", pass,
                 "12 address flags under an addresses count of 13 were not reported as a tool error"
                 " with both counts and no comparison");
    }

    /* HEVC 编码段：条数行尾的两个读数（`, 0x3B4 …`、`, 0x3B8 …`）略过，段按段表登记的
     * 单元 3、格式 0x101 比较，因此这一段不写 SKIP 行。输入是 hevc_176x144 第 0 帧的真实
     * 写表：1,419 条、15 条地址。 */
    {
        RoDumpDoc doc;
        RoCmpSink sink;

        memset(&doc, 0, sizeof(doc));
        memset(&sink, 0, sizeof(sink));
        sink.Buffer = lines;
        sink.Cap = sizeof(lines);
        pass = ro_test_hevc_text(hevc_text, sizeof(hevc_text), 1419) &&
               ro_dump_parse(hevc_text, &doc, why, sizeof(why)) && doc.Count == 1 &&
               strcmp(doc.Segs[0].Name, "hevc_176x144") == 0 && doc.Segs[0].Count == 1 &&
               doc.Segs[0].Frames[0].Label == 0 && doc.Segs[0].Frames[0].Count == 1419 &&
               doc.Segs[0].Frames[0].StatedEntries == 1419 &&
               doc.Segs[0].Frames[0].StatedAddresses == 15 &&
               doc.Segs[0].Frames[0].EncCount == 1 && doc.MapCount == 0;
        if (pass) {
            int addresses = 0;
            int e;

            for (e = 0; e < doc.Segs[0].Frames[0].Count; e++) {
                if ((doc.Segs[0].Frames[0].Entries[e].Flags & RO_CMP_FLAG_IOVA) != 0u)
                    addresses++;
            }
            pass = addresses == 15;
        }
        pass = pass &&
               ro_cmp_skip_segment(&sink, &doc.Segs[0], ro_segment_lookup("hevc_176x144")) == 0 &&
               lines[0] == '\0';
        ro_check(report, "dump-parse-enc-hevc", pass,
                 "the HEVC count line with its two readings did not read back as one frame of"
                 " hevc_176x144 with 1419 entries and 15 addresses, or the segment was skipped");
        ro_dump_free(&doc);
    }

    /* HEVC 的条数行尾只写了第一组读数（缺 `, 0x3B8 0x…`）：行形认得而尾不对，按读入
     * 错误处理，原因写那一行。 */
    {
        static const char k_hevc_tail_short[] =
            "DUMP hevc_176x144 frame 0: entries 1419 addresses 15, 0x3B4 0x001C0001";
        RoDumpDoc doc;

        memset(&doc, 0, sizeof(doc));
        pass = ro_dump_parse(k_hevc_tail_short, &doc, why, sizeof(why)) == 0 &&
               strstr(why, "unexpected tail") != NULL &&
               strstr(why, "0x3B4 0x001C0001") != NULL;
        ro_check(report, "dump-parse-enc-hevc-tail", pass,
                 "a HEVC count line with only the first of its two readings was not reported as"
                 " a read error naming the line");
        ro_dump_free(&doc);
    }

    /* HEVC 的条目数不足：条数行写 1,419、写了 1,418 行 → 整段工具错误，原因写两数。 */
    {
        pass = ro_test_hevc_text(hevc_text, sizeof(hevc_text), 1418) &&
               ro_test_enc_compare(hevc_text, 0u, 0u, &stats, lines, sizeof(lines), why,
                                   sizeof(why)) == 0;
        pass = pass && stats.Compared == 0 && strstr(why, "1418") != NULL &&
               strstr(why, "1419") != NULL;
        ro_check(report, "dump-parse-enc-hevc-count", pass,
                 "1418 entry lines under an entries line of 1419 were not reported as a tool error"
                 " with both counts and no comparison");
    }
    /* JPEG 编码段：条数行 `entries <n> addresses <m>`（没有等号）与 184 行 entry，前后夹
     * INFO 与 TEST 行。输入是 jpege_small_1280x720 第 0 帧的真实写表：184 条、3 条地址。 */
    {
        RoDumpDoc doc;

        memset(&doc, 0, sizeof(doc));
        pass = ro_test_jpeg_text(jpeg_text, sizeof(jpeg_text), 184) &&
               ro_dump_parse(jpeg_text, &doc, why, sizeof(why)) && doc.Count == 1 &&
               strcmp(doc.Segs[0].Name, "jpege_small_1280x720") == 0 &&
               doc.Segs[0].Count == 1 && doc.Segs[0].Frames[0].Label == 0 &&
               doc.Segs[0].Frames[0].Count == 184 &&
               doc.Segs[0].Frames[0].StatedEntries == 184 &&
               doc.Segs[0].Frames[0].StatedAddresses == 3 &&
               doc.Segs[0].Frames[0].EncCount == 1 && doc.MapCount == 0;
        if (pass) {
            int addresses = 0;
            int e;

            for (e = 0; e < doc.Segs[0].Frames[0].Count; e++) {
                if ((doc.Segs[0].Frames[0].Entries[e].Flags & RO_CMP_FLAG_IOVA) != 0u)
                    addresses++;
            }
            pass = addresses == 3;
        }
        ro_check(report, "dump-parse-enc-jpeg", pass,
                 "the count line and 184 entry lines of jpege_small_1280x720 with INFO and TEST"
                 " lines around them did not read back as one frame with 184 entries and 3"
                 " addresses");
        ro_dump_free(&doc);
    }

    /* JPEG 的条目数不足：条数行写 184、写了 183 行 → 整段工具错误，原因写两数。 */
    {
        pass = ro_test_jpeg_text(jpeg_text, sizeof(jpeg_text), 183) &&
               ro_test_enc_compare_client(jpeg_text, 0u, 0u, 19, &stats, lines, sizeof(lines), why,
                                          sizeof(why)) == 0;
        pass = pass && stats.Compared == 0 && strstr(why, "183") != NULL &&
               strstr(why, "184") != NULL;
        ro_check(report, "dump-parse-enc-jpeg-count", pass,
                 "183 entry lines under an entries line of 184 were not reported as a tool error"
                 " with both counts and no comparison");
    }

    /* 两边同一份写表：1,341 条全部相符，unknown 为 0。 */
    {
        pass = ro_test_enc_text(text, sizeof(text), 1341, 0) &&
               ro_test_enc_compare(text, 0u, 0u, &stats, lines, sizeof(lines), why, sizeof(why)) ==
                   1;
        pass = pass && stats.Compared == 1341 && stats.Unknown == 0 && stats.Frames == 1 &&
               lines[0] == '\0';
        ro_check(report, "cmp-enc-equal", pass,
                 "one frame of 1341 write-table entries compared against itself was not 1341"
                 " comparisons with no difference");
    }

    /* MPP 的 0x300 取 0x1F00（设想值）而写表是 0x1E14：一处未解释差异，退出码 1。 */
    {
        pass = ro_test_enc_text(text, sizeof(text), 1341, 0) &&
               ro_test_enc_compare(text, 0x300u, 0x00001F00u, &stats, lines, sizeof(lines), why,
                                   sizeof(why)) == 1;
        pass = pass && stats.Compared == 1341 && stats.Unknown == 1 &&
               strstr(lines, "DIFF base_176x144 frame 0 reg=0x300") != NULL;
        pass = pass && ro_cmp_exit_code(0, stats.Unknown, 0, 0) == RO_EXIT_CHECK;
        ro_check(report, "cmp-enc-diff", pass,
                 "0x300 written as 0x1F00 against the table's 0x1E14 was not one DIFF line on"
                 " 0x300 with unknown 1 and exit code 1");
    }

    /* HEVC 两边同一份写表：1,419 条全部相符。地址表在格式 0x101 下也是 32 个偏移，全部落在
     * 可写表里，两边同为 0 或同为非 0 的都记 addr_ok（其中 15 条是本帧真的地址，其余 17 条两边
     * 都写 0），其余 1,387 条相等，unknown 为 0。 */
    {
        pass = ro_test_hevc_text(hevc_text, sizeof(hevc_text), 1419) &&
               ro_test_enc_compare(hevc_text, 0u, 0u, &stats, lines, sizeof(lines), why,
                                   sizeof(why)) == 1;
        pass = pass && stats.Compared == 1419 && stats.Equal == 1387 && stats.AddrOk == 32 &&
               stats.Unknown == 0 && stats.Frames == 1 && lines[0] == '\0';
        ro_check(report, "cmp-enc-hevc-equal", pass,
                 "one frame of 1419 HEVC write-table entries compared against itself was not 1419"
                 " comparisons with no difference");
    }

    /* HEVC 的 MPP 一侧 0x300 取 0x00201B15（设想值：帧 QP 27）而写表是 0x00201A15（QP 26）：
     * 一处未解释差异，退出码 1。 */
    {
        pass = ro_test_hevc_text(hevc_text, sizeof(hevc_text), 1419) &&
               ro_test_enc_compare(hevc_text, 0x300u, 0x00201B15u, &stats, lines, sizeof(lines),
                                   why, sizeof(why)) == 1;
        pass = pass && stats.Compared == 1419 && stats.Unknown == 1 &&
               strstr(lines, "DIFF hevc_176x144 frame 0 reg=0x300") != NULL;
        pass = pass && ro_cmp_exit_code(0, stats.Unknown, 0, 0) == RO_EXIT_CHECK;
        ro_check(report, "cmp-enc-hevc-diff", pass,
                 "0x300 written as 0x00201B15 against the table's 0x00201A15 was not one DIFF line"
                 " on 0x300 with unknown 1 and exit code 1");
    }

    /* 格式号决定取哪一张可写表：0x1B00 在 HEVC 一张（0x1B00～0x1B84，帧内预分析的分类表）
     * 里，H.264 一张里没有它（那一带是保留）。 */
    {
        const RKG_VID_VALID_UNIT *unit = RkgVidValidUnitOf((uint32_t)3);
        uint32_t hevc_only = 0x1B00u;

        pass = unit != NULL && unit->Writable != NULL &&
               unit->Writable(0x101u, hevc_only, NULL) == 1u &&
               unit->Writable(0x100u, hevc_only, NULL) == 0u;
        ro_check(report, "cmp-enc-hevc-table", pass,
                 "0x1B00 was not writable under format 0x101 and unwritable under format 0x100");
    }
    /* JPEG 两边同一份写表：184 条全部相符。地址表在格式 0x402 下是 10 个偏移，其中 3 条是本帧
     * 真的地址、7 条两边都写 0，因此 10 条记 addr_ok、其余 174 条相等，unknown 为 0。 */
    {
        pass = ro_test_jpeg_text(jpeg_text, sizeof(jpeg_text), 184) &&
               ro_test_enc_compare_client(jpeg_text, 0u, 0u, 19, &stats, lines, sizeof(lines), why,
                                          sizeof(why)) == 1;
        pass = pass && stats.Compared == 184 && stats.Equal == 174 && stats.AddrOk == 10 &&
               stats.Unknown == 0 && stats.Frames == 1 && lines[0] == '\0';
        ro_check(report, "cmp-enc-jpeg-equal", pass,
                 "one frame of 184 JPEG write-table entries compared against itself was not 184"
                 " comparisons (174 equal, 10 addr_ok) with no difference");
    }

    /* JPEG 的 MPP 一侧 0x19C 的行数字段（bit28～20）取 44（设想值）而写表是 45：一处未解释
     * 差异，退出码 1。 */
    {
        pass = ro_test_jpeg_text(jpeg_text, sizeof(jpeg_text), 184) &&
               ro_test_enc_compare_client(jpeg_text, 0x19Cu, 0x02C05060u, 19, &stats, lines,
                                          sizeof(lines), why, sizeof(why)) == 1;
        pass = pass && stats.Compared == 184 && stats.Unknown == 1 &&
               strstr(lines, "DIFF jpege_small_1280x720 frame 0 reg=0x19C") != NULL;
        pass = pass && ro_cmp_exit_code(0, stats.Unknown, 0, 0) == RO_EXIT_CHECK;
        ro_check(report, "cmp-enc-jpeg-diff", pass,
                 "0x19C written as 0x02C05060 against the table's 0x02D05060 was not one DIFF"
                 " line on 0x19C with unknown 1 and exit code 1");
    }

    /* intra_352x288：编码表登记了不比，写一行 SKIP 与原因；base_176x144 同一调用返回 0。 */
    {
        RoDumpDoc doc;
        RoCmpSink sink;

        memset(&doc, 0, sizeof(doc));
        memset(&sink, 0, sizeof(sink));
        sink.Buffer = lines;
        sink.Cap = sizeof(lines);
        pass = ro_dump_parse(k_intra_dump, &doc, why, sizeof(why)) && doc.Count == 1;
        pass = pass &&
               ro_cmp_skip_segment(&sink, &doc.Segs[0], ro_segment_lookup("intra_352x288")) == 1;
        pass = pass &&
               strcmp(lines, "SKIP intra_352x288: mpp makes every intra frame an IDR frame"
                             " (mpp_enc_refs.c), so the two non-IDR I frames have no MPP"
                             " counterpart\n") == 0;
        lines[0] = '\0';
        sink.Len = 0u;
        pass = pass &&
               ro_cmp_skip_segment(&sink, &doc.Segs[0], ro_segment_lookup("base_176x144")) == 0 &&
               lines[0] == '\0';
        ro_check(report, "cmp-enc-skip-intra", pass,
                 "intra_352x288 was not skipped with the reason the encode table registers, or a"
                 " compared encoder segment was skipped");
        ro_dump_free(&doc);
    }

    /* hevc_intra_352x288：编码表登记了不比（探针这一段的 IDR、CRA、CRA、P 里两帧 CRA 没有
     * 对应作业），写一行 SKIP 与那句原因，不是工具错误、不计入 segments=。 */
    {
        RoDumpDoc doc;
        RoCmpSink sink;

        memset(&doc, 0, sizeof(doc));
        memset(&sink, 0, sizeof(sink));
        sink.Buffer = lines;
        sink.Cap = sizeof(lines);
        pass = ro_dump_parse(k_hevc_intra_dump, &doc, why, sizeof(why)) && doc.Count == 1 &&
               strcmp(doc.Segs[0].Name, "hevc_intra_352x288") == 0;
        pass = pass && ro_cmp_skip_segment(&sink, &doc.Segs[0],
                                           ro_segment_lookup("hevc_intra_352x288")) == 1;
        pass = pass &&
               strcmp(lines, "SKIP hevc_intra_352x288: mpp makes every intra frame an IDR frame"
                             " (mpp_enc_refs.c), so the two CRA frames have no MPP"
                             " counterpart\n") == 0;
        ro_check(report, "cmp-enc-skip-hevc-intra", pass,
                 "hevc_intra_352x288 was not skipped with the reason the encode table registers");
        ro_dump_free(&doc);
    }
    /* jpege_single_1920x1080：编码表登记了不比（同一尺寸在 RK3588 上必分四段），写一行 SKIP
     * 与那句原因，不计入 segments=；四段的一段参与比较，同一调用返回 0。 */
    {
        static const char k_jpeg_single_dump[] =
            "DUMP jpege_single_1920x1080 frame 0: entries 184 addresses 3\n"
            "DUMP jpege_single_1920x1080 frame 0: entry 0 reg=0x000 flags=0x0000"
            " value=0x03020303\n";
        RoDumpDoc doc;
        RoCmpSink sink;

        memset(&doc, 0, sizeof(doc));
        memset(&sink, 0, sizeof(sink));
        sink.Buffer = lines;
        sink.Cap = sizeof(lines);
        pass = ro_dump_parse(k_jpeg_single_dump, &doc, why, sizeof(why)) && doc.Count == 1 &&
               strcmp(doc.Segs[0].Name, "jpege_single_1920x1080") == 0;
        pass = pass && ro_cmp_skip_segment(&sink, &doc.Segs[0],
                                           ro_segment_lookup("jpege_single_1920x1080")) == 1;
        pass = pass && strcmp(lines, "SKIP jpege_single_1920x1080: mpp splits every picture"
                                     " larger than 1280x720 into four parts on rk3588"
                                     " (hal_jpege_vepu2_get_task), so the undivided job has no"
                                     " MPP counterpart\n") == 0;
        lines[0] = '\0';
        sink.Len = 0u;
        pass = pass && ro_cmp_skip_segment(&sink, &doc.Segs[0],
                                           ro_segment_lookup("jpege_parts4_1920x1080")) == 0 &&
               lines[0] == '\0';
        ro_check(report, "cmp-enc-skip-jpeg-single", pass,
                 "jpege_single_1920x1080 was not skipped with the reason the encode table"
                 " registers, or the four-part JPEG segment was skipped");
        ro_dump_free(&doc);
    }

    /* MPP 少一个作业（一帧、0 个作业）：整段工具错误，原因写作业数与帧数。 */
    {
        RoDumpDoc doc;

        memset(&doc, 0, sizeof(doc));
        pass = ro_test_enc_text(text, sizeof(text), 1341, 0) &&
               ro_dump_parse(text, &doc, why, sizeof(why)) && doc.Count == 1 &&
               doc.Segs[0].Count == 1;
        if (pass) {
            pass = ro_test_compare_seg(ro_segment_lookup(doc.Segs[0].Name), doc.Segs[0].Frames, 1,
                                       NULL, 0, NULL, 0, NULL, 0, &stats, lines, sizeof(lines), why,
                                       sizeof(why)) == 0;
            pass = pass && strstr(why, "mpp jobs 0") != NULL &&
                   strstr(why, "dump frames 1") != NULL && stats.Compared == 0;
        }
        ro_check(report, "cmp-enc-job-count", pass,
                 "one frame with no MPP job was not reported as a tool error with the job and frame"
                 " counts");
        ro_dump_free(&doc);
    }
}

/* ROI 配置块的六项自测：读入、内存表的相同与不同、两块缓冲内偏移的比法，以及编码段放宽
 * 之后解码段仍按工具的输入错误处理。输入取 roi_h264_rel_1920x1080 第 0 帧的真实写表与按
 * 同一矩形重新生成的两块配置块。 */
static void ro_cmp_enc_roi_selftest(RoTestReport *report)
{
    static char text[RO_TEST_ROI_TEXT_BYTES];
    static uint8_t qp_mpp[RO_TEST_ROI_QP_BYTES];
    char why[256];
    char lines[1024];
    RoCmpStats stats;
    int pass;

    ro_test_roi_tables();

    /* 一帧的块图、1,341 条写表与两张表读回来：两块的名字与字节数、两张表的表头与字节数，
     * 十六进制行的 CRC32 与表头相同（ro_cmp_mem_input 逐张核对）。 */
    {
        RoDumpDoc doc;

        memset(&doc, 0, sizeof(doc));
        pass = ro_crc32(g_ro_test_roi_base, RO_TEST_ROI_BASE_BYTES) == RO_TEST_ROI_BASE_CRC &&
               ro_crc32(g_ro_test_roi_qp, RO_TEST_ROI_QP_BYTES) == RO_TEST_ROI_QP_CRC &&
               ro_test_roi_text(text, sizeof(text)) &&
               ro_dump_parse(text, &doc, why, sizeof(why));
        if (pass) {
            const RoDumpSeg *dumped = &doc.Segs[0];
            const RoDumpFrame *frame = &dumped->Frames[0];

            pass = doc.Count == 1 && dumped->Count == 1 && dumped->BlockCount == 2 &&
                   strcmp(dumped->Blocks[0].Name, "roi_base") == 0 &&
                   dumped->Blocks[0].Size == RO_TEST_ROI_BASE_BYTES &&
                   strcmp(dumped->Blocks[1].Name, "roi_qp") == 0 &&
                   dumped->Blocks[1].Size == RO_TEST_ROI_QP_BYTES && frame->Count == 1341 &&
                   frame->StatedEntries == 1341 && frame->StatedAddresses == 15 &&
                   frame->TableCount == 2 && strcmp(frame->Tables[0].Name, "roi_base") == 0 &&
                   frame->Tables[0].Bytes == RO_TEST_ROI_BASE_BYTES &&
                   frame->Tables[0].DataLen == RO_TEST_ROI_BASE_BYTES &&
                   frame->Tables[0].Crc == RO_TEST_ROI_BASE_CRC &&
                   strcmp(frame->Tables[1].Name, "roi_qp") == 0 &&
                   frame->Tables[1].Bytes == RO_TEST_ROI_QP_BYTES &&
                   frame->Tables[1].DataLen == RO_TEST_ROI_QP_BYTES &&
                   frame->Tables[1].Crc == RO_TEST_ROI_QP_CRC;
            pass = pass && ro_cmp_mem_input(dumped, why, sizeof(why));
            pass = pass && memcmp(frame->Tables[0].Data, g_ro_test_roi_base,
                                  RO_TEST_ROI_BASE_BYTES) == 0 &&
                   memcmp(frame->Tables[1].Data, g_ro_test_roi_qp,
                          RO_TEST_ROI_QP_BYTES) == 0;
        }
        ro_check(report, "dump-parse-enc-mem", pass,
                 "the block map, the 1341 entries and the two roi tables did not read back with"
                 " the byte counts, the crc and the content of the dump");
        ro_dump_free(&doc);
    }

    /* 两边同一份写表与同样的字节：1,341 次比较、两张表逐字节相同。 */
    {
        memcpy(qp_mpp, g_ro_test_roi_qp, sizeof(qp_mpp));
        pass = ro_test_roi_compare(text, qp_mpp, 0, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.Frames == 1 && stats.Compared == 1341 && stats.AddrOk == 32 &&
               stats.Equal == 1309 && stats.Unknown == 0 && stats.MemTables == 2 &&
               stats.MemEqual == 2 && stats.MemKnown == 0 && stats.MemUnknown == 0;
        ro_check(report, "cmp-enc-mem-equal", pass,
                 "the same write table and the same two tables were not counted as 1341"
                 " comparisons, two equal tables and nothing else");
    }

    /* MPP 一侧 QP 块的第 976 字节（块下标 488 的 QP 项的低字节）加 1：一行 MEMDIFF，记
     * mem_unknown。 */
    {
        memcpy(qp_mpp, g_ro_test_roi_qp, sizeof(qp_mpp));
        qp_mpp[976] += 1u;
        pass = ro_test_roi_compare(text, qp_mpp, 1, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.MemTables == 2 && stats.MemEqual == 1 && stats.MemKnown == 0 &&
               stats.MemUnknown == 1 && stats.Unknown == 0;
        pass = pass && strstr(lines, "MEMDIFF roi_h264_rel_1920x1080 frame 0 table roi_qp"
                                     " first=0x3D0 bytes=1 ") != NULL &&
               strstr(lines, " mpp=017A007A") != NULL && strstr(lines, " ours=007A007A") != NULL;
        ro_check(report, "cmp-enc-mem-diff", pass,
                 "one byte more in the MPP QP table was not reported as one MEMDIFF line at"
                 " 0x3D0 with one unknown table");
    }

    /* 两块配置块的地址落在块图里、两边的缓冲内偏移都是 0：两次 addroff_ok，不写 ADDROFF
     * 行。 */
    {
        memcpy(qp_mpp, g_ro_test_roi_qp, sizeof(qp_mpp));
        pass = ro_test_roi_compare(text, qp_mpp, 1, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.AddroffOk == 2 && stats.AddroffKnown == 0 &&
               stats.AddroffLayout == 0 && stats.AddroffUnknown == 0 &&
               strstr(lines, "ADDROFF") == NULL && strstr(lines, "MEMDIFF") == NULL;
        ro_check(report, "cmp-enc-addroff-block", pass,
                 "the two config block addresses of an encoder segment were not counted as two"
                 " equal offsets without an ADDROFF line");
    }

    /* 同一帧里别的地址寄存器（输入地址 0x20000000 一类）不在两块之内：不记工具错误，照
     * "只比有没有写"计入 addr_ok。 */
    {
        memcpy(qp_mpp, g_ro_test_roi_qp, sizeof(qp_mpp));
        why[0] = '\0';
        pass = ro_test_roi_compare(text, qp_mpp, 1, &stats, lines, sizeof(lines), why,
                                   sizeof(why));
        pass = pass && stats.AddrOk == 32 && stats.AddroffUnknown == 0 && why[0] == '\0' &&
               strstr(lines, "ADDROFF") == NULL;
        ro_check(report, "cmp-enc-addr-outside-block", pass,
                 "an address outside every block of an encoder segment was reported as a tool"
                 " error instead of being counted in addr_ok");
    }

    /* 解码段的同一情形仍记工具错误，原因行与改动前相同。 */
    {
        const RoSegment *seg = &k_ro_segments[ro_segment_find("hevc-main-320x240")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "priv";
        c.gpu = 0x20001000ull;
        c.size = 45056ull;
        c.reg = 0x284u;
        c.ours = 0x30000000u;
        c.mpp_value = 0x40u;

        pass = !ro_test_compare_addr(seg, &c, NULL, 0, NULL, 0, 0, &stats, lines, sizeof(lines),
                                     why, sizeof(why));
        pass = pass && strcmp(why, "frame 0 reg=0x284: address 0x30000000 is outside every DUMPMAP"
                                   " block") == 0;
        pass = pass && ro_cmp_exit_code(1, 0, 0, 0) == RO_EXIT_TOOL;
        ro_check(report, "cmp-dec-addr-outside-block", pass,
                 "a decode segment with an address outside every block was not reported as a tool"
                 " error with the address and the register");
    }
}

int ro_cmp_selftest(RoTestReport *report)
{
    char why[256];
    char lines[2048];
    RoCmpStats stats;
    int pass;
    int i;

    memset(lines, 0, sizeof(lines));

    /* 读入：三行条目、一行 entries=、一帧不提交的项。 */
    {
        RoDumpDoc doc;

        memset(&doc, 0, sizeof(doc));
        pass = ro_dump_parse(k_ro_test_dump, &doc, why, sizeof(why));
        if (pass) {
            pass = doc.Count == 1 && strcmp(doc.Segs[0].Name, "testseg") == 0 &&
                   doc.Segs[0].Count == 2 && doc.Segs[0].Frames[0].Label == 0 &&
                   doc.Segs[0].Frames[0].Count == 3 &&
                   doc.Segs[0].Frames[0].StatedEntries == 3 &&
                   doc.Segs[0].Frames[1].Label == 5 &&
                   doc.Segs[0].Frames[1].NotSubmitted == 1 &&
                   doc.Segs[0].Frames[1].Count == 0;
        }
        ro_check(report, "dump-parse-frames", pass,
                 "the three entries, the entries= line and the not submitted frame did not read back"
                 " as one submitted frame");
        ro_dump_free(&doc);
    }

    /* 条目数与 entries= 不符：整段记工具错误，原因写两数。 */
    {
        RoDumpEntry ent[3];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJob job;
        const RoJob *jobs[1];

        ent[0].Offset = 0x030u; ent[0].Value = 0x00000001u; ent[0].Flags = 0u;
        ent[1].Offset = 0x034u; ent[1].Value = 0x00000002u; ent[1].Flags = 0u;
        ent[2].Offset = 0x200u; ent[2].Value = 0x30000000u; ent[2].Flags = 0x0001u;
        ro_test_frame(&frames[0], ent, 3);
        frames[0].StatedEntries = 164;
        regs[0].Offset = 0x030u; regs[0].Value = 0x00000001u; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        jobs[0] = &job;

        pass = !ro_test_compare(frames, 1, jobs, 1, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 0 && strstr(why, "3 entries") != NULL &&
               strstr(why, "164") != NULL;
        ro_check(report, "dump-entry-count-mismatch", pass,
                 "a frame with 3 entries and entries= 164 was not reported as a tool error with both"
                 " counts and no comparison");
    }

    /* 非地址寄存器两边相同：equal 加 1。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJob job;
        const RoJob *jobs[1];

        ent[0].Offset = 0x030u; ent[0].Value = 0x12345678u; ent[0].Flags = 0u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x030u; regs[0].Value = 0x12345678u; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        jobs[0] = &job;

        pass = ro_test_compare(frames, 1, jobs, 1, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 1 && stats.Equal == 1 && stats.Unknown == 0;
        ro_check(report, "cmp-equal", pass,
                 "two equal non-address registers were not counted as one equal and nothing else");
    }

    /* 已知差异表的掩码覆盖全部不同的位：known 加 1，unknown 不变。 */
    {
        static const RoKnownDiff known_full[1] = {
            { 1, 1, 0x030u, 0x0000000Fu, 0u, 0u, 0u, 0u, 0u, 0u, "test-mask-full",
              "the test masks every differing bit", "this file" }
        };
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJob job;
        const RoJob *jobs[1];

        ent[0].Offset = 0x030u; ent[0].Value = 0x00000003u; ent[0].Flags = 0u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x030u; regs[0].Value = 0x0000000Cu; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        jobs[0] = &job;

        pass = ro_test_compare(frames, 1, jobs, 1, known_full, 1, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 1 && stats.Known == 1 && stats.Unknown == 0;
        ro_check(report, "cmp-known-mask-full", pass,
                 "a difference whose every bit is in the known mask was not counted as known only");
    }

    /* 掩码只覆盖一部分：unknown 加 1，DIFF 行的 xor 是去掉掩码之前的异或值。 */
    {
        static const RoKnownDiff known_part[1] = {
            { 1, 1, 0x030u, 0x00000003u, 0u, 0u, 0u, 0u, 0u, 0u, "test-mask-part",
              "the test masks only two of the bits", "this file" }
        };
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJob job;
        const RoJob *jobs[1];
        char line[512];

        ent[0].Offset = 0x030u; ent[0].Value = 0x00000003u; ent[0].Flags = 0u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x030u; regs[0].Value = 0x0000000Cu; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        jobs[0] = &job;

        pass = ro_test_compare(frames, 1, jobs, 1, known_part, 1, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 1 && stats.Known == 0 && stats.Unknown == 1;
        ro_cmp_diff_line(line, sizeof(line), k_ro_segments[0].Name, 0, 0x030u, "value", 1,
                         0x0000000Cu, 1, 0x00000003u, NULL, NULL);
        pass = pass && strstr(line, "class=value") != NULL &&
               strstr(line, "xor=0x0000000F") != NULL && strstr(line, "known=") == NULL;
        ro_check(report, "cmp-known-mask-partial", pass,
                 "a difference outside the known mask was not counted as unknown with the unmasked"
                 " xor");
    }

    /* 地址寄存器两边都非 0（取值不同）：addr_ok 加 1。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJob job;
        const RoJob *jobs[1];

        ent[0].Offset = 0x200u; ent[0].Value = 0x31000000u; ent[0].Flags = 0x0001u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x200u; regs[0].Value = 0x30000000u; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        jobs[0] = &job;

        pass = ro_test_compare(frames, 1, jobs, 1, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 1 && stats.AddrOk == 1 && stats.Unknown == 0;
        ro_check(report, "cmp-addr-both-nonzero", pass,
                 "two different non-zero addresses were not counted as one addr_ok");
    }

    /* 地址寄存器 MPP 为 0、我方非 0：unknown 加 1，class=addr。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJob job;
        const RoJob *jobs[1];
        char line[512];

        ent[0].Offset = 0x200u; ent[0].Value = 0x30000000u; ent[0].Flags = 0x0001u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x200u; regs[0].Value = 0x00000000u; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        jobs[0] = &job;

        pass = ro_test_compare(frames, 1, jobs, 1, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 1 && stats.AddrOk == 0 && stats.Unknown == 1;
        ro_cmp_diff_line(line, sizeof(line), k_ro_segments[0].Name, 0, 0x200u, "addr", 1,
                         0x00000000u, 1, 0x30000000u, NULL, NULL);
        pass = pass && strstr(line, "class=addr") != NULL &&
               strstr(line, "mpp=0x00000000") != NULL;
        ro_check(report, "cmp-addr-mpp-zero", pass,
                 "an address written as zero by MPP against a non-zero address was not counted as"
                 " unknown of class addr");
    }

    /* 非地址寄存器我方缺、MPP 为 0：absent_zero 加 1，不写 DIFF 行。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[2];
        RoJob job;
        const RoJob *jobs[1];

        ent[0].Offset = 0x034u; ent[0].Value = 0x00000001u; ent[0].Flags = 0u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x030u; regs[0].Value = 0x00000000u; regs[0].Size = 0u;
        regs[1].Offset = 0x034u; regs[1].Value = 0x00000001u; regs[1].Size = 0u;
        ro_test_job(&job, regs, 2);
        jobs[0] = &job;

        pass = ro_test_compare(frames, 1, jobs, 1, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 2 && stats.Equal == 1 && stats.AbsentZero == 1 &&
               stats.Unknown == 0;
        ro_check(report, "cmp-absent-zero", pass,
                 "an offset missing from the dump against a zero written by MPP was not counted as"
                 " absent_zero only");
    }

    /* 非地址寄存器我方缺、MPP 非 0：unknown 加 1，DIFF 行写 ours=absent。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[2];
        RoJob job;
        const RoJob *jobs[1];
        char line[512];

        ent[0].Offset = 0x034u; ent[0].Value = 0x00000001u; ent[0].Flags = 0u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x030u; regs[0].Value = 0x00000010u; regs[0].Size = 0u;
        regs[1].Offset = 0x034u; regs[1].Value = 0x00000001u; regs[1].Size = 0u;
        ro_test_job(&job, regs, 2);
        jobs[0] = &job;

        pass = ro_test_compare(frames, 1, jobs, 1, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 2 && stats.Equal == 1 && stats.Unknown == 1;
        ro_cmp_diff_line(line, sizeof(line), k_ro_segments[0].Name, 0, 0x030u, "value", 1,
                         0x00000010u, 0, 0u, NULL, NULL);
        pass = pass && strstr(line, "ours=absent") != NULL;
        ro_check(report, "cmp-ours-absent-nonzero", pass,
                 "an offset missing from the dump against a non-zero MPP value was not counted as"
                 " unknown with ours=absent");
    }

    /* 可写表以外的偏移（0x028）只在 MPP 一方：不比、不计。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[2];
        RoJob job;
        const RoJob *jobs[1];

        ent[0].Offset = 0x034u; ent[0].Value = 0x00000000u; ent[0].Flags = 0u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x028u; regs[0].Value = 0x00000001u; regs[0].Size = 0u;
        regs[1].Offset = 0x034u; regs[1].Value = 0x00000000u; regs[1].Size = 0u;
        ro_test_job(&job, regs, 2);
        jobs[0] = &job;

        pass = ro_test_compare(frames, 1, jobs, 1, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 1 && stats.Equal == 1 && stats.Unknown == 0;
        ro_check(report, "cmp-offset-outside-table", pass,
                 "the 0x028 write outside the unit writable table was counted in the comparison");
    }

    /* 两边帧数不同（2 对 3）：SEGERR 一行，退出码 2。 */
    {
        RoDumpEntry ent[2][1];
        RoDumpFrame frames[2];
        RoJobReg regs[3][1];
        RoJob job[3];
        const RoJob *jobs[3];

        for (i = 0; i < 2; i++) {
            ent[i][0].Offset = 0x030u; ent[i][0].Value = 0x00000001u; ent[i][0].Flags = 0u;
            ro_test_frame(&frames[i], ent[i], 1);
        }
        for (i = 0; i < 3; i++) {
            regs[i][0].Offset = 0x030u; regs[i][0].Value = 0x00000001u; regs[i][0].Size = 0u;
            ro_test_job(&job[i], regs[i], 1);
            jobs[i] = &job[i];
        }

        pass = !ro_test_compare(frames, 2, jobs, 3, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Compared == 0 && strstr(why, "mpp jobs 3") != NULL &&
               strstr(why, "dump frames 2") != NULL &&
               ro_cmp_exit_code(1, 0, 0, 0) == RO_EXIT_TOOL;
        ro_check(report, "cmp-frame-count-mismatch", pass,
                 "2 dump frames against 3 MPP jobs were not reported as a tool error with both"
                 " counts and exit code 2");
    }

    /* 全部相符退出 0；有一处未解释差异退出 1。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJob job;
        const RoJob *jobs[1];

        ent[0].Offset = 0x030u; ent[0].Value = 0x00000001u; ent[0].Flags = 0u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x030u; regs[0].Value = 0x00000001u; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        jobs[0] = &job;

        pass = ro_test_compare(frames, 1, jobs, 1, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Unknown == 0 && ro_cmp_exit_code(0, stats.Unknown, 0, 0) == RO_EXIT_OK;

        ent[0].Value = 0x00000002u;
        pass = pass && ro_test_compare(frames, 1, jobs, 1, NULL, 0, &stats, why, sizeof(why));
        pass = pass && stats.Unknown == 1 && ro_cmp_exit_code(0, stats.Unknown, 0, 0) == RO_EXIT_CHECK;
        ro_check(report, "cmp-exit-codes", pass,
                 "a matching segment did not give exit code 0 or one unexplained difference did"
                 " not give exit code 1");
    }

    /* 已知差异项带 MppBits：MPP 一侧的位等于 MppBits 时放通，不等时不放通。 */
    {
        static const RoKnownDiff known_mpp[1] = {
            { 1, 1, 0x030u, 0x0000000Fu, RO_KNOWN_F_MPP_BITS, 0x0000000Cu, 0u, 0u, 0u, 0u,
              "test-mpp-bits", "the test requires MPP to write 0xC", "this file" }
        };
        static const uint32_t off[1] = { 0x030u };
        uint32_t mpp[1] = { 0x0000000Cu };
        uint32_t ours[1] = { 0x00000003u };

        pass = ro_test_one(off, mpp, ours, 1, known_mpp, 1, NULL, 0, &stats);
        pass = pass && stats.Known == 1 && stats.Unknown == 0;
        mpp[0] = 0x00000008u;
        pass = pass && ro_test_one(off, mpp, ours, 1, known_mpp, 1, NULL, 0, &stats);
        pass = pass && stats.Known == 0 && stats.Unknown == 1;
        ro_check(report, "cmp-known-mpp-bits", pass,
                 "an item that requires MPP to write 0xC did not pass 0xC against 0x3 and refuse 0x8"
                 " against 0x3");
    }

    /* 已知差异项带 OursBits：我方的位等于 OursBits 时放通，不等时不放通。 */
    {
        static const RoKnownDiff known_ours[1] = {
            { 1, 1, 0x030u, 0x0000000Fu, RO_KNOWN_F_OURS_BITS, 0u, 0x00000003u, 0u, 0u, 0u,
              "test-ours-bits", "the test requires us to write 0x3", "this file" }
        };
        static const uint32_t off[1] = { 0x030u };
        uint32_t mpp[1] = { 0x0000000Cu };
        uint32_t ours[1] = { 0x00000003u };

        pass = ro_test_one(off, mpp, ours, 1, known_ours, 1, NULL, 0, &stats);
        pass = pass && stats.Known == 1 && stats.Unknown == 0;
        ours[0] = 0x00000001u;
        pass = pass && ro_test_one(off, mpp, ours, 1, known_ours, 1, NULL, 0, &stats);
        pass = pass && stats.Known == 0 && stats.Unknown == 1;
        ro_check(report, "cmp-known-ours-bits", pass,
                 "an item that requires our side to write 0x3 did not pass 0x3 and refuse 0x1");
    }

    /* 已知差异项带条件：同一帧 0x034 的 bit0 两边都为 1 时放通；只有一边为 1、或一边
     * 缺这个偏移时不放通。 */
    {
        static const RoKnownDiff known_cond[1] = {
            { 1, 1, 0x030u, 0x0000000Fu, RO_KNOWN_F_COND, 0u, 0u, 0x034u, 0x00000001u,
              0x00000001u, "test-cond", "the test requires bit0 of 0x034 on both sides",
              "this file" }
        };
        static const uint32_t off[2] = { 0x030u, 0x034u };
        uint32_t mpp[2] = { 0x0000000Cu, 0x00000001u };
        uint32_t ours[2] = { 0x00000003u, 0x00000001u };

        pass = ro_test_one(off, mpp, ours, 2, known_cond, 1, NULL, 0, &stats);
        pass = pass && stats.Known == 1 && stats.Equal == 1 && stats.Unknown == 0;
        mpp[1] = 0x00000000u;
        pass = pass && ro_test_one(off, mpp, ours, 2, known_cond, 1, NULL, 0, &stats);
        pass = pass && stats.Known == 0 && stats.Unknown == 2;
        /* 我方缺 0x034：只给 0x030 一条，MPP 两条。 */
        {
            RoDumpEntry ent[1];
            RoJobReg regs[2];
            RoDumpFrame frames[1];
            RoJob job;
            const RoJob *jobs[1];

            ent[0].Offset = 0x030u; ent[0].Value = 0x00000003u; ent[0].Flags = 0u;
            ro_test_frame(&frames[0], ent, 1);
            regs[0].Offset = 0x030u; regs[0].Value = 0x0000000Cu; regs[0].Size = 0u;
            regs[1].Offset = 0x034u; regs[1].Value = 0x00000001u; regs[1].Size = 0u;
            ro_test_job(&job, regs, 2);
            jobs[0] = &job;
            pass = pass && ro_test_compare(frames, 1, jobs, 1, known_cond, 1, &stats, why,
                                           sizeof(why));
            pass = pass && stats.Known == 0 && stats.Unknown == 2;
        }
        ro_check(report, "cmp-known-cond", pass,
                 "an item conditioned on bit0 of 0x034 did not pass when both sides set it and"
                 " refuse when one side clears it or lacks the offset");
    }

    /* 同一偏移的两项各管两位：合起来盖住全部不同的位时放通，标识以 + 连接。 */
    {
        static const RoKnownDiff known_two[2] = {
            { 1, 1, 0x030u, 0x00000003u, 0u, 0u, 0u, 0u, 0u, 0u, "test-low", "low two bits",
              "this file" },
            { 1, 1, 0x030u, 0x0000000Cu, 0u, 0u, 0u, 0u, 0u, 0u, "test-high", "high two bits",
              "this file" }
        };
        static const uint32_t off[1] = { 0x030u };
        static const uint32_t mpp[1] = { 0x0000000Cu };
        static const uint32_t ours[1] = { 0x00000003u };
        RoCmpJudge judge;

        pass = ro_test_one(off, mpp, ours, 1, known_two, 2, NULL, 0, &stats);
        pass = pass && stats.Known == 1 && stats.Unknown == 0;
        ro_cmp_judge(1, 1, 0x030u, RO_CMP_CAT_VALUE, 1, 0x0000000Cu, 1, 0x00000003u, NULL, NULL,
                     known_two, 2, NULL, 0, &judge);
        pass = pass && judge.Class == RO_CMP_KNOWN && strcmp(judge.Known, "test-low+test-high") == 0;
        pass = pass && ro_test_one(off, mpp, ours, 1, known_two, 1, NULL, 0, &stats);
        pass = pass && stats.Known == 0 && stats.Unknown == 1;
        ro_check(report, "cmp-known-two-items", pass,
                 "two items on one offset did not together pass a four-bit difference with the ids"
                 " joined by +, or one of them alone passed it");
    }

    /* 地址项：MPP 为 0、我方非 0 时放通；MPP 非 0、我方为 0 时不放通；非地址寄存器
     * 不认地址项。 */
    {
        static const RoKnownDiff known_addr[2] = {
            { 1, 1, 0x200u, 0xFFFFFFFFu, RO_KNOWN_F_ADDR_MPP_ZERO, 0u, 0u, 0u, 0u, 0u,
              "test-addr", "the test lets MPP leave the address 0", "this file" },
            { 1, 1, 0x030u, 0xFFFFFFFFu, RO_KNOWN_F_ADDR_MPP_ZERO, 0u, 0u, 0u, 0u, 0u,
              "test-addr-on-value", "an address item on a value register", "this file" }
        };
        static const uint32_t off[2] = { 0x200u, 0x030u };
        uint32_t mpp[2] = { 0x00000000u, 0x00000000u };
        uint32_t ours[2] = { 0x30000000u, 0x00000001u };

        pass = ro_test_one(off, mpp, ours, 2, known_addr, 2, NULL, 0, &stats);
        pass = pass && stats.Known == 1 && stats.Unknown == 1;
        mpp[0] = 0x30000000u;
        ours[0] = 0x00000000u;
        ours[1] = 0x00000000u;
        pass = pass && ro_test_one(off, mpp, ours, 2, known_addr, 2, NULL, 0, &stats);
        pass = pass && stats.Known == 0 && stats.Unknown == 1 && stats.Equal == 1;
        ro_check(report, "cmp-known-addr-mpp-zero", pass,
                 "an address item did not pass MPP 0 against a non-zero address, or passed the"
                 " reverse, or applied to a value register");
    }

    /* 反方向的地址项：JPEG 编码的 0x0C8（第三个输入平面的地址）在两段五个作业上的真实读数
     * 是 MPP 0x00000040、我方 0x00000000，按 jpeg-enc-unused-plane-addr 记 known。同一个
     * 寄存器反过来（MPP 0、我方非 0）不放通；别的地址寄存器出现反方向也不放通（H.264 的
     * 0x2D0 只登记了"MPP 写 0、我方非 0"那一个方向）。 */
    {
        const RoSegment *jpeg = ro_segment_lookup("jpege_parts4_1920x1080");
        RoDumpEntry ent[1];
        RoJobReg regs[1];
        RoDumpFrame frames[1];
        RoJob job;
        const RoJob *jobs[1];
        RoCmpJudge judge;

        pass = jpeg != NULL;
        jobs[0] = &job;
        ent[0].Offset = 0x0C8u; ent[0].Value = 0x00000000u; ent[0].Flags = 0u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x0C8u; regs[0].Value = 0x00000040u; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);

        pass = ro_test_compare_seg(jpeg, frames, 1, jobs, 1, RO_KNOWN_PTR, RO_KNOWN_COUNT,
                                   k_ro_layout, RO_LAYOUT_COUNT, &stats, lines, sizeof(lines), why,
                                   sizeof(why)) != 0;
        pass = pass && stats.Compared == 1 && stats.Known == 1 && stats.Unknown == 0 &&
               stats.AddrOk == 0;
        ro_cmp_judge(6, 0x402, 0x0C8u, RO_CMP_CAT_ADDR, 1, 0x00000040u, 1, 0x00000000u, NULL, NULL,
                     RO_KNOWN_PTR, RO_KNOWN_COUNT, k_ro_layout, RO_LAYOUT_COUNT, &judge);
        pass = pass && judge.Class == RO_CMP_KNOWN &&
               strcmp(judge.Known, "jpeg-enc-unused-plane-addr") == 0;

        /* 同一个寄存器反过来：MPP 没写、我方写了，没有登记的项，记 unknown。 */
        ent[0].Value = 0x00000040u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Value = 0x00000000u;
        ro_test_job(&job, regs, 1);
        pass = pass && ro_test_compare_seg(jpeg, frames, 1, jobs, 1, RO_KNOWN_PTR, RO_KNOWN_COUNT,
                                           k_ro_layout, RO_LAYOUT_COUNT, &stats, lines,
                                           sizeof(lines), why, sizeof(why)) != 0;
        pass = pass && stats.Known == 0 && stats.Unknown == 1 && stats.AddrOk == 0;

        /* 反方向只放通登记过的那一项：0x2D0 的登记项只认 MPP 写 0、我方非 0 这一个方向，
         * 反过来的取值不在任何登记项里，判 unknown。这一处故意用另一个地址寄存器造反例。 */
        ent[0].Offset = 0x2D0u; ent[0].Value = 0x00000000u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x2D0u; regs[0].Value = 0x30000000u;
        ro_test_job(&job, regs, 1);
        pass = pass && ro_test_compare_seg(ro_segment_lookup("pcm-176x144"), frames, 1, jobs, 1,
                                           RO_KNOWN_PTR, RO_KNOWN_COUNT, k_ro_layout,
                                           RO_LAYOUT_COUNT, &stats, lines, sizeof(lines), why,
                                           sizeof(why)) != 0;
        pass = pass && stats.Known == 0 && stats.Unknown == 1 && stats.Compared == 1;
        ro_check(report, "cmp-known-addr-mpp-nonzero", pass,
                 "the reverse address item did not pass MPP 0x40 against 0 on 0x0C8, or passed the"
                 " direction back, or applied to another address register");
    }

    /* VP9 上一帧段 feature（reg068、069，段 1、2）：容错码流 vp90-2-21-resize_inter_320x180_5_1-2
     * 第 11 帧的真实读数——同一帧 reg067 两边都是 0x00000000（上一帧段关闭，段 0 无 feature、
     * abs_delta 为 0），0x110 与 0x114 的 MPP 是 0x000006E6（第 9 帧留下的值）、我方是 0。
     * 两处按 vp9-prev-seg-feature-cleared 记 known。段 3 的一个寄存器（0x118，这份码流没有
     * 数据）同样记 known；同一帧 reg067 任一边非 0 时、或我方写了非 0 的段 feature 时不放通。 */
    {
        const RoSegment *vp9 = ro_segment_lookup("vp9-conf-lf-deltas");
        RoDumpEntry ent[4];
        RoJobReg regs[4];
        RoDumpFrame frames[1];
        RoJob job;
        const RoJob *jobs[1];
        RoCmpJudge judge;

        pass = vp9 != NULL;
        jobs[0] = &job;
        if (pass) {
            ent[0].Offset = 0x10Cu; ent[0].Value = 0x00000000u; ent[0].Flags = 0u;
            ent[1].Offset = 0x110u; ent[1].Value = 0x00000000u; ent[1].Flags = 0u;
            ent[2].Offset = 0x114u; ent[2].Value = 0x00000000u; ent[2].Flags = 0u;
            ent[3].Offset = 0x118u; ent[3].Value = 0x00000000u; ent[3].Flags = 0u;
            ro_test_frame(&frames[0], ent, 4);
            regs[0].Offset = 0x10Cu; regs[0].Value = 0x00000000u; regs[0].Size = 0u;
            regs[1].Offset = 0x110u; regs[1].Value = 0x000006E6u; regs[1].Size = 0u;
            regs[2].Offset = 0x114u; regs[2].Value = 0x000006E6u; regs[2].Size = 0u;
            regs[3].Offset = 0x118u; regs[3].Value = 0x000006E6u; regs[3].Size = 0u;
            ro_test_job(&job, regs, 4);
            pass = ro_test_compare_seg(vp9, frames, 1, jobs, 1, RO_KNOWN_PTR, RO_KNOWN_COUNT,
                                       k_ro_layout, RO_LAYOUT_COUNT, &stats, lines, sizeof(lines),
                                       why, sizeof(why)) != 0;
            pass = pass && stats.Compared == 4 && stats.Known == 3 && stats.Equal == 1 &&
                   stats.Unknown == 0;
            ro_cmp_judge(1, 2, 0x110u, RO_CMP_CAT_VALUE, 1, 0x000006E6u, 1, 0x00000000u,
                         &frames[0], &job, RO_KNOWN_PTR, RO_KNOWN_COUNT, k_ro_layout,
                         RO_LAYOUT_COUNT, &judge);
            pass = pass && judge.Class == RO_CMP_KNOWN &&
                   strcmp(judge.Known, "vp9-prev-seg-feature-cleared") == 0;

            /* reg067 的段 0 有一项 feature（两边都写 0x00000402）：这一帧不是"没有上一帧
             * 的段 feature"，条件不成立，0x110、0x114、0x118 三处记 unknown。 */
            ent[0].Value = 0x00000402u;
            ro_test_frame(&frames[0], ent, 4);
            regs[0].Value = 0x00000402u;
            ro_test_job(&job, regs, 4);
            pass = pass && ro_test_compare_seg(vp9, frames, 1, jobs, 1, RO_KNOWN_PTR,
                                               RO_KNOWN_COUNT, k_ro_layout, RO_LAYOUT_COUNT,
                                               &stats, lines, sizeof(lines), why,
                                               sizeof(why)) != 0;
            pass = pass && stats.Known == 0 && stats.Unknown == 3 && stats.Equal == 1;

            /* 这一项只在"我方这一帧没有上一帧的段 feature"时成立：我方这一处也写非 0 值时，
             * 不是我方缺这段数据，条件不成立，这一处记 unknown，不免除比较。 */
            regs[0].Value = 0x00000000u;
            ent[0].Value = 0x00000000u;
            ent[1].Value = 0x000006DEu;
            ro_test_frame(&frames[0], ent, 4);
            regs[1].Value = 0x000006EEu;
            ro_test_job(&job, regs, 4);
            pass = pass && ro_test_compare_seg(vp9, frames, 1, jobs, 1, RO_KNOWN_PTR,
                                               RO_KNOWN_COUNT, k_ro_layout, RO_LAYOUT_COUNT,
                                               &stats, lines, sizeof(lines), why,
                                               sizeof(why)) != 0;
            pass = pass && stats.Known == 2 && stats.Unknown == 1 && stats.Equal == 1;
        }
        ro_check(report, "cmp-known-prev-seg-feature", pass,
                 "the cleared previous-frame segment features of segments 1 and 2 were not counted"
                 " as known with reg067 clear on both sides, or an item passed with reg067 set on"
                 " one side or with a non-zero own value");
    }

    /* 布局 COVER：我方不小于 MPP 且两边非 0 时记 layout；我方更小、或一方为 0 时
     * 记 unknown。 */
    {
        static const RoLayoutReg lay[1] = {
            { 1, 1, 0x048u, 0x0000FFFFu, RO_LAYOUT_COVER, "test-cover", "the test stride",
              "this file", 0u, 0u, 0u }
        };
        static const uint32_t off[1] = { 0x048u };
        uint32_t mpp[1] = { 0x0000000Bu };
        uint32_t ours[1] = { 0x0000000Cu };

        pass = ro_test_one(off, mpp, ours, 1, NULL, 0, lay, 1, &stats);
        pass = pass && stats.Layout == 1 && stats.Unknown == 0 && stats.Compared == 1;
        mpp[0] = 0x0000000Cu;
        ours[0] = 0x0000000Bu;
        pass = pass && ro_test_one(off, mpp, ours, 1, NULL, 0, lay, 1, &stats);
        pass = pass && stats.Layout == 0 && stats.Unknown == 1;
        mpp[0] = 0x00000000u;
        ours[0] = 0x0000000Cu;
        pass = pass && ro_test_one(off, mpp, ours, 1, NULL, 0, lay, 1, &stats);
        pass = pass && stats.Layout == 0 && stats.Unknown == 1;
        ro_check(report, "cmp-layout-cover", pass,
                 "a cover field did not count 0xC against MPP 0xB as layout, or counted a smaller"
                 " or zero side as layout");
    }

    /* 布局 LEN：我方不大于 MPP 且两边非 0 时记 layout；我方更大时记 unknown。 */
    {
        static const RoLayoutReg lay[1] = {
            { 1, 1, 0x040u, 0xFFFFFFFFu, RO_LAYOUT_LEN, "test-len", "the test length",
              "this file", 0u, 0u, 0u }
        };
        static const uint32_t off[1] = { 0x040u };
        uint32_t mpp[1] = { 0x00000180u };
        uint32_t ours[1] = { 0x00000154u };

        pass = ro_test_one(off, mpp, ours, 1, NULL, 0, lay, 1, &stats);
        pass = pass && stats.Layout == 1 && stats.Unknown == 0;
        mpp[0] = 0x00000100u;
        pass = pass && ro_test_one(off, mpp, ours, 1, NULL, 0, lay, 1, &stats);
        pass = pass && stats.Layout == 0 && stats.Unknown == 1;
        ro_check(report, "cmp-layout-len", pass,
                 "a length field did not count 0x154 against MPP 0x180 as layout, or counted 0x154"
                 " against MPP 0x100 as layout");
    }

    /* 布局 BYTE：两边的起始位都是 8 的倍数时记 layout；有一边不是时记 unknown。 */
    {
        static const RoLayoutReg lay[1] = {
            { 1, 1, 0x040u, 0xFE000000u, RO_LAYOUT_BYTE, "test-byte", "the test start bit",
              "this file", 0u, 0u, 0u }
        };
        static const uint32_t off[1] = { 0x040u };
        uint32_t mpp[1] = { 72u << 25 };
        uint32_t ours[1] = { 0u };

        pass = ro_test_one(off, mpp, ours, 1, NULL, 0, lay, 1, &stats);
        pass = pass && stats.Layout == 1 && stats.Unknown == 0;
        mpp[0] = 68u << 25;
        pass = pass && ro_test_one(off, mpp, ours, 1, NULL, 0, lay, 1, &stats);
        pass = pass && stats.Layout == 0 && stats.Unknown == 1;
        ro_check(report, "cmp-layout-byte", pass,
                 "a start-bit field did not count 72 against 0 as layout, or counted 68 against 0"
                 " as layout");
    }

    /* 布局字段之外还有位不同：记 unknown。 */
    {
        static const RoLayoutReg lay[1] = {
            { 1, 1, 0x048u, 0x0000FFFFu, RO_LAYOUT_COVER, "test-cover", "the test stride",
              "this file", 0u, 0u, 0u }
        };
        static const uint32_t off[1] = { 0x048u };
        static const uint32_t mpp[1] = { 0x0001000Bu };
        static const uint32_t ours[1] = { 0x0000000Cu };

        pass = ro_test_one(off, mpp, ours, 1, NULL, 0, lay, 1, &stats);
        pass = pass && stats.Layout == 0 && stats.Unknown == 1;
        ro_check(report, "cmp-layout-other-bits", pass,
                 "a difference outside the layout field was counted as layout");
    }

    /* 带条件的布局项：JPEG 编码的 0x0D4 在第 0 段上的真实读数是 MPP 0x002FCD8B、我方
     * 0x001FFD90，同一帧 0x1AC 的低 16 位两边都是 0xFFD0（第 0 段），按
     * jpeg-enc-buf-limit-first-part 的 LEN 规则记 layout；不是第 0 段、或两边不满足
     * "我方不大于 MPP"时仍记 unknown。 */
    {
        const RoSegment *jpeg = ro_segment_lookup("jpege_parts4_1920x1080");
        RoDumpEntry ent[2];
        RoDumpFrame frames[1];
        RoJobReg regs[2];
        RoJob job;
        const RoJob *jobs[1];
        RoCmpJudge judge;

        pass = jpeg != NULL;
        jobs[0] = &job;
        ent[0].Offset = 0x0D4u; ent[0].Value = 0x001FFD90u; ent[0].Flags = 0u;
        ent[1].Offset = 0x1ACu; ent[1].Value = 0x0100FFD0u; ent[1].Flags = 0u;
        ro_test_frame(&frames[0], ent, 2);
        regs[0].Offset = 0x0D4u; regs[0].Value = 0x002FCD8Bu; regs[0].Size = 0u;
        regs[1].Offset = 0x1ACu; regs[1].Value = 0x0100FFD0u; regs[1].Size = 0u;
        ro_test_job(&job, regs, 2);

        pass = ro_test_compare_seg(jpeg, frames, 1, jobs, 1, RO_KNOWN_PTR, RO_KNOWN_COUNT,
                                   k_ro_layout, RO_LAYOUT_COUNT, &stats, lines, sizeof(lines), why,
                                   sizeof(why)) != 0;
        pass = pass && stats.Compared == 2 && stats.Layout == 1 && stats.Equal == 1 &&
               stats.Unknown == 0 && stats.Known == 0;
        ro_cmp_judge(6, 0x402, 0x0D4u, RO_CMP_CAT_VALUE, 1, 0x002FCD8Bu, 1, 0x001FFD90u,
                     &frames[0], &job, RO_KNOWN_PTR, RO_KNOWN_COUNT, k_ro_layout,
                     RO_LAYOUT_COUNT, &judge);
        pass = pass && judge.Class == RO_CMP_LAYOUT &&
               strcmp(judge.Layout, "jpeg-enc-buf-limit-first-part") == 0;

        /* 第 1 段（0x1AC 的 0xFFD1）与同样的取值：条件不成立，COVER 也不成立，记 unknown。 */
        ent[1].Value = 0x0100FFD1u;
        ro_test_frame(&frames[0], ent, 2);
        regs[1].Value = 0x0100FFD1u;
        ro_test_job(&job, regs, 2);
        pass = pass && ro_test_compare_seg(jpeg, frames, 1, jobs, 1, RO_KNOWN_PTR, RO_KNOWN_COUNT,
                                           k_ro_layout, RO_LAYOUT_COUNT, &stats, lines,
                                           sizeof(lines), why, sizeof(why)) != 0;
        pass = pass && stats.Layout == 0 && stats.Unknown == 1 && stats.Equal == 1;

        /* 第 1 段而我方的余量更大：COVER 成立，按 jpeg-enc-buf-limit 记 layout。 */
        ent[0].Value = 0x003FFD90u;
        ro_test_frame(&frames[0], ent, 2);
        ro_cmp_judge(6, 0x402, 0x0D4u, RO_CMP_CAT_VALUE, 1, 0x002FCD8Bu, 1, 0x003FFD90u,
                     &frames[0], &job, RO_KNOWN_PTR, RO_KNOWN_COUNT, k_ro_layout,
                     RO_LAYOUT_COUNT, &judge);
        pass = pass && judge.Class == RO_CMP_LAYOUT &&
               strcmp(judge.Layout, "jpeg-enc-buf-limit") == 0;

        /* 条件寄存器有一边没写：条件不成立，COVER 也不成立，记 unknown。 */
        ent[0].Value = 0x001FFD90u;
        ro_test_frame(&frames[0], ent, 1);
        ro_test_job(&job, regs, 1);
        pass = pass && ro_test_compare_seg(jpeg, frames, 1, jobs, 1, RO_KNOWN_PTR, RO_KNOWN_COUNT,
                                           k_ro_layout, RO_LAYOUT_COUNT, &stats, lines,
                                           sizeof(lines), why, sizeof(why)) != 0;
        pass = pass && stats.Compared == 1 && stats.Layout == 0 && stats.Unknown == 1;
        ro_check(report, "cmp-layout-cond", pass,
                 "the conditioned byte-limit item did not pass the first part's real reading as"
                 " layout, or passed a later part, or passed without the condition register");
    }

    /* 同一寄存器里布局字段与已知差异的位都不同、都成立：记 known，两组标识都在。 */
    {
        static const RoKnownDiff known_one[1] = {
            { 1, 1, 0x040u, 0x00000008u, 0u, 0u, 0u, 0u, 0u, 0u, "test-bit3", "bit 3",
              "this file" }
        };
        static const RoLayoutReg lay[1] = {
            { 1, 1, 0x040u, 0xFE000000u, RO_LAYOUT_BYTE, "test-byte", "the test start bit",
              "this file", 0u, 0u, 0u }
        };
        static const uint32_t off[1] = { 0x040u };
        static const uint32_t mpp[1] = { (72u << 25) | 0x1u };
        static const uint32_t ours[1] = { 0x00000009u };
        RoCmpJudge judge;

        pass = ro_test_one(off, mpp, ours, 1, known_one, 1, lay, 1, &stats);
        pass = pass && stats.Known == 1 && stats.Layout == 0 && stats.Unknown == 0;
        ro_cmp_judge(1, 1, 0x040u, RO_CMP_CAT_VALUE, 1, mpp[0], 1, ours[0], NULL, NULL, known_one,
                     1, lay, 1, &judge);
        pass = pass && judge.Class == RO_CMP_KNOWN && strcmp(judge.Known, "test-bit3") == 0 &&
               strcmp(judge.Layout, "test-byte") == 0;
        ro_check(report, "cmp-layout-with-known", pass,
                 "a register explained by a known bit and a layout field was not counted once as"
                 " known with both ids");
    }

    /* 对齐：三幅图像、第 1 幅只有要点行没有写表，MPP 2 个作业。作业数等于提交帧数，
     * 按出现次序对齐；不起作业的那一幅不影响。 */
    {
        RoDumpEntry ent[2];
        RoDumpFrame frames[3];
        RoJobReg regs[2];
        RoJob job[2];
        const RoJob *jobs[2];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("mpeg2-matrixbench")];

        ro_test_three_pictures(ent, frames, 0x00000005u);
        for (i = 0; i < 2; i++) {
            regs[i].Offset = 0x0D4u; regs[i].Value = 0x00000005u; regs[i].Size = 0u;
            ro_test_job(&job[i], &regs[i], 1);
            jobs[i] = &job[i];
        }

        pass = ro_test_compare_seg(seg, frames, 3, jobs, 2, NULL, 0, NULL, 0, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 2 && stats.Compared == 2 && stats.Equal == 2 &&
               stats.MppOnly == 0 && lines[0] == '\0';
        ro_check(report, "cmp-align-sequential", pass,
                 "two jobs against three pictures with one write table missing were not aligned in"
                 " order with no MPPONLY line");
    }

    /* 同上，MPP 3 个作业：作业数等于图像数，按图像号对齐；第 2 幅没有写表，写一行
     * MPPONLY、计入 mpp_only、不比较。 */
    {
        RoDumpEntry ent[2];
        RoDumpFrame frames[3];
        RoJobReg regs[3];
        RoJob job[3];
        const RoJob *jobs[3];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("mpeg2-matrixbench")];

        ro_test_three_pictures(ent, frames, 0x00000005u);
        for (i = 0; i < 3; i++) {
            regs[i].Offset = 0x0D4u; regs[i].Value = 0x00000005u; regs[i].Size = 0u;
            ro_test_job(&job[i], &regs[i], 1);
            jobs[i] = &job[i];
        }

        pass = ro_test_compare_seg(seg, frames, 3, jobs, 3, NULL, 0, NULL, 0, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 2 && stats.Compared == 2 && stats.Equal == 2 &&
               stats.MppOnly == 1;
        pass = pass && strstr(lines, "MPPONLY mpeg2-matrixbench picture 1: no write table in the dump") !=
               NULL;
        ro_check(report, "cmp-align-pictures", pass,
                 "three jobs against three pictures did not align by picture number with one"
                 " MPPONLY line for the missing write table");
    }

    /* 同上，MPP 4 个作业：既不等于提交帧数也不等于图像数，记工具错误、原因写三个数。 */
    {
        RoDumpEntry ent[2];
        RoDumpFrame frames[3];
        RoJobReg regs[4];
        RoJob job[4];
        const RoJob *jobs[4];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("mpeg2-matrixbench")];

        ro_test_three_pictures(ent, frames, 0x00000005u);
        for (i = 0; i < 4; i++) {
            regs[i].Offset = 0x0D4u; regs[i].Value = 0x00000005u; regs[i].Size = 0u;
            ro_test_job(&job[i], &regs[i], 1);
            jobs[i] = &job[i];
        }

        pass = !ro_test_compare_seg(seg, frames, 3, jobs, 4, NULL, 0, NULL, 0, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Compared == 0 &&
               strcmp(why, "mpp jobs 4, dump frames 2, dump pictures 3") == 0;
        ro_check(report, "cmp-align-pictures-mismatch", pass,
                 "four jobs against two write tables and three pictures were not reported as a tool"
                 " error with the three counts");
    }

    /* 按段声明 4 个作业的段：10 幅写表帧、4 个作业，按出现次序与前 4 幅一一对应；
     * frames 记 10，只比较 4 帧。 */
    {
        RoDumpEntry ent[10];
        RoDumpFrame frames[10];
        RoJobReg regs[4];
        RoJob job[4];
        const RoJob *jobs[4];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("mpeg2-sony-ct3")];

        for (i = 0; i < 10; i++) {
            ent[i].Offset = 0x0D4u;
            ent[i].Value = (uint32_t)i;
            ent[i].Flags = 0u;
            ro_test_frame(&frames[i], &ent[i], 1);
            frames[i].Label = i;
        }
        for (i = 0; i < 4; i++) {
            regs[i].Offset = 0x0D4u; regs[i].Value = (uint32_t)i; regs[i].Size = 0u;
            ro_test_job(&job[i], &regs[i], 1);
            jobs[i] = &job[i];
        }

        pass = ro_test_compare_seg(seg, frames, 10, jobs, 4, NULL, 0, NULL, 0, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 10 && stats.Compared == 4 && stats.Equal == 4 &&
               stats.MppOnly == 0;
        ro_check(report, "cmp-align-declared", pass,
                 "a segment declared with four jobs did not compare the first four of ten write"
                 " tables and keep frames at ten");
    }

    /* 按段声明 0 个作业的段：4 幅写表帧、0 个作业；整段不比较，写一行 SKIP，frames
     * 仍记 4。 */
    {
        RoDumpEntry ent[4];
        RoDumpFrame frames[4];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("mpeg4-demo")];

        for (i = 0; i < 4; i++) {
            ent[i].Offset = 0x0D4u;
            ent[i].Value = (uint32_t)i;
            ent[i].Flags = 0u;
            ro_test_frame(&frames[i], &ent[i], 1);
            frames[i].Label = i;
        }

        pass = ro_test_compare_seg(seg, frames, 4, NULL, 0, NULL, 0, NULL, 0, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 4 && stats.Compared == 0 && stats.MppOnly == 0;
        pass = pass && strcmp(lines, "SKIP mpeg4-demo: mpp jobs 0 (declared 0)\n") == 0;
        ro_check(report, "cmp-align-declared-zero", pass,
                 "a segment declared with zero jobs was not reported as skipped with its four"
                 " frames kept and nothing compared");
    }

    /* VP8 的 0x220：两边地址都非 0、bit0 MPP 1（由寄存器增量带来）、我方 0；地址记
     * addr_ok，标志位记 unknown、class=addrflag。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJobOffset offsets[1];
        RoJob job;
        const RoJob *jobs[1];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("vp8-comprehensive-001")];

        ent[0].Offset = 0x220u; ent[0].Value = 0x21000000u; ent[0].Flags = 0x0001u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x220u; regs[0].Value = 0x00000043u; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        offsets[0].RegIdx = 0x220u / 4u;
        offsets[0].Offset = 0x1u;
        job.OffsetCount = 1;
        job.Offsets = offsets;
        jobs[0] = &job;

        pass = ro_test_compare_seg(seg, frames, 1, jobs, 1, NULL, 0, NULL, 0, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Compared == 2 && stats.AddrOk == 1 && stats.Unknown == 1 &&
               stats.Equal == 0;
        pass = pass && strstr(lines, "DIFF vp8-comprehensive-001 frame 0 reg=0x220"
                                     " class=addrflag mpp=0x00000001 ours=0x00000000") != NULL;
        ro_check(report, "cmp-addrflag", pass,
                 "the sign bias bit of 0x220 was not counted as one addr_ok and one unknown of"
                 " class addrflag");
    }

    /* VP8 的 0x254：bit0 两边相同、地址不同；地址记 addr_ok，标志位记 equal。MPP 的
     * 取值是假分配器的文件号，它的低位（这里是 bit1）不算标志位，只认交给设备的增量。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJobOffset offsets[1];
        RoJob job;
        const RoJob *jobs[1];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("vp8-comprehensive-001")];

        ent[0].Offset = 0x254u; ent[0].Value = 0x20200001u; ent[0].Flags = 0x0001u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x254u; regs[0].Value = 0x00000042u; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        offsets[0].RegIdx = 0x254u / 4u;
        offsets[0].Offset = 0x1u;
        job.OffsetCount = 1;
        job.Offsets = offsets;
        jobs[0] = &job;

        pass = ro_test_compare_seg(seg, frames, 1, jobs, 1, NULL, 0, NULL, 0, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Compared == 2 && stats.AddrOk == 1 && stats.Equal == 1 &&
               stats.Unknown == 0 && lines[0] == '\0';
        ro_check(report, "cmp-addrflag-equal", pass,
                 "the segmentation bit of 0x254 that agrees on both sides was not counted as one"
                 " addr_ok and one equal, or the file number bits leaked into the flag compare");
    }

    /* MPEG 格式的 0x220（同一个偏移不是地址、不带标志）：按非地址寄存器比较，不出
     * addrflag。 */
    {
        RoDumpEntry ent[1];
        RoDumpFrame frames[1];
        RoJobReg regs[1];
        RoJob job;
        const RoJob *jobs[1];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("mpeg2-matrixbench")];

        ent[0].Offset = 0x220u; ent[0].Value = 0x21000000u; ent[0].Flags = 0u;
        ro_test_frame(&frames[0], ent, 1);
        regs[0].Offset = 0x220u; regs[0].Value = 0x22000000u; regs[0].Size = 0u;
        ro_test_job(&job, regs, 1);
        jobs[0] = &job;

        pass = ro_test_compare_seg(seg, frames, 1, jobs, 1, NULL, 0, NULL, 0, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Compared == 1 && stats.Equal == 0 && stats.AddrOk == 0 &&
               stats.Unknown == 1;
        pass = pass && strstr(lines, "class=value") != NULL &&
               strstr(lines, "addrflag") == NULL;
        ro_check(report, "cmp-addrflag-mpeg", pass,
                 "0x220 of an MPEG segment was not compared as a value register without an"
                 " addrflag class");
    }

    /* 随程序编进来的两张表本身：每项落在单元可写表里、地址类别与标志相符、掩码与
     * 取值自洽、出处与标识不空、同一寄存器上的掩码不重叠。内存一类的已知差异另核：
     * 表名在规格里、区间在规格长度之内、同表的区间不重叠、出处不空。 */
    {
        pass = ro_tables_check(RO_KNOWN_PTR, RO_KNOWN_COUNT, RO_KNOWN_MEM_PTR, RO_KNOWN_MEM_COUNT,
                               k_ro_layout, RO_LAYOUT_COUNT, RO_LAYOUT_OFF_PTR, RO_LAYOUT_OFF_COUNT,
                               why, sizeof(why));
        pass = pass && ro_known_place_check(k_ro_known_place, RO_KNOWN_PLACE_COUNT, why,
                                            sizeof(why));
        ro_check(report, "known-table-wellformed", pass, why);
    }

    /* VP9 地址落点的布局规则与已知差异；H.264 与 HEVC 的 colmv 落点与配对。 */
    ro_cmp_place_selftest(report);
    ro_cmp_colmv_pair_selftest(report);

    /* 内存表：读入、逐表比较、工具错误与表规格。 */
    ro_cmp_mem_selftest(report);

    /* 内存已知表的收窄与码流窗口规则。 */
    ro_cmp_narrow_selftest(report);
    ro_cmp_refmap_selftest(report);
    ro_cmp_h264_refmap_selftest(report);
    ro_cmp_rpspred_selftest(report);
    ro_cmp_rpsfoll_selftest(report);

    /* 编码段的读入、不比的段与逐寄存器比较。 */
    ro_cmp_enc_selftest(report);

    /* ---- 地址偏移 ------------------------------------------------------------------------- */

    /* HEVC 的 0x284：我方地址 0x20008000 在 priv 块里（偏移 0x7000），MPP 记下的偏移也是
     * 0x7000：两边相等，记 addroff_ok。 */
    {
        const RoSegment *seg = &k_ro_segments[ro_segment_find("hevc-main-320x240")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "priv";
        c.gpu = 0x20001000ull;
        c.size = 45056ull;
        c.reg = 0x284u;
        c.ours = 0x20008000u;
        c.mpp_value = 0x40u;
        c.has_offset = 1;
        c.mpp_offset = 0x7000u;

        pass = ro_test_compare_addr(seg, &c, NULL, 0, NULL, 0, 0, &stats, lines, sizeof(lines),
                                    why, sizeof(why));
        pass = pass && stats.AddroffOk == 1 && stats.AddroffKnown == 0 && stats.AddroffLayout == 0 &&
               stats.AddroffUnknown == 0;
        pass = pass && strstr(lines, "ADDROFF") == NULL;
        ro_check(report, "cmp-addroff-equal", pass,
                 "two equal offsets in the same buffer were not counted as one addroff_ok");
    }

    /* VP8 的 0x100：我方地址 0x200002D0 在 stream 块里（偏移 0x2D0），MPP 记下的偏移也是
     * 0x2D0：记 addroff_ok。 */
    {
        const RoSegment *seg = &k_ro_segments[ro_segment_find("vp8-comprehensive-002")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "stream";
        c.gpu = 0x20000000ull;
        c.size = 1048576ull;
        c.reg = 0x100u;
        c.ours = 0x200002D0u;
        c.mpp_value = 0x40u;
        c.has_offset = 1;
        c.mpp_offset = 0x2D0u;

        pass = ro_test_compare_addr(seg, &c, NULL, 0, NULL, 0, 0, &stats, lines, sizeof(lines),
                                    why, sizeof(why));
        pass = pass && stats.AddroffOk == 1 && stats.AddroffUnknown == 0;
        ro_check(report, "cmp-addroff-stream", pass,
                 "the equal offset of the stream buffer was not counted as one addroff_ok");
    }

    /* VP8 的 0x254：地址字里的标志位（掩码 0x3）去掉后两边的偏移都是 0：记 addroff_ok，
     * 标志位一类照旧记 equal。 */
    {
        const RoSegment *seg = &k_ro_segments[ro_segment_find("vp8-comprehensive-002")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "segmap";
        c.gpu = 0x20200000ull;
        c.size = 4096ull;
        c.reg = 0x254u;
        c.ours = 0x20200003u;
        c.mpp_value = 0x40u;
        c.has_offset = 1;
        c.mpp_offset = 0x003u;

        pass = ro_test_compare_addr(seg, &c, NULL, 0, NULL, 0, 0, &stats, lines, sizeof(lines),
                                    why, sizeof(why));
        pass = pass && stats.AddroffOk == 1 && stats.Equal == 1 && stats.AddrOk == 1 &&
               stats.AddroffUnknown == 0;
        ro_check(report, "cmp-addroff-flag", pass,
                 "the offsets of an address word with flag bits were not counted as one addroff_ok"
                 " with the flag bits still equal");
    }

    /* VP8 的 0x20C：我方偏移 0、MPP 记下 0x63，没有登记：记 addroff_unknown，写一行
     * ADDROFF，退出码 1。 */
    {
        const RoSegment *seg = &k_ro_segments[ro_segment_find("vp8-comprehensive-002")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "surface[0]";
        c.gpu = 0x21000000ull;
        c.size = 4194304ull;
        c.reg = 0x20Cu;
        c.ours = 0x21000000u;
        c.mpp_value = 0x40u;
        c.has_offset = 1;
        c.mpp_offset = 0x063u;

        pass = ro_test_compare_addr(seg, &c, NULL, 0, NULL, 0, 0, &stats, lines, sizeof(lines),
                                    why, sizeof(why));
        pass = pass && stats.AddroffUnknown == 1 && stats.AddroffOk == 0;
        pass = pass && strstr(lines, "ADDROFF vp8-comprehensive-002 frame 0 reg=0x20C"
                                    " mpp_off=0x63 ours_off=0x0 ours_block=surface[0]") != NULL;
        pass = pass && ro_cmp_exit_code(0, stats.Unknown, stats.MemUnknown, stats.AddroffUnknown) ==
                         RO_EXIT_CHECK;
        ro_check(report, "cmp-addroff-unknown", pass,
                 "an offset difference that no item explains was not counted as one addroff_unknown"
                 " with its line and exit code 1");
    }

    /* 同上，加一项地址偏移的已知差异：记 addroff_known，-v 时同一行行尾加 known=。 */
    {
        static const RoKnownDiff known_off[1] = {
            { 4, 0x20A, 0x20Cu, 0xFFFFFFFFu, RO_KNOWN_F_ADDR_OFF, 0u, 0u, 0u, 0u, 0u,
              "test-addr-off", "the test explains the offset difference", "this file" }
        };
        const RoSegment *seg = &k_ro_segments[ro_segment_find("vp8-comprehensive-002")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "surface[0]";
        c.gpu = 0x21000000ull;
        c.size = 4194304ull;
        c.reg = 0x20Cu;
        c.ours = 0x21000000u;
        c.mpp_value = 0x40u;
        c.has_offset = 1;
        c.mpp_offset = 0x063u;

        pass = ro_test_compare_addr(seg, &c, known_off, 1, NULL, 0, 0, &stats, lines,
                                    sizeof(lines), why, sizeof(why));
        pass = pass && stats.AddroffKnown == 1 && stats.AddroffUnknown == 0;
        pass = pass && ro_test_compare_addr(seg, &c, known_off, 1, NULL, 0, 1, &stats, lines,
                                            sizeof(lines), why, sizeof(why));
        pass = pass && stats.AddroffKnown == 1 &&
               strstr(lines, "ADDROFF vp8-comprehensive-002 frame 0 reg=0x20C mpp_off=0x63"
                             " ours_off=0x0 ours_block=surface[0] known=test-addr-off") != NULL;
        ro_check(report, "cmp-addroff-known", pass,
                 "an offset difference covered by a known item was not counted as one"
                 " addroff_known with its id on the line");
    }

    /* HEVC 的 0x20C：MPP 没有记下偏移，我方偏移 0x48000。登记了 PLACE 规则时记
     * addroff_layout；没有登记时记 addroff_unknown 并写一行 ADDROFF。 */
    {
        static const RoLayoutOffset lay_place[1] = {
            { 1, 0, 0x20Cu, RO_LAYOUT_PLACE, "test-place", "the test places the block by itself",
              "this file", 0u }
        };
        const RoSegment *seg = &k_ro_segments[ro_segment_find("hevc-main-320x240")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "surface[0]";
        c.gpu = 0x20015000ull;
        c.size = 303232ull;
        c.reg = 0x20Cu;
        c.ours = 0x2005D000u;
        c.mpp_value = 0x40u;

        pass = ro_test_compare_addr(seg, &c, NULL, 0, lay_place, 1, 0, &stats, lines,
                                    sizeof(lines), why, sizeof(why));
        pass = pass && stats.AddroffLayout == 1 && stats.AddroffUnknown == 0;
        pass = ro_test_compare_addr(seg, &c, NULL, 0, NULL, 0, 0, &stats, lines, sizeof(lines),
                                    why, sizeof(why));
        pass = pass && stats.AddroffUnknown == 1 &&
               strstr(lines, "ADDROFF hevc-main-320x240 frame 0 reg=0x20C mpp_off=0x0"
                             " ours_off=0x48000 ours_block=surface[0]") != NULL;
        ro_check(report, "cmp-addroff-place", pass,
                 "an offset that each side places by itself was not counted as one addroff_layout,"
                 " or was left unknown without its line");
    }

    /* AV1 的 0x214：我方偏移 0x2580 小于 MPP 的 0x25C0，COVER 不成立：记 addroff_unknown。 */
    {
        static const RoLayoutOffset lay_cover[1] = {
            { 2, 17, 0x214u, RO_LAYOUT_COVER, "test-cover", "the test covers the offset", "this file",
              0u }
        };
        const RoSegment *seg = &k_ro_segments[ro_segment_find("av1-1-b8-01-size-66x66")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "ref[0]";
        c.gpu = 0x20018000ull;
        c.size = 20480ull;
        c.reg = 0x214u;
        c.ours = 0x2001A580u;
        c.mpp_value = 0x40u;
        c.has_offset = 1;
        c.mpp_offset = 0x25C0u;

        pass = ro_test_compare_addr(seg, &c, NULL, 0, lay_cover, 1, 0, &stats, lines,
                                    sizeof(lines), why, sizeof(why));
        pass = pass && stats.AddroffUnknown == 1 && stats.AddroffLayout == 0;
        pass = pass && strstr(lines, "ADDROFF av1-1-b8-01-size-66x66 frame 0 reg=0x214"
                                    " mpp_off=0x25C0 ours_off=0x2580 ours_block=ref[0]") != NULL;
        ro_check(report, "cmp-addroff-cover-fails", pass,
                 "an offset smaller than MPP's did not stay unknown although the cover item covers"
                 " it");
    }

    /* AV1 的 0x18C：我方偏移 0x1900。MPP 的偏移取设想值 0x1880 时 COVER 成立，记
     * addroff_layout；取真实值 0x1900 时两边相等，记 addroff_ok。 */
    {
        static const RoLayoutOffset lay_cover[1] = {
            { 2, 17, 0x18Cu, RO_LAYOUT_COVER, "test-cover", "the test covers the offset", "this file",
              0u }
        };
        const RoSegment *seg = &k_ro_segments[ro_segment_find("av1-1-b8-01-size-66x66")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "ref[0]";
        c.gpu = 0x20018000ull;
        c.size = 20480ull;
        c.reg = 0x18Cu;
        c.ours = 0x20019900u;
        c.mpp_value = 0x40u;
        c.has_offset = 1;
        c.mpp_offset = 0x1880u;

        pass = ro_test_compare_addr(seg, &c, NULL, 0, lay_cover, 1, 0, &stats, lines,
                                    sizeof(lines), why, sizeof(why));
        pass = pass && stats.AddroffLayout == 1 && stats.AddroffUnknown == 0;
        c.mpp_offset = 0x1900u;
        pass = ro_test_compare_addr(seg, &c, NULL, 0, lay_cover, 1, 0, &stats, lines,
                                    sizeof(lines), why, sizeof(why));
        pass = pass && stats.AddroffOk == 1 && stats.AddroffLayout == 0;
        ro_check(report, "cmp-addroff-cover-holds", pass,
                 "an offset covered by the cover item was not counted as one addroff_layout, or the"
                 " equal offset was not counted as one addroff_ok");
    }

    /* 我方地址不在本段的任何一块里：整段记工具错误，原因写地址与寄存器，退出码 2。 */
    {
        const RoSegment *seg = &k_ro_segments[ro_segment_find("hevc-main-320x240")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.block_name = "priv";
        c.gpu = 0x20001000ull;
        c.size = 45056ull;
        c.reg = 0x284u;
        c.ours = 0x30000000u;
        c.mpp_value = 0x40u;

        pass = !ro_test_compare_addr(seg, &c, NULL, 0, NULL, 0, 0, &stats, lines, sizeof(lines),
                                     why, sizeof(why));
        pass = pass && strcmp(why, "frame 0 reg=0x284: address 0x30000000 is outside every DUMPMAP"
                              " block") == 0;
        pass = pass && ro_cmp_exit_code(1, 0, 0, 0) == RO_EXIT_TOOL;
        ro_check(report, "cmp-addroff-outside", pass,
                 "an address outside every block was not reported as a tool error with the address"
                 " and the register and exit code 2");
    }

    /* 这一段没有块图：这一段不比偏移，四项都是 0，不报错。 */
    {
        const RoSegment *seg = &k_ro_segments[ro_segment_find("hevc-main-320x240")];
        RoTestAddr c;

        memset(&c, 0, sizeof(c));
        c.reg = 0x284u;
        c.ours = 0x30000000u;
        c.mpp_value = 0x40u;
        c.no_map = 1;

        pass = ro_test_compare_addr(seg, &c, NULL, 0, NULL, 0, 0, &stats, lines, sizeof(lines),
                                    why, sizeof(why));
        pass = pass && stats.AddroffOk == 0 && stats.AddroffKnown == 0 && stats.AddroffLayout == 0 &&
               stats.AddroffUnknown == 0 && stats.AddrOk == 1;
        ro_check(report, "cmp-addroff-nomap", pass,
                 "a segment without a block map was not left with four zero offset counts and no"
                 " error");
    }

    /* ---- 动态段：DUMPSTOP 的读入、截断与帧标识 ---------------------------------------------------- */

    /* 两帧写表、一行 DUMPSTOP：读出停写点 2 与原因原文。 */
    {
        static const char k_stop_dump[] =
            "DUMP t31-h264 frame 0: entry 0 reg=0x104 flags=0x0000 value=0x00000000\n"
            "DUMP t31-h264 frame 0: entries=1 addresses=0\n"
            "DUMP t31-h264 frame 1: entry 0 reg=0x104 flags=0x0000 value=0x00000002\n"
            "DUMP t31-h264 frame 1: entries=1 addresses=0\n"
            "DUMPSTOP t31-h264 at 2: parser frame 2: x\n";
        RoDumpDoc doc;

        memset(&doc, 0, sizeof(doc));
        pass = ro_dump_parse(k_stop_dump, &doc, why, sizeof(why));
        pass = pass && doc.Count == 1 && doc.Segs[0].HasStop && doc.Segs[0].StopAt == 2 &&
               strcmp(doc.Segs[0].StopWhy, "parser frame 2: x") == 0;
        ro_check(report, "dump-parse-stop", pass,
                 "the DUMPSTOP line did not read back as cut point 2 with its reason");
        ro_dump_free(&doc);
    }

    /* 同一段两行 DUMPSTOP：读入错误，原因写段名。 */
    {
        static const char k_stop_twice[] =
            "DUMP t31-h264 frame 0: entry 0 reg=0x104 flags=0x0000 value=0x00000000\n"
            "DUMP t31-h264 frame 0: entries=1 addresses=0\n"
            "DUMPSTOP t31-h264 at 1: parser frame 1: x\n"
            "DUMPSTOP t31-h264 at 0: parser frame 0: y\n";
        RoDumpDoc doc;

        memset(&doc, 0, sizeof(doc));
        pass = !ro_dump_parse(k_stop_twice, &doc, why, sizeof(why));
        pass = pass && strstr(why, "t31-h264") != NULL;
        ro_check(report, "dump-parse-stop-twice", pass,
                 "two DUMPSTOP lines for one segment were not a read error naming the segment");
        ro_dump_free(&doc);
    }

    /* 停写点 4 大于写表帧数 3：读入错误，原因写两个数。 */
    {
        static const char k_stop_beyond[] =
            "DUMP t31-h264 frame 0: entry 0 reg=0x104 flags=0x0000 value=0x00000000\n"
            "DUMP t31-h264 frame 0: entries=1 addresses=0\n"
            "DUMP t31-h264 frame 1: entry 0 reg=0x104 flags=0x0000 value=0x00000002\n"
            "DUMP t31-h264 frame 1: entries=1 addresses=0\n"
            "DUMP t31-h264 frame 2: entry 0 reg=0x104 flags=0x0000 value=0x00000004\n"
            "DUMP t31-h264 frame 2: entries=1 addresses=0\n"
            "DUMPSTOP t31-h264 at 4: parser frame 4: z\n";
        RoDumpDoc doc;

        memset(&doc, 0, sizeof(doc));
        pass = !ro_dump_parse(k_stop_beyond, &doc, why, sizeof(why));
        pass = pass && strstr(why, "at 4") != NULL && strstr(why, "3 write-table") != NULL;
        ro_check(report, "dump-parse-stop-beyond", pass,
                 "a cut point beyond the write-table frames was not a read error with both counts");
        ro_dump_free(&doc);
    }

    /* 我方在第 2 帧停写、MPP 3 个作业：一行 TRUNC，frames=2，没有工具错误。 */
    {
        RoDumpEntry ent[6];
        RoDumpFrame frames[3];
        RoJobReg regs[6];
        RoJob jobs[3];
        const RoJob *job_ptrs[3];
        RoCmpDynamic dyn;

        ro_test_t31_input(ent, frames, regs, jobs, job_ptrs);
        memset(&dyn, 0, sizeof(dyn));
        dyn.StepCheck = 1;
        pass = ro_test_compare_cut(&k_ro_test_dyn, frames, 3, 2, "parser frame 2: x", job_ptrs, 3,
                                   &dyn, &stats, lines, sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 2 && stats.Compared == 4 && stats.Equal == 4;
        pass = pass && strstr(lines, "TRUNC t31-h264 at 2: parser frame 2: x") != NULL &&
               strstr(lines, "SEGERR") == NULL;
        ro_check(report, "cmp-trunc-ours", pass,
                 "an our-side cut at frame 2 against three jobs was not paired to two frames with"
                 " one trunc line and no error");
    }

    /* 我方 0 帧、停写点 0、MPP 0 个作业：一行 TRUNC，各项计数为 0，退出码 0。 */
    {
        RoCmpDynamic dyn;

        memset(&dyn, 0, sizeof(dyn));
        pass = ro_test_compare_cut(&k_ro_test_dyn, NULL, 0, 0,
                                   "unsupported layout refused height=8440 (SIZE_MAX)", NULL, 0,
                                   &dyn, &stats, lines, sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 0 && stats.Compared == 0 && stats.MppOnly == 0 &&
               stats.Unknown == 0;
        pass = pass && strcmp(lines, "TRUNC t31-h264 at 0: unsupported layout refused height=8440"
                                     " (SIZE_MAX)\n") == 0;
        pass = pass && ro_cmp_exit_code(0, 0, 0, 0) == RO_EXIT_OK;
        ro_check(report, "cmp-trunc-zero", pass,
                 "a cut at frame 0 with no job was not left with zero counts, one trunc line and"
                 " exit code 0");
    }

    /* 我方 3 帧、MPP 在第 1 个作业之前报错：一行 MPP 的 TRUNC，frames=1。 */
    {
        RoDumpEntry ent[6];
        RoDumpFrame frames[3];
        RoJobReg regs[6];
        RoJob jobs[3];
        const RoJob *job_ptrs[3];
        RoCmpDynamic dyn;

        ro_test_t31_input(ent, frames, regs, jobs, job_ptrs);
        memset(&dyn, 0, sizeof(dyn));
        dyn.Stopped = 1;
        dyn.AtJob = 1;
        snprintf(dyn.Why, sizeof(dyn.Why), "decode of packet 0 returned -1");
        dyn.StepCheck = 1;
        pass = ro_test_compare_cut(&k_ro_test_dyn, frames, 3, -1, NULL, job_ptrs, 3, &dyn, &stats,
                                   lines, sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 1 && stats.Compared == 2;
        pass = pass && strstr(lines, "TRUNC t31-h264 at 1: mpp decode of packet 0 returned -1")
                       != NULL;
        ro_check(report, "cmp-trunc-mpp", pass,
                 "an MPP cut before job 1 against three frames was not paired to one frame with the"
                 " mpp trunc line");
    }

    /* 两边都截断（我方 2、MPP 1）：只写较小者那一行，即 MPP 的。 */
    {
        RoDumpEntry ent[6];
        RoDumpFrame frames[3];
        RoJobReg regs[6];
        RoJob jobs[3];
        const RoJob *job_ptrs[3];
        RoCmpDynamic dyn;

        ro_test_t31_input(ent, frames, regs, jobs, job_ptrs);
        memset(&dyn, 0, sizeof(dyn));
        dyn.Stopped = 1;
        dyn.AtJob = 1;
        snprintf(dyn.Why, sizeof(dyn.Why), "decode of packet 0 returned -1");
        pass = ro_test_compare_cut(&k_ro_test_dyn, frames, 3, 2, "parser frame 2: x", job_ptrs, 3,
                                   &dyn, &stats, lines, sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 1;
        pass = pass && strstr(lines, "TRUNC t31-h264 at 1: mpp decode of packet 0 returned -1")
                       != NULL &&
               strstr(lines, "TRUNC t31-h264 at 2") == NULL;
        ro_check(report, "cmp-trunc-both", pass,
                 "two cuts did not leave only the smaller one in a single trunc line");
    }

    /* MPP 停过但不早于我方：我方 3 帧、没有 DUMPSTOP（r = 3），MPP 在第 4 个作业之前
     * 报错（m = 4），共 4 个作业。MPP 不是先停的一方，不写 TRUNC，按我方 3 帧配对，
     * SEG 的 frames 为 3。 */
    {
        RoDumpEntry ent[8];
        RoDumpFrame frames[3];
        RoJobReg regs[8];
        RoJob jobs[4];
        const RoJob *job_ptrs[4];
        RoCmpDynamic dyn;

        ro_test_t31_input(ent, frames, regs, jobs, job_ptrs);
        regs[6].Offset = 0x104u;
        regs[6].Value = 0x00000006u;
        regs[6].Size = 0u;
        regs[7].Offset = 0x108u;
        regs[7].Value = 0x00000006u;
        regs[7].Size = 0u;
        ro_test_job(&jobs[3], &regs[6], 2);
        job_ptrs[3] = &jobs[3];
        memset(&dyn, 0, sizeof(dyn));
        dyn.Stopped = 1;
        dyn.AtJob = 4;
        snprintf(dyn.Why, sizeof(dyn.Why), "decode of packet 3 returned -1");
        dyn.StepCheck = 1;
        pass = ro_test_compare_cut(&k_ro_test_dyn, frames, 3, -1, NULL, job_ptrs, 4, &dyn, &stats,
                                   lines, sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 3 && stats.Compared == 6 && stats.Equal == 6;
        pass = pass && strstr(lines, "TRUNC") == NULL && strstr(lines, "SEGERR") == NULL;
        ro_check(report, "cmp-trunc-mpp-not-shorter", pass,
                 "an MPP cut after three frames with no our-side stop was not left with three"
                 " paired frames and no trunc line");
    }

    /* 我方停写点 3、MPP 2 个作业且没报错：工具错误，原因写两个数，退出码 2。 */
    {
        RoDumpEntry ent[6];
        RoDumpFrame frames[3];
        RoJobReg regs[6];
        RoJob jobs[3];
        const RoJob *job_ptrs[3];
        RoCmpDynamic dyn;

        ro_test_t31_input(ent, frames, regs, jobs, job_ptrs);
        memset(&dyn, 0, sizeof(dyn));
        pass = !ro_test_compare_cut(&k_ro_test_dyn, frames, 3, 3, "parser frame 3: x", job_ptrs, 2,
                                    &dyn, &stats, lines, sizeof(lines), why, sizeof(why));
        pass = pass && strcmp(why, "mpp jobs 2 are fewer than the cut point 3") == 0;
        pass = pass && ro_cmp_exit_code(1, 0, 0, 0) == RO_EXIT_TOOL;
        ro_check(report, "cmp-trunc-short", pass,
                 "two jobs without an MPP error against our cut at 3 were not a tool error with the"
                 " job count and the cut point");
    }

    /* 3 对、帧标识相同：没有工具错误，比较照常。 */
    {
        RoDumpEntry ent[6];
        RoDumpFrame frames[3];
        RoJobReg regs[6];
        RoJob jobs[3];
        const RoJob *job_ptrs[3];
        RoCmpDynamic dyn;

        ro_test_t31_input(ent, frames, regs, jobs, job_ptrs);
        memset(&dyn, 0, sizeof(dyn));
        dyn.StepCheck = 1;
        pass = ro_test_compare_cut(&k_ro_test_dyn, frames, 3, -1, NULL, job_ptrs, 3, &dyn, &stats,
                                   lines, sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 3 && stats.Compared == 6 && stats.Equal == 6;
        pass = pass && strstr(lines, "SEGERR") == NULL;
        ro_check(report, "cmp-step-ok", pass,
                 "three pairs with equal frame identifiers were not compared without a tool error");
    }

    /* MPP 第 1 个作业的 0x104 与 0x108 都是第 2 帧的值：或值不等，整段记工具错误。 */
    {
        RoDumpEntry ent[6];
        RoDumpFrame frames[3];
        RoJobReg regs[6];
        RoJob jobs[3];
        const RoJob *job_ptrs[3];
        RoCmpDynamic dyn;

        ro_test_t31_input(ent, frames, regs, jobs, job_ptrs);
        regs[2].Value = 0x00000004u;
        regs[3].Value = 0x00000004u;
        memset(&dyn, 0, sizeof(dyn));
        dyn.StepCheck = 1;
        pass = !ro_test_compare_cut(&k_ro_test_dyn, frames, 3, -1, NULL, job_ptrs, 3, &dyn, &stats,
                                    lines, sizeof(lines), why, sizeof(why));
        pass = pass && strcmp(why, "job 1 is out of step: reg=0x104|0x108 mpp=0x00000004"
                                   " ours=0x00000002") == 0;
        pass = pass && stats.Compared == 0 && ro_cmp_exit_code(1, 0, 0, 0) == RO_EXIT_TOOL;
        ro_check(report, "cmp-step-off", pass,
                 "a job whose POC registers are the next picture's was not a tool error naming"
                 " the job and both values");
    }

    /* 我方每帧两处写同一个 POC，MPP 只写当前场的那一个（或值相同）：没有工具错误，也没有
     * STEPNA。取 CVFI1_Sony_D 第 0～2 帧的真实前几帧读数：我方 (0,0)、(1,1)、(2,2)，
     * MPP (0,0)、(0,1)、(2,0)。 */
    {
        static const uint32_t k_ours[3][2] = {
            { 0x00000000u, 0x00000000u },
            { 0x00000001u, 0x00000001u },
            { 0x00000002u, 0x00000002u },
        };
        static const uint32_t k_mpp[3][2] = {
            { 0x00000000u, 0x00000000u },
            { 0x00000000u, 0x00000001u },
            { 0x00000002u, 0x00000000u },
        };
        RoDumpEntry ent[6];
        RoDumpFrame frames[3];
        RoJobReg regs[6];
        RoJob jobs[3];
        const RoJob *job_ptrs[3];
        RoCmpDynamic dyn;

        ro_test_t31_steps(k_ours, k_mpp, 3, ent, frames, regs, jobs, job_ptrs);
        memset(&dyn, 0, sizeof(dyn));
        dyn.StepCheck = 1;
        pass = ro_test_compare_cut(&k_ro_test_dyn, frames, 3, -1, NULL, job_ptrs, 3, &dyn, &stats,
                                   lines, sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 3 && stats.Compared == 6;
        pass = pass && strstr(lines, "SEGERR") == NULL && strstr(lines, "STEPNA") == NULL;
        ro_check(report, "cmp-step-field", pass,
                 "field pictures whose POC registers are written on one side only were not"
                 " matched by the or value without a tool error");
    }

    /* 我方每帧两个不同的 POC（场对），MPP 只写当前场：整段跳过帧标识核对，一行 STEPNA，
     * 没有工具错误，比较仍进行。取 Sharp_MP_Field_1_B 第 0、2 帧的真实读数：我方
     * (0x0,0x1)、(0x2,0x3)，MPP (0,0)、(2,0)。 */
    {
        static const uint32_t k_ours[2][2] = {
            { 0x00000000u, 0x00000001u },
            { 0x00000002u, 0x00000003u },
        };
        static const uint32_t k_mpp[2][2] = {
            { 0x00000000u, 0x00000000u },
            { 0x00000002u, 0x00000000u },
        };
        RoDumpEntry ent[4];
        RoDumpFrame frames[2];
        RoJobReg regs[4];
        RoJob jobs[2];
        const RoJob *job_ptrs[2];
        RoCmpDynamic dyn;

        ro_test_t31_steps(k_ours, k_mpp, 2, ent, frames, regs, jobs, job_ptrs);
        memset(&dyn, 0, sizeof(dyn));
        dyn.StepCheck = 1;
        pass = ro_test_compare_cut(&k_ro_test_dyn, frames, 2, -1, NULL, job_ptrs, 2, &dyn, &stats,
                                   lines, sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 2 && stats.Compared == 4 && stats.MppOnly == 0;
        pass = pass && strstr(lines, "STEPNA t31-h264: the POC registers differ within a picture"
                                     " (field pair); frame identity is not checked") != NULL;
        pass = pass && strstr(lines, "SEGERR") == NULL &&
               strstr(lines, "out of step") == NULL;
        ro_check(report, "cmp-step-mbaff", pass,
                 "a field pair with two POCs per picture was not left with one STEPNA line, no"
                 " tool error and the usual comparison");
    }

    /* 同一份数据按内置段 h264-main 比（dyn 为 NULL）：不做帧标识核对，按寄存器差异计。 */
    {
        RoDumpEntry ent[6];
        RoDumpFrame frames[3];
        RoJobReg regs[6];
        RoJob jobs[3];
        const RoJob *job_ptrs[3];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("h264-main")];

        ro_test_t31_input(ent, frames, regs, jobs, job_ptrs);
        regs[2].Value = 0x00000004u;
        pass = ro_test_compare_cut(seg, frames, 3, -1, NULL, job_ptrs, 3, NULL, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 3 && stats.Equal == 5 && stats.Unknown == 1;
        pass = pass && strstr(lines, "SEGERR") == NULL && strstr(lines, "out of step") == NULL;
        ro_check(report, "cmp-step-builtin", pass,
                 "a built-in segment was step-checked, or the difference was not counted as one"
                 " unknown register");
    }

    /* 300 帧、300 个作业（帧数与寄存器取值都是设想值，不是真实码流的读数）：上限按实际数
     * 分配，全部比完，没有上限错误。 */
    {
        static RoDumpEntry ent[300];
        static RoDumpFrame frames[300];
        static RoJobReg regs[300];
        static RoJob jobs[300];
        const RoJob *job_ptrs[300];
        const RoSegment *seg = &k_ro_segments[ro_segment_find("h264-main")];

        for (i = 0; i < 300; i++) {
            ent[i].Offset = 0x030u;
            ent[i].Value = 0x00000001u;
            ent[i].Flags = 0u;
            ro_test_frame(&frames[i], &ent[i], 1);
            frames[i].Label = i;
            regs[i].Offset = 0x030u;
            regs[i].Value = 0x00000001u;
            regs[i].Size = 0u;
            ro_test_job(&jobs[i], &regs[i], 1);
            job_ptrs[i] = &jobs[i];
        }
        pass = ro_test_compare_seg(seg, frames, 300, job_ptrs, 300, NULL, 0, NULL, 0, &stats, lines,
                                   sizeof(lines), why, sizeof(why));
        pass = pass && stats.Frames == 300 && stats.Compared == 300 && stats.Equal == 300;
        pass = pass && strstr(lines, "SEGERR") == NULL;
        ro_check(report, "cmp-many-jobs", pass,
                 "300 frames against 300 jobs were not all paired without a limit error");
    }

    ro_cmp_enc_roi_selftest(report);

    return 0;
}


