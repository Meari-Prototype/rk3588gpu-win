// dispout_hdptx.c：两个口的 HDMI PHY 初始化与关断——映射本口的 PHY、HDPTX GRF、PMU1CRU 与 CRU 主块，按
// dispout_hdptx.h 的写入计划执行，轮询 GRF STATUS，失败或停止时按关断计划把三个复位重新置位。
// 文档：DSP-HDMI-PHY
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 寄存器、时序与外部依据见 docs/display/hdmi/phy-pll/platform.md；写入序列与步骤划分见 docs/display/hdmi/phy-pll/design.md。
//
// 入口：锁相环相 RkgDispHdptxPhyCmnInit、lane 相 RkgDispHdptxPhyLaneInit（点亮与换模式按"锁相环 → 控制器配置 → lane"
//   分两次调）、两相连跑 RkgDispHdptxPhyRelock（第一个口按快照写回）、收口
//   RkgDispHdptxPhyAbort、停止清理 RkgDispHdptxStopCleanup、显示器关闭 RkgDispHdptxPhyPowerOff。写入序列都出自
//   dispout_hdptx.h 的纯函数，主机单测 test\hosttest_disp.c 与金标准逐笔比对。
//   * 四个窗的基址与四个复位位从端口描述表 RKG_DISP_PORT_HW 取，两个口都走这条序列；第一个口另要
//     FirstPortModeset != 0，开关为 0 时在入口拒绝，PHY0 一个位都不写（拒绝行每个入口只写第一行，之后只计数）。
//   * 日志前缀 disp.phy:；每一步写之前落盘（GpuLogPersist），停止响应时文件末行就是出错前的那一步。
//   * 锁相环参数按码率取（dispout_pll.c）。lane 相按码率选时钟档（高于 3 400 000 kHz 走 1/40 档，否则 1/10 档）；
//     LNTOP 的 0x804～0x814 只写不读，所以档位的依据（码率）记在模块静态量 mBitRateKhz 里：锁相环相成功时按口写、
//     关断时清 0，lane 相只读；没有记录就判失败并写原因。
//   * 失败收口、停止清理与显示器关闭共用一份关断计划（RkgDispHdptxDisablePlan，按 BSP rk_hdptx_phy_disable）。
//   * APB 复位脉冲（CRU 主块 SOFTRST_CON72 的本口位）在锁相环相的步骤 2 与关断计划的开头各做一次，照 BSP；
//     保持时间是计划里的延时项，由 RkgDispHdptxApply 原地忙等。
//
// IRQL：PASSIVE（KeStallExecutionProcessor 轮询，最多 50 × 20 µs + 50 × 100 µs；APB 复位脉冲每次另忙等 20 µs）。调用方（点亮序列）在 PASSIVE 持
//   Disp->Lock。锁相环相、lane 相与关断在写 PHY 期间持本口 DdcLock（RkgDispDdcLinkHold，锁序先 Disp->Lock 后
//   DdcLock）：这几段会停本口链路时钟，DDC 事务途中停会 SError，持锁让进行中的事务先做完、新事务等写完再查时钟守卫。
//   唯一的分配是一份写入计划（最多 160 项、2.5 KB，从分页池外的池取），返回前释放，不压内核栈。
#include "dispout.h"
#include "dispout_hdptx.h"

// 一次执行用的四个映射窗与端口表项（函数内局部，用完即解，不存设备扩展）
typedef struct _RKG_DISP_PHY_CTX {
  const RKG_DISP_PORT_HW *Hw;      // 本口的端口表项
  ULONG                   Port;
  volatile ULONG         *Phy;     // 本口 PHY 本体窗；NULL = 没映射
  volatile ULONG         *Grf;     // 本口 HDPTX GRF 页；NULL = 没映射
  volatile ULONG         *Cru;     // PMU1CRU（共享，只动本口复位位）；NULL = 没映射
  volatile ULONG         *TopCru;  // CRU 主块（共享，只动本口 APB 复位位）；NULL = 没映射
} RKG_DISP_PHY_CTX, *PRKG_DISP_PHY_CTX;

// 本次启动是否放开过本口 PHY 的复位（StopCleanup / Abort 的依据）。旧代码同样用模块静态量：单适配器实例，
// 本驱动的显示上下文只有一个。
static BOOLEAN mResetsReleased[RKG_DISP_PORT_COUNT];

// 本口锁相环相成功时记下的 TMDS 码率（kHz），lane 相按它选 1/10 还是 1/40 档；0 = 没有记录。
// 与"放开过复位"同一做法：PHY 寄存器读不回来（LNTOP 那一组只写不读），所以把档位依据记在软件里。
// 记的时机只有两个——锁相环相成功（写实际码率）与复位重新置位或本相失败（写 0），lane 相只读不写。
static uint32_t mBitRateKhz[RKG_DISP_PORT_COUNT];

static VOID
RkgDispHdptxSetBitRate (ULONG Port, uint32_t BitRateKhz)
{
  if (Port < RKG_DISP_PORT_COUNT) {
    mBitRateKhz[Port] = BitRateKhz;
  }
}

