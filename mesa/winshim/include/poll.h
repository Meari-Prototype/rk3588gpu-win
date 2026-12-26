/* poll.h：POSIX 轮询头文件的替身（gpu-win，Windows；只提供声明）。
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK
 * 只给 src/util/libsync.h 的 sync_wait() 用（等 sync_file）。Windows 没有 sync_file：poll() 只做声明、
 * 没有实现（sync_file 的消费方 vk_drm_syncobj.c 在 Windows 不编，sync_wait 没有调用方，链接不缺符号）。
 * 已经包含了 winsock2.h（它自带 struct pollfd 与 POLL* 常量）时只补 poll() 的声明。
 * 不加 deprecated：src/util/libsync.h 的 static inline 函数体（sync_wait）引用 poll、clock_gettime，libsync.h 被
 * Gallium panfrost 的 pan_context.c 等包含，标了会让每个包含方告警。
 */
#ifndef W1_POLL_H
#define W1_POLL_H

#ifndef _WINSOCK2API_
struct pollfd {
   int   fd;
   short events;
   short revents;
};

#define POLLIN     0x0001
#define POLLPRI    0x0002
#define POLLOUT    0x0004
#define POLLERR    0x0008
#define POLLHUP    0x0010
#define POLLNVAL   0x0020
#endif

typedef unsigned long nfds_t;

/* libsync.h 的 sync_wait() 在 poll() 前后用 clock_gettime(CLOCK_MONOTONIC) 扣剩余时间；UCRT 没有 clock_gettime。
 * 只做声明，没有实现。只在这条（不可达的）sync_file 路径上用到。 */
#include <time.h>
#ifndef CLOCK_MONOTONIC
#define CLOCK_REALTIME  0
#define CLOCK_MONOTONIC 1
#endif

#ifdef __cplusplus
extern "C" {
#endif

int poll(struct pollfd *fds, nfds_t nfds, int timeout);
int clock_gettime(int clk_id, struct timespec *tp);

#ifdef __cplusplus
}
#endif

#endif /* W1_POLL_H */
