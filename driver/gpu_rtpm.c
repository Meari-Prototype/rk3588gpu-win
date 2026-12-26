// gpu_rtpm.c：整个 GPU（组件 0、节点 0）的运行时电源——开关的读取、系统请求的记录、切换工作项与完成协议、活跃引用、
//   生命周期。纯判定与取值在 gpu_rtpm_calc.h（主机单测直接包含）；整卡运行时下电与上电的执行体经 RKG_CORE_HOOKS
//   （GpuPowerOff / GpuPowerOn）调 device.c 的 GpuRtpmPowerOffLocked / GpuRtpmPowerOnLocked（经现有的温断电与温重启）。
//   写法照视频组件（video_rtpm.c）：
//   * 请求字段只在 GpuRtpmK.Lock（自旋锁）下读写；DDI 与提交侧只记请求、排工作项，不取 CtlLock、不访问硬件。
//   * 工作项在 PASSIVE 取 CtlLock（2 s 上限）之后依次处理"要打开"、系统请求、"要关闭"，完成回调在放掉全部驱动锁之后调。
//   * 停止设备、D3 与电源循环测试之前置"停止中"、取消空闲计时器、等工作项退出；组件在 F1 时同步温重启返回 F0，再走原路径。
//   * 驱动自管（模式 2）：调度线程每轮退役推进之后调空闲边沿，全部提交退役、没有引用时布置空闲计时器（RKG_GPU_RTPM_IDLE_MS）；提交入队
//     时取消。F1 期间受理的提交与要硬件的入口置"要打开"。
//   * 整卡复位在取 HwGate 独占之前等"切换中"归零；落在 F1 期间的整卡复位只丢弃待发作业，不读写寄存器。
//   锁、IRQL 与判定次序见 docs/kmd/power/runtime-pm/design.md。
// 文档：KMD-PWR-RTPM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video_rtpm_calc.h"  // 视频运行时电源开关的读出判定（RKG_VID_RTPM_READ_*、RKG_VID_RTPM_SW_*、RkgVidRtpmModePlan）
#include "render.h"          // RKG_ENGINE：引擎状态、整卡复位进行中（Tdr.Active）、退役表的项数（RetireCount）
#include "hwq.h"             // RKG_HWQ / RKG_HWCTX：硬件调度的待发作业数与未释放的作业数（"忙"的判据）
#include "wddmif.h"          // RkgRtpmSysCompletes / RkgRtpmStopPlan / RKG_RTPM_CTL_*：完成协议与控制请求的状态
#include "pwrsave.h"         // RKG_PS_GATE_*：入口放行的结果码（与 gpu_rtpm_calc.h 的抄本核对）
#include "core_hooks.h"      // RKG_CORE_HOOKS：下电、上电的执行体（GpuPowerOff / GpuPowerOn，device.c）

// 纯头里的判定取值与驱动的常量同值
C_ASSERT(RKG_GPU_RTPM_ENG_READY == RKGPU_ENGINE_READY);
C_ASSERT(RKG_GPU_RTPM_ENG_SUSPENDED == RKGPU_ENGINE_SUSPENDED);
C_ASSERT(RKG_GPU_RTPM_ENG_RESETTING == RKGPU_ENGINE_RESETTING);
C_ASSERT(RKG_GPU_RTPM_HW_FW_RUNNING == RK3588GPU_HW_FW_RUNNING);
C_ASSERT(RKG_GPU_RTPM_HW_OFF_KEPT == RK3588GPU_HW_OFF_KEPT);
C_ASSERT(RKG_GPU_RTPM_ACT_COUNT <= 32u);            // 拒绝行的去重位放在一个 LONG 里
C_ASSERT(RKG_GPU_RTPM_ENTRY_COUNT <= 32u);          // 入口拒绝行的去重位同上
C_ASSERT(RKG_GPU_RTPM_GATE_OK == RKG_PS_GATE_OK);
C_ASSERT(RKG_GPU_RTPM_GATE_REF_STATE == RKG_PS_GATE_REF_STATE);
C_ASSERT(RKG_GPU_RTPM_GATE_REF_RUNDOWN == RKG_PS_GATE_REF_RUNDOWN);
C_ASSERT(RKG_GPU_RTPM_GATE_OK_RTPM_OFF == RKG_PS_GATE_OK_RTPM_OFF);

// 停止与拆除等"已排队"归 0 的上限：与视频组件同为 1 s，按 GpuNowUs 的截止时刻判（每 1 ms 读一次，不按轮数计）
#define RKG_GPU_RTPM_WAIT_MS      1000u

// 工作项取 CtlLock 的上限：与电源循环测试同为 2 s。取不到时留着请求、收尾时再排
#define RKG_GPU_RTPM_LOCK_MS      2000

// 一次判定用到的判据（拒绝行据此写出真实的取值）
typedef struct _GPU_RTPM_IN {
  uint32_t Stopping;
  uint32_t Tdr;
  uint32_t EngState;
  uint32_t HwState;
  uint32_t Refs;
  uint32_t Busy;
  ULONG    Retire;     // 节点 0 退役表的项数（内核态提交未退役的 fence 数）
  ULONG    Hwq;        // 有待发或未释放作业的硬件队列数（硬件调度）
  ULONG    ResetWait;  // 1 = 已报 GPU_ENGINE_TIMEOUT、系统的复位还没做完（GpuRtpm.HwResetWait）
} GPU_RTPM_IN;

static IO_WORKITEM_ROUTINE_EX gpuRtpmWorkRoutine;

// 自旋锁与"在 F0"事件只初始化一次：启动设备、DDI、停止设备都可能先到，都经这里。事件初始为置位（组件从 F0 开始）。
//   任何 IRQL（KeInitializeEvent 与 KeInitializeSpinLock 都允许）
static VOID
gpuRtpmLockEnsure (PGPU_DEVICE Dev)
{
  if (InterlockedCompareExchange(&Dev->GpuRtpmK.LockInit, 1, 0) == 0) {
    KeInitializeSpinLock(&Dev->GpuRtpmK.Lock);
    KeInitializeEvent(&Dev->GpuRtpmK.OnF0, NotificationEvent, TRUE);
  }
}

// 调一次系统的完成回调（组件 0）。不持任何驱动锁：电源框架可能在回调里同步下发下一次切换。回调表没存或没有
//   DeviceHandle 时只返回
static VOID
gpuRtpmComplete (PGPU_DEVICE Dev)
{
  if (Dev->Iface.DxgkCbCompleteFStateTransition != NULL && Dev->DxgkDeviceHandle != NULL) {
    Dev->Iface.DxgkCbCompleteFStateTransition(Dev->DxgkDeviceHandle, 0u);
  }
}

// 引擎状态名（日志用）；Eng 为空时 -1
static LONG
gpuRtpmEngState (PGPU_DEVICE Dev)
{
  return (Dev->Eng != NULL) ? RkgEng(Dev)->State : -1;
}

// ---- 开关 -----------------------------------------------------------------------------------------------------------

// 开关 Parameters\GpuRtpm：0（缺省）、1、2，换算与拒绝行照 VideoRtpm（RkgVidRtpmModePlan）。启动设备时在 RkgVidNodesSet
//   里与 VideoRtpm、DisplayRtpm 同处读一次：三个开关共同决定组件表与报告数。回到 D0 不重读
_Use_decl_annotations_
VOID
RkgGpuRtpmSwitchRead (PGPU_DEVICE Dev)
{
  HANDLE   Key = NULL;
  ULONG    Value = 0;
  NTSTATUS St;
  uint32_t Read;
  uint32_t Mode;
  uint32_t Reason;

  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (Key != NULL) {
    St = GpuRegQueryULong(Key, L"GpuRtpm", &Value);
    ZwClose(Key);
  }
  // 只有"键或值不存在"按缺省处理、不写日志；其余读失败按"值存在但读不出来"写一行（与 VideoRtpm 同一判法）
  Read = (NT_SUCCESS(St) ? RKG_VID_RTPM_READ_OK
                         : ((St == STATUS_OBJECT_NAME_NOT_FOUND) ? RKG_VID_RTPM_READ_ABSENT : RKG_VID_RTPM_READ_TYPE));
  Reason = RkgVidRtpmModePlan(Read, (uint32_t)Value, &Mode);
  Dev->GpuRtpm.Mode = Mode;
  Dev->GpuRtpm.RawValue = (Read == RKG_VID_RTPM_READ_OK) ? (uint32_t)Value : 0u;
  if (Reason == RKG_VID_RTPM_SW_TYPE) {
    if ((Dev->GpuRtpm.SwShown & RKG_VID_RTPM_SW_BIT_TYPE) == 0u) {
      Dev->GpuRtpm.SwShown |= RKG_VID_RTPM_SW_BIT_TYPE;
      GpuLog('W', "gpu rtpm: Parameters\\GpuRtpm is not a readable REG_DWORD (0x%08x): the GPU runtime power stays off", St);
    }
  } else if (Reason == RKG_VID_RTPM_SW_RANGE) {
    if ((Dev->GpuRtpm.SwShown & RKG_VID_RTPM_SW_BIT_RANGE) == 0u) {
      Dev->GpuRtpm.SwShown |= RKG_VID_RTPM_SW_BIT_RANGE;
      GpuLog('W', "gpu rtpm: Parameters\\GpuRtpm value %lu is not 0, 1 or 2: the GPU runtime power stays off", Value);
    }
  }
}

