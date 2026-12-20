/* 寄存器对照测试台的入口：参数、用法、-selftest、-mpp-dump 与 -ours 的分派。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-ORCL
 *
 * 只做分派与参数检查；各命令的实现分在各自的翻译单元（本头只为入口与各模块保留
 * 接口）。参数不认识时写一行原因，退出码 64。 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "regoracle.h"

/* 设备替身回填的码流长度缺省值（rofake_dev.c 的 RO_DEV_ENC_BSLEN 也是 256）：
 * -enc-bslen 只给一个核对开关时，另一个仍按缺省传给 ro_dev_enc_fill_override。
 * -enc-qpsum-bias 的缺省 0 由设备替身自己保持（rofake_dev.c 的静态量），这里不给
 * 它传值，所以它不在上面这一句里。 */
#define RO_ENC_BSLEN_DEFAULT 256u

static void ro_print_usage(FILE *out)
{
    fprintf(out, "usage: regoracle.exe -selftest | -mpp-info | -mpp-dump [-enc] [-seg <name>[,<name>...]] [-v] [-mem]\n");
    fprintf(out, "       regoracle.exe -mpp-dump -enc [-enc-bslen <n>] [-enc-stat <n>] [-enc-qpsum-bias <n>]\n");
    fprintf(out, "                    [-seg <name>[,<name>...]] [-v]\n");
    fprintf(out, "       regoracle.exe -mpp-dump -file <stream> -codec <h264|hevc|vp9|av1> [-v] [-mem]\n");
    fprintf(out, "       regoracle.exe -ours <dump file> [-seg <name>[,<name>...]] [-v]\n");
    fprintf(out, "       regoracle.exe -ours <dump file> -file <stream> -codec <h264|hevc|vp9|av1> [-v]\n");
    fprintf(out, "  -selftest   run the POSIX shim, OS layer, fake platform, device and comparator self tests\n");
    fprintf(out, "  -mpp-info   print the MPP soc, hardware ids, encoder and decoder HALs and coding support\n");
    fprintf(out, "  -mpp-dump   decode the built-in streams with MPP and print every register written\n");
    fprintf(out, "  -enc        -mpp-dump: encode the built-in H.264, HEVC, JPEG and ROI\n");
    fprintf(out, "              segments instead of decoding; every segment is fixed QP,\n");
    fprintf(out, "              and JPEG starts one job per core part on rk3588 (four jobs for a\n");
    fprintf(out, "              picture above 1280x720); the four ROI segments carry one QP map\n");
    fprintf(out, "              per frame\n");
    fprintf(out, "  -enc-bslen <n>  with -mpp-dump -enc: make the fake device report n byte(s) of stream\n");
    fprintf(out, "              length (0x4000) instead of 256; only to check that it does not reach the\n");
    fprintf(out, "              write table\n");
    fprintf(out, "  -enc-stat <n>   with -mpp-dump -enc: make the fake device report n in every statistic\n");
    fprintf(out, "              word of the status segment instead of 0; same purpose as -enc-bslen\n");
    fprintf(out, "  -enc-qpsum-bias <n>  with -mpp-dump -enc: add n to the QP sum (0x400C) the fake\n");
    fprintf(out, "              device reports, 0 by default; only to check that it does not reach\n");
    fprintf(out, "              the write table (with ROI on the sum stays blocks x frame QP)\n");
    fprintf(out, "  -ours <file> compare the writable tables of a vdecprobe or vencprobe dump file with\n");
    fprintf(out, "              MPP, segment by segment (encoders are encoded at fixed QP)\n");
    fprintf(out, "  -seg <list> comma separated segment names; -mpp-dump defaults to every segment with a packet\n");
    fprintf(out, "              source, -ours to every segment the dump file names\n");
    fprintf(out, "  -file <f>   -mpp-dump: decode this stream file instead of the built-in segments; -ours:\n");
    fprintf(out, "              compare the dump against this stream; the segment name is the file name\n");
    fprintf(out, "              without its extension\n");
    fprintf(out, "  -codec <c>  with -file: h264, hevc, vp9 or av1\n");
    fprintf(out, "  -v          -mpp-dump: print the buffer offset of address registers and the rcb entries;\n");
    fprintf(out, "              -ours: also print the differences the known-table masks explain\n");
    fprintf(out, "  -mem        -mpp-dump: also print the private tables MPP put in its buffers (MPPMEM)\n");
}

