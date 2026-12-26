// video_seq_calc.h：视频单元的步骤表执行器——执行器寄存器组（Space）的前三个取值、子步的操作码与结构、轮询上限与
//   命令重发次数、记录号、回调结构与写前通知的判定、说明编号、失败步、"步骤表 → 序列名"表、序列的结果，以及
//   按表逐步执行的 RkgVidSeqRun。纯代码：寄存器经 RKG_VID_SEQ_CB 的回调访问，主机单测用模拟寄存器运行同一份代码。
//   video_calc.h（vdec0 的上电、下电与复位表）、rk_iommu_v2.h（瑞芯微 IOMMU 第 2 版的表）、video_vsi_calc.h（VSI 的
//   四张步骤表）与各单元的 *_calc.h 都在它之上写表；本头只依赖定宽整数与 NULL，不包含 video_calc.h。
//   执行器的规则见 docs\video\platform\power-clock\design.md 的"上电""下电"与"失败与回退"。
// 文档：VID-PLAT-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <stddef.h>

// ---- 定宽整数：与 rk3588gpu_wddm.h 同款（用户态用 <stdint.h>；内核态 km/crt 里没有 stdint.h，用编译器内建类型） --------
// 本头不包含 rk3588gpu.h、ntddk.h、d3dkmddi.h：主机自测与内核都能直接包含。
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(RKGPU_HAVE_STDINT_TYPES)
#    define RKGPU_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// ---- 执行器的寄存器组 -----------------------------------------------------------------------------------------------
// 步骤（RKG_VID_SEQ_STEP 的 Space）与读数判定按寄存器组给偏移。前三个取值在这里；其余单元的窗口接着编号，
//   定义在各单元自己的头里（如 video_vsi_calc.h 的 RKG_VID_SP_VSI）。
#define RKG_VID_SP_PMU           0u      // 偏移是 PMU 内的偏移
#define RKG_VID_SP_CRU           1u      // 偏移是 CRU 内的偏移
#define RKG_VID_SP_VDEC0         2u      // 偏移是 vdec0 窗口内的偏移（执行器的 vdec0 窗口步骤与模式 1 的读数判定都用这一组，video_calc.h 的 RkgVidProbeReadsOk）

// ---- 步骤表的执行器：操作码、轮询上限、记录号、子步与回调 -----------------------------------------------
// 执行器与 video_calc.h 的上电、下电表按 docs\video\platform\power-clock\design.md 的"选源与分频""上电""下电""失败与回退"四张表逐值生成，
//   是纯代码：经 RKG_VID_SEQ_CB 的四个回调（读、写、延时 1 µs、写前通知）访问寄存器，主机单测用模拟寄存器运行
//   同一份代码。每笔写都是整字直写（CRU 的高 16 位是写使能，PMU 的写值自带写使能位），不读改写，不写表外的位。
// 上电入口 RkgVidUnitPowerOn、下电入口 RkgVidUnitPowerOff 在 video_hw.c：做两项判定、提供 MMIO 回调、写前落盘并维护
//   "失效"状态，本文件不管设备。
#define RKG_VID_SEQ_WRITE        0u      // 写一笔；Mask 非 0 时读回核对
#define RKG_VID_SEQ_POLL         1u      // 轮询：每 1 µs 读一次，(读数 & Mask) == Val 通过
#define RKG_VID_SEQ_DELAY        2u      // 延时（Val = 微秒数）
#define RKG_VID_SEQ_REC          3u      // 读一位记下来（RecId = IfRec0），供 IfRec0 条件步判断
#define RKG_VID_SEQ_WROR         4u      // 读改写：写 (读到的值 | Val)；Mask 非 0 时读回核对
#define RKG_VID_SEQ_CMDWAIT      5u      // 写命令 Val 到 Off，等 (读 RdOff & Mask) == Expect；超时之后重发命令
#define RKG_VID_SEQ_RECZ         6u      // 读一位记下来：掩码内的位全为 0 时记 1，否则记 0
#define RKG_VID_SEQ_RDNEQ        7u      // 读一笔，读数等于 Val 时失败（确认读写通路：读出全 1 表示单元不可访问）
#define RKG_VID_SEQ_POLL_LONG    8u      // 长轮询：每 100 µs 读一次，(读数 & Mask) == Val 通过，最多读 RKG_VID_SEQ_POLLS_LONG 次
#define RKG_VID_SEQ_RECNE        9u      // 读一笔记下来：(读数 & Mask) != Expect 时记 1，否则记 0（一个记录核几位的组合）
#define RKG_VID_SEQ_NOTE         10u     // 读一笔：(读数 & Mask) == Expect 时经回调的 Note 写一行说明（Val 是说明的
                                         //   编号，见 RKG_VID_SEQ_NOTE_*）；不记录、不写寄存器、不会失败

