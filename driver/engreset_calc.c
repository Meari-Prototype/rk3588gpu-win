// engreset_calc.c：单引擎复位的纯判定。
// 文档：KMD-RCV-ENG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 另有四项判定：刚 ack 的受害组要不要收尾（RkgErVictimNeedsFinish）、复位计数什么时候
// 加一（RkgErCountsReset）、挂起等待结束时的收尾（RkgErSuspendPlan）、测试钩子 DEFER_FATAL 的推迟判定
//（RkgErDeferVerdict / RkgErDeferSuspendTakes）。
// 本文件不包含 rk3588gpu.h/ntddk.h，类型用 uint32_t，才能进主机单测 test/run-core.ps1。
#include "engreset.h"

int
RkgErSucceeded (uint32_t Result)
{
  return (Result == RKG_ER_OK || Result == RKG_ER_OK_NOTHING);
}

// 第一次循环收到 TERMINATE ack 后，RkgCsgSyncStateLocked 已经把 G->State 置为 TERMINATED，
// 第二循环若按"TERMINATED 就跳过"会把刚终止的组留在槽上：Done 不加、逐组日志不写、不解绑，直到进程销毁。
// 因此"本次刚 ack 的组"必须收尾；只有调用前就已经 DEAD / TERMINATED 的组才跳过（不重复收）。
int
RkgErVictimNeedsFinish (uint32_t State, uint32_t TerminatedHere)
{
  if (State == RKG_ER_GROUP_DEAD) {
    return 0;                                        // 已收尾：重复项 / 整卡复位收掉的组，不再动
  }
  if (TerminatedHere != 0) {
    return 1;                                        // 本次刚 ack：状态已是 TERMINATED，但槽与未完成作业还没收
  }
  return (State == RKG_ER_GROUP_TERMINATED) ? 0 : 1;
}

// 判主因与连带（规则见 engreset.h 的声明处）。
uint32_t
RkgErResetVerdict (uint32_t Timedout, uint32_t Fatal, uint32_t FatalQueues, uint32_t CulpritKnown)
{
  if (Timedout != 0u || Fatal != 0u || FatalQueues != 0u) {
    return RKG_ER_VERDICT_KEEP;
  }
  return (CulpritKnown != 0u) ? RKG_ER_VERDICT_INNOCENT : RKG_ER_VERDICT_CULPRIT;
}

// 复位判主因时这个组是否算已知主因：PendInvalidate 是驱动先杀、等本次 ResetHwEngine 作废的真凶；其余三个是
// 复位前已置的出错标记。任一非 0 即算。
int
RkgErCulpritMark (uint32_t Timedout, uint32_t Fatal, uint32_t FatalQueues, uint32_t PendInvalidate)
{
  return (Timedout != 0u || Fatal != 0u || FatalQueues != 0u || PendInvalidate != 0u) ? 1 : 0;
}

// 已有 PendInvalidate 主因组且其余组健康、硬件固件健康时：只作废待作废主因组，正常排队组不连坐。
int
RkgErPendOnly (uint32_t HasPendCulprit, uint32_t OtherBad, uint32_t HwHealthy)
{
  return (HasPendCulprit != 0u && OtherBad == 0u && HwHealthy != 0u) ? 1 : 0;
}

// 计数口径：返回成功（RKG_ER_OK）且真收了组（Done != 0）才加一。没有未完成包的 OK_NOTHING 与
// "受害者全在调用前就收掉了"的 OK 都不加，免得一个组没终止却把计数推高。
int
RkgErCountsReset (uint32_t Result, uint32_t Done)
{
  return (Result == RKG_ER_OK && Done != 0) ? 1 : 0;
}

