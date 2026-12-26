// dispout_resume.c：休眠恢复后的显示重新接管（适配器 D0 入口）。
// 文档：DSP-BOOT-RESM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统从休眠恢复时用 SetPowerState(D0) 启动适配器，不走 StartDevice。固件在这之前已经显示过自己的画面：
// 第一个口通常被改回固件帧缓冲与固件时序，第二个口通常关着 [网页: learn/seamless-state-transitions-in-wddm-1-2-and-later]。
// 本文件在 GPU 部分之后判定这三类（未变、固件改写了第一个口、第二个口丢失），按判定重新接管；接管时窗口一层按软件状态
// 重放（桌面窗口整张表、叠加池、光标图层、Gamma 与 3D 表），不只写扫描地址。
//
// 并发与锁（显示器电源的规则）：
//   * 不拿 GPU 的 CtlLock。调用方 device.c 在放掉 CtlLock 之后才调本入口。
//   * 持 Disp->Lock 做硬件。它与 Commit、热插拔线程、10 秒重写回共用同一批共享寄存器，锁序与 RkgDispChildPower 相同。
//   * 拿 Disp->Lock 之前先在锁外调 RkgDispPort0RetryStop 收掉可能仍在跑的 10 秒重写回线程，避免与恢复路径竞争；
//     RkgDispPortPowerOn 走内部纯尝试函数，不再在锁内重入收线程，也绝不写回固件快照或排 10 秒重写回。
//   * 第一个口经 RkgDispPortPowerOn 的端口 0 恢复表点亮（失败回落 1080p60 或关输出），不在这里另写寄存器序列。
//   * 垂直同步中断与热插拔检测在放锁之后重设：RkgDispIrqRearm 自己持锁，RkgDispHpdStart 会建线程。
#include "wddmif.h"      // RkgDxgkSynchronize（停 IOMMU 之前与显示 ISR 互斥）
#include "host_tdr.h"    // RkgHostTdrActive：整卡复位进行中（复位的判定输入与拒绝详情）
#include "rk_iommu_v2.h"      // RKG_VID_MMU_RUN / RKG_VID_MMU_BROKEN（两个 IOMMU 共用的执行器结果）
#include "dispout.h"
#include "dispout_hdptx.h"
#include "vopmmu.h"      // vop_mmu 分页的恢复：逐组分类、补恒等窗口或先关桌面窗口（RkgVopMmuRestorePlan / RestoreRun）

// PHY 的 CMN_REG(0008)（寄存器号 × 4 = 0x020）：bit4 为 LCPLL 模式使能位，置位时不在输出 TMDS 像素时钟。
#define RKG_DISP_RESUME_PHY_MODE_OFF 0x020u

// 读 VP 块偏移处的寄存器的硬件值（经访问层；偏移越界时返回 0）。恢复判定比的是生效值，不读软件缓存。
static ULONG
RkgDispResumeVpRead (PRKG_DISP Disp, ULONG Off)
{
  return (ULONG)RkgDispVop2ReadReg(Disp, Off);
}

// 读回的 VP2 时序是否等于软件状态。换过模式（Port0AppliedValid = 1）时按 Port0Applied 算四个时序寄存器的期望值；
// 没换过时软件状态就是开机接管的固件时序（Disp->Post.Timing）。算不出来（模式不可编程）时不据此判"不同"，只靠扫描地址。
static uint32_t
RkgDispResumeTimingSame (PRKG_DISP Disp)
{
  RKG_DISP_BASE_WRITE W[8];
  RKG_DISP_EDID_MODE  Mode;
  uint32_t            N;
  uint32_t            I;

  if (Disp->Port0.Port0AppliedValid == 0) {
    if (Disp->Post.Timing.Valid == 0) {
      return 1u;
    }
    return (RkgDispResumeVpRead(Disp, RKG_DISP_VOP2_VP_HTOTAL_HS_END(RkgDispPortHw[RKG_DISP_PORT0].Vp)) ==
              Disp->Post.Timing.HTotalHsEnd &&
            RkgDispResumeVpRead(Disp, RKG_DISP_VOP2_VP_HACT_ST_END(RkgDispPortHw[RKG_DISP_PORT0].Vp)) ==
              Disp->Post.Timing.HactStEnd &&
            RkgDispResumeVpRead(Disp, RKG_DISP_VOP2_VP_VTOTAL_VS_END(RkgDispPortHw[RKG_DISP_PORT0].Vp)) ==
              Disp->Post.Timing.VTotalVsEnd &&
            RkgDispResumeVpRead(Disp, RKG_DISP_VOP2_VP_VACT_ST_END(RkgDispPortHw[RKG_DISP_PORT0].Vp)) ==
              Disp->Post.Timing.VactStEnd) ? 1u : 0u;
  }
  Mode = Disp->Port0.Port0Applied;
  N = RkgDispCalcVpTiming(RKG_DISP_PORT0, &Mode, 0u, W, 8u, NULL, NULL);
  if (N < 4u) {
    return 1u;
  }
  for (I = 0; I < 4u; I++) {
    if (RkgDispResumeVpRead(Disp, W[I].Off) != W[I].Val) {
      return 0u;
    }
  }
  return 1u;
}

// 驱动当前的主表面地址：为本口提供画面的那个源最近一次翻页记下的主表面（RKG_DISP.Flip.MainBuf，与 RkgDispDeskRewrite 写的是
// 同一块）。取不到（还没有翻页记过）时返回 0。
static ULONG64
RkgDispResumeMainPa (PRKG_DISP Disp, ULONG Port, ULONG *Feed)
{
  *Feed = Disp->Tgt[Port].Feed;
  return (*Feed < RKG_DISP_SRC_COUNT) ? RkgDispMainBufPa(Disp, *Feed) : 0u;
}

// 判定第一个口 VP2 当前是否处于不出帧状态（待机或 PHY0 未输出 TMDS 像素时钟）。
// 当 VP2 的 DSP_CTRL 未置待机位而 PHY0 未输出像素时钟时，仅检查 bit31 会误将 Port0VpStandby 清 0。
// 因此，在 DSP_CTRL 未置待机位时读取 HDPTX0_GRF CON0（I_PLL_EN）及 PHY0 的 0x020 与 12 项锁相环寄存器，经
// RkgDispCalcPort0PhyLive 与启动接管按同一口径核实像素时钟。
// 调用条件：PASSIVE_LEVEL（只读映射寄存器页可能睡眠），调用方持 Disp->Lock。
// 返回值：1 表示 VP2 待机或无像素时钟，0 表示正在输出像素时钟。
static uint32_t
RkgDispResumePort0Standby (PRKG_DISP Disp)
{
  ULONG    Ctrl = RkgDispResumeVpRead(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[RKG_DISP_PORT0].Vp));
  ULONG    GrfCon0 = 0;
  uint32_t PhyLive = RKG_DISP_P0LIVE_NO;

  if ((Ctrl & RKG_DISP_VOP2_VP_STANDBY) == 0u &&
      RkgDispHdptxGrfCon0(RKG_DISP_PORT0, &GrfCon0) &&
      (GrfCon0 & RKG_DISP_PHY_GRF_I_PLL_EN) != 0u &&
      RkgDispPortHw[RKG_DISP_PORT0].PhyPa != 0u) {
    PHYSICAL_ADDRESS Pa;
    volatile ULONG  *Phy;

    Pa.QuadPart = (LONGLONG)RkgDispPortHw[RKG_DISP_PORT0].PhyPa;
    Phy = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_GRF_WIN_LEN, PAGE_READONLY | PAGE_NOCACHE);
    if (Phy != NULL) {
      RKG_DISP_SNAP_ITEM Item;
      uint32_t           Got[RKG_DISP_SNAP_PHY_COUNT];
      uint32_t           GotMask = 0u;
      uint32_t           Mode8 = READ_REGISTER_ULONG(&Phy[RKG_DISP_RESUME_PHY_MODE_OFF / sizeof(ULONG)]);
      uint32_t           I;

      RtlZeroMemory(Got, sizeof(Got));
      for (I = 0u; I < RKG_DISP_SNAP_PHY_COUNT; I++) {
        if (RkgDispCalcSnapItem(I, &Item) != 0u && Item.Block == RKG_DISP_SNAP_BLK_PHY &&
            Item.Slot < RKG_DISP_SNAP_PHY_COUNT && Item.Off + sizeof(ULONG) <= RKG_DISP_GRF_WIN_LEN) {
          Got[Item.Slot] = READ_REGISTER_ULONG(&Phy[Item.Off / sizeof(ULONG)]) & Item.Mask;
          GotMask |= (1u << Item.Slot);
        }
      }
      MmUnmapIoSpace((PVOID)Phy, RKG_DISP_GRF_WIN_LEN);
      PhyLive = RkgDispCalcPort0PhyLive(1u, GrfCon0, Mode8, Got[RKG_DISP_PHY_RB_PCG],
                                        RkgDispHdptxRopllRateFromRegs(Got, GotMask), NULL);
    }
  }
  return RkgDispCalcResumePort0Standby(Ctrl, PhyLive);
}

// 第二个口现在有没有使能：看 VP1 的 DSP_CTRL。
static uint32_t
RkgDispResumePort1Enabled (PRKG_DISP Disp)
{
  ULONG Vp = RkgDispPortHw[RKG_DISP_PORT1].Vp;
  ULONG Ctrl = RkgDispResumeVpRead(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));

  return ((Ctrl & RKG_DISP_VOP2_VP_STANDBY) == 0) ? 1u : 0u;
}

// 两个口"应当出图"的判定输入：接管入口与模拟入口共用，改判据只改这一处。
// 第一个口还要开关允许、子设备没关、目标 0 有源；第二个口要在 PortMask 里、连接着、有已应用的模式。
static VOID
RkgDispResumeWanted (PRKG_DISP Disp, ULONG Feed, ULONG *Port0Wanted, ULONG *Port1Wanted)
{
  *Port0Wanted = ((Disp->FirstPortModeset != 0) && (Disp->Mon.PortPowerOff[RKG_DISP_PORT0] == 0) &&
                  (Feed < RKG_DISP_SRC_COUNT)) ? 1u : 0u;
  *Port1Wanted = (((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0) &&
                  (Disp->Tgt[RKG_DISP_PORT1].Connected != 0) &&
                  (Disp->Port1.Port1AppliedValid != 0)) ? 1u : 0u;
}

// ---- 按软件状态重放 ---------------------------------------------------------------------------------------------
// 固件在电源循环里可能复位了 VOP2 的窗口而保留 VP 时序（或反过来），读回只看得到扫描地址与时序。参考在恢复时丢掉
// 寄存器缓存，随后经一次完整提交把每个平面的整份状态重写一遍 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:943、
// :2217 regcache_drop_region；:1247-1490 vop2_plane_atomic_update]。本驱动按同一个思路：缓存已丢，桌面窗口按待写描述与
// 最近一次翻页记下的主表面重写（RkgDispDeskRewrite：与翻页同一个判定、同一个写表函数，经 RkgDispSwitchDesk 写并读回
// 确认），叠加池重做一次性写，光标图层撤回再绑，Gamma 与 3D 表按"上电"事件重装。叠加窗口的内容由下一次多平面翻页写
// 整张表（每帧都写全）。

// 一个口的桌面窗口按软件状态重写（RkgDispDeskRewrite：与翻页同一个判定，整张表、只写地址或配不上时不写）。
// 返回 TRUE = 写成或本来就在扫；*Why 是结论或原因（日志用）。调用方持 Disp->Lock。
static BOOLEAN
RkgDispResumeDeskTable (PRKG_DISP Disp, ULONG Port, ULONG64 *Pa, PCSTR *Why)
{
  return (RkgDispDeskRewrite(Disp, Port, Pa, Why) == RKG_DISP_DESK_RW_DONE) ? TRUE : FALSE;
}

// 叠加池与光标图层按软件状态重放（桌面窗口已重写之后）：本口的叠加窗口与记录按复位同一口径关掉、清掉
// （RkgDispMpoPortReset，经中断同步），本驱动启用过的叠加格再按池启用一次（一次性写，窗口仍关着，等翻页打开）；光标图层绑着时先撤回再绑，再按当前形状与位置写窗口（与整组写回之后的重绑同一条路径）。
// 调用方持 Disp->Lock。
static VOID
RkgDispResumeLayers (PRKG_DISP Disp, ULONG Port, PCSTR Tag)
{
  BOOLEAN Pool = (Disp->Plane.MpoOverlayOn[Port][0] != 0 || Disp->Plane.MpoOverlayOn[Port][1] != 0) ? TRUE : FALSE;
  BOOLEAN Cursor = (Disp->Pointer.CursorLayer[Port].Bound != 0u) ? TRUE : FALSE;
  BOOLEAN Rebound = FALSE;

  RkgDispMpoPortReset(Disp, Port, Tag);
  if (Pool) {
    RkgDispMpoPoolEnable(Disp, Port);
  }
  if (Cursor) {
    RkgDispCursorLayerUnbind(Disp, Port);
    Rebound = RkgDispCursorLayerBind(Disp, Port);
    if (Rebound) {
      RkgDispCursorPortRefresh(Disp, Port);
    }
  } else if (Port == RKG_DISP_PORT0) {
    RkgDispCursorPort0BindIfNeeded(Disp);
    if (Disp->Pointer.CursorLayer[Port].Bound != 0u) {
      RkgDispCursorPortRefresh(Disp, Port);
    }
  }
  GpuLog((!Cursor || Rebound) ? 'I' : 'W', RKG_DISP_LOG_RESUME " %s: port %lu layers replayed: overlay pool %s, cursor "
         "layer %s", Tag, Port, Pool ? ((Disp->Plane.MpoOverlayOn[Port][0] != 0) ? "enabled again" : "NOT enabled again")
                                      : "not in use",
         Cursor ? (Rebound ? "unbound and bound again" : "unbound, the bind was REJECTED (reason in the disp.vop2 line)")
                : ((Disp->Pointer.CursorLayer[Port].Bound != 0u) ? "bound on wake-up" : "not bound"));
}

// 垂直同步中断按 IrqEnable 镜像重设：固件在电源循环中可能改过 INT_EN。写不写由 RkgDispIrqRearm 按与设备启动时
// RkgDispIrqInit 相同的判定决定（有显示上下文且 VOP2 已映射），不看 GpuDisplay 与 Vop2Irq 各自的取值：
// 缺省配置下翻页确认依赖 FS_FIELD；只设 Vop2Irq 时设备启动同样开了它。按镜像而不是照初始化无条件打开，
// 系统关着 CRTC_VSYNC 时保持屏蔽。RkgDispIrqRearm 自己持 Disp->Lock，调用方不得持锁。
static VOID
RkgDispResumeIrq (PGPU_DEVICE Dev, PRKG_DISP Disp, PCSTR Tag)
{
  NTSTATUS St = RkgDispIrqRearm(Dev);

  GpuLog(NT_SUCCESS(St) ? 'I' : 'W', RKG_DISP_LOG_RESUME " %s: vsync interrupt re-set from the current state: %s "
         "(status 0x%08x, IrqEnable 0x%02x)", Tag, NT_SUCCESS(St) ? "done" : "FAILED", (ULONG)St, Disp->Irq.IrqEnable);
}

// ---- vop_mmu 分页的恢复 -----------------------------------------------------------------------------------------
// 页表在非分页内存里，随休眠映像回来；两组可能仍开着（只经过适配器 D3 时电源域不掉电），
// 也可能被固件复位。逐组分类（保持 / 打开 / 换目录），不先关再开；打开之前先把第一个口此刻读的地址安排成可读
// （已在恒等窗口里就不动，不在就补一段恒等表项，与光圈或自管区重叠就先关桌面窗口）。写在按现有分类重写桌面之前：
// 分页没开而桌面窗口还按光圈 IOVA 写的中间态不能出现。调用方持 Disp->Lock。
// 返回 TRUE = 这一次关掉了第一个口的桌面窗口（调用者要在显示判定为"未变"时补一次桌面重写，否则屏上是背景色）。
static BOOLEAN
RkgDispResumeIommu (PRKG_DISP Disp, ULONG64 Scan, PCSTR Tag)
{
  BOOLEAN           Closed = FALSE;
  RKG_VOPMMU_RESUME Res;
  RKG_VID_MMU_RUN   Run;
  uint64_t          Len = 0;
  uint32_t          W = 0u;
  uint32_t          H = 0u;
  uint32_t          P = 0u;
  PCSTR             Why = NULL;

  if (RkgVopMmuReady() == 0u) {
    return FALSE;                            // 分页没由本驱动打开（没接管或已交回）：恢复不访问 vop_mmu
  }
  if (RkgDispCalcPort0WinUnpack((uint64_t)InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0), &W, &H, &P) != 0u) {
    Len = (uint64_t)P * H;                   // 第一个口此刻扫的那块画面的长度
  } else if ((uint32_t)Disp->Post.AcquireInfo.Width != 0u && (uint32_t)Disp->Post.AcquireInfo.Height != 0u &&
             (uint64_t)(uint32_t)Disp->Post.AcquireInfo.Pitch >= (uint64_t)(uint32_t)Disp->Post.AcquireInfo.Width * 4u) {
    Len = (uint64_t)(uint32_t)Disp->Post.AcquireInfo.Pitch * (uint32_t)Disp->Post.AcquireInfo.Height;
  }
  if (RkgVopMmuRestorePlan(Scan, Len, &Res) == 0u) {
    GpuLog('W', RKG_DISP_LOG_RESUME " %s: vop_mmu paging restore skipped: the page table is not built or the register "
           "window is not mapped", Tag);
    return FALSE;
  }
  if (Res.Fw == RKG_VOPMMU_FW_CLOSE) {
    if (Res.Action[0] == RKG_VOPMMU_RESTORE_KEEP && Res.Action[1] == RKG_VOPMMU_RESTORE_KEEP) {
      // 两组都保持：分页开着，第一个口扫的地址在光圈或自管区的已映射表项里，关窗口只会多黑一段。
      GpuLog('I', RKG_DISP_LOG_RESUME " %s: vop_mmu both groups keep paging; port 0 scan 0x%016llx + 0x%llx overlaps "
             "the aperture or the driver range but is already mapped, no window is closed", Tag, (ULONGLONG)Scan,
             (ULONGLONG)Len);
      return FALSE;
    }
    // 有组要打开或换目录，而第一个口扫的地址与光圈或自管区重叠：先关桌面窗口（那一笔之后 VOP2 只出背景色），
    // 再打开。关不上时不打开任何组：打开之后那个地址按 IOVA 读，目录项无效即页错误。
    if (!RkgDispDeskClose(Disp, RKG_DISP_PORT0, TRUE, NULL, NULL, &Why)) {
      GpuLog('W', RKG_DISP_LOG_RESUME " %s: vop_mmu port 0 desktop window %lu could not be closed (%s) and its scan "
             "address 0x%016llx + 0x%llx overlaps the aperture or the driver range: no group is opened, the paging of "
             "this restore is left for the next D0", Tag, Disp->Desk.DeskWin[RKG_DISP_PORT0],
             (Why != NULL) ? Why : "unknown step", (ULONGLONG)Scan, (ULONGLONG)Len);
      return FALSE;
    }
    Closed = TRUE;                           // 桌面窗口关过：屏上现在是背景色
  }
  if (RkgVopMmuRestoreRun(&Res, &Run) == 0u) {
    if (Run.Group >= RKG_VOPMMU_GROUP_COUNT) {
      GpuLog('W', RKG_DISP_LOG_RESUME " %s: vop_mmu paging restore failed at the firmware window step (see the vopmmu "
             "line above); no group was opened, the next D0 retries the same classification", Tag);
    } else {
      GpuLog('W', RKG_DISP_LOG_RESUME " %s: vop_mmu paging restore failed at grp%lu step %lu (the groups before it keep "
             "their new state); the next D0 retries the same classification", Tag, Run.Group, (ULONG)Run.Seq.Step);
    }
    if (Closed != FALSE) {
      // 窗口关过，但分页没有恢复成功：这时不能按主表面重写（那一口的分页可能没开，会把光圈 IOVA 当物理地址读）。
      // 屏上是背景色，等下一次 D0 重做同一套判定。
      GpuLog('W', RKG_DISP_LOG_RESUME " %s: the port 0 desktop window stays closed: paging was not restored, a rewrite "
             "would make vop2 read an aperture iova as a physical address", Tag);
    }
    return FALSE;
  }
  return Closed;
}

