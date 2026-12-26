// video_mcore_calc.h：视频两核调度的纯逻辑——提交时按上下文分派选引擎（VID-ENG-MCORE-PICK）、两引擎节点按提交
//   次序的上报表（VID-ENG-MCORE-ORDER）、按节点的抢占应答与页错误上报的推迟，以及节点的计数（诊断用）。只计算、
//   不访问硬件、不取锁：调用者（vdec.c 的提交与完成路径）在自己的锁内取好输入再调用。内核里的实际存储由提交路径
//   定（作业对象挂在节点的上报链表上，没有容量上限；上下文的绑定与在途数在节点上报表结构的绑定表里，表满时按
//   上报链表回退），本头另给定容量的数组模型 RKG_VID_MC_ORDER 与绑定表、抢占的模型，主机单测（test\hosttest_core.c
//   直接包含本文件）用它们驱动分派、上报与抢占的场景；内核的链表实现复用同一组判定（一项有没有结果、可上报前缀
//   的取法、绑定的查找、应答的判据、计数的口径）。分派规则、上报表的操作与各项计数的口径见
//   docs\video\engine\multicore\design.md 的两节与状态表。
// 文档：VID-ENG-MCORE
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu_wddm.h"   // uint32_t：内核态内建 typedef，用户态 <stdint.h>

// ---- 分派：提交时选节点内的引擎 --------------------------------------------------------------------------------------
// 入参的下标是"节点内的引擎序"（0 = 主引擎，1 = 第二引擎），不是全局引擎号；调用者先按节点表把这一节点的引擎
//   集合排成这个次序（主引擎在前）再传。Depth 是各引擎队列的当前深度（队首算一个），Usable 是各引擎是否可用
//   （口径见本文件的 RkgVidMcUsable：在运行或由运行时电源关着、没有标为失效、不在复位；主引擎没有起来时整个节点
//   不存在，进不到这里）。
//   返回 0 或 1 = 选中的节点内引擎序；RKG_VID_MC_PICK_NONE = 没有可用的引擎，按起点"引擎不可用"的现有路径处理
//   （提交拒绝并写原因行）。
//   规则与理由：上下文还有在途作业（已受理、未上报）时进它绑定着的引擎——同一上下文的相邻帧有参考依赖，在途
//   作业留在同一引擎的队列里即按提交次序依次执行，不需要另做"同一上下文至多一个在执行"的检查。绑定引擎是否
//   可用不再判：在途作业已在那个引擎的队列里，新作业换到另一引擎会先于它们执行；绑定引擎失效时它的现有路径
//   会把队列里的作业按失败上报，之后上下文的在途数归零，下一次提交自然换到可用的引擎。否则取集合里可用的
//   引擎中队列深度较小的一个，相等取引擎序小的（主引擎优先）。
#define RKG_VID_MC_PICK_NONE     2u

static __inline uint32_t
RkgVidMcPick (uint32_t CtxInflight, uint32_t CtxEng, const uint32_t Depth[2], const uint32_t Usable[2])
{
  uint32_t E;
  uint32_t Best = RKG_VID_MC_PICK_NONE;

  if (CtxInflight != 0u) {
    return CtxEng;
  }
  for (E = 0u; E < 2u; E++) {
    if (Usable[E] == 0u) {
      continue;
    }
    if (Best == RKG_VID_MC_PICK_NONE || Depth[E] < Depth[Best]) {
      Best = E;
    }
  }
  return Best;
}

// ---- 分派的诊断档：这一次为什么没选第二引擎 ----------------------------------------------------------------
// 板上的两核判据只有四个计数（Rg0Start、Rg1Start、Rg1Node、RgMcPairStart；VIDEO_STATE 的核 1 段），
//   从"Rg1Start 没长"分不清三种情形：驱动没把第二引擎放进可用集合、两个引擎都空闲（没有可分的排队作业）、
//   第二引擎的队列更深。RkgVidMcPickWhy 把一次分派的入参与结果折成一档，提交路径按节点限次写进内核日志，
//   板上的切片与主机单测按同一档核对（vid_mcore.c 的 vidMcDispatchLog、board-checks.psd1 的 info.dispatch）。
//   档与 RkgVidMcPick 的返回值一一对应：选中 1 = 两核在分派；选中 0 时按入参分成绑定、不可用与两种
//   "深度不占优"。
#define RKG_VID_MC_WHY_PICKED1    0u   // 这一次选了第二引擎（两核在分派）
#define RKG_VID_MC_WHY_INFLIGHT   1u   // 上下文有在途作业：按绑定进它绑定的那个引擎（这里是主引擎）
#define RKG_VID_MC_WHY_UNUSABLE   2u   // 第二引擎不可用（不在运行、没有被运行时电源关着、标为失效或等复位）
#define RKG_VID_MC_WHY_TIE        3u   // 两个引擎都可用、深度相等：按规则取主引擎（没有排队作业可分）
#define RKG_VID_MC_WHY_BUSIER     4u   // 第二引擎队列更深：按规则取主引擎（正常分流）
#define RKG_VID_MC_WHY_NONE       5u   // 没有可用的引擎（提交按"引擎不可用"的现有路径处理）
#define RKG_VID_MC_WHY_TOTAL      6u