// 挂起等待结束时的收尾方式。开发板实测：一条自调用 CALL 流报 CS 致命错误（exception 0x4a），
// 约 3 ms 后 VidSch 发来抢占请求；挂起 CSG 2 等满 114238 us 没 ack，驱动把引擎判死，ResetEngine 返回失败，
// 系统整卡复位。同一块板稍后一次同种异常里，调度轮先读到 CS_FATAL 再把组 TERMINATE 掉，别的组正常完成，没有复位。
// 判定只看 CS 的事件位（req/ack 差，与中断收尾同一判法）：CS 输出的 Fatal/Fault 字段可能是上一次的旧值。
// 挂起是否确认都一样收尾——确认了组已离槽，只做簿记；没确认就发 TERMINATE 把这个 CSG 收掉。
// 例外：ack 是坏状态时，csg_slot_sync_state_locked 已把组置 TERMINATED 并排了整卡复位，不再按规则 1 收。
//
// 请求一律异步：发出后不持锁等待，调度线程每轮调一次本函数。固件在着色器任务上要 41～255 ms 才确认 SUSPEND
// （开发板实测），这不是引擎死，只是慢。固件确认上限按 kbase 换算（suspack.h 的 RKG_CSG_SUSPEND_TIMEOUT_US）；
// 到上限仍未确认时照 panthor_sched_suspend 升级为终止这个 CSG，TERMINATE 也不确认时杀组路径才判引擎死
// [参考: ref/linux/panthor/panthor_sched.c:2849-2902]。
uint32_t
RkgErSuspendPlan (const RKG_ER_SUSPEND_INPUT *In)
{
  // 规则 1：出错的组不能继续跑，按致命错误收尾，不判引擎死。只对还在槽上（ACTIVE）或挂起已确认（SUSPENDED）的组；
  // 坏状态已经由同步状态那一步排了复位。
  if ((In->FatalCs != 0 || In->FaultCs != 0) &&
      (In->State == RKG_ER_GROUP_ACTIVE || In->State == RKG_ER_GROUP_SUSPENDED)) {
    return RKG_ER_SUSPEND_FATAL;
  }
  // 规则 2：TDR 在进行或引擎已判死：等下去没有意义，这个组交给复位收（复位持 HwGate 独占时这里也不能访问硬件）。
  if (In->TdrActive != 0u || In->Faulted != 0u) {
    return RKG_ER_SUSPEND_RESET;
  }
  if (In->Status == 0 && (In->Acked & RKG_ER_CSG_STATE_MASK) == RKG_ER_CSG_STATE_MASK &&
      In->State == RKG_ER_GROUP_SUSPENDED) {
    return RKG_ER_SUSPEND_OK;                          // 规则 3：挂起已确认，没有待处理的故障：照成功路径离槽
  }
  // 规则 4：没确认、没故障。没到上限就继续等；到上限升级为终止这个 CSG，不直接判引擎死。
  return (In->WaitedUs < In->LimitUs) ? RKG_ER_SUSPEND_WAIT : RKG_ER_SUSPEND_ESCALATE;
}

// 测试钩子 DEFER_FATAL 的推迟判定。开发板实测：不推迟时肇事组上槽后几十微秒就出 CS_FATAL，
// 驱动立即单独终止它，抢占请求每次都落在别的组上，致命错误与挂起从未在同一轮相遇。因此 kmtsmoke -FatalPreempt 在
// 提交肇事流之前用 ENGINE_CTL op 5 设下推迟：调度线程读到的第一个 CS 致命错误先不处理（事件位保持未确认），最多推迟
// 这么多毫秒；推迟期间这个 CSG 进了挂起等待就由上面的 RkgErSuspendPlan 按致命错误收尾，到时还没遇挂起就按原路径处理。
// 只推迟这一个组的这一次事件：推迟期间别的组的致命错误仍然处理（一次性押在第一个读到的上）。
uint32_t
RkgErDeferVerdict (RKG_ER_DEFER *St, const RKG_ER_DEFER_EVENT *Ev)
{
  if (St->Active != 0) {
    if (Ev->Group == St->TargetGroup && Ev->Slot == St->TargetSlot && Ev->Cs == St->TargetCs) {
      if (Ev->NowUs < St->DeadlineUs) {
        return RKG_ER_DEFER_HOLD;                      // 同一个事件未到期：继续压着（不再写日志）
      }
      St->Active = 0;                                  // 到期：一次性结束，按原路径处理
      return RKG_ER_DEFER_EXPIRED;
    }
    return RKG_ER_DEFER_PROCESS;                       // 别的组 / 别的事件：仍然处理（一次性已押在目标上）
  }
  if (St->Armed == 0) {
    return RKG_ER_DEFER_PROCESS;                       // 未设定，或一次性已经用掉
  }
  St->Armed = 0;                                       // 押在第一个读到的致命错误上
  St->Active = 1;
  St->TargetGroup = Ev->Group;
  St->TargetSlot = Ev->Slot;
  St->TargetCs = Ev->Cs;
  St->DeadlineUs = Ev->NowUs + (uint64_t)St->ArmMs * 1000u;
  return RKG_ER_DEFER_FIRST;
}

