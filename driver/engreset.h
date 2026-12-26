// engreset.h：单引擎复位的纯判定——返回成功还是失败、LastAbortedFenceId 取哪个值、哪些组是受害组；
// 挂起等待结束时的收尾判定（CS 致命错误遇到 SUSPEND 不 ack），以及测试钩子 DEFER_FATAL 的推迟判定
//（ENGINE_CTL op 5：调度线程读到的下一个 CS 致命错误先不处理，等挂起检查收走或到时处理）。
// 文档：KMD-RCV-ENG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 logring.h：不引用 ntddk.h / rk3588gpu.h，内核（engreset.c）与主机单测（test/hosttest_core.c）编同一份；
// 定宽整数取 rk3588gpu_wddm.h 的双模式定义。
// 输入是调用方在 SchedLock、RetireLock 下取的快照，这里只做判定：不访问锁、不读写寄存器、不解引用指针。
#pragma once

#include "rk3588gpu_wddm.h"

// 单引擎复位不设最小间隔：上一次成功的单引擎复位之后不久又挂起，照样按单引擎复位处理。连续挂起由系统的每进程上限
// 处理；"刚复位又挂"若是整卡的问题，复位核心自身的固件检查（PING、CSG TERMINATE 应答）查得出，那时返回失败交整卡复位。

// 受害组表容量：系统缺省给一个节点排 14 个包，退役表项与保留项都出自这 14 个，16 留余量。
// 真超了说明状态不对，返回失败交整卡——少终止一个组比多返回一次失败代价大。
#define RKG_ER_MAX_VICTIMS    16u

// 组的生命周期状态，取值与 render.h 的 RKG_GROUP_* 相同（group.c 直接把 G->State 传进来）。
// 只在这里抄一份编号，是为了 engreset_calc.c 能进主机单测而不引入内核头。
#define RKG_ER_GROUP_CREATED    0u
#define RKG_ER_GROUP_ACTIVE     1u
#define RKG_ER_GROUP_TERMINATED 2u
#define RKG_ER_GROUP_DEAD       3u
#define RKG_ER_GROUP_SUSPENDED  4u

// 挂起等待（RkgCsgWaitAcks）结束时怎么收尾。CS 致命错误 / 故障与 SUSPEND 不 ack 同时发生时，
// 出错的组不能继续跑：按致命错误终止这个 CSG、视为它已经让出，不判引擎死。
// 取值与 csffw.h 的 CSF_CSG_STATE_MASK 相同；这里另抄一份，engreset_calc.c 才能进主机单测而不引入内核头。
#define RKG_ER_CSG_STATE_MASK  0x00000007u

#define RKG_ER_SUSPEND_OK         0u   // 挂起已确认，按成功路径离槽
#define RKG_ER_SUSPEND_FATAL      1u   // 有待处理的 CS 致命错误或故障：终止这个 CSG、组的包带错完成，不判引擎死
#define RKG_ER_SUSPEND_ESCALATE   2u   // SUSPEND 到上限仍未确认：改为终止这个 CSG（panthor_sched_suspend 的升级），
                                       // TERMINATE 也不确认时由杀组路径判引擎死
#define RKG_ER_SUSPEND_WAIT       3u   // 没确认、没故障、没到上限：下一轮再查（请求一律异步，不持锁等待）
#define RKG_ER_SUSPEND_RESET      4u   // 整卡 TDR 在进行或引擎已判死：不再等，这个组交给复位收，不判死、不排复位

// 一个槽的挂起请求现场与 CS 事件，由调用方在 SchedLock 下读出来。
typedef struct _RKG_ER_SUSPEND_INPUT {
  int32_t  Status;      // 0 = ack 的状态域等于请求的状态域；没有确认时调用方填 0xC00000B5
  uint32_t Acked;       // 取到的 ack 位：状态域三个位都在才算收到
  uint32_t State;       // 同步之后的组状态（RKG_ER_GROUP_*）
  uint32_t FatalCs;     // 待处理的 CS 致命事件位图（CS 位 = 1 << 队列号），来自 CS 的 req/ack 差
  uint32_t FaultCs;     // 待处理的 CS 故障事件位图，同上
  uint32_t FatalCode;   // 第一个致命事件的 CS 输出 Fatal 字段，只作快照：日志用同一来源的 BadCode；固件先翻事件位、后写字段，可能是 0
  uint32_t Faulted;     // 引擎已判死（Eng->Faulted 非 0）
  uint32_t TdrActive;   // 整卡 TDR 在进行（Eng->Tdr.Active 非 0）
  uint64_t WaitedUs;    // 从发出 SUSPEND 到这次判定的时长（µs）
  uint64_t LimitUs;     // 确认上限（µs）：固件上限 RKG_CSG_SUSPEND_TIMEOUT_US；要回报系统的请求取它与回报期限的小者
} RKG_ER_SUSPEND_INPUT;