// Chosen 是 RkgVidMcPick 的返回值，其余入参与它相同。选中主引擎时按入参分档：绑定 > 不可用 > 深度相等 >
//   第二引擎更深（次序与 RkgVidMcPick 的判定次序一致，因此四种情形互斥且合起来覆盖全部"选中主引擎"）
static __inline uint32_t
RkgVidMcPickWhy (uint32_t CtxInflight, uint32_t Chosen, const uint32_t Depth[2], const uint32_t Usable[2])
{
  if (Chosen == RKG_VID_MC_PICK_NONE) {
    return RKG_VID_MC_WHY_NONE;
  }
  if (Chosen == 1u) {
    return RKG_VID_MC_WHY_PICKED1;
  }
  if (CtxInflight != 0u) {
    return RKG_VID_MC_WHY_INFLIGHT;
  }
  if (Usable[1] == 0u) {
    return RKG_VID_MC_WHY_UNUSABLE;
  }
  return (Depth[1] == Depth[0]) ? RKG_VID_MC_WHY_TIE : RKG_VID_MC_WHY_BUSIER;
}

// 档 → 日志里的写法（vidMcDispatchLog 与主机单测共用；越界回 "?"）
static __inline const char *
RkgVidMcPickWhyText (uint32_t Why)
{
  switch (Why) {
  case RKG_VID_MC_WHY_PICKED1:  return "second engine picked";
  case RKG_VID_MC_WHY_INFLIGHT: return "context in flight, bound to the master";
  case RKG_VID_MC_WHY_UNUSABLE: return "second engine not usable";
  case RKG_VID_MC_WHY_TIE:      return "both idle, depth equal (master by rule)";
  case RKG_VID_MC_WHY_BUSIER:   return "second engine queue deeper (master by rule)";
  case RKG_VID_MC_WHY_NONE:     return "no usable engine";
  default:                      return "?";
  }
}

// ---- 上报表的项：结果只分"有没有、是哪一种" --------------------------------------------------------------------------
// 上报的具体动作（完成、故障、超时各报什么中断、报什么栅栏号）留给调用者照起点写（vdec.c 的 vidJobFinish 一类
//   上报入口），本头只记"已有结果"与结果的种类。NONE 是登记之后、判定之前的取值；判定把 NONE 换成四种结果
//   之一，换过不回 NONE。FAIL 是判定为失败（含拒绝与启动失败），FAULT 是页错误等故障且作业按现行做法等复位
//   ——两者的差别只在上报动作，对上报表都是"已有结果"。
#define RKG_VID_MC_ST_NONE       0u
#define RKG_VID_MC_ST_DONE       1u
#define RKG_VID_MC_ST_FAIL       2u
#define RKG_VID_MC_ST_TIMEOUT    3u
#define RKG_VID_MC_ST_FAULT      4u

// 1 = 该项已有结果，可计入可上报前缀
static __inline uint32_t
RkgVidMcStFinal (uint32_t State)
{
  return (State != RKG_VID_MC_ST_NONE) ? 1u : 0u;
}

