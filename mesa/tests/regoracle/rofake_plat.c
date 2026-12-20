/* 假平台、运行时、假分配器与桩：让 MPP 的解码栈在电脑上认为跑在 RK3588 上。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-ORCL
 *
 * 本文件替换 MPP 的 osal/mpp_platform.c 与 osal/mpp_runtime.c，并顶替它的四个
 * 设备分配器（osal/allocator/allocator_*.c 不编）。平台取值与分配器的选取见
 * platform.md，取舍表见 design.md。
 *
 * 芯片识别不在这里：替身的 open 让 MPP 自己的 mpp_soc.c 读到 rockchip,rk3588，
 * 芯片表与 HAL 列表因此保持 MPP 的版本。硬件号只有开发板实测的两个客户端，
 * 其余客户端返回 0 并写一行带客户端号的原因，同一客户端只写第一次。
 *
 * 设备接口写成弱符号桩：设备替身接管时以强符号定义同名函数，本文件不必再改。
 * 视频后处理的入口是强符号的失败桩，其源文件不进清单。编码栈（H.264、HEVC 与
 * JPEG 的编码器，码率控制，VEPU580 的两种编码 HAL 与 VEPU2 的 JPEG 编码 HAL）编进
 * 本程序，编码入口由它提供；只有 kmpp 的编码路径选取仍是桩。
 *
 * 每个拒绝在第一次出现时向标准错误写一行原因（对象、调用与取值），之后只返回
 * 失败：本程序以无线程模式驱动 MPP，这些计数不做原子操作。 */

/* MPP 的头会引入替身的 <unistd.h>；与强制包含头一样先关掉 UCRT 的非标准名
 * 别名（read → _read 一类），替身声明的 read 才不会与它冲突。 */
#define _CRT_DECLARE_NONSTDC_NAMES 0

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>

/* 假环形缓冲用 Windows 的页面文件节区做两次映射；不带 winsock，避免与替身的
 * <sys/time.h> 争 struct timeval。 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "mpp_log.h"
#include "mpp_allocator_api.h"
#include "mpp_device.h"
#include "mpp_enc.h"
#include "mpp_hal.h"
#include "mpp_platform.h"
#include "mpp_service.h"
#include "mpp_ring.h"
#include "mpp_runtime.h"
#include "mpp_dec_vproc.h"
#include "mpp_sys.h"
#include "rk_mpi.h"

/* 编码 HAL 的接口表。mpp_hal.h 经 hal_dec_task.h、mpp_enc_hal.h 经 hal_enc_task.h
 * 各自定义一份成员相同的 struct MppSyntax_t 与 MppSyntax；两份头同处一个翻译单元
 * 时结构标签重定义（MPP 自己的文件从不同时包含这两份头）。本文件两样都要，于是
 * 包含后一份之前把它的两个名字改为这里的专用名。两份的结构布局相同，改名不影响
 * 其中任何字段的用法。 */
#define MppSyntax_t MppSyntaxEnc_t
#define MppSyntax   MppSyntaxEnc
#include "mpp_enc_hal.h"
#undef MppSyntax
#undef MppSyntax_t

#include "regoracle.h"

/* 开发板实测的硬件号：VDPU381 的产品号 0x53813F05，AV1 单元的就绪读数
 * 0x98180001（见 platform.md 的依据）。 */
#define RO_HWID_VDPU38X 0x53813F05u
#define RO_HWID_AV1D    0x98180001u

/* mpp_hal.c 的内部接口，MPP 没有为它提供头文件；本程序按它的定义声明一次。
 * 编码一侧的同名接口在 mpp/hal/mpp_enc_hal.c。 */
const MppHalApi *mpp_dec_hal_api_get(MppCodingType coding, MppClientType type);
const MppEncHalApi *mpp_enc_hal_api_get(MppCodingType coding, MppClientType type);

/* 拒绝的原因：同一原因只写第一次。flag 由调用方给出，各原因互不干扰。 */
static void ro_note(int *flag, const char *fmt, ...)
{
    va_list args;

    if (*flag)
        return;
    *flag = 1;
    fputs("rofake_plat: ", stderr);
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}

/* ---- 平台 -------------------------------------------------------------------------------------------------------- */

static int g_ro_vcodec_reported;

/* 没有实测产品号的客户端：每个客户端各记一位，同一客户端只在第一次调用时写一行
 * 原因，行里带客户端号。自测按客户端数原因行数，因此行数也按客户端各记一个。 */
#define RO_HWID_CLIENTS 32

static rk_u32 g_ro_hwid_note_mask;
static int g_ro_hwid_note_lines[RO_HWID_CLIENTS];
static int g_ro_hwid_range_reported;

MppIoctlVersion mpp_get_ioctl_version(void)
{
    return IOCTL_MPP_SERVICE_V1;
}

MppKernelVersion mpp_get_kernel_version(void)
{
    /* 厂商内核 6.1：MPP 的 check_kernel_version 在 /proc/version 里读到 6.x 时
     * 也报这一档，本程序在电脑上没有 /proc/version。 */
    return KERNEL_6_1;
}

rk_u32 mpp_get_2d_hw_flag(void)
{
    /* 电脑上没有 /dev/iep：MPP 的 mpp_platform.c 在同样条件下也返回 0。 */
    return 0;
}

const MppServiceCmdCap *mpp_get_mpp_service_cmd_cap(void)
{
    /* 设备命令的能力表：MPP 从 /proc/mpp_service/support_cmd 与
     * MPP_CMD_QUERY_CMD_SUPPORT 问内核，电脑上没有这两样。这里给 mpp_plat_srv_init
     * 在查询不可用时写下的那组缺省值。send_cmd 因此不大于 MPP_CMD_SET_SESSION_FD，
     * VEPU580 的 HEVC HAL 把 tile_parall_en 定为 0；一个 tile 时这一位只选多 tile
     * 的双核链路径，写表不受影响（见 platform.md）。 */
    static const MppServiceCmdCap cap = {
        .support_cmd = 0,
        .query_cmd   = MPP_CMD_QUERY_BASE + 1,
        .init_cmd    = MPP_CMD_INIT_BASE + 1,
        .send_cmd    = MPP_CMD_SEND_BASE + 1,
        .poll_cmd    = MPP_CMD_POLL_BASE + 1,
        .ctrl_cmd    = MPP_CMD_CONTROL_BASE + 0,
    };

    return &cap;
}

rk_u32 mpp_get_vcodec_type(void)
{
    const MppSocInfo *info = mpp_get_soc_info();

    /* 取 MPP 自己芯片表里 RK3588 一行的掩码：能力位与 HAL 的芯片列表因此不会脱节。 */
    if (!info) {
        ro_note(&g_ro_vcodec_reported, "no soc info: the vcodec mask is unknown");
        return 0;
    }

    return info->vcodec_type;
}

