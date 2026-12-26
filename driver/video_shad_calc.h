// video_shad_calc.h：视频 IOMMU 的影子页表（VID-MMU-SHAD）与清项之后按 IOVA 清 TLB（原在 video_calc.h，S5-11 按节原样搬出）——
//   范围判定、槽号换算、同步计划、同步引擎与按 IOVA 清 TLB 的攒批（RkgVidShadAllow～RkgVidShadZapWrite）；表页与
//   GPU 页表的访问由调用者给的回调完成，vmmu.c 接表页缓存与按物理地址读表。
//   只计算、不访问硬件；自足：只包含用到的叶子头与前置主题头，可以单独包含。驱动与主机单测照旧经 video_calc.h 取得。
// 文档：VID-MMU-SHAD、VID-MMU-RCB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu_wddm.h" // RKGPU_W_STATIC_ASSERT、RKG_VID_REG_ENTRY、RKG_VID_SUB_PRIV
#include "video_seq_calc.h" // 定宽整数（内核态在这里 typedef，用户态经 <stdint.h>）
#include "rk_iommu_v2.h"    // RKG_VID_MMU_BANK、RKG_VID_MMU_ENT_READ、RKG_VID_MMU_ENT_VALID、RKG_VID_MMU_ENT_WRITE 等
#include "video_vsi_calc.h" // RKG_VID_VSI_PTE_VALID、RKG_VID_VSI_PTE_WRITE、RkgVidVsiDte、RkgVidVsiPte
#include "video_wtab.h"     // RKG_VID_VALID_IOVA_LIMIT、RKG_VID_VALID_UNIT、RkgVidShadResvOk、RkgVidShadTopOk 等

// ---- 影子页表（VID-MMU-SHAD）：范围判定、槽号换算、同步计划与同步引擎 --------------------------------------------------
// 按 docs\video\iommu\shadow-tables\{design,reference}.md：每进程一张 1024 项的目录（一张目录覆盖 4 GiB），页表页
//   1024 项、每项映射 4 KiB，按需分配。影子只同步同时满足三条的映射：4 GiB 以下、不在本进程的内核预留区、
//   小于 0xFFE00000（最上面 2 MiB 由 SRAM 行缓冲的两个窗口占用，见 video_rcb_calc.h；同步与清除都不碰这一段）。
// 表格式两种：vdec0 的第 2 版（RKG_VID_SHAD_FMT_V2，默认）与 AV1 的 VSI 1.2（RKG_VID_SHAD_FMT_VSI）。叶级与上级
//   写入按格式调第 2 版的 RkgVidMmuEnt 或 video_vsi_calc.h 的 RkgVidVsiPte / RkgVidVsiDte；VSI 的页表页必须走
//   4 GiB 以下的取页回调——目录项只存 32 位，页表页 ≥ 4 GiB 时那一项不写、经 RKG_VID_SHAD_RES 计数并记下原因。
// 地址范围的后两条由作业校验的第 7 步与本段共用（video_wtab.h 的 RkgVidShadTopOk / RkgVidShadResvOk），同一地址
//   在提交时判为合法、在执行时却没有映射，会让用户态无法理解失败的原因。
// 本段只算：影子表页与 GPU 页表的访问都经调用者给的回调（RKG_VID_SHAD_OPS），不写日志、不分配内存——表页由调用者
//   分配，日志由调用者按返回的 RKG_VID_SHAD_RES 写。主机单测经 video_calc.h 包含本文件，用模拟回调运行同一份代码。

#define RKG_VID_SHAD_DIR_SHIFT    22u                            // 目录项的下标位：4 KiB << 10 = 4 MiB 一段
#define RKG_VID_SHAD_PAGE_SHIFT   12u
#define RKG_VID_SHAD_PAGE         0x1000ull                      // 一页 4 KiB
#define RKG_VID_SHAD_DIR_ENTRIES  1024u                          // 目录项数：一张目录覆盖 4 GiB / 4 MiB
#define RKG_VID_SHAD_PT_ENTRIES   1024u                          // 一张页表页的项数
#define RKG_VID_SHAD_PT_SPAN      (RKG_VID_SHAD_PT_ENTRIES * RKG_VID_SHAD_PAGE)    // 一张页表页覆盖 4 MiB
#define RKG_VID_SHAD_LIMIT        0x100000000ull                 // 4 GiB：目录覆盖到这里
#define RKG_VID_SHAD_TOP          0xFFE00000ull                  // 最上面 2 MiB 留给 SRAM 行缓冲
#define RKG_VID_SHAD_GPU_ENTRIES  512u                           // GPU 页表每级 512 项（9 位下标）
#define RKG_VID_SHAD_GPU_LEVELS   4u                             // GPU 页表四级：根、1 GiB、2 MiB、叶

// 表格式。两种格式的两级下标相同（[31:22] 目录、[21:12] 页表项），差别在页表项的高 8 位与目录项能存的宽度：
//   V2（第 2 版）：页表项把 40 位物理地址拆成三个半字节（[11:8] 放 [35:32]、[7:4] 放 [39:36]），属性位 bit0 有效、
//     bit1 可读、bit2 可写；目录项与页表项用同一编码，能表示 40 位。
//   VSI（AV1 的 Verisilicon IOMMU 1.2）：页表项把 [39:32] 合成一个半字节放 [11:4]，属性位只有 bit0 有效与 bit2
//     可写（没有可读位）；目录项只存 32 位，页表页 ≥ 4 GiB 时编不出。
//   编码依据：docs\video\iommu\vsi-iommu\design.md 的"表项编码"与 rk-iommu\design.md 的对应一节。
#define RKG_VID_SHAD_FMT_V2       0u
#define RKG_VID_SHAD_FMT_VSI      1u

// GPU 页表描述符（LPAE，8 字节）：低 2 位 = 3 表示表描述符，或在叶表里表示页描述符；输出地址在 [47:12]。
//   与 driver\mcupt.h 的 MCUPT_DESC_TABLE / MCUPT_PA_MASK 同值。本文件不引内核头（主机单测经 video_calc.h 包含），vmmu.c 另用
//   C_ASSERT 核对两份相同。
#define RKG_VID_SHAD_DESC_TYPE    0x3ull
#define RKG_VID_SHAD_DESC_PA      0x0000FFFFFFFFF000ull

