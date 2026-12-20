// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <poll.h> 同名的替身头：mpp_eventfd.c 用它等事件计数的可读。
 * 事件位的取值同 Linux；替身只按 POLLIN 判可读。 */

struct pollfd {
    int fd;
    short events;
    short revents;
};

#define POLLIN 0x0001
#define POLLPRI 0x0002
#define POLLOUT 0x0004
#define POLLERR 0x0008
#define POLLHUP 0x0010
#define POLLNVAL 0x0020

int poll(struct pollfd *fds, unsigned long count, int timeout);
