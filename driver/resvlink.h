// resvlink.h：预留区"已链接"位在 Level 2 / Level 3 页表更新时怎么变——静默释放的脱链、KMD level-1 接回与根表重建后的核对。
// 文档：KMD-MEM-PT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 jobtimeout.h：不引用 ntddk.h 与 render.h，内核（paging.c 的 RkgPgExecUpdate）与主机单测（test/hosttest_core.c
// 的 KMD-MEM-PT 组）编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。输入是调用方写表之前取的事实，这里只做判定：不读写页表、
// 不修改链接位。DXGK_PTE 是内核头里的类型，逐项看 Valid 的扫描留在 paging.c。
//
// 规则：
//  - Level 2 把预留区所在项写成无效、本进程有 KMD level-1：该项改写指向 KMD level-1，链接位全置。
//    原值已是 KMD level-1 指针且链接位全置，才是记录重放，不计数。原值相同而链接位不全，是 Level 3 脱链之后 VidMm
//    复用了同一张 level-2 表页（页里留着上次改写的指针），重建时照样全置并计数。
//  - Level 3 把该项写成无效，或没有 KMD level-1 时 Level 2 把它写成无效：脱链。链接位已全清时只记。
//  - Level 3 把该项写成有效而链接位不全：根表已重建，预留区仍没链上，队列组不会绑到固件槽位。这里改不了（不知道 level-2 表的内容），
//    只让调用方记一条日志。
//
// 脱链之后对该 VM 在 CSG 槽上的组怎么处理（RkgResvGroupDecide，group.c 的脱链处理、换出门与页错误杀组共用）：
//  - 脱链只说明 VidMm 撤掉了通向预留区的上级表，GPU 不一定访问那里。进程退出时 VidMm 先回收全部用户映射，之后才
//    DestroyContext，组这时仍在槽上，但已没有在途作业。
//  - CSG SUSPEND 不是只读操作：固件把 CS 现场写回该 VM，其中 tiler 堆上下文就在预留区里（每个堆 64 B，从预留区里
//    堆上下文池的起点排起）。开发板实测：脱链之后再挂起空闲组，MMU 报写访问的根级翻译错误，地址正是堆上下文
//    （0x211000、0x211080、0x2110c0），当时没有在途作业。TERMINATE 不写回，旧做法在同一位置终止组时没有页错误。
//  - 所以挂起只能在预留区仍可达时做：脱链处理排在写无效项之前（RkgResvUnlinkFirst），没有在途作业的组按普通挂起
//    离槽，不判出错；离槽后有新作业时，绑槽步骤要等预留区重新链接才绑。
//  - 有在途作业的组留在槽上，不抢先判出错：GPU 真访问到预留区时 MMU 报页错误，页错误路径再判 FATAL_FAULT。
//  - 预留区已不可达（链接位不全）时，调度器的换出（腾槽、轮转、腾 AS）不挑这个 VM 的组：组留在槽上，由
//    DestroyContext 的 TERMINATE 或重新链接之后的正常调度收尾。
//  - 断电前挂起全部在槽组时同样只看预留区可不可达：可达的仍然挂起；不可达的组不能留在槽上（随后要停 MCU、
//    整卡断电），改发 TERMINATE，CS 现场随之丢失，恢复后不再 RESUME 这个组。
//  - MMU 报了该 VM 的页错误：ACTIVE 的组一律判 FATAL_FAULT，与有没有脱链无关。
#pragma once

#include "rk3588gpu_wddm.h"

#define RKG_RL_PT_ENTRIES  512u   // 一张页表 4 KiB / 8 B，同 paging.c 的 RKG_PG_PT_ENTRIES

