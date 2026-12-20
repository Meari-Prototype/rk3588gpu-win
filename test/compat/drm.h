// test/compat/drm.h：主机自测 hosttest1.c 用的最小 drm.h 替身——只给 mesa panthor_drm.h 需要的整数类型、DRM_COMMAND_BASE 和
// DRM_IOWR/DRM_IOW/DRM_IOR，好让 MSVC 能包含同目录的 panthor_drm.h（Mesa 26.0.8 原样副本）。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 为什么要替身：mesa 26.0.8 的 include/drm-uapi/drm.h 用了 __volatile__，且依赖 drm_mode.h，MSVC 编不过。
// syncobj/gem_close 结构不在这里，hosttest1.c 里手抄对照。
// 本文件故意不定义 _DRM_H_：rk3588gpu_uapi.h 里 "#if defined(_DRM_H_)" 那段只在包含真 drm.h 的构建里核对。
//
// DRM_IOWR 编码：Linux _IOC(dir, type, nr, size) = dir << 30 | size << 16 | type << 8 | nr。这里去掉方向位（mesa 把这些码放进
// enum，MSVC 的 C enum 是 int，0xC0000000 起的值会截断）；低 30 位与 Linux 相同：hosttest1 用 "& 0xFF" 取请求号、
// ">> 16 & 0x3FFF" 取参数结构尺寸来核对。
#ifndef RKGPU_COMPAT_DRM_H
#define RKGPU_COMPAT_DRM_H

typedef unsigned char       __u8;
typedef signed char         __s8;
typedef unsigned short      __u16;
typedef short               __s16;
typedef unsigned int        __u32;
typedef int                 __s32;
typedef unsigned long long  __u64;
typedef long long           __s64;

#define DRM_IOCTL_BASE      'd'
#define DRM_COMMAND_BASE    0x40
#define DRM_COMPAT_IOC(nr, type)  ((int)(((sizeof(type) & 0x3FFFu) << 16) | ((unsigned)DRM_IOCTL_BASE << 8) | (unsigned)(nr)))
#define DRM_IOWR(nr, type)  DRM_COMPAT_IOC(nr, type)
#define DRM_IOW(nr, type)   DRM_COMPAT_IOC(nr, type)
#define DRM_IOR(nr, type)   DRM_COMPAT_IOC(nr, type)

#endif