// ---- "忙"的判据 ------------------------------------------------------------------------------------------------------

// 有未退役的提交、待发的作业或等着系统复位时返回 1。两条提交路径各一项，另加一项复位：
//   * 内核态提交：节点 0 的退役表（Eng->RetireList，提交时追加、fence 上报时摘下）的项数 RetireCount 不为 0；
//   * 硬件调度：任一组队列（QueuePath 为 GROUP）的待发表（RKG_HWQ.Subs）不空（Staged），或还有未释放的作业
//     （RKG_QUEUE.HwqHeld）。无组队列（系统 / GDI 上下文）不计：它们的提交由 CPU 执行，断电期间调度线程仍然执行、
//     不需要 GPU（hwq.h 的 RkgHwqSysRunPlan）；计入的话下电之后的复核会因一次分页提交立即上电。
//   * 已向系统报 GPU_ENGINE_TIMEOUT、系统的复位还没做完（GpuRtpm.HwResetWait）：作业超时杀组之后作业都已带错退役，前两项
//     都为 0，此时断电会让随后到达的 ResetHwEngine 看到引擎 SUSPENDED 而失败，系统改走整卡复位（见 RkgGpuRtpmHwResetAwait）。
//   RetireLock 是最低层自旋锁；DevListLock 持有时只再读互锁字段。不高于 DISPATCH
static uint32_t
gpuRtpmBusy (PGPU_DEVICE Dev, ULONG *RetireOut, ULONG *HwqOut, ULONG *ResetOut)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  PLIST_ENTRY Dl;
  PLIST_ENTRY E;
  PLIST_ENTRY Qe;
  KIRQL       Irql;
  ULONG       Retire;
  ULONG       Hwq = 0;
  ULONG       Reset;

  Reset = (InterlockedCompareExchange(&Dev->GpuRtpm.HwResetWait, 0, 0) != 0) ? 1u : 0u;
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  Retire = Eng->RetireCount;
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  for (Dl = Dev->DevList.Flink; Dl != &Dev->DevList; Dl = Dl->Flink) {
    PRKG_DEVICE D = CONTAINING_RECORD(Dl, RKG_DEVICE, Link);

    for (E = D->HwCtxList.Flink; E != &D->HwCtxList; E = E->Flink) {
      PRKG_HWCTX H = CONTAINING_RECORD(E, RKG_HWCTX, DevLink);

      for (Qe = H->HwQList.Flink; Qe != &H->HwQList; Qe = Qe->Flink) {
        PRKG_HWQ W = CONTAINING_RECORD(Qe, RKG_HWQ, Link);

        if (W->QueuePath == RKG_HWQ_QPATH_GROUP &&
            (InterlockedCompareExchange(&W->Staged, 0, 0) != 0 ||
             (W->Queue != NULL && InterlockedCompareExchange(&W->Queue->HwqHeld, 0, 0) != 0))) {
          Hwq++;
        }
      }
    }
    for (E = D->CtxList.Flink; E != &D->CtxList; E = E->Flink) {
      PRKG_CONTEXT C = CONTAINING_RECORD(E, RKG_CONTEXT, DevLink);

      for (Qe = C->HwQList.Flink; Qe != &C->HwQList; Qe = Qe->Flink) {
        PRKG_HWQ W = CONTAINING_RECORD(Qe, RKG_HWQ, Link);

        if (W->QueuePath == RKG_HWQ_QPATH_GROUP &&
            (InterlockedCompareExchange(&W->Staged, 0, 0) != 0 ||
             (W->Queue != NULL && InterlockedCompareExchange(&W->Queue->HwqHeld, 0, 0) != 0))) {
          Hwq++;
        }
      }
    }
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  if (RetireOut != NULL) {
    *RetireOut = Retire;
  }
  if (HwqOut != NULL) {
    *HwqOut = Hwq;
  }
  if (ResetOut != NULL) {
    *ResetOut = Reset;
  }
  return (Retire != 0 || Hwq != 0 || Reset != 0) ? 1u : 0u;
}

// ---- 判定与互斥 ------------------------------------------------------------------------------------------------------

// 清"切换中"（幂等）
static VOID
gpuRtpmEndSwitch (PGPU_DEVICE Dev)
{
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_GPU, &Dev->GpuRtpm.Switching, 0);
}

// 一次请求的判定（持 CtlLock、PASSIVE）：先以互锁操作写"切换中"，再读整卡复位进行中的标志（整卡复位一侧先写
//   Tdr.Active、再读"切换中"，两边至少有一边看到对方）；再取"忙"的两项判据；最后在 GpuRtpmK.Lock 下取活跃引用数并交
//   RkgGpuRtpmPlan。判到 DOWN 时在同一段临界区里清"在 F0"事件：此后取引用的一方看到组件不在 F0、会等；判定之前已取到的
//   引用让判定得到 REFUSE_REF。动作不是 DOWN、UP 时清"切换中"（不动硬件，复位不必等）。*In 回本次判定的各项取值
static uint32_t
gpuRtpmDecide (PGPU_DEVICE Dev, uint32_t Want, GPU_RTPM_IN *In)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  KIRQL         Irql;
  uint32_t      Act;

  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_GPU, &R->Switching, 1);
  In->Tdr = (InterlockedCompareExchange(&RkgEng(Dev)->Tdr.Active, 0, 0) != 0) ? 1u : 0u;
  In->EngState = (uint32_t)RkgEng(Dev)->State;
  In->HwState = (uint32_t)Dev->HwState;
  In->Busy = gpuRtpmBusy(Dev, &In->Retire, &In->Hwq, &In->ResetWait);
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  In->Stopping = (R->Stopping != 0) ? 1u : 0u;
  In->Refs = (uint32_t)R->Refs;
  Act = RkgGpuRtpmPlan(R->Cur, Want, In->Stopping, In->Tdr, In->EngState, In->HwState, In->Refs, In->Busy);
  if (Act == RKG_GPU_RTPM_ACT_DOWN) {
    KeClearEvent(&Dev->GpuRtpmK.OnF0);
  }
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  if (Act != RKG_GPU_RTPM_ACT_DOWN && Act != RKG_GPU_RTPM_ACT_UP) {
    gpuRtpmEndSwitch(Dev);
  }
  return Act;
}

// 拒绝与推迟写一行 W：动作名、方向与各判据的取值；同一动作只写第一次，之后只计数（GpuRtpm.Refused[]）
static VOID
gpuRtpmLogRefuse (PGPU_DEVICE Dev, uint32_t Act, uint32_t Want, PCSTR Source, const GPU_RTPM_IN *In)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  LONG          Bit = (LONG)(1u << Act);

  if (Act < RKG_GPU_RTPM_ACT_COUNT) {
    R->Refused[Act]++;
  }
  if ((InterlockedOr(&R->RefuseShown, Bit) & Bit) != 0) {
    return;
  }
  GpuLog('W', "gpu rtpm: component 0 F%u -> F%u (%s) %s (%s): stopping %u, adapter reset %u, engine %u, HwState %s (%u), "
         "active references %u, busy %u (retire table %lu, hardware queues %lu, engine reset awaited %lu), mode %u (the "
         "same reason is only written once)", R->Cur, Want, Source, (Act == RKG_GPU_RTPM_ACT_DEFER_TDR) ? "deferred" : "refused",
         RkgGpuRtpmPlanName(Act), In->Stopping, In->Tdr, In->EngState, GpuStateName(In->HwState), In->HwState, In->Refs,
         In->Busy, In->Retire, In->Hwq, In->ResetWait, R->Mode);
}

