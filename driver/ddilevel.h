// ddilevel.h：接口级别开关。把编译期的级别 27、29、30、31、32 映射成接口版本
// （DXGKDDI_INTERFACE_VERSION）、DRIVERCAPS 与 WDDMDEVICECAPS 的 WDDMVersion、日志里的名字。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-UPG
//
// 编译约束同 hwq.h：不引用 ntddk.h / rk3588gpu.h，定宽整数取 rk3588gpu_wddm.h 的双模式定义，
// 内核（ddi.c、qai.c、device.c）与主机单测（test/hosttest_core.c 的 KMD-LC-UPG 组）编同一份。级别由
// driver/rk3588gpu.vcxproj 的属性 RkgDdiLevel 定义成 RKG_DDI_LEVEL，tools\build.ps1 -DdiLevel 透传；
// 单独编译一个文件（test\compile-kernel-one.ps1）时没有这个宏，缺省 27（2.7 布局）；正式构建由 vcxproj 的
// RKG_DDI_LEVEL 定，build.ps1 缺省 30。
// 2.9、3.0 与 3.2 在表尾追加的十个槽位、挂不挂的判定（开关 NewDdiStubs）也在这里，供主机单测 KMD-LC-UPG 组与 ddi.c 共用。
// 级别与值的对照见 docs/kmd/lifecycle/ddi-upgrade/reference.md 与同目录的 design.md。
#pragma once

#include "rk3588gpu_wddm.h"

// 缺省级别。只有单独编译一个文件时用到：正式构建总是由 vcxproj 定义 RKG_DDI_LEVEL。
#ifndef RKG_DDI_LEVEL
#define RKG_DDI_LEVEL 27
#endif

// 级别 → 接口版本的宏名（d3dukmdt.h）。只认五档：2.8 不提供，2.8 的接口版本 0xD001 也没有对应级别。
// 其它取值在编译期就拦下，免得按一个头文件里没有对应布局的版本报出去。
#if RKG_DDI_LEVEL == 27
#define RKG_DDI_IFACE_MACRO DXGKDDI_INTERFACE_VERSION_WDDM2_7
#elif RKG_DDI_LEVEL == 29
#define RKG_DDI_IFACE_MACRO DXGKDDI_INTERFACE_VERSION_WDDM2_9
#elif RKG_DDI_LEVEL == 30
#define RKG_DDI_IFACE_MACRO DXGKDDI_INTERFACE_VERSION_WDDM3_0
#elif RKG_DDI_LEVEL == 31
#define RKG_DDI_IFACE_MACRO DXGKDDI_INTERFACE_VERSION_WDDM3_1
#elif RKG_DDI_LEVEL == 32
#define RKG_DDI_IFACE_MACRO DXGKDDI_INTERFACE_VERSION_WDDM3_2
#else
#error "RKG_DDI_LEVEL must be one of 27, 29, 30, 31, 32 (tools/build.ps1 -DdiLevel); 2.8 is not provided"
#endif

// 单独编译一个文件时没有 vcxproj 的全局宏：由级别回退，保证与头文件的布局对得上（ddi.c 的 C_ASSERT 再核一次）。
#ifndef DXGKDDI_INTERFACE_VERSION
#define DXGKDDI_INTERFACE_VERSION RKG_DDI_IFACE_MACRO
#endif

// 一档级别的全部取值。WDDMVersion 是 d3dkmddi.h 里 DXGKDDI_WDDMv2_7 一类枚举值的数值：按"主版本 * 0x1000 +
// 次版本 * 0x100"写，2.7 = 0x2700、2.9 = 0x2900、3.0 = 0x3000。
typedef struct _RKG_DDI_LEVEL_INFO {
  uint32_t    Level;              // 27、29、30、31、32（注册表与 build.ps1 用同一组数）
  uint32_t    InterfaceVersion;   // DXGKDDI_INTERFACE_VERSION 的值
  uint32_t    WddmVersion;        // DRIVERCAPS.WDDMVersion 与 WDDMDEVICECAPS.WDDMVersion 的值
  const char *Name;               // 日志与回归脚本里的名字，例如 "2.9"
} RKG_DDI_LEVEL_INFO;

#define RKG_DDI_LEVEL_COUNT 5u