// 一相失败在哪。重走初始化的 E 行要写出哪一步、GRF STATUS 读到的值与期望值；两个公共入口不要它（传 NULL）。
typedef struct _RKG_DISP_PHY_FAIL {
  PCSTR Step;     // 失败的那一步（静态英文串）
  ULONG Polled;   // 1 = 失败在轮询，Status 是最后一次读到的值；0 = 轮询之前就失败，没读状态
  ULONG Status;   // GRF STATUS 最后一次读到的值
  ULONG Want;     // 期望 (Status & Want) == Want
} RKG_DISP_PHY_FAIL, *PRKG_DISP_PHY_FAIL;

static VOID
RkgDispHdptxFailSet (PRKG_DISP_PHY_FAIL Fail, PCSTR Step, ULONG Polled, ULONG Status, ULONG Want)
{
  if (Fail != NULL) {
    Fail->Step = Step;
    Fail->Polled = Polled;
    Fail->Status = Status;
    Fail->Want = Want;
  }
}

// 映射 PMU1CRU 与 CRU 主块。与另两个窗分开映射：PHY 或 GRF 窗映射失败时，关断计划仍能把复位写进这两窗。
// 两个都映射上才返回 TRUE。
static BOOLEAN
RkgDispHdptxMapCru (PRKG_DISP_PHY_CTX C)
{
  PHYSICAL_ADDRESS Pa;

  Pa.QuadPart = (LONGLONG)RKG_DISP_PMU1CRU_PHYS;
  C->Cru = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_PMU1CRU_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  Pa.QuadPart = (LONGLONG)RKG_DISP_CRU_PHYS;
  C->TopCru = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_GRF_WIN_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  return (C->Cru != NULL && C->TopCru != NULL);
}

// 四个窗一起映射（初始化路径）。映射是最初的风险步骤，调用点先落盘。
static BOOLEAN
RkgDispHdptxMap (PRKG_DISP_PHY_CTX C)
{
  PHYSICAL_ADDRESS Pa;

  Pa.QuadPart = (LONGLONG)C->Hw->PhyPa;
  C->Phy = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_PHY_WIN_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  Pa.QuadPart = (LONGLONG)C->Hw->HdptxGrfPa;
  C->Grf = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_GRF_WIN_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  return (C->Phy != NULL && C->Grf != NULL && RkgDispHdptxMapCru(C));
}

static VOID
RkgDispHdptxUnmap (PRKG_DISP_PHY_CTX C)
{
  if (C->TopCru != NULL) {
    MmUnmapIoSpace((PVOID)C->TopCru, RKG_DISP_GRF_WIN_LEN);
    C->TopCru = NULL;
  }
  if (C->Cru != NULL) {
    MmUnmapIoSpace((PVOID)C->Cru, RKG_DISP_PMU1CRU_LEN);
    C->Cru = NULL;
  }
  if (C->Grf != NULL) {
    MmUnmapIoSpace((PVOID)C->Grf, RKG_DISP_GRF_WIN_LEN);
    C->Grf = NULL;
  }
  if (C->Phy != NULL) {
    MmUnmapIoSpace((PVOID)C->Phy, RKG_DISP_PHY_WIN_LEN);
    C->Phy = NULL;
  }
}

// 执行一份写入计划。PHY 本体整字写（Mask 非 0 时先读回、只改这些位）；GRF、PMU1CRU 与 CRU 主块是 hiword 写，
// 写入值 = (Mask << 16) | (Val & Mask)，所以这三块的计划项 Mask 必须非 0。延时项原地忙等 Val 微秒。
// 所属的窗没有映射的那几笔跳过，回跳过的笔数：初始化路径四个窗都映射上才执行，跳过只发生在关断计划里。
// 延时项不属于任何窗，仍然等待，不计入跳过。
static ULONG
RkgDispHdptxApply (PRKG_DISP_PHY_CTX C, const RKG_DISP_PHY_WRITE *Plan, ULONG Count)
{
  ULONG I;
  ULONG Skipped = 0;

  for (I = 0; I < Count; I++) {
    const RKG_DISP_PHY_WRITE *W = &Plan[I];
    ULONG                     Off = W->Off / sizeof(ULONG);
    ULONG                     V;
    volatile ULONG           *Win;

    if (W->Space == RKG_DISP_PHY_SP_DELAY) {
      KeStallExecutionProcessor(W->Val);
      continue;
    }
    Win = (W->Space == RKG_DISP_PHY_SP_PHY)      ? C->Phy
          : (W->Space == RKG_DISP_PHY_SP_GRF)    ? C->Grf
          : (W->Space == RKG_DISP_PHY_SP_TOPCRU) ? C->TopCru
                                                 : C->Cru;
    if (Win == NULL) {
      Skipped++;
      continue;
    }
    if (W->Space == RKG_DISP_PHY_SP_PHY) {
      V = (W->Mask == 0) ? W->Val : ((READ_REGISTER_ULONG(&C->Phy[Off]) & ~W->Mask) | (W->Val & W->Mask));
      WRITE_REGISTER_ULONG(&C->Phy[Off], V);
    } else if (W->Space == RKG_DISP_PHY_SP_GRF) {
      WRITE_REGISTER_ULONG(&C->Grf[Off], (W->Mask << 16) | (W->Val & W->Mask));
    } else {
      WRITE_REGISTER_ULONG(&Win[Off], (W->Mask << 16) | (W->Val & W->Mask));
    }
  }
  return Skipped;
}

