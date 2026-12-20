// pwrsave_calc.c：pwrsave.h 中纯判定的实现——断电前挂起全部在槽任务组、引擎挂起与恢复的状态转移与提交去向、
// D3 走温路径还是冷路径、D0 温重启的选路与结果、段保留标志的组合、电源循环测试入口的开关与入参、
// 渲染引擎入口的放行判定、冷丢失标志与退役项的上报顺序。
// 文档：KMD-HIB-GSUSP、KMD-HIB-WARM
// SPDX-License-Identifier: MIT
// Copyright 2023 Collabora ltd.
// Copyright (c) 2026 Meari
// 上面的上游版权行照 Linux drivers/gpu/drm/panthor/panthor_sched.c 保留；panthor 按其双许可中的 MIT 使用。
//
// 参考实现见 [参考: ref/linux/panthor/panthor_sched.c:2826-2956]（挂起全部组、超时改终止、清缓存失败全部终止、逐组解绑）。
// 本文件不包含 rk3588gpu.h/ntddk.h，类型用 uint32_t，才能进主机单测 test/run-core.ps1。
#include "pwrsave.h"

// 每槽第一次的请求。panthor 的规则：能运行的组发 SUSPEND，其余发 TERMINATE（group_can_run 为假、或状态已不是 ACTIVE）。
// 已挂起的组没有现场要再存，不发请求；空槽更不发。
uint32_t
RkgPsSlotRequest (uint32_t Present, uint32_t State, uint32_t CanRun)
{
  if (Present == 0) {
    return RKG_PS_ACT_NONE;
  }
  if (State == RKG_PS_GROUP_SUSPENDED) {
    return RKG_PS_ACT_NONE;
  }
  if (CanRun != 0 && State == RKG_PS_GROUP_ACTIVE) {
    return RKG_PS_ACT_SUSPEND;
  }
  return RKG_PS_ACT_TERMINATE;
}

// 预留区不可达时 SUSPEND 的现场写回会落在不可达的地址上（tiler 堆上下文在预留区里），这个组的现场保不住；
// TERMINATE 不写回，所以改发终止。不能运行的组本来就发终止，已挂起与空槽本来就不发，预留区对它们不起作用。
uint32_t
RkgPsSlotRequestResv (uint32_t Present, uint32_t State, uint32_t CanRun, uint32_t Unlinked)
{
  uint32_t Act = RkgPsSlotRequest(Present, State, CanRun);

  if (Act == RKG_PS_ACT_SUSPEND && Unlinked != 0) {
    return RKG_PS_ACT_TERMINATE;
  }
  return Act;
}