// 级别 → 一档取值；不认识的级别返回 NULL。表是唯一一份：接口版本与 WDDMVersion 的取值只在这里出现。
static __inline const RKG_DDI_LEVEL_INFO *
RkgDdiLevelInfo (uint32_t Level)
{
  static const RKG_DDI_LEVEL_INFO Table[RKG_DDI_LEVEL_COUNT] = {
    { 27u, 0xC004u,  0x2700u, "2.7" },
    { 29u, 0xE003u,  0x2900u, "2.9" },
    { 30u, 0xF003u,  0x3000u, "3.0" },
    { 31u, 0x10004u, 0x3100u, "3.1" },
    { 32u, 0x11007u, 0x3200u, "3.2" },
  };
  uint32_t i;

  for (i = 0; i < RKG_DDI_LEVEL_COUNT; i++) {
    if (Table[i].Level == Level) {
      return &Table[i];
    }
  }
  return NULL;
}

// 级别是否在五档里（1 = 认识）。
static __inline uint32_t
RkgDdiLevelKnown (uint32_t Level)
{
  return (RkgDdiLevelInfo(Level) != NULL) ? 1u : 0u;
}

// 级别 → 接口版本；不认识的级别返回 0。
static __inline uint32_t
RkgDdiLevelInterfaceVersion (uint32_t Level)
{
  const RKG_DDI_LEVEL_INFO *I = RkgDdiLevelInfo(Level);

  return (I != NULL) ? I->InterfaceVersion : 0u;
}

// 级别 → WDDMVersion；不认识的级别返回 0。qai.c 的两处 WDDMVersion 用这一份。
static __inline uint32_t
RkgDdiLevelWddmVersion (uint32_t Level)
{
  const RKG_DDI_LEVEL_INFO *I = RkgDdiLevelInfo(Level);

  return (I != NULL) ? I->WddmVersion : 0u;
}

// 级别 → 名字；不认识的级别回 "?"（日志里一眼能看出配置错了）。
static __inline const char *
RkgDdiLevelName (uint32_t Level)
{
  const RKG_DDI_LEVEL_INFO *I = RkgDdiLevelInfo(Level);

  return (I != NULL) ? I->Name : "?";
}

// ---- WDDM 2.4 起要求报的 DRIVERCAPS.MiscCaps.SupportContextlessPresent ----
// 这一位是 MiscCaps 的位 0 [SDK: shared/d3dkmddi.h]。置位后系统在呈现相关的 DDI 里可能传 NULL 上下文，驱动不能假定
// 上下文存在 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_drivercaps]。
// WDDM 2.4 起的呈现驱动（HLK 的 WDDM2.4 Mandatory Caps）要求这一位为 1。报它的前提是本驱动挂了 DxgkDdiPresent
// ——只计算变体不挂（ddi.c 的初始化表），呈现一律由系统与用户态驱动完成，报这一位等于声明一件不存在的事。
#define RKG_DDI_MISC_CAPS_CONTEXTLESS_PRESENT 0x00000001u   // MiscCaps 位 0
#define RKG_DDI_CONTEXTLESS_PRESENT_WDDM      0x2400u       // 从 WDDM 2.4（DXGKDDI_WDDMv2_4）起要求

// 级别与变体 → 这一位的取值（0 或 RKG_DDI_MISC_CAPS_CONTEXTLESS_PRESENT）。PresentHooked 非 0 = 这一变体挂了
// DxgkDdiPresent。不认识的级别返回 0。
static __inline uint32_t
RkgDdiLevelContextlessPresent (uint32_t Level, uint32_t PresentHooked)
{
  return (PresentHooked != 0u && RkgDdiLevelWddmVersion(Level) >= RKG_DDI_CONTEXTLESS_PRESENT_WDDM)
           ? RKG_DDI_MISC_CAPS_CONTEXTLESS_PRESENT : 0u;
}

// ---- WDDM 1.3 起 DRIVERCAPS.MemoryManagementCaps 的 CrossAdapterResource ----
// 这一位是 DXGK_VIDMMCAPS 的位 4 [SDK: shared/d3dkmddi.h DXGK_VIDMMCAPS]。dxgkrnl 把它合成用户态查询
// KMTQAITYPE_WDDM_1_3_CAPS（22）的 SupportCrossAdapterResource（位 5）；HLK 的 WDDM2.4 Mandatory Caps
// 在 SupportContextlessPresent 之后检查这一位。跨适配器资源由系统与 VidMm 建，内核驱动按普通共享分配收下；
// 本板只有一个 GPU 适配器，两个适配器之间的用法没有在板上运行过。
#define RKG_DDI_MMCAPS_CROSS_ADAPTER_RESOURCE 0x00000010u   // MemoryManagementCaps 位 4
#define RKG_DDI_CROSS_ADAPTER_RESOURCE_WDDM   0x1300u       // 从 WDDM 1.3（DXGKDDI_WDDMv1_3）起有这一位

