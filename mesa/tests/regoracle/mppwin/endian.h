// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <endian.h> 同名的替身头：mpp_meta.c 与 kmpp_meta.c 把元数据的键按大端存。
 * 目标只有小端 x86-64，所以大端方向的转换就是字节交换；clang 的 __builtin_bswap*
 * 在常量上也求值，不需要运行库。 */

#include <stdint.h>

#define htobe16(x) ((uint16_t)__builtin_bswap16((uint16_t)(x)))
#define htobe32(x) ((uint32_t)__builtin_bswap32((uint32_t)(x)))
#define htobe64(x) ((uint64_t)__builtin_bswap64((uint64_t)(x)))
#define be16toh(x) htobe16(x)
#define be32toh(x) htobe32(x)
#define be64toh(x) htobe64(x)
#define htole16(x) ((uint16_t)(x))
#define htole32(x) ((uint32_t)(x))
#define htole64(x) ((uint64_t)(x))
#define le16toh(x) ((uint16_t)(x))
#define le32toh(x) ((uint32_t)(x))
#define le64toh(x) ((uint64_t)(x))
