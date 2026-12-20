// pgcoh.h：诊断开关 CohFlushOnMap 的选页判定——UPDATE_PAGE_TABLE 记录里哪些页表项指向的页要在写表之前做 CPU 缓存清理。
// 文档：KMD-MEM-PT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 resvlink.h：不引用 ntddk.h 与 render.h，内核（paging.c 的 RkgPgExecUpdate）与主机单测（test/hosttest_core.c）
// 编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。DXGK_PTE 是内核头里的类型，调用方把每一项的 Valid 与记录的
// 层级、REPEAT 位拆成整数传进来。
//
// 入选的只有叶级（Level 0）、有效、非 REPEAT 的项：叶级有效项指向 GPU 将要访问的数据页；上级表项指向页表页，页表页的
// 缓存维护在写表之后另做；REPEAT 记录是 VidMm 用同一项填满一段（指向哑页），不是新映射的数据页；无效项不指向页。
#pragma once

#include "rk3588gpu_wddm.h"

// 返回 1 = 该项指向的页要清理。Level：记录的层级（叶 = 0）；Valid：该项的 DXGK_PTE.Valid；Repeat：记录带 Flags.Repeat。
static __inline uint32_t
RkgPgCohFlushPick (uint32_t Level, uint32_t Valid, uint32_t Repeat)
{
  return (Level == 0u && Valid != 0u && Repeat == 0u) ? 1u : 0u;
}
