// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <linux/memfd.h> 同名的替身头：memfd_create 的标志位。
 * mpp_ring.c 用 MFD_CLOEXEC 建环形缓冲的内存文件；替身的 memfd_create 返回失败。 */

#define MFD_CLOEXEC 0x0001U
#define MFD_ALLOW_SEALING 0x0002U
#define MFD_HUGETLB 0x0004U
#define MFD_HUGE_SHIFT 26
#define MFD_HUGE_MASK 0x3f