rk_u32 mpp_get_client_hw_id(rk_s32 client_type)
{
    switch (client_type) {
    case VPU_CLIENT_RKVDEC:
        return RO_HWID_VDPU38X;
    case VPU_CLIENT_AV1DEC:
        return RO_HWID_AV1D;
    default:
        /* 其余单元的产品号没有实测：返回 0 并写一行原因，同一客户端只写第一次。
         * VDPU2 与 JPEG_DEC 的 HAL 不读产品号（VDPU121 与 rkjpegd 的 HAL 源码里
         * 没有这个调用），返回 0 不影响它们的选取与寄存器生成。 */
        if (client_type >= 0 && client_type < RO_HWID_CLIENTS) {
            rk_u32 bit = 1u << (unsigned int)client_type;

            if (!(g_ro_hwid_note_mask & bit)) {
                g_ro_hwid_note_mask |= bit;
                g_ro_hwid_note_lines[client_type]++;
                fprintf(stderr,
                        "rofake_plat: no hardware id for client %d: only rkvdec and av1dec are measured\n",
                        (int)client_type);
            }
        } else {
            ro_note(&g_ro_hwid_range_reported,
                    "no hardware id for client %d: the client number is outside 0..%d",
                    (int)client_type, RO_HWID_CLIENTS - 1);
        }
        return 0;
    }
}

/* 自测用：某个客户端已写的原因行数。 */
static int ro_hwid_note_count(rk_s32 client_type)
{
    if (client_type < 0 || client_type >= RO_HWID_CLIENTS)
        return 0;

    return g_ro_hwid_note_lines[client_type];
}

/* ---- 运行时 ------------------------------------------------------------------------------------------------------ */

static int g_ro_rt_ion_reported;
static int g_ro_rt_drm_reported;
static int g_ro_rt_other_reported;

rk_u32 mpp_rt_allcator_is_valid(MppBufferType type)
{
    switch (type & MPP_BUFFER_TYPE_MASK) {
    case MPP_BUFFER_TYPE_NORMAL:
        return 1;
    case MPP_BUFFER_TYPE_DMA_HEAP:
        /* 假分配器的实现借用这个类型：MPP 的 mpp_allocator.c 见它可用时把
         * ION 与 DRM 两种请求都交给它。 */
        return 1;
    case MPP_BUFFER_TYPE_ION:
        ro_note(&g_ro_rt_ion_reported, "allocator ion is not available: no /dev/ion on this host");
        return 0;
    case MPP_BUFFER_TYPE_DRM:
        ro_note(&g_ro_rt_drm_reported, "allocator drm is not available: no /dev/dri on this host");
        return 0;
    default:
        ro_note(&g_ro_rt_other_reported, "allocator type %d is not available on this host",
                (int)(type & MPP_BUFFER_TYPE_MASK));
        return 0;
    }
}

const char *mpp_rt_get_rw_path(void)
{
    /* /data、/userdata 一类可写目录在电脑上按 MPP 的判据都不可用；转储路径
     * 用不上（本程序不开 MPP 的文件转储）。 */
    return NULL;
}

rk_u32 mpp_rt_get_kmpp_cap(const char *module, const char *group, const char *name)
{
    (void)module;
    (void)group;
    (void)name;

    /* /proc/kmpp 下没有节点：MPP 把它当作"内核不支持"处理，不写原因。 */
    return 0;
}

/* ---- 假环形缓冲 -------------------------------------------------------------------------------------------------- */

/* mpp_ring.c 不能原样用到能用的程度：它先用 memfd_create 建一块无名内存，再用
 * 两次 mmap 把同一段内存映射到相邻的两处，环形缓冲绕回处的数据因此可以直接
 * 连着读；替身的这两个调用都返回 ENOSYS，HEVC 的分帧解析器（h265d_spliter）
 * 就起不来，HEVC 段一个作业都出不来。
 *
 * 这里改用 Windows 的页面文件节区：同一个节区映射到相邻的两个视口，绕回处
 * 的读写与 Linux 上的 memfd 一致。内容按节区自动清零；resize 新建更大的节区
 * 并复制旧内容，旧的一直有效到新的建成为止。
 *
 * 大小按分配粒度（64 KiB）而不是页大小取整：第二个视口必须落在第一个视口
 * 之后且按分配粒度对齐，节区的长度因此要是分配粒度的整数倍。MPP 的环形缓冲
 * 从 512 KiB 起、按两倍增长，两个尺寸都是 64 KiB 的整数倍。 */

typedef struct RoFakeRing {
    char   *base;       /* 两个相邻视口的起点 */
    HANDLE  section;    /* 页面文件节区 */
    rk_s32  size_align; /* 节区的大小，分配粒度对齐 */
} RoFakeRing;

static int g_ro_ring_reported;
static rk_s32 g_ro_ring_granularity;

static rk_s32 ro_ring_granularity(void)
{
    SYSTEM_INFO info;

    if (!g_ro_ring_granularity) {
        GetSystemInfo(&info);
        g_ro_ring_granularity = (rk_s32)info.dwAllocationGranularity;
    }
    return g_ro_ring_granularity;
}

static rk_s32 ro_ring_align(rk_s32 size)
{
    rk_s32 gran = ro_ring_granularity();

    return ((size + gran - 1) / gran) * gran;
}

/* 地址由系统给：先预留两个视口的连续区域再放掉，然后把同一个节区映射到这两段。
 * MapViewOfFileEx 不接受落在已预留区域里的地址（错误 487），所以先放掉预留；
 * 放掉与映射之间没有别的分配，两段因此保证相邻。任一步失败就重试。 */
static char *ro_ring_map(HANDLE section, rk_s32 size_align)
{
    DWORD last_error = 0;
    int attempt;

    for (attempt = 0; attempt < 4; attempt++) {
        char *base = (char *)VirtualAlloc(NULL, (SIZE_T)size_align * 2, MEM_RESERVE, PAGE_NOACCESS);
        void *view;

        if (!base) {
            last_error = GetLastError();
            continue;
        }

        VirtualFree(base, 0, MEM_RELEASE);

        view = MapViewOfFileEx(section, FILE_MAP_ALL_ACCESS, 0, 0, (SIZE_T)size_align, base);
        if (!view) {
            last_error = GetLastError();
            continue;
        }

        if (MapViewOfFileEx(section, FILE_MAP_ALL_ACCESS, 0, 0, (SIZE_T)size_align,
                            base + size_align))
            return base;

        last_error = GetLastError();
        UnmapViewOfFile(view);
    }

    ro_note(&g_ro_ring_reported,
            "ring: the two adjacent views of %d bytes failed in four attempts, last error %lu",
            size_align, (unsigned long)last_error);
    return NULL;
}