// 逐槽定去向、整体定结果。
// - 硬件不可用：一个请求都发不出去（调用者跳过写入与门铃寄存器），全部按终止收，调用者退回冷路径。
// - 挂起没 ack：改发终止，只作废这个组；其余组仍然保留（板上一次挂起超时 114238 us、acked 0、状态仍 1）。
// - 挂起已 ack 但清 L2/LSC 失败：挂起现场不保证已写回内存，刚挂起的组全部终止，调用者退回冷路径。
// - 终止没 ack：按已终止处理（panthor 同法：软复位会终止全部在槽组），但计数给调用者，由它退回冷路径。
// - 能运行而预留区不可达：第一次就发终止。确认后记"预留区不可达"，只作废这个组，其余组仍然保留；没 ack 时与其它
//   终止没 ack 相同。
uint32_t
RkgPsPlan (const RKG_PS_IN *In, RKG_PS_PLAN *Out)
{
  uint32_t N = In->SlotCount;
  uint32_t SuspendedNow = 0;
  uint32_t Lost;
  uint32_t s;

  if (N > RKG_PS_SLOTS) {
    N = RKG_PS_SLOTS;
  }
  Out->FirstMask = 0;
  Out->EscalateMask = 0;
  Out->SuspendCount = 0;
  Out->KeepCount = 0;
  Out->TerminateCount = 0;
  Out->NoAckCount = 0;
  Out->UnlinkedCount = 0;
  for (s = 0; s < RKG_PS_SLOTS; s++) {
    Out->Slots[s].Act = RKG_PS_ACT_NONE;
    Out->Slots[s].Res = RKG_PS_SLOT_EMPTY;
    Out->Slots[s].Terminate = 0;
  }

  for (s = 0; s < N; s++) {
    const RKG_PS_SLOT_IN *Si = &In->Slots[s];
    RKG_PS_SLOT_OUT     *So = &Out->Slots[s];

    if (Si->Present == 0) {
      continue;
    }
    So->Act = RkgPsSlotRequestResv(Si->Present, Si->State, Si->CanRun, Si->Unlinked);
    Lost = (So->Act != RkgPsSlotRequest(Si->Present, Si->State, Si->CanRun)) ? 1u : 0u;   // 预留区把 SUSPEND 改为终止
    if (In->HwOk == 0) {
      So->Act = RKG_PS_ACT_TERMINATE;               // 请求发不出去：按已终止收
      So->Res = RKG_PS_SLOT_TERM_NOACK;
      Out->TerminateCount++;
      Out->NoAckCount++;
      continue;
    }
    if (So->Act == RKG_PS_ACT_NONE) {
      So->Res = (Si->State == RKG_PS_GROUP_SUSPENDED) ? RKG_PS_SLOT_ALREADY : RKG_PS_SLOT_EMPTY;
      if (So->Res == RKG_PS_SLOT_ALREADY) {
        Out->KeepCount++;
      }
      continue;
    }
    Out->FirstMask |= 1u << s;
    if (So->Act == RKG_PS_ACT_SUSPEND) {
      Out->SuspendCount++;
      if (Si->AckOk == 0) {
        So->Res = RKG_PS_SLOT_TERM_TIMEOUT;
        So->Terminate = 1;
        Out->EscalateMask |= 1u << s;
        Out->TerminateCount++;
      } else if (In->FlushFailed != 0) {
        SuspendedNow++;                              // 挂起确认过：清缓存失败时这些组全部终止
        So->Res = RKG_PS_SLOT_TERM_FLUSH;
        Out->TerminateCount++;
      } else {
        So->Res = RKG_PS_SLOT_KEPT;
        Out->KeepCount++;
        SuspendedNow++;
      }
    } else {
      if (Si->AckOk != 0) {
        So->Res = Lost ? RKG_PS_SLOT_TERM_UNLINKED : RKG_PS_SLOT_TERM_RUNNING;
      } else {
        So->Res = RKG_PS_SLOT_TERM_NOACK;
        Out->NoAckCount++;
      }
      Out->UnlinkedCount += Lost;
      Out->TerminateCount++;
    }
  }

  if (Out->KeepCount == 0 && Out->TerminateCount == 0) {
    Out->Result = RKG_PS_EMPTY;
  } else if (In->HwOk == 0) {
    Out->Result = RKG_PS_ALL_TERMINATED;
  } else if (In->FlushFailed != 0 && SuspendedNow != 0) {
    Out->Result = RKG_PS_FLUSH_FAIL;
  } else if (Out->KeepCount != 0) {
    Out->Result = (Out->TerminateCount != 0) ? RKG_PS_MIXED : RKG_PS_ALL_SUSPENDED;
  } else {
    Out->Result = RKG_PS_ALL_TERMINATED;
  }
  return Out->Result;
}

