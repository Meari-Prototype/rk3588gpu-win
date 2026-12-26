// gpu_rtpm_calc.h：整个 GPU（组件 0、节点 0）运行时电源的纯逻辑——开关的模式、组件 0 对系统的应答与 F 状态的取值、
//   报告数的调整、系统请求的入参判定、一次切换的动作判定与动作名，以及本模块的状态结构。只计算、不访问硬件、不取锁、
//   不包含 WDK 头：driver/gpu_rtpm.c、driver/qai.c、driver/rtpm_hub.c（组件 0 的请求判定与合表）、driver/video_rtpm.c 与
//   test/hosttest_core.c 用同一份。
//   组件表里组件 0 的表项（rtpm_common.h 的 RKG_RTPM_COMP）在三种模式下都不改：StateCount 1、Flags 0。视频与
//   显示的代码都按"StateCount 小于 2"跳过组件 0；组件 0 对系统报两个 F 状态时，应答由本文件的 RkgGpuRtpmComp0 另行给出。
//   取值、判定次序与锁的规则见 docs/kmd/power/runtime-pm/design.md 与 reference.md。
// 文档：KMD-PWR-RTPM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rtpm_common.h"   // 模式 RKG_RTPM_MODE_*、标志 RKG_RTPM_ENGINE_FLAGS、组件项 RKG_RTPM_COMP、F 状态结构 RKG_RTPM_FSTATE 与 RKG_RTPM_NAME_3D
#include "vid_ids.h"       // 节点 0 的节点序 RKG_VID_NODE_3D 与表示"没有引擎"的 RKG_VID_ENGINE_COUNT（补建组件 0 时用）

// ---- 开关 Parameters\GpuRtpm 的模式 ---------------------------------------------------------------------------------
// 换算与 VideoRtpm 相同（video_rtpm_calc.h 的 RkgVidRtpmModePlan：类型不符与取值越界按 0）。
// 0（缺省）= 不做：组件表、两种查询、能力位、两个 DDI 与日志都与没有本模块时相同。
// 1 = 组件 0 向系统报两个 F 状态（F0、F1），F 状态由系统下发；驱动的入口要硬件时经 Active/Idle 取放引用。
// 2 = 驱动自管：组件 0 对系统照旧只报 F0，驱动自己判空闲、自己温断电与温重启。
#define RKG_GPU_RTPM_MODE_OFF     RKG_RTPM_MODE_OFF
#define RKG_GPU_RTPM_MODE_WDDM    RKG_RTPM_MODE_WDDM
#define RKG_GPU_RTPM_MODE_DRIVER  RKG_RTPM_MODE_DRIVER

// ---- F 状态与取值 -----------------------------------------------------------------------------------------------------
// 状态序：0 = F0（GPU 上电、固件在运行），1 = F1（整个 GPU 温断电：组挂起保留，固件段、AS0 页表与内存池保留）。
//   TransitionLatency 与 ResidencyRequirement 以 100 ns 计，NominalPower 以 µW 计。
//   定义 [SDK: shared/d3dkmddi.h 的 DXGK_POWER_RUNTIME_STATE]：TransitionLatency 是"the time the component takes to return
//   to the F0 state"，ResidencyRequirement 是"the minimal amount of time required to spend in this F-state to make it
//   worthwhile"；同名字段在 wdm.h 的 PO_FX_COMPONENT_IDLE_STATE 里，电源管理框架按它们选 F 状态。
//   F1 的 TransitionLatency：开发板实测的最长温重启 155475 µs（驱动自管下内核态提交一组的 150 次温重启的最大值；硬件
//     调度一组最长 119695 µs）的 2 倍，向上取整到 1 ms，即 311 ms。声明值必须不小于实际回到 F0 的时间。温重启的耗时
//     主要不在硬件：一次温重启的路径上有 9 处风险点之前的日志写穿（GpuLogPersist，LiveLog 为 1 时同步写日志文件），
//     开发板实测每处 5～21 ms，合计占 155475 µs 中的约 150 ms；MCU 启动只用约 120 µs，电源域与时钟的轮询都在 1～2 次
//     之内完成。写穿的耗时随存储的负载变化，2 倍是给它留的余量。
//   F1 的 ResidencyRequirement：一次下电加一次上电的耗时（这两段 GPU 不省电，停留短于它就不值得），取温断电与温重启
//     各 342 次的一组开发板实测里的最长温断电 64100 µs 与最长温重启 76608 µs 之和，向上取整到 1 ms，即 141 ms。
//   F0 的 NominalPower：Linux 能量模型 P = C·f·V²，C = 2982（rk3588-base.dtsi 的 dynamic-power-coefficient），
//   f = 594 MHz（本驱动缺省频率），V = 0.750 V（UEFI 设的电压），取整数部分。没有 PEP 时这几个值只供系统参考。
#define RKG_GPU_RTPM_F0                     0u
#define RKG_GPU_RTPM_F1                     1u
#define RKG_GPU_RTPM_STATE_COUNT            2u
#define RKG_GPU_RTPM_F0_TRANSITION_LATENCY  0ull
#define RKG_GPU_RTPM_F0_RESIDENCY           0ull
#define RKG_GPU_RTPM_F0_POWER_UW            996360u
#define RKG_GPU_RTPM_F1_TRANSITION_LATENCY  3110000ull   // 311 ms
#define RKG_GPU_RTPM_F1_RESIDENCY           1410000ull   // 141 ms
#define RKG_GPU_RTPM_F1_POWER_UW            0u

