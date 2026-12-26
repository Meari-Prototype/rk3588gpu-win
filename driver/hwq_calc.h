// hwq_calc.h：引擎复位窗口里的中断上报判定（纯函数在 hwq_calc.c，内核侧的门控在 hwq.c 与 report.c）。
// 文档：KMD-HWS-SUSP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 复位窗口：系统对节点调 DxgkDdiResetHwEngine 成功返回之后、调 DxgkDdiResumeHwEngine 之前。WDK 的说明：
// "调用 DxgkDdiResetHwEngine 之后，引擎不算已恢复……系统需要重新使能该引擎的中断，
// 并使其状态与复位后的 GPU 引擎同步。之后，系统使能中断并调用 DxgkDdiResumeHwEngine"
// [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resethwengine.md:67]。
// dxgmms2.sys 10.0.26100.9444 的 VidSchDdiNotifyInterruptWorker 在这段时间里收到该节点的 DMA_COMPLETED、DMA_PREEMPTED、
// DMA_PAGE_FAULTED、MONITORED_FENCE_SIGNALED、NATIVE_FENCE_SIGNALED 时以 0x119 子类型 0x10 终止系统（反汇编结论，
// 见 docs/kmd/hw-scheduling/hwq-submit/design.md 的"引擎复位窗口里的上报"）。
// 编译约束同 hwq.h：纯判定部分不引用 ntddk.h / rk3588gpu.h，内核与主机单测 test/hosttest_sched.c 编同一份。
#pragma once

#include "hwq.h"

// 中断类型的取值与 SDK 的 DXGK_INTERRUPT_TYPE 相同（hwq.c 用 C_ASSERT 锁住）[SDK: shared/d3dkmddi.h]。
#define RKG_HWQ_INT_DMA_COMPLETED             1u
#define RKG_HWQ_INT_DMA_PREEMPTED             2u
#define RKG_HWQ_INT_DMA_PAGE_FAULTED          9u
#define RKG_HWQ_INT_MONITORED_FENCE_SIGNALED  11u
#define RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED      12u
#define RKG_HWQ_INT_SCHEDULING_LOG_INTERRUPT  15u
#define RKG_HWQ_INT_GPU_ENGINE_TIMEOUT        16u
#define RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED 17u
#define RKG_HWQ_INT_NATIVE_FENCE_SIGNALED     19u

// 窗口表的节点数：与每节点上报器的节点数相同（节点 0 与十一个视频节点；hwq.c 用 C_ASSERT 锁住）。主引擎数加 1 时同改。
#define RKG_HWQ_WIN_NODES 12u

// RkgHwqWinPlan 的结果。
#define RKG_HWQ_WIN_REPORT 0u   // 仍然上报
#define RKG_HWQ_WIN_HOLD   1u   // 压住：不上报，记进窗口，ResumeHwEngine 进入时补报
#define RKG_HWQ_WIN_DROP   2u   // 丢弃：不上报，也不补报

// RkgHwqWinResume 的结果。
#define RKG_HWQ_WIN_REPLAY  3u  // 窗口里压住过上报：按 *Out 补报
#define RKG_HWQ_WIN_NOTHING 4u  // 没有要补报的（窗口没开，或开着但没有压住过）
// RkgHwqWinAbandon 的结果（另一个是 RKG_HWQ_WIN_NOTHING）。
#define RKG_HWQ_WIN_DISCARD 5u  // 窗口开着、压住过上报：窗口关闭，压住的上报不补报

// 原因（RkgHwqWinPlan 与 RkgHwqWinResume 共用；日志按原因限频）。
#define RKG_HWQ_WIN_R_CLOSED     0u   // 节点不在复位窗口里
#define RKG_HWQ_WIN_R_NO_NODE    1u   // 载荷不属于任何有窗口的节点（显示中断、节点序超出窗口表）
#define RKG_HWQ_WIN_R_NOT_GATED  2u   // 窗口里，但系统对这一类型不看节点的复位状态（调度日志满、未知类型）
#define RKG_HWQ_WIN_R_COMPLETION 3u   // 窗口里的完成类上报：压住
#define RKG_HWQ_WIN_R_TIMEOUT    4u   // 窗口里的 GPU_ENGINE_TIMEOUT：丢弃
#define RKG_HWQ_WIN_R_REPLAY     5u   // ResumeHwEngine：有压住的上报，补报
#define RKG_HWQ_WIN_R_EMPTY      6u   // ResumeHwEngine：窗口开着，没有压住的上报
#define RKG_HWQ_WIN_R_NOT_OPEN   7u   // ResumeHwEngine：窗口没开（ResetHwEngine 没有成功返回过）
#define RKG_HWQ_WIN_R_DISCARD    8u   // 整卡复位或设备启停时窗口还开着、压住过上报：关窗口，压住的不补报
#define RKG_HWQ_WIN_R_SYS_GATED  9u   // 窗口里，系统对这一类型也查节点的复位状态：压住（挂起完成、硬件队列页错误）
#define RKG_HWQ_WIN_R_COUNT      10u