// 一条表项在影子页表里的位置：目录下标与页表下标
typedef struct _RKG_VID_SHAD_SLOT {
  uint32_t Dir;      // (Va >> 22) & 0x3FF
  uint32_t Pte;      // (Va >> 12) & 0x3FF
  uint32_t Ok;       // 1 = Va 落在 4 GiB 以下，两个下标有效
} RKG_VID_SHAD_SLOT;

// 一段叶级写入要同步的连续页：预留区把范围切成前后两段，各自连续。Index 相对于本次写入的首项
#define RKG_VID_SHAD_PARTS        2u
typedef struct _RKG_VID_SHAD_PART {
  uint32_t Index;
  uint32_t Count;
} RKG_VID_SHAD_PART;

typedef struct _RKG_VID_SHAD_PLAN {
  uint32_t         Parts;                          // 0～2
  RKG_VID_SHAD_PART Part[RKG_VID_SHAD_PARTS];
  uint32_t         Clipped;                        // 1 = 范围越过 0xFFE00000 或 4 GiB，已截断
} RKG_VID_SHAD_PLAN;

// 小于 0xFFE00000 与不在预留区这两条（RkgVidShadTopOk、RkgVidShadResvOk）在 video_wtab.h，作业校验与影子页表共用；
//   两处的上限是同一个值
RKGPU_W_STATIC_ASSERT(RKG_VID_SHAD_TOP == (uint64_t)RKG_VID_VALID_IOVA_LIMIT,
                      "the shadow table and the write-table check use the same address limit");

// 三条范围条件：1 = 这个 GPU VA 进影子页表
static __inline uint32_t
RkgVidShadAllow (uint64_t Va, uint64_t ResvStart, uint64_t ResvSize)
{
  if (Va >= RKG_VID_SHAD_LIMIT) {
    return 0u;                                     // 一张目录只覆盖 4 GiB
  }
  if (RkgVidShadTopOk(Va) == 0u) {
    return 0u;
  }
  return RkgVidShadResvOk(Va, ResvStart, ResvSize);
}

// 一个 GPU VA 在影子页表里的位置
static __inline RKG_VID_SHAD_SLOT
RkgVidShadSlot (uint64_t Va)
{
  RKG_VID_SHAD_SLOT S;

  S.Ok = (Va < RKG_VID_SHAD_LIMIT) ? 1u : 0u;
  S.Dir = (uint32_t)((Va >> RKG_VID_SHAD_DIR_SHIFT) & (RKG_VID_SHAD_DIR_ENTRIES - 1u));
  S.Pte = (uint32_t)((Va >> RKG_VID_SHAD_PAGE_SHIFT) & (RKG_VID_SHAD_PT_ENTRIES - 1u));
  return S;
}

// 一段叶级写入要同步哪几段。Count 是记录的项数，每项 4 KiB；范围越过 0xFFE00000 或 4 GiB 时截断并置 Clipped。
//   返回 Plan->Parts。
static __inline uint32_t
RkgVidShadPlan (uint64_t FirstVa, uint32_t Count, uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_PLAN *Plan)
{
  uint32_t N = Count;
  uint32_t I;
  uint32_t Clipped = 0u;

  Plan->Parts = 0u;
  Plan->Clipped = 0u;
  Plan->Part[0].Index = 0u;
  Plan->Part[0].Count = 0u;
  Plan->Part[1].Index = 0u;
  Plan->Part[1].Count = 0u;
  if (Count == 0u) {
    return 0u;
  }
  if (FirstVa >= RKG_VID_SHAD_TOP) {
    Plan->Clipped = 1u;                            // 整段都在最上面 2 MiB 或 4 GiB 以上
    return 0u;
  }
  if (FirstVa + (uint64_t)N * RKG_VID_SHAD_PAGE > RKG_VID_SHAD_TOP) {
    N = (uint32_t)((RKG_VID_SHAD_TOP - FirstVa) / RKG_VID_SHAD_PAGE);
    Clipped = 1u;
  }
  for (I = 0u; I < N; I++) {
    if (RkgVidShadAllow(FirstVa + (uint64_t)I * RKG_VID_SHAD_PAGE, ResvStart, ResvSize) == 0u) {
      continue;                                    // 不同步的页把范围切开，下一段从后面重新起
    }
    if (Plan->Parts != 0u &&
        Plan->Part[Plan->Parts - 1u].Index + Plan->Part[Plan->Parts - 1u].Count == I) {
      Plan->Part[Plan->Parts - 1u].Count++;
      continue;
    }
    if (Plan->Parts == RKG_VID_SHAD_PARTS) {
      Clipped = 1u;                                // 两条界限只切出两段，防御
      break;
    }
    Plan->Part[Plan->Parts].Index = I;
    Plan->Part[Plan->Parts].Count = 1u;
    Plan->Parts++;
  }
  Plan->Clipped = Clipped;
  return Plan->Parts;
}

// 记录的首项地址与该级表内的起始下标是否自洽：GPU 页表的下标是 (Va >> (12 + 9 × Level)) & 0x1FF。
//   不一致时按首项地址定位与按起始下标定位会写到不同的项，整条跳过（GPU 页表执行路径对预留区有同款防御）。
static __inline uint32_t
RkgVidShadIdxOk (uint64_t FirstVa, uint32_t Level, uint32_t StartIndex)
{
  if (Level >= RKG_VID_SHAD_GPU_LEVELS) {
    return 0u;
  }
  return (((FirstVa >> (RKG_VID_SHAD_PAGE_SHIFT + 9u * Level)) & (RKG_VID_SHAD_GPU_ENTRIES - 1u)) ==
          (uint64_t)StartIndex) ? 1u : 0u;
}