static void ro_ring_unmap(char *base, rk_s32 size_align)
{
    UnmapViewOfFile(base);
    UnmapViewOfFile(base + size_align);
    VirtualFree(base, 0, MEM_RELEASE);
}

rk_s32 mpp_ring_get(MppRing *ring, rk_s32 size, const char *name)
{
    RoFakeRing *impl;
    HANDLE section;
    char *base;
    rk_s32 size_align;

    (void)name;

    if (!ring || size <= 0) {
        ro_note(&g_ro_ring_reported, "mpp_ring_get: invalid input ring or size %d", size);
        return MPP_NOK;
    }
    *ring = NULL;

    size_align = ro_ring_align(size);

    section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                 (DWORD)size_align, NULL);
    if (!section) {
        ro_note(&g_ro_ring_reported, "ring: create of a %d byte section failed with error %lu",
                size_align, (unsigned long)GetLastError());
        return MPP_NOK;
    }

    base = ro_ring_map(section, size_align);
    if (!base) {
        CloseHandle(section);
        return MPP_NOK;
    }

    impl = calloc(1, sizeof(*impl));
    if (!impl) {
        ro_note(&g_ro_ring_reported, "ring: context allocation failed");
        ro_ring_unmap(base, size_align);
        CloseHandle(section);
        return MPP_NOK;
    }

    impl->base = base;
    impl->section = section;
    impl->size_align = size_align;
    *ring = impl;
    return MPP_OK;
}

rk_s32 mpp_ring_put(MppRing ring)
{
    RoFakeRing *impl = (RoFakeRing *)ring;

    if (!impl)
        return MPP_NOK;

    ro_ring_unmap(impl->base, impl->size_align);
    CloseHandle(impl->section);
    free(impl);
    return MPP_OK;
}

void *mpp_ring_get_ptr(MppRing ring)
{
    RoFakeRing *impl = (RoFakeRing *)ring;

    return impl ? impl->base : NULL;
}

void *mpp_ring_resize(MppRing ring, rk_s32 new_size)
{
    RoFakeRing *impl = (RoFakeRing *)ring;
    HANDLE section;
    char *base;
    rk_s32 new_align;
    rk_s32 keep;

    if (!impl || new_size <= 0) {
        ro_note(&g_ro_ring_reported, "mpp_ring_resize: invalid input ring or size %d", new_size);
        return NULL;
    }

    new_align = ro_ring_align(new_size);
    if (new_align == impl->size_align)
        return impl->base;

    section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                 (DWORD)new_align, NULL);
    if (!section) {
        ro_note(&g_ro_ring_reported, "ring: resize to %d bytes failed with error %lu",
                new_align, (unsigned long)GetLastError());
        return NULL;
    }

    base = ro_ring_map(section, new_align);
    if (!base) {
        CloseHandle(section);
        return NULL;
    }

    /* 旧内容照原样带过去：解析器在 resize 之后核对前一帧的字节还在。 */
    keep = (impl->size_align < new_align) ? impl->size_align : new_align;
    memcpy(base, impl->base, (size_t)keep);

    ro_ring_unmap(impl->base, impl->size_align);
    CloseHandle(impl->section);

    impl->base = base;
    impl->section = section;
    impl->size_align = new_align;
    return impl->base;
}

/* ---- 假分配器 ---------------------------------------------------------------------------------------------------- */

/* fd 从 64 起取当前最小的空闲号，释放即回收；表项记大小，供 -v 打印。
 * mpp_allocator.c 在每个分配器上下文上加了自己的互斥量，本表不再加锁。 */
#define RO_FAKE_FD_FIRST 64
#define RO_FAKE_FD_COUNT 4096

typedef struct RoFakeAllocCtx {
    size_t           alignment;
    MppAllocFlagType flags;
} RoFakeAllocCtx;

typedef struct RoFakeFdBuf {
    void  *ptr;
    size_t size;
} RoFakeFdBuf;

static RoFakeFdBuf g_ro_fake_fds[RO_FAKE_FD_COUNT];

static int g_ro_fake_open_reported;
static int g_ro_fake_alloc_reported;
static int g_ro_fake_import_reported;

static int ro_fake_fd_take(void *ptr, size_t size)
{
    int i;

    for (i = 0; i < RO_FAKE_FD_COUNT; i++) {
        if (!g_ro_fake_fds[i].ptr) {
            g_ro_fake_fds[i].ptr = ptr;
            g_ro_fake_fds[i].size = size;
            return RO_FAKE_FD_FIRST + i;
        }
    }

    return -1;
}

static size_t ro_fake_fd_drop(int fd)
{
    int slot = fd - RO_FAKE_FD_FIRST;
    size_t size;

    if (fd < RO_FAKE_FD_FIRST || slot >= RO_FAKE_FD_COUNT)
        return 0;
    size = g_ro_fake_fds[slot].size;
    g_ro_fake_fds[slot].ptr = NULL;
    g_ro_fake_fds[slot].size = 0;
    return size;
}

size_t rofake_fd_size(int fd)
{
    int slot = fd - RO_FAKE_FD_FIRST;

    if (fd < RO_FAKE_FD_FIRST || slot >= RO_FAKE_FD_COUNT)
        return 0;
    return g_ro_fake_fds[slot].size;
}

/* fd 到内存：取表时用，表的内容就在这块内存里。没有这个 fd（或这一格已释放）时
 * 返回 NULL，Size 写 0。 */
void *rofake_fd_ptr(int fd, size_t *size)
{
    int slot = fd - RO_FAKE_FD_FIRST;

    if (fd < RO_FAKE_FD_FIRST || slot >= RO_FAKE_FD_COUNT) {
        if (size)
            *size = 0;
        return NULL;
    }
    if (size)
        *size = g_ro_fake_fds[slot].size;
    return g_ro_fake_fds[slot].ptr;
}

static MPP_RET ro_fake_open(void **ctx, size_t alignment, MppAllocFlagType flags)
{
    RoFakeAllocCtx *p;

    if (!ctx) {
        ro_note(&g_ro_fake_open_reported, "fake allocator open got no context pointer");
        return MPP_ERR_NULL_PTR;
    }
    *ctx = NULL;

    /* 对齐按 posix_memalign 的要求：2 的幂且不小于 4 KiB。MPP 传的是 SZ_4K。 */
    if (alignment < 4096 || (alignment & (alignment - 1)) != 0) {
        ro_note(&g_ro_fake_open_reported, "fake allocator alignment %lu is not a 4 KiB power of two",
                (unsigned long)alignment);
        return MPP_ERR_VALUE;
    }

    p = calloc(1, sizeof(*p));
    if (!p) {
        ro_note(&g_ro_fake_open_reported, "fake allocator context allocation failed");
        return MPP_NOK;
    }
    p->alignment = alignment;
    p->flags = flags;
    *ctx = p;
    return MPP_OK;
}

