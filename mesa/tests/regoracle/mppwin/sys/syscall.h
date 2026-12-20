// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <sys/syscall.h> 同名的替身头：mpp_impl.c 取线程号用它。
 * 替身的 syscall 不解释调用号，返回 -1、errno 置 ENOSYS；
 * 调用号按 x86-64 Linux 给出，只用于编译。 */

#define SYS_gettid 186
#define SYS_memfd_create 319

long syscall(long number, ...);