// 适配器 D0 的显示恢复。Hide = TRUE（真正回到 D0）时按 WDK 先把全部源置为不可见：记录在重放之前改（重放按隐藏写
// 窗口表），放锁之后关每个源接着的口的平面；系统渲染出第一帧之后调 SetVidPnSourceVisibility(TRUE) 打开
// [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/plug-and-play--pnp--start-and-stop-cases.md:61]。
// 两个测试入口（Escape 0x813 温模式与 0x814 模拟）传 FALSE：那两次系统不知道发生过恢复，不会再调可见性，置隐藏会
// 一直黑屏。调用方已放掉 CtlLock。PASSIVE。
// Ctx 是调用方所在的上下文（RKG_DISP_PWR_CTX_*）。适配器回 D0 的电源 IRP 里（RkgDispAdapterPowerUp）报告了显示组件而没有
// 持有活跃引用时，取引用判为推迟（RkgDispCalcPwrEnsureDecide 的 DEFER）：本线程只按 WDK 记下隐藏，不写任何显示寄存器，
// 恢复整段排给工作项（RkgDispPwrUpQueue → RkgDispAdapterPowerUpLate）。整段推迟而不拆出"不需要 F0 的部分"：窗口块的
// 写入散在恢复的各支里（桌面窗口、叠加池、光标、隐藏），按支拆开会让同一份判定分在两个线程、两次取锁里做。
// 推迟时 IRP 里仍做两件不写寄存器、只在电源 IRP 里成立的事：丢弃软件寄存器缓存（IRP 里系统不发翻页，丢弃之后此后
// 任何一个写入方——子设备 D0、提交、工作项——的读改写都从硬件重新取值）；取接管回执（文档只写了可在 D0 的
// DxgkDdiSetPowerState 里调，回执只记日志）。工作项（Ctx 为 RKG_DISP_PWR_CTX_UP_WORK）不再做这两件。
// 回 RkgDispPwrEnsureCtx 的判定（没有显示接管时回 SKIP）；DROP 表示什么都没做，调用方不再做收尾。
static ULONG
RkgDispResumeRun (PGPU_DEVICE Dev, PCSTR Tag, BOOLEAN Hide, ULONG Ctx)
{
  PRKG_DISP                 Disp;
  DXGK_DISPLAY_INFORMATION  Info;
  NTSTATUS                  St;
  ULONG                     Class;
  ULONG                     Same;
  ULONG                     Standby;
  ULONG                     Port0Wanted;
  ULONG                     Port1Wanted;
  ULONG                     Port1Enabled;
  ULONG                     Usable;
  ULONG                     Feed = RKG_DISP_SRC_COUNT;
  ULONG                     Conn;
  ULONG64                   Scan;
  ULONG64                   ScanNow;
  ULONG64                   Main;
  ULONG64                   Target = 0;
  BOOLEAN                   Ok;
  BOOLEAN                   RetryStopped;
  BOOLEAN                   Port0DiscNeeded = FALSE;
  BOOLEAN                   IommuClosed = FALSE;
  PCSTR                     Port0DiscWhy = NULL;
  PCSTR                     Why = NULL;
  ULONG                     Decide;
  BOOLEAN                   Late;

  Tag = (Tag != NULL) ? Tag : "resume";
  Late = (Ctx == RKG_DISP_PWR_CTX_UP_WORK) ? TRUE : FALSE;
  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return RKG_DISP_PWR_ENSURE_SKIP;
  }
  if (Disp->GpuDisplay == 0 || Disp->Vop2 == NULL) {
    // 没有显示源（只设 Vop2Irq）时两个口都归固件，没有可接管的扫描地址、时序与热插拔；没有映射时读不了寄存器。
    // 这两种情况不做接管，但中断照样重设：设备启动时有显示上下文就开了中断，恢复用同一个判定。
    GpuLog('I', RKG_DISP_LOG_RESUME " %s: no display takeover (GpuDisplay %lu, vop2 %s): the firmware display is left as "
           "it is, the vsync interrupt is still re-set", Tag, Disp->GpuDisplay,
           (Disp->Vop2 != NULL) ? "mapped" : "not mapped");
    RkgDispResumeIrq(Dev, Disp, Tag);
    return RKG_DISP_PWR_ENSURE_SKIP;
  }

  // 与时序提交及子设备电源入口同口径：递增 PowerDdiInFlight 守卫，保证本次适配器 D0 恢复期间登记的端口 0
  // 上电失败断开请求在离开本函数并完成收尾后才由热插拔线程或工作项上报。
  // 点亮之前先取显示组件的活跃引用并等到"在 F0"：下面的端口 0 恢复表与第二个口的点亮都会写 VOP2 寄存器。
  // 这里不持 Disp->Lock（PwrLock 是 PASSIVE 互斥量）；引用由关停完成、提交收尾或停设备那边配对。
  Decide = RkgDispPwrEnsureCtx(Dev, Tag, Ctx);
  if (Decide == RKG_DISP_PWR_ENSURE_DROP) {
    return Decide;                                  // 适配器已离开 D0：不写寄存器，下一次 D0 重新排
  }
  // 取接管回执在取锁之前：本模块持 Disp->Lock 时不调 dxgkrnl 的回调。回执只记日志，判定用下面锁里的读回；
  // 文档允许在 D0 的 DxgkDdiSetPowerState 里调它（docs/external/dxgkrnl/adapter-startup.md）。推迟的点亮在电源 IRP
  // 里取（下面 DEFER 一支），工作项不调：工作项不在文档写明的上下文里。
  RtlZeroMemory(&Info, sizeof(Info));
  St = STATUS_NOT_SUPPORTED;
  if (!Late) {
    if (Dev->Iface.DxgkCbAcquirePostDisplayOwnership != NULL && Dev->DxgkDeviceHandle != NULL) {
      St = Dev->Iface.DxgkCbAcquirePostDisplayOwnership(Dev->DxgkDeviceHandle, &Info);
    }
  }
  if (Decide == RKG_DISP_PWR_ENSURE_DEFER) {
    // 电源 IRP 里取不了引用：WDK 要求回 D0 时把全部源置为不可见，记录在这里改（光标窗口的重写在 Cluster 域关着（PwrPdOff）时
    // 按窗口块关着跳过）；关平面与恢复留给工作项，系统在第一帧之后调 SetVidPnSourceVisibility(TRUE) 时按记录打开。软件寄存器缓存
    // 在这里丢弃（见函数头）。回执在这里写出，工作项没有回执可写。
    RkgLockAcquire(&Disp->Lock);
    if (Hide) {
      RkgDispSourcesHideRecord(Disp);
    }
    RkgDispVop2CacheDrop(Disp);
    RkgLockRelease(&Disp->Lock);
    GpuLog('I', RKG_DISP_LOG_RESUME " %s: acquire (in the power irp, the light-up is deferred): status 0x%08x w %lu h %lu "
           "pitch %lu fmt %lu pa 0x%016llx target %lu acpi %lu", Tag, (ULONG)St, (ULONG)Info.Width, (ULONG)Info.Height,
           (ULONG)Info.Pitch, (ULONG)Info.ColorFormat, (ULONGLONG)Info.PhysicAddress.QuadPart, (ULONG)Info.TargetId,
           (ULONG)Info.AcpiId);
    (VOID)RkgDispPwrUpQueue(Dev);
    return Decide;
  }
  (VOID)InterlockedIncrement(&Disp->Port0Disc.PowerDdiInFlight);

  // 拿 Disp->Lock 之前先在锁外收掉可能仍在跑的 10 秒重写回线程（遵守锁序，不持锁等线程退出）。
  RetryStopped = RkgDispPort0RetryStop(Disp, "resume");

  // 判定与硬件动作在同一把锁里：读回的扫描地址、时序、两个口的使能与随后的写入之间不能让 Commit 或热插拔线程插进来。
  RkgLockAcquire(&Disp->Lock);
  if (Hide) {
    RkgDispSourcesHideRecord(Disp);
  }
  // 固件在电源循环里可能改过寄存器：丢掉软件缓存，此后的读改写从硬件重新取值。在适配器的电源 IRP 与测试入口里做：
  // 那时系统不发翻页。推迟的点亮已在电源 IRP 里丢过（见函数头），工作项不再丢：工作项执行时翻页可能同时在 DIRQL 里
  // 读改写缓存，此后的缓存内容取自硬件或写入方刚写的值，本身就是对的。
  if (!Late) {
    RkgDispVop2CacheDrop(Disp);
  }
  Scan = RkgDispReadBase(Disp, RKG_DISP_PORT0);
  ScanNow = Scan;                                   // 只换扫描地址那一行的读回值；没走到那里时与入口的读回相同
  Main = RkgDispResumeMainPa(Disp, RKG_DISP_PORT0, &Feed);
  Same = RkgDispResumeTimingSame(Disp);
  Standby = RkgDispResumePort0Standby(Disp);
  RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, (Standby != 0u) ? 1 : 0);
  // 两个口应当出图的条件在 RkgDispResumeWanted 里，模拟入口用同一个函数。
  RkgDispResumeWanted(Disp, Feed, &Port0Wanted, &Port1Wanted);
  Port1Enabled = RkgDispResumePort1Enabled(Disp);
  Class = RkgDispCalcResumeClass(Port0Wanted, Standby, Same, (uint64_t)Scan, (uint64_t)Main,
                                 (uint64_t)Disp->Post.FwScanPa, Port1Wanted, Port1Enabled);
  GpuLog('I', RKG_DISP_LOG_RESUME " %s: scan 0x%016llx main 0x%016llx firmware 0x%016llx, timing %s, port 0 wanted %lu "
         "standby %lu, port 1 wanted %lu enabled %lu -> %s", Tag, (ULONGLONG)Scan, (ULONGLONG)Main,
         (ULONGLONG)Disp->Post.FwScanPa, (Same != 0) ? "matches the applied mode" : "DIFFERS from the applied mode", Port0Wanted,
         Standby, Port1Wanted, Port1Enabled, RkgDispCalcResumeName(Class));

  // vop_mmu 的分页先恢复：打开或换目录、补恒等窗口（必要时先关第一个口桌面窗口），再按下面的现有分类重写桌面。
  // 打开分页的那一刻 VOP2 读到的每个地址都要在表里，所以这个调用排在所有窗口写之前。
  IommuClosed = RkgDispResumeIommu(Disp, (ULONG64)Scan, Tag);

  if (Class != RKG_DISP_RESUME_NONE) {
    // 重新接管时写出取锁之前取的回执，只记日志：判定已经用读回做完，回执不覆盖 AcquireInfo（停机交回要用
    // StartDevice 的那份）。工作项没有回执（电源 IRP 里已写出），不写这两行。
    if (!Late) {
      Usable = RkgDispCalcResumeAcquireUsable((uint32_t)St, (uint32_t)Info.Width, (uint32_t)Info.Height,
                                              (uint32_t)Info.Pitch);
      GpuLog('I', RKG_DISP_LOG_RESUME " %s: acquire: status 0x%08x w %lu h %lu pitch %lu fmt %lu pa 0x%016llx target %lu "
             "acpi %lu", Tag, (ULONG)St, (ULONG)Info.Width, (ULONG)Info.Height, (ULONG)Info.Pitch,
             (ULONG)Info.ColorFormat, (ULONGLONG)Info.PhysicAddress.QuadPart, (ULONG)Info.TargetId, (ULONG)Info.AcpiId);
      if (Usable == 0u) {
        GpuLog('W', RKG_DISP_LOG_RESUME " %s: acquire fallback: status 0x%08x width %lu height %lu pitch %lu: the receipt "
               "is not usable, the takeover uses the readback above", Tag, (ULONG)St, (ULONG)Info.Width,
               (ULONG)Info.Height, (ULONG)Info.Pitch);
      }
    }

    if ((Class & RKG_DISP_RESUME_PORT0) != 0) {
      // 时序被固件换了、或 VP2 进了待机，都要走换模式六步：六步里的 program 那一步清 DSP_CTRL 的 standby 位，
      // 只换扫描地址那条路不访问它，待机后 VP2 不取影子寄存器（driver/dispout_vop2.c）。
      if ((Same == 0u || Standby != 0u) && Disp->Port0.Port0AppliedValid != 0 && Disp->FirstPortModeset != 0) {
        // 按端口 0 的恢复表重做点亮（失败回落 1080p60，再失败关输出；不写回固件快照）。先把软件状态记成关着，否则
        // 步骤表会按"已开再开"回空表、一笔不写。若锁外未等到重写回线程退出，则跳过硬件重配并留待重试。
        // 失败处置由 RkgDispCalcResumePort0FailAction 区分：
        //   * 已由 RkgDispModeOffLocked 关输出并清连接态（Port0PwrDisc=1, Port0LeftOff=1, Connected=0）：
        //     不再置矛盾的 PortPowerOff[0]=1 与 PortResumeRetry[0]=1，留待放锁后经延迟断开路径向系统上报子设备 0 断开；
        //   * 仅重写回线程未退出或核对未改状态即失败：置 PortPowerOff[0]=1 与 PortResumeRetry[0]=1 留待下次上电重试。
        Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 1;
        if (!RetryStopped) {
          Ok = FALSE;
          Why = "the retry thread of an earlier failure did not exit";
        } else {
          Ok = RkgDispPortPowerOn(Disp, RKG_DISP_PORT0, &Why);
        }
        if (!Ok) {
          uint32_t FailAct = RkgDispCalcResumePort0FailAction(
              RetryStopped ? 1u : 0u,
              (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 0),
              (ULONG)InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
              (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0, 0));

          if (FailAct == RKG_DISP_RESUME_P0FAIL_DISCONNECT) {
            Port0DiscNeeded = TRUE;
            Port0DiscWhy = Why;
          } else {
            Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 1;
            Disp->Mon.PortResumeRetry[RKG_DISP_PORT0] = 1;
          }
        }
        GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_RESUME " %s: port 0 re-takeover by the mode switch six steps (%s) %s: %s "
               "(PortPowerOff[0] %lu, PortResumeRetry[0] %lu, failures %lu)%s", Tag,
               (Same == 0u) ? "timing differs from the applied mode" : "vp2 in standby",
               Ok ? "done" : "FAILED", (Why != NULL) ? Why : (Ok ? "all steps done" : "unknown step"),
               Disp->Mon.PortPowerOff[RKG_DISP_PORT0], Disp->Mon.PortResumeRetry[RKG_DISP_PORT0],
               Disp->Mon.PowerFails[RKG_DISP_PORT0],
               Ok ? ""
                  : (Port0DiscNeeded
                         ? "; port 0 output is off (Port0PwrDisc 1, Port0LeftOff 1, Tgt[0].Connected 0), child 0 "
                           "disconnect will be reported outside the DDI"
                         : "; port 0 stays recorded off and is retried at the next child D0 of uid 0 (also when "
                           "Port0PowerOff is 0), flips and commits are only recorded until then"));
      } else if (Same == 0u || Standby != 0u) {
        // 没换过模式就没有可重编的目标时序；待机位也只有换模式六步清得掉，写扫描地址清不了。都留给下一次 Commit。
        GpuLog('W', RKG_DISP_LOG_RESUME " %s: port 0 %s but Port0AppliedValid is 0 (FirstPortModeset %lu): no target mode "
               "to program, no register written, the next commit re-configures port 0", Tag,
               (Same == 0u) ? "timing differs" : "vp2 is in standby", Disp->FirstPortModeset);
      } else {
        // 时序没变：桌面窗口按待写描述与最近一次翻页的主表面重写，与翻页同一个判定：整张表（格式、AFBC、几何、使能与
        // 地址一笔提交）；窗口归固件（FirstPortModeset 0）时只写地址；配不上描述时不写并写原因，不改扫固件帧缓冲。
        Ok = RkgDispResumeDeskTable(Disp, RKG_DISP_PORT0, &Target, &Why);
        ScanNow = RkgDispReadBase(Disp, RKG_DISP_PORT0);
        GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_RESUME " %s: port 0 timing unchanged, desktop window %s: main 0x%016llx "
               "-> target 0x%016llx (scan 0x%016llx): %s", Tag, Ok ? "rewritten and settled" : "NOT rewritten",
               (ULONGLONG)Main, (ULONGLONG)Target, (ULONGLONG)ScanNow, (Why != NULL) ? Why : "unknown");
        if (Disp->FirstPortModeset != 0) {
          (VOID)RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_POWER_ON, RKG_DISP_PORT0);
        }
      }
    }

    if ((Class & RKG_DISP_RESUME_PORT1) != 0) {
      // 固件把第二个口停了。软件状态记成关着，让端口 1 的恢复表从头做（按 Port1Applied）。
      // 本驱动的 VP 记录还是点亮，恢复表据此先走一遍关停再核对（RKG_DISP_PWR_F_LIT）。
      // 扰码状态按初值重置：固件动过这一口，源端扰码寄存器读不回来，显示器的 SCDC 也可能留着上一次的配置；
      // 回退开关放得出高码率时记"未知"，关停那一步时钟已关就不动笔，重新点亮时按它写源端与显示器。
      Disp->Link[RKG_DISP_PORT1].State = RkgDispCalcPort1LinkStateInit(Disp->HdmiMaxPixelKhz);
      Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 1;
      Ok = RkgDispPortPowerOn(Disp, RKG_DISP_PORT1, &Why);
      if (!Ok) {
        // 记回关着并标成待重试：第二个口自己的子设备 D0，或第一个口唤醒成功之后的补唤醒，再做一次。
        Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 1;
        Disp->Mon.PortResumeRetry[RKG_DISP_PORT1] = 1;
      }
      GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_RESUME " %s: port 1 re-lit from the applied mode %ux%u clk %u khz %s: %s "
             "(PortPowerOff[1] %lu, failures %lu)", Tag,
             (ULONG)Disp->Port1.Port1Applied.HDisplay, (ULONG)Disp->Port1.Port1Applied.VDisplay, (ULONG)Disp->Port1.Port1Applied.ClockKhz,
             Ok ? "done" : "FAILED", (Why != NULL) ? Why : (Ok ? "all steps done" : "unknown step"),
             Disp->Mon.PortPowerOff[RKG_DISP_PORT1], Disp->Mon.PowerFails[RKG_DISP_PORT1]);
    }

    // 第二个口仍在出帧（固件没停它）时它的窗口也按软件状态重写：缓存已丢，窗口寄存器可能已被固件改过。
    if ((Class & RKG_DISP_RESUME_PORT1) == 0 && Port1Wanted != 0 && Port1Enabled != 0 && Disp->Port1.Port1LayerBound != 0) {
      ULONG64 Pa1 = 0;

      Why = NULL;
      Ok = RkgDispResumeDeskTable(Disp, RKG_DISP_PORT1, &Pa1, &Why);
      GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_RESUME " %s: port 1 still lit, window table replayed at 0x%016llx: %s", Tag,
             (ULONGLONG)Pa1, (Why != NULL) ? Why : "unknown");
      (VOID)RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_POWER_ON, RKG_DISP_PORT1);
      RkgDispResumeLayers(Disp, RKG_DISP_PORT1, Tag);
    }
    // 第一个口的寄存器被重写过且确实在扫描出帧（既未记着关、未停在关输出态，VP2 也未处于待机或无像素时钟态）时，重放叠加池与
    // 光标图层。若上电两次失败已关输出、核对返回 DONE，或无已生效模式而仍留在待机态，不能向无像素时钟的 VP2 写窗口与光标。
    // 第二个口重新点亮时由它的绑定一并绑光标。
    if ((Class & RKG_DISP_RESUME_PORT0) != 0 && !RkgDispPort0NotScanning(Disp)) {
      RkgDispResumeLayers(Disp, RKG_DISP_PORT0, Tag);
    }
  } else if (IommuClosed != FALSE) {
    // 显示判定是"未变"，但分页恢复时关掉了第一个口的桌面窗口（画面此刻是背景色）：按软件状态把它重写回最近一次翻页
    // 的主表面，与"时序相同"那一支同一个函数，不等下一次翻页。
    ULONG64 Pa = 0;

    Why = NULL;
    Ok = RkgDispResumeDeskTable(Disp, RKG_DISP_PORT0, &Pa, &Why);
    GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_RESUME " %s: display unchanged but vop_mmu closed the port 0 desktop window; "
           "desktop window %s at 0x%016llx: %s", Tag, Ok ? "rewritten and settled" : "NOT rewritten", (ULONGLONG)Pa,
           (Why != NULL) ? Why : "unknown");
  }
  RkgLockRelease(&Disp->Lock);
  // 可变刷新率的帧长引擎：本次恢复若重走了换模式六步（或重新点亮第二个口），时序写组置过"过期"位；把两个 HDMI 口
  // 现在在扫的时序记回引擎并清位。放锁之后调：记时序要读目标的能力。第一个口还在跑固件时序时按读回的那组记。
  RkgDispVrrNoteAppliedTarget(Disp, RKG_DISP_PORT0);
  RkgDispVrrNoteAppliedTarget(Disp, RKG_DISP_PORT1);
  if (Hide) {
    RkgDispSourcesHideApply(Disp, Tag);
  }

  // 垂直同步中断在放锁之后重设（RkgDispIrqRearm 自己持 Disp->Lock）。
  RkgDispResumeIrq(Dev, Disp, Tag);

  // 热插拔检测按当前开关重设：端口 1 在 PortMask 里就确保轮询线程在跑（已在跑时是空操作）。
  Conn = Disp->Tgt[RKG_DISP_PORT1].Connected;
  RkgDispHpdStart(Dev);
  GpuLog('I', RKG_DISP_LOG_RESUME " %s: hotplug detection re-set (PortMask 0x%lx): poll thread %s, Tgt[1].Connected %lu, "
         "hpd window %s", Tag, Disp->PortMask, (Disp->Hpd.HpdThread != NULL) ? "running" : "not started", Conn,
         (Disp->Hpd.HpdVa != NULL) ? "mapped" : "not mapped");
  // 若第一个口在本次休眠恢复中两次上电失败并已关输出收口，在不持锁且热插拔机制就绪后登记待报断开，
  // 随后递减 PowerDdiInFlight 并触发延迟派发，避免系统以为目标 0 仍连接而陷入黑屏僵死。
  if (Port0DiscNeeded) {
    RkgDispHpdQueuePort0PowerDisc(Dev, Disp, Port0DiscWhy);
  }
  (VOID)InterlockedDecrement(&Disp->Port0Disc.PowerDdiInFlight);
  RkgDispHpdKickPort0PowerDisc(Dev, Disp);
  return Decide;
}

