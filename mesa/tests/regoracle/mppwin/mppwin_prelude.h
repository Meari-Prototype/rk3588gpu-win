// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 强制包含头：MPP 的源文件在第一个 #include 之前先看到这里补的 POSIX 声明。
 * 本文件与 mppwin\ 下其余替身头只有声明、类型与常量，实现在 mppwin.c；
 * MPP 的源文件因此原样编译，不打补丁。
 * 次序：先系统头，再替身头；替身头之间互不依赖。
 *
 * 实现替身的文件（mppwin.c、os_layer.c）不经强制包含，它们包含本文件即可得到同一组类型。 */

/* UCRT 默认把 open、read、close、write、access、lseek、unlink 声明成 _open 一类的别名
 * （corecrt.h 的 _CRT_DECLARE_NONSTDC_NAMES）。替身要用这些名字做真函数，并且
 * /proc 的读法要经过替身，所以在任何系统头之前关掉别名。 */
#ifndef _CRT_DECLARE_NONSTDC_NAMES
#define _CRT_DECLARE_NONSTDC_NAMES 0
#endif

#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include <io.h>
#include <process.h>

#include <linux/types.h>
#include <unistd.h>
#include <pthread.h>
#include <semaphore.h>
#include <poll.h>
#include <dirent.h>
#include <syslog.h>
#include <endian.h>
#include <asm/ioctl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/timerfd.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <linux/memfd.h>
#include <linux/dma-buf.h>
#include <linux/drm.h>

/* mpp_common.h 的 _WIN32 分支把 access 指到 _access，并自己定义 off_t、R_OK 等；
 * 这里只声明同名的真函数，不定义同名宏，免得与它冲突。
 * fcntl 在 Windows 上没有对应的函数，mpp_common.h 的 mpp_dup 直接调用它。 */
int fcntl(int fd, int cmd, ...);

/* 定义了 F_DUPFD_CLOEXEC 以后，mpp_dup 只用到 fcntl 一个声明。
 * 取 Linux 上的命令号，替身按命令号区分复制类与其余命令。 */
#ifndef F_DUPFD_CLOEXEC
#define F_DUPFD_CLOEXEC 1030
#endif

/* mpp_impl.c 用这个时钟取粗粒度时间；Linux 上它的值是 5。 */
#ifndef CLOCK_REALTIME_COARSE
#define CLOCK_REALTIME_COARSE 5
#endif

/* Linux 上这两个函数在 <sched.h> 与 <time.h> 里，MPP 只包含 <unistd.h>；放在这里。 */
int sched_yield(void);
struct tm *localtime_r(const time_t *timep, struct tm *result);

/* Linux 上 alloca 在 <alloca.h>。改用编译器的内建版本：不依赖运行库，
 * 关掉 UCRT 的非标准名以后也不会与其中的声明冲突。 */
#ifndef alloca
#define alloca(size) __builtin_alloca(size)
#endif

/* MSVC 的内建函数声明。MPP 的 HEVC 编码器把 CLZ32 定义为 _BitScanReverse
 * （mpp/codec/enc/h265/h265e_enctropy.c），clang-cl 只在这个头里声明它。
 * 这个编码器不在本程序的编译清单里，这一行替它留着。 */
#include <intrin.h>