// 做一次动作（持 CtlLock）：DOWN 温断电、UP 温重启；做完清"切换中"，组件回到 F0 时置"在 F0"事件。
//   温断电成功（组件到 F1）之后重开引擎入口的 rundown：只读缓存或只改内存的入口在断电期间仍然放行。重开放在整个下电
//   做完之后、清"切换中"之前：下电的第 2～4 步（停 MCU、关 AS0、断电）期间入口仍被 rundown 挡住。
//   温断电、温重启期间本线程推迟同步落盘（GpuLogDeferSyncEnter，log.c）：沿途的日志写穿只叫醒落盘线程，不在持 CtlLock 时
//   等文件；失败分支在 device.c 里先出推迟期、照常同步写穿。stop 的同步唤醒（RkgGpuRtpmSuspend）
//   不经这里，照常同步写穿
static VOID
gpuRtpmDo (PGPU_DEVICE Dev, uint32_t Act, PCSTR Source)
{
  if (Act == RKG_GPU_RTPM_ACT_DOWN || Act == RKG_GPU_RTPM_ACT_UP) {
    InterlockedExchange(&Dev->GpuRtpmK.SwitchTo,
                        (LONG)((Act == RKG_GPU_RTPM_ACT_DOWN) ? RKG_GPU_RTPM_F1 : RKG_GPU_RTPM_F0));
    (VOID)RtlStringCchCopyA(Dev->GpuRtpmK.SwitchSrc, ARRAYSIZE(Dev->GpuRtpmK.SwitchSrc), Source);
  }
  if (Act == RKG_GPU_RTPM_ACT_DOWN) {
    GpuLogDeferSyncEnter();
    (VOID)Dev->CoreHooks->GpuPowerOff(Dev, Source);
    GpuLogDeferSyncLeave();
    if (Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F1) {
      RkgEngineRtpmRundownOpen(Dev);
    }
  } else if (Act == RKG_GPU_RTPM_ACT_UP) {
    GpuLogDeferSyncEnter();
    (VOID)Dev->CoreHooks->GpuPowerOn(Dev, Source);
    GpuLogDeferSyncLeave();
  }
  gpuRtpmEndSwitch(Dev);
  if (Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0) {
    KeSetEvent(&Dev->GpuRtpmK.OnF0, IO_NO_INCREMENT, FALSE);
  }
}

// 工作项的处理体（持 CtlLock、PASSIVE）：先处理"要打开"（活跃引用或 F1 期间到达的提交，目标 F0），再处理系统请求，
//   最后处理"要关闭"（驱动自管的空闲到期，目标 F1）。系统请求做了动作（含拒绝与已在目标）时先清"未调"标记，*Done
//   置 TRUE，由调用者在放掉 CtlLock 之后调完成回调；推迟（整卡复位）与停止中的请求留着
static VOID
gpuRtpmRun (PGPU_DEVICE Dev, BOOLEAN *Done)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  GPU_RTPM_IN   In;
  uint32_t      Act;
  uint32_t      Want;
  KIRQL         Irql;
  PCSTR         RefWhy;
  CHAR          Src[48];
  BOOLEAN       Down = FALSE;                      // 本次做过一次下电（复核只在这之后做，不在 F1 里空转）

  *Done = FALSE;
  RtlZeroMemory(&In, sizeof(In));

  // (a) 要打开：先做，系统要 F1 时因此按此刻的引用与作业判定
  if (InterlockedCompareExchange(&R->WantOn, 0, 0) != 0) {
    // 来源：活跃引用写 "ref <来由>"，F1 期间到达的提交（没有来由）写 "submit"
    KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
    RefWhy = Dev->GpuRtpmK.RefWhy;
    Dev->GpuRtpmK.RefWhy = NULL;
    KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
    if (RefWhy != NULL) {
      (VOID)RtlStringCchPrintfA(Src, ARRAYSIZE(Src), "ref %s", RefWhy);
    } else {
      (VOID)RtlStringCchPrintfA(Src, ARRAYSIZE(Src), "submit");
    }
    Act = gpuRtpmDecide(Dev, RKG_GPU_RTPM_F0, &In);
    if (Act == RKG_GPU_RTPM_ACT_UP || Act == RKG_GPU_RTPM_ACT_NONE) {
      gpuRtpmDo(Dev, Act, Src);
      InterlockedExchange(&R->WantOn, 0);
    } else if (Act == RKG_GPU_RTPM_ACT_DEFER_TDR || Act == RKG_GPU_RTPM_ACT_REFUSE_STOPPING) {
      gpuRtpmLogRefuse(Dev, Act, RKG_GPU_RTPM_F0, Src, &In);   // 留着：复位之后再排，或由停止一侧同步上电
    } else {
      gpuRtpmLogRefuse(Dev, Act, RKG_GPU_RTPM_F0, Src, &In);
      InterlockedExchange(&R->WantOn, 0);
    }
  }

  // (b) 系统请求
  if (InterlockedCompareExchange(&R->SysPending, 0, 0) != 0) {
    Want = (uint32_t)InterlockedCompareExchange(&R->SysTarget, 0, 0);
    Act = gpuRtpmDecide(Dev, Want, &In);
    if (Act == RKG_GPU_RTPM_ACT_DOWN || Act == RKG_GPU_RTPM_ACT_UP || Act == RKG_GPU_RTPM_ACT_NONE) {
      gpuRtpmDo(Dev, Act, "system");
      Down = (Act == RKG_GPU_RTPM_ACT_DOWN) ? TRUE : Down;
    } else {
      gpuRtpmLogRefuse(Dev, Act, Want, "system", &In);
    }
    if (RkgRtpmSysCompletes((Act == RKG_GPU_RTPM_ACT_DEFER_TDR) ? 1u : 0u,
                            (Act == RKG_GPU_RTPM_ACT_REFUSE_STOPPING) ? 1u : 0u) != 0u) {
      // 先清"未调"、后调回调（回调由调用者在放掉 CtlLock 之后做）：系统可能在回调回后立刻下发下一次切换
      KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
      InterlockedExchange(&R->SysPending, 0);
      KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
      *Done = TRUE;
    }
  }

  // (c) 要关闭：驱动自管的空闲到期（模式 2）。拒绝不重新布置：拒绝说明刚有作业或引用，之后自然有下一次空闲边沿
  if (R->Mode == RKG_GPU_RTPM_MODE_DRIVER && InterlockedCompareExchange(&R->WantDown, 0, 0) != 0) {
    Act = gpuRtpmDecide(Dev, RKG_GPU_RTPM_F1, &In);
    if (Act == RKG_GPU_RTPM_ACT_DOWN || Act == RKG_GPU_RTPM_ACT_NONE) {
      gpuRtpmDo(Dev, Act, "idle");
      Down = (Act == RKG_GPU_RTPM_ACT_DOWN) ? TRUE : Down;
    } else {
      gpuRtpmLogRefuse(Dev, Act, RKG_GPU_RTPM_F1, "idle", &In);
    }
    InterlockedExchange(&R->WantDown, 0);
  }

  // (d) 下电之后的复核：判定（读"忙"）与置 RtpmOff 之间受理的提交看到 RtpmOff 为 0、不会置"要打开"，作业却已经在队列
  //   里（引擎挂起时只入队）。两边都是互锁操作（全屏障）：提交先入队后读 RtpmOff，下电先置 RtpmOff 后在这里读"忙"，
  //   至少一边看到对方。看到忙就置"要打开"、收尾时再排一次，作业不会停在 F1 里等下一次提交
  if (Down && R->Cur == RKG_GPU_RTPM_F1 && gpuRtpmBusy(Dev, NULL, NULL, NULL) != 0u) {
    InterlockedIncrement(&R->Recheck);
    KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
    if (R->Stopping == 0) {
      InterlockedExchange(&R->WantOn, 1);
      InterlockedExchange(&R->Requeue, 1);           // 本工作项收尾时再排（Queued 此刻为 1）
    }
    KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  }
}