// 不在适配器电源 IRP 里的恢复（电源循环测试、恢复模拟、显示引擎复位）：取引用按普通线程判。
_Use_decl_annotations_
VOID
RkgDispAdapterPowerUpBody (PGPU_DEVICE Dev, PCSTR Tag, BOOLEAN Hide)
{
  (VOID)RkgDispResumeRun(Dev, Tag, Hide, RKG_DISP_PWR_CTX_NORMAL);
}

// 适配器 D0 的显示恢复入口（device.c 的 D0 分支调，在 DxgkDdiSetPowerState 的电源 IRP 里）。先清"适配器离开 D0"：
// 本 IRP 可能排出推迟的点亮，它在 IRP 之外按这个标志判能不能取引用。PASSIVE，调用方已放掉 CtlLock。
_Use_decl_annotations_
VOID
RkgDispAdapterPowerUp (PGPU_DEVICE Dev, PCSTR Tag)
{
  RkgDispPwrAdapterUp(Dev);
  (VOID)RkgDispResumeRun(Dev, Tag, TRUE, RKG_DISP_PWR_CTX_POWER_IRP);
}

// 电源 IRP 推迟的恢复（RkgDispPwrUpQueue 的工作项调）。隐藏已在 IRP 里记下，这里按 Hide = FALSE 走恢复（重放按记录写
// 使能位）。适配器已离开 D0 时（RKG_DISP_PWR_ENSURE_DROP）什么都不做，下一次回 D0 重新排。恢复之后对仍隐藏着的源关平面：
// 判定为"未变"的那一支（Class 为 NONE）不重放窗口，进 D3 之前打开的平面还开着；RkgDispSourcesHideApply 在 VisLock 里
// 逐源重读记录，系统已调过 SetVidPnSourceVisibility(TRUE) 的源不动。最后按"全部输出都关"放引用：显示器仍关着时组件
// 回到可进 F1 的状态，适配器可以再次空闲。
_Use_decl_annotations_
VOID
RkgDispAdapterPowerUpLate (PGPU_DEVICE Dev)
{
  PRKG_DISP Disp = (Dev != NULL) ? Dev->Disp : NULL;

  if (Disp == NULL) {
    return;
  }
  if (RkgDispResumeRun(Dev, "power D0", FALSE, RKG_DISP_PWR_CTX_UP_WORK) == RKG_DISP_PWR_ENSURE_DROP) {
    return;
  }
  RkgDispSourcesHideApply(Disp, "power D0, after the power irp");
  RkgDispPwrRelease(Dev, "power D0");
}

// ---- 模拟固件接管的测试入口（Escape 0x814） --------------------------------------------------------------------
// 只做一遍：第一个口写回接管时记下的固件帧缓冲（FwScanPa）与固件时序（Timing 的四个寄存器），第二个口进待机，
// 停 1 s（固定，不做参数），再调 RkgDispAdapterPowerUp 接管回来。桌面窗口与光标窗口的使能位同时清 0，画面因此是
// 桌面 → 背景色（黑）约 1 s → 桌面，只切换一次，符合防闪烁规则（每秒的大面积亮暗变化不超过 3 次）。时序与帧缓冲只取
// RkgDispStart 在接管时记下的那份，不另编。
// 停顿期间持 Disp->Lock：挡住 PASSIVE 的 Commit 与热插拔线程，但每帧翻页走 SetVidPnSourceAddress 的 DIRQL 路径，
// 不拿这把锁，可能把扫描地址写回主表面；所以停顿结束后、放锁前再读回核对一次，被抢回就记一条 SIMULATE。
// 代价是这 1 s 内到达的 PASSIVE 翻页要等（KMUTEX）。不拿 CtlLock，与 RkgDispAdapterPowerUp 同一条规则。PASSIVE。
// 第一个口的四个时序寄存器先写进影子寄存器，再由 RkgDispSwitchScanBase 的那一笔 CFG_DONE 与扫描地址一起提交，
// 所以模拟只提交一次、画面也只切换一次。

#define RKG_DISP_SIM_REF_SWITCH   0u   // PowerCycleTest 不是 1
#define RKG_DISP_SIM_REF_CONTEXT  1u   // 没有显示上下文
#define RKG_DISP_SIM_REF_FWFB     2u   // 没有接管时记下的固件帧缓冲
#define RKG_DISP_SIM_REF_TIMING   3u   // 没有接管时记下的固件时序
#define RKG_DISP_SIM_REF_PORT0    4u   // 第一个口不归驱动管（FirstPortModeset 0）
#define RKG_DISP_SIM_REF_PORTOFF  5u   // 第一个口记着关（PortPowerOff[0] 非 0：子设备关的，或上一次恢复接管失败待重试）
#define RKG_DISP_SIM_REF_COUNT    6u

static volatile LONG RkgDispResumeSimRefusals[RKG_DISP_SIM_REF_COUNT];

// 写 VP 块的寄存器（经访问层，同时记进软件缓存；偏移越界时不写）。
static VOID
RkgDispResumeVpWrite (PRKG_DISP Disp, ULONG Off, ULONG Val)
{
  RkgDispVop2WriteReg(Disp, Off, Val);
}

// 一次完整的判定输入与结果。RkgDispAdapterPowerUp 在入口里算一遍；测试入口还要在模拟前、模拟后与接管后各算一遍，
// 所以单列。式与 RkgDispAdapterPowerUp 的判定段相同：读回、软件状态与两个口应当不应当出图。
static ULONG
RkgDispResumeSimClass (PRKG_DISP Disp, ULONG64 *ScanOut, ULONG64 *MainOut, ULONG *StandbyOut,
                       ULONG *Port0WantedOut, ULONG *Port1WantedOut, ULONG *Port1EnabledOut)
{
  ULONG   Feed = RKG_DISP_SRC_COUNT;
  ULONG64 Scan = RkgDispReadBase(Disp, RKG_DISP_PORT0);
  ULONG64 Main = RkgDispResumeMainPa(Disp, RKG_DISP_PORT0, &Feed);
  ULONG   Same = RkgDispResumeTimingSame(Disp);
  ULONG   Standby = RkgDispResumePort0Standby(Disp);
  ULONG   Port0Wanted;
  ULONG   Port1Wanted;
  ULONG   Port1Enabled = RkgDispResumePort1Enabled(Disp);

  RkgDispResumeWanted(Disp, Feed, &Port0Wanted, &Port1Wanted);

  if (ScanOut != NULL) {
    *ScanOut = Scan;
  }
  if (MainOut != NULL) {
    *MainOut = Main;
  }
  if (StandbyOut != NULL) {
    *StandbyOut = Standby;
  }
  if (Port0WantedOut != NULL) {
    *Port0WantedOut = Port0Wanted;
  }
  if (Port1WantedOut != NULL) {
    *Port1WantedOut = Port1Wanted;
  }
  if (Port1EnabledOut != NULL) {
    *Port1EnabledOut = Port1Enabled;
  }
  return RkgDispCalcResumeClass(Port0Wanted, Standby, Same, (uint64_t)Scan, (uint64_t)Main, (uint64_t)Disp->Post.FwScanPa,
                                Port1Wanted, Port1Enabled);
}