// 轮询点每 1 µs 读一次，超时取 10 ms（与 Linux 相同）：最多读 10000 次
#define RKG_VID_SEQ_POLLS        10000u

// 长轮询（RKG_VID_SEQ_POLL_LONG）：两次读之间延时 100 µs，最多读 1000 次，合计约 100 ms。用于瑞芯微 IOMMU 的强制复位
//   （等各组 DTE_ADDR 归 0），厂商与主线的上限都是 RK_MMU_FORCE_RESET_TIMEOUT_US = 100000 µs。上限按读的次数计、
//   不读系统时间：执行器是纯代码，主机单测按次数核对。硬件的延时回调在 PASSIVE 级用 KeDelayExecutionThread，每次
//   至少等到下一个时钟节拍，等不到时整条长轮询会拉长到秒级（只在失败时发生）；更高的级上拆成每次不超过 50 µs 的忙等，
//   因此只许用在 PASSIVE 级的路径上（video_hw.c 的 vidSeqDelayUs）
#define RKG_VID_SEQ_POLLS_LONG   1000u
#define RKG_VID_SEQ_POLL_LONG_US 100u

// 命令没有生效时重发同一条命令的次数上限（RKG_VID_SEQ_CMDWAIT 用）：每次重发之后重新按 10 ms 超时轮询。
// 瑞芯微 IOMMU 的命令轮询点都取这个上限，见 docs\video\iommu\rk-iommu\design.md 的"超时与命令重发"
#define RKG_VID_SEQ_RETRY        3u

// 记录号。记录的是 0x1F8 的内存状态位原值：0 = 内存仍上电（要做内存复位），1 = 已断电（跳过）
#define RKG_VID_REC_VDPU         1u      // 上电第 4 步记录：0x1F8 bit18
#define RKG_VID_REC_RKVDEC0      2u      // 上电第 10 步记录：0x1F8 bit16
#define RKG_VID_REC_COUNT        2u

// 执行器的一个子步。No 是 design.md 步骤表里的步号（同一设计步的多个子步同号），失败时按它回报；
//   IfRec0 非 0 时仅当对应记录为 0 才执行（上电的内存复位子步整组挂第 4、10 步的记录上，IOMMU 的第 2、3、9 步
//   挂进入一组时的两个记录上）
typedef struct _RKG_VID_SEQ_STEP {
  uint8_t  No;        // design.md 步骤表的步号
  uint8_t  Op;        // RKG_VID_SEQ_*：写、读改写、轮询、等命令、延时、记录、读并比较、说明
  uint8_t  Space;     // RKG_VID_SP_PMU / RKG_VID_SP_CRU / RKG_VID_SP_VDEC0
  uint8_t  IfRec0;    // REC、RECZ、RECNE：记录号；其余：仅当该记录为 0 才执行（0 = 无条件）
  uint32_t Off;       // PMU、CRU 或 vdec0 窗口内的寄存器偏移；CMDWAIT 是写命令的偏移
  uint32_t Val;       // WRITE、WROR：整字写值 / 要置 1 的位；POLL：掩码下的目标位值；DELAY：微秒数；CMDWAIT：命令码；
                      //   RDNEQ：禁止的读数；NOTE：说明编号（RKG_VID_SEQ_NOTE_*）
  uint32_t Mask;      // WRITE、WROR：读回核对掩码（0 = 不核对）；POLL、REC、RECZ、RECNE、NOTE、CMDWAIT：判定掩码
  uint32_t Expect;    // WRITE、WROR：读回的期望值（掩码内）；CMDWAIT：轮询的期望值（掩码内）；RDNEQ：禁止的读数；
                      //   RECNE：掩码内不等于它时记 1；NOTE：掩码内等于它时写说明
  uint32_t RdOff;     // CMDWAIT：轮询读的寄存器偏移（Off 是写命令的偏移）；其余操作不用，写 0
} RKG_VID_SEQ_STEP;

