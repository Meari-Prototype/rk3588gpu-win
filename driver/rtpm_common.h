// rtpm_common.h：运行时电源与视频无关的公共部分——开关的三档模式、两个 F 状态的状态序、组件标志、组件的名字编号
//   与种类、显示控制器组件的常量与完整取值（RkgDispPwrComp），组件表的项 RKG_RTPM_COMP 与表 RKG_RTPM_TAB，以及 F 状态
//   取值的结构 RKG_RTPM_FSTATE。整个 GPU（gpu_rtpm_calc.h）、视频节点（video_rtpm_calc.h）、显示控制器（qai.c、
//   dispout_pwr.c）与三类组件的汇总（rtpm_hub.c）共用；video_rtpm_calc.h 给这里改了名的几项留了旧名
//   （RKG_VID_RTPM_*）的别名。只依赖定宽整数与 NULL，不包含视频头。取值与依据见 docs\kmd\power\runtime-pm\design.md、
//   docs\video\platform\runtime-power\design.md 与 docs\display\topology\display-power\。
// 文档：KMD-PWR-RTPM、VID-PLAT-RTPM、DSP-TOP-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <stddef.h>

// ---- 定宽整数：与 rk3588gpu_wddm.h 同款（用户态用 <stdint.h>；内核态 km/crt 里没有 stdint.h，用编译器内建类型） --------
// 本头不包含 rk3588gpu.h、ntddk.h、d3dkmddi.h：主机自测与内核都能直接包含。
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(RKGPU_HAVE_STDINT_TYPES)
#    define RKGPU_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// ---- 开关的模式 ---------------------------------------------------------------------------------------------------
// 开关 Parameters\VideoRtpm 与 Parameters\GpuRtpm 共用的三档取值（换算见 video_rtpm_calc.h 的 RkgVidRtpmModePlan）：
//   0 = 不把组件报给系统；1 = 报 WDDM 电源组件，F 状态由系统下发；2 = 驱动自管。各开关的缺省与细节见各自的头。
#define RKG_RTPM_MODE_OFF     0u
#define RKG_RTPM_MODE_WDDM    1u
#define RKG_RTPM_MODE_DRIVER  2u

// ---- 开关 Parameters\DisplayRtpm 的取值 -------------------------------------------------------------------------------
// 0（缺省）= 不报显示控制器组件：组件表、报告的组件数与能力位与没有这个组件时逐字段相同。
// 1 = 在视频的组件表之后接一个 "Display controller" 组件（类型 DXGK_POWER_COMPONENT_OTHER，空闲由驱动自己判）。
// 其它取值按 0 处理，并由 RkgRtpmCompBuildAll 的 *Invalid 置 1，调用方据此写一行 W（与 VideoRtpm 的换算同一写法）。
#define RKG_RTPM_DISPLAY_OFF  0u
#define RKG_RTPM_DISPLAY_ON   1u

// 显示组件的序号；没有报显示组件时为这个值（与组件序的非法值相同，便于调用方判"没有这个组件"）。
#define RKG_RTPM_INDEX_NONE   0xFFFFFFFFu

// ---- F 状态的状态序 -----------------------------------------------------------------------------------------------
// 0 = F0（组件在运行），1 = F1（组件已断电）。各组件的时延与功耗取值在各自的头里（视频节点 video_rtpm_calc.h、
//   整个 GPU gpu_rtpm_calc.h、显示控制器见下面的显示组件一节）。
#define RKG_RTPM_F0   0u
#define RKG_RTPM_F1   1u

// ---- 组件的标志 ---------------------------------------------------------------------------------------------------
// DXGK_POWER_COMPONENT_FLAGS 的两位：DriverCompletesFStateTransition（驱动异步完成切换）与 TransitionTo_F0_OnDx
//   （D3 之前系统先把组件带回 F0）。RKG_RTPM_ENGINE_FLAGS 是报两个 F 状态的引擎组件（视频节点、模式 1 的组件 0）的
//   标志；节点 0 只报 F0 时标志全 0。
#define RKG_RTPM_FLAG_DRIVER_COMPLETES   0x2u
#define RKG_RTPM_FLAG_F0_ON_DX           0x4u
#define RKG_RTPM_ENGINE_FLAGS            0x6u

