// pwrsave.h：电源状态切换的纯判定——断电前挂起全部在槽任务组（每槽发什么请求、挂起超时怎么改期、清缓存失败怎么收尾、
// 整体结果怎么定）、引擎挂起与恢复的状态转移与提交去向、D3 走温路径还是冷路径、D0 温重启的选路、步骤名与结果、
// 段保留标志的组合、电源循环测试入口的开关与入参、渲染引擎入口的放行判定、冷丢失标志与上报顺序；
// 另声明内核侧入口 RkgSchedSuspendAllLocked、RkgEngineSuspend、RkgEngineResume。
// 文档：KMD-HIB-GSUSP、KMD-HIB-WARM
// SPDX-License-Identifier: MIT
// Copyright 2023 Collabora ltd.
// Copyright (c) 2026 Meari
// 上面的上游版权行照 Linux drivers/gpu/drm/panthor/panthor_sched.c 保留；panthor 按其双许可中的 MIT 使用。
//
// 编译约束同 engreset.h：纯判定部分（本文件上半 + pwrsave_calc.c）不引用 ntddk.h / rk3588gpu.h，内核（group.c）与主机
// 单测（test/hosttest_core.c）编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。输入是调用方在 SchedLock
// 下取的快照，这里只做判定：不访问锁、不读写寄存器、不解引用指针。
// 规则见 docs/kmd/hibernate/group-suspend/design.md；参考实现见 [参考: ref/linux/panthor/panthor_sched.c:2826-2956]。
#pragma once

#include "rk3588gpu_wddm.h"

#define RKG_PS_SLOTS  8u   // 本板固件报 8 个 CSG 槽位（driver/engine.c 从固件摘要取槽数）

// 组的生命周期状态，取值与 render.h 的 RKG_GROUP_* 相同（group.c 直接把 G->State 传进来）。
// 只在这里抄一份编号，是为了 pwrsave_calc.c 能进主机单测而不引入内核头。
#define RKG_PS_GROUP_CREATED    0u
#define RKG_PS_GROUP_ACTIVE     1u
#define RKG_PS_GROUP_TERMINATED 2u
#define RKG_PS_GROUP_DEAD       3u
#define RKG_PS_GROUP_SUSPENDED  4u

// 每槽第一次要写的请求。能运行的组发 SUSPEND；不能运行（已终止、有致命错误等）或预留区不可达的发 TERMINATE；
// 空槽与已在挂起状态的组不发。
#define RKG_PS_ACT_NONE      0u
#define RKG_PS_ACT_SUSPEND   1u
#define RKG_PS_ACT_TERMINATE 2u

// 每槽最后的去向。日志按这些值写"动作、ack 结果、去向"。
#define RKG_PS_SLOT_EMPTY        0u   // 空槽
#define RKG_PS_SLOT_KEPT         1u   // 挂起确认，解绑后保留全部资源，状态记挂起
#define RKG_PS_SLOT_ALREADY      2u   // 组本来就在挂起状态：只把槽空出
#define RKG_PS_SLOT_TERM_RUNNING 3u   // 本来不能运行，发终止并确认
#define RKG_PS_SLOT_TERM_NOACK   4u   // 发终止但没 ack：按已终止处理（固件不可信，调用者退回冷路径）
#define RKG_PS_SLOT_TERM_TIMEOUT 5u   // 挂起超时：改发终止，只作废这一个组
#define RKG_PS_SLOT_TERM_FLUSH   6u   // 挂起已确认，但清 L2/LSC 失败：刚挂起的组终止
#define RKG_PS_SLOT_TERM_UNLINKED 7u  // 能运行，但组所在进程的预留区不可达：改发终止并确认。CS 现场丢失，恢复后不 RESUME

// 整体结果。前四个调用者按成功处理，RKG_PS_FLUSH_FAIL 退回冷路径。
#define RKG_PS_EMPTY          0u   // 没有在槽组
#define RKG_PS_ALL_SUSPENDED  1u   // 全部挂起保留
#define RKG_PS_MIXED          2u   // 有的挂起保留、有的终止（本来不能运行或挂起超时）
#define RKG_PS_ALL_TERMINATED 3u   // 全部终止（没有可保留的组，或硬件不可用）
#define RKG_PS_FLUSH_FAIL     4u   // 清 L2/LSC 失败：刚挂起的组全部终止