// 一次同步的结果（调用者据此写日志：前几项是页数，后几项是失败的位置与"整条跳过"的标记）
typedef struct _RKG_VID_SHAD_RES {
  uint32_t Pages;          // 写进影子的有效页数
  uint32_t Cleared;        // 清成 0 的项数
  uint32_t Walked;         // 重走处理过的页数（含按不映射处理的）
  uint32_t ReadFail;       // 按物理地址读表失败的次数
  uint32_t PageFail;       // 页表页分配失败的次数
  uint32_t PageHigh;       // 分配到的页表页 ≥ 4 GiB、编不进目录项的次数（只有 VSI 格式会出现）
  uint32_t Mismatch;       // 1 = 首项地址与起始下标不一致，整条跳过
  uint32_t Clipped;        // 1 = 范围被截断
  uint32_t NoRoot;         // 1 = 根表物理地址未知，首次填充跳过
  uint64_t ReadFailPa;     // 第一次读失败的表页物理地址
  uint64_t PageFailVa;     // 第一次分配失败时正在写的 GPU VA
  int32_t  PageFailSt;     // 第一次分配失败的返回码（NTSTATUS；只有 PageFail 非 0 时有意义）
  uint64_t PageHighPa;     // 第一次编不进目录项的页表页物理地址（只有 PageHigh 非 0 时有意义）
  uint64_t PageHighVa;     // 第一次编不进目录项时正在写的 GPU VA
} RKG_VID_SHAD_RES;

// 三个回调：分配与释放一张影子表页（4 KiB，已清零）、按物理地址读一张 GPU 页表（4 KiB，512 个 8 字节描述符）。
//   主机单测用模拟表替换 TableRead，vmmu.c 接表页缓存、MmCopyMemory 与物理内存表。分配失败时把返回码写进 *Status
//   （日志要写出原因），成功时不写。
typedef struct _RKG_VID_SHAD_OPS {
  void     *Ctx;
  uint32_t (*PageAlloc)(void *Ctx, volatile uint32_t **Cpu, uint64_t *Pa, int32_t *Status);   // 1 = 成功
  void     (*PageFree)(void *Ctx, volatile uint32_t *Cpu, uint64_t Pa);
  uint32_t (*TableRead)(void *Ctx, uint64_t Pa, void *Buf);                                   // 1 = 读到整张表
} RKG_VID_SHAD_OPS;

// 影子页表对象（每进程一个）：目录页一张、页表页按需，走表时每级一张 4 KiB 缓冲。
//   目录项指向页表页的表描述符在页表页分配时写一次；清空只清页表项，页表页留着供再次分配。
//   目录与页表页来自表页缓存，是写合并映射：只用对齐的 32 位 volatile 写（与 render.h 的 LeafCpu、KmdL1Cpu
//   同一约定，整片清零也不交给 memset——它可能合成 16 字节存储）。累计计数（Shad*）在 GPU_VIDEO，本对象只留
//   一次同步要用的状态；一次同步的数字由 RKG_VID_SHAD_RES 带回给调用者。
typedef struct _RKG_VID_SHAD {
  volatile uint32_t *Dir;                                  // 目录页（1024 项，4 KiB）
  uint64_t           DirPa;                                // 目录的物理地址（V2 写进 DTE_ADDR，VSI 写进 PTA[0]）
  volatile uint32_t *Pt[RKG_VID_SHAD_DIR_ENTRIES];         // 页表页，NULL = 还没分配
  uint64_t           PtPa[RKG_VID_SHAD_DIR_ENTRIES];
  uint64_t           Buf[RKG_VID_SHAD_GPU_LEVELS][RKG_VID_SHAD_GPU_ENTRIES];   // 走表缓冲（每级一张 4 KiB）
  RKG_VID_SHAD_OPS   Ops;
  // 清掉一项时的通知（NULL = 不清 TLB）：表项写成 0 之后调用，Va 是那一页的首地址。vmmu.c 在这里攒批、按 IOVA
  //   清正在用这份影子的单元的 TLB；本引擎不写日志、不分配、不取锁
  void             (*Zap) (void *Ctx, uint64_t Va);
  void              *ZapCtx;
  uint32_t           Fmt;          // RKG_VID_SHAD_FMT_V2 / RKG_VID_SHAD_FMT_VSI：决定表项与目录项的编码
  uint32_t           PtCount;      // 已分配的页表页数（释放时按它写日志）
} RKG_VID_SHAD;

// 一个进程最多两份影子页表：vdec0 的第 2 版与 AV1 的 VSI。两种格式的两级下标与范围条件相同，分页记录是同一份
//   GPU 页表的改写，因此钩子对存在的每一份各同步一次；释放同样按这一份清单逐份还页。次序固定：第 2 版在前、
//   VSI 在后（vdec0 的日志行因此排在前面，与只有第 2 版时逐字相同）。本函数只排序，不碰表页。
#define RKG_VID_SHAD_SET_V2       0u     // 第 2 版（vdec0）
#define RKG_VID_SHAD_SET_VSI      1u     // VSI 1.2（AV1）
#define RKG_VID_SHAD_SETS         2u

typedef struct _RKG_VID_SHAD_SET_PLAN {
  uint32_t Count;                        // 0～2：这次要处理的份数
  uint32_t Set[RKG_VID_SHAD_SETS];       // 按处理次序的份（RKG_VID_SHAD_SET_*）
} RKG_VID_SHAD_SET_PLAN;

static __inline RKG_VID_SHAD_SET_PLAN
RkgVidShadSetPlan (uint32_t HaveV2, uint32_t HaveVsi)
{
  RKG_VID_SHAD_SET_PLAN P;

  P.Count = 0u;
  P.Set[0] = RKG_VID_SHAD_SET_V2;
  P.Set[1] = RKG_VID_SHAD_SET_V2;
  if (HaveV2 != 0u) {
    P.Set[P.Count] = RKG_VID_SHAD_SET_V2;
    P.Count++;
  }
  if (HaveVsi != 0u) {
    P.Set[P.Count] = RKG_VID_SHAD_SET_VSI;
    P.Count++;
  }
  return P;
}

// 释放一份影子的步骤：先逐张还页表页，再还目录页；VSI 的影子最后还 PTA 页（PTA 页由 0x38C 指向，PTA[0]
//   指向目录，所以排在目录之后）。第 2 版的影子没有 PTA 页，只有前两步。
#define RKG_VID_SHAD_STEP_PT    0u     // 还全部页表页（逐张）
#define RKG_VID_SHAD_STEP_DIR   1u     // 还目录页
#define RKG_VID_SHAD_STEP_PTA   2u     // 还 PTA 页（只有 VSI 的影子有）
#define RKG_VID_SHAD_STEPS      3u     // 上面三种步骤的数目

