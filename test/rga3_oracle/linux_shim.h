// linux_shim.h：让运行时抽取的 Linux 厂商内核代码在主机 MSVC 下编译的最小垫片——内核整数类型、几个通用宏、
//   日志与计时的空实现。只给三份参照包装源文件（ref_rga3.c、ref_iep2.c、ref_iommu.c）用，主程序不包含。
//   约束：
//   - 宏的取值与 Linux 相同，但 Windows 的 unsigned long 是 32 位（Linux arm64 是 64 位）：BIT()、GENMASK() 按 32 位
//     的 unsigned long 求值，参照代码只用到 bit31 以内的位，结果相同；rga_win_info_t 的地址字段是 unsigned long，
//     对照台给的 IOVA 都在 4 GiB 以下，截断不改变取值。
//   - 寄存器写一律记进 ref_api.h 的日志，不访问任何硬件。
//   - 参照代码各自的寄存器读写函数、作业与设备结构按它们实际用到的字段在各包装源文件里另给，不放在本文件。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ref_api.h"

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;
typedef uint64_t dma_addr_t;    // arm64 内核按 64 位
typedef uint64_t phys_addr_t;
typedef int64_t  ktime_t;

// include/linux/bits.h、include/linux/align.h、include/linux/kernel.h 的同名宏（按 32 位 unsigned long 写）
#define BITS_PER_LONG          32
#define BIT(nr)                (1UL << (nr))
#define BIT_ULL(nr)            (1ULL << (nr))
#define GENMASK(h, l)          (((~0UL) - (1UL << (l)) + 1) & (~0UL >> (BITS_PER_LONG - 1 - (h))))
#define GENMASK_ULL(h, l)      (((~0ULL) - (1ULL << (l)) + 1) & (~0ULL >> (64 - 1 - (h))))
#define ALIGN(x, a)            (((x) + ((a) - 1)) & ~((a) - 1))
#define ALIGN_DOWN(x, a)       ((x) & ~((a) - 1))
#define ARRAY_SIZE(arr)        (sizeof(arr) / sizeof((arr)[0]))
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define likely(x)              (x)
#define unlikely(x)            (x)
#define SZ_4K                  0x1000

// 日志与计时：对照台只看寄存器写，日志与耗时统计一律不做
#define ktime_get()            ((ktime_t)0)
#define ktime_us_delta(a, b)   ((s64)0)