static MPP_RET ro_fake_alloc(void *ctx, MppBufferInfo *info)
{
    RoFakeAllocCtx *p = (RoFakeAllocCtx *)ctx;
    void *ptr;
    int fd;

    if (!p || !info || !info->size) {
        ro_note(&g_ro_fake_alloc_reported, "fake allocator allocation got no context or size");
        return MPP_ERR_NULL_PTR;
    }

    ptr = _aligned_malloc(info->size, p->alignment);
    if (!ptr) {
        ro_note(&g_ro_fake_alloc_reported, "fake allocator allocation of %lu bytes failed",
                (unsigned long)info->size);
        return MPP_NOK;
    }
    memset(ptr, 0, info->size);

    /* fd 先占位再交出指针：取不到号时不留下一块没人释放的内存。 */
    fd = ro_fake_fd_take(ptr, info->size);
    if (fd < 0) {
        _aligned_free(ptr);
        ro_note(&g_ro_fake_alloc_reported, "fake allocator has no free file descriptor left");
        return MPP_NOK;
    }

    info->ptr = ptr;
    info->hnd = NULL;
    info->fd = fd;
    return MPP_OK;
}

static MPP_RET ro_fake_free(void *ctx, MppBufferInfo *info)
{
    (void)ctx;

    if (!info || !info->ptr)
        return MPP_OK;

    ro_fake_fd_drop(info->fd);
    _aligned_free(info->ptr);
    info->ptr = NULL;
    info->hnd = NULL;
    info->fd = -1;
    return MPP_OK;
}

static MPP_RET ro_fake_close(void *ctx);

/* 自测用：从假分配器取一块带文件号的缓冲，与 MPP 走的是同一条分配路径，因此
 * 取到的文件号在 rofake_fd_size 与 rofake_fd_ptr 的表里。返回文件号，取不到时
 * 返回 -1 并把 Ptr 写成 NULL。 */
int rofake_fd_alloc(size_t size, void **ptr)
{
    RoFakeAllocCtx *ctx = NULL;
    MppBufferInfo info;
    int fd;

    if (!ptr)
        return -1;
    *ptr = NULL;

    if (ro_fake_open((void **)&ctx, 4096, MPP_ALLOC_FLAG_NONE) != MPP_OK)
        return -1;

    memset(&info, 0, sizeof(info));
    info.type = MPP_BUFFER_TYPE_DMA_HEAP;
    info.size = size;
    info.fd = -1;
    if (ro_fake_alloc(ctx, &info) != MPP_OK) {
        ro_fake_close(ctx);
        return -1;
    }
    ro_fake_close(ctx);

    *ptr = info.ptr;
    fd = info.fd;
    return fd;
}

/* 自测用：归还 rofake_fd_alloc 取的缓冲。 */
void rofake_fd_free(int fd, void *ptr)
{
    MppBufferInfo info;

    if (!ptr)
        return;

    memset(&info, 0, sizeof(info));
    info.ptr = ptr;
    info.fd = fd;
    (void)ro_fake_free(NULL, &info);
}

static MPP_RET ro_fake_import(void *ctx, MppBufferInfo *info)
{
    (void)ctx;
    (void)info;

    /* 外部缓冲要按内核的 dma-buf 导入，电脑上没有这个来源。 */
    ro_note(&g_ro_fake_import_reported,
            "fake allocator does not import external buffers: there is no dma-buf source on this host");
    return MPP_NOK;
}

static MPP_RET ro_fake_release(void *ctx, MppBufferInfo *info)
{
    return ro_fake_free(ctx, info);
}

static MPP_RET ro_fake_mmap(void *ctx, MppBufferInfo *info)
{
    RoFakeAllocCtx *p = (RoFakeAllocCtx *)ctx;

    /* 内存已经由 alloc 直接给出，映射没有要做的事；只核对调用方给的块还在。 */
    if (!p || !info || !info->ptr) {
        ro_note(&g_ro_fake_alloc_reported, "fake allocator mmap got no context or buffer");
        return MPP_ERR_NULL_PTR;
    }
    return MPP_OK;
}

static MPP_RET ro_fake_close(void *ctx)
{
    free(ctx);
    return MPP_OK;
}

static MppAllocFlagType ro_fake_flags(void *ctx)
{
    RoFakeAllocCtx *p = (RoFakeAllocCtx *)ctx;

    return p ? p->flags : MPP_ALLOC_FLAG_NONE;
}

os_allocator allocator_dma_heap = {
    .type = MPP_BUFFER_TYPE_DMA_HEAP,
    .name = "fake-dma-heap",
    .open = ro_fake_open,
    .close = ro_fake_close,
    .alloc = ro_fake_alloc,
    .free = ro_fake_free,
    .import = ro_fake_import,
    .release = ro_fake_release,
    .mmap = ro_fake_mmap,
    .flags = ro_fake_flags,
};

/* 被顶替的其余三个分配器只返回失败：MPP 的 mpp_allocator.c 在假分配器可用的
 * 时候不会选到它们，选到时说明运行时报告与分配器的可用性不一致。 */
static int g_ro_refuse_ion_reported;
static int g_ro_refuse_drm_reported;
static int g_ro_refuse_ext_dma_reported;

static MPP_RET ro_refuse_open(void **ctx, int *reported, const char *name)
{
    if (ctx)
        *ctx = NULL;
    ro_note(reported, "allocator %s is not available: the fake allocator serves memory as fake-dma-heap",
            name);
    return MPP_NOK;
}

static MPP_RET ro_refuse_ion_open(void **ctx, size_t alignment, MppAllocFlagType flags)
{
    (void)alignment;
    (void)flags;
    return ro_refuse_open(ctx, &g_ro_refuse_ion_reported, "ion");
}

static MPP_RET ro_refuse_drm_open(void **ctx, size_t alignment, MppAllocFlagType flags)
{
    (void)alignment;
    (void)flags;
    return ro_refuse_open(ctx, &g_ro_refuse_drm_reported, "drm");
}

static MPP_RET ro_refuse_ext_dma_open(void **ctx, size_t alignment, MppAllocFlagType flags)
{
    (void)alignment;
    (void)flags;
    return ro_refuse_open(ctx, &g_ro_refuse_ext_dma_reported, "ext_dma");
}

static MPP_RET ro_refuse_alloc(void *ctx, MppBufferInfo *info)
{
    (void)ctx;
    (void)info;
    return MPP_NOK;
}

static MPP_RET ro_refuse_vec(void *ctx, MppBufferInfo *info)
{
    (void)ctx;
    (void)info;
    return MPP_NOK;
}

static MPP_RET ro_refuse_close(void *ctx)
{
    (void)ctx;
    return MPP_NOK;
}

static MppAllocFlagType ro_refuse_flags(void *ctx)
{
    (void)ctx;
    return MPP_ALLOC_FLAG_NONE;
}

