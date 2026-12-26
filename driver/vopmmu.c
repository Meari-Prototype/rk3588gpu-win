// vopmmu.c：vop_mmu（VOP2 的 IOMMU）寄存器窗口的映射、只读探测、页表对象与寄存器步骤——可上屏缓冲改走 vop_mmu
//   分页的工作流：把寄存器窗口认下来、映射好，在接管与停机交回时各读一次两组寄存器写日志；页表对象（目录页、
//   页表页、驱动哑页与固件帧缓冲的恒等窗口）在这里分配、填表与释放；打开与关闭分页、换目录、清 TLB 复用视频 IOMMU
//   的第 2 版步骤表（rk_iommu_v2.h），本文件提供窗口的 MMIO 回调与驱动侧入口；故障中断的 ISR、垂直同步与 DPC 入口
//   也在这里（核心在 vopmmu_calc.c）。窗口识别与规划的纯函数在 vopmmu.h 与 vopmmu_calc.c。
//   生命周期：device.c 的 GpuParseResources 在 StartDevice 里识别 _CRS 后经 RkgVopMmuSetWindow 交来识别结果；
//   dispout_core.c 的 RkgDispCreate 建映射（跟随显示上下文，同一设备重启时先放旧映射）、RkgDispStart（接管）与
//   RkgDispStop（交回完成后）各探测一次、RkgDispDestroy 解除映射；dispout_irq.c 的 ISR 调 RkgVopMmuIrqHandle、
//   三个 VP 的帧起点调 RkgVopMmuIrqFrame、DPC 调 RkgVopMmuIrqLog。探测与打开分页要求 VOP2 已由固件上电、时钟
//   打开——调用点都在这个前提下（接管读第一个口，交回时 VOP2 还在扫固件帧缓冲），电源域可能断电的时机一律不读
//   （同视频窗口"只建映射、不访问"的理由，电源域断电时读写会阻塞总线）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：KMD-MEM-SCAN
#include "rk3588gpu.h"   // ntddk/dispmprt 与 GpuLog（dispout.h 的包含顺序注释：各显示文件先含本头）
#include "vopmmu.h"
#include "rk_iommu_v2.h" // RKG_VID_MMU_BANK 与第 2 版的步骤表，执行器 RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB 经它带入：打开、关闭、换目录与清 TLB 复用视频的表
#include "wddmif.h"      // 表页缓存 RkgTablePageAlloc / RkgTablePageFree 与 PRKG_ENGINE（render.h 经它进来）

// 窗口的映射与来源。只在 StartDevice（RkgVopMmuSetWindow）与显示上下文建放（RkgDispCreate / RkgDispDestroy）
// 两处写，其余只读；显示侧此刻没有并发调用（同 RkgDispDpWin 的口径）。
static RKG_VOPMMU_WIN     RkgVopMmuWin;    // StartDevice 交来的识别结果
static volatile ULONG    *VopMmuVa;        // 两组寄存器的映射（组 0 +0x000、组 1 +0x100）；NULL = 没有映射
static ULONG              VopMmuLen;       // 映射的字节数（MmUnmapIoSpace 要原值）
static ULONG64            VopMmuPa;        // 映射的物理基址（资源给的或固定地址）
static const char        *VopMmuSource;    // 日志用："ACPI resource list" / "fixed addresses"
static volatile LONG      VopMmuProbed;    // 1 = 这份映射上接管探测读过两组（VOP2 已由固件上电）；解除映射时清零

void
RkgVopMmuSetWindow (const RKG_VOPMMU_WIN *Win)
{
  if (Win != NULL) {
    RkgVopMmuWin = *Win;
  } else {
    RkgVopMmuWin.Have = 0;
    RkgVopMmuWin.Index = RKG_VOPMMU_WIN_NONE;
    RkgVopMmuWin.Pa = 0;
    RkgVopMmuWin.Len = 0;
    RkgVopMmuWin.ShortIndex = RKG_VOPMMU_WIN_NONE;
    RkgVopMmuWin.ShortLen = 0;
  }
}

// 建映射。_CRS 里有这一块时按资源基址与长度映射；没有或长度不足 0x200 时按固定地址 0xFDD97E00/0x200 自映射并
// 写一行 'W'（同 Gamma 窗口的先例：6 块内存的表没有 Gamma 窗口时按固定地址自映射，日志写明）。映射失败留空：
// 探测关闭，设备照常启动（这是只读探测，显示与其余功能不受影响）。
void
RkgVopMmuCreate (void)
{
  PHYSICAL_ADDRESS Pa;
  ULONG            Len;

  RkgVopMmuDestroy();                          // 同一设备重启（StopDevice 后再 StartDevice）：先放上一份
  if (RkgVopMmuWin.Have != 0) {
    VopMmuPa = RkgVopMmuWin.Pa;
    Len = RkgVopMmuWin.Len;
    VopMmuSource = "ACPI resource list";
  } else {
    VopMmuPa = RKG_VOPMMU_WIN_PHYS;
    Len = RKG_VOPMMU_WIN_LEN;
    VopMmuSource = "fixed addresses";
    if (RkgVopMmuWin.ShortIndex != RKG_VOPMMU_WIN_NONE) {
      GpuLog('W', "vopmmu: window %016llx is 0x%x bytes (resource %u), want 0x%x: self-mapped at fixed address "
             "%016llx/0x%x", RkgVopMmuWin.Pa, RkgVopMmuWin.ShortLen, RkgVopMmuWin.ShortIndex + 1u,
             (uint32_t)RKG_VOPMMU_WIN_LEN, RKG_VOPMMU_WIN_PHYS, (uint32_t)RKG_VOPMMU_WIN_LEN);
    } else {
      GpuLog('W', "vopmmu: window not in _CRS: self-mapped at fixed address %016llx/0x%x",
             RKG_VOPMMU_WIN_PHYS, (uint32_t)RKG_VOPMMU_WIN_LEN);
    }
  }
  Pa.QuadPart = (LONGLONG)VopMmuPa;
  VopMmuVa = (volatile ULONG *)MmMapIoSpaceEx(Pa, Len, PAGE_READWRITE | PAGE_NOCACHE);
  if (VopMmuVa == NULL) {
    GpuLog('W', "vopmmu: cannot map the window at %016llx/0x%x (%s): MmMapIoSpaceEx failed, probing disabled",
           VopMmuPa, Len, VopMmuSource);
    VopMmuLen = 0;
    return;
  }
  VopMmuLen = Len;
  GpuLog('I', "vopmmu: window mapped at %016llx/0x%x (%s), read only", VopMmuPa, Len, VopMmuSource);
}

void
RkgVopMmuDestroy (void)
{
  if (VopMmuVa != NULL) {
    MmUnmapIoSpace((PVOID)VopMmuVa, VopMmuLen);
    VopMmuVa = NULL;
  }
  (VOID)InterlockedExchange(&VopMmuProbed, 0);
  VopMmuLen = 0;
  VopMmuPa = 0;
  VopMmuSource = NULL;
}

// 读组内一个寄存器（Off 是组内偏移，4 字节对齐）。窗口是只读探测：经 READ_REGISTER_ULONG 单笔读，
// 与 dispout_vop2.c 的访问层同一写法。
static ULONG
RkgVopMmuReadReg (ULONG GroupBase, uint32_t Off)
{
  return READ_REGISTER_ULONG(&VopMmuVa[(GroupBase + Off) / sizeof(ULONG)]);
}

// 只读探测：两组各 5 个寄存器（DTE_ADDR、STATUS、INT_MASK、INT_STATUS、AUTO_GATING）加调用者读好的 VOP2
// SYS_CTRL_AXI_LUT_CTRL_IMD，一行 vopmmu: 日志。窗口没映射时静默返回（建映射失败已在 RkgVopMmuCreate 写过
// 'W'，不逐次重复）。寄存器只读不写；两组的读数是固件交接时的状态，接管（RkgDispStart）据它决定发不发强制复位。
// Regs 非空时把这一遍的读数回填给调用者，不另读一遍。
void
RkgVopMmuProbe (char Level, const char *When, uint32_t Vop2LutCtrl, RKG_VOPMMU_REGS *Regs)
{
  ULONG G[RKG_VOPMMU_GROUP_COUNT][5];
  ULONG g;

  if (VopMmuVa == NULL || VopMmuLen < RKG_VOPMMU_WIN_LEN) {
    return;
  }
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    ULONG Base = (ULONG)g * RKG_VOPMMU_GROUP_STRIDE;

    G[g][0] = RkgVopMmuReadReg(Base, RKG_VOPMMU_REG_DTE_ADDR);
    G[g][1] = RkgVopMmuReadReg(Base, RKG_VOPMMU_REG_STATUS);
    G[g][2] = RkgVopMmuReadReg(Base, RKG_VOPMMU_REG_INT_MASK);
    G[g][3] = RkgVopMmuReadReg(Base, RKG_VOPMMU_REG_INT_STATUS);
    G[g][4] = RkgVopMmuReadReg(Base, RKG_VOPMMU_REG_AUTO_GATING);
    if (Regs != NULL) {
      Regs->DteAddr[g] = (uint32_t)G[g][0];
      Regs->Status[g] = (uint32_t)G[g][1];
      Regs->IntMask[g] = (uint32_t)G[g][2];
      Regs->IntStatus[g] = (uint32_t)G[g][3];
      Regs->AutoGating[g] = (uint32_t)G[g][4];
    }
  }
  (VOID)InterlockedExchange(&VopMmuProbed, 1);   // 调用点的前提就是 VOP2 已上电：此后 GPU 断电/上电时可以读两组
  GpuLog(Level, "vopmmu: %s: grp0 dte 0x%08lx status 0x%08lx int_mask 0x%08lx int_status 0x%08lx auto_gating 0x%08lx, "
         "grp1 dte 0x%08lx status 0x%08lx int_mask 0x%08lx int_status 0x%08lx auto_gating 0x%08lx, "
         "vop2 axi_lut_ctrl 0x%08lx (window %016llx/0x%x, %s, read only)",
         When, G[0][0], G[0][1], G[0][2], G[0][3], G[0][4], G[1][0], G[1][1], G[1][2], G[1][3], G[1][4],
         Vop2LutCtrl, VopMmuPa, VopMmuLen, VopMmuSource);
}

// =====================================================================================================================
// 互斥体与对象状态
// =====================================================================================================================
// 一把 KMUTEX 管住写表的所有路径：MAP/UNMAP 与建表、打开关闭分页、换目录共用它。第一次进入时初始化一次
//   （KeInitializeMutex 对一个对象只能做一次）；显示上下文的建立与设备的启动由设备锁串行，第一次进入只有一条线程，
//   CAS 保证只初始化一遍。ISR、垂直同步、DPC 与只读查询不拿这把锁。
// 计数只在互斥体之内改，因此是普通的 64 位累加，不用原子操作。
static RKG_LOCK      RkgVopMmuLock;
static volatile LONG RkgVopMmuLockInited;     // 1 = 上面这把互斥体已初始化
static volatile LONG RkgVopMmuReadyFlag;      // 1 = 就绪：光圈承载扫描缓冲，MAP/UNMAP 改表
static volatile LONG RkgVopMmuPagingLive;     // 1 = 两组分页都开着（打开成功之后、关闭之前）
static volatile LONG RkgVopMmuZapPending;     // 1 = 分页没开时写过表项，打开分页时补清
static uint64_t      RkgVopMmuApMapOps;       // MAP 次数
static uint64_t      RkgVopMmuApMapPages;     // MAP 页数
static uint64_t      RkgVopMmuApUnmapOps;     // UNMAP 次数
static uint64_t      RkgVopMmuApUnmapPages;   // UNMAP 页数
static uint64_t      RkgVopMmuApZaps;         // 写表之后的清整表次数
static volatile LONG64 RkgVopMmuFaultAcc;     // 累计页错误次数（DPC 故障行累加，0xE03 导出）
// VidMm 给的 DummyPage（0 = 还没有 UNMAP）：翻页的首末页核对要与它比，撤下之后首页或末页指向它时写扫描地址会
// 扫到哑页内容。WDK 把它当成设备范围内的常量，这里仍记两个不同的值（第一个与最新的一个）：万一 VidMm 换了哑页，
// 只与最近一个比较会遗漏还指向旧哑页的段，多记一个能同时认出两种。只在 UNMAP 之后写、在翻页一侧读，64 位原子访问。
static volatile LONG64 RkgVopMmuDummy[2];
static volatile LONG  RkgVopMmuDummyWarned;   // 第三个不同的哑页只写一次 'W'
// 正在读页表页、不拿互斥体的读者个数（RkgVopMmuReadEnter 加、RkgVopMmuReadLeave 减）：拆表清"已建好"之后等它归零才
//   还页。读者先加计数再读"已建好"，拆表先清"已建好"再读计数，两边都是全屏障的 Interlocked 操作，至少一方看到对方的写：
//   读者读到"已建好"为 1 时拆表必然看到它的计数而等待，拆表读到计数为 0 时之后进入的读者必然读到"已建好"为 0。
static volatile LONG  RkgVopMmuReaders;

static void
RkgVopMmuLockOnce (void)
{
  if (InterlockedCompareExchange(&RkgVopMmuLockInited, 1, 0) == 0) {
    RkgLockInit(&RkgVopMmuLock);
  }
}

void
RkgVopMmuSetReady (uint32_t On)
{
  (VOID)InterlockedExchange(&RkgVopMmuReadyFlag, (LONG)((On != 0u) ? 1 : 0));
  GpuLog('I', "vopmmu: aperture scanout %s (page table %s)",
         (On != 0u) ? "ready: flips may scan the aperture" :
                      "not ready: flips are refused; MAP/UNMAP still write the page table while it is built",
         (RkgVopMmuTableDirPa() != 0u) ? "built" : "not built");
}

uint32_t
RkgVopMmuReady (void)
{
  return (uint32_t)RkgVopMmuReadyFlag;
}

// =====================================================================================================================
// 页表对象：目录页、页表页、驱动哑页与固件帧缓冲的恒等窗口
// =====================================================================================================================
// 一张目录页按目录项下标索引，每张页表页记下 CPU 地址与物理地址，拆表时逐个还回表页缓存。写过的页都是写合并页，
//   只用 4 字节对齐的 32 位 volatile 访问；建完一处之后只做一次 dsb（同视频的空页目录）。
// 表项编码与视频 IOMMU 同一份（rk_iommu_v2.h 的 RkgVidMmuEnt，经 vopmmu_calc.c 的 RkgVopMmuCalcEnt / CalcDirEnt 拼
//   标志位），目录项只要有效位，页表项要有效、可读与可写。
// 只在接管与停机交回的 PASSIVE 路径上建与拆，两个入口由显示上下文的生命周期串行调用；与 MAP/UNMAP 的写表并发按
//   与 MAP/UNMAP 的写表共用一把互斥体，只读的一侧（翻页核对与渲染页表项的换算）用读者计数与拆表同步。
typedef struct _RKG_VOPMMU_TABLE {
  volatile ULONG  *Dir;                            // 目录页的写合并映射
  ULONG64          DirPa;                          // 目录页的物理地址（写 DTE_ADDR 用）
  PVOID            PtCpu[RKG_VOPMMU_DIR_ENTRIES];  // 页表页的 CPU 地址；NULL = 这一项目录不在本对象里
  ULONG64          PtPa[RKG_VOPMMU_DIR_ENTRIES];
  PVOID            DummyCpu;                       // 驱动哑页：一页清零的非分页页
  ULONG64          DummyPa;
  PVOID            DummyPtCpu;                     // 哑页表：1024 项全指驱动哑页，排空时整块 4 MiB 指到它
  ULONG64          DummyPtPa;
  RKG_VOPMMU_PLAN  Plan;                           // 建表时的规划
  uint32_t         Tables;                         // 已分配的页表页张数
  uint32_t         Built;                          // 1 = 表已建好
  PRKG_ENGINE      Eng;                            // 建表时的引擎：自管区按需挂页表页要用（拆表时清 0）
} RKG_VOPMMU_TABLE;

