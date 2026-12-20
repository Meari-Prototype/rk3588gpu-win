// bstor_calc.c：共享后备存储的纯判定——建分配时"能不能共享"的原因码，以及后备存储地址能不能用。
// 文档：KMD-MEM-BSTOR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据 docs/kmd/memory/shared-backing-store/design.md 的 KMD-MEM-BSTOR-NEW 一节（建分配的判定次序）与 platform.md（系统的调用条件）。
// 本文件不包含 ntddk.h 与 rk3588gpu.h，类型用定宽整数，才能进主机单测 test/run-core.ps1 的 KMD-MEM-BSTOR 组；
// 内核侧（alloc.c、bstor.c）编同一份。
#include "bstor.h"

// 建分配时的判定，次序固定：
//   1. 私有数据没有 RKG_ALLOC_PRIV_F_SHARE_KMD → 不请求（调用方不调判定之后的任何新代码）。
//   2. 系统没有打开这个特性 → 拒绝。dxgkrnl 不核特性是否打开，驱动必须自己守"先问系统、打开才置位"的次序。
//   3. 段集合不是只有光圈段（0x1）→ 拒绝。系统的要求是"only in the aperture memory segment"，本驱动只报光圈段一个，
//      合法集合就是 0x1。
//   4. 不是共享分配（DXGK_CREATEALLOCATIONFLAGS.Resource 为 0）→ 拒绝。驱动看不到 CreateShared（那一位在
//      DXGK_CREATEALLOCATIONFLAGS 里没有），而 CreateShared 必带 CreateResource，所以按 Resource 判；
//      真正的"共享"由 dxgmms2 在建分配时独立核。
//   5. 后备是已有系统内存（跨适配器堆），或带主表面、扫描测试、可显示候选三个上屏标志位之一 → 拒绝。系统的规则里
//      "can't use existing system memory as backing store"；上屏分配的后备由 VidMm 按段放置，不能把系统空间的一个
//      视图视为它的后备用。
//   6. 其余 → 可以共享。
uint32_t
RkgBstorAllocVerdict (uint32_t PrivFlags, uint32_t SegSet, uint32_t Shared, uint32_t ExistingSysMem, uint32_t OsEnabled)
{
  if ((PrivFlags & (uint32_t)RKG_ALLOC_PRIV_F_SHARE_KMD) == 0u) {
    return RKG_BSTOR_ALLOC_NOT_REQUESTED;
  }
  if (OsEnabled == 0u) {
    return RKG_BSTOR_R_OS_OFF;
  }
  if (SegSet != 0x1u) {
    return RKG_BSTOR_R_SEGMENT_SET;
  }
  if (Shared == 0u) {
    return RKG_BSTOR_R_NOT_SHARED;
  }
  if (ExistingSysMem != 0u) {
    return RKG_BSTOR_R_EXISTING_SYSMEM;
  }
  if ((PrivFlags & (uint32_t)RKG_ALLOC_PRIV_F_SCANOUT) != 0u) {
    return RKG_BSTOR_R_SCANOUT;
  }
  if ((PrivFlags & (uint32_t)RKG_ALLOC_PRIV_F_SCANOUT_TEST) != 0u) {
    return RKG_BSTOR_R_SCANOUT_TEST;
  }
  if ((PrivFlags & (uint32_t)RKG_ALLOC_PRIV_F_DISPLAYABLE) != 0u) {
    return RKG_BSTOR_R_DISPLAYABLE;
  }
  return RKG_BSTOR_ALLOC_OK;
}

// 系统交来的后备存储是节对象经 MmMapViewInSystemSpace 得到的系统空间视图（可分页、按页对齐、没有 MDL 锁页）。
// 空指针与不对齐的地址都不能记：地址本身不做访问，只按字节原样交出。
uint32_t
RkgBstorBackingOk (uint64_t Backing)
{
  return (Backing != 0u && (Backing & 0xFFFu) == 0u) ? 1u : 0u;
}

// 日志用的英文名。同一原因只在第一次写全行（计数在 RKG_BSTOR_DEV.Refused），行里带这个名字。
const char *
RkgBstorReasonName (uint32_t Reason)
{
  static const char *const Names[RKG_BSTOR_R_COUNT] = {
    [RKG_BSTOR_ALLOC_NOT_REQUESTED] = "not requested (no RKG_ALLOC_PRIV_F_SHARE_KMD)",
    [RKG_BSTOR_ALLOC_OK]            = "accepted",
    [RKG_BSTOR_R_OS_OFF]            = "the OS did not enable SHARE_BACKING_STORE_WITH_KMD",
    [RKG_BSTOR_R_SEGMENT_SET]       = "the segment set is not only the aperture segment",
    [RKG_BSTOR_R_NOT_SHARED]        = "the allocation is not shared (flags.Resource is 0)",
    [RKG_BSTOR_R_EXISTING_SYSMEM]   = "the allocation is backed by existing system memory",
    [RKG_BSTOR_R_SCANOUT]           = "the allocation is a scanout primary (F_SCANOUT)",
    [RKG_BSTOR_R_SCANOUT_TEST]      = "the allocation is a scanout test allocation (F_SCANOUT_TEST)",
    [RKG_BSTOR_R_DISPLAYABLE]       = "the allocation is a displayable candidate (F_DISPLAYABLE)",
    [RKG_BSTOR_R_ARGS]              = "the DDI arguments are NULL",
    [RKG_BSTOR_R_ADDR]              = "the backing store address is NULL or not page aligned",
    [RKG_BSTOR_R_HANDLE]            = "the allocation handle is not a shared allocation of this driver",
    [RKG_BSTOR_R_NO_MEMORY]         = "out of memory for the backing store entry",
  };

  return (Reason < RKG_BSTOR_R_COUNT && Names[Reason] != NULL) ? Names[Reason] : "?";
}