// 组件 0 报两个 F 状态时的标志：DriverCompletesFStateTransition（切换在工作项里做完再调完成回调）与
//   TransitionTo_F0_OnDx（D3 之前系统先把组件带回 F0）。位定义 [SDK: shared/d3dkmddi.h 的 DXGK_POWER_COMPONENT_FLAGS]
#define RKG_GPU_RTPM_COMP0_FLAGS            RKG_RTPM_ENGINE_FLAGS     // 0x6

// 驱动自管的空闲时长（模式 2）：全部提交退役之后空闲这么久才断电。取瑞芯微 RK3588 Mali 驱动的缺省断电延时 200 ms
//   （kbase platform/rk 的 mali_kbase_config_rk.c：platform->delay_ms = 200，设备树 power-off-delay-ms 可改）；不小于
//   F1 的 ResidencyRequirement（141 ms）。panthor 的自动挂起延时是 50 ms，比本板一次下电加上电还短，按 50 ms 断电时
//   空闲稍长于 50 ms 的负载（桌面的间歇合成）每次都要付出整段上下电。KeSetTimer 的相对到期时间以 100 ns 计、取负数
#define RKG_GPU_RTPM_IDLE_MS                200u
#define RKG_GPU_RTPM_IDLE_DUE               (-2000000ll)

// 模式 2 取活跃引用时等"在 F0"的上限：F1 的 TransitionLatency 的 2 倍（与显示组件等 F0 留 2 倍余量同一取法）
#define RKG_GPU_RTPM_REF_WAIT_MS            622u

// 整卡复位里所有"等运行时电源切换结束"共用的总预算。DxgkDdiResetFromTimeout 要在 TdrDdiDelay（缺省 5 s，超时蓝屏
//   0x116）之内返回，复位自身的步骤约 1.6 s；5 s 减 1.6 s 向下取整到 1 s 得 3000 ms。等待只在一处：取 HwGate 独占之前
//   ResetFromTimeout 调 rtpm_hub.c 的 RkgRtpmHubTdrQuiesce，截止时刻 = 本次整卡复位的 Tdr.T0 + 本预算，先等组件 0 的切换
//   （gpu_rtpm.c 的 RkgGpuRtpmTdrWait）、再等视频节点的切换（video_rtpm.c 的 RkgVidRtpmTdrWait），两段按同一个截止时刻
//   判超时。每段等的是本域的静默事件（GPU_DEVICE 的 RtpmHub.Quiet[]，"切换中"归 0 时置位），按事件醒，不按轮数、也不按
//   睡眠取整（GpuSleepMs 按时钟中断取整，缺省 15.625 ms 一拍）；两段合计不超过本预算。组件 0 一段等满之后视频一段
//   一进去就到了截止时刻，只写 E、不再等。
//   一次正常切换约 20～31 ms；切换全程各步超时逐项取满之和（17000 ms，逐项清单见 docs/kmd/power/runtime-pm/design.md
//   "与整卡复位的互斥"）只有失败回退的长尾会超过本预算。等满之后复位继续：它取 HwGate 独占时与切换中持 HwGate 独占的
//   步骤串行，引擎不是 READY 时不访问硬件
#define RKG_TDR_RTPM_QUIESCE_MS             3000u