static RKG_VOPMMU_TABLE RkgVopMmuTable;
static volatile LONG    RkgVopMmuTableKept;   // 1 = 有一次故意留下了表（可能还有组在读）：不再重建，直到重启
static volatile LONG    RkgVopMmuLeaks;       // 故意留下表的累计次数（停设备的汇总行用）

// 取一张页表页挂到目录项 DirIndex 上（目录项写有效位），回它的 CPU 地址。已经挂过的直接回，不重复分配。失败写一行
//   'W'（对象、目录项、已分配张数）并回 NULL，调用者按失败拆表。
static volatile ULONG *
RkgVopMmuTableAttach (PRKG_ENGINE Eng, uint32_t DirIndex)
{
  PVOID    Cpu = NULL;
  ULONG64  Pa = 0;
  NTSTATUS St;

  if (RkgVopMmuTable.PtCpu[DirIndex] != NULL) {
    return (volatile ULONG *)RkgVopMmuTable.PtCpu[DirIndex];
  }
  St = RkgTablePageAlloc(Eng, &Cpu, &Pa);
  if (!NT_SUCCESS(St)) {
    GpuLog('W', "vopmmu: page table for directory entry 0x%x: RkgTablePageAlloc failed 0x%08lx (0x%x tables already "
           "allocated)", DirIndex, (ULONG)St, RkgVopMmuTable.Tables);
    return NULL;
  }
  RkgVopMmuTable.PtCpu[DirIndex] = Cpu;
  RkgVopMmuTable.PtPa[DirIndex] = Pa;
  RkgVopMmuTable.Tables++;
  RkgVopMmuTable.Dir[DirIndex] = RkgVopMmuCalcDirEnt(Pa);
  return (volatile ULONG *)Cpu;
}

// 建表：一遍算规划、要目录页与哑页、把光圈全部表项填成哑页、按恒等窗口填表项。任何一步失败都把已分配的页还掉。
//   本体由下面的公开入口在互斥体之内调用。
static void RkgVopMmuTableTearDownBody (PRKG_ENGINE E);

static uint32_t
RkgVopMmuTableBuildBody (PRKG_ENGINE Eng, uint64_t FwScanPa, uint64_t FwLen)
{
  PRKG_ENGINE     E = Eng;
  volatile ULONG *T;
  PVOID           Cpu = NULL;
  ULONG64         Pa = 0;
  NTSTATUS        St;
  uint64_t        A;
  uint64_t        End;
  uint32_t        I;
  uint32_t        J;
  uint32_t        Cur;

  RkgVopMmuTableTearDownBody(E);
  if (E == NULL) {
    GpuLog('W', "vopmmu: page table not built: no engine context (firmware window %016llx+%llx)",
           (ULONGLONG)FwScanPa, (ULONGLONG)FwLen);
    return 0;
  }
  if (RkgVopMmuCalcPlan(FwScanPa, FwLen, &RkgVopMmuTable.Plan) == 0) {
    GpuLog('W', "vopmmu: page table not built: firmware window %016llx+%llx covers all three aperture candidates "
           "(0x40000000, 0x80000000, 0xc0000000)", (ULONGLONG)FwScanPa, (ULONGLONG)FwLen);
    RtlZeroMemory(&RkgVopMmuTable, sizeof(RkgVopMmuTable));
    return 0;
  }
  St = RkgTablePageAlloc(E, &Cpu, &Pa);
  if (!NT_SUCCESS(St)) {
    GpuLog('W', "vopmmu: dummy page: RkgTablePageAlloc failed 0x%08lx; no page table built", (ULONG)St);
    RtlZeroMemory(&RkgVopMmuTable, sizeof(RkgVopMmuTable));
    return 0;
  }
  RkgVopMmuTable.DummyCpu = Cpu;
  RkgVopMmuTable.DummyPa = Pa;
  St = RkgTablePageAlloc(E, &Cpu, &Pa);
  if (!NT_SUCCESS(St)) {
    GpuLog('W', "vopmmu: directory page: RkgTablePageAlloc failed 0x%08lx; no page table built (dummy page %016llx "
           "released)", (ULONG)St, (ULONGLONG)RkgVopMmuTable.DummyPa);
    RkgVopMmuTableTearDownBody(E);
    return 0;
  }
  RkgVopMmuTable.Dir = (volatile ULONG *)Cpu;
  RkgVopMmuTable.DirPa = Pa;
  RkgVopMmuTable.Eng = E;                        // 自管区的页表页在映射时按需挂上

  // 哑页表：1024 项全指驱动哑页。排空时把出错的 IOVA 所在的整块 4 MiB 指到它（目录项无效的那一种），让挂起的读读到
  //   清零页。建表时一次分配好：交回与 ISR 的排空路径都不分配内存（ISR 在 DIRQL 上不能分配）。
  St = RkgTablePageAlloc(E, &Cpu, &Pa);
  if (!NT_SUCCESS(St)) {
    GpuLog('W', "vopmmu: dummy page table: RkgTablePageAlloc failed 0x%08lx; no page table built (dummy page %016llx "
           "released)", (ULONG)St, (ULONGLONG)RkgVopMmuTable.DummyPa);
    RkgVopMmuTableTearDownBody(E);
    return 0;
  }
  RkgVopMmuTable.DummyPtCpu = Cpu;
  RkgVopMmuTable.DummyPtPa = Pa;
  T = (volatile ULONG *)Cpu;
  for (J = 0; J < RKG_VOPMMU_PT_ENTRIES; J++) {
    T[J] = RkgVopMmuCalcEnt(RkgVopMmuTable.DummyPa);
  }

  // 光圈：256 张页表页全部填驱动哑页。撤下之后的 IOVA 改指 VidMm 给的哑页，建表时先全部指向驱动哑页，VOP2 扫到
  //   光圈里还没映射的地址时读到的是这一页（清零），不出页错误。
  for (I = 0; I < RKG_VOPMMU_APERTURE_TABLES; I++) {
    T = RkgVopMmuTableAttach(E, RkgVopMmuTable.Plan.ApertureDirFirst + I);
    if (T == NULL) {
      GpuLog('W', "vopmmu: aperture page table %u of %u not allocated; page table torn down, no paging",
             I, (uint32_t)RKG_VOPMMU_APERTURE_TABLES);
      RkgVopMmuTableTearDownBody(E);
      return 0;
    }
    for (J = 0; J < RKG_VOPMMU_PT_ENTRIES; J++) {
      T[J] = RkgVopMmuCalcEnt(RkgVopMmuTable.DummyPa);
    }
  }

  // 恒等窗口：IOVA = 物理地址，只填窗口覆盖的页，其余表项保持无效。窗口末尾按页取整。
  if (RkgVopMmuTable.Plan.Identity != 0) {
    A = FwScanPa & ~(uint64_t)(RKG_VOPMMU_PAGE_SIZE - 1u);
    End = (FwScanPa + FwLen + RKG_VOPMMU_PAGE_SIZE - 1u) & ~(uint64_t)(RKG_VOPMMU_PAGE_SIZE - 1u);
    Cur = RKG_VOPMMU_DIR_ENTRIES;                // 一个不存在的目录项：强制第一次取表
    for (; A < End; A += RKG_VOPMMU_PAGE_SIZE) {
      uint32_t D = (uint32_t)(A >> 22);

      if (D != Cur) {
        T = RkgVopMmuTableAttach(E, D);
        if (T == NULL) {
          GpuLog('W', "vopmmu: identity page table for directory entry 0x%x (iova %016llx) not allocated; page "
                 "table torn down, no paging", D, (ULONGLONG)A);
          RkgVopMmuTableTearDownBody(E);
          return 0;
        }
        Cur = D;
      }
      T[(uint32_t)((A >> 12) & (RKG_VOPMMU_PT_ENTRIES - 1u))] =
        RkgVopMmuCalcEnt(A);
    }
  }

  GpuBarrier();                                   // dsb：表项先于打开分页可见（写合并页，不做 DC 清理）
  RkgVopMmuTable.Built = 1;
  if (RkgVopMmuTable.Plan.Identity != 0) {
    GpuLog('I', "vopmmu: page table built: aperture %08llx..%08llx (%u tables), directory %016llx, dummy %016llx, dummy "
           "page table %016llx, firmware window %016llx+%llx -> directory entries 0x%x..0x%x, %u tables total",
           (ULONGLONG)RkgVopMmuTable.Plan.ApertureBase,
           (ULONGLONG)(RkgVopMmuTable.Plan.ApertureBase + RKG_VOPMMU_APERTURE_SIZE),
           (uint32_t)RKG_VOPMMU_APERTURE_TABLES, (ULONGLONG)RkgVopMmuTable.DirPa, (ULONGLONG)RkgVopMmuTable.DummyPa,
           (ULONGLONG)RkgVopMmuTable.DummyPtPa, (ULONGLONG)FwScanPa, (ULONGLONG)FwLen,
           RkgVopMmuTable.Plan.IdDirFirst, RkgVopMmuTable.Plan.IdDirLast, RkgVopMmuTable.Tables);
  } else {
    GpuLog('I', "vopmmu: page table built: aperture %08llx..%08llx (%u tables), directory %016llx, dummy %016llx, dummy "
           "page table %016llx, no identity window (firmware %016llx+%llx), %u tables total",
           (ULONGLONG)RkgVopMmuTable.Plan.ApertureBase,
           (ULONGLONG)(RkgVopMmuTable.Plan.ApertureBase + RKG_VOPMMU_APERTURE_SIZE),
           (uint32_t)RKG_VOPMMU_APERTURE_TABLES, (ULONGLONG)RkgVopMmuTable.DirPa, (ULONGLONG)RkgVopMmuTable.DummyPa,
           (ULONGLONG)RkgVopMmuTable.DummyPtPa, (ULONGLONG)FwScanPa, (ULONGLONG)FwLen, RkgVopMmuTable.Tables);
  }
  return 1;
}

#define RKG_VOPMMU_READER_WAIT_MS  1000u   // 拆表等不拿锁的读者的上限（毫秒）
#define RKG_VOPMMU_READER_POLL_MS  1u      // 每次看读者计数之前让出的时长（毫秒）

// 等不拿锁的读者全部离开：以原子读读者计数，非 0 时让出 CPU 再看，累计到 RKG_VOPMMU_READER_WAIT_MS 为止。回 1 = 计数
//   已归零（本来为 0 时不等待），0 = 到时还有读者。只在持互斥体的 PASSIVE 路径上调（KeDelayExecutionThread 要求 APC 及
//   以下）；读者从不取这把互斥体、也不等任何东西，不会互等。
// 上限与轮询间隔的取值：读者只是一段有界的内存读（不取锁、不等待、不分配），在 DIRQL 或 DISPATCH 运行时数微秒内离开；
//   PASSIVE 的读者（分页缓冲的页表项换算）可能被抢占，等待以调度时间片计。1000 ms 远大于两者 [推断]。
static uint32_t
RkgVopMmuWaitReaders (void)
{
  LARGE_INTEGER Due;
  uint32_t      Waited = 0u;

  while (InterlockedCompareExchange(&RkgVopMmuReaders, 0, 0) != 0) {
    if (Waited >= RKG_VOPMMU_READER_WAIT_MS) {
      return 0u;
    }
    Due.QuadPart = -10LL * (LONGLONG)RKG_VOPMMU_READER_POLL_MS * 1000LL;
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Due);
    Waited += RKG_VOPMMU_READER_POLL_MS;
  }
  return 1u;
}

// 拆表：先把"已建好"清 0，等正在读页表页的读者全部离开，再把页表页、哑页与目录页逐个还回表页缓存。没有建表时是
//   空操作；引擎为空（设备已在拆除）时只清对象、不还页。本体由下面的公开入口在互斥体之内调用。
// 次序的原因：翻页的地址核对（RkgVopMmuScanCheck，可在 DIRQL）与渲染页表项的换算（RkgVopMmuAperturePte）不拿互斥体，
//   它们读表之前把读者计数加一、读完减一（RkgVopMmuReadEnter / RkgVopMmuReadLeave）。还页会解除页表页的内核映射
//   （表页缓存按块归还时），所以等计数归零之后才还：已进入的读者都读完了，之后新来的读者读到"已建好"为 0 而拒绝。
//   反过来先还页、后清对象的话，整个还页期间读者看到的仍是"已建好"与已经解除映射的指针。
// 到时仍有读者（本函数被建表失败一支调用时"已建好"本来为 0、读者进不来，计数为 0，不等待）：还不还页都不安全，取不还：
//   还在读的读者读到的仍是映射着的内存，写一行 'E' 写明还有几个、留了几页，这些页不再被引用，泄漏到重启。
// 摘下的内容放在文件级的 RkgVopMmuTableDying 里（对象有 16 KiB 以上，不放内核栈），只在互斥体之内使用。
static RKG_VOPMMU_TABLE RkgVopMmuTableDying;

static void
RkgVopMmuTableTearDownBody (PRKG_ENGINE E)
{
  uint32_t I;
  uint32_t Drained;

  (VOID)InterlockedExchange((volatile LONG *)&RkgVopMmuTable.Built, 0);   // 最先清：读者先看这一项
  Drained = RkgVopMmuWaitReaders();
  if (Drained == 0u) {
    GpuLog('E', "vopmmu: page table teardown: %ld lock-free reader(s) still inside after %u ms (field "
           "RkgVopMmuReaders); %u table page(s) are left allocated, not returned",
           (LONG)InterlockedCompareExchange(&RkgVopMmuReaders, 0, 0), (uint32_t)RKG_VOPMMU_READER_WAIT_MS,
           RkgVopMmuTable.Tables + ((RkgVopMmuTable.DummyCpu != NULL) ? 1u : 0u) +
             ((RkgVopMmuTable.DummyPtCpu != NULL) ? 1u : 0u) + ((RkgVopMmuTable.Dir != NULL) ? 1u : 0u));
  }
  RtlCopyMemory(&RkgVopMmuTableDying, &RkgVopMmuTable, sizeof(RkgVopMmuTableDying));
  RtlZeroMemory(&RkgVopMmuTable, sizeof(RkgVopMmuTable));
  (VOID)InterlockedExchange64(&RkgVopMmuDummy[0], 0);   // 表没了：UNMAP 记下的哑页也不再是核对依据
  (VOID)InterlockedExchange64(&RkgVopMmuDummy[1], 0);
  GpuBarrier();                                         // 清空先于还页对其它处理器可见
  if (E != NULL && Drained != 0u) {
    for (I = 0; I < RKG_VOPMMU_DIR_ENTRIES; I++) {
      if (RkgVopMmuTableDying.PtCpu[I] != NULL) {
        RkgTablePageFree(E, RkgVopMmuTableDying.PtCpu[I], RkgVopMmuTableDying.PtPa[I]);
      }
    }
    if (RkgVopMmuTableDying.DummyCpu != NULL) {
      RkgTablePageFree(E, RkgVopMmuTableDying.DummyCpu, RkgVopMmuTableDying.DummyPa);
    }
    if (RkgVopMmuTableDying.DummyPtCpu != NULL) {
      RkgTablePageFree(E, RkgVopMmuTableDying.DummyPtCpu, RkgVopMmuTableDying.DummyPtPa);
    }
    if (RkgVopMmuTableDying.Dir != NULL) {
      RkgTablePageFree(E, (PVOID)RkgVopMmuTableDying.Dir, RkgVopMmuTableDying.DirPa);
    }
  }
  RtlZeroMemory(&RkgVopMmuTableDying, sizeof(RkgVopMmuTableDying));
}