// ---- 上报表的数组模型（主机单测用） ------------------------------------------------------------------------------------
// 按提交次序的环形数组：登记在表尾追加，取前缀与移出都只动表头下标，项不搬动。内核里的实际存储是节点上报
//   链表上的作业对象（提交路径定，队列不限深度）；本模型只在主机单测里驱动分派与上报的场景，容量 64 是单测
//   的输入规模，不是内核的限制——Reg 满（返回 0）在单测里按断言对待，不应出现。
typedef struct _RKG_VID_MC_ENT {
  uint32_t FenceId;    // 提交栅栏号（登记时的原样值；同一节点的栅栏号不重复，标结果按它找项）
  uint32_t Ctx;        // 上下文的序号（模型里的代号；内核里作业对象自带上下文，不经过本字段）
  uint32_t Eng;        // 节点内引擎序（0 = 主引擎，1 = 第二引擎；登记时分派函数的返回值）
  uint32_t State;      // RKG_VID_MC_ST_*（NONE = 还没有结果）
} RKG_VID_MC_ENT;

#define RKG_VID_MC_ORDER_CAP     64u

typedef struct _RKG_VID_MC_ORDER {
  uint32_t        Head;    // 表头在 Ent 里的下标（移出只前进）
  uint32_t        Count;   // 在表项数（登记加一、上报移出减一；即节点未上报的在途作业数）
  RKG_VID_MC_ENT  Ent[RKG_VID_MC_ORDER_CAP];
} RKG_VID_MC_ORDER;

static __inline void
RkgVidMcOrderInit (RKG_VID_MC_ORDER *O)
{
  O->Head = 0u;
  O->Count = 0u;
}

// 登记（作业受理时）：追加在表尾，State 置 NONE。返回 1 = 已登记；0 = 模型满（单测的断言条件，内核没有这一档）
static __inline uint32_t
RkgVidMcOrderReg (RKG_VID_MC_ORDER *O, uint32_t FenceId, uint32_t Ctx, uint32_t Eng)
{
  RKG_VID_MC_ENT *E;

  if (O->Count >= RKG_VID_MC_ORDER_CAP) {
    return 0u;
  }
  E = &O->Ent[(O->Head + O->Count) % RKG_VID_MC_ORDER_CAP];
  E->FenceId = FenceId;
  E->Ctx = Ctx;
  E->Eng = Eng;
  E->State = RKG_VID_MC_ST_NONE;
  O->Count++;
  return 1u;
}

// 读第 I 项（0 = 表头；调用者按 Take 的个数逐项上报时用）。I 越界时 *E 填 0 并返回 0
static __inline uint32_t
RkgVidMcOrderAt (const RKG_VID_MC_ORDER *O, uint32_t I, RKG_VID_MC_ENT *E)
{
  if (I >= O->Count) {
    E->FenceId = 0u;
    E->Ctx = 0u;
    E->Eng = 0u;
    E->State = RKG_VID_MC_ST_NONE;
    return 0u;
  }
  *E = O->Ent[(O->Head + I) % RKG_VID_MC_ORDER_CAP];
  return 1u;
}

// 标结果（完成、失败、超时、故障判定之后）：按栅栏号找到项换状态。返回 1 = 找到；0 = 没有这个栅栏号（该项
//   已移出，或传入的不是本节点的栅栏号：都是调用路径的错，单测按断言对待）
static __inline uint32_t
RkgVidMcOrderMark (RKG_VID_MC_ORDER *O, uint32_t FenceId, uint32_t State)
{
  uint32_t I;

  for (I = 0u; I < O->Count; I++) {
    RKG_VID_MC_ENT *E = &O->Ent[(O->Head + I) % RKG_VID_MC_ORDER_CAP];

    if (E->FenceId == FenceId) {
      E->State = State;
      return 1u;
    }
  }
  return 0u;
}

// 可上报前缀：从表头起连续的、已有结果的项数。调用者逐项上报（At 取 0、1、…），随后逐项移出（Pop）。
//   遇到没有结果的项即停：它可能是正在另一引擎上执行的作业（先于它提交的作业还没有结果），也可能是等复位的
//   故障作业（故障上报推迟到它成为表头——先报它的故障栅栏号会让系统以为更小的栅栏号也已结束）。
static __inline uint32_t
RkgVidMcOrderTake (const RKG_VID_MC_ORDER *O)
{
  uint32_t I;

  for (I = 0u; I < O->Count; I++) {
    if (O->Ent[(O->Head + I) % RKG_VID_MC_ORDER_CAP].State == RKG_VID_MC_ST_NONE) {
      break;
    }
  }
  return I;
}

// 移出表头（上报之后）。返回 1 = 已移出；0 = 表空
static __inline uint32_t
RkgVidMcOrderPop (RKG_VID_MC_ORDER *O)
{
  if (O->Count == 0u) {
    return 0u;
  }
  O->Head = (O->Head + 1u) % RKG_VID_MC_ORDER_CAP;
  O->Count--;
  return 1u;
}

