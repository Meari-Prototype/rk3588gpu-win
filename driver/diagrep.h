// diagrep.h：诊断报告两个 DDI（WDDM 2.4）的支持表与受理判定。
// 文档：KMD-DIAG-DREP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 qiname.h：header-only 纯函数，不包含 ntddk.h / rk3588gpu.h，内核（diagrep.c、ddi.c）与主机单测
// （test/hosttest_core.c 的 KMD-DIAG-DREP 组）编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。
//
// 类别与类型位照 WDK 头 dispmprt.h 的 DXGK_DIAGNOSTIC_CATEGORIES 与 DXGK_DIAGTYPE_*：
//   Notifications（0x1）：PanelSelfRefreshSoftware（0x1）、PanelSelfRefreshHardware（0x2）；
//   Progressions（0x2，WDDM 2.5 起）：SyncLockEnableSync（0x1）。
// 本驱动的支持表恒为 0，三位取自哪里与三条原因写在 diagrep.c 的 RkgDiagRepCaps。判定次序、两个 DDI 的回码与
// 日志行见 docs/kmd/diagnostics/diag-report/reference.md。
#pragma once

#include "rk3588gpu_wddm.h"

// 类别位：DXGK_DIAGCAT_NOTIFICATIONS_MASK 与 DXGK_DIAGCAT_PROGRESSIONS_MASK（2.5 起）。本驱动最低 2.7 档，
// 两位都在；类别合法当且仅当恰好一位，Reserved 位（0xFFFFFFFC 的任意位）都不合法。
#define RKG_DIAGREP_CAT_NOTIFICATIONS  0x1u
#define RKG_DIAGREP_CAT_PROGRESSIONS   0x2u
#define RKG_DIAGREP_CAT_COUNT          2u

// 类型位：Notifications 两位（DXGK_DIAG_NOTIFICATIONS_PSR_*_MASK），Progressions 一位
// （DXGK_DIAG_PROGRESSIONS_SYNCLOCK_ENABLE_SYNC_MASK）。
#define RKG_DIAGREP_NOTIF_PSR_SW       0x1u
#define RKG_DIAGREP_NOTIF_PSR_HW       0x2u
#define RKG_DIAGREP_PROG_SYNCLOCK      0x1u

// 判定结果。前三个非成功值都在驱动入口返返回 STATUS_INVALID_PARAMETER；英文名供日志，见 RkgDiagRepVerdictName。
typedef enum _RKG_DIAGREP_VERDICT {
  RKG_DIAGREP_OK = 0,          // 受理：支持表已写进两组出参，或请求集合是支持集合的子集
  RKG_DIAGREP_BAD_POINTER,     // 入参指针为空（系统正常调用不会出现）
  RKG_DIAGREP_BAD_CATEGORY,    // 类别不是恰好一个已知位
  RKG_DIAGREP_NOT_SUBSET       // 请求集合里有不受支持的类型（含 Reserved 位）
} RKG_DIAGREP_VERDICT;

// 拒绝原因的下标：入参指针为空、类别非法、请求不是子集。同一个原因只在第一次写详情行，此后只累加
// RejectCount，避免日志被重复行占满。
typedef enum _RKG_DIAGREP_REASON {
  RKG_DIAGREP_R_POINTER = 0,
  RKG_DIAGREP_R_CATEGORY,
  RKG_DIAGREP_R_SUBSET,
  RKG_DIAGREP_R_COUNT
} RKG_DIAGREP_REASON;

// 支持表的输入：三位都为 1 才在对应类别里报出对应的类型。
typedef struct _RKG_DIAG_REP_CAPS {
  uint32_t PsrSw;      // 有至少一个目标的接收端支持面板自刷新（软件方式），且驱动实现了它
  uint32_t PsrHw;      // 同上，硬件方式
  uint32_t SyncLock;   // 驱动在 SetTimingsFromVidPn 里实现了同步锁
} RKG_DIAG_REP_CAPS;

// 适配器里保存的状态。Enabled 是 Control 最近一次记入的集合（集合以外的一律视为关）；两个 DDI 的调用次数
// 单独计数，不进 Diag.Ddi[]：那张表是 0xE01 对用户态的接口，已满 64 项，加项会改 ABI。
typedef struct _RKG_DIAG_REP {
  volatile long Enabled[RKG_DIAGREP_CAT_COUNT];         // 下标见 RkgDiagRepCategoryIndex
  volatile long QueryCalls;                             // QueryDiagnosticTypesSupport 被调次数
  volatile long ControlCalls;                           // ControlDiagnosticReporting 被调次数
  volatile long RejectSeen[RKG_DIAGREP_R_COUNT];        // 非 0 = 该原因已写过详情行
  volatile long RejectCount[RKG_DIAGREP_R_COUNT];       // 各原因的拒绝次数（含写详情的那一次）
} RKG_DIAG_REP;

