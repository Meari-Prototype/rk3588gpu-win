// hosttest1.c：渲染类 Escape 参数与视频 Escape 布局的主机自测——H1 uapi 布局对照（与 mesa 26.0.8 panthor_drm.h 逐结构、逐字段）、H2 扁平化嵌套数据解析（ureq.c）、VID-ENG-SFMT 视频提交格式、VID-PLAT-DIAG state layout、probe layout 与 result layout。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 范围：H1 uapi 布局对照、H2 ureq.c、VID-ENG-SFMT 与 VID-PLAT-DIAG 的 state layout、probe layout、result layout；其余组在 test/core/test_*.c（见 docs/testing/host/kmd-unit/testing.md）。与 hosttest.c 分开编，run.ps1 都跑。
// 编译（MSVC x64，见 run.ps1）：
//   cl /nologo /W4 /WX /utf-8 /I test\compat /I driver test\hosttest1.c driver\ureq.c
//   test\compat\drm.h 是最小 drm.h 替身（mesa 的 drm.h MSVC 编不过）；驱动的 ureq.c 原样参与编译。
// 输出：每项一行 "  ok  ..." / "  FAIL ..."，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；退出码 = 失败项数。
//
// 下面 H2 一节手抄的 drm.h 结构（gem_close、syncobj_*）取自 mesa 26.0.8 的 include/drm-uapi/drm.h
// （SPDX MIT；Copyright 1999 Precision Insight, Inc., Cedar Park, Texas.；Copyright 2000 VA Linux Systems, Inc.,
// Sunnyvale, California.），仅用来对照 rk3588gpu_uapi.h 的布局。
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>

#include "drm.h"            // test\compat 替身
#include "panthor_drm.h"    // test\compat（mesa 26.0.8 include/drm-uapi 原样副本）
#include "rk3588gpu_uapi.h" // 先包含了 panthor_drm.h：头文件里 "#if defined(_PANTHOR_DRM_H_)" 那段对照断言也一起编
#include "ureq.h"
#include "rk3588gpu_wddm.h"   // driver：视频上下文与视频提交的私有数据

static int gFail;
static int gCount;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  gCount++;
  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (!Ok) {
    gFail++;
  }
}

// =====================================================================================================================
// H1. uapi 布局
// =====================================================================================================================

#define MSIZE(t, f)  sizeof(((t *)0)->f)

