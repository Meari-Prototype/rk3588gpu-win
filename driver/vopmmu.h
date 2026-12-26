// vopmmu.h：VOP2 的 IOMMU（设备树 vop_mmu，两组 0xFDD97E00/0xFDD97F00）的窗口识别、寄存器偏移、光圈规划与页表
//   对象的接口，以及复用视频 IOMMU 第 2 版步骤表的 Bank、打开关闭与清除 TLB 的入口、故障中断与风暴保护的状态——
//   可上屏的缓冲改走 vop_mmu 分页的工作流：把寄存器窗口认下来并只读探测，再定 IOVA 规划、建页表，然后复用视频的
//   步骤表打开与关闭分页、换目录、清 TLB，并在显示 ISR 里处理页错误与总线错误。
//   识别、规划、恢复分类、区间归类与故障中断的核心都是纯函数：输入是 ACPI 翻译后资源表的原样副本、运行时的固件
//   扫描地址或回调；映射、只读探测日志、页表对象的建与拆、驱动侧的寄存器入口在 vopmmu.c，规划、步骤表的入口与
//   故障中断的核心在 vopmmu_calc.c；device.c 的 GpuParseResources 识别，dispout_core.c 的 RkgDispCreate /
//   RkgDispStart / RkgDispStop / RkgDispDestroy 调用，dispout_irq.c 调 ISR、垂直同步与 DPC 的入口。
//   本头只有纯函数、常量与原型，不包含 ntddk.h / rk3588gpu.h，可进主机单测（同 video_calc.h 的做法）。
//   依据：组 0 基址 0xFDD97E00、两组各 0x100 取设备树 iommu@fdd97e00 的 reg 两段
//   （[参考: ref/linux/dts/rk3588-base.dtsi:1690-1699]；Armbian 下两组的实测读数见开发板实测）；
//   寄存器偏移 0x00 DTE_ADDR、0x04 STATUS、0x1C INT_MASK、0x20 INT_STATUS、0x24 AUTO_GATING 与 VOP2 主窗 +0x24
//   （SYS_CTRL_AXI_LUT_CTRL_IMD）按 TRM 第二册第 1047～1048、854 页，Armbian 实测读回了同样的偏移；
//   窗口设计与步骤表复用见 docs/kmd/memory/scanout-segment/design.md。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk_res_desc.h"   // RKG_DISP_RES / RKG_DISP_RES_MEMORY：与显示窗口判定共用同一份描述符数组
#include "rk_hw_map.h"     // RKG_VOPMMU_WIN_PHYS / _LEN：vop_mmu 窗口的基址与长度（全板已知物理块登记表）
#include "rk_seg.h"        // 段号 RKG_SEG_*、RKG_PAGE_SIZE 与 RkgSegSetHasSeg（各使用者照旧经本头拿到）

// vop_mmu 的寄存器窗口：组 0 基址 0xFDD97E00，两组各 0x100（组 1 在 +0x100），一块 0x200 盖住两组。资源表里
// 按基址与长度认这一块，不按块序号（同 DP0 窗口，dispout_regs.h 的 RkgDispCalcDpWinFromRes）；长度不足 0x200
// 的块盖不住组 1（0xFDD97F00 的寄存器到 +0x1FF），不认。
// 基址与长度（RKG_VOPMMU_WIN_PHYS / _LEN）登记在 rk_hw_map.h。
#define RKG_VOPMMU_WIN_NONE       0xFFFFFFFFu     // Index/ShortIndex 的"没有这一块"

// 组内寄存器偏移与组间跨度。只读探测列出两组各 5 个；实现按同一组偏移写表（打开分页、清 TLB）。
#define RKG_VOPMMU_REG_DTE_ADDR   0x000u          // 目录表物理地址（bit31:4）
#define RKG_VOPMMU_REG_STATUS     0x004u          // 分页开/忙/页错误状态
#define RKG_VOPMMU_REG_INT_MASK   0x01Cu          // 页错误与总线错误中断的屏蔽
#define RKG_VOPMMU_REG_INT_STATUS 0x020u          // 待处理的中断
#define RKG_VOPMMU_REG_AUTO_GATING 0x024u         // 自动门控与配置生效方式
#define RKG_VOPMMU_GROUP_STRIDE   0x100u          // 组 1 = 组 0 基址 + 0x100
#define RKG_VOPMMU_GROUP_COUNT    2u              // 两条 AXI 总线各一组
// VOP2 主窗的 SYS_CTRL_AXI_LUT_CTRL_IMD（+0x24）：mmu_bypass_en/id、mmu_resetn_en、两组 regdone_sel。
// 只读探测把它一并写进日志（本工作流不改它的取值），偏移放在本头便于主机单测核对常量。
#define RKG_VOPMMU_VOP2_AXI_LUT_CTRL  0x024u

// 识别的输出。Index/ShortIndex 是资源描述符数组里的下标（0 起）；日志按资源序号（1 起）打印，即下标 + 1。
typedef struct _RKG_VOPMMU_WIN {
  uint32_t Have;          // 1 = 认出一块基址与长度都满足的窗口，Index/Pa/Len 有效
  uint32_t Index;         // 认出的那一块的下标（0 起）；没有时 RKG_VOPMMU_WIN_NONE
  uint64_t Pa;            // 认出的基址
  uint32_t Len;           // 认出的长度
  uint32_t ShortIndex;    // 基址对上而长度不足 0x200 的第一块的下标（0 起）；没有时 RKG_VOPMMU_WIN_NONE
  uint32_t ShortLen;      // 那一块的长度
} RKG_VOPMMU_WIN, *PRKG_VOPMMU_WIN;

// 在全部资源描述符里按基址与长度找 vop_mmu 的窗口。返回 1 = 认出，Win 里写出下标、基址与长度；返回 0 = 没有认出，
// 调用者按缺块处理（按固定地址自映射）。基址对上而长度不足 0x200 的块只在没有认出时记进 ShortIndex/ShortLen
// （第一个），调用者据此写一行日志；同一基址出现多块时取第一块长度足够的，重复的忽略。Res 为空或个数为 0 时
// 返回 0，不越界读。
static __inline uint32_t
RkgVopMmuCalcWinFromRes (uint32_t Count, const RKG_DISP_RES *Res, RKG_VOPMMU_WIN *Win)
{
  uint32_t I;

  Win->Have = 0;
  Win->Index = RKG_VOPMMU_WIN_NONE;
  Win->Pa = 0;
  Win->Len = 0;
  Win->ShortIndex = RKG_VOPMMU_WIN_NONE;
  Win->ShortLen = 0;
  if (Res == 0 || Count == 0) {
    return 0;
  }
  for (I = 0; I < Count; I++) {
    if (Res[I].Type != RKG_DISP_RES_MEMORY || Res[I].Pa != RKG_VOPMMU_WIN_PHYS) {
      continue;
    }
    if (Win->Have != 0) {
      continue;                              // 已认出长度足够的一块：重复的忽略
    }
    if (Res[I].Len < RKG_VOPMMU_WIN_LEN) {
      if (Win->ShortIndex == RKG_VOPMMU_WIN_NONE) {
        Win->ShortIndex = I;                 // 基址对上但长度不足：不认，写出位置与长度
        Win->ShortLen = Res[I].Len;
      }
      continue;
    }
    Win->Have = 1;
    Win->Index = I;
    Win->Pa = Res[I].Pa;
    Win->Len = Res[I].Len;
  }
  return Win->Have;
}

// ---- 光圈的 IOVA 规划（纯函数在 vopmmu_calc.c，主机单测 test/hosttest_core.c） ----------------------------------------
// 光圈固定 1 GiB，基址取 0x4000_0000、0x8000_0000、0xC000_0000 中第一个与固件帧缓冲的恒等窗口
// 不相交的。光圈的段地址就是 IOVA，目录项与页表页各覆盖 4 MiB。驱动自管的固定区间都在 [0, 0x0400_0000) 之内：固件
// 帧缓冲的恒等窗口与这一段重叠时不建恒等窗口（接管改走"先关桌面窗口"的路径）。
#define RKG_VOPMMU_PAGE_SIZE          0x00001000u
#define RKG_VOPMMU_PT_ENTRIES         1024u          // 一张页表页的项数（4 KiB 页）
#define RKG_VOPMMU_PT_SPAN            (RKG_VOPMMU_PT_ENTRIES * RKG_VOPMMU_PAGE_SIZE)   // 4 MiB，一个目录项管这一段
#define RKG_VOPMMU_DIR_ENTRIES        1024u          // 目录页的项数：一张目录管 4 GiB
#define RKG_VOPMMU_APERTURE_BASE_MIN  0x40000000ull
#define RKG_VOPMMU_APERTURE_BASE_MID  0x80000000ull
#define RKG_VOPMMU_APERTURE_BASE_HIGH 0xC0000000ull
#define RKG_VOPMMU_APERTURE_SIZE      0x40000000u    // 1 GiB，高于系统缺省的直接翻转门槛 200 MB
#define RKG_VOPMMU_APERTURE_PAGES     (RKG_VOPMMU_APERTURE_SIZE / RKG_VOPMMU_PAGE_SIZE)   // 262,144
#define RKG_VOPMMU_APERTURE_TABLES    (RKG_VOPMMU_APERTURE_SIZE / RKG_VOPMMU_PT_SPAN)     // 256，启动时一次建好
#define RKG_VOPMMU_SELF_BASE          0x00000000u
#define RKG_VOPMMU_SELF_SIZE          0x04000000u    // 驱动自管区 [0, 64 MiB)
#define RKG_VOPMMU_RESV_SIZE          0x00400000u    // 保护区 [0, 4 MiB)：目录项无效，写错的小地址立即报页错误
#define RKG_VOPMMU_CURSOR_BASE        0x00400000u    // 光标缓冲 16 页
#define RKG_VOPMMU_CURSOR_SIZE        0x00010000u
#define RKG_VOPMMU_LUT_BASE           0x00410000u    // 两个口的 3D 表缓冲各 13 页
#define RKG_VOPMMU_LUT_SIZE           0x0001D000u    // 到 0x0042_CFFF
#define RKG_VOPMMU_BS_BASE            0x01000000u    // 蓝屏缓冲
#define RKG_VOPMMU_BS_MAX             0x03000000u    // 最多 48 MiB（4096 × 2160 × 4 = 8640 页装得下）
// 写回的取帧缓冲：8 MiB，正好装下最大输出 1920 × 1080 × 4 = 8,294,400 字节（2025 页，另 23 页做尾段哨兵）。
//   这一段在蓝屏缓冲之前，两者不重叠。归画面回读（DSP-SCAN-WB）。
#define RKG_VOPMMU_WB_BASE            0x00800000u
#define RKG_VOPMMU_WB_SIZE            0x00800000u

