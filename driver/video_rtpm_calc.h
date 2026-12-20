// video_rtpm_calc.h：运行时电源的纯逻辑——开关的换算、组件表、一次切换的动作判定、驱动自管的空闲判定、
//   F 状态的取值、组件的 GUID 与名字。只计算、不访问硬件、不取锁：qai.c 用组件表回答两种查询，并把每个视频
//   节点报成一个电源组件；节点的下电与上电按动作判定选动作。test\hosttest_core.c 直接包含本文件做单测。
//   视频的组件与节点一一对应：组件 k 对应视频节点 k，组件 0 是节点 0（3D，只有 F0）。因此组件表与节点表同处同次
//   建立，一次启动设备之内两者都不会变。显示控制器的组件（开关 Parameters\DisplayRtpm 为 1 时）接在视频的组件
//   之后，由 RkgRtpmCompBuildAll 合表，并用 Kind 与视频的组件区分。取值、GUID 的生成规则与 F 状态的依据见
//   docs\video\platform\runtime-power\{design,reference,platform}.md 与 docs\display\topology\display-power\。
// 文档：VID-PLAT-RTPM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"   // 节点表 RKG_VID_NODE_TABLE、节点名 RKG_VID_NODE_NAME_* 与节点名串

// ---- 容量 ------------------------------------------------------------------------------------------------------------
// 组件表的容量：节点 0、十一个视频节点（VDPU381、VDPU981、VEPU580、VDPU121、RKJPEGD、
//   VEPU121-0～3、RGA3 与 IEP2）共 12 个，留出余量。组件表按这个容量定长，节点表不超过它（下面有静态断言），
//   因此表不会溢出；组件数（含组件 0）不超过节点数。
#define RKG_VID_RTPM_COMP_MAX   16u

// ---- 开关 Parameters\VideoRtpm 的取值 -------------------------------------------------------------------------------
// 0 = 不把组件报给系统，0xE08 回填 mode 0（gpudiag state 不打印逐组件行）；组件表照建，空闲仍由驱动按需下电。
// 1 = 报 WDDM 电源组件：系统判空闲、下发 F 状态请求，驱动按请求断电与上电（本板无 PEP，不作缺省）。
// 2（缺省）= 驱动自管：不报组件、空闲 100 ms 由驱动自己下电、作业到达按需上电；0xE08 回填 mode 2，gpudiag state
//     打印逐组件状态与计数。
// 三个取值下的硬件行为都是按需上电：打开视频设备或第一次提交视频作业时进 F0，空闲时进 F1。见 RkgVidRtpmModeEffective。
#define RKG_VID_RTPM_MODE_OFF     0u
#define RKG_VID_RTPM_MODE_WDDM    1u
#define RKG_VID_RTPM_MODE_DRIVER  2u
#define RKG_VID_RTPM_DEFAULT_MODE RKG_VID_RTPM_MODE_DRIVER

// 开关的读取结果（RkgVidRtpmModePlan 的入参 Read）：0 = 读到了 REG_DWORD；1 = 键或值不存在；2 = 值存在但读不出来
//   （不是 REG_DWORD，或取值超过 4 字节）。三种都按开关取值换算，只有后两种里的第 2 种写日志。
#define RKG_VID_RTPM_READ_OK      0u
#define RKG_VID_RTPM_READ_ABSENT  1u
#define RKG_VID_RTPM_READ_TYPE    2u

// 开关换算的结果：0 = 收下（没有要说的事）；1 = 取值不是 0、1、2；2 = 值存在但不是 REG_DWORD。调用者按它写
//   一行 W，两个原因各只写第一次（同一原因只在第一次写行，之后只计数）。
#define RKG_VID_RTPM_SW_NONE      0u
#define RKG_VID_RTPM_SW_RANGE     1u
#define RKG_VID_RTPM_SW_TYPE      2u
#define RKG_VID_RTPM_SW_BIT_TYPE  0x1u   // 去重位：类型不符的那一行已经写过
#define RKG_VID_RTPM_SW_BIT_RANGE 0x2u   // 去重位：取值越界的那一行已经写过

// ---- 开关 Parameters\DisplayRtpm 的取值 -------------------------------------------------------------------------------
// 0（缺省）= 不报显示控制器组件：组件表、报告的组件数与能力位与没有这个组件时逐字段相同。
// 1 = 在视频的组件表之后接一个 "Display controller" 组件（类型 DXGK_POWER_COMPONENT_OTHER，空闲由驱动自己判）。
// 其它取值按 0 处理，并由 RkgRtpmCompBuildAll 的 *Invalid 置 1，调用方据此写一行 W（与 VideoRtpm 的换算同一写法）。
#define RKG_RTPM_DISPLAY_OFF  0u
#define RKG_RTPM_DISPLAY_ON   1u

// 显示组件的序号；没有报显示组件时为这个值（与组件序的非法值相同，便于调用方判"没有这个组件"）。
#define RKG_RTPM_INDEX_NONE   0xFFFFFFFFu

// ---- F 状态 ---------------------------------------------------------------------------------------------------------
// 状态序：0 = F0（单元都在运行），1 = F1（节点已断电）。TransitionLatency 与 ResidencyRequirement 以 100 ns 计，
//   NominalPower 以 µW 计（WDK 的 DXGK_POWER_RUNTIME_STATE：F0 的前两项应为 0、NominalPower 应非 0）。
//   F1 的 TransitionLatency 取开发板实测 vdec0 上电链最长耗时（98.713 ms）的 2 倍向上取整到 1 ms；100 ms 的
//   ResidencyRequirement 与驱动自管的空闲时长取主线 rkvdec 的自动挂起延时，30 帧每秒的播放两帧之间约 33 ms，
//   不会在播放中反复下电。没有 PEP 时这几个值只供系统参考。
#define RKG_VID_RTPM_F0                      0u
#define RKG_VID_RTPM_F1                      1u
#define RKG_VID_RTPM_F0_TRANSITION_LATENCY   0ull
#define RKG_VID_RTPM_F0_RESIDENCY            0ull
#define RKG_VID_RTPM_F0_POWER_UW             100000u
#define RKG_VID_RTPM_F1_TRANSITION_LATENCY   1980000ull   // 198 ms
#define RKG_VID_RTPM_F1_RESIDENCY            1000000ull   // 100 ms
#define RKG_VID_RTPM_F1_POWER_UW             0u
#define RKG_VID_RTPM_IDLE_MS                 100u
#define RKG_VID_RTPM_IDLE_DUE                (-1000000ll) // 相对到期时间：100 ms（KeSetTimer 的负数单位是 100 ns）