// 结构尺寸 + 每个字段的偏移与宽度
#define SZ(n)        Check(sizeof(struct rkgpu_panthor_##n) == sizeof(struct drm_panthor_##n), \
                           "size  %-28s rkgpu %3u  mesa %3u", #n, (unsigned)sizeof(struct rkgpu_panthor_##n), \
                           (unsigned)sizeof(struct drm_panthor_##n))
#define FO(n, f)     Check(offsetof(struct rkgpu_panthor_##n, f) == offsetof(struct drm_panthor_##n, f) && \
                           MSIZE(struct rkgpu_panthor_##n, f) == MSIZE(struct drm_panthor_##n, f), \
                           "field %-28s %-26s off %3u/%3u size %u/%u", #n, #f, \
                           (unsigned)offsetof(struct rkgpu_panthor_##n, f), (unsigned)offsetof(struct drm_panthor_##n, f), \
                           (unsigned)MSIZE(struct rkgpu_panthor_##n, f), (unsigned)MSIZE(struct drm_panthor_##n, f))

static void
H1PanthorStructs (void)
{
  int Before = gCount;

  printf("H1.1 panthor structs vs Mesa 26.0.8 panthor_drm.h\n");
  SZ(obj_array);       FO(obj_array, stride); FO(obj_array, count); FO(obj_array, array);
  SZ(sync_op);         FO(sync_op, flags); FO(sync_op, handle); FO(sync_op, timeline_value);
  SZ(gpu_info);
  FO(gpu_info, gpu_id); FO(gpu_info, gpu_rev); FO(gpu_info, csf_id); FO(gpu_info, l2_features);
  FO(gpu_info, tiler_features); FO(gpu_info, mem_features); FO(gpu_info, mmu_features); FO(gpu_info, thread_features);
  FO(gpu_info, max_threads); FO(gpu_info, thread_max_workgroup_size); FO(gpu_info, thread_max_barrier_size);
  FO(gpu_info, coherency_features); FO(gpu_info, texture_features); FO(gpu_info, as_present);
  FO(gpu_info, selected_coherency); FO(gpu_info, shader_present); FO(gpu_info, l2_present); FO(gpu_info, tiler_present);
  FO(gpu_info, core_features); FO(gpu_info, pad); FO(gpu_info, gpu_features);
  SZ(csif_info);
  FO(csif_info, csg_slot_count); FO(csif_info, cs_slot_count); FO(csif_info, cs_reg_count);
  FO(csif_info, scoreboard_slot_count); FO(csif_info, unpreserved_cs_reg_count); FO(csif_info, pad);
  SZ(timestamp_info);  FO(timestamp_info, timestamp_frequency); FO(timestamp_info, current_timestamp);
  FO(timestamp_info, timestamp_offset);
  SZ(group_priorities_info); FO(group_priorities_info, allowed_mask); FO(group_priorities_info, pad);
  SZ(dev_query);       FO(dev_query, type); FO(dev_query, size); FO(dev_query, pointer);
  SZ(vm_create);       FO(vm_create, flags); FO(vm_create, id); FO(vm_create, user_va_range);
  SZ(vm_destroy);      FO(vm_destroy, id); FO(vm_destroy, pad);
  SZ(vm_bind_op);      FO(vm_bind_op, flags); FO(vm_bind_op, bo_handle); FO(vm_bind_op, bo_offset); FO(vm_bind_op, va);
  FO(vm_bind_op, size); FO(vm_bind_op, syncs);
  SZ(vm_bind);         FO(vm_bind, vm_id); FO(vm_bind, flags); FO(vm_bind, ops);
  SZ(vm_get_state);    FO(vm_get_state, vm_id); FO(vm_get_state, state);
  SZ(bo_create);       FO(bo_create, size); FO(bo_create, flags); FO(bo_create, exclusive_vm_id); FO(bo_create, handle);
  FO(bo_create, pad);
  SZ(bo_mmap_offset);  FO(bo_mmap_offset, handle); FO(bo_mmap_offset, pad); FO(bo_mmap_offset, offset);
  SZ(queue_create);    FO(queue_create, priority); FO(queue_create, pad); FO(queue_create, ringbuf_size);
  SZ(group_create);    FO(group_create, queues); FO(group_create, max_compute_cores); FO(group_create, max_fragment_cores);
  FO(group_create, max_tiler_cores); FO(group_create, priority); FO(group_create, pad); FO(group_create, compute_core_mask);
  FO(group_create, fragment_core_mask); FO(group_create, tiler_core_mask); FO(group_create, vm_id);
  FO(group_create, group_handle);
  SZ(group_destroy);   FO(group_destroy, group_handle); FO(group_destroy, pad);
  SZ(queue_submit);    FO(queue_submit, queue_index); FO(queue_submit, stream_size); FO(queue_submit, stream_addr);
  FO(queue_submit, latest_flush); FO(queue_submit, pad); FO(queue_submit, syncs);
  SZ(group_submit);    FO(group_submit, group_handle); FO(group_submit, pad); FO(group_submit, queue_submits);
  SZ(group_get_state); FO(group_get_state, group_handle); FO(group_get_state, state); FO(group_get_state, fatal_queues);
  FO(group_get_state, pad);
  SZ(tiler_heap_create); FO(tiler_heap_create, vm_id); FO(tiler_heap_create, initial_chunk_count);
  FO(tiler_heap_create, chunk_size); FO(tiler_heap_create, max_chunks); FO(tiler_heap_create, target_in_flight);
  FO(tiler_heap_create, handle); FO(tiler_heap_create, tiler_heap_ctx_gpu_va); FO(tiler_heap_create, first_heap_chunk_gpu_va);
  SZ(tiler_heap_destroy); FO(tiler_heap_destroy, handle); FO(tiler_heap_destroy, pad);
  SZ(bo_set_label);    FO(bo_set_label, handle); FO(bo_set_label, pad); FO(bo_set_label, label);
  SZ(set_user_mmio_offset); FO(set_user_mmio_offset, offset);
  SZ(bo_sync_op);      FO(bo_sync_op, handle); FO(bo_sync_op, type); FO(bo_sync_op, offset); FO(bo_sync_op, size);
  SZ(bo_sync);         FO(bo_sync, ops);
  SZ(bo_query_info);   FO(bo_query_info, handle); FO(bo_query_info, extra_flags); FO(bo_query_info, create_flags);
  FO(bo_query_info, pad);
  printf("H1.1: %d checks (27 structs)\n", gCount - Before);
}

// ---- drm.h 部分（手抄，见文件头） ------------------------------------------------------------------------------------
struct h1_drm_gem_close            { __u32 handle; __u32 pad; };
struct h1_drm_syncobj_create       { __u32 handle; __u32 flags; };
struct h1_drm_syncobj_destroy      { __u32 handle; __u32 pad; };
struct h1_drm_syncobj_transfer     { __u32 src_handle; __u32 dst_handle; __u64 src_point; __u64 dst_point; __u32 flags; __u32 pad; };
struct h1_drm_syncobj_wait         { __u64 handles; __s64 timeout_nsec; __u32 count_handles; __u32 flags; __u32 first_signaled;
                                     __u32 pad; __u64 deadline_nsec; };
struct h1_drm_syncobj_timeline_wait { __u64 handles; __u64 points; __s64 timeout_nsec; __u32 count_handles; __u32 flags;
                                      __u32 first_signaled; __u32 pad; __u64 deadline_nsec; };
struct h1_drm_syncobj_array        { __u64 handles; __u32 count_handles; __u32 pad; };
struct h1_drm_syncobj_timeline_array { __u64 handles; __u64 points; __u32 count_handles; __u32 flags; };

#define DSZ(r, d)     Check(sizeof(struct r) == sizeof(struct d), "size  %-28s rkgpu %3u  drm.h %3u", #r, \
                            (unsigned)sizeof(struct r), (unsigned)sizeof(struct d))
#define DFO(r, d, f)  Check(offsetof(struct r, f) == offsetof(struct d, f) && MSIZE(struct r, f) == MSIZE(struct d, f), \
                            "field %-28s %-26s off %3u/%3u", #r, #f, (unsigned)offsetof(struct r, f), (unsigned)offsetof(struct d, f))

static void
H1DrmStructs (void)
{
  int Before = gCount;

  printf("H1.2 DRM core structs vs drm.h (hand-copied)\n");
  DSZ(rkgpu_gem_close, h1_drm_gem_close); DFO(rkgpu_gem_close, h1_drm_gem_close, handle);
  DFO(rkgpu_gem_close, h1_drm_gem_close, pad);
  DSZ(rkgpu_syncobj_create, h1_drm_syncobj_create); DFO(rkgpu_syncobj_create, h1_drm_syncobj_create, handle);
  DFO(rkgpu_syncobj_create, h1_drm_syncobj_create, flags);
  DSZ(rkgpu_syncobj_destroy, h1_drm_syncobj_destroy); DFO(rkgpu_syncobj_destroy, h1_drm_syncobj_destroy, handle);
  DSZ(rkgpu_syncobj_transfer, h1_drm_syncobj_transfer);
  DFO(rkgpu_syncobj_transfer, h1_drm_syncobj_transfer, src_handle); DFO(rkgpu_syncobj_transfer, h1_drm_syncobj_transfer, dst_handle);
  DFO(rkgpu_syncobj_transfer, h1_drm_syncobj_transfer, src_point); DFO(rkgpu_syncobj_transfer, h1_drm_syncobj_transfer, dst_point);
  DFO(rkgpu_syncobj_transfer, h1_drm_syncobj_transfer, flags); DFO(rkgpu_syncobj_transfer, h1_drm_syncobj_transfer, pad);
  DSZ(rkgpu_syncobj_wait, h1_drm_syncobj_wait);
  DFO(rkgpu_syncobj_wait, h1_drm_syncobj_wait, handles); DFO(rkgpu_syncobj_wait, h1_drm_syncobj_wait, timeout_nsec);
  DFO(rkgpu_syncobj_wait, h1_drm_syncobj_wait, count_handles); DFO(rkgpu_syncobj_wait, h1_drm_syncobj_wait, flags);
  DFO(rkgpu_syncobj_wait, h1_drm_syncobj_wait, first_signaled); DFO(rkgpu_syncobj_wait, h1_drm_syncobj_wait, deadline_nsec);
  DSZ(rkgpu_syncobj_timeline_wait, h1_drm_syncobj_timeline_wait);
  DFO(rkgpu_syncobj_timeline_wait, h1_drm_syncobj_timeline_wait, handles);
  DFO(rkgpu_syncobj_timeline_wait, h1_drm_syncobj_timeline_wait, points);
  DFO(rkgpu_syncobj_timeline_wait, h1_drm_syncobj_timeline_wait, timeout_nsec);
  DFO(rkgpu_syncobj_timeline_wait, h1_drm_syncobj_timeline_wait, count_handles);
  DFO(rkgpu_syncobj_timeline_wait, h1_drm_syncobj_timeline_wait, flags);
  DFO(rkgpu_syncobj_timeline_wait, h1_drm_syncobj_timeline_wait, first_signaled);
  DFO(rkgpu_syncobj_timeline_wait, h1_drm_syncobj_timeline_wait, deadline_nsec);
  DSZ(rkgpu_syncobj_array, h1_drm_syncobj_array); DFO(rkgpu_syncobj_array, h1_drm_syncobj_array, handles);
  DFO(rkgpu_syncobj_array, h1_drm_syncobj_array, count_handles);
  DSZ(rkgpu_syncobj_timeline_array, h1_drm_syncobj_timeline_array);
  DFO(rkgpu_syncobj_timeline_array, h1_drm_syncobj_timeline_array, handles);
  DFO(rkgpu_syncobj_timeline_array, h1_drm_syncobj_timeline_array, points);
  DFO(rkgpu_syncobj_timeline_array, h1_drm_syncobj_timeline_array, count_handles);
  DFO(rkgpu_syncobj_timeline_array, h1_drm_syncobj_timeline_array, flags);
  // drm.h 的常量（同一处手抄）
  Check(RKGPU_SYNCOBJ_CREATE_SIGNALED == (1u << 0) && RKGPU_SYNCOBJ_WAIT_FLAGS_WAIT_ALL == (1u << 0) &&
        RKGPU_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT == (1u << 1) && RKGPU_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE == (1u << 2) &&
        RKGPU_SYNCOBJ_WAIT_FLAGS_WAIT_DEADLINE == (1u << 3) && RKGPU_SYNCOBJ_QUERY_FLAGS_LAST_SUBMITTED == (1u << 0),
        "drm.h syncobj flag values");
  printf("H1.2: %d checks\n", gCount - Before);
}

// ---- 常量（enum / flags）与 mesa 相等 --------------------------------------------------------------------------------
#define EQ(r, d)  Check((unsigned long long)(r) == (unsigned long long)(d), "const %-52s = 0x%llx", #r, (unsigned long long)(r))

static void
H1Constants (void)
{
  int Before = gCount;

  printf("H1.3 constants vs panthor_drm.h\n");
  EQ(RKGPU_PANTHOR_DEV_QUERY, DRM_PANTHOR_DEV_QUERY);           EQ(RKGPU_PANTHOR_VM_CREATE, DRM_PANTHOR_VM_CREATE);
  EQ(RKGPU_PANTHOR_VM_DESTROY, DRM_PANTHOR_VM_DESTROY);         EQ(RKGPU_PANTHOR_VM_BIND, DRM_PANTHOR_VM_BIND);
  EQ(RKGPU_PANTHOR_VM_GET_STATE, DRM_PANTHOR_VM_GET_STATE);     EQ(RKGPU_PANTHOR_BO_CREATE, DRM_PANTHOR_BO_CREATE);
  EQ(RKGPU_PANTHOR_BO_MMAP_OFFSET, DRM_PANTHOR_BO_MMAP_OFFSET); EQ(RKGPU_PANTHOR_GROUP_CREATE, DRM_PANTHOR_GROUP_CREATE);
  EQ(RKGPU_PANTHOR_GROUP_DESTROY, DRM_PANTHOR_GROUP_DESTROY);   EQ(RKGPU_PANTHOR_GROUP_SUBMIT, DRM_PANTHOR_GROUP_SUBMIT);
  EQ(RKGPU_PANTHOR_GROUP_GET_STATE, DRM_PANTHOR_GROUP_GET_STATE);
  EQ(RKGPU_PANTHOR_TILER_HEAP_CREATE, DRM_PANTHOR_TILER_HEAP_CREATE);
  EQ(RKGPU_PANTHOR_TILER_HEAP_DESTROY, DRM_PANTHOR_TILER_HEAP_DESTROY);
  EQ(RKGPU_PANTHOR_BO_SET_LABEL, DRM_PANTHOR_BO_SET_LABEL);
  EQ(RKGPU_PANTHOR_SET_USER_MMIO_OFFSET, DRM_PANTHOR_SET_USER_MMIO_OFFSET);
  EQ(RKGPU_PANTHOR_BO_SYNC, DRM_PANTHOR_BO_SYNC);               EQ(RKGPU_PANTHOR_BO_QUERY_INFO, DRM_PANTHOR_BO_QUERY_INFO);
  EQ(RKGPU_DRM_COMMAND_BASE, DRM_COMMAND_BASE);
  EQ(RKGPU_PANTHOR_USER_MMIO_OFFSET_32BIT, DRM_PANTHOR_USER_MMIO_OFFSET_32BIT);
  EQ(RKGPU_PANTHOR_USER_MMIO_OFFSET_64BIT, DRM_PANTHOR_USER_MMIO_OFFSET_64BIT);
  EQ(RKGPU_PANTHOR_SYNC_OP_HANDLE_TYPE_MASK, DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_MASK);
  EQ(RKGPU_PANTHOR_SYNC_OP_HANDLE_TYPE_SYNCOBJ, DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_SYNCOBJ);
  EQ(RKGPU_PANTHOR_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ, DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ);
  EQ(RKGPU_PANTHOR_SYNC_OP_WAIT, DRM_PANTHOR_SYNC_OP_WAIT);     EQ(RKGPU_PANTHOR_SYNC_OP_SIGNAL, (unsigned)DRM_PANTHOR_SYNC_OP_SIGNAL);
  EQ(RKGPU_PANTHOR_DEV_QUERY_GPU_INFO, DRM_PANTHOR_DEV_QUERY_GPU_INFO);
  EQ(RKGPU_PANTHOR_DEV_QUERY_CSIF_INFO, DRM_PANTHOR_DEV_QUERY_CSIF_INFO);
  EQ(RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO, DRM_PANTHOR_DEV_QUERY_TIMESTAMP_INFO);
  EQ(RKGPU_PANTHOR_DEV_QUERY_GROUP_PRIORITIES_INFO, DRM_PANTHOR_DEV_QUERY_GROUP_PRIORITIES_INFO);
  EQ(RKGPU_PANTHOR_GPU_COHERENCY_ACE_LITE, DRM_PANTHOR_GPU_COHERENCY_ACE_LITE);
  EQ(RKGPU_PANTHOR_GPU_COHERENCY_ACE, DRM_PANTHOR_GPU_COHERENCY_ACE);
  EQ(RKGPU_PANTHOR_GPU_COHERENCY_NONE, DRM_PANTHOR_GPU_COHERENCY_NONE);
  EQ(RKGPU_PANTHOR_VM_BIND_OP_MAP_READONLY, DRM_PANTHOR_VM_BIND_OP_MAP_READONLY);
  EQ(RKGPU_PANTHOR_VM_BIND_OP_MAP_NOEXEC, DRM_PANTHOR_VM_BIND_OP_MAP_NOEXEC);
  EQ(RKGPU_PANTHOR_VM_BIND_OP_MAP_UNCACHED, DRM_PANTHOR_VM_BIND_OP_MAP_UNCACHED);
  EQ(RKGPU_PANTHOR_VM_BIND_OP_TYPE_MASK, (unsigned)DRM_PANTHOR_VM_BIND_OP_TYPE_MASK);
  EQ(RKGPU_PANTHOR_VM_BIND_OP_TYPE_MAP, DRM_PANTHOR_VM_BIND_OP_TYPE_MAP);
  EQ(RKGPU_PANTHOR_VM_BIND_OP_TYPE_UNMAP, DRM_PANTHOR_VM_BIND_OP_TYPE_UNMAP);
  EQ(RKGPU_PANTHOR_VM_BIND_OP_TYPE_SYNC_ONLY, DRM_PANTHOR_VM_BIND_OP_TYPE_SYNC_ONLY);
  EQ(RKGPU_PANTHOR_VM_BIND_ASYNC, DRM_PANTHOR_VM_BIND_ASYNC);
  EQ(RKGPU_PANTHOR_VM_STATE_USABLE, DRM_PANTHOR_VM_STATE_USABLE);
  EQ(RKGPU_PANTHOR_VM_STATE_UNUSABLE, DRM_PANTHOR_VM_STATE_UNUSABLE);
  EQ(RKGPU_PANTHOR_BO_NO_MMAP, DRM_PANTHOR_BO_NO_MMAP);         EQ(RKGPU_PANTHOR_BO_WB_MMAP, DRM_PANTHOR_BO_WB_MMAP);
  EQ(RKGPU_PANTHOR_GROUP_PRIORITY_LOW, PANTHOR_GROUP_PRIORITY_LOW);
  EQ(RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM, PANTHOR_GROUP_PRIORITY_MEDIUM);
  EQ(RKGPU_PANTHOR_GROUP_PRIORITY_HIGH, PANTHOR_GROUP_PRIORITY_HIGH);
  EQ(RKGPU_PANTHOR_GROUP_PRIORITY_REALTIME, PANTHOR_GROUP_PRIORITY_REALTIME);
  EQ(RKGPU_PANTHOR_GROUP_STATE_TIMEDOUT, DRM_PANTHOR_GROUP_STATE_TIMEDOUT);
  EQ(RKGPU_PANTHOR_GROUP_STATE_FATAL_FAULT, DRM_PANTHOR_GROUP_STATE_FATAL_FAULT);
  EQ(RKGPU_PANTHOR_GROUP_STATE_INNOCENT, DRM_PANTHOR_GROUP_STATE_INNOCENT);
  EQ(RKGPU_PANTHOR_BO_SYNC_CPU_CACHE_FLUSH, DRM_PANTHOR_BO_SYNC_CPU_CACHE_FLUSH);
  EQ(RKGPU_PANTHOR_BO_SYNC_CPU_CACHE_FLUSH_AND_INVALIDATE, DRM_PANTHOR_BO_SYNC_CPU_CACHE_FLUSH_AND_INVALIDATE);
  EQ(RKGPU_PANTHOR_BO_IS_IMPORTED, DRM_PANTHOR_BO_IS_IMPORTED);
  // 最小尺寸 = panthor_drv.c PANTHOR_UOBJ_DECL 的"最后一个必选字段"末尾
  EQ(RKGPU_SYNC_OP_MIN_SIZE, offsetof(struct drm_panthor_sync_op, timeline_value) + 8);
  EQ(RKGPU_VM_BIND_OP_MIN_SIZE, offsetof(struct drm_panthor_vm_bind_op, syncs) + sizeof(struct drm_panthor_obj_array));
  EQ(RKGPU_QUEUE_CREATE_MIN_SIZE, offsetof(struct drm_panthor_queue_create, ringbuf_size) + 4);
  EQ(RKGPU_QUEUE_SUBMIT_MIN_SIZE, offsetof(struct drm_panthor_queue_submit, syncs) + sizeof(struct drm_panthor_obj_array));
  EQ(RKGPU_BO_SYNC_OP_MIN_SIZE, offsetof(struct drm_panthor_bo_sync_op, size) + 8);
  EQ(RKGPU_GPU_INFO_MIN_SIZE, offsetof(struct drm_panthor_gpu_info, tiler_present) + 8);
  EQ(RKGPU_CSIF_INFO_MIN_SIZE, offsetof(struct drm_panthor_csif_info, pad) + 4);
  EQ(RKGPU_TIMESTAMP_INFO_MIN_SIZE, offsetof(struct drm_panthor_timestamp_info, current_timestamp) + 8);
  EQ(RKGPU_GROUP_PRIO_INFO_MIN_SIZE, offsetof(struct drm_panthor_group_priorities_info, pad) + 3);
  printf("H1.3: %d checks\n", gCount - Before);
}

// ---- rkgpu_status_to_errno 全表 ------------------------------------------------------------------------------------------
static void
H1Errno (void)
{
  static const struct { unsigned St; int Errno; const char *Name; } T[] = {
    { RKGPU_ST_OK, 0, "OK" },               { RKGPU_ST_EPERM, EPERM, "EPERM" },       { RKGPU_ST_ENOENT, ENOENT, "ENOENT" },
    { RKGPU_ST_EINTR, EINTR, "EINTR" },     { RKGPU_ST_E2BIG, E2BIG, "E2BIG" },       { RKGPU_ST_ENOMEM, ENOMEM, "ENOMEM" },
    { RKGPU_ST_EACCES, EACCES, "EACCES" },  { RKGPU_ST_EFAULT, EFAULT, "EFAULT" },    { RKGPU_ST_EBUSY, EBUSY, "EBUSY" },
    { RKGPU_ST_ENODEV, ENODEV, "ENODEV" },  { RKGPU_ST_EINVAL, EINVAL, "EINVAL" },    { RKGPU_ST_ENOSPC, ENOSPC, "ENOSPC" },
    { RKGPU_ST_ETIME, ETIME, "ETIME" },     { RKGPU_ST_EOPNOTSUPP, EOPNOTSUPP, "EOPNOTSUPP" },
    { RKGPU_ST_ECANCELED, ECANCELED, "ECANCELED" }, { RKGPU_ST_EIO, EIO, "EIO" },
    { 0xC0000001u, EIO, "unknown (STATUS_UNSUCCESSFUL) -> EIO" }, { 0x12345678u, EIO, "unknown -> EIO" },
  };
  int      Before = gCount;
  unsigned i, j;
  int      Dup = 0;

  printf("H1.5 rkgpu_status_to_errno\n");
  for (i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
    int E = rkgpu_status_to_errno((int32_t)T[i].St);
    Check(E == T[i].Errno, "status 0x%08X -> errno %d (%s)", T[i].St, E, T[i].Name);
  }
  for (i = 0; i < 16; i++) {                       // 16 个已定义的码互不相同
    for (j = 0; j < i; j++) {
      if (T[i].St == T[j].St) {
        Dup++;
      }
    }
  }
  Check(Dup == 0, "RKGPU_ST_* values distinct");
  printf("H1.5: %d checks\n", gCount - Before);
}

// =====================================================================================================================
// H2. ureq.c
// =====================================================================================================================

#define ST(x)  ((int32_t)(x))

static uint64_t gBufStore[(RKGPU_ESC_MAX_SIZE + 64) / 8];   // 8 字节对齐的 Escape 缓冲

// 在 gBufStore 里做一个已通过分发层校验的 Escape 缓冲：total = Total，args_size = Args
static uint8_t *
MkReq (uint32_t Total, uint32_t Args)
{
  rkgpu_esc_hdr *H = (rkgpu_esc_hdr *)gBufStore;

  memset(gBufStore, 0, (size_t)Total + 64 > sizeof(gBufStore) ? sizeof(gBufStore) : (size_t)Total + 64);
  H->magic = RKGPU_ESC_MAGIC;
  H->abi = RKGPU_WDDM_ABI_VERSION;
  H->total_size = Total;
  H->args_size = Args;
  H->user_tag = 0x1122334455667788ull;
  return (uint8_t *)gBufStore;
}

// 视图：escape.c 的分发层校验信封之后用 UreqInit 建视图，数据区从 32 + args_size 起
static void
H2View (void)
{
  UREQ     R;
  uint8_t *B;
  int      Before = gCount;

  printf("H2.1 view over a validated escape buffer (UreqInit)\n");
  B = MkReq(64, 16);
  UreqInit(&R, B, 64, 16);
  Check(R.Buf == B && R.Size == 64 && R.DataStart == 48,
        "64-byte buffer, args 16: data starts at 48");
  B = MkReq(32, 0);
  UreqInit(&R, B, 32, 0);
  Check(R.DataStart == 32, "minimum 32-byte buffer (args 0): data starts at 32");
  printf("H2.1: %d checks\n", gCount - Before);
}

static void
H2Ranges (void)
{
  UREQ      R;
  uint8_t  *B = MkReq(256, 16);           // 数据区 [48, 256)
  void     *P;
  int       Before = gCount;

  printf("H2.2 nested ranges (UreqRange)\n");
  UreqInit(&R, B, 256, 16);
  Check(UreqRange(&R, 48, 208, &P) == 0 && P == B + 48, "whole data area [48, 256): ok");
  Check(UreqRange(&R, 256, 0, &P) == 0, "empty range at the end: ok");
  Check(UreqRange(&R, 40, 8, &P) == ST(RKGPU_ST_EFAULT) && P == NULL, "offset inside the top-level args -> EFAULT");
  Check(UreqRange(&R, 0, 8, &P) == ST(RKGPU_ST_EFAULT), "offset 0 (envelope) -> EFAULT");
  Check(UreqRange(&R, 52, 8, &P) == ST(RKGPU_ST_EFAULT), "offset not 8-byte aligned -> EFAULT");
  Check(UreqRange(&R, 248, 16, &P) == ST(RKGPU_ST_EFAULT), "range past the end -> EFAULT");
  Check(UreqRange(&R, 264, 0, &P) == ST(RKGPU_ST_EFAULT), "offset past the end -> EFAULT");
  Check(UreqRange(&R, 0xFFFFFFFFFFFFFFF8ull, 16, &P) == ST(RKGPU_ST_EFAULT), "offset + size wraps around -> EFAULT");
  Check(UreqRange(&R, 56, 0xFFFFFFFFFFFFFFF0ull, &P) == ST(RKGPU_ST_EFAULT), "huge size -> EFAULT");
  printf("H2.2: %d checks\n", gCount - Before);
}

static void
H2Objects (void)
{
  UREQ                                R;
  uint8_t                            *B = MkReq(512, 16);   // dev_query 尺寸；数据区 [48, 512)
  struct rkgpu_panthor_gpu_info       Gi;
  struct rkgpu_panthor_timestamp_info Ts;
  uint8_t                            *Out = B + 64;
  int                                 Before = gCount;
  unsigned                            i;
  int                                 Ok;

  printf("H2.4 output / input objects (panthor_set_uobj / copy_struct_from_user)\n");
  UreqInit(&R, B, 512, 16);
  memset(&Gi, 0x5A, sizeof(Gi));
  memset(Out, 0xEE, 200);
  Check(UreqSetObj(&R, 64, 112, RKGPU_GPU_INFO_MIN_SIZE, &Gi, sizeof(Gi)) == 0 && memcmp(Out, &Gi, 112) == 0 && Out[112] == 0xEE,
        "user size == kernel size: whole struct written, nothing beyond");
  memset(Out, 0xEE, 200);
  Check(UreqSetObj(&R, 64, 96, RKGPU_GPU_INFO_MIN_SIZE, &Gi, sizeof(Gi)) == 0 && memcmp(Out, &Gi, 96) == 0 && Out[96] == 0xEE,
        "user size 96 (minimum): first 96 bytes, rest of the request untouched");
  memset(Out, 0xEE, 200);
  Ok = UreqSetObj(&R, 64, 136, RKGPU_GPU_INFO_MIN_SIZE, &Gi, sizeof(Gi)) == 0 && memcmp(Out, &Gi, 112) == 0;
  for (i = 112; i < 136; i++) {
    Ok = Ok && Out[i] == 0;
  }
  Check(Ok && Out[136] == 0xEE, "user size 136 > kernel 112: extra 24 bytes cleared");
  Check(UreqSetObj(&R, 64, 95, RKGPU_GPU_INFO_MIN_SIZE, &Gi, sizeof(Gi)) == ST(RKGPU_ST_EINVAL), "user size < minimum -> EINVAL");
  Check(UreqSetObj(&R, 32, 95, RKGPU_GPU_INFO_MIN_SIZE, &Gi, sizeof(Gi)) == ST(RKGPU_ST_EINVAL),
        "size check comes before the range check (EINVAL)");
  Check(UreqSetObj(&R, 448, 112, RKGPU_GPU_INFO_MIN_SIZE, &Gi, sizeof(Gi)) == ST(RKGPU_ST_EFAULT), "output past the end -> EFAULT");
  Check(UreqSetObj(&R, 36, 4, 4, &Gi, 4) == ST(RKGPU_ST_EFAULT), "output inside the top-level args -> EFAULT");
  // TIMESTAMP_INFO 输入：copy_struct_from_user
  memset(Out, 0, 64);
  ((uint64_t *)Out)[0] = 11; ((uint64_t *)Out)[1] = 22; ((uint64_t *)Out)[2] = 33;
  memset(&Ts, 0xFF, sizeof(Ts));
  Check(UreqGetObj(&R, 64, 24, &Ts, sizeof(Ts)) == 0 && Ts.timestamp_frequency == 11 && Ts.timestamp_offset == 33,
        "input same size: copied");
  memset(&Ts, 0xFF, sizeof(Ts));
  Check(UreqGetObj(&R, 64, 16, &Ts, sizeof(Ts)) == 0 && Ts.current_timestamp == 22 && Ts.timestamp_offset == 0,
        "input 16 < 24: copied 16, kernel zero-fills the rest");
  Check(UreqGetObj(&R, 64, 32, &Ts, sizeof(Ts)) == 0, "input 32 > 24 with zero tail: ok");
  Out[31] = 1;
  Check(UreqGetObj(&R, 64, 32, &Ts, sizeof(Ts)) == ST(RKGPU_ST_E2BIG), "input 32 > 24 with non-zero tail -> E2BIG");
  Check(UreqGetObj(&R, 504, 24, &Ts, sizeof(Ts)) == ST(RKGPU_ST_EFAULT), "input past the end -> EFAULT");
  printf("H2.4: %d checks\n", gCount - Before);
}

// =====================================================================================================================
// VID-ENG-SFMT 视频提交格式
//   两处私有数据的长度与每个字段的偏移、八个 magic 的两两不等、条目数组的下标与地址换算、头按 16 字节读出的取值。
//   结构、magic 与编译期断言在 driver\rk3588gpu_wddm.h 的视频上下文与视频提交私有数据结构中（布局不成立时那个头
//   编译不过，所以这里仅核对运行期取值）。
//   布局与语义见 [VID-ENG-SFMT]。
// =====================================================================================================================

#define H64SZ(t)     ((unsigned)sizeof(t))
#define H64OFF(t, f) ((unsigned)offsetof(t, f))

static void
H64VideoSubmitFormat (void)
{
  // 八个 magic 的期望值（前六个是其他 Escape 的既有值）
  static const struct { uint32_t Magic; const char *Name; } M[8] = {
    { 0x514B4752u, "'QKGR' QAI" },      { 0x414B4752u, "'AKGR' alloc" },   { 0x584B4752u, "'XKGR' 3D ctx" },
    { 0x534B4752u, "'SKGR' 3D sub" },   { 0x544B4752u, "'TKGR' surf" },    { 0x484B4752u, "'HKGR' hwq" },
    { 0x564B4752u, "'VKGR' vid ctx" },  { 0x574B4752u, "'WKGR' vid sub" },
  };
  RKG_VID_CTX_PRIV    Ctx;
  RKG_VID_SUB_PRIV    Sub;
  RKG_VID_SUB_PRIV_VEPU580 Enc;
  RKG_VID_REG_ENTRY  *E;
  uint8_t            *Raw = (uint8_t *)&Sub;
  uint8_t            *ERaw = (uint8_t *)&Enc;
  uint8_t            *Craw = (uint8_t *)&Ctx;
  unsigned            i, j;
  uint16_t            U16;
  uint32_t            U32;
  int                 Dup = 0;
  int                 Before = gCount;

  // ---- VID-ENG-SFMT.1 两个结构的长度与字段偏移 -------------------------------------------------------------------------------
  printf("VID-ENG-SFMT.1 private-data layouts (driver/rk3588gpu_wddm.h section 21)\n");
  Check(H64SZ(RKG_VID_CTX_PRIV) == 16 && H64OFF(RKG_VID_CTX_PRIV, Magic) == 0 && H64OFF(RKG_VID_CTX_PRIV, Version) == 4 &&
        H64OFF(RKG_VID_CTX_PRIV, Unit) == 6 && H64OFF(RKG_VID_CTX_PRIV, Flags) == 8 && H64OFF(RKG_VID_CTX_PRIV, Reserved) == 12,
        "RKG_VID_CTX_PRIV %u bytes: Magic 0, Version 4, Unit 6, Flags 8, Reserved 12",
        H64SZ(RKG_VID_CTX_PRIV));
  Check(H64SZ(RKG_VID_REG_ENTRY) == 8 && H64OFF(RKG_VID_REG_ENTRY, Reg) == 0 && H64OFF(RKG_VID_REG_ENTRY, Flags) == 2 &&
        H64OFF(RKG_VID_REG_ENTRY, Value) == 4,
        "RKG_VID_REG_ENTRY %u bytes: Reg 0, Flags 2, Value 4", H64SZ(RKG_VID_REG_ENTRY));
  Check(H64SZ(RKG_VID_SUB_PRIV) == 3088, "RKG_VID_SUB_PRIV %u bytes (16 + 384 x 8)", H64SZ(RKG_VID_SUB_PRIV));
  Check(H64OFF(RKG_VID_SUB_PRIV, Magic) == 0 && H64OFF(RKG_VID_SUB_PRIV, Version) == 4 && H64OFF(RKG_VID_SUB_PRIV, Unit) == 6 &&
        H64OFF(RKG_VID_SUB_PRIV, Format) == 8 && H64OFF(RKG_VID_SUB_PRIV, Count) == 10 && H64OFF(RKG_VID_SUB_PRIV, Flags) == 12 &&
        H64OFF(RKG_VID_SUB_PRIV, Entry) == 16,
        "header 16 bytes in order: Magic 0, Version 4, Unit 6, Format 8, Count 10, Flags 12; Entry at 16");
  Check(RKG_VID_SUB_MAX_ENTRIES == 384 && H64OFF(RKG_VID_SUB_PRIV, Entry) + RKG_VID_SUB_MAX_ENTRIES * H64SZ(RKG_VID_REG_ENTRY) ==
        H64SZ(RKG_VID_SUB_PRIV),
        "entry limit %u: the array is exactly 3072 bytes, nothing left over", RKG_VID_SUB_MAX_ENTRIES);
  Check(H64SZ(((RKG_VID_SUB_PRIV *)0)->Entry) == 3072, "Entry[384] is %u bytes", H64SZ(((RKG_VID_SUB_PRIV *)0)->Entry));
  Check(RKG_VID_CTX_PRIV_VERSION == 1 && RKG_VID_SUB_PRIV_VERSION == 1, "both versions are 1");
  Check(RKG_VID_SUB_UNIT_VDPU381 == 1 && RKG_VID_SUB_FMT_H264 == 1,
        "unit 1 (VDPU381) and format 1 (H.264) keep the values they had before the encoder was added");
  Check(RKG_VID_REG_BASE == 0 && RKG_VID_REG_LIMIT == 0x458, "writable window 0x%03x..0x%03x", RKG_VID_REG_BASE, RKG_VID_REG_LIMIT);

  // ---- VID-ENG-SFMT.2 magic 与条目标志位 ------------------------------------------------------------------------------------
  printf("VID-ENG-SFMT.2 magics and entry flags\n");
  Check(RKG_VID_CTX_PRIV_MAGIC == 0x564B4752u, "RKG_VID_CTX_PRIV_MAGIC = 0x%08X ('VKGR')", (unsigned)RKG_VID_CTX_PRIV_MAGIC);
  Check(RKG_VID_SUB_PRIV_MAGIC == 0x574B4752u, "RKG_VID_SUB_PRIV_MAGIC = 0x%08X ('WKGR')", (unsigned)RKG_VID_SUB_PRIV_MAGIC);
  for (i = 0; i < 8; i++) {
    for (j = 0; j < i; j++) {
      if (M[i].Magic == M[j].Magic) {
        Dup++;
      }
    }
  }
  Check(Dup == 0, "eight private-data magics are pairwise distinct (%d collisions)", Dup);
  Check(M[6].Magic == (uint32_t)RKG_VID_CTX_PRIV_MAGIC && M[7].Magic == (uint32_t)RKG_VID_SUB_PRIV_MAGIC,
        "the two video magics are the values in the magic table");
  Check(RKG_VID_REG_F_IOVA == 0x0001u && (RKG_VID_REG_F_IOVA | RKG_VID_REG_F_RSVD) == 0xFFFFu,
        "entry flags: bit0 = IOVA, bits 1..15 reserved (0x%04X / 0x%04X)", RKG_VID_REG_F_IOVA, RKG_VID_REG_F_RSVD);

  // ---- VID-ENG-SFMT.3 条目下标与地址换算 ------------------------------------------------------------------------------------
  // 内核按 Entry + 16 + i * 8 取第 i 条；第 384 条落在结构之外（偏移 3088 = sizeof），由校验按上限拒绝。
  printf("VID-ENG-SFMT.3 entry indexing and byte offsets\n");
  memset(&Sub, 0, sizeof(Sub));
  Sub.Magic = RKG_VID_SUB_PRIV_MAGIC;
  Sub.Version = RKG_VID_SUB_PRIV_VERSION;
  Sub.Unit = RKG_VID_SUB_UNIT_VDPU381;
  Sub.Format = RKG_VID_SUB_FMT_H264;
  Sub.Count = RKG_VID_SUB_MAX_ENTRIES;
  Sub.Entry[0].Reg = 0x020;   Sub.Entry[0].Flags = 0;                     Sub.Entry[0].Value = 0x00000100;
  Sub.Entry[1].Reg = 0x200;   Sub.Entry[1].Flags = RKG_VID_REG_F_IOVA;    Sub.Entry[1].Value = 0x004BF000;   // 示例值：与影子页表的用例同一组 4 GiB 以下的地址
  Sub.Entry[383].Reg = 0x458; Sub.Entry[383].Flags = 0;                   Sub.Entry[383].Value = 0xDEADBEEF;
  Check((unsigned)((const uint8_t *)&Sub.Entry[0] - Raw) == 16, "entry 0 sits at byte %u",
        (unsigned)((const uint8_t *)&Sub.Entry[0] - Raw));
  Check((unsigned)((const uint8_t *)&Sub.Entry[383] - Raw) == 16 + 383 * 8 &&
        (unsigned)((const uint8_t *)&Sub.Entry[383] - Raw) == 3080,
        "entry 383 sits at byte %u (16 + 383 x 8 = 3080)", (unsigned)((const uint8_t *)&Sub.Entry[383] - Raw));
  Check(16 + 384 * 8 == (unsigned)sizeof(Sub), "entry 384 would start at byte %u = sizeof, i.e. outside the struct", (unsigned)(16 + 384 * 8));
  E = (RKG_VID_REG_ENTRY *)(Raw + 16 + 383 * 8);          // 与内核的走法一致：基址 + 偏移
  Check(E->Reg == 0x458 && E->Value == 0xDEADBEEF, "raw read at 3080 gives entry 383 (Reg 0x%03X, Value 0x%08X)", E->Reg, E->Value);
  E = (RKG_VID_REG_ENTRY *)(Raw + H64OFF(RKG_VID_SUB_PRIV, Entry) + 1 * sizeof(RKG_VID_REG_ENTRY));
  Check(E->Reg == 0x200 && E->Flags == RKG_VID_REG_F_IOVA && E->Value == 0x004BF000,
        "raw read at 24 gives entry 1 with the IOVA flag (Reg 0x%03X, Flags 0x%04X, Value 0x%06X)", E->Reg, E->Flags, E->Value);

  // ---- VID-ENG-SFMT.4 头按 16 字节读出 --------------------------------------------------------------------------------------
  // 用户态按字节填、内核按结构读：小端下 magic 在 0..3、版本在 4..5、单元在 6..7、格式在 8..9、条目数在 10..11、
  // 标志在 12..15。下面按裸字节取一遍，核对与字段读法一致。
  printf("VID-ENG-SFMT.4 header bytes\n");
  memcpy(&U32, Raw + 0, 4);   Check(U32 == 0x574B4752u, "bytes 0..3 (LE) = 0x%08X ('WKGR')", U32);
  memcpy(&U16, Raw + 4, 2);   Check(U16 == 1, "bytes 4..5 = version %u", U16);
  memcpy(&U16, Raw + 6, 2);   Check(U16 == 1, "bytes 6..7 = unit %u", U16);
  memcpy(&U16, Raw + 8, 2);   Check(U16 == 1, "bytes 8..9 = format %u", U16);
  memcpy(&U16, Raw + 10, 2);  Check(U16 == 384, "bytes 10..11 = count %u", U16);
  memcpy(&U32, Raw + 12, 4);  Check(U32 == 0, "bytes 12..15 = flags 0x%08X", U32);
  memset(&Ctx, 0, sizeof(Ctx));
  Ctx.Magic = RKG_VID_CTX_PRIV_MAGIC;
  Ctx.Version = RKG_VID_CTX_PRIV_VERSION;
  Ctx.Unit = RKG_VID_SUB_UNIT_VDPU381;
  Ctx.Flags = RKG_VID_CTX_FLAGS_NONE;
  memcpy(&U32, Craw + 0, 4);  Check(U32 == 0x564B4752u, "context magic 0x%08X ('VKGR'), Flags 0x%08X", U32, Ctx.Flags);

  // ---- VID-ENG-SFMT.5 编码节点的那一份（RKG_VID_SUB_PRIV_VEPU580） ---------------------------------------------------------
  // 头与 RKG_VID_SUB_PRIV 逐字段相同，条目数组 2048 条、16384 字节，全长 16400。两份分开声明，只有数组长度不同：
  // 内核按同一份头的读法判，用户态按同一份头的写法填。
  printf("VID-ENG-SFMT.5 encoder private data (unit 3, 2048 entries)\n");
  Check(H64SZ(RKG_VID_SUB_PRIV_VEPU580) == 16400, "RKG_VID_SUB_PRIV_VEPU580 %u bytes (16 + 2048 x 8)",
        H64SZ(RKG_VID_SUB_PRIV_VEPU580));
  Check(H64OFF(RKG_VID_SUB_PRIV_VEPU580, Magic) == 0 && H64OFF(RKG_VID_SUB_PRIV_VEPU580, Version) == 4 &&
        H64OFF(RKG_VID_SUB_PRIV_VEPU580, Unit) == 6 && H64OFF(RKG_VID_SUB_PRIV_VEPU580, Format) == 8 &&
        H64OFF(RKG_VID_SUB_PRIV_VEPU580, Count) == 10 && H64OFF(RKG_VID_SUB_PRIV_VEPU580, Flags) == 12 &&
        H64OFF(RKG_VID_SUB_PRIV_VEPU580, Entry) == 16,
        "encoder header 16 bytes in order: Magic 0, Version 4, Unit 6, Format 8, Count 10, Flags 12; Entry at 16");
  Check(H64OFF(RKG_VID_SUB_PRIV, Magic) == H64OFF(RKG_VID_SUB_PRIV_VEPU580, Magic) &&
        H64OFF(RKG_VID_SUB_PRIV, Version) == H64OFF(RKG_VID_SUB_PRIV_VEPU580, Version) &&
        H64OFF(RKG_VID_SUB_PRIV, Unit) == H64OFF(RKG_VID_SUB_PRIV_VEPU580, Unit) &&
        H64OFF(RKG_VID_SUB_PRIV, Format) == H64OFF(RKG_VID_SUB_PRIV_VEPU580, Format) &&
        H64OFF(RKG_VID_SUB_PRIV, Count) == H64OFF(RKG_VID_SUB_PRIV_VEPU580, Count) &&
        H64OFF(RKG_VID_SUB_PRIV, Flags) == H64OFF(RKG_VID_SUB_PRIV_VEPU580, Flags) &&
        H64OFF(RKG_VID_SUB_PRIV, Entry) == H64OFF(RKG_VID_SUB_PRIV_VEPU580, Entry),
        "the two write tables share the 16-byte header field for field");
  Check(sizeof(((RKG_VID_SUB_PRIV_VEPU580 *)0)->Entry) == 16384 &&
        RKG_VID_SUB_MAX_ENTRIES_VEPU580 == 2048 && RKG_VID_SUB_PRIV_SIZE_VEPU580 == 16400,
        "Entry[%u] is %u bytes and the whole table is %u bytes", RKG_VID_SUB_MAX_ENTRIES_VEPU580,
        H64SZ(((RKG_VID_SUB_PRIV_VEPU580 *)0)->Entry), RKG_VID_SUB_PRIV_SIZE_VEPU580);
  Check(RKG_VID_SUB_UNIT_VEPU580 == 3 && RKG_VID_SUB_FMT_H264E == 0x100 && RKG_VID_SUB_FMT_H264E > RKG_VID_SUB_FMT_AV1,
        "unit %u carries format 0x%03X (above the decoder formats 0, 1, 2, 17)", RKG_VID_SUB_UNIT_VEPU580,
        (unsigned)RKG_VID_SUB_FMT_H264E);
  Check(RKG_VID_VENC_CORE_CLK_KHZ == 594000u, "the encoder core clock constant is %u kHz", RKG_VID_VENC_CORE_CLK_KHZ);
  // 按字节取第 0 条与第 2047 条：与内核的走法一致（基址 + 16 + i × 8），最后一条的最后一个字节正好是全长的末字节
  memset(&Enc, 0, sizeof(Enc));
  Enc.Magic = RKG_VID_SUB_PRIV_MAGIC;
  Enc.Version = RKG_VID_SUB_PRIV_VERSION;
  Enc.Unit = RKG_VID_SUB_UNIT_VEPU580;
  Enc.Format = RKG_VID_SUB_FMT_H264E;
  Enc.Count = RKG_VID_SUB_MAX_ENTRIES_VEPU580;
  Enc.Entry[0].Reg = 0x030;      Enc.Entry[0].Flags = 0;                  Enc.Entry[0].Value = 0x00000002;
  Enc.Entry[2047].Reg = 0x347C;  Enc.Entry[2047].Flags = 0;               Enc.Entry[2047].Value = 0x00000001;
  E = (RKG_VID_REG_ENTRY *)(ERaw + 16 + 2047 * 8);
  Check((unsigned)((const uint8_t *)&Enc.Entry[2047] - ERaw) == 16392 && E->Reg == 0x347C && E->Value == 0x00000001,
        "entry 2047 sits at byte %u and reads back (Reg 0x%03X, Value 0x%08X)",
        (unsigned)((const uint8_t *)&Enc.Entry[2047] - ERaw), E->Reg, E->Value);
  Check(16 + 2048 * 8 == (unsigned)sizeof(Enc), "entry 2048 would start at byte %u = sizeof, outside the struct",
        (unsigned)(16 + 2048 * 8));
  memcpy(&U16, ERaw + 6, 2);  Check(U16 == 3, "encoder bytes 6..7 = unit %u", U16);
  memcpy(&U16, ERaw + 10, 2); Check(U16 == 2048, "encoder bytes 10..11 = count %u", U16);
  memcpy(&U16, ERaw + 8, 2);  Check(U16 == 0x100, "encoder bytes 8..9 = format 0x%03X", U16);

  // ---- VID-ENG-SFMT.6 VDPU121 与 rkjpegd 的单元号、格式号与节点名 --------------------------------------------------------------
  // 取值锁死：用户态写表库与内核按同一组数字核对，改一个数字两边的写表就不再通用。VDPU121 的格式号低 4 位必须等于
  //   寄存器 53 的 dec_mode（MPEG-4 1、H.263 2、MPEG-2 5、MPEG-1 6、VP8 10），作业校验按它核对写表里 0x0D4 的值
  printf("VID-ENG-SFMT.6 units 4 and 5, their formats and the node names\n");
  Check(RKG_VID_SUB_UNIT_VDPU121 == 4, "unit VDPU121 = %u", RKG_VID_SUB_UNIT_VDPU121);
  Check(RKG_VID_SUB_UNIT_RKJPEGD == 5, "unit RKJPEGD = %u", RKG_VID_SUB_UNIT_RKJPEGD);
  Check(RKG_VID_SUB_FMT_MPEG4 == 0x201, "format MPEG4 = 0x%03X", (unsigned)RKG_VID_SUB_FMT_MPEG4);
  Check(RKG_VID_SUB_FMT_H263 == 0x202, "format H263 = 0x%03X", (unsigned)RKG_VID_SUB_FMT_H263);
  Check(RKG_VID_SUB_FMT_MPEG2 == 0x205, "format MPEG2 = 0x%03X", (unsigned)RKG_VID_SUB_FMT_MPEG2);
  Check(RKG_VID_SUB_FMT_MPEG1 == 0x206, "format MPEG1 = 0x%03X", (unsigned)RKG_VID_SUB_FMT_MPEG1);
  Check(RKG_VID_SUB_FMT_VP8 == 0x20A, "format VP8 = 0x%03X", (unsigned)RKG_VID_SUB_FMT_VP8);
  Check(RKG_VID_SUB_FMT_JPEG == 0x300, "format JPEG = 0x%03X", (unsigned)RKG_VID_SUB_FMT_JPEG);
  Check((RKG_VID_SUB_FMT_MPEG4 & 0xF) == 1, "MPEG4 low nibble = dec_mode %u", (unsigned)(RKG_VID_SUB_FMT_MPEG4 & 0xF));
  Check((RKG_VID_SUB_FMT_H263 & 0xF) == 2, "H263 low nibble = dec_mode %u", (unsigned)(RKG_VID_SUB_FMT_H263 & 0xF));
  Check((RKG_VID_SUB_FMT_MPEG2 & 0xF) == 5, "MPEG2 low nibble = dec_mode %u", (unsigned)(RKG_VID_SUB_FMT_MPEG2 & 0xF));
  Check((RKG_VID_SUB_FMT_MPEG1 & 0xF) == 6, "MPEG1 low nibble = dec_mode %u", (unsigned)(RKG_VID_SUB_FMT_MPEG1 & 0xF));
  Check((RKG_VID_SUB_FMT_VP8 & 0xF) == 10, "VP8 low nibble = dec_mode %u", (unsigned)(RKG_VID_SUB_FMT_VP8 & 0xF));
  {
    static const char *const Narrow[5] = {
      RKG_VID_NODE_NAME_STR_VDPU381, RKG_VID_NODE_NAME_STR_VDPU981, RKG_VID_NODE_NAME_STR_VEPU580,
      RKG_VID_NODE_NAME_STR_VDPU121, RKG_VID_NODE_NAME_STR_RKJPEGD,
    };
    static const char *const Expect[5] = { "VDPU381", "VDPU981", "VEPU580", "VDPU121", "RKJPEGD" };
    const wchar_t *Wide[5];
    int  Same = 1;
    int  k;
    int  c;

    Wide[0] = RKG_VID_NODE_NAME_STR_VDPU381_W;
    Wide[1] = RKG_VID_NODE_NAME_STR_VDPU981_W;
    Wide[2] = RKG_VID_NODE_NAME_STR_VEPU580_W;
    Wide[3] = RKG_VID_NODE_NAME_STR_VDPU121_W;
    Wide[4] = RKG_VID_NODE_NAME_STR_RKJPEGD_W;
    for (k = 0; k < 5; k++) {
      if (strcmp(Narrow[k], Expect[k]) != 0) {
        Same = 0;
      }
      for (c = 0; c < 8; c++) {                     // 7 个字符加结尾的 0，宽字符与窄字符逐个相等
        if ((unsigned)Wide[k][c] != (unsigned)(unsigned char)Narrow[k][c]) {
          Same = 0;
        }
      }
    }
    Check(Same, "the five node names (VDPU381, VDPU981, VEPU580, VDPU121, RKJPEGD) read the same in the narrow and "
          "wide copies");
  }
  // ---- VID-ENG-SFMT.7 VEPU121 的单元号、格式号、条目上限与四个节点名 ----------------------------------------------------------
  printf("VID-ENG-SFMT.7 unit 6, JPEG encoder format, entry limit and the four node names\n");
  Check(RKG_VID_SUB_UNIT_VEPU121 == 6, "unit VEPU121 = %u", RKG_VID_SUB_UNIT_VEPU121);
  Check(RKG_VID_SUB_FMT_JPEGE == 0x402, "format JPEGE = 0x%03X", (unsigned)RKG_VID_SUB_FMT_JPEGE);
  Check((RKG_VID_SUB_FMT_JPEGE & 0xF) == 2, "JPEGE low nibble = hardware format %u",
        (unsigned)(RKG_VID_SUB_FMT_JPEGE & 0xF));
  Check(RKG_VID_SUB_FMT_JPEGE > RKG_VID_SUB_FMT_JPEG, "JPEGE 0x%03X is above JPEG 0x%03X",
        (unsigned)RKG_VID_SUB_FMT_JPEGE, (unsigned)RKG_VID_SUB_FMT_JPEG);
  Check(RKG_VID_SUB_MAX_ENTRIES_VEPU121 == 384, "VEPU121 entry limit = %u", RKG_VID_SUB_MAX_ENTRIES_VEPU121);
  {
    static const char *const Narrow[4] = {
      RKG_VID_NODE_NAME_STR_VEPU121_0, RKG_VID_NODE_NAME_STR_VEPU121_1,
      RKG_VID_NODE_NAME_STR_VEPU121_2, RKG_VID_NODE_NAME_STR_VEPU121_3,
    };
    static const char *const Expect[4] = { "VEPU121-0", "VEPU121-1", "VEPU121-2", "VEPU121-3" };
    const wchar_t *Wide[4];
    int k;
    int c;

    Wide[0] = RKG_VID_NODE_NAME_STR_VEPU121_0_W;
    Wide[1] = RKG_VID_NODE_NAME_STR_VEPU121_1_W;
    Wide[2] = RKG_VID_NODE_NAME_STR_VEPU121_2_W;
    Wide[3] = RKG_VID_NODE_NAME_STR_VEPU121_3_W;
    for (k = 0; k < 4; k++) {
      int Same = (strcmp(Narrow[k], Expect[k]) == 0);

      for (c = 0; c < 10; c++) {
        if ((unsigned)Wide[k][c] != (unsigned)(unsigned char)Narrow[k][c]) {
          Same = 0;
        }
      }
      Check(Same, "VEPU121 node %d is %s in both narrow and wide copies", k, Narrow[k]);
    }
  }
  // ---- VID-ENG-SFMT.8 RGA3 的单元号、格式号与节点名 ----------------------------------------------------------------------------
  // 两核共用一个单元号与一个格式号；格式号 0x5xx 段在编码核的 0x4xx 之上。节点名 4 个字符，宽窄两份逐字相同
  printf("VID-ENG-SFMT.8 unit 7, the RGA3 format and the node name\n");
  Check(RKG_VID_SUB_UNIT_RGA3 == 7, "unit RGA3 = %u", RKG_VID_SUB_UNIT_RGA3);
  Check(RKG_VID_SUB_FMT_RGA3 == 0x500, "format RGA3 = 0x%03X", (unsigned)RKG_VID_SUB_FMT_RGA3);
  Check(RKG_VID_SUB_FMT_RGA3 > RKG_VID_SUB_FMT_JPEGE, "RGA3 0x%03X is above JPEGE 0x%03X",
        (unsigned)RKG_VID_SUB_FMT_RGA3, (unsigned)RKG_VID_SUB_FMT_JPEGE);
  {
    int Same = (strcmp(RKG_VID_NODE_NAME_STR_RGA3, "RGA3") == 0);
    int c;

    for (c = 0; c < 5; c++) {                       // 4 个字符加结尾的 0
      if ((unsigned)RKG_VID_NODE_NAME_STR_RGA3_W[c] != (unsigned)RKG_VID_NODE_NAME_STR_RGA3[c]) {
        Same = 0;
      }
    }
    Check(Same, "the RGA3 node name is \"%s\" in both narrow and wide copies", RKG_VID_NODE_NAME_STR_RGA3);
  }
  // ---- VID-ENG-SFMT.9 IEP2 的单元号、格式号与节点名 --------------------------------------------------------------------------
  // 单核一个单元号；格式号 0x6xx 段在 RGA3 的 0x5xx 之上。节点名 4 个字符，宽窄两份逐字相同
  printf("VID-ENG-SFMT.9 unit 8, the IEP2 format and the node name\n");
  Check(RKG_VID_SUB_UNIT_IEP2 == 8, "unit IEP2 = %u", RKG_VID_SUB_UNIT_IEP2);
  Check(RKG_VID_SUB_FMT_IEP2 == 0x600, "format IEP2 = 0x%03X", (unsigned)RKG_VID_SUB_FMT_IEP2);
  Check(RKG_VID_SUB_FMT_IEP2 > RKG_VID_SUB_FMT_RGA3, "IEP2 0x%03X is above RGA3 0x%03X",
        (unsigned)RKG_VID_SUB_FMT_IEP2, (unsigned)RKG_VID_SUB_FMT_RGA3);
  {
    int Same = (strcmp(RKG_VID_NODE_NAME_STR_IEP2, "IEP2") == 0);
    int c;

    for (c = 0; c < 5; c++) {                       // 4 个字符加结尾的 0
      if ((unsigned)RKG_VID_NODE_NAME_STR_IEP2_W[c] != (unsigned)RKG_VID_NODE_NAME_STR_IEP2[c]) {
        Same = 0;
      }
    }
    Check(Same, "the IEP2 node name is \"%s\" in both narrow and wide copies", RKG_VID_NODE_NAME_STR_IEP2);
  }
  printf("VID-ENG-SFMT: %d checks\n", gCount - Before);
}

// =====================================================================================================================
// VID-PLAT-DIAG state layout。Escape 0xE08 VIDEO_STATE 的布局（rk3588gpu_wddm.h）。公开级、只读，144 字节，全是 uint32。
//      版本 2 在 64 字节的 vdec0 段之后追加 AV1 段（引擎 1 / 节点 2），版本 3 在 104 字节之后追加编码段
//      （引擎 2 / 编码核 0），版本 8 在 1048 字节（版本 7 的运行时电源段）之后追加 VEPU121 四核的四段（各 12 个
//      字段），版本 9 在 1240 字节（版本 8 之后）追加 RGA3 两核的两段（各 12 个字段，段号按核号）与 "RGA3" 节点
//      的两核调度段（4 个字段），版本 10 在 1352 字节（版本 9 之后）追加 IEP2 段（12 个字段），已有字段的偏移逐个
//      不变：旧读者按 64、104、144、168、264、392、1048、1240 或 1352 字节取前缀仍解得出来。作业计数字段的名字与
//      "vdec: jobs:" 一行相同。gpudiag 按这些偏移解码。
// =====================================================================================================================

static void
H65VideoState (void)
{
  int Before = gCount;

  printf("VID-PLAT-DIAG state layout (0xE08 VIDEO_STATE)\n");
  Check(RKGPU_ESC_VIDEO_STATE == 0xE08u, "VIDEO_STATE = 0xE08");
  Check(RKGPU_VIDEO_STATE_VERSION == 10u, "version is 10");
  Check(sizeof(rkgpu_video_state) == 1400u, "rkgpu_video_state is %u bytes", (unsigned)sizeof(rkgpu_video_state));
  Check(RKGPU_VIDEO_STATE_SIZE_V10 == 1400u && RKGPU_VIDEO_STATE_SIZE_V9 == 1352u &&
        RKGPU_VIDEO_STATE_VERSION_9 == 9u && RKGPU_VIDEO_STATE_SIZE_V8 == 1240u &&
        RKGPU_VIDEO_STATE_VERSION_8 == 8u &&
        RKGPU_VIDEO_STATE_SIZE_V7 == 1048u && RKGPU_VIDEO_STATE_VERSION_7 == 7u &&
        RKGPU_VIDEO_STATE_SIZE_V6 == 392u && RKGPU_VIDEO_STATE_VERSION_6 == 6u,
        "the version 10 length is 1400 bytes, the version 9 prefix is 1352 bytes (reported as version 9), "
        "the version 8 prefix is 1240 bytes (reported as version 8), the version 7 prefix is 1048 bytes "
        "(reported as version 7), the version 6 prefix is 392 bytes (version 6)");
  Check(RKGPU_VIDEO_STATE_SIZE_V5 == 264u && RKGPU_VIDEO_STATE_VERSION_5 == 5u &&
        RKGPU_VIDEO_STATE_SIZE_V4 == 168u && RKGPU_VIDEO_STATE_VERSION_4 == 4u,
        "the version 5 prefix is 264 bytes (reported as version 5), the version 4 prefix is 168 bytes (version 4)");
  Check(RKGPU_VIDEO_STATE_SIZE_V1 == 64u && RKGPU_VIDEO_STATE_SIZE_V2 == 104u && RKGPU_VIDEO_STATE_SIZE_V3 == 144u &&
        RKGPU_VIDEO_STATE_SIZE_V1 < RKGPU_VIDEO_STATE_SIZE_V2 && RKGPU_VIDEO_STATE_SIZE_V2 < RKGPU_VIDEO_STATE_SIZE_V3 &&
        RKGPU_VIDEO_STATE_SIZE_V3 < RKGPU_VIDEO_STATE_SIZE_V4 && RKGPU_VIDEO_STATE_SIZE_V4 < RKGPU_VIDEO_STATE_SIZE_V5 &&
        RKGPU_VIDEO_STATE_SIZE_V5 < RKGPU_VIDEO_STATE_SIZE_V6 && RKGPU_VIDEO_STATE_SIZE_V6 < RKGPU_VIDEO_STATE_SIZE_V7 &&
        RKGPU_VIDEO_STATE_SIZE_V9 < sizeof(rkgpu_video_state),
        "the old lengths are the prefixes: version 1 is 64 bytes, version 2 is 104, version 3 is 144, version 4 is 168, "
        "version 5 is 264, version 6 is 392, version 7 is 1048, version 8 is 1240, version 9 is 1352, version 10 is %u",
        (unsigned)sizeof(rkgpu_video_state));
  Check(offsetof(rkgpu_video_state, Size) == 0 && offsetof(rkgpu_video_state, Version) == 4 &&
        offsetof(rkgpu_video_state, Nodes) == 8 && offsetof(rkgpu_video_state, VideoEnable) == 12 &&
        offsetof(rkgpu_video_state, Running) == 16,
        "header: Size 0, Version 4, Nodes 8, VideoEnable 12, Running 16");
  Check(offsetof(rkgpu_video_state, Submit) == 20 && offsetof(rkgpu_video_state, Ok) == 24 &&
        offsetof(rkgpu_video_state, Start) == 28 && offsetof(rkgpu_video_state, Done) == 32 &&
        offsetof(rkgpu_video_state, Fail) == 36 && offsetof(rkgpu_video_state, Timeout) == 40,
        "counters: Submit 20, Ok 24, Start 28, Done 32, Fail 36, Timeout 40");
  Check(offsetof(rkgpu_video_state, Reject) == 44 && offsetof(rkgpu_video_state, Nostart) == 48 &&
        offsetof(rkgpu_video_state, Queued) == 52 && offsetof(rkgpu_video_state, Preempt) == 56 &&
        offsetof(rkgpu_video_state, Last) == 60,
        "tail: Reject 44, Nostart 48, Queued 52, Preempt 56, Last 60");
  Check(offsetof(rkgpu_video_state, Av1Submit) == 64 && offsetof(rkgpu_video_state, Av1Ok) == 68 &&
        offsetof(rkgpu_video_state, Av1Start) == 72 && offsetof(rkgpu_video_state, Av1Done) == 76 &&
        offsetof(rkgpu_video_state, Av1Fail) == 80 && offsetof(rkgpu_video_state, Av1Timeout) == 84 &&
        offsetof(rkgpu_video_state, Av1Reset) == 88 && offsetof(rkgpu_video_state, Av1Reject) == 92 &&
        offsetof(rkgpu_video_state, Av1Fault) == 96 && offsetof(rkgpu_video_state, Av1Last) == 100,
        "AV1 segment: Av1Submit 64, Av1Ok 68, Av1Start 72, Av1Done 76, Av1Fail 80, Av1Timeout 84, "
        "Av1Reset 88, Av1Reject 92, Av1Fault 96, Av1Last 100");
  Check(offsetof(rkgpu_video_state, Av1Last) + sizeof(((rkgpu_video_state *)0)->Av1Last) == RKGPU_VIDEO_STATE_SIZE_V2,
        "the AV1 segment is one uint32 and ends the version 2 prefix at %u", (unsigned)RKGPU_VIDEO_STATE_SIZE_V2);
  Check(offsetof(rkgpu_video_state, EncSubmit) == 104 && offsetof(rkgpu_video_state, EncOk) == 108 &&
        offsetof(rkgpu_video_state, EncStart) == 112 && offsetof(rkgpu_video_state, EncDone) == 116 &&
        offsetof(rkgpu_video_state, EncFail) == 120 && offsetof(rkgpu_video_state, EncTimeout) == 124 &&
        offsetof(rkgpu_video_state, EncReset) == 128 && offsetof(rkgpu_video_state, EncReject) == 132 &&
        offsetof(rkgpu_video_state, EncFault) == 136 && offsetof(rkgpu_video_state, EncLast) == 140,
        "encoding segment: EncSubmit 104, EncOk 108, EncStart 112, EncDone 116, EncFail 120, EncTimeout 124, "
        "EncReset 128, EncReject 132, EncFault 136, EncLast 140");
  Check(sizeof(((rkgpu_video_state *)0)->EncLast) == 4u &&
        offsetof(rkgpu_video_state, EncLast) + sizeof(((rkgpu_video_state *)0)->EncLast) == RKGPU_VIDEO_STATE_SIZE_V3,
        "EncLast is one uint32 and ends the version 3 prefix at 144");
  Check(offsetof(rkgpu_video_state, VdecNode) == 144 && offsetof(rkgpu_video_state, VdecInflightMax) == 148 &&
        offsetof(rkgpu_video_state, Av1Node) == 152 && offsetof(rkgpu_video_state, Av1InflightMax) == 156 &&
        offsetof(rkgpu_video_state, EncNode) == 160 && offsetof(rkgpu_video_state, EncInflightMax) == 164,
        "in-flight segment: VdecNode 144, VdecInflightMax 148, Av1Node 152, Av1InflightMax 156, EncNode 160, "
        "EncInflightMax 164");
  Check(offsetof(rkgpu_video_state, LegSubmit) == 168 && offsetof(rkgpu_video_state, LegOk) == 172 &&
        offsetof(rkgpu_video_state, LegStart) == 176 && offsetof(rkgpu_video_state, LegDone) == 180 &&
        offsetof(rkgpu_video_state, LegFail) == 184 && offsetof(rkgpu_video_state, LegTimeout) == 188 &&
        offsetof(rkgpu_video_state, LegReset) == 192 && offsetof(rkgpu_video_state, LegReject) == 196 &&
        offsetof(rkgpu_video_state, LegFault) == 200 && offsetof(rkgpu_video_state, LegLast) == 204 &&
        offsetof(rkgpu_video_state, LegNode) == 208 && offsetof(rkgpu_video_state, LegInflightMax) == 212,
        "VDPU121 segment: LegSubmit 168, LegOk 172, LegStart 176, LegDone 180, LegFail 184, LegTimeout 188, "
        "LegReset 192, LegReject 196, LegFault 200, LegLast 204, LegNode 208, LegInflightMax 212");
  Check(offsetof(rkgpu_video_state, JpgSubmit) == 216 && offsetof(rkgpu_video_state, JpgOk) == 220 &&
        offsetof(rkgpu_video_state, JpgStart) == 224 && offsetof(rkgpu_video_state, JpgDone) == 228 &&
        offsetof(rkgpu_video_state, JpgFail) == 232 && offsetof(rkgpu_video_state, JpgTimeout) == 236 &&
        offsetof(rkgpu_video_state, JpgReset) == 240 && offsetof(rkgpu_video_state, JpgReject) == 244 &&
        offsetof(rkgpu_video_state, JpgFault) == 248 && offsetof(rkgpu_video_state, JpgLast) == 252 &&
        offsetof(rkgpu_video_state, JpgNode) == 256 && offsetof(rkgpu_video_state, JpgInflightMax) == 260,
        "rkjpegd segment: JpgSubmit 216, JpgOk 220, JpgStart 224, JpgDone 228, JpgFail 232, JpgTimeout 236, "
        "JpgReset 240, JpgReject 244, JpgFault 248, JpgLast 252, JpgNode 256, JpgInflightMax 260");
  // 版本 8 的四段（段号按核号、不按节点序）：核 n 的段从 1048 + 48n 起，十二个字段一段；节点序在 Jpe<n>Node
  Check(offsetof(rkgpu_video_state, Jpe0Submit) == 1048 && offsetof(rkgpu_video_state, Jpe0Node) == 1088 &&
        offsetof(rkgpu_video_state, Jpe0InflightMax) == 1092 &&
        offsetof(rkgpu_video_state, Jpe1Submit) == 1096 && offsetof(rkgpu_video_state, Jpe1Node) == 1136 &&
        offsetof(rkgpu_video_state, Jpe1InflightMax) == 1140 &&
        offsetof(rkgpu_video_state, Jpe2Submit) == 1144 && offsetof(rkgpu_video_state, Jpe2Node) == 1184 &&
        offsetof(rkgpu_video_state, Jpe2InflightMax) == 1188 &&
        offsetof(rkgpu_video_state, Jpe3Submit) == 1192 && offsetof(rkgpu_video_state, Jpe3Node) == 1232 &&
        offsetof(rkgpu_video_state, Jpe3InflightMax) == 1236 &&
        offsetof(rkgpu_video_state, Jpe3InflightMax) + sizeof(((rkgpu_video_state *)0)->Jpe3InflightMax) ==
        RKGPU_VIDEO_STATE_SIZE_V8,
        "VEPU121 segments (version 8, one per core, the segment number is the core number): Jpe0Submit 1048, "
        "Jpe0Node 1088, Jpe0InflightMax 1092, Jpe1Submit 1096, Jpe1Node 1136, Jpe1InflightMax 1140, "
        "Jpe2Submit 1144, Jpe2Node 1184, Jpe2InflightMax 1188, Jpe3Submit 1192, Jpe3Node 1232, "
        "Jpe3InflightMax 1236 ends the version 8 prefix");
  // 版本 9 的三段（段号按核号、不按节点序）：核 n 的段从 1240 + 48n 起，十二个字段一段，节点序在 Rg<n>Node；
  //   RgMc 段是 "RGA3" 节点的四项两核调度计数（口径与 DecMc、EncMc 相同），末字段之后版本 9 的前缀在 1352 字节结束
  Check(offsetof(rkgpu_video_state, Rg0Submit) == 1240 && offsetof(rkgpu_video_state, Rg0Node) == 1280 &&
        offsetof(rkgpu_video_state, Rg0InflightMax) == 1284 &&
        offsetof(rkgpu_video_state, Rg1Submit) == 1288 && offsetof(rkgpu_video_state, Rg1Node) == 1328 &&
        offsetof(rkgpu_video_state, Rg1InflightMax) == 1332 &&
        offsetof(rkgpu_video_state, RgMcNodeInflightMax) == 1336 && offsetof(rkgpu_video_state, RgMcPairStart) == 1340 &&
        offsetof(rkgpu_video_state, RgMcOrderHeld) == 1344 && offsetof(rkgpu_video_state, RgMcOrderHeldMax) == 1348 &&
        offsetof(rkgpu_video_state, RgMcOrderHeldMax) + sizeof(((rkgpu_video_state *)0)->RgMcOrderHeldMax) ==
        RKGPU_VIDEO_STATE_SIZE_V9,
        "RGA3 segments (version 9, one per core, the segment number is the core number): Rg0Submit 1240, "
        "Rg0Node 1280, Rg0InflightMax 1284, Rg1Submit 1288, Rg1Node 1328, Rg1InflightMax 1332, "
        "RgMcNodeInflightMax 1336, RgMcPairStart 1340, RgMcOrderHeld 1344, RgMcOrderHeldMax 1348 ends the "
        "version 9 prefix");
  // 版本 10 的一段：Iep 段与 VDPU121 段同一口径，十二个字段平铺在 1352～1399，末字段之后结构在 1400 字节结束
  Check(offsetof(rkgpu_video_state, IepSubmit) == 1352 && offsetof(rkgpu_video_state, IepOk) == 1356 &&
        offsetof(rkgpu_video_state, IepLast) == 1388 && offsetof(rkgpu_video_state, IepNode) == 1392 &&
        offsetof(rkgpu_video_state, IepInflightMax) == 1396 &&
        offsetof(rkgpu_video_state, IepInflightMax) + sizeof(((rkgpu_video_state *)0)->IepInflightMax) ==
        sizeof(rkgpu_video_state),
        "IEP2 segment (version 10): IepSubmit 1352, IepNode 1392, IepInflightMax 1396 ends the struct at 1400");
  // 码表行：分发层按最小出参（版本 3 的长度）拒绝只按旧长度发请求的调用方
  {
    struct H65Row { uint32_t Code; uint32_t Flags; uint32_t In; uint32_t Out; };
    static const struct H65Row Rows[] = {
#define H65ROW(name, code, flags, in_size, out_min) { code, flags, in_size, out_min },
      RKGPU_ESC_ATTR_LIST(H65ROW)
#undef H65ROW
    };
    uint32_t I;
    int      Found = 0;
    for (I = 0u; I < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); I++) {
      if (Rows[I].Code == RKGPU_ESC_VIDEO_STATE) {
        Found = 1;
        // 公开级（不带 ADMIN、DEVICE、LEVEL2），带来宾属性：来宾的视频能力查询也发这个码
        Check(Rows[I].In == 0u && Rows[I].Out == 144u && Rows[I].Flags == RKGPU_ESCF_GUEST,
              "escape table row: in %u bytes, out %u bytes (the version 3 length), public level, guests allowed (flags 0x%x)",
              (unsigned)Rows[I].In, (unsigned)Rows[I].Out, (unsigned)Rows[I].Flags);
        break;
      }
    }
    Check(Found == 1, "the escape table has exactly one VIDEO_STATE row");
  }
  printf("VID-PLAT-DIAG state layout: %d checks\n", gCount - Before);
}

// =====================================================================================================================
// VID-PLAT-DIAG probe layout。Escape 0xE07 VIDEO_PROBE 的布局（rk3588gpu_wddm.h）。管理级 + Level 2、入参 8 字节、出参
//      2184 字节，全是 uint32。版本 3 在 564 字节的版本 2 之后补一个字并对齐，追加编码的 CRU 三行（SnapVenc，
//      3×6 个字，到 640 字节止），再追加第二个解码核的快照三行（SnapVdec1，3×17 个字，从 640 字节起）与一个
//      对齐字（Reserved3，在 844 字节）；版本 5 追加 VDPU121 段 43 个字（848～1016 字节）与对齐字 Reserved4
//      （1020 字节）；版本 6 追加 rkjpegd 段 43 个字（1024～1192 字节）；版本 7 追加 VEPU121 段 120 个字
//      （从 1196 字节起，480 字节，到 1676 字节止）；版本 8 追加 RGA3 段的 81 个字（段首的 RgaCoreMask 与两个核
//      各 40 个字，从 1676 字节起，324 字节，到 2000 字节止）；版本 9 追加 IEP2 段的 46 个字（184 字节，从 2000
//      字节起，含 1 个补齐字），末字段后结构在 2184 字节结束。
//      已有字段的偏移逐个不变。失败阶段 17～25 是单元 3、4 的编码段。
//      码表行（属性、入参、最小出参）也在这里锁住：gpudiag 与 kmtprobe 的打包表与驱动分发同源。
// =====================================================================================================================

static void
H66VideoProbe (void)
{
  int Before = gCount;

  // 码表行：按 RKGPU_ESC_ATTR_LIST 展开（与 escape.c 的分发表、gpudiag 的打包表同一份投影）
  struct H66Row { uint32_t Code; uint32_t Flags; uint32_t In; uint32_t Out; };
  static const struct H66Row Rows[] = {
#define H66ROW(name, code, flags, in_size, out_min) { code, flags, in_size, out_min },
    RKGPU_ESC_ATTR_LIST(H66ROW)
#undef H66ROW
  };
  uint32_t I;
  int      Found = 0;

  printf("VID-PLAT-DIAG probe layout (0xE07 VIDEO_PROBE)\n");
  Check(RKGPU_ESC_VIDEO_PROBE == 0xE07u, "VIDEO_PROBE = 0xE07");
  Check(RKGPU_VIDEO_PROBE_VERSION == 3u, "the structure version is 3");
  Check(sizeof(rkgpu_esc_video_probe_in) == 8u, "rkgpu_esc_video_probe_in is %u bytes", (unsigned)sizeof(rkgpu_esc_video_probe_in));
  Check(sizeof(rkgpu_esc_video_probe_out) == 2184u, "rkgpu_esc_video_probe_out is %u bytes", (unsigned)sizeof(rkgpu_esc_video_probe_out));
  Check(offsetof(rkgpu_esc_video_probe_out, Version) == 0 && offsetof(rkgpu_esc_video_probe_out, Result) == 4 &&
        offsetof(rkgpu_esc_video_probe_out, FailStage) == 8 && offsetof(rkgpu_esc_video_probe_out, FailStep) == 12 &&
        offsetof(rkgpu_esc_video_probe_out, FailOffset) == 16 && offsetof(rkgpu_esc_video_probe_out, FailExpect) == 20 &&
        offsetof(rkgpu_esc_video_probe_out, FailValue) == 24 && offsetof(rkgpu_esc_video_probe_out, ElapsedUs) == 28,
        "header: Version 0, Result 4, FailStage 8, FailStep 12, FailOffset 16, FailExpect 20, FailValue 24, ElapsedUs 28");
  Check(offsetof(rkgpu_esc_video_probe_out, Snap) == 32 && offsetof(rkgpu_esc_video_probe_out, HwId) == 308 &&
        offsetof(rkgpu_esc_video_probe_out, Mmu) == 312 && offsetof(rkgpu_esc_video_probe_out, Reserved) == 352 &&
        offsetof(rkgpu_esc_video_probe_out, SnapAv1) == 360 && offsetof(rkgpu_esc_video_probe_out, Reserved2) == 564 &&
        offsetof(rkgpu_esc_video_probe_out, SnapVenc) == 568,
        "Snap 32, HwId 308, Mmu 312, Reserved 352, SnapAv1 360, Reserved2 564 (alignment), SnapVenc 568");
  Check(RKGPU_VID_PROBE_SNAP_ROWS == 3u && RKGPU_VID_PROBE_SNAP_REGS == 23u && RKGPU_VID_PROBE_SNAP_AV1_REGS == 17u &&
        RKGPU_VID_PROBE_SNAP_VENC_REGS == 6u,
        "rows %u, vdec0 words %u, av1 words %u, venc cru words %u",
        (unsigned)RKGPU_VID_PROBE_SNAP_ROWS, (unsigned)RKGPU_VID_PROBE_SNAP_REGS,
        (unsigned)RKGPU_VID_PROBE_SNAP_AV1_REGS, (unsigned)RKGPU_VID_PROBE_SNAP_VENC_REGS);
  Check(offsetof(rkgpu_esc_video_probe_out, SnapVenc) +
        sizeof(((rkgpu_esc_video_probe_out *)0)->SnapVenc) == offsetof(rkgpu_esc_video_probe_out, SnapVdec1) &&
        offsetof(rkgpu_esc_video_probe_out, SnapVdec1) == 640u &&
        sizeof(((rkgpu_esc_video_probe_out *)0)->SnapVdec1) == 3u * 17u * 4u &&
        offsetof(rkgpu_esc_video_probe_out, Reserved3) == 844u &&
        offsetof(rkgpu_esc_video_probe_out, Reserved3) + sizeof(uint32_t) ==
        offsetof(rkgpu_esc_video_probe_out, V121CruPreClksel98),
        "SnapVenc (3x6 words) ends at 640, SnapVdec1 (3x17 words) at 640, Reserved3 at 844, VDPU121 segment at 848");
  Check(RKGPU_VID_PROBE_V121_WORDS == 43u &&
        offsetof(rkgpu_esc_video_probe_out, V121CruPreClksel98) == 848u &&
        offsetof(rkgpu_esc_video_probe_out, V121ClrCache) == 1016u &&
        offsetof(rkgpu_esc_video_probe_out, V121ClrCache) -
        offsetof(rkgpu_esc_video_probe_out, V121CruPreClksel98) + sizeof(uint32_t) == 172u &&
        RKGPU_VID_PROBE_V121_WORDS * sizeof(uint32_t) == 172u &&
        offsetof(rkgpu_esc_video_probe_out, Reserved4) == 1020u &&
        offsetof(rkgpu_esc_video_probe_out, Reserved4) + sizeof(uint32_t) ==
        offsetof(rkgpu_esc_video_probe_out, JpgdCruPreClksel98),
        "VDPU121 segment (43 words) at 848..1016, Reserved4 at 1020, rkjpegd segment at 1024");
  Check(RKGPU_VID_PROBE_JPGD_WORDS == 43u &&
        offsetof(rkgpu_esc_video_probe_out, JpgdCruPreClksel98) == 1024u &&
        offsetof(rkgpu_esc_video_probe_out, JpgdForceResetPolls) == 1192u &&
        RKGPU_VID_PROBE_JPGD_WORDS * sizeof(uint32_t) == 172u &&
        offsetof(rkgpu_esc_video_probe_out, JpgdForceResetPolls) + sizeof(uint32_t) ==
        offsetof(rkgpu_esc_video_probe_out, JpeCoreMask),
        "rkjpegd segment (43 words) at 1024..1192, VEPU121 segment at 1196");
  // 版本 7 的 VEPU121 段：120 个字（JpeCoreMask、三组五项 CRU 读数与四核各 26 个字），从 1196 起 480 字节，
  // 段尾是 RGA3 段的起点
  Check(RKGPU_VID_PROBE_JPEGE_WORDS == 120u &&
        offsetof(rkgpu_esc_video_probe_out, JpeCoreMask) == 1196u &&
        RKGPU_VID_PROBE_JPEGE_WORDS * sizeof(uint32_t) == 480u &&
        offsetof(rkgpu_esc_video_probe_out, JpeCoreMask) + RKGPU_VID_PROBE_JPEGE_WORDS * sizeof(uint32_t) ==
        offsetof(rkgpu_esc_video_probe_out, RgaCoreMask),
        "VEPU121 segment (120 words, 480 bytes) at 1196 ends at 1676 where the RGA3 segment starts");
  // 版本 8 的 RGA3 段：81 个字（段首的 RgaCoreMask 与两个核各 40 个字），从 1676 起 324 字节，
  // 段尾（2000 字节）是版本 9 的 IEP2 段的起点
  Check(RKGPU_VID_PROBE_RGA3_WORDS == 81u && RKGPU_VID_PROBE_RGA3_HEADER == 1u &&
        RKGPU_VID_PROBE_RGA3_CORES == 2u && RKGPU_VID_PROBE_RGA3_CORE_WORDS == 40u &&
        offsetof(rkgpu_esc_video_probe_out, RgaCoreMask) == 1676u &&
        offsetof(rkgpu_esc_video_probe_out, Rga) == 1680u &&
        RKGPU_VID_PROBE_RGA3_WORDS * sizeof(uint32_t) == 324u &&
        offsetof(rkgpu_esc_video_probe_out, Rga) +
        RKGPU_VID_PROBE_RGA3_CORES * sizeof(rkgpu_esc_video_probe_rga3) == offsetof(rkgpu_esc_video_probe_out, Iep2) &&
        offsetof(rkgpu_esc_video_probe_out, Iep2) == 2000u,
        "RGA3 segment (81 words, 324 bytes) at 1676 ends at 2000 where the IEP2 segment starts");
  // 版本 9 的 IEP2 段：46 个字（45 个有效字与 1 个补齐字），从 2000 起 184 字节，段尾就是结构末尾
  Check(RKGPU_VID_PROBE_IEP2_WORDS == 46u &&
        offsetof(rkgpu_esc_video_probe_out, Iep2) == 2000u &&
        sizeof(rkgpu_esc_video_probe_iep2) == 184u &&
        offsetof(rkgpu_esc_video_probe_out, Iep2) + sizeof(rkgpu_esc_video_probe_iep2) ==
        sizeof(rkgpu_esc_video_probe_out) &&
        sizeof(rkgpu_esc_video_probe_out) == 2184u,
        "IEP2 segment (46 words, 184 bytes) at 2000 ends the struct at 2184");
  Check(RKGPU_VID_PROBE_STAGE_AV1_MMU == 16u && RKGPU_VID_PROBE_STAGE_VENC_PWRCHK == 17u &&
        RKGPU_VID_PROBE_STAGE_VENC_UP == 18u && RKGPU_VID_PROBE_STAGE_VENC_CHK1 == 19u &&
        RKGPU_VID_PROBE_STAGE_VENC_UP1 == 20u && RKGPU_VID_PROBE_STAGE_VENC_ACCCHK == 21u &&
        RKGPU_VID_PROBE_STAGE_VENC_READ == 22u && RKGPU_VID_PROBE_STAGE_VENC_DOWN1 == 23u &&
        RKGPU_VID_PROBE_STAGE_VENC_DOWN0 == 24u && RKGPU_VID_PROBE_STAGE_VENC_ROLLBACK == 25u,
        "stages 17..25 are the encoder units (17 power-on check .. 25 rollback)");
  // 单元号常量：0、2 是原有的，3、4 是本版本加的
  Check(RKGPU_VID_PROBE_STAGE_UP == 2u && RKGPU_VID_PROBE_STAGE_READ == 4u && RKGPU_VID_PROBE_STAGE_ROLLBACK == 6u,
        "stages 0..8 of the vdec0 unit keep their values");
  for (I = 0u; I < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); I++) {
    if (Rows[I].Code == RKGPU_ESC_VIDEO_PROBE) {
      Found = 1;
      Check(Rows[I].In == 8u && Rows[I].Out == 2184u && Rows[I].Flags == RKGPU_ESCF_DIAG2,
            "escape table row: in %u bytes, out %u bytes, admin + level 2",
            (unsigned)Rows[I].In, (unsigned)Rows[I].Out);
      break;
    }
  }
  Check(Found == 1, "the escape table has exactly one VIDEO_PROBE row");
  printf("VID-PLAT-DIAG probe layout: %d checks\n", gCount - Before);
}

// =====================================================================================================================
// VID-PLAT-DIAG result layout。Escape 0xE0A VIDEO_ENC_RESULT 的布局（rk3588gpu_wddm.h 的 Escape 码表与视频提交结构）。公开级（属性 0，与 0xE03、
//      0xE08 相同：不带 hDevice、不置 HardwareAccess）、必须带 hContext；入参 16 字节（64 位的用户序号与保留字），
//      出参一项结果，版本 3 共 96 字节：前 64 字节与版本 2 相同（前 56 字节是 uint32，末尾是 64 位的用户序号），
//      其后是 0x4100～0x411C 的八个分块计数（偏移 64～92）。码表行的最小出参仍是版本 2 的 64 字节。
//      码表行与 0xE00～0xE09 的属性、入参、最小出参也在这里锁住：gpudiag 的打包表与驱动分发同源。
//      同一节确认 VIDEO_STATE 为版本 10（1400 字节，逐字段偏移在 H65 锁住）。
// =====================================================================================================================

static void
H67VideoEncResult (void)
{
  struct H67Row { uint32_t Code; uint32_t Flags; uint32_t In; uint32_t Out; };
  static const struct H67Row Rows[] = {
#define H67ROW(name, code, flags, in_size, out_min) { code, flags, in_size, out_min },
    RKGPU_ESC_ATTR_LIST(H67ROW)
#undef H67ROW
  };
  uint32_t I;
  int      Found = 0;
  int      Before = gCount;

  printf("VID-PLAT-DIAG result layout (0xE0A VIDEO_ENC_RESULT)\n");
  Check(RKGPU_ESC_VIDEO_ENC_RESULT == 0xE0Au, "VIDEO_ENC_RESULT = 0x%03X", (unsigned)RKGPU_ESC_VIDEO_ENC_RESULT);
  Check(RKGPU_ESC_VIDEO_DEC_RESULT == 0xE0Bu && RKGPU_ESC_VIDEO_DEC_RESULT == RKGPU_ESC_VIDEO_ENC_RESULT + 1u,
        "VIDEO_DEC_RESULT = 0x%03X", (unsigned)RKGPU_ESC_VIDEO_DEC_RESULT);
  Check(RKGPU_ESC_VIDEO_IEP_RESULT == 0xE0Cu && RKGPU_ESC_VIDEO_IEP_RESULT == RKGPU_ESC_VIDEO_DEC_RESULT + 1u,
        "VIDEO_IEP_RESULT = 0x%03X", (unsigned)RKGPU_ESC_VIDEO_IEP_RESULT);
  Check(RKGPU_ESC_DISP_RESET == 0xE0Du && RKGPU_ESC_DISP_RESET == RKGPU_ESC_VIDEO_IEP_RESULT + 1u,
        "DISP_RESET = 0x%03X (the first free code after 0xE0B)", (unsigned)RKGPU_ESC_DISP_RESET);
  Check(RKGPU_ESC_VIDEO_ENC_RESULT > RKGPU_ESC_DISP_CTM && RKGPU_ESC_COUNT == 53u,
        "0xE0A..0xE12 follow 0xE09 and the table has %u codes", (unsigned)RKGPU_ESC_COUNT);
  Check(RKGPU_ESC_BO_CPU_SYNC == 0xE12u && RKGPU_ESC_BO_CPU_SYNC == RKGPU_FN_BO_CPU_SYNC,
        "BO_CPU_SYNC = 0x%03X, the code the shared header gives user mode (rk3588gpu_uapi.h 7.2)",
        (unsigned)RKGPU_ESC_BO_CPU_SYNC);
  Check(RKGPU_ESC_VIDEO_UNITS == 0xE11u && sizeof(rkgpu_video_units_unit) == 264u &&
        sizeof(rkgpu_video_units_out) == 3744u && RKGPU_VIDEO_UNITS_COUNT == 14u,
        "VIDEO_UNITS = 0x%03X, one 264-byte record per unit and 3744 bytes in all",
        (unsigned)RKGPU_ESC_VIDEO_UNITS);
  Check(RKGPU_VIDEO_ENC_RESULT_VERSION == 3u && RKGPU_VENC_RESULT_RING == 16u,
        "structure version %u, 16 items per context", (unsigned)RKGPU_VIDEO_ENC_RESULT_VERSION);
  Check(sizeof(rkgpu_esc_video_enc_result_in) == 16u && offsetof(rkgpu_esc_video_enc_result_in, seq) == 0 &&
        offsetof(rkgpu_esc_video_enc_result_in, reserved) == 8,
        "in: seq 0, reserved 8, 16 bytes");
  Check(sizeof(rkgpu_video_enc_result) == 96u, "out: rkgpu_video_enc_result is %u bytes", (unsigned)sizeof(rkgpu_video_enc_result));
  Check(offsetof(rkgpu_video_enc_result, Size) == 0 && offsetof(rkgpu_video_enc_result, Version) == 4 &&
        offsetof(rkgpu_video_enc_result, Fence) == 8 && offsetof(rkgpu_video_enc_result, Verdict) == 12 &&
        offsetof(rkgpu_video_enc_result, Status) == 16 && offsetof(rkgpu_video_enc_result, BsBytes) == 20,
        "header: Size 0, Version 4, Fence 8, Verdict 12, Status 16, BsBytes 20");
  Check(offsetof(rkgpu_video_enc_result, BsHigh) == 24 && offsetof(rkgpu_video_enc_result, SseLow) == 28 &&
        offsetof(rkgpu_video_enc_result, QpSum) == 32 && offsetof(rkgpu_video_enc_result, EncState) == 36 &&
        offsetof(rkgpu_video_enc_result, BsPtr) == 40 && offsetof(rkgpu_video_enc_result, BusStatus) == 44,
        "status segment: BsHigh 24, SseLow 28, QpSum 32, EncState 36, BsPtr 40, BusStatus 44");
  Check(offsetof(rkgpu_video_enc_result, Slices) == 48 && offsetof(rkgpu_video_enc_result, ReadOk) == 52 &&
        offsetof(rkgpu_video_enc_result, UserSeq) == 56,
        "tail: Slices 48, ReadOk 52, UserSeq 56");
  Check(sizeof(((rkgpu_video_enc_result *)0)->UserSeq) == 8u &&
        offsetof(rkgpu_video_enc_result, UserSeq) + sizeof(((rkgpu_video_enc_result *)0)->UserSeq) == 64u,
        "UserSeq is one uint64 and ends the version 2 prefix at 64");
  Check(offsetof(rkgpu_video_enc_result, PnumP64) == 64u && offsetof(rkgpu_video_enc_result, PnumP32) == 68u &&
        offsetof(rkgpu_video_enc_result, PnumP16) == 72u && offsetof(rkgpu_video_enc_result, PnumP8) == 76u &&
        offsetof(rkgpu_video_enc_result, PnumI32) == 80u && offsetof(rkgpu_video_enc_result, PnumI16) == 84u &&
        offsetof(rkgpu_video_enc_result, PnumI8) == 88u && offsetof(rkgpu_video_enc_result, PnumI4) == 92u &&
        sizeof(rkgpu_video_enc_result) == 96u,
        "version 3 block counters: PnumP64 64, PnumP32 68, PnumP16 72, PnumP8 76, PnumI32 80, PnumI16 84, "
        "PnumI8 88, PnumI4 92, and the struct ends at 96");
  Check(RKGPU_VID_ENC_RD_NONE == 0u && RKGPU_VID_ENC_RD_DONE == 1u && RKGPU_VID_ENC_RD_FAIL == 2u &&
        RKGPU_VID_ENC_RD_TIMEOUT == 3u && RKGPU_VID_ENC_RD_FAULT == 4u,
        "verdict values 0 none, 1 done, 2 fail, 3 timeout, 4 page fault");
  Check(RKGPU_VENC_ESC_OK == 0u && RKGPU_VENC_ESC_CTX == 1u && RKGPU_VENC_ESC_VIDEO == 2u &&
        RKGPU_VENC_ESC_UNIT == 3u && RKGPU_VENC_ESC_SEQ == 4u && RKGPU_VENC_ESC_COUNT == 5u,
        "the positioning chain answers 0 (accepted) to 4 (sequence 0)");
  for (I = 0u; I < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); I++) {
    if (Rows[I].Code == RKGPU_ESC_VIDEO_ENC_RESULT) {
      Found = 1;
      Check(Rows[I].In == 16u && Rows[I].Out == 64u && Rows[I].Flags == RKGPU_ESCF_GUEST,
            "escape table row: in %u bytes, out %u bytes, public level (no hDevice required, no Level 2), guests allowed "
            "(flags 0x%x)", (unsigned)Rows[I].In, (unsigned)Rows[I].Out, (unsigned)Rows[I].Flags);
      break;
    }
  }
  Check(Found == 1, "the escape table has exactly one VIDEO_ENC_RESULT row");
  // 0xE0C VIDEO_IEP_RESULT（共享头 rk3588gpu_wddm.h 的视频提交结构）：与 0xE0A 同属性、同入参（复用 rkgpu_esc_video_enc_result_in），出参 264 字节，
  //   偏移逐个锁住（Dect 32、Osd 88、MvHist 152，各自元素数 14 / 16 / 28）
  Check(RKGPU_VIDEO_IEP_RESULT_VERSION == 1u && RKGPU_VIEP_RESULT_RING == 16u &&
        RKGPU_VIEP_DECT_COUNT == 14u && RKGPU_VIEP_OSD_COUNT == 16u && RKGPU_VIEP_MV_COUNT == 28u,
        "IEP2 result: version %u, ring 16, Dect 14, Osd 16, MvHist 28",
        (unsigned)RKGPU_VIDEO_IEP_RESULT_VERSION);
  Check(sizeof(rkgpu_video_iep_result) == 264u && RKGPU_VIDEO_IEP_RESULT_SIZE == 264u,
        "out: rkgpu_video_iep_result is %u bytes", (unsigned)sizeof(rkgpu_video_iep_result));
  Check(offsetof(rkgpu_video_iep_result, Size) == 0 && offsetof(rkgpu_video_iep_result, Version) == 4 &&
        offsetof(rkgpu_video_iep_result, Fence) == 8 && offsetof(rkgpu_video_iep_result, Verdict) == 12 &&
        offsetof(rkgpu_video_iep_result, Status) == 16 && offsetof(rkgpu_video_iep_result, ReadOk) == 20 &&
        offsetof(rkgpu_video_iep_result, UserSeq) == 24 && offsetof(rkgpu_video_iep_result, Dect) == 32 &&
        offsetof(rkgpu_video_iep_result, Osd) == 88 && offsetof(rkgpu_video_iep_result, MvHist) == 152,
        "iep2 header: Size 0, Version 4, Fence 8, Verdict 12, Status 16, ReadOk 20, UserSeq 24, Dect 32, Osd 88, MvHist 152");
  Check(RKGPU_VID_IEP_RD_NONE == 0u && RKGPU_VID_IEP_RD_DONE == 1u && RKGPU_VID_IEP_RD_FAIL == 2u &&
        RKGPU_VID_IEP_RD_TIMEOUT == 3u && RKGPU_VID_IEP_RD_FAULT == 4u,
        "iep2 verdict values 0 none, 1 done, 2 fail, 3 timeout, 4 page fault");
  Found = 0;
  for (I = 0u; I < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); I++) {
    if (Rows[I].Code == RKGPU_ESC_VIDEO_IEP_RESULT) {
      Found = 1;
      Check(Rows[I].In == 16u && Rows[I].Out == 264u && Rows[I].Flags == RKGPU_ESCF_GUEST,
            "escape table row: in %u bytes, out %u bytes, public level (guests allowed, flags 0x%x)",
            (unsigned)Rows[I].In, (unsigned)Rows[I].Out, (unsigned)Rows[I].Flags);
      break;
    }
  }
  Check(Found == 1, "the escape table has exactly one VIDEO_IEP_RESULT row");
  // 0xE08 的编码段（版本 3 的 144 字节前缀）、在途作业段（版本 4，168 字节）、VDPU121、rkjpegd 两段（版本 5，
  //   264 字节）逐字段偏移锁在 VID-PLAT-DIAG state layout（版本 6 的四个段、版本 7 的运行时电源段、版本 8 的 VEPU121 四段、版本 9 的
  //   RGA3 三段与版本 10 的 IEP2 段在 hosttest_core 的 TestVidState 逐字段锁住）：这里只确认码号、版本与长度
  Check(RKGPU_ESC_VIDEO_STATE == 0xE08u && RKGPU_VIDEO_STATE_VERSION == 10u && sizeof(rkgpu_video_state) == 1400u &&
        offsetof(rkgpu_video_state, EncLast) == 140,
        "VIDEO_STATE is 0xE08, version 10, 1400 bytes, EncLast at 140 (locked field by field in H65)");
  printf("VID-PLAT-DIAG result layout: %d checks\n", gCount - Before);
}
int
main (void)
{
  printf("hosttest1: stage 1 host self-test (H1 uapi layout, H2 ureq)\n");
  H1PanthorStructs();
  H1DrmStructs();
  H1Constants();
  H1Errno();
  H2View();
  H2Ranges();
  H2Objects();
  H64VideoSubmitFormat();
  H65VideoState();
  H66VideoProbe();
  H67VideoEncResult();
  printf("\nhosttest1: %d checks, %d failed\n", gCount, gFail);
  printf("RESULT: %s", gFail ? "FAIL" : "PASS");
  if (gFail) {
    printf(" (%d)", gFail);
  }
  printf("\n");
  return gFail;
}
