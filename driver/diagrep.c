// diagrep.c：DxgkDdiQueryDiagnosticTypesSupport 与 DxgkDdiControlDiagnosticReporting（WDDM 2.4）。
// 文档：KMD-DIAG-DREP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 两个 DDI 都在 PASSIVE，只读写适配器上下文里的集合与计数，不访问硬件、不等锁。支持表与判定次序在 diagrep.h 的
// 纯函数里（主机单测编同一份），本文件只搬运参数、记日志与计数。两类诊断本驱动都不支持任何类型，原因见
// RkgDiagRepCaps 与 docs/kmd/diagnostics/diag-report/design.md。
// 两个入口只在 Display 变体挂进初始化表；只计算变体两个都不挂（ddi.c 的 DriverEntry），本文件仍然编入，入口不被调。
//
// 依据：结构与原型取自 WDK 头 dispmprt.h 的 DXGKARG_QUERYDIAGNOSTICTYPESSUPPORT、
// DXGKARG_CONTROLDIAGNOSTICREPORTING 与两个 DDI 原型；系统只在一个 TraceLogging 会话打开诊断 provider 时才调
// （见 docs/external/dxgkrnl/other.md 的"诊断与性能数据"）。
#include "rk3588gpu.h"
#include "wddmif.h"

// 支持表的输入。三位都为 0：
//   1. 本驱动没有内置面板（eDP），面板自刷新的软件与硬件两种都只对内置面板的接收端有定义；
//   2. 外接 DP 的 PSR 同样只对 eDP 接收端有定义，本驱动的 DP 口是 USB-C 交替模式的外接口；
//   3. SetTimingsFromVidPn 没有实现同步锁（driver/dispout_* 里没有 SyncLock）。
// 将来实现面板自刷新或同步锁的模块改这一处，并在本文件加上报函数（DxgkCbReportDiagnostic）。
static RKG_DIAG_REP_CAPS
RkgDiagRepCaps (_In_ PGPU_DEVICE Dev)
{
  RKG_DIAG_REP_CAPS Caps;

  UNREFERENCED_PARAMETER(Dev);
  Caps.PsrSw = 0;
  Caps.PsrHw = 0;
  Caps.SyncLock = 0;
  return Caps;
}

// 计数一次拒绝，返回 TRUE 表示该原因还没写过详情行。计数含写详情的那一次；两个 DDI 可能在两个系统线程上并发，
// 用原子操作让同一原因只有一个调用者拿到 TRUE。
static BOOLEAN
RkgDiagRepFirstReject (_Inout_ PGPU_DEVICE Dev, _In_ ULONG Reason)
{
  if (Reason >= (ULONG)RKG_DIAGREP_R_COUNT) {
    return FALSE;
  }
  InterlockedIncrement(&Dev->DiagRep.RejectCount[Reason]);
  return (InterlockedCompareExchange(&Dev->DiagRep.RejectSeen[Reason], 1, 0) == 0) ? TRUE : FALSE;
}