// Escape 0x814 的执行体。开关、显示上下文与接管记录不满足时一笔寄存器都不写，原因写日志（同一原因只写第一次）。
VOID
RkgDispResumeSim (_Inout_ PGPU_DEVICE Dev, _Out_ RK3588GPU_DISP_RESUME_OUT *Out)
{
  PRKG_DISP     Disp;
  LARGE_INTEGER Delay;
  ULONG64       Total0;
  ULONG64       T0;
  ULONG64       Scan = 0;
  ULONG64       Main = 0;
  ULONG64       HoldMs;
  ULONG         Class;
  ULONG         ClassAfter;
  ULONG         ClassUp;
  ULONG         Standby = 0;
  ULONG         Want0 = 0;
  ULONG         Want1 = 0;
  ULONG         Port1Enabled = 0;
  ULONG         Lit;
  ULONG         Expected;
  NTSTATUS      St = STATUS_SUCCESS;
  BOOLEAN       Rollback = FALSE;
  BOOLEAN       Held = FALSE;
  BOOLEAN       Stolen = FALSE;
  BOOLEAN       TimingGroupOk = FALSE;      // 写回固件时序与扫描地址的那一笔 CFG_DONE 确认了（端口 1 的待机失败不影响它）

  if (Out == NULL) {
    return;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->Result.Step = RK3588GPU_DISP_RESUME_STEP_REFUSED;
  Total0 = GpuNowUs();
  if (Dev == NULL) {
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    return;
  }

  // ---- 开关 ----
  if (RkgDispCalcResumeTestAccept(Dev->PowerCycleTest) == 0u) {
    if (InterlockedIncrement(&RkgDispResumeSimRefusals[RKG_DISP_SIM_REF_SWITCH]) == 1) {
      GpuLog('W', "escape DISP_RESUME refused: PowerCycleTest %lu (service key Parameters\\PowerCycleTest; 1 = accept "
             "escape 0x814, 0 = refuse it); this reason is logged once, later refusals are counted", Dev->PowerCycleTest);
    }
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.ElapsedUs = GpuNowUs() - Total0;
    return;
  }

  // ---- 显示上下文与接管记录：模拟写的是第一个口的寄存器，缺一项都做不成 ----
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0 || Disp->Vop2 == NULL) {
    if (InterlockedIncrement(&RkgDispResumeSimRefusals[RKG_DISP_SIM_REF_CONTEXT]) == 1) {
      GpuLog('W', "escape DISP_RESUME refused: no display context (Disp %s, GpuDisplay %lu, vop2 %s): the test writes "
             "the first port's registers, it needs both GpuDisplay and the vop2 mapping; this reason is logged once, later "
             "refusals are counted", (Disp != NULL) ? "present" : "NULL", (Disp != NULL) ? Disp->GpuDisplay : 0u,
             (Disp != NULL && Disp->Vop2 != NULL) ? "mapped" : "not mapped");
    }
    Out->Result.Status = STATUS_UNSUCCESSFUL;
    Out->Result.ElapsedUs = GpuNowUs() - Total0;
    return;
  }
  if (RkgDispCalcScanAddrUsable((uint64_t)Disp->Post.FwScanPa) == 0u) {
    if (InterlockedIncrement(&RkgDispResumeSimRefusals[RKG_DISP_SIM_REF_FWFB]) == 1) {
      GpuLog('W', "escape DISP_RESUME refused: the firmware framebuffer recorded at takeover is 0x%016llx (need 0 < pa "
             "< 4 GiB, page aligned): nothing to write back; this reason is logged once, later refusals are counted",
             (ULONGLONG)Disp->Post.FwScanPa);
    }
    Out->Result.Status = STATUS_UNSUCCESSFUL;
    Out->Result.ElapsedUs = GpuNowUs() - Total0;
    return;
  }
  if (Disp->Post.Timing.Valid == 0u) {
    if (InterlockedIncrement(&RkgDispResumeSimRefusals[RKG_DISP_SIM_REF_TIMING]) == 1) {
      GpuLog('W', "escape DISP_RESUME refused: the firmware timing recorded at takeover is not valid (Timing.Valid 0): "
             "the simulation does not invent a timing; this reason is logged once, later refusals are counted");
    }
    Out->Result.Status = STATUS_UNSUCCESSFUL;
    Out->Result.ElapsedUs = GpuNowUs() - Total0;
    return;
  }
  if (Disp->FirstPortModeset == 0u) {
    if (InterlockedIncrement(&RkgDispResumeSimRefusals[RKG_DISP_SIM_REF_PORT0]) == 1) {
      GpuLog('W', "escape DISP_RESUME refused: FirstPortModeset 0 (service key Parameters\\FirstPortModeset): the first "
             "port is not managed by the driver, the simulation would leave the firmware picture on screen; this reason "
             "is logged once, later refusals are counted");
    }
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.ElapsedUs = GpuNowUs() - Total0;
    return;
  }
  if (Disp->Mon.PortPowerOff[RKG_DISP_PORT0] != 0u) {
    if (InterlockedIncrement(&RkgDispResumeSimRefusals[RKG_DISP_SIM_REF_PORTOFF]) == 1) {
      GpuLog('W', "escape DISP_RESUME refused: PortPowerOff[0] %lu, PortResumeRetry[0] %lu (%s): the simulation "
             "only runs while the port is on; this reason is logged once, later refusals are counted",
             Disp->Mon.PortPowerOff[RKG_DISP_PORT0], Disp->Mon.PortResumeRetry[RKG_DISP_PORT0],
             (Disp->Mon.PortResumeRetry[RKG_DISP_PORT0] != 0u)
               ? "an earlier resume takeover failed on the first port, it waits for the child D0 of uid 0 to retry"
               : "the child turned the first port off");
    }
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.ElapsedUs = GpuNowUs() - Total0;
    return;
  }

  Out->FwScanPa = (ULONG64)Disp->Post.FwScanPa;
  Out->TimingHTotalHsEnd = Disp->Post.Timing.HTotalHsEnd;
  Out->TimingHactStEnd = Disp->Post.Timing.HactStEnd;
  Out->TimingVTotalVsEnd = Disp->Post.Timing.VTotalVsEnd;
  Out->TimingVactStEnd = Disp->Post.Timing.VactStEnd;

  // ---- 1. 模拟：写回固件时序与固件帧缓冲；第二个口进待机 ----
  RkgLockAcquire(&Disp->Lock);
  Class = RkgDispResumeSimClass(Disp, &Scan, &Main, &Standby, &Want0, &Want1, &Port1Enabled);
  Out->ClassBefore = Class;
  Out->Port0Wanted = Want0;
  Out->Port1Wanted = Want1;
  GpuLog('I', "disp.resume: test: before: class 0x%lx (%s), scan 0x%016llx main 0x%016llx firmware 0x%016llx standby %lu, "
         "port 0 wanted %lu, port 1 wanted %lu enabled %lu", Class, RkgDispCalcResumeName(Class), (ULONGLONG)Scan,
         (ULONGLONG)Main, (ULONGLONG)Disp->Post.FwScanPa, Standby, Want0, Want1, Port1Enabled);

  T0 = GpuNowUs();
  // 可变刷新率的帧长引擎：下面四个时序寄存器先写进影子寄存器，由 RkgDispSwitchScanBase 的那一笔 CFG_DONE 提交；
  // 从这一笔到放锁之后记下固件时序之间引擎不写 VTOTAL_VS_END（写组正在换本口的时序）。
  RkgDispVrrStale(Disp, RKG_DISP_PORT0);
  RkgDispResumeVpWrite(Disp, RKG_DISP_VOP2_VP_HTOTAL_HS_END(RkgDispPortHw[RKG_DISP_PORT0].Vp), Disp->Post.Timing.HTotalHsEnd);
  RkgDispResumeVpWrite(Disp, RKG_DISP_VOP2_VP_HACT_ST_END(RkgDispPortHw[RKG_DISP_PORT0].Vp), Disp->Post.Timing.HactStEnd);
  RkgDispResumeVpWrite(Disp, RKG_DISP_VOP2_VP_VTOTAL_VS_END(RkgDispPortHw[RKG_DISP_PORT0].Vp), Disp->Post.Timing.VTotalVsEnd);
  RkgDispResumeVpWrite(Disp, RKG_DISP_VOP2_VP_VACT_ST_END(RkgDispPortHw[RKG_DISP_PORT0].Vp), Disp->Post.Timing.VactStEnd);
  // 固件复位窗口的情形：桌面窗口与光标窗口的使能位清 0，与时序、扫描地址同一笔 CFG_DONE 提交；接管要按软件状态把
  // 两个窗口重新打开。画面在停顿的 1 s 里是背景色（黑），之后回到桌面，只切换一次。
  {
    RKG_DISP_WIN_WRITE Off[4];
    uint32_t           N = RkgDispCalcPort0LayerEnWrite(Disp->Desk.DeskWin[RKG_DISP_PORT0], 0u, Off, 2u);

    if (Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound != 0u) {
      N += RkgDispCalcPort0LayerEnWrite(RkgDispCalcCursorWindowOf(RKG_DISP_PORT0), 0u, &Off[N], 2u);
    }
    RkgDispVop2WriteTable(Disp, Off, (ULONG)N);
    GpuLog('I', "escape DISP_RESUME: desktop window %lu%s enable bits cleared (%lu write(s)) with the firmware timing",
           Disp->Desk.DeskWin[RKG_DISP_PORT0], (Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound != 0u) ? " and cursor window" : "",
           (ULONG)N);
  }
  // 这里写的是固件帧缓冲，按线性写（RkgDispSwitchScanBase 是"不带分配记录"的入口）。
  St = RkgDispSwitchScanBase(Disp, RKG_DISP_PORT0, Disp->Post.FwScanPa, &Rollback);
  Out->PrepareStatus = St;
  TimingGroupOk = NT_SUCCESS(St) ? TRUE : FALSE;
  if (!NT_SUCCESS(St)) {
    GpuLog('W', "escape DISP_RESUME: writing the first port back to the firmware framebuffer 0x%016llx failed (status "
           "0x%08x, rollback %s): no hold, the takeover below still runs", (ULONGLONG)Disp->Post.FwScanPa, (ULONG)St,
           Rollback ? "confirmed" : "NOT confirmed");
  } else if (Want1 != 0u) {
    (VOID)RkgDispVpStandby(Disp, RKG_DISP_PORT1, TRUE);
    Port1Enabled = RkgDispResumePort1Enabled(Disp);
    if (Port1Enabled != 0u) {
      St = STATUS_UNSUCCESSFUL;
      Out->PrepareStatus = St;
      GpuLog('W', "escape DISP_RESUME: port 1 is still enabled after the standby step: the port 1 part of the "
             "simulation did not take, the takeover below still runs");
    }
  } else {
    GpuLog('I', "escape DISP_RESUME: port 1 is not wanted (PortMask 0x%lx, Tgt[1].Connected %lu, Port1AppliedValid %lu): "
           "no standby step", Disp->PortMask, Disp->Tgt[RKG_DISP_PORT1].Connected, Disp->Port1.Port1AppliedValid);
  }
  Out->PrepareUs = GpuNowUs() - T0;

  // 模拟后、接管前的判定。第二个口丢失与第一个口改写应同时成立。
  ClassAfter = RkgDispResumeSimClass(Disp, &Scan, &Main, &Standby, NULL, NULL, NULL);
  Out->ClassAfter = ClassAfter;
  GpuLog(NT_SUCCESS(St) ? 'I' : 'W', "disp.resume: test: after the firmware write: class 0x%lx (%s), scan 0x%016llx "
         "main 0x%016llx standby %lu, prepare %llu us (status 0x%08x)", ClassAfter,
         RkgDispCalcResumeName(ClassAfter), (ULONGLONG)Scan, (ULONGLONG)Main, Standby, Out->PrepareUs,
         (ULONG)Out->PrepareStatus);

  // ---- 2. 停 1 s（固定，不做参数）；写返回失败时不停留，直接接管 ----
  T0 = GpuNowUs();
  if (NT_SUCCESS(St)) {
    HoldMs = (ULONG64)RkgDispCalcResumeHoldMs();
    Delay.QuadPart = -10000LL * (LONGLONG)HoldMs;
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    Held = TRUE;
  }
  Out->HoldUs = GpuNowUs() - T0;

  // 停留结束后、放锁前再核对一次扫描地址。每帧翻页走 SetVidPnSourceAddress 的 DIRQL 路径，只写 MST 与 CFG_DONE，
  // 不拿 Disp->Lock（driver/dispout_flip.c 的翻页路径），所以这 1 s 里它可能把扫描地址写回主表面。
  // 被抢回时记一条 W 并把回参的判定与 Step 置为模拟失败，不能报 DONE。
  if (Held) {
    ClassAfter = RkgDispResumeSimClass(Disp, &Scan, &Main, &Standby, NULL, NULL, NULL);
    Out->ClassAfter = ClassAfter;
    if (Scan != (ULONG64)Disp->Post.FwScanPa) {
      Stolen = TRUE;
      GpuLog('W', "disp.resume: test: SIMULATE: the scan address is 0x%016llx after the hold, expected the firmware framebuffer "
             "0x%016llx: a per-frame flip (SetVidPnSourceAddress) does not take Disp->Lock and wrote it back, so the firmware "
             "picture was not held for the whole hold", (ULONGLONG)Scan, (ULONGLONG)Disp->Post.FwScanPa);
    }
  }
  RkgLockRelease(&Disp->Lock);

  // 时序写组已提交（CFG_DONE 在 RkgDispSwitchScanBase 里）：记下刚写进去的固件时序并清"过期"位。放锁之后调，
  // 记时序要读目标的能力。写组没确认时留着"过期"位，由下面的接管（或下一次提交模式）重新记。
  if (TimingGroupOk != FALSE && Disp->Post.Timing.Valid != 0u) {
    RkgDispVrrNoteTiming(Disp, RKG_DISP_PORT0, (ULONG)Disp->Port0.Port0SnapClockKhz,
                         Disp->Post.Timing.HTotalHsEnd >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT,
                         Disp->Post.Timing.VTotalVsEnd >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT,
                         Disp->Post.Timing.VTotalVsEnd & RKG_DISP_VOP2_VP_VS_END_MASK,
                         Disp->Post.Timing.VactStEnd >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT,
                         Disp->Post.Timing.VactStEnd & RKG_DISP_VOP2_VP_VS_END_MASK);
  }

  // ---- 3. 接管回来 ----
  T0 = GpuNowUs();
  RkgDispAdapterPowerUpBody(Dev, "disp resume test", FALSE);
  Out->PowerUpUs = GpuNowUs() - T0;

  // 接管后的判定与两个口是否重新点亮。应当出图的口按模拟前记下的软件状态算，接管失败改 PortPowerOff 也不改判据。
  RkgLockAcquire(&Disp->Lock);
  ClassUp = RkgDispResumeSimClass(Disp, &Scan, &Main, &Standby, NULL, NULL, &Port1Enabled);
  Out->ClassUp = ClassUp;
  Lit = ((Want0 != 0u) && (Standby == 0u) && (Main != 0u) && (Scan == Main)) ? 1u : 0u;
  if (Want1 != 0u && Port1Enabled != 0u) {
    Lit |= 2u;
  }
  Out->PortsLit = Lit;
  RkgLockRelease(&Disp->Lock);

  Expected = ((Want0 != 0u) ? 1u : 0u) | ((Want1 != 0u) ? 2u : 0u);
  if (!NT_SUCCESS(St)) {
    Out->Result.Step = RK3588GPU_DISP_RESUME_STEP_SIMULATE;
  } else if (Stolen) {
    St = STATUS_UNSUCCESSFUL;                        // 停留期间扫描地址被每帧翻页抢回：画面没有停住
    Out->Result.Step = RK3588GPU_DISP_RESUME_STEP_SIMULATE;
  } else if ((ClassAfter & RKG_DISP_RESUME_PORT0) == 0u) {
    St = STATUS_UNSUCCESSFUL;                        // 写回后判定仍是"未变"：模拟没有生效
    Out->Result.Step = RK3588GPU_DISP_RESUME_STEP_SIMULATE;
  } else if (ClassUp != RKG_DISP_RESUME_NONE || Lit != Expected) {
    St = STATUS_UNSUCCESSFUL;                        // 接管没能把应当出图的口恢复到软件状态
    Out->Result.Step = RK3588GPU_DISP_RESUME_STEP_POWERUP;
  } else {
    Out->Result.Step = RK3588GPU_DISP_RESUME_STEP_DONE;
  }
  Out->Result.Status = St;
  Out->Result.ElapsedUs = GpuNowUs() - Total0;

  GpuLog(NT_SUCCESS(St) ? 'I' : 'W', "escape DISP_RESUME %s: classes before 0x%lx (%s), after 0x%lx (%s), up 0x%lx (%s); "
         "ports lit 0x%lx (wanted 0x%lx); prepare %llu us, hold %llu us, power up %llu us; firmware fb 0x%016llx timing "
         "0x%08lx/0x%08lx/0x%08lx/0x%08lx", NT_SUCCESS(St) ? "done" : "FAILED", Out->ClassBefore,
         RkgDispCalcResumeName(Out->ClassBefore), Out->ClassAfter, RkgDispCalcResumeName(Out->ClassAfter), Out->ClassUp,
         RkgDispCalcResumeName(Out->ClassUp), Out->PortsLit, Expected, Out->PrepareUs, Out->HoldUs, Out->PowerUpUs,
         (ULONGLONG)Out->FwScanPa, Out->TimingHTotalHsEnd, Out->TimingHactStEnd, Out->TimingVTotalVsEnd,
         Out->TimingVactStEnd);
}