// ---- 引擎挂起与恢复的状态转移 -----------------------------------------------------------------------------------------
// 三条电源动作与五个状态的全部组合都在这里定：
// - SUSPEND：可用 → 已挂起；已挂起再挂起是幂等；其余（已停、复位中、故障）不接受，调用者走现行冷路径。
// - RESUME：已挂起 → 可用；可用再恢复是幂等；其余不接受（已停要先做完整 bringup，故障要走冷路径）。
// - STOP：可用 / 已挂起 / 故障 → 已停；已停是幂等；复位中不接受（等复位结束）。现有 RkgEngineStopLocked 的行为不变。
uint32_t
RkgPsEngineNext (uint32_t Op, uint32_t State)
{
  switch (Op) {
  case RKG_PS_ENG_OP_SUSPEND:
    if (State == RKG_PS_ENG_READY || State == RKG_PS_ENG_SUSPENDED) {
      return RKG_PS_ENG_SUSPENDED;
    }
    return RKG_PS_ENG_ILLEGAL;
  case RKG_PS_ENG_OP_RESUME:
    if (State == RKG_PS_ENG_SUSPENDED || State == RKG_PS_ENG_READY) {
      return RKG_PS_ENG_READY;
    }
    return RKG_PS_ENG_ILLEGAL;
  case RKG_PS_ENG_OP_STOP:
    if (State == RKG_PS_ENG_READY || State == RKG_PS_ENG_SUSPENDED || State == RKG_PS_ENG_LOST ||
        State == RKG_PS_ENG_OFF) {
      return RKG_PS_ENG_OFF;
    }
    return RKG_PS_ENG_ILLEGAL;
  default:
    return RKG_PS_ENG_ILLEGAL;
  }
}

// 提交入队后推不推。已挂起时不推：AS 已解绑、组不在槽，推了也没人执行；作业留在待发队列，恢复后由调度线程绑回再推。
// 判死、没绑槽、硬件不可用同样只入队（与调度线程的判死门同口径）。状态不认识时也按入队处理，不在这里拒收。
uint32_t
RkgPsSubmitRoute (uint32_t EngState, uint32_t Faulted, uint32_t Bound)
{
  if (EngState == RKG_PS_ENG_SUSPENDED) {
    return RKG_PS_SUB_DEFER;
  }
  if (EngState == RKG_PS_ENG_READY && Faulted == 0 && Bound != 0) {
    return RKG_PS_SUB_PUSH;
  }
  return RKG_PS_SUB_DEFER;
}

// ---- D3 走温路径还是冷路径 ---------------------------------------------------------------------------------------------
// 只有"非关机系 + 开关开着 + 引擎可用或已挂起 + 硬件在跑（或已经断电保留内存）"四件事同时成立才走温路径。
// 判定顺序按上面写的来：关机系与开关是结构上的选择，先判；引擎与 HwState 是这一刻的状态，后判。
// 已断电保留内存再收到 D3 时回温路径，温断电入口按幂等返回，不重复断一次电（见 device.c GpuPowerSuspendLocked）。
uint32_t
RkgPsPowerRoute (uint32_t ActionType, uint32_t EngState, uint32_t HwState, uint32_t WarmPower)
{
  if (ActionType == RKG_PS_ACTION_SHUTDOWN || ActionType == RKG_PS_ACTION_SHUTDOWN_RESET ||
      ActionType == RKG_PS_ACTION_SHUTDOWN_OFF) {
    return RKG_PS_POWER_COLD_ACTION;
  }
  if (WarmPower == 0) {
    return RKG_PS_POWER_COLD_SWITCH;
  }
  if (EngState != RKG_PS_ENG_READY && EngState != RKG_PS_ENG_SUSPENDED) {
    return RKG_PS_POWER_COLD_ENGINE;
  }
  if (HwState != RKG_PS_HW_FW_RUNNING && HwState != RKG_PS_HW_OFF_KEPT) {
    return RKG_PS_POWER_COLD_HW;
  }
  return RKG_PS_POWER_WARM;
}

const char *
RkgPsPowerRouteName (uint32_t Route)
{
  switch (Route) {
  case RKG_PS_POWER_WARM:
    return "warm";
  case RKG_PS_POWER_COLD_ACTION:
    return "cold (shutdown action)";
  case RKG_PS_POWER_COLD_SWITCH:
    return "cold (WarmPower 0)";
  case RKG_PS_POWER_COLD_ENGINE:
    return "cold (engine not ready)";
  case RKG_PS_POWER_COLD_HW:
    return "cold (hardware not running)";
  default:
    return "?";
  }
}