os_allocator allocator_ion = {
    .type = MPP_BUFFER_TYPE_ION,
    .name = "fake-ion",
    .open = ro_refuse_ion_open,
    .close = ro_refuse_close,
    .alloc = ro_refuse_alloc,
    .free = ro_refuse_vec,
    .import = ro_refuse_vec,
    .release = ro_refuse_vec,
    .mmap = ro_refuse_vec,
    .flags = ro_refuse_flags,
};

os_allocator allocator_drm = {
    .type = MPP_BUFFER_TYPE_DRM,
    .name = "fake-drm",
    .open = ro_refuse_drm_open,
    .close = ro_refuse_close,
    .alloc = ro_refuse_alloc,
    .free = ro_refuse_vec,
    .import = ro_refuse_vec,
    .release = ro_refuse_vec,
    .mmap = ro_refuse_vec,
    .flags = ro_refuse_flags,
};

os_allocator allocator_ext_dma = {
    .type = MPP_BUFFER_TYPE_EXT_DMA,
    .name = "fake-ext-dma",
    .open = ro_refuse_ext_dma_open,
    .close = ro_refuse_close,
    .alloc = ro_refuse_alloc,
    .free = ro_refuse_vec,
    .import = ro_refuse_vec,
    .release = ro_refuse_vec,
    .mmap = ro_refuse_vec,
    .flags = ro_refuse_flags,
};

/* ---- 设备接口的桩 ------------------------------------------------------------------------------------------------ */

/* 设备替身接管这组接口时以强符号定义同名函数，链接器用强的定义；这些文件不编进回归，
 * 这里只把符号补上：电脑上没有设备。 */
static int g_ro_dev_mask_reported;
static int g_ro_dev_missing_reported;
static int g_ro_dev_deinit_reported;
static int g_ro_dev_ioctl_reported;
static int g_ro_dev_offset_reported;

__attribute__((weak)) MPP_RET mpp_dev_init(MppDev *ctx, MppClientType type)
{
    if (ctx)
        *ctx = NULL;

    /* 与 MPP 的 mpp_dev_init 同一道门槛：客户端的位要在能力掩码里。 */
    if (!(mpp_get_vcodec_type() & (1u << (unsigned int)type))) {
        ro_note(&g_ro_dev_mask_reported, "mpp_dev_init: client %d is not in the vcodec mask",
                (int)type);
        return MPP_ERR_VALUE;
    }

    ro_note(&g_ro_dev_missing_reported, "mpp_dev_init: no device backend for client %d on this host",
            (int)type);
    return MPP_NOK;
}

__attribute__((weak)) MPP_RET mpp_dev_deinit(MppDev ctx)
{
    (void)ctx;

    ro_note(&g_ro_dev_deinit_reported, "mpp_dev_deinit: no device backend on this host");
    return MPP_NOK;
}

__attribute__((weak)) MPP_RET mpp_dev_ioctl(MppDev ctx, RK_S32 cmd, void *param)
{
    (void)ctx;
    (void)param;

    ro_note(&g_ro_dev_ioctl_reported, "mpp_dev_ioctl: command %d has no device backend on this host",
            (int)cmd);
    return MPP_NOK;
}

__attribute__((weak)) MPP_RET mpp_dev_set_reg_offset(MppDev dev, RK_S32 index, RK_U32 offset)
{
    (void)dev;
    (void)index;

    ro_note(&g_ro_dev_offset_reported,
            "mpp_dev_set_reg_offset: offset 0x%X has no device backend on this host", offset);
    return MPP_NOK;
}

/* ---- 系统服务的桩 ------------------------------------------------------------------------------------------------ */

/* mpp_sys.c 不能原样编译：它在命令管道里调用 mkfifo，替身头里没有 sys/stat.h，
 * 电脑上也没有这个函数。MPP 只在 mpp_sys_debug 置位时才建管道与线程，默认
 * 这两个函数返回 rk_nok（没有系统服务线程）；mpi.c 不看它们的返回值。
 *
 * 两个函数共用一次标志：mpi.c 在初始化与收尾各调一次，同一个原因写两遍没有
 * 用处；只有先到的那个调用写一行，并写明是哪个函数。 */
static int g_ro_sys_reported;

rk_s32 mpp_sys_attach(MpiImpl *ctx)
{
    (void)ctx;

    ro_note(&g_ro_sys_reported, "%s: mpp system service is not built in this program",
            __func__);
    return MPP_NOK;
}

rk_s32 mpp_sys_detach(MpiImpl *ctx)
{
    (void)ctx;

    ro_note(&g_ro_sys_reported, "%s: mpp system service is not built in this program",
            __func__);
    return MPP_NOK;
}

/* ---- 视频后处理的桩 ---------------------------------------------------------------------------------------------- */

/* 后处理的源文件不进清单：回归只比解码的写表，解交织与缩放用不到。MPP 的
 * mpp_dec.c 见 dec_vproc_init 失败即关掉解交织，其余入口因此不会再被调到。 */
static int g_ro_vproc_reported;

MPP_RET dec_vproc_init(MppDecVprocCtx *ctx, MppDecVprocCfg *cfg)
{
    (void)cfg;

    if (ctx)
        *ctx = NULL;
    ro_note(&g_ro_vproc_reported,
            "dec_vproc_init: video post-processing is not compiled into this program");
    return MPP_NOK;
}

MPP_RET dec_vproc_deinit(MppDecVprocCtx ctx)
{
    (void)ctx;
    return MPP_NOK;
}

MPP_RET dec_vproc_start(MppDecVprocCtx ctx)
{
    (void)ctx;
    return MPP_NOK;
}

MPP_RET dec_vproc_stop(MppDecVprocCtx ctx)
{
    (void)ctx;
    return MPP_NOK;
}

MPP_RET dec_vproc_signal(MppDecVprocCtx ctx)
{
    (void)ctx;
    return MPP_NOK;
}

MPP_RET dec_vproc_reset(MppDecVprocCtx ctx)
{
    (void)ctx;
    return MPP_NOK;
}

RK_U32 dec_vproc_get_version(MppDecVprocCtx ctx)
{
    (void)ctx;
    return 0;
}

MPP_RET dec_vproc_set_mode(MppDecVprocCtx ctx, MppVprocMode mode)
{
    (void)ctx;
    (void)mode;
    return MPP_NOK;
}

/* ---- 编码入口的桩 ------------------------------------------------------------------------------------------------ */

/* 编码栈（mpp/codec/mpp_enc_*.c、mpp/codec/enc/、mpp/codec/rc/、mpp/hal/mpp_enc_hal.c
 * 与 rkenc 的 H.264 HAL）已进清单，mpp_enc_* 八个入口由真实文件提供。
 * 剩下的桩只有 mpp_get_api：它是 kmpp 的编码路径选取，见 kmpp/kmpp.c；mpp.c 只在
 * 置了 mVencInitKcfg 的编码上下文里调用它，本程序不置这一项。 */
