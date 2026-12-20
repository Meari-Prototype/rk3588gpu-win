// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <linux/drm.h> 同名的替身头。mpp_allocator.c 包含它只为分配器一侧的
 * DRM 接口；DRM 分配器不在编译范围（缓冲由假分配器供），本头因此没有声明。 */