// 挂起等待结束时的检查收走推迟中的事件：挂起等待结束时按致命错误收尾的那条路（RKG_ER_SUSPEND_FATAL）
// 本来就会应答并处理这个事件，这里只把一次性状态清掉，让随后的处理不再被推迟挡住。
int
RkgErDeferSuspendTakes (RKG_ER_DEFER *St, uint32_t Group, uint32_t Slot, uint32_t Cs)
{
  if (St->Active == 0 || Group != St->TargetGroup || Slot != St->TargetSlot || Cs != St->TargetCs) {
    return 0;
  }
  St->Active = 0;
  return 1;
}

// 驱动的检查口径是闭区间 [最后完成, 最后提交]（两端都算），用 32 位有符号差值比较，0xFFFFFFFF → 1 的跨越成立。
// 系统判设备丢失的区间是 (最后完成, 最后提交]，与这里差一个左端点：调这个函数只核"值合法"，不据此判丢失。
int
RkgErFenceInWindow (uint32_t Fence, uint32_t Completed, uint32_t Submitted)
{
  return ((int32_t)(Fence - Completed) >= 0 && (int32_t)(Fence - Submitted) <= 0);
}

// 组的认法沿用中途抢占：在 Eng->WddmGroups 里找到才算。找不到的组（已销毁）不算受害，
// 否则会去解引用失效的弱指针。
static int
RkgErGroupLive (const RKG_ER_INPUT *In, uint32_t Group)
{
  uint32_t i;

  for (i = 0; i < In->LiveCount; i++) {
    if (In->LiveGroups[i] == Group) {
      return 1;
    }
  }
  return 0;
}

// 同组多项只记一次：受害组表按首次出现顺序排，终止按表来。
static int
RkgErIsVictim (const RKG_ER_PLAN *Out, uint32_t Group)
{
  uint32_t i;

  for (i = 0; i < Out->VictimCount; i++) {
    if (Out->Victims[i] == Group) {
      return 1;
    }
  }
  return 0;
}