static int g_ro_enc_api_reported;

struct Kmpp_t;

void mpp_get_api(struct Kmpp_t *ctx)
{
    (void)ctx;

    ro_note(&g_ro_enc_api_reported, "mpp_get_api: the kmpp encoder path is not compiled into this program");
}

/* ---- 自测 -------------------------------------------------------------------------------------------------------- */

/* 假分配器的自测：fd 的顺序、对齐与清零。直接调用分配器的接口，不经过
 * mpp_buffer，因此与 MPP 的缓冲区服务无关。 */
static void ro_fake_alloc_selftest(RoTestReport *report)
{
    RoFakeAllocCtx *ctx = NULL;
    MppBufferInfo info[4];
    int i;
    int fd_ok = 1;
    int zero_ok = 1;
    int align_ok = 1;
    const int expect_fd[4] = { 64, 65, 66, 65 };

    memset(info, 0, sizeof(info));

    if (ro_fake_open((void **)&ctx, 4096, MPP_ALLOC_FLAG_NONE) != MPP_OK) {
        ro_check(report, "fake-allocator-fd-sequence", 0, "fake allocator open failed");
        return;
    }

    for (i = 0; i < 4; i++) {
        if (i == 3) {
            /* 先释放第二块，第四块应取回它的号。 */
            ro_fake_free(ctx, &info[1]);
        }
        info[i].type = MPP_BUFFER_TYPE_DMA_HEAP;
        info[i].size = 100;
        info[i].fd = -1;
        if (ro_fake_alloc(ctx, &info[i]) != MPP_OK) {
            fd_ok = 0;
            break;
        }

        if (info[i].fd != expect_fd[i])
            fd_ok = 0;
        if ((((uintptr_t)info[i].ptr) & 0xFFF) != 0)
            align_ok = 0;
        {
            size_t k;

            for (k = 0; k < info[i].size; k++) {
                if (((unsigned char *)info[i].ptr)[k] != 0) {
                    zero_ok = 0;
                    break;
                }
            }
        }
    }

    for (i = 0; i < 4; i++)
        ro_fake_free(ctx, &info[i]);
    ro_fake_close(ctx);

    ro_check(report, "fake-allocator-fd-sequence", fd_ok, "the file descriptors were not 64, 65, 66, 65");
    ro_check(report, "fake-allocator-alignment", align_ok, "a block was not 4096-byte aligned");
    ro_check(report, "fake-allocator-zeroed", zero_ok, "a block was not zeroed");
}

/* 假环形缓冲的自测：两个视口指向同一段内存，resize 之后旧内容还在。
 * 大小取 64 KiB 的整数倍：视口的间隔是分配粒度取整后的大小，不是请求的大小。
 * 两个视口的别名是硬件行为，C 语言里是两个不同的地址；这里的存取用 volatile，
 * 免得编译器把它们当成互不相干的字节而重排（重排会让别名看起来不存在）。 */
static void ro_ring_selftest(RoTestReport *report)
{
    const rk_s32 first = 64 * 1024;
    const rk_s32 second = 128 * 1024;
    MppRing ring = NULL;
    volatile char *ptr;
    unsigned char pattern[16];
    size_t i;
    int alias_ok;
    int resize_ok;

    if (mpp_ring_get(&ring, first, "selftest") != MPP_OK || !ring) {
        ro_check(report, "ring-alias", 0, "mpp_ring_get failed");
        ro_check(report, "ring-resize-preserve", 0, "mpp_ring_get failed");
        return;
    }

    ptr = (volatile char *)mpp_ring_get_ptr(ring);
    if (!ptr) {
        ro_check(report, "ring-alias", 0, "mpp_ring_get_ptr returned no memory");
        ro_check(report, "ring-resize-preserve", 0, "mpp_ring_get_ptr returned no memory");
        mpp_ring_put(ring);
        return;
    }

    /* 写第一个视口，第二个视口（起点偏移 first）应当看到同一个字节。 */
    ptr[3] = 0x5A;
    ptr[first - 1] = 0x3C;
    alias_ok = (ptr[first + 3] == 0x5A && ptr[2 * first - 1] == 0x3C);

    for (i = 0; i < sizeof(pattern); i++) {
        pattern[i] = (unsigned char)(0xA0 + i);
        ptr[i] = (char)pattern[i];
    }

    ptr = (volatile char *)mpp_ring_resize(ring, second);
    if (!ptr) {
        resize_ok = 0;
    } else {
        resize_ok = 1;
        for (i = 0; i < sizeof(pattern); i++) {
            if ((unsigned char)ptr[i] != pattern[i])
                resize_ok = 0;
        }
        /* 新的缓冲区同样是两个视口：写绕回处的最后一个字节，看第二个视口。 */
        ptr[second - 1] = 0x77;
        if (ptr[2 * second - 1] != 0x77)
            resize_ok = 0;
    }

    mpp_ring_put(ring);

    ro_check(report, "ring-alias", alias_ok, "the two views did not share the same memory");
    ro_check(report, "ring-resize-preserve", resize_ok,
             "the ring did not keep its content across a resize or lost its alias");
}

/* 编码 HAL 的客户端试序与 mpp_enc_hal_init 的 do 循环相同（mpp/hal/mpp_enc_hal.c
 * 第 171～178 行）：先 RKVENC，MJPEG 再试 JPEG_ENC，其后 VEPU2、VEPU1、VEPU22。
 * 每一档先看能力掩码的那一位，与宏 TRY_GET_ENC_HAL_API 相同（同一文件第 28～35 行）；
 * 掩码里没有这一位时 mpp_enc_hal_init 不查这一档，这里也不查。
 *
 * JPEG 的接口表登记的客户端是 VPU_CLIENT_VEPU2（18），不是 init 打开设备时用的
 * VPU_CLIENT_VEPU2_JPEG（19）：掩码 0x000D321A 的 bit 20 与 bit 17 未置起，JPEG 在
 * 掩码里可选的两档是 16 与 18（见 platform.md“编码 HAL”一节）。 */
static const MppClientType k_ro_enc_hal_trial[] = {
    VPU_CLIENT_RKVENC,
    VPU_CLIENT_JPEG_ENC,
    VPU_CLIENT_VEPU2,
    VPU_CLIENT_VEPU1,
    VPU_CLIENT_VEPU22,
};

#define RO_ENC_HAL_TRIAL_COUNT (sizeof(k_ro_enc_hal_trial) / sizeof(k_ro_enc_hal_trial[0]))

