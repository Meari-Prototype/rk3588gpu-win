// vopmmu_calc.c：光圈的 IOVA 规划与页表相关的纯函数——规划（基址、恒等窗口）、光圈内的范围与页下标、翻页的首末页
//   核对、恢复分类、接管时发不发强制复位、MAP/UNMAP 的核对与逐页填表。可上屏的缓冲改走 vop_mmu 分页的工作流：本文件
//   只算，不分配也不访问硬件；页表对象的分配与拆放在 vopmmu.c。
//   表项编码、STATUS 的位与 DTE_ADDR 的读回掩码复用视频 IOMMU 的同一份（rk_iommu_v2.h 的 RkgVidMmuEnt、
//   RKG_VID_MMU_ST_*、RKG_VID_MMU_DTE_RD_MASK），依据见 docs/video/iommu/rk-iommu/design.md 的"表项编码"与
//   "打开分页"；规划与两个分类的规则见 docs/kmd/memory/scanout-segment/design.md。
//   本文件不包含 rk3588gpu.h/ntddk.h，才能进主机单测 test/run-core.ps1 的 hosttest_core。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "vopmmu.h"
#include "rk_iommu_v2.h"  // RkgVidMmuEnt、RKG_VID_MMU_ST_PAGING/ST_FAULT、RKG_VID_MMU_DTE_RD_MASK 与执行器（经它带入）

// 三个候选的基址按次序取第一个合格的
static const uint64_t RkgVopMmuBaseCandidate[3] = {
  RKG_VOPMMU_APERTURE_BASE_MIN, RKG_VOPMMU_APERTURE_BASE_MID, RKG_VOPMMU_APERTURE_BASE_HIGH
};

// 算规划。恒等窗口的目录项按 4 MiB 取整：头一项是 FwScanPa >> 22，末一项是 (末尾 - 1) >> 22。窗口与驱动自管区
//   [0, RKG_VOPMMU_SELF_SIZE) 重叠时不建恒等窗口：那些 IOVA 由光标、3D 表与蓝屏缓冲占用，恒等映射会盖掉它们。
//   FwScanPa 为 0 或长度 0 同样不建。窗口越过 4 GiB 时不建：VOP2 的 MST 是 32 位，固件帧缓冲必定在 4 GiB 以下，
//   越过说明读数不可用（同接管对 FwScanPa 的核对）。
uint32_t
RkgVopMmuCalcPlan (uint64_t FwScanPa, uint64_t FwLen, RKG_VOPMMU_PLAN *Plan)
{
  uint64_t End = 0;
  uint64_t First = 0;
  uint64_t Last = 0;
  uint32_t Identity = 0;
  uint32_t N;

  if (Plan == NULL) {
    return 0;
  }
  Plan->ApertureSize = RKG_VOPMMU_APERTURE_SIZE;
  Plan->AperturePages = RKG_VOPMMU_APERTURE_PAGES;
  Plan->ApertureTables = RKG_VOPMMU_APERTURE_TABLES;
  Plan->FwScanPa = FwScanPa;
  Plan->FwLen = FwLen;
  Plan->Identity = 0;
  Plan->IdDirFirst = 0;
  Plan->IdDirLast = 0;

  if (FwScanPa != 0 && FwLen != 0 && FwScanPa < (1ull << 32) && FwLen <= (1ull << 32) - FwScanPa) {
    End = FwScanPa + FwLen;
    First = FwScanPa >> 22;                    // 目录项 = 4 MiB
    Last = (End - 1) >> 22;
    if (FwScanPa >= RKG_VOPMMU_SELF_BASE + RKG_VOPMMU_SELF_SIZE) {
      Identity = 1;                            // 窗口整个在自管区之上：可以恒等映射
    }
    if (Identity != 0) {
      Plan->Identity = 1;
      Plan->IdDirFirst = (uint32_t)First;
      Plan->IdDirLast = (uint32_t)Last;
    }
  }

  // 第一个与恒等窗口不相交的候选。窗口在上、候选在下或反过来都不相交。
  for (N = 0; N < 3; N++) {
    uint64_t C = RkgVopMmuBaseCandidate[N];

    if (Identity != 0 && FwScanPa < C + RKG_VOPMMU_APERTURE_SIZE && C < End) {
      continue;
    }
    Plan->ApertureBase = C;
    Plan->ApertureDirFirst = (uint32_t)(C >> 22);
    return 1;
  }

  // 三个候选都被占到（固件窗口不超过 48 MiB，正常不会出现）：填第一个候选，由调用者放弃建表
  Plan->ApertureBase = RKG_VOPMMU_APERTURE_BASE_MIN;
  Plan->ApertureDirFirst = (uint32_t)(RKG_VOPMMU_APERTURE_BASE_MIN >> 22);
  Plan->Identity = 0;
  return 0;
}

// 页表项：有效、可读、可写。VID_MMU_ENT_VALID/READ/WRITE 的取值见 rk_iommu_v2.h（1、2、4），与视频 IOMMU 的
//   表项同一套。
uint32_t
RkgVopMmuCalcEnt (uint64_t Pa)
{
  return (uint32_t)RkgVidMmuEnt(Pa, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE);
}

// 目录项：只要有效位。
uint32_t
RkgVopMmuCalcDirEnt (uint64_t Pa)
{
  return (uint32_t)RkgVidMmuEnt(Pa, RKG_VID_MMU_ENT_VALID);
}

// 光圈内的范围。用 64 位相加避免 OffsetInPages + Pages 回绕成小值通过核对。
uint32_t
RkgVopMmuCalcApertureRange (uint32_t OffsetInPages, uint32_t Pages)
{
  if (Pages == 0) {
    return 0;
  }
  return ((uint64_t)OffsetInPages + (uint64_t)Pages <= (uint64_t)RKG_VOPMMU_APERTURE_PAGES) ? 1u : 0u;
}

// 第 OffsetInPages + Page 页的目录项、页表下标与 IOVA。索引从光圈基址的目录项起算；跨页表页时目录项加一、页表
//   下标返回 0（4K 一帧 8100 页，起点不对齐 4 MiB 时头尾各落在一张表的两端）。
void
RkgVopMmuCalcPageIdx (const RKG_VOPMMU_PLAN *Plan, uint32_t OffsetInPages, uint32_t Page,
                      uint32_t *Dir, uint32_t *Pte, uint64_t *Iova)
{
  uint32_t Idx = OffsetInPages + Page;

  *Dir = Plan->ApertureDirFirst + Idx / RKG_VOPMMU_PT_ENTRIES;
  *Pte = Idx % RKG_VOPMMU_PT_ENTRIES;
  *Iova = Plan->ApertureBase + (uint64_t)Idx * RKG_VOPMMU_PAGE_SIZE;
}

// 一段地址落在哪一段自管区间的核对：整段都要在那一段里，跨出段尾的不算。五段互不重叠，按光标、
//   第一个口、第二个口的 3D 表、写回的取帧缓冲、蓝屏缓冲依次判。
uint32_t
RkgVopMmuCalcSelfInterval (uint64_t Iova, uint32_t Bytes)
{
  uint64_t End;

  if (Bytes == 0u) {
    return RKG_VOPMMU_SELF_NONE;
  }
  End = Iova + (uint64_t)Bytes;
  if (End < Iova) {
    return RKG_VOPMMU_SELF_NONE;                 // 越过 64 位整数：整段不算在任何区间里
  }
  if (Iova >= (uint64_t)RKG_VOPMMU_CURSOR_BASE &&
      End <= (uint64_t)RKG_VOPMMU_CURSOR_BASE + RKG_VOPMMU_CURSOR_SIZE) {
    return RKG_VOPMMU_SELF_CURSOR;
  }
  if (Iova >= (uint64_t)RKG_VOPMMU_LUT0_IOVA && End <= (uint64_t)RKG_VOPMMU_LUT0_IOVA + RKG_VOPMMU_LUT_WIN) {
    return RKG_VOPMMU_SELF_LUT0;
  }
  if (Iova >= (uint64_t)RKG_VOPMMU_LUT1_IOVA &&
      End <= (uint64_t)RKG_VOPMMU_LUT_BASE + RKG_VOPMMU_LUT_SIZE) {
    return RKG_VOPMMU_SELF_LUT1;
  }
  if (Iova >= (uint64_t)RKG_VOPMMU_WB_BASE && End <= (uint64_t)RKG_VOPMMU_WB_BASE + RKG_VOPMMU_WB_SIZE) {
    return RKG_VOPMMU_SELF_WB;                   // 写回的取帧缓冲：[0x00800000, 0x01000000)，8 MiB
  }
  if (Iova >= (uint64_t)RKG_VOPMMU_BS_BASE && End <= (uint64_t)RKG_VOPMMU_BS_BASE + RKG_VOPMMU_BS_MAX) {
    return RKG_VOPMMU_SELF_BS;                   // 蓝屏缓冲：[0x01000000, 0x04000000)，最多 48 MiB
  }
  return RKG_VOPMMU_SELF_NONE;
}