// 组件 0 一段的上限：就是上面的共用预算（保留这个名字，主机断言与文档按它核对）
#define RKG_GPU_RTPM_TDR_WAIT_MS            RKG_TDR_RTPM_QUIESCE_MS

// 判定用到的引擎状态与 HwState 取值（与 rk3588gpu_uapi.h 的 RKGPU_ENGINE_READY、rk3588gpu_wddm.h 的
//   RKGPU_ESC_HW_FW_RUNNING / _OFF_KEPT 同值，driver/gpu_rtpm.c 有编译期断言）
#define RKG_GPU_RTPM_ENG_READY              1u
#define RKG_GPU_RTPM_ENG_RESETTING          2u
#define RKG_GPU_RTPM_ENG_SUSPENDED          4u
#define RKG_GPU_RTPM_HW_FW_RUNNING          3u
#define RKG_GPU_RTPM_HW_OFF_KEPT            5u

// ---- 一次切换的动作 ---------------------------------------------------------------------------------------------------
// RkgGpuRtpmPlan 的返回值。判定次序：停止中 → 入参表外 → 已在目标 → 要 F1 时依次看整卡复位、引擎不是 READY 或
//   HwState 不是 FW_RUNNING、活跃引用数不为 0、忙 → 要 F0 时整卡复位推迟。拒绝与推迟都不动硬件。
#define RKG_GPU_RTPM_ACT_NONE              0u   // 已在目标状态
#define RKG_GPU_RTPM_ACT_DOWN              1u   // 整个 GPU 温断电
#define RKG_GPU_RTPM_ACT_UP                2u   // 整个 GPU 温重启
#define RKG_GPU_RTPM_ACT_REFUSE_STOPPING   3u   // 设备正在停止（D3、停止设备、电源循环测试）：什么都不做
#define RKG_GPU_RTPM_ACT_REFUSE_TDR        4u   // 要 F1，但整卡复位进行中
#define RKG_GPU_RTPM_ACT_REFUSE_STATE      5u   // 要 F1，但引擎不是 READY 或 HwState 不是 FW_RUNNING；或入参 F 状态在表外
#define RKG_GPU_RTPM_ACT_REFUSE_REF        6u   // 要 F1，但有活跃引用
#define RKG_GPU_RTPM_ACT_REFUSE_BUSY       7u   // 要 F1，但有未退役的提交或待发的作业
#define RKG_GPU_RTPM_ACT_DEFER_TDR         8u   // 要 F0，但整卡复位进行中：留着请求，复位之后再做
#define RKG_GPU_RTPM_ACT_COUNT             9u

// ---- 系统请求的入参（组件 0） -----------------------------------------------------------------------------------------
// RkgGpuRtpmRequestPlan 的返回值。PASS = 本模块不接这一次请求，交回现有的 RkgFStateRequestPlan（模式 0 与 2：组件 0
//   对系统只有 F0，F0 收下不动作、其余 F 状态参数无效）
#define RKG_GPU_RTPM_REQ_PASS   0u
#define RKG_GPU_RTPM_REQ_OK     1u
#define RKG_GPU_RTPM_REQ_BAD_F  2u