// 轮询 GRF STATUS 直到 (状态 & Mask) == Want；Polls 回尝试次数，Last 回最后一次读到的值。
static BOOLEAN
RkgDispHdptxPoll (PRKG_DISP_PHY_CTX C, ULONG Mask, ULONG Want, ULONG Tries, ULONG Us, PULONG Polls, PULONG Last)
{
  ULONG Try;
  ULONG V = 0;

  for (Try = 0; Try < Tries; Try++) {
    V = READ_REGISTER_ULONG(&C->Grf[RKG_DISP_PHY_GRF_STATUS / sizeof(ULONG)]);
    if ((V & Mask) == Want) {
      *Polls = Try + 1;
      *Last = V;
      return TRUE;
    }
    KeStallExecutionProcessor(Us);
  }
  *Polls = Tries;
  *Last = V;
  return FALSE;
}

// 关断（失败收口、停止清理、显示器关闭共用）：按 RkgDispHdptxDisablePlan 给 APB 一个复位脉冲、关 lane、三个复位置位、
// GRF 关三个使能，把状态改回"没放开过"。调用方映射了哪几个窗就写哪几笔；CRU 主块没映射时 APB 脉冲不做、写一行 W；
// PMU1CRU 没映射时三个复位留在原状，写一行 W。第一个口的 PHY0 复位置位后不再输出像素时钟，同步将 Port0VpStandby 置返回 1。
static VOID
RkgDispHdptxDisable (_In_opt_ PRKG_DISP Disp, PRKG_DISP_PHY_CTX C)
{
  RKG_DISP_PHY_WRITE Plan[RKG_DISP_PHY_DISABLE_WRITES];
  ULONG              N;
  ULONG              Skipped;

  N = RkgDispHdptxDisablePlan(C->Hw, Plan, RKG_DISP_PHY_COUNT(Plan));
  if (N == 0) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u: disable plan unavailable (port table entry incomplete), phy left as it is",
           C->Port);
    return;
  }
  Skipped = RkgDispHdptxApply(C, Plan, N);
  if (C->TopCru == NULL) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u: disable without the cru page mapped (0x%08llx), apb reset pulse not done "
           "(softrst +0x%03x bit 0x%x)", C->Port, (ULONGLONG)RKG_DISP_CRU_PHYS, C->Hw->ResetApbOff, C->Hw->ResetApbBit);
  }
  if (C->Cru == NULL) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u: disable without pmu1cru mapped, resets left as they are (%u of %u write(s) "
           "skipped; phy %p grf %p)", C->Port, Skipped, N, (PVOID)C->Phy, (PVOID)C->Grf);
    return;
  }
  mResetsReleased[C->Port] = FALSE;
  if (C->Port == RKG_DISP_PORT0 && Disp != NULL) {
    (VOID)InterlockedExchange(&Disp->Port0VpStandby, 1);
  }
  // 复位重新置位 = PHY 回到没配置的样子：本口的码率记录一起清掉，下一次 lane 相必须先重走锁相环相。
  RkgDispHdptxSetBitRate(C->Port, 0u);
  GpuLog('I', RKG_DISP_LOG_PHY " port %u: disabled (apb reset pulse cru +0x%03x bit 0x%x %u us; lntop lanes off; "
         "lane/sb idle values written; resets re-asserted, softrst +0x%03x bits 0x%x and +0x%03x bit 0x%x; grf "
         "pll/bias/bgr off; %u of %u plan item(s) skipped for an unmapped window)", C->Port, C->Hw->ResetApbOff,
         C->Hw->ResetApbBit, RKG_DISP_PHY_APB_RESET_US, C->Hw->ResetModeOff, C->Hw->ResetCmnBit | C->Hw->ResetLaneBit,
         C->Hw->ResetInitOff, C->Hw->ResetInitBit, Skipped, N);
}

// 关断用的映射：四个窗分开映射，映射上几个算几个（关断计划按窗跳过）。四个都没映射上返回 FALSE。
static BOOLEAN
RkgDispHdptxMapForDisable (PRKG_DISP_PHY_CTX C)
{
  PHYSICAL_ADDRESS Pa;

  Pa.QuadPart = (LONGLONG)C->Hw->PhyPa;
  C->Phy = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_PHY_WIN_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  Pa.QuadPart = (LONGLONG)C->Hw->HdptxGrfPa;
  C->Grf = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_GRF_WIN_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  (VOID)RkgDispHdptxMapCru(C);
  return (C->Phy != NULL || C->Grf != NULL || C->Cru != NULL || C->TopCru != NULL);
}

// 第一个口在 FirstPortModeset = 0 时被拒的入口（RKG_DISP_PHY_ENTRY_*）：每个入口只写第一行，之后只计数。
#define RKG_DISP_PHY_ENTRY_CMN        0u
#define RKG_DISP_PHY_ENTRY_LANE       1u
#define RKG_DISP_PHY_ENTRY_POWER_OFF  2u
#define RKG_DISP_PHY_ENTRY_COUNT      3u
static volatile LONG mPort0Refused[RKG_DISP_PHY_ENTRY_COUNT];