uint32_t
RkgErPlan (const RKG_ER_INPUT *In, RKG_ER_PLAN *Out)
{
  uint32_t i;

  Out->FaultReason = In->FaultReason;
  Out->Completed = In->Completed;
  Out->Submitted = In->Submitted;
  Out->LastAborted = In->Completed;
  Out->VictimCount = 0;

  // 不拿锁先查的四项，任一不满足就返回失败。开关关排在最前：此时连日志都要与现状逐字相同。
  if (In->Enabled == 0) {
    Out->Result = RKG_ER_FAIL_OFF;
    return Out->Result;
  }
  if (In->Ready == 0) {
    Out->Result = RKG_ER_FAIL_STATE;
    return Out->Result;
  }
  if (In->Faulted != 0) {
    Out->Result = RKG_ER_FAIL_FAULTED;                 // 判死位由 reset.c 置，整卡复位成功后清 0；原因 1..6 都表示固件或命令流不可信
    return Out->Result;
  }
  if (In->TdrActive != 0) {
    Out->Result = RKG_ER_FAIL_TDR;
    return Out->Result;
  }
  // 没有未完成的包。系统把节点的最后完成值置为 LastAborted，这里填最后完成值。每次 TDR 系统连续调两次 ResetEngine，
  // 间隔约 40～50 ms，第二次进来时已无未完成包，走这一条返回成功，不终止任何组、不再动硬件。
  // 距上次成功的复位多久不参与判定：连续挂起交给系统的每进程上限，固件不可信时由复位核心的 PING 与 TERMINATE 应答查出。
  // 硬件队列的作业不进退役表，也不推 Dev->LastSubmittedFenceId；有未完成的硬件队列作业时同样不算无事。
  // 但"无事可做"连续答到上限之后不再答成功：硬件调度下节点栅栏恒 0，这一条对每个请求都成立，系统等的东西
  // 驱动手里没有，答成功就永远不升级整卡复位（开发板实测 80 分钟里每 3 s 一次）。
  if (In->Submitted == In->Completed && In->HwInFlight == 0) {
    if (In->NothingStreak >= RKG_ER_NOTHING_STREAK_MAX) {
      Out->Result = RKG_ER_FAIL_STUCK;
      return Out->Result;
    }
    Out->Result = RKG_ER_OK_NOTHING;
    return Out->Result;
  }

  // 有分页包就返回失败。系统看到被丢的分页包也会升级整卡，提前返回失败少一次无效的终止。
  if (In->HeldPaging != 0) {
    Out->Result = RKG_ER_FAIL_PAGING;
    return Out->Result;
  }
  for (i = 0; i < In->EntryCount; i++) {
    if (In->Entries[i].Type == RKG_ER_ENTRY_PAGING) {
      Out->Result = RKG_ER_FAIL_PAGING;
      return Out->Result;
    }
  }

  // LastAbortedFenceId 取驱动的最后提交值。取最老未完成包会让系统把已运行完的包再运行一次。
  Out->LastAborted = In->Submitted;

  // 受害组 = 退役表或保留表里有项的组。空包项没有组；找不到的组不算；同组多项只记一次。
  for (i = 0; i < In->EntryCount; i++) {
    uint32_t Group = In->Entries[i].Group;

    if (In->Entries[i].Type != RKG_ER_ENTRY_RENDER || Group == 0) {
      continue;
    }
    if (!RkgErGroupLive(In, Group) || RkgErIsVictim(Out, Group)) {
      continue;
    }
    if (Out->VictimCount == RKG_ER_MAX_VICTIMS) {
      Out->VictimCount = 0;                            // 表装不下就不终止任何组，交给整卡复位
      Out->Result = RKG_ER_FAIL_TOO_MANY;
      return Out->Result;
    }
    Out->Victims[Out->VictimCount++] = Group;
  }

  Out->Result = RKG_ER_OK;
  return Out->Result;
}