// 翻页的地址核对。首页与末页的表项都要求有效且不等于哑页：撤下之后表项指向 VidMm 给的哑页，这时写扫描地址会扫到
//   哑页内容；表项为 0（无效）说明这一段从来没映射过，同样拒绝。
uint32_t
RkgVopMmuCalcScanCheck (const RKG_VOPMMU_PLAN *Plan, uint64_t Addr, uint64_t Len,
                        uint32_t FirstEnt, uint32_t LastEnt, uint64_t DummyPa)
{
  uint64_t Off;

  if (Plan == NULL || Len == 0 || Addr < Plan->ApertureBase) {
    return RKG_VOPMMU_SCAN_RANGE;
  }
  Off = Addr - Plan->ApertureBase;
  if (Off >= (uint64_t)Plan->ApertureSize || Len > (uint64_t)Plan->ApertureSize - Off) {
    return RKG_VOPMMU_SCAN_RANGE;              // 起点在光圈尾之后，或整面越过光圈尾
  }
  if ((FirstEnt & RKG_VID_MMU_ENT_VALID) == 0u || RkgVidMmuEntPa(FirstEnt) == DummyPa) {
    return RKG_VOPMMU_SCAN_DUMMY;
  }
  if ((LastEnt & RKG_VID_MMU_ENT_VALID) == 0u || RkgVidMmuEntPa(LastEnt) == DummyPa) {
    return RKG_VOPMMU_SCAN_DUMMY;
  }
  return RKG_VOPMMU_SCAN_OK;
}

// 一组恢复时的动作。DTE_ADDR 只保存写入值的 [31:4]（RKG_VID_MMU_DTE_RD_MASK），所以与目录地址按同一编码比较这几位：
//   直接比较物理地址会把编码在 [11:8]、[7:4] 的高位当成地址位。
uint32_t
RkgVopMmuCalcRestore (uint32_t Status, uint32_t DteAddr, uint64_t DirPa)
{
  uint32_t Want = RkgVidMmuEnt(DirPa, 0u) & RKG_VID_MMU_DTE_RD_MASK;

  if ((Status & RKG_VID_MMU_ST_PAGING) == 0u) {
    return RKG_VOPMMU_RESTORE_OPEN;
  }
  return ((DteAddr & RKG_VID_MMU_DTE_RD_MASK) == Want) ? RKG_VOPMMU_RESTORE_KEEP :
                                                        RKG_VOPMMU_RESTORE_SWITCH;
}

// 接管时的强制复位。两组都是固件交来的复位值（DTE_ADDR 0、分页位与页错误位 0）时不发：VOP2 此刻正在扫固件帧
//   缓冲，复位只会得到同样的状态，厂商对没有 rockchip,disable-mmu-reset 的节点也在第一次打开时跳过
//   （disable-first-mmu-reset）。任何一组有分页或残留页错误时发，残留页错误的组会忽略进入停顿的命令。
uint32_t
RkgVopMmuCalcForceReset (uint32_t Status0, uint32_t Dte0, uint32_t Status1, uint32_t Dte1)
{
  if (Dte0 != 0u || Dte1 != 0u) {
    return 1;
  }
  if (((Status0 | Status1) & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) != 0u) {
    return 1;
  }
  return 0;
}

// =====================================================================================================================
// 光圈的映射与撤下（"上屏"第 1～6 步与"换下"第 2～3 步）
// =====================================================================================================================
// 先核对后写：段号、光圈内的范围、MDL 的范围、哑页都通过才动 Sink，任何一条不满足时一个表项也不写。核对次序固定
//   （段号 → 范围 → MDL 或哑页 → 表），日志按这个次序写原因。
// 只看表在不在，不看就绪：显示引擎复位期间分页关着、就绪为 0，但表还在，复位之后按同一张表重新打开分页。VidMm 在这
//   段时间里仍然发 MAP/UNMAP，并且认为它们已经生效（BuildPagingBuffer 只能回"缓冲不够"一类的失败），漏写的表项会让
//   复位之后的光圈与 VidMm 的记录对不上。表项写在内存里，分页关着时不读，重新打开分页的步骤表会清 TLB。
// 表项的编码与页下标复用上面的 RkgVopMmuCalcEnt 与 RkgVopMmuCalcPageIdx：一段可以跨页表页，按页换算。
uint32_t
RkgVopMmuCalcApWrite (const RKG_VOPMMU_PLAN *Plan, uint32_t Built, const RKG_VOPMMU_APREQ *Req,
                      const RKG_VOPMMU_PA_SRC *Pa, const RKG_VOPMMU_PTE_SINK *Sink)
{
  uint32_t Page;
  uint32_t Dir;
  uint32_t Pte;
  uint64_t Iova;

  if (Plan == NULL || Req == NULL || Sink == NULL || Sink->Set == NULL) {
    return RKG_VOPMMU_AP_NOTREADY;             // 不该走到：调用者先取证规划与回调
  }
  if (Req->SegmentId != RKG_VOPMMU_SEG_APERTURE) {
    return RKG_VOPMMU_AP_SEG;
  }
  if (Req->NumberOfPages == 0u || Req->NumberOfPages > (uint64_t)RKG_VOPMMU_APERTURE_PAGES ||
      Req->OffsetInPages > (uint64_t)RKG_VOPMMU_APERTURE_PAGES - Req->NumberOfPages) {
    return RKG_VOPMMU_AP_RANGE;                // 用减法比加法：OffsetInPages + NumberOfPages 不回绕
  }
  if (Req->Map != 0u) {
    if (Req->HaveMdl == 0u || Pa == NULL || Pa->Get == NULL ||
        Req->NumberOfPages > (uint64_t)0xFFFFFFFFu - (uint64_t)Req->MdlOffset ||
        (uint64_t)Req->MdlOffset + Req->NumberOfPages > Req->MdlPages) {
      return RKG_VOPMMU_AP_MDL;                // 读 PFN 数组越界的请求一律拒绝，不访问内存
    }
  } else {
    if (Req->DummyPa == 0u || (Req->DummyPa & (RKG_VOPMMU_PAGE_SIZE - 1u)) != 0u) {
      return RKG_VOPMMU_AP_DUMMY;              // 无效的哑页写进去会让 VOP2 报页错误；不写
    }
  }
  if (Built == 0u) {
    return RKG_VOPMMU_AP_NOTREADY;
  }

  for (Page = 0u; Page < (uint32_t)Req->NumberOfPages; Page++) {
    RkgVopMmuCalcPageIdx(Plan, (uint32_t)Req->OffsetInPages, Page, &Dir, &Pte, &Iova);
    if (Req->Map != 0u) {
      Sink->Set(Sink->Ctx, Dir, Pte, RkgVopMmuCalcEnt(Pa->Get(Pa->Ctx, Req->MdlOffset + Page)));
    } else {
      Sink->Set(Sink->Ctx, Dir, Pte, RkgVopMmuCalcEnt(Req->DummyPa));
    }
  }
  return RKG_VOPMMU_AP_OK;
}

// =====================================================================================================================
// 生命周期：接管、停机交回与休眠恢复的次序
// =====================================================================================================================
// 次序是纯函数的输出，驱动侧只按它逐条执行；单测核对两组读数下的次序（能恒等 / 不能恒等、发 / 不发强制复位）。
// 三条不变量：
//   * 表先于打开分页：分页打开的那一刻 VOP2 读到的每个地址都要在表里（恒等窗口或自管区的表项）；
//   * 恒等不了时关第一个口桌面窗口排在打开分页之前：窗口关着不读任何缓冲，画面是背景色；
//   * 认领标志先于两组 INT_MASK 写 3（同视频"屏蔽与标志的先后"）：标志置起之前 ISR 不读写寄存器，而打开分页的表
//     已把两组 INT_MASK 写成 0。
uint32_t
RkgVopMmuCalcTakeoverOrder (uint32_t Identity, uint32_t ForceReset, uint32_t *Steps, uint32_t Max)
{
  uint32_t N = 0u;

  if (Steps == NULL || Max < RKG_VOPMMU_TAKEOVER_MAX) {
    return 0u;
  }
  Steps[N++] = RKG_VOPMMU_TAKEOVER_PROBE;
  Steps[N++] = RKG_VOPMMU_TAKEOVER_TABLE;
  if (Identity == 0u) {
    Steps[N++] = RKG_VOPMMU_TAKEOVER_CLOSE_DESK;
  }
  if (ForceReset != 0u) {
    Steps[N++] = RKG_VOPMMU_TAKEOVER_RESET;
  }
  Steps[N++] = RKG_VOPMMU_TAKEOVER_PAGING;
  Steps[N++] = RKG_VOPMMU_TAKEOVER_CLAIM;
  Steps[N++] = RKG_VOPMMU_TAKEOVER_UNMASK;
  Steps[N++] = RKG_VOPMMU_TAKEOVER_READY;
  Steps[N++] = RKG_VOPMMU_TAKEOVER_DESK;
  Steps[N++] = RKG_VOPMMU_TAKEOVER_CURSOR;
  return N;
}