// 级别 → 这一位的取值（0 或 RKG_DDI_MMCAPS_CROSS_ADAPTER_RESOURCE）。不认识的级别返回 0。
static __inline uint32_t
RkgDdiLevelCrossAdapterResource (uint32_t Level)
{
  return (RkgDdiLevelWddmVersion(Level) >= RKG_DDI_CROSS_ADAPTER_RESOURCE_WDDM)
           ? RKG_DDI_MMCAPS_CROSS_ADAPTER_RESOURCE : 0u;
}

// ---- 3.0 起 CPU 可见分配的段集合必须含光圈段 ----
// 板上 26100 的 dxgmms2 在驱动版本不小于 3000 时，对报 CpuVisible、段集合里没有光圈段、又不带系统内部 Primary 位
// （DXGK_ALLOCATIONINFO.Flags 位 30）的分配返返回 STATUS_INVALID_PARAMETER（triage 3192："CPUVisible allocations must
// include an aperture segment in the supported segment set"）。用户态驱动建的主表面（私有标志 F_SCANOUT）只放第 2 段
// （不是光圈段）并报 CpuVisible；它建在 dwm 的非 legacy 设备上，dxgkrnl 给它置的是 ManagedPrimary 位（位 31），
// 不豁免，于是 dwm 的输出交换链建不出来、开机黑屏。CDD 的标准主表面带位 30，豁免，不经这里。
// 这类主表面只由 GPU 与内核按物理地址读写，用不到 CPU 映射，所以 3.0 起不报 CpuVisible；不报时这条检查不适用，
// 段集合也不含光圈段，"光圈段里的分配必须报 CpuVisible"那条同样不适用。
// 入参：Level 编译级别；ScanoutPrimary 1 = 私有标志带 F_SCANOUT；CpuVisible 按段规则算出的值；SegSet 读/写段集合；
// ApertureSet 光圈段的集合位。返回报给系统的 CpuVisible。不认识的级别按原值返回。
#define RKG_DDI_APERTURE_RULE_WDDM 0x3000u   // 规则从 WDDMVersion 3.0 起生效

static __inline uint32_t
RkgDdiLevelAllocCpuVisible (uint32_t Level, uint32_t ScanoutPrimary, uint32_t CpuVisible, uint32_t SegSet,
                            uint32_t ApertureSet)
{
  if (RkgDdiLevelWddmVersion(Level) < RKG_DDI_APERTURE_RULE_WDDM || ScanoutPrimary == 0u || CpuVisible == 0u ||
      (SegSet & ApertureSet) != 0u) {
    return CpuVisible;
  }
  return 0u;
}

// ---- WDDM 2.0 起光圈段的本地预算组标志 DXGK_SEGMENTFLAGS.LocalBudgetGroup ----
// 当适配器上报的内存段均未置预算组标志时，VidMm 将这些段归入无预算组，本地段组进程预算查询返回的
// CurrentUsage 恒为 0，用户态无法按显存压力调整宽限期。
// 因此，当接口版本不低于 WDDM 2.0 时，在光圈段标志字中置 LocalBudgetGroup（位 19），使该段驻留分配
// 计入本地预算组 [SDK: shared/d3dkmddi.h DXGK_SEGMENTFLAGS.LocalBudgetGroup]
// [SDK: shared/d3dukmdt.h DXGKDDI_INTERFACE_VERSION_WDDM2_0]。
// ApplicationTarget 已在 DXGK_SEGMENTFLAGS 中标明弃用，不置位。可扫描内存段专用于主表面与可扫描分配，不调用本函数。
// 基础标志只有 Aperture 与 CpuVisible：PopulatedFromSystemMemory 原文 "This flag is invalid and ignored on aperture
// segments." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_segmentflags.md:98]，
// 光圈段不报这一位。
#define RKG_DDI_SEGFLAGS_APERTURE_BASE      0x00000005u   // Aperture (0x1) | CpuVisible (0x4)
#define RKG_DDI_SEGFLAGS_LOCAL_BUDGET_GROUP 0x00080000u   // DXGK_SEGMENTFLAGS.LocalBudgetGroup（位 19）
#define RKG_DDI_LOCAL_BUDGET_GROUP_IFACE    0x00005023u   // DXGKDDI_INTERFACE_VERSION_WDDM2_0

