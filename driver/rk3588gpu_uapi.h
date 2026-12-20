// rk3588gpu_uapi.h：渲染类 Escape（0xC00～0xCFF）的参数结构与常量——rk3588gpu.sys 与 Mesa 的 Windows kmod 后端
// （下称 kmod 后端）共用。
// 文档：KMD-UAPI-RESC、KMD-UAPI-APRIV、DSP-PRES-BLT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 结构体按原样写（字段名、宽度、顺序、flags 值不改；__u32/__u64 换成 uint32_t/uint64_t；名字加 rkgpu_/RKGPU_ 前缀，
// 免得和 Mesa 自己的 panthor_drm.h / drm.h 在同一编译单元里重名）：
//   Mesa 26.0.8 include/drm-uapi/panthor_drm.h（原样副本 test/compat/panthor_drm.h）：SPDX MIT，Copyright (C) 2023 Collabora ltd.
//   Mesa 26.0.8 include/drm-uapi/drm.h 的 syncobj/gem_close 部分（ref/mesa/include/drm-uapi/drm.h:595,890-995）：MIT，
//     Copyright 1999 Precision Insight, Inc., Cedar Park, Texas.；Copyright 2000 VA Linux Systems, Inc., Sunnyvale, California.
// 已有布局只追加、不改；结构有任何改动就把 RKGPU_UAPI_ABI_VERSION 加 1。
//
// 传输：这些结构经 WDDM Escape 传递。信封是 rk3588gpu_wddm.h 的 rkgpu_esc_hdr，码表（码、属性、入出参大小）也只在
// rk3588gpu_wddm.h 的 RKGPU_ESC_TABLE 一处；本文件只定义参数结构、结果码与常量。本文件不依赖 windows.h / ntddk.h，
// 只要 <stddef.h>，用户态再加 <stdint.h> 与 <errno.h>。
//
// ---------------------------------------------------------------------------------------------------------------------
// 传参约定（INPLACE 码）：
//   [0, 32)            rkgpu_esc_hdr（rk3588gpu_wddm.h）
//   [32, 32+args)      顶层参数结构（与 panthor/drm 的参数结构逐字节相同）
//   [32+args, total)   嵌套数组与字符串，各自 8 字节对齐
//   * 原结构里的"用户指针"字段（drm_panthor_obj_array.array、dev_query.pointer）在这里填**相对缓冲起点的字节偏移**
//     （0 = 无）；内核只在 dxgkrnl 复制好的内核缓冲里解析（driver/ureq.h 的助手）。
//   * 内核回写：信封的 status、顶层参数结构、输出数组/输出数据区。
// ---------------------------------------------------------------------------------------------------------------------
#pragma once

#include <stddef.h>

// ---- 定宽整数：用户态用 <stdint.h>；内核态（WDK 的 km/crt 里没有 stdint.h）用编译器内建类型 ------------------------
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(RKGPU_HAVE_STDINT_TYPES)
#    define RKGPU_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