// 交回核对：每个还开着的窗口的整面都要在恒等窗口里。恒等窗口按目录项取整，所以范围的末界是 (IdDirLast + 1) << 22；
// 长度 0 表示不知道，只查起点。没有恒等窗口时，任何开着的窗口都不通过：分页一关，它按物理地址读，而分页还开着时
// 那个地址没有恒等表项。
uint32_t
RkgVopMmuCalcHandbackCheck (const RKG_VOPMMU_PLAN *Plan, const RKG_VOPMMU_FW_WIN *Win, uint32_t Count, uint32_t *Bad)
{
  uint64_t First;
  uint64_t End;
  uint64_t Last;
  uint32_t I;

  if (Bad != NULL) {
    *Bad = 0u;
  }
  if (Plan == NULL || Win == NULL) {
    return 0u;
  }
  First = 0u;
  End = 0u;
  if (Plan->Identity != 0u) {
    First = (uint64_t)Plan->IdDirFirst << 22;
    End = ((uint64_t)Plan->IdDirLast + 1u) << 22;
  }
  for (I = 0u; I < Count; I++) {
    if (Win[I].On == 0u) {
      continue;                                // 窗口关着：VOP2 不读它，地址是什么都不管
    }
    if (Plan->Identity == 0u || Win[I].Pa < First) {
      if (Bad != NULL) {
        *Bad = I;
      }
      return 0u;
    }
    Last = (Win[I].Len == 0u) ? Win[I].Pa : (Win[I].Pa + Win[I].Len - 1u);
    if (Last < Win[I].Pa || Last >= End) {     // Last < Pa：整面越过 64 位整数，同样不通过
      if (Bad != NULL) {
        *Bad = I;
      }
      return 0u;
    }
  }
  return 1u;
}

// 休眠恢复的计划。逐组分类；第一个口那个窗口的处置按它与光圈、自管区、恒等窗口的关系定。补恒等窗口的范围按目录项
// 取整（4 MiB）。窗口长度 0（几何不知道）时按"关窗口"处理：补一页等于没补，剩下的部分照样没有表项。
uint32_t
RkgVopMmuCalcResume (const RKG_VOPMMU_PLAN *Plan, uint64_t DirPa, uint32_t Status0, uint32_t Dte0, uint32_t Status1,
                     uint32_t Dte1, uint64_t Port0Pa, uint64_t Port0Len, RKG_VOPMMU_RESUME *Out)
{
  uint64_t ApertureEnd;
  uint64_t End;
  uint64_t First;
  uint64_t Last;
  uint64_t Len;

  if (Plan == NULL || Out == NULL) {
    return 0u;
  }
  Out->Action[0] = RkgVopMmuCalcRestore(Status0, Dte0, DirPa);
  Out->Action[1] = RkgVopMmuCalcRestore(Status1, Dte1, DirPa);
  Out->Fw = RKG_VOPMMU_FW_INSIDE;
  Out->FwPa = Port0Pa;
  Out->FwLen = Port0Len;
  Out->IdDirFirst = 0u;
  Out->IdDirLast = 0u;
  if (Port0Pa == 0u) {
    return 1u;                                 // 没有接管或窗口关着：没有要安排地址的窗口
  }
  if (Port0Len == 0u) {
    Out->Fw = RKG_VOPMMU_FW_CLOSE;             // 不知道它扫多长：补不全，只能先关窗口
    return 1u;
  }
  Len = Port0Len;
  if (Port0Pa + Len < Port0Pa) {
    Out->Fw = RKG_VOPMMU_FW_CLOSE;             // 越过 64 位整数：不可能恒等映射这一段
    return 1u;
  }
  End = Port0Pa + Len;
  // 已在恒等窗口里：VOP2 现在读的就是 IOVA = 物理地址的那一段，打开或换目录之后照样可读
  if (Plan->Identity != 0u) {
    First = (uint64_t)Plan->IdDirFirst << 22;
    Last = ((uint64_t)Plan->IdDirLast + 1u) << 22;
    if (Port0Pa >= First && End <= Last) {
      Out->Fw = RKG_VOPMMU_FW_INSIDE;
      return 1u;
    }
  }
  // 与光圈或自管区重叠：补恒等表项会盖掉光圈的表项（VidMm 管的那一段），只能先关窗口
  ApertureEnd = Plan->ApertureBase + (uint64_t)Plan->ApertureSize;
  if (Port0Pa < ApertureEnd && Plan->ApertureBase < End) {
    Out->Fw = RKG_VOPMMU_FW_CLOSE;
    return 1u;
  }
  // 自管区在 [0, 64 MiB)；目录只有 1024 项，IOVA 空间到 4 GiB 为止——越过 4 GiB 的窗口没有目录项可放
  if (Port0Pa < (uint64_t)RKG_VOPMMU_SELF_SIZE || End > (uint64_t)0x100000000ull) {
    Out->Fw = RKG_VOPMMU_FW_CLOSE;
    return 1u;
  }
  Out->Fw = RKG_VOPMMU_FW_ADD;
  Out->IdDirFirst = (uint32_t)(Port0Pa >> 22);
  Out->IdDirLast = (uint32_t)((End - 1u) >> 22);
  return 1u;
}

// 恢复的步骤：先安排第一个口读的地址，再逐组写，最后重写桌面。KEEP 的组不写（"休眠恢复"第 1 步）。
uint32_t
RkgVopMmuCalcResumeOrder (const RKG_VOPMMU_RESUME *In, uint32_t *Steps, uint32_t Max)
{
  uint32_t N = 0u;
  uint32_t G;

  if (In == NULL || Steps == NULL) {
    return 0u;
  }
  if (In->Fw == RKG_VOPMMU_FW_ADD || In->Fw == RKG_VOPMMU_FW_CLOSE) {
    if (Max < 1u) {
      return 0u;
    }
    Steps[N++] = RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_FW, 0u);
  }
  for (G = 0u; G < RKG_VOPMMU_GROUP_COUNT; G++) {
    uint32_t Kind;

    if (In->Action[G] == RKG_VOPMMU_RESTORE_KEEP) {
      continue;
    }
    Kind = (In->Action[G] == RKG_VOPMMU_RESTORE_SWITCH) ? RKG_VOPMMU_RSTEP_SWITCH : RKG_VOPMMU_RSTEP_OPEN;
    if (N >= Max) {
      return 0u;
    }
    Steps[N++] = RkgVopMmuCalcRStep(Kind, G);
  }
  if (N >= Max) {
    return 0u;
  }
  Steps[N++] = RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_DESK, 0u);
  return N;
}

// =====================================================================================================================
// 步骤表与执行器：VOP 的 Bank（复用视频 IOMMU 的三张表，设计选择"复用视频的第 2 版 IOMMU 步骤表"）
// =====================================================================================================================
// 一份 Bank：VOP 的两组在窗口内 +0x000 与 +0x100，寄存器组 RKG_VID_SP_VOP_MMU，AUTO_GATING 只写不核。ForceReset 在
//   打开入口按调用者给的值填，不放在这一份里：接管时按读回决定，恢复时按逐组的恢复分类决定。
static const RKG_VID_MMU_BANK RkgVopMmuBank = { RkgVopMmuGroupBase, RKG_VID_SP_VOP_MMU, RKG_VOPMMU_GROUP_COUNT, 0u, 1u };

// 把两组的 AUTO_GATING bit1 置 1（读改写，保留 bit0 自动门控与 bit31）。返回置过的组数。
static uint32_t
RkgVopMmuCalcSetCfgMode (const RKG_VID_SEQ_CB *Cb, void *Ctx)
{
  uint32_t Group;
  uint32_t V;
  uint32_t Set = 0u;

  for (Group = 0u; Group < RKG_VOPMMU_GROUP_COUNT; Group++) {
    uint32_t         Off = RkgVopMmuGroupBase[Group] + RKG_VID_MMU_AUTO_GATING;
    RKG_VID_SEQ_STEP Step = { 7u, RKG_VID_SEQ_WRITE, RKG_VID_SP_VOP_MMU, 0u, Off, 0u, 0u, 0u, 0u };

    V = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Off);
    if ((V & RKG_VID_MMU_GATE_B1) != 0u) {
      continue;                                // 这一组的配置已经是立即生效
    }
    Step.Val = V | RKG_VID_MMU_GATE_B1;
    if (Cb->BeforeWr != NULL) {
      Cb->BeforeWr(Ctx, &Step);                // 这一笔不在步骤表里，写前的 'D' 行由这里补（寄存器同第 7 步）
    }
    Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, Off, Step.Val);
    Set++;
  }
  return Set;
}

uint32_t
RkgVopMmuPagingOnCb (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t ForceReset, uint32_t Dte, RKG_VID_MMU_RUN *Run,
                   uint32_t *CfgModeSet)
{
  RKG_VID_MMU_BANK Bank = RkgVopMmuBank;
  uint32_t         Set;
  uint32_t         Res;

  if (CfgModeSet != NULL) {
    *CfgModeSet = 0u;
  }
  Bank.ForceReset = (ForceReset != 0u) ? 1u : 0u;
  Res = RkgVidMmuOnRunBank(Cb, Ctx, &Bank, Dte, Run);
  if (Res == RKG_VID_MMU_OK) {
    return Res;
  }
  if (Run->Seq.Step != 8u) {
    return Res;
  }
  // 第 8 步等不到分页位：mmu_cfg_mode 为 0 时配置要等某个 VP 的帧起点才生效。把两组的 bit1 置 1
  //   之后重试一趟；重试不再强制复位（第一趟可能已经打开了组 0，复位会把它清掉）。
  Set = RkgVopMmuCalcSetCfgMode(Cb, Ctx);
  if (Set == 0u) {
    return Res;                                // 两组的 bit1 本来就是 1：重试没有意义
  }
  if (CfgModeSet != NULL) {
    *CfgModeSet = 1u;
  }
  Bank.ForceReset = 0u;
  return RkgVidMmuOnRunBank(Cb, Ctx, &Bank, Dte, Run);
}