typedef struct _RKG_PS_SLOT_IN {
  uint32_t  Present;   // 槽上有组（Eng->Slots[s].Group 非空）
  uint32_t  State;     // RKG_PS_GROUP_*
  uint32_t  CanRun;    // RkgGroupCanRun 的结果
  uint32_t  AckOk;     // 这个槽的第一次请求（SUSPEND / TERMINATE）状态域 ack 已到齐
  // 组所在进程的预留区不可达（group.c 的挂起门判 RKG_RG_KEEP_UNMAPPED）。SUSPEND 时固件把 CS 现场写回该 VM，
  // tiler 堆上下文就在预留区里，写回会触发写访问的根级页错误；所以能运行的组也改发 TERMINATE（不写回）。0 = 可达。
  uint32_t  Unlinked;
} RKG_PS_SLOT_IN;

typedef struct _RKG_PS_IN {
  uint32_t  SlotCount;    // 用到的槽数，超过 RKG_PS_SLOTS 按 RKG_PS_SLOTS 算
  uint32_t  HwOk;         // RkgSchedHwOk：0 = 不发任何请求，全部按终止收
  uint32_t  FlushFailed;  // 清 L2/LSC 失败（只在有挂起确认时才由调用者置 1）
  RKG_PS_SLOT_IN Slots[RKG_PS_SLOTS];
} RKG_PS_IN;

typedef struct _RKG_PS_SLOT_OUT {
  uint32_t  Act;        // 第一次请求 RKG_PS_ACT_*
  uint32_t  Res;        // 最后去向 RKG_PS_SLOT_*
  uint32_t  Terminate;  // 挂起超时：要补发 TERMINATE（1 = 是）
} RKG_PS_SLOT_OUT;

typedef struct _RKG_PS_PLAN {
  RKG_PS_SLOT_OUT Slots[RKG_PS_SLOTS];
  uint32_t  FirstMask;      // 第一次一次写完、一次写门铃寄存器的槽位
  uint32_t  EscalateMask;   // 挂起超时、要补发 TERMINATE 的槽位
  uint32_t  SuspendCount;   // 发了 SUSPEND 的槽数
  uint32_t  KeepCount;      // 挂起保留的组数（含本来就在挂起状态的）
  uint32_t  TerminateCount; // 最后终止的组数
  uint32_t  NoAckCount;     // 第一次 TERMINATE 没 ack 的组数（补发那次由调用者另算）
  uint32_t  Result;         // RKG_PS_*
  uint32_t  UnlinkedCount;  // 因预留区不可达由 SUSPEND 改为 TERMINATE 的组数（含终止没 ack 的；硬件不可用时不计）
} RKG_PS_PLAN;

// 这个槽第一次发什么请求（空槽、能运行、已终止、已挂起），不看预留区。
uint32_t RkgPsSlotRequest(uint32_t Present, uint32_t State, uint32_t CanRun);
// 同上，再看预留区：本来要发 SUSPEND 而 Unlinked 非 0 时改发 TERMINATE；其余结果与 RkgPsSlotRequest 相同。
uint32_t RkgPsSlotRequestResv(uint32_t Present, uint32_t State, uint32_t CanRun, uint32_t Unlinked);
// 填每槽的 Act / Res / 补发位与各计数、整体结果。返返回 Out->Result。
uint32_t RkgPsPlan(const RKG_PS_IN *In, RKG_PS_PLAN *Out);

// ---- 引擎挂起与恢复的状态转移与提交去向 -------------------------------------------------------------------------------
// 引擎状态，取值与 render.h 的 RKGPU_ENGINE_* 相同（含"已挂起"= 4）。绕开内核头抄一份编号，主机单测才编得进。
#define RKG_PS_ENG_OFF        0u
#define RKG_PS_ENG_READY      1u
#define RKG_PS_ENG_RESETTING  2u
#define RKG_PS_ENG_LOST       3u   // 故障：复位失败或强制停止后仍有打开的渲染文件
#define RKG_PS_ENG_SUSPENDED  4u
// 纯函数不接受这条边：调用者保持原状态、写原因，再走现行冷路径或等复位结束。
#define RKG_PS_ENG_ILLEGAL    0xFFFFFFFFu