// 表项类型：退役表与保留表的项都按这三种归类
#define RKG_ER_ENTRY_RENDER   0u   // 普通提交（有作业、有组）
#define RKG_ER_ENTRY_PAGING   1u   // 真分页包
#define RKG_ER_ENTRY_NULL     2u   // 空包：按已完成登记，没有作业，也没有组

// 判定结果（RkgErPlan 的返回值与 RKG_ER_PLAN.Result）。OK、OK_NOTHING 是返回 STATUS_SUCCESS 的两种情形，其余返回
// STATUS_UNSUCCESSFUL 交整卡。按结果分支写日志的 switch 不写 default、把 Result 转成本类型再分支，并在那一段打开
// C4062：增删结果时漏写的分支编译即报错。
typedef enum _RKG_ER_RESULT {
  RKG_ER_OK            = 0,   // 返回成功，终止受害组
  RKG_ER_OK_NOTHING    = 1,   // 返回成功，没有未完成包，不访问任何组
  RKG_ER_FAIL_OFF      = 2,   // 开关关
  RKG_ER_FAIL_STATE    = 3,   // 引擎不在 READY
  RKG_ER_FAIL_FAULTED  = 4,   // 引擎已判死（Faulted 非 0）
  RKG_ER_FAIL_TDR      = 5,   // 整卡 TDR 在进行
  RKG_ER_FAIL_PAGING   = 6,   // 有分页包未完成
  RKG_ER_FAIL_TOO_MANY = 7,   // 受害组超过 RKG_ER_MAX_VICTIMS
  RKG_ER_FAIL_STUCK    = 8    // 连续多次"没有未完成包"而系统仍判超时：驱动看不见它在等的东西，交整卡复位
} RKG_ER_RESULT;

// "没有未完成包"连续答几次之后不再答成功。系统在一次 TDR 里连续调两次 ResetEngine（间隔约 40～50 ms），
// 第二次进来时已无未完成包——那种情形最多两次；连续答到第 RKG_ER_NOTHING_STREAK_MAX 次之后还答"无事可做"，
// 说明系统等的东西驱动手里没有（硬件调度下节点栅栏恒 0，见 RKG_ER_INPUT 的 HwInFlight 一项），继续每 3 s
// 答成功就永远不升级整卡复位（开发板实测：设备重启之后 80 分钟里每 3 s 一次，随后关机卡住、bugcheck 0x9F）。
#define RKG_ER_NOTHING_STREAK_MAX 3u

// 退役表项 / 保留项。Group = 组的日志编号（RKG_GROUP.Handle，0x1000 + 序号）；分页包与空包填 0。
typedef struct _RKG_ER_ENTRY {
  uint32_t  Fence;
  uint32_t  Type;      // RKG_ER_ENTRY_*
  uint32_t  Group;
} RKG_ER_ENTRY;

typedef struct _RKG_ER_INPUT {
  uint32_t  Enabled;      // Parameters\EngineReset，非 0 = 开
  uint32_t  Ready;        // 引擎在 READY
  uint32_t  TdrActive;    // Eng->Tdr.Active 非 0
  uint32_t  Faulted;      // Eng->Faulted 非 0 = 引擎已判死（整卡复位成功后会清 0）
  uint32_t  FaultReason;  // Eng->FaultReason：判死原因值，只原样带出供日志，不参与判定
  uint32_t  Completed;    // 快照：驱动的最后完成 fence
  uint32_t  Submitted;    // 快照：驱动的最后提交 fence
  uint32_t  HeldPaging;   // 保留的分页包数（Eng->HeldPagingCount）
  // 硬件调度下各组 CS 队列未完成作业的组数。硬件队列的作业不进退役表（没有 SubmissionFenceId），
  // 引擎复位只看退役表会判成"没有未完成包"；这里由调用方按组把它补进 Entries（每组建一项）。
  uint32_t  HwInFlight;   // 补进 Entries 的硬件调度未完成组数（0 = 没有；非 0 时不能按"最后提交 = 最后完成"判无事）
  // 这一笔之前，同一节点已经连续答过几次"没有未完成包"（RKG_ER_OK_NOTHING），中间没有新提交、没有终止过组。
  // 调用方从 engreset.c 的连续计数读（提交类 DDI 收下新作业时清 0）；到 RKG_ER_NOTHING_STREAK_MAX 之后判 RKG_ER_FAIL_STUCK。
  uint32_t  NothingStreak;
  uint32_t  EntryCount;   // 退役表项在前、保留项与硬件调度未完成项在后
  const RKG_ER_ENTRY *Entries;
  uint32_t  LiveCount;    // 在册的 WDDM 组编号（Eng->WddmGroups 里每个组的 Handle）
  const uint32_t *LiveGroups;
} RKG_ER_INPUT;