typedef enum _RKG_RESV_LINK_ACT {
  RKG_RL_NONE = 0,         // 与预留区链接无关
  RKG_RL_RELINK,           // Level 2 项写成无效：改写指向 KMD level-1，链接位全置，计 resv_relink_l2
  RKG_RL_RELINK_REUSED,    // 同上；原值已是 KMD level-1 指针而链接位不全（脱链后复用的 level-2 表页）：全置并计数
  RKG_RL_RELINK_REPLAY,    // 同上；原值已是 KMD level-1 指针且链接位全置（记录重放）：按原样再写，链接位不变，不计数
  RKG_RL_UNLINK,           // 脱链：清全部链接位，计 resv_unlink，调驱逐钩子
  RKG_RL_UNLINK_NOOP,      // 该脱链但链接位已全清（建表期全无效写入，或从未链接）：只记
  RKG_RL_ROOT_UNLINKED     // Level 3 项写成有效而链接位不全：只记
} RKG_RESV_LINK_ACT;

// 一条 UPDATE_PAGE_TABLE 记录执行前的事实。布尔量取 0 / 1。
typedef struct _RKG_RESV_LINK_IN {
  uint32_t Level;          // 记录的层级（叶 = 0）
  uint32_t Evict;          // 带 NotifyEviction：生成时已按驱逐通知清位，这里不再判
  uint32_t Covered;        // 记录范围盖住预留区首或尾字节在本级的项
  uint32_t Invalid;        // 盖住的项里有一项写成无效
  uint32_t HasLeaves;      // 128 张 KMD 叶表齐
  uint32_t HasKmdL1;       // 本进程有 KMD level-1 表
  uint32_t OldIsKmdL1;     // Level 2：写成无效的那一项写之前已是指向 KMD level-1 的表描述符
  uint32_t LinkedAll;      // 写之前链接位全置（= RkgProcessResvLinked）
  uint32_t LinkedAny;      // 写之前至少一个链接位置
} RKG_RESV_LINK_IN;

// 预留区首、尾字节在第 Level 级页表里的下标 [*First, *Last]。只对 Level 2、3 调用。
// 预留区跨本级的一项覆盖区时两者不同；下标按本级 9 位取模，与 VidMm 给的 StartIndex 同一口径。
static void
RkgResvLinkIdx (uint32_t Level, uint64_t ResvStart, uint64_t ResvSize, uint32_t *First, uint32_t *Last)
{
  uint32_t Sh = 12u + 9u * Level;

  *First = (uint32_t)((ResvStart >> Sh) & (RKG_RL_PT_ENTRIES - 1u));
  *Last = (uint32_t)(((ResvStart + ResvSize - 1u) >> Sh) & (RKG_RL_PT_ENTRIES - 1u));
}

// 一条 Level 2、3 的记录写的那张页表，是不是装着预留区上级项的那一张。返回 1 = 是。
// RkgResvLinkIdx 的下标按本级 9 位取模，丢掉了地址的高位：每 512 GiB 各有一张 level-2 表，它们的第 0 项下标相同，
// 只有覆盖预留区的那一张才装着通向预留区的项。不先核这一条，别的 level-2 表的第 0 项写成无效时会被当成预留区的
// 上级项接回，把 KMD level-1 表（内核专用的预留区）挂到用户可达的高地址上。
// 判法：一张第 Level 级页表覆盖 2^(12 + 9 × (Level + 1)) 字节，记录的 FirstPteVirtualAddress 与预留区起点右移这么多位
// 之后相同才是同一张。只取高位，FirstPteVirtualAddress 是该表的基址还是表内某一项的地址都得到同一结果。
// 根表（Level 3）只有一张，48 位地址右移 48 位恒为 0。预留区按起点判：256 MiB 的预留区不跨 512 GiB。
static uint32_t
RkgResvLinkSameTable (uint32_t Level, uint64_t FirstPteVa, uint64_t ResvStart)
{
  uint32_t Sh = 12u + 9u * (Level + 1u);

  if (Sh >= 64u) {
    return 1u;                       // 只对 Level 2、3 调用；更高的层级不存在，按一张表处理
  }
  return ((FirstPteVa >> Sh) == (ResvStart >> Sh)) ? 1u : 0u;
}

