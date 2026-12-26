// ddi_priv.h：ddi.c 与 ddi_ctx.c、ddi_submit.c、ddi_tdr.c、ddi_misc.c、ddi_disp.c 共用的内部声明，只给这六个 .c 包含：
//   原 ddi.c 第 0 节的句柄 → 上下文（RkgContextFromHandle）与观察日志限频的槽位和闸门（RKG_OBS_*、RkgObs；两个 static
//   函数改成头内联，计数数组 RkgObsCount 仍定义在 ddi.c），以及几份之间互调、wddmif.h 里没有原型的函数与常量。其余 DDI
//   的原型在 wddmif.h（按 DXGKDDI_* typedef 写）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-ENTRY
#pragma once

#include "ddilevel.h"           // 级别 → 接口版本、WDDMVersion、名字；没有全局宏时按 RKG_DDI_LEVEL 回退。
                                // 必须在 wddmif.h 之前：d3dkmddi.h / dispmprt.h 用 DXGKDDI_INTERFACE_VERSION 选布局
#include "wddmif.h"

// 0. 句柄 → 上下文（hContext 是本驱动建的簿记对象，校验 magic 后取）；ddi_ctx.c、ddi_submit.c、ddi_misc.c、ddi_disp.c 调

static __inline PRKG_CONTEXT
RkgContextFromHandle (HANDLE hContext)
{
  PRKG_CONTEXT C = (PRKG_CONTEXT)hContext;

  return (C != NULL && C->Magic == RKG_CONTEXT_MAGIC) ? C : NULL;
}

// ddi.c 第 0 节：观察日志限频的槽位与闸门（ddi_submit.c、ddi_disp.c 与 ddi.c 的 RkgLog* 用）
// 观察日志限频：每槽前 16 次逐条，之后每 256 次一条（行里的 #N = 累计次数）。模块级计数，只进日志
enum { RKG_OBS_NULLSUBMIT, RKG_OBS_PRESENT, RKG_OBS_SUBMIT, RKG_OBS_CTLINT, RKG_OBS_DESCRIBE, RKG_OBS_GETSTD, RKG_OBS_CREATE, RKG_OBS_OPEN,
       RKG_OBS_DESCRIBE_FAIL, RKG_OBS_FLIP, RKG_OBS_PRESENT_FLAGS, RKG_OBS_SUB_FENCE,
       RKG_OBS_SLOTS };      // DESCRIBE_FAIL / FLIP / PRESENT_FLAGS：Describe 失败 / Flip 类 Present 成功 / 提交上的 Present 标志；SUB_FENCE：普通提交带了被忽略的队列栅栏
extern volatile LONG RkgObsCount[RKG_OBS_SLOTS];       // 定义在 ddi.c

static __inline BOOLEAN
RkgObs (_In_ ULONG Slot, _Out_ LONG *Nth)
{
  *Nth = InterlockedIncrement(&RkgObsCount[Slot]);
  return (BOOLEAN)(*Nth <= 16 || (*Nth % 256) == 0);
}

// ddi_ctx.c：节点序超出报出的节点数时的拒绝（ddi_tdr.c、ddi_misc.c 的按节点查询也调）
NTSTATUS RkgVidNodeRefuse (_In_ PGPU_DEVICE Dev, _In_ ULONG Nodes, _In_ UINT NodeOrdinal, _In_z_ PCSTR Api);

// ddi_tdr.c：3.2 的第二版调试信息入口（wddmif.h 只声明了第一版）
#if RKG_DDI_LEVEL >= 32
NTSTATUS APIENTRY RkgDxgkCollectDbgInfo2(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_COLLECTDBGINFO2 pCollectDbgInfo2);
#endif

// ddi_misc.c：热控接口的 GUID（ddi.c 的 RkgLogQueryInterface 也按它认接口）
extern const GUID RkgThermalCoolingGuid;

// ddi_disp.c：Display 变体的三个桩（只在 !RKG_MCDM 编入，DriverEntry 挂表）
#if !(defined(RKG_MCDM) && RKG_MCDM)
NTSTATUS APIENTRY RkgDxgkSubmitCommandStub (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SUBMITCOMMAND pSubmitCommand);
NTSTATUS APIENTRY RkgDxgkPresentStub (IN_CONST_HANDLE hContext, INOUT_PDXGKARG_PRESENT pPresent);
NTSTATUS APIENTRY RkgDxgkControlInterruptStub (IN_CONST_HANDLE hAdapter, IN_CONST_DXGK_INTERRUPT_TYPE InterruptType, IN_BOOLEAN EnableInterrupt);
#endif

// ddi_disp.c：DriverEntry 挂不挂两个周期帧通知的 DDI（MCDM 下恒 FALSE）
BOOLEAN RkgPfnSwitchOn (VOID);