// ---- 自管的固定 IOVA：光标缓冲与两口的 3D 表缓冲 -----------------------------------------------------
// 未就绪时两者的寄存器都写缓冲的物理地址（旧行为：光标从第 2 段块尾扣，3D 表用连续内存的物理地址）；就绪后写这里
// 列出的 IOVA，缓冲的页由本驱动的页表映射（vopmmu.c 的 RkgVopMmuSelfMap / RkgVopMmuSelfAlloc）。光标 16 页与两口
// 的 3D 表同在一个 4 MiB 段里（目录项 1），只挂一张页表页。
#define RKG_VOPMMU_LUT0_IOVA          RKG_VOPMMU_LUT_BASE                 // 第一个口（VP2）
#define RKG_VOPMMU_LUT1_IOVA          (RKG_VOPMMU_LUT_BASE + 0x00010000u) // 第二个口（VP1）
#define RKG_VOPMMU_LUT_WIN            0x0000D000u                          // 每口 13 页，第二个口的窗口到 0x0042_CFFF

// RkgVopMmuCalcSelfInterval 的返回值：区间编号与"不在任何一段里"。光标、第一个口与第二个口的 3D 表、蓝屏缓冲
//   与写回的取帧缓冲各一段。
#define RKG_VOPMMU_SELF_NONE          0xFFFFFFFFu
#define RKG_VOPMMU_SELF_CURSOR        0u
#define RKG_VOPMMU_SELF_LUT0          1u
#define RKG_VOPMMU_SELF_LUT1          2u
#define RKG_VOPMMU_SELF_BS            3u
#define RKG_VOPMMU_SELF_WB            4u

// [Iova, Iova + Bytes) 完全落在哪一段自管区间：返回 RKG_VOPMMU_SELF_*；不在任何一段里、跨出那一段，或长度为 0 时回
// RKG_VOPMMU_SELF_NONE。映射与撤下先用它核对区间，再写页表。
uint32_t RkgVopMmuCalcSelfInterval (uint64_t Iova, uint32_t Bytes);

// 固定 IOVA 的目录项下标与页表内下标（编码与光圈同：一项页表管 4 MiB，一项目录管 4 GiB）。自管区的固定 IOVA 用它
// 换算；光标槽 3（0x0040_C000）是目录项 0x1、页表下标 0xC。
static __inline void
RkgVopMmuCalcIdxOf (uint64_t Iova, uint32_t *Dir, uint32_t *Pte)
{
  if (Dir != NULL) {
    *Dir = (uint32_t)(Iova >> 22);
  }
  if (Pte != NULL) {
    *Pte = (uint32_t)((Iova >> 12) & (RKG_VOPMMU_PT_ENTRIES - 1u));
  }
}

// 一份 IOVA 规划（RkgVopMmuCalcPlan 的输出）。ApertureBase 是段描述符报的 IOVA 基址 B，也是翻页地址的基准。
typedef struct _RKG_VOPMMU_PLAN {
  uint64_t ApertureBase;      // 光圈 IOVA 基址 B
  uint32_t ApertureSize;      // 光圈长度：RKG_VOPMMU_APERTURE_SIZE
  uint32_t AperturePages;     // 光圈页数：RKG_VOPMMU_APERTURE_PAGES
  uint32_t ApertureTables;    // 光圈占的页表页张数：RKG_VOPMMU_APERTURE_TABLES
  uint32_t ApertureDirFirst;  // B 所在的目录项下标
  uint64_t FwScanPa;          // 运行时读到的固件帧缓冲物理地址（0 = 没有接管）
  uint64_t FwLen;             // 固件窗口长度（行距 × 高）
  uint32_t Identity;          // 1 = 固件窗口可以按 IOVA = 物理地址恒等映射；0 = 不建恒等窗口
  uint32_t IdDirFirst;        // 恒等窗口覆盖的第一个目录项下标（Identity 为 1 时有效）
  uint32_t IdDirLast;         // 恒等窗口覆盖的最后一个目录项下标
} RKG_VOPMMU_PLAN, *PRKG_VOPMMU_PLAN;

// 算规划。FwScanPa 为 0、长度为 0、窗口越过 4 GiB，或窗口落在驱动自管区 [0, 0x0400_0000) 内时 Identity 为 0：
// 这时没有恒等窗口，接管要先把第一个口的桌面窗口关掉。返回 1 = 定下了光圈基址；0 = 三个候选都被
// 恒等窗口占到（固件窗口不超过 48 MiB，正常不会出现），Plan 里仍填第一个候选，调用者据此放弃建表。
uint32_t RkgVopMmuCalcPlan (uint64_t FwScanPa, uint64_t FwLen, RKG_VOPMMU_PLAN *Plan);

// 本驱动写的表项：物理地址加上标志位。页表项要有效、可读与可写（撤下之后经哑页的访问仍要保持可用，WDK 的要求）；
// 目录项只要有效位。编码复用视频 IOMMU 的第 2 版（rk_iommu_v2.h 的 RkgVidMmuEnt），两个入口把标志位补齐，调用者
// 不再自己拼标志。
uint32_t RkgVopMmuCalcEnt (uint64_t Pa);
uint32_t RkgVopMmuCalcDirEnt (uint64_t Pa);

// 光圈内的偏移与页数是否落在光圈里。Pages 为 0、OffsetInPages + Pages 越过光圈页数时返回 0：总数等于光圈页数时
// 通过，多一页拒绝。
uint32_t RkgVopMmuCalcApertureRange (uint32_t OffsetInPages, uint32_t Pages);

// 光圈内第 OffsetInPages + Page 页的目录项下标、页表内下标与 IOVA。调用者先用 RkgVopMmuCalcApertureRange 核对范围；
// 一项页表管 4 MiB，一段可以跨页表页（4K 一帧 8100 页要跨 8 张），所以按页换算，不假设一段落在一张表里。
void RkgVopMmuCalcPageIdx (const RKG_VOPMMU_PLAN *Plan, uint32_t OffsetInPages, uint32_t Page,
                           uint32_t *Dir, uint32_t *Pte, uint64_t *Iova);

// 翻页与叠加层地址核对（"上屏"第 7 步）：地址与长度在光圈内，且首页与末页的表项已映射、不指向哑页。
// 段号由调用者先核对。返回 RKG_VOPMMU_SCAN_*。纯函数，表项由调用者读好交进来；驱动侧入口是下面的
// RkgVopMmuScanCheck。
#define RKG_VOPMMU_SCAN_OK     0u    // 可以写扫描地址
#define RKG_VOPMMU_SCAN_RANGE  1u    // 长度 0、地址不在光圈内或整面越过光圈尾
#define RKG_VOPMMU_SCAN_DUMMY  2u    // 首页或末页的表项无效，或指向 VidMm 给的哑页
#define RKG_VOPMMU_SCAN_NOTREADY 3u  // 表未建（就绪而表不在）
uint32_t RkgVopMmuCalcScanCheck (const RKG_VOPMMU_PLAN *Plan, uint64_t Addr, uint64_t Len,
                                 uint32_t FirstEnt, uint32_t LastEnt, uint64_t DummyPa);

// ---- 渲染页表的页表项对光圈段分配的换算（paging.c 的 RkgPgPtePa 用） -------------------------------------------------
// VidMm 给带 AccessedPhysically 的分配写 GPU 页表项（DXGK_PTE）时段号是光圈段的 1。PageAddress 的口径 WDK 没有写明
// [SDK: shared/d3dukmdt.h]：翻页的物理地址是段基址加段内偏移，这里两种都收——值落在光圈 [ApertureBase, ApertureBase +
// ApertureSize) 内按光圈地址用；小于 ApertureSize 的按段内页号加基址。其余不在光圈里，返回 0。
static __inline uint32_t
RkgVopMmuCalcApPteIova (const RKG_VOPMMU_PLAN *Plan, uint64_t PageAddress, uint64_t *Iova)
{
  uint64_t Addr;
  uint64_t Base;
  uint64_t Size;

  *Iova = 0;
  if (Plan == NULL) {
    return 0;
  }
  Addr = PageAddress << 12;
  Base = Plan->ApertureBase;
  Size = (uint64_t)Plan->ApertureSize;
  if (Size == 0) {
    return 0;
  }
  if (Addr >= Base && Addr - Base < Size) {
    *Iova = Addr;
    return 1;
  }
  if (Addr < Size) {
    *Iova = Base + Addr;
    return 1;
  }
  return 0;
}

// 光圈页表项 → 物理页的结果码
#define RKG_VOPMMU_APTE_OK       0u   // 表项有效且不指向哑页：*Pa 是这一页的物理地址
#define RKG_VOPMMU_APTE_NOTREADY 1u   // 页表未建（就绪位不参与判定）
#define RKG_VOPMMU_APTE_RANGE    2u   // 页地址不在光圈里
#define RKG_VOPMMU_APTE_DUMMY    3u   // 表项无效，或指向驱动哑页、VidMm 撤下时给的哑页

// 光圈页表项的有效位：与 rk_iommu_v2.h 的 RKG_VID_MMU_ENT_VALID 同值（vopmmu.c 以 C_ASSERT 核对；本头不引用 rk_iommu_v2.h）
#define RKG_VOPMMU_ENT_VALID     0x00000001u

// 光圈页表项能不能给渲染页表用：表项带有效位，且解出的地址（RkgVidMmuEntPa 的结果由调用方算好交进来，本头不引用
// rk_iommu_v2.h）不是驱动哑页、也不是 VidMm 的哑页（两个记录值，0 = 没有记录）。通过时返回 OK 并写 *Pa，否则返回 DUMMY、*Pa = 0。
static __inline uint32_t
RkgVopMmuCalcApPteEnt (uint32_t Ent, uint64_t EntPa, uint64_t DummyPa, uint64_t VidDummy0, uint64_t VidDummy1, uint64_t *Pa)
{
  *Pa = 0;
  if ((Ent & RKG_VOPMMU_ENT_VALID) == 0u || EntPa == 0ull || EntPa == DummyPa || EntPa == VidDummy0 || EntPa == VidDummy1) {
    return RKG_VOPMMU_APTE_DUMMY;
  }
  *Pa = EntPa;
  return RKG_VOPMMU_APTE_OK;
}

// RkgVopMmuAperturePte 的输出：结果码与换算途中取到的值（拒绝时调用方写原因用）。
typedef struct _RKG_VOPMMU_APTE {
  uint32_t St;        // RKG_VOPMMU_APTE_*
  uint32_t Ent;       // 读到的光圈页表项（范围不对或表未建时 0）
  uint64_t Iova;      // 算出的光圈 IOVA（范围不对或表未建时 0）
  uint64_t Pa;        // 物理页（St 为 OK 时有效，其余 0）
} RKG_VOPMMU_APTE, *PRKG_VOPMMU_APTE;

// 渲染页表的页表项换算（RkgVopMmuAperturePa 调；分页缓冲的生成与执行都在 PASSIVE）：DXGK_PTE 的段 1 页地址 →
// 光圈 IOVA（RkgVopMmuCalcApPteIova）→ 读这一页的光圈页表项 → 物理页（RkgVopMmuCalcApPteEnt）。渲染引擎按物理地址
// 经自己的页表访问系统内存，所以要的是这一页的物理地址，不是光圈地址。只读、不拿锁、不分配、不写日志：读表项是单笔
// 32 位对齐读（同翻页核对），MAP/UNMAP 正在改这一项时读到的旧值是哑页、按"没有映射"拒绝，新值是映射好的页；进入与
// 离开读者计数（`RkgVopMmuReadEnter` / `RkgVopMmuReadLeave`），表不在时不读页表页、Out 是 NOTREADY。
// 返回 RKG_VOPMMU_APTE_*；Out 的各项见结构体。
uint32_t RkgVopMmuAperturePte (uint64_t PageAddress, RKG_VOPMMU_APTE *Out);