_Check_return_
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS APIENTRY RkgDxgkQueryDiagnosticTypesSupport (IN_CONST_PVOID MiniportDeviceContext,
                                    INOUT_PDXGKARG_QUERYDIAGNOSTICTYPESSUPPORT pArgQueryDiagnosticTypesSupport)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)MiniportDeviceContext;
  RKG_DIAG_REP_CAPS    Caps;
  RKG_DIAGREP_VERDICT  Verdict;
  uint32_t             Category;
  uint32_t             Noninvasive = 0;
  uint32_t             Invasive = 0;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;               // 没有适配器上下文：没有对象可写日志，直接回码
  }
  InterlockedIncrement(&Dev->DiagRep.QueryCalls);

  if (pArgQueryDiagnosticTypesSupport == NULL) {
    if (RkgDiagRepFirstReject(Dev, RKG_DIAGREP_R_POINTER)) {
      GpuLog('W', "diag report: query rejected (pointer null): pArg NULL; further rejections of this reason are "
             "counted only");
    }
    GpuLog('I', "diag report: query category n/a -> 0x%08x", STATUS_INVALID_PARAMETER);
    return STATUS_INVALID_PARAMETER;
  }

  Category = pArgQueryDiagnosticTypesSupport->DiagnosticCategory.Value;
  Caps = RkgDiagRepCaps(Dev);
  Verdict = RkgDiagRepSupport(Category, &Caps, &Noninvasive, &Invasive);

  if (Verdict != RKG_DIAGREP_OK) {
    if (RkgDiagRepFirstReject(Dev, RKG_DIAGREP_R_CATEGORY)) {
      GpuLog('W', "diag report: query rejected (%s): category 0x%x (one bit per call); further rejections of this "
             "reason are counted only", RkgDiagRepVerdictName(Verdict), Category);
    }
    GpuLog('I', "diag report: query category 0x%x -> 0x%08x", Category, STATUS_INVALID_PARAMETER);
    return STATUS_INVALID_PARAMETER;
  }

  pArgQueryDiagnosticTypesSupport->NoninvasiveTypes.Value = Noninvasive;
  pArgQueryDiagnosticTypesSupport->InvasiveTypes.Value = Invasive;
  GpuLog('I', "diag report: query category 0x%x -> noninvasive 0x%x invasive 0x%x", Category, Noninvasive, Invasive);
  return STATUS_SUCCESS;
}

_Check_return_
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS APIENTRY RkgDxgkControlDiagnosticReporting (IN_CONST_PVOID MiniportDeviceContext,
                                   IN_PDXGKARG_CONTROLDIAGNOSTICREPORTING pArgControlDiagnosticReporting)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)MiniportDeviceContext;
  RKG_DIAG_REP_CAPS    Caps;
  RKG_DIAGREP_VERDICT  Verdict;
  uint32_t             Category;
  uint32_t             Requested;
  uint32_t             Supported = 0;
  int32_t              Index;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  InterlockedIncrement(&Dev->DiagRep.ControlCalls);

  if (pArgControlDiagnosticReporting == NULL) {
    if (RkgDiagRepFirstReject(Dev, RKG_DIAGREP_R_POINTER)) {
      GpuLog('W', "diag report: control rejected (pointer null): pArg NULL; further rejections of this reason are "
             "counted only");
    }
    GpuLog('I', "diag report: control category n/a requested n/a -> 0x%08x", STATUS_INVALID_PARAMETER);
    return STATUS_INVALID_PARAMETER;
  }

  Category = pArgControlDiagnosticReporting->DiagnosticCategory.Value;
  Requested = pArgControlDiagnosticReporting->RequestedDiagnostics.Value;
  Caps = RkgDiagRepCaps(Dev);
  Verdict = RkgDiagRepControlVerdict(Category, Requested, &Caps, &Supported);
  Index = RkgDiagRepCategoryIndex(Category);

  if (Verdict != RKG_DIAGREP_OK) {
    if (Verdict == RKG_DIAGREP_BAD_CATEGORY) {
      if (RkgDiagRepFirstReject(Dev, RKG_DIAGREP_R_CATEGORY)) {
        GpuLog('W', "diag report: control rejected (%s): category 0x%x (one bit per call); further rejections of "
               "this reason are counted only", RkgDiagRepVerdictName(Verdict), Category);
      }
    } else if (RkgDiagRepFirstReject(Dev, RKG_DIAGREP_R_SUBSET)) {
      GpuLog('W', "diag report: control rejected (%s): category 0x%x requested 0x%x supported 0x%x; further "
             "rejections of this reason are counted only", RkgDiagRepVerdictName(Verdict), Category, Requested,
             Supported);
    }
    GpuLog('I', "diag report: control category 0x%x requested 0x%x -> 0x%08x", Category, Requested,
           STATUS_INVALID_PARAMETER);
    return STATUS_INVALID_PARAMETER;
  }

  // 请求集合以外的类型一律视为关，所以整份集合覆盖已经记下的值；请求为 0 时记 0。
  InterlockedExchange(&Dev->DiagRep.Enabled[Index], (LONG)Requested);
  GpuLog('I', "diag report: control category 0x%x requested 0x%x -> 0x%08x", Category, Requested, STATUS_SUCCESS);
  return STATUS_SUCCESS;
}
