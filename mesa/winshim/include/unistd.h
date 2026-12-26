/* unistd.h：POSIX 系统调用头文件的替身（gpu-win，Windows；只提供声明）。
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK
 * 谁要：src/panfrost/lib/kmod/pan_kmod.h、src/util/libsync.h、PanVK 的 panvk_vX_descriptor_set*.c、wsi_common_drm.c。
 * 内容：UCRT 的 <io.h>（close/read/write/lseek 等 POSIX 旧名）、<process.h>（getpid），加 getpagesize() 的声明
 * （没有实现；Windows 构建里没有引用点）。getpagesize 带 WINSHIM_DECL_ONLY（deprecated）：Windows 构建里
 * 一旦有代码调用它，编译期就告警。
 */
#ifndef W1_UNISTD_H
#define W1_UNISTD_H

#include <io.h>
#include <process.h>
#include <stdlib.h>

#ifndef R_OK
#define F_OK 0
#define W_OK 2
#define R_OK 4
#endif

/* 只有声明、没有实现的函数带这个标记：Windows 构建里一旦有代码真的调用它，编译期就告警（clang-cl 的
 * -Wdeprecated-declarations、MSVC 的 C4996），不等到链接才报缺符号。 */
#ifndef WINSHIM_DECL_ONLY
#define WINSHIM_DECL_ONLY __declspec(deprecated("winshim: declaration only, no implementation"))
#endif

#ifdef __cplusplus
extern "C" {
#endif

WINSHIM_DECL_ONLY int getpagesize(void);

#ifdef __cplusplus
}
#endif

#endif /* W1_UNISTD_H */
