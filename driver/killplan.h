// killplan.h：驱动杀组的原因，以及杀组之后怎样让应用知道它的工作被丢弃了。
// 文档：KMD-RCV-DET
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 pfplan.h：不引用 ntddk.h 与 render.h（render.h 引用本文件，RkgGroupKillLocked 的原型要原因类型），内核与
// 主机单测（test/hosttest_sched.c）编同一份。判定的实体在 hwq_calc.c（与硬件调度一支的 RkgHwqJobTimeoutPlan 同处）。
//
// 杀组点一律经 group.c 的 RkgGroupKillLocked 并给出原因；杀组函数在终止之前按 RkgKillReportPlan 的结果做上报准备
// （submit.c 的 RkgSchedKillReportLocked），杀组点自己不置标记、不上报。RkgKillReportPlan 与 RkgKillCauseName 的 switch
// 不带 default：新增原因而漏写规则时 MSVC 报 C4062，内核与主机单测都按 /W4 /WX 编译，漏写即编译失败；主机单测逐个
// 原因核对两种调度方式下的结果。
//
// 系统一侧的规则：
//  - 硬件调度下系统不自己判单个组的超时，也没有"单个上下文出错"的直接上报。驱动报 GPU_ENGINE_TIMEOUT，系统调
//    ResetHwEngine，驱动在里面对被杀组的硬件上下文调 DxgkCbInvalidateHwContext，系统把它所在的设备标成出错
//    [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md]。
//  - 软件调度下 DXGK_INTERRUPT_DMA_PAGE_FAULTED "should be raised when a GPU encounters an error condition that requires
//    OS to perform a recovery action, such as putting the running packet device in error or resetting the GPU"；
//    故障不是页错误时 FaultedVirtualAddress 取 D3DGPU_NULL，用 FaultErrorCode 描述错误
//    [SDK: ne-d3dkmddi-_dxgk_interrupt_type.md、ns-d3dkmddi-_dxgkargcb_notify_interrupt_data.md]。
//    DXGK_INTERRUPT_DMA_FAULTED 标注 "Reserved for system use. Do not use in your driver."，不用。
//    系统收到类型 9 后把这个包所在的设备置错，之后该设备的提交被丢弃（docs/external/dxgkrnl/scheduling.md 的"页错误上报"）。
#pragma once

#include "rk3588gpu_wddm.h"

// 杀组的原因（RkgGroupKillLocked 的入参）
typedef enum _RKG_KILL_CAUSE {
  RKG_KILL_JOB_TIMEOUT = 0,        // 驱动的作业超时（submit.c 的 RkgSchedCheckTimeoutsLocked）
  RKG_KILL_SUSPEND_TIMEOUT = 1,    // CSG 挂起到上限仍未确认，升级为终止（group.c 的 RkgCsgSuspendStepLocked）
  RKG_KILL_PROGRESS_TIMER = 2,     // 固件进展计时器到期（CSF_CSG_PROGRESS_TIMER_EVENT，事件轮里杀）
  RKG_KILL_CS_FATAL = 3,           // 命令流致命异常（CS_FATAL；类型 0x41 另把引擎判死）
  RKG_KILL_SUSPEND_FAULT = 4,      // 挂起时带着未处理的 CS 致命错误（挂起判定的 FATAL 一支）
  RKG_KILL_HEAP_GROW = 5,          // 分块堆扩展失败（内存不足以外的错误）
  RKG_KILL_QUEUE_STOP = 6,         // 拆硬件队列时 CS 停不下来
  RKG_KILL_BIND_FAIL = 7,          // 绑槽或 START 失败
  RKG_KILL_PAGE_FAULT = 8,         // MMU 页错误（页错误路径自己上报）
  RKG_KILL_DESTROY = 9,            // 上下文销毁
  RKG_KILL_VM_CLOSE = 10,          // 虚拟机关闭（进程退出）
  RKG_KILL_CAUSE_COUNT = 11
} RKG_KILL_CAUSE;

// 判定结果（RkgKillReportPlan 的返返回值）
#define RKG_KILL_REPORT_NONE        0u  // 不另报：系统不需要知道（上下文销毁、虚拟机关闭），或别的路径已经或将会告诉系统
                                        // （页错误上报、引擎判死后的 TDR、软件调度挂起超时扣住上报等 TDR、组已带待作废
                                        // 标记、组进来时已终止过）
#define RKG_KILL_REPORT_NOCTX       1u  // 硬件调度下组没有硬件上下文：没有可作废的对象，只写一行原因
#define RKG_KILL_REPORT_INVALIDATE  2u  // 硬件调度：置待作废标记，放锁后报 GPU_ENGINE_TIMEOUT，ResetHwEngine 作废硬件上下文
#define RKG_KILL_REPORT_DMA_FAULT   3u  // 软件调度：组里第一个带错完成的提交到退役表头时报 DMA_PAGE_FAULTED（地址 0、
                                        // 厂商码 RKG_FAULT_CODE_GROUP_KILLED），系统把它的设备置错

typedef struct _RKG_KILL_IN {
  RKG_KILL_CAUSE Cause;
  uint32_t       HwSch;            // 1 = 硬件调度已打开（Eng->HwSchActive）
  uint32_t       Wddm;             // 1 = WDDM 上下文的组（提交带系统的 fence）
  uint32_t       HasHwContext;     // 1 = 组带硬件上下文（RKG_GROUP.hHwContext）
  uint32_t       PendInvalidate;   // 1 = 组已带待作废标记
  uint32_t       EngineFaulted;    // 1 = 引擎已判死（Eng->Faulted），TDR 接手
  uint32_t       WaitForTdr;       // 1 = 软件调度的挂起超时已扣住节点 0 的上报等 TDR（RkgRetireSuspendTimeoutLocked）
  uint32_t       Live;             // 1 = 组进来时还活着（CREATED、ACTIVE 或 SUSPENDED）
} RKG_KILL_IN;

// 杀组之后的上报方式（RKG_KILL_REPORT_*）
uint32_t RkgKillReportPlan(const RKG_KILL_IN *In);

// 事件轮（group.c 的 RkgSchedProcessEventsLocked）杀"不能再运行"的组时按组上的标志认原因：销毁优先（上下文正在拆，
// 不上报），其次进展计时器（事件轮里置 Timedout 的只有它），其余是致命错误（不能运行又没有前两个标志时只剩 Fatal
// 或 FatalQueues）。
RKG_KILL_CAUSE RkgKillCauseOfFlags(uint32_t Destroyed, uint32_t Timedout);

// 原因的英文短语（日志与上报行用）
const char *RkgKillCauseName(RKG_KILL_CAUSE Cause);

// 判定结果的英文短语（杀组行用）
const char *RkgKillReportName(uint32_t Report);