// 段 1 渲染页表项的换算（paging.c 的 RkgPgPtePa 经 RKG_PG_HOOKS.AperturePa 调）：*Pa 先清 0、*Why（可空）先置空，再调
//   RkgVopMmuAperturePte。返回 1 = *Pa 是这一页的物理地址；返回 0 时 *Why 是原因（光圈之外、没有映射或指向哑页、表未建）。
uint32_t RkgVopMmuAperturePa (uint64_t PageAddress, uint64_t *Pa, const char **Why);

// 休眠恢复与接管时每一组的动作（"休眠恢复"第 1 步）：分页没开就打开；分页已开且目录是本驱动的那张
// 就保持；分页已开而目录不同就换目录。不先关再开：分页已开时窗口可能正扫光圈里的 IOVA，关掉的那一刻 VOP2 按物理
// 地址读。DirPa 是本驱动目录页的物理地址，与 DTE_ADDR 的读返回值按同一编码比较 [31:4]。
// 本头的生命周期一节按这一条分类逐组执行（RkgVopMmuRestorePlan / RkgVopMmuRestoreRun）。
#define RKG_VOPMMU_RESTORE_OPEN    0u    // 分页未开：按打开分页的步骤表
#define RKG_VOPMMU_RESTORE_KEEP    1u    // 分页已开且目录一致：不写
#define RKG_VOPMMU_RESTORE_SWITCH  2u    // 分页已开而目录不同：按换目录的步骤表
uint32_t RkgVopMmuCalcRestore (uint32_t Status, uint32_t DteAddr, uint64_t DirPa);

// 接管时要不要发强制复位（设计选择"接管时寄存器是复位值就不发强制复位"）：两组 DTE_ADDR 都为 0、
// STATUS 的分页位与页错误位都为 0 时返回 0（固件交来的复位值，同厂商 disable-first-mmu-reset），否则返回 1。
uint32_t RkgVopMmuCalcForceReset (uint32_t Status0, uint32_t Dte0, uint32_t Status1, uint32_t Dte1);

// ---- 生命周期：接管、停机交回与休眠恢复的次序 ----------------------------------------------------------
// 接管的步骤编号。RkgVopMmuCalcTakeoverOrder 是接管次序的规范（主机单测按它核对两种恒等情形与两种复位情形），驱动
// 侧 RkgDispIommuTakeover 的顺序与它逐条一致（前者负责第 1～7 步，第 8、9 步由 RkgDispStart 接着做）。关键约束：
// 表先于打开分页（分页打开的那一刻 VOP2 读到的每个地址都要在表里）；认领标志先于两组 INT_MASK 写 3（同视频"屏蔽与
// 标志的先后"）；就绪先于桌面与光标（两者按 IOVA 写寄存器）。恒等不了时关第一个口桌面窗口排在打开分页之前：那一笔
// 之后 VOP2 只出背景色，不读任何缓冲。
#define RKG_VOPMMU_TAKEOVER_PROBE      0u    // 读 FwScanPa、第一个口快照与两组寄存器（只读）
#define RKG_VOPMMU_TAKEOVER_TABLE      1u    // 建表：目录、光圈页表页、恒等窗口、驱动哑页
#define RKG_VOPMMU_TAKEOVER_CLOSE_DESK 2u    // 固件窗口不能恒等映射：关第一个口桌面窗口
#define RKG_VOPMMU_TAKEOVER_RESET      3u    // 有组的分页位或页错误位不为 0：打开之前先强制复位
#define RKG_VOPMMU_TAKEOVER_PAGING     4u    // 打开两组分页（先组 0 后组 1）
#define RKG_VOPMMU_TAKEOVER_CLAIM      5u    // 置 MMU 中断的认领标志
#define RKG_VOPMMU_TAKEOVER_UNMASK     6u    // 两组 INT_MASK 写 3（认领之后）
#define RKG_VOPMMU_TAKEOVER_READY      7u    // 置就绪
#define RKG_VOPMMU_TAKEOVER_DESK       8u    // 桌面换 CLUSTER2，MST 仍写 FwScanPa（恒等）
#define RKG_VOPMMU_TAKEOVER_CURSOR     9u    // 叠光标图层（槽 IOVA）
#define RKG_VOPMMU_TAKEOVER_MAX        10u

// 接管的次序。Identity = 规划里有恒等窗口；ForceReset = RkgVopMmuCalcForceReset 的结论。Steps 填步骤编号（上面
// 的 RKG_VOPMMU_TAKEOVER_*），返回步数；Steps 为空或 Max 不够时返回 0。
uint32_t RkgVopMmuCalcTakeoverOrder (uint32_t Identity, uint32_t ForceReset, uint32_t *Steps, uint32_t Max);

// 停机交回时的核对（"停机交回"第 3 步）：写回固件地址之后，每个还开着的扫描窗口的 MST 读回与整面长度
// 都要落在恒等窗口里——分页关掉之后同一个数值按物理地址读，不在恒等窗口里的地址要么画面错，要么在分页还开着的那
// 一刻读未映射的 IOVA。窗口关着（On = 0）不查；没有恒等窗口时任何开着的窗口都不通过。返回 1 = 全部通过；0 = 第 *Bad
// 个窗口不通过（*Bad 为 0 起）。
typedef struct _RKG_VOPMMU_FW_WIN {
  uint32_t On;        // 窗口使能位的读回：0 = 关着
  uint64_t Pa;        // 窗口的 MST 读回（扫描地址）
  uint64_t Len;       // 这个窗口扫描的字节数（行距 × 高）；0 = 长度不知道，只查起点
} RKG_VOPMMU_FW_WIN, *PRKG_VOPMMU_FW_WIN;

uint32_t RkgVopMmuCalcHandbackCheck (const RKG_VOPMMU_PLAN *Plan, const RKG_VOPMMU_FW_WIN *Win, uint32_t Count,
                                     uint32_t *Bad);

// ---- 排空：把出错的 IOVA 指到哑页，让挂起的读做完，再发命令 5 --------------------------------------------------------
// 组停在页错误态时，命令 5 之后硬件重放同一笔读又出错：出错的 IOVA 没有映射，关窗、撤映射都撤不回已经发出的访问。
//   所以先把那一笔读指到哑页（清零页），读做完、重放缓冲空了，命令 5 才清得掉页错误。不这样做，强制复位是唯一出路：
//   组带着未完成的读跨过 GPU 断电与上电，固件的下一次启动就起不来（见固件启动失败的关联行）。
// 编址：一项页表管 4 MiB、一项页表项管 4 KiB（RkgVopMmuCalcIdxOf）。目录项无效就把整块 4 MiB 指到建表时预分配的
//   哑页表（1024 项全指驱动哑页）；目录项有效而页表项无效就把这一页指到驱动哑页。
// STATUS 的 bit4（replay_buffer_empty）：重放缓冲里有挂起的访问时为 0（TRM 第二册第 1047 页；主线驱动没有定义这一位）。
#define RKG_VOPMMU_ST_REPLAY_EMPTY   0x00000010u
#define RKG_VOPMMU_DRAIN_ROUNDS      16u     // 交回排空的轮数上限（出错地址变了才做下一轮）
#define RKG_VOPMMU_DRAIN_POLLS      100u     // 每轮等一次成功判定的轮询次数
#define RKG_VOPMMU_DRAIN_POLL_US     10u     // 两轮轮询之间等的微秒数（一轮最多 1 ms）

// 页表内存的读写（排空写表项用）。表页都是写合并页，只做 32 位对齐的单笔访问；Dir 是目录项下标、Pte 是页表内下标
//   （都 0～1023）。交回与运行期（ISR）用同一份实现：driver/vopmmu.c 读写自己的目录页与页表页，主机单测用模拟内存。
//   没有表、或这一块没有页表页时 RdPte 返回 0（无效表项），WrPte 什么也不写。
typedef struct _RKG_VOPMMU_MEM {
  void     *Ctx;
  uint32_t (*RdDir) (void *Ctx, uint32_t Dir);
  void     (*WrDir) (void *Ctx, uint32_t Dir, uint32_t Ent);
  uint32_t (*RdPte) (void *Ctx, uint32_t Dir, uint32_t Pte);
  void     (*WrPte) (void *Ctx, uint32_t Dir, uint32_t Pte, uint32_t Ent);
  uint32_t   DummyPtEnt;     // 哑页表的目录项值（建表时算好）
  uint32_t   DummyPteEnt;    // 驱动哑页的页表项值
} RKG_VOPMMU_MEM;

// 排空一轮写哪一项（纯函数 RkgVopMmuCalcDrainPlan 的输出）。
#define RKG_VOPMMU_DRAIN_NONE   0u    // 不写表（目录项与页表项都已有效）：只清 TLB 再发命令 5
#define RKG_VOPMMU_DRAIN_DIR    1u    // 目录项无效：写到哑页表
#define RKG_VOPMMU_DRAIN_PTE    2u    // 目录项有效而页表项无效：这一页写到驱动哑页
typedef struct _RKG_VOPMMU_DRAIN_PLAN {
  uint32_t Act;     // RKG_VOPMMU_DRAIN_*
  uint32_t Dir;     // 要写的目录项下标
  uint32_t Pte;     // 要写的页表内下标
  uint32_t Ent;     // 要写的表项值
} RKG_VOPMMU_DRAIN_PLAN, *PRKG_VOPMMU_DRAIN_PLAN;

// 按这一组的 STATUS、出错地址与那一处现在的两个表项，决定这一轮写什么。Status 的页错误位已清时不回写表动作
//   （调用者据此收工）。目录项按有效位判，页表项同样。
uint32_t RkgVopMmuCalcDrainPlan (uint32_t Status, uint64_t FaultAddr, uint32_t DirEnt, uint32_t PteEnt,
                                 uint32_t DummyPtEnt, uint32_t DummyPteEnt, RKG_VOPMMU_DRAIN_PLAN *Out);

// 一组排空的结果。
typedef struct _RKG_VOPMMU_DRAIN_RUN {
  uint32_t Drained;     // 1 = 页错误位为 0 且重放缓冲为空（排空成功），0 = 没有收工（见下面两项）
  uint32_t ReplayPending; // 1 = 页错误位已为 0、重放缓冲仍不为空：Drained 为 0，但这一组已不带页错误
  uint32_t Rounds;      // 做了几轮
  uint32_t Writes;      // 写了几笔表项
  uint32_t Stuck;       // 1 = 这一轮之后出错地址没变，不再做下一轮
  uint32_t Status;      // 最后一次读到的 STATUS
  uint64_t LastIova;    // 最后一次读到的出错 IOVA
} RKG_VOPMMU_DRAIN_RUN, *PRKG_VOPMMU_DRAIN_RUN;

