// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <sys/eventfd.h> 同名的替身头：mpp_eventfd.c 用它取事件计数。
 * 实现在 mppwin.c：eventfd 返回失败，errno 置 ENOSYS。 */

#define EFD_SEMAPHORE 1
#define EFD_CLOEXEC 0x80000
#define EFD_NONBLOCK 0x800

int eventfd(unsigned int initval, int flags);