// 释放次序表：每一步作用于哪一份影子、还哪一页。vmmu.c 的释放循环逐步执行这张表，次序只在这里定义；
//   主机自测核对同一张表，不再复制释放循环。
typedef struct _RKG_VID_SHAD_REL_PLAN {
  uint32_t Count;                                         // 步骤数：没有影子 0，第 2 版 2，VSI 3，两份 5
  uint32_t Set[RKG_VID_SHAD_SETS * RKG_VID_SHAD_STEPS];    // 每一步的份（RKG_VID_SHAD_SET_*）
  uint32_t Stage[RKG_VID_SHAD_SETS * RKG_VID_SHAD_STEPS];  // 每一步的动作（RKG_VID_SHAD_STEP_*）
} RKG_VID_SHAD_REL_PLAN;

static __inline RKG_VID_SHAD_REL_PLAN
RkgVidShadRelPlan (uint32_t HaveV2, uint32_t HaveVsi)
{
  RKG_VID_SHAD_REL_PLAN  R;
  RKG_VID_SHAD_SET_PLAN  S = RkgVidShadSetPlan(HaveV2, HaveVsi);
  uint32_t               I;

  for (I = 0u; I < RKG_VID_SHAD_SETS * RKG_VID_SHAD_STEPS; I++) {
    R.Set[I] = 0u;
    R.Stage[I] = 0u;
  }
  R.Count = 0u;
  for (I = 0u; I < S.Count; I++) {
    R.Set[R.Count] = S.Set[I];
    R.Stage[R.Count] = RKG_VID_SHAD_STEP_PT;
    R.Count++;
    R.Set[R.Count] = S.Set[I];
    R.Stage[R.Count] = RKG_VID_SHAD_STEP_DIR;
    R.Count++;
    if (S.Set[I] == RKG_VID_SHAD_SET_VSI) {
      R.Set[R.Count] = S.Set[I];
      R.Stage[R.Count] = RKG_VID_SHAD_STEP_PTA;
      R.Count++;
    }
  }
  return R;
}

// 执行释放次序表的一步：还全部页表页、还目录页或还 PTA 页。Pta 指向外壳里的 PTA 页字段（第 2 版的影子为 NULL，
//   也没有 PTA 步）；PtaPa 是那张 PTA 页的物理地址。每还一张页表页，*Freed 加一。调用者按 RkgVidShadRelPlan 的
//   步骤逐个调用，次序只由那张表决定。
static __inline void
RkgVidShadFreeStep (RKG_VID_SHAD *S, volatile uint32_t **Pta, uint64_t PtaPa, uint32_t Stage, uint32_t *Freed)
{
  uint32_t D;

  switch (Stage) {
  case RKG_VID_SHAD_STEP_PT:
    for (D = 0u; D < RKG_VID_SHAD_DIR_ENTRIES; D++) {
      if (S->Pt[D] != NULL) {
        S->Ops.PageFree(S->Ops.Ctx, S->Pt[D], S->PtPa[D]);
        S->Pt[D] = NULL;
        S->PtPa[D] = 0ull;
        (*Freed)++;
      }
    }
    break;
  case RKG_VID_SHAD_STEP_DIR:
    if (S->Dir != NULL) {
      S->Ops.PageFree(S->Ops.Ctx, S->Dir, S->DirPa);
      S->Dir = NULL;
    }
    break;
  case RKG_VID_SHAD_STEP_PTA:
    if (Pta != NULL && *Pta != NULL) {
      S->Ops.PageFree(S->Ops.Ctx, *Pta, PtaPa);
      *Pta = NULL;
    }
    break;
  default:
    break;
  }
}

// 一项有映射的页表项：V2 置有效、可读、可写（两位都置的理由见 design.md 的"叶级同步"）；VSI 没有可读位，
//   置有效与可写。编码调两边的编码函数（V2 在 rk_iommu_v2.h，VSI 在 video_vsi_calc.h），不在这里重写。
static __inline uint32_t
RkgVidShadEnt (const RKG_VID_SHAD *S, uint64_t Pa)
{
  if (S->Fmt == RKG_VID_SHAD_FMT_VSI) {
    return RkgVidVsiPte(Pa, RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE);
  }
  return RkgVidMmuEnt(Pa, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE);
}

// 指向一张页表页的目录项。V2 都能编（40 位）；VSI 的目录项只存 32 位，页表页为 0、非 4 KiB 对齐或 ≥ 4 GiB 时编不出。
//   返回 1 = *Ent 已写；0 = 编不出（调用者不写这一项、计数并记下原因）。
static __inline uint32_t
RkgVidShadDirEnt (const RKG_VID_SHAD *S, uint64_t Pa, uint32_t *Ent)
{
  if (S->Fmt == RKG_VID_SHAD_FMT_VSI) {
    return RkgVidVsiDte(Pa, Ent);
  }
  *Ent = RkgVidMmuEnt(Pa, RKG_VID_MMU_ENT_VALID);
  return 1u;
}

// 影子页表里这个 GPU VA 有没有映射：1 = 有，0 = 没有（页表页还没分配，或这一项是 0），4 GiB 以上同样是 0。
//   只读：不分配、不写表项、不通知清 TLB。32 位对齐的读是原子的，与分页钩子并发时最多读到"这一页还没写进去"。
//   用途是提交时的核对（下面的 RkgVidShadUnmapped）：单元只能按这张 4 GiB 的目录寻址，影子里没有的地址执行时读到的是
//   没有映射的页。
static __inline uint32_t
RkgVidShadMapped (const RKG_VID_SHAD *S, uint64_t Va)
{
  RKG_VID_SHAD_SLOT Slot;

  if (S == 0) {
    return 0u;
  }
  Slot = RkgVidShadSlot(Va);
  if (Slot.Ok == 0u || S->Pt[Slot.Dir] == 0) {
    return 0u;
  }
  return (S->Pt[Slot.Dir][Slot.Pte] != 0u) ? 1u : 0u;
}