// ISR 的排空（纯代码）：出错地址落在所有已映射区间之外、且这一块的目录项无效时，把目录项改指哑页表。返回 1 = 要写
//   目录项（Out 里是下标与值），0 = 不写。光圈、自管区与恒等窗口的地址由 MAP/UNMAP 与自管区建表负责，ISR 不访问：
//   那几处写同一个目录项的路径都持 `vop_mmu` 互斥体，而 ISR 不持锁——只在"没有任何别的写者"的目录项上写。
uint32_t RkgVopMmuCalcIsrDrain (const RKG_VOPMMU_PLAN *Plan, uint64_t Iova, uint32_t DirEnt, uint32_t DummyPtEnt,
                                RKG_VOPMMU_DRAIN_PLAN *Out);

// 停机交回时的关分页计划（vopmmu_calc.c 的纯函数 RkgVopMmuCalcStopPlan，与执行器 RkgVopMmuStopCb 同源）：
//   CheckOk 为 0（还有使能窗口扫光圈或自管区）时不关分页、留表；两组分页与页错误位都为 0（如 0x18）时什么都不发；
//   其余按先组 1 后组 0 逐组处置——正常组走停顿关分页；带未处理页错误的组（如 0x20b）先照主线发命令 5 再试进入停顿
//   与关分页，进入停顿仍因未映射重触发而超时时，在核对已通过（使能窗口都读恒等窗口）的前提下按强制复位清掉该组，结局
//   是两组分页都关、没有组停在页错误态、不留表；只有强制复位仍失败时才落回留表。
#define RKG_VOPMMU_STOP_KEEP        0u    // 核对未过（或关分页/强制复位本身失败）：不拆表、置泄漏
#define RKG_VOPMMU_STOP_ALREADY_OFF 1u    // 两组分页与页错误位本来就都是 0：一笔命令都不发，仍然拆表
#define RKG_VOPMMU_STOP_CLOSE       2u    // 按先组 1 后组 0 执行关分页（含页错误态的两阶段恢复），成功后拆表

#define RKG_VOPMMU_SGRP_NONE        0u    // 本组已关且无页错误：跳过本组，一笔不发
#define RKG_VOPMMU_SGRP_NORMAL      1u    // 分页已开、无页错误：停顿 → 关分页 → 清屏蔽与目录 → 退停顿（停顿遇故障可退回复位）
#define RKG_VOPMMU_SGRP_FAULT       2u    // 页错误进行中：先命令 5 + 停顿关分页；停顿超时则强制复位（命令 6）+ 清屏蔽

// 计划里一步命令的编码（供单测核对每步命令与先后；Stage 0 = 常规阶段，1 = 停顿失败后的强制复位回退阶段）。
typedef struct _RKG_VOPMMU_STOP_CMD {
  uint8_t Group;      // 0 或 1（组序恒先 1 后 0）
  uint8_t Stage;      // 0 = 主路径，1 = 进入停顿失败且页错误置位时的强制复位回退
  uint8_t Cmd;        // RKG_VID_MMU_CMD_*（0..6）
  uint8_t Pad;
} RKG_VOPMMU_STOP_CMD;

#define RKG_VOPMMU_STOP_CMD_MAX     12u

typedef struct _RKG_VOPMMU_STOP_PLAN {
  uint32_t            Outcome;                        // RKG_VOPMMU_STOP_*
  uint32_t            KeepTable;                      // 1 = 不关或失败后留表，0 = 完成后拆表
  uint32_t            FailOutcome;                    // 执行失败时的去向（恒为 RKG_VOPMMU_STOP_KEEP）
  uint32_t            Order[RKG_VOPMMU_GROUP_COUNT];  // 恒为 { 1, 0 }（先组 1 后组 0）
  uint32_t            Grp[RKG_VOPMMU_GROUP_COUNT];    // 每组分类 RKG_VOPMMU_SGRP_*（下标是组号 0、1）
  uint32_t            CmdCount;                       // Cmd[] 有效项数（KEEP 与 ALREADY_OFF 为 0）
  RKG_VOPMMU_STOP_CMD Cmd[RKG_VOPMMU_STOP_CMD_MAX];   // 按执行先后排出的命令序列
} RKG_VOPMMU_STOP_PLAN, *PRKG_VOPMMU_STOP_PLAN;

uint32_t RkgVopMmuCalcStopPlan (uint32_t CheckOk, uint32_t Status0, uint32_t Status1, RKG_VOPMMU_STOP_PLAN *Out);

// 停机执行器的运行记录：带回计划、哪几组执行了强制复位回退、复位前的故障 STATUS 与最终是否留表。
typedef struct _RKG_VOPMMU_STOP_RUN {
  RKG_VOPMMU_STOP_PLAN Plan;
  uint32_t             ResetMask;                           // bit g = 组 g 因停顿超时且页错误置位走了强制复位
  uint32_t             FaultStatus[RKG_VOPMMU_GROUP_COUNT]; // 走强制复位前读到的 STATUS
  uint32_t             KeepTable;                           // 1 = 留表（核对未过或强制复位仍失败），0 = 可拆表
  RKG_VOPMMU_DRAIN_RUN Drain[RKG_VOPMMU_GROUP_COUNT];       // 每组的排空结果（Rounds 为 0 = 这一组没有页错误，没排）
} RKG_VOPMMU_STOP_RUN, *PRKG_VOPMMU_STOP_RUN;

// 光圈段 UNMAP 与当前使能扫描窗口的命中核对（纯函数 RkgVopMmuCalcUnmapScanHit，paging.c 经驱动侧入口打 W 诊断行）：
//   只核 Enabled 非 0 的窗口（WIN_EN = 0 时硬件保留旧 MST，不算在扫）；Len 为 0 时按起点单字节判，非 0 时按区间相交；
//   SemiPlanar 非 0（Esmart 半平面 YUV）时亮度与色度两个起点/区间任一相交都算命中。
#define RKG_VOPMMU_SCAN_WIN_MAX     8u

typedef struct _RKG_VOPMMU_SCAN_WIN {
  uint32_t Win;         // RKG_DISP_WIN_*（图层窗口号）
  uint32_t Enabled;     // 1 = 窗口使能且所属 VP 在取数；0 = 窗口已关或所属 VP 已停
  uint32_t Ctrl;        // 使能寄存器的读回原值（进日志）
  uint32_t SemiPlanar;  // 1 = Esmart 半平面 YUV，同时核 UvMst
  uint64_t Mst;         // YRGB_MST 读回
  uint64_t Len;         // 亮度/RGB 扫描字节数（0 = 只核起点）
  uint64_t UvMst;       // CBR_MST 读回（SemiPlanar 为 1 时有效）
  uint64_t UvLen;       // 色度扫描字节数（0 = 只核起点）
} RKG_VOPMMU_SCAN_WIN;

typedef struct _RKG_VOPMMU_UNMAP_ITEM {
  uint32_t Index;       // Win[] 下标
  uint32_t Win;         // 图层窗口号
  uint32_t Chroma;      // 0 = 命中 YRGB_MST，1 = 命中 CBR_MST
  uint64_t HitMst;      // 命中的那个 MST
} RKG_VOPMMU_UNMAP_ITEM;

typedef struct _RKG_VOPMMU_UNMAP_HIT {
  uint32_t              Count;                            // 命中的窗口数（0 = 无相交）
  RKG_VOPMMU_UNMAP_ITEM Items[RKG_VOPMMU_SCAN_WIN_MAX];
} RKG_VOPMMU_UNMAP_HIT;

uint32_t RkgVopMmuCalcUnmapScanHit (uint64_t UnmapIova, uint64_t UnmapPages, const RKG_VOPMMU_SCAN_WIN *Win,
                                    uint32_t WinCount, RKG_VOPMMU_UNMAP_HIT *Out);

// 休眠恢复第 2 步：第一个口此刻的 MST 与页表的关系。恢复要在打开任何一组之前把 VOP2 正在读的那个地址安排成可读。
#define RKG_VOPMMU_FW_INSIDE   0u    // 已在恒等窗口里（或没有接管、窗口关着）：直接打开
#define RKG_VOPMMU_FW_ADD      1u    // 不在恒等窗口、也不与光圈或自管区重叠：补一段恒等表项再打开
#define RKG_VOPMMU_FW_CLOSE    2u    // 与光圈或自管区重叠，或越过 4 GiB：先关第一个口桌面窗口再打开

// 一份恢复计划：每组的动作（RkgVopMmuCalcRestore 的结论）与第一个口那个窗口的处置，以及要补的恒等窗口的地址与
// 长度（Fw == ADD 时用）与它覆盖的目录项范围。
typedef struct _RKG_VOPMMU_RESUME {
  uint32_t Action[RKG_VOPMMU_GROUP_COUNT];   // RKG_VOPMMU_RESTORE_*
  uint32_t Fw;                                // RKG_VOPMMU_FW_*
  uint64_t FwPa;                              // 第一个口此刻的 MST（Fw == ADD 时补这一段）
  uint64_t FwLen;                             // 这一段扫的字节数
  uint32_t IdDirFirst;                        // Fw == ADD 时要补的恒等窗口的首个目录项
  uint32_t IdDirLast;                         // 末个目录项
} RKG_VOPMMU_RESUME, *PRKG_VOPMMU_RESUME;

// 算恢复计划（"休眠恢复"第 1、2 步）：逐组分类，再看第一个口此刻的 MST（Port0Pa，0 = 没有接管或窗口
// 关着）与它扫的长度（Port0Len；0 = 不知道，按关窗口处理）。DirPa 是本驱动目录页的物理地址。返回 1 = 算好；0 = 参数
// 为空。
uint32_t RkgVopMmuCalcResume (const RKG_VOPMMU_PLAN *Plan, uint64_t DirPa, uint32_t Status0, uint32_t Dte0,
                              uint32_t Status1, uint32_t Dte1, uint64_t Port0Pa, uint64_t Port0Len,
                              RKG_VOPMMU_RESUME *Out);

// 恢复的步骤。Steps 里的每一项：种类编在 [15:8]，组号编在 [7:0]。次序是"先安排第一个口扫的地址（补恒等窗口或关
// 桌面窗口），再逐组打开或换目录（先组 0 后组 1），最后按现有分类重写桌面"。
#define RKG_VOPMMU_RSTEP_FW      0u    // 补恒等窗口（Fw == ADD）或关第一个口桌面窗口（Fw == CLOSE）
#define RKG_VOPMMU_RSTEP_OPEN    1u    // 打开这一组的分页
#define RKG_VOPMMU_RSTEP_SWITCH  2u    // 换这一组的目录
#define RKG_VOPMMU_RSTEP_DESK    3u    // 按现有分类重写桌面
static __inline uint32_t
RkgVopMmuCalcRStep (uint32_t Kind, uint32_t Group)
{
  return (Kind << 8) | (Group & 0xFFu);
}

// 按计划排步骤。返回步数；Steps 为空或 Max 不够时返回 0。
uint32_t RkgVopMmuCalcResumeOrder (const RKG_VOPMMU_RESUME *In, uint32_t *Steps, uint32_t Max);