// 建表（PASSIVE）：持互斥体建，建好之后"待清"归 0（光圈的全部表项刚写成驱动哑页，没有旧表项要清）。
uint32_t
RkgVopMmuKeepTable (void)
{
  (VOID)InterlockedExchange(&RkgVopMmuTableKept, 1);
  return (uint32_t)InterlockedIncrement(&RkgVopMmuLeaks);
}

uint32_t
RkgVopMmuLeakCount (void)
{
  return (uint32_t)InterlockedCompareExchange(&RkgVopMmuLeaks, 0, 0);
}

uint32_t
RkgVopMmuTableBuild (struct _RKG_ENGINE *Eng, uint64_t FwScanPa, uint64_t FwLen)
{
  uint32_t Ok;

  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  if (InterlockedCompareExchange(&RkgVopMmuTableKept, 0, 0) != 0) {
    // 上一次生命周期路径把表故意留下了（可能还有组按它读）：重建会先拆旧的，释放仍在用的页。
    GpuLog('E', "vopmmu: page table not rebuilt: an earlier window could not be closed or a group could not be "
           "stopped, so that table was kept on purpose (vop_mmu paging leaks %lu) and a group may still read it; no "
           "new table is allocated until the next boot (reboot required)", RkgVopMmuLeakCount());
    RkgLockRelease(&RkgVopMmuLock);
    return RKG_VOPMMU_BUILD_REFUSED;             // 表还在：调用者不得拆它
  }
  Ok = RkgVopMmuTableBuildBody((PRKG_ENGINE)Eng, FwScanPa, FwLen);
  if (Ok != 0u) {
    (VOID)InterlockedExchange(&RkgVopMmuZapPending, 0);
  }
  RkgLockRelease(&RkgVopMmuLock);
  return (Ok != 0u) ? RKG_VOPMMU_BUILD_OK : RKG_VOPMMU_BUILD_FAILED;
}

// 拆表（PASSIVE）：持互斥体拆，与 MAP/UNMAP 的写表互斥。
void
RkgVopMmuTableTearDown (struct _RKG_ENGINE *Eng)
{
  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  RkgVopMmuTableTearDownBody((PRKG_ENGINE)Eng);
  (VOID)InterlockedExchange(&RkgVopMmuZapPending, 0);
  RkgLockRelease(&RkgVopMmuLock);
}

uint32_t
RkgVopMmuTablePlan (RKG_VOPMMU_PLAN *Plan)
{
  if (Plan == NULL || RkgVopMmuTable.Built == 0) {
    return 0;
  }
  *Plan = RkgVopMmuTable.Plan;
  return 1;
}

uint64_t
RkgVopMmuTableDirPa (void)
{
  return (RkgVopMmuTable.Built != 0) ? RkgVopMmuTable.DirPa : 0;
}

// =====================================================================================================================
// 翻页的首末页核对（上屏的第 7 步）
// =====================================================================================================================
// 不拿锁的读者进入与离开：读页表页之前把读者计数加一、读完减一（计数与拆表的等待见 RkgVopMmuTableTearDownBody）。
//   Enter 先加计数、再原子读"已建好"：没有表时把计数减回去并回 0，调用者不得读页表页（拒绝的返回码由调用者给）。
//   Leave 减一，每条返回路径都要调一次。两者在任何 IRQL 都可调：只有全屏障的原子加减与一次原子读，不取锁、不等待、
//   不分配、不写日志。
uint32_t
RkgVopMmuReadEnter (void)
{
  (VOID)InterlockedIncrement(&RkgVopMmuReaders);
  if ((uint32_t)InterlockedCompareExchange((volatile LONG *)&RkgVopMmuTable.Built, 0, 0) == 0u) {
    (VOID)InterlockedDecrement(&RkgVopMmuReaders);   // 没有表：不让拆表等这个读者
    return 0u;
  }
  return 1u;
}

void
RkgVopMmuReadLeave (void)
{
  (VOID)InterlockedDecrement(&RkgVopMmuReaders);
}

// 读一个页表项：目录项下标按 IOVA 的高位、页表内下标按低 10 位（RkgVopMmuCalcIdxOf 与表对象同一个编码）。
//   目录项没挂页表页或下标越界时回 0（无效表项，纯函数按它拒绝）。32 位对齐单笔读，不拿锁。页表页指针只读一次、
//   存进局部变量：读者进来之后拆表不会还页，读一次与读两次都会拿到同一张表，少读一次也就不依赖第二遍读回的旧值。
static uint32_t
RkgVopMmuReadEnt (uint64_t Iova)
{
  volatile ULONG *T;
  uint32_t        Dir;
  uint32_t        Pte;

  RkgVopMmuCalcIdxOf(Iova, &Dir, &Pte);
  if (Dir >= RKG_VOPMMU_DIR_ENTRIES) {
    return 0u;
  }
  T = (volatile ULONG *)RkgVopMmuTable.PtCpu[Dir];
  if (T == NULL) {
    return 0u;
  }
  return (uint32_t)T[Pte];
}

// 翻页、叠加层与 DP 目标的驱动侧核对的本体：先按光圈的规划核范围（长度 0、不按页对齐、越出光圈尾都拒绝），再读
//   首页与末页两个表项，交给纯函数分别与驱动哑页、VidMm 最近一次 UNMAP 的 DummyPage 各比一次。有没有表由公开入口的
//   读者进入判定（RkgVopMmuReadEnter），这里只判规划。
// 不拿锁、不分配、不写日志：DIRQL 上也可以调，表项可能正被 MAP/UNMAP 改，读到旧值或新值都是撤下前的哑页或新页。
static uint32_t
RkgVopMmuScanCheckBody (uint64_t Addr, uint64_t Len)
{
  RKG_VOPMMU_PLAN Plan;
  uint64_t        Off;
  uint64_t        Last;
  uint64_t        VidDummy;
  uint32_t        FirstEnt;
  uint32_t        LastEnt;

  if (RkgVopMmuTable.Plan.ApertureBase == 0) {
    return RKG_VOPMMU_SCAN_NOTREADY;
  }
  Plan = RkgVopMmuTable.Plan;
  if (Len == 0u || (Addr & (RKG_VOPMMU_PAGE_SIZE - 1u)) != 0u || Addr < Plan.ApertureBase) {
    return RKG_VOPMMU_SCAN_RANGE;
  }
  Off = Addr - Plan.ApertureBase;
  if (Off >= (uint64_t)Plan.ApertureSize || Len > (uint64_t)Plan.ApertureSize - Off) {
    return RKG_VOPMMU_SCAN_RANGE;
  }
  // 末页是整面最后一字节所在的页；整面只覆盖一页时首末是同一项。
  Last = (Addr + (Len - 1u)) & ~(uint64_t)(RKG_VOPMMU_PAGE_SIZE - 1u);
  FirstEnt = RkgVopMmuReadEnt(Addr);
  LastEnt = (Last == Addr) ? FirstEnt : RkgVopMmuReadEnt(Last);
  if (RkgVopMmuCalcScanCheck(&Plan, Addr, Len, FirstEnt, LastEnt, RkgVopMmuTable.DummyPa) != RKG_VOPMMU_SCAN_OK) {
    return RKG_VOPMMU_SCAN_DUMMY;
  }
  VidDummy = (uint64_t)InterlockedCompareExchange64(&RkgVopMmuDummy[0], 0, 0);
  if (VidDummy != 0u &&
      RkgVopMmuCalcScanCheck(&Plan, Addr, Len, FirstEnt, LastEnt, VidDummy) != RKG_VOPMMU_SCAN_OK) {
    return RKG_VOPMMU_SCAN_DUMMY;
  }
  VidDummy = (uint64_t)InterlockedCompareExchange64(&RkgVopMmuDummy[1], 0, 0);
  if (VidDummy != 0u &&
      RkgVopMmuCalcScanCheck(&Plan, Addr, Len, FirstEnt, LastEnt, VidDummy) != RKG_VOPMMU_SCAN_OK) {
    return RKG_VOPMMU_SCAN_DUMMY;
  }
  return RKG_VOPMMU_SCAN_OK;
}

// 翻页、叠加层与 DP 目标的驱动侧核对，表未建时回 NOTREADY：进入读者计数 → 本体 → 离开，三条返回路径都离开一次。
uint32_t
RkgVopMmuScanCheck (uint64_t Addr, uint64_t Len)
{
  uint32_t St;

  if (RkgVopMmuReadEnter() == 0u) {
    return RKG_VOPMMU_SCAN_NOTREADY;
  }
  St = RkgVopMmuScanCheckBody(Addr, Len);
  RkgVopMmuReadLeave();
  return St;
}

// 渲染页表的页表项换算的本体（paging.c 的 RkgPgPtePa）：段 1 的页地址先换成光圈 IOVA，再读这一页的表项，解出物理页
//   并与驱动哑页、VidMm 的两个哑页比。有没有表由公开入口的读者进入判定。不看就绪位：显示引擎复位期间就绪为 0 而表
//   还在，MAP/UNMAP 照常写表，表项就是这一页当前的映射。不拿锁、不分配、不写日志，原因由调用方写。
static uint32_t
RkgVopMmuAperturePteBody (uint64_t PageAddress, RKG_VOPMMU_APTE *Out)
{
  RKG_VOPMMU_PLAN Plan;

  Plan = RkgVopMmuTable.Plan;
  if (RkgVopMmuCalcApPteIova(&Plan, PageAddress, &Out->Iova) == 0u) {
    Out->St = RKG_VOPMMU_APTE_RANGE;
    return Out->St;
  }
  Out->Ent = RkgVopMmuReadEnt(Out->Iova);
  Out->St = RkgVopMmuCalcApPteEnt(Out->Ent, RkgVidMmuEntPa(Out->Ent), RkgVopMmuTable.DummyPa,
                                  (uint64_t)InterlockedCompareExchange64(&RkgVopMmuDummy[0], 0, 0),
                                  (uint64_t)InterlockedCompareExchange64(&RkgVopMmuDummy[1], 0, 0), &Out->Pa);
  return Out->St;
}

// 渲染页表的页表项换算：先填 Out 的初值（表未建时它就是要回的 NOTREADY），再进入读者计数 → 本体 → 离开。进入失败
//   （没有表）时不读页表页，Out 保持初值。
uint32_t
RkgVopMmuAperturePte (uint64_t PageAddress, RKG_VOPMMU_APTE *Out)
{
  if (Out == NULL) {
    return RKG_VOPMMU_APTE_NOTREADY;
  }
  Out->St = RKG_VOPMMU_APTE_NOTREADY;
  Out->Ent = 0u;
  Out->Iova = 0ull;
  Out->Pa = 0ull;
  if (RkgVopMmuReadEnter() == 0u) {
    return Out->St;
  }
  Out->St = RkgVopMmuAperturePteBody(PageAddress, Out);
  RkgVopMmuReadLeave();
  return Out->St;
}

// 段 1 渲染页表项的换算（paging.c 的 RkgPgPtePa 经 RKG_PG_HOOKS.AperturePa 调）：RkgVopMmuAperturePte 的结果码换成
//   "能换算 / 不能换算 + 原因"。原因串与原来 paging.c 的 RkgPgPtePa 里的三条逐字相同。
uint32_t
RkgVopMmuAperturePa (uint64_t PageAddress, uint64_t *Pa, const char **Why)
{
  RKG_VOPMMU_APTE A;

  if (Why != NULL) {
    *Why = NULL;
  }
  *Pa = 0;
  (VOID)RkgVopMmuAperturePte(PageAddress, &A);
  if (A.St == RKG_VOPMMU_APTE_OK) {
    *Pa = A.Pa;
    return 1u;
  }
  if (Why != NULL) {
    switch (A.St) {
    case RKG_VOPMMU_APTE_RANGE:    *Why = "aperture page address outside the aperture"; break;
    case RKG_VOPMMU_APTE_DUMMY:    *Why = "aperture page not mapped (entry invalid or a dummy page)"; break;
    default:                       *Why = "aperture page table not built (the page address is not a physical page)"; break;
    }
  }
  return 0u;
}

C_ASSERT(RKG_VOPMMU_ENT_VALID == RKG_VID_MMU_ENT_VALID);

// =====================================================================================================================
// 自管区一段的映射：光标缓冲与两口的 3D 表缓冲
// =====================================================================================================================
// 就绪之后这些缓冲的扫描地址是本驱动固定分配的 IOVA（vopmmu.h 的 RKG_VOPMMU_CURSOR_BASE、RKG_VOPMMU_LUT*_IOVA），
//   缓冲的页由本驱动的页表承载。三段都在目录项 1 里：页表页按需挂上（第一次映射时从表页缓存分配一张），拆表时随
//   其余页表页还掉。写表与 MAP/UNMAP 共用同一把互斥体；写表之后两组分页开着就清整表，没开就记
//   "待清"，由打开分页的步骤表带过去。同一原因（区间不对、表没建、取页失败）只写第一次，之后只计数。
// RkgVopMmuSelfAlloc 另管自己取的页（光标缓冲、蓝屏缓冲与画面回读的取帧缓冲用它）：页与系统映射记在下面的小表里，
//   RkgVopMmuSelfFree 按 IOVA 找回并释放。
#define RKG_VOPMMU_SELF_SLOTS 3u      // 自己取页的自管缓冲最多三段（光标、蓝屏与写回的取帧缓冲）

typedef struct _RKG_VOPMMU_SELF_BUF {
  uint64_t Iova;                    // 0 = 这一段空着
  uint32_t Bytes;
  PMDL     Mdl;                     // MmAllocatePagesForMdlEx 回的 MDL（还页与解除映射用）
  PVOID    Va;                      // 写合并的系统映射
} RKG_VOPMMU_SELF_BUF;

static RKG_VOPMMU_SELF_BUF RkgVopMmuSelfBuf[RKG_VOPMMU_SELF_SLOTS];
static volatile LONG       RkgVopMmuSelfFails;   // 自管映射失败的次数：第一行写全，之后只计数

static uint64_t RkgVopMmuMdlPa (void *Ctx, uint32_t Index);   // 定义在下面的 MAP 一段：MDL 的 PFN 数组

// 一页的物理地址固定为哑页（撤下用）
static uint64_t
RkgVopMmuSelfDummyPa (void *Ctx, uint32_t Page)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Page);
  return RkgVopMmuTable.DummyPa;
}

// 一段的页数：长度按 4 KiB 向上取整（3D 表缓冲的 39,312 字节占 10 页，最后一页整页属于这块连续内存）。
static uint32_t
RkgVopMmuSelfPages (uint32_t Bytes)
{
  return (Bytes + RKG_VOPMMU_PAGE_SIZE - 1u) / RKG_VOPMMU_PAGE_SIZE;
}