// 执行器的回调。BeforeWr 只在步骤的寄存器组在 BeforeMask 里时调用：默认只有 PMU 与 vdec0 窗口（两处的
//   "写日志与落盘"：上电与下电见 power-clock/design.md，打开与关闭分页见 rk-iommu/design.md），驱动在这里写一行
//   日志并落盘。VDPU121 的表用 RkgVidSeqCbCru（BeforeMask 多一位 CRU）：它的门控与复位位也在每笔写之前写一行 D，
//   其它单元的表仍只对 PMU 与 vdec0 写。
//   Note 只由 RKG_VID_SEQ_NOTE 步调用：Step 是这一步（步号、寄存器组、偏移与说明编号 Val），Val 是读数；驱动写一行 D
//   说明为什么跳过了后面的命令。放在最后一项：不写它的初始化（主机单测的几份）为 NULL，执行器只读不调
#define RKG_VID_SEQ_BEFORE_MASK ((1u << RKG_VID_SP_PMU) | (1u << RKG_VID_SP_VDEC0))
#define RKG_VID_SEQ_BEFORE_CRU  (RKG_VID_SEQ_BEFORE_MASK | (1u << RKG_VID_SP_CRU))
typedef struct _RKG_VID_SEQ_CB {
  uint32_t (*Rd)     (void *Ctx, uint32_t Space, uint32_t Off);
  void     (*Wr)     (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val);
  void     (*DelayUs)(void *Ctx, uint32_t Us);
  void     (*BeforeWr)(void *Ctx, const RKG_VID_SEQ_STEP *Step);
  uint32_t   BeforeMask;   // 哪些寄存器组的写之前调 BeforeWr（RKG_VID_SEQ_BEFORE_*）
  void     (*Note)   (void *Ctx, const RKG_VID_SEQ_STEP *Step, uint32_t Val);
} RKG_VID_SEQ_CB;

// RKG_VID_SEQ_NOTE 步的说明编号（步的 Val）与说明文字。文字进驱动的 D 行，用英文（日志经 ssh 传回）
#define RKG_VID_SEQ_NOTE_MMU_CLOSED  1u   // IOMMU 一组的分页没开：关闭分页不发停顿与关闭两条命令，这一组视为已关闭

static __inline const char *
RkgVidSeqNoteText (uint32_t Code)
{
  switch (Code) {
  case RKG_VID_SEQ_NOTE_MMU_CLOSED:
    return "paging is not enabled; the stall and paging-off commands are skipped and the group counts as closed";
  default:
    return "?";
  }
}

// 这一组窗口的写是否已由执行器的写前通知写过一行：PMU 与 vdec0 窗口的写由 RkgVidSeqCb 的 BeforeWr 写（VDPU121 的
//   CRU 写由 RkgVidSeqCbCru 的 BeforeWr 写），vidSeqWr 对这两组不再重复；其余窗口（AV1 的 VSI、编码核与它的 IOMMU 组
//   窗口、vdec1 与 VDPU121 的窗口）的 D 行由 vidSeqWr 自己写
static __inline uint32_t
RkgVidSeqLogBefore (uint32_t Space)
{
  return (Space == RKG_VID_SP_PMU || Space == RKG_VID_SP_VDEC0) ? 1u : 0u;
}

// 失败时停在哪一步：步号、寄存器、掩码下的期望值与最后读数（Polls 为轮询点的已读次数）
typedef struct _RKG_VID_SEQ_FAIL {
  uint32_t Step;      // design.md 步骤表的步号
  uint32_t Space;     // RKG_VID_SP_PMU / RKG_VID_SP_CRU / RKG_VID_SP_VDEC0
  uint32_t Off;
  uint32_t Expect;
  uint32_t Last;      // 最后读数（原样）
  uint32_t Polls;
} RKG_VID_SEQ_FAIL;

// 写前通知那一行 D 日志里的序列名（"video: <序列名> step <n> ..."）。三个单元的写前通知同一份（video_hw.c 的
//   RkgVidSeqCb），按单元描述里的一张"步骤表 → 序列名"表取名：步骤落在表里某一张步骤表之内时取那一项的名字，上电
//   这一趟（含失败后的回退，回退的子步取自下电表）里执行到的下电表取它的回退名；不在任何一张表里时用调用者给的
//   序列名 Seq（上下文里的那一个）。Name 为 NULL 的项只用来认出回退。按指针区间比较：步骤表是各单元头文件里的静态
//   数组，每个翻译单元一份，表的地址要取自执行这张表的那个翻译单元（单元描述与执行序列的函数在同一个文件里）
typedef struct _RKG_VID_SEQ_NAME {
  const RKG_VID_SEQ_STEP *Steps;    // 步骤表的首项
  uint32_t                Count;    // 子步数
  const char             *Name;     // 序列名；NULL = 用上下文的序列名
  const char             *RollName; // 上电这一趟里执行这张表时的名字（回退）；NULL = 不区分
} RKG_VID_SEQ_NAME;