#if defined(__cplusplus)
extern "C" {
#endif

// ---- 编译期断言：C11/C++11 用标准的；MSVC 内核态的 C（无 __STDC_VERSION__）用数组下标技巧（同 csffw.h 的 CSF_C_ASSERT） --
#if defined(__cplusplus) && __cplusplus >= 201103L
#  define RKGPU_STATIC_ASSERT(e, msg)  static_assert((e), msg)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#  define RKGPU_STATIC_ASSERT(e, msg)  _Static_assert((e), msg)
#else
#  define RKGPU_SA_JOIN2(a, b)          a##b
#  define RKGPU_SA_JOIN(a, b)           RKGPU_SA_JOIN2(a, b)
#  define RKGPU_STATIC_ASSERT(e, msg)  typedef char RKGPU_SA_JOIN(rkgpu_static_assert_, __LINE__)[(e) ? 1 : -1]
#endif

// =====================================================================================================================
// 1. 版本、设备、IOCTL 号
// =====================================================================================================================

#define RKGPU_UAPI_ABI_VERSION      1u              // 本文件参数结构的 ABI 号（0xC40 VERSION 的 uapi_abi 报告它）

// 驱动在 VERSION 里报告的 panthor 版本（1.6 = GLB_COUNTER_EN 已开，Mesa 不会用 1.7 的 WB_MMAP/BO_SYNC/BO_QUERY_INFO）
#define RKGPU_PANTHOR_NAME          "panthor"
#define RKGPU_PANTHOR_MAJOR         1
#define RKGPU_PANTHOR_MINOR         6

// panthor 编号（与 enum drm_panthor_ioctl_id 相同，test/compat/panthor_drm.h:85-157）
#define RKGPU_PANTHOR_DEV_QUERY             0u
#define RKGPU_PANTHOR_VM_CREATE             1u
#define RKGPU_PANTHOR_VM_DESTROY            2u
#define RKGPU_PANTHOR_VM_BIND               3u
#define RKGPU_PANTHOR_VM_GET_STATE          4u
#define RKGPU_PANTHOR_BO_CREATE             5u
#define RKGPU_PANTHOR_BO_MMAP_OFFSET        6u
#define RKGPU_PANTHOR_GROUP_CREATE          7u
#define RKGPU_PANTHOR_GROUP_DESTROY         8u
#define RKGPU_PANTHOR_GROUP_SUBMIT          9u
#define RKGPU_PANTHOR_GROUP_GET_STATE       10u
#define RKGPU_PANTHOR_TILER_HEAP_CREATE     11u
#define RKGPU_PANTHOR_TILER_HEAP_DESTROY    12u
#define RKGPU_PANTHOR_BO_SET_LABEL          13u
#define RKGPU_PANTHOR_SET_USER_MMIO_OFFSET  14u
#define RKGPU_PANTHOR_BO_SYNC               15u
#define RKGPU_PANTHOR_BO_QUERY_INFO         16u
#define RKGPU_PANTHOR_COUNT                 17u

// DRM 请求号的低 8 位减 DRM_COMMAND_BASE(0x40) 即 panthor 编号（kmod 后端据此换算）
#define RKGPU_DRM_COMMAND_BASE              0x40u

// =====================================================================================================================
// 2. 结果码
// =====================================================================================================================

// 结果码：NTSTATUS 数值 ↔ errno（kmod 后端用 rkgpu_status_to_errno() 转）。
// 名字后缀是 Linux panthor/drm 在同一情形下返回的 errno；内核实现按 panthor 的返返回值选这里的码。
#define RKGPU_ST_OK          0x00000000  // STATUS_SUCCESS
#define RKGPU_ST_EPERM       0xC0000061  // STATUS_PRIVILEGE_NOT_HELD     （BO_MMAP_OFFSET 对 NO_MMAP；非创建进程调用）
#define RKGPU_ST_ENOENT      0xC0000225  // STATUS_NOT_FOUND              （句柄/ID 不存在：drm_syncobj、heap、group 查找）
#define RKGPU_ST_EINTR       0x00000101  // STATUS_ALERTED                （等待被用户 APC 打断：kmod 后端照 drmIoctl 重试）
#define RKGPU_ST_E2BIG       0xC0000206  // STATUS_INVALID_BUFFER_SIZE    （数组元素 stride 大于内核结构且多出的字节非 0）
#define RKGPU_ST_ENOMEM      0xC000009A  // STATUS_INSUFFICIENT_RESOURCES （分页、池、页表页不够）
#define RKGPU_ST_EACCES      0xC0000022  // STATUS_ACCESS_DENIED          （HIGH/REALTIME 组优先级）
#define RKGPU_ST_EFAULT      0xC0000005  // STATUS_ACCESS_VIOLATION       （请求内偏移越界；BO_MUNMAP 的地址不是本文件的映射）
#define RKGPU_ST_EBUSY       0x80000011  // STATUS_DEVICE_BUSY            （CSG 槽或用户 AS 用完；句柄空间满）
#define RKGPU_ST_ENODEV      0xC0000184  // STATUS_INVALID_DEVICE_STATE   （引擎不在 READY；设备已丢失）
#define RKGPU_ST_EINVAL      0xC000000D  // STATUS_INVALID_PARAMETER      （参数不合法，panthor 的 -EINVAL）
#define RKGPU_ST_ENOSPC      0xC0000044  // STATUS_QUOTA_EXCEEDED         （mmap cookie 空间 / BO 总量配额用完）
#define RKGPU_ST_ETIME       0x00000102  // STATUS_TIMEOUT                （syncobj 等待超时）
#define RKGPU_ST_EOPNOTSUPP  0xC00000BB  // STATUS_NOT_SUPPORTED          （第一版不做的功能：ASYNC VM_BIND、WB_MMAP、flush id 页等）
#define RKGPU_ST_ECANCELED   0xC0000120  // STATUS_CANCELLED              （文件清理/请求取消打断了等待）
#define RKGPU_ST_EIO         0xC0000483  // STATUS_DEVICE_HARDWARE_ERROR  （操作中 GPU 命令超时，已排复位）
// 信封级失败（DxgkDdiEscape 本身返回失败，见 rk3588gpu_wddm.h 的 rkgpu_esc_hdr）：STATUS_INVALID_PARAMETER
// （长度/魔数/args_size 不对）、
// STATUS_REVISION_MISMATCH（信封 ABI 不认识：工具与驱动不配套）、STATUS_INVALID_DEVICE_REQUEST（码表外的码）。
#define RKGPU_IRP_ST_REVISION_MISMATCH 0xC0000059       // STATUS_REVISION_MISMATCH

#if !defined(_KERNEL_MODE)
#  include <errno.h>
// kmod 后端：信封 status → CRT errno（MSVC/UCRT 的 errno 值，ETIME = 137、EOPNOTSUPP = 130、ECANCELED = 105 与 Linux 数值不同，
// 所以只在用户态用符号名转换，内核不访问 errno）。未列出的码一律 EIO。
static __inline int
rkgpu_status_to_errno (int32_t st)
{
  switch ((uint32_t)st) {
  case (uint32_t)RKGPU_ST_OK:          return 0;
  case (uint32_t)RKGPU_ST_EPERM:       return EPERM;
  case (uint32_t)RKGPU_ST_ENOENT:      return ENOENT;
  case (uint32_t)RKGPU_ST_EINTR:       return EINTR;
  case (uint32_t)RKGPU_ST_E2BIG:       return E2BIG;
  case (uint32_t)RKGPU_ST_ENOMEM:      return ENOMEM;
  case (uint32_t)RKGPU_ST_EACCES:      return EACCES;
  case (uint32_t)RKGPU_ST_EFAULT:      return EFAULT;
  case (uint32_t)RKGPU_ST_EBUSY:       return EBUSY;
  case (uint32_t)RKGPU_ST_ENODEV:      return ENODEV;
  case (uint32_t)RKGPU_ST_EINVAL:      return EINVAL;
  case (uint32_t)RKGPU_ST_ENOSPC:      return ENOSPC;
  case (uint32_t)RKGPU_ST_ETIME:       return ETIME;
  case (uint32_t)RKGPU_ST_EOPNOTSUPP:  return EOPNOTSUPP;
  case (uint32_t)RKGPU_ST_ECANCELED:   return ECANCELED;
  default:                             return EIO;
  }
}
#endif

// =====================================================================================================================
// 3. 上限（内核按这些值校验；panthor 的同名上限按原样写，其余是 Windows 侧新定）
// =====================================================================================================================

#define RKGPU_MAX_VMS_PER_FILE        32u          // panthor_mmu.c:1580 PANTHOR_MAX_VMS_PER_FILE
#define RKGPU_MAX_GROUPS_PER_FILE     128u         // panthor_sched.c:773（xa_alloc 1..128）
#define RKGPU_MAX_HEAPS_PER_VM        128u         // panthor_heap.c:76
#define RKGPU_MAX_QUEUES_PER_GROUP    8u           // 本板 cs_slot_count；内核另按 CSIF_INFO.cs_slot_count 校验
#define RKGPU_MAX_VM_BIND_OPS         1024u        // 一次 VM_BIND 的 op 数
#define RKGPU_MAX_QUEUE_SUBMITS       256u         // 一次 GROUP_SUBMIT 的 queue_submit 数
#define RKGPU_MAX_SYNC_OPS            256u         // 每个 queue_submit / vm_bind_op 的 syncs 数
#define RKGPU_MAX_SYNCOBJ_HANDLES     1024u        // 每次 SYNCOBJ_WAIT/RESET/SIGNAL/QUERY/TIMELINE_* 的句柄数
#define RKGPU_MAX_LABEL_SIZE          4096u        // 含结尾 NUL（panthor_gem.h:17 PANTHOR_BO_LABEL_MAXLEN）
#define RKGPU_BO_MAX_SIZE             0xFFFFF000ull // 单个 BO ≤ 4 GiB − 4 KiB（一个 MDL 的 ByteCount 是 ULONG）
#define RKGPU_MMAP_COOKIE_BASE        0x00010000ull // BO_MMAP_OFFSET 返回的 cookie 落在 [BASE, LIMIT)，< 2^31（Windows off_t 32 位）
#define RKGPU_MMAP_COOKIE_LIMIT       0x80000000ull
#define RKGPU_DEFAULT_USER_VA_RANGE   (1ull << 47) // VM_CREATE 的 user_va_range = 0 时（panthor 取 TASK_SIZE；这里取一半）
#define RKGPU_MAX_USER_VA_RANGE       (1ull << 47) // 本板 VA 48 位，至少留 2^47 给内核区（panthor_mmu.c:1513-1572 的算法）

// obj_array 元素的最小尺寸（panthor_drv.c:174-183 PANTHOR_UOBJ_MIN_SIZE）：stride < 最小尺寸 → EINVAL
#define RKGPU_SYNC_OP_MIN_SIZE        16u
#define RKGPU_VM_BIND_OP_MIN_SIZE     48u
#define RKGPU_QUEUE_CREATE_MIN_SIZE   8u
#define RKGPU_QUEUE_SUBMIT_MIN_SIZE   40u
#define RKGPU_BO_SYNC_OP_MIN_SIZE     24u
// DEV_QUERY 输出结构的最小尺寸（size 小于它 → EINVAL；大于内核结构时多出的部分内核清 0）
#define RKGPU_GPU_INFO_MIN_SIZE       96u          // 到 tiler_present 为止
#define RKGPU_CSIF_INFO_MIN_SIZE      24u
#define RKGPU_TIMESTAMP_INFO_MIN_SIZE 16u          // 到 current_timestamp 为止（panthor_drv.c:179）
#define RKGPU_GROUP_PRIO_INFO_MIN_SIZE 4u

// =====================================================================================================================
// 4. panthor 结构（按原样写 panthor_drm.h，Mesa 26.0.8；"用户指针"字段在 Windows 上是请求内偏移，见文件头）
// =====================================================================================================================

// DRM_PANTHOR_USER_MMIO_OFFSET_*（panthor_drm.h:68-73）：SET_USER_MMIO_OFFSET 只接受这两个值，第一版不起作用
#define RKGPU_PANTHOR_USER_MMIO_OFFSET_32BIT   (1ull << 43)
#define RKGPU_PANTHOR_USER_MMIO_OFFSET_64BIT   (1ull << 56)

struct rkgpu_panthor_obj_array {
  uint32_t stride;         // 元素大小（≥ 各自的 *_MIN_SIZE）
  uint32_t count;          // 元素个数
  uint64_t array;          // Windows：数组在请求内的偏移（8 字节对齐；count = 0 时为 0）
};

// enum drm_panthor_sync_op_flags
#define RKGPU_PANTHOR_SYNC_OP_HANDLE_TYPE_MASK              0xffu
#define RKGPU_PANTHOR_SYNC_OP_HANDLE_TYPE_SYNCOBJ           0u
#define RKGPU_PANTHOR_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ  1u
#define RKGPU_PANTHOR_SYNC_OP_WAIT                          0u
#define RKGPU_PANTHOR_SYNC_OP_SIGNAL                        0x80000000u

struct rkgpu_panthor_sync_op {
  uint32_t flags;
  uint32_t handle;         // syncobj 句柄（同一文件对象的句柄空间）
  uint64_t timeline_value; // 二值对象必须 0
};

// enum drm_panthor_dev_query_type
#define RKGPU_PANTHOR_DEV_QUERY_GPU_INFO               0u
#define RKGPU_PANTHOR_DEV_QUERY_CSIF_INFO              1u
#define RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO         2u
#define RKGPU_PANTHOR_DEV_QUERY_GROUP_PRIORITIES_INFO  3u

// enum drm_panthor_gpu_coherency
#define RKGPU_PANTHOR_GPU_COHERENCY_ACE_LITE  0u
#define RKGPU_PANTHOR_GPU_COHERENCY_ACE       1u
#define RKGPU_PANTHOR_GPU_COHERENCY_NONE      31u

struct rkgpu_panthor_gpu_info {
  uint32_t gpu_id;
  uint32_t gpu_rev;
  uint32_t csf_id;
  uint32_t l2_features;
  uint32_t tiler_features;
  uint32_t mem_features;
  uint32_t mmu_features;
  uint32_t thread_features;
  uint32_t max_threads;
  uint32_t thread_max_workgroup_size;
  uint32_t thread_max_barrier_size;
  uint32_t coherency_features;
  uint32_t texture_features[4];
  uint32_t as_present;
  uint32_t selected_coherency;
  uint64_t shader_present;
  uint64_t l2_present;
  uint64_t tiler_present;
  uint32_t core_features;
  uint32_t pad;
  uint64_t gpu_features;
};

struct rkgpu_panthor_csif_info {
  uint32_t csg_slot_count;
  uint32_t cs_slot_count;
  uint32_t cs_reg_count;
  uint32_t scoreboard_slot_count;
  uint32_t unpreserved_cs_reg_count;
  uint32_t pad;
};

struct rkgpu_panthor_timestamp_info {
  uint64_t timestamp_frequency;
  uint64_t current_timestamp;
  uint64_t timestamp_offset;
};

struct rkgpu_panthor_group_priorities_info {
  uint8_t  allowed_mask;
  uint8_t  pad[3];
};

struct rkgpu_panthor_dev_query {
  uint32_t type;           // RKGPU_PANTHOR_DEV_QUERY_*
  uint32_t size;           // pointer = 0：内核回写结构大小；否则 = 输出区字节数（≥ 该类最小尺寸）
  uint64_t pointer;        // Windows：输出区在请求内的偏移（内核写 min(size, sizeof) 字节，其余清 0）；0 = 只问大小
};

struct rkgpu_panthor_vm_create {
  uint32_t flags;          // 必须 0
  uint32_t id;             // 出
  uint64_t user_va_range;  // 入/出：用户区 [0, user_va_range)；出 = 内核区起点（panthor_drv.c:1002）
};

struct rkgpu_panthor_vm_destroy {
  uint32_t id;
  uint32_t pad;
};

// enum drm_panthor_vm_bind_op_flags
#define RKGPU_PANTHOR_VM_BIND_OP_MAP_READONLY   (1u << 0)
#define RKGPU_PANTHOR_VM_BIND_OP_MAP_NOEXEC     (1u << 1)
#define RKGPU_PANTHOR_VM_BIND_OP_MAP_UNCACHED   (1u << 2)
#define RKGPU_PANTHOR_VM_BIND_OP_TYPE_MASK      0xf0000000u
#define RKGPU_PANTHOR_VM_BIND_OP_TYPE_MAP       (0u << 28)
#define RKGPU_PANTHOR_VM_BIND_OP_TYPE_UNMAP     (1u << 28)
#define RKGPU_PANTHOR_VM_BIND_OP_TYPE_SYNC_ONLY (2u << 28)

struct rkgpu_panthor_vm_bind_op {
  uint32_t flags;
  uint32_t bo_handle;
  uint64_t bo_offset;
  uint64_t va;
  uint64_t size;
  struct rkgpu_panthor_obj_array syncs;   // 第一版（只 IMMEDIATE）必须 count = 0
};

// enum drm_panthor_vm_bind_flags
#define RKGPU_PANTHOR_VM_BIND_ASYNC   (1u << 0)  // 第一版 → RKGPU_ST_EOPNOTSUPP

struct rkgpu_panthor_vm_bind {
  uint32_t vm_id;
  uint32_t flags;
  struct rkgpu_panthor_obj_array ops;     // 失败时内核把 ops.count 回写为出错 op 的下标（panthor_drv.c:1410）
};

// enum drm_panthor_vm_state
// 驱动仅返返回 USABLE：页表归 VidMm，用户 AS 页错误只杀该 VM 的组，VM 不会变成不可用。
#define RKGPU_PANTHOR_VM_STATE_USABLE    0u
#define RKGPU_PANTHOR_VM_STATE_UNUSABLE  1u

struct rkgpu_panthor_vm_get_state {
  uint32_t vm_id;
  uint32_t state;
};

// enum drm_panthor_bo_flags
#define RKGPU_PANTHOR_BO_NO_MMAP   (1u << 0)
#define RKGPU_PANTHOR_BO_WB_MMAP   (1u << 1)     // 第一版 → EINVAL（报告 1.6 时 Mesa 不会发）

struct rkgpu_panthor_bo_create {
  uint64_t size;           // 入/出：出 = 按 4 KiB 取整后的大小
  uint32_t flags;
  uint32_t exclusive_vm_id;
  uint32_t handle;         // 出
  uint32_t pad;
};

struct rkgpu_panthor_bo_mmap_offset {
  uint32_t handle;
  uint32_t pad;
  uint64_t offset;         // 出：cookie，落在 [RKGPU_MMAP_COOKIE_BASE, RKGPU_MMAP_COOKIE_LIMIT)，4 KiB 对齐，各 BO 互不重叠
};

struct rkgpu_panthor_queue_create {
  uint8_t  priority;       // 0..15
  uint8_t  pad[3];
  uint32_t ringbuf_size;   // 4 KiB..64 KiB，2 的幂
};

// enum drm_panthor_group_priority
#define RKGPU_PANTHOR_GROUP_PRIORITY_LOW       0u
#define RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM    1u
#define RKGPU_PANTHOR_GROUP_PRIORITY_HIGH      2u   // 要 SeIncreaseBasePriorityPrivilege，不满足 → EACCES
#define RKGPU_PANTHOR_GROUP_PRIORITY_REALTIME  3u   // 第一版 → EACCES

struct rkgpu_panthor_group_create {
  struct rkgpu_panthor_obj_array queues;  // 元素 struct rkgpu_panthor_queue_create
  uint8_t  max_compute_cores;
  uint8_t  max_fragment_cores;
  uint8_t  max_tiler_cores;
  uint8_t  priority;
  uint32_t pad;
  uint64_t compute_core_mask;
  uint64_t fragment_core_mask;
  uint64_t tiler_core_mask;
  uint32_t vm_id;
  uint32_t group_handle;   // 出
};

struct rkgpu_panthor_group_destroy {
  uint32_t group_handle;
  uint32_t pad;
};

struct rkgpu_panthor_queue_submit {
  uint32_t queue_index;
  uint32_t stream_size;    // 0 = 只做同步点（stream_addr 也必须 0）
  uint64_t stream_addr;    // 64 字节对齐；stream_size 8 字节对齐
  uint32_t latest_flush;   // 缓存刷新号；bit24..30 必须 0。0 = 用户态没有取号（kmod 后端恒给 0），内核在收下提交时读
                           // LATEST_FLUSH 寄存器代取；非 0 = 用户态取的号，原样放进作业序言
  uint32_t pad;
  struct rkgpu_panthor_obj_array syncs;   // 元素 struct rkgpu_panthor_sync_op
};

struct rkgpu_panthor_group_submit {
  uint32_t group_handle;
  uint32_t pad;
  struct rkgpu_panthor_obj_array queue_submits;
};

// enum drm_panthor_group_state_flags
#define RKGPU_PANTHOR_GROUP_STATE_TIMEDOUT     (1u << 0)
#define RKGPU_PANTHOR_GROUP_STATE_FATAL_FAULT  (1u << 1)
#define RKGPU_PANTHOR_GROUP_STATE_INNOCENT     (1u << 2)

struct rkgpu_panthor_group_get_state {
  uint32_t group_handle;
  uint32_t state;          // 出
  uint32_t fatal_queues;   // 出
  uint32_t pad;
};

struct rkgpu_panthor_tiler_heap_create {
  uint32_t vm_id;
  uint32_t initial_chunk_count;
  uint32_t chunk_size;
  uint32_t max_chunks;
  uint32_t target_in_flight;
  uint32_t handle;                  // 出：进程内的 heap id，不含 vm_id（panthor 编码为 vm_id << 16 | heap_id，
                                    //     panthor_drv.c:1300；本驱动的 VM 由 Escape 的 hDevice 定位，用户态把句柄当不透明值）
  uint64_t tiler_heap_ctx_gpu_va;   // 出
  uint64_t first_heap_chunk_gpu_va; // 出
};

struct rkgpu_panthor_tiler_heap_destroy {
  uint32_t handle;
  uint32_t pad;
};

struct rkgpu_panthor_bo_set_label {
  uint32_t handle;
  uint32_t pad;
  uint64_t label;          // Windows：NUL 结尾字符串在请求内的偏移（≤ RKGPU_MAX_LABEL_SIZE）；0 = 清除标签
};

struct rkgpu_panthor_set_user_mmio_offset {
  uint64_t offset;         // 只接受 RKGPU_PANTHOR_USER_MMIO_OFFSET_32BIT/_64BIT；第一版不起作用
};

// enum drm_panthor_bo_sync_op_type
#define RKGPU_PANTHOR_BO_SYNC_CPU_CACHE_FLUSH                 0u
#define RKGPU_PANTHOR_BO_SYNC_CPU_CACHE_FLUSH_AND_INVALIDATE  1u

struct rkgpu_panthor_bo_sync_op {
  uint32_t handle;
  uint32_t type;
  uint64_t offset;
  uint64_t size;
};

struct rkgpu_panthor_bo_sync {
  struct rkgpu_panthor_obj_array ops;     // 第一版校验后空操作（全 WC 映射）
};

// enum drm_panthor_bo_extra_flags
#define RKGPU_PANTHOR_BO_IS_IMPORTED  (1u << 0)

struct rkgpu_panthor_bo_query_info {
  uint32_t handle;
  uint32_t extra_flags;    // 出：第一版恒 0
  uint32_t create_flags;   // 出
  uint32_t pad;
};

// =====================================================================================================================
// 5. DRM 核心等价物（按原样写 drm.h 的布局；handles/points 是请求内偏移）
// =====================================================================================================================

struct rkgpu_gem_close {
  uint32_t handle;
  uint32_t pad;
};

#define RKGPU_SYNCOBJ_CREATE_SIGNALED          (1u << 0)

struct rkgpu_syncobj_create {
  uint32_t handle;         // 出
  uint32_t flags;          // RKGPU_SYNCOBJ_CREATE_SIGNALED
};

struct rkgpu_syncobj_destroy {
  uint32_t handle;
  uint32_t pad;
};

struct rkgpu_syncobj_transfer {
  uint32_t src_handle;
  uint32_t dst_handle;
  uint64_t src_point;      // 0 = src 当前的 fence（时间线时 = 覆盖全部已挂点）
  uint64_t dst_point;      // 0 = 替换 dst 的二值槽；> 0 = 挂到 dst 时间线
  uint32_t flags;          // 第一版必须 0（不支持 WAIT_FOR_SUBMIT 式的 transfer）
  uint32_t pad;
};

#define RKGPU_SYNCOBJ_WAIT_FLAGS_WAIT_ALL         (1u << 0)
#define RKGPU_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT  (1u << 1)
#define RKGPU_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE   (1u << 2)
#define RKGPU_SYNCOBJ_WAIT_FLAGS_WAIT_DEADLINE    (1u << 3)  // 接受但忽略（没有调频）

// timeout_nsec：绝对时刻，时基 = QPC 换算的纳秒（QueryPerformanceCounter × 10^9 / QueryPerformanceFrequency，
// 与 Mesa 在 Windows 上的 os_time_get_nano() 同一时基；内核用 KeQueryPerformanceCounter 算同一个值）。
// INT64_MAX = 无限等；≤ 现在 = 只查一次。超时：status = RKGPU_ST_ETIME。
struct rkgpu_syncobj_wait {
  uint64_t handles;        // 偏移 → uint32_t[count_handles]
  int64_t  timeout_nsec;
  uint32_t count_handles;
  uint32_t flags;
  uint32_t first_signaled; // 出：非 WAIT_ALL 时第一个满足条件的下标
  uint32_t pad;
  uint64_t deadline_nsec;  // 忽略
};

struct rkgpu_syncobj_timeline_wait {
  uint64_t handles;        // 偏移 → uint32_t[count_handles]
  uint64_t points;         // 偏移 → uint64_t[count_handles]（二值对象传 0）
  int64_t  timeout_nsec;
  uint32_t count_handles;
  uint32_t flags;
  uint32_t first_signaled; // 出
  uint32_t pad;
  uint64_t deadline_nsec;  // 忽略
};

struct rkgpu_syncobj_array {
  uint64_t handles;        // 偏移 → uint32_t[count_handles]
  uint32_t count_handles;
  uint32_t pad;
};

#define RKGPU_SYNCOBJ_QUERY_FLAGS_LAST_SUBMITTED  (1u << 0)

struct rkgpu_syncobj_timeline_array {
  uint64_t handles;        // 偏移 → uint32_t[count_handles]
  uint64_t points;         // 偏移 → uint64_t[count_handles]（QUERY：出；TIMELINE_SIGNAL：入）
  uint32_t count_handles;
  uint32_t flags;          // QUERY：RKGPU_SYNCOBJ_QUERY_FLAGS_LAST_SUBMITTED；TIMELINE_SIGNAL：0
};

// VERSION：DRM 的 struct drm_version 带指针和 size_t，这里用定长数组（kmod 后端据此填 drmVersion）
#define RKGPU_CAP_SYNCOBJ             (1ull << 0)  // = DRM_CAP_SYNCOBJ
#define RKGPU_CAP_SYNCOBJ_TIMELINE    (1ull << 1)  // = DRM_CAP_SYNCOBJ_TIMELINE（kmod 后端的 drmGetCap 据此返回 1）
#define RKGPU_CAP_VM_BIND_ASYNC       (1ull << 2)  // 第一版不置
#define RKGPU_CAP_FLUSH_ID_PAGE       (1ull << 3)  // 第一版不置（FLUSH_ID_MAP 返返回 EOPNOTSUPP）
#define RKGPU_CAP_BO_WB_MMAP          (1ull << 4)  // 光圈段分配可按私有标志 RKG_ALLOC_PRIV_F_CPU_CACHED 报 Cached，
                                                   // CPU 映射是可缓存内存。一致性不靠 VidMm（WDK 只写"适当的时候"，
                                                   // 常驻的光圈段映射没有那个时机），而要用户态在映射边界经 0xE12
                                                   // 请内核按地址做：用户态要同时看到 RKGPU_CAP_BO_CPU_SYNC 才报
                                                   // PAN_KMOD_BO_FLAG_WB_MMAP 与带 HOST_CACHED 的内存类型
#define RKGPU_CAP_HISTORY_BUFFER      (1ull << 5)  // 历史缓冲：类型 10 报 64、格式化与分配三项都实做；用户态据此决定
                                                   // 建不建带时间标记的命令列表的历史缓冲
// 3.0 起的两个特性由系统决定是否打开。StartDevice 查询一次，系统允许时置对应的位；
// 2.7 档不查询、两位恒 0。用户态按位判断内核是否已经接上对应的 DDI（这两个特性的 DDI 在后续改动里才可能被调）。
// bit 5 留给历史缓冲（RKGPU_CAP_HISTORY_BUFFER）；下面两个能力位取 bit 6、7。
#define RKGPU_CAP_KMD_CPU_EVENT       (1ull << 6)  // 系统允许 KMD 信号 CPU 事件（DXGK_FEATURE_KMD_SIGNAL_CPU_EVENT）
#define RKGPU_CAP_SHARE_BACKING_STORE (1ull << 7)  // 系统允许共享后备存储（DXGK_FEATURE_SHARE_BACKING_STORE_WITH_KMD）
// bit 8：可按地址做缓存维护（WDDM 段 Escape 0xE12，见 §7.2）。与 RKGPU_CAP_BO_WB_MMAP 一起来：内核既然按 Cached 建
//   分配，就同时提供这条按地址维护的入口，用户态两位都看到才报可缓存映射。分开两位的理由是给旧二进制留退路——只有
//   前一位的包（2026-12 那一版）报出可缓存映射后开发板上整条 Vulkan 线出错，单看前一位不能再报。
#define RKGPU_CAP_BO_CPU_SYNC         (1ull << 8)

struct rkgpu_version {
  int32_t  version_major;      //   0 RKGPU_PANTHOR_MAJOR
  int32_t  version_minor;      //   4 RKGPU_PANTHOR_MINOR
  int32_t  version_patchlevel; //   8 0
  uint32_t uapi_abi;           //  12 RKGPU_UAPI_ABI_VERSION
  uint64_t caps;               //  16 RKGPU_CAP_*
  char     name[16];           //  24 "panthor"（NUL 结尾）
  char     date[16];           //  40 "20261008"
  char     desc[64];           //  56 "RK3588 GPU, rk3588gpu.sys (WDDM <DDI 级别的名字>)"，缺省级别 30 为 3.0
  char     driver_version[32]; // 120 与第 0 段 GET_STATE.DriverVersion 相同
};                             // 152

// 适配器私有信息（QueryAdapterInfo 类型 0 的 VERSION 子类型的载荷；类型与子类型的定义在 rk3588gpu_wddm.h）：
// struct rkgpu_version 之后追加适配器的硬件事实与适配器的 LUID，用户态在打开适配器时不建设备就能读到
// （D3D12 用户态驱动的适配器级能力回答要用硬件事实；D3D9 用户态驱动的适配器回调给不出 LUID
// [SDK: d3dumddi.h 的 D3DDDI_DEVICEFUNCS 与 D3DDDI_ADAPTERCALLBACKS]，只能从这里取）。
// Escape 0xC40 仍只回 struct rkgpu_version（码表的入出参大小是 152，不变）。
// 长度约定：驱动按调用方给的载荷空间回答——空间不小于 RKG_QAI_VERSION_BYTES（176）时写整个结构，PayloadSize = 176；
// 不小于 168 而小于 176 时写到 hw 为止，PayloadSize = 168；不小于 152 而小于 168 时只写 struct rkgpu_version，
// PayloadSize = 152（只认 152 或 168 字节的旧用户态不受影响）。读方先看应答头的 PayloadSize：不小于 168 才读 hw，不小于
// 176 才读 LUID。hw.flags 没有 RKGPU_ADAPTER_HW_F_VALID 时 gpu_id 与 shader_present 为 0（驱动还没读到硬件，例如
// StartDevice 之前）；没有 RKGPU_ADAPTER_HW_F_LUID 时两个 LUID 字段为 0（StartDevice 之前系统还没有给出 LUID）。
// 载荷在应答里从偏移 20 起，hw 在应答缓冲的偏移 172，shader_present 在 180，LUID 在 188，不按 8 对齐：按字节拷出。
#define RKGPU_ADAPTER_HW_F_VALID  0x1u   // gpu_id 与 shader_present 是从硬件读到的值
#define RKGPU_ADAPTER_HW_F_LUID   0x2u   // luid_low 与 luid_high 是系统在 StartDevice 给的 DXGK_START_INFO.AdapterLuid
// AFBC 扫描能力的两位（VOP2 只在 Cluster 窗口解 AFBC，桌面不在 Cluster 上时主表面按 AFBC 建扫不出来）。
// KNOWN = 驱动报告了下一位；没有它时 SCANOUT 的含义没有定义，用户态按缺省（AFBC 主表面只由用户态的
// 环境变量决定）。SCANOUT = 每个口的桌面窗口都是 Cluster 窗口，dwm 主表面可以按 AFBC 建。桌面窗口在
// StartDevice 里定（换窗也在那一笔里完成），用户态打开适配器在其后；重启 GPU 设备后 dwm 重新打开适配器会
// 再取一次。两位不改变结构大小。
#define RKGPU_ADAPTER_HW_F_AFBC_KNOWN   0x4u
#define RKGPU_ADAPTER_HW_F_AFBC_SCANOUT 0x8u
// 应用的可显示缓冲能不能按 AFBC 建（上面两位只管 dwm 主表面：dwm 主表面由桌面窗口扫描，应用的全屏缓冲 dwm 先放到
// 叠加平面，由池的第一层叠加窗口扫描）。OVL_KNOWN = 驱动报告了下面一位与两个字段；没有它时用户态对所有可显示
// 资源都按上面的 SCANOUT 判（旧内核的行为）。OVL_SCANOUT = 每个有叠加池的口，池的第一层叠加窗口都是 Cluster
// 窗口；没有叠加池的口（开关 Mpo = 0、池不可用或只有桌面）不设条件，那时应用缓冲只走层 0，由桌面窗口扫描。
// 池按窗口布局算、不看当前拓扑，答案在设备的整个生命期里不变。
// 有 OVL_KNOWN 没有 OVL_SCANOUT 时，OVL_PORT 字段是第一个不满足的口号，OVL_WIN 字段是它的第一层叠加窗口编号
// （驱动的 RKG_DISP_WIN_*：CLUSTER0 0、CLUSTER1 1、ESMART0 2、ESMART1 3、CLUSTER2 6、CLUSTER3 7、ESMART2 8、
// ESMART3 9）；其余情况两个字段为 0、不读。
#define RKGPU_ADAPTER_HW_F_AFBC_OVL_KNOWN   0x10u
#define RKGPU_ADAPTER_HW_F_AFBC_OVL_SCANOUT 0x20u
#define RKGPU_ADAPTER_HW_AFBC_OVL_PORT_SHIFT 6u     // bit 7..6
#define RKGPU_ADAPTER_HW_AFBC_OVL_PORT_MASK  0x3u
#define RKGPU_ADAPTER_HW_AFBC_OVL_WIN_SHIFT  8u     // bit 11..8
#define RKGPU_ADAPTER_HW_AFBC_OVL_WIN_MASK   0xFu

struct rkgpu_adapter_hw {
  uint32_t gpu_id;             //   0 GPU_ID 寄存器原值（与 DEV_QUERY 的 gpu_info.gpu_id 同值；arch 在 [31:28]）
  uint32_t flags;              //   4 RKGPU_ADAPTER_HW_F_*
  uint64_t shader_present;     //   8 着色核掩码：SHADER_PRESENT 寄存器原值（与 gpu_info.shader_present 同值）
};                             //  16

struct rkgpu_qai_version {
  struct rkgpu_version    version;   //   0 与 Escape 0xC40 的应答相同
  struct rkgpu_adapter_hw hw;        // 152 只在 PayloadSize 不小于 168 时有效
  uint32_t                luid_low;  // 168 适配器 LUID 的 LowPart；只在 PayloadSize 不小于 176 时有效
  int32_t                 luid_high; // 172 适配器 LUID 的 HighPart
};                                   // 176

// =====================================================================================================================
// 6. Windows 专有
// =====================================================================================================================

// 引擎状态（第 0 段 HwState == FW_RUNNING 之上的子状态）
#define RKGPU_ENGINE_OFF        0u   // 没启动渲染引擎：第 0 段诊断接口照旧可用；渲染 IOCTL（ENGINE 属性）→ ENODEV
#define RKGPU_ENGINE_READY      1u   // ENGINE_CTL START 之后：JOB/MMU 中断常开、看门狗在跑、可建组提交
#define RKGPU_ENGINE_RESETTING  2u   // 复位中：要求引擎 READY 的 Escape 码不等待，直接返回 RKGPU_ST_ENODEV
#define RKGPU_ENGINE_LOST       3u   // 复位失败或强制停止后仍有打开的渲染文件：所有组失效，只能 STOP 后重来

// 复位原因（rkgpu_device_info.last_reset_reason、rkgpu_engine_ctl.reason）
#define RKGPU_RESET_NONE               0u
#define RKGPU_RESET_PING_TIMEOUT       1u   // 12 s 看门狗 ping 100 ms 内无 ack（panthor_fw.c:1459）
#define RKGPU_RESET_CSG_ACK_TIMEOUT    2u   // CSG START/TERMINATE/STATUS_UPDATE 请求 100 ms 无 ack
#define RKGPU_RESET_FLUSH_TIMEOUT      3u   // 清缓存 100 ms 未完成（panthor_gpu.c:364）
#define RKGPU_RESET_AS_TIMEOUT         4u   // AS 命令（LOCK/UNLOCK/UPDATE）100 ms 未完成（panthor_mmu.c:549）
#define RKGPU_RESET_CS_UNRECOVERABLE   5u   // CS_FATAL 类型 UNRECOVERABLE（panthor_sched.c:1502）
#define RKGPU_RESET_MCU_FAULT          6u   // AS0（MCU）页错误
#define RKGPU_RESET_MANUAL             7u   // ENGINE_CTL RESET（诊断/验收用）
#define RKGPU_RESET_ENGINE             9u   // 单引擎复位：只终止有未完成包的任务组，固件不重载

struct rkgpu_device_info {
  uint32_t hw_state;           //   0 第 0 段 RK3588GPU_HW_*
  uint32_t engine_state;       //   4 RKGPU_ENGINE_*
  uint32_t gpu_id;             //   8
  uint32_t csg_slots_total;    //  12 本板 8
  uint32_t csg_slots_used;     //  16
  uint32_t user_as_total;      //  20 本板 7（AS1～AS7）
  uint32_t user_as_used;       //  24
  uint32_t render_files;       //  28 恒 0：驱动没有渲染文件对象，字段保留在应答布局里
  uint32_t groups;             //  32 全设备
  uint32_t vms;                //  36
  uint32_t syncobjs;           //  40
  uint32_t user_mappings;      //  44 含孤儿映射
  uint64_t bo_count;           //  48 用户 BO + 内核 BO
  uint64_t bo_bytes;           //  56
  uint64_t kernel_bo_bytes;    //  64 其中内核 BO（ring、接口页、挂起缓冲、heap）
  uint64_t jobs_submitted;     //  72
  uint64_t jobs_completed;     //  80
  uint64_t reset_count;        //  88
  uint32_t last_reset_reason;  //  96 RKGPU_RESET_*（8 = TDR，驱动内部用；9 = 单引擎复位）
  uint32_t watchdog_ms;        // 100 看门狗周期，固定 12000（WatchdogMs 没有注册表读取路径）
  uint32_t job_timeout_ms;     // 104 作业超时（缺省 5000，注册表 Parameters\JobTimeoutMs 可调）
  uint32_t orphan_mappings;    // 108 创建进程已不在、还没回收的用户映射数
  uint64_t engine_reset_count; // 112 单引擎复位成功次数（取自保留字段的第一个，结构大小不变）
  uint64_t reserved[7];        // 120
};                             // 176

#define RKGPU_PROT_READ    0x1u    // 与 POSIX PROT_READ 同值
#define RKGPU_PROT_WRITE   0x2u    // 与 POSIX PROT_WRITE 同值

// BO_MMAP：kmod 后端的 mmap(NULL, size, prot, MAP_SHARED, fd, offset)。必须由打开文件的进程调用；映射是 Normal-NC（MmWriteCombined），
// 不可执行。第一版只支持整个 BO：offset == cookie、size == BO 大小。
struct rkgpu_bo_mmap {
  uint64_t offset;         //  0 入：BO_MMAP_OFFSET 给的 cookie（+ BO 内偏移，第一版必须 0）
  uint64_t size;           //  8 入：字节，4 KiB 倍数
  uint32_t prot;           // 16 入：RKGPU_PROT_*（只读映射第一版也按读写映射建）
  uint32_t flags;          // 20 入：0
  uint64_t user_va;        // 24 出
};                         // 32

// BO_MUNMAP：kmod 后端的 munmap(addr, size)。地址必须是本文件建的映射起点，size 等于建立时的大小。
struct rkgpu_bo_munmap {
  uint64_t user_va;        //  0
  uint64_t size;           //  8
};                         // 16

// FLUSH_ID_MAP：把 GPU 的 LATEST_FLUSH_ID 寄存器页（GPU 基址 + 0x10000）只读映射给用户。不实现 → EOPNOTSUPP：
// GPU 断电期间这一页不可读，panthor 靠缺页处理把映射换成替身页，Windows 的用户映射没有对应的机制。kmod 后端的刷新号
// 恒给 0，由内核在收下提交时代取（见 rkgpu_panthor_queue_submit.latest_flush）。
struct rkgpu_flush_id_map {
  uint64_t user_va;        //  0 出
  uint32_t flags;          //  8 0
  uint32_t pad;            // 12
};                         // 16

#define RKGPU_ENGINE_OP_START   1u   // FW_RUNNING + OFF → READY
#define RKGPU_ENGINE_OP_STOP    2u   // READY/LOST → OFF（所有组失效）
#define RKGPU_ENGINE_OP_RESET   3u   // READY → RESETTING → READY（手动复位，所有组失效）
#define RKGPU_ENGINE_F_FORCE    0x1u // STOP：只进日志；STOP 不论是否带它都先杀掉所有组再停

struct rkgpu_engine_ctl {
  uint32_t op;             //  0 RKGPU_ENGINE_OP_*
  uint32_t flags;          //  4 RKGPU_ENGINE_F_*
  uint32_t timeout_ms;     //  8 START/STOP/RESET：0 或 > 4000 一律按 4000（RKGPU_ESC_ENGINE_CTL_MAX_MS）；DEFER_FATAL：1..500
  uint32_t reason;         // 12 出：RESET 后 = RKGPU_RESET_MANUAL；其余 0
  uint32_t engine_state;   // 16 出：操作结束时的 RKGPU_ENGINE_*
  uint32_t hw_state;       // 20 出：第 0 段 HwState
  uint64_t elapsed_us;     // 24 出
};                         // 32

// =====================================================================================================================
// 7. 呈现 GPU 拷贝的登记载荷（渲染类 Escape 0xC41）
// =====================================================================================================================

// 码：渲染段里 0xC40（VERSION）之后的一个号（rk3588gpu_wddm.h 的码表）。
// 缓冲：rkgpu_esc_hdr 信封 + 本结构（第 1 段风格：入出同一块，args_size = sizeof 本结构）。
// 用途：用户态驱动把预先编好的两段拷贝模板流登记给交帧用的那个上下文；内核记下副本，每帧交帧时往 DMA 缓冲写
//   参数块与 CALL。只有普通上下文能登记；长度 0 表示清除。内核的 Escape 码表已有这一行（渲染段，48 字节入/出）。
#define RKGPU_FN_PRESENT_BLT_REG     0xC41u

#define RKG_PRESENT_BLT_REG_MAGIC    0x50424752u   // 'PBRG'（内存里的 4 个字节是 'R','G','B','P'）
#define RKG_PRESENT_BLT_REG_VERSION  1u            // 第 1 版：只有普通与红蓝交换两段模板流（内核照收）
#define RKG_PRESENT_BLT_REG_VERSION_2 2u           // 第 2 版：Reserved 复用为第 3 段"10 位转换"模板流的长度
#define RKG_PRESENT_BLT_GROUP_MIN    4u            // 每组调用数下限：一个调用拷 16 字节，4 个调用正好一行 16 像素
#define RKG_PRESENT_BLT_GROUP_MAX    1024u         // 每组调用数上限（Mali 的计算工作组最多 1024 个调用）
#define RKG_PRESENT_BLT_TEMPLATE_MAX 0x1000u       // 一段模板流的字节数上限：4 KiB

// 10 位色深源格式：DXGI_FORMAT_R10G10B10A2_UNORM 的分配记录里存 D3DDDIFMT_A2B10G10R10（31）——
// surfdesc.h 的 RkgSurfDxgiToD3dddi 按布局等价转换（DXGI 字里 R 在低 10 位，A2B10G10R10 同一排列）。
// 这一族源配 10 位目的用普通模板，配 8 位目的用转换模板。
#define RKG_PRESENT_BLT_FMT_10BIT    31u           // D3DDDIFMT_A2B10G10R10

// 第 2 版的转换模板流放在哪：与普通、红蓝交换两段同在一页分配里，紧跟交换模板流之后、按 64 字节对齐
// （用户态 PresentKit 的排版逐项 64 字节对齐、长度向上取整到 64 的倍数）。
// 载荷装不下第三个 64 位地址，内核按这条式子派生：转换模板流地址 = SwapVa + align64(SwapSize)。
#define RKG_PRESENT_BLT_TEMPLATE_ALIGN 64u

// 参数块偏移 48 的 Reserved[0] 写目的表面的字节序：转换模板按它决定写 B,G,R,A 还是 R,G,B,A。
// 目的格式 21 / 22（BGRA 族）与 10 位目的（用普通模板，不读这一项）写 0，87 / 88（RGBA 族）写 1。
#define RKG_PRESENT_BLT_ORDER_BGRA   0u
#define RKG_PRESENT_BLT_ORDER_RGBA   1u

// 每帧命令流的寄存器约定，不改变本结构的布局：
//   * 参数块地址放 AddrReg:AddrReg+1。AddrReg = cs_reg_count − unpreserved_cs_reg_count，本板是 92:93；模板流只读这一对。
//   * CALL 的目标地址放 16:17。模板流把这一对用作 COMPUTE.SPD_0，进入后先写完整值、再由 RUN_COMPUTE 读取，
//     所以内核先装模板地址不会扩大模板原本修改的应用寄存器集合。
//   * CALL 的长度放 ValReg = AddrReg + 2，本板是 94；模板流不访问它。另一个保留寄存器 95 仍不用。
#define RKG_PRESENT_BLT_CALL_ADDR_REG 16u          // CALL 目标地址寄存器对 16:17；长度寄存器仍由 CSIF 算，不写死

typedef struct _RKG_PRESENT_BLT_REG {
  uint32_t Magic;         //  0 RKG_PRESENT_BLT_REG_MAGIC
  uint16_t Version;       //  4 RKG_PRESENT_BLT_REG_VERSION（1）或 RKG_PRESENT_BLT_REG_VERSION_2（2）
  uint16_t SrcFormat;     //  6 源后备缓冲的 D3DDDIFMT_*：21 / 22（内存序 BGRA）、87 / 88（内存序 RGBA）；
                          //    第 2 版另收 31（A2B10G10R10，10 位色深，配转换模板）
  uint32_t Flags;         //  8 保留；必须 0，非 0 拒（模板的选择只由两块表面的格式定）
  uint32_t GroupSize;     // 12 一个工作组的调用数：4～1024 且是 4 的倍数
  uint32_t QueueIndex;    // 16 模板流登记在哪条队列：必须小于该上下文的 QueueCount（只用于核对与日志）
  uint32_t TemplateSize;  // 20 普通模板流的字节数：1～RKG_PRESENT_BLT_TEMPLATE_MAX
  uint32_t SwapSize;      // 24 红蓝交换模板流的字节数：1～TEMPLATE_MAX
  uint32_t Reserved;      // 28 第 1 版必须 0；第 2 版 = 第 3 段"10 位转换"模板流的字节数（1～TEMPLATE_MAX），
                          //    该段的地址不占字段，按 RKG_PRESENT_BLT_TEMPLATE_ALIGN 派生（见上面的常量说明）
  uint64_t TemplateVa;    // 32 普通模板流的 GPU VA（非 0；在本进程地址空间里已映射，内核不核映射）
  uint64_t SwapVa;        // 40 红蓝交换模板流的 GPU VA（非 0）；第 2 版的转换模板流按它加对齐长度派生
} RKG_PRESENT_BLT_REG;    // 48 B（第 2 版不改布局，Escape 码表的 48 字节入/出不动）

// =====================================================================================================================
// 7.1 呈现时长的查询载荷（渲染类 Escape 0xC42）
// =====================================================================================================================

// 码：渲染段里 0xC41（呈现 BLT 模板登记）之后的一个号（rk3588gpu_wddm.h 的码表）。
// 缓冲：rkgpu_esc_hdr 信封 + 本结构（第 1 段风格：入出同一块，args_size = sizeof 本结构 = 24）。
// 用途：用户态驱动只有源号，时序与链路能力只在内核。内核按本源每个目标的链路能力与正在扫的名义时序回答两个最接近的
//   可达时长；码返回成功时两个出参都为 0 表示按名义帧长（不支持时 Reason 非 0）。版本不是 1、源号大于 2 按信封的
//   参数错误拒绝。三个用户态驱动只转发，发不出或被拒时自己返回 0/0（见模块文档的呈现时长一节）。
#define RKGPU_FN_PRESENT_DURATION_QUERY     0xC42u

#define RKG_PRESENT_DURATION_QUERY_VERSION  1u   // 第 1 版：源号、想要的时长与两个回答

typedef struct _RKG_PRESENT_DURATION_QUERY {
  uint32_t Version;                //  0 入 RKG_PRESENT_DURATION_QUERY_VERSION（1）
  uint32_t VidPnSourceId;          //  4 入 源号：0、1 是两个 HDMI 口，2 是 DP
  uint32_t DesiredPresentDuration; //  8 入 想要的一帧时长（100 ns）：0 = 缺省刷新率，0xFFFFFFFF 按 0 处理
  uint32_t ClosestSmallerDuration; // 12 出 不大于 DesiredPresentDuration 的最大可达时长（没有为 0）
  uint32_t ClosestLargerDuration;  // 16 出 不小于 DesiredPresentDuration 的最小可达时长（没有为 0）
  uint32_t Reason;                 // 20 出 0 = 支持；其余是原因码（dispout_vrr.h 的 RKG_PDUR_REASON_*）
} RKG_PRESENT_DURATION_QUERY;      // 24 B

// =====================================================================================================================
// 7.2 可缓存分配的按地址缓存维护（WDDM 段 Escape 0xE12）
// =====================================================================================================================

// 码：WDDM 段 0xE11（VIDEO_UNITS）之后的一个号（rk3588gpu_wddm.h 的码表，属性 RKGPU_ESCF_RENDER）。
// 缓冲：rkgpu_esc_hdr 信封 + 本结构（第 1 段风格：入出同一块，args_size = sizeof 本结构 = 16）。
// 为什么需要这一条：光圈段上按 RKG_ALLOC_PRIV_F_CPU_CACHED 建的分配报 DXGK_ALLOCATIONINFOFLAGS.Cached，后备存储因此
//   是写回（WB）内存，D3DKMTLock2 给的 CPU 映射可缓存。这块内存与 GPU 不一致（qai.c 报 CacheCoherentMemorySupported
//   = 0），CPU 写下的脏行必须在 GPU 读之前写回内存、GPU 写下的内容必须在 CPU 读之前失效。WDK 只写缓存分配在非一致段
//   上由"视频内存管理器在适当的时候"清处理器缓存，没有写那些时机；光圈段的光标是常驻的（一次映射活到分配销毁），
//   锁与换页那些时机都不发生在提交边界上，开发板上视频解码首帧就读到旧内容。所以由用户态在
//   映射边界请内核按地址做，位置与 Linux 上 panthor 把 DRM_IOCTL_PANTHOR_BO_SYNC 交给内核同一处。
// 做法：内核对 [Va, Va+Bytes) 先 MmProbeAndLockPages 按写访问锁住（页可换出，锁住之后地址才稳定；只读页拒、写时
//   复制页先成私有页，共享的映像页清不到），再对锁住的页按
//   KeInvalidateRangeAllCaches 做一次 flush + invalidate（文档：返回前每个处理器的缓存都已清完并置无效），最后解锁。
//   用户态只给地址与长度，不给分配句柄：地址是它自己映射里的那一段，内核在本调用者的进程上下文里核对。
// 限制：来宾不发（属性不带 RKGPU_ESCF_GUEST）。理由是载荷是调用者进程的用户态地址，只有宿主进程的地址能在本机内核
//   里核对；0xC40 VERSION 同样不带这一位，来宾读不到 caps，因此来宾的用户态也不会报可缓存映射（两份结论一致）。
#define RKGPU_FN_BO_CPU_SYNC                0xE12u

#define RKGPU_BO_CPU_SYNC_OP_CLEAN           0u   // CPU 写 → 设备读：脏行写回内存（clean + invalidate）
#define RKGPU_BO_CPU_SYNC_OP_CLEAN_INVALIDATE 1u  // 设备写 → CPU 读：同上，并把读侧可能留下的旧行失效
#define RKGPU_BO_CPU_SYNC_MAX_BYTES          (4u << 20)   // 一次最多 4 MiB；更长的一段由用户态分段发（每条一页以上）

typedef struct _RKG_BO_CPU_SYNC {
  uint64_t Va;      //  0 入 这一段在调用者进程里的用户态地址（不要求页对齐）
  uint32_t Bytes;   //  8 入 字节数 1..RKGPU_BO_CPU_SYNC_MAX_BYTES
  uint32_t Op;      // 12 入 RKGPU_BO_CPU_SYNC_OP_*
} RKG_BO_CPU_SYNC;  // 16 B

// =====================================================================================================================
// 8. 布局断言（与 Mesa 26.0.8 panthor_drm.h / drm.h 的自然对齐布局一致）
// =====================================================================================================================

RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_obj_array) == 16, "obj_array");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_sync_op) == 16, "sync_op");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_gpu_info) == 112, "gpu_info");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_panthor_gpu_info, texture_features) == 48, "gpu_info.texture_features");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_panthor_gpu_info, shader_present) == 72, "gpu_info.shader_present");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_panthor_gpu_info, core_features) == RKGPU_GPU_INFO_MIN_SIZE, "gpu_info min");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_panthor_gpu_info, gpu_features) == 104, "gpu_info.gpu_features");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_csif_info) == 24, "csif_info");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_timestamp_info) == 24, "timestamp_info");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_group_priorities_info) == 4, "group_priorities_info");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_dev_query) == 16, "dev_query");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_vm_create) == 16, "vm_create");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_vm_destroy) == 8, "vm_destroy");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_vm_bind_op) == 48, "vm_bind_op");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_panthor_vm_bind_op, syncs) == 32, "vm_bind_op.syncs");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_vm_bind) == 24, "vm_bind");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_vm_get_state) == 8, "vm_get_state");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_bo_create) == 24, "bo_create");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_bo_mmap_offset) == 16, "bo_mmap_offset");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_queue_create) == 8, "queue_create");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_group_create) == 56, "group_create");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_panthor_group_create, compute_core_mask) == 24, "group_create.compute_core_mask");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_panthor_group_create, vm_id) == 48, "group_create.vm_id");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_group_destroy) == 8, "group_destroy");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_queue_submit) == 40, "queue_submit");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_panthor_queue_submit, syncs) == 24, "queue_submit.syncs");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_group_submit) == 24, "group_submit");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_group_get_state) == 16, "group_get_state");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_tiler_heap_create) == 40, "tiler_heap_create");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_panthor_tiler_heap_create, tiler_heap_ctx_gpu_va) == 24, "tiler_heap_create.ctx");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_tiler_heap_destroy) == 8, "tiler_heap_destroy");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_bo_set_label) == 16, "bo_set_label");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_set_user_mmio_offset) == 8, "set_user_mmio_offset");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_bo_sync_op) == 24, "bo_sync_op");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_bo_sync) == 16, "bo_sync");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_panthor_bo_query_info) == 16, "bo_query_info");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_gem_close) == 8, "gem_close");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_syncobj_create) == 8, "syncobj_create");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_syncobj_destroy) == 8, "syncobj_destroy");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_syncobj_transfer) == 32, "syncobj_transfer");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_syncobj_wait) == 40, "syncobj_wait");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_syncobj_wait, first_signaled) == 24, "syncobj_wait.first_signaled");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_syncobj_timeline_wait) == 48, "syncobj_timeline_wait");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_syncobj_timeline_wait, first_signaled) == 32, "timeline_wait.first_signaled");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_syncobj_array) == 16, "syncobj_array");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_syncobj_timeline_array) == 24, "syncobj_timeline_array");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_version) == 152, "version");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_adapter_hw) == 16, "adapter_hw");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_adapter_hw, shader_present) == 8, "adapter_hw.shader_present");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_qai_version) == 176, "qai_version");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_qai_version, hw) == 152, "qai_version.hw");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_qai_version, luid_low) == 168, "qai_version.luid_low");
RKGPU_STATIC_ASSERT(offsetof(struct rkgpu_qai_version, luid_high) == 172, "qai_version.luid_high");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_device_info) == 176, "device_info");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_bo_mmap) == 32, "bo_mmap");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_bo_munmap) == 16, "bo_munmap");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_flush_id_map) == 16, "flush_id_map");
RKGPU_STATIC_ASSERT(sizeof(struct rkgpu_engine_ctl) == 32, "engine_ctl");
RKGPU_STATIC_ASSERT(sizeof(RKG_PRESENT_BLT_REG) == 48, "present_blt_reg");
RKGPU_STATIC_ASSERT(offsetof(RKG_PRESENT_BLT_REG, GroupSize) == 12, "present_blt_reg.GroupSize");
RKGPU_STATIC_ASSERT(offsetof(RKG_PRESENT_BLT_REG, Reserved) == 28, "present_blt_reg.Reserved");
RKGPU_STATIC_ASSERT(offsetof(RKG_PRESENT_BLT_REG, TemplateVa) == 32, "present_blt_reg.TemplateVa");
RKGPU_STATIC_ASSERT(offsetof(RKG_PRESENT_BLT_REG, SwapVa) == 40, "present_blt_reg.SwapVa");
RKGPU_STATIC_ASSERT(RKG_PRESENT_BLT_REG_MAGIC == 0x50424752u, "'PBRG' multi-char value");
RKGPU_STATIC_ASSERT(RKG_PRESENT_BLT_REG_VERSION == 1u && RKG_PRESENT_BLT_REG_VERSION_2 == 2u, "present_blt_reg versions 1 and 2");
RKGPU_STATIC_ASSERT(RKG_PRESENT_BLT_FMT_10BIT == 31u && RKG_PRESENT_BLT_FMT_10BIT != 21u && RKG_PRESENT_BLT_FMT_10BIT != 87u,
                    "present_blt_reg 10-bit source format is A2B10G10R10 (31)");