// 写一段的表项（调用方持互斥体）：第一遍把要用的页表页挂上，第二遍逐页写 RkgVopMmuCalcEnt(GetPagePa(...))。
//   页表页挂不上时回 0，表项一个也不写（已挂上的页留着，拆表时还）。长度按 4 KiB 向上取整，整段都要在自管区间里。
static uint32_t
RkgVopMmuSelfWriteBody (uint64_t Iova, uint32_t Bytes, uint64_t (*GetPagePa) (void *Ctx, uint32_t Page), void *Ctx)
{
  PRKG_ENGINE     E = RkgVopMmuTable.Eng;
  volatile ULONG *T;
  uint64_t        A;
  uint64_t        End;
  uint32_t        Cur;
  uint32_t        Dir;
  uint32_t        Page;
  uint32_t        Pages;

  Pages = RkgVopMmuSelfPages(Bytes);
  if (RkgVopMmuTable.Built == 0 || E == NULL || GetPagePa == NULL || Pages == 0u ||
      RkgVopMmuCalcSelfInterval(Iova, Pages * RKG_VOPMMU_PAGE_SIZE) == RKG_VOPMMU_SELF_NONE) {
    return 0u;
  }
  End = Iova + (uint64_t)Pages * RKG_VOPMMU_PAGE_SIZE;
  Cur = RKG_VOPMMU_DIR_ENTRIES;
  for (A = Iova; A < End; A = ((A >> 22) + 1u) << 22) {
    RkgVopMmuCalcIdxOf(A, &Dir, NULL);
    if (Dir == Cur) {
      continue;
    }
    if (RkgVopMmuTableAttach(E, Dir) == NULL) {
      return 0u;
    }
    Cur = Dir;
  }
  for (Page = 0; Page < Pages; Page++) {
    A = Iova + (uint64_t)Page * RKG_VOPMMU_PAGE_SIZE;
    RkgVopMmuCalcIdxOf(A, &Dir, NULL);
    T = (volatile ULONG *)RkgVopMmuTable.PtCpu[Dir];
    if (T == NULL) {
      return 0u;                                // 第一遍挂过的页表页不该不见
    }
    T[(uint32_t)((A >> 12) & (RKG_VOPMMU_PT_ENTRIES - 1u))] = RkgVopMmuCalcEnt(GetPagePa(Ctx, Page));
  }
  GpuBarrier();                                 // dsb：表项先于清整表与 VOP2 的读可见
  return 1u;
}

// 写表之后的收尾（调用方持互斥体）：两组分页开着就清整表，没开就记"待清"（判定见 vopmmu.h 的 RkgVopMmuCalcZapNeeded）。
static VOID
RkgVopMmuSelfZapBody (void)
{
  if (RkgVopMmuCalcZapNeeded((uint32_t)RkgVopMmuPagingLive, (VopMmuVa != NULL) ? 1u : 0u) != 0u) {
    RkgVopMmuZapTlb();
  } else {
    (VOID)InterlockedExchange(&RkgVopMmuZapPending, 1);
  }
}

uint32_t
RkgVopMmuSelfMap (uint64_t Iova, uint32_t Bytes, uint64_t (*GetPagePa) (void *Ctx, uint32_t Page), void *Ctx)
{
  uint32_t Ok;

  if (GetPagePa == NULL || Bytes == 0u) {
    if (InterlockedIncrement(&RkgVopMmuSelfFails) == 1) {
      GpuLog('W', "vopmmu: self mapping %016llx+0x%x not written: %s (later self mapping failures are only counted)",
             (ULONGLONG)Iova, Bytes, (GetPagePa == NULL) ? "no physical address source" : "zero length");
    }
    return 0u;
  }
  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  Ok = RkgVopMmuSelfWriteBody(Iova, Bytes, GetPagePa, Ctx);
  if (Ok != 0u) {
    RkgVopMmuSelfZapBody();
  } else if (InterlockedIncrement(&RkgVopMmuSelfFails) == 1) {
    GpuLog('W', "vopmmu: self mapping %016llx+0x%x not written: %s (page table built %u, engine %p, %u table page(s); "
           "later self mapping failures are only counted)", (ULONGLONG)Iova, Bytes,
           (RkgVopMmuCalcSelfInterval(Iova, RkgVopMmuSelfPages(Bytes) * RKG_VOPMMU_PAGE_SIZE) ==
            RKG_VOPMMU_SELF_NONE) ?
             "the range is not inside a driver-run interval" :
             "the page table is not built or its page table page could not be allocated",
           RkgVopMmuTable.Built, RkgVopMmuTable.Eng, RkgVopMmuTable.Tables);
  }
  RkgLockRelease(&RkgVopMmuLock);
  return Ok;
}

void
RkgVopMmuSelfUnmap (uint64_t Iova, uint32_t Bytes)
{
  uint32_t Ok;

  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  Ok = RkgVopMmuSelfWriteBody(Iova, Bytes, RkgVopMmuSelfDummyPa, NULL);
  if (Ok != 0u) {
    RkgVopMmuSelfZapBody();
  }
  RkgLockRelease(&RkgVopMmuLock);
}

// 取一段非分页页、写合并的系统映射，再映射到自管区的 Iova。页的来源与系统映射记进小表，释放时按 Iova 找回。
uint32_t
RkgVopMmuSelfAlloc (uint64_t Iova, uint32_t Bytes, void **Va)
{
  PHYSICAL_ADDRESS Low;
  PHYSICAL_ADDRESS High;
  PHYSICAL_ADDRESS Skip;
  PMDL             Mdl;
  PVOID            Map;
  uint32_t         Slot;
  uint32_t         Ok;

  if (Va == NULL) {
    return 0u;
  }
  *Va = NULL;
  if (Bytes == 0u || (Bytes & (RKG_VOPMMU_PAGE_SIZE - 1u)) != 0u ||
      RkgVopMmuCalcSelfInterval(Iova, Bytes) == RKG_VOPMMU_SELF_NONE) {
    if (InterlockedIncrement(&RkgVopMmuSelfFails) == 1) {
      GpuLog('W', "vopmmu: self buffer %016llx+0x%x not taken: %s (later self buffer failures are only counted)",
             (ULONGLONG)Iova, Bytes,
             (Bytes == 0u) ? "zero length" : (((Bytes & (RKG_VOPMMU_PAGE_SIZE - 1u)) != 0u) ?
               "the length is not a page multiple" : "the range is not inside a driver-run interval"));
    }
    return 0u;
  }
  Low.QuadPart = 0;
  High.QuadPart = (LONGLONG)0xFFFFFFFF;         // 4 GiB 以下：与其余显示缓冲同一口径，表项只存 32 位地址
  Skip.QuadPart = 0;
  Mdl = MmAllocatePagesForMdlEx(Low, High, Skip, (SIZE_T)Bytes, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
  if (Mdl == NULL || MmGetMdlByteCount(Mdl) != Bytes) {
    if (Mdl != NULL) {
      MmFreePagesFromMdl(Mdl);
      ExFreePool(Mdl);
    }
    if (InterlockedIncrement(&RkgVopMmuSelfFails) == 1) {
      GpuLog('W', "vopmmu: self buffer %016llx+0x%x not taken: MmAllocatePagesForMdlEx(%u bytes, write-combine, below "
             "4 GiB) failed (later self buffer failures are only counted)", (ULONGLONG)Iova, Bytes, Bytes);
    }
    return 0u;
  }
  Map = MmMapLockedPagesSpecifyCache(Mdl, KernelMode, MmWriteCombined, NULL, FALSE,
                                     NormalPagePriority | MdlMappingNoExecute);
  if (Map == NULL) {
    MmFreePagesFromMdl(Mdl);
    ExFreePool(Mdl);
    if (InterlockedIncrement(&RkgVopMmuSelfFails) == 1) {
      GpuLog('W', "vopmmu: self buffer %016llx+0x%x not taken: MmMapLockedPagesSpecifyCache(%u bytes, write-combine) "
             "failed, the pages were released (later self buffer failures are only counted)",
             (ULONGLONG)Iova, Bytes, Bytes);
    }
    return 0u;
  }
  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  for (Slot = 0; Slot < RKG_VOPMMU_SELF_SLOTS; Slot++) {
    if (RkgVopMmuSelfBuf[Slot].Iova == Iova || RkgVopMmuSelfBuf[Slot].Iova == 0u) {
      break;                                     // 遇到同一 IOVA 的一段（已经取过）或第一个空位
    }
  }
  Ok = 0u;
  if (Slot < RKG_VOPMMU_SELF_SLOTS && RkgVopMmuSelfBuf[Slot].Iova == 0u) {
    Ok = RkgVopMmuSelfWriteBody(Iova, Bytes, RkgVopMmuMdlPa, Mdl);
  }
  if (Ok != 0u) {
    RkgVopMmuSelfBuf[Slot].Iova = Iova;
    RkgVopMmuSelfBuf[Slot].Bytes = Bytes;
    RkgVopMmuSelfBuf[Slot].Mdl = Mdl;
    RkgVopMmuSelfBuf[Slot].Va = Map;
    RkgVopMmuSelfZapBody();
  }
  RkgLockRelease(&RkgVopMmuLock);
  if (Ok == 0u) {
    if (InterlockedIncrement(&RkgVopMmuSelfFails) == 1) {
      GpuLog('W', "vopmmu: self buffer %016llx+0x%x not taken: %s (table built %u, engine %p, slot %u of %u; "
             "the pages were released, later self buffer failures are only counted)", (ULONGLONG)Iova, Bytes,
             (Slot >= RKG_VOPMMU_SELF_SLOTS || RkgVopMmuSelfBuf[Slot].Iova != 0u) ?
               "this iova is already taken or all segments are in use" :
               "the page table is not built or its page table page could not be allocated",
             RkgVopMmuTable.Built, RkgVopMmuTable.Eng, Slot, (uint32_t)RKG_VOPMMU_SELF_SLOTS);
    }
    MmUnmapLockedPages(Map, Mdl);
    MmFreePagesFromMdl(Mdl);
    ExFreePool(Mdl);
    return 0u;
  }
  GpuLog('I', "vopmmu: self buffer %016llx+0x%x taken (%u page(s), write-combine, below 4 GiB) and mapped into the page "
         "table", (ULONGLONG)Iova, Bytes, RkgVopMmuSelfPages(Bytes));
  *Va = Map;
  return 1u;
}

void
RkgVopMmuSelfFree (uint64_t Iova)
{
  PMDL     Mdl = NULL;
  PVOID    Va = NULL;
  uint32_t Bytes = 0u;
  uint32_t Slot;

  if (Iova == 0u) {
    return;
  }
  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  for (Slot = 0; Slot < RKG_VOPMMU_SELF_SLOTS; Slot++) {
    if (RkgVopMmuSelfBuf[Slot].Iova != Iova) {
      continue;
    }
    Bytes = RkgVopMmuSelfBuf[Slot].Bytes;
    Mdl = RkgVopMmuSelfBuf[Slot].Mdl;
    Va = RkgVopMmuSelfBuf[Slot].Va;
    RtlZeroMemory(&RkgVopMmuSelfBuf[Slot], sizeof(RkgVopMmuSelfBuf[Slot]));
    break;
  }
  if (Mdl != NULL && RkgVopMmuSelfWriteBody(Iova, Bytes, RkgVopMmuSelfDummyPa, NULL) != 0u) {
    RkgVopMmuSelfZapBody();                     // VOP2 再扫到这段地址时读到的是哑页
  }
  RkgLockRelease(&RkgVopMmuLock);
  if (Mdl != NULL) {
    MmUnmapLockedPages(Va, Mdl);
    MmFreePagesFromMdl(Mdl);
    ExFreePool(Mdl);
    GpuLog('I', "vopmmu: self buffer %016llx+0x%x now reads the dummy page in the page table; its pages and system "
           "mapping are released", (ULONGLONG)Iova, Bytes);
  }
}

// =====================================================================================================================
// 光圈段的映射与撤下：MAP/UNMAP 的应答（上屏的第 1～6 步与换下的第 2～3 步）
// =====================================================================================================================
// MAP/UNMAP 在 BuildPagingBuffer 的 PASSIVE 线程上执行：持互斥体写表项（页表页是写合并页，只用 4 字节对齐的 32 位
//   volatile 写）、dsb，两组分页都开着时两组清整表；没开时只记"待清"，打开分页的步骤表里的清 TLB 会带过去。
//   拒绝与失败由调用者（paging.c）写日志：这里只写"写表途中页表页不见了"这种不该出现的异常。
void
RkgVopMmuApStats (RKG_VOPMMU_AP_STATS *Out)
{
  if (Out == NULL) {
    return;
  }
  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  Out->MapOps = RkgVopMmuApMapOps;
  Out->MapPages = RkgVopMmuApMapPages;
  Out->UnmapOps = RkgVopMmuApUnmapOps;
  Out->UnmapPages = RkgVopMmuApUnmapPages;
  Out->Zaps = RkgVopMmuApZaps;
  Out->ZapPending = (uint32_t)RkgVopMmuZapPending;
  RkgLockRelease(&RkgVopMmuLock);
}

// 累计页错误次数（0xE03 FaultCount）：DPC 故障行按两组每帧的页错误计数累加，这里原子读一份快照。
uint64_t
RkgVopMmuFaultCount (void)
{
  return (uint64_t)InterlockedCompareExchange64(&RkgVopMmuFaultAcc, 0, 0);
}

// MAP 的页物理地址：MDL 的 PFN 数组第 Index 项左移 12 位。VidMm 的 MDL 覆盖整页，MdlOffset 是数组下标
//   （[SDK: km/wdm.h]），不再扣首页 ByteOffset。
static uint64_t
RkgVopMmuMdlPa (void *Ctx, uint32_t Index)
{
  PPFN_NUMBER Pfn = MmGetMdlPfnArray((PMDL)Ctx);

  return ((uint64_t)Pfn[Index]) << PAGE_SHIFT;
}

// 写表项的回调：光圈的全部页表页在建表时已挂上，为空说明对象在写表途中被拆了（互斥体之内不该出现），记下页数由
//   调用者写一行 'W'。
typedef struct _RKG_VOPMMU_TSINK {
  uint32_t Missed;
} RKG_VOPMMU_TSINK;

static void
RkgVopMmuTableSetPte (void *Ctx, uint32_t Dir, uint32_t Pte, uint32_t Ent)
{
  RKG_VOPMMU_TSINK *S = (RKG_VOPMMU_TSINK *)Ctx;

  if (Dir >= RKG_VOPMMU_DIR_ENTRIES || RkgVopMmuTable.PtCpu[Dir] == NULL) {
    S->Missed++;
    return;
  }
  ((volatile ULONG *)RkgVopMmuTable.PtCpu[Dir])[Pte] = (ULONG)Ent;
}

// MAP 与 UNMAP 的共同路径：核对、写表、dsb、清整表（或记待清）、计数。回 RKG_VOPMMU_AP_*。
static uint32_t
RkgVopMmuApertureWrite (const RKG_VOPMMU_APREQ *Req, PMDL Mdl, uint64_t *Iova, uint32_t *Zapped)
{
  RKG_VOPMMU_PA_SRC   Pa;
  RKG_VOPMMU_PTE_SINK Sink;
  RKG_VOPMMU_TSINK    Ts;
  RKG_VOPMMU_PLAN     Plan;
  uint32_t            St;
  uint32_t            Dir;
  uint32_t            Pte;
  uint64_t            First = 0;

  if (Iova != NULL) {
    *Iova = 0;
  }
  if (Zapped != NULL) {
    *Zapped = 0;
  }
  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  RtlZeroMemory(&Plan, sizeof(Plan));
  if (RkgVopMmuTablePlan(&Plan) != 0 && Plan.ApertureBase != 0) {
    Pa.Ctx = (void *)Mdl;
    Pa.Get = RkgVopMmuMdlPa;
    Ts.Missed = 0;
    Sink.Ctx = &Ts;
    Sink.Set = RkgVopMmuTableSetPte;
    St = RkgVopMmuCalcApWrite(&Plan, RkgVopMmuTable.Built, Req, &Pa, &Sink);
  } else {
    RtlZeroMemory(&Ts, sizeof(Ts));
    St = RKG_VOPMMU_AP_NOTREADY;                 // 表未建
  }
  if (St == RKG_VOPMMU_AP_OK) {
    GpuBarrier();                                // dsb：表项先于清整表与 VOP2 的读可见
    // 当场清整表只在就绪为 1 时做：就绪为 0 而分页还开着的情形（复位时关分页失败、表被故意留下）VOP2 可能正在复位
    // 或状态不明，不写它的寄存器，只记"待清"，下一次打开分页的步骤表清 TLB。
    if (RkgVopMmuPagingLive != 0 && RkgVopMmuReadyFlag != 0 && VopMmuVa != NULL) {
      RkgVopMmuZapTlb();                         // 两组各一笔命令 4，写入即完成
      RkgVopMmuApZaps++;
      if (Zapped != NULL) {
        *Zapped = 1u;
      }
    } else {
      (VOID)InterlockedExchange(&RkgVopMmuZapPending, 1);
    }
    if (Req->Map != 0u) {
      RkgVopMmuApMapOps++;
      RkgVopMmuApMapPages += Req->NumberOfPages;
    } else {
      LONG64 Prev;

      RkgVopMmuApUnmapOps++;
      RkgVopMmuApUnmapPages += Req->NumberOfPages;
      // VidMm 的哑页留一份（最多两个不同的值）：翻页的首末页核对（RkgVopMmuScanCheck）用它认出已撤下的区间。
      Prev = InterlockedCompareExchange64(&RkgVopMmuDummy[0], (LONG64)Req->DummyPa, 0);
      if (Prev != 0 && Prev != (LONG64)Req->DummyPa) {
        Prev = InterlockedCompareExchange64(&RkgVopMmuDummy[1], (LONG64)Req->DummyPa, 0);
        if (Prev != 0 && Prev != (LONG64)Req->DummyPa) {
          if (InterlockedIncrement(&RkgVopMmuDummyWarned) == 1) {
            GpuLog('W', "vopmmu: VidMm's dummy page changed again: %016llx was recorded, this unmap gives %016llx; the "
                   "first page check compares against the first dummy page and the newest one, an older dummy page is no "
                   "longer recognized (logged once)", (ULONGLONG)Prev, (ULONGLONG)Req->DummyPa);
          }
          (VOID)InterlockedExchange64(&RkgVopMmuDummy[1], (LONG64)Req->DummyPa);   // 第二格换成最新的一个
        }
      }
    }
    // 两条路径都回这一段第一页的 IOVA：paging.c 的日志（pg map_aperture / unmap_aperture）与诊断按它写地址
    RkgVopMmuCalcPageIdx(&Plan, (uint32_t)Req->OffsetInPages, 0u, &Dir, &Pte, &First);
    if (Iova != NULL) {
      *Iova = First;
    }
    if (Ts.Missed != 0u) {
      GpuLog('W', "vopmmu: aperture %s at offset 0x%llx: %u of %llu page(s) had no page table (the table object was "
             "torn down under the write), those entries were not written", (Req->Map != 0u) ? "map" : "unmap",
             (ULONGLONG)Req->OffsetInPages, Ts.Missed, (ULONGLONG)Req->NumberOfPages);
    }
  }
  RkgLockRelease(&RkgVopMmuLock);
  return St;
}

uint32_t
RkgVopMmuApertureMap (const RKG_VOPMMU_APREQ *Req, struct _MDL *Mdl, uint64_t *Iova, uint32_t *Zapped)
{
  if (Req == NULL) {
    return RKG_VOPMMU_AP_NOTREADY;
  }
  return RkgVopMmuApertureWrite(Req, (PMDL)Mdl, Iova, Zapped);
}

uint32_t
RkgVopMmuApertureUnmap (const RKG_VOPMMU_APREQ *Req, uint64_t *Iova, uint32_t *Zapped)
{
  if (Req == NULL) {
    return RKG_VOPMMU_AP_NOTREADY;
  }
  return RkgVopMmuApertureWrite(Req, NULL, Iova, Zapped);
}

// =====================================================================================================================
// 寄存器步骤：打开、关闭、换目录、清 TLB 与故障中断（复用视频 IOMMU 的第 2 版步骤表）
// =====================================================================================================================
// 三张步骤表在 rk_iommu_v2.h、执行器在 video_seq_calc.h，本文件只提供 vop_mmu 窗口的 MMIO 回调与调用入口。
//   打开、关闭与换目录在 PASSIVE 级的生命周期路径上执行，每一笔写之前写一行 'D' 并落盘（同视频上电链）；ISR、垂直
//   同步与 MAP 路径的清 TLB 用不写日志的回调集（ISR 在 DIRQL 不能写日志；清 TLB 每次翻页都做，逐笔落盘太贵）。
//   窗口没映射时入口不碰寄存器，写一行 'W' 说明原因（同一原因只写第一次）。
#define RKG_VOPMMU_STALL_MAX_US 50u      // 超过这个时长的延时在 PASSIVE 级让出处理器，更高的级拆成忙等（同视频执行器）

static uint32_t RkgVopMmuSeqRd (void *Ctx, uint32_t Space, uint32_t Off);
static VOID   RkgVopMmuSeqWr (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val);
static VOID   RkgVopMmuSeqDelay (void *Ctx, uint32_t Us);
static VOID   RkgVopMmuSeqBeforeWr (void *Ctx, const RKG_VID_SEQ_STEP *Step);
static VOID   RkgVopMmuSeqNote (void *Ctx, const RKG_VID_SEQ_STEP *Step, uint32_t Val);

// 打开、关闭与换目录用这一份：写前通知覆盖 VOP 的寄存器组，每一笔写之前写一行 'D' 并落盘
static const RKG_VID_SEQ_CB RkgVopMmuSeqCb = {
  RkgVopMmuSeqRd, RkgVopMmuSeqWr, RkgVopMmuSeqDelay, RkgVopMmuSeqBeforeWr, (1u << RKG_VID_SP_VOP_MMU), RkgVopMmuSeqNote
};
// ISR、垂直同步与清 TLB 用这一份：不写日志（BeforeMask 为 0、Note 为空）
static const RKG_VID_SEQ_CB RkgVopMmuIsrCb = {
  RkgVopMmuSeqRd, RkgVopMmuSeqWr, RkgVopMmuSeqDelay, NULL, 0u, NULL
};

// ISR 与 DPC 之间的状态（结构见 vopmmu.h）。ISR 是计数的唯一写者；Claim 由生命周期路径改。
static RKG_VOPMMU_IRQ RkgVopMmuIrq;
static volatile LONG  RkgVopMmuNoWinLogged;    // 窗口没映射的那一行 W 只写第一次
static volatile LONG  RkgVopMmuNoRunLogged;    // 没有结果缓冲的那一行 W 只写第一次

static uint32_t
RkgVopMmuSeqRd (void *Ctx, uint32_t Space, uint32_t Off)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Space != RKG_VID_SP_VOP_MMU || VopMmuVa == NULL || Off + sizeof(ULONG) > VopMmuLen) {
    return 0xFFFFFFFFu;                          // 不该走到：步骤表只读写两组窗口内的寄存器
  }
  return (uint32_t)READ_REGISTER_ULONG(&VopMmuVa[Off / sizeof(ULONG)]);
}