static VOID
RkgDispHdptxPort0Refuse (PRKG_DISP Disp, ULONG Entry, PCSTR What)
{
  LONG Count = InterlockedIncrement(&mPort0Refused[Entry]);

  if (Count == 1) {
    GpuLog('W', RKG_DISP_LOG_PHY " %s: port 0 refused (FirstPortModeset %lu, phy0 stays with the firmware); later "
           "refusals of this entry are only counted", What, Disp->FirstPortModeset);
  }
}

// 共同的入口检查：端口号、端口表项、计划缓冲。返回 FALSE 时已经写过日志（Disp 为空时不打日志）。
static BOOLEAN
RkgDispHdptxBegin (PRKG_DISP Disp, ULONG Port, PRKG_DISP_PHY_CTX C, PRKG_DISP_PHY_WRITE *Plan, ULONG Entry, PCSTR What)
{
  *Plan = NULL;
  if (Disp == NULL) {
    return FALSE;                                  // 显示开关不设：一条日志都不打，缺省路径与改动前相同
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_LOG_PHY " %s: port %u is not a display port", What, Port);
    return FALSE;
  }
  C->Port = Port;
  C->Hw = &RkgDispPortHw[Port];
  if (Port == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0) {
    // 换模式的开关为 0：第一个口的 PHY0 一位都不写，锁相环与 lane 都留给固件。端口表两项都完整了，
    // 所以这道检查必须在端口表检查之前（开关为 0 是最常见的拒绝原因，日志要写得出来是哪一项、取值是多少）。
    RkgDispHdptxPort0Refuse(Disp, Entry, What);
    return FALSE;
  }
  if (!RkgDispHdptxPortUsable(C->Hw)) {
    GpuLog('W', RKG_DISP_LOG_PHY " %s: port %u refused (no phy/grf/reset entries in the port table)", What, Port);
    return FALSE;
  }
  *Plan = (PRKG_DISP_PHY_WRITE)ExAllocatePool2(POOL_FLAG_NON_PAGED,
                                               sizeof(RKG_DISP_PHY_WRITE) * RKG_DISP_PHY_PLAN_MAX,
                                               RKG_DISP_POOL_TAG);
  if (*Plan == NULL) {
    GpuLog('W', RKG_DISP_LOG_PHY " %s: cannot allocate the write plan (%u entries)", What, RKG_DISP_PHY_PLAN_MAX);
    return FALSE;
  }
  return TRUE;
}

