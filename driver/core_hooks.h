// core_hooks.h：非 L4 核心文件调显示、视频与 L4 的登记表 RKG_CORE_HOOKS——整个 GPU 的运行时下电与上电（gpu_rtpm.c）、
//   MCU 启动失败时 vop_mmu 的交还记录与现场读数（fw.c）、光圈段就绪位与页表目录（alloc.c 建分配）、描述分配时的刷新率
//   与旋转（alloc.c）、整卡复位时视频单元的慢复位（reset.c）、GDI 位块记录的执行端（hwq_exec.c）、视频节点的节点表
//   （report.c）、挂起卡住时 vop_mmu 的现场读数（group.c）。device.c 的 AddDevice 登记一份静态常量表（kRkgCoreHooks），
//   这些核心文件只经它调显示、视频与 L4；只包含 rk3588gpu.h，不包含显示、视频与 L4 的头。取值与理由见
//   docs\kmd\lifecycle\start-stop\design.md 的"核心文件调上层的表"。
// 文档：KMD-LC-START
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu.h"

struct _RKG_DISP;
struct _RKG_VOPMMU_HANDBACK;
struct _RKG_DISP_BLT_REC;
struct _RKG_VID_NODE_TABLE;

// 非 L4 核心文件（gpu_rtpm.c、fw.c、alloc.c、reset.c、hwq_exec.c、report.c、group.c）调显示、视频与 L4 只经这张表：device.c 的 AddDevice 登记一份静态
//   常量表，早于 RkgEngineInit 与把设备上下文交给 dxgkrnl，设备生命期内不变。表里每一项都是原来点名调用的那个函数，
//   固定表与点名调用逐字等价，这些核心文件因此不进驱动的调用大环。调用方不判表指针与表项为空（同 IrqSinks、PgHooks）。
//   写法与 hw.c 的 RKG_IRQ_SINKS（irq_sink.h）、vm.c / paging.c 的 RKG_PG_HOOKS（pg_hooks.h）相同；新增一项只改本结构
//   与 device.c 的表，一律追加到结构末尾。
typedef struct _RKG_CORE_HOOKS {
  // 整个 GPU 的运行时下电：gpu_rtpm.c 的 gpuRtpmDo（DOWN，切换工作项里）调。device.c 的 GpuRtpmPowerOffLocked（选档线程
  //   停止换档 → 温断电）。PASSIVE，调用者持 CtlLock
  _IRQL_requires_(PASSIVE_LEVEL) NTSTATUS (*GpuPowerOff)(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Source);
  // 整个 GPU 的运行时上电：gpu_rtpm.c 的 gpuRtpmDo（UP）与 RkgGpuRtpmSuspend（停止之前的同步唤醒）调。device.c 的
  //   GpuRtpmPowerOnLocked（温重启 → 选档线程继续；失败时冷 bringup）。PASSIVE，调用者持 CtlLock
  _IRQL_requires_(PASSIVE_LEVEL) NTSTATUS (*GpuPowerOn)(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Source);
  // 本映像里上一次停机交回的记录：fw.c 的 GpuFwStartFailReport（MCU 启动失败）调。vopmmu.c 的 RkgVopMmuHandbackGet。
  //   提供方的原型在 vopmmu.h（不含内核头），所以以下 vop_mmu 各项只用 C 基本类型、不写 SAL（同 RKG_PG_HOOKS.AperturePa）
  void (*VopHandbackGet)(struct _RKG_VOPMMU_HANDBACK *Out);
  // 设备硬件键下的交还记录：fw.c 的 GpuFwStartFailReport 调。dispout_core.c 的 RkgVopMmuHandbackLoad（读注册表，PASSIVE）
  uint32_t (*VopHandbackLoad)(void *Pdo, struct _RKG_VOPMMU_HANDBACK *Out);
  // 此刻两组 vop_mmu 的 STATUS：fw.c 的 GpuFwStartFailReport 与 group.c 的 RkgCsgSuspStuckNoteLocked（挂起卡住的现场行）调。
  //   vopmmu.c 的 RkgVopMmuStatusNow（任何 IRQL）
  uint32_t (*VopStatusNow)(uint32_t *Status0, uint32_t *Status1);
  // 交还与断电先后的读法行：fw.c 的 GpuFwStartFailReport 调。vopmmu.c 的 RkgVopMmuLogPowerOrder
  void (*VopLogPowerOrder)(const struct _RKG_VOPMMU_HANDBACK *Hb, const char *Src);
  // 光圈段的就绪位：alloc.c 的 RkgDxgkCreateAllocation（F_SCANOUT_TEST 的拒绝、段计划的入参与创建行）与 group.c 的
  //   RkgCsgSuspStuckNoteLocked（挂起卡住的现场行）调。vopmmu.c 的 RkgVopMmuReady
  uint32_t (*VopReady)(void);
  // 光圈段页表目录的物理地址（0 = 页表没建）：alloc.c 的 RkgDxgkCreateAllocation 调。vopmmu.c 的 RkgVopMmuTableDirPa
  uint64_t (*VopTableDirPa)(void);
  // 描述分配的刷新率：alloc.c 的 RkgDxgkDescribeAllocation 对共享表面（Surf != 0）调。dispout_vidpn.c 的
  //   RkgDispCommitRefreshRate（按宽高取已提交模式的刷新率）。PASSIVE
  D3DDDI_RATIONAL (*DispRefreshRate)(_In_opt_ struct _RKG_DISP *Disp, _In_ ULONG Width, _In_ ULONG Height);
  // 描述分配的旋转：alloc.c 的 RkgDxgkDescribeAllocation 每次都调。dispout_vidpn.c 的 RkgDispDescribeRotation。PASSIVE
  D3DDDI_ROTATION (*DispRotation)(VOID);
  // 整卡复位之后清视频队列并复位视频单元：reset.c 的 RkgResetRun（第 ⑧ 步之后）调。vid_reset.c 的 RkgVidSlowReset。
  //   提供方的原型不写 SAL 与 IRQL 注解，这一项按调用方的约定写：PASSIVE，调用者持 CtlLock
  _IRQL_requires_(PASSIVE_LEVEL) VOID (*VidSlowReset)(_In_ PGPU_DEVICE Dev);
  // GDI 位块记录的执行端：hwq_exec.c 的 RkgHwqExecGdiRecord 对登记过的 'DBLT' 记录的栈上拷贝调（在 __try 里）。
  //   dispout_blt.c 的 RkgDispBltExecute。PASSIVE，调用者持 PagingLock
  _IRQL_requires_(PASSIVE_LEVEL) NTSTATUS (*DispBltExec)(_In_ PGPU_DEVICE Dev, _In_ ULONG Fence,
                                                         _In_ const struct _RKG_DISP_BLT_REC *Rec);
  // 视频节点表（节点序 → 引擎号）：report.c 的 RkgReportLastOf 对节点序不为 0 的上报调。video_hw.c 的
  //   RkgVidNodeTableGet。提供方的原型不写 SAL 与 IRQL 注解；三个上报入口不高于 DISPATCH，节点表任意 IRQL 可读
  const struct _RKG_VID_NODE_TABLE *(*VidNodeTable)(_In_ PGPU_DEVICE Dev);
  // vop_mmu 的页错误累计数：group.c 的 RkgCsgSuspStuckNoteLocked（挂起卡住的现场行）调。vopmmu.c 的 RkgVopMmuFaultCount
  uint64_t (*VopFaultCount)(void);
} RKG_CORE_HOOKS;