// 用途：按接口版本合成系统内存光圈段的 DXGK_SEGMENTFLAGS 标志字。
// 调用条件：纯函数，不访问全局状态、不取锁，任意 IRQL 与主机单测均可调用。
// 入参：BaseFlags 段基础标志字；KeepFlags 待机与休眠保留位；DdiVersion 接口版本（DXGKDDI_INTERFACE_VERSION）。
// 返返回值：合成后的 32 位段标志字（基础标志与保留位为 0x00000185 时，不低于 WDDM 2.0 返回 0x00080185，否则返回 0x00000185）。
static __inline uint32_t
RkgQaiApertureSegFlags (uint32_t BaseFlags, uint32_t KeepFlags, uint32_t DdiVersion)
{
  return (BaseFlags | KeepFlags) |
         ((DdiVersion >= RKG_DDI_LOCAL_BUDGET_GROUP_IFACE) ? RKG_DDI_SEGFLAGS_LOCAL_BUDGET_GROUP : 0u);
}

// ---- 2.9、3.0 与 3.2 在初始化表末尾追加的 DDI 槽位 ----
// 2.9 加四项、3.0 加四项、3.2 加两项。槽位在不在由编译级别定；挂不挂：已实现的三个 3.0 槽位
// （SetAllocationBackingStore 的实体在 bstor.c，CreateCpuEvent 与 DestroyCpuEvent 在 cpuev.c）级别够就恒挂，其余槽位
// 由开关 NewDdiStubs 定——缺省不挂（NULL = 不支持），写 1 挂只计数、按需写原因的记录桩。下标只用于 Diag.NewDdi[]
// 与日志名，与 wddmif.h 的 RKG_DDI_* 无关（那张表进 0xE01，长度锁在 64）。
typedef enum _RKG_DDI_NEWSLOT {
  RKG_DDI_NEWSLOT_SETFLIPQUEUELOGBUFFER = 0,   // 2.9，PASSIVE
  RKG_DDI_NEWSLOT_UPDATEFLIPQUEUELOG,          // 2.9，设备中断级
  RKG_DDI_NEWSLOT_CANCELQUEUEDFLIPS,           // 2.9，设备中断级
  RKG_DDI_NEWSLOT_SETINTERRUPTTARGETPRESENTID, // 2.9，设备中断级
  RKG_DDI_NEWSLOT_SETALLOCATIONBACKINGSTORE,   // 3.0，PASSIVE（已实现，bstor.c）
  RKG_DDI_NEWSLOT_CREATECPUEVENT,              // 3.0，PASSIVE（已实现，cpuev.c）
  RKG_DDI_NEWSLOT_DESTROYCPUEVENT,             // 3.0，PASSIVE（已实现，cpuev.c）
  RKG_DDI_NEWSLOT_CANCELFLIPS,                 // 3.0，设备中断级
  RKG_DDI_NEWSLOT_NOTIFYCONTEXTPRIORITYCHANGE, // 3.2，PASSIVE（记上下文与两个优先级，返回成功）
  RKG_DDI_NEWSLOT_RESETDISPLAYENGINE,          // 3.2，PASSIVE（写原因，返回不支持）
  RKG_DDI_NEWSLOT_COUNT
} RKG_DDI_NEWSLOT;

typedef struct _RKG_DDI_NEWSLOT_INFO {
  uint32_t    Level;         // 引入这个槽位的级别：29、30 或 32
  uint32_t    AtomicOnly;    // 1 = 最高在设备中断级被调，桩里只许原子计数
  uint32_t    Implemented;   // 1 = 已有真实现，级别够就恒挂（不看开关 NewDdiStubs）；0 = 只在开关为 1 时挂记录桩
  const char *Name;          // DDI 名（日志与 "ddi counts" 行）
} RKG_DDI_NEWSLOT_INFO;

