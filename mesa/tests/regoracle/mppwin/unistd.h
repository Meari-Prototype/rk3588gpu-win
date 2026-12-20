// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <unistd.h> 同名的替身头：文件、进程与时钟接口的声明、打开方式与 access 常量。
 * 实现在 mppwin.c：/proc/device-tree/compatible 读成 rockchip,rk3588，/proc、/sys、/dev
 * 下的其余路径返回失败，其余路径交给 C 运行库。 */

#include <stddef.h>
#include <stdint.h>
#include <io.h>

/* Windows 的头里没有 ssize_t 与 pid_t；与 mppwin.c 里的定义必须一致，只在这里定义。 */
#ifndef MPPWIN_SSIZE_T_DEFINED
#define MPPWIN_SSIZE_T_DEFINED
typedef intptr_t ssize_t;
#endif
#ifndef MPPWIN_PID_T_DEFINED
#define MPPWIN_PID_T_DEFINED
typedef int pid_t;
#endif

/* 打开方式：前三个与 CRT 的 _O_RDONLY、_O_WRONLY、_O_RDWR 同值，替身把这三个原样交给 _open；
 * 其余按 Linux 的取值，只用于编译，替身遇到时返回失败。 */
#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_RDWR 0x0002
#define O_ACCMODE 0x0003
#define O_CREAT 0x0040
#define O_EXCL 0x0080
#define O_TRUNC 0x0200
#define O_APPEND 0x0400
#define O_NONBLOCK 0x0800
#define O_CLOEXEC 0x80000

#ifndef F_OK
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
#endif

#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
#ifndef SEEK_DATA
#define SEEK_DATA 3
#define SEEK_HOLE 4
#endif

/* sysconf 的两个名字；取 Linux 上的值，替身按名字作答。 */
#define _SC_PAGESIZE 30
#define _SC_NPROCESSORS_ONLN 84

int open(const char *path, int flags, ...);
int close(int fd);
ssize_t read(int fd, void *buffer, size_t count);
ssize_t write(int fd, const void *buffer, size_t count);
int access(const char *path, int mode);
long lseek(int fd, long offset, int whence);
int ftruncate(int fd, long length);
int unlink(const char *path);
int usleep(unsigned int microseconds);
unsigned int sleep(unsigned int seconds);
long sysconf(int name);
pid_t getpid(void);