// 切换工作项（PASSIVE）：第一句在锁内核对"停止中"，为真就直接收尾（停止一侧持 CtlLock 之前在等"已排队"归零，这里不再
//   去取 CtlLock）。之后按 2 s 上限取 CtlLock，取不到写一行 W（只写第一次）、留着请求、收尾时再排；取到后重查"停止中"
//   并处理。放掉 CtlLock 之后才调完成回调，最后在锁下清"已排队"，期间又排进来了请求就再排一次
static VOID
gpuRtpmWorkRoutine (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  PGPU_DEVICE   Dev = (PGPU_DEVICE)Context;
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  LARGE_INTEGER Timeout;
  KIRQL         Irql;
  BOOLEAN       Stopping;
  BOOLEAN       Done = FALSE;
  BOOLEAN       Queue = FALSE;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(IoWorkItem);
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  Stopping = (R->Stopping != 0) ? TRUE : FALSE;
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  if (Stopping == FALSE) {
    Timeout.QuadPart = -10000LL * RKG_GPU_RTPM_LOCK_MS;
    if (!RkgLockAcquireTimeout(&Dev->CtlLock, &Timeout)) {
      if (InterlockedIncrement(&R->LockBusy) == 1) {
        GpuLog('W', "gpu rtpm: the switch work item could not take CtlLock in %ld ms (HwState %s, engine %ld): the "
               "request is kept and the work item is queued again (the same reason is only counted after this)",
               (LONG)RKG_GPU_RTPM_LOCK_MS, GpuStateName(Dev->HwState), gpuRtpmEngState(Dev));
      }
      InterlockedExchange(&R->Requeue, 1);
    } else {
      Dev->GpuRtpmK.WorkThread = KeGetCurrentThread();
      if (InterlockedCompareExchange(&R->Stopping, 0, 0) == 0) {
        gpuRtpmRun(Dev, &Done);
      }
      Dev->GpuRtpmK.WorkThread = NULL;
      RkgLockRelease(&Dev->CtlLock);
    }
  }
  if (Done) {
    gpuRtpmComplete(Dev);                            // 不持任何驱动锁
  }
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  InterlockedExchange(&R->Queued, 0);
  if (R->Stopping != 0) {
    InterlockedExchange(&R->Requeue, 0);
  } else if (Dev->GpuRtpmK.Work != NULL && InterlockedCompareExchange(&R->Requeue, 0, 0) != 0) {
    InterlockedExchange(&R->Requeue, 0);
    InterlockedExchange(&R->Queued, 1);
    Queue = TRUE;
  }
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  if (Queue) {
    IoQueueWorkItemEx(Dev->GpuRtpmK.Work, gpuRtpmWorkRoutine, DelayedWorkQueue, Dev);
  }
}

// 在锁内排一次工作项：没有排着时置"已排队"并返回 TRUE（调用者放锁之后 IoQueueWorkItemEx），排着时置"收尾再排"。
//   调用者持 GpuRtpmK.Lock，且已核对"停止中"为 0、工作项不为空
static BOOLEAN
gpuRtpmQueueLocked (PGPU_DEVICE Dev)
{
  if (Dev->GpuRtpm.Queued == 0) {
    InterlockedExchange(&Dev->GpuRtpm.Queued, 1);
    return TRUE;
  }
  InterlockedExchange(&Dev->GpuRtpm.Requeue, 1);
  return FALSE;
}

// ---- 系统请求 -------------------------------------------------------------------------------------------------------

_Use_decl_annotations_
VOID
RkgGpuRtpmSysRequest (PGPU_DEVICE Dev, ULONG FState)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  KIRQL         Irql;
  BOOLEAN       Accepted = FALSE;
  BOOLEAN       Queue = FALSE;

  gpuRtpmLockEnsure(Dev);
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  if (R->Stopping == 0 && Dev->GpuRtpmK.Work != NULL) {
    InterlockedExchange(&R->SysTarget, (LONG)FState);
    InterlockedExchange(&R->SysPending, 1);
    Queue = gpuRtpmQueueLocked(Dev);
    Accepted = TRUE;
  }
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  if (Queue) {
    IoQueueWorkItemEx(Dev->GpuRtpmK.Work, gpuRtpmWorkRoutine, DelayedWorkQueue, Dev);
  }
  if (!Accepted) {
    if (InterlockedIncrement(&R->DdiSync) == 1) {
      GpuLog('W', "gpu rtpm: SetPowerComponentFState: component 0 F%lu: no work item (allocation failed or not set up) "
             "or the device is stopping (stopping %ld): the transition completes synchronously without touching the "
             "hardware, the component stays in F%u (the same reason is only counted after this)", FState, R->Stopping,
             R->Cur);
    }
    gpuRtpmComplete(Dev);                            // 不持任何驱动锁
  }
}

_Use_decl_annotations_
VOID
RkgGpuRtpmKick (PGPU_DEVICE Dev)
{
  RKG_GPU_RTPM *R;
  KIRQL         Irql;
  BOOLEAN       Queue = FALSE;

  if (Dev == NULL) {
    return;
  }
  R = &Dev->GpuRtpm;
  gpuRtpmLockEnsure(Dev);
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  if (R->Stopping == 0 && Dev->GpuRtpmK.Work != NULL &&
      (R->SysPending != 0 || R->WantOn != 0 || R->WantDown != 0)) {
    Queue = gpuRtpmQueueLocked(Dev);
  }
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  if (Queue) {
    IoQueueWorkItemEx(Dev->GpuRtpmK.Work, gpuRtpmWorkRoutine, DelayedWorkQueue, Dev);
  }
}

_Use_decl_annotations_
VOID
RkgGpuRtpmWantOn (PGPU_DEVICE Dev, PCSTR Why)
{
  RKG_GPU_RTPM *R;
  KIRQL         Irql;
  BOOLEAN       Queue = FALSE;

  if (Dev == NULL || Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_OFF) {
    return;
  }
  R = &Dev->GpuRtpm;
  gpuRtpmLockEnsure(Dev);
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  if (R->Stopping == 0 && Dev->GpuRtpmK.Work != NULL) {
    if (Why != NULL) {
      Dev->GpuRtpmK.RefWhy = Why;
    }
    InterlockedExchange(&R->WantOn, 1);
    Queue = gpuRtpmQueueLocked(Dev);
  }
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  if (Queue) {
    IoQueueWorkItemEx(Dev->GpuRtpmK.Work, gpuRtpmWorkRoutine, DelayedWorkQueue, Dev);
  }
}

// F1 期间受理的提交：作业已入队（引擎挂起时只入队、不推入），这里只计数、写第一次的一行并置"要打开"。模式 1 写 W：
//   系统没有先把组件带回 F0 就交来了作业（框架按引擎的忙闲判 F 状态，正常时不会发生），驱动自己温重启；模式 2 写 I
_Use_decl_annotations_
VOID
RkgGpuRtpmSubmitInF1 (PGPU_DEVICE Dev, PCSTR Path)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;

  if (R->Mode == RKG_GPU_RTPM_MODE_OFF) {
    return;
  }
  InterlockedIncrement((volatile LONG *)&R->ArrivedInF1);   // 两条提交路径分别在 PASSIVE 与 DISPATCH 调用
  if (InterlockedExchange(&R->InF1Shown, 1) == 0) {
    GpuLog((R->Mode == RKG_GPU_RTPM_MODE_WDDM) ? 'W' : 'I', "gpu rtpm: a submission (%s) arrived while component 0 is in "
           "F%u (HwState %s, engine %ld, mode %u): %s; the job is queued and the GPU is powered on (later arrivals are only "
           "counted)", Path, R->Cur, GpuStateName(Dev->HwState), gpuRtpmEngState(Dev), R->Mode,
           (R->Mode == RKG_GPU_RTPM_MODE_WDDM) ? "the system did not bring the component back to F0 first"
                                               : "the driver manages the idle power off");
  }
  RkgGpuRtpmWantOn(Dev, NULL);
}

// 断电期间入口拒绝的原因行：对象（What）、返回值、HwState、模式与 F 状态、引擎状态；同一入口只写第一次
_Use_decl_annotations_
VOID
RkgGpuRtpmEntryRefuse (PGPU_DEVICE Dev, ULONG Entry, PCSTR What, NTSTATUS St)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  LONG          Bit = (LONG)(1u << ((Entry < RKG_GPU_RTPM_ENTRY_COUNT) ? Entry : RKG_GPU_RTPM_ENTRY_CALIBRATE));

  InterlockedIncrement(&R->EntryRefused);
  if ((InterlockedOr(&R->EntryShown, Bit) & Bit) != 0) {
    return;
  }
  GpuLog('W', "gpu rtpm: %s refused while the GPU is powered off by the runtime power -> 0x%08x: HwState %s (%u), RtpmOff "
         "%ld, engine %ld, mode %u, component 0 F%u (the same entry is only counted after this)", What, St,
         GpuStateName(Dev->HwState), (ULONG)Dev->HwState,
         (Dev->Eng != NULL) ? InterlockedCompareExchange(&RkgEng(Dev)->RtpmOff, 0, 0) : -1L, gpuRtpmEngState(Dev),
         R->Mode, R->Cur);
}

// ---- 驱动自管的空闲计时器（模式 2） ---------------------------------------------------------------------------------