// ---- 显示引擎复位（3.2 档的 DDI 实体与诊断类 Escape 的测试入口共用） ---------------------------------------------------
// 判定次序与步骤表在 dispout_calc.c 的纯函数 RkgDispCalcEngineResetPlan；本段只按表执行，不另写次序。
// 与休眠恢复属于同一族：读回判定复用本文件的 RkgDispResumeMainPa / RkgDispResumeWanted / RkgDispResumePort0Standby /
// RkgDispResumePort1Enabled（与恢复入口同一组判据），重新点亮直接调 RkgDispAdapterPowerUpBody（与恢复模拟入口 0x814
// 同一个入口，Hide 传 FALSE 的理由相同：系统不知道发生过恢复，不会再调可见性）。
// 只复位 VOP2 的 AXI 主口（SRST_A_VOP）：瑞芯微内核在最后一个口停用时只做这一笔，并说明它让下一次启用从干净状态开始
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c 的 vop2_crtc_atomic_disable]。寄存器总线（SRST_H_VOP）与各视频
// 端口的像素时钟（SRST_D_VOP0～3）的复位位不动：后者挂着正用的 HDMI 像素时钟。
// AXI 复位同样把 VOP2 的寄存器恢复为缺省值（开发板实测：窗口电源域全关、两个口的时序与提交位回到缺省）。瑞芯微内核在
// 复位之后的下一次启用里从 vop2_initial 起整套初始化；唤醒用的重新点亮入口假定全局状态是固件初始化过的，所以第 8 步在
// 调它之前先恢复全局状态：窗口电源域按显示组件 F0 的同一段上电（RkgDispPwrDomainsOn），全局寄存器写回第 4 步读下的值
// （RkgDispResetRestore）。视频端口与窗口的寄存器由重新点亮入口按软件状态重写，与唤醒是同一条路径。

// 空同步例程：借 DxgkCbSynchronizeExecution 与 ISR 互斥，等已经进入的 ISR 退出（与 dispout_core.c 的 RkgDispSyncDrain 同义）。
static BOOLEAN
RkgDispResetSyncDrain (_In_ PVOID Ctx)
{
  UNREFERENCED_PARAMETER(Ctx);
  return TRUE;
}

// 没有显示上下文时的拒绝次数（没有 Disp 就没有按原因分的计数，只在这里去重）
static volatile LONG RkgDispResetNoContextRefusals;

// 一个 VP 当前是否在出帧：DSP_CTRL 的待机位为 0。读回而不是软件记录：第一个口可能是固件点亮的，本层没有记录。
// VP 块不在窗口电源域里，任意 IRQ 级可读。判定输入读两遍（见 RkgDispResetReadIn）：停哪几口只按持 Disp->Lock 的那一遍。
static uint32_t
RkgDispResetVpOn (PRKG_DISP Disp, ULONG Vp)
{
  return ((RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)) & RKG_DISP_VOP2_VP_STANDBY) != 0u) ? 0u : 1u;
}

// 出图掩码：bit0/bit1 = 两个口（VP2/VP1 不在待机），bit2 = 目标 2（已应用模式且 VP0 不在待机）。位与 RKG_DISP_PORT_BIT
// 和 RKG_DISP_TGT_BIT_DP 相同。
static uint32_t
RkgDispResetLit (PRKG_DISP Disp)
{
  uint32_t Lit = 0u;

  if (RkgDispResetVpOn(Disp, RkgDispPortHw[RKG_DISP_PORT0].Vp) != 0u) {
    Lit |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  }
  if (RkgDispResetVpOn(Disp, RkgDispPortHw[RKG_DISP_PORT1].Vp) != 0u) {
    Lit |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  }
  if (Disp->DpTgt.DpAppliedValid != 0u && RkgDispResetVpOn(Disp, RKG_DISP_VP0) != 0u) {
    Lit |= RKG_DISP_TGT_BIT_DP;
  }
  return Lit;
}

// 一个口的帧长（100 ns 单位；0 = 不知道）。取最近一次应用的模式算，刷新率口径与 VidPN 上报同一份
// （RkgDispCalcModeMilliHz：隔行按场频）。没有应用模式（第一个口仍是固件时序）时返回 0，计划按 50 ms。
static uint32_t
RkgDispResetPeriod100ns (PRKG_DISP Disp, ULONG Port)
{
  const RKG_DISP_EDID_MODE *Mode = NULL;
  uint64_t                  MilliHz;

  if (Port == RKG_DISP_PORT0 && Disp->Port0.Port0AppliedValid != 0u) {
    Mode = &Disp->Port0.Port0Applied;
  } else if (Port == RKG_DISP_PORT1 && Disp->Port1.Port1AppliedValid != 0u) {
    Mode = &Disp->Port1.Port1Applied;
  }
  if (Mode == NULL) {
    return 0u;
  }
  MilliHz = RkgDispCalcModeMilliHz(Mode);
  if (MilliHz == 0u) {
    return 0u;
  }
  return (uint32_t)(10000000000ull / MilliHz);
}

// 读复位的判定输入，读两遍：
// 1. 判定之前在锁外读一遍，只决定拒绝与否、要不要取显示组件的活跃引用（取引用与等 F0 要睡，必须在取 Disp->Lock 之前）。
// 2. 第 1 步持 Disp->Lock、置 ResetHold 之后再读一遍，步骤表按这一遍重定，停口与恢复只按这一遍的出图掩码做。
// 出图掩码、Cluster 域是否关着（PwrPdOff）、IOMMU 是否在用与两个口的已应用模式，都由持 Disp->Lock 的提交、热插拔、
// 子设备 D0 与关停路径改写。两遍之间（其间还等了 F0）它们可能已经变了：新点亮的口不在锁外那一遍的掩码里，停口那一步
// 不会停它，IOMMU 照样关分页、AXI 照样复位，而它的窗口仍在按光圈 IOVA 取数。持锁之后这些路径都等这把锁，读回不再变。
// 互锁已在调用方占住，ResetActive 恒填 0。
static VOID
RkgDispResetReadIn (PGPU_DEVICE Dev, PRKG_DISP Disp, RKG_DISP_RST_IN *In)
{
  RtlZeroMemory(In, sizeof(*In));
  In->HaveDisp = 1u;
  In->GpuDisplay = Disp->GpuDisplay;
  In->VopMapped = (Disp->Vop2 != NULL) ? 1u : 0u;
  In->Bugcheck = (InterlockedCompareExchange(&Disp->Bs.BsActive, 0, 0) != 0) ? 1u : 0u;
  In->TdrActive = RkgHostTdrActive(Dev) ? 1u : 0u;
  In->ResetActive = 0u;
  In->PoweredDown = (InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0) != 0) ? 1u : 0u;   // Cluster 域关着时不动硬件
  In->LitMask = RkgDispResetLit(Disp);
  In->IommuOn = (RkgVopMmuReady() != 0u) ? 1u : 0u;
  In->Period100ns[RKG_DISP_PORT0] = RkgDispResetPeriod100ns(Disp, RKG_DISP_PORT0);
  In->Period100ns[RKG_DISP_PORT1] = RkgDispResetPeriod100ns(Disp, RKG_DISP_PORT1);
}

// ---- 复位停口的等待 ------------------------------------------------------------------------------------------------
// 计划给每个口的等待上限是它自己帧长的 2 帧（帧长未知 50 ms，见 RkgDispCalcEngineResetPlan），与 RkgDispVop2Wait 和
// RkgDispVpStandby 固定 100 ms 的预算不同。复位停口的等提交位与等待机回执只在本段做，预算按计划给。
#define RKG_DISP_RST_POLL_INTERVAL_MS 5u

// 轮询一个寄存器的一位到期望值：WantSet 非 0 等到置位、为 0 等到清零。上限 WaitMs、每步睡 5 ms（PASSIVE）。
// *Polls 回轮询次数，*ElapsedMs 回用时，*Last 回最后一次读回。调用方持 Disp->Lock。
static BOOLEAN
RkgDispResetPoll (PRKG_DISP Disp, ULONG Off, ULONG Mask, BOOLEAN WantSet, uint32_t WaitMs, ULONG *Polls,
                  ULONG *ElapsedMs, ULONG *Last)
{
  LARGE_INTEGER Interval;
  ULONG64       Qpc;
  ULONG64       Start;
  ULONG64       Now;
  ULONG         Poll = 0u;
  ULONG         Val = 0u;
  BOOLEAN       Ok = FALSE;

  *Polls = 0u;
  *ElapsedMs = 0u;
  *Last = 0u;
  Interval.QuadPart = -(LONGLONG)(RKG_DISP_RST_POLL_INTERVAL_MS * 10000u);
  Start = KeQueryInterruptTimePrecise(&Qpc);
  for (;;) {
    Poll++;
    Val = (ULONG)RkgDispVop2ReadReg(Disp, Off);
    Ok = (BOOLEAN)(((Val & Mask) != 0u) ? (WantSet != FALSE) : (WantSet == FALSE));
    if (Ok) {
      break;
    }
    Now = KeQueryInterruptTimePrecise(&Qpc);
    if (Now - Start >= (ULONG64)WaitMs * 10000ull) {
      break;
    }
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
  }
  Now = KeQueryInterruptTimePrecise(&Qpc);
  *Last = Val;
  *Polls = Poll;
  *ElapsedMs = (ULONG)((Now - Start) / 10000ull);
  return Ok;
}

// 让一个口的视频端口进待机，并按计划给的预算等回执（INT_RAW 的 DSP_HOLD_VALID：待机在当前帧结束时生效）。
// RkgDispVpStandby 的 WaitHold 分支预算固定 100 ms，所以这里只让它发出待机那一笔（WaitHold = FALSE），回执位先清、
// 再由本段轮询。已在待机（读回与软件缓存都带 standby 位）时不再写、不等：没有帧结束就没有回执，等只会等满预算。
// 调用方持 DpOpLock 与 Disp->Lock（按这个次序）。PASSIVE。
static BOOLEAN
RkgDispResetPortStandby (PRKG_DISP Disp, ULONG Port, uint32_t WaitMs, ULONG *Polls, ULONG *ElapsedMs)
{
  ULONG   Vp = RkgDispPortHw[Port].Vp;
  ULONG   Ctrl = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  ULONG   Cur = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  ULONG   Last = 0u;
  BOOLEAN Held;

  *Polls = 0u;
  *ElapsedMs = 0u;
  if ((Ctrl & RKG_DISP_VOP2_VP_STANDBY) != 0u && (Cur & RKG_DISP_VOP2_VP_STANDBY) != 0u) {
    return TRUE;
  }
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_VP_INT_CLR(Vp),
                      RKG_DISP_VOP2_INT_CLEAR(RKG_DISP_VOP2_INT_DSP_HOLD_VALID));
  (VOID)RkgDispVpStandby(Disp, Port, FALSE);
  Held = RkgDispResetPoll(Disp, RKG_DISP_VOP2_VP_INT_RAW(Vp), RKG_DISP_VOP2_INT_DSP_HOLD_VALID, TRUE, WaitMs,
                          Polls, ElapsedMs, &Last);
  if (!Held) {
    GpuLog('W', RKG_DISP_LOG_RESET " port %lu standby: dsp_hold_valid not seen in %lu ms (int_raw 0x%08lx): the standby "
           "may take effect after the reset, the port is not read in the rest of the reset", Port, (ULONG)WaitMs,
           (ULONG)Last);
  }
  return Held;
}

// 停一个口的输出：关本口的叠加与光标窗口，关当前桌面窗口并等本口 CFG_DONE 自清，再让视频端口待机。次序与显示器关停
// 表的"关图层 → 停 VP"相同：待机之后本口不再取影子寄存器，提交位不会自清（见 RkgDispVpPollCfgDone 的说明），所以等待
// 排在待机之前。两处等待的上限取计划按本口帧长算出的 Plan.WaitMs。调用方持 Disp->Lock。
// 返回 TRUE = 窗口关掉、提交自清且待机生效；FALSE 时 *Why 是第一个不成立的项（后面的步骤照做）。
static BOOLEAN
RkgDispResetPortStop (PRKG_DISP Disp, ULONG Port, uint32_t WaitMs, PCSTR *Why)
{
  ULONG   Vp = RkgDispPortHw[Port].Vp;
  ULONG   Polls = 0u;
  ULONG   ElapsedMs = 0u;
  ULONG   HoldPolls = 0u;
  ULONG   HoldElapsed = 0u;
  ULONG   Last = 0u;
  BOOLEAN Closed;
  BOOLEAN Standby;

  *Why = NULL;
  RkgDispMpoPortClose(Disp, Port);
  RkgDispCursorPortOff(Disp, Port, "display reset");
  Closed = RkgDispDeskClose(Disp, Port, FALSE, NULL, NULL, Why);
  if (Closed) {
    Closed = RkgDispResetPoll(Disp, RKG_DISP_VOP2_CFG_DONE, (1u << Vp), FALSE, WaitMs, &Polls, &ElapsedMs, &Last);
    if (!Closed) {
      *Why = "cfg_done after closing the desktop window did not self clear";
    }
  }
  Standby = RkgDispResetPortStandby(Disp, Port, WaitMs, &HoldPolls, &HoldElapsed);
  if (!Standby && *Why == NULL) {
    *Why = "the video port did not enter standby";
  }
  GpuLog((Closed && Standby) ? 'I' : 'W', RKG_DISP_LOG_RESET " port %lu stopped: desktop window %lu %s, cfg_done %lu "
         "poll(s) %lu ms (limit %lu ms), vp%lu standby %s (%lu poll(s) %lu ms, limit %lu ms)",
         Port, Disp->Desk.DeskWin[Port], Closed ? "closed" : "NOT closed", Polls, ElapsedMs, (ULONG)WaitMs, Vp,
         Standby ? "confirmed" : "NOT confirmed", HoldPolls, HoldElapsed, (ULONG)WaitMs);
  return (BOOLEAN)(Closed && Standby);
}

// 目标 2 的 VP0 等提交位自清的上限：口径与计划对两个口的算法相同（2 帧向上取整到 ms，帧长未知 50 ms），按
// DpApplied 的场频算；没有已应用模式时取 50 ms。
static uint32_t
RkgDispResetVp0WaitMs (PRKG_DISP Disp)
{
  uint64_t MilliHz;
  uint32_t Period100ns;

  if (Disp->DpTgt.DpAppliedValid == 0u) {
    return RKG_DISP_RST_WAIT_UNKNOWN_MS;
  }
  MilliHz = RkgDispCalcModeMilliHz(&Disp->DpTgt.DpApplied);
  if (MilliHz == 0u) {
    return RKG_DISP_RST_WAIT_UNKNOWN_MS;
  }
  Period100ns = (uint32_t)(10000000000ull / MilliHz);
  return (uint32_t)((2ull * Period100ns + 9999ull) / 10000ull);
}

