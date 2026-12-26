// vmfault.h：用户 AS 与 AS0 页错误的处置入口 RkgSchedHandleMmuFaults（group.c）与它调的 vm.c 分段入口。处置次序
//   （逐 AS 写子队列现场、取硬件队列归属、杀组、放引用）在 group.c；vm.c 只读寄存器、填现场、关 AS、写归属行与现场
//   扫描行，不调 group.c、submit.c。AS0 的复位请求与 RkgCpuEvPost 留在 RkgVmFaultsTake 的 AsLock 循环里：同一批里
//   AS0 的复位请求要排在别的 AS 停用超时之前（RkgResetRequest 只记第一次判死的原因），CPU 事件的置位点要同时拿到
//   VM 与进程指针。只包含 render.h；只由 vm.c、group.c、submit.c 与主机单测包含。取舍见
//   docs\kmd\recovery\page-faults\design.md 第 1 节。
// 文档：KMD-RCV-PF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "render.h"

// ---- group.c：处置次序 ----------------------------------------------------------------------------------------------

// 调度线程在 RKG_WAKE_MMU 时以 PendingMmu 调用（submit.c 两处；经 hw.c 的 DPC 接线）。
// 用户 AS 的故障现场（AS、FAULTSTATUS、FAULTADDRESS、进程 dxgk 句柄、肇事包 fence）写进 Out[]（*OutCount 项，
// ≤ GPU_AS_COUNT），由调度线程在锁外上报 DMA_PAGE_FAULTED。AS0 的故障仍按整机复位处理，不进 Out。调用者不持锁
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgSchedHandleMmuFaults(_In_ PRKG_ENGINE Eng, _In_ ULONG AsBits,
                                                            _Out_writes_(GPU_AS_COUNT) RKG_FAULT_INFO *Out,
                                                            _Out_ PULONG OutCount);

// ---- vm.c 的分段入口：只给 RkgSchedHandleMmuFaults 用 -----------------------------------------------------------------

// 引擎在运行（READY / RESETTING）且硬件可访问（HwOn、不是 BROKEN）。调用者持 HwGate 共享
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgVmFaultHwOk(_In_ PRKG_ENGINE Eng);
// 现场扫描的第 1 步取 VM：清零 ScanVm[]；Parameters\PfScan 开且 AsBits 有用户 AS 位时，在 AsLock 下给各出错 AS 上的 VM
// 加引用记进 ScanVm[]（调用者在放门之后逐个 RkgVmPut）。调用者持 HwGate 共享、不持 AsLock（函数内取放 AsLock）
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmFaultScanVms(_In_ PRKG_ENGINE Eng, _In_ ULONG AsBits,
                                                      _Out_writes_(GPU_AS_COUNT) RKG_VM **ScanVm);
// 现场扫描的登记（单个 AS）：本次设备启动的前 RkgPfFirstLimit(RKG_PF_DUMP_MAX) 次返回序号 n（pfscan #n）并读出错地址进
// *FaultVa；超出时只在第一次写一行 I、返回 0（不读寄存器，*FaultVa 置 0）。调用者持 HwGate 共享、不持 AsLock
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgVmPfScanClaim(_In_ PRKG_ENGINE Eng, _In_ RKG_VM *Vm, _In_ ULONG As,
                                                      _Out_ PULONG64 FaultVa);
// 读现场、关 AS（AsLock 循环）：逐个出错 AS 读 FAULTSTATUS / FAULTADDRESS、写 E 行、清 INT_CLEAR；AS0 关中断屏蔽位、
// 排 MCU_FAULT 复位；用户 AS 的现场填进 Out[]（*OutCount 从 0 起）、标 VM、置 CPU 事件、停用该 AS。返回加了引用的故障
// VM 个数（Faulted[0..返回值)，FaultIdx[i] 是 Faulted[i] 对应的 Out[] 下标；调用者在放门之后逐个 RkgVmPut）。
// 调用者持 HwGate 共享、不持 AsLock（函数内取放 AsLock）
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgVmFaultsTake(_In_ PRKG_ENGINE Eng, _In_ ULONG AsBits,
                                                     _Out_writes_to_(GPU_AS_COUNT, *OutCount) RKG_FAULT_INFO *Out,
                                                     _Out_ PULONG OutCount,
                                                     _Out_writes_to_(GPU_AS_COUNT, return) RKG_VM **Faulted,
                                                     _Out_writes_to_(GPU_AS_COUNT, return) PULONG FaultIdx);
// 一个故障 VM 的诊断行：归属行（映射变更表）；ScanNth 非 0 时做现场扫描的第 2～5 步并写 pfscan #n done，否则 PfScan
// 关时写缺省的堆现场。只读、写日志，不改处置的结果与次序。调用者不持 AsLock 与 HwGate、持 VM 引用
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmFaultDiag(_In_ PRKG_ENGINE Eng, _In_ RKG_VM *Vm, _In_ const RKG_FAULT_INFO *F,
                                                   _In_ ULONG ScanNth);