RKGPU_STATIC_ASSERT(RKG_PRESENT_BLT_TEMPLATE_ALIGN == 64u && (RKG_PRESENT_BLT_TEMPLATE_ALIGN & (RKG_PRESENT_BLT_TEMPLATE_ALIGN - 1u)) == 0u,
                    "present_blt_reg template alignment 64 is a power of two");
RKGPU_STATIC_ASSERT(RKG_PRESENT_BLT_ORDER_BGRA == 0u && RKG_PRESENT_BLT_ORDER_RGBA == 1u, "present_blt params byte-order words");
RKGPU_STATIC_ASSERT(sizeof(RKG_PRESENT_DURATION_QUERY) == 24, "present_duration_query");
RKGPU_STATIC_ASSERT(offsetof(RKG_PRESENT_DURATION_QUERY, VidPnSourceId) == 4, "present_duration_query.VidPnSourceId");
RKGPU_STATIC_ASSERT(offsetof(RKG_PRESENT_DURATION_QUERY, DesiredPresentDuration) == 8,
                    "present_duration_query.DesiredPresentDuration");
RKGPU_STATIC_ASSERT(offsetof(RKG_PRESENT_DURATION_QUERY, ClosestSmallerDuration) == 12,
                    "present_duration_query.ClosestSmallerDuration");
