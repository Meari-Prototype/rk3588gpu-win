// rk_seg.h：显存段号与段内地址口径——光圈段号 RKG_SEG_APERTURE、段内地址口径 RKG_SEG_FORM_*、4 KiB 页大小
//   RKG_PAGE_SIZE 与段集合位图的判定 RkgSegSetHasSeg。驱动向系统只报光圈一段；分配（alloc.c）、查询（qai.c）、
//   分页（paging.c）、DDI（ddi.c）与显示的扫描都按这里的段号取值。rk3588gpu.h 与 vopmmu.h 包含本头；本头只依赖
//   定宽整数，可进主机单测。段的设计见 docs/kmd/memory/scanout-segment/design.md 与 docs/kmd/memory/system-segment/。
// 文档：KMD-MEM-SCAN、KMD-MEM-SYS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <stddef.h>

// ---- 定宽整数：与 rk3588gpu_wddm.h 同款（用户态用 <stdint.h>；内核态 km/crt 里没有 stdint.h，用编译器内建类型） --------
// 本头不包含 rk3588gpu.h、ntddk.h、d3dkmddi.h：主机自测与内核都能直接包含。
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(RKGPU_HAVE_STDINT_TYPES)
#    define RKGPU_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// 光圈段号：退役连续块（第 2 段）之后，驱动只向系统报这一段。
#define RKG_SEG_APERTURE  1u
// 段内地址口径（0xE03 AddrForm）：0 = 无口径/换算拒绝，1 = 段内绝对地址（含段基址），2 = 段内偏移。
#define RKG_SEG_FORM_NONE    0u
#define RKG_SEG_FORM_BASE    1u
#define RKG_SEG_FORM_OFFSET  2u
// 4 KiB 页大小（页表项换算与栅栏映射用）。
#define RKG_PAGE_SIZE  0x1000ull

// 段集合位图里是否含指定段号（位号 = 段号 − 1）。段号为 0 或 ≥ 32 返回 0。
static __inline uint32_t
RkgSegSetHasSeg (uint32_t SegSet, uint32_t SegmentId)
{
  if (SegmentId == 0u || SegmentId >= 32u) {
    return 0u;
  }
  return (((SegSet >> (SegmentId - 1u)) & 1u) != 0u) ? 1u : 0u;
}
