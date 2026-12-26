// pgproc.h：DxgkDdiDestroyProcess 在 paging.c 的两段——前半 RkgPgDestroyBegin 与摘出活进程表 RkgPgProcLiveRemove。
//   编排（paging.c 前半 → 持 PagingLock 摘出活进程表 → 清视频作业 → 还影子页表 → 放锁 → 拆 VM）在 ddi.c 的
//   RkgDxgkDestroyProcess：ddi.c 在 L4，向下调 vid_reset.c、vmmu.c、vm.c、paging.c 不成环，paging.c 因此不再点名调视频。
//   虚拟机进程的退出清理（RkgPvVmWorkerCleanup、RkgPvVmGuestTeardown）留在前半里，组终止照旧经 RKG_PG_HOOKS.GroupsTerm。
//   只包含 render.h；只由 paging.c、ddi.c 包含。取舍见 docs\kmd\memory\page-tables\design.md 的 KMD-MEM-PT-PROC 一节。
// 文档：KMD-MEM-PT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "render.h"

// DestroyProcess 的前半（paging.c）：查句柄 → 计数 DDI → 未知句柄写 W 行、返回 NULL → I 行 → 计数 → magic 失效 →
//   虚拟机进程的退出清理（工作者先、来宾后；组终止经 RKG_PG_HOOKS.GroupsTerm）→ 链接位全清。PASSIVE，不持锁调
_IRQL_requires_(PASSIVE_LEVEL) _Ret_maybenull_ PRKG_PROCESS RkgPgDestroyBegin(_In_opt_ PGPU_DEVICE Dev, _In_opt_ HANDLE hKmdProcess);
// 摘出活进程表（paging.c）：调用者持 P->Dev->PagingLock（RkgLockAcquire 不升 IRQL），函数内取 DevListLock。PASSIVE
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgPgProcLiveRemove(_In_ PRKG_PROCESS P);