// 目标 2 的关窗写组与 VP0 提交值经中断同步一笔发出：DIRQL 的源 2 翻页或 VP0 中断不能插在写表与写 CFG_DONE 之间，
// 否则会把半张表提交出去。中断没连上时没有并发的写入方，直接写。调用方持 Disp->Lock。PASSIVE。
typedef struct _RKG_DISP_RST_WIN_COMMIT {
  PRKG_DISP                 Disp;
  const RKG_DISP_WIN_WRITE *W;
  ULONG                     N;
  uint32_t                  CfgDone;
} RKG_DISP_RST_WIN_COMMIT;

static BOOLEAN
RkgDispResetWinRun (_In_ PVOID Ctx)
{
  RKG_DISP_RST_WIN_COMMIT *C = (RKG_DISP_RST_WIN_COMMIT *)Ctx;

  RkgDispVop2WriteTable(C->Disp, C->W, C->N);
  RkgDispVop2WriteReg(C->Disp, RKG_DISP_VOP2_CFG_DONE, C->CfgDone);
  return TRUE;
}

static VOID
RkgDispResetWinCommit (PRKG_DISP Disp, const RKG_DISP_WIN_WRITE *W, ULONG N, uint32_t CfgDone)
{
  RKG_DISP_RST_WIN_COMMIT C;
  PGPU_DEVICE             Dev;

  C.Disp = Disp;
  C.W = W;
  C.N = N;
  C.CfgDone = CfgDone;
  Dev = Disp->Owner;
  if (Dev != NULL && Dev->IrqConnected && RkgDxgkSynchronize(Dev, RkgDispResetWinRun, &C)) {
    return;
  }
  (VOID)RkgDispResetWinRun(&C);
}

// 停目标 2 的输出（VP0）：关 CLUSTER0 的桌面窗口、提交 VP0 的 CFG_DONE 并按计划口径的预算等它自清，再让 VP0 进待机、
// 等待机生效的回执，最后清 DpAppliedValid。清这一位是重新点亮的条件：系统下一次把目标 2 提交进拓扑时，
// RkgDispCommitDpMode 看不出"已是活动时序"，会按新提交重新换模式、训练链路并把 VP0 点亮；留着它则直接返回，待机过的
// VP0 不会再被写时序，目标 2 一直黑。窗口与时序在这里不重写：点亮之前 VP0 不取它们。调用方持 Disp->Lock。PASSIVE。
static BOOLEAN
RkgDispResetTarget2Stop (PRKG_DISP Disp, uint32_t WaitMs, PCSTR *Why)
{
  RKG_DISP_WIN_WRITE W[2];
  ULONG              Vp = RKG_DISP_VP0;
  ULONG              Ctrl;
  ULONG              Cur;
  ULONG              Polls = 0u;
  ULONG              HoldPolls = 0u;
  ULONG              ElapsedMs = 0u;
  ULONG              HoldElapsed = 0u;
  ULONG              Last = 0u;
  ULONG              CfgDone = 0u;          // 停口时的提交位现值（Last 被待机分支的轮询改写，不能用来打这一项）
  uint32_t           N;
  BOOLEAN            Closed = FALSE;
  BOOLEAN            Held;

  *Why = NULL;
  N = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 0u, W, 2u);
  if (N == 0u || N > 2u) {
    *Why = "the cluster0 window record has no enable bit to clear";
  }
  if (N != 0u && N <= 2u) {
    (VOID)RkgDispResetWinCommit(Disp, W, (ULONG)N, RKG_DISP_CFG_DONE_VP0);
    Closed = RkgDispResetPoll(Disp, RKG_DISP_VOP2_CFG_DONE, (1u << Vp), FALSE, WaitMs, &Polls, &ElapsedMs, &Last);
    if (!Closed) {
      *Why = "cfg_done after closing the cluster0 window did not self clear";
    }
  }
  Ctrl = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  Cur = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  if ((Ctrl & RKG_DISP_VOP2_VP_STANDBY) != 0u && (Cur & RKG_DISP_VOP2_VP_STANDBY) != 0u) {
    Held = TRUE;
  } else {
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_VP_INT_CLR(Vp),
                        RKG_DISP_VOP2_INT_CLEAR(RKG_DISP_VOP2_INT_DSP_HOLD_VALID));
    RkgDispDpStandby(Disp, FALSE);
    Held = RkgDispResetPoll(Disp, RKG_DISP_VOP2_VP_INT_RAW(Vp), RKG_DISP_VOP2_INT_DSP_HOLD_VALID, TRUE, WaitMs,
                            &HoldPolls, &HoldElapsed, &Last);
    if (!Held && *Why == NULL) {
      *Why = "the vp0 standby was not confirmed by dsp_hold_valid";
    }
  }
  Disp->DpTgt.DpAppliedValid = 0;                 // 待机过的 VP0 由第 8 步的重放按"没有已应用模式"重新换模式点亮
  CfgDone = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
  GpuLog((Closed && Held) ? 'I' : 'W', RKG_DISP_LOG_RESET " target 2 stopped: cluster0 window %s (%lu poll(s) %lu ms, "
         "limit %lu ms), vp0 standby %s (%lu poll(s) %lu ms, limit %lu ms), cfg_done 0x%08lx, applied mode cleared: the "
         "the reset relight step restores target 2", Closed ? "closed" : "NOT closed", Polls, ElapsedMs, (ULONG)WaitMs,
         Held ? "confirmed" : "NOT confirmed", HoldPolls, HoldElapsed, (ULONG)WaitMs, (ULONG)CfgDone);
  return (BOOLEAN)(Closed && Held);
}

// 按停机交回的次序停 VOP2 的 IOMMU：两组 INT_MASK 写 0、经中断同步清认领标志、按 RkgVopMmuStop 关两组分页。表不拆
// （交回路径拆表是为了把扫描交回固件；复位之后仍由本驱动接管，拆表会连带丢掉光标、蓝屏与 3D 表这几块自管映射，而重新
// 点亮路径不重建它们）。关分页期间光圈不可用，就绪清 0，重新接上之后再置 1。调用方持 Disp->Lock。PASSIVE。
// 交回路径的窗口核对（RkgVopMmuCalcHandbackCheck：没有窗口在读光圈内的 IOVA）在这里跳过，CheckOk 传 1：停口那一步
// 已经关掉两个口与目标 2 的窗口使能并让三个视频端口进待机（关窗失败时那一步已经记了失败），没有窗口能再取数，核对的
// 前提已经满足；而且表保留不拆，交回路径"把扫描交回固件的恒等窗口"那条判据也不适用。
static BOOLEAN
RkgDispResetIommuOff (PGPU_DEVICE Dev, PCSTR *Why)
{
  RKG_VID_MMU_RUN    Run;
  RKG_VOPMMU_STOP_RUN Stop;

  *Why = NULL;
  RkgVopMmuIrqMask(0);
  if (!RkgDxgkSynchronize(Dev, RkgDispResetSyncDrain, NULL)) {
    GpuLog('W', RKG_DISP_LOG_RESET " iommu off: the ISR could not be synchronized after masking both groups (%s); the claim "
           "flag is cleared anyway and no register is read from then on",
           (Dev->IrqConnected != FALSE) ? "the callback failed" : "interrupts not connected");
  }
  RkgVopMmuIrqClaim(0);
  if (RkgVopMmuStop(1u, &Run, &Stop) != 0u) {
    *Why = "vop_mmu paging off failed (see the vopmmu lines)";
    GpuLog('E', RKG_DISP_LOG_RESET " iommu off FAILED at grp%lu step %lu: paging may still be on, the aperture is marked "
           "not ready until the relight", Run.Group, (ULONG)Run.Seq.Step);
    RkgVopMmuSetReady(0);
    return FALSE;
  }
  RkgVopMmuSetReady(0);
  return TRUE;
}

// 按接管的次序重新接上 VOP2 的 IOMMU：按同一张表打开两组分页（表在，不需要强制复位）、先置认领标志再打开两组中断
// 屏蔽、置就绪。调用方持 Disp->Lock。PASSIVE。返回 TRUE = 两组分页开、就绪置起。
static BOOLEAN
RkgDispResetIommuOn (PCSTR *Why)
{
  RKG_VOPMMU_PLAN  Plan;
  RKG_VID_MMU_RUN  Run;
  uint64_t         DirPa;
  uint32_t         Cfg = 0u;

  *Why = NULL;
  if (RkgVopMmuTablePlan(&Plan) == 0u) {
    *Why = "the vop_mmu page table is not built";
    GpuLog('E', RKG_DISP_LOG_RESET " iommu on FAILED: %s, the aperture stays unavailable", *Why);
    return FALSE;
  }
  DirPa = RkgVopMmuTableDirPa();
  if (RkgVopMmuPagingOn(0u, RkgVopMmuCalcDirEnt(DirPa), &Run, &Cfg) != 0u) {
    *Why = "vop_mmu paging on failed (see the vopmmu lines)";
    GpuLog('E', RKG_DISP_LOG_RESET " iommu on FAILED at grp%lu step %lu: the aperture stays unavailable", Run.Group,
           (ULONG)Run.Seq.Step);
    return FALSE;
  }
  RkgVopMmuIrqClaim(1);                        // 先置认领标志，再打开两组的中断屏蔽（同接管）
  RkgVopMmuIrqMask(1);
  RkgVopMmuSetReady(1);
  GpuLog('I', RKG_DISP_LOG_RESET " iommu on: both groups paging on this driver's directory 0x%016llx, int_mask 3, ready",
         (ULONGLONG)DirPa);
  return TRUE;
}

// 复位前后的五项读回（顺序见 dispout_calc.h 的 RKG_DISP_RST_RB_*）：窗口电源域控制与状态、两个口的 VTOTAL_VS_END、
// 提交寄存器的读回。五项都在 VP 块或 SYS_CTRL 块里，不在窗口电源域里。调用方持 Disp->Lock。
static VOID
RkgDispResetReadBack (PRKG_DISP Disp, uint32_t Out[RKG_DISP_RST_RB_COUNT])
{
  Out[RKG_DISP_RST_RB_SYS_PD_CTRL] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL);
  Out[RKG_DISP_RST_RB_SYS_STATUS0] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0);
  Out[RKG_DISP_RST_RB_VP1_TOTAL] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_VTOTAL_VS_END(RkgDispPortHw[RKG_DISP_PORT1].Vp));
  Out[RKG_DISP_RST_RB_VP2_TOTAL] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_VTOTAL_VS_END(RkgDispPortHw[RKG_DISP_PORT0].Vp));
  Out[RKG_DISP_RST_RB_CFG_DONE] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
}

// 复位之前读下要在重新点亮之前写回的 VOP2 全局寄存器（偏移表见 RkgDispCalcEngineResetSaveOff）。都在 SYS_CTRL 块与
// OVERLAY 块里，不在窗口电源域里。读硬件，不读软件缓存：写回的是复位前硬件里生效的值。调用方持 Disp->Lock。
static VOID
RkgDispResetSave (PRKG_DISP Disp)
{
  uint32_t I;

  for (I = 0u; I < RKG_DISP_RST_SAVE_COUNT; I++) {
    Disp->Reset.ResetSave[I] = RkgDispVop2ReadReg(Disp, RkgDispCalcEngineResetSaveOff(I));
  }
}

// 第 4 步读下的某个偏移的值（写回之后的核对与日志用）；偏移不在表里时返回 0。
static ULONG
RkgDispResetSaved (PRKG_DISP Disp, uint32_t Off)
{
  uint32_t I;

  for (I = 0u; I < RKG_DISP_RST_SAVE_COUNT; I++) {
    if (RkgDispCalcEngineResetSaveOff(I) == Off) {
      return Disp->Reset.ResetSave[I];
    }
  }
  return 0u;
}