// Level 2 的三种接回都要把该项改写成 KMD level-1 指针，区别只在链接位与计数。
static uint32_t
RkgResvLinkIsRelink (RKG_RESV_LINK_ACT Act)
{
  return (Act == RKG_RL_RELINK || Act == RKG_RL_RELINK_REUSED || Act == RKG_RL_RELINK_REPLAY) ? 1u : 0u;
}

static RKG_RESV_LINK_ACT
RkgResvLinkDecide (const RKG_RESV_LINK_IN *In)
{
  if (In->Evict || !In->Covered || In->Level < 2u || In->Level > 3u) {
    return RKG_RL_NONE;
  }
  if (!In->Invalid) {
    // Level 2 项写成有效 = 指向 VidMm 自己的 level-1，链接位由该表初始化时的 Level 1 改写负责，这里不管
    return (In->Level == 3u && In->HasLeaves && !In->LinkedAll) ? RKG_RL_ROOT_UNLINKED : RKG_RL_NONE;
  }
  if (In->Level == 2u && In->HasKmdL1) {
    if (!In->OldIsKmdL1) {
      return RKG_RL_RELINK;
    }
    // 只凭原值判重放不够：脱链清过位之后，复用的表页里也留着同一个指针
    return In->LinkedAll ? RKG_RL_RELINK_REPLAY : RKG_RL_RELINK_REUSED;
  }
  return In->LinkedAny ? RKG_RL_UNLINK : RKG_RL_UNLINK_NOOP;
}

// 脱链的处理（清链接位、调驱逐钩子挂起槽上的空闲组）是否排在写表之前。返回 1 时调用方的顺序是：清链接位（绑槽步骤从此
// 不再绑该进程的组）→ 驱逐钩子（预留区仍可达，挂起时固件的写回落在映射里）→ 写无效项与 TLB 维护。其余判定没有写表前
// 的动作。
static __inline uint32_t
RkgResvUnlinkFirst (RKG_RESV_LINK_ACT Act)
{
  return (Act == RKG_RL_UNLINK) ? 1u : 0u;
}

// ---- 脱链与页错误时对在槽组的处理 ---------------------------------------------------------------------------------------

#define RKG_RG_CAUSE_UNLINK  0u   // 预留区脱链：VidMm 把通向预留区的上级表项写成无效
#define RKG_RG_CAUSE_FAULT   1u   // MMU 报了该 VM 的页错误
#define RKG_RG_CAUSE_SWAP    2u   // 调度器要把在槽组挂起离槽：空闲换出腾槽、时间片轮转、按 VM 换出腾 AS
#define RKG_RG_CAUSE_PWRSUSP 3u   // GPU 断电前挂起全部在槽组（group.c 的 RkgSchedSuspendAllLocked）
#define RKG_RG_CAUSE_PREEMPT 4u   // 中途抢占挂起有未完成作业的组
#define RKG_RG_CAUSE_OSSUSP  5u   // SuspendContext 挂起一个系统上下文

typedef enum _RKG_RESV_GROUP_ACT {
  RKG_RG_NONE = 0,         // 不处理：组不是 ACTIVE，或已被销毁、判死、判超时（由各自的路径收尾）
  RKG_RG_SUSPEND,          // 可以挂起离槽：脱链时没有在途作业，或换出时预留区可达；不判出错，之后等预留区链接再绑槽
  RKG_RG_KEEP_BUSY,        // 脱链、有在途作业：留在槽上；GPU 访问预留区时 MMU 报页错误，由页错误路径判出错
  RKG_RG_KEEP_OTHER,       // 脱链、没有在途作业，但这里不挂起：非 WDDM 组离槽后没有路径再绑回；已有挂起请求在等确认
  RKG_RG_FATAL,            // 页错误：判 FATAL_FAULT 并终止
  RKG_RG_KEEP_UNMAPPED     // 预留区已不可达：不发 SUSPEND（固件写回 tiler 堆上下文会页错误）。换出时组留在槽上；
                           // 断电前挂起全部在槽组时调用者改发 TERMINATE
} RKG_RESV_GROUP_ACT;

