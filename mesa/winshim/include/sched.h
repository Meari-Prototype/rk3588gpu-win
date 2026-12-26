/* sched.h：POSIX 调度头文件的替身（gpu-win，Windows；只提供声明）。
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK
 * 只给 src/vulkan/runtime/vk_drm_syncobj.c 用：sched_yield()。
 * 没有实现；vk_drm_syncobj.c 在 Windows 不编，本头没有引用点。
 * sched_yield 带 WINSHIM_DECL_ONLY（deprecated）：Windows 构建里一旦有代码调用它，编译期就告警。
 */
#ifndef W1_SCHED_H
#define W1_SCHED_H

/* 只有声明、没有实现的函数带这个标记：Windows 构建里一旦有代码真的调用它，编译期就告警（clang-cl 的
 * -Wdeprecated-declarations、MSVC 的 C4996），不等到链接才报缺符号。 */
#ifndef WINSHIM_DECL_ONLY
#define WINSHIM_DECL_ONLY __declspec(deprecated("winshim: declaration only, no implementation"))
#endif

#ifdef __cplusplus
extern "C" {
#endif

WINSHIM_DECL_ONLY int sched_yield(void);

#ifdef __cplusplus
}
#endif

#endif /* W1_SCHED_H */
