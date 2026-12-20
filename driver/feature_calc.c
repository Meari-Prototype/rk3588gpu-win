// feature_calc.c：WDDM 3.2 特性表、两种查询与系统侧退回链的纯判定。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-UPG
//
// 特性表：HWSCH 看开关 HwSch = 1，HWFLIPQUEUE 看开关 HwFlipQueue = 1 且本模块已就绪，NATIVE_FENCE 看
// FeatureProbe 的位 0；KMD_SIGNAL_CPU_EVENT 与 SHARE_BACKING_STORE_WITH_KMD 是驱动已实现的特性、恒报支持；
// 其余 8 项不报支持。特性号与 DXGK_DRIVER_FEATURE_* 一一对应 [SDK: shared/d3dukmdt.h DXGK_DRIVER_FEATURE_*]，
// DXGKARG_QUERYFEATURESUPPORT 与 DXGKARGCB_QUERYFEATUREINTERFACE
// 的字段 [SDK: shared/d3dkmddi.h DXGKARG_QUERYFEATURESUPPORT、DXGKARGCB_QUERYFEATUREINTERFACE]。
// 本文件不包含 rk3588gpu.h / ntddk.h，类型用 uint32_t，才能进主机单测 test/run-core.ps1 的 KMD-LC-UPG 组。
#include "feature.h"

// 特性表：驱动类特性 0～5 与 31～37 共 13 项，顺序按号从小到大。五项会报支持：HWSCH 看开关 Parameters\HwSch 是否
// 等于 1，HWFLIPQUEUE 看开关 Parameters\HwFlipQueue 是否为 1 且本模块已就绪，NATIVE_FENCE 看 Parameters\FeatureProbe
// 的位 0，KMD_SIGNAL_CPU_EVENT 与 SHARE_BACKING_STORE_WITH_KMD 是驱动已实现的特性、恒报支持（是否打开由 StartDevice
// 查询系统）。其余 8 项本驱动没有实现，回答"不支持、版本 0～0"。
// 表里没有实验特性，Experimental 全 0；判定仍按规则实现，以后加实验特性只改这一列。
static const RKG_FEATURE_ENTRY RkgFeatureTable[] = {
  {  0u, 1u, 1u, RKG_FEATURE_ENABLE_HWSCH, 0u, "HWSCH" },
  {  1u, 1u, 1u, RKG_FEATURE_ENABLE_HWFLIPQUEUE, 0u, "HWFLIPQUEUE" },
  {  2u, 1u, 1u, RKG_FEATURE_ENABLE_NEVER, 0u, "LDA_GPUPV" },
  {  3u, 1u, 1u, RKG_FEATURE_ENABLE_IMPL,  0u, "KMD_SIGNAL_CPU_EVENT" },
  {  4u, 1u, 1u, RKG_FEATURE_ENABLE_NEVER, 0u, "USER_MODE_SUBMISSION" },
  {  5u, 1u, 1u, RKG_FEATURE_ENABLE_IMPL,  0u, "SHARE_BACKING_STORE_WITH_KMD" },
  { 31u, 1u, 1u, RKG_FEATURE_ENABLE_NEVER, 0u, "SAMPLE" },
  { 32u, 1u, 1u, RKG_FEATURE_ENABLE_NEVER, 0u, "PAGE_BASED_MEMORY_MANAGER" },
  { 33u, 1u, 1u, RKG_FEATURE_ENABLE_NEVER, 0u, "KERNEL_MODE_TESTING" },
  { 34u, 1u, 1u, RKG_FEATURE_ENABLE_NEVER, 0u, "64K_PT_DEMOTION_FIX" },
  { 35u, 1u, 1u, RKG_FEATURE_ENABLE_NEVER, 0u, "GPUPV_PRESENT_HWQUEUE" },
  { 36u, 1u, 1u, RKG_FEATURE_ENABLE_NEVER, 0u, "GPUVAIOMMU" },
  { 37u, 1u, 1u, RKG_FEATURE_ENABLE_PROBE, 0u, "NATIVE_FENCE" },
};

#define RKG_FEATURE_COUNT (sizeof(RkgFeatureTable) / sizeof(RkgFeatureTable[0]))