// ---- D0 温重启 ---------------------------------------------------------------------------------------------------------
// 只有"开关开着 + HwState 是断电且保留内存 + 引擎已挂起"三件事同时成立才走温重启。开关先判：写 0 是明确要求现行
// 行为，不再看别的状态。没有保留的内存（或已经不是那个状态）只能走冷 bringup；引擎不是挂起时温重启也接不上组。
uint32_t
RkgPsWarmResumeRoute (uint32_t HwState, uint32_t EngState, uint32_t WarmPower)
{
  if (WarmPower == 0) {
    return RKG_PS_RESUME_COLD_SWITCH;
  }
  if (HwState != RKG_PS_HW_OFF_KEPT) {
    return RKG_PS_RESUME_COLD_STATE;
  }
  if (EngState != RKG_PS_ENG_SUSPENDED) {
    return RKG_PS_RESUME_COLD_ENGINE;
  }
  return RKG_PS_RESUME_WARM;
}

const char *
RkgPsWarmResumeRouteName (uint32_t Route)
{
  switch (Route) {
  case RKG_PS_RESUME_WARM:
    return "warm";
  case RKG_PS_RESUME_COLD_SWITCH:
    return "cold (WarmPower 0)";
  case RKG_PS_RESUME_COLD_STATE:
    return "cold (HwState not OFF_KEPT)";
  case RKG_PS_RESUME_COLD_ENGINE:
    return "cold (engine not suspended)";
  default:
    return "?";
  }
}

const char *
RkgPsWarmStepName (uint32_t Step)
{
  switch (Step) {
  case RKG_PS_WSTEP_POWER_ON:
    return "power on";
  case RKG_PS_WSTEP_RESET:
    return "reset soft";
  case RKG_PS_WSTEP_L2_ON:
    return "l2 on";
  case RKG_PS_WSTEP_FW:
    return "firmware reload and start";
  case RKG_PS_WSTEP_ENGINE:
    return "engine resume";
  case RKG_PS_WSTEP_DONE:
    return "none";
  default:
    return "?";
  }
}

// 成功与失败的判定只看状态码（NT_SUCCESS = 状态码非负）。失败时把步骤与状态码原样带给调用者，日志与退回冷 bringup
// 都用这份结果；成功时步骤归一成 DONE，保留的组数与 VM 数照原样带出（取自温断电的计数）。
void
RkgPsWarmResumeOutcome (uint32_t GroupsKept, uint32_t Vms, uint32_t Step, int32_t Status, RKG_PS_WARM_RESUME *Out)
{
  Out->Ok = (Status >= 0) ? 1u : 0u;
  Out->Step = Out->Ok ? RKG_PS_WSTEP_DONE : Step;
  Out->Status = Status;
  Out->GroupsKept = GroupsKept;
  Out->Vms = Vms;
}

// ---- 段的保留标志 -------------------------------------------------------------------------------------------------------
// 系统只认四种组合：1/1/0、1/0/1、1/0/0、0/0/0（待机 / 休眠 / 部分休眠）；两个休眠位都要求同时设待机位
// [SDK: shared/d3dkmddi.h]。缺待机位时先补上；补完若成了 1/1/1
// （两个休眠位同时设）就不是合法组合，拒绝，不归一成一个看似合法的值。带三个保留位以外的位同样拒绝：那是调用方
// 传错，静默丢弃会掩盖错误。
uint32_t
RkgPsSegPreserve (uint32_t Want, uint32_t *Out)
{
  uint32_t Got = Want & RKG_PS_SEG_KEEP_MASK;

  if (Got != Want) {
    *Out = 0;
    return RKG_PS_SEG_REFUSED;
  }
  if ((Got & (RKG_PS_SEG_KEEP_HIBERNATE | RKG_PS_SEG_KEEP_PARTIAL)) != 0 &&
      (Got & RKG_PS_SEG_KEEP_STANDBY) == 0) {
    Got |= RKG_PS_SEG_KEEP_STANDBY;
  }
  if (!RkgPsSegPreserveLegal(Got)) {
    *Out = 0;
    return RKG_PS_SEG_REFUSED;
  }
  *Out = Got;
  return (Got == Want) ? RKG_PS_SEG_LEGAL : RKG_PS_SEG_NORMALIZED;
}