// 一个在 CSG 槽上、属于该 VM 的组的事实。布尔量取 0 / 1；调用方持 SchedLock 取值。
typedef struct _RKG_RESV_GROUP_IN {
  uint32_t Cause;          // RKG_RG_CAUSE_*
  uint32_t Active;         // 组状态是 ACTIVE
  uint32_t CanRun;         // 没有被销毁、判死或判超时（= group.c 的 RkgGroupCanRun）
  uint32_t Wddm;           // WDDM 普通上下文或硬件上下文的组：离槽后由绑槽步骤在预留区已链接时重新绑
  uint32_t InFlight;       // 在途作业数：已写进环、还没退役的作业
  uint32_t SuspendReq;     // 系统挂起（SuspendContext）或中途抢占已发 SUSPEND，还在等确认
  uint32_t Mapped;         // 预留区此刻在硬件页表里可达：脱链处理在写无效项之前调用时为 1；换出与断电前挂起取链接位是否全置
} RKG_RESV_GROUP_IN;

static __inline RKG_RESV_GROUP_ACT
RkgResvGroupDecide (const RKG_RESV_GROUP_IN *In)
{
  if (!In->Active) {
    return RKG_RG_NONE;
  }
  if (In->Cause == RKG_RG_CAUSE_FAULT) {
    return RKG_RG_FATAL;
  }
  if (!In->CanRun) {
    return RKG_RG_NONE;
  }
  if (In->Cause == RKG_RG_CAUSE_SWAP || In->Cause == RKG_RG_CAUSE_PWRSUSP ||
      In->Cause == RKG_RG_CAUSE_PREEMPT || In->Cause == RKG_RG_CAUSE_OSSUSP) {
    // 换出的其余条件（空闲、档位、时间片）由调度器自己判；断电前挂起不看在途作业（作业冻在挂起缓冲里，恢复后继续）。
    // 这里只管预留区可不可达
    return In->Mapped ? RKG_RG_SUSPEND : RKG_RG_KEEP_UNMAPPED;
  }
  if (In->InFlight != 0u) {
    return RKG_RG_KEEP_BUSY;
  }
  // 已在等确认的挂起不再重发：重发会让等确认的一方收到不属于它的 ack
  if (!In->Wddm || In->SuspendReq) {
    return RKG_RG_KEEP_OTHER;
  }
  return In->Mapped ? RKG_RG_SUSPEND : RKG_RG_KEEP_UNMAPPED;
}

// 系统挂起因预留区不可达而推迟时，调度线程本轮的动作。布尔量取 0 / 1。
typedef enum _RKG_RESV_OS_DEFER_ACT {
  RKG_RESV_OSDEFER_INACTIVE = 0, // 组已离开 ACTIVE：按其它路径的挂起结果完成，不再发请求
  RKG_RESV_OSDEFER_RESUMED,      // 系统已恢复上下文：报告挂起完成，组留在槽上运行
  RKG_RESV_OSDEFER_SEND,         // 预留区已可达：从本轮开始发 SUSPEND 并计算 ack 超时
  RKG_RESV_OSDEFER_WAIT          // 预留区仍不可达：继续等待，不启动 ack 超时
} RKG_RESV_OS_DEFER_ACT;

// 判定顺序保证终止、销毁与复位优先于恢复，恢复优先于重新链接。
static __inline RKG_RESV_OS_DEFER_ACT
RkgResvOsSuspendDeferPlan (uint32_t Active, uint32_t Mapped, uint32_t Resumed)
{
  if (!Active) {
    return RKG_RESV_OSDEFER_INACTIVE;
  }
  if (Resumed) {
    return RKG_RESV_OSDEFER_RESUMED;
  }
  return Mapped ? RKG_RESV_OSDEFER_SEND : RKG_RESV_OSDEFER_WAIT;
}