// ---- 状态结构（GPU_DEVICE 的 GpuRtpm） -------------------------------------------------------------------------------
// 工作项指针、自旋锁与"在 F0"事件等内核对象在 rk3588gpu.h 的 RKG_GPU_RTPM_K（GPU_DEVICE 的 GpuRtpmK）。
//   用互锁操作读写的字段声明为 volatile long：MSVC 上 long 与 WDK 的 LONG 是同一个类型，驱动可以直接交 Interlocked*；
//   主机单测只用判定函数，不用这些字段。
//   写入者与锁：
//   * Mode、RawValue、SwShown：启动设备（RkgVidNodesSet，PASSIVE）写一次，此后只读。
//   * Cur、ToF1、ToF0、Refused[]、Fail、LastDownUs、LastUpUs、MaxUpUs：切换路径（持 CtlLock、PASSIVE）写；诊断只读。
//   * SysPending、SysTarget、WantOn、WantDown、Queued、Requeue、Stopping、Refs：GpuRtpmK.Lock（自旋锁）下写，
//     "核对停止中、置请求、置已排队、排工作项"在同一段临界区里。
//   * Switching：切换工作项以互锁操作写；整卡复位一侧以互锁操作读。
//   * HwResetWait、HwResetWaits：报 GPU_ENGINE_TIMEOUT 的一方（调度线程，PASSIVE）与系统的复位 DDI 以互锁操作写；判定读。
typedef struct _RKG_GPU_RTPM {
  uint32_t      Mode;                       // 开关换算后的模式（RKG_GPU_RTPM_MODE_*）
  uint32_t      RawValue;                   // 开关读到的 REG_DWORD 原值（值不存在或类型不符时为 0；只进启动日志）
  uint32_t      SwShown;                    // 开关拒绝行的去重位（video_rtpm_calc.h 的 RKG_VID_RTPM_SW_BIT_*）
  uint32_t      Cur;                        // 组件 0 当前的 F 状态（RKG_GPU_RTPM_F0 / _F1）
  uint32_t      ToF1;                       // 成功温断电的次数
  uint32_t      ToF0;                       // 成功温重启的次数（冷 bringup 回退不计）
  uint32_t      Refused[RKG_GPU_RTPM_ACT_COUNT];   // 按动作计的拒绝与推迟次数（下标是 RKG_GPU_RTPM_ACT_*）
  uint32_t      Fail;                       // 下电或上电失败的次数
  uint32_t      ArrivedInF1;                // F1 期间到达的提交数（提交入口接入后计数）
  uint32_t      LastDownUs;                 // 最近一次温断电的耗时（µs）
  uint32_t      LastUpUs;                   // 最近一次上电的耗时（µs）
  uint32_t      MaxUpUs;                    // 历次上电的最大耗时（µs）：板上读它核 F1 的 TransitionLatency
  volatile long Refs;                       // 活跃引用数（模式 1 与 2 都计；模式 2 不为 0 时拒绝 F1）
  volatile long WddmActive;                 // 模式 1 已调 DxgkCbSetPowerComponentActive、还没配 Idle 的次数
  volatile long SysPending;                 // 1 = 系统请求的完成回调未调
  volatile long SysTarget;                  // 系统请求的目标 F 状态
  volatile long WantOn;                     // 1 = 驱动要把组件带回 F0（活跃引用或 F1 期间到达的提交）
  volatile long WantDown;                   // 1 = 驱动自管的空闲到期，要温断电
  volatile long Queued;                     // 1 = 切换工作项已排队或在执行
  volatile long Requeue;                    // 1 = 工作项收尾时再排一次
  volatile long Stopping;                   // 1 = 设备正在停止或进 D3：不再排工作项
  volatile long Switching;                  // 1 = 一次切换正在进行（与整卡复位互斥）
  volatile long HwResetWait;                // 1 = 已向系统报 GPU_ENGINE_TIMEOUT，系统的复位还没做完（ResumeHwEngine 成功
                                            //   返回或 RestartFromTimeout 之前）：按"忙"拒绝 F1
  volatile long HwResetWaits;               // 置过 HwResetWait 的次数
  volatile long RefuseShown;                // 拒绝行的去重位（bit = RKG_GPU_RTPM_ACT_*）
  volatile long WorkFail;                   // 工作项分配失败的次数
  volatile long LockBusy;                   // 工作项 2 s 内取不到 CtlLock 的次数
  volatile long DdiBadF;                    // 系统请求的 F 状态越界的次数
  volatile long DdiSync;                    // 没有工作项或正在停止、在 DDI 里同步完成的次数
  volatile long StopCall;                   // 停止设备补调完成回调的次数
  volatile long StopDrop;                   // 停止设备只清标记（已收到 STOPPED）的次数
  volatile long RefMisuse;                  // 活跃引用在 PASSIVE 以外或在切换工作项里被调用的次数
  volatile long RefTimeout;                 // 模式 2 等 F0 超时的次数
  volatile long IdleArmed;                  // 1 = 空闲计时器已布置、还没到期或取消（空闲边沿只在 0 时布置，不推后到期时间）
  volatile long InF1Shown;                  // F1 期间到达的提交写过一行
  volatile long TdrWaits;                   // 整卡复位等到过"切换中"的次数
  volatile long TdrWaitTimeout;             // 整卡复位等满上限仍不归零的次数
  volatile long TdrInF1;                    // 落在 F1 期间的整卡复位次数
  volatile long TdrDropped;                 // F1 期间的整卡复位丢弃的待发作业数（累计）
  volatile long EntryRefused;               // 入口在 F1 期间按拒绝返回的次数（各入口的原因行只写第一次）
  volatile long EntryShown;                 // 入口拒绝行的去重位（bit = 入口序号，gpu_rtpm.c）
  volatile long Recheck;                    // 下电完成后发现期间到达了作业、立即再上电的次数
} RKG_GPU_RTPM;