// 写表之后要不要当场清整表（第 5 步）：两组分页都开着且窗口已映射时当场清（表项立即生效），否则记
// "待清"，由下一次打开分页的步骤表带过去。MAP/UNMAP、自管区的映射与恢复时补恒等表项共用这一条判定。
static __inline uint32_t
RkgVopMmuCalcZapNeeded (uint32_t PagingLive, uint32_t WindowMapped)
{
  return (PagingLive != 0u && WindowMapped != 0u) ? 1u : 0u;
}

// ---- 光圈的映射与撤下（"上屏"第 1～6 步与"换下"第 2～3 步） ------------------------------------------------
// 光圈是第 1 段（段号即 RKG_SEG_APERTURE）：上屏时 VidMm 在读这一段的页时才发 MAP，换下后发 UNMAP。
#define RKG_VOPMMU_SEG_APERTURE   1u

// 一个 MAP/UNMAP 请求，字段按 WDK 的 DXGKARG_BUILDPAGINGBUFFER 的 MapApertureSegment / UnmapApertureSegment 原样填
// （[SDK: shared/d3dkmddi.h]）。CacheCoherent 与 hAllocation 只进日志：光圈的翻译由页表决定，表项编码不分
// 缓存属性，hAllocation 为空（主表面或 DMA 缓冲）仍然映射（T7 段）。
typedef struct _RKG_VOPMMU_APREQ {
  uint32_t Map;             // 1 = MAP（上屏），0 = UNMAP（换下）
  uint32_t SegmentId;       // DDI 的 SegmentId
  uint64_t OffsetInPages;   // DDI 的 OffsetInPages（SIZE_T）
  uint64_t NumberOfPages;   // DDI 的 NumberOfPages（SIZE_T）
  uint32_t HaveMdl;         // MAP：pMdl 非空
  uint32_t MdlOffset;       // MAP：MDL 的 PFN 数组下标（页号，不是字节）
  uint64_t MdlPages;        // MAP：MDL 的页数（MmGetMdlByteCount >> 12）
  uint32_t CacheCoherent;   // MAP：Flags.CacheCoherent（0 或 1）
  uint32_t HaveAllocation;  // hAllocation 非空
  uint64_t DummyPa;         // UNMAP：VidMm 给的 DummyPage（撤下之后表项指向它）
} RKG_VOPMMU_APREQ;

// 写一个页表项的回调：驱动写进页表对象（vopmmu.c），主机单测写进模拟数组。Dir 是目录项下标，Pte 是页表内下标。
typedef struct _RKG_VOPMMU_PTE_SINK {
  void     *Ctx;
  void    (*Set) (void *Ctx, uint32_t Dir, uint32_t Pte, uint32_t Ent);
} RKG_VOPMMU_PTE_SINK;

// MAP 的页物理地址来源：Index 是 MDL 内的页号（调用者已加 MdlOffset），回这一页的物理地址。
typedef struct _RKG_VOPMMU_PA_SRC {
  void     *Ctx;
  uint64_t (*Get) (void *Ctx, uint32_t Index);
} RKG_VOPMMU_PA_SRC;

// 映射与撤下的结果。非 OK 时一个表项也不写、不清 TLB，调用者写日志（对象、字段与取值）并返回 STATUS_SUCCESS：WDK 规定
// BuildPagingBuffer 只在 DMA 缓冲不够时失败，别的失败码系统按致命错误处理；VidMm 之后仍认为这一段已经映射或撤下。
#define RKG_VOPMMU_AP_OK        0u    // 表项已写
#define RKG_VOPMMU_AP_SEG       1u    // 段号不是 1
#define RKG_VOPMMU_AP_RANGE     2u    // 页数 0，或 OffsetInPages + NumberOfPages 越过光圈页数
#define RKG_VOPMMU_AP_MDL       3u    // MAP 的 MDL 为空，或 MdlOffset + NumberOfPages 越过 MDL 页数
#define RKG_VOPMMU_AP_DUMMY     4u    // UNMAP 的哑页为 0 或非页对齐（写进去就是无效表项，VOP2 读到会报页错误）
#define RKG_VOPMMU_AP_NOTREADY  5u    // 页表未建（就绪位不参与判定）

// 核对并写一个 MAP/UNMAP 请求的表项（纯代码）：MAP 逐页写 RkgVopMmuCalcEnt(Pa)，UNMAP 逐页写
// RkgVopMmuCalcEnt(Req->DummyPa)。先核对后写：返回非 OK 时 Sink 一次也没被调。Built 为 1 就写，不看就绪位：显示引擎
// 复位期间就绪为 0 而表还在，这段时间的 MAP/UNMAP 也要进表，复位之后按同一张表重新打开分页。
uint32_t RkgVopMmuCalcApWrite (const RKG_VOPMMU_PLAN *Plan, uint32_t Built,
                               const RKG_VOPMMU_APREQ *Req, const RKG_VOPMMU_PA_SRC *Pa,
                               const RKG_VOPMMU_PTE_SINK *Sink);

// 一个故障地址落在哪一个区间（DPC 写故障行用）。按优先级：光圈、驱动自管区、固件恒等窗口、都不在。
#define RKG_VOPMMU_IV_OTHER     0u    // 不在任何一个已映射的区间里：目录项无效或恒等窗口没建
#define RKG_VOPMMU_IV_APERTURE  1u    // 光圈内：表项由 VidMm 的 MAP/UNMAP 写
#define RKG_VOPMMU_IV_SELF      2u    // 驱动自管区 [0, 0x0400_0000)：保护区、光标缓冲、3D 表缓冲、蓝屏缓冲
#define RKG_VOPMMU_IV_IDENTITY  3u    // 固件帧缓冲的恒等窗口（IOVA = 物理地址）
static __inline uint32_t
RkgVopMmuCalcInterval (const RKG_VOPMMU_PLAN *Plan, uint64_t Iova)
{
  uint64_t First;
  uint64_t End;

  if (Plan == NULL) {
    return RKG_VOPMMU_IV_OTHER;
  }
  if (Iova >= Plan->ApertureBase && Iova < Plan->ApertureBase + (uint64_t)Plan->ApertureSize) {
    return RKG_VOPMMU_IV_APERTURE;
  }
  if (Iova < (uint64_t)RKG_VOPMMU_SELF_SIZE) {
    return RKG_VOPMMU_IV_SELF;
  }
  if (Plan->Identity != 0u) {
    First = (uint64_t)Plan->IdDirFirst << 22;
    End = ((uint64_t)Plan->IdDirLast + 1u) << 22;
    if (Iova >= First && Iova < End) {
      return RKG_VOPMMU_IV_IDENTITY;
    }
  }
  return RKG_VOPMMU_IV_OTHER;
}

// ---- 步骤表与执行器：VOP 的 Bank（复用视频 IOMMU 的打开、关闭、切换与清除 TLB 的表） --------------------------------
// 复用 docs/video/iommu/rk-iommu/design.md 的三张步骤表与执行器（"复用视频的第 2 版 IOMMU 步骤表"）：同一
//   IP、同一组内偏移与判定，只按一份新的 Bank 生成。两组在窗口内 +0x000 与 +0x100，各 0x80 字节的间隔，组内偏移与
//   视频相同（0x00 DTE_ADDR、0x04 STATUS、0x08 COMMAND、0x0C PAGE_FAULT_ADDR、0x18 INT_CLEAR、0x1C INT_MASK、
//   0x20 INT_STATUS、0x24 AUTO_GATING）。寄存器组取主机单测与驱动共用的一个新值（视频的 16 个取值已被各单元占用）。
//   驱动侧的 MMIO 回调在 vopmmu.c；本头与 vopmmu_calc.c 只有纯代码，主机单测用模拟寄存器运行同一份表。
#define RKG_VID_SP_VOP_MMU        16u
static const uint16_t RkgVopMmuGroupBase[RKG_VOPMMU_GROUP_COUNT] = { 0x000u, 0x100u };

// VOP 的 Bank：GateNoCheck = 1（AUTO_GATING 只写不核，见 rk_iommu_v2.h 的 RKG_VID_MMU_BANK），ForceReset 由调用者
//   按接管读回决定（RkgVopMmuCalcForceReset），所以打开入口每次复制一份 Bank 再填这一项。2 组且强制复位的组合在本
//   项目里第一次出现（视频用到强制复位的两个单元都只有 1 组），复位按组插在该组自己的打开步骤之前。
struct _RKG_VID_SEQ_CB;
struct _RKG_VID_MMU_RUN;
struct _RKG_VID_MMU_SW_RUN;
struct _RKG_ENGINE;
struct _MDL;              // MAP 的 pMdl：本头不引用 WDK 的 MDL 类型（单独成行声明，否则参数表里首次见到标签会报 C4115）

// 打开两组分页（vopmmu_calc.c 的纯入口，PASSIVE）：Dte 是目录页物理地址的编码。返回 rk_iommu_v2.h 的
//   RKG_VID_MMU_OK / FAILED / ROLLED / BROKEN。第 8 步（打开分页）的轮询等不到时把两组的
//   AUTO_GATING bit1（mmu_cfg_mode）置 1 后重试一次（不再强制复位）：bit1 为 0 时命令要等某个 VP 的帧起点才生效。
//   *CfgModeSet（可空）返回 1 = 这一趟置过 bit1；两组的 bit1 本来就是 1 时不重试，原样返回失败。
uint32_t RkgVopMmuPagingOnCb (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t ForceReset, uint32_t Dte,
                              struct _RKG_VID_MMU_RUN *Run, uint32_t *CfgModeSet);

// 关闭两组分页（先组 1 后组 0）。分页没开的组按已关闭返回。返回码同 RkgVopMmuPagingOnCb。
uint32_t RkgVopMmuPagingOffCb (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx, struct _RKG_VID_MMU_RUN *Run);

// 排空一组（交回路径，纯代码）：页错误位为 1 时按 RkgVopMmuCalcDrainPlan 写表项、清整表、发命令 5，轮询 STATUS 的
//   页错误位为 0 与重放缓冲位为 1；出错地址变了才做下一轮，最多 RKG_VOPMMU_DRAIN_ROUNDS 轮。返回 1 = 排空成功。
//   Mem 为空时不做（调用者据此照旧走强制复位）。不分配、不取锁、不写日志（只用调用者的回调与 Cb->DelayUs）。
uint32_t RkgVopMmuDrainGroup (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx, const RKG_VOPMMU_MEM *Mem, uint32_t Group,
                              RKG_VOPMMU_DRAIN_RUN *Out);

// 停机交回时的关分页执行器（先组 1 后组 0，带页错误进行中时的强制复位回退）：先按 Mem 排空页错误位为 1 的组
//   （RkgVopMmuDrainGroup），再按 RkgVopMmuCalcStopPlan 算计划并执行；返回 RKG_VID_MMU_OK 表示两组分页与页错误态都已
//   清零（含本来就是 0x18 的空操作），非 0 表示核对未过或强制复位仍失败。Mem 为空时跳过排空（照旧直接走强制复位）。
uint32_t RkgVopMmuStopCb (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t CheckOk,
                          struct _RKG_VID_MMU_RUN *Run, const RKG_VOPMMU_MEM *Mem, RKG_VOPMMU_STOP_RUN *StopOut);

