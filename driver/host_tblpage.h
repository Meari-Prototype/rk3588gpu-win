// host_tblpage.h：宿主窄头——GPU 页表的表页缓存（gem.c）给视频文件的三个取还页入口：RkgTablePageAlloc、
//   RkgTablePageFree 与 4 GiB 以下的 RkgTablePageAllocBelow4G。只包含 rk3588gpu.h，引擎上下文按标记前置声明；
//   render.h 在原处包含本头，它的其他用户照常看得到这三个原型。
// 文档：KMD-MEM-KBUF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu.h"

// Eng 是引擎上下文（render.h 的 RKG_ENGINE，即 GPU_DEVICE.Eng；这里只按标记前置声明，类型定义在那边）
struct _RKG_ENGINE;

// 表页缓存（WC、PA < 2^40、发出前清零）。也发 KMD 叶表：paging.c 的 CreateProcess 每进程 128 张 = 8 个 64 KiB 块；缓存无上限、按需要块
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgTablePageAlloc(_In_ struct _RKG_ENGINE *Eng, _Out_ PVOID *Cpu,
                                                        _Out_ PULONG64 Pa);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgTablePageFree(_In_ struct _RKG_ENGINE *Eng, _In_ PVOID Cpu, _In_ ULONG64 Pa);

// gem.c 表页缓存的 4 GiB 以下取页入口（VSI 的表页——PTA 页、目录与页表页——都必须在 4 GiB 以下：目录项与
//   PTA 项只存 32 位物理地址；影子同步与节点 2 的页表页走同一入口）。页的契约与 RkgTablePageAlloc 相同
//   （4 KiB、写合并映射、交出前已清零）。分配不到时写一行 E 并返回 STATUS_INSUFFICIENT_RESOURCES。
//   原型不带注解：gem.c 的定义没有 _Use_decl_annotations_，两边照原样一致。
NTSTATUS RkgTablePageAllocBelow4G(struct _RKG_ENGINE *Eng, PVOID *Cpu, ULONG64 *Pa);