// ---- 组件的名字编号 -----------------------------------------------------------------------------------------------
// 0 = 节点 0（3D）的组件；视频节点的组件取节点名的编号（video_calc.h 的 RKG_VID_NODE_NAME_*，从 1 起）；显示组件单列
//   0x40，不在节点名的编号序列里。名字串与 GUID 的取法见 video_rtpm_calc.h 的 RkgVidRtpmCompText / RkgVidRtpmCompGuid。
#define RKG_RTPM_NAME_3D            0u
#define RKG_RTPM_NAME_DISPLAY       0x40u
#define RKG_RTPM_NAME_DISPLAY_TEXT  "Display controller"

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
#define RKG_RTPM_DISPLAY_FLAGS             RKG_RTPM_FLAG_DRIVER_COMPLETES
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

// ---- F 状态的取值 -------------------------------------------------------------------------------------------------
// 一个 F 状态的取值：TransitionLatency、ResidencyRequirement（100 ns）与 NominalPower（µW），各组件按状态序填。
typedef struct _RKG_RTPM_FSTATE {
  uint64_t TransitionLatency;
  uint64_t ResidencyRequirement;
  uint32_t NominalPower;
} RKG_RTPM_FSTATE;

// ---- 组件表的项 ----------------------------------------------------------------------------------------------------
// 一项一个组件：对应关系（种类、节点序、主引擎号、名字）与上报给系统的取值（状态数、标志），加上这个组件自己的
//   状态与计数——Cur 是当前 F 状态（0 = F0，1 = F1，只有视频组件会变），其余八项是切换的计数与耗时（拷进
//   VIDEO_STATE）。节点 0 与显示组件的项只取种类、对应关系与 StateCount、Flags，状态与计数不变。
//   Cur、计数与耗时的写点在节点的下电与上电路径（持 CtlLock、PASSIVE）；读点在诊断出参（在运行时电源的自旋锁下
//   拷一份），因此这两组字段不在这里加锁。
typedef struct _RKG_RTPM_COMP {
  uint32_t Kind;         // 组件的种类（RKG_RTPM_KIND_*）
  uint32_t Node;         // 节点序（RKG_VID_NODE_*）：组件 ComponentMapping.EngineDesc.NodeIndex 取它；显示组件不用
  uint32_t EngIx;        // 主引擎号（RKG_VID_ENGINE_*）；节点 0 与显示组件为 RKG_VID_ENGINE_COUNT（没有引擎）
  uint32_t Name;         // 名字编号（RKG_RTPM_NAME_3D、视频节点名的编号或 RKG_RTPM_NAME_DISPLAY），GUID 与组件名按它取
  uint32_t StateCount;   // F 状态的个数：节点 0 为 1（只有 F0），视频节点与显示组件为 2（F0、F1）
  uint32_t Flags;        // RKG_RTPM_FLAG_*：视频组件 0x6，节点 0 为 0，显示组件 0x2
  uint32_t Cur;          // 当前 F 状态（RKG_RTPM_F0 / _F1）
  uint32_t ToF1;         // 成功切到 F1 的次数
  uint32_t ToF0;         // 成功切回 F0 的次数
  uint32_t Refused;      // 切换被拒或跳过的次数（忙、复位待处理、整卡复位、停止中）
  uint32_t ArrivedInF1;  // 节点处于 F1 时到达的提交数（驱动自己把节点带回 F0 的那一支）
  uint32_t Fail;         // 下电或上电失败的单元数
  uint32_t LastDownUs;   // 最近一次节点下电的耗时（µs）
  uint32_t LastUpUs;     // 最近一次节点上电的耗时（µs）
  uint32_t MaxUpUs;      // 历次节点上电的最大耗时（µs）：板上读它核 F1 的 TransitionLatency
} RKG_RTPM_COMP;