// ---- 组件的标志 -----------------------------------------------------------------------------------------------------
// 视频组件置 DriverCompletesFStateTransition（驱动异步完成切换）与 TransitionTo_F0_OnDx（D3 之前系统先把组件
//   带回 F0，D3 与 D0 的两条链因此不用为运行时电源改写法）；节点 0 的标志全 0（只有 F0，不会被请求 F1）。
#define RKG_VID_RTPM_FLAG_DRIVER_COMPLETES   0x2u
#define RKG_VID_RTPM_FLAG_F0_ON_DX           0x4u
#define RKG_VID_RTPM_VIDEO_FLAGS             0x6u

// ---- 一次切换的动作 -------------------------------------------------------------------------------------------------
// RkgVidRtpmPlan 的返回值。判定次序固定为：停止中 → 已在目标状态 → 要 F1 时依次看 TDR、复位待处理、忙 →
//   要 F0 时 TDR 推迟。拒绝与推迟都不动硬件，也都不丢作业（F1 被拒只是多耗电）。
#define RKG_VID_RTPM_ACT_NONE            0u   // 无事可做
#define RKG_VID_RTPM_ACT_DOWN            1u   // 关闭这个节点
#define RKG_VID_RTPM_ACT_UP              2u   // 打开这个节点
#define RKG_VID_RTPM_ACT_REFUSE_BUSY     3u   // 要 F1，但队列不空或有作业在执行：保持上电
#define RKG_VID_RTPM_ACT_REFUSE_RESET    4u   // 要 F1，但复位待处理：保持上电
#define RKG_VID_RTPM_ACT_REFUSE_TDR      5u   // 要 F1，但整卡复位进行中：保持上电
#define RKG_VID_RTPM_ACT_DEFER_TDR       6u   // 要 F0，但整卡复位进行中：留着请求，复位之后再做
#define RKG_VID_RTPM_ACT_SKIP_STOPPING   7u   // 设备正在停止：什么都不做

// ---- POWERCOMPONENTINFO 的入参判定 ----------------------------------------------------------------------------------
// 入参是组件序（UINT，DXGKARG_QUERYADAPTERINFO.pInputData）。长度不足或组件序不小于报告的组件数时回
//   STATUS_INVALID_PARAMETER；原因分两种，日志各写第一次。
#define RKG_VID_RTPM_PC_IN_SIZE   4u
#define RKG_VID_RTPM_PC_OK        0u
#define RKG_VID_RTPM_PC_BAD_INPUT 1u
#define RKG_VID_RTPM_PC_BAD_INDEX 2u

// ---- 组件的名字与 GUID ----------------------------------------------------------------------------------------------
// 名字编号：0 = 节点 0 的名字（"GPU CSF"，与 RKG_VID_NODE_NAME_NONE 的取值相同——视频节点的名字编号从 1
//   起，0 只属于节点 0）；1～9 取节点名的编号 RKG_VID_NODE_NAME_*。名字是 ASCII，不长于 39 字节，写进
//   DXGK_POWER_RUNTIME_COMPONENT.ComponentName（40 字节，以 0 结尾）。
//   GUID 的生成规则：uuid5（URL 命名空间，名字 "rk3588gpu/power-component/<节点名>"），十二个值固定写在这里；
//   以后新加节点照同一规则生成后补一行。字节序是 GUID 在内存里的布局（前三段小端）。节点 0 的 GUID 是按改名前的
//   节点名 "Mali-G610 CSF" 生成的，节点改名为 "GPU CSF" 后沿用原值，组件的身份不随显示名变化。
//   显示组件的名字编号单列（0x40）：节点名编号之后的编号仍是"未知"，显示组件不在节点的名字序列里；它的 GUID 是
//   一次性生成的固定值（不与节点名的 uuid5 混用）。
#define RKG_VID_RTPM_NAME_3D        0u
#define RKG_VID_RTPM_NAME_3D_TEXT   RKG_VID_NODE_3D_NAME_STR
#define RKG_RTPM_NAME_DISPLAY       0x40u
#define RKG_RTPM_NAME_DISPLAY_TEXT  "Display controller"

typedef struct _RKG_VID_RTPM_GUID {
  uint8_t B[16];
} RKG_VID_RTPM_GUID;