// 步骤 2/8～5/8：锁相环（CMN）相。成功时 PHY_CLK_RDY 已就绪。BitRateKhz 由调用方按当前模式的线路位深给
//（8 位 = 像素时钟 × 10，10 位 = × 12.5）；Bpc 只进 0x218 的 [3:1]。
// Fail 非空时记下失败在哪一步（重走初始化用）；写入与日志与 Fail 无关。
static BOOLEAN
RkgDispHdptxCmnRun (PRKG_DISP Disp, ULONG Port, uint32_t BitRateKhz, uint32_t Bpc, PRKG_DISP_PHY_FAIL Fail)
{
  RKG_DISP_PHY_CTX    C;
  PRKG_DISP_PHY_WRITE Plan = NULL;
  RKG_DISP_PHY_ROPLL  Cfg;
  ULONG               N;
  uint32_t            Step5At = 0;
  ULONG               Polls = 0;
  ULONG               Last = 0;
  BOOLEAN             Ok = FALSE;
  BOOLEAN             Held = FALSE;

  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdptxBegin(Disp, Port, &C, &Plan, RKG_DISP_PHY_ENTRY_CMN, "cmn init")) {
    RkgDispHdptxFailSet(Fail, "cmn init entry check (port refused or no plan buffer)", 0, 0, 0);
    return FALSE;
  }
  // 本相还没锁上：先把码率记录清掉，成功时再写。失败时留下的就是"没有记录"，lane 相因此不会按上一次的档位写。
  RkgDispHdptxSetBitRate(Port, 0u);
  // 先算参数：按码率取档（dispout_pll.c 的表与算式），算不出来就一笔都不写
  if (!RkgDispHdptxRopllFromBitRate(BitRateKhz, &Cfg)) {
    GpuLog('W', RKG_DISP_LOG_PHY " cmn init: no ropll parameters for tmds %u khz (table and calc cover up to %u khz)",
           BitRateKhz, RKG_DISP_PHY_TMDS_MAX_KHZ);
    RkgDispHdptxFailSet(Fail, "cmn init ropll parameters (nothing written)", 0, 0, 0);
    goto Done;
  }
  N = RkgDispHdptxPhyCmnPlan(C.Hw, &Cfg, Bpc, Plan, RKG_DISP_PHY_PLAN_MAX, &Step5At);
  if (N == 0 || Step5At == 0 || Step5At >= N) {
    GpuLog('W', RKG_DISP_LOG_PHY " cmn init: write plan does not fit (%u entries, bpc %u)", RKG_DISP_PHY_PLAN_MAX, Bpc);
    RkgDispHdptxFailSet(Fail, "cmn init write plan (nothing written)", 0, 0, 0);
    goto Done;
  }

  GpuLog('I', RKG_DISP_LOG_PHY " port %u cmn init start (tmds %u khz, bpc %u, %u write(s); edk2 "
         "HdptxRopllCmnConfig, steps 1-5/8)", Port, Cfg.BitRateKhz, Bpc, N);
  // 步骤 1/8：映射（风险步骤，先落盘）
  GpuLog('I', RKG_DISP_LOG_PHY " port %u step 1/8: map phy %08llx %u + hdptx grf %08llx %u + pmu1cru %08llx %u + "
         "cru %08llx %u", Port, C.Hw->PhyPa, RKG_DISP_PHY_WIN_LEN, C.Hw->HdptxGrfPa, RKG_DISP_GRF_WIN_LEN,
         RKG_DISP_PMU1CRU_PHYS, RKG_DISP_PMU1CRU_LEN, RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN);
  GpuLogPersist();
  if (!RkgDispHdptxMap(&C)) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u cmn init FAILED (mmap: phy %p grf %p pmu1cru %p cru %p), driver continues",
           Port, (PVOID)C.Phy, (PVOID)C.Grf, (PVOID)C.Cru, (PVOID)C.TopCru);
    RkgDispHdptxFailSet(Fail, "cmn init step 1/8 map (nothing written)", 0, 0, 0);
    goto Done;
  }
  // 第 2 步起置 PHY 复位、重配锁相环，本口链路时钟随之停：与本口 DDC 事务串行到本相结束。
  RkgDispDdcLinkHold(Disp, Port);
  Held = TRUE;
  // 步骤 2/8～4/8 与 5/8 的写：计划里按 EDK2 的顺序排好，这里只按步骤边界落盘
  GpuLog('I', RKG_DISP_LOG_PHY " port %u step 2/8: apb reset pulse (cru softrst +0x%03x bit 0x%x, %u us) + assert phy "
         "resets (softrst +0x%03x bit 0x%x, +0x%03x bits 0x%x) + grf pll/bias/bgr off", Port, C.Hw->ResetApbOff,
         C.Hw->ResetApbBit, RKG_DISP_PHY_APB_RESET_US, C.Hw->ResetInitOff, C.Hw->ResetInitBit, C.Hw->ResetModeOff,
         C.Hw->ResetCmnBit | C.Hw->ResetLaneBit);
  GpuLog('I', RKG_DISP_LOG_PHY " port %u step 3/8: grf lc_ref_clk_sel 0 + cmn fixed block 0x20-0x140", Port);
  GpuLog('I', RKG_DISP_LOG_PHY " port %u step 4/8: ropll entry (mdiv %u pdiv %u refdiv %u sdiv %u sdm_en %u) "
         "+ cmn read-modify-write + tail", Port, Cfg.Mdiv, Cfg.Pdiv, Cfg.Refdiv, Cfg.Sdiv, Cfg.SdmEn);
  GpuLogPersist();
  // 步骤 2～4 的写按计划顺序一次做完；步骤 5 的四笔之间各夹 10 µs 延时，分四次做。
  (VOID)RkgDispHdptxApply(&C, Plan, Step5At);
  GpuLog('I', RKG_DISP_LOG_PHY " port %u step 5/8: bias/bgr on, release init reset, pll_en, release cmn reset, "
         "poll phy_clk_rdy", Port);
  GpuLogPersist();
  (VOID)RkgDispHdptxApply(&C, &Plan[Step5At], 1);      // BIAS/BGR 开
  KeStallExecutionProcessor(RKG_DISP_PHY_SETTLE_US);
  (VOID)RkgDispHdptxApply(&C, &Plan[Step5At + 1], 1);  // 放 init 复位
  mResetsReleased[Port] = TRUE;
  KeStallExecutionProcessor(RKG_DISP_PHY_SETTLE_US);
  (VOID)RkgDispHdptxApply(&C, &Plan[Step5At + 2], 1);  // PLL_EN
  KeStallExecutionProcessor(RKG_DISP_PHY_SETTLE_US);
  (VOID)RkgDispHdptxApply(&C, &Plan[Step5At + 3], 1);  // 放 cmn 复位
  if (!RkgDispHdptxPoll(&C, RKG_DISP_PHY_GRF_O_PHY_CLK_RDY, RKG_DISP_PHY_GRF_O_PHY_CLK_RDY,
                        RKG_DISP_PHY_PLL_POLL_TRIES, RKG_DISP_PHY_PLL_POLL_US, &Polls, &Last)) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u: phy_clk_rdy poll timeout (%u x %u us, grf status 0x%08x)", Port,
           RKG_DISP_PHY_PLL_POLL_TRIES, RKG_DISP_PHY_PLL_POLL_US, Last);
    RkgDispHdptxFailSet(Fail, "cmn init step 5/8 phy_clk_rdy poll", 1, Last, RKG_DISP_PHY_GRF_O_PHY_CLK_RDY);
    RkgDispHdptxDisable(Disp, &C);
    GpuLogPersist();
    goto Done;
  }
  GpuLog('I', RKG_DISP_LOG_PHY " port %u: pll locked (grf status 0x%08x phy_clk_rdy 1 pll_lock_done %u, %u poll(s) x "
         "%u us)", Port, Last, (Last & RKG_DISP_PHY_GRF_O_PLL_LOCK_DONE) ? 1u : 0u, Polls, RKG_DISP_PHY_PLL_POLL_US);
  // 这一相照 EDK2 只等 PHY_CLK_RDY，判据不变。PLL_LOCK_DONE 此时为 0 只写一行：开发板实测，能出图的各档到这里
  // 都已是 1（grf status 0x0c）；锁相环没锁上时是 0x04，随后 lane 相等 PLL_LOCK_DONE 超时、按失败收口。
  if ((Last & RKG_DISP_PHY_GRF_O_PLL_LOCK_DONE) == 0u) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u: pll_lock_done is still 0 after phy_clk_rdy (grf status 0x%08x, tmds %u "
           "khz, mdiv %u sdiv %u sdm_en %u); the lane step waits for it", Port, Last, Cfg.BitRateKhz, Cfg.Mdiv, Cfg.Sdiv,
           Cfg.SdmEn);
  }
  // 锁相环已按这个码率锁上：记下它，lane 相据此选 1/10 还是 1/40 档（本相失败时上面已清成 0）。
  RkgDispHdptxSetBitRate(Port, Cfg.BitRateKhz);
  Ok = TRUE;