// 一个节点的复位窗口。Open 由 RkgHwqWinOpen 置、RkgHwqWinResume 清；其余字段只在窗口开着时由 RkgHwqWinPlan 累计。
// 补报的值都取窗口里压住过的最大值，补报前后值单调：
//   - DMA_COMPLETED 与 DMA_PAGE_FAULTED 的提交号合成一个"最大完成号"（32 位回绕比较），补报一次 DMA_COMPLETED；
//   - DMA_PREEMPTED 记最后一次的抢占号，补报一次；
//   - MONITORED_FENCE_SIGNALED 与 NATIVE_FENCE_SIGNALED 的载荷不带值（系统收到后自己读栅栏内存），补报一次中断，
//     Progress 只记压住过的最大进度值供日志写出；
//   - SUSPEND_CONTEXT_COMPLETED 与 HWQUEUE_PAGE_FAULTED 只计数：前者的载荷在组上（运行时句柄与挂起栅栏），补报时
//     按组重判；后者的第一笔载荷在 hwq.c 里另存（见 RkgHwqWinHoldFault），窗口只记笔数。
typedef struct _RKG_HWQ_WIN {
  uint32_t Open;            // 1 = ResetHwEngine 已成功返回、ResumeHwEngine 还没进入
  uint32_t Held;            // 压住的上报总数
  uint32_t Dropped;         // 丢弃的 GPU_ENGINE_TIMEOUT 次数
  uint32_t HeldDma;         // 其中 DMA_COMPLETED 与 DMA_PAGE_FAULTED 的次数
  uint32_t HeldPreempt;     // 其中 DMA_PREEMPTED 的次数
  uint32_t HeldSignal;      // 其中 MONITORED_FENCE_SIGNALED 与 NATIVE_FENCE_SIGNALED 的次数
  uint32_t HeldSusp;        // 其中 SUSPEND_CONTEXT_COMPLETED 的次数
  uint32_t HeldFault;       // 其中 HWQUEUE_PAGE_FAULTED 的次数
  uint32_t Fence;           // HeldDma 非 0 时有效：压住过的最大提交号
  uint32_t PreemptFence;    // HeldPreempt 非 0 时有效：最后一次的抢占号
  uint64_t Progress;        // HeldSignal 非 0 时有效：压住过的最大进度值
} RKG_HWQ_WIN;

// ResetHwEngine 成功返回前调：清零并置 Open。W 为 NULL 时什么都不做。
void RkgHwqWinOpen(RKG_HWQ_WIN *W);
// 一次上报的判定。W 为 NULL 表示载荷不属于有窗口的节点（仍然报，原因 NO_NODE）。Value：DMA_COMPLETED 与 DMA_PAGE_FAULTED
// 是提交号（低 32 位），DMA_PREEMPTED 是抢占号，MONITORED_FENCE_SIGNALED 是驱动这一次写的进度值，其余类型不用。
// 结果为 HOLD 时把这一次累计进 *W。判定次序：窗口是否开着 → 完成类（1、2、9、11、19）压住 → 引擎超时（16）丢弃 →
// 挂起完成与硬件队列页错误（17、12）压住 → 其余仍然报。17 与 12 的依据是 dxgmms2 的
// VidSchiProcessIsrSuspendContextCompleted 与 VidSchiProcessIsrHwQueuePageFaulted 同样查节点的复位状态，状态字为 2 时
// 以 0x119 子类型 0x10 终止系统（反汇编，见模块文档）。
uint32_t RkgHwqWinPlan(RKG_HWQ_WIN *W, uint32_t Type, uint64_t Value, uint32_t *Reason);
// ResumeHwEngine 进入时调：把窗口拷到 *Out 并关闭（Open 清 0、计数清零）。返回 REPLAY 或 NOTHING，*Reason 给原因。
uint32_t RkgHwqWinResume(RKG_HWQ_WIN *W, RKG_HWQ_WIN *Out, uint32_t *Reason);
// 窗口开着而系统不再调 ResumeHwEngine 时调：整卡复位（ResetFromTimeout 返回之前）、StopDevice 与 StartDevice 的入口。
// 把窗口拷到 *Out 并关闭；窗口开着且压住过上报时返回 DISCARD（原因 R_DISCARD），开着而空返回 NOTHING（R_EMPTY），没开回
// NOTHING（R_NOT_OPEN）。压住的上报不补报：整卡复位的 RestartFromTimeout 把各节点的最后完成值推进到最后提交值、补报
// DMA_COMPLETED；栅栏的内存值已写，系统在该节点下一次 MONITORED_FENCE_SIGNALED 时读到 [推断]；设备停止之后不再上报。
uint32_t RkgHwqWinAbandon(RKG_HWQ_WIN *W, RKG_HWQ_WIN *Out, uint32_t *Reason);
// 关窗之后一个组被压住的 SUSPEND_CONTEXT_COMPLETED 要不要补报（RkgHwqWinReplaySusp 在 SchedLock 下按待补报表找组时逐组调）。
// 组上没有待补报标记时返回 SKIP，不动 *Why；有标记时按 `RkgHwqSuspendReportPlan` 重判，它返回 SEND 时回 `RKG_HWQ_WIN_REPLAY_SEND`，
// 其余回 `RKG_HWQ_WIN_REPLAY_DROP` 并由 *Why 带回它给出的原因（已销毁、没有运行时句柄、句柄取错）。
#define RKG_HWQ_WIN_REPLAY_SKIP 0u   // 这个组没有待补报的挂起完成
#define RKG_HWQ_WIN_REPLAY_SEND 1u   // 补报
#define RKG_HWQ_WIN_REPLAY_DROP 2u   // 不补报，*Why 给原因
uint32_t RkgHwqWinSuspendReplayPlan(uint32_t Pending, uint64_t RtHandle, uint64_t DrvHandle, uint32_t Destroyed,
                                    uint32_t *Why);