// 到期（DISPATCH）：在 GpuRtpmK.Lock 下核"停止中"，没有停止时置"要关闭"并按需要排一次工作项。"核对停止中、置已排队、
//   排工作项"与停止一侧的"置停止中"在同一把锁的同一临界区里（照视频组件的 vidRtpmIdleDpc）：停止一侧置起之后本 DPC
//   不可能再排队，它随后等"已排队"归零时不会漏掉一个还没可见的排入。不取 CtlLock、不访问硬件
_IRQL_requires_(DISPATCH_LEVEL)
_Function_class_(KDEFERRED_ROUTINE)
static VOID
gpuRtpmIdleDpc (PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2)
{
  PGPU_DEVICE   Dev = (PGPU_DEVICE)Context;
  RKG_GPU_RTPM *R;
  BOOLEAN       Queue = FALSE;

  UNREFERENCED_PARAMETER(Dpc);
  UNREFERENCED_PARAMETER(Arg1);
  UNREFERENCED_PARAMETER(Arg2);
  if (Dev == NULL) {
    return;
  }
  R = &Dev->GpuRtpm;
  KeAcquireSpinLockAtDpcLevel(&Dev->GpuRtpmK.Lock);
  InterlockedExchange(&R->IdleArmed, 0);
  if (R->Stopping == 0 && Dev->GpuRtpmK.Work != NULL && R->Mode == RKG_GPU_RTPM_MODE_DRIVER) {
    InterlockedExchange(&R->WantDown, 1);
    Queue = gpuRtpmQueueLocked(Dev);
  }
  KeReleaseSpinLockFromDpcLevel(&Dev->GpuRtpmK.Lock);
  if (Queue) {
    IoQueueWorkItemEx(Dev->GpuRtpmK.Work, gpuRtpmWorkRoutine, DelayedWorkQueue, Dev);
  }
}

// 取消空闲计时器并排空当前处理器上已排队的 DPC（PASSIVE，调用者已在锁下置"停止中"）。KeFlushQueuedDpcs 之后不会再有
//   新的排入；别的处理器上已越过核对的那一次已经置了"已排队"，由调用者随后的等待收住
static VOID
gpuRtpmIdleStop (PGPU_DEVICE Dev)
{
  if (InterlockedCompareExchange(&Dev->GpuRtpmK.IdleInited, 0, 0) == 0) {
    return;
  }
  (VOID)KeCancelTimer(&Dev->GpuRtpmK.IdleTimer);
  KeFlushQueuedDpcs();
  InterlockedExchange(&Dev->GpuRtpm.IdleArmed, 0);
  InterlockedExchange(&Dev->GpuRtpm.WantDown, 0);
}

_Use_decl_annotations_
VOID
RkgGpuRtpmIdleEdge (PGPU_DEVICE Dev)
{
  RKG_GPU_RTPM *R;
  LARGE_INTEGER Due;
  uint32_t      Busy;

  if (Dev == NULL || Dev->Eng == NULL || Dev->GpuRtpm.Mode != RKG_GPU_RTPM_MODE_DRIVER ||
      InterlockedCompareExchange(&Dev->GpuRtpmK.IdleInited, 0, 0) == 0) {
    return;
  }
  R = &Dev->GpuRtpm;
  if (InterlockedCompareExchange(&R->IdleArmed, 0, 0) != 0) {
    return;                                          // 已布置：不推后到期时间（调度线程每一轮都会走到这里）
  }
  Busy = gpuRtpmBusy(Dev, NULL, NULL, NULL);
  if (RkgGpuRtpmIdleArm(R->Mode, R->Cur, Busy, (uint32_t)InterlockedCompareExchange(&R->Refs, 0, 0),
                        (InterlockedCompareExchange(&R->Stopping, 0, 0) != 0) ? 1u : 0u) == 0u) {
    return;
  }
  if (InterlockedCompareExchange(&R->IdleArmed, 1, 0) != 0) {
    return;
  }
  Due.QuadPart = RKG_GPU_RTPM_IDLE_DUE;
  (VOID)KeSetTimer(&Dev->GpuRtpmK.IdleTimer, Due, &Dev->GpuRtpmK.IdleDpc);
}

// 取消与到期竞争时由工作项自己的判定最后处理：那一刻作业已入队，按"忙"拒绝、不重新布置
_Use_decl_annotations_
VOID
RkgGpuRtpmIdleCancel (PGPU_DEVICE Dev)
{
  if (Dev == NULL || Dev->GpuRtpm.Mode != RKG_GPU_RTPM_MODE_DRIVER ||
      InterlockedCompareExchange(&Dev->GpuRtpmK.IdleInited, 0, 0) == 0) {
    return;
  }
  (VOID)KeCancelTimer(&Dev->GpuRtpmK.IdleTimer);
  InterlockedExchange(&Dev->GpuRtpm.IdleArmed, 0);
  InterlockedExchange(&Dev->GpuRtpm.WantDown, 0);
}

// ---- 等系统的复位（硬件调度的单引擎复位） -------------------------------------------------------------------------

// 报 GPU_ENGINE_TIMEOUT 之前调（RkgHwqReportEngineTimeout，PASSIVE 或不高于 DISPATCH）：置 HwResetWait，此后判定按"忙"
//   拒绝 F1，空闲边沿不布置计时器。原因：作业超时杀组之后作业都已带错退役，GPU 看起来空闲；系统收到上报之后才调
//   ResetHwEngine 与 ResumeHwEngine，两者在引擎不是 READY 时都返回失败（docs/kmd/power/runtime-pm/design.md"硬件调度的四个 DDI"），系统
//   随即改走整卡复位，全部应用收到设备移除。开发板实测：上报之后 95 ms 空闲断电，又过 48 ms ResetHwEngine 到达，
//   以 STATUS_UNSUCCESSFUL（engine state 4, HwState OFF_KEPT）退出。在 F1 期间上报不会发生：上报只在引擎 READY 时做。
//   第一次写一行 I，之后只计数
_Use_decl_annotations_
VOID
RkgGpuRtpmHwResetAwait (PGPU_DEVICE Dev)
{
  LONG Nth;

  if (Dev == NULL) {
    return;
  }
  InterlockedExchange(&Dev->GpuRtpm.HwResetWait, 1);
  Nth = InterlockedIncrement(&Dev->GpuRtpm.HwResetWaits);
  if (Nth == 1 && Dev->GpuRtpm.Mode != RKG_GPU_RTPM_MODE_OFF) {
    GpuLog('I', "gpu rtpm: GPU_ENGINE_TIMEOUT reported (mode %u, component 0 F%u): no runtime power off until "
           "ResumeHwEngine succeeds or RestartFromTimeout ends (later reports are only counted)", Dev->GpuRtpm.Mode,
           Dev->GpuRtpm.Cur);
  }
}

// 系统的复位做完时调：ResumeHwEngine 成功返回之前、RestartFromTimeout 末尾（不高于 DISPATCH）。清 HwResetWait；之后的
//   空闲边沿（调度线程下一轮）仍然布置计时器。ResumeHwEngine 失败时不在那里清：系统随后整卡复位，由 RestartFromTimeout 清
_Use_decl_annotations_
VOID
RkgGpuRtpmHwResetDone (PGPU_DEVICE Dev)
{
  if (Dev != NULL) {
    InterlockedExchange(&Dev->GpuRtpm.HwResetWait, 0);
  }
}

// ---- 乙类入口的取放 -------------------------------------------------------------------------------------------------

// 取到活跃引用之后的复核放在 CtlLock 下：切换工作项持 CtlLock 做完整个下电或上电，取到锁时没有切换在进行；引用在手，
//   此后的判定拒绝 F1（模式 2 按 REFUSE_REF；模式 1 框架在引用归零之前不下发 F1），硬件因此在调用方用完之前一直在。
//   两种拒绝的原因行按入口 B 分开去重：一个入口先被拒不会让另一个入口的第一次拒绝只计数
_Use_decl_annotations_
NTSTATUS
RkgGpuRtpmHwEnter (PGPU_DEVICE Dev, ULONG B, PCSTR Why)
{
  LARGE_INTEGER Timeout;
  NTSTATUS      St;
  BOOLEAN       Off;

  if (Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_OFF) {
    return STATUS_SUCCESS;
  }
  St = RkgGpuRtpmHwRef(Dev, Why);
  if (!NT_SUCCESS(St)) {
    RkgGpuRtpmEntryRefuse(Dev, RKG_GPU_RTPM_ENTRY_REF(B), Why, St);
    return St;
  }
  Timeout.QuadPart = -10000LL * RKG_GPU_RTPM_LOCK_MS;
  if (!RkgLockAcquireTimeout(&Dev->CtlLock, &Timeout)) {
    St = STATUS_DEVICE_BUSY;
  } else {
    Off = (Dev->HwState == RK3588GPU_HW_OFF_KEPT ||
           (Dev->Eng != NULL && InterlockedCompareExchange(&RkgEng(Dev)->RtpmOff, 0, 0) != 0)) ? TRUE : FALSE;
    RkgLockRelease(&Dev->CtlLock);
    St = Off ? STATUS_DEVICE_BUSY : STATUS_SUCCESS;
  }
  if (!NT_SUCCESS(St)) {
    RkgGpuRtpmHwUnref(Dev, Why);
    RkgGpuRtpmEntryRefuse(Dev, RKG_GPU_RTPM_ENTRY_RECHECK(B), Why, St);
  }
  return St;
}

