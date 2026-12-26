// vmmu.h：视频单元影子页表（VID-MMU-SHAD，实现在 vmmu.c）对分页执行路径与进程销毁交出的入口原型。
//   这是两个入口唯一的一份声明：定义方 vmmu.c、登记方 device.c（RKG_PG_HOOKS.VidShadSync）与主机单测
//   test/kshim/test_kmd_video.c、test/kshim/test_kmd_mem.c 包含本头，paging.c 经表调钩子，ddi.c 包含本头调进程销毁的
//   交出；形参个数或类型只改一处时编译器直接报错（原先三处手抄，链接期没有诊断）。用途、调用条件与锁见 vmmu.c 两个定义之前的注释。
//   只依赖 render.h（PRKG_PROCESS；它自带 rk3588gpu.h 的 PGPU_DEVICE、SAL 与基本类型），形参类型与 vmmu.c 的定义逐字相同，
//   本头可以单独包含。
// 文档：VID-MMU-SHAD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "render.h"      // PRKG_PROCESS；经 rk3588gpu.h 带来 PGPU_DEVICE、SAL 注解与 VOID / UINT32 / ULONG64

// 分页执行路径的钩子：RkgPgExecUpdate / RkgPgExecCopy（paging.c）经 RKG_PG_HOOKS.VidShadSync 对每条页表记录调一次。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgVidShadHook(_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_PROCESS P, _In_ UINT32 Op, _In_ ULONG64 FirstVa,
                    _In_ UINT32 Count, _In_ UINT32 Level, _In_opt_ const volatile ULONG64 *Tab, _In_ UINT32 StartIndex,
                    _In_opt_ const VOID *Src, _In_opt_ const VOID *Dst);

// 进程销毁时交出或释放它的影子页表：RkgDxgkDestroyProcess（ddi.c）持 PagingLock 调。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgVidShadRelease(_In_opt_ PRKG_PROCESS P);
