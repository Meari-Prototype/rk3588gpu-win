/* sched.h：POSIX 调度头文件的替身（gpu-win，Windows；只提供声明）。
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK
 * 只给 src/vulkan/runtime/vk_drm_syncobj.c 用：sched_yield()。
 * 没有实现；vk_drm_syncobj.c 在 Windows 不编，本头没有引用点。
 */
#ifndef W1_SCHED_H
#define W1_SCHED_H

#ifdef __cplusplus
extern "C" {
#endif

int sched_yield(void);

#ifdef __cplusplus
}
#endif

#endif /* W1_SCHED_H */