// 写表里第一个"标了地址、影子里却没有映射"的条目：1 = 找到（*Idx、*Reg、*Va 已填），0 = 没有（或调用者给的影子、写表
//   为 NULL）。判定与 RkgVidValidSubmit 第 7 步同一口径（只有本格式地址表里的寄存器参与，写了 0 的那一路跳过），只是把
//   "小于 0xFFE00000、不在预留区"换成"影子里有映射"——前两条提交时就能判，这一条要看进程的影子页表，只有内核侧能判。
//   命中时这一笔就不该执行：单元读没映射的页，要么 IOMMU 页错误，要么停在那里，用户态一直等到超时也拿不到原因。
//   写 0 的地址寄存器一律跳过（不论有没有标 IOVA）：那是"这一路缓冲不用"的写法，行缓冲地址由内核在启动时换成窗口，
//   这些值的用途在提交时定不下来，跳过它不会漏掉真会读的地址。
static __inline uint32_t
RkgVidShadUnmapped (const RKG_VID_SHAD *S, uint32_t Unit, const RKG_VID_SUB_PRIV *Priv,
                    const RKG_VID_REG_ENTRY *Entry, uint32_t MaxEntries, uint32_t *Idx, uint32_t *Reg, uint32_t *Va)
{
  const RKG_VID_VALID_UNIT *U = RkgVidValidUnitOf(Unit);
  uint32_t                  I;
  uint32_t                  Count;

  if ((S == 0) || (Priv == 0) || (Entry == 0) || (U == 0) || (U->Address == 0)) {
    return 0u;
  }
  Count = (uint32_t)Priv->Count;
  if (Count > MaxEntries) {
    Count = MaxEntries;                            // 与核对同一条防御：不越界读副本里的条目数组
  }
  for (I = 0u; I < Count; I++) {
    uint32_t Rg = (uint32_t)Entry[I].Reg;

    if (U->Address((uint32_t)Priv->Format, Rg) == 0u) {
      continue;                                    // 不是地址寄存器：值不参与判定
    }
    if (Entry[I].Value == 0u) {
      continue;                                    // 地址寄存器写 0：这一路缓冲不用
    }
    if (RkgVidShadMapped(S, (uint64_t)Entry[I].Value) != 0u) {
      continue;
    }
    if (Idx != 0) {
      *Idx = I;
    }
    if (Reg != 0) {
      *Reg = Rg;
    }
    if (Va != 0) {
      *Va = Entry[I].Value;
    }
    return 1u;
  }
  return 0u;
}

// 初始化：目录页由调用者分配（已清零），三个回调由调用者填；表格式缺省为第 2 版，建 VSI 影子时由调用者把
//   Fmt 置为 RKG_VID_SHAD_FMT_VSI（页表页的取页回调同时换成 gem.c 的 4 GiB 以下入口）。累计计数在 GPU_VIDEO，
//   由调用者按每次的 RKG_VID_SHAD_RES 累加。
static __inline void
RkgVidShadInit (RKG_VID_SHAD *S, volatile uint32_t *Dir, uint64_t DirPa, const RKG_VID_SHAD_OPS *Ops)
{
  uint32_t D;

  S->Dir = Dir;
  S->DirPa = DirPa;
  for (D = 0u; D < RKG_VID_SHAD_DIR_ENTRIES; D++) {
    S->Pt[D] = 0;
    S->PtPa[D] = 0ull;
  }
  S->Ops = *Ops;
  S->Zap = 0;
  S->ZapCtx = 0;
  S->Fmt = RKG_VID_SHAD_FMT_V2;
  S->PtCount = 0u;
}

// 清掉一项之后通知调用者（vmmu.c 攒批之后按 IOVA 清 TLB）。在把表项写成 0 之后调用：单元重新走表时读到的必须
//   已经是清掉之后的项。没有通知者（主机单测、释放路径）时什么也不做
static __inline void
RkgVidShadZapNotify (RKG_VID_SHAD *S, uint64_t Va)
{
  if (S != 0 && S->Zap != 0) {
    S->Zap(S->ZapCtx, Va);
  }
}

// 一项写进影子：按 Va 定位，页表页按需分配。返回 1 = 已处理（含 4 GiB 以上而跳过），0 = 页表页分配失败或
//   分配到的页表页编不进目录项（VSI 格式、物理地址 ≥ 4 GiB：这一页还回去，目录项与页表项都不写）
static __inline uint32_t
RkgVidShadPut (RKG_VID_SHAD *S, uint64_t Va, uint32_t Ent, RKG_VID_SHAD_RES *Res)
{
  RKG_VID_SHAD_SLOT Slot = RkgVidShadSlot(Va);

  if (Slot.Ok == 0u) {
    return 1u;
  }
  if (S->Pt[Slot.Dir] == 0) {
    volatile uint32_t *Cpu = 0;
    uint64_t           Pa = 0ull;
    uint32_t           Dte = 0u;
    int32_t            St = 0;

    if (S->Ops.PageAlloc == 0 || S->Ops.PageAlloc(S->Ops.Ctx, &Cpu, &Pa, &St) == 0u || Cpu == 0) {
      Res->PageFail++;
      if (Res->PageFail == 1u) {
        Res->PageFailVa = Va;
        Res->PageFailSt = St;
      }
      return 0u;
    }
    if (RkgVidShadDirEnt(S, Pa, &Dte) == 0u) {
      /* 目录项编不出这个页表页的物理地址：这一页不能用，还回去（不还就漏一张页），目录项与页表项都不写。
         日志由调用者按 Res->PageHigh / PageHighPa / PageHighVa 写 */
      if (S->Ops.PageFree != 0) {
        S->Ops.PageFree(S->Ops.Ctx, Cpu, Pa);
      }
      Res->PageHigh++;
      if (Res->PageHigh == 1u) {
        Res->PageHighPa = Pa;
        Res->PageHighVa = Va;
      }
      return 0u;
    }
    S->Pt[Slot.Dir] = Cpu;
    S->PtPa[Slot.Dir] = Pa;
    S->PtCount++;
    S->Dir[Slot.Dir] = Dte;                          // 目录项指向这张页表页
  }
  {
    uint32_t Old = S->Pt[Slot.Dir][Slot.Pte];

    S->Pt[Slot.Dir][Slot.Pte] = Ent;
    if (Ent == 0u && Old != 0u) {
      RkgVidShadZapNotify(S, Va);                    // 这一项此前有映射：清掉之后它那一页的 TLB 行要清
    }
  }
  return 1u;
}

