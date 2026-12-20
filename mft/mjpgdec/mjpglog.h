/*
 * mjpgdec 日志模块的对外接口。规则的完整说明在模块文档的日志一节 [VID-ENC-MJMFT]。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 行格式：mjpgdec[<进程号>:<线程号>] <入口>: <内容>。内容用英文，原因：经 ssh 取回的中文
 * 会成为乱码。本模块不返回错误：日志写入失败不改变调用方的返回值，调用方只管调用。
 *
 * 三种行：
 * - MjlLine 关键行，写完立即写盘。整机蓝屏时系统缓存中尚未写回的行会丢失，因此关键行不等缓存。
 * - MjlKey 关键行，同一"入口 + 原因"只写第一行，其后只计数，汇总时列出次数。用在拒绝与丢帧：
 *   每种原因保留一行原文与总次数，日志不会被同一原因的重复行占满。
 * - MjlVerbose 详细行，详细开关打开时写出，关闭时整行丢弃。详细行不写盘。
 *
 * 目录 C:\rock5t\tmp 不存在时不创建目录：关键行改写 OutputDebugStringA，详细行丢弃。
 */
#ifndef MJPGLOG_H
#define MJPGLOG_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 汇总行里的计数项。帧数、解码数与丢弃数由解码流程维护，格式变化与设备更换各计一项。 */
typedef enum MjlCounter {
    MJL_COUNT_FRAMES_IN = 0,
    MJL_COUNT_DECODED,
    MJL_COUNT_DROPPED,
    MJL_COUNT_FORMAT_CHANGES,
    MJL_COUNT_DEVICE_CHANGES,
    MJL_COUNT_MAX
} MjlCounter;

/* 写一行关键行。site 是调用点的入口名，例如 "ProcessMessage"；fmt 与后面的参数给出内容，
 * 写成 mjpgdec[<进程号>:<线程号>] <site>: <内容>。 */
void MjlLine(const char *site, const char *fmt, ...);

/* 写一行拒绝或丢帧的原因。site 与 reason 是计数的键，reason 另写在行尾
 * （" (reason: <reason>)"）。同一 site 与同一 reason 只在第一次调用时写整行，其后只计数。
 * 登记表 256 项；表满或登记失败时这一行仍然写出，只是不计入汇总。 */
void MjlKey(const char *site, const char *reason, const char *fmt, ...);

/* 写一行详细行。详细开关见 MjlVerboseEnabled。 */
void MjlVerbose(const char *site, const char *fmt, ...);

/* 详细开关的当前值：环境变量 RK_MJPGDEC_VERBOSE 为 "1"，或
 * C:\rock5t\tmp\rk_mjpgdec_verbose.txt 存在。进程内只判定一次。 */
int MjlVerboseEnabled(void);

/* 计数加 n，不写行。用于汇总行里的帧数、解码数等。 */
void MjlCount(MjlCounter which, unsigned int n);

/* 写一行汇总：summary frames_in=<n> decoded=<n> dropped=<n> format_changes=<n>
 * device_changes=<n>，随后逐个列出计数大于 1 的键（<site> <reason> x<次数>）。同一个进程
 * 只写一次，第二次调用直接返回。 */
void MjlSummary(void);

/* 进程卸载 DLL 时写汇总并关闭日志文件。只在日志模块已经初始化（写过任何一行）时动作：
 * DllMain 持有加载器锁，在这里打开文件可能死锁，所以本函数不打开文件、也不创建目录。 */
void MjlOnUnload(void);

/* 以下四个供单测使用（mjpgtest_log.h）。
 * MjlSetSink 把全部行改写到内存缓冲，传 NULL 恢复文件与 OutputDebugStringA。
 * MjlSetLimitForTest 改大小上限，单位字节，传 0 恢复缺省（详细开关打开时 16 MiB，否则 1 MiB）。
 * MjlResetForTest 清空登记表与计数、清零大小计数与汇总标记，便于各用例互不影响；不改 sink
 * 与大小上限，用例按自己的次序设置。 */
typedef void (*MjlSinkFn)(void *context, const char *line);
void MjlSetSink(MjlSinkFn sink, void *context);
void MjlSetLimitForTest(size_t bytes);
void MjlResetForTest(void);

#ifdef __cplusplus
}
#endif

#endif /* MJPGLOG_H */