_Use_decl_annotations_
VOID
RkgGpuRtpmHwLeave (PGPU_DEVICE Dev, PCSTR Why)
{
  if (Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_OFF) {
    return;
  }
  RkgGpuRtpmHwUnref(Dev, Why);
}

// ---- 与整卡复位的互斥 -----------------------------------------------------------------------------------------------

// 调用者已以互锁操作置 Tdr.Active；这里以互锁操作读"切换中"。切换工作项先写"切换中"、后读 Tdr.Active，两边至少有一边
//   看到对方：工作项看到复位时拒绝 F1、推迟 F0；复位看到切换时等它做完再取 HwGate 独占。
//   截止时刻 DeadlineUs 由调用者给（rtpm_hub.c 的 RkgRtpmHubTdrQuiesce：本次整卡复位的 Tdr.T0 + RKG_TDR_RTPM_QUIESCE_MS，
//   随后的视频一段用同一个时刻）。等的是本域的静默事件 RtpmHub.Quiet[RKG_RTPM_DOM_GPU]（GpuWaitZeroEventUntil），按事件醒，
//   不按轮数、也不按睡眠取整
_Use_decl_annotations_
VOID
RkgGpuRtpmTdrWait (PGPU_DEVICE Dev, ULONG64 DeadlineUs)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  ULONG64       T0 = GpuNowUs();

  if (R->Mode == RKG_GPU_RTPM_MODE_OFF || InterlockedCompareExchange(&R->Switching, 0, 0) == 0) {
    return;
  }
  InterlockedIncrement(&R->TdrWaits);
  if (GpuWaitZeroEventUntil(&R->Switching, &Dev->RtpmHub.Quiet[RKG_RTPM_DOM_GPU], DeadlineUs)) {
    GpuLog('W', "gpu rtpm: adapter reset waited %llu us for the component 0 switch to F%ld (%s) to end; now F%u, HwState %s, "
           "engine %ld", GpuNowUs() - T0, Dev->GpuRtpmK.SwitchTo, Dev->GpuRtpmK.SwitchSrc, R->Cur,
           GpuStateName(Dev->HwState), gpuRtpmEngState(Dev));
    return;
  }
  InterlockedIncrement(&R->TdrWaitTimeout);
  GpuLog('E', "gpu rtpm: adapter reset waited %llu us (shared adapter reset budget %u ms) and the component 0 switch to "
         "F%ld (%s) is still running (HwState %s, engine %ld, mode %u): the reset continues", GpuNowUs() - T0,
         RKG_TDR_RTPM_QUIESCE_MS, Dev->GpuRtpmK.SwitchTo, Dev->GpuRtpmK.SwitchSrc, GpuStateName(Dev->HwState),
         gpuRtpmEngState(Dev), R->Mode);
}

// 各组待发链与未完成链上的作业数（持 SchedLock）
static ULONG
gpuRtpmChainJobsLocked (PRKG_ENGINE Eng)
{
  PLIST_ENTRY E;
  PLIST_ENTRY Je;
  ULONG       N = 0;
  ULONG       i;

  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    for (i = 0; i < G->QueueCount; i++) {
      RKG_QUEUE *Q = G->Queues[i];

      if (Q == NULL) {
        continue;
      }
      for (Je = Q->Pending.Flink; Je != &Q->Pending; Je = Je->Flink) {
        N++;
      }
      for (Je = Q->InFlight.Flink; Je != &Q->InFlight; Je = Je->Flink) {
        N++;
      }
    }
  }
  return N;
}

// F1 只在不忙时进入，挂起保留的组在断电时没有未完成的作业；F1 期间到达的作业在 F0 之后不得再执行：内核态提交的栅栏
//   由 RestartFromTimeout 补报为完成（RkgRetireTdrRestart），系统已当它们完成。两处的作业都处置：
//   1. 硬件队列待发表（RKG_HWQ.Subs）里调度线程还没拉下的作业：先用调度线程同一个 RkgHwqDrainSubmitLocked 摘到各队列的
//      待发链（组能收活时；不能收活或队列已拆的当场带错退役、推进度栅栏）。不摘的话组不终止，上电后调度线程仍然把它们
//      拉下推入。它只摘有组的队列，系统上下文的无组队列（SysHwQList）不动；锁要求与调度线程那一处相同（持 SchedLock，
//      内部只取 DevListLock 与各队列的 SubLock），这里另持 HwGate 独占，比调度线程的共享更强
//   2. 各组待发链上的作业：与引擎 READY 时整卡复位对组上作业的处置相同（RkgQueueFailJobsLocked：未完成的带错、待发的
//      STATUS_CANCELLED，硬件队列的作业经 RkgJobRetire 推进度栅栏），但组本身不终止：组的上下文保存在挂起缓冲里，
//      处置之后组上没有复位之前入队的作业，F0 之后仍然按 RESUME 绑回，只执行复位之后的新提交
//   只改内存，不读写寄存器
_Use_decl_annotations_
VOID
RkgGpuRtpmTdrInF1 (PGPU_DEVICE Dev)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  PLIST_ENTRY E;
  ULONG       Before;
  ULONG       Jobs;
  ULONG       Groups = 0;
  ULONG       i;

  RkgLockAcquire(&Eng->SchedLock);
  Before = gpuRtpmChainJobsLocked(Eng);
  RkgHwqDrainSubmitLocked(Eng);                      // 不能收活的作业在里面当场带错退役，各写它自己的作废行
  Jobs = gpuRtpmChainJobsLocked(Eng);
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
    BOOLEAN    Any = FALSE;

    for (i = 0; i < G->QueueCount; i++) {
      RKG_QUEUE *Q = G->Queues[i];

      if (Q == NULL || (IsListEmpty(&Q->Pending) && IsListEmpty(&Q->InFlight))) {
        continue;
      }
      Any = TRUE;
      RkgQueueFailJobsLocked(Eng, Q, STATUS_CANCELLED);
    }
    if (Any) {
      Groups++;
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  InterlockedIncrement(&Dev->GpuRtpm.TdrInF1);
  InterlockedExchangeAdd(&Dev->GpuRtpm.TdrDropped, (LONG)Jobs);
  GpuLog('W', "gpu rtpm: adapter reset while component 0 is in F1 (engine %ld, HwState %s): no register is touched, %ld "
         "kept group(s) are not terminated, %lu job(s) on %lu group(s) arrived in F1 are discarded (%lu taken from the "
         "hardware queue staged lists; kernel submission fences are reported by RestartFromTimeout, hardware queue "
         "progress fences advance now); the GPU stays off until the next submission", gpuRtpmEngState(Dev),
         GpuStateName(Dev->HwState), Eng->PsSuspendedGroups, Jobs, Groups, (Jobs > Before) ? Jobs - Before : 0ul);
}

// ---- 生命周期 -------------------------------------------------------------------------------------------------------