// 重新点亮之前的恢复（第 8 步、放锁之前）。AXI 复位把 VOP2 的寄存器恢复为缺省值，而重新点亮入口（与唤醒共用）假定
// 全局状态是固件初始化过的样子：窗口电源域开着、接口寄存器立即生效、层序与端口归属是本驱动接管时的值。按
// RkgDispCalcEngineResetRestore 的计划依次：打开窗口电源域（显示组件 F0 的上电函数）、按 RkgDispCalcEngineResetRestoreWrites
// 的次序写回第 4 步读下的全局寄存器。视频端口与窗口的寄存器不在这里写：重新点亮入口按软件状态整份重写（换模式六步、
// 按已应用模式点亮、桌面窗口整张表、光标与叠加池）。写回经访问层（RkgDispVop2WriteReg），软件缓存与层序记录同时更新。
// 调用方持 Disp->Lock、ResetHold 仍为 1（翻页只记地址，不写寄存器）。返回 TRUE = 计划里的每一项都做成；FALSE 时 *Why 是原因。
static BOOLEAN
RkgDispResetRestore (PRKG_DISP Disp, const RKG_DISP_RST_RESULT *Out, uint32_t LitMask, PCSTR *Why)
{
  RKG_DISP_RST_RESTORE R;
  RKG_DISP_BASE_WRITE  W[RKG_DISP_RST_RESTORE_WRITES];
  char                 Plan[160];
  uint32_t             K;
  uint32_t             N = 0u;
  ULONG                Timeouts = 0ul;
  ULONG                IfEn = 0ul;
  ULONG                IfCtrl = 0ul;
  ULONG                PortSel = 0ul;
  ULONG                LayerSel = 0ul;
  ULONG                ExpPort = 0ul;
  ULONG                ExpLayer = 0ul;
  ULONG                CfgDone = 0ul;
  uint32_t             T2Verdict = RKG_DISP_TGT2_NONE;
  BOOLEAN              Ok = TRUE;

  *Why = NULL;
  RtlZeroMemory(&R, sizeof(R));
  if (RkgDispCalcEngineResetRestore(Out->RegBefore, Out->RegAfter, LitMask, &R) == 0u) {
    *Why = "no restore plan";
    return FALSE;
  }
  Plan[0] = 0;
  for (K = 0u; K < R.Count; K++) {
    (VOID)RtlStringCbCatA(Plan, sizeof(Plan), (K == 0u) ? "" : "; ");
    (VOID)RtlStringCbCatA(Plan, sizeof(Plan), RkgDispCalcEngineResetActName(R.Actions[K]));
  }
  GpuLog('I', RKG_DISP_LOG_RESET " #%lu restore before the relight: %lu action(s)%s%s (power domains off 0x%02lx)",
         (ULONG)Out->Seq, (ULONG)R.Count, (R.Count != 0u) ? ": " : ", the registers were kept", Plan,
         (ULONG)R.PdOnMask);
  for (K = 0u; K < R.Count; K++) {
    switch (R.Actions[K]) {
      case RKG_DISP_RST_ACT_PD_ON:
        Timeouts = RkgDispPwrDomainsOn(Disp, "display reset");
        if (Timeouts != 0ul && *Why == NULL) {
          *Why = "a window power domain did not power on (see the disp.pwr lines)";
          Ok = FALSE;
        }
        break;

      case RKG_DISP_RST_ACT_REGS: {
        uint32_t              J;
        RKG_DISP_TGT2_TOPO_IN T2;
        RKG_DISP_MPO_SPLIT_IN Si;
        RKG_DISP_MPO_SLOT_SPLIT Sp;

        N = RkgDispCalcEngineResetRestoreWrites(Disp->Reset.ResetSave, W, RKG_DISP_RST_RESTORE_WRITES);
        for (J = 0u; J < N; J++) {
          RkgDispVop2WriteReg(Disp, W[J].Off, W[J].Val);
        }
        // 两个共享寄存器的期望值按当前拓扑选，不以复位前的保存值为唯一期望：整卡复位不改变已提交的拓扑，两笔要回到
        // "目标 2 在不在拓扑"对应的那一组（CLUSTER0 归 VP0 还是归第二个口）。算式仍是混合槽划分的纯函数，以保存值为
        // 底——它只改 VP0 的 port mux、CLUSTER0 的归属与层序里属于第二个口的那几格，其余位逐位保持。保存值已经是目标
        // 值时一笔不写；层序排不出来时退回保存值并写一行 W（原因由层序计划的那一条给出）。
        T2.DpPort = (uint32_t)Disp->DpPort;
        T2.PortMask = (uint32_t)Disp->PortMask;
        T2.Feed = (uint32_t)Disp->Tgt[RKG_DISP_TGT_DP].Feed;
        T2Verdict = RkgDispCalcTarget2Topology(&T2);
        ExpPort = RkgDispResetSaved(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
        ExpLayer = RkgDispResetSaved(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
        Si.LayerSel = (uint32_t)ExpLayer;
        Si.PortSel = (uint32_t)ExpPort;
        Si.NoTopology = (T2Verdict == RKG_DISP_TGT2_IN) ? 0u : 1u;
        Si.DpPort = (uint32_t)Disp->DpPort;
        Si.DeskWin = (uint32_t)Disp->Desk.DeskWin[RKG_DISP_PORT1];
        Si.DeskCluster = (uint32_t)Disp->Desk.DeskCluster;
        if (RkgDispCalcMpoSlotSplit(&Si, &Sp) == 0u) {
          GpuLog('W', RKG_DISP_LOG_RESET " #%lu the two shared registers keep the values read before the reset: cluster0 is "
                 "not in the window table, so no target pair can be computed for this topology (DpPort %lu, PortMask "
                 "0x%lx)", (ULONG)Out->Seq, (ULONG)Disp->DpPort, (ULONG)Disp->PortMask);
        } else if (Sp.OrderResult != RKG_DISP_MPO_ORD_OK) {
          GpuLog('W', RKG_DISP_LOG_RESET " #%lu the two shared registers keep the values read before the reset: the layer "
                 "order of the second port cannot be arranged (%s) with the desktop record %lu (DeskCluster %lu), so "
                 "ovl_port_sel stays 0x%08lx and ovl_layer_sel stays 0x%08lx (target 2 %s, DpPort %lu)", (ULONG)Out->Seq,
                 RkgDispCalcMpoLayerOrderName(Sp.OrderResult), (ULONG)Si.DeskWin, (ULONG)Si.DeskCluster, ExpPort, ExpLayer,
                 RkgDispCalcTarget2TopologyName(T2Verdict), (ULONG)Disp->DpPort);
        } else {
          if (Sp.NewPortSel != Si.PortSel) {
            RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL, Sp.NewPortSel);
          }
          if (Sp.NewLayerSel != Si.LayerSel) {
            RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL, Sp.NewLayerSel);
          }
          if (Sp.NewPortSel != Si.PortSel || Sp.NewLayerSel != Si.LayerSel) {
            GpuLog('I', RKG_DISP_LOG_RESET " #%lu the two shared registers follow the committed topology (target 2 %s): "
                   "ovl_port_sel 0x%08lx -> 0x%08lx, ovl_layer_sel 0x%08lx -> 0x%08lx (DpPort %lu, PortMask 0x%lx, "
                   "target 2 feed %lu, second port desktop record %lu, DeskCluster %lu)", (ULONG)Out->Seq,
                   RkgDispCalcTarget2TopologyName(T2Verdict), ExpPort, (ULONG)Sp.NewPortSel, ExpLayer,
                   (ULONG)Sp.NewLayerSel, (ULONG)Disp->DpPort, (ULONG)Disp->PortMask, (ULONG)T2.Feed,
                   (ULONG)Si.DeskWin, (ULONG)Si.DeskCluster);
          }
          ExpPort = Sp.NewPortSel;
          ExpLayer = Sp.NewLayerSel;
        }
        // 接口与端口归属两项立即生效，写回之后的读回应等于这次的目标值；不等时这一口的像素时钟或窗口归属仍是缺省值
        // （或另一个方向的划分）。CFG_DONE 的全局提交使能（bit15）应读回 1：为 0 时之后各口的提交都不生效，重新点亮
        // 必然失败。
        CfgDone = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
        IfEn = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
        IfCtrl = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_CTRL);
        PortSel = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
        LayerSel = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
        // CLUSTER0 现归谁按读回值记一份（启动的划分、搬口与这里都写它）：写回的两笔是当前拓扑的那一组，
        // 后面的池、搬口与"目标 2 还占不占着桌面窗口"的判定都按这个记录。
        Disp->Desk.Cl0Vp = RkgDispCalcLayerWinOwner((uint32_t)PortSel, RKG_DISP_WIN_CLUSTER0);
        if (N == 0u) {
          Ok = FALSE;
          if (*Why == NULL) {
            *Why = "the write-back table could not be built";
          }
        } else if ((CfgDone & RKG_DISP_VOP2_CFG_DONE_GLB_EN) == 0u) {
          Ok = FALSE;
          if (*Why == NULL) {
            *Why = "the global regdone enable (cfg_done bit15) did not read back 1, no port commit can take effect";
          }
        } else if (IfEn != RkgDispResetSaved(Disp, RKG_DISP_VOP2_DSP_IF_EN) ||
                   IfCtrl != RkgDispResetSaved(Disp, RKG_DISP_VOP2_DSP_IF_CTRL) ||
                   PortSel != ExpPort || LayerSel != ExpLayer) {
          Ok = FALSE;
          if (*Why == NULL) {
            *Why = "the interface or the two port select registers did not read back the values this topology asks for";
          }
        }
        GpuLog((N != 0u && Ok) ? 'I' : 'W', RKG_DISP_LOG_RESET " #%lu vop2 global registers written back: %lu write(s) "
               "(cfg_done global enable first, interface and overlay update-immediately bits set first, then restored): "
               "cfg_done read back 0x%08lx (global enable %s), dsp_if_en 0x%08lx (read back 0x%08lx), dsp_if_ctrl "
               "0x%08lx (0x%08lx), dsp_if_pol 0x%08lx (0x%08lx), auto_gating 0x%08lx (0x%08lx), "
               "ovl_ctrl 0x%08lx, ovl_layer_sel 0x%08lx (want 0x%08lx, read back 0x%08lx), ovl_port_sel 0x%08lx "
               "(want 0x%08lx, read back 0x%08lx)", (ULONG)Out->Seq, (ULONG)N,
               CfgDone, ((CfgDone & RKG_DISP_VOP2_CFG_DONE_GLB_EN) != 0u) ? "on" : "OFF",
               RkgDispResetSaved(Disp, RKG_DISP_VOP2_DSP_IF_EN), IfEn,
               RkgDispResetSaved(Disp, RKG_DISP_VOP2_DSP_IF_CTRL), IfCtrl,
               RkgDispResetSaved(Disp, RKG_DISP_VOP2_DSP_IF_POL),
               (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_POL),
               RkgDispResetSaved(Disp, RKG_DISP_RST_SAVE_AUTO_GATING),
               (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_RST_SAVE_AUTO_GATING),
               RkgDispResetSaved(Disp, RKG_DISP_VOP2_OVL_CTRL), RkgDispResetSaved(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL),
               ExpLayer, LayerSel, RkgDispResetSaved(Disp, RKG_DISP_VOP2_OVL_PORT_SEL), ExpPort, PortSel);
        break;
      }

      default:
        break;                                    // 两个口的时序由重新点亮入口重写，这里只记进计划行
    }
  }
  return Ok;
}

// 复位 VOP2 的 AXI 主口：向 CRU 的 SOFTRST_CON52 写置位值、等 10 µs、写放开值。放锁之前不再访问其它复位位。
// CRU 页的映射与 PHY 软复位（SOFTRST_CON72）同一份：Disp->Cru，按字节偏移访问。调用方持 Disp->Lock。
static BOOLEAN
RkgDispResetAxi (PRKG_DISP Disp, PCSTR *Why)
{
  *Why = NULL;
  if (Disp->Cru == NULL || Disp->CruLen < RKG_DISP_CRU_SOFTRST_CON52_OFF + sizeof(ULONG)) {
    *Why = "cru not mapped";
    GpuLog('E', RKG_DISP_LOG_RESET " axi reset: %s (cru %s, length 0x%lx, need offset 0x%lx); no reset bit is written",
           *Why, (Disp->Cru != NULL) ? "mapped" : "NULL", (ULONG)Disp->CruLen, (ULONG)RKG_DISP_CRU_SOFTRST_CON52_OFF);
    return FALSE;
  }
  WRITE_REGISTER_ULONG((PULONG)((volatile UCHAR *)Disp->Cru + RKG_DISP_CRU_SOFTRST_CON52_OFF),
                       RKG_DISP_RST_A_VOP_ASSERT);
  KeStallExecutionProcessor(RKG_DISP_RST_HOLD_US);
  WRITE_REGISTER_ULONG((PULONG)((volatile UCHAR *)Disp->Cru + RKG_DISP_CRU_SOFTRST_CON52_OFF),
                       RKG_DISP_RST_A_VOP_RELEASE);
  GpuLog('I', RKG_DISP_LOG_RESET " axi reset: SOFTRST_CON52 0x%lx <= 0x%08lx, held %lu us, <= 0x%08lx",
         (ULONG)RKG_DISP_CRU_SOFTRST_CON52_OFF, (ULONG)RKG_DISP_RST_A_VOP_ASSERT, (ULONG)RKG_DISP_RST_HOLD_US,
         (ULONG)RKG_DISP_RST_A_VOP_RELEASE);
  return TRUE;
}

// 拒绝行：按判定结论码分原因计数，同一个原因只写第一次，之后只计数。Status 恒为 STATUS_UNSUCCESSFUL。
static BOOLEAN
RkgDispEngineResetRefuse (PRKG_DISP Disp, RKG_DISP_RST_RESULT *Out, ULONG Source, ULONG64 InputFlags, PCSTR Detail)
{
  LONG Nth = 1;

  Out->Status = RKG_DISP_RST_STATUS_FAIL;
  if (Disp != NULL && Out->Code < RKG_DISP_RST_REF_COUNT) {
    Nth = InterlockedIncrement(&Disp->Reset.ResetRefused[Out->Code]);
  }
  if (Nth == 1) {
    GpuLog('W', "disp.reset: #%lu refused: %s (%s; %s, input flags 0x%llx) -> 0x%08lx; this reason is logged once, later "
           "refusals are counted", (ULONG)Out->Seq, RkgDispCalcEngineResetName(Out->Code), Detail,
           (Source == RKG_DISP_RST_SRC_DDI) ? "ddi" : "test", (ULONG64)InputFlags, (ULONG)Out->Status);
  }
  return FALSE;
}