// 下标 → 槽位信息；越界返回 NULL
static __inline const RKG_DDI_NEWSLOT_INFO *
RkgDdiNewSlotInfo (uint32_t Slot)
{
  static const RKG_DDI_NEWSLOT_INFO Table[RKG_DDI_NEWSLOT_COUNT] = {
    { 29u, 0u, 0u, "SetFlipQueueLogBuffer" },       // PASSIVE
    { 29u, 1u, 0u, "UpdateFlipQueueLog" },          // 设备中断级
    { 29u, 1u, 0u, "CancelQueuedFlips" },           // 设备中断级
    { 29u, 1u, 0u, "SetInterruptTargetPresentId" }, // 设备中断级
    { 30u, 0u, 1u, "SetAllocationBackingStore" },   // PASSIVE，已实现（bstor.c）：级别够就恒挂
    { 30u, 0u, 1u, "CreateCpuEvent" },              // PASSIVE，已实现（cpuev.c）：级别够就恒挂
    { 30u, 0u, 1u, "DestroyCpuEvent" },             // PASSIVE，已实现（cpuev.c）：级别够就恒挂
    { 30u, 1u, 0u, "CancelFlips" },                 // 设备中断级
    { 32u, 0u, 0u, "NotifyContextPriorityChange" }, // PASSIVE
    { 32u, 0u, 0u, "ResetDisplayEngine" },          // PASSIVE
  };

  if (Slot >= RKG_DDI_NEWSLOT_COUNT) {
    return NULL;
  }
  return &Table[Slot];
}

// 编译级别里有没有这个槽位：头文件只在 >= 2.9 的块里给这八个字段。
static __inline uint32_t
RkgDdiNewSlotExists (uint32_t Level, uint32_t Slot)
{
  const RKG_DDI_NEWSLOT_INFO *I = RkgDdiNewSlotInfo(Slot);

  return (I != NULL && Level >= I->Level) ? 1u : 0u;
}

// 挂不挂：已实现的槽位（Implemented）编译级别够就恒挂；其余槽位看开关，只有 1 算开（其它值在 DriverEntry 归一成 0），
// 且编译级别里有这个槽位。
static __inline uint32_t
RkgDdiNewSlotHooked (uint32_t Level, uint32_t Stubs, uint32_t Slot)
{
  const RKG_DDI_NEWSLOT_INFO *I = RkgDdiNewSlotInfo(Slot);

  if (I == NULL || Level < I->Level) {
    return 0u;
  }
  return (I->Implemented != 0u || Stubs == 1u) ? 1u : 0u;
}

// ---- 2.9～3.2 新增的查询类型 34～46 的回答方式 ----
// 类型号与引入级别见 docs/kmd/lifecycle/ddi-upgrade/reference.md；头文件里这些枚举值仅在对应级别可见
// （d3dkmddi.h 的三段 #if），所以这里按数值写，qai.c 在编译级别够高的档上用 C_ASSERT
// 与头文件的枚举名、结构大小各核一次。回答方式只有三档：成功报 40 位物理地址、成功报全 0、
// 返回不支持并写原因。取值依据见 docs/kmd/lifecycle/adapter-caps/reference.md。
typedef enum _RKG_QAI_ANSWER {
  RKG_QAI_ANSWER_UNKNOWN = 0,         // 不在表里，或比编译级别新：按未知类型处理
  RKG_QAI_ANSWER_PHYSICAL_MEMORY,     // 成功，报 GPU 物理地址上限
  RKG_QAI_ANSWER_ZERO_CAPS,           // 成功，能力位全 0
  RKG_QAI_ANSWER_REFUSED,             // STATUS_NOT_SUPPORTED，第一次被问时写原因
} RKG_QAI_ANSWER;

// 34～46 的类型号。用本文件的枚举而不是 DXGKQAITYPE_*：后者在低级别编不过。
typedef enum _RKG_QAI_TYPE {
  RKG_QAI_TYPE_PHYSICAL_MEMORY_CAPS        = 34,
  RKG_QAI_TYPE_IOMMU_CAPS                  = 35,
  RKG_QAI_TYPE_HARDWARERESERVEDRANGES2     = 36,
  RKG_QAI_TYPE_NATIVE_FENCE_CAPS           = 37,
  RKG_QAI_TYPE_USERMODESUBMISSION_CAPS     = 38,
  RKG_QAI_TYPE_DIRTYBITTRACKINGCAPS        = 39,
  RKG_QAI_TYPE_DIRTYBITTRACKINGSEGMENTCAPS = 40,
  RKG_QAI_TYPE_SCATTER_RESERVE             = 41,
  RKG_QAI_TYPE_QUERYPAGINGBUFFERINFO       = 42,
  RKG_QAI_TYPE_QUERYSEGMENTCOUNT           = 43,
  RKG_QAI_TYPE_QUERYSEGMENT5               = 44,
  RKG_QAI_TYPE_QUERYMMUCOUNT               = 45,
  RKG_QAI_TYPE_QUERYMMUS                   = 46,
} RKG_QAI_TYPE;