Done:
  if (Held) {
    RkgDispDdcLinkRelease(Disp, Port);
  }
  RkgDispHdptxUnmap(&C);
  if (Plan != NULL) {
    ExFreePoolWithTag(Plan, RKG_DISP_POOL_TAG);
  }
  return Ok;
}

BOOLEAN
RkgDispHdptxPhyCmnInit (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t BitRateKhz, _In_ uint32_t Bpc)
{
  return RkgDispHdptxCmnRun(Disp, Port, BitRateKhz, Bpc, NULL);
}

// 步骤 6/8～8/8：lane 相。前提：CMN 相已成功。Fail 的口径同 CmnRun。
static BOOLEAN
RkgDispHdptxLaneRun (PRKG_DISP Disp, ULONG Port, PRKG_DISP_PHY_FAIL Fail)
{
  RKG_DISP_PHY_CTX    C;
  PRKG_DISP_PHY_WRITE Plan = NULL;
  uint32_t            BitRate = 0u;
  ULONG               N;
  ULONG               Polls = 0;
  ULONG               Last = 0;
  BOOLEAN             Ok = FALSE;
  BOOLEAN             Held = FALSE;

  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdptxBegin(Disp, Port, &C, &Plan, RKG_DISP_PHY_ENTRY_LANE, "lane init")) {
    RkgDispHdptxFailSet(Fail, "lane init entry check (port refused or no plan buffer)", 0, 0, 0);
    return FALSE;
  }
  // 码率取自本口锁相环相的成功记录：lane 相自己不收像素时钟（调用方是两步分开的点亮序列），
  // 没有记录就说明锁相环相没成功或复位已重新置位，此时写 lane 只会把没锁住的 PHY 放开复位。
  BitRate = mBitRateKhz[Port];
  if (BitRate == 0u) {
    GpuLog('W', RKG_DISP_LOG_PHY " lane init: port %u has no recorded tmds bit rate (the pll phase did not succeed "
           "or the phy resets were re-asserted): lanes not written", Port);
    RkgDispHdptxFailSet(Fail, "lane init missing tmds bit rate record (lanes not written)", 0, 0, 0);
    goto Done;
  }
  N = RkgDispHdptxPhyLanePlan(C.Hw, BitRate, Plan, RKG_DISP_PHY_PLAN_MAX);
  if (N == 0) {
    GpuLog('W', RKG_DISP_LOG_PHY " lane init: port %u write plan unavailable for tmds %u khz (the plan buffer holds "
           "%u entries): lanes not written", Port, BitRate, RKG_DISP_PHY_PLAN_MAX);
    RkgDispHdptxFailSet(Fail, "lane init write plan (lanes not written)", 0, 0, 0);
    goto Done;
  }
  // 步骤 6/8：lane 相自带映射（控制器配置插在 CMN 与本相之间，两相各自映射 / 解映射）
  GpuLog('I', RKG_DISP_LOG_PHY " port %u step 6/8: map (lane phase) + sb block + lntop tmds %u khz on the %s clock "
         "ratio + 4 lanes two-phase config (%u write(s))", Port, BitRate,
         RkgDispHdptxPhyLaneIs1_40(BitRate) ? "1/40" : "1/10", N);
  GpuLogPersist();
  if (!RkgDispHdptxMap(&C)) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u lane init FAILED (mmap: phy %p grf %p pmu1cru %p cru %p), driver continues",
           Port, (PVOID)C.Phy, (PVOID)C.Grf, (PVOID)C.Cru, (PVOID)C.TopCru);
    RkgDispHdptxFailSet(Fail, "lane init step 6/8 map (lanes not written)", 0, 0, 0);
    goto Done;
  }
  // 写 lane 与放 lane 复位，失败时按关断计划收口：与本口 DDC 事务串行到本相结束。
  RkgDispDdcLinkHold(Disp, Port);
  Held = TRUE;
  // 步骤 6 的 SB/LNTOP/lane 写 + 步骤 7 的放 lane 复位、BIAS/BGR 再写、LNTOP lane 全使能（计划最后一项）
  GpuLog('I', RKG_DISP_LOG_PHY " port %u step 7/8: release lane reset, bias/bgr again, lntop lane enable 0x0f",
         Port);
  GpuLogPersist();
  (VOID)RkgDispHdptxApply(&C, Plan, N);
  // 步骤 8/8：轮询 PHY_RDY | PLL_LOCK_DONE
  GpuLog('I', RKG_DISP_LOG_PHY " port %u step 8/8: poll phy_rdy | pll_lock_done", Port);
  GpuLogPersist();
  if (!RkgDispHdptxPoll(&C, RKG_DISP_PHY_GRF_O_PHY_RDY | RKG_DISP_PHY_GRF_O_PLL_LOCK_DONE,
                        RKG_DISP_PHY_GRF_O_PHY_RDY | RKG_DISP_PHY_GRF_O_PLL_LOCK_DONE,
                        RKG_DISP_PHY_LANE_POLL_TRIES, RKG_DISP_PHY_LANE_POLL_US, &Polls, &Last)) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u: phy_rdy | pll_lock_done poll timeout (%u x %u us, grf status 0x%08x)",
           Port, RKG_DISP_PHY_LANE_POLL_TRIES, RKG_DISP_PHY_LANE_POLL_US, Last);
    RkgDispHdptxFailSet(Fail, "lane init step 8/8 phy_rdy | pll_lock_done poll", 1, Last,
                        RKG_DISP_PHY_GRF_O_PHY_RDY | RKG_DISP_PHY_GRF_O_PLL_LOCK_DONE);
    RkgDispHdptxDisable(Disp, &C);
    GpuLogPersist();
    goto Done;
  }
  GpuLog('I', RKG_DISP_LOG_PHY " port %u: lane locked (grf status 0x%08x phy_rdy 1 pll_lock_done 1, %u poll(s) x "
         "%u us); init done", Port, Last, Polls, RKG_DISP_PHY_LANE_POLL_US);
  GpuLogPersist();
  Ok = TRUE;

