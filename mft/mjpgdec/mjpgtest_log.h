/*
 * 单测用例的报告、检查函数与日志用例（mjpglog.c）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 报告类型与 MjtCheck 在这里声明：mjpgtool.c 定义它们，各 mjpgtest_*.h 的用例函数向
 * 同一个报告登记检查项，后续小单的用例头文件 include 本文件即可共用。
 * 本文件的后半部分是日志用例的实现，由 mjpgtool.c 编进去（mjpgtest_*.h 只被它包含一次），
 * 因此实现函数带 static。
 *
 * 日志用例把 MjlSetSink 的输出换成内存缓冲，核对"只写一次再计数"、按原因分别计数、
 * 登记表满与大小上限四条；单测不写盘。
 */
#ifndef MJPGTEST_LOG_H
#define MJPGTEST_LOG_H

#include "mjpglog.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef struct MjtReport {
    unsigned long checks;     /* 已执行的检查项数 */
    unsigned long failures;   /* 失败的检查项数 */
} MjtReport;

/* 登记一项检查。失败时写一行 "check <名>: FAIL <原因>"，成功时不输出。 */
void MjtCheck(MjtReport *report, const char *name, int ok, const char *fmt, ...);

/* 日志用例：只写一次再计数、不同原因各写一行、登记表满、大小上限。返回新增的失败数。 */
unsigned long MjtLogRun(MjtReport *report);

#define MJT_CAP_LINES 300
#define MJT_CAP_LINE 200

typedef struct MjtCapture {
    char lines[MJT_CAP_LINES][MJT_CAP_LINE];
    unsigned long count;
} MjtCapture;

static MjtCapture g_mjt_log_capture;

static void mjt_log_sink(void *context, const char *line)
{
    MjtCapture *capture = (MjtCapture *)context;
    size_t length;

    if (capture == NULL || capture->count >= MJT_CAP_LINES) {
        return;
    }
    length = strlen(line);
    if (length > MJT_CAP_LINE - 1) {
        length = MJT_CAP_LINE - 1;
    }
    memcpy(capture->lines[capture->count], line, length);
    capture->lines[capture->count][length] = '\0';
    capture->count++;
}

/* 清空缓冲、登记表与计数，装上替换输出，并按参数设置大小上限（0 = 缺省）。 */
static void mjt_log_begin(size_t limit)
{
    g_mjt_log_capture.count = 0;
    MjlResetForTest();
    MjlSetSink(mjt_log_sink, &g_mjt_log_capture);
    MjlSetLimitForTest(limit);
}

static int mjt_log_has(unsigned long index, const char *needle)
{
    if (index >= g_mjt_log_capture.count) {
        return 0;
    }
    return strstr(g_mjt_log_capture.lines[index], needle) != NULL;
}

/* 同一入口与原因调用 5 次：写 1 行；汇总写 summary 行与 "SetInputType bad-size x5" 一行。 */
static void mjt_log_case_once(MjtReport *report)
{
    unsigned long i;
    int pass;

    mjt_log_begin(0);
    for (i = 0; i < 5; i++) {
        MjlKey("SetInputType", "bad-size",
               "frame 640x480 is rejected: width is not a multiple of 16");
    }
    MjlSummary();
    pass = g_mjt_log_capture.count == 3 &&
           mjt_log_has(0, "SetInputType:") && mjt_log_has(0, "reason: bad-size") &&
           mjt_log_has(1, "summary:") && mjt_log_has(1, "frames_in=0") &&
           mjt_log_has(2, "SetInputType bad-size x5");
    MjtCheck(report, "log.only-once", pass,
             "expected 1 key line, 1 summary line and 'SetInputType bad-size x5', got %lu line(s)",
             g_mjt_log_capture.count);
}

/* 同一入口下两个原因各 2 次：写 2 行；汇总两项各 x2。 */
static void mjt_log_case_per_reason(MjtReport *report)
{
    unsigned long i;
    int pass;

    mjt_log_begin(0);
    for (i = 0; i < 2; i++) {
        MjlKey("ProcessInput", "reason-a", "first cause, sample 0x%08lx", i);
        MjlKey("ProcessInput", "reason-b", "second cause, sample 0x%08lx", i);
    }
    MjlSummary();
    pass = g_mjt_log_capture.count == 5 &&
           mjt_log_has(0, "reason-a") && mjt_log_has(1, "reason-b") &&
           mjt_log_has(2, "summary:") &&
           mjt_log_has(3, "ProcessInput reason-a x2") &&
           mjt_log_has(4, "ProcessInput reason-b x2");
    MjtCheck(report, "log.per-reason", pass,
             "expected 2 key lines and two 'x2' count lines, got %lu line(s)",
             g_mjt_log_capture.count);
}

/* 登记表 256 项：257 个不同原因各 1 次，写 257 行（第 257 个不计数也照写）。 */
static void mjt_log_case_registry_full(MjtReport *report)
{
    unsigned long i;
    int pass;

    mjt_log_begin(0);
    for (i = 0; i < 257; i++) {
        char reason[32];
        snprintf(reason, sizeof(reason), "reason-%03lu", i);
        MjlKey("Registry", reason, "sample %lu", i);
    }
    pass = g_mjt_log_capture.count == 257 &&
           mjt_log_has(0, "reason-000") && mjt_log_has(256, "reason-256");
    MjtCheck(report, "log.registry-full", pass,
             "expected 257 lines (the 257th unregistered but written), got %lu line(s)",
             g_mjt_log_capture.count);
}

/* 大小上限 1,024 字节：写 100 行各 40 字节，写到上限时多一行说明，其后的行丢弃。 */
static void mjt_log_case_size_limit(MjtReport *report)
{
    static const char message[] = "0123456789abcdef0123456789abcdef01234567";  /* 40 字节 */
    unsigned long i;
    unsigned long payload;
    unsigned long before;
    size_t bytes = 0;
    size_t next;
    int pass;

    mjt_log_begin(1024);
    for (i = 0; i < 100; i++) {
        MjlLine("Limit", "%s", message);
    }
    payload = g_mjt_log_capture.count > 0 ? g_mjt_log_capture.count - 1 : 0;
    for (i = 0; i < payload; i++) {
        bytes += strlen(g_mjt_log_capture.lines[i]) + 1;
    }
    next = payload > 0 ? strlen(g_mjt_log_capture.lines[payload - 1]) + 1 : 0;
    pass = g_mjt_log_capture.count > 1 && payload < 100 &&
           mjt_log_has(g_mjt_log_capture.count - 1, "log size limit reached") &&
           bytes <= 1024 && bytes + next > 1024;
    before = g_mjt_log_capture.count;
    for (i = 0; i < 10; i++) {
        MjlLine("Limit", "%s", message);
    }
    pass = pass && g_mjt_log_capture.count == before;
    MjtCheck(report, "log.size-limit", pass,
             "expected %llu bytes of lines then one limit line (count %lu, kept %lu line(s))",
             (unsigned long long)bytes, g_mjt_log_capture.count, payload);
}

unsigned long MjtLogRun(MjtReport *report)
{
    unsigned long failures_before = report->failures;

    mjt_log_case_once(report);
    mjt_log_case_per_reason(report);
    mjt_log_case_registry_full(report);
    mjt_log_case_size_limit(report);
    return report->failures - failures_before;
}

#endif /* MJPGTEST_LOG_H */