// 一个槽的 CSG 请求等不到确认时的现场判读（规则与依据见 engreset.h 的声明处）。只读入参，不访问硬件。
uint32_t
RkgErCsgAckVerdict (const RKG_ER_CSG_ACK_INPUT *In)
{
  if ((In->Ack & RKG_ER_CSG_STATE_MASK) == (In->WantState & RKG_ER_CSG_STATE_MASK)) {
    return RKG_ER_CSG_REQ_ACKED;                     // 超时那一刻已经变成这次请求的值：按已确认收
  }
  if (In->HwOn == 0u || In->IfaceReady == 0u || In->Faulted != 0u) {
    return RKG_ER_CSG_ENGINE_DOWN;                   // 门铃写不下去（或引擎已判死）：请求没有去处，不是固件不认
  }
  if (((In->Req ^ In->Ack) & RKG_ER_CSG_EVT_MASK) != 0u) {
    return RKG_ER_CSG_EVENTS_UNACKED;                // 还有没应答的事件位：先收走再发，别把整个引擎连坐
  }
  // 门铃是翻位信号：响门铃把这一位写成与 ack 相反的值，固件取走一次才把 ack 抄回同一个值（group.c 的
  // RkgRingCsgDoorbells 里调的 CsfToggleReqs = ((Ack ^ Mask) & Mask) | (Req & ~Mask)）。所以这一位与 ack 不同 = 还在等固件取；
  // 与 ack 相同 = 固件已经取走了这次请求。判据与参考实现一致：panthor_fw.h 的事件位定义一节写 req 位 = !ack 位，
  // panthor_fw.c 的 panthor_fw_csg_wait_acks 以 (ack & mask) == req 算应答 [参考: ref/linux/panthor/panthor_fw.h 的
  // CSG 事件位定义、panthor_fw.c 的 panthor_fw_wait_acks / panthor_fw_csg_wait_acks]。开发板上三次超时的日志行里这一位一律相等（`000000dd`、`0000003b`、`000000f6` 的 req 与 ack
  // 逐字相同），即门铃已被取走；旧代码在这里判成\"没取走\"，把状态域没变的现场说成了\"请求没送到\"。
  if ((((In->DoorbellReq ^ In->DoorbellAck) >> (In->Slot & 31u)) & 1u) != 0u) {
    return RKG_ER_CSG_DOORBELL_NOT_TAKEN;            // 这一位的 req 与 ack 不同：还在等固件取走这次请求
  }
  return RKG_ER_CSG_STATE_UNCHANGED;                 // 门铃已取走（req 位 == ack 位）、状态域没变
}

const char *
RkgErCsgAckName (uint32_t Verdict)
{
  switch (Verdict) {
  case RKG_ER_CSG_REQ_ACKED:          return "a request already acked";
  case RKG_ER_CSG_DOORBELL_NOT_TAKEN: return "doorbell still pending (the firmware has not taken the request yet)";
  case RKG_ER_CSG_STATE_UNCHANGED:    return "doorbell taken (req bit == ack bit) but the state field did not change";
  case RKG_ER_CSG_EVENTS_UNACKED:     return "events still unacked on that slot (the firmware finishes its state change "
                                             "before it takes another request in the same word)";
  case RKG_ER_CSG_ENGINE_DOWN:        return "the hardware is not running (or the engine is already faulted)";
  default:                            return "unknown verdict";
  }
}

int
RkgErCsgAckRetryable (uint32_t Verdict)
{
  return (Verdict != RKG_ER_CSG_REQ_ACKED && Verdict != RKG_ER_CSG_ENGINE_DOWN) ? 1 : 0;
}

// ---- 发终止前的两个前置步骤（规则与依据见 engreset.h 的声明处） -------------------------------------------------------

#define RKG_ER_CSG_BIT_DOORBELL   0x40000000u

// 往 Buf 追加一段文字（不越界，按截断收尾）。At 是已写入的字节数（Buf[At] 处开始写）；返回新的字节数。
static uint32_t
RkgErTextPut (char *Buf, uint32_t Cch, uint32_t At, const char *Text)
{
  uint32_t i = 0;

  if (Buf == 0 || Cch == 0u || Text == 0) {
    return At;
  }
  while (Text[i] != '\0' && At + 1u < Cch) {
    Buf[At++] = Text[i++];
  }
  Buf[At] = '\0';
  return At;
}

const char *
RkgErCsgStateName (uint32_t State)
{
  switch (State & RKG_ER_CSG_STATE_MASK) {
  case 0u:  return "TERMINATE";                      // CSF_CSG_STATE_TERMINATE
  case 1u:  return "START";                          // CSF_CSG_STATE_START
  case 2u:  return "SUSPEND";                        // CSF_CSG_STATE_SUSPEND
  case 3u:  return "RESUME";                         // CSF_CSG_STATE_RESUME
  default:  return "?";
  }
}