/* 这一档在这个编码上会不会被试用。 */
static int ro_enc_hal_trial_enabled(size_t index, MppCodingType coding)
{
    MppClientType client = k_ro_enc_hal_trial[index];

    if (client == VPU_CLIENT_JPEG_ENC && coding != MPP_VIDEO_CodingMJPEG)
        return 0;

    return (mpp_get_vcodec_type() & (1u << client)) ? 1 : 0;
}

/* 逐档试过的客户端号写成 `16 18` 这样一串，失败原因里列出用。 */
static void ro_enc_hal_trial_text(MppCodingType coding, char *text, int size)
{
    int used = 0;
    size_t i;

    text[0] = '\0';
    for (i = 0; i < RO_ENC_HAL_TRIAL_COUNT; i++) {
        if (!ro_enc_hal_trial_enabled(i, coding))
            continue;
        used += snprintf(text + used, (size_t)(size - used), "%s%d", used ? " " : "",
                         (int)k_ro_enc_hal_trial[i]);
        if (used >= size) {
            text[size - 1] = '\0';
            break;
        }
    }
}

/* 按上面的试序取编码 HAL 的接口表：返回第一个登记了的。 */
static const MppEncHalApi *ro_enc_hal_api_get(MppCodingType coding)
{
    size_t i;

    for (i = 0; i < RO_ENC_HAL_TRIAL_COUNT; i++) {
        const MppEncHalApi *api;

        if (!ro_enc_hal_trial_enabled(i, coding))
            continue;
        api = mpp_enc_hal_api_get(coding, k_ro_enc_hal_trial[i]);
        if (api)
            return api;
    }

    return NULL;
}

/* 编码 HAL 的登记检查：按上面的试序取接口，核对名字、客户端号与芯片列表。
 * 查不到时原因里写编码号、试过的客户端号与芯片号；三种编码共用这一段。 */
static void ro_enc_hal_check(RoTestReport *report, const char *name, const char *tag,
                             MppCodingType coding, const char *hal_name, MppClientType client)
{
    const MppEncHalApi *enc = ro_enc_hal_api_get(coding);
    char detail[240];
    char trials[64];
    int soc_match = 0;

    if (enc) {
        int i;

        for (i = 0; enc->soc_type[i] != ROCKCHIP_SOC_BUTT; i++) {
            if (enc->soc_type[i] == ROCKCHIP_SOC_RK3588) {
                soc_match = 1;
                break;
            }
        }
    }
    ro_enc_hal_trial_text(coding, trials, (int)sizeof(trials));
    sprintf(detail, "no %s encoder HAL named %s for client %d, or its soc list has no %d: "
            "coding %d, clients tried %s, soc %d",
            tag, hal_name, (int)client, (int)ROCKCHIP_SOC_RK3588, (int)coding, trials,
            (int)ROCKCHIP_SOC_RK3588);
    ro_check(report, name,
             enc && !strcmp(enc->name, hal_name) && enc->client == client && soc_match, detail);
}

int rofake_plat_selftest(RoTestReport *report)
{
    ro_fake_alloc_selftest(report);
    ro_ring_selftest(report);

    ro_check(report, "hwid-rkvdec", mpp_get_client_hw_id(VPU_CLIENT_RKVDEC) == RO_HWID_VDPU38X,
             "rkvdec did not report 0x53813F05");
    ro_check(report, "hwid-av1dec", mpp_get_client_hw_id(VPU_CLIENT_AV1DEC) == RO_HWID_AV1D,
             "av1dec did not report 0x98180001");

    /* 解码栈新接的两个客户端：返回 0，第一次调用写一行带客户端号的原因，第二次不再写。
     * 行数按客户端记，因此这两个检查互不干扰，也不受前面两个检查的影响。 */
    {
        int before = ro_hwid_note_count(VPU_CLIENT_VDPU2);
        rk_u32 first = mpp_get_client_hw_id(VPU_CLIENT_VDPU2);
        int mid = ro_hwid_note_count(VPU_CLIENT_VDPU2);
        rk_u32 again = mpp_get_client_hw_id(VPU_CLIENT_VDPU2);
        int after = ro_hwid_note_count(VPU_CLIENT_VDPU2);

        ro_check(report, "hwid-vdpu2",
                 first == 0 && again == 0 && mid == before + 1 && after == mid,
                 "vdpu2 did not report 0, or its reason line was not written exactly once");
    }
    {
        int before = ro_hwid_note_count(VPU_CLIENT_JPEG_DEC);
        rk_u32 first = mpp_get_client_hw_id(VPU_CLIENT_JPEG_DEC);
        int mid = ro_hwid_note_count(VPU_CLIENT_JPEG_DEC);
        rk_u32 again = mpp_get_client_hw_id(VPU_CLIENT_JPEG_DEC);
        int after = ro_hwid_note_count(VPU_CLIENT_JPEG_DEC);

        ro_check(report, "hwid-jpegd",
                 first == 0 && again == 0 && mid == before + 1 && after == mid,
                 "jpegd did not report 0, or its reason line was not written exactly once");
    }

    ro_check(report, "hwid-other-zero", mpp_get_client_hw_id(VPU_CLIENT_VDPU1) == 0,
             "a client without a measured hardware id did not report 0");
    ro_check(report, "ioctl-mpp-service-v1", mpp_get_ioctl_version() == IOCTL_MPP_SERVICE_V1,
             "the ioctl version was not IOCTL_MPP_SERVICE_V1");

    /* 编码 HAL 的登记：H.264 与 HEVC 的 HAL 按 ROCKCHIP_SOC_RK3588 登记，客户端都是
     * VPU_CLIENT_RKVENC（16）；JPEG 的 HAL 同样含 RK3588，客户端是 VPU_CLIENT_VEPU2
     * （18），与 HAL 的 init 打开设备时用的 VPU_CLIENT_VEPU2_JPEG（19）不是同一个客户端。 */
    ro_enc_hal_check(report, "mpp-enc-hal-lookup", "AVC", MPP_VIDEO_CodingAVC,
                     "hal_h264e_vepu580", VPU_CLIENT_RKVENC);
    ro_enc_hal_check(report, "mpp-enc-hal-lookup-hevc", "HEVC", MPP_VIDEO_CodingHEVC,
                     "hal_h265e_v580", VPU_CLIENT_RKVENC);
    ro_enc_hal_check(report, "mpp-enc-hal-lookup-jpeg", "JPEG", MPP_VIDEO_CodingMJPEG,
                     "hal_jpege_vepu2", VPU_CLIENT_VEPU2);
    return 0;
}

/* ---- -mpp-info --------------------------------------------------------------------------------------------------- */