uint32_t
RkgVopMmuPagingOffCb (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_MMU_RUN *Run)
{
  return RkgVidMmuOffRunBank(Cb, Ctx, &RkgVopMmuBank, Run);
}

static void
RkgVopMmuStopPushCmd (RKG_VOPMMU_STOP_PLAN *P, uint32_t Group, uint32_t Stage, uint32_t Cmd)
{
  if (P->CmdCount >= RKG_VOPMMU_STOP_CMD_MAX) {
    return;
  }
  P->Cmd[P->CmdCount].Group = (uint8_t)Group;
  P->Cmd[P->CmdCount].Stage = (uint8_t)Stage;
  P->Cmd[P->CmdCount].Cmd = (uint8_t)Cmd;
  P->Cmd[P->CmdCount].Pad = 0u;
  P->CmdCount++;
}

static uint32_t
RkgVopMmuClassifyStopGroup (uint32_t St)
{
  if ((St & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) == 0u) {
    return RKG_VOPMMU_SGRP_NONE;
  }
  if ((St & RKG_VID_MMU_ST_FAULT) != 0u) {
    return RKG_VOPMMU_SGRP_FAULT;
  }
  return RKG_VOPMMU_SGRP_NORMAL;
}

// 排空：一组排空结果的清零（本文件不依赖 RtlZeroMemory）。
static void
RkgVopMmuDrainReset (RKG_VOPMMU_DRAIN_RUN *R)
{
  R->Drained = 0u;
  R->ReplayPending = 0u;
  R->Rounds = 0u;
  R->Writes = 0u;
  R->Stuck = 0u;
  R->Status = 0u;
  R->LastIova = 0u;
}

// 排空一轮写哪一项（vopmmu.h 的"排空"一节）：页错误位为 1 时按出错地址算目录项与页表内下标；目录项无效就把整块
//   4 MiB 指到哑页表，目录项有效而页表项无效就把这一页指到驱动哑页，两个都有效时不写表。要写的表项值没有有效位时
//   同样不写（没有哑页表，写了等于留一个无效表项，命令 5 之后还是同一笔页错误）。
uint32_t
RkgVopMmuCalcDrainPlan (uint32_t Status, uint64_t FaultAddr, uint32_t DirEnt, uint32_t PteEnt,
                        uint32_t DummyPtEnt, uint32_t DummyPteEnt, RKG_VOPMMU_DRAIN_PLAN *Out)
{
  RKG_VOPMMU_DRAIN_PLAN Local;
  RKG_VOPMMU_DRAIN_PLAN *P = (Out != NULL) ? Out : &Local;
  uint32_t               Dir;
  uint32_t               Pte;

  P->Act = RKG_VOPMMU_DRAIN_NONE;
  P->Dir = 0u;
  P->Pte = 0u;
  P->Ent = 0u;
  if ((Status & RKG_VID_MMU_ST_FAULT) == 0u) {
    return RKG_VOPMMU_DRAIN_NONE;
  }
  RkgVopMmuCalcIdxOf(FaultAddr, &Dir, &Pte);
  P->Dir = Dir & (RKG_VOPMMU_DIR_ENTRIES - 1u);
  P->Pte = Pte;
  if ((DirEnt & RKG_VOPMMU_ENT_VALID) == 0u) {
    if ((DummyPtEnt & RKG_VOPMMU_ENT_VALID) != 0u) {
      P->Act = RKG_VOPMMU_DRAIN_DIR;
      P->Ent = DummyPtEnt;
    }
    return P->Act;
  }
  if ((PteEnt & RKG_VOPMMU_ENT_VALID) == 0u && (DummyPteEnt & RKG_VOPMMU_ENT_VALID) != 0u) {
    P->Act = RKG_VOPMMU_DRAIN_PTE;
    P->Ent = DummyPteEnt;
  }
  return P->Act;
}

// ISR 的排空判定（vopmmu.h 的"排空"一节）：只在出错地址落在所有已映射区间之外（目录项无效的区间）时写目录项，
//   已经有页表的那一块不访问（写了会盖掉别人的映射）。光圈、自管区与恒等窗口的表项由 MAP/UNMAP 与自管区建表写，它们
//   持 `vop_mmu` 互斥体，ISR 不持——按区间判定把两者分开，同一个目录项不会有两个写者。
uint32_t
RkgVopMmuCalcIsrDrain (const RKG_VOPMMU_PLAN *Plan, uint64_t Iova, uint32_t DirEnt, uint32_t DummyPtEnt,
                       RKG_VOPMMU_DRAIN_PLAN *Out)
{
  RKG_VOPMMU_DRAIN_PLAN Local;
  RKG_VOPMMU_DRAIN_PLAN *P = (Out != NULL) ? Out : &Local;
  uint32_t               Dir;
  uint32_t               Pte;

  P->Act = RKG_VOPMMU_DRAIN_NONE;
  P->Dir = 0u;
  P->Pte = 0u;
  P->Ent = 0u;
  if (Plan == NULL || RkgVopMmuCalcInterval(Plan, Iova) != RKG_VOPMMU_IV_OTHER) {
    return 0u;
  }
  if ((DirEnt & RKG_VOPMMU_ENT_VALID) != 0u || (DummyPtEnt & RKG_VOPMMU_ENT_VALID) == 0u) {
    return 0u;
  }
  RkgVopMmuCalcIdxOf(Iova, &Dir, &Pte);
  P->Act = RKG_VOPMMU_DRAIN_DIR;
  P->Dir = Dir & (RKG_VOPMMU_DIR_ENTRIES - 1u);
  P->Pte = Pte;
  P->Ent = DummyPtEnt;
  return 1u;
}

// 排空一组（交回路径）：页错误位为 1 时写表项（RkgVopMmuCalcDrainPlan）、清整表、发命令 5，再轮询"页错误位为 0 且
//   重放缓冲为空"；仍出错时看 PAGE_FAULT_ADDR 变没变，变了才做下一轮，最多 RKG_VOPMMU_DRAIN_ROUNDS 轮。命令 5 一定
//   在写表之后：硬件重放的那笔读要读到新表项。不分配、不取锁、不写日志（只用调用者的回调与 Cb->DelayUs）。
// 结局三种：Drained 为 1（页错误清、重放缓冲空）；ReplayPending 为 1（页错误已清、重放缓冲仍不空，这一组已不带页错误，
//   调用者按无页错误关闭分页、不强制复位）；两者都为 0（仍在页错误态：同一地址不再变，或做满上限）。
uint32_t
RkgVopMmuDrainGroup (const RKG_VID_SEQ_CB *Cb, void *Ctx, const RKG_VOPMMU_MEM *Mem, uint32_t Group,
                     RKG_VOPMMU_DRAIN_RUN *Out)
{
  RKG_VOPMMU_DRAIN_RUN   Local;
  RKG_VOPMMU_DRAIN_RUN  *R = (Out != NULL) ? Out : &Local;
  RKG_VOPMMU_DRAIN_PLAN  D;
  uint32_t               Base;
  uint32_t               Round;
  uint32_t               Poll;
  uint32_t               St;
  uint32_t               DirEnt;
  uint32_t               PteEnt;
  uint64_t               Addr;
  uint64_t               Next;

  RkgVopMmuDrainReset(R);
  if (Cb == NULL || Cb->Rd == NULL || Cb->Wr == NULL || Mem == NULL || Mem->RdDir == NULL || Mem->WrDir == NULL ||
      Mem->RdPte == NULL || Mem->WrPte == NULL || Group >= RKG_VOPMMU_GROUP_COUNT) {
    return 0u;
  }
  Base = RkgVopMmuGroupBase[Group];
  for (Round = 1u; Round <= RKG_VOPMMU_DRAIN_ROUNDS; Round++) {
    St = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_STATUS);
    if ((St & RKG_VID_MMU_ST_FAULT) == 0u) {
      R->Drained = ((St & RKG_VOPMMU_ST_REPLAY_EMPTY) != 0u) ? 1u : 0u;
      R->ReplayPending = (R->Drained == 0u) ? 1u : 0u;   // 页错误已清、重放缓冲未空：另记一种结局
      R->Status = St;
      break;
    }
    R->Rounds = Round;
    Addr = (uint64_t)Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_PAGE_FAULT);
    R->LastIova = Addr;
    R->Status = St;
    RkgVopMmuCalcIdxOf(Addr, &D.Dir, &D.Pte);
    DirEnt = Mem->RdDir(Mem->Ctx, D.Dir & (RKG_VOPMMU_DIR_ENTRIES - 1u));
    PteEnt = ((DirEnt & RKG_VOPMMU_ENT_VALID) != 0u) ? Mem->RdPte(Mem->Ctx, D.Dir & (RKG_VOPMMU_DIR_ENTRIES - 1u), D.Pte)
                                                    : 0u;
    (void)RkgVopMmuCalcDrainPlan(St, Addr, DirEnt, PteEnt, Mem->DummyPtEnt, Mem->DummyPteEnt, &D);
    if (D.Act == RKG_VOPMMU_DRAIN_DIR) {
      Mem->WrDir(Mem->Ctx, D.Dir, D.Ent);
      R->Writes++;
    } else if (D.Act == RKG_VOPMMU_DRAIN_PTE) {
      Mem->WrPte(Mem->Ctx, D.Dir, D.Pte, D.Ent);
      R->Writes++;
    }
    Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP);
    Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FLT_DONE);
    St = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_STATUS);
    for (Poll = 0u; Poll < RKG_VOPMMU_DRAIN_POLLS; Poll++) {
      if ((St & RKG_VID_MMU_ST_FAULT) == 0u && (St & RKG_VOPMMU_ST_REPLAY_EMPTY) != 0u) {
        break;
      }
      if (Cb->DelayUs != NULL) {
        Cb->DelayUs(Ctx, RKG_VOPMMU_DRAIN_POLL_US);
      }
      St = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_STATUS);
    }
    R->Status = St;
    if ((St & RKG_VID_MMU_ST_FAULT) == 0u) {
      R->Drained = ((St & RKG_VOPMMU_ST_REPLAY_EMPTY) != 0u) ? 1u : 0u;
      R->ReplayPending = (R->Drained == 0u) ? 1u : 0u;   // 同上：页错误已清、重放缓冲未空
      break;
    }
    Next = (uint64_t)Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_PAGE_FAULT);
    R->LastIova = Next;
    if (Next == Addr) {
      R->Stuck = 1u;                          // 同一笔读再出错：表项写了也还是它，再做一轮没有意义
      break;
    }
  }
  return R->Drained;
}