// 原因与类型的英文名，日志用；不认识的值回 "?"（类型回 "other"）。
const char *RkgHwqWinReasonName(uint32_t Reason);
const char *RkgHwqWinTypeName(uint32_t Type);

// ---- 整卡复位清理期（Tdr.Active 为 1）的系统上下文提交与上报：限次与合计（纯判定） --------------------------------
// 开发板现场（0x9F 子码 4）：ResetFromTimeout 返回之后 VidMm 在 PurgeAllSegments 里交一条系统命令并一直等它的进度栅栏，
// 系统因此不调 RestartFromTimeout，适配器复位锁被占住。这一段里驱动原有的两行（hwq_exec.c 的 submit to system context 与
// hwq.c 的 progress fence written）只在前 32 次写 'I'，之后是 'D'，不进内核日志，所以现有日志分不出两件事：
//   A. 这条系统命令根本没交到驱动（本轮一笔 SEEN 都没有）；
//   B. 交到了、也执行了，但完成没报出去（有 SEEN，带一行 RKG_HWQ_TDRK_HELD 的原因）。
// 这里给清理期的每次提交与每一步上报各留一行 'W'，每轮复位只写前 RKG_HWQ_TDRLOG_LIMIT 行，之后只计数；合计在
// RestartFromTimeout 与 RkgTdrAbandon 写一行（那一行同时是 A 的判据：本轮 0 笔提交）。
#define RKG_HWQ_TDRLOG_LIMIT 64u
#define RKG_HWQ_TDRLOG_WRITE 0u   // 写全行（序号见 *Nth）
#define RKG_HWQ_TDRLOG_COUNT 1u   // 超过上限：只计数，不写行

#define RKG_HWQ_TDRK_SEEN   0u   // 系统上下文提交进 DDI（每笔一次；带判定的三种事件都计这一项）
#define RKG_HWQ_TDRK_INLINE 1u   // 在 DDI 里当场执行（PASSIVE）
#define RKG_HWQ_TDRK_STAGED 2u   // 高于 PASSIVE：拷一份命令表交给调度线程（扣下）
#define RKG_HWQ_TDRK_RAN    3u   // 调度线程执行扣下的提交
#define RKG_HWQ_TDRK_DROP   4u   // 按复位窗口的作废规则丢弃（不执行、不写值、不报）
#define RKG_HWQ_TDRK_REPORT 5u   // MONITORED_FENCE_SIGNALED 送出去了
#define RKG_HWQ_TDRK_HELD   6u   // 没送出去（复位窗口门控、同步例程失败、没有写地址）
#define RKG_HWQ_TDRK_COUNT  7u

typedef struct _RKG_HWQ_TDRCNT {
  uint32_t N[RKG_HWQ_TDRK_COUNT];
} RKG_HWQ_TDRCNT;

// Round 是这一轮复位的代号（Eng->Tdr.T0，ResetFromTimeout 每轮写成新时刻）。表由调用方加锁，日志在放锁之后写。
typedef struct _RKG_HWQ_TDRLOG {
  uint64_t      Round;   // 上一次记过的轮次；不同则先把 Lines 与 Count 清零
  uint32_t      Lines;   // 本轮已经写出的全行数
  uint32_t      Over;    // 超过上限、只计数的条数
  RKG_HWQ_TDRCNT Count;  // 各类事件的条数（合计行）
} RKG_HWQ_TDRLOG;

// 记一次事件：Round 与上一次不同时先清零；Mask 里置位的每一位（1u << RKG_HWQ_TDRK_*）各计一次数；本轮还没有写满
// RKG_HWQ_TDRLOG_LIMIT 行时返回 WRITE 并在 *Nth 给出本轮的序号，写满之后只计数、返回 COUNT 并在 *Nth 给出超限的序号。
uint32_t RkgHwqTdrLogNote(RKG_HWQ_TDRLOG *L, uint64_t Round, uint32_t Mask, uint32_t *Nth);
// RestartFromTimeout 与 RkgTdrAbandon 里调：取出本轮的合计并清表（Round 记成 *Round，下一轮从零开始）。返回 1 =
// 这一轮有过事件（写合计行），0 = 一笔都没有（那一行按"本轮没有系统提交"写，是判据 A）。Round 与表里记的轮次不同时
// 表里只剩上一轮的残留，不属于这一轮：合计留 0、同样返回 0。
uint32_t RkgHwqTdrLogClose(RKG_HWQ_TDRLOG *L, uint64_t Round, RKG_HWQ_TDRCNT *Count, uint32_t *Lines, uint32_t *Over);