Done:
  if (Held) {
    RkgDispDdcLinkRelease(Disp, Port);
  }
  RkgDispHdptxUnmap(&C);
  if (Plan != NULL) {
    ExFreePoolWithTag(Plan, RKG_DISP_POOL_TAG);
  }
  return Ok;
}

BOOLEAN
RkgDispHdptxPhyLaneInit (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  return RkgDispHdptxLaneRun(Disp, Port, NULL);
}

// 写回用的重走初始化，两相连跑，顺序同点亮序列的 CmnInit → 控制器配置 → LaneInit（写回时控制器的字段已由快照写回，
// 中间不插控制器配置）。三个复位先置位、锁相环按 PixelClockKhz 重配、等 PHY_CLK_RDY、再配 lane、放 lane 复位、
// 等 PHY_RDY | PLL_LOCK_DONE：写回因此能放开换模式第 1 步置位的 lane 复位，锁相环也走完整的上锁顺序。
// 失败时两相自己已写 W 行并把三个复位重新置位，这里再写一行 E：哪一步、GRF STATUS 读到的值与期望值。
// PASSIVE；调用方持 Disp->Lock，或在停止路径上（两条线程已停）。
BOOLEAN
RkgDispHdptxPhyRelock (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t PixelClockKhz, _In_ PCSTR Where)
{
  RKG_DISP_PHY_FAIL Fail;

  if (Disp == NULL) {
    return FALSE;
  }
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (Where == NULL) {
    Where = "unknown";
  }
  GpuLog('I', RKG_DISP_LOG_PHY " port %u relock (%s): re-running the phy init at %u khz (pll, then lanes)", Port, Where,
         PixelClockKhz);
  GpuLogPersist();
  // 快照写回永远按固件的 8 位时序（第一个口回到固件管）：码率 = 快照像素时钟 × 10，位深 8。
  if (!RkgDispHdptxCmnRun(Disp, Port, PixelClockKhz * RKG_DISP_PHY_TMDS_MULT, 8u, &Fail) ||
      !RkgDispHdptxLaneRun(Disp, Port, &Fail)) {
    if (Fail.Polled != 0) {
      GpuLog('E', RKG_DISP_LOG_PHY " port %u relock (%s) FAILED at %s: grf status 0x%08x, expected bits 0x%x set "
             "(got 0x%x); phy resets re-asserted", Port, Where,
             Fail.Step, Fail.Status, Fail.Want, Fail.Status & Fail.Want);
    } else {
      GpuLog('E', RKG_DISP_LOG_PHY " port %u relock (%s) FAILED at %s at %u khz (no grf status read)", Port, Where,
             (Fail.Step != NULL) ? Fail.Step : "unknown step", PixelClockKhz);
    }
    GpuLogPersist();
    return FALSE;
  }
  GpuLog('I', RKG_DISP_LOG_PHY " port %u relock (%s) done: pll locked and lanes ready at %u khz", Port, Where,
         PixelClockKhz);
  return TRUE;
}