// ---- 交还记录的打包、解包与选用（跨驱动映像重载的那份存储用；纯代码） ------------------------------------------------
// 逐字节按下表写，与结构体的对齐和填充无关（同一种格式在任何编译选项下都一样）：
//   +0 标识、+4 版本、+8 长度、+12 Have、+16 强制复位掩码、+20 组 0 的 STATUS、+24 组 1 的 STATUS、+28 出错组、
//   +32 出错 IOVA 的低 32 位、+36 高 32 位，到这里是版本 1 的 40 字节；版本 2 接着 +40 GPU 断电记录的 Have、
//   +44 Mapped、+48 组 0 的 STATUS、+52 组 1 的 STATUS、+56 组 0 的出错 IOVA、+60 组 1 的出错 IOVA，共 64 字节。
static void
RkgVopMmuHandbackPut32 (uint8_t *P, uint32_t V)
{
  P[0] = (uint8_t)(V & 0xFFu);
  P[1] = (uint8_t)((V >> 8) & 0xFFu);
  P[2] = (uint8_t)((V >> 16) & 0xFFu);
  P[3] = (uint8_t)((V >> 24) & 0xFFu);
}

static uint32_t
RkgVopMmuHandbackGet32 (const uint8_t *P)
{
  return (uint32_t)P[0] | ((uint32_t)P[1] << 8) | ((uint32_t)P[2] << 16) | ((uint32_t)P[3] << 24);
}

uint32_t
RkgVopMmuCalcHandbackPack (const RKG_VOPMMU_HANDBACK *In, void *Buf, uint32_t Size)
{
  uint8_t *P = (uint8_t *)Buf;

  if (In == NULL || Buf == NULL || Size < RKG_VOPMMU_HANDBACK_BYTES) {
    return 0u;
  }
  RkgVopMmuHandbackPut32(&P[0], RKG_VOPMMU_HANDBACK_MAGIC);
  RkgVopMmuHandbackPut32(&P[4], RKG_VOPMMU_HANDBACK_VERSION);
  RkgVopMmuHandbackPut32(&P[8], RKG_VOPMMU_HANDBACK_BYTES);
  RkgVopMmuHandbackPut32(&P[12], In->Have);
  RkgVopMmuHandbackPut32(&P[16], In->ResetMask);
  RkgVopMmuHandbackPut32(&P[20], In->Status[0]);
  RkgVopMmuHandbackPut32(&P[24], In->Status[1]);
  RkgVopMmuHandbackPut32(&P[28], In->FaultGroup);
  RkgVopMmuHandbackPut32(&P[32], (uint32_t)(In->FaultIova & 0xFFFFFFFFull));
  RkgVopMmuHandbackPut32(&P[36], (uint32_t)((In->FaultIova >> 32) & 0xFFFFFFFFull));
  RkgVopMmuHandbackPut32(&P[40], In->GpuOff.Have);
  RkgVopMmuHandbackPut32(&P[44], In->GpuOff.Mapped);
  RkgVopMmuHandbackPut32(&P[48], In->GpuOff.Status[0]);
  RkgVopMmuHandbackPut32(&P[52], In->GpuOff.Status[1]);
  RkgVopMmuHandbackPut32(&P[56], In->GpuOff.FaultIova[0]);
  RkgVopMmuHandbackPut32(&P[60], In->GpuOff.FaultIova[1]);
  return RKG_VOPMMU_HANDBACK_BYTES;
}

// 一个版本的记录长度（不认识的版本返回 0）。
static uint32_t
RkgVopMmuHandbackLenOf (uint32_t Version)
{
  if (Version == 1u) {
    return RKG_VOPMMU_HANDBACK_V1_BYTES;
  }
  if (Version == RKG_VOPMMU_HANDBACK_VERSION) {
    return RKG_VOPMMU_HANDBACK_BYTES;
  }
  return 0u;
}

// 这一份值为什么解不开（原因码见 vopmmu.h）。版本 1（升级驱动之前写进易失子键的 40 字节）与版本 2 都认。
uint32_t
RkgVopMmuCalcHandbackWhy (const void *Buf, uint32_t Size)
{
  const uint8_t *P = (const uint8_t *)Buf;
  uint32_t       Want;

  if (Buf == NULL) {
    return RKG_VOPMMU_HB_WHY_NULL;
  }
  if (Size < RKG_VOPMMU_HANDBACK_V1_BYTES) {
    return RKG_VOPMMU_HB_WHY_SHORT;
  }
  if (RkgVopMmuHandbackGet32(&P[0]) != RKG_VOPMMU_HANDBACK_MAGIC) {
    return RKG_VOPMMU_HB_WHY_MAGIC;
  }
  Want = RkgVopMmuHandbackLenOf(RkgVopMmuHandbackGet32(&P[4]));
  if (Want == 0u) {
    return RKG_VOPMMU_HB_WHY_VERSION;
  }
  if (RkgVopMmuHandbackGet32(&P[8]) != Want) {
    return RKG_VOPMMU_HB_WHY_LEN;
  }
  if (Size < Want) {
    return RKG_VOPMMU_HB_WHY_SHORT;
  }
  return RKG_VOPMMU_HB_WHY_OK;
}

// GPU 断电记录清零（本文件不依赖 RtlZeroMemory）。
static void
RkgVopMmuSnapZero (RKG_VOPMMU_SNAP *S)
{
  uint32_t I;

  S->Have = 0u;
  S->Mapped = 0u;
  for (I = 0u; I < RKG_VOPMMU_GROUP_COUNT; I++) {
    S->Status[I] = 0u;
    S->FaultIova[I] = 0u;
  }
}

// 记录开头的三项原值（日志写字段的取值用）：字节数不够时读得到的那几项给出、读不到的给 0。
void
RkgVopMmuCalcHandbackHdr (const void *Buf, uint32_t Size, uint32_t *Magic, uint32_t *Version, uint32_t *Length)
{
  const uint8_t *P = (const uint8_t *)Buf;

  if (Magic != NULL) {
    *Magic = (P != NULL && Size >= 4u) ? RkgVopMmuHandbackGet32(&P[0]) : 0u;
  }
  if (Version != NULL) {
    *Version = (P != NULL && Size >= 8u) ? RkgVopMmuHandbackGet32(&P[4]) : 0u;
  }
  if (Length != NULL) {
    *Length = (P != NULL && Size >= 12u) ? RkgVopMmuHandbackGet32(&P[8]) : 0u;
  }
}

// 原因码的名字（日志用；下标越界时回 unknown）。
const char *
RkgVopMmuCalcHandbackWhyName (uint32_t Why)
{
  static const char *const Name[RKG_VOPMMU_HB_WHY_COUNT] = {
    "a complete record",
    "the value is empty",
    "the value is shorter than one record",
    "the magic is not the one this driver writes",
    "the version is not one this driver knows",
    "the length field is not one record",
  };

  return (Why < RKG_VOPMMU_HB_WHY_COUNT) ? Name[Why] : "unknown";
}