// 把 [Va, Va + Span) 落在 0xFFE00000 以下的影子表项清 0（页表页保留）；返回清掉的项数。
//   终点截在 RKG_VID_SHAD_TOP：最上面 2 MiB 是 SRAM 行缓冲的两个窗口，同步从不写这一段（RkgVidShadAllow 已排除），
//   清除同样不碰，否则上级项同步或复制页表项会在进程运行中把正在用的窗口清掉
static __inline uint32_t
RkgVidShadClearSpan (RKG_VID_SHAD *S, uint64_t Va, uint64_t Span, RKG_VID_SHAD_RES *Res)
{
  uint64_t End;
  uint32_t Cleared = 0u;
  uint32_t D;

  if (Va >= RKG_VID_SHAD_TOP || Span == 0ull) {
    return 0u;
  }
  End = Va + Span;
  if (End > RKG_VID_SHAD_TOP || End < Va) {
    End = RKG_VID_SHAD_TOP;
  }
  for (D = (uint32_t)(Va >> RKG_VID_SHAD_DIR_SHIFT);
       D < RKG_VID_SHAD_DIR_ENTRIES && (uint64_t)D * RKG_VID_SHAD_PT_SPAN < End; D++) {
    uint64_t           Base = (uint64_t)D * RKG_VID_SHAD_PT_SPAN;
    volatile uint32_t *Pt = S->Pt[D];
    uint32_t           First;
    uint32_t           Last;
    uint32_t           I;

    if (Pt == 0) {
      continue;                                    // 还没分配：这一段本来就没有影子项
    }
    First = (Va > Base) ? (uint32_t)((Va - Base) >> RKG_VID_SHAD_PAGE_SHIFT) : 0u;
    Last = (End >= Base + RKG_VID_SHAD_PT_SPAN) ? (RKG_VID_SHAD_PT_ENTRIES - 1u)
                                                : (uint32_t)((End - Base - 1ull) >> RKG_VID_SHAD_PAGE_SHIFT);
    for (I = First; I <= Last && I < RKG_VID_SHAD_PT_ENTRIES; I++) {
      if (Pt[I] != 0u) {
        Pt[I] = 0u;
        Cleared++;
        RkgVidShadZapNotify(S, Base + (uint64_t)I * RKG_VID_SHAD_PAGE);
      }
    }
  }
  if (Res != 0) {
    Res->Cleared += Cleared;
  }
  return Cleared;
}

// 从一张 GPU 页表起往下走到叶，把范围内的映射写进影子，范围外的清 0 或跳过。
//   Lvl 是这张表在 GPU 页表的级（3 = 根，0 = 叶表），BaseVa 是它的首项覆盖的 GPU VA，每项覆盖 4 KiB << (9 × Lvl)。
//   读失败的表按不映射处理：清掉它覆盖的范围、计数，不判整次失败。
static __inline void
RkgVidShadWalk (RKG_VID_SHAD *S, uint32_t Lvl, uint64_t TabPa, uint64_t BaseVa, uint64_t ResvStart, uint64_t ResvSize,
                RKG_VID_SHAD_RES *Res)
{
  const uint64_t *T;
  uint64_t        Span;
  uint32_t        I;

  if (Lvl >= RKG_VID_SHAD_GPU_LEVELS || BaseVa >= RKG_VID_SHAD_LIMIT) {
    return;
  }
  Span = RKG_VID_SHAD_PAGE << (9u * Lvl);
  if (S->Ops.TableRead == 0 ||
      S->Ops.TableRead(S->Ops.Ctx, TabPa, S->Buf[RKG_VID_SHAD_GPU_LEVELS - 1u - Lvl]) == 0u) {
    Res->ReadFail++;
    if (Res->ReadFail == 1u) {
      Res->ReadFailPa = TabPa;
    }
    RkgVidShadClearSpan(S, BaseVa, Span, Res);     // 读不到的表：这一段按不映射处理
    return;
  }
  T = S->Buf[RKG_VID_SHAD_GPU_LEVELS - 1u - Lvl];
  for (I = 0u; I < RKG_VID_SHAD_GPU_ENTRIES; I++) {
    uint64_t SubVa = BaseVa + (uint64_t)I * Span;
    uint64_t Desc;

    if (SubVa >= RKG_VID_SHAD_LIMIT) {
      break;                                       // 4 GiB 以上不进影子
    }
    Desc = T[I];
    if (Lvl == 0u) {
      uint32_t Ent = 0u;

      Res->Walked++;
      if (RkgVidShadAllow(SubVa, ResvStart, ResvSize) == 0u) {
        continue;                                  // 预留区与最上面 2 MiB：本就不该有影子项
      }
      if ((Desc & RKG_VID_SHAD_DESC_TYPE) == RKG_VID_SHAD_DESC_TYPE) {
        Ent = RkgVidShadEnt(S, Desc & RKG_VID_SHAD_DESC_PA);
      }
      if (RkgVidShadPut(S, SubVa, Ent, Res) != 0u) {
        if (Ent != 0u) {
          Res->Pages++;
        } else {
          Res->Cleared++;
        }
      }
    } else if ((Desc & RKG_VID_SHAD_DESC_TYPE) != RKG_VID_SHAD_DESC_TYPE) {
      RkgVidShadClearSpan(S, SubVa, Span, Res);    // 无效项或块描述符：这一段按不映射处理
    } else {
      RkgVidShadWalk(S, Lvl - 1u, Desc & RKG_VID_SHAD_DESC_PA, SubVa, ResvStart, ResvSize, Res);
    }
  }
}

// 首次填充：从根表起走一遍，只写范围内（三条条件）的映射。根表物理地址为 0 时跳过并置 NoRoot。
//   返回 1 = 走过表，0 = 没有根表。
static __inline uint32_t
RkgVidShadFill (RKG_VID_SHAD *S, uint64_t RootPa, uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_RES *Res)
{
  if (RootPa == 0ull) {
    Res->NoRoot = 1u;
    return 0u;
  }
  RkgVidShadWalk(S, RKG_VID_SHAD_GPU_LEVELS - 1u, RootPa & RKG_VID_SHAD_DESC_PA, 0ull, ResvStart, ResvSize, Res);
  return 1u;
}

