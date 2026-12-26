/* sys/ioctl.h：ioctl 头文件的替身（gpu-win，Windows；只提供声明）。
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK
 * 只给 src/util/libsync.h 用（sync_file 的 SYNC_IOC_MERGE / SYNC_IOC_FILE_INFO）。Windows 没有 sync_file：
 * ioctl() 只做声明、没有实现（libsync 的 sync_file 路径在 Windows 构建里不可达）。
 * 不加 deprecated：src/util/libsync.h 的 static inline 函数体（sync_merge、sync_file_info 等）引用 ioctl，libsync.h
 * 被 Gallium panfrost 的 pan_context.c 等包含，标了会让每个包含方告警。
 */
#ifndef W1_SYS_IOCTL_H
#define W1_SYS_IOCTL_H

#include <sys/ioccom.h>

#ifdef __cplusplus
extern "C" {
#endif

int ioctl(int fd, unsigned long request, ...);

#ifdef __cplusplus
}
#endif

#endif /* W1_SYS_IOCTL_H */
