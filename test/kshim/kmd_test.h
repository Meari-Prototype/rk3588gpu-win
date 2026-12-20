// kmd_test.h：test_kmd_*.c 共用的检查函数、驱动日志的截获与适配器的建与拆（实现在 kmd_stub.c）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 测试程序的约定（与 test_kshim_self.c 相同，run-kshim.ps1 据此判定）：每项检查一行 "  ok   <说明>" 或
// "  FAIL <说明>: <条件>"，末行 "RESULT: PASS" 或 "RESULT: FAIL"，退出码 0 / 1。查出生产代码已知缺陷的用例缺省不运行，
// 打一行 "SKIP <用例>: known driver defect <简述>"；带 --known-defects 时运行。
//
// 驱动日志：驱动的每一行日志经 GpuLogWrite 先交给 DbgPrintEx，kmd_stub.c 的 DbgPrintEx 把它记进一个环（最近
// KMD_LOG_LINES 行），测试按行查找。检查失败时把本用例开始以来的最后若干行日志一并打出，便于看清驱动当时的判断。
#pragma once

#include "kshim.h"
#include "render.h"
#include "wddmif.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KMD_LOG_LINES 8192u     // 环里保留的日志行数
#define KMD_LOG_WIDTH 480u      // 每行保留的字符数（驱动一行不超过 GPU_LOG_LINE_MAX，超出的截断）

extern BOOLEAN g_KmdKnownDefects;   // 命令行带 --known-defects

// 解析命令行（只认 --known-defects），关闭标准输出的缓冲。参数不认识时回 FALSE，调用者以 2 退出。
BOOLEAN KmdInit(int Argc, char **Argv);
// 一项检查：Cond 为真记 ok，否则记 FAIL 并打出本用例开始以来的最后几行驱动日志。Fmt 写对象、字段与取值。
VOID KmdCheck(BOOLEAN Cond, const char *Expr, const char *Fmt, ...);
#define KCHECK(c, ...) KmdCheck((BOOLEAN)!!(c), #c, __VA_ARGS__)
// 打一行 SKIP（已知的生产代码缺陷，缺省不运行）。
VOID KmdSkipKnown(const char *Case, const char *What);
// 打 "<程序>: <n> ok, <m> FAIL" 与 RESULT 行，回退出码。
int KmdFinish(const char *Prog);

// 用例开始：kshim_case_begin 并记下日志的起点（检查失败时从这里打日志）。用例结束：kshim_case_end。
VOID KmdCaseBegin(const char *Name);
VOID KmdCaseEnd(VOID);

// 日志：当前已记的行数（单调增加，作查找的起点）；From 起第一条含 Needle 的行，没有时回 NULL；含 Needle 的行数。
ULONG KmdLogMark(VOID);
const char *KmdLogFind(ULONG From, const char *Needle);
ULONG KmdLogCount(ULONG From, const char *Needle);
// From 起第一条含 Needle 的行号（找不到回 KMD_LOG_NOT_FOUND）。行号单调增加，比较两行的先后用它。
#define KMD_LOG_NOT_FOUND 0xFFFFFFFFu
ULONG KmdLogLine(ULONG From, const char *Needle);
// 打出 From 起的日志，最多 Max 行（从最后往前数），每行前缀 "  log "。
VOID KmdLogDump(ULONG From, ULONG Max);

// 写穿的观察（kmd_stub.c）：log.c 的同步落盘每次都会试开写穿文件（ZwCreateFile 桩），异步落盘只置位事件、不试开。
// KmdLogWatch 记下要盯的锁并从这里重新计数；KmdLogCreates 是之后的试开次数，KmdLogCreatesHeld 是其中发生在
// 当前线程持有那把锁时的次数。驱动加载时 Parameters\LiveLog 为 1 才有试开（缺省 0），用例自己摆这个值并调 GpuLogInit。
VOID KmdLogWatch(const VOID *Lock);
ULONG KmdLogCreates(VOID);
ULONG KmdLogCreatesHeld(VOID);

// 适配器：经 RkgDxgkAddDevice 建（PDO 是清零的 DEVICE_OBJECT，驱动只把它交给 IoAllocateWorkItem 一类调用），
// 经 RkgDxgkRemoveDevice 拆。AddDevice 不碰硬件、不读注册表；StartDevice 的硬件启动不在主机上运行，各测试只照
// StartDevice 的写法初始化被测子系统用到的那几项。
PGPU_DEVICE KmdDevAdd(VOID);
VOID KmdDevRemove(PGPU_DEVICE Dev);

// 内存注册表（kmd_stub.c）：驱动经 IoOpenDriverRegistryKey 打开的两个键，缺省都"打不开"（驱动按值不存在取缺省），
// 每个用例开始时清空。KeyType 取 0（参数键 DriverRegKeyParameters）或 1（持久状态键 DriverRegKeyPersistentState）。
// 键的位置由驱动对象给出，用例先调 GpuLogInit 交出驱动对象（主机上没有真实的键，kmd_stub.c 按类型给句柄）。
#define KMD_REG_PARAMETERS  0u
#define KMD_REG_PERSISTENT  1u
VOID KmdRegEnable(BOOLEAN Enable);                     // TRUE：两个键都能打开
VOID KmdRegClear(VOID);
VOID KmdRegSetDword(ULONG KeyType, PCWSTR Name, ULONG Value);
BOOLEAN KmdRegGetDword(ULONG KeyType, PCWSTR Name, PULONG Value);   // 没有这个值或不是 REG_DWORD 时回 FALSE
BOOLEAN KmdRegHasValue(ULONG KeyType, PCWSTR Name);    // 不论类型
ULONG KmdRegWrites(ULONG KeyType);                     // ZwSetValueKey 成功的次数
ULONG KmdRegValueCount(ULONG KeyType);
// 设备硬件键的易失子键（IoOpenDeviceRegistryKey → ZwCreateKey）：缺省关闭（打开失败）。打开后子键是空的一份假存储，
// ZwSetValueKey/ZwQueryValueKey 读写它；KmdDevRegValue 直接读子键里某个值的字节数（0 = 没有/缓冲区不够）。
VOID KmdDevRegEnable(BOOLEAN Enable);
ULONG KmdDevRegValue(PCWSTR Name, PVOID Buf, ULONG Cap);
BOOLEAN KmdDevRegSetValue(PCWSTR Name, ULONG Type, const VOID *Data, ULONG Bytes);

// 系统回调表里中断上报的三项（StartDevice 存回调表时才有）：DxgkCbSynchronizeExecution 在 DIRQL 上调例程，
// DxgkCbNotifyInterrupt 按次序记下（最多 KMD_NOTIFY_MAX 条，计数照加），DxgkCbQueueDpc 只计数（DPC 由测试自己调）。
// 同时填 Dev->DxgkDeviceHandle 与 Iface.DeviceHandle。计数在每次安装时清零。多平面通知（类型
// CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2）的逐层表连同记录一起拷下（最多 KMD_NOTIFY_PLANES 层），记录里的指针指向拷贝。
#define KMD_NOTIFY_MAX 256u
#define KMD_NOTIFY_PLANES 3u
VOID KmdIfaceInstall(PGPU_DEVICE Dev);
ULONG KmdNotifyCount(VOID);
const DXGKARGCB_NOTIFY_INTERRUPT_DATA *KmdNotifyAt(ULONG Index);   // 越界回 NULL
ULONG KmdDpcQueued(VOID);

#ifdef __cplusplus
}
#endif