static const RKG_VID_RTPM_GUID RkgVidRtpmGuid3D      = { { 0xb9, 0x68, 0xba, 0xa4, 0xf1, 0x52, 0x0a, 0x53,
                                                          0xae, 0x1f, 0xc6, 0xcf, 0xe5, 0xc7, 0xc8, 0x2d } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidVdpu381 = { { 0xf9, 0x53, 0x48, 0x10, 0xfb, 0xfa, 0xf1, 0x50,
                                                          0xa6, 0x6a, 0xc9, 0xee, 0xcc, 0x1d, 0x9e, 0x68 } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidVdpu981 = { { 0x86, 0xe2, 0x4f, 0x9c, 0xbe, 0x74, 0x16, 0x5e,
                                                          0x9d, 0x9a, 0xec, 0x10, 0x2a, 0x69, 0xc0, 0xfc } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidVepu580 = { { 0xdc, 0x92, 0x96, 0xc6, 0xa9, 0x5e, 0xcd, 0x53,
                                                          0xb4, 0x59, 0x9c, 0xb6, 0x32, 0xfb, 0x29, 0xd6 } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidVdpu121 = { { 0x44, 0x3e, 0x96, 0x1a, 0xb3, 0x43, 0xd6, 0x51,
                                                          0x80, 0x3f, 0x12, 0xe2, 0x34, 0x62, 0x9b, 0x90 } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidJpegd   = { { 0x42, 0x59, 0x64, 0xf3, 0x84, 0x16, 0xc3, 0x51,
                                                          0xab, 0xd3, 0x08, 0x5a, 0x0b, 0x8b, 0x5d, 0x1c } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidJpege0  = { { 0xfd, 0x25, 0x27, 0x73, 0x03, 0xb2, 0x59, 0x58,
                                                          0x9c, 0x03, 0x35, 0x66, 0xb0, 0xa3, 0x74, 0x8c } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidJpege1  = { { 0x99, 0x26, 0x71, 0xf6, 0x41, 0xf1, 0x7e, 0x5a,
                                                          0x9d, 0xa4, 0xe8, 0xff, 0x5f, 0x31, 0x82, 0xaf } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidJpege2  = { { 0x02, 0x2f, 0x9d, 0x2d, 0x8f, 0x31, 0x59, 0x50,
                                                          0xb1, 0xcf, 0xb3, 0xe9, 0x62, 0xa6, 0xd7, 0xf2 } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidJpege3  = { { 0x5d, 0x64, 0x9b, 0x58, 0x13, 0x91, 0xc0, 0x5b,
                                                          0xbe, 0x6c, 0x49, 0xf1, 0x4f, 0x41, 0xc5, 0x19 } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidRga3    = { { 0xf6, 0xb3, 0xa3, 0x67, 0xbc, 0xae, 0x8e, 0x52,
                                                          0x82, 0xfc, 0x5e, 0x8e, 0xa2, 0x64, 0xea, 0x47 } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidIep2    = { { 0xc4, 0x14, 0xb9, 0x2e, 0xe3, 0x57, 0x94, 0x50,
                                                          0x81, 0xe9, 0x97, 0x7c, 0xb0, 0xdf, 0xf3, 0x17 } };
static const RKG_VID_RTPM_GUID RkgRtpmGuidDisplay    = { { 0x41, 0xd0, 0xc0, 0x29, 0x99, 0x9f, 0x20, 0x46,
                                                          0xbc, 0x91, 0x34, 0x39, 0x82, 0x99, 0x64, 0x10 } };
static const RKG_VID_RTPM_GUID RkgVidRtpmGuidNone    = { { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
                                                          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u } };

// 按名字编号取组件名（ASCII）；任意 IRQL 无锁纯函数；节点 0 返回 RKG_VID_RTPM_NAME_3D_TEXT，显示组件返回
//   RKG_RTPM_NAME_DISPLAY_TEXT，视频节点复用 RkgVidNodeNameText，未知编号返回 "?"。
static __inline const char *
RkgVidRtpmCompText (uint32_t Name)
{
  if (Name == RKG_RTPM_NAME_DISPLAY) {
    return RKG_RTPM_NAME_DISPLAY_TEXT;
  }
  return (Name == RKG_VID_RTPM_NAME_3D) ? RKG_VID_RTPM_NAME_3D_TEXT : RkgVidNodeNameText(Name);
}

// 名字编号 → 组件的 GUID。未知编号回全 0（不会被用到：组件表的项都由 RkgVidRtpmCompBuild 填名字）
static __inline const RKG_VID_RTPM_GUID *
RkgVidRtpmCompGuid (uint32_t Name)
{
  switch (Name) {
  case RKG_VID_RTPM_NAME_3D:         return &RkgVidRtpmGuid3D;
  case RKG_VID_NODE_NAME_VDPU381:    return &RkgVidRtpmGuidVdpu381;
  case RKG_VID_NODE_NAME_VDPU981:    return &RkgVidRtpmGuidVdpu981;
  case RKG_VID_NODE_NAME_VEPU580:    return &RkgVidRtpmGuidVepu580;
  case RKG_VID_NODE_NAME_VDPU121:    return &RkgVidRtpmGuidVdpu121;
  case RKG_VID_NODE_NAME_RKJPEGD:    return &RkgVidRtpmGuidJpegd;
  case RKG_VID_NODE_NAME_VEPU121_0:  return &RkgVidRtpmGuidJpege0;
  case RKG_VID_NODE_NAME_VEPU121_1:  return &RkgVidRtpmGuidJpege1;
  case RKG_VID_NODE_NAME_VEPU121_2:  return &RkgVidRtpmGuidJpege2;
  case RKG_VID_NODE_NAME_VEPU121_3:  return &RkgVidRtpmGuidJpege3;
  case RKG_VID_NODE_NAME_RGA3:       return &RkgVidRtpmGuidRga3;
  case RKG_VID_NODE_NAME_IEP2:       return &RkgVidRtpmGuidIep2;
  case RKG_RTPM_NAME_DISPLAY:        return &RkgRtpmGuidDisplay;
  default:                           return &RkgVidRtpmGuidNone;
  }
}

// ---- 显示控制器组件 --------------------------------------------------------------------------------------------------
// 开关 DisplayRtpm 为 1 时接在视频的组件表之后的组件。类型 DXGK_POWER_COMPONENT_OTHER（"idle state is managed
//   entirely by the display miniport driver"）[SDK: shared/d3dkmddi.h][参考:
//   ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_power_component_type.md]；
//   映射的联合体全 0，所以不填节点序（Node 用 RKG_RTPM_NODE_DISPLAY）。标志只有 DriverCompletesFStateTransition：
//   切换在驱动的工作项里执行，每一条请求都由驱动调完成回调；不带 Video 的 TransitionTo_F0_OnDx（显示不走 D3，
//   进入 F1 之后由点亮路径先取活跃引用把组件带回 F0）。F1 只关 VOP2 内部的四个 Cluster 与 Esmart 电源域，SoC 的
//   PD_VOP、PD_VO0、PD_VO1 不断电。两个 F 状态的数值按设计取值：F1 的 TransitionLatency 是两个口
//   重新点亮上限（600 ms）的 2 倍 1.2 s、ResidencyRequirement 1 s，F0 的 NominalPower 200 mW；开发板取到关闭与
//   唤醒的实测时长后按它改这两个时延。
#define RKG_RTPM_TYPE_OTHER                5u
#define RKG_RTPM_NODE_DISPLAY              0xFFFFFFFFu
#define RKG_RTPM_DISPLAY_STATE_COUNT       2u
#define RKG_RTPM_DISPLAY_FLAGS             RKG_VID_RTPM_FLAG_DRIVER_COMPLETES
#define RKG_RTPM_DISPLAY_PROVIDERS         0u
#define RKG_RTPM_DISPLAY_F0_TRANSITION_LATENCY 0ull
#define RKG_RTPM_DISPLAY_F0_RESIDENCY          0ull
#define RKG_RTPM_DISPLAY_F0_POWER_UW           200000u
#define RKG_RTPM_DISPLAY_F1_TRANSITION_LATENCY 12000000ull   // 1.2 s
#define RKG_RTPM_DISPLAY_F1_RESIDENCY          10000000ull   // 1 s
#define RKG_RTPM_DISPLAY_F1_POWER_UW           0u

// 组件的种类。视频节点（含节点 0）是引擎；显示控制器是显示。查询路径按它选映射的联合体（引擎报节点序，显示报
//   OTHER、联合体全 0）与 F 状态的取值表；下电与上电的动作判定只用于引擎的组件。
#define RKG_RTPM_KIND_ENGINE  0u
#define RKG_RTPM_KIND_DISPLAY 1u

// ---- 组件表的项与表 -------------------------------------------------------------------------------------------------
// 一项一个组件：对应关系（种类、节点序、主引擎号、名字）与上报给系统的取值（状态数、标志），加上这个组件自己的
//   状态与计数——Cur 是当前 F 状态（0 = F0，1 = F1，只有视频组件会变），其余八项是切换的计数与耗时（拷进
//   VIDEO_STATE）。节点 0 与显示组件的项只取种类、对应关系与 StateCount、Flags，状态与计数不变。
//   Cur、计数与耗时的写点在节点的下电与上电路径（持 CtlLock、PASSIVE）；读点在诊断出参（在运行时电源的自旋锁下
//   拷一份），因此这两组字段不在这里加锁。
typedef struct _RKG_VID_RTPM_COMP {
  uint32_t Kind;         // 组件的种类（RKG_RTPM_KIND_*）
  uint32_t Node;         // 节点序（RKG_VID_NODE_*）：组件 ComponentMapping.EngineDesc.NodeIndex 取它；显示组件不用
  uint32_t EngIx;        // 主引擎号（RKG_VID_ENGINE_*）；节点 0 与显示组件为 RKG_VID_ENGINE_COUNT（没有引擎）
  uint32_t Name;         // 名字编号（RKG_VID_RTPM_NAME_* 或 RKG_RTPM_NAME_DISPLAY），GUID 与组件名按它取
  uint32_t StateCount;   // F 状态的个数：节点 0 为 1（只有 F0），视频节点与显示组件为 2（F0、F1）
  uint32_t Flags;        // RKG_VID_RTPM_FLAG_*：视频组件 0x6，节点 0 为 0，显示组件 0x2
  uint32_t Cur;          // 当前 F 状态（RKG_VID_RTPM_F0 / _F1）
  uint32_t ToF1;         // 成功切到 F1 的次数
  uint32_t ToF0;         // 成功切回 F0 的次数
  uint32_t Refused;      // 切换被拒或跳过的次数（忙、复位待处理、整卡复位、停止中）
  uint32_t ArrivedInF1;  // 节点处于 F1 时到达的提交数（驱动自己把节点带回 F0 的那一支）
  uint32_t Fail;         // 下电或上电失败的单元数
  uint32_t LastDownUs;   // 最近一次节点下电的耗时（µs）
  uint32_t LastUpUs;     // 最近一次节点上电的耗时（µs）
  uint32_t MaxUpUs;      // 历次节点上电的最大耗时（µs）：板上读它核 F1 的 TransitionLatency
} RKG_VID_RTPM_COMP;

// 运行时电源的一段（GPU_VIDEO 的 Rtpm）：开关的取值、组件表的组件数、报给系统的组件数与表本身。组件数与两张
//   数目都在启动设备时一次定下：Count 是建出的组件数（含组件 0；开关为 0 或没有视频节点时为 0），Reported 是报给
//   系统的组件数。只有视频的组件时，开关为 1 时 Reported 等于 Count、其余为 0；开关 DisplayRtpm 为 1 时由
//   RkgRtpmCompBuildAll 合表，视频的组件之后另有显示组件，Reported 等于表里的全部组件。
typedef struct _RKG_VID_RTPM {
  uint32_t          Mode;       // 开关 Parameters\VideoRtpm 的换算结果（RKG_VID_RTPM_MODE_*）
  uint32_t          Count;      // 建出的组件数（含组件 0）
  uint32_t          Reported;   // 报给系统的组件数（NUMPOWERCOMPONENTS 与能力位取它）
  RKG_VID_RTPM_COMP Comp[RKG_VID_RTPM_COMP_MAX];
} RKG_VID_RTPM;

// 组件表不超过节点表的容量：把节点数上限之外的项挤掉时表会截断，这里用编译期断言排除这种情况。显示组件接在
//   视频的组件之后，因此容量还要多留一项。
RKGPU_W_STATIC_ASSERT(RKG_VID_RTPM_COMP_MAX >= RKG_VID_NODE_COUNT_MAX,
                      "the component table holds node 0 and every video node");
RKGPU_W_STATIC_ASSERT(RKG_VID_RTPM_COMP_MAX >= RKG_VID_NODE_COUNT_MAX + 1u,
                      "the component table also holds the display component after the video nodes");

// 生效的组件模式：开关取值只在"报不报给系统"上分两档，硬件的按需进出 F0 与空闲下电一律由驱动做。
//   1（WDDM）→ 报组件、空闲由系统判（F 状态请求经两个运行时电源 DDI 下发）；
//   0、2 → 不报组件，空闲由驱动自己判（每个节点一个空闲计时器，到期下电，作业到达时上电）。
//   0 与 2 的这一档相同：0 是不报组件的一档，2 是开发板与文档一直用来表示\"驱动自管\"的取值（且为缺省），两者都按驱动自管执行。
//   理由：视频单元按需上电是驱动的行为（打开视频设备或第一次提交作业时上电），开关只决定组件要不要报给系统；
//   把驱动自管绑在 2 上，缺省配置就要么开机全上电、要么一次都不上电。任意 IRQL 纯函数。
static __inline uint32_t
RkgVidRtpmModeEffective (uint32_t Mode)
{
  return (Mode == RKG_VID_RTPM_MODE_WDDM) ? RKG_VID_RTPM_MODE_WDDM : RKG_VID_RTPM_MODE_DRIVER;
}

// 开关换算（指定缺省值）：Read 是读取结果（RKG_VID_RTPM_READ_*），Value 是读到的 REG_DWORD，DefaultMode 是缺省档
//   （VideoRtpm 为 RKG_VID_RTPM_DEFAULT_MODE = 2，GpuRtpm 为 RKG_VID_RTPM_MODE_OFF = 0）。返回 RKG_VID_RTPM_SW_*，
//   *Mode 是这一次的开关取值。值不存在、类型不符与取值不是 0、1、2 都按 DefaultMode 处理（值不存在不写日志，后两者
//   各写一行 W）。
static __inline uint32_t
RkgVidRtpmModePlanDef (uint32_t Read, uint32_t Value, uint32_t DefaultMode, uint32_t *Mode)
{
  *Mode = (DefaultMode <= RKG_VID_RTPM_MODE_DRIVER) ? DefaultMode : RKG_VID_RTPM_MODE_OFF;
  if (Read == RKG_VID_RTPM_READ_TYPE) {
    return RKG_VID_RTPM_SW_TYPE;
  }
  if (Read != RKG_VID_RTPM_READ_OK) {
    return RKG_VID_RTPM_SW_NONE;                     // 值不存在：按缺省，不写日志
  }
  if (Value > RKG_VID_RTPM_MODE_DRIVER) {
    return RKG_VID_RTPM_SW_RANGE;
  }
  *Mode = Value;
  return RKG_VID_RTPM_SW_NONE;
}

// 开关换算（缺省 0，供 GpuRtpm 等仍缺省关闭的开关共用）：委托给 RkgVidRtpmModePlanDef。
static __inline uint32_t
RkgVidRtpmModePlan (uint32_t Read, uint32_t Value, uint32_t *Mode)
{
  return RkgVidRtpmModePlanDef(Read, Value, RKG_VID_RTPM_MODE_OFF, Mode);
}

// 组件表：按开关与节点表建出组件数组，返回建出的组件数并把"报给系统的组件数"写进 *Reported。规则：
//   开关不是 1、2，或节点表没有视频节点（T 为空、Count 不大于 1）时一个组件都不建，Reported 为 0；
//   否则组件 0 是节点 0（StateCount 1、Flags 0），其后每个视频节点一个组件（StateCount 2、Flags 0x6），
//   组件 k 的节点序是 k、主引擎与名字取自节点表第 k 项。开关为 2 时表照建、Reported 为 0。
//   调用者传的是生效模式 RkgVidRtpmModeEffective(开关取值)：开关为 0 或 2（缺省）因此也建表——按需上电按这张表判
//   每个节点在不在 F0，只有 Reported 为 0（不报给系统）。
//   Out 的其余字段（Cur 与计数）清零：表在每次启动设备时重建，上一次的状态不带过来。
static __inline uint32_t
RkgVidRtpmCompBuild (uint32_t Mode, const RKG_VID_NODE_TABLE *T, uint32_t *Reported, RKG_VID_RTPM_COMP *Out)
{
  RKG_VID_RTPM_COMP Zero = { 0u };
  uint32_t          Count;
  uint32_t          I;

  *Reported = 0u;
  if (Out == NULL) {
    return 0u;
  }
  for (I = 0u; I < RKG_VID_RTPM_COMP_MAX; I++) {
    Out[I] = Zero;
  }
  if ((Mode != RKG_VID_RTPM_MODE_WDDM && Mode != RKG_VID_RTPM_MODE_DRIVER) || T == NULL ||
      T->Count <= RKG_VID_NODE_DECODE) {
    return 0u;
  }
  Count = (T->Count > RKG_VID_RTPM_COMP_MAX) ? RKG_VID_RTPM_COMP_MAX : T->Count;
  Out[0].Node = RKG_VID_NODE_3D;
  Out[0].EngIx = RKG_VID_ENGINE_COUNT;
  Out[0].Name = RKG_VID_RTPM_NAME_3D;
  Out[0].StateCount = 1u;
  Out[0].Flags = 0u;
  for (I = RKG_VID_NODE_DECODE; I < Count; I++) {
    Out[I].Node = I;
    Out[I].EngIx = T->Node[I].EngIx;
    Out[I].Name = T->Node[I].Name;
    Out[I].StateCount = 2u;
    Out[I].Flags = RKG_VID_RTPM_VIDEO_FLAGS;
  }
  *Reported = (Mode == RKG_VID_RTPM_MODE_WDDM) ? Count : 0u;
  return Count;
}

// 能力位：报告的组件数非 0 时为真（DRIVERCAPS.SupportRuntimePowerManagement）。driver/qai.c 用同一份，主机单测
//   按组件表的十行组合核对：报告的组件数为 0 时能力位为假，两种查询的回答因此与没有运行时电源时相同
static __inline uint32_t
RkgVidRtpmCapsOn (uint32_t Reported)
{
  return (Reported != 0u) ? 1u : 0u;
}

// 合表：视频的组件表与显示控制器的组件。VideoMode 是开关 Parameters\VideoRtpm 的换算结果，DisplayMode 是
//   Parameters\DisplayRtpm 读到的原值（值不存在或类型不符时调用方按 0 传入，与 RkgVidRtpmModePlan 同一写法）。
//   显示开关只有 1 生效，其它取值按 0 处理并把 *Invalid 置 1，供调用方写一行 W。三种情形：
//   * DisplayMode 不是 1：原样回 RkgVidRtpmCompBuild 的结果（组件表、Reported 与能力位与没有显示组件时逐字段相同）。
//   * VideoMode 是 1（WDDM）：按视频的表建（组件 0 是节点 0，其后每个视频节点一个），显示组件接在它之后；
//     视频没有节点、视频的表为空时照下一支补组件 0，使组件 0 恒为节点 0。
//   * VideoMode 不是 1（0、2 与其它值，生效模式是驱动自管）：原样回 RkgVidRtpmCompBuild 的结果，不接显示组件——
//     报给系统的组件是表的前 Reported 个，驱动自管的视频组件不报、又要留在表里做按需上电，显示组件接不上去。
//   *Reported 是报给系统的组件数（表的前 Reported 个），*DispIndex 是显示组件的序号（没有时为 RKG_RTPM_INDEX_NONE）。
static __inline uint32_t
RkgRtpmCompBuildAll (uint32_t VideoMode, uint32_t DisplayMode, const RKG_VID_NODE_TABLE *T,
                     uint32_t *Reported, uint32_t *DispIndex, uint32_t *Invalid, RKG_VID_RTPM_COMP *Out)
{
  uint32_t N;
  uint32_t Rep = 0u;

  if (DispIndex != NULL) {
    *DispIndex = RKG_RTPM_INDEX_NONE;
  }
  if (Invalid != NULL) {
    *Invalid = 0u;
  }
  if (Out == NULL) {
    if (Reported != NULL) {
      *Reported = 0u;
    }
    return 0u;
  }
  if (DisplayMode != RKG_RTPM_DISPLAY_ON) {
    if (DisplayMode != RKG_RTPM_DISPLAY_OFF && Invalid != NULL) {
      *Invalid = 1u;                                   // 取值不是 0 或 1：按 0 处理，原因由调用方写
    }
    N = RkgVidRtpmCompBuild(VideoMode, T, &Rep, Out);
    if (Reported != NULL) {
      *Reported = Rep;
    }
    return N;
  }
  // 报给系统的组件是 Comp[] 的前 Reported 个，而驱动自管（生效模式，开关 VideoRtpm 为 0 或 2）的视频组件不报给系统、
  //   又必须留在表里做按需上电：两者只能二选一。这里保住按需上电，显示开关为 1 也不接显示组件，qai.c 按 DispIndex 写一行
  //   "没有报告"。开关为 0（没有生效模式时的取值）不走这一支，仍按"组件 0 + 显示组件"建表。
  if (VideoMode == RKG_VID_RTPM_MODE_DRIVER) {
    N = RkgVidRtpmCompBuild(VideoMode, T, &Rep, Out);
    if (Reported != NULL) {
      *Reported = Rep;
    }
    return N;
  }
  N = 0u;
  if (VideoMode == RKG_VID_RTPM_MODE_WDDM) {
    N = RkgVidRtpmCompBuild(RKG_VID_RTPM_MODE_WDDM, T, &Rep, Out);
  }
  if (N == 0u) {
    (void)RkgVidRtpmCompBuild(RKG_VID_RTPM_MODE_OFF, T, &Rep, Out);      // 清零整张表，Rep 为 0
    Out[0].Kind = RKG_RTPM_KIND_ENGINE;
    Out[0].Node = RKG_VID_NODE_3D;
    Out[0].EngIx = RKG_VID_ENGINE_COUNT;
    Out[0].Name = RKG_VID_RTPM_NAME_3D;
    Out[0].StateCount = 1u;
    Out[0].Flags = 0u;
    N = 1u;
  }
  if (N >= RKG_VID_RTPM_COMP_MAX) {                     // 容量不足：编译期断言已排除，运行时不越界
    if (Reported != NULL) {
      *Reported = N;
    }
    return N;
  }
  Out[N].Kind = RKG_RTPM_KIND_DISPLAY;
  Out[N].Node = RKG_RTPM_NODE_DISPLAY;
  Out[N].EngIx = RKG_VID_ENGINE_COUNT;
  Out[N].Name = RKG_RTPM_NAME_DISPLAY;
  Out[N].StateCount = RKG_RTPM_DISPLAY_STATE_COUNT;
  Out[N].Flags = RKG_RTPM_DISPLAY_FLAGS;
  N++;
  if (Reported != NULL) {
    *Reported = N;
  }
  if (DispIndex != NULL) {
    *DispIndex = N - 1u;
  }
  return N;
}

// 一次切换的动作：Cur 与 Want 是当前与目标的 F 状态（0、1），其余六个入参是这一次要判的条件（1 = 成立）。
//   次序：停止中 → 已在目标 → 要 F1 时依次看整卡复位、复位待处理、忙 → 要 F0 时整卡复位推迟。
//   "忙"取本节点各引擎的队列为空（QueueEmpty）且没有作业在执行（Inflight 为 0）两项。
static __inline uint32_t
RkgVidRtpmPlan (uint32_t Cur, uint32_t Want, uint32_t QueueEmpty, uint32_t Inflight, uint32_t ResetPending,
                uint32_t Tdr, uint32_t Stopping)
{
  if (Stopping != 0u) {
    return RKG_VID_RTPM_ACT_SKIP_STOPPING;
  }
  if (Want == Cur) {
    return RKG_VID_RTPM_ACT_NONE;
  }
  if (Want == RKG_VID_RTPM_F1) {
    if (Tdr != 0u) {
      return RKG_VID_RTPM_ACT_REFUSE_TDR;
    }
    if (ResetPending != 0u) {
      return RKG_VID_RTPM_ACT_REFUSE_RESET;
    }
    if (QueueEmpty == 0u || Inflight != 0u) {
      return RKG_VID_RTPM_ACT_REFUSE_BUSY;
    }
    return RKG_VID_RTPM_ACT_DOWN;
  }
  if (Tdr != 0u) {
    return RKG_VID_RTPM_ACT_DEFER_TDR;
  }
  return RKG_VID_RTPM_ACT_UP;
}

// 驱动自管的空闲判定：Mode 是开关取值，按 RkgVidRtpmModeEffective 换成生效模式再判。生效模式为驱动自管（开关
//   为 0 或 2）、组件还在 F0、本节点各引擎队列为空且没有作业在执行时返回 1（布置空闲计时器），其余返回 0。开关为 1
//   时空闲由系统判。驱动自管的 0 与 2（缺省）也要布置：否则单元按需上电之后一直不下电。
static __inline uint32_t
RkgVidRtpmIdleArm (uint32_t Mode, uint32_t Cur, uint32_t QueueEmpty, uint32_t Inflight)
{
  return (RkgVidRtpmModeEffective(Mode) == RKG_VID_RTPM_MODE_DRIVER && Cur == RKG_VID_RTPM_F0 && QueueEmpty != 0u &&
          Inflight == 0u) ? 1u : 0u;
}

// ---- 节点内引擎的次序 ------------------------------------------------------------------------------------------------
// 一个节点的引擎集合（RkgVidNodeEngines 的位掩码，bit = 引擎号）按方向排成引擎号数组，返回项数。下电时第二引擎的单元
//   在前（引擎号大的在前：vdec1 在 vdec0 之前、编码核 1 在编码核 0 之前），上电反过来。这与
//   整设备下电的 RkgVidLifeDown 与运行时电源的 RkgVidRtpmNodeUp / NodeDown 里各单元的相对次序一致（第二引擎的链在主引擎之前或之后）。Cap 是 Eng 的容量；
//   集合里多于 Cap 位时只取前 Cap 项。Eng 为 NULL 时只返回 0。
static __inline uint32_t
RkgVidRtpmNodeOrder (uint32_t Set, uint32_t Down, uint32_t *Eng, uint32_t Cap)
{
  uint32_t N = 0u;
  uint32_t I;
  uint32_t K;

  if (Eng == NULL) {
    return 0u;
  }
  for (I = 0u; I < RKG_VID_ENGINE_COUNT; I++) {
    K = (Down != 0u) ? (RKG_VID_ENGINE_COUNT - 1u - I) : I;
    if ((Set & (1u << K)) == 0u) {
      continue;
    }
    if (N >= Cap) {
      break;
    }
    Eng[N] = K;
    N++;
  }
  return N;
}

// ---- 一次提交的受理 --------------------------------------------------------------------------------------------------
// 运行时的下电让单元不在运行，但节点仍受理提交：作业入队、不启动，由驱动自己把节点带回 F0。Running 是本引擎单元的
//   "在运行"，Off 是引擎的 RtpmOff（单元由运行时电源关闭），Hold 是 RtpmHold（F1 判定通过之后、F0 完成之前）。
//   START  —— 在运行且没有扣住：照现有规则走启动判定（RkgVidJobStartCheck，VideoRtpm 为 0 时每一步都到这里）
//   HOLD   —— 在运行但已扣住：受理、入队、不启动，等 F0 之后推队列
//   OPEN   —— 不在运行但由运行时电源关闭（或已扣住）：受理、入队、不启动，驱动排一次上电
//   REJECT —— 三项都假：照现有规则拒绝（单元不在运行，作业按失败上报）
#define RKG_VID_RTPM_ACC_START   0u
#define RKG_VID_RTPM_ACC_HOLD    1u
#define RKG_VID_RTPM_ACC_OPEN    2u
#define RKG_VID_RTPM_ACC_REJECT  3u

static __inline uint32_t
RkgVidRtpmAccept (uint32_t Running, uint32_t Off, uint32_t Hold)
{
  if (Running != 0u) {
    return (Hold != 0u) ? RKG_VID_RTPM_ACC_HOLD : RKG_VID_RTPM_ACC_START;
  }
  return ((Off != 0u) || (Hold != 0u)) ? RKG_VID_RTPM_ACC_OPEN : RKG_VID_RTPM_ACC_REJECT;
}

// ---- 切换期间的清队列 ------------------------------------------------------------------------------------------------
// 下电链的"停单元"一段（vdec.c 的 RkgVidEngPowerDownStop）：返回 RkgVidDownStopPlan 的计划，*Purge 填要不要清本引擎的
//   整队。正常下电照现有规则清；运行时电源的切换期间（Switching 非 0）队列里只有 F1 判定之后到达、未启动的作业，它们
//   要跨过这一次下电，不清（VidJobBusy 非 0 说明判定与启动之间有漏洞：退回现有的清队列并写一行 E，宁可失败也不留
//   一个已启动的作业跨过一次断电）。Held 是引擎上还有扣住的影子页表（照现有规则先复位单元）。
#define RKG_VID_RTPM_DS_KEEP   0u
#define RKG_VID_RTPM_DS_PURGE  1u

static __inline uint32_t
RkgVidRtpmDownStop (uint32_t Switching, uint32_t Busy, uint32_t Held, uint32_t *Purge)
{
  if (Switching == 0u) {
    if (Purge != NULL) {
      *Purge = RKG_VID_RTPM_DS_PURGE;
    }
    return RkgVidDownStopPlan(Busy, Held);
  }
  if (Busy != 0u) {
    if (Purge != NULL) {
      *Purge = RKG_VID_RTPM_DS_PURGE;     // 不该发生：退回现有规则，调用者写一行 E
    }
    return RkgVidDownStopPlan(1u, Held);
  }
  if (Purge != NULL) {
    *Purge = RKG_VID_RTPM_DS_KEEP;
  }
  return RkgVidDownStopPlan(0u, Held);
}

// 上电链的清队列（vdec.c 的 RkgVidRstInit）：返回 1 = 照现有规则清"上一次下电之后才进来的作业"，0 = 保留。运行时
//   电源的切换期间保留——那些作业正是在 F1 期间到达的，要跨过这一次下电与上电；它们不带已回收的影子目录（进程销毁
//   另按 VmSeq 清自己的作业）
static __inline uint32_t
RkgVidRtpmRstInitPurge (uint32_t Switching)
{
  return (Switching != 0u) ? 0u : 1u;
}

// 一个 F 状态的取值：按状态序填 TransitionLatency、ResidencyRequirement（100 ns）与 NominalPower（µW）。
//   0 以外的状态序都按全 0 处理（调用者只填 StateCount 之内的项）。
typedef struct _RKG_VID_RTPM_FSTATE {
  uint64_t TransitionLatency;
  uint64_t ResidencyRequirement;
  uint32_t NominalPower;
} RKG_VID_RTPM_FSTATE;

static __inline void
RkgVidRtpmFState (uint32_t F, RKG_VID_RTPM_FSTATE *Out)
{
  Out->TransitionLatency = RKG_VID_RTPM_F0_TRANSITION_LATENCY;
  Out->ResidencyRequirement = RKG_VID_RTPM_F0_RESIDENCY;
  Out->NominalPower = 0u;
  if (F == RKG_VID_RTPM_F0) {
    Out->NominalPower = RKG_VID_RTPM_F0_POWER_UW;
  } else if (F == RKG_VID_RTPM_F1) {
    Out->TransitionLatency = RKG_VID_RTPM_F1_TRANSITION_LATENCY;
    Out->ResidencyRequirement = RKG_VID_RTPM_F1_RESIDENCY;
  }
}

// 显示控制器组件的完整取值：类型、状态数、标志、名字编号、节点序、ProviderCount 与两个 F 状态。qai.c 按组件序
// 回答 POWERCOMPONENTINFO 时用这一份（按映射的联合体填 OTHER、联合体全 0）；合表时组件项用同一组常量。
typedef struct _RKG_RTPM_DISPLAY_COMP {
  uint32_t            Type;          // RKG_RTPM_TYPE_OTHER
  uint32_t            StateCount;    // RKG_RTPM_DISPLAY_STATE_COUNT
  uint32_t            Flags;         // RKG_RTPM_DISPLAY_FLAGS
  uint32_t            Name;          // RKG_RTPM_NAME_DISPLAY
  uint32_t            Node;          // RKG_RTPM_NODE_DISPLAY
  uint32_t            ProviderCount; // RKG_RTPM_DISPLAY_PROVIDERS
  RKG_VID_RTPM_FSTATE State[RKG_RTPM_DISPLAY_STATE_COUNT];
} RKG_RTPM_DISPLAY_COMP;

// 按上面一组常量填满 Out（F 状态的序号与 RKG_VID_RTPM_F0 / _F1 相同）。Out 为空时什么都不写。
static __inline void
RkgDispPwrComp (RKG_RTPM_DISPLAY_COMP *Out)
{
  if (Out == NULL) {
    return;
  }
  Out->Type = RKG_RTPM_TYPE_OTHER;
  Out->StateCount = RKG_RTPM_DISPLAY_STATE_COUNT;
  Out->Flags = RKG_RTPM_DISPLAY_FLAGS;
  Out->Name = RKG_RTPM_NAME_DISPLAY;
  Out->Node = RKG_RTPM_NODE_DISPLAY;
  Out->ProviderCount = RKG_RTPM_DISPLAY_PROVIDERS;
  Out->State[RKG_VID_RTPM_F0].TransitionLatency = RKG_RTPM_DISPLAY_F0_TRANSITION_LATENCY;
  Out->State[RKG_VID_RTPM_F0].ResidencyRequirement = RKG_RTPM_DISPLAY_F0_RESIDENCY;
  Out->State[RKG_VID_RTPM_F0].NominalPower = RKG_RTPM_DISPLAY_F0_POWER_UW;
  Out->State[RKG_VID_RTPM_F1].TransitionLatency = RKG_RTPM_DISPLAY_F1_TRANSITION_LATENCY;
  Out->State[RKG_VID_RTPM_F1].ResidencyRequirement = RKG_RTPM_DISPLAY_F1_RESIDENCY;
  Out->State[RKG_VID_RTPM_F1].NominalPower = RKG_RTPM_DISPLAY_F1_POWER_UW;
}

// POWERCOMPONENTINFO 的入参判定：InSize 是入参长度、Index 是组件序、Count 是报告的组件数。返回 RKG_VID_RTPM_PC_*。
//   入参先判（长度不足时组件序没有意义），再判组件序（不小于报告的组件数即不存在）。
static __inline uint32_t
RkgVidRtpmPcCheck (uint32_t InSize, uint32_t Index, uint32_t Count)
{
  if (InSize < RKG_VID_RTPM_PC_IN_SIZE) {
    return RKG_VID_RTPM_PC_BAD_INPUT;
  }
  return (Index < Count) ? RKG_VID_RTPM_PC_OK : RKG_VID_RTPM_PC_BAD_INDEX;
}