static VOID
RkgVopMmuSeqWr (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Space != RKG_VID_SP_VOP_MMU || VopMmuVa == NULL || Off + sizeof(ULONG) > VopMmuLen) {
    return;
  }
  WRITE_REGISTER_ULONG(&VopMmuVa[Off / sizeof(ULONG)], (ULONG)Val);
}

static VOID
RkgVopMmuSeqDelay (void *Ctx, uint32_t Us)
{
  LARGE_INTEGER Due;
  uint32_t      Chunk;

  UNREFERENCED_PARAMETER(Ctx);
  if (Us <= RKG_VOPMMU_STALL_MAX_US) {
    KeStallExecutionProcessor(Us);               // 轮询间隔 1 µs、长轮询间隔 100 µs 的一段
    return;
  }
  if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
    Due.QuadPart = -(LONGLONG)Us * 10;           // 相对时间，单位 100 ns
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Due);
    return;
  }
  while (Us != 0u) {
    Chunk = (Us > RKG_VOPMMU_STALL_MAX_US) ? RKG_VOPMMU_STALL_MAX_US : Us;
    KeStallExecutionProcessor(Chunk);
    Us -= Chunk;
  }
}

// 写前通知：先写一行 'D' 再落盘，卡在其中时日志文件的最后一行就是出错前的这一笔。Off 含组基址（0x000 或 0x100
//   起），从偏移就能分出是哪一组
static VOID
RkgVopMmuSeqBeforeWr (void *Ctx, const RKG_VID_SEQ_STEP *Step)
{
  UNREFERENCED_PARAMETER(Ctx);
  GpuLog('D', "vopmmu: step %lu 0x%03x <= 0x%08x", (ULONG)Step->No, Step->Off, Step->Val);
  GpuLogPersistStep();
}

// 说明步：关闭分页时"这一组分页没开"的说明行（不落盘，之后的第一笔写会落盘）
static VOID
RkgVopMmuSeqNote (void *Ctx, const RKG_VID_SEQ_STEP *Step, uint32_t Val)
{
  UNREFERENCED_PARAMETER(Ctx);
  GpuLog('D', "vopmmu: step %lu 0x%03x = 0x%08x: %s", (ULONG)Step->No, Step->Off, Val, RkgVidSeqNoteText(Step->Val));
}

// 窗口是否可访问。不能访问时写一行 'W'（对象、原因、映射字节数），同一原因只写第一次
static uint32_t
RkgVopMmuSeqReady (PCSTR What)
{
  if (VopMmuVa != NULL && VopMmuLen >= RKG_VOPMMU_WIN_LEN) {
    return 1;
  }
  if (InterlockedIncrement(&RkgVopMmuNoWinLogged) == 1) {
    GpuLog('W', "vopmmu: %s skipped: the register window is not mapped (%lu bytes; %s), no register is written",
           What, VopMmuLen, (VopMmuSource != NULL) ? VopMmuSource : "never mapped");
  }
  return 0;
}

// 失败行：组号、步号、偏移、期望与最后读数（与视频的失败行同一个口径，行首换成 vopmmu:）
static VOID
RkgVopMmuSeqFail (PCSTR What, const RKG_VID_MMU_RUN *Run)
{
  GpuLog('E', "vopmmu: %s failed at grp%lu step %lu 0x%03x: expect 0x%08x got 0x%08x (%lu polls)", What,
         Run->Group, (ULONG)Run->Seq.Step, Run->Seq.Off, Run->Seq.Expect, Run->Seq.Last, (ULONG)Run->Seq.Polls);
  if (Run->RollGroup != 0u || Run->Roll.Step != 0u) {
    GpuLog('E', "vopmmu: %s rollback failed at grp%lu step %lu 0x%03x: expect 0x%08x got 0x%08x", What,
           Run->RollGroup, (ULONG)Run->Roll.Step, Run->Roll.Off, Run->Roll.Expect, Run->Roll.Last);
  }
}

// 打开两组分页（接管与休眠恢复的 PASSIVE 路径）。返回 rk_iommu_v2.h 的 RKG_VID_MMU_*。第 8 步轮询超时时把两组
//   AUTO_GATING 的 bit1 置 1 后重试一趟，重试不再强制复位（vopmmu_calc.c 的 RkgVopMmuPagingOnCb）。本体由下面的
//   公开入口在互斥体之内调用。
static uint32_t
RkgVopMmuPagingOnBody (uint32_t ForceReset, uint32_t Dte, RKG_VID_MMU_RUN *Run, uint32_t *CfgModeSet)
{
  uint32_t Res;
  uint32_t Cfg = 0u;

  if (CfgModeSet != NULL) {
    *CfgModeSet = 0u;
  }
  if (Run == NULL) {
    GpuLog('W', "vopmmu: paging on skipped: no result buffer for the step that fails");
    return 1u;                                   // RKG_VID_MMU_FAILED
  }
  RtlZeroMemory(Run, sizeof(*Run));
  if (RkgVopMmuSeqReady("paging on") == 0u) {
    return 1u;
  }
  Res = RkgVopMmuPagingOnCb(&RkgVopMmuSeqCb, NULL, ForceReset, Dte, Run, &Cfg);
  if (CfgModeSet != NULL) {
    *CfgModeSet = Cfg;
  }
  if (Cfg != 0u) {
    GpuLog('W', "vopmmu: paging on: the paging-enabled poll did not complete with force reset %lu; AUTO_GATING bit1 "
           "(mmu_cfg_mode) was 0, set to 1 on both groups (bit31 and bit0 kept, the configuration then takes effect "
           "at once) and the table retried without a force reset: %s", ForceReset,
           (Res == 0u) ? "the retry opened both groups" : "the retry also failed");
  }
  if (Res != 0u) {
    RkgVopMmuSeqFail("paging on", Run);
    return Res;
  }
  GpuLog('I', "vopmmu: paging on (force reset %lu): grp0 dte 0x%08lx status 0x%08lx, grp1 dte 0x%08lx status 0x%08lx",
         ForceReset, RkgVopMmuReadReg(0u, RKG_VOPMMU_REG_DTE_ADDR), RkgVopMmuReadReg(0u, RKG_VOPMMU_REG_STATUS),
         RkgVopMmuReadReg(RKG_VOPMMU_GROUP_STRIDE, RKG_VOPMMU_REG_DTE_ADDR),
         RkgVopMmuReadReg(RKG_VOPMMU_GROUP_STRIDE, RKG_VOPMMU_REG_STATUS));
  return 0u;                                     // RKG_VID_MMU_OK
}

// 打开两组分页的公开入口：持互斥体（与 MAP/UNMAP、建表、关闭分页共用）。成功之后"两组分页已开"置起、"待清"归 0
//   （打开分页的步骤表里有清 TLB）。
uint32_t
RkgVopMmuPagingOn (uint32_t ForceReset, uint32_t Dte, RKG_VID_MMU_RUN *Run, uint32_t *CfgModeSet)
{
  uint32_t Res;

  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  Res = RkgVopMmuPagingOnBody(ForceReset, Dte, Run, CfgModeSet);
  if (Res == 0u) {
    (VOID)InterlockedExchange(&RkgVopMmuPagingLive, 1);
    (VOID)InterlockedExchange(&RkgVopMmuZapPending, 0);
  }
  RkgLockRelease(&RkgVopMmuLock);
  return Res;
}