// 表里已有结果、还没有上报的项数（一轮取前缀并移出之后统计，计数 OrderHeldMax 的口径用）
static __inline uint32_t
RkgVidMcOrderHeldNow (const RKG_VID_MC_ORDER *O)
{
  uint32_t I;
  uint32_t N = 0u;

  for (I = 0u; I < O->Count; I++) {
    if (O->Ent[(O->Head + I) % RKG_VID_MC_ORDER_CAP].State != RKG_VID_MC_ST_NONE) {
      N++;
    }
  }
  return N;
}

// ---- 节点的计数（诊断用；诊断出参的第二引擎节点的四个字段从这里取）----------------------------------------------------
// 各项的口径：
//   NodeInflightMax  在表项数的最大值（每次登记之后统计）：节点未上报的在途作业数最多到过多少。
//   PairStart        "另一引擎正在执行时启动"的次数：一个引擎开始执行队首作业时另一引擎有作业正在执行
//                    （两核在跑的证明；单引擎节点恒为 0）。
//   OrderHeld        暂存次数：完成判定落在不是表头的项上的次数——它的结果要暂存到表头的作业上报为止。
//   OrderHeldMax     暂存数的最大值：每轮取前缀并移出之后，表里已有结果、还没上报的项数最多到过多少。
typedef struct _RKG_VID_MC_CNT {
  uint32_t NodeInflightMax;
  uint32_t PairStart;
  uint32_t OrderHeld;
  uint32_t OrderHeldMax;
} RKG_VID_MC_CNT;

static __inline void
RkgVidMcCntInit (RKG_VID_MC_CNT *C)
{
  C->NodeInflightMax = 0u;
  C->PairStart = 0u;
  C->OrderHeld = 0u;
  C->OrderHeldMax = 0u;
}

// 登记（作业受理）之后统计在表项数：Inflight 传登记之后的 Count
static __inline void
RkgVidMcCntReg (RKG_VID_MC_CNT *C, uint32_t Inflight)
{
  C->NodeInflightMax = (Inflight > C->NodeInflightMax) ? Inflight : C->NodeInflightMax;
}

// 启动（引擎的队首作业开始执行）之后统计：OtherRunning 非 0 表示另一引擎此刻有作业正在执行
static __inline void
RkgVidMcCntStart (RKG_VID_MC_CNT *C, uint32_t OtherRunning)
{
  if (OtherRunning != 0u) {
    C->PairStart++;
  }
}

// 完成判定之后统计：AtHead 为 0 表示这个作业不是表头，结果要暂存；为 1 表示它就是表头，本轮即可上报
static __inline void
RkgVidMcCntFinish (RKG_VID_MC_CNT *C, uint32_t AtHead)
{
  if (AtHead == 0u) {
    C->OrderHeld++;
  }
}

// 一轮上报（取前缀、逐项移出）之后统计：WaitingFinal 传 RkgVidMcOrderHeldNow 的结果
static __inline void
RkgVidMcCntReported (RKG_VID_MC_CNT *C, uint32_t WaitingFinal)
{
  C->OrderHeldMax = (WaitingFinal > C->OrderHeldMax) ? WaitingFinal : C->OrderHeldMax;
}

// ---- 节点的引擎集合 → 节点内引擎序（提交与完成路径换算引擎号用；本节其余判定内核与主机单测同一份） ----------------
// Set 是节点表的引擎集合（bit = 引擎号，video_calc.h 的 RkgVidNodeEngines），Master 是主引擎的引擎号（节点表项的
//   EngIx）。返回集合里的引擎数：1 = 单引擎节点（集合只有主引擎一位，走起点的直接上报路径），2 = 两引擎节点。
//   Second 非 NULL 时填第二引擎的引擎号；单引擎节点填 RKG_VID_MC_PICK_NONE。主引擎不在集合里（表还没建立或空项
//   的防御路径）同样按单引擎处理。一个节点至多两个引擎（主引擎加一个第二引擎）：集合里出现第三位时只认引擎号
//   最小的那一位，其余忽略
static __inline uint32_t
RkgVidMcSetPair (uint32_t Set, uint32_t Master, uint32_t *Second)
{
  uint32_t E;
  uint32_t S = RKG_VID_MC_PICK_NONE;

  if (Second != NULL) {
    *Second = RKG_VID_MC_PICK_NONE;
  }
  if ((Set & (1u << Master)) == 0u) {
    return 1u;
  }
  for (E = 0u; E < 32u; E++) {
    if (E == Master || (Set & (1u << E)) == 0u) {
      continue;
    }
    S = E;
    break;
  }
  if (Second != NULL && S != RKG_VID_MC_PICK_NONE) {
    *Second = S;
  }
  return (S != RKG_VID_MC_PICK_NONE) ? 2u : 1u;
}

