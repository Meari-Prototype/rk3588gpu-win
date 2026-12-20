// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <sys/timerfd.h> 同名的替身头：mpp_time.c 的定时器线程用它。
 * 实现在 mppwin.c：三个函数都返回失败，errno 置 ENOSYS。 */

#include <time.h>

struct itimerspec {
    struct timespec it_interval;
    struct timespec it_value;
};

#define TFD_TIMER_ABSTIME (1 << 0)
#define TFD_TIMER_CANCEL_ON_SET (1 << 1)
#define TFD_CLOEXEC 0x80000
#define TFD_NONBLOCK 0x800

int timerfd_create(int clock_id, int flags);
int timerfd_settime(int fd, int flags, const struct itimerspec *new_value,
                    struct itimerspec *old_value);
int timerfd_gettime(int fd, struct itimerspec *curr_value);