// 电源动作。SUSPEND / RESUME 由温路径调；STOP 由现有强停（RkgEngineStopLocked）覆盖，这里只把表写全。
#define RKG_PS_ENG_OP_SUSPEND 0u
#define RKG_PS_ENG_OP_RESUME  1u
#define RKG_PS_ENG_OP_STOP    2u

// 提交进来时的处理。
#define RKG_PS_SUB_DEFER      0u   // 入待发队列、不就地推入：已挂起、判死、没绑槽、硬件不可用。不报错
#define RKG_PS_SUB_PUSH       1u   // 入队并就地推入：可用、未判死、组在槽、没有待处理的抢占

// 状态转移：返回新状态，非法边返返回 RKG_PS_ENG_ILLEGAL。不访问锁、不读写寄存器。
uint32_t RkgPsEngineNext(uint32_t Op, uint32_t State);
// 这次提交入队后要不要就地推入（Bound = 组在槽、硬件可用、没有待处理的抢占）。
uint32_t RkgPsSubmitRoute(uint32_t EngState, uint32_t Faulted, uint32_t Bound);

// ---- D3 走温路径还是冷路径 -------------------------------------------------------------------------------------------
// 硬件状态，取值与 driver/rk3588gpu_ioctl.h 的 RK3588GPU_HW_* 相同（0~4 原有，5 = 断电且保留内存）。
#define RKG_PS_HW_OFF          0u
#define RKG_PS_HW_ON           1u
#define RKG_PS_HW_FW_LOADED    2u
#define RKG_PS_HW_FW_RUNNING   3u
#define RKG_PS_HW_BROKEN       4u
#define RKG_PS_HW_OFF_KEPT     5u

// 关机系的 ActionType，取值与 ntpoapi.h 的 POWER_ACTION 相同（本板用到 0~8）。
#define RKG_PS_ACTION_SHUTDOWN       4u
#define RKG_PS_ACTION_SHUTDOWN_RESET 5u
#define RKG_PS_ACTION_SHUTDOWN_OFF   6u

// 走哪条路。只有第一个是温路径；其余写明退回冷路径的原因，调用者按原因写一行日志。
#define RKG_PS_POWER_WARM        0u   // 温路径：挂起引擎、停 MCU、关 AS0、L2 下电、整卡断电，内存保留
#define RKG_PS_POWER_COLD_ACTION 1u   // 关机系 ActionType：走现行关机拆除
#define RKG_PS_POWER_COLD_SWITCH 2u   // 开关 WarmPower = 0
#define RKG_PS_POWER_COLD_ENGINE 3u   // 引擎状态不是可用或已挂起
#define RKG_PS_POWER_COLD_HW     4u   // HwState 不是 FW_RUNNING（或已断电保留内存）

// D3 走温路径还是冷路径。ActionType、引擎状态、HwState、开关 WarmPower（非 0 = 开）四个入参定结果。
// 判定顺序：关机系 → 开关 → 引擎状态 → HwState；越靠前的原因优先写进日志。不访问锁、不读写寄存器。
uint32_t RkgPsPowerRoute(uint32_t ActionType, uint32_t EngState, uint32_t HwState, uint32_t WarmPower);
// 上面返返回值的英文名，日志用；不认识的返返回值写 "?"。
const char *RkgPsPowerRouteName(uint32_t Route);

// ---- D0 温重启 --------------------------------------------------------------------------------------------------------
// 可不可走温重启：HwState 是"断电且保留内存"、引擎已挂起、开关 WarmPower 非 0，三件事同时成立。其余值是退回现行
// 冷 bringup 的原因，调用者按原因写一行日志。
#define RKG_PS_RESUME_WARM        0u   // 温重启：上电、软复位、L2 上电、重装并启动固件、恢复引擎
#define RKG_PS_RESUME_COLD_SWITCH 1u   // 开关 WarmPower = 0
#define RKG_PS_RESUME_COLD_STATE  2u   // HwState 不是 OFF_KEPT：没有保留的内存
#define RKG_PS_RESUME_COLD_ENGINE 3u   // 引擎不是已挂起