// 复位本体。Source = RKG_DISP_RST_SRC_*；Res 可为空（DDI 只看返回值，但调用方仍传缓冲以便拿到 Status）。
// 判定次序、返回值与步骤表全由 RkgDispCalcEngineResetPlan 给出；本函数按步骤码执行。PASSIVE，调用方不持 Disp->Lock。
BOOLEAN
RkgDispEngineReset (_Inout_ PGPU_DEVICE Dev, _In_ ULONG Source, _In_ ULONG64 InputFlags, _Out_ RKG_DISP_RST_RESULT *Res)
{
  PRKG_DISP             Disp;
  RKG_DISP_RST_IN       In;
  RKG_DISP_RST_PLAN     Plan;
  RKG_DISP_RST_IN       Relock;             // 第 1 步持锁之后重读的判定输入
  RKG_DISP_RST_PLAN     Replan;             // 按 Relock 重定的步骤表
  RKG_DISP_RST_RESULT   Local;
  RKG_DISP_RST_RESULT  *Out = (Res != NULL) ? Res : &Local;
  PCSTR                 Why = NULL;
  char                  Detail[192];
  uint64_t              Total0;
  uint32_t              K;
  uint32_t              Expected = 0u;
  PCSTR                 Lit0 = "off";
  PCSTR                 Lit1 = "off";
  PCSTR                 Lit2 = "off";
  ULONG                 Feed;
  ULONG                 Want0 = 0u;
  ULONG                 Want1 = 0u;
  BOOLEAN               Held = FALSE;
  BOOLEAN               DpOpHeld = FALSE;   // 目标 2 操作锁：第 1 步先于 Disp->Lock 取，复位期间排空慢操作
  BOOLEAN               Saved = FALSE;      // 第 4 步读下了全局寄存器与复位前的五项
  BOOLEAN               Compared = FALSE;   // 第 6 步读了复位后的五项
  BOOLEAN               NotRun = FALSE;     // 第 1 步重定的结论不再是执行：一步都不做，按 Replan.Code 收尾

  RtlZeroMemory(Out, sizeof(*Out));
  Out->Status = RKG_DISP_RST_STATUS_FAIL;
  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(&Plan, sizeof(Plan));
  RtlZeroMemory(&Relock, sizeof(Relock));
  RtlZeroMemory(&Replan, sizeof(Replan));
  Total0 = GpuNowUs();

  // 没有上下文：没有序号可记，也没有按原因分的计数（只用文件级的去重计数）
  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    Out->Code = RKG_DISP_RST_NO_DISPLAY;
    if (InterlockedIncrement(&RkgDispResetNoContextRefusals) == 1) {
      GpuLog('W', "disp.reset: refused: %s (Dev %s, Disp NULL, %s, input flags 0x%llx) -> 0x%08lx; this reason is logged once, "
             "later refusals are counted", RkgDispCalcEngineResetName(Out->Code),
             (Dev != NULL) ? "present" : "NULL", (Source == RKG_DISP_RST_SRC_DDI) ? "ddi" : "test",
             (ULONG64)InputFlags, (ULONG)Out->Status);
    }
    return FALSE;
  }
  Out->Seq = (uint32_t)InterlockedIncrement(&Disp->Reset.ResetSeq);

  // 互锁先占：另一次复位进行中时不读判定输入、不访问硬件。
  if (InterlockedCompareExchange(&Disp->Reset.ResetActive, 1, 0) != 0) {
    Out->Code = RKG_DISP_RST_BUSY;
    (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "ResetActive 1 (the compare exchange failed), ResetHold %ld, reset #%lu",
                             InterlockedCompareExchange(&Disp->Reset.ResetHold, 0, 0), (ULONG)Out->Seq);
    (VOID)RkgDispEngineResetRefuse(Disp, Out, Source, InputFlags, Detail);
    return FALSE;
  }

  // 锁外这一遍只决定拒绝与否、要不要取活跃引用；执行的步骤表在第 1 步持锁之后重定（见 RkgDispResetReadIn）。
  RkgDispResetReadIn(Dev, Disp, &In);
  Out->LitBefore = In.LitMask;          // 与选步用的掩码一致；第 1 步重定时取持锁那一遍的值

  (VOID)RkgDispCalcEngineResetPlan(&In, &Plan);
  Out->Code = Plan.Code;
  Out->Status = Plan.Status;
  if (Plan.Code != RKG_DISP_RST_RUN) {
    if (Plan.Code == RKG_DISP_RST_POWERED_DOWN) {
      // Cluster 域关着（PwrPdOff）时两个口都关着，没有可复位的输出；点亮路径先开域再重写窗口与光标，这里只清多平面待生效。
      GpuLog('I', "disp.reset: #%lu skipped: %s; only the pending multi-plane updates are cleared", (ULONG)Out->Seq,
             RkgDispCalcEngineResetName(Plan.Code));
      RkgDispMpoPlanesReset(Dev, "display reset powered down");
      Out->Status = RKG_DISP_RST_STATUS_OK;
      InterlockedExchange(&Disp->Reset.ResetActive, 0);
      return TRUE;
    }
    switch (Plan.Code) {
      case RKG_DISP_RST_NO_DISPLAY:
        (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "Disp present, GpuDisplay %lu, vop2 %s", In.GpuDisplay,
                                 (In.VopMapped != 0u) ? "mapped" : "not mapped");
        break;
      case RKG_DISP_RST_BUGCHECK:
        (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "BsActive %lu (the display is on the bugcheck path)",
                                 (ULONG)InterlockedCompareExchange(&Disp->Bs.BsActive, 0, 0));
        break;
      case RKG_DISP_RST_TDR_ACTIVE:
        (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "Tdr.Active %lu (a timeout recovery rebuilds the display state)",
                                 (ULONG)RkgHostTdrActive(Dev));
        break;
      default:
        Detail[0] = 0;
        break;
    }
    (VOID)RkgDispEngineResetRefuse(Disp, Out, Source, InputFlags, Detail);
    InterlockedExchange(&Disp->Reset.ResetActive, 0);
    return FALSE;
  }

  // 复位会写 VOP2 与 CRU 的寄存器：先取显示组件的活跃引用并等到 F0，收尾处配对。这里不持 Disp->Lock。
  RkgDispPwrEnsure(Dev, "display reset");
  GpuLog('I', "disp.reset: display engine reset #%lu (%s, input flags 0x%llx): ports lit 0x%lx, iommu %s; %lu step(s), waits %lu "
         "/ %lu ms", (ULONG)Out->Seq, (Source == RKG_DISP_RST_SRC_DDI) ? "ddi" : "test", (ULONG64)InputFlags,
         (ULONG)In.LitMask, (In.IommuOn != 0u) ? "on" : "off", (ULONG)Plan.StepCount, (ULONG)Plan.WaitMs[RKG_DISP_PORT0],
         (ULONG)Plan.WaitMs[RKG_DISP_PORT1]);

  Out->StepsRun = 0u;
  for (K = 0u; K < Plan.StepCount; K++) {
    uint32_t Step = Plan.Steps[K];
    uint64_t S0;
    BOOLEAN  Ok = TRUE;

    if (Step < 1u || Step > RKG_DISP_RST_STEP_MAX) {
      continue;                          // 私有：步骤码只由纯函数给出，表外值不执行
    }
    S0 = GpuNowUs();
    Why = NULL;
    switch (Step) {
      case RKG_DISP_RST_STEP_HOLD:
        // 先取目标 2 操作锁再取 Disp->Lock，次序与所有 DP 慢操作相同（DpOpLock → Disp->Lock）：已经未完成的连接、
        // 训练、换模式或 D0 恢复在这里完成，复位开始之后没有新的慢操作写 VP0/CRU/IOMMU。翻页入口（DIRQL）不拿
        // 这两把锁，它按 ResetHold 把这一笔当成"口关着"只记地址；已经在门内的短写段由关门排干等到离开。
        RkgLockAcquire(&Disp->DpTgt.Dp.OpLock);
        DpOpHeld = TRUE;
        RkgLockAcquire(&Disp->Lock);
        Held = TRUE;
        InterlockedExchange(&Disp->Reset.ResetHold, 1);
        // 持锁之后重读判定输入并重定步骤表：锁外那一遍到这里之间，提交或热插拔可能已经点亮了新的口，或者关停了最后
        // 一个出帧的口并关掉了 Cluster 域。结论仍是执行时换成新表接着做：执行的表第一步恒为本步（主机单测逐格核对），
        // 循环从新表的下一项继续。结论不再是执行时（Cluster 域已关、超时恢复已开始）一步都不做，跳出循环按新结论收尾。
        RkgDispResetReadIn(Dev, Disp, &Relock);
        (VOID)RkgDispCalcEngineResetPlan(&Relock, &Replan);
        if (Replan.Code != RKG_DISP_RST_RUN) {
          NotRun = TRUE;
          break;
        }
        if (Relock.LitMask != In.LitMask || Relock.IommuOn != In.IommuOn || Replan.StepCount != Plan.StepCount) {
          GpuLog('I', "disp.reset: #%lu inputs changed while the reset waited for the lock: ports lit 0x%lx -> 0x%lx, iommu "
                 "%s -> %s; the step table is rebuilt from the locked read: %lu step(s), waits %lu / %lu ms",
                 (ULONG)Out->Seq, (ULONG)In.LitMask, (ULONG)Relock.LitMask, (In.IommuOn != 0u) ? "on" : "off",
                 (Relock.IommuOn != 0u) ? "on" : "off", (ULONG)Replan.StepCount, (ULONG)Replan.WaitMs[RKG_DISP_PORT0],
                 (ULONG)Replan.WaitMs[RKG_DISP_PORT1]);
        }
        In = Relock;
        Plan = Replan;
        Out->LitBefore = In.LitMask;
        // 只在仍确定执行复位后关门排干：第 1 步重定为不执行时没有写过寄存器，不能把仍在出帧的目标 2 留在关闭的
        // 翻页门后。关门之后未完成短写离开，后续的停口、IOMMU 与 AXI 复位才不会与它交错。
        RkgDispDpFlipGateCloseAndDrain(Disp);
        break;

      case RKG_DISP_RST_STEP_PORTS: {
        PCSTR Port0Why = NULL;
        PCSTR Port1Why = NULL;
        PCSTR Tgt2Why = NULL;

        Ok = TRUE;
        if ((In.LitMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u) {
          Ok = RkgDispResetPortStop(Disp, RKG_DISP_PORT0, Plan.WaitMs[RKG_DISP_PORT0], &Port0Why);
        }
        if ((In.LitMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u) {
          Ok = RkgDispResetPortStop(Disp, RKG_DISP_PORT1, Plan.WaitMs[RKG_DISP_PORT1], &Port1Why) && Ok;
        }
        if ((In.LitMask & RKG_DISP_TGT_BIT_DP) != 0u) {
          Ok = RkgDispResetTarget2Stop(Disp, RkgDispResetVp0WaitMs(Disp), &Tgt2Why) && Ok;
        }
        if (!Ok) {
          Why = (Port0Why != NULL) ? Port0Why
                 : ((Port1Why != NULL) ? Port1Why : ((Tgt2Why != NULL) ? Tgt2Why : "a lit output did not stop"));
        }
        break;
      }

      case RKG_DISP_RST_STEP_IOMMU_OFF:
        Ok = RkgDispResetIommuOff(Dev, &Why);
        break;

      case RKG_DISP_RST_STEP_READ:
        RkgDispResetReadBack(Disp, Out->RegBefore);
        RkgDispResetSave(Disp);
        Saved = TRUE;
        break;

      case RKG_DISP_RST_STEP_AXI:
        Ok = RkgDispResetAxi(Disp, &Why);
        break;

      case RKG_DISP_RST_STEP_COMPARE: {
        uint32_t Kept;
        uint32_t Changed = 0u;

        RkgDispResetReadBack(Disp, Out->RegAfter);
        Compared = TRUE;
        Kept = RkgDispCalcEngineResetKept(Out->RegBefore, Out->RegAfter, &Changed);
        Out->RegChangedMask = Changed;
        if (Kept == 0u) {
          uint32_t I;
          for (I = 0u; I < RKG_DISP_RST_RB_COUNT; I++) {
            if ((Changed & (1u << I)) != 0u) {
              GpuLog('W', RKG_DISP_LOG_RESET " #%lu AXI reset changed register %lu: 0x%08lx -> 0x%08lx", (ULONG)Out->Seq,
                     (ULONG)I, (ULONG)Out->RegBefore[I], (ULONG)Out->RegAfter[I]);
            }
          }
        }
        break;
      }

      case RKG_DISP_RST_STEP_IOMMU_ON:
        Ok = RkgDispResetIommuOn(&Why);
        break;

      case RKG_DISP_RST_STEP_RELIGHT:
        // 先在锁里把复位清掉的全局状态恢复（窗口电源域、接口与层序寄存器），再清"复位中"、放 Disp->Lock。两个重新
        // 点亮入口自己取锁；目标 2 的 DpOpLock 仍持到它的重放结束，热插拔、换模式、D0/D3 与系统 AUX 都不能插进
        // "复位后重放"这一轮的中间。次序与瑞芯微内核从缺省状态启用视频端口相同（vop2_initial 在
        // vop2_crtc_atomic_enable 的时序与接口配置之前）。读回没做全（第 4、6 步缺一）时没有可比的前后值，不恢复。
        if (Held && Saved && Compared) {
          Ok = RkgDispResetRestore(Disp, Out, In.LitMask, &Why);
        }
        if (Held) {
          InterlockedExchange(&Disp->Reset.ResetHold, 0);
          RkgLockRelease(&Disp->Lock);
          Held = FALSE;
        }
        RkgDispMpoPlanesReset(Dev, "display reset");
        InterlockedExchange(&Disp->Reset.ResetRelight, 1);
        RkgDispAdapterPowerUpBody(Dev, "display reset", FALSE);
        if ((In.LitMask & RKG_DISP_TGT_BIT_DP) != 0u) {
          // 复位前目标 2 在出图：不能等一个并不保证到来的下一次提交。按显示器 D0 唤醒同一条路径重放仍生效的
          // 模式、扫描地址与链路；子设备已在等待 D3 或 SetTimings 已关时，锁内恢复入口按电源语义不写硬件。
          RkgDispDpPowerRequestLocked(Dev, 1u, "display reset");
        }
        InterlockedExchange(&Disp->Reset.ResetRelight, 0);
        if (DpOpHeld) {
          RkgLockRelease(&Disp->DpTgt.Dp.OpLock);
          DpOpHeld = FALSE;
        }
        break;

      case RKG_DISP_RST_STEP_VERDICT: {
        ULONG64  Scan = 0u;
        ULONG64  Main = 0u;
        ULONG    Standby = 0u;
        ULONG    Port1Enabled = 0u;
        uint32_t LitAfter = 0u;

        // 判据与休眠恢复入口同一组读回（RkgDispResumeSimClass 用的那几个）：第一个口要求 VP2 未待机、PHY0 在出像素时钟、
        // 有读回的主表面且扫描地址就是它；第二个口要求 VP1 已使能。只看 DSP_CTRL 的待机位会漏掉"VP 不在待机但 PHY 没有
        // 像素时钟"与"窗口没有绑到主表面"两种，那两种都不得写成点亮。
        RkgLockAcquire(&Disp->Lock);
        Feed = RKG_DISP_SRC_COUNT;
        Scan = (ULONG64)RkgDispReadBase(Disp, RKG_DISP_PORT0);
        Main = RkgDispResumeMainPa(Disp, RKG_DISP_PORT0, &Feed);
        Standby = RkgDispResumePort0Standby(Disp);
        Port1Enabled = RkgDispResumePort1Enabled(Disp);
        RkgDispResumeWanted(Disp, Feed, &Want0, &Want1);
        if (Want0 != 0u && Standby == 0u && Main != 0u && Scan == Main) {
          LitAfter |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
        }
        if (Want1 != 0u && Port1Enabled != 0u) {
          LitAfter |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
        }
        if (Disp->DpTgt.DpAppliedValid != 0u && RkgDispResetVpOn(Disp, RKG_DISP_VP0) != 0u) {
          LitAfter |= RKG_DISP_TGT_BIT_DP;
        }
        RkgLockRelease(&Disp->Lock);
        Out->LitAfter = LitAfter;
        // 两个 HDMI 口按当前应当出图的软件状态判；目标 2 只要在复位前出图，第 8 步已经按同一电源恢复路径重放，
        // 也必须重新点亮。复位前没出图的目标 2 若在这一步之后被并发提交点亮，不算复位失败，另写一行说明。
        Expected = ((Want0 != 0u) ? RKG_DISP_PORT_BIT(RKG_DISP_PORT0) : 0u) |
                   ((Want1 != 0u) ? RKG_DISP_PORT_BIT(RKG_DISP_PORT1) : 0u);
        Ok = ((LitAfter & (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1))) == Expected) ? TRUE : FALSE;
        if ((In.LitMask & RKG_DISP_TGT_BIT_DP) != 0u && (LitAfter & RKG_DISP_TGT_BIT_DP) == 0u) {
          Ok = FALSE;
        }
        if (!Ok) {
          (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "port 0 wanted %lu lit %lu, port 1 wanted %lu lit %lu, target 2 "
                                   "before %lu lit %lu: port 0 standby %lu, main 0x%016llx, scan 0x%016llx",
                                   Want0, (ULONG)((LitAfter & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u), Want1,
                                   (ULONG)((LitAfter & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u),
                                   (ULONG)((In.LitMask & RKG_DISP_TGT_BIT_DP) != 0u),
                                   (ULONG)((LitAfter & RKG_DISP_TGT_BIT_DP) != 0u), Standby,
                                   (ULONGLONG)Main, (ULONGLONG)Scan);
          Why = Detail;
        }
        if ((LitAfter & RKG_DISP_TGT_BIT_DP) != 0u && (In.LitMask & RKG_DISP_TGT_BIT_DP) == 0u) {
          GpuLog('I', RKG_DISP_LOG_RESET " #%lu target 2 is lit after the reset although it was not lit before (a "
                 "concurrent hotplug or commit relit it after the reset drained its dp operations)", (ULONG)Out->Seq);
        }
        break;
      }

      default:
        Ok = FALSE;
        Why = "unknown step";
        break;
    }
    if (NotRun) {
      break;                             // 第 1 步重定的结论不是执行：不计步、不写步骤行，下面按新结论收尾
    }
    Out->StepUs[Step - 1u] = (uint32_t)(GpuNowUs() - S0);
    Out->StepsRun++;
    {
      char StepText[224];

      if (Ok) {
        (VOID)RtlStringCbCopyA(StepText, sizeof(StepText), "ok");
      } else {
        (VOID)RtlStringCbPrintfA(StepText, sizeof(StepText), "FAILED: %s", (Why != NULL) ? Why : "unknown step");
      }
      GpuLog(Ok ? 'I' : 'W', "disp.reset: #%lu step %lu/%lu %s: %s (%lu us)", (ULONG)Out->Seq, (ULONG)K + 1u,
             (ULONG)Plan.StepCount, RkgDispCalcEngineResetStepName(Step), StepText, (ULONG)Out->StepUs[Step - 1u]);
    }
    if (!Ok && Out->FailedStep == 0u) {
      Out->FailedStep = Step;
    }
  }
  if (Held) {
    InterlockedExchange(&Disp->Reset.ResetHold, 0);
    RkgLockRelease(&Disp->Lock);
    Held = FALSE;
  }
  if (DpOpHeld) {
    RkgLockRelease(&Disp->DpTgt.Dp.OpLock);
    DpOpHeld = FALSE;
  }

  if (NotRun) {
    // 持锁之后的判定不再是执行，一笔寄存器都没写。收尾与锁外判定的两种出口相同，另外配对前面取的活跃引用。
    Out->Code = Replan.Code;
    Out->Status = Replan.Status;
    Out->LitBefore = Relock.LitMask;
    if (Replan.Code == RKG_DISP_RST_POWERED_DOWN) {
      GpuLog('I', "disp.reset: #%lu skipped: %s (seen after taking the lock: the last lit port was powered off while the "
             "reset waited for it); only the pending multi-plane updates are cleared", (ULONG)Out->Seq,
             RkgDispCalcEngineResetName(Replan.Code));
      RkgDispMpoPlanesReset(Dev, "display reset powered down");
      Out->Status = RKG_DISP_RST_STATUS_OK;
    } else {
      (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "seen after taking the lock: GpuDisplay %lu, vop2 %s, BsActive %lu, "
                               "Tdr.Active %lu", (ULONG)Relock.GpuDisplay, (Relock.VopMapped != 0u) ? "mapped" : "not mapped",
                               (ULONG)Relock.Bugcheck, (ULONG)Relock.TdrActive);
      (VOID)RkgDispEngineResetRefuse(Disp, Out, Source, InputFlags, Detail);
    }
    InterlockedExchange(&Disp->Reset.ResetActive, 0);
    RkgDispPwrRelease(Dev, "display reset");
    return (BOOLEAN)(Out->Status == RKG_DISP_RST_STATUS_OK);
  }

  Out->Status = (Out->FailedStep == 0u) ? RKG_DISP_RST_STATUS_OK : RKG_DISP_RST_STATUS_FAIL;
  // 两个口的结论取"点亮 / 应当出图但没点亮（FAILED）/ 不该出图（off）"；目标 2 由下一次提交重新点亮，不是这次复位的失败。
  Lit0 = ((Out->LitAfter & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u)
           ? "lit"
           : (((Expected & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u) ? "FAILED" : "off");
  Lit1 = ((Out->LitAfter & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u)
           ? "lit"
           : (((Expected & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u) ? "FAILED" : "off");
  Lit2 = ((Out->LitAfter & RKG_DISP_TGT_BIT_DP) != 0u)
           ? "lit"
           : (((In.LitMask & RKG_DISP_TGT_BIT_DP) != 0u) ? "FAILED" : "off");
  GpuLog((Out->Status == RKG_DISP_RST_STATUS_OK) ? 'I' : 'W',
         "disp.reset: #%lu done in %lu ms: port 0 %s, port 1 %s, target 2 %s; registers %s (mask 0x%lx), steps %lu/%lu, "
         "failed step %lu", (ULONG)Out->Seq, (ULONG)(GpuNowUs() - Total0) / 1000u, Lit0, Lit1,
         Lit2,
         (Out->RegChangedMask == 0u) ? "kept" : "changed", (ULONG)Out->RegChangedMask, (ULONG)Out->StepsRun,
         (ULONG)Plan.StepCount, (ULONG)Out->FailedStep);
  InterlockedExchange(&Disp->Reset.ResetActive, 0);
  // 复位收尾：重新点亮之后两个口与目标 2 都不需要硬件时才放引用（都点亮时引用留着，直到关停完成）
  RkgDispPwrRelease(Dev, "display reset");
  return (BOOLEAN)(Out->Status == RKG_DISP_RST_STATUS_OK);
}