/* CRC32（多项式 0xEDB88320，与解码探针的 VpdCrcUpdate 同一条）：表的摘要与比
 * 较器核对表的内容都用它。 */
uint32_t ro_crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    unsigned bit;

    for (i = 0; i < size; i++) {
        crc ^= data[i];
        for (bit = 0; bit < 8u; bit++)
            crc = ((crc & 1u) != 0u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

void ro_check(RoTestReport *report, const char *name, int pass, const char *detail)
{
    report->checks++;
    if (pass) {
        printf("CHECK %s: PASS\n", name);
        fflush(stdout);
        return;
    }
    report->failures++;
    printf("CHECK %s: FAIL (%s)\n", name, detail ? detail : "no detail");
    fflush(stdout);
}

static int ro_run_selftest(void)
{
    RoTestReport report = { 0, 0 };

    mppwin_selftest(&report);
    os_layer_selftest(&report);
    rofake_plat_selftest(&report);
    rofake_dev_selftest(&report);
    ro_streams_selftest(&report);
    ro_mpp_enc_selftest(&report);
    ro_cmp_selftest(&report);
    printf("regoracle selftest: %s (%d checks)\n",
           report.failures ? "FAIL" : "PASS", report.checks);
    fflush(stdout);
    return report.failures ? RO_EXIT_CHECK : RO_EXIT_OK;
}

/* -codec 的取值：四个名字到 RO_FILE_*；不是四者之一时返回 -1。 */
static int ro_codec_parse(const char *name)
{
    if (strcmp(name, "h264") == 0)
        return RO_FILE_H264;
    if (strcmp(name, "hevc") == 0)
        return RO_FILE_HEVC;
    if (strcmp(name, "vp9") == 0)
        return RO_FILE_VP9;
    if (strcmp(name, "av1") == 0)
        return RO_FILE_AV1;
    return -1;
}

/* 解析 -seg、-v、-mem、-enc、-enc-bslen、-enc-stat、-enc-qpsum-bias 与 -file/-codec：
 * -mpp-dump 与 -ours 共用。Selected 收段表的下标；ExplicitList 置 1 表示给了 -seg。Mem
 * 置 1 表示给了 -mem，只有 -mpp-dump 收这个开关。File 与 Codec 交出 -file 与 -codec 的
 * 取值（没给时为 NULL 与 -1）。Enc 置 1 表示给了 -enc（只有 -mpp-dump 收）；BsLen、Stat
 * 与 QpSumBias 是 -enc-bslen、-enc-stat 与 -enc-qpsum-bias 的取值，没给时是 -1。
 * 返回 0 = 成功，RO_EXIT_USAGE = 用法错误（原因已写到标准输出）。 */
static int ro_scan_options(int argc, char **argv, int start, int *selected, int *selected_count,
                           int *verbose, int *explicit_list, int *mem, int allow_mem,
                           const char **file, int *codec, int allow_enc, int *enc, int *bslen,
                           int *stat, int *qpsum_bias, int *enc_selected,
                           int *enc_selected_count)
{
    int i;

    for (i = start; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0) {
            *verbose = 1;
        } else if (strcmp(argv[i], "-mem") == 0) {
            if (!allow_mem) {
                fprintf(stdout, "regoracle: -mem is only valid with -mpp-dump\n");
                ro_print_usage(stdout);
                return RO_EXIT_USAGE;
            }
            *mem = 1;
        } else if (strcmp(argv[i], "-enc") == 0) {
            if (!allow_enc) {
                fprintf(stdout, "regoracle: -enc is only valid with -mpp-dump\n");
                ro_print_usage(stdout);
                return RO_EXIT_USAGE;
            }
            *enc = 1;
        } else if (strcmp(argv[i], "-enc-bslen") == 0 || strcmp(argv[i], "-enc-stat") == 0 ||
                   strcmp(argv[i], "-enc-qpsum-bias") == 0) {
            const char *name = argv[i];
            char *end = NULL;
            long value;

            if (!allow_enc) {
                fprintf(stdout, "regoracle: %s is only valid with -mpp-dump -enc\n", name);
                ro_print_usage(stdout);
                return RO_EXIT_USAGE;
            }
            if (i + 1 >= argc) {
                fprintf(stdout, "regoracle: %s needs a value\n", name);
                ro_print_usage(stdout);
                return RO_EXIT_USAGE;
            }
            i++;
            value = strtol(argv[i], &end, 0);
            if (!end || *end != '\0' || value < 0 || value > 0x7FFFFFFFL) {
                fprintf(stdout, "regoracle: %s must be a value in 0..2147483647, got \"%s\"\n",
                        name, argv[i]);
                ro_print_usage(stdout);
                return RO_EXIT_USAGE;
            }
            if (name[5] == 'b')
                *bslen = (int)value;
            else if (name[5] == 'q')
                *qpsum_bias = (int)value;
            else
                *stat = (int)value;
        } else if (strcmp(argv[i], "-file") == 0) {
            if (i + 1 >= argc) {
                fprintf(stdout, "regoracle: -file needs a stream file\n");
                ro_print_usage(stdout);
                return RO_EXIT_USAGE;
            }
            i++;
            *file = argv[i];
        } else if (strcmp(argv[i], "-codec") == 0) {
            if (i + 1 >= argc) {
                fprintf(stdout, "regoracle: -codec needs h264, hevc, vp9 or av1\n");
                ro_print_usage(stdout);
                return RO_EXIT_USAGE;
            }
            i++;
            *codec = ro_codec_parse(argv[i]);
            if (*codec < 0) {
                fprintf(stdout, "regoracle: -codec must be h264, hevc, vp9 or av1, got \"%s\"\n",
                        argv[i]);
                ro_print_usage(stdout);
                return RO_EXIT_USAGE;
            }
        } else if (strcmp(argv[i], "-seg") == 0) {
            const char *list;
            char name[256];

            if (i + 1 >= argc) {
                fprintf(stdout, "regoracle: -seg needs a segment name\n");
                ro_print_usage(stdout);
                return RO_EXIT_USAGE;
            }
            i++;
            *explicit_list = 1;
            list = argv[i];
            while (*list) {
                const char *comma = strchr(list, ',');
                size_t len = comma ? (size_t)(comma - list) : strlen(list);
                int index;

                if (len == 0 || len >= sizeof(name)) {
                    fprintf(stdout, "regoracle: -seg has an empty or too long name\n");
                    ro_print_usage(stdout);
                    return RO_EXIT_USAGE;
                }
                memcpy(name, list, len);
                name[len] = '\0';
                index = ro_segment_find(name);
                if (index < 0) {
                    /* 编码段不在段表里，按编码表查；-ours 不收编码段（比较器按段表取段，见
                     * regoracle_streams.c 的说明）。 */
                    int enc_index = allow_enc ? ro_enc_segment_find(name) : -1;

                    if (enc_index < 0) {
                        fprintf(stdout, "regoracle: unknown segment \"%s\"\n", name);
                        ro_print_usage(stdout);
                        return RO_EXIT_USAGE;
                    }
                    if (*enc_selected_count >= 64) {
                        fprintf(stdout, "regoracle: -seg lists more than 64 segments\n");
                        ro_print_usage(stdout);
                        return RO_EXIT_USAGE;
                    }
                    enc_selected[(*enc_selected_count)++] = enc_index;
                    if (!comma)
                        break;
                    list = comma + 1;
                    if (*list == '\0') {
                        fprintf(stdout, "regoracle: -seg ends with a comma\n");
                        ro_print_usage(stdout);
                        return RO_EXIT_USAGE;
                    }
                    continue;
                }
                if (*selected_count >= 64) {
                    fprintf(stdout, "regoracle: -seg lists more than 64 segments\n");
                    ro_print_usage(stdout);
                    return RO_EXIT_USAGE;
                }
                selected[(*selected_count)++] = index;
                if (!comma)
                    break;
                list = comma + 1;
                if (*list == '\0') {
                    fprintf(stdout, "regoracle: -seg ends with a comma\n");
                    ro_print_usage(stdout);
                    return RO_EXIT_USAGE;
                }
            }
        } else {
            fprintf(stdout, "regoracle: unknown argument \"%s\"\n", argv[i]);
            ro_print_usage(stdout);
            return RO_EXIT_USAGE;
        }
    }

    /* -file 与 -codec 成对给出，只给一个时按用法错误报；不给 -file 时 -seg 照旧。
     * 两者与 -seg 互斥：一份磁盘码流就是一个段。-mpp-dump 与 -ours 都收这两个开关。 */
    if (*file || *codec >= 0) {
        if (!*file || *codec < 0) {
            fprintf(stdout, "regoracle: -file and -codec go together\n");
            ro_print_usage(stdout);
            return RO_EXIT_USAGE;
        }
        if (*explicit_list) {
            fprintf(stdout, "regoracle: -file cannot be combined with -seg\n");
            ro_print_usage(stdout);
            return RO_EXIT_USAGE;
        }
        if (*enc) {
            fprintf(stdout, "regoracle: -file cannot be combined with -enc: a stream file is decoded\n");
            ro_print_usage(stdout);
            return RO_EXIT_USAGE;
        }
    }

    /* 三个核对开关只换设备替身的回填值，只有编码一路用得到。 */
    if ((*bslen >= 0 || *stat >= 0 || *qpsum_bias >= 0) && !*enc) {
        fprintf(stdout, "regoracle: -enc-bslen, -enc-stat and -enc-qpsum-bias are only valid"
                        " with -mpp-dump -enc\n");
        ro_print_usage(stdout);
        return RO_EXIT_USAGE;
    }

    /* 两类的段名不同，一次运行只跑一类：-seg 点名另一类的段时写原因。 */
    if (allow_enc && *enc && *selected_count) {
        fprintf(stdout, "regoracle: -enc runs encode segments; -seg names a decode segment\n");
        ro_print_usage(stdout);
        return RO_EXIT_USAGE;
    }
    if (allow_enc && !*enc && *enc_selected_count) {
        fprintf(stdout, "regoracle: -seg names an encode segment, add -enc\n");
        ro_print_usage(stdout);
        return RO_EXIT_USAGE;
    }
    return RO_EXIT_OK;
}

/* 作业的偏移表里寄存器号 → 缓冲内偏移；没记下这个寄存器时返回 0。 */
static int ro_job_offset_of(const RoJob *job, uint32_t offset, uint32_t *value)
{
    int i;

    for (i = 0; i < job->OffsetCount; i++) {
        if (job->Offsets[i].RegIdx * 4u == offset) {
            *value = job->Offsets[i].Offset;
            return 1;
        }
    }
    return 0;
}

/* 本作业写过的某个字；没写过时返回 0。 */
static int ro_job_reg_of(const RoJob *job, uint32_t offset, uint32_t *value)
{
    int i;

    for (i = 0; i < job->RegCount; i++) {
        if (job->Regs[i].Offset == offset) {
            *value = job->Regs[i].Value;
            return 1;
        }
    }
    return 0;
}

/* 一张表的十六进制行：每行 64 字节、128 个大写字符，起点从 +0x0 起连续。 */
static void ro_print_table_hex(const char *seg, int frame, const char *table, uint32_t start,
                               const uint8_t *data, uint32_t bytes)
{
    static const char k_hex[] = "0123456789ABCDEF";
    char buf[129];
    uint32_t i;

    for (i = 0; i < bytes; i++) {
        buf[i * 2u] = k_hex[(data[i] >> 4) & 0x0Fu];
        buf[i * 2u + 1u] = k_hex[data[i] & 0x0Fu];
    }
    buf[bytes * 2u] = '\0';

    printf("MPPMEM %s frame %d: table %s +0x%X %s\n", seg, frame, table, (unsigned)start, buf);
}

/* 一个作业的私有表：-mem 时写在这个作业的 reg 行之后、下一作业之前。缺表另写
 * 一行 SEGERR，该段记工具错误。 */
static int ro_dump_one_job_tables(const RoSegment *seg, int frame, const RoJob *job)
{
    int err = 0;
    int t;

    for (t = 0; t < job->TableCount; t++) {
        const RoJobTable *tab = &job->Tables[t];
        uint32_t start;

        if (tab->Missing) {
            printf("MPPMEM %s frame %d: table %s missing: %s\n", seg->Name, frame, tab->Name,
                   tab->Why);
            printf("SEGERR %s: job %d table %s: %s\n", seg->Name, frame, tab->Name, tab->Why);
            err = 1;
            continue;
        }

        printf("MPPMEM %s frame %d: table %s reg=0x%03X fd=%d off=0x%X bytes=%u crc=0x%08X\n",
               seg->Name, frame, tab->Name, (unsigned)tab->RegOffset, tab->Fd,
               (unsigned)tab->Offset, (unsigned)tab->Length,
               (unsigned)ro_crc32(tab->Data, tab->Length));
        for (start = 0; start < tab->Length; start += 64u) {
            uint32_t n = tab->Length - start;

            if (n > 64u)
                n = 64u;
            ro_print_table_hex(seg->Name, frame, tab->Name, start, tab->Data + start, n);
        }
    }

    return err;
}

/* 一段的作业逐字打印，返回本段的工具错误数（0 或 1）。声明了期望作业数的段在作业行
 * 之后核对实际作业数与每个作业的 sw51 流长，不符时写一行 SEGERR。Stop 为 NULL 时是
 * 内置段；非 NULL 时是动态段（-file），MPP 的截断点写在作业行之后。 */
static int ro_dump_one_segment(const RoSegment *seg, int verbose, int mem, RoMppStop *stop)
{
    const RoSegmentExpect *expect;
    char why[512];
    int jobs;
    int err = 0;
    int i;
    int failed;

    if (ro_enc_segment_of(seg))
        failed = ro_mpp_encode_segment(seg, why, sizeof(why));
    else if (stop)
        failed = ro_mpp_dump_segment_stop(seg, stop, why, sizeof(why));
    else
        failed = ro_mpp_dump_segment(seg, why, sizeof(why));
    if (failed) {
        printf("SEGERR %s: %s\n", seg->Name, why);
        fflush(stdout);
        return 1;
    }

    jobs = ro_capture_count();
    for (i = 0; i < jobs; i++) {
        const RoJob *job = ro_capture_job(i);
        int r;

        if (!job)
            continue;

        for (r = 0; r < job->RegCount; r++) {
            const RoJobReg *reg = &job->Regs[r];

            printf("MPP %s frame %d: reg=0x%03X value=0x%08X", seg->Name, i,
                   (unsigned)reg->Offset, (unsigned)reg->Value);
            if (verbose && ro_seg_reg_is_address(seg, reg->Offset)) {
                uint32_t off;
                int fd = (int)reg->Value;

                printf(" fd=%d size=%llu", fd, (unsigned long long)reg->Size);
                if (ro_job_offset_of(job, reg->Offset, &off))
                    printf(" off=0x%03X", (unsigned)off);
                else
                    printf(" off=none");
            }
            printf("\n");
        }

        if (verbose) {
            for (r = 0; r < job->RcbCount; r++)
                printf("MPP %s frame %d: rcb reg=%u size=%u\n", seg->Name, i,
                       (unsigned)job->Rcbs[r].RegIdx, (unsigned)job->Rcbs[r].Size);
        }

        if (mem)
            err += ro_dump_one_job_tables(seg, i, job);
    }

    printf("MPP %s: jobs=%d client=%d\n", seg->Name, jobs,
           jobs ? ro_capture_job(0)->Client : 0);

    /* 动态段的 MPP 截断点：作业行之后一行，比较器据此按截断点配对。 */
    if (stop && stop->Stopped)
        printf("MPPSTOP %s at %d: %s\n", seg->Name, stop->AtJob, stop->Why);

    /* 按段声明的期望：作业数必须相等，声明了流长时逐个作业核对 sw51 的低 24 位。
     * 动态段按文件名取名，可能与内置段同名，段表声明的期望不适用于它。 */
    expect = stop ? NULL : ro_segment_expect(seg);
    if (expect) {
        if (jobs != expect->Jobs) {
            printf("SEGERR %s: mpp jobs %d, declared %d\n", seg->Name, jobs, expect->Jobs);
            err = 1;
        } else if (expect->StreamLens && expect->StreamLenCount > 0) {
            for (i = 0; i < jobs && i < expect->StreamLenCount; i++) {
                const RoJob *job = ro_capture_job(i);
                uint32_t value = 0;

                if (!job || !ro_job_reg_of(job, 0x0CCu, &value)) {
                    printf("SEGERR %s: job %d: no sw51 (0x0CC) in the write table\n", seg->Name,
                           i);
                    err = 1;
                    break;
                }
                value &= 0x00FFFFFFu;
                if (value != expect->StreamLens[i]) {
                    printf("SEGERR %s: job %d: sw51 stream length 0x%06X, declared 0x%06X\n",
                           seg->Name, i, (unsigned)value, (unsigned)expect->StreamLens[i]);
                    err = 1;
                    break;
                }
            }
        }
    }

    fflush(stdout);
    return err;
}

static int ro_run_mpp_dump(int argc, char **argv)
{
    int selected[64];
    int selected_count = 0;
    int enc_selected[64];
    int enc_selected_count = 0;
    const RoSegment *run[64];
    int run_count = 0;
    int verbose = 0;
    int mem = 0;
    int segments = 0;
    int jobs = 0;
    int segerr = 0;
    int explicit_list = 0;
    const char *file = NULL;
    int codec = -1;
    int enc = 0;
    int bslen = -1;
    int stat = -1;
    int qpsum_bias = -1;
    RoFileSegment file_seg;
    RoMppStop stop;
    int i;

    if (ro_scan_options(argc, argv, 2, selected, &selected_count, &verbose, &explicit_list, &mem, 1,
                        &file, &codec, 1, &enc, &bslen, &stat, &qpsum_bias, enc_selected,
                        &enc_selected_count))
        return RO_EXIT_USAGE;

    if (file) {
        char why[512];

        /* 一份磁盘码流就是一个段：段名取文件名去掉扩展名，容器在 Open 时按内容认。
         * 路径或文件名不合用时是用法错误；读不进或容器与格式不符时由该段写 SEGERR。 */
        if (ro_file_segment_init(&file_seg, file, codec, why, sizeof(why))) {
            fprintf(stdout, "regoracle: %s\n", why);
            ro_print_usage(stdout);
            return RO_EXIT_USAGE;
        }
        memset(&stop, 0, sizeof(stop));
        segments = 1;
        segerr = ro_dump_one_segment(&file_seg.Seg, verbose, mem, &stop);
        jobs = ro_capture_count();
    } else {
        /* 编码一路先按 -enc 换设备替身的回填值：三个开关只供核对回填值是否进写表。 */
        if (enc && (bslen >= 0 || stat >= 0))
            ro_dev_enc_fill_override(bslen >= 0 ? (uint32_t)bslen : RO_ENC_BSLEN_DEFAULT,
                                     stat >= 0 ? (uint32_t)stat : 0u);
        if (enc && qpsum_bias >= 0)
            ro_dev_enc_qpsum_bias((uint32_t)qpsum_bias);

        /* 要跑的段：编码一路按编码表（不在段表里，理由见 regoracle_streams.c），
         * 解码一路按段表。不给 -seg 时按表序取全部。 */
        if (enc) {
            if (!explicit_list) {
                for (i = 0; i < ro_enc_segment_count() && run_count < 64; i++)
                    run[run_count++] = ro_enc_segment_at(i);
            } else {
                for (i = 0; i < enc_selected_count && run_count < 64; i++)
                    run[run_count++] = ro_enc_segment_at(enc_selected[i]);
            }
        } else {
            if (!explicit_list) {
                for (i = 0; i < k_ro_segment_count; i++) {
                    if (k_ro_segments[i].Open)
                        selected[selected_count++] = i;
                }
            }
            for (i = 0; i < selected_count && run_count < 64; i++)
                run[run_count++] = &k_ro_segments[selected[i]];
        }

        for (i = 0; i < run_count; i++) {
            const RoSegment *seg = run[i];
            const RoEncSegment *enc_cfg = ro_enc_segment_of(seg);
            int err;

            /* 不比的一段：写一行 SKIP 与原因，不计入 segments= 与 jobs=。 */
            if (enc_cfg && enc_cfg->SkipWhy) {
                printf("SKIP %s: %s\n", seg->Name, enc_cfg->SkipWhy);
                continue;
            }

            /* 本版本还没有这段的取包实现：默认列表里跳过，点名要它时按工具错误报。 */
            if (!seg->Open && !enc_cfg) {
                if (!explicit_list) {
                    fprintf(stderr, "regoracle: segment %s has no packet source in this build, skipped\n",
                            seg->Name);
                    continue;
                }
                printf("SEGERR %s: no packet source in this build\n", seg->Name);
                segerr++;
                continue;
            }

            segments++;
            err = ro_dump_one_segment(seg, verbose, mem, NULL);
            jobs += ro_capture_count();
            segerr += err;
        }
    }

    printf("RESULT segments=%d jobs=%d segerr=%d exit=%d\n", segments, jobs, segerr,
           segerr ? RO_EXIT_TOOL : RO_EXIT_OK);
    fflush(stdout);
    return segerr ? RO_EXIT_TOOL : RO_EXIT_OK;
}

static int ro_run_ours(int argc, char **argv)
{
    int selected[64];
    int selected_count = 0;
    int verbose = 0;
    int mem = 0;
    int explicit_list = 0;
    const char *file = NULL;
    int codec = -1;
    int enc = 0;
    int bslen = -1;
    int stat = -1;
    int qpsum_bias = -1;
    RoFileSegment file_seg;
    int rc;

    if (argc < 3 || argv[2][0] == '-') {
        fprintf(stdout, "regoracle: -ours needs the vdecprobe dump file as its first argument\n");
        ro_print_usage(stdout);
        return RO_EXIT_USAGE;
    }
    if (ro_scan_options(argc, argv, 3, selected, &selected_count, &verbose, &explicit_list, &mem, 0,
                        &file, &codec, 0, &enc, &bslen, &stat, &qpsum_bias, NULL, NULL))
        return RO_EXIT_USAGE;

    /* 动态段按一次运行建一份，交给比较器；它不进段表。路径或文件名不合用时是用法错误，
     * 读不进或容器与格式不符时由比较器写该段的 SEGERR。 */
    if (file) {
        char why[512];

        if (ro_file_segment_init(&file_seg, file, codec, why, sizeof(why))) {
            fprintf(stdout, "regoracle: %s\n", why);
            ro_print_usage(stdout);
            return RO_EXIT_USAGE;
        }
        rc = ro_cmp_run(argv[2], selected, selected_count, explicit_list, &file_seg, codec, verbose);
    } else {
        rc = ro_cmp_run(argv[2], selected, selected_count, explicit_list, NULL, -1, verbose);
    }
    if (rc == RO_EXIT_USAGE)
        ro_print_usage(stdout);
    return rc;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stdout, "regoracle: no command given\n");
        ro_print_usage(stdout);
        return RO_EXIT_USAGE;
    }

    if (strcmp(argv[1], "-selftest") == 0) {
        if (argc > 2) {
            fprintf(stdout, "regoracle: -selftest takes no argument, got \"%s\"\n", argv[2]);
            ro_print_usage(stdout);
            return RO_EXIT_USAGE;
        }
        return ro_run_selftest();
    }

    if (strcmp(argv[1], "-mpp-info") == 0) {
        if (argc > 2) {
            fprintf(stdout, "regoracle: -mpp-info takes no argument, got \"%s\"\n", argv[2]);
            ro_print_usage(stdout);
            return RO_EXIT_USAGE;
        }
        return rofake_plat_mpp_info();
    }

    if (strcmp(argv[1], "-mpp-dump") == 0)
        return ro_run_mpp_dump(argc, argv);

    if (strcmp(argv[1], "-ours") == 0)
        return ro_run_ours(argc, argv);

    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        ro_print_usage(stdout);
        return RO_EXIT_OK;
    }

    fprintf(stdout, "regoracle: unknown argument \"%s\"\n", argv[1]);
    ro_print_usage(stdout);
    return RO_EXIT_USAGE;
}