// 换目录（进入时分页已开而目录不是本驱动的那张）：停顿 → 写目录 → 清 TLB → 退出停顿。返回 1 = 换好，0 = 失败。
uint32_t RkgVopMmuDirSwitchCb (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Dte,
                               struct _RKG_VID_MMU_SW_RUN *Run);

// 只打开一组、只换一组的目录（休眠恢复按逐组的分类执行，"休眠恢复"第 1 步）：组号由调用者给，表与
// 两组版本是同一份（打开表先组 0 后组 1 的次序在调用者一侧）。打开一组不带强制复位：休眠恢复时那个组的分页没开，
// 窗口按物理地址读，复位没有意义。返回码同 RkgVopMmuPagingOnCb 与 RkgVopMmuDirSwitchCb。
uint32_t RkgVopMmuPagingOnGroupCb (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Dte, uint32_t Group,
                                   struct _RKG_VID_MMU_RUN *Run);
uint32_t RkgVopMmuDirSwitchGroupCb (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Dte, uint32_t Group,
                                    struct _RKG_VID_MMU_SW_RUN *Run);

// 清除整表：两组各写一笔命令 4，写入即完成、不轮询。
void RkgVopMmuZapTlbCb (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx);

// ---- 故障中断（显示 ISR 的 MMU 分支与风暴保护） --------------------------------------------------------
// 一帧内同一组超过 256 次页错误就是风暴（常量写进模块文档）：ISR 把两组 INT_MASK 写 0；下一个垂直同步时 STATUS 的
//   页错误位仍为 1 的组先发一次"页错误已处理"，再把两组屏蔽写回 3。阈值以内每次页错误都清整表并发"页错误已处理"，
//   画面继续。计数按"自上次垂直同步"清零。
#define RKG_VOPMMU_STORM_LIMIT    256u
#define RKG_VOPMMU_IRQ_MASK       0x00000003u    // 页错误与总线错误中断都开
// STATUS 的 [10:6] page_fault_bus_id：最近一次页错误是哪个主设备发的（TRM 原文 "Index of master responsible for last
//   page fault"）。写回的两个 AXI id 是 wb_yrgb_id 0xD、wb_uv_id 0xE（WB_CTRL0 的复位值），故障行原样写出这 5 位。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:23664-23680（VOP2_MMU0_STATUS）]
#define RKG_VOPMMU_ST_BUS_ID_SHIFT 6u
#define RKG_VOPMMU_ST_BUS_ID_MASK  0x1Fu

// ISR 与 DPC 之间的状态。ISR（DIRQL）是计数的唯一写者，DPC 只读；Claim 由生命周期路径经 RkgVopMmuIrqClaim 改。
typedef struct _RKG_VOPMMU_IRQ {
  uint32_t Claim;          // 1 = 认领标志：置起之前 ISR 与垂直同步入口都不读写寄存器、不改计数
  uint32_t Page[2];        // 自上次垂直同步的页错误次数（组 0、组 1）
  uint32_t Bus[2];         // 自上次垂直同步的总线错误次数
  uint32_t Masked;         // 1 = 风暴保护已把两组 INT_MASK 写 0，等下一个垂直同步恢复
  uint32_t StormGroup;     // 触发风暴的一组
  uint32_t StormIova;      // 触发风暴的那一次页错误的 IOVA
  uint32_t LastIova[2];    // 每组最近一次故障的 IOVA（PAGE_FAULT_ADDR）
  uint32_t LastWrite[2];   // 每组最近一次页错误由写访问引起（1）还是读（0）
  uint32_t LastStatus[2];  // 每组最近一次页错误时 STATUS 的原值（含 [10:6] page_fault_bus_id）
  uint32_t Total[2];       // 每组的页错误累计（ISR 递增，只在 RkgVopMmuIsrReset 清零；垂直同步不清）
  uint32_t Logged[2];      // DPC 已经写过详尽的一行（每组只写第一次）
  uint32_t Drain[2];       // 每组由 ISR 把目录项改指哑页表的次数（累加，进 DPC 的故障行）
  uint32_t StormLogged;    // DPC 已经写过风暴那一行（恢复之后清回 0）
} RKG_VOPMMU_IRQ, *PRKG_VOPMMU_IRQ;

// 认领标志的置起与清除（生命周期路径调用；被中断同步保护）。
void RkgVopMmuIrqClaim (uint32_t On);

// ISR 的 MMU 分支的核心（DIRQL，纯代码，vopmmu_calc.c）：照主线的次序读两组 INT_STATUS；有位时读 PAGE_FAULT_ADDR
//   与 STATUS，页错误先把出错地址按 Mem 排空（RkgVopMmuCalcIsrDrain：只在所有已映射区间之外、目录项无效时把目录项改
//   指哑页表；写在清整表与命令 5 之前），再写命令 4（清整表）与命令 5（页错误已处理），有总线错误只计数，最后按读到的
//   INT_STATUS 写 INT_CLEAR。返回 1 = 认领了中断。认领标志为 0 时返回 0，不读不写。Plan 或 Mem 为空时不做排空（只照旧发
//   两条命令）。驱动侧入口见下面的 RkgVopMmuIrqHandle。
uint32_t RkgVopMmuIsrRun (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VOPMMU_IRQ *Irq,
                          const RKG_VOPMMU_PLAN *Plan, const RKG_VOPMMU_MEM *Mem);

// 垂直同步的核心（DIRQL，纯代码）：风暴之后恢复屏蔽，STATUS 的页错误位仍为 1 的组先发一次"页错误已处理"，再把两组
//   屏蔽写回 3；两组的每帧计数清零。驱动侧入口见 RkgVopMmuIrqFrame。
void RkgVopMmuIsrVsync (const struct _RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VOPMMU_IRQ *Irq);

// ISR 的 MMU 分支（DIRQL，vopmmu.c）：窗口没映射或认领标志为 0 时返回 0。返回 1 = 认领了中断。
uint32_t RkgVopMmuIrqHandle (void);

// 垂直同步（DIRQL，vopmmu.c，三个 VP 每次都调）。
void RkgVopMmuIrqFrame (void);

// 把状态清零（建表或认领标志清除时用）：计数、屏蔽与最近一次故障全部归 0。
void RkgVopMmuIsrReset (RKG_VOPMMU_IRQ *Irq);

// DPC 写故障行（DISPATCH）：每组第一次写全（组号、IOVA、读或写、落在哪个区间），之后只计数；风暴与恢复各写一行。
void RkgVopMmuIrqLog (void);

// ---- vopmmu.c 的入口（映射、只读探测、解除、页表对象；device.c 与 dispout_core.c 调用） ---------------------------
// 寄存器步骤的驱动侧入口（vopmmu.c）：提供 vop_mmu 窗口的 MMIO 回调，与上面的纯入口同一份表。窗口没映射时不访问
// 寄存器、写一行 'W'（同一原因只写第一次），结果按失败返回。
// 打开两组分页（PASSIVE）：ForceReset 由调用者按 RkgVopMmuCalcForceReset 的读回决定；*CfgModeSet（可空）返回 1 =
// 第 8 步超时后置过 AUTO_GATING bit1 并重试。返回 rk_iommu_v2.h 的 RKG_VID_MMU_OK / FAILED / ROLLED / BROKEN。
uint32_t RkgVopMmuPagingOn (uint32_t ForceReset, uint32_t Dte, struct _RKG_VID_MMU_RUN *Run, uint32_t *CfgModeSet);
uint32_t RkgVopMmuStop (uint32_t CheckOk, struct _RKG_VID_MMU_RUN *Run, RKG_VOPMMU_STOP_RUN *StopOut);
void     RkgVopMmuZapTlb (void);


// 本头要进主机单测，原型一律用双模式类型：RKG_VOPMMU_WIN 与 RKG_VOPMMU_PLAN 在上面，其余是 void/char/uint32_t，
// 引擎按前置声明用指针（vopmmu.c 包含它时已含 wddmif.h）。

// StartDevice 解析完资源表后调一次（device.c 的 GpuParseResources）：整份覆盖识别结果，每次都清掉上一次的值
// （同一设备重启时表可能换）。映射不在这一步做：跟随显示上下文的生命周期，在 RkgDispCreate 里建。
void RkgVopMmuSetWindow (const RKG_VOPMMU_WIN *Win);

// 建映射（dispout_core.c 的 RkgDispCreate）：_CRS 里有这一块时按资源基址与长度映射，没有或长度不足时按固定地址
// 0xFDD97E00/0x200 自映射并写 'W'（同 Gamma 窗口的先例）；映射失败留空，探测关闭，显示仍然。可重复调。
void RkgVopMmuCreate (void);

// 解除映射（dispout_core.c 的 RkgDispDestroy）。没有映射时是空操作。
void RkgVopMmuDestroy (void);

// 只读探测（dispout_core.c 的 RkgDispStart 接管时与 RkgDispStop 交回完成后各调一次）：读两组各 5 个寄存器，与
// 调用者读好的 VOP2 SYS_CTRL_AXI_LUT_CTRL_IMD（RKG_VOPMMU_VOP2_AXI_LUT_CTRL 的值）一起写一行 vopmmu: 日志。
// Level 是日志级别（'I' / 'W'），When 是时机（"takeover" / "stop"）。只读不写寄存器；窗口没映射时不读、不写行。
// Regs 非空时回填这一遍的读数（接管据它决定发不发强制复位）。
typedef struct _RKG_VOPMMU_REGS {
  uint32_t DteAddr[RKG_VOPMMU_GROUP_COUNT];
  uint32_t Status[RKG_VOPMMU_GROUP_COUNT];
  uint32_t IntMask[RKG_VOPMMU_GROUP_COUNT];
  uint32_t IntStatus[RKG_VOPMMU_GROUP_COUNT];
  uint32_t AutoGating[RKG_VOPMMU_GROUP_COUNT];
} RKG_VOPMMU_REGS, *PRKG_VOPMMU_REGS;

void RkgVopMmuProbe (char Level, const char *When, uint32_t Vop2LutCtrl, RKG_VOPMMU_REGS *Regs);

// ---- GPU 电源域断电/上电那一刻两组 vop_mmu 的读数（诊断，只读，不改任何行为） -------------------
// 开发板实测（重启 GPU 设备）：停机先断 GPU 电源域（GpuQuiesce），组 0 那时还带着
//   一笔写缺页（交回前 STATUS 0x32b：分页开、页错误进行中、写、bus id 0x0c，IOVA 0）；420 ms 之后显示交回才把它排空
//   （1 轮、1 笔表项、不强制复位），下一次固件启动照样起不来。交回记录只有交回那一刻的读数，分不出"GPU 断电时有没有组
//   带着页错误"，所以在 GPU 电源域断电之前（hw.c GpuPowerSeqOff，电源域还开着、断电写之前）读一遍记下，GPU 再上电
//   （GpuPowerSeqOn 的 P4 之后）再读一遍、只写日志。交回记录带上"交回之前 GPU 断过电、断电那一刻两组的读数"
//   （GPU 上电之后的交回不带）。只在接管探测读过两组之后读（RkgVopMmuProbe 置位、RkgVopMmuDestroy 清零）：那之前 VOP2
//   可能没被固件上电，读寄存器有挂总线的风险（文件头"电源域可能断电的时机一律不读"）。
typedef struct _RKG_VOPMMU_SNAP {
  uint32_t Have;                              // 1 = 有这一次读（断电记录：断过一次电）
  uint32_t Mapped;                            // 1 = 读的时候窗口已映射且接管探测读过，下面是读数；0 = 没有读
  uint32_t Status[RKG_VOPMMU_GROUP_COUNT];    // 两组 STATUS
  uint32_t FaultIova[RKG_VOPMMU_GROUP_COUNT]; // 页错误位为 1 的组读 PAGE_FAULT_ADDR，否则 0
} RKG_VOPMMU_SNAP;