typedef struct _RKG_ER_PLAN {
  uint32_t  Result;       // RKG_ER_RESULT 的取值
  uint32_t  FaultReason;  // 原样带出，返回失败时日志写它
  uint32_t  Completed;    // 原样带出：返回成功之前要打这两个值
  uint32_t  Submitted;
  uint32_t  LastAborted;  // 返回成功时交给系统的 DXGKARG_RESETENGINE.LastAbortedFenceId
  uint32_t  VictimCount;
  uint32_t  Victims[RKG_ER_MAX_VICTIMS];
} RKG_ER_PLAN;

uint32_t RkgErPlan(const RKG_ER_INPUT *In, RKG_ER_PLAN *Out);
int RkgErSucceeded(uint32_t Result);
int RkgErFenceInWindow(uint32_t Fence, uint32_t Completed, uint32_t Submitted);
// 挂起请求每轮怎么推进：有 CS 致命错误 / 故障就按致命错误收尾，不判引擎死；TDR 在进行或引擎已判死时交给复位；
// 确认了就离槽；没确认时到上限前一直等，到上限升级为终止这个 CSG。
uint32_t RkgErSuspendPlan(const RKG_ER_SUSPEND_INPUT *In);
// 本次调用要不要收尾这个受害组。TerminatedHere = 本函数刚发过 TERMINATE 并收到 ack 的槽上的组：
// 那时状态已被 csg_slot_sync_state_locked 置为 TERMINATED，但槽、环与未完成作业都还没收。
// 调用前就已经 DEAD / TERMINATED 的组不重复收尾（TERMINATED 还留在槽上时由整卡复位收拾）。
int RkgErVictimNeedsFinish(uint32_t State, uint32_t TerminatedHere);
// 复位计数只在真的终止了组时加一。返回成功但一个组都没收的复位不加。
int RkgErCountsReset(uint32_t Result, uint32_t Done);
// 复位时一个组判主因还是连带（整卡复位与单引擎复位共用，group.c 的 RkgGroupResetVerdictLocked 调）：复位前已置
// Timedout、Fatal 或 FatalQueues 的组是主因，标记不改（KEEP）；其余组置 Timedout，CulpritKnown（这一批里认出了主因）
// 时标连带（INNOCENT），认不出时一律按主因（CULPRIT）。系统的 TDR 先于驱动的作业超时到时，未完成作业数分不出谁拖住了
// 节点，复位前置下的标记是唯一可靠的依据。
#define RKG_ER_VERDICT_KEEP     0u
#define RKG_ER_VERDICT_CULPRIT  1u
#define RKG_ER_VERDICT_INNOCENT 2u
uint32_t RkgErResetVerdict(uint32_t Timedout, uint32_t Fatal, uint32_t FatalQueues, uint32_t CulpritKnown);
// 复位判主因时这个组是否算"已知主因"：复位前已置 Timedout / Fatal / FatalQueues 的组，或已被驱动先杀、带
// PendInvalidate 等本次 ResetHwEngine 作废的组（这类组已 TERMINATED、不在受害表里，只看受害表会漏掉真凶，
// 把正常排队组判成主因连坐作废）。group.c 的 RkgSchedTerminateVictimsLocked / RkgSchedTerminateAllLocked 与 hwq.c
// 的 RkgHwqResetHwSelf 共用这一份口径。
int RkgErCulpritMark(uint32_t Timedout, uint32_t Fatal, uint32_t FatalQueues, uint32_t PendInvalidate);
// ResetHwEngine 入口时已有带 PendInvalidate 的驱动已杀主因组（HasPendCulprit），其余非待作废组都没有
// Timedout / Fatal / FatalQueues（OtherBad == 0），且硬件/固件健康（HwHealthy：PING 正常、非引擎挂死、非 TDR、未判死）
// 时返回 1：本次复位不把正常排队组送入终止与作废，只作废 PendInvalidate 主因组，完成 GPU_ENGINE_TIMEOUT 闭环。
// 其余情况返回 0，走常规引擎复位（凭 CulpritKnown = TRUE 把非主因组标为 INNOCENT，作废时 collateral 1）。
int RkgErPendOnly(uint32_t HasPendCulprit, uint32_t OtherBad, uint32_t HwHealthy);