// ---- 引擎复位 DDI 里的等待与上限 ----------------------------------------------------------------------------------------
// ResetHwEngine 与 ResumeHwEngine 里每一个可能等待的步骤一行：等的对象、上限。系统给 DDI 的总时限是 TdrDdiDelay（缺省
// 5 s，超时蓝屏 0x116）[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-registry-keys.md:64-72]；
// 本表各步上限之和（ResetHwEngine 一侧约 3.3 s）在它之内。
// 步骤分两种：驱动自己能限时的等待（GATE 与 RESUME_GATE 的 HwGate 独占、固件应答、硬件寄存器轮询），超时就回
// TIMEOUT，判定去向"失败返回"，系统随后走整卡复位；驱动不能中途放弃的等待（SchedLock、系统回调、同步例程，以及
// CORE 一步里单引擎复位核心自己取的 HwGate 独占），上限是观察值——持有者自己的等待都有上限（SchedLock 的持有者只等
// 固件应答，每次不超过 100 ms），超过时写一行用时，不改去向。
// 不计入任何一步的等待：复位路径里的同步落盘（fw.c 停 MCU 之前与 MCU 启动之前、iface.c 的全局初始化之后各一次，
// GpuLogPersist 写穿文件，没有上限；开发板实测每次约 5 ms，算在 HW 一步的用时里）。
#define RKG_HWQ_RSTEP_GATE        0u   // ResetHwEngine 自行复位：取 HwGate 独占（限时）
#define RKG_HWQ_RSTEP_HW          1u   // RkgResetSteps 的硬件步骤 ②～⑦：MCU 停、软复位（失败补一次 CRU 硬复位）、AS0、
                                       // 段重拷与 MCU 启动、GLB 的 CFG 应答（各步各自限时，见 regs.h 的 GPU_TIMEOUT_*）
#define RKG_HWQ_RSTEP_CORE        2u   // 单引擎复位核心（RkgEngineResetRun：HwGate 独占不限时，PING、TERMINATE 应答各 100 ms；观察）
#define RKG_HWQ_RSTEP_PEND        3u   // 取 SchedLock 把作业超时杀掉的组补进受害表（观察）
#define RKG_HWQ_RSTEP_INVALIDATE  4u   // 逐个调 DxgkCbInvalidateHwContext（观察）
#define RKG_HWQ_RSTEP_WINDOW      5u   // 开复位窗口（DxgkCbSynchronizeExecution 的同步例程，观察）
#define RKG_HWQ_RSTEP_REPLAY      6u   // ResumeHwEngine：关窗口并补报（观察）
#define RKG_HWQ_RSTEP_RESUME_GATE 7u   // ResumeHwEngine：取 HwGate 独占（限时）
#define RKG_HWQ_RSTEP_PING        8u   // ResumeHwEngine：GLB PING 应答（限时）
#define RKG_HWQ_RSTEP_COUNT       9u

#define RKG_HWQ_RESET_GATE_MS     1000u   // 两个 DDI 取 HwGate 独占的上限
#define RKG_HWQ_RSTEP_LOG_ROUNDS  4u      // 每次加载前几轮 ResetHwEngine 写逐步进度行；之后只写失败与超限

// 一步的结果（调用方填）。
#define RKG_HWQ_RSTEP_ST_OK       0u
#define RKG_HWQ_RSTEP_ST_TIMEOUT  1u   // 驱动的限时等待到了上限
#define RKG_HWQ_RSTEP_ST_ERROR    2u   // 这一步自己报失败（复位进 LOST、回调失败等）

// 判定的去向与原因。
#define RKG_HWQ_RSTEP_NEXT        0u   // 继续下一步
#define RKG_HWQ_RSTEP_FAIL        1u   // 按失败返回（ResetHwEngine 返回 STATUS_UNSUCCESSFUL、系统整卡复位）
#define RKG_HWQ_RSTEP_R_OK        0u
#define RKG_HWQ_RSTEP_R_OVERRUN   1u   // 做完了，但用时超过本步上限（观察类步骤）：只写一行
#define RKG_HWQ_RSTEP_R_TIMEOUT   2u
#define RKG_HWQ_RSTEP_R_ERROR     3u
#define RKG_HWQ_RSTEP_R_UNKNOWN   4u   // 步骤号不在表里

typedef struct _RKG_HWQ_RSTEP_PLAN {
  uint32_t Action;    // RKG_HWQ_RSTEP_NEXT / FAIL
  uint32_t Reason;    // RKG_HWQ_RSTEP_R_*
  uint32_t LimitMs;   // 本步上限（步骤号不在表里时为 0）
} RKG_HWQ_RSTEP_PLAN;

// 本步的上限（毫秒）；步骤号不在表里返回 0。
uint32_t RkgHwqResetStepLimitMs(uint32_t Step);
// 一步做完之后的判定。判定次序：步骤号是否在表里 → 结果是否超时 → 结果是否失败 → 用时是否超过上限。Out 为空时只回去向。
uint32_t RkgHwqResetStepPlan(uint32_t Step, uint32_t Status, uint64_t ElapsedUs, RKG_HWQ_RSTEP_PLAN *Out);
// 按次序判一串步骤，回第一个去向为 FAIL 的下标；全部 NEXT 时返回 N。*Out 带回那一步（或最后一步）的判定。
uint32_t RkgHwqResetStepSeq(const uint32_t *Step, const uint32_t *Status, const uint64_t *ElapsedUs, uint32_t N,
                            RKG_HWQ_RSTEP_PLAN *Out);