/* 八种解码编码的 HAL 与支持情况：编码号、客户端与输出里的名字固定在这里，与
 * 段表无关（段表按段名前缀定格式号）。
 *
 * 客户端按 mpp_hal_init 对一个编码的尝试次序列出（mpp/hal/mpp_hal.c:235-287）：
 * MJPEG 先试 VPU_CLIENT_JPEG_DEC，其余依次是本行的客户端。VPU_CLIENT_VDPU2 同时
 * 供给 MPEG-1/2、MPEG-4、VP8（同一个 VDPU121 单元），MPEG-1 与 MPEG-2 是同一个
 * MPP 编码（MPP_VIDEO_CodingMPEG2）。 */
typedef struct RoMppInfoFmt {
    const char   *tag;
    MppCodingType coding;
    MppClientType client;
} RoMppInfoFmt;

#define RO_MPP_INFO_COUNT 8

/* 一种编码的编码 HAL 与支持情况：打印 `hal: <名字> enc -> …` 一行，返回
 * mpp_check_support_format 的结果。接口按 HAL 的 init 试客户端的次序取（见
 * ro_enc_hal_api_get）。没有登记 HAL 或 MPP 没有列出这种编码时把退出码改为检查
 * 失败，并向标准错误写一行原因（编码号与试过的客户端号）。 */
static int ro_mpp_info_enc_one(const char *tag, MppCodingType coding, int *exit_code)
{
    const MppEncHalApi *api = ro_enc_hal_api_get(coding);
    char trials[64];
    int supported;

    ro_enc_hal_trial_text(coding, trials, (int)sizeof(trials));

    if (api) {
        printf("hal: %s enc -> %s client %d\n", tag, api->name, (int)api->client);
    } else {
        printf("hal: %s enc -> none\n", tag);
        fprintf(stderr, "rofake_plat: mpp-info: no encoder HAL registered for %s: coding %d, clients tried %s\n",
                tag, (int)coding, trials);
        *exit_code = RO_EXIT_CHECK;
    }

    supported = (mpp_check_support_format(MPP_CTX_ENC, coding) == MPP_OK) ? 1 : 0;
    if (!supported) {
        fprintf(stderr, "rofake_plat: mpp-info: MPP does not list %s for encoding\n", tag);
        *exit_code = RO_EXIT_CHECK;
    }

    return supported;
}

int rofake_plat_mpp_info(void)
{
    static const RoMppInfoFmt fmt[RO_MPP_INFO_COUNT] = {
        { "avc",   MPP_VIDEO_CodingAVC,   VPU_CLIENT_RKVDEC },
        { "hevc",  MPP_VIDEO_CodingHEVC,  VPU_CLIENT_RKVDEC },
        { "vp9",   MPP_VIDEO_CodingVP9,   VPU_CLIENT_RKVDEC },
        { "av1",   MPP_VIDEO_CodingAV1,   VPU_CLIENT_AV1DEC },
        { "mpeg2", MPP_VIDEO_CodingMPEG2, VPU_CLIENT_VDPU2 },
        { "mpeg4", MPP_VIDEO_CodingMPEG4, VPU_CLIENT_VDPU2 },
        { "vp8",   MPP_VIDEO_CodingVP8,   VPU_CLIENT_VDPU2 },
        { "jpeg",  MPP_VIDEO_CodingMJPEG, VPU_CLIENT_JPEG_DEC },
    };
    const MppSocInfo *soc_info = mpp_get_soc_info();
    const char *soc_name = mpp_get_soc_name();
    RockchipSocType soc_type = mpp_get_soc_type();
    rk_u32 mask = mpp_get_vcodec_type();
    int exit_code = RO_EXIT_OK;
    int supported[RO_MPP_INFO_COUNT];
    int i;

    printf("soc: name=\"%s\" type=%d vcodec_type=0x%08X\n",
           soc_name ? soc_name : "?", (int)soc_type, (unsigned int)mask);
    printf("hwid: rkvdec=0x%08X av1dec=0x%08X\n",
           (unsigned int)mpp_get_client_hw_id(VPU_CLIENT_RKVDEC),
           (unsigned int)mpp_get_client_hw_id(VPU_CLIENT_AV1DEC));

    if (soc_type != ROCKCHIP_SOC_RK3588) {
        fprintf(stderr, "rofake_plat: mpp-info: soc type %d is not ROCKCHIP_SOC_RK3588 (%d)\n",
                (int)soc_type, (int)ROCKCHIP_SOC_RK3588);
        exit_code = RO_EXIT_CHECK;
    }
    if (!soc_info || mask != soc_info->vcodec_type) {
        fprintf(stderr, "rofake_plat: mpp-info: vcodec mask 0x%08X differs from the soc table 0x%08X\n",
                (unsigned int)mask, soc_info ? (unsigned int)soc_info->vcodec_type : 0u);
        exit_code = RO_EXIT_CHECK;
    }

    for (i = 0; i < RO_MPP_INFO_COUNT; i++) {
        const MppHalApi *api = mpp_dec_hal_api_get(fmt[i].coding, fmt[i].client);

        if (api) {
            printf("hal: %s -> %s client %d\n", fmt[i].tag, api->name, (int)api->client);
        } else {
            printf("hal: %s -> none\n", fmt[i].tag);
            fprintf(stderr, "rofake_plat: mpp-info: no HAL registered for %s client %d\n",
                    fmt[i].tag, (int)fmt[i].client);
            exit_code = RO_EXIT_CHECK;
        }

        supported[i] = (mpp_check_support_format(MPP_CTX_DEC, fmt[i].coding) == MPP_OK) ? 1 : 0;
        if (!supported[i]) {
            fprintf(stderr, "rofake_plat: mpp-info: MPP does not list %s for decoding\n", fmt[i].tag);
            exit_code = RO_EXIT_CHECK;
        }
    }

    {
        int avc_enc = ro_mpp_info_enc_one("avc", MPP_VIDEO_CodingAVC, &exit_code);
        int hevc_enc = ro_mpp_info_enc_one("hevc", MPP_VIDEO_CodingHEVC, &exit_code);
        /* JPEG 与上面两行用同一个查法：都经 ro_mpp_info_enc_one 调 ro_enc_hal_api_get
         * 取接口表，客户端按 ro_enc_hal_api_get 的试序表逐档试。JPEG 上可用的两档是
         * RKVENC（16，没有登记）与 VEPU2（18，登记了 hal_jpege_vepu2）。 */
        int jpeg_enc = ro_mpp_info_enc_one("jpeg", MPP_VIDEO_CodingMJPEG, &exit_code);

        printf("support: avc=%d hevc=%d vp9=%d av1=%d mpeg2=%d mpeg4=%d vp8=%d jpeg=%d "
               "avc_enc=%d hevc_enc=%d jpeg_enc=%d\n",
               supported[0], supported[1], supported[2], supported[3],
               supported[4], supported[5], supported[6], supported[7], avc_enc, hevc_enc,
               jpeg_enc);
    }
    printf("RESULT mpp-info exit=%d\n", exit_code);
    fflush(stdout);
    return exit_code;
}