// ---- 排空用的页表内存读写（停机交回与 ISR 共用） ---------------------------------------------------------------------
// 进出用 RkgVopMmuReadEnter / RkgVopMmuReadLeave：拆表先清"已建好"、再等读者计数归零才还页，所以这一次调用之内读写的
//   页不会被还掉。目录页与页表页都是写合并页，只做 4 字节对齐的单笔访问；写完做一次 dsb 再返回，排空随后发的命令 5
//   之后硬件重放的那笔读才看得到新表项（排空的循环里不再另插栅栏）。任何 IRQL 都可调：不取锁、不分配、不写日志。
static uint32_t
RkgVopMmuDrainRdDir (void *Ctx, uint32_t Dir)
{
  uint32_t Ent = 0u;

  UNREFERENCED_PARAMETER(Ctx);
  if (Dir < RKG_VOPMMU_DIR_ENTRIES && RkgVopMmuReadEnter() != 0u) {
    Ent = (uint32_t)RkgVopMmuTable.Dir[Dir];
    RkgVopMmuReadLeave();
  }
  return Ent;
}

static void
RkgVopMmuDrainWrDir (void *Ctx, uint32_t Dir, uint32_t Ent)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Dir < RKG_VOPMMU_DIR_ENTRIES && RkgVopMmuReadEnter() != 0u) {
    RkgVopMmuTable.Dir[Dir] = Ent;
    GpuBarrier();
    RkgVopMmuReadLeave();
  }
}

static uint32_t
RkgVopMmuDrainRdPte (void *Ctx, uint32_t Dir, uint32_t Pte)
{
  volatile ULONG *T;
  uint32_t        Ent = 0u;

  UNREFERENCED_PARAMETER(Ctx);
  if (Dir < RKG_VOPMMU_DIR_ENTRIES && Pte < RKG_VOPMMU_PT_ENTRIES && RkgVopMmuReadEnter() != 0u) {
    T = (volatile ULONG *)RkgVopMmuTable.PtCpu[Dir];
    if (T != NULL) {
      Ent = (uint32_t)T[Pte];
    }
    RkgVopMmuReadLeave();
  }
  return Ent;
}

static void
RkgVopMmuDrainWrPte (void *Ctx, uint32_t Dir, uint32_t Pte, uint32_t Ent)
{
  volatile ULONG *T;

  UNREFERENCED_PARAMETER(Ctx);
  if (Dir < RKG_VOPMMU_DIR_ENTRIES && Pte < RKG_VOPMMU_PT_ENTRIES && RkgVopMmuReadEnter() != 0u) {
    T = (volatile ULONG *)RkgVopMmuTable.PtCpu[Dir];
    if (T != NULL) {
      T[Pte] = Ent;
      GpuBarrier();
    }
    RkgVopMmuReadLeave();
  }
}

// 排空用的内存读写对象。哑页表的目录项值与驱动哑页的页表项值在这里按表对象算好：建表时分配的哑页表就是排空要指过去
//   的那一张。没有建表时两项都是 0（判为"没有可指的哑页"，排空不写表）。
static RKG_VOPMMU_MEM
RkgVopMmuDrainMem (void)
{
  RKG_VOPMMU_MEM Mem;

  Mem.Ctx = NULL;
  Mem.RdDir = RkgVopMmuDrainRdDir;
  Mem.WrDir = RkgVopMmuDrainWrDir;
  Mem.RdPte = RkgVopMmuDrainRdPte;
  Mem.WrPte = RkgVopMmuDrainWrPte;
  Mem.DummyPtEnt = (RkgVopMmuTable.Built != 0u) ? RkgVopMmuCalcDirEnt(RkgVopMmuTable.DummyPtPa) : 0u;
  Mem.DummyPteEnt = (RkgVopMmuTable.Built != 0u) ? RkgVopMmuCalcEnt(RkgVopMmuTable.DummyPa) : 0u;
  return Mem;
}

// 上一次停机交回的结局：强制复位掩码、两组最后的 STATUS 与出错 IOVA（固件启动失败时的关联行读它）。
static RKG_VOPMMU_HANDBACK RkgVopMmuHandback;
// 最近一次 GPU 电源域断电那一刻两组的读数（RkgVopMmuNoteGpuPower(0) 写），与"断电之后还没再上电"的标志：交回时标志
//   为 1 才把读数带进交回记录（GPU 上电之后的交回不带，免得把上一轮的断电记到这一轮）。
static RKG_VOPMMU_SNAP     RkgVopMmuGpuOff;
static volatile LONG       RkgVopMmuGpuIsOff;

// 记一次交回。StatusBefore 与 IovaBefore 是关分页之前的读数（下标是组号）：强制复位会清掉 PAGE_FAULT_ADDR，所以出错
//   IOVA 由调用者在关分页之前读好交进来。被强制复位的组取复位前那一刻的 STATUS（StopRun 的 FaultStatus）。
//   出错 IOVA 取第一个被强制复位的组；没有强制复位时取第一个在页错误态的组（交回前读到非 0 的那一组）。
static void
RkgVopMmuHandbackRecord (const uint32_t *StatusBefore, const uint64_t *IovaBefore, const RKG_VOPMMU_STOP_RUN *S)
{
  uint32_t g;

  RkgVopMmuHandback.Have = 0;
  RkgVopMmuHandback.ResetMask = S->ResetMask;
  RkgVopMmuHandback.FaultIova = 0;
  RkgVopMmuHandback.FaultGroup = 0;
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    RkgVopMmuHandback.Status[g] = ((S->ResetMask & (1u << g)) != 0u) ? S->FaultStatus[g] : StatusBefore[g];
  }
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    if ((S->ResetMask & (1u << g)) != 0u) {
      RkgVopMmuHandback.FaultIova = IovaBefore[g];
      RkgVopMmuHandback.FaultGroup = g;
      break;
    }
  }
  if (RkgVopMmuHandback.FaultIova == 0u) {
    for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
      if (IovaBefore[g] != 0u) {
        RkgVopMmuHandback.FaultIova = IovaBefore[g];
        RkgVopMmuHandback.FaultGroup = g;
        break;
      }
    }
  }
  RkgVopMmuHandback.Version = RKG_VOPMMU_HANDBACK_VERSION;
  if (RkgVopMmuGpuIsOff != 0) {
    RkgVopMmuHandback.GpuOff = RkgVopMmuGpuOff;    // 交回之前 GPU 断过电、还没再上电：带上断电那一刻的读数
  } else {
    RtlZeroMemory(&RkgVopMmuHandback.GpuOff, sizeof(RkgVopMmuHandback.GpuOff));
  }
  RkgVopMmuHandback.Have = 1;
}

void
RkgVopMmuHandbackGet (RKG_VOPMMU_HANDBACK *Out)
{
  uint32_t g;

  if (Out == NULL) {
    return;
  }
  Out->Have = RkgVopMmuHandback.Have;
  Out->ResetMask = RkgVopMmuHandback.ResetMask;
  Out->FaultIova = RkgVopMmuHandback.FaultIova;
  Out->FaultGroup = RkgVopMmuHandback.FaultGroup;
  Out->Version = RkgVopMmuHandback.Version;
  Out->GpuOff = RkgVopMmuHandback.GpuOff;
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    Out->Status[g] = RkgVopMmuHandback.Status[g];
  }
}

uint32_t
RkgVopMmuStatusNow (uint32_t *Status0, uint32_t *Status1)
{
  if (Status0 != NULL) {
    *Status0 = 0u;
  }
  if (Status1 != NULL) {
    *Status1 = 0u;
  }
  if (VopMmuVa == NULL || VopMmuLen < RKG_VOPMMU_WIN_LEN) {
    return 0u;
  }
  if (Status0 != NULL) {
    *Status0 = RkgVopMmuReadReg(0u, RKG_VOPMMU_REG_STATUS);
  }
  if (Status1 != NULL) {
    *Status1 = RkgVopMmuReadReg(RKG_VOPMMU_GROUP_STRIDE, RKG_VOPMMU_REG_STATUS);
  }
  return 1u;
}

// ---- GPU 电源域断电/上电那一刻的读数（诊断，只读；vopmmu.h 同名一节） -------------------------------
#define RKG_VOPMMU_ST_IDLE   0x00000008u   // STATUS bit3：idle（主线 RK_MMU_STATUS_IDLE）
#define RKG_VOPMMU_ST_TEXT   112u          // 一组读法的文字（最长约 90 字符）
#define RKG_VOPMMU_SNAP_TEXT 240u          // 两组读法的文字

void
RkgVopMmuStatusText (uint32_t Status, uint32_t FaultIova, char *Buf, uint32_t Size)
{
  PCSTR Stall = ((Status & RKG_VID_MMU_ST_STALL) != 0u) ? "stall 1, " : "";

  if (Buf == NULL || Size == 0u) {
    return;
  }
  if ((Status & RKG_VID_MMU_ST_FAULT) != 0u) {
    (VOID)RtlStringCbPrintfA(Buf, Size, "0x%08lx (paging %lu, %sidle %lu, replay empty %lu, fault %s 0x%08lx bus 0x%02lx)",
                             (ULONG)Status, (ULONG)(Status & RKG_VID_MMU_ST_PAGING), Stall,
                             (ULONG)((Status & RKG_VOPMMU_ST_IDLE) != 0u), (ULONG)((Status & RKG_VOPMMU_ST_REPLAY_EMPTY) != 0u),
                             ((Status & RKG_VID_MMU_ST_FAULT_WR) != 0u) ? "write" : "read", (ULONG)FaultIova,
                             (ULONG)((Status >> RKG_VOPMMU_ST_BUS_ID_SHIFT) & RKG_VOPMMU_ST_BUS_ID_MASK));
  } else {
    (VOID)RtlStringCbPrintfA(Buf, Size, "0x%08lx (paging %lu, %sidle %lu, replay empty %lu, no fault)", (ULONG)Status,
                             (ULONG)(Status & RKG_VID_MMU_ST_PAGING), Stall, (ULONG)((Status & RKG_VOPMMU_ST_IDLE) != 0u),
                             (ULONG)((Status & RKG_VOPMMU_ST_REPLAY_EMPTY) != 0u));
  }
}

uint32_t
RkgVopMmuSnapNow (RKG_VOPMMU_SNAP *Out)
{
  ULONG g;

  if (Out == NULL) {
    return 0u;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->Have = 1u;
  if (VopMmuVa == NULL || VopMmuLen < RKG_VOPMMU_WIN_LEN || VopMmuProbed == 0) {
    return 0u;                                       // 没映射，或接管探测还没读过（VOP2 可能没上电）：一个寄存器都不读
  }
  Out->Mapped = 1u;
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    Out->Status[g] = RkgVopMmuReadReg(g * RKG_VOPMMU_GROUP_STRIDE, RKG_VOPMMU_REG_STATUS);
    Out->FaultIova[g] = ((Out->Status[g] & RKG_VID_MMU_ST_FAULT) != 0u)
                            ? (uint32_t)RkgVopMmuReadReg(g * RKG_VOPMMU_GROUP_STRIDE, RKG_VID_MMU_PAGE_FAULT)
                            : 0u;
  }
  return 1u;
}

// 两组读法写成"grp0 …, grp1 …"；没有读时写原因。回页错误位为 1 的组的掩码（bit g = 组 g）。
static uint32_t
RkgVopMmuSnapText (const RKG_VOPMMU_SNAP *S, PCHAR Buf, size_t Size)
{
  CHAR     T0[RKG_VOPMMU_ST_TEXT];
  CHAR     T1[RKG_VOPMMU_ST_TEXT];
  uint32_t Faults = 0u;
  ULONG    g;

  if (S->Mapped == 0u) {
    (VOID)RtlStringCbCopyA(Buf, Size, "not read (no vop_mmu window mapped, or the display had not taken VOP2 over)");
    return 0u;
  }
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    if ((S->Status[g] & RKG_VID_MMU_ST_FAULT) != 0u) {
      Faults |= 1u << g;
    }
  }
  RkgVopMmuStatusText(S->Status[0], S->FaultIova[0], T0, sizeof(T0));
  RkgVopMmuStatusText(S->Status[1], S->FaultIova[1], T1, sizeof(T1));
  (VOID)RtlStringCbPrintfA(Buf, Size, "grp0 %s, grp1 %s", T0, T1);
  return Faults;
}

// GPU 断电之前与上电之后各一行。断电那一行是交回记录里"断电那一刻"的来处：有组带着页错误时写 'W'。
void
RkgVopMmuNoteGpuPower (uint32_t On)
{
  RKG_VOPMMU_SNAP S;
  CHAR            Text[RKG_VOPMMU_SNAP_TEXT];
  uint32_t        Faults;

  (VOID)RkgVopMmuSnapNow(&S);
  if (On == 0u) {
    RkgVopMmuGpuOff = S;
    (VOID)InterlockedExchange(&RkgVopMmuGpuIsOff, 1);
  } else {
    (VOID)InterlockedExchange(&RkgVopMmuGpuIsOff, 0);
  }
  Faults = RkgVopMmuSnapText(&S, Text, sizeof(Text));
  if (S.Mapped == 0u) {
    GpuLog('I', "vopmmu: at the GPU power-%s: %s", (On != 0u) ? "on" : "off", Text);
    return;
  }
  GpuLog((Faults != 0u) ? 'W' : 'I', "vopmmu: at the GPU power-%s (%s): %s; fault mask 0x%lx%s", (On != 0u) ? "on" : "off",
         (On != 0u) ? "bus idle released" : "domain still on, before the power gate", Text, (ULONG)Faults,
         (Faults == 0u)  ? ""
         : (On != 0u)    ? ": a group still holds a faulted access as the GPU bus comes back"
                         : ": a group holds a faulted access while the GPU power domain is cut");
}

void
RkgVopMmuGpuOffGet (RKG_VOPMMU_SNAP *Out)
{
  if (Out != NULL) {
    *Out = RkgVopMmuGpuOff;
  }
}

// 固件启动失败时的三行（vopmmu.h）。交回那一刻的出错 IOVA 只记了一组（FaultGroup）：那一组的页错误位为 1 时接上它。
void
RkgVopMmuLogPowerOrder (const RKG_VOPMMU_HANDBACK *Hb, const char *Src)
{
  RKG_VOPMMU_SNAP S;
  CHAR            A[RKG_VOPMMU_SNAP_TEXT];
  CHAR            B[RKG_VOPMMU_SNAP_TEXT];
  uint32_t        Faults;
  ULONG           g;

  if (Hb == NULL || Hb->Have == 0u) {
    GpuLog('W', "fw: vop_mmu power order 1/3: no handback record, nothing to decode");
    GpuLog('W', "fw: vop_mmu power order 2/3: no handback record: whether the GPU power domain was cut before a handback "
           "is not known");
  } else {
    RtlZeroMemory(&S, sizeof(S));
    S.Have = 1u;
    S.Mapped = 1u;
    for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
      S.Status[g] = Hb->Status[g];
      S.FaultIova[g] = (g == Hb->FaultGroup) ? (uint32_t)Hb->FaultIova : 0u;
    }
    (VOID)RkgVopMmuSnapText(&S, A, sizeof(A));
    GpuLog('W', "fw: vop_mmu power order 1/3: last handback (%s, record version %lu, force reset mask 0x%lx): %s",
           (Src != NULL) ? Src : "unknown source", (ULONG)Hb->Version, (ULONG)Hb->ResetMask, A);
    if (Hb->Version < 2u) {
      GpuLog('W', "fw: vop_mmu power order 2/3: GPU power domain before that handback: not recorded (a version %lu record "
             "has no GPU power-off reading)", (ULONG)Hb->Version);
    } else if (Hb->GpuOff.Have == 0u) {
      GpuLog('W', "fw: vop_mmu power order 2/3: GPU power domain before that handback: on (the driver had not cut it "
             "between its last power-on and that handback)");
    } else {
      Faults = RkgVopMmuSnapText(&Hb->GpuOff, B, sizeof(B));
      GpuLog('W', "fw: vop_mmu power order 2/3: GPU power domain before that handback: cut, at the cut %s; fault mask "
             "0x%lx%s", B, (ULONG)Faults, (Faults != 0u) ? ": a group held a faulted access across the cut" : "");
    }
  }
  (VOID)RkgVopMmuSnapNow(&S);
  (VOID)RkgVopMmuSnapText(&S, A, sizeof(A));
  if (RkgVopMmuGpuOff.Have != 0u) {
    (VOID)RkgVopMmuSnapText(&RkgVopMmuGpuOff, B, sizeof(B));
  } else {
    (VOID)RtlStringCbCopyA(B, sizeof(B), "none");
  }
  GpuLog('W', "fw: vop_mmu power order 3/3: now %s; last GPU power-off in this image: %s", A, B);
}