// 日志名：步骤名、等的对象；不认识的值回 "?"。
const char *RkgHwqResetStepName(uint32_t Step);
const char *RkgHwqResetStepWaitName(uint32_t Step);
const char *RkgHwqResetStepReasonName(uint32_t Reason);

// ---- 引擎复位时作废被终止组的硬件上下文 ------------------------------------------------------------------------------
// WDK 的约定：DxgkDdiResetHwEngine 要对受引擎复位影响的全部运行上下文调 DxgkCbInvalidateHwContext，系统把这些上下文
// 所在的设备标成出错、之后不再向它们提交 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/
// nc-d3dkmddi-dxgkddi_resethwengine.md:65]。回调的 hHwContext 是"DXG assigned value for the context that was passed to
// DxgkDdiCreateContext" [SDK: shared/d3dkmddi.h]，即 DXGKARG_CREATECONTEXT.hContext 的入参（运行时句柄）
// [SDK: shared/d3dkmddi.h]；CreateHwContext 建出的上下文取 DXGKARG_CREATEHWCONTEXT.hHwContext 的入参
// [SDK: shared/d3dkmddi.h]。
// 开发板实测：系统一次也没有调 CreateHwContext，应用的上下文全部经 CreateContext（Flags 0x14，带 HwQueueSupported）
// 建出，再在它上面建硬件队列；只在 CreateHwContext 里记句柄时组的句柄恒为空，ResetHwEngine 终止了组却作废 0 个。

// 组记哪个句柄供作废（RkgHwqInvalidateHandlePlan）。在 HwQueueSupported 上下文上建第一条硬件队列时判定。
#define RKG_HWQ_INVH_RECORD 0u   // 记下这个运行时句柄
#define RKG_HWQ_INVH_KEEP   1u   // 组已有句柄（CreateHwContext 建的，或同一上下文先前已记过）：不改
#define RKG_HWQ_INVH_NO_RT  2u   // 运行时句柄为空：不记，调用方写原因
#define RKG_HWQ_INVH_DRIVER 3u   // 运行时句柄等于驱动句柄（取错了句柄）：不记，调用方写原因
// 判定次序：已有句柄 → 运行时句柄为空 → 运行时句柄等于驱动句柄 → 记下。
uint32_t RkgHwqInvalidateHandlePlan(uint64_t Existing, uint64_t RtHandle, uint64_t DrvHandle);
const char *RkgHwqInvalidateHandleName(uint32_t Plan);

// 复位来源：组为什么进了 ResetHwEngine 的受害表。作废的结论与来源无关，来源只写进日志。
#define RKG_HWQ_RESET_SRC_OS          0u   // 系统先判超时直接调 ResetHwEngine，组由这一次复位终止
#define RKG_HWQ_RESET_SRC_JOB_TIMEOUT 1u   // 驱动先杀组（超时或作业出错，带"待作废"标记）、报 GPU_ENGINE_TIMEOUT，系统随后调 ResetHwEngine

// 作废判定的原因。
#define RKG_HWQ_INV_R_CULPRIT        0u   // 作废，连带位 0：这个组是挂住的主因
#define RKG_HWQ_INV_R_COLLATERAL     1u   // 作废，连带位 1：受牵连终止的组
#define RKG_HWQ_INV_R_NOT_TERMINATED 2u   // 不作废：组没有被终止，ResumeHwEngine 之后继续调度
#define RKG_HWQ_INV_R_NO_CONTEXT     3u   // 不作废：组没有记下系统给的上下文句柄（只簿记的上下文），没有可作废的对象

typedef struct _RKG_HWQ_INV_PLAN {
  uint32_t Action;      // RKG_HWQ_RESET_CTX_INVALIDATE / RKG_HWQ_RESET_CTX_SKIP（hwq.h）
  uint32_t Collateral;  // Action 为作废时有效：CollateralDamage 位
  uint32_t Reason;      // RKG_HWQ_INV_R_*
} RKG_HWQ_INV_PLAN;

// 受害表里一个组的处置。判定次序：组是否被终止 → 有没有上下文句柄 → 主因还是连带。Innocent 是组终止时定的旁观者
// 标记；作业超时杀掉的组一律按主因（Innocent 不看）。返回 Out->Action；Out 为空时仍返回动作，不写。
uint32_t RkgHwqResetInvalidatePlan(uint32_t Source, uint32_t Terminated, uint32_t HasHwContext, uint32_t Innocent,
                                   RKG_HWQ_INV_PLAN *Out);
const char *RkgHwqResetInvalidateReasonName(uint32_t Reason);
const char *RkgHwqResetSourceName(uint32_t Source);

// 作业失败之后写进度栅栏的日志限次（"after the job failed" 一行）。组被终止之后它的作业与到达的提交都带错退役、
// 照序推进栅栏，一个队列可能写上千次。按栅栏地址记：每个地址只写第一条全行，之后只计数，计数每到 256 的倍数写
// 一行累计（不再带 "after the job failed" 字样）；拆队列时清掉该地址的格并写出总数。表满时按轮转顶掉最旧的一格。
#define RKG_HWQ_FAILLOG_SLOTS   8u
#define RKG_HWQ_FAILLOG_EVERY   256u
#define RKG_HWQ_FAILLOG_FIRST   0u   // 这个地址的第一条：写全行
#define RKG_HWQ_FAILLOG_COUNT   1u   // 只计数
#define RKG_HWQ_FAILLOG_SUMMARY 2u   // 计数到 RKG_HWQ_FAILLOG_EVERY 的倍数：写一行累计

