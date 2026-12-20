/* sys/ioccom.h：BSD 请求号编码头文件的替身（gpu-win，Windows）。
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK
 * Mesa 的 include/drm-uapi/drm.h 在非 Linux 分支 #include <sys/ioccom.h> 取 _IO/_IOR/_IOW/_IOWR（BSD 的请求号编码），
 * drm_fourcc.h、panthor_drm.h、dma-buf.h、util/libsync.h 都经它拿到请求号。编码按 BSD 的布局（本文件自写，不抄 BSD 源码）：
 *   bit 31..29 方向（IN 0x80000000 / OUT 0x40000000 / VOID 0x20000000），bit 28..16 参数长度（13 位），
 *   bit 15..8 组（DRM 是 'd'），bit 7..0 编号。
 * 本头只提供请求号编码供编译期使用：DRM ioctl 路径在 Windows 已全部编译隔离，编码的反解（组、编号、长度）没有实现方。
 */
#ifndef W1_SYS_IOCCOM_H
#define W1_SYS_IOCCOM_H

#define IOCPARM_SHIFT   13
#define IOCPARM_MASK    ((1u << IOCPARM_SHIFT) - 1)
#define IOCPARM_MAX     (1u << IOCPARM_SHIFT)
#define IOCPARM_LEN(x)  (((unsigned long)(x) >> 16) & IOCPARM_MASK)
#define IOCBASECMD(x)   ((unsigned long)(x) & ~((unsigned long)IOCPARM_MASK << 16))
#define IOCGROUP(x)     (((unsigned long)(x) >> 8) & 0xffu)
#define IOCNUM(x)       ((unsigned long)(x) & 0xffu)

#define IOC_VOID        0x20000000ul
#define IOC_OUT         0x40000000ul
#define IOC_IN          0x80000000ul
#define IOC_INOUT       (IOC_IN | IOC_OUT)
#define IOC_DIRMASK     (IOC_VOID | IOC_OUT | IOC_IN)

#define _IOC(inout, group, num, len) \
   ((unsigned long)((inout) | (((unsigned long)(len) & IOCPARM_MASK) << 16) | \
                    ((unsigned long)(group) << 8) | (unsigned long)(num)))
#define _IO(g, n)        _IOC(IOC_VOID, (g), (n), 0)
#define _IOWINT(g, n)    _IOC(IOC_VOID, (g), (n), sizeof(int))
#define _IOR(g, n, t)    _IOC(IOC_OUT, (g), (n), sizeof(t))
#define _IOW(g, n, t)    _IOC(IOC_IN, (g), (n), sizeof(t))
#define _IOWR(g, n, t)   _IOC(IOC_INOUT, (g), (n), sizeof(t))

#endif /* W1_SYS_IOCCOM_H */