// ---- 组件表 ----------------------------------------------------------------------------------------------------------
// 组件表的容量：节点 0、十一个视频节点（VDPU381、VDPU981、VEPU580、VDPU121、RKJPEGD、VEPU121-0～3、RGA3 与 IEP2）共
//   12 个，加上接在它们之后的显示组件，留出余量。表按这个容量定长，节点表不超过它（video_rtpm_calc.h 有静态断言），
//   因此表不会溢出；组件数（含组件 0）不超过节点数加一。
#define RKG_RTPM_COMP_MAX   16u

// 运行时电源的组件表（GPU_DEVICE 的 RtpmHub.Tab）：启动设备时随节点表一次建好（rtpm_hub.c 的 RkgRtpmHubBuild，在发布
//   节点数之前），一次启动设备之内不变；停止设备先清 Reported、再清节点数。Count 是建出的组件数（含组件 0；视频开关为 0
//   或没有视频节点、且 GpuRtpm 不补组件 0 时为 0），Reported 是报给系统的组件数（表的前 Reported 个，0 = 不报；
//   NUMPOWERCOMPONENTS 与能力位取它）。组件 k（k >= 1）对应视频节点 k，显示组件接在视频的组件之后。
typedef struct _RKG_RTPM_TAB {
  uint32_t      Count;                       // 建出的组件数（含组件 0）
  uint32_t      Reported;                    // 报给系统的组件数（0 = 不报）
  RKG_RTPM_COMP Comp[RKG_RTPM_COMP_MAX];
} RKG_RTPM_TAB;

// 显示控制器组件的完整取值：类型、状态数、标志、名字编号、节点序、ProviderCount 与两个 F 状态。qai.c 按组件序
// 回答 POWERCOMPONENTINFO 时用这一份（按映射的联合体填 OTHER、联合体全 0）；合表时组件项用同一组常量。
typedef struct _RKG_RTPM_DISPLAY_COMP {
  uint32_t            Type;          // RKG_RTPM_TYPE_OTHER
  uint32_t            StateCount;    // RKG_RTPM_DISPLAY_STATE_COUNT
  uint32_t            Flags;         // RKG_RTPM_DISPLAY_FLAGS
  uint32_t            Name;          // RKG_RTPM_NAME_DISPLAY
  uint32_t            Node;          // RKG_RTPM_NODE_DISPLAY
  uint32_t            ProviderCount; // RKG_RTPM_DISPLAY_PROVIDERS
  RKG_RTPM_FSTATE     State[RKG_RTPM_DISPLAY_STATE_COUNT];
} RKG_RTPM_DISPLAY_COMP;

// 按上面一组常量填满 Out（F 状态的序号与 RKG_RTPM_F0 / _F1 相同）。Out 为空时什么都不写。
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
  Out->State[RKG_RTPM_F0].TransitionLatency = RKG_RTPM_DISPLAY_F0_TRANSITION_LATENCY;
  Out->State[RKG_RTPM_F0].ResidencyRequirement = RKG_RTPM_DISPLAY_F0_RESIDENCY;
  Out->State[RKG_RTPM_F0].NominalPower = RKG_RTPM_DISPLAY_F0_POWER_UW;
  Out->State[RKG_RTPM_F1].TransitionLatency = RKG_RTPM_DISPLAY_F1_TRANSITION_LATENCY;
  Out->State[RKG_RTPM_F1].ResidencyRequirement = RKG_RTPM_DISPLAY_F1_RESIDENCY;
  Out->State[RKG_RTPM_F1].NominalPower = RKG_RTPM_DISPLAY_F1_POWER_UW;
}