uint32_t
RkgPsSegPreserveLegal (uint32_t Flags)
{
  uint32_t P = Flags & RKG_PS_SEG_KEEP_MASK;

  return (P == 0u || P == RKG_PS_SEG_KEEP_STANDBY ||
          P == (RKG_PS_SEG_KEEP_STANDBY | RKG_PS_SEG_KEEP_HIBERNATE) ||
          P == (RKG_PS_SEG_KEEP_STANDBY | RKG_PS_SEG_KEEP_PARTIAL)) ? 1u : 0u;
}

const char *
RkgPsSegPreserveName (uint32_t Result)
{
  switch (Result) {
  case RKG_PS_SEG_LEGAL:
    return "legal";
  case RKG_PS_SEG_NORMALIZED:
    return "normalized";
  case RKG_PS_SEG_REFUSED:
    return "refused";
  default:
    return "?";
  }
}

// ---- 电源循环测试入口 ---------------------------------------------------------------------------------------------------
// 拒绝的原因按顺序判：开关、OffMs、Mode、HwState、引擎。一次循环要从"GPU 正在跑、引擎 ready"开始：HwState 不是
// FW_RUNNING 就没有能停的 MCU，引擎在复位中或已停也接不上后面的温重启；已挂起或已断电保留内存说明上一次循环没有收尾，
// 同样拒绝。开关在 StartDevice 已归一成 0/1，这里非 0 一律当开，方便主机单测直接传入注册表原值。
uint32_t
RkgPsPowerCycleCheck (uint32_t OffMs, uint32_t Mode, uint32_t PowerCycleTest, uint32_t HwState, uint32_t EngState)
{
  if (PowerCycleTest == 0) {
    return RKG_PS_PC_REF_SWITCH;
  }
  if (OffMs > RKG_PS_PC_OFF_MS_MAX) {
    return RKG_PS_PC_REF_OFFMS;
  }
  if (Mode != 0u && Mode != 1u) {
    return RKG_PS_PC_REF_MODE;
  }
  if (HwState != RKG_PS_HW_FW_RUNNING) {
    return RKG_PS_PC_REF_HW;
  }
  if (EngState != RKG_PS_ENG_READY) {
    return RKG_PS_PC_REF_ENGINE;
  }
  return RKG_PS_PC_OK;
}

const char *
RkgPsPowerCycleReasonName (uint32_t Reason)
{
  switch (Reason) {
  case RKG_PS_PC_OK:
    return "ok";
  case RKG_PS_PC_REF_SWITCH:
    return "refused (PowerCycleTest 0)";
  case RKG_PS_PC_REF_OFFMS:
    return "refused (OffMs out of range)";
  case RKG_PS_PC_REF_MODE:
    return "refused (Mode not 0 or 1)";
  case RKG_PS_PC_REF_HW:
    return "refused (HwState not FW_RUNNING)";
  case RKG_PS_PC_REF_ENGINE:
    return "refused (engine not Ready)";
  default:
    return "?";
  }
}

// ---- 渲染引擎入口的放行判定 ---------------------------------------------------------------------------------------------
// 状态先判：挂起在置 SUSPENDED 之后才收 rundown，所以挂起期间两个条件同时不合格，报"不是 READY"更能说明要等恢复。
// 状态是 READY 而 rundown 已收掉，只可能是恢复没有重开 rundown（温重启的征状），单列一个原因。
uint32_t
RkgPsEntryGate (uint32_t EngState, uint32_t RundownCompleted)
{
  if (EngState != RKG_PS_ENG_READY) {
    return RKG_PS_GATE_REF_STATE;
  }
  if (RundownCompleted != 0u) {
    return RKG_PS_GATE_REF_RUNDOWN;
  }
  return RKG_PS_GATE_OK;
}

