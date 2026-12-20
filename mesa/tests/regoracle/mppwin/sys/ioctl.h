// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <sys/ioctl.h> 同名的替身头：ioctl 的声明，另把请求号编码宏一并带上
 * （Linux 的该头也包含 <asm/ioctl.h>）。实现在 mppwin.c：返回失败，errno 置 ENOSYS，
 * 每个调用点第一次调用时向标准错误写一行原因。 */

#include <asm/ioctl.h>

int ioctl(int fd, unsigned long request, ...);