// 类别到下标：Notifications 为 0，Progressions 为 1，其余（含 Reserved 位）回 -1。
static __inline int32_t
RkgDiagRepCategoryIndex (uint32_t Category)
{
  if (Category == RKG_DIAGREP_CAT_NOTIFICATIONS) {
    return 0;
  }
  if (Category == RKG_DIAGREP_CAT_PROGRESSIONS) {
    return 1;
  }
  return -1;
}

// 支持表。两类诊断都是驱动在事件发生时上报，不改变显示状态，因此都归非侵入；本驱动的三位恒为 0，两组出参
// 因此都是 0。类别非法时不写两组出参，返回 RKG_DIAGREP_BAD_CATEGORY。
static __inline RKG_DIAGREP_VERDICT
RkgDiagRepSupport (uint32_t Category, const RKG_DIAG_REP_CAPS *Caps, uint32_t *Noninvasive, uint32_t *Invasive)
{
  uint32_t Non = 0;

  if (RkgDiagRepCategoryIndex(Category) < 0) {
    return RKG_DIAGREP_BAD_CATEGORY;
  }
  if (Category == RKG_DIAGREP_CAT_NOTIFICATIONS) {
    if (Caps->PsrSw != 0u) {
      Non |= RKG_DIAGREP_NOTIF_PSR_SW;
    }
    if (Caps->PsrHw != 0u) {
      Non |= RKG_DIAGREP_NOTIF_PSR_HW;
    }
  } else {
    if (Caps->SyncLock != 0u) {
      Non |= RKG_DIAGREP_PROG_SYNCLOCK;
    }
  }
  if (Noninvasive != NULL) {
    *Noninvasive = Non;
  }
  if (Invasive != NULL) {
    *Invasive = 0;
  }
  return RKG_DIAGREP_OK;
}

// Control 的受理判定：类别非法返回 RKG_DIAGREP_BAD_CATEGORY；请求集合不是"非侵入 ∪ 侵入"的子集回
// RKG_DIAGREP_NOT_SUBSET（Reserved 位不在支持集合里，同样落到这一条）；请求为 0 一定成功。支持集合写进
// *Supported，供拒绝时的日志写出原值。
static __inline RKG_DIAGREP_VERDICT
RkgDiagRepControlVerdict (uint32_t Category, uint32_t Requested, const RKG_DIAG_REP_CAPS *Caps, uint32_t *Supported)
{
  uint32_t             Non = 0;
  uint32_t             Invasive = 0;
  RKG_DIAGREP_VERDICT  Verdict;

  if (Supported != NULL) {
    *Supported = 0;
  }
  Verdict = RkgDiagRepSupport(Category, Caps, &Non, &Invasive);
  if (Verdict != RKG_DIAGREP_OK) {
    return Verdict;
  }
  if (Supported != NULL) {
    *Supported = Non | Invasive;
  }
  if ((Requested & ~(Non | Invasive)) != 0u) {
    return RKG_DIAGREP_NOT_SUBSET;
  }
  return RKG_DIAGREP_OK;
}

// 判定结果的英文名，供日志。名字只描述原因，不带对象的取值；取值由调用者另写。
static __inline const char *
RkgDiagRepVerdictName (RKG_DIAGREP_VERDICT Verdict)
{
  switch (Verdict) {
  case RKG_DIAGREP_OK:           return "ok";
  case RKG_DIAGREP_BAD_POINTER:  return "pointer null";
  case RKG_DIAGREP_BAD_CATEGORY: return "category not exactly one known bit";
  case RKG_DIAGREP_NOT_SUBSET:   return "not a subset of the supported types";
  default:                       return "?";
  }
}

// 拒绝原因的名字，供停止设备时的计数行（RkgDiagLogCounters）。
static __inline const char *
RkgDiagRepReasonName (uint32_t Reason)
{
  switch (Reason) {
  case RKG_DIAGREP_R_POINTER:  return "rejected_pointer";
  case RKG_DIAGREP_R_CATEGORY: return "rejected_category";
  case RKG_DIAGREP_R_SUBSET:   return "rejected_subset";
  default:                     return "?";
  }
}