// ---- 纯函数 -----------------------------------------------------------------------------------------------------------

// F 状态的取值：按状态序填 TransitionLatency、ResidencyRequirement（100 ns）与 NominalPower（µW）。表外的状态序与
//   video_rtpm_calc.h 的 RkgVidRtpmFState 同一规则：三项全 0（调用者只填 StateCount 之内的项）
static __inline void
RkgGpuRtpmFState (uint32_t F, RKG_RTPM_FSTATE *Out)
{
  Out->TransitionLatency = RKG_GPU_RTPM_F0_TRANSITION_LATENCY;
  Out->ResidencyRequirement = RKG_GPU_RTPM_F0_RESIDENCY;
  Out->NominalPower = 0u;
  if (F == RKG_GPU_RTPM_F0) {
    Out->NominalPower = RKG_GPU_RTPM_F0_POWER_UW;
  } else if (F == RKG_GPU_RTPM_F1) {
    Out->TransitionLatency = RKG_GPU_RTPM_F1_TRANSITION_LATENCY;
    Out->ResidencyRequirement = RKG_GPU_RTPM_F1_RESIDENCY;
    Out->NominalPower = RKG_GPU_RTPM_F1_POWER_UW;
  }
}

// 组件 0 对系统的状态数与标志：模式 1 时 2 与 0x6，其余模式 1 与 0（与组件表里组件 0 的表项相同）
static __inline void
RkgGpuRtpmComp0 (uint32_t Mode, uint32_t *StateCount, uint32_t *Flags)
{
  if (Mode == RKG_GPU_RTPM_MODE_WDDM) {
    *StateCount = RKG_GPU_RTPM_STATE_COUNT;
    *Flags = RKG_GPU_RTPM_COMP0_FLAGS;
  } else {
    *StateCount = 1u;
    *Flags = 0u;
  }
}

// 报告数的调整（合表之后）：模式 1 且合表的报告数为 0（VideoRtpm、DisplayRtpm 都不是 1）时报告数置 1、组件数至少为 1；
//   组件数原为 0 时 *BuildComp0 置 1，调用者补建组件 0 的表项。其余情形原样返回。显示组件序不受影响：报告数为 0 时
//   一定没有显示组件。
static __inline void
RkgGpuRtpmReport (uint32_t Mode, uint32_t Count, uint32_t Reported, uint32_t *NewCount, uint32_t *NewReported,
                  uint32_t *BuildComp0)
{
  *NewCount = Count;
  *NewReported = Reported;
  *BuildComp0 = 0u;
  if (Mode != RKG_GPU_RTPM_MODE_WDDM || Reported != 0u) {
    return;
  }
  *NewReported = 1u;
  if (Count == 0u) {
    *NewCount = 1u;
    *BuildComp0 = 1u;
  }
}

// 按 RkgGpuRtpmReport 改组件表：*Count 与 *Reported 是合表的结果，返回后为调整之后的值；要补建组件 0 时按合表函数
//   建组件 0 的同一组取值填 Comp[0]（节点 0、没有引擎、名字 GPU CSF、StateCount 1、Flags 0，其余清零）。
//   driver/rtpm_hub.c 与主机单测用同一份
static __inline void
RkgGpuRtpmCompMerge (uint32_t Mode, uint32_t *Count, uint32_t *Reported, RKG_RTPM_COMP *Comp)
{
  RKG_RTPM_COMP Zero = { 0u };
  uint32_t      NewCount;
  uint32_t      NewReported;
  uint32_t      Build;

  RkgGpuRtpmReport(Mode, *Count, *Reported, &NewCount, &NewReported, &Build);
  if (Build != 0u && Comp != NULL) {
    Comp[0] = Zero;
    Comp[0].Kind = RKG_RTPM_KIND_ENGINE;
    Comp[0].Node = RKG_VID_NODE_3D;
    Comp[0].EngIx = RKG_VID_ENGINE_COUNT;
    Comp[0].Name = RKG_RTPM_NAME_3D;
    Comp[0].StateCount = 1u;
    Comp[0].Flags = 0u;
  }
  *Count = NewCount;
  *Reported = NewReported;
}