// ---- ENGINE_CTL op 5（DEFER_FATAL）测试钩子的推迟判定 --------------------------------------------------------------------
// 状态由调用方持有（group.c 的文件级单份，SchedLock 下读写）；这里做判定与转移，不访问锁、不读写寄存器。
// 一次性：设定（Armed=1）后，调度线程读到的第一个 CS 致命错误被推迟（Active=1、记目标与期限）；
// 这一个事件到期前每次再读到都继续压着，到期还没被挂起检查收走就处理；推迟期间别的组的事件仍然处理。
// 设备停止、整卡复位时由调用方清零整个状态。

#define RKG_ER_DEFER_PROCESS  0u   // 照原路径立即处理（未设定 / 别的组的事件 / 一次性已用掉）
#define RKG_ER_DEFER_FIRST    1u   // 设定后读到的第一个致命错误：推迟它（记目标与期限；调用方写推迟行）
#define RKG_ER_DEFER_HOLD     2u   // 已推迟的同一事件未到期：继续压着（事件位保持未确认，不写日志）
#define RKG_ER_DEFER_EXPIRED  3u   // 到期还没遇挂起：处理（调用方写一行说明）

typedef struct _RKG_ER_DEFER {
  uint32_t  Armed;        // engine_ctl 设定后、还没推迟过事件（1 = 是）
  uint32_t  Active;       // 已推迟一个事件，Target* 与 DeadlineUs 有效
  uint32_t  ArmMs;        // 设定的推迟毫秒数（第一次推迟时算期限用）
  uint32_t  TargetGroup;  // 推迟的事件属于这个组（RKG_GROUP.Handle）
  uint32_t  TargetSlot;
  uint32_t  TargetCs;
  uint64_t  DeadlineUs;   // 到期时刻（µs，GpuNow100ns()/10 的口径；NowUs >= 它就处理）
} RKG_ER_DEFER;

// 本次读到的 CS 致命错误的身份与时刻，由调用方在 SchedLock 下取好。
typedef struct _RKG_ER_DEFER_EVENT {
  uint32_t  Group;
  uint32_t  Slot;
  uint32_t  Cs;
  uint64_t  NowUs;
} RKG_ER_DEFER_EVENT;

// 是否推迟、是否到时。转移规则：FIRST 消耗 Armed、记录目标与期限；EXPIRED 清 Active（一次性结束）。
uint32_t RkgErDeferVerdict(RKG_ER_DEFER *St, const RKG_ER_DEFER_EVENT *Ev);
// 挂起等待结束时的检查（RkgErSuspendPlan 走到 RKG_ER_SUSPEND_FATAL）收走推迟中的事件：匹配目标就
// 清 Active、返回 1；不匹配返回 0、不动状态（留给到时处理或清扫）。
int RkgErDeferSuspendTakes(RKG_ER_DEFER *St, uint32_t Group, uint32_t Slot, uint32_t Cs);