// 分派的 Usable 入参的口径：引擎能接作业、没有标为失效、不在复位。"能接作业"是三项之一成立：单元在运行
//   （Running）；单元由运行时电源关着（RtpmOff）；节点的下电或上电正在进行、推队列暂停（RtpmHold）。后两项成立时
//   作业入队、不启动，节点回到 F0 时同一节点的引擎一起上电，作业从队首起启动（与提交入口的受理判定
//   RkgVidRtpmAccept 的三个受理档对应）。三项都不成立（没有上电、上电失败、开关关着）时不可用。
//   理由：运行时电源按节点切换，节点在 F1 或上电链进行中时引擎不在运行，只看"在运行"会把这期间到达的每个上下文
//   都分到主引擎，之后按在途数绑定在那里，第二引擎整轮收不到作业。厂商内核同样不按电源状态选核：空闲位在核登记
//   时置起 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:1141-1144]，选核只看空闲
//   位，运行任务之前把同一队列的全部核一起上电 [参考:
//   ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1690-1722,2101-2136,2201-2220]。
//   五项由调用者按引擎各自的字段取（运行与失效在单元状态里，RtpmOff、RtpmHold 与复位待处理 VidResetAsk 在引擎里）
static __inline uint32_t
RkgVidMcUsable (uint32_t Running, uint32_t RtpmOff, uint32_t RtpmHold, uint32_t Broken, uint32_t ResetAsk)
{
  return ((Running != 0u || RtpmOff != 0u || RtpmHold != 0u) && Broken == 0u && ResetAsk == 0u) ? 1u : 0u;
}

// ---- 上下文的绑定与在途数 ------------------------------------------------------------------------------------------
// 内核的存放位置是节点的上报表结构（video.h 的 RKG_VID_MC_NODE.Ctx），只在节点上报表锁内改；主机单测用同一组
//   判定驱动分派场景。绑定表是分派判据的快存：键是视频上下文对象指针，值是在途数与绑定的节点内引擎序。表满时
//   提交回退到按上报表链表找绑定（RkgVidMcOrderBound；内核的链表项自带上下文指针，同一判定），正确性不依赖本表
//   ——链表项在登记进上报表之前可能被并发的同上下文提交抢先后， bindings 已经记下了先来者的选择
#define RKG_VID_MC_CTX_CAP      8u
#define RKG_VID_MC_CTX_NOSLOT   0xFFFFFFFFu            // RkgVidMcCtxBind 内部的"没有空槽"下标（不是槽号）

typedef struct _RKG_VID_MC_CTX_ENT {
  const void *Ctx;   // 键（视频上下文对象指针）；NULL = 空槽
  uint32_t    Count; // 在途数（0 = 空槽）
  uint32_t    Eng;   // 绑定的节点内引擎序
} RKG_VID_MC_CTX_ENT;

typedef struct _RKG_VID_MC_CTX_TBL {
  RKG_VID_MC_CTX_ENT Ent[RKG_VID_MC_CTX_CAP];
} RKG_VID_MC_CTX_TBL;

// 查绑定：返回 1 = 本上下文有在途作业且绑定在 *Eng；0 = 没有在途作业（或表里没有它的槽）
static __inline uint32_t
RkgVidMcCtxBound (const RKG_VID_MC_CTX_TBL *T, const void *Ctx, uint32_t *Eng)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_MC_CTX_CAP; I++) {
    if (T->Ent[I].Count != 0u && T->Ent[I].Ctx == Ctx) {
      if (Eng != NULL) {
        *Eng = T->Ent[I].Eng;
      }
      return 1u;
    }
  }
  return 0u;
}