RKGPU_STATIC_ASSERT(offsetof(RKG_PRESENT_DURATION_QUERY, ClosestLargerDuration) == 16,
                    "present_duration_query.ClosestLargerDuration");
RKGPU_STATIC_ASSERT(offsetof(RKG_PRESENT_DURATION_QUERY, Reason) == 20, "present_duration_query.Reason");
RKGPU_STATIC_ASSERT(RKGPU_FN_PRESENT_DURATION_QUERY == 0xC42u && RKG_PRESENT_DURATION_QUERY_VERSION == 1u,
                    "present duration query code and version");
RKGPU_STATIC_ASSERT(sizeof(RKG_BO_CPU_SYNC) == 16, "bo_cpu_sync");
RKGPU_STATIC_ASSERT(offsetof(RKG_BO_CPU_SYNC, Bytes) == 8, "bo_cpu_sync.Bytes");
RKGPU_STATIC_ASSERT(offsetof(RKG_BO_CPU_SYNC, Op) == 12, "bo_cpu_sync.Op");
RKGPU_STATIC_ASSERT(RKGPU_FN_BO_CPU_SYNC == 0xE12u, "bo_cpu_sync code");
RKGPU_STATIC_ASSERT(RKGPU_BO_CPU_SYNC_OP_CLEAN == 0u && RKGPU_BO_CPU_SYNC_OP_CLEAN_INVALIDATE == 1u,
                    "bo_cpu_sync ops");