// ---- CSG 请求等不到确认时那一刻的现场（TERMINATE / START / SUSPEND 超时的判读） -------------------------------------
// 以前超时只记槽号与组号，"请求没送到固件"与"送到了但固件不认这个状态转换"在证据上分不开（开发板上
// 先后几次 TERMINATE 超时的读数都是这样）。判定输入是调用方在 SchedLock 下读出的快照：CSG 槽的 req/ack、全局门铃的
// req/ack（这一对才是把状态请求送到固件的那个门铃）、槽的双门铃 req/ack（各 CS 的环门铃）、status_state，以及
// 硬件是否在跑、引擎是否已判死。这里只做判定，不访问锁、不读写寄存器、不解引用指针。
//
// 一个槽的 req 字里同时有状态域、ENDPOINT_CONFIG、STATUS_UPDATE 三类请求，另有固件置的四个事件位
// （SYNC_UPDATE / IDLE / 进度计时 / CS irq 的提示位）。开发板实测读数说明固件在同一个 req 字里还有
// 未确认的请求时不去做新的状态转换（驱动侧在重排一处已按这条规则避开写 ENDPOINT_CONFIG，见 group.c 的
// RkgSchedFwPrioReorderLocked）；因此"这个槽还有没应答的事件位"本身就是一种可以重试的现场，不是判死。
#define RKG_ER_CSG_REQ_ACKED          0u   // 状态域已是这次请求的值：固件确认了
// 门铃没被取走：全局 doorbell_req 的这一位与 ack **不同**。门铃是翻位信号（group.c 的 RkgRingCsgDoorbells 里调的 CsfToggleReqs 是
// ((Ack ^ Mask) & Mask) | (Req & ~Mask)，定义在 csffw.c 的 CsfToggleReqs），响门铃把这一位写成与 ack 相反的值，固件取走一次才把 ack
// 抄回成同一个值；所以"req 位 != ack 位"= 这一位还在等固件取，"req 位 == ack 位"= 固件已经取走了。
// 判据与两份参考一致：panthor_fw.h 的事件位定义一节写 req 位 = !ack 位、panthor_fw.c 的 panthor_fw_csg_wait_acks 的等待条件是
// (ack & mask) == req 才算应答 [参考: ref/linux/panthor/panthor_fw.h 的 CSG 事件位定义、panthor_fw.c 的 panthor_fw_wait_acks / panthor_fw_csg_wait_acks]。
#define RKG_ER_CSG_DOORBELL_NOT_TAKEN 1u   // 门铃还没被取走：全局 doorbell_req 的这位与 ack 不同，请求还在等固件取
#define RKG_ER_CSG_STATE_UNCHANGED    2u   // 门铃已取走（req 位 == ack 位）、状态域没变：固件取走了请求却没做这个转换
#define RKG_ER_CSG_EVENTS_UNACKED     3u   // 这个槽还有没应答的事件位（SYNC_UPDATE / IDLE / 进度计时）：先收走事件再发
#define RKG_ER_CSG_ENGINE_DOWN        4u   // 硬件不在跑（HwOn / interface ready）或引擎已判死：这次请求没有去处

// 事件位（取值与 csffw.h 的 CSF_CSG_EVT_MASK 相同；另抄一份，engreset_calc.c 才能进主机单测）。
#define RKG_ER_CSG_EVT_MASK           0xB0000000u

typedef struct _RKG_ER_CSG_ACK_INPUT {
  uint32_t  Slot;
  uint32_t  WantState;        // 这次请求的状态域（CSF_CSG_STATE_*；TERMINATE = 0）
  uint32_t  Req;              // In->Req
  uint32_t  Ack;              // Out->Ack
  uint32_t  DoorbellReq;      // Dev->Fw.GlbIn->DoorbellReq：状态请求经这一位送到固件
  uint32_t  DoorbellAck;      // Dev->Fw.GlbOut->DoorbellAck
  uint32_t  SlotDoorbellReq;  // In->DoorbellReq：这个槽各 CS 的环门铃
  uint32_t  SlotDoorbellAck;  // Out->DoorbellAck
  uint32_t  StatusState;      // Out->StatusState：IS_IDLE 位
  uint32_t  HwOn;             // Dev->HwOn
  uint32_t  IfaceReady;       // Dev->Fw.IfaceReady
  uint32_t  Faulted;          // Eng->Faulted 非 0
  uint64_t  WaitedUs;         // 从发出请求到这次判定的时长（µs）
} RKG_ER_CSG_ACK_INPUT;

// 判读（顺序：已应答 → 引擎不在 → 事件没取走 → 门铃没被取走 → 门铃取走而状态域没变）。
uint32_t RkgErCsgAckVerdict(const RKG_ER_CSG_ACK_INPUT *In);
// 判定名的日志文字（group.c 写超时行与明细行）。
const char *RkgErCsgAckName(uint32_t Verdict);
// 这个现场值不值得再发一次：引擎不在、已应答之外的三类都是"请求没被固件处理"，收走事件位重发一次可能就过，
// 直接判死整个引擎代价太大（一次终止超时会让同引擎八个槽上的组全丢）。
int RkgErCsgAckRetryable(uint32_t Verdict);