// 线性查找：表只有 13 行，查一次最多 13 次比较，PASSIVE 的查询用它足够。
const RKG_FEATURE_ENTRY *
RkgFeatureEntry (uint32_t FeatureId)
{
  uint32_t i;

  for (i = 0; i < (uint32_t)RKG_FEATURE_COUNT; i++) {
    if (RkgFeatureTable[i].Id == FeatureId) {
      return &RkgFeatureTable[i];
    }
  }
  return NULL;
}

const char *
RkgFeatureName (uint32_t FeatureId)
{
  const RKG_FEATURE_ENTRY *E = RkgFeatureEntry(FeatureId);

  return (E != NULL) ? E->Name : "?";
}

// 判定顺序：出参先清零 → 号在不在表里 → 开关是否满足 → 实验特性是否允许。
// 不报支持时版本也报 0～0，与"特性表"一节的"其余驱动类特性 0～0"一致。
uint32_t
RkgFeatureSupport (uint32_t FeatureId, uint32_t AllowExperimental, uint32_t HwSchOn, uint32_t ProbeBits,
                   uint32_t HwFlipQueueOn, uint32_t HwFlipQueueReady, RKG_FEATURE_SUPPORT *Out)
{
  const RKG_FEATURE_ENTRY *E;
  uint32_t                 Enabled;

  if (Out != NULL) {
    Out->SupportedByDriver = 0u;
    Out->SupportedOnCurrentConfig = 0u;
    Out->MinVersion = 0u;
    Out->MaxVersion = 0u;
    Out->Experimental = 0u;
  }
  E = RkgFeatureEntry(FeatureId);
  if (E == NULL) {
    return RKG_FEATURE_QUERY_UNKNOWN;
  }
  if (Out == NULL) {
    return RKG_FEATURE_QUERY_KNOWN;
  }
  Out->Experimental = E->Experimental;
  switch (E->Enable) {
  case RKG_FEATURE_ENABLE_HWSCH:
    Enabled = (HwSchOn == 1u) ? 1u : 0u;      // 开关 1 才报；2（只询问）与其它值都不报
    break;
  case RKG_FEATURE_ENABLE_PROBE:
    Enabled = ((ProbeBits & 1u) != 0u) ? 1u : 0u;
    break;
  case RKG_FEATURE_ENABLE_HWFLIPQUEUE:
    // 开关写 1 之外都不报；就绪位为 0 时判定照做但不报，中间提交出的包因此收不到带目标时刻的翻页。
    Enabled = (HwFlipQueueOn == 1u && HwFlipQueueReady == 1u) ? 1u : 0u;
    break;
  case RKG_FEATURE_ENABLE_IMPL:
    Enabled = 1u;                             // 驱动已实现：当前配置下报支持，不看开关
    break;
  default:
    Enabled = 0u;
    break;
  }
  // 实验特性在 AllowExperimental 为假时按不支持回答：号在表里，所以仍返回 KNOWN。
  if (Enabled != 0u && !(E->Experimental != 0u && AllowExperimental == 0u)) {
    Out->SupportedByDriver = 1u;
    Out->SupportedOnCurrentConfig = 1u;
    Out->MinVersion = E->MinVersion;
    Out->MaxVersion = E->MaxVersion;
  }
  return RKG_FEATURE_QUERY_KNOWN;
}

// 特性接口：先判特性是否报支持，再判版本。本驱动没有给任何特性提供接口，所以成功时 InterfaceSize = 0。
uint32_t
RkgFeatureInterfaceQuery (uint32_t FeatureId, uint32_t Version, uint32_t AllowExperimental, uint32_t HwSchOn,
                          uint32_t ProbeBits, uint32_t HwFlipQueueOn, uint32_t HwFlipQueueReady,
                          uint32_t *InterfaceSize)
{
  RKG_FEATURE_SUPPORT S;

  if (InterfaceSize != NULL) {
    *InterfaceSize = 0u;
  }
  if (RkgFeatureSupport(FeatureId, AllowExperimental, HwSchOn, ProbeBits, HwFlipQueueOn, HwFlipQueueReady, &S) !=
      RKG_FEATURE_QUERY_KNOWN || S.SupportedByDriver == 0u) {
    return RKG_FEATURE_IFACE_UNSUPPORTED;
  }
  if (Version < S.MinVersion || Version > S.MaxVersion) {
    return RKG_FEATURE_IFACE_BAD_VERSION;
  }
  return RKG_FEATURE_IFACE_OK;
}