// 组件 0 的系统请求入参：模式 1 时 F0、F1 合法，其余 F 状态越界；模式 0 与 2 交回现有判定（RKG_GPU_RTPM_REQ_PASS）
static __inline uint32_t
RkgGpuRtpmRequestPlan (uint32_t Mode, uint32_t FState)
{
  if (Mode != RKG_GPU_RTPM_MODE_WDDM) {
    return RKG_GPU_RTPM_REQ_PASS;
  }
  return (FState < RKG_GPU_RTPM_STATE_COUNT) ? RKG_GPU_RTPM_REQ_OK : RKG_GPU_RTPM_REQ_BAD_F;
}

// 一次切换的动作。Cur 与 Want 是当前与目标 F 状态；Stopping、Tdr、Busy 为 1 表示成立；EngState 是引擎状态
//   （RKGPU_ENGINE_*），HwState 是 RK3588GPU_HW_*，Refs 是活跃引用数。次序见上面的动作表。表外的 Cur 或 Want（不是 0、1）
//   按 REFUSE_STATE 返回：不动硬件，系统请求照样完成一次，拒绝行写出两个原值。
static __inline uint32_t
RkgGpuRtpmPlan (uint32_t Cur, uint32_t Want, uint32_t Stopping, uint32_t Tdr, uint32_t EngState, uint32_t HwState,
                uint32_t Refs, uint32_t Busy)
{
  if (Stopping != 0u) {
    return RKG_GPU_RTPM_ACT_REFUSE_STOPPING;
  }
  if (Cur > RKG_GPU_RTPM_F1 || Want > RKG_GPU_RTPM_F1) {
    return RKG_GPU_RTPM_ACT_REFUSE_STATE;
  }
  if (Want == Cur) {
    return RKG_GPU_RTPM_ACT_NONE;
  }
  if (Want == RKG_GPU_RTPM_F1) {
    if (Tdr != 0u) {
      return RKG_GPU_RTPM_ACT_REFUSE_TDR;
    }
    if (EngState != RKG_GPU_RTPM_ENG_READY || HwState != RKG_GPU_RTPM_HW_FW_RUNNING) {
      return RKG_GPU_RTPM_ACT_REFUSE_STATE;
    }
    if (Refs != 0u) {
      return RKG_GPU_RTPM_ACT_REFUSE_REF;
    }
    if (Busy != 0u) {
      return RKG_GPU_RTPM_ACT_REFUSE_BUSY;
    }
    return RKG_GPU_RTPM_ACT_DOWN;
  }
  if (Tdr != 0u) {
    return RKG_GPU_RTPM_ACT_DEFER_TDR;
  }
  return RKG_GPU_RTPM_ACT_UP;
}

// 驱动自管的空闲判定：模式 2、组件在 F0、不忙、活跃引用为 0、不在停止中时返回 1（布置空闲计时器），其余返回 0
static __inline uint32_t
RkgGpuRtpmIdleArm (uint32_t Mode, uint32_t Cur, uint32_t Busy, uint32_t Refs, uint32_t Stopping)
{
  if (Mode != RKG_GPU_RTPM_MODE_DRIVER || Cur != RKG_GPU_RTPM_F0 || Busy != 0u || Refs != 0u || Stopping != 0u) {
    return 0u;
  }
  return 1u;
}

