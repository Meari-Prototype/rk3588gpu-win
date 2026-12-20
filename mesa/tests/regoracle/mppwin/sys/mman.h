// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <sys/mman.h> 同名的替身头：mmap 与 memfd_create 的声明与常量。
 * 实现在 mppwin.c：mmap、munmap、mprotect 返回失败（errno 置 ENOSYS），
 * memfd_create 返回失败（errno 置 ENOSYS）。保护位与映射标志取 Linux 的值。 */

#include <stddef.h>

#define PROT_NONE 0x0
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define PROT_EXEC 0x4

#define MAP_SHARED 0x01
#define MAP_PRIVATE 0x02
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_NORESERVE 0x4000

#define MAP_FAILED ((void *)-1)

void *mmap(void *addr, size_t length, int prot, int flags, int fd, long offset);
int munmap(void *addr, size_t length);
int mprotect(void *addr, size_t length, int prot);

/* glibc 把它声明在 <sys/mman.h>；MPP 的 mpp_ring.c 同时包含本头与 <linux/memfd.h>。 */
int memfd_create(const char *name, unsigned int flags);