uint32_t
RkgVopMmuCalcHandbackUnpack (const void *Buf, uint32_t Size, RKG_VOPMMU_HANDBACK *Out)
{
  const uint8_t *P = (const uint8_t *)Buf;

  if (Out == NULL) {
    return 0u;
  }
  Out->Have = 0u;
  Out->ResetMask = 0u;
  Out->Status[0] = 0u;
  Out->Status[1] = 0u;
  Out->FaultGroup = 0u;
  Out->FaultIova = 0ull;
  Out->Version = 0u;
  RkgVopMmuSnapZero(&Out->GpuOff);
  if (RkgVopMmuCalcHandbackWhy(Buf, Size) != RKG_VOPMMU_HB_WHY_OK) {
    return 0u;                                  // 不是本驱动的记录：调用者当"读不到"
  }
  Out->Have = RkgVopMmuHandbackGet32(&P[12]);
  Out->ResetMask = RkgVopMmuHandbackGet32(&P[16]);
  Out->Status[0] = RkgVopMmuHandbackGet32(&P[20]);
  Out->Status[1] = RkgVopMmuHandbackGet32(&P[24]);
  Out->FaultGroup = RkgVopMmuHandbackGet32(&P[28]);
  Out->FaultIova = (uint64_t)RkgVopMmuHandbackGet32(&P[32]) |
                   ((uint64_t)RkgVopMmuHandbackGet32(&P[36]) << 32);
  Out->Version = RkgVopMmuHandbackGet32(&P[4]);
  if (Out->Version >= RKG_VOPMMU_HANDBACK_VERSION) {    // 版本 1 没有 GPU 断电记录，保持全 0
    Out->GpuOff.Have = RkgVopMmuHandbackGet32(&P[40]);
    Out->GpuOff.Mapped = RkgVopMmuHandbackGet32(&P[44]);
    Out->GpuOff.Status[0] = RkgVopMmuHandbackGet32(&P[48]);
    Out->GpuOff.Status[1] = RkgVopMmuHandbackGet32(&P[52]);
    Out->GpuOff.FaultIova[0] = RkgVopMmuHandbackGet32(&P[56]);
    Out->GpuOff.FaultIova[1] = RkgVopMmuHandbackGet32(&P[60]);
  }
  return 1u;
}

uint32_t
RkgVopMmuCalcHandbackPick (const RKG_VOPMMU_HANDBACK *Memory, const RKG_VOPMMU_HANDBACK *Stored,
                           RKG_VOPMMU_HANDBACK *Out)
{
  const RKG_VOPMMU_HANDBACK *Src;
  uint32_t                   I;

  if (Out == NULL) {
    return 0u;
  }
  Out->Have = 0u;
  Out->ResetMask = 0u;
  Out->Status[0] = 0u;
  Out->Status[1] = 0u;
  Out->FaultGroup = 0u;
  Out->FaultIova = 0ull;
  Out->Version = 0u;
  RkgVopMmuSnapZero(&Out->GpuOff);
  if (Stored != NULL && Stored->Have != 0u) {
    Src = Stored;                               // 存储里那份：映像重载之后仍在
  } else if (Memory != NULL && Memory->Have != 0u) {
    Src = Memory;
  } else {
    return 0u;                                  // 两份都没有：关联行退回"没有交回记录"
  }
  Out->Have = Src->Have;
  Out->ResetMask = Src->ResetMask;
  Out->FaultGroup = Src->FaultGroup;
  Out->FaultIova = Src->FaultIova;
  Out->Version = Src->Version;
  Out->GpuOff = Src->GpuOff;
  for (I = 0u; I < RKG_VOPMMU_GROUP_COUNT; I++) {
    Out->Status[I] = Src->Status[I];
  }
  return 1u;
}

uint32_t
RkgVopMmuCalcStopPlan (uint32_t CheckOk, uint32_t Status0, uint32_t Status1, RKG_VOPMMU_STOP_PLAN *Out)
{
  uint32_t St[RKG_VOPMMU_GROUP_COUNT];
  uint32_t I;

  if (Out == NULL) {
    return RKG_VOPMMU_STOP_KEEP;
  }
  Out->Outcome = RKG_VOPMMU_STOP_KEEP;
  Out->KeepTable = 1u;
  Out->FailOutcome = RKG_VOPMMU_STOP_KEEP;
  Out->Order[0] = 1u;
  Out->Order[1] = 0u;
  Out->Grp[0] = RKG_VOPMMU_SGRP_NONE;
  Out->Grp[1] = RKG_VOPMMU_SGRP_NONE;
  Out->CmdCount = 0u;
  for (I = 0u; I < RKG_VOPMMU_STOP_CMD_MAX; I++) {
    Out->Cmd[I].Group = 0u;
    Out->Cmd[I].Stage = 0u;
    Out->Cmd[I].Cmd = 0u;
    Out->Cmd[I].Pad = 0u;
  }
  St[0] = Status0;
  St[1] = Status1;
  Out->Grp[0] = RkgVopMmuClassifyStopGroup(Status0);
  Out->Grp[1] = RkgVopMmuClassifyStopGroup(Status1);
  if (CheckOk == 0u) {
    return RKG_VOPMMU_STOP_KEEP;
  }
  if (Out->Grp[0] == RKG_VOPMMU_SGRP_NONE && Out->Grp[1] == RKG_VOPMMU_SGRP_NONE) {
    Out->Outcome = RKG_VOPMMU_STOP_ALREADY_OFF;
    Out->KeepTable = 0u;
    return RKG_VOPMMU_STOP_ALREADY_OFF;
  }
  Out->Outcome = RKG_VOPMMU_STOP_CLOSE;
  Out->KeepTable = 0u;
  for (I = 0u; I < RKG_VOPMMU_GROUP_COUNT; I++) {
    uint32_t G = Out->Order[I];
    uint32_t Kind = Out->Grp[G];

    if (Kind == RKG_VOPMMU_SGRP_NONE) {
      continue;
    }
    if ((St[G] & RKG_VID_MMU_ST_STALL) == 0u && (St[G] & RKG_VID_MMU_ST_PAGING) != 0u) {
      if ((St[G] & RKG_VID_MMU_ST_FAULT) != 0u) {
        RkgVopMmuStopPushCmd(Out, G, 0u, RKG_VID_MMU_CMD_FLT_DONE);
      }
      RkgVopMmuStopPushCmd(Out, G, 0u, RKG_VID_MMU_CMD_STALL);
    }
    if ((St[G] & RKG_VID_MMU_ST_PAGING) != 0u) {
      RkgVopMmuStopPushCmd(Out, G, 0u, RKG_VID_MMU_CMD_OFF);
    }
    if ((St[G] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL)) != 0u) {
      RkgVopMmuStopPushCmd(Out, G, 0u, RKG_VID_MMU_CMD_UNSTALL);
    }
    if (Kind == RKG_VOPMMU_SGRP_FAULT) {
      RkgVopMmuStopPushCmd(Out, G, 1u, RKG_VID_MMU_CMD_FORCE_RST);
    }
  }
  return RKG_VOPMMU_STOP_CLOSE;
}

// 停机时单组的强制复位（主线与厂商 rk_iommu_force_reset：写 DTE_ADDR_DUMMY → 轮询读回 → 命令 6 → 长轮询 DTE_ADDR 归 0，
//   再清 INT_MASK 并轮询确认分页位与页错误位都为 0）。只在核对已通过且该组因未处理页错误进不了停顿时执行。
static uint32_t
RkgVopMmuForceResetGroupCb (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Group, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t         Base = RkgVopMmuGroupBase[Group];
  RKG_VID_SEQ_STEP T[7];
  uint32_t         Rec[2];
  uint32_t         N = 0u;

  RkgVidMmuStep(&T[N++], RKG_VID_MMU_FR_NO_DUMMY, RKG_VID_SEQ_WRITE, 0u,
                Base + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_FR_DUMMY, 0u, 0u, 0u);
  RkgVidMmuStep(&T[N++], RKG_VID_MMU_FR_NO_CHECK, RKG_VID_SEQ_POLL, 0u,
                Base + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_FR_DUMMY, RKG_VID_MMU_DTE_RD_MASK, 0u, 0u);
  RkgVidMmuStep(&T[N++], RKG_VID_MMU_FR_NO_CMD, RKG_VID_SEQ_WRITE, 0u,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FORCE_RST, 0u, 0u, 0u);
  RkgVidMmuStep(&T[N++], RKG_VID_MMU_FR_NO_DONE, RKG_VID_SEQ_POLL_LONG, 0u,
                Base + RKG_VID_MMU_DTE_ADDR, 0u, 0xFFFFFFFFu, 0u, 0u);
  RkgVidMmuStep(&T[N++], 6u, RKG_VID_SEQ_WRITE, 0u,
                Base + RKG_VID_MMU_INT_MASK, 0u, 0u, 0u, 0u);
  RkgVidMmuStep(&T[N++], 6u, RKG_VID_SEQ_POLL, 0u,
                Base + RKG_VID_MMU_INT_MASK, 0u, 0xFFFFFFFFu, 0u, 0u);
  RkgVidMmuStep(&T[N++], 14u, RKG_VID_SEQ_POLL, 0u,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT, 0u, 0u);
  RkgVidMmuSetSpace(&RkgVopMmuBank, T, N);
  Rec[0] = 0u;
  Rec[1] = 0u;
  return RkgVidSeqRun(T, N, Cb, Ctx, Rec, Fail);
}