// D0 走温重启还是现行冷 bringup。判定顺序：开关 → HwState → 引擎状态。不访问锁、不读写寄存器。
uint32_t RkgPsWarmResumeRoute(uint32_t HwState, uint32_t EngState, uint32_t WarmPower);
// 上面返返回值的英文名，日志用；不认识的返返回值写 "?"。
const char *RkgPsWarmResumeRouteName(uint32_t Route);

// 温重启的步骤。失败行与单测按这些编号取步骤名；成功用 DONE。
#define RKG_PS_WSTEP_POWER_ON 0u
#define RKG_PS_WSTEP_RESET    1u
#define RKG_PS_WSTEP_L2_ON    2u
#define RKG_PS_WSTEP_FW       3u   // 固件重装与启动（GpuFwReloadAndStart）
#define RKG_PS_WSTEP_ENGINE   4u   // 引擎恢复（RkgEngineResume）
#define RKG_PS_WSTEP_DONE     5u

// 温重启各步骤的英文名（失败行写 `at '<name>'`）；不认识的返返回值写 "?"。
const char *RkgPsWarmStepName(uint32_t Step);

// 温重启的结果。成功时 Ok = 1、Step = DONE、Status = 0；失败时 Ok = 0、Step 是失败的那一步、Status 原样保留，
// 调用者按 Ok = 0 退回冷 bringup。GroupsKept 与 Vms 取自温断电保留的计数（PsSuspendedGroups / PsUnboundVms）。
typedef struct _RKG_PS_WARM_RESUME {
  uint32_t Ok;
  uint32_t Step;
  int32_t  Status;
  uint32_t GroupsKept;
  uint32_t Vms;
} RKG_PS_WARM_RESUME;

void RkgPsWarmResumeOutcome(uint32_t GroupsKept, uint32_t Vms, uint32_t Step, int32_t Status, RKG_PS_WARM_RESUME *Out);

// ---- 段的保留标志 ------------------------------------------------------------------------------------------------------
// 三个保留位的位值照 DXGK_SEGMENTFLAGS：PreservedDuringStandby 0x80、PreservedDuringHibernate 0x100、
// PartiallyPreservedDuringHibernate 0x200 [SDK: shared/d3dkmddi.h]。这里是纯判定，不引 WDK 头。
#define RKG_PS_SEG_KEEP_STANDBY   0x080u
#define RKG_PS_SEG_KEEP_HIBERNATE 0x100u
#define RKG_PS_SEG_KEEP_PARTIAL   0x200u
#define RKG_PS_SEG_KEEP_MASK      (RKG_PS_SEG_KEEP_STANDBY | RKG_PS_SEG_KEEP_HIBERNATE | RKG_PS_SEG_KEEP_PARTIAL)

// 返返回值。合法组合只有四种：1/1/0（0x180）、1/0/1（0x280）、1/0/0（0x080）、0/0/0（0x000）。
#define RKG_PS_SEG_LEGAL      0u   // 输入已是四种合法组合之一
#define RKG_PS_SEG_NORMALIZED 1u   // 缺待机位：补上后得到合法组合
#define RKG_PS_SEG_REFUSED    2u   // 拒绝：带三个保留位以外的位，或补上待机位后仍不是合法组合

// 给"要设哪些保留位"，回合法组合。缺待机位的休眠位补上待机位（两个休眠位都要求同时设待机位）；两个休眠位同时设
// 得到 1/1/1，不在四种之内，拒绝；带三个保留位以外的位也拒绝。拒绝时 *Out = 0，调用者不设保留位并写原因。
// 不访问锁、不读写寄存器；Out 不能为空。
uint32_t RkgPsSegPreserve(uint32_t Want, uint32_t *Out);
// 这个标志字里的保留位是不是四种合法组合之一（其它位不看）。
uint32_t RkgPsSegPreserveLegal(uint32_t Flags);
// 上面返返回值的英文名，日志用；不认识的返返回值写 "?"。
const char *RkgPsSegPreserveName(uint32_t Result);