// ---- 发终止之前的两个前置步骤 ---------------------------------------------------------------------------------------
// 两份参考实现在离开一个 CSG 槽之前都把这些位收干净：panthor 的 group_unbind_locked 先跑 sched_process_csg_irq_locked，
// 每轮的 tick_ctx_init 还先做一次 STATUS_UPDATE 往返并等 ack [参考: ref/linux/panthor/panthor_sched.c 的 group_unbind_locked 与 tick_ctx_init]；
// kbase 的 cleanup_csg_slot 离槽前先读 CSG_REQ/CSG_ACK 收 SYNC_UPDATE [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/
// arm/bifrost/csf/mali_kbase_csf_scheduler.c 的 cleanup_csg_slot]。本驱动的 req 字里状态域之外还有 ENDPOINT_CONFIG(bit4)、
// STATUS_UPDATE(bit5) 两类翻位请求与三个固件置的事件位（SYNC_UPDATE bit28 / IDLE bit29 / PROGRESS_TIMER_EVENT bit31）：
// 前两类由各自的 apply 路径按 ack 收，事件位只由 RkgCsgProcessIrqLocked 收。这里把"发状态转换之前先收成与 ack 相等"
// 补成一步，与两份参考的次序一致。
// 这是按参考实现补齐的前置步骤，**不是已证实的根因**：开发板上三次超时那一刻 req 与 ack 的 bit4/bit5 都相等
// （例如 `req 10000030 ack 10000032` 的 bit4 两边都是 1），那一刻并没有未应答的请求位；现场签名是状态域
// req=TERMINATE(0)/ack=SUSPEND(2) 而门铃已被取走（req 位 == ack 位）、status_state = IS_IDLE。
#define RKG_ER_CSG_DRAIN_DONE         0u   // 收干净了：状态域以外的请求位与事件位都与 ack 相等
#define RKG_ER_CSG_DRAIN_ACK_EVT      1u   // 还有固件置的事件位：把 ack 那段抄回 req 应答，然后再查一次
#define RKG_ER_CSG_DRAIN_WAIT_UPDATE  2u   // 还有没被固件取走的 ENDPOINT_CONFIG / STATUS_UPDATE：只能等固件取走
#define RKG_ER_CSG_DRAIN_EXPIRED      3u   // 到了等待上限还没收干净

// 状态域以外的两类翻位请求（取值与 csffw.h 的 CSF_CSG_ENDPOINT_CONFIG / CSF_CSG_STATUS_UPDATE 相同，另抄一份，
// engreset_calc.c 才能进主机单测）。
#define RKG_ER_CSG_UPD_MASK           0x00000030u

typedef struct _RKG_ER_CSG_DRAIN_INPUT {
  uint32_t  Req;              // In->Req
  uint32_t  Ack;              // Out->Ack
  uint32_t  Expired;          // 已经到了等待上限（1 = 是）
} RKG_ER_CSG_DRAIN_INPUT;

typedef struct _RKG_ER_CSG_DRAIN_OUT {
  uint32_t  Action;           // RKG_ER_CSG_DRAIN_*：这一轮做什么
  uint32_t  EvtAck;           // ACK_EVT 时要抄回 req 的事件位（其余情形为 0）
  uint32_t  Pending;          // 仍未应答的位（状态域以外），日志用
} RKG_ER_CSG_DRAIN_OUT;

// 收位计划（顺序：先应答事件位 → 再等 ENDPOINT_CONFIG / STATUS_UPDATE 被取走 → 到期就 EXPIRED）。
uint32_t RkgErCsgDrainPlan(const RKG_ER_CSG_DRAIN_INPUT *In, RKG_ER_CSG_DRAIN_OUT *Out);

// 一个 CSG req 字里还有哪些位没应答（取 Req ^ Ack），按位枚举名字写进 Buf：状态域单独写成 req 与 ack 两个值，
// 状态域以外的位按名字列出；没有未应答的位写 "none"。返回写入的字节数（不含结尾 NUL）。Cch 至少
// RKG_ER_CSG_BITS_TEXT_MAX 才能写全（写不下时按截断收尾，不会越界）。
#define RKG_ER_CSG_BITS_TEXT_MAX      192u
uint32_t RkgErCsgUnackedText(uint32_t Req, uint32_t Ack, char *Buf, uint32_t Cch);
// 状态域取值的名字（CSF_CSG_STATE_*，另抄一份）："TERMINATE" / "START" / "SUSPEND" / "RESUME"，其余写 "?"。
const char *RkgErCsgStateName(uint32_t State);