typedef struct _RKG_HWQ_FAILLOG_SLOT {
  uint64_t Key;     // 栅栏地址；0 = 空格
  uint32_t Count;   // 这个地址累计的次数（含第一条）
} RKG_HWQ_FAILLOG_SLOT;

// 记一次。Key 为 0 时返回 COUNT、不动表。*Nth 带回这个地址累计的次数。Next 是轮转位置（表满时顶掉的格）。
uint32_t RkgHwqFailLogNote(RKG_HWQ_FAILLOG_SLOT *Tab, uint32_t Count, uint32_t *Next, uint64_t Key, uint32_t *Nth);
// 清掉 Key 的格，返回它累计的次数（没有这一格返回 0）。
uint32_t RkgHwqFailLogForget(RKG_HWQ_FAILLOG_SLOT *Tab, uint32_t Count, uint64_t Key);

// ---- 要作废硬件上下文的组：带错退役的进度栅栏暂扣到作废结果出来 ----------------------------------------------------
// 组的硬件上下文随后要被作废时，组里带错退役的作业不写进度栅栏，按队列记下应写的最大值；作废成功之后丢弃——系统作废
// 上下文时先置设备出错，再由 VidSchiRundownHardwareContext 替已交出的包写进度栅栏（dxgmms2 反汇编，见
// docs/external/dxgkrnl/tdr.md 的"硬件调度下的复位窗口与整卡收尾"）；作废失败或没有作废时补写。暂扣有三个来源
// （RKG_HWQ_HOLD_SRC_*，记在 RKG_GROUP.HwqHoldArm）：
//  - RESET：ResetHwEngine 的复位核心终止受害组，组记进了作废用的受害表。同一次 ResetHwEngine 里结算。
//  - KILL：驱动杀组（作业超时、挂起超时、固件进展计时器、命令流致命异常等，killplan.h）并为它报 GPU_ENGINE_TIMEOUT，
//    组带"待作废"标记。系统随后调 ResetHwEngine，补进受害表的这个组在那里作废、结算。
//  - WAITCTX：带"待作废"标记的组在作废之前又收到的提交（排空时当场带错退役），并进同一条队列已有的格。
// 不在作废之前按原样写：作业带错退役也是"这一笔 DMA 缓冲到头了"，写进度栅栏、报完成之后，系统先按完成处理排在挂死提交
// 之后的应用 Signal，应用的完成事件到达时栅栏读到 1、随后才读到设备移除；暂扣时完成事件到达那一刻栅栏已是
// UINT64_MAX（开发板实测，读数见 docs/kmd/hw-scheduling/hwq-submit/design.md 的"设计选择"）。
// 暂扣不会无限期：组的硬件队列在作废之前被拆时，拆队列返回之前补写（系统拆队列之后回收栅栏）；整卡复位时系统了结
// 全部上下文、替已交出的包写进度栅栏，ResetFromTimeout 返回之前丢弃全表；GPU_ENGINE_TIMEOUT 没有送达时，栅栏停着、
// 包没完成，系统按 TdrDelay 自己判超时，同样走到 ResetHwEngine。

// 暂扣表的格数。一格是一个组的一条队列；受害表最多 32 个组，开发板实测的一次复位只有 1 个组、3 条队列。
// 表满时新来的队列按原样写，写一行原因。
#define RKG_HWQ_HOLD_SLOTS 64u

// 暂扣的来源（RKG_GROUP.HwqHoldArm 的取值；0 = 不暂扣）。日志按 RkgHwqHoldSrcName 写成行首的场合。
#define RKG_HWQ_HOLD_SRC_NONE    0u
#define RKG_HWQ_HOLD_SRC_RESET   1u   // ResetHwEngine 的复位核心收尾受害组
#define RKG_HWQ_HOLD_SRC_KILL    2u   // 驱动杀组并报 GPU_ENGINE_TIMEOUT
#define RKG_HWQ_HOLD_SRC_WAITCTX 3u   // 待作废的组在作废之前收到的提交

typedef struct _RKG_HWQ_HOLD_SLOT {
  uint32_t Group;   // 组的日志编号（RKG_GROUP.Handle）；0 = 空格
  uint32_t Cs;      // 组里的队列号（RKG_QUEUE.Index）
  uint64_t Queue;   // 队列对象的地址，只作结算时核对"还是同一条队列"的键
  uint64_t Value;   // 应写的最大进度值
  uint64_t Va;      // 写这个值用的栅栏 CPU 映射（取进度值最大的那一笔作业的）
  uint64_t First;   // 第一笔暂扣时栅栏内存里的值（只进日志）
  uint32_t Jobs;    // 暂扣的作业数
  uint32_t Error;   // 第一笔暂扣作业的错误码（补写时交给写函数，只进日志）
} RKG_HWQ_HOLD_SLOT;