// 绑定（与登记同一段上报表锁内调用）：已有槽则在途数加一（引擎序不变）；没有槽则占一个空槽记 Eng。
//   返回 1 = 已绑定；0 = 表满（没有登记；此后按上报表链表找绑定）
static __inline uint32_t
RkgVidMcCtxBind (RKG_VID_MC_CTX_TBL *T, const void *Ctx, uint32_t Eng)
{
  uint32_t I;
  uint32_t Free = RKG_VID_MC_CTX_NOSLOT;

  for (I = 0u; I < RKG_VID_MC_CTX_CAP; I++) {
    if (T->Ent[I].Count != 0u && T->Ent[I].Ctx == Ctx) {
      T->Ent[I].Count++;
      return 1u;
    }
    if (T->Ent[I].Count == 0u && Free == RKG_VID_MC_CTX_NOSLOT) {
      Free = I;
    }
  }
  if (Free == RKG_VID_MC_CTX_NOSLOT) {
    return 0u;
  }
  T->Ent[Free].Ctx = Ctx;
  T->Ent[Free].Count = 1u;
  T->Ent[Free].Eng = Eng;
  return 1u;
}

// 解绑（上报移出或被清掉时）：在途数减一，归零清槽。没有这一上下文的槽时什么都不做（表满时的提交没有登记）
static __inline void
RkgVidMcCtxRelease (RKG_VID_MC_CTX_TBL *T, const void *Ctx)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_MC_CTX_CAP; I++) {
    if (T->Ent[I].Count != 0u && T->Ent[I].Ctx == Ctx) {
      T->Ent[I].Count--;
      if (T->Ent[I].Count == 0u) {
        T->Ent[I].Ctx = NULL;
        T->Ent[I].Eng = 0u;
      }
      return;
    }
  }
}

// 绑定表满时的回退判定（模型版）：按提交次序找本上下文的第一个项，返回 1 = 找到（*Eng 是它的节点内引擎序）。
//   内核的链表项是作业对象（自带上下文指针与引擎序），走表头向后的同一判定
static __inline uint32_t
RkgVidMcOrderBound (const RKG_VID_MC_ORDER *O, uint32_t Ctx, uint32_t *Eng)
{
  uint32_t I;

  for (I = 0u; I < O->Count; I++) {
    const RKG_VID_MC_ENT *E = &O->Ent[(O->Head + I) % RKG_VID_MC_ORDER_CAP];

    if (E->Ctx == Ctx) {
      if (Eng != NULL) {
        *Eng = E->Eng;
      }
      return 1u;
    }
  }
  return 0u;
}

// ---- 抢占按节点应答（内核的节点上报表结构里有同名的字段；判定同一份） ------------------------------------------------
// 抢占请求记在节点上（不是引擎上）：节点的全部引擎都没有在执行的作业时（作业结束或复位之后）应答一次，最后一个
//   空闲的引擎应答——只有一个引擎空闲时应答，系统会认为节点已停而另一引擎还在写内存；两个队列都空时收到请求
//   立即应答。应答上报 DMA_PREEMPTED，载荷的"最后完成值"是该节点的上报器当时的值（内核里在 ReportLock 内取）
typedef struct _RKG_VID_MC_PREEMPT {
  uint32_t Ask;      // 1 = 有请求等应答
  uint32_t Fence;    // 请求的抢占栅栏号（Ask 为 1 时有效）
  uint32_t Busy[2];  // 各引擎 1 = 有作业正在执行（"在执行"不看队列里等待的作业，与单引擎的现行口径相同）
  uint32_t Last;     // 节点已上报的最后完成值（内核里是主引擎的 VidLastFence，ReportLock 下写）
} RKG_VID_MC_PREEMPT;

// 收到请求：QueuedEmpty 为 1（两个队列都空且没有在执行的作业）时立即应答——返回 1，*LastCompleted 填节点当前的
//   最后完成值；否则记在节点上等作业结束（返回 0）
static __inline uint32_t
RkgVidMcPreemptRequest (RKG_VID_MC_PREEMPT *P, uint32_t Fence, uint32_t QueuedEmpty, uint32_t *LastCompleted)
{
  if (QueuedEmpty != 0u) {
    if (LastCompleted != NULL) {
      *LastCompleted = P->Last;
    }
    return 1u;
  }
  P->Ask = 1u;
  P->Fence = Fence;
  return 0u;
}

