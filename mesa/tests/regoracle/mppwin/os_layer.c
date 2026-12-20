/* OS 层的实现：MPP 在 Windows 上要用的内存、环境变量与日志。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-ORCL
 *
 * MPP 的 osal\linux\os_*.c 全部包在 #if defined(linux) 里，在 Windows 上即使
 * 被编译也是空的翻译单元；本程序不把它们放进编译清单，这四个类别的符号由
 * 这里按 MPP 的三个头（os_mem.h、os_env.h、os_log.h）的原型提供。
 *
 * 与 Linux 版的差别只在机制：内存走 C 运行库的对齐分配（MPP 的 allocator_std
 * 与 mpp_mem.c 都假定 os_malloc 的指针能直接交给 os_free），环境变量走 C 运行
 * 库的 getenv 与 _putenv_s，日志写标准错误（本程序的标准输出只放自己的行）。 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <malloc.h>

#include "os_mem.h"
#include "os_env.h"
#include "os_log.h"

#include "regoracle.h"

/* 拒绝的原因：同一原因只写第一次。本程序以无线程模式驱动 MPP，OS 层只在一个
 * 线程上被调用，这个计数不做原子操作。 */
static int g_os_alignment_reported;
static int g_os_memory_reported;
static int g_os_env_reported;

static void os_report_once(int *flag, const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    if (*flag == 0) {
        *flag = 1;
        fputs("os_layer: ", stderr);
        vfprintf(stderr, fmt, args);
        fputc('\n', stderr);
    }
    va_end(args);
}

/* 对齐必须是 2 的幂且不小于指针宽度：posix_memalign 与 _aligned_malloc 的同一要求。 */
static int os_alignment_bad(const char *caller, size_t alignment)
{
    size_t minimum = sizeof(void *);

    if (alignment >= minimum && (alignment & (alignment - 1)) == 0)
        return 0;
    os_report_once(&g_os_alignment_reported,
                   "%s alignment %lu is not a power of two above the pointer size",
                   caller, (unsigned long)alignment);
    return 1;
}

int os_malloc(void **memptr, size_t alignment, size_t size)
{
    void *ptr;

    if (!memptr)
        return EINVAL;
    if (os_alignment_bad("os_malloc", alignment))
        return EINVAL;
    /* 大小为 0 时也给出一个可释放的块：posix_memalign 允许 size 为 0。 */
    ptr = _aligned_malloc(size ? size : 1, alignment);
    if (!ptr) {
        os_report_once(&g_os_memory_reported, "os_malloc of %lu bytes failed", (unsigned long)size);
        return ENOMEM;
    }
    *memptr = ptr;
    return 0;
}

int os_realloc(void *src, void **dst, size_t alignment, size_t size)
{
    void *ptr;

    if (!dst)
        return -1;
    *dst = NULL;
    if (os_alignment_bad("os_realloc", alignment))
        return -1;
    /* 源块来自 _aligned_malloc，必须用 _aligned_realloc 换大小，否则 os_free
     * 的 _aligned_free 会拿到普通堆块。 */
    ptr = _aligned_realloc(src, size ? size : 1, alignment);
    if (!ptr) {
        os_report_once(&g_os_memory_reported, "os_realloc to %lu bytes failed", (unsigned long)size);
        return -1;
    }
    *dst = ptr;
    return 0;
}

void os_free(void *ptr)
{
    if (ptr)
        _aligned_free(ptr);
}

RK_S32 os_get_env_u32(const char *name, RK_U32 *value, RK_U32 default_value)
{
    const char *text;

    if (!name || !value)
        return -1;
    text = getenv(name);
    if (!text) {
        *value = default_value;
        return 0;
    }
    {
        char *end = NULL;
        unsigned long parsed;
        int base = (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) ? 16 : 10;

        errno = 0;
        parsed = strtoul(text, &end, base);
        if (errno != 0 || end == text) {
            errno = 0;
            *value = default_value;
            return 0;
        }
        *value = (RK_U32)parsed;
    }
    return 0;
}

RK_S32 os_get_env_str(const char *name, const char **value, const char *default_value)
{
    if (!name || !value)
        return -1;
    *value = getenv(name);
    if (!*value)
        *value = default_value;
    return 0;
}

RK_S32 os_set_env_u32(const char *name, RK_U32 value)
{
    char text[32];
    errno_t status;

    if (!name)
        return -1;
    snprintf(text, sizeof(text), "%u", (unsigned int)value);
    status = _putenv_s(name, text);
    if (status != 0)
        os_report_once(&g_os_env_reported, "os_set_env_u32 for \"%s\" failed with %d", name, (int)status);
    return (RK_S32)status;
}

RK_S32 os_set_env_str(const char *name, char *value)
{
    errno_t status;

    if (!name)
        return -1;
    /* 与 Linux 的 setenv(name, value, 1) 一致：值为 NULL 时按空串处理，
     * 即把变量写成空值而不是删除。 */
    status = _putenv_s(name, value ? value : "");
    if (status != 0)
        os_report_once(&g_os_env_reported, "os_set_env_str for \"%s\" failed with %d", name, (int)status);
    return (RK_S32)status;
}

/* ---- 日志 -------------------------------------------------------------------------------------------------------- */

/* 日志行形与 Linux 版相同：先 tag，再 msg（msg 已由 mpp_log.c 补上新行）。
 * 这里写到标准错误：本程序的标准输出只放比较结果的行。 */
static void os_log_write(const char *tag, const char *msg, va_list list)
{
    if (tag)
        fprintf(stderr, "%s: ", tag);
    vfprintf(stderr, msg ? msg : "", list);
}

void os_log_trace(const char *tag, const char *msg, va_list list)
{
    os_log_write(tag, msg, list);
}

void os_log_debug(const char *tag, const char *msg, va_list list)
{
    os_log_write(tag, msg, list);
}

void os_log_info(const char *tag, const char *msg, va_list list)
{
    os_log_write(tag, msg, list);
}

void os_log_warn(const char *tag, const char *msg, va_list list)
{
    os_log_write(tag, msg, list);
}

void os_log_error(const char *tag, const char *msg, va_list list)
{
    os_log_write(tag, msg, list);
}

void os_log_fatal(const char *tag, const char *msg, va_list list)
{
    os_log_write(tag, msg, list);
}

/* ---- 自测 -------------------------------------------------------------------------------------------------------- */

int os_layer_selftest(RoTestReport *report)
{
    void *ptr = NULL;
    int rc = os_malloc(&ptr, 4096, 100);

    ro_check(report, "os-malloc-aligned",
             rc == 0 && ptr != NULL && (((uintptr_t)ptr & 0xFFF) == 0),
             "os_malloc did not return a 4096-byte aligned block");
    os_free(ptr);
    return 0;
}