// ---- 渲染引擎入口的放行（断电期间） -----------------------------------------------------------------------------------
// 与 pwrsave.h 的 RKG_PS_GATE_* 同值（driver/gpu_rtpm.c 有编译期断言）。pwrsave.h 的内核部分要 render.h，不能在
//   rk3588gpu.h 的中途包含，所以这里只抄编号并声明判定函数（实体在 pwrsave_calc.c，主机单测与驱动都链接它）
#define RKG_GPU_RTPM_GATE_OK           0u   // 放行
#define RKG_GPU_RTPM_GATE_REF_STATE    1u   // 引擎不是 READY
#define RKG_GPU_RTPM_GATE_REF_RUNDOWN  2u   // rundown 已收掉
#define RKG_GPU_RTPM_GATE_OK_RTPM_OFF  3u   // 放行：引擎因运行时电源断电而挂起，入口只读缓存或只改内存
uint32_t RkgPsEntryGate(uint32_t EngState, uint32_t RundownCompleted);

// 入口放行判定。RtpmOff 为 1 且引擎 SUSPENDED 时：rundown 可取返回 OK_RTPM_OFF（断电完成后 rundown 已重开），已收掉回
//   REF_RUNDOWN（断电或上电正在进行）；其余输入与 RkgPsEntryGate 逐值相同
static __inline uint32_t
RkgGpuRtpmEntryGate (uint32_t EngState, uint32_t RundownCompleted, uint32_t RtpmOff)
{
  if (RtpmOff != 0u && EngState == RKG_GPU_RTPM_ENG_SUSPENDED) {
    return (RundownCompleted != 0u) ? RKG_GPU_RTPM_GATE_REF_RUNDOWN : RKG_GPU_RTPM_GATE_OK_RTPM_OFF;
  }
  return RkgPsEntryGate(EngState, RundownCompleted);
}

// 只读缓存的入口被拒时是否先等这次运行时电源切换结束、再判一次放行：RtpmOff 为 1、引擎 SUSPENDED、rundown 已收掉
//   （下电第 2～4 步或下电失败之后的温重启进行中，切换工作项持 CtlLock）时返回 1；其余返回 0（引擎不是 SUSPENDED 的拒绝等切换也不会变）
static __inline uint32_t
RkgGpuRtpmEntryWaitSwitch (uint32_t EngState, uint32_t RundownCompleted, uint32_t RtpmOff)
{
  return (RtpmOff != 0u && EngState == RKG_GPU_RTPM_ENG_SUSPENDED && RundownCompleted != 0u) ? 1u : 0u;
}

// 建上下文（DxgkDdiCreateContext 的普通上下文、DxgkDdiCreateHwContext）放行与否：引擎 READY 或 RESETTING 时放行（起点
//   行为）；引擎因运行时电源断电而挂起（RtpmOff 为 1、SUSPENDED）时同样放行，返回 1。建上下文只核缓存的 GPU_INFO 与 CSIF、
//   建组的簿记与内核对象（页表只改内存，AS 命令由 RkgVmHwDecide 在引擎挂起时挡住），不访问寄存器，也不唤醒：作业随后
//   提交时才唤醒。D3 的挂起（RtpmOff 为 0）与其余状态返回 0，照旧拒绝
static __inline uint32_t
RkgGpuRtpmCtxCreateOk (uint32_t EngState, uint32_t RtpmOff)
{
  if (EngState == RKG_GPU_RTPM_ENG_READY || EngState == RKG_GPU_RTPM_ENG_RESETTING) {
    return 1u;
  }
  return (RtpmOff != 0u && EngState == RKG_GPU_RTPM_ENG_SUSPENDED) ? 1u : 0u;
}

// 动作名（日志用，英文）；表外回 "?"
static __inline const char *
RkgGpuRtpmPlanName (uint32_t Act)
{
  switch (Act) {
  case RKG_GPU_RTPM_ACT_NONE:            return "none";
  case RKG_GPU_RTPM_ACT_DOWN:            return "power off";
  case RKG_GPU_RTPM_ACT_UP:              return "power on";
  case RKG_GPU_RTPM_ACT_REFUSE_STOPPING: return "the device is stopping";
  case RKG_GPU_RTPM_ACT_REFUSE_TDR:      return "an adapter reset is active";
  case RKG_GPU_RTPM_ACT_REFUSE_STATE:    return "the engine or the hardware is not in the required state";
  case RKG_GPU_RTPM_ACT_REFUSE_REF:      return "an active reference is held";
  case RKG_GPU_RTPM_ACT_REFUSE_BUSY:     return "submissions are not retired";
  case RKG_GPU_RTPM_ACT_DEFER_TDR:       return "deferred until the adapter reset ends";
  default:                               return "?";
  }
}