// 一个作业结束（或清队列之后）：有等着的请求且两个引擎此刻都没有在执行的作业时应答——回请求的抢占栅栏号并清掉
//   请求；否则返回 0 不应答
static __inline uint32_t
RkgVidMcPreemptJobEnd (RKG_VID_MC_PREEMPT *P)
{
  uint32_t F;

  if (P->Ask == 0u || P->Busy[0] != 0u || P->Busy[1] != 0u) {
    return 0u;
  }
  F = P->Fence;
  P->Ask = 0u;
  P->Fence = 0u;
  return F;
}

// ---- 页错误上报的推迟判定（两引擎节点） --------------------------------------------------------------------------------
// 故障作业的完成在上报表里可能排在别的作业之后（先提交的作业正在另一引擎上执行、还没有结果）。故障栅栏号在它
//   之前还有未上报的提交时报不得：系统把页错误栅栏号当作该节点的完成值，先报它会使更早提交的作业的完成被单调性
//   检查丢掉（完成上报不大于最后上报值就不报）。判据：肇事栅栏号高于该节点已上报的最后完成值 → 推迟（返回 0），由
//   完成路径的按序上报补报；不高于 → 可以报（返回 1，肇事栅栏号低于最后完成值时上报器改报最后完成值，系统收到后
//   什么也不做）
static __inline uint32_t
RkgVidMcPfReady (uint32_t Fence, uint32_t Last)
{
  return ((int32_t)(Fence - Last) > 0) ? 0u : 1u;
}

// 推迟上报的取出判定（两引擎节点）：内核里"有没有现场"与"能不能取"在同一段临界区里判完，之后才拷出现场并清待上报位。
//   分开判时清 0 与判据之间有一段间隙：完成路径在这段间隙里读到 0 就不补报，现场一直留到下一次复位才报。三项入参是
//   待上报位的读数、是否两引擎节点（单引擎节点照现状不推迟）与 RkgVidMcPfReady 的两个入参
#define RKG_VID_PFT_NONE          0u    // 没有待上报的现场
#define RKG_VID_PFT_DEFER         1u    // 有现场，肇事栅栏号还高于节点最后上报值：留着等完成路径补报
#define RKG_VID_PFT_TAKE          2u    // 可以取出：拷出现场并清待上报位

static __inline uint32_t
RkgVidPfTakeVerdict (uint32_t Pending, uint32_t TwoEng, uint32_t Fence, uint32_t Last)
{
  if (Pending == 0u) {
    return RKG_VID_PFT_NONE;
  }
  if (TwoEng != 0u && RkgVidMcPfReady(Fence, Last) == 0u) {
    return RKG_VID_PFT_DEFER;
  }
  return RKG_VID_PFT_TAKE;
}

// ---- 抢占应答之后被撤回的提交（两引擎节点） ----------------------------------------------------------------------------
// 应答抢占（DMA_PREEMPTED，PreemptionFenceId = First）之后，系统把该节点上栅栏号不小于 First、还没有报出完成的
//   提交撤回，重新提交给新的、更大的栅栏号 [参考: docs\external\dxgkrnl\scheduling.md 的板上例：fence 4 被撤回、
//   重提交为 fence 5]。被撤回的提交不再是"系统已受理"：再报它的完成，系统一侧已没有这个栅栏号的待处理记录，蓝屏
//   0x119（子类型 1）。区间上界 Last 是应答时刻上报表里栅栏号不小于 First 的最大值——重提交的新栅栏号大于应答
//   时刻已受理的一切，必在区间之外，照常上报；没有这样的项时 Last 是 First 减一（空区间）。First 为
//   RKG_VID_MC_PREEMPT_NONE 时该节点还没有应答过抢占，一切照常
#define RKG_VID_MC_PREEMPT_NONE   0xFFFFFFFFu            // "还没有应答过抢占"（PreemptFirst 的空值）

// 1 = 该栅栏号已被应答的抢占撤回（不报完成，从上报表摘出后直接释放）；0 = 照常上报。First 为
//   RKG_VID_MC_PREEMPT_NONE 时恒 0；Last 小于 First（含 First 减一的空区间写法）时区间为空，恒 0
static __inline uint32_t
RkgVidMcPreemptFence (uint32_t Fence, uint32_t First, uint32_t Last)
{
  if (First == RKG_VID_MC_PREEMPT_NONE) {
    return 0u;
  }
  return (((int32_t)(Fence - First) >= 0) && ((int32_t)(Fence - Last) <= 0)) ? 1u : 0u;
}
