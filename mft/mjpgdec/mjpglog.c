/*
 * mjpgdec 日志模块：每进程的日志文件、详细开关、大小上限与"只写一次再计数"。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 规则见模块文档的日志一节 [VID-ENC-MJMFT]。本文件的要点：
 * - 目录 C:\rock5t\tmp 不存在时不创建目录，关键行改写 OutputDebugStringA，详细行丢弃。
 * - 关键行写完立即 FlushFileBuffers：整机蓝屏时系统缓存中尚未写回的行会丢失。
 * - 详细开关在进程内只判定一次，打开时大小上限 16 MiB，否则 1 MiB。
 * - 同一"入口 + 原因"只在第一次写整行，其后只计数；登记表 256 项。
 * - 写文件、登记与汇总在同一把锁（CRITICAL_SECTION）下进行。日志写入失败不改变调用方的返回值。
 */
#include "mjpglog.h"

#include <windows.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 日志目录与文件名：目录由开发板上的运行环境建好，本模块不创建。 */
#define MJL_DIR L"C:\\rock5t\\tmp"
#define MJL_FILE_BASE L"C:\\rock5t\\tmp\\mjpgdec-"
/* 详细开关的文件形式：存在即打开详细行。 */
#define MJL_VERBOSE_FILE L"C:\\rock5t\\tmp\\rk_mjpgdec_verbose.txt"

#define MJL_DEFAULT_LIMIT ((size_t)1024 * 1024)
#define MJL_VERBOSE_LIMIT ((size_t)16 * 1024 * 1024)
#define MJL_MAX_ENTRIES 256
#define MJL_MAX_LINE 1200
#define MJL_MAX_CONTENT 1000

typedef struct MjlEntry {
    char *site;             /* 复制自调用方，按内容比较 */
    char *reason;
    unsigned long count;    /* 含第一次 */
} MjlEntry;

static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION g_lock;
static int g_lock_ready;    /* 1 = g_lock 已初始化 */
static HANDLE g_file;       /* 日志文件句柄；NULL 表示未打开或打开失败 */
static int g_file_tried;    /* 第一次写行时试开一次，之后不再试 */
static size_t g_written;    /* 已写入的字节数（含行尾换行），与 g_limit 比较 */
static size_t g_limit;
static int g_limit_hit;     /* 1 = 已写出大小上限说明行，其后的行丢弃 */
static int g_verbose;
static int g_summary_written;
static unsigned long long g_counters[MJL_COUNT_MAX];
static MjlEntry g_entries[MJL_MAX_ENTRIES];
static unsigned g_entry_count;
static MjlSinkFn g_sink;    /* 单测的替换输出；NULL 时写文件或 OutputDebugStringA */
static void *g_sink_context;

static int mjl_verbose_enabled(void)
{
    const char *value = getenv("RK_MJPGDEC_VERBOSE");

    if (value != NULL && strcmp(value, "1") == 0) {
        return 1;
    }
    return GetFileAttributesW(MJL_VERBOSE_FILE) != INVALID_FILE_ATTRIBUTES;
}

static BOOL CALLBACK mjl_once_init(PINIT_ONCE once, PVOID param, PVOID *context)
{
    (void)once;
    (void)param;
    (void)context;
    InitializeCriticalSection(&g_lock);
    g_lock_ready = 1;
    g_verbose = mjl_verbose_enabled();
    g_limit = g_verbose ? MJL_VERBOSE_LIMIT : MJL_DEFAULT_LIMIT;
    return TRUE;
}

static void mjl_ensure(void)
{
    (void)InitOnceExecuteOnce(&g_once, mjl_once_init, NULL, NULL);
}

/* 打开日志文件。目录不存在时返回，不创建目录。须持锁。 */
static void mjl_open_file(void)
{
    WCHAR path[MAX_PATH];

    g_file_tried = 1;
    if (GetFileAttributesW(MJL_DIR) == INVALID_FILE_ATTRIBUTES) {
        return;
    }
    if (swprintf(path, MAX_PATH, L"%s%lu.log", MJL_FILE_BASE,
                 (unsigned long)GetCurrentProcessId()) < 0) {
        return;
    }
    g_file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_file == INVALID_HANDLE_VALUE) {
        g_file = NULL;
        return;
    }
    {
        LARGE_INTEGER size;
        if (GetFileSizeEx(g_file, &size) && size.QuadPart > 0) {
            g_written = (size_t)size.QuadPart;  /* 同一进程号重开时接着算上限 */
        }
    }
}