// ---- 电源循环测试入口 -------------------------------------------------------------------------------------------------
// 开关与入参校验。PowerCycleTest 0 = 拒绝；OffMs 上限 500 ms（留在 TDR 2 s 以内）；Mode 只收 0（温）与 1（冷）；
// 状态只收 HwState FW_RUNNING 与引擎 READY（复位中、已停、断电保留内存都不能做一次完整循环）。判定顺序固定：
// 开关 → OffMs → Mode → HwState → 引擎状态，越靠前的原因优先写进日志。不访问锁、不读写寄存器。
#define RKG_PS_PC_OK          0u
#define RKG_PS_PC_REF_SWITCH  1u   // PowerCycleTest 为 0（缺省）
#define RKG_PS_PC_REF_OFFMS   2u   // OffMs 超过 RKG_PS_PC_OFF_MS_MAX
#define RKG_PS_PC_REF_MODE    3u   // Mode 不是 0 或 1
#define RKG_PS_PC_REF_HW      4u   // HwState 不是 FW_RUNNING
#define RKG_PS_PC_REF_ENGINE  5u   // 引擎不是 READY（复位中、已停、故障、已挂起）
#define RKG_PS_PC_REF_COUNT   6u

#define RKG_PS_PC_OFF_MS_MAX  500u

uint32_t RkgPsPowerCycleCheck(uint32_t OffMs, uint32_t Mode, uint32_t PowerCycleTest, uint32_t HwState, uint32_t EngState);
// 上面返返回值的英文名，日志用；不认识的返返回值写 "?"。
const char *RkgPsPowerCycleReasonName(uint32_t Reason);

// ---- 渲染引擎入口的放行判定 -------------------------------------------------------------------------------------------
// 两个入口（0xC00 Escape 的 RkgEscEngineEnter、DEV_QUERY 的 RkgEngineQueryInfo）用同一份判定。入参是引擎状态与"rundown 已收掉"（取 ExAcquireRundownProtection 的结果）。判定顺序固定：状态 → rundown。
// 理由：挂起在置 SUSPENDED 之后才调 ExWaitForRundownProtectionRelease，挂起期间两者都不合格；报状态更能说明要等恢复。
#define RKG_PS_GATE_OK          0u   // 放行
#define RKG_PS_GATE_REF_STATE   1u   // 引擎不是 READY（已挂起、复位中、故障、已停）
#define RKG_PS_GATE_REF_RUNDOWN 2u   // 状态是 READY 但 rundown 已收掉：挂起收了，恢复没有重开
#define RKG_PS_GATE_OK_RTPM_OFF 3u   // 放行：引擎因运行时电源断电而挂起、rundown 已重开（RkgPsEntryGate 不返返回它，由
                                     // gpu_rtpm_calc.h 的 RkgGpuRtpmEntryGate 给出；只读缓存或只改内存的入口仍然执行）

// 引擎入口放不放行。RundownCompleted 非 0 = ExAcquireRundownProtection 已经失败。不访问锁、不读写寄存器。
uint32_t RkgPsEntryGate(uint32_t EngState, uint32_t RundownCompleted);
// 上面返返回值的英文名，日志用；不认识的返返回值写 "?"。
const char *RkgPsEntryGateName(uint32_t Gate);

// ---- 冷丢失标志与上报顺序 ---------------------------------------------------------------------------------------------
// 可恢复冷路径（电源循环测试的冷分支）终止的旧组要记住"上下文状态已丢"：之后到达的提交不执行，只按序报一次冷丢失故障。
// 温路径的单组终止、普通销毁与 PnP 停止不置这个标志，行为不变。判定只看入口与组状态，不访问锁、不解引用指针。
#define RKG_PS_COLD_KEEP      0u   // 不置：不是冷入口（温路径终止、销毁、PnP 停止）
#define RKG_PS_COLD_MARK      1u   // 置：可恢复冷路径终止的旧组
#define RKG_PS_COLD_SKIP_DEAD 2u   // 不置：复位后清表留下的 DEAD 组，上下文已随复位失效，不重复报