RKGPU_STATIC_ASSERT((RKGPU_BO_CPU_SYNC_MAX_BYTES & (RKGPU_BO_CPU_SYNC_MAX_BYTES - 1u)) == 0u,
                    "bo_cpu_sync max bytes is a power of two");

// 与 Mesa 的头逐字段对照：kmod 后端（以及 test/hosttest1.c）先包含 Mesa 的 panthor_drm.h 再包含本文件时自动核对
#if defined(_PANTHOR_DRM_H_)
RKGPU_STATIC_ASSERT(sizeof(struct drm_panthor_gpu_info) == sizeof(struct rkgpu_panthor_gpu_info), "mesa gpu_info");
RKGPU_STATIC_ASSERT(sizeof(struct drm_panthor_vm_bind_op) == sizeof(struct rkgpu_panthor_vm_bind_op), "mesa vm_bind_op");
RKGPU_STATIC_ASSERT(sizeof(struct drm_panthor_group_create) == sizeof(struct rkgpu_panthor_group_create), "mesa group_create");
RKGPU_STATIC_ASSERT(sizeof(struct drm_panthor_queue_submit) == sizeof(struct rkgpu_panthor_queue_submit), "mesa queue_submit");
RKGPU_STATIC_ASSERT(sizeof(struct drm_panthor_tiler_heap_create) == sizeof(struct rkgpu_panthor_tiler_heap_create), "mesa heap_create");
RKGPU_STATIC_ASSERT(sizeof(struct drm_panthor_timestamp_info) == sizeof(struct rkgpu_panthor_timestamp_info), "mesa timestamp_info");
RKGPU_STATIC_ASSERT(DRM_PANTHOR_BO_QUERY_INFO == RKGPU_PANTHOR_BO_QUERY_INFO, "mesa ioctl id");
RKGPU_STATIC_ASSERT((uint32_t)DRM_PANTHOR_SYNC_OP_SIGNAL == RKGPU_PANTHOR_SYNC_OP_SIGNAL, "mesa sync_op signal");
RKGPU_STATIC_ASSERT((uint32_t)DRM_PANTHOR_VM_BIND_OP_TYPE_SYNC_ONLY == RKGPU_PANTHOR_VM_BIND_OP_TYPE_SYNC_ONLY, "mesa sync_only");
#endif
#if defined(_DRM_H_)
RKGPU_STATIC_ASSERT(sizeof(struct drm_syncobj_wait) == sizeof(struct rkgpu_syncobj_wait), "drm syncobj_wait");
RKGPU_STATIC_ASSERT(sizeof(struct drm_syncobj_timeline_wait) == sizeof(struct rkgpu_syncobj_timeline_wait), "drm timeline_wait");
RKGPU_STATIC_ASSERT(sizeof(struct drm_syncobj_transfer) == sizeof(struct rkgpu_syncobj_transfer), "drm transfer");
RKGPU_STATIC_ASSERT(sizeof(struct drm_syncobj_timeline_array) == sizeof(struct rkgpu_syncobj_timeline_array), "drm timeline_array");
RKGPU_STATIC_ASSERT(DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE == RKGPU_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE, "drm wait_available");
#endif