uint32_t
RkgVopMmuStopCb (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t CheckOk, RKG_VID_MMU_RUN *Run,
                 const RKG_VOPMMU_MEM *Mem, RKG_VOPMMU_STOP_RUN *StopOut)
{
  RKG_VOPMMU_STOP_RUN Local;
  RKG_VOPMMU_STOP_RUN *S = (StopOut != NULL) ? StopOut : &Local;
  uint32_t             St0 = 0u;
  uint32_t             St1 = 0u;
  uint32_t             I;

  S->ResetMask = 0u;
  S->FaultStatus[0] = 0u;
  S->FaultStatus[1] = 0u;
  S->KeepTable = 1u;
  RkgVopMmuDrainReset(&S->Drain[0]);
  RkgVopMmuDrainReset(&S->Drain[1]);
  if (Run == NULL || Cb == NULL || Cb->Rd == NULL || Cb->Wr == NULL) {
    (void)RkgVopMmuCalcStopPlan(0u, 0u, 0u, &S->Plan);
    return RKG_VID_MMU_FAILED;
  }
  Run->Group = 0u;
  Run->RollGroup = 0u;
  Run->Seq.Step = 0u;
  Run->Seq.Space = 0u;
  Run->Seq.Off = 0u;
  Run->Seq.Expect = 0u;
  Run->Seq.Last = 0u;
  Run->Seq.Polls = 0u;
  St0 = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, RkgVopMmuGroupBase[0] + RKG_VID_MMU_STATUS);
  St1 = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, RkgVopMmuGroupBase[1] + RKG_VID_MMU_STATUS);
  // 排空：核对已通过时，页错误位为 1 的组先把出错的那一笔读指到哑页（RkgVopMmuDrainGroup），让挂起的读做完再发命令 5。
  //   排空成功之后这一组不再带页错误，下面的计划按"分页已开、无页错误"的常规路径关掉；排空不成时计划照旧走强制复位，
  //   强制复位只在排空失败之后做。核对未过时一个寄存器都不写，两组都不排空。
  if (CheckOk != 0u && Mem != NULL) {
    for (I = 0u; I < RKG_VOPMMU_GROUP_COUNT; I++) {
      uint32_t St = (I == 0u) ? St0 : St1;

      if ((St & RKG_VID_MMU_ST_FAULT) == 0u) {
        continue;
      }
      (void)RkgVopMmuDrainGroup(Cb, Ctx, Mem, I, &S->Drain[I]);
      St = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, RkgVopMmuGroupBase[I] + RKG_VID_MMU_STATUS);
      if (I == 0u) {
        St0 = St;
      } else {
        St1 = St;
      }
    }
  }
  (void)RkgVopMmuCalcStopPlan(CheckOk, St0, St1, &S->Plan);
  if (S->Plan.Outcome == RKG_VOPMMU_STOP_KEEP) {
    S->KeepTable = 1u;
    return RKG_VID_MMU_FAILED;
  }
  if (S->Plan.Outcome == RKG_VOPMMU_STOP_ALREADY_OFF) {
    S->KeepTable = 0u;
    return RKG_VID_MMU_OK;
  }
  for (I = 0u; I < RKG_VOPMMU_GROUP_COUNT; I++) {
    uint32_t G = S->Plan.Order[I];
    uint32_t Base = RkgVopMmuGroupBase[G];
    uint32_t OffOk;
    uint32_t Now;

    if (S->Plan.Grp[G] == RKG_VOPMMU_SGRP_NONE) {
      continue;
    }
    OffOk = RkgVidMmuOffGroupBank(Cb, Ctx, &RkgVopMmuBank, G, &Run->Seq);
    Now = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_STATUS);
    if (OffOk != 0u && (Now & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) == 0u) {
      continue;
    }
    if ((Now & RKG_VID_MMU_ST_FAULT) != 0u || S->Plan.Grp[G] == RKG_VOPMMU_SGRP_FAULT) {
      S->FaultStatus[G] = Now;
      S->ResetMask |= (1u << G);
      if (RkgVopMmuForceResetGroupCb(Cb, Ctx, G, &Run->Seq) != 0u) {
        continue;
      }
    }
    Run->Group = G;
    S->KeepTable = 1u;
    return RKG_VID_MMU_FAILED;
  }
  Run->Group = 0u;
  S->KeepTable = 0u;
  return RKG_VID_MMU_OK;
}

static uint32_t
RkgVopMmuRangeOverlaps (uint64_t AStart, uint64_t ALen, uint64_t BStart, uint64_t BEnd)
{
  uint64_t Span = (ALen != 0ull) ? ALen : 1ull;
  uint64_t AEnd;

  if (BStart >= BEnd) {
    return 0u;
  }
  AEnd = (AStart + Span > AStart) ? (AStart + Span) : 0xFFFFFFFFFFFFFFFFull;
  return (AStart < BEnd && BStart < AEnd) ? 1u : 0u;
}

uint32_t
RkgVopMmuCalcUnmapScanHit (uint64_t UnmapIova, uint64_t UnmapPages, const RKG_VOPMMU_SCAN_WIN *Win,
                           uint32_t WinCount, RKG_VOPMMU_UNMAP_HIT *Out)
{
  RKG_VOPMMU_UNMAP_HIT Local;
  RKG_VOPMMU_UNMAP_HIT *H = (Out != NULL) ? Out : &Local;
  uint64_t              Bytes;
  uint64_t              UnmapEnd;
  uint32_t              I;

  H->Count = 0u;
  for (I = 0u; I < RKG_VOPMMU_SCAN_WIN_MAX; I++) {
    H->Items[I].Index = 0u;
    H->Items[I].Win = 0u;
    H->Items[I].Chroma = 0u;
    H->Items[I].HitMst = 0ull;
  }
  if (Win == NULL || WinCount == 0u || UnmapPages == 0ull || UnmapPages > (0xFFFFFFFFFFFFFFFFull >> 12)) {
    return 0u;
  }
  Bytes = UnmapPages << 12;
  if (UnmapIova + Bytes < UnmapIova) {
    return 0u;
  }
  UnmapEnd = UnmapIova + Bytes;
  for (I = 0u; I < WinCount; I++) {
    uint32_t Chroma = 0u;
    uint64_t HitMst = 0ull;

    if (Win[I].Enabled == 0u) {
      continue;
    }
    if (RkgVopMmuRangeOverlaps(Win[I].Mst, Win[I].Len, UnmapIova, UnmapEnd) != 0u) {
      Chroma = 0u;
      HitMst = Win[I].Mst;
    } else if (Win[I].SemiPlanar != 0u &&
               RkgVopMmuRangeOverlaps(Win[I].UvMst, Win[I].UvLen, UnmapIova, UnmapEnd) != 0u) {
      Chroma = 1u;
      HitMst = Win[I].UvMst;
    } else {
      continue;
    }
    if (H->Count < RKG_VOPMMU_SCAN_WIN_MAX) {
      H->Items[H->Count].Index = I;
      H->Items[H->Count].Win = Win[I].Win;
      H->Items[H->Count].Chroma = Chroma;
      H->Items[H->Count].HitMst = HitMst;
    }
    H->Count++;
  }
  return H->Count;
}

uint32_t
RkgVopMmuDirSwitchCb (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Dte, RKG_VID_MMU_SW_RUN *Run)
{
  return RkgVidMmuSwitchRunBank(Cb, Ctx, &RkgVopMmuBank, Dte, Run);
}

// 只打开一组（休眠恢复的 OPEN 组）：表与 RkgVopMmuPagingOnCb 同一份，不带强制复位——那个组的分页没开，窗口按物理
//   地址读，复位只会把另一组也停掉。第 8 步超时的重试与两组版本同一做法（把 AUTO_GATING bit1 置 1 后重试一趟）。
uint32_t
RkgVopMmuPagingOnGroupCb (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Dte, uint32_t Group, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_MMU_BANK Bank = RkgVopMmuBank;
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_ON_STEPS_MAX];
  uint32_t         Rec[RKG_VID_MMU_REC_COUNT + 1u];
  uint32_t         Count;
  uint32_t         V;

  if (Run == NULL || Group >= RKG_VOPMMU_GROUP_COUNT) {
    return RKG_VID_MMU_FAILED;
  }
  Bank.ForceReset = 0u;
  Run->Group = Group;
  Run->RollGroup = 0u;
  Run->Seq.Step = 0u;
  Run->Seq.Space = 0u;
  Run->Seq.Off = 0u;
  Run->Seq.Expect = 0u;
  Run->Seq.Last = 0u;
  Run->Seq.Polls = 0u;
  Count = RkgVidMmuOnTable(&Bank, Group, Dte, T);
  Rec[0] = 0u;
  Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
  Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
  if (RkgVidSeqRun(T, Count, Cb, Ctx, Rec, &Run->Seq)) {
    Run->Group = Group;
    return RKG_VID_MMU_OK;
  }
  Run->Group = Group;
  if (Run->Seq.Step != 8u) {
    return RKG_VID_MMU_FAILED;
  }
  // mmu_cfg_mode 为 0：两组的 bit1 置 1 之后重试这一组（同 RkgVopMmuPagingOnCb）
  V = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, RkgVopMmuGroupBase[Group] + RKG_VID_MMU_AUTO_GATING);
  if ((V & RKG_VID_MMU_GATE_B1) != 0u) {
    return RKG_VID_MMU_FAILED;
  }
  {
    RKG_VID_SEQ_STEP Step = { 7u, RKG_VID_SEQ_WRITE, RKG_VID_SP_VOP_MMU, 0u,
                              RkgVopMmuGroupBase[Group] + RKG_VID_MMU_AUTO_GATING, V | RKG_VID_MMU_GATE_B1, 0u, 0u, 0u };

    if (Cb->BeforeWr != NULL) {
      Cb->BeforeWr(Ctx, &Step);
    }
    Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, Step.Off, Step.Val);
  }
  Count = RkgVidMmuOnTable(&Bank, Group, Dte, T);
  Rec[0] = 0u;
  Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
  Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
  if (RkgVidSeqRun(T, Count, Cb, Ctx, Rec, &Run->Seq)) {
    return RKG_VID_MMU_OK;
  }
  return RKG_VID_MMU_FAILED;
}