static void mjl_prefix(char *out, size_t cap)
{
    snprintf(out, cap, "mjpgdec[%lu:%lu] ",
             (unsigned long)GetCurrentProcessId(), (unsigned long)GetCurrentThreadId());
}

static void mjl_line(char *out, size_t cap, const char *site, const char *content,
                     const char *reason)
{
    char prefix[64];

    mjl_prefix(prefix, sizeof(prefix));
    if (reason != NULL) {
        snprintf(out, cap, "%s%s: %s (reason: %s)", prefix, site, content, reason);
    } else {
        snprintf(out, cap, "%s%s: %s", prefix, site, content);
    }
}

/* 把一行送到替换输出、文件或 OutputDebugStringA。须持锁。
 * 文件打开失败时关键行改写调试输出，详细行丢弃（详细行不写盘）。 */
static void mjl_raw(const char *line, int flush)
{
    if (g_sink != NULL) {
        g_sink(g_sink_context, line);
        return;
    }
    if (g_file != NULL) {
        DWORD length = (DWORD)strlen(line);
        DWORD written = 0;
        if (WriteFile(g_file, line, length, &written, NULL)) {
            (void)WriteFile(g_file, "\r\n", 2, &written, NULL);
            if (flush) {
                (void)FlushFileBuffers(g_file);
            }
        }
        return;
    }
    if (flush) {
        OutputDebugStringA(line);
        OutputDebugStringA("\n");
    }
}

/* 记账后写一行。须持锁。达到上限时写一行说明并置标记，其后的行丢弃。 */
static void mjl_emit(const char *line, int flush)
{
    size_t length = strlen(line) + 1;

    if (g_limit_hit) {
        return;
    }
    if (g_sink == NULL && g_file == NULL && !g_file_tried) {
        mjl_open_file();
    }
    if (g_written + length > g_limit) {
        char note[MJL_MAX_LINE];
        char prefix[64];

        g_limit_hit = 1;
        mjl_prefix(prefix, sizeof(prefix));
        snprintf(note, sizeof(note), "%slog size limit reached (limit %llu bytes), later lines dropped",
                 prefix, (unsigned long long)g_limit);
        mjl_raw(note, 1);
        return;
    }
    g_written += length;
    mjl_raw(line, flush);
}

static unsigned long long mjl_counter(MjlCounter which)
{
    return g_counters[which];
}

static void mjl_summary_locked(void)
{
    char line[MJL_MAX_LINE];
    char prefix[64];
    unsigned i;

    if (g_summary_written) {
        return;
    }
    g_summary_written = 1;
    mjl_prefix(prefix, sizeof(prefix));
    snprintf(line, sizeof(line),
             "%ssummary: frames_in=%llu decoded=%llu dropped=%llu format_changes=%llu device_changes=%llu",
             prefix,
             mjl_counter(MJL_COUNT_FRAMES_IN), mjl_counter(MJL_COUNT_DECODED),
             mjl_counter(MJL_COUNT_DROPPED), mjl_counter(MJL_COUNT_FORMAT_CHANGES),
             mjl_counter(MJL_COUNT_DEVICE_CHANGES));
    mjl_emit(line, 1);
    for (i = 0; i < g_entry_count; i++) {
        if (g_entries[i].count > 1) {
            snprintf(line, sizeof(line), "%scount: %s %s x%lu", prefix,
                     g_entries[i].site, g_entries[i].reason, g_entries[i].count);
            mjl_emit(line, 1);
        }
    }
}

void MjlLine(const char *site, const char *fmt, ...)
{
    char content[MJL_MAX_CONTENT];
    char line[MJL_MAX_LINE];
    va_list ap;

    mjl_ensure();
    va_start(ap, fmt);
    vsnprintf(content, sizeof(content), fmt, ap);
    va_end(ap);
    mjl_line(line, sizeof(line), site, content, NULL);
    EnterCriticalSection(&g_lock);
    mjl_emit(line, 1);
    LeaveCriticalSection(&g_lock);
}