// 此刻两组的读数（Have 恒为 1；Mapped 为 0 时没有读任何寄存器）。返回 Mapped。
uint32_t RkgVopMmuSnapNow (RKG_VOPMMU_SNAP *Out);
// GPU 电源域断电之前（On = 0）与上电之后（On = 1）调（hw.c）：读两组、写一行 vopmmu: 日志；On = 0 时把读数记作
//   "最近一次 GPU 断电"并置"断电中"，On = 1 时清"断电中"。PASSIVE；不取锁、不分配、不写寄存器。
void RkgVopMmuNoteGpuPower (uint32_t On);
// 这份映像里最近一次 GPU 断电那一刻的读数（Have 为 0 = 本映像里还没断过）。
void RkgVopMmuGpuOffGet (RKG_VOPMMU_SNAP *Out);
// 一组 STATUS 的读法写成文字（日志用）：位义同 rk_iommu_v2.h 的 RKG_VID_MMU_ST_*、本头的 RKG_VOPMMU_ST_REPLAY_EMPTY 与
//   RKG_VOPMMU_ST_BUS_ID_*，IDLE 是 bit3（主线 RK_MMU_STATUS_IDLE）。页错误位为 1 时接上方向、出错 IOVA 与 bus id。
void RkgVopMmuStatusText (uint32_t Status, uint32_t FaultIova, char *Buf, uint32_t Size);

// ---- 上一次停机交回的结局（固件启动失败时的关联行用） -----------------------------------------------------------------
// 固件启动失败与"上一个上下文里显示 IOMMU 的某一组带着页错误被强制复位"是同一个现场的两端，两者的读数要写进同一行才
//   能对上。这里记下交回时的强制复位掩码、两组最后的 STATUS 与出错 IOVA，
//   driver/fw.c 的 GpuFwStartFailReport 在启动失败时连同 PMU 0x118、0x120 与两组 vop_mmu 的当前 STATUS 写一行。
//   出错 IOVA 在关分页之前读：强制复位会清掉 PAGE_FAULT_ADDR。
// 读写都在 PASSIVE：写者是 RkgVopMmuStop（停机交回，持 `vop_mmu` 互斥体），读者是固件启动失败的那一行。
typedef struct _RKG_VOPMMU_HANDBACK {
  uint32_t Have;                              // 1 = 有过一次交回记录（同一个适配器上下文里至少关过一次分页）
  uint32_t ResetMask;                         // 交回时执行了强制复位的组：bit0 组 0、bit1 组 1
  uint32_t Status[RKG_VOPMMU_GROUP_COUNT];    // 两组交回时的 STATUS（强制复位的组取复位前那一刻的读数）
  uint64_t FaultIova;                         // 交回前最后一次页错误的 IOVA；交回时没有页错误为 0（IOVA 0 的页错误
                                              //   同样是 0：看 Status 的页错误位分）
  uint32_t FaultGroup;                        // 上面那个 IOVA 属于哪一组
  uint32_t Version;                           // 记录的版本：这份映像写的是 RKG_VOPMMU_HANDBACK_VERSION，读回的按值里的
  RKG_VOPMMU_SNAP GpuOff;                     // 交回之前 GPU 电源域断电那一刻两组的读数；Have 为 0 = 交回时 GPU 没有
                                              //   处在驱动断的电里（开着，或 BROKEN 时没断）。版本 1 的记录没有这一项
} RKG_VOPMMU_HANDBACK;

// 取上面那份记录。不读写寄存器、不取锁、不分配、不写日志；没有记录时 Have 为 0，其余字段为 0。
void RkgVopMmuHandbackGet (RKG_VOPMMU_HANDBACK *Out);

// 固件启动失败时接在 fw: vop_mmu link 行之后的三行（driver/fw.c 的 GpuFwStartFailReport 调）：上一次交回时两组的读法、
//   交回之前 GPU 电源域断没断电与断电那一刻两组的读法、此刻两组与这份映像里最近一次 GPU 断电的读法。Hb 为空或 Have 为 0
//   时第一、二行写"没有交回记录"；Src 是记录的来处（日志用）。只读两组寄存器（同 RkgVopMmuSnapNow 的前提）。
void RkgVopMmuLogPowerOrder (const RKG_VOPMMU_HANDBACK *Hb, const char *Src);

// ---- 交还记录的持久化：跨驱动映像重载 -------------------------------------------------------------------------------
// 交还记录只放在文件级静态里不够：PnP 重启 GPU 设备时驱动映像会被重载（日志里能看到重新装载与 DXGK 初始化的行），静态
//   变量随之清空，固件启动失败那一行就查不到上一次交还的现场（开发板实测：注入复现成功的那次重启之后，关联行写的是
//   "这份上下文里没有交回记录"）。所以交还时把记录写进该设备硬件键下的一个易失子键，固件启动失败时读回；读不到时那一行
//   退回"这份上下文里没有交回记录"。标为易失是为了整机重启之后不留：它要跨的是映像重载，不是重启。
#define RKG_VOPMMU_HANDBACK_STORE_SUB    L"RkgVopMmuHandback"   // 设备硬件键下的易失子键
#define RKG_VOPMMU_HANDBACK_STORE_VALUE  L"Last"                // 子键下的值（REG_BINARY）
#define RKG_VOPMMU_HANDBACK_MAGIC        0x5642484Bu           // 记录开头的标识（'V' 'B' 'H' 'K'）
#define RKG_VOPMMU_HANDBACK_VERSION      2u                    // 2：在版本 1 之后接 GPU 断电那一刻的读数
#define RKG_VOPMMU_HANDBACK_BYTES        64u                   // 一条记录的字节数（这份映像写的版本）
#define RKG_VOPMMU_HANDBACK_V1_BYTES     40u                   // 版本 1 的字节数（升级驱动之前写进易失子键的那份）

// 按固定字节序打包与解包（小端、逐字节写，与结构体的对齐和填充无关）。Pack 回写了几个字节（缓冲不够返回 0），总写
//   版本 2；Unpack 返回 1 = 是一条完整记录（版本 1 或 2；版本 1 的 GpuOff 全 0），0 = 不是本驱动的记录或长度不对
//   （调用者当"读不到"）。
uint32_t RkgVopMmuCalcHandbackPack (const RKG_VOPMMU_HANDBACK *In, void *Buf, uint32_t Size);
uint32_t RkgVopMmuCalcHandbackUnpack (const void *Buf, uint32_t Size, RKG_VOPMMU_HANDBACK *Out);

// 解包为什么不成：Unpack 返回 0 时调用者要写出原因（拒绝要写原因），这里给原因码与名字。
// 记录开头的三项（标识、版本、长度）另有 Hdr 取原值，供日志写出字段的取值（字节数不够时对应项为 0）。
#define RKG_VOPMMU_HB_WHY_OK      0u   // 是一条完整记录
#define RKG_VOPMMU_HB_WHY_NULL    1u   // 缓冲为空
#define RKG_VOPMMU_HB_WHY_SHORT   2u   // 值的字节数不够一条记录
#define RKG_VOPMMU_HB_WHY_MAGIC   3u   // 标识不是本驱动写的（不是 'V' 'B' 'H' 'K'）
#define RKG_VOPMMU_HB_WHY_VERSION 4u   // 版本不是本驱动认识的
#define RKG_VOPMMU_HB_WHY_LEN     5u   // 记录里写的长度不是一条记录的字节数
#define RKG_VOPMMU_HB_WHY_COUNT   6u
uint32_t RkgVopMmuCalcHandbackWhy (const void *Buf, uint32_t Size);
void RkgVopMmuCalcHandbackHdr (const void *Buf, uint32_t Size, uint32_t *Magic, uint32_t *Version, uint32_t *Length);
const char *RkgVopMmuCalcHandbackWhyName (uint32_t Why);

// 关联行用哪一份记录：先用在存储里读回的那一份（跨映像重载仍在），它没有时用这份映像里的，都没有返回 0（关联行退回
//   "这份上下文里没有交回记录"）。Stored 为空表示读不到存储。
uint32_t RkgVopMmuCalcHandbackPick (const RKG_VOPMMU_HANDBACK *Memory, const RKG_VOPMMU_HANDBACK *Stored,
                                    RKG_VOPMMU_HANDBACK *Out);

// 把这份映像里的记录写进设备硬件键下的易失子键（Pdo 是设备的物理设备对象；PASSIVE，交还之后调，每次覆盖）。
//   失败写一行 'W' 说明对象、值与状态码（同一原因只写第一次），不影响交回本身。
void RkgVopMmuHandbackSave (void *Pdo);

// 从设备硬件键下的易失子键读回（PASSIVE）。返回 1 = 读到一条完整记录；0 = 没有（子键或值不存在是正常情形：本次开机还没有
//   交还过，不写日志）。
uint32_t RkgVopMmuHandbackLoad (void *Pdo, RKG_VOPMMU_HANDBACK *Out);

// 两组 STATUS 的即时读数（只读寄存器）：返回 1 = 窗口已映射，两个值有效；返回 0 = 没有映射，两个值都返回 0。任何 IRQL 可调。
uint32_t RkgVopMmuStatusNow (uint32_t *Status0, uint32_t *Status1);

// 两组 INT_MASK 的写（生命周期路径调用）：On = 1 写 3（页错误与总线错误都开），On = 0 写 0。打开分页的步骤表已把
// 两组写 0，接管要等认领标志置起之后才写 3；关闭分页要先写 0、经中断同步清标志，再关。窗口没映射时不写（写一行 'W'，
// 同一原因只写第一次）。打开路径的每一笔写之前写 'D' 并落盘（同视频上电链）。
void RkgVopMmuIrqMask (uint32_t On);

// ---- 页表对象（vopmmu.c，只有内存分配，不访问 vop_mmu 的寄存器） --------------------------------------------------------
// 引擎按前置声明用指针：本头进主机单测，不包含 render.h。
struct _RKG_ENGINE;