// 停机交回时的关分页入口：按 RkgVopMmuStopCb 先把页错误位为 1 的组排空（把出错的 IOVA 指到哑页、发命令 5 让挂起的读
//   做完），再先组 1 后组 0 关掉两组；排空之后仍在页错误态的组才按强制复位清掉。成功时一律打出 vopmmu: paging off: 行，
//   排空过的组另各写一行。
uint32_t
RkgVopMmuStop (uint32_t CheckOk, RKG_VID_MMU_RUN *Run, RKG_VOPMMU_STOP_RUN *StopOut)
{
  RKG_VOPMMU_STOP_RUN Local;
  RKG_VOPMMU_STOP_RUN *S = (StopOut != NULL) ? StopOut : &Local;
  RKG_VOPMMU_MEM        Mem;
  uint32_t              StBefore[RKG_VOPMMU_GROUP_COUNT];
  uint64_t              IovaBefore[RKG_VOPMMU_GROUP_COUNT];
  uint32_t              Res;
  ULONG                 g;

  RtlZeroMemory(S, sizeof(*S));
  if (Run == NULL) {
    if (InterlockedIncrement(&RkgVopMmuNoRunLogged) == 1) {
      GpuLog('W', "vopmmu: paging off skipped: no result buffer for the step that fails");
    }
    S->KeepTable = 1u;
    return 1u;
  }
  RtlZeroMemory(Run, sizeof(*Run));
  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  if (RkgVopMmuSeqReady("paging off") == 0u) {
    S->KeepTable = 1u;
    RkgLockRelease(&RkgVopMmuLock);
    return 1u;
  }
  // 关分页之前的现场：两组 STATUS，以及在页错误态的组的 PAGE_FAULT_ADDR。强制复位会清掉那个寄存器，而
  //   fw.c 的固件启动失败关联行要用它，所以先读一遍交下去（只读，不改行为）。
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    StBefore[g] = RkgVopMmuReadReg((ULONG)g * RKG_VOPMMU_GROUP_STRIDE, RKG_VID_MMU_STATUS);
    IovaBefore[g] = ((StBefore[g] & RKG_VID_MMU_ST_FAULT) != 0u)
                        ? (uint64_t)RkgVopMmuReadReg((ULONG)g * RKG_VOPMMU_GROUP_STRIDE, RKG_VID_MMU_PAGE_FAULT)
                        : 0ull;
  }
  Mem = RkgVopMmuDrainMem();
  Res = RkgVopMmuStopCb(&RkgVopMmuSeqCb, NULL, CheckOk, Run, &Mem, S);
  RkgVopMmuHandbackRecord(StBefore, IovaBefore, S);
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    if (S->Drain[g].Rounds != 0u) {
      if (S->Drain[g].ReplayPending != 0u) {
        // 页错误已经清掉、重放缓冲还空不出来：这一组已不带页错误，按无页错误关分页（不强制复位），行里把两种状态分开写。
        GpuLog('W', "vopmmu: handback drain: grp%lu page fault cleared but the replay buffer is still not empty after "
               "%lu round(s) and %lu table write(s), last status 0x%08lx, last iova 0x%08llx (stuck on the same iova "
               "%s); paging is closed as if there were no page fault, no force reset",
               g, (ULONG)S->Drain[g].Rounds, (ULONG)S->Drain[g].Writes, (ULONG)S->Drain[g].Status,
               (ULONGLONG)S->Drain[g].LastIova, (S->Drain[g].Stuck != 0u) ? "yes" : "no");
      } else {
        GpuLog((S->Drain[g].Drained != 0u) ? 'I' : 'W',
               "vopmmu: handback drain: grp%lu %s after %lu round(s) and %lu table write(s), last status 0x%08lx, last iova "
               "0x%08llx (stuck on the same iova %s)",
               g, (S->Drain[g].Drained != 0u) ? "drained" : "still in the page fault state", (ULONG)S->Drain[g].Rounds,
               (ULONG)S->Drain[g].Writes, (ULONG)S->Drain[g].Status, (ULONGLONG)S->Drain[g].LastIova,
               (S->Drain[g].Stuck != 0u) ? "yes" : "no");
      }
    }
  }
  if (Res != 0u) {
    if (CheckOk != 0u) {
      RkgVopMmuSeqFail("paging off", Run);
    }
    RkgLockRelease(&RkgVopMmuLock);
    return Res;
  }
  (VOID)InterlockedExchange(&RkgVopMmuPagingLive, 0);
  (VOID)InterlockedExchange(&RkgVopMmuZapPending, 0);
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    if ((S->ResetMask & (1u << g)) != 0u) {
      // 强制复位只在这一组的排空没有收工之后做：W 行带上排空的最后读数（轮数、表项笔数、最后的 STATUS 与 IOVA），
      //   没有排空（Mem 为空、或这一组没有走到排空）时这两项为 0。
      GpuLog('W', "vopmmu: grp%lu active fault (status 0x%08lx) cleared by force reset during handback after stall timed out "
             "(drain: %lu round(s), %lu table write(s), last status 0x%08lx, last iova 0x%08llx)",
             g, (ULONG)S->FaultStatus[g], (ULONG)S->Drain[g].Rounds, (ULONG)S->Drain[g].Writes,
             (ULONG)S->Drain[g].Status, (ULONGLONG)S->Drain[g].LastIova);
    }
  }
  GpuLog('I', "vopmmu: paging off: grp0 status 0x%08lx dte 0x%08lx, grp1 status 0x%08lx dte 0x%08lx (force reset mask 0x%lx)",
         RkgVopMmuReadReg(0u, RKG_VOPMMU_REG_STATUS), RkgVopMmuReadReg(0u, RKG_VOPMMU_REG_DTE_ADDR),
         RkgVopMmuReadReg(RKG_VOPMMU_GROUP_STRIDE, RKG_VOPMMU_REG_STATUS),
         RkgVopMmuReadReg(RKG_VOPMMU_GROUP_STRIDE, RKG_VOPMMU_REG_DTE_ADDR), (ULONG)S->ResetMask);
  RkgLockRelease(&RkgVopMmuLock);
  return 0u;
}

// 清除整表（两组各一笔命令 4，写入即完成）。MAP/UNMAP 与打开、关闭分页的路径共用；不写日志
void
RkgVopMmuZapTlb (void)
{
  if (VopMmuVa == NULL || VopMmuLen < RKG_VOPMMU_WIN_LEN) {
    return;
  }
  RkgVopMmuZapTlbCb(&RkgVopMmuIsrCb, NULL);
}

// =====================================================================================================================
// 休眠恢复：补恒等窗口、逐组打开或换目录
// =====================================================================================================================
// 页表在非分页内存里，随休眠映像回来；VOP2 与 vop_mmu 可能被固件复位（两组回到复位值），也可能仍开着（只经过适配器
//   D3 时电源域不掉电）。恢复按恢复分类（RkgVopMmuCalcRestore 的结论）逐组处理：保持的组一笔不写；分页没开的组打开；
//   目录不同的组换目录。不先关再开——关掉分页的那一刻 VOP2 会把光圈里的 IOVA 当物理地址读。
// 打开任何一组之前先安排第一个口此刻读的地址：已在恒等窗口里就不动；不在且不与光圈、自管区重叠就补一段恒等表项
//   （固件可能把画面换到别的物理地址）；与光圈或自管区重叠就先关第一个口桌面窗口（由显示侧做，本文件只给结论）。
// 恒等窗口写表项之前先把规划的窗口扩成并集：故障行按区间归类（RkgVopMmuCalcInterval）与交回核对照此认得出，ISR 也靠它
//   把这一段排除在排空之外。
// 页表对象是文件级的一份：本驱动只有一个显示上下文，同一设备重启时表在 RkgDispStart 重建、在 RkgDispStop 拆掉，
//   没有并发的第二个实例。

// 把 [Pa, Pa + Len) 按 IOVA = 物理地址补进表（调用方持互斥体）。与光圈或自管区的目录项重叠时拒绝：那两段的表项
//   分别归 VidMm 与光标、3D 表、蓝屏缓冲。回 1 = 写好；0 = 表未建、范围不在 4 GiB 以内或页表页取不到（一个表项也
//   不写之前就拒绝时才回 0）。
static uint32_t
RkgVopMmuIdentityAddBody (uint64_t Pa, uint64_t Len)
{
  volatile ULONG *T = NULL;
  uint64_t        A;
  uint64_t        End;
  uint32_t        Cur;
  uint32_t        Dir;
  uint32_t        First;
  uint32_t        Last;

  if (RkgVopMmuTable.Built == 0 || RkgVopMmuTable.Eng == NULL || Len == 0u || Pa >= (uint64_t)0x100000000ull) {
    return 0u;
  }
  A = Pa & ~(uint64_t)(RKG_VOPMMU_PAGE_SIZE - 1u);
  End = (Pa + Len + RKG_VOPMMU_PAGE_SIZE - 1u) & ~(uint64_t)(RKG_VOPMMU_PAGE_SIZE - 1u);
  if (End <= A || End > (uint64_t)0x100000000ull) {
    return 0u;                                   // 越过目录覆盖的 4 GiB：没有目录项可放
  }
  First = (uint32_t)(A >> 22);
  Last = (uint32_t)((End - 1u) >> 22);
  if (Last >= RkgVopMmuTable.Plan.ApertureDirFirst &&
      First < RkgVopMmuTable.Plan.ApertureDirFirst + RKG_VOPMMU_APERTURE_TABLES) {
    return 0u;                                   // 光圈的表项由 VidMm 的 MAP/UNMAP 写
  }
  if (First < (uint32_t)(RKG_VOPMMU_SELF_SIZE >> 22)) {
    return 0u;                                   // 自管区的表项由光标、3D 表与蓝屏缓冲用
  }
  // 规划的窗口先扩：这一段的第一笔表项一写下去，目录项就有效了，而故障中断按 RkgVopMmuCalcInterval 判区间时只认
  //   规划里的恒等窗口。若等表项写完才扩，那段时间里 ISR 会把这一段判成"所有已映射区间之外"（页表项有效的地址 ISR
  //   不写，但目录项刚由 RkgVopMmuTableAttach 建好的那一笔表项还没落的当口，ISR 会把它改指哑页表），整块恒等映射被
  //   静默改掉。互斥体挡不住 DIRQL 上的 ISR，真正把两个写者分开的是区间判定，所以先扩规划、再写表项。
  if (RkgVopMmuTable.Plan.Identity == 0u) {
    // 两项下标先写、Identity 最后写：ISR 读到 Identity 为 1 时，两个下标按程序次序已经落好，不会出现"认出这一段是
    //   恒等窗口、却还不知道它覆盖哪几项"的中间状态。
    RkgVopMmuTable.Plan.IdDirFirst = First;
    RkgVopMmuTable.Plan.IdDirLast = Last;
    RkgVopMmuTable.Plan.Identity = 1u;
  } else {
    if (First < RkgVopMmuTable.Plan.IdDirFirst) {
      RkgVopMmuTable.Plan.IdDirFirst = First;
    }
    if (Last > RkgVopMmuTable.Plan.IdDirLast) {
      RkgVopMmuTable.Plan.IdDirLast = Last;
    }
  }
  GpuBarrier();                                  // dsb：规划的扩写先于表项对 ISR 与 VOP2 可见
  Cur = RKG_VOPMMU_DIR_ENTRIES;                  // 一个不存在的目录项：强制第一次挂表
  for (; A < End; A += RKG_VOPMMU_PAGE_SIZE) {
    Dir = (uint32_t)(A >> 22);
    if (Dir != Cur) {
      T = RkgVopMmuTableAttach(RkgVopMmuTable.Eng, Dir);
      if (T == NULL) {
        return 0u;
      }
      Cur = Dir;
    }
    if (T == NULL) {
      return 0u;                               // 不该走到：第一页一定挂过表
    }
    T[(uint32_t)((A >> 12) & (RKG_VOPMMU_PT_ENTRIES - 1u))] = RkgVopMmuCalcEnt(A);
  }
  GpuBarrier();                                  // dsb：表项先于清 TLB 与 VOP2 的读可见
  // 表项写完要清整表才生效（上屏的第 5 步）：两组都保持（KEEP）时不会再执行带清 TLB 的打开或换目录表，
  // 这一笔必须在这里做；分页没开时只记"待清"。
  RkgVopMmuSelfZapBody();
  return 1u;
}

uint32_t
RkgVopMmuRestorePlan (uint64_t Port0Pa, uint64_t Port0Len, RKG_VOPMMU_RESUME *Out)
{
  RKG_VOPMMU_PLAN Plan;
  uint64_t        DirPa;
  uint32_t        Status[2];
  uint32_t        Dte[2];
  uint32_t        Ok;
  ULONG           g;

  if (Out == NULL) {
    return 0u;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (VopMmuVa == NULL || VopMmuLen < RKG_VOPMMU_WIN_LEN) {
    if (InterlockedIncrement(&RkgVopMmuNoWinLogged) == 1) {
      GpuLog('W', "vopmmu: resume skipped: the register window is not mapped (%lu bytes; %s), the two groups are left "
             "as the firmware left them", VopMmuLen, (VopMmuSource != NULL) ? VopMmuSource : "never mapped");
    }
    return 0u;
  }
  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  if (RkgVopMmuTablePlan(&Plan) == 0) {
    RkgLockRelease(&RkgVopMmuLock);
    return 0u;                                   // 没有建表：分页没由本驱动打开过，没有要恢复的
  }
  DirPa = RkgVopMmuTable.DirPa;
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    ULONG Base = (ULONG)g * RKG_VOPMMU_GROUP_STRIDE;

    Status[g] = (uint32_t)RkgVopMmuReadReg(Base, RKG_VOPMMU_REG_STATUS);
    Dte[g] = (uint32_t)RkgVopMmuReadReg(Base, RKG_VOPMMU_REG_DTE_ADDR);
  }
  Ok = RkgVopMmuCalcResume(&Plan, DirPa, Status[0], Dte[0], Status[1], Dte[1], Port0Pa, Port0Len, Out);
  RkgLockRelease(&RkgVopMmuLock);
  GpuLog('I', "vopmmu: resume: grp0 status 0x%08lx dte 0x%08lx -> %s, grp1 status 0x%08lx dte 0x%08lx -> %s; port 0 "
         "scan 0x%016llx + 0x%llx -> %s (directory %016llx)", Status[0], Dte[0],
         (Out->Action[0] == RKG_VOPMMU_RESTORE_KEEP) ? "keep" :
           ((Out->Action[0] == RKG_VOPMMU_RESTORE_SWITCH) ? "switch the table" : "open"),
         Status[1], Dte[1],
         (Out->Action[1] == RKG_VOPMMU_RESTORE_KEEP) ? "keep" :
           ((Out->Action[1] == RKG_VOPMMU_RESTORE_SWITCH) ? "switch the table" : "open"),
         (ULONGLONG)Port0Pa, (ULONGLONG)Port0Len,
         (Out->Fw == RKG_VOPMMU_FW_INSIDE) ? "already in the identity window" :
           ((Out->Fw == RKG_VOPMMU_FW_ADD) ? "add an identity window" : "close the port 0 desktop window first"),
         (ULONGLONG)DirPa);
  return Ok;
}

