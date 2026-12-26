/* sys/mman.h：POSIX 内存映射头文件的替身（gpu-win，Windows；只提供常量与声明）。
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK
 * 谁要：src/util/os_mman.h（Windows 分支自带同值常量）、src/panfrost/genxml/decode.c、decode_common.c（pandecode）。
 * 常量与 Linux 同值（PROT_READ/WRITE 与 rk3588gpu_uapi.h 的 RKGPU_PROT_* 同值）。
 * mmap/munmap/mprotect 只做声明，没有实现：pandecode 的 mprotect 用 VirtualProtect，
 * kmod 的 os_mmap/os_munmap 路径在 Windows 上编译隔离。offset 用 64 位（UCRT 的 off_t 只有 32 位）。
 * 三个函数都带 WINSHIM_DECL_ONLY（deprecated）：Windows 构建里一旦有代码调用它们，编译期就告警。
 */
#ifndef W1_SYS_MMAN_H
#define W1_SYS_MMAN_H

#include <stddef.h>
#include <stdint.h>

#ifndef PROT_READ
#define PROT_NONE   0x0
#define PROT_READ   0x1
#define PROT_WRITE  0x2
#define PROT_EXEC   0x4
#endif

#ifndef MAP_SHARED
#define MAP_SHARED  0x01
#define MAP_PRIVATE 0x02
#define MAP_FIXED   0x10
#endif
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS 0x20
#define MAP_ANON    MAP_ANONYMOUS
#endif

#ifndef MAP_FAILED
#define MAP_FAILED  ((void *)-1)
#endif

/* 只有声明、没有实现的函数带这个标记：Windows 构建里一旦有代码真的调用它，编译期就告警（clang-cl 的
 * -Wdeprecated-declarations、MSVC 的 C4996），不等到链接才报缺符号。 */
#ifndef WINSHIM_DECL_ONLY
#define WINSHIM_DECL_ONLY __declspec(deprecated("winshim: declaration only, no implementation"))
#endif

#ifdef __cplusplus
extern "C" {
#endif

WINSHIM_DECL_ONLY void *mmap(void *addr, size_t length, int prot, int flags, int fd, int64_t offset);
WINSHIM_DECL_ONLY int munmap(void *addr, size_t length);
WINSHIM_DECL_ONLY int mprotect(void *addr, size_t length, int prot);

#ifdef __cplusplus
}
#endif

#endif /* W1_SYS_MMAN_H */