// 建表（接管路径在读到 FwScanPa 之后调）：算规划，从表页缓存要一张目录页、光圈全部 256 张页表页、恒等窗口的页表
// 页与一张驱动哑页；光圈的表项全部指向哑页，恒等窗口按 IOVA = 物理地址填表项，其余目录项无效。写表之后只做一次
// dsb，不做 DC 清理（表页是写合并页，同视频的空页目录）。可重复调：先拆上一次的。PASSIVE。
// 返回码（三种取值：拒绝重建与建表失败必须分开）：
#define RKG_VOPMMU_BUILD_FAILED   0u   // 建表失败：已分配的页全部还掉、对象留空，写一行 'W'（对象、字段与取值）
#define RKG_VOPMMU_BUILD_OK       1u   // 表建好
#define RKG_VOPMMU_BUILD_REFUSED  2u   // 拒绝重建：上一次故意留下的表还在（可能还有组按它读），一个页也没动、也没拆
// 返回 FAILED 或 REFUSED 时调用者都不打开分页；REFUSED 时不得调 RkgVopMmuTableTearDown（那会释放还可能有组在读的页）。
uint32_t RkgVopMmuTableBuild (struct _RKG_ENGINE *Eng, uint64_t FwScanPa, uint64_t FwLen);

// 拆表（停机交回确认之后与设备删除时调）：清"已建好"、等不拿锁的读者全部离开，再释放建表要到的页表页、目录页与哑页。
// 没有建表时是空操作。PASSIVE（等待读者时以 1 ms 的间隔让出 CPU，上限 1000 ms；到时仍有读者则不还页、写一行 'E'，
// 这些页泄漏到重启）。
void RkgVopMmuTableTearDown (struct _RKG_ENGINE *Eng);

// 记下"这张表被故意留下、可能还有组按它读"（接管回退关闭失败、交回核对不通过、关闭分页失败三处调用）：此后
// RkgVopMmuTableBuild 拒绝重建，直到重启。理由：重建会先拆旧的，释放还可能有组在读的页（use after free）。
// 回累计的泄漏次数（含这一次）；计数与这张标志都是文件静态值，不随设备重启清零。
uint32_t RkgVopMmuKeepTable (void);

// 累计的 vop_mmu 分页泄漏次数（停设备的汇总行用）。
uint32_t RkgVopMmuLeakCount (void);

// 表的只读查询：建好时返回 1，*Plan 是本驱动目录页的规划（拷贝一份）。
uint32_t RkgVopMmuTablePlan (RKG_VOPMMU_PLAN *Plan);

// 目录页的物理地址（没有建表时为 0）：目录地址用于打开分页写 DTE_ADDR。
uint64_t RkgVopMmuTableDirPa (void);

// 不拿锁的读者的进入与离开（在 `vop_mmu` 互斥体之外读页表页的两个读者用）：读页表页之前调 `RkgVopMmuReadEnter`，读完
// 调 `RkgVopMmuReadLeave`。进入返回 1 = 表已建好、可以读；返回 0 = 没有表，调用者不得读页表页、按自己的拒绝码返回。任何
// IRQL 都可以调：只有全屏障的原子加减与一次原子读，不取锁、不等待、不分配、不写日志。拆表先清"已建好"、再等读者
// 计数归零才还页，所以进入成功的读者在读表期间页表页不会被释放。每条返回路径都要离开一次。
uint32_t RkgVopMmuReadEnter (void);
void RkgVopMmuReadLeave (void);

// 翻页、叠加层与 DP 目标的驱动侧首末页核对（DIRQL 可调）：地址与整面在光圈内，且首页与末页的表项有效、不指向
// 驱动哑页或 VidMm 最近一次 UNMAP 给的 DummyPage。不拿锁、不分配、不写日志（翻页一侧不拿互斥体，
// 读到旧值或新值都是撤下前的哑页或新页）；进入与离开读者计数（上面的 `RkgVopMmuReadEnter` / `RkgVopMmuReadLeave`）。
// 返回 RKG_VOPMMU_SCAN_*（含 NOTREADY = 就绪而表不在）。
uint32_t RkgVopMmuScanCheck (uint64_t Addr, uint64_t Len);

// ---- 休眠恢复（dispout_resume.c 的 RkgDispAdapterPowerUpBody 调，PASSIVE） -------------------------------------------
// 只读一遍两组寄存器（还要读的目录地址与规划取自表对象），算出恢复计划；不写寄存器、不分配。没建表（就绪为 0 或
// 表已拆）时返回 0，调用者不做事。Port0Pa 是第一个口桌面窗口的 MST 读回（0 = 没有接管或窗口关着），Port0Len 是它扫的
// 字节数（行距 × 高；0 = 不知道）。
uint32_t RkgVopMmuRestorePlan (uint64_t Port0Pa, uint64_t Port0Len, RKG_VOPMMU_RESUME *Out);

// 按计划执行（PASSIVE）：Fw == ADD 时先把恒等表项补进表里；再按输入步骤逐组打开或换目录（不先关再开）。返回 0 =
// 有一组失败（Run 写明停在哪里；已写的组保持），1 = 计划里的写都做完。调用者据 Fw == CLOSE 先关第一个口桌面窗口，
// 再调这里。
uint32_t RkgVopMmuRestoreRun (const RKG_VOPMMU_RESUME *In, struct _RKG_VID_MMU_RUN *Run);

// ---- 自管区一段的映射（vopmmu.c） -----------------------------------------------------------------------------------
// 把 [Iova, Iova + Bytes) 映射到自管区间里的页：需要的页表页按需挂上（不在时从表页缓存分配），再逐页写表项 =
// RkgVopMmuCalcEnt(第 Page 页的物理地址)。GetPagePa 回第 Page 页的物理地址（0 起，按 4 KiB）。PASSIVE，与建表、
// MAP/UNMAP、打开关闭分页共用同一把互斥体；写表之后两组分页开着时清整表，没开时记"待清"。
// 返回 1 = 写好；0 = 区间不在任何一段自管区间里、页表未建、或页表页分配失败，这时一个表项也不写。同一原因只写第一次，
// 之后只计数。
uint32_t RkgVopMmuSelfMap (uint64_t Iova, uint32_t Bytes, uint64_t (*GetPagePa) (void *Ctx, uint32_t Page), void *Ctx);

// 自管区一段改指驱动哑页（释放缓冲之前调：VOP2 再扫到这段地址时读到的是清零页，不出页错误）。区间不在任何一段自管
// 区间里或页表未建时不写。不分配，不失败。
void RkgVopMmuSelfUnmap (uint64_t Iova, uint32_t Bytes);

// 取一段非分页页（4 GiB 以下）、写合并的系统映射，并映射到自管区的 Iova：长度为 Bytes（页对齐），取页、映射与写表
// 一起做，任一步失败时已取的页全部还掉、一个表项也不写。*Va 回系统映射（只做 4 字节对齐的 32 位 volatile 访问；
// 用 void ** 而不是 PVOID *，本头进主机单测时不引用 WDK 的类型）。返回 1 = 好；0 = 区间不对、页或映射取不到、页表页
// 分配失败，或这一段已经取过（不覆盖，免得旧的一块没人释放）。
uint32_t RkgVopMmuSelfAlloc (uint64_t Iova, uint32_t Bytes, void **Va);

// 放 RkgVopMmuSelfAlloc 取的那一段：先改指哑页、清整表，再解除系统映射、还页。这一段不在表里（未就绪时的第 2 段块尾、
// 或已经放过）时是空操作。PASSIVE。
void RkgVopMmuSelfFree (uint64_t Iova);

// ---- MAP/UNMAP 的应答（vopmmu.c，paging.c 的 BuildPagingBuffer 经 RKG_PG_HOOKS 调） ----------------------------------
// 就绪：对象状态位。接管的路径打开分页之后置起，停机交回与显示引擎复位关分页之后清 0，复位之后重新
// 打开分页时再置起。就绪管扫描一侧（翻页、段描述、直接翻转）；MAP/UNMAP 与渲染页表项的换算只看页表在不在，不看就绪。
void     RkgVopMmuSetReady (uint32_t On);
uint32_t RkgVopMmuReady (void);

// 光圈段一段的映射与撤下（PASSIVE，与建表、打开关闭分页共用一把互斥体）：核对、逐页写表项、dsb，两组
// 分页都开着且就绪为 1 时清整表；否则只记"待清"，打开分页的步骤表里的清 TLB 会带过去。就绪为 0 而分页还开着（关分页
// 失败、表被故意留下）时不读写寄存器：那时 VOP2 可能正在复位，或分页状态不明。页表未建时返回 NOTREADY、一个表项也不写。
// Mdl 是 DDI 的 pMdl（主机单测不用本入口）。
// 返回 RKG_VOPMMU_AP_*；*Iova（可空）回这一段第一页的 IOVA（拒绝时为 0）；*Zapped（可空）返回 1 = 当场清了整表。
uint32_t RkgVopMmuApertureMap (const RKG_VOPMMU_APREQ *Req, struct _MDL *Mdl, uint64_t *Iova, uint32_t *Zapped);
uint32_t RkgVopMmuApertureUnmap (const RKG_VOPMMU_APREQ *Req, uint64_t *Iova, uint32_t *Zapped);

// 光圈的映射计数（对象计数，0xE03（DISP_STATE）的导出在 escape.c 接入（RkgVopMmuApStats））：MAP 与 UNMAP 的次数与页数、写表之后的清
// 整表次数，以及"待清"——分页没开时写过表项，等打开分页的步骤表清 TLB。读在互斥体之内取一份快照。
typedef struct _RKG_VOPMMU_AP_STATS {
  uint64_t MapOps;
  uint64_t MapPages;
  uint64_t UnmapOps;
  uint64_t UnmapPages;
  uint64_t Zaps;
  uint32_t ZapPending;
} RKG_VOPMMU_AP_STATS, *PRKG_VOPMMU_AP_STATS;

void RkgVopMmuApStats (RKG_VOPMMU_AP_STATS *Out);
uint64_t RkgVopMmuFaultCount (void);

// 一组页错误的现场快照（任意 IRQL，只读 ISR 维护的四个字段，不读写寄存器）：累计次数、最近一次的 IOVA、读写方向与
//   STATUS 原值。各字段分别读，彼此之间不保证同一时刻；写回取帧前后各取一份，按累计次数之差判这一段里有没有页错误。
//   Group 越界时四项都返回 0。
typedef struct _RKG_VOPMMU_FAULT_SNAP {
  uint32_t Total;
  uint32_t Iova;
  uint32_t Write;
  uint32_t Status;
} RKG_VOPMMU_FAULT_SNAP;
void RkgVopMmuFaultSnap (uint32_t Group, RKG_VOPMMU_FAULT_SNAP *Out);

// 光圈段 MAP/UNMAP 的应答（实现在 dispout_core.c；paging.c 的 BuildPagingBuffer 经 RKG_PG_HOOKS.Aperture 调）：按 DDI 字段填
//   请求，调 RkgVopMmuApertureMap / Unmap，写成功与拒绝的日志；UNMAP 成功时在同一文件里做在扫窗口的诊断核对。PASSIVE。
//   Dev 是 PGPU_DEVICE、Args 是 DXGKARG_BUILDPAGINGBUFFER *，本头不含内核头所以用 void *（同原来的 RkgDispUnmapScanCheck）；
//   OpSeq 是该操作的计数序号（日志的 #n），IsMap 1 = MAP、0 = UNMAP。拒绝也只写日志，分页 DDI 照样回 SUCCESS。
void RkgDispPagingAperture (void *Dev, void *Args, int32_t OpSeq, uint32_t IsMap);