uint32_t
RkgVopMmuRestoreRun (const RKG_VOPMMU_RESUME *In, struct _RKG_VID_MMU_RUN *Run)
{
  RKG_VOPMMU_PLAN   Plan;
  RKG_VID_MMU_RUN   Local;
  RKG_VID_MMU_SW_RUN Sw;
  uint32_t          Steps[RKG_VOPMMU_GROUP_COUNT + 2u];
  uint32_t          N;
  uint32_t          I;
  uint32_t          Dte;
  uint32_t          Ok = 1u;
  uint32_t          Wrote = 0u;
  uint32_t          FwFailed = 0u;

  if (In == NULL || Run == NULL) {
    return 0u;
  }
  RtlZeroMemory(Run, sizeof(*Run));
  RtlZeroMemory(&Local, sizeof(Local));
  RtlZeroMemory(&Sw, sizeof(Sw));
  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  if (RkgVopMmuTablePlan(&Plan) == 0) {
    RkgLockRelease(&RkgVopMmuLock);
    return 0u;
  }
  Dte = RkgVopMmuCalcDirEnt(RkgVopMmuTable.DirPa);
  N = RkgVopMmuCalcResumeOrder(In, Steps, RKG_VOPMMU_GROUP_COUNT + 2u);
  for (I = 0u; I < N && Ok != 0u; I++) {
    uint32_t Kind = Steps[I] >> 8;
    uint32_t Group = Steps[I] & 0xFFu;

    switch (Kind) {
      case RKG_VOPMMU_RSTEP_FW:
        if (In->Fw == RKG_VOPMMU_FW_ADD && RkgVopMmuIdentityAddBody(In->FwPa, In->FwLen) == 0u) {
          // 补不上就不打开任何组：打开之后 VOP2 会按 IOVA 读这一段，目录项无效即页错误
          GpuLog('W', "vopmmu: resume: the identity window for 0x%016llx + 0x%llx was not added (the page table is "
                 "built %lu, its directory %016llx); no group is opened, the firmware window stays unmapped",
                 (ULONGLONG)In->FwPa, (ULONGLONG)In->FwLen, RkgVopMmuTable.Built, (ULONGLONG)RkgVopMmuTable.DirPa);
          Run->Group = RKG_VOPMMU_GROUP_COUNT;   // 不是某一组：调用者的失败行按它写"补恒等窗口那一步"
          Run->Seq.Step = 0u;
          FwFailed = 1u;
          Ok = 0u;
        }
        break;
      case RKG_VOPMMU_RSTEP_OPEN:
        if (RkgVopMmuPagingOnGroupCb(&RkgVopMmuSeqCb, NULL, Dte, Group, &Local) != RKG_VID_MMU_OK) {
          *Run = Local;
          Ok = 0u;
        } else {
          Wrote = 1u;
        }
        break;
      case RKG_VOPMMU_RSTEP_SWITCH:
        if (RkgVopMmuDirSwitchGroupCb(&RkgVopMmuSeqCb, NULL, Dte, Group, &Sw) == 0u) {
          Run->Group = Sw.Group;
          Run->Seq = Sw.Seq;
          Ok = 0u;
        } else {
          Wrote = 1u;
        }
        break;
      default:                                 // RKG_VOPMMU_RSTEP_DESK：桌面由显示侧按现有分类重写
        break;
    }
  }
  if (Ok != 0u) {
    (VOID)InterlockedExchange(&RkgVopMmuPagingLive, 1);
    (VOID)InterlockedExchange(&RkgVopMmuZapPending, 0);
  }
  RkgLockRelease(&RkgVopMmuLock);
  if (Wrote != 0u) {
    // 打开分页的表把两组 INT_MASK 写成 0；认领标志在开机接管时已置起，写过的组要把屏蔽写回 3，否则页错误不再
    // 上报、画面停在故障态也没有风暴保护（同接管"标志先于写 3"的次序）。
    RkgVopMmuIrqMask(1);
  }
  if (Ok == 0u) {
    if (FwFailed != 0u) {
      GpuLog('E', "vopmmu: resume: the identity window step failed (see the line above), no group was opened; the next "
             "adapter D0 retries the same classification");
    } else {
      GpuLog('E', "vopmmu: resume: grp%lu failed at step %lu, the groups before it keep their new state; the next "
             "adapter D0 retries the same classification", Run->Group, (ULONG)Run->Seq.Step);
    }
  } else {
    GpuLog('I', "vopmmu: resume: both groups end with paging on and this driver's directory %016llx",
           (ULONGLONG)RkgVopMmuTable.DirPa);
  }
  return Ok;
}

// 两组 INT_MASK 的写（生命周期路径调用）：On = 1 写 3、On = 0 写 0。打开分页的步骤表已把两组写 0；接管的顺序是
// "认领标志置起之后写 3"（同视频"屏蔽与标志的先后"），交回的次序是"先写 0、经中断同步清认领标志，再关分页"。每一笔
// 写之前写一行 'D' 并落盘（打开与关闭分页的每一笔写都这样），末尾写一行带两组读回的 'I'。
// 持 `vop_mmu` 互斥体：三个调用点（接管、交回、休眠恢复的恢复计划）都在打开或关闭分页的入口之外调它，没有一处已经
// 持着这把锁，因此不会重复取锁；持锁把这两笔写与打开、关闭分页、MAP/UNMAP 的写表排成同一串。
void
RkgVopMmuIrqMask (uint32_t On)
{
  uint32_t Val = (On != 0u) ? (uint32_t)RKG_VOPMMU_IRQ_MASK : 0u;
  ULONG    g;

  RkgVopMmuLockOnce();
  RkgLockAcquire(&RkgVopMmuLock);
  if (RkgVopMmuSeqReady((On != 0u) ? "interrupt unmask" : "interrupt mask") == 0u) {
    RkgLockRelease(&RkgVopMmuLock);
    return;
  }
  for (g = 0; g < RKG_VOPMMU_GROUP_COUNT; g++) {
    RKG_VID_SEQ_STEP Step;

    Step.No = 6u;                                // 与打开表的第 6 步同一个偏移
    Step.Op = RKG_VID_SEQ_WRITE;
    Step.Space = RKG_VID_SP_VOP_MMU;
    Step.IfRec0 = 0u;
    Step.Off = (uint32_t)g * RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK;
    Step.Val = Val;
    Step.Mask = 0u;
    Step.Expect = 0u;
    Step.RdOff = 0u;
    RkgVopMmuSeqBeforeWr(NULL, &Step);
    RkgVopMmuSeqWr(NULL, RKG_VID_SP_VOP_MMU, Step.Off, Val);
  }
  GpuLogPersistStep();
  GpuLog('I', "vopmmu: both groups int_mask = 0x%08x (grp0 0x%08lx, grp1 0x%08lx)", Val,
         RkgVopMmuReadReg(0u, RKG_VOPMMU_REG_INT_MASK),
         RkgVopMmuReadReg(RKG_VOPMMU_GROUP_STRIDE, RKG_VOPMMU_REG_INT_MASK));
  RkgLockRelease(&RkgVopMmuLock);
}

// 认领标志。置起时先清零计数（上一段的结果不带进这一段）；清除时随即清零，ISR 不再读寄存器。两者都由生命周期
//   路径在中断同步之后调用，调用时没有 ISR 在读这份状态
void
RkgVopMmuIrqClaim (uint32_t On)
{
  if (On != 0u) {
    RkgVopMmuIsrReset(&RkgVopMmuIrq);
    (VOID)InterlockedExchange((volatile LONG *)&RkgVopMmuIrq.Claim, 1);
    GpuLog('I', "vopmmu: page fault interrupts claimed; the ISR reads the two groups INT_STATUS from now on");
  } else {
    (VOID)InterlockedExchange((volatile LONG *)&RkgVopMmuIrq.Claim, 0);
    RkgVopMmuIsrReset(&RkgVopMmuIrq);
    GpuLog('I', "vopmmu: page fault interrupts released; the ISR no longer reads the two groups and the counters are "
           "cleared");
  }
}

// ISR 的 MMU 分支。窗口没映射或认领标志为 0 时回 0：vop_mmu 与 VOP2 共用一根中断线，认领标志置起之前 INT_MASK 是 0
uint32_t
RkgVopMmuIrqHandle (void)
{
  RKG_VOPMMU_PLAN Plan;
  RKG_VOPMMU_MEM  Mem;
  uint32_t        Have;

  if (VopMmuVa == NULL || VopMmuLen < RKG_VOPMMU_WIN_LEN) {
    return 0u;
  }
  // 运行期排空要用规划（判出错地址落在哪个区间）与表对象（写目录项）：没建表时规划为空、Mem 的两项表项值为 0，
  //   ISR 的排空函数不写表，只照旧发命令 4 与命令 5。
  Have = RkgVopMmuTablePlan(&Plan);
  Mem = RkgVopMmuDrainMem();
  return RkgVopMmuIsrRun(&RkgVopMmuIsrCb, NULL, &RkgVopMmuIrq, (Have != 0u) ? &Plan : NULL, &Mem);
}

// 垂直同步（三个 VP 的 FS_FIELD 各调一次）：风暴之后恢复屏蔽，并清零两组的每帧计数
void
RkgVopMmuIrqFrame (void)
{
  if (VopMmuVa == NULL || VopMmuLen < RKG_VOPMMU_WIN_LEN) {
    return;
  }
  RkgVopMmuIsrVsync(&RkgVopMmuIsrCb, NULL, &RkgVopMmuIrq);
}

// 一组页错误的现场快照：ISR 是这四个字段唯一的写者，这里逐个按 32 位原子读（写回取帧的逐步记录用）。
void
RkgVopMmuFaultSnap (uint32_t Group, RKG_VOPMMU_FAULT_SNAP *Out)
{
  if (Out == NULL) {
    return;
  }
  if (Group >= RKG_VOPMMU_GROUP_COUNT) {
    Out->Total = 0u;
    Out->Iova = 0u;
    Out->Write = 0u;
    Out->Status = 0u;
    return;
  }
  Out->Total = (uint32_t)InterlockedCompareExchange((volatile LONG *)&RkgVopMmuIrq.Total[Group], 0, 0);
  Out->Iova = (uint32_t)InterlockedCompareExchange((volatile LONG *)&RkgVopMmuIrq.LastIova[Group], 0, 0);
  Out->Write = (uint32_t)InterlockedCompareExchange((volatile LONG *)&RkgVopMmuIrq.LastWrite[Group], 0, 0);
  Out->Status = (uint32_t)InterlockedCompareExchange((volatile LONG *)&RkgVopMmuIrq.LastStatus[Group], 0, 0);
}

// 故障地址落在哪个区间（与 vopmmu.h 的 RkgVopMmuCalcInterval 同一口径，这里给出日志用的名字）
static PCSTR
RkgVopMmuIvName (uint32_t Iv)
{
  switch (Iv) {
  case RKG_VOPMMU_IV_APERTURE: return "inside the aperture (its table entry is written by MAP/UNMAP)";
  case RKG_VOPMMU_IV_SELF:     return "inside the driver-managed range";
  case RKG_VOPMMU_IV_IDENTITY: return "inside the firmware identity window";
  default:                     return "outside every mapped interval (the directory entry is invalid or the firmware "
                                      "window has no identity mapping)";
  }
}

// DPC 的故障行（DISPATCH，不拿锁、不碰寄存器）：每组第一次写全（组号、IOVA、读或写、落在哪个区间、次数），之后只
//   计数；风暴与恢复各写一行。计数按"自上次垂直同步"在 ISR 的垂直同步入口清零
void
RkgVopMmuIrqLog (void)
{
  RKG_VOPMMU_PLAN Plan;
  uint32_t        Have = RkgVopMmuTablePlan(&Plan);
  uint32_t        Group;

  for (Group = 0u; Group < RKG_VOPMMU_GROUP_COUNT; Group++) {
    uint32_t Page = RkgVopMmuIrq.Page[Group];
    uint32_t Bus = RkgVopMmuIrq.Bus[Group];

    if (Page != 0u) {
      (VOID)InterlockedExchangeAdd64(&RkgVopMmuFaultAcc, (LONG64)Page);
    }
    if ((Page | Bus) == 0u || RkgVopMmuIrq.Logged[Group] != 0u) {
      continue;                                  // 没有故障，或这一组的第一次已经写过（之后只计数）
    }
    RkgVopMmuIrq.Logged[Group] = 1;
    GpuLog('W', "vopmmu: grp%lu fault: %lu page fault(s) and %lu bus error(s) since the last vertical sync; last iova "
           "0x%08lx (%s), %s; the directory entry of that iova was pointed at the dummy page table %lu time(s); STATUS "
           "0x%08lx (page_fault_bus_id 0x%02lx) (logged in full once per group, later ones are only counted)",
           Group, Page, Bus, RkgVopMmuIrq.LastIova[Group],
           (RkgVopMmuIrq.LastWrite[Group] != 0u) ? "write access" : "read access",
           RkgVopMmuIvName((Have != 0u) ? RkgVopMmuCalcInterval(&Plan, RkgVopMmuIrq.LastIova[Group])
                                        : RKG_VOPMMU_IV_OTHER),
           (ULONG)RkgVopMmuIrq.Drain[Group], (ULONG)RkgVopMmuIrq.LastStatus[Group],
           (ULONG)((RkgVopMmuIrq.LastStatus[Group] >> RKG_VOPMMU_ST_BUS_ID_SHIFT) & RKG_VOPMMU_ST_BUS_ID_MASK));
  }
  if (RkgVopMmuIrq.Masked != 0u) {
    if (RkgVopMmuIrq.StormLogged == 0u) {
      RkgVopMmuIrq.StormLogged = 1;
      GpuLog('W', "vopmmu: page fault storm: grp%lu passed %u page faults since the last vertical sync, last iova 0x%08lx; "
             "both groups INT_MASK are 0 until the next vertical sync, the layer scanning that iova is not complete in "
             "this frame", RkgVopMmuIrq.StormGroup, RKG_VOPMMU_STORM_LIMIT, RkgVopMmuIrq.StormIova);
    }
  } else if (RkgVopMmuIrq.StormLogged != 0u) {
    RkgVopMmuIrq.StormLogged = 0;
    GpuLog('I', "vopmmu: page fault storm cleared: the group whose STATUS still reported a page fault was acknowledged "
           "and both groups INT_MASK are 3 again");
  }
}