// 判定与原因。三个判定共用一组原因值，日志按 RkgHwqHoldReasonName 写英文。
#define RKG_HWQ_HOLD_NOARM      0u   // RkgHwqHoldArmPlan：不暂扣
#define RKG_HWQ_HOLD_ARM        1u   // RkgHwqHoldArmPlan：这次收尾里带错退役的作业暂扣
#define RKG_HWQ_HOLD_WRITE      0u   // RkgHwqHoldRetire：按原样写（调用方写栅栏）
#define RKG_HWQ_HOLD_KEPT       1u   // RkgHwqHoldRetire：记进一个新格
#define RKG_HWQ_HOLD_MORE       2u   // RkgHwqHoldRetire：并进这条队列已有的格（只增不减）
#define RKG_HWQ_HOLD_DISCARD    0u   // RkgHwqHoldSettlePlan：丢弃（系统了结时自己写）
#define RKG_HWQ_HOLD_WRITE_BACK 1u   // RkgHwqHoldSettlePlan：补写
#define RKG_HWQ_HOLD_DROP       2u   // RkgHwqHoldSettlePlan：不写也不能写（队列已拆，系统回收了栅栏）
#define RKG_HWQ_HOLD_KEEP       3u   // RkgHwqHoldSettlePlan：留在表里（组还等着下一次 ResetHwEngine 作废）

// 原因。判定函数以 uint32_t 带回；RkgHwqHoldReasonName 转成本类型分支、不写 default，并在那一段打开 C4062：增删一项而
// 日志名漏写时编译即报错。RKG_HWQ_HOLD_R_QUEUE_GONE 保持最后一项（hwq.c 按它定计数表的大小）。
typedef enum _RKG_HWQ_HOLD_REASON {
  RKG_HWQ_HOLD_R_OK          = 0,    // 判定成立（暂扣 / 记下）
  RKG_HWQ_HOLD_R_NOT_LISTED  = 1,    // 组没记进受害表（超出受害表容量），不会被作废
  RKG_HWQ_HOLD_R_NO_CONTEXT  = 2,    // 组没有硬件上下文句柄，不会被作废
  RKG_HWQ_HOLD_R_NOT_ARMED   = 3,    // 不在暂扣的收尾里（正常退役，调用方不写日志）
  RKG_HWQ_HOLD_R_JOB_OK      = 4,    // 作业正常完成：按原样写
  RKG_HWQ_HOLD_R_QUEUE_DEAD  = 5,    // 队列号已拆：拆队列返回之前要写完全部作业的栅栏
  RKG_HWQ_HOLD_R_TABLE_FULL  = 6,    // 暂扣表满
  RKG_HWQ_HOLD_R_INVALIDATED = 7,    // 结算：上下文作废成功
  RKG_HWQ_HOLD_R_INV_FAILED  = 8,    // 结算：作废回调失败
  RKG_HWQ_HOLD_R_INV_SKIPPED = 9,    // 结算：没有调作废回调（判定不作废、或回调表里没有这一项）
  RKG_HWQ_HOLD_R_NO_RESULT   = 10,   // 结算：这次 ResetHwEngine 没有这个组的作废结果（核心失败等提前返回）
  RKG_HWQ_HOLD_R_WAIT_INVALIDATE = 11, // 结算：没有作废结果，组仍带"待作废"标记（受害表取过之后才被杀），留到下一次
  RKG_HWQ_HOLD_R_QUEUE_DESTROY = 12, // 作废之前拆这条硬件队列：拆队列返回之前补写
  RKG_HWQ_HOLD_R_ADAPTER_RESET = 13, // 整卡复位或重新启动：系统已了结全部上下文、自己写了进度栅栏，全表丢弃
  RKG_HWQ_HOLD_R_QUEUE_GONE  = 14    // 结算：组或队列已拆
} RKG_HWQ_HOLD_REASON;

// 作废结果（结算的输入）。
#define RKG_HWQ_HOLD_INV_OK      0u
#define RKG_HWQ_HOLD_INV_FAILED  1u
#define RKG_HWQ_HOLD_INV_SKIPPED 2u
#define RKG_HWQ_HOLD_INV_NONE    3u

// 收尾一个组之前判定要不要暂扣。判定次序：会被作废（复位核心：记进受害表；杀组与待作废组的提交：带"待作废"标记）
// → 有硬件上下文句柄。只在硬件调度下调（软件调度的 ResetEngine 与杀组不调）。*Reason 可为空。
uint32_t RkgHwqHoldArmPlan(uint32_t Listed, uint32_t HasHwContext, uint32_t *Reason);
// 退役一笔带进度栅栏的作业。判定次序：暂扣中 → 作业失败 → 队列号没拆 → 表里已有这条队列（并入，取大值与它的地址）
// → 有空格（记新格，First 记 FenceNow）→ 表满。返回 WRITE 时调用方按原样写；返回 KEPT / MORE 时不写。*Reason 可为空。
uint32_t RkgHwqHoldRetire(RKG_HWQ_HOLD_SLOT *Tab, uint32_t Cap, uint32_t Armed, uint32_t Failed, uint32_t QueueDead,
                          uint32_t Group, uint32_t Cs, uint64_t Queue, uint64_t Value, uint64_t Va, uint64_t FenceNow,
                          uint32_t Error, uint32_t *Reason);