// 一个位的名字。只列 req 字里出现过的位：bit0-2 是状态域（由 RkgErCsgStateName 单独写），bit4 EP_CFG、bit5 STATUS_UPDATE
// 是 host 发的翻位请求，bit28/29/31 是固件置的事件位，bit30 是中断提示位；其余位本驱动不写，落 OTHER（十六进制在日志行里）。
static const char *
RkgErCsgBitName (uint32_t Bit)
{
  switch (Bit) {
  case 0x00000010u:  return "ENDPOINT_CONFIG(4)";
  case 0x00000020u:  return "STATUS_UPDATE(5)";
  case 0x10000000u:  return "SYNC_UPDATE(28)";
  case 0x20000000u:  return "IDLE(29)";
  case RKG_ER_CSG_BIT_DOORBELL: return "DOORBELL(30)";
  case 0x80000000u:  return "PROGRESS_TIMER_EVENT(31)";
  default:           return "OTHER";
  }
}

// 未应答的位按名字枚举（Req ^ Ack）：状态域单独写 req 与 ack 两个值，其余按位列名字。没有未应答的位写 "none"。
uint32_t
RkgErCsgUnackedText (uint32_t Req, uint32_t Ack, char *Buf, uint32_t Cch)
{
  uint32_t Pending = Req ^ Ack;
  uint32_t At = 0;
  uint32_t Bit;

  if (Buf == 0 || Cch == 0u) {
    return 0u;
  }
  Buf[0] = '\0';
  if (Pending == 0u) {
    return RkgErTextPut(Buf, Cch, At, "none");
  }
  if ((Pending & RKG_ER_CSG_STATE_MASK) != 0u) {
    At = RkgErTextPut(Buf, Cch, At, "STATE req=");
    At = RkgErTextPut(Buf, Cch, At, RkgErCsgStateName(Req));
    At = RkgErTextPut(Buf, Cch, At, " ack=");
    At = RkgErTextPut(Buf, Cch, At, RkgErCsgStateName(Ack));
  }
  for (Bit = 0x8u; Bit != 0u; Bit <<= 1) {             // 状态域之外逐位（bit3 起）
    if ((Pending & Bit) == 0u) {
      continue;
    }
    if (At != 0u) {
      At = RkgErTextPut(Buf, Cch, At, " ");
    }
    At = RkgErTextPut(Buf, Cch, At, RkgErCsgBitName(Bit));
  }
  return At;
}

// 收位计划：先应答事件位；只剩 ENDPOINT_CONFIG / STATUS_UPDATE 时等固件取走（host 不能自己应答翻位请求——应答是固件
// 把 ack 抄成 req）；到上限就 EXPIRED，调用者带着没收干净的现场继续发终止，不在这里多等。Expired 时也把还要应答的
// 事件位一并给出（调用者可以再应答一次），但本函数不再返回 ACK_EVT，避免固件持续置事件位时循环不停。
uint32_t
RkgErCsgDrainPlan (const RKG_ER_CSG_DRAIN_INPUT *In, RKG_ER_CSG_DRAIN_OUT *Out)
{
  uint32_t Evt;
  uint32_t Upd;

  if (In == 0 || Out == 0) {
    return RKG_ER_CSG_DRAIN_DONE;
  }
  Evt = (In->Req ^ In->Ack) & RKG_ER_CSG_EVT_MASK;
  Upd = (In->Req ^ In->Ack) & RKG_ER_CSG_UPD_MASK;
  Out->EvtAck = Evt;
  Out->Pending = Evt | Upd;
  if (In->Expired != 0u) {
    Out->Action = RKG_ER_CSG_DRAIN_EXPIRED;
    return Out->Action;
  }
  if (Evt != 0u) {
    Out->Action = RKG_ER_CSG_DRAIN_ACK_EVT;          // 事件位：ack 那几位抄回 req 即应答（panthor 同法）
    return Out->Action;
  }
  if (Upd != 0u) {
    Out->Action = RKG_ER_CSG_DRAIN_WAIT_UPDATE;
    return Out->Action;
  }
  Out->Action = RKG_ER_CSG_DRAIN_DONE;
  return Out->Action;
}