// 叶级同步：Tab 是刚写完的叶表，Tab[StartIndex + i] 是第 i 项的描述符（GPU 页表里已经写好的值，含预留区改写）。
//   起始下标与项数相加超过叶表的 512 项时按 512 截断并置 Clipped（防御：分页记录的生成端已拒绝这种记录）。
//   返回 1 = 已同步，0 = 首项地址与起始下标不一致（整条跳过）或入参无效。
static __inline uint32_t
RkgVidShadLeaf (RKG_VID_SHAD *S, uint64_t FirstVa, uint32_t StartIndex, uint32_t Count, const volatile uint64_t *Tab,
                uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_RES *Res)
{
  RKG_VID_SHAD_PLAN Plan;
  uint32_t          P;
  uint32_t          I;
  uint32_t          Clipped = 0u;

  if (S == 0 || Res == 0 || Tab == 0 || Count == 0u) {
    return 0u;
  }
  if (RkgVidShadIdxOk(FirstVa, 0u, StartIndex) == 0u) {
    Res->Mismatch = 1u;
    return 0u;                                     // 两种定位方式得到不同的项：一个都不写
  }
  if (StartIndex >= RKG_VID_SHAD_GPU_ENTRIES) {
    return 0u;                                     // 起始下标越出叶表：没有可同步的项
  }
  if (Count > RKG_VID_SHAD_GPU_ENTRIES - StartIndex) {
    Count = RKG_VID_SHAD_GPU_ENTRIES - StartIndex;
    Clipped = 1u;                                  // 超出叶表的项直接丢掉
  }
  if (RkgVidShadPlan(FirstVa, Count, ResvStart, ResvSize, &Plan) == 0u) {
    if (Plan.Clipped != 0u) {
      Res->Clipped = 1u;
    }
    return 1u;
  }
  if (Plan.Clipped != 0u || Clipped != 0u) {
    Res->Clipped = 1u;
  }
  for (P = 0u; P < Plan.Parts; P++) {
    for (I = 0u; I < Plan.Part[P].Count; I++) {
      uint32_t Idx = Plan.Part[P].Index + I;
      uint64_t Desc = Tab[StartIndex + Idx];
      uint32_t Ent = 0u;

      if ((Desc & RKG_VID_SHAD_DESC_TYPE) == RKG_VID_SHAD_DESC_TYPE) {
        Ent = RkgVidShadEnt(S, Desc & RKG_VID_SHAD_DESC_PA);
      }
      if (RkgVidShadPut(S, FirstVa + (uint64_t)Idx * RKG_VID_SHAD_PAGE, Ent, Res) == 0u) {
        continue;
      }
      if (Ent != 0u) {
        Res->Pages++;
      } else {
        Res->Cleared++;
      }
    }
  }
  return 1u;
}

// 上级项同步（Level 1～3）：置无效的项清掉覆盖范围，置有效的项从 Ptes[i] & MCUPT_PA_MASK 起按 GPU 页表重走。
//   Tab[StartIndex + i] 是刚写进上级表的描述符。返回 1 = 已同步，0 = 整条跳过或入参无效。
static __inline uint32_t
RkgVidShadUpper (RKG_VID_SHAD *S, uint64_t FirstVa, uint32_t StartIndex, uint32_t Count, uint32_t Level,
                 const volatile uint64_t *Tab, uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_RES *Res)
{
  uint64_t Span;
  uint32_t I;

  if (S == 0 || Res == 0 || Tab == 0 || Count == 0u || Level == 0u || Level >= RKG_VID_SHAD_GPU_LEVELS) {
    return 0u;
  }
  if (RkgVidShadIdxOk(FirstVa, Level, StartIndex) == 0u) {
    Res->Mismatch = 1u;
    return 0u;
  }
  Span = RKG_VID_SHAD_PAGE << (9u * Level);
  for (I = 0u; I < Count; I++) {
    uint64_t Va = FirstVa + (uint64_t)I * Span;
    uint64_t Desc = Tab[StartIndex + I];

    if (Va >= RKG_VID_SHAD_LIMIT) {
      break;
    }
    if ((Desc & RKG_VID_SHAD_DESC_TYPE) != RKG_VID_SHAD_DESC_TYPE) {
      RkgVidShadClearSpan(S, Va, Span, Res);       // 置无效：不留过期映射
      continue;
    }
    RkgVidShadWalk(S, Level - 1u, Desc & RKG_VID_SHAD_DESC_PA, Va, ResvStart, ResvSize, Res);
  }
  return 1u;
}

// 清空整张影子（只清页表项，页表页与目录项留着）。复制页表项的记录没有 VA 也没有级，定位不到槽号，
//   只能整张清空；只清 VA 小于 RKG_VID_SHAD_TOP 的项，最上面 2 MiB 的 SRAM 行缓冲窗口留着。返回清掉的项数。
static __inline uint32_t
RkgVidShadClearAll (RKG_VID_SHAD *S, RKG_VID_SHAD_RES *Res)
{
  uint32_t Cleared = 0u;
  uint32_t D;

  if (S == 0) {
    return 0u;
  }
  for (D = 0u; D < RKG_VID_SHAD_DIR_ENTRIES; D++) {
    uint64_t Base = (uint64_t)D * RKG_VID_SHAD_PT_SPAN;
    uint32_t Last;
    uint32_t I;

    if (S->Pt[D] == 0 || Base >= RKG_VID_SHAD_TOP) {
      continue;
    }
    Last = (RKG_VID_SHAD_TOP >= Base + RKG_VID_SHAD_PT_SPAN) ? (RKG_VID_SHAD_PT_ENTRIES - 1u)
                                                           : (uint32_t)((RKG_VID_SHAD_TOP - Base - 1ull) >>
                                                                        RKG_VID_SHAD_PAGE_SHIFT);
    for (I = 0u; I <= Last; I++) {
      if (S->Pt[D][I] != 0u) {
        S->Pt[D][I] = 0u;
        Cleared++;
        RkgVidShadZapNotify(S, Base + (uint64_t)I * RKG_VID_SHAD_PAGE);
      }
    }
  }
  if (Res != 0) {
    Res->Cleared += Cleared;
  }
  return Cleared;
}