// 启动设备建好组件表之后（PASSIVE）：清请求与"停止中"，组件从 F0 开始、"在 F0"置位；模式不为 0 时分配工作项（只分配
//   一次，回到下一次启动设备复用）。工作项以本驱动的驱动对象作 IoObject（RkgDriverObject）：工作项在排队或正在执行
//   时系统为这个对象保持一份引用，例程返回之前本驱动映像不会被卸载；交给 IoQueueWorkItemEx 的工作项可以绑驱动对象，
//   ACPI 的物理设备对象不行。分配失败或驱动对象没有登记写一行 W：之后系统请求在 DDI 里同步完成、不动硬件
_Use_decl_annotations_
VOID
RkgGpuRtpmInit (PGPU_DEVICE Dev)
{
  RKG_GPU_RTPM  *R = &Dev->GpuRtpm;
  PIO_WORKITEM   Work;
  PDRIVER_OBJECT Drv;
  KIRQL          Irql;

  gpuRtpmLockEnsure(Dev);
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  InterlockedExchange(&R->Stopping, 0);
  InterlockedExchange(&R->Queued, 0);
  InterlockedExchange(&R->Requeue, 0);
  InterlockedExchange(&R->WantOn, 0);
  InterlockedExchange(&R->WantDown, 0);
  InterlockedExchange(&R->IdleArmed, 0);
  InterlockedExchange(&R->Refs, 0);
  InterlockedExchange(&R->WddmActive, 0);
  InterlockedExchange(&R->HwResetWait, 0);
  R->Cur = RKG_GPU_RTPM_F0;
  KeSetEvent(&Dev->GpuRtpmK.OnF0, IO_NO_INCREMENT, FALSE);
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_GPU, &R->Switching, 0);
  if (Dev->Eng != NULL) {
    InterlockedExchange(&RkgEng(Dev)->RtpmOff, 0);
  }
  if (R->Mode == RKG_GPU_RTPM_MODE_DRIVER && InterlockedCompareExchange(&Dev->GpuRtpmK.IdleInited, 0, 0) == 0) {
    KeInitializeTimerEx(&Dev->GpuRtpmK.IdleTimer, NotificationTimer);
    KeInitializeDpc(&Dev->GpuRtpmK.IdleDpc, gpuRtpmIdleDpc, Dev);
    InterlockedExchange(&Dev->GpuRtpmK.IdleInited, 1);   // 对象建好之后才发布：边沿看到它才可能 KeSetTimer
  }
  if (R->Mode != RKG_GPU_RTPM_MODE_OFF && Dev->GpuRtpmK.Work == NULL) {
    Drv = RkgDriverObject();
    if (Drv == NULL) {
      if (InterlockedIncrement(&R->WorkFail) == 1) {
        GpuLog('W', "gpu rtpm: no driver object registered by DriverEntry (RkgDriverObject() = NULL, mode %u): no "
               "switch work item, system requests complete without touching the hardware and the GPU stays in F0 (the "
               "same reason is only counted after this)", R->Mode);
      }
      return;
    }
    Work = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_POOL_TAG);
    if (Work == NULL) {
      if (InterlockedIncrement(&R->WorkFail) == 1) {
        GpuLog('W', "gpu rtpm: the switch work item could not be allocated (mode %u, driver object %p): system requests "
               "complete without touching the hardware and the GPU stays in F0 (the same reason is only counted after "
               "this)", R->Mode, (PVOID)Drv);
      }
      return;
    }
    IoInitializeWorkItem(Drv, Work);
    Dev->GpuRtpmK.Work = Work;
  }
  RkgGpuRtpmIdleEdge(Dev);                           // 模式 2：启动之后一直不用的 GPU 也会断电
}

// D3、停止设备与电源循环测试取 CtlLock 之前（PASSIVE，不持 CtlLock：工作项要取它）：置"停止中"，在锁外每 1 ms 读一次
//   "已排队"，至多 1 s；之后取 CtlLock，在锁内判组件在 F1（或 HwState 为 OFF_KEPT 且 RtpmOff 为 1）时同步温重启返回 F0
//   （来源 stop），再置"在 F0"——原路径都按"硬件在运行"写，不为 OFF_KEPT 另写分支。在锁内判的原因：一次 F1 切换可能
//   长于 1 s（组挂起等固件确认的上限 RKG_CSG_SUSPEND_TIMEOUT_US 为 4100 ms），等满上限时工作项可能仍持 CtlLock 在
//   断电，锁外读到的 F0 不可信。等满上限时写一行 W，工作项指针保留。
//   Entry 是调用入口的名字（"power D3"、"stop device"、"shutdown"、"escape POWER_CYCLE" 等）。模式不为 0 时每次都写一行
//   入口行：组件在 F1 时写唤醒前后的状态与耗时，在 F0 时写"不需要唤醒"。开发板上停机之前常有系统的提交先把 GPU
//   唤醒，入口行写明这一次走的是哪一支，判据据此区分"同步唤醒已执行"与"进入时已在 F0"
_Use_decl_annotations_
VOID
RkgGpuRtpmSuspend (PGPU_DEVICE Dev, PCSTR Entry)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  KIRQL         Irql;
  ULONG64       T0;
  NTSTATUS      St;
  LONG          OffBefore;
  LONG          EngBefore;
  ULONG         HwBefore;

  if (Dev->GpuRtpmK.LockInit == 0) {
    return;                                          // 启动设备还没跑到 RkgGpuRtpmInit
  }
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  InterlockedExchange(&R->Stopping, 1);
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  gpuRtpmIdleStop(Dev);                              // 计时器取消、DPC 排空之后再等"已排队"
  T0 = GpuNowUs();
  if (!GpuWaitZeroUntil(&R->Queued, T0 + (ULONG64)RKG_GPU_RTPM_WAIT_MS * 1000u)) {
    GpuLog('W', "gpu rtpm: the switch work item is still queued after %llu ms (limit %u ms); the work item is kept for "
           "the next start device", (GpuNowUs() - T0) / 1000u, RKG_GPU_RTPM_WAIT_MS);
  }
  RkgLockAcquire(&Dev->CtlLock);
  OffBefore = InterlockedCompareExchange(&RkgEng(Dev)->RtpmOff, 0, 0);
  EngBefore = gpuRtpmEngState(Dev);
  HwBefore = Dev->HwState;
  if (R->Cur == RKG_GPU_RTPM_F1 || (HwBefore == RK3588GPU_HW_OFF_KEPT && OffBefore != 0)) {
    RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_GPU, &R->Switching, 1);
    InterlockedExchange(&Dev->GpuRtpmK.SwitchTo, (LONG)RKG_GPU_RTPM_F0);
    (VOID)RtlStringCchCopyA(Dev->GpuRtpmK.SwitchSrc, ARRAYSIZE(Dev->GpuRtpmK.SwitchSrc), "stop");
    T0 = GpuNowUs();
    St = Dev->CoreHooks->GpuPowerOn(Dev, "stop");
    RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_GPU, &R->Switching, 0);
    GpuLog('I', "gpu rtpm: %s: component 0 was in F1 at entry (HwState %s, RtpmOff %ld, engine %ld): woken synchronously "
           "before it, now F%u (HwState %s, engine %ld), status 0x%08x in %llu us", Entry, GpuStateName(HwBefore),
           OffBefore, EngBefore, R->Cur, GpuStateName(Dev->HwState), gpuRtpmEngState(Dev), St, GpuNowUs() - T0);
  } else if (R->Mode != RKG_GPU_RTPM_MODE_OFF) {
    GpuLog('I', "gpu rtpm: %s: component 0 already in F0 at entry (HwState %s, RtpmOff %ld, engine %ld): no wake needed",
           Entry, GpuStateName(HwBefore), OffBefore, EngBefore);
  }
  RkgLockRelease(&Dev->CtlLock);
  KeSetEvent(&Dev->GpuRtpmK.OnF0, IO_NO_INCREMENT, FALSE);
}

// D0 成功之后与电源循环测试两处"没有断电"（PASSIVE）：组件从 F0 开始、清"停止中"，有留着的请求时再排一次工作项；
//   模式 2 再布置一次空闲计时器
_Use_decl_annotations_
VOID
RkgGpuRtpmResume (PGPU_DEVICE Dev)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  KIRQL         Irql;

  if (Dev->GpuRtpmK.LockInit == 0) {
    return;
  }
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  InterlockedExchange(&R->Stopping, 0);
  R->Cur = RKG_GPU_RTPM_F0;
  KeSetEvent(&Dev->GpuRtpmK.OnF0, IO_NO_INCREMENT, FALSE);
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  RkgGpuRtpmKick(Dev);
  RkgGpuRtpmIdleEdge(Dev);                           // 模式 2：回到 D0 之后布置一次
}

// 停止设备停工作项之后（不持任何驱动锁）：系统请求的完成回调未调时，电源管理状态不是"已停止"就补调一次并写一行 I；
//   已收到 STOPPED 时只清标记并写一行 W（说明页：STOPPED 之后驱动不应再调电源运行时函数）。不动硬件
_Use_decl_annotations_
VOID
RkgGpuRtpmStopComplete (PGPU_DEVICE Dev)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  KIRQL         Irql;
  LONG          Pending;
  LONG          Pm;

  if (Dev->GpuRtpmK.LockInit == 0) {
    return;
  }
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  Pending = InterlockedExchange(&R->SysPending, 0);
  Pm = Dev->RtpmHub.PmState;
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  switch (RkgRtpmStopPlan((Pending != 0) ? 1u : 0u, (uint32_t)Pm)) {
  case RKG_RTPM_STOP_CALL:
    InterlockedIncrement(&R->StopCall);
    GpuLog('I', "gpu rtpm: component 0 completes the F state transition left pending at stop device (power management "
           "state %ld, target F%ld); no hardware is touched", Pm, R->SysTarget);
    gpuRtpmComplete(Dev);
    break;
  case RKG_RTPM_STOP_DROP:
    InterlockedIncrement(&R->StopDrop);
    GpuLog('W', "gpu rtpm: component 0 drops the F state transition left pending at stop device: the power management "
           "state is %ld (stopped), the runtime power functions are not called after it", Pm);
    break;
  default:
    break;
  }
}