// 后续步骤失败时的收口：按关断计划关 lane、置复位、关 GRF 三个使能。本次启动没放开过复位时是空操作。
VOID
RkgDispHdptxPhyAbort (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_PHY_CTX C;

  RtlZeroMemory(&C, sizeof(C));
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  C.Port = Port;
  C.Hw = &RkgDispPortHw[Port];
  if (!RkgDispHdptxPortUsable(C.Hw) || !mResetsReleased[Port]) {
    return;                                        // 没放开过复位：什么都没做，不必映射
  }
  if (!RkgDispHdptxMapForDisable(&C)) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u abort: phy, grf, pmu1cru and cru mmap all failed, phy left released", Port);
    return;
  }
  RkgDispDdcLinkHold(Disp, Port);                 // 与本口 DDC 事务串行，并让 I2CM 下一次事务先重新初始化
  RkgDispHdptxDisable(Disp, &C);
  RkgDispDdcLinkRelease(Disp, Port);
  RkgDispHdptxUnmap(&C);
}

// 停止设备时清理。幂等：第二次调用是空操作。
VOID
RkgDispHdptxStopCleanup (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_PHY_CTX C;

  RtlZeroMemory(&C, sizeof(C));
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  C.Port = Port;
  C.Hw = &RkgDispPortHw[Port];
  if (!RkgDispHdptxPortUsable(C.Hw) || !mResetsReleased[Port]) {
    return;
  }
  if (!RkgDispHdptxMapForDisable(&C)) {
    GpuLog('W', RKG_DISP_LOG_PHY " port %u stop cleanup: phy, grf, pmu1cru and cru mmap all failed, phy left released",
           Port);
    return;
  }
  GpuLog('I', RKG_DISP_LOG_PHY " port %u stop cleanup: back to entry state", Port);
  RkgDispDdcLinkHold(Disp, Port);                 // 与本口 DDC 事务串行，并让 I2CM 下一次事务先重新初始化
  RkgDispHdptxDisable(Disp, &C);
  RkgDispDdcLinkRelease(Disp, Port);
  GpuLogPersist();
  RkgDispHdptxUnmap(&C);
}

BOOLEAN
RkgDispHdptxResetsReleased (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  return mResetsReleased[Port];
}

// 只读一次本口 HDPTX GRF 的 CON0。映射本口 HdptxGrfPa 一页、读一个字、立即解映射：快照时判 PHY0 的
// I_PLL_EN 用，不写任何寄存器，不改快照项表。表项没有这一页或映射失败时返回 FALSE，*Val 不动。
// PASSIVE（MmMapIoSpaceEx 要睡眠）；调用方是取快照（持 GPU 的 CtlLock）。
BOOLEAN
RkgDispHdptxGrfCon0 (_In_ ULONG Port, _Out_ PULONG Val)
{
  PHYSICAL_ADDRESS        Pa;
  volatile ULONG         *Grf;
  const RKG_DISP_PORT_HW *Hw;

  if ((Port >= RKG_DISP_PORT_COUNT) || (Val == NULL)) {
    return FALSE;
  }
  Hw = &RkgDispPortHw[Port];
  if (Hw->HdptxGrfPa == 0u) {
    return FALSE;
  }
  Pa.QuadPart = (LONGLONG)Hw->HdptxGrfPa;
  Grf = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_GRF_WIN_LEN, PAGE_READONLY | PAGE_NOCACHE);
  if (Grf == NULL) {
    return FALSE;
  }
  *Val = READ_REGISTER_ULONG(&Grf[RKG_DISP_PHY_GRF_CON0 / sizeof(ULONG)]);
  MmUnmapIoSpace((PVOID)Grf, RKG_DISP_GRF_WIN_LEN);
  return TRUE;
}

// 显示器关闭时停本口输出：写关断计划（与失败收口同一份）。不看 mResetsReleased：第一个口没换过模式时复位是固件
// 放开的，驱动没放开过也要关。恢复由调用方按当前模式重走锁相环与 lane（或按快照写回时重走），本函数只管停。
BOOLEAN
RkgDispHdptxPhyPowerOff (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_PHY_CTX C;

  RtlZeroMemory(&C, sizeof(C));
  if (Disp == NULL) {
    return FALSE;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_LOG_PHY " power off: port %lu is not a display port", Port);
    return FALSE;
  }
  C.Port = Port;
  C.Hw = &RkgDispPortHw[Port];
  if (Port == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0) {
    RkgDispHdptxPort0Refuse(Disp, RKG_DISP_PHY_ENTRY_POWER_OFF, "power off");
    return FALSE;
  }
  if (!RkgDispHdptxPortUsable(C.Hw)) {
    GpuLog('W', RKG_DISP_LOG_PHY " power off: port %lu refused (no phy/grf/reset entries in the port table)", Port);
    return FALSE;
  }
  if (!RkgDispHdptxMapForDisable(&C)) {
    GpuLog('W', RKG_DISP_LOG_PHY " power off: port %lu phy 0x%08llx, grf 0x%08llx, pmu1cru 0x%08llx and cru 0x%08llx "
           "mmap all failed, phy left as it is", Port, C.Hw->PhyPa, C.Hw->HdptxGrfPa, (ULONGLONG)RKG_DISP_PMU1CRU_PHYS,
           (ULONGLONG)RKG_DISP_CRU_PHYS);
    return FALSE;
  }
  RkgDispDdcLinkHold(Disp, Port);                 // 与本口 DDC 事务串行，并让 I2CM 下一次事务先重新初始化
  RkgDispHdptxDisable(Disp, &C);
  RkgDispDdcLinkRelease(Disp, Port);
  GpuLogPersist();
  RkgDispHdptxUnmap(&C);
  return TRUE;
}