// 开关归一：只有 1 算打开。写 0 与没有这个值都按 0；其它数值也按 0，原因由 RkgFeatureReadSwitch 写日志。
uint32_t
RkgFeatureProbeNormalize (uint32_t Present, uint32_t Value)
{
  return (Present != 0u && Value == 1u) ? 1u : 0u;
}

// 选路。有系统特性接口就用它；没有时按编译级别退回：29～32 有 DxgkCbQueryFeatureSupport，27 只有
// DxgkCbIsFeatureEnabled。28 与 33 及以上的号构建不会出现，返回 NONE 只供单测钉边界。
uint32_t
RkgFeatureRoute (uint32_t IfaceAvailable, uint32_t DdiLevel)
{
  if (IfaceAvailable != 0u) {
    return RKG_FEATURE_VIA_IFACE;
  }
  if (DdiLevel >= 29u && DdiLevel <= 32u) {
    return RKG_FEATURE_VIA_QFS;
  }
  if (DdiLevel == 27u) {
    return RKG_FEATURE_VIA_IFE;
  }
  return RKG_FEATURE_VIA_NONE;
}

// 整理一条路的答复。三条路只有 iface 给出 known / drv / cfg / ver 四项；qfs 与 ife 只有一个 Enabled，
// 其余按调用方式补齐：两者都问的是本驱动表里的特性，所以 Known = 1；qfs 按 DriverSupportState = 2 询问，
// 所以 Driver = 1、Version = 1；ife 没有支持级别，Driver 取调用方给的表值。
uint32_t
RkgFeatureProbe (uint32_t Via, uint32_t DriverSupports, uint32_t CallOk, const RKG_FEATURE_ANSWER *Answer,
                 RKG_FEATURE_PROBE *Out)
{
  if (Out != NULL) {
    Out->Via = Via;
    Out->OsEnabled = 0u;
    Out->CallOk = 0u;
    Out->Known = 0u;
    Out->Driver = 0u;
    Out->Config = 0u;
    Out->Version = 0u;
  }
  if (Via != RKG_FEATURE_VIA_IFACE && Via != RKG_FEATURE_VIA_QFS && Via != RKG_FEATURE_VIA_IFE) {
    return RKG_FEATURE_VIA_NONE;
  }
  if (Out == NULL) {
    return Via;
  }
  // 调用失败时系统答复不可信：四项留 0，OsEnabled 也按不允许。
  if (CallOk == 0u) {
    return Via;
  }
  Out->CallOk = 1u;
  Out->OsEnabled = (Answer != NULL && Answer->Enabled != 0u) ? 1u : 0u;
  if (Via == RKG_FEATURE_VIA_IFACE) {
    if (Answer != NULL) {
      Out->Known = (Answer->Known != 0u) ? 1u : 0u;
      Out->Driver = (Answer->Driver != 0u) ? 1u : 0u;
      Out->Config = (Answer->Config != 0u) ? 1u : 0u;
      Out->Version = Answer->Version & 0xFFFFu;
    }
    return Via;
  }
  Out->Known = 1u;
  Out->Config = Out->OsEnabled;
  if (Via == RKG_FEATURE_VIA_QFS) {
    Out->Driver = 1u;
    Out->Version = 1u;
  } else {
    Out->Driver = (DriverSupports != 0u) ? 1u : 0u;
  }
  return Via;
}

const char *
RkgFeatureViaName (uint32_t Via)
{
  switch (Via) {
    case RKG_FEATURE_VIA_IFACE: return "iface";
    case RKG_FEATURE_VIA_QFS:   return "qfs";
    case RKG_FEATURE_VIA_IFE:   return "ife";
    default:                    return "?";
  }
}