static __inline const char *
RkgVidSeqStepName (const RKG_VID_SEQ_NAME *T, uint32_t Count, const RKG_VID_SEQ_STEP *Step, uint32_t Up,
                   const char *Seq)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if (Step >= T[I].Steps && Step < T[I].Steps + T[I].Count) {
      if (Up != 0u && T[I].RollName != NULL) {
        return T[I].RollName;
      }
      return (T[I].Name != NULL) ? T[I].Name : Seq;
    }
  }
  return Seq;
}

// 序列的结果：完成；失败但回退完成；失败且回退也失败（下电失败同此），状态记为"失效"
#define RKG_VID_SEQ_DONE         0u
#define RKG_VID_SEQ_FAILED       1u
#define RKG_VID_SEQ_BROKEN       2u

// 执行器：按表逐步执行，失败时停在该步并填 Fail（步号、组、偏移、期望值、最后读数、轮询次数）。
//   返回 1 = 表执行完，0 = 失败。Rec 是记录数组（REC、RECZ 写，条件步读），调用者按表清零。
//   写 PMU 与 vdec0 窗口的步骤之前先调 BeforeWr（"写日志与落盘"）；轮询每 1 µs 读一次，最多 Polls 次；
//   CMDWAIT 等不到时重发命令，最多 RKG_VID_SEQ_RETRY 次；长轮询每 100 µs 读一次，最多 RKG_VID_SEQ_POLLS_LONG 次
static __inline uint32_t
RkgVidSeqRunPolls (const RKG_VID_SEQ_STEP *T, uint32_t Count, const RKG_VID_SEQ_CB *Cb, void *Ctx,
                   uint32_t *Rec, RKG_VID_SEQ_FAIL *Fail, uint32_t Polls)
{
  uint32_t I;
  uint32_t N;
  uint32_t R;
  uint32_t V;

  for (I = 0u; I < Count; I++) {
    const RKG_VID_SEQ_STEP *S = &T[I];

    if (S->IfRec0 != 0u && S->Op != RKG_VID_SEQ_REC && S->Op != RKG_VID_SEQ_RECZ && S->Op != RKG_VID_SEQ_RECNE &&
        Rec[S->IfRec0] != 0u) {
      continue;                            // 挂条件的子步：记录不为 0（内存已断电、分页未打开等）时跳过
    }
    Fail->Step = S->No;
    Fail->Space = S->Space;
    Fail->Off = S->Off;
    Fail->Expect = 0u;
    Fail->Last = 0u;
    Fail->Polls = 0u;
    if (S->Op == RKG_VID_SEQ_WRITE) {
      if ((Cb->BeforeMask & (1u << (S->Space & 31u))) != 0u) {
        Cb->BeforeWr(Ctx, S);
      }
      Cb->Wr(Ctx, S->Space, S->Off, S->Val);
      if (S->Mask != 0u) {
        V = Cb->Rd(Ctx, S->Space, S->Off);
        Fail->Polls = 1u;
        Fail->Last = V;
        if ((V & S->Mask) != S->Expect) {
          Fail->Expect = S->Expect;
          return 0u;
        }
      }
    } else if (S->Op == RKG_VID_SEQ_WROR) {
      if ((Cb->BeforeMask & (1u << (S->Space & 31u))) != 0u) {
        Cb->BeforeWr(Ctx, S);
      }
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Cb->Wr(Ctx, S->Space, S->Off, V | S->Val);      // 读改写：只置 Val 里的位，其余位保持读到的值
      if (S->Mask != 0u) {
        V = Cb->Rd(Ctx, S->Space, S->Off);
        Fail->Polls = 1u;
        Fail->Last = V;
        if ((V & S->Mask) != S->Expect) {
          Fail->Expect = S->Expect;
          return 0u;
        }
      }
    } else if (S->Op == RKG_VID_SEQ_CMDWAIT) {
      V = 0u;
      for (R = 0u; R <= RKG_VID_SEQ_RETRY; R++) {
        if ((Cb->BeforeMask & (1u << (S->Space & 31u))) != 0u) {
          Cb->BeforeWr(Ctx, S);
        }
        Cb->Wr(Ctx, S->Space, S->Off, S->Val);
        for (N = 0u; N < Polls; N++) {
          V = Cb->Rd(Ctx, S->Space, S->RdOff);
          if ((V & S->Mask) == S->Expect) {
            break;
          }
          Cb->DelayUs(Ctx, 1u);
        }
        Fail->Last = V;
        if (N != Polls) {
          break;                           // 命令生效
        }
      }
      if (R > RKG_VID_SEQ_RETRY) {         // 重发到上限仍等不到：停在失败步，Polls 是四次轮询的读数之和
        Fail->Expect = S->Expect;
        Fail->Polls = (RKG_VID_SEQ_RETRY + 1u) * Polls;
        return 0u;
      }
    } else if (S->Op == RKG_VID_SEQ_POLL) {
      V = 0u;
      for (N = 0u; N < Polls; N++) {
        V = Cb->Rd(Ctx, S->Space, S->Off);
        if ((V & S->Mask) == S->Val) {
          break;
        }
        Cb->DelayUs(Ctx, 1u);
      }
      Fail->Polls = (N == Polls) ? Polls : N + 1u;
      Fail->Last = V;
      if (N == Polls) {
        Fail->Expect = S->Val;
        return 0u;                         // 10 ms 超时
      }
    } else if (S->Op == RKG_VID_SEQ_POLL_LONG) {
      V = 0u;                              // 与 POLL 同一判定，间隔与上限不随 Polls 参数变
      for (N = 0u; N < RKG_VID_SEQ_POLLS_LONG; N++) {
        V = Cb->Rd(Ctx, S->Space, S->Off);
        if ((V & S->Mask) == S->Val) {
          break;
        }
        Cb->DelayUs(Ctx, RKG_VID_SEQ_POLL_LONG_US);
      }
      Fail->Polls = (N == RKG_VID_SEQ_POLLS_LONG) ? RKG_VID_SEQ_POLLS_LONG : N + 1u;
      Fail->Last = V;
      if (N == RKG_VID_SEQ_POLLS_LONG) {
        Fail->Expect = S->Val;
        return 0u;                         // 约 100 ms 超时
      }
    } else if (S->Op == RKG_VID_SEQ_DELAY) {
      Cb->DelayUs(Ctx, S->Val);
    } else if (S->Op == RKG_VID_SEQ_RDNEQ) {
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Fail->Polls = 1u;
      Fail->Last = V;
      if (V == S->Val) {                   // 读数等于禁止值（全 1 = 单元不可访问）：停在失败步
        Fail->Expect = S->Val;
        return 0u;
      }
    } else if (S->Op == RKG_VID_SEQ_RECZ) {
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Rec[S->IfRec0] = ((V & S->Mask) == 0u) ? 1u : 0u;
    } else if (S->Op == RKG_VID_SEQ_RECNE) {
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Rec[S->IfRec0] = ((V & S->Mask) != S->Expect) ? 1u : 0u;
    } else if (S->Op == RKG_VID_SEQ_NOTE) {
      V = Cb->Rd(Ctx, S->Space, S->Off);
      if ((V & S->Mask) == S->Expect && Cb->Note != NULL) {
        Cb->Note(Ctx, S, V);               // 只写一行说明：后面的条件步按各自的记录跳过
      }
    } else {                               // RKG_VID_SEQ_REC
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Rec[S->IfRec0] = ((V & S->Mask) != 0u) ? 1u : 0u;
    }
  }
  return 1u;
}

// 执行器：轮询上限取 RKG_VID_SEQ_POLLS（10 ms）的那一份，复位、上电、下电与 IOMMU 的表都用它
static __inline uint32_t
RkgVidSeqRun (const RKG_VID_SEQ_STEP *T, uint32_t Count, const RKG_VID_SEQ_CB *Cb, void *Ctx,
              uint32_t *Rec, RKG_VID_SEQ_FAIL *Fail)
{
  return RkgVidSeqRunPolls(T, Count, Cb, Ctx, Rec, Fail, RKG_VID_SEQ_POLLS);
}