// 取出一格：Group 为 0 时取第一个非空格，否则取这个组的第一格。取到时拷进 *Out、清格、返回 1；没有返回 0。
uint32_t RkgHwqHoldTake(RKG_HWQ_HOLD_SLOT *Tab, uint32_t Cap, uint32_t Group, RKG_HWQ_HOLD_SLOT *Out);
// 取出一条队列的格（组号、队列号与队列对象都对上；组号 0 不匹配任何格）。取到时拷进 *Out、清格、返回 1；没有返回 0。
// 拆硬件队列时用：一条队列至多一格（RkgHwqHoldRetire 按这三样并格）。
uint32_t RkgHwqHoldTakeQueue(RKG_HWQ_HOLD_SLOT *Tab, uint32_t Cap, uint32_t Group, uint32_t Cs, uint64_t Queue,
                             RKG_HWQ_HOLD_SLOT *Out);
// 结算一格。判定次序：作废成功 → 丢弃；队列已拆 → 不写；没有作废结果而组仍等着作废（WaitsInvalidate）→ 留在表里；
// 其余 → 补写。*Reason 可为空。
uint32_t RkgHwqHoldSettlePlan(uint32_t Outcome, uint32_t QueueAlive, uint32_t WaitsInvalidate, uint32_t *Reason);
// 日志名；不认识的值回 "?"。
const char *RkgHwqHoldReasonName(uint32_t Reason);
const char *RkgHwqHoldSettleName(uint32_t Action);
const char *RkgHwqHoldSrcName(uint32_t Src);

// ---- 内核侧入口（hwq.c 实现，report.c 的上报原语调用；RkgNotifyInterruptValue 实现在 report.c） ----------------------
#if defined(_KERNEL_MODE)
// 一次被门控截下的上报（同步例程里填，放锁之后写日志）。
typedef struct _RKG_HWQ_WIN_NOTE {
  ULONG   Action;         // RKG_HWQ_WIN_*（REPORT 时其余字段不用）
  ULONG   Reason;         // RKG_HWQ_WIN_R_*
  ULONG   Type;           // 中断类型
  ULONG   Node;           // 节点序
  ULONG64 Value;          // 同 RkgHwqWinPlan 的 Value
  LONG    Nth;            // 这一原因累计的次数（1 = 第一次，写全原因）
} RKG_HWQ_WIN_NOTE;

// report.c 的同步例程（DIRQL，持中断锁，与 ISR、与其它同步例程互斥）里调：按载荷的类型与节点查窗口表并判定，返回
// RKG_HWQ_WIN_REPORT 时调用方仍然调 DxgkCbNotifyInterrupt。不写日志、不取锁。Value 见 RkgHwqWinPlan。
ULONG RkgHwqWinGateSync(_In_ const DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data, _In_ ULONG64 Value, _Out_ RKG_HWQ_WIN_NOTE *Note);
// report.c：门控截下之后、放掉中断锁再调（≤ DISPATCH）：同一原因只写第一次，之后只计数。
VOID RkgHwqWinGateLog(_In_ const RKG_HWQ_WIN_NOTE *Note);
// report.c：RkgNotifyInterrupt 的带值版本。MONITORED_FENCE_SIGNALED 的载荷不带进度值，复位窗口的日志与补报要它，
// 由调用方另给；其余类型的值从载荷里取，Value 不用。返回值同 RkgNotifyInterrupt（被门控截下时返回 FALSE）。
BOOLEAN RkgNotifyInterruptValue(_In_ PGPU_DEVICE Dev, _In_ const DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data, _In_ ULONG64 Value);
// hwq.c：系统不会再为开着的复位窗口调 ResumeHwEngine 时关掉全部节点的窗口（RkgHwqWinAbandon），压住的上报丢弃，
// 每个开着的窗口写一行原因。调用点：ResetFromTimeout 返回之前、StopDevice 与 StartDevice 的入口。PASSIVE。
VOID RkgHwqWinAbandonAll(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);
// hwq.c：节点 n 的复位窗口现在开着没有（诊断读：窗口表只在同步例程里改，这里读到的值只进日志，不参与判定）。
BOOLEAN RkgHwqWinIsOpenNode(_In_ ULONG Node);
// hwq.c：Tdr.Active 为 1 期间的一次系统上下文提交或一步上报写一行 'W'（限次见 RKG_HWQ_TDRLOG_LIMIT，判定是纯函数
// RkgHwqTdrLogNote）。Mask 是这一次事件的计数位（1u << RKG_HWQ_TDRK_*）。Queue 只进日志；Cs 为 RKG_HWQ_NO_INDEX 时
// 写 -1。Fence 是这一笔的写地址，FenceBefore 是写之前的栅栏内存值。Reported：1 = 报出去了，0 = 没报，-1 = 没有写地址、
// 没走到上报。PASSIVE～DISPATCH。
VOID RkgHwqTdrSysNote(_In_ PGPU_DEVICE Dev, _In_ uint32_t Mask, _In_z_ PCSTR Step, _In_ const void *Queue,
                      _In_ ULONG Cs, _In_opt_ const void *Fence, _In_ ULONG64 Value, _In_ ULONG64 FenceBefore,
                      _In_ LONG Reported);
// hwq.c：RestartFromTimeout（清 Tdr.Active 之前）与 RkgTdrAbandon 里调，写一行合计。PASSIVE。
VOID RkgHwqTdrRoundSummary(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);
#endif
