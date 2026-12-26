// group.c：CSG 静态槽表与固件优先级、组/队列生命周期、CSG/CS 接口编程、START/TERMINATE/STATUS_UPDATE、固件事件
// （CSG/CS：fault、fatal、tiler OOM、progress timer、idle、sync update）、杀组与终止后处理、引擎停止/复位钩子、
// WDDM 组的建立与销毁（RkgGroupCreateWddm / RkgGroupDestroyWddm）、组状态查询（RkgGroupEscGetState）、组释放链。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-SLOT-BIND、KMD-SCH-SLOT-EVICT、KMD-SCH-CTX-FREE
// 静态槽：固件优先级 = 类别基数 + (7 − 槽号)；tiler OOM 在调度线程处理，分配 chunk 时不持 SchedLock。
// 来源：下列函数的流程、检查顺序与返回值按原样写 Linux panthor（drivers/gpu/drm/panthor，SPDX GPL-2.0 or MIT，按 MIT 使用）：
//   * panthor_sched.c（Copyright 2023 Collabora ltd.）：group_bind_locked / group_unbind_locked、group_can_run、
//     cs_slot_prog_locked / cs_slot_reset_locked、csg_slot_sync_state_locked、csg_slot_prog_locked、
//     cs_slot_process_fatal_event_locked / fault_event_locked / tiler_oom_event_locked、cs_slot_process_irq_locked、
//     csg_slot_process_progress_timer_event_locked、sched_process_csg_irq_locked、csgs_upd_ctx_apply_locked（等 ack、
//     超时 → 复位）、tick_ctx_apply 里"Start new groups"一段（START | ENDPOINT_CONFIG）、group_process_tiler_oom、
//     group_term_post_processing、group_release_work / group_free_queue、panthor_group_create / group_create_queue /
//     panthor_group_destroy / panthor_group_get_state / panthor_group_pool_destroy、panthor_sched_suspend 的"全部终止"
//     部分（复位②③、引擎停止）。
//   * panthor_fw.c（Copyright 2023 Collabora ltd.）：panthor_fw_wait_acks / panthor_fw_csg_wait_acks（acked 的算法）、
//     panthor_fw_ring_csg_doorbells、panthor_fw_alloc_queue_iface_mem / panthor_fw_alloc_suspend_buf_mem（大小与映射属性）、
//     panthor_fw_csg_endpoint_req_set（接口 < 4.0 用 32 位 endpoint_req）。
//   * panthor_drv.c（Copyright 2018 Marty E. Plummer <hanetzer@startmail.com>、2019 Linaro, Ltd., Rob Herring
//     <robh@kernel.org>、2019 Collabora ltd.）：panthor_ioctl_group_create / group_destroy、group_priority_permit。
// 不做：独立 tick 定时器、syncwait 对象、profiling、fdinfo。
// 空闲组挂起离槽、有作业时恢复重进槽：组状态增加 SUSPENDED；
// 只在有组等槽且槽满时触发，每轮至多 1 个；SUSPEND 只改 req 状态域，不重新编程；RESUME 全量编程并置 req RESUME | ENDPOINT_CONFIG；
// ack 超时排复位、组留槽不解绑；TDR 复位时收不在槽的 CREATED / SUSPENDED 组。时间片与忙组换出见下面的轮转一节。
// 按 VM 整组换出：AS 满（找到空槽仍 BUSY）时一轮换出一个 VM 的全部在槽组，腾出 AS；槽满换出前先过
// 门——等槽组的 VM 能获得 AS 才换，否则按推迟处理（不白换）。
// 时间片轮转：有组等槽 / AS 且空闲换出无解时，每 tick（Parameters\TimeSliceMs，缺省 50 ms，
// 0 = 关）换出一个在槽活跃组（允许冻结 InFlight；被换出组按空闲换出的路径排回、RESUME 后接着跑，冻结的 fence 在那之后完成）；AS 满且无全空闲 VM 时按 VM 整组轮转。不该轮转时零固件流量。
// 中途抢占：BindWaiting 不放被抢占扣着的组回槽
// （RkgGroupHeldBlocked）；RESUME 时记 mid_resume；终止后处理放掉组里保留的项（RkgGroupHeldDropLocked，在 submit.c），
// 带页错误的保留项留到重提交认领（RkgGroupTermPostLocked）。
// 挂起等待结束时有待处理的 CS 致命错误 / 故障就按致命错误收尾：只终止这个 CSG、组的包带错完成，不判引擎死；
// 判定在 engreset_calc.c 的 RkgErSuspendPlan。
// 硬件上下文与硬件队列：RkgGroupAddHwQueue / RkgGroupRemoveHwQueue——硬件队列在组里新增或
// 拆掉一个 CS 队列号（不绑槽、不访问硬件，等下一次绑槽的全量编程生效）；建组时的同步对象缓冲按上限 8 个队列预分，
// 建组后再加的队列号也有同步对象可用（submit.c 按 Q->Index 定位）。
//
// 锁：HwGate(L2) → SchedLock(L5) → AsLock(L6，
// RkgVmActive/Idle 内部) → EvtLock(L8，RkgEngineWake 内部) → ReqLock(L9，全局 doorbell_req)。
//   * CSG/CS input 区、队列环接口只在 HwGate + SchedLock 下写（DPC 不访问它们）；调度线程持 SchedLock 前一定先持
//     HwGate 共享，所以持 HwGate 独占的一方（引擎停止、复位）拿 SchedLock 不会与调度线程互等。
//   * 组的内核 BO 只在组释放链里释放（RkgGroupReleaseDrain：不持任何锁）。
// 复位请求一律经 RkgResetRequest（reset.c）；tiler OOM 用 RkgVmGetHeapPool + RkgHeapGrow /
// RkgHeapReturnChunk + RkgHeapPoolPut（heap.c）。
// 锁操作经 RkgLockAcquire / RkgLockRelease（RKG_LOCK = KMUTEX）。
// 建组分 RkgGroupCheckParams（参数检查）+
//   RkgGroupBuild（建簿记 + 内核对象）+ RkgGroupBindStartLocked（绑槽启动）；WDDM 普通上下文的组：RkgGroupCreateWddm /
//   RkgGroupDestroyWddm、可接收判据 RkgGroupCanAccept（CREATED 也能收作业）、调度线程的绑槽步 RkgSchedBindWaitingLocked（判据：
//   预留区全部链接 + 根表 PA 已有）；RkgGroupKillVm 杀组前取肇事包 fence。系统上下文不建组、不占槽。
// GROUP_GET_STATE 的入口是 RkgGroupEscGetState(G, Args)，G 由 escape.c 按 hContext（CreateContext 返回给 dxgkrnl 的 RKG_CONTEXT*）
//   的 Group 字段传入。组没有用户可见的句柄表，G->Handle 只作日志编号。
#include "wddmif.h"    // render.h + RKG_CTX_PRIV（rk3588gpu_wddm.h）+ 原型
#include "engreset.h"  // RkgErVictimNeedsFinish（刚 ack 的受害组仍要收尾的判定）
#include "jobseq.h"    // JS_SYNCOBJ_STRIDE、JsRingSizeValid、JsParamsFromCsif、JsHeapOomEval
#include "jobtimeout.h" // 离槽保存 / 回槽接算的剩余超时（RkgJobTimeoutSuspendRemain / ResumeDeadline）
#include "pwrsave.h"   // 断电前挂起全部在槽组的逐槽判定（RkgPsSlotRequest / RkgPsPlan）
#include "hwq.h"       // RKG_HWQ_BAND_* 与 RKG_HWQ_BAND_PLAN；SuspendContext 的判定与完成中断上报
#include "hwq_calc.h"  // 暂扣进度栅栏的来源（RKG_HWQ_HOLD_SRC_*）
#include "resvlink.h"  // 预留区脱链与页错误时对在槽组的处理判定（RkgResvGroupDecide，主机单测用同一份）
#include "suspack.h"   // 挂起请求记录的发起方位、固件确认上限与在途判据（RkgSuspInFlight）
#include "pfplan.h"    // 组终止时带页错误的保留项留不留（RkgPfHeldKeep）
#include "vmfault.h"   // 页错误处置（RkgSchedHandleMmuFaults）调的 vm.c 分段入口：读现场、关 AS、归属行与现场扫描
#include "core_hooks.h" // RKG_CORE_HOOKS：挂起卡住时的现场行——显示 IOMMU 两组 STATUS、光圈扫描就绪位与页错误数（VopStatusNow / VopReady / VopFaultCount）
#include "sched_int.h"  // RkgRbIn / RkgRbOut：环的取址（与 submit.c、hwq_exec.c、jtdiag.c 同一份）

// 组的私有外壳：render.h 的 RKG_GROUP 在最前面；队列对象与组一次分配
typedef struct _RKG_GROUP_X {
  RKG_GROUP   G;
  RKG_QUEUE   Q[RKG_MAX_CS_PER_CSG];
  ULONG       TilerOom;       // SchedLock：待处理 tiler OOM 的 CS 位（panthor group->tiler_oom）
} RKG_GROUP_X;

#define RKG_GX(Group)  CONTAINING_RECORD((Group), RKG_GROUP_X, G)

static BOOLEAN RkgGroupFrozen (RKG_GROUP *G);      // 轮转冻结中的组：SUSPENDED 且还有未完成作业（实现见"绑槽等待"一节）

// ---- 小工具 ---------------------------------------------------------------------------------------------------------

static ULONG
RkgPopcount64 (ULONG64 X)
{
  ULONG N = 0;

  while (X != 0) {
    X &= X - 1;
    N++;
  }
  return N;
}

_Use_decl_annotations_
BOOLEAN
RkgSchedHwOk (PRKG_ENGINE Eng)
{
  PGPU_DEVICE Dev = Eng->Dev;

  return (BOOLEAN)(Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN && Dev->Fw.IfaceReady);
}

// panthor_fw_ring_csg_doorbells：翻全局 doorbell_req 的槽位、写门铃寄存器 0（全局 req 读改写与第 0 段共用 ReqLock）
static VOID
RkgRingCsgDoorbells (PRKG_ENGINE Eng, ULONG CsgMask)
{
  PGPU_DEVICE Dev = Eng->Dev;
  KIRQL       Irql;
  BOOLEAN     Ok = FALSE;

  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  if (Dev->Fw.IfaceReady) {
    KeMemoryBarrier();
    Dev->Fw.GlbIn->DoorbellReq = CsfToggleReqs(Dev->Fw.GlbIn->DoorbellReq, Dev->Fw.GlbOut->DoorbellAck, CsgMask);
    Ok = TRUE;
  }
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
  if (Ok) {
    GpuRingDoorbell(Dev, CSF_GLB_DOORBELL_ID);       // 内部先 dsb：input 写完再写门铃寄存器
  }
}

// 高分辨率定时器到期：叫醒正在等 CSG 请求确认的线程。DISPATCH。
_Use_decl_annotations_
VOID
RkgAckTimerFire (PEX_TIMER Timer, PVOID Context)
{
  UNREFERENCED_PARAMETER(Timer);
  (VOID)KeSetEvent(&((PRKG_ENGINE)Context)->AckTick, IO_NO_INCREMENT, FALSE);
}

// 等 CSG 请求确认时两次查看之间睡 1 ms。KeDelayExecutionThread 的到期时刻按系统时钟节拍取整（缺省 15.6 ms），
// 开发板实测 25～62 ms 的挂起确认因此每次多等 0～15 ms；高分辨率定时器不受节拍限制。定时器没有分配到时退回
// KeDelayExecutionThread。等事件带 32 ms 的上限：定时器万一没有到期，等待也照样结束，外层循环按截止时刻判超时。
// 上一次睡眠留下的到期通知最多让本次提前醒一次，外层循环多查看一次确认，没有别的影响。Locked。
static VOID
RkgCsgAckSleep (PRKG_ENGINE Eng)
{
  LARGE_INTEGER T;

  if (Eng->AckTimer == NULL) {
    T.QuadPart = -10000;                             // 1 ms
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &T);
    return;
  }
  (VOID)KeResetEvent(&Eng->AckTick);
  (VOID)ExSetTimer(Eng->AckTimer, -10000, 0, NULL);  // 1 ms 后到期一次
  T.QuadPart = -320000;                              // 32 ms
  (VOID)KeWaitForSingleObject(&Eng->AckTick, Executive, KernelMode, FALSE, &T);
}

// panthor_fw_wait_acks + panthor_fw_csg_wait_acks：(ack & Mask) == (req & Mask)；先忙等约 2 ms，再按 1 ms 轮询到截止时刻
// Deadline（GpuNow100ns 口径；固件 ack 也会触发 JOB 中断，但中断交给调度线程，这里不依赖它）。超时时
// *Acked = ~(req ^ ack) & Mask，状态域不全就整个不算。Locked。
static NTSTATUS
RkgCsgWaitAcks (PRKG_ENGINE Eng, ULONG Slot, ULONG Mask, ULONG64 Deadline, PULONG Acked)
{
  volatile CSF_CSG_INPUT  *In = Eng->Slots[Slot].In;
  volatile CSF_CSG_OUTPUT *Out = Eng->Slots[Slot].Out;
  ULONG                    Want = In->Req & Mask;
  ULONG                    Ack;
  ULONG                    Spin = 0;

  for (;;) {
    KeMemoryBarrier();
    Ack = Out->Ack;
    if ((Ack & Mask) == Want) {
      *Acked = Mask;
      return STATUS_SUCCESS;
    }
    if (GpuNow100ns() > Deadline) {
      break;
    }
    if (Spin < 210) {                                // 同 GpuPollReg 节奏；按 10 µs 间隔轮询会把 ack 量化成 tick
      KeStallExecutionProcessor((Spin < 10) ? 1u : 10u);
      Spin++;
    } else {
      RkgCsgAckSleep(Eng);
    }
  }
  *Acked = ~(Ack ^ Want) & Mask;
  if ((*Acked & CSF_CSG_STATE_MASK) != CSF_CSG_STATE_MASK) {
    *Acked &= ~CSF_CSG_STATE_MASK;
  }
  return STATUS_IO_TIMEOUT;
}

// ---- CSG 批量请求（panthor 的 csgs_upd_ctx，[参考: ref/linux/panthor/panthor_sched.c:1932-2007]） ---------------------------
// 每槽登记 value/mask，一次写完各槽的 req、一次写门铃寄存器，再逐槽等确认；确认了状态域的槽按 ack 同步组状态，确认了
// STATUS_UPDATE 的槽同步各 CS 的阻塞与空闲（RkgCsgSyncQueuesStateLocked）。等不到确认（ack 与 req 仍不一致）的槽记进
// TimedoutMask，复位与否由调用者按自己的规则定。启动、重排优先级、杀组、整卡终止、受害组终止、断电前挂起与异步挂起的
// 发出都经这一份（异步挂起只写、只写门铃寄存器，不等：RkgCsgUpdRingLocked）。Locked。
typedef struct _RKG_CSG_UPD_CTX {
  ULONG TimeoutMs;                                   // 等确认的上限；RkgCsgUpdInit 置 RKG_CSG_ACK_TIMEOUT_MS
  ULONG UpdateMask;                                  // 登记过请求的槽
  ULONG TimedoutMask;                                // 等确认超时的槽（RkgCsgUpdApplyLocked 填）
  ULONG AckedState;                                  // 确认了状态域的槽（RkgCsgUpdApplyLocked 填）
  struct {
    ULONG Value;
    ULONG Mask;
  } Req[RKG_MAX_CSG_SLOTS];
} RKG_CSG_UPD_CTX;

static VOID RkgCsgSyncStateLocked(PRKG_ENGINE Eng, ULONG Slot);
static VOID RkgCsgSyncQueuesStateLocked(PRKG_ENGINE Eng, ULONG Slot);
static VOID RkgCsgProcessIrqLocked(PRKG_ENGINE Eng, ULONG Slot, BOOLEAN AllowDefer);
static VOID RkgGroupTermPostLocked(RKG_GROUP *G, BOOLEAN WaitForTdr);
static VOID RkgGroupKillExLocked(RKG_GROUP *G, RKG_KILL_CAUSE Cause, BOOLEAN WaitForTdr);

static VOID
RkgCsgUpdInit (RKG_CSG_UPD_CTX *C)
{
  RtlZeroMemory(C, sizeof(*C));
  C->TimeoutMs = RKG_CSG_ACK_TIMEOUT_MS;
}

// csgs_upd_ctx_queue_reqs：同一槽登记多次时按位合并（后登记的位覆盖先登记的同一位）
static VOID
RkgCsgUpdQueue (RKG_CSG_UPD_CTX *C, ULONG Slot, ULONG Value, ULONG Mask)
{
  if (Mask == 0 || Slot >= RKG_MAX_CSG_SLOTS) {
    return;
  }
  C->Req[Slot].Value = (C->Req[Slot].Value & ~Mask) | (Value & Mask);
  C->Req[Slot].Mask |= Mask;
  C->UpdateMask |= 1u << Slot;
}

// csgs_upd_ctx_apply_locked 的前半：一次写完各槽的 req、一次写门铃寄存器，不等确认。
static VOID
RkgCsgUpdRingLocked (PRKG_ENGINE Eng, RKG_CSG_UPD_CTX *C)
{
  ULONG s;

  if (C->UpdateMask == 0) {
    return;
  }
  KeMemoryBarrier();
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    if ((C->UpdateMask & (1u << s)) != 0) {
      Eng->Slots[s].In->Req = CsfUpdateReqs(Eng->Slots[s].In->Req, C->Req[s].Value, C->Req[s].Mask);
    }
  }
  RkgRingCsgDoorbells(Eng, C->UpdateMask);
}

// ---- 测试注入：状态请求的确认当作没到（Parameters\TermAckDrop，缺省 0 = 关） ------------------------------------
// 开发板上"请求发了、重发一次也不应答"这一类现场只能偶发碰上（开发板读数：上下文销毁刚撞上固件还有未应答的请求）：
// 切片要能确定地造出它，并且把"哪个槽 / 第几次请求 / 哪种请求"分开造，才有办法判复位②③ 是不是只丢了一组。
// 注入只影响判定，不动硬件与接口页：等确认照常做（固件真确认了，页上的 ack 也就是新的），只是结论按没到算、不按它同步
// 组状态——与 RkgSuspAckDropArmed 的做法相同。
// 值（REG_DWORD）：0 = 关；1 = 旧写法（自动选槽 + 每一次都丢 + 只丢 TERMINATE）；其余按位：
//   [7:0]   槽掩码（bit i = CSG i；0 = 自动：本设备启动里第一个发出被丢类型的槽）
//   [11:8]  丢该槽第几次同类请求（0 = 每一次、含重发；1 = 只丢第一次；2 = 只丢第二次 …）
//   [15:12] 自动选槽时选几个（0 或 1 = 一个；2 = 头两个发出被丢类型的槽……）——只在 [7:0] 为 0 时有意义。
//           槽掩码写死槽号在板上不可靠：开发板实测（切片 x-t501-s3-two）桌面那几组占着 CSG 0～5，
//           kmtsmoke 的组落在 CSG 6，掩码 0x03 整个切片一次都没命中，注入一直挂着到下一次设备启动才被拆上下文的
//           那一笔吃掉。写 2 就是"头两个真正发终止的槽"，与槽号无关。
//   16      丢 TERMINATE 的确认；17 丢 SUSPEND 的确认；18 丢 START / RESUME 的确认（三位都不写 = 只丢 TERMINATE）
// 一次性与开机闸门照 TdrSoftResetFail：值只对「设定之后的那一次设备启动」生效（device.c 的 GpuReadTermAckDropSwitch，
// 本次开机的第一次 StartDevice 读到残留值按 0 处理），复位②③ 用过一次即作废（Dev->TermAckDropUsed），每次设备启动把
// 下面的文件级量清回初始值（RkgSchedResetTermAckDrop）。一直丢的话每一次销毁上下文都判死引擎，系统 60 s 里的 5 次
// 超时恢复很快用光（同 TdrSoftResetFail 值 2 的注释）。SchedLock（调用点都持它）。
#define RKG_TERMACK_K_TERM   0u                     // 下标：TERMINATE（也用作类型位 1u << 0）
#define RKG_TERMACK_K_SUSP   1u                     // 下标：SUSPEND
#define RKG_TERMACK_K_START  2u                     // 下标：START / RESUME
#define RKG_TERMACK_K_COUNT  3u
#define RKG_TERMACK_SLOT_ANY 0u                     // 槽掩码 0 = 自动选槽

static ULONG   RkgTermAckDropPick[RKG_TERMACK_K_COUNT];   // 自动选槽：本设备启动里按"第一个发出被丢类型的槽"选中的那几个（位图）
static ULONG64 RkgTermAckDropSuspAt[RKG_MAX_CSG_SLOTS];   // 正在丢的 SUSPEND 请求（Rec.SentAt）：同一笔请求的每一轮轮询都丢
static ULONG   RkgTermAckDropSeen[RKG_MAX_CSG_SLOTS][RKG_TERMACK_K_COUNT];   // 每个槽每种请求见过几次（判"第几次"）
static ULONG   RkgTermAckDropLogs;                  // 已写过的注入行数：只写前几行，同一笔请求每轮轮询都丢时不刷日志
static ULONG64 RkgTermAckDropArmAt;                 // 本设备启动的时刻：RKG_TERMACK_ARM_DELAY_MS 从这里算；0 = 不设静默期
// 现场定位探针的行数预算（RkgT501SnapSlotLocked）：按设备启动重来。
#define RKG_T501_SNAP_MAX RKG_MAX_CSG_SLOTS
static ULONG   RkgT501SnapLines;                   // 本设备启动已写的槽行数
static BOOLEAN RkgT501SnapHead;                    // 汇总行写过没有
// 复位前那一行 X-T501 要用的账：哪一次注入命中过、丢了哪些槽与哪几种请求、复位前丢了几组、复位花了多久
static struct {
  ULONG   Value;                                    // 命中过的开关值（0 = 这一轮没有注入命中）
  ULONG   Reason;                                   // 这一轮复位的原因（RKGPU_RESET_*）
  ULONG   Mask;                                     // 实际丢过确认的槽
  ULONG   Kinds;                                    // 实际丢过的类型位（1u << RKG_TERMACK_K_*）
  ULONG   Attempt;                                  // 开关里的"第几次"（0 = 每一次）
  LONG    Lost;                                     // 复位②③ 之前的在槽组数 + 不在槽但带保留工作的组数
  ULONG   Terminated;                               // 发出终止并拿到固件确认的在槽组数
  ULONG64 StartUs;                                  // 复位②③ 开始那一刻
  ULONG   ResetMs;                                  // 判死到复位⑦ 的毫秒数
} RkgT501Out;

// 每次设备启动（device.c 的 GpuReadTermAckDropSwitch）从干净状态重来：上面几个量是文件级静态，跨适配器与跨开机共享。
// 板上一块 GPU 时只有一个适配器；多适配器同时开着时一次启动会把另一个适配器上还没用完的注入一起清掉，
// 正式包里开关缺省 0，这一条不影响产品行为。
_Use_decl_annotations_
VOID
RkgSchedResetTermAckDrop (VOID)
{
  RkgTermAckDropPick[RKG_TERMACK_K_TERM] = 0;
  RkgTermAckDropPick[RKG_TERMACK_K_SUSP] = 0;
  RkgTermAckDropPick[RKG_TERMACK_K_START] = 0;
  RtlZeroMemory(RkgTermAckDropSuspAt, sizeof(RkgTermAckDropSuspAt));
  RtlZeroMemory(RkgTermAckDropSeen, sizeof(RkgTermAckDropSeen));
  RkgTermAckDropLogs = 0;
  RkgTermAckDropArmAt = GpuNow100ns();                // 静默期从这里算（RKG_TERMACK_ARM_DELAY_MS）
  RkgT501SnapLines = 0;                               // 现场定位探针的行数按设备启动重来
  RkgT501SnapHead = FALSE;
  RtlZeroMemory(&RkgT501Out, sizeof(RkgT501Out));
}

// 开关值 → 槽掩码 / 第几次 / 类型位 / 自动选几个槽。1 是旧写法，其余按位解释；三个类型位都不写时只丢 TERMINATE。
static VOID
RkgTermAckDropDecode (ULONG Value, PULONG Mask, PULONG Attempt, PULONG Kinds, PULONG Pick)
{
  if (Value == 1u) {
    *Mask = RKG_TERMACK_SLOT_ANY;
    *Attempt = 0;
    *Kinds = 1u << RKG_TERMACK_K_TERM;
    *Pick = 1;
    return;
  }
  *Mask = Value & 0xFFu;
  *Attempt = (Value >> 8) & 0xFu;
  *Kinds = (Value >> 16) & 0x7u;
  *Pick = (Value >> 12) & 0xFu;
  if (*Pick == 0) {
    *Pick = 1;
  }
  if (*Kinds == 0) {
    *Kinds = 1u << RKG_TERMACK_K_TERM;
  }
}

static PCSTR
RkgTermAckDropKindName (ULONG Kind)
{
  switch (Kind) {
  case RKG_TERMACK_K_TERM:  return "TERMINATE";
  case RKG_TERMACK_K_SUSP:  return "SUSPEND";
  case RKG_TERMACK_K_START: return "START/RESUME";
  default:                  return "?";
  }
}

// 本次注入实际丢过的类型，写成 X-T501 的 kind= 字段（term / susp / start 用 + 连起来；没命中时 none）
static VOID
RkgTermAckDropKindText (ULONG Kinds, PCHAR Buf, ULONG Cb)
{
  Buf[0] = '\0';
  if ((Kinds & (1u << RKG_TERMACK_K_TERM)) != 0) {
    (VOID)RtlStringCbCatA(Buf, Cb, "term");
  }
  if ((Kinds & (1u << RKG_TERMACK_K_SUSP)) != 0) {
    (VOID)RtlStringCbCatA(Buf, Cb, (Buf[0] != '\0') ? "+susp" : "susp");
  }
  if ((Kinds & (1u << RKG_TERMACK_K_START)) != 0) {
    (VOID)RtlStringCbCatA(Buf, Cb, (Buf[0] != '\0') ? "+start" : "start");
  }
  if (Buf[0] == '\0') {
    (VOID)RtlStringCbCopyA(Buf, Cb, "none");
  }
}

// 这一次请求的确认要不要当作没到。Count = TRUE 时按"一次请求"计一次数（判"第几次"用）；FALSE 是同一笔请求的后续判读
// （杀组路径读现场那一次），只判不再计数。SentAt 只对 SUSPEND 有意义：确认在每一轮轮询里都读，同一笔请求一直算同一次。
// 位图里有几个位（自动选槽的上限用；RTL 的位图例程对单个 ULONG 太重）。
static ULONG
RkgTermAckDropPickCount (ULONG Picked)
{
  ULONG n = 0;

  while (Picked != 0) {
    Picked &= Picked - 1u;
    n++;
  }
  return n;
}

static BOOLEAN
RkgTermAckDropHit (PGPU_DEVICE Dev, ULONG Slot, ULONG Kind, ULONG64 SentAt, BOOLEAN Count)
{
  ULONG Mask, Attempt, Kinds, Pick;
  ULONG Seen;

  if (Dev == NULL || Dev->TermAckDrop == 0 || Slot >= RKG_MAX_CSG_SLOTS || Kind >= RKG_TERMACK_K_COUNT) {
    return FALSE;
  }
  if (Dev->TermAckDropUsed) {
    RkgTermAckDropPick[Kind] = 0;                   // 本次设备启动的那一次用掉了：下一次设备启动重新选槽
    return FALSE;
  }
  RkgTermAckDropDecode(Dev->TermAckDrop, &Mask, &Attempt, &Kinds, &Pick);
  if ((Kinds & (1u << Kind)) == 0) {
    return FALSE;
  }
  // 设备启动之后头几秒不丢：那一段是上一次留在引擎上的上下文被拆掉（StartDevice 之后 1 s 上下才发 TERMINATE），
  // 一次性注入会被它吃掉，切片等到自己的步骤时开关已经用完（render.h 的 RKG_TERMACK_ARM_DELAY_MS）。
  if (RkgTermAckDropArmAt != 0 &&
      (GpuNow100ns() - RkgTermAckDropArmAt) < (ULONG64)RKG_TERMACK_ARM_DELAY_MS * 10000u) {
    return FALSE;
  }
  if (Mask != RKG_TERMACK_SLOT_ANY) {
    if ((Mask & (1u << Slot)) == 0) {
      return FALSE;
    }
  } else if ((RkgTermAckDropPick[Kind] & (1u << Slot)) == 0) {
    if (RkgTermAckDropPickCount(RkgTermAckDropPick[Kind]) >= Pick) {
      return FALSE;                                 // 自动选槽的名额满了：后面的槽照常按固件确认收尾
    }
    RkgTermAckDropPick[Kind] |= 1u << Slot;         // 自动选槽：本设备启动里发出被丢类型的头几个槽
  }
  if (Count) {
    if (Kind == RKG_TERMACK_K_SUSP) {
      if (RkgTermAckDropSuspAt[Slot] != SentAt) {   // 新的一笔挂起请求：计一次
        RkgTermAckDropSuspAt[Slot] = SentAt;
        if (RkgTermAckDropSeen[Slot][Kind] < 0xFFFFFFFFu) {
          RkgTermAckDropSeen[Slot][Kind]++;
        }
      }
    } else if (RkgTermAckDropSeen[Slot][Kind] < 0xFFFFFFFFu) {
      RkgTermAckDropSeen[Slot][Kind]++;
    }
  }
  Seen = RkgTermAckDropSeen[Slot][Kind];
  if (Attempt != 0 && Seen != Attempt) {
    return FALSE;                                   // 只丢指定的那一次（其余各次照常按固件确认收尾）
  }
  RkgT501Out.Value = Dev->TermAckDrop;
  RkgT501Out.Mask |= 1u << Slot;
  RkgT501Out.Kinds |= 1u << Kind;
  RkgT501Out.Attempt = Attempt;
  if (Count && RkgTermAckDropLogs < 8u) {
    RkgTermAckDropLogs++;
    GpuLog('W', "sched: fault injection TermAckDrop (Parameters\\TermAckDrop value 0x%08lx): CSG %u %s ack treated as not "
           "arrived (request #%lu on this slot, slot %s)", (ULONG)Dev->TermAckDrop, Slot, RkgTermAckDropKindName(Kind), Seen,
           (Mask != RKG_TERMACK_SLOT_ANY) ? "from the mask"
                                          : ((Pick > 1u) ? "picked automatically as one of the first slots of its kind"
                                                         : "picked automatically as the first of its kind"));
  }
  return TRUE;
}

// 复位前按槽记一笔账：排 RKGPU_RESET_CSG_ACK_TIMEOUT 之前把"哪些槽的请求没应答"记进 Eng->CsgAckTimeoutMask，
// RkgSchedPreReset 复位②③ 只跳过这些槽、其余槽照常发 TERMINATE 并按固件确认收尾（CSG 应答超时只说明一个槽的
// 一次请求没应答，同引擎其余槽同一时刻还在正常应答，并进"固件无响应"会把它们在槽上的组一起丢掉）。
// 0 = 没有按槽的账（固件回了坏状态之类）：复位前照旧按整个固件无响应处理。SchedLock（调用点都持它）。
static VOID
RkgSchedNoteCsgAckTimeout (PRKG_ENGINE Eng, ULONG Slots)
{
  Eng->CsgAckTimeoutMask |= Slots;
}

#ifdef GPUWIN_HOST_KSHIM
// 主机单测用：关掉（或重设）注入的开机后静默期（RKG_TERMACK_ARM_DELAY_MS，起点由 RkgSchedResetTermAckDrop 在设备启动时
// 记）。用例不推进虚拟时钟就能命中注入；重设成"起点在将来"用来单独核静默期本身。生产内核不编入。
VOID
RkgHostTermAckDropArmAt (ULONG64 At100ns)
{
  RkgTermAckDropArmAt = At100ns;
}
#endif

// ---- 崩溃现场定位探针（一次性，定因后删） -------------------------------------------------------------------------
// 开发板 x-t501-s2-susp：115.852～115.943 s 丢掉 CSG 0 的 SUSPEND 确认（restart-on-klog.txt 第
// 5076～5095 行），116.715 s 的 `sched counts` 里 suspend 0（第 5097 行），117.221563 s 是崩前最后一行驱动日志（第 5100
// 行），33 s 后蓝屏 0x119 0xa000——现场只剩"崩之前没有日志"。这一段挂在设备启动之后拆/挂起上一次实例留下的槽与组的
// 路径上：每处理一个槽写一行 'D'（槽号、组句柄、组状态、该槽 req/ack 的状态域、status_state、hw/iface/faulted、注入值
// 与本设备启动已选中的槽位图），写完叫醒落盘线程一次（GpuLogPersistAsync：只置事件、不拿文件锁、≤ DISPATCH，照
// vdec.c 的 vidJobDump 那一行）。行数有界：每设备启动至多 RKG_MAX_CSG_SLOTS 行槽行 + 一行汇总 + 一行"名额用完"；
// 注入关着（TermAckDrop = 0）时一条都不写，正式包零开销。SchedLock（调用点都持它）。
static VOID
RkgT501SnapSlotLocked (PRKG_ENGINE Eng, ULONG Slot, RKG_GROUP *G, PCSTR What)
{
  PGPU_DEVICE              Dev;
  volatile CSF_CSG_INPUT  *In = NULL;
  volatile CSF_CSG_OUTPUT *Out = NULL;
  ULONG                    Req = 0, Ack = 0, Status = 0;

  if (Eng == NULL || Eng->Dev == NULL || Eng->Dev->TermAckDrop == 0) {
    return;                                          // 注入没开：一条都不写
  }
  Dev = Eng->Dev;
  if (!RkgT501SnapHead) {
    RkgT501SnapHead = TRUE;
    GpuLog('D', "X-T501 snap: ack drop injection 0x%08lx, slots picked so far term 0x%02lx susp 0x%02lx start 0x%02lx; at "
           "most %u slot line(s) and one summary per device start, written before each suspend/kill of this device start",
           (ULONG)Dev->TermAckDrop, RkgTermAckDropPick[RKG_TERMACK_K_TERM], RkgTermAckDropPick[RKG_TERMACK_K_SUSP],
           RkgTermAckDropPick[RKG_TERMACK_K_START], RKG_T501_SNAP_MAX);
    (VOID)GpuLogPersistAsync();
  }
  if (RkgT501SnapLines >= RKG_T501_SNAP_MAX) {
    if (RkgT501SnapLines == RKG_T501_SNAP_MAX) {
      RkgT501SnapLines++;
      GpuLog('D', "X-T501 snap: %u slot line(s) written this device start, the rest are not logged", RKG_T501_SNAP_MAX);
      (VOID)GpuLogPersistAsync();
    }
    return;
  }
  RkgT501SnapLines++;
  if (Slot < RTL_NUMBER_OF(Eng->Slots)) {
    In = Eng->Slots[Slot].In;
    Out = Eng->Slots[Slot].Out;
    KeMemoryBarrier();
    Req = (In != NULL) ? In->Req : 0u;
    Ack = (Out != NULL) ? Out->Ack : 0u;
    Status = (Out != NULL) ? Out->StatusState : 0u;
  }
  GpuLog('D', "X-T501 snap %s slot %u group %u state %lu req %08x ack %08x state req=%s ack=%s status_state %08x hw on %u "
         "iface ready %u faulted %u picked term 0x%02lx susp 0x%02lx start 0x%02lx",
         What, Slot, (G != NULL) ? G->Handle : 0u, (G != NULL) ? (ULONG)G->State : 0xFFFFFFFFu, Req, Ack,
         RkgErCsgStateName(Req & CSF_CSG_STATE_MASK), RkgErCsgStateName(Ack & CSF_CSG_STATE_MASK), Status,
         Dev->HwOn ? 1u : 0u, Dev->Fw.IfaceReady ? 1u : 0u, (Eng->Faulted != 0) ? 1u : 0u,
         RkgTermAckDropPick[RKG_TERMACK_K_TERM], RkgTermAckDropPick[RKG_TERMACK_K_SUSP],
         RkgTermAckDropPick[RKG_TERMACK_K_START]);
  (VOID)GpuLogPersistAsync();                         // 崩之前就已落盘（不等文件，见 log.c 的 GpuLogPersistAsync）
}

#ifdef GPUWIN_HOST_KSHIM
// 主机单测用：探针的行数预算按"设备启动"重来（用例之间不带上上一例写的行数。板上由 RkgSchedResetTermAckDrop 在
// StartDevice 时清）。生产内核不编入。
VOID
RkgHostT501SnapReset (VOID)
{
  RkgT501SnapLines = 0;
  RkgT501SnapHead = FALSE;
}
#endif

// csgs_upd_ctx_apply_locked。返回 STATUS_SUCCESS，或有槽等确认超时时 STATUS_IO_TIMEOUT（槽在 C->TimedoutMask）。
// 全部槽共用一个截止时刻（发出时刻 + C->TimeoutMs）。
static NTSTATUS
RkgCsgUpdApplyLocked (PRKG_ENGINE Eng, RKG_CSG_UPD_CTX *C)
{
  ULONG64 Deadline;
  ULONG   s;

  if (C->UpdateMask == 0) {
    return STATUS_SUCCESS;
  }
  RkgCsgUpdRingLocked(Eng, C);
  Deadline = GpuNow100ns() + (ULONG64)C->TimeoutMs * 10000u;
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    ULONG   Acked = 0;
    BOOLEAN Timeout;

    if ((C->UpdateMask & (1u << s)) == 0) {
      continue;
    }
    Timeout = !NT_SUCCESS(RkgCsgWaitAcks(Eng, s, C->Req[s].Mask, Deadline, &Acked));
    if (!Timeout && (C->Req[s].Mask & CSF_CSG_STATE_MASK) != 0) {
      ULONG State = C->Req[s].Value & CSF_CSG_STATE_MASK;
      ULONG Kind = (State == CSF_CSG_STATE_TERMINATE) ? RKG_TERMACK_K_TERM
                                                     : ((State == CSF_CSG_STATE_SUSPEND) ? RKG_TERMACK_K_SUSP : RKG_TERMACK_K_START);

      // 测试注入（Parameters\TermAckDrop）：固件确认了也按"没到"算——调用者看到的就是一次真超时，注入行由 Hit 写
      if (RkgTermAckDropHit(Eng->Dev, s, Kind, 0, TRUE)) {
        KeMemoryBarrier();
        Timeout = TRUE;
        Acked = 0;                                     // 状态域不按这个确认同步
      }
    }
    if (Timeout) {
      C->TimedoutMask |= 1u << s;
    }
    if ((Acked & CSF_CSG_STATE_MASK) != 0) {
      C->AckedState |= 1u << s;
      RkgCsgSyncStateLocked(Eng, s);
    }
    if ((Acked & CSF_CSG_STATUS_UPDATE) != 0) {
      RkgCsgSyncQueuesStateLocked(Eng, s);
    }
  }
  return (C->TimedoutMask != 0) ? STATUS_IO_TIMEOUT : STATUS_SUCCESS;
}

// ---- 组对象 ---------------------------------------------------------------------------------------------------------

_Use_decl_annotations_
VOID
RkgGroupGet (RKG_GROUP *Group)
{
  InterlockedIncrement(&Group->Ref);
}

// 归零 → 挂释放链并叫醒调度线程（group_release → release_work）；内核 BO 在 RkgGroupReleaseDrain 里不持锁释放。≤ DISPATCH。
_Use_decl_annotations_
VOID
RkgGroupPut (RKG_GROUP *Group)
{
  PRKG_ENGINE Eng;
  KIRQL       Irql;

  if (Group == NULL || InterlockedDecrement(&Group->Ref) != 0) {
    return;
  }
  Eng = Group->Eng;
  KeAcquireSpinLock(&Eng->EvtLock, &Irql);
  InsertTailList(&Eng->GroupRelease, &Group->ReleaseLink);
  KeReleaseSpinLock(&Eng->EvtLock, Irql);
  RkgEngineWake(Eng, RKG_WAKE_RELEASE);
}

// group_release_work + group_free_queue：队列的环与接口页、挂起缓冲、syncobjs，最后放 VM。不持锁、PASSIVE。
static VOID
RkgGroupFree (RKG_GROUP *G)
{
  PRKG_ENGINE Eng = G->Eng;
  ULONG       i;

  for (i = 0; i < G->QueueCount; i++) {
    RKG_QUEUE *Q = G->Queues[i];

    if (Q == NULL) {
      continue;
    }
    if (!IsListEmpty(&Q->Pending) || !IsListEmpty(&Q->InFlight)) {
      GpuLog('W', "sched: group %u queue %u released with jobs left (leaked)", G->Handle, i);
    }
    RkgKboDestroy(Q->Ring);
    RkgKboDestroy(Q->Iface);
  }
  RkgKboFreeChain(G->ZombieBo);                      // 在槽拆除的队列的环与接口页（终止已让固件放手，这里作最后的处理）
  if (G->HeldCount != 0) {                           // 终止后处理已放过（RkgGroupTermPostLocked），这里作最后的处理
    RkgGroupHeldDropLocked(Eng, G, 'W', "group released");
  }
  RkgGroupPfNextDropLocked(G, "group released");     // 同上，作为最后的处理
  RkgKboDestroy(G->SuspendBuf);
  RkgKboDestroy(G->ProtmSuspendBuf);
  RkgKboDestroy(G->Syncobjs);
  if (G->Vm != NULL) {
    RkgVmPut(G->Vm);
  }
  InterlockedDecrement(&Eng->Groups);
  ExFreePoolWithTag(RKG_GX(G), RKG_POOL_TAG);
}

_Use_decl_annotations_
VOID
RkgGroupReleaseDrain (PRKG_ENGINE Eng)
{
  for (;;) {
    PLIST_ENTRY E = NULL;
    KIRQL       Irql;

    KeAcquireSpinLock(&Eng->EvtLock, &Irql);
    if (!IsListEmpty(&Eng->GroupRelease)) {
      E = RemoveHeadList(&Eng->GroupRelease);
    }
    KeReleaseSpinLock(&Eng->EvtLock, Irql);
    if (E == NULL) {
      break;
    }
    RkgGroupFree(CONTAINING_RECORD(E, RKG_GROUP, ReleaseLink));
  }
}

// group_can_run（CREATED 在静态方案里只存在于 START 之前，不能跑）。SchedLock。
_Use_decl_annotations_
BOOLEAN
RkgGroupCanRun (RKG_GROUP *G)
{
  return (BOOLEAN)(G->State == RKG_GROUP_ACTIVE && !G->Destroyed && !G->Timedout && !G->Fatal && G->FatalQueues == 0);
}

// ---- 挂起请求记录（规则见 suspack.h） -------------------------------------------------------------------------------

// 组所在槽的记录；组不在槽时 NULL。SchedLock。
static RKG_CSG_SUSP *
RkgGroupSusp (RKG_GROUP *G)
{
  PRKG_ENGINE Eng = G->Eng;

  if (G->Slot < 0 || (ULONG)G->Slot >= Eng->CsgSlotCount || Eng->Slots[G->Slot].Group != G) {
    return NULL;
  }
  return &Eng->Slots[G->Slot].Susp;
}

_Use_decl_annotations_
BOOLEAN
RkgGroupSuspRequested (RKG_GROUP *G)
{
  RKG_CSG_SUSP *S = RkgGroupSusp(G);

  return (BOOLEAN)(S != NULL && S->Origin != 0);
}

// ---- 挂起在途期间的 CS_FAULT（规则见 suspack.h 的"挂起在途期间的 CS 故障"） ----
// 每个 CSG 槽一份，按发出时刻认请求：只有记下时那一笔请求（RKG_CSG_SUSP.SentAt 相同）读得到，换了一笔就读作 0。写 SUSPEND 时
// （RkgCsgSuspendRequestLocked）、清记录时（RkgCsgSuspClearLocked）与挂起请求判定结束时（RkgCsgSuspendStepLocked）清零。
// 模块级的一张表：驱动只管一块 GPU（同 hwq.c 的暂扣表）。SchedLock。
typedef struct _RKG_SUSP_FAULT_REC {
  ULONG64         SentAt;        // 记下故障时那一笔挂起请求的发出时刻（GpuNow100ns）；0 = 空
  ULONG           Cs;            // 挂起在途期间出现 CS_FAULT 的 CS（位 = 1 << CS 号）
} RKG_SUSP_FAULT_REC;
static RKG_SUSP_FAULT_REC RkgSuspFaultTab[RKG_MAX_CSG_SLOTS];

static VOID
RkgSuspFaultClear (ULONG Slot)
{
  if (Slot < RKG_MAX_CSG_SLOTS) {
    RtlZeroMemory(&RkgSuspFaultTab[Slot], sizeof(RkgSuspFaultTab[Slot]));
  }
}

// 槽 Slot 上发出时刻为 SentAt 的那一笔请求在途期间记下的 CS_FAULT 位图；没有记过、或记的是别的一笔时为 0。
static ULONG
RkgSuspFaultCsOf (ULONG Slot, ULONG64 SentAt)
{
  if (Slot >= RKG_MAX_CSG_SLOTS || SentAt == 0 || RkgSuspFaultTab[Slot].SentAt != SentAt) {
    return 0;
  }
  return RkgSuspFaultTab[Slot].Cs;
}

// CS_FAULT 处理（RkgCsProcessIrqLocked）调：槽上的挂起请求在途时把 CS Cs 记进这一笔的位图，不在途时不记。
static VOID
RkgSuspFaultNoteLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG Cs)
{
  const RKG_CSG_SUSP *S;
  RKG_SUSP_FAULT_REC *R;

  RkgLockAssertHeld(&Eng->SchedLock);
  if (Slot >= RKG_MAX_CSG_SLOTS) {
    return;
  }
  S = &Eng->Slots[Slot].Susp;
  if (RkgSuspInFlight(S->Origin, S->SentAt) == 0u) {
    return;
  }
  R = &RkgSuspFaultTab[Slot];
  if (R->SentAt != S->SentAt) {                      // 上一笔留下的（或空）：换成这一笔
    R->SentAt = S->SentAt;
    R->Cs = 0;
  }
  R->Cs = RkgSuspFaultNote(S->Origin, S->SentAt, R->Cs, Cs);
}

// 挂起请求因"挂起在途期间有 CS_FAULT"按致命错误收尾时的原因行（随后是解绑、杀组与 group %u killed … cause suspended with a
// pending CS fault 一行）。FaultCs 是这一笔请求记下的 CS 位图，Where 写这些故障是在哪一步看到的。带探测位时写
// "fault during probe suspend"：板上一眼认出作业超时的抢占探测没有判通过、组按挂起带故障收掉（不是挂起超时）。
static VOID
RkgCsgSuspFaultLogLocked (ULONG Slot, RKG_GROUP *G, const RKG_ER_SUSPEND_INPUT *SIn, ULONG Origin, ULONG FaultCs, ULONG64 Us,
                          PCSTR Where)
{
  GpuLog('W', "sched: CSG %u suspend ended (group %u, origin %02lx, 0x%08x acked %08x state %u, %llu us) with a fault during "
         "%s: CS_FAULT on CS mask %02lx while the SUSPEND was in flight (%s; the exceptions are in the CS_FAULT lines): fatal "
         "finish this CSG only, the group is killed as suspended with a pending CS fault", Slot,
         G->Handle, Origin, SIn->Status, SIn->Acked, SIn->State, Us,
         ((Origin & RKG_SUSP_PROBE) != 0) ? "probe suspend (the job timeout probe does not pass)" : "suspend", FaultCs, Where);
}

// 清一个槽的记录。中途抢占在等这个组离槽时，少等一个（RKG_ENGINE.PreemptSuspWaits）。SchedLock。
static VOID
RkgCsgSuspClearLocked (PRKG_ENGINE Eng, ULONG Slot)
{
  RKG_CSG_SUSP *S = &Eng->Slots[Slot].Susp;

  if (RkgSuspClearWaitDelta(S->Origin) != 0) {       // 与 RkgCsgSuspendRequestLocked 的加一成对（suspack.h）
    InterlockedDecrement(&Eng->PreemptSuspWaits);
  }
  RtlZeroMemory(S, sizeof(*S));
  RkgSuspFaultClear(Slot);                           // 这一笔请求在途期间记下的 CS_FAULT 随记录一起清
}

// ---- 挂起在途时不回复的 TILER_OOM 之后的去向（诊断，只写日志；状态与事件见 suspack.h 的 RkgOomDropStep） ----------------

static LONG RkgOomDropLogCount[RKG_OOM_DROP_LOG_KINDS];

// 第 Kind 种行这一次写不写：每种前 8 次与此后每 64 次写。回这一种的序号，0 = 不写。
static LONG
RkgOomDropLogNth (uint32_t Kind)
{
  LONG Nth = InterlockedIncrement(&RkgOomDropLogCount[Kind]);

  return (Nth <= 8 || (Nth % 64) == 0) ? Nth : 0;
}

// 按事件推进这条队列的状态，回要写的行（RKG_OOM_DROP_LOG_*）。SchedLock。
static uint32_t
RkgOomDropStepQ (RKG_QUEUE *Q, uint32_t Event, ULONG64 Now)
{
  uint32_t S = (uint32_t)Q->OomDropState;
  uint64_t SinceBackUs = (Q->OomDropBackAt != 0 && Now > Q->OomDropBackAt) ? (Now - Q->OomDropBackAt) / 10u : 0u;
  uint32_t Log = RkgOomDropStep(&S, Event, SinceBackUs);

  Q->OomDropState = S;
  return Log;
}

static PCSTR
RkgOomDropWhere (const RKG_QUEUE *Q)
{
  return (Q->OomDropBack < 0) ? "not back on a slot yet" : (Q->OomDropBack == Q->OomDropSlot) ? "the same slot" : "another slot";
}

// 不回复过 TILER_OOM 的队列回槽：在 CS 槽编程改写之前，记下新槽接口页里上一个组留下的值（CS_REQ 的事件位与 HEAP_START/END
// 固件恢复时会读到）、CSG 的 CS 中断请求与确认、门铃请求与确认。只第一次回槽写。SchedLock，硬件可用。
static VOID
RkgOomDropBindLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG Cs, RKG_QUEUE *Q)
{
  volatile CSF_CSG_INPUT  *In = Eng->Slots[Slot].In;
  volatile CSF_CSG_OUTPUT *Out = Eng->Slots[Slot].Out;
  volatile CSF_CS_INPUT   *CsIn = Eng->Slots[Slot].CsIn[Cs];
  volatile CSF_CS_OUTPUT  *CsOut = Eng->Slots[Slot].CsOut[Cs];
  ULONG64                  Now = GpuNow100ns();
  ULONG                    Req, Ack;
  LONG                     Nth;

  if (RkgOomDropStepQ(Q, RKG_OOM_DROP_EV_BIND, Now) != RKG_OOM_DROP_LOG_BACK) {
    return;
  }
  Q->OomDropBack = (LONG)Slot;
  Q->OomDropBackAt = Now;
  if ((Nth = RkgOomDropLogNth(RKG_OOM_DROP_LOG_BACK)) == 0) {
    return;
  }
  KeMemoryBarrier();
  Req = CsIn->Req;
  Ack = CsOut->Ack;
  GpuLog('I', "sched: TILER_OOM of group %u CS %u not replied on CSG %ld %llu us ago: back on CSG %lu (%s); before "
         "programming, this slot's CS req %08x ack %08x (TILER_OOM %u/%u), heap in start %llx end %llx, CSG cs_irq req %08x ack "
         "%08x, doorbell req %08x ack %08x; at the drop the CS had req %08x ack %08x (#%ld)", Eng->Slots[Slot].Group->Handle, Cs,
         Q->OomDropSlot, (Now - Q->OomDropAt) / 10u, Slot, RkgOomDropWhere(Q), Req, Ack, (Req & CSF_CS_TILER_OOM) ? 1u : 0u,
         (Ack & CSF_CS_TILER_OOM) ? 1u : 0u, CsIn->HeapStart, CsIn->HeapEnd, Out->CsIrqReq, In->CsIrqAck, In->DoorbellReq,
         Out->DoorbellAck, Q->OomDropReq, Q->OomDropAck, Nth);
}

// ---- CS / CSG 编程（Locked） ------------------------------------------------------------------------------------------

// cs_slot_prog_locked
static VOID
RkgCsSlotProgLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG Cs)
{
  RKG_QUEUE             *Q = Eng->Slots[Slot].Group->Queues[Cs];
  volatile CSF_CS_INPUT *CsIn = Eng->Slots[Slot].CsIn[Cs];

  if (Q->OomDropState != RKG_OOM_DROP_NONE) {
    RkgOomDropBindLocked(Eng, Slot, Cs, Q);          // 诊断：先读新槽接口页的残留值，再编程
  }

  // 回槽（START / RESUME 都经过这里）。离槽期间有未完成作业的队列按保存的剩余时间重设截止时间，
  // 离槽的时长不计入作业超时；累计离槽时长与次数留给杀组原因行。没有未完成作业的队列不在离槽时记账，这里无事可做。
  if (Q->SuspSince != 0) {
    ULONG64 Now = GpuNow100ns();

    Q->SuspSlept += Now - Q->SuspSince;
    Q->SuspSince = 0;
    if (!IsListEmpty(&Q->InFlight)) {
      Q->Deadline = RkgJobTimeoutResumeDeadline(Now, Q->SuspRemain);
    }
  }
  RkgRbIn(Q)->Extract = RkgRbOut(Q)->Extract;
  CsIn->RingbufBase = Q->Ring->GpuVa;
  CsIn->RingbufSize = Q->RingSize;
  CsIn->RingbufInput = Q->Iface->GpuVa;
  CsIn->RingbufOutput = Q->Iface->GpuVa + CSF_RINGBUF_OUTPUT_OFFSET;
  CsIn->Config = CSF_CS_CONFIG_PRIORITY(Q->Prio) | CSF_CS_CONFIG_DOORBELL(Q->Doorbell);
  CsIn->AckIrqMask = ~0u;
  CsIn->Req = CsfUpdateReqs(CsIn->Req, CSF_CS_IDLE_SYNC_WAIT | CSF_CS_IDLE_EMPTY | CSF_CS_STATE_START,
                            CSF_CS_IDLE_SYNC_WAIT | CSF_CS_IDLE_EMPTY | CSF_CS_STATE_MASK);
}

// cs_slot_reset_locked：CS 槽置 STOP（不写门铃寄存器），停掉该队列的作业超时（queue_suspend_timeout）。这个 CS 上没有活的队列
// （号已拆掉、废弃或从未占用）时只写 STOP、不做记账：固件在下一次 CSG START 时读各 CS 槽的请求，留着旧的 START 会让它
// 去跑已释放的环 [参考: ref/linux/panthor/panthor_sched.c:1397-1410]。
static VOID
RkgCsSlotResetLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG Cs)
{
  volatile CSF_CS_INPUT *CsIn = Eng->Slots[Slot].CsIn[Cs];
  RKG_GROUP             *G = Eng->Slots[Slot].Group;
  RKG_QUEUE             *Q = (Cs < G->QueueCount) ? G->Queues[Cs] : NULL;

  CsIn->Req = CsfUpdateReqs(CsIn->Req, CSF_CS_STATE_STOP, CSF_CS_STATE_MASK);
  if (Q == NULL || Q->Dead) {
    return;
  }
  // 离槽（调度换出、系统挂起、终止都经过这里）。有未完成作业的队列保存剩余的超时时间并开始记账，回槽时按剩余时间
  // 接着算，离槽的时长不计入；没有未完成作业的队列不用计时（推入时从零起算）。例外（queue_suspend_timeout_locked）：
  // 这个队列阻塞、整组都空闲或阻塞、组还能运行时计时不停——解开等待的只能是外部信号，要给它限时；离槽组由
  // submit.c 的超时检查照样判到期。阻塞与空闲位刚在挂起确认时同步过（RkgCsgSyncStateLocked）。
  if (!IsListEmpty(&Q->InFlight) &&
      RkgJobTimeoutKeepsRunning(RkgGroupCanRun(G) ? 1u : 0u, Cs, G->QueueCount, G->IdleQueues, G->BlockedQueues) != 0u) {
    Q->SuspCount++;
    return;                                          // Deadline 保持：离槽期间仍然到期
  }
  if (!IsListEmpty(&Q->InFlight)) {
    ULONG64 Now = GpuNow100ns();
    ULONG64 Tmo = (ULONG64)Eng->JobTimeoutMs * 10000u;
    ULONG64 Sent = Eng->Slots[Slot].Susp.SentAt;
    ULONG64 AckWait = (Sent != 0 && Now > Sent) ? Now - Sent : 0;   // 这次挂起从发出到确认；终止等其它离槽为 0
    ULONG64 Overdue = (Q->Deadline != 0 && Now > Q->Deadline) ? Now - Q->Deadline : 0;
    ULONG64 Remain = RkgJobTimeoutSuspendRemain(Now, Q->Deadline, Tmo);
    ULONG64 CmdPtr;

    // 挂起请求在途的时长不计入作业超时：加回剩余超时，累计加回量以一份超时为限（jobtimeout.h）。
    Q->SuspRemain = RkgJobTimeoutCreditAckWait(Remain, RkgJobTimeoutAckCredit(AckWait, Overdue, Q->SuspCredited, Tmo), Tmo);
    Q->SuspCredited += Q->SuspRemain - Remain;
    Q->SuspCount++;
    Q->SuspSince = Now;
    // 诊断簿记。固件在确认 SUSPEND 时刷新各 CS 的 status_*（panthor 的 csg_slot_sync_queues_state_locked 在同一
    // 时刻读 status_blocked_reason），这里读指令地址：相邻两次离槽之间它变没变，说明这段在槽时间里命令流有没有前进。
    Q->SuspAckWait += AckWait;
    KeMemoryBarrier();
    CmdPtr = Eng->Slots[Slot].CsOut[Cs]->StatusCmdPtr;
    if (Q->CmdPtrLast != 0) {
      if (CmdPtr != Q->CmdPtrLast) {
        Q->CmdPtrMoves++;
      } else {
        Q->CmdPtrStays++;
      }
    }
    Q->CmdPtrLast = CmdPtr;
  }
  Q->Deadline = 0;
}

// cs_slot_sync_queue_state_locked + csg_slot_sync_queues_state_locked [参考: ref/linux/panthor/panthor_sched.c:1270-1340]：
// 固件刷新各 CS 的 status_* 之后（挂起确认、STATUS_UPDATE 确认）按阻塞原因记组的 IdleQueues 与 BlockedQueues：
// UNBLOCKED 且环已取空（insert == extract）、scoreboard 为 0 → 空闲；SYNC_WAIT 且 scoreboard 为 0 → 阻塞；其余原因
// 不算阻塞（可运行）。同一次刷新另记在执行的 CS（ExecQueues，jobtimeout.h 的 RkgJobTimeoutCsExecuting；CSG 的端点取
// CSG_STATUS_EP_CURRENT）与刷新时刻（StatusSyncAt），供硬件调度下作业超时到期时判要不要发抢占探测。作业超时只读这些位，
// 不再自己向固件发请求。Locked。
static VOID
RkgCsgSyncQueuesStateLocked (PRKG_ENGINE Eng, ULONG Slot)
{
  RKG_GROUP *G = Eng->Slots[Slot].Group;
  ULONG      EpCur;
  ULONG      i;

  if (G == NULL) {
    return;
  }
  G->IdleQueues = 0;
  G->BlockedQueues = 0;
  G->ExecQueues = 0;
  G->StatusUpdateSentAt = 0;
  G->StatusSyncAt = GpuNow100ns();
  KeMemoryBarrier();
  EpCur = Eng->Slots[Slot].Out->StatusEndpointCurrent;
  for (i = 0; i < G->QueueCount && i < RKG_MAX_CS_PER_CSG; i++) {
    volatile CSF_CS_OUTPUT *Cs = Eng->Slots[Slot].CsOut[i];
    RKG_QUEUE              *Q = G->Queues[i];
    ULONG                   Reason;

    if (Q == NULL || Cs == NULL) {
      continue;
    }
    Reason = Cs->StatusBlockedReason & CSF_CS_BLOCKED_REASON_MASK;
    if (RkgJobTimeoutCsExecuting(Reason, Cs->StatusScoreboards, EpCur) != 0u) {
      G->ExecQueues |= 1u << i;
    }
    if (Reason == RKG_JT_BLOCKED_UNBLOCKED) {
      if (Q->Iface != NULL && RkgRbIn(Q)->Insert == RkgRbOut(Q)->Extract && Cs->StatusScoreboards == 0) {
        G->IdleQueues |= 1u << i;
      }
    } else if (Reason == RKG_JT_BLOCKED_SYNC_WAIT) {
      if (Cs->StatusScoreboards == 0) {
        G->BlockedQueues |= 1u << i;                 // 没有挂起的延后操作时才算阻塞
      }
    }
  }
}

// 作业超时的抢占探测确认了（suspack.h 的 RKG_SUSP_PROBE；只由 RkgCsgSuspendStepLocked 在挂起确认、解绑之后调）：组能被
// 抢占、没有挂死。离槽记账已由 RkgCsSlotResetLocked 做完（离槽次数、指令地址变没变照常记），这里按 jobtimeout.h 的
// RkgJobTimeoutProbePassed 给每条有未完成作业的队列一份整份超时：回槽时从它算截止时间，计时没停的队列从现在算。
// LastProgress 不动（不是这个队列的进展）。组还有未完成作业，绑槽步骤随即 RESUME（RkgGroupFrozen）。前 8 次与之后每 64 次
// 写一行。SchedLock。
static LONG RkgJtProbePassCount;

static VOID
RkgGroupJtProbePassedLocked (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Slot, ULONG64 AckUs)
{
  ULONG64 Now = GpuNow100ns();
  ULONG64 Tmo = (ULONG64)Eng->JobTimeoutMs * 10000u;
  ULONG   Renewed = 0;
  ULONG   q;
  LONG    Nth;

  for (q = 0; q < G->QueueCount && q < RKG_MAX_CS_PER_CSG; q++) {
    RKG_QUEUE *Q = G->Queues[q];
    uint64_t   Remain = Q->SuspRemain;
    uint64_t   Deadline = Q->Deadline;

    if (Q->Dead || IsListEmpty(&Q->InFlight)) {
      continue;
    }
    (VOID)RkgJobTimeoutProbePassed(Q->SuspSince, Now, Tmo, &Remain, &Deadline);
    Q->SuspRemain = Remain;
    Q->Deadline = Deadline;
    Q->JtProbes++;
    Renewed |= 1u << q;
  }
  Nth = InterlockedIncrement(&RkgJtProbePassCount);
  if (Nth <= 8 || (Nth % 64) == 0) {
    GpuLog('I', "sched: job timeout probe passed: group %u left CSG %lu %llu us after the SUSPEND, it can be preempted and is "
           "not hung; queues %02lx keep their work and get a new %lu ms timeout from the resume, the group goes back on a "
           "slot (pass #%ld)", G->Handle, Slot, AckUs, Renewed, Eng->JobTimeoutMs, Nth);
  }
}

// csg_slot_sync_state_locked：按 ack 的状态域更新组状态；离开 ACTIVE 时复位各 CS 槽。不认识的状态（固件状态损坏）只排
// 复位、组状态不变（panthor 记 UNKNOWN 后同样只排复位 [参考: ref/linux/panthor/panthor_sched.c:1375-1410]）。
static VOID
RkgCsgSyncStateLocked (PRKG_ENGINE Eng, ULONG Slot)
{
  RKG_GROUP *G = Eng->Slots[Slot].Group;
  ULONG      CsgState;
  ULONG      New;
  ULONG      i;

  if (G == NULL) {
    return;
  }
  KeMemoryBarrier();
  CsgState = Eng->Slots[Slot].Out->Ack & CSF_CSG_STATE_MASK;
  switch (CsgState) {
  case CSF_CSG_STATE_START:
  case CSF_CSG_STATE_RESUME:
    New = RKG_GROUP_ACTIVE;
    break;
  case CSF_CSG_STATE_TERMINATE:
    New = RKG_GROUP_TERMINATED;
    break;
  case CSF_CSG_STATE_SUSPEND:                        // 空闲换出的 SUSPEND ack（固件不会自发 SUSPEND，只在本驱动请求后到达）
    New = RKG_GROUP_SUSPENDED;
    break;
  default:                                           // 其余是坏值（固件状态损坏）：与 panthor 的 UNKNOWN 同义，只排复位，
    GpuLog('E', "sched: invalid state %u on CSG %u", CsgState, Slot);   // 组状态不动，复位收它
    // 坏状态不是"没应答"：不按槽记账，复位②③ 按整个固件无响应处理（没有可信的台账就不发 TERMINATE）。
    RkgResetRequest(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
    return;
  }
  if (G->State == New) {
    return;
  }
  if (New == RKG_GROUP_SUSPENDED) {
    RkgCsgSyncQueuesStateLocked(Eng, Slot);          // 挂起确认时固件刷新了各 CS 的 status_*（panthor 同一时刻同步）
  }
  if (G->State == RKG_GROUP_ACTIVE) {
    for (i = 0; i < Eng->CsSlotCount; i++) {           // 全部 CS 槽，含已拆掉的号（panthor 同法）
      RkgCsSlotResetLocked(Eng, Slot, i);
    }
  }
  G->State = New;
}

// csg_slot_prog_locked：各 CS 槽、allow 三个 mask、endpoint_req（最大核数 + FW 优先级）、config = AS 号、挂起缓冲、
// ack_irq_mask、翻 CSG doorbell_req 的队列位
static VOID
RkgCsgSlotProgLocked (PRKG_ENGINE Eng, ULONG Slot)
{
  RKG_GROUP                *G = Eng->Slots[Slot].Group;
  volatile CSF_CSG_INPUT   *In = Eng->Slots[Slot].In;
  volatile CSF_CSG_OUTPUT  *Out = Eng->Slots[Slot].Out;
  ULONG                     QueueMask = 0;
  ULONG64                   Ep;
  ULONG                     i;

  for (i = 0; i < Eng->CsSlotCount; i++) {
    if (i < G->QueueCount && G->Queues[i] != NULL && !G->Queues[i]->Dead) {
      RkgCsSlotProgLocked(Eng, Slot, i);
      QueueMask |= 1u << i;
    } else {
      Eng->Slots[Slot].CsIn[i]->Req = CsfUpdateReqs(Eng->Slots[Slot].CsIn[i]->Req, CSF_CS_STATE_STOP, CSF_CS_STATE_MASK);
    }
  }
  In->AllowCompute = G->ComputeMask;
  In->AllowFragment = G->FragmentMask;
  In->AllowOther = (ULONG)G->TilerMask;
  Ep = CSF_CSG_EP_REQ_COMPUTE(G->MaxCompute) | CSF_CSG_EP_REQ_FRAGMENT(G->MaxFragment) |
       CSF_CSG_EP_REQ_TILER(G->MaxTiler) | CSF_CSG_EP_REQ_PRIORITY(G->FwPrio);
  if (Eng->Dev->Fw.Glb.Version >= CSF_IFACE_VERSION_64BIT_EP_REQ) {
    In->EndpointReq2 = Ep;
  } else {
    In->EndpointReq = (ULONG)Ep;
  }
  In->Config = (ULONG)G->Vm->AsId;                   // panthor_vm_as()：RkgVmActive 成功后 ActiveCnt > 0，AsId 不变
  In->SuspendBuf = (G->SuspendBuf != NULL) ? G->SuspendBuf->GpuVa : 0;
  In->ProtmSuspendBuf = (G->ProtmSuspendBuf != NULL) ? G->ProtmSuspendBuf->GpuVa : 0;
  In->AckIrqMask = ~0u;
  KeMemoryBarrier();
  In->DoorbellReq = CsfToggleReqs(In->DoorbellReq, Out->DoorbellAck, QueueMask);
}

// tick_ctx_apply "Start new groups" + csgs_upd_ctx_apply_locked（单槽）：全量 prog → req StateReq | 翻 ENDPOINT_CONFIG → 写门铃寄存器 →
// 等 ack 100 ms。StateReq = CSF_CSG_STATE_START（新组）/ CSF_CSG_STATE_RESUME（挂起过的组重进槽，panthor :2378-2382 同法）。
// 超时 → 复位、EIO。
static NTSTATUS
RkgCsgStartLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG StateReq)
{
  RKG_GROUP               *G = Eng->Slots[Slot].Group;
  volatile CSF_CSG_OUTPUT *Out = Eng->Slots[Slot].Out;
  RKG_CSG_UPD_CTX          C;
  NTSTATUS                 St;

  RkgCsgSlotProgLocked(Eng, Slot);
  KeMemoryBarrier();
  RkgCsgUpdInit(&C);
  RkgCsgUpdQueue(&C, Slot, StateReq, CSF_CSG_STATE_MASK);
  RkgCsgUpdQueue(&C, Slot, Out->Ack ^ CSF_CSG_ENDPOINT_CONFIG, CSF_CSG_ENDPOINT_CONFIG);
  St = RkgCsgUpdApplyLocked(Eng, &C);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "sched: CSG %u %s request timed out (state acked %u)", Slot,
           (StateReq == CSF_CSG_STATE_RESUME) ? "resume" : "start", (C.AckedState >> Slot) & 1u);
    RkgSchedNoteCsgAckTimeout(Eng, 1u << Slot);       // 这个槽没应答：复位前只跳过它
    RkgResetRequest(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  if (G->State != RKG_GROUP_ACTIVE) {
    GpuLog('E', "sched: CSG %u did not %s (state ack %u)", Slot, (StateReq == CSF_CSG_STATE_RESUME) ? "resume" : "start",
           Out->Ack & CSF_CSG_STATE_MASK);
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  return STATUS_SUCCESS;
}

// CSG_STATUS_UPDATE 的异步收发（panthor 在 tick 里发、在确认时同步队列状态 [参考: ref/linux/panthor/panthor_sched.c:2147-2149,
// 1990-1993]）：Want 时发出、不等确认；之后每轮看确认，确认了就同步阻塞与空闲位（RkgCsgSyncQueuesStateLocked）；
// 超过 RKG_CSG_ACK_TIMEOUT_MS 仍未确认就判引擎无响应并返回 STATUS_IO_TIMEOUT，调用者本轮不再向其余槽发请求。
// 槽上有挂起在等确认时不发（固件在状态转换完成前不确认同一个 req 字里的其它请求）。判定在 jobtimeout.h 的
// RkgJobTimeoutStatusStep。要发的槽只记进 *SendMask，调用者对全部槽判完之后调一次 RkgCsgStatusUpdateRingLocked，
// 经 CSG 批量请求一次写完、一次写门铃寄存器（panthor 在 tick 里对全部槽登记后一次发出
// [参考: ref/linux/panthor/panthor_sched.c:2146-2154]）。Locked，硬件可用。
_Use_decl_annotations_
NTSTATUS
RkgCsgStatusUpdateAsyncLocked (PRKG_ENGINE Eng, ULONG Slot, BOOLEAN Want, PULONG SendMask)
{
  RKG_GROUP               *G = Eng->Slots[Slot].Group;
  volatile CSF_CSG_INPUT  *In = Eng->Slots[Slot].In;
  volatile CSF_CSG_OUTPUT *Out = Eng->Slots[Slot].Out;
  ULONG64                  Now = GpuNow100ns();
  uint32_t                 Step;
  RkgLockAssertHeld(&Eng->SchedLock);

  if (G == NULL) {
    return STATUS_SUCCESS;
  }
  KeMemoryBarrier();
  Step = RkgJobTimeoutStatusStep(G->StatusUpdateSentAt, (((In->Req ^ Out->Ack) & CSF_CSG_STATUS_UPDATE) == 0) ? 1u : 0u, Now,
                                 (ULONG64)RKG_CSG_ACK_TIMEOUT_MS * 10000u, Want ? 1u : 0u,
                                 RkgSuspInFlight(Eng->Slots[Slot].Susp.Origin, Eng->Slots[Slot].Susp.SentAt));
  switch (Step) {
  case RKG_JT_SU_SEND:
    G->StatusUpdateSentAt = Now;
    *SendMask |= 1u << Slot;
    break;
  case RKG_JT_SU_ACKED:
    RkgCsgSyncQueuesStateLocked(Eng, Slot);          // 同时清 StatusUpdateSentAt
    break;
  case RKG_JT_SU_FAILED:
    GpuLog('E', "sched: CSG %u (group %u) status update not acked within %u ms (field Ack, sent at %llu): engine faulted, "
           "no more status requests this round", Slot, G->Handle, RKG_CSG_ACK_TIMEOUT_MS, G->StatusUpdateSentAt);
    G->StatusUpdateSentAt = 0;
    RkgSchedNoteCsgAckTimeout(Eng, 1u << Slot);       // 这个槽没应答：复位前只跳过它
    RkgResetRequest(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
    return STATUS_IO_TIMEOUT;
  default:
    break;
  }
  return STATUS_SUCCESS;
}

// 把 RkgCsgStatusUpdateAsyncLocked 记下的槽经 CSG 批量请求一次发出。判定之后同一轮里被终止或换了组的槽（组不在、
// 不是 ACTIVE、发出时刻已清）不再发。Locked，硬件可用。
_Use_decl_annotations_
VOID
RkgCsgStatusUpdateRingLocked (PRKG_ENGINE Eng, ULONG SendMask)
{
  RKG_CSG_UPD_CTX C;
  ULONG           s;
  RkgLockAssertHeld(&Eng->SchedLock);

  if (SendMask == 0) {
    return;
  }
  RkgCsgUpdInit(&C);
  KeMemoryBarrier();
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if ((SendMask & (1u << s)) == 0 || G == NULL || G->State != RKG_GROUP_ACTIVE || G->StatusUpdateSentAt == 0) {
      continue;
    }
    RkgCsgUpdQueue(&C, s, Eng->Slots[s].Out->Ack ^ CSF_CSG_STATUS_UPDATE, CSF_CSG_STATUS_UPDATE);
  }
  RkgCsgUpdRingLocked(Eng, &C);
}

// ---- 绑槽 / 解绑（Locked） ------------------------------------------------------------------------------------------

// 调度日志用的组工作快照：任何队列有待发或未完成作业都算有工作。SchedLock。
static BOOLEAN
RkgGroupHasWorkLocked (RKG_GROUP *G)
{
  ULONG q;

  for (q = 0; q < G->QueueCount; q++) {
    if (!IsListEmpty(&G->Queues[q]->Pending) || !IsListEmpty(&G->Queues[q]->InFlight)) {
      return TRUE;
    }
  }
  return FALSE;
}

// group_bind_locked：VM 激活（AS 用完 → EBUSY）→ 槽持一个组引用 → 全部队列用门铃"槽号 + 1"
static NTSTATUS
RkgGroupBindLocked (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Slot)
{
  NTSTATUS St;
  ULONG    i;

  St = RkgVmActive(G->Vm);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  RkgGroupGet(G);
  G->Slot = (LONG)Slot;
  for (i = 0; i < G->QueueCount; i++) {
    G->Queues[i]->Doorbell = Slot + 1;
  }
  Eng->Slots[Slot].Group = G;
  InterlockedIncrement(&Eng->CsgSlotsUsed);
  return STATUS_SUCCESS;
}

// group_unbind_locked：VM 空闲（进 LRU）、槽空出、tiler OOM 记录作废、放槽持有的引用
static VOID
RkgGroupUnbindLocked (RKG_GROUP *G)
{
  PRKG_ENGINE Eng = G->Eng;
  ULONG       i;

  RkgVmIdle(G->Vm);
  for (i = 0; i < G->QueueCount; i++) {
    G->Queues[i]->Doorbell = 0;
  }
  // 挂起请求记录只对"在槽"有意义：确认、终止或复位收掉组时都在这里清。要上报的发起方由调用者在解绑之前取快照。
  RkgCsgSuspClearLocked(Eng, (ULONG)G->Slot);
  Eng->Slots[G->Slot].Group = NULL;
  G->Slot = -1;
  // 公平让出的组（KeepSlot == RKG_JT_KEEP_FAIR_HOLD）：确认离槽后保留这个标记并记下等这一刻，BindWaiting 见它把组先
  // 留在槽外一个时间片（让等待组拿到端点）；组已不是 SUSPENDED 冻结态（终止 / 空 / 被抢占重记原槽）时一律作废。
  // 原槽的"优先取回"只对发起那一刻的那次抢占有效：别的路径离槽（系统挂起、按 VM 换出、终止、复位）一律作废，
  // 否则预留会跨一次应用挂起活着，把后来等槽的组 steer 到带前任残留 TILER_OOM 位的槽（见 suspack.h 记录的卡死形状）。
  // 抢占那条在解绑之后才置（RkgCsgSuspendStepLocked），因此不会被这里擦掉。
  if (G->KeepSlot == RKG_JT_KEEP_FAIR_HOLD) {
    if (G->State == RKG_GROUP_SUSPENDED && RkgGroupFrozen(G) && G->WaitSince == 0) {
      G->WaitSince = GpuNow100ns();
    } else {
      G->KeepSlot = -1;
    }
  } else {
    G->KeepSlot = -1;
  }
  RKG_GX(G)->TilerOom = 0;
  InterlockedDecrement(&Eng->CsgSlotsUsed);
  // 离槽仍有待发或冻结作业时是 READY_STANDBY；完全空闲或已终止时是 IDLE。
  RkgHwqSchedLogGroupState(Eng, G,
                           (G->State != RKG_GROUP_TERMINATED && G->State != RKG_GROUP_DEAD && RkgGroupHasWorkLocked(G))
                               ? RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY
                               : RKG_HWQ_SCHED_LOG_STATE_IDLE);
  RkgGroupPut(G);                                    // 调用者另持引用，这里不会进释放链之后又被用
}

// 终止请求之后（不论 ack 与否）的收尾第一步：收这个槽的残留事件（已完成作业的 SYNC_UPDATE 等）→ 收已完成的作业 →
// 组还是 ACTIVE（TERMINATE 没确认，或没有发）时复位各 CS 槽并置 TERMINATED。HwOk = FALSE 时不访问接口页（固件不在跑），
// 只读 syncobjs 内存收完成。panthor_sched_suspend 在终止之后同样先收事件、再按终止处理
// [参考: ref/linux/panthor/panthor_sched.c:2884-2902]。杀组、整卡终止与受害组终止都经这里。Locked。
static VOID
RkgGroupTermSyncLocked (PRKG_ENGINE Eng, RKG_GROUP *G, BOOLEAN HwOk)
{
  LONG  Slot = G->Slot;
  ULONG q;

  if (Slot >= 0 && HwOk) {
    RkgCsgProcessIrqLocked(Eng, (ULONG)Slot, FALSE);
  }
  for (q = 0; q < G->QueueCount; q++) {
    (VOID)RkgQueueCheckCompletionLocked(Eng, G->Queues[q]);
  }
  if (G->State == RKG_GROUP_ACTIVE) {
    if (Slot >= 0 && HwOk) {
      for (q = 0; q < Eng->CsSlotCount; q++) {
        RkgCsSlotResetLocked(Eng, (ULONG)Slot, q);
      }
    }
    G->State = RKG_GROUP_TERMINATED;
  }
}

// 不在槽的组直接终止（没有固件状态要收）：活状态（ACTIVE / CREATED / SUSPENDED）置 TERMINATED，作业带错完成。
// 已经 TERMINATED / DEAD 的组只再走一遍终止后处理（幂等）。杀组、上下文销毁与虚拟机退出清理共用。Locked。
static VOID
RkgGroupTermOffSlotLocked (RKG_GROUP *G)
{
  if (G->State == RKG_GROUP_ACTIVE || G->State == RKG_GROUP_CREATED || G->State == RKG_GROUP_SUSPENDED) {
    G->State = RKG_GROUP_TERMINATED;
  }
  RkgGroupTermPostLocked(G, FALSE);
}

// 复位时判主因与连带（整卡复位与单引擎复位共用，规则在 engreset_calc.c 的 RkgErResetVerdict）。SchedLock。
static VOID
RkgGroupResetVerdictLocked (RKG_GROUP *G, BOOLEAN CulpritKnown)
{
  uint32_t V = RkgErResetVerdict(G->Timedout ? 1u : 0u, G->Fatal ? 1u : 0u, G->FatalQueues, CulpritKnown ? 1u : 0u);

  if (V != RKG_ER_VERDICT_KEEP) {
    G->Timedout = TRUE;
    G->Innocent = (BOOLEAN)(V == RKG_ER_VERDICT_INNOCENT);
  }
}

// 组的保留项里有没有带"跟着包走"的故障（页错误或杀组，render.h 的 RkgTrackFaultFollows）的项。SchedLock
static BOOLEAN
RkgGroupHeldFault (RKG_GROUP *G)
{
  PLIST_ENTRY E;

  for (E = G->HeldList.Flink; E != &G->HeldList; E = E->Flink) {
    if (RkgTrackFaultFollows(CONTAINING_RECORD(E, RKG_FENCE_TRACK, Link)->Fault)) {
      return TRUE;
    }
  }
  return FALSE;
}

// group_term_post_processing：未完成作业按原因带错完成（fatal → EINVAL、超时 → ETIMEDOUT、其余 → ECANCELED），待发作业
// ECANCELED；GPU 端 syncobj 写成最后的 seqno、status = ~0（解开等它的 CS）
static VOID
RkgGroupTermPostLocked (RKG_GROUP *G, BOOLEAN WaitForTdr)
{
  PRKG_ENGINE Eng = G->Eng;
  PCSTR       Why;
  ULONG       i;

  G->KeepSlot = -1;                                  // 终止之后不再回原槽（下次绑槽按编号最小的空槽）

  for (i = 0; i < G->QueueCount; i++) {
    RKG_QUEUE *Q = G->Queues[i];
    NTSTATUS   Err;

    if (G->FatalQueues & (1u << i)) {
      Err = STATUS_INVALID_PARAMETER;
    } else if (G->Timedout) {
      Err = STATUS_IO_TIMEOUT;
    } else {
      Err = STATUS_CANCELLED;
    }
    RkgQueueFailJobsLocked(Eng, Q, Err);
    if (G->Syncobjs != NULL) {
      volatile UCHAR *S = G->Syncobjs->Cpu + (ULONG64)i * JS_SYNCOBJ_STRIDE;

      *(volatile ULONG *)(S + 8) = ~0u;
      *(volatile ULONG64 *)S = Q->Seqno;
    }
  }
  // 中途抢占保留的项随组作废（作业上面已带错完成；项不在退役表里，fence 不报）。在挂起缓冲里冻着、没等到
  // RESUME 的组记 mid_abandon。
  // 例外：组没销毁、保留项里有带页错误或杀组故障的项（页错误被抢占之后才归属到它；杀组记在被中途抢占保留的未完成
  // 作业上）时整表留着。它的原号已随抢占应答移出系统的硬件队列，报原号是 0x119 子类型 1；系统之后仍然换新号重提交
  // 这个上下文被抢占的包，submit.c 的 RkgWddmReclaim 按原序认领，项换上新号进退役表，带故障的那一项到表头时按新号报
  // DMA_PAGE_FAULTED。上下文销毁、整卡复位与引擎停止时再放掉（写一行不上报的原因）。组上记给下一次提交的故障（PfNext）
  // 同理：上下文销毁时放掉，否则留着。软件调度下杀组要报的故障（KillFault）上面没有记到任何作业上（组没有带退役项的
  // 作业）时，改记给下一次提交（RkgGroupKillFaultToNextLocked）。
  if (G->MidHeld) {
    G->MidHeld = FALSE;
    InterlockedIncrement(&Eng->WStat.MidAbandons);
  }
  if (G->Destroyed) {
    RkgGroupPfNextDropLocked(G, "context destroyed or its virtual machine closed");
  }
  RkgGroupKillFaultToNextLocked(G);
  if (RkgPfHeldKeep(G->Destroyed ? 1u : 0u, RkgGroupHeldFault(G) ? 1u : 0u) != 0u) {
    GpuLog('I', "preempt: wddm group %u terminated with %lu held submission(s), one of them carrying a page fault or the "
           "group-kill error: kept for the resubmission, which reports the fault with its new fence", G->Handle, G->HeldCount);
    return;
  }
  Why = WaitForTdr ? "suspend timeout, fences left for TDR" :
        (G->Destroyed ? "context destroyed or its virtual machine closed" : "group terminated");

  RkgGroupHeldDropLocked(Eng, G, 'I', Why);
}

// ---- 固件事件（Locked） ---------------------------------------------------------------------------------------------

// ENGINE_CTL op 5（DEFER_FATAL）的推迟状态。文件级单份（测试钩子，驱动只管一块 GPU）、按引擎指针核对；
// SchedLock 下读写（设定走 RkgSchedDeferFatalArm，同样拿 SchedLock）。判定在 engreset_calc.c 的 RkgErDeferVerdict。
static RKG_ER_DEFER RkgDeferFatal;
static PRKG_ENGINE  RkgDeferFatalEng;

// ENGINE_CTL op 5 的设定入口（engine.c 的 RkgIo_ENGINE_CTL 调，入参范围与引擎状态由它核过；原型在 render.h）。一次性，
// 盖掉旧设定。
_Use_decl_annotations_
NTSTATUS
RkgSchedDeferFatalArm (PRKG_ENGINE Eng, ULONG Ms)
{
  RkgLockAcquire(&Eng->SchedLock);
  RkgDeferFatalEng = Eng;                              // 换引擎（正常只有一块）：旧状态作废
  RtlZeroMemory(&RkgDeferFatal, sizeof(RkgDeferFatal));
  RkgDeferFatal.Armed = 1;
  RkgDeferFatal.ArmMs = Ms;
  RkgLockRelease(&Eng->SchedLock);
  return STATUS_SUCCESS;
}

// CS_FATAL / CS_FAULT 行附带的现场，用来把出错对到环上的作业与命令流里的指令。两类字段的时效不同：
//   * 环的 extract 由固件随命令流前进随时写回，出错时读到的就是这一刻的取出点；panthor 的 CS_FAULT 处理同样在事件里
//     直接读它定位作业 [参考: ref/linux/panthor/panthor_sched.c:1540]。insert 是主机自己的写入点。
//   * CS 输出区的 status_cmd_ptr、status_blocked_reason、status_wait、status_scoreboards 在组挂起与 CSG
//     STATUS_UPDATE 确认时由固件刷新 [参考: ref/linux/panthor/panthor_sched.c:1271]；本驱动在队列半个作业超时没有
//     进展时发的 STATUS_UPDATE（RkgCsgStatusUpdateAsyncLocked）同样会刷新。固件在 CS 出错时是否也刷新，本机参考里
//     查不到，按不刷新处理 [推断]。事件里不另发请求，读到的是最近一次刷新的快照：组自上槽以来没有挂起也没有状态请求时，
//     它不一定是出错那一刻的值。行里写 "status snapshot" 以示区别。
// 两块在 CPU 一侧都不经缓存（CS 输出区在固件共享段，环接口是写合并映射的内核对象，本驱动其余读这两块的地方同样
// 直接读），不需要缓存维护；读之前的内存屏障在 RkgCsProcessIrqLocked 开头。
typedef struct _RKG_CS_EVT_SNAP {
  ULONG64 CmdPtr;
  ULONG   BlockedReason;
  ULONG   Wait;
  ULONG   Scoreboards;
  ULONG64 Extract;                                   // 没有队列或接口时为 0
  ULONG64 Insert;
} RKG_CS_EVT_SNAP;

static VOID
RkgCsEvtSnapRead (volatile CSF_CS_OUTPUT *CsOut, RKG_QUEUE *Q, RKG_CS_EVT_SNAP *S)
{
  S->CmdPtr = CsOut->StatusCmdPtr;
  S->BlockedReason = CsOut->StatusBlockedReason & CSF_CS_BLOCKED_REASON_MASK;
  S->Wait = CsOut->StatusWait;
  S->Scoreboards = CsOut->StatusScoreboards;
  S->Extract = (Q != NULL && Q->Iface != NULL) ? RkgRbOut(Q)->Extract : 0;
  S->Insert = (Q != NULL) ? Q->Insert : 0;
}

// 一条队列的现场行（不是快照）：事件位（req 与 ack 不同的位是固件发出、内核还没有应答的事件）、分块堆的输出字段与
// 内核上一次回复的块地址、内核同步对象的序号（作业末尾的 SYNC_ADD64 写，内核按它判作业完成）。
// 分块堆的输出字段（heap_address、vt_start、vt_end、frag_end）只在处理 TILER_OOM 事件时有意义：panthor 只在
// group_process_tiler_oom 里读它们 [参考: ref/linux/panthor/panthor_sched.c 的 group_process_tiler_oom]，固件在两次事件
// 之间不更新 [推断]。行里读到的是这条队列上一次 TILER_OOM 事件时的值，不是写这一行时分块器的游标；没有发过
// TILER_OOM 时是 0。
// Head 是行首（谁写的、第几次、哪条队列）。调用者持 HwGate 与 SchedLock，硬件可用，Slot 上是 G，Cs 的输出接口页在。
static VOID
RkgCsStateLine (PRKG_ENGINE Eng, ULONG Slot, RKG_GROUP *G, ULONG Cs, PCSTR Head)
{
  volatile CSF_CS_INPUT  *CsIn = Eng->Slots[Slot].CsIn[Cs];
  volatile CSF_CS_OUTPUT *CsOut = Eng->Slots[Slot].CsOut[Cs];
  volatile CSF_U64       *So = (G->Syncobjs != NULL) ? (volatile CSF_U64 *)G->Syncobjs->Cpu : NULL;
  ULONG                   Req = (CsIn != NULL) ? CsIn->Req : 0;
  ULONG                   Ack = CsOut->Ack;

  GpuLog('W', "%s group %u: req %08x ack %08x (pending%s%s%s%s), tiler oom noted by the scheduler %u; heap out (values of "
         "the last TILER_OOM event of this queue, not the tiler cursor now) address %llx vt_start %u vt_end %u frag_end %u, "
         "heap in (the last reply) start %llx end %llx; kernel syncobj seqno %llu status %08x", Head, G->Handle, Req, Ack,
         ((Req ^ Ack) & CSF_CS_TILER_OOM) ? " tiler_oom" : "", ((Req ^ Ack) & CSF_CS_FATAL) ? " fatal" : "",
         ((Req ^ Ack) & CSF_CS_FAULT) ? " fault" : "", ((Req ^ Ack) & CSF_CS_EVT_MASK) ? "" : " none",
         (RKG_GX(G)->TilerOom >> Cs) & 1u, CsOut->HeapAddress, CsOut->HeapVtStart, CsOut->HeapVtEnd, CsOut->HeapFragEnd,
         (CsIn != NULL) ? CsIn->HeapStart : 0, (CsIn != NULL) ? CsIn->HeapEnd : 0,
         (So != NULL) ? So[Cs * 2u] : 0, (So != NULL) ? (ULONG)So[Cs * 2u + 1u] : 0);
}

// 不回复过 TILER_OOM 的队列，回槽之后环前进了（PROGRESS）还是一直不动（POLL 满 RKG_OOM_DROP_STALL_US，写一次 CS 现场）。
// 原型的说明在 render.h。status_* 是最近一次挂起或状态请求时固件刷新的快照（见上面 RKG_CS_EVT_SNAP 的说明）。
_Use_decl_annotations_
VOID
RkgQueueOomDropPollLocked (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Slot, ULONG Cs, BOOLEAN Progressed, ULONG64 Now)
{
  RKG_QUEUE      *Q = (Cs < G->QueueCount) ? G->Queues[Cs] : NULL;
  RKG_CS_EVT_SNAP Snap;
  CHAR            Head[64];
  uint32_t        Log;
  LONG            Nth;
  RkgHwGateAssertHeld(Eng);
  RkgLockAssertHeld(&Eng->SchedLock);

  if (Q == NULL || Q->OomDropState == RKG_OOM_DROP_NONE) {
    return;
  }
  Log = RkgOomDropStepQ(Q, Progressed ? RKG_OOM_DROP_EV_PROGRESS : RKG_OOM_DROP_EV_POLL, Now);
  if (Log == RKG_OOM_DROP_LOG_NONE || (Nth = RkgOomDropLogNth(Log)) == 0) {
    return;
  }
  if (Log == RKG_OOM_DROP_LOG_PROGRESS) {
    GpuLog('I', "sched: TILER_OOM of group %u CS %u not replied on CSG %ld %llu us ago: the ring moved on CSG %lu without it "
           "raised again (back on CSG %ld, %s) (#%ld)", G->Handle, Cs, Q->OomDropSlot, (Now - Q->OomDropAt) / 10u, Slot,
           Q->OomDropBack, RkgOomDropWhere(Q), Nth);
    return;
  }
  KeMemoryBarrier();
  RkgCsEvtSnapRead(Eng->Slots[Slot].CsOut[Cs], Q, &Snap);
  GpuLog('W', "sched: TILER_OOM of group %u CS %u not replied on CSG %ld %llu us ago, back on CSG %ld (%s) %llu us ago: not "
         "raised again and the ring has not moved; now on CSG %lu, CSG cs_irq req %08x ack %08x; status snapshot cmd_ptr %llx "
         "blocked_reason %u status_wait %08x scoreboards %08x; ring extract %llx insert %llx (#%ld)", G->Handle, Cs,
         Q->OomDropSlot, (Now - Q->OomDropAt) / 10u, Q->OomDropBack, RkgOomDropWhere(Q), (Now - Q->OomDropBackAt) / 10u, Slot,
         Eng->Slots[Slot].Out->CsIrqReq, Eng->Slots[Slot].In->CsIrqAck, Snap.CmdPtr, Snap.BlockedReason, Snap.Wait,
         Snap.Scoreboards, Snap.Extract, Snap.Insert, Nth);
  (VOID)RtlStringCbPrintfA(Head, sizeof(Head), "sched: oom drop stuck #%ld cs%lu state:", Nth, Cs);
  RkgCsStateLine(Eng, Slot, G, Cs, Head);
}

// 没有页错误时的对照现场（Parameters\PfSceneSeq）：子队列 Cs 的第 Seqno 个作业写环之前，对组 G 的每条队列写一行
// pfscene ctl #<Nth> cs<k> state，字段与页错误时的 pfscan #<n> cs<k> state 行相同，供两者逐字段比较。
// 写环之前不等于执行之前：环里排在前面的作业可能还没有执行完，行首另写出这条队列的取出点与插入点。
// 无参考。只读接口页与队列的软件簿记。组不在槽上时写一行说明。调用者持 HwGate 与 SchedLock，硬件可用。
_Use_decl_annotations_
VOID
RkgGroupSceneAtPushLocked (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Nth, ULONG Cs, ULONG64 Seqno)
{
  ULONG k;
  RkgHwGateAssertHeld(Eng);
  RkgLockAssertHeld(&Eng->SchedLock);

  if (G->Slot < 0 || (ULONG)G->Slot >= Eng->CsgSlotCount || Eng->Slots[G->Slot].Group != G) {
    GpuLog('W', "pfscene ctl #%lu: group %u is not on a CSG slot before cs%lu seqno %llu is written to the ring", Nth, G->Handle,
           Cs, Seqno);
    return;
  }
  KeMemoryBarrier();                                 // 读固件写的现场之前
  for (k = 0; k < G->QueueCount && k < RKG_MAX_CS_PER_CSG; k++) {
    RKG_QUEUE              *Q = G->Queues[k];
    volatile CSF_CS_OUTPUT *CsOut = Eng->Slots[G->Slot].CsOut[k];
    RKG_CS_EVT_SNAP         Snap;
    CHAR                    Head[160];

    if (Q == NULL || CsOut == NULL) {
      continue;
    }
    RkgCsEvtSnapRead(CsOut, Q, &Snap);
    (VOID)RtlStringCbPrintfA(Head, sizeof(Head), "pfscene ctl #%lu cs%lu state: before cs%lu seqno %llu is written to the ring "
                             "(no fault; extract %llx insert %llx)", Nth, k, Cs, Seqno, Snap.Extract, Snap.Insert);
    RkgCsStateLine(Eng, (ULONG)G->Slot, G, k, Head);
  }
}

// 页错误的现场扫描（Parameters\PfScan）：出错的 VM 在槽上的每个组、每条队列的现场各写一行。vm.c 在停用出错的地址空间
// 之前调：停用之后命令流前端的任何访存都报总线错误，各队列的状态随之改变，不再是出错那一刻的现场。
// 无参考：panthor 的页错误处理不读队列状态。只读接口页与队列的软件簿记，不翻请求位、不改任何状态。
// 判读：req_resource 写明这条队列此刻占着哪类端点（位 0 计算、位 1 片元、位 2 分块、位 3 IDVS
// [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_registers.h]）；出错的访问由
// 着色器核发起时，占着片元或计算端点的队列上覆盖取出点的作业就是出错的作业。
// 调用者持 HwGate 共享且引擎在运行；本函数取 SchedLock（槽表与队列的未完成表由它保护）。PASSIVE。
_Use_decl_annotations_
VOID
RkgGroupPfSceneLog (PRKG_ENGINE Eng, RKG_VM *Vm, ULONG Nth, ULONG As, ULONG64 FaultVa)
{
  ULONG Lines = 0;
  ULONG Slot;
  ULONG Cs;

  RkgLockAcquire(&Eng->SchedLock);
  for (Slot = 0; Slot < Eng->CsgSlotCount && RkgSchedHwOk(Eng); Slot++) {
    RKG_GROUP *G = Eng->Slots[Slot].Group;

    if (G == NULL || G->Vm != Vm) {
      continue;
    }
    KeMemoryBarrier();                               // 读固件写的现场之前
    for (Cs = 0; Cs < G->QueueCount && Cs < RKG_MAX_CS_PER_CSG; Cs++) {
      RKG_QUEUE              *Q = G->Queues[Cs];
      volatile CSF_CS_OUTPUT *CsOut = Eng->Slots[Slot].CsOut[Cs];
      RKG_CS_EVT_SNAP         Snap;
      PLIST_ENTRY             E;
      RKG_JOB                *Cover = NULL;
      ULONG                   InFlight = 0;
      ULONG                   Res;
      CHAR                    Job[128];
      CHAR                    Head[96];

      if (Q == NULL || CsOut == NULL) {
        continue;
      }
      RkgCsEvtSnapRead(CsOut, Q, &Snap);
      Res = CsOut->StatusReqResource;
      (VOID)RtlStringCbPrintfA(Head, sizeof(Head), "pfscan #%lu cs%lu state: vm %u fault va %llx", Nth, Cs, Vm->Id, FaultVa);
      RkgCsStateLine(Eng, Slot, G, Cs, Head);
      Lines++;
      for (E = Q->InFlight.Flink; E != &Q->InFlight; E = E->Flink) {
        RKG_JOB *J = CONTAINING_RECORD(E, RKG_JOB, Link);

        InFlight++;
        if (Cover == NULL && !J->Empty && JsJobCoversExtract(J->RingStart, J->RingEnd, Snap.Extract)) {
          Cover = J;
        }
      }
      if (Cover != NULL) {
        (VOID)RtlStringCbPrintfA(Job, sizeof(Job), "job at extract: seqno %llu fence %u ring [%llx, %llx) stream %llx+%u",
                                 Cover->Seqno, Cover->SubmissionFenceId, Cover->RingStart, Cover->RingEnd, Cover->StreamAddr,
                                 Cover->StreamSize);
      } else {
        (VOID)RtlStringCbPrintfA(Job, sizeof(Job), "no in-flight job covers extract");
      }
      GpuLog('W', "pfscan #%lu cs%lu: vm %u AS%lu fault va %llx group %u CSG %lu: extract %llx insert %llx cmd_ptr %llx "
             "req_resource %08x (%s%s%s%s%s) blocked_reason %u status_wait %08x wait_sync_ptr %llx wait_sync_value %llx "
             "scoreboards %08x; %lu job(s) in flight, last seqno %llu; %s", Nth, Cs, Vm->Id, As, FaultVa, G->Handle, Slot,
             Snap.Extract, Snap.Insert, Snap.CmdPtr, Res, (Res & 1u) ? "compute " : "", (Res & 2u) ? "fragment " : "",
             (Res & 4u) ? "tiler " : "", (Res & 8u) ? "idvs " : "", ((Res & 0xFu) == 0) ? "none" : "endpoint(s)",
             Snap.BlockedReason, Snap.Wait, CsOut->StatusWaitSyncPtr,
             (ULONG64)CsOut->StatusWaitSyncValue | ((ULONG64)CsOut->StatusWaitSyncValueHi << 32), Snap.Scoreboards, InFlight,
             Q->Seqno, Job);
      Lines++;
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  if (Lines == 0) {
    GpuLog('W', "pfscan #%lu cs: vm %u AS%lu fault va %llx: no group of this vm is on a CSG slot (or the firmware interface "
           "is not usable)", Nth, Vm->Id, As, FaultVa);
  }
}

// cs_slot_process_irq_locked + fatal/fault/tiler_oom 三个事件处理。返回 TRUE = 要给这个 CS 翻 doorbell_req。
// AllowDefer = TRUE 只在调度线程的事件轮（RkgSchedProcessEventsLocked）：测试钩子只推迟调度线程读到的
// 下一个 CS 致命错误；杀组 / 挂起收尾 / 受害组终止这些路径传 FALSE，照原路径立即处理。
static BOOLEAN
RkgCsProcessIrqLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG Cs, BOOLEAN AllowDefer)
{
  RKG_GROUP              *G = Eng->Slots[Slot].Group;
  volatile CSF_CS_INPUT  *CsIn = Eng->Slots[Slot].CsIn[Cs];
  volatile CSF_CS_OUTPUT *CsOut = Eng->Slots[Slot].CsOut[Cs];
  RKG_QUEUE              *Q = (Cs < G->QueueCount) ? G->Queues[Cs] : NULL;
  ULONG                   Req;
  ULONG                   Ack;
  ULONG                   Evts;
  ULONG                   AckMask = CSF_CS_FATAL | CSF_CS_FAULT;

  // 读固件写的事件位与现场之前做一道屏障。RkgCsgProcessIrqLocked 开头已有一道，测试钩子的到期路径
  // （RkgSchedDeferExpireLocked）直接进这里，不经那一道。
  KeMemoryBarrier();
  Req = CsIn->Req;
  Ack = CsOut->Ack;
  Evts = (Req ^ Ack) & CSF_CS_EVT_MASK;

  if (Evts & CSF_CS_FATAL) {
    if (AllowDefer && RkgDeferFatalEng == Eng) {
      RKG_ER_DEFER_EVENT Ev;
      uint32_t           Verdict;

      Ev.Group = G->Handle;
      Ev.Slot = Slot;
      Ev.Cs = Cs;
      Ev.NowUs = GpuNow100ns() / 10u;
      Verdict = RkgErDeferVerdict(&RkgDeferFatal, &Ev);
      if (Verdict == RKG_ER_DEFER_FIRST) {
        GpuLog('W', "sched: CS_FATAL group %u CSG %u deferred by the test hook (%u ms)", G->Handle, Slot,
               RkgDeferFatal.ArmMs);
      } else if (Verdict == RKG_ER_DEFER_EXPIRED) {
        GpuLog('I', "sched: CS_FATAL group %u CSG %u deferral expired without a suspend, processing it now",
               G->Handle, Slot);
      }
      if (Verdict == RKG_ER_DEFER_FIRST || Verdict == RKG_ER_DEFER_HOLD) {
        AckMask &= ~CSF_CS_FATAL;                      // 事件位保持未确认：挂起检查靠它认出致命错误
        Evts &= ~CSF_CS_FATAL;                         // 本次不处理；FAULT / TILER_OOM 仍然
      }
    }
  }
  if (Evts & CSF_CS_FATAL) {
    ULONG           Fatal = CsOut->Fatal;
    ULONG64         Info = CsOut->FatalInfo;
    RKG_CS_EVT_SNAP Snap;

    RkgCsEvtSnapRead(CsOut, Q, &Snap);
    G->FatalQueues |= 1u << Cs;
    G->Fatal = TRUE;
    GpuLog('W', "sched: CS_FATAL group %u CSG %u CS %u: exception 0x%x data 0x%x info 0x%llx; ring extract %llx insert %llx; "
           "status snapshot cmd_ptr %llx blocked_reason %u status_wait %08x scoreboards %08x", G->Handle, Slot, Cs,
           CSF_CS_EXCEPTION_TYPE(Fatal), CSF_CS_EXCEPTION_DATA(Fatal), Info, Snap.Extract, Snap.Insert, Snap.CmdPtr,
           Snap.BlockedReason, Snap.Wait, Snap.Scoreboards);
    // 命令流转储的请求：这里只拷值、取 VM 引用，不等待；读内存在调度线程放掉全部锁之后（submit.c 的 RkgSchedPfDumpRun）。
    // 未完成表此刻还没被杀组清空，覆盖 extract 的作业可查。
    RkgPfDumpRequestLocked(Eng, G, Slot, Cs, Q, Snap.Extract, Snap.Insert, CSF_CS_EXCEPTION_TYPE(Fatal), Info);
    // CPU 事件：本设备的组出现致命错误（目标 = 组的进程；SchedLock 下组的 VM 与进程都在，这里只传指针）
    RkgCpuEvPost(Eng->Dev, (G->Vm != NULL) ? G->Vm->Process : NULL, RKG_CPUEV_KIND_GROUP_FAULT, G->Handle);
    if (CSF_CS_EXCEPTION_TYPE(Fatal) == CSF_EXCEPTION_CS_UNRECOVERABLE) {
      RkgResetRequest(Eng, RKGPU_RESET_CS_UNRECOVERABLE);
    }
  }
  if (Evts & CSF_CS_FAULT) {
    ULONG           Fault = CsOut->Fault;
    ULONG64         Info = CsOut->FaultInfo;
    RKG_CS_EVT_SNAP Snap;

    RkgCsEvtSnapRead(CsOut, Q, &Snap);
    if (Q != NULL) {
      RkgQueueFaultLocked(Q, RkgRbOut(Q)->Extract, STATUS_INVALID_PARAMETER);
    }
    GpuLog('W', "sched: CS_FAULT group %u CSG %u CS %u: exception 0x%x data 0x%x info 0x%llx; ring extract %llx insert %llx; "
           "status snapshot cmd_ptr %llx blocked_reason %u status_wait %08x scoreboards %08x", G->Handle, Slot, Cs,
           CSF_CS_EXCEPTION_TYPE(Fault), CSF_CS_EXCEPTION_DATA(Fault), Info, Snap.Extract, Snap.Insert, Snap.CmdPtr,
           Snap.BlockedReason, Snap.Wait, Snap.Scoreboards);
    // 挂起在途时应答掉的 CS_FAULT 记下来，挂起判定照样按规则 1 收组（开发板实测：探测挂起期间全部 CS 报 0x69 逐出超时，
    // 应答之后判定看不到，探测被判通过；suspack.h 的"挂起在途期间的 CS 故障"）
    RkgSuspFaultNoteLocked(Eng, Slot, Cs);
    // CPU 事件：CS_FAULT 与 CS_FATAL 归同一个种类（组号用来过滤），目标同样是组的进程
    RkgCpuEvPost(Eng->Dev, (G->Vm != NULL) ? G->Vm->Process : NULL, RKG_CPUEV_KIND_GROUP_FAULT, G->Handle);
  }
  if (Evts & CSF_CS_TILER_OOM) {
    RKG_GX(G)->TilerOom |= 1u << Cs;                   // 调度线程放掉 SchedLock 后处理，处理完才应答
  }
  CsIn->Req = CsfUpdateReqs(Req, Ack, AckMask);
  return (BOOLEAN)((Evts & (CSF_CS_FAULT | CSF_CS_TILER_OOM)) != 0);
}

// sched_process_csg_irq_locked：先把 cs_irq_ack 抄成 cs_irq_req、应答 CSG 事件，再逐个处理 CS 事件；SYNC_UPDATE → 完成
// 扫描；最后翻需要的 CS doorbell_req 并写 CSG 门铃寄存器。IDLE 只应答（静态槽不换组）；PROGRESS_TIMER → 组超时（随后被杀）。
// AllowDefer 只在调度线程的事件轮为 TRUE（见 RkgCsProcessIrqLocked）；推迟中的 CS 的 cs_irq 提示位保持
// 未确认——本函数开头的无事早退看的就是它，确认掉会让挂起收尾走不进逐 CS 的事件应答。
static VOID
RkgCsgProcessIrqLocked (PRKG_ENGINE Eng, ULONG Slot, BOOLEAN AllowDefer)
{
  RKG_GROUP               *G = Eng->Slots[Slot].Group;
  volatile CSF_CSG_INPUT  *In = Eng->Slots[Slot].In;
  volatile CSF_CSG_OUTPUT *Out = Eng->Slots[Slot].Out;
  ULONG                    Req, Ack, CsIrqReq, CsIrqAck, Evts, CsIrqs;
  ULONG                    RingMask = 0;
  ULONG                    i;

  if (G == NULL) {
    return;
  }
  KeMemoryBarrier();
  Req = In->Req;
  Ack = Out->Ack;
  CsIrqReq = Out->CsIrqReq;
  CsIrqAck = In->CsIrqAck;
  if (Req == Ack && CsIrqReq == CsIrqAck) {
    return;
  }
  Evts = (Req ^ Ack) & CSF_CSG_EVT_MASK;
  In->CsIrqAck = CsIrqReq;
  In->Req = CsfUpdateReqs(Req, Ack, CSF_CSG_SYNC_UPDATE | CSF_CSG_IDLE | CSF_CSG_PROGRESS_TIMER_EVENT);
  if (Evts & CSF_CSG_PROGRESS_TIMER_EVENT) {
    GpuLog('W', "sched: CSG %u progress timeout (group %u)", Slot, G->Handle);
    G->Timedout = TRUE;
  }
  CsIrqs = CsIrqReq ^ CsIrqAck;
  for (i = 0; i < Eng->CsSlotCount; i++) {
    if ((CsIrqs & (1u << i)) && RkgCsProcessIrqLocked(Eng, Slot, i, AllowDefer)) {
      RingMask |= 1u << i;
    }
  }
  if (AllowDefer && RkgDeferFatalEng == Eng && RkgDeferFatal.Active != 0 &&
      RkgDeferFatal.TargetSlot == Slot) {
    In->CsIrqAck = (CsIrqReq & ~(1u << RkgDeferFatal.TargetCs)) |     // 推迟中的 CS：提示位保留进来时的确认值，
                   (CsIrqAck & (1u << RkgDeferFatal.TargetCs));       // 留成未确认
  }
  if (Evts & CSF_CSG_SYNC_UPDATE) {
    for (i = 0; i < G->QueueCount; i++) {
      (VOID)RkgQueueCheckCompletionLocked(Eng, G->Queues[i]);
    }
  }
  if (RingMask != 0) {
    KeMemoryBarrier();
    In->DoorbellReq = CsfToggleReqs(In->DoorbellReq, Out->DoorbellAck, RingMask);
  }
  RkgRingCsgDoorbells(Eng, 1u << Slot);
}

// 页错误归属之前收一个槽的 CS 事件（原型与依据见 render.h）。不走测试钩子的推迟：归属要看到真实的 CS_FAULT。
_Use_decl_annotations_
VOID
RkgCsgFaultEventsLocked (PRKG_ENGINE Eng, ULONG Slot)
{
  RkgHwGateAssertHeld(Eng);
  RkgLockAssertHeld(&Eng->SchedLock);
  if (Slot < Eng->CsgSlotCount) {
    RkgCsgProcessIrqLocked(Eng, Slot, FALSE);
  }
}

// 推迟到期（还没遇挂起）就按原路径处理，不让肇事组一直占槽。调度线程每轮先查一次（RkgSchedProcessEventsLocked）；
// 走到这里时事件位还挂着，直接处理这一个 CS（RkgCsgProcessIrqLocked 开头的"无事早退"会挡住它，不能走那层）。
// 事件位已被别的路径收掉（组被销毁、槽被复用）时只清状态，不写日志、不访问硬件。
static VOID
RkgSchedDeferExpireLocked (PRKG_ENGINE Eng)
{
  RKG_GROUP *G;
  ULONG64    NowUs;

  if (RkgDeferFatalEng != Eng || RkgDeferFatal.Active == 0) {
    return;
  }
  NowUs = GpuNow100ns() / 10u;
  if (NowUs < RkgDeferFatal.DeadlineUs) {
    return;
  }
  G = (RkgDeferFatal.TargetSlot < (uint32_t)Eng->CsgSlotCount) ? Eng->Slots[RkgDeferFatal.TargetSlot].Group : NULL;
  if (G != NULL && G->Handle == RkgDeferFatal.TargetGroup) {
    volatile CSF_CSG_INPUT *In = Eng->Slots[RkgDeferFatal.TargetSlot].In;

    GpuLog('I', "sched: CS_FATAL group %u CSG %u deferral expired without a suspend, processing it now",
           G->Handle, RkgDeferFatal.TargetSlot);
    if (RkgCsProcessIrqLocked(Eng, RkgDeferFatal.TargetSlot, RkgDeferFatal.TargetCs, FALSE)) {
      KeMemoryBarrier();
      In->DoorbellReq = CsfToggleReqs(In->DoorbellReq, Eng->Slots[RkgDeferFatal.TargetSlot].Out->DoorbellAck,
                                      1u << RkgDeferFatal.TargetCs);
    }
    RkgRingCsgDoorbells(Eng, 1u << RkgDeferFatal.TargetSlot);
  }
  RkgDeferFatal.Active = 0;                            // 一次性结束（事件在不在都清）
}

// ---- 档位与固件优先级（panthor 的 tick_ctx_apply 同法） ----
// 档位 = Prio 钳 0..2（REALTIME 建组时已拒）；取组/换出次序也按档位（另外三处点名单）：HIGH 等槽组先拿槽、档位低的先被换出（VM 档位 = 最高档）
static ULONG
RkgGroupTier (const RKG_GROUP *G)
{
  return (G->Prio > RKGPU_PANTHOR_GROUP_PRIORITY_HIGH) ? 0u : (ULONG)G->Prio;
}

// 取槽次序的 rank = 档位 × 2 + 排最前。REALTIME 落在高档且排在同档最前（5），FOCUS 4、MEDIUM 2、LOW 0；
// rank 为奇数的位置空着（没有别的"最前"组），只作次序键用。
static ULONG
RkgGroupRank (const RKG_GROUP *G)
{
  return RkgHwqGroupRank(RkgGroupTier(G), (ULONG)G->RtFront);
}

// 这个组的时间片与最短连续在槽时间（毫秒）。系统没设调度属性时返回引擎的缺省值。
static ULONG
RkgGroupSliceMs (const RKG_GROUP *G, const PRKG_ENGINE Eng)
{
  return (G->BandSliceMs != 0) ? G->BandSliceMs : Eng->TimeSliceMs;
}

static ULONG
RkgGroupGraceMs (const RKG_GROUP *G)
{
  return G->BandGraceMs;
}

// 连续在槽时间片 / 宽限期中取大者（100 ns）。0 = 时间片关（不换出、不让出）。
static ULONG64
RkgGroupSliceTicks (const RKG_GROUP *G, const PRKG_ENGINE Eng)
{
  ULONG64 Slice = (ULONG64)RkgGroupSliceMs(G, Eng) * 10000u;

  if ((ULONG64)RkgGroupGraceMs(G) * 10000u > Slice) {
    Slice = (ULONG64)RkgGroupGraceMs(G) * 10000u;
  }
  return Slice;
}

// 固件优先级公式：MEDIUM 8..15 / LOW 0..7 按槽唯一；FwPrioReorder 开关关时 HIGH 按 MEDIUM 档（硬约束）
static UCHAR
RkgFwPrioFormula (const RKG_GROUP *G, ULONG Slot, ULONG ReorderOn)
{
  return (UCHAR)(((G->Prio == RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM ||
                   (G->Prio == RKGPU_PANTHOR_GROUP_PRIORITY_HIGH && ReorderOn == 0)) ? 8u : 0u) + (RKG_MAX_CSG_SLOTS - 1 - Slot));
}

// 在槽组 FwPrio 重排：开关开且在槽有 HIGH → 每槽 = 15 −（更高档在槽组数 + 同档更低槽号组数），按（档位，槽号升序 = 稳定次序）从 15 递减
// 每槽取值互不相同（[参考: ref/linux/panthor/panthor_sched.c:4119-4128]：只是建议，同优先级的不同组共用执行资源时可能死锁；固件不强制）；否则按公式逐槽填写，取值不变时零 ENDPOINT_CONFIG（换出与轮转的流量不变）。
// 值变的在槽组：写回 G->FwPrio、只改写 EP_REQ 优先级域（panthor_fw_csg_endpoint_req_update 同法）、翻 ENDPOINT_CONFIG，全部写完一起写门铃寄存器
//（RkgRingCsgDoorbells 内部 barrier）、逐槽等 ack；SkipSlot ≥ 0 只写 G->FwPrio（prog 带终值）。ack 超时照换出路径的口径：排复位、组留槽。
// 有 CSG SUSPEND 在等 ack 的槽不写（In[s].SuspPending，含系统挂起与中途抢占的异步等待）：固件在状态转换完成前不确认
// 同一个 req 里的 ENDPOINT_CONFIG，写下去要等满 100 ms 再判 ack 超时、排整卡复位。系统挂起仅处于推迟时还没有状态转换，
// 不排除。判定在 RkgHwqReorderPlan（纯函数）。Locked。
// 重排 ack 超时的逐槽原因：写出未确认槽上的组号与它挂起等待标志的取值。固件在一个 CSG 的状态转换
//（SUSPEND 在途）完成前不确认同一个 req 里的 ENDPOINT_CONFIG，所以未确认多半是"这个槽的挂起还没收尾"；
// 也可能是固件对这个 CSG 已无响应，两类都要能从日志区分。同一槽只在第一次写出原因，之后计数。
static LONG RkgReorderFailSeen[RKG_MAX_CSG_SLOTS];   // 每槽是否已写过第一次原因
static LONG RkgReorderFailTimes[RKG_MAX_CSG_SLOTS];  // 同一槽的重复次数

static VOID
RkgSchedReorderFailDetail (PRKG_ENGINE Eng, ULONG Fail)
{
  ULONG s;

  for (s = 0; s < Eng->CsgSlotCount && s < RKG_MAX_CSG_SLOTS; s++) {
    RKG_GROUP *G;
    ULONG      Nth;

    if ((Fail & (1u << s)) == 0) { continue; }
    G = Eng->Slots[s].Group;
    if (InterlockedCompareExchange(&RkgReorderFailSeen[s], 1, 0) == 0) {
      GpuLog('W', "sched: reorder ack timeout detail: CSG %u group %u (suspend origin %02lx sent at %llu): ENDPOINT_CONFIG was "
             "written while that CSG's suspend transition may still have been in flight, or the firmware stopped responding",
             s, (G != NULL) ? G->Handle : 0, Eng->Slots[s].Susp.Origin, Eng->Slots[s].Susp.SentAt);
    } else {
      Nth = InterlockedIncrement(&RkgReorderFailTimes[s]) + 1;
      GpuLog('D', "sched: reorder ack timeout detail: CSG %u (group %u): same condition, occurrence #%ld", s,
             (G != NULL) ? G->Handle : 0, (LONG)Nth);
    }
  }
}

C_ASSERT(RKG_HWQ_REORDER_SLOTS == RKG_MAX_CSG_SLOTS);
static VOID
RkgSchedFwPrioReorderLocked (PRKG_ENGINE Eng, LONG SkipSlot)
{
  RKG_HWQ_REORDER_SLOT  In[RKG_HWQ_REORDER_SLOTS];
  RKG_HWQ_REORDER_PLAN  Plan;
  RKG_CSG_UPD_CTX       C;
  CHAR                  Line[96] = {0};
  CHAR                  Note[24] = {0};
  ULONG                 Mask, Fail, s;
  size_t                LineLen = 0, NoteLen = 0;

  if (Eng->Faulted != 0 || !RkgSchedHwOk(Eng)) { return; }   // 引擎判死 / 固件不在跑：不访问接口页（复位与拆除路径自会清槽）
  for (s = 0; s < RKG_HWQ_REORDER_SLOTS; s++) {
    RtlZeroMemory(&In[s], sizeof(In[s]));
  }
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL) { continue; }
    In[s].Present = 1u;
    In[s].Tier = (ULONG)RkgGroupTier(G);
    In[s].Rank = (ULONG)RkgGroupRank(G);
    In[s].SuspPending = RkgSuspInFlight(Eng->Slots[s].Susp.Origin, Eng->Slots[s].Susp.SentAt);
    In[s].Cur = G->FwPrio;
  }
  if (RkgHwqReorderPlan(Eng->CsgSlotCount, In, Eng->FwPrioReorder, SkipSlot, &Plan) != RKG_HWQ_REORDER_OK) { return; }
  Mask = Plan.WriteMask;
  RkgCsgUpdInit(&C);
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP              *G = Eng->Slots[s].Group;
    volatile CSF_CSG_INPUT *InPage;

    if (G == NULL) { continue; }
    (VOID)RtlStringCbPrintfA(Line + LineLen, sizeof(Line) - LineLen, "%s%u:%u", (LineLen != 0) ? " " : "", s, Plan.Want[s]);
    (VOID)RtlStringCbLengthA(Line, sizeof(Line), &LineLen);
    G->FwPrio = Plan.Want[s];
    if ((Mask & (1u << s)) == 0) { continue; }
    InPage = Eng->Slots[s].In;
    if (Eng->Dev->Fw.Glb.Version >= CSF_IFACE_VERSION_64BIT_EP_REQ) {
      InPage->EndpointReq2 = (InPage->EndpointReq2 & ~(CSF_U64)CSF_CSG_EP_REQ_PRIORITY_MASK) |
                             CSF_CSG_EP_REQ_PRIORITY(Plan.Want[s]);
    } else {
      InPage->EndpointReq = (InPage->EndpointReq & ~CSF_CSG_EP_REQ_PRIORITY_MASK) |
                            (ULONG)CSF_CSG_EP_REQ_PRIORITY(Plan.Want[s]);
    }
    RkgCsgUpdQueue(&C, s, Eng->Slots[s].Out->Ack ^ CSF_CSG_ENDPOINT_CONFIG, CSF_CSG_ENDPOINT_CONFIG);
  }
  if (Plan.DeferredMask != 0) {
    for (s = 0; s < Eng->CsgSlotCount; s++) {
      if ((Plan.DeferredMask & (1u << s)) != 0) {
        (VOID)RtlStringCbPrintfA(Note + NoteLen, sizeof(Note) - NoteLen, "%s%u", (NoteLen != 0) ? "," : "", s);
        (VOID)RtlStringCbLengthA(Note, sizeof(Note), &NoteLen);
      }
    }
  }
  if (Mask == 0) { return; }                           // 零变化：无 HIGH 时的常态（现公式逐值相同），一条固件流量都不发
  InterlockedIncrement(&Eng->WStat.PrioReorders);
  // I 行在写门铃寄存器之前打：时间戳就是发送时刻。放在逐槽等 ack 之后时，一发就等满 100 ms 的重排（ack 超时判死
  // 的那种）会把"发送"与"超时"印在同一毫秒里，排障看不出两者隔了多久。
  if (NoteLen != 0) {
    GpuLog('I', "sched: fw prio reorder: %s (CSG %s not written: its suspend request is still waiting for the ack; the "
           "priority follows when the group leaves the slot)", Line, Note);
  } else {
    GpuLog('I', "sched: fw prio reorder: %s", Line);
  }
  (VOID)RkgCsgUpdApplyLocked(Eng, &C);
  Fail = C.TimedoutMask;
  if (Fail != 0) {
    GpuLog('E', "sched: fw prio reorder ack timeout (sent %02x unacked %02x), kept in slots until reset", Mask, Fail);
    RkgSchedReorderFailDetail(Eng, Fail);              // 每个未确认槽的原因：组号与它的挂起等待标志取值
    RkgSchedNoteCsgAckTimeout(Eng, Fail);              // 没确认的这几个槽：复位前只跳过它们
    RkgResetRequest(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);   // 照换出路径的口径：排复位、组留槽
  }
}

// ---- 空闲组挂起离槽（panthor 的 tick_ctx_apply 同法） ----

// 换出对象（只换 WDDM 组：第 1 段组的提交路径要求 ACTIVE，换出后没有路径绑它回去），档位 ≤ MaxTier。Busy = FALSE（空闲路径）：
// 还要求各队列 Pending 全空且 InFlight 全空（换出不压退役表，fence 语义不变；簿记判据等价 panthor group_is_idle :1072-1078）
// 且组能跑，选最近活动（各队列 LastProgress 最大值）最老者；Busy = TRUE（时间片轮转）：允许 InFlight 非空（冻结），选连续在槽
// 最久（SlotStart 最小）者——同档里刚 RESUME 的排最后，不乒乓（从没跑过 = 0 = 最优先；相等时槽号最小）。SchedLock。
// 取各队列最近活动的最大值而不是最小值：有闲置队列的多队列组（Vulkan 驱动 PanVK 创建的 3 队列组）最小值为 0，选法会退化成按槽号、刚重进槽的组立刻被再换出。
static RKG_RESV_GROUP_ACT RkgGroupResvAction(RKG_GROUP *G, uint32_t Cause, BOOLEAN Mapped);   // 实现见"页错误与脱链"一节

static LONG RkgSwapUnmappedSkips;                    // 换出门挡下的次数（预留区不可达的在槽组）
static LONG RkgPreemptUnmappedSkips;                 // 中途抢占因预留区不可达而没有发挂起的次数
static LONG RkgOsSuspendUnmappedSkips;               // 系统挂起因预留区不可达而推迟的次数

// 挂起门：CSG SUSPEND 会把 CS 现场写回该 VM，其中 tiler 堆上下文位于预留区。预留区不可达时，写回会触发根级页错误。
// 因此，换出、中途抢占、系统挂起与断电前挂起共用 RkgResvGroupDecide 的可达性判定，仅 RKG_RG_SUSPEND 允许发送请求。
// 各调用方自行处理其它结果；断电前挂起保留自己的终止日志。SchedLock。
_Use_decl_annotations_
RKG_RESV_GROUP_ACT
RkgGroupSuspendGateLocked (RKG_GROUP *G, ULONG Slot, ULONG Cause)
{
  RKG_RESV_GROUP_ACT Act;
  BOOLEAN            Mapped;
  LONG               Nth = 0;
  RkgLockAssertHeld(&G->Eng->SchedLock);

  Mapped = RkgProcessResvLinked((HANDLE)G->Vm->Process);
  Act = RkgGroupResvAction(G, Cause, Mapped);
  if (Mapped) {
    return Act;
  }
  switch (Cause) {
  case RKG_RG_CAUSE_SWAP:
    Nth = InterlockedIncrement(&RkgSwapUnmappedSkips);
    if (Nth <= 8 || (Nth % 256) == 0) {
      GpuLog('I', "sched: group %u (vm %u) on CSG %lu skipped as a swap-out candidate: the reservation of process %p is not linked, "
             "a suspend would write the CS state (tiler heap context) back into it; it stays on the slot until DestroyContext or the "
             "relink (#%ld)", G->Handle, G->Vm->Id, Slot, G->Vm->Process, Nth);
    }
    break;
  case RKG_RG_CAUSE_PREEMPT:
    Nth = InterlockedIncrement(&RkgPreemptUnmappedSkips);
    if (Nth <= 8 || (Nth % 256) == 0) {
      GpuLog('I', "preempt: group %u (vm %u) on CSG %lu cannot be suspended: the reservation of process %p is not linked; "
             "no SUSPEND sent; the retire table is already cut, the cut-off packets of this group run to completion and "
             "DMA_PREEMPTED does not wait for it (#%ld)",
             G->Handle, G->Vm->Id, Slot, G->Vm->Process, Nth);
    }
    break;
  case RKG_RG_CAUSE_OSSUSP:
    Nth = InterlockedIncrement(&RkgOsSuspendUnmappedSkips);
    if (Nth <= 8 || (Nth % 256) == 0) {
      GpuLog('I', "hwq: group %u (vm %u) on CSG %lu cannot be suspended: the reservation of process %p is not linked; "
             "no SUSPEND sent, the system suspend is deferred until ResumeContext, group termination or relink (#%ld)",
             G->Handle, G->Vm->Id, Slot, G->Vm->Process, Nth);
    }
    break;
  default:
    break;
  }
  return Act;
}

// 空闲换出候选的一趟扫描（宽限门：刚空闲的组留在槽上）：Gate = 1 时只收安静够 RKG_SWAP_IDLE_KEEP_US 的候选，Gate = 0 时照旧规则
// 收全部候选（刚空闲 / 刚恢复的也算）。判据与选法不变（档位最低、同档最近进展最老者），只多这一道门。
static RKG_GROUP *
RkgSchedPickSuspendScanLocked (PRKG_ENGINE Eng, BOOLEAN Busy, ULONG MaxTier, ULONG64 Now, BOOLEAN Gate)
{
  RKG_GROUP *Best = NULL;
  ULONG64    BestProgress = 0;
  ULONG64    BestStart = 0;
  ULONG      BestTier = 0;
  ULONG      s, q;

  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;
    ULONG64    Progress = 0;
    BOOLEAN    Idle = (BOOLEAN)!Busy;
    ULONG64    Slice;
    ULONG64    Run;

    if (G == NULL || !G->Wddm || !RkgGroupCanRun(G) || RkgGroupTier(G) > MaxTier || Eng->Slots[s].Susp.Origin != 0) {
      continue;                                        // 已有挂起请求：确认后它本来就离槽，不另选
    }
    if (RkgGroupSuspendGateLocked(G, s, RKG_RG_CAUSE_SWAP) != RKG_RG_SUSPEND) {
      continue;                                        // 预留区不可达：挂起的写回会页错误
    }
    // 轮转只换用完一个时间片的组（连续在槽 ≥ TimeSliceMs，时间片只算连续在槽时间），也不换有待应答
    // TILER_OOM 的组（本轮放锁后 RkgSchedTilerOom 就处理；换出会清位，只能指望 RESUME 后固件重发）。
    // 时间片取组自己的（SetContextSchedulingProperties 的量子），没设过用引擎的；宽限期算作最短连续在槽时间。
    Slice = RkgGroupSliceTicks(G, Eng);
    Run = (Now > G->SlotStart) ? Now - G->SlotStart : 0;
    if (Busy && (Run < Slice || RKG_GX(G)->TilerOom != 0)) {
      continue;
    }
    for (q = 0; q < G->QueueCount; q++) {
      RKG_QUEUE *Q = G->Queues[q];

      if (!Busy && (!IsListEmpty(&Q->Pending) || !IsListEmpty(&Q->InFlight))) {
        Idle = FALSE;
        break;
      }
      if (Q->LastProgress > Progress) {
        Progress = Q->LastProgress;
      }
    }
    // 宽限门只在空闲换出这一路（Busy = FALSE）用：轮转的判据是连续在槽满一个时间片，与安静时长无关。
    // OtherCandidate 传 1：这一趟先只收安静够的候选，一个都没有时调用者再跑一趟放行全部（不饿死等槽组）。
    if (Idle && !Busy && Gate != FALSE &&
        RkgSuspIdleKeep(Now, Progress, G->SlotStart, RKG_SWAP_IDLE_KEEP_US, 1u) != 0u) {
      continue;
    }
    if ((Busy || Idle) && (Best == NULL || RkgGroupTier(G) < BestTier ||
                 (RkgGroupTier(G) == BestTier && (Busy ? (G->SlotStart < BestStart) : (Progress < BestProgress))))) {
      Best = G;
      BestProgress = Progress;
      BestStart = G->SlotStart;
      BestTier = RkgGroupTier(G);
    }
  }
  return Best;
}

// 换出对象：先按宽限门扫一趟，没有安静够的候选时放行全部（照旧规则）。两趟都只有最少、不分配的扫描。
// 门的命中（第一趟挑出的组与放行全部时挑出的不同）计进 sched counts 的 idle_keep：这是"刚空闲的组留在槽上、
// 下一次提交不必重新绑槽"的次数，判读时与 offslot 计数对着看。
_Use_decl_annotations_
RKG_GROUP *
RkgSchedPickSuspendLocked (PRKG_ENGINE Eng, BOOLEAN Busy, ULONG MaxTier)
{
  ULONG64    Now = GpuNow100ns();
  RKG_GROUP *Any;
  RKG_GROUP *Cold;
  RkgLockAssertHeld(&Eng->SchedLock);

  if (Busy) {
    return RkgSchedPickSuspendScanLocked(Eng, Busy, MaxTier, Now, FALSE);   // 轮转不用宽限门
  }
  Any = RkgSchedPickSuspendScanLocked(Eng, Busy, MaxTier, Now, FALSE);
  if (Any == NULL) {
    return NULL;
  }
  Cold = RkgSchedPickSuspendScanLocked(Eng, Busy, MaxTier, Now, TRUE);
  if (Cold != NULL && Cold != Any) {
    InterlockedIncrement(&Eng->WStat.IdleKeeps);
    return Cold;
  }
  return Any;                                          // 没有安静够的候选：照旧（只有一个候选时它必然就是 Any）
}

// 挂起请求推进时的致命错误收尾（实现见文件末尾"挂起请求的致命错误收尾"一节）。
static ULONG RkgCsgSuspendPlanLocked(PRKG_ENGINE Eng, ULONG Slot, RKG_ER_SUSPEND_INPUT *SIn, ULONG Origin, ULONG64 Us);

// 记最长的一次挂起确认时长（µs），进 sched counts 的 mid_susp_ack_max。
// 只在持 SchedLock 时写；读的一方（RkgWStatLog）不持锁，只取一个近似值。
static VOID
RkgSchedNoteSuspendAckLocked (PRKG_ENGINE Eng, ULONG64 Us)
{
  if (Us > (ULONG64)Eng->WStat.MidSuspAckMax && Us <= (ULONG64)MAXLONG) {
    Eng->WStat.MidSuspAckMax = (LONG)Us;
  }
}

// ---- tiler OOM 回复前后的挂起暂缓（规则与依据见 suspack.h 的同名一节） ----

static LONG RkgOomHoldCount;      // 进入暂缓的请求数
static LONG RkgOomHoldSentCount;  // 暂缓的条件解除、发出的请求数
static LONG RkgOomHoldCapCount;   // 暂缓到上限照发的请求数

// 槽 Slot 上第 q 条队列的暂缓输入。队列不是活的、没有接口页或没有回复过 TILER_OOM 时返回 FALSE。SchedLock。
static BOOLEAN
RkgCsgOomHoldInLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG q, RKG_OOM_HOLD_IN *In)
{
  RKG_GROUP              *G = Eng->Slots[Slot].Group;
  RKG_QUEUE              *Q = (G != NULL && q < G->QueueCount && q < RKG_MAX_CS_PER_CSG) ? G->Queues[q] : NULL;
  volatile CSF_CS_INPUT  *CsIn = (q < RKG_MAX_CS_PER_CSG) ? Eng->Slots[Slot].CsIn[q] : NULL;
  volatile CSF_CS_OUTPUT *CsOut = (q < RKG_MAX_CS_PER_CSG) ? Eng->Slots[Slot].CsOut[q] : NULL;

  if (Q == NULL || Q->Dead || Q->Iface == NULL || CsIn == NULL || CsOut == NULL || Q->OomReplyAt == 0) {
    return FALSE;
  }
  KeMemoryBarrier();
  In->Replied = 1u;
  In->NullReply = Q->OomReplyNull ? 1u : 0u;
  In->DoorbellPending = ((Eng->Slots[Slot].In->DoorbellReq ^ Eng->Slots[Slot].Out->DoorbellAck) >> q) & 1u;
  In->OomPending = ((CsIn->Req ^ CsOut->Ack) & CSF_CS_TILER_OOM) != 0 ? 1u : 0u;
  In->Progress = (RkgRbOut(Q)->Extract != Q->OomReplyExtract) ? 1u : 0u;
  return TRUE;
}

// 槽上组的暂缓原因（RKG_OOM_WAIT_* 位图，0 = 不暂缓）：逐条活队列交 RkgSuspOomWait，合并原因；*Queue 回第一条要暂缓的队列号。
// 组不是 ACTIVE（终止、已挂起）或硬件不可用时不暂缓，照原路径发。SchedLock。
static ULONG
RkgCsgOomWaitLocked (PRKG_ENGINE Eng, ULONG Slot, PULONG Queue)
{
  RKG_GROUP      *G = Eng->Slots[Slot].Group;
  RKG_OOM_HOLD_IN In;
  ULONG           Why = 0;
  ULONG           q;

  *Queue = 0;
  if (G == NULL || G->State != RKG_GROUP_ACTIVE || !RkgSchedHwOk(Eng)) {
    return 0;
  }
  for (q = 0; q < G->QueueCount && q < RKG_MAX_CS_PER_CSG; q++) {
    ULONG W;

    if (!RkgCsgOomHoldInLocked(Eng, Slot, q, &In)) {
      continue;
    }
    W = RkgSuspOomWait(&In);
    if (W != 0 && Why == 0) {
      *Queue = q;
    }
    Why |= W;
  }
  return Why;
}

static PCSTR
RkgOomWaitText (ULONG Why)
{
  if (Why == (RKG_OOM_WAIT_DOORBELL | RKG_OOM_WAIT_IR)) {
    return "the firmware has not taken the doorbell of the last TILER_OOM reply, and incremental rendering after its "
           "no-chunk reply is still running";
  }
  if (Why == RKG_OOM_WAIT_DOORBELL) {
    return "the firmware has not taken the doorbell of the last TILER_OOM reply";
  }
  if (Why == RKG_OOM_WAIT_IR) {
    return "incremental rendering after its no-chunk TILER_OOM reply is still running";
  }
  return "nothing";
}

// 在槽 Slot 的挂起请求记录上置发起方 Origin（规则见 suspack.h）。Send = TRUE 且 SUSPEND 还没发出时写 SUSPEND、写门铃寄存器、
// 记发出时刻，不等确认；已发出时只并入发起方。只改 req 的状态域、不重新编程：prog 会重写运行中 CS 的环参数、翻队列
// 门铃，panthor 发 SUSPEND 时也不 prog [参考: ref/linux/panthor/panthor_sched.c:2293-2295]。Send = FALSE 只置位
// （系统挂起在预留区不可达时推迟）。Origin = 0 且 Send = TRUE 用来发出已推迟的请求。
// 要写 SUSPEND 时先过 tiler OOM 暂缓（RkgCsgOomWaitLocked）：要暂缓就只置位、记第一次暂缓的时刻，返回 FALSE；调度线程每轮
// （RkgSchedSuspendPollLocked）以 Origin = 0、Send = TRUE 重判，条件解除或暂缓到上限时发出。返回 TRUE = 这一次写了 SUSPEND。
// Locked，硬件可用。
_Use_decl_annotations_
BOOLEAN
RkgCsgSuspendRequestLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG Origin, BOOLEAN Send)
{
  RKG_CSG_SUSP     *S = &Eng->Slots[Slot].Susp;
  RKG_GROUP        *G = Eng->Slots[Slot].Group;
  RKG_CSG_UPD_CTX   C;
  RKG_SUSP_REQ_PLAN P = RkgSuspRequestPlan(S->Origin, S->SentAt, Origin, Send ? 1u : 0u);
  RKG_OOM_HOLD_IN   In;
  ULONG64           Now;
  ULONG             Why, Queue;
  LONG              Nth;
  RkgLockAssertHeld(&Eng->SchedLock);

  if (P.WaitDelta != 0) {
    InterlockedIncrement(&Eng->PreemptSuspWaits);    // 中途抢占要等这个组离槽才回报；解绑清记录时减（RkgCsgSuspClearLocked）
  }
  if ((Origin & RKG_SUSP_PREEMPT) != 0) {
    S->PreemptReq = (ULONG)Eng->PreemptFenceId;
  }
  S->Origin = P.Origin;
  if (P.Write == 0u) {
    return FALSE;                                    // 只置位，或已发出时并入同一笔、不重发
  }
  Now = GpuNow100ns();
  Why = RkgCsgOomWaitLocked(Eng, Slot, &Queue);
  if (Why != 0) {
    if (S->HeldAt == 0) {
      S->HeldAt = Now;
      S->HeldQueue = Queue;
      Nth = InterlockedIncrement(&RkgOomHoldCount);
      if (Nth <= 8 || (Nth % 64) == 0) {
        GpuLog('I', "sched: group %u CSG %lu SUSPEND (origin %02lx) held: queue %lu, %s (hold #%ld)",
               (G != NULL) ? G->Handle : 0u, Slot, S->Origin, Queue, RkgOomWaitText(Why), Nth);
      }
    }
    if (RkgSuspOomHoldAct(Why, (Now - S->HeldAt) / 10u) == RKG_OOM_ACT_HOLD) {
      return FALSE;
    }
    Nth = InterlockedIncrement(&RkgOomHoldCapCount);
    if (Nth == 1 || (Nth % 64) == 0) {
      GpuLog('W', "sched: group %u CSG %lu SUSPEND (origin %02lx) held %llu us, the cap of %u us: sent while queue %lu still "
             "waits (%s; cap #%ld)", (G != NULL) ? G->Handle : 0u, Slot, S->Origin, (Now - S->HeldAt) / 10u,
             RKG_OOM_HOLD_CAP_US, Queue, RkgOomWaitText(Why), Nth);
    }
  } else if (S->HeldAt != 0) {
    // 暂缓过、条件已解除：写出那条队列此刻的三项输入，判读时据此看是哪一项解除的（再报 TILER_OOM、作业完成、门铃确认）
    RtlZeroMemory(&In, sizeof(In));
    (VOID)RkgCsgOomHoldInLocked(Eng, Slot, S->HeldQueue, &In);
    Nth = InterlockedIncrement(&RkgOomHoldSentCount);
    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('I', "sched: group %u CSG %lu held SUSPEND (origin %02lx) sent after %llu us: queue %lu TILER_OOM pending %u, "
             "job progress %u, doorbell pending %u (released #%ld)", (G != NULL) ? G->Handle : 0u, Slot, S->Origin,
             (Now - S->HeldAt) / 10u, S->HeldQueue, In.OomPending, In.Progress, In.DoorbellPending, Nth);
    }
  }
  RkgCsgUpdInit(&C);
  RkgCsgUpdQueue(&C, Slot, CSF_CSG_STATE_SUSPEND, CSF_CSG_STATE_MASK);
  RkgT501SnapSlotLocked(Eng, Slot, G, "suspend-before");    // 现场定位探针：挂起请求写下去之前那一刻
  RkgSuspFaultClear(Slot);                           // 新的一笔：挂起在途期间的 CS_FAULT 从这里记起
  RkgCsgUpdRingLocked(Eng, &C);
  S->SentAt = GpuNow100ns();
  RkgT501SnapSlotLocked(Eng, Slot, G, "suspend-after");     // 与上面一行对照：req 已被翻位、ack 还是旧状态
  return TRUE;
}

// 组离槽之后按挂起请求的发起方收尾。Rec 是解绑之前取的记录快照，How 进日志。
//  - 系统挂起：先解绑、再报 SUSPEND_CONTEXT_COMPLETED——系统收到完成就可能改这个上下文的页表或调 ResumeContext，那时组
//    必须已经离槽 [SDK: d3dkmddi.h 的 DXGKARG_SUSPENDCONTEXT]。组被终止（挂起时发现 CS 故障、挂起升级为终止）同样离开了 GPU，
//    满足"挂起"的含义，照样报；挂起没完成就不报的话，系统再也等不到这次挂起。
//    例外：组带"待作废"标记（硬件调度下驱动杀组，submit.c 的 RkgSchedKillReportLocked）时不报——系统随后经 ResetHwEngine 作废
//    这个上下文，按完成了结在途挂起；被作废的上下文不补报挂起完成（docs/external/dxgkrnl/tdr.md 的"作废的上下文"一行）。
//    报了的话，系统按正常挂起收尾，应用不知道这批工作已被丢弃。第一次写一行原因，之后只计数。
//  - 中途抢占：组的未完成作业冻在挂起缓冲里时计 mid_suspend。中途抢占要等的组数在解绑清记录时
//    已减（RkgCsgSuspClearLocked），DMA_PREEMPTED 由调度线程本轮末尾的退役表推进报出。SchedLock。
static LONG RkgCsgSuspPendInvalidate;                // 因待作废标记没报挂起完成的次数
static VOID
RkgCsgSuspReportLocked (PRKG_ENGINE Eng, RKG_GROUP *G, const RKG_CSG_SUSP *Rec, PCSTR How)
{
  ULONG64 Us = (Rec->SentAt != 0) ? (GpuNow100ns() - Rec->SentAt) / 10u : 0u;

  if ((Rec->Origin & RKG_SUSP_OS) != 0 && G->PendInvalidate != 0) {
    LONG Nth = InterlockedIncrement(&RkgCsgSuspPendInvalidate);

    G->SuspOsResume = FALSE;
    if (Nth == 1) {
      GpuLog('W', "hwq: suspend context %p (group %u): %s (fence %llu, rt %p, %llu us after the request); "
             "SUSPEND_CONTEXT_COMPLETED not reported: the group waits for ResetHwEngine to invalidate its hw context, the OS "
             "completes the pending suspend with it (not reported #%ld)", G->SchedLogContext, G->Handle, How,
             G->SuspOsFence, G->SuspOsCtx, Us, Nth);
    }
  } else if ((Rec->Origin & RKG_SUSP_OS) != 0) {
    ULONG   Result;
    BOOLEAN Resumed = G->SuspOsResume;

    G->SuspOsSuspended = (BOOLEAN)!Resumed;
    G->SuspOsResume = FALSE;
    Result = RkgHwqReportSuspendCompleted(Eng->Dev, G->SuspOsCtx, G->SchedLogContext, G->SuspOsFence,
                                          G->Destroyed ? 1u : 0u, G->Handle);
    GpuLog('I', "hwq: suspend context %p (group %u): %s (fence %llu, rt %p, sent %u, %llu us after the request)%s; "
           "SUSPEND_CONTEXT_COMPLETED %s", G->SchedLogContext, G->Handle, How, G->SuspOsFence, G->SuspOsCtx,
           (Rec->SentAt != 0) ? 1u : 0u, Us, Resumed ? " then resumed before the completion" : "",
           (Result == RKG_HWQ_SUSP_OUT_SENT) ? "reported" :
           ((Result == RKG_HWQ_SUSP_OUT_GATED) ? "held by the engine reset window, replayed when ResumeHwEngine closes it" :
                                                 "not reported"));
  }
  if ((Rec->Origin & RKG_SUSP_PREEMPT) != 0) {
    RkgGroupNoteMidHeldLocked(Eng, G);
  }
}

// ---- 挂起到上限仍未确认时的现场 ------------------------------------------------------------------------------------
// 执行单元忙位图（64 位）[参考: ref/linux/panthor/panthor_gpu_regs.h 的 SHADER_PWRACTIVE / TILER_PWRACTIVE]，只在这里读
#define RKG_GPU_SHADER_PWRACTIVE  0x240u
#define RKG_GPU_TILER_PWRACTIVE   0x250u

static PCSTR
RkgCsBlockedName (ULONG Reason)
{
  static const PCSTR Names[] = { "unblocked", "scoreboard wait", "progress wait", "sync wait", "deferred", "resource",
                                 "flush" };

  return (Reason < RTL_NUMBER_OF(Names)) ? Names[Reason] : "unknown";
}

// 挂起升级为终止之前读一次现场，交 suspack.h 的 RkgSuspStuckVerdict 判一类（判读次序与开发板依据见那里）。只读寄存器与
// 接口页、不写硬件；只在升级时调，同一笔请求只写一次。行的写法：
//   第 1 行：判读结果与 GPU 一侧的读数，{MMU_INT_RAWSTAT 页错误位，期望 0000 / 实际}，命令完成位单列（不是故障）；
//   第 2 行：PMU 总线空闲应答与状态（GPU bit0、VOP bit 13:14，期望 0 / 实际）、显示 IOMMU 两组 STATUS（页错误 bit1 期望 0）、
//            光圈扫描就绪位与显示 IOMMU 页错误计数；
//   第 3 行：8 个 AS 各自的 STATUS / FAULTSTATUS / FAULTADDRESS 与占用它的在槽组（AS0 是 MCU，"-" = 没有在槽组）；
//   其后每条有未完成作业的队列一行：环的取出点与插入点（固件即时写）、CS 状态字（固件最后一次刷新时的值：挂起确认或
//            STATUS_UPDATE，挂起在途时不能再刷新）与最近一次离槽时的指令地址。
// SchedLock，硬件可用（RkgSchedSuspendPollLocked 只在可用时推进）。
static VOID
RkgCsgSuspStuckNoteLocked (PRKG_ENGINE Eng, ULONG Slot, RKG_GROUP *G)
{
  PGPU_DEVICE       Dev = Eng->Dev;
  RKG_SUSP_STUCK_IN In;
  ULONG             Owner[GPU_AS_COUNT];
  ULONG             OwnerCsg[GPU_AS_COUNT];
  ULONG             PmuIdle = 0;
  ULONG             Verdict;
  ULONG             a, s, q;
  ULONG64           Now = GpuNow100ns();
  ULONG64           OnSlotMs = (G->SlotStart != 0 && Now > G->SlotStart) ? (Now - G->SlotStart) / 10000u : 0u;
  CHAR              Row[400];
  PSTR              End = Row;
  size_t            Left = sizeof(Row);

  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(Owner, sizeof(Owner));
  RtlZeroMemory(OwnerCsg, sizeof(OwnerCsg));
  for (s = 0; s < Eng->CsgSlotCount; s++) {          // AS → 在槽组（在槽组持着 VM，AsId 只读来写日志）
    RKG_GROUP *H = Eng->Slots[s].Group;
    LONG       As = (H != NULL && H->Vm != NULL) ? H->Vm->AsId : -1;

    if (As > 0 && (ULONG)As < GPU_AS_COUNT && Owner[As] == 0) {
      Owner[As] = H->Handle;
      OwnerCsg[As] = s;
    }
  }
  In.MmuRawStat = GpuRd(Dev, MMU_INT_BASE + INT_RAWSTAT);
  In.GpuFaultStatus = GpuRd(Dev, GPU_FAULT_STATUS);
  In.ShaderActive = GpuRd64(Dev, RKG_GPU_SHADER_PWRACTIVE);
  In.TilerActive = GpuRd64(Dev, RKG_GPU_TILER_PWRACTIVE);
  if (Dev->Pmu != NULL) {                            // 常开域
    In.PmuIdleAck = GpuPmuRd(Dev, PMU_BUS_IDLE_ACK0);
    PmuIdle = GpuPmuRd(Dev, PMU_BUS_IDLE_ST0);
  }
  In.VopMapped = Dev->CoreHooks->VopStatusNow(&In.VopStatus[0], &In.VopStatus[1]);
  Row[0] = '\0';
  for (a = 0; a < GPU_AS_COUNT; a++) {
    ULONG   St = GpuRd(Dev, AS_STATUS(a));
    ULONG   Fs = GpuRd(Dev, AS_FAULTSTATUS(a));
    ULONG64 Fa = GpuRd64(Dev, AS_FAULTADDRESS(a));

    if (Fs != 0) {
      In.AsFaultMask |= 1u << a;
    }
    if (a == 0) {
      (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " AS0 mcu");
    } else if (Owner[a] != 0) {
      (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " AS%lu g%lu/csg%lu", a, Owner[a], OwnerCsg[a]);
    } else {
      (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " AS%lu -", a);
    }
    (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " st %lx fs %lx fa %llx;", St, Fs, Fa);
  }
  Verdict = RkgSuspStuckVerdict(&In);
  GpuLog('E', "sched: CSG %lu suspend stuck (group %u, %llu ms on the slot since its START/RESUME): %s; MMU_INT_RAWSTAT %08lx "
         "{page fault bits expect 0000 got %04lx; AS command done bits %04lx, not faults}, GPU_FAULTSTATUS %08lx addr %llx, "
         "AS fault mask %02lx, SHADER_PWRACTIVE %llx TILER_PWRACTIVE %llx", Slot, G->Handle, OnSlotMs,
         RkgSuspStuckName(Verdict), (ULONG)In.MmuRawStat, (ULONG)(In.MmuRawStat & RKG_SUSP_STUCK_MMU_PF_MASK),
         (ULONG)(In.MmuRawStat >> 16), (ULONG)In.GpuFaultStatus, GpuRd64(Dev, GPU_FAULT_ADDR), (ULONG)In.AsFaultMask,
         (ULONG64)In.ShaderActive, (ULONG64)In.TilerActive);
  GpuLog('E', "sched: CSG %lu suspend stuck (group %u): PMU bus idle ack %08lx st %08lx {GPU bit0 expect 0 got %lu/%lu; VOP "
         "bits 13:14 %lu/%lu}; vop_mmu %s grp0 status %08lx grp1 status %08lx {page fault bit1 expect 0 got %lu/%lu}, aperture "
         "scanout ready %lu, vop_mmu page faults %llu", Slot, G->Handle, (ULONG)In.PmuIdleAck, PmuIdle,
         (ULONG)(In.PmuIdleAck & PMU_GPU_BIT), PmuIdle & PMU_GPU_BIT, (ULONG)((In.PmuIdleAck >> 13) & 0x3u),
         (PmuIdle >> 13) & 0x3u, (In.VopMapped != 0u) ? "(registers mapped)" : "(no window mapped)", (ULONG)In.VopStatus[0],
         (ULONG)In.VopStatus[1], (ULONG)((In.VopStatus[0] & RKG_SUSP_STUCK_VOP_FAULT_ST) >> 1),
         (ULONG)((In.VopStatus[1] & RKG_SUSP_STUCK_VOP_FAULT_ST) >> 1), (ULONG)Dev->CoreHooks->VopReady(),
         (ULONG64)Dev->CoreHooks->VopFaultCount());
  GpuLog('E', "sched: CSG %lu suspend stuck (group %u) AS:%s", Slot, G->Handle, Row);
  KeMemoryBarrier();
  for (q = 0; q < G->QueueCount && q < RKG_MAX_CS_PER_CSG; q++) {
    RKG_QUEUE              *Q = G->Queues[q];
    volatile CSF_CS_OUTPUT *Cs = Eng->Slots[Slot].CsOut[q];
    ULONG                   Reason;

    if (Q == NULL || Cs == NULL || Q->Iface == NULL || IsListEmpty(&Q->InFlight)) {
      continue;
    }
    Reason = Cs->StatusBlockedReason & CSF_CS_BLOCKED_REASON_MASK;
    GpuLog('E', "sched: CSG %lu suspend stuck (group %u) CS %lu: ring extract %llx insert %llx (live); at the last firmware "
           "refresh: blocked reason %lu (%s), scoreboards %08lx, wait %08lx, req_resource %08lx, sync %llx value %llx, cmd ptr "
           "%llx (at the last off-slot %llx); CS req %08lx ack %08lx", Slot, G->Handle, q, RkgRbOut(Q)->Extract,
           RkgRbIn(Q)->Insert, Reason, RkgCsBlockedName(Reason), (ULONG)Cs->StatusScoreboards, (ULONG)Cs->StatusWait,
           (ULONG)Cs->StatusReqResource, (ULONG64)Cs->StatusWaitSyncPtr,
           ((ULONG64)Cs->StatusWaitSyncValueHi << 32) | Cs->StatusWaitSyncValue, (ULONG64)Cs->StatusCmdPtr, Q->CmdPtrLast,
           (ULONG)Eng->Slots[Slot].CsIn[q]->Req, (ULONG)Cs->Ack);
  }
}

// ---- 测试注入：CSG 挂起确认丢失一次（Parameters\TdrSoftResetFail = 2，缺省 0 = 关） ----------------------------------------
// 同一个开关值 2 另加这一条：固件真确认了也当作没到，请求一直等到上限、按 ESCALATE 升级成终止，走到 RkgCsgSuspStuckNoteLocked
// 的现场判读——停设备时那一类现场（抢占刚从包中途恢复的组，CSG 挂起不应答）。值 1 只有 TDR 的软复位失败（reset.c），
// 值 2 连这一条一起打开，让一次上板从挂起升级一路走到 CRU 硬复位与电源域一段。
// 只在本次设备启动里丢一次（Dev->TdrSoftResetFailUsed，device.c 的 GpuReadTdrSoftResetFailSwitch 在 StartDevice 清）：注入
// 的是"一次挂起确认没来"，不是"此后每一次都不来"。一直丢的话每次抢占都让挂死重现，系统在 TdrLimitTime（60 s）里只给 5 次
// 超时恢复，第 6 次 dxgkrnl 在 TdrIsRecoveryRequired 里直接蓝屏 0x116（Arg3 = 0、Arg4 = 0xD；转储与栈的读法见测试文档），驱动的恢复
// 段再没有机会跑；而且之后那批挂起全都失败，切片判不了"复位之后的提交照常完成"。判定只有这一处；开关缺省 0，正式包里不生效。
// 读开关的那一次在 device.c 的 GpuReadTdrSoftResetFailSwitch（StartDevice 读一次）。SchedLock。
static ULONG64 RkgSuspAckDropLogged;                 // 已写过注入行的那一笔请求（SentAt）；同一笔只写一次
static ULONG64 RkgSuspAckDropAt;                     // 本次设备启动被丢确认的那一笔请求（SentAt）：只有它一直被当作没确认

// 这一笔请求的确认要不要当作没到（SentAt 认请求）。值 2 的开关只在本次设备启动里丢一次：丢过之后进来的新请求照常确认，
// 被丢的那一笔自己继续等上限、升级成终止——否则同一笔请求的下一次判定会把它的确认识破，注入一次都造不出挂死。
static BOOLEAN
RkgSuspAckDropArmed (PGPU_DEVICE Dev, ULONG64 SentAt)
{
  if (Dev == NULL || Dev->TdrSoftResetFail < 2) {
    return FALSE;
  }
  return (!Dev->TdrSoftResetFailUsed || RkgSuspAckDropAt == SentAt) ? TRUE : FALSE;
}

// 一个槽的挂起请求推进一步（SUSPEND 已发出）：看确认，交给 engreset_calc.c 的 RkgErSuspendPlan 判定，再按
// suspack.h 的 RkgSuspStepActs 执行：
//   OK       → 收残留事件（panthor :2339-2342）、解绑（AS 仍然 RkgVmIdle 进 LRU）、按发起方收尾；带作业超时的抢占探测位
//              时各队列重算截止时间（RkgGroupJtProbePassedLocked）。收残留事件时写出 CS_FAULT 的改判 FATAL
//              （suspack.h 的 RkgSuspResidualPlan）；
//   FATAL    → 只终止这个 CSG（不判引擎死）；挂起其实已确认时先解绑、按发起方收尾。挂起在途期间已被事件轮应答掉的
//              CS_FAULT（RkgSuspFaultCsOf）与未应答的一样算（suspack.h 的"挂起在途期间的 CS 故障"），原因是
//              RKG_KILL_SUSPEND_FAULT，不是挂起超时；
//   ESCALATE → 到上限仍未确认：照 panthor_sched_suspend 改为终止这个 CSG（升级前还能跑的组算连带），TERMINATE 也
//              不确认时由杀组路径排复位、组留槽 [参考: ref/linux/panthor/panthor_sched.c:2849-2902]；
//   WAIT / RESET → 不动。
// 上限取 RkgSuspLimitUs：固件确认上限（suspack.h）；带中途抢占位的请求取它与系统抢占窗口内的回报期限的小者；带作业超时
// 的抢占探测位时不超过 RKG_SUSP_PROBE_LIMIT_US（探测不确认即按挂起超时杀组，硬件调度下报 GPU_ENGINE_TIMEOUT）。
// 回报期限取按请求算与按节点 0 上次进展算的晚者（RkgSuspPreemptAnswerUs；render.h 的 RKG_PREEMPT_ANSWER_LIMIT_US
// 与 RKG_PREEMPT_PROGRESS_LIMIT_US），按请求算的一份在这笔请求因 tiler OOM 暂缓过时扣掉暂缓的时长
//（RkgSuspPreemptLimitAfterHold）。返回判定结果。Locked，硬件可用。
static ULONG
RkgCsgSuspendStepLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG64 Now)
{
  RKG_GROUP            *G = Eng->Slots[Slot].Group;
  RKG_CSG_SUSP          Rec = Eng->Slots[Slot].Susp;
  RKG_ER_SUSPEND_INPUT  SIn;
  ULONG                 Want, Acked, Plan, Acts;
  ULONG64               Us = (Now > Rec.SentAt) ? (Now - Rec.SentAt) / 10u : 0u;
  ULONG64               HeldUs = (Rec.HeldAt != 0 && Rec.SentAt > Rec.HeldAt) ? (Rec.SentAt - Rec.HeldAt) / 10u : 0u;
  BOOLEAN               WaitForTdr = FALSE;

  RkgGroupGet(G);                                    // 下面会解绑（放槽引用），日志还要用组
  KeMemoryBarrier();
  Want = Eng->Slots[Slot].In->Req & CSF_CSG_STATE_MASK;
  Acked = ((Eng->Slots[Slot].Out->Ack & CSF_CSG_STATE_MASK) == Want) ? CSF_CSG_STATE_MASK : 0u;   // 与 RkgCsgWaitAcks 同一判法
  if (Acked != 0 && RkgTermAckDropHit(Eng->Dev, Slot, RKG_TERMACK_K_SUSP, Rec.SentAt, TRUE)) {
    // 测试注入（Parameters\TermAckDrop 的 SUSPEND 位）：同一笔挂起请求的每一轮轮询都按没确认算，到上限按 ESCALATE
    // 升级成终止（终止那一步要不要也丢由 TERMINATE 位决定）。只影响判定，不动硬件与接口页。
    Acked = 0;
  }
  if (Acked != 0 && RkgSuspAckDropArmed(Eng->Dev, Rec.SentAt)) {
    // 测试注入：固件已确认（两边的 CSG 状态位相同）也当没确认——不同步状态、不解绑、不收尾，等上限升级成终止。
    // 只影响判定，不动硬件与接口页。丢这一次之后本次设备启动不再丢（Dev->TdrSoftResetFailUsed）：后续挂起照常确认，
    // 一次注入只造一次挂死。
    Acked = 0;
    Eng->Dev->TdrSoftResetFailUsed = TRUE;
    RkgSuspAckDropAt = Rec.SentAt;
    if (RkgSuspAckDropLogged != Rec.SentAt) {
      RkgSuspAckDropLogged = Rec.SentAt;
      GpuLog('W', "sched: fault injection TdrSoftResetFail 2 (Parameters\\TdrSoftResetFail): CSG %u suspend ack %08x req %08x "
             "treated as not arrived (group %u, origin %02lx, %llu us): the request escalates to TERMINATE at its limit "
             "(the stop-device hang reproduced on purpose; this device start's one drop is used up, later suspends are "
             "acknowledged as usual)", Slot, Eng->Slots[Slot].Out->Ack, Eng->Slots[Slot].In->Req,
             G->Handle, Rec.Origin, Us);
    }
  }
  if (Acked != 0) {
    RkgCsgSyncStateLocked(Eng, Slot);                // SUSPEND 确认：置 SUSPENDED、复位各 CS 槽（离开 ACTIVE）
  }
  RtlZeroMemory(&SIn, sizeof(SIn));
  SIn.Status = (Acked != 0) ? STATUS_SUCCESS : STATUS_IO_TIMEOUT;
  SIn.Acked = Acked;
  SIn.State = G->State;
  SIn.Faulted = (Eng->Faulted != 0) ? 1u : 0u;
  SIn.TdrActive = (Eng->Tdr.Active != 0) ? 1u : 0u;
  SIn.WaitedUs = Us;
  SIn.LimitUs = RkgSuspLimitUs(Rec.Origin,
                               RkgSuspPreemptAnswerUs(RkgSuspPreemptLimitAfterHold(RKG_PREEMPT_ANSWER_LIMIT_US, HeldUs),
                                                      Rec.SentAt,
                                                      (ULONG64)InterlockedCompareExchange64(&Eng->Dev->Node0ProgressAt,
                                                                                            0, 0),
                                                      RKG_PREEMPT_PROGRESS_LIMIT_US));
  // 挂起在途期间已被事件轮应答掉的 CS_FAULT 并进判定（未应答的由 RkgCsgScanCsFaultLocked 再并），按规则 1 收组：
  // 所有发起方都并，不只是抢占探测（suspack.h 的"挂起在途期间的 CS 故障"）
  SIn.FaultCs = RkgSuspFaultCsOf(Slot, Rec.SentAt);
  Plan = RkgCsgSuspendPlanLocked(Eng, Slot, &SIn, Rec.Origin, Us);   // FATAL 时已应答 CS 事件并写原因行
  if (Plan == RKG_ER_SUSPEND_OK) {
    ULONG Late;

    RkgCsgProcessIrqLocked(Eng, Slot, FALSE);        // 收残留事件（panthor :2339-2342）
    // 收残留事件时才写出的 CS_FAULT（固件在判定与收取之间翻的位）同样记进了位图：改判 FATAL，探测不判通过。事件已在
    // 上一行应答，组按挂起带故障收掉（下面的解绑、收尾与 RKG_KILL_SUSPEND_FAULT）。
    Late = RkgSuspFaultCsOf(Slot, Rec.SentAt);
    Plan = RkgSuspResidualPlan(Plan, Late);
    if (Plan == RKG_ER_SUSPEND_FATAL) {
      RkgCsgSuspFaultLogLocked(Slot, G, &SIn, Rec.Origin, Late, Us, "written by the residual event pass after the check");
    }
  }
  Acts = RkgSuspStepActs(Plan, G->State);
  if ((Acts & RKG_SUSP_DO_UNBIND) != 0) {
    BOOLEAN ResumeSameSlot = (BOOLEAN)((Rec.Origin & RKG_SUSP_PREEMPT) != 0 && Plan == RKG_ER_SUSPEND_OK);
    ULONG64 SlotGen;

    NT_ASSERT(Slot < RKG_MAX_CSG_SLOTS);
    SlotGen = Eng->CsgSlotGen[Slot];

    RkgGroupUnbindLocked(G);                         // 清记录（PreemptSuspWaits 随之减），AS 仍然 RkgVmIdle 进 LRU
    if (ResumeSameSlot) {
      // 系统抢占（中途抢占）之后这组会带重提交回来，九成还是马上回槽：记下原槽，恢复时优先回去。
      // 槽号不变 = 固件优先级与门铃号不变，离槽这一趟就不必再写一次优先级重排（省一次固件往返；回程的
      // RESUME ack 照付）。解绑之后再置，免得被解绑的清账擦掉。
      G->KeepSlot = (LONG)Slot;
      G->KeepSlotGen = (ULONG)SlotGen;
      // 留在槽上的组照旧按现公式留着：少写一次 EP_REQ 不会出现重复值（离槽组的槽已空），
      // 而一旦写下去（下面这一行），重提交回来时还得再写回来——一次抢占多两次固件往返。
      InterlockedIncrement(&Eng->WStat.ReorderSkips);
    } else {
      RkgSchedFwPrioReorderLocked(Eng, -1);          // 离槽的若是 HIGH，在槽组回现公式 / 重排序
    }
    if (Plan == RKG_ER_SUSPEND_OK) {
      InterlockedIncrement(&Eng->WStat.Suspends);
      RkgSchedNoteSuspendAckLocked(Eng, Us);
      GpuLog('I', "sched: group %u suspended: CSG %u AS %ld, origin %02lx, ack %llu us", G->Handle, Slot, G->Vm->AsId,
             Rec.Origin, Us);
      if (RkgSuspProbePassed(Plan, Rec.Origin) != 0u) {
        RkgGroupJtProbePassedLocked(Eng, G, Slot, Us);   // 作业超时的抢占探测确认、没有故障：各队列重算截止时间
      }
    }
  }
  if ((Acts & RKG_SUSP_DO_REPORT) != 0) {
    RkgCsgSuspReportLocked(Eng, G, &Rec, (Plan == RKG_ER_SUSPEND_OK) ? "suspended"
                                                                     : "suspended with a pending CS fault, group terminated");
  }
  if ((Acts & RKG_SUSP_DO_ESCALATE) != 0) {
    InterlockedIncrement(&Eng->WStat.SuspEscalates);
    InterlockedIncrement(&Eng->WStat.SuspendTimeouts);
    GpuLog('E', "sched: CSG %u suspend request not acked (group %u, origin %02lx, field Ack %08x req %08x, %llu us, limit "
           "%llu us): escalated to terminate this CSG", Slot, G->Handle, Rec.Origin, Eng->Slots[Slot].Out->Ack,
           Eng->Slots[Slot].In->Req, Us, SIn.LimitUs);
    RkgCsgSuspStuckNoteLocked(Eng, Slot, G);         // 发 TERMINATE 之前的现场：判读哪一类卡住（suspack.h）
    if (RkgGroupCanRun(G)) {
      G->Innocent = TRUE;                            // panthor：升级之前还能跑的组算连带，不是肇事者
    }
    if (G->Wddm && Eng->HwSchActive == 0) {
      WaitForTdr = RkgRetireSuspendTimeoutLocked(Eng, G, (BOOLEAN)((Rec.Origin & RKG_SUSP_PREEMPT) != 0));
      if (WaitForTdr) {
        GpuLog('W', "sched: group %u suspend timeout: node 0 fence and preemption reports held for TDR", G->Handle);
      }
    }
    G->Timedout = TRUE;                              // 挂起失败按不能再用处理
  }
  if ((Acts & RKG_SUSP_DO_KILL) != 0) {
    // 软件调度的未完成提交等系统复位；组仍按原规则等待 TERMINATE 确认，确认后才释放槽。上报准备在杀组函数里：硬件
    // 调度下组带硬件上下文时置待作废标记、放锁后报 GPU_ENGINE_TIMEOUT，ResetHwEngine 作废这个硬件上下文，应用收到
    // 设备移除；不置标记时，终止确认后会按"挂起完成"报 SUSPEND_CONTEXT_COMPLETED，应用不知道这批工作已被丢弃（系统
    // 一侧的规则见 docs/external/dxgkrnl/tdr.md 的"作废的上下文"一行）。
    RkgGroupKillExLocked(G, ((Acts & RKG_SUSP_DO_ESCALATE) != 0) ? RKG_KILL_SUSPEND_TIMEOUT : RKG_KILL_SUSPEND_FAULT,
                         WaitForTdr);
  }
  if (Plan == RKG_ER_SUSPEND_OK || Plan == RKG_ER_SUSPEND_FATAL || Plan == RKG_ER_SUSPEND_ESCALATE) {
    RkgSuspFaultClear(Slot);                         // 这一笔请求判完了（确认、致命、超时）：位图清零（解绑时已清过的再清一次无妨）
  }
  RkgGroupPut(G);
  return Plan;
}

// 组离槽之后，它的未完成作业属于被抢占保留的提交时，记一次 mid_suspend：现场冻在挂起缓冲里，等重提交认领后 RESUME
//（那时计 mid_resume）。切退役表与抢占挂起的收尾两处调用。SchedLock。
_Use_decl_annotations_
VOID
RkgGroupNoteMidHeldLocked (PRKG_ENGINE Eng, RKG_GROUP *G)
{
  RkgLockAssertHeld(&Eng->SchedLock);
  if (G->HeldCount != 0 && !G->MidHeld && G->Slot < 0 && G->State == RKG_GROUP_SUSPENDED && RkgGroupHeldInFlight(G)) {
    G->MidHeld = TRUE;
    InterlockedIncrement(&Eng->WStat.MidSuspends);
    GpuLog('I', "preempt: wddm group %u held mid-packet: %lu submission(s) held, in-flight jobs frozen in the suspend buffer until "
           "the resubmission (mid_suspend #%ld)", G->Handle, G->HeldCount, Eng->WStat.MidSuspends);
  }
}

// 推迟的系统挂起（只有 RKG_SUSP_OS 位、还没发出）推进一步，判定在 resvlink.h 的 RkgResvOsSuspendDeferPlan：
//   INACTIVE → 组已不在执行（例如终止没确认、留槽等复位）：清掉系统挂起位并报完成，槽留给正常的收尾路径；
//   RESUMED  → 系统已恢复这个上下文：清位、报完成，组留在槽上；
//   SEND     → 预留区重新可达：发出 SUSPEND，之后按已发出的请求推进；
//   其余     → 继续等。
// 返回 TRUE = 这个槽的推迟请求已结束或已发出。Locked，硬件可用。
static BOOLEAN
RkgSchedOsDeferStepLocked (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Slot)
{
  RKG_CSG_SUSP *S = &Eng->Slots[Slot].Susp;
  RKG_CSG_SUSP  Rec = *S;

  switch (RkgResvOsSuspendDeferPlan((G->State == RKG_GROUP_ACTIVE) ? 1u : 0u,
                                    RkgProcessResvLinked((HANDLE)G->Vm->Process) ? 1u : 0u, G->SuspOsResume ? 1u : 0u)) {
  case RKG_RESV_OSDEFER_INACTIVE:
  case RKG_RESV_OSDEFER_RESUMED:
    S->Origin &= ~RKG_SUSP_OS;
    if (S->Origin == 0) {
      RkgCsgSuspClearLocked(Eng, Slot);
    }
    RkgCsgSuspReportLocked(Eng, G, &Rec, (G->State == RKG_GROUP_ACTIVE) ? "deferred suspend completed by ResumeContext, no "
                           "CSG request was sent, group left on the slot" : "deferred suspend completed: the group is no "
                           "longer running");
    return TRUE;
  case RKG_RESV_OSDEFER_SEND:
    if (!RkgCsgSuspendRequestLocked(Eng, Slot, 0u, TRUE)) {
      return FALSE;                                  // tiler OOM 暂缓：下一轮再判（暂缓的原因行已写）
    }
    GpuLog('I', "hwq: suspend context %p (group %u): CSG %u deferred suspend sent (the reservation is linked again)",
           G->SchedLogContext, G->Handle, Slot);
    return TRUE;
  default:
    return FALSE;
  }
}

// 推进全部槽的挂起请求（原型处有说明）。引擎不在 READY、已判死或硬件不可用时不访问接口页，只数还有请求的槽。
_Use_decl_annotations_
ULONG
RkgSchedSuspendPollLocked (PRKG_ENGINE Eng, ULONG64 *Next)
{
  ULONG64 Now = GpuNow100ns();
  BOOLEAN Usable = (BOOLEAN)(Eng->State == RKGPU_ENGINE_READY && Eng->Faulted == 0 && RkgSchedHwOk(Eng));
  ULONG   Left = 0, s;
  RkgLockAssertHeld(&Eng->SchedLock);

  if (Next != NULL) {
    *Next = 0;
  }
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP    *G = Eng->Slots[s].Group;
    RKG_CSG_SUSP *S = &Eng->Slots[s].Susp;

    switch (RkgSuspPollAct((G != NULL) ? 1u : 0u, S->Origin, S->SentAt, Usable ? 1u : 0u)) {
    case RKG_SUSP_POLL_HOLD:
      Left++;                                        // 复位或停引擎会清槽与记录
      break;
    case RKG_SUSP_POLL_DEFER:
      if (S->HeldAt != 0 && (S->Origin & RKG_SUSP_OS) == 0) {
        // tiler OOM 暂缓的请求：重判，条件解除或到上限时发出。组已不在 ACTIVE（暂缓期间被终止、TERMINATE 还没确认）时不发，
        // 记录留到杀组或复位解绑时清
        if (G->State == RKG_GROUP_ACTIVE) {
          (VOID)RkgCsgSuspendRequestLocked(Eng, s, 0u, TRUE);
        }
      } else {
        (VOID)RkgSchedOsDeferStepLocked(Eng, G, s);  // 推迟的系统挂起（发出时同样先过 tiler OOM 暂缓）
      }
      Left++;                                        // 结束的下一轮不再出现；发出的下一轮按已发出推进
      break;
    case RKG_SUSP_POLL_STEP:
      if (RkgCsgSuspendStepLocked(Eng, s, Now) == RKG_ER_SUSPEND_WAIT) {
        Left++;
      }
      break;
    default:                                         // 槽空或没有请求
      break;
    }
  }
  if (Left != 0 && Next != NULL) {
    *Next = Now + (ULONG64)RKG_CSG_SUSP_POLL_US * 10u;
  }
  return Left;
}

// 组的活全是被中途抢占保留、还没等到重提交认领的（未完成作业全属保留项，各队列待发表头也是保留项），BindWaiting 不放它
// 回槽。认领到其中最早的一项（它的作业在各队列最前面）就放：RESUME 后从挂起处继续；排在它后面、抢占时已上环的保留项会在自己的
// 重提交到来之前跟着执行（报告"风险"一节）——一直扣着的话，VidSch 若先交别的包占满硬件队列，后面的重提交永远进不来。SchedLock。
static BOOLEAN
RkgGroupHeldBlocked (RKG_GROUP *G)
{
  PLIST_ENTRY E;
  ULONG       q;

  if (G->HeldCount == 0) {
    return FALSE;
  }
  for (q = 0; q < G->QueueCount; q++) {
    RKG_QUEUE *Q = G->Queues[q];

    for (E = Q->InFlight.Flink; E != &Q->InFlight; E = E->Flink) {
      RKG_JOB *J = CONTAINING_RECORD(E, RKG_JOB, Link);

      if (J->Track == NULL || !J->Track->Held) {
        return FALSE;
      }
    }
    if (!IsListEmpty(&Q->Pending)) {
      RKG_JOB *J = CONTAINING_RECORD(Q->Pending.Flink, RKG_JOB, Link);

      if (J->Track == NULL || !J->Track->Held) {
        return FALSE;
      }
    }
  }
  return TRUE;
}

// 组当前未完成作业数（冻结计数）。SchedLock。
static ULONG
RkgGroupInFlight (RKG_GROUP *G)
{
  PLIST_ENTRY E;
  ULONG       q, N = 0;

  for (q = 0; q < G->QueueCount; q++) {
    for (E = G->Queues[q]->InFlight.Flink; E != &G->Queues[q]->InFlight; E = E->Flink) {
      N++;
    }
  }
  return N;
}

// ---- 系统挂起单个上下文（SuspendContext / ResumeContext） ----
// 依据：入参与完成中断 [SDK: d3dkmddi.h 的 DXGKARG_SUSPENDCONTEXT、DXGKARGCB_NOTIFY_INTERRUPT_DATA.SuspendContextCompleted]。在槽时在挂起请求记录上置 RKG_SUSP_OS：
// 与换出、抢占共用同一笔 SUSPEND（已在途时并入，不重发）与同一条确认规则（RkgSchedSuspendPollLocked）。DDI 立刻回
// STATUS_PENDING，不被固件拖住；确认、终止或推迟结束时由调度线程解绑、报完成（RkgCsgSuspReportLocked）。
// 挂起过的组带标记（SuspOsSuspended）：调度线程不绑它，直到 ResumeContext 清标记。组不在槽时没有在跑的 CS，固件
// 无从挂起，直接返回成功并置标记。
// 句柄：hContext 是建上下文时系统给的运行时句柄（hwq.c 从驱动句柄解析出来），记进 SuspOsCtx，完成中断带它。
// 完成中断带驱动句柄时，系统在中断级把驱动对象的字段当指针读，整机复位。日志里的上下文写驱动句柄（组上的
// SchedLogContext，与系统调 DDI 时给的句柄相同），另写 rt 一项。
static LONG RkgOsSuspendSends;     // 发了（或并入了）CSG SUSPEND 的次数
static LONG RkgOsSuspendDone;      // 离槽 / 已挂起、直接返回成功的次数
static LONG RkgOsSuspendResumes;   // ResumeContext 的次数
static LONG RkgOsSuspendDefers;    // 预留区不可达、尚未发 CSG SUSPEND 的次数

_Use_decl_annotations_
NTSTATUS
RkgGroupSuspendContext (PRKG_ENGINE Eng, RKG_GROUP *G, HANDLE hContext, ULONG64 Fence)
{
  RKG_HWQ_SUSP_PLAN Plan;
  RKG_CSG_SUSP     *S;
  BOOLEAN           HwOk;
  BOOLEAN           Written;                         // 这一次写了 SUSPEND（tiler OOM 暂缓时为 FALSE）
  ULONG             Slot = 0;
  LONG              Nth;
  NTSTATUS          St = STATUS_SUCCESS;

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  S = RkgGroupSusp(G);
  if (S != NULL) {
    Slot = (ULONG)G->Slot;
  }
  RtlZeroMemory(&Plan, sizeof(Plan));
  (VOID)RkgHwqSuspendPlan((S != NULL) ? 1u : 0u, RkgGroupInFlight(G), (G->SuspOsSuspended != 0) ? 1u : 0u,
                          (S != NULL && (S->Origin & RKG_SUSP_OS) != 0) ? 1u : 0u, &Plan);
  HwOk = RkgSchedHwOk(Eng);
  if (Plan.Action == RKG_HWQ_SUSP_DONE) {
    if (Plan.MarkSuspended != 0) {
      G->SuspOsSuspended = TRUE;
      G->SuspOsCtx = hContext;
      G->SuspOsFence = Fence;
    }
    Nth = InterlockedIncrement(&RkgOsSuspendDone);
    GpuLog('I', "hwq: suspend context %p (group %u): %s (in slot %u, in-flight %u) -> STATUS_SUCCESS (suspend #%ld)",
           G->SchedLogContext, G->Handle, RkgHwqSuspendActionName(Plan.Action), Plan.InSlot, Plan.InFlight, Nth);
  } else if (Plan.Action == RKG_HWQ_SUSP_WAIT) {
    // 系统在上一笔完成前又发了一笔：两笔共用这一次 CSG 挂起，完成中断报较大的栅栏。系统按"报的栅栏等于最近请求的栅栏"
    // 判这次挂起完成，报旧栅栏它会一直等下去。
    ULONG64 Prev = G->SuspOsFence;
    BOOLEAN WasResumed = G->SuspOsResume;

    if (Fence > G->SuspOsFence) {
      G->SuspOsFence = Fence;
    }
    // 上一笔挂起之后系统若调过 ResumeContext，组上记着"完成前已恢复"（SuspOsResume）。这一次又是挂起：最近的请求
    // 是挂起，意图作废，否则在途的那笔确认时组不置挂起标记、随即被绑回槽，而完成中断已告诉系统它挂起了。
    if (Plan.ClearResume != 0) {
      G->SuspOsResume = FALSE;
    }
    St = STATUS_PENDING;
    GpuLog('I', "hwq: suspend context %p (group %u): a suspend is already pending on CSG %u (sent %u, origin %02lx, fence %llu, "
           "now %llu)%s; not resent -> STATUS_PENDING", G->SchedLogContext, G->Handle, Slot, (S->SentAt != 0) ? 1u : 0u,
           S->Origin, Prev, G->SuspOsFence, WasResumed ? ", the resume recorded in between is dropped" : "");
  } else if (!HwOk || Eng->State != RKGPU_ENGINE_READY || Eng->Faulted != 0 || G->State != RKG_GROUP_ACTIVE) {
    // 硬件不在跑、引擎不在 READY 或已判死、组已不是 ACTIVE：发出去也没人 ack（判死时调度线程不处理固件事件）。
    // 按已挂起收，槽交给复位或终止路径收拾。
    G->SuspOsSuspended = TRUE;
    G->SuspOsCtx = hContext;
    G->SuspOsFence = Fence;
    Nth = InterlockedIncrement(&RkgOsSuspendDone);
    GpuLog('W', "hwq: suspend context %p (group %u): engine state %ld, faulted %ld, hw ok %u, group state %u, slot %ld; no CSG "
           "request sent, marked suspended (suspend #%ld)", G->SchedLogContext, G->Handle, Eng->State, Eng->Faulted, HwOk,
           G->State, G->Slot, Nth);
  } else {
    BOOLEAN Joined = (BOOLEAN)(S->SentAt != 0);       // 换出、轮转或抢占已发出 SUSPEND：并入，不重发
    BOOLEAN Send = (BOOLEAN)(Joined || RkgGroupSuspendGateLocked(G, Slot, RKG_RG_CAUSE_OSSUSP) == RKG_RG_SUSPEND);

    G->SuspOsCtx = hContext;
    G->SuspOsFence = Fence;
    G->SuspOsResume = FALSE;
    St = STATUS_PENDING;
    Written = RkgCsgSuspendRequestLocked(Eng, Slot, RKG_SUSP_OS, Send);
    if (Send) {
      Nth = InterlockedIncrement(&RkgOsSuspendSends);
      GpuLog('I', "hwq: suspend context %p (group %u): CSG %u suspend %s (in-flight %u, fence %llu, rt %p, origin %02lx, firmware "
             "limit %llu ms) -> STATUS_PENDING (suspend #%ld)", G->SchedLogContext, G->Handle, Slot,
             Joined ? "joins the request already sent" : (Written ? "sent" : "held around a tiler OOM reply (see the held line)"),
             Plan.InFlight, Fence, hContext, S->Origin, (ULONG64)RKG_CSG_SUSPEND_TIMEOUT_US / 1000u, Nth);
    } else {
      Nth = InterlockedIncrement(&RkgOsSuspendDefers);
      GpuLog('I', "hwq: suspend context %p (group %u): CSG %u suspend deferred (in-flight %u, fence %llu, rt %p): the reservation "
             "is not linked -> STATUS_PENDING (defer #%ld)", G->SchedLogContext, G->Handle, Slot, Plan.InFlight, Fence, hContext,
             Nth);
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  RkgEngineWake(Eng, RKG_WAKE_SUSPEND);              // 调度线程：看确认、重试推迟的挂起，或在 Resume 之后重绑
  return St;
}

// ResumeContext：清挂起标记，叫醒调度线程。系统挂起还没完成时只记"已恢复"意图（SuspOsResume）：完成时调度线程
// 仍然解绑并报完成，但不置挂起标记，下一次绑槽按 RESUME 把组接回运行列表。DDI 不访问硬件、也不等确认。
_Use_decl_annotations_
NTSTATUS
RkgGroupResumeContext (PRKG_ENGINE Eng, RKG_GROUP *G)
{
  RKG_CSG_SUSP *S;
  BOOLEAN       Was;
  BOOLEAN       Pending;
  BOOLEAN       Deferred;
  LONG          Nth;

  RkgLockAcquire(&Eng->SchedLock);
  S = RkgGroupSusp(G);
  Was = G->SuspOsSuspended;
  Pending = (BOOLEAN)(S != NULL && (S->Origin & RKG_SUSP_OS) != 0);
  Deferred = (BOOLEAN)(Pending && S->SentAt == 0);
  G->SuspOsSuspended = FALSE;
  if (Pending) {
    G->SuspOsResume = TRUE;
  } else {
    G->SuspOsCtx = NULL;
    G->SuspOsFence = 0;
  }
  RkgLockRelease(&Eng->SchedLock);
  Nth = InterlockedIncrement(&RkgOsSuspendResumes);
  GpuLog((Was || Pending) ? 'I' : 'D', "hwq: resume context %p (group %u): %s; scheduler thread wakes and rebinds it if it has work "
         "(resume #%ld)", G->SchedLogContext, G->Handle, Pending ? (Deferred ? "deferred suspend marked resumed" :
         "suspend still waiting for the CSG ack, marked resumed") : (Was ? "suspended flag cleared" : "was not suspended"), Nth);
  RkgEngineWake(Eng, RKG_WAKE_SUSPEND);
  return STATUS_SUCCESS;
}


// 按 VM 整组换出腾 AS（Busy = TRUE 兼做 AS 轮转——允许 InFlight 非空 = 冻结，VM 档位 ≤ MaxTier，选连续在槽最久者）。
// 选 VM：它在槽的组**全部**满足换出判据（Wddm、CanRun；Busy = FALSE 还要求各队列 Pending / InFlight 全空，只有全换出 ActiveCnt 才
// 归零、AS 才进 LRU——换所在 VM 还有别的组在槽的组只腾槽不腾 AS）。
// 不选等槽组自己的 VM（它 ActiveCnt = 0——否则 RkgVmActive 走复用路径，BindStart 不会返回 BUSY）。VM 的最近活动 = 它在槽各组
// 各队列 LastProgress 最大值的最大值，取最老（从没跑过 = 0 最优先）；相等取低槽号（同一 VM 重复评估结果不变，不另去重）。
// 换出：给它在槽的组各发一笔挂起请求（发起方 RKG_SUSP_VM，一轮可以多于 1 个，但只针对这一个 VM），发出即返回；各组确认后
// 由 RkgSchedSuspendPollLocked 解绑，全部离槽后 RkgVmIdle 把 ActiveCnt 减到 0、AS 进 LRU，等槽组下一次 RkgVmActive 回收。
// 没有可选的（7 个 VM 都有忙组）→ FALSE。Locked。
static BOOLEAN
RkgSchedEvictVmLocked (PRKG_ENGINE Eng, RKG_VM *WaitVm, BOOLEAN Busy, ULONG MaxTier)
{
  RKG_VM *Best = NULL;
  ULONG64 BestProgress = 0;
  ULONG   BestTier = 0;
  ULONG   Count = 0, FrozenSum = 0;
  ULONG64 T0 = GpuNow100ns(), Slice = (ULONG64)Eng->TimeSliceMs * 10000u;
  ULONG   s, t, q;

  for (s = 0; s < Eng->CsgSlotCount; s++) {          // 选：候选 VM 以它在槽最低槽号的组起评
    RKG_GROUP *G = Eng->Slots[s].Group;
    ULONG64    Progress = 0;
    ULONG64    Start = MAXULONG64;
    ULONG      VmTier = 0;
    BOOLEAN    Eligible = TRUE;

    if (G == NULL || G->Vm == WaitVm) {
      continue;
    }
    for (t = 0; t < Eng->CsgSlotCount && Eligible; t++) {
      RKG_GROUP *H = Eng->Slots[t].Group;

      if (H == NULL || H->Vm != G->Vm) {
        continue;
      }
      // 轮转不换有待应答 OOM 的（同 PickSuspend）；已有挂起请求的组确认后本来就离槽，不另选
      if (!H->Wddm || !RkgGroupCanRun(H) || (Busy && RKG_GX(H)->TilerOom != 0) || Eng->Slots[t].Susp.Origin != 0) {
        Eligible = FALSE;
        break;
      }
      if (RkgGroupSuspendGateLocked(H, t, RKG_RG_CAUSE_SWAP) != RKG_RG_SUSPEND) {
        Eligible = FALSE;                              // 该 VM 的预留区不可达：整组换出的挂起写回会页错误
        break;
      }
      VmTier = max(VmTier, RkgGroupTier(H));           // VM 档位 = 它在槽组的最高档位
      for (q = 0; q < H->QueueCount; q++) {
        RKG_QUEUE *Q = H->Queues[q];

        if (!Busy && (!IsListEmpty(&Q->Pending) || !IsListEmpty(&Q->InFlight))) {
          Eligible = FALSE;
          break;
        }
        if (Q->LastProgress > Progress) {
          Progress = Q->LastProgress;
        }
        if (H->SlotStart < Start) {
          Start = H->SlotStart;                        // VM 连续在槽起点 = 它在槽各组里最早的
        }
      }
    }
    if (Eligible && VmTier <= MaxTier && (!Busy || T0 - Start >= Slice) &&   // AS 轮转同样只换用完时间片的 VM
        (Best == NULL || VmTier < BestTier || (VmTier == BestTier && (Busy ? (Start < BestProgress) : (Progress < BestProgress))))) {
      Best = G->Vm;
      BestProgress = Busy ? Start : Progress;
      BestTier = VmTier;
    }
  }
  if (Best == NULL) {
    return FALSE;
  }
  T0 = GpuNow100ns();                                // 换：逐个发挂起请求，全部确认后 AS 进 LRU
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;
    ULONG      Frozen;

    if (G == NULL || G->Vm != Best) {
      continue;
    }
    Frozen = RkgGroupInFlight(G);                    // 冻结包数（只在轮转时有意义，两路同记）
    FrozenSum += Frozen;
    if ((LONG)Frozen > Eng->WStat.FrozenMax) {
      InterlockedExchange(&Eng->WStat.FrozenMax, (LONG)Frozen);
    }
    RkgCsgSuspendRequestLocked(Eng, s, Busy ? (RKG_SUSP_VM | RKG_SUSP_ROTATE) : RKG_SUSP_VM, TRUE);
    if (Busy) {                                      // 轮转换出的组排到 WddmGroups 链尾（同 RkgSchedRotateLocked）
      RemoveEntryList(&G->WddmLink);
      InsertTailList(&Eng->WddmGroups, &G->WddmLink);
    }
    Count++;
  }
  if (Busy) {                                        // AS 轮转：一次整组换出计 1
    InterlockedIncrement(&Eng->WStat.RotateVms);
    GpuLog('I', "sched: rotate vm %u (process %p) for AS: suspend requested for %u group(s) (tier %u in-slot %llu ms frozen %u), "
           "AS %ld goes to the LRU when they are off the slots", Best->Id, Best->Process, Count, BestTier,
           (T0 - BestProgress) / 10000u, FrozenSum, Best->AsId);
  } else {
    InterlockedIncrement(&Eng->WStat.EvictForAs);
    GpuLog('I', "sched: evict vm %u (process %p) for AS: suspend requested for %u group(s), AS %ld goes to the LRU when they are "
           "off the slots", Best->Id, Best->Process, Count, Best->AsId);
  }
  return TRUE;
}

static BOOLEAN RkgSchedRotateLocked (PRKG_ENGINE Eng, RKG_GROUP *Wait, BOOLEAN ForAs);   // 时间片轮转，实现见下
// 有组等槽且 BindStart 返回 BUSY 时触发（BindWaiting 的 BUSY 分支）。有空槽 = AS 满：按 VM 整组换出腾 AS——腾槽没用。
// 槽满 = 缺槽：先过 AS 门——等槽组的 VM 已有 / 能获得 AS（RkgVmAsAvailable：已有 AS / 空 AS / LRU 可回收）才走空闲换出
// 路径换一个最久空闲的组腾槽；无法获得时腾了槽也绑不上（每轮白换一个组），改为按 VM 换出（槽 + AS
// 一起腾）。以上空闲换出都无解（都在忙 / 没有全空闲 VM）时落到时间片轮转 RkgSchedRotateLocked（允许冻结；本 tick
// 换过就不换）。都不成就仍按推迟处理。挂起请求发出即返回 TRUE，不等确认；已有为腾地方发出、还没确认的请求时不再发，
// 等它确认后的下一轮再绑。Locked。
static BOOLEAN
RkgSchedMakeRoomLocked (PRKG_ENGINE Eng, RKG_GROUP *Wait)
{
  RKG_GROUP *G;
  ULONG      s;

  if (Eng->Faulted != 0) {
    return FALSE;                                    // 本轮前面已判死（别的 ack 超时）：不再发 SUSPEND，避免把根因记成 suspend 超时
  }
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    if (Eng->Slots[s].Group != NULL && (Eng->Slots[s].Susp.Origin & RKG_SUSP_ROOM) != 0) {
      return FALSE;                                  // 上一笔腾地方的挂起还没确认
    }
  }
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    if (Eng->Slots[s].Group == NULL) {               // 有空槽：BUSY 是 AS 满，腾槽没用
      return RkgSchedEvictVmLocked(Eng, Wait->Vm, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH) ||
             RkgSchedRotateLocked(Eng, Wait, TRUE);
    }
  }
  if (!RkgVmAsAvailable(Wait->Vm)) {                 // 门：无法获得 AS——按 VM 换出连槽带 AS 一起腾；没有可换的不白换
    return RkgSchedEvictVmLocked(Eng, Wait->Vm, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH) ||
           RkgSchedRotateLocked(Eng, Wait, TRUE);
  }
  G = RkgSchedPickSuspendLocked(Eng, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);   // 获得 AS：只缺槽，换一个最久空闲的在槽组
  if (G != NULL) {
    RkgCsgSuspendRequestLocked(Eng, (ULONG)G->Slot, RKG_SUSP_SWAP, TRUE);   // 空闲换出路径
    return TRUE;
  }
  return RkgSchedRotateLocked(Eng, Wait, FALSE);            // 没有空闲在槽组（都在忙）→ 时间片轮转换一个忙组
}

// ---- 时间片轮转（panthor 的 tick_work 轮转与挂起同法；panthor 每 10 ms 一次，本驱动缺省 50 ms） ----

// 时间片轮转（MakeRoom 的空闲换出无解时试；触发 = 真有一个等槽组在等，节拍就是主循环的 10 ms 绑槽轮询，不是独立 tick）：每
// tick（TimeSliceMs = 0 关）最多换出一个在槽活跃组（SUSPEND 允许 InFlight 非空 = 冻结，被换出组按空闲换出路径排回、RESUME 后接着
// 运行完冻结作业）。ForAs = FALSE（槽满）：换一个档位 ≤ 等槽组、同档连续在槽最久（SlotStart 最小）的在槽组——高档等槽组能挤低档
// 在槽组，反过来不挤（防 LOW 组把 dwm 的 HIGH 组周期性冻出去）；ForAs = TRUE（AS 满且无全空闲
// VM）：按 VM 整组换。挂起请求与确认规则与换出相同（RkgCsgSuspendRequestLocked / RkgSchedSuspendPollLocked）。Locked。
static BOOLEAN
RkgSchedRotateLocked (PRKG_ENGINE Eng, RKG_GROUP *Wait, BOOLEAN ForAs)
{
  ULONG64   Now = GpuNow100ns();
  ULONG     Tier = RkgGroupTier(Wait), Frozen, Slot;
  RKG_GROUP *V;
  BOOLEAN   Focus = (BOOLEAN)(Eng->FocusYield != 0 && RkgGroupTier(Wait) >= RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);

  if (Eng->TimeSliceMs == 0 || Eng->Faulted != 0 || !RkgSchedHwOk(Eng)) {
    return FALSE;                                     // 关轮转 / 引擎判死：不换
  }
  // 第一次遇到全忙时立即换（RotateDue 初值 0）会让 8 个在槽组瞬时都有 InFlight 时轮转，违反
  // 不该轮转时零变化的要求。因此首次只武装（WaitSince），等槽满一个时间片仍无空闲可换才换；本 tick 已换过（RotateDue）不换。
  // 焦点出现的那一次让出检查只对高档（含 REALTIME）等槽组不看这两道门；低档等槽组仍等时间片。
  if (Wait->WaitSince == 0) {
    Wait->WaitSince = Now;
  }
  if (!Focus && (Now - Wait->WaitSince < (ULONG64)RkgGroupSliceMs(Wait, Eng) * 10000u ||
                 (Eng->RotateDue != 0 && Now < Eng->RotateDue))) {
    return FALSE;
  }
  if (!ForAs) {
    V = RkgSchedPickSuspendLocked(Eng, TRUE, Tier);
    if (V == NULL) {
      return FALSE;                                   // 档位约束下没有可换的在槽组：等自然完成 / VidSch 抢占
    }
    Frozen = RkgGroupInFlight(V);
    Slot = (ULONG)V->Slot;
    if ((LONG)Frozen > Eng->WStat.FrozenMax) { InterlockedExchange(&Eng->WStat.FrozenMax, (LONG)Frozen); }
    RkgCsgSuspendRequestLocked(Eng, Slot, RKG_SUSP_ROTATE, TRUE);
    // 换出组排到 WddmGroups 链尾：等槽组按链序拿槽，不排到链尾时刚换出的低序号组下一 tick 就抢在老等槽组前面
    // 回槽，-Contexts 12 时链尾 3 个组永远轮不到（退役表卡死 → TDR）；排到链尾 = 同档按等槽先后轮转。BindWaiting 正遍历本链：
    // V ≠ 当前项，摘挂只改邻接指针，V 本轮在链尾再被看到一次（等槽、SuspendTried 已置 → deferred）
    RemoveEntryList(&V->WddmLink);
    InsertTailList(&Eng->WddmGroups, &V->WddmLink);
    InterlockedIncrement(&Eng->WStat.Rotates);
    GpuLog('I', "sched: rotate: suspend requested for group %u on CSG %u (AS %ld tier %u in-slot %llu ms frozen %u) for group %u", V->Handle, Slot,
           V->Vm->AsId, RkgGroupTier(V), (Now > V->SlotStart) ? (Now - V->SlotStart) / 10000u : 0, Frozen, Wait->Handle);
  } else if (!RkgSchedEvictVmLocked(Eng, Wait->Vm, TRUE, Tier)) {
    return FALSE;                                     // 没有可整组换出的 VM
  }
  Eng->RotateDue = Now + (ULONG64)Eng->TimeSliceMs * 10000u;   // 一次换出 = 一个时间片用完，下一片从这时起算
  Eng->FocusYield = FALSE;                           // 焦点让出只放行这一轮
  return TRUE;
}

// ---- 槽未满的同槽同档端点饥饿：受控让出（D12-ADV-RT:cts-rtp） ----
// 槽满时间片轮转（上面的 RkgSchedRotateLocked）只在有组等槽时触发；槽未满时同档两个在槽组（如深递归计算组与桌面
// dwm）由固件按静态 FwPrio（同档 = 槽号越小越高）仲裁端点，高 fw prio 组持续持端点会把低 fw prio 组饿到 35 s 误杀。
// 每个调度轮在 BindWaiting 末尾按 jobtimeout.h 的 RkgJobTimeoutFairWaitMs / RkgJobTimeoutFairYieldSlot 纯判定扫一遍：
//  - 只在硬件调度（HwSchActive）下做；槽上至少两个活跃在槽组（都有 InFlight）、等待组在等 RESOURCE 且连续无进展达到
//    公平阈值（缺省 50 ms 时间片时 1000 ms，远小于 5000 ms 作业超时，也不打断 preempt-load 900 ms 的 spin 包）、持端点组
//    连续在槽满自己的时间片且挂起守卫全过时，
//    才给持端点组发一笔 RKG_SUSP_ROTATE 的 SUSPEND（RkgCsgSuspendRequestLocked 已带 tiler OOM 暂缓与挂起门复核）；
//  - 让出后把组排到 WddmGroups 链尾并记 KeepSlot = RKG_JT_KEEP_FAIR_HOLD：它确认离槽后先在槽外留一个时间片
//    （BindWaiting 见标记延后绑回并 10 ms 轮询），等待组在这段时间拿到端点并推进；再绑回时排链尾、尽量落到更高槽号；
//  - 受限频：一次让出占一个引擎时间片（Eng->RotateDue），同档/同组要到下个时间片才可能再被选；
//  - 单活跃组、短作业在阈值内自然完成、或守卫不满足时纯判定返回 -1：零 SUSPEND、零 ENDPOINT_CONFIG、零日志。
// 低档等待组绝不能迫使高档 / 中档组让出由纯判定里的 Victim.Tier <= Waiter.Tier 保证。Locked，硬件可用。
C_ASSERT(RKG_JT_FAIR_SLOTS == RKG_MAX_CSG_SLOTS);
static BOOLEAN
RkgSchedFairYieldLocked (PRKG_ENGINE Eng)
{
  RKG_JT_FAIR_SLOT In[RKG_JT_FAIR_SLOTS];
  ULONG64          Now = GpuNow100ns();
  uint32_t         WaitMs;
  int32_t          Pick;
  ULONG            s, q;
  RKG_GROUP       *V;

  if (Eng->HwSchActive == 0 || Eng->TimeSliceMs == 0 || Eng->Faulted != 0 || !RkgSchedHwOk(Eng) ||
      Eng->CsgSlotCount == 0 || Eng->CsgSlotCount > RKG_JT_FAIR_SLOTS) {
    return FALSE;
  }
  if (Eng->RotateDue != 0 && Now < Eng->RotateDue) {
    return FALSE;                                    // 这一片已经让出过一个组（轮转或公平让出）：受限频
  }
  WaitMs = RkgJobTimeoutFairWaitMs(Eng->TimeSliceMs, Eng->JobTimeoutMs);
  if (WaitMs == 0) {
    return FALSE;
  }
  RtlZeroMemory(In, sizeof In);
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP       *G = Eng->Slots[s].Group;
    RKG_JT_FAIR_SLOT *F = &In[s];
    ULONG64          LastProgress = 0;
    ULONG            InFlightMask = 0;
    uint32_t         ResourceWait = 0;

    if (G == NULL || G->Vm == NULL || !G->Wddm || !RkgGroupCanRun(G) || Eng->Slots[s].Out == NULL) {
      continue;
    }
    for (q = 0; q < G->QueueCount && q < 32u; q++) {
      RKG_QUEUE              *Q = G->Queues[q];
      volatile CSF_CS_OUTPUT *CsOut;

      if (Q == NULL || IsListEmpty(&Q->InFlight)) {
        continue;
      }
      InFlightMask |= 1u << q;
      if (Q->LastProgress > LastProgress) {
        LastProgress = Q->LastProgress;
      }
      CsOut = (q < RKG_MAX_CS_PER_CSG) ? Eng->Slots[s].CsOut[q] : NULL;
      if (CsOut != NULL) {
        KeMemoryBarrier();
        if ((CsOut->StatusBlockedReason & CSF_CS_BLOCKED_REASON_MASK) == RKG_JT_BLOCKED_RESOURCE) {
          ResourceWait = 1;
        }
      }
    }
    if (InFlightMask == 0) {
      continue;                                      // 没有未完成作业的组不参与（只有 1 个活跃组时零流量）
    }
    F->Present = 1;
    F->Tier = RkgGroupTier(G);
    F->FwPrio = G->FwPrio;
    F->InFlight = 1;
    F->ResourceWait = ResourceWait;
    {
      ULONG EpCur;

      KeMemoryBarrier();
      EpCur = Eng->Slots[s].Out->StatusEndpointCurrent;
      F->HoldsEndpoint = RkgJobTimeoutGroupHoldsEndpoint(EpCur, G->ExecQueues, InFlightMask);
    }
    F->SliceTicks = RkgGroupSliceTicks(G, Eng);
    F->RunTicks = (Now > G->SlotStart) ? (Now - G->SlotStart) : 0;
    F->WaitTicks = (LastProgress != 0 && Now > LastProgress) ? (Now - LastProgress) : 0;
    F->SuspendReady = (RkgProcessResvLinked((HANDLE)G->Vm->Process) && Eng->Slots[s].Susp.Origin == 0 &&
                       RKG_GX(G)->TilerOom == 0 && G->StatusUpdateSentAt == 0) ? 1u : 0u;
  }
  Pick = RkgJobTimeoutFairYieldSlot(In, (uint32_t)Eng->CsgSlotCount, (ULONG64)WaitMs * 10000u);
  if (Pick < 0) {
    return FALSE;                                    // 单活跃组 / 阈值内 / 档位或守卫不满足：零固件流量
  }
  V = Eng->Slots[Pick].Group;
  if (V == NULL || RkgGroupSuspendGateLocked(V, (ULONG)Pick, RKG_RG_CAUSE_SWAP) != RKG_RG_SUSPEND) {
    return FALSE;
  }
  V->KeepSlot = RKG_JT_KEEP_FAIR_HOLD;
  (VOID)RkgCsgSuspendRequestLocked(Eng, (ULONG)Pick, RKG_SUSP_ROTATE, TRUE);
  RemoveEntryList(&V->WddmLink);
  InsertTailList(&Eng->WddmGroups, &V->WddmLink);
  InterlockedIncrement(&Eng->WStat.Rotates);
  Eng->RotateDue = Now + (ULONG64)Eng->TimeSliceMs * 10000u;
  GpuLog('I', "sched: fairness yield: suspend requested for group %u on CSG %ld (AS %ld tier %u fw prio %u in-slot %llu ms) "
         "to unblock a starved same/higher-tier group (rotate due %llu)", V->Handle, (LONG)Pick, V->Vm->AsId, RkgGroupTier(V),
         V->FwPrio, (Now > V->SlotStart) ? (Now - V->SlotStart) / 10000u : 0u, (unsigned long long)Eng->RotateDue);
  return TRUE;
}

// ---- 杀组（Locked） -------------------------------------------------------------------------------------------------

// 杀组：在槽且 ACTIVE → req TERMINATE、等 ack 100 ms（超时 → 复位，照 panthor_sched_suspend 手动置
// TERMINATED 并复位 CS 槽）→ 处理残留事件 → 解绑 → 终止后处理。不在槽：只做终止后处理（幂等）。
// 只有固件确认了 TERMINATE（或硬件已不可用、固件不在跑）才当场解绑；TERMINATE 没 ack、或组本来就处在
// 已排复位的非 ACTIVE 状态（状态坏、上一次杀组 ack 超时），组留在槽里（槽引用保住接口页/挂起缓冲/环），等复位②③
// （RkgSchedPreReset）或引擎停止（RkgSchedKillAll）解绑。不变式：内核 BO 只在所属组 TERMINATE 被 ack
// （或复位已做）且解绑之后释放"；panthor 在 csgs_upd_ctx_apply_locked 超时后也不解绑，由复位里的 panthor_sched_suspend 解绑；
// 本文件 RkgGroupBindStartLocked 对 START 没 ack 的组也是同一做法。解绑过早时组引用随即归零，
// 调度线程同一轮的释放链就会在复位之前放掉固件可能还在访问的 MCU 窗口内核 BO。
// Cause 是杀组原因（killplan.h）：终止之前按它做上报准备（submit.c 的 RkgSchedKillReportLocked；硬件调度的待作废标记
// 要在终止确认、按挂起完成收尾之前置上，软件调度的 KillFault 要在作业带错完成之前置上），杀组行写出原因与判定结果。
// 判定是 GPU_ENGINE_TIMEOUT（作废硬件上下文）时，这次收尾里带错退役的作业暂不写进度栅栏（hwq.c 的暂扣表，来源 KILL），
// 等系统调 ResetHwEngine 作废之后丢弃：带错退役在系统看来就是这一笔 DMA 缓冲到头了，当场写栅栏、报完成，系统就先
// 按完成处理排在挂死提交之后的应用 Signal，约 150 ms 之后才作废上下文、置设备出错（开发板实测，组 4111：栅栏 4 → 5、
// 应用读到 1）。软件调度不经这里暂扣：那里第一个带错完成的提交本身报 DMA_PAGE_FAULTED，系统随之置设备出错。
// 终止前后的两段（收已完成的作业、带错退役）都在暂扣里：正常完成的作业按原样写（RkgHwqHoldJob 只扣失败的）。

// ---- 发终止前的收位与终止次序探针 -----------------------------------------------------------------------------------

// 发 TERMINATE 之前把该槽状态域以外的请求位收干净。两份参考实现在离开一个 CSG 槽之前一定取干净（panthor 的
// group_unbind_locked 先跑 sched_process_csg_irq_locked、tick_ctx_init 每轮先做一次 STATUS_UPDATE 往返并等 ack；kbase 的
// cleanup_csg_slot 离槽前先收 SYNC_UPDATE）[参考: ref/linux/panthor/panthor_sched.c 的 group_unbind_locked 与 tick_ctx_init；
// ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c 的 cleanup_csg_slot]。本驱动此前只在
// RkgGroupTerminateLocked 里收过事件位，没有"把 ENDPOINT_CONFIG / STATUS_UPDATE 收成与 ack 相等"这一步。
// 这是按参考实现补齐的前置步骤，**不是已证实的根因**：三次上板超时那一刻 req 与 ack 的 bit4/bit5 都相等（读数见
// engreset.h 的注释），那一刻并没有未应答的请求位。事件位由这里把 ack 抄回 req 应答；EP_CFG / STATUS_UPDATE 是翻位请求，
// host 不能自己应答，只能等固件取走，到上限就带着没收干净的状态继续发终止（不在这里判死、也不多等）。
// 返回 TRUE = 收干净了。判定在 engreset_calc.c 的 RkgErCsgDrainPlan（主机单测编同一份）。Locked，硬件可用。
static BOOLEAN
RkgCsgDrainReqLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG TimeoutMs)
{
  volatile CSF_CSG_INPUT  *In = Eng->Slots[Slot].In;
  volatile CSF_CSG_OUTPUT *Out = Eng->Slots[Slot].Out;
  RKG_ER_CSG_DRAIN_INPUT   D;
  RKG_ER_CSG_DRAIN_OUT     P;
  ULONG64                  T0 = GpuNow100ns();
  ULONG64                  Deadline = T0 + (ULONG64)TimeoutMs * 10000u;
  ULONG                    AckAtEntry;
  ULONG                    Spin = 0;
  char                     Bits[RKG_ER_CSG_BITS_TEXT_MAX];
  BOOLEAN                  Done = FALSE;

  KeMemoryBarrier();
  AckAtEntry = Out->Ack;                             // 发请求之前这一刻的 ack（上板要看的就是这一项）
  RtlZeroMemory(&D, sizeof(D));
  RtlZeroMemory(&P, sizeof(P));
  for (;;) {
    KeMemoryBarrier();
    D.Req = In->Req;
    D.Ack = Out->Ack;
    D.Expired = (GpuNow100ns() > Deadline) ? 1u : 0u;
    (VOID)RkgErCsgDrainPlan(&D, &P);
    if (P.Action != RKG_ER_CSG_DRAIN_ACK_EVT) {
      Done = (BOOLEAN)(P.Action == RKG_ER_CSG_DRAIN_DONE);
      break;
    }
    KeMemoryBarrier();
    In->Req = CsfUpdateReqs(D.Req, D.Ack, P.EvtAck);  // 事件位：ack 那段抄回 req 即应答（同 RkgCsgProcessIrqLocked）
    RkgRingCsgDoorbells(Eng, 1u << Slot);
    if (Spin < 20) {                                 // 同 RkgCsgWaitAcks 的节奏：先忙等，再按 1 ms 睡
      KeStallExecutionProcessor((Spin < 10) ? 1u : 10u);
      Spin++;
    } else {
      RkgCsgAckSleep(Eng);
    }
  }
  (VOID)RkgErCsgUnackedText(D.Req, D.Ack, Bits, RKG_ER_CSG_BITS_TEXT_MAX);
  GpuLog(Done ? 'I' : 'W', "sched: CSG %u terminate pre-request: ack state %u (%s) req %08x ack %08x; drain %s in %llu us, "
         "unacked req bits: %s; status_state %08x, the drain waited up to %u ms",
         Slot, AckAtEntry & CSF_CSG_STATE_MASK, RkgErCsgStateName(AckAtEntry & CSF_CSG_STATE_MASK), D.Req, D.Ack,
         Done ? "clean" : "timed out", (GpuNow100ns() - T0) / 10u, Bits, Out->StatusState, TimeoutMs);
  return Done;
}

// 换槽竞态（8 槽满换槽）：换槽的那一笔 SUSPEND 只写 req 与门铃就走（RkgCsgUpdRingLocked，不等 ack），几十 µs 之内
// DestroyContext 进来终止。那一刻 In->Req 已经是 SUSPEND、Out->Ack 还停在上一个状态（典型 START），只看应答状态的
// 预检查看不到这一笔在途的 SUSPEND，接着写 TERMINATE 会把固件还没取走的那一笔从同一个 req 字里覆盖掉；固件随后把 Ack
// 置成 SUSPEND，重试那一轮对着 ack=SUSPEND 发 TERMINATE，一定等不到应答（板上三处 klog 的签名：
// VID-VKV-ENC:cts-encode、D12-ADV-RT:cts-rtp、VK-RAST-FILL:app-lines，都是 100+20 ms 超时后复位、同引擎八槽连坐）。
// 所以写 TERMINATE 之前先把在途的那一笔等落定：只读 ack，绝不改 req。等之前对着这个槽再写一次门铃（翻位是相对 ack 取
// ~ack，已经待取时写下去不变，重复挂不会把待取的位翻回去）：这一笔可能是换槽那一刻写的，门铃与别处的翻位撞掉时固件
// 看不到。panthor 的 tick_ctx_apply 同样在本轮写新的状态请求之前等上一轮的 ack 全落定，门铃也是照写不误
// [参考: ref/linux/panthor/panthor_sched.c 的 tick_ctx_init 与 tick_ctx_apply]。返回 STATUS_SUCCESS = 落定了。
// 到上限还没落定也不在这里多等、不改 req：调用者照原次序往下走，重试那一轮再按落定后的应答状态先 RESUME。Locked。
static NTSTATUS
RkgCsgWaitStateInFlightLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG TimeoutMs, PULONG64 WaitedUs)
{
  ULONG       Acked = 0;
  ULONG64     T0 = GpuNow100ns();
  NTSTATUS    St;

  RkgRingCsgDoorbells(Eng, 1u << Slot);             // 只挂门铃，不动 req
  St = RkgCsgWaitAcks(Eng, Slot, CSF_CSG_STATE_MASK, T0 + (ULONG64)TimeoutMs * 10000u, &Acked);
  *WaitedUs = (GpuNow100ns() - T0) / 10u;
  return St;
}

// 往一个槽写一次状态请求并等 ack（终止次序探针的每一笔只等 TimeoutMs 毫秒）。
static BOOLEAN
RkgCsgTermSendLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG State, ULONG TimeoutMs)
{
  RKG_CSG_UPD_CTX C;

  RkgCsgUpdInit(&C);
  C.TimeoutMs = TimeoutMs;
  RkgCsgUpdQueue(&C, Slot, State, CSF_CSG_STATE_MASK);
  return (BOOLEAN)NT_SUCCESS(RkgCsgUpdApplyLocked(Eng, &C));
}

// 在槽组发 TERMINATE 并等 ack（RkgGroupKillExLocked 用）。先收这个槽的残留事件：固件在同一个 req 字里还有没应答的
// 请求位时不去做新的状态转换（驱动侧在重排一处已按这条规则避开写 ENDPOINT_CONFIG，见 RkgSchedFwPrioReorderLocked）；
// 开发板实测（本单第一次、`VID-VKV-ENC:cts-encode`）：组的硬件队列一个个拆掉、三次 CS STOP 全部应答之后 0.4 ms 内
// 销毁上下文，TERMINATE 等满 100 ms 也不应答，同引擎八个槽上的组随后全丢。panthor 在 tick_ctx_apply 写状态请求之前
// 对每个槽跑一遍 sched_process_csg_irq_locked，同一次序 [参考: ref/linux/panthor/panthor_sched.c 的 tick 主循环与
// tick_ctx_apply]。
// 超时时按 RkgErCsgAckVerdict 读那一刻的现场（req/ack、两个门铃、status_state、已等 µs、HwOn/IfaceReady/Faulted）；
// 判定是"事件位没取走 / 门铃没被取走 / 门铃取走而状态域没变"一类时，收走事件再发一次（上限 RKG_CSG_ACK_RETRY_MS）：
// 一次终止超时不该直接判死整个引擎。返 STATUS_SUCCESS = 固件确认了；STATUS_IO_TIMEOUT = 都没确认，调用者让组留槽
// 等复位。Locked，硬件可用。
static NTSTATUS
RkgGroupTerminateLocked (PRKG_ENGINE Eng, ULONG Slot, RKG_GROUP *G)
{
  volatile CSF_CSG_INPUT  *In;
  volatile CSF_CSG_OUTPUT *Out;
  RKG_CSG_UPD_CTX          C;
  RKG_ER_CSG_ACK_INPUT     V;
  ULONG64                  T0 = GpuNow100ns();
  ULONG                    Try;
  uint32_t                 Verdict;
  char                     Bits[RKG_ER_CSG_BITS_TEXT_MAX];   // X-T497 term-attempt 的"哪些请求位还没应答"

  (VOID)RkgCsgProcessIrqLocked(Eng, Slot, FALSE);    // 事件先收（含各 CS 的致命/故障，与终止之后的同一段收尾不冲突）
  (VOID)RkgCsgDrainReqLocked(Eng, Slot, RKG_CSG_DRAIN_TIMEOUT_MS);   // 发 TERMINATE 之前先把该槽的非状态请求位收干净
  // 定因（开发板实测，切片 VID-VKV-DEC:cts-video，cts-klog.txt 第 74315～74318 行）：固件在 CSG 的应答
  // 状态停在 SUSPEND 时不接受跳到 TERMINATE——直接发 TERMINATE 等满 100 ms、重发 20 ms 也不应答；先等 STATUS_STATE 的
  // IS_IDLE 再发，20.8 ms 仍不应答；先写 RESUME、等到它的 ack 再发 TERMINATE，194 µs 就应答（同一现场，同一组 5865、
  // 同一槽 2）。所以请求之前看那一刻的应答状态：是 SUSPEND 就先把状态域推回运行。组本来就要被杀，RESUME 与 TERMINATE
  // 之间只有几百 µs，固件在这段里能做的只有把 CSG 从挂起状态接回来；panthor 的 suspend 收尾同样对挂起的槽先恢复
  // [参考: ref/linux/panthor/panthor_sched.c 的 suspend 与 terminate 次序]。
  // 换槽竞态（RkgCsgWaitStateInFlightLocked 的注释）：应答状态之外还要看 req 与 ack 差在哪。状态域在途时（典型
  // Req=SUSPEND、Ack=START）先让那一笔落定，再按落定后的应答状态决定要不要 RESUME。
  In = Eng->Slots[Slot].In;
  Out = Eng->Slots[Slot].Out;
  KeMemoryBarrier();
  if (((In->Req ^ Out->Ack) & CSF_CSG_STATE_MASK) != 0) {
    ULONG64  Waited = 0;
    ULONG    Req0 = In->Req;
    ULONG    Ack0 = Out->Ack;
    NTSTATUS Settled = RkgCsgWaitStateInFlightLocked(Eng, Slot, RKG_CSG_ACK_TIMEOUT_MS, &Waited);

    GpuLog(NT_SUCCESS(Settled) ? 'I' : 'W',
           "sched: CSG %u TERMINATE while a state change was in flight (group %u): state req %s ack %s (req %08x ack %08x), "
           "settled in %llu us: %s; the request is not overwritten until it lands",
           Slot, G->Handle, RkgErCsgStateName(Req0 & CSF_CSG_STATE_MASK), RkgErCsgStateName(Ack0 & CSF_CSG_STATE_MASK),
           Req0, Ack0, Waited, NT_SUCCESS(Settled) ? "yes" : "no");
  }
  for (Try = 0; ; Try++) {
    // 首试与每次重试都先把状态域推到能接 TERMINATE 的位置：应答状态停在 SUSPEND 时固件不接这次转换（上面的定因），
    // 组本来就要被杀，RESUME 只是把 CSG 接回运行态。两个入口：ack 状态就是 SUSPEND；或者 req 状态是 SUSPEND 而在途
    // （上面预检查那一次没落定、或上一轮超时那一刻 req 就是 SUSPEND 而 ack 还停在上一个状态）——后者先等它落定再
    // RESUME。状态域里只要还有 SUSPEND（不论是应答的还是还在途的）都不直接发 TERMINATE：那一笔会被覆盖掉，而固件
    // 随后把它做成 SUSPEND 就再也不接 TERMINATE。RESUME 失败只记一行 W 并照旧发 TERMINATE（不新增判死路径）。
    In = Eng->Slots[Slot].In;
    Out = Eng->Slots[Slot].Out;
    KeMemoryBarrier();
    if (Try != 0 && (In->Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
        (Out->Ack & CSF_CSG_STATE_MASK) != CSF_CSG_STATE_SUSPEND) {
      ULONG64  Waited = 0;
      ULONG    Req0 = In->Req;
      ULONG    Ack0 = Out->Ack;
      NTSTATUS Settled = RkgCsgWaitStateInFlightLocked(Eng, Slot, RKG_CSG_ACK_TIMEOUT_MS, &Waited);

      GpuLog(NT_SUCCESS(Settled) ? 'I' : 'W',
             "sched: CSG %u TERMINATE retry #%u: a SUSPEND was still in flight (group %u): req %08x ack %08x, settled in "
             "%llu us: %s, then RESUME before TERMINATE", Slot, Try, G->Handle, Req0, Ack0, Waited,
             NT_SUCCESS(Settled) ? "yes" : "no");
    }
    KeMemoryBarrier();
    if ((Out->Ack & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND ||
        (In->Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND) {
      ULONG64                R0 = GpuNow100ns();
      BOOLEAN                Resumed;

      Resumed = RkgCsgTermSendLocked(Eng, Slot, CSF_CSG_STATE_RESUME, RKG_CSG_ACK_TIMEOUT_MS);
      GpuLog(Resumed ? 'I' : 'W', "sched: CSG %u TERMINATE on a group parked in SUSPEND (group %u): RESUME %s after %llu us, "
             "then TERMINATE (attempt %u, state req %08x ack %08x)", Slot, G->Handle, Resumed ? "acked" : "not acked",
             (GpuNow100ns() - R0) / 10u, Try + 1u, In->Req, Out->Ack);
    }
    RkgCsgUpdInit(&C);
    C.TimeoutMs = (Try == 0) ? RKG_CSG_ACK_TIMEOUT_MS : RKG_CSG_ACK_RETRY_MS;
    RkgCsgUpdQueue(&C, Slot, CSF_CSG_STATE_TERMINATE, CSF_CSG_STATE_MASK);
    if (NT_SUCCESS(RkgCsgUpdApplyLocked(Eng, &C))) {
      if (Try != 0) {
        GpuLog('I', "sched: CSG %u terminate confirmed on retry #%u (group %u), %llu us after the first attempt",
               Slot, Try, G->Handle, (GpuNow100ns() - T0) / 10u);
      }
      return STATUS_SUCCESS;
    }
    In = Eng->Slots[Slot].In;
    Out = Eng->Slots[Slot].Out;
    RtlZeroMemory(&V, sizeof(V));
    KeMemoryBarrier();
    V.Slot = Slot;
    V.WantState = CSF_CSG_STATE_TERMINATE;
    V.Req = In->Req;
    V.Ack = Out->Ack;
    // 全局门铃的两个页随 interface ready 有效（与 RkgRingCsgDoorbells 的写法相同：写不下去时不动它）
    if (Eng->Dev->Fw.IfaceReady && Eng->Dev->Fw.GlbIn != NULL && Eng->Dev->Fw.GlbOut != NULL) {
      V.DoorbellReq = Eng->Dev->Fw.GlbIn->DoorbellReq;
      V.DoorbellAck = Eng->Dev->Fw.GlbOut->DoorbellAck;
    }
    V.SlotDoorbellReq = In->DoorbellReq;
    V.SlotDoorbellAck = Out->DoorbellAck;
    V.StatusState = Out->StatusState;
    V.HwOn = Eng->Dev->HwOn ? 1u : 0u;
    V.IfaceReady = Eng->Dev->Fw.IfaceReady ? 1u : 0u;
    V.Faulted = (Eng->Faulted != 0) ? 1u : 0u;
    V.WaitedUs = (GpuNow100ns() - T0) / 10u;
    Verdict = RkgErCsgAckVerdict(&V);
    if (Verdict == RKG_ER_CSG_REQ_ACKED &&
        RkgTermAckDropHit(Eng->Dev, Slot, RKG_TERMACK_K_TERM, 0, FALSE)) {
      // 测试注入（Parameters\TermAckDrop）：固件真确认了也按"门铃取走了、状态域没变"判——现场判读与开发板上那两次都
      // 不应答一致（可重发的一类，重发那一次同样丢，最后写超时行、组留槽）。注入只影响判定，不动硬件与接口页。
      Verdict = RKG_ER_CSG_STATE_UNCHANGED;
    }
    if (Verdict == RKG_ER_CSG_REQ_ACKED) {           // 读的那一刻状态域已经是 TERMINATE：按已确认收
      return STATUS_SUCCESS;
    }
    if (Try < RKG_CSG_ACK_RETRIES && RkgErCsgAckRetryable(Verdict)) {
      // 可重试的一类：收走这个槽的事件位（固件做完当前这一笔才会取同一个 req 字里的下一笔），再写一次门铃。
      // 门铃按 req ^ ack 翻位，重发一定与 ack 不同：上一次的翻位若与固件取走的时机撞上而没被看到，这一次能送进去。
      GpuLog('W', "sched: CSG %u terminate request not acked in %u ms (group %u): %s; req %08x ack %08x status_state "
             "%08x doorbell req %08x ack %08x CS doorbell req %08x ack %08x hw on %u iface ready %u faulted %u; clearing "
             "the slot's events and retrying once (%u ms)", Slot, C.TimeoutMs, G->Handle, RkgErCsgAckName(Verdict),
             V.Req, V.Ack, V.StatusState, V.DoorbellReq, V.DoorbellAck, V.SlotDoorbellReq, V.SlotDoorbellAck,
             V.HwOn, V.IfaceReady, V.Faulted, RKG_CSG_ACK_RETRY_MS);
      (VOID)RkgCsgProcessIrqLocked(Eng, Slot, FALSE);
      continue;
    }
    // 长期可判读的那一行：超时那一刻该槽的全量读数。场签名（三份板上的超时都是这一行）：
    // `state req=TERMINATE ack=SUSPEND`、`unacked req bits: STATE req=TERMINATE ack=SUSPEND`、门铃两位相同（已被取走）、
    // `status_state 00000001`（IS_IDLE）——门铃送到了、固件没做这次转换。终止次序按定因写成行为（先 RESUME
    // 再 TERMINATE），不写每种次序的结论行。
    (VOID)RkgErCsgUnackedText(V.Req, V.Ack, Bits, RKG_ER_CSG_BITS_TEXT_MAX);
    GpuLog('I', "X-T497 term-attempt slot=%u group=%u try=%u req %08x ack %08x state req=%s ack=%s unacked req bits: %s; "
           "status_state %08x doorbell %08x/%08x slot doorbell %08x/%08x hw on %u iface ready %u faulted %u",
           Slot, G->Handle, Try + 1u, V.Req, V.Ack, RkgErCsgStateName(V.Req & CSF_CSG_STATE_MASK),
           RkgErCsgStateName(V.Ack & CSF_CSG_STATE_MASK), Bits, V.StatusState, V.DoorbellReq, V.DoorbellAck,
           V.SlotDoorbellReq, V.SlotDoorbellAck, V.HwOn, V.IfaceReady, V.Faulted);
    GpuLog('E', "sched: CSG %u terminate request timed out (group %u): %s, waited %llu us, kept in slot until reset",

           Slot, G->Handle, RkgErCsgAckName(Verdict), V.WaitedUs);
    GpuLog('I', "sched: CSG %u terminate ack detail: req %08x ack %08x status_state %08x; doorbell req %08x ack %08x; "
           "CS doorbell req %08x ack %08x; unacked events %08x; hw on %u iface ready %u faulted %u",
           Slot, V.Req, V.Ack, V.StatusState, V.DoorbellReq, V.DoorbellAck, V.SlotDoorbellReq, V.SlotDoorbellAck,
           (V.Req ^ V.Ack) & RKG_ER_CSG_EVT_MASK, V.HwOn, V.IfaceReady, V.Faulted);
    return STATUS_IO_TIMEOUT;
  }
}

static VOID
RkgGroupKillExLocked (RKG_GROUP *G, RKG_KILL_CAUSE Cause, BOOLEAN WaitForTdr)
{
  PRKG_ENGINE Eng = G->Eng;
  LONG        Slot = G->Slot;
  BOOLEAN     HwOk = RkgSchedHwOk(Eng);
  BOOLEAN     Unbind = (BOOLEAN)!HwOk;               // 固件不在跑：没有谁还会访问组的内核 BO
  ULONG       State0 = G->State;                     // 进来时的状态（终止计数只算从活状态收掉的组）
  UCHAR       Arm0 = G->HwqHoldArm;                  // 收尾之后恢复（正常为 NONE；不覆盖外层已置的来源）
  uint32_t    Report;

  RkgGroupGet(G);                                    // 解绑、作业完成都会放组引用：本函数结束前对象不能进释放链
  if (Slot >= 0) {
    RkgT501SnapSlotLocked(Eng, (ULONG)Slot, G, "kill");   // 现场定位探针：终止前那一刻的槽现场（注入开着才有行）
  }
  Report = RkgSchedKillReportLocked(Eng, G, Cause, WaitForTdr);
  if (Report == RKG_KILL_REPORT_INVALIDATE && Arm0 == RKG_HWQ_HOLD_SRC_NONE) {
    G->HwqHoldArm = RkgHwqHoldArmGroup(G, TRUE, (UCHAR)RKG_HWQ_HOLD_SRC_KILL);   // 刚置上待作废标记：组会被作废
  }
  if (Slot >= 0) {
    RKG_CSG_SUSP Rec = Eng->Slots[Slot].Susp;          // 挂起请求快照：组终止离槽后按发起方收尾（系统挂起报完成）

    if (G->State == RKG_GROUP_ACTIVE && HwOk) {
      if (!NT_SUCCESS(RkgGroupTerminateLocked(Eng, (ULONG)Slot, G))) {
        RkgSchedNoteCsgAckTimeout(Eng, 1u << (ULONG)Slot);   // 这个槽没应答：复位前只跳过它，其余槽照常发终止
        RkgResetRequest(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
      } else {
        Unbind = TRUE;                               // 固件已返回 TERMINATE（ack 的状态域 = TERMINATE）
      }
    }
    RkgGroupTermSyncLocked(Eng, G, HwOk);           // 收残留事件与已完成的作业，复位 CS 槽，置 TERMINATED
    if (Unbind) {
      RkgGroupUnbindLocked(G);
      RkgSchedFwPrioReorderLocked(Eng, -1);            // 离槽的若是 HIGH，在槽组回现公式 / 重排序（函数内自查 HwOk）
      if (Rec.Origin != 0 && HwOk && Eng->Tdr.Active == 0) {
        RkgCsgSuspReportLocked(Eng, G, &Rec, "terminated while its suspend was pending");
      }
    }
    RkgGroupTermPostLocked(G, WaitForTdr);
  } else {
    RkgGroupTermOffSlotLocked(G);                    // 不在槽（含 SUSPENDED）：没有固件状态要收
  }
  G->HwqHoldArm = Arm0;
  // fault-cleanup：这台虚拟机的组被终止时计入所属虚拟机的清理计数（汇总行在 paging.c 的 RkgProcessRelease 写）。
  // 分类与计数只在 paging.c 的 RkgProcessVmNoteGroupTerm 一处：只算从活状态收掉的组，终止后仍在槽上（TERMINATE
  // 未 ack、等复位）计入留槽。组持 VM 引用、VM 持进程引用，进程对象此刻有效。
  (VOID)RkgProcessVmNoteGroupTerm((G->Vm != NULL) ? G->Vm->Process : NULL, State0, (BOOLEAN)(G->Slot >= 0));
  GpuLog('I', "sched: group %u killed (destroyed %u timedout %u fatal_queues %08x) cause %s, report %s", G->Handle,
         G->Destroyed, G->Timedout, G->FatalQueues, RkgKillCauseName(Cause), RkgKillReportName(Report));
  RkgGroupPut(G);
}

_Use_decl_annotations_
VOID
RkgGroupKillLocked (RKG_GROUP *G, RKG_KILL_CAUSE Cause)
{
  RkgLockAssertHeld(&G->Eng->SchedLock);
  RkgGroupKillExLocked(G, Cause, FALSE);
}

// 调度线程每轮：所有在槽组的 CSG/CS 事件（中断位丢了也不会漏，CSG 没事件时只读不写），再把不能再跑的 ACTIVE 组杀掉
// （panthor 在这里排 tick，由 tick 终止它们）。事件轮是测试钩子唯一允许推迟 CS 致命错误的地方；
// 推迟到期的先处理（RkgSchedDeferExpireLocked），不让肇事组一直占槽。
_Use_decl_annotations_
VOID
RkgSchedProcessEventsLocked (PRKG_ENGINE Eng)
{
  ULONG s;
  RkgLockAssertHeld(&Eng->SchedLock);

  RkgSchedDeferExpireLocked(Eng);
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RkgCsgProcessIrqLocked(Eng, s, TRUE);
  }
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G != NULL && Eng->SchedLog != NULL && RkgGroupCanRun(G)) {
      BOOLEAN Pending = FALSE;
      ULONG   q;

      // 没有待发作业时先收完成，能及时写下最后一个作业退完的 IDLE；仍有工作则回到 RUNNING。
      for (q = 0; q < G->QueueCount; q++) {
        if (!IsListEmpty(&G->Queues[q]->Pending)) {
          Pending = TRUE;
        }
      }
      if (!Pending) {
        for (q = 0; q < G->QueueCount; q++) {
          if (!IsListEmpty(&G->Queues[q]->InFlight)) {
            (VOID)RkgQueueCheckCompletionLocked(Eng, G->Queues[q]);
          }
        }
      }
      RkgHwqSchedLogGroupState(Eng, G, RkgGroupHasWorkLocked(G) ? RKG_HWQ_SCHED_LOG_STATE_RUNNING
                                                                : RKG_HWQ_SCHED_LOG_STATE_IDLE);
    }
    if (G != NULL && G->State == RKG_GROUP_ACTIVE && !RkgGroupCanRun(G)) {
      // 不能再运行的原因按组上的标志认（进展计时器只置 Timedout，CS_FATAL 置 Fatal 与 FatalQueues）
      RkgGroupKillLocked(G, RkgKillCauseOfFlags(G->Destroyed ? 1u : 0u, G->Timedout ? 1u : 0u));
    }
  }
}

// 预留区脱链、换出门与页错误三条路径对一个在槽组的处理：取事实交给 resvlink.h 的 RkgResvGroupDecide。Mapped = 预留区此刻
// 在硬件页表里可达（页错误路径不看）。SchedLock。
static RKG_RESV_GROUP_ACT
RkgGroupResvAction (RKG_GROUP *G, uint32_t Cause, BOOLEAN Mapped)
{
  RKG_RESV_GROUP_IN In;

  RtlZeroMemory(&In, sizeof(In));
  In.Cause = Cause;
  In.Active = (G->State == RKG_GROUP_ACTIVE) ? 1u : 0u;
  In.CanRun = RkgGroupCanRun(G) ? 1u : 0u;
  In.Wddm = G->Wddm ? 1u : 0u;
  In.InFlight = RkgGroupInFlight(G);
  In.SuspendReq = RkgGroupSuspRequested(G) ? 1u : 0u;
  In.Mapped = Mapped ? 1u : 0u;
  return RkgResvGroupDecide(&In);
}

// 页错误（RkgSchedHandleMmuFaults，调度线程，不持锁）：该 VM 上在槽组全部队列 FATAL，杀掉。
// 肇事作业已由 RkgHwqFaultPlanFor 在杀组之前选定（CS_FAULT 标错的 → 覆盖取出点的 → 未完成表头），fence 在 F 里，这里不再
// 另选。没有 CS 故障事件时与 panthor 相同，判该组全部队列出错
// [参考: ref/linux/panthor/panthor_sched.c:2135-2144]。只有 MMU 真报了页错误才走这里；预留区脱链走 RkgGroupVmUnlinked，
// 不判出错。
_Use_decl_annotations_
VOID
RkgGroupKillVm (PRKG_ENGINE Eng, RKG_VM *Vm, const RKG_FAULT_INFO *F)
{
  ULONG s;

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G != NULL && G->Vm == Vm && RkgGroupResvAction(G, RKG_RG_CAUSE_FAULT, FALSE) == RKG_RG_FATAL) {
      G->FatalQueues |= (1u << G->QueueCount) - 1;
      G->Fatal = TRUE;
      GpuLog('W', "sched: group %u on faulting VM %u: FATAL_FAULT (faulted fence %u%s)", G->Handle, Vm->Id,
             F->FenceValid ? F->FenceId : 0u, F->FenceValid ? "" : ", no software-scheduled job in flight");
      RkgGroupKillLocked(G, RKG_KILL_PAGE_FAULT);
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
}

// ---- 页错误的处置次序（panthor_mmu_irq_handler :1862） -----------------------------------------------------------------
// 原型与说明在 vmfault.h。vm.c 只读现场、关 AS、写归属与扫描行（vmfault.h 的分段入口），处置次序在这里：
// 门 → 现场扫描第 1 步（各 AS 的子队列现场）→ 读现场、关 AS（AsLock 循环；AS0 的复位请求与 CPU 事件在 vm.c 的循环里）
// → 放门 → 逐个故障 VM：归属行与现场扫描 → 推入记录（Parameters\PushTrace，缺省关；submit.c 的 RkgPushTraceLog）→ 硬件
// 队列归属 → 杀组 → 放引用 → 放现场扫描取的引用。
_Use_decl_annotations_
VOID
RkgSchedHandleMmuFaults (PRKG_ENGINE Eng, ULONG AsBits, RKG_FAULT_INFO *Out, PULONG OutCount)
{
  RKG_VM *Faulted[GPU_AS_COUNT];
  ULONG   FaultIdx[GPU_AS_COUNT];                    // Faulted[i] 对应的 Out[] 下标
  RKG_VM *ScanVm[GPU_AS_COUNT];                      // 现场扫描：各 AS 上出错的 VM（引用；NULL = 不扫描）
  ULONG   ScanNth[GPU_AS_COUNT];                     // 现场扫描：pfscan #n 的 n（0 = 不扫描）
  ULONG   Count;
  ULONG   As;
  ULONG   i;

  *OutCount = 0;
  AsBits &= MMU_INT_FAULT_MASK;                      // bit16..31 是 REQ_COMPLETE，不是故障（panthor_mmu_fault_mask）
  if (AsBits == 0) {
    return;
  }
  RkgHwGateShared(Eng);
  if (!RkgVmFaultHwOk(Eng)) {
    RkgHwGateRelease(Eng);                           // 引擎已停：AS 已全部收回
    return;
  }
  // 现场扫描的第 1 步（Parameters\PfScan，缺省关；关时这一段只清两个数组）：在停用出错的地址空间之前写各队列的现场。
  // 先在 AsLock 下取出错的 VM 并加引用，放掉 AsLock 再读队列现场：读现场要取 SchedLock，而锁序是 SchedLock 在 AsLock 之外。
  RtlZeroMemory(ScanNth, sizeof(ScanNth));
  RkgVmFaultScanVms(Eng, AsBits, ScanVm);
  for (As = 1; As < GPU_AS_COUNT; As++) {
    ULONG64 Va;

    if (ScanVm[As] == NULL) {
      continue;
    }
    ScanNth[As] = RkgVmPfScanClaim(Eng, ScanVm[As], As, &Va);
    if (ScanNth[As] != 0) {
      RkgGroupPfSceneLog(Eng, ScanVm[As], ScanNth[As], As, Va);
    }
  }
  Count = RkgVmFaultsTake(Eng, AsBits, Out, OutCount, Faulted, FaultIdx);
  RkgHwGateRelease(Eng);
  for (i = 0; i < Count; i++) {
    RKG_FAULT_INFO    *F = &Out[FaultIdx[i]];
    RKG_HWQ_FAULT_PLAN Hwq;

    // 归属行与现场扫描的第 2～5 步（vm.c）：在杀组之前、不持锁。现场扫描只在本次第 1 步登记过、且此刻该 AS 上仍是同一个
    // VM 时做
    RkgVmFaultDiag(Eng, Faulted[i], F,
                   (F->As < GPU_AS_COUNT && ScanNth[F->As] != 0 && ScanVm[F->As] == Faulted[i]) ? ScanNth[F->As] : 0);
    // 推入记录（Parameters\PushTrace，缺省关时直接返回）：杀组之前写出页错误前后本 GPU 最近的推入
    RkgPushTraceLog(Eng, F);
    // 页错误归属在杀组之前取得。杀组会把未完成的作业全部退役（RkgJobRetire 摘表），之后再扫描该表就是空的。
    // 候选只限本次要杀的"在槽 ACTIVE"组（见 RkgHwqFaultPlanFor）；软件调度的表头不判给硬件队列。
    if (RkgHwqFaultPlanFor(Eng, F, &Hwq) && Hwq.Kind == RKG_HWQ_FAULT_HWQUEUE) {
      F->HwqProgress = Hwq.Progress;
      F->HwqRtHandle = Hwq.RtHandle;
      F->HwqValid = TRUE;
    }
    // 该 VM 上在槽组 FATAL_FAULT 并杀掉（不持任何锁）；肇事包的 fence 已由上面的归属写进 F
    RkgGroupKillVm(Eng, Faulted[i], F);
    RkgVmPut(Faulted[i]);
  }
  for (As = 1; As < GPU_AS_COUNT; As++) {
    if (ScanVm[As] != NULL) {
      RkgVmPut(ScanVm[As]);                          // 现场扫描第 1 步取的引用：不持锁、PASSIVE
    }
  }
}

// 预留区脱链（分页执行线程）等挂起确认的上限：不能无限等，到这个时刻仍没确认就照常脱链（之后照旧由调度线程
// 按固件上限或抢占的回报期限推进那笔请求）。取按请求算的抢占回报期限再加 100 ms：超时抢占的升级先于这里放弃；
// 轮转抢占按节点进展算的期限可到进展之后 1.7 s（render.h），比这里晚，这时与不带抢占位的挂起一样照常脱链。
// 不随进展期限拉长：分页线程等得越久，分页包离系统的 TdrDelay 越近。
#define RKG_RESV_UNLINK_WAIT_LIMIT_US  (RKG_PREEMPT_ANSWER_LIMIT_US + 100000u)

// 分页执行线程（可能持 PagingLock，不持其它锁）等 Vm（NULL = 全部）上带 Origin 位的挂起请求收尾：每 1 ms 放开锁、
// 推进一次全部请求（RkgSchedSuspendPollLocked），没有这种请求或到 RKG_RESV_UNLINK_WAIT_LIMIT_US 时返回，回还在等的组数。
// 锁序 HwGate 共享 → SchedLock；引擎不在 READY、已判死或硬件不可用时不等（组由复位收）。
static ULONG
RkgGroupSuspWait (PRKG_ENGINE Eng, RKG_VM *Vm, ULONG Origin, ULONG64 T0)
{
  LARGE_INTEGER Delay;
  ULONG         Waiting;

  Delay.QuadPart = -10000;                           // 1 ms
  for (;;) {
    ULONG s;

    RkgHwGateShared(Eng);
    Waiting = 0;
    RkgLockAcquire(&Eng->SchedLock);
    if (Eng->State == RKGPU_ENGINE_READY && Eng->Faulted == 0 && RkgSchedHwOk(Eng)) {
      (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
      for (s = 0; s < Eng->CsgSlotCount; s++) {
        RKG_GROUP *G = Eng->Slots[s].Group;

        if (G != NULL && (Vm == NULL || G->Vm == Vm) && (Eng->Slots[s].Susp.Origin & Origin) != 0) {
          Waiting++;
        }
      }
    }
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    if (Waiting == 0 || (GpuNow100ns() - T0) / 10u >= RKG_RESV_UNLINK_WAIT_LIMIT_US) {
      return Waiting;
    }
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Delay);
  }
}

// 预留区脱链（paging.c 的驱逐钩子，分页执行线程，可能持 PagingLock，不持其它锁）：该 VM 在槽的组按 RkgResvGroupDecide 处理。
// 前提：调用方已清链接位、还没把通向预留区的上级项写成无效（paging.c 的 RkgPgExecUpdate 按 RkgResvUnlinkFirst 排序），
// 预留区这时仍可达，所以按 Mapped = TRUE 判定。挂起时固件把 CS 现场写回该 VM（tiler 堆上下文在预留区里），写无效项之后
// 再挂起就是写入页错误，所以这里要等挂起确认之后才返回：不同于换出与轮转的发出即返回。
// 没有在途作业的组发挂起请求（发起方 RKG_SUSP_UNLINK，确认后离槽，AS 仍然进 LRU），不判出错；之后有作业时由绑槽步骤等预留区
// 重新链接再绑。组已有 SUSPEND 在途（换出、抢占、系统挂起）时并入那一笔、同样等它确认。有在途作业的组留在槽上：GPU 真访问到
// 预留区时 MMU 报页错误，由 RkgGroupKillVm 判出错；它的作业做完之后，换出门（RkgGroupSuspendGateLocked）也不再挂起它。
// 进程退出时 VidMm 先回收用户映射、后调 DestroyContext，走的是没有在途作业这一支，组随后按正常销毁收尾。
// 引擎不在 READY（含整卡 TDR 的清理期）、已判故障或硬件不可用时不发 SUSPEND，组留在槽上由复位或 DestroyContext 收。
// 三个计数：挂起离槽的、因在途作业留槽的、因其它原因留槽或挂起没有在等待上限内完成的。
_Use_decl_annotations_
VOID
RkgGroupVmUnlinked (PRKG_ENGINE Eng, RKG_VM *Vm, PULONG Suspended, PULONG KeptBusy, PULONG KeptOther)
{
  ULONG64 T0 = GpuNow100ns();
  BOOLEAN HwOk;
  ULONG   Sent = 0, Left;
  ULONG   s;

  *Suspended = 0;
  *KeptBusy = 0;
  *KeptOther = 0;
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  HwOk = (BOOLEAN)(Eng->State == RKGPU_ENGINE_READY && Eng->Faulted == 0 && RkgSchedHwOk(Eng));
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP          *G = Eng->Slots[s].Group;
    RKG_RESV_GROUP_ACT  Act;

    if (G == NULL || G->Vm != Vm) {
      continue;
    }
    if (HwOk && RkgSuspInFlight(Eng->Slots[s].Susp.Origin, Eng->Slots[s].Susp.SentAt) != 0u) {
      GpuLog('I', "sched: group %u (vm %u) on CSG %lu: the reservation unlink joins the suspend already sent (origin %02lx) and "
             "waits for its ack", G->Handle, Vm->Id, s, Eng->Slots[s].Susp.Origin);
      RkgCsgSuspendRequestLocked(Eng, s, RKG_SUSP_UNLINK, TRUE);
      Sent++;
      continue;
    }
    Act = RkgGroupResvAction(G, RKG_RG_CAUSE_UNLINK, TRUE);
    if (Act == RKG_RG_SUSPEND && !HwOk) {
      (*KeptOther)++;
      GpuLog('I', "sched: group %u (vm %u) kept on CSG %lu after the reservation unlink: no suspend sent (engine %ld "
             "faulted %ld hw ok %u); the reset or DestroyContext takes it off the slot", G->Handle, Vm->Id, s,
             Eng->State, Eng->Faulted, RkgSchedHwOk(Eng) ? 1u : 0u);
      continue;
    }
    switch (Act) {
    case RKG_RG_SUSPEND:
      RkgCsgSuspendRequestLocked(Eng, s, RKG_SUSP_UNLINK, TRUE);
      Sent++;
      break;
    case RKG_RG_KEEP_BUSY:
      (*KeptBusy)++;
      GpuLog('W', "sched: group %u (vm %u) kept on CSG %lu after the reservation unlink: %lu job(s) in flight; a GPU access to the "
             "reservation raises an MMU fault and the page-fault path marks the group FATAL_FAULT", G->Handle, Vm->Id, s,
             RkgGroupInFlight(G));
      break;
    case RKG_RG_KEEP_OTHER:
      (*KeptOther)++;
      GpuLog('I', "sched: group %u (vm %u) kept on CSG %lu after the reservation unlink: %s (wddm %u, suspend origin %02lx sent "
             "%u)", G->Handle, Vm->Id, s, G->Wddm ? "a deferred suspend request is pending"
                                                 : "not a WDDM group, nothing would bind it again after a suspend",
             G->Wddm ? 1u : 0u, Eng->Slots[s].Susp.Origin, (Eng->Slots[s].Susp.SentAt != 0) ? 1u : 0u);
      break;
    case RKG_RG_KEEP_UNMAPPED:                         // 本函数按 Mapped = TRUE 判定，不会走到；留着防调用顺序被改错
      (*KeptOther)++;
      GpuLog('W', "sched: group %u (vm %u) kept on CSG %lu after the reservation unlink: the reservation is already unreachable, "
             "a suspend would write the CS state into it; DestroyContext terminates the group", G->Handle, Vm->Id, s);
      break;
    default:
      break;                                           // 不是 ACTIVE 或已不能跑：由各自的收尾路径处理
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (Sent == 0) {
    return;
  }
  Left = RkgGroupSuspWait(Eng, Vm, RKG_SUSP_UNLINK, T0);
  *Suspended = Sent - Left;                            // 离槽的（确认，或挂起时发现 CS 故障而终止）
  *KeptOther += Left;
  if (Left != 0) {
    GpuLog('W', "sched: vm %u reservation unlink: %lu group(s) still waiting for the suspend ack after %llu us (limit %u us); "
           "the unlink goes on", Vm->Id, Left, (GpuNow100ns() - T0) / 10u, (ULONG)RKG_RESV_UNLINK_WAIT_LIMIT_US);
  }
}

// 虚拟机强制关闭的整组清理——把该 VM 的全部 WDDM 组终止，不论在不在槽、有没有在途
// 作业，都不等 GPU 自己做完（收不收的判定是 vmpolicy.h 的 RkgPvVmGroupAction）。来宾进程销毁（paging.c 的
// RkgPvVmGuestTeardown）与工作者进程销毁（RkgPvVmWorkerCleanup）调。锁序与 RkgGroupKillVm 相同：HwGate 共享
// （L2）→ SchedLock（L5）。在槽 ACTIVE 组发 TERMINATE 并等 ack（RkgCsgWaitAcks 约 100 ms 上限，超时留槽等复位，
// 计入 RKG_PROCESS.VmGroupsLeft）；不在槽的 CREATED/SUSPENDED 组直接终止；待发与未完成作业带错完成
//（RkgGroupTermPostLocked）。组不从 WddmGroups 摘链：DestroyContext 的 RkgGroupDestroyWddm 摘（IsListEmpty 守卫），
// 组置 Destroyed 后调度线程不再给它绑槽、不再收新作业。终止计数经 RkgGroupKillLocked 落在所属虚拟机的工作者
// 进程对象上（汇总行在 paging.c 的 RkgProcessRelease 写）；本函数那一行的两个本地数按同一分类函数
// （vmpolicy.h 的 RkgPvVmGroupTermKind，输入是杀组前的状态与杀组后是否仍在槽）得出，两处口径相同。
// PASSIVE，调用者不持锁。
_Use_decl_annotations_
VOID
RkgGroupsOfVmTerminate (PRKG_ENGINE Eng, RKG_VM *Vm)
{
  PLIST_ENTRY E;
  ULONG       Term = 0, Left = 0;
  ULONG       State0;
  uint32_t    Kind;

  if (Eng == NULL || Vm == NULL) {
    return;
  }
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  E = Eng->WddmGroups.Flink;
  while (E != &Eng->WddmGroups) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    E = E->Flink;                                    // KillLocked 不改链，先取下一项防将来改动
    if (G->Vm != Vm || RkgPvVmGroupAction((G->Destroyed != FALSE) ? 1u : 0u, G->State, (G->Slot >= 0) ? 1u : 0u,
                                          RkgGroupInFlight(G)) == 0u) {
      continue;                                      // 已终止过 / 不是活状态：跳过
    }
    RkgGroupGet(G);                                  // KillLocked 内部也要引用；这里再持一个防边界
    State0 = G->State;
    G->Destroyed = TRUE;
    RkgGroupKillLocked(G, RKG_KILL_VM_CLOSE);
    Kind = RkgPvVmGroupTermKind(State0, (G->Slot >= 0) ? 1u : 0u);
    if (Kind == RKG_PV_GROUP_TERM_LEFT) {
      Left++;                                        // TERMINATE 未 ack 或留给复位，留槽
    } else if (Kind == RKG_PV_GROUP_TERM_DONE) {
      Term++;
    }
    RkgGroupPut(G);
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (Term != 0 || Left != 0) {
    GpuLog(Left != 0 ? 'W' : 'I', "sched: vm %u cleanup: %lu group(s) terminated, %lu left on slots (terminate not acked, "
           "kept until reset)", Vm->Id, Term, Left);
  }
}

// ---- tiler OOM（调度线程，分配时不持 SchedLock） ----

static LONG RkgOomNoReplyCount;   // 因挂起在途没有回复的 TILER_OOM 次数
static LONG RkgOomTestCount;      // 诊断注入开关发出的挂起请求数
static LONG RkgOomSkipCount;      // 处理时事件已不挂着（或组已不在运行、VM 有过页错误）而跳过的 TILER_OOM 次数
static LONG RkgOomBadStatsCount;  // 固件给的 vt_start/vt_end/frag_end 不合理、按 1/1 申请的次数

// 诊断注入开关 Parameters\OomSuspendTestUs（suspack.h）：返回 0 块之后忙等设定的微秒数，再对这个组请求一次挂起（发起方
// RKG_SUSP_TEST，照样经过 tiler OOM 暂缓），复现回复之后很快到来的系统抢占；确认后组仍然离槽，它还有未完成作业，绑槽步骤随即
// RESUME。组已离槽、不是 ACTIVE、槽上已有挂起请求、引擎不可用或预留区不可达（挂起门）时不发。忙等长于 WDK 对
// KeStallExecutionProcessor 的建议（"typically to less than 50 microseconds"
// [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-kestallexecutionprocessor.md:65]），只在回归切片与排障时
// 打开，缺省关。调度线程，不持锁调用。
static VOID
RkgSchedOomSuspendTest (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Slot)
{
  ULONG   Left = Eng->OomSuspendTestUs;
  BOOLEAN Sent;
  LONG    Nth;

  while (Left != 0) {
    ULONG Step = (Left > 50u) ? 50u : Left;          // 分段忙等，每段不超过 WDK 建议的 50 µs

    KeStallExecutionProcessor(Step);
    Left -= Step;
  }
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  if (G->Slot == (LONG)Slot && Eng->Slots[Slot].Group == G && G->State == RKG_GROUP_ACTIVE &&
      Eng->State == RKGPU_ENGINE_READY && Eng->Faulted == 0 && RkgSchedHwOk(Eng) && Eng->Slots[Slot].Susp.Origin == 0 &&
      RkgGroupSuspendGateLocked(G, Slot, RKG_RG_CAUSE_SWAP) == RKG_RG_SUSPEND) {
    Sent = RkgCsgSuspendRequestLocked(Eng, Slot, RKG_SUSP_TEST, TRUE);
    Nth = InterlockedIncrement(&RkgOomTestCount);
    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('I', "sched: oom suspend test #%ld: group %u CSG %lu SUSPEND requested %lu us after the no-chunk TILER_OOM "
             "reply: %s", Nth, G->Handle, Slot, Eng->OomSuspendTestUs, Sent ? "sent" : "held");
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
}

// group_process_tiler_oom：持锁读 heap 上下文地址与 vt_start/vt_end/frag_end → 放锁分配 chunk → 再持锁写 heap_start/end、
// 应答 TILER_OOM、翻该 CS 的 doorbell_req、写 CSG 门铃寄存器。组已不在槽 → 不处理；分到了却挂不上 → 还回去。
// heap 池：panthor 在 sched->lock 内取 panthor_vm_get_heap_pool(vm, false)，这里在
// 放掉 SchedLock 之后取（RkgVmGetHeapPool 拿 Vm->HeapLock，heap.c 文件头的锁序要求不持 SchedLock）；取不到（VM 没建过
// heap，ENOENT）照 panthor 的 IS_ERR(heaps) → -EINVAL 判该队列 fatal。grow / return_chunk 都用这一个池引用，最后
// RkgHeapPoolPut（panthor 的 out_put_heap_pool）。
// 槽上有已发出、未确认的 SUSPEND 就不回复（suspack.h 的"tiler OOM 回复前后的挂起暂缓"：panthor 与 kbase 在调度锁内等挂起
// 确认，从不在这时回复）；回复时记下时刻、取出点与是不是 0 块，供挂起暂缓判定。
// 与 panthor 不同、照 kbase（mali_kbase_csf.c 的 kbase_queue_oom_event 与 handle_oom_event）的三处，两者不同时照 kbase：
//  1. 读游标时这个 CS 的 TILER_OOM 已不挂着（req 与 ack 的这一位相同）就不处理：挂起再恢复时固件把 ack 置成 req，
//     事件随之视为已应答，固件恢复后堆还不够会重报。不分块、不写 heap_start/end、不写门铃寄存器。
//  2. 组已不在运行（被杀）或它的 VM 有过页错误（vm->unhandled_fault，对应 kbase 的 KCTX_AS_DISABLED_ON_FAULT）也不处理。
//  3. 固件给的游标不合理（frag_end > vt_end 或 vt_end ≥ vt_start）时按 in_flight = pending = 1 仍然申请（JsHeapOomEval），
//     不判队列出错。
static VOID
RkgGroupProcessTilerOom (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Cs)
{
  RKG_HEAP_POOL *Pool = NULL;
  ULONG64        HeapVa = 0;
  ULONG64        NewChunk = 0;
  ULONG          VtStart = 0, VtEnd = 0, FragEnd = 0;
  ULONG          Req = 0, Ack = 0;
  CSF_U32        InFlight = 0, Pending = 0;
  LONG           Slot;
  LONG           TestSlot = -1;                      // 回了 0 块、要按诊断注入开关挂起的槽
  BOOLEAN        Linked = FALSE;
  BOOLEAN        Skip = FALSE;
  NTSTATUS       St;

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Slot = G->Slot;
  if (Slot >= 0 && RkgSchedHwOk(Eng)) {
    volatile CSF_CS_INPUT  *CsIn = Eng->Slots[Slot].CsIn[Cs];
    volatile CSF_CS_OUTPUT *CsOut = Eng->Slots[Slot].CsOut[Cs];

    KeMemoryBarrier();
    Req = CsIn->Req;
    Ack = CsOut->Ack;
    HeapVa = CsOut->HeapAddress;
    VtStart = CsOut->HeapVtStart;
    VtEnd = CsOut->HeapVtEnd;
    FragEnd = CsOut->HeapFragEnd;
    Skip = (BOOLEAN)(((Req ^ Ack) & CSF_CS_TILER_OOM) == 0 || G->State != RKG_GROUP_ACTIVE || G->Vm->UnhandledFault);
    if (!Skip && Cs < G->QueueCount && G->Queues[Cs] != NULL && G->Queues[Cs]->OomDropState != RKG_OOM_DROP_NONE) {
      RKG_QUEUE *Dq = G->Queues[Cs];                 // 诊断：不回复过的 TILER_OOM 回槽之后再报了（suspack.h 的 RkgOomDropStep）
      ULONG64    Now = GpuNow100ns();
      LONG       Nth;

      if (RkgOomDropStepQ(Dq, RKG_OOM_DROP_EV_OOM, Now) == RKG_OOM_DROP_LOG_RERAISED &&
          (Nth = RkgOomDropLogNth(RKG_OOM_DROP_LOG_RERAISED)) != 0) {
        GpuLog('I', "sched: TILER_OOM group %u CSG %ld CS %u raised again %llu us after the one not replied on CSG %ld (back on "
               "CSG %ld, %s, %llu us ago; req %08x ack %08x) (#%ld)", G->Handle, Slot, Cs, (Now - Dq->OomDropAt) / 10u,
               Dq->OomDropSlot, Dq->OomDropBack, RkgOomDropWhere(Dq), (Now - Dq->OomDropBackAt) / 10u, Req, Ack, Nth);
      }
    }
  } else {
    Slot = -1;
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (Slot < 0) {
    // 组已不在槽（空闲换出的全空闲组，或时间片轮转冻结的忙组）：未应答的 TILER_OOM 随解绑作废（Unbind 清 TilerOom 位），
    // 固件在 RESUME 后重跑该作业、堆还不够时**重发** OOM（[参考: ref/linux/panthor/panthor_sched.c:1596-1600] 同口径："We will get a new tiler OOM
    // event when it's scheduled again"）——不丢、也不会误杀。
    return;
  }
  if (Skip) {
    LONG Nth = InterlockedIncrement(&RkgOomSkipCount);

    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('I', "sched: TILER_OOM group %u CSG %ld CS %u not handled: event %s (req %08lx ack %08lx), group state %u, "
             "vm %u page fault %u; no chunk is allocated and nothing is written (#%ld)", G->Handle, Slot, Cs,
             ((Req ^ Ack) & CSF_CS_TILER_OOM) ? "pending" : "already acknowledged", Req, Ack, G->State, G->Vm->Id,
             (ULONG)G->Vm->UnhandledFault, Nth);
    }
    return;
  }

  if (!NT_SUCCESS(RkgVmGetHeapPool(G->Vm, FALSE, &Pool))) {
    Pool = NULL;
    St = STATUS_INVALID_PARAMETER;                   // IS_ERR(heaps) → -EINVAL
  } else {
    if (JsHeapOomEval(VtStart, VtEnd, FragEnd, &InFlight, &Pending) != JS_OK) {
      LONG Nth = InterlockedIncrement(&RkgOomBadStatsCount);

      if (Nth <= 8 || (Nth % 64) == 0) {
        GpuLog('W', "sched: TILER_OOM group %u CSG %ld CS %u: heap statistics out of order (vt_start %u vt_end %u frag_end %u): "
               "asking for a chunk with %u render pass(es) in flight and %u fragment job(s) pending (#%ld)", G->Handle, Slot,
               Cs, VtStart, VtEnd, FragEnd, InFlight, Pending, Nth);
      }
    }
    St = RkgHeapGrow(Pool, HeapVa, InFlight, Pending, &NewChunk);   // 不持锁（heap.c：grow 不得持 SchedLock 等）
  }
  if (!NT_SUCCESS(St) && St != STATUS_INSUFFICIENT_RESOURCES) {
    GpuLog('W', "sched: failed to extend the tiler heap (group %u CS %u heap %016llx, 0x%08x)", G->Handle, Cs, HeapVa, St);
    RkgHwGateShared(Eng);
    RkgLockAcquire(&Eng->SchedLock);
    G->FatalQueues |= 1u << Cs;
    G->Fatal = TRUE;
    // 不在槽的 SUSPENDED 组也可能是轮转冻结的忙组（InFlight 非空）——不收的话冻结作业永远等不到 RESUME，照
    // KillLocked 的不在槽分支收（TERMINATED + 带错完成；空闲换出的全空闲组同走这条，否则只标 Fatal 等下次提交被拒）。
    // 此分支实际到不了、只作防御：SUSPEND（含轮转）只在调度线程发，本函数也在调度线程（submit.c 的 RkgSchedThreadMain），两段持锁
    // 之间组不会被换出；"永远等不到 RESUME"也不成立（Fatal 的冻结组照样被 BindWaiting RESUME，随即被 ProcessEvents 当 !CanRun 杀）。
    // 收掉不是误杀：走到这里是真错（非 ENOMEM），panthor 同样不分在不在槽置 fatal_queues（[参考: ref/linux/panthor/panthor_sched.c:1623-1628]）。
    if ((G->Slot >= 0 && G->State == RKG_GROUP_ACTIVE) || (G->Slot < 0 && G->State == RKG_GROUP_SUSPENDED)) {
      RkgGroupKillLocked(G, RKG_KILL_HEAP_GROW);     // 本函数在主循环放锁之后：硬件调度的补报由杀组函数叫醒的下一轮做
    }
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    if (Pool != NULL) {
      RkgHeapPoolPut(Pool);
    }
    return;
  }
  if (!NT_SUCCESS(St)) {
    NewChunk = 0;                                    // -ENOMEM：回复 0，让固件等片元作业或走用户的异常处理
  }

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Slot = G->Slot;
  if (Slot >= 0 && G->State == RKG_GROUP_ACTIVE && RkgSchedHwOk(Eng)) {
    volatile CSF_CSG_INPUT  *In = Eng->Slots[Slot].In;
    volatile CSF_CSG_OUTPUT *Out = Eng->Slots[Slot].Out;
    volatile CSF_CS_INPUT   *CsIn = Eng->Slots[Slot].CsIn[Cs];
    volatile CSF_CS_OUTPUT  *CsOut = Eng->Slots[Slot].CsOut[Cs];
    RKG_CSG_SUSP            *S = &Eng->Slots[Slot].Susp;
    RKG_QUEUE               *Q = (Cs < G->QueueCount) ? G->Queues[Cs] : NULL;

    // 槽上有暂缓中的挂起（系统挂起之外的发起方）：这次 TILER_OOM 可能正是它等的放行点（固件停在等回复的点上），先按暂缓
    // 规则重判一次。发出去了，下面就按"挂起在途"不回复；还要暂缓就仍然回复。不依赖调度线程一轮里重判与回复的先后。
    if (S->Origin != 0 && S->SentAt == 0 && S->HeldAt != 0 && (S->Origin & RKG_SUSP_OS) == 0) {
      (VOID)RkgCsgSuspendRequestLocked(Eng, (ULONG)Slot, 0u, TRUE);
    }
    if (RkgSuspInFlight(S->Origin, S->SentAt) != 0u) {
      // SUSPEND 在途：不写 heap_start/end、不应答，事件位留着，解绑时作废，RESUME 之后固件再报；分到的块在下面还回堆
      LONG Nth = InterlockedIncrement(&RkgOomNoReplyCount);

      if (Nth <= 8 || (Nth % 64) == 0) {
        GpuLog('I', "sched: TILER_OOM group %u CSG %ld CS %u not replied: a SUSPEND (origin %02lx) is in flight, the event is "
               "dropped with the slot and raised again after the resume (heap %llx vt_start %u vt_end %u frag_end %u; the "
               "new chunk %llx, 0 = none, goes back to the heap; #%ld)", G->Handle, Slot, Cs, S->Origin, HeapVa, VtStart,
               VtEnd, FragEnd, NewChunk, Nth);
      }
      if (Q != NULL) {                               // 诊断：记下这次不回复，跟到回槽之后（suspack.h 的 RkgOomDropStep）
        (VOID)RkgOomDropStepQ(Q, RKG_OOM_DROP_EV_DROP, 0);
        Q->OomDropAt = GpuNow100ns();
        Q->OomDropBackAt = 0;
        Q->OomDropReq = CsIn->Req;
        Q->OomDropAck = CsOut->Ack;
        Q->OomDropSlot = Slot;
        Q->OomDropBack = -1;
      }
    } else {
      // 每次回复写一行：游标、回复的块，以及回复时这个事件是否还挂着（req 与 ack 的 TILER_OOM 位不同）。不挂着说明
      // 这一位是事件应答之前重复记下的，回复落在没有等待的固件上；只记录，不改处理。
      GpuLog('D', "sched: TILER_OOM group %u CSG %ld CS %u: heap %llx vt_start %u vt_end %u frag_end %u (in flight %u, pending "
             "fragment %u) -> reply chunk %llx (0x%08x); event %s when replied (req %08x ack %08x)", G->Handle, Slot, Cs, HeapVa,
             VtStart, VtEnd, FragEnd, InFlight, Pending, NewChunk, St,
             ((CsIn->Req ^ CsOut->Ack) & CSF_CS_TILER_OOM) ? "pending" : "NOT pending", CsIn->Req, CsOut->Ack);
      CsIn->HeapStart = NewChunk;
      CsIn->HeapEnd = NewChunk;
      KeMemoryBarrier();
      CsIn->Req = CsfUpdateReqs(CsIn->Req, CsOut->Ack, CSF_CS_TILER_OOM);
      In->DoorbellReq = CsfToggleReqs(In->DoorbellReq, Out->DoorbellAck, 1u << Cs);
      RkgRingCsgDoorbells(Eng, 1u << (ULONG)Slot);
      if (Q != NULL && Q->Iface != NULL) {
        Q->OomReplyAt = GpuNow100ns();
        Q->OomReplyExtract = RkgRbOut(Q)->Extract;
        Q->OomReplyNull = (BOOLEAN)(NewChunk == 0);
      }
      Linked = TRUE;
      if (NewChunk == 0) {
        TestSlot = Slot;
      }
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (!Linked && NewChunk != 0) {
    (VOID)RkgHeapReturnChunk(Pool, HeapVa, NewChunk);   // NewChunk ≠ 0 说明 grow 成功，Pool 非空
  }
  if (Pool != NULL) {
    RkgHeapPoolPut(Pool);
  }
  if (TestSlot >= 0 && Eng->OomSuspendTestUs != 0) {
    RkgSchedOomSuspendTest(Eng, G, (ULONG)TestSlot);
  }
}

// group_tiler_oom_work：逐槽取走记下的 OOM 位（持组引用），逐个 CS 处理
_Use_decl_annotations_
VOID
RkgSchedTilerOom (PRKG_ENGINE Eng)
{
  ULONG s;

  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = NULL;
    ULONG      Bits = 0;
    ULONG      Cs;

    RkgLockAcquire(&Eng->SchedLock);
    if (Eng->Slots[s].Group != NULL && RKG_GX(Eng->Slots[s].Group)->TilerOom != 0) {
      G = Eng->Slots[s].Group;
      Bits = RKG_GX(G)->TilerOom;
      RKG_GX(G)->TilerOom = 0;
      RkgGroupGet(G);
    }
    RkgLockRelease(&Eng->SchedLock);
    if (G == NULL) {
      continue;
    }
    for (Cs = 0; Cs < RKG_MAX_CS_PER_CSG; Cs++) {
      if (Bits & (1u << Cs)) {
        RkgGroupProcessTilerOom(Eng, G, Cs);
      }
    }
    RkgGroupPut(G);
  }
}

// ---- 引擎停止 / 复位（调用者持 HwGate 独占） -----------------------------------------------------------------------------

// panthor_sched_suspend 的终止路径（静态方案没有 SUSPEND）：SendTerminate 时一次给全部 ACTIVE 槽发 TERMINATE、写门铃寄存器、
// 逐槽等 ack（尽力，不再排复位）；之后不论 ack 与否都按已终止处理：先收已完成的作业，再解绑、未完成/待发作业带错完成。
// Reset：复位③——肇事组保留标志，其余组 TIMEDOUT + INNOCENT，状态 DEAD（等用户 GROUP_DESTROY）。
// ColdLost：可恢复冷路径的入口传 TRUE，给每个旧组置冷丢失标志（判据在 pwrsave_calc.c 的 RkgPsColdLostMark）；
// D3 / 关机 / 停设备 / 移除设备传 FALSE，不置标志。
// 返回值：Reset 时不在槽、组里还有中途抢占保留的提交（随组作废）的组数——RkgSchedPreReset 把它们并进
// "groups lost"；Reset = FALSE 恒 0。
// NoTermMask：这些槽上的在槽组不发 TERMINATE、也不按接口页收尾（复位②③ 只对按槽记了账的槽这样传，见 RkgSchedPreReset）。
// *TermMask / *SkippedMask（可 NULL）：登记了 TERMINATE 的槽号 / 在槽 ACTIVE 但按 NoTermMask 没有发的槽号，只给复位前
// 那两行日志用（哪些槽照常终止、哪些槽留给复位）。
static ULONG
RkgSchedTerminateAllLocked (PRKG_ENGINE Eng, BOOLEAN SendTerminate, ULONG NoTermMask, BOOLEAN Reset, BOOLEAN ColdLost,
                            PULONG TermMask, PULONG AckMask, PULONG SkippedMask)
{
  RKG_CSG_UPD_CTX C;
  BOOLEAN         CulpritKnown = FALSE;
  ULONG           HeldLost = 0;
  ULONG           s;
  PLIST_ENTRY     E;

  RkgCsgUpdInit(&C);
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL || G->State != RKG_GROUP_ACTIVE) {
      continue;
    }
    if ((NoTermMask & (1u << s)) != 0) {
      continue;                                      // 记了账的槽：不发终止，组留给复位收（见本函数下面那一段）
    }
    if (SendTerminate) {
      RkgCsgUpdQueue(&C, s, CSF_CSG_STATE_TERMINATE, CSF_CSG_STATE_MASK);
    }
  }
  // 记了账的槽（NoTermMask）：不发终止，组同样留给复位收——RkgGroupKillExLocked 顶部的不变式是"内核 BO 只在 TERMINATE
  // 被 ack 之后才放"，这里没有 ack 就不能按接口页收尾；复位④ 停固件之后才真正释放。
  // 跳过的槽按"账上有、且这个槽上还挂着组"算，不按 ACTIVE 算：杀组路径自己没等到 ack 时已经把那一组置 TERMINATED
  //（RkgGroupTermSyncLocked 的收尾），组还在槽上但状态已不是 ACTIVE，按状态筛会得到空掩码，复位前那两行就少了后缀。
  if (SkippedMask != NULL) {
    ULONG Sk = 0;

    for (s = 0; s < Eng->CsgSlotCount; s++) {
      if ((NoTermMask & (1u << s)) != 0 && Eng->Slots[s].Group != NULL) {
        Sk |= 1u << s;
      }
    }
    *SkippedMask = Sk;
  }
  if (C.UpdateMask != 0 && !NT_SUCCESS(RkgCsgUpdApplyLocked(Eng, &C))) {
    GpuLog('W', "sched: CSG terminate not acked on slots %02lx (escalated to %s)", C.TimedoutMask, Reset ? "reset" : "stop");
  }
  if (TermMask != NULL) {
    *TermMask = C.UpdateMask;
  }
  if (AckMask != NULL) {
    *AckMask = C.UpdateMask & ~C.TimedoutMask;      // 发出终止并拿到固件确认的槽（X-T501 的 terminated 用）
  }
  if (Reset) {
    // 判主因的规则与单引擎复位相同（RkgGroupResetVerdictLocked）：这一批里有没有复位前已置 Timedout / Fatal 的组，
    // 以及驱动先杀、带 PendInvalidate 等本次复位作废的真凶
    for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
      RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

      if (G->State != RKG_GROUP_DEAD &&
          RkgErCulpritMark(G->Timedout ? 1u : 0u, G->Fatal ? 1u : 0u, G->FatalQueues,
                           (G->PendInvalidate != 0) ? 1u : 0u) != 0) {
        CulpritKnown = TRUE;
        break;
      }
    }
  }
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL) {
      continue;
    }
    RkgGroupGet(G);
    // 按槽收尾：发了终止（或固件不在跑）时才访问接口页收残留事件、复位 CS 槽；没有 ack 的槽留给复位收。
    RkgGroupTermSyncLocked(Eng, G, (BOOLEAN)(SendTerminate && (NoTermMask & (1u << s)) == 0));
    if (Reset) {
      ULONG InFlight = RkgGroupInFlight(G);          // 只进日志：主因由复位前已置的标记认

      RkgGroupResetVerdictLocked(G, CulpritKnown);
      G->State = RKG_GROUP_DEAD;
      GpuLog('W', "sched: pre-reset group %u CSG %u: %s (timedout %u fatal 0x%x innocent %u, in-flight %u, terminate %u)",
             G->Handle, s,
             (G->Fatal || G->FatalQueues != 0) ? "fatal" : (G->Innocent ? "innocent" : "culprit"),
             G->Timedout ? 1u : 0u, G->FatalQueues, G->Innocent ? 1u : 0u, InFlight, ((C.UpdateMask >> s) & 1u) ? 1u : 0u);
      // 整机超时恢复的归属——采集第一个肇事（Innocent = 0，含 fatal）组的快照进
      // Eng->Tdr.Vm，RkgDxgkResetFromTimeout 的 "done" 行读它。本 DDI 同步调 PreReset，读到的是自己这一轮抓的；
      // TDR 入口已清零，内部复位（reset.c 也经这里写）不会把旧值带进下一轮。宿主进程 Attr = 0，"done" 行与起点
      // 与不带归属的行格式相同。这条路径不计数：页错误行与作业超时行已各带各的计数。SchedLock（KMUTEX）下解引用安全。
      if (!G->Innocent && Eng->Tdr.Vm.Attr == 0u) {
        RkgProcessVmAttr((G->Vm != NULL) ? G->Vm->Process : NULL, &Eng->Tdr.Vm, NULL);
      }
    }
    // 可恢复冷路径的旧组置冷丢失标志（终止前判，DEAD 组不置）；温路径与 PnP 停止不进来
    if (RkgPsColdLostMark(ColdLost ? 1u : 0u, G->State, G->Destroyed ? 1u : 0u) == RKG_PS_COLD_MARK) {
      G->ColdLost = TRUE;
      GpuLog('I', "sched: group %u marked cold lost (state %u): its context state went away with the cold power cycle", G->Handle,
             G->State);
    }
    RkgGroupUnbindLocked(G);
    RkgGroupTermPostLocked(G, FALSE);
    RkgGroupPut(G);
  }
  // Reset 时补收不在槽的 CREATED / SUSPENDED 组——它们压退役表的作业随后在
  // RestartFromTimeout 里由 RkgRetireTdrRestart 当完成报出，留着会在 Restart 后绑槽 / RESUME 去跑 VidSch 早已当完成的过期作业（此时进程可能正在拆映射）。置 DEAD + 带错完成，
  // 与在槽组同款；不在槽 = 没有未完成作业，照无辜标。
  // 引擎停止（KillAll，Reset = FALSE；StopDevice / D3 走 device.c GpuTeardownLocked → RkgEngineForceStop
  // 到这里，D3 不销毁上下文）也收不在槽的 CREATED / SUSPENDED 组：留着的话 D0 后 SUSPENDED 组会拿旧挂起缓冲在重载的固件上
  // RESUME，同一次 D3 后有的上下文死、有的活。置 TERMINATED 与 KillAll 收在槽组同款（只有 Reset 才置 DEAD），Pending 作业带错
  // 完成：三条拆除路径（StopDevice / D3 / TDR）结果一致——拆除前存在的组全部失效，D0 / 引擎 START 后新建的上下文正常。
  {
    for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
      RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
      ULONG      Prev;

      if (G->Slot >= 0 || (G->State != RKG_GROUP_CREATED && G->State != RKG_GROUP_SUSPENDED)) {
        continue;                                    // 在槽组上面已收；已 TERMINATED / DEAD 的跳过（不重复完成）
      }
      RkgGroupGet(G);
      Prev = G->State;
      if (Reset) {
        RkgGroupResetVerdictLocked(G, CulpritKnown);
        G->State = RKG_GROUP_DEAD;
        if (G->HeldCount != 0) {
          // 中途抢占挂起时保留了提交、复位时随组作废（下面 RkgGroupTermPostLocked 放掉）的组，丢的是已交给
          // GPU 的活，与在槽组同算"groups lost"，打与在槽组同格式的逐组行。标签：held-mid-packet = 未完成作业冻在挂起缓冲里
          //（MidHeld；挂死时 VidSch 先发抢占再复位，肇事组就落在这里，等同在槽的 culprit）；held-unstarted = 只扣着没开始的提交。
          // 只改日志与计数：标志、终止、带错完成、fence 上报与其他不在槽组同款。
          HeldLost++;
          GpuLog('W', "sched: pre-reset group %u off slot (was %s): %s (timedout %u fatal 0x%x innocent %u, in-flight %u, terminate 0, "
                 "held %lu)", G->Handle, (Prev == RKG_GROUP_SUSPENDED) ? "suspended" : "created",
                 G->MidHeld ? "held-mid-packet" : "held-unstarted", G->Timedout ? 1u : 0u, G->FatalQueues,
                 G->Innocent ? 1u : 0u, RkgGroupInFlight(G), G->HeldCount);
        } else {
          GpuLog('W', "sched: pre-reset group %u not on a slot (was %s): dead, pending jobs completed with error", G->Handle,
                 (Prev == RKG_GROUP_SUSPENDED) ? "suspended" : "created");
        }
      } else {
        G->State = RKG_GROUP_TERMINATED;
        InterlockedIncrement(&Eng->WStat.StopOffslot);
        GpuLog('W', "sched: engine stop group %u not on a slot (was %s): terminated, pending jobs completed with error", G->Handle,
               (Prev == RKG_GROUP_SUSPENDED) ? "suspended" : "created");
      }
      if (RkgPsColdLostMark(ColdLost ? 1u : 0u, G->State, G->Destroyed ? 1u : 0u) == RKG_PS_COLD_MARK) {
        G->ColdLost = TRUE;
        GpuLog('I', "sched: group %u off slot marked cold lost (state %u): its context state went away with the cold power cycle",
               G->Handle, G->State);
      }
      RkgGroupTermPostLocked(G, FALSE);              // 幂等（队列已空时不动作）；与 RkgGroupDestroyWddm 的重复收场不冲突
      RkgGroupPut(G);
    }
  }
  // 终止后处理为等重提交而留下的保留项（带页错误，见 RkgGroupTermPostLocked）与组上记给下一次提交的页错误在这里一并
  // 放掉：整卡复位时系统把全部已提交的号当完成，引擎停止与冷重装后旧上下文不再提交，这些故障没有可报的号，只写日志。
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
    PCSTR      Why = Reset ? "adapter reset" : (ColdLost ? "cold power cycle" : "engine stop");

    if (G->HeldCount != 0) {
      RkgGroupHeldDropLocked(Eng, G, 'W', Why);
    }
    RkgGroupPfNextDropLocked(G, Why);
  }
  return HeldLost;
}

// 引擎停止（engine.c，持 CtlLock + HwGate 独占；调度线程可能卡在 HwGate 共享上，所以这里不等它）
_Use_decl_annotations_
VOID
RkgSchedKillAll (PRKG_ENGINE Eng, BOOLEAN ColdLost)
{
  LONG Used = Eng->CsgSlotsUsed;

  // 引擎停止时收回 fault 状态——引擎 OFF 后没有等 TDR 一说；下次 START 是全新引擎
  //（engine.c 的 START 清 ResetPending 同口径）。
  if (InterlockedExchange(&Eng->Faulted, 0) != 0) {
    GpuLog('I', "sched: engine fault flag cleared by the engine stop");
  }
  RkgLockAcquire(&Eng->SchedLock);
  if (RkgDeferFatalEng == Eng) {                       // 设备停止清掉测试钩子的设定
    RkgDeferFatal.Armed = 0;
    RkgDeferFatal.Active = 0;
  }
  (VOID)RkgSchedTerminateAllLocked(Eng, RkgSchedHwOk(Eng), 0, FALSE, ColdLost, NULL, NULL, NULL);
  Eng->CsgAckTimeoutMask = 0;                          // 引擎停止：按槽记的 ack 超时账跟着这一次故障一起清
  RkgLockRelease(&Eng->SchedLock);
  // 冷停释放 SchedLock 之后立即推进退役表，让丢掉的 fence 当场报出冷丢失故障，不和之后的普通完成倒序
  if (ColdLost) {
    RkgRetireAdvance(Eng->Dev);
  }
  if (Used != 0) {
    GpuLog('I', "sched: engine stop: %ld groups terminated", Used);
  }
}

// 复位②③（reset.c，调度线程持 CtlLock + HwGate 独占）：只有确认"整个固件不响应"的原因（ping 超时、MCU 页错误）才对
// 全部槽都不发 TERMINATE。CSG 应答超时不同：它只说明**一个（或几个）槽**的一次请求没应答，同引擎其余槽在那之前之后都
// 还在正常应答（开发板读数：同一个槽 0.8 ms 前 3 次 CS STOP 都应答）——那些槽照常发 TERMINATE、按固件确认收尾，
// 只有记了账的槽留给复位收。没有按槽记账的原因 2（固件回了坏状态之类）仍按整个固件无响应处理。
// 解绑也在这里做（VM ActiveCnt 正常减），复位⑤ RkgVmReleaseAllAs(FALSE) 再收回 AS。
_Use_decl_annotations_
VOID
RkgSchedPreReset (PRKG_ENGINE Eng, ULONG Reason)
{
  BOOLEAN Responsive = (BOOLEAN)(Reason != RKGPU_RESET_PING_TIMEOUT && Reason != RKGPU_RESET_MCU_FAULT);
  BOOLEAN HwOk = RkgSchedHwOk(Eng);
  BOOLEAN BySlot = FALSE;                            // 原因 2 且有按槽的账：后缀点名掩码
  CHAR    Note[96] = {0};
  LONG    Used = Eng->CsgSlotsUsed;
  ULONG   NoTerm = 0;
  ULONG   Term = 0;
  ULONG   Acked = 0;
  ULONG   Skipped = 0;
  ULONG   Held;

  RkgLockAcquire(&Eng->SchedLock);
  if (RkgDeferFatalEng == Eng) {                       // 整卡复位清掉测试钩子的设定
    RkgDeferFatal.Armed = 0;
    RkgDeferFatal.Active = 0;
  }
  if (!Responsive) {
    NoTerm = ~0u;                                      // 固件不响应：一个槽都不发（发了也白等 100 ms）
  } else if (Reason == RKGPU_RESET_CSG_ACK_TIMEOUT) {
    NoTerm = Eng->CsgAckTimeoutMask;                   // 只跳过记了账的那几个槽
    if ((NoTerm & ((1u << Eng->CsgSlotCount) - 1u)) == 0) {
      NoTerm = ~0u;                                    // 没有按槽的账：仍按整个固件无响应处理（保守：没有可信的台账就不发）
    } else {
      BySlot = TRUE;
    }
  }
  // 注入已经把要造的那一次故障造出来了：从这里起不再丢确认——复位②③ 自己发的终止照常按固件确认收尾，
  // 切片才判得了"其余槽照常终止"。
  if (Eng->Dev != NULL && Eng->Dev->TermAckDrop != 0 && !Eng->Dev->TermAckDropUsed) {
    Eng->Dev->TermAckDropUsed = TRUE;
    GpuLog('W', "sched: fault injection TermAckDrop (Parameters\\\\TermAckDrop value 0x%08lx) used up by this reset: the "
           "TERMINATEs this reset sends are acknowledged as usual (delete the value and restart the GPU device to recover)",
           (ULONG)Eng->Dev->TermAckDrop);
  }
  RkgT501Out.Reason = Reason;
  RkgT501Out.StartUs = GpuNow100ns();
  Held = RkgSchedTerminateAllLocked(Eng, (BOOLEAN)(HwOk && NoTerm != ~0u), NoTerm, TRUE, FALSE, &Term, &Acked, &Skipped);
  RkgT501Out.Lost = Used + (LONG)Held;
  RkgT501Out.Terminated = (ULONG)RkgPopcount64(Acked);
  Eng->CsgAckTimeoutMask = 0;                          // 这一次故障的账用掉了
  RkgLockRelease(&Eng->SchedLock);
  // 复位前那两行日志的后缀按**原因**分，不按"发了几个终止"分：
  //   原因 2 且有按槽的账（BySlot）→ 点名掩码（"哪几个槽没应答"），不论这一次发没发：账覆盖了全部在槽槽时
  //     也不能写成"固件无响应"（那一句是整个固件都不在的结论）；HwOk 为假时同理。
  //   其余（原因 1、6，以及没有按槽账的原因 2）→ 一个槽都没发，后缀是固件无响应；这两行的开发板
  //     切片按后缀字面判（`term-ack-drop` 用 absent 排除它）。
  if (BySlot && Skipped != 0) {
    (VOID)RtlStringCbPrintfA(Note, sizeof(Note), " (no terminate on CSG mask 0x%02lx: CSG ack timeout, left to the reset)",
                             Skipped & ((1u << Eng->CsgSlotCount) - 1u));
  } else if (!BySlot && NoTerm == ~0u) {
    (VOID)RtlStringCbCopyA(Note, sizeof(Note), " (no terminate: FW unresponsive)");
  }
  if (Held == 0) {                                   // 没有保留工作的不在槽组
    GpuLog('W', "sched: pre-reset (reason %u): %ld groups lost%s", Reason, Used, Note);
  } else {                                           // 在槽组与保留工作随组作废的不在槽组
    GpuLog('W', "sched: pre-reset (reason %u): %ld groups lost (%ld on a slot + %lu off slot with held work)%s", Reason,
           Used + (LONG)Held, Used, Held, Note);
  }
}

// 复位⑦：原在槽组已在 RkgSchedPreReset 里清槽并置 DEAD；这里只最后处理（仍有占着的槽就按 DEAD 收掉，不访问硬件）
_Use_decl_annotations_
VOID
RkgSchedPostReset (PRKG_ENGINE Eng, BOOLEAN Failed)
{
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedTerminateAllLocked(Eng, FALSE, 0, TRUE, FALSE, NULL, NULL, NULL);   // 最后处理；保留工作的不在槽组已在 PreReset 计数并置 DEAD
  RkgLockRelease(&Eng->SchedLock);
  GpuLog('I', "sched: post-reset (%s)", Failed ? "failed" : "ok");
  // 注入矩阵的汇总行（X-T501）：注入真的命中过才写，一行一个场景，场景键 = 加上去的那一个开关值。
  // 应用侧另有一行同键的 desktop_ok=（切片那一步的 stdout），两行按 scenario= 对上。
  if (RkgT501Out.Value != 0) {
    CHAR KindText[24];

    RkgTermAckDropKindText(RkgT501Out.Kinds, KindText, sizeof(KindText));
    RkgT501Out.ResetMs = (RkgT501Out.StartUs != 0) ? (ULONG)((GpuNow100ns() - RkgT501Out.StartUs) / 10000u) : 0u;
    GpuLog('I', "X-T501 scenario=0x%08lx mask=0x%02lx kind=%s attempt=%lu reason=%lu lost=%ld terminated=%lu reset_ms=%lu "
           "reset_failed=%u", RkgT501Out.Value, RkgT501Out.Mask & ((1u << Eng->CsgSlotCount) - 1u), KindText,
           RkgT501Out.Attempt, RkgT501Out.Reason, RkgT501Out.Lost, RkgT501Out.Terminated, RkgT501Out.ResetMs, Failed ? 1u : 0u);
    // 一次注入只写一行：同一次设备启动里之后与注入无关的复位不再带着上一轮的掩码与类型重写一遍。
    RtlZeroMemory(&RkgT501Out, sizeof(RkgT501Out));
  }
  if (!Failed) {
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);
  }
}

// ---- 绑槽启动 ---------------------------------------------------------------------------------------------------------

// 组要回的槽：某条队列挂起在途时不回复过 TILER_OOM、还没回过槽（RKG_OOM_DROP_OFF）时是当时所在的槽，否则 -1
//（规则与开发板读数见 suspack.h 的 RkgOomDropPickSlot）。SchedLock。
static LONG
RkgOomDropOwnSlot (const RKG_GROUP *G)
{
  ULONG i;

  for (i = 0; i < G->QueueCount; i++) {
    const RKG_QUEUE *Q = G->Queues[i];

    if (Q != NULL && Q->OomDropState == RKG_OOM_DROP_OFF && Q->OomDropSlot >= 0) {
      return Q->OomDropSlot;
    }
  }
  return -1;
}

// 其他离槽组（挂起着、没销毁）要回的槽的位图；*Holder 回要回槽 Of 的组的编号（没有时 0），只用于日志。SchedLock。
static ULONG
RkgOomDropReservedLocked (PRKG_ENGINE Eng, const RKG_GROUP *Self, LONG Of, PULONG Holder)
{
  PLIST_ENTRY E;
  ULONG       Mask = 0;

  *Holder = 0;
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *H = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
    LONG       Own;

    if (H == Self || H->Slot >= 0 || H->State != RKG_GROUP_SUSPENDED || H->Destroyed) {
      continue;
    }
    Own = RkgOomDropOwnSlot(H);
    if (Own < 0 && H->KeepSlot >= 0 && H->KeepSlot < (LONG)Eng->CsgSlotCount) {
      Own = H->KeepSlot;                             // 被抢占的组要回的原槽，同样先留给它
    }
    if (Own >= 0 && (ULONG)Own < Eng->CsgSlotCount) {
      Mask |= 1u << (ULONG)Own;
      if (Own == Of) {
        *Holder = H->Handle;
      }
    }
  }
  return Mask;
}

static LONG RkgOomDropSteerCount;   // 别的组为预留的原槽让开的次数
static LONG RkgOomDropMovedCount;   // 原槽被占、只能换槽恢复的次数

// 找空槽 → 绑定 → FW 优先级 → START（SUSPENDED 组 → RESUME）。失败：固件明确回了 TERMINATED 就正常解绑；没有 ack（已排复位）
// 就留在槽里，由复位②③解绑（不能在固件可能还在用接口时放掉它的内核 BO）。RESUME 失败按 START 失败同款处理。Locked。
// 取哪个空槽按 suspack.h 的 RkgOomDropPickSlot：挂起在途时不回复过 TILER_OOM 的组回原槽，别的组有其他空槽时不占这个原槽；
// 都没有这种组时与此前一样取编号最小的空槽。
static NTSTATUS
RkgGroupBindStartLocked (PRKG_ENGINE Eng, RKG_GROUP *G)
{
  ULONG    Slot;
  ULONG    StateReq;
  ULONG    Free = 0;
  ULONG    Reserved;
  ULONG    Holder;
  LONG     Own;
  LONG     Pick;
  LONG     Lowest;
  BOOLEAN  KeepHit;
  ULONG64  T0;
  NTSTATUS St;

  if (Eng->State != RKGPU_ENGINE_READY || !RkgSchedHwOk(Eng)) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  for (Slot = 0; Slot < Eng->CsgSlotCount && Slot < 32u; Slot++) {
    if (Eng->Slots[Slot].Group == NULL) {
      Free |= 1u << Slot;
    }
  }
  Lowest = RkgOomDropPickSlot(Free, -1, 0u);         // 不看预留时取的槽（编号最小的空槽）
  Own = RkgOomDropOwnSlot(G);
  if (Own < 0 && G->KeepSlot >= 0 && G->KeepSlot < (LONG)Eng->CsgSlotCount) {
    Own = G->KeepSlot;                               // 被系统抢占前的原槽：优先回去（固件优先级与门铃号不变）
  }
  Reserved = RkgOomDropReservedLocked(Eng, G, Lowest, &Holder);
  Pick = RkgOomDropPickSlot(Free, Own, Reserved);
  if (Pick < 0) {
    return STATUS_DEVICE_BUSY;                       // 同时最多 csg_slot_count 个组
  }
  if (Own >= 0 && Pick != Own) {
    LONG Nth = InterlockedIncrement(&RkgOomDropMovedCount);
    PCSTR OwnWhy = (G->KeepSlot == Own) ? "was preempted on" : "had a TILER_OOM not replied on";

    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('W', "sched: group %u %s CSG %ld, but that slot is taken (free %02x, kept for other "
             "groups %02x): it resumes on CSG %ld, where the firmware has not raised such a TILER_OOM again on the board (#%ld)",
             G->Handle, OwnWhy, Own, Free, Reserved, Pick, Nth);
    }
  } else if (Own < 0 && Pick != Lowest) {
    LONG Nth = InterlockedIncrement(&RkgOomDropSteerCount);

    if (Nth <= 8 || (Nth % 64) == 0) {
      PCSTR Why = (Holder != 0 && RkgOomDropOwnSlot(G) < 0) ? "which resumes there after a preemption"
                                                             : "which resumes there after a TILER_OOM not replied";
      GpuLog('I', "sched: group %u binds CSG %ld instead of CSG %ld: kept for group %u, %s "
             "(free %02x, kept %02x) (#%ld)", G->Handle, Pick, Lowest, Holder, Why, Free, Reserved, Nth);
    }
  }
  Slot = (ULONG)Pick;
  // "回到原槽" = 槽号相同**且**这一段时间没有别的组编程过这个槽（世代号没变）。前者只说明编号一样，
  // 槽中途给过别人时回来是整页重编，不该记成省了往返。
  KeepHit = (BOOLEAN)(G->KeepSlot == (LONG)Slot && Slot < RKG_MAX_CSG_SLOTS &&
                      G->KeepSlotGen == Eng->CsgSlotGen[Slot]);
  St = RkgGroupBindLocked(Eng, G, Slot);
  if (!NT_SUCCESS(St)) {
    if (St == STATUS_DEVICE_BUSY) {
      InterlockedIncrement(&Eng->WStat.BindAsFull);  // 找到空槽仍 BUSY = AS 满（vm.c 的 LRU 空）
    }
    return St;                                       // EBUSY（AS 用完）/ ENODEV / EIO
  }
  if (Slot < RKG_MAX_CSG_SLOTS) {
    Eng->CsgSlotGen[Slot]++;                         // 这个槽被编程给这个组了：别人再回原槽就不算命中
  }
  if (KeepHit) {
    InterlockedIncrement(&Eng->WStat.SlotKept);      // 真的回到没被动过的原槽
  }
  // MEDIUM 落在 8..15、LOW 在 0..7，按槽唯一（[参考: ref/linux/panthor/panthor_sched.c:4119-4128] 建议互不相同以免死锁；固件不强制）。先给公式值，再由排序重排定终值（本组 SkipSlot 只写 G->FwPrio，全量 prog 带上）
  G->FwPrio = RkgFwPrioFormula(G, Slot, Eng->FwPrioReorder);
  RkgSchedFwPrioReorderLocked(Eng, (LONG)Slot);
  // 挂起过的组走 RESUME（panthor :2378-2382）。全量 prog 把涉及槽 / AS 的字段全部按新值写：CSG Config = 新 AsId、
  // 各 CS doorbell = 新槽号 + 1、EndpointReq = 新 FwPrio、挂起缓冲重挂（RkgCsgSlotProgLocked / RkgCsSlotProgLocked）
  StateReq = (G->State == RKG_GROUP_SUSPENDED) ? CSF_CSG_STATE_RESUME : CSF_CSG_STATE_START;
  T0 = GpuNow100ns();
  St = RkgCsgStartLocked(Eng, Slot, StateReq);
  if (!NT_SUCCESS(St)) {
    G->Destroyed = TRUE;
    if (G->State == RKG_GROUP_TERMINATED) {
      RkgGroupUnbindLocked(G);
      RkgSchedFwPrioReorderLocked(Eng, -1);      // 没进来的若是 HIGH，在槽组返回公式值或重排序结果
    }
    return St;
  }
  if (StateReq == CSF_CSG_STATE_RESUME) {
    InterlockedIncrement(&Eng->WStat.Resumes);
    GpuLog('I', "sched: group %u resumed: CSG %lu AS %ld fw prio %u, ack %llu us", G->Handle, Slot, G->Vm->AsId, G->FwPrio,
           (GpuNow100ns() - T0) / 10u);
    if (G->MidHeld) {                                  // 被中途抢占扣过的组回槽，从挂起处继续
      G->MidHeld = FALSE;
      InterlockedIncrement(&Eng->WStat.MidResumes);
      GpuLog('I', "preempt: wddm group %u resumed after mid-packet preemption (CSG %lu; mid_resume #%ld)", G->Handle, Slot,
             Eng->WStat.MidResumes);
    }
  }
  G->SlotStart = T0;                                   // 连续在槽起点（START / RESUME 都重置——时间片只算连续在槽时间）
  RkgHwqSchedLogGroupState(Eng, G, RKG_HWQ_SCHED_LOG_STATE_RUNNING);   // START / RESUME 已成功
  return STATUS_SUCCESS;
}

// ---- 建组：参数检查 + 建簿记；绑槽启动由调度线程在条件满足后做 ------------------------------------------------------------

// 组参数：panthor 的 group_create / queue_create 里 KMD 用到的部分，WDDM 从 RKG_CTX_PRIV 填
typedef struct _RKG_GROUP_PARAMS {
  UCHAR    Prio;
  UCHAR    MaxCompute;
  UCHAR    MaxFragment;
  UCHAR    MaxTiler;
  ULONG64  ComputeMask;
  ULONG64  FragmentMask;
  ULONG64  TilerMask;
  ULONG    QueueCount;
  UCHAR    QPrio[RKG_MAX_CS_PER_CSG];
  ULONG    QRingSize[RKG_MAX_CS_PER_CSG];
} RKG_GROUP_PARAMS;

// panthor_ioctl_group_create / group_priority_permit / panthor_group_create / group_create_queue 的参数检查（顺序与返回值照
// panthor）。MappedHigh = 按映像名映射出的 HIGH 档（不过特权门）。
static NTSTATUS
RkgGroupCheckParams (PRKG_ENGINE Eng, const RKG_GROUP_PARAMS *Gp, BOOLEAN MappedHigh)
{
  JS_PARAMS P;
  ULONG     i;

  if (Gp->QueueCount == 0 || Gp->QueueCount > RKG_MAX_CS_PER_CSG) {
    return STATUS_INVALID_PARAMETER;
  }
  // group_priority_permit（panthor_drv.c:902-919：HIGH 以上要 CAP_SYS_NICE；WDK d3dkmddi.h 的 DXGKARG_SETCONTEXTSCHEDULINGPROPERTIES.priorityBand 规定 FOCUS/REALTIME 档要
  // SE_INC_BASE_PRIORITY_NAME）。HIGH 放开带特权门（PreviousMode = ExGetPreviousMode()；映射的 HIGH 不过门）。REALTIME 仍拒。
  if (Gp->Prio > RKGPU_PANTHOR_GROUP_PRIORITY_REALTIME) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Gp->Prio == RKGPU_PANTHOR_GROUP_PRIORITY_REALTIME ||
      (Gp->Prio == RKGPU_PANTHOR_GROUP_PRIORITY_HIGH && !MappedHigh &&
       !SeSinglePrivilegeCheck(RtlConvertLongToLuid(SE_INC_BASE_PRIORITY_PRIVILEGE), ExGetPreviousMode()))) {
    return STATUS_ACCESS_DENIED;
  }
  if ((Gp->ComputeMask & ~Eng->GpuInfo.shader_present) || (Gp->FragmentMask & ~Eng->GpuInfo.shader_present) ||
      (Gp->TilerMask & ~Eng->GpuInfo.tiler_present)) {
    return STATUS_INVALID_PARAMETER;
  }
  if (RkgPopcount64(Gp->ComputeMask) < Gp->MaxCompute || RkgPopcount64(Gp->FragmentMask) < Gp->MaxFragment ||
      RkgPopcount64(Gp->TilerMask) < Gp->MaxTiler) {
    return STATUS_INVALID_PARAMETER;
  }
  // 队列数还受开发板 CS 槽数限制（csg_slot_prog 按队列下标取 CS 接口）
  if (Gp->QueueCount > Eng->CsSlotCount) {
    return STATUS_INVALID_PARAMETER;
  }
  for (i = 0; i < Gp->QueueCount; i++) {
    if (!JsRingSizeValid(Gp->QRingSize[i]) || Gp->QPrio[i] > 0xF) {   // CSF_MAX_QUEUE_PRIO
      return STATUS_INVALID_PARAMETER;
    }
  }
  if (JsParamsFromCsif(&P, Eng->Csif.cs_reg_count, Eng->Csif.unpreserved_cs_reg_count,
                       Eng->Csif.scoreboard_slot_count) != JS_OK) {
    GpuLog('E', "sched: CSIF regs %u unpreserved %u scoreboards %u cannot run jobs", Eng->Csif.cs_reg_count,
           Eng->Csif.unpreserved_cs_reg_count, Eng->Csif.scoreboard_slot_count);
    return STATUS_INVALID_DEVICE_STATE;
  }
  return STATUS_SUCCESS;
}

// 建簿记：组与队列对象 + 内核 BO（panthor_group_create / group_create_queue 的顺序与属性：挂起缓冲 ×2（MCU，NOEXEC）、
// syncobjs（用户 VM 的预留区，NOEXEC|UNCACHED，KboCreate 已清零）、每队列 ring（同 syncobjs）+ 接口页（MCU 8 KiB，
// NOEXEC|UNCACHED））。Slot = -1、State = CREATED，不绑槽。Vm 的引用转给组；失败时已建部分经释放链放掉（含 Vm 引用）。
static NTSTATUS
RkgGroupBuild (PRKG_ENGINE Eng, RKG_VM *Vm, const RKG_GROUP_PARAMS *Gp, RKG_GROUP_X **Out)
{
  const CSF_GLB_SUMMARY *Glb = &Eng->Dev->Fw.Glb;
  RKG_GROUP_X           *X;
  RKG_GROUP             *G;
  NTSTATUS               St;
  ULONG                  i;

  *Out = NULL;
  X = (RKG_GROUP_X *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);
  if (X == NULL) {
    RkgVmPut(Vm);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  G = &X->G;
  G->Ref = 1;                                        // 创建者 → 成功后转给句柄 / WDDM 上下文
  G->Eng = Eng;
  G->Vm = Vm;
  G->Slot = -1;
  G->KeepSlot = -1;                                 // 没有被系统抢占过
  G->State = RKG_GROUP_CREATED;
  G->SchedLogState = RKG_HWQ_SCHED_LOG_STATE_NONE;     // 首次状态变化必须写条目
  G->Prio = Gp->Prio;
  G->Band = 0xFFu;                                   // 系统还没调 SetContextSchedulingProperties
  G->MaxCompute = Gp->MaxCompute;
  G->MaxFragment = Gp->MaxFragment;
  G->MaxTiler = Gp->MaxTiler;
  G->ComputeMask = Gp->ComputeMask;
  G->FragmentMask = Gp->FragmentMask;
  G->TilerMask = Gp->TilerMask;
  G->QueueCount = Gp->QueueCount;
  InitializeListHead(&G->WddmLink);
  InitializeListHead(&G->HeldList);                  // 中途抢占保留的提交
  InterlockedIncrement(&Eng->Groups);
  for (i = 0; i < Gp->QueueCount; i++) {
    RKG_QUEUE *Q = &X->Q[i];

    G->Queues[i] = Q;
    Q->Group = G;
    Q->Index = i;
    Q->Prio = Gp->QPrio[i];
    Q->RingSize = Gp->QRingSize[i];
    InitializeListHead(&Q->Pending);
    InitializeListHead(&Q->InFlight);
  }

  St = STATUS_SUCCESS;
  if (Glb->SuspendSize != 0) {
    St = RkgKboCreate(Eng, NULL, Glb->SuspendSize, RKG_KBO_NOEXEC, &G->SuspendBuf);
  }
  if (NT_SUCCESS(St) && Glb->ProtmSuspendSize != 0) {
    St = RkgKboCreate(Eng, NULL, Glb->ProtmSuspendSize, RKG_KBO_NOEXEC, &G->ProtmSuspendBuf);
  }
  if (NT_SUCCESS(St)) {
    // 同步对象按上限 8 个队列预分（不是 Gp->QueueCount 个）。硬件队列建成组后再占号
    // （RkgGroupAddHwQueue），submit.c 与终止后处理都按 Q->Index 在这块里定位，号必须一直有地方。
    St = RkgKboCreate(Eng, Vm, RKG_MAX_CS_PER_CSG * JS_SYNCOBJ_STRIDE, RKG_KBO_NOEXEC | RKG_KBO_UNCACHED, &G->Syncobjs);
  }
  for (i = 0; i < Gp->QueueCount && NT_SUCCESS(St); i++) {
    St = RkgKboCreate(Eng, Vm, X->Q[i].RingSize, RKG_KBO_NOEXEC | RKG_KBO_UNCACHED, &X->Q[i].Ring);
    if (NT_SUCCESS(St)) {
      St = RkgKboCreate(Eng, NULL, CSF_QUEUE_IFACE_SIZE, RKG_KBO_NOEXEC | RKG_KBO_UNCACHED, &X->Q[i].Iface);
    }
  }
  if (!NT_SUCCESS(St)) {
    RkgGroupPut(G);                                  // 没进槽 → 进释放链（RkgGroupFree 放已建的 KBO 与 Vm 引用）
    RkgGroupReleaseDrain(Eng);
    return St;
  }
  *Out = X;
  return STATUS_SUCCESS;
}

// ---- WDDM 普通上下文的组（参数检查与建簿记两段式） ----

// 能收作业（可接收与可推入分开）：等绑槽（CREATED）、换出中（SUSPENDED——否则换出后的
// 第一次提交被当"组不能再收活"直接带错完成，渲染静默丢失）或在槽能跑，且没被销毁/判死。SchedLock
_Use_decl_annotations_
BOOLEAN
RkgGroupCanAccept (RKG_GROUP *G)
{
  if (G->Destroyed || G->Timedout || G->Fatal || G->FatalQueues != 0) {
    return FALSE;
  }
  return (BOOLEAN)(G->State == RKG_GROUP_CREATED || G->State == RKG_GROUP_ACTIVE || G->State == RKG_GROUP_SUSPENDED);
}

// Ex 版加 MappedHigh（Ex 原型在 render.h）。映射把优先级**提**为 HIGH（UMD 声明 REALTIME 不压回，CheckParams 照拒）；映射的 HIGH 不过特权门（KMD 自己定的）。
_Use_decl_annotations_
NTSTATUS
RkgGroupCreateWddmEx (PRKG_ENGINE Eng, RKG_VM *Vm, const RKG_CTX_PRIV *Priv, BOOLEAN MappedHigh, RKG_GROUP **Out)
{
  RKG_GROUP_PARAMS Gp;
  RKG_GROUP_X     *X;
  RKG_GROUP       *G;
  NTSTATUS         St;
  ULONG            i;

  *Out = NULL;
  RtlZeroMemory(&Gp, sizeof(Gp));
  Gp.Prio = Priv->GroupPriority;                     // RKG_CTX_PRIO_* 与 RKGPU_PANTHOR_GROUP_PRIORITY_* 同值
  if (MappedHigh && Gp.Prio < RKGPU_PANTHOR_GROUP_PRIORITY_HIGH) {
    Gp.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_HIGH;     // 映像名映射提 HIGH
  }
  Gp.MaxCompute = Priv->MaxCompute;
  Gp.MaxFragment = Priv->MaxFragment;
  Gp.MaxTiler = Priv->MaxTiler;
  Gp.ComputeMask = Priv->ComputeMask;
  Gp.FragmentMask = Priv->FragmentMask;
  Gp.TilerMask = Priv->TilerMask;
  Gp.QueueCount = Priv->QueueCount;
  for (i = 0; i < Priv->QueueCount && i < RKG_MAX_CS_PER_CSG; i++) {
    Gp.QPrio[i] = Priv->Queues[i].Priority;
    Gp.QRingSize[i] = Priv->Queues[i].RingSize;
  }
  St = RkgGroupCheckParams(Eng, &Gp, MappedHigh);
  if (!NT_SUCCESS(St)) {
    GpuLog('W', "sched: wddm group rejected 0x%08x: prio %u queues %u masks c %llx f %llx t %llx max %u/%u/%u ring0 %u qprio0 %u "
           "(present shader %llx tiler %llx, cs slots %u)", St, Gp.Prio, Gp.QueueCount, Gp.ComputeMask, Gp.FragmentMask, Gp.TilerMask,
           Gp.MaxCompute, Gp.MaxFragment, Gp.MaxTiler, Gp.QRingSize[0], Gp.QPrio[0], Eng->GpuInfo.shader_present,
           Eng->GpuInfo.tiler_present, Eng->CsSlotCount);
    RkgVmPut(Vm);
    return St;
  }
  St = RkgGroupBuild(Eng, Vm, &Gp, &X);             // Vm 引用转给组（失败时已放）
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "sched: wddm group kernel objects failed 0x%08x (reservation / KMD leaf tables / MCU window)", St);
    return St;
  }
  G = &X->G;
  G->Wddm = TRUE;
  G->Handle = 0x1000u + (ULONG)InterlockedIncrement(&Eng->WddmGroupSeq);   // 只作日志编号
  RkgLockAcquire(&Eng->SchedLock);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  RkgLockRelease(&Eng->SchedLock);
  GpuLog('I', "sched: wddm group %u built (bookkeeping only, not bound): vm %u prio %u, %u queue(s) ring0 %u @ %llx, syncobjs @ %llx, "
         "iface0 @ %llx (MCU), suspend %llx", G->Handle, G->Vm->Id, G->Prio, G->QueueCount, G->Queues[0]->RingSize,
         G->Queues[0]->Ring->GpuVa, G->Syncobjs->GpuVa, G->Queues[0]->Iface->GpuVa,
         (G->SuspendBuf != NULL) ? G->SuspendBuf->GpuVa : 0ull);
  *Out = G;
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
VOID
RkgGroupDestroyWddm (PRKG_ENGINE Eng, RKG_GROUP *G)
{
  LONG  Slot;
  ULONG State;

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  if (!IsListEmpty(&G->WddmLink)) {
    RemoveEntryList(&G->WddmLink);
    InitializeListHead(&G->WddmLink);
  }
  G->Destroyed = TRUE;
  Slot = G->Slot;
  RkgGroupKillLocked(G, RKG_KILL_DESTROY);           // 在槽：TERMINATE → ack → 解绑；不在槽：只做终止后处理。作业带错完成（fence 仍然退役）
  State = G->State;
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  GpuLog('I', "sched: wddm group %u destroyed (was CSG %ld, state %u, now slot %ld%s)", G->Handle, Slot, State, G->Slot,
         (G->Slot >= 0) ? ": TERMINATE not acked, kept in slot until reset" : "");
  RkgGroupPut(G);                                    // 上下文持有的那个
  RkgGroupReleaseDrain(Eng);
  RkgRetireAdvance(Eng->Dev);                        // 被带错完成的作业所属 fence 按序报出
}

// ---- 硬件队列（hwq.c 调，原型在 render.h） ----

// 组里新增一个 CS 队列号（CreateHwQueue）。两个内核 BO 在 SchedLock 外建（KboCreate 会映射进程地址空间，
// 不在锁里做慢活）；占号、初始化、挂组在 HwGate 共享 + SchedLock 内一次完成——调度线程看到的新队列一定带着环与接口页。
// 组在槽且 ACTIVE、硬件可用时按 kbase onslot_csg_add_new_queue 当场编程这个 CS 槽（环参数、门铃号 = 槽号 + 1、
// START），翻该 CS 的 doorbell_req 并写 CSG 门铃寄存器
// [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:1832-1905]；
// 否则门铃号为 0，等下一次绑槽的全量编程（门铃号为 0 的队列不推环）。
_Use_decl_annotations_
NTSTATUS
RkgGroupAddHwQueue (PRKG_ENGINE Eng, RKG_GROUP *G, UCHAR Prio, ULONG RingSize, RKG_QUEUE **Out)
{
  RKG_GROUP_X *X = RKG_GX(G);
  RKG_QUEUE   *Q = NULL;
  RKG_KBO     *Ring = NULL;
  RKG_KBO     *Iface = NULL;
  ULONG        Limit;
  NTSTATUS     St;

  *Out = NULL;
  Limit = (Eng->CsSlotCount < RKG_MAX_CS_PER_CSG) ? Eng->CsSlotCount : RKG_MAX_CS_PER_CSG;
  // 快路径：号已满（建上下文时的 QueueCount 一起算）。权威核对在下面的 SchedLock 里再过一遍。
  if (G->QueueCount >= Limit) {
    return STATUS_DEVICE_BUSY;
  }
  St = RkgKboCreate(Eng, G->Vm, RingSize, RKG_KBO_NOEXEC | RKG_KBO_UNCACHED, &Ring);   // 环：进程的预留区
  if (NT_SUCCESS(St)) {
    St = RkgKboCreate(Eng, NULL, CSF_QUEUE_IFACE_SIZE, RKG_KBO_NOEXEC | RKG_KBO_UNCACHED, &Iface);   // 接口页：MCU 窗口
  }
  if (!NT_SUCCESS(St)) {
    RkgKboDestroy(Ring);
    RkgKboDestroy(Iface);
    return St;
  }
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  if (!RkgGroupCanAccept(G)) {
    St = STATUS_DEVICE_REMOVED;                      // 组已销毁 / 判死：队列没有意义
  } else if (G->QueueCount >= Limit) {
    St = STATUS_DEVICE_BUSY;                         // 并发的 CreateHwQueue 把号占完了
  } else {
    BOOLEAN Live = (BOOLEAN)(G->Slot >= 0 && Eng->Slots[G->Slot].Group == G && G->State == RKG_GROUP_ACTIVE &&
                             RkgSchedHwOk(Eng) && Eng->Faulted == 0);

    Q = &X->Q[G->QueueCount];
    RtlZeroMemory(Q, sizeof(*Q));
    G->Queues[G->QueueCount] = Q;
    G->QueueCount++;                                 // 占号；占号即生效资格，环与接口页上面已建好
    Q->Group = G;
    Q->Index = G->QueueCount - 1;
    Q->Prio = Prio;
    Q->RingSize = RingSize;
    Q->Ring = Ring;
    Q->Iface = Iface;
    InitializeListHead(&Q->Pending);
    InitializeListHead(&Q->InFlight);
    Ring = NULL;                                     // 两个 BO 的所有权转给队列；失败路径不再放
    Iface = NULL;
    St = STATUS_SUCCESS;
    // 这个号可能是拆掉的队列收回的号：同步对象页里它的槽还留着旧队列的累计序号（终止时写成旧队列的最后序号，
    // status 可能是 ~0）。新队列的软件序号从 1 起，槽不归零的话新作业一入环就满足"同步对象的序号不小于作业序号"，
    // 被判为完成。在这个 CS 槽编程与启动之前归零：旧队列此时已停（号只在 STOP 确认或组不在槽上时收回，停不下的组
    // 已被终止，上面的 RkgGroupCanAccept 不放行），没有别的写者。
    if (G->Syncobjs != NULL) {
      JsSyncobjSlotReset((volatile CSF_U64 *)G->Syncobjs->Cpu, Q->Index);
      GpuBarrier();                                  // 写合并映射的写在 CS 启动之前到达内存
    }
    if (Live) {
      volatile CSF_CSG_INPUT  *In = Eng->Slots[G->Slot].In;
      volatile CSF_CSG_OUTPUT *SlotOut = Eng->Slots[G->Slot].Out;

      Q->Doorbell = (ULONG)G->Slot + 1;
      RkgCsSlotProgLocked(Eng, (ULONG)G->Slot, Q->Index);
      KeMemoryBarrier();
      In->DoorbellReq = CsfToggleReqs(In->DoorbellReq, SlotOut->DoorbellAck, 1u << Q->Index);
      RkgRingCsgDoorbells(Eng, 1u << (ULONG)G->Slot);
    }
    GpuLog('I', "sched: wddm group %u queue %u added (hw queue): prio %u ring %u @ %llx iface @ %llx, %u queue(s), slot %ld%s",
           G->Handle, Q->Index, Q->Prio, Q->RingSize, Q->Ring->GpuVa, Q->Iface->GpuVa, G->QueueCount, G->Slot,
           Live ? ": CS programmed on the slot now" : " (takes effect on the next bind)");
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (!NT_SUCCESS(St)) {
    RkgKboDestroy(Ring);
    RkgKboDestroy(Iface);
    return St;
  }
  *Out = Q;
  return STATUS_SUCCESS;
}

// 把 SetContextSchedulingProperties 的判定结果写到组上（hwq.c 调，原型在 render.h）。档位直接改 G->Prio，
// 取槽次序、换出对象与固件优先级都按它；REALTIME 用 RtFront 表示"与 HIGH 同档、排同档最前"。组在槽时不立刻重排固件
// 优先级（重排要持 HwGate 并等 ack，DDI 在 PASSIVE 但系统在首次提交前调，正常不在槽），返回 TRUE 让调用方在日志里写明
// "下次绑槽生效"。时间片与宽限期给调度线程的轮转用（RkgGroupSliceMs / RkgGroupGraceMs）。
_Use_decl_annotations_
BOOLEAN
RkgGroupSetScheduling (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Band, ULONG Tier, ULONG FrontMost, ULONG RtLevel,
                       LONG InProcPriority, ULONG SliceMs, ULONG GraceMs)
{
  BOOLEAN InSlot;

  RkgLockAcquire(&Eng->SchedLock);
  G->Band = (UCHAR)Band;
  G->Prio = (UCHAR)Tier;
  G->RtFront = (BOOLEAN)(FrontMost != 0);
  G->RtLevel = (UCHAR)RtLevel;
  G->InProcPrio = (SCHAR)InProcPriority;
  G->BandSliceMs = SliceMs;
  G->BandGraceMs = GraceMs;
  InSlot = (BOOLEAN)(G->Slot >= 0);
  RkgLockRelease(&Eng->SchedLock);
  return InSlot;
}

// RkgCsWaitAckStateLocked 的结果
#define RKG_CS_WAIT_ACKED   0u   // CS_ACK 的状态域到了要等的值
#define RKG_CS_WAIT_TIMEOUT 1u   // 到上限仍没到
#define RKG_CS_WAIT_LEFT    2u   // 放锁期间组离开了原槽、不再 ACTIVE，或硬件不可用：不再看这个槽的 CS_ACK

// 等槽 Slot 上 CS 号 Cs 的 CS_ACK 状态域变成 State（kbase halt_stream_sync 先等 START、再等 STOP），到 Deadline
//（GpuNow100ns 口径）为止。先持锁忙等约 2 ms（与 RkgCsgWaitAcks 相同），之后每 1 ms 放开 SchedLock 与 HwGate 共享
// 再取回：上限是固件超时（数秒），持锁等这么久会挡住调度线程与复位。每次取回锁后复核组仍在原槽、ACTIVE、硬件可用，
// 不满足时返回 RKG_CS_WAIT_LEFT。调用方持 HwGate 共享与 SchedLock，返回时仍持有；放锁期间组的状态可能已变，返回后
// 调用方要重新读组与槽。PASSIVE。
static ULONG
RkgCsWaitAckStateLocked (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Slot, ULONG Cs, ULONG State, ULONG64 Deadline)
{
  ULONG Spin = 0;

  for (;;) {
    LARGE_INTEGER Delay;

    KeMemoryBarrier();
    if ((Eng->Slots[Slot].CsOut[Cs]->Ack & CSF_CS_STATE_MASK) == State) {
      return RKG_CS_WAIT_ACKED;
    }
    if (GpuNow100ns() > Deadline) {
      return RKG_CS_WAIT_TIMEOUT;
    }
    if (Spin < 210) {
      KeStallExecutionProcessor((Spin < 10) ? 1u : 10u);
      Spin++;
      continue;
    }
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    Delay.QuadPart = -10000;                         // 1 ms
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    RkgHwGateShared(Eng);
    RkgLockAcquire(&Eng->SchedLock);
    if (G->Slot != (LONG)Slot || Eng->Slots[Slot].Group != G || G->State != RKG_GROUP_ACTIVE || !RkgSchedHwOk(Eng) ||
        Eng->Faulted != 0) {
      return RKG_CS_WAIT_LEFT;
    }
  }
}

// 把一对内核 BO（环、接口页）按 ZombieLink 接到链 *Chain 的头上；NULL 的一个不接。SchedLock 或调用方独占这条链。
static VOID
RkgKboPairLink (RKG_KBO **Chain, RKG_KBO *Ring, RKG_KBO *Iface)
{
  if (Iface != NULL) {
    Iface->ZombieLink = *Chain;
    *Chain = Iface;
  }
  if (Ring != NULL) {
    Ring->ZombieLink = *Chain;
    *Chain = Ring;
  }
}

// 拆掉一个硬件队列占的 CS 号（hwq.c 的 RkgHwqDestroyOne 调；规则见 render.h 的原型）。PASSIVE，调用方不持锁。
_Use_decl_annotations_
VOID
RkgGroupRemoveHwQueue (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG CsIndex)
{
  RKG_QUEUE  *Q;
  RKG_KBO    *Free = NULL;                           // 锁外销毁的 BO 链（ZombieLink 串起）
  ULONG       KeptPairs = 0;                         // 挂到组保留链上的 BO 对数
  ULONG       Reclaimed = 0;                         // 随缩号收回的先前废弃号数
  BOOLEAN     InSlot;
  BOOLEAN     Stopped = TRUE;
  BOOLEAN     Killed = FALSE;
  BOOLEAN     Keep;
  BOOLEAN     SuspWaited = FALSE;
  ULONG       Jobs = 0;
  ULONG       Wait = RKG_CS_WAIT_ACKED;
  ULONG       AckMs = RkgHwqFwTimeoutMs(RKG_HWQ_FW_TIMEOUT_LOWEST_KHZ);
  LONG        Slot;
  ULONG64     T0 = GpuNow100ns();
  ULONG64     StartUs = 0;                           // 等 CS_ACK 到 START 的时长（不用等时为 0）
  ULONG64     StopUs = 0;                            // 写 STOP 到 CS_ACK 为 STOP 的时长（没有写 STOP 时为 0）
  PLIST_ENTRY E;

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  if (RkgHwqIndexPlan(CsIndex, G->QueueCount, (CsIndex < G->QueueCount && G->Queues[CsIndex] != NULL &&
                                               !G->Queues[CsIndex]->Dead) ? 1u : 0u) == RKG_HWQ_INDEX_NONE) {
    GpuLog('W', "sched: wddm group %u: hw queue cs %u is not a live queue (queue count %u), nothing to remove", G->Handle,
           CsIndex, G->QueueCount);
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    return;
  }
  Q = G->Queues[CsIndex];
  // 从这里起按废弃号对待：不推环、不编程这个 CS。下面两段等待都会放锁，组可能在期间离槽再回槽；回槽的全量编程
  //（RkgCsgSlotProgLocked）对废弃号只写 STOP，这个 CS 不会被重新启动。
  Q->Dead = TRUE;
  // 这条队列在作废之前被拆：暂扣着的进度栅栏当场补写（系统在 DestroyHwQueue 返回之后回收栅栏）。置 Dead 之后，下面
  // 带错退役的作业不再进暂扣表（RkgHwqHoldRetire 的 QUEUE_DEAD），按序写在补写的值之后。
  RkgHwqHoldReleaseQueueLocked(Eng->Dev, G, Q);
  Slot = G->Slot;
  InSlot = (BOOLEAN)(Slot >= 0 && Eng->Slots[Slot].Group == G && G->State == RKG_GROUP_ACTIVE);
  // 组的 SUSPEND 在途时固件在挂起完成之前不确认同一 CSG 上的其它请求（suspack.h），这时写 CS STOP 只会等到超时。kbase 只在
  // 槽处于运行态时停 CS [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:1430-1560]：
  // 先放锁轮询（每 1 ms 推进一次全部挂起请求，与预留区脱链同一做法），挂起收尾、组离槽就按不在槽了结；仍在槽才停 CS。
  // 挂起到固件确认上限仍未确认时由 RkgSchedSuspendPollLocked 升级为终止，循环一定会结束。
  while (InSlot && RkgSchedHwOk(Eng) && Eng->Faulted == 0 &&
         RkgSuspInFlight(Eng->Slots[Slot].Susp.Origin, Eng->Slots[Slot].Susp.SentAt) != 0u) {
    LARGE_INTEGER Delay;

    if (!SuspWaited) {
      GpuLog('I', "sched: wddm group %u CSG %ld: hw queue cs %u removal waits for the suspend in flight (origin %02lx) before "
             "stopping the CS", G->Handle, Slot, CsIndex, Eng->Slots[Slot].Susp.Origin);
      SuspWaited = TRUE;
    }
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    Delay.QuadPart = -10000;                         // 1 ms
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    RkgHwGateShared(Eng);
    RkgLockAcquire(&Eng->SchedLock);
    (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
    Slot = G->Slot;
    InSlot = (BOOLEAN)(Slot >= 0 && Eng->Slots[Slot].Group == G && G->State == RKG_GROUP_ACTIVE);
  }
  if (SuspWaited) {
    GpuLog('I', "sched: wddm group %u: the suspend in flight finished after %llu us, group %s", G->Handle,
           (GpuNow100ns() - T0) / 10u, InSlot ? "still on its slot" : "off its slot");
  }
  if (InSlot && RkgSchedHwOk(Eng) && Eng->Faulted == 0) {
    ULONG64 T1;

    // kbase halt_stream_sync：CS_REQ 是 START 而 CS_ACK 还不是时先等到 START；再把 CS_REQ 状态域置 STOP、翻该 CS 的
    // doorbell_req、写 CSG 门铃寄存器、等 CS_ACK 为 STOP。两次等待各取一份固件超时（hwq.h 的 RkgHwqFwTimeoutMs）
    // [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:1357-1420]。
    // 等待会放锁（RkgCsWaitAckStateLocked）：组离槽或硬件不可用时 Wait 为 LEFT，下面按现状重算 InSlot。
    KeMemoryBarrier();
    if ((Eng->Slots[Slot].CsIn[CsIndex]->Req & CSF_CS_STATE_MASK) == CSF_CS_STATE_START &&
        (Eng->Slots[Slot].CsOut[CsIndex]->Ack & CSF_CS_STATE_MASK) != CSF_CS_STATE_START) {
      T1 = GpuNow100ns();
      Wait = RkgCsWaitAckStateLocked(Eng, G, (ULONG)Slot, CsIndex, CSF_CS_STATE_START, T1 + (ULONG64)AckMs * 10000u);
      StartUs = (GpuNow100ns() - T1) / 10u;
    }
    if (Wait == RKG_CS_WAIT_ACKED) {
      volatile CSF_CS_INPUT   *CsIn = Eng->Slots[Slot].CsIn[CsIndex];
      volatile CSF_CSG_INPUT  *In = Eng->Slots[Slot].In;
      volatile CSF_CSG_OUTPUT *Out = Eng->Slots[Slot].Out;

      CsIn->Req = CsfUpdateReqs(CsIn->Req, CSF_CS_STATE_STOP, CSF_CS_STATE_MASK);
      KeMemoryBarrier();
      In->DoorbellReq = CsfToggleReqs(In->DoorbellReq, Out->DoorbellAck, 1u << CsIndex);
      RkgRingCsgDoorbells(Eng, 1u << (ULONG)Slot);
      T1 = GpuNow100ns();
      Wait = RkgCsWaitAckStateLocked(Eng, G, (ULONG)Slot, CsIndex, CSF_CS_STATE_STOP, T1 + (ULONG64)AckMs * 10000u);
      StopUs = (GpuNow100ns() - T1) / 10u;
    }
    if (Wait == RKG_CS_WAIT_LEFT) {
      // 组离开了原槽（挂起、终止或复位）：离槽时各 CS 已写 STOP，这个号又已按废弃处理，CS 不在固件上运行，按不在槽了结。
      // 仍在原槽、只是硬件不可用时 InSlot 保持，下面按 KILL 了结（与进来时硬件就不可用相同）。
      InSlot = (BOOLEAN)(G->Slot == Slot && Slot >= 0 && Eng->Slots[Slot].Group == G && G->State == RKG_GROUP_ACTIVE);
    }
    Stopped = (BOOLEAN)(Wait == RKG_CS_WAIT_ACKED);
    if (Stopped) {
      (VOID)RkgQueueCheckCompletionLocked(Eng, Q);   // 停下之前做完的作业仍然完成
    }
  }
  for (E = Q->Pending.Flink; E != &Q->Pending; E = E->Flink) {   // 正常完成的已在上面收掉，这里只数带错退役的
    Jobs++;
  }
  for (E = Q->InFlight.Flink; E != &Q->InFlight; E = E->Flink) {
    Jobs++;
  }
  Stopped = (BOOLEAN)(RkgHwqDestroyPlan(InSlot ? 1u : 0u, (RkgSchedHwOk(Eng) && Eng->Faulted == 0) ? 1u : 0u,
                                        Stopped ? 1u : 0u) != RKG_HWQ_DESTROY_KILL);
  if (Stopped) {
    RkgQueueFailJobsLocked(Eng, Q, STATUS_CANCELLED);   // 待发与未完成的作业带错退役，按序写进度栅栏
  } else {
    // STOP 不确认：这条队列停不下，终止所在组；全部队列的作业带错退役。TERMINATE 也不确认时组留在槽上等复位。
    GpuLog('W', "sched: wddm group %u CSG %ld: hw queue cs %u cannot be stopped: %s (limit %u ms, waited %llu us, field "
           "CS_ACK %08x): terminating the group", G->Handle, Slot, CsIndex,
           (Wait != RKG_CS_WAIT_TIMEOUT) ? "the firmware is not usable"
                                         : ((StopUs != 0) ? "CS_ACK did not reach STOP" : "CS_ACK did not reach START"),
           AckMs, (StopUs != 0) ? StopUs : StartUs,
           (RkgSchedHwOk(Eng) && Slot >= 0) ? Eng->Slots[Slot].CsOut[CsIndex]->Ack : 0u);
    RkgGroupGet(G);
    RkgGroupKillLocked(G, RKG_KILL_QUEUE_STOP);      // 拆队列的线程不是调度线程：硬件调度的补报由杀组函数叫醒的调度线程做
    Killed = TRUE;
  }
  // 固件可能还引用环与接口页时两个 BO 等组离槽后再销毁：STOP 与 TERMINATE 都没确认、组留在槽上；或者进来时组
  // 已经终止而留在槽上（上一次杀组的 TERMINATE 没确认，InSlot 为 FALSE、没有发过 STOP）。判定见 hwq.h 的
  // RkgHwqDestroyKeepBo，槽号取杀组之后的现场。
  Keep = (BOOLEAN)(RkgHwqDestroyKeepBo((G->Slot >= 0) ? 1u : 0u, InSlot ? 1u : 0u, Stopped ? 1u : 0u) != 0u);
  if (RkgHwqIndexPlan(CsIndex, G->QueueCount, 1u) == RKG_HWQ_INDEX_SHRINK) {
    ULONG DeadMask = 0;
    ULONG NewCount;
    ULONG i;

    // 末位：缩号，连同它前面连续的废弃号一起收回（RkgHwqQueueCountAfter）；调度线程与终止后处理不再涉及这些号，
    // 建队列可以重新取用。这一号的两个 BO 按 Keep 处理；先前废弃的号当时 STOP 是否确认已不可知，组在槽上就一律
    // 挂保留链等组离槽，不在槽上当场放。
    for (i = 0; i < G->QueueCount && i < 32u; i++) {
      if (G->Queues[i] == NULL || G->Queues[i]->Dead) {
        DeadMask |= 1u << i;
      }
    }
    NewCount = RkgHwqQueueCountAfter(G->QueueCount, DeadMask);
    for (i = NewCount; i < G->QueueCount; i++) {
      RKG_QUEUE *R = G->Queues[i];

      if (R == NULL) {
        continue;
      }
      if ((i == CsIndex) ? Keep : (G->Slot >= 0)) {
        RkgKboPairLink(&G->ZombieBo, R->Ring, R->Iface);   // 挂组链（SchedLock）：调度线程在组离槽后摘下
        KeptPairs++;
      } else {
        RkgKboPairLink(&Free, R->Ring, R->Iface);          // 锁外销毁
      }
      R->Ring = NULL;
      R->Iface = NULL;
      G->Queues[i] = NULL;
    }
    Reclaimed = G->QueueCount - NewCount - 1u;
    G->QueueCount = NewCount;
  }
  // 中间的号：保持废弃（进来时已置），环与接口页随组释放（RkgGroupFree），或在它成为末尾的废弃号时随缩号收回
  // STOP 确认的时长（stop_ack_us）写在这一行，上板按它核对固件停一个 CS 要多久。
  GpuLog('I', "sched: wddm group %u queue %u removed (hw queue): %lu job(s) completed with error, %s (start_wait_us %llu "
         "stop_ack_us %llu), %u queue(s) left (%lu retired number(s) reclaimed), slot %ld%s", G->Handle, CsIndex, Jobs,
         Killed ? "group terminated" : (InSlot ? "CS stopped" : "not on a slot"), StartUs, StopUs, G->QueueCount, Reclaimed,
         G->Slot, (KeptPairs != 0) ? "; ring/iface kept until the group leaves the slot" : "");
  if (Killed) {
    RkgGroupPut(G);
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  RkgKboFreeChain(Free);                             // KboDestroy 自带解映射（gem.c）；锁外做
  RkgGroupReleaseDrain(Eng);
  RkgRetireAdvance(Eng->Dev);                        // 带错退役的软件调度作业（若有）按序报出
}

// 摘下离槽组的 ZombieBo 链（在槽拆除的队列的环与接口页），串成一条交调用方锁外销毁。组还在槽时
// 固件可能仍引用这些 BO（接口页要等下一次全量编程才重写），所以只收 Slot < 0 的。组销毁路不走这里：组从
// WddmLink 摘掉后由 RkgGroupFree 放掉自己的链。SchedLock。
_Use_decl_annotations_
RKG_KBO *
RkgGroupZombieTakeLocked (PRKG_ENGINE Eng)
{
  RKG_KBO    *Bo = NULL;
  PLIST_ENTRY E;
  RkgLockAssertHeld(&Eng->SchedLock);

  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
    RKG_KBO   *Last;

    if (G->Slot >= 0 || G->ZombieBo == NULL) {
      continue;
    }
    Last = G->ZombieBo;
    while (Last->ZombieLink != NULL) {
      Last = Last->ZombieLink;
    }
    Last->ZombieLink = Bo;                           // 接到已收下的链尾
    Bo = G->ZombieBo;
    G->ZombieBo = NULL;
  }
  return Bo;
}

// 锁外逐个销毁链上的内核 BO（RkgKboDestroy 自带解映射，gem.c；内核 BO 不持 SchedLock 释放）
_Use_decl_annotations_
VOID
RkgKboFreeChain (RKG_KBO *Bo)
{
  while (Bo != NULL) {
    RKG_KBO *Next = Bo->ZombieLink;

    RkgKboDestroy(Bo);
    Bo = Next;
  }
}

// 组有没有待发作业（SchedLock）
static BOOLEAN
RkgGroupHasPending (RKG_GROUP *G)
{
  ULONG q;

  for (q = 0; q < G->QueueCount; q++) {
    if (!IsListEmpty(&G->Queues[q]->Pending)) {
      return TRUE;
    }
  }
  return FALSE;
}

// 轮转冻结中的组（SUSPENDED 且还有未完成作业）——BindWaiting 也放它重进槽，RESUME 后固件接着运行完冻结作业；不放的话
// 它的 fence 停在退役表里（只报连续段）没有路径推进。SchedLock。
static BOOLEAN
RkgGroupFrozen (RKG_GROUP *G)
{
  return (BOOLEAN)(G->State == RKG_GROUP_SUSPENDED && RkgGroupInFlight(G) != 0);
}

// 提交等重新绑槽的读数（入口在 render.h）：一笔提交落在不在槽的组上时，提交路径（submit.c 的软件调度提交与
// 硬件队列排空）把 G->UnboundSince 由 0 置成那一笔的时刻；这里在 BindWaiting 绑上 / 恢复成功之后算这段等待，计入
// sched counts 的 offslot 三项，并清掉 UnboundSince（一段等待只计一次）。返回这段时长（µs，0 = 这一段没有提交在等）。
// 为什么这么记：TLAS 构建的每个采样只有一笔提交（18 次派发、18 条屏障、1 次 vkQueueSubmit），两次采样之间组是空闲的；
// 组若在两次采样之间被挂起 / 离槽，下一次采样的第一段就是等绑槽，而它落在采样窗口的两个时间戳之前或之中都算这一笔的
// 固定开销。判读时把 offslot / resume / us / max 与 VKRAY-PERF 的 max_us 对着看，就能说出离群那一次是不是绑槽。
_Use_decl_annotations_
BOOLEAN
RkgGroupOffSlotWaitStart (RKG_GROUP *G, ULONG64 Now)
{
  if (G == NULL || Now == 0) {
    return FALSE;
  }
  // 提交入口在 DISPATCH、不持 SchedLock，而 BindWaiting 的清账在 SchedLock 下：两端都用原子交换，
  // 读数才不会被交错的写法记成偏大的 us / max。返回 TRUE = 这一笔起了新的一段（调用者加 OffSlotSubmits）。
  return (InterlockedCompareExchange64((volatile LONG64 *)&G->UnboundSince, (LONG64)Now, 0) == 0) ? TRUE : FALSE;
}

_Use_decl_annotations_
ULONG
RkgSchedNoteOffSlotBackLocked (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG64 Now)
{
  ULONG  Us;
  LONG64 Since;
  RkgLockAssertHeld(&Eng->SchedLock);

  if (G == NULL) {
    return 0;
  }
  Since = (LONG64)InterlockedExchange64((volatile LONG64 *)&G->UnboundSince, 0);   // 取走并清掉这一段（一段只计一次）
  if (Since == 0) {
    return 0;
  }
  Us = RkgSuspOffSlotBackUs(Now, (ULONG64)Since);
  InterlockedIncrement(&Eng->WStat.OffSlotBacks);
  if (InterlockedExchangeAdd(&Eng->WStat.OffSlotBackUs, (LONG)Us) + (LONG)Us < 0) {
    InterlockedExchange(&Eng->WStat.OffSlotBackUs, MAXLONG);   // 只防累计绕回成负数；正常远达不到
  }
  if ((LONG)Us > Eng->WStat.OffSlotBackMax) {
    InterlockedExchange(&Eng->WStat.OffSlotBackMax, (LONG)Us);
  }
  return Us;
}

// 公平让出的占位只在确认离槽后生效：组不参与绑槽（销毁 / 系统挂起 / 已空等）时清掉离槽占位标记。
static VOID
RkgGroupFairHoldClearOffSlotLocked (RKG_GROUP *G)
{
  if (G->KeepSlot == RKG_JT_KEEP_FAIR_HOLD && G->Slot < 0) {
    G->KeepSlot = -1;
  }
}

// 公平让出的冻结组确认离槽后先在槽外留一个时间片，让等待组拿到端点；未到点返回 TRUE（延后绑回），
// 到点后清掉占位与起始时间并返回 FALSE，按正常路径绑回。
static BOOLEAN
RkgGroupFairHoldDeferredLocked (RKG_GROUP *G, const PRKG_ENGINE Eng, ULONG64 Now)
{
  ULONG64 Hold;

  if (G->Slot >= 0 || G->KeepSlot != RKG_JT_KEEP_FAIR_HOLD) {
    return FALSE;
  }
  Hold = RkgGroupSliceTicks(G, Eng);
  if (G->WaitSince != 0 && Hold != 0 && Now < G->WaitSince + Hold) {
    return TRUE;
  }
  G->KeepSlot = -1;
  G->WaitSince = 0;
  return FALSE;
}

_Use_decl_annotations_
BOOLEAN
RkgSchedBindWaitingLocked (PRKG_ENGINE Eng)
{
  PLIST_ENTRY E;
  BOOLEAN     Waiting = FALSE;
  BOOLEAN     SuspendTried = FALSE;                // 本轮已试过换出（每轮最多换出 1 个）
  BOOLEAN     Focus = FALSE;                       // 本轮是焦点出现的让出检查
  ULONG       Tier;
  ULONG64     Now = GpuNow100ns();
  ULONG64     OldestSince = 0;                     // 本轮之后仍等绑槽的组里等得最久的那个（未绑槽看护的发布值）
  ULONG       OldestGroup = 0;
  RkgLockAssertHeld(&Eng->SchedLock);

  // 焦点出现（NotifyFocusPresent）→ 本轮做一次让出检查。让出检查允许轮转跳过时间片的等待（Eng->FocusYield，
  // RkgSchedRotateLocked 消费），把在槽的低档忙组换出去给等槽的高档组；没有可换的组时什么也不做，只计数。
  if (InterlockedExchange(&Eng->FocusPresent, 0) != 0) {
    Focus = TRUE;
    Eng->FocusYield = TRUE;
    InterlockedIncrement(&Eng->FocusChecks);
  }

  // 取组次序——HIGH 等槽组先拿槽（rank 5..0 逐级扫，同档沿用链序）；同档 REALTIME 排最前
  //（rank = 档位 × 2 + 排最前，见 RkgHwqGroupRank；扫描上界含最高的 5）。循环体不随外套层缩进（控制改动面）
  for (Tier = RKG_HWQ_GROUP_RANK_COUNT; Tier-- > 0; ) {
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP   *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
    RKG_VM      *Vm = G->Vm;
    PRKG_PROCESS P = Vm->Process;
    BOOLEAN      Linked;
    ULONG64      Root;
    NTSTATUS     St;
    ULONG        Attempt;

    // SUSPENDED 组有作业 = 重进槽（RESUME）；轮转冻结中的组（没待发作业但 InFlight 非空）也排回，RESUME 后
    // 接着运行完冻结作业；绑槽判据保留（挂起期间 VidMm 可能静默脱链预留区）。系统挂起的组不绑，
    // 等 ResumeContext 清标记。
    if (G->Slot >= 0 || (G->State != RKG_GROUP_CREATED && G->State != RKG_GROUP_SUSPENDED) || G->Destroyed ||
        G->SuspOsSuspended ||
        (!RkgGroupHasPending(G) && !RkgGroupFrozen(G)) || RkgGroupHeldBlocked(G)) {   // 被抢占扣着的等重提交认领
      G->WaitSince = 0;                                // 不在等槽（已绑上 / 没活了）：撤掉轮转武装
      RkgGroupFairHoldClearOffSlotLocked(G);
      G->UnboundSince = 0;                             // 不在等绑槽（在槽 / 没活 / 不该绑）：未绑槽看护不再算它
      if (G->Slot >= 0 && RkgGroupCanRun(G) && RkgGroupHasWorkLocked(G)) {
        RkgHwqSchedLogGroupState(Eng, G, RKG_HWQ_SCHED_LOG_STATE_RUNNING);
      }
      if (G->Slot < 0 && !RkgGroupHasWorkLocked(G)) {
        RkgHwqSchedLogGroupState(Eng, G, RKG_HWQ_SCHED_LOG_STATE_IDLE);
      }
      continue;
    }
    if (RkgGroupFairHoldDeferredLocked(G, Eng, Now)) {
      Waiting = TRUE;                                  // 让主循环 10 ms 后再看（到期绑回）
      continue;
    }
    if (RkgGroupRank(G) != Tier) { continue; }         // 本轮先取更高档；同档 REALTIME 在前
    if (G->UnboundSince == 0) {
      // 没经提交路径就开始等的组（轮转冻结的组等）：从这一轮起算。起算处同时计数，offslot 与回槽次数才一一对应
      //（Backs ≤ Submits）。
      if (RkgGroupOffSlotWaitStart(G, Now)) {
        InterlockedIncrement(&Eng->WStat.OffSlotSubmits);
      }
    }
    RkgHwqSchedLogGroupState(Eng, G, RKG_HWQ_SCHED_LOG_STATE_READY); // 有工作且允许参与绑槽
    Linked = RkgProcessResvLinked((HANDLE)P);       // 预留区上级项全部链接；进程已 DestroyProcess → FALSE
    Root = (Vm->RootPa != 0) ? Vm->RootPa : ((P != NULL) ? P->RootPaSeen : 0);
    if (!Linked || Root == 0) {
      if (!G->BindWaitLogged) {
        G->BindWaitLogged = TRUE;
        InterlockedIncrement(&Eng->WStat.BindWaits);
        GpuLog('W', "sched: wddm group %u has work but cannot bind yet: reservation %s (process %p), root %llx (vm %u); "
               "jobs stay pending, retried every round", G->Handle, Linked ? "linked" : "NOT linked", P, Root, Vm->Id);
      }
      Waiting = TRUE;
      if (OldestSince == 0 || G->UnboundSince < OldestSince) {
        OldestSince = G->UnboundSince;
        OldestGroup = G->Handle;
      }
      continue;
    }
    for (Attempt = 0; Attempt < 2; Attempt++) {
      St = RkgGroupBindStartLocked(Eng, G);
      if (NT_SUCCESS(St)) {
        ULONG64 BackUs = RkgSchedNoteOffSlotBackLocked(Eng, G, GpuNow100ns());   // 这一笔提交等了多久才回到槽（offslot 的读数）

        InterlockedIncrement(&Eng->WStat.Binds);
        G->KeepSlot = -1;                            // 原槽的优先取回用过就作废（命中与否由 BindStart 按世代号计 SlotKept）
        GpuLog('I', "sched: wddm group %u bound: CSG %ld AS%ld fw prio %u, root %llx from %s, ring0 %llx syncobjs %llx (reservation "
               "linked, waited %llu us off slot)", G->Handle, G->Slot, Vm->AsId, G->FwPrio, Vm->RootPa,
               Vm->RootFromDdi ? "SetRootPageTable" : "lvl-3 UPDATE", G->Queues[0]->Ring->GpuVa, G->Syncobjs->GpuVa, BackUs);
        break;
      }
      if (St == STATUS_DEVICE_BUSY && !SuspendTried) {
        // 槽满换一个空闲组腾槽 / AS 满按 VM 整组换出、槽满先过 AS 门（都在 RkgSchedMakeRoomLocked），同轮重试一次。腾槽成功才占本轮名额：
        // 门挡下 / 无可换不占（后面已有 AS 仅缺槽的组还能换）；SUSPEND 失败已置 Faulted，MakeRoom 入口挡后续
        if (RkgSchedMakeRoomLocked(Eng, G)) {
          SuspendTried = TRUE;
          continue;
        }
      }
      if (St == STATUS_DEVICE_BUSY || St == STATUS_DEVICE_NOT_READY) {
        // 没有空 CSG 槽 / 没有空 AS / 根表还没落到 VM：下轮再试，不是错误
        if (!G->BindWaitLogged) {
          G->BindWaitLogged = TRUE;
          InterlockedIncrement(&Eng->WStat.BindWaits);
          GpuLog('W', "sched: wddm group %u bind deferred 0x%08x (no free CSG slot / AS, or root not recorded yet); retried every round",
                 G->Handle, St);
        }
        Waiting = TRUE;
        break;
      }
      InterlockedIncrement(&Eng->WStat.BindFails);
      GpuLog('E', "sched: wddm group %u bind/start failed 0x%08x (slot %ld state %u)%s", G->Handle, St, G->Slot, G->State,
             (G->Slot >= 0) ? ": kept in slot until reset" : ": pending jobs failed");
      if (G->Slot < 0) {
        G->Destroyed = TRUE;
        RkgGroupKillLocked(G, RKG_KILL_BIND_FAIL);     // 待发作业带错完成，fence 仍然退役
      }
      break;
    }
    if (G->Slot >= 0 || G->Destroyed) {
      G->UnboundSince = 0;                             // 绑上了，或绑不上被终止（作业已带错完成）
    } else if (OldestSince == 0 || G->UnboundSince < OldestSince) {
      OldestSince = G->UnboundSince;                   // 这一轮没绑上（槽 / AS 满、根表未到）：仍在等
      OldestGroup = G->Handle;
    }
  }
  }
  // 槽未满的同槽同档端点饥饿：绑槽这一趟之后查一次受控让出（helper 自己按 HwSch / 时间片 / 守卫与 RotateDue 放行，
  // 不满足时零固件流量）。放在绑槽之后：本轮若有等槽组先用空闲换出 / 时间片轮转。
  (VOID)RkgSchedFairYieldLocked(Eng);
  RkgBindWatchPublish(Eng, OldestGroup, OldestSince); // 没有组在等时发布 0，看护定时器到期后不再布置
  if (Focus) {                                     // 这一次让出检查的结果（轮转成功会清掉 FocusYield）
    BOOLEAN Rotated = (BOOLEAN)(Eng->FocusYield == FALSE);

    Eng->FocusYield = FALSE;
    if (Rotated) {
      GpuLog('I', "sched: focus present: yield check #%ld rotated one in-slot group out without waiting a time slice",
             Eng->FocusChecks);
    } else {
      // 每次呈现都可能走到，按提交频率出现：首次与每 1024 次一行，行尾 skip #n 是 FocusSkipped 的累计数，
      // 见 rk3588gpu.h 的 GpuLogSampled
      LONG n = InterlockedIncrement(&Eng->FocusSkipped);

      if (GpuLogSampled(n, 1)) {
        GpuLog('D', "sched: focus present: yield check #%ld found nothing to rotate (no higher-band group waiting, or no idle "
               "interchangeable group) (skip #%ld)", Eng->FocusChecks, n);
      }
    }
  }
  return Waiting;
}

// panthor_ioctl_group_get_state（panthor_drv.c）。G 由调用方（escape.c）按 hContext → RKG_CONTEXT.Group
// 取好并在调用期间持引用（escape.c 侧 RkgGroupGet/Put + RkgGroupReleaseDrain，与旧形态的收尾同序）；group_handle 入参
// 字段保留（WDDM 组不在句柄表里、Handle 只作日志编号），非 0 → EINVAL；pad 仍拒。SchedLock 下读三个状态位
// 同前（Put/Drain 不在本函数——引用不是这里拿的）。
_Use_decl_annotations_
NTSTATUS
RkgGroupEscGetState (_In_ RKG_GROUP *G, _Inout_ struct rkgpu_panthor_group_get_state *Args)
{
  PRKG_ENGINE Eng = G->Eng;

  if (Args->group_handle != 0 || Args->pad != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(Args, sizeof(*Args));                // panthor 整个结构清零（含 group_handle）
  RkgLockAcquire(&Eng->SchedLock);
  if (G->Timedout) {
    Args->state |= RKGPU_PANTHOR_GROUP_STATE_TIMEDOUT;
  }
  if (G->FatalQueues != 0) {
    Args->state |= RKGPU_PANTHOR_GROUP_STATE_FATAL_FAULT;
    Args->fatal_queues = G->FatalQueues;
  }
  if (G->Innocent) {
    Args->state |= RKGPU_PANTHOR_GROUP_STATE_INNOCENT;
  }
  RkgLockRelease(&Eng->SchedLock);
  return STATUS_SUCCESS;
}

// ---- 单引擎复位的受害组终止（复位第 8 步） ----

// 受害组表里有没有这个编号。表来自 ER1 的判定（RKG_ER_PLAN.Victims），按组的日志编号认组。
static BOOLEAN
RkgVictimListed (const ULONG *Victims, ULONG Count, ULONG Handle)
{
  ULONG i;

  for (i = 0; i < Count; i++) {
    if (Victims[i] == Handle) {
      return TRUE;
    }
  }
  return FALSE;
}

// 复位第 8 步：只终止传进来的受害组，其余组留在槽上或保持挂起。
// 在槽 ACTIVE 的受害组一次全发 TERMINATE、写一次门铃寄存器、逐槽等 ack；全部 ack 后逐组收尾：收残留事件、复位 CS 槽、
// 解绑、按整卡的终止后处理带错完成并丢掉保留项。任一槽 100 ms 不 ack：照现有规则置判死（原因 2），不继续收尾，
// 发出 TERMINATE 的组留在槽里（槽引用保住接口页与挂起缓冲），由整卡复位收拾。
// 已挂起 / 不在槽的受害组只做簿记：置 DEAD、带错完成、丢掉保留项。
// ack 会把组状态置为 TERMINATED，收尾循环不能据此跳过刚终止的组（RkgErVictimNeedsFinish）。
// 调用者持 HwGate 独占与 SchedLock（与 RkgSchedKillAll / RkgSchedPreReset 同口径）。返回收尾的组数；
// *AckFailSlot = 不 ack 的槽号（-1 = 全部 ack）。
_Use_decl_annotations_
ULONG
RkgSchedTerminateVictimsLocked (PRKG_ENGINE Eng, const ULONG *Victims, ULONG VictimCount, PLONG AckFailSlot,
                                RKG_ER_VICTIM_OUT *Vic, ULONG VicCap)
{
  BOOLEAN         HwOk = RkgSchedHwOk(Eng);
  BOOLEAN         CulpritKnown = FALSE;
  RKG_CSG_UPD_CTX C;
  ULONG           Mask;
  ULONG           Done = 0;
  ULONG           VicN = 0;
  ULONG           s;
  PLIST_ENTRY     E;
  RkgHwGateAssertExclusive(Eng);
  RkgLockAssertHeld(&Eng->SchedLock);

  *AckFailSlot = -1;
  /* 找已知主因组：复位前已置 Timedout / Fatal / FatalQueues 的组，以及驱动先杀、带 PendInvalidate 等本次
     ResetHwEngine 作废的真凶（已 TERMINATED、不在受害表里）。找到就把其余受害组按连带处理，不再用
     "有没有未完成作业"猜；一个都没有时认不出主因，下面一律按主因（文档写明这条限制）。 */
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    if (G->State != RKG_GROUP_DEAD &&
        RkgErCulpritMark(G->Timedout ? 1u : 0u, G->Fatal ? 1u : 0u, G->FatalQueues,
                         (G->PendInvalidate != 0) ? 1u : 0u) != 0) {
      CulpritKnown = TRUE;
      break;
    }
  }
  RkgCsgUpdInit(&C);
  if (HwOk) {
    for (s = 0; s < Eng->CsgSlotCount; s++) {
      RKG_GROUP *G = Eng->Slots[s].Group;

      if (G != NULL && G->State == RKG_GROUP_ACTIVE && RkgVictimListed(Victims, VictimCount, G->Handle)) {
        RkgCsgUpdQueue(&C, s, CSF_CSG_STATE_TERMINATE, CSF_CSG_STATE_MASK);
      }
    }
  }
  Mask = C.UpdateMask;
  if (!NT_SUCCESS(RkgCsgUpdApplyLocked(Eng, &C))) {
    for (s = 0; s < Eng->CsgSlotCount && (C.TimedoutMask & (1u << s)) == 0; s++) {
    }
    {
      RKG_GROUP *G = (s < Eng->CsgSlotCount) ? Eng->Slots[s].Group : NULL;

      GpuLog('E', "sched: engine-reset: CSG %u terminate not acked (group %u, field Ack, timeout 100 ms, unacked slots %02lx): "
             "engine faulted, reason %u, escalate to adapter reset", s, (G != NULL) ? G->Handle : 0u, C.TimedoutMask,
             RKGPU_RESET_CSG_ACK_TIMEOUT);
    }
    RkgSchedNoteCsgAckTimeout(Eng, C.TimedoutMask);     // 没应答的这几个槽：复位前只跳过它们
    RkgResetRequest(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
    *AckFailSlot = (LONG)s;
    return 0;                                        // 固件不可信：不解绑、不收尾
  }

  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
    ULONG      InFlight;
    BOOLEAN    Terminate;
    BOOLEAN    Listed;

    if (!RkgVictimListed(Victims, VictimCount, G->Handle)) {
      continue;                                      // 不是受害组：槽、环与现场都不动
    }
    // 本函数刚发 TERMINATE 并收到 ack 的槽上的组：状态已被 csg_slot_sync_state_locked 置为 TERMINATED，
    // 但槽、未完成作业与环都还没收。不按 RkgErVictimNeedsFinish 判时会把刚终止的组当成已收掉而跳过，Done 停在 0。
    Terminate = (BOOLEAN)(G->Slot >= 0 && ((Mask >> (ULONG)G->Slot) & 1u) != 0);
    if (!RkgErVictimNeedsFinish(G->State, Terminate ? 1u : 0u)) {
      continue;                                      // 调用前就已经 DEAD / TERMINATED：不重复收尾
    }
    RkgGroupGet(G);                                  // 解绑会放槽引用：本项结束前对象不能进释放链
    if (G->Slot >= 0) {
      LONG Slot = G->Slot;

      RkgGroupTermSyncLocked(Eng, G, HwOk);         // 收残留事件与已完成的作业，复位 CS 槽（与整卡同一份）
      InFlight = RkgGroupInFlight(G);                // 只用于日志：主因由复位前已置的 Timedout 认
      RkgGroupResetVerdictLocked(G, CulpritKnown);
      G->State = RKG_GROUP_DEAD;
      {
        // 引擎复位判出肇事组的那一行加与页错误、作业超时相同的归属后缀，并把这台
        // 虚拟机的作业超时计数加一。只有 culprit 行加（vmpolicy.h 的 RkgPvErCulpritAttr：无辜组 aborted 不是
        // 肇事者，宿主进程与无辜组的行不带归属后缀）；三种形态与页错误行一致。组持 VM 引用、VM 持
        // 进程引用，调用处持 HwGate 独占与 SchedLock（KMUTEX，PASSIVE_LEVEL），解引用安全。
        RKG_VM_ATTR    A;
        PRKG_PROCESS   W = NULL;
        CHAR           VmText[RKG_PV_ATTR_TEXT_MAX];

        RkgProcessVmAttr((G->Vm != NULL) ? G->Vm->Process : NULL, &A, &W);
        A.Attr = RkgPvErCulpritAttr((G->Innocent != FALSE) ? 1u : 0u,
                                    ((G->Vm != NULL && G->Vm->Process != NULL && G->Vm->Process->VmProcess != 0)) ? 1u : 0u,
                                    (A.Attr == 2u) ? 1u : 0u);
        if (A.Attr == 2u && W != NULL) {
          A.Count = (ULONG)InterlockedIncrement(&W->VmTimeouts);
        }
        GpuLog('W', "sched: engine-reset group %u CSG %ld: %s (in-flight %u, held %lu, terminate %u)%s", G->Handle, Slot,
               G->Innocent ? "aborted" : "culprit", InFlight, G->HeldCount, Terminate ? 1u : 0u,
               RkgProcessVmAttrFormat(&A, "timeouts", VmText, sizeof(VmText)));
      }
      RkgGroupUnbindLocked(G);
    } else {
      ULONG Prev = G->State;

      if (G->State != RKG_GROUP_CREATED && G->State != RKG_GROUP_SUSPENDED) {
        RkgGroupPut(G);
        continue;                                    // 既不在槽也不在两种可终止状态：不动
      }
      InFlight = RkgGroupInFlight(G);                // 冻结在挂起缓冲里的作业（MidHeld），只用于日志
      RkgGroupResetVerdictLocked(G, CulpritKnown);
      G->State = RKG_GROUP_DEAD;
      {
        // 不在槽的受害组与在槽的同一规则——引擎复位判出肇事组（culprit）的那一行加
        // 与页错误、作业超时相同的归属后缀（vmpolicy.h 的 RkgPvErCulpritAttr），并把这台虚拟机的作业超时计数加一；
        // 无辜组（aborted）与宿主进程的行不带归属后缀。
        RKG_VM_ATTR    A;
        PRKG_PROCESS   W = NULL;
        CHAR           VmText[RKG_PV_ATTR_TEXT_MAX];

        RkgProcessVmAttr((G->Vm != NULL) ? G->Vm->Process : NULL, &A, &W);
        A.Attr = RkgPvErCulpritAttr((G->Innocent != FALSE) ? 1u : 0u,
                                    ((G->Vm != NULL && G->Vm->Process != NULL && G->Vm->Process->VmProcess != 0)) ? 1u : 0u,
                                    (A.Attr == 2u) ? 1u : 0u);
        if (A.Attr == 2u && W != NULL) {
          A.Count = (ULONG)InterlockedIncrement(&W->VmTimeouts);
        }
        GpuLog('W', "sched: engine-reset group %u off slot (was %s): %s (in-flight %u, held %lu, terminate 0)%s", G->Handle,
               (Prev == RKG_GROUP_SUSPENDED) ? "suspended" : "created", G->Innocent ? "aborted" : "culprit", InFlight,
               G->HeldCount, RkgProcessVmAttrFormat(&A, "timeouts", VmText, sizeof(VmText)));
      }
    }
    // 记下收尾的组与它的硬件上下文句柄（Innocent 已在上面的分支里定好：1 = 旁观者，作废时置连带位）。
    Listed = FALSE;
    if (Vic != NULL && VicN < VicCap) {
      Vic[VicN].Group = G->Handle;
      Vic[VicN].Innocent = (G->Innocent != 0) ? 1u : 0u;
      Vic[VicN].hHwContext = G->hHwContext;
      VicN++;
      Listed = TRUE;
    }
    // 受害表只有 ResetHwEngine 给：组随后要被作废时，这次收尾里带错退役的作业暂不写进度栅栏（hwq.c）
    G->HwqHoldArm = (Vic != NULL) ? RkgHwqHoldArmGroup(G, Listed, (UCHAR)RKG_HWQ_HOLD_SRC_RESET)
                                  : (UCHAR)RKG_HWQ_HOLD_SRC_NONE;
    RkgGroupTermPostLocked(G, FALSE);                // 与整卡同一收尾：带错完成 + 丢保留项
    G->HwqHoldArm = (UCHAR)RKG_HWQ_HOLD_SRC_NONE;
    RkgGroupPut(G);
    Done++;
  }
  return Done;
}

// ---- 挂起请求的致命错误收尾（Locked） -------------------------------------------------------------------------------
// 判定在 engreset_calc.c 的 RkgErSuspendPlan。

// 读这个槽待处理的 CS 致命错误 / 故障。只看 CS 的 req/ack 事件位——与中断收尾同一判法（RkgCsProcessIrqLocked）；
// CS 输出的 Fatal/Fault 字段可能是上一次的旧值，单独看会把好组判成致命错误。CSG 的 cs_irq 位也不参与：
// 它同时承载 TILER_OOM 等可恢复事件。只读接口页，不改任何位。
// 输出第一个致命事件的 CS 号、异常码与 info（没有致命、只有故障时给第一个故障的），供日志。
// 事件位图并进 In 已有的位（调用者先填了挂起在途期间已被应答的 CS_FAULT，suspack.h 的"挂起在途期间的 CS 故障"）。
// 返回 TRUE = 有未应答的致命错误或故障（BadCs、BadCode、BadInfo 有效）。
static BOOLEAN
RkgCsgScanCsFaultLocked (PRKG_ENGINE Eng, ULONG Slot, RKG_ER_SUSPEND_INPUT *In, PULONG BadCs, PULONG BadCode,
                         PULONG64 BadInfo)
{
  BOOLEAN FatalSeen = FALSE;
  BOOLEAN FaultSeen = FALSE;
  ULONG   FatalCs = 0, FaultCs = 0, FatalCode = 0, FaultCode = 0, FatalAt = 0, FaultAt = 0, i;
  ULONG64 FatalInfo = 0, FaultInfo = 0;

  KeMemoryBarrier();
  for (i = 0; i < Eng->CsSlotCount; i++) {
    volatile CSF_CS_INPUT  *CsIn = Eng->Slots[Slot].CsIn[i];
    volatile CSF_CS_OUTPUT *CsOut = Eng->Slots[Slot].CsOut[i];
    ULONG                   Evts = (CsIn->Req ^ CsOut->Ack) & (CSF_CS_FATAL | CSF_CS_FAULT);

    if ((Evts & CSF_CS_FATAL) != 0) {
      FatalCs |= 1u << i;
      if (!FatalSeen) {
        FatalSeen = TRUE;
        FatalAt = i;
        FatalCode = CsOut->Fatal;
        FatalInfo = CsOut->FatalInfo;
      }
    }
    if ((Evts & CSF_CS_FAULT) != 0) {
      FaultCs |= 1u << i;
      if (!FaultSeen) {
        FaultSeen = TRUE;
        FaultAt = i;
        FaultCode = CsOut->Fault;
        FaultInfo = CsOut->FaultInfo;
      }
    }
  }
  In->FatalCs |= FatalCs;
  In->FaultCs |= FaultCs;
  In->FatalCode = FatalCode;
  *BadCs = FatalSeen ? FatalAt : FaultAt;
  *BadCode = FatalSeen ? FatalCode : FaultCode;
  *BadInfo = FatalSeen ? FatalInfo : FaultInfo;
  return (BOOLEAN)(FatalSeen || FaultSeen);
}

// 挂起请求每一步（RkgCsgSuspendStepLocked）判定怎么推进：读 CS 事件位并进 SIn，再按 RkgErSuspendPlan 判定。调用者已把
// 这一笔请求在途期间被应答掉的 CS_FAULT 填进 SIn->FaultCs（Origin 是请求的发起方，只进原因行）。
// 返回 RKG_ER_SUSPEND_FATAL 时已写原因行并应答 CS 事件——固件在事件没应答时不处理 CSG 状态请求；随后由调用者按
// RkgSuspStepActs 收掉这个 CSG（挂起已确认就先解绑，再走杀组路径：在槽就 TERMINATE 等 ack，已离槽就只做簿记），
// 组的包带错完成。不排复位，引擎仍然用。其余结果只做判定。
static ULONG
RkgCsgSuspendPlanLocked (PRKG_ENGINE Eng, ULONG Slot, RKG_ER_SUSPEND_INPUT *SIn, ULONG Origin, ULONG64 Us)
{
  RKG_GROUP *G = Eng->Slots[Slot].Group;
  ULONG      During = SIn->FaultCs;                   // 挂起在途期间已被应答掉的 CS_FAULT（下面的扫描再并上未应答的）
  ULONG      BadCs = 0, BadCode = 0, Plan;
  ULONG64    BadInfo = 0;
  BOOLEAN    Pending;

  Pending = RkgCsgScanCsFaultLocked(Eng, Slot, SIn, &BadCs, &BadCode, &BadInfo);
  Plan = RkgErSuspendPlan(SIn);
  if (Plan != RKG_ER_SUSPEND_FATAL) {
    return Plan;
  }
  if (Pending) {
    GpuLog('W', "sched: CSG %u suspend ended (group %u, 0x%08x acked %08x state %u, %llu us) with a pending %s on CS %u "
           "(exception 0x%x data 0x%x info 0x%llx): fatal finish this CSG only, treat it as yielded",
           Slot, G->Handle, SIn->Status, SIn->Acked, SIn->State, Us, (SIn->FatalCs != 0) ? "fatal error" : "fault", BadCs,
           CSF_CS_EXCEPTION_TYPE(BadCode), CSF_CS_EXCEPTION_DATA(BadCode), BadInfo);
  }
  if (During != 0) {
    RkgCsgSuspFaultLogLocked(Slot, G, SIn, Origin, During, Us, "acknowledged by the event round before the check");
  }
  if (Pending && RkgDeferFatalEng == Eng) {            // 推迟中的这次事件由挂起检查收走（一次性用掉），
    (VOID)RkgErDeferSuspendTakes(&RkgDeferFatal, G->Handle, Slot, BadCs);   // 下面的事件应答不再被推迟挡住
  }
  RkgCsgProcessIrqLocked(Eng, Slot, FALSE);            // 应答 CS 事件（含 CS_FATAL / CS_FAULT），置 FatalQueues
  // 解绑（挂起其实已确认时）与终止由调用者按 RkgSuspStepActs 做
  return Plan;
}

// ---- 断电前挂起全部在槽组（Locked） ----
// 顺序照 panthor_sched_suspend
//（ref/linux/panthor/panthor_sched.c:2826-2956）：能运行的发 SUSPEND、其余发 TERMINATE，一次写完一次写门铃寄存器、逐槽等 ack；
// 挂起超时的组改发终止、只作废它；有挂起确认就清 L2 与 LSC，清失败时刚挂起的组全部终止；最后全部解绑离槽。
// 能运行的组先过挂起门（RkgGroupSuspendGate，与换出共用）：预留区不可达时 SUSPEND 的现场写回会触发根级写页错误，
// 这个组改发 TERMINATE（不写回），按终止的组收尾，恢复后不再 RESUME。
// 与现有杀组的差别：挂起确认的组不置 TERMINATED、不带错完成，状态记 SUSPENDED，组对象、环、接口页、同步对象与
// 挂起缓冲都保留（恢复后按 RESUME 续跑）。调用者持 HwGate 独占与 SchedLock、PASSIVE 级。

static LONG RkgPsUnlinkedTerms;                      // 断电前挂起时因预留区不可达改发终止的组数（日志去重用）

static PCSTR
RkgPsActName (ULONG Act)
{
  switch (Act) {
  case RKG_PS_ACT_SUSPEND:
    return "suspend";
  case RKG_PS_ACT_TERMINATE:
    return "terminate";
  default:
    return "none";
  }
}

static PCSTR
RkgPsResName (ULONG Res)
{
  switch (Res) {
  case RKG_PS_SLOT_KEPT:
    return "kept suspended";
  case RKG_PS_SLOT_ALREADY:
    return "kept suspended (was already suspended)";
  case RKG_PS_SLOT_TERM_RUNNING:
    return "terminated (cannot run)";
  case RKG_PS_SLOT_TERM_NOACK:
    return "terminated (terminate not acked)";
  case RKG_PS_SLOT_TERM_TIMEOUT:
    return "terminated (suspend timed out)";
  case RKG_PS_SLOT_TERM_FLUSH:
    return "terminated (cache flush failed)";
  case RKG_PS_SLOT_TERM_UNLINKED:
    return "terminated (reservation not linked)";
  default:
    return "empty";
  }
}

static PCSTR
RkgPsResultName (ULONG Result)
{
  switch (Result) {
  case RKG_PS_ALL_SUSPENDED:
    return "all suspended";
  case RKG_PS_MIXED:
    return "mixed";
  case RKG_PS_ALL_TERMINATED:
    return "all terminated";
  case RKG_PS_FLUSH_FAIL:
    return "flush failed";
  default:
    return "empty";
  }
}

_Use_decl_annotations_
NTSTATUS
RkgSchedSuspendAllLocked (PRKG_ENGINE Eng)
{
  RKG_PS_IN       In;
  RKG_PS_PLAN     Plan;
  RKG_CSG_UPD_CTX C;
  RKG_CSG_SUSP    Rec[RKG_PS_SLOTS];
  ULONG           Act[RKG_PS_SLOTS];
  ULONG           Slots = Eng->CsgSlotCount;
  ULONG           Esc;
  ULONG           EscFail = 0;
  ULONG           i;
  ULONG64         T0;
  ULONG64         Us = 0, EscUs = 0, FlushUs = 0;
  NTSTATUS        St;
  NTSTATUS        Ret;
  BOOLEAN         HwOk = RkgSchedHwOk(Eng);
  BOOLEAN         AnySuspend = FALSE;
  RkgHwGateAssertExclusive(Eng);
  RkgLockAssertHeld(&Eng->SchedLock);

  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(&Plan, sizeof(Plan));
  RtlZeroMemory(Act, sizeof(Act));
  RtlZeroMemory(Rec, sizeof(Rec));
  if (Slots > RKG_PS_SLOTS) {
    Slots = RKG_PS_SLOTS;
  }
  In.SlotCount = Slots;
  In.HwOk = HwOk ? 1u : 0u;

  // 每槽的占用与第一次请求（纯函数判，与主机单测同一份）。预留区不可达只对能运行的组起作用：挂起门对其余组回
  // RKG_RG_NONE，它们照旧按不能运行发终止或不发。已有挂起请求的槽照样排进这一批：SUSPEND 是状态值，重写不改变请求，
  // 这一批等它确认；请求记录的快照留到解绑之后按发起方收尾（系统挂起报完成）。
  for (i = 0; i < Slots; i++) {
    RKG_GROUP   *G = Eng->Slots[i].Group;
    PRKG_PROCESS P;
    LONG         Nth;

    if (G == NULL) {
      continue;
    }
    Rec[i] = Eng->Slots[i].Susp;
    In.Slots[i].Present = 1;
    In.Slots[i].State = G->State;
    In.Slots[i].CanRun = RkgGroupCanRun(G) ? 1u : 0u;
    In.Slots[i].Unlinked = (RkgGroupSuspendGateLocked(G, i, RKG_RG_CAUSE_PWRSUSP) == RKG_RG_KEEP_UNMAPPED) ? 1u : 0u;
    Act[i] = RkgPsSlotRequestResv(1u, In.Slots[i].State, In.Slots[i].CanRun, In.Slots[i].Unlinked);
    if (In.Slots[i].Unlinked != 0) {
      P = G->Vm->Process;
      Nth = InterlockedIncrement(&RkgPsUnlinkedTerms);
      if (Nth <= 8 || (Nth % 256) == 0) {
        GpuLog('W', "pwrsave: CSG %u group %u (vm %u, process %p pid %p): the reservation is not linked, a suspend would write "
               "the CS state (tiler heap context) into it; terminate requested instead, the CS state is lost and the group is "
               "not resumed (occurrence %ld)", i, G->Handle, G->Vm->Id, P, (P != NULL) ? P->Pid : NULL, Nth);
      }
    }
  }

  // 第一批：一次写完、一次写门铃寄存器，按固件确认上限（suspack.h）等全部槽确认
  RkgCsgUpdInit(&C);
  C.TimeoutMs = (ULONG)(RKG_CSG_SUSPEND_TIMEOUT_US / 1000u);
  if (HwOk) {
    for (i = 0; i < Slots; i++) {
      if (Act[i] != RKG_PS_ACT_NONE) {
        RkgCsgUpdQueue(&C, i, (Act[i] == RKG_PS_ACT_SUSPEND) ? CSF_CSG_STATE_SUSPEND : CSF_CSG_STATE_TERMINATE,
                       CSF_CSG_STATE_MASK);
      }
    }
  }
  T0 = GpuNow100ns();
  (VOID)RkgCsgUpdApplyLocked(Eng, &C);               // 确认了状态域的槽已按 ack 同步组状态
  Us = (GpuNow100ns() - T0) / 10u;
  for (i = 0; i < Slots; i++) {
    if ((C.UpdateMask & (1u << i)) == 0) {
      continue;
    }
    In.Slots[i].AckOk = ((C.TimedoutMask & (1u << i)) == 0) ? 1u : 0u;
    if (Act[i] == RKG_PS_ACT_SUSPEND && In.Slots[i].AckOk != 0) {
      AnySuspend = TRUE;
    }
  }

  // 清 L2 与 LSC：挂起现场这时才保证写回内存。与解绑同序（panthor 在解绑前清）。失败不在这里收尾，交给纯函数改判。
  if (AnySuspend) {
    T0 = GpuNow100ns();
    St = RkgFlushCaches(Eng);
    FlushUs = (GpuNow100ns() - T0) / 10u;
    In.FlushFailed = NT_SUCCESS(St) ? 0u : 1u;
  }
  (VOID)RkgPsPlan(&In, &Plan);

  // 挂起超时的组：改发终止，只作废它自己（panthor_sched_suspend 的升级）。第二批同样一次写完、一次写门铃寄存器，等 100 ms。
  Esc = Plan.EscalateMask;
  if (Esc != 0) {
    RkgCsgUpdInit(&C);
    for (i = 0; i < Slots; i++) {
      if ((Esc & (1u << i)) != 0) {
        RkgCsgUpdQueue(&C, i, CSF_CSG_STATE_TERMINATE, CSF_CSG_STATE_MASK);
      }
    }
    T0 = GpuNow100ns();
    (VOID)RkgCsgUpdApplyLocked(Eng, &C);
    EscUs = (GpuNow100ns() - T0) / 10u;
    EscFail = C.TimedoutMask;
  }

  // 逐槽收尾：保留的只解绑；终止的收残留事件、带错完成。每槽一行日志（槽号、组、动作、ack 结果、去向）。
  for (i = 0; i < Slots; i++) {
    RKG_GROUP *G = Eng->Slots[i].Group;
    ULONG      Res = Plan.Slots[i].Res;
    BOOLEAN    Off = FALSE;

    if (G == NULL) {
      GpuLog('D', "pwrsave: CSG %u: empty", i);
      continue;
    }
    RkgGroupGet(G);
    switch (Res) {
    case RKG_PS_SLOT_KEPT:
      if (HwOk) {
        RkgCsgProcessIrqLocked(Eng, i, FALSE);       // 挂起前的残留事件（已完成作业的 SYNC_UPDATE 等）
      }
      if (G->Slot >= 0) {
        RkgGroupUnbindLocked(G);                     // 状态已由 csg_slot_sync_state_locked 记成 SUSPENDED
        InterlockedIncrement(&Eng->WStat.Suspends);
        Off = TRUE;
      }
      break;
    case RKG_PS_SLOT_ALREADY:
      if (G->Slot >= 0) {
        RkgGroupUnbindLocked(G);
        Off = TRUE;
      }
      break;
    case RKG_PS_SLOT_TERM_TIMEOUT:
      InterlockedIncrement(&Eng->WStat.SuspendTimeouts);
      // fall through
    case RKG_PS_SLOT_TERM_RUNNING:
    case RKG_PS_SLOT_TERM_NOACK:
    case RKG_PS_SLOT_TERM_FLUSH:
    case RKG_PS_SLOT_TERM_UNLINKED:                  // 预留区不可达：没有现场可存，与不能运行的组同样收尾
      // 与杀组同一份收尾（收事件、收已完成作业、ACTIVE 的组复位 CS 槽并置 TERMINATED）；清缓存失败的组不再访问接口页
      RkgGroupTermSyncLocked(Eng, G, (BOOLEAN)(HwOk && Res != RKG_PS_SLOT_TERM_FLUSH));
      G->State = RKG_GROUP_TERMINATED;                // 挂起确认后清缓存失败的组（已是 SUSPENDED）也走这里：不再 RESUME
      if (G->Slot >= 0) {
        RkgGroupUnbindLocked(G);
        Off = TRUE;
      }
      RkgGroupTermPostLocked(G, FALSE);
      break;
    default:
      break;
    }
    if (Off && HwOk && Rec[i].Origin != 0) {
      RkgCsgSuspReportLocked(Eng, G, &Rec[i], (Res == RKG_PS_SLOT_KEPT || Res == RKG_PS_SLOT_ALREADY)
                                                  ? "suspended for the power-down" : "terminated for the power-down");
    }
    if (Res == RKG_PS_SLOT_TERM_TIMEOUT) {
      BOOLEAN EscOk = (BOOLEAN)((EscFail & (1u << i)) == 0);

      GpuLog(EscOk ? 'W' : 'E', "pwrsave: CSG %u group %u: suspend, no ack (%llu us); escalate terminate %s (%llu us) -> %s",
             i, G->Handle, Us, EscOk ? "acked" : "no ack", EscUs, RkgPsResName(Res));
    } else {
      GpuLog((Res == RKG_PS_SLOT_KEPT || Res == RKG_PS_SLOT_ALREADY) ? 'I' : 'W',
             "pwrsave: CSG %u group %u: %s, %s (%llu us) -> %s", i, G->Handle, RkgPsActName(Plan.Slots[i].Act),
             (Plan.Slots[i].Act == RKG_PS_ACT_NONE) ? "not requested" : ((In.Slots[i].AckOk != 0) ? "acked" : "no ack"),
             Us, RkgPsResName(Res));
    }
    RkgGroupPut(G);
  }
  RkgSchedFwPrioReorderLocked(Eng, -1);               // 离槽的若是 HIGH，在槽组回现公式 / 重排序（函数内自查 HwOk）

  Ret = STATUS_SUCCESS;
  if (!HwOk || In.FlushFailed != 0 || Plan.NoAckCount != 0 || EscFail != 0) {
    Ret = STATUS_DEVICE_HARDWARE_ERROR;               // 有组的状态不确定：调用者退回冷路径
  }
  GpuLog(NT_SUCCESS(Ret) ? 'I' : 'E',
         "pwrsave: suspend all (%u slots): %u kept suspended, %u terminated, flush %s (%llu us) -> %s",
         Slots, Plan.KeepCount, Plan.TerminateCount,
         (AnySuspend != 0) ? (In.FlushFailed != 0 ? "failed" : "ok") : "not needed", FlushUs,
         RkgPsResultName(Plan.Result));
  if (!NT_SUCCESS(Ret)) {
    GpuLog('W', "pwrsave: suspend all failed (result %u, no-ack terminates %u): caller must fall back to the cold power path",
           Plan.Result, Plan.NoAckCount);
  }
  return Ret;
}