// 34 号的成功回答：GPU 物理地址 40 位，最高可见地址 2^40 − 1（driver/mcupt.h 的 PA 上限）。
// 两个输出结构的大小在这里写死，qai.c 在 2.9 起的档上用 C_ASSERT 与头文件核（2.7 档头文件没有这两个结构，
// 表项被级别过滤掉，用不到）。
#define RKG_QAI_PA_LIMIT        0xFFFFFFFFFFull
#define RKG_QAI_PA_CAPS_SIZE    8u                  // DXGK_PHYSICAL_MEMORY_CAPS：一个 PHYSICAL_ADDRESS
#define RKG_QAI_IOMMU_CAPS_SIZE 4u                  // DXGK_IOMMU_CAPS：一个 32 位能力字

typedef struct _RKG_QAI_ANSWER_INFO {
  uint32_t        Type;         // 类型号 34～46
  uint32_t        Level;        // 引入这个类型的编译级别：29、31、32
  RKG_QAI_ANSWER   Answer;
  const char     *Reason;       // 第一次被问时写进日志的原因（英文，日志经 ssh 传回不能出现中文）
} RKG_QAI_ANSWER_INFO;

#define RKG_QAI_ANSWER_COUNT 13u

// 类型 → 回答方式。级别低于类型的引入级别时返回 NULL：这个类型号在那一档的头文件里没有名字，
// 按未知类型处理，返回的不支持与升级前逐字相同，供上板按级别二分。类型与级别都对不上也返回 NULL。
static __inline const RKG_QAI_ANSWER_INFO *
RkgQaiAnswerInfo (uint32_t Level, uint32_t Type)
{
  static const RKG_QAI_ANSWER_INFO Table[RKG_QAI_ANSWER_COUNT] = {
    { 34u, 29u, RKG_QAI_ANSWER_PHYSICAL_MEMORY, "GPU physical address is 40 bits, highest visible address 0xFFFFFFFFFF" },
    { 35u, 29u, RKG_QAI_ANSWER_ZERO_CAPS,       "no IOMMU isolation, no DMA remapping, no GPU VA IOMMU" },
    { 36u, 31u, RKG_QAI_ANSWER_REFUSED,         "no hardware reserved ranges, same answer as type 22" },
    { 37u, 31u, RKG_QAI_ANSWER_REFUSED,         "native GPU fences are not implemented (feature interface comes later)" },
    { 38u, 31u, RKG_QAI_ANSWER_REFUSED,         "user-mode work submission has no handshake, no doorbells" },
    { 39u, 32u, RKG_QAI_ANSWER_REFUSED,         "paged memory management and dirty bit tracking are not implemented" },
    { 40u, 32u, RKG_QAI_ANSWER_REFUSED,         "dirty bit tracking per segment is not implemented" },
    { 41u, 32u, RKG_QAI_ANSWER_REFUSED,         "scatter reserve belongs to paged memory management, not implemented" },
    { 42u, 32u, RKG_QAI_ANSWER_REFUSED,         "paged memory management is not implemented; QUERYSEGMENT4 reports the paging buffer" },
    { 43u, 32u, RKG_QAI_ANSWER_REFUSED,         "GPU partitioning is not implemented; QUERYSEGMENT4 reports the segments" },
    { 44u, 32u, RKG_QAI_ANSWER_REFUSED,         "GPU partitioning is not implemented; use QUERYSEGMENT4 for the segments" },
    { 45u, 32u, RKG_QAI_ANSWER_REFUSED,         "GPU partitioning and per-process MMUs are not implemented" },
    { 46u, 32u, RKG_QAI_ANSWER_REFUSED,         "GPU partitioning and per-process MMU descriptors are not implemented" },
  };
  uint32_t i;

  for (i = 0; i < RKG_QAI_ANSWER_COUNT; i++) {
    if (Table[i].Type == Type && Level >= Table[i].Level) {
      return &Table[i];
    }
  }
  return NULL;
}