// 内核态：结果码与 ntstatus.h 的名字一致（包含了 ntstatus.h 才核对）
#if defined(_KERNEL_MODE) && defined(STATUS_INVALID_PARAMETER)
RKGPU_STATIC_ASSERT((uint32_t)RKGPU_ST_EINVAL == (uint32_t)STATUS_INVALID_PARAMETER, "st einval");
RKGPU_STATIC_ASSERT((uint32_t)RKGPU_ST_ENOENT == (uint32_t)STATUS_NOT_FOUND, "st enoent");
RKGPU_STATIC_ASSERT((uint32_t)RKGPU_ST_EBUSY == (uint32_t)STATUS_DEVICE_BUSY, "st ebusy");
RKGPU_STATIC_ASSERT((uint32_t)RKGPU_ST_ETIME == (uint32_t)STATUS_TIMEOUT, "st etime");
RKGPU_STATIC_ASSERT((uint32_t)RKGPU_ST_ENODEV == (uint32_t)STATUS_INVALID_DEVICE_STATE, "st enodev");
RKGPU_STATIC_ASSERT((uint32_t)RKGPU_ST_EIO == (uint32_t)STATUS_DEVICE_HARDWARE_ERROR, "st eio");
RKGPU_STATIC_ASSERT((uint32_t)RKGPU_IRP_ST_REVISION_MISMATCH == (uint32_t)STATUS_REVISION_MISMATCH, "st revision");
#endif

#if defined(__cplusplus)
}
#endif
