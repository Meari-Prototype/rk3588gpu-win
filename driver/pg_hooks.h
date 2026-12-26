// pg_hooks.h：vm.c 与 paging.c 调上层的登记表 RKG_PG_HOOKS——排复位、预留区脱链时挂起组、虚拟机进程的组终止、
//   分页命令表的写栅栏记录、视频单元影子页表的同步、段 1 页表项的光圈换算、光圈段 MAP/UNMAP 的应答、分配查询与
//   驻留簿记。device.c 的 AddDevice 登记一份静态常量表（kRkgPgHooks），vm.c、paging.c 只经它调调度、视频、显示与
//   分配簿记；只包含 rk3588gpu.h，不包含调度、视频、显示的头。取值与理由见 docs\kmd\memory\page-tables\design.md 的
//   "调上层的表"。
// 文档：KMD-MEM-PT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu.h"

struct _RKG_ENGINE;
struct _RKG_VM;
struct _RKG_PROCESS;
struct _RKG_ALLOC_INFO;

// vm.c 与 paging.c 调上层只经这张表：device.c 的 AddDevice 登记一份静态常量表，早于 RkgEngineInit 与把设备上下文交给
//   dxgkrnl，设备生命期内不变。表里每一项本来就能在对应的域没有起来时安全调用，固定表与原来的点名调用逐字等价，
//   vm.c、paging.c 因此不进驱动的调用大环。调用方不判表指针与表项为空（同 IrqSinks、RtpmHub.Sinks）。
//   写法与 hw.c 的 RKG_IRQ_SINKS（irq_sink.h）相同；新增一项只改本结构与 device.c 的表。
typedef struct _RKG_PG_HOOKS {
  // 排一次复位：vm.c 的 AS 命令超时（GpuDevAsSendCmd）、清缓存超时（RkgFlushCaches、AS 停用时的 RkgAsOffFlushCb）与
  //   AS0（MCU）页错误（RkgVmFaultsTake 的 AsLock 循环内）调。reset.c 的 RkgResetRequest（只做原子操作 + 唤醒，
  //   可持任何锁；同一批只记第一次判死的原因）。不高于 DISPATCH
  _IRQL_requires_max_(DISPATCH_LEVEL) VOID (*ResetRequest)(_In_ struct _RKG_ENGINE *Eng, _In_ ULONG Reason);
  // 预留区脱链：paging.c 的驱逐钩子（RkgPgEvictHook）在把通向预留区的上级项写成无效之前、该 VM 有组在槽时调。
  //   group.c 的 RkgGroupVmUnlinked（没有在途作业的组挂起离槽，三个计数）。PASSIVE
  _IRQL_requires_(PASSIVE_LEVEL) VOID (*VmUnlinked)(_In_ struct _RKG_ENGINE *Eng, _In_ struct _RKG_VM *Vm,
                                                    _Out_ PULONG Suspended, _Out_ PULONG KeptBusy, _Out_ PULONG KeptOther);
  // 虚拟机退出清理：paging.c 的 RkgPvVmGuestTeardown（来宾销毁）与 RkgPvVmWorkerCleanup（工作者销毁，逐个快照里的
  //   来宾 VM）调。group.c 的 RkgGroupsOfVmTerminate（该 VM 的全部 WDDM 组终止）。PASSIVE，调用者不持锁
  _IRQL_requires_(PASSIVE_LEVEL) VOID (*GroupsTerm)(_In_ struct _RKG_ENGINE *Eng, _In_ struct _RKG_VM *Vm);
  // 写栅栏记录的执行端：paging.c 的 RkgPagingExecute 执行 SIGNAL_MONITORED_FENCE 记录时调（来源 "paging command table"、
  //   来源对象 NULL、提交号 0）。hwq.c 的 RkgHwqFenceRecExecute。PASSIVE
  _IRQL_requires_(PASSIVE_LEVEL) NTSTATUS (*FenceRecExec)(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR SrcKind, _In_opt_ const VOID *Src,
                                                          _In_ ULONG64 SubmitId, _In_reads_bytes_(Bytes) const VOID *Payload,
                                                          _In_ ULONG Bytes);
  // 视频单元影子页表的同步：paging.c 的 RkgPgExecUpdate（叶级与上级的 UPDATE 记录写完之后）与 RkgPgExecCopy（COPY
  //   记录之后，整张清空 4 GiB 以下）对每条页表记录调一次。vmmu.c 的 RkgVidShadHook。PASSIVE，Dev->PagingLock 之下
  _IRQL_requires_(PASSIVE_LEVEL) VOID (*VidShadSync)(_In_ PGPU_DEVICE Dev, _In_opt_ struct _RKG_PROCESS *P, _In_ UINT32 Op,
                                                     _In_ ULONG64 FirstVa, _In_ UINT32 Count, _In_ UINT32 Level,
                                                     _In_opt_ const volatile ULONG64 *Tab, _In_ UINT32 StartIndex,
                                                     _In_opt_ const VOID *Src, _In_opt_ const VOID *Dst);
  // 段 1（光圈段）渲染页表项的换算：paging.c 的 RkgPgPtePa 在段号为 RKG_SEG_APERTURE 时调。vopmmu.c 的
  //   RkgVopMmuAperturePa（包 RkgVopMmuAperturePte 与三条原因串）：返回 1 = *Pa 是物理页；返回 0 时 *Why（可空）是原因。
  //   提供方的原型在 vopmmu.h（不含内核头），所以只用 C 基本类型、不写 SAL；分页缓冲的生成与执行都在 PASSIVE
  uint32_t (*AperturePa)(uint64_t PageAddress, uint64_t *Pa, const char **Why);
  // 光圈段 MAP/UNMAP 的应答：paging.c 的 RkgDxgkBuildPagingBuffer 收到 MAP/UNMAP_APERTURE_SEGMENT 时调（Dev 是
  //   PGPU_DEVICE、Args 是 DXGKARG_BUILDPAGINGBUFFER *、OpSeq 是该操作的计数序号、IsMap 1 = MAP）。dispout_core.c 的
  //   RkgDispPagingAperture（原型在 vopmmu.h，所以用 void *）。PASSIVE
  _IRQL_requires_(PASSIVE_LEVEL) void (*Aperture)(void *Dev, void *Args, int32_t OpSeq, uint32_t IsMap);
  // 分配查询：paging.c 的 RkgPgBuildUpdate 生成 UPDATE 记录时调（执行时不再访问 hAllocation）。alloc.c 的 RkgAllocQuery。
  //   PASSIVE
  _IRQL_requires_(PASSIVE_LEVEL) BOOLEAN (*AllocQuery)(_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hAllocation,
                                                       _Out_ struct _RKG_ALLOC_INFO *Info);
  // NOTIFY_RESIDENCY 簿记：paging.c 的 RkgDxgkBuildPagingBuffer 当场调（不生成记录）。alloc.c 的 RkgAllocNoteResidency。
  //   PASSIVE
  _IRQL_requires_(PASSIVE_LEVEL) BOOLEAN (*AllocResidency)(_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hAllocation,
                                                           _In_ BOOLEAN Resident, _In_ ULONG SegmentId,
                                                           _In_ ULONG64 PhysicalAddress);
} RKG_PG_HOOKS;
