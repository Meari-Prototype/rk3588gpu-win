// vidshadhold.h：影子页表扣留链的纯逻辑——登记、按引擎查询、进程销毁时按"影子格式 + 归属键"交出、引擎停下之后摘下。
// 文档：VID-MMU-SHAD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 vmgate.h：不引用 ntddk.h，内核（vmmu.c）与主机单测（test/hosttest_core.c）编同一份；不分配内存、不加锁，
// 链由调用方的锁保护（内核里是 Dev->Vid->VidShadHeldLock）。
//
// 规则（docs\video\iommu\shadow-tables\design.md"扣留与归还"）：
//  - 清队列清掉某个引擎正在执行的队首时登记一项 {引擎、影子格式、归属键、进程号、栅栏号}；同一进程在几个引擎上各有一项，
//    互不影响。链不设上限：两个进程先后被清各占一项。归属键是进程 VM 的 RKG_VM.Seq（全设备单调、不复用）；进程号只进
//    日志——虚拟机的全部进程在宿主上共用 vmmem 的进程号，按它认会把一个来宾的扣留交给另一个来宾的影子。
//  - 影子格式是登记时那个引擎访存用的那一份：vdec0、编码核 0、vdec1 与编码核 1 共用每进程那一份第 2 版，AV1 用 VSI
//    那一份。
//  - 进程销毁时它的每一份影子各自判断：凡是 {这一份的格式、本进程的归属键、还没交出} 的项都取得这一份（不还页），
//    一项都没有才照常还。第 2 版那一份可能同时交给 vdec0、编码核 0、vdec1 与编码核 1 的几项。
//  - 某个引擎的单元停下之后（复位成功、下电关闭分页之后）只摘这个引擎的项。摘下的项拿着的那一份，只有在链上不再有
//    别的项拿着它时才由调用方还页；还有别的引擎的项拿着时这一项只撤掉（Kept 置 1），由最后停下的那个引擎还。
//    共用同一份影子的引擎全部停下之前，单元可能仍在按它访存：厂商驱动在作业结束之后才按需复位单元并下电，作业的映射
//    在这之后才释放 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2025-2031]；设备级
//    挂起与下电同样等作业结束 [参考: mpp_common.c 的挂起与下电等待处]。
#pragma once

#include "rk3588gpu_wddm.h"

#define RKG_VID_HELD_ENG_ALL 0xFFFFFFFFu   // 摘下 / 查询全部引擎（与 video.h 的 RKG_VID_SHAD_ENG_ALL 同值）

// 一份影子页表的格式，也是一个引擎访存用哪一份（引擎描述的 ShadFmt，video_eng.h 的 RKG_VID_ENG_DESC）：vdec0、编码核 0、vdec1 与编码核 1 共用
//   每进程那一份第 2 版，AV1 用 VSI 那一份
#define RKG_VID_HELD_FMT_V2  0u
#define RKG_VID_HELD_FMT_VSI 1u

typedef struct _RKG_VID_SHAD_HELD {
  struct _RKG_VID_SHAD_HELD *Next;
  uint32_t                   EngIx;      // 视频引擎号（0 = vdec0，1 = AV1，2 = 编码核 0，3 = vdec1，4 = 编码核 1）
  uint32_t                   Fmt;        // 这个引擎访存用的影子格式：RKG_VID_HELD_FMT_V2 / _VSI
  uint32_t                   Pid;        // 进程号（只进日志）
  uint64_t                   VmSeq;      // 归属键：进程 VM 的 RKG_VM.Seq
  uint32_t                   Fence;      // 触发扣留的作业的栅栏号（只进日志）
  uint32_t                   Kept;       // 摘下时置：拿着的那一份还有别的项拿着，这一项不还页（只进日志）
  void                      *Shad;       // 交出的那一份影子（vmmu.c 的 RKG_VID_SHAD_VM）；NULL = 进程还没交出
} RKG_VID_SHAD_HELD;

static __inline void
RkgVidHeldPush (RKG_VID_SHAD_HELD **Head, RKG_VID_SHAD_HELD *H)
{
  H->Next = *Head;
  *Head = H;
}

// 引擎 EngIx（或 RKG_VID_HELD_ENG_ALL）上的项数
static __inline uint32_t
RkgVidHeldCountOn (const RKG_VID_SHAD_HELD *Head, uint32_t EngIx)
{
  uint32_t N = 0u;

  for (; Head != 0; Head = Head->Next) {
    if (EngIx == RKG_VID_HELD_ENG_ALL || Head->EngIx == EngIx) {
      N++;
    }
  }
  return N;
}

// 进程销毁时交出一份：凡是 {Fmt, VmSeq, 还没交出} 的项都填上 Shad。返回取得它的项数：非 0 = 交出（调用方不还页），
//   0 = 没被扣留
static __inline uint32_t
RkgVidHeldHandOver (RKG_VID_SHAD_HELD *Head, uint32_t Fmt, uint64_t VmSeq, void *Shad)
{
  uint32_t N = 0u;

  for (; Head != 0; Head = Head->Next) {
    if (Head->Fmt == Fmt && Head->VmSeq == VmSeq && Head->Shad == 0) {
      Head->Shad = Shad;
      N++;
    }
  }
  return N;
}

// 链上拿着 Shad 的项数
static __inline uint32_t
RkgVidHeldRefs (const RKG_VID_SHAD_HELD *Head, const void *Shad)
{
  uint32_t N = 0u;

  for (; Head != 0; Head = Head->Next) {
    if (Shad != 0 && Head->Shad == Shad) {
      N++;
    }
  }
  return N;
}

// 摘下引擎 EngIx（或 RKG_VID_HELD_ENG_ALL）的全部项，按原顺序串成一条链返回；*Taken = 摘下的项数。摘下的项里，
//   拿着的那一份在留下的链上还有项拿着、或在摘下的链里后面还有项拿着时，这一项的 Shad 清空、Kept 置 1：同一份影子
//   只由拿着它的最后一项还一次
static __inline RKG_VID_SHAD_HELD *
RkgVidHeldTake (RKG_VID_SHAD_HELD **Head, uint32_t EngIx, uint32_t *Taken)
{
  RKG_VID_SHAD_HELD  *Out = 0;
  RKG_VID_SHAD_HELD **Tail = &Out;
  RKG_VID_SHAD_HELD **Pp = Head;

  *Taken = 0u;
  while (*Pp != 0) {
    RKG_VID_SHAD_HELD *H = *Pp;

    if (EngIx == RKG_VID_HELD_ENG_ALL || H->EngIx == EngIx) {
      *Pp = H->Next;
      H->Next = 0;
      *Tail = H;
      Tail = &H->Next;
      (*Taken)++;
    } else {
      Pp = &H->Next;
    }
  }
  {
    RKG_VID_SHAD_HELD *H;

    for (H = Out; H != 0; H = H->Next) {
      if (H->Shad != 0 && (RkgVidHeldRefs(*Head, H->Shad) != 0u || RkgVidHeldRefs(H->Next, H->Shad) != 0u)) {
        H->Shad = 0;
        H->Kept = 1u;
      }
    }
  }
  return Out;
}