void MjlKey(const char *site, const char *reason, const char *fmt, ...)
{
    char content[MJL_MAX_CONTENT];
    char line[MJL_MAX_LINE];
    unsigned i;
    int first = 0;
    va_list ap;

    mjl_ensure();
    va_start(ap, fmt);
    vsnprintf(content, sizeof(content), fmt, ap);
    va_end(ap);
    mjl_line(line, sizeof(line), site, content, reason);
    EnterCriticalSection(&g_lock);
    for (i = 0; i < g_entry_count; i++) {
        if (strcmp(g_entries[i].site, site) == 0 &&
            strcmp(g_entries[i].reason, reason) == 0) {
            g_entries[i].count++;
            break;
        }
    }
    if (i == g_entry_count) {
        /* 新键：能登记就登记并写整行。登记表已满或复制失败时这一行照样写出，只是不计入汇总。 */
        first = 1;
        if (g_entry_count < MJL_MAX_ENTRIES) {
            char *site_copy = _strdup(site);
            char *reason_copy = _strdup(reason);
            if (site_copy != NULL && reason_copy != NULL) {
                g_entries[g_entry_count].site = site_copy;
                g_entries[g_entry_count].reason = reason_copy;
                g_entries[g_entry_count].count = 1;
                g_entry_count++;
            } else {
                free(site_copy);
                free(reason_copy);
            }
        }
    }
    if (first) {
        mjl_emit(line, 1);
    }
    LeaveCriticalSection(&g_lock);
}

void MjlVerbose(const char *site, const char *fmt, ...)
{
    char content[MJL_MAX_CONTENT];
    char line[MJL_MAX_LINE];
    va_list ap;

    mjl_ensure();
    if (!g_verbose) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(content, sizeof(content), fmt, ap);
    va_end(ap);
    mjl_line(line, sizeof(line), site, content, NULL);
    EnterCriticalSection(&g_lock);
    mjl_emit(line, 0);
    LeaveCriticalSection(&g_lock);
}

int MjlVerboseEnabled(void)
{
    mjl_ensure();
    return g_verbose;
}

void MjlCount(MjlCounter which, unsigned int n)
{
    if ((int)which < 0 || which >= MJL_COUNT_MAX) {
        return;
    }
    mjl_ensure();
    EnterCriticalSection(&g_lock);
    g_counters[which] += n;
    LeaveCriticalSection(&g_lock);
}

void MjlSummary(void)
{
    mjl_ensure();
    EnterCriticalSection(&g_lock);
    mjl_summary_locked();
    LeaveCriticalSection(&g_lock);
}

void MjlOnUnload(void)
{
    if (!g_lock_ready) {
        return;  /* 日志模块没用过：不打开文件、不创建目录 */
    }
    EnterCriticalSection(&g_lock);
    mjl_summary_locked();
    if (g_file != NULL) {
        CloseHandle(g_file);
        g_file = NULL;
    }
    LeaveCriticalSection(&g_lock);
}

void MjlSetSink(MjlSinkFn sink, void *context)
{
    mjl_ensure();
    EnterCriticalSection(&g_lock);
    g_sink = sink;
    g_sink_context = context;
    LeaveCriticalSection(&g_lock);
}

void MjlSetLimitForTest(size_t bytes)
{
    mjl_ensure();
    EnterCriticalSection(&g_lock);
    g_limit = bytes != 0 ? bytes : (g_verbose ? MJL_VERBOSE_LIMIT : MJL_DEFAULT_LIMIT);
    LeaveCriticalSection(&g_lock);
}

void MjlResetForTest(void)
{
    unsigned i;
    int k;

    mjl_ensure();
    EnterCriticalSection(&g_lock);
    for (i = 0; i < g_entry_count; i++) {
        free(g_entries[i].site);
        free(g_entries[i].reason);
        g_entries[i].site = NULL;
        g_entries[i].reason = NULL;
        g_entries[i].count = 0;
    }
    g_entry_count = 0;
    for (k = 0; k < (int)MJL_COUNT_MAX; k++) {
        g_counters[k] = 0;
    }
    g_written = 0;
    g_limit_hit = 0;
    g_summary_written = 0;
    LeaveCriticalSection(&g_lock);
}