// ---- 清项之后按 IOVA 清视频 IOMMU 的 TLB ------------------------------------------------------------------------------
// 影子清掉一项之后，正在用这份影子执行作业的单元可能还缓存着那一页的旧映射：系统随后可以复用这些物理页，
//   而参考把"释放之后不再访问"的义务放在用户态驱动上，没有一处说系统会等在途作业做完
//   [参考: ext-src/ms-ddi-gpuva-evict/nc-d3dumddi-pfnd3dddi_freegpuvirtualaddresscb.md:50-52]
//   [参考: ext-src/ms-ddi-gpuva-evict/nc-d3dumddi-pfnd3dddi_evictcb.md:68]，因此要在分页钩子返回之前（这条分页
//   记录报完成之前）让单元看不到旧映射。做法照主线 rk_iommu_zap_lines：对每个用这份影子的单元的每一组 IOMMU，
//   逐个 IOVA 往组内偏移 0x10 写那个 IOVA（RK_MMU_ZAP_ONE_LINE）[参考: ext-src/linux-mainline-video/drivers/iommu/
//   rockchip-iommu.c:366-371]。是否要清由 RkgVidShadZapPick 在引擎的 VidJobLock 内判定：没有在执行的作业时不清，
//   下一次作业开始时整表清 TLB。
// 本段只算：判定、攒批与写序。寄存器写在 vmmu.c（ClearSpan / Put / ClearAll 经 RKG_VID_SHAD.Zap 通知过来），
//   锁在 vdec.c 的引擎队列上。
#define RKG_VID_SHAD_ZAP_MAX      64u     // 一次持锁最多清多少个 IOVA：超过时分批，每批重新取锁、重新判定
#define RKG_VID_SHAD_ZAP_LINE     0x10u   // 组内偏移：写一个 IOVA 清它那一行（主线 RK_MMU_ZAP_ONE_LINE）
                                          //   [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:37]

// 判定结果。取值就是计数数组的下标
#define RKG_VID_SHAD_ZAP_YES      0u      // 清：队首作业用的就是这份影子、单元在运行、组窗口已映射
#define RKG_VID_SHAD_ZAP_IDLE     1u      // 没有在执行的作业：下一次作业开始时整表清 TLB
#define RKG_VID_SHAD_ZAP_OTHER    2u      // 在执行的作业用的不是这份影子
#define RKG_VID_SHAD_ZAP_OFF      3u      // 单元不在运行（下电链清了这个标志，随后关闭分页）
#define RKG_VID_SHAD_ZAP_NOWIN    4u      // 组窗口没有映射
#define RKG_VID_SHAD_ZAP_TOTAL    5u      // 上面五种的数目（计数数组按它定长）

// 要不要清、为什么不清。Key 是这份影子的标识，与作业入队时记下的 ShadPa 同一口径：第 2 版是目录物理地址，
//   VSI 是 PTA 页物理地址。
//   判定次序固定（先判的赢）：Key 为 0 → OTHER；没有在执行的作业 → IDLE；队首作业用的不是这份影子 → OTHER；
//   单元不在运行 → OFF；组窗口没有映射 → NOWIN；否则清
static __inline uint32_t
RkgVidShadZapPick (uint32_t Busy, uint64_t HeadShadPa, uint64_t Key, uint32_t Running, uint32_t HaveWin)
{
  if (Key == 0ull) {
    return RKG_VID_SHAD_ZAP_OTHER;
  }
  if (Busy == 0u) {
    return RKG_VID_SHAD_ZAP_IDLE;
  }
  if (HeadShadPa != Key) {
    return RKG_VID_SHAD_ZAP_OTHER;
  }
  if (Running == 0u) {
    return RKG_VID_SHAD_ZAP_OFF;
  }
  if (HaveWin == 0u) {
    return RKG_VID_SHAD_ZAP_NOWIN;
  }
  return RKG_VID_SHAD_ZAP_YES;
}

// 攒批：清项时把 IOVA 交给它，满 RKG_VID_SHAD_ZAP_MAX 个就是一批；持锁清完这一批再把 Count 清 0 接着收。
//   Iova 存 32 位：影子的 IOVA 都在 4 GiB 以下（一张目录只覆盖 4 GiB），写进寄存器的也是 32 位
typedef struct _RKG_VID_SHAD_ZAP_RUN {
  uint32_t Iova[RKG_VID_SHAD_ZAP_MAX];   // 本批的 IOVA（页首地址）
  uint32_t Count;                        // 本批已收下的个数
} RKG_VID_SHAD_ZAP_RUN;

// 收一个 IOVA（按页首对齐取值）。返回 1 = 这一批满了，调用者现在清这一批；0 = 还可以接着收
static __inline uint32_t
RkgVidShadZapPush (RKG_VID_SHAD_ZAP_RUN *R, uint64_t Va)
{
  if (R->Count >= RKG_VID_SHAD_ZAP_MAX) {
    return 1u;                                     // 防御：调用者没有清就接着收
  }
  R->Iova[R->Count] = (uint32_t)(Va & ~(uint64_t)0xFFFull);
  R->Count++;
  return (R->Count == RKG_VID_SHAD_ZAP_MAX) ? 1u : 0u;
}

// 一批 IOVA 的一笔写：组优先、组内按 IOVA 先后（与主线 rk_iommu_zap_lines 的两个循环同序）。N 从 0 起，
//   共 Bank->Groups × Count 笔；N 越界时 Off 与 Iova 都为 0，调用者不再往下写
typedef struct _RKG_VID_SHAD_ZAP_WR {
  uint32_t Off;      // 窗口内偏移：组基址 + RKG_VID_SHAD_ZAP_LINE
  uint32_t Iova;     // 写进去的 IOVA
} RKG_VID_SHAD_ZAP_WR;

static __inline RKG_VID_SHAD_ZAP_WR
RkgVidShadZapWrite (const RKG_VID_MMU_BANK *Bank, const uint32_t *Iova, uint32_t Count, uint32_t N)
{
  RKG_VID_SHAD_ZAP_WR W;
  uint32_t            Group;
  uint32_t            At;

  W.Off = 0u;
  W.Iova = 0u;
  if (Bank == 0 || Iova == 0 || Count == 0u || Count > RKG_VID_SHAD_ZAP_MAX || Bank->Groups == 0u) {
    return W;
  }
  Group = N / Count;
  At = N % Count;
  if (Group >= (uint32_t)Bank->Groups) {
    return W;
  }
  W.Off = (uint32_t)Bank->Base[Group] + RKG_VID_SHAD_ZAP_LINE;
  W.Iova = Iova[At];
  return W;
}