// 把一个 SW_RUN 清零（本文件不依赖 RtlZeroMemory）
static void
RkgVopMmuCalcZeroSwRun (RKG_VID_MMU_SW_RUN *Run)
{
  Run->Group = 0u;
  Run->PagingOff = 0u;
  Run->FaultAck = 0u;
  Run->Why = 0u;
  Run->Seq.Step = 0u;
  Run->Seq.Space = 0u;
  Run->Seq.Off = 0u;
  Run->Seq.Expect = 0u;
  Run->Seq.Last = 0u;
  Run->Seq.Polls = 0u;
}

// 只换一组的目录（休眠恢复的 SWITCH 组）：停顿 → 写目录 → 清 TLB → 退出停顿。分页已开的那一组不进"先关再开"：
//   关掉分页的那一刻 VOP2 会把光圈里的 IOVA 当物理地址读。
uint32_t
RkgVopMmuDirSwitchGroupCb (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Dte, uint32_t Group,
                           RKG_VID_MMU_SW_RUN *Run)
{
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_SW_STEPS];
  uint32_t         Rec[RKG_VID_MMU_SW_REC_COUNT + 1u];
  uint32_t         Ok;

  if (Run == NULL || Group >= RKG_VOPMMU_GROUP_COUNT) {
    return 0u;
  }
  RkgVopMmuCalcZeroSwRun(Run);
  RkgVidMmuSwitchTable(&RkgVopMmuBank, Group, Dte, T);
  Rec[0] = 0u;
  Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
  Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
  Rec[RKG_VID_MMU_REC_PAGING] = 0u;
  Run->Group = Group;
  Ok = RkgVidSeqRun(T, RKG_VID_MMU_SW_STEPS, Cb, Ctx, Rec, &Run->Seq);
  if (Rec[RKG_VID_MMU_REC_PAGING] == 0u) {
    Run->PagingOff |= 1u << Group;
  }
  if (Rec[RKG_VID_MMU_REC_NOFAULT] == 0u) {
    Run->FaultAck |= 1u << Group;
  }
  return Ok;
}

void
RkgVopMmuZapTlbCb (const RKG_VID_SEQ_CB *Cb, void *Ctx)
{
  uint32_t Group;

  for (Group = 0u; Group < RKG_VOPMMU_GROUP_COUNT; Group++) {
    Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, RkgVopMmuGroupBase[Group] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP);
  }
}

// ISR 的 MMU 分支：照主线的次序（docs/video/iommu/rk-iommu/design.md 的"页错误与总线错误的读取与清除"）逐组读
//   INT_STATUS，有位时读 PAGE_FAULT_ADDR 与 STATUS 解码。页错误清整表并发"页错误已处理"（视频不写命令 5、靠复位；
//   显示没有作业超时复位，不发命令就停在故障态、画面停住），阈值以内每次都发，画面继续；超过阈值时把两组 INT_MASK
//   写 0，等下一个垂直同步恢复。总线错误只计数。最后按读到的 INT_STATUS 清源，只清本次认领的位。不等待、不分配、不写日志。
uint32_t
RkgVopMmuIsrRun (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VOPMMU_IRQ *Irq,
                 const RKG_VOPMMU_PLAN *Plan, const RKG_VOPMMU_MEM *Mem)
{
  RKG_VID_MMU_FAULT     Fault;
  RKG_VOPMMU_DRAIN_PLAN D;
  uint32_t              Group;
  uint32_t              St;
  uint32_t              Status;
  uint32_t              DirEnt;
  uint32_t              Claimed = 0u;
  uint32_t              Storm = 0u;

  if (Irq == NULL || Irq->Claim == 0u) {
    return 0u;
  }
  for (Group = 0u; Group < RKG_VOPMMU_GROUP_COUNT; Group++) {
    uint32_t Base = RkgVopMmuGroupBase[Group];

    St = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_INT_STATUS);
    if (St == 0u) {
      continue;                                // 这一组没有中断
    }
    Claimed = 1u;
    Status = Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_STATUS);
    RkgVidMmuFault(St, Status, Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_PAGE_FAULT), &Fault);
    Irq->LastIova[Group] = Fault.Iova;
    if ((Fault.Kind & RKG_VID_MMU_INT_PAGE) != 0u) {
      Irq->Page[Group]++;
      Irq->Total[Group]++;
      Irq->LastWrite[Group] = Fault.Write;
      Irq->LastStatus[Group] = Status;            // [10:6] 是发出这一笔的主设备号，DPC 的故障行原样写出
      // 运行期排空（只在所有已映射区间之外、目录项无效的地址上写）：把那一块的目录项改指哑页表，让挂起的读读到哑页。
      //   写在清整表与命令 5 之前：命令 5 之后的翻译才读得到新表项，组不会带着同一笔未映射的读一直重试。光圈、自管区
      //   与恒等窗口的地址不写，那几处的写者持 `vop_mmu` 互斥体而 ISR 不持锁。
      if (Plan != NULL && Mem != NULL && Mem->RdDir != NULL && Mem->WrDir != NULL) {
        DirEnt = Mem->RdDir(Mem->Ctx, (uint32_t)((uint64_t)Fault.Iova >> 22) & (RKG_VOPMMU_DIR_ENTRIES - 1u));
        if (RkgVopMmuCalcIsrDrain(Plan, (uint64_t)Fault.Iova, DirEnt, Mem->DummyPtEnt, &D) != 0u) {
          Mem->WrDir(Mem->Ctx, D.Dir, D.Ent);
          Irq->Drain[Group]++;
        }
      }
      Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP);
      Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FLT_DONE);
      if (Irq->Page[Group] > RKG_VOPMMU_STORM_LIMIT && Irq->Masked == 0u) {
        Storm = 1u;
        Irq->StormGroup = Group;
        Irq->StormIova = Fault.Iova;
      }
    } else if ((Fault.Kind & RKG_VID_MMU_INT_BUS) != 0u) {
      Irq->Bus[Group]++;
      Irq->LastWrite[Group] = 0u;
    }
    Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_INT_CLEAR, Fault.Clear);
  }
  if (Storm != 0u) {
    // 风暴：两组一起屏蔽。屏蔽期间 MMU 停在页错误状态，那一帧该层不完整；下一个垂直同步时恢复。
    for (Group = 0u; Group < RKG_VOPMMU_GROUP_COUNT; Group++) {
      Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, RkgVopMmuGroupBase[Group] + RKG_VID_MMU_INT_MASK, 0u);
    }
    Irq->Masked = 1u;
  }
  return Claimed;
}

// 垂直同步：风暴之后恢复。STATUS 的页错误位仍为 1 的组先发一次"页错误已处理"，再把两组屏蔽写回 3；计数清零。
void
RkgVopMmuIsrVsync (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VOPMMU_IRQ *Irq)
{
  uint32_t Group;

  if (Irq == NULL || Irq->Claim == 0u) {
    return;
  }
  if (Irq->Masked != 0u) {
    for (Group = 0u; Group < RKG_VOPMMU_GROUP_COUNT; Group++) {
      uint32_t Base = RkgVopMmuGroupBase[Group];

      if ((Cb->Rd(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_STATUS) & RKG_VID_MMU_ST_FAULT) != 0u) {
        Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FLT_DONE);
      }
    }
    for (Group = 0u; Group < RKG_VOPMMU_GROUP_COUNT; Group++) {
      Cb->Wr(Ctx, RKG_VID_SP_VOP_MMU, RkgVopMmuGroupBase[Group] + RKG_VID_MMU_INT_MASK, RKG_VOPMMU_IRQ_MASK);
    }
    Irq->Masked = 0u;
  }
  for (Group = 0u; Group < RKG_VOPMMU_GROUP_COUNT; Group++) {
    Irq->Page[Group] = 0u;
    Irq->Bus[Group] = 0u;
  }
}

// 状态清零（建表或认领标志清除时用）。现场逐个字段赋值，本文件不依赖 RtlZeroMemory（要能进主机单测）。
void
RkgVopMmuIsrReset (RKG_VOPMMU_IRQ *Irq)
{
  uint32_t Group;

  if (Irq == NULL) {
    return;
  }
  Irq->Claim = 0u;
  Irq->Masked = 0u;
  Irq->StormGroup = 0u;
  Irq->StormIova = 0u;
  Irq->StormLogged = 0u;
  for (Group = 0u; Group < RKG_VOPMMU_GROUP_COUNT; Group++) {
    Irq->Page[Group] = 0u;
    Irq->Bus[Group] = 0u;
    Irq->LastIova[Group] = 0u;
    Irq->LastWrite[Group] = 0u;
    Irq->LastStatus[Group] = 0u;
    Irq->Total[Group] = 0u;
    Irq->Logged[Group] = 0u;
    Irq->Drain[Group] = 0u;
  }
}