// 拆除时释放工作项（调用前已 RkgGpuRtpmSuspend）：置"停止中"，按 1 s 上限再等一次"已排队"归 0；等不到时不释放（宁可
//   多留一个对象，也不释放可能仍在执行的例程）
_Use_decl_annotations_
VOID
RkgGpuRtpmFree (PGPU_DEVICE Dev)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  PIO_WORKITEM  Work;
  KIRQL         Irql;
  ULONG64       T0;

  if (Dev->GpuRtpmK.LockInit == 0) {
    return;
  }
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  InterlockedExchange(&R->Stopping, 1);
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  gpuRtpmIdleStop(Dev);                              // 计时器取消、DPC 排空之后再等"已排队"
  T0 = GpuNowUs();
  if (!GpuWaitZeroUntil(&R->Queued, T0 + (ULONG64)RKG_GPU_RTPM_WAIT_MS * 1000u)) {
    GpuLog('W', "gpu rtpm: the switch work item is still queued after %llu ms (limit %u ms); it is kept for the next "
           "start device", (GpuNowUs() - T0) / 1000u, RKG_GPU_RTPM_WAIT_MS);
    return;
  }
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  Work = Dev->GpuRtpmK.Work;
  Dev->GpuRtpmK.Work = NULL;                         // 指针先清：此后没有任何执行体再排它
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  if (Work != NULL) {
    IoUninitializeWorkItem(Work);
    ExFreePoolWithTag(Work, RKG_POOL_TAG);
  }
}

// ---- 活跃引用 -------------------------------------------------------------------------------------------------------

// 调用方是否合规：PASSIVE，且不是切换工作项自己（Active 阻塞到系统下发 F0，F0 又要这个工作项执行，会自己等自己；
//   模式 2 等"在 F0"同理）。不合规时写一行 E（只写第一次，之后计数）并返回 FALSE
static BOOLEAN
gpuRtpmRefCallerOk (PGPU_DEVICE Dev, PCSTR Why, PCSTR Op)
{
  KIRQL Irql = KeGetCurrentIrql();

  if (Irql == PASSIVE_LEVEL && Dev->GpuRtpmK.WorkThread != KeGetCurrentThread()) {
    return TRUE;
  }
  if (InterlockedIncrement(&Dev->GpuRtpm.RefMisuse) == 1) {
    GpuLog('E', "gpu rtpm: %s (%s) called at IRQL %u%s: it is only allowed at PASSIVE_LEVEL outside the switch work "
           "item; the call does nothing (mode %u, the same reason is only counted after this)", Op,
           (Why != NULL) ? Why : "?", (ULONG)Irql,
           (Dev->GpuRtpmK.WorkThread == KeGetCurrentThread()) ? " from the switch work item" : "", Dev->GpuRtpm.Mode);
  }
  return FALSE;
}

_Use_decl_annotations_
NTSTATUS
RkgGpuRtpmHwRef (PGPU_DEVICE Dev, PCSTR Why)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  LARGE_INTEGER Wait;
  KIRQL         Irql;
  BOOLEAN       InF0;
  BOOLEAN       Queue = FALSE;
  NTSTATUS      St;
  LONG          Nth;

  if (R->Mode == RKG_GPU_RTPM_MODE_OFF) {
    return STATUS_SUCCESS;
  }
  if (!gpuRtpmRefCallerOk(Dev, Why, "active reference")) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  gpuRtpmLockEnsure(Dev);
  if (R->Mode == RKG_GPU_RTPM_MODE_WDDM) {
    // STARTED 之后、STOPPED 之前才调回调；Active 返回时组件已在 F0（说明页：引用数为 0 时框架才把组件放到更低的 F 状态）
    InterlockedIncrement(&R->Refs);
    if (InterlockedCompareExchange(&Dev->RtpmHub.PmState, 0, 0) == (LONG)RKG_RTPM_CTL_STARTED &&
        Dev->Iface.DxgkCbSetPowerComponentActive != NULL && Dev->DxgkDeviceHandle != NULL) {
      InterlockedIncrement(&R->WddmActive);
      Dev->Iface.DxgkCbSetPowerComponentActive(Dev->DxgkDeviceHandle, 0u);
    }
    return STATUS_SUCCESS;
  }
  // 模式 2：计数与"在 F0"的读在同一段临界区里，与判定 DOWN 时清事件互斥：判定之前已计上的引用让判定拒绝 F1，判定之后
  //   计上的引用看到事件已清、置"要打开"并等。先取消空闲计时器：引用在手时到期只会被判定拒绝
  RkgGpuRtpmIdleCancel(Dev);
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  InterlockedIncrement(&R->Refs);
  InF0 = (KeReadStateEvent(&Dev->GpuRtpmK.OnF0) != 0) ? TRUE : FALSE;
  if (!InF0 && R->Stopping == 0 && Dev->GpuRtpmK.Work != NULL) {
    Dev->GpuRtpmK.RefWhy = Why;
    InterlockedExchange(&R->WantOn, 1);
    Queue = gpuRtpmQueueLocked(Dev);
  }
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  if (Queue) {
    IoQueueWorkItemEx(Dev->GpuRtpmK.Work, gpuRtpmWorkRoutine, DelayedWorkQueue, Dev);
  }
  if (InF0) {
    return STATUS_SUCCESS;
  }
  Wait.QuadPart = -10000LL * (LONGLONG)RKG_GPU_RTPM_REF_WAIT_MS;
  St = KeWaitForSingleObject(&Dev->GpuRtpmK.OnF0, Executive, KernelMode, FALSE, &Wait);
  if (St == STATUS_SUCCESS) {                        // STATUS_TIMEOUT 的 NT_SUCCESS() 也为真，只认 STATUS_SUCCESS
    return STATUS_SUCCESS;
  }
  Nth = InterlockedIncrement(&R->RefTimeout);
  if (Nth == 1) {
    GpuLog('E', "gpu rtpm: active reference (%s): component 0 is not in F0 after %u ms (F%u, HwState %s, engine %ld, "
           "stopping %ld, queued %ld) -> STATUS_DEVICE_BUSY (the same reason is only counted after this)",
           (Why != NULL) ? Why : "?", RKG_GPU_RTPM_REF_WAIT_MS, R->Cur, GpuStateName(Dev->HwState), gpuRtpmEngState(Dev),
           R->Stopping, R->Queued);
  }
  RkgGpuRtpmHwUnref(Dev, Why);                       // 没取到：计数退回，调用方不访问硬件、不再配 Unref
  return STATUS_DEVICE_BUSY;
}

_Use_decl_annotations_
VOID
RkgGpuRtpmHwUnref (PGPU_DEVICE Dev, PCSTR Why)
{
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  KIRQL         Irql;

  if (R->Mode == RKG_GPU_RTPM_MODE_OFF) {
    return;
  }
  if (!gpuRtpmRefCallerOk(Dev, Why, "active reference release")) {
    return;
  }
  gpuRtpmLockEnsure(Dev);
  KeAcquireSpinLock(&Dev->GpuRtpmK.Lock, &Irql);
  if (R->Refs > 0) {
    InterlockedDecrement(&R->Refs);
  }
  KeReleaseSpinLock(&Dev->GpuRtpmK.Lock, Irql);
  if (R->Mode != RKG_GPU_RTPM_MODE_WDDM) {
    RkgGpuRtpmIdleEdge(Dev);                         // 模式 2：最后一个引用放掉时可能已空闲（调用方已放掉全部驱动锁）
    return;
  }
  // 模式 1：只给真的调过 Active 的那几次配 Idle（STARTED 之前取的引用没有调 Active）；STOPPED 之后不再调回调
  if (InterlockedDecrement(&R->WddmActive) < 0) {
    InterlockedIncrement(&R->WddmActive);
    return;
  }
  if (InterlockedCompareExchange(&Dev->RtpmHub.PmState, 0, 0) != (LONG)RKG_RTPM_CTL_STOPPED &&
      Dev->Iface.DxgkCbSetPowerComponentIdle != NULL && Dev->DxgkDeviceHandle != NULL) {
    Dev->Iface.DxgkCbSetPowerComponentIdle(Dev->DxgkDeviceHandle, 0u);
  }
}