// 这个组该不该置冷丢失标志。ColdEntry = 1 表示入口是可恢复冷路径；State 取 RKG_PS_GROUP_*；Destroyed = 1 表示组已销毁。
uint32_t RkgPsColdLostMark(uint32_t ColdEntry, uint32_t State, uint32_t Destroyed);
// 上面返返回值的英文名，日志用；不认识的返返回值写 "?"。
const char *RkgPsColdLostMarkName(uint32_t Mark);

// 一批退役项（表头起连续已完成的项）的报文顺序，按 fence 顺序走一遍：故障项（页错误或冷丢失）之前还没报的普通项
// 先报一次完成（取其中最后一项），再报这一项的故障；走完之后报这一批最后一项的完成。系统按 DmaPageFaulted 的
// FaultedFenceId 把节点的完成值抬到它 [SDK: shared/d3dkmddi.h]，所以故障必须在它之前的提交都已完成时才报，
// 报出的号也不会低于已报出的最大编号。一次推进最多处理 RKG_PS_REPORT_MAX 项（调用者据此截断这一批，剩下的留给
// 下一次推进，顺序不变）。
#define RKG_PS_REPORT_MAX     8u
#define RKG_PS_REPORT_FAULT   1u   // 上报故障（DMA_PAGE_FAULTED；载荷在退役项上）
#define RKG_PS_REPORT_DONE    2u   // 上报普通完成（DMA_COMPLETED，报这一段的最后一个 fence）

typedef struct _RKG_PS_RETIRE_IN {
  uint32_t  FenceId;    // 退役表项的 fence（按弹出顺序 = fence 顺序）
  uint32_t  Fault;      // 1 = 这一项是故障项（页错误或冷路径丢掉的提交）
} RKG_PS_RETIRE_IN;

typedef struct _RKG_PS_REPORT_STEP {
  uint32_t  Kind;       // RKG_PS_REPORT_*
  uint32_t  FenceId;    // 要上报的 fence
} RKG_PS_REPORT_STEP;

typedef struct _RKG_PS_REPORT_PLAN {
  uint32_t  Steps;      // 生成的步骤数（0 = 这一批不报）
  uint32_t  Faults;     // 其中的故障数
  uint32_t  Completed;  // 完成步骤的 fence（0 = 没有完成步骤）
  RKG_PS_REPORT_STEP Step[RKG_PS_REPORT_MAX + 1u];
} RKG_PS_REPORT_PLAN;

// 这一批退役项按什么顺序上报。Count 超过 RKG_PS_REPORT_MAX 或 Out 为空时返回 0、不填 Out。
uint32_t RkgPsRetireReportPlan(const RKG_PS_RETIRE_IN *In, uint32_t Count, RKG_PS_REPORT_PLAN *Out);

// ---- 内核侧入口 -------------------------------------------------------------------------------------------------------
// 断电前挂起全部在槽组：能运行且预留区可达的发 SUSPEND，其余发终止；一次写完、一次写门铃寄存器、逐槽等 ack；挂起超时的组改发终止、
// 只作废它；清 L2 与 LSC，清失败时刚挂起的组全部终止；全部组解绑离槽，保留组对象、环、接口页、同步对象与挂起缓冲。
// 调用者持 HwGate 独占（调度线程停在共享门上）与 SchedLock，PASSIVE 级（等 ack 最多每槽 100 ms、清缓存 100 ms）。
// 返返回 STATUS_SUCCESS：全部组已按上表收好（挂起保留或终止）；STATUS_DEVICE_HARDWARE_ERROR：清缓存失败、有终止没 ack
// 或硬件不可用，调用者退回现行冷路径。不置引擎判死、不排整卡复位：下一步停 MCU 失败同样由调用者退回冷路径。
#if defined(_KERNEL_MODE)
#include "render.h"
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgSchedSuspendAllLocked(_In_ PRKG_ENGINE Eng);
// 引擎挂起与恢复。挂起取 HwGate 独占（调度线程停在共享门上）；恢复只改软件账、屏蔽与状态，唤醒调度线程。
// 两者都不释放组、VM、固件段与内存池，也不停调度线程。
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgEngineSuspend(_In_ PGPU_DEVICE Dev);
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgEngineResume(_In_ PGPU_DEVICE Dev);
#endif