const char *
RkgPsEntryGateName (uint32_t Gate)
{
  switch (Gate) {
  case RKG_PS_GATE_OK:
    return "ok";
  case RKG_PS_GATE_REF_STATE:
    return "refused (engine not Ready)";
  case RKG_PS_GATE_REF_RUNDOWN:
    return "refused (rundown completed)";
  case RKG_PS_GATE_OK_RTPM_OFF:
    return "ok (runtime power off)";
  default:
    return "?";
  }
}

// ---- 冷丢失标志与上报顺序 -----------------------------------------------------------------------------------------------
// 只有可恢复冷路径（电源循环测试的冷分支）终止的旧组置标志：温路径的单组终止与 PnP 停止行为不变。已销毁的组不置，
// 复位后清表留下的 DEAD 组也不置——它们的上下文早已随复位失效，VidSch 也已把 fence 当完成报出。
uint32_t
RkgPsColdLostMark (uint32_t ColdEntry, uint32_t State, uint32_t Destroyed)
{
  if (ColdEntry == 0u) {
    return RKG_PS_COLD_KEEP;
  }
  if (Destroyed != 0u) {
    return RKG_PS_COLD_KEEP;
  }
  if (State == RKG_PS_GROUP_DEAD) {
    return RKG_PS_COLD_SKIP_DEAD;
  }
  return RKG_PS_COLD_MARK;
}

const char *
RkgPsColdLostMarkName (uint32_t Mark)
{
  switch (Mark) {
  case RKG_PS_COLD_KEEP:
    return "keep (not a cold entry)";
  case RKG_PS_COLD_MARK:
    return "mark";
  case RKG_PS_COLD_SKIP_DEAD:
    return "skip (dead group)";
  default:
    return "?";
  }
}

// 故障项按 fence 顺序原位上报：它之前的普通项先报完成（只报那一段的最后一个），再报故障；故障项之后的普通项
// 不得先于故障报完成——先报完成会让节点的完成值越过肇事 fence，用户态先看到 fence 前进、再看到错误。
// 最后报这一批的最后一个 fence（按提交顺序取最后一项，fence 回绕时也成立）；它已被故障抬到时上报器不再重复报。
// 步骤数最多是 2 × 故障数 + 1，Count 不超过 RKG_PS_REPORT_MAX 时故障与完成交替也装得下（Step 的长度见 pwrsave.h）。
uint32_t
RkgPsRetireReportPlan (const RKG_PS_RETIRE_IN *In, uint32_t Count, RKG_PS_REPORT_PLAN *Out)
{
  uint32_t i;
  uint32_t Unreported = 0u;     // 上一步之后还没报的普通项个数

  if (Out == NULL || Count == 0u || Count > RKG_PS_REPORT_MAX) {
    return 0u;
  }
  if (In == NULL) {
    return 0u;
  }
  Out->Steps = 0u;
  Out->Faults = 0u;
  Out->Completed = 0u;
  for (i = 0; i < Count; i++) {
    if (In[i].Fault == 0u) {
      Unreported++;
      continue;
    }
    if (Unreported != 0u) {
      Out->Step[Out->Steps].Kind = RKG_PS_REPORT_DONE;
      Out->Step[Out->Steps].FenceId = In[i - 1u].FenceId;
      Out->Steps++;
      Unreported = 0u;
    }
    Out->Step[Out->Steps].Kind = RKG_PS_REPORT_FAULT;
    Out->Step[Out->Steps].FenceId = In[i].FenceId;
    Out->Steps++;
    Out->Faults++;
  }
  Out->Step[Out->Steps].Kind = RKG_PS_REPORT_DONE;
  Out->Step[Out->Steps].FenceId = In[Count - 1u].FenceId;
  Out->Steps++;
  Out->Completed = In[Count - 1u].FenceId;
  return Out->Steps;
}
